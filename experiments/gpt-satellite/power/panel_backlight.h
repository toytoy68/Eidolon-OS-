#ifndef EIDOLON_PANEL_BACKLIGHT_H
#define EIDOLON_PANEL_BACKLIGHT_H
#include <stddef.h>
#include <stdint.h>

/* Explicitly selected, exclusive backlight device. Never discover and write
 * an arbitrary device; no PWM, GPIO, raw memory or display controller IO. */
typedef enum { PANEL_BL_MAX, PANEL_BL_BRIGHTNESS, PANEL_BL_POWER, PANEL_BL_ACTUAL } PanelBlAttr;
typedef struct {
    int (*read_attr)(void *,PanelBlAttr,uint32_t *);
    int (*write_attr)(void *,PanelBlAttr,uint32_t);
} PanelBlOps;
typedef struct {
    const PanelBlOps *ops;
    void *ctx; /* borrowed */
    uint32_t max, saved_level, saved_power, level, power;
    int has_power, changed, failed;
} PanelBacklight;

/* Kernel backlight ABI, requested level vs actual device brightness. */
int panel_bl_parse(const char *text,size_t len,uint32_t *value);
int panel_bl_scale(uint32_t max,unsigned percent,uint32_t *value);
/* Read-only snapshot at init. Optional power attribute ENOENT only.
 * Zero-init b, close/restore before reuse. No sysfs writes on initialization. */
int panel_bl_start(PanelBacklight *b,const PanelBlOps *ops,void *ctx);
/* Set percent (0..100). Avoid duplicate writes. Zero requests brightness 0
 * and, when supported, bl_power=4. On error poison owner, no blind retries. */
int panel_bl_apply(PanelBacklight *b,unsigned percent);
/* Best effort restore saved requested level/power, verify readback. Once
 * attempted, object is closed even on failure. No writes if never changed. */
int panel_bl_close(PanelBacklight *b);
/* Read actual level, if reported by driver. No claim this proves illumination. */
int panel_bl_actual(PanelBacklight *b,uint32_t *actual);

/* Sysfs-only Linux adapter. Name is a single explicit class entry, not path;
 * dirfd points to real sysfs backlight directory (class symlink allowed).
 * Attr files opened relative to dirfd, no symlinks, no creation/truncation. */
extern const PanelBlOps panel_bl_linux_ops;
int panel_bl_open_device(const char *name);
#endif
