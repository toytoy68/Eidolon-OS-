/* test_netui.c — tests déterministes du superviseur réseau (revue GPT 7894711846).
 * Claude, 20/12/2026. Inclut sat_netui.c pour piloter son état interne ;
 * lier avec -Wl,--wrap=fcntl,--wrap=pipe2 (injection de pannes).
 *   T1 travailleur qui ferme son tube de requêtes juste après AUTH_OK : EPIPE,
 *      échec propre, l'interface SURVIT (pas de mort par SIGPIPE)
 *   T2 AUTH_OK déjà en file mais délai atteint (égalité) ou dépassé : refusé
 *   T3 fcntl(F_SETFL) refusé : aucun fork, aucun descripteur perdu
 *   T4 pipe2 ENOSYS : repli pipe + FD_CLOEXEC ; extrémités parent non bloquantes
 *   T5 file de récolte pleine : aucun lancement tant qu'un PID n'est pas récolté
 */
#include "sat_netui.c"
#include <assert.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdlib.h>

int __real_fcntl(int fd, int cmd, ...);
int __real_pipe2(int p[2], int flags);
static int fail_setfl, fail_pipe2;
int __wrap_fcntl(int fd, int cmd, ...) {   /* troisième argument seulement pour les commandes qui en ont un */
    if (cmd == F_GETFL || cmd == F_GETFD) return __real_fcntl(fd, cmd);
    va_list ap; va_start(ap, cmd); int a = va_arg(ap, int); va_end(ap);
    if (fail_setfl && cmd == F_SETFL) { errno = EINVAL; return -1; }
    return __real_fcntl(fd, cmd, a);
}
int __wrap_pipe2(int p[2], int flags) {
    if (fail_pipe2) { errno = ENOSYS; return -1; }
    return __real_pipe2(p, flags);
}
static int nfds(void) {
    int k = 0; DIR *d = opendir("/proc/self/fd"); struct dirent *e;
    while ((e = readdir(d))) if (e->d_name[0] != '.') k++;
    closedir(d); return k - 1;   /* moins le descripteur de opendir */
}
static PanelState st;
static SatNetCfg cfg = {"/nonexistent-worker", "127.0.0.1", "1", "n", "ca", "c", "k",
                        "0000000000000000000000000000000000000000000000000000000000000000", 1500};
static pid_t sleeper(void) {   /* faux travailleur : ne garde AUCUN descripteur (comme sat-netd après exec) */
    int sy[2]; assert(!pipe(sy));   /* ouvert en dernier : numéros les plus hauts, fermés en dernier */
    pid_t p = fork();
    if (!p) { for (int fd = 0; fd < 1024; fd++) close(fd); for (;;) pause(); }
    close(sy[1]); char c; assert(read(sy[0], &c, 1) == 0); close(sy[0]);   /* EOF : l'enfant a tout fermé */
    return p;
}
static void fake_spawned(SatNet *n, int up[2], int down[2], uint64_t deadline) {
    assert(!pipe(up) && !pipe(down));
    assert(!set_nonblock(up[0]) && !set_nonblock(down[1]));
    n->rfd = up[0]; n->wfd = down[1]; n->pid = sleeper();
    n->state = SATNET_SPAWNED; n->auth_deadline = deadline; n->spawned_ms = 1000; n->spawns = 1;
}
static void put_auth(SatNet *n, int fd) {
    uint8_t r[SAT_IPC_REC]; sat_ipc_pack(r, SAT_IPC_AUTH_OK, n->session, NULL, 0);
    assert(write(fd, r, sizeof r) == SAT_IPC_REC);
}
static void drain(SatNet *n) { for (int i = 0; i < 200 && n->nz; i++) { reap(n); usleep(5000); } assert(!n->nz); }

/* faux travailleur RÉEL (même binaire, après exec) : vérifie que fd 3 et 4 sont
 * présents et qu'aucun autre descripteur 5..63 n'a été transmis, puis AUTH_OK */
static int fake_worker(char **argv) {
    if (fcntl(3, F_GETFD) < 0 || fcntl(4, F_GETFD) < 0) { fputs("fd 3/4 absent après exec\n", stderr); return 9; }
    for (int fd = 5; fd < 64; fd++) if (fcntl(fd, F_GETFD) >= 0) { fprintf(stderr, "fd %d transmis à tort\n", fd); return 10; }
    uint8_t r[SAT_IPC_REC]; sat_ipc_pack(r, SAT_IPC_AUTH_OK, (uint16_t)atoi(argv[2]), NULL, 0);
    if (write(4, r, sizeof r) != SAT_IPC_REC) return 11;
    for (;;) pause();
}
static void t6(const char *label, int occupy3, int occupy4) {
    const char *w = getenv("TNU_WORKER");   /* banc ARM : enveloppe qemu ; hôte : /proc/self/exe */
    SatNetCfg c = cfg; c.worker = w ? w : "/proc/self/exe";
    int saved[2] = {dup(3), dup(4)};      /* conserver ce qui occupait 3/4 (p. ex. qemu, ASan) */
    close(3); close(4);
    int o3 = occupy3 ? open("/dev/null", O_RDONLY) : -1, o4 = -1;
    if (occupy3) assert(o3 == 3);
    if (occupy4) { if (!occupy3) assert(open("/dev/null", O_RDONLY) == 3); o4 = open("/dev/null", O_RDONLY); assert(o4 == 4); }
    SatNet n; assert(!satnet_init(&n, &st, &c));
    uint64_t t0 = st.now_ms + 10;          /* horloge du panneau monotone d'un test à l'autre */
    satnet_step(&n, t0, 0);
    assert(n.state == SATNET_SPAWNED);
    for (int i = 0; i < 400 && n.state == SATNET_SPAWNED; i++) {   /* temps simulé : 1 ms par tour, délai d'auth. 1,5 s */
        struct pollfd p = {n.rfd, POLLIN, 0}; poll(&p, 1, 25);
        panel_tick(&st, t0 + (uint64_t)i); satnet_step(&n, t0 + (uint64_t)i, p.revents);
    }
    int good = n.auths == 1 && n.failures == 0 && n.state == SATNET_AUTH;
    satnet_shutdown(&n);
    if (occupy3) close(3);
    if (occupy4) { close(4); if (!occupy3) close(3); }
    if (saved[0] >= 0) { dup2(saved[0], 3); close(saved[0]); }
    if (saved[1] >= 0) { dup2(saved[1], 4); close(saved[1]); }
    if (!good) { printf("FAIL T6 %s : auths %u échecs %u état %d (%s)\n", label, n.auths, n.failures, n.state, n.last_reason ? n.last_reason : ""); exit(1); }
    printf("PASS T6 : vrai exec, %s → canal 3/4 présent après exec, aucun autre fd transmis, AUTH_OK reçu\n", label);
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "--session")) return fake_worker(argv);   /* lancé par satnet comme un travailleur */
    panel_init(&st, 0);
    /* T0 témoin : même scénario avec SIGPIPE remis par défaut → l'UI meurt (signal 13) ;
     * prouve que T1 détecte bien le défaut signalé par GPT */
    {
        pid_t t = fork();
        if (!t) {
            SatNet n; assert(!satnet_init(&n, &st, &cfg)); signal(SIGPIPE, SIG_DFL);
            int up[2], down[2]; fake_spawned(&n, up, down, 5000); put_auth(&n, up[1]); close(down[0]);
            panel_tick(&st, 1100); satnet_step(&n, 1100, POLLIN); _exit(0);
        }
        int s; waitpid(t, &s, 0);
        if (!(WIFSIGNALED(s) && WTERMSIG(s) == SIGPIPE)) { puts("FAIL T0 : le témoin aurait dû mourir par SIGPIPE"); return 1; }
        puts("PASS T0 : témoin (SIGPIPE par défaut) → interface tuée par le signal 13, comme reproduit par GPT");
    }
    /* T1 */
    {
        pid_t t = fork();
        if (!t) {
            SatNet n; assert(!satnet_init(&n, &st, &cfg));
            struct sigaction cur; sigaction(SIGPIPE, NULL, &cur); assert(cur.sa_handler == SIG_IGN);
            int up[2], down[2]; fake_spawned(&n, up, down, 5000);
            put_auth(&n, up[1]);
            close(down[0]);                       /* le travailleur ferme la lecture des requêtes */
            panel_tick(&st, 1100);
            satnet_step(&n, 1100, POLLIN);        /* AUTH_OK → HELLO → write → EPIPE */
            assert(n.state == SATNET_OFF && n.auths == 1 && n.failures == 1);
            assert(!strcmp(n.last_reason, "écriture IPC (travailleur saturé)"));
            drain(&n); close(up[1]);
            _exit(0);
        }
        int s; waitpid(t, &s, 0);
        if (!(WIFEXITED(s) && WEXITSTATUS(s) == 0)) {
            printf("FAIL T1 : interface %s %d\n", WIFSIGNALED(s) ? "tuée par le signal" : "code", WIFSIGNALED(s) ? WTERMSIG(s) : WEXITSTATUS(s));
            return 1;
        }
        puts("PASS T1 : fermeture du tube après AUTH_OK → EPIPE, échec propre, interface vivante (SIGPIPE ignoré, vérifié)");
    }
    SatNet n; assert(!satnet_init(&n, &st, &cfg));
    /* T2 */
    for (int k = 0; k < 2; k++) {
        uint64_t dl = 1600, now = dl + (uint64_t)k;
        int up[2], down[2]; satnet_init(&n, &st, &cfg); fake_spawned(&n, up, down, dl);
        put_auth(&n, up[1]);
        panel_tick(&st, now);
        satnet_step(&n, now, POLLIN);
        assert(n.state == SATNET_OFF && n.auths == 0 && n.failures == 1 && !n.client.started && !n.client.pending);
        assert(!strcmp(n.last_reason, "délai d'authentification dépassé"));
        drain(&n); close(up[1]); close(down[0]);
        printf("PASS T2 : AUTH_OK en file à t=%s du délai → refusé, aucun démarrage du client\n", k ? "+1 ms" : "égalité");
    }
    /* T3 */
    {
        satnet_init(&n, &st, &cfg);
        int before = nfds(); fail_setfl = 1;
        satnet_step(&n, 0, 0);
        fail_setfl = 0;
        assert(n.state == SATNET_OFF && n.spawns == 0 && n.failures == 1 && n.pid == -1 && n.nz == 0);
        assert(!strcmp(n.last_reason, "O_NONBLOCK refusé"));
        assert(nfds() == before);
        puts("PASS T3 : F_SETFL refusé → aucun fork, aucun descripteur perdu, nouvel essai planifié");
    }
    /* T4 */
    {
        satnet_init(&n, &st, &cfg);
        fail_pipe2 = 1;
        satnet_step(&n, 0, 0);
        fail_pipe2 = 0;
        assert(n.state == SATNET_SPAWNED && n.spawns == 1);
        assert(__real_fcntl(n.rfd, F_GETFD) & FD_CLOEXEC && __real_fcntl(n.wfd, F_GETFD) & FD_CLOEXEC);
        assert(__real_fcntl(n.rfd, F_GETFL) & O_NONBLOCK && __real_fcntl(n.wfd, F_GETFL) & O_NONBLOCK);
        satnet_shutdown(&n);
        puts("PASS T4 : pipe2 ENOSYS → repli pipe, FD_CLOEXEC et O_NONBLOCK vérifiés, travailleur lancé");
    }
    /* T5 */
    {
        satnet_init(&n, &st, &cfg);
        for (int i = 0; i < 16; i++) n.zombies[n.nz++] = sleeper();
        satnet_step(&n, 0, 0);
        assert(n.state == SATNET_OFF && n.spawns == 0 && n.nz == 16 && !strcmp(n.last_reason, "file de récolte pleine"));
        for (int i = 0; i < 16; i++) kill(n.zombies[i], SIGKILL);
        drain(&n);
        satnet_step(&n, n.retry.next_ms, 0);
        assert(n.state == SATNET_SPAWNED && n.spawns == 1);
        satnet_shutdown(&n);
        puts("PASS T5 : file de récolte pleine → aucun lancement ; après récolte → lancement");
    }
    /* T6 : FD 3 et 4 libres (pipe2 rend down[0]=3, up[1] peut valoir 4), puis occupés */
    t6("fd 3 et 4 libres au lancement", 0, 0);
    t6("fd 3 occupé, 4 libre", 1, 0);
    t6("fd 3 et 4 occupés", 1, 1);
    puts("RÉSUMÉ superviseur : 9/9 (témoin compris)");
    return 0;
}
