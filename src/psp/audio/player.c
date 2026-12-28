#include "player.h"

#include <pspaudio.h>
#include <pspthreadman.h>
#include <string.h>

enum { BLOCK = 512, RETRIES = 100, POLL_US = 1000 };
/* Firmware audio.prx reports this if the previous block is still playing.
   The older PSPSDK used for this project does not define the error. */
#define AUDIO_OUTPUT_BUSY 0x80260002u
typedef struct {
    const int16_t *samples;
    uint32_t count;
} Clip;

static int channel = -1;
static SceUID worker = -1;
static int16_t pcm[2][BLOCK] __attribute__((aligned(64)));
/* The main thread writes the clips only while idle. Publishing busy
   transfers ownership to the audio thread until it clears busy. */
static Clip clips[2];
static _Atomic int busy, cancel, closing;

/* Blocking output may stay asleep in the driver across a power transition.
   A 512-sample block normally takes ~12 ms. Drop a stalled phrase after
   100 ms and let the next instruction try the channel again. */
static int submit(int16_t *out)
{
    for (unsigned i = 0; i < RETRIES && !cancel; ++i) {
        int result = sceAudioOutput(channel, PSP_AUDIO_VOLUME_MAX, out);
        if (result >= 0) return 1;
        if ((unsigned)result != AUDIO_OUTPUT_BUSY) break;
        sceKernelDelayThread(POLL_US);
    }
    return 0;
}

static void play(void)
{
    /* A cancelled phrase can leave one buffer owned by the driver.
       Keep the other buffer for the next phrase, even across timeouts. */
    static unsigned buffer;
    unsigned part = 0;
    while (part < 2 && !cancel) {
        int16_t *out = pcm[buffer];
        unsigned used = 0;
        /* Join clips within a block and pad only the end of the phrase. */
        while (part < 2 && used < BLOCK) {
            Clip *clip = &clips[part];
            unsigned n = clip->count < BLOCK - used ? clip->count : BLOCK - used;
            if (n) {
                memcpy(out + used, clip->samples, n * sizeof(*out));
                clip->samples += n;
                clip->count -= n;
                used += n;
            }
            if (!clip->count)
                ++part;
        }
        if (!used || cancel)
            break;
        memset(out + used, 0, (BLOCK - used) * sizeof(*out));
        if (!submit(out)) return;
        buffer ^= 1;
    }
    for (unsigned i = 0; i < RETRIES && !cancel; ++i) {
        if (sceAudioGetChannelRestLen(channel) <= 0) break;
        sceKernelDelayThread(POLL_US);
    }
}

static int audio_thread(SceSize size, void *data)
{
    (void)size;
    (void)data;
    while (!closing) {
        if (!busy) {
            sceKernelSleepThread();
            continue;
        }
        play();
        busy = 0;
    }
    return 0;
}

int player_open(void)
{
    if (worker >= 0)
        return !closing;
    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, BLOCK, PSP_AUDIO_FORMAT_MONO);
    if (channel < 0)
        return 0;
    closing = 0;
    worker = sceKernelCreateThread("Voice", audio_thread, 0x18, 0x3000,
                                   PSP_THREAD_ATTR_USER, NULL);
    if (worker >= 0 && sceKernelStartThread(worker, 0, NULL) >= 0)
        return 1;
    if (worker >= 0)
        sceKernelDeleteThread(worker);
    worker = -1;
    sceAudioChRelease(channel);
    channel = -1;
    return 0;
}

int player_say(const int16_t *first, uint32_t first_count,
               const int16_t *second, uint32_t second_count)
{
    if (worker < 0 || closing || busy || !first || !first_count || (!second && second_count))
        return 0;
    cancel = 0;
    clips[0] = (Clip){first, first_count};
    clips[1] = (Clip){second, second_count};
    busy = 1;
    if (sceKernelWakeupThread(worker) < 0) {
        busy = 0;
        return 0;
    }
    return 1;
}

int player_busy(void)
{
    return busy;
}

void player_stop(void)
{
    cancel = 1;
}

int player_close(void)
{
    if (worker < 0)
        return 1;
    player_stop();
    closing = 1;
    sceKernelWakeupThread(worker);
    SceUInt timeout = 250000;
    if (sceKernelWaitThreadEnd(worker, &timeout) < 0)
        return 0; /* Keep the channel and source PCM until the thread exits. */
    sceKernelDeleteThread(worker);
    worker = -1;
    sceAudioChRelease(channel);
    channel = -1;
    busy = 0;
    return 1;
}
