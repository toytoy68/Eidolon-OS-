/* sat_prefs_client.c — voir sat_prefs_client.h (Claude, 27/12/2026). */
#define _GNU_SOURCE
#include "sat_prefs_client.h"
#include "sat_prefs_ipc.h"
#include "panel_prefs.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef SAT_PREFS_GPT_API
/* le canal et le module de GPT doivent parler des mêmes codes */
typedef char sat_prefs_codes_equal[((int)SP_OK_SAVED == (int)PP_SAVED && (int)SP_OK_UNCHANGED == (int)PP_UNCHANGED && (int)SP_PENDING_QUOTA == (int)PP_QUOTA &&
               (int)SP_SUPERSEDED == (int)PP_SUPERSEDED && (int)SP_E_INVALID == (int)PP_INVALID && (int)SP_E_IO == (int)PP_IO &&
               (int)SP_E_VERSION == (int)PP_VERSION && (int)SP_E_CORRUPT == (int)PP_CORRUPT && (int)SP_E_UNSAFE == (int)PP_UNSAFE &&
               (int)SP_E_UNCERTAIN == (int)PP_UNCERTAIN && (int)SP_E_STALE == (int)PP_STALE && (int)SP_INIT_ABSENT == (int)PP_ABSENT &&
               (int)SP_INIT_LOADED == (int)PP_LOADED) ? 1 : -1];   /* codes sat-prefsd = PanelPrefsWorkerCode */
#endif

static void logp(const char *m, const char *d) { fprintf(stderr, "[sat-prefs] %s%s\n", m, d ? d : ""); }
static int mkpipe(int p[2]) {
    if (!pipe2(p, O_CLOEXEC)) return 0;
    if (pipe(p)) return -1;
    if (fcntl(p[0], F_SETFD, FD_CLOEXEC) || fcntl(p[1], F_SETFD, FD_CLOEXEC)) { close(p[0]); close(p[1]); return -1; }
    return 0;
}
static void dead(SatPrefs *p, PanelState *ui, const char *why) {
    if (p->alive) logp("travailleur arrêté : ", why);
    if (p->wfd >= 0) close(p->wfd);
    if (p->rfd >= 0) close(p->rfd);
    p->wfd = p->rfd = -1; p->alive = 0; p->in_flight = 0;
    /* fin du canal : le travailleur termine l'opération en cours puis sort ; on ne
     * l'interrompt (SIGTERM) qu'après 3 s, pour ne jamais couper un rename en cours */
    if (p->pid > 0) {
        int done = 0;
        for (int i = 0; i < 300 && !done; i++) {
            pid_t w = waitpid(p->pid, NULL, WNOHANG);
            if (w == p->pid || (w < 0 && errno == ECHILD)) done = 1;
            else { struct timespec t = {0, 10000000L}; nanosleep(&t, NULL); }
        }
        if (!done) { kill(p->pid, SIGTERM); (void)waitpid(p->pid, NULL, 0); }
        p->pid = 0;
    }
#ifdef SAT_PREFS_GPT_API
    if (ui) panel_prefs_worker_dead(ui);          /* états et messages : module de GPT (PR #17) */
#else
    if (ui) { ui->prefs_status = PREFS_ERROR; ui->prefs_dirty = 1; }
#endif
}
static int read_rec(int fd, uint8_t r[SP_REC], int wait_ms) {
    struct pollfd pf = {fd, POLLIN, 0};
    for (;;) {
        int pr = poll(&pf, 1, wait_ms);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) return -1;
        ssize_t n = read(fd, r, SP_REC);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        return n == SP_REC ? 0 : -1;
    }
}

int sat_prefs_start(SatPrefs *p, PanelState *ui, const char *worker, const char *dir, unsigned wait_ms) {
    memset(p, 0, sizeof *p); p->wfd = p->rfd = -1; p->configured = 1;
    int down[2], up[2];
    if (mkpipe(down)) return -1;
    if (mkpipe(up)) { close(down[0]); close(down[1]); return -1; }
    char *av[] = {(char *)worker, "--dir", (char *)dir, NULL};
    pid_t c = fork();
    if (c < 0) { close(down[0]); close(down[1]); close(up[0]); close(up[1]); return -1; }
    if (c == 0) {   /* même discipline que sat-netd : copies hors 0..9, dup2 3/4, CLOEXEC retiré et vérifié */
        int in = fcntl(down[0], F_DUPFD, 10), out = fcntl(up[1], F_DUPFD, 10);
        if (in < 0 || out < 0 || dup2(in, SP_FD_IN) != SP_FD_IN || dup2(out, SP_FD_OUT) != SP_FD_OUT) _exit(127);
        if (fcntl(SP_FD_IN, F_SETFD, 0) || fcntl(SP_FD_OUT, F_SETFD, 0) ||
            fcntl(SP_FD_IN, F_GETFD) != 0 || fcntl(SP_FD_OUT, F_GETFD) != 0) _exit(127);
        for (int fd = 5; fd < 1024; fd++) close(fd);
        signal(SIGPIPE, SIG_DFL);
        if (nice(15) < 0) { /* sans effet si refusé */ }   /* le disque passe après l'affichage */
        execv(av[0], av);
        _exit(127);
    }
    close(down[0]); close(up[1]);
    p->pid = c; p->wfd = down[1]; p->rfd = up[0]; p->alive = 1;
    uint8_t r[SP_REC];
    if (read_rec(p->rfd, r, (int)wait_ms) || r[0] != SP_INIT || sp_seq(r) != 0 || !sp_reserved_ok(r)) {
        dead(p, ui, "état initial absent ou invalide"); return -1; }
    p->last_state = r[1];
#ifdef SAT_PREFS_GPT_API
    /* codes du canal = PanelPrefsWorkerCode de GPT (mêmes valeurs, vérifié à la compilation) */
    if (panel_prefs_worker_init(ui, r[1], r + 8, SP_EPPF) < 0) { dead(p, ui, "état initial refusé par le module de GPT"); return -1; }
    if (r[1] != SP_INIT_LOADED && r[1] != SP_INIT_ABSENT) logp("fichier refusé : ", sp_state_name(r[1]));
    if (0) {
#else
    if (r[1] == SP_INIT_LOADED) {
#endif
        if (panel_prefs_decode(ui, r + 8, SP_EPPF) < 0) { dead(p, ui, "record initial refusé par le décodeur"); return -1; }
        ui->prefs_status = PREFS_SAVED;
    } else if (r[1] == SP_INIT_ABSENT) {
        ui->prefs_status = PREFS_PENDING; ui->prefs_dirty = 1;   /* comme le module de GPT : rien n'est écrit sans demande */
    } else {
#ifndef SAT_PREFS_GPT_API
        logp("fichier refusé : ", sp_state_name(r[1]));
        ui->prefs_status = PREFS_ERROR;                          /* le travailleur n'écrira pas pendant cette vie */
#endif
    }
    int fl = fcntl(p->rfd, F_GETFL);
    if (fl < 0 || fcntl(p->rfd, F_SETFL, fl | O_NONBLOCK)) { dead(p, ui, "O_NONBLOCK"); return -1; }
    logp("travailleur prêt : ", sp_state_name(r[1]));
    return r[1] == SP_INIT_LOADED || r[1] == SP_INIT_ABSENT ? 0 : -1;
}

int sat_prefs_fd(const SatPrefs *p) { return p->alive ? p->rfd : -1; }

static void on_resp(SatPrefs *p, PanelState *ui, const uint8_t *r) {
    uint32_t seq = sp_seq(r);
    if (r[0] != SP_RESP || !sp_reserved_ok(r)) { dead(p, ui, "réponse invalide"); return; }
    p->last_state = r[1];
#ifdef SAT_PREFS_GPT_API
    {   /* GPT décide de l'état affiché ; ici seulement le cycle de vie de la requête en vol */
        int rc = panel_prefs_worker_response(ui, r[1], seq, p->sent_seq, p->in_flight, p->sent);
        if (rc < 0) { dead(p, ui, "réponse refusée par le module de GPT"); return; }
        if (rc == 0) { p->stale_acks++; return; }
        if (r[1] == SP_PENDING_QUOTA) { p->quota_waits++; return; }   /* toujours en vol */
        p->in_flight = 0;
        if (r[1] == SP_OK_SAVED || r[1] == SP_OK_UNCHANGED) p->acks++;
        else if (r[1] != SP_SUPERSEDED) logp("sauvegarde refusée : ", sp_state_name(r[1]));
        return;
    }
#endif
    if (!p->in_flight || seq != p->sent_seq) {
        /* ACK ancien ou remplacé : n'efface RIEN */
        p->stale_acks++;
        if (r[1] != SP_SUPERSEDED) logp("acquittement ignoré (numéro ancien) : ", sp_state_name(r[1]));
        return;
    }
    switch (r[1]) {
    case SP_PENDING_QUOTA:
        p->quota_waits++; ui->prefs_status = PREFS_PENDING;    /* toujours en vol : le travailleur écrira plus tard */
        return;
    case SP_OK_SAVED: case SP_OK_UNCHANGED: {
        p->in_flight = 0; p->acks++;
        uint8_t now[SP_EPPF];
        if (panel_prefs_encode(ui, now) == 0 && !memcmp(now, p->sent, SP_EPPF)) {
            ui->prefs_dirty = 0; ui->prefs_status = PREFS_SAVED;
        } else {
            ui->prefs_status = PREFS_PENDING;                    /* modifié depuis l'envoi : reste à sauvegarder */
        }
        return;
    }
    default:
        p->in_flight = 0;
        logp("sauvegarde refusée : ", sp_state_name(r[1]));
        ui->prefs_status = PREFS_ERROR; ui->prefs_dirty = 1;
    }
}

void sat_prefs_step(SatPrefs *p, PanelState *ui, short revents) {
    /* travailleur absent ou arrêté : l'interface ne doit jamais afficher « en attente »
     * comme si une sauvegarde allait venir */
#ifdef SAT_PREFS_GPT_API
    if (!p->alive) { if (p->configured) ui->prefs_save_requested = 0; return; }   /* état posé par panel_prefs_worker_dead */
#else
    if (!p->alive) { if (p->configured) { ui->prefs_save_requested = 0; if (ui->prefs_dirty) ui->prefs_status = PREFS_ERROR; } return; }
#endif
    if (revents & (POLLIN | POLLHUP | POLLERR)) {
        for (;;) {
            uint8_t r[SP_REC]; ssize_t n = read(p->rfd, r, SP_REC);
            if (n == SP_REC) { on_resp(p, ui, r); if (!p->alive) return; continue; }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) break;
            dead(p, ui, n == 0 ? "fin du canal" : "lecture"); return;
        }
    }
    /* mêmes conditions que le module de GPT : jamais pendant un contact, un PTT ou un chat */
    if (!ui->prefs_save_requested || ui->pointer_down || ui->pressing || ui->chat_send_armed || ui->chat_phase == CHAT_BUSY) return;
#ifdef SAT_PREFS_GPT_API
    if (!panel_prefs_can_save(ui)) { ui->prefs_save_requested = 0; return; }   /* refus permanent (GPT) */
#endif
    if (ui->prefs_status == PREFS_ERROR && p->last_state >= SP_E_VERSION && p->last_state <= SP_E_STALE) {
        ui->prefs_save_requested = 0; return;                    /* fichier refusé : pas de nouvelle tentative */
    }
    uint8_t rec[SP_EPPF];
    ui->prefs_save_requested = 0;
    if (panel_prefs_encode(ui, rec) < 0) { ui->prefs_status = PREFS_ERROR; return; }
    if (p->in_flight && !memcmp(rec, p->sent, SP_EPPF)) return;   /* déjà en route */
    uint8_t r[SP_REC]; p->seq++; if (!p->seq) p->seq = 1;
    sp_pack(r, SP_SAVE, 0, p->seq, rec, 0, 0);
    ssize_t w; do w = write(p->wfd, r, SP_REC); while (w < 0 && errno == EINTR);
    if (w != SP_REC) { dead(p, ui, "écriture du canal"); return; }
    p->in_flight = 1; p->sent_seq = p->seq; memcpy(p->sent, rec, SP_EPPF);
#ifdef SAT_PREFS_GPT_API
    panel_prefs_worker_sent(ui);
#else
    ui->prefs_status = PREFS_PENDING;
#endif
}

void sat_prefs_stop(SatPrefs *p) { dead(p, NULL, "arrêt demandé"); p->configured = 0; }
