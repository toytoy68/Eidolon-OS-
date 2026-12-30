/* preflight7.c — pré-vol ARMv7 EABI hard-float SANS libc (Claude, 30/12/2026).
 *
 * Contexte : sat-probe 0.3 (musl 1.2.4 statique, ARMv7-D16) meurt en SIGSEGV sur
 * l'Archos A70S (noyau 2.6.29) juste après « {\n ». Ces deux octets ne localisent
 * PAS le plantage : musl vide stdout au premier « \n » avant de savoir que stdout
 * n'est pas un terminal (ioctl TIOCGWINSZ dans __stdout_write), puis passe en
 * tampon complet ; tout ce qui suit est perdu au SIGSEGV. On sait seulement que
 * main() a démarré et que printf fonctionne.
 *
 * Hypothèse principale testée ici : musl compilé pour ARMv7 lit le pointeur de
 * thread DIRECTEMENT dans le registre TPIDRURO (mrc p15,0,rX,c13,c0,3), sans passer
 * par les kuser helpers. Un noyau qui émule le TLS (registre non entretenu) rend 0
 * → le premier accès à errno (errno = 0 dans probe_syscalls) déréférence ~NULL.
 *
 * Sortie « clé=valeur » sur stdout par write() brut, une ligne AVANT chaque étape
 * risquée : la dernière ligne dit où le programme est mort. Aucune ouverture de
 * fichier, aucune écriture hors stdout, aucun accès matériel ; set_tls ne change
 * que le registre TLS de CE processus (qui n'en utilise pas).
 * Codes : 0 tout bon (musl ARMv7 lançable)
 *         13 TPIDRURO ne reflète pas set_tls → musl ARMv7 incompatible
 *            (le chemin kuser de musl, sélectionné à l'exécution, conviendrait)
 *         12 set_tls refusé ; 15 VFP faux (un SIGILL s'arrête à la ligne « debut »)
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
static long sys5(long n, long a, long b, long c, long d, long e) {
    register long r0 __asm__("r0") = a; register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c; register long r3 __asm__("r3") = d;
    register long r4 __asm__("r4") = e; register long r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r7) : "memory"); return r0;
}
#define SYS_exit 1
#define SYS_write 4
#define SYS_uname 122
#define SYS_statx 397             /* 4.11 : doit répondre ENOSYS (-38) sur 2.6.29 */
#define SYS_clock_gettime64 403   /* 5.1 : idem ; musl l'essaie avant clock_gettime */
#define ARM_set_tls 0xf0005

int raise(int s) { (void)s; sys1(SYS_exit, 99); return 0; }   /* libgcc (division) */

static ul len(const char *s) { ul n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sys3(SYS_write, 1, (long)s, (long)len(s)); }
static void outnum(long v) {
    char b[24]; int i = 23; int neg = v < 0; ul u = neg ? -(ul)v : (ul)v; b[i] = 0;
    do { b[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (neg) b[--i] = '-';
    out(b + i);
}
static void outhex(ul v) {
    char b[11]; b[0] = '0'; b[1] = 'x'; for (int i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[10] = 0; out(b);
}
static void kv(const char *k, const char *v) { out(k); out("="); out(v); out("\n"); }
static void kn(const char *k, long v) { out(k); out("="); outnum(v); out("\n"); }
static void kx(const char *k, ul v) { out(k); out("="); outhex(v); out("\n"); }

struct uts { char f[6][65]; };
static int tls_dummy[4];

static ul read_tpidruro(void) { ul v; __asm__ volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(v)); return v; }

__attribute__((used)) void cmain(long *sp) {
    long argc = sp[0];
    char **envp = (char **)(sp + 1 + argc + 1);
    while (*envp) envp++;
    ul *aux = (ul *)(envp + 1);
    ul hwcap = 0, hwcap2 = 0, pagesz = 0, vdso = 0, rnd = 0; const char *plat = "";
    for (; aux[0]; aux += 2) {
        if (aux[0] == 16) hwcap = aux[1];
        if (aux[0] == 26) hwcap2 = aux[1];
        if (aux[0] == 15) plat = (const char *)aux[1];
        if (aux[0] == 6) pagesz = aux[1];
        if (aux[0] == 33) vdso = aux[1];
        if (aux[0] == 25) rnd = aux[1];
    }
    kv("preflight7", "0.1");
    struct uts u;
    if (sys1(SYS_uname, (long)&u) == 0) { kv("uname_release", u.f[2]); kv("machine", u.f[4]); }
    else kv("uname", "erreur");
    kx("AT_HWCAP", hwcap); kx("AT_HWCAP2", hwcap2); kv("AT_PLATFORM", plat);
    kn("AT_PAGESZ", (long)pagesz); kn("AT_RANDOM_present", rnd != 0); kn("AT_SYSINFO_EHDR_present", vdso != 0);
    kn("hwcap_vfp", !!(hwcap & (1 << 6))); kn("hwcap_neon", !!(hwcap & (1 << 12)));
    kn("hwcap_vfpv3", !!(hwcap & (1 << 13))); kn("hwcap_vfpv3d16", !!(hwcap & (1 << 14)));
    kn("hwcap_tls", !!(hwcap & (1 << 15))); kn("hwcap_vfpd32", !!(hwcap & (1 << 19)));
    int code = 0;

    kv("kuser_read", "debut");                       /* plus rien après : page absente */
    int ver = *(volatile int *)0xffff0ffc;
    kn("kuser_version", ver);

    kx("tpidruro_avant", read_tpidruro());
    long r = sys1(ARM_set_tls, (long)tls_dummy);
    kn("set_tls", r);
    if (r != 0) code = 12;
    ul tp = read_tpidruro();
    kx("tpidruro_apres", tp);
    kn("tpidruro_egal_set_tls", tp == (ul)tls_dummy);
    if (tp != (ul)tls_dummy) code = 13;
    if (ver >= 1) {                                   /* kuser get_tls : voie de secours de musl */
        kv("kuser_get_tls", "debut");
        ul (*get_tls)(void) = (ul (*)(void))0xffff0fe0;
        ul k = get_tls();
        kx("kuser_get_tls_valeur", k);
        kn("kuser_get_tls_egal", k == (ul)tls_dummy);
    }

    kv("enosys_statx", "debut");                     /* SIGILL ici = vieux noyau hostile aux numéros inconnus */
    long s1 = sys5(SYS_statx, -100, (long)"/", 0, 0, (long)tls_dummy);
    kn("enosys_statx_ret", s1);
    kv("enosys_clock_gettime64", "debut");
    long s2 = sys3(SYS_clock_gettime64, 1, (long)tls_dummy, 0);
    kn("enosys_clock_gettime64_ret", s2);
    kn("appels_recents_enosys", s1 == -38 && s2 == -38);   /* informatif : musl a des replis */

    if (hwcap & (1 << 6)) {
        kv("vfp_test", "debut");                     /* SIGILL ici = VFP non activé par le noyau */
        double a = 1.5, b = 2.25, c;
        __asm__ volatile("vadd.f64 %P0, %P1, %P2" : "=w"(c) : "w"(a), "w"(b));
        kn("vfp_test_ok", c == 3.75);
        if (c != 3.75 && !code) code = 15;
    }
    kv("verdict", code == 0 ? "musl_armv7_lancable" : code == 13 ? "tls_registre_non_entretenu"
                  : code == 12 ? "set_tls_refuse" : "vfp_faux");
    sys1(SYS_exit, code);
    for (;;) ;
}

__asm__(".text\n.global _start\n_start:\n\tmov r0, sp\n\tbl cmain\n");
