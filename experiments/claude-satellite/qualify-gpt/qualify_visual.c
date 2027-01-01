/* qualify_visual.c — qualification ARM des visuels de GPT (PR #7) — Claude, 20/12/2026.
 * Lié au moteur de GPT NON modifié (ui/panel.c). Deux parties, sortie texte
 * déterministe comparée octet pour octet entre l'hôte et ARM :
 *  1. rendus : chat + encart et page agrandie, pour courbe/histogramme
 *     (3 unités), image RAW et RLE (dont 320×240 maximale), puissance ;
 *     800×480 et 1280×800 ; empreinte FNV-1a 64 de chaque tampon ;
 *  2. fuzz des entrées réseau du raster (begin/chunk/end/graph) : 200 000
 *     appels pseudo-aléatoires bornés ; codes de retour, état et empreinte
 *     cumulés ; aucune écriture hors arène (arène gardée par des canaris).
 */
#include "panel.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv(const void *p, size_t n, uint64_t h) {
    const uint8_t *b = p; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; } return h;
}
static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u))); }
    return ~c;
}
#define GUARD 64
static uint16_t arena_raw[PANEL_IMAGE_PIXELS + 2 * GUARD];
static uint16_t *arena = arena_raw + GUARD;
static void guards_set(void) { for (int i = 0; i < GUARD; i++) arena_raw[i] = arena_raw[GUARD + PANEL_IMAGE_PIXELS + i] = 0xA55A; }
static int guards_ok(void) {
    for (int i = 0; i < GUARD; i++) if (arena_raw[i] != 0xA55A || arena_raw[GUARD + PANEL_IMAGE_PIXELS + i] != 0xA55A) return 0;
    return 1;
}
static PanelState st;
static void base(void) {
    panel_init(&st, 0); st.chat_capable = 1;
    if (panel_visual_attach(&st, arena, PANEL_IMAGE_PIXELS)) { puts("attach refusé"); exit(1); }
    panel_tick(&st, 1000); panel_connect(&st, 1);
    panel_set_clock(&st, (PanelClock){2026, 12, 20, 21, 0, 0});
    st.page = PANEL_CHAT;
    if (panel_chat_edit(&st, "Montre-moi") || panel_chat_submit(&st)) { puts("submit refusé"); exit(1); }
    panel_chat_append(&st, (const uint8_t *)"Réponse fictive.", strlen("Réponse fictive."));
}
/* image synthétique (motif RLE-favorable si rle) envoyée par fragments ≤ 43 octets */
static int send_image(unsigned w, unsigned h, int rle) {
    size_t n = (size_t)w * h; uint8_t *be = malloc(2 * n);
    for (size_t i = 0; i < n; i++) {
        unsigned x = (unsigned)(i % w), y = (unsigned)(i / w);
        uint16_t v = rle ? (uint16_t)(((x / 40) * 0x0841u + (y / 30) * 0xF800u) & 0xFFFF) : (uint16_t)(x * 131u + y * 977u);
        be[2 * i] = (uint8_t)(v >> 8); be[2 * i + 1] = (uint8_t)v;
    }
    if (panel_chat_image_begin(&st, w, h, rle ? PANEL_IMG_RLE : PANEL_IMG_RAW, crc32(be, 2 * n))) { free(be); return -1; }
    uint32_t off = 0;
    if (!rle) {
        for (size_t i = 0; i < 2 * n; i += 42) { size_t k = 2 * n - i < 42 ? 2 * n - i : 42;
            if (panel_chat_image_chunk(&st, off, be + i, k)) { free(be); return -2; } off += (uint32_t)(k / 2); }
    } else {
        uint8_t buf[42]; size_t bl = 0; uint32_t boff = 0; size_t i = 0;
        while (i < n) {
            size_t j = i; while (j < n && j - i < 255 && be[2 * j] == be[2 * i] && be[2 * j + 1] == be[2 * i + 1]) j++;
            buf[bl] = (uint8_t)(j - i); buf[bl + 1] = be[2 * i]; buf[bl + 2] = be[2 * i + 1]; bl += 3; off += (uint32_t)(j - i); i = j;
            if (bl == 42 || i == n) { if (panel_chat_image_chunk(&st, boff, buf, bl)) { free(be); return -2; } boff = off; bl = 0; }
        }
    }
    free(be);
    return panel_chat_image_end(&st) ? -3 : 0;
}
static uint16_t fb[1280 * 800];
static void render(const char *name) {
    static const int sz[2][2] = {{800, 480}, {1280, 800}};
    PanelPage pages[2] = {PANEL_CHAT, PANEL_VISUAL};
    for (int s = 0; s < 2; s++) for (int p = 0; p < 2; p++) {
        st.page = pages[p];
        memset(fb, 0, sizeof fb);
        PanelSurface surf = {fb, sz[s][0], sz[s][1], sz[s][0]};
        int r = panel_draw(&st, surf);
        printf("%-28s %4dx%-3d %-7s rc=%d fnv=%016llx\n", name, sz[s][0], sz[s][1], p ? "agrandi" : "chat", r,
               (unsigned long long)fnv(fb, (size_t)sz[s][0] * sz[s][1] * 2, 0xcbf29ce484222325ull));
    }
    st.page = PANEL_CHAT;
}
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(void) {
    guards_set();
    /* 1. rendus */
    int pw[] = {0, 340, 1250, 2200, 1440, 420}, tp[] = {168, 180, 215, 236, 227, 201}, bt[] = {20, 35, 60, 80, 95, 100};
    int ng[] = {-120, -40, 0, 35, 80, 120};
    struct { const char *n; unsigned style, unit; const int *v; } g[] = {
        {"courbe puissance", 1, 1, pw}, {"histogramme température", 2, 2, tp}, {"courbe batterie", 1, 3, bt},
        {"histogramme négatifs", 2, 2, ng}};
    for (unsigned i = 0; i < sizeof g / sizeof g[0]; i++) {
        base(); if (panel_chat_graph(&st, g[i].style, g[i].unit, 6, 6, 2, g[i].v)) { printf("graph %u refusé\n", i); return 1; }
        panel_chat_finish(&st); render(g[i].n);
    }
    base(); panel_chat_visual(&st, 1440, 350); panel_chat_finish(&st); render("puissance (héritage)");
    struct { unsigned w, h; int rle; const char *n; } im[] = {
        {160, 100, 1, "image RLE 160x100"}, {64, 40, 0, "image RAW 64x40"}, {320, 240, 0, "image RAW 320x240 (max)"},
        {320, 240, 1, "image RLE 320x240"}, {1, 1, 0, "image 1x1"}, {320, 1, 0, "image 320x1"}, {1, 240, 0, "image 1x240"}};
    for (unsigned i = 0; i < sizeof im / sizeof im[0]; i++) {
        base(); int r = send_image(im[i].w, im[i].h, im[i].rle);
        if (r) { printf("%s : envoi refusé (%d)\n", im[i].n, r); return 1; }
        panel_chat_finish(&st); render(im[i].n);
    }
    printf("arène : canaris %s\n", guards_ok() ? "intacts" : "ÉCRASÉS");
    /* 2. fuzz borné des entrées du raster */
    uint64_t h = 0xcbf29ce484222325ull; unsigned ok = 0, refused = 0, done_img = 0;
    for (int it = 0; it < 200000; it++) {
        if (st.chat_phase != CHAT_BUSY || rnd() % 997 == 0) { base(); }
        uint8_t b[64]; int r;
        /* tirages dans un ORDRE FIXE (l'ordre d'évaluation des arguments varie selon l'ABI) */
        uint32_t a0 = rnd(), a1 = rnd(), a2 = rnd(), a3 = rnd(), a4 = rnd(), a5 = rnd(), a6 = rnd();
        switch (a0 % 8) {
        case 0: r = panel_chat_image_begin(&st, a1 % 400, a2 % 300, a3 % 4, a4); break;
        case 1: { unsigned n = a1 % 50; for (unsigned k = 0; k < n; k++) b[k] = (uint8_t)rnd();
                  if (a2 % 2 && n) for (unsigned k = 0; k + 2 < n; k += 3) b[k] = (uint8_t)(1 + rnd() % 4);
                  r = panel_chat_image_chunk(&st, a3 % 4 ? (uint32_t)st.image_received : a4 % 80000, b, n); break; }
        case 2: r = panel_chat_image_end(&st); if (!r) done_img++; break;
        case 3: { int v[PANEL_GRAPH_POINTS]; for (unsigned k = 0; k < PANEL_GRAPH_POINTS; k++) v[k] = (int)(rnd() % 32000) - 600;
                  r = panel_chat_graph(&st, a1 % 4, a2 % 5, a3 % (PANEL_GRAPH_POINTS + 3), a4 % 26, a5 % 25, v); break; }
        case 4: r = panel_chat_visual(&st, (int)(a1 % 120000) - 1000, (int)(a2 % 120000) - 1000); break;
        case 5: { unsigned n = a1 % 43; for (unsigned k = 0; k < n; k++) b[k] = (uint8_t)(0x20 + rnd() % 0x5f);
                  r = panel_chat_append(&st, b, n); break; }
        case 6: panel_chat_finish(&st); r = st.chat_phase; break;
        default: { if (a1 % 16) { r = 0; break; }
                   int w = a2 % 2 ? 800 : 1280, hh = w == 800 ? 480 : 800; st.page = a3 % 2 ? PANEL_VISUAL : PANEL_CHAT;
                   PanelSurface surf = {fb, w, hh, w}; r = panel_draw(&st, surf); h = fnv(fb, (size_t)w * hh * 2, h); break; }
        }
        (void)a6;
        if (r) refused++; else ok++;
        uint32_t rec = (uint32_t)st.image_received;   /* largeur indépendante de l'ABI (size_t 32/64 bits) */
        if (getenv("QV_TRACE")) printf("T %d r=%d rec=%u vis=%d ph=%d\n", it, r, rec, st.chat_visual, (int)st.chat_phase);
        h = fnv(&r, sizeof r, h);
        h = fnv(&rec, sizeof rec, h);
        h = fnv(&st.chat_visual, sizeof st.chat_visual, h);
    }
    printf("fuzz : 200000 appels, acceptés %u, refusés %u, images complètes %u, empreinte %016llx, canaris %s\n",
           ok, refused, done_img, (unsigned long long)h, guards_ok() ? "intacts" : "ÉCRASÉS");
    return guards_ok() ? 0 : 1;
}
