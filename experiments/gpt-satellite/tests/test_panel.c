#include "../ui/panel.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void tap(PanelState*s,int w,int h,PanelRect r){
    panel_pointer(s,w,h,r.x+r.w/2,r.y+r.h/2,1);panel_pointer(s,w,h,r.x+r.w/2,r.y+r.h/2,0);
}
static void check_clock(void){
    PanelState s;PanelClock c;panel_init(&s,1);
    assert(panel_clock_read(&s,&c)==-1);
    assert(panel_set_clock(&s,(PanelClock){2026,2,29,12,0,0})==-1);
    assert(panel_set_clock(&s,(PanelClock){2028,2,28,23,59,59})==0);
    panel_tick(&s,1000);assert(panel_clock_read(&s,&c)==0&&c.day==29&&c.month==2&&c.hour==0&&c.second==0);
    panel_tick(&s,999);assert(panel_clock_read(&s,&c)==0&&c.second==0);
    assert(panel_set_clock(&s,(PanelClock){2026,12,31,23,59,59})==0);
    panel_tick(&s,2000);assert(panel_clock_read(&s,&c)==0&&c.day==1&&c.month==1&&c.year==2027);
    panel_connect(&s,0);assert(panel_clock_read(&s,&c)==0); /* no network dependency */
    panel_tick(&s,172801000);assert(panel_clock_read(&s,&c)==-1);
}
static void check_size(int w,int h){
    int stride=w+3;size_t n=(size_t)stride*h;uint16_t*buf=malloc((n+2)*sizeof *buf);assert(buf);
    for(size_t i=0;i<n+2;i++)buf[i]=0x1234;
    PanelState s;panel_init(&s,1);PanelSurface surf={buf+1,w,h,stride};
    assert(s.page==PANEL_WELCOME);
    assert(panel_draw(&s,surf)==0 && !s.has_snapshot);
    assert(panel_snapshot(&s,100,200,30,1)==-1);
    panel_connect(&s,1);assert(panel_snapshot(&s,1440,350,68,0)==0);
    assert(panel_set_clock(&s,(PanelClock){2026,12,20,20,42,17})==0);
    assert(panel_room_snapshot(&s,ROOM_SALON,215,48)==0);
    assert(panel_room_snapshot(&s,ROOM_CHAMBRE,999,50)==-1);
    assert(!s.room_has[ROOM_CHAMBRE]);
    uint16_t*copy=malloc(n*sizeof *copy);assert(copy);
    assert(panel_draw(&s,surf)==0);memcpy(copy,surf.pixels,n*sizeof *copy);
    panel_tick(&s,1000);assert(panel_draw(&s,surf)==0);assert(memcmp(copy,surf.pixels,n*sizeof *copy)!=0);
    panel_tick(&s,11000);assert(panel_draw(&s,surf)==0);assert(memcmp(copy,surf.pixels,n*sizeof *copy)!=0);
    /* Real touch gestures: edit, switch room, reject fifth widget, toggle once despite repeated press. */
    unsigned salon=s.widgets[ROOM_SALON],bed=s.widgets[ROOM_CHAMBRE];
    tap(&s,w,h,panel_edit_rect(w,h));assert(s.page==PANEL_CUSTOMIZE);
    tap(&s,w,h,panel_widget_rect(w,h,W_BATTERY));assert(s.widgets[ROOM_SALON]==salon);
    tap(&s,w,h,panel_room_rect(w,h,ROOM_CHAMBRE));assert(s.room==ROOM_CHAMBRE);
    PanelRect widget=panel_widget_rect(w,h,W_ALERTS);
    panel_pointer(&s,w,h,widget.x+1,widget.y+1,1);
    panel_pointer(&s,w,h,widget.x+1,widget.y+1,1);
    assert(s.widgets[ROOM_CHAMBRE]==(bed^(1u<<W_ALERTS)));
    panel_pointer(&s,w,h,widget.x+1,widget.y+1,0);
    assert(s.widgets[ROOM_SALON]==salon);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,255)==-1&&panel_set_widgets(&s,-1,0)==-1);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,1u<<W_COUNT)==-1);
    assert(panel_set_room(&s,ROOM_COUNT)==-1);
    tap(&s,w,h,panel_edit_rect(w,h));assert(s.page==PANEL_WELCOME);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,0)==0&&panel_draw(&s,surf)==0);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,bed)==0);
    tap(&s,w,h,panel_nav_rect(w,h,PANEL_VOICE));assert(s.page==PANEL_VOICE);
    PanelRect r=panel_ptt_rect(w,h);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(s.pressing);
    panel_pointer(&s,w,h,-1,-1,0);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);panel_tick(&s,26000);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(!s.pressing); /* no restart on held pointer */
    panel_pointer(&s,w,h,r.x+1,r.y+1,0);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(s.pressing);panel_connect(&s,0);assert(!s.pressing);
    assert(s.has_snapshot&&s.room_has[ROOM_SALON]);
    panel_connect(&s,1);assert(!s.has_snapshot&&!s.room_has[ROOM_SALON]);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(!s.pressing); /* reconnect requires a new gesture */
    panel_pointer(&s,w,h,r.x+1,r.y+1,0);
    s.voice_capable=0;panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,0);
    assert(panel_snapshot(&s,1,2,101,0)==-1);assert(s.battery_pct==68);
    for(int i=0;i<6;i++){s.page=(PanelPage)i;assert(!panel_draw(&s,surf));}
    assert(buf[0]==0x1234&&buf[n+1]==0x1234);
    for(int y=0;y<h;y++)for(int x=w;x<stride;x++)assert(surf.pixels[(size_t)y*stride+x]==0x1234);
    assert(panel_draw(&s,(PanelSurface){buf,799,h,stride})==-1);
    free(copy);free(buf);
}
int main(void){check_clock();check_size(800,480);check_size(1280,800);puts("panel: deux resolutions, horloge civile, profils, widgets, bornes et PTT OK");}
