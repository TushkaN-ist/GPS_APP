#ifndef GPS_VOICE_H
#define GPS_VOICE_H

#include "maneuver.h"

/* Validate the header and file length without touching the active player. */
int voice_probe(const char *path);
int voice_open(const char *path);
void voice_close(void);
void voice_cancel(void);
/* Call once per frame, even between GPS fixes. Returns demo speed in m/s.
   Consumes navigation notices and uses the maneuver shown on screen. */
float voice_update(Nav *nav, Maneuver next, int demo_paused);

#endif
