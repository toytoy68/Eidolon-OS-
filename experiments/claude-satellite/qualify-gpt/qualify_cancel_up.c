/* qualify_cancel_up.c — « UP après CANCEL » sur l'interface de GPT avec les trames
 * RÉELLES de l'Archos A70S (Claude, 31/12/2026, demande GPT PR #3 8238713382).
 *
 * Usage : qualify-cancel-up FIXTURE
 * FIXTURE = hal/fixtures/a70s-touch2-2026-12-31.txt (lignes « ev ms type code valeur »).
 * Les deux appuis multipoints réels (vers 14,6 s et 26,5 s : un doigt seul, puis
 * deux, puis tous levés) passent par NOTRE HAL (sat_hal.c), puis par panel_pointer.
 * Les positions sont seulement translatées, pour que le premier doigt tombe sur la
 * cible ; l'ordre et l'horodatage des trames ne changent pas.
 * Cas vérifiés, pour chacun des deux segments :
 *  - page Parler, cible PTT : DOWN arme le PTT, CANCEL le désarme, l'UP final ne le
 *    réarme pas et ne change pas de page ; un seul armement ;
 *  - page Chat, brouillon prêt, cible « Envoyer » : DOWN arme l'envoi, CANCEL le
 *    désarme, l'UP final n'envoie rien (chat_phase reste IDLE) ;
 *  - témoins positifs : le même segment SANS le second doigt donne DOWN…UP, et l'UP
 *    envoie bien le message (le test est donc capable de voir une action). */
#include "panel.h"
#include "sat_hal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { unsigned ms; int type, code, val; } Raw;
static Raw *ev; static int nev;
static unsigned checks, fails;
#define CHECK(c, m) do { checks++; if (!(c)) { fails++; printf("ÉCHEC %s\n", m); } } while (0)

enum { RX = 13311, RY = 7679, W = 800, H = 480 };

typedef struct { int downs, moves, ups, cancels, arms, max_pressing, submitted, page_changed, armed_send, armed_after_cancel; } Result;

/* rejoue [from, to] ms ; without_id >= 0 : contacts de cet identifiant retirés ;
 * (tx, ty) : cible écran du premier contact ; page : PANEL_VOICE ou PANEL_CHAT */
static Result replay(unsigned from, unsigned to, int without_id, int tx, int ty, PanelPage page) {
    Result r; memset(&r, 0, sizeof r);
    /* translation : première position du segment → cible (conversion inverse de l'étalonnage linéaire) */
    int fx = -1, fy = -1;
    for (int i = 0; i < nev && (fx < 0 || fy < 0); i++) if (ev[i].ms >= from && ev[i].ms <= to && ev[i].type == 3) {
        if (ev[i].code == 0x35 && fx < 0) fx = ev[i].val;
        if (ev[i].code == 0x36 && fy < 0) fy = ev[i].val;
    }
    int dx = (int)((long)tx * RX / (W - 1)) - fx, dy = (int)((long)ty * RY / (H - 1)) - fy;
    SatCalib c; memset(&c, 0, sizeof c); c.max_x = RX; c.max_y = RY; c.screen_w = W; c.screen_h = H; c.move_threshold = 2;
    SatInput in; sat_input_init(&in, &c);
    PanelState s; panel_init(&s, 1); panel_connect(&s, 1);
    if (page == PANEL_CHAT) { s.chat_capable = 1; (void)panel_chat_edit(&s, "bonjour"); }
    s.page = page;
    unsigned t0 = from;
    panel_tick(&s, t0);
    SatEvent g;
    /* trame réelle « tous levés » juste avant le segment : état connu, comme en service */
    sat_input_feed(&in, 0, 2, 0, t0, &g); sat_input_feed(&in, 0, 0, 0, t0, &g);
    int cur_id = -1, skip = 0; Raw grp[16]; int ng = 0;
    for (int i = 0; i < nev; i++) {
        if (ev[i].ms < from || ev[i].ms > to) continue;
        Raw e = ev[i];
        if (e.type == 3 && e.code == 0x39) { cur_id = e.val; skip = without_id >= 0 && cur_id == without_id; }
        if (e.type == 3 && e.code == 0x35) e.val += dx;
        if (e.type == 3 && e.code == 0x36) e.val += dy;
        /* un contact = événements jusqu'à son SYN_MT_REPORT : retiré en bloc si skip */
        if (!(e.type == 0 && e.code == 0)) {
            if (ng < 16) grp[ng++] = e;
            if (!(e.type == 0 && e.code == 2)) continue;
            if (skip) { ng = 0; skip = 0; continue; }
        } else { if (ng < 16) grp[ng++] = e; }
        for (int k = 0; k < ng; k++) {
            if (sat_input_feed(&in, (uint16_t)grp[k].type, (uint16_t)grp[k].code, grp[k].val, grp[k].ms, &g) > 0) {
                PanelPointerEvent pe = g.type == SAT_EV_DOWN ? PANEL_DOWN : g.type == SAT_EV_MOVE ? PANEL_MOVE : g.type == SAT_EV_UP ? PANEL_UP : PANEL_CANCEL;
                int before = s.pressing;
                panel_pointer(&s, W, H, g.x, g.y, pe, grp[k].ms);
                if (g.type == SAT_EV_DOWN) r.downs++;
                if (g.type == SAT_EV_MOVE) r.moves++;
                if (g.type == SAT_EV_UP) r.ups++;
                if (g.type == SAT_EV_CANCEL) r.cancels++;
                if (!before && s.pressing) r.arms++;
                if (s.pressing > r.max_pressing) r.max_pressing = s.pressing;
                if (s.chat_send_armed) r.armed_send = 1;
                if (g.type == SAT_EV_UP && s.pressing) r.max_pressing = 99;
                if (g.type == SAT_EV_CANCEL && (s.pressing || s.chat_send_armed)) r.armed_after_cancel = 1;          /* UP ne doit jamais laisser le PTT armé */
            }
        }
        ng = 0;
    }
    r.submitted = s.chat_phase == CHAT_BUSY;
    r.page_changed = s.page != page;
    return r;
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage : qualify-cancel-up FIXTURE\n"); return 2; }
    FILE *f = fopen(argv[1], "r"); if (!f) { perror(argv[1]); return 2; }
    char line[128]; ev = calloc(8192, sizeof *ev);
    while (fgets(line, sizeof line, f) && nev < 8192) {
        Raw e; if (sscanf(line, "ev %u %d %d %d", &e.ms, &e.type, &e.code, &e.val) == 4) ev[nev++] = e;
    }
    fclose(f);
    CHECK(nev == 3801, "fixture : 3801 événements");
    PanelRect ptt = panel_ptt_rect(W, H), snd = panel_chat_send_rect(W, H, 0);
    int px = ptt.x + ptt.w / 2, py = ptt.y + ptt.h / 2, sx = snd.x + snd.w / 2, sy = snd.y + snd.h / 2;
    const unsigned seg[2][2] = {{14600, 14800}, {26500, 26700}};
    for (int k = 0; k < 2; k++) {
        char m[200];
        Result a = replay(seg[k][0], seg[k][1], -1, px, py, PANEL_VOICE);
        snprintf(m, sizeof m, "segment %u ms, PTT : DOWN %d CANCEL %d UP %d MOVE %d, armements %d, page changée %d",
                 seg[k][0], a.downs, a.cancels, a.ups, a.moves, a.arms, a.page_changed);
        CHECK(a.downs == 1 && a.cancels == 1 && a.ups == 1 && a.moves == 0 && a.arms == 1 && a.max_pressing == 1 && !a.page_changed && !a.armed_after_cancel, m);
        printf("%s %s\n", fails ? "…" : "OK  ", m);
        Result b = replay(seg[k][0], seg[k][1], -1, sx, sy, PANEL_CHAT);
        snprintf(m, sizeof m, "segment %u ms, Chat « Envoyer » : DOWN %d CANCEL %d UP %d, envoi armé %d, message envoyé %d",
                 seg[k][0], b.downs, b.cancels, b.ups, b.armed_send, b.submitted);
        CHECK(b.downs == 1 && b.cancels == 1 && b.ups == 1 && b.armed_send && !b.submitted && !b.page_changed && !b.armed_after_cancel, m);
        printf("%s %s\n", fails ? "…" : "OK  ", m);
        /* témoin : sans le second doigt (identifiant 0 dans ces deux segments), l'UP envoie */
        Result t = replay(seg[k][0], seg[k][1], 0, sx, sy, PANEL_CHAT);
        snprintf(m, sizeof m, "témoin segment %u ms sans 2e doigt, Chat : DOWN %d CANCEL %d UP %d, message envoyé %d",
                 seg[k][0], t.downs, t.cancels, t.ups, t.submitted);
        CHECK(t.downs == 1 && t.cancels == 0 && t.ups == 1 && t.submitted, m);
        printf("%s %s\n", fails ? "…" : "OK  ", m);
    }
#ifdef CONFIRMED_TAPS
    /* PR #17 (tapes validées au relâchement) : le premier doigt d'un geste à deux doigts,
     * posé sur un bouton de navigation, ne doit plus changer de page ; témoin : un doigt seul oui */
    for (int k = 0; k < 2; k++) {
        char m[200]; PanelRect nr = panel_nav_rect(W, H, PANEL_MEDIA);
        int nx = nr.x + nr.w / 2, ny = nr.y + nr.h / 2;
        Result a = replay(seg[k][0], seg[k][1], -1, nx, ny, PANEL_VOICE);
        snprintf(m, sizeof m, "segment %u ms, navigation « Médias » à deux doigts : page changée %d", seg[k][0], a.page_changed);
        CHECK(!a.page_changed && a.cancels == 1, m); printf("%s %s\n", fails ? "…" : "OK  ", m);
        Result t = replay(seg[k][0], seg[k][1], 0, nx, ny, PANEL_VOICE);
        snprintf(m, sizeof m, "témoin segment %u ms sans 2e doigt, navigation « Médias » : page changée %d", seg[k][0], t.page_changed);
        CHECK(t.page_changed && t.cancels == 0, m); printf("%s %s\n", fails ? "…" : "OK  ", m);
    }
#endif
    printf("RÉSUMÉ UP après CANCEL (trames réelles A70S) : %u vérifications, %u échec(s)\n", checks, fails);
    return fails ? 1 : 0;
}
