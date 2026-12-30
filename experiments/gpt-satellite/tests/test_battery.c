#define _DEFAULT_SOURCE
#include "../power/panel_battery.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

/* Fake kernel sysfs: the real reader runs against bounded, split payloads;
 * no actual battery or filesystem changes. */
static const char *attrs[4];
static size_t offsets[4];
static int opens,closes,non_sysfs,wrong_mode,open_fail;
static int checks;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);abort();}}while(0)
int __wrap_open(const char *p,int flags,...){
    CHECK(!strcmp(p,"/sys/class/power_supply/battery"));
    CHECK((flags&O_ACCMODE)==O_RDONLY&&(flags&O_DIRECTORY)&&!(flags&(O_CREAT|O_TRUNC)));
    if(open_fail){errno=ENOENT;return -1;} opens++;return 40;
}
int __wrap_openat(int dir,const char *name,int flags,...){
    const char *names[]={"type","present","capacity","status"};
    CHECK(dir==40&&(flags&O_ACCMODE)==O_RDONLY&&(flags&O_NOFOLLOW)&&!(flags&(O_CREAT|O_TRUNC)));
    for(int i=0;i<4;i++)if(!strcmp(name,names[i])){
        if(!attrs[i]){errno=ENOENT;return -1;}
        offsets[i]=0;opens++;return 41+i;
    }
    abort();
}
int __wrap_fstat(int fd,struct stat *st){
    CHECK(fd>=40&&fd<=44);
    memset(st,0,sizeof *st);st->st_mode=fd==40?S_IFDIR:S_IFREG;
    if(wrong_mode&&fd==43)st->st_mode=S_IFIFO;
    return 0;
}
int __wrap_fstatfs(int fd,struct statfs *st){
    CHECK(fd>=40&&fd<=44);memset(st,0,sizeof *st);
    st->f_type=non_sysfs?0:SYSFS_MAGIC;return 0;
}
ssize_t __wrap_read(int fd,void *buf,size_t n){
    CHECK(fd>=41&&fd<=44&&n>0);
    int i=fd-41;
    if(!attrs[i][offsets[i]])return 0;
    *(char*)buf=attrs[i][offsets[i]++];return 1;
}
int __wrap_close(int fd){CHECK(fd>=40&&fd<=44);closes++;return 0;}
static void reset(void){
    attrs[0]="Battery\n";attrs[1]="1\n";attrs[2]="71\n";attrs[3]="Charging\n";
    opens=closes=non_sysfs=wrong_mode=open_fail=0;
}
static void sample(int ok,int pct,PanelChargeState status){
    PanelLocalBattery b={100,PANEL_CHARGE_FULL};
    int ret=panel_battery_linux_read("battery",&b);
    CHECK((ret==0)==ok&&b.percent==pct&&b.charge==status&&opens==closes);
}
static void reader(void){
    reset();sample(1,71,PANEL_CHARGE_CHARGING);
    reset();attrs[3]="Not charging\n";sample(1,71,PANEL_CHARGE_NOT_CHARGING);
    reset();attrs[3]="Full\n";attrs[2]="100\n";sample(1,100,PANEL_CHARGE_FULL);
    reset();attrs[3]="Discharging\n";attrs[2]="0\n";sample(1,0,PANEL_CHARGE_DISCHARGING);
    reset();attrs[3]="Charging??";sample(1,71,PANEL_CHARGE_UNKNOWN);
    reset();attrs[3]=NULL;sample(1,71,PANEL_CHARGE_UNKNOWN);
    reset();attrs[1]=NULL;sample(1,71,PANEL_CHARGE_CHARGING);
    reset();attrs[1]="0\n";sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();attrs[0]="Mains\n";sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();attrs[2]="101\n";sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();attrs[2]="0123456789012345678901234567890123456789";sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();attrs[2]=NULL;sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();non_sysfs=1;sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();wrong_mode=1;sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();open_fail=1;sample(0,-1,PANEL_CHARGE_UNKNOWN);
    reset();PanelLocalBattery b;
    CHECK(panel_battery_linux_read("../battery",&b)<0&&b.percent==-1&&opens==0);
    CHECK(panel_battery_linux_read("battery",NULL)<0&&opens==0);
    CHECK(panel_battery_percent("100\n",4)==100);
    CHECK(panel_battery_percent("0",1)==0);
    CHECK(panel_battery_percent(" 71",3)==-1);
    CHECK(panel_battery_percent("71\0",3)==-1);
    CHECK(panel_battery_percent("71\n\n",4)==-1);
    CHECK(panel_battery_charge("Charging\0",9)==PANEL_CHARGE_UNKNOWN);
}
static int within(PanelRect r,int x,int y){return x>=r.x&&x<r.x+r.w&&y>=r.y&&y<r.y+r.h;}
static int overlaps(PanelRect a,PanelRect b){
    return a.w&&a.h&&b.w&&b.h&&a.x<b.x+b.w&&b.x<a.x+a.w&&a.y<b.y+b.h&&b.y<a.y+a.h;
}
static void pixels(int w,int h){
    PanelState s;panel_init(&s,1);panel_connect(&s,1);
    CHECK(!panel_snapshot(&s,1200,350,83,0)&&panel_local_battery(&s).percent==-1);
    size_t n=(size_t)w*h;
    uint16_t *old=calloc(n,sizeof *old),*cur=calloc(n,sizeof *cur);
    CHECK(old&&cur);
    PanelSurface a={old,w,h,w},b={cur,w,h,w};
    PanelRect r=panel_local_battery_rect(w,h);
    CHECK(!overlaps(r,panel_chat_rect(w,h)));
    for(int page=0;page<=PANEL_SCREEN_SETTINGS;page++){
        s.page=(PanelPage)page;s.chat_phase=page==PANEL_CHAT?CHAT_BUSY:CHAT_IDLE;
        CHECK(!overlaps(r,panel_pet_rect(&s,w,h)));
        CHECK(!panel_set_local_battery(&s,(PanelLocalBattery){-1,PANEL_CHARGE_UNKNOWN}));
        CHECK(!panel_draw(&s,a));
        for(int mode=0;mode<=PANEL_CHARGE_NOT_CHARGING;mode++){
            CHECK(!panel_set_local_battery(&s,(PanelLocalBattery){mode==PANEL_CHARGE_FULL?100:71,(PanelChargeState)mode}));
            CHECK(!panel_draw(&s,b));
            unsigned changed=0;
            for(int y=0;y<h;y++)for(int x=0;x<w;x++){
                size_t k=(size_t)y*w+x;
                if(old[k]!=cur[k]){changed++;if(!within(r,x,y))abort();}
            }
            CHECK(changed>0);
        }
    }
    free(old);free(cur);
    CHECK(!panel_set_local_battery(&s,(PanelLocalBattery){71,PANEL_CHARGE_CHARGING}));
    panel_connect(&s,0);CHECK(panel_local_battery(&s).percent==71);
    panel_connect(&s,1);CHECK(!panel_snapshot(&s,100,200,12,0)&&panel_local_battery(&s).percent==71);
    panel_tick(&s,PANEL_BATTERY_MAX_AGE_MS-1);CHECK(panel_local_battery(&s).percent==71);
    panel_tick(&s,PANEL_BATTERY_MAX_AGE_MS);CHECK(panel_local_battery(&s).percent==-1);
    CHECK(panel_set_local_battery(&s,(PanelLocalBattery){101,PANEL_CHARGE_CHARGING})<0);
    CHECK(panel_local_battery(&s).percent==-1&&panel_local_battery(&s).charge==PANEL_CHARGE_UNKNOWN);
    CHECK(panel_set_local_battery(&s,(PanelLocalBattery){71,(PanelChargeState)99})<0);
    CHECK(!panel_set_local_battery(&s,(PanelLocalBattery){-1,PANEL_CHARGE_CHARGING}));
    CHECK(panel_local_battery(&s).charge==PANEL_CHARGE_UNKNOWN);
}
int main(void){reader();pixels(800,480);pixels(1280,800);printf("Terminal battery: %d checks, 90 render comparisons OK\n",checks);}
