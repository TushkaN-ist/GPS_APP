#ifndef GPS_SOLAR_H
#define GPS_SOLAR_H

#include <limits.h>
#include "map.h"

#define SOLAR_INVALID INT_MIN

/* Minutes since 2000-01-01 00:00 in the given clock. No libc timezone
   or 32-bit Unix time conversion is involved. */
int solar_minutes(int year,int month,int day,int hour,int minute);

/* 1 at night, 0 in daylight, -1 if unavailable. Longitude is east-positive. */
int solar_night(int utc,GeoPoint position);

/* Minute of each change on the PSP clock, or -1 if it does not happen. */
typedef struct { int rise, set; } SolarEvents;
SolarEvents solar_events(int midnight_utc,GeoPoint position);

#endif
