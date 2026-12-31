#define _POSIX_C_SOURCE 200809L
#include "../prefs/panel_prefs.h"
#include "../power/panel_power.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);abort();}}while(0)
static void event(PanelState *s,int w,int h,PanelRect r,PanelPointerEvent e){
    panel_pointer(s,w,h,r.x+r.w/2,r.y+r.h/2,e,s->now_ms+1);
}
static void tap(PanelState *s,int w,int h,PanelRect r){
    event(s,w,h,r,PANEL_DOWN);event(s,w,h,r,PANEL_UP);
}
static void crc(uint8_t *b){
    uint32_t v=UINT32_MAX;
    for(unsigned i=0;i<60;i++){
        v^=b[i];for(unsigned j=0;j<8;j++)v=(v>>1)^((v&1)?UINT32_C(0xedb88320):0);
    }
    v^=UINT32_MAX;for(unsigned i=0;i<4;i++)b[60+i]=(uint8_t)(v>>(i*8));
}
static void codec(void){
    PanelState a,b;panel_init(&a,1);panel_init(&b,0);
    CHECK(!panel_set_room(&a,ROOM_BUREAU));
    for(unsigned i=0;i<ROOM_COUNT;i++){
        CHECK(!panel_set_screen(&a,i,(PanelPowerPrefs){40+i,10+i,15000+i,60000+i}));
        CHECK(!panel_set_widgets(&a,i,1u<<i));CHECK(!panel_set_pet(&a,i,i%2));
    }
    uint8_t bytes[64],other[64],bad[64];
    CHECK(!panel_prefs_encode(&a,bytes)&&!memcmp(bytes,"EPPF",4));
    CHECK(!panel_chat_edit(&a,"Un secret qui ne doit pas etre enregistre"));
    a.connected=1;a.now_ms=42;a.page=PANEL_CHAT;a.pressing=1;
    CHECK(!panel_prefs_encode(&a,other)&&!memcmp(bytes,other,64));
    CHECK(!panel_prefs_decode(&b,bytes,64));
    CHECK(!panel_prefs_encode(&b,other)&&!memcmp(bytes,other,64));
    CHECK(!b.connected&&!b.pressing&&!b.chat_draft_len&&b.now_ms==0&&b.page!=PANEL_CHAT);
    PanelState before=b;
    CHECK(panel_prefs_decode(&b,bytes,63)<0&&!memcmp(&before,&b,sizeof b));
    for(unsigned i=0;i<64;i++){
        memcpy(bad,bytes,64);bad[i]^=1;
        CHECK(panel_prefs_decode(&b,bad,64)<0&&!memcmp(&before,&b,sizeof b));
    }
    const unsigned indices[]={0,4,5,6,7,8,12,13,14,15,19,23,25,26,27,37,38,39,49,50,51};
    for(size_t i=0;i<sizeof indices/sizeof *indices;i++){
        memcpy(bad,bytes,64);bad[indices[i]]=255;crc(bad);
        CHECK(panel_prefs_decode(&b,bad,64)<0&&!memcmp(&before,&b,sizeof b));
    }
    CHECK(panel_set_screen(&b,ROOM_SALON,(PanelPowerPrefs){1,2,0,0})<0);
    CHECK(panel_set_screen(&b,ROOM_SALON,(PanelPowerPrefs){100,1,100,100})<0);
    CHECK(panel_set_screen(&b,ROOM_SALON,(PanelPowerPrefs){100,1,86400001,0})<0);
}
static void touch_ui(int w,int h){
    PanelState s;panel_init(&s,0);s.page=PANEL_WELCOME;s.prefs_status=PREFS_SAVED;
    PanelPowerPrefs salon=s.screen[ROOM_SALON];
    tap(&s,w,h,panel_edit_rect(w,h));CHECK(s.page==PANEL_CUSTOMIZE);
    tap(&s,w,h,panel_screen_settings_rect(w,h));CHECK(s.page==PANEL_SCREEN_SETTINGS);
    tap(&s,w,h,panel_room_rect(w,h,ROOM_CHAMBRE));CHECK(s.room==ROOM_CHAMBRE&&s.prefs_dirty);
    PanelRect plus=panel_screen_adjust_rect(w,h,SCREEN_ACTIVE_LEVEL,1);
    event(&s,w,h,plus,PANEL_MOVE);event(&s,w,h,plus,PANEL_UP);
    CHECK(s.screen[ROOM_CHAMBRE].active_pct==30);
    tap(&s,w,h,plus);CHECK(s.screen[ROOM_CHAMBRE].active_pct==35);
    tap(&s,w,h,panel_screen_adjust_rect(w,h,SCREEN_DIM_LEVEL,0));CHECK(s.screen[ROOM_CHAMBRE].dim_pct==3);
    tap(&s,w,h,panel_screen_always_rect(w,h));
    CHECK(!s.screen[ROOM_CHAMBRE].dim_ms&&!s.screen[ROOM_CHAMBRE].off_ms);
    tap(&s,w,h,panel_screen_adjust_rect(w,h,SCREEN_OFF_DELAY,0));CHECK(s.screen[ROOM_CHAMBRE].off_ms==86400000);
    tap(&s,w,h,panel_screen_adjust_rect(w,h,SCREEN_DIM_DELAY,0));CHECK(s.screen[ROOM_CHAMBRE].dim_ms==7200000);
    CHECK(!memcmp(&salon,&s.screen[ROOM_SALON],sizeof salon));
    tap(&s,w,h,panel_screen_save_rect(w,h));CHECK(s.prefs_save_requested&&s.prefs_status==PREFS_PENDING);
    s.prefs_save_requested=0;tap(&s,w,h,panel_screen_back_rect(w,h));CHECK(s.page==PANEL_CUSTOMIZE);
    tap(&s,w,h,panel_edit_rect(w,h));CHECK(s.page==PANEL_WELCOME&&s.prefs_save_requested);
    PanelPower p;CHECK(!panel_power_init(&p,&s,s.now_ms,1));
    CHECK(panel_power_frame_presented(&p,&s,panel_power_frame_token(&p),s.now_ms)==1);
    CHECK(panel_power_brightness(&p,&s)==35);
}
static void path(char *out,size_t n,const char *dir,const char *name){CHECK(snprintf(out,n,"%s/%s",dir,name)>0);}
static void write_file(const char *p,const void *data,size_t n){
    int fd=open(p,O_WRONLY|O_CREAT|O_TRUNC,0600);CHECK(fd>=0);
    CHECK(write(fd,data,n)==(ssize_t)n);CHECK(!close(fd));
}
static void storage(void){
    char d[]="/tmp/eidolon-prefs-XXXXXX";CHECK(mkdtemp(d)!=NULL);
    char file[128],tmp[128],link[128];path(file,sizeof file,d,PANEL_PREFS_FILE);
    path(tmp,sizeof tmp,d,PANEL_PREFS_TEMP);path(link,sizeof link,d,"other");
    PanelPrefsStore p={0},q={0};PanelState a,b;panel_init(&a,0);panel_init(&b,0);
    CHECK(panel_prefs_store_open(&p,&a,d)==0&&a.prefs_status==PREFS_PENDING);
    CHECK(access(file,F_OK)<0&&errno==ENOENT);
    CHECK(panel_prefs_store_open(&q,&b,d)<0);
    CHECK(!panel_set_room(&a,ROOM_CHAMBRE));CHECK(!panel_set_screen(&a,ROOM_CHAMBRE,(PanelPowerPrefs){45,5,30000,60000}));
    a.page=PANEL_SCREEN_SETTINGS;PanelRect save=panel_screen_save_rect(800,480);
    event(&a,800,480,save,PANEL_DOWN);CHECK(!a.prefs_save_requested);
    CHECK(!panel_prefs_store_service(&p,&a)&&access(file,F_OK)<0);
    event(&a,800,480,save,PANEL_UP);CHECK(a.prefs_save_requested);a.chat_phase=CHAT_BUSY;
    CHECK(!panel_prefs_store_service(&p,&a)&&a.prefs_save_requested);
    a.chat_phase=CHAT_IDLE;CHECK(panel_prefs_store_service(&p,&a)==1);
    struct stat s1,s2;CHECK(!stat(file,&s1)&&s1.st_size==64&&(s1.st_mode&0777)==0600);
    CHECK(access(tmp,F_OK)<0);CHECK(a.prefs_status==PREFS_SAVED&&!a.prefs_dirty);
    panel_request_prefs_save(&a);CHECK(panel_prefs_store_service(&p,&a)==1);
    CHECK(!stat(file,&s2)&&s1.st_ino==s2.st_ino&&s1.st_mtime==s2.st_mtime);
    uint8_t expected[64],actual[64];CHECK(!panel_prefs_encode(&a,expected));panel_prefs_store_close(&p);
    write_file(tmp,"partiel",7);panel_init(&b,0);CHECK(panel_prefs_store_open(&p,&b,d)==1);
    CHECK(!panel_prefs_encode(&b,actual)&&!memcmp(expected,actual,64));
    CHECK(!panel_set_room(&b,ROOM_SALON));panel_request_prefs_save(&b);
    CHECK(panel_prefs_store_service(&p,&b)==1&&access(tmp,F_OK)<0);
    CHECK(!panel_prefs_encode(&b,expected));
    CHECK(!symlink(file,tmp));CHECK(!panel_set_room(&b,ROOM_BUREAU));panel_request_prefs_save(&b);
    CHECK(panel_prefs_store_service(&p,&b)<0&&b.prefs_status==PREFS_ERROR);
    CHECK(!unlink(tmp));panel_prefs_store_close(&p);panel_init(&a,0);
    CHECK(panel_prefs_store_open(&p,&a,d)==1);
    CHECK(!panel_prefs_encode(&a,actual)&&!memcmp(expected,actual,64));
    /* Valid external change must not be overwritten. */
    CHECK(!panel_set_room(&a,ROOM_CUISINE));CHECK(!panel_prefs_encode(&a,actual));write_file(file,actual,64);
    panel_request_prefs_save(&a);CHECK(panel_prefs_store_service(&p,&a)<0&&errno==ESTALE);
    panel_prefs_store_close(&p);actual[4]=2;crc(actual);write_file(file,actual,64);
    panel_init(&b,0);CHECK(panel_prefs_store_open(&p,&b,d)<0&&b.prefs_status==PREFS_ERROR&&b.room==ROOM_SALON);
    panel_request_prefs_save(&b);CHECK(panel_prefs_store_service(&p,&b)<0);
    int fd=open(file,O_RDONLY);CHECK(fd>=0);CHECK(read(fd,expected,64)==64&&!memcmp(expected,actual,64));CHECK(!close(fd));
    CHECK(!unlink(file));CHECK(!symlink("/dev/null",file));CHECK(panel_prefs_store_open(&p,&b,d)<0);CHECK(!unlink(file));
    write_file(file,"x",1);CHECK(panel_prefs_store_open(&p,&b,d)<0);CHECK(!unlink(file));
    CHECK(!mkfifo(file,0600));CHECK(panel_prefs_store_open(&p,&b,d)<0);CHECK(!unlink(file));
    CHECK(!chmod(d,0755));CHECK(panel_prefs_store_open(&p,&b,d)<0);CHECK(!chmod(d,0700));
    CHECK(panel_prefs_store_open(&p,&b,".")<0);
    CHECK(!symlink(d,link));CHECK(panel_prefs_store_open(&p,&b,link)<0);CHECK(!unlink(link));
    CHECK(!rmdir(d));
}
int main(void){codec();touch_ui(800,480);touch_ui(1280,800);storage();printf("Preferences: %u checks OK\n",checks);return 0;}
