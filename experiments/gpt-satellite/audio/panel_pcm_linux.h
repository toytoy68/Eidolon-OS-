#ifndef EIDOLON_PANEL_PCM_LINUX_H
#define EIDOLON_PANEL_PCM_LINUX_H
#include "panel_audio.h"
/* Explicitly configured PCM nodes only, no automatic enumeration/open,
 * no mixer manipulation, no ALSA plugins, no dependency on libasound.
 * Each direction can be absent (NULL). Init does not open either device. */
typedef struct {
    char path[2][48];
    int fd[2];
    unsigned card[2],device[2];
} PanelPcmLinux;
int panel_pcm_linux_init(PanelPcmLinux *,const char *capture,const char *playback);
extern const PanelAudioOps panel_pcm_linux_ops;
#endif
