#pragma once
#define PSP_USB_MODULE_ACC 2
#define PSP_USB_MODULE_GPS 5
int sceUtilityLoadUsbModule(int module);
int sceUtilityUnloadUsbModule(int module);
