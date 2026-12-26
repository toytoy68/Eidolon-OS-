#ifndef EIDOLON_PANEL_AUDIO_H
#define EIDOLON_PANEL_AUDIO_H
#include "../net/sat_net.h"

/* Voice PCM v1: signed 16-bit little-endian mono, 16000 frames/s.
 * Fixed memory, no files, no codec, no automatic recording or replay. */
#define AUDIO_RATE 16000u
#define AUDIO_BLOCK 320u
#define AUDIO_BYTES (2u*AUDIO_BLOCK)
#define AUDIO_MIC_MAX (15u*AUDIO_RATE)
#define AUDIO_PLAY_MAX (60u*AUDIO_RATE)
#define AUDIO_LEASE_MS 100u
typedef enum { AUDIO_CAPTURE, AUDIO_PLAYBACK } AudioDirection;
/* Nonblocking worker-side adapter: start/stop, transfer <= 320 PCM frames.
 * xfer returns 0 (would block) or positive number of frames, -1 (fatal).
 * stop MUST drop (not drain) and close; it is called after a failed start too.
 * queued reports frames still queued for playback, -1 on failure. */
typedef struct {
    int (*start)(void *,AudioDirection);
    int (*xfer)(void *,AudioDirection,uint8_t *,unsigned);
    void (*stop)(void *,AudioDirection);
    int (*queued)(void *);
} PanelAudioOps;
/* Trusted LOCAL UI snapshot, not wire data. Owner uses one monotonic clock,
 * a nonzero increasing connection epoch and dispatches after EVERY event.
 * No server packet may create a snapshot or local playback authorization. */
typedef struct {
    uint64_t session,serial,grant,issued,deadline;
    unsigned held;
} AudioGate;
AudioGate panel_audio_gate(const PanelState *,const SatClient *,uint64_t session,uint64_t now);
typedef struct {
    const PanelAudioOps *ops;void *ctx;
    AudioGate gate;
    uint64_t last_ms,lease,armed,consumed,highest_session,play_token,last_token,play_until,finish_until;
    unsigned capture_frames,play_frames,volume;
    unsigned initialized,mic_enabled,play_enabled,capturing,playing,finishing,fault;
} PanelAudio;
/* Worker init defaults to both disabled unless explicitly enabled by caller.
 * Capture cannot begin before a baseline snapshot followed by a fresh PTT. */
int panel_audio_init(PanelAudio *,const PanelAudioOps *,void *,int mic_enable,int play_enable,unsigned volume);
int panel_audio_update(PanelAudio *,const AudioGate *,uint64_t now);
int panel_audio_tick(PanelAudio *,uint64_t now);
/* Read at most one frame block; zero buffer on no data/failure. Validate
 * again with freshly sampled clock and current gate BEFORE forwarding.
 * Owner drops the returned bytes if any release/session change intervened. */
int panel_audio_read(PanelAudio *,uint64_t now,uint8_t out[AUDIO_BYTES],uint64_t *session,uint64_t *serial);
int panel_audio_can_forward(PanelAudio *,uint64_t now,uint64_t session,uint64_t serial);
/* LOCAL only: grant a single response/token, bound to current TLS session.
 * The network can submit matching PCM, never invoke begin. No replay. */
int panel_audio_play_begin(PanelAudio *,uint64_t now,uint64_t session,uint64_t token);
int panel_audio_write(PanelAudio *,uint64_t now,uint64_t session,uint64_t token,const uint8_t *,unsigned frames);
int panel_audio_play_end(PanelAudio *,uint64_t now,uint64_t session,uint64_t token);
int panel_audio_set_mic(PanelAudio *,int enabled);
int panel_audio_set_volume(PanelAudio *,unsigned pct);
void panel_audio_stop(PanelAudio *);
#endif
