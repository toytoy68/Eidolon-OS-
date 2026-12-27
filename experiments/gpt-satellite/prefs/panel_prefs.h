#ifndef EIDOLON_PANEL_PREFS_H
#define EIDOLON_PANEL_PREFS_H
#include "../ui/panel.h"

/* Fixed versioned, endian-independent record. Only non-sensitive local
 * choices; no chat, clocks, credentials, network state, images or gestures. */
#define PANEL_PREFS_BYTES 64u
int panel_prefs_encode(const PanelState *ui,uint8_t out[PANEL_PREFS_BYTES]);
/* All-or-nothing validation (magic/version/ranges/reserved/CRC).
 * Load only into a freshly initialized UI before starting input/network. */
int panel_prefs_decode(PanelState *ui,const uint8_t *bytes,size_t n);

/* Local worker status codes, synchronized with Claude's sat_prefs_ipc.h.
 * The transport validates framing and owns the in-flight sequence/snapshot.
 * No disk, network, time, or microphone access in these helpers. */
typedef enum {
    PP_SAVED=1, PP_UNCHANGED, PP_QUOTA, PP_SUPERSEDED, PP_INVALID, PP_IO,
    PP_VERSION, PP_CORRUPT, PP_UNSAFE, PP_UNCERTAIN, PP_STALE,
    PP_ABSENT, PP_LOADED
} PanelPrefsWorkerCode;
/* Startup only. LOADED requires a valid EPPF record. Returns 0 accepted
 * (including explicit refusal), -1 invalid protocol/record. */
int panel_prefs_worker_init(PanelState *ui,unsigned code,const uint8_t *record,size_t n);
/* Called only after an entire local SAVE record was sent successfully. */
void panel_prefs_worker_sent(PanelState *ui);
/* Returns 0 for an old/unexpected sequence, 1 for accepted response, -1
 * for protocol error. An ACK commits ONLY the exact matching snapshot.
 * A quota notification does not finish the in-flight request. */
int panel_prefs_worker_response(PanelState *ui,unsigned code,uint32_t seq,
                                uint32_t sent_seq,int in_flight,
                                const uint8_t sent[PANEL_PREFS_BYTES]);
void panel_prefs_worker_dead(PanelState *ui);
#define PANEL_PREFS_FILE "panel-prefs.bin"
#define PANEL_PREFS_TEMP "panel-prefs.tmp"
typedef struct {
    int fd,opened,have_saved,uncertain;
    uint8_t saved[PANEL_PREFS_BYTES];
} PanelPrefsStore;
/* Optional Linux file store. Zero initialize. Caller explicitly supplies a
 * dedicated private 0700 directory on an approved data filesystem. No mkdir,
 * no default path, no write at open. Lock is advisory, sole writer required.
 * 1 loaded, 0 absent, -1 failure (UI stays at defaults/RAM; file untouched).
 * Unknown version or corrupt/unsafe record refuses writes until recovery. */
int panel_prefs_store_open(PanelPrefsStore *store,PanelState *ui,const char *directory);
/* Save only a pending local UI request, after all contacts released and no
 * PTT/chat submission or in-flight chat. Return 1 saved/unchanged, 0 idle or
 * deferred, -1 failure. Uses blocking file IO/fsync; call from an explicitly
 * authorized persistence context, not a time-critical network callback. */
int panel_prefs_store_service(PanelPrefsStore *store,PanelState *ui);
void panel_prefs_store_close(PanelPrefsStore *store);
#endif
