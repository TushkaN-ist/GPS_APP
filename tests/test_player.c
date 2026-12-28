#include "player.h"

#include <pspaudio.h>
#include <pspthreadman.h>
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

/* Run the captured worker synchronously until it returns to idle. */
enum { WORKER = 42, CHANNEL = 2, BLOCK = 512 };
static SceKernelThreadEntry thread;
static jmp_buf idle;
static int reserved, timed_out, cancel_on_delay, stall, retries, fatal;
static int outputs, attempts, drains;
static unsigned waited;
static const int16_t *playing;
static int16_t snapshot[BLOCK];

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority,
                             int stackSize, SceUInt attr, SceKernelThreadOptParam *options)
{
    assert(name && entry && !thread && priority && stackSize && attr && !options);
    thread = entry;
    return WORKER;
}

int sceKernelStartThread(SceUID id, SceSize size, void *data)
{
    assert(id == WORKER && !size && !data);
    return 0;
}

int sceKernelWakeupThread(SceUID id)
{
    assert(id == WORKER);
    return 0;
}

int sceKernelSleepThread(void)
{
    assert(!player_busy());
    longjmp(idle, 1);
}

int sceKernelWaitThreadEnd(SceUID id, SceUInt *timeout)
{
    assert(id == WORKER && timeout && *timeout > 0 && *timeout <= 500000);
    return timed_out ? -1 : thread(0, NULL);
}

int sceKernelDeleteThread(SceUID id)
{
    assert(id == WORKER && !timed_out);
    thread = NULL;
    return 0;
}

int sceKernelDelayThread(SceUInt delay)
{
    assert(delay && (waited += delay) <= 200000);
    if (cancel_on_delay) player_stop(); /* Power callback while waiting. */
    return 0;
}

int sceAudioChReserve(int channel, int count, int format)
{
    assert(!reserved && channel == PSP_AUDIO_NEXT_CHANNEL);
    assert(count == BLOCK && format == PSP_AUDIO_FORMAT_MONO);
    reserved = 1;
    return CHANNEL;
}

int sceAudioChRelease(int channel)
{
    assert(channel == CHANNEL && reserved && !thread);
    reserved = 0;
    playing = NULL;
    return 0;
}

int sceAudioOutput(int channel, int volume, void *buf)
{
    assert(channel == CHANNEL && volume == PSP_AUDIO_VOLUME_MAX && reserved);
    if (playing) {
        assert(playing != buf);
        assert(!memcmp(playing, snapshot, sizeof(snapshot)));
    }
    ++attempts;
    if (fatal) return -1;
    if (retries > 0) {
        --retries;
        return (int)0x80260002u;
    }
    playing = buf;
    memcpy(snapshot, buf, sizeof(snapshot));
    ++outputs;
    return BLOCK;
}

int sceAudioGetChannelRestLen(int channel)
{
    assert(channel == CHANNEL && reserved);
    ++drains;
    if (stall) return BLOCK;
    playing = NULL;
    return 0;
}

static void run(void)
{
    assert(player_busy());
    attempts = outputs = drains = waited = 0;
    if (!setjmp(idle)) {
        thread(0, NULL);
        assert(0);
    }
    assert(!player_busy());
}

int main(void)
{
    int16_t a[BLOCK], b[BLOCK];
    for (int i = 0; i < BLOCK; ++i) {
        a[i] = 123;
        b[i] = 456;
    }
    player_stop(); /* Suspend in the map chooser before audio is open. */
    assert(player_open());
    retries = 2;
    assert(player_say(a, BLOCK, b, 5));
    run();
    assert(outputs == 2 && attempts == 4 && drains == 1);
    assert(snapshot[4] == 456 && snapshot[5] == 0);

    stall = cancel_on_delay = 1;
    assert(player_say(a, BLOCK, NULL, 0));
    run();
    assert(outputs == 1 && drains == 1 && playing && *playing == 123);
    retries = 1000;
    assert(player_say(b, BLOCK, NULL, 0));
    run();
    assert(!outputs && attempts == 1 && !drains && *playing == 123);

    cancel_on_delay = 0;
    assert(player_say(b, BLOCK, NULL, 0));
    run();
    assert(!outputs && attempts > 1 && retries && waited);
    retries = 0;
    assert(player_say(b, BLOCK, NULL, 0));
    run();
    assert(outputs == 1 && drains > 1 && waited && *playing == 456);
    stall = 0;
    fatal = 1;
    assert(player_say(a, BLOCK, NULL, 0));
    run();
    assert(!outputs && attempts == 1 && !waited);
    fatal = 0;
    assert(player_say(a, 2, b, 2));
    run();
    assert(outputs == 1 && snapshot[1] == 123 && snapshot[2] == 456 && snapshot[4] == 0);

    assert(player_say(a, BLOCK, NULL, 0));
    timed_out = 1;
    assert(!player_close() && thread && reserved);
    assert(!player_open() && !player_say(a, BLOCK, NULL, 0));
    timed_out = 0;
    assert(player_close() && !reserved && !thread);
    assert(player_open() && player_close());
    puts("Player: busy, cancellation, stalled drain, retry and bounded shutdown OK.");
    return 0;
}
