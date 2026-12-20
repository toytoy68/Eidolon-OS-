/* Native RGB565 renderer; no UI toolkit, OS API, audio or network dependency. */
#include "panel.h"
#include <stdio.h>
#include <string.h>
#include "font_data.h"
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
static int glyph_index(const unsigned char **p){
    unsigned c=*(*p)++;
    if(c>=32&&c<=126)return (int)c-32;
    if(c==0xc3&&**p){unsigned v=*(*p)++;const unsigned char accents[]={0xa9,0xa8,0xaa,0xa0,0xa7,0x89,0xb4,0xbb,0xae,0xb9};
      for(int i=0;i<10;i++)if(v==accents[i])return 95+i;}
    return '?' - 32;
}
static int width(const Font*f,const char*t){
    int w=0;const unsigned char*p=(const unsigned char*)t;while(*p)w+=f->g[glyph_index(&p)].advance;return w;
}
static void text(PanelSurface s,int x,int y,const char*t,const Font*f,uint16_t c,uint16_t bg){
    const unsigned char*p=(const unsigned char*)t;
    while(*p){const Glyph*g=&f->g[glyph_index(&p)];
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
    else if(kind==5){rounded(s,x-11,y-6,21,12,3,c);rounded(s,x-9,y-4,17,8,2,bg);box(s,x+10,y-2,3,4,c);box(s,x-7,y-2,9,4,c);}
}
PanelRect panel_nav_rect(int w,int h,int i){return physical(w,h,(PanelRect){20+i*192,411,184,50});}
PanelRect panel_ptt_rect(int w,int h){return physical(w,h,(PanelRect){280,303,240,51});}
static int inside(PanelRect r,int x,int y){return x>=r.x&&y>=r.y&&x-r.x<r.w&&y-r.y<r.h;}
static int valid_size(int w,int h){return (w==800&&h==480)||(w==1280&&h==800);}
void panel_init(PanelState*s,int voice){memset(s,0,sizeof *s);s->voice_capable=!!voice;}
void panel_cancel(PanelState*s){s->pressing=0;s->press_deadline_ms=0;}
void panel_connect(PanelState*s,int connected){if(connected&&!s->connected)s->has_snapshot=0;s->connected=!!connected;if(!connected)panel_cancel(s);}
int panel_snapshot(PanelState*s,int solar,int house,int batt,int alerts){
    if(!s->connected || solar<0 || solar>99999 || house<0 || house>99999 || batt<0 || batt>100 || alerts<0 || alerts>99)return -1;
    s->solar_w=solar;s->house_w=house;s->battery_pct=batt;s->alerts=alerts;
    s->snapshot_ms=s->now_ms;s->has_snapshot=1;return 0;
}
void panel_tick(PanelState*s,uint64_t now){if(now<s->now_ms)return;s->now_ms=now;
    if(s->pressing&&now>=s->press_deadline_ms)panel_cancel(s);
}
void panel_pointer(PanelState*s,int w,int h,int x,int y,int down){
    if(!down){panel_cancel(s);return;} /* release anywhere ends local request */
    if(!valid_size(w,h)||x<0||y<0||x>=w||y>=h){panel_cancel(s);return;}
    if(s->pressing)return;
    for(int i=0;i<4;i++)if(inside(panel_nav_rect(w,h,i),x,y)){s->page=(PanelPage)i;panel_cancel(s);return;}
    if(s->page==PANEL_VOICE && s->connected && s->voice_capable && inside(panel_ptt_rect(w,h),x,y)){
       s->pressing=1;s->press_deadline_ms=s->now_ms>UINT64_MAX-15000?UINT64_MAX:s->now_ms+15000;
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
    const char*labels[]={"Maison","Parler","Médias","État"};
    box(s,20,395,760,1,EDGE);
    for(int i=0;i<4;i++){
      int x=20+i*192,active=i==(int)st->page;uint16_t bg=active?DARK:CARD,c=active?TEAL:DIM;
      rounded(s,x,411,184,50,12,bg);
      if(active)box(s,x+17,458,150,3,TEAL);
      icon(s,i,x+44,436,c,bg);text(s,x+65,425,labels[i],&medium_font,c,bg);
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
int panel_draw(const PanelState*st,PanelSurface s){
    if(!st||!s.pixels||!valid_size(s.width,s.height)||s.stride<s.width||s.stride>8192)return -1;
    fill(s,0,0,s.width,s.height,BG);header(s,st);
    if(st->page==PANEL_HOME){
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
