#include "gps.h"
#include "gps_aid.h"
#include "standby.h"

#include <math.h>
#include <stddef.h>
#include <string.h>
#include <psptypes.h>
#include <pspusb.h>
#include <pspusbacc.h>
#include <psputility_usbmodules.h>

/* Minimal PSP-290 ABI for SDKs predating pspusbgps.h.
   https://pspdev.github.io/pspsdk/pspusbgps_8h_source.html */
typedef struct UsbPosition {
    ScePspDateTime utc;
    float hdop;
    u8 quality, mode, reserved[2];
    float latitude, longitude, altitude, unused, speed, course;
} UsbPosition;

enum { GPS_PID = 0x283 };
typedef struct UsbSatellites {
    u8 count, reserved[3];
    GpsSatellite records[GPS_MAX_SV];
} UsbSatellites;

_Static_assert(sizeof(UsbPosition) == 48 && offsetof(UsbPosition, latitude) == 24,
               "Unexpected PSP GPS position layout");
_Static_assert(sizeof(UsbSatellites) == 260 && sizeof(GpsSatellite) == 8 &&
               offsetof(GpsSatellite, azimuth) == 2 && offsetof(GpsSatellite, used) == 5,
               "Unexpected PSP GPS satellite layout");

extern int sceUsbGpsOpen(void);
extern int sceUsbGpsGetState(u32 *state);
extern int sceUsbGpsGetData(UsbPosition *position, UsbSatellites *satellites);
extern int sceUsbGpsClose(void);

/* The older LoadUsbModule API requires an explicit accessory module. */
static const int modules[] = {PSP_USB_MODULE_ACC, PSP_USB_MODULE_GPS};
static const char *const drivers[] = {
    PSP_USBBUS_DRIVERNAME, PSP_USBACC_DRIVERNAME, "USBGps_Driver"
};
static unsigned loaded, started;
static int opened, activated;

/* A callback can run while a firmware call is blocked, even across a
   complete sleep/wake cycle. Do not issue the next call on that result. */
static int interrupted(unsigned generation)
{
    return standby_pending() || generation != standby_generation();
}

int gps_stop(void)
{
    unsigned generation = standby_generation();
    int err;
    if (opened) {
        if (interrupted(generation)) return -1;
        gps_aid_close(generation);
        if (interrupted(generation)) return -1;
        err = sceUsbGpsClose();
        if (err < 0 && (unsigned)err != 0x80244002u && (unsigned)err != 0x80244001u)
            return err;
        opened = 0;
    }
    if (activated) {
        if (interrupted(generation)) return -1;
        err = sceUsbDeactivate(GPS_PID);
        if (err < 0) return err;
        activated = 0;
    }
    while (started) {
        if (interrupted(generation)) return -1;
        err = sceUsbStop(drivers[started-1], 0, NULL);
        if (err < 0) return err;
        --started;
    }
    while (loaded) {
        if (interrupted(generation)) return -1;
        err = sceUtilityUnloadUsbModule(modules[loaded-1]);
        if (err < 0) return err;
        --loaded;
    }
    return 0;
}

int gps_start(void)
{
    unsigned generation = standby_generation();
    int err;
    while (loaded < sizeof(modules) / sizeof(modules[0])) {
        if (interrupted(generation)) return -1;
        err = sceUtilityLoadUsbModule(modules[loaded]);
        if (err < 0)
            goto fail;
        ++loaded;
    }
    while (started < sizeof(drivers) / sizeof(drivers[0])) {
        if (interrupted(generation)) return -1;
        err = sceUsbStart(drivers[started], 0, NULL);
        if (err < 0)
            goto fail;
        ++started;
    }
    if (!opened) {
        if (interrupted(generation)) return -1;
        err = sceUsbGpsOpen();
        if (err < 0) goto fail;
        opened = 1;
        gps_aid_open(generation);
    }
    if (activated) return 0;
    if (interrupted(generation)) return -1;
    err = sceUsbActivate(GPS_PID);
    if (err < 0)
        goto fail;
    activated = 1;
    return 0;

fail:
    if (!interrupted(generation)) gps_stop();
    return err;
}

int gps_resume(void)
{
    unsigned generation = standby_generation();
    if (interrupted(generation)) return -1;
    if (activated) {
        int state = sceUsbGetState();
        if (state < 0) return state;
        activated = !!(state & PSP_USB_ACTIVATED);
    }
    return interrupted(generation) ? -1 : gps_start();
}

static int poll_error(GpsReport *r, int err)
{
    /* A hot-plug or a driver still starting up is recoverable. */
    if ((unsigned)err == 0x80244004u) r->state = GPS_ABSENT;
    else if ((unsigned)err == 0x80244005u) r->state = GPS_BUSY;
    else return err;
    return 0;
}

int gps_poll(GpsReport *r)
{
    unsigned generation = standby_generation();
    u32 state = 0;
    UsbPosition pos = {0};
    UsbSatellites sat = {0};
    if (!r) return -1;
    *r = (GpsReport){ .fix.course = -1, .utc = -1, .hdop = NAN, .altitude = NAN };
    if (!opened || !activated || interrupted(generation)) return -1;
    r->aid = gps_aid_status();
    int err = sceUsbGpsGetState(&state);
    if (err < 0)
        return poll_error(r,err);
    r->state = (int)state;
    if (state != GPS_WORKING)
        return 0;
    if (interrupted(generation)) return -1;
    err = sceUsbGpsGetData(&pos, &sat);
    if (err < 0)
        return poll_error(r,err);

    GpsFix *fix = &r->fix;
    fix->satellites = sat.count <= GPS_MAX_SV ? sat.count : GPS_MAX_SV;
    memcpy(r->sv,sat.records,fix->satellites * sizeof(GpsSatellite));
    for (int i = 0; i < fix->satellites; ++i)
        r->used += r->sv[i].used == 1;
    r->quality = pos.quality;
    r->mode = pos.mode;
    if (pos.utc.year && pos.utc.month >= 1 && pos.utc.month <= 12 &&
        pos.utc.day >= 1 && pos.utc.day <= 31 && pos.utc.hour < 24 &&
        pos.utc.minute < 60 && pos.utc.second < 60)
        r->utc = (pos.utc.hour*60 + pos.utc.minute)*60 + pos.utc.second;

    if (interrupted(generation)) return -1;
    if (!pos.quality || !pos.mode) {
        gps_aid_sample(generation,0);
        r->aid=gps_aid_status();
        return 0;
    }
    /* Malformed data must not trigger a restart or change power mode. */
    if (pos.quality < 1 || pos.quality > 2 || pos.mode < 1 || pos.mode > 2 ||
        !isfinite(pos.latitude) || !isfinite(pos.longitude) ||
        fabsf(pos.latitude) > 90 || fabsf(pos.longitude) > 180)
        return 0;

    gps_aid_sample(generation,1);
    r->aid=gps_aid_status();
    fix->lat = pos.latitude;
    fix->lon = pos.longitude;
    r->speed_valid = isfinite(pos.speed) && pos.speed >= 0;
    fix->speed_kmh = r->speed_valid ? pos.speed : 0;
    fix->course = pos.course >= 0 && pos.course < 360 ? pos.course : -1;
    if (pos.mode == 2 && isfinite(pos.altitude)) r->altitude = pos.altitude;
    if (isfinite(pos.hdop) && pos.hdop > 0) r->hdop = pos.hdop;
    return 1;
}
