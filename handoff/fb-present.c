/* rx3-fb-present: show the player firmware's virtual 1280x800 screen on the real display, with the touch UI of
   pi-controls.h drawn into it (and, where the panel has spare width, a side column of buttons).
   Frames come from the player shim (fbshim.c): each time the firmware finishes drawing one, the shim copies it into
   the snapshot half of the chroot's /dev/fb0 file (fb-frame.h) and wakes us. Only the rows that changed are taken,
   drawn over (in-frame UI), scaled (bilinear, nearest, or the area kernels of scale-kernel.h: RX3_FILTER), rotated
   in cache-sized tiles into a back buffer, and copied to the panel right after its vertical blank.
   usage: rx3-fb-present <chroot fb file> [framebuffer] */
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <stdint.h>
#include <glob.h>
#include <limits.h>
#include <sys/sysmacros.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <linux/fb.h>
#include <linux/futex.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <signal.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <arpa/inet.h>
#include "pi-controls.h"
#include "logo/about-art.h"
#include "fb-frame.h"
#include "scale-kernel.h"
#if defined(__aarch64__) && defined(__ARM_NEON) && !defined(RX3_NO_NEON)
#include <arm_neon.h>
#define HAVE_NEON 1
#endif
static FT_Face face;static uint32_t *chrome,*canvas;static struct layout L;
static unsigned char *fb_mem;static size_t fb_size;
/* Leaving the last frame on screen (systemctl stop, ESC, Ctrl+C, a crash) looks like a hang. Blank the real
   panel on the way out; async-signal-safe (no libc calls beyond the plain memory fill and _exit). */
static void blank_and_exit(int sig){(void)sig;if(fb_mem&&fb_size)for(size_t i=0;i<fb_size;i++)fb_mem[i]=0;_exit(0);}
static void box(int x,int y,int w,int h,uint32_t c){for(int yy=y;yy<y+h;yy++)for(int xx=x;xx<x+w;xx++)if(xx>=0&&xx<L.LW&&yy>=0&&yy<L.LH)chrome[yy*L.LW+xx]=c;}
/* Labels in the style of the firmware's own. Its fixed labels (AUTO CUE, STATUS, USB1...) are images drawn in a
   Helvetica-like face; measured on the deck screen they have capitals of 9-10 px (small labels), 13 (toggle buttons
   such as STATUS / BEAT FX) and 16 (values such as USB1), regular weight, with letters a little apart at the small
   sizes. Liberation Sans Regular matches them in shape, weight and width, so it is the first choice (DejaVu Sans is
   the fallback); sizes are given as the capital height. Each label is rendered once into a coverage mask and kept:
   the in-picture buttons are redrawn on every frame that touches their rows. */
struct label{char s[96];int cap,w,h,top;unsigned char *a;};
static struct label labels[128];static int nlabels,label_next;
static double cap_em=0.72;   /* capital height / em of the face (set from its OS/2 table) */
static const struct label *label_get(const char *s,int cap){
 static struct label uncached;   /* a label too long for the key: rendered every time, never matched */
 struct label *l;
 if(strlen(s)>=sizeof l->s){l=&uncached;free(l->a);}
 else{for(int i=0;i<nlabels;i++)if(labels[i].cap==cap&&!strcmp(labels[i].s,s))return &labels[i];
  if(nlabels<(int)(sizeof labels/sizeof *labels))l=&labels[nlabels++];else{l=&labels[label_next];label_next=(label_next+1)%nlabels;free(l->a);}}
 memset(l,0,sizeof *l);snprintf(l->s,sizeof l->s,"%s",s);l->cap=cap;
 FT_Set_Char_Size(face,0,(FT_F26Dot6)(cap/cap_em*64+0.5),72,72);
 int track=cap<=10?32:0;   /* 26.6: half a pixel between letters at the small sizes, as the firmware's */
 int minx=1<<30,maxx=-(1<<30),maxt=-(1<<30),minb=1<<30;long pen=0;
 for(int pass=0;pass<2;pass++){pen=0;
  for(const char *p=s;*p;p++){if(FT_Load_Char(face,(unsigned char)*p,FT_LOAD_RENDER|FT_LOAD_TARGET_LIGHT))continue;FT_GlyphSlot g=face->glyph;
   int gx=(int)((pen+32)>>6)+g->bitmap_left,gt=g->bitmap_top,gw=g->bitmap.width,gh=g->bitmap.rows;
   if(!pass){if(gw&&gh){if(gx<minx)minx=gx;if(gx+gw>maxx)maxx=gx+gw;if(gt>maxt)maxt=gt;if(gt-gh<minb)minb=gt-gh;}}
   else for(int y=0;y<gh;y++)for(int i=0;i<gw;i++){unsigned char v=g->bitmap.buffer[y*g->bitmap.pitch+i];unsigned char *d=&l->a[(maxt-gt+y)*l->w+gx-minx+i];if(v>*d)*d=v;}
   pen+=g->advance.x+track;}
  if(!pass){if(maxx<=minx)return l;l->w=maxx-minx;l->h=maxt-minb;l->top=maxt;l->a=calloc((size_t)l->w*l->h,1);if(!l->a){l->w=0;return l;}}}
 return l;
}
/* A label centred on (cx,cy), capitals `cap` px tall, into any 32-bit image (stride and size in pixels). */
static void text_into(uint32_t *dst,int stride,int dw,int dh,int cx,int cy,const char *s,int cap,uint32_t c){
 const struct label *l=label_get(s,cap);if(!l->a)return;
 int x0=cx-l->w/2,y0=cy+(cap+1)/2-l->top;
 for(int y=0;y<l->h;y++){int py=y0+y;if(py<0||py>=dh)continue;
  for(int i=0;i<l->w;i++){int px=x0+i;unsigned a=l->a[y*l->w+i];if(px<0||px>=dw||!a)continue;
   uint32_t old=dst[(size_t)py*stride+px],v=0;
   for(int k=0;k<3;k++){unsigned shift=k*8;v|=((((c>>shift)&255)*a+((old>>shift)&255)*(255-a))/255)<<shift;}dst[(size_t)py*stride+px]=v;}}
}
static long now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000000L+t.tv_nsec/1000;}
/* Bilinear sampling tables: for each content column/row, the source coordinate and the 8-bit weight of the next one. */
static int *sx0,*fx,*sy0,*fy;
static inline uint32_t blend(uint32_t a,uint32_t b,unsigned w){unsigned w1=256-w;
 return ((((a&0xff00ff)*w1+(b&0xff00ff)*w)>>8)&0xff00ff)|((((a&0xff00)*w1+(b&0xff00)*w)>>8)&0xff00);}
/* Our own copy of the last frame taken, and which of its rows changed. Comparing row by row costs a fraction of a
   millisecond and lets the rest of the pipeline skip everything that stayed the same: on the deck screen only the
   waveforms and counters move, and an idle screen costs nothing at all. */
static uint32_t *prev;static unsigned char rowdirty[FW_H],*outdirty;
/* The changed rows are already known: each row carries the sequence value of the last frame that
   changed it, so take only the rows newer than the frame we last took, without reading the rest. */
static int take_rows(const uint32_t *src,const volatile unsigned *rowseq,unsigned since,int all){
 int n=0;
 for(int y=0;y<FW_H;y++){
  if(all||(int)(rowseq[y]-since)>0){memcpy(prev+(size_t)y*FW_W,src+(size_t)y*FW_W,FW_W*4);rowdirty[y]=1;n++;}else rowdirty[y]=0;}
 return n;
}
#ifdef HAVE_NEON
/* Horizontal pass, four output pixels at a time: gather the two source pixels of each into lanes, widen to
   16 bits per channel, blend, narrow. Weights are precomputed per quad. */
static uint16x8_t *wlo,*whi,*w1lo,*w1hi;
static void hpass(const uint32_t *row,uint32_t *out){
 int i=0;
 for(;i+4<=L.cw;i+=4){const int *x=sx0+i;
  uint32x4_t a=vdupq_n_u32(0),b=vdupq_n_u32(0);
  a=vld1q_lane_u32(row+x[0],a,0);a=vld1q_lane_u32(row+x[1],a,1);a=vld1q_lane_u32(row+x[2],a,2);a=vld1q_lane_u32(row+x[3],a,3);
  b=vld1q_lane_u32(row+x[0]+1,b,0);b=vld1q_lane_u32(row+x[1]+1,b,1);b=vld1q_lane_u32(row+x[2]+1,b,2);b=vld1q_lane_u32(row+x[3]+1,b,3);
  uint8x16_t a8=vreinterpretq_u8_u32(a),b8=vreinterpretq_u8_u32(b);int k=i>>2;
  uint16x8_t lo=vmlaq_u16(vmulq_u16(vmovl_u8(vget_low_u8(a8)),w1lo[k]),vmovl_u8(vget_low_u8(b8)),wlo[k]);
  uint16x8_t hi=vmlaq_u16(vmulq_u16(vmovl_u8(vget_high_u8(a8)),w1hi[k]),vmovl_u8(vget_high_u8(b8)),whi[k]);
  vst1q_u32(out+i,vreinterpretq_u32_u8(vcombine_u8(vshrn_n_u16(lo,8),vshrn_n_u16(hi,8))));}
 for(;i<L.cw;i++){const uint32_t *q=row+sx0[i];out[i]=blend(q[0],q[1],fx[i]);}
}
#else
static void hpass(const uint32_t *row,uint32_t *out){for(int i=0;i<L.cw;i++){const uint32_t *q=row+sx0[i];out[i]=blend(q[0],q[1],fx[i]);}}
#endif
/* SEARCH keyboard recolour: the firmware's grey letter keys are repainted navy with a blue trim after scaling, key
   by key. Only the key faces change (outlines, labels, touch areas and the other keys stay the firmware's own). */
static int keyboard_grey(uint32_t c){
 int r=(c>>16)&255,g=(c>>8)&255,b=c&255;
 return r>=43&&r<=115&&g>=43&&g<=119&&b>=43&&b<=115&&
        abs(r-g)<=13&&abs(g-b)<=13&&abs(r-b)<=13;
}
static int keyboard_visible(void){
 if(!prev)return 0;
 /* Samples inside normal key faces in all three rows (native 1280x800 coords).
    The non-keyboard player displays do not contain this structured grey key grid. */
 static const int sx[3][5]={{170,350,530,720,900},{230,420,610,800,980},{340,520,710,900,990}};
 static const int sy[3]={548,636,729};
 for(int row=0;row<3;row++){
  int good=0;
  for(int j=0;j<5;j++)if(keyboard_grey(prev[(size_t)sy[row]*FW_W+sx[row][j]]))good++;
  if(good<3)return 0;
 }
 return 1;
}
static int set_shown;   /* SETTINGS covers the firmware picture */
static void recolour_keyboard(void){
 if(set_shown||!keyboard_visible())return;
 /* Native framebuffer coordinates of the regular QWERTY keycaps only.
    Based on the actual 800x480 screenshot mapped to the firmware's 1280x800 frame.
    Grey 123, CLEAR, SPACE and delete are deliberately excluded. */
 static const int bounds[3][10][2]={
  {{94,150},{156,212},{218,274},{280,336},{342,398},{404,460},{466,522},{528,584},{590,646},{652,708}},
  {{125,181},{187,243},{249,305},{311,367},{373,429},{435,491},{497,553},{559,615},{621,677},{0,0}},
  {{187,243},{249,305},{311,367},{373,429},{435,491},{497,553},{559,615},{0,0},{0,0},{0,0}}
 };
 static const int top[3]={333,378,424}, bottom[3]={373,419,465};
 for(int row=0;row<3;row++)for(int i=0;i<10;i++){
  int refx0=bounds[row][i][0],refx1=bounds[row][i][1];
  if(!refx1)continue;
  int fx0=(refx0-6)*FW_W/788,fx1=(refx1-6)*FW_W/788;
  int fy0=(top[row]-42)*FW_H/435,fy1=(bottom[row]-42)*FW_H/435;
  int x0=L.cx+fx0*L.cw/FW_W,x1=L.cx+fx1*L.cw/FW_W;
  int y0=L.cy+fy0*L.ch/FW_H,y1=L.cy+fy1*L.ch/FW_H;
  if(x0<L.cx)x0=L.cx;if(x1>L.cx+L.cw)x1=L.cx+L.cw;
  if(y0<L.cy)y0=L.cy;if(y1>L.cy+L.ch)y1=L.cy+L.ch;
  for(int y=y0;y<y1;y++){
   if(y<0||y>=L.LH||!outdirty[y])continue;
   int h=y1-y0,rel=y-y0;
   for(int x=x0;x<x1;x++){
    if(x<0||x>=L.LW)continue;
    uint32_t *p=&canvas[(size_t)y*L.LW+x],old=*p;
    if(!keyboard_grey(old))continue; /* preserve native white lettering and black gaps */
    int r=(old>>16)&255,g=(old>>8)&255,b=old&255;
    int lum=(r+2*g+b)/4;
    /* Bright native outline -> illuminated blue trim; darker face -> navy gloss.
       Preserve existing native rounded shape because no new geometry is drawn. */
    int nr,ng,nb;
    if(lum>=79){
     nr=22+(lum-79)/4;ng=115+(lum-79)*2;nb=173+(lum-79)*2;
    }else{
     nr=10;ng=42-(rel*22)/(h?h:1);nb=77-(rel*37)/(h?h:1);
     if(rel<4){ng+=9;nb+=17;}
    }
    if(ng>215)ng=215;if(nb>240)nb=240;
    if(ng<0)ng=0;if(nb<0)nb=0;
    *p=(uint32_t)((nr<<16)|(ng<<8)|nb);
   }
  }
 }
}
/* ---- In-frame touch UI (pi-controls.h): drawn into comp, a copy of the firmware frame, which is what gets scaled.
   prev stays the firmware's own picture (screen detection reads it); comp follows it
   row for row and carries the buttons on top. Everything drawn is opaque, so redrawing over itself is harmless. */
static uint32_t *comp;
#define UI_FILL 0x393c39      /* the player's own button face (MY SETTINGS MENU) */
#define UI_EDGE 0xcecbce      /* and its 1 px outline */
#define UI_BLUE 0x007de7      /* its selection blue */
#define UI_DOWN 0x5a5d5a      /* under a finger */
#define UI_INK  0xebebeb
static void fw_box(int x,int y,int w,int h,uint32_t c){
 for(int yy=y;yy<y+h;yy++)if(yy>=0&&yy<FW_H)for(int xx=x;xx<x+w;xx++)if(xx>=0&&xx<FW_W)comp[(size_t)yy*FW_W+xx]=c;}
static void fw_button(int x,int y,int w,int h,uint32_t face,int edge){
 fw_box(x,y,w,h,face);
 if(edge){fw_box(x,y,w,1,UI_EDGE);fw_box(x,y+h-1,w,1,UI_EDGE);fw_box(x,y,1,h,UI_EDGE);fw_box(x+w-1,y,1,h,UI_EDGE);}
}
/* Icons: shapes in a 40-unit box (centre 0,0, y down), rendered with 4x4 supersampling over the button face. */
static double seg_d(double u,double v,double x0,double y0,double x1,double y1){
 double dx=x1-x0,dy=y1-y0,t=((u-x0)*dx+(v-y0)*dy)/(dx*dx+dy*dy);if(t<0)t=0;if(t>1)t=1;
 double ex=u-(x0+t*dx),ey=v-(y0+t*dy);return sqrt(ex*ex+ey*ey);}
static int in_rect(double u,double v,double x0,double y0,double x1,double y1){return u>=x0&&u<=x1&&v>=y0&&v<=y1;}
static int rect_line(double u,double v,double x0,double y0,double x1,double y1,double r){
 return seg_d(u,v,x0,y0,x1,y0)<r||seg_d(u,v,x1,y0,x1,y1)<r||seg_d(u,v,x1,y1,x0,y1)<r||seg_d(u,v,x0,y1,x0,y0)<r;}
enum {IC_PREV=UI_ITEMS,IC_NEXT,IC_CLOSE};
static int icon_hit(int kind,double u,double v){
 const double r=1.1;   /* half the stroke */
 switch(kind){
 case UI_SOURCE:   /* a USB stick */
  return rect_line(u,v,-7,-3,7,12,r)||rect_line(u,v,-4,-11,4,-3,r)||in_rect(u,v,-2.2,-8.5,-0.6,-5.5)||in_rect(u,v,0.6,-8.5,2.2,-5.5);
 case UI_BROWSE:   /* a list */
  for(int i=0;i<4;i++){double y=-9+i*6;if(in_rect(u,v,-12,y-1.3,-9.4,y+1.3)||seg_d(u,v,-6,y,12,y)<r)return 1;}
  return 0;
 case UI_TAGLIST:  /* a tag */
  return seg_d(u,v,-12,-8,3,-8)<r||seg_d(u,v,3,-8,11,0)<r||seg_d(u,v,11,0,3,8)<r||seg_d(u,v,3,8,-12,8)<r||seg_d(u,v,-12,8,-12,-8)<r||
   fabs(sqrt((u-2)*(u-2)+v*v)-2.2)<r*0.9;
 case UI_PLAYLIST: /* lines and a note */
  for(int i=0;i<3;i++){double y=-8+i*6;if(seg_d(u,v,-12,y,i<2?1:-3,y)<r)return 1;}
  return ((u-4)*(u-4))/9.0+((v-7.5)*(v-7.5))/6.25<=1||seg_d(u,v,6.6,7,6.6,-10)<r||seg_d(u,v,6.6,-10,11.5,-6.5)<r;
 case UI_SEARCH:   /* a magnifier */
  return fabs(sqrt((u+2.5)*(u+2.5)+(v+2.5)*(v+2.5))-6.8)<r||seg_d(u,v,2.6,2.6,10.5,10.5)<r*1.5;
 case UI_MENU: {    /* a gear: eight teeth on a ring */
  double d=sqrt(u*u+v*v),a=atan2(v,u),t=fmod(a+M_PI/8+4*M_PI,M_PI/4);
  return d>=3.6&&(d<=8.2||(d<=11&&t>M_PI/16&&t<3*M_PI/16));}
  /* For the SETTINGS list: < and > of a choice, the X that closes it. */
 case IC_PREV:return seg_d(u,v,4,-8,-4,0)<r*1.3||seg_d(u,v,-4,0,4,8)<r*1.3;
 case IC_NEXT:return seg_d(u,v,-4,-8,4,0)<r*1.3||seg_d(u,v,4,0,-4,8)<r*1.3;
 case IC_CLOSE:return seg_d(u,v,-8,-8,8,8)<r*1.3||seg_d(u,v,8,-8,-8,8)<r*1.3;
 }
 return 0;
}
static uint32_t mix(uint32_t a,uint32_t b,int k16){   /* k16/16 of b over a */
 uint32_t o=0;for(int s=0;s<24;s+=8){unsigned ca=(a>>s)&255,cb=(b>>s)&255;o|=((ca*(16-k16)+cb*k16)/16)<<s;}return o;}
/* unit: pixels per icon unit (the icons span about 24 units). */
static void icon_into(uint32_t *dst,int stride,int x,int y,int w,int h,int kind,uint32_t ink,uint32_t face,double unit){
 static struct{int w,h;double unit;unsigned char *a;}ic[IC_CLOSE+1];   /* the coverage, kept: 16 samples a pixel */
 if(!ic[kind].a||ic[kind].w!=w||ic[kind].h!=h||ic[kind].unit!=unit){free(ic[kind].a);if(!(ic[kind].a=calloc(w,h)))return;ic[kind].w=w;ic[kind].h=h;ic[kind].unit=unit;
  for(int yy=1;yy<h-1;yy++)for(int xx=1;xx<w-1;xx++)for(int sy=0;sy<4;sy++)for(int sx=0;sx<4;sx++)
   ic[kind].a[yy*w+xx]+=icon_hit(kind,(xx+(sx+0.5)/4-w/2.0)/unit,(yy+(sy+0.5)/4-h/2.0)/unit);}
 for(int yy=1;yy<h-1;yy++)for(int xx=1;xx<w-1;xx++){int k=ic[kind].a[yy*w+xx];if(k)dst[(size_t)(y+yy)*stride+x+xx]=mix(face,ink,k);}
}
static void fw_icon(int x,int y,int w,int h,int kind,uint32_t ink,uint32_t face){icon_into(comp,FW_W,x,y,w,h,kind,ink,face,h/40.0);}
static void fw_text(int cx,int cy,const char *s,int cap,uint32_t c){text_into(comp,FW_W,FW_W,FW_H,cx,cy,s,cap,c);}
/* A held item's progress (EJECT, the SETTINGS buttons): blue from the left over the face, then the label again. */
static void fw_hold(int x,int y,int w,int h,int pct,const char *text,int cap){
 fw_button(x,y,w,h,UI_DOWN,1);if(pct>0)fw_box(x+1,y+1,(w-2)*(pct>100?100:pct)/100,h-2,UI_BLUE);
 fw_text(x+w/2,y+h/2,text,cap,0xffffff);}
static int ui_scr=-1,ui_slot;static unsigned long long ui_last=~0ull,ui_shown=~0ull;
static int status_code,status_temp;
static void strip_draw(void);
static int band_dirty(int y,int h){for(int k=y;k<y+h;k++)if(rowdirty[k])return 1;return 0;}
/* COLOR FX in the deck boxes (deck screen): the chosen effect, on the "Bars" row of DECK 1 and DECK 2, blue while it
   is on. controller-bridge.py writes "<NAME> <on>" to <chroot>/tmp/rx3-cfx; read at most every 100 ms. */
static char cfx_name[16];static int cfx_on=-1;static long cfx_next;
static int cfx_poll(void){
 long t=now_us();if(t<cfx_next)return 0;cfx_next=t+100000;
 char n[16]={0};int on=0;FILE *f=fopen(RX3_ROOT_PATH "/tmp/rx3-cfx","r");
 if(f){if(fscanf(f,"%15s %d",n,&on)!=2)n[0]=0;fclose(f);}
 if(!strcmp(n,cfx_name)&&on==cfx_on)return 0;
 snprintf(cfx_name,sizeof cfx_name,"%s",n);cfx_on=on;return 1;}
/* Only where the firmware drew the deck box: its row separators (49,48,49) just above and below the row. */
/* VINYL / SLIP / Q per deck (pi-controls.h), lit from the firmware's LED table, read at most every 50 ms. */
#define FX_ON_BIT (2*DB_N)
static unsigned db_on;static long db_next;
static int db_poll(void){
 long t=now_us();if(t<db_next)return 0;db_next=t+50000;
 unsigned char b[16+64*2*8];unsigned on=0;FILE *f=fopen(RX3_ROOT_PATH "/tmp/rx3-leds","rb");
 if(f){size_t n=fread(b,1,sizeof b,f);fclose(f);
  if(n==sizeof b&&!memcmp(b,"RXL1",4))for(int d=1;d<=2;d++)for(int i=0;i<DB_N;i++){const unsigned char *e=b+16+(db_led[i]*2+d-1)*8;
   if(e[0]&&e[2]==0&&(e[1]==1||e[1]==2))on|=1u<<((d-1)*DB_N+i);}
  if(n==sizeof b&&!memcmp(b,"RXL1",4)){const unsigned char *e=b+16+48*2*8;if(e[0]&&e[1]==2)on|=1u<<FX_ON_BIT;}   /* BEAT FX ON/OFF */
  else return 0;}           /* a torn or short read: keep what is shown */
 if(on==db_on)return 0;db_on=on;return 1;}
static void db_mark(void){for(int y=DB_Y;y<DB_Y+DB_H;y++)rowdirty[y]=1;}
static void db_draw(void){
 if(ui_scr!=SCR_DECK||!band_dirty(DB_Y,DB_H))return;
 for(int d=1;d<=2;d++){if(!deck_bar_here((const unsigned char*)prev,d))continue;
  for(int i=0;i<DB_N;i++){int x,y,w,h,on=(db_on>>((d-1)*DB_N+i))&1;deck_button_rect(d,i,&x,&y,&w,&h);
   fw_button(x,y,w,h,on?UI_BLUE:UI_FILL,!on);fw_text(x+w/2,y+h/2,db_label[i],13,on?0xffffff:UI_INK);}}
}
/* The effects panel (pi-controls.h): our own layout, with the names and numbers copied as lettering from the player's
   panel, so they follow the effect (beats, or the % of reverb and pitch). BEAT FX is on while its button LED blinks. */
static void fx_mark(void){for(int y=FX_Y;y<FX_Y+FX_H;y++)rowdirty[y]=1;}
static uint32_t ink_mix(uint32_t bg,uint32_t fg,int a){uint32_t o=0;for(int s=0;s<24;s+=8){int b=(bg>>s)&255,f=(fg>>s)&255;o|=(uint32_t)(b+(f-b)*a/255)<<s;}return o;}
/* How much lettering is at a firmware pixel: the red channel, 0 on black, grey and the player's blue. */
static int ink_at(int x,int y){int v=(ui_px((const unsigned char*)prev,x,y)[2]-40)*255/215;return v<0?0:v>255?255:v;}
struct ink{int x0,y0,x1,y1;};
static struct ink ink_box(int x0,int y0,int x1,int y1){
 struct ink k={x1,y1,x0,y0};
 for(int y=y0;y<y1;y++)for(int x=x0;x<x1;x++)if(ink_at(x,y)>20){if(x<k.x0)k.x0=x;if(x>=k.x1)k.x1=x+1;if(y<k.y0)k.y0=y;if(y>=k.y1)k.y1=y+1;}
 return k;}
/* The lettering k, scaled by pc/100 (bilinear), its left edge at x and its middle on cy. */
static void ink_draw(struct ink k,int x,int cy,int pc,uint32_t c){
 int sw=k.x1-k.x0,sh=k.y1-k.y0;if(sw<=0||sh<=0)return;
 int w=sw*pc/100,h=sh*pc/100,y=cy-h/2;
 for(int j=0;j<h;j++)for(int i=0;i<w;i++){
  int u=i*25600/pc,v=j*25600/pc,sx=k.x0+(u>>8),sy=k.y0+(v>>8),fx=u&255,fy=v&255,x2=sx+1<k.x1?sx+1:sx,y2=sy+1<k.y1?sy+1:sy;
  int a=((ink_at(sx,sy)*(256-fx)+ink_at(x2,sy)*fx)*(256-fy)+(ink_at(sx,y2)*(256-fx)+ink_at(x2,y2)*fx)*fy)>>16;
  uint32_t *d=comp+(size_t)(y+j)*FW_W+x+i;*d=ink_mix(*d&0xffffff,c,a)|0xff000000u;}
}
static void ink_center(struct ink k,int cy,int pc,uint32_t c){ink_draw(k,FX_X+FX_W/2-(k.x1-k.x0)*pc/200,cy,pc,c);}
/* A number from the player's row y0..y1 and its unit, as the player sets them: numbers end at one column, units start at
   the next, all units at one size. Nothing when the row has no number. */
static void fx_value(int y0,int y1,int cy,int pc,const char *unit){
 struct ink n=ink_box(1102,y0,1201,y1);if(n.x1<=n.x0)return;
 int h=(n.y1-n.y0)*pc/100;
 ink_draw(n,1196-(n.x1-n.x0)*pc/100,cy,pc,0xffffff);
 fw_text(1204+label_get(unit,10)->w/2,cy-h/2+h-5,unit,10,0x999999);
}
static void fx_draw(void){
 if(ui_scr!=SCR_DECK||!band_dirty(FX_Y,FX_H)||!fx_here((const unsigned char*)prev))return;
 int on=(db_on>>FX_ON_BIT)&1,quant=0,cx=FX_X+FX_W/2;
 for(int y=330;y<348;y++)for(int x=1140;x<1220;x++)if(ink_at(x,y)>quant)quant=ink_at(x,y);
 fw_box(FX_X,FX_Y,FX_W,FX_H,0x212021);fw_box(1099,65,162,219,0x000000);
 fw_text(cx,81,"BEAT FX",10,0x999999);fw_box(1104,93,152,1,0x404040);
 fw_box(1104,99,152,36,on?UI_BLUE:0x212021);ink_center(ink_box(1102,100,1258,136),117,90,on?0xffffff:0xcccccc);
 struct ink beat=ink_box(1102,296,1201,320);                  /* reverb and pitch show "--" there, their % a row up */
 if(beat.y1-beat.y0>8)fx_value(296,320,162,125,"BEAT");else fx_value(264,290,162,125,"%");
 fx_value(226,262,195,100,"BPM");
 fw_text(cx,233,"QUANTIZE",10,quant>150?0xcccccc:0x666666);
 fw_box(1104,249,152,28,0x404040);fw_box(1105,250,150,26,0x000000);
 struct ink ch=ink_box(1102,170,1258,202);
 if(ch.x1-ch.x0>0&&ch.x1-ch.x0<14){fw_text(cx-8,263,"CH",10,0xffffff);ink_draw(ch,cx+8,263,65,0xffffff);}
 else ink_center(ch,263,65,0xffffff);
 fw_text(cx,303,"COLOR FX",10,0x999999);
 fw_box(1099,316,162,36,cfx_on>0?UI_BLUE:0x000000);if(cfx_name[0])fw_text(cx,334,cfx_name,14,cfx_on>0?0xffffff:0xcccccc);
}
/* ---- The SETTINGS list (settings-ui.h), over the whole picture: the touch bridge keeps its state, this draws it. */
static void fw_text_left(int x,int cy,const char *s,int cap,uint32_t c){fw_text(x+label_get(s,cap)->w/2,cy,s,cap,c);}
/* The About window. The controller is the USB sound card that also has MIDI, under the name it gives itself. */
enum {AB_VERSION,AB_FIRMWARE,AB_CONTROLLER,AB_NETWORK,AB_UPTIME,AB_N};
static char about[AB_N][48];
static void about_poll(void){
 FILE *f;char l[160];const char *v=getenv("RX3_VERSION");
 snprintf(about[AB_VERSION],sizeof about[0],"%s",v&&*v?v:"unknown");strcpy(about[AB_FIRMWARE],"1.19");
 strcpy(about[AB_CONTROLLER],"not connected");
 if((f=fopen("/proc/asound/cards","r"))){
  while(fgets(l,sizeof l,f)){int n;char p[48];char *u=strstr(l,"]: USB-Audio - ");if(!u||sscanf(l,"%d",&n)!=1)continue;
   snprintf(p,sizeof p,"/proc/asound/card%d/midi0",n);if(access(p,F_OK))continue;
   u+=15;u[strcspn(u,"\n")]=0;snprintf(about[AB_CONTROLLER],sizeof about[0],"%.40s",u);break;}
  fclose(f);}
 strcpy(about[AB_NETWORK],"not connected");
 struct ifaddrs *all,*a;if(!getifaddrs(&all)){
  for(a=all;a;a=a->ifa_next)if(a->ifa_addr&&a->ifa_addr->sa_family==AF_INET&&(a->ifa_flags&IFF_RUNNING)&&(a->ifa_name[0]=='e'||a->ifa_name[0]=='w')){   /* eth0, end0, wlan0... */
   inet_ntop(AF_INET,&((struct sockaddr_in*)a->ifa_addr)->sin_addr,about[AB_NETWORK],sizeof about[0]);break;}
  freeifaddrs(all);}
 double up=0;if((f=fopen("/proc/uptime","r"))){if(fscanf(f,"%lf",&up)!=1)up=0;fclose(f);}
 long m=(long)(up/60);if(m<60)snprintf(about[AB_UPTIME],sizeof about[0],"%ld min",m);else snprintf(about[AB_UPTIME],sizeof about[0],"%ld h %02ld min",m/60,m%60);}
/* The blocks on top of the list: the SoC's temperature, and the CPU (all cores together) and memory in use. Read once a
   second and only while the list is open; -1 is "not known", as the CPU is for the first half second. */
#define TEMP_WARM 75          /* the status badge's limits: from 80 C a Pi 4 slows itself down */
#define TEMP_HOT 80
static int meter_temp=-1,meter_cpu=-1,meter_ram=-1;
static void meters_poll(int open){
 static int running;static long next;static unsigned long long busy0,total0;
 if(!open){running=0;return;}
 long t=now_us();if(running&&t<next)return;
 FILE *f;int mc=0;const char *p=getenv("RX3_TEMP_FILE");   /* set by the PC emulator: a PC's sensor is elsewhere */
 meter_temp=-1;if((f=fopen(p&&*p?p:"/sys/class/thermal/thermal_zone0/temp","r"))){if(fscanf(f,"%d",&mc)==1)meter_temp=(mc+500)/1000;fclose(f);}
 unsigned long long v[8]={0},total=0,busy;
 if((f=fopen("/proc/stat","r"))){if(fscanf(f,"cpu %llu %llu %llu %llu %llu %llu %llu %llu",v,v+1,v+2,v+3,v+4,v+5,v+6,v+7)!=8)memset(v,0,sizeof v);fclose(f);}
 for(int i=0;i<8;i++)total+=v[i];busy=total-v[3]-v[4];   /* without idle and waiting for the disk */
 meter_cpu=running&&total>total0&&busy>=busy0?(int)((busy-busy0)*100/(total-total0)):-1;if(meter_cpu>100)meter_cpu=100;
 busy0=busy;total0=total;
 meter_ram=-1;if((f=fopen("/proc/meminfo","r"))){char l[128];long all=0,avail=-1;
  while(fgets(l,sizeof l,f)){sscanf(l,"MemTotal: %ld",&all);sscanf(l,"MemAvailable: %ld",&avail);}
  fclose(f);if(all>0&&avail>=0)meter_ram=(int)((all-avail)*100/all);}
 about_poll();next=t+(running?1000000:500000);running=1;}
static void meters_draw(int y){
 static const char *name[3]={"TEMPERATURE","CPU","RAM"};int v[3]={meter_temp,meter_cpu,meter_ram},w=(SET_W-2*SET_GAP)/3,h=SET_METERS_H-SET_GAP;
 for(int i=0;i<3;i++){int x=SET_X+i*(w+SET_GAP);char t[16];
  fw_box(x,y,w,h,0x181818);fw_text_left(x+24,y+26,name[i],12,0x9a9a9a);
  if(v[i]<0)strcpy(t,"--");else snprintf(t,sizeof t,i?"%d%%":"%d \260C",v[i]);   /* 260: the degree sign */
  fw_text_left(x+24,y+68,t,26,0xffffff);
  if(i){int bw=w-48;fw_box(x+24,y+h-14,bw,4,0x393c39);if(v[i]>0)fw_box(x+24,y+h-14,bw*v[i]/100,4,UI_BLUE);}
  else if(v[0]>=0){int hot=v[0]>=TEMP_HOT,warm=v[0]>=TEMP_WARM,pw=130;
   fw_box(x+w-24-pw,y+46,pw,44,hot?0xc82828:warm?0xe0a000:0x2e7d32);fw_text(x+w-24-pw/2,y+68,hot?"HOT":warm?"WARM":"NORMAL",14,0xffffff);}}}
/* What rx3-bt.py says, for the list's Bluetooth row and for its window; read while SETTINGS is open. */
static struct bt_view bt;
static int bt_dot;          /* which of the three dots is lit while rx3-bt.py works */
static void bt_poll(int open){
 static long next;static int was;long t;if(!open){next=0;return;}t=now_us();
 bt_dot=open==4&&(bt.busy||bt.connecting[0])?(int)(t/300000%3):0;
 if(t<next&&open==was)return;
 was=open;next=t+(open==4?250000:1000000);
 if(!bt_read(RX3_ROOT_PATH "/tmp/rx3-bt",&bt))snprintf(bt.status,sizeof bt.status,"Bluetooth is not available");}
static int rec_blink;       /* the red dot beside STOP, half a second on and off */
static unsigned set_hash(const struct ui_state *st){   /* of all that shows; also wakes the main loop */
 bt_poll(st->set_open);
 meters_poll(st->set_open);if(!st->set_open)return 0;
 unsigned h=2166136261u;const unsigned char *p=(const unsigned char*)&st->set_open,*e=(const unsigned char*)(st+1);
 while(p<e)h=(h^*p++)*16777619u;
 for(int i=0;i<AB_N;i++)for(const char *c=about[i];*c;c++)h=(h^(unsigned char)*c)*16777619u;
 h=(h^(unsigned)bt_dot)*16777619u;
 {int r=0;while(set_items[r].action!=DO_REC)r++;rec_blink=st->set_open==1&&st->set_text[r][0]=='S'&&st->set_text[r][2]=='O'?(int)(now_us()/500000&1):0;}h=(h^(unsigned)rec_blink)*16777619u;
 for(size_t i=0;i<sizeof bt;i++)h=(h^((const unsigned char*)&bt)[i])*16777619u;
 h=(h^st->hold_progress)*16777619u;h=(h^(unsigned)(meter_temp+1)^(unsigned)(meter_cpu+1)<<10^(unsigned)(meter_ram+1)<<20)*16777619u;return h?h:1;}
/* A button that is held: its own text, or the progress while the finger is on it. */
static void set_hold_button(int x,int y,int w,int h,int held,int pct,uint32_t face,const char *t,const char *sub){
 if(held)fw_hold(x,y,w,h,pct,t,16);
 else{fw_button(x,y,w,h,face,face!=UI_BLUE);fw_text(x+w/2,y+h/2-(sub?9:0),t,16,0xffffff);if(sub)fw_text(x+w/2,y+h/2+16,sub,11,0xffffff);}}
static void about_draw(const struct ui_state *st){
 static const char *name[AB_N]={"Version","Player firmware","Controller","Network address","Time since power-on"};
 int x=ABOUT_X,y=ABOUT_Y,w=ABOUT_W,h=ABOUT_H,mid=x+w/2,qx=x+40,qy=y+214,q=6,qs=(ABOUT_QR_N+8)*q,rx=qx+qs+40,rr=x+w-40;
 for(int i=0;i<FW_W*FW_H;i++)comp[i]=(comp[i]>>2)&0x3f3f3f;   /* the list, dimmed */
 fw_box(x-1,y-1,w+2,h+2,UI_EDGE);fw_box(x,y,w,h,0x000000);
 int lx=mid-ABOUT_LOGO_W/2,n=0;
 for(const char *c=about_logo;*c;c+=2){int v=(c[0]<='9'?c[0]-'0':c[0]-'a'+10)*17;
  for(int k=c[1]-'a'+1;k>0;k--,n++)if(v)comp[(size_t)(y+44+n/ABOUT_LOGO_W)*FW_W+lx+n%ABOUT_LOGO_W]=(uint32_t)v*0x010101u;}
 fw_text(mid,y+146,"by Frederico Gasparini",11,0xffffff);
 fw_text(mid,y+174,"github.com/fredericogasparini/deckberry",10,0x4aa8ff);
 fw_box(qx,qy,qs,qs,0xffffff);
 for(int r=0;r<ABOUT_QR_N;r++)for(int c=0;c<ABOUT_QR_N;c++)if(about_qr[r]>>(ABOUT_QR_N-1-c)&1)fw_box(qx+(c+4)*q,qy+(r+4)*q,q,q,0x000000);
 for(int i=0;i<AB_N;i++){int cy=qy+22+i*44;
  if(i)fw_box(rx,cy-22,rr-rx,1,0x313031);
  fw_text_left(rx,cy,name[i],14,0x9a9a9a);fw_text(rr-label_get(about[i],15)->w/2,cy,about[i],15,0xffffff);}
 fw_text(mid,y+h-94,"Public source code. A non-commercial hobby project.",10,UI_INK);
 fw_text(mid,y+h-70,"Based on the work of mikayla-fox and mutlisensor. All credits are in the README.",9,0x9a9a9a);
 fw_text(mid,y+h-49,"The RMX is under the Mozilla Public License 2.0.",9,0x9a9a9a);
 fw_text(mid,y+h-28,"Not affiliated with the manufacturer of the player or of the controller.",9,0x9a9a9a);
 uint32_t face=st->set_zone==SZ_CLOSE?UI_DOWN:UI_FILL;fw_button(ABOUT_CLOSE_X,y+12,SET_CLOSE_W,48,face,1);fw_icon(ABOUT_CLOSE_X+11,y+12,48,48,IC_CLOSE,UI_INK,face);}
static void bt_button(int x,int y,int w,int down,const char *t){
 fw_button(x,y,w,BT_BUTTON_H,down?UI_DOWN:UI_FILL,1);fw_text(x+w/2,y+BT_BUTTON_H/2,t,16,0xffffff);}
/* A waste bin on a button, for "forget". */
static void bt_bin(int x,int y,int down){
 uint32_t face=down?UI_DOWN:UI_FILL;fw_button(x,y,SET_CLOSE_W,BT_BUTTON_H,face,1);
 int cx=x+SET_CLOSE_W/2,cy=y+BT_BUTTON_H/2;
 fw_box(cx-5,cy-14,10,3,UI_INK);fw_box(cx-13,cy-11,26,3,UI_INK);fw_box(cx-10,cy-5,20,19,UI_INK);
 fw_box(cx-5,cy-2,3,13,face);fw_box(cx+2,cy-2,3,13,face);}
static void bt_dots(int x,int cy){for(int k=0;k<3;k++)fw_box(x+k*18,cy-4,9,9,k==bt_dot?0xffffff:0x5a5d5a);}
static void bt_draw(const struct ui_state *st){
 for(int i=0;i<FW_W*FW_H;i++)comp[i]=(comp[i]>>2)&0x3f3f3f;   /* the list, dimmed */
 fw_box(BT_X-1,BT_Y-1,BT_W+2,BT_H+2,UI_EDGE);fw_box(BT_X,BT_Y,BT_W,BT_H,0x000000);
 fw_text_left(BT_ROW_X,BT_Y+38,"Bluetooth speaker",19,0xffffff);
 if(bt.mine)fw_text_left(BT_ROW_X,BT_LIST_Y+20,"MY DEVICES",12,0x9a9a9a);
 {int hy=bt_other_head_y(&bt)+20;fw_text_left(BT_ROW_X,hy,"OTHER DEVICES",12,0x9a9a9a);
  if(bt.busy)bt_dots(BT_ROW_X+label_get("OTHER DEVICES",12)->w+16,hy);}
 for(int i=0;i<bt.n;i++){int y=bt_row_y(&bt,i),cy=y+SET_ROW_H/2-2,on=st->set_item==i,paired=i<bt.mine,here=bt.dev[i].flag=='C';
  int sx=BT_ROW_X+BT_ROW_W-BT_SIDE_W,bin=paired&&!here;
  fw_box(BT_ROW_X,y,BT_ROW_W,SET_ROW_H-6,on&&st->set_zone==SZ_BT_ROW?UI_DOWN:0x181818);
  if(here)fw_box(BT_ROW_X,y,6,SET_ROW_H-6,UI_BLUE);
  fw_text_left(BT_ROW_X+24,cy,bt.dev[i].name,17,UI_INK);
  /* The row does the one thing there is to do (connect or disconnect); the bin forgets. */
  const char *what=here?"DISCONNECT":"CONNECT";
  int end=(bin?sx:BT_ROW_X+BT_ROW_W)-24;
  if(!strcmp(bt.dev[i].mac,bt.connecting))bt_dots(end-45,cy);
  else fw_text_left(end-label_get(what,14)->w,cy,what,14,0x9a9a9a);
  if(bin)bt_bin(sx+8,y+7,on&&st->set_zone==SZ_BT_SIDE);}
 bt_button(BT_REFRESH_X,BT_BUTTON_Y,BT_BUTTON_W,st->set_zone==SZ_BT_REFRESH,"REFRESH");
 if(bt.status[0])fw_text_left(BT_REFRESH_X+BT_BUTTON_W+24,BT_BUTTON_Y+BT_BUTTON_H/2,bt.status,14,0x9a9a9a);   /* only what failed */
 uint32_t face=st->set_zone==SZ_CLOSE?UI_DOWN:UI_FILL;fw_button(BT_CLOSE_X,BT_Y+12,SET_CLOSE_W,48,face,1);fw_icon(BT_CLOSE_X+11,BT_Y+12,48,48,IC_CLOSE,UI_INK,face);}
static int rec_writable(const char *dev){   /* dev: the Recording device row, "USB1" / "USB2"; usb-attach.sh makes the mark */
 char p[160];if(strncmp(dev,"USB",3))return 1;
 snprintf(p,sizeof p,RX3_ROOT_PATH "/tmp/rx3-labels/usb%c.rw",dev[3]);return !access(p,F_OK);}
static const char *rec_label(int port){
 static char l[24];char p[160];snprintf(p,sizeof p,RX3_ROOT_PATH "/tmp/rx3-labels/usb%d",port);FILE *f=fopen(p,"r");l[0]=0;
 if(f){if(!fgets(l,sizeof l,f))l[0]=0;fclose(f);l[strcspn(l,"\n")]=0;}
 char *o=l;for(char *c=l;*c;c++)if((*c&0xfe)==0xc2&&(c[1]&0xc0)==0x80){*o++=(char)(*c<<6|(c[1]&0x3f));c++;}else *o++=*c;   /* UTF-8 to Latin-1 */
 *o=0;return l;}
static void settings_draw(const struct ui_state *st){
 int bar=st->set_changed!=0||st->set_open==2,scroll=set_clamp(st->set_scroll,bar),bottom=set_bottom(bar);
 fw_box(0,0,FW_W,FW_H,0x000000);
 for(int i=0;i<SET_N;i++){const struct set_item *s=&set_items[i];int y=set_item_y(i,scroll),h=set_item_h(i),cy=y+h/2,on=st->set_item==i&&st->set_open==1;
  if(y+h<=SET_HEAD_H||y>=bottom)continue;
  if(s->kind==SET_METERS){meters_draw(y);continue;}
  if(s->kind==SET_SECTION){fw_text_left(32,cy+3,s->label,12,0x9a9a9a);continue;}
  int changed=(st->set_changed>>i)&1,bx=SET_BOX_X,by=y+7,bh=h-15;
  fw_box(SET_X,y,SET_W,h,s->kind==SET_LINK&&on?UI_DOWN:0x181818);fw_box(SET_X,y+h-1,SET_W,1,0x313031);
  if(changed)fw_box(SET_X,y,6,h-1,UI_BLUE);
  fw_text_left(40,cy,s->label,17,UI_INK);
  if(s->action==DO_BT&&bt.link[0])
   fw_text_left(SET_X+SET_W-76-label_get(bt.link,14)->w,cy,bt.link,14,!strcmp(bt.link,"CONNECTED")?0x4aa8ff:0x9a9a9a);
  if(s->kind==SET_LINK)fw_icon(SET_X+SET_W-60,y+10,48,48,IC_NEXT,UI_INK,on?UI_DOWN:0x181818);
  else if(s->kind==SET_BUTTON){char t[SET_TEXT];memcpy(t,st->set_text[i],SET_TEXT);t[SET_TEXT-1]=0;
   fw_button(bx,by,SET_BOX_W,bh,on?UI_DOWN:UI_FILL,1);fw_text(bx+SET_BOX_W/2,cy,t,16,0xffffff);
   if(s->action==DO_REC){const char *w=getenv("RX3_USB_WRITE"),*why; why="Turn on Save cues to USB first";
    if(w&&!strcmp(w,"1"))why=rec_writable(st->set_text[i-1])?"":"This stick cannot be written";
    if(!strcmp(t,"STOP")){if(rec_blink)for(int k=-9;k<=9;k++){int half=0;while((half+1)*(half+1)+k*k<=90)half++;fw_box(bx+38-half,cy+k,2*half+1,1,0xe03030);}}
    else if(why[0])fw_text_left(bx-20-label_get(why,14)->w,cy,why,14,0x9a9a9a);}}
  else if(s->kind==SET_HOLD)set_hold_button(bx,by,SET_BOX_W,bh,on,st->hold_progress,UI_FILL,s->names[0],0);
  else{uint32_t edge=changed?UI_BLUE:0x5a5d5a;char t[SET_TEXT];memcpy(t,st->set_text[i],SET_TEXT);t[SET_TEXT-1]=0;
   fw_box(bx,by,SET_BOX_W,bh,edge);fw_box(bx+1,by+1,SET_BOX_W-2,bh-2,0x000000);
   for(int k=0;k<2;k++){int down=on&&st->set_zone==(k?SZ_NEXT:SZ_PREV),ix=k?bx+SET_BOX_W-53:bx+1;uint32_t face=down?UI_DOWN:0x000000;
    if(down)fw_box(ix,by+1,52,bh-2,face);fw_icon(ix+2,by+3,48,48,k?IC_NEXT:IC_PREV,UI_INK,face);}
   fw_text(bx+SET_BOX_W/2,cy,t,16,0xffffff);
   if(s->action==DO_REC_DEV&&t[0]=='U'){const char *name=rec_label(t[3]-'0');   /* the stick's volume label */
    if(name[0])fw_text_left(bx-20-label_get(name,14)->w,cy,name,14,0x9a9a9a);}}}
 /* Where the list is, then what the rows scroll under: the header and the bar. */
 if(set_scroll_max(bar)){int v=bottom-SET_HEAD_H-8,n=v*v/set_total();fw_box(1262,SET_HEAD_H+4,8,v,0x181818);
  fw_box(1262,SET_HEAD_H+4+(v-n)*scroll/set_scroll_max(bar),8,n,0x9a9a9a);}
 fw_box(0,0,FW_W,SET_HEAD_H,0x181818);fw_text_left(32,SET_HEAD_H/2,"SETTINGS",19,0xffffff);
 {uint32_t face=st->set_zone==SZ_CLOSE&&st->set_open==1?UI_DOWN:UI_FILL;fw_button(SET_CLOSE_X,10,SET_CLOSE_W,48,face,1);fw_icon(SET_CLOSE_X+11,10,48,48,IC_CLOSE,UI_INK,face);}
 if(!bar)return;
 fw_box(0,bottom,FW_W,SET_BAR_H,UI_FILL);fw_box(0,bottom,FW_W,3,UI_BLUE);
 if(st->set_open==2){fw_text(FW_W/2,bottom+SET_BAR_H/2,"Restarting the player...",17,0xffffff);return;}
 fw_text_left(32,bottom+SET_BAR_H/2,"Restart the player to apply the changes",16,0xffffff);
 fw_button(SET_DISCARD_X,bottom+16,SET_DISCARD_W,64,st->set_zone==SZ_DISCARD?UI_DOWN:0x181818,1);fw_text(SET_DISCARD_X+SET_DISCARD_W/2,bottom+48,"DISCARD",16,UI_INK);
 set_hold_button(SET_RESTART_X,bottom+16,SET_RESTART_W,64,st->set_zone==SZ_RESTART,st->hold_progress,UI_BLUE,"RESTART","hold 2 s");
}
/* Bands of firmware rows the UI can cover, for redraws when it changes. */
static void ui_mark(void){
 for(int y=0;y<UI_BAR_Y+UI_BAR_H+2;y++)rowdirty[y]=1;
 for(int y=UI_STRIP_Y;y<FW_H;y++)rowdirty[y]=1;
 int x,yy,w,h;ui_eject_rect(&x,&yy,&w,&h);for(int y=yy;y<yy+h;y++)rowdirty[y]=1;
}
static void ui_frame(int took,int all,const struct ui_state *st){
 if(took){ui_scr=rx3_screen((const unsigned char*)prev);ui_slot=ui_scr==SCR_SOURCE?ui_row_slot(ui_source_row((const unsigned char*)prev)):0;}
 unsigned long long sig=(unsigned)ui_scr|(unsigned)ui_slot<<4|(unsigned long long)(st->pressed&0x3ff)<<8|(unsigned long long)(st->hold_progress&0x7f)<<18|
  (unsigned long long)((unsigned)(st->ui_nav+1)&15)<<25|(unsigned long long)status_code<<29|(unsigned long long)(status_temp&0xff)<<32;
 if(sig!=ui_last||all){ui_mark();db_mark();ui_last=sig;}
 if(cfx_poll())fx_mark();
 if(db_poll()){db_mark();fx_mark();}
 if(band_dirty(FX_Y,FX_H))fx_mark();      /* the player redrew part of the panel: draw all of ours again */
 /* SETTINGS covers the picture: the player goes on underneath, but only a change in the list is drawn. */
 {static unsigned last;unsigned now=set_hash(st);if(now||last)memset(rowdirty,now!=last||all||sig!=ui_shown,sizeof rowdirty);
  last=now;ui_shown=sig;set_shown=now!=0;}
 if(set_shown){if(rowdirty[0]){settings_draw(st);if(st->set_open==3)about_draw(st);if(st->set_open==4)bt_draw(st);}}
 else for(int y=0;y<FW_H;y++)if(rowdirty[y])memcpy(comp+(size_t)y*FW_W,prev+(size_t)y*FW_W,FW_W*4);
 int active=set_shown?UI_MENU:ui_nav_active(ui_scr,st->ui_nav),x,y,w,h;
 /* The bar's backing: the header's own colour (taken right of the bar, left of INFO), so nothing it covers (timers,
    result count) peeks through the gaps between the buttons. Backing and buttons are redrawn together. */
 if(!L.nw&&ui_bar_rect(ui_scr,0,&x,&y,&w,&h)&&band_dirty(UI_BAR_Y-2,UI_BAR_H+4)){
  fw_box(UI_BAR_LEFT-2,UI_BAR_Y-2,UI_BAR_RIGHT-UI_BAR_LEFT+4,UI_BAR_H+4,set_shown?0x181818:prev[2*FW_W+UI_BAR_RIGHT+4]&0xffffff);
  for(int k=0;k<UI_BAR_N;k++){ui_bar_rect(ui_scr,k,&x,&y,&w,&h);
   int i=ui_bar_item[k],down=(st->pressed>>i)&1,on=i==active;uint32_t face=on?UI_BLUE:down?UI_DOWN:UI_FILL;
   fw_button(x,y,w,h,face,!on);fw_icon(x,y,w,h,i,on?0xffffff:UI_INK,face);}}
 if(set_shown){if(!L.nw)strip_draw();return;}
 if(ui_scr==SCR_SOURCE&&ui_slot){ui_eject_rect(&x,&y,&w,&h);
  if(band_dirty(y,h)){char t[32];snprintf(t,sizeof t,"EJECT USB%d  HOLD 2 s",ui_slot);
   if((st->pressed>>UI_EJECT)&1)fw_hold(x,y,w,h,st->hold_progress,t,18);
   else{fw_button(x,y,w,h,UI_FILL,1);fw_text(x+w/2,y+h/2,t,18,UI_INK);}}}
 fx_draw();
 db_draw();
 if(!L.nw)strip_draw();
}
/* ---- Status badge at the foot of the side column (without one: a thin strip along the bottom of the picture):
   empty while all is well, otherwise the worst problem, read every 2 s. AUDIO STOP: the firmware's audio thread stopped writing (the shim writes "stopped" to <chroot>/tmp/rx3-audio;
   the watchdog restarts the player unless RX3_AUTO_RESTART=0). LOW POWER / THROTTLED: bits 0 (under-voltage now)
   and 2 (throttled now) of the Pi firmware's get_throttled. HOT: the SoC at 75 C or more, red from 80 C, where a
   Pi 4 starts throttling. RX3_STATUS_TEST=audio|power|throttled|warm|hot shows one, to check the look. */
enum {ST_OK,ST_WARM,ST_HOT,ST_THROTTLED,ST_POWER,ST_AUDIO};
static long status_next;
static int status_poll(void){
 long t=now_us();if(t<status_next)return 0;status_next=t+2000000;
 int code=ST_OK,mc=0;
 {FILE *f=fopen("/sys/class/thermal/thermal_zone0/temp","r");if(f){if(fscanf(f,"%d",&mc)!=1)mc=0;fclose(f);}}
 if(mc>=TEMP_WARM*1000)code=mc>=TEMP_HOT*1000?ST_HOT:ST_WARM;
 {FILE *f=fopen("/sys/devices/platform/soc/soc:firmware/get_throttled","r");unsigned th=0;
  if(f){if(fscanf(f,"%x",&th)!=1)th=0;fclose(f);}
  if(th&4)code=ST_THROTTLED;if(th&1)code=ST_POWER;}
 {char a[16]={0};FILE *f=fopen(RX3_ROOT_PATH "/tmp/rx3-audio","r");if(f){if(fscanf(f,"%15s",a)!=1)a[0]=0;fclose(f);}
  if(!strcmp(a,"stopped"))code=ST_AUDIO;}
 const char *e=getenv("RX3_STATUS_TEST");
 if(e&&*e){static const char *n[]={"","warm","hot","throttled","power","audio"};for(int i=1;i<6;i++)if(!strcmp(e,n[i]))code=i;if(!mc)mc=81000;}
 int temp=code==ST_WARM||code==ST_HOT?mc/1000:0;
 if(code==status_code&&temp==status_temp)return 0;
 if(code!=status_code)fprintf(stderr,"presenter: status %s\n",(const char*[]){"ok","warm","hot","throttled","under-voltage","audio stopped"}[code]);
 status_code=code;status_temp=temp;return 1;}
static void status_draw(void){
 int x,y,w,h;if(!ui_col_status_rect(&L,&x,&y,&w,&h))return;
 box(x,y,w,h,0x000000);if(status_code==ST_OK)return;
 uint32_t bg=status_code==ST_WARM?0xe0a000:0xc82828;box(x,y,w,h,bg);
 char t1[8],t2[8];
 switch(status_code){
  case ST_AUDIO:strcpy(t1,"AUDIO");strcpy(t2,"STOP");break;
  case ST_POWER:strcpy(t1,"LOW");strcpy(t2,"POWER");break;
  case ST_THROTTLED:strcpy(t1,"CPU");strcpy(t2,"SLOW");break;
  default:strcpy(t1,"HOT");snprintf(t2,sizeof t2,"%dC",status_temp);}
 int size=h*22/100;if(size<7)size=7;   /* capital height */
 text_into(chrome,L.LW,L.LW,L.LH,x+w/2,y+h*3/10,t1,size,0xffffff);
 text_into(chrome,L.LW,L.LW,L.LH,x+w/2,y+h*7/10,t2,size,0xffffff);}
/* Without a side column: the strip, drawn into the firmware picture (so it scales with it) over its bottom rows. */
static void strip_draw(void){
 if(status_code==ST_OK||!band_dirty(UI_STRIP_Y,UI_STRIP_H))return;
 fw_box(0,UI_STRIP_Y,FW_W,UI_STRIP_H,status_code==ST_WARM?0xe0a000:0xc82828);
 char t[24];
 switch(status_code){
  case ST_AUDIO:strcpy(t,"AUDIO STOP");break;
  case ST_POWER:strcpy(t,"LOW POWER");break;
  case ST_THROTTLED:strcpy(t,"CPU SLOW");break;
  default:snprintf(t,sizeof t,"HOT %dC",status_temp);}
 fw_text(FW_W/2,UI_STRIP_Y+UI_STRIP_H/2,t,8,0xffffff);}
/* Side column (pi-controls.h): drawn into the chrome at the panel's resolution, redrawn when the lit or pressed
   button or the status badge changes. Returns 1 when it changed (the caller then refreshes the rows). */
static int col_draw(const struct ui_state *st){
 static unsigned last=~0u;if(!L.nw)return 0;
 int active=st->set_open?UI_MENU:ui_nav_active(ui_scr,st->ui_nav);status_poll();
 unsigned sig=(unsigned)(active+1)|(st->pressed&0x3ff)<<4|(unsigned)status_code<<14|(unsigned)status_temp<<17;
 if(sig==last)return 0;last=sig;
 for(int k=0;k<UI_COL_N;k++){int x,y,w,h,i=ui_col_item[k];ui_col_rect(&L,k,&x,&y,&w,&h);
  int on=i==active,down=(st->pressed>>i)&1;uint32_t face=on?UI_BLUE:down?UI_DOWN:UI_FILL;
  box(x,y,w,h,face);if(!on){box(x,y,w,1,UI_EDGE);box(x,y+h-1,w,1,UI_EDGE);box(x,y,1,h,UI_EDGE);box(x+w-1,y,1,h,UI_EDGE);}
  icon_into(chrome,L.LW,x,y,w,h,i,on?0xffffff:UI_INK,face,w/40.0);}
 status_draw();
 return 1;
}
/* RX3_FILTER=area / area-sharp (scale-kernel.h): separable kernels, vertical then horizontal, per changed row. */
static int area_mode;static struct sk_tap *hk,*vk;
static void scale_area(void){
 static int ar[FW_W],ag[FW_W],ab[FW_W];
 for(int j=0;j<L.ch;j++){
  if(!outdirty[L.cy+j])continue;
  const struct sk_tap *v=&vk[j];
  for(int x=0;x<FW_W;x++){ar[x]=ag[x]=ab[x]=0;}
  for(int t=0;t<v->n;t++){const uint32_t *r=comp+(size_t)(v->start+t)*FW_W;int w=v->w[t];
   for(int x=0;x<FW_W;x++){uint32_t c=r[x];ar[x]+=w*(int)((c>>16)&255);ag[x]+=w*(int)((c>>8)&255);ab[x]+=w*(int)(c&255);}}
  uint32_t *out=canvas+(size_t)(L.cy+j)*L.LW+L.cx;
  for(int i=0;i<L.cw;i++){const struct sk_tap *h=&hk[i];long r=0,g=0,b=0;
   for(int t=0;t<h->n;t++){int w=h->w[t],x=h->start+t;r+=(long)w*ar[x];g+=(long)w*ag[x];b+=(long)w*ab[x];}
   const long half=1L<<(2*SK_BITS-1);r=(r+half)>>(2*SK_BITS);g=(g+half)>>(2*SK_BITS);b=(b+half)>>(2*SK_BITS);
   if(r<0)r=0;if(r>255)r=255;if(g<0)g=0;if(g>255)g=255;if(b<0)b=0;if(b>255)b=255;
   out[i]=(uint32_t)(r<<16|g<<8|b);}
 }
}
/* Scale the changed rows of the frame into the content rectangle of the canvas. Per output row: a vertical blend of
   two source rows across the full width (a plain elementwise loop the compiler vectorises), then the horizontal
   pass from that row. Both walk memory in order, so the source streams through the cache once. */
static void scale_into_canvas(void){
 if(area_mode){scale_area();return;}
 static uint32_t vrow[FW_W], aa_row[FW_W];
 for(int j=0;j<L.ch;j++){
  if(!outdirty[L.cy+j])continue;
  const uint32_t *r0=comp+(size_t)sy0[j]*FW_W,*r1=r0+FW_W,*row=r0;unsigned wy=fy[j];
  if(wy==256)row=r1;else if(wy){for(int x=0;x<FW_W;x++)vrow[x]=blend(r0[x],r1[x],wy);row=vrow;}
  // Smooth horizontally before downscaling to reduce brightness flicker.
  aa_row[0]=blend(row[0],row[1],64);
  for(int x=1;x<FW_W-1;x++)
   aa_row[x]=blend(blend(row[x-1],row[x+1],128),row[x],128);
  aa_row[FW_W-1]=blend(row[FW_W-1],row[FW_W-2],64);
  hpass(aa_row,canvas+(size_t)(L.cy+j)*L.LW+L.cx);
 }
}
/* Everything outside the content rectangle comes from the pre-drawn chrome (side column, letterbox). */
static void restore_chrome(void){
 for(int y=0;y<L.LH;y++){if(!outdirty[y])continue;uint32_t *c=canvas+(size_t)y*L.LW;const uint32_t *k=chrome+(size_t)y*L.LW;
  if(y<L.cy||y>=L.cy+L.ch){memcpy(c,k,(size_t)L.LW*4);continue;}
  if(L.cx)memcpy(c,k,(size_t)L.cx*4);int e=L.cx+L.cw;if(e<L.LW)memcpy(c+e,k+e,(size_t)(L.LW-e)*4);}
}
/* Pointer arrow, 16x22, in logical space. */
static unsigned char arrow[22][16];
static void draw_cursor(int cx,int cy){
 for(int y=0;y<22;y++)for(int x=0;x<16;x++){if(!arrow[y][x])continue;int px=cx+x,py=cy+y;
  if(px<0||px>=L.LW||py<0||py>=L.LH)continue;canvas[(size_t)py*L.LW+px]=arrow[y][x]==1?0x000000:0xffffff;}
}
static inline void put(unsigned char *line,int px,uint32_t c,int bpp16){
 if(bpp16)((uint16_t*)line)[px]=(uint16_t)(((c>>8)&0xf800)|((c>>5)&0x07e0)|((c>>3)&0x001f));else((uint32_t*)line)[px]=c;}
/* Canvas (upright) -> panel rows, for the bands of rows that changed. Rotations 90/270 are a transpose, done
   in 32x32 tiles so every cache line fetched from the canvas is used up before it is evicted, and with NEON
   4x4 transposes inside each tile where the target is 32-bit. */
/* One canvas row to a 16-bit panel row. A loop of its own, with no branch inside, so the compiler vectorises it
   (NEON on the Pi): a 16-bit framebuffer is what the Pi 4's HDMI usually gets. */
static void row_to_565(uint16_t *restrict o,const uint32_t *restrict c,int n){
 for(int i=0;i<n;i++){uint32_t v=c[i];o[i]=(uint16_t)(((v>>8)&0xf800)|((v>>5)&0x07e0)|((v>>3)&0x001f));}}
static void rotate_out(unsigned char *back,int W,int H,int pitch,int bpp16){
 if(L.rot==0||L.rot==180){
  for(int py=0;py<H;py++){int ly=L.rot?L.LH-1-py:py;if(!outdirty[ly])continue;unsigned char *line=back+(size_t)py*pitch;const uint32_t *row=canvas+(size_t)ly*L.LW;
   if(L.rot==0){if(bpp16)row_to_565((uint16_t*)line,row,W);else memcpy(line,row,(size_t)W*4);}
   else for(int px=0;px<W;px++)put(line,px,row[L.LW-1-px],bpp16);}
  return;}
 enum{T=32};
 for(int lyb=0;lyb<L.LH;lyb+=T){
  int ye=lyb+T<L.LH?lyb+T:L.LH,any=0;for(int y=lyb;y<ye;y++)any|=outdirty[y];if(!any)continue;
  for(int lxb=0;lxb<L.LW;lxb+=T){int xe=lxb+T<L.LW?lxb+T:L.LW;
#ifdef HAVE_NEON
   if(!bpp16&&xe-lxb==T&&ye-lyb==T){
    for(int ly=lyb;ly<ye;ly+=4)for(int lx=lxb;lx<xe;lx+=4){
     const uint32_t *c=canvas+(size_t)ly*L.LW+lx;
     uint32x4_t r0=vld1q_u32(c),r1=vld1q_u32(c+L.LW),r2=vld1q_u32(c+2*L.LW),r3=vld1q_u32(c+3*L.LW);
     uint32x4x2_t t0=vtrnq_u32(r0,r1),t1=vtrnq_u32(r2,r3);
     uint32x4_t col[4]={vcombine_u32(vget_low_u32(t0.val[0]),vget_low_u32(t1.val[0])),vcombine_u32(vget_low_u32(t0.val[1]),vget_low_u32(t1.val[1])),
      vcombine_u32(vget_high_u32(t0.val[0]),vget_high_u32(t1.val[0])),vcombine_u32(vget_high_u32(t0.val[1]),vget_high_u32(t1.val[1]))};
     for(int m=0;m<4;m++){
      if(L.rot==90){uint32_t *line=(uint32_t*)(back+(size_t)(lx+m)*pitch);uint32x4_t v=vrev64q_u32(col[m]);vst1q_u32(line+(L.LH-4-ly),vextq_u32(v,v,2));}
      else{uint32_t *line=(uint32_t*)(back+(size_t)(L.LW-1-lx-m)*pitch);vst1q_u32(line+ly,col[m]);}}}
    continue;}
#endif
   for(int lx=lxb;lx<xe;lx++){int py=L.rot==90?lx:L.LW-1-lx;unsigned char *line=back+(size_t)py*pitch;
    for(int ly=lyb;ly<ye;ly++){int px=L.rot==90?L.LH-1-ly:ly;put(line,px,canvas[(size_t)ly*L.LW+lx],bpp16);}}}
 }
}
/* Back buffer -> panel, only the bands of logical rows that changed: with rotation 90/270 a logical row is a panel
   column, so each band is a span of columns on every panel row; with 0/180 it is a run of whole panel rows. */
static void copy_bands(unsigned char *d,const unsigned char *back,int W,int H,int pitch,int bpp16){
 int bp=bpp16?2:4;
 for(int y=0;y<L.LH;){
  if(!outdirty[y]){y++;continue;}
  int a=y;while(y<L.LH&&outdirty[y])y++;int b=y-1;             /* logical rows a..b changed */
  if(L.rot==90||L.rot==270){int x0=L.rot==90?L.LH-1-b:a,n=(b-a+1)*bp;
   for(int py=0;py<H;py++)memcpy(d+(size_t)py*pitch+x0*bp,back+(size_t)py*pitch+x0*bp,n);}
  else{int p0=L.rot==180?L.LH-1-b:a;memcpy(d+(size_t)p0*pitch,back+(size_t)p0*pitch,(size_t)(b-a+1)*pitch);}
 }
 (void)W;
}
/* Present right after the panel's vertical blank so the copy runs ahead of the scanout; boards whose driver has
   no vsync ioctl, or whose ioctl returns at once, get a timer at the configured rate instead. */
static int vsync_ok=1,fps=60;static long period,next_tick;
static int open_display_crtc(int framebuffer, unsigned int *crtc_index){
 struct stat info;
 char fb_link[128], fb_device_path[PATH_MAX];
 if(fstat(framebuffer, &info) < 0 || !S_ISCHR(info.st_mode))return -1;
 snprintf(fb_link, sizeof(fb_link), "/sys/dev/char/%u:%u/device",
          major(info.st_rdev), minor(info.st_rdev));
 if(!realpath(fb_link, fb_device_path))return -1;

 glob_t cards = {0};
 int result = -1;
 if(glob("/dev/dri/card[0-9]*", 0, NULL, &cards) == 0){
  for(size_t i = 0; i < cards.gl_pathc; i++){
   const char *path = cards.gl_pathv[i];
   char card_link[128], card_device[PATH_MAX];
   snprintf(card_link, sizeof(card_link), "/sys/class/drm/%s/device", strrchr(path, '/') + 1);
   if(!realpath(card_link, card_device) || strcmp(fb_device_path, card_device))continue;

   int fd = open(path, O_RDWR | O_CLOEXEC);
   if(fd < 0)continue;
   drmModeRes *resources = drmModeGetResources(fd);
   int index = -1;
   if(resources){
    for(int j = 0; j < resources->count_crtcs; j++){
     drmModeCrtc *crtc = drmModeGetCrtc(fd, resources->crtcs[j]);
     int active = crtc && crtc->mode_valid;
     if(crtc)drmModeFreeCrtc(crtc);
     if(!active)continue;
     // A shared framebuffer can have multiple scanout targets. Avoid guessing.
     if(index >= 0){ index = -1; break; }
     index = j;
    }
    drmModeFreeResources(resources);
   }
   if(index >= 0 && index <= 31){
    *crtc_index = (unsigned int)index;
    result = fd;
    fprintf(stderr, "presenter: selected %s CRTC index %u for framebuffer timing\n", path, *crtc_index);
    break;
   }
   close(fd);
  }
 }
 globfree(&cards);
 return result;
}

static void wait_vblank(int dst){
 static int drm_fd = -2;
 static unsigned int crtc_index;
 if(drm_fd == -2){
  drm_fd = open_display_crtc(dst, &crtc_index);
  if(drm_fd < 0){
   fprintf(stderr, "presenter: DRM VBlank unavailable; using software timer\n");
   vsync_ok = 0;
  }
 }
 if(drm_fd >= 0){
  drmVBlank request = {0};
  request.request.type = DRM_VBLANK_RELATIVE |
      ((crtc_index << DRM_VBLANK_HIGH_CRTC_SHIFT) & DRM_VBLANK_HIGH_CRTC_MASK);
  request.request.sequence = 1;
  if(drmWaitVBlank(drm_fd, &request) == 0){
   static int logged;
   if(!logged){
    fprintf(stderr, "presenter: DRM VBlank active, CRTC index %u\n", crtc_index);
    logged = 1;
   }
   return;
  }
  perror("presenter: DRM VBlank wait failed; using software timer");
  close(drm_fd);
  drm_fd = -1;
  vsync_ok = 0;
 }
 long t = now_us();
 next_tick += period;
 if(next_tick < t) next_tick = t;
 if(next_tick > t) usleep(next_tick - t);
}
int main(int argc,char**argv){
 if(argc<2)return 2;
 const char*fbpath=argc>2?argv[2]:fb_device();
 int src=open(argv[1],O_RDWR);if(src<0)src=open(argv[1],O_RDONLY);int dst=open(fbpath,O_RDWR);if(src<0||dst<0){perror(src<0?argv[1]:fbpath);return 1;}
 struct fb_fix_screeninfo f;struct fb_var_screeninfo v;ioctl(dst,FBIOGET_FSCREENINFO,&f);ioctl(dst,FBIOGET_VSCREENINFO,&v);
 if(v.bits_per_pixel!=32&&v.bits_per_pixel!=16){fprintf(stderr,"Need a 16- or 32-bit framebuffer (got %u bpp)\n",v.bits_per_pixel);return 1;}
 int bpp16=v.bits_per_pixel==16,W=v.xres,H=v.yres;
 L=make_layout(W,H,rotation_for(W,H));
 {const char*e=getenv("RX3_FPS");if(e&&atoi(e)>0)fps=atoi(e);}period=1000000L/fps;
 int nearest=0;{const char*e=getenv("RX3_FILTER");if(e&&!strcmp(e,"nearest"))nearest=1;   /* cheaper for slow boards */
  if(e&&!strcmp(e,"area"))area_mode=1;if(e&&!strcmp(e,"area-sharp"))area_mode=2;}   /* sharper: scale-kernel.h */
 struct stat st;if(fstat(src,&st))return 1;
 if(st.st_size<RX3_FB_FILE_BYTES){fprintf(stderr,"presenter: %s has no frame snapshot (fb-frame.h): run mount-rx3.sh\n",argv[1]);return 1;}
 fprintf(stderr,"presenter: %s %dx%d rotate %d -> logical %dx%d, firmware %dx%d at %d,%d (x%.3f, %s)\n",fbpath,W,H,L.rot,L.LW,L.LH,L.cw,L.ch,L.cx,L.cy,L.s,area_mode==2?"area-sharp":area_mode?"area":nearest?"nearest":"bilinear");
 const unsigned char *smap=mmap(0,RX3_FB_FILE_BYTES,PROT_READ,MAP_SHARED,src,0);
 unsigned char *d=mmap(0,f.smem_len,PROT_READ|PROT_WRITE,MAP_SHARED,dst,0);if(smap==MAP_FAILED||d==MAP_FAILED)return 1;
 const uint32_t *snap=(const uint32_t*)(smap+RX3_FB_SNAP);
 volatile const unsigned *seqp=(volatile const unsigned*)(smap+RX3_FB_SEQ);
 volatile const unsigned *rowseq=(volatile const unsigned*)(smap+RX3_FB_ROWSEQ);
 fb_mem=d;fb_size=f.smem_len;signal(SIGTERM,blank_and_exit);signal(SIGINT,blank_and_exit);
 size_t fbsize=(size_t)f.line_length*H;unsigned char *back=malloc(fbsize);
 chrome=malloc(sizeof(uint32_t)*L.LW*L.LH);canvas=malloc(sizeof(uint32_t)*L.LW*L.LH);if(!back||!chrome||!canvas)return 1;
 int sf=open(UI_STATE,O_RDWR|O_CREAT,0600);if(sf<0||ftruncate(sf,sizeof(struct ui_state)))return 1;
 struct ui_state *state=mmap(0,sizeof(*state),PROT_READ|PROT_WRITE,MAP_SHARED,sf,0);if(state==MAP_FAILED)return 1;
 if(state->magic!=UI_STATE_MAGIC)*state=UI_STATE_INIT;
 prev=malloc(RX3_FB_BYTES);comp=malloc(RX3_FB_BYTES);outdirty=malloc(L.LH);if(!prev||!comp||!outdirty)return 1;
 static const char *fonts[]={"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf","/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
  "/usr/share/fonts/truetype/freefont/FreeSans.ttf","/usr/share/fonts/truetype/piboto/Piboto-Regular.ttf","/usr/share/fonts/truetype/crosextra/Carlito-Regular.ttf",0};
 FT_Library ft;if(FT_Init_FreeType(&ft)){fprintf(stderr,"rx3-fb-present: cannot initialise FreeType\n");return 1;}
 const char *chosen=getenv("RX3_FONT");
 if(!chosen||FT_New_Face(ft,chosen,0,&face)){chosen=0;for(int i=0;fonts[i];i++)if(!FT_New_Face(ft,fonts[i],0,&face)){chosen=fonts[i];break;}}
 if(!chosen){fprintf(stderr,"rx3-fb-present: no usable font found. Install one with:\n  sudo apt install fonts-liberation\nOr point RX3_FONT at a .ttf. Looked for:\n");for(int i=0;fonts[i];i++)fprintf(stderr,"  %s\n",fonts[i]);return 1;}
 {TT_OS2 *os2=FT_Get_Sfnt_Table(face,FT_SFNT_OS2);if(os2&&os2->version>=2&&os2->sCapHeight>0&&face->units_per_EM)cap_em=(double)os2->sCapHeight/face->units_per_EM;}
 fprintf(stderr,"presenter: labels in %s\n",chosen);
 box(0,0,L.LW,L.LH,0x000000);unsigned drawn=~0u;
 sx0=malloc(sizeof(int)*L.cw);fx=malloc(sizeof(int)*L.cw);sy0=malloc(sizeof(int)*L.ch);fy=malloc(sizeof(int)*L.ch);
 for(int i=0;i<L.cw;i++){double u=(i+0.5)/L.sx-0.5;if(u<0)u=0;int u0=(int)u;if(u0>FW_W-2)u0=FW_W-2;sx0[i]=u0;fx[i]=(int)((u-u0)*256);if(fx[i]>255)fx[i]=255;if(nearest)fx[i]=fx[i]>=128?256:0;}
 for(int j=0;j<L.ch;j++){double u=(j+0.5)/L.sy-0.5;if(u<0)u=0;int u0=(int)u;if(u0>FW_H-2)u0=FW_H-2;sy0[j]=u0;fy[j]=(int)((u-u0)*256);if(fy[j]>255)fy[j]=255;if(nearest)fy[j]=fy[j]>=128?256:0;}
 if(area_mode){hk=malloc(sizeof(*hk)*L.cw);vk=malloc(sizeof(*vk)*L.ch);
  if(!hk||!vk||sk_build(hk,L.cw,FW_W,area_mode==2)||sk_build(vk,L.ch,FW_H,area_mode==2)){
   fprintf(stderr,"presenter: RX3_FILTER=area needs a scale of at least ~0.5; using bilinear\n");area_mode=0;}}
#ifdef HAVE_NEON
 {int nq=(L.cw+3)/4;wlo=aligned_alloc(16,nq*16);whi=aligned_alloc(16,nq*16);w1lo=aligned_alloc(16,nq*16);w1hi=aligned_alloc(16,nq*16);if(!wlo||!whi||!w1lo||!w1hi)return 1;
  for(int k=0;k<nq;k++){unsigned w[4];for(int m=0;m<4;m++)w[m]=k*4+m<L.cw?fx[k*4+m]:0;
   wlo[k]=vcombine_u16(vdup_n_u16(w[0]),vdup_n_u16(w[1]));whi[k]=vcombine_u16(vdup_n_u16(w[2]),vdup_n_u16(w[3]));
   w1lo[k]=vsubq_u16(vdupq_n_u16(256),wlo[k]);w1hi[k]=vsubq_u16(vdupq_n_u16(256),whi[k]);}}
#endif
 for(int y=0;y<22;y++)for(int x=0;x<16;x++)if(x<=y)arrow[y][x]=(x==0||x==y||y==21||x==15)?1:2;
 next_tick=now_us();
 long frames=0,renders=0,retries=0,r_sum=0,s_sum=0,r_max=0,c_sum=0,c_max=0,rows=0,t_report=now_us();
 unsigned last_seq=0;int have_snap=0,last_curx=-100,last_cury=0,first=1;
 /* The Linux virtual console may write to the physical framebuffer after
    our initial full repaint. Repaint it periodically for 120 seconds;
    after that only changed rows are drawn. */
 long startup_until=now_us()+120000000L;
 long next_startup_refresh=now_us()+2000000L;
 for(;;){
  unsigned seq=*seqp;
  if(seq&&!have_snap){have_snap=1;fprintf(stderr,"presenter: the player shim is delivering completed frames\n");}
  int curx=state->cursor_visible?state->cursor_x:-100,cury=state->cursor_y,newframe=have_snap&&seq!=last_seq&&!(seq&1);
  long refresh_now=now_us();
  int startup_refresh=refresh_now<startup_until&&refresh_now>=next_startup_refresh;
  if(startup_refresh)next_startup_refresh=refresh_now+2000000L;
  /* The in-frame UI's own inputs: buttons under a finger, a hold's progress, the last top-bar button. */
  unsigned uistate=state->pressed^(state->hold_progress<<12)^((unsigned)state->ui_nav<<24)^set_hash(state);
  int btnchg=uistate!=drawn,moved=curx!=last_curx||cury!=last_cury;
  if(status_poll())btnchg=1;   /* the status badge or strip changes on a still screen too */
  if(!newframe&&!btnchg&&!moved&&!first&&!startup_refresh){
   struct timespec ts={0,4000000};syscall(SYS_futex,seqp,FUTEX_WAIT,seq,&ts,0,0);   /* a frame, or 4 ms for the buttons/cursor */
   frames++;goto report;
  }
  long t0=now_us();
  memset(outdirty,(first||startup_refresh)?1:0,L.LH);
  int took=newframe||first||startup_refresh;
  if(took){
    /* Seqlock: take the frame between two equal, even readings; the shim's copy takes about a millisecond, so a
       retry is rare. Give up after a few and use what we have rather than stall. */
    for(int tries=0;;tries++){unsigned s0=*seqp;if(s0&1){usleep(200);continue;}
     __sync_synchronize();
     take_rows(snap,rowseq,last_seq,first||startup_refresh);
     __sync_synchronize();
     if(*seqp==s0||tries>=2){last_seq=s0;if(*seqp!=s0)retries++;break;}retries++;}
  }else memset(rowdirty,0,sizeof rowdirty);
  ui_frame(took,first||startup_refresh,state);drawn=uistate;
  if(col_draw(state))for(int y=0;y<L.LH;y++)outdirty[y]=1;
  if(area_mode){for(int j=0;j<L.ch;j++)for(int t=0;t<vk[j].n;t++)if(rowdirty[vk[j].start+t]){outdirty[L.cy+j]=1;break;}}
  else for(int j=0;j<L.ch;j++)if(rowdirty[sy0[j]]||rowdirty[sy0[j]+1])outdirty[L.cy+j]=1;
  if(moved){for(int y=last_cury;y<last_cury+22;y++)if(y>=0&&y<L.LH)outdirty[y]=1;for(int y=cury;y<cury+22;y++)if(y>=0&&y<L.LH)outdirty[y]=1;}
  scale_into_canvas();
  recolour_keyboard();
  long ts=now_us();s_sum+=ts-t0;
  restore_chrome();if(curx>-100)draw_cursor(curx,cury);last_curx=curx;last_cury=cury;
  rotate_out(back,W,H,f.line_length,bpp16);
  for(int y=0;y<L.LH;y++)rows+=outdirty[y];
  long t1=now_us();r_sum+=t1-t0;if(t1-t0>r_max)r_max=t1-t0;renders++;first=0;
  wait_vblank(dst);
  long t2=now_us();copy_bands(d,back,W,H,f.line_length,bpp16);long t3=now_us();c_sum+=t3-t2;if(t3-t2>c_max)c_max=t3-t2;frames++;
 report:;
  long t=now_us();
  if(t-t_report>=60000000L){
   /* SoC temperature: a Pi 5 without a fan starts throttling at 85 C, and then the firmware's own drawing saturates a core. */
   int mc=0;{FILE *tz=fopen("/sys/class/thermal/thermal_zone0/temp","r");if(tz){if(fscanf(tz,"%d",&mc)!=1)mc=0;fclose(tz);}}
   fprintf(stderr,"presenter: SoC %d C%s, %.1f frames/s shown, %ld%% of rows redrawn, render %ld us avg (scale %ld) %ld max, panel copy %ld us avg %ld max, %ld torn reads, vsync %s\n",
    mc/1000,mc>=84000?" (throttling: fit a fan)":"",renders*1e6/(t-t_report),renders?rows*100/(renders*L.LH):0,renders?r_sum/renders:0,renders?s_sum/renders:0,r_max,renders?c_sum/renders:0,c_max,retries,vsync_ok?"yes":"no");
   frames=renders=retries=r_sum=s_sum=r_max=c_sum=c_max=rows=0;t_report=t;}
 }
}
