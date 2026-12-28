#pragma once
#include "psptypes.h"
#define PSP_USBBUS_DRIVERNAME "USBBusDriver"
#define PSP_USB_ACTIVATED 0x200
int sceUsbGetState(void);
int sceUsbStart(const char *driver, int size, void *args);
int sceUsbStop(const char *driver, int size, void *args);
int sceUsbActivate(u32 pid);
int sceUsbDeactivate(u32 pid);
