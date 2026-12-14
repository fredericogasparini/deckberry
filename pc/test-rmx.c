/* The RMX's row (handoff/rmx/roll/rx3_rmx.c) with a stand-in brush: what each cell draws and what a touch does. With an
   argument it also writes the boxes and words of both pages there, for a picture.
   It is ARM code like the player's, so it runs under qemu in the build container:
   docker run --rm -v "$PWD:/w:ro" -w /w rx3-pc sh -c 'arm-linux-gnueabi-gcc -O2 -w -static -ffunction-sections -Wl,--gc-sections \
     -Wl,--unresolved-symbols=ignore-all -o /tmp/t pc/test-rmx.c && qemu-arm /tmp/t' */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../handoff/rmx/roll/rx3_rmx.c"

void rx3_log_line(const char *s){(void)s;}
void rx3_log_number(const char *s,unsigned long v){(void)s;(void)v;}
uint64_t rx3_now_us(void){static uint64_t t;return t+=1000;}

static FILE *out;
static char words[512];
static void box(int x1,int y1,int x2,int y2,uint32_t c){
    assert(x1>=0&&x2<1280&&x1<=x2&&y1>=0&&y2<=80&&y1<=y2);
    if(out)fprintf(out,"box %d %d %d %d %06x\n",x1,y1,x2,y2,c);
}
static void text(int x1,int x2,int cy,const char *s,unsigned int ink){
    assert(cy-10>=0&&cy+10<=80&&!(x1<640&&x2>640));
    strcat(words,s);strcat(words,"|");
    if(out)fprintf(out,"text %d %d %d %u %s\n",x1,x2,cy,ink,s);
}
static const struct rx3_pad_brush brush={box,text};
static void paint(void){
    words[0]=0;
    for(unsigned int w=0;w<RMX_W_COUNT;w++)if(rmx_cells[w].x2>=rmx_cells[w].x1)rmx_paint(w,rmx_cells[w].x1,rmx_cells[w].x2,&brush);
}
static void tap(unsigned int w,unsigned int value,unsigned int lower){
    rmx_slider_set(w,value,lower,0);rmx_slider_set(w,value,lower,1);
}

int main(int argc,char **argv){
    rmx_set.mode=2;                                   /* armed, whatever the AUX selector says */
    rmx_armed_now=1;
    rmxs_reset(&rmx_s);
    if(argc>1)out=fopen(argv[1],"w");
    paint();
    assert(strstr(words,"OVERDUB|HOLD|KICK|SNARE|CLAP|HI HAT|")&&strstr(words,"BPM >|1/8|1/4|1/2|1/1|2/1|"));
    /* cells do not overlap and stay clear of the seam */
    for(int p=0;p<2;p++)for(int i=0,end=0;i<RMX_W_COUNT;i++){struct rx3_pad_cell c=rmx_page_cells[p][i];
        if(c.x2<c.x1)continue;assert(c.x1>end&&!(c.x1<640&&c.x2>640));end=c.x2;}
    tap(RMX_W_TOG,500,0);assert(rmx_s.overdub);
    tap(RMX_W_TOG,500,0);assert(!rmx_s.overdub);
    tap(RMX_W_TOG,500,1);assert(rmx_s.hold);
    tap(RMX_W_TOG,500,1);assert(!rmx_s.hold);
    tap(RMX_W_SOUNDS,900,0);assert(rmx_selected==1);   /* SNARE */
    tap(RMX_W_SOUNDS,100,1);assert(rmx_selected==2);   /* CLAP */
    tap(RMX_W_SOUNDS,900,1);assert(rmx_selected==3);   /* HI HAT */
    rmx_slider_set(RMX_W_XPAD,0,0,0);assert(rmx_s.roll_on&&rmx_s.length==rmx_zone_length[RMXS_ZONES-1]);   /* 1/8 on the left */
    rmx_slider_set(RMX_W_XPAD,1000,0,0);assert(rmx_s.length==rmx_zone_length[0]);                           /* 2 beats on the right */
    rmx_slider_set(RMX_W_XPAD,1000,0,1);assert(!rmx_s.roll_on);
    tap(RMX_W_BPM,500,0);assert(rmx_page==1);
    rmx_set_manual(12000u);                          /* no music in the test */
    tap(RMX_W_XPAD,1000,0);assert(rmx_manual_bpm100==24000u);   /* x2 of 120 */
    tap(RMX_W_XPAD,0,0);assert(rmx_manual_bpm100==12000u);      /* /2 */
    tap(RMX_W_XPAD,700,0);assert(rmx_manual_bpm100==12100u);    /* + */
    tap(RMX_W_XPAD,250,0);assert(rmx_manual_bpm100==12000u);    /* - */
    tap(RMX_W_KEY,100,0);assert(!rmx_manual_bpm100);            /* AUTO */
    /* AUTO, no deck tempo, no music: the number blinks; with the deck's tempo it is steady, and it is the deck's */
    rmx_set.tempo_auto=1;rmx_set.fallback_bpm=120;
    int seen=0,gone=0;
    for(int i=0;i<3000;i++){if(rmx_tempo_hidden())gone++;else seen++;}
    assert(seen>500&&gone>500);
    while(!rmx_tempo_hidden()){}
    paint();assert(!strstr(words,"120.0"));
    while(rmx_tempo_hidden()){}
    paint();assert(strstr(words,"120.0"));
    rmx_tempo_state.pub_bpm100=9500;rmx_tempo_state.pub_locked=1;       /* heard at 3/4 of it */
    rmxt_hint(&rmx_tempo_state,12700);
    for(int i=0;i<3000;i++)assert(!rmx_tempo_hidden());
    paint();assert(strstr(words,"127.0"));
    rmxt_hint(&rmx_tempo_state,0);paint();assert(strstr(words,"95.0"));
    unsigned int q=rmx_quant;tap(RMX_W_SOUNDS,500,0);assert(rmx_quant!=q);
    if(out)fprintf(out,"page\n");
    paint();assert(strstr(words,"AUTO|TAP|QUANTIZE|< RMX|/2|-|")&&strstr(words,"+|x2|"));
    tap(RMX_W_BPM,500,0);assert(rmx_page==0);
    if(out)fclose(out);
    puts("test-rmx: ok");
    return 0;
}
