/* test-settings.c -- PC-only checks for handoff/settings-ui.h (the SETTINGS list: choices, touch areas, the file).
   gcc -O2 -Wall -Wno-unused-function -o /tmp/test-settings pc/test-settings.c && /tmp/test-settings */
#include <stdlib.h>
#include "../handoff/settings-ui.h"
static int fails;
#define CHECK(c) do{if(!(c)){fprintf(stderr,"%s:%d: FAIL %s\n",__FILE__,__LINE__,#c);fails++;}}while(0)
static int find(const char *env){for(int i=0;i<SET_N;i++)if(set_items[i].env&&!strcmp(set_items[i].env,env))return i;return -1;}
static void slurp(const char *p,char *b,size_t n){FILE *f=fopen(p,"r");size_t k=f?fread(b,1,n-1,f):0;b[k]=0;if(f)fclose(f);}
int main(void){
 CHECK(SET_N<=SET_MAX&&set_items[0].kind==SET_METERS);
 for(int i=0;i<SET_N;i++){const struct set_item *s=&set_items[i];
  CHECK((s->kind==SET_CHOICE)==(s->env!=0));
  for(int k=0;k<s->n;k++){CHECK(s->names[k]&&s->values[k]&&strlen(s->names[k])<SET_TEXT);CHECK(set_index(i,s->values[k])==k);
   CHECK(set_next(i,set_next(i,k,1),-1)==k);}}
 int jog=find("RX3_JOG_SCALE"),rmx=find("RX3_RMX"),filter=find("RX3_FILTER");
 CHECK(set_index(jog,"0.85")==-1&&set_index(jog,0)==0&&set_index(jog,"")==0&&set_next(jog,-1,1)==0);
 CHECK(set_index(filter,"area-sharp")==1);
 /* Every item can be reached, and is hit at its centre, with and without the bar. */
 for(int bar=0;bar<2;bar++){int max=set_scroll_max(bar);CHECK(max>0&&set_clamp(-5,bar)==0&&set_clamp(max+9,bar)==max);
  for(int i=0;i<SET_N;i++){int sc=set_clamp(set_item_y(i,0)-SET_HEAD_H-100,bar),y=set_item_y(i,sc),h=set_item_h(i),it,k=set_items[i].kind,dead=k==SET_SECTION||k==SET_METERS;
   CHECK(y>=SET_HEAD_H&&y+h<=set_bottom(bar));
   int l=set_hit(sc,bar,SET_BOX_X+20,y+h/2,&it);CHECK(it==(dead?-1:i));
   int pick=k==SET_CHOICE||k==SET_PICK;
   CHECK(l==(dead?SZ_NONE:pick?SZ_PREV:SZ_ITEM));
   CHECK(set_hit(sc,bar,SET_BOX_X+SET_BOX_W-20,y+h/2,&it)==(dead?SZ_NONE:pick?SZ_NEXT:SZ_ITEM));
   CHECK(set_hit(sc,bar,200,y+h/2,&it)==(k==SET_LINK?SZ_ITEM:SZ_NONE));}}
 {int it;CHECK(set_hit(0,1,SET_RESTART_X+9,760,&it)==SZ_RESTART&&set_hit(0,1,SET_DISCARD_X+9,760,&it)==SZ_DISCARD&&it==-1);
  int z=set_hit(0,0,SET_RESTART_X+9,760,&it);CHECK(z!=SZ_RESTART&&z!=SZ_DISCARD);
  CHECK(set_hit(300,0,1220,30,&it)==SZ_CLOSE&&set_hit(300,0,600,30,&it)==SZ_NONE);}
 CHECK(about_hit(ABOUT_CLOSE_X+20,ABOUT_Y+30)==SZ_CLOSE&&about_hit(20,400)==SZ_CLOSE&&about_hit(640,400)==SZ_NONE);
 /* The Bluetooth window: what rx3-bt.py wrote (paired speakers first, whatever the order), its rows and buttons. */
 {char p[]="/tmp/test-bt-XXXXXX";int bfd=mkstemp(p),row;struct bt_view v;CHECK(bfd>=0);
  const char *t="B CONNECTED\nS Could not connect\nW\nW AA:BB:CC:DD:EE:02\nD AA:BB:CC:DD:EE:02 - Other\nD AA:BB:CC:DD:EE:01 C My Speaker\njunk\n";CHECK(write(bfd,t,strlen(t))>0);close(bfd);
  CHECK(bt_read(p,&v)&&v.n==2&&v.mine==1&&!strcmp(v.link,"CONNECTED")&&!strcmp(v.status,"Could not connect")&&v.busy&&!strcmp(v.connecting,"AA:BB:CC:DD:EE:02"));
  CHECK(!strcmp(v.dev[0].mac,"AA:BB:CC:DD:EE:01")&&v.dev[0].flag=='C'&&!strcmp(v.dev[0].name,"My Speaker")&&v.dev[1].flag=='-');
  int right=BT_ROW_X+BT_ROW_W-20,y0=bt_row_y(&v,0)+10,y1=bt_row_y(&v,1)+10;
  CHECK(bt_hit(&v,400,y0,&row)==SZ_BT_ROW&&row==0&&bt_hit(&v,right,y0,&row)==SZ_BT_ROW&&row==0);   /* connected: all of it */
  v.dev[0].flag='P';CHECK(bt_hit(&v,right,y0,&row)==SZ_BT_SIDE&&row==0&&bt_hit(&v,400,y0,&row)==SZ_BT_ROW);v.dev[0].flag='C';
  CHECK(bt_hit(&v,right,y1,&row)==SZ_BT_ROW&&row==1);              /* not paired: no button */
  CHECK(bt_hit(&v,400,bt_other_head_y(&v)+10,&row)==SZ_NONE&&row==-1&&bt_hit(&v,400,y1+SET_ROW_H,&row)==SZ_NONE);
  CHECK(bt_hit(&v,BT_REFRESH_X+9,BT_BUTTON_Y+9,&row)==SZ_BT_REFRESH);
  CHECK(bt_hit(&v,BT_CLOSE_X+20,BT_Y+30,&row)==SZ_CLOSE&&bt_hit(&v,20,400,&row)==SZ_CLOSE);
  /* Many of both: two rows stay for the search, and it all fits above the button. */
  FILE *o=fopen(p,"w");for(int i=0;i<20;i++)fprintf(o,"D AA:BB:CC:DD:EE:%02d %c s\n",i,i<10?'P':'-');fclose(o);
  CHECK(bt_read(p,&v)&&v.n==BT_ROWS&&v.mine==BT_ROWS-BT_OTHER_MIN&&v.dev[v.mine].flag=='-');
  CHECK(bt_row_y(&v,v.n-1)+SET_ROW_H<=BT_BUTTON_Y&&BT_Y+BT_H<=800&&BT_Y>=SET_HEAD_H);
  o=fopen(p,"w");fputs("D AA:BB:CC:DD:EE:09 - s\n",o);fclose(o);CHECK(bt_read(p,&v)&&v.mine==0&&bt_row_y(&v,0)==BT_LIST_Y+BT_HEAD_H);
  unlink(p);CHECK(!bt_read(p,&v)&&v.n==0);}
 CHECK(SET_DISCARD_X+SET_DISCARD_W<SET_RESTART_X&&SET_CLOSE_X>1176&&SET_ROW_H>=64);
 /* The file: one change keeps every other line, a value set by hand included; an empty value is written too. */
 char path[]="/tmp/test-settings-XXXXXX",b[1024];int fd=mkstemp(path),ix[SET_MAX]={0};CHECK(fd>=0);
 {const char *t="# mine\nRX3_JOG_SCALE=0.85\nRX3_RMX=1\nRX3_RMX_LEVEL_CC=0x05";CHECK(write(fd,t,strlen(t))>0);close(fd);}
 ix[rmx]=0;CHECK(set_save(path,1u<<rmx,ix));slurp(path,b,sizeof b);
 CHECK(!strcmp(b,"# mine\nRX3_JOG_SCALE=0.85\nRX3_RMX_LEVEL_CC=0x05\nRX3_RMX=0\n"));
 ix[jog]=0;CHECK(set_save(path,1u<<jog,ix));slurp(path,b,sizeof b);
 CHECK(strstr(b,"RX3_JOG_SCALE=\n")&&!strstr(b,"0.85")&&strstr(b,"RX3_RMX=0\n"));
 unlink(path);CHECK(set_save(path,1u<<rmx,ix));slurp(path,b,sizeof b);CHECK(strstr(b,"RX3_RMX=0\n")!=0);unlink(path);
 CHECK(!set_save("/nonexistent/x",1u<<rmx,ix)&&!set_save(0,1,ix)&&!set_save("",1,ix));
 if(fails){fprintf(stderr,"%d check(s) failed\n",fails);return 1;}
 puts("test-settings: ok");return 0;}
