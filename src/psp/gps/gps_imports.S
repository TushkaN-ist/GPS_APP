/* User-mode weak imports. The USB GPS module is loaded after app startup.
   IDs: https://pspdev.github.io/psplibdoc/modules/usbgps.prx_sceUsbGps.html */
#include <pspimport.s>

IMPORT_START "sceUsbGps", 0x40090000
IMPORT_FUNC "sceUsbGps", 0x9F267D34, sceUsbGpsOpen
IMPORT_FUNC "sceUsbGps", 0x7C16AC3A, sceUsbGpsGetState
IMPORT_FUNC "sceUsbGps", 0x934EC2B2, sceUsbGpsGetData
IMPORT_FUNC "sceUsbGps", 0x6EED4811, sceUsbGpsClose
IMPORT_FUNC "sceUsbGps", 0x268F95CA, sceUsbGpsSetInitDataLocation
IMPORT_FUNC "sceUsbGps", 0x54D26AA4, sceUsbGpsGetInitDataLocation
IMPORT_FUNC "sceUsbGps", 0x69E4AAA8, sceUsbGpsSaveInitData
IMPORT_FUNC "sceUsbGps", 0x63D1F89D, sceUsbGpsResetInitialPosition
IMPORT_FUNC "sceUsbGps", 0x31F95CDE, sceUsbGpsGetPowerSaveMode
IMPORT_FUNC "sceUsbGps", 0x9D8F99E8, sceUsbGpsSetPowerSaveMode
