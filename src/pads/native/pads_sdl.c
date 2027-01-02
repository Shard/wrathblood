// Game pads on Linux, by SDL 3. It knows some hundred kinds, by cable, Bluetooth or dongle, and gives one layout for all.
// Like gfx/native/window_sdl.c it loads SDL when somebody asks for it, here pd_open, and declares what it uses of it.
//
// SDL tells only the program in front of what is pressed, as a Mac does. Its events for pads lie in one queue with those
// of the window, and each of the two packages takes its own out of it.
#ifndef __APPLE__
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pd.h"

typedef union {
    uint32_t type;
    struct { uint32_t type, reserved; uint64_t time; uint32_t which; uint8_t button, down; uint16_t pad; int16_t value; } any;
    uint8_t whole[128];
} SdlEvent;
_Static_assert(sizeof(SdlEvent) == 128, "an SDL_Event has 128 bytes");

// A pad without hardware, for tests.
typedef struct {
    uint32_t version;
    uint16_t type, pad, vendor, product, axes, buttons, balls, hats, touchpads, sensors, pad2[2];
    uint32_t button_mask, axis_mask;
    const char *name;
    const void *more[2];
    void *mine;
    void (*calls[8])(void);
} SdlGhost;
_Static_assert(sizeof(SdlGhost) == 136, "an SDL_VirtualJoystickDesc has 136 bytes");

enum { E_STICK_CAME = 0x605, E_AXIS = 0x650, E_DOWN, E_UP, E_CAME, E_GONE, E_FIRST = 0x600, E_LAST = 0x6ff };
enum { A_LEFT_X, A_LEFT_Y, A_RIGHT_X, A_RIGHT_Y, A_LEFT_TRIGGER, A_RIGHT_TRIGGER };
enum { JOYSTICK = 0x200, GAMEPAD = 0x2000 };

#define CALLS(X) \
    X(bool, InitSubSystem, (uint32_t what)) \
    X(void, QuitSubSystem, (uint32_t what)) \
    X(bool, SetHint, (const char *name, const char *value)) \
    X(int, PeepEvents, (SdlEvent *events, int most, int what, uint32_t from, uint32_t to)) \
    X(void, FlushEvents, (uint32_t from, uint32_t to)) \
    X(void, UpdateGamepads, (void)) \
    X(bool, IsGamepad, (uint32_t which)) \
    X(void *, OpenGamepad, (uint32_t which)) \
    X(void, CloseGamepad, (void *pad)) \
    X(int, GetGamepadType, (void *pad)) \
    X(const char *, GetGamepadName, (void *pad)) \
    X(int, GetGamepadPowerInfo, (void *pad, int *percent)) \
    X(bool, RumbleGamepad, (void *pad, uint16_t heavy, uint16_t light, uint32_t ms)) \
    X(bool, RumbleGamepadTriggers, (void *pad, uint16_t left, uint16_t right, uint32_t ms)) \
    X(bool, SetGamepadLED, (void *pad, uint8_t r, uint8_t g, uint8_t b)) \
    X(void *, GetGamepadJoystick, (void *pad)) \
    X(uint32_t, AttachVirtualJoystick, (const SdlGhost *what)) \
    X(bool, DetachVirtualJoystick, (uint32_t which)) \
    X(bool, SetJoystickVirtualAxis, (void *stick, int axis, int16_t value)) \
    X(bool, SetJoystickVirtualButton, (void *stick, int button, bool down))

static struct {
#define X(type, name, args) type (*name) args;
    CALLS(X)
#undef X
} sdl;

// One lock for all that start SDL: see gfx/native/window_sdl.c.
__attribute__((weak)) pthread_mutex_t wrathblood_sdl_lock = PTHREAD_MUTEX_INITIALIZER;

#define QUEUE 256
#define PADS 8
#define MOTORS 4

typedef struct {
    uint32_t id, which;              // ours, and SDL's
    void *pad;
    bool shapes;
    float last[6];                   // what was told of each axis
    float shakes[MOTORS];
    double until[MOTORS];
} Slot;

static Slot slots[PADS];
static uint32_t named;               // the number of the last pad
static PdEvent queue[QUEUE];
static uint32_t head, count;
static bool open;
static pthread_t first;
static uint32_t ghost;

static bool here(void) { return open && pthread_equal(first, pthread_self()); }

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
    if (!id || !here()) return NULL;
    for (int i = 0; i < PADS; i++) if (slots[i].id == id) return &slots[i];
    return NULL;
}
static Slot *slot_of(uint32_t which) {
    for (int i = 0; i < PADS; i++) if (slots[i].id && slots[i].which == which) return &slots[i];
    return NULL;
}

static float part(int16_t v) { return v >= 32767 ? 1 : v <= -32767 ? -1 : (float)v / 32768; }

static int16_t whole(float v) { return v >= 1 ? 32767 : v <= -1 ? -32768 : (int16_t)(v * 32768); }

static void came(uint32_t which) {
    Slot *s = NULL;
    if (slot_of(which)) return;
    for (int i = 0; i < PADS && !s; i++) if (!slots[i].id) s = &slots[i];
    void *pad = s ? sdl.OpenGamepad(which) : NULL;
    if (!pad) return;
    int type = sdl.GetGamepadType(pad);
    bool shapes = type >= 4 && type <= 6, swapped = type >= 7 && type <= 10;     // PlayStation 3 to 5, and what belongs to a Switch
    *s = (Slot){ .id = ++named, .which = which, .pad = pad, .shapes = shapes };
    push((PdEvent){ .kind = PD_CAME, .pad = s->id, .number = shapes ? PD_SHAPES : swapped ? PD_SWAPPED : PD_LETTERS });
}

static void gone(uint32_t which) {
    Slot *s = slot_of(which);
    if (!s) return;
    // SDL lets go of everything first. Whoever hears that it is gone does that himself.
    while (count) {
        PdEvent *last = &queue[(head + count - 1) % QUEUE];
        if (last->pad != s->id || last->kind == PD_CAME || last->x != 0 || (last->kind == PD_STICK && last->y != 0)) break;
        count--;
    }
    push((PdEvent){ .kind = PD_GONE, .pad = s->id });
    sdl.CloseGamepad(s->pad);
    *s = (Slot){ 0 };
}

// SDL's buttons, in its order. What lies left of the middle is View or Minus on most pads. A PlayStation's is Share, and
// its touchpad is the key that the others have there.
static int32_t button_of(const Slot *s, uint8_t n) {
    static const int8_t to[] = {
        PD_1, PD_2, PD_3, PD_4, PD_BACK, PD_SYSTEM, PD_FORWARD, PD_LSTICK, PD_RSTICK, PD_LSHOULDER, PD_RSHOULDER, PD_UP, PD_DOWN, PD_LEFT, PD_RIGHT,
        PD_SOCIAL, PD_PADDLE1, PD_PADDLE3, PD_PADDLE2, PD_PADDLE4, PD_BACK,
    };
    if (n >= sizeof to) return -1;
    if (s->shapes && n == 4) return PD_SOCIAL;
    if (s->shapes && n == 15) return -1;                     // a DualSense's key for its microphone
    return to[n];
}

static void take(const SdlEvent *e) {
    uint32_t which = e->any.which;
    if (e->type == E_CAME) { came(which); return; }
    if (e->type == E_GONE) { gone(which); return; }
    if (e->type == E_STICK_CAME) { if (!sdl.IsGamepad(which)) push((PdEvent){ .kind = PD_STRANGE }); return; }
    Slot *s = slot_of(which);
    if (!s) return;
    if (e->type == E_DOWN || e->type == E_UP) {
        int32_t n = button_of(s, e->any.button);
        if (n >= 0) push((PdEvent){ .kind = PD_BUTTON, .pad = s->id, .number = (uint32_t)n, .x = e->type == E_DOWN ? 1 : 0 });
    } else if (e->type == E_AXIS) {
        uint8_t axis = e->any.button;
        if (axis > A_RIGHT_TRIGGER) return;
        float v = part(e->any.value);
        if (v == s->last[axis]) return;                      // one that comes says of each axis that it is at rest
        s->last[axis] = v;
        if (axis >= A_LEFT_TRIGGER) { push((PdEvent){ .kind = PD_BUTTON, .pad = s->id, .number = axis == A_LEFT_TRIGGER ? PD_LTRIGGER : PD_RTRIGGER, .x = v }); return; }
        int x = axis & ~1;                                   // both halves of a stick's way come as one
        push((PdEvent){ .kind = PD_STICK, .pad = s->id, .number = (uint32_t)(x / 2), .x = s->last[x], .y = 0 - s->last[x + 1] });
    }
}

static void pump(void) {
    SdlEvent e[32];
    sdl.UpdateGamepads();
    for (int n; (n = sdl.PeepEvents(e, 32, 2, E_FIRST, E_LAST)) > 0;) for (int i = 0; i < n; i++) take(&e[i]);
}

// Loads SDL, and hears of pads from then on, those first that are there. 0 when it can't be.
int32_t pd_open(void) {
    if (open) return here();
    static bool loaded;
    if (!loaded) {
        void *lib = dlopen("libSDL3.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return 0;
#define X(type, name, args) \
        *(void **)&sdl.name = dlsym(lib, "SDL_" #name); \
        if (!sdl.name) return 0;
        CALLS(X)
#undef X
        sdl.SetHint("SDL_NO_SIGNAL_HANDLERS", "1");
        loaded = true;
    }
    pthread_mutex_lock(&wrathblood_sdl_lock);
    open = sdl.InitSubSystem(GAMEPAD);
    pthread_mutex_unlock(&wrathblood_sdl_lock);
    first = pthread_self();
    return open;
}

void pd_close(void) {
    if (!here()) return;
    for (int i = 0; i < PADS; i++) if (slots[i].id) { sdl.CloseGamepad(slots[i].pad); slots[i] = (Slot){ 0 }; }
    if (ghost) sdl.DetachVirtualJoystick(ghost);
    ghost = head = count = 0;
    sdl.FlushEvents(E_FIRST, E_LAST);
    pthread_mutex_lock(&wrathblood_sdl_lock);
    sdl.QuitSubSystem(GAMEPAD);
    pthread_mutex_unlock(&wrathblood_sdl_lock);
    open = false;
}

// What happened since, oldest first. 0 when that was all.
int32_t pd_next(PdEvent *e) {
    if (!here()) return 0;
    if (!count) pump();
    if (!count) return 0;
    *e = queue[head];
    head = (head + 1) % QUEUE;
    count--;
    return 1;
}

size_t pd_name(uint32_t pad, uint8_t *out, size_t cap) {
    Slot *s = find(pad);
    const char *name = s ? sdl.GetGamepadName(s->pad) : NULL;
    size_t n = name ? strlen(name) : 0;
    if (n > cap) n = cap;
    if (n) memcpy(out, name, n);
    return n;
}

// How full its battery is, 0 to 100; 200 while it charges or hangs at a cable; -1 when it doesn't say.
int32_t pd_power(uint32_t pad) {
    Slot *s = find(pad);
    int much = -1, state = s ? sdl.GetGamepadPowerInfo(s->pad, &much) : 0;
    if (state >= 2 && state <= 4) return 200;
    return state == 1 && much >= 0 && much <= 100 ? much : -1;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

// Shakes for a second. `motor`: 0 the heavy one, in the left grip; 1 the light one in the right; 2 and 3 the triggers.
// SDL sets two at once, so the other one of the pair gets again what it has.
int32_t pd_rumble(uint32_t pad, uint32_t motor, float strength) {
    Slot *s = find(pad);
    if (!s || motor >= MOTORS || !(strength >= 0 && strength <= 1)) return 0;
    double t = now();
    s->shakes[motor] = strength;
    s->until[motor] = t + 1;
    uint32_t a = motor & ~1u;
    uint16_t both[2];
    for (uint32_t i = 0; i < 2; i++) both[i] = s->until[a + i] > t ? (uint16_t)(s->shakes[a + i] * 65535) : 0;
    return a ? sdl.RumbleGamepadTriggers(s->pad, both[0], both[1], 1000) : sdl.RumbleGamepad(s->pad, both[0], both[1], 1000);
}

void pd_calm(uint32_t pad) {
    Slot *s = find(pad);
    if (!s) return;
    for (int i = 0; i < MOTORS; i++) s->until[i] = 0;
    sdl.RumbleGamepad(s->pad, 0, 0, 0);
    sdl.RumbleGamepadTriggers(s->pad, 0, 0, 0);
}

// The colour of its light, if it has one.
int32_t pd_light(uint32_t pad, float r, float g, float b) {
    Slot *s = find(pad);
    if (!s || !(r >= 0 && r <= 1 && g >= 0 && g <= 1 && b >= 0 && b <= 1)) return 0;
    return sdl.SetGamepadLED(s->pad, (uint8_t)(r * 255), (uint8_t)(g * 255), (uint8_t)(b * 255));
}

// For tests, where nobody holds a pad: SDL's own pad without hardware goes through everything above. `what`: 0 it comes, 1
// it goes, 2 button `number` is pressed as far as `x`, 3 stick `number` is at `x` and `y`.
int32_t pd_rehearse(uint32_t what, uint32_t number, float x, float y) {
    if (!here()) return 0;
    if (what == 0) {
        SdlGhost g = { .version = sizeof g, .type = 1, .axes = 6, .buttons = 15, .name = "ExtendedGamepad" };
        ghost = sdl.AttachVirtualJoystick(&g);
        pump();
        return ghost != 0;
    }
    Slot *s = slot_of(ghost);
    if (!ghost || !s) return 0;
    void *stick = sdl.GetGamepadJoystick(s->pad);
    bool good = false;
    if (what == 1) { good = sdl.DetachVirtualJoystick(ghost); ghost = 0; }
    else if (what == 3) {
        int axis = number ? A_RIGHT_X : A_LEFT_X;
        good = sdl.SetJoystickVirtualAxis(stick, axis, whole(x)) && sdl.SetJoystickVirtualAxis(stick, axis + 1, whole(-y));
    } else if (what == 2 && (number == PD_LTRIGGER || number == PD_RTRIGGER)) {
        good = sdl.SetJoystickVirtualAxis(stick, number == PD_LTRIGGER ? A_LEFT_TRIGGER : A_RIGHT_TRIGGER, x >= 1 ? 32767 : (int16_t)(x * 65536 - 32767));
    } else if (what == 2) {
        for (uint8_t i = 0; i < 15 && !good; i++) if (button_of(s, i) == (int32_t)number) good = sdl.SetJoystickVirtualButton(stick, i, x > 0);
    }
    pump();
    return good;
}
#endif
