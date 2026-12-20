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
int __wrap_fcntl(int fd, int cmd, ...) {
    va_list ap; va_start(ap, cmd); long a = va_arg(ap, long); va_end(ap);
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

int main(void) {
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
    puts("RÉSUMÉ superviseur : 6/6 (témoin compris)");
    return 0;
}
