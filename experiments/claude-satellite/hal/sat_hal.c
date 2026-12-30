/* sat_hal.c — cœur pur C99 des adaptateurs écran/tactile (Claude, 20/12/2026).
 * Aucun appel système ; voir sat_hal.h. */
#include "sat_hal.h"
#include <string.h>

/* Codes evdev utilisés (valeurs UAPI stables depuis 2.6.x) — définis ici pour que
 * le cœur ne dépende pas des en-têtes noyau. */
enum { EV_SYN_ = 0, EV_KEY_ = 1, EV_ABS_ = 3 };
enum { SYN_REPORT_ = 0, SYN_MT_REPORT_ = 2, SYN_DROPPED_ = 3 };
enum { BTN_TOUCH_ = 0x14a };
enum { ABS_X_ = 0, ABS_Y_ = 1, ABS_PRESSURE_ = 0x18, ABS_MT_SLOT_ = 0x2f, ABS_MT_TOUCH_MAJOR_ = 0x30,
       ABS_MT_POSITION_X_ = 0x35, ABS_MT_POSITION_Y_ = 0x36, ABS_MT_TRACKING_ID_ = 0x39,
       ABS_MT_PRESSURE_ = 0x3a };

/* ======================= écran ======================= */

void sat_fb_logical_size(const SatFb *fb, int *w, int *h) {
    int swap = fb->rotation == 90 || fb->rotation == 270;
    *w = swap ? fb->yres : fb->xres;
    *h = swap ? fb->xres : fb->yres;
}

static int chan_ok(int off, int len, int bpp) { return len >= 1 && len <= 8 && off >= 0 && off + len <= bpp; }

int sat_fb_validate(const SatFb *fb) {
    if (!fb || !fb->mem) return -1;
    if (fb->bpp != 16 && fb->bpp != 32) return -1;
    if (fb->xres < 16 || fb->yres < 16 || fb->xres > 4096 || fb->yres > 4096) return -1;
    if (fb->line_length < fb->xres * (fb->bpp / 8) || fb->line_length > 65536) return -1;
    if (fb->rotation != 0 && fb->rotation != 90 && fb->rotation != 180 && fb->rotation != 270) return -1;
    if (!chan_ok(fb->r_off, fb->r_len, fb->bpp) || !chan_ok(fb->g_off, fb->g_len, fb->bpp) ||
        !chan_ok(fb->b_off, fb->b_len, fb->bpp)) return -1;
    /* composantes disjointes */
    uint32_t mr = ((1u << fb->r_len) - 1) << fb->r_off, mg = ((1u << fb->g_len) - 1) << fb->g_off,
             mb = ((1u << fb->b_len) - 1) << fb->b_off;
    if ((mr & mg) || (mr & mb) || (mg & mb)) return -1;
    return 0;
}

static uint32_t convert(const SatFb *fb, uint16_t p) {
    /* RGB565 → composantes 8 bits avec réplication des bits forts, puis troncature
     * à la longueur cible : 565→565 est l'identité exacte. */
    unsigned r5 = (p >> 11) & 31, g6 = (p >> 5) & 63, b5 = p & 31;
    unsigned r8 = (r5 << 3) | (r5 >> 2), g8 = (g6 << 2) | (g6 >> 4), b8 = (b5 << 3) | (b5 >> 2);
    return ((uint32_t)(r8 >> (8 - fb->r_len)) << fb->r_off) |
           ((uint32_t)(g8 >> (8 - fb->g_len)) << fb->g_off) |
           ((uint32_t)(b8 >> (8 - fb->b_len)) << fb->b_off);
}

int sat_fb_blit(const SatFb *fb, const uint16_t *src, int src_w, int src_h, int src_stride, SatRect r) {
    int lw, lh;
    if (sat_fb_validate(fb) || !src) return -1;
    sat_fb_logical_size(fb, &lw, &lh);
    if (src_w != lw || src_h != lh || src_stride < src_w) return -1;
    if (r.w <= 0 || r.h <= 0) return 0;
    if (r.x < 0) { r.w += r.x; r.x = 0; }
    if (r.y < 0) { r.h += r.y; r.y = 0; }
    if (r.x >= lw || r.y >= lh) return 0;
    if (r.w > lw - r.x) r.w = lw - r.x;
    if (r.h > lh - r.y) r.h = lh - r.y;
    int bytes = fb->bpp / 8;
    int fast565 = fb->bpp == 16 && fb->r_off == 11 && fb->r_len == 5 && fb->g_off == 5 && fb->g_len == 6 &&
                  fb->b_off == 0 && fb->b_len == 5 && fb->rotation == 0;
    for (int j = 0; j < r.h; j++) {
        const uint16_t *s = src + (long)(r.y + j) * src_stride + r.x;
        if (fast565) {
            memcpy(fb->mem + (long)(r.y + j) * fb->line_length + (long)r.x * 2, s, (size_t)r.w * 2);
            continue;
        }
        /* position physique du pixel logique (r.x, r.y + j) et pas en octets entre
         * deux pixels logiques consécutifs de la ligne */
        int lx = r.x, ly = r.y + j, px, py;
        long step;
        switch (fb->rotation) {
        case 90:  px = fb->xres - 1 - ly; py = lx; step = fb->line_length; break;
        case 180: px = fb->xres - 1 - lx; py = fb->yres - 1 - ly; step = -bytes; break;
        case 270: px = ly; py = fb->yres - 1 - lx; step = -(long)fb->line_length; break;
        default:  px = lx; py = ly; step = bytes; break;
        }
        long off = (long)py * fb->line_length + (long)px * bytes;   /* décalage, jamais hors tampon à l'écriture */
        if (bytes == 4) {
            for (int i = 0; i < r.w; i++, off += step) { uint32_t v = convert(fb, s[i]); memcpy(fb->mem + off, &v, 4); }
        } else {
            for (int i = 0; i < r.w; i++, off += step) { uint16_t v = (uint16_t)convert(fb, s[i]); memcpy(fb->mem + off, &v, 2); }
        }
    }
    return 0;
}

/* ======================= tactile ======================= */

int sat_input_init(SatInput *in, const SatCalib *c) {
    if (!in || !c || c->max_x <= c->min_x || c->max_y <= c->min_y || c->screen_w < 1 || c->screen_h < 1 ||
        c->move_threshold < 0 || c->pressure_min < 0) return -1;
    memset(in, 0, sizeof *in);
    in->c = *c;
    return 0;
}

static int scale(int v, int lo, int hi, int out) {
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return (int)(((long long)(v - lo) * (out - 1) + (hi - lo) / 2) / (hi - lo));
}

static void to_screen(const SatInput *in, int *x, int *y) {
    const SatCalib *c = &in->c;
    int rx = in->raw_x, ry = in->raw_y, ax, ay;
    if (c->swap_xy) {   /* l'axe X brut porte la verticale écran */
        ax = scale(ry, c->min_y, c->max_y, c->screen_w);
        ay = scale(rx, c->min_x, c->max_x, c->screen_h);
    } else {
        ax = scale(rx, c->min_x, c->max_x, c->screen_w);
        ay = scale(ry, c->min_y, c->max_y, c->screen_h);
    }
    if (c->invert_x) ax = c->screen_w - 1 - ax;
    if (c->invert_y) ay = c->screen_h - 1 - ay;
    *x = ax; *y = ay;
}

static int emit(SatInput *in, SatEvType t, int x, int y, uint64_t now, SatEvent *out) {
    out->type = t; out->x = x; out->y = y; out->t_ms = now;
    if (t == SAT_EV_DOWN || t == SAT_EV_MOVE) { in->down = 1; in->last_x = x; in->last_y = y; }
    else in->down = 0;
    if (t == SAT_EV_CANCEL) in->need_up = 1;
    if (t == SAT_EV_UP) in->need_up = 0;
    return 1;
}

/* Remet à zéro l'état brut (contacts inconnus) en conservant calibration et file. */
static void clear_raw(SatInput *in) {
    in->raw_x = in->raw_y = in->have_x = in->have_y = 0;
    in->btn_touch = in->pressure = in->have_pressure = 0;
    in->cur_slot = in->slot0_active = in->other_slots = in->slot_overflow = 0;   /* mt_b_seen conservé */
    in->mt_a_count = in->mt_a_frame = in->mt_a_seen = in->mt_a_zero = in->mt_a_reports = 0;
    in->saw_release = 0;
}

static int unblock(SatInput *in, uint64_t now, SatEvent *out) {
    in->blocked = 0; in->proof_needed = 0; in->down = 0;
    if (in->need_up) return emit(in, SAT_EV_UP, in->last_x, in->last_y, now, out);
    return 0;
}

int sat_input_reset(SatInput *in, uint64_t now, SatEvent *out) {
    int active = in->down;
    clear_raw(in);
    in->blocked = 1; in->proof_needed = 1;
    if (active) return emit(in, SAT_EV_CANCEL, in->last_x, in->last_y, now, out);
    in->down = 0;
    return 0;
}

int sat_input_resync(SatInput *in, int contacts, uint64_t now, SatEvent *out) {
    in->want_resync = 0;
    if (contacts != 0) {                     /* contacts posés ou état inconnu : rester bloqué, */
        in->blocked = 1; in->proof_needed = 1; in->kernel_proof = 1;   /* et n'accepter qu'un 0 du noyau */
        return 0;
    }
    in->kernel_proof = 0;
    if (in->blocked || in->need_up) { clear_raw(in); return unblock(in, now, out); }
    return 0;
}

int sat_input_pending(const SatInput *in) { return in->q_len; }

void sat_input_set_slot0_pos(SatInput *in, int x, int y) { in->raw_x = x; in->raw_y = y; in->have_x = in->have_y = 1; }

void sat_input_open_state(SatInput *in, int contacts) {
    if (contacts != 0) { in->blocked = 1; in->proof_needed = 1; in->kernel_proof = 1; }
}

static int frame_end(SatInput *in, uint64_t now, SatEvent *out) {
    /* Contact présent ? Priorité : MT A (trame), MT B (slot 0), BTN_TOUCH ; pression. */
    int touching, multi, release = in->saw_release, mta_all_up = 0;
    in->saw_release = 0;
    if (in->mt_a_seen) {
        touching = in->mt_a_frame > 0;
        multi = in->mt_a_frame > 1;
        if (in->mt_a_frame == 0) release = 1;   /* trame MT A sans contact = relâchement explicite */
        /* MT A : chaque trame décrit TOUS les contacts. Une trame qui contient au moins un
         * SYN_MT_REPORT et aucun contact posé (vide, ou TOUCH_MAJOR 0 partout) est donc une
         * preuve « tous levés » venue du périphérique lui-même : elle vaut la relecture du
         * noyau, impossible sur l'A70S (ni BTN_TOUCH ni slots : contacts_noyau = -1). */
        mta_all_up = in->mt_a_frame == 0 && in->mt_a_reports > 0;
        in->mt_a_frame = 0; in->mt_a_reports = 0;
    } else if (in->mt_b_seen) {
        /* MT B : seul le slot 0 porte le geste ; BTN_TOUCH (émulation du pointeur)
         * peut refléter un AUTRE slot et ses coordonnées ne sont pas les nôtres */
        touching = in->slot0_active;
        multi = (in->other_slots != 0 || in->slot_overflow) && (in->slot0_active || in->down);
    } else {
        touching = in->btn_touch;
        multi = 0;
    }
    if (in->have_pressure && in->c.pressure_min > 0 && in->pressure < in->c.pressure_min) touching = 0;
    int have_pos = in->have_x && in->have_y;       /* coordonnée partielle = inutilisable */
    int any_contact = touching || in->other_slots || in->slot_overflow || (in->mt_b_seen && in->btn_touch);

    /* contact apparu hors du slot 0 alors qu'aucun geste n'est en cours :
     * pas un appui ; bloquer jusqu'à « tous levés » (aucun CANCEL : le moteur est au repos) */
    if (in->mt_b_seen && !in->down && !in->blocked && !in->slot0_active && (in->other_slots || in->slot_overflow)) {
        in->blocked = 1;
        return 0;
    }

    if (multi) {                                   /* second doigt : annulation et blocage */
        int active = in->down;
        in->blocked = 1;
        if (active) return emit(in, SAT_EV_CANCEL, in->last_x, in->last_y, now, out);
        return 0;
    }
    if (in->blocked) {                             /* attendre « tous levés » confirmé */
        if (!any_contact && (!in->proof_needed || release)) {
            if (in->kernel_proof && !mta_all_up) { in->want_resync = 1; return 0; }   /* relâchement candidat : relire le noyau */
            in->kernel_proof = 0;
            return unblock(in, now, out);
        }
        return 0;
    }
    if (touching && !have_pos) return 0;           /* position incomplète : attendre */
    int x = 0, y = 0;
    if (touching) to_screen(in, &x, &y);
    if (touching && !in->down) return emit(in, SAT_EV_DOWN, x, y, now, out);
    if (!touching && in->down) {
        if (in->other_slots) return 0;             /* (déjà traité par multi) */
        return emit(in, SAT_EV_UP, in->last_x, in->last_y, now, out);
    }
    if (touching && in->down) {
        int dx = x - in->last_x, dy = y - in->last_y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx > in->c.move_threshold || dy > in->c.move_threshold) return emit(in, SAT_EV_MOVE, x, y, now, out);
    }
    return 0;
}

int sat_input_feed(SatInput *in, uint16_t type, uint16_t code, int32_t value, uint64_t now, SatEvent *out) {
    if (in->dropped) {                     /* tout jeter jusqu'au prochain SYN_REPORT */
        if (type == EV_SYN_ && code == SYN_REPORT_) in->dropped = 0;
        return 0;
    }
    if (type == EV_SYN_) {
        if (code == SYN_REPORT_) return frame_end(in, now, out);
        if (code == SYN_MT_REPORT_) {
            /* SYN_MT_REPORT n'existe qu'en MT A : un ABS_MT_TRACKING_ID vu plus tôt dans la
             * trame (pilotes « Win7 » comme celui de l'A70S) ne fait pas un MT B */
            in->mt_a_seen = 1; in->mt_b_seen = 0; in->slot0_active = 0; in->mt_a_reports++;
            if (in->mt_a_count && !in->mt_a_zero) in->mt_a_frame++;
            in->mt_a_count = 0; in->mt_a_zero = 0; return 0;
        }
        if (code == SYN_DROPPED_) {        /* même au repos : annuler, bloquer, exiger une preuve */
            int active = in->down || !in->need_up;   /* le moteur n'attend pas déjà un UP */
            clear_raw(in);
            in->dropped = 1; in->blocked = 1; in->proof_needed = 1; in->want_resync = 1;
            in->down = 0;
            if (active) return emit(in, SAT_EV_CANCEL, in->last_x, in->last_y, now, out);
            return 0;
        }
        return 0;
    }
    if (type == EV_KEY_ && code == BTN_TOUCH_) { in->btn_touch = value != 0; if (!value) in->saw_release = 1; return 0; }
    if (type != EV_ABS_) return 0;
    switch (code) {
    case ABS_X_: if (!in->mt_a_seen && !in->mt_b_seen) { in->raw_x = value; in->have_x = 1; } break;   /* ST seulement */
    case ABS_Y_: if (!in->mt_a_seen && !in->mt_b_seen) { in->raw_y = value; in->have_y = 1; } break;
    case ABS_PRESSURE_: case ABS_MT_PRESSURE_: if (in->cur_slot == 0) { in->pressure = value; in->have_pressure = 1; } break;
    case ABS_MT_SLOT_: in->cur_slot = value; in->mt_b_seen = 1; break;
    case ABS_MT_TRACKING_ID_:
        if (!in->mt_a_seen) in->mt_b_seen = 1;
        if (in->cur_slot < 0 || in->cur_slot >= 31) {           /* slot non suivi : prudence */
            if (value >= 0) in->slot_overflow = 1;
            else { in->slot_overflow = 0; in->blocked = 1; in->kernel_proof = 1; in->saw_release = 1; }
            break;
        }
        if (in->cur_slot == 0) {
            in->slot0_active = value >= 0;
            if (value < 0) in->saw_release = 1;   /* positions conservées : le noyau n'envoie que les changements */
        } else if (in->cur_slot > 0 && in->cur_slot < 31) {
            if (value >= 0) in->other_slots |= 1u << in->cur_slot;
            else { in->other_slots &= ~(1u << in->cur_slot); in->saw_release = 1; }
        }
        break;
    case ABS_MT_POSITION_X_:   /* MT B : slot 0 seulement ; MT A : premier contact de la trame */
        if (in->cur_slot == 0 && in->mt_a_frame == 0) { in->raw_x = value; in->have_x = 1; }
        if (in->cur_slot == 0) in->mt_a_count = 1;
        break;
    case ABS_MT_POSITION_Y_:
        if (in->cur_slot == 0 && in->mt_a_frame == 0) { in->raw_y = value; in->have_y = 1; }
        break;
    case ABS_MT_TOUCH_MAJOR_:
        if (value <= 0) in->mt_a_zero = 1;            /* contact signalé levé, même si sa position suit */
        else if (in->mt_a_seen) in->mt_a_count = 1;
        break;
    default: break;
    }
    return 0;
}
