/* test_prefsd.c — sat-prefsd + client contre un VRAI travailleur (Claude, 27/12/2026).
 * Usage : test-prefsd CHEMIN_DU_TRAVAILLEUR      (dossiers temporaires privés 0700)
 * T1 absent → sauvegarde → inchangé (même inode)        T2 ACK ancien (UI modifiée)
 * T3 quota 2 / 400 ms : 3e écriture en attente puis écrite, pas de faux succès
 * T4 coalescence pendant le quota : la plus ancienne « remplacée », la dernière écrite
 * T5 requêtes brutes invalides (CRC, réservé, type) : refusées, rien d'écrit
 * T6 version inconnue / corruption / droits : classés, fichier intact, aucune écriture
 * T7 rechargement au démarrage ; T8 travailleur tué → état d'erreur ; T9 hors ext4 refusé */
#define _POSIX_C_SOURCE 200809L
#include "sat_prefs_client.h"
#include "sat_prefs_ipc.h"
#include "panel_prefs.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static unsigned checks; static const char *W;
/* états affichés : module de GPT (PR #17, -DSAT_PREFS_GPT_API) ou repli Claude */
#ifdef SAT_PREFS_GPT_API
#define ST_REFUSED(code) ((code) == SP_E_VERSION ? PREFS_VERSION : (code) == SP_E_CORRUPT ? PREFS_CORRUPT : PREFS_UNSAFE)
#define ST_DEAD PREFS_UNAVAILABLE
#define ST_ERR_ANY(s) ((s) != PREFS_SAVED && (s) != PREFS_PENDING && (s) != PREFS_SAVING)
#else
#define ST_REFUSED(code) PREFS_ERROR
#define ST_DEAD PREFS_ERROR
#define ST_ERR_ANY(s) ((s) == PREFS_ERROR)
#endif
#define CHECK(x) do { ++checks; if (!(x)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #x); exit(1); } } while (0)
static char dir[64], file[96];
static void mkdirp(void) { snprintf(dir, sizeof dir, "/tmp/eppfd-XXXXXX"); CHECK(mkdtemp(dir)); CHECK(!chmod(dir, 0700));
    snprintf(file, sizeof file, "%s/%s", dir, PANEL_PREFS_FILE); }
static void rmdirp(void) { char p[128]; unlink(file); snprintf(p, sizeof p, "%s/%s", dir, PANEL_PREFS_TEMP); unlink(p); rmdir(dir); }
static void msleep(int ms) { struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L}; nanosleep(&t, NULL); }
static ino_t ino(void) { struct stat s; return stat(file, &s) ? 0 : s.st_ino; }
/* pompe les réponses jusqu'à ce que la requête en vol soit soldée (ou délai) */
static void pump(SatPrefs *p, PanelState *ui, int ms) {
    for (int t = 0; t < ms; t += 10) {
        struct pollfd pf = {sat_prefs_fd(p), POLLIN, 0};
        if (pf.fd < 0) return;
        if (poll(&pf, 1, 10) > 0) sat_prefs_step(p, ui, pf.revents);
        if (!p->in_flight) return;
    }
}
static void start(SatPrefs *p, PanelState *ui, const char *worker_args) {
    (void)worker_args; panel_init(ui, 1);
    CHECK(sat_prefs_start(p, ui, W, dir, 2000) == 0 || ST_ERR_ANY(ui->prefs_status));
}
static void bump(PanelState *ui) { PanelPowerPrefs v = ui->screen[ui->room]; v.active_pct = v.active_pct >= 95 ? 50 : v.active_pct + 5;
    if (v.dim_pct > v.active_pct) v.dim_pct = v.active_pct;
    CHECK(!panel_set_screen(ui, ui->room, v)); }
static void save(SatPrefs *p, PanelState *ui) { panel_request_prefs_save(ui); ui->prefs_save_requested = 1; sat_prefs_step(p, ui, 0); }

static void t1_t2(void) {
    mkdirp(); SatPrefs p; PanelState ui; start(&p, &ui, NULL);
    CHECK(p.last_state == SP_INIT_ABSENT && access(file, F_OK) < 0);    /* aucune écriture au démarrage */
    save(&p, &ui); CHECK(p.in_flight);
#ifdef SAT_PREFS_GPT_API
    CHECK(ui.prefs_status == PREFS_SAVING && ui.prefs_dirty);          /* « enregistrement… » tant que non acquitté */
#else
    CHECK(ui.prefs_status == PREFS_PENDING && ui.prefs_dirty);
#endif
    pump(&p, &ui, 2000);
    CHECK(!p.in_flight && ui.prefs_status == PREFS_SAVED && !ui.prefs_dirty && p.last_state == SP_OK_SAVED);
    ino_t i1 = ino(); CHECK(i1);
    save(&p, &ui); pump(&p, &ui, 2000); CHECK(p.last_state == SP_OK_UNCHANGED && ino() == i1);
    /* T2 : modification APRÈS l'envoi, avant l'ACK */
    bump(&ui); save(&p, &ui); bump(&ui);
    pump(&p, &ui, 2000);
    CHECK(p.last_state == SP_OK_SAVED && ui.prefs_dirty && ui.prefs_status == PREFS_PENDING);
    save(&p, &ui); pump(&p, &ui, 2000); CHECK(!ui.prefs_dirty && ui.prefs_status == PREFS_SAVED);
    sat_prefs_stop(&p);
    /* T7 : rechargement */
    PanelState ui2; SatPrefs p2; start(&p2, &ui2, NULL);
    CHECK(p2.last_state == SP_INIT_LOADED && !memcmp(ui2.screen, ui.screen, sizeof ui.screen) && ui2.prefs_status == PREFS_SAVED);
    sat_prefs_stop(&p2); rmdirp();
    puts("T1/T2/T7 : rien au démarrage, enregistré, inchangé sans réécriture, ACK ancien sans effacer prefs_dirty, rechargé");
}

/* lancement direct avec arguments de banc (quota court) en gardant le client pour le protocole */
static int spawn_raw(const char *extra_q, const char *extra_w, int *wfd, int *rfd, pid_t *pid) {
    int d[2], u[2]; CHECK(!pipe(d) && !pipe(u));
    pid_t c = fork(); CHECK(c >= 0);
    if (c == 0) {
        dup2(d[0], 10); dup2(u[1], 11); dup2(10, 3); dup2(11, 4);
        for (int fd = 5; fd < 64; fd++) close(fd);
        execl(W, W, "--dir", dir, "--quota", extra_q, "--window-ms", extra_w, (char *)NULL); _exit(127);
    }
    close(d[0]); close(u[1]); *wfd = d[1]; *rfd = u[0]; *pid = c;
    uint8_t r[SP_REC]; CHECK(read(*rfd, r, SP_REC) == SP_REC && r[0] == SP_INIT);
    return r[1];
}
static int rd(int fd, uint8_t r[SP_REC], int ms) {
    struct pollfd pf = {fd, POLLIN, 0}; if (poll(&pf, 1, ms) <= 0) return -1;
    return read(fd, r, SP_REC) == SP_REC ? 0 : -1;
}
static void rec_for(int pct, uint8_t out[64]) {
    PanelState u; panel_init(&u, 1); PanelPowerPrefs v = u.screen[0]; v.active_pct = (unsigned)pct; if (v.dim_pct > v.active_pct) v.dim_pct = v.active_pct;
    CHECK(!panel_set_screen(&u, 0, v));
    CHECK(!panel_prefs_encode(&u, out));
}
static void send_raw(int wfd, uint32_t seq, const uint8_t *eppf) { uint8_t r[SP_REC]; sp_pack(r, SP_SAVE, 0, seq, eppf, 0, 0); CHECK(write(wfd, r, SP_REC) == SP_REC); }

static void t3_t4_t5(void) {
    mkdirp(); int wfd, rfd; pid_t pid; uint8_t r[SP_REC], a[64];
    CHECK(spawn_raw("2", "400", &wfd, &rfd, &pid) == SP_INIT_ABSENT);
    rec_for(60, a); send_raw(wfd, 1, a); CHECK(!rd(rfd, r, 2000) && r[1] == SP_OK_SAVED && sp_seq(r) == 1 && r[72] == 1);
    rec_for(65, a); send_raw(wfd, 2, a); CHECK(!rd(rfd, r, 2000) && r[1] == SP_OK_SAVED && r[72] == 2);
    ino_t before = ino();
    rec_for(65, a); send_raw(wfd, 3, a); CHECK(!rd(rfd, r, 2000) && r[1] == SP_OK_UNCHANGED);   /* égal : gratuit malgré le quota */
    rec_for(70, a); send_raw(wfd, 4, a); CHECK(!rd(rfd, r, 2000) && r[1] == SP_PENDING_QUOTA && sp_seq(r) == 4 && sp_wait(r) <= 400);
    CHECK(ino() == before);                                             /* pas de faux succès */
    /* T4 : deux demandes de plus pendant le quota : 4 et 5 remplacées, 6 écrite */
    rec_for(75, a); send_raw(wfd, 5, a);
    uint8_t six[64]; rec_for(80, six); send_raw(wfd, 6, six);
    int sup4 = 0, sup5 = 0, saved6 = 0;
    for (int k = 0; k < 10 && !saved6; k++) {
        if (rd(rfd, r, 1500)) break;
        if (r[1] == SP_SUPERSEDED && sp_seq(r) == 4) sup4 = 1;
        if (r[1] == SP_SUPERSEDED && sp_seq(r) == 5) sup5 = 1;
        if (r[1] == SP_OK_SAVED && sp_seq(r) == 6) saved6 = 1;
        CHECK(!(r[1] == SP_OK_SAVED && sp_seq(r) != 6));
    }
    CHECK(sup4 && sup5 && saved6);
    uint8_t disk[80]; int fd = open(file, O_RDONLY); CHECK(fd >= 0 && read(fd, disk, 80) == 64 && !memcmp(disk, six, 64)); close(fd);
    /* T5 : requêtes brutes invalides */
    ino_t i6 = ino();
    uint8_t bad[64]; memcpy(bad, six, 64); bad[20] ^= 1; send_raw(wfd, 7, bad);   /* CRC faux */
    CHECK(!rd(rfd, r, 2000) && r[1] == SP_E_INVALID && sp_seq(r) == 7);
    uint8_t raw[SP_REC]; sp_pack(raw, SP_SAVE, 0, 8, six, 0, 0); raw[3] = 1; CHECK(write(wfd, raw, SP_REC) == SP_REC);
    CHECK(!rd(rfd, r, 2000) && r[1] == SP_E_INVALID);
    sp_pack(raw, 0x55, 0, 9, six, 0, 0); CHECK(write(wfd, raw, SP_REC) == SP_REC);
    CHECK(!rd(rfd, r, 2000) && r[1] == SP_E_INVALID);
    CHECK(ino() == i6);
    close(wfd); int st; CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0); close(rfd);
    rmdirp();
    puts("T3/T4/T5 : quota 2 → en attente (pas de faux succès) puis écrit ; égal gratuit ; 2 demandes remplacées, la dernière écrite ; 3 requêtes invalides refusées");
}

static void t6(void) {
    const char *names[] = {"version 2", "CRC faux", "droits 0644", "lien symbolique"};
    const int want[] = {SP_E_VERSION, SP_E_CORRUPT, SP_E_UNSAFE, SP_E_UNSAFE};
    for (int k = 0; k < 4; k++) {
        mkdirp(); uint8_t a[64]; rec_for(55, a);
        if (k == 0) { a[4] = 2; uint32_t c = UINT32_MAX; for (int i = 0; i < 60; i++) { c ^= a[i]; for (int j = 0; j < 8; j++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); } c ^= UINT32_MAX;
                      for (int i = 0; i < 4; i++) a[60 + i] = (uint8_t)(c >> (8 * i)); }
        if (k == 1) a[30] ^= 4;
        if (k == 3) { CHECK(!symlink("/etc/hostname", file)); }
        else { int fd = open(file, O_WRONLY | O_CREAT | O_EXCL, 0600); CHECK(fd >= 0 && write(fd, a, 64) == 64); close(fd); if (k == 2) CHECK(!chmod(file, 0644)); }
        uint8_t ref[64]; int fd = open(file, O_RDONLY); ssize_t n = fd >= 0 ? read(fd, ref, 64) : -1; if (fd >= 0) close(fd);
        SatPrefs p; PanelState ui; panel_init(&ui, 1);
        CHECK(sat_prefs_start(&p, &ui, W, dir, 2000) == -1 && p.last_state == want[k] && ui.prefs_status == ST_REFUSED(want[k]));
        save(&p, &ui); CHECK(!p.in_flight);                                   /* aucune tentative */
        uint8_t now[64]; fd = open(file, O_RDONLY); ssize_t m = fd >= 0 ? read(fd, now, 64) : -1; if (fd >= 0) close(fd);
        CHECK(m == n && (n < 0 || !memcmp(now, ref, (size_t)n)));
        sat_prefs_stop(&p); unlink(file); rmdirp();
        printf("T6 « %s » : %s, fichier intact, aucune écriture\n", names[k], sp_state_name(want[k]));
    }
}

static void t9(void) {   /* dossier sur tmpfs (/dev/shm) : refusé, rien écrit */
    struct stat sb; if (stat("/dev/shm", &sb) || !S_ISDIR(sb.st_mode)) { puts("T9 : /dev/shm absent, ignoré"); return; }
    char d[64]; snprintf(d, sizeof d, "/dev/shm/eppfd-XXXXXX"); CHECK(mkdtemp(d)); CHECK(!chmod(d, 0700));
    SatPrefs p; PanelState ui; panel_init(&ui, 1);
    CHECK(sat_prefs_start(&p, &ui, W, d, 2000) == -1 && p.last_state == SP_E_UNSAFE && ui.prefs_status == ST_REFUSED(SP_E_UNSAFE));
    sat_prefs_stop(&p);
    int fd = open(d, O_RDONLY | O_DIRECTORY); CHECK(fd >= 0); char buf[256]; (void)buf; close(fd);
    CHECK(!rmdir(d));                                                     /* rmdir réussit : dossier resté vide */
    puts("T9 : dossier hors ext4 (tmpfs) refusé, rien écrit");
}

static void t8(void) {
    mkdirp(); SatPrefs p; PanelState ui; start(&p, &ui, NULL);
    CHECK(kill(p.pid, SIGKILL) == 0); msleep(100);
    struct pollfd pf = {sat_prefs_fd(&p), POLLIN, 0}; CHECK(poll(&pf, 1, 1000) > 0);
    sat_prefs_step(&p, &ui, pf.revents);
    CHECK(!p.alive && ui.prefs_status == ST_DEAD && sat_prefs_fd(&p) == -1);
    save(&p, &ui); CHECK(!p.in_flight);
    rmdirp();
    puts("T8 : travailleur tué → état d'erreur, aucune requête ensuite");
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage : test-prefsd CHEMIN_TRAVAILLEUR\n"); return 2; }
    W = argv[1]; signal(SIGPIPE, SIG_IGN);
    t1_t2(); t3_t4_t5(); t6(); t8(); t9();
    printf("RÉSUMÉ sat-prefsd : %u vérifications OK\n", checks);
    return 0;
}
