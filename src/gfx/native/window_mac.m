// A window with a Metal layer, and what the user does in it, as events to be fetched. AppKit wants
// the process's first thread for all of this.
#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>
#include <pthread.h>
#include <stdio.h>
#include "gx.h"

// The kinds are window.blood's.
enum { CLOSE = 1, RESIZED, FOCUS, KEY_DOWN, KEY_UP, TEXT, MOVED, BUTTON_DOWN, BUTTON_UP, WHEEL, COMPOSING };
enum { SHIFT = 1, CONTROL = 2, ALT = 4, COMMAND = 8, REPEAT = 16 };
typedef struct { uint32_t kind, key, mods, number; float x, y, dx, dy; } GxEvent;

#define QUEUE 512
#define WINDOWS 8
// Of the clipboard, and of what an input method is composing.
#define MOST_TEXT (1u << 20)
#define MOST_MARKED 256u

typedef struct {
    uint64_t id;
    __strong NSWindow *window;
    __strong NSView *view;
    __strong CAMetalLayer *apart;  // drawn into instead of the view, by a window that stays hidden
    GxEvent queue[QUEUE];
    uint32_t head, count;
    uint32_t w, h;                 // the size last told
    uint32_t flags;                // the modifier keys last seen
    bool held, hidden;
    bool typing;                   // keys are for a text, and go through the system's input methods
    __strong NSPasteboard *board;  // the clipboard of a window that stays hidden: not the user's
    GxEvent kept;                  // the key that an input method has, in case it hands it back
    int32_t mode;                  // PLAIN, OVER or FULL, as it is now
    int32_t wanted;                // as it shall be once the system has done with its turn to or from FULL
    bool turning;                  // it is in that turn
    bool locked;                   // nobody can pull at its frame
    NSRect plain;                  // where it was before it covered the screen
    uint32_t grid_w, grid_h;       // what is drawn has this size and is stretched to the window, or 0: the window's own
    __strong NSString *name;
} Window;

// A window with a frame, one without that covers its screen, and the system's own full screen in a space of its own.
enum { PLAIN = 0, OVER = 1, FULL = 2 };
static const NSWindowStyleMask FRAMED = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
static NSWindowStyleMask framed(Window *w) { return w->locked ? FRAMED & ~NSWindowStyleMaskResizable : FRAMED; }
static void turn_to(Window *w, int32_t mode);

static Window windows[WINDOWS];
static uint64_t opened;

static Window *find(uint64_t id) {
    if (!id || !pthread_main_np()) return NULL;
    Window *w = &windows[id % WINDOWS];
    return w->id == id ? w : NULL;
}

static void push(Window *w, GxEvent e) {
    if (!w || !w->id) return;
    if (w->count && e.kind == MOVED) {
        GxEvent *last = &w->queue[(w->head + w->count - 1) % QUEUE];
        if (last->kind == MOVED) { last->x = e.x; last->y = e.y; last->dx += e.dx; last->dy += e.dy; last->mods = e.mods; return; }
    }
    // Nobody fetches. Keep the newest: a key that went up must not stay down.
    if (w->count == QUEUE) { w->head = (w->head + 1) % QUEUE; w->count--; }
    w->queue[(w->head + w->count++) % QUEUE] = e;
}

static uint32_t mods_of(NSEventModifierFlags f) {
    return (f & NSEventModifierFlagShift ? SHIFT : 0) | (f & NSEventModifierFlagControl ? CONTROL : 0)
        | (f & NSEventModifierFlagOption ? ALT : 0) | (f & NSEventModifierFlagCommand ? COMMAND : 0);
}

// From the Mac's key numbers to the ones USB keyboards send, which window.blood names. 0: none.
static const uint8_t usb[128] = {
    [0x00] = 0x04, [0x0b] = 0x05, [0x08] = 0x06, [0x02] = 0x07, [0x0e] = 0x08, [0x03] = 0x09, [0x05] = 0x0a, [0x04] = 0x0b,
    [0x22] = 0x0c, [0x26] = 0x0d, [0x28] = 0x0e, [0x25] = 0x0f, [0x2e] = 0x10, [0x2d] = 0x11, [0x1f] = 0x12, [0x23] = 0x13,
    [0x0c] = 0x14, [0x0f] = 0x15, [0x01] = 0x16, [0x11] = 0x17, [0x20] = 0x18, [0x09] = 0x19, [0x0d] = 0x1a, [0x07] = 0x1b,
    [0x10] = 0x1c, [0x06] = 0x1d,
    [0x12] = 0x1e, [0x13] = 0x1f, [0x14] = 0x20, [0x15] = 0x21, [0x17] = 0x22, [0x16] = 0x23, [0x1a] = 0x24, [0x1c] = 0x25,
    [0x19] = 0x26, [0x1d] = 0x27,
    [0x24] = 0x28, [0x35] = 0x29, [0x33] = 0x2a, [0x30] = 0x2b, [0x31] = 0x2c, [0x1b] = 0x2d, [0x18] = 0x2e, [0x21] = 0x2f,
    [0x1e] = 0x30, [0x2a] = 0x31, [0x29] = 0x33, [0x27] = 0x34, [0x32] = 0x35, [0x2b] = 0x36, [0x2f] = 0x37, [0x2c] = 0x38,
    [0x39] = 0x39, [0x0a] = 0x64,
    [0x7a] = 0x3a, [0x78] = 0x3b, [0x63] = 0x3c, [0x76] = 0x3d, [0x60] = 0x3e, [0x61] = 0x3f, [0x62] = 0x40, [0x64] = 0x41,
    [0x65] = 0x42, [0x6d] = 0x43, [0x67] = 0x44, [0x6f] = 0x45, [0x69] = 0x68, [0x6b] = 0x69, [0x71] = 0x6a,
    [0x72] = 0x49, [0x73] = 0x4a, [0x74] = 0x4b, [0x75] = 0x4c, [0x77] = 0x4d, [0x79] = 0x4e,
    [0x7c] = 0x4f, [0x7b] = 0x50, [0x7d] = 0x51, [0x7e] = 0x52,
    [0x47] = 0x53, [0x4b] = 0x54, [0x43] = 0x55, [0x4e] = 0x56, [0x45] = 0x57, [0x4c] = 0x58, [0x53] = 0x59, [0x54] = 0x5a,
    [0x55] = 0x5b, [0x56] = 0x5c, [0x57] = 0x5d, [0x58] = 0x5e, [0x59] = 0x5f, [0x5b] = 0x60, [0x5c] = 0x61, [0x52] = 0x62,
    [0x41] = 0x63, [0x51] = 0x67,
    [0x3b] = 0xe0, [0x38] = 0xe1, [0x3a] = 0xe2, [0x37] = 0xe3, [0x3e] = 0xe4, [0x3c] = 0xe5, [0x3d] = 0xe6, [0x36] = 0xe7,
};

// ---- the view: everything the user does lands here ----

// No event that a program makes can say how far the mouse went, so gx_window_pretend says it here.
static NSPoint pretended;

@interface GxView : NSView <NSWindowDelegate, CALayerDelegate, NSTextInputClient>
@property (nonatomic) Window *owner;
// What an input method or a dead key has begun and not finished. "" for nothing.
@property (nonatomic, copy) NSString *marked;
// The part of it that is being chosen, with the caret at its end.
@property (nonatomic) NSRange chosen;
// Where the text goes, in the view's points: the input method's own windows go beside it.
@property (nonatomic) NSRect at;
- (void)composed:(NSString *)s;
@end

// A text that is no longer than that, cut between two characters.
static NSString *short_of(NSString *s) {
    return s.length > MOST_MARKED ? [s substringToIndex:[s rangeOfComposedCharacterSequenceAtIndex:MOST_MARKED].location] : [s copy];
}
// Each character that a program may take: not the control ones, nor Apple's private ones for arrows
// and the like.
static void push_text(Window *w, NSString *s) {
    NSData *t = [short_of(s) dataUsingEncoding:NSUTF32LittleEndianStringEncoding allowLossyConversion:YES];
    const uint32_t *c = t.bytes;
    for (NSUInteger i = 0; i < t.length / 4; i++)
        if (c[i] >= 32 && c[i] != 127 && !(c[i] >= 0xf700 && c[i] < 0xf900)) push(w, (GxEvent){ .kind = TEXT, .number = c[i] });
}
static NSString *plain_of(id s) { return [s isKindOfClass:[NSAttributedString class]] ? [s string] : (NSString *)s; }

// Without a frame a window takes no keys and is kept below the menu bar, unless it says otherwise.
@interface GxWindow : NSWindow
@end
@implementation GxWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
- (NSRect)constrainFrameRect:(NSRect)r toScreen:(NSScreen *)s { return self.styleMask & NSWindowStyleMaskTitled ? [super constrainFrameRect:r toScreen:s] : r; }
@end

// How many of the window's pixels one of the picture's takes, and where the picture begins in it: with a grid of another
// shape there is black at two sides.
static CGFloat stretch(Window *w, NSPoint *from) {
    NSSize s = [w->view convertSizeToBacking:w->view.bounds.size];
    if (from) *from = NSZeroPoint;
    if (!w->grid_w || s.width < 1 || s.height < 1) return 1;
    CGFloat k = MIN(s.width / w->grid_w, s.height / w->grid_h);
    if (from) *from = NSMakePoint((s.width - w->grid_w * k) / 2, (s.height - w->grid_h * k) / 2);
    return k;
}
// The picture's pixels in a point.
static CGFloat dense(Window *w) { return w->window.backingScaleFactor / stretch(w, NULL); }

@implementation GxView
- (CALayer *)makeBackingLayer { return [CAMetalLayer layer]; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { (void)e; return YES; }
- (BOOL)isOpaque { return YES; }

- (GxEvent)event:(uint32_t)kind from:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    p = [self convertPointToBacking:p];
    // Pixels from the top left, as everything drawn is measured.
    p.y = [self convertSizeToBacking:self.bounds.size].height - p.y;
    NSPoint from = NSZeroPoint;
    CGFloat k = _owner ? stretch(_owner, &from) : 1;
    return (GxEvent){ .kind = kind, .mods = mods_of(e.modifierFlags), .x = (float)((p.x - from.x) / k), .y = (float)((p.y - from.y) / k) };
}

- (void)tell {
    NSSize s = [self convertSizeToBacking:self.bounds.size];
    uint32_t w = (uint32_t)s.width, h = (uint32_t)s.height;
    if (_owner && _owner->grid_w) { w = _owner->grid_w; h = _owner->grid_h; }
    self.layer.contentsScale = self.window.backingScaleFactor;
    if (!_owner || (w == _owner->w && h == _owner->h)) return;
    _owner->w = w; _owner->h = h;
    push(_owner, (GxEvent){ .kind = RESIZED, .key = w, .number = h });
}
- (void)setFrameSize:(NSSize)s { [super setFrameSize:s]; [self tell]; }
- (void)viewDidChangeBackingProperties { [super viewDidChangeBackingProperties]; [self tell]; }

- (void)keyDown:(NSEvent *)e {
    GxEvent k = { .kind = KEY_DOWN, .key = e.keyCode < 128 ? usb[e.keyCode] : 0, .mods = mods_of(e.modifierFlags) | (e.isARepeat ? REPEAT : 0) };
    NSString *plain = [e charactersByApplyingModifiers:0];
    if (plain.length == 1 && [plain characterAtIndex:0] >= 32 && [plain characterAtIndex:0] < 0xf700) k.number = [plain characterAtIndex:0];
    bool order = e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl);
    bool typing = _owner && _owner->typing && !order;
    // While something is being composed its keys are the input method's: Enter takes a word, Backspace
    // undoes a letter. Those it hands back come through doCommandBySelector:.
    bool composing = typing && self.hasMarkedText;
    if (_owner) _owner->kept = composing ? k : (GxEvent){ 0 };
    if (k.key && !composing) push(_owner, k);
    if (order) return;
    if (typing) [self interpretKeyEvents:@[ e ]];
    else push_text(_owner, e.characters);
    if (_owner) _owner->kept = (GxEvent){ 0 };
}

// ---- NSTextInputClient: dead keys and input methods ----

- (void)composed:(NSString *)s {
    bool had = _marked.length != 0;
    _marked = short_of(s);
    if (had || _marked.length) push(_owner, (GxEvent){ .kind = COMPOSING });
}
- (void)insertText:(id)s replacementRange:(NSRange)r {
    (void)r;
    [self composed:@""];
    push_text(_owner, plain_of(s));
}
- (void)setMarkedText:(id)s selectedRange:(NSRange)sel replacementRange:(NSRange)r { (void)r; _chosen = sel; [self composed:plain_of(s)]; }
// What was marked stays, as it is.
- (void)unmarkText {
    NSString *s = _marked;
    [self composed:@""];
    if (s.length) push_text(_owner, s);
}
- (BOOL)hasMarkedText { return _marked.length != 0; }
- (NSRange)markedRange { return _marked.length ? NSMakeRange(0, _marked.length) : NSMakeRange(NSNotFound, 0); }
- (NSRange)selectedRange { return _marked.length ? _chosen : NSMakeRange(0, 0); }
- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText { return @[]; }
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)r actualRange:(NSRangePointer)a { (void)r; (void)a; return nil; }
- (NSUInteger)characterIndexForPoint:(NSPoint)p { (void)p; return NSNotFound; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)a {
    (void)r; (void)a;
    return [self.window convertRectToScreen:[self convertRect:_at toView:nil]];
}
// A key that is no text, such as an arrow. It has been told of, unless an input method had it first.
- (void)doCommandBySelector:(SEL)s {
    (void)s;
    if (_owner && _owner->kept.kind) { push(_owner, _owner->kept); _owner->kept = (GxEvent){ 0 }; }
}
- (void)keyUp:(NSEvent *)e {
    uint32_t key = e.keyCode < 128 ? usb[e.keyCode] : 0;
    if (key) push(_owner, (GxEvent){ .kind = KEY_UP, .key = key, .mods = mods_of(e.modifierFlags) });
}
- (void)flagsChanged:(NSEvent *)e {
    uint32_t key = e.keyCode < 128 ? usb[e.keyCode] : 0, now = (uint32_t)e.modifierFlags & 0xffff;
    if (!_owner) return;
    // The low bits tell left from right; more bits than before means the key went down.
    bool down = now & ~_owner->flags;
    _owner->flags = now;
    if (key) push(_owner, (GxEvent){ .kind = down ? KEY_DOWN : KEY_UP, .key = key, .mods = mods_of(e.modifierFlags) });
}

- (void)move:(NSEvent *)e {
    GxEvent m = [self event:MOVED from:e];
    CGFloat scale = _owner ? dense(_owner) : 1;
    m.dx = (float)((e.deltaX + pretended.x) * scale); m.dy = (float)((e.deltaY + pretended.y) * scale);
    push(_owner, m);
}
// 1 left, 2 right, 3 middle, then the others: WoW's own numbers.
- (void)button:(uint32_t)kind number:(uint32_t)number from:(NSEvent *)e {
    GxEvent b = [self event:kind from:e];
    b.number = number;
    push(_owner, b);
}
- (void)mouseMoved:(NSEvent *)e { [self move:e]; }
- (void)mouseDragged:(NSEvent *)e { [self move:e]; }
- (void)rightMouseDragged:(NSEvent *)e { [self move:e]; }
- (void)otherMouseDragged:(NSEvent *)e { [self move:e]; }
- (void)mouseDown:(NSEvent *)e { [self button:BUTTON_DOWN number:1 from:e]; }
- (void)rightMouseDown:(NSEvent *)e { [self button:BUTTON_DOWN number:2 from:e]; }
- (void)otherMouseDown:(NSEvent *)e { [self button:BUTTON_DOWN number:(uint32_t)e.buttonNumber + 1 from:e]; }
- (void)mouseUp:(NSEvent *)e { [self button:BUTTON_UP number:1 from:e]; }
- (void)rightMouseUp:(NSEvent *)e { [self button:BUTTON_UP number:2 from:e]; }
- (void)otherMouseUp:(NSEvent *)e { [self button:BUTTON_UP number:(uint32_t)e.buttonNumber + 1 from:e]; }
- (void)scrollWheel:(NSEvent *)e {
    GxEvent s = [self event:WHEEL from:e];
    // A wheel counts notches, a trackpad points: 10 points feel like one notch.
    float unit = e.hasPreciseScrollingDeltas ? 0.1f : 1.0f;
    s.dx = (float)e.scrollingDeltaX * unit; s.dy = (float)e.scrollingDeltaY * unit;
    if (s.dx || s.dy) push(_owner, s);
}

- (BOOL)windowShouldClose:(NSWindow *)w { (void)w; push(_owner, (GxEvent){ .kind = CLOSE }); return NO; }
- (void)windowDidBecomeKey:(NSNotification *)n { (void)n; push(_owner, (GxEvent){ .kind = FOCUS, .number = 1 }); }
- (void)windowDidResignKey:(NSNotification *)n { (void)n; if (_owner) _owner->flags = 0; push(_owner, (GxEvent){ .kind = FOCUS }); }

// The user's green button leads here too. Who changed his mind during the turn gets what he wants after it.
- (void)turned:(int32_t)mode {
    if (!_owner) return;
    bool asked = _owner->turning;
    _owner->turning = false;
    _owner->mode = mode;
    if (mode == PLAIN) self.window.styleMask = framed(_owner);
    if (!asked) _owner->wanted = mode;
    [self tell];
    if (_owner->wanted != mode) turn_to(_owner, _owner->wanted);
}
- (void)windowWillEnterFullScreen:(NSNotification *)n { (void)n; if (_owner && _owner->mode == PLAIN) _owner->plain = self.window.frame; }
- (void)windowDidEnterFullScreen:(NSNotification *)n { (void)n; [self turned:FULL]; }
- (void)windowDidExitFullScreen:(NSNotification *)n { (void)n; [self turned:PLAIN]; }
- (void)windowDidFailToEnterFullScreen:(NSWindow *)w { (void)w; if (_owner) _owner->wanted = PLAIN; [self turned:PLAIN]; }
- (void)windowDidFailToExitFullScreen:(NSWindow *)w { (void)w; if (_owner) _owner->wanted = FULL; [self turned:FULL]; }
@end

// What the camera's housing takes of a screen's upper edge, in points. The system's own full screen keeps clear of it.
static CGFloat notch(NSScreen *s) {
    if (@available(macOS 12.0, *)) return s.safeAreaInsets.top;
    return 0;
}

static void turn_to(Window *w, int32_t mode) {
    w->wanted = mode;
    if (w->turning || mode == w->mode) return;
    NSWindow *window = w->window;
    bool unseen = w->apart != nil;
    if (w->mode == FULL && !unseen) { w->turning = true; [window toggleFullScreen:nil]; return; }
    if (w->mode == PLAIN) w->plain = window.frame;
    bool covers = mode == OVER || (mode == FULL && unseen);
    NSScreen *screen = window.screen ?: NSScreen.mainScreen;
    window.styleMask = covers ? NSWindowStyleMaskBorderless : framed(w);
    // The menu bar and the Dock come when the pointer goes to their edge, and only while we are in front.
    if (!unseen) NSApp.presentationOptions = covers ? NSApplicationPresentationAutoHideDock | NSApplicationPresentationAutoHideMenuBar : NSApplicationPresentationDefault;
    [window setFrame:covers ? screen.frame : w->plain display:!unseen];
    NSRect all = window.contentView.bounds;
    if (covers) all.size.height -= notch(screen);
    w->view.frame = all;
    // A new style forgets both.
    window.title = w->name ?: @"";
    window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
    [window makeFirstResponder:w->view];
    // The system takes only a window into its full screen that can have another size.
    if (mode == FULL && !unseen) { window.styleMask |= NSWindowStyleMaskResizable; w->mode = PLAIN; w->turning = true; [window toggleFullScreen:nil]; return; }
    w->mode = mode;
    [(GxView *)w->view tell];
}

// Quitting from the menu or the Dock asks each window to close; the program decides.
@interface GxApp : NSObject <NSApplicationDelegate>
@end
@implementation GxApp
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
    (void)app;
    for (int i = 0; i < WINDOWS; i++) push(&windows[i], (GxEvent){ .kind = CLOSE });
    return NSTerminateCancel;
}
@end
static GxApp *app_delegate;

static void start(bool quiet) {
    [NSApplication sharedApplication];
    if (!app_delegate) {
        // A letter that is held down comes again and again, as in the game. Else the system's menu of accents
        // would open for it. Who has asked his system for that menu everywhere still gets it.
        [NSUserDefaults.standardUserDefaults registerDefaults:@{ @"ApplePressAndHoldEnabled": @NO }];
        app_delegate = [GxApp new];
        NSApp.delegate = app_delegate;
        NSMenu *bar = [NSMenu new], *menu = [NSMenu new];
        NSMenuItem *item = [NSMenuItem new];
        [menu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
        item.submenu = menu;
        [bar addItem:item];
        NSApp.mainMenu = bar;
        [NSApp setActivationPolicy:quiet ? NSApplicationActivationPolicyAccessory : NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
    } else if (!quiet) {
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    }
}

// ---- the calls ----

// `how` 1, quiet: behind the other windows, and without taking the keyboard from whoever is typing.
// 2, hidden: never on the screen. wgpu gives no pictures for a window nobody can see, so this one
// draws into a layer that belongs to no window.
uint64_t gx_window_open(const uint8_t *title, size_t n, uint32_t w, uint32_t h, int32_t how, uint8_t *why, size_t cap, uint64_t *len) {
    const char *bad = NULL;
    uint64_t id = 0;
    *len = 0;
    if (!pthread_main_np()) bad = "windows can only be used from the program's first thread";
    else @autoreleasepool {
        start(how != 0);
        for (int i = 0; i < WINDOWS && !id; i++) {
            uint64_t next = ++opened;
            if (!windows[next % WINDOWS].id) id = next;
        }
        if (!id) bad = "too many windows are open";
        if (!NSScreen.mainScreen) { bad = "there is no screen"; id = 0; }
        if (id) {
            Window *x = &windows[id % WINDOWS];
            *x = (Window){ .id = id };
            // Somebody waits for each picture. So this thread goes before those that load and before other
            // programs' work, and the system doesn't let the program nap when its window is covered.
            pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
            static CFTypeRef awake;
            if (!awake) awake = CFBridgingRetain([NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical reason:@"a window is drawn"]);
            // The size is asked for in pixels; a window is made in points.
            CGFloat scale = NSScreen.mainScreen.backingScaleFactor;
            NSRect r = NSMakeRect(0, 0, w / scale, h / scale);
            NSWindow *window = [[GxWindow alloc] initWithContentRect:r styleMask:FRAMED backing:NSBackingStoreBuffered defer:NO];
            window.releasedWhenClosed = NO;
            x->name = [[NSString alloc] initWithBytes:title length:n encoding:NSUTF8StringEncoding] ?: @"";
            window.title = x->name;
            window.backgroundColor = NSColor.blackColor;
            window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
            window.acceptsMouseMovedEvents = YES;
            GxView *view = [[GxView alloc] initWithFrame:r];
            view.wantsLayer = YES;
            view.owner = x;
            view.marked = @"";
            x->window = window;
            x->view = view;
            // The view lies in another one, which is black beside a camera's housing.
            NSView *whole = [[NSView alloc] initWithFrame:r];
            whole.wantsLayer = YES;
            whole.layer.backgroundColor = NSColor.blackColor.CGColor;
            view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            [whole addSubview:view];
            window.contentView = whole;
            window.delegate = view;
            [window makeFirstResponder:view];
            [window center];
            if (how == 2) { x->apart = [CAMetalLayer layer]; x->board = [NSPasteboard pasteboardWithUniqueName]; }
            else if (how == 1) [window orderBack:nil];
            else { [window makeKeyAndOrderFront:nil]; [NSApp activate]; }
            [view tell];
        }
    }
    if (bad) {
        size_t k = strlen(bad);
        *len = k < cap ? k : cap;
        memcpy(why, bad, *len);
    }
    return id;
}

void *gx_window_layer(uint64_t window) {
    Window *w = find(window);
    return w ? (__bridge void *)(w->apart ?: w->view.layer) : NULL;
}

// How many pictures go round between us and the screen.
uint32_t gx_window_buffers(uint64_t window) {
    Window *w = find(window);
    CALayer *l = w ? (w->apart ?: w->view.layer) : nil;
    return [l isKindOfClass:CAMetalLayer.class] ? (uint32_t)((CAMetalLayer *)l).maximumDrawableCount : 0;
}

static void pump(NSDate *until) {
    for (;;) @autoreleasepool {
        NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
        if (!e) return;
        until = NSDate.distantPast;
        bool key = e.type == NSEventTypeKeyDown || e.type == NSEventTypeKeyUp || e.type == NSEventTypeFlagsChanged;
        // AppKit swallows the release of a key while Command is held, and gives keys only to the
        // front window; both go to their window directly.
        if (key && e.window && (!e.window.isKeyWindow || (e.type == NSEventTypeKeyUp && e.modifierFlags & NSEventModifierFlagCommand))) [e.window sendEvent:e];
        else [NSApp sendEvent:e];
    }
}

int32_t gx_window_next(uint64_t window, GxEvent *e) {
    Window *w = find(window);
    if (!w) return 0;
    if (!w->count) pump(NSDate.distantPast);
    if (!w->count) return 0;
    *e = w->queue[w->head];
    w->head = (w->head + 1) % QUEUE;
    w->count--;
    return 1;
}

// Sleeps until something happens, at most this long.
void gx_window_wait(uint64_t window, double seconds) {
    Window *w = find(window);
    if (w && !w->count) pump([NSDate dateWithTimeIntervalSinceNow:seconds]);
}

// In pixels. Answers whether any of the window can be seen.
int32_t gx_window_size(uint64_t window, uint32_t *w, uint32_t *h, float *scale) {
    Window *x = find(window);
    *w = x ? x->w : 0;
    *h = x ? x->h : 0;
    *scale = x ? (float)dense(x) : 1.0f;
    return x && (x->apart || (x->window.occlusionState & NSWindowOcclusionStateVisible) != 0);
}

void gx_window_resize(uint64_t window, uint32_t w, uint32_t h) {
    Window *x = find(window);
    if (!x) return;
    CGFloat scale = x->window.backingScaleFactor;
    @autoreleasepool {
        NSSize s = NSMakeSize(w / scale, h / scale);
        // One that covers its screen has this size once it has a frame again, round the same middle.
        if (x->mode != PLAIN || x->turning) {
            NSRect r = [NSWindow frameRectForContentRect:NSMakeRect(0, 0, s.width, s.height) styleMask:FRAMED];
            x->plain = NSMakeRect(NSMidX(x->plain) - r.size.width / 2, NSMidY(x->plain) - r.size.height / 2, r.size.width, r.size.height);
        } else [x->window setContentSize:s];
    }
}

// `mode`: 0 a window with a frame, 1 one without that covers its screen, 2 the system's full screen. The last takes a
// moment. A window that is hidden only takes the size.
void gx_window_mode(uint64_t window, int32_t mode) {
    Window *x = find(window);
    if (x && mode >= PLAIN && mode <= FULL) @autoreleasepool { turn_to(x, mode); }
}
// What it is, or what it is turning into.
int32_t gx_window_mode_now(uint64_t window) {
    Window *x = find(window);
    return x ? (x->turning ? x->wanted : x->mode) : 0;
}

// Whether the user may pull at the frame. In another mode it counts once the window has its frame again.
void gx_window_lock(uint64_t window, int32_t locked) {
    Window *x = find(window);
    if (!x || x->locked == (locked != 0)) return;
    x->locked = locked != 0;
    if (x->mode == PLAIN && !x->turning) @autoreleasepool {
        x->window.styleMask = framed(x);
        // A new style forgets both.
        x->window.title = x->name ?: @"";
        [x->window makeFirstResponder:x->view];
    }
}
int32_t gx_window_locked(uint64_t window) {
    Window *x = find(window);
    return x && !(x->window.styleMask & NSWindowStyleMaskResizable);
}

// What is drawn gets this size, whatever the window's is, and the system stretches it. 0: the window's own.
void gx_window_grid(uint64_t window, uint32_t w, uint32_t h) {
    Window *x = find(window);
    if (!x) return;
    if (!w || !h) w = h = 0;
    if (x->grid_w == w && x->grid_h == h) return;
    @autoreleasepool {
        x->grid_w = w; x->grid_h = h;
        x->view.layer.contentsGravity = w ? kCAGravityResizeAspect : kCAGravityResize;
        x->view.layer.backgroundColor = NSColor.blackColor.CGColor;
        [(GxView *)x->view tell];
    }
}

// The screen that has the window: first its own size in pixels, without the edge that has the camera, and how often it shows a picture in a second, then
// whatever else it could be set to, three numbers each. Answers how many there are.
size_t gx_window_screen(uint64_t window, uint32_t *out, size_t cap) {
    Window *x = find(window);
    if (!x) return 0;
    size_t n = 0;
    @autoreleasepool {
        NSScreen *screen = x->window.screen ?: NSScreen.mainScreen;
        if (!screen) return 0;
        CGFloat scale = screen.backingScaleFactor;
        if (n * 3 + 3 <= cap) {
            out[0] = (uint32_t)(screen.frame.size.width * scale); out[1] = (uint32_t)((screen.frame.size.height - notch(screen)) * scale);
            out[2] = (uint32_t)screen.maximumFramesPerSecond;
        }
        n++;
        CGDirectDisplayID display = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        NSDictionary *all = @{ (__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes: @YES };
        NSArray *modes = CFBridgingRelease(CGDisplayCopyAllDisplayModes(display, (__bridge CFDictionaryRef)all));
        for (id m in modes) {
            CGDisplayModeRef mode = (__bridge CGDisplayModeRef)m;
            if (n * 3 + 3 <= cap) {
                out[n * 3] = (uint32_t)CGDisplayModeGetPixelWidth(mode); out[n * 3 + 1] = (uint32_t)CGDisplayModeGetPixelHeight(mode);
                out[n * 3 + 2] = (uint32_t)(CGDisplayModeGetRefreshRate(mode) + 0.5);
            }
            n++;
        }
    }
    return n;
}

void gx_window_title(uint64_t window, const uint8_t *title, size_t n) {
    Window *x = find(window);
    if (!x) return;
    @autoreleasepool { x->name = [[NSString alloc] initWithBytes:title length:n encoding:NSUTF8StringEncoding] ?: @""; x->window.title = x->name; }
}

// `held`: the pointer stays where it is and only MOVED's dx and dy tell of the mouse, for turning the camera.
void gx_window_cursor(uint64_t window, int32_t shown, int32_t held) {
    Window *x = find(window);
    if (!x) return;
    bool hide = !shown || held;
    // AppKit counts hide against unhide.
    if (hide && !x->hidden) [NSCursor hide];
    if (!hide && x->hidden) [NSCursor unhide];
    if ((held != 0) != x->held) CGAssociateMouseAndMouseCursorPosition(!held);
    x->hidden = hide;
    x->held = held != 0;
}

void gx_window_close(uint64_t window) {
    Window *x = find(window);
    if (!x) return;
    @autoreleasepool {
        gx_window_cursor(window, 1, 0);
        if (x->mode == OVER && !x->apart) NSApp.presentationOptions = NSApplicationPresentationDefault;
        ((GxView *)x->view).owner = NULL;
        x->window.delegate = nil;
        [x->window close];
        [x->board releaseGlobally];
        *x = (Window){ 0 };
        pump(NSDate.distantPast);        // so that it leaves the screen now
    }
}

// ---- text ----

// Whether the keys are for a text, and where it is: pixels from the top left.
void gx_window_typing(uint64_t window, int32_t on, float left, float top, float w, float h) {
    Window *x = find(window);
    if (!x) return;
    @autoreleasepool {
        GxView *view = (GxView *)x->view;
        CGFloat scale = dense(x), dot = x->window.backingScaleFactor;
        NSPoint from;
        stretch(x, &from);
        view.at = NSMakeRect(left / scale + from.x / dot, (x->h - top - h) / scale + from.y / dot, w / scale, h / scale);
        if (!on && x->typing && view.hasMarkedText) { [view composed:@""]; [view.inputContext discardMarkedText]; }
        x->typing = on != 0;
    }
}

// The text's UTF-8 into `out`, as much as it holds, and how long all of it is.
static size_t give(NSString *s, uint8_t *out, size_t cap) {
    NSData *d = [s dataUsingEncoding:NSUTF8StringEncoding allowLossyConversion:YES];
    size_t n = d.length < MOST_TEXT ? d.length : MOST_TEXT;
    if (cap && n) memcpy(out, d.bytes, n < cap ? n : cap);
    return n;
}

// `from` and `to`: the bytes that are being chosen.
size_t gx_window_composing(uint64_t window, uint8_t *out, size_t cap, uint64_t *from, uint64_t *to) {
    *from = *to = 0;
    Window *x = find(window);
    if (!x) return 0;
    @autoreleasepool {
        GxView *view = (GxView *)x->view;
        NSString *s = view.marked ?: @"";
        // An input method may say that it chooses nothing, or what was cut off.
        NSUInteger n = s.length, a = view.chosen.location < n ? view.chosen.location : n, b = view.chosen.length < n - a ? a + view.chosen.length : n;
        *from = give([s substringToIndex:a], NULL, 0);
        *to = give([s substringToIndex:b], NULL, 0);
        return give(s, out, cap);
    }
}

static NSPasteboard *board_of(Window *x) { return x->board ?: NSPasteboard.generalPasteboard; }

size_t gx_window_clipboard(uint64_t window, uint8_t *out, size_t cap) {
    Window *x = find(window);
    if (!x) return 0;
    @autoreleasepool { return give([board_of(x) stringForType:NSPasteboardTypeString] ?: @"", out, cap); }
}

void gx_window_set_clipboard(uint64_t window, const uint8_t *text, size_t n) {
    Window *x = find(window);
    if (!x) return;
    @autoreleasepool {
        // A text of the game may hold any bytes.
        NSString *s = [[NSString alloc] initWithBytes:text length:n encoding:NSUTF8StringEncoding]
            ?: [[NSString alloc] initWithBytes:text length:n encoding:NSISOLatin1StringEncoding];
        if (!s) return;
        NSPasteboard *board = board_of(x);
        [board clearContents];
        [board setString:s forType:NSPasteboardTypeString];
    }
}

// Posts an event through AppKit as if the user had done it, for tests.
void gx_window_pretend(uint64_t window, const GxEvent *e) {
    Window *x = find(window);
    if (!x) return;
    @autoreleasepool {
        NSInteger number = x->window.windowNumber;
        CGFloat scale = dense(x), dot = x->window.backingScaleFactor;
        NSPoint from;
        stretch(x, &from);
        NSPoint p = NSMakePoint(e->x / scale + from.x / dot, (x->h - e->y) / scale + from.y / dot);
        NSEventModifierFlags f = (e->mods & SHIFT ? NSEventModifierFlagShift : 0) | (e->mods & COMMAND ? NSEventModifierFlagCommand : 0);
        NSEvent *made = nil;
        if (e->kind == KEY_DOWN || e->kind == KEY_UP) {
            uint16_t code = 0;
            while (code < 127 && usb[code] != e->key) code++;
            uint32_t c = e->number;
            NSString *s = c ? [[NSString alloc] initWithBytes:&c length:4 encoding:NSUTF32LittleEndianStringEncoding] : @"";
            made = [NSEvent keyEventWithType:e->kind == KEY_DOWN ? NSEventTypeKeyDown : NSEventTypeKeyUp location:p modifierFlags:f timestamp:0
                                windowNumber:number context:nil characters:s charactersIgnoringModifiers:s isARepeat:NO keyCode:code];
        } else if (e->kind == MOVED || e->kind == BUTTON_DOWN || e->kind == BUTTON_UP) {
            NSEventType t = e->kind == MOVED ? NSEventTypeMouseMoved
                : e->number == 2 ? (e->kind == BUTTON_DOWN ? NSEventTypeRightMouseDown : NSEventTypeRightMouseUp)
                : (e->kind == BUTTON_DOWN ? NSEventTypeLeftMouseDown : NSEventTypeLeftMouseUp);
            made = [NSEvent mouseEventWithType:t location:p modifierFlags:f timestamp:0 windowNumber:number context:nil eventNumber:0 clickCount:1 pressure:1];
        } else if (e->kind == WHEEL) {
            CGEventRef turn = CGEventCreateScrollWheelEvent(NULL, kCGScrollEventUnitLine, 2, (int32_t)e->dy, (int32_t)e->dx);
            if (turn) { [x->view scrollWheel:[NSEvent eventWithCGEvent:turn]]; CFRelease(turn); }
        } else if (e->kind == CLOSE) {
            [x->window performClose:nil];
        } else if (e->kind == TEXT || e->kind == COMPOSING) {
            // As an input method would say it.
            uint32_t c = e->number;
            NSString *s = c ? [[NSString alloc] initWithBytes:&c length:4 encoding:NSUTF32LittleEndianStringEncoding] : @"";
            if (e->kind == TEXT) [(GxView *)x->view insertText:s replacementRange:NSMakeRange(NSNotFound, 0)];
            else [(GxView *)x->view setMarkedText:s selectedRange:NSMakeRange(s.length, 0) replacementRange:NSMakeRange(NSNotFound, 0)];
        }
        // AppKit has no buttons for a window that isn't on the screen.
        if (x->apart && e->kind == BUTTON_DOWN) { if (e->number == 2) [x->view rightMouseDown:made]; else [x->view mouseDown:made]; }
        else if (x->apart && e->kind == BUTTON_UP) { if (e->number == 2) [x->view rightMouseUp:made]; else [x->view mouseUp:made]; }
        else if (x->apart && e->kind == MOVED) { pretended = NSMakePoint(e->dx, e->dy); [x->view mouseMoved:made]; pretended = NSZeroPoint; }
        else if (made) [NSApp postEvent:made atStart:NO];
    }
}
