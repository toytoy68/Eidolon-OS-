/* sat_prefs_client.h — côté interface du canal sat-prefsd (Claude, 27/12/2026).
 * L'interface reste l'UNIQUE propriétaire de PanelState ; elle n'envoie qu'un
 * record EPPF déjà encodé (codec de GPT) et ne fait aucune E/S disque. */
#ifndef SAT_PREFS_CLIENT_H
#define SAT_PREFS_CLIENT_H
#include "panel.h"
#include <stdint.h>
#include <sys/types.h>

typedef struct {
    pid_t pid; int wfd, rfd, alive, configured;
    uint32_t seq, sent_seq; int in_flight;
    uint8_t sent[64];
    int last_state; unsigned acks, stale_acks, quota_waits;
} SatPrefs;

/* Lance le travailleur (worker, dir absolus) et attend son état initial au plus
 * wait_ms. À appeler AVANT l'entrée tactile et le réseau : si un record est chargé,
 * il est décodé dans ui (codec de GPT). 0 ok (chargé ou absent), -1 sinon (ui reste
 * aux valeurs par défaut, prefs_status = PREFS_ERROR, aucune écriture possible). */
int sat_prefs_start(SatPrefs *p, PanelState *ui, const char *worker, const char *dir, unsigned wait_ms);
/* Descripteur à surveiller (POLLIN), -1 si arrêté. */
int sat_prefs_fd(const SatPrefs *p);
/* Après les événements locaux : envoie la demande de sauvegarde en attente (une
 * seule en vol, coalescée), traite les acquittements. Un ACK n'efface prefs_dirty
 * que s'il porte le numéro de la DERNIÈRE requête et que l'état courant s'encode
 * encore exactement comme le record envoyé. */
void sat_prefs_step(SatPrefs *p, PanelState *ui, short revents);
void sat_prefs_stop(SatPrefs *p);
#endif
