#ifndef APP_GPS_SKY_H
#define APP_GPS_SKY_H

#include "gps.h"

/* Bit i is the original receiver slot, not the satellite ID. During
   acquisition a list of signal levels can precede usable directions.
   Omit likely placeholders only on the plot, never change the report. */
static inline uint32_t gps_sky_mask(const GpsReport *r, int fixed)
{
    uint32_t visible = 0, north = 0;
    int first = -1, varied = 0;
    for (int i = 0; i < r->fix.satellites && i < GPS_MAX_SV; ++i) {
        const GpsSatellite *s = &r->sv[i];
        if (s->azimuth > 360 || s->elev > 90) continue;
        if (!fixed && !s->azimuth && !s->elev) continue;
        uint32_t bit = UINT32_C(1) << i;
        visible |= bit;
        int az = s->azimuth == 360 ? 0 : s->azimuth;
        if (!az) north |= bit;
        if (first < 0) first = az;
        else if (first != az) varied = 1;
    }
    if (!fixed) {
        /* A lone satellite due north is valid. Multiple entries sharing
           a default bearing would draw a misleading line of markers. */
        if (!varied && (visible & (visible-1))) return 0;
        if (north & (north-1)) visible &= ~north;
    }
    return visible;
}

#endif
