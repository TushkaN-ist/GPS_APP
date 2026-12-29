#ifndef APP_NAV_H
#define APP_NAV_H

#include "gps.h"
#include "heading.h"
#include "reacquire.h"
#include "route.h"

enum { NO_ROUTE, ROUTED, NO_ROAD, OUT_OF_MEMORY, WAITING_GPS, MAP_ONLY };
enum { TRIP, BROWSE, ORIGIN_ONLY, GOAL_ONLY };
enum { MAP_CHOICE = BIKE << 1 };
enum { MANUAL, SEARCHING, GPS_OK, OUTSIDE, GPS_ERROR };
enum { VOICE_UNAVAILABLE, VOICE_ON, VOICE_MUTED };
enum { NOTICE_NONE, NOTICE_ARRIVAL, NOTICE_REROUTE };
enum { DEMO_SPEED = 55 };

typedef struct {
    GpsReport data;
    unsigned now, waiting_since, stamp_since, unchanged_since;
    int open, selected; /* 0 is the overview, 1..32 select a satellite. */
    int acquired, stale, start_error;
    int diagnostics, confirm_move;
    unsigned confirm_since;
    int watching, frozen, slow; /* Consecutive polls without a fix and their warnings. */
    int restoring, resume_stamp; /* Last pre-sleep UTC second + 1, zero if unknown. */
} GpsMonitor;

typedef struct Nav {
    Map *map;
    Map *detail; /* Borrowed local tiles and address coordinates on a linked trip. */
    Route route;
    Point from, to, center, position;
    int start, end, result;
    int start_gap, end_gap, approaching; /* Recovery offsets in metres. */
    uint32_t walk_dm; /* Planned foot distance after the last driving leg. */
    int walking; /* Automatic final walk, independent of the selected profile. */
    unsigned parking; /* Result of the car profile's destination search. */
    Point parking_point; /* OSM access point in the destination map. */
    unsigned route_version;
    /* A cross-map trip retains only the current path. The destination label
       stays global while 'to' and exit_node refer to this profile's exit. */
    uint32_t onward_dm, exit_node;
    unsigned part, parts; /* One-based, both zero for ordinary trips. */
    unsigned stop, stops; /* Current user target and total, including the final one. */
    int stop_error;
    uint32_t after_stops_dm;
    int ferry, ferries, seasonal, boarding; /* Currently at sea, remaining sailings and next handoff. */
    int local_ferry_check;
    float water_scale; /* Physical metres per projected metre on this polyline. */
    int crossing; /* A trusted fix or demo reached the handoff point. */
    int voice, notice, rerouted;
    unsigned mode, mode_menu; /* Highlighted profile, zero outside the list. */
    int plan; /* TRIP requires both endpoints. No graph lookup for partial plans. */
    Point place;
    char place_name[160]; /* Optional search marker, independent of the destination. */
    int address_start;
    int start_menu, gps_pending;
    Point start_point;
    char destination[160];
    int level, cursor, help, playing, arrived;
    uint32_t leg;
    float leg_metres;
    double travelled; /* Sub-metre advances must survive a 300 km trip. */
    int gps, gps_error, follow;
    int follow_zoom, north_up;
    unsigned pan_us; /* Time spent browsing during active guidance. */
    int return_left; /* Whole seconds shown over the map, zero if inactive. */
    int gps_locked, gps_suspect, missed_fixes;
    int off_count, near_finish;
    unsigned departure_fixes,departure_retry; /* Trusted pre-boarding samples, retry on the timetable clock. */
    Point off_start, rejected;
    Reacquire recovery;
    GpsFix fix;
    GpsMonitor receiver;
    Heading heading;
} Nav;

/* A shared atlas can be displaying a local map with its own address index. */
static inline const Map *nav_address_map(const Nav *n)
{
    return n->detail ? n->detail : n->map;
}

static inline unsigned nav_selected_mode(const Nav *n)
{
    return n->walking ? CAR : n->mode;
}

static inline int nav_transit(const Nav *n)
{
    return n->part && n->part<n->parts;
}

static inline int nav_has_next_stop(const Nav *n)
{
    return n->stop && n->stop<n->stops;
}

static inline void nav_forget_stops(Nav *n)
{
    n->stop=n->stops=n->after_stops_dm=0;
    n->stop_error=0;
}

static inline int nav_remaining_metres(const Nav *n)
{
    double local=n->route.dm-10*n->travelled;
    return (int)(((local>0 ? local : 0)+(nav_transit(n) ? n->onward_dm : 0)+n->after_stops_dm+n->walk_dm)/10);
}

static inline int nav_gps_retry(const Nav *n)
{
    const GpsMonitor *m=&n->receiver;
    return n->gps==GPS_ERROR || m->frozen || m->slow || m->stale;
}

/* Do not diagnose a jump from one sample, especially after an outage. */
static inline int nav_checking_position(const Nav *n)
{
    return n->gps_suspect && !n->recovery.stable &&
           (n->missed_fixes<4 || (n->recovery.count && n->recovery.count<9));
}

/* Camera and destination may be hundreds of kilometres away from us. */
static inline int nav_has_position(const Nav *n)
{
    return n->gps_locked || n->playing || (n->arrived && n->travelled>0);
}

static inline Point nav_origin(const Nav *n)
{
    return nav_has_position(n) ? n->position : n->from;
}

void nav_init(Nav *nav, Map *map);
void nav_init_map(Nav *nav, Map *map);
void nav_clear_parts(Nav *nav);
void nav_clear_trip(Nav *nav);
void nav_show_place(Nav *nav, Point point, const char *label);
int nav_can_relocate(const Nav *nav, unsigned now);
int nav_relocate(Nav *nav, unsigned now);
void nav_rebuild(Nav *nav);
void nav_prepare_walk(Nav *nav);
void nav_overview(Nav *nav);
void nav_mode(Nav *nav);
void nav_set_mode(Nav *nav,unsigned mode);
void nav_profile_changed(Nav *nav);
void nav_pan(Nav *nav, int dx, int dy);
int nav_follow_tick(Nav *nav, unsigned elapsed_us, int delay_seconds, int interactive);
void nav_set(Nav *nav, int destination);
void nav_from_gps(Nav *nav, unsigned now);
void nav_address(Nav *nav, Point point, const char *label, int destination);
void nav_play(Nav *nav);
void nav_advance(Nav *nav, float seconds);
void nav_receive(Nav *nav, int status, const GpsFix *fix);
void nav_report(Nav *nav, int status, const GpsReport *report, unsigned seconds);
void nav_satellite(Nav *nav, int step);
void nav_disconnect(Nav *nav);
Point nav_node(const Nav *nav, int id);
static inline Point nav_at(const Nav *n, uint32_t i)
{
    return route_point(n->map,&n->route,i);
}

#endif
