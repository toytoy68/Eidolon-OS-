#ifndef EIDOLON_SAT_NET_H
#define EIDOLON_SAT_NET_H
/* Native transport-independent EDL1 protocol. No sockets, heap, TLS or JSON. */
#include "../ui/panel.h"
#define SAT_HEADER 12u
#define SAT_PAYLOAD 48u
#define SAT_WIRE (SAT_HEADER+SAT_PAYLOAD)
#define SAT_CAP_DISPLAY 1u
#define SAT_CAP_VOICE 2u
#define SAT_CAP_CHAT 4u
#define SAT_CAP_VISUAL 8u
#define SAT_CHAT_POLL_MS 250u
#define SAT_CHAT_LIMIT_MS 120000u
#define SAT_REQUEST_MS 2000u
#define SAT_SNAPSHOT_MS 2000u
#define SAT_CLOCK_MS 60000u
#define SAT_PING_MS 1000u
typedef enum {
    SAT_HELLO=1,SAT_WELCOME=2,SAT_SNAP_GET=3,SAT_SNAPSHOT=4,
    SAT_CLOCK_GET=5,SAT_CLOCK=6,SAT_PING=7,SAT_PONG=8,
    SAT_VOICE_BEGIN=9,SAT_VOICE_END=10,SAT_VOICE_ACK=11,
    SAT_CHAT_BEGIN=12,SAT_CHAT_WRITE=13,SAT_CHAT_SEND=14,SAT_CHAT_POLL=15,SAT_CHAT_ACK=16,SAT_CHAT_CHUNK=17
} SatType;
typedef struct { uint8_t type; uint32_t seq; uint16_t len; uint8_t data[SAT_PAYLOAD]; } SatFrame;
/* header returns total expected bytes, or 0 on invalid magic/type/size/seq. */
size_t sat_wire_size(const uint8_t hdr[SAT_HEADER]);
size_t sat_encode(const SatFrame *f,uint8_t out[SAT_WIRE]);
int sat_decode(const uint8_t *wire,size_t n,SatFrame *out);
typedef struct {
    PanelState *panel;
    unsigned caps;
    int started,ready,voice_active,end_due,have_snapshot,have_clock;
    uint8_t pending;
    uint32_t seq;
    uint64_t deadline,last_io,snapshot_ms,clock_ms;
    uint64_t voice_generation; /* request/ACK bound to local PTT gesture */
    int utc_offset_minutes;
    unsigned chat_stage;size_t chat_sent,chat_part;
    uint64_t chat_next_ms,chat_deadline;
} SatClient;
typedef struct { uint64_t next_ms; unsigned failures; } SatRetry;
/* Owner schedules reconnects with capped exponential backoff; reset only
 * after valid snapshot + clock, not merely a TCP connection. */
void sat_retry_failed(SatRetry*r,uint64_t now_ms);
void sat_retry_healthy(SatRetry*r);
void sat_client_init(SatClient *c,PanelState *panel);
/* ONLY after transport mutually authenticated; no remote identity comes from EDL1. */
void sat_client_start(SatClient *c,uint64_t now_ms);
void sat_client_close(SatClient *c);
/* Call immediately after each UI event and regularly even when no render.
 * -1: transport MUST be closed, 0: valid. No network action arms panel.pressing. */
int sat_client_check(SatClient *c,uint64_t now_ms);
/* -1 close transport, 0 no request, 1 exactly one request (deadline includes send). */
int sat_client_next(SatClient *c,uint64_t now_ms,SatFrame *out);
/* Exact response to outstanding request, -1 requires transport close. */
int sat_client_accept(SatClient *c,uint64_t now_ms,const SatFrame *f);
#endif
