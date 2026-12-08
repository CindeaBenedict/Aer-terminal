/* aer_desktop on macOS: the system appearance (NSApp.effectiveAppearance, observed with KVO)
 * and notifications (UserNotifications; needs an app bundle, otherwise the Dock icon bounces).
 * Manual reference counting, like win_mac.m. */
#include <stdio.h>
#import <AppKit/AppKit.h>
#import <UserNotifications/UserNotifications.h>

#include <stdlib.h>

#include "desktop.h"

@interface AerAppearance : NSObject {
@public
    aer_desktop_scheme_cb cb;
    void *ud;
}
@end

struct aer_desktop {
    AerAppearance *obs;
    bool watching, asked;
};

static int current_scheme(void)
{
    NSAppearanceName n = [[NSApp effectiveAppearance] bestMatchFromAppearancesWithNames:@[
        NSAppearanceNameAqua, NSAppearanceNameDarkAqua
    ]];
    return [n isEqualToString:NSAppearanceNameDarkAqua] ? AER_SCHEME_DARK : AER_SCHEME_LIGHT;
}

@implementation AerAppearance
- (void)observeValueForKeyPath:(NSString *)k ofObject:(id)o change:(NSDictionary *)c context:(void *)x
{
    (void)k; (void)o; (void)c; (void)x;
    if (cb) cb(ud, current_scheme());
}
@end

aer_desktop *aer_desktop_new(aer_loop *loop, aer_desktop_scheme_cb on_scheme, void *ud)
{
    (void)loop; /* AppKit delivers both services on the main run loop */
    aer_desktop *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->obs = [[AerAppearance alloc] init];
    d->obs->cb = on_scheme;
    d->obs->ud = ud;
    return d;
}

void aer_desktop_free(aer_desktop *d)
{
    if (!d) return;
    @autoreleasepool {
        if (d->watching) [NSApp removeObserver:d->obs forKeyPath:@"effectiveAppearance"];
        [d->obs release];
    }
    free(d);
}

int aer_desktop_watch_scheme(aer_desktop *d)
{
    if (d->watching) return 0;
    @autoreleasepool {
        [NSApp addObserver:d->obs forKeyPath:@"effectiveAppearance" options:0 context:NULL];
        d->watching = true;
        if (d->obs->cb) d->obs->cb(d->obs->ud, current_scheme());
    }
    return 0;
}

void aer_desktop_notify(aer_desktop *d, const char *title, const char *body)
{
    @autoreleasepool {
        if (![[NSBundle mainBundle] bundleIdentifier]) { /* unbundled: no notification centre */
            [NSApp requestUserAttention:NSInformationalRequest];
            return;
        }
        UNUserNotificationCenter *c = [UNUserNotificationCenter currentNotificationCenter];
        if (!d->asked) { /* first use: the system asks the user once */
            d->asked = true;
            [c requestAuthorizationWithOptions:UNAuthorizationOptionAlert | UNAuthorizationOptionSound
                             completionHandler:^(BOOL granted, NSError *err) {
                                 if (!granted) fprintf(stderr, "aer: notifications not authorised%s%s\n", err ? ": " : "",
                                                       err ? [[err localizedDescription] UTF8String] : "");
                             }];
        }
        UNMutableNotificationContent *n = [[[UNMutableNotificationContent alloc] init] autorelease];
        NSString *t = [NSString stringWithUTF8String:title], *b = [NSString stringWithUTF8String:body];
        n.title = t ? t : @"aer";
        n.body = b ? b : @"";
        NSString *ident = [[NSUUID UUID] UUIDString];
        UNNotificationRequest *r = [UNNotificationRequest requestWithIdentifier:ident content:n trigger:nil];
        [c addNotificationRequest:r withCompletionHandler:^(NSError *err) {
            if (err) fprintf(stderr, "aer: notification failed: %s\n", [[err localizedDescription] UTF8String]);
        }];
    }
}
