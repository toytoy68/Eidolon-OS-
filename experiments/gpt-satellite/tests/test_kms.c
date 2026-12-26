/* Fake DRM kernel, tests never access /dev/dri. */
#include "../drm/panel_kms.h"
#include <drm_fourcc.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static unsigned checks;
#define CHECK(e) do { ++checks; if (!(e)) { fprintf(stderr,"line %d: %s\n",__LINE__,#e); abort(); } } while (0)
#define PTR(type,x) ((type *)(uintptr_t)(x))
#define W 1280u
#define H 800u

typedef struct {
    unsigned calls, fail_at, made, added, mapped, destroyed, removed, unmapped, starts, stops, flips;
    unsigned bad_cap, active, multi, unknown, race, bad_pitch, short_size, huge_size, bad_mode, no_route, no_master;
    unsigned physical_w,physical_h, bpp;
    uint32_t live_fb;
    uint64_t cookie;
    uint8_t *map[2]; size_t size[2]; uint32_t pitch[2];
    unsigned char ev[128]; size_t evlen;
    int eof, read_error, flip_error, stop_error;
} Fake;
static Fake fake(void) { Fake f={0}; f.physical_w=W; f.physical_h=H; return f; }
static int injected(Fake *f) {
    ++f->calls; if (f->calls==f->fail_at) { errno=EIO; return 1; } return 0;
}
static int io(void *v,unsigned long req,void *arg) {
    Fake *f=v;
    if (injected(f)) return -1;
    switch (req) {
    case DRM_IOCTL_GET_CAP: {
        struct drm_get_cap *d=arg; CHECK(d->capability==DRM_CAP_DUMB_BUFFER); d->value=!f->bad_cap; break;
    }
    case DRM_IOCTL_SET_MASTER:
        if (f->no_master) { errno=EBUSY; return -1; } break;
    case DRM_IOCTL_MODE_GETRESOURCES: {
        struct drm_mode_card_res *d=arg;
        if (d->crtc_id_ptr) { CHECK(d->count_crtcs==1); PTR(uint32_t,d->crtc_id_ptr)[0]=7; }
        if (d->connector_id_ptr) {
            CHECK(d->count_connectors==(f->multi?2u:1u));
            PTR(uint32_t,d->connector_id_ptr)[0]=17;
            if (f->multi) PTR(uint32_t,d->connector_id_ptr)[1]=18;
            if (f->race) { d->count_connectors=2; return 0; }
        }
        d->count_crtcs=1; d->count_connectors=f->multi?2:1; d->count_encoders=1; break;
    }
    case DRM_IOCTL_MODE_GETCRTC: {
        struct drm_mode_crtc *d=arg; CHECK(d->crtc_id==7); d->mode_valid=f->active; d->fb_id=f->active?99:0; break;
    }
    case DRM_IOCTL_MODE_GETCONNECTOR: {
        struct drm_mode_get_connector *d=arg; CHECK(d->connector_id==17||d->connector_id==18);
        if (d->modes_ptr) {
            CHECK(d->count_modes==2&&d->count_encoders==1&&d->count_props==1);
            struct drm_mode_modeinfo *m=PTR(struct drm_mode_modeinfo,d->modes_ptr);
            m[0]=(struct drm_mode_modeinfo){.hdisplay=(uint16_t)f->physical_w,.vdisplay=(uint16_t)f->physical_h,
                .clock=70000,.vrefresh=50};
            m[1]=m[0]; m[1].type=DRM_MODE_TYPE_PREFERRED; m[1].vrefresh=60;
            if (f->bad_mode) m[0].hdisplay=m[1].hdisplay=1024;
            PTR(uint32_t,d->encoders_ptr)[0]=27;
        }
        d->count_modes=2; d->count_encoders=1; d->count_props=1;
        d->connection=f->unknown?3:1; break;
    }
    case DRM_IOCTL_MODE_GETENCODER: {
        struct drm_mode_get_encoder *d=arg; CHECK(d->encoder_id==27); d->possible_crtcs=f->no_route?0:1; break;
    }
    case DRM_IOCTL_MODE_CREATE_DUMB: {
        struct drm_mode_create_dumb *d=arg;
        CHECK(d->width==f->physical_w&&d->height==f->physical_h&&d->flags==0&&f->made<2);
        unsigned i=f->made++; f->bpp=d->bpp;
        d->handle=100+i; d->pitch=d->width*d->bpp/8+64;
        d->size=(uint64_t)d->pitch*d->height;
        if (f->bad_pitch) d->pitch=d->width*d->bpp/8-1;
        if (f->short_size) d->size=1;
        if (f->huge_size) d->size=UINT64_C(1)<<40;
        f->pitch[i]=d->pitch; f->size[i]=(size_t)d->size; break;
    }
    case DRM_IOCTL_MODE_ADDFB2: {
        struct drm_mode_fb_cmd2 *d=arg;
        unsigned i=d->handles[0]-100; CHECK(i<2&&d->pitches[0]==f->pitch[i]);
        CHECK(d->pixel_format==(f->bpp==16?DRM_FORMAT_RGB565:DRM_FORMAT_XRGB8888));
        CHECK(d->flags==0&&d->offsets[0]==0&&d->handles[1]==0);
        f->added++; d->fb_id=200+i; break;
    }
    case DRM_IOCTL_MODE_MAP_DUMB: {
        struct drm_mode_map_dumb *d=arg; CHECK(d->handle>=100&&d->handle<102);
        d->offset=4096u*(d->handle-99u); break;
    }
    case DRM_IOCTL_MODE_SETCRTC: {
        struct drm_mode_crtc *d=arg; CHECK(d->crtc_id==7);
        if (d->mode_valid) {
            CHECK(d->fb_id==200&&d->count_connectors==1&&PTR(uint32_t,d->set_connectors_ptr)[0]==17);
            CHECK(d->mode.vrefresh==60); f->starts++; f->live_fb=d->fb_id;
        } else {
            CHECK(!d->count_connectors&&!d->fb_id); f->stops++; f->live_fb=0;
            if (f->stop_error) { errno=EIO; return -1; }
        } break;
    }
    case DRM_IOCTL_MODE_PAGE_FLIP: {
        struct drm_mode_crtc_page_flip *d=arg; CHECK(d->crtc_id==7&&d->flags==DRM_MODE_PAGE_FLIP_EVENT&&d->reserved==0);
        CHECK(d->fb_id!=f->live_fb&&d->fb_id>=200&&d->fb_id<202);
        if (f->flip_error) { errno=EBUSY; return -1; }
        f->flips++; f->cookie=d->user_data; f->live_fb=d->fb_id; break;
    }
    case DRM_IOCTL_MODE_RMFB: CHECK(*(uint32_t *)arg>=200&&*(uint32_t *)arg<202); f->removed++; break;
    case DRM_IOCTL_MODE_DESTROY_DUMB: {
        struct drm_mode_destroy_dumb *d=arg; CHECK(d->handle>=100&&d->handle<102); f->destroyed++; break;
    }
    default: CHECK(0);
    }
    return 0;
}
static void *map(void *v,size_t n,uint64_t off) {
    Fake *f=v; if (injected(f)) return MAP_FAILED;
    CHECK(off==4096||off==8192); unsigned i=(unsigned)(off/4096)-1;
    CHECK(n==f->size[i]&&!f->map[i]); f->map[i]=malloc(n); CHECK(f->map[i]);
    memset(f->map[i],0xaa,n); f->mapped++; return f->map[i];
}
static int unmap(void *v,void *p,size_t n) {
    Fake *f=v; unsigned i=f->map[0]==p?0:1; CHECK(f->map[i]==p&&f->size[i]==n);
    free(p); f->map[i]=NULL; f->unmapped++; return 0;
}
static ssize_t events(void *v,void *p,size_t n) {
    Fake *f=v; if (f->read_error) { errno=f->read_error; return -1; }
    if (f->eof) return 0;
    if (!f->evlen) { errno=EAGAIN; return -1; }
    CHECK(n>=f->evlen); memcpy(p,f->ev,f->evlen); size_t r=f->evlen; f->evlen=0; return (ssize_t)r;
}
static const PanelKmsOps ops={io,map,unmap,events};
static void event(Fake *f,uint64_t cookie,uint32_t crtc) {
    struct drm_event_vblank ev={.base={DRM_EVENT_FLIP_COMPLETE,sizeof ev},.user_data=cookie,.crtc_id=crtc};
    memcpy(f->ev,&ev,sizeof ev); f->evlen=sizeof ev;
}
static void clean(const Fake *f) {
    CHECK(f->made==f->destroyed&&f->added==f->removed&&f->mapped==f->unmapped);
    CHECK(!f->map[0]&&!f->map[1]);
}
static uint32_t rgb(unsigned p) {
    unsigned r=p>>11,g=(p>>5)&63,b=p&31;
    return (((r<<3)|(r>>2))<<16)|(((g<<2)|(g>>4))<<8)|((b<<3)|(b>>2));
}
/* Compare every visible pixel against independent inverse mapping and
 * check all padding/guard bytes. Exercise real panel pages, clock, mascot. */
static void pixels(void) {
    for (unsigned profile=0;profile<2;profile++) {
        unsigned w=profile?1280:800,h=profile?800:480,stride=w+7;
        size_t len=(size_t)stride*h*2; uint16_t *s=calloc(1,len); CHECK(s);
        PanelState st; panel_init(&st,0); st.page=PANEL_HOME;
        CHECK(!panel_set_pet(&st,ROOM_SALON,1)); panel_tick(&st,800);
        CHECK(!panel_set_clock(&st,(PanelClock){2026,12,26,19,45,21}));
        PanelSurface surf={s,(int)w,(int)h,(int)stride};
        CHECK(!panel_draw(&st,surf));
        for (unsigned r=0;r<360;r+=90) for (unsigned bpp=16;bpp<=32;bpp+=16) {
            unsigned pw=r==90||r==270?h:w,ph=r==90||r==270?w:h;
            unsigned bytes=bpp/8,pitch=pw*bytes+32;
            size_t n=(size_t)pitch*ph;
            uint8_t *d=malloc(n+16); CHECK(d); memset(d,0xa5,n+16);
            CHECK(!panel_kms_blit(d+8,n,pitch,pw,ph,bpp,r,surf,len));
            int same=1,pad=1;
            for (unsigned y=0;y<ph;y++) {
                for (unsigned x=0;x<pw;x++) {
                    unsigned lx=x,ly=y;
                    if(r==90){lx=y;ly=pw-1-x;} else if(r==180){lx=pw-1-x;ly=ph-1-y;}
                    else if(r==270){lx=ph-1-y;ly=x;}
                    unsigned p=s[(size_t)ly*stride+lx]; uint32_t expect=bpp==16?p:rgb(p),got=0;
                    for(unsigned i=0;i<bytes;i++) got|=(uint32_t)d[8+(size_t)y*pitch+x*bytes+i]<<(8*i);
                    if(got!=expect) same=0;
                }
                for(unsigned j=pw*bytes;j<pitch;j++) if(d[8+(size_t)y*pitch+j]!=0xa5) pad=0;
            }
            CHECK(same&&pad);
            for(unsigned i=0;i<8;i++) CHECK(d[i]==0xa5&&d[n+8+i]==0xa5);
            CHECK(panel_kms_blit(d+8,n-1,pitch,pw,ph,bpp,r,surf,len)<0);
            CHECK(panel_kms_blit(d+8,n,pitch,pw,ph,bpp,r,surf,len-1)<0);
            CHECK(panel_kms_blit(d+8,n,pw*bytes-1,pw,ph,bpp,r,surf,len)<0);
            CHECK(panel_kms_blit(d+8,n,pitch,pw,ph,bpp,45,surf,len)<0);
            PanelSurface bad=surf; bad.stride=INT32_MAX;
            CHECK(panel_kms_blit(d+8,n,pitch,pw,ph,bpp,r,bad,len)<0);
            free(d);
        }
        free(s);
    }
}
int main(void) {
    pixels();
    static uint16_t data[W*H];
    PanelSurface s={data,W,H,W}; size_t len=sizeof data;
    PanelKms k={0}; Fake f=fake();
    data[0]=0xf800;
    CHECK(!panel_kms_start(&k,&ops,&f,0,32,s,len)); unsigned setup=f.calls;
    CHECK(k.front==0&&!k.pending&&f.starts==1&&k.buf[0].mem[2]==255);
    CHECK(panel_kms_start(&k,&ops,&f,0,32,s,len)<0&&errno==EBUSY&&f.calls==setup);
    data[0]=0x07e0;
    CHECK(panel_kms_submit(&k,s,len,100)==1);
    CHECK(k.front==0&&k.pending&&k.buf[1].mem[1]==255&&k.buf[0].mem[2]==255);
    data[0]=0x001f;
    CHECK(panel_kms_submit(&k,s,len,101)==0&&k.buf[1].mem[1]==255&&f.flips==1);
    CHECK(panel_kms_service(&k,102)==0);
    event(&f,k.cookie,7); CHECK(panel_kms_service(&k,103)==1&&k.front==1&&!k.pending);
    CHECK(panel_kms_submit(&k,s,len,104)==1&&k.buf[0].mem[0]==255&&k.buf[1].mem[1]==255);
    event(&f,k.cookie,0); CHECK(panel_kms_service(&k,105)==1&&k.front==0); /* old UAPI */
    CHECK(!panel_kms_close(&k)&&f.stops==1); clean(&f);
    CHECK(!panel_kms_close(&k));
    for(unsigned i=1;i<=setup;i++) {
        f=fake(); f.fail_at=i;
        CHECK(panel_kms_start(&k,&ops,&f,0,32,s,len)<0);
        clean(&f); CHECK(!k.active&&f.starts==0);
    }
    /* Discovery rejects ambiguous or active routes before creating buffers. */
    for(unsigned i=0;i<9;i++) {
        f=fake();
        switch(i){case 0:f.bad_cap=1;break;case 1:f.active=1;break;case 2:f.multi=1;break;
        case 3:f.unknown=1;break;case 4:f.race=1;break;case 5:f.bad_mode=1;break;
        case 6:f.no_route=1;break;case 7:f.no_master=1;break;case 8:f.physical_w=800;break;}
        CHECK(panel_kms_start(&k,&ops,&f,0,32,s,len)<0&&f.made==0&&f.stops==0);
    }
    for(unsigned i=0;i<3;i++) {
        f=fake(); if(i==0)f.bad_pitch=1;else if(i==1)f.short_size=1;else f.huge_size=1;
        CHECK(panel_kms_start(&k,&ops,&f,0,32,s,len)<0&&f.starts==0); clean(&f);
    }
    /* Real portrait geometry + RGB565, then faulty page-flip events. */
    f=fake(); f.physical_w=H; f.physical_h=W;
    CHECK(!panel_kms_start(&k,&ops,&f,90,16,s,len)); CHECK(k.w==H&&k.h==W);
    CHECK(!panel_kms_close(&k)); clean(&f);
    for(unsigned i=0;i<12;i++) {
        f=fake(); CHECK(!panel_kms_start(&k,&ops,&f,0,32,s,len));
        CHECK(panel_kms_submit(&k,s,len,100)==1);
        uint64_t t=101; event(&f,k.cookie,7);
        switch(i) {
        case 0:t=600;break; /* exactly at deadline, even valid event rejected */
        case 1:event(&f,k.cookie+1,7);break;
        case 2:event(&f,k.cookie,8);break;
        case 3:f.evlen=7;break;
        case 4:{struct drm_event e={DRM_EVENT_FLIP_COMPLETE,0};memcpy(f.ev,&e,sizeof e);break;}
        case 5:memcpy(f.ev+f.evlen,f.ev,f.evlen);f.evlen*=2;break;
        case 6:f.evlen--;break;
        case 7:f.eof=1;break;
        case 8:f.read_error=EIO;break;
        case 9:t=99;break;
        case 11:t=600;f.evlen=0;break;
        case 10:{struct drm_event e={DRM_EVENT_VBLANK,sizeof(struct drm_event_vblank)};memcpy(f.ev,&e,sizeof e);break;}
        }
        CHECK(panel_kms_service(&k,t)<0&&k.failed&&k.front==0&&k.pending);
        unsigned old=f.flips; CHECK(panel_kms_submit(&k,s,len,601)<0&&f.flips==old);
        CHECK(!panel_kms_close(&k)); clean(&f);
    }
    f=fake();CHECK(!panel_kms_start(&k,&ops,&f,0,32,s,len));f.flip_error=1;
    CHECK(panel_kms_submit(&k,s,len,100)<0&&k.failed);CHECK(panel_kms_submit(&k,s,len,101)<0);
    f.stop_error=1;CHECK(panel_kms_close(&k)<0);clean(&f);
    f=fake();CHECK(!panel_kms_start(&k,&ops,&f,0,32,s,len));
    CHECK(panel_kms_submit(&k,s,len,100)==1); f.read_error=EINTR;
    CHECK(panel_kms_service(&k,101)==0&&k.pending);f.read_error=0;
    CHECK(panel_kms_service(&k,599)==0&&k.pending);event(&f,k.cookie,7);
    CHECK(panel_kms_service(&k,599)==1);event(&f,k.cookie,7);
    CHECK(panel_kms_service(&k,599)<0&&k.failed);CHECK(!panel_kms_close(&k));clean(&f);
    CHECK(panel_kms_open_card("/dev/dri/renderD128")<0&&errno==EINVAL);
    CHECK(panel_kms_open_card("/dev/dri/card0/../card1")<0&&errno==EINVAL);
    CHECK(panel_kms_open_card("/dev/null")<0&&errno==EINVAL);
    printf("KMS: %u assertions passed (synthetic DRM + real panel pixels)\n",checks);
    return 0;
}
