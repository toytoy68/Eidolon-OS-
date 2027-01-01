/* sat_netui.h — supervision du travailleur réseau côté interface (Claude, 20/12/2026).
 *
 * L'interface possède PanelState ET SatClient (cœur EDL1 de GPT) ; ce module
 * lance le travailleur (fork + exec, tubes hérités), relaie les trames encodées
 * et le TUE au premier écart. Tout est non bloquant : aucune fonction ne fait
 * de wait bloquant, de lecture ou d'écriture bloquante, ni de crypto.
 *
 *   ARRÊT ─(délai SatRetry)→ LANCÉ ─(AUTH_OK)→ AUTHENTIFIÉ ─(écart)→ ARRÊT
 *                              └──────(délai d'auth., ERR, EOF)────────┘
 *
 * AUTH_OK n'appelle que sat_client_start : le panneau n'est « connecté »
 * qu'après WELCOME (sat_client_accept). Le réseau n'arme jamais l'appui.
 */
#ifndef SAT_NETUI_H
#define SAT_NETUI_H
#include "sat_net.h"
#include <sys/types.h>

typedef struct {
    const char *worker;                 /* chemin du travailleur (sat-netd) */
    const char *ip, *port, *name, *ca, *cert, *key, *pin;
    unsigned setup_ms;                  /* délai d'authentification imposé par l'interface */
} SatNetCfg;

enum { SATNET_OFF, SATNET_SPAWNED, SATNET_AUTH };
typedef struct {
    SatNetCfg cfg;
    PanelState *panel;
    SatClient client;
    SatRetry retry;
    int state, rfd, wfd;
    pid_t pid;
    uint16_t session;
    uint64_t auth_deadline, spawned_ms;
    pid_t zombies[16]; int nz;            /* pleine : aucun nouveau lancement */
    /* statistiques */
    unsigned spawns, auths, failures, reaped, welcomes;
    const char *last_reason;
} SatNet;

/* 0 ou -1 (SIGPIPE n'a pas pu être ignoré : refuser le mode réseau). Ignore
 * SIGPIPE pour TOUT le processus de l'interface : une écriture vers un
 * travailleur disparu doit donner EPIPE (→ échec propre), jamais tuer l'UI. */
int satnet_init(SatNet *n, PanelState *panel, const SatNetCfg *cfg);
/* descripteur à surveiller en POLLIN (ou -1) */
int satnet_fd(const SatNet *n);
/* délai maximal avant le prochain appel utile, en ms */
int satnet_timeout(const SatNet *n, uint64_t now);
/* à appeler à CHAQUE itération, après le traitement du tactile */
void satnet_step(SatNet *n, uint64_t now, short revents);
/* arrêt : SIGKILL + récolte (attente bornée seulement ici, en fin de programme) */
void satnet_shutdown(SatNet *n);
#endif
