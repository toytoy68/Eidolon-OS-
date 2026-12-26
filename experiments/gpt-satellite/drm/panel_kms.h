#ifndef EIDOLON_PANEL_KMS_H
#define EIDOLON_PANEL_KMS_H
/* Optional Linux DRM/KMS lab output. The renderer remains RGB565.
 * One exclusive primary DRM fd, one connected output, initially idle CRTCs.
 * Never use on a desktop/session or on an unqualified target. */
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <drm.h>
#include "../ui/panel.h"

typedef struct {
    int (*ctl)(void *, unsigned long, void *);
    void *(*map)(void *, size_t, uint64_t);
    int (*unmap)(void *, void *, size_t);
    ssize_t (*read_events)(void *, void *, size_t);
} PanelKmsOps;

typedef struct {
    uint32_t handle, fb, pitch;
    size_t size;
    uint8_t *mem;
} PanelKmsBuffer;

typedef struct {
    const PanelKmsOps *ops;
    void *ctx; /* borrowed; caller closes the exclusive fd after close */
    uint32_t connector, crtc;
    struct drm_mode_modeinfo mode;
    PanelKmsBuffer buf[2];
    unsigned w, h, rotation, bpp;
    unsigned front; /* currently displayed, or last confirmed front */
    int active, pending, failed;
    uint64_t cookie, deadline_ms, last_ms;
} PanelKms;

/* Pure layout check & full-frame blit; bounded input/output lengths in bytes.
 * Rotation is clockwise from logical panel to physical screen. Only the two
 * engine sizes are supported. Output explicitly little-endian. */
int panel_kms_blit(void *dst, size_t dst_len, unsigned pitch,
                   unsigned w, unsigned h, unsigned bpp, unsigned rotation,
                   PanelSurface src, size_t src_len);

/* The real ops borrow an int* holding a fresh O_NONBLOCK primary device fd. */
extern const PanelKmsOps panel_kms_linux_ops;
int panel_kms_open_card(const char *path); /* explicit /dev/dri/cardN only */

/* Zero-initialize k before first use; caller owns a fresh fd for this session.
 * Init takes DRM master, selects exactly one connected output and an idle
 * route, checks geometry, allocates two zeroed dumb buffers. Starts scanout
 * from separate caller-owned RGB565 RAM, with the first rendered frame (not a black frame). No writes to storage.
 * On error resources are released as far as possible; ALWAYS close the fd. */
int panel_kms_start(PanelKms *k, const PanelKmsOps *ops, void *ctx,
                    unsigned rotation, unsigned bpp,
                    PanelSurface first, size_t first_len);

/* 1 = queued / flip completed, 0 = busy / no completion, -1 = terminal error.
 * Call service every loop, even when not drawing. Never touch either buffer
 * after a timeout/malformed event or ambiguous ioctl error. Time is monotonic
 * ms supplied by caller; flip completion must be observed before deadline. */
int panel_kms_submit(PanelKms *k, PanelSurface src, size_t src_len, uint64_t now);
int panel_kms_service(PanelKms *k, uint64_t now);

/* Stop our CRTC (only if we started it), unmap/remove/release buffers.
 * Returns -1 on cleanup failure; caller must close the fd regardless.
 * No restoration of external sessions: start refuses active CRTCs. */
int panel_kms_close(PanelKms *k);
#endif
