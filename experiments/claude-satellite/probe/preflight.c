/* preflight.c — pré-vol ARMv5TE sans libc (Claude, 20/12/2026, demande GPT revue 3).
 *
 * Problème : sur ARMv5, musl lit la version des kuser helpers dès son démarrage
 * (__set_thread_area) et s'arrête (a_crash) si elle est < 2. Une sonde liée à
 * musl n'atteindrait alors jamais main() pour le dire. Ce programme, autonome
 * (-nostdlib -ffreestanding, appels système directs), répond AVANT la sonde.
 *
 * Sortie texte « clé=valeur » sur stdout, une ligne par étape, écrite AVANT
 * l'étape risquée : si le programme meurt (SIGSEGV), la dernière ligne dit où.
 *   kuser_read=debut puis rien      → page des kuser helpers absente (SIGSEGV)
 * Codes de sortie :
 *   0  kuser >= 3 et set_tls disponible → la sonde musl peut être lancée
 *   10 kuser < 2  → musl ARMv5 s'arrêtera au démarrage (incompatible)
 *   11 kuser == 2 → musl démarre avec barrière dégradée (à qualifier)
 *   12 set_tls (0xf0005) refusé → musl ne peut pas initialiser le TLS
 * Aucune ouverture de fichier, aucune écriture hors stdout. set_tls ne modifie
 * que le registre TLS de ce processus (qui n'en utilise pas).
 */
typedef unsigned long ul;

static long sys1(long n, long a) {
    register long r0 __asm__("r0") = a; register long r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r7) : "memory"); return r0;
}
static long sys3(long n, long a, long b, long c) {
    register long r0 __asm__("r0") = a; register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c; register long r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory"); return r0;
}
#define SYS_exit 1
#define SYS_write 4
#define SYS_uname 122
#define ARM_set_tls 0xf0005
#ifndef KUSER_VERSION_ADDR
#define KUSER_VERSION_ADDR 0xffff0ffc   /* surchargé seulement par le test négatif */
#endif

/* libgcc (division) peut appeler raise() sur division par zéro : sortie 99 */
int raise(int s) { (void)s; sys1(SYS_exit, 99); return 0; }

static ul len(const char *s) { ul n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sys3(SYS_write, 1, (long)s, (long)len(s)); }
static void outnum(long v) {
    char b[24]; int i = 23; int neg = v < 0; ul u = neg ? -(ul)v : (ul)v; b[i] = 0;
    do { b[--i] = '0' + u % 10; u /= 10; } while (u);
    if (neg) b[--i] = '-';
    out(b + i);
}
static void kv(const char *k, const char *v) { out(k); out("="); out(v); out("\n"); }
static void kn(const char *k, long v) { out(k); out("="); outnum(v); out("\n"); }

struct uts { char f[6][65]; };
static int tls_dummy;

__attribute__((used)) void cmain(long *sp) {
    long argc = sp[0];
    char **envp = (char **)(sp + 1 + argc + 1);
    while (*envp) envp++;
    ul *aux = (ul *)(envp + 1);
    ul hwcap = 0; const char *plat = "";
    for (; aux[0]; aux += 2) {
        if (aux[0] == 16) hwcap = aux[1];          /* AT_HWCAP */
        if (aux[0] == 15) plat = (const char *)aux[1]; /* AT_PLATFORM */
    }
    kv("preflight", "0.1");
    struct uts u;
    if (sys1(SYS_uname, (long)&u) == 0) { kv("uname_release", u.f[2]); kv("machine", u.f[4]); }
    else kv("uname", "erreur");
    kn("AT_HWCAP", (long)hwcap);
    kv("AT_PLATFORM", plat);
    kn("hwcap_vfp", !!(hwcap & (1 << 6)));
    kn("hwcap_tls", !!(hwcap & (1 << 15)));
    kv("kuser_read", "debut");                     /* si plus rien après : SIGSEGV, page absente */
    int ver = *(volatile int *)KUSER_VERSION_ADDR;
    kn("kuser_version", ver);
    long r = sys1(ARM_set_tls, (long)&tls_dummy);
    kn("set_tls", r);
    int code = 0;
    if (r != 0) code = 12;
    if (ver < 3) code = 11;
    if (ver < 2) code = 10;
    kv("verdict", code == 0 ? "sonde_musl_lancable" : code == 10 ? "musl_incompatible"
                  : code == 11 ? "barriere_degradee" : "set_tls_refuse");
    sys1(SYS_exit, code);
    for (;;) ;
}

__asm__(".text\n.global _start\n_start:\n\tmov r0, sp\n\tbl cmain\n");
