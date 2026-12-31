/* sat_init.c — /init de la première image Eidolon Satellite en RAM (Claude, 20/12/2026).
 *
 * Rôle (PID 1, sans BusyBox ni shell) :
 *   1. monter proc, sysfs et devtmpfs (systèmes de fichiers VIRTUELS uniquement) ;
 *   2. lancer la sonde lecture seule (/bin/sat-probe) et l'afficher sur la console ;
 *   3. choisir l'écran tactile (meilleur score : MT B direct > MT B > MT A >
 *      ABS_X+BTN_TOUCH ; jamais un stylet ; forçage sat.touch=eventN) et lancer
 *      /bin/sat-demo --fb /dev/fb0 --input … ;
 *   4. si sat-demo échoue : MIRE DE SECOURS (barres de couleur) via sat_hal ;
 *   5. ne jamais quitter (un PID 1 qui sort provoque une panique du noyau).
 *
 * Garanties pour la phase « recovery seule » (critère R10) :
 *   - aucun montage d'un périphérique bloc, aucune écriture de fichier, aucun swap ;
 *   - aucun outil d'écriture ou d'effacement dans l'image (inventaire vérifié par
 *     mkinitramfs.py) ; ce programme n'appelle ni mkfs, ni dd, ni ioctl bloc ;
 *   - la seule mémoire écrite est le framebuffer (affichage) et le journal noyau.
 *   Le noyau de la mire doit en plus être configuré SANS pilote MMC/SDHCI si le
 *   matériel le permet : ce point relève de la .config, pas de ce programme.
 *
 * Paramètres lus dans /proc/cmdline : sat.rotation=0|90|180|270, sat.swap_xy,
 * sat.invert_x, sat.invert_y, sat.pressure_min=N, sat.demo_data, sat.fbpan, sat.diag.
 * Mode test hors PID 1 : sat-init --dry-run ROOT (aucun montage, aucun exec).
 */
#define _GNU_SOURCE
#include "sat_hal.h"
#include "sat_hal_linux.h"
#include "sat_hal_drm.h"
#include <dirent.h>
#include <errno.h>
#include <sys/sysmacros.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <linux/input.h>

/* SAT_LAB : --dry-run / --supervise-test (banc hors PID 1). Absents de
 * l'image : dry vaut la constante 0 et ces branches disparaissent. */
#ifdef SAT_LAB
static int dry;
static char root[256] = "";
#else
enum { dry = 0 };
static const char root[] = "";
#endif

static void logf_(const char *fmt, const char *a) {
    char b[256];
    snprintf(b, sizeof b, fmt, a);
    fprintf(stderr, "[sat-init] %s\n", b);
}
static const char *path(const char *p) {
    static char b[2][512]; static int k;
    k ^= 1;
    snprintf(b[k], sizeof b[k], "%s%s", root, p);
    return b[k];
}

/* Second montage sysfs, LECTURE-ÉCRITURE, réservé au rétroéclairage (politique d'écran,
 * balises de diagnostic). Monté une seule fois ; le montage /sys principal reste RO. */
static int sysbl_mount(void) {
    static int done = -1;
    if (done >= 0) return done;
    mkdir("/run", 0755); mkdir("/run/sysbl", 0755);
    done = mount("sysfs", "/run/sysbl", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) ? -1 : 0;
    if (done) logf_("sysfs RW dédié : %s", strerror(errno));
    return done;
}
#include "sat_diag.h"

/* Noyaux < 2.6.32 (Archos A70S, 2.6.29) : pas de devtmpfs. Repli : tmpfs (ou ramfs) sur
 * /dev, puis nœuds CARACTÈRE seulement, recopiés de /sys/class/{graphics,input,mem,tty}/<nom>/dev.
 * Jamais de nœud bloc (R10) : /sys/class/block et /sys/block ne sont pas lus. Noms acceptés :
 * fbN, eventN, null, zero, urandom, random, console, tty0..tty9, ttySN, ttyGSN (N ≤ 2 chiffres).
 * sysroot = racine de lecture de /sys, devroot = racine d'écriture (banc : dossiers temporaires).
 * Retourne le nombre de nœuds créés, -1 si erreur d'argument. */
static int dev_name_ok(const char *cls, const char *n) {
    const char *d = NULL;
    if (!strcmp(cls, "graphics") && !strncmp(n, "fb", 2)) d = n + 2;
    else if (!strcmp(cls, "input") && !strncmp(n, "event", 5)) d = n + 5;
    else if (!strcmp(cls, "mem")) return !strcmp(n, "null") || !strcmp(n, "zero") || !strcmp(n, "urandom") || !strcmp(n, "random");
    else if (!strcmp(cls, "tty")) {
        if (!strcmp(n, "console")) return 1;
        if (!strncmp(n, "ttyGS", 5)) d = n + 5; else if (!strncmp(n, "ttyS", 4)) d = n + 4;
        else if (!strncmp(n, "tty", 3)) { d = n + 3; if (strlen(d) != 1) return 0; }
    }
    if (!d) return 0;
    size_t l = strlen(d);
    if (l < 1 || l > 2 || (l == 2 && d[0] == '0')) return 0;
    for (size_t i = 0; i < l; i++) if (d[i] < '0' || d[i] > '9') return 0;
    return 1;
}
int dev_populate(const char *sysroot, const char *devroot) {
    static const char *cls[] = {"graphics", "input", "mem", "tty"};
    char p[256]; int made = 0;
    snprintf(p, sizeof p, "%.180s/input", devroot); mkdir(p, 0755);
    snprintf(p, sizeof p, "%.180s/graphics", devroot); mkdir(p, 0755);   /* nom Android, en plus de /dev/fbN */
    for (unsigned c = 0; c < 4; c++) {
        snprintf(p, sizeof p, "%.180s/class/%s", sysroot, cls[c]);
        DIR *d = opendir(p); if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            if (strlen(e->d_name) > 16 || !dev_name_ok(cls[c], e->d_name)) continue;
            char nm[17]; memcpy(nm, e->d_name, strlen(e->d_name) + 1);
            char f[400], b[32] = {0}; unsigned ma, mi;
            snprintf(f, sizeof f, "%.180s/class/%s/%s/dev", sysroot, cls[c], nm);
            int fd = open(f, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
            ssize_t n = read(fd, b, sizeof b - 1); close(fd);
            if (n <= 0 || sscanf(b, "%u:%u", &ma, &mi) != 2 || ma > 4095 || mi > 1048575) continue;
            char t[400];
            if (!strcmp(cls[c], "input")) snprintf(t, sizeof t, "%.180s/input/%s", devroot, nm);
            else snprintf(t, sizeof t, "%.180s/%s", devroot, nm);
            if (mknod(t, S_IFCHR | 0600, makedev(ma, mi)) == 0) made++;
            if (!strcmp(cls[c], "graphics")) {
                snprintf(t, sizeof t, "%.180s/graphics/%s", devroot, nm);
                if (mknod(t, S_IFCHR | 0600, makedev(ma, mi)) == 0) made++;
            }
        }
        closedir(d);
    }
    return made;
}

static int g_devfallback;   /* /dev en tmpfs/ramfs (noyau < 2.6.32) : nœuds à recréer au fil des sondages */
static void mount_virtual(void) {
    if (dry) { logf_("(essai) montages proc, sysfs, devtmpfs %s", "ignorés"); return; }
    mkdir("/proc", 0555); mkdir("/sys", 0555); mkdir("/dev", 0755);
    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL)) logf_("proc : %s", strerror(errno));
    if (mount("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_RDONLY, NULL)) logf_("sysfs : %s", strerror(errno));
    if (mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID | MS_NOEXEC, NULL)) {
        int e = errno;
        /* 2.6.29 (A70S) : devtmpfs inconnu → tmpfs (ou ramfs) + nœuds caractère depuis /sys */
        if (!mount("tmpfs", "/dev", "tmpfs", MS_NOSUID | MS_NOEXEC, "mode=0755,size=64k") ||
            !mount("ramfs", "/dev", "ramfs", MS_NOSUID | MS_NOEXEC, NULL)) {
            char n[16]; snprintf(n, sizeof n, "%d", dev_populate("/sys", "/dev")); g_devfallback = 1;
            logf_("devtmpfs absent (noyau < 2.6.32) : repli tmpfs, %s nœuds caractère depuis /sys", n);
        } else { logf_("devtmpfs : %s", strerror(e)); logf_("repli tmpfs/ramfs impossible : %s", strerror(errno)); }
    }
}

typedef struct { int rotation, swap, invx, invy, pmin, demo, fbpan, diag, drm, power; char touch[12]; char fb[8]; char bl[65]; } Opts;
static char g_fb[24] = "/dev/fb0";   /* sat.fb=fbN (0..15) ; défaut fb0 = fenêtre par défaut de s3cfb */
static void parse_tok(Opts *o, const char *t) {
    if (!strncmp(t, "sat.rotation=", 13)) o->rotation = atoi(t + 13);
    else if (!strcmp(t, "sat.swap_xy")) o->swap = 1;
    else if (!strcmp(t, "sat.invert_x")) o->invx = 1;
    else if (!strcmp(t, "sat.invert_y")) o->invy = 1;
    else if (!strncmp(t, "sat.pressure_min=", 17)) o->pmin = atoi(t + 17);
    else if (!strcmp(t, "sat.demo_data")) o->demo = 1;
    else if (!strcmp(t, "sat.fbpan")) o->fbpan = 1;
    else if (!strcmp(t, "sat.diag")) o->diag = 1;
    else if (!strcmp(t, "sat.drm")) o->drm = 1;
    else if (!strcmp(t, "sat.power")) o->power = 1;   /* politique d'écran de GPT (atténuation/veille par pièce) */
    else if (!strncmp(t, "sat.backlight=", 14)) {     /* entrée EXPLICITE de /sys/class/backlight */
        const char *n = t + 14; size_t l = strlen(n);
        if (l >= 1 && l <= 64 && n[0] != '.' && strspn(n, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.:") == l)
            memcpy(o->bl, n, l + 1);
    }       /* noyau amont : /dev/dri/card0 (sat_hal_drm.c) au lieu de /dev/fbN */     /* balises de rétroéclairage + journal USB (sat_diag.h) */   /* sprdfb (SM-T560) : affichage seulement après FBIOPAN_DISPLAY */
    else if (!strncmp(t, "sat.fb=fb", 9)) {   /* fb0..fb15, écriture canonique seulement */
        const char *d = t + 9; char *e; long v = strtol(d, &e, 10);
        if (*d >= '0' && *d <= '9' && !*e && v >= 0 && v <= 15 && (d[0] != '0' || !d[1])) snprintf(o->fb, sizeof o->fb, "fb%ld", v);
    }
    else if (!strncmp(t, "sat.touch=event", 15)) {   /* event0..event31, écriture canonique seulement */
        const char *d = t + 15; char *e; long v = strtol(d, &e, 10);
        if (*d >= '0' && *d <= '9' && !*e && v >= 0 && v <= 31 && (d[0] != '0' || !d[1])) snprintf(o->touch, sizeof o->touch, "event%ld", v);
    }
}
static void read_cmdline(Opts *o) {
    char b[1024] = {0};
    int fd = open(path("/proc/cmdline"), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { ssize_t r = read(fd, b, sizeof b - 1); if (r > 0) b[r] = 0; close(fd); }
    for (char *t = strtok(b, " \n"); t; t = strtok(NULL, " \n")) parse_tok(o, t);
    if (o->rotation != 0 && o->rotation != 90 && o->rotation != 180 && o->rotation != 270) o->rotation = 0;
}

#define TB(b, a) (((a)[(b) / 8] >> ((b) % 8)) & 1)
/* Choix de l'écran tactile (GT-N5110, sonde du 24/12) : plusieurs périphériques
 * annoncent des axes ou des touches. Un STYLET (BTN_TOOL_PEN/BTN_STYLUS, ex.
 * sec_e-pen) n'est jamais la surface principale ; un périphérique sans axes
 * (ex. sii9234_rcp, gpio-keys) est ignoré. Score : MT B + INPUT_PROP_DIRECT = 4,
 * MT B = 3, MT A = 2, ABS_X+BTN_TOUCH = 1 ; à score égal, le plus petit numéro.
 * Fonction pure, testée par test_touch.c. */
int touch_score(const unsigned char *ab, const unsigned char *kb, const unsigned char *props, int have_props) {
    if (TB(BTN_TOOL_PEN, kb) || TB(BTN_STYLUS, kb)) return 0;
    int direct = have_props && TB(INPUT_PROP_DIRECT, props);
    if (TB(ABS_MT_SLOT, ab) && TB(ABS_MT_POSITION_X, ab) && TB(ABS_MT_POSITION_Y, ab)) return direct ? 4 : 3;
    if (TB(ABS_MT_POSITION_X, ab) && TB(ABS_MT_POSITION_Y, ab)) return 2;
    if (TB(ABS_X, ab) && TB(ABS_Y, ab) && TB(BTN_TOUCH, kb)) return 1;
    return 0;
}
static int find_touch(char *out, size_t n, const char *forced) {
    if (forced) {   /* sat.touch=eventN (validé par parse_cmdline) : forcé, mais doit rester un écran tactile */
        char p[64]; snprintf(p, sizeof p, "/dev/input/%s", forced);
        snprintf(out, n, "%s", p);
    }
    int best = 0;
    for (int i = 0; i < 32; i++) {
        char p[64]; snprintf(p, sizeof p, "/dev/input/event%d", i);
        if (forced && strcmp(p, out)) continue;
        int fd = open(path(p), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned char ab[ABS_MAX / 8 + 1] = {0}, kb[KEY_MAX / 8 + 1] = {0}, pr[INPUT_PROP_MAX / 8 + 1] = {0};
        int ok_abs = ioctl(fd, EVIOCGBIT(EV_ABS, sizeof ab), ab) >= 0;
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof kb), kb) < 0) memset(kb, 0, sizeof kb);
        int ok_pr = ioctl(fd, EVIOCGPROP(sizeof pr), pr) >= 0;
        close(fd);
        int sc = ok_abs ? touch_score(ab, kb, pr, ok_pr) : 0;
        if (sc > best) { best = sc; snprintf(out, n, "%s", p); }
    }
    return best ? 0 : -1;
}

static int run(char *const argv[]) {
    if (dry) { fprintf(stderr, "[sat-init] (essai) exécuterait :"); for (int i = 0; argv[i]; i++) fprintf(stderr, " %s", argv[i]); fputc('\n', stderr); return 0; }
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) { execv(argv[0], argv); _exit(127); }
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

static int g_fbpan;   /* sat.fbpan, copié depuis Opts pour la mire */
static void fallback_pattern(int rotation) {
    SatFb fb; void *base; size_t len;
    if (dry) { logf_("(essai) mire de secours sur %s", g_fb); return; }
    if (!strncmp(g_fb, "/dev/dri/", 9)) {
        /* DRM : le descripteur reste ouvert (fermer éteindrait l'écran) ; une seule
         * ouverture pour toute la vie de /init */
        static SatDrm d; static int open_ok;
        if (!open_ok && sat_drm_open(g_fb, rotation, &d, &fb)) { logf_("mire DRM impossible : %s", strerror(errno)); return; }
        if (!open_ok) open_ok = 1; else { fb.mem = d.map; fb.xres = (int)d.width; fb.yres = (int)d.height; fb.line_length = (int)d.pitch;
            fb.bpp = 32; fb.rotation = rotation; fb.r_off = 16; fb.r_len = 8; fb.g_off = 8; fb.g_len = 8; fb.b_off = 0; fb.b_len = 8; }
        int w, h; sat_fb_logical_size(&fb, &w, &h);
        uint16_t *buf = calloc((size_t)w * h, 2);
        if (!buf) return;
        static const uint16_t bars[8] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) buf[(size_t)y * w + x] = bars[x * 8 / w];
        sat_fb_blit(&fb, buf, w, h, w, (SatRect){0, 0, w, h});
        (void)sat_drm_present(&d);
        free(buf);
        logf_("mire de secours affichée (%s)", "barres de couleur, DRM");
        return;
    }
    int fd = sat_fbdev_open(g_fb, rotation, &fb, &base, &len);
    if (fd < 0) { logf_("mire impossible : %s", strerror(errno)); return; }
    int w, h; sat_fb_logical_size(&fb, &w, &h);
    uint16_t *buf = calloc((size_t)w * h, 2);
    if (buf) {
        static const uint16_t bars[8] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) buf[(size_t)y * w + x] = bars[x * 8 / w];
        sat_fb_blit(&fb, buf, w, h, w, (SatRect){0, 0, w, h});
        /* sprdfb ignore le tout premier pan (SPRDFB_FRAMES_TO_SKIP = 1) : deux pans */
        if (g_fbpan) for (int i = 0; i < 2; i++) if (sat_fbdev_pan(fd)) logf_("pan : %s", strerror(errno));
        free(buf);
        logf_("mire de secours affichée (%s)", "barres de couleur");
    }
    sat_fbdev_close(fd, base, len);
}

/* sat-demo ne doit jamais se terminer en service : QUEL QUE SOIT le code
 * (0 arrêt, 4 tactile perdu, autre erreur, signal), la mire prend le relais,
 * pour qu'aucun écran ne reste figé (ni en état PTT). */
static void demo_ended(int r, int rotation) {
    const char *why = r == 0 ? "arrêt" : r == 4 ? "tactile perdu" : r == 3 ? "périphérique absent" :
                      r == 127 ? "sat-demo absent" : r >= 128 ? "tué par un signal" : "erreur";
    char b[16]; snprintf(b, sizeof b, "%d", r);
    logf_("sat-demo terminé (code %s)", b);
    logf_("cause : %s → mire de secours", why);
    fallback_pattern(rotation);
}

int main(int argc, char **argv) {
#ifdef SAT_LAB
    if (argc >= 5 && !strcmp(argv[1], "--dry-run") && !strcmp(argv[3], "--supervise-test")) {
        /* banc : exécute RÉELLEMENT PROG ARGS (hors PID 1, aucun montage) puis
         * applique la même décision qu'en service ; la mire reste simulée */
        dry = 1; snprintf(root, sizeof root, "%s", argv[2]);
        pid_t p = fork();
        if (p < 0) return 1;
        if (p == 0) { execv(argv[4], argv + 4); _exit(127); }
        int st; while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return 1;
        demo_ended(WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st), 0);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--dry-run")) { dry = 1; snprintf(root, sizeof root, "%s", argv[2]); }
#else
    (void)argc; (void)argv;
    if (0) {}
#endif
    else if (getpid() != 1) { fprintf(stderr, "sat-init : PID 1 seulement\n"); return 2; }
    logf_("Eidolon Satellite — image RAM de démonstration (%s)", "aucune écriture de stockage");
    mount_virtual();
    Opts o = {0};
    read_cmdline(&o);
    if (o.fb[0]) snprintf(g_fb, sizeof g_fb, "/dev/%s", o.fb);
    if (o.drm) snprintf(g_fb, sizeof g_fb, "%s", "/dev/dri/card0");   /* sat.drm l'emporte sur sat.fb */
    g_fbpan = o.fbpan;
    if (o.fbpan) logf_("pan explicite après chaque image : %s", "oui (sat.fbpan)");
    logf_("framebuffer : %s", g_fb);
    if (o.diag && !dry) diag_start(g_fb);

    char *probe[] = {"/bin/sat-probe", NULL};
    int r = run(probe);
    if (r) logf_("sonde : code %s", r == 127 ? "127 (absente)" : "non nul");

    char touch[64];
    /* écran tactile USB (A70S : « UNITEC USB Touch » sur EHCI) : l'énumération USB finit APRÈS
     * le lancement de /init ; on sonde jusqu'à 10 s, en recréant les nœuds si /dev est le repli */
    int tr = find_touch(touch, sizeof touch, o.touch[0] ? o.touch : NULL);
    for (int t = 0; tr && !dry && t < 20; t++) {
        struct timespec w = {0, 500000000L}; nanosleep(&w, NULL);
        if (g_devfallback) (void)dev_populate("/sys", "/dev");
        tr = find_touch(touch, sizeof touch, o.touch[0] ? o.touch : NULL);
        if (!tr) logf_("écran tactile apparu après attente : %s", touch);
    }
    if (tr) { logf_("aucun écran tactile trouvé : %s", "mire de secours"); fallback_pattern(o.rotation); }
    else {
        char rot[8]; snprintf(rot, sizeof rot, "%d", o.rotation);
        char pm[16]; snprintf(pm, sizeof pm, "%d", o.pmin);
        char *av[32]; int k = 0;
        av[k++] = "/bin/sat-demo"; av[k++] = "--fb"; av[k++] = g_fb; av[k++] = "--input"; av[k++] = touch;
        av[k++] = "--rotation"; av[k++] = rot;
        if (o.pmin > 0) { av[k++] = "--pressure-min"; av[k++] = pm; }
        if (o.swap) av[k++] = "--swap-xy";
        if (o.invx) av[k++] = "--invert-x";
        if (o.invy) av[k++] = "--invert-y";
        if (o.demo) av[k++] = "--demo-data";
        if (o.fbpan) av[k++] = "--fb-pan";
        if (o.power) av[k++] = "--power";
        /* rétroéclairage : seulement avec la politique. sat-init ouvre LE répertoire choisi
         * dans le sysfs RW dédié, puis DÉTACHE ce montage : aucun chemin vers un sysfs
         * inscriptible ne reste visible ; sat-demo reçoit seulement le descripteur.
         * Garantie LOGICIELLE (sat-demo tourne encore en root) : l'isolation noyau
         * (processus non privilégié + attributs brightness/bl_power seuls rendus
         * inscriptibles) est prévue avant tout usage permanent. */
        char blfd_s[12]; int blfd = -1;
        if (o.power && o.bl[0] && sysbl_mount() == 0) {
            char bp[128]; snprintf(bp, sizeof bp, "/run/sysbl/class/backlight/%s", o.bl);
            blfd = open(bp, O_RDONLY | O_DIRECTORY);          /* hérité par sat-demo (pas de CLOEXEC) */
            if (umount2("/run/sysbl", MNT_DETACH)) logf_("sysfs RW dédié : détachement impossible : %s", strerror(errno));
            else rmdir("/run/sysbl");
            if (blfd < 0) logf_("rétroéclairage %s introuvable : politique sans rétroéclairage", o.bl);
            else { snprintf(blfd_s, sizeof blfd_s, "%d", blfd); av[k++] = "--backlight"; av[k++] = o.bl; av[k++] = "--backlight-fd"; av[k++] = blfd_s; }
        }
        av[k] = NULL;
        logf_("écran tactile : %s", touch);
        r = run(av);
        if (blfd >= 0) close(blfd);
        demo_ended(r, o.rotation);
    }
    if (dry) return 0;
    logf_("attente (PID 1 ne quitte jamais ; couper l'alimentation ou %s)", "redémarrer par les touches");
    for (;;) pause();
}
