#include "panel_power.h"
#include <string.h>

static int prefs_ok(PanelPowerPrefs a) {
    return a.active_pct>=1 && a.active_pct<=100 && a.dim_pct>=1 &&
           a.dim_pct<=a.active_pct && (!a.dim_ms || !a.off_ms || a.dim_ms<a.off_ms);
}
static int room_ok(const PanelState *ui) { return ui && (unsigned)ui->room<ROOM_COUNT; }
/* Cancel all three sensitive latches; only the HAL's actual UP can clear
 * pointer_down. Coordinates unused on CANCEL/UP. */
static void cancel(PanelPower *p,PanelState *ui,uint64_t now) {
    panel_pointer(ui,1280,800,0,0,PANEL_CANCEL,now);
    p->forwarding=0; p->blocked=1;
}
static int fail(PanelPower *p,PanelState *ui) {
    if(p){p->fault=1;p->forwarding=0;p->blocked=1;}
    if(ui) {
        /* Do not feed stale time back to the engine. */
        panel_pointer(ui,1280,800,0,0,PANEL_CANCEL,ui->now_ms);
    }
    return -1;
}
static int valid_time(PanelPower *p,PanelState *ui,uint64_t now) {
    if (!p||p->fault||!room_ok(ui)||now<p->last_ms||now<ui->now_ms)
        return fail(p,ui);
    p->last_ms=now; panel_tick(ui,now); return 0;
}
static int new_frame(PanelPower *p,PanelState *ui) {
    if (p->frame_generation==UINT64_MAX) return fail(p,ui);
    ++p->frame_generation; p->await_frame=1; return 0;
}
static int phase(PanelPower *p,PanelState *ui,PanelPowerPhase next,uint64_t now) {
    if(next==p->phase)return 0;
    PanelPowerPhase old=p->phase;
    if(p->forwarding||ui->pointer_down)cancel(p,ui,now);
    p->phase=next;
    /* Invalidate frames already in flight if switching off, and again
     * when waking. DIM remains visible and does not need a black interval. */
    if(next==PANEL_POWER_OFF || old==PANEL_POWER_OFF) return new_frame(p,ui);
    return 0;
}
int panel_power_init(PanelPower *p,PanelState *ui,uint64_t now,int all_released) {
    if (!p || !room_ok(ui)||now<ui->now_ms || (all_released!=0 && all_released!=1)) return -1;
    memset(p,0,sizeof *p);
    p->rooms[ROOM_SALON]=(PanelPowerPrefs){70,25,120000,600000};
    p->rooms[ROOM_CUISINE]=(PanelPowerPrefs){75,30,120000,600000};
    p->rooms[ROOM_CHAMBRE]=(PanelPowerPrefs){30,8,45000,120000};
    p->rooms[ROOM_BUREAU]=(PanelPowerPrefs){65,20,180000,900000};
    p->phase=PANEL_POWER_ACTIVE;p->last_ms=p->activity_ms=now;
    p->frame_generation=1;p->await_frame=1;
    panel_tick(ui,now);
    /* Clear any pre-existing PTT/send latch even if the caller switched
     * runtime after using another display. Only a proven release unlocks. */
    cancel(p,ui,now);
    if(all_released) {panel_pointer(ui,1280,800,0,0,PANEL_UP,now);p->blocked=0;}
    return 0;
}
int panel_power_tick(PanelPower *p,PanelState *ui,uint64_t now) {
    if(valid_time(p,ui,now))return -1;
    PanelPowerPrefs pref=p->rooms[ui->room];
    if(!prefs_ok(pref)||now<p->activity_ms)return fail(p,ui);
    uint64_t idle=now-p->activity_ms;
    PanelPowerPhase next=PANEL_POWER_ACTIVE;
    if(p->forced_off||(pref.off_ms&&idle>=pref.off_ms)) next=PANEL_POWER_OFF;
    else if(pref.dim_ms&&idle>=pref.dim_ms) next=PANEL_POWER_DIM;
    /* A profile setting or a clock/network update must never wake OFF/DIM.
     * Only explicit local input can reset activity and brighten it. */
    if(next<p->phase) next=p->phase;
    return phase(p,ui,next,now);
}
int panel_power_set_prefs(PanelPower *p,PanelState *ui,int room,PanelPowerPrefs prefs,uint64_t now) {
    if(!p||!room_ok(ui)||(unsigned)room>=ROOM_COUNT||!prefs_ok(prefs)) return -1;
    if(panel_power_tick(p,ui,now))return -1;
    p->rooms[room]=prefs;
    return panel_power_tick(p,ui,now);
}
int panel_power_sleep(PanelPower *p,PanelState *ui,uint64_t now) {
    if(panel_power_tick(p,ui,now))return -1;
    p->forced_off=1;
    return phase(p,ui,PANEL_POWER_OFF,now);
}
int panel_power_wake_local(PanelPower *p,PanelState *ui,uint64_t now) {
    if(panel_power_tick(p,ui,now))return -1;
    p->activity_ms=now;p->forced_off=0;
    return phase(p,ui,PANEL_POWER_ACTIVE,now);
}
int panel_power_pointer(PanelPower *p,PanelState *ui,int w,int h,int x,int y,PanelPointerEvent e,uint64_t now) {
    if(panel_power_tick(p,ui,now))return -1;
    if(!((w==800&&h==480)||(w==1280&&h==800)))return fail(p,ui);
    if(e==PANEL_CANCEL){cancel(p,ui,now);return 0;}
    if(e==PANEL_UP){
        if(p->forwarding && p->phase==PANEL_POWER_ACTIVE && !p->await_frame && !p->blocked) {
            panel_pointer(ui,w,h,x,y,PANEL_UP,now);p->activity_ms=now;
        }else{
            /* Never allow a quarantined UP to submit a chat draft. */
            cancel(p,ui,now);
            panel_pointer(ui,w,h,0,0,PANEL_UP,now);
        }
        p->forwarding=0;p->blocked=0;return 0;
    }
    if(e!=PANEL_DOWN&&e!=PANEL_MOVE)return fail(p,ui);
    if(p->blocked)return 0;
    int inside=x>=0&&y>=0&&x<w&&y<h;
    if(e==PANEL_MOVE){
        if(!p->forwarding){cancel(p,ui,now);return 0;}
        if(p->phase!=PANEL_POWER_ACTIVE||p->await_frame){cancel(p,ui,now);return 0;}
        panel_pointer(ui,w,h,x,y,PANEL_MOVE,now);
        if(inside)p->activity_ms=now;
        return 0;
    }
    /* DOWN: no synthetic/repeated DOWN and no out-of-screen wake. */
    if(p->forwarding||!inside){cancel(p,ui,now);return 0;}
    if(p->phase!=PANEL_POWER_ACTIVE||p->await_frame){
        cancel(p,ui,now);
        return panel_power_wake_local(p,ui,now);
    }
    p->activity_ms=now; p->forwarding=1;
    panel_pointer(ui,w,h,x,y,PANEL_DOWN,now);
    return 0;
}
uint64_t panel_power_frame_token(const PanelPower *p){return p&&!p->fault?p->frame_generation:0;}
int panel_power_frame_presented(PanelPower *p,PanelState *ui,uint64_t g,uint64_t now) {
    if(panel_power_tick(p,ui,now))return -1;
    if(p->phase==PANEL_POWER_OFF||!g||g!=p->frame_generation)return 0;
    p->await_frame=0;return 1;
}
unsigned panel_power_brightness(const PanelPower *p,const PanelState *ui) {
    if(!p||p->fault||!room_ok(ui)||p->phase==PANEL_POWER_OFF||p->await_frame)return 0;
    PanelPowerPrefs pref=p->rooms[ui->room];
    if(!prefs_ok(pref))return 0;
    return p->phase==PANEL_POWER_DIM?pref.dim_pct:pref.active_pct;
}
unsigned panel_power_frame_interval(const PanelPower *p) {
    if(!p||p->fault||p->phase==PANEL_POWER_OFF)return 0;
    if(p->await_frame)return 1;
    return p->phase==PANEL_POWER_DIM?1000:166;
}
