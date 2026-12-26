#include "panel_audio.h"
#include <string.h>

/* This bridge runs on the UI side. No hardware call here. A VOICE_ACK only
 * authorizes the already held gesture, and cannot create one. */
AudioGate panel_audio_gate(const PanelState *p,const SatClient *c,uint64_t session,uint64_t now){
    AudioGate g={0};g.issued=now;
    if(!p||!c||c->panel!=p)return g;
    g.serial=p->ptt_generation;
    if(!session||!c->started||!c->ready||!p->connected||now<p->now_ms)return g;
    g.session=session;
    if(p->voice_capable&&p->page==PANEL_VOICE&&p->pointer_down&&p->pressing&&
       p->chat_phase!=CHAT_BUSY&&g.serial&&now<p->press_deadline_ms&&p->press_deadline_ms-now<=15000){
        g.held=1;g.deadline=p->press_deadline_ms;
        if(c->voice_active&&!c->end_due&&c->voice_generation==g.serial)g.grant=g.serial;
    }
    return g;
}
static void mic_stop(PanelAudio *a){
    if(a->capturing)a->ops->stop(a->ctx,AUDIO_CAPTURE);
    a->capturing=0;a->armed=0;
}
static void play_stop(PanelAudio *a){
    if(a->playing)a->ops->stop(a->ctx,AUDIO_PLAYBACK);
    a->playing=0;a->finishing=0;a->play_token=0;a->play_until=0;
}
static int bad(PanelAudio *a){
    mic_stop(a);play_stop(a);a->fault=1;return -1;
}
int panel_audio_init(PanelAudio *a,const PanelAudioOps *ops,void *ctx,int mic,int play,unsigned volume){
    if(!a||!ops||!ops->start||!ops->stop||!ops->xfer||!ops->queued||
       (mic!=0&&mic!=1)||(play!=0&&play!=1)||volume>100)return -1;
    memset(a,0,sizeof *a);a->ops=ops;a->ctx=ctx;a->mic_enabled=(unsigned)mic;
    a->play_enabled=(unsigned)play;a->volume=volume;return 0;
}
static int live(const PanelAudio *a,uint64_t now){
    return a->initialized&&a->gate.session&&now<a->lease;
}
static int mic_live(const PanelAudio *a,uint64_t now){
    return live(a,now)&&a->mic_enabled&&a->gate.held&&a->armed&&
           a->gate.serial==a->armed&&a->gate.grant==a->armed&&now<a->gate.deadline;
}
int panel_audio_tick(PanelAudio *a,uint64_t now){
    if(!a||!a->ops||a->fault)return -1;
    if(now<a->last_ms)return bad(a);
    a->last_ms=now;
    if(!live(a,now)){mic_stop(a);play_stop(a);return 0;}
    if(!a->gate.held||now>=a->gate.deadline)mic_stop(a);
    if(a->capturing&&!mic_live(a,now))mic_stop(a);
    if(a->gate.held||!a->volume||!a->play_enabled||(a->play_token&&now>=a->play_until))play_stop(a);
    if(a->finishing){
        if(now>=a->finish_until){play_stop(a);return -1;}
        int n=a->ops->queued(a->ctx);
        if(n<0||n>1280){play_stop(a);return -1;}
        if(!n)play_stop(a);
    }
    return 0;
}
int panel_audio_update(PanelAudio *a,const AudioGate *g,uint64_t now){
    if(!a||!a->ops||a->fault)return -1;
    if(!g||now<a->last_ms||g->issued>now||now-g->issued>=AUDIO_LEASE_MS||
       g->issued>UINT64_MAX-AUDIO_LEASE_MS||g->held>1||
       (a->initialized&&(g->issued<a->gate.issued||g->serial<a->consumed))||
       (g->held&&(!g->session||!g->serial||g->deadline<=now||g->deadline-g->issued>15000))||
       (!g->held&&(g->grant||g->deadline))||(g->grant&&g->grant!=g->serial))return bad(a);
    /* Expired heartbeat consumes old gesture, not a way to rearm it. */
    if(a->initialized&&now>=a->lease){mic_stop(a);play_stop(a);}
    if(g->session&&g->session!=a->gate.session&&g->session<=a->highest_session)return bad(a);
    if(!a->initialized||g->session!=a->gate.session){
        mic_stop(a);play_stop(a);
        /* Snapshot on new session is baseline even if finger is down. */
        a->consumed=g->serial;a->last_token=0;a->initialized=1;
        if(g->session)a->highest_session=g->session;
    }else if(g->serial>a->consumed){
        mic_stop(a);play_stop(a);a->consumed=g->serial;
        a->capture_frames=0;
        if(g->held&&g->session&&a->mic_enabled)a->armed=g->serial;
    }
    a->gate=*g;a->lease=g->issued+AUDIO_LEASE_MS;
    if(panel_audio_tick(a,now))return -1;
    if(mic_live(a,now)&&!a->capturing){
        if(a->ops->start(a->ctx,AUDIO_CAPTURE)){
            a->ops->stop(a->ctx,AUDIO_CAPTURE);mic_stop(a);return -1;
        }
        a->capturing=1;
    }
    return 0;
}
int panel_audio_can_forward(PanelAudio *a,uint64_t now,uint64_t session,uint64_t serial){
    return panel_audio_tick(a,now)==0&&a->capturing&&mic_live(a,now)&&
           session==a->gate.session&&serial==a->armed;
}
int panel_audio_read(PanelAudio *a,uint64_t now,uint8_t out[AUDIO_BYTES],uint64_t *session,uint64_t *serial){
    if(!out||!session||!serial)return -1;
    memset(out,0,AUDIO_BYTES);*session=*serial=0;
    if(panel_audio_tick(a,now))return -1;
    if(!a->capturing||!mic_live(a,now))return 0;
    unsigned remain=AUDIO_MIC_MAX-a->capture_frames;
    if(!remain){mic_stop(a);return 0;}
    unsigned n=remain<AUDIO_BLOCK?remain:AUDIO_BLOCK;
    int r=a->ops->xfer(a->ctx,AUDIO_CAPTURE,out,n);
    if(r<0||(unsigned)r>n){memset(out,0,AUDIO_BYTES);mic_stop(a);return -1;}
    memset(out+2*(unsigned)r,0,AUDIO_BYTES-2*(unsigned)r);
    if(r){a->capture_frames+=(unsigned)r;*session=a->gate.session;*serial=a->armed;}
    return r;
}
int panel_audio_play_begin(PanelAudio *a,uint64_t now,uint64_t session,uint64_t token){
    if(panel_audio_tick(a,now)||!a->play_enabled||!a->volume||!live(a,now)||
       a->gate.held||a->capturing||session!=a->gate.session||!token||token<=a->last_token||
       a->play_token||now>UINT64_MAX-60000)return -1;
    a->last_token=token;a->play_token=token;a->play_until=now+60000;a->play_frames=0;
    return 0; /* don't open output until locally authorized data arrives */
}
int panel_audio_write(PanelAudio *a,uint64_t now,uint64_t session,uint64_t token,const uint8_t *in,unsigned frames){
    if(panel_audio_tick(a,now)||!a->play_token||session!=a->gate.session||token!=a->play_token||
       a->finishing||!in||!frames||frames>AUDIO_BLOCK)return -1;
    if(frames>AUDIO_PLAY_MAX-a->play_frames){play_stop(a);return -1;}
    if(!a->playing){
        if(a->ops->start(a->ctx,AUDIO_PLAYBACK)){a->ops->stop(a->ctx,AUDIO_PLAYBACK);play_stop(a);return -1;}
        a->playing=1;
    }
    uint8_t pcm[AUDIO_BYTES];
    for(unsigned i=0;i<frames;i++){
        unsigned v=(unsigned)in[2*i]|(unsigned)in[2*i+1]<<8;
        int s=v<=32767?(int)v:(int)v-65536;
        unsigned scaled=(unsigned)(s*(int)a->volume/100);
        pcm[2*i]=(uint8_t)scaled;pcm[2*i+1]=(uint8_t)(scaled>>8);
    }
    int r=a->ops->xfer(a->ctx,AUDIO_PLAYBACK,pcm,frames);
    if(r<0||(unsigned)r>frames){play_stop(a);return -1;}
    a->play_frames+=(unsigned)r;return r;
}
int panel_audio_play_end(PanelAudio *a,uint64_t now,uint64_t session,uint64_t token){
    if(panel_audio_tick(a,now)||!a->play_token||token!=a->play_token||session!=a->gate.session||
       a->finishing||now>UINT64_MAX-250)return -1;
    if(!a->playing){play_stop(a);return 0;}
    a->finishing=1;a->finish_until=now+250;return 0;
}
int panel_audio_set_mic(PanelAudio *a,int enabled){
    if(!a||!a->ops||a->fault||(enabled!=0&&enabled!=1))return -1;
    if(!enabled)mic_stop(a);
    a->mic_enabled=(unsigned)enabled;return 0;
}
int panel_audio_set_volume(PanelAudio *a,unsigned pct){
    if(!a||!a->ops||pct>100||a->fault)return -1;
    /* Drop already buffered louder samples before lowering/muting.
     * User must explicitly authorize playback again, no auto replay. */
    if(pct<a->volume)play_stop(a);
    a->volume=pct;return 0;
}
void panel_audio_stop(PanelAudio *a){
    if(a&&a->ops){mic_stop(a);play_stop(a);a->fault=1;}
}
