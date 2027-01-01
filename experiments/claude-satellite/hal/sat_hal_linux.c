/* sat_hal_linux.c — liaison des adaptateurs avec /dev/fb* et /dev/input/event*
 * (Claude, 20/12/2026). Destiné à NOTRE OS sur la tablette : le framebuffer est
 * ouvert en écriture (affichage uniquement) ; aucun périphérique bloc, aucun
 * périphérique de capture n'est touché ici. */
#define _GNU_SOURCE
#include "sat_hal_linux.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <stdint.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/input.h>

int sat_fbdev_open(const char *path, int rotation, SatFb *fb, void **map_base, size_t *map_len) {
    struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
    if (strncmp(path, "/dev/fb", 7) != 0) { errno = EINVAL; return -1; }
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) { close(fd); return -1; }
    if (f.type != FB_TYPE_PACKED_PIXELS || f.visual != FB_VISUAL_TRUECOLOR) { close(fd); errno = ENOTSUP; return -1; }
    /* bornes vérifiées AVANT mmap, en 64 bits : page visible entière dans la mémoire
     * projetée — dernier octet visible = (yoffset+yres-1)·pas + (xoffset+xres)·octets —
     * et largeur visible dans le pas */
    uint64_t bpp_bytes = v.bits_per_pixel / 8u;
    if (bpp_bytes == 0 || f.line_length == 0 ||
        ((uint64_t)v.xoffset + v.xres) * bpp_bytes > f.line_length ||
        v.yres == 0 || v.xres == 0 ||
        ((uint64_t)v.yoffset + v.yres - 1) * f.line_length + ((uint64_t)v.xoffset + v.xres) * bpp_bytes > f.smem_len ||
        (v.xres_virtual && (uint64_t)v.xoffset + v.xres > v.xres_virtual) ||
        (v.yres_virtual && (uint64_t)v.yoffset + v.yres > v.yres_virtual)) {
        close(fd); errno = EINVAL; return -1;
    }
    void *m = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) { close(fd); return -1; }
    memset(fb, 0, sizeof *fb);
    /* page affichée : décalage yoffset × pas (pas de pan sans vérification) */
    fb->mem = (uint8_t *)m + (size_t)v.yoffset * f.line_length + (size_t)v.xoffset * (v.bits_per_pixel / 8);
    fb->xres = (int)v.xres; fb->yres = (int)v.yres; fb->line_length = (int)f.line_length;
    fb->bpp = (int)v.bits_per_pixel; fb->rotation = rotation;
    fb->r_off = (int)v.red.offset;   fb->r_len = (int)v.red.length;
    fb->g_off = (int)v.green.offset; fb->g_len = (int)v.green.length;
    fb->b_off = (int)v.blue.offset;  fb->b_len = (int)v.blue.length;
    *map_base = m; *map_len = f.smem_len;
    if (sat_fb_validate(fb)) { munmap(m, f.smem_len); close(fd); errno = ENOTSUP; return -1; }
    return fd;
}

int sat_fbdev_pan(int fd) {
    struct fb_var_screeninfo v;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v)) return -1;
    /* même page : aucune bascule de tampon, seulement le rafraîchissement */
    return ioctl(fd, FBIOPAN_DISPLAY, &v) ? -1 : 0;
}

void sat_fbdev_close(int fd, void *map_base, size_t map_len) {
    if (map_base) munmap(map_base, map_len);
    if (fd >= 0) close(fd);
}

/* input_absinfo : 24 octets depuis 2.6.31 (champ resolution), 20 avant. */
struct sat_absinfo20 { int32_t value, minimum, maximum, fuzz, flat; };
#define SAT_EVIOCGABS20(abs) _IOR('E', 0x40 + (abs), struct sat_absinfo20)

static int abs_range(int fd, int code, int *lo, int *hi) {
    struct input_absinfo a; struct sat_absinfo20 o;
    if (ioctl(fd, EVIOCGABS(code), &a) == 0) { *lo = a.minimum; *hi = a.maximum; return 0; }
    if (ioctl(fd, SAT_EVIOCGABS20(code), &o) == 0) { *lo = o.minimum; *hi = o.maximum; return 0; }
    return -1;
}

int sat_evdev_open(const char *path, SatCalib *c) {
    if (strncmp(path, "/dev/input/event", 16) != 0) { errno = EINVAL; return -1; }
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    int ok = abs_range(fd, ABS_MT_POSITION_X, &c->min_x, &c->max_x) == 0 &&
             abs_range(fd, ABS_MT_POSITION_Y, &c->min_y, &c->max_y) == 0;
    if (!ok) ok = abs_range(fd, ABS_X, &c->min_x, &c->max_x) == 0 &&
                  abs_range(fd, ABS_Y, &c->min_y, &c->max_y) == 0;
    if (!ok || c->max_x <= c->min_x || c->max_y <= c->min_y) { close(fd); errno = ENOTSUP; return -1; }
    return fd;   /* pas d'EVIOCGRAB : notre OS est le seul lecteur */
}

/* État courant relu dans le noyau : nombre de contacts posés, ou -1 si inconnu.
 * MT B : EVIOCGMTSLOTS sur le nombre RÉEL de slots (EVIOCGABS(ABS_MT_SLOT)) ;
 * toute valeur non renseignée par le noyau = état inconnu (jamais une preuve).
 * Périphérique non MT : EVIOCGKEY (BTN_TOUCH). */
#define SAT_MAX_SLOTS 64
int sat_evdev_contacts(int fd) {
    int lo, hi;
    if (abs_range(fd, ABS_MT_SLOT, &lo, &hi) == 0) {
        if (lo != 0 || hi < 0 || hi >= SAT_MAX_SLOTS) return -1;
        int nslots = hi + 1;
        struct { uint32_t code; int32_t values[SAT_MAX_SLOTS]; } slots;
        const int32_t UNSET = INT32_MIN;
        slots.code = ABS_MT_TRACKING_ID;
        for (int i = 0; i < SAT_MAX_SLOTS; i++) slots.values[i] = UNSET;
        size_t len = sizeof(uint32_t) + (size_t)nslots * sizeof(int32_t);
        if (ioctl(fd, EVIOCGMTSLOTS(len), &slots) < 0) return -1;
        int n = 0;
        for (int i = 0; i < nslots; i++) {
            if (slots.values[i] == UNSET) return -1;     /* non renseigné : inconnu */
            if (slots.values[i] >= 0) n++;
        }
        return n;
    }
    unsigned char keys[KEY_MAX / 8 + 1], caps[KEY_MAX / 8 + 1];
    memset(caps, 0, sizeof caps);
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof caps), caps) < 0 || !((caps[BTN_TOUCH / 8] >> (BTN_TOUCH % 8)) & 1))
        return -1;                                       /* BTN_TOUCH non annoncé : pas de preuve possible */
    memset(keys, 0, sizeof keys);
    if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) < 0) return -1;
    return (keys[BTN_TOUCH / 8] >> (BTN_TOUCH % 8)) & 1;
}

/* Positions courantes du slot 0 (MT B), pour ne pas dépendre de valeurs que le
 * noyau ne renverra pas tant qu'elles ne changent pas. */
static int slot0_pos(int fd, int *x, int *y) {
    int lo, hi;
    if (abs_range(fd, ABS_MT_SLOT, &lo, &hi) || lo != 0 || hi < 0 || hi >= SAT_MAX_SLOTS) return -1;
    struct { uint32_t code; int32_t values[SAT_MAX_SLOTS]; } v;
    size_t len = sizeof(uint32_t) + (size_t)(hi + 1) * sizeof(int32_t);
    v.code = ABS_MT_POSITION_X; v.values[0] = INT32_MIN;
    if (ioctl(fd, EVIOCGMTSLOTS(len), &v) < 0 || v.values[0] == INT32_MIN) return -1;
    *x = v.values[0];
    v.code = ABS_MT_POSITION_Y; v.values[0] = INT32_MIN;
    if (ioctl(fd, EVIOCGMTSLOTS(len), &v) < 0 || v.values[0] == INT32_MIN) return -1;
    *y = v.values[0];
    return 0;
}

static void put(SatInput *in, SatEvent *out, int *n, int max, const SatEvent *e) {
    if (*n < max) { out[(*n)++] = *e; return; }
    /* sortie pleine : file interne (jamais de perte d'un UP/CANCEL) */
    in->q[(in->q_head + in->q_len) % SAT_QUEUE] = *e;
    in->q_len++;
}

int sat_evdev_read(int fd, SatInput *in, uint64_t now_ms, SatEvent *out, int max) {
    int n = 0;
    if (max <= 0) return 0;
    /* 1. remettre d'abord les gestes en attente, dans l'ordre */
    while (in->q_len && n < max) { out[n++] = in->q[in->q_head]; in->q_head = (in->q_head + 1) % SAT_QUEUE; in->q_len--; }
    /* 2. ne lire le noyau que si la file est vide : au plus 32 événements bruts,
     *    donc au plus 32 gestes, ce qui tient dans la file de SAT_QUEUE = 32 */
    while (n < max && in->q_len == 0) {
        struct input_event ev[SAT_QUEUE];
        ssize_t r = read(fd, ev, sizeof ev);
        if (r < 0) return (errno == EAGAIN || errno == EINTR) ? n : -1;
        if (r == 0) break;
        if (r % (ssize_t)sizeof ev[0]) { errno = EPROTO; return -1; }   /* taille d'événement inattendue */
        for (size_t i = 0; i < (size_t)r / sizeof ev[0]; i++) {
            SatEvent e;
            if (sat_input_feed(in, ev[i].type, ev[i].code, ev[i].value, now_ms, &e)) put(in, out, &n, max, &e);
            if (in->want_resync && !in->dropped) {   /* relâchement candidat ou fin de perte : relire l'état réel */
                if (sat_input_resync(in, sat_evdev_contacts(fd), now_ms, &e)) put(in, out, &n, max, &e);
                int px, py;
                if (in->mt_b_seen && slot0_pos(fd, &px, &py) == 0) sat_input_set_slot0_pos(in, px, py);
            }
        }
    }
    return n;
}
