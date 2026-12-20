#ifndef EIDOLON_PANEL_H
#define EIDOLON_PANEL_H
#include <stddef.h>
#include <stdint.h>

typedef enum { PANEL_HOME, PANEL_VOICE, PANEL_MEDIA, PANEL_STATUS, PANEL_WELCOME, PANEL_CUSTOMIZE, PANEL_CHAT } PanelPage;
typedef struct { int x,y,w,h; } PanelRect;
typedef enum { PANEL_DOWN, PANEL_MOVE, PANEL_UP, PANEL_CANCEL } PanelPointerEvent;
typedef enum { ROOM_SALON, ROOM_CUISINE, ROOM_CHAMBRE, ROOM_BUREAU, ROOM_COUNT } PanelRoom;
typedef enum { W_SOLAR, W_HOUSE, W_BATTERY, W_ALERTS, W_TEMP, W_HUMIDITY, W_MEDIA, W_REMINDERS, W_COUNT } PanelWidget;
/* Chat uses fixed RAM only. UTF-8 byte limits (not codepoint counts). */
#define PANEL_CHAT_PROMPT 512u
#define PANEL_CHAT_REPLY 2048u
typedef enum { CHAT_IDLE, CHAT_BUSY, CHAT_DONE, CHAT_FAILED, CHAT_STOPPED } PanelChatPhase;
typedef struct { int year,month,day,hour,minute,second; } PanelClock;
typedef struct {
    uint16_t *pixels;
    int width, height, stride; /* pixels, not bytes */
} PanelSurface;
typedef struct {
    PanelPage page;
    int connected, has_snapshot, voice_capable, pressing;
    int solar_w, house_w, battery_pct, alerts;
    uint64_t snapshot_ms, now_ms, press_deadline_ms;
    PanelRoom room;
    unsigned widgets[ROOM_COUNT]; /* local preferences in RAM */
    PanelClock clock;
    uint64_t clock_ms;
    int clock_valid, pointer_down;
    int room_has[ROOM_COUNT], temp_tenths[ROOM_COUNT], humidity[ROOM_COUNT];
    uint64_t room_ms[ROOM_COUNT];
    int chat_capable, chat_keyboard, chat_layer, chat_send_armed, chat_cancel;
    PanelChatPhase chat_phase;
    unsigned chat_scroll;
    int chat_visual, chat_solar, chat_house;
    size_t chat_draft_len, chat_question_len, chat_answer_len;
    char chat_draft[PANEL_CHAT_PROMPT+1], chat_question[PANEL_CHAT_PROMPT+1], chat_answer[PANEL_CHAT_REPLY+1];
} PanelState;

/* Set chat_capable only before starting a lab client; default is disabled.
 * UI is the sole owner. These helpers never perform IO. */
int panel_chat_text_valid(const uint8_t *bytes,size_t n);
int panel_chat_edit(PanelState *s,const char *utf8);
void panel_chat_backspace(PanelState *s);
int panel_chat_submit(PanelState *s);
int panel_chat_append(PanelState *s,const uint8_t *bytes,size_t n);
int panel_chat_visual(PanelState *s,int solar,int house);
void panel_chat_finish(PanelState *s);
PanelRect panel_chat_rect(int w,int h);
PanelRect panel_chat_key_rect(int w,int h,int index);
PanelRect panel_chat_send_rect(int w,int h,int keyboard);
PanelRect panel_chat_keyboard_rect(int w,int h,int keyboard);
int panel_set_room(PanelState *s, int room);
int panel_set_widgets(PanelState *s, int room, unsigned mask);
int panel_set_clock(PanelState *s, PanelClock value);
int panel_clock_read(const PanelState *s, PanelClock *out);
int panel_room_snapshot(PanelState *s,int room,int temp_tenths,int humidity);
PanelRect panel_edit_rect(int w,int h);
PanelRect panel_room_rect(int w,int h,int room);
PanelRect panel_widget_rect(int w,int h,int widget);
void panel_init(PanelState *s, int voice_capable);
void panel_connect(PanelState *s, int connected);
int panel_snapshot(PanelState *s, int solar_w, int house_w, int battery_pct, int alerts);
void panel_tick(PanelState *s, uint64_t now_ms);
/* Adapter emits one DOWN per physical gesture, zero or more MOVE, and UP
 * when ALL contacts are released. CANCEL stops and blocks until a fresh UP.
 * Coordinates are logical framebuffer pixels; UP/CANCEL ignore x/y.
 * now_ms: current monotonic milliseconds sampled at dispatch, same as tick. */
void panel_pointer(PanelState *s, int w, int h, int x, int y, PanelPointerEvent event, uint64_t now_ms);
/* Stop the simulated PTT without releasing the physical contact latch. */
void panel_cancel(PanelState *s);
int panel_draw(const PanelState *s, PanelSurface surf);
PanelRect panel_ptt_rect(int w, int h);
PanelRect panel_nav_rect(int w, int h, int i);
#endif
