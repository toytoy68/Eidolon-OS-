/* test_tp_compat.c — banc du profil armv7-d16-compat (Claude, 30/12/2026).
 * QEMU entretient TPIDRURO ; pour exercer la voie « noyau 2.6.29 sans HWCAP_TLS »,
 * la variante liée avec banc_no_hwcap_tls.S (-Wl,-e,_banc_start) efface le bit
 * HWCAP_TLS de l'auxv avant le _start de musl.
 * Vérifie : voie choisie (__a_gettp_ptr), errno, variable __thread dans deux fils,
 * pthread_self cohérent. Sortie : « voie=kuser|cp15 … OK », code 0. */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <ucontext.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include <unistd.h>

extern uintptr_t __a_gettp_ptr;   /* caché dans libc.a, lisible en liaison statique */
static __thread int tl = 7;

/* v2 (retour A70S : SIGSEGV sans sortie) : étapes sur stderr par write() brut et
 * gestionnaire de faute qui n'utilise ni errno ni TLS (même principe que sat-probe 0.4) */
static void raw(const char *m) { size_t n = 0; while (m[n]) n++; (void)!write(2, m, n); }
static void hex(unsigned long v) { char b[11] = "0x"; for (int i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15]; b[10] = 0; raw(b); }
static void step(const char *m) { raw("etape="); raw(m); raw("\n"); }
static void on_crash(int sig, siginfo_t *si, void *c) {
    ucontext_t *uc = c;
    raw("PLANTAGE signal="); hex((unsigned long)sig); raw(" adresse="); hex((unsigned long)si->si_addr);
    raw(" pc="); hex(uc->uc_mcontext.arm_pc); raw(" lr="); hex(uc->uc_mcontext.arm_lr); raw("\n");
    _exit(128 + sig);
}

static void *worker(void *a) {
    step("fil_debut");
    tl = (int)(intptr_t)a;                 /* chaque fil a sa copie */
    errno = 0; (void)!read(-1, NULL, 0);   /* errno du fil */
    return (void *)(intptr_t)(errno == EBADF && tl == (int)(intptr_t)a ? 1 : 0);
}

int main(void) {
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_crash; sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGILL, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
    setvbuf(stdout, NULL, _IONBF, 0);
    step("auxv");
    unsigned long hw = getauxval(AT_HWCAP);
    const char *voie = __a_gettp_ptr == 0xffff0fe0u ? "kuser" : "cp15";
    step("errno_principal");
    errno = 0; (void)getauxval(AT_HWCAP2 + 1000);   /* clé absente → errno = ENOENT (cas A70S) */
    int ok = errno == ENOENT;
    step("thread_local_principal"); ok &= tl == 7;
    step("pthread_create");
    pthread_t t[2]; void *res[2];
    for (int i = 0; i < 2; i++) ok &= pthread_create(&t[i], NULL, worker, (void *)(intptr_t)(100 + i)) == 0;
    step("pthread_join");
    for (int i = 0; i < 2; i++) { ok &= pthread_join(t[i], &res[i]) == 0; ok &= res[i] == (void *)1; }
    ok &= tl == 7 && pthread_equal(pthread_self(), pthread_self());
    step("fin");
    printf("hwcap_tls=%d voie=%s errno_tls_fils=%s\n", !!(hw & (1u << 15)), voie, ok ? "OK" : "ÉCHEC");
    return ok ? 0 : 1;
}
