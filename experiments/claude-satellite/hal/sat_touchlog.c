/* sat_touchlog.c — journal tactile LECTURE SEULE (Claude, 30/12/2026, Archos A70S).
 *
 * But : vérifier sur le noyau réel l'ordre des événements du « UNITEC USB Touch
 * (Win7) » (MT A + TRACKING_ID + TOUCH_MAJOR) et ce qu'en déduit notre HAL, SANS
 * toucher à l'écran ni à Android :
 *  - ouverture O_RDONLY de /dev/input/eventN (N = 0..31, rien d'autre accepté) ;
 *  - pas d'EVIOCGRAB : Android reçoit les mêmes événements (taper sur une zone
 *    sans effet, ex. fond d'écran d'accueil) ;
 *  - aucune écriture, aucun framebuffer, aucun fichier ouvert hormis le nœud ;
 *  - durée bornée (1..60 s, défaut 20), puis sortie 0.
 * Sortie sur stdout, une ligne par événement brut puis par geste HAL :
 *   ev <ms> <type> <code> <valeur>      (types/codes numériques evdev)
 *   geste <ms> DOWN|MOVE|UP|CANCEL <x> <y>   (surface 800×480 par défaut)
 * Usage : sat-touchlog --dev /dev/input/event3 [--seconds S] [--size LxH] */
#define _GNU_SOURCE
#include "sat_hal.h"
#include "sat_hal_linux.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t mono_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
/* /dev/input/event0 … event31, forme canonique seulement (pas de zéro initial) */
static int valid_dev(const char *p) {
    if (strncmp(p, "/dev/input/event", 16)) return 0;
    const char *n = p + 16; size_t l = strlen(n);
    if (l < 1 || l > 2 || (l == 2 && n[0] == '0')) return 0;
    for (size_t i = 0; i < l; i++) if (n[i] < '0' || n[i] > '9') return 0;
    return atoi(n) <= 31;
}
static const char *name(SatEvType t) { return t == SAT_EV_DOWN ? "DOWN" : t == SAT_EV_MOVE ? "MOVE" : t == SAT_EV_UP ? "UP" : "CANCEL"; }

int main(int argc, char **argv) {
    const char *dev = NULL; int secs = 20, w = 800, h = 480, fd, end_on_eof = 0;
#ifdef SAT_LAB
    const char *lab_file = NULL; int lab_contacts = 0;
#endif
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dev") && i + 1 < argc) dev = argv[++i];
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) secs = atoi(argv[++i]);
#ifdef SAT_LAB
        else if (!strcmp(argv[i], "--lab-file") && i + 1 < argc) { lab_file = argv[++i]; dev = "/dev/input/event0"; }
        else if (!strcmp(argv[i], "--lab-contacts") && i + 1 < argc) lab_contacts = atoi(argv[++i]);   /* -1 = A70S */
#endif
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) { if (sscanf(argv[++i], "%dx%d", &w, &h) != 2) return 2; }
        else { fprintf(stderr, "usage : sat-touchlog --dev /dev/input/eventN [--seconds 1..60] [--size LxH]\n"); return 2; }
    }
    if (!dev || !valid_dev(dev) || secs < 1 || secs > 60 || w < 16 || h < 16 || w > 4096 || h > 4096) {
        fprintf(stderr, "sat-touchlog : arguments invalides\n"); return 2; }
    setvbuf(stdout, NULL, _IOLBF, 0);
    SatCalib c; memset(&c, 0, sizeof c); c.screen_w = w; c.screen_h = h; c.move_threshold = 2;
#ifdef SAT_LAB
    /* banc : relecture d'un fichier d'événements 16 octets, plages du capteur A70S */
    if (lab_file) { fd = open(lab_file, O_RDONLY | O_CLOEXEC); c.max_x = 13311; c.max_y = 7679; end_on_eof = 1; }
    else
#endif
    fd = sat_evdev_open(dev, &c);    /* O_RDONLY | O_NONBLOCK, sans EVIOCGRAB */
    if (fd < 0) { fprintf(stderr, "sat-touchlog : ouverture %s : %s\n", dev, strerror(errno)); return 3; }
    int k0;
#ifdef SAT_LAB
    if (end_on_eof) k0 = lab_contacts; else
#endif
    k0 = sat_evdev_contacts(fd);
    printf("plages x=%d..%d y=%d..%d surface=%dx%d contacts_noyau=%d\n", c.min_x, c.max_x, c.min_y, c.max_y, w, h, k0);
    SatInput in; sat_input_init(&in, &c); sat_input_open_state(&in, k0);
    uint64_t t0 = mono_ms(), end = t0 + (uint64_t)secs * 1000u; unsigned nev = 0, ng = 0;
    for (;;) {
        uint64_t now = mono_ms(); if (now >= end) break;
        struct pollfd pf = {fd, POLLIN, 0};
        int pr = poll(&pf, 1, (int)(end - now));
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) continue;
        /* struct input_event 32 bits : 2×4 octets de temps + type, code, valeur = 16 octets */
        unsigned char b[16 * 64]; ssize_t n = read(fd, b, sizeof b);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n == 0 && end_on_eof) break;
        if (n <= 0 || n % 16) { fprintf(stderr, "sat-touchlog : lecture inattendue (%zd)\n", n); close(fd); return 4; }
        now = mono_ms();
        for (ssize_t o = 0; o < n; o += 16) {
            uint16_t type, code; int32_t val;
            memcpy(&type, b + o + 8, 2); memcpy(&code, b + o + 10, 2); memcpy(&val, b + o + 12, 4);
            printf("ev %llu %u %u %d\n", (unsigned long long)(now - t0), type, code, val); nev++;
            SatEvent g;
            if (sat_input_feed(&in, type, code, val, now, &g) > 0) {
                printf("geste %llu %s %d %d\n", (unsigned long long)(now - t0), name(g.type), g.x, g.y); ng++; }
            if (in.want_resync) {
                int kc;
#ifdef SAT_LAB
                if (end_on_eof) kc = lab_contacts; else
#endif
                kc = sat_evdev_contacts(fd);
                int k = sat_input_resync(&in, kc, now, &g);
                if (k > 0) { printf("geste %llu %s %d %d (resync)\n", (unsigned long long)(now - t0), name(g.type), g.x, g.y); ng++; }
            }
        }
    }
    close(fd);
    printf("fin : %u événements, %u gestes\n", nev, ng);
    return 0;
}
