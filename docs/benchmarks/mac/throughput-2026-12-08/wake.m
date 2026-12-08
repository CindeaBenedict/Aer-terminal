// Drain `cat FILE` through a PTY with three wait strategies; print MiB/s.
#import <AppKit/AppKit.h>
#include <util.h>
#include <sys/event.h>
#include <time.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static int m, kq, done; static long total; static uint8_t buf[65536];
static void drain(void){ for(;;){ ssize_t n=read(m,buf,sizeof buf); if(n>0){total+=n;continue;} if(n<0&&errno==EAGAIN)return; done=1; return; } }
static pid_t spawn(const char*f){ pid_t p=forkpty(&m,NULL,NULL,NULL); if(p==0){ struct termios t; tcgetattr(0,&t); cfmakeraw(&t); tcsetattr(0,TCSANOW,&t); execl("/bin/cat","cat",f,NULL); _exit(1);} fcntl(m,F_SETFL,O_NONBLOCK); return p; }
static void cb(CFFileDescriptorRef f, CFOptionFlags t, void*i){ (void)t;(void)i; }
int main(int argc,char**argv){ int mode=atoi(argv[1]); const char*f=argv[2];
 if(mode==2){ [NSApplication sharedApplication]; }
 spawn(f); kq=kqueue(); struct kevent ev; EV_SET(&ev,m,EVFILT_READ,EV_ADD,0,0,0); kevent(kq,&ev,1,NULL,0,NULL);
 CFFileDescriptorRef fd=NULL; 
 if(mode){ fd=CFFileDescriptorCreate(NULL,kq,false,cb,NULL); CFRunLoopAddSource(CFRunLoopGetMain(),CFFileDescriptorCreateRunLoopSource(NULL,fd,0),kCFRunLoopCommonModes); }
 double t0=now(); long wakes=0;
 while(!done){
   if(mode==0){ struct kevent o; kevent(kq,NULL,0,&o,1,NULL); }
   else { if(mode==2) [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantPast] inMode:NSDefaultRunLoopMode dequeue:NO];
          CFFileDescriptorEnableCallBacks(fd,kCFFileDescriptorReadCallBack); CFRunLoopRunInMode(kCFRunLoopDefaultMode,1e10,true);
          struct kevent o; struct timespec z={0,0}; kevent(kq,NULL,0,&o,1,&z);
          if(mode==2){ NSEvent*e; while((e=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantPast] inMode:NSDefaultRunLoopMode dequeue:YES]))[NSApp sendEvent:e]; } }
   wakes++; drain(); }
 double t=now()-t0; printf("mode %d: %.1f MiB/s, %ld wakes, %.1f KiB/wake, %.1f us/wake\n",mode,total/1048576.0/t,wakes,total/1024.0/wakes,t*1e6/wakes);
}
