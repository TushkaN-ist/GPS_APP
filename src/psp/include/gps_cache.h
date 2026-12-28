#ifndef APP_GPS_CACHE_H
#define APP_GPS_CACHE_H

#include <stdint.h>

typedef struct {
    float lat, lon, altitude; /* Decimal degrees, metres. */
    uint64_t utc;             /* Unix seconds, supplied by the GPS worker. */
} GpsSeed;

/* Call serially from the worker. The path and its .tmp / .bak companions
   are reserved for this cache. A failed load clears out. */
int gps_cache_load(const char *path, uint64_t now, GpsSeed *out);
int gps_cache_save(const char *path, const GpsSeed *seed);

#endif
