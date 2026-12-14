/* rx3-touch-bridge: turn touchscreen (or mouse, or replayed) input into player firmware touch reports and presses of
   the touch UI the presenter draws (pi-controls.h), using the same layout.
   usage: rx3-touch-bridge [--mouse] <event device> <touch fifo>
          rx3-touch-bridge --replay <touch fifo>   (evdev events on stdin, in firmware coordinates 1280x800) */
#include <linux/input.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <time.h>
#include "pi-controls.h"
#include "fb-frame.h"
struct __attribute__((packed)) report {uint8_t down,pad;uint16_t x,y;};
struct finger {int x,y,down,active,region,escalated,slot;long down_at;};
static int control;
static struct ui_state *state;
static long millis(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000+t.tv_nsec/1000000;}
/* The firmware's picture (read only), for which screen is up: the shim's 32-bit snapshot of the last finished frame
   (fb-frame.h), which stays 32-bit when the firmware draws at 16 bpp. */
static const unsigned char *source_fb=0;
static int open_source_fb(void){
 int fd=open(RX3_ROOT_PATH "/dev/fb0",O_RDONLY);
 if(fd<0)return 0;
 struct stat st;
 if(fstat(fd,&st)!=0||st.st_size<(off_t)RX3_FB_FILE_BYTES){close(fd);return 0;}
 void *mapped=mmap(0,(size_t)FW_W*FW_H*4,PROT_READ,MAP_SHARED,fd,RX3_FB_SNAP);
 close(fd);
 if(mapped==MAP_FAILED)return 0;
 source_fb=(const unsigned char *)mapped;
 return 1;
}
/* Ask the root helper (rx3-priv.sh) for "poweroff", "restart" or "logs". RX3_PRIV: another FIFO (pc/run.sh). */
static int request_priv(const char *what){
 const char *path=getenv("RX3_PRIV");if(!path||!*path)path=RX3_ROOT_PATH "/dev/rx3-priv";
 int fd=open(path,O_WRONLY|O_NONBLOCK);
 if(fd<0){perror("open root helper");return 0;}
 char msg[16];snprintf(msg,sizeof msg,"%s\n",what);
 int ok=(write(fd,msg,strlen(msg))==(ssize_t)strlen(msg));
 if(!ok)perror("write root helper");
 close(fd);return ok;
}

/* Player key ids (keycodes.txt) sent from here besides those in pi-controls.h. */
#define K_MENU 0x206             /* held ~2 s: UTILITY from any screen (the firmware times it) */
#define UTILITY_HOLD_MS 2500     /* at most: let go as soon as the screen changes */
#define SETTINGS_HOLD_MS 500
#define K_SHORTCUT 0x210
#define K_ROTARY 0x420c          /* browse knob: op 4 = turn, press = select */
#define K_BACK 0x420d
/* One record to the control shim's FIFO (control-shim.c). op: 0 press, 2 release, 4 / 5 analog or switch value. */
static void command(int key,int op,int ch,int value,float a){struct command c={key,op,ch,value,a,0};if(write(control,&c,sizeof(c))!=sizeof(c))perror("control");}
/* The player's SHORTCUT screen (LCD/jog brightness, vinyl speed adjust, waveform colour, quantize, headphone
   mono/split, fader curve ...), from the SETTINGS list. */
static void shortcut_open(void){command(K_SHORTCUT,0,0,0,0);command(K_SHORTCUT,2,0,0,0);}
/* USB STOP (0x8002, channel = slot) is a plain press/release: the firmware times the hold itself (ejects ~1.9 s after
   the press, an earlier release cancels). Never send its code 1 "long-pressed" event without a press. */
#define K_USB_STOP 0x8002
#define R_UI 100                 /* finger region of in-frame item i: R_UI + i */
#define R_DECKBTN -100           /* deck button: R_DECKBTN - ((deck-1)*DB_N + button) */
static void deck_button_up(int region){int k=R_DECKBTN-region;command(db_key[k%DB_N],2,k/DB_N+1,0,0);}
/* ---- SETTINGS (settings-ui.h) ---- MENU held opens the list (a tap is the player's own MENU: the
   track filter on the browse screens); a tap on it closes the list. While it is open no touch reaches the player. The
   choices start from the environment (input-hotplug.sh); changes stay pending here, and are drawn as such, until
   RESTART saves them and restarts the player, or DISCARD drops them. */
#define R_SET -2                 /* finger region: on the SETTINGS list */
#define SET_DRAG 12              /* firmware pixels a finger moves before it scrolls instead of pressing */
#define SET_RESTART_MS 2000
#define SET_POWER_MS 3000
static int set_start[SET_MAX],set_now[SET_MAX];
_Static_assert(SET_N<=SET_MAX&&SET_N<=32,"set_text and the bits of set_changed");
static void set_show(int i){
 const struct set_item *s=&set_items[i];if(s->kind!=SET_CHOICE)return;
 const char *t=set_now[i]>=0?s->names[set_now[i]]:getenv(s->env);
 snprintf(state->set_text[i],SET_TEXT,"%s",t?t:"");
 if(set_now[i]!=set_start[i])state->set_changed|=1u<<i;else state->set_changed&=~(1u<<i);
 state->set_scroll=set_clamp(state->set_scroll,state->set_changed!=0);}
/* Save logs to USB: rx3-save-logs.sh puts how it went into a new file, shown on the button as it is. */
#define LOGS_FILE RX3_ROOT_PATH "/tmp/rx3-save-logs"
#define LOGS_MS 60000
static int logs_item=-1;static long logs_until,logs_next;static struct stat logs_old;
static void logs_show(const char *t){if(logs_item>=0)snprintf(state->set_text[logs_item],SET_TEXT,"%s",t);}
static void logs_start(void){
 if(logs_until)return;
 if(stat(LOGS_FILE,&logs_old))memset(&logs_old,0,sizeof logs_old);
 if(!request_priv("logs")){logs_show("FAILED");return;}
 logs_show("SAVING");logs_until=millis()+LOGS_MS;logs_next=0;}
static void logs_tick(void){
 long t=millis();struct stat s;char b[SET_TEXT]={0};if(!logs_until||t<logs_next)return;logs_next=t+200;
 if(t>logs_until){logs_until=0;logs_show("FAILED");return;}
 int f=open(LOGS_FILE,O_RDONLY|O_NOFOLLOW);if(f<0)return;
 int n=-1;if(!fstat(f,&s)&&(s.st_ino!=logs_old.st_ino||s.st_mtim.tv_sec!=logs_old.st_mtim.tv_sec||s.st_mtim.tv_nsec!=logs_old.st_mtim.tv_nsec))n=read(f,b,SET_TEXT-1);
 close(f);if(n<=0)return;
 b[strcspn(b,"\n")]=0;for(char *c=b;*c;c++)if(*c<' '||*c>'~')return;
 if(!strcmp(b,"SAVING"))return;
 logs_until=0;logs_show(b);fprintf(stderr,"SETTINGS: save logs: %s\n",b);}
/* The Bluetooth window: rx3-bt.py does the work; this sends it what was tapped. */
#define BT_STATE RX3_ROOT_PATH "/tmp/rx3-bt"
static struct bt_view bt_seen;   /* the rows when the finger went down: they can move before it lifts */
static void bt_send(const char *verb,const char *mac){
 char m[40];int n=snprintf(m,sizeof m,"%s%s%s\n",verb,mac?" ":"",mac?mac:""),fd=open(RX3_ROOT_PATH "/tmp/rx3-bt-cmd",O_WRONLY|O_NONBLOCK|O_NOFOLLOW);
 if(fd<0){perror("SETTINGS: bluetooth helper");return;}
 if(write(fd,m,n)!=n)perror("SETTINGS: bluetooth helper");
 close(fd);}
/* Master record: the shim runs the player's own recorder and says in /tmp/rx3-rec whether it is running. The player
   writes to the stick itself only with "Save cues to USB" on. */
#define REC_STATE RX3_ROOT_PATH "/tmp/rx3-rec"
#define K_RECORD 0xFFFB
#define REC_START_MS 3000
static int rec_port=1,rec_item=-1,dev_item=-1,rec_on;static long rec_asked,rec_next;
static int rec_mark(int port,const char *kind){char p[160];snprintf(p,sizeof p,RX3_ROOT_PATH "/tmp/rx3-labels/usb%d%s",port,kind);return !access(p,F_OK);}
static int rec_stick(int port){return rec_mark(port,"");}
static void rec_text(int item,const char *t){if(strcmp(state->set_text[item],t))snprintf(state->set_text[item],SET_TEXT,"%s",t);}
static void rec_tick(void){
 long t=millis();if(!state->set_open||rec_item<0||t<rec_next)return;rec_next=t+200;
 char b[2]={0};int f=open(REC_STATE,O_RDONLY|O_NOFOLLOW);if(f>=0){if(read(f,b,1)!=1)b[0]=0;close(f);}
 rec_on=b[0]=='1';
 if(!rec_on&&!rec_stick(rec_port)&&rec_stick(3-rec_port))rec_port=3-rec_port;
 rec_text(dev_item,!rec_stick(rec_port)?"NO USB":rec_port==1?"USB1":"USB2");
 if(rec_on)rec_asked=0;
 int failed=rec_asked&&t-rec_asked>REC_START_MS;   /* asked to start and it did not: the stick is full, say */
 rec_text(rec_item,rec_on?"STOP":failed?"FAILED":"START");}
static void rec_tap(void){
 rec_next=0;rec_tick();
 if(rec_on){command(K_RECORD,0,0,0,0);fprintf(stderr,"SETTINGS: record: stop\n");}
 else if(rec_mark(rec_port,".rw")&&(!rec_asked||millis()-rec_asked>REC_START_MS)){   /* .rw: usb-attach.sh mounted it writable */
  command(K_RECORD,0,rec_port,0,0);rec_asked=millis();fprintf(stderr,"SETTINGS: record: start on USB%d\n",rec_port);}
 rec_next=0;}
static void set_init(void){
 for(int i=0;i<SET_N;i++){if(set_items[i].action==DO_REC)rec_item=i;if(set_items[i].action==DO_REC_DEV)dev_item=i;}
 state->set_open=state->set_scroll=state->set_zone=0;state->set_changed=0;state->set_item=-1;
 for(int i=0;i<SET_N;i++)if(set_items[i].action==DO_LOGS){logs_item=i;snprintf(state->set_text[i],SET_TEXT,"%s",set_items[i].names[0]);}
 for(int i=0;i<SET_N;i++)if(set_items[i].kind==SET_CHOICE){
  const char *v=getenv(set_items[i].env);set_start[i]=set_now[i]=set_index(i,v);set_show(i);}}
static void set_release(void){state->set_zone=SZ_NONE;state->set_item=-1;state->hold_progress=0;}
static void set_open(int on){set_release();rec_next=0;if(millis()-rec_asked>REC_START_MS)rec_asked=0;if(state->set_open==4&&on!=4)bt_send("stop",0);if(on&&!logs_until&&logs_item>=0)logs_show(set_items[logs_item].names[0]);state->set_scroll=0;state->set_open=on;fprintf(stderr,"SETTINGS %s\n",on?"opened":"closed");}
/* Going to or from the player's SHORTCUT and UTILITY screens. Their keys are toggles, so what to press depends on the
   screen that is up; the list stays in front until the new screen is there. Opening one that is already up only closes
   the list, and closing the list over one of them leaves it too, back to the decks. */
enum {GO_NONE,GO_OPEN,GO_LEAVE};
static int go,go_target,go_from,go_menu,go_steps;static long go_until,go_since;
static int set_over(int s){return s==SCR_SHORTCUT||s==SCR_UTILITY;}
static void go_menu_up(void){if(go_menu){command(K_MENU,2,0,0,0);go_menu=0;}}
static void go_press(int mode,int screen){
 go=mode;go_from=rx3_screen(source_fb);go_target=screen;go_since=0;go_until=millis()+UTILITY_HOLD_MS;
 if(screen==SCR_SHORTCUT)shortcut_open();else{command(K_MENU,0,0,0,0);go_menu=1;}}
static void set_go(int screen){if(rx3_screen(source_fb)==screen)set_open(0);else go_press(GO_OPEN,screen);}
static void set_close(void){int s=rx3_screen(source_fb);go_steps=0;if(set_over(s))go_press(GO_LEAVE,s);else set_open(0);}
static void go_tick(void){
 if(!go)return;
 int s=rx3_screen(source_fb),there=go==GO_OPEN?s==go_target:s!=go_from;long t=millis();
 if(there){if(!go_since)go_since=t;if(t-go_since<60)return;}   /* not a frame caught half drawn */
 else{go_since=0;if(t<go_until)return;fprintf(stderr,"SETTINGS: the player's screen did not change\n");}
 go_menu_up();
 if(go==GO_LEAVE&&there&&set_over(s)&&++go_steps<3){go_press(GO_LEAVE,s);return;}   /* one was open over the other */
 go=GO_NONE;set_open(0);}
static void set_restart(void){
 const char *path=getenv("RX3_SETTINGS");
 if(state->set_changed&&!set_save(path,state->set_changed,set_now)){
  fprintf(stderr,"SETTINGS: cannot save to %s; the changes stay pending\n",path&&*path?path:"(RX3_SETTINGS not set)");set_release();return;}
 if(!request_priv("restart")){set_release();return;}
 fprintf(stderr,"SETTINGS: saved, restarting the player\n");set_release();state->set_open=2;}
/* What a hold on a zone does, and how long it takes (0: not a hold). */
static int set_hold_ms(int zone,int item){
 if(zone==SZ_RESTART)return SET_RESTART_MS;
 if(zone!=SZ_ITEM||set_items[item].kind!=SET_HOLD)return 0;
 return set_items[item].action==DO_POWER?SET_POWER_MS:SET_RESTART_MS;}
static void set_held(int zone,int item){
 if(zone==SZ_ITEM&&set_items[item].action==DO_POWER){
  if(request_priv("poweroff"))fprintf(stderr,"RX3 POWER OFF: 3-second hold, requested system shutdown\n");
  else set_release();
 }else set_restart();}
/* A tap: a finger lifted where it went down. */
static void set_tap(int zone,int item){
 if(zone==SZ_CLOSE&&state->set_open==3)state->set_open=1;   /* About: back to the list, where it was */
 else if(zone==SZ_CLOSE&&state->set_open==4){bt_send("stop",0);state->set_open=1;}
 else if(zone==SZ_BT_REFRESH)bt_send("scan",0);
 else if(zone==SZ_BT_ROW||zone==SZ_BT_SIDE){
  if(item<bt_seen.n)bt_send(zone==SZ_BT_SIDE?"forget":bt_seen.dev[item].flag=='C'?"disconnect":"tap",bt_seen.dev[item].mac);}
 else if(zone==SZ_CLOSE)set_close();
 else if((zone==SZ_PREV||zone==SZ_NEXT)&&set_items[item].kind==SET_PICK){if(!rec_on&&rec_stick(3-rec_port)){rec_port=3-rec_port;rec_asked=0;rec_next=0;}}
 else if(zone==SZ_ITEM&&set_items[item].action==DO_REC)rec_tap();
 else if(zone==SZ_PREV||zone==SZ_NEXT){set_now[item]=set_next(item,set_now[item],zone==SZ_NEXT?1:-1);set_show(item);}
 else if(zone==SZ_DISCARD)for(int i=0;i<SET_N;i++){set_now[i]=set_start[i];set_show(i);}
 else if(zone==SZ_ITEM&&set_items[item].action==DO_SHORTCUT)set_go(SCR_SHORTCUT);
 else if(zone==SZ_ITEM&&set_items[item].action==DO_UTILITY)set_go(SCR_UTILITY);
 else if(zone==SZ_ITEM&&set_items[item].action==DO_ABOUT)state->set_open=3;
 else if(zone==SZ_ITEM&&set_items[item].action==DO_BT){bt_send("open",0);state->set_open=4;}
 else if(zone==SZ_ITEM&&set_items[item].action==DO_LOGS)logs_start();}
int main(int argc,char**argv){
 if(argc<3)return 2;
 int replay=!strcmp(argv[1],"--replay"),mouse=!strcmp(argv[1],"--mouse");if(mouse){if(argc<4)return 2;argv++;}
 int in=replay?0:open(argv[1],O_RDONLY),out=open(argv[2],O_RDWR|O_NONBLOCK);control=open(UI_CONTROL,O_RDWR|O_NONBLOCK);
 if(in<0||out<0||control<0){perror("open");return 1;}
 int sf=open(UI_STATE,O_RDWR|O_CREAT,0600);if(sf<0||ftruncate(sf,sizeof(struct ui_state)))return 1;
 state=mmap(0,sizeof(*state),PROT_READ|PROT_WRITE,MAP_SHARED,sf,0);if(state==MAP_FAILED)return 1;
 if(state->magic!=UI_STATE_MAGIC)*state=UI_STATE_INIT;
 state->hold_progress=0;state->pressed=0;state->ui_nav=-1;   /* no finger is down at start */
 set_init();
 int W=1280,H=720;{int fb=open(fb_device(),O_RDONLY);if(fb>=0){struct fb_var_screeninfo v;if(!ioctl(fb,FBIOGET_VSCREENINFO,&v)){W=v.xres;H=v.yres;}close(fb);}}
 struct layout L=make_layout(W,H,rotation_for(W,H));
 struct input_absinfo ax={.maximum=W-1},ay={.maximum=H-1};struct finger fingers[10]={0};
 int single_touch=0;
 if(!replay&&!mouse&&(ioctl(in,EVIOCGABS(ABS_MT_POSITION_X),&ax)||ioctl(in,EVIOCGABS(ABS_MT_POSITION_Y),&ay))){
  if(ioctl(in,EVIOCGABS(ABS_X),&ax)||ioctl(in,EVIOCGABS(ABS_Y),&ay)){perror("touch ranges");return 1;}
  single_touch=1;
 }
 struct touch_cal cal=touch_cal_from_env();
 fprintf(stderr,"touch bridge: %s%s, panel %dx%d rotate %d, logical %dx%d, firmware %dx%d at %d,%d, touch %d..%d x %d..%d%s%s%s\n",
  mouse?"mouse":replay?"replay (firmware coordinates)":"touchscreen",single_touch?" (single touch)":"",W,H,L.rot,L.LW,L.LH,L.cw,L.ch,L.cx,L.cy,ax.minimum,ax.maximum,ay.minimum,ay.maximum,
  cal.swap?", swap xy":"",cal.invx?", invert x":"",cal.invy?", invert y":"");
 if(mouse){fingers[0].x=L.LW/2;fingers[0].y=L.LH/2;state->cursor_x=fingers[0].x;state->cursor_y=fingers[0].y;state->cursor_visible=1;fprintf(stderr,"mouse mode: left=touch, wheel=browse, right=back, middle=enter\n");}
 if(!open_source_fb())fprintf(stderr,"touch bridge: cannot read the firmware picture; in-frame buttons off\n");
 int slot=0,source=-1,ux=0,uy=0,release=0,sfinger=-1,sx=0,sy=0,sscroll=0,sdrag=0;struct input_event e;struct pollfd p={in,POLLIN,0};
 for(;;){
  int busy=go||logs_until||release||source>=0;for(int i=0;i<10;i++)busy|=fingers[i].active;   /* holds, waits, reports */
  int ready=poll(&p,1,busy?10:state->set_open==1?200:-1);   /* the list shows the recorder and the sticks */if(ready<0)return 1;
  go_tick();logs_tick();rec_tick();
  if(ready){if(read(in,&e,sizeof(e))!=sizeof(e))break;
   if(mouse){struct finger*f=&fingers[0];
    if(e.type==EV_REL){if(e.code==REL_X)f->x+=e.value;if(e.code==REL_Y)f->y+=e.value;if(f->x<0)f->x=0;if(f->x>L.LW-1)f->x=L.LW-1;if(f->y<0)f->y=0;if(f->y>L.LH-1)f->y=L.LH-1;
     if(e.code==REL_WHEEL&&e.value&&state->set_open==1)state->set_scroll=set_clamp(state->set_scroll-e.value*SET_ROW_H,state->set_changed!=0);
     else if(e.code==REL_WHEEL&&e.value)command(K_ROTARY,4,0,e.value>0?-1:1,0);}
    if(e.type==EV_KEY){if(e.code==BTN_LEFT)f->down=e.value;if(e.code==BTN_RIGHT&&e.value<2)command(K_BACK,e.value?0:2,0,0,0);if(e.code==BTN_MIDDLE&&e.value<2)command(K_ROTARY,e.value?0:2,0,0,0);}
    state->cursor_x=f->x;state->cursor_y=f->y;}
   else if(single_touch){
    if(e.type==EV_ABS && e.code==ABS_X)fingers[0].x=e.value;
    if(e.type==EV_ABS && e.code==ABS_Y)fingers[0].y=e.value;
    if(e.type==EV_KEY && (e.code==BTN_TOUCH||e.code==BTN_LEFT))fingers[0].down=e.value!=0;  /* some USB panels send BTN_LEFT */
   }
   else if(e.type==EV_ABS){if(e.code==ABS_MT_SLOT)slot=e.value;if(slot>=0&&slot<10){struct finger*f=&fingers[slot];if(e.code==ABS_MT_POSITION_X)f->x=e.value;if(e.code==ABS_MT_POSITION_Y)f->y=e.value;if(e.code==ABS_MT_TRACKING_ID)f->down=e.value>=0;}}
   if(e.type==EV_SYN&&e.code==SYN_DROPPED)for(int i=0;i<10;i++)fingers[i].down=0;   /* events were lost, perhaps a lift */
   if(e.type!=EV_SYN||e.code!=SYN_REPORT)continue;
  }
  for(int i=0;i<10;i++){
   struct finger*f=&fingers[i];int lx,ly,fwx,fwy;
   if(replay){fwx=f->x;fwy=f->y;lx=L.cx+(int)(fwx*L.sx);ly=L.cy+(int)(fwy*L.sy);}
   else{if(mouse){lx=f->x;ly=f->y;}else{int px,py;touch_to_panel(&L,&cal,f->x,f->y,ax.minimum,ax.maximum,ay.minimum,ay.maximum,&px,&py);panel_to_logical(&L,px,py,&lx,&ly);}
    fwx=(int)((lx-L.cx)/L.sx);fwy=(int)((ly-L.cy)/L.sy);}
   if(fwx<0)fwx=0;if(fwx>FW_W-1)fwx=FW_W-1;if(fwy<0)fwy=0;if(fwy>FW_H-1)fwy=FW_H-1;
   int in_picture=lx>=L.cx&&lx<L.cx+L.cw&&ly>=L.cy&&ly<L.cy+L.ch;
   if(f->down&&!f->active){f->active=1;f->escalated=0;f->down_at=millis();
    /* The in-frame UI first (only what the presenter shows on this screen), then the deck buttons (VINYL / SLIP /
       Q), then the firmware's own touch screen. */
    int scr=rx3_screen(source_fb),slot=scr==SCR_SOURCE?ui_row_slot(ui_source_row(source_fb)):0;
    int item=ui_col_at(&L,lx,ly),db,dd=0;
    if(item<0&&in_picture){item=ui_item_at(scr,slot,!L.nw,fwx,fwy);if(state->set_open&&item==UI_EJECT)item=-1;}
    if(state->set_open==2||go)item=-1;
    if(item>=0){f->region=R_UI+item;state->pressed|=1u<<item;
     if(item==UI_EJECT){f->slot=slot;state->hold_progress=0;command(K_USB_STOP,0,slot,0,0);fprintf(stderr,"EJECT USB%d: held\n",slot);}
    }else if(state->set_open){f->region=-1;
     if(in_picture&&sfinger<0&&(state->set_open==1||state->set_open>=3)&&!go){
      int it=-1,z;
      if(state->set_open==4){bt_read(BT_STATE,&bt_seen);z=bt_hit(&bt_seen,fwx,fwy,&it);}
      else z=state->set_open==3?about_hit(fwx,fwy):set_hit(state->set_scroll,state->set_changed!=0,fwx,fwy,&it);
      f->region=R_SET;sfinger=i;sx=fwx;sy=fwy;sscroll=state->set_scroll;sdrag=0;state->hold_progress=0;state->set_item=it;state->set_zone=z;}
    }else if(in_picture&&scr==SCR_DECK&&(db=deck_button_at(fwx,fwy,&dd))>=0&&deck_bar_here(source_fb,dd)){
     /* VINYL / SLIP / Q: the deck's own key, held while the finger is down; the touch is not forwarded. */
     f->region=R_DECKBTN-((dd-1)*DB_N+db);
     command(db_key[db],0,dd,0,0);
     fprintf(stderr,"deck %d %s\n",dd,db_label[db]);
    }else if(in_picture&&scr==SCR_DECK&&fx_here(source_fb)&&fx_touch(fwx,fwy,&dd,&db)){
     f->region=-1;if(db>=0&&source<0){source=i;ux=dd;uy=db;}   /* one report position, not following the finger */
    }else if(in_picture&&source<0){source=i;f->region=0;}
    else f->region=-1;
    fprintf(stderr,"touch begin slot=%d logical=%d,%d firmware=%d,%d screen=%d region=%d\n",i,lx,ly,fwx,fwy,scr,f->region);
   }
   if(f->active&&f->down&&f->region==0){ux=fwx;uy=fwy;}
   if(f->active&&f->down&&!f->escalated){long held=millis()-f->down_at;
    if(f->region==R_UI+UI_EJECT){unsigned pct=(unsigned)(held*100/UI_EJECT_HOLD_MS);state->hold_progress=pct>100?100:pct/5*5;
     if(held>=UI_EJECT_HOLD_MS+200){f->escalated=1;command(K_USB_STOP,2,f->slot,0,0);fprintf(stderr,"EJECT USB%d: done\n",f->slot);}}
    if(f->region==R_UI+UI_MENU&&!state->set_open&&held>=SETTINGS_HOLD_MS){f->escalated=1;state->pressed&=~(1u<<UI_MENU);
     if(source>=0){fingers[source].region=-1;source=-1;release=10;}   /* let the player's screen go */
     set_open(1);}
    if(f->region==R_SET){int ms;
     if(!sdrag&&(abs(fwx-sx)>SET_DRAG||abs(fwy-sy)>SET_DRAG)){sdrag=1;set_release();}   /* a drag: no tap, no hold */
     if(sdrag&&state->set_open==1){if(sy>=SET_HEAD_H&&sy<set_bottom(state->set_changed!=0))state->set_scroll=set_clamp(sscroll+sy-fwy,state->set_changed!=0);}
     else if((ms=set_hold_ms(state->set_zone,state->set_item))){unsigned pct=(unsigned)(held*100/ms);state->hold_progress=pct>100?100:pct/5*5;
      if(held>=ms){f->escalated=1;set_held(state->set_zone,state->set_item);}}}
   }
   if(f->active&&!f->down){
    if(f->region==R_SET){int z=state->set_zone,it=state->set_item,tap=!sdrag&&!f->escalated;sfinger=-1;
     if(state->set_open==1||state->set_open>=3){set_release();if(tap)set_tap(z,it);}}
    if(f->region>=R_UI){int item=f->region-R_UI;state->pressed&=~(1u<<item);
     if(item<UI_NAV&&!f->escalated){if(state->set_open)set_open(0);command(ui_nav_key[item],0,0,0,0);command(ui_nav_key[item],2,0,0,0);
      /* Only the browse buttons are remembered: SOURCE (tapped again: back to the screen before) and SEARCH are told
         by the screen itself, and the browse screen they lead back to keeps its own button lit. */
      if(item==UI_BROWSE||item==UI_TAGLIST||item==UI_PLAYLIST)state->ui_nav=item;}
     if(item==UI_MENU&&!f->escalated&&!go){
      if(state->set_open==1||state->set_open>=3)set_close();
      else if(!state->set_open){command(K_MENU,0,0,0,0);command(K_MENU,2,0,0,0);}}
     if(item==UI_EJECT&&!f->escalated){command(K_USB_STOP,2,f->slot,0,0);fprintf(stderr,"EJECT USB%d: released early, cancelled\n",f->slot);}
     if(item==UI_EJECT)state->hold_progress=0;}
    if(f->region<=R_DECKBTN)deck_button_up(f->region);
    if(source==i){source=-1;release=10;}f->active=0;
   }
  }
  /* The firmware's own touch panel (a TSC2007, upside down in x): one report per pass while a finger is on the
     picture, then a few "up" reports so a release is never missed. */
  if(source>=0||release){struct report r={source>=0,0,37+(FW_W-ux)*3976/FW_W,72+uy*3856/FW_H};if(write(out,&r,sizeof(r))!=sizeof(r))perror("touch report");if(source<0)release--;}
 }
 for(int i=0;i<10;i++)if(fingers[i].active){struct finger *f=&fingers[i];   /* let go of anything still held */
  if(f->region<=R_DECKBTN)deck_button_up(f->region);
  if(f->region==R_UI+UI_EJECT)command(K_USB_STOP,2,f->slot,0,0);}
 if(source>=0||release){struct report r={0,0,37+(FW_W-ux)*3976/FW_W,72+uy*3856/FW_H};for(int i=0;i<10;i++)if(write(out,&r,sizeof r)<0)break;}
 if(state->set_open&&state->set_open!=2)set_open(0);   /* the touch panel is gone: the list could not be closed */
 go_menu_up();
 state->pressed=0;state->hold_progress=0;
 return 0;
}
