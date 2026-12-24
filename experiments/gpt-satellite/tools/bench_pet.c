/* Host-only comparison of full frame draw with and without the mascot.
 * Absolute times on a PC do not predict the real tablet or framebuffer copy.
 */
#define _POSIX_C_SOURCE 200809L
#include "../ui/panel.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static double ms(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))exit(2);
    return t.tv_sec*1000.0+t.tv_nsec/1000000.0;
}
static void bench(int w,int h){
    uint16_t *p=calloc((size_t)w*h,sizeof *p);if(!p)exit(2);
    PanelSurface surf={p,w,h,w};PanelState s;panel_init(&s,0);
    double total[2]={0,0};const int n=240;
    if(panel_draw(&s,surf))exit(2);
    for(int i=0;i<n;++i){
        panel_tick(&s,(uint64_t)i*200);
        for(int k=0;k<2;k++){
            int pet=(i+k)%2;
            if(panel_set_pet(&s,ROOM_SALON,pet))exit(2);
            double a=ms();
            if(panel_draw(&s,surf))exit(2);
            total[pet]+=ms()-a;
        }
    }
    printf("%dx%d: off %.3f ms | on %.3f ms | delta %+.3f ms/frame (%d draws each)\n",
           w,h,total[0]/n,total[1]/n,(total[1]-total[0])/n,n);
    free(p);
}
int main(void){bench(800,480);bench(1280,800);}
