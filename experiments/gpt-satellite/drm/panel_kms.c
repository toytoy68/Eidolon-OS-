#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include "panel_kms.h"
#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define MAX_OBJECTS 32u
#define MAX_MODES 128u
#define MAX_PROPS 128u
#define MAX_BUFFER (16u * 1024u * 1024u)
#define FLIP_TIMEOUT_MS 500u
/* Values of enum drm_connector_status (not exported as UAPI constants). */
#define CONNECTED 1u
#define DISCONNECTED 2u

static int fail(int e) { errno = e; return -1; }
static uint64_t ptr(const void *p) { return (uint64_t)(uintptr_t)p; }
static int rotation_ok(unsigned r) { return r == 0 || r == 90 || r == 180 || r == 270; }
static int logical_ok(unsigned w, unsigned h) {
    return (w == 800 && h == 480) || (w == 1280 && h == 800);
}
static int geometry(unsigned w, unsigned h, unsigned r, unsigned bpp, unsigned pitch, size_t len) {
    if (!rotation_ok(r) || (bpp != 16 && bpp != 32)) return 0;
    if (!logical_ok(r == 90 || r == 270 ? h : w, r == 90 || r == 270 ? w : h)) return 0;
    unsigned bytes = bpp / 8;
    return pitch >= w * bytes && pitch % bytes == 0 &&
           (uint64_t)pitch * h <= len && len <= MAX_BUFFER;
}
static int source_ok(PanelSurface s, size_t len, unsigned w, unsigned h, unsigned r) {
    unsigned lw = r == 90 || r == 270 ? h : w;
    unsigned lh = r == 90 || r == 270 ? w : h;
    return s.pixels && s.width == (int)lw && s.height == (int)lh &&
           s.stride >= s.width && (uint64_t)(unsigned)s.stride * lh * 2u <= len &&
           len <= MAX_BUFFER;
}
int panel_kms_blit(void *dst, size_t len, unsigned pitch, unsigned w, unsigned h,
                   unsigned bpp, unsigned r, PanelSurface s, size_t slen) {
    if (!dst || !geometry(w,h,r,bpp,pitch,len) || !source_ok(s,slen,w,h,r)) return fail(EINVAL);
    uint8_t *d = dst;
    unsigned bytes = bpp / 8;
    /* RGB565 fast path on little-endian ARM/x86. Other hosts use explicit bytes. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if (!r && bpp == 16) {
        for (int y=0;y<s.height;y++)
            memcpy(d+(size_t)y*pitch,s.pixels+(size_t)y*s.stride,(size_t)s.width*2);
        return 0;
    }
#endif
    for (unsigned y=0;y<(unsigned)s.height;y++) {
        for (unsigned x=0;x<(unsigned)s.width;x++) {
            unsigned px=x, py=y;
            if (r==90) { px=w-1-y; py=x; }
            else if (r==180) { px=w-1-x; py=h-1-y; }
            else if (r==270) { px=y; py=h-1-x; }
            uint16_t p=s.pixels[(size_t)y*s.stride+x];
            uint8_t *o=d+(size_t)py*pitch+(size_t)px*bytes;
            if (bpp==16) { o[0]=(uint8_t)p; o[1]=(uint8_t)(p>>8); }
            else {
                unsigned red=p>>11, green=(p>>5)&63u, blue=p&31u;
                o[0]=(uint8_t)((blue<<3)|(blue>>2));
                o[1]=(uint8_t)((green<<2)|(green>>4));
                o[2]=(uint8_t)((red<<3)|(red>>2));
                o[3]=0; /* XRGB, unused high byte */
            }
        }
    }
    return 0;
}

static int linux_ctl(void *ctx,unsigned long req,void *arg) { return ioctl(*(int *)ctx,req,arg); }
static void *linux_map(void *ctx,size_t n,uint64_t offset) {
    if (offset > INT64_MAX) { errno=EOVERFLOW; return MAP_FAILED; }
    return mmap(NULL,n,PROT_READ|PROT_WRITE,MAP_SHARED,*(int *)ctx,(off_t)offset);
}
static int linux_unmap(void *ctx,void *p,size_t n) { (void)ctx; return munmap(p,n); }
static ssize_t linux_read(void *ctx,void *p,size_t n) { return read(*(int *)ctx,p,n); }
const PanelKmsOps panel_kms_linux_ops={linux_ctl,linux_map,linux_unmap,linux_read};

int panel_kms_open_card(const char *path) {
    const char prefix[]="/dev/dri/card";
    if (!path || strncmp(path,prefix,sizeof prefix-1)) return fail(EINVAL);
    const char *s=path+sizeof prefix-1;
    if (!*s) return fail(EINVAL);
    for (;*s;s++) if (*s<'0'||*s>'9') return fail(EINVAL);
    int fd=open(path,O_RDWR|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return -1;
    struct stat st;
    if (fstat(fd,&st)<0) { int e=errno; close(fd); return fail(e); }
    if (!S_ISCHR(st.st_mode)||major(st.st_rdev)!=226||minor(st.st_rdev)>=64) {
        close(fd); return fail(ENODEV);
    }
    return fd;
}

static int ctl(PanelKms *k,unsigned long req,void *arg) { return k->ops->ctl(k->ctx,req,arg); }

static int find_route(PanelKms *k,PanelSurface first) {
    struct drm_get_cap cap={.capability=DRM_CAP_DUMB_BUFFER};
    if (ctl(k,DRM_IOCTL_GET_CAP,&cap)<0) return -1;
    if (!cap.value) return fail(ENOTSUP);
    if (ctl(k,DRM_IOCTL_SET_MASTER,NULL)<0) return -1;

    uint32_t crtcs[MAX_OBJECTS]={0}, connectors[MAX_OBJECTS]={0};
    struct drm_mode_card_res res={0};
    if (ctl(k,DRM_IOCTL_MODE_GETRESOURCES,&res)<0) return -1;
    unsigned nc=res.count_crtcs, nn=res.count_connectors;
    if (!nc||nc>MAX_OBJECTS||!nn||nn>MAX_OBJECTS) return fail(ENOTSUP);
    /* We don't need framebuffer or encoder lists here. */
    res.count_fbs=0; res.count_encoders=0;
    res.crtc_id_ptr=ptr(crtcs); res.connector_id_ptr=ptr(connectors);
    if (ctl(k,DRM_IOCTL_MODE_GETRESOURCES,&res)<0) return -1;
    if (res.count_crtcs!=nc||res.count_connectors!=nn) return fail(EAGAIN);
    for (unsigned i=0;i<nc;i++) {
        if (!crtcs[i]) return fail(EPROTO);
        for (unsigned j=0;j<i;j++) if (crtcs[i]==crtcs[j]) return fail(EPROTO);
        struct drm_mode_crtc c={.crtc_id=crtcs[i]};
        if (ctl(k,DRM_IOCTL_MODE_GETCRTC,&c)<0) return -1;
        if (c.crtc_id!=crtcs[i]) return fail(EPROTO);
        /* v1 is a dedicated early-boot output, never take over active UI/fbcon. */
        if (c.mode_valid||c.fb_id) return fail(EBUSY);
    }
    uint32_t selected_enc[MAX_OBJECTS]={0};
    unsigned selected_ne=0;
    for (unsigned i=0;i<nn;i++) {
        if (!connectors[i]) return fail(EPROTO);
        for (unsigned j=0;j<i;j++) if (connectors[i]==connectors[j]) return fail(EPROTO);
        struct drm_mode_get_connector c={.connector_id=connectors[i]};
        if (ctl(k,DRM_IOCTL_MODE_GETCONNECTOR,&c)<0) return -1;
        if (c.connector_id!=connectors[i]) return fail(EPROTO);
        if (c.connection==DISCONNECTED) continue;
        if (c.connection!=CONNECTED || k->connector) return fail(ENOTSUP);
        if (!c.count_modes||c.count_modes>MAX_MODES||!c.count_encoders||
            c.count_encoders>MAX_OBJECTS||c.count_props>MAX_PROPS) return fail(ENOTSUP);
        struct drm_mode_modeinfo modes[MAX_MODES]={0};
        uint32_t enc[MAX_OBJECTS]={0}, props[MAX_PROPS]={0};
        uint64_t values[MAX_PROPS]={0};
        unsigned nm=c.count_modes, ne=c.count_encoders, np=c.count_props;
        c.modes_ptr=ptr(modes); c.encoders_ptr=ptr(enc);
        c.props_ptr=ptr(props); c.prop_values_ptr=ptr(values);
        if (ctl(k,DRM_IOCTL_MODE_GETCONNECTOR,&c)<0) return -1;
        if (c.connector_id!=connectors[i]||c.connection!=CONNECTED||
            c.count_modes!=nm||c.count_encoders!=ne||c.count_props!=np) return fail(EAGAIN);
        int chosen=-1;
        unsigned wantw=(unsigned)(k->rotation==90||k->rotation==270?first.height:first.width);
        unsigned wanth=(unsigned)(k->rotation==90||k->rotation==270?first.width:first.height);
        for (unsigned j=0;j<nm;j++) {
            if (modes[j].hdisplay!=wantw||modes[j].vdisplay!=wanth||!modes[j].clock||
                (modes[j].flags&(DRM_MODE_FLAG_INTERLACE|DRM_MODE_FLAG_DBLSCAN))) continue;
            if (chosen<0 || (!(modes[chosen].type&DRM_MODE_TYPE_PREFERRED) &&
                             (modes[j].type&DRM_MODE_TYPE_PREFERRED))) chosen=(int)j;
        }
        if (chosen<0) return fail(ENOTSUP);
        k->connector=connectors[i]; k->mode=modes[chosen];
        k->w=wantw; k->h=wanth;
        memcpy(selected_enc,enc,ne*sizeof *enc); selected_ne=ne;
    }
    if (!k->connector) return fail(ENODEV);
    for (unsigned i=0;i<selected_ne;i++) {
        struct drm_mode_get_encoder e={.encoder_id=selected_enc[i]};
        if (!e.encoder_id) return fail(EPROTO);
        if (ctl(k,DRM_IOCTL_MODE_GETENCODER,&e)<0) return -1;
        if (e.encoder_id!=selected_enc[i]) return fail(EPROTO);
        for (unsigned j=0;j<nc;j++) if (e.possible_crtcs&(UINT32_C(1)<<j)) {
            k->crtc=crtcs[j]; return 0;
        }
    }
    return fail(ENOTSUP);
}

static int make_buffer(PanelKms *k,unsigned index) {
    PanelKmsBuffer *b=&k->buf[index];
    struct drm_mode_create_dumb d={.width=k->w,.height=k->h,.bpp=k->bpp};
    if (ctl(k,DRM_IOCTL_MODE_CREATE_DUMB,&d)<0) return -1;
    if (index && d.handle==k->buf[0].handle) return fail(EPROTO);
    b->handle=d.handle;
    if (!d.handle || d.size>SIZE_MAX ||
        !geometry(k->w,k->h,k->rotation,k->bpp,d.pitch,(size_t)d.size)) return fail(EPROTO);
    b->pitch=d.pitch; b->size=(size_t)d.size;
    struct drm_mode_fb_cmd2 fb={.width=k->w,.height=k->h,
        .pixel_format=k->bpp==16?DRM_FORMAT_RGB565:DRM_FORMAT_XRGB8888};
    fb.handles[0]=b->handle; fb.pitches[0]=b->pitch;
    if (ctl(k,DRM_IOCTL_MODE_ADDFB2,&fb)<0) return -1;
    if (index && fb.fb_id==k->buf[0].fb) return fail(EPROTO);
    b->fb=fb.fb_id;
    if (!b->fb) return fail(EPROTO);
    struct drm_mode_map_dumb m={.handle=b->handle};
    if (ctl(k,DRM_IOCTL_MODE_MAP_DUMB,&m)<0) return -1;
    if (m.offset>INT64_MAX) return fail(EOVERFLOW);
    void *mapped=k->ops->map(k->ctx,b->size,m.offset);
    if (mapped==MAP_FAILED) return -1;
    if (!mapped) { k->ops->unmap(k->ctx,mapped,b->size); return fail(EPROTO); }
    if (index && mapped==k->buf[0].mem) return fail(EPROTO);
    b->mem=mapped;
    memset(b->mem,0,b->size);
    return 0;
}

int panel_kms_close(PanelKms *k) {
    if (!k || !k->ops) return 0;
    int err=0;
    if (k->active) {
        struct drm_mode_crtc c={.crtc_id=k->crtc};
        if (ctl(k,DRM_IOCTL_MODE_SETCRTC,&c)<0) err=errno;
    }
    for (unsigned i=0;i<2;i++) {
        PanelKmsBuffer *b=&k->buf[i];
        if (b->mem && k->ops->unmap(k->ctx,b->mem,b->size)<0 && !err) err=errno;
        if (b->fb && ctl(k,DRM_IOCTL_MODE_RMFB,&b->fb)<0 && !err) err=errno;
        struct drm_mode_destroy_dumb d={.handle=b->handle};
        if (b->handle && ctl(k,DRM_IOCTL_MODE_DESTROY_DUMB,&d)<0 && !err) err=errno;
    }
    memset(k,0,sizeof *k);
    return err?fail(err):0;
}
int panel_kms_start(PanelKms *k,const PanelKmsOps *ops,void *ctx,unsigned r,unsigned bpp,
                    PanelSurface first,size_t first_len) {
    if (!k || !ops || !ops->ctl || !ops->map || !ops->unmap || !ops->read_events ||
        !rotation_ok(r)||(bpp!=16&&bpp!=32)||first.width<0||first.height<0||
        !logical_ok((unsigned)first.width,(unsigned)first.height) ||
        !source_ok(first,first_len,(unsigned)(r==90||r==270?first.height:first.width),
                   (unsigned)(r==90||r==270?first.width:first.height),r)) return fail(EINVAL);
    if (k->ops) return fail(EBUSY); /* zero-init; do not overwrite a live owner */
    memset(k,0,sizeof *k); k->ops=ops; k->ctx=ctx; k->rotation=r; k->bpp=bpp;
    if (find_route(k,first)<0 || make_buffer(k,0)<0 || make_buffer(k,1)<0) goto bad;
    if (panel_kms_blit(k->buf[0].mem,k->buf[0].size,k->buf[0].pitch,k->w,k->h,bpp,r,first,first_len)<0) goto bad;
    struct drm_mode_crtc c={.crtc_id=k->crtc,.fb_id=k->buf[0].fb,
        .set_connectors_ptr=ptr(&k->connector),.count_connectors=1,.mode_valid=1,.mode=k->mode};
    /* No other output is touched. Even on ambiguous failure, cleanup attempts
     * to disable this previously idle route. Always close the borrowed fd. */
    k->active=1;
    if (ctl(k,DRM_IOCTL_MODE_SETCRTC,&c)<0) goto bad;
    return 0;
bad: {
    int e=errno; panel_kms_close(k); return fail(e);
}}
static int terminal(PanelKms *k,int e) { k->failed=1; return fail(e); }
static int check_clock(PanelKms *k,uint64_t now) {
    if (now<k->last_ms) return terminal(k,EINVAL);
    k->last_ms=now;
    if (k->pending && now>=k->deadline_ms) return terminal(k,ETIMEDOUT);
    return 0;
}
int panel_kms_submit(PanelKms *k,PanelSurface src,size_t len,uint64_t now) {
    if (!k||!k->active||k->failed) return fail(EIO);
    if (check_clock(k,now)<0) return -1;
    if (k->pending) return 0; /* no buffer can be written while flip is pending */
    if (now>UINT64_MAX-FLIP_TIMEOUT_MS||k->cookie==UINT64_MAX) return terminal(k,EOVERFLOW);
    PanelKmsBuffer *back=&k->buf[k->front^1u];
    if (panel_kms_blit(back->mem,back->size,back->pitch,k->w,k->h,k->bpp,k->rotation,src,len)<0)
        return terminal(k,errno);
    struct drm_mode_crtc_page_flip flip={.crtc_id=k->crtc,.fb_id=back->fb,
        .flags=DRM_MODE_PAGE_FLIP_EVENT,.user_data=++k->cookie};
    if (ctl(k,DRM_IOCTL_MODE_PAGE_FLIP,&flip)<0) return terminal(k,errno);
    k->pending=1; k->deadline_ms=now+FLIP_TIMEOUT_MS;
    return 1;
}
int panel_kms_service(PanelKms *k,uint64_t now) {
    if (!k||!k->active||k->failed) return fail(EIO);
    if (check_clock(k,now)<0) return -1;
    unsigned char buf[4096];
    ssize_t n=k->ops->read_events(k->ctx,buf,sizeof buf);
    if (n<0) {
        if (errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR) return 0;
        return terminal(k,errno);
    }
    if (!n || (size_t)n>sizeof buf) return terminal(k,EIO);
    int matches=0;
    size_t offset=0;
    while (offset<(size_t)n) {
        struct drm_event e;
        size_t remain=(size_t)n-offset;
        if (remain<sizeof e) return terminal(k,EPROTO);
        memcpy(&e,buf+offset,sizeof e);
        if (e.length<sizeof e||e.length>remain) return terminal(k,EPROTO);
        if (e.type==DRM_EVENT_FLIP_COMPLETE) {
            struct drm_event_vblank v;
            if (e.length!=sizeof v) return terminal(k,EPROTO);
            memcpy(&v,buf+offset,sizeof v);
            if (!k->pending||v.user_data!=k->cookie||
                (v.crtc_id&&v.crtc_id!=k->crtc)||matches) return terminal(k,EPROTO);
            matches=1;
        } else {
            /* Dedicated fd, no vblank or sequence requests: unexpected event. */
            return terminal(k,EPROTO);
        }
        offset+=e.length;
    }
    if (matches) { k->front^=1u; k->pending=0; }
    return matches;
}
