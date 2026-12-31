/* Native RGB565 renderer; no UI toolkit, OS API, audio or network dependency. */
#include "panel.h"
#include <stdio.h>
#include <string.h>
#include "font_data.h"
#include "glyph_lookup.h"
#include "pug_sprite.h"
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
/* Logical canvas 800x480; native Archos pixels, independent x/y scaling on larger panels. */
static int compact(int w){return w==800;}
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
PanelRect panel_edit_rect(int w,int h){return physical(w,h,(PanelRect){618,75,162,compact(w)?40:36});}
PanelRect panel_screen_settings_rect(int w,int h){return physical(w,h,(PanelRect){542,compact(w)?367:365,238,compact(w)?40:29});}
PanelRect panel_screen_back_rect(int w,int h){return physical(w,h,(PanelRect){618,75,162,compact(w)?40:36});}
PanelRect panel_screen_always_rect(int w,int h){return physical(w,h,(PanelRect){390,compact(w)?367:365,200,compact(w)?40:29});}
PanelRect panel_screen_save_rect(int w,int h){return physical(w,h,(PanelRect){600,compact(w)?367:365,180,compact(w)?40:29});}
PanelRect panel_screen_adjust_rect(int w,int h,int control,int increment){
    if(control<0||control>=SCREEN_CONTROL_COUNT||(increment!=0&&increment!=1))return (PanelRect){0,0,0,0};
    int x=control<2?20:410,y=control%2?282:194;
    return physical(w,h,(PanelRect){x+(increment?310:12),y+34,48,40});
}
PanelRect panel_pet_toggle_rect(int w,int h){return physical(w,h,(PanelRect){394,75,206,compact(w)?40:36});}
PanelRect panel_room_rect(int w,int h,int i){
    if(i<0||i>=ROOM_COUNT)return (PanelRect){0,0,0,0};
    return physical(w,h,(PanelRect){20+i*192,135,184,46});
}
PanelRect panel_widget_rect(int w,int h,int i){
    if(i<0||i>=W_COUNT)return (PanelRect){0,0,0,0};
    return physical(w,h,(PanelRect){20+(i%4)*192,225+(i/4)*75,184,65});
}
PanelRect panel_ptt_rect(int w,int h){return physical(w,h,(PanelRect){280,303,240,51});}
PanelRect panel_visual_rect(int w,int h){return physical(w,h,(PanelRect){483,174,281,149});}
PanelRect panel_visual_back_rect(int w,int h){return physical(w,h,(PanelRect){625,75,155,40});}
PanelRect panel_chat_rect(int w,int h){return physical(w,h,(PanelRect){374,compact(w)?14:19,94,compact(w)?42:32});}
PanelRect panel_local_battery_rect(int w,int h){return physical(w,h,(PanelRect){662,19,118,32});}
PanelRect panel_chat_send_rect(int w,int h,int keyboard){return physical(w,h,(PanelRect){660,keyboard?165:345,120,45});}
PanelRect panel_chat_keyboard_rect(int w,int h,int keyboard){return physical(w,h,(PanelRect){550,keyboard?165:345,104,45});}
PanelRect panel_chat_key_rect(int w,int h,int i){
    if(i<0||i>=34)return (PanelRect){0,0,0,0};
    if(i<30)return physical(w,h,(PanelRect){20+(i%10)*77,217+(i/10)*43,67,compact(w)?40:37});
    static const PanelRect keys[]={{20,346,110,43},{136,346,120,43},{262,346,382,43},{650,346,130,43}};
    return physical(w,h,keys[i-30]);
}
static const char*chat_key(int layer,int i){
    static const char *lower[]={"a","z","e","r","t","y","u","i","o","p","q","s","d","f","g","h","j","k","l","m","w","x","c","v","b","n",",",".","?","'"};
    static const char *upper[]={"A","Z","E","R","T","Y","U","I","O","P","Q","S","D","F","G","H","J","K","L","M","W","X","C","V","B","N","!","-",":","/"};
    static const char *extra[]={"1","2","3","4","5","6","7","8","9","0","é","è","ê","à","â","ç","ù","û","ô","î","ë","ï","ö","ü","œ","@","(",")","+","%"};
    return layer==2?extra[i]:layer==1?upper[i]:lower[i];
}
/* Strict UTF-8 scalar validator; LF allowed in replies, no C0/C1, DEL, NUL or
 * bidi controls. Unknown printable scalars render as a single fallback. */
int panel_chat_text_valid(const uint8_t*p,size_t n){
    if(!p||!n)return 0;
    for(size_t i=0;i<n;){
        unsigned c=p[i++],v=c,k=0,min=0;
        if(c<0x80){if(c<32&&c!=10)return 0;if(c==127)return 0;continue;}
        if(c>=0xc2&&c<=0xdf){k=1;v=c&31;min=0x80;}
        else if(c>=0xe0&&c<=0xef){k=2;v=c&15;min=0x800;}
        else if(c>=0xf0&&c<=0xf4){k=3;v=c&7;min=0x10000;}
        else return 0;
        if(k>n-i)return 0;
        while(k--){c=p[i++];if((c&0xc0)!=0x80)return 0;v=(v<<6)|(c&63);}
        if(v<min||v>0x10ffff||(v>=0xd800&&v<=0xdfff)||(v>=0x80&&v<=0x9f)||
           v==0x061c||v==0x200e||v==0x200f||(v>=0x202a&&v<=0x202e)||(v>=0x2066&&v<=0x2069))return 0;
    }
    return 1;
}
int panel_chat_edit(PanelState*s,const char*t){
    if(!s||!t||s->chat_phase==CHAT_BUSY)return -1;
    size_t n=strlen(t);
    if(n>PANEL_CHAT_PROMPT-s->chat_draft_len||!panel_chat_text_valid((const uint8_t*)t,n))return -1;
    memcpy(s->chat_draft+s->chat_draft_len,t,n+1);s->chat_draft_len+=n;return 0;
}
void panel_chat_backspace(PanelState*s){
    if(s->chat_phase==CHAT_BUSY||!s->chat_draft_len)return;
    size_t n=s->chat_draft_len-1;
    while(n&&((unsigned char)s->chat_draft[n]&0xc0)==0x80)n--;
    s->chat_draft[n]=0;s->chat_draft_len=n;
}
int panel_chat_submit(PanelState*s){
    if(!s||s->page!=PANEL_CHAT||!s->connected||!s->chat_capable||s->pressing||s->chat_phase==CHAT_BUSY||!s->chat_draft_len)return -1;
    size_t i=0;while(i<s->chat_draft_len&&(s->chat_draft[i]==' '||s->chat_draft[i]==10))i++;
    if(i==s->chat_draft_len)return -1;
    memcpy(s->chat_question,s->chat_draft,s->chat_draft_len+1);s->chat_question_len=s->chat_draft_len;
    s->chat_draft[0]=s->chat_answer[0]=0;s->chat_draft_len=s->chat_answer_len=0;
    s->chat_phase=CHAT_BUSY;s->chat_visual=0;s->image_loading=0;s->image_received=0;s->chat_cancel=0;s->chat_scroll=0;s->chat_keyboard=0;return 0;
}
int panel_chat_append(PanelState*s,const uint8_t*p,size_t n){
    if(!s||s->chat_phase!=CHAT_BUSY||n>PANEL_CHAT_REPLY-s->chat_answer_len||!panel_chat_text_valid(p,n))return -1;
    memcpy(s->chat_answer+s->chat_answer_len,p,n);s->chat_answer_len+=n;s->chat_answer[s->chat_answer_len]=0;
    return 0;
}
int panel_chat_visual(PanelState*s,int solar,int house){
    if(s->chat_phase!=CHAT_BUSY||s->chat_visual||s->image_loading||solar<0||solar>99999||house<0||house>99999)return -1;
    s->chat_visual=1;s->chat_solar=solar;s->chat_house=house;return 0;
}
int panel_visual_attach(PanelState*s,uint16_t*p,size_t capacity){
    if(!s||s->connected||s->chat_phase==CHAT_BUSY||(p==NULL)!=(capacity==0)||
       (p&&(capacity<PANEL_IMAGE_PIXELS)))return -1;
    s->image_pixels=p;s->image_capacity=capacity;s->image_loading=0;s->image_received=0;
    s->chat_visual=0;return 0;
}
int panel_chat_graph(PanelState*s,unsigned style,unsigned unit,unsigned count,unsigned start,unsigned step,const int*v){
    if(!s||!s->image_pixels||s->chat_phase!=CHAT_BUSY||s->chat_visual||s->image_loading||!v||
       style<1||style>2||unit<1||unit>3||count<2||count>PANEL_GRAPH_POINTS||start>23||step<1||step>23||
       (count-1)*step>23-start)return -1;
    for(unsigned i=0;i<count;i++){
        int lo=unit==2?-500:0,hi=unit==1?30000:unit==2?800:100;
        if(v[i]<lo||v[i]>hi)return -1;
    }
    s->graph_style=style;s->graph_unit=unit;s->graph_count=count;s->graph_start=start;s->graph_step=step;
    memcpy(s->graph_values,v,count*sizeof *v);s->chat_visual=2;return 0;
}
/* IEEE CRC-32 over canonical big-endian RGB565 octets. TLS authenticates;
 * this detects incomplete/corrupted raster assembly, not sender identity. */
static uint32_t crc_octet(uint32_t c,uint8_t v){
    c^=v;for(unsigned i=0;i<8;i++)c=(c>>1)^((0u-(c&1u))&UINT32_C(0xedb88320));return c;
}
int panel_chat_image_begin(PanelState*s,unsigned w,unsigned h,unsigned encoding,uint32_t crc){
    if(!s||!s->image_pixels||s->chat_phase!=CHAT_BUSY||s->chat_visual||s->image_loading||
       !w||!h||w>PANEL_IMAGE_WIDTH||h>PANEL_IMAGE_HEIGHT||
       (size_t)w*h>s->image_capacity||(encoding!=PANEL_IMG_RAW&&encoding!=PANEL_IMG_RLE))return -1;
    s->image_width=w;s->image_height=h;s->image_encoding=encoding;s->image_expected_crc=crc;
    s->image_crc=UINT32_MAX;s->image_received=0;s->image_loading=1;return 0;
}
int panel_chat_image_chunk(PanelState*s,uint32_t offset,const uint8_t*p,size_t n){
    if(!s||s->chat_phase!=CHAT_BUSY||!s->image_loading||!p||!n||n>43||offset!=s->image_received)return -1;
    size_t stride=s->image_encoding==PANEL_IMG_RAW?2:3,total=(size_t)s->image_width*s->image_height,more=0;
    if(n%stride||offset>=total)return -1;
    /* First validate the WHOLE chunk, then commit its pixels. */
    for(size_t i=0;i<n;i+=stride){
        unsigned run=stride==2?1:p[i];
        if(!run||run>total-offset-more)return -1;
        more+=run;
    }
    for(size_t i=0;i<n;i+=stride){
        unsigned run=stride==2?1:p[i];size_t j=i+stride-2;
        uint16_t v=(uint16_t)((uint16_t)p[j]<<8|p[j+1]);
        while(run--){
            s->image_pixels[s->image_received++]=v;
            s->image_crc=crc_octet(crc_octet(s->image_crc,p[j]),p[j+1]);
        }
    }
    return 0;
}
int panel_chat_image_end(PanelState*s){
    if(!s||s->chat_phase!=CHAT_BUSY||!s->image_loading||s->image_received!=(size_t)s->image_width*s->image_height||
       (s->image_crc^UINT32_MAX)!=s->image_expected_crc)return -1;
    s->image_loading=0;s->chat_visual=3;return 0;
}
void panel_chat_finish(PanelState*s){if(s->chat_phase==CHAT_BUSY&&!s->image_loading){s->chat_phase=CHAT_DONE;s->chat_cancel=0;s->image_loading=0;}}
static unsigned chat_scroll_limit(const char*t);
static PanelRect slot_logical(int w,int i){
    return (PanelRect){352+(i%2)*218,119+(i/2)*(compact(w)?125:133),210,compact(w)?117:125};
}
static PanelRect slot_rect(int w,int h,int i){return physical(w,h,slot_logical(w,i));}
static int inside(PanelRect r,int x,int y){return x>=r.x&&y>=r.y&&x-r.x<r.w&&y-r.y<r.h;}
static int valid_size(int w,int h){return (w==800&&h==480)||(w==1280&&h==800);}
static unsigned count_bits(unsigned m){unsigned n=0;while(m){n+=m&1u;m>>=1;}return n;}
static int pet_enabled(const PanelState*s){
    return (unsigned)s->room<ROOM_COUNT && (s->pet_rooms&(1u<<s->room));
}
typedef struct {int x,y,pose,mirror;} PetPose;
/* Dedicated blank rails: bottom of welcome (below cards, above navigation),
 * header gap elsewhere. No overlay on keyboard, PTT, full visuals or settings.
 * Phase uses monotonic time only; deterministic and no heap, timers or RNG. */
static PetPose pet_pose(const PanelState*s,int w){
    PetPose p={0,0,-1,0};
    if(!pet_enabled(s))return p;
    if(s->page==PANEL_CHAT){
        if(!s->chat_keyboard&&s->chat_phase==CHAT_BUSY)
            p=(PetPose){300,compact(w)?8:14,(s->now_ms/400)%2?PUG_THINK:PUG_SIT,0};
        return p;
    }
    if(s->page!=PANEL_WELCOME&&s->page!=PANEL_HOME&&s->page!=PANEL_MEDIA&&s->page!=PANEL_STATUS)return p;
    int left=s->page==PANEL_WELCOME?20:205;
    int y=s->page==PANEL_WELCOME?(compact(w)?364:380):(compact(w)?8:14);
    unsigned travel=s->page==PANEL_WELCOME?(compact(w)?116:120):(compact(w)?17:21); /* 6 logical pixels/200 ms */
    uint64_t remaining=s->now_ms<s->pet_greet_until?s->pet_greet_until-s->now_ms:0;
    uint64_t paused=s->pet_pause_ms>=remaining?s->pet_pause_ms-remaining:0;
    uint64_t motion=s->now_ms>=paused?s->now_ms-paused:0;
    unsigned f=(unsigned)((motion/200)%(travel*2+36));
    p.y=y;p.x=left;
    if(f<travel){p.x+=(int)f*6;p.pose=f%2?PUG_WALK_A:PUG_WALK_B;}
    else if(f<travel+12){p.x+=(int)travel*6;p.pose=PUG_SIT;}
    else if(f<travel*2+12){
        unsigned n=f-travel-12;p.x+=(int)(travel-n)*6;p.mirror=1;
        p.pose=f%2?PUG_WALK_A:PUG_WALK_B;
    }else{p.pose=PUG_NAP;}
    if(s->now_ms<s->pet_alert_until){
        p.pose=(s->now_ms/400)%2?PUG_ALERT:PUG_SIT;
    }
    if(s->now_ms<s->pet_greet_until&&s->pet_greet_page==s->page&&
       s->pet_greet_x>=left&&s->pet_greet_x<=left+(int)travel*6){
        p.x=s->pet_greet_x;p.mirror=!!s->pet_greet_mirror;
        p.pose=(s->now_ms/200)%2?PUG_GREET:PUG_SIT;
    }
    return p;
}
PanelRect panel_pet_rect(const PanelState*s,int w,int h){
    if(!s||!valid_size(w,h))return (PanelRect){0,0,0,0};
    PetPose p=pet_pose(s,w);
    if(p.pose<0)return (PanelRect){0,0,0,0};
    return physical(w,h,(PanelRect){p.x,p.y,compact(w)?PUG_W*3/2:PUG_W,compact(w)?PUG_H*3/2:PUG_H});
}
static uint64_t pet_deadline(uint64_t now,unsigned duration){
    return now>UINT64_MAX-duration?UINT64_MAX:now+duration;
}
static void pet_cancel_greet(PanelState*s){
    uint64_t remaining=s->now_ms<s->pet_greet_until?s->pet_greet_until-s->now_ms:0;
    if(s->pet_pause_ms>=remaining)s->pet_pause_ms-=remaining;
    s->pet_greet_until=0;
}
int panel_prefs_can_save(const PanelState*s){
    if(!s)return 0;
    switch(s->prefs_status){
    case PREFS_PENDING:case PREFS_SAVING:case PREFS_QUOTA:case PREFS_SAVED:
    case PREFS_ERROR:case PREFS_INVALID:return 1;
    default:return 0;
    }
}
const char *panel_prefs_status_text(PanelPrefsStatus status){
    switch(status){
    case PREFS_RAM:return "En mémoire seulement";
    case PREFS_PENDING:return "Modifications à enregistrer";
    case PREFS_SAVED:return "Préférences enregistrées";
    case PREFS_SAVING:return "Sauvegarde en cours";
    case PREFS_QUOTA:return "En attente (quota atteint)";
    case PREFS_VERSION:return "Version incompatible";
    case PREFS_CORRUPT:return "Fichier abîmé, conservé";
    case PREFS_UNSAFE:return "Stockage non sûr";
    case PREFS_UNCERTAIN:return "Écriture non confirmée";
    case PREFS_STALE:return "Fichier modifié ailleurs";
    case PREFS_UNAVAILABLE:return "Sauvegarde indisponible";
    case PREFS_INVALID:return "Préférences refusées";
    default:return "Sauvegarde non confirmée";
    }
}
static uint16_t prefs_color(PanelPrefsStatus status){
    switch(status){
    case PREFS_SAVED:return TEAL;
    case PREFS_PENDING:case PREFS_RAM:case PREFS_SAVING:return DIM;
    default:return WARN;
    }
}
static void prefs_changed(PanelState*s){
    s->prefs_dirty=1;
    if(panel_prefs_can_save(s))s->prefs_status=PREFS_PENDING;
}
void panel_request_prefs_save(PanelState*s){
    if(panel_prefs_can_save(s))s->prefs_save_requested=1;
}
int panel_screen_prefs_valid(PanelPowerPrefs p){
    return p.active_pct>=1&&p.active_pct<=100&&p.dim_pct>=1&&p.dim_pct<=p.active_pct&&
           p.dim_ms<=86400000u&&p.off_ms<=86400000u&&
           (!p.dim_ms||!p.off_ms||p.dim_ms<p.off_ms);
}
int panel_set_screen(PanelState*s,int room,PanelPowerPrefs p){
    if(!s||room<0||room>=ROOM_COUNT||!panel_screen_prefs_valid(p))return -1;
    PanelPowerPrefs a=s->screen[room];
    if(a.active_pct!=p.active_pct||a.dim_pct!=p.dim_pct||a.dim_ms!=p.dim_ms||a.off_ms!=p.off_ms){
        s->screen[room]=p;prefs_changed(s);
    }
    return 0;
}
int panel_set_pet(PanelState*s,int room,int enabled){
    if(!s||room<0||room>=ROOM_COUNT||(enabled!=0&&enabled!=1))return -1;
    unsigned before=s->pet_rooms;
    if(enabled)s->pet_rooms|=1u<<room;
    else s->pet_rooms&=~(1u<<room);
    if(s->pet_rooms!=before)prefs_changed(s);
    if(room==(int)s->room)pet_cancel_greet(s);
    return 0;
}
int panel_set_room(PanelState*s,int room){
    if(!s||room<0||room>=ROOM_COUNT)return -1;
    if((int)s->room!=room){pet_cancel_greet(s);prefs_changed(s);}
    s->room=(PanelRoom)room;return 0;
}
int panel_set_widgets(PanelState*s,int room,unsigned mask){
    if(!s||room<0||room>=ROOM_COUNT||mask>>W_COUNT||count_bits(mask)>4)return -1;
    if(s->widgets[room]!=mask){s->widgets[room]=mask;prefs_changed(s);}return 0;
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
int panel_set_local_battery(PanelState*s,PanelLocalBattery sample){
    if(!s)return -1;
    if(sample.percent< -1||sample.percent>100||(unsigned)sample.charge>PANEL_CHARGE_NOT_CHARGING){
        s->local_battery=(PanelLocalBattery){-1,PANEL_CHARGE_UNKNOWN};return -1;
    }
    if(sample.percent<0)sample.charge=PANEL_CHARGE_UNKNOWN;
    s->local_battery=sample;s->local_battery_ms=s->now_ms;return 0;
}
PanelLocalBattery panel_local_battery(const PanelState*s){
    if(!s||s->local_battery.percent<0||s->local_battery.percent>100||
       (unsigned)s->local_battery.charge>PANEL_CHARGE_NOT_CHARGING||
       s->now_ms<s->local_battery_ms||s->now_ms-s->local_battery_ms>=PANEL_BATTERY_MAX_AGE_MS)
        return (PanelLocalBattery){-1,PANEL_CHARGE_UNKNOWN};
    return s->local_battery;
}
void panel_init(PanelState*s,int voice){
    memset(s,0,sizeof *s);s->voice_capable=!!voice;s->page=PANEL_WELCOME;
    s->local_battery=(PanelLocalBattery){-1,PANEL_CHARGE_UNKNOWN};
    s->pet_rooms=1u<<ROOM_SALON;
    s->screen[ROOM_SALON]=(PanelPowerPrefs){70,25,120000,600000};
    s->screen[ROOM_CUISINE]=(PanelPowerPrefs){75,30,120000,600000};
    s->screen[ROOM_CHAMBRE]=(PanelPowerPrefs){30,8,45000,120000};
    s->screen[ROOM_BUREAU]=(PanelPowerPrefs){65,20,180000,900000};
    s->widgets[ROOM_SALON]=(1u<<W_SOLAR)|(1u<<W_HOUSE)|(1u<<W_TEMP)|(1u<<W_MEDIA);
    s->widgets[ROOM_CUISINE]=(1u<<W_TEMP)|(1u<<W_HUMIDITY)|(1u<<W_REMINDERS)|(1u<<W_SOLAR);
    s->widgets[ROOM_CHAMBRE]=(1u<<W_TEMP)|(1u<<W_HUMIDITY)|(1u<<W_REMINDERS);
    s->widgets[ROOM_BUREAU]=(1u<<W_HOUSE)|(1u<<W_BATTERY)|(1u<<W_ALERTS)|(1u<<W_TEMP);
}
void panel_cancel(PanelState*s){s->pressing=0;s->press_deadline_ms=0;}
static void tap_clear(PanelState*s){s->tap_action=0;s->chat_send_armed=0;}
void panel_connect(PanelState*s,int connected){if(connected&&!s->connected){s->has_snapshot=0;memset(s->room_has,0,sizeof s->room_has);}s->connected=!!connected;if(!connected){panel_cancel(s);s->chat_send_armed=0;
    if(s->chat_phase==CHAT_BUSY)s->chat_phase=s->chat_cancel?CHAT_STOPPED:CHAT_FAILED;
    s->chat_cancel=0;s->image_loading=0;}}
int panel_snapshot(PanelState*s,int solar,int house,int batt,int alerts){
    if(!s->connected || solar<0 || solar>99999 || house<0 || house>99999 || batt<0 || batt>100 || alerts<0 || alerts>99)return -1;
    if(alerts>0&&(!s->has_snapshot||alerts>s->alerts))
        s->pet_alert_until=pet_deadline(s->now_ms,3000);
    s->solar_w=solar;s->house_w=house;s->battery_pct=batt;s->alerts=alerts;
    s->snapshot_ms=s->now_ms;s->has_snapshot=1;return 0;
}
void panel_tick(PanelState*s,uint64_t now){
    if(now<s->now_ms){tap_clear(s);panel_cancel(s);return;}s->now_ms=now;
    if(s->pressing&&now>=s->press_deadline_ms)panel_cancel(s);
}
static uint64_t delay_order(uint32_t value){return value?value:UINT64_MAX;}
static void screen_adjust(PanelState*s,int control,int plus){
    if((unsigned)s->room>=ROOM_COUNT)return;
    PanelPowerPrefs p=s->screen[s->room];
    if(control==SCREEN_ACTIVE_LEVEL||control==SCREEN_DIM_LEVEL){
        unsigned *v=control==SCREEN_ACTIVE_LEVEL?&p.active_pct:&p.dim_pct;
        unsigned limit=control==SCREEN_ACTIVE_LEVEL?100:p.active_pct;
        if(plus)*v=*v+5>limit?limit:*v+5;
        else *v=*v>5?*v-5:1;
        if(p.dim_pct>p.active_pct)p.dim_pct=p.active_pct;
        (void)panel_set_screen(s,s->room,p);return;
    }
    static const uint32_t choices[]={15000,30000,45000,60000,120000,180000,300000,600000,900000,1800000,3600000,7200000,86400000,0};
    uint32_t cur=control==SCREEN_DIM_DELAY?p.dim_ms:p.off_ms;
    uint64_t order=delay_order(cur),best=plus?UINT64_MAX:0;
    int found=0;PanelPowerPrefs result=p;
    for(unsigned i=0;i<sizeof choices/sizeof *choices;i++){
        uint64_t v=delay_order(choices[i]);PanelPowerPrefs candidate=p;
        if(control==SCREEN_DIM_DELAY)candidate.dim_ms=choices[i];else candidate.off_ms=choices[i];
        if(!panel_screen_prefs_valid(candidate))continue;
        if((plus&&v>order&&(!found||v<best))||(!plus&&v<order&&(!found||v>best))){
            result=candidate;best=v;found=1;
        }
    }
    if(found)(void)panel_set_screen(s,s->room,result);
}
static int settings_page(PanelPage page){return page==PANEL_CUSTOMIZE||page==PANEL_SCREEN_SETTINGS;}
typedef enum {
    TAP_NONE, TAP_PET, TAP_CHAT, TAP_VISUAL_BACK, TAP_SEND, TAP_STOP,
    TAP_KEYBOARD, TAP_DRAFT, TAP_VISUAL, TAP_SCROLL, TAP_KEY,
    TAP_EDIT, TAP_ADD_WIDGET, TAP_SCREEN_BACK, TAP_ROOM, TAP_SCREEN_ADJUST,
    TAP_ALWAYS, TAP_SAVE, TAP_SCREEN_SETTINGS, TAP_PET_TOGGLE, TAP_WIDGET, TAP_NAV
} TapAction;
typedef struct { TapAction action; int arg; PanelRect rect; } TapHit;
static TapHit tap_hit(const PanelState*s,int w,int h,int x,int y){
    /* Preserve hit priority. In particular a disabled send button consumes
     * the hit; it must not fall through to a different control. */
#define HIT(R,A,N) do { PanelRect r_=(R); if(inside(r_,x,y))return (TapHit){(A),(N),r_}; } while(0)
    if(s->page!=PANEL_CHAT)HIT(panel_pet_rect(s,w,h),TAP_PET,0);
    HIT(panel_chat_rect(w,h),TAP_CHAT,0);
    if(s->page==PANEL_VISUAL)HIT(panel_visual_back_rect(w,h),TAP_VISUAL_BACK,0);
    if(s->page==PANEL_CHAT){
        HIT(panel_chat_send_rect(w,h,s->chat_keyboard),s->chat_phase==CHAT_BUSY?TAP_STOP:
            s->connected&&s->chat_capable&&s->chat_draft_len?TAP_SEND:TAP_NONE,0);
        HIT(panel_chat_keyboard_rect(w,h,s->chat_keyboard),TAP_KEYBOARD,0);
        HIT((physical(w,h,(PanelRect){20,s->chat_keyboard?165:345,524,45})),TAP_DRAFT,0);
        if(!s->chat_keyboard){
            if(s->chat_visual)HIT(panel_visual_rect(w,h),TAP_VISUAL,0);
            HIT((physical(w,h,(PanelRect){416,178,55,34})),TAP_SCROLL,1);
            HIT((physical(w,h,(PanelRect){416,217,55,34})),TAP_SCROLL,-1);
        }else for(int i=0;i<34;i++)HIT(panel_chat_key_rect(w,h,i),TAP_KEY,i);
    }
    if(s->page==PANEL_WELCOME||s->page==PANEL_CUSTOMIZE)HIT(panel_edit_rect(w,h),TAP_EDIT,0);
    if(s->page==PANEL_WELCOME){
        unsigned n=count_bits(s->widgets[s->room]);
        if(n>0&&n<4)HIT(slot_rect(w,h,(int)n),TAP_ADD_WIDGET,(int)n);
    }
    if(s->page==PANEL_SCREEN_SETTINGS){
        HIT(panel_screen_back_rect(w,h),TAP_SCREEN_BACK,0);
        for(int i=0;i<ROOM_COUNT;i++)HIT(panel_room_rect(w,h,i),TAP_ROOM,i);
        for(int i=0;i<SCREEN_CONTROL_COUNT;i++)for(int plus=0;plus<=1;plus++)
            HIT(panel_screen_adjust_rect(w,h,i,plus),TAP_SCREEN_ADJUST,2*i+plus);
        HIT(panel_screen_always_rect(w,h),TAP_ALWAYS,0);
        HIT(panel_screen_save_rect(w,h),TAP_SAVE,0);
    }
    if(s->page==PANEL_CUSTOMIZE){
        HIT(panel_screen_settings_rect(w,h),TAP_SCREEN_SETTINGS,0);
        HIT(panel_pet_toggle_rect(w,h),TAP_PET_TOGGLE,0);
        for(int i=0;i<ROOM_COUNT;i++)HIT(panel_room_rect(w,h,i),TAP_ROOM,i);
        for(int i=0;i<W_COUNT;i++)HIT(panel_widget_rect(w,h,i),TAP_WIDGET,i);
    }
    for(int i=0;i<5;i++)HIT(panel_nav_rect(w,h,i),TAP_NAV,i);
#undef HIT
    return (TapHit){TAP_NONE,0,{0,0,0,0}};
}
static int tap_same_context(const PanelState*s,int w,int h){
    return s->tap_width==w&&s->tap_height==h&&s->tap_page==s->page&&s->tap_room==s->room&&
        (s->page!=PANEL_CHAT||(s->tap_keyboard==s->chat_keyboard&&s->tap_layer==s->chat_layer));
}
static void tap_commit(PanelState*s,TapAction action,int arg,int w,int chat_armed){
    switch(action){
    case TAP_PET:{
        PetPose p=pet_pose(s,w);
        if(p.pose<0||s->page==PANEL_CHAT)return;
        /* The target is captured at DOWN; greet at its current position so
         * a sprite moving during a tap never jumps backwards. */
        if(s->now_ms<s->pet_greet_until&&s->pet_greet_page==s->page)return;
        pet_cancel_greet(s);
        s->pet_greet_until=pet_deadline(s->now_ms,2000);
        s->pet_pause_ms=pet_deadline(s->pet_pause_ms,(unsigned)(s->pet_greet_until-s->now_ms));
        s->pet_greet_x=p.x;s->pet_greet_mirror=p.mirror;s->pet_greet_page=s->page;
        break;
    }
    case TAP_CHAT:
        if(settings_page(s->page)&&s->prefs_dirty)panel_request_prefs_save(s);
        s->page=PANEL_CHAT;break;
    case TAP_VISUAL_BACK:s->page=PANEL_CHAT;break;
    case TAP_SEND:if(chat_armed&&s->chat_phase!=CHAT_BUSY)(void)panel_chat_submit(s);break;
    case TAP_STOP:if(chat_armed&&s->chat_phase==CHAT_BUSY)s->chat_cancel=1;break;
    case TAP_KEYBOARD:s->chat_keyboard=!s->chat_keyboard;break;
    case TAP_DRAFT:s->chat_keyboard=1;break;
    case TAP_VISUAL:if(s->chat_visual)s->page=PANEL_VISUAL;break;
    case TAP_SCROLL:
        if(arg>0){if(s->chat_scroll<chat_scroll_limit(s->chat_answer))s->chat_scroll++;}
        else if(s->chat_scroll)s->chat_scroll--;
        break;
    case TAP_KEY:
        if(arg<30)(void)panel_chat_edit(s,chat_key(s->chat_layer,arg));
        else if(arg==30)s->chat_layer=s->chat_layer==1?0:1;
        else if(arg==31)s->chat_layer=s->chat_layer==2?0:2;
        else if(arg==32)(void)panel_chat_edit(s," ");
        else panel_chat_backspace(s);
        break;
    case TAP_EDIT:
        if(s->page==PANEL_CUSTOMIZE)panel_request_prefs_save(s);
        s->page=s->page==PANEL_WELCOME?PANEL_CUSTOMIZE:PANEL_WELCOME;break;
    case TAP_ADD_WIDGET:
        if(count_bits(s->widgets[s->room])==(unsigned)arg)s->page=PANEL_CUSTOMIZE;
        break;
    case TAP_SCREEN_BACK:s->page=PANEL_CUSTOMIZE;break;
    case TAP_ROOM:(void)panel_set_room(s,arg);break;
    case TAP_SCREEN_ADJUST:screen_adjust(s,arg/2,arg%2);break;
    case TAP_ALWAYS:{
        PanelPowerPrefs p=s->screen[s->room];p.dim_ms=p.off_ms=0;
        (void)panel_set_screen(s,s->room,p);break;
    }
    case TAP_SAVE:panel_request_prefs_save(s);break;
    case TAP_SCREEN_SETTINGS:s->page=PANEL_SCREEN_SETTINGS;break;
    case TAP_PET_TOGGLE:(void)panel_set_pet(s,s->room,!pet_enabled(s));break;
    case TAP_WIDGET:(void)panel_set_widgets(s,s->room,s->widgets[s->room]^(1u<<arg));break;
    case TAP_NAV:
        if(settings_page(s->page)&&s->prefs_dirty)panel_request_prefs_save(s);
        s->page=(PanelPage)arg;break;
    case TAP_NONE:break;
    }
}
void panel_pointer(PanelState*s,int w,int h,int x,int y,PanelPointerEvent event,uint64_t now_ms){
    /* Time must be the current monotonic time at dispatch. A stale/invalid
     * event is fail-closed and cannot masquerade as a physical release. */
    if(now_ms<s->now_ms){s->pointer_down=1;tap_clear(s);panel_cancel(s);return;}
    panel_tick(s,now_ms);
    if(event==PANEL_UP){
        TapAction action=s->pointer_down&&tap_same_context(s,w,h)?(TapAction)s->tap_action:TAP_NONE;
        int arg=s->tap_arg,chat_armed=s->chat_send_armed;
        s->pointer_down=0;tap_clear(s);panel_cancel(s);
        tap_commit(s,action,arg,w,chat_armed);return;
    }
    if(event==PANEL_CANCEL){s->pointer_down=1;tap_clear(s);panel_cancel(s);return;}
    int valid=valid_size(w,h)&&x>=0&&y>=0&&x<w&&y<h&&(unsigned)s->room<ROOM_COUNT;
    if(event==PANEL_MOVE){
        /* No rearming on MOVE, including re-entry after leaving a target. */
        s->pointer_down=1;
        if(!valid||!inside(panel_ptt_rect(w,h),x,y))panel_cancel(s);
        if(!valid||!tap_same_context(s,w,h)||!inside(s->tap_rect,x,y))tap_clear(s);
        return;
    }
    if(event!=PANEL_DOWN||s->pointer_down){s->pointer_down=1;tap_clear(s);panel_cancel(s);return;}
    s->pointer_down=1;tap_clear(s); /* latch even outside screen */
    if(!valid){panel_cancel(s);return;}
    TapHit hit=tap_hit(s,w,h,x,y);
    if(hit.action!=TAP_NONE){
        s->tap_action=hit.action;s->tap_arg=hit.arg;s->tap_rect=hit.rect;
        s->tap_page=s->page;s->tap_room=s->room;s->tap_width=w;s->tap_height=h;
        s->tap_keyboard=s->chat_keyboard;s->tap_layer=s->chat_layer;
        s->chat_send_armed=hit.action==TAP_SEND||hit.action==TAP_STOP;
        return;
    }
    /* PTT is deliberately the only action accepting immediate DOWN. */
    if(s->page==PANEL_VOICE && s->chat_phase!=CHAT_BUSY && s->connected && s->voice_capable && inside(panel_ptt_rect(w,h),x,y)&&now_ms<=UINT64_MAX-15000&&s->ptt_generation<UINT64_MAX){
       ++s->ptt_generation;s->pressing=1;s->press_deadline_ms=now_ms+15000;
    }
}
static void local_battery_header(PanelSurface s,const PanelState*st){
    PanelLocalBattery b=panel_local_battery(st);
    uint16_t color=b.percent<0?DIM:b.charge==PANEL_CHARGE_CHARGING||b.charge==PANEL_CHARGE_FULL?TEAL:b.percent<=15?WARN:TEXT;
    char pct[16];
    if(b.percent<0)strcpy(pct,"--%");else snprintf(pct,sizeof pct,"%d%%",b.percent);
    rounded(s,662,19,118,32,12,CARD);
    /* Body outline + fill level. Dedicated status glyph, no fake charge. */
    rounded(s,673,27,24,16,3,color);rounded(s,675,29,20,12,2,CARD);
    box(s,697,32,3,6,color);
    if(b.percent>0)box(s,676,30,(18*b.percent+99)/100,10,color);
    ct(s,704,24,44,pct,&medium_font,color,CARD);
    if(b.charge==PANEL_CHARGE_CHARGING){
        line(s,759,25,753,35,3,TEAL);line(s,753,35,762,34,2,TEAL);line(s,762,34,755,45,3,TEAL);
    }else if(b.charge==PANEL_CHARGE_FULL){
        line(s,753,35,757,40,2,TEAL);line(s,757,40,766,29,2,TEAL);
    }else if(b.charge==PANEL_CHARGE_NOT_CHARGING){
        box(s,754,29,3,13,DIM);box(s,761,29,3,13,DIM);
    }else if(b.charge==PANEL_CHARGE_UNKNOWN){
        ct(s,750,25,24,"?",&small_font,DIM,CARD);
    }
}
static void header(PanelSurface s,const PanelState*st){
    disc(s,35,34,16,DARK);ring(s,35,34,11,2,TEAL,DARK);disc(s,35,34,4,TEAL);
    disc(s,42,26,3,TEXT);
    text(s,58,14,"Eidolon",&title_font,TEXT,BG);
    text(s,60,44,"Satellite",&small_font,DIM,BG);
    uint16_t chat_bg=(st->page==PANEL_CHAT||st->page==PANEL_VISUAL)?DARK:CARD2;
    rounded(s,374,compact(s.width)?14:19,94,compact(s.width)?42:32,12,chat_bg);
    rounded(s,384,27,19,13,3,TEAL);box(s,388,31,11,2,chat_bg);box(s,388,35,7,2,chat_bg);
    text(s,412,24,"Chat",&medium_font,TEAL,chat_bg);
    rounded(s,478,19,174,32,16,CARD);
    disc(s,490,35,4,st->connected?TEAL:WARN);
    text(s,501,25,st->connected?"Relais de simulation":"Hors connexion",&small_font,st->connected?TEAL:WARN,CARD);
    local_battery_header(s,st);
}
static void navigation(PanelSurface s,const PanelState*st){
    const char*labels[]={"Accueil","Maison","Parler","Médias","État"};
    const int icons[]={6,0,1,2,3};
    box(s,20,st->page==PANEL_WELCOME&&pet_enabled(st)?409:compact(s.width)&&settings_page(st->page)?409:395,760,1,EDGE);
    for(int i=0;i<5;i++){
      int page=i==0?PANEL_WELCOME:i-1;
      int x=20+i*154,active=page==(int)st->page||(page==PANEL_WELCOME&&settings_page(st->page));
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
    int enabled=st->connected&&st->voice_capable&&st->chat_phase!=CHAT_BUSY;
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
    int small=compact(s.width),only=st->widgets[st->room]==0;
    int cx=only?225:178,cy=only?(small?240:248):(small?211:220);
    int radius=only?(small?105:112):(small?80:88);
    const uint16_t bezel=RGB(33,62,77),face=RGB(10,27,42);
    rounded(s,20,119,only?760:316,small?242:258,20,CARD);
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
    else{ct(s,20,small?295:311,316,value,&large_font,TEXT,CARD);ct(s,20,small?340:356,316,date,&small_font,DIM,CARD);}
}
static void widget_card(PanelSurface s,const PanelState*st,int slot,int widget){
    PanelRect r=slot_logical(s.width,slot);int x=r.x,y=r.y;
    rounded(s,x,y,r.w,r.h,16,CARD);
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
    text(s,x+16,y+(compact(s.width)?88:94),hint,&small_font,known&&!fresh?WARN:DIM,CARD);
    if(widget==W_BATTERY&&known){rounded(s,x+16,y+80,178,5,2,EDGE);if(st->battery_pct)rounded(s,x+16,y+80,178*st->battery_pct/100,5,2,TEAL);}
}
static void welcome(PanelSurface s,const PanelState*st){
    text(s,20,73,room_names[st->room],&title_font,TEXT,BG);
    rounded(s,618,75,162,compact(s.width)?40:36,12,CARD2);
    ct(s,618,compact(s.width)?84:82,162,"Personnaliser",&medium_font,TEAL,CARD2);
    clock_card(s,st);
    unsigned mask=st->widgets[st->room];int slot=0;
    for(int i=0;i<W_COUNT;i++)if(mask&(1u<<i))widget_card(s,st,slot++,i);
    if(slot>0&&slot<4){
        PanelRect r=slot_logical(s.width,slot);int x=r.x,y=r.y;
        rounded(s,x,y,r.w,r.h,16,CARD);
        ring(s,x+105,y+45,16,1,EDGE,CARD);
        line(s,x+98,y+45,x+112,y+45,2,TEAL);line(s,x+105,y+38,x+105,y+52,2,TEAL);
        ct(s,x,y+76,210,"Ajouter un widget",&medium_font,DIM,CARD);
    }
}
static void customize(PanelSurface s,const PanelState*st){
    text(s,20,73,"Personnaliser l'accueil",&title_font,TEXT,BG);
    rounded(s,618,75,162,compact(s.width)?40:36,12,TEAL);ct(s,618,compact(s.width)?84:82,162,"Terminer",&medium_font,BG,TEAL);
    int pet=pet_enabled(st);uint16_t pet_bg=pet?DARK:CARD2;
    rounded(s,394,75,206,compact(s.width)?40:36,12,pet_bg);
    ct(s,394,compact(s.width)?85:83,206,pet?"Carlin : actif":"Carlin : masqué",&medium_font,pet?TEAL:DIM,pet_bg);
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
    text(s,20,374,st->prefs_status==PREFS_RAM?(selected==4?"Retirer une information pour en ajouter une.":"Toucher une tuile pour la modifier."):panel_prefs_status_text(st->prefs_status),&small_font,prefs_color(st->prefs_status),BG);
    rounded(s,542,compact(s.width)?367:365,238,compact(s.width)?40:29,9,DARK);
    icon(s,4,563,compact(s.width)?387:379,TEAL,DARK);ct(s,576,compact(s.width)?375:367,190,"Écran et veille",&medium_font,TEAL,DARK);
}

/* Separate screen page, using identical logical coordinates at both resolutions.
 * Large buttons avoid sliders that would be difficult on resistive touchscreens. */
static void delay_label(char *buf,size_t n,uint32_t ms){
    if(!ms)snprintf(buf,n,"Jamais");
    else if(ms%3600000u==0)snprintf(buf,n,"%u h",(unsigned)(ms/3600000u));
    else if(ms%60000u==0)snprintf(buf,n,"%u min",(unsigned)(ms/60000u));
    else if(ms%1000u==0)snprintf(buf,n,"%u s",(unsigned)(ms/1000u));
    else snprintf(buf,n,"%u ms",(unsigned)ms);
}
static void screen_settings(PanelSurface s,const PanelState*st){
    PanelPowerPrefs p=st->screen[st->room];
    text(s,20,73,"Écran et veille",&title_font,TEXT,BG);
    rounded(s,618,75,162,compact(s.width)?40:36,12,TEAL);ct(s,618,compact(s.width)?84:82,162,"Retour",&medium_font,BG,TEAL);
    text(s,20,111,"Choisir la pièce",&small_font,DIM,BG);
    for(int i=0;i<ROOM_COUNT;i++){
        int x=20+i*192,on=st->room==(PanelRoom)i;uint16_t bg=on?DARK:CARD;
        rounded(s,x,135,184,46,12,bg);
        ct(s,x,145,184,room_names[i],&medium_font,on?TEAL:DIM,bg);
        if(on)box(s,x+18,177,148,3,TEAL);
    }
    static const char *labels[]={"Luminosité active","Luminosité réduite","Atténuation après","Veille après"};
    for(int i=0;i<SCREEN_CONTROL_COUNT;i++){
        int x=i<2?20:410,y=i%2?282:194;
        char value[32];rounded(s,x,y,370,78,11,CARD);
        text(s,x+14,y+5,labels[i],&medium_font,TEXT,CARD);
        if(i==SCREEN_ACTIVE_LEVEL||i==SCREEN_DIM_LEVEL){
            unsigned v=i==SCREEN_ACTIVE_LEVEL?p.active_pct:p.dim_pct;
            snprintf(value,sizeof value,"%u %%",v);
            rounded(s,x+225,y+14,131,5,2,EDGE);if(v)rounded(s,x+225,y+14,(int)(131*v/100),5,2,TEAL);
        }else delay_label(value,sizeof value,i==SCREEN_DIM_DELAY?p.dim_ms:p.off_ms);
        rounded(s,x+12,y+34,48,40,9,CARD2);rounded(s,x+310,y+34,48,40,9,CARD2);
        ct(s,x+12,y+41,48,"-",&title_font,TEAL,CARD2);ct(s,x+310,y+41,48,"+",&title_font,TEAL,CARD2);
        ct(s,x+66,y+41,238,value,&title_font,TEAL,CARD);
    }
    text(s,20,374,panel_prefs_status_text(st->prefs_status),&small_font,prefs_color(st->prefs_status),BG);
    int always=!p.dim_ms&&!p.off_ms;rounded(s,390,compact(s.width)?367:365,200,compact(s.width)?40:29,9,always?DARK:CARD2);
    ct(s,390,compact(s.width)?375:367,200,"Toujours allumé",&medium_font,always?TEAL:TEXT,always?DARK:CARD2);
    int writable=panel_prefs_can_save(st);
    uint16_t save=writable?TEAL:CARD2;
    rounded(s,600,compact(s.width)?367:365,180,compact(s.width)?40:29,9,save);ct(s,600,compact(s.width)?375:367,180,"Enregistrer",&medium_font,writable?BG:DIM,save);
}

/* Wrap at UTF-8 scalar boundaries (prefer spaces). We only store two
 * pointers per iteration, so a long reply never allocates a line array. */
static const unsigned char*chat_line(const unsigned char*p,int max,const unsigned char**end){
    const unsigned char*start=p,*space=NULL;int used=0;
    while(*p&&*p!=10){
        const unsigned char*next=p;int ix=glyph_index(&next);
        int a=lookup(&small_font,ix)->advance;
        if(used+a>max&&p!=start)break;
        if(*p==' ')space=p;
        used+=a;p=next;
    }
    if(*p&&*p!=10&&space&&space>start){*end=space;return space+1;}
    *end=p;return *p==10?p+1:p;
}
static unsigned chat_scroll_limit(const char*t){
    const unsigned char*p=(const unsigned char*)t,*end;unsigned total=0;
    while(*p){p=chat_line(p,370,&end);total++;}
    return total>6?total-6:0;
}
static void chat_lines(PanelSurface s,int x,int y,int max,int count,const char*t,unsigned scroll,uint16_t fg,uint16_t bg){
    const unsigned char*p=(const unsigned char*)t,*end;unsigned total=0;
    while(*p){p=chat_line(p,max,&end);total++;}
    unsigned skip=total>(unsigned)count?total-(unsigned)count:0;
    skip=scroll<skip?skip-scroll:0;
    p=(const unsigned char*)t;
    while(skip--&&*p)p=chat_line(p,max,&end);
    for(int i=0;i<count&&*p;i++){
        const unsigned char*start=p;p=chat_line(p,max,&end);
        char linebuf[PANEL_CHAT_REPLY+1];size_t n=(size_t)(end-start);
        if(n>PANEL_CHAT_REPLY)n=PANEL_CHAT_REPLY;
        memcpy(linebuf,start,n);linebuf[n]=0;text(s,x,y+i*20,linebuf,&small_font,fg,bg);
    }
}
static void chat_tail(PanelSurface s,int x,int y,int max,const char*t,uint16_t fg,uint16_t bg){
    const unsigned char*p=(const unsigned char*)t;
    while(*p&&width(&small_font,(const char*)p)>max)(void)glyph_index(&p);
    text(s,x,y,(const char*)p,&small_font,fg,bg);
}
static const char*visual_title(const PanelState*s){
    if(s->chat_visual==1)return "Énergie";
    if(s->chat_visual==2)return s->graph_unit==1?"Puissance":s->graph_unit==2?"Température":"Batterie";
    if(s->chat_visual==3)return "Image";
    return "Visuel";
}
static void graph_value(char*out,size_t n,int v,unsigned unit){
    if(unit==2){int a=v<0?-v:v;snprintf(out,n,"%s%d,%d °C",v<0?"-":"",a/10,a%10);}
    else snprintf(out,n,"%d%s",v,unit==1?" W":"%");
}
/* Chart axes and values are typed numeric data, not remote markup. */
static void graph_draw(PanelSurface s,const PanelState*st,int x,int y,int w,int h){
    unsigned count=st->graph_count;
    if(count<2||count>PANEL_GRAPH_POINTS)return;
    int lo=st->graph_values[0],hi=lo;
    for(unsigned i=1;i<count;i++){int v=st->graph_values[i];if(v<lo)lo=v;if(v>hi)hi=v;}
    if(st->graph_style==2){if(lo>0)lo=0;if(hi<0)hi=0;}
    if(lo==hi){
        int min=st->graph_unit==2?-500:0;
        int max=st->graph_unit==1?30000:st->graph_unit==2?800:100;
        if(lo>min && st->graph_style!=2)lo--;
        if(hi<max)hi++;
        else if(lo==hi)lo--;
    }
    int left=x+59,right=x+w-12,top=y+12,bottom=y+h-24;
    if(right<=left||bottom<=top)return;
    char n[32];graph_value(n,sizeof n,hi,st->graph_unit);text(s,left-7-width(&small_font,n),top-9,n,&small_font,DIM,CARD2);
    graph_value(n,sizeof n,lo,st->graph_unit);text(s,left-7-width(&small_font,n),bottom-8,n,&small_font,DIM,CARD2);
    for(int k=0;k<3;k++)line(s,left,top+(bottom-top)*k/2,right,top+(bottom-top)*k/2,1,EDGE);
    int lastx=0,lasty=0;
    for(unsigned i=0;i<count;i++){
        int v=st->graph_values[i],yy=bottom-(v-lo)*(bottom-top)/(hi-lo),xx;
        if(st->graph_style==1){
            xx=left+(int)i*(right-left)/(int)(count-1);
            if(i)line(s,lastx,lasty,xx,yy,2,TEAL);
            disc(s,xx,yy,w>400?4:2,TEAL);lastx=xx;lasty=yy;
        }else{
            int step=(right-left)/(int)count,zero=bottom-(0-lo)*(bottom-top)/(hi-lo);
            int bw=step*2/3;if(bw<1)bw=1;xx=left+(int)i*step+(step-bw)/2;
            int by=yy<zero?yy:zero,bh=yy<zero?zero-yy:yy-zero;
            if(bh)box(s,xx,by,bw,bh,v<0?BLUE:GOLD);
            else box(s,xx,zero,bw,1,EDGE);
        }
    }
    snprintf(n,sizeof n,"%02uh",st->graph_start);text(s,left,bottom+4,n,&small_font,DIM,CARD2);
    snprintf(n,sizeof n,"%02uh",st->graph_start+(count-1)*st->graph_step);
    text(s,right-width(&small_font,n),bottom+4,n,&small_font,DIM,CARD2);
}
static void power_draw(PanelSurface s,const PanelState*st,int x,int y,int w,int h){
    const int v[]={st->chat_solar,st->chat_house};int max=v[0]>v[1]?v[0]:v[1];if(max<1)max=1;
    const char*names[]={"Solaire","Maison"};const uint16_t colors[]={GOLD,BLUE};char n[24];
    for(int i=0;i<2;i++){int yy=y+i*h/2;snprintf(n,sizeof n,"%d W",v[i]);
        text(s,x,yy,names[i],&small_font,colors[i],CARD2);text(s,x+w-width(&small_font,n),yy,n,&small_font,TEXT,CARD2);
        int bh=h/2>60?16:8;rounded(s,x,yy+22,w,bh,4,EDGE);if(v[i])rounded(s,x,yy+22,w*v[i]/max,bh,4,colors[i]);}
}
/* Preserve aspect ratio in physical pixels at both supported resolutions.
 * Integer stepping: at most two divides per output row; no per-pixel divide. */
static void image_draw(PanelSurface s,const PanelState*st,PanelRect logical){
    if(st->chat_visual!=3||!st->image_pixels||!st->image_width||!st->image_height||
       st->image_width>PANEL_IMAGE_WIDTH||st->image_height>PANEL_IMAGE_HEIGHT||
       (size_t)st->image_width*st->image_height>st->image_capacity)return;
    PanelRect r=physical(s.width,s.height,logical);
    unsigned iw=st->image_width,ih=st->image_height;
    int dw=r.w,dh=r.h;
    if((unsigned)dw*ih>(unsigned)dh*iw)dw=(int)((unsigned)dh*iw/ih);
    else dh=(int)((unsigned)dw*ih/iw);
    if(dw<1)dw=1;
    if(dh<1)dh=1;
    int ox=r.x+(r.w-dw)/2,oy=r.y+(r.h-dh)/2;
    if(ox<0||oy<0||ox+dw>s.width||oy+dh>s.height)return;
    for(int y=0;y<dh;y++){
        const uint16_t*src=st->image_pixels+((unsigned)y*ih/(unsigned)dh)*iw;
        uint16_t*dst=s.pixels+(size_t)(oy+y)*s.stride+ox;
        unsigned sx=0,err=0;
        for(int x=0;x<dw;x++){dst[x]=src[sx];err+=iw;while(err>=(unsigned)dw){sx++;err-=(unsigned)dw;}}
    }
}
static void visual_full(PanelSurface s,const PanelState*st){
    text(s,20,75,visual_title(st),&title_font,TEXT,BG);
    rounded(s,625,75,155,40,11,CARD2);ct(s,625,85,155,"Retour au chat",&medium_font,TEAL,CARD2);
    rounded(s,20,122,760,267,16,CARD2);
    if(st->chat_visual==1)power_draw(s,st,48,160,704,190);
    else if(st->chat_visual==2)graph_draw(s,st,50,148,700,221);
    else if(st->chat_visual==3)image_draw(s,st,(PanelRect){31,132,738,247});
    else ct(s,20,240,760,"Aucun visuel joint",&medium_font,DIM,CARD2);
}
static void chat_view(PanelSurface s,const PanelState*st){
    int kb=st->chat_keyboard,busy=st->chat_phase==CHAT_BUSY;
    int online=st->connected&&st->chat_capable;
    const char*state=!online?"Hors connexion":busy?"Réponse en cours":st->chat_phase==CHAT_DONE?"Réponse terminée":
        st->chat_phase==CHAT_FAILED?"Connexion interrompue":st->chat_phase==CHAT_STOPPED?"Réponse arrêtée":"Chat de démonstration";
    rounded(s,20,69,760,kb?88:266,16,CARD);
    text(s,34,75,"Conversation", &medium_font,TEXT,CARD);
    text(s,765-width(&small_font,state),79,state,&small_font,online?TEAL:WARN,CARD);
    if(kb){
        if(st->chat_answer_len)chat_lines(s,35,111,724,2,st->chat_answer,0,TEXT,CARD);
        else if(st->chat_question_len)chat_lines(s,35,111,724,2,st->chat_question,0,TEXT,CARD);
        else text(s,35,119,"Écrivez votre message avec le clavier.",&small_font,DIM,CARD);
    }else{
        rounded(s,34,108,730,57,9,CARD2);
        text(s,46,112,"Vous",&small_font,BLUE,CARD2);
        if(st->chat_question_len)chat_lines(s,119,112,630,2,st->chat_question,0,TEXT,CARD2);
        else text(s,119,124,"Votre question apparaîtra ici.",&small_font,DIM,CARD2);
        disc(s,47,188,10,DARK);ring(s,47,188,7,2,TEAL,DARK);
        text(s,64,178,"Eidolon",&medium_font,TEAL,CARD);
        if(st->chat_answer_len)chat_lines(s,35,205,370,6,st->chat_answer,st->chat_scroll,TEXT,CARD);
        else text(s,35,216,busy?"En attente de la réponse...":"Aucune réponse pour le moment.",&small_font,DIM,CARD);
        rounded(s,416,178,55,34,8,CARD2);ct(s,416,185,55,"Haut",&small_font,DIM,CARD2);
        rounded(s,416,217,55,34,8,CARD2);ct(s,416,224,55,"Bas",&small_font,DIM,CARD2);
        rounded(s,483,174,281,149,12,CARD2);
        text(s,497,181,visual_title(st),&medium_font,TEXT,CARD2);
        if(st->chat_visual)text(s,748-width(&small_font,"Agrandir"),186,"Agrandir",&small_font,TEAL,CARD2);
        if(st->chat_visual==1)power_draw(s,st,497,220,251,94);
        else if(st->chat_visual==2)graph_draw(s,st,498,213,250,104);
        else if(st->chat_visual==3)image_draw(s,st,(PanelRect){496,210,255,104});
        else if(st->image_loading){
            char n[32];unsigned total=st->image_width*st->image_height;
            unsigned pct=total?(unsigned)(st->image_received*100/total):0;
            text(s,497,222,"Chargement de l'image",&small_font,DIM,CARD2);
            snprintf(n,sizeof n,"%u%%",pct);text(s,497,248,n,&medium_font,TEAL,CARD2);
            rounded(s,497,280,251,8,4,EDGE);if(pct)rounded(s,497,280,(int)(251*pct/100),8,4,TEAL);
        }else text(s,497,230,"Aucun visuel joint",&small_font,DIM,CARD2);

    }
    int y=kb?165:345;
    rounded(s,20,y,524,45,11,CARD2);
    if(st->chat_draft_len)chat_tail(s,33,y+12,496,st->chat_draft,TEXT,CARD2);
    else text(s,33,y+12,busy?"Réponse en cours...":"Votre message",&small_font,DIM,CARD2);
    rounded(s,550,y,104,45,10,CARD);
    ct(s,550,y+12,104,kb?"Masquer":"Clavier",&small_font,TEAL,CARD);
    int can=busy||(online&&st->chat_draft_len);
    uint16_t send=can?TEAL:CARD2;
    rounded(s,660,y,120,45,10,send);
    ct(s,660,y+10,120,busy?"Arrêter":"Envoyer",&medium_font,can?BG:DIM,send);
    if(kb){
        for(int i=0;i<30;i++){
            int x=20+(i%10)*77,ky=217+(i/10)*43;
            rounded(s,x,ky,67,compact(s.width)?40:37,8,CARD2);ct(s,x,ky+(compact(s.width)?9:7),67,chat_key(st->chat_layer,i),&medium_font,TEXT,CARD2);
        }
        const char*labels[]={ "Maj","123 / é","Espace","Effacer" };
        const int xs[]={20,136,262,650},ws[]={110,120,382,130};
        for(int i=0;i<4;i++){uint16_t bg=(i==0&&st->chat_layer==1)||(i==1&&st->chat_layer==2)?DARK:CARD2;
            rounded(s,xs[i],346,ws[i],43,9,bg);ct(s,xs[i],356,ws[i],labels[i],&medium_font,i==3?WARN:TEAL,bg);}
    }
}

static unsigned pug_pixel(int pose,int x,int y,int mirror){
    if(mirror)x=PUG_W-1-x;
    unsigned b=pug_atlas[pose][y][x/2];
    return x%2?b&15:b>>4;
}
static void draw_pet(PanelSurface s,const PanelState*st){
    PetPose p=pet_pose(st,s.width);
    if(p.pose<0)return;
    /* Coalesce horizontal runs: only non-transparent pixels touch the surface. */
    for(int y=0;y<PUG_H;y++){
        for(int x=0;x<PUG_W;){
            unsigned c=pug_pixel(p.pose,x,y,p.mirror);
            int end=x+1;
            while(end<PUG_W&&pug_pixel(p.pose,end,y,p.mirror)==c)end++;
            if(c){
                /* 3:2 nearest-neighbour pixel art, exact shared hit bounds.
                 * Coalesced runs, no resampled atlas, heap or floating point. */
                if(compact(s.width))box(s,p.x+x*3/2,p.y+y*3/2,
                    end*3/2-x*3/2,(y+1)*3/2-y*3/2,pug_palette[c]);
                else box(s,p.x+x,p.y+y,end-x,1,pug_palette[c]);
            }
            x=end;
        }
    }
}

int panel_draw(const PanelState*st,PanelSurface s){
    if(!st||(unsigned)st->room>=ROOM_COUNT||!s.pixels||!valid_size(s.width,s.height)||s.stride<s.width||s.stride>8192)return -1;
    fill(s,0,0,s.width,s.height,BG);header(s,st);
    if(st->page==PANEL_WELCOME)welcome(s,st);
    else if(st->page==PANEL_CUSTOMIZE)customize(s,st);
    else if(st->page==PANEL_SCREEN_SETTINGS)screen_settings(s,st);
    else if(st->page==PANEL_HOME){
        int fresh=st->has_snapshot&&st->connected&&st->now_ms-st->snapshot_ms<10000;
        text(s,20,72,"Votre maison",&title_font,TEXT,BG);
        const char*state=fresh?"Simulation active":st->has_snapshot?"Données non actualisées":"En attente de données";
        text(s,780-width(&small_font,state),83,state,&small_font,fresh?TEAL:WARN,BG);
        energy(s,st,fresh);
    }else if(st->page==PANEL_VOICE)voice(s,st);
    else if(st->page==PANEL_MEDIA)media(s);
    else if(st->page==PANEL_CHAT)chat_view(s,st);
    else if(st->page==PANEL_VISUAL)visual_full(s,st);
    else status(s,st);
    navigation(s,st);draw_pet(s,st);return 0;
}
