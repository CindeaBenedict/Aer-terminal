/* Floor: PTY round trip through cat (write 1 byte to master, wait for the echo), no terminal. */
#include <util.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
static int cmp(const void*a,const void*b){double x=*(double*)a,y=*(double*)b;return x<y?-1:x>y;}
int main(void){ int m; struct termios t; pid_t p=forkpty(&m,NULL,NULL,NULL);
 if(!p){ tcgetattr(0,&t); cfmakeraw(&t); tcsetattr(0,TCSANOW,&t); execl("/bin/cat","cat",(char*)0); _exit(1);} 
 usleep(300000); double d[300]; char c='a',b[64]; srand(1);
 for(int i=0;i<300;i++){ usleep(3000+rand()%25000); uint64_t t0=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
  write(m,&c,1); struct pollfd f={m,POLLIN,0}; poll(&f,1,1000); read(m,b,sizeof b);
  d[i]=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-t0)/1e6; }
 qsort(d,300,sizeof d[0],cmp); printf("pty+cat round trip: p50=%.3f p95=%.3f p99=%.3f max=%.3f ms\n",d[150],d[284],d[296],d[299]); return 0; }
