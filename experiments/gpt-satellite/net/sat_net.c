#include "sat_net.h"
#include <string.h>
#define SEQ_MAX UINT32_C(2147483647)
static uint16_t u16(const uint8_t*p){return (uint16_t)((uint16_t)p[0]<<8|p[1]);}
static uint32_t u32(const uint8_t*p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static int s16(const uint8_t*p){unsigned v=u16(p);return v<=32767?(int)v:(int)v-65536;}
static void put16(uint8_t*p,uint16_t v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void put32(uint8_t*p,uint32_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static int valid_type(unsigned t){return t>=SAT_HELLO&&t<=SAT_CHAT_CHUNK;}
size_t sat_wire_size(const uint8_t h[SAT_HEADER]){
    if(memcmp(h,"EDL1",4)||h[5]||!valid_type(h[4])||u16(h+6)>SAT_PAYLOAD||!u32(h+8)||u32(h+8)>SEQ_MAX)return 0;
    return SAT_HEADER+u16(h+6);
}
size_t sat_encode(const SatFrame*f,uint8_t out[SAT_WIRE]){
    if(!f||!out||!valid_type(f->type)||f->len>SAT_PAYLOAD||!f->seq||f->seq>SEQ_MAX)return 0;
    memcpy(out,"EDL1",4);out[4]=f->type;out[5]=0;put16(out+6,f->len);put32(out+8,f->seq);
    memcpy(out+SAT_HEADER,f->data,f->len);return SAT_HEADER+f->len;
}
int sat_decode(const uint8_t*w,size_t n,SatFrame*out){
    if(!w||!out||n<SAT_HEADER||sat_wire_size(w)!=n)return -1;
    memset(out,0,sizeof *out);out->type=w[4];out->seq=u32(w+8);out->len=u16(w+6);memcpy(out->data,w+SAT_HEADER,out->len);return 0;
}
void sat_retry_failed(SatRetry*r,uint64_t now){
    unsigned delay=r->failures>=5?30000u:1000u<<r->failures;
    if(r->failures<5)r->failures++;
    r->next_ms=now>UINT64_MAX-delay?UINT64_MAX:now+delay;
}
void sat_retry_healthy(SatRetry*r){r->failures=0;r->next_ms=0;}
void sat_client_init(SatClient*c,PanelState*p){
    memset(c,0,sizeof *c);c->panel=p;c->caps=SAT_CAP_DISPLAY|(p->voice_capable?SAT_CAP_VOICE:0)|(p->chat_capable?SAT_CAP_CHAT:0)|((p->chat_capable&&p->image_pixels)?SAT_CAP_VISUAL:0);
}
void sat_client_close(SatClient*c){
    PanelState*p=c->panel;panel_connect(p,0);sat_client_init(c,p);
}
static int fail(SatClient*c){sat_client_close(c);return -1;}
void sat_client_start(SatClient*c,uint64_t now){
    sat_client_close(c);
    if(now<c->panel->now_ms)return;
    panel_tick(c->panel,now);c->started=1;c->last_io=now;
}
int sat_client_check(SatClient*c,uint64_t now){
    if(!c->started||now<c->panel->now_ms)return fail(c);
    panel_tick(c->panel,now);
    if(c->ready&&!c->panel->connected)return fail(c);
    if(!c->panel->voice_capable||c->panel->page!=PANEL_VOICE)panel_cancel(c->panel);
    if(c->pending&&now>=c->deadline)return fail(c);
    if(c->panel->chat_cancel||(c->panel->chat_phase==CHAT_BUSY&&
       (!(c->caps&SAT_CAP_CHAT)||!c->ready||c->voice_active||c->panel->pressing||
        (c->chat_deadline&&now>=c->chat_deadline))))return fail(c);
    if(!c->panel->pressing||((c->pending==SAT_VOICE_BEGIN||c->voice_active)&&c->voice_generation!=c->panel->ptt_generation)){
        if(c->pending==SAT_VOICE_BEGIN||(c->voice_active&&c->pending&&c->pending!=SAT_VOICE_END))return fail(c);
        if(c->voice_active)c->end_due=1;
    }
    return 0;
}
static int request(SatClient*c,uint8_t type,uint64_t now,SatFrame*out){
    if(!out||c->seq>=SEQ_MAX||now>UINT64_MAX-SAT_REQUEST_MS)return fail(c);
    memset(out,0,sizeof *out);out->type=type;out->seq=++c->seq;
    if(type==SAT_HELLO){out->len=1;out->data[0]=(uint8_t)c->caps;}
    c->pending=type;c->deadline=now+SAT_REQUEST_MS;return 1;
}
/* Each write contains complete UTF-8 scalars, still at most 48 bytes. */
static int chat_next(SatClient*c,uint64_t now,SatFrame*out){
    PanelState*p=c->panel;
    if(p->chat_phase!=CHAT_BUSY)return 0;
    if(!c->chat_stage){
        if(now>UINT64_MAX-SAT_CHAT_LIMIT_MS)return fail(c);
        c->chat_deadline=now+SAT_CHAT_LIMIT_MS;c->chat_sent=0;c->chat_part=0;
        return request(c,SAT_CHAT_BEGIN,now,out);
    }
    if(c->chat_stage==1){
        if(c->chat_sent==p->chat_question_len)return request(c,SAT_CHAT_SEND,now,out);
        size_t remain=p->chat_question_len-c->chat_sent,n=remain>SAT_PAYLOAD?SAT_PAYLOAD:remain;
        while(n<remain&&((unsigned char)p->chat_question[c->chat_sent+n]&0xc0)==0x80)n--;
        if(!n||request(c,SAT_CHAT_WRITE,now,out)!=1)return fail(c);
        c->chat_part=n;out->len=(uint16_t)n;memcpy(out->data,p->chat_question+c->chat_sent,n);return 1;
    }
    if(c->chat_stage==2&&now>=c->chat_next_ms)return request(c,SAT_CHAT_POLL,now,out);
    return 0;
}
int sat_client_next(SatClient*c,uint64_t now,SatFrame*out){
    if(sat_client_check(c,now))return -1;
    if(c->pending)return 0;
    if(!c->ready)return request(c,SAT_HELLO,now,out);
    if(c->end_due)return request(c,SAT_VOICE_END,now,out);
    if(c->panel->pressing&&!c->voice_active&&(c->caps&SAT_CAP_VOICE)){
        c->voice_generation=c->panel->ptt_generation;return request(c,SAT_VOICE_BEGIN,now,out);
    }
    if(!c->voice_active){
        if(!c->have_snapshot||now-c->snapshot_ms>=SAT_SNAPSHOT_MS)return request(c,SAT_SNAP_GET,now,out);
        if(!c->have_clock||now-c->clock_ms>=SAT_CLOCK_MS)return request(c,SAT_CLOCK_GET,now,out);
    }
    int chat=chat_next(c,now,out);if(chat)return chat;
    if(now-c->last_io>=SAT_PING_MS)return request(c,SAT_PING,now,out);
    return 0;
}
static int snapshot(SatClient*c,const SatFrame*f,uint64_t now){
    const uint8_t*d=f->data;unsigned mask=d[11];
    if(f->len!=24||d[0]!=1||u32(d+1)>99999||u32(d+5)>99999||d[9]>100||d[10]>99||mask>15)return -1;
    for(int i=0;i<ROOM_COUNT;i++){
        const uint8_t*p=d+12+3*i;int t=s16(p),h=p[2];
        if(mask&(1u<<i)){if(t< -500||t>800||h>100)return -1;}
        else if(t||h)return -1;
    }
    if(panel_snapshot(c->panel,(int)u32(d+1),(int)u32(d+5),d[9],d[10]))return -1;
    for(int i=0;i<ROOM_COUNT;i++){
        if(mask&(1u<<i)){const uint8_t*p=d+12+3*i;if(panel_room_snapshot(c->panel,i,s16(p),p[2]))return -1;}
        else c->panel->room_has[i]=0;
    }
    c->have_snapshot=1;c->snapshot_ms=now;return 0;
}
int sat_client_accept(SatClient*c,uint64_t now,const SatFrame*f){
    if(sat_client_check(c,now))return -1;
    if(!f||!c->pending||f->seq!=c->seq||f->len>SAT_PAYLOAD)return fail(c);
    const uint8_t*d=f->data;
    switch(c->pending){
    case SAT_HELLO:
        if(f->type!=SAT_WELCOME||f->len!=2||d[0]!=c->caps||d[1]!=1)return fail(c);
        c->ready=1;panel_connect(c->panel,1);break;
    case SAT_SNAP_GET:
        if(f->type!=SAT_SNAPSHOT||snapshot(c,f,now))return fail(c);
        break;
    case SAT_CLOCK_GET:{
        if(f->type!=SAT_CLOCK||f->len!=9)return fail(c);
        int off=s16(d+7);
        if(off< -840||off>840||panel_set_clock(c->panel,(PanelClock){u16(d),d[2],d[3],d[4],d[5],d[6]}))return fail(c);
        c->utc_offset_minutes=off;c->have_clock=1;c->clock_ms=now;break;
    }
    case SAT_PING:
        if(f->type!=SAT_PONG||f->len)return fail(c);
        break;
    case SAT_CHAT_BEGIN:case SAT_CHAT_WRITE:case SAT_CHAT_SEND:
        if(!(c->caps&SAT_CAP_CHAT)||c->panel->chat_phase!=CHAT_BUSY||f->type!=SAT_CHAT_ACK||f->len)return fail(c);
        if(c->pending==SAT_CHAT_BEGIN)c->chat_stage=1;
        else if(c->pending==SAT_CHAT_WRITE){c->chat_sent+=c->chat_part;c->chat_part=0;}
        else{c->chat_stage=2;c->chat_next_ms=now;}
        break;
    case SAT_CHAT_POLL:
        if(!(c->caps&SAT_CAP_CHAT)||c->panel->chat_phase!=CHAT_BUSY||f->type!=SAT_CHAT_CHUNK||!f->len)return fail(c);
        if(d[0]==0&&f->len==1){/* WAIT */}
        else if(d[0]==1&&f->len>1){if(panel_chat_append(c->panel,d+1,f->len-1))return fail(c);}
        else if(d[0]==2&&f->len==1&&!c->panel->image_loading&&(c->panel->chat_answer_len||c->panel->chat_visual)){panel_chat_finish(c->panel);c->chat_stage=0;c->chat_deadline=0;}
        else if(d[0]==3&&f->len==10&&d[1]==1&&u32(d+2)<=99999&&u32(d+6)<=99999){
            if(panel_chat_visual(c->panel,(int)u32(d+2),(int)u32(d+6)))return fail(c);
        }else if(d[0]==4&&(c->caps&SAT_CAP_VISUAL)&&f->len>=10&&d[3]>=2&&d[3]<=PANEL_GRAPH_POINTS&&f->len==6+2*d[3]){
            int values[PANEL_GRAPH_POINTS];
            for(unsigned i=0;i<d[3];i++)values[i]=s16(d+6+2*i);
            if(panel_chat_graph(c->panel,d[1],d[2],d[3],d[4],d[5],values))return fail(c);
        }else if(d[0]==5&&(c->caps&SAT_CAP_VISUAL)&&f->len==10){
            if(panel_chat_image_begin(c->panel,u16(d+1),u16(d+3),d[5],u32(d+6)))return fail(c);
        }else if(d[0]==6&&(c->caps&SAT_CAP_VISUAL)&&f->len>=7){
            if(panel_chat_image_chunk(c->panel,u32(d+1),d+5,f->len-5))return fail(c);
        }else if(d[0]==7&&(c->caps&SAT_CAP_VISUAL)&&f->len==1){
            if(panel_chat_image_end(c->panel))return fail(c);
        }else return fail(c);
        /* Pixel chunks are pulled as soon as the UI loop is ready. WAIT and
         * text still use the existing interval; one request remains in flight. */
        c->chat_next_ms=c->panel->image_loading&&(d[0]==5||d[0]==6)?now:
            now>UINT64_MAX-SAT_CHAT_POLL_MS?UINT64_MAX:now+SAT_CHAT_POLL_MS;
        break;
    case SAT_VOICE_BEGIN:
        if(f->type!=SAT_VOICE_ACK||f->len!=1||d[0]!=1||!c->panel->pressing||!c->voice_generation||c->voice_generation!=c->panel->ptt_generation)return fail(c);
        c->voice_active=1;break;
    case SAT_VOICE_END:
        if(f->type!=SAT_VOICE_ACK||f->len!=1||d[0]!=0)return fail(c);
        c->voice_active=0;c->end_due=0;c->voice_generation=0;break;
    default:return fail(c);
    }
    c->pending=0;c->deadline=0;c->last_io=now;return 0;
}
