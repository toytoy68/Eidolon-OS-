/* test_pan.c — sat_fbdev_pan (Claude, 25/12/2026) : ioctl remplacé à l'édition
 * de liens (--wrap=ioctl, hôte). Vérifie : lecture de la géométrie PUIS
 * FBIOPAN_DISPLAY avec la MÊME page (aucune bascule de tampon), erreurs propagées. */
#include "sat_hal_linux.h"
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <linux/fb.h>
static unsigned long calls[8]; static int n, fail_get, fail_pan; static struct fb_var_screeninfo seen;
int __wrap_ioctl(int fd, unsigned long req, ...) {
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    (void)fd; if (n < 8) calls[n++] = req;
    if (req == FBIOGET_VSCREENINFO) {
        if (fail_get) { errno = ENOTTY; return -1; }
        struct fb_var_screeninfo v; memset(&v, 0, sizeof v);
        v.xres = 800; v.yres = 1280; v.xres_virtual = 800; v.yres_virtual = 3840; v.yoffset = 1280; v.bits_per_pixel = 32;
        memcpy(arg, &v, sizeof v); return 0;
    }
    if (req == FBIOPAN_DISPLAY) { memcpy(&seen, arg, sizeof seen); if (fail_pan) { errno = EINVAL; return -1; } return 0; }
    errno = ENOTTY; return -1;
}
int main(void) {
    assert(sat_fbdev_pan(7) == 0 && n == 2 && calls[0] == FBIOGET_VSCREENINFO && calls[1] == FBIOPAN_DISPLAY);
    assert(seen.yoffset == 1280 && seen.xoffset == 0 && seen.yres_virtual == 3840);   /* même page */
    n = 0; fail_get = 1; assert(sat_fbdev_pan(7) == -1 && n == 1 && errno == ENOTTY);   /* pas de pan à l'aveugle */
    n = 0; fail_get = 0; fail_pan = 1; assert(sat_fbdev_pan(7) == -1 && errno == EINVAL);
    puts("RÉSUMÉ pan : même page, géométrie lue d'abord, 2 erreurs propagées, OK");
    return 0;
}
