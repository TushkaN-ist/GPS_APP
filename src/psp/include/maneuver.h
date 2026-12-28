#ifndef APP_MANEUVER_H
#define APP_MANEUVER_H

#include "nav.h"

enum { TURN_NONE, TURN_LEFT, TURN_RIGHT, TURN_UTURN, TURN_ARRIVE, TURN_BOARD, TURN_ALIGHT };

typedef struct {
    int type, metres;
    uint32_t index; /* Vertex index in route.ids, not the node ID. */
} Maneuver;

typedef struct {
    uint32_t leg;
    float leg_metres, advanced, off_route;
} RouteProjection;

/* Project position onto the next 150 metres of the active route. The
   returned leg and leg_metres are absolute, advanced is the forward delta.
   At the last vertex leg == count - 1 and leg_metres == 0. */
int maneuver_project(const Nav *n, RouteProjection *out);
/* A known gap between fixes can require a longer forward search. */
int maneuver_project_ahead(const Nav *n, RouteProjection *out, float limit);
Maneuver maneuver_next(const Nav *n);
/* Resolve a board/alight cue to its station, including shared transfers. */
const RailRide *maneuver_station(const Route *route, Maneuver cue);
static inline int maneuver_near(unsigned mode)
{
    return mode == CAR ? 100 : mode == BIKE ? 50 : 25;
}

#endif
