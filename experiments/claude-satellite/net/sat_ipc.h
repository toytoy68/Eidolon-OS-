/* sat_ipc.h — canal privé interface ↔ travailleur réseau (Claude, 20/12/2026).
 *
 * Contrat (proposition GPT 7894091609) : l'interface est l'UNIQUE propriétaire
 * de PanelState et de SatClient ; le travailleur ne fait que le transport TLS.
 * Deux tubes hérités (fd 3 : interface → travailleur, fd 4 : travailleur →
 * interface), sans réseau local (pas d'AF_UNIX : CONFIG_NET non requis côté
 * IPC). Enregistrements de taille FIXE = 64 octets (≤ PIPE_BUF : écritures
 * atomiques), jamais de PanelState brut :
 *
 *   [0] type  [1] longueur utile  [2..3] session (gros-boutiste)  [4..63] données
 *
 *   travailleur → interface : AUTH_OK (len 0), RESP (trame EDL1 encodée,
 *                             12..60 octets), ERR (len 1, code)
 *   interface → travailleur : REQ (trame EDL1 encodée), une seule en vol
 */
#ifndef SAT_IPC_H
#define SAT_IPC_H
#include <stdint.h>
#include <string.h>

#define SAT_IPC_REC 64
#define SAT_IPC_DATA 60
enum { SAT_IPC_AUTH_OK = 1, SAT_IPC_RESP = 2, SAT_IPC_ERR = 3, SAT_IPC_REQ = 16 };
enum {   /* codes ERR du travailleur (code de sortie identique) */
    SAT_NETD_E_USAGE = 2, SAT_NETD_E_TIMEOUT = 3, SAT_NETD_E_CONNECT = 4, SAT_NETD_E_TIME = 5,
    SAT_NETD_E_TLS = 6, SAT_NETD_E_PEER = 7, SAT_NETD_E_IPC = 8, SAT_NETD_E_CRYPTO = 9
};
#define SAT_IPC_FD_IN 3    /* côté travailleur : lecture des requêtes */
#define SAT_IPC_FD_OUT 4   /* côté travailleur : écriture des réponses */

static inline void sat_ipc_pack(uint8_t r[SAT_IPC_REC], uint8_t type, uint16_t session,
                                const uint8_t *d, uint8_t len) {
    memset(r, 0, SAT_IPC_REC);
    r[0] = type; r[1] = len; r[2] = (uint8_t)(session >> 8); r[3] = (uint8_t)session;
    if (len) memcpy(r + 4, d, len);
}
static inline uint16_t sat_ipc_session(const uint8_t r[SAT_IPC_REC]) {
    return (uint16_t)((uint16_t)r[2] << 8 | r[3]);
}
/* remplissage non nul ou longueur hors bornes : enregistrement invalide */
static inline int sat_ipc_valid(const uint8_t r[SAT_IPC_REC]) {
    if (r[1] > SAT_IPC_DATA) return 0;
    for (int i = 4 + r[1]; i < SAT_IPC_REC; i++) if (r[i]) return 0;
    return 1;
}
#endif
