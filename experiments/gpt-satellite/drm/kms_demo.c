#define _POSIX_C_SOURCE 200809L
#include "panel_kms.h"
#include "../power/panel_power.h"
#include "../power/panel_backlight.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void handle_stop(int sig) { (void)sig; stop=1; }
static int monotonic(uint64_t *ms) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)<0) return -1;
    *ms=(uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
    return 0;
}
static int num(const char *s,unsigned max,unsigned *out) {
    if (!s||!*s) return -1;
    for (const char *p=s;*p;p++) if (*p<'0'||*p>'9') return -1;
    char *end; errno=0; unsigned long n=strtoul(s,&end,10);
    if (errno||*end||n>max) return -1;
    *out=(unsigned)n; return 0;
}
static void clock_update(PanelState *s) {
    time_t t=time(NULL); struct tm v;
    if (localtime_r(&t,&v)) (void)panel_set_clock(s,(PanelClock){
        v.tm_year+1900,v.tm_mon+1,v.tm_mday,v.tm_hour,v.tm_min,v.tm_sec});
}
int main(int argc,char **argv) {
    unsigned r=0,bpp=0,seconds=0,room=0;
    int use_power=argc==9&&!strcmp(argv[6],"--backlight");
    if ((argc!=6&&!use_power)||strcmp(argv[1],"--lab-live")||num(argv[3],270,&r)||
        !(r==0||r==90||r==180||r==270)||num(argv[4],32,&bpp)||
        !(bpp==16||bpp==32)||num(argv[5],60,&seconds)||seconds<1||
        (use_power&&num(argv[8],ROOM_COUNT-1,&room))) {
        fprintf(stderr,"usage (dedicated lab card ONLY): %s --lab-live /dev/dri/cardN ROTATION 16|32 SECONDS(1..60) [--backlight NAME ROOM(0..3)]\n",argv[0]);
        return 2;
    }
    struct sigaction sa={0}; sa.sa_handler=handle_stop; sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT,&sa,NULL)<0||sigaction(SIGTERM,&sa,NULL)<0) { perror("signal"); return 1; }
    const int w=1280,h=800;
    size_t len=(size_t)w*h*sizeof(uint16_t);
    uint16_t *pixels=calloc(1,len);
    if (!pixels) { perror("surface"); return 1; }
    PanelSurface s={pixels,w,h,w};
    PanelState state; panel_init(&state,0);
    panel_set_pet(&state,ROOM_SALON,1); state.page=PANEL_HOME;
    PanelKms k={0};PanelPower power={0};PanelBacklight bl={0};
    int fd=-1,blfd=-1,ret=0;unsigned frames=0,flips=0;
    uint64_t now,submitted_generation=0;
    if (use_power) {
        /* Snapshot the explicitly selected backlight before activating KMS.
         * No write until first frame has been displayed successfully. */
        blfd=panel_bl_open_device(argv[7]);
        if(blfd<0||panel_bl_start(&bl,&panel_bl_linux_ops,&blfd)<0) {
            perror("backlight open/snapshot");ret=3;goto done;
        }
        if(panel_set_room(&state,(int)room)<0){ret=2;goto done;}
        state.page=PANEL_WELCOME;
    }
    if (monotonic(&now)<0) { perror("clock");ret=1;goto done; }
    panel_tick(&state,now); clock_update(&state);
    if (panel_draw(&state,s)<0) { ret=1;goto done; }
    if (stop) goto done;
    fd=panel_kms_open_card(argv[2]);
    if (fd<0) { perror("card");ret=3;goto done; }
    if (panel_kms_start(&k,&panel_kms_linux_ops,&fd,r,bpp,s,len)<0) {
        perror("KMS start (requires idle exclusive card)");ret=3;goto done;
    }
    frames=1;
    if (monotonic(&now)<0) { perror("clock"); ret=1; goto done; }
    if(use_power){
        /* Lab-only compressed timers; actual profile defaults unchanged.
         * No tactile in this binary: awake/dim/off cycle then restore. */
        if(panel_power_init(&power,&state,now,1)<0){ret=1;goto done;}
        PanelPowerPrefs prefs=state.screen[room];prefs.dim_ms=2000;prefs.off_ms=5000;
        if(panel_power_set_prefs(&power,&state,(int)room,prefs,now)<0||
           panel_power_frame_presented(&power,&state,panel_power_frame_token(&power),now)!=1){
            ret=1;goto done;
        }
        fprintf(stderr,"Backlight lab only: room %u, %u%% -> %u%% after 2s -> off request after 5s\n",
                room,prefs.active_pct,prefs.dim_pct);
        if(panel_bl_apply(&bl,panel_power_brightness(&power,&state))<0){
            perror("backlight set");ret=4;goto done;
        }
    }
    uint64_t start=now,next=now+166;
    /* Offline display only. While dark, service flips/timers but don't draw.
     * With no --backlight option, behaviour of the previous demo unchanged. */
    while (!stop) {
        if (monotonic(&now)<0) { perror("clock"); ret=1; break; }
        if (now-start>=(uint64_t)seconds*1000u) break;
        if(use_power&&panel_power_tick(&power,&state,now)<0){ret=4;break;}
        int n=panel_kms_service(&k,now);
        if (n<0) { perror("KMS event"); ret=4; break; }
        flips+=(unsigned)n;
        if(use_power&&n>0&&panel_power_frame_presented(&power,&state,submitted_generation,now)<0){
            ret=4;break;
        }
        if(use_power&&panel_bl_apply(&bl,panel_power_brightness(&power,&state))<0){
            perror("backlight set");ret=4;break;
        }
        unsigned interval=use_power?panel_power_frame_interval(&power):166;
        if(interval&&!k.pending&&now>=next) {
            submitted_generation=use_power?panel_power_frame_token(&power):0;
            panel_tick(&state,now);clock_update(&state);
            if(panel_draw(&state,s)<0){ret=1;break;}
            if(monotonic(&now)<0){perror("clock");ret=1;break;}
            if(use_power){
                if(panel_power_tick(&power,&state,now)<0){ret=4;break;}
                interval=panel_power_frame_interval(&power);
            }
            if(interval&&(!use_power||submitted_generation==panel_power_frame_token(&power))){
                if(panel_kms_submit(&k,s,len,now)<0){perror("KMS flip");ret=4;break;}
                frames++;next=now+interval;
            }
        }
        struct timespec pause={.tv_nsec=10000000};
        (void)nanosleep(&pause,NULL);
    }
done:
    fprintf(stderr,"KMS lab: %u frames incl. initial; %u confirmed flips\n",frames,flips);
    if(panel_kms_close(&k)<0){perror("KMS cleanup");ret=4;}
    if(fd>=0)close(fd);
    if(panel_bl_close(&bl)<0){perror("backlight restore");ret=4;}
    if(blfd>=0)close(blfd);
    free(pixels);return ret;
}
