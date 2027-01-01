/* sat_hal_drm.c — voir sat_hal_drm.h (Claude, 26/12/2026). */
#define _GNU_SOURCE
#include "sat_hal_drm.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>

#define MAXN 16   /* bornes des tableaux lus (une tablette a 1 à 3 de chaque) */

static int xioctl(int fd, unsigned long req, void *arg) {
    int r;
    do r = ioctl(fd, req, arg); while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r;
}

static void destroy_dumb(int fd, uint32_t h) {
    struct drm_mode_destroy_dumb dd = {.handle = h};
    if (h) (void)xioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
}

int sat_drm_open(const char *path, int rotation, SatDrm *d, SatFb *fb) {
    memset(d, 0, sizeof *d); d->fd = -1;
    if (strncmp(path, "/dev/dri/card", 13) != 0) { errno = EINVAL; return -1; }
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    int e = EINVAL;
    uint32_t crtcs[MAXN], conns[MAXN], encs[MAXN];
    struct drm_mode_card_res res; memset(&res, 0, sizeof res);
    if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)) { e = errno; goto fail; }
    if (!res.count_crtcs || !res.count_connectors || res.count_crtcs > MAXN ||
        res.count_connectors > MAXN || res.count_encoders > MAXN) { e = ENODEV; goto fail; }
    uint32_t nc = res.count_crtcs, nk = res.count_connectors, ne = res.count_encoders;
    memset(&res, 0, sizeof res);
    res.crtc_id_ptr = (uintptr_t)crtcs; res.count_crtcs = nc;
    res.connector_id_ptr = (uintptr_t)conns; res.count_connectors = nk;
    res.encoder_id_ptr = (uintptr_t)encs; res.count_encoders = ne;
    if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)) { e = errno; goto fail; }
    /* le noyau peut avoir changé les nombres entre deux appels : on refuse */
    if (res.count_crtcs != nc || res.count_connectors != nk || res.count_encoders != ne) { e = EAGAIN; goto fail; }

    struct drm_mode_modeinfo mode, modes[MAXN]; uint32_t cenc[MAXN];
    struct drm_mode_get_connector c; int found = 0;
    for (uint32_t i = 0; i < nk && !found; i++) {
        memset(&c, 0, sizeof c); c.connector_id = conns[i];
        if (xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c)) continue;
        if (c.connection != 1 /* DRM_MODE_CONNECTED */ || !c.count_modes) continue;
        uint32_t nm = c.count_modes, nen = c.count_encoders;
        if (nm > MAXN) nm = MAXN;
        if (nen > MAXN) nen = MAXN;
        struct drm_mode_get_connector c2; memset(&c2, 0, sizeof c2);
        c2.connector_id = conns[i];
        c2.modes_ptr = (uintptr_t)modes; c2.count_modes = nm;
        c2.encoders_ptr = (uintptr_t)cenc; c2.count_encoders = nen;
        if (xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c2) || !c2.count_modes) continue;
        if (c2.count_modes < nm) nm = c2.count_modes;
        if (c2.count_encoders < nen) nen = c2.count_encoders;
        mode = modes[0];
        for (uint32_t m = 0; m < nm; m++) if (modes[m].type & DRM_MODE_TYPE_PREFERRED) { mode = modes[m]; break; }
        /* encodeur courant, sinon le premier listé */
        uint32_t enc = c2.encoder_id ? c2.encoder_id : (nen ? cenc[0] : 0);
        if (!enc) continue;
        struct drm_mode_get_encoder ge; memset(&ge, 0, sizeof ge); ge.encoder_id = enc;
        if (xioctl(fd, DRM_IOCTL_MODE_GETENCODER, &ge)) continue;
        uint32_t crtc = ge.crtc_id;
        if (!crtc) for (uint32_t k = 0; k < nc; k++) if (ge.possible_crtcs & (1u << k)) { crtc = crtcs[k]; break; }
        if (!crtc) continue;
        d->conn_id = conns[i]; d->crtc_id = crtc; found = 1;
    }
    if (!found) { e = ENODEV; goto fail; }
    if (!mode.hdisplay || !mode.vdisplay || mode.hdisplay > 4096 || mode.vdisplay > 4096) { e = ENOTSUP; goto fail; }

    struct drm_mode_create_dumb cd; memset(&cd, 0, sizeof cd);
    cd.width = mode.hdisplay; cd.height = mode.vdisplay; cd.bpp = 32;
    if (xioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd)) { e = errno; goto fail; }
    d->handle = cd.handle;
    /* le pilote fixe pas et taille : vérifiés avant toute projection */
    if (cd.pitch < (uint64_t)mode.hdisplay * 4 || cd.size < (uint64_t)cd.pitch * mode.vdisplay) { e = EINVAL; goto fail; }
    d->width = mode.hdisplay; d->height = mode.vdisplay; d->pitch = cd.pitch; d->size = cd.size;

    struct drm_mode_fb_cmd2 f2; memset(&f2, 0, sizeof f2);
    f2.width = d->width; f2.height = d->height; f2.pixel_format = DRM_FORMAT_XRGB8888;
    f2.handles[0] = d->handle; f2.pitches[0] = d->pitch;
    if (xioctl(fd, DRM_IOCTL_MODE_ADDFB2, &f2)) { e = errno; goto fail; }
    d->fb_id = f2.fb_id;

    struct drm_mode_map_dumb md; memset(&md, 0, sizeof md); md.handle = d->handle;
    if (xioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &md)) { e = errno; goto fail; }
    void *m = mmap(NULL, (size_t)d->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)md.offset);
    if (m == MAP_FAILED) { e = errno; goto fail; }
    d->map = m;
    memset(m, 0, (size_t)d->size);

    struct drm_mode_crtc sc; memset(&sc, 0, sizeof sc);
    sc.crtc_id = d->crtc_id; sc.fb_id = d->fb_id;
    sc.set_connectors_ptr = (uintptr_t)&d->conn_id; sc.count_connectors = 1;
    sc.mode = mode; sc.mode_valid = 1;
    if (xioctl(fd, DRM_IOCTL_MODE_SETCRTC, &sc)) { e = errno; goto fail; }

    memset(fb, 0, sizeof *fb);
    fb->mem = (uint8_t *)m; fb->xres = (int)d->width; fb->yres = (int)d->height;
    fb->line_length = (int)d->pitch; fb->bpp = 32; fb->rotation = rotation;
    fb->r_off = 16; fb->r_len = 8; fb->g_off = 8; fb->g_len = 8; fb->b_off = 0; fb->b_len = 8;   /* XRGB8888 */
    if (sat_fb_validate(fb)) { e = ENOTSUP; goto fail; }
    d->fd = fd;
    return 0;
fail:
    if (d->map) munmap(d->map, (size_t)d->size);
    if (d->fb_id) { uint32_t id = d->fb_id; (void)xioctl(fd, DRM_IOCTL_MODE_RMFB, &id); }
    destroy_dumb(fd, d->handle);
    close(fd);
    memset(d, 0, sizeof *d); d->fd = -1;
    errno = e;
    return -1;
}

int sat_drm_present(SatDrm *d) {
    struct drm_clip_rect r = {0, 0, (unsigned short)d->width, (unsigned short)d->height};
    struct drm_mode_fb_dirty_cmd dc; memset(&dc, 0, sizeof dc);
    dc.fb_id = d->fb_id; dc.clips_ptr = (uintptr_t)&r; dc.num_clips = 1;
    if (xioctl(d->fd, DRM_IOCTL_MODE_DIRTYFB, &dc) == 0) return 0;
    /* balayage continu (DPI/LVDS) : le pilote n'a pas besoin du signal */
    return (errno == ENOSYS || errno == EOPNOTSUPP || errno == ENOTTY) ? 0 : -1;
}

void sat_drm_close(SatDrm *d) {
    if (d->fd < 0) return;
    if (d->map) munmap(d->map, (size_t)d->size);
    /* RMFB éteint le CRTC qui l'affiche : fermeture = fin d'affichage (voulu) */
    if (d->fb_id) { uint32_t id = d->fb_id; (void)xioctl(d->fd, DRM_IOCTL_MODE_RMFB, &id); }
    destroy_dumb(d->fd, d->handle);
    close(d->fd);
    memset(d, 0, sizeof *d); d->fd = -1;
}
