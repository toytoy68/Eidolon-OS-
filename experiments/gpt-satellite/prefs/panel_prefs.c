#include "panel_prefs.h"
#include <string.h>

/* Version 1 record (64 bytes):
 * 0..3 EPPF; 4 version, 5 room count, 6 selected room, 7 pet mask;
 * 8..11 zero; four 12-byte entries: widgets, active %, dim %, zero,
 * LE32 dim ms, LE32 off ms. 60..63 LE32 IEEE CRC of bytes 0..59.
 * CRC detects corruption, not authentication. */
typedef char room_count_v1_must_be_four[(ROOM_COUNT==4)?1:-1];
typedef char widget_count_v1_must_fit_octet[(W_COUNT<=8)?1:-1];
static uint32_t crc32(const uint8_t *p,size_t n){
    uint32_t crc=UINT32_MAX;
    for(size_t i=0;i<n;i++){
        crc^=p[i];for(unsigned j=0;j<8;j++)crc=(crc>>1)^(UINT32_C(0xedb88320)&(0u-(crc&1u)));
    }
    return crc^UINT32_MAX;
}
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static uint32_t get32(const uint8_t *p){uint32_t v=0;for(unsigned i=0;i<4;i++)v|=(uint32_t)p[i]<<(i*8);return v;}
static int widgets_ok(unsigned mask){
    if(mask>>W_COUNT)return 0;
    unsigned n=0;while(mask){n+=mask&1u;mask>>=1;}return n<=4;
}
int panel_prefs_encode(const PanelState *ui,uint8_t out[PANEL_PREFS_BYTES]){
    if(!ui||!out||(unsigned)ui->room>=ROOM_COUNT||ui->pet_rooms>>ROOM_COUNT)return -1;
    for(unsigned i=0;i<ROOM_COUNT;i++)
        if(!widgets_ok(ui->widgets[i])||!panel_screen_prefs_valid(ui->screen[i]))return -1;
    uint8_t rec[PANEL_PREFS_BYTES]={0};
    memcpy(rec,"EPPF",4);rec[4]=1;rec[5]=ROOM_COUNT;rec[6]=(uint8_t)ui->room;rec[7]=(uint8_t)ui->pet_rooms;
    for(unsigned i=0;i<ROOM_COUNT;i++){
        uint8_t *p=rec+12+i*12;PanelPowerPrefs v=ui->screen[i];
        p[0]=(uint8_t)ui->widgets[i];p[1]=(uint8_t)v.active_pct;p[2]=(uint8_t)v.dim_pct;
        put32(p+4,v.dim_ms);put32(p+8,v.off_ms);
    }
    put32(rec+60,crc32(rec,60));memcpy(out,rec,sizeof rec);return 0;
}
int panel_prefs_decode(PanelState *ui,const uint8_t *rec,size_t n){
    if(!ui||!rec||n!=PANEL_PREFS_BYTES||memcmp(rec,"EPPF",4)||
       rec[4]!=1||rec[5]!=ROOM_COUNT||rec[6]>=ROOM_COUNT||
       rec[7]>>ROOM_COUNT||rec[8]||rec[9]||rec[10]||rec[11]||
       get32(rec+60)!=crc32(rec,60))return -1;
    PanelPowerPrefs screens[ROOM_COUNT];unsigned widgets[ROOM_COUNT];
    for(unsigned i=0;i<ROOM_COUNT;i++){
        const uint8_t *p=rec+12+i*12;
        PanelPowerPrefs v={p[1],p[2],get32(p+4),get32(p+8)};
        if(p[3]||!widgets_ok(p[0])||!panel_screen_prefs_valid(v))return -1;
        screens[i]=v;widgets[i]=p[0];
    }
    /* No transient or sensitive state is deserialized. Caller loads before
     * session startup; do not use to replace a live runtime. */
    memcpy(ui->screen,screens,sizeof screens);memcpy(ui->widgets,widgets,sizeof widgets);
    ui->room=(PanelRoom)rec[6];ui->pet_rooms=rec[7];
    ui->prefs_dirty=0;ui->prefs_save_requested=0;
    return 0;
}

static PanelPrefsStatus worker_error(unsigned code){
    switch(code){
    case PP_INVALID:return PREFS_INVALID;
    case PP_IO:return PREFS_ERROR;
    case PP_VERSION:return PREFS_VERSION;
    case PP_CORRUPT:return PREFS_CORRUPT;
    case PP_UNSAFE:return PREFS_UNSAFE;
    case PP_UNCERTAIN:return PREFS_UNCERTAIN;
    case PP_STALE:return PREFS_STALE;
    default:return PREFS_UNAVAILABLE;
    }
}
int panel_prefs_worker_init(PanelState *ui,unsigned code,const uint8_t *record,size_t n){
    if(!ui)return -1;
    if(code==PP_LOADED){
        if(panel_prefs_decode(ui,record,n))return -1;
        ui->prefs_status=PREFS_SAVED;return 0;
    }
    if(code==PP_ABSENT){
        ui->prefs_status=PREFS_PENDING;ui->prefs_dirty=1;ui->prefs_save_requested=0;return 0;
    }
    if(code<PP_INVALID||code>PP_STALE)return -1;
    /* A refusal at startup never permits writing to an unverified store. */
    ui->prefs_status=(code==PP_INVALID||code==PP_IO)?PREFS_UNAVAILABLE:worker_error(code);
    ui->prefs_dirty=1;ui->prefs_save_requested=0;return 0;
}
void panel_prefs_worker_sent(PanelState *ui){
    if(!ui||!panel_prefs_can_save(ui))return;
    ui->prefs_status=PREFS_SAVING;ui->prefs_dirty=1;
}
int panel_prefs_worker_response(PanelState *ui,unsigned code,uint32_t seq,
                                uint32_t sent_seq,int in_flight,const uint8_t sent[PANEL_PREFS_BYTES]){
    if(!ui)return -1;
    if(!in_flight||!seq||seq!=sent_seq)return 0;
    if(code<PP_SAVED||code>PP_STALE||!sent||!panel_prefs_can_save(ui))return -1;
    uint8_t current[PANEL_PREFS_BYTES];
    int same=panel_prefs_encode(ui,current)==0&&!memcmp(current,sent,sizeof current);
    if(code==PP_SAVED||code==PP_UNCHANGED){
        ui->prefs_status=same?PREFS_SAVED:PREFS_PENDING;ui->prefs_dirty=!same;
        if(same)ui->prefs_save_requested=0;
    }else if(code==PP_QUOTA||code==PP_SUPERSEDED){
        ui->prefs_status=(code==PP_QUOTA&&same)?PREFS_QUOTA:PREFS_PENDING;
        ui->prefs_dirty=1;
    }else{
        ui->prefs_status=worker_error(code);ui->prefs_dirty=1;
        if(!panel_prefs_can_save(ui))ui->prefs_save_requested=0;
    }
    return 1;
}
void panel_prefs_worker_dead(PanelState *ui){
    if(!ui)return;
    /* Preserve an earlier permanent refusal, rather than hide its cause. */
    if(panel_prefs_can_save(ui)||ui->prefs_status==PREFS_RAM)ui->prefs_status=PREFS_UNAVAILABLE;
    ui->prefs_dirty=1;ui->prefs_save_requested=0;
}
