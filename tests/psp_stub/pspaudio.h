#pragma once

#define PSP_AUDIO_NEXT_CHANNEL (-1)
#define PSP_AUDIO_VOLUME_MAX 0x8000
#define PSP_AUDIO_FORMAT_MONO 0x10

int sceAudioChReserve(int channel, int samplecount, int format);
int sceAudioOutput(int channel, int volume, void *buf);
int sceAudioGetChannelRestLen(int channel);
int sceAudioChRelease(int channel);
