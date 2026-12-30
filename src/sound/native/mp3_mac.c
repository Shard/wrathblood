// MP3, read by the Mac's own decoder from a file in memory.
#include "sx.h"
#include <AudioToolbox/AudioToolbox.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *file;
    size_t size;
    AudioFileID opened;
    ExtAudioFileRef reader;
    uint32_t channels;
} mp3;

static OSStatus read_at(void *mine, SInt64 at, UInt32 want, void *to, UInt32 *got) {
    mp3 *m = mine;
    *got = 0;
    if (at < 0 || (uint64_t)at >= m->size) return noErr;
    size_t n = m->size - (size_t)at;
    if (n > want) n = want;
    memcpy(to, m->file + at, n);
    *got = (UInt32)n;
    return noErr;
}

static SInt64 size_of(void *mine) { return (SInt64)((mp3 *)mine)->size; }

void sx_mp3_close(uint64_t h) {
    mp3 *m = (mp3 *)(uintptr_t)h;
    if (!m) return;
    if (m->reader) ExtAudioFileDispose(m->reader);
    if (m->opened) AudioFileClose(m->opened);
    free(m->file);
    free(m);
}

uint64_t sx_mp3_open(const uint8_t *file, size_t n, uint32_t *rate, uint32_t *channels) {
    if (n < 4) return 0;
    mp3 *m = calloc(1, sizeof *m);
    if (!m) return 0;
    m->file = malloc(n);
    if (!m->file) { free(m); return 0; }
    memcpy(m->file, file, n);
    m->size = n;
    AudioStreamBasicDescription is = {0};
    UInt32 size = sizeof is;
    if (AudioFileOpenWithCallbacks(m, read_at, NULL, size_of, NULL, kAudioFileMP3Type, &m->opened) != noErr
        || ExtAudioFileWrapAudioFileID(m->opened, false, &m->reader) != noErr
        || ExtAudioFileGetProperty(m->reader, kExtAudioFileProperty_FileDataFormat, &size, &is) != noErr
        || !(is.mSampleRate >= 1000 && is.mSampleRate <= 192000) || is.mChannelsPerFrame < 1 || is.mChannelsPerFrame > 2) {
        sx_mp3_close((uint64_t)(uintptr_t)m);
        return 0;
    }
    UInt32 c = is.mChannelsPerFrame;
    AudioStreamBasicDescription want = {is.mSampleRate, kAudioFormatLinearPCM, kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked, 2 * c, 1, 2 * c, c, 16, 0};
    if (ExtAudioFileSetProperty(m->reader, kExtAudioFileProperty_ClientDataFormat, sizeof want, &want) != noErr) {
        sx_mp3_close((uint64_t)(uintptr_t)m);
        return 0;
    }
    m->channels = c;
    *rate = (uint32_t)is.mSampleRate;
    *channels = c;
    return (uint64_t)(uintptr_t)m;
}

int64_t sx_mp3_read(uint64_t h, int16_t *to, size_t n) {
    mp3 *m = (mp3 *)(uintptr_t)h;
    if (!m) return -1;
    size_t frames = n / m->channels, done = 0;
    while (done < frames) {
        UInt32 k = (UInt32)(frames - done > 65536 ? 65536 : frames - done);
        AudioBufferList b = {1, {{m->channels, k * m->channels * 2, to + done * m->channels}}};
        if (ExtAudioFileRead(m->reader, &k, &b) != noErr) return done ? (int64_t)done : -1;
        if (!k) break;
        done += k;
    }
    return (int64_t)done;
}

int32_t sx_mp3_rewind(uint64_t h) {
    mp3 *m = (mp3 *)(uintptr_t)h;
    return m && ExtAudioFileSeek(m->reader, 0) == noErr;
}
