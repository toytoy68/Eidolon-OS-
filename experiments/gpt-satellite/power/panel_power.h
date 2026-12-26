#ifndef EIDOLON_PANEL_POWER_H
#define EIDOLON_PANEL_POWER_H
#include "../ui/panel.h"

/* Local screen policy only. No system suspend, network, sysfs or storage IO.
 * One owner: the display/input loop. All timestamps monotonic milliseconds.
 * Never call wake/touch on behalf of network traffic. */
typedef enum { PANEL_POWER_ACTIVE, PANEL_POWER_DIM, PANEL_POWER_OFF } PanelPowerPhase;
typedef struct {
    unsigned active_pct, dim_pct; /* 1..100, dim <= active; zero reserved for OFF */
    uint32_t dim_ms, off_ms;       /* zero disables that transition */
} PanelPowerPrefs;
typedef struct {
    PanelPowerPrefs rooms[ROOM_COUNT];
    PanelPowerPhase phase;
    uint64_t last_ms, activity_ms;
    int forced_off, await_frame, blocked, forwarding, fault;
    uint64_t frame_generation; /* invalidates a render/flip from before a wake */
} PanelPower;

/* Start with light requested OFF until a fresh frame has been presented.
 * all_released is true only when the input HAL has proof, not a guess.
 * Defaults per room are local policy, editable via set_prefs. */
int panel_power_init(PanelPower *p, PanelState *ui, uint64_t now, int all_released);
int panel_power_set_prefs(PanelPower *p, PanelState *ui, int room, PanelPowerPrefs prefs, uint64_t now);
int panel_power_tick(PanelPower *p, PanelState *ui, uint64_t now);
/* Same gesture contract as panel_pointer; UP means ALL contacts released.
 * First contact waking DIM/OFF is swallowed, including MOVE/UP; CANCEL
 * or lost input always quarantines until a proven UP. */
int panel_power_pointer(PanelPower *p, PanelState *ui, int w, int h,
                        int x, int y, PanelPointerEvent event, uint64_t now);
/* Explicit local-only operations, e.g. physical button or settings action.
 * A local wake is not a pointer release. */
int panel_power_sleep(PanelPower *p, PanelState *ui, uint64_t now);
int panel_power_wake_local(PanelPower *p, PanelState *ui, uint64_t now);
/* Record generation when drawing. Only a genuinely presented frame (after
 * framebuffer blit/pan or matching KMS flip completion) of the current
 * generation permits light after OFF. A stale completion is ignored (0).
 * Return 1 if accepted, -1 if invalid time/fault. */
uint64_t panel_power_frame_token(const PanelPower *p);
int panel_power_frame_presented(PanelPower *p, PanelState *ui, uint64_t generation, uint64_t now);
/* Requested brightness, not proof of actual light. 0 also while awaiting
 * a fresh presented frame following screen wake. */
unsigned panel_power_brightness(const PanelPower *p, const PanelState *ui);
/* Suggested rendering interval; 0 means no new rendering. Continue tick,
 * input handling, network handling and servicing outstanding flips. */
unsigned panel_power_frame_interval(const PanelPower *p);
#endif
