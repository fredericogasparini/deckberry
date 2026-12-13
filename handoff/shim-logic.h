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
