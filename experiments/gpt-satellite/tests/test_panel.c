#include "../ui/panel.h"
#include "../ui/glyph_lookup.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void tap(PanelState*s,int w,int h,PanelRect r){
    panel_pointer(s,w,h,r.x+r.w/2,r.y+r.h/2,PANEL_DOWN,s->now_ms);panel_pointer(s,w,h,r.x+r.w/2,r.y+r.h/2,PANEL_UP,s->now_ms);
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
static void check_clock_resync(void){
    PanelState s;PanelClock c;panel_init(&s,1);panel_connect(&s,1);s.page=PANEL_VOICE;
    panel_tick(&s,10000);
    assert(panel_set_clock(&s,(PanelClock){2026,3,29,1,59,59})==0);
    PanelRect r=panel_ptt_rect(800,480);
    panel_pointer(&s,800,480,r.x+1,r.y+1,PANEL_DOWN,10000);
    uint64_t deadline=s.press_deadline_ms;
    panel_tick(&s,11000);
    /* Civil time from trusted source changes (Europe/Paris DST fixture).
       PTT expiry must remain in the monotonic domain. */
    assert(panel_set_clock(&s,(PanelClock){2026,3,29,3,0,0})==0);
    assert(panel_clock_read(&s,&c)==0&&c.hour==3&&c.minute==0&&s.pressing&&s.press_deadline_ms==deadline);
    panel_tick(&s,12000);
    assert(panel_set_clock(&s,(PanelClock){2026,10,25,2,0,0})==0);
    assert(panel_clock_read(&s,&c)==0&&c.month==10&&c.hour==2&&s.pressing&&s.press_deadline_ms==deadline);
    assert(panel_set_clock(&s,(PanelClock){2026,10,25,24,0,0})==-1);
    assert(panel_clock_read(&s,&c)==0&&c.hour==2);
    panel_tick(&s,deadline);assert(!s.pressing);
}
static void check_glyphs(void){
    const unsigned char known[]={0xc3,0xa2,'A',0}; /* â */
    const unsigned char unknown[]={0xe2,0x98,0x83,0xf0,0x9f,0x98,0x80,'B',0};
    const unsigned char truncated[]={0xf0,0x9f,0};
    const unsigned char invalid[]={0xed,0xa0,0x80,'C',0}; /* surrogate */
    const unsigned char *p=known;
    int g=glyph_index(&p);assert(font_codepoints[g]==226&&p==known+2);
    assert(glyph_index(&p)=='A'-32&&!*p);
    p=unknown;assert(glyph_index(&p)=='?'-32&&p==unknown+3);
    assert(glyph_index(&p)=='?'-32&&p==unknown+7);
    assert(glyph_index(&p)=='B'-32&&!*p);
    p=truncated;assert(glyph_index(&p)=='?'-32&&p==truncated+1);
    assert(glyph_index(&p)=='?'-32&&!*p);
    p=invalid;assert(glyph_index(&p)=='?'-32&&p==invalid+1);
    assert(glyph_index(&p)=='?'-32&&glyph_index(&p)=='?'-32&&glyph_index(&p)=='C'-32&&!*p);
}
static void check_input(int w,int h){
    PanelState s;panel_init(&s,1);panel_connect(&s,1);
    s.page=PANEL_VOICE;
    PanelRect r=panel_ptt_rect(w,h),nav=panel_nav_rect(w,h,PANEL_HOME),other=panel_nav_rect(w,h,PANEL_STATUS);
    int x=r.x+r.w/2,y=r.y+r.h/2;
    /* DOWN outside, MOVE inside: no PTT. Including invalid first position. */
    panel_pointer(&s,w,h,0,0,PANEL_DOWN,100);
    panel_pointer(&s,w,h,x,y,PANEL_MOVE,200);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,210);assert(!s.pressing);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,220);
    panel_pointer(&s,w,h,-1,-1,PANEL_DOWN,300);
    panel_pointer(&s,w,h,x,y,PANEL_MOVE,310);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,320);
    /* Orphan MOVE after lost DOWN: require all-up before rearming. */
    panel_pointer(&s,w,h,x,y,PANEL_MOVE,400);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,410);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,420);
    /* Dragging across navigation cancels the candidate, even on release. */
    panel_pointer(&s,w,h,nav.x+1,nav.y+1,PANEL_DOWN,500);assert(s.page==PANEL_VOICE);
    panel_pointer(&s,w,h,other.x+1,other.y+1,PANEL_MOVE,510);assert(s.page==PANEL_VOICE);
    panel_pointer(&s,w,h,other.x+1,other.y+1,PANEL_UP,520);assert(s.page==PANEL_VOICE);
    tap(&s,w,h,nav);assert(s.page==PANEL_HOME);
    tap(&s,w,h,panel_nav_rect(w,h,PANEL_VOICE));assert(s.page==PANEL_VOICE);
    /* 20 s without a render tick; timer is anchored to actual DOWN dispatch. */
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,20520);assert(s.pressing&&s.press_deadline_ms==35520);
    panel_tick(&s,20521);assert(s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_MOVE,35519);assert(s.pressing);
    panel_tick(&s,35520);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_MOVE,35521);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,35522);
    /* PTT cancels on exit, cannot restart on re-entry. */
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,36000);assert(s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_MOVE,36010);assert(s.pressing);
    panel_pointer(&s,w,h,0,0,PANEL_MOVE,36020);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_MOVE,36030);assert(!s.pressing);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,36040);
    /* Multitouch / lost event CANCEL is not UP. */
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,37000);assert(s.pressing);
    panel_pointer(&s,w,h,-1,-1,PANEL_CANCEL,37001);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,37002);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,37003);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,38000);assert(s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,38001);assert(!s.pressing); /* duplicate DOWN */
    panel_pointer(&s,w,h,x,y,PANEL_UP,38002);
    /* Regressing clock / timestamp fails closed. */
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,39000);assert(s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,38999);assert(!s.pressing&&s.pointer_down);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,39001);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,39002);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,40000);assert(s.pressing);
    panel_tick(&s,39999);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,40001);
    panel_pointer(&s,w,h,x,y,(PanelPointerEvent)99,41000);assert(!s.pressing&&s.pointer_down);
    panel_pointer(&s,w,h,x,y,PANEL_UP,41001);
    panel_pointer(&s,w,h,x,y,PANEL_DOWN,UINT64_MAX-14999);assert(!s.pressing);
    panel_pointer(&s,w,h,x,y,PANEL_UP,UINT64_MAX);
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
    panel_pointer(&s,w,h,widget.x+1,widget.y+1,PANEL_DOWN,s.now_ms);
    panel_pointer(&s,w,h,widget.x+1,widget.y+1,PANEL_DOWN,s.now_ms);
    assert(s.widgets[ROOM_CHAMBRE]==bed);
    panel_pointer(&s,w,h,widget.x+1,widget.y+1,PANEL_UP,s.now_ms);
    assert(s.widgets[ROOM_CHAMBRE]==bed);
    tap(&s,w,h,widget);assert(s.widgets[ROOM_CHAMBRE]==(bed^(1u<<W_ALERTS)));
    assert(s.widgets[ROOM_SALON]==salon);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,255)==-1&&panel_set_widgets(&s,-1,0)==-1);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,1u<<W_COUNT)==-1);
    assert(panel_set_room(&s,ROOM_COUNT)==-1);
    tap(&s,w,h,panel_edit_rect(w,h));assert(s.page==PANEL_WELCOME);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,0)==0&&panel_draw(&s,surf)==0);
    assert(panel_set_widgets(&s,ROOM_CHAMBRE,bed)==0);
    tap(&s,w,h,panel_nav_rect(w,h,PANEL_VOICE));assert(s.page==PANEL_VOICE);
    PanelRect r=panel_ptt_rect(w,h);
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_DOWN,s.now_ms);assert(s.pressing);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_DOWN,s.now_ms);panel_tick(&s,26000);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_DOWN,s.now_ms);assert(!s.pressing); /* no restart on held pointer */
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_UP,s.now_ms);
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_DOWN,s.now_ms);assert(s.pressing);panel_connect(&s,0);assert(!s.pressing);
    assert(s.has_snapshot&&s.room_has[ROOM_SALON]);
    panel_connect(&s,1);assert(!s.has_snapshot&&!s.room_has[ROOM_SALON]);
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_DOWN,s.now_ms);assert(!s.pressing); /* reconnect requires a new gesture */
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_UP,s.now_ms);
    s.voice_capable=0;panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_DOWN,s.now_ms);assert(!s.pressing);
    panel_pointer(&s,w,h,r.x+1,r.y+1,PANEL_UP,s.now_ms);
    assert(panel_snapshot(&s,1,2,101,0)==-1);assert(s.battery_pct==68);
    for(int i=0;i<6;i++){s.page=(PanelPage)i;assert(!panel_draw(&s,surf));}
    assert(buf[0]==0x1234&&buf[n+1]==0x1234);
    for(int y=0;y<h;y++)for(int x=w;x<stride;x++)assert(surf.pixels[(size_t)y*stride+x]==0x1234);
    assert(panel_draw(&s,(PanelSurface){buf,799,h,stride})==-1);
    free(copy);free(buf);
}
static void check_chat(int w,int h){
    PanelState s;panel_init(&s,1);panel_connect(&s,1);
    tap(&s,w,h,panel_chat_rect(w,h));assert(s.page==PANEL_CHAT);
    tap(&s,w,h,panel_chat_keyboard_rect(w,h,0));assert(s.chat_keyboard);
    tap(&s,w,h,panel_chat_key_rect(w,h,0));
    tap(&s,w,h,panel_chat_key_rect(w,h,31));
    tap(&s,w,h,panel_chat_key_rect(w,h,10));assert(!strcmp(s.chat_draft,"aé"));
    tap(&s,w,h,panel_chat_key_rect(w,h,33));assert(!strcmp(s.chat_draft,"a"));
    assert(panel_chat_edit(&s,"")==-1);
    assert(panel_chat_edit(&s,"\xC0\x80")==-1);
    assert(panel_chat_edit(&s,"\xE2\x80\xAE")==-1);
    assert(panel_chat_edit(&s," é")==0);
    PanelRect send=panel_chat_send_rect(w,h,1);
    tap(&s,w,h,send);assert(s.chat_phase==CHAT_IDLE); /* no capability */
    s.chat_capable=1;
    panel_pointer(&s,w,h,send.x+1,send.y+1,PANEL_DOWN,s.now_ms);
    panel_pointer(&s,w,h,0,0,PANEL_MOVE,s.now_ms);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);assert(s.chat_phase==CHAT_IDLE);
    panel_pointer(&s,w,h,send.x+1,send.y+1,PANEL_DOWN,s.now_ms);
    assert(s.chat_phase==CHAT_IDLE);
    panel_pointer(&s,w,h,-1,-1,PANEL_CANCEL,s.now_ms);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);assert(s.chat_phase==CHAT_IDLE);
    tap(&s,w,h,send);assert(s.chat_phase==CHAT_BUSY&&!s.chat_keyboard&&!s.chat_draft_len);
    assert(!strcmp(s.chat_question,"a é")&&!s.pressing);
    assert(panel_chat_append(&s,(const uint8_t*)"Réponse",8)==0);
    assert(panel_chat_append(&s,(const uint8_t*)"\0",1)==-1);
    assert(panel_chat_visual(&s,1440,350)==0&&panel_chat_visual(&s,1,2)==-1);
    panel_chat_finish(&s);assert(s.chat_phase==CHAT_DONE);
    /* Guarded rendering at both sizes, including graph + keyboard. */
    size_t n=(size_t)w*h;uint16_t*buf=malloc((n+2)*sizeof *buf);assert(buf);
    buf[0]=buf[n+1]=0x1234;assert(!panel_draw(&s,(PanelSurface){buf+1,w,h,w}));
    tap(&s,w,h,panel_chat_keyboard_rect(w,h,0));assert(!panel_draw(&s,(PanelSurface){buf+1,w,h,w}));
    assert(buf[0]==0x1234&&buf[n+1]==0x1234);free(buf);
    char full[PANEL_CHAT_PROMPT+1];memset(full,'x',sizeof full-1);full[sizeof full-1]=0;
    assert(!panel_chat_edit(&s,full)&&panel_chat_edit(&s,"x")==-1);
    panel_chat_backspace(&s);assert(s.chat_draft_len==PANEL_CHAT_PROMPT-1);
    tap(&s,w,h,panel_chat_send_rect(w,h,1));assert(s.chat_phase==CHAT_BUSY&&!s.chat_visual);
    tap(&s,w,h,panel_chat_send_rect(w,h,0));assert(s.chat_cancel);
    panel_connect(&s,0);assert(s.chat_phase==CHAT_STOPPED&&!s.chat_cancel);
}
static void check_visual(int w,int h){
    PanelState s;panel_init(&s,1);
    static uint16_t arena[PANEL_IMAGE_PIXELS+2];
    arena[0]=0x1234;arena[PANEL_IMAGE_PIXELS+1]=0x5678;
    assert(panel_visual_attach(&s,arena+1,PANEL_IMAGE_PIXELS-1)==-1);
    assert(!panel_visual_attach(&s,arena+1,PANEL_IMAGE_PIXELS));
    s.chat_capable=1;panel_connect(&s,1);s.page=PANEL_CHAT;
    assert(!panel_chat_edit(&s,"image")&&!panel_chat_submit(&s));
    assert(panel_chat_image_begin(&s,321,1,1,0)==-1);
    assert(panel_chat_image_begin(&s,1,0,1,0)==-1);
    assert(panel_chat_image_begin(&s,2,2,9,0)==-1);
    assert(!panel_chat_image_begin(&s,2,2,1,UINT32_C(0xd521d143)));
    uint8_t raw[]={0xf8,0,0x07,0xe0,0,0x1f,0xff,0xff};
    assert(panel_chat_image_chunk(&s,1,raw,2)==-1&&!s.image_received);
    assert(panel_chat_image_chunk(&s,0,raw,3)==-1&&!s.image_received);
    assert(!panel_chat_image_chunk(&s,0,raw,4)&&!s.chat_visual);
    assert(panel_chat_image_end(&s)==-1);
    tap(&s,w,h,panel_visual_rect(w,h));assert(s.page==PANEL_CHAT); /* cannot open partial */
    assert(!panel_chat_image_chunk(&s,2,raw+4,4)&&!s.chat_visual);
    assert(!panel_chat_image_end(&s)&&s.chat_visual==3);
    assert(arena[1]==0xf800&&arena[2]==0x07e0&&arena[3]==0x001f&&arena[4]==0xffff);
    panel_chat_finish(&s);
    tap(&s,w,h,panel_visual_rect(w,h));assert(s.page==PANEL_VISUAL);
    size_t n=(size_t)(w+2)*h;uint16_t*buf=malloc((n+2)*sizeof *buf);assert(buf);
    for(size_t j=0;j<n+2;j++)buf[j]=0x7777;
    PanelSurface surf={buf+1,w,h,w+2};assert(!panel_draw(&s,surf));
    /* For the square full-screen image, physical aspect ratio is 1:1:
     * check all quadrants well within projected center. */
    int cx=w/2,cy=255*h/480,delta=40*h/480;
    assert(surf.pixels[(size_t)(cy-delta)*surf.stride+cx-delta]==0xf800);
    assert(surf.pixels[(size_t)(cy-delta)*surf.stride+cx+delta]==0x07e0);
    assert(surf.pixels[(size_t)(cy+delta)*surf.stride+cx-delta]==0x001f);
    assert(surf.pixels[(size_t)(cy+delta)*surf.stride+cx+delta]==0xffff);
    tap(&s,w,h,panel_visual_back_rect(w,h));assert(s.page==PANEL_CHAT);
    assert(!panel_draw(&s,surf));
    assert(!panel_chat_edit(&s,"graph")&&!panel_chat_submit(&s));
    int values[]={-95,0,212,350,800};
    assert(panel_chat_graph(&s,1,2,5,20,2,values)==-1);
    assert(panel_chat_graph(&s,1,1,5,0,2,values)==-1);
    assert(!panel_chat_graph(&s,2,2,5,2,2,values));
    panel_chat_finish(&s);tap(&s,w,h,panel_visual_rect(w,h));assert(!panel_draw(&s,surf));
    tap(&s,w,h,panel_visual_back_rect(w,h));assert(!panel_draw(&s,surf));
    for(int y=0;y<h;y++)for(int x=w;x<w+2;x++)assert(surf.pixels[(size_t)y*surf.stride+x]==0x7777);
    assert(buf[0]==0x7777&&buf[n+1]==0x7777);free(buf);
    assert(arena[0]==0x1234&&arena[PANEL_IMAGE_PIXELS+1]==0x5678);
}
static int contains(PanelRect r,int x,int y){
    return x>=r.x&&y>=r.y&&x-r.x<r.w&&y-r.y<r.h;
}
static void check_pet(int w,int h){
    PanelState s;panel_init(&s,1);
    assert(s.pet_rooms==(1u<<ROOM_SALON));
    assert(panel_set_pet(&s,-1,1)==-1&&panel_set_pet(&s,ROOM_COUNT,1)==-1);
    assert(panel_set_pet(&s,ROOM_SALON,2)==-1);
    PanelRect a=panel_pet_rect(&s,w,h);assert(a.w>0&&a.h>0);
    if(w==800)assert(a.w==60&&a.h==42);
    assert(a.y>=(w==800?364:379)*h/480&&a.y+a.h<=409*h/480);
    /* Actual visible differences confined to old/new rectangles at 5 Hz. */
    size_t stride=(size_t)w+3,n=stride*h;
    uint16_t *old=malloc((n+2)*sizeof *old),*cur=malloc((n+2)*sizeof *cur);assert(old&&cur);
    for(size_t i=0;i<n+2;i++)old[i]=cur[i]=0x1234;
    PanelSurface before={old+1,w,h,(int)stride},after={cur+1,w,h,(int)stride};
    assert(!panel_draw(&s,before));
    panel_tick(&s,199);assert(!panel_draw(&s,after)&&!memcmp(old,cur,(n+2)*sizeof *old));
    panel_tick(&s,200);PanelRect b=panel_pet_rect(&s,w,h);
    assert(b.x>a.x&&!panel_draw(&s,after));unsigned changed=0;
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        size_t k=1+(size_t)y*stride+x;
        if(old[k]!=cur[k]){changed++;assert(contains(a,x,y)||contains(b,x,y));}
    }
    assert(changed>0&&changed<(unsigned)(a.w*a.h+b.w*b.h));
    /* All phases stay inside the dedicated lower or header lane, both resolutions. */
    for(unsigned f=0;f<800;f++){
        panel_tick(&s,(uint64_t)(f+2)*200);
        PanelRect r=panel_pet_rect(&s,w,h);
        assert(r.x>=20*w/800&&r.x+r.w<=780*w/800&&r.y>=(w==800?364:379)*h/480&&r.y+r.h<=409*h/480);
        s.page=PANEL_HOME;r=panel_pet_rect(&s,w,h);
        assert(r.x>=205*w/800&&r.x+r.w<=455*w/800&&r.y>=(w==800?8:14)*h/480&&r.y+r.h<=(w==800?50:42)*h/480);
        s.page=PANEL_WELCOME;
    }
    /* Pet interaction is local, cannot arm PTT, chat or change page. */
    panel_connect(&s,1);
    a=panel_pet_rect(&s,w,h);tap(&s,w,h,a);
    assert(s.pet_greet_until>s.now_ms&&s.page==PANEL_WELCOME&&!s.pressing&&s.chat_phase==CHAT_IDLE);
    panel_tick(&s,s.now_ms+200);
    b=panel_pet_rect(&s,w,h);assert(a.x==b.x&&a.y==b.y);
    uint64_t greet=s.pet_greet_until;tap(&s,w,h,b);assert(s.pet_greet_until==greet);
    panel_tick(&s,greet);b=panel_pet_rect(&s,w,h);assert(a.x==b.x&&a.y==b.y);
    assert(!panel_draw(&s,after));
    /* Local per-room toggle independent of four-widget limit. */
    tap(&s,w,h,panel_edit_rect(w,h));assert(s.page==PANEL_CUSTOMIZE&&!panel_pet_rect(&s,w,h).w);
    unsigned mask=s.widgets[ROOM_SALON];
    tap(&s,w,h,panel_pet_toggle_rect(w,h));assert(!s.pet_rooms&&s.widgets[ROOM_SALON]==mask);
    tap(&s,w,h,panel_room_rect(w,h,ROOM_CUISINE));
    tap(&s,w,h,panel_pet_toggle_rect(w,h));assert(s.pet_rooms==(1u<<ROOM_CUISINE));
    tap(&s,w,h,panel_edit_rect(w,h));assert(s.page==PANEL_WELCOME&&panel_pet_rect(&s,w,h).w);
    assert(!panel_set_room(&s,ROOM_SALON)&&!panel_pet_rect(&s,w,h).w);
    assert(!panel_set_room(&s,ROOM_CUISINE));
    /* No sprite near controls, keyboard or full-screen image. Chat busy
       gets the confined header thought animation, never a new command. */
    s.page=PANEL_VOICE;assert(!panel_pet_rect(&s,w,h).w);
    s.page=PANEL_VISUAL;assert(!panel_pet_rect(&s,w,h).w);
    s.page=PANEL_CHAT;assert(!panel_pet_rect(&s,w,h).w);
    s.chat_phase=CHAT_BUSY;a=panel_pet_rect(&s,w,h);
    assert(a.x>=205*w/800&&a.x+a.w<=455*w/800);
    s.chat_keyboard=1;assert(!panel_pet_rect(&s,w,h).w);
    s.chat_keyboard=0;s.chat_phase=CHAT_IDLE;s.page=PANEL_WELCOME;
    assert(!panel_snapshot(&s,100,200,30,1));uint64_t alert=s.pet_alert_until;
    assert(alert>s.now_ms);
    panel_tick(&s,s.now_ms+200);assert(!panel_snapshot(&s,100,200,30,1)&&s.pet_alert_until==alert);
    assert(!panel_snapshot(&s,100,200,30,2)&&s.pet_alert_until>alert);
    panel_tick(&s,UINT64_MAX);a=panel_pet_rect(&s,w,h);assert(a.w>0);
    assert(!panel_draw(&s,after));assert(old[0]==0x1234&&old[n+1]==0x1234&&cur[0]==0x1234&&cur[n+1]==0x1234);
    for(int y=0;y<h;y++)for(int x=w;x<(int)stride;x++)assert(after.pixels[(size_t)y*stride+x]==0x1234);
    free(old);free(cur);
}

static int overlaps(PanelRect a,PanelRect b){
    return a.w>0&&a.h>0&&b.w>0&&b.h>0&&a.x<b.x+b.w&&b.x<a.x+a.w&&a.y<b.y+b.h&&b.y<a.y+a.h;
}
static void check_archos_layout(void){
    enum { W=800,H=480 };
    PanelState s;panel_init(&s,1);panel_connect(&s,1);s.chat_capable=1;
    PanelRect chat=panel_chat_rect(W,H),save=panel_screen_save_rect(W,H);
    assert(chat.h==42&&save.h==40&&panel_screen_always_rect(W,H).h==40);
    assert(panel_screen_settings_rect(W,H).h==40&&panel_edit_rect(W,H).h==40);
    assert(!overlaps(save,panel_screen_always_rect(W,H)));
    for(int i=0;i<34;i++){
        PanelRect a=panel_chat_key_rect(W,H,i);
        assert(a.h>=40&&a.x>=0&&a.y>=0&&a.x+a.w<=W&&a.y+a.h<=H);
        for(int j=0;j<i;j++)assert(!overlaps(a,panel_chat_key_rect(W,H,j)));
        for(int j=0;j<5;j++)assert(!overlaps(a,panel_nav_rect(W,H,j)));
    }
    for(int i=0;i<5;i++){
        assert(!overlaps(save,panel_nav_rect(W,H,i)));
        assert(!overlaps(panel_screen_settings_rect(W,H),panel_nav_rect(W,H,i)));
    }
    /* Full mascot path, each roaming page; actual bounds disjoint from
       actionable header/nav, including at the extremes and after mirroring. */
    const PanelPage pages[]={PANEL_WELCOME,PANEL_HOME,PANEL_MEDIA,PANEL_STATUS,PANEL_CHAT};
    for(unsigned f=0;f<800;f++){
        panel_tick(&s,(uint64_t)f*200);
        for(unsigned j=0;j<sizeof pages/sizeof *pages;j++){
            s.page=pages[j];s.chat_phase=s.page==PANEL_CHAT?CHAT_BUSY:CHAT_IDLE;
            PanelRect pet=panel_pet_rect(&s,W,H);
            assert(pet.w==60&&pet.h==42&&!overlaps(pet,chat));
            assert(pet.x>=0&&pet.y>=0&&pet.x+pet.w<=W&&pet.y+pet.h<=H);
            for(int i=0;i<5;i++)assert(!overlaps(pet,panel_nav_rect(W,H,i)));
            if(s.page==PANEL_WELCOME)assert(pet.y>=364);
        }
    }
    s.chat_phase=CHAT_IDLE;s.page=PANEL_CHAT;s.chat_keyboard=1;
    /* The bottom three pixels of regular keys were not tappable before. */
    PanelRect key=panel_chat_key_rect(W,H,0);
    panel_pointer(&s,W,H,key.x+key.w/2,key.y+key.h-1,PANEL_DOWN,s.now_ms);
    panel_pointer(&s,W,H,0,0,PANEL_UP,s.now_ms);
    assert(!strcmp(s.chat_draft,"a")&&!s.pressing);
    s.page=PANEL_WELCOME;
    tap(&s,W,H,panel_edit_rect(W,H));assert(s.page==PANEL_CUSTOMIZE);
    tap(&s,W,H,panel_screen_settings_rect(W,H));assert(s.page==PANEL_SCREEN_SETTINGS);
    /* Close to bottom edge, never falls through to navigation. */
    panel_pointer(&s,W,H,save.x+save.w/2,save.y+save.h-1,PANEL_DOWN,s.now_ms);
    assert(s.page==PANEL_SCREEN_SETTINGS&&!s.pressing);
    panel_pointer(&s,W,H,0,0,PANEL_UP,s.now_ms);
    puts("A70S: 34 touch targets + 4000 mascot positions + compact edge taps OK");
}
/* Real Archos timing: first finger alone, second arrives 33 ms later,
 * then all-up 108 ms later. No local side effect for CANCEL and UP. */
static void two_finger(PanelState*s,int w,int h,PanelRect r){
    uint64_t t=s->now_ms;
    panel_pointer(s,w,h,r.x+r.w/2,r.y+r.h/2,PANEL_DOWN,t);
    panel_pointer(s,w,h,-1,-1,PANEL_CANCEL,t+33);
    panel_pointer(s,w,h,-1,-1,PANEL_UP,t+141);
}
static void check_confirmed_taps(int w,int h){
    PanelState s;panel_init(&s,1);panel_connect(&s,1);s.chat_capable=1;
    PanelRect nav=panel_nav_rect(w,h,PANEL_STATUS);
    two_finger(&s,w,h,nav);assert(s.page==PANEL_WELCOME);
    two_finger(&s,w,h,panel_pet_rect(&s,w,h));assert(!s.pet_greet_until&&!s.pet_pause_ms);
    two_finger(&s,w,h,panel_edit_rect(w,h));assert(s.page==PANEL_WELCOME);
    two_finger(&s,w,h,panel_chat_rect(w,h));assert(s.page==PANEL_WELCOME);
    panel_pointer(&s,w,h,nav.x+1,nav.y+1,PANEL_DOWN,s.now_ms);assert(s.page==PANEL_WELCOME);
    panel_pointer(&s,w,h,0,0,PANEL_MOVE,s.now_ms);
    panel_pointer(&s,w,h,nav.x+1,nav.y+1,PANEL_MOVE,s.now_ms);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);assert(s.page==PANEL_WELCOME);
    tap(&s,w,h,nav);assert(s.page==PANEL_STATUS);
    PanelRect pet=panel_pet_rect(&s,w,h);
    panel_pointer(&s,w,h,pet.x+1,pet.y+1,PANEL_DOWN,s.now_ms);
    assert(!s.pet_greet_until);panel_tick(&s,s.now_ms+400);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);
    assert(s.pet_greet_until>s.now_ms&&s.page==PANEL_STATUS);
    s.page=PANEL_WELCOME;tap(&s,w,h,panel_edit_rect(w,h));assert(s.page==PANEL_CUSTOMIZE);
    two_finger(&s,w,h,panel_room_rect(w,h,ROOM_CUISINE));assert(s.room==ROOM_SALON);
    unsigned mask=s.widgets[s.room],pet_rooms=s.pet_rooms;
    two_finger(&s,w,h,panel_widget_rect(w,h,W_TEMP));assert(s.widgets[s.room]==mask);
    two_finger(&s,w,h,panel_pet_toggle_rect(w,h));assert(s.pet_rooms==pet_rooms);
    two_finger(&s,w,h,panel_screen_settings_rect(w,h));assert(s.page==PANEL_CUSTOMIZE);
    tap(&s,w,h,panel_screen_settings_rect(w,h));
    PanelPowerPrefs prefs=s.screen[s.room];s.prefs_status=PREFS_PENDING;s.prefs_dirty=1;
    two_finger(&s,w,h,panel_screen_adjust_rect(w,h,SCREEN_ACTIVE_LEVEL,1));
    two_finger(&s,w,h,panel_screen_always_rect(w,h));
    two_finger(&s,w,h,panel_screen_save_rect(w,h));
    assert(s.screen[s.room].active_pct==prefs.active_pct&&s.screen[s.room].dim_ms==prefs.dim_ms&&
           s.screen[s.room].off_ms==prefs.off_ms&&!s.prefs_save_requested);
    tap(&s,w,h,panel_screen_adjust_rect(w,h,SCREEN_ACTIVE_LEVEL,1));
    assert(s.screen[s.room].active_pct==prefs.active_pct+5);
    tap(&s,w,h,panel_screen_save_rect(w,h));assert(s.prefs_save_requested);
    tap(&s,w,h,panel_chat_rect(w,h));assert(s.page==PANEL_CHAT);
    two_finger(&s,w,h,panel_chat_keyboard_rect(w,h,0));assert(!s.chat_keyboard);
    tap(&s,w,h,panel_chat_keyboard_rect(w,h,0));
    two_finger(&s,w,h,panel_chat_key_rect(w,h,0));assert(!s.chat_draft_len);
    tap(&s,w,h,panel_chat_key_rect(w,h,0));assert(!strcmp(s.chat_draft,"a"));
    PanelRect send=panel_chat_send_rect(w,h,1);
    two_finger(&s,w,h,send);assert(s.chat_phase==CHAT_IDLE&&s.chat_draft_len==1);
    tap(&s,w,h,send);assert(s.chat_phase==CHAT_BUSY&&!s.chat_cancel);
    /* A Stop press cannot become Send when the asynchronous answer finishes. */
    send=panel_chat_send_rect(w,h,0);
    panel_pointer(&s,w,h,send.x+1,send.y+1,PANEL_DOWN,s.now_ms);
    panel_chat_finish(&s);assert(!panel_chat_edit(&s,"nouvelle question"));
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);assert(s.chat_phase==CHAT_DONE&&s.chat_draft_len);
    /* A stale release, changing dimensions, or changing layout disarms. */
    s.page=PANEL_WELCOME;panel_tick(&s,s.now_ms+10);
    panel_pointer(&s,w,h,nav.x+1,nav.y+1,PANEL_DOWN,s.now_ms);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms-1);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);assert(s.page==PANEL_WELCOME);
    panel_pointer(&s,w,h,nav.x+1,nav.y+1,PANEL_DOWN,s.now_ms);
    panel_pointer(&s,w==800?1280:800,h==480?800:480,-1,-1,PANEL_UP,s.now_ms);
    assert(s.page==PANEL_WELCOME);
    panel_pointer(&s,w,h,nav.x+1,nav.y+1,PANEL_DOWN,s.now_ms);
    s.page=PANEL_HOME;
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms);assert(s.page==PANEL_HOME);
    /* PTT remains immediate and never rearms on the all-up after CANCEL. */
    s.page=PANEL_VOICE;PanelRect ptt=panel_ptt_rect(w,h);
    panel_pointer(&s,w,h,ptt.x+1,ptt.y+1,PANEL_DOWN,s.now_ms);assert(s.pressing);
    uint64_t generation=s.ptt_generation;
    panel_pointer(&s,w,h,-1,-1,PANEL_CANCEL,s.now_ms+8);assert(!s.pressing);
    panel_pointer(&s,w,h,-1,-1,PANEL_UP,s.now_ms+108);
    assert(!s.pressing&&s.ptt_generation==generation&&s.page==PANEL_VOICE);
}
int main(void){check_confirmed_taps(800,480);check_confirmed_taps(1280,800);check_archos_layout();check_clock();check_clock_resync();check_glyphs();check_size(800,480);check_size(1280,800);check_input(800,480);check_input(1280,800);check_chat(800,480);check_chat(1280,800);check_visual(800,480);check_visual(1280,800);check_pet(800,480);check_pet(1280,800);puts("panel: deux resolutions, UTF-8, profils, gestes, horloge, bornes et PTT OK");}
