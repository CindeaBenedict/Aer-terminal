#include <ApplicationServices/ApplicationServices.h>
#include <stdlib.h>
#include <unistd.h>
int main(int c,char**v){ int n=atoi(v[1]); srand(atoi(v[2]));
 for(int i=0;i<n;i++){ CGEventRef d=CGEventCreateKeyboardEvent(NULL,0,true),u=CGEventCreateKeyboardEvent(NULL,0,false);
  CGEventPost(kCGHIDEventTap,d); CGEventPost(kCGHIDEventTap,u); CFRelease(d); CFRelease(u);
  usleep(3000+rand()%25000); } return 0; }
