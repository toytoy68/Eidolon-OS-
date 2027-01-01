/* test_hal.c — tests des adaptateurs écran/tactile (Claude, 20/12/2026).
 * Exécutés sur l'hôte et sous QEMU (ARMv5TE / Tegra 2). Aucune donnée matérielle. */
#define _GNU_SOURCE
#include "sat_hal.h"
#include "sat_hal_linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/input.h>

static int fails, total;
#define CHECK(c, msg) do { total++; if (!(c)) { fails++; printf("ÉCHEC %s (ligne %d)\n", msg, __LINE__); } } while (0)

/* ---------- tactile ---------- */
typedef struct { uint16_t t, c; int32_t v; } Ev;
static SatEvent got[64]; static int ngot;
static void run(SatInput *in, const Ev *e, int n) {
    for (int i = 0; i < n; i++) { SatEvent o; if (sat_input_feed(in, e[i].t, e[i].c, e[i].v, (uint64_t)i, &o)) got[ngot++] = o; }
}
static SatCalib calib(void) {
    SatCalib c = {0, 4095, 0, 4095, 0, 0, 0, 800, 480, 0, 2}; return c;
}
#define S EV_SYN, SYN_REPORT, 0

static void test_mt_b_tap(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, 7}, {EV_ABS, ABS_MT_POSITION_X, 2048},
               {EV_ABS, ABS_MT_POSITION_Y, 2048}, {EV_KEY, BTN_TOUCH, 1}, {EV_ABS, ABS_X, 2048}, {EV_ABS, ABS_Y, 2048}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {EV_KEY, BTN_TOUCH, 0}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 2 && got[0].type == SAT_EV_DOWN && got[1].type == SAT_EV_UP, "MT B : tape = DOWN puis UP");
    CHECK(got[0].x == 400 && got[0].y == 240, "MT B : centre brut → centre écran");
}
static void test_slide_move(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_TRACKING_ID, 1}, {EV_ABS, ABS_MT_POSITION_X, 100}, {EV_ABS, ABS_MT_POSITION_Y, 100}, {S},
               {EV_ABS, ABS_MT_POSITION_X, 105}, {S},          /* < seuil : pas de MOVE */
               {EV_ABS, ABS_MT_POSITION_X, 2000}, {S},         /* glissé : MOVE */
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 3 && got[0].type == SAT_EV_DOWN && got[1].type == SAT_EV_MOVE && got[2].type == SAT_EV_UP,
          "glissé : DOWN, MOVE (au-delà du seuil seulement), UP");
}
static void test_second_finger(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, 1}, {EV_ABS, ABS_MT_POSITION_X, 100},
               {EV_ABS, ABS_MT_POSITION_Y, 100}, {S},
               {EV_ABS, ABS_MT_SLOT, 1}, {EV_ABS, ABS_MT_TRACKING_ID, 2}, {EV_ABS, ABS_MT_POSITION_X, 3000}, {S},
               {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S},   /* doigt 1 levé, doigt 2 posé */
               {EV_ABS, ABS_MT_SLOT, 1}, {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S},   /* tout levé */
               {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, 3}, {EV_ABS, ABS_MT_POSITION_X, 200}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 4 && got[0].type == SAT_EV_DOWN && got[1].type == SAT_EV_CANCEL && got[2].type == SAT_EV_UP &&
          got[3].type == SAT_EV_DOWN,
          "second doigt : CANCEL, rien tant qu'un doigt reste, UP « tous levés », puis nouveau DOWN");
}
static void test_dropped(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_TRACKING_ID, 1}, {EV_ABS, ABS_MT_POSITION_X, 100}, {EV_ABS, ABS_MT_POSITION_Y, 100}, {S},
               {EV_SYN, SYN_DROPPED, 0}, {EV_ABS, ABS_MT_POSITION_X, 3000}, {S},  /* jeté */
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 3 && got[0].type == SAT_EV_DOWN && got[1].type == SAT_EV_CANCEL && got[2].type == SAT_EV_UP,
          "SYN_DROPPED : CANCEL, trame suivante jetée, UP sur relâchement EXPLICITE");
}
static void test_dropped_still_touching(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_TRACKING_ID, 1}, {EV_ABS, ABS_MT_POSITION_X, 100}, {EV_ABS, ABS_MT_POSITION_Y, 100}, {S},
               {EV_SYN, SYN_DROPPED, 0}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, 1}, {EV_ABS, ABS_MT_POSITION_X, 900}, {EV_ABS, ABS_MT_POSITION_Y, 900}, {S}, /* toujours posé */
               {EV_ABS, ABS_MT_POSITION_X, 1900}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, 2}, {EV_ABS, ABS_MT_POSITION_X, 50}, {EV_ABS, ABS_MT_POSITION_Y, 50}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 4 && got[0].type == SAT_EV_DOWN && got[1].type == SAT_EV_CANCEL && got[2].type == SAT_EV_UP &&
          got[3].type == SAT_EV_DOWN, "SYN_DROPPED doigt maintenu : ni DOWN ni MOVE avant relâchement, puis UP et nouveau DOWN");
}
static void test_dropped_idle(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_SYN, SYN_DROPPED, 0}, {S}, {S}, {S},                   /* trames vides : aucune preuve */
               {EV_ABS, ABS_MT_TRACKING_ID, 3}, {EV_ABS, ABS_MT_POSITION_X, 100}, {EV_ABS, ABS_MT_POSITION_Y, 100}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, 4}, {EV_ABS, ABS_MT_POSITION_X, 200}, {EV_ABS, ABS_MT_POSITION_Y, 200}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 3 && got[0].type == SAT_EV_CANCEL && got[1].type == SAT_EV_UP && got[2].type == SAT_EV_DOWN,
          "SYN_DROPPED au repos : CANCEL, contact suivant ignoré, UP au relâchement explicite, puis DOWN frais");
}
static void test_resync_and_open(void) {
    SatInput in; SatCalib c = calib(); SatEvent o; sat_input_init(&in, &c); ngot = 0;
    Ev d[] = { {EV_SYN, SYN_DROPPED, 0}, {S} }; run(&in, d, 2);
    CHECK(in.want_resync == 1, "SYN_DROPPED : relecture de l'état noyau demandée");
    CHECK(sat_input_resync(&in, -1, 5, &o) == 0 && in.blocked, "état noyau inconnu : reste bloqué");
    in.want_resync = 1;
    CHECK(sat_input_resync(&in, 1, 5, &o) == 0 && in.blocked, "un contact encore posé selon le noyau : reste bloqué");
    CHECK(sat_input_resync(&in, 0, 6, &o) == 1 && o.type == SAT_EV_UP && !in.blocked, "noyau : aucun contact → UP « tous levés »");
    sat_input_init(&in, &c); sat_input_open_state(&in, 1); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_TRACKING_ID, 9}, {EV_ABS, ABS_MT_POSITION_X, 10}, {EV_ABS, ABS_MT_POSITION_Y, 10}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 0 && in.blocked && in.want_resync, "ouverture doigt posé : ignoré ; relâchement = relecture noyau demandée");
    CHECK(sat_input_resync(&in, 0, 7, &o) == 0 && !in.blocked, "noyau : 0 contact → débloqué sans UP (moteur au repos)");
    Ev e2[] = { {EV_ABS, ABS_MT_TRACKING_ID, 10}, {S} };
    run(&in, e2, 2);
    CHECK(ngot == 0, "après relecture, contact sans position connue : pas de DOWN sur coordonnées périmées");
    sat_input_set_slot0_pos(&in, 2048, 2048);
    Ev e3[] = { {S} };
    run(&in, e3, 1);
    CHECK(ngot == 1 && got[0].type == SAT_EV_DOWN && got[0].x == 400, "positions relues dans le noyau : appui frais");
}
static void test_partial_coords(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_TRACKING_ID, 1}, {EV_ABS, ABS_MT_POSITION_X, 100}, {S},     /* Y manquant */
               {EV_ABS, ABS_MT_POSITION_Y, 100}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 1 && got[0].type == SAT_EV_DOWN && got[0].y == 12, "coordonnée partielle : pas de DOWN avant X et Y");
}
static void test_gpt_slot1_first(void) {   /* cas GPT n°1 (revue de f776e36) */
    SatInput in; SatCalib c = {0, 799, 0, 479, 0, 0, 0, 800, 480, 0, 0}; sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, 10}, {EV_ABS, ABS_MT_POSITION_X, 400},
               {EV_ABS, ABS_MT_POSITION_Y, 328}, {EV_KEY, BTN_TOUCH, 1}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {EV_KEY, BTN_TOUCH, 0}, {S},
               {EV_ABS, ABS_MT_SLOT, 1}, {EV_ABS, ABS_MT_TRACKING_ID, 11}, {EV_ABS, ABS_MT_POSITION_X, 10},
               {EV_ABS, ABS_MT_POSITION_Y, 10}, {EV_KEY, BTN_TOUCH, 1}, {S},           /* premier contact en slot 1 */
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {EV_KEY, BTN_TOUCH, 0}, {S},
               {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, 12}, {EV_ABS, ABS_MT_POSITION_X, 100},
               {EV_ABS, ABS_MT_POSITION_Y, 100}, {EV_KEY, BTN_TOUCH, 1}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 3 && got[0].type == SAT_EV_DOWN && got[1].type == SAT_EV_UP && got[2].type == SAT_EV_DOWN &&
          got[2].x == 100 && got[2].y == 100,
          "MT B : contact hors slot 0 au repos = aucun DOWN (ni anciennes coordonnées), puis appui slot 0 normal");
}
static void test_gpt_partial_kernel_state(void) {   /* cas GPT n°2 */
    SatInput in; SatCalib c = {0, 799, 0, 479, 0, 0, 0, 800, 480, 0, 0}; SatEvent o; sat_input_init(&in, &c); ngot = 0;
    Ev d[] = { {EV_SYN, SYN_DROPPED, 0}, {S} }; run(&in, d, 2);
    CHECK(ngot == 1 && got[0].type == SAT_EV_CANCEL, "perte : CANCEL");
    CHECK(sat_input_resync(&in, 2, 1, &o) == 0 && in.blocked && in.kernel_proof, "noyau : 2 doigts posés → bloqué, preuve noyau exigée");
    ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S} };
    run(&in, e, 3);
    CHECK(ngot == 0 && in.blocked && in.want_resync, "levée du seul slot 0 : pas d'UP, nouvelle relecture demandée");
    CHECK(sat_input_resync(&in, 1, 2, &o) == 0 && in.blocked, "relecture : 1 doigt encore posé → reste bloqué");
    Ev f[] = { {EV_ABS, ABS_MT_TRACKING_ID, 13}, {EV_ABS, ABS_MT_POSITION_X, 400}, {EV_ABS, ABS_MT_POSITION_Y, 328}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S} };
    run(&in, f, (int)(sizeof f / sizeof f[0]));
    CHECK(ngot == 0, "nouveau contact slot 0 pendant que le slot 1 est posé : aucun DOWN");
    CHECK(sat_input_resync(&in, 0, 3, &o) == 1 && o.type == SAT_EV_UP && !in.blocked, "relecture : 0 contact → UP « tous levés »");
    ngot = 0;
    Ev g[] = { {EV_ABS, ABS_MT_TRACKING_ID, 14}, {EV_ABS, ABS_MT_POSITION_X, 50}, {EV_ABS, ABS_MT_POSITION_Y, 60}, {S} };
    run(&in, g, 4);
    CHECK(ngot == 1 && got[0].type == SAT_EV_DOWN && got[0].x == 50 && got[0].y == 60, "puis appui frais accepté");
}
static void test_slot_overflow(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_SLOT, 40}, {EV_ABS, ABS_MT_TRACKING_ID, 5}, {S},
               {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, 6}, {EV_ABS, ABS_MT_POSITION_X, 1}, {EV_ABS, ABS_MT_POSITION_Y, 1}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 0 && in.blocked, "contact dans un slot non suivi (≥ 31) : aucun appui, blocage");
}
static void test_single_touch_resistive(void) {
    SatInput in; SatCalib c = calib(); c.pressure_min = 50; sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_X, 4095}, {EV_ABS, ABS_Y, 0}, {EV_ABS, ABS_PRESSURE, 10}, {EV_KEY, BTN_TOUCH, 1}, {S}, /* trop léger */
               {EV_ABS, ABS_PRESSURE, 200}, {S}, {EV_ABS, ABS_PRESSURE, 0}, {EV_KEY, BTN_TOUCH, 0}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 2 && got[0].type == SAT_EV_DOWN && got[0].x == 799 && got[0].y == 0 && got[1].type == SAT_EV_UP,
          "résistif : seuil de pression, coin haut droit");
}
static void test_mt_a(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_TOUCH_MAJOR, 5}, {EV_ABS, ABS_MT_POSITION_X, 0}, {EV_ABS, ABS_MT_POSITION_Y, 4095}, {EV_SYN, SYN_MT_REPORT, 0}, {S},
               {EV_ABS, ABS_MT_TOUCH_MAJOR, 5}, {EV_ABS, ABS_MT_POSITION_X, 0}, {EV_ABS, ABS_MT_POSITION_Y, 4095}, {EV_SYN, SYN_MT_REPORT, 0},
               {EV_ABS, ABS_MT_TOUCH_MAJOR, 5}, {EV_ABS, ABS_MT_POSITION_X, 4000}, {EV_ABS, ABS_MT_POSITION_Y, 10}, {EV_SYN, SYN_MT_REPORT, 0}, {S},
               {EV_SYN, SYN_MT_REPORT, 0}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 3 && got[0].type == SAT_EV_DOWN && got[0].x == 0 && got[0].y == 479 && got[1].type == SAT_EV_CANCEL &&
          got[2].type == SAT_EV_UP, "MT A : premier contact retenu, second contact = CANCEL, puis UP au relâchement");
}
/* Archos A70S (sonde 0.4, 30/12/2026) : « UNITEC USB Touch (Win7) », MT A AVEC
 * ABS_MT_TRACKING_ID (0..1) et ABS_MT_TOUCH_MAJOR (0..1), axes 0..13311 × 0..7679,
 * BTN_TOUCH + ABS_X/Y d'émulation, EVIOCGPROP absent. Ordre des événements supposé
 * (à confirmer par une capture réelle) : deux variantes de relâchement. */
static void test_a70s_win7(void) {
    for (int variant = 0; variant < 3; variant++) {
        SatInput in; SatCalib c = calib(); c.max_x = 13311; c.max_y = 7679; sat_input_init(&in, &c); ngot = 0;
        Ev e[64]; int n = 0;
#define P(t, cc, v) (e[n++] = (Ev){t, cc, v})
        for (int f = 0; f < 3; f++) {                        /* appui puis glissement */
            P(EV_ABS, ABS_MT_TRACKING_ID, 0); P(EV_ABS, ABS_MT_TOUCH_MAJOR, 1);
            P(EV_ABS, ABS_MT_POSITION_X, 6655 + f * 1000); P(EV_ABS, ABS_MT_POSITION_Y, 3839); P(EV_SYN, SYN_MT_REPORT, 0);
            P(EV_KEY, BTN_TOUCH, 1); P(EV_ABS, ABS_X, 6655 + f * 1000); P(EV_ABS, ABS_Y, 3839); P(EV_SYN, SYN_REPORT, 0);
        }
        if (variant == 0) { P(EV_SYN, SYN_MT_REPORT, 0); P(EV_KEY, BTN_TOUCH, 0); P(EV_SYN, SYN_REPORT, 0); }            /* trame vide */
        else if (variant == 1) {                                                                       /* contact « levé » explicite */
            P(EV_ABS, ABS_MT_TRACKING_ID, 0); P(EV_ABS, ABS_MT_TOUCH_MAJOR, 0);
            P(EV_ABS, ABS_MT_POSITION_X, 8655); P(EV_ABS, ABS_MT_POSITION_Y, 3839); P(EV_SYN, SYN_MT_REPORT, 0);
            P(EV_KEY, BTN_TOUCH, 0); P(EV_SYN, SYN_REPORT, 0);
        } else { P(EV_KEY, BTN_TOUCH, 0); P(EV_SYN, SYN_REPORT, 0); }                                                     /* BTN_TOUCH seul */
        /* puis deux doigts : CANCEL attendu */
        P(EV_ABS, ABS_MT_TRACKING_ID, 0); P(EV_ABS, ABS_MT_TOUCH_MAJOR, 1); P(EV_ABS, ABS_MT_POSITION_X, 100); P(EV_ABS, ABS_MT_POSITION_Y, 100); P(EV_SYN, SYN_MT_REPORT, 0);
        P(EV_KEY, BTN_TOUCH, 1); P(EV_SYN, SYN_REPORT, 0);
        P(EV_ABS, ABS_MT_TRACKING_ID, 0); P(EV_ABS, ABS_MT_TOUCH_MAJOR, 1); P(EV_ABS, ABS_MT_POSITION_X, 100); P(EV_ABS, ABS_MT_POSITION_Y, 100); P(EV_SYN, SYN_MT_REPORT, 0);
        P(EV_ABS, ABS_MT_TRACKING_ID, 1); P(EV_ABS, ABS_MT_TOUCH_MAJOR, 1); P(EV_ABS, ABS_MT_POSITION_X, 9000); P(EV_ABS, ABS_MT_POSITION_Y, 5000); P(EV_SYN, SYN_MT_REPORT, 0);
        P(EV_SYN, SYN_REPORT, 0);
        P(EV_SYN, SYN_MT_REPORT, 0); P(EV_KEY, BTN_TOUCH, 0); P(EV_SYN, SYN_REPORT, 0);
        /* nouvel appui simple après « tous levés » */
        P(EV_ABS, ABS_MT_TRACKING_ID, 0); P(EV_ABS, ABS_MT_TOUCH_MAJOR, 1); P(EV_ABS, ABS_MT_POSITION_X, 13311); P(EV_ABS, ABS_MT_POSITION_Y, 7679); P(EV_SYN, SYN_MT_REPORT, 0);
        P(EV_KEY, BTN_TOUCH, 1); P(EV_SYN, SYN_REPORT, 0);
#undef P
        run(&in, e, n);
        char msg[160];
        snprintf(msg, sizeof msg, "A70S Win7 MT A (relâchement %s) : DOWN centre, 2 MOVE, UP ; 2 doigts : DOWN, CANCEL, UP ; DOWN coin bas droit",
                 variant == 0 ? "trame vide" : variant == 1 ? "TOUCH_MAJOR 0" : "BTN_TOUCH seul");
        int ok = ngot == 8 && got[0].type == SAT_EV_DOWN && got[0].x >= 398 && got[0].x <= 401 && got[0].y >= 238 && got[0].y <= 241
              && got[1].type == SAT_EV_MOVE && got[2].type == SAT_EV_MOVE && got[3].type == SAT_EV_UP
              && got[4].type == SAT_EV_DOWN && got[5].type == SAT_EV_CANCEL && got[6].type == SAT_EV_UP
              && got[7].type == SAT_EV_DOWN && got[7].x == 799 && got[7].y == 479;
        if (!ok) { for (int i = 0; i < ngot; i++) fprintf(stderr, "  ev%d type=%d x=%d y=%d\n", i, got[i].type, got[i].x, got[i].y); }
        CHECK(ok, msg);
    }
}
/* état inconnu à l'ouverture (contacts_noyau = -1, cas A70S) : en MT A, une trame complète
 * sans contact posé vaut preuve « tous levés » ; en MT B, toujours exiger le noyau */
static void test_unknown_open(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    sat_input_open_state(&in, -1);
    Ev a[] = { {EV_ABS, ABS_MT_TRACKING_ID, 0}, {EV_ABS, ABS_MT_POSITION_X, 100}, {EV_ABS, ABS_MT_POSITION_Y, 100}, {EV_ABS, ABS_MT_TOUCH_MAJOR, 1}, {EV_SYN, SYN_MT_REPORT, 0}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, 0}, {EV_ABS, ABS_MT_POSITION_X, 100}, {EV_ABS, ABS_MT_POSITION_Y, 100}, {EV_ABS, ABS_MT_TOUCH_MAJOR, 0}, {EV_SYN, SYN_MT_REPORT, 0}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, 0}, {EV_ABS, ABS_MT_POSITION_X, 4095}, {EV_ABS, ABS_MT_POSITION_Y, 0}, {EV_ABS, ABS_MT_TOUCH_MAJOR, 1}, {EV_SYN, SYN_MT_REPORT, 0}, {S} };
    run(&in, a, (int)(sizeof a / sizeof a[0]));
    CHECK(ngot == 1 && got[0].type == SAT_EV_DOWN && got[0].x == 799 && got[0].y == 0 && !in.want_resync,
          "MT A, état inconnu à l'ouverture : 1er contact avalé, trame « levé » = preuve, appui suivant accepté");
    SatInput b; sat_input_init(&b, &c); ngot = 0;
    sat_input_open_state(&b, -1);
    Ev e[] = { {EV_ABS, ABS_MT_SLOT, 0}, {EV_ABS, ABS_MT_TRACKING_ID, 3}, {EV_ABS, ABS_MT_POSITION_X, 10}, {EV_ABS, ABS_MT_POSITION_Y, 10}, {S},
               {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S} };
    run(&b, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 0 && b.blocked && b.want_resync, "MT B, état inconnu : relâchement candidat → relecture du noyau exigée (règle inchangée)");
}
static void test_calibration(void) {
    SatInput in; SatCalib c = {100, 900, 50, 950, 1, 1, 0, 800, 480, 0, 0}; sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_X, 100}, {EV_ABS, ABS_Y, 950}, {EV_KEY, BTN_TOUCH, 1}, {S}, {EV_ABS, ABS_X, 99999}, {S} };
    run(&in, e, (int)(sizeof e / sizeof e[0]));
    CHECK(ngot == 2 && got[0].x == 0 && got[0].y == 0, "calibration : swap_xy + invert_x");
    CHECK(got[1].type == SAT_EV_MOVE && got[1].y == 479, "calibration : valeur hors plage rognée");
    SatCalib bad = calib(); bad.max_x = bad.min_x;
    CHECK(sat_input_init(&in, &bad) == -1, "calibration : plage nulle refusée");
}
static void test_reset(void) {
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); ngot = 0;
    Ev e[] = { {EV_ABS, ABS_MT_TRACKING_ID, 1}, {EV_ABS, ABS_MT_POSITION_X, 1}, {EV_ABS, ABS_MT_POSITION_Y, 1}, {S} };
    run(&in, e, 4); SatEvent o;
    CHECK(sat_input_reset(&in, 9, &o) == 1 && o.type == SAT_EV_CANCEL, "reset (veille, périphérique perdu) : CANCEL");
    Ev bare[] = { {S} };
    ngot = 0; run(&in, bare, 1);
    CHECK(ngot == 0 && in.blocked, "après reset : une trame vide ne prouve rien, reste bloqué");
    Ev up[] = { {EV_ABS, ABS_MT_TRACKING_ID, -1}, {S} };
    ngot = 0; run(&in, up, 2);
    CHECK(ngot == 1 && got[0].type == SAT_EV_UP, "après reset : UP sur relâchement explicite");
    CHECK(sat_input_reset(&in, 10, &o) == 0, "reset sans contact : rien");
}
static void test_evdev_pipe(void) {
    /* vrai struct input_event à travers un descripteur (vérifie taille et champs sous musl time64) */
    int p[2]; CHECK(pipe(p) == 0, "pipe");
    struct input_event ev[6]; memset(ev, 0, sizeof ev);
    int i = 0;
    ev[i].type = EV_ABS; ev[i].code = ABS_MT_TRACKING_ID; ev[i++].value = 4;
    ev[i].type = EV_ABS; ev[i].code = ABS_MT_POSITION_X; ev[i++].value = 4095;
    ev[i].type = EV_ABS; ev[i].code = ABS_MT_POSITION_Y; ev[i++].value = 4095;
    ev[i].type = EV_SYN; ev[i].code = SYN_REPORT; ev[i++].value = 0;
    ev[i].type = EV_ABS; ev[i].code = ABS_MT_TRACKING_ID; ev[i++].value = -1;
    ev[i].type = EV_SYN; ev[i].code = SYN_REPORT; ev[i++].value = 0;
    CHECK(write(p[1], ev, sizeof ev) == (ssize_t)sizeof ev, "écriture pipe");
    close(p[1]);
    SatInput in; SatCalib c = calib(); sat_input_init(&in, &c); SatEvent out[8];
    int n1 = sat_evdev_read(p[0], &in, 0, out, 1);
    int n2 = sat_evdev_read(p[0], &in, 0, out + 1, 1);
    int pend = 0;
    { SatInput t; sat_input_init(&t, &c); int pp[2]; CHECK(pipe(pp) == 0, "pipe 2");
      CHECK(write(pp[1], ev, sizeof ev) == (ssize_t)sizeof ev, "écriture pipe 2"); close(pp[1]);
      SatEvent one; CHECK(sat_evdev_read(pp[0], &t, 0, &one, 1) == 1, "lecture 1");
      pend = sat_input_pending(&t); close(pp[0]); }
    CHECK(pend == 1, "file : un geste en attente signalé par sat_input_pending (à vider sans attendre poll)");
    int n = (n1 == 1 && n2 == 1) ? 2 : -1;
    CHECK(sizeof(struct input_event) == (sizeof(long) == 8 ? 24 : 16), "taille struct input_event attendue");
    CHECK(n == 2 && out[0].type == SAT_EV_DOWN && out[0].x == 799 && out[0].y == 479 && out[1].type == SAT_EV_UP,
          "evdev via descripteur, sortie de capacité 1 : DOWN puis UP conservé dans la file");
    CHECK(sat_evdev_contacts(p[0]) == -1, "état noyau sur un non-evdev : inconnu (-1)");
    close(p[0]);
    CHECK(sat_evdev_open("/tmp/pas-un-evdev", &c) == -1, "chemin hors /dev/input refusé");
    SatFb fb; size_t len; void *base;
    CHECK(sat_fbdev_open("/tmp/pas-un-fb", 0, &fb, &base, &len) == -1, "chemin hors /dev/fb refusé");
}

/* ---------- écran ---------- */
static uint16_t rgb565(unsigned r, unsigned g, unsigned b) { return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }
static void test_fb_565_fast(void) {
    enum { W = 32, H = 20 };
    uint16_t src[W * H]; for (int i = 0; i < W * H; i++) src[i] = (uint16_t)(i * 2654435761u >> 16);
    uint8_t mem[(W * 2 + 8) * H]; memset(mem, 0xAA, sizeof mem);
    SatFb fb = {mem, W, H, W * 2 + 8, 16, 11, 5, 5, 6, 0, 5, 0};
    CHECK(sat_fb_blit(&fb, src, W, H, W, (SatRect){0, 0, W, H}) == 0, "565 → 565 complet");
    int ok = 1;
    for (int y = 0; y < H; y++) { if (memcmp(mem + y * (W * 2 + 8), src + y * W, W * 2)) ok = 0;
        for (int k = 0; k < 8; k++) if (mem[y * (W * 2 + 8) + W * 2 + k] != 0xAA) ok = 0; }
    CHECK(ok, "565 → 565 : identité exacte, octets de bourrage du pas intacts");
}
static void test_fb_8888(void) {
    enum { W = 16, H = 16 };
    uint16_t src[W * H]; for (int i = 0; i < W * H; i++) src[i] = rgb565(255, 0, 0);
    src[0] = rgb565(0, 255, 0); src[1] = rgb565(0, 0, 255); src[2] = 0xFFFF; src[3] = 0;
    uint32_t mem[W * H]; memset(mem, 0, sizeof mem);
    SatFb xrgb = {(uint8_t *)mem, W, H, W * 4, 32, 16, 8, 8, 8, 0, 8, 0};
    CHECK(sat_fb_blit(&xrgb, src, W, H, W, (SatRect){0, 0, W, H}) == 0, "565 → XRGB8888");
    CHECK(mem[0] == 0x00FF00 && mem[1] == 0x0000FF && mem[2] == 0xFFFFFF && mem[3] == 0 && mem[4] == 0xFF0000,
          "XRGB8888 : vert, bleu, blanc pur, noir, rouge");
    SatFb xbgr = xrgb; xbgr.r_off = 0; xbgr.b_off = 16;
    sat_fb_blit(&xbgr, src, W, H, W, (SatRect){0, 0, W, H});
    CHECK(mem[1] == 0xFF0000 && mem[4] == 0x0000FF, "XBGR8888 : composantes inversées");
    SatFb bgr565 = {(uint8_t *)mem, W, H, W * 2, 16, 0, 5, 5, 6, 11, 5, 0};
    sat_fb_blit(&bgr565, src, W, H, W, (SatRect){0, 0, 2, 1});
    uint16_t v; memcpy(&v, mem, 2);
    CHECK(v == rgb565(0, 255, 0), "BGR565 : vert inchangé");
    memcpy(&v, (uint8_t *)mem + 2, 2);
    CHECK(v == 0xF800, "BGR565 : bleu placé dans les bits forts");
}
static void test_fb_rotation(void) {
    enum { PW = 24, PH = 16 };                     /* framebuffer physique 24×16 */
    for (int rot = 0; rot < 360; rot += 90) {
        SatFb fb = {0, PW, PH, PW * 2, 16, 11, 5, 5, 6, 0, 5, rot};
        uint16_t mem[PW * PH]; memset(mem, 0, sizeof mem); fb.mem = (uint8_t *)mem;
        int lw, lh; sat_fb_logical_size(&fb, &lw, &lh);
        uint16_t src[PW * PH]; for (int i = 0; i < lw * lh; i++) src[i] = (uint16_t)(i + 1);
        CHECK(sat_fb_blit(&fb, src, lw, lh, lw, (SatRect){0, 0, lw, lh}) == 0, "rotation : blit");
        /* le pixel logique (0,0) doit atterrir au coin attendu */
        int px = rot == 0 ? 0 : rot == 90 ? PW - 1 : rot == 180 ? PW - 1 : 0;
        int py = rot == 0 ? 0 : rot == 90 ? 0 : rot == 180 ? PH - 1 : PH - 1;
        CHECK(mem[py * PW + px] == 1, "rotation : origine logique au bon coin");
        int seen[PW * PH + 1] = {0}, perm = 1;    /* bijection : chaque pixel source une fois */
        for (int i = 0; i < PW * PH; i++) { if (mem[i] < 1 || mem[i] > PW * PH || seen[mem[i]]++) perm = 0; }
        CHECK(perm, "rotation : permutation exacte des pixels");
    }
}
static void test_fb_clip_and_invalid(void) {
    enum { W = 20, H = 20 };
    uint16_t src[W * H]; for (int i = 0; i < W * H; i++) src[i] = 0x1234;
    uint16_t mem[W * H + 4]; for (int i = 0; i < W * H + 4; i++) mem[i] = 0xBEEF;
    SatFb fb = {(uint8_t *)(mem + 2), W, H, W * 2, 16, 11, 5, 5, 6, 0, 5, 0};
    CHECK(sat_fb_blit(&fb, src, W, H, W, (SatRect){-5, -5, 100, 100}) == 0, "rognage d'un rectangle débordant");
    CHECK(mem[0] == 0xBEEF && mem[1] == 0xBEEF && mem[W * H + 2] == 0xBEEF && mem[W * H + 3] == 0xBEEF,
          "rognage : aucune écriture hors du framebuffer");
    SatFb b = fb; b.bpp = 24;              CHECK(sat_fb_validate(&b) == -1, "24 bpp refusé");
    b = fb; b.line_length = W;             CHECK(sat_fb_validate(&b) == -1, "pas trop court refusé");
    b = fb; b.rotation = 45;               CHECK(sat_fb_validate(&b) == -1, "rotation 45° refusée");
    b = fb; b.g_off = 10;                  CHECK(sat_fb_validate(&b) == -1, "composantes qui se chevauchent refusées");
    CHECK(sat_fb_blit(&fb, src, W + 1, H, W + 1, (SatRect){0, 0, 1, 1}) == -1, "surface logique de mauvaise taille refusée");
}

int main(void) {
    test_mt_b_tap(); test_slide_move(); test_second_finger(); test_dropped(); test_dropped_still_touching(); test_dropped_idle(); test_resync_and_open(); test_partial_coords(); test_gpt_slot1_first(); test_gpt_partial_kernel_state(); test_slot_overflow(); test_single_touch_resistive();
    test_mt_a(); test_a70s_win7(); test_unknown_open(); test_calibration(); test_reset(); test_evdev_pipe();
    test_fb_565_fast(); test_fb_8888(); test_fb_rotation(); test_fb_clip_and_invalid();
    printf("RÉSUMÉ hal : %d vérifications, %d échec(s)\n", total, fails);
    return fails ? 1 : 0;
}
