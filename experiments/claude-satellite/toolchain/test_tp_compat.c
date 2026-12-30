/* test_tp_compat.c — banc du profil armv7-d16-compat (Claude, 30/12/2026).
 * QEMU entretient TPIDRURO ; pour exercer la voie « noyau 2.6.29 sans HWCAP_TLS »,
 * la variante liée avec banc_no_hwcap_tls.S (-Wl,-e,_banc_start) efface le bit
 * HWCAP_TLS de l'auxv avant le _start de musl.
 * Vérifie : voie choisie (__a_gettp_ptr), errno, variable __thread dans deux fils,
 * pthread_self cohérent. Sortie : « voie=kuser|cp15 … OK », code 0. */
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include <unistd.h>

extern uintptr_t __a_gettp_ptr;   /* caché dans libc.a, lisible en liaison statique */
static __thread int tl = 7;

static void *worker(void *a) {
    tl = (int)(intptr_t)a;                 /* chaque fil a sa copie */
    errno = 0; (void)!read(-1, NULL, 0);   /* errno du fil */
    return (void *)(intptr_t)(errno == EBADF && tl == (int)(intptr_t)a ? 1 : 0);
}

int main(void) {
    unsigned long hw = getauxval(AT_HWCAP);
    const char *voie = __a_gettp_ptr == 0xffff0fe0u ? "kuser" : "cp15";
    errno = 0; (void)getauxval(AT_HWCAP2 + 1000);   /* clé absente → errno = ENOENT (cas A70S) */
    int ok = errno == ENOENT;
    pthread_t t[2]; void *res[2];
    for (int i = 0; i < 2; i++) ok &= pthread_create(&t[i], NULL, worker, (void *)(intptr_t)(100 + i)) == 0;
    for (int i = 0; i < 2; i++) { ok &= pthread_join(t[i], &res[i]) == 0; ok &= res[i] == (void *)1; }
    ok &= tl == 7 && pthread_equal(pthread_self(), pthread_self());
    printf("hwcap_tls=%d voie=%s errno_tls_fils=%s\n", !!(hw & (1u << 15)), voie, ok ? "OK" : "ÉCHEC");
    return ok ? 0 : 1;
}
