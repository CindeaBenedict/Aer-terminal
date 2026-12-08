/* Floor: drain `cat FILE` through a PTY with a bare reader (no parsing). argv[2]=raw → child sets raw mode (no OPOST). */
#include <util.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
int main(int c,char**v){ int m; pid_t p=forkpty(&m,NULL,NULL,NULL);
 if(!p){ if(c>2){struct termios t;tcgetattr(1,&t);if(!strcmp(v[2],"raw"))cfmakeraw(&t);if(!strcmp(v[2],"utf8"))t.c_iflag|=IUTF8;tcsetattr(1,TCSANOW,&t);} execl("/bin/cat","cat",v[1],(char*)0); _exit(1);} 
 static char b[65536]; ssize_t n; long tot=0; uint64_t t0=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
 while((n=read(m,b,sizeof b))>0) tot+=n;
 double s=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-t0)/1e9; waitpid(p,0,0);
 printf("%-8s %-6s %.1f MiB/s\n",strrchr(v[1],'/')+1,c>2?v[2]:"cooked",tot/1048576.0/s); return 0; }
