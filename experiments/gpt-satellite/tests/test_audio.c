#include "../audio/panel_audio.h"
#include "../power/panel_power.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);abort();}}while(0)
typedef struct {int starts[2],stops[2],open[2],calls[2],fail,partial,queued;uint8_t last[AUDIO_BYTES];} Fake;
static int start(void *p,AudioDirection d){
    Fake *f=p;CHECK(!f->open[0]&&!f->open[1]);f->starts[d]++;f->open[d]=1;
    return f->fail==1?-1:0;
}
static void stop(void *p,AudioDirection d){Fake*f=p;f->stops[d]++;f->open[d]=0;}
static int xfer(void *p,AudioDirection d,uint8_t *b,unsigned n){
    Fake *f=p;CHECK(f->open[d]&&n&&n<=AUDIO_BLOCK);f->calls[d]++;
    if(f->fail==2)return -1;
    if(f->fail==3)return (int)n+1;
    if(f->partial== -1)return 0;
    if(f->partial>0&&(unsigned)f->partial<n)n=(unsigned)f->partial;
    if(d==AUDIO_CAPTURE)memset(b,0x55,n*2);else memcpy(f->last,b,n*2);
    return (int)n;
}
static int queued(void *p){return ((Fake*)p)->queued;}
static const PanelAudioOps ops={start,xfer,stop,queued};
static void setup(PanelAudio *a,Fake*f,PanelState*p,SatClient*c){
    memset(f,0,sizeof *f);panel_init(p,1);p->page=PANEL_VOICE;
    sat_client_init(c,p);sat_client_start(c,0);
    SatFrame req,reply={0};CHECK(sat_client_next(c,0,&req)==1&&req.type==SAT_HELLO);
    reply.type=SAT_WELCOME;reply.seq=req.seq;reply.len=2;reply.data[0]=(uint8_t)c->caps;reply.data[1]=1;
    CHECK(!sat_client_accept(c,0,&reply));CHECK(!panel_audio_init(a,&ops,f,1,1,50));
    AudioGate g=panel_audio_gate(p,c,1,0);CHECK(g.session==1&&!g.held);CHECK(!panel_audio_update(a,&g,0));
}
static void touch(PanelState*p,PanelPointerEvent e,uint64_t t,int w,int h){
    PanelRect r=panel_ptt_rect(w,h);panel_pointer(p,w,h,r.x+r.w/2,r.y+r.h/2,e,t);
}
static int update(PanelAudio*a,PanelState*p,SatClient*c,uint64_t t){
    AudioGate g=panel_audio_gate(p,c,1,t);return panel_audio_update(a,&g,t);
}
static void ack(SatClient*c,uint64_t t){
    SatFrame req,rep={0};CHECK(sat_client_next(c,t,&req)==1&&req.type==SAT_VOICE_BEGIN);
    rep.type=SAT_VOICE_ACK;rep.seq=req.seq;rep.len=1;rep.data[0]=1;
    CHECK(!sat_client_accept(c,t,&rep));
}
static void capture(int w,int h){
    PanelAudio a;Fake f;PanelState p;SatClient c;setup(&a,&f,&p,&c);
    uint8_t out[AUDIO_BYTES];uint64_t session,serial;
    CHECK(!panel_audio_read(&a,1,out,&session,&serial)&&!f.starts[0]);
    /* Orphan MOVE cannot authorize; release restores fresh gesture. */
    touch(&p,PANEL_MOVE,2,w,h);CHECK(!update(&a,&p,&c,2)&&!p.ptt_generation);
    touch(&p,PANEL_UP,3,w,h);CHECK(!update(&a,&p,&c,3));
    touch(&p,PANEL_DOWN,4,w,h);CHECK(p.ptt_generation==1);
    CHECK(!update(&a,&p,&c,4)&&!f.starts[0]);
    ack(&c,5);CHECK(!update(&a,&p,&c,5)&&f.starts[0]==1);
    f.partial=100;CHECK(panel_audio_read(&a,6,out,&session,&serial)==100&&session==1&&serial==1);
    CHECK(out[199]==0x55&&out[200]==0&&out[639]==0);
    CHECK(panel_audio_can_forward(&a,6,session,serial));
    CHECK(!panel_audio_can_forward(&a,6,session,serial+1));
    touch(&p,PANEL_UP,7,w,h);CHECK(!update(&a,&p,&c,7)&&f.stops[0]==1);
    CHECK(!panel_audio_can_forward(&a,7,session,serial));
    CHECK(!panel_audio_read(&a,8,out,&session,&serial)&&!session&&!serial&&out[0]==0);
    CHECK(!update(&a,&p,&c,8)&&f.starts[0]==1); /* old ACK cannot rearm */
    CHECK(!sat_client_check(&c,8));SatFrame req,rep={0};
    CHECK(sat_client_next(&c,8,&req)==1&&req.type==SAT_VOICE_END);
    rep.type=SAT_VOICE_ACK;rep.seq=req.seq;rep.len=1;rep.data[0]=0;CHECK(!sat_client_accept(&c,9,&rep));
    touch(&p,PANEL_DOWN,10,w,h);CHECK(!update(&a,&p,&c,10));ack(&c,11);
    CHECK(!update(&a,&p,&c,11)&&f.starts[0]==2);
    /* Lease expiry stops even if UI freezes with finger held. */
    CHECK(!panel_audio_tick(&a,111)&&f.stops[0]==2);
    CHECK(!update(&a,&p,&c,112)&&f.starts[0]==2);
    panel_audio_stop(&a);
}
static void invalid_ack(void){
    PanelAudio a;Fake f;PanelState p;SatClient c;setup(&a,&f,&p,&c);
    touch(&p,PANEL_DOWN,1,800,480);CHECK(!update(&a,&p,&c,1));
    SatFrame req,rep={0};CHECK(sat_client_next(&c,1,&req)==1&&req.type==SAT_VOICE_BEGIN);
    touch(&p,PANEL_UP,2,800,480);touch(&p,PANEL_DOWN,3,800,480);
    /* Even if caller missed the interim UP check, old ACK cannot permit new press. */
    rep.type=SAT_VOICE_ACK;rep.seq=req.seq;rep.len=1;rep.data[0]=1;
    CHECK(sat_client_accept(&c,3,&rep)<0&&!p.pressing&&!p.connected);
    CHECK(!update(&a,&p,&c,3)&&!f.starts[0]);
}
static void failure(void){
    PanelAudio a;Fake f;PanelState p;SatClient c;uint8_t b[AUDIO_BYTES];uint64_t sess,s;
    for(int fail=1;fail<=3;fail++){
        setup(&a,&f,&p,&c);touch(&p,PANEL_DOWN,1,800,480);CHECK(!update(&a,&p,&c,1));ack(&c,2);
        f.fail=fail;int r=update(&a,&p,&c,2);
        if(fail==1)CHECK(r<0);else {CHECK(!r);CHECK(panel_audio_read(&a,3,b,&sess,&s)<0&&b[0]==0&&!sess);}
        CHECK(f.starts[0]==1&&f.stops[0]==1&&!f.open[0]);
        f.fail=0;CHECK(!update(&a,&p,&c,4)&&f.starts[0]==1);
    }
    setup(&a,&f,&p,&c);touch(&p,PANEL_DOWN,1,800,480);CHECK(!update(&a,&p,&c,1));ack(&c,2);CHECK(!update(&a,&p,&c,2));
    CHECK(!panel_audio_set_mic(&a,0)&&f.stops[0]==1);CHECK(!panel_audio_set_mic(&a,1));
    CHECK(!update(&a,&p,&c,3)&&f.starts[0]==1);
    AudioGate g=panel_audio_gate(&p,&c,2,4);CHECK(!panel_audio_update(&a,&g,4)&&f.starts[0]==1);
    g.session=1;g.issued=5;CHECK(panel_audio_update(&a,&g,5)<0&&a.fault);
    setup(&a,&f,&p,&c);touch(&p,PANEL_DOWN,1,800,480);CHECK(!update(&a,&p,&c,1));ack(&c,2);CHECK(!update(&a,&p,&c,2));
    CHECK(panel_audio_tick(&a,1)<0&&f.stops[0]==1);
    setup(&a,&f,&p,&c);touch(&p,PANEL_DOWN,1,800,480);CHECK(!update(&a,&p,&c,1));ack(&c,2);CHECK(!update(&a,&p,&c,2));
    for(unsigned i=0;i<AUDIO_MIC_MAX/AUDIO_BLOCK;i++){
        /* Repeated clock value deliberately adversarial: frame cap independent of time. */
        CHECK(panel_audio_read(&a,3,b,&sess,&s)==AUDIO_BLOCK);
    }
    CHECK(!panel_audio_read(&a,3,b,&sess,&s)&&f.stops[0]==1);
}
static void playback(void){
    PanelAudio a;Fake f;PanelState p;SatClient c;setup(&a,&f,&p,&c);
    const uint8_t pcm[]={0xff,0x7f,0,0x80,0,0};
    CHECK(panel_audio_write(&a,1,1,1,pcm,3)<0&&!f.starts[1]);
    CHECK(!panel_audio_play_begin(&a,2,1,1)&&!f.starts[1]);
    CHECK(panel_audio_write(&a,2,1,2,pcm,3)<0&&!f.starts[1]);
    CHECK(panel_audio_write(&a,2,1,1,pcm,3)==3&&f.starts[1]==1);
    CHECK(f.last[0]==0xff&&f.last[1]==0x3f&&f.last[2]==0&&f.last[3]==0xc0);
    f.queued=3;CHECK(!panel_audio_play_end(&a,3,1,1)&&f.open[1]);
    CHECK(!panel_audio_tick(&a,4)&&f.open[1]);f.queued=0;
    CHECK(!panel_audio_tick(&a,5)&&f.stops[1]==1);
    CHECK(panel_audio_play_begin(&a,5,1,1)<0);
    CHECK(!panel_audio_play_begin(&a,6,1,2));
    CHECK(panel_audio_write(&a,6,1,2,pcm,3)==3);
    CHECK(!panel_audio_set_volume(&a,0)&&f.stops[1]==2);
    CHECK(panel_audio_play_begin(&a,7,1,3)<0);
    CHECK(!panel_audio_set_volume(&a,100));CHECK(!panel_audio_play_begin(&a,7,1,3));
    CHECK(panel_audio_write(&a,7,1,3,pcm,3)==3&&!memcmp(f.last,pcm,6));
    touch(&p,PANEL_DOWN,8,800,480);CHECK(!update(&a,&p,&c,8)&&f.stops[1]==3&&!f.open[1]);
    ack(&c,9);CHECK(!update(&a,&p,&c,9)&&f.open[0]&&!f.open[1]);
    CHECK(panel_audio_play_begin(&a,10,1,4)<0);
    CHECK(panel_audio_write(&a,10,1,3,pcm,3)<0);
    touch(&p,PANEL_CANCEL,11,800,480);CHECK(!update(&a,&p,&c,11)&&!f.open[0]);
    panel_audio_stop(&a);
}
static void wake_and_deadline(void){
    PanelAudio a;Fake f;PanelState p;SatClient c;PanelPower power;
    setup(&a,&f,&p,&c);CHECK(!panel_power_init(&power,&p,0,1));
    CHECK(panel_power_frame_presented(&power,&p,panel_power_frame_token(&power),0)==1);
    CHECK(!panel_power_sleep(&power,&p,1));
    PanelRect r=panel_ptt_rect(800,480);
    CHECK(!panel_power_pointer(&power,&p,800,480,r.x+1,r.y+1,PANEL_DOWN,2));
    CHECK(!update(&a,&p,&c,2)&&!p.pressing&&!p.ptt_generation&&!f.starts[0]);
    CHECK(panel_power_frame_presented(&power,&p,panel_power_frame_token(&power),3)==1);
    CHECK(!panel_power_pointer(&power,&p,800,480,r.x+1,r.y+1,PANEL_UP,4));
    CHECK(!update(&a,&p,&c,4)&&!p.pressing);
    CHECK(!panel_power_pointer(&power,&p,800,480,r.x+1,r.y+1,PANEL_DOWN,5));
    CHECK(!update(&a,&p,&c,5)&&p.pressing);ack(&c,6);
    CHECK(!update(&a,&p,&c,6)&&f.starts[0]==1);
    /* Refresh heartbeat for entire hold with no real time spent. */
    for(uint64_t t=50;t<15005;t+=50){panel_tick(&p,t);CHECK(!update(&a,&p,&c,t));}
    panel_tick(&p,15005);CHECK(!update(&a,&p,&c,15005)&&f.stops[0]==1&&!p.pressing);
    CHECK(!update(&a,&p,&c,15006)&&f.starts[0]==1);
    /* No capability enabled by default when configured disabled. */
    setup(&a,&f,&p,&c);CHECK(!panel_audio_init(&a,&ops,&f,0,0,50));
    CHECK(!update(&a,&p,&c,0));
    touch(&p,PANEL_DOWN,1,800,480);CHECK(!update(&a,&p,&c,1));ack(&c,2);
    CHECK(!update(&a,&p,&c,2)&&!f.starts[0]);
    CHECK(panel_audio_play_begin(&a,2,1,1)<0);
}
int main(void){wake_and_deadline();capture(800,480);capture(1280,800);invalid_ack();failure();playback();printf("Audio policy: %u checks OK\n",checks);return 0;}
