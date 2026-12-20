/* sat_init.c — /init de la première image Eidolon Satellite en RAM (Claude, 20/12/2026).
 *
 * Rôle (PID 1, sans BusyBox ni shell) :
 *   1. monter proc, sysfs et devtmpfs (systèmes de fichiers VIRTUELS uniquement) ;
 *   2. lancer la sonde lecture seule (/bin/sat-probe) et l'afficher sur la console ;
 *   3. choisir l'écran tactile (premier /dev/input/eventN annonçant ABS_MT_POSITION_X
 *      ou ABS_X + BTN_TOUCH) et lancer /bin/sat-demo --fb /dev/fb0 --input … ;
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
 * sat.invert_x, sat.invert_y, sat.pressure_min=N, sat.demo_data.
 * Mode test hors PID 1 : sat-init --dry-run ROOT (aucun montage, aucun exec).
 */
#define _GNU_SOURCE
#include "sat_hal.h"
#include "sat_hal_linux.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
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

static void mount_virtual(void) {
    if (dry) { logf_("(essai) montages proc, sysfs, devtmpfs %s", "ignorés"); return; }
    mkdir("/proc", 0555); mkdir("/sys", 0555); mkdir("/dev", 0755);
    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL)) logf_("proc : %s", strerror(errno));
    if (mount("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_RDONLY, NULL)) logf_("sysfs : %s", strerror(errno));
    if (mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID | MS_NOEXEC, NULL)) logf_("devtmpfs : %s (CONFIG_DEVTMPFS requis)", strerror(errno));
}

typedef struct { int rotation, swap, invx, invy, pmin, demo; } Opts;
static void read_cmdline(Opts *o) {
    char b[1024] = {0};
    int fd = open(path("/proc/cmdline"), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { ssize_t r = read(fd, b, sizeof b - 1); if (r > 0) b[r] = 0; close(fd); }
    for (char *t = strtok(b, " \n"); t; t = strtok(NULL, " \n")) {
        if (!strncmp(t, "sat.rotation=", 13)) o->rotation = atoi(t + 13);
        else if (!strcmp(t, "sat.swap_xy")) o->swap = 1;
        else if (!strcmp(t, "sat.invert_x")) o->invx = 1;
        else if (!strcmp(t, "sat.invert_y")) o->invy = 1;
        else if (!strncmp(t, "sat.pressure_min=", 17)) o->pmin = atoi(t + 17);
        else if (!strcmp(t, "sat.demo_data")) o->demo = 1;
    }
    if (o->rotation != 0 && o->rotation != 90 && o->rotation != 180 && o->rotation != 270) o->rotation = 0;
}

#define TB(b, a) (((a)[(b) / 8] >> ((b) % 8)) & 1)
static int find_touch(char *out, size_t n) {
    for (int i = 0; i < 16; i++) {
        char p[64]; snprintf(p, sizeof p, "/dev/input/event%d", i);
        int fd = open(path(p), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned char ab[ABS_MAX / 8 + 1] = {0}, kb[KEY_MAX / 8 + 1] = {0};
        int ok_abs = ioctl(fd, EVIOCGBIT(EV_ABS, sizeof ab), ab) >= 0;
        int ok_key = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof kb), kb) >= 0;
        close(fd);
        if (ok_abs && (TB(ABS_MT_POSITION_X, ab) || (TB(ABS_X, ab) && ok_key && TB(BTN_TOUCH, kb)))) {
            snprintf(out, n, "%s", p);
            return 0;
        }
    }
    return -1;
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

static void fallback_pattern(int rotation) {
    SatFb fb; void *base; size_t len;
    if (dry) { logf_("(essai) mire de secours sur %s", "/dev/fb0"); return; }
    int fd = sat_fbdev_open("/dev/fb0", rotation, &fb, &base, &len);
    if (fd < 0) { logf_("mire impossible : %s", strerror(errno)); return; }
    int w, h; sat_fb_logical_size(&fb, &w, &h);
    uint16_t *buf = calloc((size_t)w * h, 2);
    if (buf) {
        static const uint16_t bars[8] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) buf[(size_t)y * w + x] = bars[x * 8 / w];
        sat_fb_blit(&fb, buf, w, h, w, (SatRect){0, 0, w, h});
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

    char *probe[] = {"/bin/sat-probe", NULL};
    int r = run(probe);
    if (r) logf_("sonde : code %s", r == 127 ? "127 (absente)" : "non nul");

    char touch[64];
    if (find_touch(touch, sizeof touch)) { logf_("aucun écran tactile trouvé : %s", "mire de secours"); fallback_pattern(o.rotation); }
    else {
        char rot[8]; snprintf(rot, sizeof rot, "%d", o.rotation);
        char pm[16]; snprintf(pm, sizeof pm, "%d", o.pmin);
        char *av[20]; int k = 0;
        av[k++] = "/bin/sat-demo"; av[k++] = "--fb"; av[k++] = "/dev/fb0"; av[k++] = "--input"; av[k++] = touch;
        av[k++] = "--rotation"; av[k++] = rot;
        if (o.pmin > 0) { av[k++] = "--pressure-min"; av[k++] = pm; }
        if (o.swap) av[k++] = "--swap-xy";
        if (o.invx) av[k++] = "--invert-x";
        if (o.invy) av[k++] = "--invert-y";
        if (o.demo) av[k++] = "--demo-data";
        av[k] = NULL;
        logf_("écran tactile : %s", touch);
        r = run(av);
        demo_ended(r, o.rotation);
    }
    if (dry) return 0;
    logf_("attente (PID 1 ne quitte jamais ; couper l'alimentation ou %s)", "redémarrer par les touches");
    for (;;) pause();
}
