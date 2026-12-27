/* sat_prefsd.c — travailleur de sauvegarde des préférences (Claude, 27/12/2026).
 *
 * Seul écrivain du fichier EPPF. Délègue TOUT le stockage au module de GPT
 * (prefs/panel_prefs_linux.c : répertoire privé 0700, fichier 0600, tmp + fsync +
 * rename + fsync du répertoire, verrou, pas de réécriture à valeur égale) et le
 * décodage à prefs/panel_prefs.c. Ajoute : revalidation de chaque requête, quota
 * d'écritures effectives à fenêtre glissante monotone, coalescence, classement
 * des erreurs (version inconnue ≠ corruption), et le protocole sat_prefs_ipc.h.
 *
 * Usage : sat-prefsd --dir DOSSIER_ABSOLU [--quota N] [--window-ms MS]
 *   défauts 10 écritures / 3 600 000 ms ; fd 3 lecture, fd 4 écriture.
 * Aucun mkdir, aucun chemin par défaut, aucune écriture au démarrage. */
#define _GNU_SOURCE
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
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>

#define QMAX 64
static uint64_t mono_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static int send_rec(const uint8_t r[SP_REC]) {
    for (;;) {
        ssize_t w = write(SP_FD_OUT, r, SP_REC);
        if (w == SP_REC) return 0;
        if (w < 0 && errno == EINTR) continue;
        return -1;   /* interface partie : on s'arrête */
    }
}
static uint32_t crc32r(const uint8_t *p, size_t n) {
    uint32_t c = UINT32_MAX;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int j = 0; j < 8; j++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return c ^ UINT32_MAX;
}
/* Classement d'un fichier refusé par l'ouverture, en LECTURE seule et sans suivre
 * de lien : version inconnue (magic, longueur, CRC valides) / corruption / non sûr. */
static int classify(const char *dir) {
    char p[512];
    if (snprintf(p, sizeof p, "%s/%s", dir, PANEL_PREFS_FILE) >= (int)sizeof p) return SP_E_UNSAFE;
    struct stat ds;
    if (stat(dir, &ds) || !S_ISDIR(ds.st_mode) || ds.st_uid != geteuid() || (ds.st_mode & 0777) != 0700) return SP_E_UNSAFE;
    int fd = open(p, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return errno == ELOOP ? SP_E_UNSAFE : SP_E_IO;
    struct stat s; uint8_t b[SP_EPPF + 1]; ssize_t n = -1;
    if (!fstat(fd, &s) && S_ISREG(s.st_mode)) n = read(fd, b, sizeof b);
    close(fd);
    if (!S_ISREG(s.st_mode) || s.st_uid != geteuid() || s.st_nlink != 1 || (s.st_mode & 0777) != 0600) return SP_E_UNSAFE;
    if (n != SP_EPPF || memcmp(b, "EPPF", 4)) return SP_E_CORRUPT;
    uint32_t c = (uint32_t)b[60] | (uint32_t)b[61] << 8 | (uint32_t)b[62] << 16 | (uint32_t)b[63] << 24;
    if (c != crc32r(b, 60)) return SP_E_CORRUPT;
    return b[4] != 1 ? SP_E_VERSION : SP_E_CORRUPT;   /* v1 au CRC juste mais refusée : valeurs hors bornes */
}

int main(int argc, char **argv) {
    const char *dir = NULL; unsigned quota = 10; unsigned long window = 3600000ul;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dir") && i + 1 < argc) dir = argv[++i];
        else if (!strcmp(argv[i], "--quota") && i + 1 < argc) quota = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--window-ms") && i + 1 < argc) window = strtoul(argv[++i], NULL, 10);
        else { fprintf(stderr, "usage : sat-prefsd --dir DOSSIER [--quota N] [--window-ms MS]\n"); return 2; }
    }
    if (!dir || dir[0] != '/' || quota < 1 || quota > QMAX || window < 100) { fprintf(stderr, "sat-prefsd : arguments invalides\n"); return 2; }
    signal(SIGPIPE, SIG_IGN);
    if (fcntl(SP_FD_IN, F_GETFD) < 0 || fcntl(SP_FD_OUT, F_GETFD) < 0) return 8;

    PanelState ui; panel_init(&ui, 0);
    PanelPrefsStore st; memset(&st, 0, sizeof st);
    uint8_t r[SP_REC];
    /* contrat : ext4 seulement (rename atomique + fsync du dossier fiables) ; FAT, tmpfs,
     * réseau… sont refusés sans rien ouvrir en écriture. 0xEF53 = ext2/3/4. */
    struct statfs sf;
    if (statfs(dir, &sf) || sf.f_type != 0xEF53) {
        fprintf(stderr, "sat-prefsd : %s n'est pas un système de fichiers ext4\n", dir);
        sp_pack(r, SP_INIT, SP_E_UNSAFE, 0, NULL, 0, 0);
        if (send_rec(r)) return 8;
        for (;;) {   /* reste joignable : chaque demande reçoit « non sûr », rien n'est écrit */
            ssize_t n = read(SP_FD_IN, r, SP_REC);
            if (n < 0 && errno == EINTR) continue;
            if (n != SP_REC) return 0;
            uint32_t q = sp_seq(r); sp_pack(r, SP_RESP, SP_E_UNSAFE, q, NULL, 0, 0);
            if (send_rec(r)) return 8;
        }
    }
    int o = panel_prefs_store_open(&st, &ui, dir);
    int blocked = 0;   /* fichier refusé à l'ouverture : AUCUNE écriture pendant cette vie */
    if (o == 1) sp_pack(r, SP_INIT, SP_INIT_LOADED, 0, st.saved, 0, 0);
    else if (o == 0) sp_pack(r, SP_INIT, SP_INIT_ABSENT, 0, NULL, 0, 0);
    else { blocked = classify(dir); sp_pack(r, SP_INIT, (uint8_t)blocked, 0, NULL, 0, 0); }
    if (send_rec(r)) return 8;

    uint64_t hist[QMAX]; unsigned nh = 0;                 /* instants des écritures effectives */
    int have_pending = 0; uint32_t pend_seq = 0; uint8_t pend[SP_EPPF];
    for (;;) {
        uint64_t now = mono_ms();
        while (nh && now - hist[0] >= window) { memmove(hist, hist + 1, (nh - 1) * sizeof hist[0]); nh--; }
        int tmo = -1;
        if (have_pending && nh >= quota) { uint64_t left = window - (now - hist[0]); tmo = left > 60000 ? 60000 : (int)left + 1; }
        /* une demande en attente et une place libre : écriture différée maintenant */
        int process = have_pending && nh < quota;
        if (!process) {
            struct pollfd pf = {SP_FD_IN, POLLIN, 0};
            int pr = poll(&pf, 1, tmo);
            if (pr < 0 && errno == EINTR) continue;
            if (pr < 0) return 8;
            if (pr == 0) continue;                         /* place libérée : boucle */
            ssize_t n = read(SP_FD_IN, r, SP_REC);
            if (n == 0) break;                             /* interface partie */
            if (n < 0) { if (errno == EINTR) continue; return 8; }
            if (n != SP_REC || r[0] != SP_SAVE || r[1] || !sp_reserved_ok(r) || r[72] || sp_wait(r)) {
                uint8_t e[SP_REC]; sp_pack(e, SP_RESP, SP_E_INVALID, n == SP_REC ? sp_seq(r) : 0, NULL, (uint8_t)nh, 0);
                if (send_rec(e)) return 8;
                continue;
            }
            uint32_t seq = sp_seq(r);
            /* revalidation COMPLÈTE par le décodeur de GPT, sur un état neuf */
            PanelState chk; panel_init(&chk, 0);
            if (panel_prefs_decode(&chk, r + 8, SP_EPPF) < 0) {
                uint8_t e[SP_REC]; sp_pack(e, SP_RESP, SP_E_INVALID, seq, NULL, (uint8_t)nh, 0);
                if (send_rec(e)) return 8;
                continue;
            }
            if (have_pending) {                            /* coalescence : la plus récente gagne */
                uint8_t e[SP_REC]; sp_pack(e, SP_RESP, SP_SUPERSEDED, pend_seq, NULL, (uint8_t)nh, 0);
                if (send_rec(e)) return 8;
            }
            have_pending = 1; pend_seq = seq; memcpy(pend, r + 8, SP_EPPF);
            now = mono_ms();
            while (nh && now - hist[0] >= window) { memmove(hist, hist + 1, (nh - 1) * sizeof hist[0]); nh--; }
        }
        /* traitement de la demande en attente */
        uint8_t out[SP_REC]; int state;
        if (blocked) state = blocked;
        else {
            int same = st.have_saved && !memcmp(st.saved, pend, SP_EPPF);
            if (!same && nh >= quota) {                     /* pas de faux succès : on attend une place */
                uint32_t left = (uint32_t)(window - (now - hist[0]));
                sp_pack(out, SP_RESP, SP_PENDING_QUOTA, pend_seq, NULL, (uint8_t)nh, left);
                if (send_rec(out)) return 8;
                continue;                                  /* reste en attente */
            }
            if (panel_prefs_decode(&ui, pend, SP_EPPF) < 0) state = SP_E_INVALID;
            else {
                panel_request_prefs_save(&ui);
                ui.prefs_save_requested = 1;               /* statut SAVED/PENDING : demande explicite */
                int sv = panel_prefs_store_service(&st, &ui);
                if (sv == 1) {
                    state = same ? SP_OK_UNCHANGED : SP_OK_SAVED;
                    if (!same) hist[nh++] = mono_ms();
                } else if (st.uncertain) { state = SP_E_UNCERTAIN; blocked = SP_E_UNCERTAIN; }
                else if (errno == ESTALE) { state = SP_E_STALE; blocked = SP_E_STALE; }
                else if (errno == EACCES) { state = SP_E_UNSAFE; blocked = SP_E_UNSAFE; }
                else state = SP_E_IO;
            }
        }
        sp_pack(out, SP_RESP, (uint8_t)state, pend_seq, NULL, (uint8_t)nh, 0);
        have_pending = 0;
        if (send_rec(out)) return 8;
    }
    panel_prefs_store_close(&st);
    return 0;
}
