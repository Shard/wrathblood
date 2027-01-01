// Game pads by Apple's GameController framework. It knows DualShock 4, DualSense, Xbox, Switch and MFi pads and those of
// its own list, by cable or Bluetooth, and gives one layout for all. It asks the user for no permission, and tells
// only the program in front of what is pressed.
//
// The framework is loaded by pd_open and not with the program: without that call nothing of it is there. Nothing is asked
// again and again. The system calls the handlers below on the main queue, which the window's own loop runs, and they
// write down what changed until somebody fetches it.
#import <CoreHaptics/CoreHaptics.h>
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#include <dlfcn.h>
#include <pthread.h>
#include <string.h>
#include "pd.h"

#define QUEUE 256
#define PADS 8
#define MOTORS 4

typedef struct {
    uint32_t id;
    __strong GCController *pad;
    __strong CHHapticEngine *engine[MOTORS];
    __strong id<CHHapticPatternPlayer> player[MOTORS];
} Slot;

static Slot slots[PADS];
static uint32_t named;           // the number of the last pad
static PdEvent queue[QUEUE];
static uint32_t head, count;
static __strong id ears[2];      // who hears of pads that come and go
static void *kit, *haptics;      // the two frameworks

static void push(PdEvent e) {
    if (count && e.kind == PD_STICK) {
        PdEvent *last = &queue[(head + count - 1) % QUEUE];
        if (last->kind == PD_STICK && last->pad == e.pad && last->number == e.number) { *last = e; return; }
    }
    // Nobody fetches. Keep the newest: a button that went up must not stay down.
    if (count == QUEUE) { head = (head + 1) % QUEUE; count--; }
    queue[(head + count++) % QUEUE] = e;
}

static Slot *find(uint32_t id) {
    if (!id || !pthread_main_np()) return NULL;
    for (int i = 0; i < PADS; i++) if (slots[i].id == id) return &slots[i];
    return NULL;
}

// A text that a framework exports under this name. They are loaded late, so the linker can't know them.
static NSString *word(void *from, const char *name) {
    void **at = from ? dlsym(from, name) : NULL;
    return at ? (__bridge NSString *)*at : nil;
}

static void watch(uint32_t pad, GCControllerButtonInput *b, uint32_t number) {
    if (!b) return;
    bool analog = number == PD_LTRIGGER || number == PD_RTRIGGER;
    b.valueChangedHandler = ^(GCControllerButtonInput *x, float value, BOOL pressed) {
        (void)x;
        push((PdEvent){ .kind = PD_BUTTON, .pad = pad, .number = number, .x = analog ? value : pressed ? 1 : 0 });
    };
}
// A button that the system would else watch for gestures of its own, such as taking a picture, and hand on late.
static void claim(uint32_t pad, GCControllerButtonInput *b, uint32_t number) {
    if (!b) return;
    b.preferredSystemGestureState = GCSystemGestureStateDisabled;
    watch(pad, b, number);
}
static void watch_stick(uint32_t pad, GCControllerDirectionPad *d, uint32_t number) {
    d.valueChangedHandler = ^(GCControllerDirectionPad *x, float right, float up) {
        (void)x;
        push((PdEvent){ .kind = PD_STICK, .pad = pad, .number = number, .x = right, .y = up });
    };
}
// A button that only some classes of pads have.
static GCControllerButtonInput *own(id pad, SEL name) {
    if (![pad respondsToSelector:name]) return nil;
    return ((id (*)(id, SEL))[pad methodForSelector:name])(pad, name);
}

static void came(GCController *c) {
    for (int i = 0; i < PADS; i++) if (slots[i].id && slots[i].pad == c) return;
    GCExtendedGamepad *g = c.extendedGamepad;
    if (!g) { push((PdEvent){ .kind = PD_STRANGE }); return; }
    Slot *s = NULL;
    for (int i = 0; i < PADS && !s; i++) if (!slots[i].id) s = &slots[i];
    if (!s) return;
    uint32_t id = ++named;
    *s = (Slot){ .id = id, .pad = c };
    NSString *kind = c.productCategory ?: @"";
    bool shapes = [kind hasPrefix:@"Dual"], swapped = [kind containsString:@"Switch"] || [kind containsString:@"Joy-Con"] || [kind containsString:@"Nintendo"];
    push((PdEvent){ .kind = PD_CAME, .pad = id, .number = shapes ? PD_SHAPES : swapped ? PD_SWAPPED : PD_LETTERS });
    watch(id, g.dpad.up, PD_UP); watch(id, g.dpad.right, PD_RIGHT); watch(id, g.dpad.down, PD_DOWN); watch(id, g.dpad.left, PD_LEFT);
    watch(id, g.buttonA, PD_1); watch(id, g.buttonB, PD_2); watch(id, g.buttonX, PD_3); watch(id, g.buttonY, PD_4);
    watch(id, g.leftThumbstickButton, PD_LSTICK); watch(id, g.rightThumbstickButton, PD_RSTICK);
    watch(id, g.leftShoulder, PD_LSHOULDER); watch(id, g.rightShoulder, PD_RSHOULDER);
    watch(id, g.leftTrigger, PD_LTRIGGER); watch(id, g.rightTrigger, PD_RTRIGGER);
    claim(id, g.buttonMenu, PD_FORWARD);
    // What lies left of the middle is View or Minus on most pads. A PlayStation's is Share, and its touchpad is the key that
    // the others have there.
    claim(id, g.buttonOptions, shapes ? PD_SOCIAL : PD_BACK);
    claim(id, own(g, @selector(touchpadButton)), PD_BACK);
    claim(id, own(g, @selector(buttonShare)), PD_SOCIAL);
    watch(id, own(g, @selector(paddleButton1)), PD_PADDLE1); watch(id, own(g, @selector(paddleButton2)), PD_PADDLE2);
    watch(id, own(g, @selector(paddleButton3)), PD_PADDLE3); watch(id, own(g, @selector(paddleButton4)), PD_PADDLE4);
    // That one is the system's: a press opens its own games. What it leaves we hear.
    watch(id, g.buttonHome, PD_SYSTEM);
    watch_stick(id, g.leftThumbstick, 0); watch_stick(id, g.rightThumbstick, 1);
}

static void let_go(Slot *s) {
    for (int i = 0; i < MOTORS; i++) if (s->engine[i]) [s->engine[i] stopWithCompletionHandler:nil];
    *s = (Slot){ 0 };
}

static void gone(GCController *c) {
    for (int i = 0; i < PADS; i++) {
        if (!slots[i].id || slots[i].pad != c) continue;
        push((PdEvent){ .kind = PD_GONE, .pad = slots[i].id });
        let_go(&slots[i]);
    }
}

// Loads the framework, and hears of pads from then on, those first that are there. 0 when it can't be.
int32_t pd_open(void) {
    if (!pthread_main_np()) return 0;
    if (ears[0]) return 1;
    @autoreleasepool {
        if (!kit) kit = dlopen("/System/Library/Frameworks/GameController.framework/GameController", RTLD_LAZY | RTLD_LOCAL);
        Class k = NSClassFromString(@"GCController");
        NSString *comes = word(kit, "GCControllerDidConnectNotification"), *goes = word(kit, "GCControllerDidDisconnectNotification");
        if (!k || !comes || !goes) return 0;
        NSNotificationCenter *c = NSNotificationCenter.defaultCenter;
        ears[0] = [c addObserverForName:comes object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { came(n.object); }];
        ears[1] = [c addObserverForName:goes object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { gone(n.object); }];
        for (GCController *p in [k controllers]) came(p);
    }
    return 1;
}

static void deafen(GCController *c) {
    GCExtendedGamepad *g = c.extendedGamepad;
    for (GCControllerElement *e in g.allElements) {
        if ([e respondsToSelector:@selector(setValueChangedHandler:)]) ((GCControllerButtonInput *)e).valueChangedHandler = nil;
    }
}

void pd_close(void) {
    if (!pthread_main_np()) return;
    @autoreleasepool {
        for (int i = 0; i < 2; i++) { if (ears[i]) [NSNotificationCenter.defaultCenter removeObserver:ears[i]]; ears[i] = nil; }
        for (int i = 0; i < PADS; i++) if (slots[i].id) { deafen(slots[i].pad); let_go(&slots[i]); }
    }
    head = count = 0;
}

// What happened since, oldest first. 0 when that was all.
int32_t pd_next(PdEvent *e) {
    if (!count || !pthread_main_np()) return 0;
    *e = queue[head];
    head = (head + 1) % QUEUE;
    count--;
    return 1;
}

size_t pd_name(uint32_t pad, uint8_t *out, size_t cap) {
    Slot *s = find(pad);
    if (!s) return 0;
    @autoreleasepool {
        NSData *d = [(s->pad.vendorName ?: s->pad.productCategory ?: @"") dataUsingEncoding:NSUTF8StringEncoding];
        size_t n = d.length < cap ? d.length : cap;
        if (n) memcpy(out, d.bytes, n);
        return n;
    }
}

// How full its battery is, 0 to 100; 200 while it charges or hangs at a cable; -1 when it doesn't say.
int32_t pd_power(uint32_t pad) {
    Slot *s = find(pad);
    if (!s) return -1;
    @autoreleasepool {
        GCDeviceBattery *b = s->pad.battery;
        if (!b || b.batteryState == GCDeviceBatteryStateUnknown) return -1;
        if (b.batteryState != GCDeviceBatteryStateDischarging) return 200;
        float much = b.batteryLevel * 100;
        return much >= 0 && much <= 100 ? (int32_t)much : -1;
    }
}

// Shakes for a second. `motor`: 0 the heavy one, in the left grip; 1 the light one in the right; 2 and 3 the triggers.
int32_t pd_rumble(uint32_t pad, uint32_t motor, float strength) {
    Slot *s = find(pad);
    if (!s || motor >= MOTORS || !(strength >= 0 && strength <= 1)) return 0;
    static const char *const places[MOTORS] = { "GCHapticsLocalityLeftHandle", "GCHapticsLocalityRightHandle", "GCHapticsLocalityLeftTrigger", "GCHapticsLocalityRightTrigger" };
    @autoreleasepool {
        @try {
            GCDeviceHaptics *h = s->pad.haptics;
            NSString *place = word(kit, places[motor]);
            if (!h || !place || ![h.supportedLocalities containsObject:place]) return 0;
            if (!haptics) haptics = dlopen("/System/Library/Frameworks/CoreHaptics.framework/CoreHaptics", RTLD_LAZY | RTLD_LOCAL);
            NSString *type = word(haptics, "CHHapticEventTypeHapticContinuous"), *much = word(haptics, "CHHapticEventParameterIDHapticIntensity");
            Class event = NSClassFromString(@"CHHapticEvent"), value = NSClassFromString(@"CHHapticEventParameter"), pattern = NSClassFromString(@"CHHapticPattern");
            if (!type || !much || !event || !value || !pattern) return 0;
            if (!s->engine[motor]) s->engine[motor] = [h createEngineWithLocality:place];
            CHHapticEngine *engine = s->engine[motor];
            // It may have stopped by itself meanwhile.
            if (!engine || ![engine startAndReturnError:nil]) return 0;
            [s->player[motor] stopAtTime:0 error:nil];
            id how = [[value alloc] initWithParameterID:much value:strength];
            id one = [[event alloc] initWithEventType:type parameters:@[ how ] relativeTime:0 duration:1];
            id all = [[pattern alloc] initWithEvents:@[ one ] parameters:@[] error:nil];
            s->player[motor] = all ? [engine createPlayerWithPattern:all error:nil] : nil;
            return s->player[motor] && [s->player[motor] startAtTime:0 error:nil];
        } @catch (NSException *e) { (void)e; return 0; }
    }
}

void pd_calm(uint32_t pad) {
    Slot *s = find(pad);
    if (!s) return;
    @autoreleasepool { for (int i = 0; i < MOTORS; i++) { [s->player[i] stopAtTime:0 error:nil]; s->player[i] = nil; } }
}

// The colour of its light, if it has one.
int32_t pd_light(uint32_t pad, float r, float g, float b) {
    Slot *s = find(pad);
    Class colour = NSClassFromString(@"GCColor");
    if (!s || !colour || !s->pad.light) return 0;
    @autoreleasepool { s->pad.light.color = [[colour alloc] initWithRed:r green:g blue:b]; }
    return 1;
}

// For tests, where nobody holds a pad: the framework's own pad without hardware goes through everything above, its
// coming and going by the same notifications. `what`: 0 it comes, 1 it goes, 2 button `number` is pressed as far as `x`,
// 3 stick `number` is at `x` and `y`.
int32_t pd_rehearse(uint32_t what, uint32_t number, float x, float y) {
    static __strong GCController *ghost;
    if (!pthread_main_np() || !ears[0]) return 0;
    @autoreleasepool {
        if (what == 0) ghost = [NSClassFromString(@"GCController") controllerWithExtendedGamepad];
        GCExtendedGamepad *g = ghost.extendedGamepad;
        if (!g) return 0;
        if (what < 2) [NSNotificationCenter.defaultCenter postNotificationName:word(kit, what ? "GCControllerDidDisconnectNotification" : "GCControllerDidConnectNotification") object:ghost];
        if (what == 2) {
            GCControllerButtonInput *b = number == PD_1 ? g.buttonA : number == PD_LTRIGGER ? g.leftTrigger : number == PD_FORWARD ? g.buttonMenu : number == PD_BACK ? g.buttonOptions : nil;
            if (number <= PD_LEFT) [g.dpad setValueForXAxis:number == PD_RIGHT ? x : number == PD_LEFT ? -x : 0 yAxis:number == PD_UP ? x : number == PD_DOWN ? -x : 0];
            else if (!b) return 0;
            [b setValue:x];
        }
        if (what == 3) [number ? g.rightThumbstick : g.leftThumbstick setValueForXAxis:x yAxis:y];
        // The handlers come by the main queue, which no window runs in a test.
        for (int i = 0; i < 20; i++) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.002, true);
        if (what == 1) ghost = nil;
    }
    return 1;
}
