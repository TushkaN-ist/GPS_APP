#pragma once

#define PSP_THREAD_ATTR_USER 0x80000000u
typedef int SceUID;
typedef unsigned SceSize;
typedef unsigned SceUInt;
typedef int (*SceKernelThreadEntry)(SceSize size, void *data);
typedef struct SceKernelThreadOptParam SceKernelThreadOptParam;

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority,
                             int stackSize, SceUInt attr, SceKernelThreadOptParam *options);
int sceKernelStartThread(SceUID id, SceSize size, void *data);
int sceKernelDeleteThread(SceUID id);
int sceKernelSleepThread(void);
int sceKernelWakeupThread(SceUID id);
int sceKernelWaitThreadEnd(SceUID id, SceUInt *timeout);
int sceKernelDelayThread(SceUInt delay);
