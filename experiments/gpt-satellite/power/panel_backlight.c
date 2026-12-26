#include "panel_backlight.h"
#include <errno.h>
#include <string.h>

static int fail(int e){errno=e;return -1;}
int panel_bl_parse(const char *s,size_t n,uint32_t *out) {
    if(!s||!out||!n||n>32)return fail(EINVAL);
    uint64_t v=0;size_t i=0;
    while(i<n&&s[i]>='0'&&s[i]<='9'){
        v=v*10u+(unsigned)(s[i]-'0');if(v>UINT32_MAX)return fail(ERANGE);i++;
    }
    if(!i)return fail(EINVAL);
    /* sysfs numeric attributes have an optional terminal newline. */
    if(i<n&&s[i]=='\n')i++;
    if(i!=n)return fail(EINVAL);
    *out=(uint32_t)v;return 0;
}
int panel_bl_scale(uint32_t max,unsigned pct,uint32_t *out){
    if(!max||pct>100||!out)return fail(EINVAL);
    uint64_t v=((uint64_t)max*pct+50u)/100u;
    if(pct&&!v)v=1;
    *out=(uint32_t)v;return 0;
}
int panel_bl_start(PanelBacklight *b,const PanelBlOps *ops,void *ctx) {
    if(!b||!ops||!ops->read_attr||!ops->write_attr)return fail(EINVAL);
    if(b->ops)return fail(EBUSY);
    PanelBacklight t={.ops=ops,.ctx=ctx};
    if(ops->read_attr(ctx,PANEL_BL_MAX,&t.max)<0||
       ops->read_attr(ctx,PANEL_BL_BRIGHTNESS,&t.saved_level)<0)return -1;
    if(!t.max||t.saved_level>t.max)return fail(EPROTO);
    if(ops->read_attr(ctx,PANEL_BL_POWER,&t.saved_power)==0){
        if(t.saved_power!=0&&t.saved_power!=4)return fail(ENOTSUP);
        t.has_power=1;
    }else if(errno!=ENOENT)return -1;
    t.level=t.saved_level;t.power=t.saved_power;*b=t;return 0;
}
/* Do not retry a write with ambiguous outcome; verify exact requested value.
 * Cache is trusted only while one owner controls the sysfs device. */
static int write_checked(PanelBacklight *b,PanelBlAttr a,uint32_t v){
    uint32_t got;
    b->changed=1; /* even an apparently failed write may have taken effect */
    if(b->ops->write_attr(b->ctx,a,v)<0||
       b->ops->read_attr(b->ctx,a,&got)<0)return -1;
    if(got!=v)return fail(EIO);
    if(a==PANEL_BL_BRIGHTNESS)b->level=v;else b->power=v;
    return 0;
}
static int same_max(PanelBacklight *b){
    uint32_t max;
    if(b->ops->read_attr(b->ctx,PANEL_BL_MAX,&max)<0)return -1;
    return max==b->max?0:fail(ESTALE);
}
static int verify_pair(PanelBacklight *b,uint32_t level,uint32_t power){
    uint32_t v;
    if(b->ops->read_attr(b->ctx,PANEL_BL_BRIGHTNESS,&v)<0)return -1;
    if(v!=level)return fail(EIO);
    if(b->has_power){
        if(b->ops->read_attr(b->ctx,PANEL_BL_POWER,&v)<0)return -1;
        if(v!=power)return fail(EIO);
    }
    return 0;
}
int panel_bl_apply(PanelBacklight *b,unsigned pct){
    if(!b||!b->ops||b->failed)return fail(EIO);
    uint32_t level;
    if(panel_bl_scale(b->max,pct,&level)<0)return -1;
    uint32_t target=pct?0u:4u;
    if(b->level==level&&(!b->has_power||b->power==target))return 0;
    if(same_max(b)<0)goto bad;
    /* Before unblanking install the desired level, not the old bright level. */
    if(b->level!=level&&write_checked(b,PANEL_BL_BRIGHTNESS,level)<0)goto bad;
    if(b->has_power){
        if(b->power!=target&&write_checked(b,PANEL_BL_POWER,target)<0)goto bad;
    }
    if(verify_pair(b,level,target)<0)goto bad;
    return 0;
bad:b->failed=1;return -1;
}
int panel_bl_actual(PanelBacklight *b,uint32_t *actual){
    if(!b||!b->ops||!actual)return fail(EINVAL);
    uint32_t v;if(b->ops->read_attr(b->ctx,PANEL_BL_ACTUAL,&v)<0)return -1;
    if(v>b->max)return fail(EPROTO);
    *actual=v;return 0;
}
int panel_bl_close(PanelBacklight *b){
    if(!b||!b->ops)return 0;
    int rc=0,err=0;
    if(b->changed&&same_max(b)<0){rc=-1;err=errno;}
    if(b->changed&&!rc){
        /* Always restore even if cache says equal: previous write could fail
         * after taking effect. If original was off, power down BEFORE restoring
         * the saved (possibly nonzero) level. Otherwise level before power-on.
         * Do not turn on with an unconfirmed saved level. */
        if(b->has_power&&b->saved_power==4){
            if(write_checked(b,PANEL_BL_POWER,4)<0){rc=-1;err=errno;}
            if(!rc&&write_checked(b,PANEL_BL_BRIGHTNESS,b->saved_level)<0){rc=-1;err=errno;}
        }else{
            if(write_checked(b,PANEL_BL_BRIGHTNESS,b->saved_level)<0){rc=-1;err=errno;}
            if(!rc&&b->has_power&&write_checked(b,PANEL_BL_POWER,0)<0){rc=-1;err=errno;}
        }
    }
    if(b->changed&&!rc&&verify_pair(b,b->saved_level,b->saved_power)<0){rc=-1;err=errno;}
    memset(b,0,sizeof *b);
    if(rc)errno=err;
    return rc;
}
