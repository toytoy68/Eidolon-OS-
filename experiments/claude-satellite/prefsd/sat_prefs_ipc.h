/* sat_prefs_ipc.h — canal interface ↔ sat-prefsd (Claude, 27/12/2026).
 *
 * Contrat (GPT, PR #12, commentaire 8107257167) :
 *  - UN seul écrivain : sat-prefsd ; l'interface ne fait JAMAIS d'E/S disque ni de fsync ;
 *  - le travailleur revalide le record EPPF complet (décodage de GPT), il ne fait pas
 *    confiance à l'encodeur de l'interface ;
 *  - acquittement associé au numéro EXACT de la requête ; un ACK ancien n'efface pas
 *    prefs_dirty si l'interface a changé depuis (vérifié côté client) ;
 *  - version inconnue (magic/longueur/CRC valides) ≠ corruption ; fichier laissé intact ;
 *  - au plus N écritures EFFECTIVES par fenêtre glissante (10 / 60 min, monotone),
 *    réécriture à valeur égale gratuite ; demandes coalescées (la dernière gagne) ;
 *    quota en RAM, remis à zéro au redémarrage (limite documentée).
 * Deux tubes hérités : fd 3 interface → travailleur, fd 4 travailleur → interface.
 * Enregistrements de taille FIXE 80 octets (≤ PIPE_BUF : écritures atomiques) :
 *   [0] type  [1] état  [2..3] 0  [4..7] numéro (gros-boutiste)  [8..71] record EPPF
 *   [72] écritures dans la fenêtre  [73..75] 0  [76..79] ms avant la prochaine place */
#ifndef SAT_PREFS_IPC_H
#define SAT_PREFS_IPC_H
#include <stdint.h>
#include <string.h>

#define SP_REC 80
#define SP_EPPF 64
enum { SP_SAVE = 0x21, SP_RESP = 0x22, SP_INIT = 0x23 };
enum {
    SP_OK_SAVED = 1, SP_OK_UNCHANGED = 2, SP_PENDING_QUOTA = 3, SP_SUPERSEDED = 4,
    SP_E_INVALID = 5, SP_E_IO = 6, SP_E_VERSION = 7, SP_E_CORRUPT = 8, SP_E_UNSAFE = 9,
    SP_E_UNCERTAIN = 10, SP_E_STALE = 11,
    SP_INIT_ABSENT = 12, SP_INIT_LOADED = 13
};
#define SP_FD_IN 3
#define SP_FD_OUT 4

static inline void sp_pack(uint8_t r[SP_REC], uint8_t type, uint8_t state, uint32_t seq,
                           const uint8_t *eppf, uint8_t used, uint32_t wait_ms) {
    memset(r, 0, SP_REC);
    r[0] = type; r[1] = state;
    r[4] = (uint8_t)(seq >> 24); r[5] = (uint8_t)(seq >> 16); r[6] = (uint8_t)(seq >> 8); r[7] = (uint8_t)seq;
    if (eppf) memcpy(r + 8, eppf, SP_EPPF);
    r[72] = used;
    r[76] = (uint8_t)(wait_ms >> 24); r[77] = (uint8_t)(wait_ms >> 16); r[78] = (uint8_t)(wait_ms >> 8); r[79] = (uint8_t)wait_ms;
}
static inline uint32_t sp_seq(const uint8_t r[SP_REC]) {
    return (uint32_t)r[4] << 24 | (uint32_t)r[5] << 16 | (uint32_t)r[6] << 8 | r[7];
}
static inline uint32_t sp_wait(const uint8_t r[SP_REC]) {
    return (uint32_t)r[76] << 24 | (uint32_t)r[77] << 16 | (uint32_t)r[78] << 8 | r[79];
}
/* octets réservés nuls */
static inline int sp_reserved_ok(const uint8_t r[SP_REC]) {
    return !r[2] && !r[3] && !r[73] && !r[74] && !r[75];
}
static inline const char *sp_state_name(int s) {
    switch (s) {
    case SP_OK_SAVED: return "enregistré"; case SP_OK_UNCHANGED: return "inchangé";
    case SP_PENDING_QUOTA: return "en attente (quota)"; case SP_SUPERSEDED: return "remplacé par une demande plus récente";
    case SP_E_INVALID: return "record refusé"; case SP_E_IO: return "erreur d'écriture";
    case SP_E_VERSION: return "préférences d'une autre version"; case SP_E_CORRUPT: return "fichier corrompu";
    case SP_E_UNSAFE: return "fichier ou dossier non sûr"; case SP_E_UNCERTAIN: return "durabilité non confirmée";
    case SP_E_STALE: return "fichier modifié par un autre";
    case SP_INIT_ABSENT: return "aucun fichier"; case SP_INIT_LOADED: return "chargé";
    }
    return "?";
}
#endif
