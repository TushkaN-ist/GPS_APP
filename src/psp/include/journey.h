#ifndef GPS_JOURNEY_H
#define GPS_JOURNEY_H

#include "borders.h"
#include "nav.h"
#include "search.h"

/* A shared routable region owns the trip. Only one local atlas and address
   index need to be open, even if a route crosses many city boundaries. */
typedef struct CityArea CityArea;
enum { MAX_WAYPOINTS=8, MAX_TARGETS=MAX_WAYPOINTS+1 };
typedef struct {
    char path[MAP_PATH];
    GeoPoint point;
    char label[ADDRESS_SIZE];
} Waypoint;

typedef struct {
    Waypoint points[MAX_TARGETS]; /* Last entry is always the final destination. */
    uint32_t length[MAX_TARGETS];
    unsigned mode, winter, options, timetable_version, walk_options;
} WaypointPlan;
typedef struct {
    CityArea *cities;
    int count, active, checked;
    Point last;
    Map detail;
    WaypointPlan stops;
    BorderTrip *via; /* Compact itinerary, no transit road caches or open files. */
} Journey;

int journey_project(const Map *source, Point p, const Map *target, Point *out);
int journey_available(const Nav *n, const Map *target);
/* Pass the current receiver clock (seconds) for a live GPS origin,
   or NULL to retain ordinary route planning. */
const char *journey_plan(Journey *j, Nav *n, Picker *picker, const Catalog *catalog,
                         const Map *target, Point goal, const char *label,const unsigned *gps_now);
/* Check the remaining legs before replacing an active route. NULL means success. */
const char *journey_stops(Journey *j,Nav *n,Picker *picker,const Catalog *catalog,
                          const Waypoint *points,unsigned count,const unsigned *gps_now);
int journey_goal(const Journey *j,const Nav *n,Waypoint *out);
void journey_index(Journey *j, const Map *region, const Catalog *catalog);
void journey_sync(Journey *j, Nav *n, Picker *picker);
void journey_close(Journey *j);

#endif
