#define _POSIX_C_SOURCE 200809L
#include "../audio/panel_pcm_linux.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sound/asound.h>

static unsigned checks;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);abort();}}while(0)
static int opens,closes,drops,starts,prepared,reads,writes,direction,bad_info,bad_params,bad_stat,bad_version,partial,fake_delay;
static unsigned long fail_ioctl;
static int xfer_errno,xfer_result,open_error;
#define FD 42
int __wrap_open(const char *p,int flags,...){
    CHECK(!strcmp(p,"/dev/snd/pcmC0D1c")||!strcmp(p,"/dev/snd/pcmC0D1p"));
    CHECK((flags&(O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC|O_RDWR))==(O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC|O_RDWR));
    if(open_error){errno=EACCES;return -1;}
    direction=p[strlen(p)-1]=='c'?AUDIO_CAPTURE:AUDIO_PLAYBACK;opens++;return FD;
}
int __wrap_fstat(int fd,struct stat *s){CHECK(fd==FD);memset(s,0,sizeof *s);s->st_mode=bad_stat?S_IFREG:S_IFCHR;return 0;}
int __wrap_close(int fd){CHECK(fd==FD);closes++;return 0;}
static int is_exact(struct snd_pcm_hw_params*p,unsigned idx,unsigned n){
    struct snd_interval *i=&p->intervals[idx-SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
    return i->min==n&&i->max==n&&i->integer&&!i->empty;
}
int __wrap_ioctl(int fd,unsigned long req,...){
    CHECK(fd==FD);va_list ap;va_start(ap,req);void *arg=va_arg(ap,void*);va_end(ap);
    if(fail_ioctl==req){errno=EIO;return -1;}
    switch(req){
    case SNDRV_PCM_IOCTL_PVERSION: *(int*)arg=bad_version?0:SNDRV_PROTOCOL_VERSION(2,0,9);return 0;
    case SNDRV_PCM_IOCTL_INFO:{
        struct snd_pcm_info *i=arg;i->card=0;i->device=bad_info?2:1;
        i->stream=direction==AUDIO_CAPTURE?SNDRV_PCM_STREAM_CAPTURE:SNDRV_PCM_STREAM_PLAYBACK;return 0;}
    case SNDRV_PCM_IOCTL_HW_PARAMS:{
        struct snd_pcm_hw_params *p=arg;
        CHECK(p->flags&SNDRV_PCM_HW_PARAMS_NORESAMPLE);
        CHECK(is_exact(p,SNDRV_PCM_HW_PARAM_RATE,16000)&&is_exact(p,SNDRV_PCM_HW_PARAM_CHANNELS,1));
        CHECK(is_exact(p,SNDRV_PCM_HW_PARAM_PERIOD_SIZE,320)&&is_exact(p,SNDRV_PCM_HW_PARAM_BUFFER_SIZE,1280));
        CHECK(p->masks[SNDRV_PCM_HW_PARAM_FORMAT].bits[0]==(1u<<SNDRV_PCM_FORMAT_S16_LE));
        if(bad_params)p->intervals[SNDRV_PCM_HW_PARAM_RATE-SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].max=48000;
        return 0;}
    case SNDRV_PCM_IOCTL_SW_PARAMS:{
        struct snd_pcm_sw_params*s=arg;
        CHECK(s->avail_min==320&&s->stop_threshold==1280&&s->boundary>=1280);
        CHECK(s->start_threshold==(direction==AUDIO_CAPTURE?1281:1));return 0;}
    case SNDRV_PCM_IOCTL_PREPARE:prepared++;return 0;
    case SNDRV_PCM_IOCTL_START:CHECK(direction==AUDIO_CAPTURE);starts++;return 0;
    case SNDRV_PCM_IOCTL_DROP:drops++;return 0;
    case SNDRV_PCM_IOCTL_READI_FRAMES:case SNDRV_PCM_IOCTL_WRITEI_FRAMES:{
        struct snd_xferi *x=arg;CHECK(x->frames<=320&&x->frames>0);
        if(req==SNDRV_PCM_IOCTL_READI_FRAMES){CHECK(direction==AUDIO_CAPTURE);reads++;}
        else {CHECK(direction==AUDIO_PLAYBACK);writes++;}
        if(xfer_errno){errno=xfer_errno;return -1;}
        x->result=xfer_result?xfer_result:partial?1:(snd_pcm_sframes_t)x->frames;
        return 0;}
    case SNDRV_PCM_IOCTL_DELAY:*(snd_pcm_sframes_t*)arg=fake_delay;return 0;
    default: CHECK(0);return -1;
    }
}
static void reset(void){
    opens=closes=drops=starts=prepared=reads=writes=direction=bad_info=bad_params=bad_stat=bad_version=partial=fake_delay=0;
    xfer_errno=xfer_result=open_error=0;fail_ioctl=0;
}
static void init(PanelPcmLinux *p){
    CHECK(!panel_pcm_linux_init(p,"/dev/snd/pcmC0D1c","/dev/snd/pcmC0D1p")&&!opens&&p->fd[0]<0&&p->fd[1]<0);
}
int main(void){
    const PanelAudioOps *o=&panel_pcm_linux_ops;PanelPcmLinux p;uint8_t b[AUDIO_BYTES]={0};
    const char *bad[]={"/dev/snd/pcmC0D1p","/dev/snd/pcmC0D1c/","/dev/snd/pcmC00D1c","/dev/snd/pcmC256D1c",
        "/dev/snd/pcmC0D-c","/dev/snd/pcmC0D1c-extra","/dev/snd/../snd/pcmC0D1c","/dev/null","/dev/snd/pcmC"};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++)CHECK(panel_pcm_linux_init(&p,bad[i],NULL)<0&&!opens);
    CHECK(!panel_pcm_linux_init(&p,NULL,NULL)&&o->start(&p,AUDIO_CAPTURE)<0&&!opens);
    reset();init(&p);
    CHECK(!o->start(&p,AUDIO_CAPTURE)&&starts==1&&prepared==1&&opens==1);
    CHECK(o->start(&p,AUDIO_PLAYBACK)<0&&opens==1);
    CHECK(o->xfer(&p,AUDIO_CAPTURE,b,320)==320&&reads==1);
    partial=1;CHECK(o->xfer(&p,AUDIO_CAPTURE,b,320)==1);
    xfer_errno=EAGAIN;CHECK(!o->xfer(&p,AUDIO_CAPTURE,b,320));xfer_errno=0;
    xfer_result=-EAGAIN;CHECK(!o->xfer(&p,AUDIO_CAPTURE,b,320));
    xfer_result=321;CHECK(o->xfer(&p,AUDIO_CAPTURE,b,320)<0);
    xfer_result=-EPIPE;CHECK(o->xfer(&p,AUDIO_CAPTURE,b,320)<0);
    xfer_result=0;xfer_errno=EPIPE;CHECK(o->xfer(&p,AUDIO_CAPTURE,b,320)<0);
    CHECK(o->xfer(&p,AUDIO_CAPTURE,b,321)<0);
    o->stop(&p,AUDIO_CAPTURE);o->stop(&p,AUDIO_CAPTURE);CHECK(drops==1&&closes==1);
    reset();init(&p);CHECK(!o->start(&p,AUDIO_PLAYBACK)&&starts==0&&prepared==1);
    CHECK(o->xfer(&p,AUDIO_PLAYBACK,b,320)==320&&writes==1);
    fake_delay=320;CHECK(o->queued(&p)==320);
    fake_delay=-1;CHECK(o->queued(&p)<0);
    fake_delay=1281;CHECK(o->queued(&p)<0);o->stop(&p,AUDIO_PLAYBACK);
    const unsigned long steps[]={SNDRV_PCM_IOCTL_PVERSION,SNDRV_PCM_IOCTL_INFO,SNDRV_PCM_IOCTL_HW_PARAMS,
        SNDRV_PCM_IOCTL_SW_PARAMS,SNDRV_PCM_IOCTL_PREPARE,SNDRV_PCM_IOCTL_START};
    for(unsigned i=0;i<sizeof steps/sizeof *steps;i++){
        reset();init(&p);fail_ioctl=steps[i];CHECK(o->start(&p,AUDIO_CAPTURE)<0&&p.fd[0]<0&&closes==1&&drops==1);
        CHECK(!reads&&!writes);
    }
    reset();init(&p);bad_params=1;CHECK(o->start(&p,AUDIO_CAPTURE)<0&&!starts&&!prepared&&closes==1);
    reset();init(&p);bad_info=1;CHECK(o->start(&p,AUDIO_CAPTURE)<0&&!starts&&closes==1);
    reset();init(&p);bad_stat=1;CHECK(o->start(&p,AUDIO_CAPTURE)<0&&!starts&&closes==1&&!drops);
    reset();init(&p);bad_version=1;CHECK(o->start(&p,AUDIO_CAPTURE)<0&&!starts&&closes==1);
    reset();init(&p);open_error=1;CHECK(o->start(&p,AUDIO_CAPTURE)<0&&!opens&&!closes);
    printf("ALSA PCM simulated: %u checks OK\n",checks);return 0;
}
