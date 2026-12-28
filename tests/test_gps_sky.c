#include "gps_sky.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    GpsReport r = {.state=GPS_WORKING};
    assert(!gps_sky_mask(&r,0));
    r.fix.satellites = 5;
    for (int i = 0; i < 5; ++i) {
        r.sv[i].id = 20+i;
        r.sv[i].snr = 30+i;
    }
    assert(!gps_sky_mask(&r,0)); /* Signals, but no angles yet. */
    for (int i = 0; i < 5; ++i) r.sv[i].elev = 10+i*15;
    r.sv[2].azimuth = 360;
    assert(!gps_sky_mask(&r,0));
    r.sv[4].azimuth = 78;
    GpsReport original;
    memcpy(&original,&r,sizeof(r));
    assert(gps_sky_mask(&r,0) == 0x10); /* First available direction. */
    assert(!memcmp(&r,&original,sizeof(r)));
    assert(gps_sky_mask(&r,1) == 0x1f);

    for (int i = 0; i < 5; ++i) r.sv[i].azimuth = 180;
    assert(!gps_sky_mask(&r,0));
    assert(gps_sky_mask(&r,1) == 0x1f);
    r.sv[0].azimuth = 0;
    r.sv[1].azimuth = 55;
    r.sv[2].azimuth = 55;
    r.sv[3].azimuth = 361;
    r.sv[4].elev = 91;
    assert(gps_sky_mask(&r,0) == 7); /* North and two genuine nearby bearings. */
    assert(gps_sky_mask(&r,1) == 7);
    r.fix.satellites = 1;
    assert(gps_sky_mask(&r,0) == 1);
    r.sv[0].elev = 0;
    assert(!gps_sky_mask(&r,0));
    assert(gps_sky_mask(&r,1) == 1);
    r.sv[0].azimuth = 91;
    assert(gps_sky_mask(&r,0) == 1); /* Valid horizon. */

    r = (GpsReport){.fix.satellites=GPS_MAX_SV};
    r.sv[31] = (GpsSatellite){.id=2,.azimuth=360,.elev=90};
    assert(gps_sky_mask(&r,0) == UINT32_C(0x80000000));
    puts("GPS sky plot tests passed.");
    return 0;
}
