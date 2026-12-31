#ifndef EIDOLON_PANEL_H
#define EIDOLON_PANEL_H
#include <stddef.h>
#include <stdint.h>

typedef enum { PANEL_HOME, PANEL_VOICE, PANEL_MEDIA, PANEL_STATUS, PANEL_WELCOME, PANEL_CUSTOMIZE, PANEL_CHAT, PANEL_VISUAL, PANEL_SCREEN_SETTINGS } PanelPage;
typedef struct { int x,y,w,h; } PanelRect;
typedef enum { PANEL_DOWN, PANEL_MOVE, PANEL_UP, PANEL_CANCEL } PanelPointerEvent;
typedef enum { ROOM_SALON, ROOM_CUISINE, ROOM_CHAMBRE, ROOM_BUREAU, ROOM_COUNT } PanelRoom;
/* The UI owns local settings; display HAL only consumes them. No network
 * or file IO in the renderer. Delay 0 disables the transition. */
typedef struct {
    unsigned active_pct, dim_pct;
    uint32_t dim_ms, off_ms;
} PanelPowerPrefs;
typedef enum {
    PREFS_RAM, PREFS_PENDING, PREFS_SAVED, PREFS_ERROR,
    PREFS_SAVING, PREFS_QUOTA, PREFS_VERSION, PREFS_CORRUPT,
    PREFS_UNSAFE, PREFS_UNCERTAIN, PREFS_STALE, PREFS_UNAVAILABLE,
    PREFS_INVALID, PREFS_STATUS_COUNT
} PanelPrefsStatus;
typedef enum { SCREEN_ACTIVE_LEVEL, SCREEN_DIM_LEVEL, SCREEN_DIM_DELAY, SCREEN_OFF_DELAY, SCREEN_CONTROL_COUNT } PanelScreenControl;
typedef enum { W_SOLAR, W_HOUSE, W_BATTERY, W_ALERTS, W_TEMP, W_HUMIDITY, W_MEDIA, W_REMINDERS, W_COUNT } PanelWidget;
/* Chat uses fixed RAM only. UTF-8 byte limits (not codepoint counts). */
#define PANEL_CHAT_PROMPT 512u
#define PANEL_CHAT_REPLY 2048u
#define PANEL_IMAGE_WIDTH 320u
#define PANEL_IMAGE_HEIGHT 240u
#define PANEL_IMAGE_PIXELS (PANEL_IMAGE_WIDTH*PANEL_IMAGE_HEIGHT)
#define PANEL_GRAPH_POINTS 12u
/* chat_visual: 1 legacy power pair, 2 chart, 3 complete image. */
#define PANEL_IMG_RAW 1u
#define PANEL_IMG_RLE 2u
typedef enum { CHAT_IDLE, CHAT_BUSY, CHAT_DONE, CHAT_FAILED, CHAT_STOPPED } PanelChatPhase;
typedef struct { int year,month,day,hour,minute,second; } PanelClock;
/* Terminal battery: local hardware only, not the house snapshot or preferences.
 * -1 is unavailable, including stale samples. */
typedef enum { PANEL_CHARGE_UNKNOWN, PANEL_CHARGE_DISCHARGING, PANEL_CHARGE_CHARGING,
               PANEL_CHARGE_FULL, PANEL_CHARGE_NOT_CHARGING } PanelChargeState;
typedef struct { int percent; PanelChargeState charge; } PanelLocalBattery;
#define PANEL_BATTERY_MAX_AGE_MS 90000u
typedef struct {
    uint16_t *pixels;
    int width, height, stride; /* pixels, not bytes */
} PanelSurface;
typedef struct {
    PanelPage page;
    int connected, has_snapshot, voice_capable, pressing;
    int solar_w, house_w, battery_pct, alerts;
    PanelLocalBattery local_battery;
    uint64_t local_battery_ms;
    uint64_t snapshot_ms, now_ms, press_deadline_ms;
    uint64_t ptt_generation; /* advances ONLY on fresh accepted local PTT DOWN */
    PanelRoom room;
    unsigned widgets[ROOM_COUNT]; /* local preferences in RAM */
    unsigned pet_rooms; /* one local opt-in bit per room; no network control */
    PanelPowerPrefs screen[ROOM_COUNT];
    PanelPrefsStatus prefs_status;
    int prefs_dirty, prefs_save_requested; /* local-only persistence request */
    uint64_t pet_greet_until, pet_alert_until, pet_pause_ms;
    int pet_greet_x,pet_greet_mirror;
    PanelPage pet_greet_page;
    PanelClock clock;
    uint64_t clock_ms;
    int clock_valid, pointer_down;
    /* Local tap candidate: no effect until all contacts are released. */
    PanelRect tap_rect;
    int tap_action, tap_arg, tap_width, tap_height;
    PanelPage tap_page;
    PanelRoom tap_room;
    int tap_keyboard, tap_layer;
    int room_has[ROOM_COUNT], temp_tenths[ROOM_COUNT], humidity[ROOM_COUNT];
    uint64_t room_ms[ROOM_COUNT];
    int chat_capable, chat_keyboard, chat_layer, chat_send_armed, chat_cancel;
    PanelChatPhase chat_phase;
    unsigned chat_scroll;
    int chat_visual, chat_solar, chat_house;
    unsigned graph_style,graph_unit,graph_count,graph_start,graph_step;
    int graph_values[PANEL_GRAPH_POINTS];
    /* Optional caller-owned image arena; never allocated by panel_init. */
    uint16_t *image_pixels;
    size_t image_capacity,image_received;
    unsigned image_width,image_height,image_encoding;
    uint32_t image_crc,image_expected_crc;
    int image_loading;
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
/* Attach before sat_client_init, while offline; keep arena alive until panel
 * is destroyed. NULL/0 disables extended visuals; no heap or disk. */
int panel_visual_attach(PanelState *s,uint16_t *pixels,size_t capacity);
int panel_chat_graph(PanelState *s,unsigned style,unsigned unit,unsigned count,
                     unsigned start,unsigned step,const int *values);
int panel_chat_image_begin(PanelState *s,unsigned w,unsigned h,unsigned encoding,uint32_t crc);
int panel_chat_image_chunk(PanelState *s,uint32_t offset,const uint8_t *bytes,size_t n);
int panel_chat_image_end(PanelState *s);
PanelRect panel_visual_rect(int w,int h);
PanelRect panel_visual_back_rect(int w,int h);
void panel_chat_finish(PanelState *s);
PanelRect panel_chat_rect(int w,int h);
PanelRect panel_chat_key_rect(int w,int h,int index);
PanelRect panel_chat_send_rect(int w,int h,int keyboard);
PanelRect panel_chat_keyboard_rect(int w,int h,int keyboard);
int panel_set_room(PanelState *s, int room);
int panel_set_widgets(PanelState *s, int room, unsigned mask);
/* Local mascot preference, independent of the four-widget limit. */
int panel_set_pet(PanelState *s, int room, int enabled);
int panel_screen_prefs_valid(PanelPowerPrefs prefs);
int panel_set_screen(PanelState *s, int room, PanelPowerPrefs prefs);
/* Store/host consumes this request after local editing, never from network.
 * Without a permitted store the settings remain in RAM. */
void panel_request_prefs_save(PanelState *s);
/* Block further writes after a permanent refusal; local edits still work. */
int panel_prefs_can_save(const PanelState *s);
const char *panel_prefs_status_text(PanelPrefsStatus status);
PanelRect panel_screen_settings_rect(int w,int h);
PanelRect panel_screen_back_rect(int w,int h);
PanelRect panel_screen_adjust_rect(int w,int h,int control,int increment);
PanelRect panel_screen_always_rect(int w,int h);
PanelRect panel_screen_save_rect(int w,int h);
PanelRect panel_pet_toggle_rect(int w,int h);
/* Current visible sprite bounds for future damage tracking; empty when hidden. */
PanelRect panel_pet_rect(const PanelState *s,int w,int h);
int panel_set_clock(PanelState *s, PanelClock value);
int panel_clock_read(const PanelState *s, PanelClock *out);
int panel_room_snapshot(PanelState *s,int room,int temp_tenths,int humidity);
PanelRect panel_edit_rect(int w,int h);
PanelRect panel_room_rect(int w,int h,int room);
PanelRect panel_widget_rect(int w,int h,int widget);
/* Adapter publishes a locally acquired sample after the current monotonic
 * tick. Invalid or unavailable data clear the indicator, never reuse house %. */
int panel_set_local_battery(PanelState *s,PanelLocalBattery sample);
PanelLocalBattery panel_local_battery(const PanelState *s);
PanelRect panel_local_battery_rect(int w,int h);
void panel_init(PanelState *s, int voice_capable);
void panel_connect(PanelState *s, int connected);
int panel_snapshot(PanelState *s, int solar_w, int house_w, int battery_pct, int alerts);
void panel_tick(PanelState *s, uint64_t now_ms);
/* Adapter emits one DOWN per physical gesture, zero or more MOVE, and UP
 * when ALL contacts are released. CANCEL stops and blocks until a fresh UP.
 * Ordinary controls commit only on UP after a valid DOWN; MOVE outside
 * the original target, CANCEL, duplicate DOWN and invalid time disarm them.
 * PTT alone starts immediately on DOWN. Coordinates are logical framebuffer
 * pixels; UP/CANCEL ignore x/y (UP still requires matching layout dimensions).
 * now_ms: current monotonic milliseconds sampled at dispatch, same as tick. */
void panel_pointer(PanelState *s, int w, int h, int x, int y, PanelPointerEvent event, uint64_t now_ms);
/* Stop the simulated PTT without releasing the physical contact latch. */
void panel_cancel(PanelState *s);
int panel_draw(const PanelState *s, PanelSurface surf);
PanelRect panel_ptt_rect(int w, int h);
PanelRect panel_nav_rect(int w, int h, int i);
#endif
