#include "gps_aid.h"
#include "gps_cache.h"
#include "standby.h"
#include <math.h>
#include <psptypes.h>
#include <time.h>

/* User-mode imports in gps_imports.S. PSPSDK pspusbgps.h specifies
   location 1 (ms0:gps_init_data.bin), power mode 0 (always active). */
extern int sceUsbGpsSetInitDataLocation(u32 location);
extern int sceUsbGpsGetInitDataLocation(u32 *location);
extern int sceUsbGpsSaveInitData(void);
extern int sceUsbGpsResetInitialPosition(float lat,float lon,float altitude,float geoidsep);
extern int sceUsbGpsGetPowerSaveMode(u32 *mode,u32 *interval);
extern int sceUsbGpsSetPowerSaveMode(u32 mode,u32 interval);

#define LAST_FIX "ms0:/PSP/GPS_VEC/gps_last.bin"
enum { MS0=1, FULL_POWER=0, SAVE_PERIOD=300, POSITION_PERIOD=60, RETRY_PERIOD=30 };

typedef struct {
    GpsAssistance status;
    GpsSeed initial, latest;
    u32 original_mode, interval;
    unsigned position_at, storage_at;
    int position_attempted, storage_attempted, searching, can_switch;
    uint64_t saved_time;
} AidSession;
static AidSession session;

static int active(unsigned generation)
{
    return !standby_pending() && generation==standby_generation();
}

static uint64_t wall_time(void)
{
    time_t now=time(NULL);
    return now>0 ? (uint64_t)now : 0;
}

GpsAssistance gps_aid_status(void) { return session.status; }

static int on_stick(void)
{
    /* A no-op emulator stub can return success without writing its output.
       Never fall through to a save in flash1, the driver's default. */
    u32 location=UINT32_MAX;
    int rc=sceUsbGpsGetInitDataLocation(&location);
    if (rc>=0 && location==MS0) return 1;
    session.status.storage=GPS_MS_UNAVAILABLE;
    session.status.storage_error=rc<0 ? rc : 0;
    return 0;
}

void gps_aid_open(unsigned generation)
{
    /* Configure before USB activation. Optional feature failures must
       never prevent an ordinary fix. */
    session=(AidSession){.searching=1,.original_mode=UINT32_MAX};
    if (!active(generation)) return;
    int rc=sceUsbGpsSetInitDataLocation(MS0);
    if (rc<0) {
        session.status.storage=GPS_MS_UNAVAILABLE;
        session.status.storage_error=rc;
    } else if (active(generation) && on_stick()) session.status.storage=GPS_MS_READY;
    if (!active(generation)) return;
    rc=sceUsbGpsGetPowerSaveMode(&session.original_mode,&session.interval);
    int known=rc>=0 && (session.original_mode<=3 || session.original_mode==10);
    if (session.interval<30 || session.interval>600) session.interval=60;
    if (!active(generation)) return;
    if (known) rc=sceUsbGpsSetPowerSaveMode(FULL_POWER,session.interval);
    if (known && (!session.original_mode || rc>=0)) {
        session.status.power=GPS_POWER_FULL;
        session.can_switch=session.original_mode!=FULL_POWER;
    } else if (known) session.status.power=GPS_POWER_DEFAULT;
    if (active(generation) && gps_cache_load(LAST_FIX,wall_time(),&session.initial))
        session.status.seed=GPS_SEED_READY;
}

void gps_aid_sample(unsigned generation,int fixed)
{
    if (!active(generation)) return;
    int searching=!fixed;
    if (session.searching!=searching) {
        session.searching=searching;
        /* Stock firmware can reject changes once running. Do not close
           the device (or keep retrying) just to change its duty cycle. */
        if (session.can_switch) {
            u32 mode=fixed ? session.original_mode : FULL_POWER;
            if (sceUsbGpsSetPowerSaveMode(mode,session.interval)<0) session.can_switch=0;
            else session.status.power=fixed ? GPS_POWER_RESTORED : GPS_POWER_FULL;
        }
    }
    if (session.status.seed!=GPS_SEED_READY || !active(generation)) return;
    session.status.seed=GPS_SEED_SKIPPED;
    if (fixed) return;
    /* ResetInitialPosition restarts acquisition. Only do this once, on
       the first actual search reply, never on a running navigation fix. */
    const GpsSeed *s=&session.initial;
    uint64_t now=wall_time();
    if (now<s->utc || now-s->utc>86400) return;
    int rc=sceUsbGpsResetInitialPosition(s->lat,s->lon,s->altitude,0);
    session.status.seed=rc<0 ? GPS_SEED_FAILED : GPS_SEED_SENT;
}

static void save_position(void)
{
    if (gps_cache_save(LAST_FIX,&session.latest)) {
        session.saved_time=session.latest.utc;
        session.status.position=GPS_POS_SAVED;
    } else session.status.position=GPS_POS_ERROR;
}

void gps_confirm(const GpsReport *r,unsigned seconds,unsigned generation)
{
    if (!active(generation) || r->state!=GPS_WORKING || !r->quality || !r->mode ||
        !isfinite(r->fix.lat) || !isfinite(r->fix.lon) ||
        fabs(r->fix.lat)>90 || fabs(r->fix.lon)>180 ||
        (r->fix.lat==0 && r->fix.lon==0)) return;

    float alt=r->mode==2 && isfinite(r->altitude) && fabsf(r->altitude)<=10000 ? r->altitude : 0;
    session.latest=(GpsSeed){(float)r->fix.lat,(float)r->fix.lon,alt,wall_time()};
    if (!session.position_attempted || seconds-session.position_at>=POSITION_PERIOD) {
        session.position_attempted=1;
        session.position_at=seconds;
        save_position();
    }

    /* The firmware owns ephemerides. Do not fabricate an assistance file
       from a position, or try writing it on every one-second poll. */
    unsigned period=session.status.storage==GPS_MS_SAVED ? SAVE_PERIOD : RETRY_PERIOD;
    if (session.status.storage==GPS_MS_UNAVAILABLE || session.status.storage==GPS_MS_UNKNOWN ||
        (session.storage_attempted && seconds-session.storage_at<period)) return;
    session.storage_attempted=1;
    session.storage_at=seconds;
    if (!active(generation) || !on_stick() || !active(generation)) return;
    int rc=sceUsbGpsSaveInitData();
    session.status.storage_error=rc<0 ? rc : 0;
    session.status.storage=rc>=0 ? GPS_MS_SAVED :
        (u32)rc==0x802440ffu ? GPS_MS_WAIT : GPS_MS_ERROR;
}

void gps_aid_close(unsigned generation)
{
    if (session.latest.utc && session.latest.utc!=session.saved_time && active(generation))
        save_position();
}
