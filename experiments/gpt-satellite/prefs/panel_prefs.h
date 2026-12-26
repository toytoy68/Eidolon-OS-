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
