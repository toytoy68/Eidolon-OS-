#ifndef SAT_HAL_LINUX_H
#define SAT_HAL_LINUX_H
#include <stddef.h>
#include "sat_hal.h"
/* Ouvre /dev/fbN, lit sa géométrie et la projette en mémoire. Retourne fd ou -1. */
int sat_fbdev_open(const char *path, int rotation, SatFb *fb, size_t *map_len);
/* Ouvre /dev/input/eventN en lecture seule non bloquante et remplit les plages
 * brutes de *c (MT puis ABS_X/Y ; absinfo 24 puis 20 octets). Retourne fd ou -1. */
int sat_evdev_open(const char *path, SatCalib *c);
/* Lit les événements disponibles et produit au plus max gestes. Retourne leur
 * nombre, ou -1 (erreur, dont taille d'événement inattendue). */
int sat_evdev_read(int fd, SatInput *in, uint64_t now_ms, SatEvent *out, int max);
#endif
