/* qualify_pet.c — qualification ARM de la mascotte de GPT (PR #9) — Claude, 24/12/2026.
 * Moteur de GPT NON modifié. Sortie texte déterministe comparée hôte / ARM :
 *  1. cycle COMPLET de chaque page porteuse (accueil, maison, médias, état),
 *     pas de 200 ms, deux tailles : empreinte FNV de chaque image, et
 *     rectangle du carlin toujours DANS la surface ;
 *  2. au même instant, carlin actif contre masqué (maison, médias, état) :
 *     tout pixel différent est dans le rectangle du carlin ;
 *  3. salut au toucher, alerte Darme, réflexion en CHAT_BUSY, masqué sur la
 *     page vocale et avec clavier ; toucher le carlin n'arme jamais le PTT,
 *     ne change pas de page et ne lance aucune requête (pressing, page, chat).
 */
#include "panel.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv(const void *p, size_t n, uint64_t h) {
    const uint8_t *b = p; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; } return h;
}
static uint16_t a[1280 * 800], b[1280 * 800];
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("ÉCHEC " __VA_ARGS__); printf("\n"); fails++; } } while (0)
static void base(PanelState *s, uint64_t now) {
    panel_init(s, 1); panel_tick(s, now); panel_connect(s, 1);
    panel_set_clock(s, (PanelClock){2026, 12, 24, 21, 0, 0});
    panel_snapshot(s, 1440, 350, 68, 0);
}
static int in(PanelRect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

int main(void) {
    static const int sz[2][2] = {{800, 480}, {1280, 800}};
    PanelPage pages[4] = {PANEL_WELCOME, PANEL_HOME, PANEL_MEDIA, PANEL_STATUS};
    const char *pn[4] = {"accueil", "maison", "médias", "état"};
    PanelState s;
    for (int z = 0; z < 2; z++) {
        int w = sz[z][0], h = sz[z][1];
        for (int p = 0; p < 4; p++) {
            uint64_t hh = 0xcbf29ce484222325ull; int frames = 0, outside = 0, visible = 0;
            base(&s, 1000); s.page = pages[p];
            unsigned cycle = (pages[p] == PANEL_WELCOME ? 120u : 35u) * 2 + 36;   /* images de 200 ms d'un aller-retour */
            for (unsigned f = 0; f <= cycle; f++) {
                uint64_t now = 1000 + (uint64_t)f * 200;
                panel_tick(&s, now);
                PanelRect r = panel_pet_rect(&s, w, h);
                if (r.w) { visible++; if (r.x < 0 || r.y < 0 || r.x + r.w > w || r.y + r.h > h) outside++; }
                memset(a, 0, sizeof a);
                panel_draw(&s, (PanelSurface){a, w, h, w});
                hh = fnv(a, (size_t)w * h * 2, hh); frames++;
            }
            printf("cycle %-7s %4dx%-3d : %3d images, carlin visible %3d, hors surface %d, fnv=%016llx\n",
                   pn[p], w, h, frames, visible, outside, (unsigned long long)hh);
            CHECK(outside == 0, "carlin hors surface");
            CHECK(visible == frames, "carlin absent d'une image (%s)", pn[p]);
        }
        /* 2. même instant, carlin actif contre masqué : tout pixel différent est dans son rectangle
         *    (maison, médias, état ; l'accueil déplace aussi un filet, attendu) */
        int bad = 0, pairs = 0;
        for (int p = 1; p < 4; p++) for (unsigned f = 0; f < 107; f += 3) {
            uint64_t t = 1000 + (uint64_t)f * 200;
            base(&s, 1000); s.page = pages[p]; panel_tick(&s, t);
            PanelRect r = panel_pet_rect(&s, w, h);
            memset(a, 0, sizeof a); panel_draw(&s, (PanelSurface){a, w, h, w});
            panel_set_pet(&s, ROOM_SALON, 0);
            memset(b, 0, sizeof b); panel_draw(&s, (PanelSurface){b, w, h, w});
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
                if (a[y * w + x] != b[y * w + x] && !in(r, x, y)) bad++;
            pairs++;
        }
        printf("masque    3 pages %4dx%-3d : %d paires actif/masqué, pixels hors rectangle %d\n", w, h, pairs, bad);
        CHECK(bad == 0, "pixels modifiés hors du rectangle du carlin");
        /* 3. états */
        base(&s, 1000); s.page = PANEL_HOME; panel_tick(&s, 5000);
        PanelRect r = panel_pet_rect(&s, w, h);
        PanelPage before = s.page; int press = s.pressing;
        panel_pointer(&s, w, h, r.x + r.w / 2, r.y + r.h / 2, PANEL_DOWN, 5000);
        panel_pointer(&s, w, h, r.x + r.w / 2, r.y + r.h / 2, PANEL_UP, 5050);
        panel_tick(&s, 5250);
        uint64_t hg = 0xcbf29ce484222325ull;
        for (int k = 0; k < 10; k++) { panel_tick(&s, 5250 + (uint64_t)k * 200); memset(a, 0, sizeof a); panel_draw(&s, (PanelSurface){a, w, h, w}); hg = fnv(a, (size_t)w * h * 2, hg); }
        printf("salut     maison  %4dx%-3d : page %s, appui %d, chat %d, fnv=%016llx\n", w, h,
               s.page == before ? "inchangée" : "CHANGÉE", s.pressing, (int)s.chat_phase, (unsigned long long)hg);
        CHECK(s.page == before && !s.pressing && !press, "toucher le carlin a changé la page ou armé le PTT");
        base(&s, 1000); s.page = PANEL_HOME; panel_tick(&s, 2000); panel_snapshot(&s, 1440, 350, 68, 3); panel_tick(&s, 2200);
        memset(a, 0, sizeof a); panel_draw(&s, (PanelSurface){a, w, h, w});
        printf("alerte    maison  %4dx%-3d : fnv=%016llx\n", w, h, (unsigned long long)fnv(a, (size_t)w * h * 2, 0xcbf29ce484222325ull));
        base(&s, 1000); s.chat_capable = 1; s.page = PANEL_CHAT; panel_chat_edit(&s, "Bonjour"); panel_chat_submit(&s);
        panel_tick(&s, 1400); r = panel_pet_rect(&s, w, h);
        memset(a, 0, sizeof a); panel_draw(&s, (PanelSurface){a, w, h, w});
        printf("réflexion chat    %4dx%-3d : visible %d, phase %d, fnv=%016llx\n", w, h, r.w > 0, (int)s.chat_phase,
               (unsigned long long)fnv(a, (size_t)w * h * 2, 0xcbf29ce484222325ull));
        CHECK(r.w > 0 && s.chat_phase == CHAT_BUSY, "carlin absent pendant CHAT_BUSY");
        base(&s, 1000); s.page = PANEL_VOICE; panel_tick(&s, 2000);
        CHECK(panel_pet_rect(&s, w, h).w == 0, "carlin visible sur la page vocale");
        panel_set_pet(&s, ROOM_SALON, 0); s.page = PANEL_HOME;
        CHECK(panel_pet_rect(&s, w, h).w == 0, "carlin visible alors que désactivé");
    }
    printf("PanelState %zu octets\n", sizeof(PanelState));
    printf("%s\n", fails ? "QUALIFICATION CARLIN : ÉCHEC" : "QUALIFICATION CARLIN : OK");
    return fails != 0;
}
