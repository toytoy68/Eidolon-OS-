#define _POSIX_C_SOURCE 200809L
#include "panel_kms.h"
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
    unsigned r=0,bpp=0,seconds=0;
    if (argc!=6||strcmp(argv[1],"--lab-live")||num(argv[3],270,&r)||
        !(r==0||r==90||r==180||r==270)||num(argv[4],32,&bpp)||
        !(bpp==16||bpp==32)||num(argv[5],60,&seconds)||seconds<1) {
        fprintf(stderr,"usage (dedicated lab card ONLY): %s --lab-live /dev/dri/cardN ROTATION 16|32 SECONDS(1..60)\n",argv[0]);
        return 2;
    }
    struct sigaction sa={0}; sa.sa_handler=handle_stop; sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT,&sa,NULL)<0||sigaction(SIGTERM,&sa,NULL)<0) { perror("signal"); return 1; }
    /* 1280x800 logical, including a physically portrait 800x1280 mode. */
    const int w=1280,h=800;
    size_t len=(size_t)w*h*sizeof(uint16_t);
    uint16_t *pixels=calloc(1,len);
    if (!pixels) { perror("surface"); return 1; }
    PanelSurface s={pixels,w,h,w};
    PanelState state; panel_init(&state,0);
    panel_set_pet(&state,ROOM_SALON,1); state.page=PANEL_HOME;
    uint64_t now;
    if (monotonic(&now)<0) { perror("clock"); free(pixels); return 1; }
    panel_tick(&state,now); clock_update(&state);
    if (panel_draw(&state,s)<0) { free(pixels); return 1; }
    if (stop) { free(pixels); return 0; }
    int fd=panel_kms_open_card(argv[2]);
    if (fd<0) { perror("card"); free(pixels); return 3; }
    PanelKms k={0};
    if (panel_kms_start(&k,&panel_kms_linux_ops,&fd,r,bpp,s,len)<0) {
        perror("KMS start (requires idle exclusive card)"); close(fd); free(pixels); return 3;
    }
    int ret=0; unsigned frames=1, flips=0;
    if (monotonic(&now)<0) { perror("clock"); ret=1; goto done; }
    uint64_t start=now,next=now+166;
    /* Offline display only. No tactile, audio, disk writes or network.
     * Render at ~6 fps, service completion every 10 ms without blocking. */
    while (!stop) {
        if (monotonic(&now)<0) { perror("clock"); ret=1; break; }
        if (now-start>=(uint64_t)seconds*1000u) break;
        int n=panel_kms_service(&k,now);
        if (n<0) { perror("KMS event"); ret=4; break; }
        flips+=(unsigned)n;
        if (!k.pending && now>=next) {
            panel_tick(&state,now);
            clock_update(&state);
            if (panel_draw(&state,s)<0) { ret=1; break; }
            /* Re-sample after drawing: deadline must start at submission. */
            if (monotonic(&now)<0) { perror("clock"); ret=1; break; }
            if (panel_kms_submit(&k,s,len,now)<0) { perror("KMS flip"); ret=4; break; }
            frames++; next=now+166;
        }
        struct timespec pause={.tv_nsec=10000000};
        (void)nanosleep(&pause,NULL);
    }
done:
    fprintf(stderr,"KMS lab: %u frames incl. initial; %u confirmed flips\n",frames,flips);
    if (panel_kms_close(&k)<0) { perror("KMS cleanup"); ret=4; }
    close(fd); free(pixels); return ret;
}
