#pragma once
#include <pspthreadman.h>
enum { PSP_O_RDONLY=1, PSP_O_WRONLY=2, PSP_O_CREAT=0x200, PSP_O_TRUNC=0x400 };
SceUID sceIoOpen(const char *file,int flags,int mode);
int sceIoRead(SceUID fd,void *data,SceSize size);
int sceIoWrite(SceUID fd,const void *data,SceSize size);
int sceIoClose(SceUID fd);
