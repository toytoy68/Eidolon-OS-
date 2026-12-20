#include "../ui/panel.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check_size(int w,int h){
    int stride=w+3;size_t n=(size_t)stride*h;uint16_t*buf=malloc((n+2)*sizeof *buf);assert(buf);
    for(size_t i=0;i<n+2;i++)buf[i]=0x1234;
    PanelState s;panel_init(&s,1);PanelSurface surf={buf+1,w,h,stride};
    assert(panel_draw(&s,surf)==0 && !s.has_snapshot);
    assert(panel_snapshot(&s,100,200,30,1)==-1);
    panel_connect(&s,1);assert(panel_snapshot(&s,1440,350,68,0)==0);
    uint16_t*copy=malloc(n*sizeof *copy);assert(copy);
    assert(panel_draw(&s,surf)==0);memcpy(copy,surf.pixels,n*sizeof *copy);
    panel_tick(&s,180);assert(panel_draw(&s,surf)==0);assert(memcmp(copy,surf.pixels,n*sizeof *copy)!=0);
    panel_tick(&s,11000);assert(panel_draw(&s,surf)==0);assert(memcmp(copy,surf.pixels,n*sizeof *copy)!=0);
    PanelRect nr=panel_nav_rect(w,h,1);
    panel_pointer(&s,w,h,nr.x+1,nr.y+1,1);assert(s.page==PANEL_VOICE);
    panel_pointer(&s,w,h,0,0,0);
    PanelRect r=panel_ptt_rect(w,h);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(s.pressing);
    panel_pointer(&s,w,h,-1,-1,0);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);panel_tick(&s,26000);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);panel_connect(&s,0);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(!s.pressing);
    assert(s.has_snapshot);panel_connect(&s,1);assert(!s.has_snapshot);s.voice_capable=0;panel_pointer(&s,w,h,r.x+1,r.y+1,1);assert(!s.pressing);
    assert(panel_snapshot(&s,1,2,101,0)==-1);assert(s.battery_pct==68);
    for(int i=0;i<4;i++){s.page=(PanelPage)i;assert(!panel_draw(&s,surf));}
    assert(buf[0]==0x1234&&buf[n+1]==0x1234);
    for(int y=0;y<h;y++)for(int x=w;x<stride;x++)assert(surf.pixels[(size_t)y*stride+x]==0x1234);
    assert(panel_draw(&s,(PanelSurface){buf,799,h,stride})==-1);
    free(copy);free(buf);
}
int main(void){check_size(800,480);check_size(1280,800);puts("panel: deux resolutions, rendu, bornes, veille et PTT OK");}
