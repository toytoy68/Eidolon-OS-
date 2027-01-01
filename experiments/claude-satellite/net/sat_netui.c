/* sat_netui.c — voir sat_netui.h (Claude, 20/12/2026). */
#define _GNU_SOURCE
#include "sat_netui.h"
#include "sat_ipc.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void logm(const char *a, const char *b) { fprintf(stderr, "[réseau] %s%s\n", a, b ? b : ""); }

static void reap(SatNet *n) {
    for (int i = 0; i < n->nz;) {
        int st; pid_t r = waitpid(n->zombies[i], &st, WNOHANG);
        if (r == n->zombies[i] || (r < 0 && errno == ECHILD)) {
            n->zombies[i] = n->zombies[--n->nz]; n->reaped++;
        } else i++;
    }
}

static void kill_worker(SatNet *n) {
    if (n->pid > 0) {
        kill(n->pid, SIGKILL);                 /* jamais d'attente bloquante ici */
        if (n->nz < (int)(sizeof n->zombies / sizeof n->zombies[0])) n->zombies[n->nz++] = n->pid;
        n->pid = -1;
    }
    if (n->rfd >= 0) close(n->rfd);
    if (n->wfd >= 0) close(n->wfd);
    n->rfd = n->wfd = -1;
}

static void fail(SatNet *n, uint64_t now, const char *why) {
    sat_client_close(&n->client);              /* panneau hors ligne, pending effacé */
    kill_worker(n);
    n->state = SATNET_OFF; n->failures++; n->last_reason = why;
    sat_retry_failed(&n->retry, now);
    char b[64]; snprintf(b, sizeof b, " → arrêt du travailleur, nouvel essai dans %llu ms",
                         (unsigned long long)(n->retry.next_ms - now));
    logm(why, b);
    reap(n);
}

int satnet_init(SatNet *n, PanelState *panel, const SatNetCfg *cfg) {
    memset(n, 0, sizeof *n);
    struct sigaction sa, cur; memset(&sa, 0, sizeof sa); sa.sa_handler = SIG_IGN; sigemptyset(&sa.sa_mask);
    if (sigaction(SIGPIPE, &sa, NULL) || sigaction(SIGPIPE, NULL, &cur) || cur.sa_handler != SIG_IGN) {
        logm("SIGPIPE non neutralisé : mode réseau refusé", NULL); return -1;
    }
    n->cfg = *cfg; n->panel = panel; n->rfd = n->wfd = -1; n->pid = -1;
    sat_client_init(&n->client, panel);
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    n->session = (uint16_t)((t.tv_nsec ^ getpid()) | 1);
    return 0;
}

int satnet_fd(const SatNet *n) { return n->state == SATNET_OFF ? -1 : n->rfd; }

int satnet_timeout(const SatNet *n, uint64_t now) {
    if (n->state == SATNET_OFF) return n->retry.next_ms > now ? (int)(n->retry.next_ms - now > 100 ? 100 : n->retry.next_ms - now) : 0;
    return 50;   /* délais client (2 s), ping (1 s) et auth. vérifiés au moins toutes les 50 ms */
}

/* pipe2 (noyau ≥ 2.6.27) ; repli pipe + FD_CLOEXEC vérifié si ENOSYS/EINVAL */
static int mkpipe(int p[2]) {
    if (!pipe2(p, O_CLOEXEC)) return 0;
    if (errno != ENOSYS && errno != EINVAL) return -1;
    if (pipe(p)) return -1;
    if (fcntl(p[0], F_SETFD, FD_CLOEXEC) || fcntl(p[1], F_SETFD, FD_CLOEXEC)) { close(p[0]); close(p[1]); return -1; }
    return 0;
}
static int set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL);
    return fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) ? -1 : 0;
}
static void closep(int a[2], int b[2]) { close(a[0]); close(a[1]); close(b[0]); close(b[1]); }

static void spawn(SatNet *n, uint64_t now) {
    int down[2], up[2];
    if (n->nz >= (int)(sizeof n->zombies / sizeof n->zombies[0])) {   /* ne jamais perdre un PID à récolter */
        sat_retry_failed(&n->retry, now); n->last_reason = "file de récolte pleine";
        logm("file de récolte pleine : lancement différé", NULL); return;
    }
    if (mkpipe(down)) { fail(n, now, "tube"); return; }
    if (mkpipe(up)) { close(down[0]); close(down[1]); fail(n, now, "tube"); return; }
    /* extrémités PARENT non bloquantes AVANT fork, vérifiées : sinon aucun lancement */
    if (set_nonblock(down[1]) || set_nonblock(up[0])) { closep(down, up); fail(n, now, "O_NONBLOCK refusé"); return; }
    n->session = (uint16_t)(n->session + 2) | 1;   /* nouvelle session : une réponse ancienne ne peut pas correspondre */
    char sess[8], setup[12];
    snprintf(sess, sizeof sess, "%u", n->session); snprintf(setup, sizeof setup, "%u", n->cfg.setup_ms);
    char *av[] = {(char *)n->cfg.worker, "--session", sess, "--setup-ms", setup, (char *)n->cfg.ip, (char *)n->cfg.port,
                  (char *)n->cfg.name, (char *)n->cfg.ca, (char *)n->cfg.cert, (char *)n->cfg.key, (char *)n->cfg.pin, NULL};
    pid_t p = fork();
    if (p < 0) { closep(down, up); fail(n, now, "fork"); return; }
    if (p == 0) {   /* enfant : uniquement des appels sûrs après fork */
        /* Revue GPT 7895640894 : une source peut DÉJÀ valoir 3 ou 4 (fd libres
         * au lancement) ; dup2(3,3) ne retire pas FD_CLOEXEC et le canal
         * disparaîtrait à exec. Copies d'abord hors de la plage 0..9 (aucune
         * collision possible), puis dup2 vers 3 et 4, FD_CLOEXEC retiré et
         * VÉRIFIÉ, et tout le reste fermé : rien d'autre n'est transmis. */
        int in = fcntl(down[0], F_DUPFD, 10), out = fcntl(up[1], F_DUPFD, 10);
        if (in < 0 || out < 0 || dup2(in, SAT_IPC_FD_IN) != SAT_IPC_FD_IN || dup2(out, SAT_IPC_FD_OUT) != SAT_IPC_FD_OUT) _exit(127);
        if (fcntl(SAT_IPC_FD_IN, F_SETFD, 0) || fcntl(SAT_IPC_FD_OUT, F_SETFD, 0) ||
            fcntl(SAT_IPC_FD_IN, F_GETFD) != 0 || fcntl(SAT_IPC_FD_OUT, F_GETFD) != 0) _exit(127);
        for (int fd = 5; fd < 1024; fd++) close(fd);
        signal(SIGPIPE, SIG_DFL);   /* le travailleur gère lui-même SIGPIPE */
        /* tablettes mono-cœur (Archos, Tegra 2 chargé) : la crypto du travailleur
         * passe après l'interface dans l'ordonnanceur */
        if (nice(10) < 0) { /* sans effet si refusé */ }
        execv(av[0], av);
        _exit(127);
    }
    close(down[0]); close(up[1]);
    n->pid = p; n->wfd = down[1]; n->rfd = up[0];
    n->state = SATNET_SPAWNED; n->spawns++; n->spawned_ms = now;
    n->auth_deadline = now + n->cfg.setup_ms + 500;   /* filet : le travailleur se borne lui-même à setup_ms */
    char b[32]; snprintf(b, sizeof b, "%u", n->session);
    logm("travailleur lancé, session ", b);
}

static void on_record(SatNet *n, uint64_t now, const uint8_t *r) {
    if (sat_ipc_session(r) != n->session) { fail(n, now, "enregistrement d'une autre session"); return; }
    if (!sat_ipc_valid(r)) { fail(n, now, "enregistrement invalide"); return; }
    switch (r[0]) {
    case SAT_IPC_AUTH_OK:
        if (n->state != SATNET_SPAWNED || r[1]) { fail(n, now, "AUTH_OK inattendu"); return; }
        n->state = SATNET_AUTH; n->auths++;
        sat_client_start(&n->client, now);    /* panneau toujours hors ligne jusqu'à WELCOME */
        { char b[32]; snprintf(b, sizeof b, "%llu ms", (unsigned long long)(now - n->spawned_ms)); logm("authentifié (TLS 1.3 mTLS + SPKI) en ", b); }
        return;
    case SAT_IPC_RESP: {
        SatFrame f;
        if (n->state != SATNET_AUTH || !n->client.pending) { fail(n, now, "réponse non sollicitée"); return; }
        if (r[1] < SAT_HEADER || sat_wire_size(r + 4) != r[1] || sat_decode(r + 4, r[1], &f)) { fail(n, now, "trame EDL1 invalide"); return; }
        unsigned type = n->client.pending; int was = n->panel->connected;
        if (sat_client_accept(&n->client, now, &f)) { fail(n, now, "réponse EDL1 refusée par le cœur"); return; }
        if (!was && n->panel->connected) { n->welcomes++; logm("WELCOME : panneau connecté", NULL); }
        if (type == SAT_SNAP_GET && n->client.have_clock && n->retry.failures) sat_retry_healthy(&n->retry);
        if (type == SAT_CLOCK_GET && n->client.have_snapshot && n->retry.failures) sat_retry_healthy(&n->retry);
        return;
    }
    case SAT_IPC_ERR: {
        char b[48]; snprintf(b, sizeof b, "erreur du travailleur, code %u", r[1] ? r[4] : 0);
        fail(n, now, n->state == SATNET_SPAWNED ? "échec d'authentification" : "erreur de transport");
        logm("  détail : ", b);
        return;
    }
    default:
        fail(n, now, "type d'enregistrement inconnu");
    }
}

void satnet_step(SatNet *n, uint64_t now, short revents) {
    reap(n);
    if (n->state == SATNET_OFF) {
        if (now >= n->retry.next_ms) spawn(n, now);
        return;
    }
    /* délai d'authentification vérifié AVANT toute lecture : un AUTH_OK déjà en
     * file mais arrivé hors délai (UI retardée) est refusé, égalité comprise */
    if (n->state == SATNET_SPAWNED && now >= n->auth_deadline) { fail(n, now, "délai d'authentification dépassé"); return; }
    /* au plus 4 enregistrements par itération : un travailleur bavard ne peut pas monopoliser l'interface */
    if (revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) {
        for (int k = 0; k < 4 && n->state != SATNET_OFF; k++) {
            uint8_t r[SAT_IPC_REC];
            ssize_t got = read(n->rfd, r, sizeof r);
            if (got == SAT_IPC_REC) { on_record(n, now, r); continue; }
            if (got < 0 && (errno == EAGAIN || errno == EINTR)) break;
            fail(n, now, got == 0 ? "travailleur terminé (EOF)" : got < 0 ? "lecture IPC" : "enregistrement tronqué");
        }
        if (n->state == SATNET_AUTH && n->client.pending == 0) {
            /* un second enregistrement en file sans requête = violation (inondation) */
            uint8_t r[SAT_IPC_REC];
            ssize_t got = read(n->rfd, r, sizeof r);
            if (got > 0 || got == 0) { fail(n, now, got == 0 ? "travailleur terminé (EOF)" : "enregistrement en trop"); return; }
        }
    }
    if (n->state != SATNET_AUTH) return;
    SatFrame f;
    int late = n->client.pending && now >= n->client.deadline;
    int q = sat_client_next(&n->client, now, &f);   /* inclut sat_client_check (délais, cohérence) */
    if (q < 0) { fail(n, now, late ? "délai de requête dépassé" : "cœur EDL1 : fermeture"); return; }
    if (q == 1) {
        uint8_t w[SAT_WIRE], rec[SAT_IPC_REC];
        size_t len = sat_encode(&f, w);
        if (!len || len > SAT_IPC_DATA) { fail(n, now, "encodage EDL1"); return; }
        sat_ipc_pack(rec, SAT_IPC_REQ, n->session, w, (uint8_t)len);
        if (write(n->wfd, rec, sizeof rec) != (ssize_t)sizeof rec) fail(n, now, "écriture IPC (travailleur saturé)");
    }
}

void satnet_shutdown(SatNet *n) {
    sat_client_close(&n->client);
    kill_worker(n);
    n->state = SATNET_OFF;
    for (int i = 0; i < 50 && n->nz; i++) {   /* fin de programme : ≤ 0,5 s */
        reap(n);
        if (n->nz) { struct timespec d = {0, 10000000}; nanosleep(&d, NULL); }
    }
    fprintf(stderr, "[réseau] bilan : lancés %u, authentifiés %u, WELCOME %u, échecs %u, récoltés %u/%u%s%s\n",
            n->spawns, n->auths, n->welcomes, n->failures, n->reaped, n->spawns,
            n->last_reason ? ", dernier motif : " : "", n->last_reason ? n->last_reason : "");
}
