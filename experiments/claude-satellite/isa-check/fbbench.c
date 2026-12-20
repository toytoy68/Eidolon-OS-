/* fbbench.c — preuve ISA/ABI hors matériel (Claude, 20/12/2026).
 * Simule un tampon 800x480 RGB565 en RAM (pas de /dev/fb0), dessine 4 cartes
 * et mesure redessin complet vs zone modifiée. Sous QEMU les temps ne valent
 * RIEN pour la tablette : seul le fait que le binaire s'exécute sur le CPU
 * émulé (ARM926 / Cortex-A9) est une preuve. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define W 800
#define H 480
static uint16_t fb[W * H];
static volatile uint32_t sink; /* rend chaque image observable (revue GPT 20/12) */

static inline uint16_t rgb565(unsigned r, unsigned g, unsigned b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
static void fill(int x, int y, int w, int h, uint16_t c) {
    for (int j = y; j < y + h; j++) {
        uint16_t *p = fb + j * W + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}
static double now(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
int main(int argc, char **argv) {
    int n = argc > 1 ? atoi(argv[1]) : 50;
    double t0 = now();
    for (int k = 0; k < n; k++) {
        fill(0, 0, W, H, rgb565(16, 16, 24));
        for (int c = 0; c < 4; c++)
            fill(20 + (c % 2) * 390, 60 + (c / 2) * 210, 370, 190, rgb565(40 + c * 30 + k, 60, 90));
        sink += fb[(k * 7919u) % (W * H)];
    }
    double full = (now() - t0) / n;
    t0 = now();
    for (int k = 0; k < n * 20; k++) {
        fill(20, 60, 370, 40, rgb565(k & 255, 80, 80));
        sink += fb[60 * W + 20 + (k % 370)];
    }
    double part = (now() - t0) / (n * 20);
    unsigned sum = 0; for (int i = 0; i < W * H; i++) sum += fb[i];
    printf("compilateur=" __VERSION__ "\nframe=%dx%d RGB565 (%zu octets) full=%.3f ms partial=%.3f ms checksum=%u sink=%u\n",
           W, H, sizeof fb, full * 1e3, part * 1e3, sum, (unsigned)sink);
    return 0;
}
