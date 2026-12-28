#ifndef GPS_THEME_H
#define GPS_THEME_H

#include "settings.h"
#include "nav.h"
#include "solar.h"

enum { SUN_NONE, SUN_MAP, SUN_START, SUN_DEMO, SUN_GPS, SUN_LAST_GPS };
typedef struct { int source; GeoPoint point; } ThemeLocation;
typedef struct { int source, night, offset; SolarEvents events; } ThemeInfo;
ThemeLocation theme_location(const Nav *nav,const GeoPoint *preview);

/* Pass -1 if sunlight is unknown. A change also wakes an idle map. */
int theme_update(int mode,int solar_night);
int theme_is_night(void);
uint32_t theme_outside(void);
const uint32_t *theme_palette(const Map *m);

#endif
