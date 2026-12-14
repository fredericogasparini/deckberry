#ifndef SETTINGS_UI_H
#define SETTINGS_UI_H
/* The SETTINGS screen: a list drawn over the firmware picture, opened by holding MENU. This header has what the touch bridge
   (which owns the state and acts on touches) and the presenter (which only draws it) share: the items, where they are,
   and how the changes are saved. Changes are kept pending until the player restarts; RESTART writes them to
   rx3-settings.conf, which rx3-settings.sh reads after rx3.conf. To add a setting: a line in set_items, and its name
   and values in rx3-settings.sh. Geometry in firmware pixels (1280x800). */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
enum {SET_SECTION,SET_CHOICE,SET_LINK,SET_HOLD,SET_BUTTON,SET_METERS,SET_PICK};   /* METERS: the blocks on top, to look at only;
   PICK: a choice that applies at once and is not saved */
enum {DO_NONE,DO_SHORTCUT,DO_UTILITY,DO_RESTART,DO_POWER,DO_ABOUT,DO_LOGS,DO_BT,DO_REC,DO_REC_DEV};   /* what a link or a hold does */
struct set_item {const char *label;int kind,action;const char *env;int n;const char *names[12],*values[12];};
static const struct set_item set_items[]={
 {"",SET_METERS,0,0,0,{0},{0}},
 {"Shortcut",SET_LINK,DO_SHORTCUT,0,0,{0},{0}},
 {"Firmware settings",SET_LINK,DO_UTILITY,0,0,{0},{0}},
 {"Bluetooth speaker",SET_LINK,DO_BT,0,0,{0},{0}},
 {"RECORDING",SET_SECTION,0,0,0,{0},{0}},
 {"Recording device",SET_PICK,DO_REC_DEV,0,0,{0},{0}},
 {"Master record",SET_BUTTON,DO_REC,0,0,{"START"},{0}},   /* STOP while recording */
 {"PLAYER",SET_SECTION,0,0,0,{0},{0}},
 {"Tempo in whole BPM",SET_CHOICE,0,"RX3_TEMPO_WHOLE_BPM",2,{"OFF","ON"},{"0","1"}},
 {"Quantize at start",SET_CHOICE,0,"RX3_QUANTIZE",3,{"OFF","ON","PLAYER"},{"off","on","firmware"}},
 {"RMX",SET_CHOICE,0,"RX3_RMX",2,{"OFF","ON"},{"0","1"}},
 {"Save cues to USB",SET_CHOICE,0,"RX3_USB_WRITE",2,{"OFF","ON"},{"0","1"}},
 {"CONTROLLER",SET_SECTION,0,0,0,{0},{0}},
 {"Jog sensitivity",SET_CHOICE,0,"RX3_JOG_SCALE",12,
  {"AUTO","0.50","0.60","0.70","0.80","0.90","1.00","1.10","1.20","1.30","1.40","1.50"},
  {"","0.50","0.60","0.70","0.80","0.90","1.00","1.10","1.20","1.30","1.40","1.50"}},
 {"Jog dead zone",SET_CHOICE,0,"RX3_JOG_DEADZONE",5,{"OFF","3","5","8","12"},{"0","3","5","8","12"}},
 {"Crossfader curve",SET_CHOICE,0,"RX3_XFADER_CURVE",3,{"1","2","3"},{"1","2","3"}},
 {"DISPLAY",SET_SECTION,0,0,0,{0},{0}},
 {"Picture filter",SET_CHOICE,0,"RX3_FILTER",4,{"SMOOTH","SHARP","AREA","FAST"},{"","area-sharp","area","nearest"}},
 {"SYSTEM",SET_SECTION,0,0,0,{0},{0}},
 {"Save logs to USB",SET_BUTTON,DO_LOGS,0,0,{"SAVE"},{0}},   /* the button then shows how it went */
 {"Restart player",SET_HOLD,DO_RESTART,0,0,{"HOLD 2 s"},{0}},
 {"Turn off",SET_HOLD,DO_POWER,0,0,{"HOLD 3 s"},{0}},
 {"About",SET_LINK,DO_ABOUT,0,0,{0},{0}},
};
#define SET_N ((int)(sizeof set_items/sizeof *set_items))
#define SET_MAX 32            /* room in the shared state */
#define SET_TEXT 12
/* Index of a value in an item's table; -1 for one set by hand that is not in it. */
static int set_index(int item,const char *v){
 const struct set_item *s=&set_items[item];
 for(int i=0;i<s->n;i++)if(!strcmp(s->values[i],v?v:""))return i;
 return -1;}
/* The next (dir 1) or previous (-1) choice, round the ends; from a value outside the table, the first or the last. */
static int set_next(int item,int index,int dir){
 int n=set_items[item].n;if(index<0)return dir>0?0:n-1;return (index+dir+n)%n;}
/* ---- geometry ---- */
#define SET_HEAD_H 68
#define SET_GAP 12            /* above the first row and under the last */
#define SET_SECTION_H 44
#define SET_ROW_H 68
#define SET_METERS_H 124      /* the three blocks and the space under them */
#define SET_BAR_H 96
#define SET_X 16
#define SET_W 1232
#define SET_BOX_W 278         /* a row's value or hold button, at its right end */
#define SET_BOX_X (SET_X+SET_W-16-SET_BOX_W)
#define SET_CLOSE_X 1190      /* right of the top bar's buttons */
#define SET_CLOSE_W 70
#define SET_DISCARD_X 748
#define SET_DISCARD_W 200
#define SET_RESTART_X 966
#define SET_RESTART_W 294
static int set_item_h(int i){int k=set_items[i].kind;return k==SET_SECTION?SET_SECTION_H:k==SET_METERS?SET_METERS_H:SET_ROW_H;}
static int set_bottom(int bar){return 800-(bar?SET_BAR_H:0);}
static int set_total(void){int h=2*SET_GAP;for(int i=0;i<SET_N;i++)h+=set_item_h(i);return h;}
static int set_scroll_max(int bar){int m=set_total()-(set_bottom(bar)-SET_HEAD_H);return m>0?m:0;}
static int set_clamp(int scroll,int bar){int m=set_scroll_max(bar);return scroll<0?0:scroll>m?m:scroll;}
/* Top of an item on the screen; it may be partly or wholly under the header or the bar. */
static int set_item_y(int item,int scroll){int y=SET_HEAD_H+SET_GAP-scroll;for(int i=0;i<item;i++)y+=set_item_h(i);return y;}
enum {SZ_NONE,SZ_CLOSE,SZ_ITEM,SZ_PREV,SZ_NEXT,SZ_DISCARD,SZ_RESTART,SZ_BT_ROW,SZ_BT_SIDE,SZ_BT_REFRESH};
/* What is at a point. SZ_PREV / SZ_NEXT: the halves of a choice; SZ_ITEM: a link's row or a hold's button. */
static int set_hit(int scroll,int bar,int x,int y,int *item){
 *item=-1;
 if(y<SET_HEAD_H)return x>=SET_CLOSE_X-8?SZ_CLOSE:SZ_NONE;
 if(y>=set_bottom(bar)){
  if(x>=SET_DISCARD_X&&x<SET_DISCARD_X+SET_DISCARD_W)return SZ_DISCARD;
  return x>=SET_RESTART_X&&x<SET_RESTART_X+SET_RESTART_W?SZ_RESTART:SZ_NONE;}
 for(int i=0;i<SET_N;i++){int t=set_item_y(i,scroll);if(y<t||y>=t+set_item_h(i))continue;
  int kind=set_items[i].kind,box=x>=SET_BOX_X&&x<SET_BOX_X+SET_BOX_W;
  if(kind==SET_SECTION||kind==SET_METERS||x<SET_X||x>=SET_X+SET_W||(kind!=SET_LINK&&!box))return SZ_NONE;
  *item=i;return kind!=SET_CHOICE&&kind!=SET_PICK?SZ_ITEM:x<SET_BOX_X+SET_BOX_W/2?SZ_PREV:SZ_NEXT;}
 return SZ_NONE;}
/* ---- the About window, over the list (set_open 3) ---- A tap on its X or beside it goes back to the list. */
#define ABOUT_X 160
#define ABOUT_Y 120
#define ABOUT_W 960
#define ABOUT_H 560
#define ABOUT_CLOSE_X (ABOUT_X+ABOUT_W-82)
static int about_hit(int x,int y){
 int in=x>=ABOUT_X&&x<ABOUT_X+ABOUT_W&&y>=ABOUT_Y&&y<ABOUT_Y+ABOUT_H;return !in||(x>=ABOUT_CLOSE_X-12&&y<ABOUT_Y+76)?SZ_CLOSE:SZ_NONE;}
/* ---- the Bluetooth speaker window, over the list (set_open 4) ---- rx3-bt.py writes what it shows. Two sections:
   the speakers paired before ("my devices"), then what a search turned up. */
#define BT_X 160
#define BT_Y 72               /* under the header, where the top bar is drawn when there is no side column */
#define BT_W 960
#define BT_H 712
#define BT_CLOSE_X (BT_X+BT_W-82)
#define BT_ROWS 6             /* both sections together; shortcut: no scrolling, add it if someone has more */
#define BT_OTHER_MIN 2        /* rows kept for the search however many speakers are paired */
#define BT_LIST_Y (BT_Y+76)
#define BT_ROW_X (BT_X+24)
#define BT_ROW_W (BT_W-48)
#define BT_SIDE_W 86          /* the bin (forget), at the right end of a disconnected speaker of mine */
#define BT_BUTTON_H 48        /* as the X: the bin is SET_CLOSE_W wide too */
#define BT_BUTTON_Y (BT_Y+BT_H-72)
#define BT_BUTTON_W 200
#define BT_REFRESH_X BT_ROW_X
struct bt_dev {char mac[18],flag,name[36];};
struct bt_view {char link[16],status[64],connecting[18];int busy,n,mine;struct bt_dev dev[BT_ROWS];};   /* dev: mine first, then the others */
/* "B <link>", "S <what went wrong>", "W" while turning on or searching,
   "W <MAC>" while connecting, then "D <MAC> <C connected | P paired | -> <name>". 0: there is nothing (rx3-bt is not
   running). */
static int bt_read(const char *path,struct bt_view *v){
 char l[128];struct bt_dev mine[BT_ROWS],other[BT_ROWS];int m=0,o=0;
 memset(v,0,sizeof *v);memset(mine,0,sizeof mine);memset(other,0,sizeof other);
 FILE *f=fopen(path,"r");if(!f)return 0;
 while(fgets(l,sizeof l,f)){l[strcspn(l,"\n")]=0;
  if(l[0]=='B'&&l[1]==' ')snprintf(v->link,sizeof v->link,"%.15s",l+2);
  else if(!strcmp(l,"W"))v->busy=1;
  else if(l[0]=='W'&&l[1]==' ')snprintf(v->connecting,sizeof v->connecting,"%.17s",l+2);
  else if(l[0]=='S'&&l[1]==' ')snprintf(v->status,sizeof v->status,"%.63s",l+2);
  else if(l[0]=='D'&&l[1]==' '&&strlen(l)>22){
   struct bt_dev *d=l[20]=='-'?o<BT_ROWS?&other[o++]:0:m<BT_ROWS?&mine[m++]:0;if(!d)continue;
   memcpy(d->mac,l+2,17);d->flag=l[20];snprintf(d->name,sizeof d->name,"%.35s",l+22);}}
 fclose(f);
 int keep=o<BT_OTHER_MIN?o:BT_OTHER_MIN;
 v->mine=m<BT_ROWS-keep?m:BT_ROWS-keep;
 if(o>BT_ROWS-v->mine)o=BT_ROWS-v->mine;
 memcpy(v->dev,mine,v->mine*sizeof *mine);memcpy(v->dev+v->mine,other,o*sizeof *other);v->n=v->mine+o;
 return 1;}
/* The sections' headings (MY DEVICES only when there is one) and the rows. */
#define BT_HEAD_H 36
static int bt_other_head_y(const struct bt_view *v){return BT_LIST_Y+(v->mine?BT_HEAD_H+v->mine*SET_ROW_H:0);}
static int bt_row_y(const struct bt_view *v,int i){
 return i<v->mine?BT_LIST_Y+BT_HEAD_H+i*SET_ROW_H:bt_other_head_y(v)+BT_HEAD_H+(i-v->mine)*SET_ROW_H;}
/* What is at a point; *row: the speaker's, for SZ_BT_ROW (connect, or disconnect) and SZ_BT_SIDE (forget). A tap on the X or beside the window closes it. */
static int bt_hit(const struct bt_view *v,int x,int y,int *row){
 *row=-1;
 if(!(x>=BT_X&&x<BT_X+BT_W&&y>=BT_Y&&y<BT_Y+BT_H)||(x>=BT_CLOSE_X-12&&y<BT_Y+76))return SZ_CLOSE;
 if(y>=BT_BUTTON_Y&&y<BT_BUTTON_Y+BT_BUTTON_H)return x>=BT_REFRESH_X&&x<BT_REFRESH_X+BT_BUTTON_W?SZ_BT_REFRESH:SZ_NONE;
 if(x<BT_ROW_X||x>=BT_ROW_X+BT_ROW_W)return SZ_NONE;
 for(int i=0;i<v->n;i++){int t=bt_row_y(v,i);if(y<t||y>=t+SET_ROW_H)continue;
  *row=i;return v->dev[i].flag=='P'&&x>=BT_ROW_X+BT_ROW_W-BT_SIDE_W?SZ_BT_SIDE:SZ_BT_ROW;}
 return SZ_NONE;}
/* ---- the file ---- Put the changed choices into rx3-settings.conf and leave its other lines as they are. A new file
   replaces the old one only once it is safely on the card. 1 = saved. */
static int set_save(const char *path,unsigned changed,const int *index){
 char tmp[512],line[256];if(!path||!*path||snprintf(tmp,sizeof tmp,"%s.new",path)>=(int)sizeof tmp)return 0;
 FILE *o=fopen(tmp,"w"),*f;if(!o)return 0;
 if((f=fopen(path,"r"))){
  while(fgets(line,sizeof line,f)){int drop=0;
   for(int i=0;i<SET_N;i++)if(changed>>i&1){size_t n=strlen(set_items[i].env);if(!strncmp(line,set_items[i].env,n)&&line[n]=='=')drop=1;}
   if(!drop){fputs(line,o);if(!strchr(line,'\n'))fputc('\n',o);}}
  fclose(f);}
 else fputs("# Written by the SETTINGS screen. Read after rx3.conf (rx3-settings.sh).\n",o);
 for(int i=0;i<SET_N;i++)if(changed>>i&1)fprintf(o,"%s=%s\n",set_items[i].env,set_items[i].values[index[i]]);
 int ok=!fflush(o)&&!ferror(o)&&!fsync(fileno(o));if(fclose(o))ok=0;
 if(!ok||rename(tmp,path)){unlink(tmp);return 0;}
 return 1;}
#endif
