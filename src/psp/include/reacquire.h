#ifndef APP_REACQUIRE_H
#define APP_REACQUIRE_H

#include "gps.h"
#include "map.h"

typedef struct {
    Point p;
    int16_t speed; /* cm/s, -1 if unavailable */
    uint8_t gps_dt, local_dt;
} ReacquireSample;

typedef struct {
    int count, stable, good;
    Point last;
    unsigned mode, seconds;
    int utc;
    ReacquireSample sample[11]; /* Up to ten seconds at the 1 Hz poll rate. */
} Reacquire;

/* Feed only fresh, rejected in-map fixes. Reset to zero on interruptions.
   Return 1 only for consistent movement. Stable is for manual confirmation
   of a stationary cluster and never grants automatic acceptance. */
int reacquire_update(Reacquire *r, unsigned mode, Point candidate,
                     const GpsReport *report, unsigned seconds);

/* Motion alone is insufficient for accelerated acceptance. The caller
   must also check that the last four points advance on the same route. */
int reacquire_moving(const Reacquire *r);

#endif
