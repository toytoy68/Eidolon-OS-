/* Host-only PPM writer; panel.c is the embedded render core. */
#include "panel.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
static int number(const char*s,int lo,int hi,int*out){
    char *tail;errno=0;long n=strtol(s,&tail,10);if(errno||!*s||*tail||n<lo||n>hi)return -1;*out=(int)n;return 0;
}
int main(int argc,char**argv){
    if(argc<11||argc>19){fprintf(stderr,"usage: %s WIDTH HEIGHT PAGE CONNECTED HAS_SNAPSHOT SOLAR HOUSE BATTERY ALERTS AGE_MS [PTT [ROOM [MASK [SAMPLE [PET [PREFS_STATUS [LOCAL_BATTERY [CHARGE_STATE]]]]]]]]\n",argv[0]);return 2;}
    int w,h,p,online,has,solar,house,batt,alerts,age;
    if(number(argv[1],800,1280,&w)||number(argv[2],480,800,&h)||number(argv[3],0,PANEL_SCREEN_SETTINGS,&p)||
       number(argv[4],0,1,&online)||number(argv[5],0,1,&has)||number(argv[6],0,99999,&solar)||
       number(argv[7],0,99999,&house)||number(argv[8],0,100,&batt)||number(argv[9],0,99,&alerts)||
       number(argv[10],0,86400000,&age)||!((w==800&&h==480)||(w==1280&&h==800)))return 2;
    int press=0,room=0,mask=-1,sample=0,pet=-1,status=PREFS_RAM,local_pct=-1,charge=PANEL_CHARGE_UNKNOWN;
    if((argc>=12&&number(argv[11],0,1,&press))||(argc>=13&&number(argv[12],0,ROOM_COUNT-1,&room))||
       (argc>=14&&number(argv[13],-1,255,&mask))||(argc>=15&&number(argv[14],0,1,&sample))||(argc>=16&&number(argv[15],0,1,&pet))||(argc>=17&&number(argv[16],0,PREFS_STATUS_COUNT-1,&status))||
       (argc>=18&&number(argv[17],-1,100,&local_pct))||(argc>=19&&number(argv[18],0,PANEL_CHARGE_NOT_CHARGING,&charge)))return 2;
    PanelState st;panel_init(&st,1);panel_connect(&st,1);
    if(has&&panel_snapshot(&st,solar,house,batt,alerts))return 2;
    if(panel_set_room(&st,room)||(mask>=0&&panel_set_widgets(&st,room,(unsigned)mask)))return 2;
    if(pet>=0&&panel_set_pet(&st,room,pet))return 2;
    st.prefs_status=(PanelPrefsStatus)status;
    if(sample){
        const int temps[]={215,224,193,208},humidities[]={48,53,47,45};
        if(panel_set_clock(&st,(PanelClock){2026,12,20,20,42,17})||
           panel_room_snapshot(&st,room,temps[room],humidities[room]))return 2;
    }
    panel_tick(&st,(uint64_t)age);panel_connect(&st,online);st.page=(PanelPage)p;
    if(panel_set_local_battery(&st,(PanelLocalBattery){local_pct,(PanelChargeState)charge}))return 2;
    if(!sample){
        time_t now=time(NULL);struct tm *tm=localtime(&now);
        if(tm)panel_set_clock(&st,(PanelClock){tm->tm_year+1900,tm->tm_mon+1,tm->tm_mday,tm->tm_hour,tm->tm_min,tm->tm_sec});
    }
    if(p==PANEL_CHAT&&sample&&online){
        st.chat_capable=1;
        panel_chat_edit(&st,"Peux-tu afficher ma production solaire ?");
        panel_chat_submit(&st);
        const char*reply="Voici un exemple de graphique de votre énergie. La production solaire dépasse actuellement la consommation de la maison. Les valeurs sont fictives.";
        panel_chat_append(&st,(const uint8_t*)reply,strlen(reply));panel_chat_visual(&st,1440,350);panel_chat_finish(&st);
        if(press){st.chat_keyboard=1;panel_chat_edit(&st,"Et pour ce soir ?");}
    }
    if(press&&p!=PANEL_CHAT){PanelRect r=panel_ptt_rect(w,h);panel_pointer(&st,w,h,r.x+r.w/2,r.y+r.h/2,PANEL_DOWN,st.now_ms);}
    uint16_t *pixels=calloc((size_t)w*h,sizeof *pixels);if(!pixels)return 1;
    PanelSurface s={pixels,w,h,w};int ret=panel_draw(&st,s);
    if(ret==0){printf("P6\n%d %d\n255\n",w,h);for(int i=0;i<w*h;i++){uint16_t c=pixels[i];
      unsigned char rgb[3]={(unsigned char)(((c>>11)&31)*255/31),(unsigned char)(((c>>5)&63)*255/63),(unsigned char)((c&31)*255/31)};
      if(fwrite(rgb,1,3,stdout)!=3){ret=-1;break;}}}
    free(pixels);return ret||fflush(stdout)==EOF?1:0;
}
