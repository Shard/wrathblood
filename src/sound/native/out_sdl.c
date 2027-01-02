// The speaker on Linux, by SDL 3, which plays through PipeWire, PulseAudio or ALSA, whichever is there. Like
// gfx/native/window_sdl.c it loads SDL when a speaker is first wanted, and declares what it uses of it.
//
// SDL's own thread calls `render` and gets what lies in the ring. When the system chooses another device, SDL goes there
// by itself, so only a chosen one can be lost.
#ifndef __APPLE__
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sx.h"

typedef struct { uint32_t format; int channels, rate; } SdlSpec;
#define FLOATS 0x8120u
#define USUAL 0xffffffffu
#define AUDIO 0x10u

#define CALLS(X) \
    X(bool, InitSubSystem, (uint32_t what)) \
    X(bool, SetHint, (const char *name, const char *value)) \
    X(void, SetEventEnabled, (uint32_t type, bool on)) \
    X(void, free, (void *at)) \
    X(uint32_t *, GetAudioPlaybackDevices, (int *count)) \
    X(const char *, GetAudioDeviceName, (uint32_t device)) \
    X(bool, GetAudioDeviceFormat, (uint32_t device, SdlSpec *spec, int *frames)) \
    X(uint32_t, GetAudioStreamDevice, (void *stream)) \
    X(void *, OpenAudioDeviceStream, (uint32_t device, const SdlSpec *spec, void (*call)(void *, void *, int, int), void *mine)) \
    X(bool, ResumeAudioStreamDevice, (void *stream)) \
    X(bool, PutAudioStreamData, (void *stream, const void *data, int bytes)) \
    X(void, DestroyAudioStream, (void *stream)) \
    X(bool, SetCurrentThreadPriority, (int how))

static struct {
#define X(type, name, args) type (*name) args;
    CALLS(X)
#undef X
} sdl;

// One lock for all that start SDL: see gfx/native/window_sdl.c.
__attribute__((weak)) pthread_mutex_t wrathblood_sdl_lock = PTHREAD_MUTEX_INITIALIZER;

// Any thread may ask. NULL, or what is wrong.
static const char *start(void) {
    static bool loaded, ready;
    const char *bad = NULL;
    pthread_mutex_lock(&wrathblood_sdl_lock);
    if (!loaded) {
        void *lib = dlopen("libSDL3.so.0", RTLD_NOW | RTLD_LOCAL);
        loaded = lib != NULL;
#define X(type, name, args) \
        if (lib) { *(void **)&sdl.name = dlsym(lib, "SDL_" #name); loaded &= sdl.name != NULL; }
        CALLS(X)
#undef X
        if (!loaded) bad = "SDL 3 is missing";
        else {
            sdl.SetHint("SDL_NO_SIGNAL_HANDLERS", "1");
            sdl.SetHint("SDL_AUDIO_DEVICE_SAMPLE_FRAMES", "256");
            sdl.SetHint("SDL_AUDIO_DEVICE_STREAM_NAME", "wrathblood");
            sdl.SetHint("SDL_AUDIO_DEVICE_STREAM_ROLE", "game");
        }
    }
    // Tried again each time: the sound server may come later than we do.
    if (loaded && !ready) {
        ready = sdl.InitSubSystem(AUDIO);
        // Nobody fetches these.
        if (ready) for (uint32_t e = 0x1100; e <= 0x1102; e++) sdl.SetEventEnabled(e, false);
        else bad = "there is no speaker";
    }
    pthread_mutex_unlock(&wrathblood_sdl_lock);
    return bad;
}

typedef struct {
    sx_ring ring;
    void *stream;
    uint32_t device;                 // the chosen one, or 0
    uint64_t looked;                 // when it was last seen to be there
    int rehearsal;
    pthread_t player;
    _Atomic int stop;
    uint32_t block, latency, lost;
    _Atomic uint64_t cycles, late, played;
} speaker;

static uint64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

static void pull(speaker *s, float *to, uint32_t frames) {
    uint32_t got = sx_ring_pull(&s->ring, to, frames);
    if (got < frames) memset(to + got * 2, 0, (frames - got) * 2 * sizeof(float));
    uint64_t before = atomic_fetch_add_explicit(&s->played, got, memory_order_relaxed);
    // Before the first sample nobody is late.
    if (got < frames && before + got > 0) atomic_fetch_add_explicit(&s->late, 1, memory_order_relaxed);
}

static void render(void *mine, void *stream, int more, int all) {
    (void)all;
    speaker *s = mine;
    float to[1024 * 2];
    for (uint32_t frames = more > 0 ? (uint32_t)more / sizeof(float) / 2 : 0; frames;) {
        uint32_t n = frames < 1024 ? frames : 1024;
        pull(s, to, n);
        sdl.PutAudioStreamData(stream, to, (int)(n * 2 * sizeof(float)));
        frames -= n;
    }
    atomic_fetch_add_explicit(&s->cycles, 1, memory_order_relaxed);
}

// Plays the device in a rehearsal: comes for samples as often as it would, and throws them away.
static void *pretend(void *mine) {
    speaker *s = mine;
    float to[1024 * 2];
    uint32_t frames = s->block < 1024 ? s->block : 1024;
    uint64_t period = (uint64_t)frames * 1000000000u / SX_RATE;
    for (uint64_t next = now(); !atomic_load(&s->stop); next += period) {
        struct timespec t = { .tv_sec = (time_t)(next / 1000000000u), .tv_nsec = (long)(next % 1000000000u) };
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL);
        pull(s, to, frames);
        atomic_fetch_add_explicit(&s->cycles, 1, memory_order_relaxed);
    }
    return NULL;
}

uint32_t sx_devices(void) {
    int n = 0;
    uint32_t *all = start() ? NULL : sdl.GetAudioPlaybackDevices(&n);
    if (all) sdl.free(all);
    return all && n > 0 ? (uint32_t)n : 0;
}

uint64_t sx_device_name(uint32_t i, uint8_t *to, size_t cap) {
    int n = 0;
    uint32_t *all = start() ? NULL : sdl.GetAudioPlaybackDevices(&n);
    const char *name = all && i < (uint32_t)n ? sdl.GetAudioDeviceName(all[i]) : NULL;
    size_t k = name ? strlen(name) : 0;
    if (k > cap) k = cap;
    if (k) memcpy(to, name, k);
    if (all) sdl.free(all);
    return k;
}

static uint64_t refuse(speaker *s, const char *what, uint8_t *why, size_t cap, uint64_t *len) {
    size_t n = strlen(what);
    if (n > cap) n = cap;
    memcpy(why, what, n);
    *len = n;
    free(s);
    return 0;
}

uint64_t sx_open(uint32_t device, int32_t rehearsal, uint8_t *why, size_t cap, uint64_t *len) {
    const char *bad = start();
    if (bad) return refuse(NULL, bad, why, cap, len);
    int n = 0;
    uint32_t *all = sdl.GetAudioPlaybackDevices(&n), chosen = 0;
    // A chosen device that isn't there any more: the system's own instead.
    if (all && device && device <= (uint32_t)(n > 0 ? n : 0)) chosen = all[device - 1];
    if (all) sdl.free(all);
    if (n < 1) return refuse(NULL, "there is no speaker", why, cap, len);
    speaker *s = NULL;
    if (posix_memalign((void **)&s, 128, sizeof *s)) return refuse(NULL, "there is no memory", why, cap, len);
    memset(s, 0, sizeof *s);
    s->device = chosen;
    s->looked = now();
    s->rehearsal = rehearsal;
    // We always hand over 48,000 a second. SDL converts if the device wants something else.
    SdlSpec ours = { FLOATS, 2, (int)SX_RATE }, its = ours;
    int frames = 256;
    if (!rehearsal) {
        s->stream = sdl.OpenAudioDeviceStream(chosen ? chosen : USUAL, &ours, render, s);
        if (!s->stream) return refuse(s, "the speaker can't be used", why, cap, len);
    }
    sdl.GetAudioDeviceFormat(s->stream ? sdl.GetAudioStreamDevice(s->stream) : chosen ? chosen : USUAL, &its, &frames);
    if (frames < 16 || frames > 8192) frames = 256;
    s->block = sx_ours((uint32_t)frames, its.rate);
    s->latency = s->block * 2;       // SDL doesn't say. The sound server holds about as much as it takes at once
    bool good = rehearsal ? pthread_create(&s->player, NULL, pretend, s) == 0 : sdl.ResumeAudioStreamDevice(s->stream);
    if (!good) {
        if (s->stream) sdl.DestroyAudioStream(s->stream);
        return refuse(s, "the speaker doesn't start", why, cap, len);
    }
    *len = 0;
    return (uint64_t)(uintptr_t)s;
}

void sx_close(uint64_t h) {
    speaker *s = (speaker *)(uintptr_t)h;
    if (!s) return;
    // After this nobody comes for samples any more.
    if (s->rehearsal) {
        atomic_store(&s->stop, 1);
        pthread_join(s->player, NULL);
    } else sdl.DestroyAudioStream(s->stream);
    free(s);
}

uint32_t sx_push(uint64_t h, const float *samples, size_t n) {
    speaker *s = (speaker *)(uintptr_t)h;
    return s ? sx_ring_push(&s->ring, samples, (uint32_t)(n / 2)) : 0;
}

void sx_look(uint64_t h, sx_speaker *to) {
    speaker *s = (speaker *)(uintptr_t)h;
    if (!s) { memset(to, 0, sizeof *to); to->lost = 1; return; }
    // Once a second is enough to see that a chosen device was pulled out.
    uint64_t t = now();
    if (s->device && t - s->looked > 1000000000u) {
        s->looked = t;
        int n = 0;
        uint32_t *all = sdl.GetAudioPlaybackDevices(&n);
        s->lost = 1;
        for (int i = 0; all && i < n; i++) if (all[i] == s->device) s->lost = 0;
        if (all) sdl.free(all);
    }
    to->cycles = atomic_load(&s->cycles);
    to->late = atomic_load(&s->late);
    to->played = atomic_load(&s->played);
    to->filled = sx_ring_filled(&s->ring);
    to->block = s->block;
    to->latency = s->latency;
    to->lost = s->lost;
}

// SDL asks the system's RealtimeKit where a program may not do that by itself.
int32_t sx_hurry(uint64_t period) { return !start() && sdl.SetCurrentThreadPriority(period ? 3 : 1); }
#endif
