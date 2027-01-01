/* Native RGB565 renderer; no UI toolkit, OS API, audio or network dependency. */
#include "panel.h"
#include <stdio.h>
#include <string.h>
#include "font_data.h"
#include "glyph_lookup.h"
#define RGB(r,g,b) ((uint16_t)(((r)>>3)<<11|((g)>>2)<<5|((b)>>3)))
#define BG RGB(9,17,29)
#define CARD RGB(19,31,46)
#define CARD2 RGB(26,42,58)
#define EDGE RGB(42,59,76)
#define TEXT RGB(239,247,252)
#define DIM RGB(155,177,194)
#define TEAL RGB(60,225,199)
#define BLUE RGB(105,174,255)
#define GOLD RGB(255,194,88)
#define DARK RGB(9,50,53)
#define WARN RGB(255,162,94)
static void fill(PanelSurface s,int x,int y,int w,int h,uint16_t c) {
    if (w<=0 || h<=0) return;
    if (x<0) {w+=x;x=0;} if (y<0) {h+=y;y=0;}
    if (x>=s.width || y>=s.height) return;
    if(w>s.width-x)w=s.width-x;
    if(h>s.height-y)h=s.height-y;
    for(int j=0;j<h;j++){uint16_t *p=s.pixels+(size_t)(y+j)*(size_t)s.stride+(size_t)x;
      for(int i=0;i<w;i++)p[i]=c;}
}
/* Logical canvas 800x480; supports independent physical x/y scaling. */
static PanelRect physical(int w,int h,PanelRect r){
    int x=r.x*w/800,y=r.y*h/480;
    return (PanelRect){x,y,(r.x+r.w)*w/800-x,(r.y+r.h)*h/480-y};
}
static void box(PanelSurface s,int x,int y,int w,int h,uint16_t c){
    PanelRect r=physical(s.width,s.height,(PanelRect){x,y,w,h});fill(s,r.x,r.y,r.w,r.h,c);
}
static uint16_t mix(uint16_t bg,uint16_t fg,int a){
    unsigned r=(((bg>>11)&31)*(3-a)+((fg>>11)&31)*a+1)/3;
    unsigned g=(((bg>>5)&63)*(3-a)+((fg>>5)&63)*a+1)/3;
    unsigned b=((bg&31)*(3-a)+(fg&31)*a+1)/3;
    return (uint16_t)((r<<11)|(g<<5)|b);
}
static void rounded(PanelSurface s,int x,int y,int w,int h,int radius,uint16_t c){
    if(w<2*radius||h<2*radius){box(s,x,y,w,h,c);return;}
    box(s,x+radius,y,w-2*radius,h,c);box(s,x,y+radius,w,h-2*radius,c);
    for(int j=0;j<radius;j++){int k=0;while(k<radius&&(radius-k)*(radius-k)+(radius-j)*(radius-j)>radius*radius)k++;
        box(s,x+k,y+j,w-2*k,1,c);box(s,x+k,y+h-1-j,w-2*k,1,c);}
}
static void disc(PanelSurface s,int x,int y,int r,uint16_t c){
    for(int dy=-r;dy<=r;dy++){int dx=r;while(dx*dx+dy*dy>r*r)dx--;
        box(s,x-dx,y+dy,2*dx+1,1,c);}
}
static void ring(PanelSurface s,int x,int y,int r,int t,uint16_t c,uint16_t bg){
    disc(s,x,y,r,c);disc(s,x,y,r-t,bg);
}
static void line(PanelSurface s,int x,int y,int x2,int y2,int t,uint16_t c){
    int dx=x2-x,dy=y2-y,ax=dx<0?-dx:dx,ay=dy<0?-dy:dy,n=ax>ay?ax:ay;
    if(!n){box(s,x,y,t,t,c);return;}
    for(int i=0;i<=n;i++)box(s,x+dx*i/n-t/2,y+dy*i/n-t/2,t,t,c);
}
static const Glyph* lookup(const Font*f,int index){
    const Glyph*g=&f->g[index];return g->advance?g:&f->g['?'-32];
}
static int width(const Font*f,const char*t){
    int w=0;const unsigned char*p=(const unsigned char*)t;while(*p)w+=lookup(f,glyph_index(&p))->advance;return w;
}
static void text(PanelSurface s,int x,int y,const char*t,const Font*f,uint16_t c,uint16_t bg){
    const unsigned char*p=(const unsigned char*)t;
    while(*p){const Glyph*g=lookup(f,glyph_index(&p));
      for(int j=0;j<g->h;j++)for(int i=0;i<g->w;i++){int k=j*g->w+i,a=(f->bits[g->off+k/4]>>(6-2*(k%4)))&3;
        if(a)box(s,x+g->x+i,y+g->y+j,1,1,mix(bg,c,a));}
      x+=g->advance;
    }
}
static void ct(PanelSurface s,int x,int y,int w,const char*t,const Font*f,uint16_t c,uint16_t bg){
    text(s,x+(w-width(f,t))/2,y,t,f,c,bg);
}
static void icon(PanelSurface s,int kind,int x,int y,uint16_t c,uint16_t bg){
    if(kind==0){line(s,x-9,y,x,y-9,2,c);line(s,x,y-9,x+9,y,2,c);line(s,x-7,y,x-7,y+8,2,c);line(s,x+7,y,x+7,y+8,2,c);line(s,x-7,y+8,x+7,y+8,2,c);}
    else if(kind==1){rounded(s,x-4,y-10,8,15,4,c);line(s,x-7,y-1,x-7,y+2,2,c);line(s,x+7,y-1,x+7,y+2,2,c);line(s,x-7,y+2,x,y+7,2,c);line(s,x+7,y+2,x,y+7,2,c);line(s,x,y+7,x,y+10,2,c);line(s,x-4,y+10,x+4,y+10,2,c);}
    else if(kind==2){ring(s,x,y,10,2,c,bg);line(s,x-3,y-5,x+5,y,2,c);line(s,x+5,y,x-3,y+5,2,c);line(s,x-3,y+5,x-3,y-5,2,c);}
    else if(kind==3){for(int i=0;i<4;i++)rounded(s,x-8+i*5,y+8-(i+1)*4,3,(i+1)*4,1,c);}
    else if(kind==4){ring(s,x,y,7,2,c,bg);for(int i=-1;i<=1;i++)for(int j=-1;j<=1;j++)if(i||j)line(s,x+10*i,y+10*j,x+13*i,y+13*j,2,c);}
    else if(kind==6){ring(s,x,y,10,2,c,bg);line(s,x,y,x,y-6,2,c);line(s,x,y,x+5,y+2,2,c);}
    else if(kind==7){rounded(s,x-3,y-11,6,16,3,c);disc(s,x,y+7,5,c);line(s,x,y-7,x,y+6,2,bg);}
    else if(kind==8){line(s,x,y-11,x-7,y+1,2,c);line(s,x,y-11,x+7,y+1,2,c);line(s,x-7,y+1,x-5,y+8,2,c);line(s,x+7,y+1,x+5,y+8,2,c);line(s,x-5,y+8,x+5,y+8,2,c);}
    else if(kind==9){rounded(s,x-8,y-9,16,18,3,c);box(s,x-6,y-6,12,12,bg);box(s,x-4,y-2,8,2,c);box(s,x-4,y+2,6,2,c);}
    else if(kind==5){rounded(s,x-11,y-6,21,12,3,c);rounded(s,x-9,y-4,17,8,2,bg);box(s,x+10,y-2,3,4,c);box(s,x-7,y-2,9,4,c);}
}
PanelRect panel_nav_rect(int w,int h,int i){
    if(i<0||i>4)return (PanelRect){0,0,0,0};
    int slot=i==PANEL_WELCOME?0:i+1;
    return physical(w,h,(PanelRect){20+slot*154,411,144,50});
}
PanelRect panel_edit_rect(int w,int h){return physical(w,h,(PanelRect){618,75,162,36});}
PanelRect panel_room_rect(int w,int h,int i){
    if(i<0||i>=ROOM_COUNT)return (PanelRect){0,0,0,0};
    return physical(w,h,(PanelRect){20+i*192,135,184,46});
}
PanelRect panel_widget_rect(int w,int h,int i){
    if(i<0||i>=W_COUNT)return (PanelRect){0,0,0,0};
    return physical(w,h,(PanelRect){20+(i%4)*192,225+(i/4)*75,184,65});
}
PanelRect panel_ptt_rect(int w,int h){return physical(w,h,(PanelRect){280,303,240,51});}
static PanelRect slot_rect(int w,int h,int i){return physical(w,h,(PanelRect){352+(i%2)*218,119+(i/2)*133,210,125});}
static int inside(PanelRect r,int x,int y){return x>=r.x&&y>=r.y&&x-r.x<r.w&&y-r.y<r.h;}
static int valid_size(int w,int h){return (w==800&&h==480)||(w==1280&&h==800);}
static unsigned count_bits(unsigned m){unsigned n=0;while(m){n+=m&1u;m>>=1;}return n;}
int panel_set_room(PanelState*s,int room){if(room<0||room>=ROOM_COUNT)return -1;s->room=(PanelRoom)room;return 0;}
int panel_set_widgets(PanelState*s,int room,unsigned mask){
    if(room<0||room>=ROOM_COUNT||mask>>W_COUNT||count_bits(mask)>4)return -1;
    s->widgets[room]=mask;return 0;
}
static int month_days(int y,int m){
    static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return days[m-1]+(m==2&&y%4==0&&(y%100!=0||y%400==0));
}
int panel_set_clock(PanelState*s,PanelClock c){
    if(c.year<2000||c.year>2099||c.month<1||c.month>12||c.day<1||
       c.day>month_days(c.year,c.month)||c.hour<0||c.hour>23||c.minute<0||c.minute>59||c.second<0||c.second>59)return -1;
    s->clock=c;s->clock_ms=s->now_ms;s->clock_valid=1;return 0;
}
int panel_clock_read(const PanelState*s,PanelClock*out){
    if(!out||!s->clock_valid||s->now_ms<s->clock_ms||s->now_ms-s->clock_ms>=172800000)return -1;
    PanelClock c=s->clock;
    unsigned sec=(unsigned)((s->now_ms-s->clock_ms)/1000)+c.hour*3600+c.minute*60+c.second;
    while(sec>=86400){sec-=86400;if(++c.day>month_days(c.year,c.month)){c.day=1;if(++c.month>12){c.month=1;if(++c.year>2099)return -1;}}}
    c.hour=(int)(sec/3600);c.minute=(int)((sec/60)%60);c.second=(int)(sec%60);*out=c;return 0;
}
int panel_room_snapshot(PanelState*s,int room,int temp,int humidity){
    if(!s->connected||room<0||room>=ROOM_COUNT||temp< -500||temp>800||humidity<0||humidity>100)return -1;
    s->room_has[room]=1;s->temp_tenths[room]=temp;s->humidity[room]=humidity;s->room_ms[room]=s->now_ms;return 0;
}
void panel_init(PanelState*s,int voice){
    memset(s,0,sizeof *s);s->voice_capable=!!voice;s->page=PANEL_WELCOME;
    s->widgets[ROOM_SALON]=(1u<<W_SOLAR)|(1u<<W_HOUSE)|(1u<<W_TEMP)|(1u<<W_MEDIA);
    s->widgets[ROOM_CUISINE]=(1u<<W_TEMP)|(1u<<W_HUMIDITY)|(1u<<W_REMINDERS)|(1u<<W_SOLAR);
    s->widgets[ROOM_CHAMBRE]=(1u<<W_TEMP)|(1u<<W_HUMIDITY)|(1u<<W_REMINDERS);
    s->widgets[ROOM_BUREAU]=(1u<<W_HOUSE)|(1u<<W_BATTERY)|(1u<<W_ALERTS)|(1u<<W_TEMP);
}
void panel_cancel(PanelState*s){s->pressing=0;s->press_deadline_ms=0;}
void panel_connect(PanelState*s,int connected){if(connected&&!s->connected){s->has_snapshot=0;memset(s->room_has,0,sizeof s->room_has);}s->connected=!!connected;if(!connected)panel_cancel(s);}
int panel_snapshot(PanelState*s,int solar,int house,int batt,int alerts){
    if(!s->connected || solar<0 || solar>99999 || house<0 || house>99999 || batt<0 || batt>100 || alerts<0 || alerts>99)return -1;
    s->solar_w=solar;s->house_w=house;s->battery_pct=batt;s->alerts=alerts;
    s->snapshot_ms=s->now_ms;s->has_snapshot=1;return 0;
}
void panel_tick(PanelState*s,uint64_t now){
    if(now<s->now_ms){panel_cancel(s);return;}s->now_ms=now;
    if(s->pressing&&now>=s->press_deadline_ms)panel_cancel(s);
}
void panel_pointer(PanelState*s,int w,int h,int x,int y,PanelPointerEvent event,uint64_t now_ms){
    /* Time must be the current monotonic time at dispatch. A stale/invalid
     * event is fail-closed and cannot masquerade as a physical release. */
    if(now_ms<s->now_ms){s->pointer_down=1;panel_cancel(s);return;}
    panel_tick(s,now_ms);
    if(event==PANEL_UP){s->pointer_down=0;panel_cancel(s);return;}
    if(event==PANEL_CANCEL){s->pointer_down=1;panel_cancel(s);return;}
    int valid=valid_size(w,h)&&x>=0&&y>=0&&x<w&&y<h;
    if(event==PANEL_MOVE){
        /* Even an orphan MOVE proves contact may exist. Never arm on MOVE. */
        s->pointer_down=1;
        if(!valid||!inside(panel_ptt_rect(w,h),x,y))panel_cancel(s);
        return;
    }
    if(event!=PANEL_DOWN||s->pointer_down){s->pointer_down=1;panel_cancel(s);return;}
    s->pointer_down=1; /* latch before checking coordinates, even outside screen */
    if(!valid){panel_cancel(s);return;}
    if((s->page==PANEL_WELCOME||s->page==PANEL_CUSTOMIZE)&&inside(panel_edit_rect(w,h),x,y)){
       s->page=s->page==PANEL_WELCOME?PANEL_CUSTOMIZE:PANEL_WELCOME;return;
    }
    if(s->page==PANEL_WELCOME){
       unsigned n=count_bits(s->widgets[s->room]);
       if(n>0&&n<4&&inside(slot_rect(w,h,(int)n),x,y)){s->page=PANEL_CUSTOMIZE;return;}
    }
    if(s->page==PANEL_CUSTOMIZE){
       for(int i=0;i<ROOM_COUNT;i++)if(inside(panel_room_rect(w,h,i),x,y)){panel_set_room(s,i);return;}
       for(int i=0;i<W_COUNT;i++)if(inside(panel_widget_rect(w,h,i),x,y)){
          panel_set_widgets(s,s->room,s->widgets[s->room]^(1u<<i));return;
       }
    }
    for(int i=0;i<5;i++)if(inside(panel_nav_rect(w,h,i),x,y)){s->page=(PanelPage)i;panel_cancel(s);return;}
    if(s->page==PANEL_VOICE && s->connected && s->voice_capable && inside(panel_ptt_rect(w,h),x,y)&&now_ms<=UINT64_MAX-15000){
       s->pressing=1;s->press_deadline_ms=now_ms+15000;
    }
}
static void header(PanelSurface s,const PanelState*st){
    disc(s,35,34,16,DARK);ring(s,35,34,11,2,TEAL,DARK);disc(s,35,34,4,TEAL);
    disc(s,42,26,3,TEXT);
    text(s,58,14,"Eidolon",&title_font,TEXT,BG);
    text(s,60,44,"Satellite",&small_font,DIM,BG);
    rounded(s,604,19,176,32,16,CARD);
    disc(s,619,35,4,st->connected?TEAL:WARN);
    text(s,630,25,st->connected?"Relais de simulation":"Hors connexion",&small_font,st->connected?TEAL:WARN,CARD);
}
static void navigation(PanelSurface s,const PanelState*st){
    const char*labels[]={"Accueil","Maison","Parler","Médias","État"};
    const int icons[]={6,0,1,2,3};
    box(s,20,395,760,1,EDGE);
    for(int i=0;i<5;i++){
      int page=i==0?PANEL_WELCOME:i-1;
      int x=20+i*154,active=page==(int)st->page||(page==PANEL_WELCOME&&st->page==PANEL_CUSTOMIZE);
      uint16_t bg=active?DARK:CARD,c=active?TEAL:DIM;
      rounded(s,x,411,144,50,12,bg);
      if(active)box(s,x+17,458,110,3,TEAL);
      icon(s,icons[i],x+28,436,c,bg);text(s,x+46,425,labels[i],&medium_font,c,bg);
    }
}
static void energy(PanelSurface s,const PanelState*st,int fresh){
    char num[24];
    rounded(s,20,116,472,263,18,CARD);
    text(s,39,129,"Énergie",&title_font,TEXT,CARD);
    text(s,39,164,"Production et consommation instantanées",&small_font,DIM,CARD);
    box(s,256,200,1,115,EDGE);
    int val[2]={st->solar_w,st->house_w};uint16_t colors[2]={GOLD,BLUE};
    for(int i=0;i<2;i++){
      int x=39+i*236;uint16_t color=colors[i];
      icon(s,i?0:4,x+14,211,color,CARD);
      text(s,x+36,198,i?"Maison":"Solaire",&medium_font,color,CARD);
      if(st->has_snapshot)snprintf(num,sizeof num,"%d W",val[i]);else strcpy(num,"--");
      const Font*f=width(&large_font,num)>199?&title_font:&large_font;
      text(s,x,229,num,f,TEXT,CARD);
      rounded(s,x,289,198,8,4,EDGE);
      int max=val[0]>val[1]?val[0]:val[1];if(max<1000)max=1000;
      if(st->has_snapshot){int a=val[i]*198/max;if(a>0)rounded(s,x,289,a,8,4,color);}
    }
    text(s,39,337,st->has_snapshot?(fresh?"Données de démonstration":"Dernières valeurs reçues"):"En attente de mesures",&small_font,fresh?DIM:WARN,CARD);
    if(fresh){int phase=(int)((st->now_ms/180)%12);for(int i=0;i<12;i++)
      disc(s,362+10*i,349,i==phase?3:2,i==phase?TEAL:EDGE);}
    rounded(s,508,116,272,153,18,CARD);
    icon(s,5,540,146,TEAL,CARD);text(s,559,134,"Batterie maison",&medium_font,DIM,CARD);
    if(st->has_snapshot)snprintf(num,sizeof num,"%d%%",st->battery_pct);else strcpy(num,"--");
    text(s,529,163,num,&large_font,TEXT,CARD);
    rounded(s,530,229,227,12,6,EDGE);
    if(st->has_snapshot&&st->battery_pct>0)rounded(s,530,229,227*st->battery_pct/100,12,6,TEAL);
    rounded(s,508,281,272,98,18,CARD);
    disc(s,538,311,5,st->has_snapshot?(st->alerts?WARN:TEAL):DIM);
    text(s,552,299,"Darme",&medium_font,TEXT,CARD);
    if(st->has_snapshot)snprintf(num,sizeof num,"%d alerte%s",st->alerts,st->alerts==1?"":"s");else strcpy(num,"En attente");
    text(s,530,332,num,&title_font,st->has_snapshot?(st->alerts?WARN:TEXT):DIM,CARD);
}
static void voice(PanelSurface s,const PanelState*st){
    rounded(s,20,78,760,301,18,CARD);
    ct(s,20,91,760,"Parler à Eidolon",&title_font,TEXT,CARD);
    int cx=400,cy=216,phase=(int)((st->now_ms/160)%8);
    ring(s,cx,cy,73,1,EDGE,CARD);
    ring(s,cx,cy,58,2,st->pressing?TEAL:BLUE,CARD);
    disc(s,cx,cy,45,DARK);icon(s,1,cx,cy,TEAL,DARK);
    const int dx[]={0,51,73,51,0,-51,-73,-51},dy[]={-73,-51,0,51,73,51,0,-51};
    for(int i=0;i<8;i++)disc(s,cx+dx[i],cy+dy[i],i==phase&&st->connected?4:2,i==phase&&st->connected?TEAL:EDGE);
    int enabled=st->connected&&st->voice_capable;
    uint16_t bg=enabled?TEAL:CARD2;
    rounded(s,280,303,240,51,14,bg);
    ct(s,280,317,240,st->pressing?"Relâcher pour arrêter":enabled?"Maintenir pour parler":"Non disponible",&medium_font,enabled?BG:DIM,bg);
    ct(s,20,358,760,"Simulation uniquement - aucun micro activé",&small_font,DIM,CARD);
}
static void media(PanelSurface s){
    rounded(s,20,78,760,301,18,CARD);
    text(s,39,91,"Médias",&title_font,TEXT,CARD);
    /* Deliberately no fabricated track or controls that pretend to play. */
    rounded(s,39,142,204,204,16,CARD2);
    for(int i=0;i<5;i++)ring(s,141,244,76-i*12,1,EDGE,CARD2);
    disc(s,141,244,32,DARK);disc(s,141,244,7,TEAL);
    text(s,267,176,"Lecteur multimédia",&title_font,TEXT,CARD);
    text(s,267,220,"Aucune source connectée",&medium_font,DIM,CARD);
    text(s,267,250,"Lecture audio et vidéo à qualifier",&small_font,DIM,CARD);
}
static void status(PanelSurface s,const PanelState*st){
    rounded(s,20,78,760,301,18,CARD);
    text(s,39,91,"État du terminal",&title_font,TEXT,CARD);
    const char*label[]={"Connexion","Affichage","Profil vocal","Accès production"};
    const char*val[]={st->connected?"Relais simulé":"Hors connexion","RGB565 natif",st->voice_capable?"Simulation locale":"Affichage seul","Désactivé"};
    for(int i=0;i<4;i++){
      int y=146+i*55;box(s,39,y+40,722,1,EDGE);
      text(s,39,y,label[i],&medium_font,DIM,CARD);
      text(s,440,y,val[i],&medium_font,i==3?WARN:TEXT,CARD);
    }
}
static const char*room_names[]={"Salon","Cuisine","Chambre","Bureau"};
static const char*widget_names[]={"Solaire","Consommation","Batterie maison","Darme","Température","Humidité","Médias","Rappels"};
static const int widget_icons[]={4,0,5,3,7,8,2,9};
static const uint16_t widget_colors[]={GOLD,BLUE,TEAL,TEAL,GOLD,BLUE,TEAL,BLUE};
/* Integer polar table: sine at 6-degree intervals (no libm or floating point). */
static const short sine60[]={0,105,208,309,407,500,588,669,743,809,866,914,951,978,995,1000,995,978,951,914,866,809,743,669,588,500,407,309,208,105,0,-105,-208,-309,-407,-500,-588,-669,-743,-809,-866,-914,-951,-978,-995,-1000,-995,-978,-951,-914,-866,-809,-743,-669,-588,-500,-407,-309,-208,-105};
static int polar_x(int i,int r){return sine60[i%60]*r/1000;}
static int polar_y(int i,int r){return -sine60[(i+15)%60]*r/1000;}
static void hand(PanelSurface s,int x,int y,int step,int radius,int thick,uint16_t c){
    line(s,x,y,x+polar_x(step,radius),y+polar_y(step,radius),thick,c);
}
static void clock_card(PanelSurface s,const PanelState*st){
    int only=st->widgets[st->room]==0,cx=only?225:178,cy=only?248:220,radius=only?112:88;
    const uint16_t bezel=RGB(33,62,77),face=RGB(10,27,42);
    rounded(s,20,119,only?760:316,258,20,CARD);
    disc(s,cx,cy,radius,bezel);disc(s,cx,cy,radius-3,face);
    ring(s,cx,cy,radius-9,1,EDGE,face);
    for(int i=0;i<60;i++){
       int major=i%5==0,r=radius-(major?23:16);
       line(s,cx+polar_x(i,r),cy+polar_y(i,r),cx+polar_x(i,radius-12),cy+polar_y(i,radius-12),major?2:1,major?DIM:EDGE);
    }
    const char*digits[]={"12","3","6","9"};
    for(int i=0;i<4;i++){int x=cx+polar_x(i*15,radius-37),y=cy+polar_y(i*15,radius-37);ct(s,x-20,y-9,40,digits[i],&small_font,DIM,face);}
    PanelClock c;char value[24],date[64];
    if(!panel_clock_read(st,&c)){
        int hour=(c.hour%12)*5+c.minute/12;
        hand(s,cx,cy,hour,radius*39/88,5,TEXT);hand(s,cx,cy,c.minute,radius*58/88,3,BLUE);hand(s,cx,cy,c.second,radius*68/88,1,TEAL);
        disc(s,cx+polar_x(c.second,radius-1),cy+polar_y(c.second,radius-1),4,TEAL);
        disc(s,cx,cy,4,TEAL);
        snprintf(value,sizeof value,"%02d:%02d",c.hour,c.minute);
        const char*months[]={"janvier","février","mars","avril","mai","juin","juillet","août","septembre","octobre","novembre","décembre"};
        static const int offset[]={0,3,2,5,0,3,5,1,4,6,2,4};
        int y=c.year-(c.month<3),weekday=(y+y/4-y/100+y/400+offset[c.month-1]+c.day)%7;
        const char*days[]={"Dimanche","Lundi","Mardi","Mercredi","Jeudi","Vendredi","Samedi"};
        snprintf(date,sizeof date,"%s %d %s",days[weekday],c.day,months[c.month-1]);
    }else{strcpy(value,"--:--");strcpy(date,"Horloge non réglée");}
    if(only){ct(s,365,185,390,value,&clock_font,TEXT,CARD);ct(s,365,275,390,date,&medium_font,DIM,CARD);}
    else{ct(s,20,311,316,value,&large_font,TEXT,CARD);ct(s,20,356,316,date,&small_font,DIM,CARD);}
}
static void widget_card(PanelSurface s,const PanelState*st,int slot,int widget){
    int x=352+(slot%2)*218,y=119+(slot/2)*133;
    rounded(s,x,y,210,125,16,CARD);
    uint16_t color=widget_colors[widget];char v[40];
    icon(s,widget_icons[widget],x+28,y+27,color,CARD);
    text(s,x+49,y+16,widget_names[widget],&small_font,DIM,CARD);
    int known=0,fresh=0,room=st->room;
    const char*hint="Source à connecter";
    if(widget<=W_ALERTS){
        known=st->has_snapshot;fresh=known&&st->connected&&st->now_ms-st->snapshot_ms<10000;
        hint=known?(fresh?"Simulation":"Dernière valeur"):"En attente de mesures";
        if(widget==W_SOLAR||widget==W_HOUSE)snprintf(v,sizeof v,"%d W",widget==W_SOLAR?st->solar_w:st->house_w);
        else if(widget==W_BATTERY)snprintf(v,sizeof v,"%d%%",st->battery_pct);
        else snprintf(v,sizeof v,"%d alerte%s",st->alerts,st->alerts==1?"":"s");
        if(!known)strcpy(v,"--");
    }else if(widget==W_TEMP||widget==W_HUMIDITY){
        known=st->room_has[room];fresh=known&&st->connected&&st->now_ms-st->room_ms[room]<10000;
        hint=known?(fresh?"Simulation pièce":"Dernière valeur"):"Capteur non connecté";
        if(!known)strcpy(v,"--");
        else if(widget==W_HUMIDITY)snprintf(v,sizeof v,"%d%%",st->humidity[room]);
        else{int t=st->temp_tenths[room],a=t<0?-t:t;snprintf(v,sizeof v,"%s%d,%d °C",t<0?"-":"",a/10,a%10);}
    }else if(widget==W_MEDIA)strcpy(v,"Non connecté");
    else strcpy(v,"Non connecté");
    const Font *value_font=width(&title_font,v)<=178?&title_font:&medium_font;
    text(s,x+16,y+45,v,value_font,known?TEXT:DIM,CARD);
    text(s,x+16,y+94,hint,&small_font,known&&!fresh?WARN:DIM,CARD);
    if(widget==W_BATTERY&&known){rounded(s,x+16,y+80,178,5,2,EDGE);if(st->battery_pct)rounded(s,x+16,y+80,178*st->battery_pct/100,5,2,TEAL);}
}
static void welcome(PanelSurface s,const PanelState*st){
    text(s,20,73,room_names[st->room],&title_font,TEXT,BG);
    rounded(s,618,75,162,36,12,CARD2);
    ct(s,618,82,162,"Personnaliser",&medium_font,TEAL,CARD2);
    clock_card(s,st);
    unsigned mask=st->widgets[st->room];int slot=0;
    for(int i=0;i<W_COUNT;i++)if(mask&(1u<<i))widget_card(s,st,slot++,i);
    if(slot>0&&slot<4){
        int x=352+(slot%2)*218,y=119+(slot/2)*133;
        rounded(s,x,y,210,125,16,CARD);
        ring(s,x+105,y+45,16,1,EDGE,CARD);
        line(s,x+98,y+45,x+112,y+45,2,TEAL);line(s,x+105,y+38,x+105,y+52,2,TEAL);
        ct(s,x,y+76,210,"Ajouter un widget",&medium_font,DIM,CARD);
    }
}
static void customize(PanelSurface s,const PanelState*st){
    text(s,20,73,"Personnaliser l'accueil",&title_font,TEXT,BG);
    rounded(s,618,75,162,36,12,TEAL);ct(s,618,82,162,"Terminer",&medium_font,BG,TEAL);
    text(s,20,111,"Choisir la pièce",&small_font,DIM,BG);
    for(int i=0;i<ROOM_COUNT;i++){
        int x=20+i*192,selected=(int)st->room==i;
        uint16_t bg=selected?DARK:CARD;
        rounded(s,x,135,184,46,12,bg);
        ct(s,x,145,184,room_names[i],&medium_font,selected?TEAL:DIM,bg);
        if(selected)box(s,x+18,177,148,3,TEAL);
    }
    char n[32];unsigned selected=count_bits(st->widgets[st->room]);
    snprintf(n,sizeof n,"%u / 4 sélectionnés",selected);
    text(s,20,199,"Informations à afficher",&medium_font,TEXT,BG);
    text(s,780-width(&small_font,n),201,n,&small_font,selected==4?TEAL:DIM,BG);
    for(int i=0;i<W_COUNT;i++){
        int x=20+(i%4)*192,y=225+(i/4)*75,on=!!(st->widgets[st->room]&(1u<<i)),available=on||selected<4;
        uint16_t bg=on?DARK:CARD,c=available?(on?TEAL:TEXT):DIM;
        rounded(s,x,y,184,65,11,bg);
        icon(s,widget_icons[i],x+24,y+31,c,bg);
        text(s,x+44,y+19,widget_names[i],&small_font,c,bg);
        rounded(s,x+160,y+9,15,15,4,on?TEAL:EDGE);
        if(on){line(s,x+163,y+16,x+167,y+20,2,BG);line(s,x+167,y+20,x+172,y+12,2,BG);}
    }
    text(s,20,374,selected==4?"Retirer une information pour en ajouter une autre.":"Toucher une tuile pour l'afficher ou la masquer.",&small_font,DIM,BG);
}

int panel_draw(const PanelState*st,PanelSurface s){
    if(!st||!s.pixels||!valid_size(s.width,s.height)||s.stride<s.width||s.stride>8192)return -1;
    fill(s,0,0,s.width,s.height,BG);header(s,st);
    if(st->page==PANEL_WELCOME)welcome(s,st);
    else if(st->page==PANEL_CUSTOMIZE)customize(s,st);
    else if(st->page==PANEL_HOME){
        int fresh=st->has_snapshot&&st->connected&&st->now_ms-st->snapshot_ms<10000;
        text(s,20,72,"Votre maison",&title_font,TEXT,BG);
        const char*state=fresh?"Simulation active":st->has_snapshot?"Données non actualisées":"En attente de données";
        text(s,780-width(&small_font,state),83,state,&small_font,fresh?TEAL:WARN,BG);
        energy(s,st,fresh);
    }else if(st->page==PANEL_VOICE)voice(s,st);
    else if(st->page==PANEL_MEDIA)media(s);
    else status(s,st);
    navigation(s,st);return 0;
}
