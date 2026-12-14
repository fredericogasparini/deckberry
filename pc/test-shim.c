/* The calculations of the player shim (handoff/shim-logic.h): SEARCH without accents and the whole-BPM tempo fader.
   gcc -O2 -Wall -o /tmp/test-shim pc/test-shim.c && /tmp/test-shim */
#include <assert.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static long long fake_now=5000000;static long long now_us(void){return fake_now;}
#define BT_FIFO "/tmp/test-shim-bt"
#include "../handoff/bt-tee.h"
/* The copy of the master for a Bluetooth speaker (handoff/bt-tee.h). */
static void test_bt_tee(void){
 static char in[20000],out[70000];for(int i=0;i<(int)sizeof in;i++)in[i]=(char)(i*7);
 unlink(BT_FIFO);
 bt_tee("rx3out",6,2,in,64);assert(bt_fd<0);                      /* no FIFO: nothing happens */
 assert(!mkfifo(BT_FIFO,0600));
 bt_tee("rx3out",6,2,in,64);assert(bt_fd<0);                      /* looked for once a second, not every block */
 fake_now+=2000000;
 bt_tee("rx3cue",6,2,in,64);bt_tee("rx3out",2,2,in,64);assert(bt_fd<0);   /* headphones, another format */
 bt_tee("rx3out",6,2,in,64);assert(bt_fd>=0&&read(bt_fd,out,sizeof out)==512&&!memcmp(in,out,512));
 bt_tee("rx3out",6,2,in,2500);assert(read(bt_fd,out,sizeof out)==20000&&!memcmp(in,out,20000));
 for(int i=0;i<1000;i++)bt_tee("rx3out",6,2,in,64);               /* nobody reading: drops, never blocks */
 int n=(int)read(bt_fd,out,sizeof out);assert(n>0&&n%512==0);     /* and only whole blocks */
 unlink(BT_FIFO);
}
#include "../handoff/shim-logic.h"

static void test_rec_folder(void){
 char d[]="/tmp/rx3-test-rec-XXXXXX",dir[64],f[128];assert(mkdtemp(d));snprintf(dir,sizeof dir,"%s/PIONEER REC",d);
 assert(rec_folder(dir)&&!access(dir,F_OK));   /* a new stick: the folder is made */
 for(int k=1;k<=11;k++){                        /* cut off again and again: each one is kept */
  snprintf(f,sizeof f,"%s/RECTMP.WAV",dir);FILE *o=fopen(f,"w");assert(o);fprintf(o,"%d",k);fclose(o);
  assert(rec_folder(dir)&&access(f,F_OK));}
 for(int k=1;k<=11;k++){int v=0;snprintf(f,sizeof f,"%s/UNFINISHED%02d.WAV",dir,k);FILE *i=fopen(f,"r");assert(i&&fscanf(i,"%d",&v)==1&&v==k);fclose(i);unlink(f);}
 rmdir(dir);rmdir(d);
}
static void test_stick_path(void){
 const char *m="rootfs / rootfs rw 0 0\n/dev/sda1 /media/usb1/sda1 vfat rw 0 0\n/dev/sdb2 /media/usb2/sdb2 exfat rw 0 0\n";
 char p[64];
 assert(stick_path(m,1,p,sizeof p)&&!strcmp(p,"/media/usb1/sda1"));
 assert(stick_path(m,2,p,sizeof p)&&!strcmp(p,"/media/usb2/sdb2"));
 assert(!stick_path("tmpfs /tmp tmpfs rw 0 0\n",1,p,sizeof p));
}
int main(void){
 uint16_t in[]={'n','i',0xF1,'o',0xE9,0xD7,0x178,0x4E2D,0,'x'},out[10];
 assert(shape_folded(out,in,10)==8);
 assert(out[0]=='N'&&out[2]=='N'&&out[4]=='E'&&out[5]==0xD7&&out[6]=='Y'&&out[7]==0x4E2D);
 assert(shape_folded(out,in,3)==3&&shape_folded(0,in,3)==0);
 /* The firmware's ranges {A, B, C} (Tempo::STEP_TBL_): 6, 10 and 16 %. It plays trunc(s*A*C*100) steps of B/10000. */
 static const struct tempo_step range[3]={{6,2,0.5},{10,5,0.2},{16,5,0.2}};
 static const double bases[]={87,124,174.5};
 for(int r=0;r<3;r++)for(int b=0;b<3;b++){
  const struct tempo_step *t=&range[r];double base=bases[b];int kmax=(int)(t->a*t->c*100+1e-6);
  assert(whole_bpm_slider(1.f,base,t)<=1.f&&whole_bpm_slider(-1.f,base,t)>=-1.f);
  for(int i=-1000;i<=1000;i++){
   float s=whole_bpm_slider(i/1000.f,base,t);
   int k=(int)(s*(t->a*t->c*100));assert(k>=-kmax&&k<=kmax);
   double bpm=base*(1+k*t->b/10000.0);
   assert(fabs(bpm-floor(bpm+0.5))<=base*t->b/20000.0+1e-9);   /* within half a firmware step of a whole BPM */
  }
 }
 assert(whole_bpm_slider(0.f,124,&range[0])==0.f);
 test_bt_tee();test_stick_path();test_rec_folder();
 puts("test-shim: ok");
 return 0;
}
