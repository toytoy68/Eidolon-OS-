/* test_t560.c — géométrie SM-T560 (sonde du 25/12) — Claude, 25/12/2026.
 * sprdfb 800×1280 portrait, 32 bpp r8@0 g8@8 b8@16, pas 3200 ; scène paysage 1280×800
 * par --rotation 90 ; tactile sec_touchscreen X 0..798, Y 0..1278 (axes du panneau).
 * Vérifie que la paire tactile recommandée pour la rotation 90 (sat.swap_xy sat.invert_y)
 * ramène chaque contact au pixel LOGIQUE dessiné sous le doigt, aux coins et au centre. */
#include "sat_hal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/input.h>
#define PW 800
#define PH 1280
int main(void) {
    static uint32_t mem[PW * PH];
    SatFb fb; memset(&fb, 0, sizeof fb);
    fb.mem = (uint8_t *)mem; fb.xres = PW; fb.yres = PH; fb.bpp = 32; fb.line_length = PW * 4; fb.rotation = 90;
    fb.r_off = 0; fb.r_len = 8; fb.g_off = 8; fb.g_len = 8; fb.b_off = 16; fb.b_len = 8;
    assert(sat_fb_validate(&fb) == 0);
    int lw, lh; sat_fb_logical_size(&fb, &lw, &lh); assert(lw == 1280 && lh == 800);
    /* rouge pur RGB565 → octet 0 = 0xFF (r8@0), bleu → octet 2 */
    static uint16_t src[1280 * 800];
    const int pts[][2] = {{0, 0}, {1279, 0}, {0, 799}, {1279, 799}, {640, 400}, {100, 50}};
    int fails = 0;
    for (unsigned k = 0; k < sizeof pts / sizeof pts[0]; k++) {
        memset(src, 0, sizeof src); memset(mem, 0, sizeof mem);
        src[pts[k][1] * 1280 + pts[k][0]] = 0xF800;
        assert(sat_fb_blit(&fb, src, 1280, 800, 1280, (SatRect){0, 0, 1280, 800}) == 0);
        int px = -1, py = -1, n = 0;
        for (int i = 0; i < PW * PH; i++) if (mem[i]) { px = i % PW; py = i / PW; n++; assert(mem[i] == 0x000000FFu); }
        assert(n == 1);
        /* le doigt posé sur ce pixel physique : brut = (px, py) dans 0..798 × 0..1278 */
        SatCalib c; memset(&c, 0, sizeof c);
        c.min_x = 0; c.max_x = 798; c.min_y = 0; c.max_y = 1278; c.screen_w = 1280; c.screen_h = 800;
        c.swap_xy = 1; c.invert_y = 1;
        SatInput in; assert(sat_input_init(&in, &c) == 0);
        SatEvent ev[4]; int got = 0;
        int rx = px > 798 ? 798 : px, ry = py > 1278 ? 1278 : py;
        sat_input_feed(&in, EV_ABS, ABS_MT_SLOT, 0, 1, ev);
        sat_input_feed(&in, EV_ABS, ABS_MT_TRACKING_ID, 1, 1, ev);
        sat_input_feed(&in, EV_ABS, ABS_MT_POSITION_X, rx, 1, ev);
        sat_input_feed(&in, EV_ABS, ABS_MT_POSITION_Y, ry, 1, ev);
        got = sat_input_feed(&in, EV_SYN, SYN_REPORT, 0, 1, ev);
        assert(got >= 1 && ev[0].type == SAT_EV_DOWN);
        int dx = abs(ev[0].x - pts[k][0]), dy = abs(ev[0].y - pts[k][1]);
        printf("logique (%4d,%3d) → physique (%3d,%4d) → contact (%4d,%3d) écart %d,%d\n",
               pts[k][0], pts[k][1], px, py, ev[0].x, ev[0].y, dx, dy);
        if (dx > 2 || dy > 2) fails++;   /* échelle 798→799 et 1278→1279 : au plus 2 px */
    }
    printf("RÉSUMÉ géométrie SM-T560 rotation 90 + swap_xy + invert_y : %s\n", fails ? "ÉCHEC" : "OK");
    return fails != 0;
}
