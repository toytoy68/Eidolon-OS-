#define _GNU_SOURCE
#include "sat_hal.h"
#include "sat_hal_linux.h"
#include "panel.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <linux/input.h>
#include <linux/fb.h>
#include <sys/mman.h>
#include <stdarg.h>
#include <fcntl.h>
/* External conformance harness: use the exact Claude HAL checkout, never /dev.
 * Link the wrappers listed in the review report; all fbdev responses are fake. */
static int failures,checks;
#define CHECK(cond,msg) do{checks++;if(!(cond)){failures++;printf("FAIL: %s\n",msg);}else printf("OK: %s\n",msg);}while(0)
static SatCalib cal={0,799,0,479,0,0,0,800,480,0,0};
static uint64_t now;
static int counts[5];
static void deliver(PanelState*s,SatEvent*e){
    PanelPointerEvent p;
    switch(e->type){
      case SAT_EV_DOWN:p=PANEL_DOWN;break;
      case SAT_EV_MOVE:p=PANEL_MOVE;break;
      case SAT_EV_UP:p=PANEL_UP;break;
      case SAT_EV_CANCEL:p=PANEL_CANCEL;break;
      default:assert(0);return;
    }
    counts[e->type]++;
    panel_pointer(s,800,480,e->x,e->y,p,e->t_ms);
}
static void feed(SatInput*in,PanelState*s,int t,int c,int v){
    SatEvent ev;
    if(sat_input_feed(in,t,c,v,++now,&ev))deliver(s,&ev);
}
static void report(SatInput*i,PanelState*s){feed(i,s,EV_SYN,SYN_REPORT,0);}
static void start(SatInput*i,PanelState*s){
    memset(counts,0,sizeof counts);now=0;assert(!sat_input_init(i,&cal));panel_init(s,1);panel_connect(s,1);s->page=PANEL_VOICE;
}
static void contact(SatInput*i,PanelState*s,int slot,int tracking,int x,int y){
    feed(i,s,EV_ABS,ABS_MT_SLOT,slot);feed(i,s,EV_ABS,ABS_MT_TRACKING_ID,tracking);
    if(tracking>=0){feed(i,s,EV_ABS,ABS_MT_POSITION_X,x);feed(i,s,EV_ABS,ABS_MT_POSITION_Y,y);}
}
static void check_cancel_release(void){
    SatInput i;PanelState s;start(&i,&s);
    contact(&i,&s,0,10,400,328);report(&i,&s);assert(s.pressing);
    contact(&i,&s,1,11,410,330);report(&i,&s);assert(!s.pressing&&s.pointer_down);
    contact(&i,&s,0,-1,0,0);report(&i,&s);
    contact(&i,&s,1,-1,0,0);report(&i,&s);
    printf("CANCEL + tous leves: HAL UP=%d, panel.pointer_down=%d\n",counts[SAT_EV_UP],s.pointer_down);
    CHECK(counts[SAT_EV_UP]==1&&!s.pointer_down,"CANCEL followed by verified all-up must emit an UP");
    contact(&i,&s,0,12,400,328);report(&i,&s);
    printf("nouvel appui ignoré: HAL DOWN=%d, panel.pressing=%d\n",counts[SAT_EV_DOWN],s.pressing);
    CHECK(counts[SAT_EV_DOWN]==2&&s.pressing,"fresh DOWN after all-up starts a new gesture");
}
static void check_batch(void){
    int p[2];assert(!pipe(p));struct input_event e[6];memset(e,0,sizeof e);
    e[0].type=EV_ABS;e[0].code=ABS_MT_TRACKING_ID;e[0].value=1;
    e[1].type=EV_ABS;e[1].code=ABS_MT_POSITION_X;e[1].value=400;
    e[2].type=EV_ABS;e[2].code=ABS_MT_POSITION_Y;e[2].value=328;
    e[3].type=EV_SYN;e[3].code=SYN_REPORT;
    e[4].type=EV_ABS;e[4].code=ABS_MT_TRACKING_ID;e[4].value=-1;
    e[5].type=EV_SYN;e[5].code=SYN_REPORT;
    assert(write(p[1],e,sizeof e)==sizeof e);close(p[1]);
    SatInput i;PanelState s;start(&i,&s);SatEvent o[1];
    int a=sat_evdev_read(p[0],&i,1,o,1);assert(a==1&&o[0].type==SAT_EV_DOWN);deliver(&s,&o[0]);
    int b=sat_evdev_read(p[0],&i,2,o,1);if(b==1)deliver(&s,&o[0]);close(p[0]);
    printf("batch capacité 1: premier=%d, suivant=%d, HAL.down=%d, panel.pressing=%d\n",a,b,i.down,s.pressing);
    CHECK(b==1&&o[0].type==SAT_EV_UP&&!s.pressing,"read output capacity cannot discard a pending UP");
}
static void check_drop_idle(void){
    SatInput i;PanelState s;start(&i,&s);
    feed(&i,&s,EV_SYN,SYN_DROPPED,0);report(&i,&s);
    /* Simulates current contact state appearing after the discard boundary.
       Without an explicit all-up state check the new DOWN is unqualified. */
    contact(&i,&s,0,10,400,328);report(&i,&s);
    printf("SYN_DROPPED au repos: CANCEL=%d, DOWN=%d, panel.pressing=%d\n",counts[SAT_EV_CANCEL],counts[SAT_EV_DOWN],s.pressing);
    CHECK(counts[SAT_EV_CANCEL]>=1&&!s.pressing,"SYN_DROPPED even while idle: no arm before verified resync");
}
/* fake fbdev: visible 16x16, 32 byte stride, mmap length 512.
 * yoffset=8 means the visible page exceeds mapped storage. The buffer is
 * never touched by the test. No real device is accessed. */
enum { FAKE_FD=9876 };
static unsigned char fake_mem[512];
static unsigned fake_yoffset, fake_xoffset;
int __wrap_open(const char*path,int flags,...){(void)flags;assert(!strcmp(path,"/dev/fb0"));return FAKE_FD;}
int __real_close(int fd);
int __wrap_close(int fd){return fd==FAKE_FD?0:__real_close(fd);}
int __wrap_ioctl(int fd,unsigned long req,...){
    assert(fd==FAKE_FD);va_list ap;va_start(ap,req);void*arg=va_arg(ap,void*);va_end(ap);
    if(req==FBIOGET_VSCREENINFO){
        struct fb_var_screeninfo *v=arg;memset(v,0,sizeof *v);v->xres=16;v->yres=16;
        v->xres_virtual=16+fake_xoffset;v->yres_virtual=16+fake_yoffset;
        v->xoffset=fake_xoffset;v->yoffset=fake_yoffset;v->bits_per_pixel=16;
        v->red.offset=11;v->red.length=5;v->green.offset=5;v->green.length=6;v->blue.length=5;return 0;
    }
    if(req==FBIOGET_FSCREENINFO){
        struct fb_fix_screeninfo *f=arg;memset(f,0,sizeof *f);
        f->type=FB_TYPE_PACKED_PIXELS;f->visual=FB_VISUAL_TRUECOLOR;f->line_length=32;f->smem_len=sizeof fake_mem;return 0;
    }
    return -1;
}
void*__wrap_mmap(void*addr,size_t len,int prot,int flags,int fd,off_t off){
    (void)addr;(void)prot;(void)flags;(void)off;assert(fd==FAKE_FD&&len==sizeof fake_mem);return fake_mem;
}
int __wrap_munmap(void*addr,size_t len){assert(addr==fake_mem&&len==sizeof fake_mem);return 0;}
static void check_fb_offset(void){
    SatFb fb;size_t len;
    fake_xoffset=0;fake_yoffset=8;
    int fd=sat_fbdev_open("/dev/fb0",0,&fb,&len);
    CHECK(fd<0,"fake fbdev: reject yoffset + visible height beyond mmap");
    if(fd>=0)__wrap_close(fd);
    fake_yoffset=0;fake_xoffset=8;
    fd=sat_fbdev_open("/dev/fb0",0,&fb,&len);
    CHECK(fd<0,"fake fbdev: reject xoffset + visible width beyond stride");
    if(fd>=0)__wrap_close(fd);
}
int main(void){
    check_cancel_release();check_batch();check_drop_idle();check_fb_offset();
    printf("HAL contract: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
