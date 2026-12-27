/* sat_demo.c — démonstrateur natif Eidolon Satellite (Claude, 20/12/2026).
 *
 * Assemble le moteur d'interface de GPT (experiments/gpt-satellite/ui, PR #4)
 * et les adaptateurs sat_hal (PR #3) en un seul binaire statique destiné à
 * l'image de démarrage en RAM. Aucun réseau, aucune écriture de fichier, aucun
 * périphérique de capture ou bloc : il écrit uniquement dans le framebuffer.
 *
 * Mode appareil :
 *   sat-demo --fb /dev/fb0 --input /dev/input/eventN [--rotation 0|90|180|270]
 *            [--swap-xy] [--invert-x] [--invert-y] [--pressure-min P]
 *            [--clock "AAAA-MM-JJ HH:MM:SS"] [--demo-data] [--seconds S]
 *            [--fb-pan]   (FBIOPAN_DISPLAY de la page visible après chaque image ; sprdfb)
 * Mode simulation (hôte ou QEMU, aucun /dev) :
 *   sat-demo --sim-fb LxH:BPP:ROT --events FICHIER --out IMAGE.ppm [mêmes options]
 *     FICHIER = suite brute de struct input_event, rejouée à 20 ms d'écart.
 *
 * Statistiques sur stderr (toutes les 50 images et à la fin) : temps moyen et
 * maximal de rendu et de copie, en ms. C'est l'outil de mesure prévu sur
 * appareil ; les valeurs sous QEMU ne valent rien.
 */
#define _GNU_SOURCE
#include "panel.h"
#include "sat_hal.h"
#include "sat_hal_linux.h"
#include "sat_hal_drm.h"
#ifdef SAT_PREFS
/* Sauvegarde des préférences par le travailleur sat-prefsd (banc ; JAMAIS dans
 * l'image RAM embarquée) : l'interface n'envoie qu'un record EPPF de 64 octets. */
#include "sat_prefs_client.h"
#endif
#ifdef SAT_POWER
/* Politique d'écran de GPT (PR #11/#12) : PanelState.screen est la SEULE source des
 * profils ; la HAL ne garde aucune copie. Compilée seulement si l'UI la fournit. */
#include "../power/panel_power.h"
#include "../power/panel_backlight.h"
#endif
#ifdef SAT_DEMO_NET
#include "sat_netui.h"
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <linux/input.h>

static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }

static uint64_t mono_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static uint64_t mono_us(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
/* SAT_LAB : modes de banc (framebuffer simulé, rejeu, écriture PPM, --seconds).
 * Absents des binaires embarqués : la constante LAB = 0 supprime ces branches
 * et les options correspondantes sont refusées (revue GPT 7894346611). */
#ifdef SAT_LAB
#define LAB 1
#else
#define LAB 0
#endif
static int usage(void) {
    fprintf(stderr, "usage : sat-demo --fb /dev/fbN --input /dev/input/eventN [options]\n"
#ifdef SAT_LAB
                    "        sat-demo --sim-fb LxH:BPP:ROT --events F --out F.ppm [options]\n"
                    "        sat-demo --sim-fb LxH:BPP:ROT --input FIFO [--out F.ppm] [options]   (banc)\n"
#endif
#ifdef SAT_PREFS
                    "        préférences (banc) : --prefs-worker CHEMIN_ABSOLU --prefs-dir DOSSIER_ABSOLU\n"
#endif
                    "codes : 0 arrêt demandé ; 1 rendu ; 2 usage ; 3 périphérique absent ; 4 périphérique perdu ;\n        5 présentation en échec > 2 s ; 6 politique d'écran ; 7 rétroéclairage\n");
    return 2;
}
static PanelPointerEvent map(SatEvType t) {
    return t == SAT_EV_DOWN ? PANEL_DOWN : t == SAT_EV_MOVE ? PANEL_MOVE : t == SAT_EV_UP ? PANEL_UP : PANEL_CANCEL;
}

typedef struct { uint64_t n, draw_us, blit_us, draw_max, blit_max; } Stats;
static void stats_print(const Stats *s, const char *when) {
    if (!s->n) return;
    fprintf(stderr, "[sat-demo] %s : %llu images, rendu moyen %.2f ms (max %.2f), copie moyenne %.2f ms (max %.2f)\n",
            when, (unsigned long long)s->n, s->draw_us / 1000.0 / s->n, s->draw_max / 1000.0,
            s->blit_us / 1000.0 / s->n, s->blit_max / 1000.0);
}

int main(int argc, char **argv) {
    const char *fb_path = NULL, *in_path = NULL, *sim = NULL, *events = NULL, *out = NULL, *clk = NULL;
    int rotation = 0, demo = 0, seconds = 0, fbpan = 0, pan_warned = 0;
    int power_on = 0; const char *bl_name = NULL, *bl_sysfs = "/sys"; (void)power_on; (void)bl_name; (void)bl_sysfs;
    int bl_fd_arg = -1, lab_fail_wake = 0; (void)bl_fd_arg; (void)lab_fail_wake;
#ifdef SAT_PREFS
    const char *prefs_worker = NULL, *prefs_dir = NULL; SatPrefs prefs; memset(&prefs, 0, sizeof prefs); prefs.rfd = prefs.wfd = -1;
#endif
    int rc = 0;   /* code de sortie d'une erreur de boucle : jamais un faux succès */
    SatCalib cal; memset(&cal, 0, sizeof cal); cal.move_threshold = 2;
#ifdef SAT_DEMO_NET
    SatNetCfg ncfg; memset(&ncfg, 0, sizeof ncfg); ncfg.worker = "/bin/sat-netd"; ncfg.setup_ms = 20000;
    int net = 0;
#ifdef SAT_LAB
    const char *lab_chat = NULL;   /* banc : question posée dès WELCOME (chat + visuels, données fictives) */
    int lab_replay = 0;            /* banc SYNTHÉTIQUE seulement : reposer une question perdue ; défaut : jamais */
#endif
#endif
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--fb") && v) fb_path = argv[++i];
        else if (!strcmp(a, "--input") && v) in_path = argv[++i];
#ifdef SAT_LAB
        else if (!strcmp(a, "--sim-fb") && v) sim = argv[++i];
        else if (!strcmp(a, "--events") && v) events = argv[++i];
        else if (!strcmp(a, "--out") && v) out = argv[++i];
#endif
        else if (!strcmp(a, "--rotation") && v) rotation = atoi(argv[++i]);
        else if (!strcmp(a, "--clock") && v) clk = argv[++i];
#ifdef SAT_LAB
        else if (!strcmp(a, "--seconds") && v) seconds = atoi(argv[++i]);
#endif
        else if (!strcmp(a, "--pressure-min") && v) cal.pressure_min = atoi(argv[++i]);
        else if (!strcmp(a, "--swap-xy")) cal.swap_xy = 1;
        else if (!strcmp(a, "--invert-x")) cal.invert_x = 1;
        else if (!strcmp(a, "--invert-y")) cal.invert_y = 1;
        else if (!strcmp(a, "--demo-data")) demo = 1;
        else if (!strcmp(a, "--fb-pan")) fbpan = 1;
#ifdef SAT_POWER
        else if (!strcmp(a, "--power")) power_on = 1;
        else if (!strcmp(a, "--backlight") && v) bl_name = argv[++i];
        else if (!strcmp(a, "--sysfs") && v) bl_sysfs = argv[++i];
        else if (!strcmp(a, "--backlight-fd") && v) bl_fd_arg = atoi(argv[++i]);
#ifdef SAT_LAB
        else if (!strcmp(a, "--lab-fail-wake") && v) lab_fail_wake = atoi(argv[++i]);
#endif
#endif
#ifdef SAT_PREFS
        else if (!strcmp(a, "--prefs-worker") && v) prefs_worker = argv[++i];
        else if (!strcmp(a, "--prefs-dir") && v) prefs_dir = argv[++i];
#endif
#ifdef SAT_DEMO_NET
        else if (!strcmp(a, "--net") && i + 7 < argc) {   /* IPv4 PORT NOM CA CERT CLÉ SPKI */
            net = 1; ncfg.ip = argv[++i]; ncfg.port = argv[++i]; ncfg.name = argv[++i];
            ncfg.ca = argv[++i]; ncfg.cert = argv[++i]; ncfg.key = argv[++i]; ncfg.pin = argv[++i];
        }
        else if (!strcmp(a, "--net-worker") && v) ncfg.worker = argv[++i];
        else if (!strcmp(a, "--net-setup-ms") && v) ncfg.setup_ms = (unsigned)atoi(argv[++i]);
#ifdef SAT_LAB
        else if (!strcmp(a, "--lab-chat") && v) lab_chat = argv[++i];
        else if (!strcmp(a, "--lab-chat-replay-synthetic")) lab_replay = 1;
#endif
#endif
        else return usage();
    }
    const int simulate = LAB && sim != NULL;
    /* --sim-fb + --input FIFO : banc « temps réel » (poll, perte du périphérique)
     * sans ioctl evdev ; --sim-fb + --events + --out : rejeu déterministe. */
    int live_sim = simulate && in_path;
    if (simulate && fbpan) return usage();   /* pan : vrai framebuffer seulement */
#ifdef SAT_POWER
    if (bl_name && (simulate || !power_on)) return usage();   /* rétroéclairage : vrai écran et --power */
    if (bl_fd_arg >= 0 && !bl_name) return usage();
    /* DRM à tampon unique : DIRTYFB n'est PAS une preuve de balayage de la nouvelle image
     * (contrairement au flip confirmé de panel_kms) : pas de rétroéclairage réel avec lui */
    if (bl_name && fb_path && !strncmp(fb_path, "/dev/dri/", 9)) {
        fprintf(stderr, "--backlight refusé avec le DRM à tampon unique (présentation non confirmée)\n"); return 2; }
#endif
    if (simulate ? fb_path || (live_sim ? events != NULL : !(events && out)) : !(fb_path && in_path)) return usage();
#ifdef SAT_DEMO_NET
    /* réseau : boucle temps réel seulement, jamais avec des données synthétiques */
    if (net && ((simulate && !live_sim) || demo || ncfg.setup_ms < 100 || ncfg.setup_ms > 120000)) return usage();
#endif

    /* ---------- écran ---------- */
    SatFb fb; size_t map_len = 0; void *map_base = NULL; int fbfd = -1; uint8_t *simmem = NULL;
    SatDrm drm; int use_drm = 0; drm.fd = -1;
    if (simulate) {
        int w, h, bpp;
        if (sscanf(sim, "%dx%d:%d:%d", &w, &h, &bpp, &rotation) != 4) return usage();
        memset(&fb, 0, sizeof fb);
        fb.xres = w; fb.yres = h; fb.bpp = bpp; fb.rotation = rotation; fb.line_length = w * bpp / 8;
        if (bpp == 16) { fb.r_off = 11; fb.r_len = 5; fb.g_off = 5; fb.g_len = 6; fb.b_off = 0; fb.b_len = 5; }
        else { fb.r_off = 16; fb.r_len = 8; fb.g_off = 8; fb.g_len = 8; fb.b_off = 0; fb.b_len = 8; }
        if (w < 16 || h < 16 || w > 4096 || h > 4096) return usage();
        simmem = calloc((size_t)fb.line_length, (size_t)h);
        if (!simmem) return 1;
        fb.mem = simmem;
        if (sat_fb_validate(&fb)) { fprintf(stderr, "framebuffer simulé invalide\n"); return 3; }
    } else {
        if (!strncmp(fb_path, "/dev/dri/", 9)) {          /* noyau amont : DRM/KMS (sat_hal_drm.c) */
            if (sat_drm_open(fb_path, rotation, &drm, &fb)) { fprintf(stderr, "DRM %s : %s\n", fb_path, strerror(errno)); return 3; }
            use_drm = 1;
        } else {
            fbfd = sat_fbdev_open(fb_path, rotation, &fb, &map_base, &map_len);
            if (fbfd < 0) { fprintf(stderr, "framebuffer %s : %s\n", fb_path, strerror(errno)); return 3; }
        }
    }
    int lw, lh; sat_fb_logical_size(&fb, &lw, &lh);
    fprintf(stderr, "[sat-demo] framebuffer %dx%d %d bpp pas %d octets, rotation %d → surface logique %dx%d\n",
            fb.xres, fb.yres, fb.bpp, fb.line_length, fb.rotation, lw, lh);
    if (!((lw == 800 && lh == 480) || (lw == 1280 && lh == 800))) {
        /* contrat GPT : seules ces tailles sont prises en charge, ne rien supposer d'autre */
        fprintf(stderr, "surface logique %dx%d non prise en charge par le moteur (800x480, 1280x800)\n", lw, lh);
        return 3;
    }
    uint16_t *buf = calloc((size_t)lw * lh, sizeof *buf);
    if (!buf) return 1;

    /* ---------- tactile ---------- */
    int evfd;
    if (live_sim) {
        evfd = open(in_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (evfd < 0) { fprintf(stderr, "entrée %s : %s\n", in_path, strerror(errno)); return 3; }
        cal.min_x = 0; cal.max_x = 4095; cal.min_y = 0; cal.max_y = 4095;
    } else if (simulate) {
        evfd = open(events, O_RDONLY | O_CLOEXEC);
        if (evfd < 0) { fprintf(stderr, "événements %s : %s\n", events, strerror(errno)); return 3; }
        cal.min_x = 0; cal.max_x = 4095; cal.min_y = 0; cal.max_y = 4095;
    } else {
        evfd = sat_evdev_open(in_path, &cal);
        if (evfd < 0) { fprintf(stderr, "tactile %s : %s\n", in_path, strerror(errno)); return 3; }
    }
    cal.screen_w = lw; cal.screen_h = lh;
    SatInput in;
    if (sat_input_init(&in, &cal)) { fprintf(stderr, "calibration invalide\n"); return 3; }
    if (!simulate) {   /* doigt déjà posé à l'ouverture (ou état inconnu) : pas d'appui avant relâchement */
        int contacts = sat_evdev_contacts(evfd);
        sat_input_open_state(&in, contacts);
        fprintf(stderr, "[sat-demo] contacts à l'ouverture : %d%s\n", contacts, contacts ? " → appui bloqué jusqu'au relâchement" : "");
    }
    fprintf(stderr, "[sat-demo] tactile plages x %d..%d y %d..%d%s%s%s\n", cal.min_x, cal.max_x, cal.min_y, cal.max_y,
            cal.swap_xy ? " swap" : "", cal.invert_x ? " inv-x" : "", cal.invert_y ? " inv-y" : "");

    /* ---------- état de l'interface ---------- */
    int replay = simulate && !live_sim;
    uint64_t t0 = replay ? 1000 : mono_ms(), now = t0;
    int voice = 1;
#ifdef SAT_DEMO_NET
    if (net) voice = 0;   /* premier essai réseau : affichage seul, aucune capacité vocale annoncée */
#endif
    PanelState st; panel_init(&st, voice); panel_tick(&st, now);
#ifdef SAT_DEMO_NET
    SatNet netw;
#ifdef SAT_LAB
    /* labo chat/visuels (GPT 7894711846) : chat_capable et arène AVANT satnet_init ; jamais dans l'image RAM */
    static uint16_t arena[PANEL_IMAGE_PIXELS];
    if (lab_chat) {
        if (!net) return usage();
        st.chat_capable = 1;
        if (panel_visual_attach(&st, arena, PANEL_IMAGE_PIXELS)) { fprintf(stderr, "arène visuelle refusée\n"); return 3; }
        fprintf(stderr, "[sat-demo] labo chat : capacité CHAT + VISUAL, arène %zu octets\n", sizeof arena);
    }
    /* plusieurs questions séparées par « || », posées l'une après l'autre (conversation multi-tours) */
    char lab_q[20][PANEL_CHAT_PROMPT + 1]; int lab_n = 0, lab_i = 0; uint64_t lab_next = 0;
    if (lab_chat) {
        const char *q = lab_chat;
        while (*q && lab_n < 20) {
            const char *e = strstr(q, " || "); size_t l = e ? (size_t)(e - q) : strlen(q);
            if (l > PANEL_CHAT_PROMPT) return usage();
            memcpy(lab_q[lab_n], q, l); lab_q[lab_n++][l] = 0; q = e ? e + 4 : q + l;
        }
    }
    int chat_sent = 0, prev_visual = 0, first_frag = 0, prev_conn = 0; uint64_t chat_t0 = 0; PanelChatPhase prev_phase = st.chat_phase;
    if (lab_replay && !lab_chat) return usage();
#endif
    if (net && satnet_init(&netw, &st, &ncfg)) return 3;
    if (net) { fprintf(stderr, "[sat-demo] réseau actif (travailleur %s, affichage seul)\n", ncfg.worker); }
#endif
    if (demo) {   /* données SYNTHÉTIQUES, affichées comme telles par le moteur */
        panel_connect(&st, 1);
        panel_snapshot(&st, 1440, 350, 68, 0);
        panel_room_snapshot(&st, ROOM_SALON, 215, 45);
    }
    if (clk) {
        PanelClock c;
        if (sscanf(clk, "%d-%d-%d %d:%d:%d", &c.year, &c.month, &c.day, &c.hour, &c.minute, &c.second) != 6 ||
            panel_set_clock(&st, c)) { fprintf(stderr, "horloge invalide\n"); return 2; }
    }

#ifdef SAT_PREFS
    /* avant l'entrée tactile et la politique d'écran : un record chargé fixe la pièce et les profils */
    if ((prefs_worker != NULL) != (prefs_dir != NULL)) return usage();
    if (prefs_worker && sat_prefs_start(&prefs, &st, prefs_worker, prefs_dir, 2000) < 0)
        fprintf(stderr, "[sat-demo] préférences : %s (interface utilisable, en mémoire seulement)\n", "travailleur indisponible ou fichier refusé");
#endif
#ifdef SAT_POWER
    PanelPower pw; memset(&pw, 0, sizeof pw);
    PanelBacklight bl; memset(&bl, 0, sizeof bl); int blfd = -1;
    unsigned pw_changes = 0, pw_last = 1000, pw_swallowed = 0; int pw_prev_phase = -1;
    int lab_fails_left = 0, was_waiting = 0; (void)lab_fails_left; (void)was_waiting;
    if (power_on) {
        if (bl_name) {
            /* entrée de classe EXPLICITE, sous le sysfs dédié fourni par sat-init ;
             * instantané en lecture seule, aucune écriture avant la première image */
            static const char ok[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.:";
            char bp[256];
            if (!bl_name[0] || strlen(bl_name) > 64 || strspn(bl_name, ok) != strlen(bl_name) || bl_name[0] == '.' ||
                snprintf(bp, sizeof bp, "%s/class/backlight/%s", bl_sysfs, bl_name) >= (int)sizeof bp) return usage();
            /* sat-init peut passer un descripteur déjà ouvert, puis détacher son sysfs RW :
             * plus aucun chemin vers un sysfs inscriptible n'est visible des autres processus */
            if (bl_fd_arg >= 0) { blfd = bl_fd_arg; (void)fcntl(blfd, F_SETFD, FD_CLOEXEC); }
            else blfd = open(bp, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (blfd < 0 || panel_bl_start(&bl, &panel_bl_linux_ops, &blfd) < 0) {
                fprintf(stderr, "rétroéclairage %s : %s\n", bl_name, strerror(errno)); return 3; }
        }
        if (panel_power_init(&pw, &st, now, 1) < 0) { fprintf(stderr, "politique d'écran refusée\n"); return 2; }
        fprintf(stderr, "[sat-demo] politique d'écran : pièce %d, actif %u %%, atténué %u %%, délais %u/%u ms%s\n",
                (int)st.room, st.screen[st.room].active_pct, st.screen[st.room].dim_pct,
                (unsigned)st.screen[st.room].dim_ms, (unsigned)st.screen[st.room].off_ms, bl_name ? "" : " (sans rétroéclairage)");
    }
#define UI_POINTER(x, y, e) do { if (power_on) { int was_fwd = pw.forwarding; \
        if (panel_power_pointer(&pw, &st, lw, lh, (x), (y), (e), now) < 0) { fprintf(stderr, "politique d'écran en défaut\n"); rc = 6; stop = 1; } \
        if ((e) == PANEL_DOWN && !pw.forwarding && !was_fwd) pw_swallowed++; } \
        else panel_pointer(&st, lw, lh, (x), (y), (e), now); } while (0)
#else
#define UI_POINTER(x, y, e) panel_pointer(&st, lw, lh, (x), (y), (e), now)
#endif
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    Stats stx = {0};
    unsigned pres_fail = 0; uint64_t pres_fail_t0 = 0;
    uint64_t last_draw = 0;
    int dirty = 1, eof = 0, lost = 0;
    /* mesure de fluidité : durée de chaque itération (hors attente) et retard de réveil */
    uint64_t it_n = 0, it_max = 0, it_sum = 0, late_max = 0, it_over50 = 0, t_wake = 0;
    unsigned presses = 0; int prev_press = 0;   /* fronts montants de l'appui PTT sur tout l'essai */
    while (!stop) {
        SatEvent ev[16]; int n;
        if (replay) {
            /* rejoue au plus 4 événements bruts par pas de 20 ms */
            n = 0;
            struct input_event raw[4];
            ssize_t r = read(evfd, raw, sizeof raw);
            if (r < 0) { fprintf(stderr, "lecture événements : %s\n", strerror(errno)); return 1; }
            if (r % (ssize_t)sizeof raw[0]) { fprintf(stderr, "fichier d'événements tronqué\n"); return 1; }
            if (r == 0) eof = 1;
            for (int i = 0; i < (int)(r / (ssize_t)sizeof raw[0]); i++)
                if (sat_input_feed(&in, raw[i].type, raw[i].code, raw[i].value, now, &ev[n])) n++;
            now += 20;
        } else {
            /* gestes déjà en file : ne pas attendre le noyau (timeout 0) */
            struct pollfd pf[3] = {{ evfd, POLLIN, 0 }, { -1, POLLIN, 0 }, { -1, POLLIN, 0 }};
#ifdef SAT_PREFS
            pf[2].fd = sat_prefs_fd(&prefs);
#endif
            int tmo = sat_input_pending(&in) ? 0 : 100;
#ifdef SAT_DEMO_NET
            if (net) { pf[1].fd = satnet_fd(&netw); int nt = satnet_timeout(&netw, mono_ms()); if (nt < tmo) tmo = nt; }
#endif
            if (t_wake) {   /* fin d'itération précédente */
                uint64_t w = mono_us() - t_wake;
                it_n++; it_sum += w; if (w > it_max) it_max = w; if (w > 50000) it_over50++;
            }
            uint64_t t_poll = mono_us();
            int pr = poll(pf, 3, tmo);
            t_wake = mono_us();
            if (pr == 0 && t_wake - t_poll > (uint64_t)tmo * 1000u && t_wake - t_poll - (uint64_t)tmo * 1000u > late_max)
                late_max = t_wake - t_poll - (uint64_t)tmo * 1000u;
            struct pollfd p = pf[0];
            if (pf[0].revents) pr = 1; else pr = pr > 0 ? 0 : pr;
            now = mono_ms();
            if (pr < 0 && errno != EINTR) { lost = 1; fprintf(stderr, "poll : %s\n", strerror(errno)); break; }
            if (pr > 0 && (p.revents & (POLLERR | POLLHUP | POLLNVAL))) {   /* périphérique perdu */
                SatEvent c; if (sat_input_reset(&in, now, &c)) UI_POINTER(c.x, c.y, PANEL_CANCEL);
                fprintf(stderr, "tactile perdu (poll 0x%x)\n", (unsigned)p.revents); lost = 1; break;
            }
            n = 0;
            if ((pr > 0 && (p.revents & POLLIN)) || sat_input_pending(&in)) {
                n = sat_evdev_read(evfd, &in, now, ev, 16);
                if (n < 0) {   /* périphérique perdu : CANCEL, puis arrêt propre */
                    SatEvent c; if (sat_input_reset(&in, now, &c)) UI_POINTER(c.x, c.y, PANEL_CANCEL);
                    fprintf(stderr, "tactile perdu : %s\n", strerror(errno)); lost = 1; break;
                }
            }
            if (seconds > 0 && now - t0 >= (uint64_t)seconds * 1000u) break;
            for (int i = 0; i < n; i++) { UI_POINTER(ev[i].x, ev[i].y, map(ev[i].type)); dirty = 1; }
            n = 0;
#ifdef SAT_DEMO_NET
            /* réseau APRÈS le tactile : un échec réseau ne retarde jamais une annulation */
            if (net) {
                int was = st.connected, ws = st.has_snapshot;
                satnet_step(&netw, now, pf[1].revents);
                if (st.connected != was || st.has_snapshot != ws) dirty = 1;
#ifdef SAT_LAB
                if (lab_chat) {
                    if (st.connected && !chat_sent && lab_i < lab_n && st.chat_phase != CHAT_BUSY && now >= lab_next) {
                        st.page = PANEL_CHAT;
                        if (!panel_chat_edit(&st, lab_q[lab_i]) && !panel_chat_submit(&st)) {
                            chat_sent = 1; chat_t0 = now; dirty = 1;
                            fprintf(stderr, "[sat-demo] labo chat : question %d envoyée\n", lab_i + 1);
                        }
                    }
                    if (st.chat_visual != prev_visual) {
                        fprintf(stderr, "[sat-demo] visuel %d reçu en %llu ms (%ux%u)\n", st.chat_visual,
                                (unsigned long long)(now - chat_t0), (unsigned)st.image_width, (unsigned)st.image_height);
                        prev_visual = st.chat_visual; dirty = 1;
                    }
                    if (st.chat_phase != prev_phase) {
                        if (st.chat_phase == CHAT_DONE) {
                            fprintf(stderr, "[sat-demo] réponse complète en %llu ms\n", (unsigned long long)(now - chat_t0));
                            char t[161]; size_t k = 0;   /* extrait affiché : ASCII imprimable, le reste en « . » */
                            for (size_t j = 0; j < st.chat_answer_len && k < sizeof t - 1; j++)
                                t[k++] = st.chat_answer[j] >= 0x20 && st.chat_answer[j] < 0x7f ? st.chat_answer[j] : '.';
                            t[k] = 0; fprintf(stderr, "[sat-demo] réponse %d : %s\n", lab_i + 1, t);
                            lab_i++; chat_sent = 0; lab_next = now + 500;   /* question suivante */
                        }
                        prev_phase = st.chat_phase; dirty = 1;
                    }
                    /* premier fragment raster accepté : événement UNIQUE (ni journal ni redessin par fragment) */
                    if (st.image_loading && st.image_received > 0 && !first_frag) {
                        first_frag = 1;
                        fprintf(stderr, "[sat-demo] premier fragment accepté (%zu/%u pixels)\n", (size_t)st.image_received, st.image_width * st.image_height);
                    }
                    if (prev_conn && !st.connected)   /* état du visuel juste après la perte (sat_client_close est déjà passé) */
                        fprintf(stderr, "[sat-demo] perte : pixels %zu/%u, chargement %d, visuel %d, phase %d\n", (size_t)st.image_received,
                                st.image_width * st.image_height, st.image_loading, st.chat_visual, (int)st.chat_phase);
                    prev_conn = st.connected;
                    /* question perdue : JAMAIS reposée par défaut (une réponse perdue peut être enregistrée par le Core) */
                    if (lab_replay && !st.connected && chat_sent && st.chat_phase != CHAT_BUSY && st.chat_phase != CHAT_DONE) {
                        chat_sent = 0; first_frag = 0;
                        fprintf(stderr, "[sat-demo] rejeu SYNTHÉTIQUE explicite : la question sera reposée\n");
                    }
                }
#endif
            }
#endif
        }
        for (int i = 0; i < n; i++) { UI_POINTER(ev[i].x, ev[i].y, map(ev[i].type)); dirty = 1; }
        panel_tick(&st, now);
#ifdef SAT_PREFS
        /* après les événements locaux : demande en attente envoyée, acquittements traités
         * (lecture non bloquante : jamais d'attente disque dans la boucle d'affichage) */
        { PanelPrefsStatus ps = st.prefs_status; int pd = st.prefs_dirty;
          sat_prefs_step(&prefs, &st, POLLIN);
          if (st.prefs_status != ps || st.prefs_dirty != pd) dirty = 1; }
#endif
        unsigned interval = 166;                     /* ≈ 6 Hz pour les animations */
#ifdef SAT_POWER
        uint64_t gen = 0;
        if (power_on) {
            if (panel_power_tick(&pw, &st, now) < 0) { fprintf(stderr, "politique d'écran en défaut\n"); rc = 6; break; }
            interval = panel_power_frame_interval(&pw);   /* 0 : écran éteint, aucun rendu */
            gen = panel_power_frame_token(&pw);
        }
#endif
        if (interval && (dirty || now - last_draw >= interval)) {
            uint64_t a = mono_us();
            if (panel_draw(&st, (PanelSurface){buf, lw, lh, lw})) { fprintf(stderr, "rendu refusé\n"); rc = 1; break; }
            uint64_t b = mono_us();
            /* présentation = blit ET pan/DIRTYFB requis, tous réussis ; sinon l'image n'est
             * PAS acquittée : pas de lumière après un réveil, geste en cours annulé */
            int pres = sat_fb_blit(&fb, buf, lw, lh, lw, (SatRect){0, 0, lw, lh}) == 0;
            if (pres && fbpan && fbfd >= 0 && sat_fbdev_pan(fbfd)) { pres = 0; if (!pan_warned) fprintf(stderr, "[sat-demo] pan refusé : %s\n", strerror(errno)); pan_warned = 1; }
            if (pres && use_drm && sat_drm_present(&drm)) { pres = 0; if (!pan_warned) fprintf(stderr, "[sat-demo] DIRTYFB refusé : %s\n", strerror(errno)); pan_warned = 1; }
#ifdef SAT_POWER
#ifdef SAT_LAB
            /* banc : les N premières présentations après CHAQUE réveil échouent */
            if (power_on && pw.await_frame && !was_waiting && stx.n > 0) lab_fails_left = lab_fail_wake;
            if (power_on) was_waiting = pw.await_frame;
            if (lab_fails_left > 0 && pres) { pres = 0; lab_fails_left--; fprintf(stderr, "[sat-demo] banc : présentation forcée en échec\n"); }
#endif
#endif
            uint64_t c = mono_us();
            if (!pres) {
                pres_fail++; if (!pres_fail_t0) pres_fail_t0 = now;
#ifdef SAT_POWER
                int touching = power_on ? pw.forwarding : st.pointer_down;
#else
                int touching = st.pointer_down;
#endif
                if (touching) UI_POINTER(0, 0, PANEL_CANCEL);   /* aucun geste sur une image non affichée */
                if (now - pres_fail_t0 > 2000) { fprintf(stderr, "présentation en échec depuis plus de 2 s : arrêt\n"); rc = 5; break; }
            } else {
                pres_fail_t0 = 0;
#ifdef SAT_POWER
                /* image de CE tour réellement transmise : seule elle autorise la lumière */
                if (power_on && panel_power_frame_presented(&pw, &st, gen, now) < 0) { fprintf(stderr, "politique d'écran en défaut\n"); rc = 6; break; }
#endif
            }
            stx.n++; stx.draw_us += b - a; stx.blit_us += c - b;
            if (b - a > stx.draw_max) stx.draw_max = b - a;
            if (c - b > stx.blit_max) stx.blit_max = c - b;
            if (stx.n % 50 == 0) stats_print(&stx, "intermédiaire");
            last_draw = now; dirty = 0;
        }
#ifdef SAT_POWER
        if (power_on) {
            unsigned want = panel_power_brightness(&pw, &st);
            if (bl_name && panel_bl_apply(&bl, want) < 0) { fprintf(stderr, "rétroéclairage : %s\n", strerror(errno)); rc = 7; break; }
            if (want != pw_last || (int)pw.phase != pw_prev_phase) {
                if (want != pw_last) pw_changes++;
                fprintf(stderr, "[sat-demo] écran : phase %d, luminosité %u %% (t=%llu ms)\n", (int)pw.phase, want, (unsigned long long)(now - t0));
                pw_last = want; pw_prev_phase = (int)pw.phase;
            }
        }
#endif
        if (st.pressing && !prev_press) presses++;
        prev_press = st.pressing;
        if (replay && eof) break;
    }
    if (t_wake) {   /* dernière itération comptée aussi */
        uint64_t w = mono_us() - t_wake;
        it_n++; it_sum += w; if (w > it_max) it_max = w; if (w > 50000) it_over50++;
    }
    if (rc == 0 && pres_fail) fprintf(stderr, "[sat-demo] présentations en échec : %u\n", pres_fail);
    if (lost) {
        /* jamais d'écran figé en état PTT : relâchement forcé du moteur puis une
         * dernière image sans appui, avant de rendre la main à sat-init (mire) */
        panel_cancel(&st); panel_tick(&st, now);
        if (!panel_draw(&st, (PanelSurface){buf, lw, lh, lw})) sat_fb_blit(&fb, buf, lw, lh, lw, (SatRect){0, 0, lw, lh});
        if (fbpan && fbfd >= 0) (void)sat_fbdev_pan(fbfd);
        if (use_drm) (void)sat_drm_present(&drm);
    }
    stats_print(&stx, "fin");
#ifdef SAT_PREFS
    if (prefs_worker) {
        /* dernière demande en vol : on laisse au travailleur jusqu'à 2 s pour l'acquitter */
        for (int i = 0; i < 200 && prefs.in_flight && sat_prefs_fd(&prefs) >= 0; i++) {
            struct pollfd q = {sat_prefs_fd(&prefs), POLLIN, 0};
            if (poll(&q, 1, 10) > 0) sat_prefs_step(&prefs, &st, q.revents);
        }
        fprintf(stderr, "[sat-demo] préférences : statut %d, modifié %d, %u acquittement(s), %u ancien(s), %u attente(s) de quota\n",
                (int)st.prefs_status, st.prefs_dirty, prefs.acks, prefs.stale_acks, prefs.quota_waits);
        sat_prefs_stop(&prefs);
    }
#endif
#ifdef SAT_POWER
    if (power_on) {
        fprintf(stderr, "[sat-demo] écran : %u changements de luminosité, %u appui(s) de réveil avalé(s), phase finale %d\n",
                pw_changes, pw_swallowed, (int)pw.phase);
        if (bl_name && panel_bl_close(&bl) < 0) fprintf(stderr, "[sat-demo] rétroéclairage : restauration non confirmée\n");
        if (blfd >= 0) close(blfd);
    }
#endif
    if (it_n) fprintf(stderr, "[sat-demo] boucle UI : %llu itérations, travail moyen %.2f ms, max %.2f ms, >50 ms : %llu, retard de réveil max %.2f ms\n",
                      (unsigned long long)it_n, it_sum / 1000.0 / it_n, it_max / 1000.0, (unsigned long long)it_over50, late_max / 1000.0);
#ifdef SAT_DEMO_NET
    if (net) {
        fprintf(stderr, "[sat-demo] réseau : connecté %d, instantané %d, horloge %d\n", st.connected, netw.client.have_snapshot, netw.client.have_clock);
#ifdef SAT_LAB
        if (lab_chat) fprintf(stderr, "[sat-demo] chat : phase %d, visuel %d, chargement %d, pixels %zu/%u\n", (int)st.chat_phase,
                              st.chat_visual, st.image_loading, (size_t)st.image_received, (unsigned)(st.image_width * st.image_height));
#endif
        satnet_shutdown(&netw);
    }
#endif
    fprintf(stderr, "[sat-demo] page finale %d appui %d%s\n", (int)st.page, st.pressing, lost ? " (périphérique perdu)" : "");
    fprintf(stderr, "[sat-demo] appuis armés pendant l'essai : %u\n", presses);

    if (simulate && out) {   /* image du framebuffer simulé, tel qu'il serait affiché */
        FILE *f = fopen(out, "wb");
        if (!f) { fprintf(stderr, "%s : %s\n", out, strerror(errno)); return 1; }
        fprintf(f, "P6\n%d %d\n255\n", fb.xres, fb.yres);
        for (int y = 0; y < fb.yres; y++) for (int x = 0; x < fb.xres; x++) {
            unsigned char p[3]; const uint8_t *s = fb.mem + (size_t)y * fb.line_length + (size_t)x * (fb.bpp / 8);
            if (fb.bpp == 16) { uint16_t v; memcpy(&v, s, 2);
                p[0] = (unsigned char)(((v >> 11) & 31) * 255 / 31); p[1] = (unsigned char)(((v >> 5) & 63) * 255 / 63);
                p[2] = (unsigned char)((v & 31) * 255 / 31); }
            else { uint32_t v; memcpy(&v, s, 4); p[0] = (unsigned char)(v >> 16); p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)v; }
            fwrite(p, 1, 3, f);
        }
        fclose(f);
    }
    if (simulate) {
        free(simmem);
    } else {
        if (use_drm) sat_drm_close(&drm); else sat_fbdev_close(fbfd, map_base, map_len);
    }
    close(evfd); free(buf);
    /* 0 : arrêt demandé (signal, --seconds, fin du rejeu) ; 4 : périphérique perdu ;
     * 1 rendu, 5 présentation, 6 politique d'écran, 7 rétroéclairage (après nettoyage) */
    if (rc) fprintf(stderr, "[sat-demo] arrêt sur erreur %d (nettoyage fait)\n", rc);
    return rc ? rc : (lost ? 4 : 0);
}
