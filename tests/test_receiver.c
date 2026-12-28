#include "gps.h"
#include "gps_cache.h"
#include "standby.h"
#include <pspusb.h>
#include <pspusbacc.h>
#include <psputility_usbmodules.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Fake the firmware boundary only. The driver itself runs unmodified. */
static const int modules[] = {PSP_USB_MODULE_ACC, PSP_USB_MODULE_GPS};
static const char *drivers[] = {PSP_USBBUS_DRIVERNAME, PSP_USBACC_DRIVERNAME, "USBGps_Driver"};
static int loaded, started, opened, active, fail_at;
static u32 state;
static int state_error, data_error, reads, suspend_in_state, close_error;
static u8 position[48], satellites[260];

/* Firmware and Memory Stick calls share a trace. A sleeping worker must
   issue no subsequent calls, even if a mocked call just suspended it. */
static struct {
    char trace[128];
    unsigned count;
    int set_location, get_location, no_location, location;
    int get_power, set_power, no_power, power_calls;
    u32 mode, interval, last_mode, last_interval;
    int save_result, reset_result, load_age, cache_error;
    int saves, resets, loads, writes;
    char sleep_in;
    GpsSeed initial, saved;
} aid;

static void call(char operation)
{
    assert(!standby_pending() && aid.count+1 < sizeof(aid.trace));
    aid.trace[aid.count++] = operation;
    if (aid.sleep_in == operation) standby_notify(SLEEP_BEGIN);
}

int sceUsbGpsSetInitDataLocation(u32 location)
{
    assert(opened && !active && location == 1);
    call('D');
    return aid.set_location;
}

int sceUsbGpsGetInitDataLocation(u32 *location)
{
    assert(opened && location);
    call('d');
    if (!aid.no_location) *location = aid.location;
    return aid.get_location;
}

int sceUsbGpsSaveInitData(void)
{
    /* A location confirmed at startup may have changed since then. */
    assert(opened && active && aid.location == 1 && !aid.no_location);
    assert(aid.get_location >= 0 && aid.count && aid.trace[aid.count-1] == 'd');
    call('S');
    ++aid.saves;
    return aid.save_result;
}

int sceUsbGpsGetPowerSaveMode(u32 *mode, u32 *interval)
{
    assert(opened && !active && mode && interval);
    call('P');
    if (!aid.no_power) {
        *mode = aid.mode;
        *interval = aid.interval;
    }
    return aid.get_power;
}

int sceUsbGpsSetPowerSaveMode(u32 mode, u32 interval)
{
    assert(opened);
    call('p');
    ++aid.power_calls;
    aid.last_mode = mode;
    aid.last_interval = interval;
    return aid.set_power;
}

int sceUsbGpsResetInitialPosition(float lat, float lon, float altitude, float geoidsep)
{
    assert(opened && active && state == GPS_WORKING);
    assert(lat == aid.initial.lat && lon == aid.initial.lon);
    assert(altitude == aid.initial.altitude && geoidsep == 0);
    call('R');
    ++aid.resets;
    return aid.reset_result;
}

int gps_cache_load(const char *path, uint64_t now, GpsSeed *out)
{
    assert(opened && !active && now && out);
    assert(!strcmp(path,"ms0:/PSP/GPS_VEC/gps_last.bin"));
    call('L');
    ++aid.loads;
    if (!aid.load_age) return 0;
    aid.initial = (GpsSeed){53.125f,49.375f,-12.5f,now-aid.load_age};
    *out = aid.initial;
    return 1;
}

int gps_cache_save(const char *path, const GpsSeed *seed)
{
    assert(opened && seed && seed->utc);
    assert(!strcmp(path,"ms0:/PSP/GPS_VEC/gps_last.bin"));
    call('W');
    ++aid.writes;
    aid.saved = *seed;
    return !aid.cache_error;
}

int sceUtilityLoadUsbModule(int module)
{
    assert(loaded < 2 && module == modules[loaded]);
    if (fail_at == 1+loaded) return -71;
    ++loaded;
    return 0;
}

int sceUtilityUnloadUsbModule(int module)
{
    assert(!started && loaded && modules[loaded-1] == module);
    --loaded;
    return 0;
}

int sceUsbStart(const char *driver, int size, void *args)
{
    assert(loaded == 2 && started < 3 && !strcmp(drivers[started],driver));
    assert(!size && !args);
    if (fail_at == 3+started) return -71;
    ++started;
    return 0;
}

int sceUsbStop(const char *driver, int size, void *args)
{
    assert(!opened && !active && started && !strcmp(drivers[started-1],driver));
    assert(!size && !args);
    --started;
    return 0;
}

int sceUsbGpsOpen(void)
{
    assert(started == 3 && !opened);
    if (fail_at == 6) return -71;
    opened = 1;
    call('O');
    return 0;
}

int sceUsbGpsClose(void)
{
    assert(opened);
    if (close_error) return close_error;
    opened = 0;
    return 0;
}

int sceUsbGetState(void)
{
    assert(started == 3);
    return active ? PSP_USB_ACTIVATED : 0x100;
}

int sceUsbActivate(u32 pid)
{
    assert(pid == 0x283 && opened && !active);
    if (fail_at == 7) return -71;
    call('A');
    active = 1;
    return 0;
}

int sceUsbDeactivate(u32 pid)
{
    assert(pid == 0x283 && active);
    active = 0;
    return 0;
}

int sceUsbGpsGetState(u32 *out)
{
    assert(active && opened);
    *out = state;
    if (suspend_in_state) standby_notify(SLEEP_BEGIN);
    return state_error;
}

struct UsbPosition;
struct UsbSatellites;
int sceUsbGpsGetData(struct UsbPosition *pos, struct UsbSatellites *sat)
{
    assert(active && opened && state == 3);
    ++reads;
    if (data_error) return data_error;
    memcpy(pos,position,sizeof(position));
    memcpy(sat,satellites,sizeof(satellites));
    return 0;
}

static void put_float(int offset, float f)
{
    memcpy(position+offset,&f,sizeof(f));
}

static void test_search(GpsReport *r)
{
    for (state = 0; state < 3; ++state) {
        assert(gps_poll(r) == 0 && (u32)r->state == state);
        assert(!reads && !r->fix.satellites && !r->used);
    }
    assert(gps_poll(r) == 0 && reads == 1 && r->state == 3);
    assert(!r->fix.satellites && !r->used && r->utc == -1);

    /* PSPSDK pspusbgps.h: count, three reserved bytes, 32 eight-byte records.
       Keep the fixtures independent of the driver's C struct definitions. */
    satellites[0] = 32;
    for (int i = 0; i < 32; ++i) {
        u8 *sv = satellites + 4 + 8*i;
        sv[0] = i+1;
        sv[1] = 90-i;
        sv[2] = (u8)(359-i);
        sv[3] = 1;
        sv[4] = i+20;
        sv[5] = i%2;
        sv[6] = sv[7] = 0xff;
    }
    assert(gps_poll(r) == 0 && !r->quality && !r->mode);
    assert(r->fix.satellites == 32 && r->used == 16);
    for (int i = 0; i < 32; ++i) {
        assert(r->sv[i].id == i+1 && r->sv[i].elev == 90-i);
        assert(r->sv[i].azimuth == 359-i && r->sv[i].snr == i+20);
        assert(r->sv[i].used == i%2);
    }
    satellites[0] = 255;
    assert(gps_poll(r) == 0 && r->fix.satellites == 32 && r->used == 16);
    satellites[0] = 3;
    satellites[4+2*8+5] = 255; /* Only a flag of exactly 1 means used. */
    assert(gps_poll(r) == 0 && r->fix.satellites == 3 && r->used == 1);
    assert(!r->sv[3].id && !r->sv[31].used);
}

static void test_fix(GpsReport *r)
{
    const ScePspDateTime utc = {2026,12,25,17,28,33,0};
    memcpy(position,&utc,sizeof(utc));
    put_float(16,1.25f);
    put_float(24,-53.5f);
    put_float(28,49.25f);
    put_float(32,128.5f);
    put_float(40,42.5f);
    put_float(44,359.5f);
    for (int q = 0; q <= 3; ++q) {
        for (int m = 0; m <= 3; ++m) {
            position[20] = q;
            position[21] = m;
            int valid = (q == 1 || q == 2) && (m == 1 || m == 2);
            assert(gps_poll(r) == valid);
            assert(r->fix.satellites == 3 && r->used == 1);
            if (!valid) {
                assert(isnan(r->altitude) && !r->speed_valid && r->fix.course == -1);
                continue;
            }
            assert(r->quality == q && r->mode == m && r->utc == 17*3600+28*60+33);
            assert(r->fix.lat == -53.5 && r->fix.lon == 49.25 && r->hdop == 1.25f);
            assert(m == 2 ? r->altitude == 128.5f : isnan(r->altitude));
            assert(r->speed_valid && r->fix.speed_kmh == 42.5f && r->fix.course == 359.5f);
        }
    }
    position[20] = 1;
    position[21] = 2;
    put_float(24,NAN);
    assert(gps_poll(r) == 0);
    put_float(24,-90.5f);
    assert(gps_poll(r) == 0);
    put_float(24,53.5f);
    put_float(28,181);
    assert(gps_poll(r) == 0);
    put_float(28,49);
    position[8] = 60; /* Invalid minute in an otherwise valid fix. */
    put_float(16,0);
    put_float(32,NAN);
    put_float(40,-1);
    put_float(44,360);
    assert(gps_poll(r) == 1 && r->utc == -1 && isnan(r->altitude) && isnan(r->hdop));
    assert(!r->speed_valid && !r->fix.speed_kmh && r->fix.course == -1);
    put_float(40,0);
    put_float(44,0);
    assert(gps_poll(r) == 1 && r->speed_valid && !r->fix.speed_kmh && !r->fix.course);
}

static void test_disconnect(GpsReport *r)
{
    state = 0;
    assert(gps_poll(r) == 0 && !r->fix.satellites && !r->used && !r->mode);
    state = 3;
    const int errors[] = {(int)0x80244004u, (int)0x80244005u, (int)0x80244010u};
    for (int i = 0; i < 3; ++i) {
        int expected = i < 2 ? 0 : errors[i];
        int waiting = i == 0 ? GPS_ABSENT : GPS_BUSY;
        state_error = errors[i];
        assert(gps_poll(r) == expected && !r->fix.satellites);
        assert(expected || r->state == waiting);
        state_error = 0;
        assert(gps_poll(r) == 1 && r->fix.satellites == 3);
        data_error = errors[i];
        assert(gps_poll(r) == expected && !r->fix.satellites && !r->used && !r->mode);
        assert(expected || r->state == waiting);
        data_error = 0;
    }
}

static void test_sleep(GpsReport *r)
{
    int calls=reads;
    state=GPS_WORKING;
    suspend_in_state=1;
    assert(gps_poll(r)<0 && reads==calls && standby_pending());
    suspend_in_state=0;
    assert(gps_stop()<0 && active && opened && gps_resume()<0);
    standby_notify(WAKE_BEGIN);
    assert(!standby_ready(100));
    standby_finish(standby_ready(1500100));
    assert(!standby_pending() && gps_resume()==0 && active && opened);
    assert(gps_poll(r)==1);
    active=0; /* Firmware dropped only USB activation, not the GPS session. */
    assert(gps_resume()==0 && active && opened && gps_poll(r)==1);
    close_error=-42;
    assert(gps_stop()==-42 && opened && active && started==3 && loaded==2);
    close_error=0;
}

static void new_session(void)
{
    assert(!loaded && !started && !opened && !active && !standby_pending());
    memset(&aid,0,sizeof(aid));
    aid.location = 1;
    aid.mode = 2;
    aid.interval = 120;
    state = GPS_WORKING;
    const ScePspDateTime utc = {2026,12,25,17,28,33,0};
    memcpy(position,&utc,sizeof(utc));
    position[20] = 1;
    position[21] = 2;
    put_float(24,-53.5f);
    put_float(28,49.25f);
    put_float(32,128.5f);
}

static void test_assistance(void)
{
    GpsReport r;
    unsigned generation = standby_generation();
    new_session();
    aid.load_age = 60;
    assert(!gps_start() && !gps_start());
    /* Open, set and verify Memory Stick, read and change power mode,
       load the position, then activate USB. */
    assert(!strcmp(aid.trace,"ODdPpLA"));
    assert(aid.power_calls == 1 && !aid.last_mode && aid.last_interval == 120);
    state = GPS_BUSY;
    assert(!gps_poll(&r) && !aid.resets);
    assert(r.aid.storage == GPS_MS_READY && r.aid.power == GPS_POWER_FULL);
    assert(r.aid.seed == GPS_SEED_READY && r.aid.position == GPS_POS_NONE);
    state = GPS_WORKING;
    position[21] = 3; /* A malformed fix is not a request to restart. */
    assert(!gps_poll(&r) && !aid.resets && aid.power_calls == 1);
    position[21] = 0;
    position[20] = 0;
    assert(!gps_poll(&r) && r.aid.seed == GPS_SEED_SENT && aid.resets == 1);
    assert(!gps_poll(&r) && aid.resets == 1);
    gps_confirm(&r,8,generation);
    assert(!aid.writes && !aid.saves);

    position[20] = 1;
    position[21] = 2;
    assert(gps_poll(&r) == 1 && r.aid.power == GPS_POWER_RESTORED);
    assert(aid.power_calls == 2 && aid.last_mode == 2 && aid.last_interval == 120);
    assert(gps_poll(&r) == 1 && aid.power_calls == 2);
    GpsReport bad = r;
    bad.fix.lat = bad.fix.lon = 0;
    gps_confirm(&bad,9,generation);
    bad.fix.lat = NAN;
    gps_confirm(&bad,9,generation);
    assert(!aid.writes && !aid.saves);

    /* A confirmed fix may be old enough for positioning before the
       firmware has collected enough data to save its own file. */
    aid.save_result = (int)0x802440ffu;
    gps_confirm(&r,10,generation);
    assert(aid.writes == 1 && aid.saves == 1);
    assert(aid.saved.lat == -53.5f && aid.saved.lon == 49.25f && aid.saved.altitude == 128.5f);
    assert(gps_poll(&r) == 1 && r.aid.position == GPS_POS_SAVED);
    assert(r.aid.storage == GPS_MS_WAIT && r.aid.storage_error == aid.save_result);
    aid.save_result = 0;
    gps_confirm(&r,39,generation);
    assert(aid.saves == 1 && aid.writes == 1);
    gps_confirm(&r,40,generation);
    assert(aid.saves == 2 && aid.writes == 1);
    assert(gps_poll(&r) == 1 && r.aid.storage == GPS_MS_SAVED && !r.aid.storage_error);

    position[21] = 1;
    assert(gps_poll(&r) == 1 && isnan(r.altitude));
    gps_confirm(&r,69,generation);
    assert(aid.writes == 1);
    gps_confirm(&r,70,generation);
    assert(aid.writes == 2 && !aid.saved.altitude);
    gps_confirm(&r,339,generation);
    assert(aid.saves == 2);
    gps_confirm(&r,340,generation);
    assert(aid.saves == 3);
    position[20] = 0;
    assert(!gps_poll(&r) && r.aid.power == GPS_POWER_FULL);
    assert(aid.power_calls == 3 && !aid.last_mode && aid.resets == 1 && aid.loads == 1);
    assert(!gps_stop());
}

static void test_seed(void)
{
    GpsReport r;
    new_session();
    aid.load_age = 10;
    assert(!gps_start());
    assert(gps_poll(&r) == 1 && r.aid.seed == GPS_SEED_SKIPPED);
    position[20] = 0;
    assert(!gps_poll(&r) && !aid.resets);
    assert(!gps_resume() && !gps_poll(&r) && !aid.resets && aid.loads == 1);
    assert(!gps_stop());

    /* Wall clock can change or the first working reply arrive much
       later than cache load. Recheck freshness at the actual reset. */
    const int ages[] = {90000,-600,10};
    for (int i = 0; i < 3; ++i) {
        new_session();
        aid.load_age = ages[i];
        aid.reset_result = -75;
        assert(!gps_start());
        position[20] = 0;
        assert(!gps_poll(&r) && !gps_poll(&r));
        assert(r.aid.seed == (i == 2 ? GPS_SEED_FAILED : GPS_SEED_SKIPPED));
        assert(aid.resets == (i == 2));
        position[20] = 1;
        assert(gps_poll(&r) == 1 && !gps_stop());
    }
}

static void test_no_flash(void)
{
    GpsReport r;
    for (int late = 0; late <= 1; ++late) {
        for (int kind = 0; kind < 4; ++kind) {
            new_session();
            if (late) assert(!gps_start());
            if (kind == 0) aid.location = 0; /* flash1 */
            if (kind == 1) aid.no_location = 1; /* success without output */
            if (kind == 2) aid.get_location = -81;
            if (kind == 3) aid.location = 9;
            if (!late) assert(!gps_start());
            assert(gps_poll(&r) == 1);
            gps_confirm(&r,1,standby_generation());
            gps_confirm(&r,400,standby_generation());
            assert(gps_poll(&r) == 1 && r.aid.storage == GPS_MS_UNAVAILABLE);
            assert(r.aid.storage_error == aid.get_location);
            assert(!aid.saves && aid.writes == 2); /* App file has its own ms0: path. */
            assert(!gps_stop());
        }
    }
}

static void test_optional_failures(void)
{
    GpsReport r;
    for (int noop = 0; noop <= 1; ++noop) {
        new_session();
        aid.set_location = -90;
        aid.get_power = noop ? 0 : -91;
        aid.no_power = noop;
        aid.cache_error = 1;
        assert(!gps_start() && gps_poll(&r) == 1);
        assert(!aid.power_calls && r.aid.power == GPS_POWER_UNKNOWN);
        assert(r.aid.storage == GPS_MS_UNAVAILABLE && r.aid.storage_error == -90);
        gps_confirm(&r,1,standby_generation());
        assert(gps_poll(&r) == 1 && r.aid.position == GPS_POS_ERROR && !aid.saves);
        aid.cache_error = 0;
        gps_confirm(&r,61,standby_generation());
        assert(gps_poll(&r) == 1 && r.aid.position == GPS_POS_SAVED);
        assert(!gps_stop());
    }

    new_session();
    aid.set_power = -92;
    aid.save_result = -93;
    assert(!gps_start() && gps_poll(&r) == 1 && r.aid.power == GPS_POWER_DEFAULT);
    gps_confirm(&r,1,standby_generation());
    assert(gps_poll(&r) == 1 && r.aid.storage == GPS_MS_ERROR && r.aid.storage_error == -93);
    assert(!gps_stop());

    new_session();
    assert(!gps_start());
    aid.set_power = -94; /* Firmware disallows a mode change while running. */
    assert(gps_poll(&r) == 1 && aid.power_calls == 2 && aid.last_mode == aid.mode);
    assert(r.aid.power == GPS_POWER_FULL);
    position[20] = 0;
    assert(!gps_poll(&r));
    position[20] = 1;
    assert(gps_poll(&r) == 1 && aid.power_calls == 2 && !gps_stop());
}

static void wake(void)
{
    standby_notify(WAKE_COMPLETE);
    assert(!standby_ready(100));
    standby_finish(standby_ready(500100));
    assert(!standby_pending());
}

static void test_assistance_sleep(void)
{
    GpsReport r;
    new_session();
    aid.sleep_in = 'D';
    assert(gps_start() < 0 && standby_pending() && !active);
    assert(!strcmp(aid.trace,"OD"));
    wake();
    assert(!gps_stop());

    /* A sleep callback can interrupt a cache write or the verification
       immediately before SaveInitData. No second call may follow it. */
    const char calls[] = {'W','d'};
    for (int i = 0; i < 2; ++i) {
        new_session();
        unsigned generation = standby_generation();
        assert(!gps_start() && gps_poll(&r) == 1);
        aid.sleep_in = calls[i];
        gps_confirm(&r,1,generation);
        assert(standby_pending() && !aid.saves && aid.writes == 1);
        unsigned count = aid.count;
        gps_confirm(&r,400,generation);
        assert(gps_stop() < 0 && aid.count == count);
        wake();
        aid.sleep_in = 0;
        gps_confirm(&r,400,generation); /* Late confirmation from before sleep. */
        assert(aid.count == count);
        assert(!gps_resume() && gps_poll(&r) == 1);
        gps_confirm(&r,400,standby_generation());
        assert(aid.saves == 1 && aid.writes == 2 && !gps_stop());
    }
}

int main(void)
{
    GpsReport r = {0};
    for (fail_at = 1; fail_at <= 7; ++fail_at) {
        assert(gps_start() == -71);
        assert(!loaded && !started && !opened && !active);
    }
    fail_at = 0;
    assert(gps_start() == 0 && gps_start() == 0);
    test_search(&r);
    test_fix(&r);
    test_disconnect(&r);
    test_sleep(&r);
    gps_stop();
    gps_stop();
    assert(gps_poll(&r) < 0);
    assert(gps_start() == 0 && gps_poll(&r) == 1);
    gps_stop();
    assert(!loaded && !started && !opened && !active);
    test_assistance();
    test_seed();
    test_no_flash();
    test_optional_failures();
    test_assistance_sleep();
    assert(!loaded && !started && !opened && !active);
    puts("PSP-290 receiver tests passed.");
    return 0;
}
