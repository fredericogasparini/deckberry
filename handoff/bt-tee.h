/* A copy of the master for the Bluetooth speaker: rx3-bt.py reads it from this FIFO. Included by fbshim.c (and by
   pc/test-shim.c), which declare open, write and now_us. */
#ifndef RX3_BT_TEE_H
#define RX3_BT_TEE_H
#ifndef BT_FIFO
#define BT_FIFO "/tmp/rx3-bt-audio"
#endif
static int bt_fd=-1;static long long bt_tried;
/* Read-write and non-blocking: the audio thread never waits and never gets SIGPIPE; with nobody reading, or a slow
   reader, the pipe is full and the block is dropped. Writes of 4096 bytes or less go in whole or not at all, so a
   drop never splits a frame. format 6 is S24_LE: 8 bytes a stereo frame. */
static void bt_tee(const char *target,int format,int channels,const void *buf,long frames){
 if(target[3]!='o'||format!=6||channels!=2||frames<=0)return;   /* "rx3out" is the master, "rx3cue" the headphones */
 if(bt_fd<0){long long t=now_us();if(bt_tried&&t-bt_tried<1000000)return;bt_tried=t;
  bt_fd=open(BT_FIFO,02|04000);if(bt_fd<0)return;}   /* O_RDWR|O_NONBLOCK */
 const char *p=buf;for(unsigned n=(unsigned)frames*8;n;){unsigned k=n>4096?4096:n;if(write(bt_fd,p,k)!=(int)k)break;p+=k;n-=k;}
}
#endif
