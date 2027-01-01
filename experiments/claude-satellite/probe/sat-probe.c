/* sat-probe.c — sonde LECTURE SEULE pour Eidolon Satellite OS (Claude, 20/12/2026).
 *
 * But : relever sur le noyau EXACT d'une tablette ce dont notre espace
 * utilisateur (musl statique, rendu fbdev/DRM, evdev, ALSA, réseau) a besoin,
 * sans rien modifier. Sortie : JSON sur stdout.
 *
 * Garanties de conception (vérifiables par lecture du code) :
 *  - toute ouverture passe par ro_open(), qui refuse tout mode autre que O_RDONLY ;
 *  - aucun périphérique bloc n'est ouvert (ni /dev/mmcblk…, ni /dev/block/…) :
 *    l'eMMC n'est décrite qu'à travers des attributs texte de /sys et /proc ;
 *  - aucun périphérique de capture n'est ouvert : /dev/dsp, /dev/snd/pcm*,
 *    /dev/video* sont seulement constatés par stat() ; ALSA n'est interrogé que
 *    par l'interface de contrôle (controlC*), en lecture d'informations ;
 *  - framebuffer et evdev : ioctls de LECTURE (GET) uniquement, pas d'EVIOCGRAB,
 *    pas de mmap, pas d'écriture ;
 *  - appels système testés avec des arguments inertes (descripteurs -1,
 *    pointeurs nuls ou tampons locaux) ; les descripteurs créés sont refermés.
 * Cela réduit le risque ; cela ne remplace pas une relecture du code ni le
 * choix d'un appareil sacrifiable.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <sound/asound.h>
#include <drm/drm.h>

#define PROBE_VERSION "0.4"

/* v0.4 (Archos A70S, noyau 2.6.29 : SIGSEGV après « {\n ») : stdout sans tampon,
 * étape courante écrite sur stderr par write() brut AVANT chaque étape, et
 * gestionnaire de plantage (SIGSEGV/SIGBUS/SIGILL/SIGFPE) qui écrit signal,
 * adresse fautive, PC, LR, SP et étape, puis termine (128+signal). Il n'utilise
 * que write/_exit : il marche même si le pointeur de thread de musl est faux.
 * L'adresse du PC se relit avec addr2line sur le binaire reproductible. */
#include <ucontext.h>
static const char *stage = "demarrage";
static void raw_err(const char *s) { size_t n = 0; while (s[n]) n++; (void)!write(2, s, n); }
static void raw_hex(unsigned long v) {
    char b[11] = "0x"; for (int i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[10] = 0; raw_err(b);
}
static void set_stage(const char *s) { stage = s; raw_err("etape="); raw_err(s); raw_err("\n"); }
static void on_crash(int sig, siginfo_t *si, void *ctx) {
    ucontext_t *uc = ctx;
    raw_err("PLANTAGE signal="); raw_err(sig == SIGSEGV ? "SIGSEGV" : sig == SIGBUS ? "SIGBUS" : sig == SIGILL ? "SIGILL" : "SIGFPE");
    raw_err(" code="); raw_hex((unsigned long)si->si_code);
    raw_err(" adresse="); raw_hex((unsigned long)si->si_addr);
#if defined(__arm__)
    raw_err(" pc="); raw_hex(uc->uc_mcontext.arm_pc); raw_err(" lr="); raw_hex(uc->uc_mcontext.arm_lr);
    raw_err(" sp="); raw_hex(uc->uc_mcontext.arm_sp); raw_err(" cpsr="); raw_hex(uc->uc_mcontext.arm_cpsr);
#else
    (void)uc;
#endif
    raw_err(" etape="); raw_err(stage); raw_err("\n");
    _exit(128 + sig);
}
static void install_crash(void) {
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_crash; sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL); sigaction(SIGFPE, &sa, NULL);
}

/* ---------- sortie JSON minimale ---------- */
static int first = 1;
static void jkey(const char *k) { printf("%s\n  \"%s\": ", first ? "" : ",", k); first = 0; }
static void jstr_raw(const char *s) {
    putchar('"');
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') printf("\\%c", c);
        else if (c == '\n') printf("\\n");
        else if (c == '\t') printf("\\t");
        else if (c < 0x20 || c >= 0x7f) printf("\\u%04x", c);
        else putchar(c);
    }
    putchar('"');
}
static void jstr(const char *k, const char *v) { jkey(k); jstr_raw(v); }
static void jnum(const char *k, long long v) { jkey(k); printf("%lld", v); }

/* ---------- ouverture en lecture seule, garde-fou ---------- */
static int ro_open(const char *path, int flags) {
    if ((flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC | O_APPEND))) {
        fprintf(stderr, "sat-probe: ouverture non lecture seule refusée (%s)\n", path);
        abort();
    }
    if (!strncmp(path, "/dev/mmcblk", 11) || !strncmp(path, "/dev/block", 10) ||
        !strncmp(path, "/dev/sd", 7) || !strncmp(path, "/dev/mtd", 8) ||
        !strncmp(path, "/dev/dsp", 8) || !strncmp(path, "/dev/snd/pcm", 12) ||
        !strncmp(path, "/dev/video", 10)) {
        fprintf(stderr, "sat-probe: chemin interdit (%s)\n", path);
        abort();
    }
    return open(path, flags | O_CLOEXEC);
}

/* v0.3 (GT-N5110, Android 4.4) : aucun identifiant matériel unique dans le
 * rapport. Lignes « Serial » de /proc/cpuinfo et paramètres de ligne de commande
 * du type androidboot.serialno=, *mac*=, imei=, uuid= masqués avant sortie. */
static int secret_key(const char *k, size_t n) {
    static const char *bad[] = {"serial", "mac", "imei", "meid", "uuid", "cid", "bdaddr", "btaddr", "hwid", NULL};
    char low[64]; size_t m = n < sizeof low - 1 ? n : sizeof low - 1;
    for (size_t i = 0; i < m; i++) low[i] = (char)(k[i] >= 'A' && k[i] <= 'Z' ? k[i] + 32 : k[i]);
    low[m] = 0;
    for (int i = 0; bad[i]; i++) if (strstr(low, bad[i])) return 1;
    return 0;
}
static void redact(char *buf) {
    /* cpuinfo : « Serial\t\t: 0123… » ; cmdline : « clé=valeur » séparés par des espaces */
    for (char *l = buf; *l;) {
        char *e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
        char *c = memchr(l, ':', len);
        if (c && !memchr(l, '=', (size_t)(c - l)) && secret_key(l, (size_t)(c - l))) for (char *q = c + 1; q < l + len; q++) if (*q != ' ' && *q != '\t') *q = 'x';
        l = e ? e + 1 : l + len;
    }
    for (char *t = buf; *t;) {
        while (*t == ' ' || *t == '\n') t++;
        char *end = t; while (*end && *end != ' ' && *end != '\n') end++;
        char *eq = memchr(t, '=', (size_t)(end - t));
        if (eq && secret_key(t, (size_t)(eq - t))) for (char *q = eq + 1; q < end; q++) *q = 'x';
        t = end;
    }
}
static int redact_next;   /* le prochain read_text masque les identifiants */
static void read_text(const char *k, const char *path, size_t max) {
    char buf[4096];
    if (max >= sizeof buf) max = sizeof buf - 1;
    int fd = ro_open(path, O_RDONLY);
    jkey(k);
    if (fd < 0) { printf("{\"erreur\": "); jstr_raw(strerror(errno)); printf("}"); return; }
    ssize_t n = read(fd, buf, max);
    close(fd);
    if (n < 0) { printf("{\"erreur\": "); jstr_raw(strerror(errno)); printf("}"); return; }
    buf[n] = 0;
    if (redact_next) redact(buf);
    redact_next = 0;
    jstr_raw(buf);
}

/* Ouverture d'un nœud de périphérique : absent (ENOENT/ENXIO/ENODEV) → rien ;
 * autre échec (EACCES, EPERM, EBUSY…) → entrée JSON « erreur », pour ne jamais
 * confondre « absent » et « refusé ». Retourne fd ou -1. */
static int n_open_err;
static int dev_open(const char *p, int flags, int *count) {
    int fd = ro_open(p, flags);
    if (fd >= 0) return fd;
    if (errno == ENOENT || errno == ENXIO || errno == ENODEV) return -1;
    printf("%s\n    {\"dev\": \"%s\", \"ouverture\": ", (*count)++ ? "," : "", p);
    jstr_raw(strerror(errno)); printf("}");
    n_open_err++;
    return -1;
}

static const char *exists(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return "absent";
    if (S_ISCHR(st.st_mode)) return "car";
    if (S_ISBLK(st.st_mode)) return "bloc";
    if (S_ISDIR(st.st_mode)) return "dossier";
    if (S_ISLNK(st.st_mode)) return "lien";
    return "fichier";
}

/* ---------- appels système : présent / ENOSYS / autre ---------- */
static void sys_result(const char *name, long r) {
    int e = errno;
    printf("%s    \"%s\": ", first ? "" : ",\n", name);
    first = 0;
    if (r >= 0) printf("\"présent\"");
    else if (e == ENOSYS) printf("\"ENOSYS\"");
    else { printf("\"présent (errno %d ", e); fputs(strerror(e), stdout); printf(")\""); }
}

static void probe_syscalls(void) {
    char buf[16];
    struct timespec ts;
    long r;
    jkey("syscalls"); printf("{\n"); first = 1;
#ifdef SYS_getrandom
    errno = 0; r = syscall(SYS_getrandom, buf, sizeof buf, 1 /* GRND_NONBLOCK */); sys_result("getrandom", r);
#endif
    /* musl time64 : l'appel historique 32 bits s'appelle SYS_clock_gettime32 */
    (void)ts;
#if defined(SYS_clock_gettime32)
    { int32_t t32[2]; errno = 0; r = syscall(SYS_clock_gettime32, CLOCK_MONOTONIC, t32); sys_result("clock_gettime (32 bits)", r); }
#elif defined(SYS_clock_gettime)
    errno = 0; r = syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts); sys_result("clock_gettime", r);
#endif
#ifdef SYS_clock_gettime64
    { struct { long long s; long long ns; } t64;
      errno = 0; r = syscall(SYS_clock_gettime64, CLOCK_MONOTONIC, &t64); sys_result("clock_gettime64", r); }
#endif
#ifdef SYS_epoll_create1
    errno = 0; r = syscall(SYS_epoll_create1, O_CLOEXEC); sys_result("epoll_create1", r); if (r >= 0) close((int)r);
#endif
#ifdef SYS_pipe2
    { int p[2]; errno = 0; r = syscall(SYS_pipe2, p, O_CLOEXEC); sys_result("pipe2", r);
      if (r >= 0) { close(p[0]); close(p[1]); } }
#endif
#ifdef SYS_eventfd2
    errno = 0; r = syscall(SYS_eventfd2, 0, O_CLOEXEC); sys_result("eventfd2", r); if (r >= 0) close((int)r);
#endif
#ifdef SYS_timerfd_create
    errno = 0; r = syscall(SYS_timerfd_create, CLOCK_MONOTONIC, O_CLOEXEC); sys_result("timerfd_create", r);
    if (r >= 0) close((int)r);
#endif
#ifdef SYS_inotify_init1
    errno = 0; r = syscall(SYS_inotify_init1, O_CLOEXEC); sys_result("inotify_init1", r); if (r >= 0) close((int)r);
#endif
#ifdef SYS_accept4
    errno = 0; r = syscall(SYS_accept4, -1, NULL, NULL, 0); sys_result("accept4", r);
#endif
#ifdef SYS_dup3
    errno = 0; r = syscall(SYS_dup3, -1, -1, 0); sys_result("dup3", r);
#endif
#ifdef SYS_prlimit64
    { unsigned long long old[2]; errno = 0; r = syscall(SYS_prlimit64, 0, 7 /* NOFILE */, NULL, old);
      sys_result("prlimit64", r); }
#endif
#if defined(SYS_ppoll_time32)
    { int32_t t32[2] = {0, 0}; errno = 0; r = syscall(SYS_ppoll_time32, NULL, 0, t32, NULL, 8); sys_result("ppoll (32 bits)", r); }
#elif defined(SYS_ppoll)
    errno = 0; r = syscall(SYS_ppoll, NULL, 0, &(struct timespec){0, 0}, NULL, 8); sys_result("ppoll", r);
#endif
#ifdef SYS_statx
    { char sx[256]; errno = 0; r = syscall(SYS_statx, AT_FDCWD, "/", 0, 0, sx); sys_result("statx", r); }
#endif
#ifdef SYS_memfd_create
    errno = 0; r = syscall(SYS_memfd_create, "sat-probe", 1 /* MFD_CLOEXEC */); sys_result("memfd_create", r);
    if (r >= 0) close((int)r);
#endif
    printf("\n  }"); first = 0;
}

/* ---------- kuser helpers (ARMv5 : musl en dépend, cf. __set_thread_area) ---------- */
static sigjmp_buf jb;
static void on_segv(int s) { (void)s; siglongjmp(jb, 1); }
static void probe_kuser(void) {
#if defined(__arm__)
    struct sigaction sa = {0}, old;
    sa.sa_handler = on_segv;
    sigaction(SIGSEGV, &sa, &old);
    jkey("kuser_helpers_version");
    if (sigsetjmp(jb, 1) == 0) printf("%d", *(volatile int *)0xffff0ffc);
    else printf("\"absent (SIGSEGV)\"");
    sigaction(SIGSEGV, &old, NULL);
#endif
}

/* ---------- framebuffer ---------- */
static void probe_fb(void) {
    /* Android : /dev/graphics/fbN ; Linux : /dev/fbN. Doublons écartés par st_rdev.
     * FBIOGET_* seulement : pas de mmap, pas de FBIOPUT, pas de FBIOPAN, pas d'écriture
     * (Android possède l'écran pendant la sonde). */
    jkey("framebuffers"); printf("[");
    int n = 0; dev_t seen[32]; int ns = 0;
    static const char *pre[] = {"/dev/graphics/fb", "/dev/fb"};
    for (int k = 0; k < 2; k++) for (int i = 0; i < 16; i++) {
        char p[40]; snprintf(p, sizeof p, "%s%d", pre[k], i);
        struct stat st; memset(&st, 0, sizeof st);
        if (stat(p, &st) == 0) {
            int dup = 0; for (int j = 0; j < ns; j++) if (seen[j] == st.st_rdev) dup = 1;
            if (dup) continue;
            if (ns < 32) seen[ns++] = st.st_rdev;
        }
        int fd = dev_open(p, O_RDONLY, &n);
        if (fd < 0) continue;
        struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
        memset(&v, 0, sizeof v); memset(&f, 0, sizeof f);
        int rv = ioctl(fd, FBIOGET_VSCREENINFO, &v), rf = ioctl(fd, FBIOGET_FSCREENINFO, &f);
        close(fd);
        char id[17] = {0}; memcpy(id, f.id, 16);
        printf("%s\n    {\"dev\": \"%s\", \"vscreeninfo\": %s, \"fscreeninfo\": %s, \"id\": ",
               n++ ? "," : "", p, rv ? "\"erreur\"" : "\"ok\"", rf ? "\"erreur\"" : "\"ok\"");
        jstr_raw(id);
        int dbl = !rv && !rf && v.yres && v.yres_virtual >= 2 * v.yres && f.line_length &&
                  (unsigned long long)f.smem_len >= 2ull * f.line_length * v.yres;
        printf(", \"xres\": %u, \"yres\": %u, \"xres_virtual\": %u, \"yres_virtual\": %u, "
               "\"xoffset\": %u, \"yoffset\": %u, \"bpp\": %u, \"line_length\": %u, \"smem_len\": %u, "
               "\"rgb\": \"r%u@%u g%u@%u b%u@%u t%u@%u\", \"mm\": \"%ux%u\", \"type\": %u, \"visual\": %u, "
               "\"ypanstep\": %u, \"ywrapstep\": %u, \"activate\": %u, \"rotate\": %u, \"nonstd\": %u, "
               "\"double_tampon_plausible\": %d, \"rdev\": \"%u:%u\"}",
               v.xres, v.yres, v.xres_virtual, v.yres_virtual, v.xoffset, v.yoffset, v.bits_per_pixel, f.line_length,
               f.smem_len, v.red.length, v.red.offset, v.green.length, v.green.offset,
               v.blue.length, v.blue.offset, v.transp.length, v.transp.offset, v.width, v.height, f.type, f.visual,
               f.ypanstep, f.ywrapstep, v.activate, v.rotate, v.nonstd, dbl,
               (unsigned)major(st.st_rdev), (unsigned)minor(st.st_rdev));
    }
    printf("%s]", n ? "\n  " : "");
}

/* ---------- evdev ---------- */
/* input_absinfo a gagné « resolution » en 2.6.31 : 24 octets aujourd'hui, 20 avant.
 * La taille est encodée dans le numéro d'ioctl : sur un noyau 2.6.25, seul
 * l'ioctl à 20 octets répond. On essaie les deux. */
struct absinfo20 { int32_t value, minimum, maximum, fuzz, flat; };
#define EVIOCGABS20(abs) _IOR('E', 0x40 + (abs), struct absinfo20)
#define TESTBIT(b, a) (((a)[(b) / (8 * sizeof(long))] >> ((b) % (8 * sizeof(long)))) & 1)

static void absinfo(int fd, int code, const char *name, int *firstabs) {
    struct input_absinfo a; struct absinfo20 o;
    const char *how = NULL; int mn = 0, mx = 0;
    if (ioctl(fd, EVIOCGABS(code), &a) == 0) { how = "24"; mn = a.minimum; mx = a.maximum; }
    else if (ioctl(fd, EVIOCGABS20(code), &o) == 0) { how = "20"; mn = o.minimum; mx = o.maximum; }
    printf("%s\"%s\": ", *firstabs ? "" : ", ", name); *firstabs = 0;
    if (how) printf("{\"min\": %d, \"max\": %d, \"absinfo_octets\": %s}", mn, mx, how);
    else printf("\"erreur\"");
}

static void probe_input(void) {
    jkey("input"); printf("[");
    int n = 0;
    for (int i = 0; i < 32; i++) {
        char p[32]; snprintf(p, sizeof p, "/dev/input/event%d", i);
        int fd = dev_open(p, O_RDONLY | O_NONBLOCK, &n);
        if (fd < 0) continue;
        char name[128] = {0}; struct input_id id = {0};
        unsigned long ev[(EV_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
        unsigned long ab[(ABS_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        ioctl(fd, EVIOCGID, &id);
        ioctl(fd, EVIOCGBIT(0, sizeof ev), ev);
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof ab), ab);
        unsigned long kb[(KEY_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
        unsigned long pr[(INPUT_PROP_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
        int gk = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof kb), kb), gp = ioctl(fd, EVIOCGPROP(sizeof pr), pr), ver = 0;
        ioctl(fd, EVIOCGVERSION, &ver);
        printf("%s\n    {\"dev\": \"%s\", \"nom\": ", n++ ? "," : "", p);
        jstr_raw(name);
        int mt_slot = TESTBIT(EV_ABS, ev) && TESTBIT(ABS_MT_SLOT, ab), mt_pos = TESTBIT(EV_ABS, ev) && TESTBIT(ABS_MT_POSITION_X, ab);
        printf(", \"bus\": %u, \"vendor\": %u, \"product\": %u, \"evdev_version\": \"0x%x\", \"EV_KEY\": %d, \"EV_ABS\": %d, "
               "\"EV_SYN\": %d, \"BTN_TOUCH\": %d, \"BTN_TOOL_PEN\": %d, \"BTN_TOOL_FINGER\": %d, \"KEY_POWER\": %d, "
               "\"INPUT_PROP_DIRECT\": %s, \"protocole_mt\": \"%s\", \"axes\": {",
               id.bustype, id.vendor, id.product, (unsigned)ver, (int)TESTBIT(EV_KEY, ev), (int)TESTBIT(EV_ABS, ev),
               (int)TESTBIT(EV_SYN, ev), gk >= 0 && TESTBIT(BTN_TOUCH, kb), gk >= 0 && TESTBIT(BTN_TOOL_PEN, kb),
               gk >= 0 && TESTBIT(BTN_TOOL_FINGER, kb), gk >= 0 && TESTBIT(KEY_POWER, kb),
               gp < 0 ? "\"inconnu\"" : TESTBIT(INPUT_PROP_DIRECT, pr) ? "1" : "0",
               mt_slot ? "B" : mt_pos ? "A" : "aucun");
        int fa = 1;
        if (TESTBIT(EV_ABS, ev)) {
            if (TESTBIT(ABS_X, ab)) absinfo(fd, ABS_X, "ABS_X", &fa);
            if (TESTBIT(ABS_Y, ab)) absinfo(fd, ABS_Y, "ABS_Y", &fa);
            if (TESTBIT(ABS_PRESSURE, ab)) absinfo(fd, ABS_PRESSURE, "ABS_PRESSURE", &fa);
#ifdef ABS_MT_POSITION_X
            if (TESTBIT(ABS_MT_POSITION_X, ab)) absinfo(fd, ABS_MT_POSITION_X, "ABS_MT_POSITION_X", &fa);
            if (TESTBIT(ABS_MT_POSITION_Y, ab)) absinfo(fd, ABS_MT_POSITION_Y, "ABS_MT_POSITION_Y", &fa);
            if (TESTBIT(ABS_MT_SLOT, ab)) absinfo(fd, ABS_MT_SLOT, "ABS_MT_SLOT", &fa);
            if (TESTBIT(ABS_MT_TRACKING_ID, ab)) absinfo(fd, ABS_MT_TRACKING_ID, "ABS_MT_TRACKING_ID", &fa);
            if (TESTBIT(ABS_MT_PRESSURE, ab)) absinfo(fd, ABS_MT_PRESSURE, "ABS_MT_PRESSURE", &fa);
            if (TESTBIT(ABS_MT_TOUCH_MAJOR, ab)) absinfo(fd, ABS_MT_TOUCH_MAJOR, "ABS_MT_TOUCH_MAJOR", &fa);
            if (TESTBIT(ABS_MT_TOOL_TYPE, ab)) absinfo(fd, ABS_MT_TOOL_TYPE, "ABS_MT_TOOL_TYPE", &fa);
#endif
        }
        printf("}}");
        close(fd);
    }
    printf("%s]", n ? "\n  " : "");
}

/* ---------- ALSA (interface de contrôle seulement) ---------- */
static void probe_alsa(void) {
    jkey("alsa"); printf("[");
    int n = 0;
    for (int c = 0; c < 4; c++) {
        char p[32]; snprintf(p, sizeof p, "/dev/snd/controlC%d", c);
        int fd = dev_open(p, O_RDONLY, &n);
        if (fd < 0) continue;
        struct snd_ctl_card_info ci; memset(&ci, 0, sizeof ci);
        int r = ioctl(fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci);
        printf("%s\n    {\"dev\": \"%s\", \"card_info\": %s, \"id\": ", n++ ? "," : "", p, r ? "\"erreur\"" : "\"ok\"");
        jstr_raw((char *)ci.id); printf(", \"nom\": "); jstr_raw((char *)ci.name);
        printf(", \"pcm\": [");
        int dev = -1, np = 0;
        while (ioctl(fd, SNDRV_CTL_IOCTL_PCM_NEXT_DEVICE, &dev) == 0 && dev >= 0 && np < 16) {
            for (int s = 0; s < 2; s++) {
                struct snd_pcm_info pi; memset(&pi, 0, sizeof pi);
                pi.device = dev; pi.subdevice = 0;
                pi.stream = s ? SNDRV_PCM_STREAM_CAPTURE : SNDRV_PCM_STREAM_PLAYBACK;
                if (ioctl(fd, SNDRV_CTL_IOCTL_PCM_INFO, &pi) == 0) {
                    printf("%s{\"device\": %d, \"sens\": \"%s\", \"nom\": ", np++ ? ", " : "", dev,
                           s ? "capture" : "lecture");
                    jstr_raw((char *)pi.name); printf("}");
                }
            }
        }
        printf("]}");
        close(fd);
    }
    printf("%s]", n ? "\n  " : "");
    jstr("oss_dsp", exists("/dev/dsp"));       /* stat seulement : ouvrir /dev/dsp peut armer la capture */
    jstr("snd_pcmC0D0c", exists("/dev/snd/pcmC0D0c"));
    jstr("video0", exists("/dev/video0"));
}

/* ---------- DRM ---------- */
static void probe_drm(void) {
    jkey("drm"); printf("[");
    int n = 0;
    for (int i = 0; i < 4; i++) {
        char p[32]; snprintf(p, sizeof p, "/dev/dri/card%d", i);
        int fd = dev_open(p, O_RDONLY, &n);
        if (fd < 0) continue;
        char name[64] = {0}, date[32] = {0}, desc[128] = {0};
        struct drm_version v; memset(&v, 0, sizeof v);
        v.name = name; v.name_len = sizeof name - 1;
        v.date = date; v.date_len = sizeof date - 1;
        v.desc = desc; v.desc_len = sizeof desc - 1;
        int r = ioctl(fd, DRM_IOCTL_VERSION, &v);
        close(fd);
        printf("%s\n    {\"dev\": \"%s\", \"version\": %s, \"pilote\": ", n++ ? "," : "", p, r ? "\"erreur\"" : "\"ok\"");
        jstr_raw(name); printf(", \"desc\": "); jstr_raw(desc); printf("}");
    }
    printf("%s]", n ? "\n  " : "");
}

/* ---------- stockage : attributs texte uniquement ---------- */
static void probe_storage(void) {
    read_text("proc_partitions", "/proc/partitions", 2048);
    static const char *attrs[] = {"name", "manfid", "oemid", "fwrev", "hwrev", "date", "type", NULL};
    jkey("mmc0"); printf("{");
    int f = 1;
    for (int i = 0; attrs[i]; i++) {
        char p[96], buf[64] = {0};
        snprintf(p, sizeof p, "/sys/block/mmcblk0/device/%s", attrs[i]);
        int fd = ro_open(p, O_RDONLY);
        if (fd < 0) continue;
        ssize_t r = read(fd, buf, sizeof buf - 1); close(fd);
        if (r <= 0) continue;
        buf[strcspn(buf, "\n")] = 0;
        printf("%s\"%s\": ", f ? "" : ", ", attrs[i]); jstr_raw(buf); f = 0;
    }
    printf("}");
}

static void probe_net(void) {
    jkey("net"); printf("[");
    DIR *d = opendir("/sys/class/net"); int n = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char p[300]; snprintf(p, sizeof p, "/sys/class/net/%s/phy80211", e->d_name);
            printf("%s{\"if\": ", n++ ? ", " : ""); jstr_raw(e->d_name);
            printf(", \"cfg80211\": %s}", strcmp(exists(p), "absent") ? "true" : "false");
        }
        closedir(d);
    }
    printf("]");
    jstr("proc_net_wireless_wext", exists("/proc/net/wireless"));
}

int main(void) {
    /* délai maximal : un pilote qui bloquerait un ioctl ne doit pas figer la sonde
     * (SIGALRM par défaut termine le processus : résultat « délai » côté appelant) */
    alarm(30);
    setvbuf(stdout, NULL, _IONBF, 0);   /* v0.4 : chaque octet sort avant l'étape suivante */
    install_crash();
#ifdef PROBE_TEST_TP0
    /* banc seulement : registre TLS remis à 0 comme sur un noyau qui ne l'entretient pas */
    syscall(0xf0005, 0);
#endif
#ifdef PROBE_TEST_CRASH
    set_stage("test_crash"); *(volatile int *)8 = 0;
#endif
    set_stage("uname");
    struct utsname u; uname(&u);
    printf("{");
    jstr("sonde", "sat-probe " PROBE_VERSION);
    jstr("uname_release", u.release); jstr("uname_version", u.version); jstr("machine", u.machine);
    set_stage("auxv");
    jnum("AT_HWCAP", (long long)getauxval(AT_HWCAP));
#ifdef AT_HWCAP2
    jnum("AT_HWCAP2", (long long)getauxval(AT_HWCAP2));
#endif
    { const char *pl = (const char *)getauxval(AT_PLATFORM); jstr("AT_PLATFORM", pl ? pl : ""); }
    /* bits HWCAP ARM (asm/hwcap.h) */
    { unsigned long h = getauxval(AT_HWCAP);
      jkey("hwcap_decode");
      printf("{\"vfp\": %d, \"neon\": %d, \"vfpv3\": %d, \"vfpv3d16\": %d, \"tls\": %d, \"vfpd32\": %d}",
             !!(h & (1 << 6)), !!(h & (1 << 12)), !!(h & (1 << 13)), !!(h & (1 << 14)),
             !!(h & (1 << 15)), !!(h & (1 << 19))); }
    set_stage("probe_kuser"); probe_kuser();
    set_stage("probe_syscalls"); probe_syscalls();
    set_stage("proc_sys");
    read_text("proc_version", "/proc/version", 512);
    redact_next = 1; read_text("proc_cpuinfo", "/proc/cpuinfo", 3000);
    read_text("cpu_possible", "/sys/devices/system/cpu/possible", 32);
    read_text("cpu_present", "/sys/devices/system/cpu/present", 32);
    read_text("cpu_online", "/sys/devices/system/cpu/online", 32);
    read_text("cpu0_max_freq_khz", "/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", 32);
    /* paramètres AJOUTÉS par le chargeur : inventaire pour kconfig_gate --bootloader-extra */
    redact_next = 1; read_text("proc_cmdline", "/proc/cmdline", 2048);
    read_text("proc_meminfo_debut", "/proc/meminfo", 400);
    read_text("entropy_avail", "/proc/sys/kernel/random/entropy_avail", 32);
    jstr("dev_hwrng", exists("/dev/hwrng"));
    set_stage("probe_fb"); probe_fb();
    set_stage("probe_input"); probe_input();
    set_stage("probe_alsa"); probe_alsa();
    set_stage("probe_drm"); probe_drm();
    set_stage("probe_storage"); probe_storage();
    set_stage("probe_net"); probe_net();
    jnum("ouvertures_refusees", n_open_err);
    jstr("note", "syscall « présent » = n'a pas renvoyé ENOSYS ; utilisable = à vérifier par le client");
    printf("\n}\n");
    set_stage("fin");
    return 0;
}
