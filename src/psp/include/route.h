#ifndef APP_ROUTE_H
#define APP_ROUTE_H

#include "map.h"

enum { ROUTE_BLOCK = 64 };
typedef struct { int left,top,right,bottom; } RouteBounds;

typedef struct {
    uint32_t first,last;
    unsigned type;
    char name[96],to[96],line[48];
    unsigned departure,arrival,wait; /* Seconds from plan-date midnight (wait is a duration). */
    int scheduled; /* 0 estimated, 1 published trip, 2 interval within service hours. */
    const float *scales; /* Physical metres / projected metre between calls. Owned by rides. */
} RailRide;

/* Diagnostic for a direct route retained after a public transport search.
   Zero also covers profiles for which no transit search was requested. */
enum {
    TRANSIT_NONE, TRANSIT_NO_DATA, TRANSIT_ERROR, TRANSIT_NO_LINES,
    TRANSIT_NO_START, TRANSIT_NO_END, TRANSIT_NO_TRANSFER,
    TRANSIT_NOT_SHORTER, TRANSIT_NOT_FASTER
};

/* Node IDs include both endpoints. Distance is in decimetres. */
typedef struct Route {
    uint32_t *ids;
    uint32_t count;
    uint32_t dm;
    Point *points; /* Regional coordinates. City routes use Map.nodes via ids. */
    RouteBounds *bounds; /* Optional index of blocks of consecutive segments. */
    uint32_t cost; /* CH score, for comparing a local path with a ferry alternative. */
    RailRide *rides;
    unsigned ride_count;
    signed char timetable; /* 0 disabled, 1 loaded, -1 requested but unavailable */
    unsigned char transit_status;
    unsigned plan_date; /* YYYYMMDD, Moscow time */
    struct Route *walk; /* Optional owned continuation. Never mix car and foot IDs. */
} Route;

static inline Point route_point(const Map *m,const Route *r,uint32_t i)
{
    if (r->points) return r->points[i];
    const Node *node=&m->nodes[r->ids[i]];
    return (Point){node->x,node->y};
}

/* Automatic pedestrian continuation uses paths only, regardless of transit
   preferences. A missing link at either end must not invent a shortcut. */
enum { WALK_JOIN_METRES=15, WALK_GOAL_METRES=30, CAR_ACCESS_METRES=50 };
enum { PARK_NONE, PARK_UNKNOWN, PARK_UNPAID, PARK_CHARGED, PARK_MISSING, PARK_NOT_FOUND };
enum { PARK_SNAP_METRES=25, PARK_LIMIT=128, PARK_TRIES=12 };
typedef struct { Point point; unsigned status,dist2; } Parking;
typedef struct {
    unsigned count,at,tries,tested[PARK_TRIES];
    Parking choice[PARK_LIMIT];
} ParkingList;

static inline int parking_found(unsigned status)
{
    return status>=PARK_UNKNOWN && status<=PARK_CHARGED;
}

/* PRK1 is optional. Only mapped parking matching the requested fee may be
   returned, including when a map is shared by several city views. */
int parking_near(const Map *m,Point goal,unsigned filter,ParkingList *out);
int parking_next(const Map *m,Point goal,ParkingList *list,Parking *chosen,Route **walk);
int parking_walk(const Map *m,Point drop,Point goal,Route **walk);
int route_park(const Map *m,unsigned start,Point origin,Point goal,Parking *chosen,Route *out);
int route_walk(const Map *m,Point from,Point to,Route *out);
Route *route_continuation(const Map *m,Point from,Point to);

static inline const RailRide *route_ride(const Route *r,uint32_t leg)
{
    for (unsigned i=0;i<r->ride_count;i++)
        if (leg>=r->rides[i].first && leg<r->rides[i].last) return &r->rides[i];
    return NULL;
}

/* A boarding after a walk has an extra point between the road node
   and the first vehicle segment. Same-platform transfers share one point. */
static inline unsigned route_platform(const Route *r,unsigned i)
{
    const RailRide *ride=r->rides+i;
    return ride->first+(!i || r->rides[i-1].last!=ride->first);
}

static inline float route_scale(const Route *r,uint32_t leg)
{
    const RailRide *ride=route_ride(r,leg);
    if (!ride || !ride->scales || ride->scales[leg-ride->first]<=0) return 1;
    return ride->scales[leg-ride->first];
}

/* Pass an empty output and one of CAR, FOOT, BIKE.
   Returns 1 on success, 0 if disconnected, -1 on invalid input or error. */
int route_find(const Map *map, uint32_t start, uint32_t goal, unsigned mode, Route *out);
/* Points allow replacing a disconnected endpoint within SNAP_METRES. */
int route_find_near(const Map *map, uint32_t start, uint32_t goal, unsigned mode,
                    const Point *origin, const Point *destination, Route *out);
/* Start with the two nearest eligible nodes, then minimize the larger
   of the two offsets, up to RECOVERY_METRES. */
int route_find_accessible(const Map *map, uint32_t start, uint32_t goal, unsigned mode,
                          Point origin, Point destination, Route *out);
void route_free(Route *route);

/* Connect one real endpoint to the border graph using one upward CH
   search and a sequential scan of the opposite border labels. */
typedef struct { uint32_t cost,node,gap; } Reach;
int region_reach(const Map *map,unsigned mode,Point pin,int reverse,int fallback,
                 MapStream *labels,unsigned count,Reach *reach,unsigned ports);

/* Internal backend for the indexed graph. Called by the route_find family. */
int region_walk_path(const Map *m,uint32_t start,uint32_t goal,Route *out);
int region_find_path(const Map *map, uint32_t start, uint32_t goal, unsigned mode,
                     const Point *origin, const Point *destination, int radius, Route *out);

#endif
