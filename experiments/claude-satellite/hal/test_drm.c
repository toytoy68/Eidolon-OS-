/* test_drm.c — sat_hal_drm contre une carte DRM SIMULÉE (Claude, 26/12/2026).
 * open/ioctl/mmap/munmap/close remplacés à l'édition de liens (--wrap, hôte).
 * Carte modèle « espresso10 » : 1 CRTC, 2 connecteurs (le 1er déconnecté), 1 encodeur,
 * mode préféré 1280×800 placé en 2e position, pas imposé par le pilote (5136 > 5120).
 * Vérifie : choix connecteur/mode/CRTC, pas et taille contrôlés avant mmap, format
 * XRGB8888 et rendu par sat_fb_blit, séquence d'ioctl, et nettoyage sur 7 échecs. */
#define _GNU_SOURCE
#include "sat_hal_drm.h"
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>

#define FAKEFD 42
#define PITCH 5136
static int fail_at;            /* numéro d'ioctl qui échoue (0 = aucun) */
static unsigned long fail_req; /* ou requête qui échoue */
static int nio, created, destroyed, rmfb, opened, closed, mapped, unmapped, dirty_errno;
static uint32_t setcrtc_conn, setcrtc_crtc, setcrtc_fb; static uint16_t setcrtc_h;
static uint64_t bad_pitch; static int no_connected;
static uint8_t *vram; static size_t vram_len;


int __wrap_open(const char *p, int fl, ...) {
    (void)fl;
    if (!strcmp(p, "/dev/dri/card0")) { opened++; return FAKEFD; }
    errno = ENOENT; return -1;
}
int __real_close(int);
int __wrap_close(int fd) { if (fd == FAKEFD) { closed++; return 0; } return __real_close(fd); }
/* musl statique : --wrap s'applique aussi à libc.a (malloc utilise mmap/munmap) */
void *__real_mmap(void *, size_t, int, int, int, off_t);
int __real_munmap(void *, size_t);
void *__wrap_mmap(void *a, size_t l, int pr, int fl, int fd, off_t off) {
    if (fd != FAKEFD) return __real_mmap(a, l, pr, fl, fd, off);
    if (off != 0x10000 || l != vram_len) { errno = EINVAL; return MAP_FAILED; }
    if (fail_req == 0xdead) { errno = ENOMEM; return MAP_FAILED; }
    mapped++; return vram;
}
int __wrap_munmap(void *a, size_t l) {
    if (a != vram) return __real_munmap(a, l);
    assert(l == vram_len); unmapped++; return 0;
}

static void mode(struct drm_mode_modeinfo *m, int w, int h, int pref) {
    memset(m, 0, sizeof *m); m->hdisplay = (uint16_t)w; m->vdisplay = (uint16_t)h;
    m->clock = 69818; m->type = pref ? DRM_MODE_TYPE_PREFERRED : DRM_MODE_TYPE_DRIVER;
}
int __wrap_ioctl(int fd, unsigned long req, ...) {
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    assert(fd == FAKEFD);
    nio++;
    if (nio == fail_at || req == fail_req) { errno = EIO; return -1; }
    switch (req) {
    case DRM_IOCTL_MODE_GETRESOURCES: {
        struct drm_mode_card_res *r = arg;
        if (r->crtc_id_ptr) { ((uint32_t *)(uintptr_t)r->crtc_id_ptr)[0] = 31; }
        if (r->connector_id_ptr) { uint32_t *c = (uint32_t *)(uintptr_t)r->connector_id_ptr; c[0] = 40; c[1] = 41; }
        if (r->encoder_id_ptr) { ((uint32_t *)(uintptr_t)r->encoder_id_ptr)[0] = 35; }
        r->count_crtcs = 1; r->count_connectors = 2; r->count_encoders = 1; return 0; }
    case DRM_IOCTL_MODE_GETCONNECTOR: {
        struct drm_mode_get_connector *c = arg;
        int on = c->connector_id == 41 && !no_connected;
        if (c->modes_ptr && on) {
            struct drm_mode_modeinfo *m = (void *)(uintptr_t)c->modes_ptr;
            mode(&m[0], 1024, 600, 0); mode(&m[1], 1280, 800, 1);
            ((uint32_t *)(uintptr_t)c->encoders_ptr)[0] = 35;
        }
        c->connection = on ? 1 : 2; c->count_modes = on ? 2 : 0; c->count_encoders = 1;
        c->encoder_id = 0;   /* pas d'encodeur courant : doit prendre le 1er compatible */
        return 0; }
    case DRM_IOCTL_MODE_GETENCODER: {
        struct drm_mode_get_encoder *e = arg; assert(e->encoder_id == 35);
        e->crtc_id = 0; e->possible_crtcs = 1; return 0; }
    case DRM_IOCTL_MODE_CREATE_DUMB: {
        struct drm_mode_create_dumb *c = arg;
        assert(c->width == 1280 && c->height == 800 && c->bpp == 32);
        c->handle = 7; c->pitch = bad_pitch ? (uint32_t)bad_pitch : PITCH; c->size = (uint64_t)PITCH * 800;
        created++; return 0; }
    case DRM_IOCTL_MODE_ADDFB2: {
        struct drm_mode_fb_cmd2 *f = arg;
        assert(f->pixel_format == DRM_FORMAT_XRGB8888 && f->handles[0] == 7 && f->pitches[0] == PITCH);
        f->fb_id = 99; return 0; }
    case DRM_IOCTL_MODE_MAP_DUMB: { struct drm_mode_map_dumb *m = arg; assert(m->handle == 7); m->offset = 0x10000; return 0; }
    case DRM_IOCTL_MODE_SETCRTC: {
        struct drm_mode_crtc *s = arg;
        setcrtc_conn = ((uint32_t *)(uintptr_t)s->set_connectors_ptr)[0]; setcrtc_crtc = s->crtc_id;
        setcrtc_fb = s->fb_id; setcrtc_h = s->mode.hdisplay; assert(s->mode_valid && s->count_connectors == 1);
        return 0; }
    case DRM_IOCTL_MODE_DIRTYFB: if (dirty_errno) { errno = dirty_errno; return -1; } return 0;
    case DRM_IOCTL_MODE_RMFB: assert(*(uint32_t *)arg == 99); rmfb++; return 0;
    case DRM_IOCTL_MODE_DESTROY_DUMB: assert(((struct drm_mode_destroy_dumb *)arg)->handle == 7); destroyed++; return 0;
    }
    errno = ENOTTY; return -1;
}
static void reset(void) {
    fail_at = 0; fail_req = 0; nio = created = destroyed = rmfb = opened = closed = mapped = unmapped = 0;
    bad_pitch = 0; no_connected = 0; dirty_errno = 0; memset(vram, 0xAA, vram_len);
}
int main(void) {
    vram_len = (size_t)PITCH * 800; vram = malloc(vram_len); assert(vram);
    SatDrm d; SatFb fb;
    /* 1. chemin nominal */
    reset();
    assert(sat_drm_open("/dev/dri/card0", 0, &d, &fb) == 0);
    assert(setcrtc_conn == 41 && setcrtc_crtc == 31 && setcrtc_fb == 99 && setcrtc_h == 1280);
    assert(fb.xres == 1280 && fb.yres == 800 && fb.line_length == PITCH && fb.bpp == 32);
    assert(vram[0] == 0 && vram[vram_len - 1] == 0);                /* tampon effacé */
    static uint16_t src[1280 * 800]; memset(src, 0, sizeof src); src[0] = 0xF800; src[800 * 1280 - 1] = 0x001F;
    assert(sat_fb_blit(&fb, src, 1280, 800, 1280, (SatRect){0, 0, 1280, 800}) == 0);
    uint32_t p0; memcpy(&p0, vram, 4); assert((p0 & 0xFFFFFF) == 0xFF0000);              /* rouge en XRGB */
    uint32_t pl; memcpy(&pl, vram + 799 * PITCH + 1279 * 4, 4); assert((pl & 0xFFFFFF) == 0x0000FF);   /* bleu, pas respecté */
    assert(vram[1280 * 4] == 0);                                     /* marge du pas intacte (pas écrite) */
    assert(sat_drm_present(&d) == 0);
    dirty_errno = ENOSYS; assert(sat_drm_present(&d) == 0);          /* DPI : pas de dirty, accepté */
    dirty_errno = EIO; assert(sat_drm_present(&d) == -1);            /* vraie erreur remontée */
    sat_drm_close(&d); assert(rmfb == 1 && destroyed == 1 && unmapped == 1 && closed == 1);
    /* 2. rotation 90 : scène logique 800×1280 */
    reset(); assert(sat_drm_open("/dev/dri/card0", 90, &d, &fb) == 0);
    int lw, lh; sat_fb_logical_size(&fb, &lw, &lh); assert(lw == 800 && lh == 1280); sat_drm_close(&d);
    /* 3. chemins refusés avant ouverture */
    reset(); assert(sat_drm_open("/dev/fb0", 0, &d, &fb) == -1 && errno == EINVAL && opened == 0);
    /* 4. aucun connecteur connecté */
    reset(); no_connected = 1; assert(sat_drm_open("/dev/dri/card0", 0, &d, &fb) == -1 && errno == ENODEV && closed == 1 && created == 0);
    /* 5. pas trop petit annoncé par le pilote : refus AVANT ADDFB/mmap, tampon rendu */
    reset(); bad_pitch = 4000; assert(sat_drm_open("/dev/dri/card0", 0, &d, &fb) == -1 && errno == EINVAL && mapped == 0 && destroyed == 1);
    /* 6–9. échec de chaque étape : tout ce qui a été créé est rendu */
    const unsigned long steps[] = {DRM_IOCTL_MODE_CREATE_DUMB, DRM_IOCTL_MODE_ADDFB2, DRM_IOCTL_MODE_MAP_DUMB, DRM_IOCTL_MODE_SETCRTC};
    for (unsigned i = 0; i < 4; i++) {
        reset(); fail_req = steps[i];
        assert(sat_drm_open("/dev/dri/card0", 0, &d, &fb) == -1 && errno == EIO && closed == 1);
        assert(destroyed == (i >= 1)); assert(rmfb == (i >= 2)); assert(unmapped == (i >= 3));
        assert(d.fd == -1);
    }
    /* 10. mmap refusé */
    reset(); fail_req = 0xdead; assert(sat_drm_open("/dev/dri/card0", 0, &d, &fb) == -1 && errno == ENOMEM && rmfb == 1 && destroyed == 1);
    puts("RÉSUMÉ HAL DRM/KMS : choix connecteur/mode/CRTC, XRGB8888 + pas, rotation, dirty, 7 échecs nettoyés, OK");
    free(vram);
    return 0;
}
