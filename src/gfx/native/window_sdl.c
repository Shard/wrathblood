// A window on Linux, by SDL 3, on Wayland or X11. SDL is loaded when the first window opens and not with the program: who
// needs no window needs no SDL, and a build needs nothing of it either. So what we use of it is declared here. SDL 3 never
// changes these.
//
// The contract is window_mac.m's. What is different here:
//   - OVER and FULL are the same to the system: a window over the whole screen, in the screen's own size.
//   - A window that stays hidden wants X11 if it is there, also below a Wayland desktop: Wayland gives a window that isn't
//     shown no pictures.
//   - The system doesn't stretch what is drawn in another size. stretch.c does.
#ifndef __APPLE__
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gx.h"

// The kinds are window.blood's.
enum { CLOSE = 1, RESIZED, FOCUS, KEY_DOWN, KEY_UP, TEXT, MOVED, BUTTON_DOWN, BUTTON_UP, WHEEL, COMPOSING };
enum { SHIFT = 1, CONTROL = 2, ALT = 4, COMMAND = 8, REPEAT = 16 };
typedef struct { uint32_t kind, key, mods, number; float x, y, dx, dy; } GxEvent;

// ---- SDL ----

typedef struct { uint32_t display, format; int w, h; float density, rate; int top, bottom; void *own; } SdlMode;
typedef struct { int x, y, w, h; } SdlRect;
typedef union {
    uint32_t type;
    struct { uint32_t type, reserved; uint64_t time; uint32_t window; } any;
    struct { uint32_t type, reserved; uint64_t time; uint32_t window, which, scancode, key; uint16_t mod, raw; bool down, repeat; } key;
    struct { uint32_t type, reserved; uint64_t time; uint32_t window; const char *text; int32_t start, length; } text;
    struct { uint32_t type, reserved; uint64_t time; uint32_t window, which, state; float x, y, dx, dy; } motion;
    struct { uint32_t type, reserved; uint64_t time; uint32_t window, which; uint8_t button; bool down; uint8_t clicks, pad; float x, y; } button;
    struct { uint32_t type, reserved; uint64_t time; uint32_t window, which; float dx, dy; uint32_t direction; float x, y; } wheel;
    uint8_t whole[128];
} SdlEvent;
_Static_assert(sizeof(SdlEvent) == 128, "an SDL_Event has 128 bytes");

enum {
    E_QUIT = 0x100, E_PIXELS = 0x207, E_FOCUS = 0x20e, E_BLUR = 0x20f, E_CLOSE = 0x210, E_SCALE = 0x214, E_COVERS = 0x217, E_UNCOVERS = 0x218,
    E_KEY_DOWN = 0x300, E_KEY_UP, E_EDITING, E_TEXT, E_MOTION = 0x400, E_BUTTON_DOWN, E_BUTTON_UP, E_WHEEL,
    E_PADS = 0x600, E_AFTER_PADS = 0x700,
};
enum { F_FULLSCREEN = 1, F_OCCLUDED = 4, F_HIDDEN = 8, F_RESIZABLE = 0x20, F_MINIMIZED = 0x40, F_DENSE = 0x2000, F_VULKAN = 0x10000000 };
enum { M_SHIFT = 3, M_CONTROL = 0xc0, M_ALT = 0x300, M_GUI = 0xc00 };
#define NO_LETTER 0x60000000u        // keys that SDL names by their place and not by a letter

#define CALLS(X) \
    X(bool, InitSubSystem, (uint32_t what)) \
    X(bool, SetAppMetadata, (const char *name, const char *version, const char *id)) \
    X(bool, SetHint, (const char *name, const char *value)) \
    X(const char *, GetError, (void)) \
    X(const char *, GetCurrentVideoDriver, (void)) \
    X(void, free, (void *at)) \
    X(void *, CreateWindow, (const char *title, int w, int h, uint64_t flags)) \
    X(void, DestroyWindow, (void *window)) \
    X(uint32_t, GetWindowID, (void *window)) \
    X(uint32_t, GetWindowProperties, (void *window)) \
    X(void *, GetPointerProperty, (uint32_t props, const char *name, void *other)) \
    X(int64_t, GetNumberProperty, (uint32_t props, const char *name, int64_t other)) \
    X(uint64_t, GetWindowFlags, (void *window)) \
    X(bool, GetWindowSizeInPixels, (void *window, int *w, int *h)) \
    X(float, GetWindowPixelDensity, (void *window)) \
    X(float, GetWindowDisplayScale, (void *window)) \
    X(bool, SetWindowSize, (void *window, int w, int h)) \
    X(bool, SetWindowTitle, (void *window, const char *title)) \
    X(bool, SetWindowResizable, (void *window, bool can)) \
    X(bool, SetWindowFullscreen, (void *window, bool on)) \
    X(bool, SyncWindow, (void *window)) \
    X(uint32_t, GetPrimaryDisplay, (void)) \
    X(uint32_t, GetDisplayForWindow, (void *window)) \
    X(const SdlMode *, GetDesktopDisplayMode, (uint32_t display)) \
    X(SdlMode **, GetFullscreenDisplayModes, (uint32_t display, int *count)) \
    X(void, PumpEvents, (void)) \
    X(int, PeepEvents, (SdlEvent *events, int most, int what, uint32_t from, uint32_t to)) \
    X(void, FlushEvents, (uint32_t from, uint32_t to)) \
    X(bool, WaitEventTimeout, (SdlEvent *event, int32_t ms)) \
    X(uint32_t, GetKeyFromScancode, (uint32_t scancode, uint16_t mods, bool for_event)) \
    X(bool, StartTextInput, (void *window)) \
    X(bool, StopTextInput, (void *window)) \
    X(bool, SetTextInputArea, (void *window, const SdlRect *at, int cursor)) \
    X(bool, HideCursor, (void)) \
    X(bool, ShowCursor, (void)) \
    X(bool, SetWindowRelativeMouseMode, (void *window, bool on)) \
    X(void, WarpMouseInWindow, (void *window, float x, float y)) \
    X(char *, GetClipboardText, (void)) \
    X(bool, SetClipboardText, (const char *text))

static struct {
#define X(type, name, args) type (*name) args;
    CALLS(X)
#undef X
} sdl;

// The packages gfx, pads and sound all start SDL, each for itself and from threads of their own. This is one lock for
// all of them, whichever of them are in a program.
__attribute__((weak)) pthread_mutex_t wrathblood_sdl_lock = PTHREAD_MUTEX_INITIALIZER;

static pthread_t first;              // the thread that has the windows

// NULL, or what is wrong.
static const char *start(bool quiet, bool hidden) {
    static bool ready;
    static char why[160];
    if (ready) return pthread_equal(first, pthread_self()) ? NULL : "windows can only be used from the thread that opened the first one";
    // On a bare console SDL would draw without a desktop, and the graphics library can't.
    const char *none = "there are no windows on this system: neither Wayland nor X11 is running here";
    if (!getenv("WAYLAND_DISPLAY") && !getenv("DISPLAY")) return none;
    void *lib = dlopen("libSDL3.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return "there are no windows on this system without SDL 3. Install sdl3 (Arch), SDL3 (Fedora) or libsdl3-0 (Debian, Ubuntu)";
#define X(type, name, args) \
    *(void **)&sdl.name = dlsym(lib, "SDL_" #name); \
    if (!sdl.name) return "this SDL 3 has no SDL_" #name;
    CALLS(X)
#undef X
    sdl.SetAppMetadata("wrathblood", NULL, "wrathblood");
    sdl.SetHint("SDL_NO_SIGNAL_HANDLERS", "1");             // the program has its own
    sdl.SetHint("SDL_QUIT_ON_LAST_WINDOW_CLOSE", "0");
    if (quiet) {
        sdl.SetHint("SDL_WINDOW_ACTIVATE_WHEN_SHOWN", "0");
        sdl.SetHint("SDL_VIDEO_ALLOW_SCREENSAVER", "1");
    }
    // Who says SDL_VIDEO_DRIVER himself goes before this.
    if (hidden) sdl.SetHint("SDL_VIDEO_DRIVER", "x11,wayland");
    pthread_mutex_lock(&wrathblood_sdl_lock);
    bool good = sdl.InitSubSystem(0x20);
    pthread_mutex_unlock(&wrathblood_sdl_lock);
    if (!good) { snprintf(why, sizeof why, "there are no windows on this system: %s", sdl.GetError()); return why; }
    const char *driver = sdl.GetCurrentVideoDriver();
    if (!driver || (strcmp(driver, "wayland") && strcmp(driver, "x11"))) return none;
    first = pthread_self();
    ready = true;
    return NULL;
}

// ---- windows ----

#define QUEUE 512
#define WINDOWS 8
// Of the clipboard, and of what an input method is composing.
#define MOST_TEXT (1u << 20)
#define MOST_MARKED 1024u

enum { PLAIN = 0, OVER = 1, FULL = 2 };

typedef struct {
    uint64_t id;
    void *window;
    uint32_t number;                 // SDL's for it
    GxEvent queue[QUEUE];
    uint32_t head, count;
    uint32_t w, h;                   // the size last told
    bool unseen;                     // it stays hidden
    bool hides, held;                // the pointer
    float x, y;                      // where it is, or was when it began to be held, in SDL's units
    bool typing;                     // keys are for a text, and go through the system's input methods
    SdlRect at;                      // where that text was told to be
    char *board;                     // the clipboard of a window that stays hidden: not the user's
    char marked[MOST_MARKED];        // what an input method or a dead key has begun
    size_t from, to;                 // the bytes of it that are being chosen
    int32_t mode;
    uint32_t plain_w, plain_h;       // its size with a frame, in pixels, while it covers the screen
    uint32_t grid_w, grid_h;         // what is drawn has this size and is stretched to the window, or 0: the window's own
    uint32_t ahead;
} Window;

static Window windows[WINDOWS];
static uint64_t opened;

static Window *find(uint64_t id) {
    if (!id || !pthread_equal(first, pthread_self())) return NULL;
    Window *w = &windows[id % WINDOWS];
    return w->id == id ? w : NULL;
}

static void push(Window *w, GxEvent e) {
    if (w->count && e.kind == MOVED) {
        GxEvent *last = &w->queue[(w->head + w->count - 1) % QUEUE];
        if (last->kind == MOVED) { last->x = e.x; last->y = e.y; last->dx += e.dx; last->dy += e.dy; last->mods = e.mods; return; }
    }
    // Nobody fetches. Keep the newest: a key that went up must not stay down.
    if (w->count == QUEUE) { w->head = (w->head + 1) % QUEUE; w->count--; }
    w->queue[(w->head + w->count++) % QUEUE] = e;
}

// Pixels in one of SDL's units: 1 on X11, the screen's scale on Wayland.
static float density(Window *w) {
    float d = sdl.GetWindowPixelDensity(w->window);
    return d > 0 ? d : 1;
}

static const SdlMode *screen_of(Window *w) {
    uint32_t d = w ? sdl.GetDisplayForWindow(w->window) : 0;
    return sdl.GetDesktopDisplayMode(d ? d : sdl.GetPrimaryDisplay());
}
static uint32_t scaled(int n, float k) { long x = lroundf((float)n * (k > 0 ? k : 1)); return x > 0 ? (uint32_t)x : 0; }

static void pixels(Window *w, uint32_t *width, uint32_t *height) {
    int a = 0, b = 0;
    sdl.GetWindowSizeInPixels(w->window, &a, &b);
    *width = a > 0 ? (uint32_t)a : 0;
    *height = b > 0 ? (uint32_t)b : 0;
    // With a scale such as 1.5 a whole screen may come out a pixel wider than it is, and then nothing on it is sharp.
    const SdlMode *m = sdl.GetWindowFlags(w->window) & F_FULLSCREEN ? screen_of(w) : NULL;
    uint32_t x = m ? scaled(m->w, m->density) : 0, y = m ? scaled(m->h, m->density) : 0;
    if (m && *width - x + 1 <= 2 && *height - y + 1 <= 2) { *width = x; *height = y; }
}

// How many of the window's pixels one of the picture's takes, and where the picture begins in it: with a grid of another
// shape there is black at two sides.
static float stretch(Window *w, float *x, float *y) {
    uint32_t a, b;
    *x = *y = 0;
    pixels(w, &a, &b);
    if (!w->grid_w || !a || !b) return 1;
    float k = fminf((float)a / (float)w->grid_w, (float)b / (float)w->grid_h);
    *x = ((float)a - (float)w->grid_w * k) / 2;
    *y = ((float)b - (float)w->grid_h * k) / 2;
    return k;
}

static void tell(Window *x) {
    uint32_t w = x->grid_w, h = x->grid_h;
    if (!w) pixels(x, &w, &h);
    if (!w || !h || (w == x->w && h == x->h)) return;
    x->w = w; x->h = h;
    push(x, (GxEvent){ .kind = RESIZED, .key = w, .number = h });
}

static uint32_t mods_of(uint16_t m) {
    return (m & M_SHIFT ? SHIFT : 0) | (m & M_CONTROL ? CONTROL : 0) | (m & M_ALT ? ALT : 0) | (m & M_GUI ? COMMAND : 0);
}

// The next character of a text in UTF-8, or 0 at its end or where it is none.
static uint32_t next_char(const char **at) {
    const uint8_t *s = (const uint8_t *)*at;
    uint32_t n = s[0] < 0x80 ? 1 : s[0] >= 0xc2 && s[0] < 0xe0 ? 2 : s[0] >= 0xe0 && s[0] < 0xf0 ? 3 : s[0] >= 0xf0 && s[0] < 0xf5 ? 4 : 0;
    if (!s[0] || !n) return 0;
    uint32_t c = n == 1 ? s[0] : s[0] & (0x7fu >> n);
    for (uint32_t i = 1; i < n; i++) {
        if ((s[i] & 0xc0) != 0x80) return 0;
        c = c << 6 | (s[i] & 0x3f);
    }
    if ((n == 3 && c < 0x800) || (n == 4 && (c < 0x10000 || c > 0x10ffff)) || (c >= 0xd800 && c < 0xe000)) return 0;
    *at += n;
    return c;
}

static void push_char(Window *w, uint32_t c) {
    if (c >= 32 && c != 127 && c <= 0x10ffff) push(w, (GxEvent){ .kind = TEXT, .number = c });
}

// `start` and `length` count characters, and are -1 when the input method doesn't say: then the caret is at the end.
static void composed(Window *w, const char *text, int32_t start, int32_t length) {
    bool had = w->marked[0];
    const char *at = text;
    size_t from = 0, to = 0;
    int32_t n = 0;
    for (;;) {
        size_t here = (size_t)(at - text);
        if (n == start) from = here;
        if (length > 0 && n == start + length) to = here;
        const char *before = at;
        if (!next_char(&at)) break;
        if ((size_t)(at - text) >= MOST_MARKED) { at = before; break; }
        n++;
    }
    size_t all = (size_t)(at - text);
    memmove(w->marked, text, all);
    w->marked[all] = 0;
    w->from = start < 0 || start > n ? all : from;
    w->to = length > 0 && start >= 0 ? (start + length <= n ? to : all) : w->from;
    if (had || all) push(w, (GxEvent){ .kind = COMPOSING });
}

// What a key types with these modifiers held, 0 for nothing.
static uint32_t letter_of(uint32_t key) { return key >= 32 && key != 127 && !(key & NO_LETTER) ? key : 0; }

static void key(Window *w, uint32_t scancode, uint32_t code, uint16_t mod, bool down, bool repeat, uint32_t text) {
    // SDL's numbers for the places of keys are those of USB keyboards.
    uint32_t place = scancode < 0x100 ? scancode : 0;
    if (!down) { if (place) push(w, (GxEvent){ .kind = KEY_UP, .key = place, .mods = mods_of(mod) }); return; }
    if (place) push(w, (GxEvent){ .kind = KEY_DOWN, .key = place, .number = letter_of(code), .mods = mods_of(mod) | (repeat ? REPEAT : 0) });
    // Where nobody writes, a key types what stands on it. For a text, SDL says it after this.
    if (text && !(mod & (M_CONTROL | M_GUI))) push_char(w, text);
}

static GxEvent pointed(Window *w, uint32_t kind, float x, float y) {
    float left, top, k = stretch(w, &left, &top), d = density(w);
    return (GxEvent){ .kind = kind, .x = (x * d - left) / k, .y = (y * d - top) / k };
}
// 1 left, 2 right, 3 middle, then the others: WoW's own numbers. SDL has the middle one second.
static uint32_t button_of(uint32_t n) { return n == 2 ? 3 : n == 3 ? 2 : n; }

static bool covers(Window *w) { return sdl.GetWindowFlags(w->window) & F_FULLSCREEN; }

static uint16_t held_mods;           // of the last key, since a button doesn't tell

static void take(const SdlEvent *e) {
    if (e->type == E_QUIT) {
        for (int i = 0; i < WINDOWS; i++) if (windows[i].id) push(&windows[i], (GxEvent){ .kind = CLOSE });
        return;
    }
    Window *w = NULL;
    for (int i = 0; i < WINDOWS && !w; i++) if (windows[i].id && windows[i].number == e->any.window) w = &windows[i];
    if (!w) return;
    switch (e->type) {
    case E_CLOSE: push(w, (GxEvent){ .kind = CLOSE }); break;
    case E_PIXELS: case E_SCALE: tell(w); break;
    case E_FOCUS: push(w, (GxEvent){ .kind = FOCUS, .number = 1 }); break;
    case E_BLUR: held_mods = 0; push(w, (GxEvent){ .kind = FOCUS }); break;
    // The user's own doing, by a key of his desktop. An answer to us may come when we have asked for something else again.
    case E_COVERS: if (!w->unseen && covers(w) && w->mode == PLAIN) w->mode = FULL; tell(w); break;
    case E_UNCOVERS: if (!w->unseen && !covers(w)) w->mode = PLAIN; tell(w); break;
    case E_KEY_DOWN: case E_KEY_UP:
        held_mods = e->key.mod;
        key(w, e->key.scancode, e->key.key, e->key.mod, e->type == E_KEY_DOWN, e->key.repeat,
            w->typing || e->key.mod & M_ALT ? 0 : letter_of(sdl.GetKeyFromScancode(e->key.scancode, e->key.mod, false)));
        break;
    case E_EDITING: if (w->typing) composed(w, e->text.text ? e->text.text : "", e->text.start, e->text.length); break;
    case E_TEXT:
        if (!w->typing || !e->text.text) break;
        composed(w, "", 0, 0);
        for (const char *at = e->text.text; *at;) { uint32_t c = next_char(&at); if (!c) break; push_char(w, c); }
        break;
    case E_MOTION: {
        // SDL lets the place run on while the pointer is held.
        if (!w->held) { w->x = e->motion.x; w->y = e->motion.y; }
        GxEvent m = pointed(w, MOVED, w->x, w->y);
        float x, y, k = density(w) / stretch(w, &x, &y);
        m.dx = e->motion.dx * k; m.dy = e->motion.dy * k; m.mods = mods_of(held_mods);
        push(w, m);
        break;
    }
    case E_BUTTON_DOWN: case E_BUTTON_UP: {
        if (!w->held) { w->x = e->button.x; w->y = e->button.y; }
        GxEvent b = pointed(w, e->type == E_BUTTON_DOWN ? BUTTON_DOWN : BUTTON_UP, w->x, w->y);
        b.number = button_of(e->button.button); b.mods = mods_of(held_mods);
        push(w, b);
        break;
    }
    case E_WHEEL: {
        GxEvent s = pointed(w, WHEEL, e->wheel.x, e->wheel.y);
        s.dx = -e->wheel.dx; s.dy = e->wheel.dy; s.mods = mods_of(held_mods);
        if (s.dx != 0 || s.dy != 0) push(w, s);
        break;
    }
    default: break;
    }
}

static void pump(void) {
    SdlEvent e[32];
    sdl.PumpEvents();
    // Those of game pads are for the package `pads`, which fetches them itself.
    for (int n; (n = sdl.PeepEvents(e, 32, 2, E_QUIT, E_PADS - 1)) > 0;) for (int i = 0; i < n; i++) take(&e[i]);
    sdl.FlushEvents(E_AFTER_PADS, 0xffff);
}

// In pixels, with a frame or in hiding.
static void size_to(Window *x, uint32_t w, uint32_t h) {
    float d = density(x);
    sdl.SetWindowSize(x->window, (int)lroundf((float)w / d), (int)lroundf((float)h / d));
    sdl.SyncWindow(x->window);
}

static void turn_to(Window *w, int32_t mode) {
    if (mode == w->mode) return;
    int32_t was = w->mode;
    w->mode = mode;
    if (was == PLAIN) {
        pixels(w, &w->plain_w, &w->plain_h);
        const SdlMode *m = w->unseen ? screen_of(w) : NULL;
        if (m) size_to(w, scaled(m->w, m->density), scaled(m->h, m->density));
        else if (!w->unseen) { sdl.SetWindowFullscreen(w->window, true); sdl.SyncWindow(w->window); }
    } else if (mode == PLAIN) {
        if (!w->unseen) { sdl.SetWindowFullscreen(w->window, false); sdl.SyncWindow(w->window); }
        uint32_t a, b;
        pixels(w, &a, &b);
        if (w->plain_w && (a != w->plain_w || b != w->plain_h)) size_to(w, w->plain_w, w->plain_h);
    }
    tell(w);
}

static char *text_of(const uint8_t *s, size_t n) {
    char *t = malloc(n * 2 + 1);
    if (!t) return NULL;
    memcpy(t, s, n);
    t[n] = 0;
    const char *at = t;
    while (*at && next_char(&at)) {}
    if (!*at) return t;
    // A text of the game may hold any bytes: then they are Latin-1.
    size_t k = 0;
    for (size_t i = 0; i < n && s[i]; i++) {
        if (s[i] < 0x80) t[k++] = (char)s[i];
        else { t[k++] = (char)(0xc0 | s[i] >> 6); t[k++] = (char)(0x80 | (s[i] & 0x3f)); }
    }
    t[k] = 0;
    return t;
}

// ---- the calls ----

// `how` 1, quiet: without taking the keyboard from whoever is typing. 2, hidden: never on the screen.
uint64_t gx_window_open(const uint8_t *title, size_t n, uint32_t w, uint32_t h, int32_t how, uint8_t *why, size_t cap, uint64_t *len) {
    *len = 0;
    uint64_t id = 0;
    const char *bad = start(how != 0, how == 2);
    for (int i = 0; i < WINDOWS && !id && !bad; i++) {
        uint64_t next = ++opened;
        if (!windows[next % WINDOWS].id) id = next;
    }
    if (!bad && !id) bad = "too many windows are open";
    if (!bad) {
        Window *x = &windows[id % WINDOWS];
        *x = (Window){ .unseen = how == 2, .ahead = 2 };
        // The size is asked for in pixels; SDL has it in the desktop's own units.
        const SdlMode *m = screen_of(NULL);
        float d = m && m->density > 0 ? m->density : 1;
        char *name = text_of(title, n);
        x->window = sdl.CreateWindow(name ? name : "", (int)lroundf((float)w / d), (int)lroundf((float)h / d), F_RESIZABLE | F_DENSE | F_VULKAN | (how == 2 ? F_HIDDEN : 0));
        free(name);
        if (!x->window) { bad = sdl.GetError(); id = 0; }
        else {
            x->id = id;
            x->number = sdl.GetWindowID(x->window);
            sdl.SyncWindow(x->window);
            tell(x);
        }
    }
    if (bad) {
        size_t k = strlen(bad);
        *len = k < cap ? k : cap;
        memcpy(why, bad, *len);
    }
    return id;
}

WGPUSurface gx_window_surface(WGPUInstance instance, uint64_t window) {
    Window *w = find(window);
    if (!w) return NULL;
    uint32_t p = sdl.GetWindowProperties(w->window);
    void *wayland = sdl.GetPointerProperty(p, "SDL.window.wayland.surface", NULL), *x11 = sdl.GetPointerProperty(p, "SDL.window.x11.display", NULL);
    WGPUSurfaceSourceWaylandSurface a = { .chain = { .sType = WGPUSType_SurfaceSourceWaylandSurface }, .display = sdl.GetPointerProperty(p, "SDL.window.wayland.display", NULL), .surface = wayland };
    WGPUSurfaceSourceXlibWindow b = { .chain = { .sType = WGPUSType_SurfaceSourceXlibWindow }, .display = x11, .window = (uint64_t)sdl.GetNumberProperty(p, "SDL.window.x11.window", 0) };
    if (!wayland && !x11) return NULL;
    WGPUSurfaceDescriptor d = { .nextInChain = wayland ? &a.chain : &b.chain };
    return wgpuInstanceCreateSurface(instance, &d);
}

// Whether what is drawn has another size than the window, and the window's own size.
bool gx_window_stretched(uint64_t window, uint32_t *w, uint32_t *h) {
    Window *x = find(window);
    *w = *h = 0;
    if (!x || !x->grid_w) return false;
    pixels(x, w, h);
    return *w && *h;
}

void gx_window_ahead(uint64_t window, uint32_t ahead) { Window *x = find(window); if (x) x->ahead = ahead; }
// How many pictures go round between us and the screen.
uint32_t gx_window_buffers(uint64_t window) { Window *w = find(window); return w ? w->ahead + 1 : 0; }

int32_t gx_window_next(uint64_t window, GxEvent *e) {
    Window *w = find(window);
    if (!w) return 0;
    if (!w->count) pump();
    if (!w->count) return 0;
    *e = w->queue[w->head];
    w->head = (w->head + 1) % QUEUE;
    w->count--;
    return 1;
}

// Sleeps until something happens, at most this long.
void gx_window_wait(uint64_t window, double seconds) {
    Window *w = find(window);
    if (!w || w->count || !(seconds > 0)) return;
    sdl.WaitEventTimeout(NULL, seconds < 1000 ? (int32_t)ceil(seconds * 1000) : 1000000);
    pump();
}

// In pixels. Answers whether any of the window can be seen.
int32_t gx_window_size(uint64_t window, uint32_t *w, uint32_t *h, float *scale) {
    Window *x = find(window);
    *w = *h = 0;
    *scale = 1;
    if (!x) return 0;
    *w = x->w;
    *h = x->h;
    float a, b, d = sdl.GetWindowDisplayScale(x->window);
    *scale = (d > 0 ? d : 1) / stretch(x, &a, &b);
    return x->unseen || !(sdl.GetWindowFlags(x->window) & (F_OCCLUDED | F_MINIMIZED));
}

void gx_window_resize(uint64_t window, uint32_t w, uint32_t h) {
    Window *x = find(window);
    if (!x || !w || !h) return;
    // One that covers its screen has this size once it has a frame again.
    if (x->mode != PLAIN) { x->plain_w = w; x->plain_h = h; return; }
    size_to(x, w, h);
    tell(x);
}

void gx_window_mode(uint64_t window, int32_t mode) {
    Window *x = find(window);
    if (x && mode >= PLAIN && mode <= FULL) turn_to(x, mode);
}
int32_t gx_window_mode_now(uint64_t window) { Window *x = find(window); return x ? x->mode : 0; }

void gx_window_lock(uint64_t window, int32_t locked) { Window *x = find(window); if (x) sdl.SetWindowResizable(x->window, !locked); }
int32_t gx_window_locked(uint64_t window) { Window *x = find(window); return x && !(sdl.GetWindowFlags(x->window) & F_RESIZABLE); }

// What is drawn gets this size, whatever the window's is. 0: the window's own.
void gx_window_grid(uint64_t window, uint32_t w, uint32_t h) {
    Window *x = find(window);
    if (!x) return;
    if (!w || !h) w = h = 0;
    x->grid_w = w; x->grid_h = h;
    tell(x);
}

// The screen that has the window: first its own size in pixels and how often it shows a picture in a second, then whatever
// else it could be set to, three numbers each. Answers how many there are.
size_t gx_window_screen(uint64_t window, uint32_t *out, size_t cap) {
    Window *x = find(window);
    const SdlMode *own = x ? screen_of(x) : NULL;
    if (!own) return 0;
    size_t n = 0;
    int count = 0;
    SdlMode **all = sdl.GetFullscreenDisplayModes(sdl.GetDisplayForWindow(x->window), &count);
    // The screen's own is at least there, where a desktop names no others.
    for (int i = -1; i < (all && count > 0 ? count : 1); i++) {
        const SdlMode *m = i < 0 || !all || count < 1 ? own : all[i];
        if (n * 3 + 3 <= cap) {
            out[n * 3] = scaled(m->w, m->density); out[n * 3 + 1] = scaled(m->h, m->density);
            out[n * 3 + 2] = scaled(1, m->rate > 0 ? m->rate : 60);
        }
        n++;
    }
    if (all) sdl.free(all);
    return n;
}

void gx_window_title(uint64_t window, const uint8_t *title, size_t n) {
    Window *x = find(window);
    char *name = x ? text_of(title, n) : NULL;
    if (name) sdl.SetWindowTitle(x->window, name);
    free(name);
}

// `held`: the pointer stays where it is and only MOVED's dx and dy tell of the mouse, for turning the camera.
void gx_window_cursor(uint64_t window, int32_t shown, int32_t held) {
    Window *x = find(window);
    if (!x) return;
    bool hide = !shown || held, hold = held != 0;
    if (hide != x->hides) { if (hide) sdl.HideCursor(); else sdl.ShowCursor(); }
    if (hold != x->held) {
        pump();                      // what the hand did until now
        sdl.SetWindowRelativeMouseMode(x->window, hold);
        x->held = hold;
        if (!hold && !x->unseen) {
            // SDL goes to where the pointer would be by now, and back. The hand did neither.
            sdl.WarpMouseInWindow(x->window, x->x, x->y);
            sdl.PumpEvents();
            sdl.FlushEvents(E_MOTION, E_MOTION);
        }
    }
    x->hides = hide;
}

void gx_window_close(uint64_t window) {
    Window *x = find(window);
    if (!x) return;
    gx_window_cursor(window, 1, 0);
    void *was = x->window;
    free(x->board);
    *x = (Window){ 0 };
    sdl.DestroyWindow(was);
    pump();                          // so that it leaves the screen now
}

// ---- text ----

// Whether the keys are for a text, and where it is: pixels from the top left. This comes with every picture.
void gx_window_typing(uint64_t window, int32_t on, float left, float top, float w, float h) {
    Window *x = find(window);
    if (!x) return;
    if (on) {
        float a, b, k = stretch(x, &a, &b), d = density(x);
        SdlRect at = { (int)((left * k + a) / d), (int)((top * k + b) / d), (int)(w * k / d), (int)(h * k / d) };
        if (!x->typing || memcmp(&at, &x->at, sizeof at)) sdl.SetTextInputArea(x->window, &at, 0);
        x->at = at;
    }
    if ((on != 0) == x->typing) return;
    x->typing = on != 0;
    if (on) sdl.StartTextInput(x->window);
    else { sdl.StopTextInput(x->window); composed(x, "", 0, 0); }
}

// `from` and `to`: the bytes that are being chosen.
size_t gx_window_composing(uint64_t window, uint8_t *out, size_t cap, uint64_t *from, uint64_t *to) {
    *from = *to = 0;
    Window *x = find(window);
    if (!x) return 0;
    size_t n = strlen(x->marked);
    if (cap && n) memcpy(out, x->marked, n < cap ? n : cap);
    *from = x->from;
    *to = x->to;
    return n;
}

size_t gx_window_clipboard(uint64_t window, uint8_t *out, size_t cap) {
    Window *x = find(window);
    if (!x) return 0;
    char *s = x->unseen ? x->board : sdl.GetClipboardText();
    size_t n = s ? strlen(s) : 0;
    if (n > MOST_TEXT) n = MOST_TEXT;
    if (cap && n) memcpy(out, s, n < cap ? n : cap);
    if (!x->unseen && s) sdl.free(s);
    return n;
}

void gx_window_set_clipboard(uint64_t window, const uint8_t *text, size_t n) {
    Window *x = find(window);
    char *s = x ? text_of(text, n) : NULL;
    if (!s) return;
    if (x->unseen) { free(x->board); x->board = s; return; }
    sdl.SetClipboardText(s);
    free(s);
}

// Does as if the user had done it, for tests. It goes the way of a real event from where SDL hands those over.
void gx_window_pretend(uint64_t window, const GxEvent *e) {
    Window *x = find(window);
    if (!x) return;
    float left, top, k = stretch(x, &left, &top), d = density(x), at = (e->x * k + left) / d, down = (e->y * k + top) / d;
    SdlEvent made = { .any = { .window = x->number } };
    uint16_t mod = (uint16_t)((e->mods & SHIFT ? 1 : 0) | (e->mods & CONTROL ? 0x40 : 0) | (e->mods & ALT ? 0x100 : 0) | (e->mods & COMMAND ? 0x400 : 0));
    char text[5] = { 0 };
    uint32_t c = e->number;
    if (c < 0x80) text[0] = (char)c;
    else if (c < 0x800) { text[0] = (char)(0xc0 | c >> 6); text[1] = (char)(0x80 | (c & 0x3f)); }
    else if (c < 0x10000) { text[0] = (char)(0xe0 | c >> 12); text[1] = (char)(0x80 | (c >> 6 & 0x3f)); text[2] = (char)(0x80 | (c & 0x3f)); }
    else { text[0] = (char)(0xf0 | c >> 18); text[1] = (char)(0x80 | (c >> 12 & 0x3f)); text[2] = (char)(0x80 | (c >> 6 & 0x3f)); text[3] = (char)(0x80 | (c & 0x3f)); }
    bool typing = x->typing;
    switch (e->kind) {
    // What it types is said and not looked up: nobody knows the layout of the keyboard here.
    case KEY_DOWN: case KEY_UP: key(x, e->key, sdl.GetKeyFromScancode(e->key, 0, true), mod, e->kind == KEY_DOWN, false, c); return;
    case CLOSE: made.any.type = E_CLOSE; break;
    case MOVED: made.motion.type = E_MOTION; made.motion.x = at; made.motion.y = down; made.motion.dx = e->dx * k / d; made.motion.dy = e->dy * k / d; break;
    case BUTTON_DOWN: case BUTTON_UP:
        made.button.type = e->kind == BUTTON_DOWN ? E_BUTTON_DOWN : E_BUTTON_UP;
        made.button.button = (uint8_t)button_of(e->number); made.button.x = at; made.button.y = down;
        break;
    case WHEEL: made.wheel.type = E_WHEEL; made.wheel.x = at; made.wheel.y = down; made.wheel.dx = -e->dx; made.wheel.dy = e->dy; break;
    case TEXT: case COMPOSING:
        made.text.type = e->kind == TEXT ? E_TEXT : E_EDITING; made.text.text = text; made.text.start = made.text.length = -1;
        x->typing = true;            // an input method that a script plays has the keys whenever it wants
        break;
    default: return;
    }
    take(&made);
    x->typing = typing;
}
#endif
