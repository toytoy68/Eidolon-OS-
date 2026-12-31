#include "../power/panel_power.h"
#include "../power/panel_backlight.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);abort();}}while(0)
static void touch(PanelPower *p,PanelState *s,int w,int h,PanelRect r,PanelPointerEvent e,uint64_t t){
    CHECK(!panel_power_pointer(p,s,w,h,r.x+r.w/2,r.y+r.h/2,e,t));
}
static void setup(PanelPower *p,PanelState *s){
    panel_init(s,1);panel_connect(s,1);s->page=PANEL_VOICE;
    CHECK(!panel_power_init(p,s,0,1));
    CHECK(panel_power_brightness(p,s)==0&&panel_power_frame_interval(p)==1);
    CHECK(panel_power_frame_presented(p,s,panel_power_frame_token(p),0)==1);
    CHECK(panel_power_brightness(p,s)==70);
    CHECK(!panel_power_set_prefs(p,s,ROOM_SALON,(PanelPowerPrefs){80,20,100,200},0));
}
static void gesture_tests(int w,int h){
    PanelPower p;PanelState s;setup(&p,&s);PanelRect talk=panel_ptt_rect(w,h);
    CHECK(panel_power_brightness(&p,&s)==80);
    CHECK(!panel_power_tick(&p,&s,99)&&p.phase==PANEL_POWER_ACTIVE);
    CHECK(!panel_power_tick(&p,&s,100)&&p.phase==PANEL_POWER_DIM&&panel_power_brightness(&p,&s)==20);
    CHECK(panel_power_frame_interval(&p)==1000);
    touch(&p,&s,w,h,talk,PANEL_DOWN,101);
    CHECK(p.phase==PANEL_POWER_ACTIVE&&p.blocked&&!s.pressing);
    touch(&p,&s,w,h,talk,PANEL_MOVE,102);CHECK(!s.pressing);
    touch(&p,&s,w,h,talk,PANEL_UP,103);CHECK(!p.blocked&&!s.pressing);
    touch(&p,&s,w,h,talk,PANEL_DOWN,104);CHECK(s.pressing);
    CHECK(!panel_power_tick(&p,&s,204));CHECK(!s.pressing&&p.blocked&&p.phase==PANEL_POWER_DIM);
    CHECK(!panel_power_tick(&p,&s,304));CHECK(p.phase==PANEL_POWER_OFF&&panel_power_frame_interval(&p)==0);
    touch(&p,&s,w,h,talk,PANEL_MOVE,305);CHECK(p.phase==PANEL_POWER_OFF);
    touch(&p,&s,w,h,talk,PANEL_DOWN,306);CHECK(p.phase==PANEL_POWER_OFF); /* no release proof */
    touch(&p,&s,w,h,talk,PANEL_UP,307);CHECK(!p.blocked&&p.phase==PANEL_POWER_OFF);
    uint64_t sleeping=panel_power_frame_token(&p);
    touch(&p,&s,w,h,talk,PANEL_DOWN,308);
    CHECK(p.phase==PANEL_POWER_ACTIVE&&p.await_frame&&p.blocked&&!s.pressing&&panel_power_brightness(&p,&s)==0);
    CHECK(panel_power_frame_presented(&p,&s,sleeping,309)==0&&p.await_frame);
    touch(&p,&s,w,h,talk,PANEL_UP,310);
    touch(&p,&s,w,h,talk,PANEL_DOWN,311);CHECK(!s.pressing&&p.blocked);
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),312)==1);
    CHECK(panel_power_brightness(&p,&s)==80);
    touch(&p,&s,w,h,talk,PANEL_MOVE,313);CHECK(!s.pressing);
    touch(&p,&s,w,h,talk,PANEL_UP,314);CHECK(!s.pressing&&!p.blocked);
    touch(&p,&s,w,h,talk,PANEL_DOWN,315);CHECK(s.pressing);
    touch(&p,&s,w,h,talk,PANEL_CANCEL,316);CHECK(!s.pressing&&p.blocked);
    CHECK(!panel_power_sleep(&p,&s,317)&&p.phase==PANEL_POWER_OFF);
    touch(&p,&s,w,h,talk,PANEL_DOWN,318);CHECK(p.phase==PANEL_POWER_OFF);
    touch(&p,&s,w,h,talk,PANEL_UP,319);CHECK(p.phase==PANEL_POWER_OFF);
    touch(&p,&s,w,h,talk,PANEL_DOWN,320);CHECK(p.phase==PANEL_POWER_ACTIVE&&p.await_frame);
    uint64_t first_wake=panel_power_frame_token(&p);
    CHECK(!panel_power_sleep(&p,&s,321));
    CHECK(!panel_power_wake_local(&p,&s,322));
    CHECK(panel_power_frame_presented(&p,&s,first_wake,323)==0);
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),324)==1);
    touch(&p,&s,w,h,talk,PANEL_UP,325);CHECK(!s.pressing);
    /* Chat is armed on DOWN, not sent until UP. Suspend cancels the arm.
     * Wake tap on same button (or second DOWN) must never submit. */
    s.page=PANEL_CHAT;s.chat_capable=1;CHECK(!panel_chat_edit(&s,"Question locale"));
    PanelRect send=panel_chat_send_rect(w,h,s.chat_keyboard);
    touch(&p,&s,w,h,send,PANEL_DOWN,326);CHECK(s.chat_send_armed&&s.chat_phase!=CHAT_BUSY);
    CHECK(!panel_power_sleep(&p,&s,327)&&!s.chat_send_armed);
    touch(&p,&s,w,h,send,PANEL_UP,328);CHECK(s.chat_phase!=CHAT_BUSY);
    touch(&p,&s,w,h,send,PANEL_DOWN,329);CHECK(!s.chat_send_armed);
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),330)==1);
    touch(&p,&s,w,h,send,PANEL_UP,331);CHECK(s.chat_phase!=CHAT_BUSY&&s.chat_draft_len);
    touch(&p,&s,w,h,send,PANEL_DOWN,332);CHECK(s.chat_send_armed);
    touch(&p,&s,w,h,send,PANEL_UP,333);CHECK(s.chat_phase==CHAT_BUSY&&!s.chat_cancel);
    /* Wake on navigation shall not change page. */
    CHECK(!panel_power_sleep(&p,&s,334));PanelRect nav=panel_nav_rect(w,h,PANEL_STATUS);
    touch(&p,&s,w,h,nav,PANEL_DOWN,335);CHECK(s.page==PANEL_CHAT);
    touch(&p,&s,w,h,nav,PANEL_UP,336);CHECK(s.page==PANEL_CHAT);
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),337)==1);
    touch(&p,&s,w,h,nav,PANEL_DOWN,338);CHECK(s.page==PANEL_CHAT);
    touch(&p,&s,w,h,nav,PANEL_UP,339);CHECK(s.page==PANEL_STATUS);
    /* Time regression is terminal and disarms. */
    CHECK(panel_power_tick(&p,&s,338)<0&&p.fault&&!s.pressing&&!s.chat_send_armed);
    CHECK(panel_power_wake_local(&p,&s,400)<0);
}
static void policy_tests(void){
    PanelPower p;PanelState s;setup(&p,&s);
    CHECK(s.screen[ROOM_CHAMBRE].active_pct==30);
    PanelPowerPrefs orig=s.screen[ROOM_SALON];
    CHECK(panel_power_set_prefs(&p,&s,ROOM_SALON,(PanelPowerPrefs){0,1,1,2},1)<0);
    CHECK(panel_power_set_prefs(&p,&s,ROOM_SALON,(PanelPowerPrefs){50,80,1,2},1)<0);
    CHECK(panel_power_set_prefs(&p,&s,ROOM_SALON,(PanelPowerPrefs){50,20,2,1},1)<0);
    CHECK(!memcmp(&orig,&s.screen[ROOM_SALON],sizeof orig));
    CHECK(!panel_power_tick(&p,&s,200)&&p.phase==PANEL_POWER_OFF);
    CHECK(!panel_snapshot(&s,100,200,40,1));
    CHECK(!panel_set_clock(&s,(PanelClock){2026,12,26,22,10,1}));
    CHECK(!panel_set_room(&s,ROOM_BUREAU));
    CHECK(!panel_power_tick(&p,&s,201)&&p.phase==PANEL_POWER_OFF);
    CHECK(!panel_power_set_prefs(&p,&s,ROOM_BUREAU,(PanelPowerPrefs){90,30,0,0},202));
    CHECK(p.phase==PANEL_POWER_OFF);
    CHECK(!panel_power_wake_local(&p,&s,203));
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),204)==1);
    CHECK(panel_power_brightness(&p,&s)==90);
    CHECK(!panel_power_tick(&p,&s,UINT64_MAX)&&p.phase==PANEL_POWER_ACTIVE);
    /* Boot with contact unknown, never interpret a preexisting finger. */
    panel_init(&s,1);panel_connect(&s,1);s.page=PANEL_VOICE;
    CHECK(!panel_power_init(&p,&s,0,0)&&p.blocked);
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),0)==1);
    PanelRect r=panel_ptt_rect(800,480);
    touch(&p,&s,800,480,r,PANEL_DOWN,1);CHECK(!s.pressing);
    touch(&p,&s,800,480,r,PANEL_UP,2);
    touch(&p,&s,800,480,r,PANEL_DOWN,3);CHECK(s.pressing);
    /* Even with no timer transition, watchdog is ticked every loop. */
    CHECK(!panel_power_tick(&p,&s,15003)&&!s.pressing);
    touch(&p,&s,800,480,r,PANEL_UP,15004);
    /* Stale/unknown events don't wake or bypass all-release. */
    CHECK(!panel_power_sleep(&p,&s,15005));
    CHECK(!panel_power_pointer(&p,&s,800,480,-1,0,PANEL_DOWN,15006));
    CHECK(p.phase==PANEL_POWER_OFF&&p.blocked);
    touch(&p,&s,800,480,r,PANEL_UP,15007);
    touch(&p,&s,800,480,r,PANEL_MOVE,15008);CHECK(p.phase==PANEL_POWER_OFF&&p.blocked);
    touch(&p,&s,800,480,r,PANEL_UP,15009);
    p.frame_generation=UINT64_MAX;
    CHECK(panel_power_wake_local(&p,&s,15010)<0&&p.fault);
}
typedef struct {
    uint32_t max,level,power,actual;
    unsigned reads,writes,fail_read,fail_write,wrong_read,mutate_first;
    int no_power,no_actual,power_error;
    PanelBlAttr log_a[16];uint32_t log_v[16];
} Fake;
static Fake fake(void){Fake f={.max=255,.level=123,.power=0,.actual=123};return f;}
static int rd(void *ctx,PanelBlAttr a,uint32_t *v){
    Fake *f=ctx;
    if(++f->reads==f->fail_read){errno=EIO;return -1;}
    switch(a){
    case PANEL_BL_MAX:*v=f->max;break;
    case PANEL_BL_BRIGHTNESS:*v=f->level;break;
    case PANEL_BL_POWER:if(f->no_power||f->power_error){errno=f->power_error?EACCES:ENOENT;return -1;}*v=f->power;break;
    case PANEL_BL_ACTUAL:if(f->no_actual){errno=ENOENT;return -1;}*v=f->actual;break;
    default:abort();
    }if(f->reads==f->wrong_read)++*v;return 0;
}
static int wr(void *ctx,PanelBlAttr a,uint32_t v){
    Fake *f=ctx;CHECK(f->writes<16);
    f->log_a[f->writes]=a;f->log_v[f->writes]=v;
    ++f->writes;CHECK(a==PANEL_BL_POWER||a==PANEL_BL_BRIGHTNESS);
    if(f->writes==f->fail_write&&!f->mutate_first){errno=EIO;return -1;}
    if(a==PANEL_BL_BRIGHTNESS){CHECK(v<=f->max);f->level=v;}
    else{CHECK(!f->no_power&&(v==0||v==4));f->power=v;}
    if(f->writes==f->fail_write){errno=EIO;return -1;}return 0;
}
static const PanelBlOps ops={rd,wr};
static void backlight_tests(void){
    uint32_t n=0;
    CHECK(!panel_bl_parse("255\n",4,&n)&&n==255);
    CHECK(!panel_bl_parse("4294967295",10,&n)&&n==UINT32_MAX);
    const char *bad[]={"","-1","+1","1 "," 1","1\n2","4294967296","000000000000000000000000000000000000"};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++)CHECK(panel_bl_parse(bad[i],strlen(bad[i]),&n)<0);
    for(uint32_t max=1;max<=4096;max*=2)for(unsigned pct=0;pct<=100;pct++){
        CHECK(!panel_bl_scale(max,pct,&n)&&n<=max&&(pct?n>0:n==0));
    }
    CHECK(!panel_bl_scale(UINT32_MAX,100,&n)&&n==UINT32_MAX);
    CHECK(panel_bl_scale(0,20,&n)<0&&panel_bl_scale(255,101,&n)<0);
    PanelBacklight b={0};Fake f=fake();
    CHECK(!panel_bl_start(&b,&ops,&f)&&!f.writes&&f.reads==3);
    CHECK(panel_bl_start(&b,&ops,&f)<0&&errno==EBUSY);
    CHECK(!panel_bl_apply(&b,50)&&f.level==128&&f.writes==1);
    CHECK(!panel_bl_apply(&b,50)&&f.writes==1);
    CHECK(!panel_bl_apply(&b,0)&&f.level==0&&f.power==4&&f.writes==3);
    CHECK(f.log_a[1]==PANEL_BL_BRIGHTNESS&&f.log_a[2]==PANEL_BL_POWER);
    CHECK(!panel_bl_apply(&b,25)&&f.level==64&&f.power==0&&f.writes==5);
    CHECK(f.log_a[3]==PANEL_BL_BRIGHTNESS&&f.log_a[4]==PANEL_BL_POWER);
    CHECK(!panel_bl_actual(&b,&n)&&n==123);
    CHECK(!panel_bl_close(&b)&&f.level==123&&f.power==0&&f.writes==7);
    CHECK(!panel_bl_close(&b));
    f=fake();f.power=4;
    CHECK(!panel_bl_start(&b,&ops,&f));CHECK(!panel_bl_apply(&b,30));
    CHECK(!panel_bl_close(&b)&&f.level==123&&f.power==4);
    CHECK(f.log_a[2]==PANEL_BL_POWER&&f.log_v[2]==4&&f.log_a[3]==PANEL_BL_BRIGHTNESS);
    f=fake();f.no_power=1;f.no_actual=1;
    CHECK(!panel_bl_start(&b,&ops,&f)&&!b.has_power);
    CHECK(!panel_bl_apply(&b,0)&&f.writes==1&&f.level==0);
    CHECK(panel_bl_actual(&b,&n)<0&&errno==ENOENT);
    CHECK(!panel_bl_close(&b)&&f.writes==2&&f.level==123);
    f=fake();CHECK(!panel_bl_start(&b,&ops,&f));CHECK(!panel_bl_close(&b)&&f.writes==0);
    for(unsigned i=1;i<=3;i++){
        f=fake();f.fail_read=i;CHECK(panel_bl_start(&b,&ops,&f)<0&&!b.ops&&!f.writes);
    }
    f=fake();f.power_error=1;CHECK(panel_bl_start(&b,&ops,&f)<0&&!f.writes);
    f=fake();f.max=0;CHECK(panel_bl_start(&b,&ops,&f)<0&&!f.writes);
    f=fake();f.level=256;CHECK(panel_bl_start(&b,&ops,&f)<0&&!f.writes);
    f=fake();f.power=1;CHECK(panel_bl_start(&b,&ops,&f)<0&&!f.writes);
    for(unsigned i=1;i<=2;i++)for(unsigned mutated=0;mutated<2;mutated++){
        f=fake();CHECK(!panel_bl_start(&b,&ops,&f));f.fail_write=i;f.mutate_first=mutated;
        CHECK(panel_bl_apply(&b,0)<0&&b.failed);unsigned count=f.writes;
        CHECK(panel_bl_apply(&b,80)<0&&f.writes==count);
        CHECK(!panel_bl_close(&b)&&f.level==123&&f.power==0);
    }
    f=fake();CHECK(!panel_bl_start(&b,&ops,&f));f.wrong_read=f.reads+2;
    CHECK(panel_bl_apply(&b,80)<0&&b.failed);CHECK(!panel_bl_close(&b)&&f.level==123);
    f=fake();CHECK(!panel_bl_start(&b,&ops,&f));CHECK(!panel_bl_apply(&b,10));f.max=100;
    unsigned before=f.writes;
    CHECK(panel_bl_apply(&b,100)<0&&errno==ESTALE&&f.writes==before);
    CHECK(panel_bl_close(&b)<0&&f.writes==before&&!b.ops);
    f=fake();CHECK(!panel_bl_start(&b,&ops,&f));CHECK(!panel_bl_apply(&b,0));
    f.fail_write=f.writes+1;CHECK(panel_bl_close(&b)<0&&!b.ops);
    /* A real backend never follows arbitrary paths or writes test files. */
    CHECK(panel_bl_open_device("../leds")<0&&errno==EINVAL);
    CHECK(panel_bl_open_device("/tmp/brightness")<0&&errno==EINVAL);
    CHECK(panel_bl_open_device("..")<0&&errno==EINVAL);
    int dir=open("/tmp",O_RDONLY);CHECK(dir>=0);
    CHECK(panel_bl_linux_ops.read_attr(&dir,PANEL_BL_MAX,&n)<0&&errno==ENODEV);
    CHECK(panel_bl_linux_ops.write_attr(&dir,PANEL_BL_BRIGHTNESS,1)<0&&errno==ENODEV);
    close(dir);
}
/* Policy + adapter end to end: mock sysfs, real PanelState, explicit
 * simulated scanout confirmation. No test touches a physical display. */
static void integration(void){
    PanelPower p;PanelState s;PanelBacklight b={0};Fake f=fake();
    panel_init(&s,1);panel_connect(&s,1);s.page=PANEL_VOICE;
    CHECK(!panel_bl_start(&b,&ops,&f));
    CHECK(!panel_power_init(&p,&s,0,1));
    CHECK(!panel_bl_apply(&b,panel_power_brightness(&p,&s))&&f.level==0&&f.power==4);
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),1)==1);
    CHECK(!panel_bl_apply(&b,panel_power_brightness(&p,&s))&&f.level==179&&f.power==0);
    CHECK(!panel_power_set_prefs(&p,&s,ROOM_SALON,(PanelPowerPrefs){70,25,100,200},1));
    CHECK(!panel_power_tick(&p,&s,100));
    CHECK(!panel_bl_apply(&b,panel_power_brightness(&p,&s))&&f.level==64);
    uint64_t previous=panel_power_frame_token(&p);
    CHECK(!panel_power_tick(&p,&s,200));
    CHECK(!panel_bl_apply(&b,panel_power_brightness(&p,&s))&&f.level==0&&f.power==4);
    unsigned count=f.writes;
    CHECK(!panel_power_tick(&p,&s,201)&&!panel_bl_apply(&b,panel_power_brightness(&p,&s))&&f.writes==count);
    PanelRect talk=panel_ptt_rect(800,480);
    touch(&p,&s,800,480,talk,PANEL_DOWN,202);CHECK(!s.pressing);
    CHECK(panel_power_frame_presented(&p,&s,previous,203)==0);
    CHECK(!panel_bl_apply(&b,panel_power_brightness(&p,&s))&&f.level==0&&f.power==4);
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),204)==1);
    CHECK(!panel_bl_apply(&b,panel_power_brightness(&p,&s))&&f.level==179&&f.power==0);
    touch(&p,&s,800,480,talk,PANEL_UP,205);CHECK(!s.pressing);
    touch(&p,&s,800,480,talk,PANEL_DOWN,206);CHECK(s.pressing);
    touch(&p,&s,800,480,talk,PANEL_UP,207);CHECK(!s.pressing);
    CHECK(!panel_bl_close(&b)&&f.level==123&&f.power==0);
}
int main(void){
    gesture_tests(800,480);gesture_tests(1280,800);policy_tests();backlight_tests();integration();
    printf("Screen power: %u assertions passed (policy + fake backlight + real UI)\n",checks);
    return 0;
}
