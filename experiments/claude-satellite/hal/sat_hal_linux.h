#ifndef SAT_HAL_LINUX_H
#define SAT_HAL_LINUX_H
#include <stddef.h>
#include "sat_hal.h"
/* Ouvre /dev/fbN, lit sa géométrie et la projette en mémoire (*map_base, *map_len
 * pour munmap). Retourne fd ou -1. */
int sat_fbdev_open(const char *path, int rotation, SatFb *fb, void **map_base, size_t *map_len);
/* Demande au pilote d'afficher la page déjà visible (FBIOPAN_DISPLAY, même
 * xoffset/yoffset) : nécessaire sur les pilotes qui ne relisent la mémoire qu'à
 * un « pan » (sprdfb, SM-T560 : sinon le logo du chargeur reste affiché). Ne
 * change jamais de page. Retourne 0 ou -1 (errno). */
int sat_fbdev_pan(int fd);
/* Libère la projection obtenue par sat_fbdev_open et ferme le descripteur. */
void sat_fbdev_close(int fd, void *map_base, size_t map_len);
/* Ouvre /dev/input/eventN en lecture seule non bloquante et remplit les plages
 * brutes de *c (MT puis ABS_X/Y ; absinfo 24 puis 20 octets). Retourne fd ou -1. */
int sat_evdev_open(const char *path, SatCalib *c);
/* Lit les événements disponibles et produit au plus max gestes. Les gestes en
 * surplus sont conservés dans in->q et remis à l'appel suivant (aucune perte).
 * Retourne leur nombre, ou -1 (erreur, dont taille d'événement inattendue). */
int sat_evdev_read(int fd, SatInput *in, uint64_t now_ms, SatEvent *out, int max);
/* Nombre de contacts posés selon le noyau (EVIOCGMTSLOTS, sinon EVIOCGKEY), -1 si inconnu.
 * À appeler à l'ouverture (sat_input_open_state) ; utilisé après SYN_DROPPED. */
int sat_evdev_contacts(int fd);
#endif
