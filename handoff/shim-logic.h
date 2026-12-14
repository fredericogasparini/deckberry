/* The parts of control-shim.c that are plain calculation, with no firmware address, so that pc/test-shim.c can check them
   on the PC. */
#ifndef RX3_SHIM_LOGIC_H
#define RX3_SHIM_LOGIC_H
#include <stdint.h>
/* SEARCH without accents: a-z and the accented Latin-1 letters become the plain capital, one unit for one. */
static const char latin1_fold[65]=          /* U+00C0..U+00FF; '.' = leave as it is (the multiply and divide signs) */
 "AAAAAAACEEEEIIIIDNOOOOO.OUUUUYTS"
 "AAAAAAACEEEEIIIIDNOOOOO.OUUUUYTY";
static int shape_folded(uint16_t *dst,const uint16_t *src,unsigned n){
 if(!dst||!src)return 0;
 unsigned i;for(i=0;i<n;i++){unsigned c=src[i];if(!c)break;
  if(c>='a'&&c<='z')c-=32;else if(c>=0xc0&&c<=0xff&&latin1_fold[c-0xc0]!='.')c=(unsigned char)latin1_fold[c-0xc0];else if(c==0x178)c='Y';
  dst[i]=(uint16_t)c;}
 return (int)i;}
/* Where stick <port> (1, 2) is mounted, from the chroot's mount table ("<dev> /media/usbN/<part> <type> ..."). */
static int stick_path(const char *mounts,int port,char *out,int size){
 char want[]=" /media/usb0/";want[11]=(char)('0'+port);
 for(const char *p=mounts;*p;p++){int i=0;while(want[i]&&p[i]==want[i])i++;
  if(want[i])continue;
  int n=0;for(p++;p[n]&&p[n]!=' '&&p[n]!='\n'&&n<size-1;n++)out[n]=p[n];
  out[n]=0;return 1;}
 return 0;}
/* The folder the player records into. A RECTMP.WAV in it is a recording that was cut off (power, crash); the recorder
   would empty it, so it is first renamed UNFINISHED01.WAV, 02... 0: it is still there. */
static int rec_folder(const char *dir){
 char tmp[128],keep[128];int n=strlen(dir);if(n>100)return 0;
 mkdir(dir,0755);
 strcpy(tmp,dir);strcpy(tmp+n,"/RECTMP.WAV");if(access(tmp,0))return 1;
 strcpy(keep,dir);strcpy(keep+n,"/UNFINISHED00.WAV");
 for(int k=1;k<100;k++){keep[n+11]=(char)('0'+k/10);keep[n+12]=(char)('0'+k%10);if(access(keep,0))return !rename(tmp,keep);}
 return 0;}
/* Tempo fader in whole BPM: see control-shim.c. */
struct tempo_step{int a,b;double c;};
static int round_int(double x){return x>=0?(int)(x+.5):-(int)(-x+.5);}
/* The fader position s for the whole BPM nearest to the one s asks for, base = the track's BPM. */
static float whole_bpm_slider(float s,double base,const struct tempo_step *st){
 double q=st->a*st->c*100,step=st->b/10000.0;   /* q: fader units per firmware step, step: one step as a fraction */
 int kmax=(int)(q+1e-6),k=(int)(s*q);
 int n=round_int(base*(1+k*step));
 double hi=base*(1+kmax*step),lo=base*(1-kmax*step);
 if(n>hi)n=(int)hi;
 if(n<lo){n=(int)lo;if(n<lo)n++;}
 k=round_int((n/base-1)/step);
 if(k>kmax)k=kmax;
 if(k<-kmax)k=-kmax;
 return k==kmax?1.f:k==-kmax?-1.f:k?(float)((k+(k>0?.5:-.5))/q):0.f;   /* mid-step, so trunc() lands on k */
}
#endif
