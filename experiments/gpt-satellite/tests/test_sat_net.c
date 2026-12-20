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
/* Deterministic test-only generator; NEVER a source of security entropy. */
static uint32_t clock_rand(uint32_t *s){
    *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s;
}
static SatFrame clock_request(PanelState*p,SatClient*c){
    SatFrame r;begin(p,c,1,0);p->page=PANEL_VOICE;
    assert(sat_client_next(c,2,&r)==1&&r.type==SAT_SNAP_GET);
    SatFrame f=snap(r.seq);assert(!sat_client_accept(c,3,&f));
    assert(sat_client_next(c,4,&r)==1&&r.type==SAT_CLOCK_GET);
    return (SatFrame){.type=SAT_CLOCK,.seq=r.seq,.len=9};
}
static SatFrame clock_values(SatFrame f,int y,int m,int d,int h,int min,int sec,int off){
    unsigned o=(unsigned)(uint16_t)off;
    f.data[0]=(uint8_t)((unsigned)y>>8);f.data[1]=(uint8_t)y;
    f.data[2]=(uint8_t)m;f.data[3]=(uint8_t)d;f.data[4]=(uint8_t)h;
    f.data[5]=(uint8_t)min;f.data[6]=(uint8_t)sec;
    f.data[7]=(uint8_t)(o>>8);f.data[8]=(uint8_t)o;
    return f;
}
static void clock_oracle(void){
    /* All 65,536 wire encodings of the signed UTC offset, not just examples. */
    for(int off=-32768;off<=32767;off++){
        PanelState p;SatClient c;SatFrame f=clock_request(&p,&c);
        f=clock_values(f,2000,2,29,23,59,59,off);
        int ok=off>=-840&&off<=840;
        assert(sat_client_accept(&c,5,&f)==(ok?0:-1));
        assert(p.connected==ok&&!p.pressing&&!c.voice_active);
        if(ok)assert(c.utc_offset_minutes==off&&c.have_clock);
    }
    uint32_t seed=UINT32_C(0xe1d01020);
    unsigned accepted=0,rejected=0;
    for(unsigned i=0;i<100000;i++){
        PanelState p;SatClient c;SatFrame f=clock_request(&p,&c);
        int y=1999+(int)(clock_rand(&seed)%102),m=(int)(clock_rand(&seed)%14);
        int d=(int)(clock_rand(&seed)%33),h=(int)(clock_rand(&seed)%25);
        int min=(int)(clock_rand(&seed)%61),sec=(int)(clock_rand(&seed)%61);
        int off=(int)(clock_rand(&seed)%1683)-841;
        f=clock_values(f,y,m,d,h,min,sec,off);
        unsigned mutation=clock_rand(&seed)%8;
        if(mutation==0)f.len=8;
        if(mutation==1)f.len=10;
        if(mutation==2)f.seq++;
        if(mutation==3)f.type=SAT_VOICE_ACK;
        /* Independent oracle in the supported century (2000 is a leap year). */
        int maxday=(m==2)?(28+(y%4==0)):
            ((m==4||m==6||m==9||m==11)?30:31);
        int ok=mutation>=4&&y>=2000&&y<=2099&&m>=1&&m<=12&&
            d>=1&&d<=maxday&&h<24&&min<60&&sec<60&&off>=-840&&off<=840;
        uint8_t wire[SAT_WIRE];SatFrame decoded;
        size_t n=sat_encode(&f,wire);assert(n&&!sat_decode(wire,n,&decoded));
        assert(sat_client_accept(&c,5,&decoded)==(ok?0:-1));
        assert(p.connected==ok&&!p.pressing&&!c.voice_active);
        if(ok){
            PanelClock k;assert(c.have_clock&&c.utc_offset_minutes==off);
            assert(!panel_clock_read(&p,&k)&&k.year==y&&k.month==m&&k.day==d&&
                k.hour==h&&k.minute==min&&k.second==sec);
            accepted++;
        }else rejected++;
    }
    assert(accepted>10000&&rejected>10000);
    printf("CLOCK: 65536 signed offsets + 100000 structured frames (%u valid, %u refused)\n",accepted,rejected);
}
static void clock_ptt_isolation(void){
    PanelState p;SatClient c;SatFrame f=clock_request(&p,&c),r;
    touch(&p,&c,1,5);
    uint64_t deadline=p.press_deadline_ms;
    f=clock_values(f,2099,12,31,23,59,59,-840);
    assert(!sat_client_accept(&c,6,&f)&&p.pressing&&p.press_deadline_ms==deadline);
    assert(sat_client_next(&c,6,&r)==1&&r.type==SAT_VOICE_BEGIN);
    SatFrame a={.type=SAT_VOICE_ACK,.seq=r.seq,.len=1,.data={1}};
    assert(!sat_client_accept(&c,7,&a)&&c.voice_active);
    /* Monotonic expiry is independent of the last received civil time. */
    assert(!sat_client_check(&c,deadline-1)&&p.pressing);
    assert(!sat_client_check(&c,deadline)&&!p.pressing&&c.end_due);
    assert(sat_client_next(&c,deadline,&r)==1&&r.type==SAT_VOICE_END);
    f=clock_request(&p,&c);touch(&p,&c,1,5);
    f=clock_values(f,2026,2,29,0,0,0,60);
    assert(sat_client_accept(&c,6,&f)==-1&&!p.pressing&&!p.connected&&!c.voice_active);
}
static void chat_begin_ext(PanelState*p,SatClient*c,int visual){
    static uint16_t arena[PANEL_IMAGE_PIXELS];
    panel_init(p,1);p->chat_capable=1;if(visual)assert(!panel_visual_attach(p,arena,PANEL_IMAGE_PIXELS));sat_client_init(c,p);sat_client_start(c,0);
    SatFrame r;assert(sat_client_next(c,0,&r)==1&&r.type==SAT_HELLO&&r.data[0]==(visual?15:7));
    SatFrame f={.type=SAT_WELCOME,.seq=r.seq,.len=2,.data={(uint8_t)(visual?15:7),1}};
    assert(!sat_client_accept(c,1,&f));fill(p,c,2);p->page=PANEL_CHAT;
    /* 47 ASCII bytes then a two-byte scalar; first 48-byte boundary would split it. */
    char prompt[52];memset(prompt,'a',47);memcpy(prompt+47,"é",3);
    assert(!panel_chat_edit(p,prompt)&&!panel_chat_submit(p));
    assert(sat_client_next(c,10,&r)==1&&r.type==SAT_CHAT_BEGIN);
    f=(SatFrame){.type=SAT_CHAT_ACK,.seq=r.seq};assert(!sat_client_accept(c,11,&f));
    assert(sat_client_next(c,12,&r)==1&&r.type==SAT_CHAT_WRITE&&r.len==47);
    f.seq=r.seq;assert(!sat_client_accept(c,13,&f));
    assert(sat_client_next(c,14,&r)==1&&r.type==SAT_CHAT_WRITE&&r.len==2&&r.data[0]==0xc3);
    f.seq=r.seq;assert(!sat_client_accept(c,15,&f));
    assert(sat_client_next(c,16,&r)==1&&r.type==SAT_CHAT_SEND);
    f.seq=r.seq;assert(!sat_client_accept(c,17,&f));
}
static void chat_begin(PanelState*p,SatClient*c){chat_begin_ext(p,c,0);}
static void chat_cases(void){
    PanelState p;SatClient c;SatFrame r;chat_begin(&p,&c);
    assert(sat_client_next(&c,18,&r)==1&&r.type==SAT_CHAT_POLL);
    SatFrame f={.type=SAT_CHAT_CHUNK,.seq=r.seq,.len=1,.data={0}};
    assert(!sat_client_accept(&c,19,&f)&&p.chat_answer_len==0);
    assert(!sat_client_next(&c,20,&r));
    assert(sat_client_next(&c,269,&r)==1&&r.type==SAT_CHAT_POLL);
    f=(SatFrame){.type=SAT_CHAT_CHUNK,.seq=r.seq,.len=3,.data={1,0xc3,0xa9}};
    assert(!sat_client_accept(&c,270,&f)&&p.chat_answer_len==2&&!p.pressing);
    assert(sat_client_next(&c,520,&r)==1&&r.type==SAT_CHAT_POLL);
    f=(SatFrame){.type=SAT_CHAT_CHUNK,.seq=r.seq,.len=10,.data={3,1,0,0,5,160,0,0,1,94}};
    assert(!sat_client_accept(&c,521,&f)&&p.chat_visual&&p.chat_solar==1440&&p.chat_house==350);
    assert(sat_client_next(&c,771,&r)==1&&r.type==SAT_CHAT_POLL);
    f=(SatFrame){.type=SAT_CHAT_CHUNK,.seq=r.seq,.len=1,.data={2}};
    assert(!sat_client_accept(&c,772,&f)&&p.chat_phase==CHAT_DONE&&!c.chat_stage);
    /* The Core relay may retire after an ordinary DONE. Preserve the final
     * answer across disconnect and reconnect; never repeat a submitted turn. */
    sat_client_close(&c);
    assert(!p.connected&&p.chat_phase==CHAT_DONE&&p.chat_answer_len==2);
    sat_client_start(&c,773);
    assert(sat_client_next(&c,773,&r)==1&&r.type==SAT_HELLO);
    f=(SatFrame){.type=SAT_WELCOME,.seq=r.seq,.len=2,.data={7,1}};
    assert(!sat_client_accept(&c,774,&f)&&p.chat_phase==CHAT_DONE&&p.chat_answer_len==2);
    fill(&p,&c,775);
    assert(!sat_client_next(&c,780,&r));
    assert(!panel_chat_edit(&p,"Suite explicite")&&!panel_chat_submit(&p));
    assert(sat_client_next(&c,781,&r)==1&&r.type==SAT_CHAT_BEGIN);
    /* Malformed / wrong-sequence / unsolicited / oversized visual and UTF-8. */
    for(int k=0;k<9;k++){
        chat_begin(&p,&c);assert(sat_client_next(&c,18,&r)==1&&r.type==SAT_CHAT_POLL);
        f=(SatFrame){.type=SAT_CHAT_CHUNK,.seq=r.seq,.len=2,.data={1,'a'}};
        switch(k){case 0:f.seq++;break;case 1:f.data[1]=0;break;case 2:f.data[1]=0xc3;break;
        case 3:f.type=SAT_VOICE_ACK;break;case 4:f.data[0]=99;break;case 5:f.data[0]=0;break;
        case 6:f.len=10;f.data[0]=3;f.data[1]=2;break;case 7:f.len=10;f.data[0]=3;f.data[1]=1;f.data[2]=255;break;case 8:f.len=1;f.data[0]=2;break;}
        assert(sat_client_accept(&c,19,&f)==-1&&!p.connected&&!p.pressing&&p.chat_phase==CHAT_FAILED);
    }
    chat_begin(&p,&c);p.chat_cancel=1;
    assert(sat_client_check(&c,18)==-1&&!p.connected&&p.chat_phase==CHAT_STOPPED);
    sat_client_start(&c,20);assert(sat_client_next(&c,20,&r)==1&&r.type==SAT_HELLO);
    assert(p.chat_phase==CHAT_STOPPED); /* no automatic resend */
    chat_begin(&p,&c);assert(sat_client_check(&c,10+SAT_CHAT_LIMIT_MS)==-1);
    /* Hard total response limit, validated before copying. */
    chat_begin(&p,&c);uint8_t data[47];memset(data,'a',sizeof data);
    for(int i=0;i<43;i++)assert(!panel_chat_append(&p,data,sizeof data));
    assert(!panel_chat_append(&p,data,27)&&p.chat_answer_len==PANEL_CHAT_REPLY);
    assert(panel_chat_append(&p,data,1)==-1);
}
static int visual_reply(SatClient*c,uint64_t now,const uint8_t*d,size_t n){
    SatFrame r;assert(sat_client_next(c,now,&r)==1&&r.type==SAT_CHAT_POLL);
    SatFrame f={.type=SAT_CHAT_CHUNK,.seq=r.seq,.len=(uint16_t)n};memcpy(f.data,d,n);
    return sat_client_accept(c,now+1,&f);
}
static void visual_cases(void){
    PanelState p;SatClient c;
    const uint8_t hdr[]={5,0,2,0,2,2,0x6b,0x13,0xd7,0x44}; /* 2x2 RLE */
    const uint8_t data[]={6,0,0,0,0,2,0xf8,0,2,0x07,0xe0};
    const uint8_t end[]={7},done[]={2},plot[]={4,1,2,3,8,2,0xff,0x9c,0,0,0,200};
    chat_begin_ext(&p,&c,1);
    assert(!visual_reply(&c,18,hdr,sizeof hdr)&&p.image_loading&&!p.chat_visual);
    assert(!visual_reply(&c,20,data,sizeof data)&&p.image_received==4&&!p.chat_visual);
    assert(!visual_reply(&c,22,end,sizeof end)&&p.chat_visual==3&&!p.image_loading);
    assert(!visual_reply(&c,273,done,sizeof done)&&p.chat_phase==CHAT_DONE);
    assert(p.image_pixels[0]==0xf800&&p.image_pixels[1]==0xf800&&p.image_pixels[2]==0x07e0&&p.image_pixels[3]==0x07e0&&!p.pressing);
    chat_begin_ext(&p,&c,1);
    assert(!visual_reply(&c,18,plot,sizeof plot)&&p.chat_visual==2&&p.graph_values[0]==-100);
    assert(!visual_reply(&c,269,done,sizeof done)&&p.chat_phase==CHAT_DONE);
    /* Legacy CHAT cannot accept new tags. */
    chat_begin(&p,&c);assert(visual_reply(&c,18,hdr,sizeof hdr)==-1&&!p.connected);
    for(int k=0;k<8;k++){
        chat_begin_ext(&p,&c,1);uint8_t bad[sizeof hdr];memcpy(bad,hdr,sizeof bad);
        switch(k){case 0:bad[1]=0xff;break;case 1:bad[4]=0;break;case 2:bad[5]=0;break;
        case 3:bad[0]=4;break;case 4:bad[0]=6;break;case 5:bad[0]=7;break;
        case 6:bad[0]=4;bad[3]=13;break;case 7:bad[0]=4;bad[3]=2;bad[1]=0;break;}
        assert(visual_reply(&c,18,bad,sizeof bad)==-1&&!p.connected&&!p.chat_visual&&!p.pressing);
    }
    for(int k=0;k<8;k++){
        chat_begin_ext(&p,&c,1);assert(!visual_reply(&c,18,hdr,sizeof hdr));
        uint8_t bad[sizeof data];memcpy(bad,data,sizeof bad);
        if(k==0){bad[4]=1;assert(visual_reply(&c,20,bad,sizeof bad)==-1);}
        if(k==1){bad[5]=0;assert(visual_reply(&c,20,bad,sizeof bad)==-1);}
        if(k==2){bad[8]=3;assert(visual_reply(&c,20,bad,sizeof bad)==-1);}
        if(k==3)assert(visual_reply(&c,20,bad,sizeof bad-1)==-1);
        if(k==4)assert(visual_reply(&c,20,end,sizeof end)==-1);
        if(k==5)assert(visual_reply(&c,20,done,sizeof done)==-1);
        if(k==6)assert(visual_reply(&c,20,hdr,sizeof hdr)==-1);
        if(k==7){bad[6]=0;assert(!visual_reply(&c,20,bad,sizeof bad));assert(visual_reply(&c,22,end,sizeof end)==-1);}
        assert(!p.connected&&!p.chat_visual&&!p.image_loading&&!p.pressing&&p.chat_phase==CHAT_FAILED);
    }
    chat_begin_ext(&p,&c,1);assert(!visual_reply(&c,18,hdr,sizeof hdr));
    p.chat_cancel=1;assert(sat_client_check(&c,20)==-1&&!p.image_loading&&!p.chat_visual&&p.chat_phase==CHAT_STOPPED);
}
static void retry(void){
    SatRetry r={0};const unsigned delays[]={1000,2000,4000,8000,16000,30000,30000};
    for(size_t i=0;i<sizeof delays/sizeof delays[0];i++){sat_retry_failed(&r,100);assert(r.next_ms==100+delays[i]);}
    sat_retry_healthy(&r);assert(!r.failures&&!r.next_ms);
    sat_retry_failed(&r,UINT64_MAX-1);assert(r.next_ms==UINT64_MAX);
}
int main(void){retry();wire();display();invalid_responses();voice();time_cases();clock_oracle();clock_ptt_isolation();chat_cases();visual_cases();puts("EDL1 core: wire, data, time, PTT, failure, reconnect OK");return 0;}
