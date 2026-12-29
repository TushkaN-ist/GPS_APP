#ifndef GPS_CATALOG_H
#define GPS_CATALOG_H

#include "map.h"
#include "lang.h"

typedef struct {
    char path[MAP_PATH];
    char title[96];
    Message problem;
    uint32_t houses;
    int regional;
    GeoPoint start;
} MapEntry;

typedef struct {
    MapEntry *entries;
    int count, selected, active;
    int incomplete;
} Catalog;

/* Scan map folders, .gpsmap archives and a standalone ./map.bin if present. */
void catalog_scan(Catalog *c, const char *active_path);
void catalog_move(Catalog *c, int step);
void catalog_free(Catalog *c);

#endif
