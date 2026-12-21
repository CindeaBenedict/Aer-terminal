/* macOS window backend: implements win.h with AppKit + Core Animation + IOSurface.
 * Design and proofs: docs/engineering/MACOS-PORT.md.
 *  - Presentation (§1): the CPU renderer writes an IOSurface; layer.contents points at it (zero
 *    copy). Up to three surfaces, allocated lazily, never writing the one on screen; buffer age
 *    is reported per surface exactly like the Wayland path. Back surfaces are released after
 *    1 s without frames (Prop. 4).
 *  - Pacing (§2): after a commit, one one-shot loop timer of 1/f; no display link, no thread.
 *  - Loop (§3): AppKit owns the run loop; the app's kqueue is one CFFileDescriptor source in the
 *    common modes, so PTY output and timers are served during live resize and menu tracking.
 *  - Keyboard (§5): kVK tables in mackeys.c; text and composition via NSTextInputClient.
 * Manual reference counting (no ARC): the window struct is plain C. Every entry from C wraps its
 * work in an autorelease pool, because [NSApp run] (which would drain one) is never called. */
#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "keysym.h"
#include "loop.h"
#include "mackeys.h"
#include "win.h"

#define NBUF 3
#define TRIM_MS 1000u

@class AerView;

typedef struct mbuf { IOSurfaceRef s; uint64_t frame; int w, h; bool locked; } mbuf;

struct aer_win {
    aer_win_handler h;
    NSWindow *win;
    AerView *view;
    CALayer *layer;
    id delegate;
    aer_win_state st;
    bool translucent, need_configure, closed;
    bool ready;                 /* aer_win_open returned: callbacks may run */
    bool focus_known, focused;  /* last focus reported to the app */
    mbuf buf[NBUF];
    int cur, shown;             /* buffer being drawn / on screen, -1 none */
    aer_canvas canvas;
    bool frame_pending;
    bool key_urgent;            /* a key since the last commit: its echo skips frame pacing (E27) */
    double frame_ms;            /* 1000 / display refresh */
    aer_loop *loop;
    int pace_t, trim_t;
    CFFileDescriptorRef kq;
    CFRunLoopSourceRef kq_src;
    bool kq_fired, in_wait;
    bool events_dirty;          /* NSApp's event queue may hold events (see mac_wait) */
    int nested;                 /* depth of AppKit-driven callbacks outside our wait */
    unsigned mods;
    enum aer_ptr_shape shape;
    double px, py;
    NSEvent *last_down;
    /* Input method state during one keyDown. */
    bool in_key;
    char *key_text;
    size_t key_len, key_cap;
    bool marked;                /* composition active */
    NSString *mstr;             /* the composition (retained), for markedRange and unmarkText */
    NSRange msel;               /* selection inside it, UTF-16 units, as the input method set it */
    NSRect ime_rect;            /* logical, view coordinates (top-left origin) */
    /* Paste: delivered from dispatch, never from inside the requesting call. */
    char *paste;
    size_t paste_len;
    bool paste_ready;
    char *primary;              /* macOS has no primary selection: kept in-process */
    size_t primary_len;
};

/* ---- helpers ---- */

static void emit_configure(aer_win *w);
static void update_frame_rate(aer_win *w);

static void st_update(aer_win *w)
{
    NSRect b = [w->view bounds];
    w->st.w = (int)lround(b.size.width);
    w->st.h = (int)lround(b.size.height);
    w->st.scale = [w->win backingScaleFactor];
    NSWindowStyleMask sm = [w->win styleMask];
    w->st.fullscreen = (sm & NSWindowStyleMaskFullScreen) != 0;
    w->st.maximized = [w->win isZoomed];
    w->st.activated = [w->win isKeyWindow];
    w->st.tiled = false;
    w->st.ssd = false;
    w->st.native_controls = !w->st.fullscreen;
    NSButton *zoom = [w->win standardWindowButton:NSWindowZoomButton];
    w->st.inset_left = (!w->st.fullscreen && zoom) ? (int)ceil(NSMaxX([zoom frame])) + 8 : 0;
}

/* UTF-8 of an NSString into w->key_text (appended). */
static void key_text_append(aer_win *w, NSString *s)
{
    const char *u = [s UTF8String];
    if (!u) return;
    size_t n = strlen(u);
    if (w->key_len + n + 1 > w->key_cap) {
        size_t cap = (w->key_len + n + 1) * 2;
        char *p = realloc(w->key_text, cap);
        if (!p) return;
        w->key_text = p;
        w->key_cap = cap;
    }
    memcpy(w->key_text + w->key_len, u, n + 1);
    w->key_len += n;
}

static uint32_t first_cp(NSString *s)
{
    if (![s length]) return 0;
    unichar c0 = [s characterAtIndex:0];
    if (c0 >= 0xd800 && c0 < 0xdc00 && [s length] > 1) {
        unichar c1 = [s characterAtIndex:1];
        if (c1 >= 0xdc00 && c1 < 0xe000) return 0x10000u + (((uint32_t)c0 - 0xd800u) << 10) + ((uint32_t)c1 - 0xdc00u);
    }
    return c0;
}

static NSString *chars_with(NSEvent *e, NSEventModifierFlags f) { return [e charactersByApplyingModifiers:f]; }

/* Focus as the app last saw it; only changes are reported, and none before the window is ready. */
static void report_focus(aer_win *w)
{
    bool in = [w->win isKeyWindow];
    if (!w->ready || (w->focus_known && in == w->focused)) return;
    w->focus_known = true;
    w->focused = in;
    if (w->h.focus) w->h.focus(w->h.ud, in);
}

/* drop: AER_MOD_* bits not reported (Option that typed a character is not Alt). */
static void send_key(aer_win *w, NSEvent *e, uint8_t action, const char *text, size_t len, unsigned drop)
{
    if (!w->h.key) return;
    uint16_t kvk = [e keyCode];
    uint32_t ks = aer_mac_keysym(kvk);
    uint32_t base = 0, shifted = 0;
    if (!ks) {
        ks = aer_keysym_from_utf32(first_cp([e charactersIgnoringModifiers]));
        base = aer_keysym_to_utf32(aer_keysym_to_lower(aer_keysym_from_utf32(first_cp(chars_with(e, 0)))));
        shifted = first_cp(chars_with(e, NSEventModifierFlagShift));
        if (shifted == base) shifted = 0;
    }
    aer_key_event ev = { ks, text ? text : "", text ? len : 0, aer_mac_mods([e modifierFlags]) & ~drop, base, shifted,
                         aer_mac_evdev(kvk), action };
    w->h.key(w->h.ud, &ev);
}

/* ---- the view: input, IME ---- */

@interface AerView : NSView <NSTextInputClient> {
@public
    aer_win *w;
    NSTrackingArea *track;
}
@end

@implementation AerView
- (BOOL)isFlipped { return YES; } /* y grows downwards, like the shared code */
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { (void)e; return YES; }
- (BOOL)isOpaque { return !w->translucent; }

- (void)updateTrackingAreas
{
    if (track) { [self removeTrackingArea:track]; [track release]; }
    track = [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                         options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited |
                                                 NSTrackingActiveAlways | NSTrackingInVisibleRect | NSTrackingCursorUpdate
                                           owner:self userInfo:nil];
    [self addTrackingArea:track];
    [super updateTrackingAreas];
}

- (void)viewDidChangeBackingProperties
{
    [super viewDidChangeBackingProperties];
    w->layer.contentsScale = [w->win backingScaleFactor];
    emit_configure(w);
}

/* Keyboard. Typing, Option characters and compositions go through the input method
 * (interpretKeyEvents), as in Terminal.app: Option+L types "@" on a German layout. If Option
 * produced text, that text is sent without Alt; if not (Option+Left), the key keeps Alt.
 * Control and Command chords go straight to the terminal unless a composition is active:
 * Control with its control character (^C), Command with no text (an unbound Command shortcut
 * must not type its letter). */
- (void)keyDown:(NSEvent *)e
{
    w->key_urgent = true;
    NSEventModifierFlags f = [e modifierFlags];
    uint8_t action = [e isARepeat] ? AER_KEY_REPEAT : AER_KEY_PRESS;
    bool chord = (f & (NSEventModifierFlagControl | NSEventModifierFlagCommand)) != 0;
    if (!chord || w->marked) {
        bool was_marked = w->marked;
        w->in_key = true;
        w->key_len = 0;
        [self interpretKeyEvents:@[ e ]];
        w->in_key = false;
        if (was_marked || w->marked) { /* the input method consumed the key */
            if (w->key_len && w->h.ime_commit) w->h.ime_commit(w->h.ud, w->key_text, w->key_len);
            return;
        }
        /* Text keys type what the input method inserted; others (arrows, Return...) none. */
        send_key(w, e, action, w->key_len ? w->key_text : NULL, w->key_len, w->key_len ? AER_MOD_ALT : 0);
        return;
    }
    const char *u = "";
    if ((f & NSEventModifierFlagControl) && !(f & NSEventModifierFlagCommand) && !aer_mac_keysym([e keyCode]))
        u = [[e characters] UTF8String];
    send_key(w, e, action, u, u ? strlen(u) : 0, 0);
}

- (void)keyUp:(NSEvent *)e { send_key(w, e, AER_KEY_RELEASE, NULL, 0, 0); }

- (void)flagsChanged:(NSEvent *)e
{
    int down = aer_mac_modifier_down([e keyCode], [e modifierFlags]);
    if (down < 0) return;
    /* aer_key_event.mods are the modifiers before this key's own change. */
    NSEventModifierFlags now = [e modifierFlags];
    unsigned before = w->mods;
    w->mods = aer_mac_mods(now);
    if (!w->h.key) return;
    uint16_t kvk = [e keyCode];
    aer_key_event ev = { aer_mac_keysym(kvk), "", 0, before, 0, 0, aer_mac_evdev(kvk),
                         (uint8_t)(down ? AER_KEY_PRESS : AER_KEY_RELEASE) };
    w->h.key(w->h.ud, &ev);
}

/* Command and Control chords reach keyDown unless the menu claims them (Quit, Hide); claiming
 * Control here also keeps Ctrl+Tab from AppKit's key-view navigation. */
- (BOOL)performKeyEquivalent:(NSEvent *)e
{
    if ([[NSApp mainMenu] performKeyEquivalent:e]) return YES;
    if ([e type] == NSEventTypeKeyDown && [w->win firstResponder] == self &&
        ([e modifierFlags] & (NSEventModifierFlagCommand | NSEventModifierFlagControl))) {
        [self keyDown:e];
        return YES;
    }
    return [super performKeyEquivalent:e];
}

/* NSTextInputClient */
- (void)insertText:(id)s replacementRange:(NSRange)r
{
    (void)r;
    NSString *str = [s isKindOfClass:[NSAttributedString class]] ? [s string] : s;
    bool was = w->marked;
    w->marked = false;
    [w->mstr release];
    w->mstr = nil;
    if (was && w->h.ime_preedit) w->h.ime_preedit(w->h.ud, "", 0, -1);
    /* Only plain typing belongs to the key being handled. A composition's commit is sent at once:
     * the Japanese input method commits asynchronously, sometimes inside the *next* keyDown, and
     * appended to that key (say Return) it would be dropped with the key's own text. */
    if (w->in_key && !was) { key_text_append(w, str); return; }
    const char *u = [str UTF8String]; /* a commit, or outside keyDown (e.g. the character viewer) */
    if (u && w->h.ime_commit) w->h.ime_commit(w->h.ud, u, strlen(u));
}

- (void)setMarkedText:(id)s selectedRange:(NSRange)sel replacementRange:(NSRange)r
{
    (void)r;
    NSString *str = [s isKindOfClass:[NSAttributedString class]] ? [s string] : s;
    w->marked = [str length] > 0;
    [w->mstr release];
    w->mstr = w->marked ? [str copy] : nil;
    w->msel = sel.location <= [str length] ? sel : NSMakeRange([str length], 0);
    if (!w->h.ime_preedit) return;
    const char *u = [str UTF8String];
    int caret = -1;
    if (u && sel.location <= [str length]) caret = (int)strlen([[str substringToIndex:sel.location] UTF8String]);
    w->h.ime_preedit(w->h.ud, u ? u : "", u ? strlen(u) : 0, caret);
}

/* AppKit's contract: accept the marked text as if inserted (e.g. the input source changed while
 * composing); dropping it would lose what the user typed. */
- (void)unmarkText
{
    if (w->marked && w->mstr) [self insertText:[[w->mstr retain] autorelease] replacementRange:NSMakeRange(NSNotFound, 0)];
    w->marked = false;
}
- (BOOL)hasMarkedText { return w->marked; }
/* Real lengths, not placeholders: the Japanese input method ignores convert/commit keys when the
 * marked range disagrees with the text it set. The composition is the whole "document". */
- (NSRange)markedRange { return w->marked && w->mstr ? NSMakeRange(0, [w->mstr length]) : NSMakeRange(NSNotFound, 0); }
- (NSRange)selectedRange { return w->marked ? w->msel : NSMakeRange(0, 0); }
- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText { return @[]; }
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)r actualRange:(NSRangePointer)a
{
    (void)r; (void)a;
    return nil;
}
- (NSUInteger)characterIndexForPoint:(NSPoint)p { (void)p; return NSNotFound; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)a
{
    (void)r; (void)a;
    NSRect inwin = [self convertRect:w->ime_rect toView:nil];
    return [w->win convertRectToScreen:inwin];
}
- (void)doCommandBySelector:(SEL)s { (void)s; }

/* The input source changed mid-composition: accept the composition, as text views do, then have
 * the input method drop its copy. Left to the input method, the commit is sometimes never sent
 * and the next key inserts "" (seen with the Japanese IME), losing what was typed. */
- (void)inputSourceChanged:(NSNotification *)n
{
    (void)n;
    if (!w->marked) return;
    [self unmarkText];
    [[self inputContext] discardMarkedText];
} /* keys without text: keyDown sends them */

/* Pointer */
static void pointer(aer_win *w, NSEvent *e, enum aer_ptr_ev kind, int button)
{
    NSPoint p = [w->view convertPoint:[e locationInWindow] fromView:nil];
    w->px = p.x;
    w->py = p.y;
    if (w->h.pointer) w->h.pointer(w->h.ud, kind, p.x, p.y, button, aer_mac_mods([e modifierFlags]));
}
static int button_of(NSEvent *e)
{
    NSInteger b = [e buttonNumber];
    return b == 0 ? AER_BTN_LEFT : b == 1 ? AER_BTN_RIGHT : b == 2 ? AER_BTN_MIDDLE : 0;
}
- (void)mouseDown:(NSEvent *)e
{
    [w->last_down release];
    w->last_down = [e retain];
    pointer(w, e, AER_PTR_PRESS, AER_BTN_LEFT);
}
- (void)mouseUp:(NSEvent *)e { pointer(w, e, AER_PTR_RELEASE, AER_BTN_LEFT); }
- (void)rightMouseDown:(NSEvent *)e { pointer(w, e, AER_PTR_PRESS, AER_BTN_RIGHT); }
- (void)rightMouseUp:(NSEvent *)e { pointer(w, e, AER_PTR_RELEASE, AER_BTN_RIGHT); }
- (void)otherMouseDown:(NSEvent *)e { if (button_of(e)) pointer(w, e, AER_PTR_PRESS, button_of(e)); }
- (void)otherMouseUp:(NSEvent *)e { if (button_of(e)) pointer(w, e, AER_PTR_RELEASE, button_of(e)); }
- (void)mouseMoved:(NSEvent *)e { pointer(w, e, AER_PTR_MOTION, 0); }
- (void)mouseDragged:(NSEvent *)e { pointer(w, e, AER_PTR_MOTION, 0); }
- (void)rightMouseDragged:(NSEvent *)e { pointer(w, e, AER_PTR_MOTION, 0); }
- (void)otherMouseDragged:(NSEvent *)e { pointer(w, e, AER_PTR_MOTION, 0); }
- (void)mouseEntered:(NSEvent *)e { pointer(w, e, AER_PTR_ENTER, 0); }
- (void)mouseExited:(NSEvent *)e { pointer(w, e, AER_PTR_LEAVE, 0); }
- (void)cursorUpdate:(NSEvent *)e { (void)e; aer_win_set_pointer(w, w->shape); }
- (void)scrollWheel:(NSEvent *)e
{
    if (!w->h.scroll) return;
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    double dy = [e scrollingDeltaY];
    /* Trackpad deltas are points; the GUI moves 3 rows per "line". For the text to follow the
     * finger (rows = dy / cell height in points), a line is 3 cell heights; the cell height comes
     * from the cursor rect the GUI sets each frame (rounded up to whole points, so <= 4 % slow).
     * Was dy / 10: 0.3 rows per point, ~4x the finger at 13.5 pt cells. Wheel notches unchanged. */
    double cell = w->ime_rect.size.height > 0 ? w->ime_rect.size.height : 10.0 / 3.0;
    double lines = [e hasPreciseScrollingDeltas] ? -dy / (3.0 * cell) : -dy * 1.5;
    if (lines != 0) w->h.scroll(w->h.ud, p.x, p.y, lines, aer_mac_mods([e modifierFlags]));
}
@end

/* ---- window delegate ---- */

/* Frame pacing period (MACOS-PORT §2): the screen's maximum refresh rate, 60 Hz before macOS 12. */
static void update_frame_rate(aer_win *w)
{
    NSScreen *s = [w->win screen];
    double fps = 60;
    if (@available(macOS 12.0, *)) fps = s ? (double)[s maximumFramesPerSecond] : 60;
    w->frame_ms = 1000.0 / (fps > 0 ? fps : 60);
}

@interface AerDelegate : NSObject <NSWindowDelegate> {
@public
    aer_win *w;
}
@end

@implementation AerDelegate
- (BOOL)windowShouldClose:(NSWindow *)s
{
    (void)s;
    if (w->h.close) w->h.close(w->h.ud);
    return NO; /* the app decides and destroys the window */
}
- (void)windowDidResize:(NSNotification *)n { (void)n; emit_configure(w); }
- (void)windowDidChangeBackingProperties:(NSNotification *)n { (void)n; emit_configure(w); }
- (void)windowDidEnterFullScreen:(NSNotification *)n { (void)n; emit_configure(w); }
- (void)windowDidExitFullScreen:(NSNotification *)n { (void)n; emit_configure(w); }
- (void)windowDidBecomeKey:(NSNotification *)n
{
    (void)n;
    report_focus(w);
    emit_configure(w);
}
- (void)windowDidResignKey:(NSNotification *)n
{
    (void)n;
    report_focus(w);
    emit_configure(w);
}
- (void)windowDidChangeScreen:(NSNotification *)n
{
    (void)n;
    update_frame_rate(w);
}
@end

/* configure: outside our own dispatch (live resize, nested AppKit loops) the app gets the new
 * state and draws it at once, in the same Core Animation transaction as the resize. */
static void emit_configure(aer_win *w)
{
    if (!w->ready) { w->need_configure = true; return; } /* first one comes from dispatch */
    st_update(w);
    if (!w->h.configure) return;
    w->need_configure = false;
    w->h.configure(w->h.ud, &w->st);
    if (!w->in_wait && w->h.frame && !w->frame_pending) w->h.frame(w->h.ud);
}

/* ---- presentation ---- */

static void buf_free(mbuf *b)
{
    if (b->s) {
        if (b->locked) IOSurfaceUnlock(b->s, 0, NULL);
        CFRelease(b->s);
    }
    *b = (mbuf){ 0 };
}

static bool buf_alloc(mbuf *b, int width, int height)
{
    size_t bpr = IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, (size_t)width * 4);
    NSDictionary *props = @{
        (id)kIOSurfaceWidth: @(width), (id)kIOSurfaceHeight: @(height), (id)kIOSurfaceBytesPerElement: @4,
        (id)kIOSurfaceBytesPerRow: @(bpr), (id)kIOSurfacePixelFormat: @(0x42475241u), /* 'BGRA' */
    };
    IOSurfaceRef s = IOSurfaceCreate((CFDictionaryRef)props);
    if (!s) return false;
    *b = (mbuf){ s, 0, width, height, false };
    return true;
}

aer_canvas *aer_win_begin(aer_win *w, uint64_t *last_frame)
{
    int dw = (int)lround(w->st.w * w->st.scale), dh = (int)lround(w->st.h * w->st.scale);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int pick = -1;
    for (int i = 0; i < NBUF; i++) {
        mbuf *b = &w->buf[i];
        if (i == w->shown) continue; /* never write what is on screen (Lemma 2) */
        if (b->s && IOSurfaceIsInUse(b->s)) continue; /* the compositor still reads it */
        if (b->s && (b->w != dw || b->h != dh)) buf_free(b);
        if (pick < 0 || (b->s && (!w->buf[pick].s || b->frame > w->buf[pick].frame))) pick = i;
    }
    if (pick < 0) { /* all in use: no release event exists on macOS, so retry after a refresh */
        if (w->loop && w->pace_t >= 0) {
            w->frame_pending = true;
            aer_loop_timer_set(w->loop, w->pace_t, (uint32_t)ceil(w->frame_ms), false);
        }
        return NULL;
    }
    mbuf *b = &w->buf[pick];
    if (!b->s && !buf_alloc(b, dw, dh)) return NULL;
    if (IOSurfaceLock(b->s, 0, NULL) != kIOReturnSuccess) return NULL;
    b->locked = true;
    w->cur = pick;
    *last_frame = b->frame;
    w->canvas = (aer_canvas){ IOSurfaceGetBaseAddress(b->s), b->w, b->h, (int)(IOSurfaceGetBytesPerRow(b->s) / 4) };
    return &w->canvas;
}

void aer_win_damage(aer_win *w, int x, int y, int width, int height)
{
    (void)w; (void)x; (void)y; (void)width; (void)height; /* the layer shows whole surfaces (zero copy) */
}

void aer_win_commit(aer_win *w, uint64_t frame_id)
{
    if (w->cur < 0) return;
    @autoreleasepool {
        mbuf *b = &w->buf[w->cur];
        IOSurfaceUnlock(b->s, 0, NULL);
        b->locked = false;
        b->frame = frame_id;
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        w->layer.contents = (id)b->s;
        [CATransaction commit];
        w->shown = w->cur;
        w->cur = -1;
        w->frame_pending = true;
        w->key_urgent = false;
        w->events_dirty = true; /* AppKit ran; also bounds a flood's input delay to one frame */
        uint32_t ms = (uint32_t)ceil(w->frame_ms);
        if (w->loop && w->pace_t >= 0) aer_loop_timer_set(w->loop, w->pace_t, ms ? ms : 1, false);
        else w->frame_pending = false;
        if (w->loop && w->trim_t >= 0) aer_loop_timer_set(w->loop, w->trim_t, TRIM_MS, false);
    }
}

/* Pacing spaces commits a refresh apart, counted from the last commit, not from vsync. A key's echo
 * arriving inside that window would wait for it and, when a vsync falls in the wait, show a refresh
 * later than an immediate commit would (MACOS-PORT Prop. 15). So the first commit after a key is
 * not paced: at most one extra commit per key. */
bool aer_win_frame_pending(const aer_win *w) { return w->frame_pending && !w->key_urgent; }

static void on_pace(void *ctx, int id, uint32_t ev)
{
    (void)id; (void)ev;
    aer_win *w = ctx;
    w->frame_pending = false;
    if (w->h.frame) w->h.frame(w->h.ud);
}

/* Idle: keep only the surface on screen (Prop. 4); the next frame redraws fully. */
static void on_trim(void *ctx, int id, uint32_t ev)
{
    (void)id; (void)ev;
    aer_win *w = ctx;
    for (int i = 0; i < NBUF; i++)
        if (i != w->shown && i != w->cur) buf_free(&w->buf[i]);
}

/* ---- run loop integration ---- */

static void kq_callback(CFFileDescriptorRef f, CFOptionFlags types, void *info)
{
    (void)f; (void)types;
    aer_win *w = info;
    w->kq_fired = true;
    if (w->in_wait) return; /* our wait returns and the loop dispatches */
    /* Inside an AppKit-driven loop (live resize, menu tracking): serve the sources now. */
    @autoreleasepool {
        w->nested++;
        aer_loop_run_once(w->loop, 0);
        w->nested--;
        if (w->h.frame && !w->frame_pending) w->h.frame(w->h.ud);
    }
    CFFileDescriptorEnableCallBacks(w->kq, kCFFileDescriptorReadCallBack);
}

static bool event_queued(void)
{
    return [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantPast] inMode:NSDefaultRunLoopMode
                                dequeue:NO] != nil;
}

/* aer_loop_wait_fn: block in the run loop until a window event or the kqueue is ready. */
static int mac_wait(void *ctx, int fd, int timeout_ms)
{
    aer_win *w = ctx;
    w->in_wait = true; /* the event probe below may run the run loop: the kqueue callback only notes */
    @autoreleasepool {
        if (!w->kq) {
            CFFileDescriptorContext c = { 0, w, NULL, NULL, NULL };
            w->kq = CFFileDescriptorCreate(kCFAllocatorDefault, fd, false, kq_callback, &c);
            if (!w->kq) { w->in_wait = false; return -1; }
            w->kq_src = CFFileDescriptorCreateRunLoopSource(kCFAllocatorDefault, w->kq, 0);
            CFRunLoopAddSource(CFRunLoopGetMain(), w->kq_src, kCFRunLoopCommonModes);
        }
        if (!(w->need_configure || w->paste_ready || (w->events_dirty && event_queued()))) {
            w->kq_fired = false;
            CFFileDescriptorEnableCallBacks(w->kq, kCFFileDescriptorReadCallBack);
            CFTimeInterval secs = timeout_ms < 0 ? 1.0e10 : timeout_ms / 1000.0;
            /* One source is handled per return. If it was the kqueue, no window-server message was
             * received, so NSApp's queue is as empty as dispatch left it: skip the event probes
             * (two run-loop passes, about half of a PTY wake; MACOS-PORT §3, Prop. 11). */
            if (!(CFRunLoopRunInMode(kCFRunLoopDefaultMode, secs, true) == kCFRunLoopRunHandledSource && w->kq_fired))
                w->events_dirty = true;
        }
    }
    w->in_wait = false;
    return 0;
}

void aer_win_bind_loop(aer_win *w, struct aer_loop *loop)
{
    w->loop = loop;
    w->pace_t = aer_loop_timer_add(loop, on_pace, w);
    w->trim_t = aer_loop_timer_add(loop, on_trim, w);
    aer_loop_set_wait(loop, mac_wait, w);
}

int aer_win_fd(const aer_win *w) { (void)w; return -1; }
int aer_win_timer_fd(const aer_win *w) { (void)w; return -1; } /* key repeat is the system's */
int aer_win_prepare(aer_win *w) { return w->closed ? -1 : 0; }
void aer_win_timer(aer_win *w) { (void)w; }
void aer_win_fd_ready(aer_win *w, int fd) { (void)w; (void)fd; }

int aer_win_dispatch(aer_win *w, bool readable)
{
    (void)readable;
    @autoreleasepool {
        if (w->need_configure) emit_configure(w);
        report_focus(w);
        if (w->events_dirty) {
            w->events_dirty = false;
            NSEvent *e;
            while ((e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantPast]
                                               inMode:NSDefaultRunLoopMode dequeue:YES]))
                [NSApp sendEvent:e];
            [NSApp updateWindows];
        }
        if (w->paste_ready) {
            w->paste_ready = false;
            if (w->h.paste) w->h.paste(w->h.ud, w->paste ? w->paste : "", w->paste_len);
            free(w->paste);
            w->paste = NULL;
            w->paste_len = 0;
        }
    }
    return w->closed ? -1 : 0;
}

/* ---- creation ---- */

static void build_menu(void)
{
    NSMenu *bar = [[NSMenu alloc] init];
    NSMenuItem *appItem = [[NSMenuItem alloc] init];
    [bar addItem:appItem];
    NSMenu *app = [[NSMenu alloc] init];
    [app addItemWithTitle:@"Hide aer" action:@selector(hide:) keyEquivalent:@"h"];
    NSMenuItem *others = [app addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
    [others setKeyEquivalentModifierMask:NSEventModifierFlagOption | NSEventModifierFlagCommand];
    [app addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
    [app addItem:[NSMenuItem separatorItem]];
    [app addItemWithTitle:@"Quit aer" action:@selector(performClose:) keyEquivalent:@"q"]; /* -> windowShouldClose */
    [appItem setSubmenu:app];
    /* Standard Window menu: ⌃⌘F full screen and ⌘M minimise reach AppKit through the menu, which
     * keyDown consults before terminal keys. */
    NSMenuItem *winItem = [[NSMenuItem alloc] init];
    [bar addItem:winItem];
    NSMenu *wm = [[NSMenu alloc] initWithTitle:@"Window"];
    [wm addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    NSMenuItem *fs = [wm addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
    [fs setKeyEquivalentModifierMask:NSEventModifierFlagControl | NSEventModifierFlagCommand];
    [winItem setSubmenu:wm];
    [NSApp setWindowsMenu:wm];
    [NSApp setMainMenu:bar];
    [wm release];
    [winItem release];
    [app release];
    [appItem release];
    [bar release];
}

aer_win *aer_win_open(const aer_win_handler *hd, const char *app_id, const char *title, int width, int height,
                      bool translucent)
{
    (void)app_id;
    aer_win *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->h = *hd;
    w->cur = w->shown = -1;
    w->pace_t = w->trim_t = -1;
    w->translucent = translucent;
    w->frame_ms = 1000.0 / 60.0;
    w->events_dirty = true;
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        build_menu();
        /* Dock icon from the bundle's aer.icns, not the LaunchServices cache (stale after an
         * in-place reinstall); nil outside a bundle, which keeps the default. */
        NSImage *icon = [[NSBundle mainBundle] imageForResource:@"aer"];
        if (icon) [NSApp setApplicationIconImage:icon];
        [NSApp finishLaunching];
        NSWindowStyleMask sm = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
                               NSWindowStyleMaskResizable | NSWindowStyleMaskFullSizeContentView;
        w->win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, width, height) styleMask:sm
                                               backing:NSBackingStoreBuffered defer:NO];
        if (!w->win) { free(w); return NULL; }
        [w->win setReleasedWhenClosed:NO];
        [w->win setTitlebarAppearsTransparent:YES];
        [w->win setTitleVisibility:NSWindowTitleHidden];
        [w->win setTitle:[NSString stringWithUTF8String:title ? title : "aer"]];
        [w->win setTabbingMode:NSWindowTabbingModeDisallowed]; /* aer has its own tabs */
        [w->win setAcceptsMouseMovedEvents:YES];
        w->view = [[AerView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
        w->view->w = w;
        [[NSNotificationCenter defaultCenter] addObserver:w->view selector:@selector(inputSourceChanged:)
                                                     name:NSTextInputContextKeyboardSelectionDidChangeNotification
                                                   object:nil];
        w->layer = [[CALayer alloc] init];
        w->layer.contentsGravity = kCAGravityTopLeft;
        w->layer.geometryFlipped = YES; /* contents row 0 at the top edge */
        w->layer.opaque = !translucent;
        w->layer.contentsScale = [w->win backingScaleFactor];
        [w->view setLayer:w->layer]; /* layer-hosting: AppKit never draws into it */
        [w->view setWantsLayer:YES];
        [w->win setContentView:w->view];
        if (translucent) { [w->win setOpaque:NO]; [w->win setBackgroundColor:[NSColor clearColor]]; }
        AerDelegate *d = [[AerDelegate alloc] init];
        d->w = w;
        w->delegate = d;
        [w->win setDelegate:d];
        update_frame_rate(w);
        [w->win center];
        [w->win makeKeyAndOrderFront:nil];
        [w->win makeFirstResponder:w->view];
        [NSApp activateIgnoringOtherApps:YES];
        st_update(w);
        w->need_configure = true; /* delivered by aer_win_dispatch, as on Wayland */
    }
    w->ready = true;
    return w;
}

void aer_win_set_size_hint(aer_win *w, int width, int height)
{
    if (!w->need_configure) return; /* only before the first configure (resize events then queue another) */
    @autoreleasepool {
        [w->win setContentSize:NSMakeSize(width, height)];
        [w->win center];
        st_update(w);
    }
}

void aer_win_destroy(aer_win *w)
{
    if (!w) return;
    @autoreleasepool {
        for (int i = 0; i < NBUF; i++) buf_free(&w->buf[i]);
        if (w->kq_src) { CFRunLoopSourceInvalidate(w->kq_src); CFRelease(w->kq_src); }
        if (w->kq) { CFFileDescriptorInvalidate(w->kq); CFRelease(w->kq); }
        if (w->loop) aer_loop_set_wait(w->loop, NULL, NULL);
        [w->win setDelegate:nil];
        [w->win orderOut:nil];
        [w->win close];
        [w->win release];
        [[NSNotificationCenter defaultCenter] removeObserver:w->view];
        [w->view release];
        [w->layer release];
        [w->delegate release];
        [w->last_down release];
        [w->mstr release];
    }
    free(w->key_text);
    free(w->paste);
    free(w->primary);
    free(w);
}

/* ---- state, chrome ---- */

const aer_win_state *aer_win_get_state(const aer_win *w) { return &w->st; }
bool aer_win_has_ssd(const aer_win *w) { (void)w; return false; }

void aer_win_set_title(aer_win *w, const char *t)
{
    @autoreleasepool {
        NSString *s = [NSString stringWithUTF8String:t];
        if (s) [w->win setTitle:s];
    }
}

void aer_win_set_translucent(aer_win *w, bool translucent)
{
    w->translucent = translucent;
    @autoreleasepool {
        [w->win setOpaque:!translucent];
        [w->win setBackgroundColor:translucent ? [NSColor clearColor] : [NSColor windowBackgroundColor]];
        w->layer.opaque = !translucent;
    }
}

void aer_win_set_pointer(aer_win *w, enum aer_ptr_shape s)
{
    w->shape = s;
    @autoreleasepool {
        NSCursor *c;
        switch (s) {
        case AER_PTR_TEXT: c = [NSCursor IBeamCursor]; break;
        case AER_PTR_HAND: c = [NSCursor pointingHandCursor]; break;
        case AER_PTR_RESIZE_N: case AER_PTR_RESIZE_S: case AER_PTR_RESIZE_ROW: c = [NSCursor resizeUpDownCursor]; break;
        case AER_PTR_RESIZE_E: case AER_PTR_RESIZE_W: case AER_PTR_RESIZE_COL: c = [NSCursor resizeLeftRightCursor]; break;
        default: c = [NSCursor arrowCursor]; break;
        }
        [c set];
    }
}

void aer_win_begin_move(aer_win *w)
{
    @autoreleasepool {
        if (w->last_down) [w->win performWindowDragWithEvent:w->last_down];
    }
}

void aer_win_begin_resize(aer_win *w, unsigned edges) { (void)w; (void)edges; } /* native edges */

/* Double click on the title bar follows the system setting (Zoom, Minimize or nothing). */
void aer_win_toggle_maximize(aer_win *w)
{
    @autoreleasepool {
        NSString *a = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleActionOnDoubleClick"];
        if ([a isEqualToString:@"Minimize"]) [w->win performMiniaturize:nil];
        else if (![a isEqualToString:@"None"]) [w->win performZoom:nil];
    }
}

void aer_win_minimize(aer_win *w)
{
    @autoreleasepool { [w->win performMiniaturize:nil]; }
}

void aer_win_request_attention(aer_win *w)
{
    (void)w;
    @autoreleasepool { [NSApp requestUserAttention:NSInformationalRequest]; }
}

void aer_win_set_ime_rect(aer_win *w, int x, int y, int width, int height)
{
    w->ime_rect = NSMakeRect(x, y, width, height); /* flipped view: top-left origin, logical px */
}

/* ---- selections ---- */

void aer_win_set_selection(aer_win *w, enum aer_sel which, const char *text, size_t len)
{
    if (which == AER_SEL_PRIMARY) {
        char *p = malloc(len + 1);
        if (!p) return;
        memcpy(p, text, len);
        p[len] = 0;
        free(w->primary);
        w->primary = p;
        w->primary_len = len;
        return;
    }
    @autoreleasepool {
        NSString *s = [[[NSString alloc] initWithBytes:text length:len encoding:NSUTF8StringEncoding] autorelease];
        if (!s) return;
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        [pb setString:s forType:NSPasteboardTypeString];
    }
}

void aer_win_request_paste(aer_win *w, enum aer_sel which)
{
    free(w->paste);
    w->paste = NULL;
    w->paste_len = 0;
    if (which == AER_SEL_PRIMARY && w->primary) {
        w->paste = malloc(w->primary_len + 1); /* not strdup: the text may hold NUL bytes */
        if (w->paste) {
            memcpy(w->paste, w->primary, w->primary_len + 1);
            w->paste_len = w->primary_len;
        }
    } else {
        @autoreleasepool {
            NSString *s = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
            const char *u = [s UTF8String];
            if (u) {
                w->paste = strdup(u);
                w->paste_len = w->paste ? strlen(u) : 0;
            }
        }
    }
    w->paste_ready = true; /* delivered by the next aer_win_dispatch */
}
