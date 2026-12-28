#ifndef GPS_BORDERS_H
#define GPS_BORDERS_H

#include "catalog.h"
#include "route.h"

/* Kept only for the chosen itinerary. Vertex offsets are local to an MCZ2
   profile. An entrance never reuses a vertex number from the previous map. */
typedef struct {
    char area[32];
    uint32_t entry, exit, road_bytes, vertex_begin;
    Point start, finish;
    uint32_t onward_dm;
    uint32_t geometry, points, sailing_dm; /* Zero for road legs. */
    unsigned reverse, seasonal, mode, winter, options;
} BorderLeg;

typedef struct {
    unsigned mode, winter, options, count, current;
    unsigned timetable_version; /* Local itinerary state, never serialized. */
    unsigned walk_options;
    Parking parking;
    uint32_t cost,walk_dm; /* Final walking geometry is loaded on its own map only. */
    char target[32];
    Point goal;
    BorderLeg legs[];
} BorderTrip;

enum { BORDER_OK, BORDER_MISSING, BORDER_INVALID, BORDER_DISCONNECTED,
       BORDER_OFFROAD, BORDER_MEMORY };

/* Look up an atlas from the descriptor (including the shared M5 views). */
int border_area(const Map *m,char id[32]);
int border_path(const char *id,char path[MAP_PATH]);
int border_available(const char *source,const char *target,unsigned mode);
int border_plan(const Map *source,Point origin,const char *target,Point goal,
                const Catalog *catalog,unsigned mode,unsigned parking,BorderTrip **result);
int border_route(const Map *map,const BorderLeg *leg,unsigned mode,Route *out);

#endif
