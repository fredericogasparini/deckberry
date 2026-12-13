/* The calculations of the player shim (handoff/shim-logic.h): SEARCH without accents and the whole-BPM tempo fader.
   gcc -O2 -Wall -o /tmp/test-shim pc/test-shim.c && /tmp/test-shim */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../handoff/shim-logic.h"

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
 puts("test-shim: ok");
 return 0;
}
