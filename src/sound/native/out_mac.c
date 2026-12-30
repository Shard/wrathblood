// The speaker of a Mac: the output unit of Core Audio, on the device that the system uses or on a chosen one.
// Core Audio's own thread calls `render` and gets what lies in the ring. It copies and counts, and nothing
// else: no lock, no memory, no call into the system.
#include "sx.h"
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    sx_ring ring;
    AudioUnit unit;
    AudioObjectID device;
    int follows, rehearsal;
    pthread_t player;
    _Atomic int stop;
    uint32_t block, latency;
    // Never freed, four bytes for each device that was ever opened: the system may still be on its way to it
    // with news when the rest is gone.
    _Atomic uint32_t *lost;
    _Atomic uint64_t cycles, late, played;
} speaker;

static OSStatus render(void *mine, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *when, UInt32 bus, UInt32 frames, AudioBufferList *to) {
    (void)flags;
    (void)when;
    (void)bus;
    speaker *s = mine;
    if (to->mNumberBuffers < 1 || !to->mBuffers[0].mData) return noErr;
    float *out = to->mBuffers[0].mData;
    uint32_t room = to->mBuffers[0].mDataByteSize / (2 * sizeof(float));
    if (frames > room) frames = room;
    uint32_t got = sx_ring_pull(&s->ring, out, frames);
    if (got < frames) memset(out + got * 2, 0, (frames - got) * 2 * sizeof(float));
    uint64_t before = atomic_fetch_add_explicit(&s->played, got, memory_order_relaxed);
    // Before the first sample nobody is late.
    if (got < frames && before + got > 0) atomic_fetch_add_explicit(&s->late, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&s->cycles, 1, memory_order_relaxed);
    return noErr;
}

// Plays Core Audio in a rehearsal: comes for samples as often as the device would, and throws them away.
static void *pretend(void *mine) {
    speaker *s = mine;
    float to[4096 * 2];
    mach_timebase_info_data_t t;
    mach_timebase_info(&t);
    uint32_t frames = s->block < 4096 ? s->block : 4096;
    uint64_t period = (uint64_t)frames * 1000000000u / SX_RATE * t.denom / t.numer;
    sx_hurry(period * t.numer / t.denom);
    for (uint64_t next = mach_absolute_time(); !atomic_load(&s->stop); next += period) {
        mach_wait_until(next);
        AudioBufferList list = {1, {{2, frames * 2 * sizeof(float), to}}};
        render(s, NULL, NULL, 0, frames, &list);
    }
    return NULL;
}

static AudioObjectPropertyAddress address(AudioObjectPropertySelector what, AudioObjectPropertyScope scope) {
    return (AudioObjectPropertyAddress){what, scope, kAudioObjectPropertyElementMain};
}

static int get(AudioObjectID of, AudioObjectPropertySelector what, AudioObjectPropertyScope scope, void *to, UInt32 size) {
    AudioObjectPropertyAddress a = address(what, scope);
    UInt32 n = size;
    return AudioObjectGetPropertyData(of, &a, 0, NULL, &n, to) == noErr && n == size;
}

// Another device is the system's, ours is gone, or it runs at another rate.
static OSStatus changed(AudioObjectID of, UInt32 n, const AudioObjectPropertyAddress *a, void *mine) {
    (void)of;
    (void)n;
    (void)a;
    atomic_store((_Atomic uint32_t *)mine, 1);
    return noErr;
}

static void listen(speaker *s, int on) {
    AudioObjectPropertyAddress a = address(kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal);
    AudioObjectPropertyAddress b = address(kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal);
    AudioObjectPropertyAddress c = address(kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal);
    if (on) {
        if (s->follows) AudioObjectAddPropertyListener(kAudioObjectSystemObject, &a, changed, s->lost);
        AudioObjectAddPropertyListener(s->device, &b, changed, s->lost);
        AudioObjectAddPropertyListener(s->device, &c, changed, s->lost);
    } else {
        if (s->follows) AudioObjectRemovePropertyListener(kAudioObjectSystemObject, &a, changed, s->lost);
        AudioObjectRemovePropertyListener(s->device, &b, changed, s->lost);
        AudioObjectRemovePropertyListener(s->device, &c, changed, s->lost);
    }
}

// The devices that give sound out, in the system's order.
static uint32_t outputs(AudioObjectID *to, uint32_t cap) {
    AudioObjectPropertyAddress a = address(kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size) != noErr || !size) return 0;
    AudioObjectID *all = malloc(size);
    if (!all) return 0;
    uint32_t n = 0;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, all) == noErr) {
        for (UInt32 i = 0; i < size / sizeof *all && n < cap; i++) {
            AudioObjectPropertyAddress b = address(kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput);
            UInt32 streams = 0;
            if (AudioObjectGetPropertyDataSize(all[i], &b, 0, NULL, &streams) == noErr && streams) to[n++] = all[i];
        }
    }
    free(all);
    return n;
}

uint32_t sx_devices(void) {
    AudioObjectID all[64];
    return outputs(all, 64);
}

uint64_t sx_device_name(uint32_t i, uint8_t *to, size_t cap) {
    AudioObjectID all[64];
    if (i >= outputs(all, 64) || !cap) return 0;
    CFStringRef name = NULL;
    if (!get(all[i], kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, &name, sizeof name) || !name) return 0;
    CFIndex used = 0;
    CFStringGetBytes(name, CFRangeMake(0, CFStringGetLength(name)), kCFStringEncodingUTF8, '?', false, to, (CFIndex)cap, &used);
    CFRelease(name);
    return (uint64_t)used;
}

static uint64_t refuse(speaker *s, const char *what, uint8_t *why, size_t cap, uint64_t *len) {
    size_t n = strlen(what);
    if (n > cap) n = cap;
    memcpy(why, what, n);
    *len = n;
    if (s->unit) {
        AudioUnitUninitialize(s->unit);
        AudioComponentInstanceDispose(s->unit);
    }
    free(s);
    return 0;
}

uint64_t sx_open(uint32_t device, int32_t rehearsal, uint8_t *why, size_t cap, uint64_t *len) {
    speaker *s = NULL;
    if (posix_memalign((void **)&s, 128, sizeof *s)) return 0;
    memset(s, 0, sizeof *s);
    if (!(s->lost = calloc(1, sizeof *s->lost))) return refuse(s, "there is no memory", why, cap, len);
    s->rehearsal = rehearsal;
    AudioObjectID all[64];
    uint32_t n = device ? outputs(all, 64) : 0;
    // A chosen device that isn't there any more: the system's own instead.
    s->follows = !(device && device <= n);
    if (!s->follows) s->device = all[device - 1];
    else if (!get(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, &s->device, sizeof s->device)) s->device = kAudioObjectUnknown;
    if (s->device == kAudioObjectUnknown) return refuse(s, "there is no speaker", why, cap, len);

    AudioComponentDescription want = {kAudioUnitType_Output, kAudioUnitSubType_HALOutput, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent unit = AudioComponentFindNext(NULL, &want);
    if (!unit || AudioComponentInstanceNew(unit, &s->unit) != noErr) return refuse(s, "the system has no output unit", why, cap, len);
    if (AudioUnitSetProperty(s->unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &s->device, sizeof s->device) != noErr)
        return refuse(s, "the speaker can't be used", why, cap, len);
    // So few frames at once, if it can. This is only for us, not for other programs.
    AudioValueRange range = {0, 0};
    UInt32 frames = 256;
    if (get(s->device, kAudioDevicePropertyBufferFrameSizeRange, kAudioObjectPropertyScopeGlobal, &range, sizeof range)) {
        if (frames < range.mMinimum) frames = (UInt32)range.mMinimum;
        if (frames > range.mMaximum) frames = (UInt32)range.mMaximum;
    }
    AudioObjectPropertyAddress a = address(kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal);
    AudioObjectSetPropertyData(s->device, &a, 0, NULL, sizeof frames, &frames);
    get(s->device, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, &frames, sizeof frames);
    // We always hand over 48,000 a second. The unit converts if the device wants something else.
    AudioStreamBasicDescription f = {SX_RATE, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked, 8, 1, 8, 2, 32, 0};
    UInt32 most = 4096;
    AURenderCallbackStruct call = {render, s};
    if (AudioUnitSetProperty(s->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f) != noErr
        || AudioUnitSetProperty(s->unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &most, sizeof most) != noErr
        || AudioUnitSetProperty(s->unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &call, sizeof call) != noErr
        || AudioUnitInitialize(s->unit) != noErr)
        return refuse(s, "the speaker doesn't take our samples", why, cap, len);
    UInt32 late = 0, safety = 0;
    get(s->device, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput, &late, sizeof late);
    get(s->device, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput, &safety, sizeof safety);
    Float64 rate = 0;
    if (!get(s->device, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, &rate, sizeof rate)) rate = SX_RATE;
    // A headset that runs at 16,000 a second wants three times as many of ours at once.
    s->block = sx_ours(frames, rate);
    s->latency = sx_ours(late + safety + frames, rate);
    listen(s, 1);
    int bad = rehearsal ? pthread_create(&s->player, NULL, pretend, s) != 0 : AudioOutputUnitStart(s->unit) != noErr;
    if (bad) {
        listen(s, 0);
        return refuse(s, "the speaker doesn't start", why, cap, len);
    }
    *len = 0;
    return (uint64_t)(uintptr_t)s;
}

void sx_close(uint64_t h) {
    speaker *s = (speaker *)(uintptr_t)h;
    if (!s) return;
    listen(s, 0);
    // After this the system's thread doesn't come any more.
    if (s->rehearsal) {
        atomic_store(&s->stop, 1);
        pthread_join(s->player, NULL);
    } else AudioOutputUnitStop(s->unit);
    AudioUnitUninitialize(s->unit);
    AudioComponentInstanceDispose(s->unit);
    free(s);
}

uint32_t sx_push(uint64_t h, const float *samples, size_t n) {
    speaker *s = (speaker *)(uintptr_t)h;
    return s ? sx_ring_push(&s->ring, samples, (uint32_t)(n / 2)) : 0;
}

void sx_look(uint64_t h, sx_speaker *to) {
    speaker *s = (speaker *)(uintptr_t)h;
    if (!s) { memset(to, 0, sizeof *to); to->lost = 1; return; }
    to->cycles = atomic_load(&s->cycles);
    to->late = atomic_load(&s->late);
    to->played = atomic_load(&s->played);
    to->filled = sx_ring_filled(&s->ring);
    to->block = s->block;
    to->latency = s->latency;
    to->lost = atomic_load(s->lost);
}

int32_t sx_hurry(uint64_t period) {
    thread_port_t me = pthread_mach_thread_np(pthread_self());
    if (!period) {
        thread_standard_policy_data_t plain = {0};
        return thread_policy_set(me, THREAD_STANDARD_POLICY, (thread_policy_t)&plain, THREAD_STANDARD_POLICY_COUNT) == KERN_SUCCESS;
    }
    mach_timebase_info_data_t t;
    mach_timebase_info(&t);
    uint32_t ticks = (uint32_t)(period * t.denom / t.numer);
    // A tenth of the time is ours to use, and we need it within half.
    thread_time_constraint_policy_data_t hurry = {ticks, ticks / 10, ticks / 2, 1};
    return thread_policy_set(me, THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&hurry, THREAD_TIME_CONSTRAINT_POLICY_COUNT) == KERN_SUCCESS;
}
