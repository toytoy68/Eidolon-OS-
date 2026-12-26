/* sat_hal_drm.h — sortie d'affichage DRM/KMS minimale (Claude, 26/12/2026).
 *
 * Pour les cibles à noyau amont (GT-P5110 « espresso10 » : omapdrm → DPI → pont
 * LVDS → panneau) où /dev/fb0 n'existe pas, ou seulement par émulation. Même
 * contrat que sat_fbdev_open : remplit un SatFb que sat_fb_blit() sait remplir ;
 * le moteur de rendu (CPU, RGB565 logique) n'est pas modifié.
 *
 * Choix volontairement minimaux, sans libdrm :
 *   - premier connecteur CONNECTÉ, son mode « préféré » (sinon le premier) ;
 *   - encodeur courant du connecteur (sinon le premier compatible), CRTC associé ;
 *   - UN tampon « dumb » XRGB8888 32 bpp, ADDFB2, projeté une fois, SETCRTC ;
 *   - présentation : DIRTYFB (ignoré si le pilote ne le gère pas) — aucune
 *     bascule de page ni atomique au premier démarrage ;
 *   - aucun accès au GPU, aucune écriture hors du tampon projeté.
 * Les tailles (pas, taille du tampon) sont vérifiées avant projection. */
#ifndef SAT_HAL_DRM_H
#define SAT_HAL_DRM_H
#include "sat_hal.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int fd;
    uint32_t conn_id, crtc_id, fb_id, handle;
    uint32_t width, height, pitch;
    uint64_t size;
    void *map;
} SatDrm;

/* Ouvre path (doit commencer par /dev/dri/card), règle le mode et remplit fb.
 * rotation : 0/90/180/270 (appliquée par sat_fb_blit). 0 ou -1 (errno). */
int sat_drm_open(const char *path, int rotation, SatDrm *d, SatFb *fb);
/* Signale la zone modifiée (tout l'écran). 0, ou -1 si le pilote refuse
 * autrement que par « non pris en charge ». */
int sat_drm_present(SatDrm *d);
/* Libère tampon, projection et descripteur ; le CRTC qui l'affichait s'éteint. */
void sat_drm_close(SatDrm *d);
#endif
