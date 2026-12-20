#include "../net/sat_net.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void begin(PanelState*p,SatClient*c,int voice,uint64_t now){
    panel_init(p,voice);sat_client_init(c,p);sat_client_start(c,now);
    SatFrame req;assert(sat_client_next(c,now,&req)==1&&req.type==SAT_HELLO&&req.seq==1);
    SatFrame f={.type=SAT_WELCOME,.seq=1,.len=2,.data={(uint8_t)(SAT_CAP_DISPLAY|(voice?SAT_CAP_VOICE:0)),1}};
    assert(!sat_client_accept(c,now+1,&f)&&p->connected&&c->ready);
}
static SatFrame snap(uint32_t seq){
    SatFrame f={.type=SAT_SNAPSHOT,.seq=seq,.len=24,
     .data={1,0,0,5,160,0,0,1,94,68,0,15,0,215,48,0,224,53,0,193,47,0,208,45}};
    return f;
}
static void fill(PanelState*p,SatClient*c,uint64_t now){
    SatFrame r;assert(sat_client_next(c,now,&r)==1&&r.type==SAT_SNAP_GET);
    SatFrame f=snap(r.seq);assert(!sat_client_accept(c,now+1,&f)&&p->has_snapshot&&p->solar_w==1440&&p->house_w==350&&p->temp_tenths[0]==215);
    assert(sat_client_next(c,now+2,&r)==1&&r.type==SAT_CLOCK_GET);
    SatFrame clock={.type=SAT_CLOCK,.seq=r.seq,.len=9,.data={7,234,12,20,20,42,17,0,60}};
    assert(!sat_client_accept(c,now+3,&clock));PanelClock civil;
    assert(!panel_clock_read(p,&civil)&&civil.year==2026&&civil.hour==20&&c->utc_offset_minutes==60);
}
static void touch(PanelState*p,SatClient*c,int down,uint64_t now){
    PanelRect r=panel_ptt_rect(800,480);p->page=PANEL_VOICE;
    panel_pointer(p,800,480,r.x+1,r.y+1,down?PANEL_DOWN:PANEL_UP,now);
    assert(!sat_client_check(c,now));
}
static void wire(void){
    SatFrame f=snap(3),x;uint8_t buf[SAT_WIRE];
    size_t n=sat_encode(&f,buf);assert(n==36&&sat_wire_size(buf)==n&&!sat_decode(buf,n,&x));
    assert(x.type==f.type&&x.seq==3&&x.len==24&&!memcmp(x.data,f.data,f.len));
    assert(sat_decode(buf,n-1,&x));assert(sat_decode(buf,n+1,&x));
    buf[5]=1;assert(!sat_wire_size(buf));buf[5]=0;buf[6]=1;assert(!sat_wire_size(buf));
    f.seq=0;assert(!sat_encode(&f,buf));f.seq=UINT32_MAX;assert(!sat_encode(&f,buf));
    f.seq=1;f.len=49;assert(!sat_encode(&f,buf));
}
static void display(void){
    PanelState p;SatClient c;SatFrame r;begin(&p,&c,0,0);fill(&p,&c,2);
    assert(!sat_client_next(&c,999,&r));
    assert(sat_client_next(&c,1005,&r)==1&&r.type==SAT_PING);
    SatFrame f={.type=SAT_PONG,.seq=r.seq};assert(!sat_client_accept(&c,1006,&f));
    assert(sat_client_next(&c,2003,&r)==1&&r.type==SAT_SNAP_GET);
    f=snap(r.seq);f.data[11]=0;memset(f.data+12,0,12);
    assert(!sat_client_accept(&c,2004,&f)&&!p.room_has[0]);
    /* Reconnect clears stale snapshots only at authenticated welcome. */
    sat_client_close(&c);assert(!p.connected&&p.has_snapshot);
    sat_client_start(&c,2010);assert(sat_client_next(&c,2010,&r)==1&&r.type==SAT_HELLO);
    f=(SatFrame){.type=SAT_WELCOME,.seq=r.seq,.len=2,.data={1,1}};
    assert(!sat_client_accept(&c,2011,&f)&&!p.has_snapshot&&!p.room_has[0]);
}
static void invalid_responses(void){
    for(int k=0;k<8;k++){
        PanelState p;SatClient c;SatFrame r;begin(&p,&c,1,0);
        assert(sat_client_next(&c,2,&r)==1);SatFrame f=snap(r.seq);
        switch(k){case 0:f.seq++;break;case 1:f.type=SAT_VOICE_ACK;break;case 2:f.len=23;break;
        case 3:f.data[0]=0;break;case 4:f.data[9]=101;break;case 5:f.data[14]=101;break;
        case 6:f.data[11]=16;break;case 7:f.data[11]=0;break;}
        assert(sat_client_accept(&c,3,&f)==-1&&!p.connected&&!p.pressing&&!p.has_snapshot);
    }
    PanelState p;SatClient c;SatFrame f={.type=SAT_VOICE_ACK,.seq=1,.len=1,.data={1}};
    begin(&p,&c,1,0);assert(sat_client_accept(&c,2,&f)==-1&&!p.pressing);
    begin(&p,&c,1,0);SatFrame r;assert(sat_client_next(&c,2,&r)==1);
    assert(sat_client_check(&c,2002)==-1&&!p.connected);
}
static void voice(void){
    PanelState p;SatClient c;SatFrame r;begin(&p,&c,1,0);fill(&p,&c,2);
    touch(&p,&c,1,10);assert(sat_client_next(&c,10,&r)==1&&r.type==SAT_VOICE_BEGIN);
    SatFrame f={.type=SAT_VOICE_ACK,.seq=r.seq,.len=1,.data={1}};
    assert(!sat_client_accept(&c,11,&f)&&p.pressing&&c.voice_active);
    touch(&p,&c,0,12);
    /* New physical contact before the end acknowledgement must not bypass END. */
    touch(&p,&c,1,13);assert(sat_client_next(&c,13,&r)==1&&r.type==SAT_VOICE_END);
    f.seq=r.seq;f.data[0]=0;assert(!sat_client_accept(&c,14,&f)&&!c.voice_active);
    assert(sat_client_next(&c,14,&r)==1&&r.type==SAT_VOICE_BEGIN);
    PanelRect b=panel_ptt_rect(800,480);
    panel_pointer(&p,800,480,b.x,b.y,PANEL_UP,15);
    assert(sat_client_check(&c,15)==-1&&!p.connected&&!p.pressing);
    /* Remote begin ack cannot revive a local release. */
    f.seq=r.seq;f.data[0]=1;assert(sat_client_accept(&c,16,&f)==-1&&!p.pressing);
}
static void time_cases(void){
    PanelState p;SatClient c;SatFrame r;begin(&p,&c,0,0);fill(&p,&c,2);
    assert(sat_client_next(&c,SAT_CLOCK_MS+5,&r)==1&&r.type==SAT_SNAP_GET);
    SatFrame f=snap(r.seq);assert(!sat_client_accept(&c,SAT_CLOCK_MS+6,&f));
    assert(sat_client_next(&c,SAT_CLOCK_MS+7,&r)==1&&r.type==SAT_CLOCK_GET);
    SatFrame bad={.type=SAT_CLOCK,.seq=r.seq,.len=9,.data={7,234,2,30,20,42,17,0,60}};
    assert(sat_client_accept(&c,SAT_CLOCK_MS+8,&bad)==-1&&!p.connected);
    begin(&p,&c,0,20);assert(sat_client_check(&c,19)==-1);
}
static void retry(void){
    SatRetry r={0};const unsigned delays[]={1000,2000,4000,8000,16000,30000,30000};
    for(size_t i=0;i<sizeof delays/sizeof delays[0];i++){sat_retry_failed(&r,100);assert(r.next_ms==100+delays[i]);}
    sat_retry_healthy(&r);assert(!r.failures&&!r.next_ms);
    sat_retry_failed(&r,UINT64_MAX-1);assert(r.next_ms==UINT64_MAX);
}
int main(void){retry();wire();display();invalid_responses();voice();time_cases();puts("EDL1 core: wire, data, time, PTT, failure, reconnect OK");return 0;}
