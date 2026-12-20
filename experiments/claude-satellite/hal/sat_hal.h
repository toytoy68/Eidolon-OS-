/* sat_hal.h — adaptateurs écran et tactile d'Eidolon Satellite (Claude, 20/12/2026).
 *
 * Séparation proposée dans la contre-revue de la PR #4 : le moteur d'interface
 * (GPT) dessine en RGB565 dans un tampon RAM ; ces adaptateurs portent tout ce
 * qui dépend du matériel :
 *   - sat_display : copie de rectangles du tampon RGB565 vers le framebuffer
 *     réel (16 ou 32 bpp, ordre des composantes quelconque, pas en OCTETS,
 *     rotation 0/90/180/270) ;
 *   - sat_input : flux evdev → gestes DOWN / MOVE / UP / CANCEL en coordonnées
 *     écran (protocoles single-touch, MT A, MT B ; calibration ; SYN_DROPPED ;
 *     second contact = CANCEL).
 * Le cœur (conversion, machine d'états) est pur C99, sans appel système, donc
 * testable sur l'hôte et sous QEMU ; l'accès aux nœuds /dev est isolé dans
 * sat_hal_linux.c.
 */
#ifndef SAT_HAL_H
#define SAT_HAL_H
#include <stdint.h>

typedef struct { int x, y, w, h; } SatRect;

/* ---------------- écran ---------------- */
typedef struct {
    uint8_t *mem;          /* mémoire du framebuffer (mmap) ou tampon de test */
    int xres, yres;        /* résolution VISIBLE du framebuffer */
    int line_length;       /* pas en OCTETS (FBIOGET_FSCREENINFO) */
    int bpp;               /* 16 ou 32 */
    int r_off, r_len, g_off, g_len, b_off, b_len; /* FBIOGET_VSCREENINFO */
    int rotation;          /* 0, 90, 180, 270 : rotation appliquée à l'image source */
} SatFb;

/* Dimensions de la surface logique (celle du moteur) pour ce framebuffer. */
void sat_fb_logical_size(const SatFb *fb, int *w, int *h);
/* 0 si le framebuffer est utilisable, -1 sinon (bpp, offsets, pas, tailles). */
int sat_fb_validate(const SatFb *fb);
/* Copie le rectangle r (coordonnées LOGIQUES) de src (RGB565, stride en pixels).
 * Le rectangle est rogné à la surface. Retourne 0, ou -1 si paramètres invalides. */
int sat_fb_blit(const SatFb *fb, const uint16_t *src, int src_w, int src_h, int src_stride, SatRect r);

/* ---------------- tactile ---------------- */
typedef enum { SAT_EV_DOWN = 1, SAT_EV_MOVE, SAT_EV_UP, SAT_EV_CANCEL } SatEvType;
typedef struct { SatEvType type; int x, y; uint64_t t_ms; } SatEvent;

typedef struct {
    int min_x, max_x, min_y, max_y; /* plages brutes (EVIOCGABS, absinfo 20 ou 24 octets) */
    int swap_xy, invert_x, invert_y;/* orientation du capteur par rapport à l'écran */
    int screen_w, screen_h;         /* surface logique cible */
    int pressure_min;               /* résistif : seuil ABS_PRESSURE (0 = ignoré) */
    int move_threshold;             /* déplacement minimal (px écran) pour émettre MOVE */
} SatCalib;

typedef struct {
    SatCalib c;
    /* état brut accumulé depuis le dernier SYN_REPORT */
    int raw_x, raw_y, have_pos;
    int btn_touch, pressure, have_pressure;
    int cur_slot, slot0_active, other_slots;   /* MT B : slot0_active, masque des autres */
    int mt_a_count, mt_a_frame, mt_a_seen;     /* MT A : contacts dans la trame */
    int dropped;                               /* SYN_DROPPED reçu, attendre SYN_REPORT */
    /* état émis */
    int down, cancelled, last_x, last_y;
    int need_up;                               /* CANCEL émis : un UP confirmera « tous levés » */
} SatInput;

int sat_input_init(SatInput *in, const SatCalib *c);
/* Consomme un événement evdev. Retourne 1 et remplit *out si un geste est
 * émis (uniquement sur SYN_REPORT ou SYN_DROPPED), 0 sinon.
 * Contrat (moteur GPT, daae6ed) : un DOWN par geste physique, des MOVE, puis
 * un UP quand TOUS les contacts sont levés. Après un CANCEL (second doigt,
 * SYN_DROPPED, reset), aucun DOWN n'est émis avant un UP confirmant que tout
 * est levé. */
int sat_input_feed(SatInput *in, uint16_t type, uint16_t code, int32_t value, uint64_t now_ms, SatEvent *out);
/* À appeler si le périphérique disparaît ou si l'écran se met en veille. */
int sat_input_reset(SatInput *in, uint64_t now_ms, SatEvent *out);

#endif
