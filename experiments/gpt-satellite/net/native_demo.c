/* Host-only test harness. An actual HAL event loop uses the same nonblocking
 * client API, never this scripted gesture. No microphone or system API. */
#define _POSIX_C_SOURCE 200809L
#include "tls_openssl.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int monotonic_ms(uint64_t*out){
    struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts)||ts.tv_sec<0)return -1;
    *out=(uint64_t)ts.tv_sec*1000u+(uint64_t)ts.tv_nsec/1000000u;return 0;
}
/* Host harness only: save the *received* and rendered visual to PPM. */
static int save_ppm(PanelState*s,int w,const char*path,int full){
    int h=w==800?480:800;
    if(full){
        PanelRect r=panel_visual_rect(w,h);
        panel_pointer(s,w,h,r.x+1,r.y+1,PANEL_DOWN,s->now_ms);
        panel_pointer(s,w,h,-1,-1,PANEL_UP,s->now_ms);
        if(s->page!=PANEL_VISUAL)return -1;
    }
    uint16_t *pixels=calloc((size_t)w*h,sizeof *pixels);if(!pixels)return -1;
    if(panel_draw(s,(PanelSurface){pixels,w,h,w})){free(pixels);return -1;}
    FILE*f=fopen(path,"wb");if(!f){free(pixels);return -1;}
    int rc=fprintf(f,"P6\n%d %d\n255\n",w,h)<0?-1:0;
    for(size_t i=0;!rc&&i<(size_t)w*h;i++){
        uint16_t c=pixels[i];unsigned char rgb[3]={(unsigned char)(((c>>11)&31)*255/31),
          (unsigned char)(((c>>5)&63)*255/63),(unsigned char)((c&31)*255/31)};
        if(fwrite(rgb,1,3,f)!=3)rc=-1;
    }
    if(fclose(f))rc=-1;
    free(pixels);return rc;
}
int main(int argc,char**argv){
    if(argc!=8&&argc!=9&&argc!=11&&argc!=12){fprintf(stderr,"usage: %s IP PORT NAME CA CERT KEY SERVER_SPKI_SHA256 [voice|watch|chat|core|image|detail|chart|bars [800|1280 OUT.ppm [full]]]\n",argv[0]);return 2;}
    char*end;errno=0;long port=strtol(argv[2],&end,10);
    int voice=argc>=9&&!strcmp(argv[8],"voice"),watch=argc>=9&&!strcmp(argv[8],"watch");
    int image=argc>=9&&!strcmp(argv[8],"image"),chart=argc>=9&&!strcmp(argv[8],"chart"),bars=argc>=9&&!strcmp(argv[8],"bars");
    int detail=argc>=9&&!strcmp(argv[8],"detail");
    int core=argc>=9&&!strcmp(argv[8],"core");
    int visual=image||detail||chart||bars,chat=(argc>=9&&!strcmp(argv[8],"chat"))||visual||core;
    if(errno||!*argv[2]||*end||port<1||port>65535||(argc>=9&&!voice&&!watch&&!chat))return 2;
    int width=800;
    if(argc>=11){
        if(!chat||(strcmp(argv[9],"800")&&strcmp(argv[9],"1280"))||(argc==12&&strcmp(argv[11],"full")))return 2;
        width=!strcmp(argv[9],"800")?800:1280;
    }
    signal(SIGPIPE,SIG_IGN);
    PanelState state;SatClient c;SatTls tls;panel_init(&state,voice);state.chat_capable=chat;
    static uint16_t arena[PANEL_IMAGE_PIXELS];
    if(visual&&panel_visual_attach(&state,arena,PANEL_IMAGE_PIXELS))return 1;
    sat_client_init(&c,&state);sat_tls_init(&tls);
    uint64_t now,started,release_at=0,healthy_since=0;int gesture=0,rc=1,snapshots=0;
    if(monotonic_ms(&now))return 1;
    started=now;
    if(sat_tls_open(&tls,argv[1],(int)port,argv[3],argv[4],argv[5],argv[6],argv[7],now))goto done;
    for(;;){
        if(monotonic_ms(&now)||now-started>=12000)goto done;
        if(c.started&&sat_client_check(&c,now))goto done;
        SatFrame f;int event=sat_tls_step(&tls,now,&f);
        if(event<0)goto done;
        if(event==1){if(monotonic_ms(&now))goto done;sat_client_start(&c,now);puts("TLS authenticated");}
        if(event==2){
            unsigned type=c.pending;
            if(monotonic_ms(&now)||sat_client_accept(&c,now,&f))goto done;
            if(type==SAT_SNAP_GET){snapshots++;printf("snapshot solar=%d house=%d battery=%d alerts=%d salon=%d\n",state.solar_w,state.house_w,state.battery_pct,state.alerts,state.temp_tenths[ROOM_SALON]);}
            if(type==SAT_PING)puts("pong");
            if(type==SAT_CLOCK_GET){PanelClock clock;if(panel_clock_read(&state,&clock))goto done;printf("clock %04d-%02d-%02d %02d:%02d:%02d offset=%d\n",clock.year,clock.month,clock.day,clock.hour,clock.minute,clock.second,c.utc_offset_minutes);}
            if(type==SAT_VOICE_BEGIN){puts("voice simulated begin acknowledged");release_at=now+100;}
            if(type==SAT_VOICE_END){puts("voice simulated end acknowledged");rc=0;goto done;}
        }
        if(c.ready&&c.have_snapshot&&c.have_clock){
            if(!healthy_since)healthy_since=now;
            if(!voice&&!watch&&!chat){rc=0;goto done;}
            if(watch&&now-healthy_since>=2300){if(snapshots>=2)rc=0;goto done;}
            if(chat){
                if(!gesture){
                    state.page=PANEL_CHAT;
                    const char *prompt=core?"Bonjour Eidolon, présente-toi.":detail?"Montre-moi une image détaillée.":image?"Montre-moi une image de la maison solaire.":chart?"Montre-moi la courbe solaire.":bars?"Montre-moi un histogramme des températures.":"Montre-moi un graphique de l'énergie, s'il te plaît.";
                    if(panel_chat_edit(&state,prompt))goto done;
                    PanelRect r=panel_chat_send_rect(800,480,state.chat_keyboard);
                    panel_pointer(&state,800,480,r.x+1,r.y+1,PANEL_DOWN,now);
                    panel_pointer(&state,800,480,-1,-1,PANEL_UP,now);
                    if(state.chat_phase!=CHAT_BUSY)goto done;
                    gesture=1;
                }
                if(state.chat_phase==CHAT_DONE){
                    if((!core&&!state.chat_visual)||!state.chat_answer_len||(core&&state.chat_visual))goto done;
                    printf("chat: %s\n",state.chat_answer);
                    if(image||detail){if(state.chat_visual!=3)goto done;printf("image: %ux%u %zu pixels CRC %08x\n",state.image_width,state.image_height,state.image_received,(unsigned)(state.image_crc^UINT32_MAX));}
                    else if(chart||bars){if(state.chat_visual!=2||state.graph_style!=(unsigned)(bars?2:1))goto done;printf("chart: %u %u %u\n",state.graph_style,state.graph_unit,state.graph_count);}
                    else if(!core){if(state.chat_visual!=1)goto done;printf("visual: %d %d\n",state.chat_solar,state.chat_house);}
                    if(argc>=11&&save_ppm(&state,width,argv[10],argc==12))goto done;
                    rc=0;goto done;
                }
            }
            if(voice){
            PanelRect r=panel_ptt_rect(800,480);
            if(!gesture){state.page=PANEL_VOICE;panel_pointer(&state,800,480,r.x+1,r.y+1,PANEL_DOWN,now);gesture=1;}
            if(gesture==1&&release_at&&now>=release_at){panel_pointer(&state,800,480,-1,-1,PANEL_UP,now);gesture=2;}
            if(sat_client_check(&c,now))goto done;
            }
        }
        if(c.started){
            int req=sat_client_next(&c,now,&f);
            if(req<0||(req==1&&sat_tls_queue(&tls,&f,c.deadline)))goto done;
        }
        struct timespec delay={0,10000000};nanosleep(&delay,NULL);
    }
done:
    sat_client_close(&c);sat_tls_close(&tls);
    if(rc)fputs("EDL1 lab connection failed closed\n",stderr);
    return rc;
}
