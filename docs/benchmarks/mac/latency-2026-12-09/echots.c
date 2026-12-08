/* Raw-mode echo that logs when each byte arrived and when its echo was written (CLOCK_MONOTONIC ms). */
#include <stdio.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(int c,char**v){ struct termios t; tcgetattr(0,&t); cfmakeraw(&t); tcsetattr(0,TCSANOW,&t);
 FILE*f=fopen(v[1],"w"); char b[64]; ssize_t n;
 while((n=read(0,b,sizeof b))>0){ double r=now(); write(1,b,(size_t)n); fprintf(f,"%.3f %.3f\n",r,now()); fflush(f);} return 0; }
