#define _POSIX_C_SOURCE 200809L
#include "panel_pcm_linux.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sound/asound.h>

#define PERIOD AUDIO_BLOCK
#define BUFFER (4u*PERIOD)
static int err(int e){errno=e;return -1;}
static int valid_dir(AudioDirection d){return d==AUDIO_CAPTURE||d==AUDIO_PLAYBACK;}
/* Decimal card/device numbers 0..255, canonical path only. */
static int num(const char **p,unsigned *v){
    const char *s=*p;unsigned n=0,k=0;
    while(*s>='0'&&*s<='9'){if(++k>3)return -1;n=n*10u+(unsigned)(*s++-'0');}
    if(!k||n>255||(k>1&&**p=='0'))return -1;
    *v=n;*p=s;return 0;
}
static int path(char out[48],unsigned *card,unsigned *device,const char *p,AudioDirection d){
    if(!p)return 0;
    if(strlen(p)>=48||strncmp(p,"/dev/snd/pcmC",13))return -1;
    const char *s=p+13;
    if(num(&s,card)||*s!='D')return -1;
    ++s;if(num(&s,device)||*s!=(d==AUDIO_CAPTURE?'c':'p')||s[1])return -1;
    memcpy(out,p,strlen(p)+1);return 0;
}
int panel_pcm_linux_init(PanelPcmLinux *p,const char *cap,const char *play){
    if(!p)return err(EINVAL);
    PanelPcmLinux v;memset(&v,0,sizeof v);v.fd[0]=v.fd[1]=-1;
    if(path(v.path[0],&v.card[0],&v.device[0],cap,AUDIO_CAPTURE)||
       path(v.path[1],&v.card[1],&v.device[1],play,AUDIO_PLAYBACK))return err(EINVAL);
    *p=v;return 0;
}
static struct snd_mask *mask(struct snd_pcm_hw_params *p,unsigned k){return &p->masks[k-SNDRV_PCM_HW_PARAM_FIRST_MASK];}
static struct snd_interval *interval(struct snd_pcm_hw_params *p,unsigned k){return &p->intervals[k-SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];}
static void one_mask(struct snd_pcm_hw_params *p,unsigned k,unsigned v){
    struct snd_mask *m=mask(p,k);memset(m,0,sizeof *m);m->bits[v/32]=1u<<(v%32);
}
static int mask_is(struct snd_pcm_hw_params *p,unsigned k,unsigned v){
    struct snd_mask *m=mask(p,k);
    for(unsigned i=0;i<sizeof m->bits/sizeof m->bits[0];i++)
        if(m->bits[i]!=(i==v/32?1u<<(v%32):0u))return 0;
    return 1;
}
static void exact(struct snd_pcm_hw_params *p,unsigned k,unsigned value){
    struct snd_interval *i=interval(p,k);i->min=i->max=value;i->integer=1;
}
static int exact_is(struct snd_pcm_hw_params *p,unsigned k,unsigned value){
    struct snd_interval *i=interval(p,k);
    return !i->empty&&!i->openmin&&!i->openmax&&i->min==value&&i->max==value;
}
static int configure(int fd,AudioDirection d,unsigned card,unsigned device){
    struct snd_pcm_info inf;memset(&inf,0,sizeof inf);int version=0;
    if(ioctl(fd,SNDRV_PCM_IOCTL_PVERSION,&version)<0||ioctl(fd,SNDRV_PCM_IOCTL_INFO,&inf)<0)return -1;
    if((unsigned)version>>16!=2||(unsigned)inf.card!=card||inf.device!=device||
       inf.stream!=(d==AUDIO_CAPTURE?SNDRV_PCM_STREAM_CAPTURE:SNDRV_PCM_STREAM_PLAYBACK))return err(EPROTO);
    struct snd_pcm_hw_params p;memset(&p,0,sizeof p);
    memset(p.masks,0xff,sizeof p.masks);
    for(unsigned i=0;i<sizeof p.intervals/sizeof p.intervals[0];i++)p.intervals[i].max=UINT_MAX;
    p.flags=SNDRV_PCM_HW_PARAMS_NORESAMPLE;p.rmask=UINT_MAX;
    one_mask(&p,SNDRV_PCM_HW_PARAM_ACCESS,SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    one_mask(&p,SNDRV_PCM_HW_PARAM_FORMAT,SNDRV_PCM_FORMAT_S16_LE);
    one_mask(&p,SNDRV_PCM_HW_PARAM_SUBFORMAT,SNDRV_PCM_SUBFORMAT_STD);
    const unsigned kv[][2]={{SNDRV_PCM_HW_PARAM_SAMPLE_BITS,16},{SNDRV_PCM_HW_PARAM_FRAME_BITS,16},
        {SNDRV_PCM_HW_PARAM_CHANNELS,1},{SNDRV_PCM_HW_PARAM_RATE,AUDIO_RATE},
        {SNDRV_PCM_HW_PARAM_PERIOD_SIZE,PERIOD},{SNDRV_PCM_HW_PARAM_BUFFER_SIZE,BUFFER}};
    for(unsigned i=0;i<sizeof kv/sizeof *kv;i++)exact(&p,kv[i][0],kv[i][1]);
    if(ioctl(fd,SNDRV_PCM_IOCTL_HW_PARAMS,&p)<0)return -1;
    if(!mask_is(&p,SNDRV_PCM_HW_PARAM_ACCESS,SNDRV_PCM_ACCESS_RW_INTERLEAVED)||
       !mask_is(&p,SNDRV_PCM_HW_PARAM_FORMAT,SNDRV_PCM_FORMAT_S16_LE)||
       !mask_is(&p,SNDRV_PCM_HW_PARAM_SUBFORMAT,SNDRV_PCM_SUBFORMAT_STD))return err(EPROTO);
    for(unsigned i=0;i<sizeof kv/sizeof *kv;i++)if(!exact_is(&p,kv[i][0],kv[i][1]))return err(EPROTO);
    struct snd_pcm_sw_params sw;memset(&sw,0,sizeof sw);
    sw.period_step=1;sw.avail_min=PERIOD;sw.xfer_align=1;
    sw.start_threshold=d==AUDIO_CAPTURE?BUFFER+1:1;sw.stop_threshold=BUFFER;
    sw.boundary=BUFFER;
    while(sw.boundary<=(snd_pcm_uframes_t)LONG_MAX/2u-BUFFER)sw.boundary*=2u;
    if(ioctl(fd,SNDRV_PCM_IOCTL_SW_PARAMS,&sw)<0||ioctl(fd,SNDRV_PCM_IOCTL_PREPARE,(void*)0)<0)return -1;
    if(d==AUDIO_CAPTURE&&ioctl(fd,SNDRV_PCM_IOCTL_START,(void*)0)<0)return -1;
    return 0;
}
static void stop(void *arg,AudioDirection d){
    PanelPcmLinux *p=arg;
    if(!p||!valid_dir(d)||p->fd[d]<0)return;
    int fd=p->fd[d];p->fd[d]=-1;
    (void)ioctl(fd,SNDRV_PCM_IOCTL_DROP,(void*)0); /* never DRAIN on release */
    (void)close(fd);
}
static int start(void *arg,AudioDirection d){
    PanelPcmLinux *p=arg;
    if(!p||!valid_dir(d)||!p->path[d][0]||p->fd[d]>=0||p->fd[1-d]>=0)return err(EINVAL);
    int fd=open(p->path[d],O_RDWR|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return -1;
    struct stat s;
    if(fstat(fd,&s)<0){int e=errno;close(fd);return err(e);}
    if(!S_ISCHR(s.st_mode)){close(fd);return err(ENODEV);}
    p->fd[d]=fd;
    if(configure(fd,d,p->card[d],p->device[d])<0){int e=errno;stop(p,d);return err(e);}
    return 0;
}
static int xfer(void *arg,AudioDirection d,uint8_t *b,unsigned n){
    PanelPcmLinux *p=arg;
    if(!p||!valid_dir(d)||p->fd[d]<0||!b||!n||n>AUDIO_BLOCK)return err(EINVAL);
    struct snd_xferi x={.result=0,.buf=b,.frames=n};
    if(ioctl(p->fd[d],d==AUDIO_CAPTURE?SNDRV_PCM_IOCTL_READI_FRAMES:SNDRV_PCM_IOCTL_WRITEI_FRAMES,&x)<0)
        return errno==EAGAIN?0:-1;
    if(x.result== -EAGAIN)return 0;
    if(x.result<0||x.result>(snd_pcm_sframes_t)n)return err(EIO);
    return (int)x.result;
}
static int queued(void *arg){
    PanelPcmLinux *p=arg;snd_pcm_sframes_t frames=0;
    if(!p||p->fd[AUDIO_PLAYBACK]<0)return err(EINVAL);
    if(ioctl(p->fd[AUDIO_PLAYBACK],SNDRV_PCM_IOCTL_DELAY,&frames)<0)return -1;
    if(frames<0||frames>BUFFER)return err(EIO);
    return (int)frames;
}
const PanelAudioOps panel_pcm_linux_ops={start,xfer,stop,queued};
