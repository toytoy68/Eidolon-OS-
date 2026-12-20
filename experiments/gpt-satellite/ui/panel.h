#ifndef EIDOLON_PANEL_H
#define EIDOLON_PANEL_H
#include <stddef.h>
#include <stdint.h>

typedef enum { PANEL_HOME, PANEL_VOICE, PANEL_MEDIA, PANEL_STATUS } PanelPage;
typedef struct { int x,y,w,h; } PanelRect;
typedef struct {
    uint16_t *pixels;
    int width, height, stride; /* pixels, not bytes */
} PanelSurface;
typedef struct {
    PanelPage page;
    int connected, has_snapshot, voice_capable, pressing;
    int solar_w, house_w, battery_pct, alerts;
    uint64_t snapshot_ms, now_ms, press_deadline_ms;
} PanelState;

void panel_init(PanelState *s, int voice_capable);
void panel_connect(PanelState *s, int connected);
int panel_snapshot(PanelState *s, int solar_w, int house_w, int battery_pct, int alerts);
void panel_tick(PanelState *s, uint64_t now_ms);
void panel_pointer(PanelState *s, int w, int h, int x, int y, int down);
void panel_cancel(PanelState *s);
int panel_draw(const PanelState *s, PanelSurface surf);
PanelRect panel_ptt_rect(int w, int h);
PanelRect panel_nav_rect(int w, int h, int i);
#endif
