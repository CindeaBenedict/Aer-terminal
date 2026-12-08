#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <time.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(void){ double t0=now(); @autoreleasepool{
 [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
 [NSApp setMainMenu:[[NSMenu alloc]init]]; [NSApp finishLaunching];
 NSWindow*w=[[NSWindow alloc]initWithContentRect:NSMakeRect(0,0,800,600) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskFullSizeContentView backing:NSBackingStoreBuffered defer:NO];
 NSView*v=[[NSView alloc]initWithFrame:NSMakeRect(0,0,800,600)]; CALayer*l=[CALayer layer]; [v setLayer:l];[v setWantsLayer:YES];[w setContentView:v];
 [w center]; [w makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES];
 NSEvent*e; while((e=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantPast] inMode:NSDefaultRunLoopMode dequeue:YES]))[NSApp sendEvent:e];
 l.backgroundColor=CGColorGetConstantColor(kCGColorBlack); [CATransaction flush];
 printf("%.2f\n",now()-t0);
}}
