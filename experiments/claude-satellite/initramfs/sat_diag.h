/* sat_diag.h — diagnostic du premier démarrage SM-T560 (Claude, 25/12/2026).
 * Inclus par sat_init.c ; actif SEULEMENT avec le jeton exact « sat.diag ».
 *
 * Constat du 25/12 : le noyau de mire démarre (le rétroéclairage baisse) mais le
 * logo Samsung reste figé, et l'écran ne peut donc rien nous dire. Deux canaux qui
 * ne dépendent pas de l'affichage :
 *
 *  1. BALISES DE RÉTROÉCLAIRAGE (on compte les extinctions de l'écran) :
 *       groupe A : 3 extinctions          = /init démarré
 *       groupe B : 1 = « lcd_id=ID… » présent dans /proc/cmdline, 5 = absent
 *       groupe C : 1 = /dev/fb0 ouvert et FBIOPAN accepté,       5 = échec
 *     Groupes séparés de 3 s. Écriture UNIQUEMENT dans
 *     /sys/class/backlight/<premier>/brightness, via un second montage sysfs en
 *     lecture-écriture réservé à ce chemin (le montage /sys principal reste RO).
 *
 *  2. JOURNAL SUR USB (noyau « -diag » avec le gadget série ACM, et lui seul) :
 *     un processus fils recopie l'état (cmdline, version, fb, entrées, rétroécl.)
 *     puis /dev/kmsg en continu vers /dev/ttyGS0 ; côté Pi : /dev/ttyACM0.
 *     stderr de sat-init et de ses enfants est redirigé vers /dev/kmsg.
 *
 * Aucune écriture de stockage ; aucune lecture de partition. */
#ifndef SAT_DIAG_H
#define SAT_DIAG_H
#include <dirent.h>
#include <termios.h>
#include <time.h>

static char g_bl[320];          /* chemin du fichier brightness (montage RW dédié) */
static int g_bl_max = 255, g_bl_orig = -1;

static void diag_sleep_ms(int ms) {
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    while (nanosleep(&t, &t) && errno == EINTR) {}
}
static int read_int(const char *p) {
    char b[32] = {0}; int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t r = read(fd, b, sizeof b - 1); close(fd);
    return r > 0 ? atoi(b) : -1;
}
static void bl_set(int v) {
    if (!g_bl[0]) return;
    int fd = open(g_bl, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    char b[16]; int n = snprintf(b, sizeof b, "%d", v);
    if (write(fd, b, (size_t)n) < 0) {}
    close(fd);
}
static void diag_bl_init(void) {
    mkdir("/run", 0755); mkdir("/run/sysbl", 0755);
    if (mount("sysfs", "/run/sysbl", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL)) { logf_("diag : sysfs RW : %s", strerror(errno)); return; }
    DIR *d = opendir("/run/sysbl/class/backlight");
    if (!d) { logf_("diag : %s", "aucun rétroéclairage dans /sys/class/backlight"); return; }
    struct dirent *e; char name[256] = "";
    while ((e = readdir(d))) if (e->d_name[0] != '.' && (!name[0] || strcmp(e->d_name, name) < 0)) snprintf(name, sizeof name, "%s", e->d_name);
    closedir(d);
    if (!name[0]) { logf_("diag : %s", "aucun rétroéclairage"); return; }
    char p[320];
    snprintf(p, sizeof p, "/run/sysbl/class/backlight/%s/max_brightness", name); g_bl_max = read_int(p);
    snprintf(g_bl, sizeof g_bl, "/run/sysbl/class/backlight/%s/brightness", name); g_bl_orig = read_int(g_bl);
    if (g_bl_max <= 0) g_bl_max = 255;
    if (g_bl_orig <= 0) g_bl_orig = g_bl_max / 2;
    logf_("diag : rétroéclairage %s", name);
}
/* n extinctions de 400 ms, rallumage 500 ms entre elles, puis 3 s de pause */
static void diag_beacon(int n) {
    if (!g_bl[0]) return;
    for (int i = 0; i < n; i++) { bl_set(0); diag_sleep_ms(400); bl_set(g_bl_max); diag_sleep_ms(500); }
    bl_set(g_bl_orig); diag_sleep_ms(3000);
}
static int diag_has_lcd_id(void) {
    char b[1024] = {0}; int fd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t r = read(fd, b, sizeof b - 1); close(fd);
    if (r <= 0) return 0;
    for (char *t = strtok(b, " \n"); t; t = strtok(NULL, " \n")) if (!strncmp(t, "lcd_id=ID", 9)) return 1;
    return 0;
}
static int diag_fb_ok(const char *fb) {
    SatFb f; void *mb = NULL; size_t ml = 0;
    int fd = sat_fbdev_open(fb, 0, &f, &mb, &ml);
    if (fd < 0) { logf_("diag : framebuffer : %s", strerror(errno)); return 0; }
    int ok = sat_fbdev_pan(fd) == 0;
    if (!ok) logf_("diag : FBIOPAN : %s", strerror(errno));
    sat_fbdev_close(fd, mb, ml);
    return ok;
}

static void wr_all(int fd, const char *b, size_t n) {
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w > 0) { b += w; n -= (size_t)w; continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && errno == EAGAIN) { diag_sleep_ms(50); continue; }
        return;
    }
}
static void dump_file(int out, const char *title, const char *p) {
    char b[4096]; int fd = open(p, O_RDONLY | O_CLOEXEC);
    wr_all(out, "\r\n=== ", 6); wr_all(out, title, strlen(title)); wr_all(out, " ===\r\n", 6);
    if (fd < 0) { wr_all(out, "(illisible)\r\n", 13); return; }
    ssize_t r; while ((r = read(fd, b, sizeof b)) > 0) wr_all(out, b, (size_t)r);
    close(fd);
}
static void dump_dir(int out, const char *title, const char *p) {
    DIR *d = opendir(p);
    wr_all(out, "\r\n=== ", 6); wr_all(out, title, strlen(title)); wr_all(out, " ===\r\n", 6);
    if (!d) { wr_all(out, "(absent)\r\n", 10); return; }
    struct dirent *e;
    while ((e = readdir(d))) if (e->d_name[0] != '.') { wr_all(out, e->d_name, strlen(e->d_name)); wr_all(out, " ", 1); }
    closedir(d); wr_all(out, "\r\n", 2);
}
/* Fils : attend /dev/ttyGS0, envoie l'état puis le journal noyau, recommence si
 * l'hôte se déconnecte. Ne retourne jamais. */
static void diag_usb_pump(void) {
    for (;;) {
        int out = open("/dev/ttyGS0", O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (out < 0) { diag_sleep_ms(1000); continue; }
        struct termios t; if (!tcgetattr(out, &t)) { cfmakeraw(&t); tcsetattr(out, TCSANOW, &t); }
        const char *h = "\r\n##### Eidolon Panel OS — journal de diagnostic (lecture seule) #####\r\n";
        wr_all(out, h, strlen(h));
        dump_file(out, "/proc/version", "/proc/version");
        dump_file(out, "/proc/cmdline", "/proc/cmdline");
        dump_file(out, "/proc/fb", "/proc/fb");
        dump_dir(out, "/dev", "/dev");
        dump_dir(out, "/sys/class/graphics", "/sys/class/graphics");
        dump_dir(out, "/sys/class/backlight", "/sys/class/backlight");
        dump_file(out, "/proc/bus/input/devices", "/proc/bus/input/devices");
        dump_file(out, "/proc/meminfo (début)", "/proc/meminfo");
        wr_all(out, "\r\n=== /dev/kmsg (depuis le démarrage, puis en continu) ===\r\n", 61);
        int k = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        char b[2048];
        for (;;) {
            ssize_t r = k >= 0 ? read(k, b, sizeof b) : -1;
            if (r > 0) { wr_all(out, b, (size_t)r); wr_all(out, "\r", 1); continue; }
            if (r < 0 && errno == EPIPE) continue;            /* enregistrements écrasés */
            diag_sleep_ms(200);
            if (write(out, "", 0) < 0 && errno == EIO) break; /* hôte parti */
        }
        if (k >= 0) close(k);
        close(out);
    }
}
static void diag_start(const char *fb) {
    int k = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (k >= 0) { dup2(k, 2); close(k); }       /* journaux de sat-init et des enfants */
    logf_("diag : %s", "actif (sat.diag)");
    pid_t p = fork();
    if (p == 0) { diag_usb_pump(); _exit(0); }
    diag_bl_init();
    diag_beacon(3);
    int lcd = diag_has_lcd_id();
    logf_("diag : lcd_id dans la ligne de commande : %s", lcd ? "oui" : "NON");
    diag_beacon(lcd ? 1 : 5);
    int fbok = diag_fb_ok(fb);
    logf_("diag : framebuffer et pan : %s", fbok ? "oui" : "NON");
    diag_beacon(fbok ? 1 : 5);
}
#endif
