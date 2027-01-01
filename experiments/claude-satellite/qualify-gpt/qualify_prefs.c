/* qualify_prefs.c — contre-revue PR #12 (préférences écran) — Claude, 27/12/2026.
 * N'utilise que l'API publique de GPT ; aucun de ses fichiers n'est modifié.
 * Vérifie les INTERACTIONS que les tests unitaires couvrent séparément :
 *  A. réveil et sauvegarde : un appui qui réveille l'écran éteint ou atténué sur
 *     « Enregistrer » ne demande AUCUNE sauvegarde, n'écrit rien ; l'UP neutre
 *     (0,0) envoyé par la politique ne déclenche aucune action, sur toutes les pages ;
 *  B. sauvegarde différée tant que le contact est posé, écrite au relâchement ;
 *     record inchangé : aucune réécriture (inode et contenu identiques) ;
 *     modification par le bouton +, rename atomique (nouvel inode), relecture exacte ;
 *  C. fichiers altérés (1 octet, tronqué, droits 0644) : ouverture refusée, fichier
 *     intact octet par octet, aucune écriture tentée ensuite ;
 *  E. fuzz du décodeur : 200 000 records aléatoires AVEC CRC valide (et mutations d'un
 *     record valide) : soit refus sans toucher l'état, soit réencodage octet pour octet ;
 *  D. rendus de la page Écran et veille : empreinte FNV des pixels pour les deux
 *     résolutions et les quatre pièces (comparée hôte / ARM par qualify_ui.sh).
 * Sortie identique sur hôte et ARM : aucun chemin, aucune date n'est imprimé. */
#define _POSIX_C_SOURCE 200809L
#include "panel.h"
#include "../prefs/panel_prefs.h"
#include "../power/panel_power.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #x); exit(1); } } while (0)
static char dir[64], file[96];

static void center(PanelRect r, int *x, int *y) { *x = r.x + r.w / 2; *y = r.y + r.h / 2; }
static void fresh_dir(void) {
    snprintf(dir, sizeof dir, "/tmp/eppf-qual-XXXXXX");
    CHECK(mkdtemp(dir) != NULL); CHECK(chmod(dir, 0700) == 0);
    snprintf(file, sizeof file, "%s/%s", dir, PANEL_PREFS_FILE);
}
static void rm_dir(void) {
    char p[128];
    snprintf(p, sizeof p, "%s/%s", dir, PANEL_PREFS_FILE); unlink(p);
    snprintf(p, sizeof p, "%s/%s", dir, PANEL_PREFS_TEMP); unlink(p);
    rmdir(dir);
}
static int slurp(uint8_t *b, size_t cap) {
    int fd = open(file, O_RDONLY); if (fd < 0) return -1;
    ssize_t n = read(fd, b, cap); close(fd); return (int)n;
}
/* rend PanelPower ACTIVE avec une image présentée */
static void present(PanelPower *p, PanelState *ui, uint64_t now) {
    CHECK(panel_power_frame_presented(p, ui, panel_power_frame_token(p), now) >= 0);
}

static void scenario_wake_and_save(int w, int h) {
    fresh_dir();
    PanelState ui; panel_init(&ui, 1);
    PanelPrefsStore st; memset(&st, 0, sizeof st);
    CHECK(panel_prefs_store_open(&st, &ui, dir) == 0);          /* absent : rien créé */
    CHECK(access(file, F_OK) < 0);
    ui.page = PANEL_SCREEN_SETTINGS;
    PanelPower pw; uint64_t t = 1000;
    CHECK(panel_power_init(&pw, &ui, t, 1) == 0);
    present(&pw, &ui, t);
    CHECK(pw.phase == PANEL_POWER_ACTIVE && panel_power_brightness(&pw, &ui) > 0);
    int sx, sy; center(panel_screen_save_rect(w, h), &sx, &sy);
    /* --- A1 : écran éteint, appui sur Enregistrer = réveil seul --- */
    PanelPowerPrefs pr = ui.screen[ui.room];
    t += (uint64_t)pr.off_ms + 1000; CHECK(panel_power_tick(&pw, &ui, t) == 0);
    CHECK(pw.phase == PANEL_POWER_OFF && panel_power_brightness(&pw, &ui) == 0);
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_DOWN, ++t) == 0);
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_UP, ++t) == 0);
    CHECK(!ui.prefs_save_requested && !ui.pointer_down && ui.page == PANEL_SCREEN_SETTINGS);
    CHECK(panel_prefs_store_service(&st, &ui) == 0 && access(file, F_OK) < 0);
    CHECK(panel_power_brightness(&pw, &ui) == 0);              /* lumière seulement après une image */
    present(&pw, &ui, ++t); CHECK(panel_power_brightness(&pw, &ui) == pr.active_pct);
    /* --- A2 : écran atténué, même chose --- */
    t += (uint64_t)pr.dim_ms + 500; CHECK(panel_power_tick(&pw, &ui, t) == 0 && pw.phase == PANEL_POWER_DIM);
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_DOWN, ++t) == 0);
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_UP, ++t) == 0);
    CHECK(!ui.prefs_save_requested && access(file, F_OK) < 0);
    present(&pw, &ui, ++t);
    /* --- B1 : écran actif, appui réel : demande, différée tant que le doigt est posé --- */
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_DOWN, ++t) == 0);
    int down_req = ui.prefs_save_requested;                    /* demande à l'appui ou au relâchement */
    CHECK(panel_prefs_store_service(&st, &ui) == 0 && access(file, F_OK) < 0);
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_UP, ++t) == 0);
    CHECK(ui.prefs_save_requested && !ui.pointer_down);
    CHECK(panel_prefs_store_service(&st, &ui) == 1 && ui.prefs_status == PREFS_SAVED);
    struct stat s1; CHECK(stat(file, &s1) == 0 && s1.st_size == 64 && (s1.st_mode & 0777) == 0600);
    uint8_t a[80], b[80]; CHECK(slurp(a, sizeof a) == 64);
    /* --- B2 : même record : aucune réécriture --- */
    panel_request_prefs_save(&ui); CHECK(panel_prefs_store_service(&st, &ui) == 1);
    struct stat s2; CHECK(stat(file, &s2) == 0 && s2.st_ino == s1.st_ino && slurp(b, sizeof b) == 64 && !memcmp(a, b, 64));
    /* --- B3 : bouton + du niveau actif puis Enregistrer : nouvel inode, relecture exacte --- */
    int px, py; center(panel_screen_adjust_rect(w, h, SCREEN_ACTIVE_LEVEL, 1), &px, &py);
    unsigned before = ui.screen[ui.room].active_pct;
    CHECK(panel_power_pointer(&pw, &ui, w, h, px, py, PANEL_DOWN, ++t) == 0);
    CHECK(panel_power_pointer(&pw, &ui, w, h, px, py, PANEL_UP, ++t) == 0);
    CHECK(ui.screen[ui.room].active_pct == (before + 5 > 100 ? 100 : before + 5) && ui.prefs_dirty);
    CHECK(!ui.prefs_save_requested);                           /* un réglage seul n'écrit pas */
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_DOWN, ++t) == 0);
    CHECK(panel_power_pointer(&pw, &ui, w, h, sx, sy, PANEL_UP, ++t) == 0);
    CHECK(panel_prefs_store_service(&st, &ui) == 1);
    struct stat s3; CHECK(stat(file, &s3) == 0 && s3.st_ino != s1.st_ino);
    CHECK(access(dir, F_OK) == 0);
    { char tp[128]; snprintf(tp, sizeof tp, "%s/%s", dir, PANEL_PREFS_TEMP); CHECK(access(tp, F_OK) < 0); }
    panel_prefs_store_close(&st);
    PanelState re; panel_init(&re, 1); PanelPrefsStore st2; memset(&st2, 0, sizeof st2);
    CHECK(panel_prefs_store_open(&st2, &re, dir) == 1);
    CHECK(!memcmp(re.screen, ui.screen, sizeof ui.screen) && re.room == ui.room && re.pet_rooms == ui.pet_rooms);
    panel_prefs_store_close(&st2);
    rm_dir();
    printf("%dx%d réveil(éteint, atténué)→aucune sauvegarde ; différée appui=%d ; sans réécriture ; +5 %% → %u %% relu\n",
           w, h, down_req, ui.screen[ui.room].active_pct);
}

/* UP neutre (0,0) après un appui avalé : aucune action sur aucune page */
static void scenario_neutral_up(int w, int h) {
    unsigned pages = 0;
    for (int pg = PANEL_HOME; pg <= PANEL_SCREEN_SETTINGS; pg++) {
        PanelState ui; panel_init(&ui, 1); ui.page = (PanelPage)pg;
        PanelPower pw; uint64_t t = 1000; CHECK(panel_power_init(&pw, &ui, t, 1) == 0);
        /* écran en attente d'image : le prochain DOWN est avalé */
        PanelState snap = ui;
        CHECK(panel_power_pointer(&pw, &ui, w, h, w / 2, h / 2, PANEL_DOWN, ++t) == 0);
        CHECK(panel_power_pointer(&pw, &ui, w, h, w / 2, h / 2, PANEL_UP, ++t) == 0);
        CHECK(ui.page == snap.page && ui.room == snap.room && !ui.prefs_save_requested &&
              !ui.pressing && !ui.chat_send_armed && !memcmp(ui.screen, snap.screen, sizeof ui.screen) &&
              !memcmp(ui.widgets, snap.widgets, sizeof ui.widgets));
        pages++;
    }
    printf("%dx%d UP neutre après réveil : %u pages sans effet\n", w, h, pages);
}

static void scenario_tamper(void) {
    const char *what[] = {"octet modifié", "tronqué à 63", "droits 0644"};
    for (int k = 0; k < 3; k++) {
        fresh_dir();
        PanelState ui; panel_init(&ui, 1); PanelPrefsStore st; memset(&st, 0, sizeof st);
        CHECK(panel_prefs_store_open(&st, &ui, dir) == 0);
        panel_request_prefs_save(&ui); ui.prefs_dirty = 1;
        CHECK(panel_prefs_store_service(&st, &ui) == 1); panel_prefs_store_close(&st);
        uint8_t ref[80]; int n = slurp(ref, sizeof ref); CHECK(n == 64);
        if (k == 0) { int fd = open(file, O_WRONLY); CHECK(fd >= 0); uint8_t v = ref[20] ^ 1; CHECK(pwrite(fd, &v, 1, 20) == 1); close(fd); ref[20] ^= 1; }
        if (k == 1) { CHECK(truncate(file, 63) == 0); n = 63; }
        if (k == 2) CHECK(chmod(file, 0644) == 0);
        PanelState u2; panel_init(&u2, 1); PanelPrefsStore s2; memset(&s2, 0, sizeof s2);
        CHECK(panel_prefs_store_open(&s2, &u2, dir) == -1 && u2.prefs_status == PREFS_ERROR);
        panel_request_prefs_save(&u2); u2.prefs_dirty = 1;
        CHECK(panel_prefs_store_service(&s2, &u2) == -1);          /* pas ouvert : aucune écriture */
        uint8_t now[80]; CHECK(slurp(now, sizeof now) == n && !memcmp(now, ref, (size_t)n));
        if (k == 2) chmod(file, 0600);
        rm_dir();
        printf("altération « %s » : ouverture refusée, fichier intact, aucune écriture\n", what[k]);
    }
}

static uint32_t crc32r(const uint8_t *p, size_t n) {
    uint32_t c = UINT32_MAX;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int j = 0; j < 8; j++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return c ^ UINT32_MAX;
}
static uint32_t rng = 12345u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static void scenario_fuzz(void) {
    PanelState base; panel_init(&base, 1);
    uint8_t valid[64]; CHECK(panel_prefs_encode(&base, valid) == 0);
    unsigned acc = 0, rej = 0;
    for (int it = 0; it < 200000; it++) {
        uint8_t r[64];
        if (it & 1) { for (int i = 0; i < 60; i++) r[i] = (uint8_t)rnd(); memcpy(r, "EPPF", 4); r[4] = 1; r[5] = 4; }
        else { memcpy(r, valid, 64); int k = 1 + (int)(rnd() % 4); while (k--) r[rnd() % 60] = (uint8_t)rnd(); }
        if (rnd() % 4) { r[6] &= 3; r[7] &= 15; r[8] = r[9] = r[10] = r[11] = 0; }   /* plus de records plausibles */
        uint32_t c = crc32r(r, 60); for (int i = 0; i < 4; i++) r[60 + i] = (uint8_t)(c >> (8 * i));
        PanelState u; panel_init(&u, 1); PanelState before = u;
        if (panel_prefs_decode(&u, r, 64) == 0) {
            uint8_t back[64]; CHECK(panel_prefs_encode(&u, back) == 0 && !memcmp(back, r, 64)); acc++;
        } else { CHECK(!memcmp(&u, &before, sizeof u)); rej++; }
    }
    printf("fuzz décodeur : %u acceptés (réencodés à l'identique), %u refusés (état intact)\n", acc, rej);
}
static uint32_t fnv(const uint16_t *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) { h ^= p[i] & 0xFF; h *= 16777619u; h ^= p[i] >> 8; h *= 16777619u; }
    return h;
}
static void scenario_render(void) {
    static uint16_t px[1280 * 800];
    const int sz[2][2] = {{800, 480}, {1280, 800}};
    for (int s = 0; s < 2; s++) for (int r = 0; r < ROOM_COUNT; r++) {
        PanelState ui; panel_init(&ui, 1); ui.page = PANEL_SCREEN_SETTINGS;
        CHECK(panel_set_room(&ui, r) == 0);
        PanelClock c = {2026, 12, 27, 12, 0, 0}; (void)panel_set_clock(&ui, c);
        memset(px, 0, sizeof px);
        CHECK(panel_draw(&ui, (PanelSurface){px, sz[s][0], sz[s][1], sz[s][0]}) == 0);
        printf("rendu Écran et veille %dx%d pièce %d fnv=%08x\n", sz[s][0], sz[s][1], r,
               fnv(px, (size_t)sz[s][0] * sz[s][1]));
    }
}

int main(void) {
    scenario_wake_and_save(800, 480);
    scenario_wake_and_save(1280, 800);
    scenario_neutral_up(800, 480);
    scenario_neutral_up(1280, 800);
    scenario_tamper();
    scenario_fuzz();
    scenario_render();
    printf("RÉSUMÉ qualification préférences (Claude) : %u vérifications OK\n", checks);
    return 0;
}
