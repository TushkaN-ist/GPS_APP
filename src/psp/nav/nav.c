#include "nav.h"
#include "maneuver.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Point nav_node(const Nav *n, int id)
{
    if (n->map->regional) {
        if (n->route.count) {
            uint32_t last=n->route.count-1;
            if ((uint32_t)id==n->route.ids[last]) return n->route.points[last];
            if ((uint32_t)id==n->route.ids[0]) return n->route.points[0];
        }
        return region_node(n->map,n->mode,(uint32_t)id);
    }
    const Node *node = &n->map->nodes[id];
    return (Point){node->x, node->y};
}

static int clamp(int x, int min, int max)
{
    return x < min ? min : x > max ? max : x;
}

static float distance(Point a, Point b)
{
    float dx = a.x - b.x, dy = a.y - b.y;
    return sqrtf(dx*dx + dy*dy);
}

static int tolerance(const Nav *n)
{
    return n->mode == CAR ? 30 : 15;
}

static void start_walk(Nav *n);

/* Finish at the last usable road. The gap to the pin is not a verified
   continuation of the route, and must not trigger "you have arrived". */
static void finish(Nav *n)
{
    if (nav_transit(n) || nav_has_next_stop(n)) {
        /* Journey takes ownership of the next section. Preserve the real
           GPS fix, camera and demo playback instead of announcing arrival. */
        n->crossing=1;
        n->notice=NOTICE_NONE;
        n->off_count=n->near_finish=0;
        n->leg=n->route.count-1;
        n->leg_metres=0;
        n->travelled=n->route.dm/10.0;
        return;
    }
    if (n->route.walk) {
        start_walk(n);
        return;
    }
    n->playing = 0;
    n->pan_us = n->return_left = 0;
    n->arrived = 1;
    /* GPS can confirm arrival within the destination radius before the
       final vertex is reached. Keep the actual fix but clear the distance. */
    n->travelled=n->route.dm/10.0;
    n->notice = n->end_gap ? NOTICE_NONE : NOTICE_ARRIVAL;
    if (n->end_gap && n->follow) {
        Point p = n->position;
        n->center = (Point){(p.x+n->to.x)/2, (p.y+n->to.y)/2};
        while (n->level < map_max_zoom(n->map) &&
               (abs(p.x-n->to.x) > (400 << n->level) ||
                abs(p.y-n->to.y) > (112 << n->level))) ++n->level;
        n->follow = 0;
    }
}

void nav_overview(Nav *n)
{
    if (n->plan!=TRIP) return;
    int left = n->from.x, top = n->from.y, right = left, bottom = top;
    const Route *walk=n->route.walk;
    uint32_t count=n->route.count+(walk ? walk->count : 0);
    for (uint32_t i = 0; i <= count; i++) {
        Point p=i==count ? n->to : i<n->route.count ? nav_at(n,i) :
                route_point(n->map,walk,i-n->route.count);
        if (p.x < left) left = p.x;
        if (p.x > right) right = p.x;
        if (p.y < top) top = p.y;
        if (p.y > bottom) bottom = p.y;
    }
    /* Leave room for the recovery caption below the pins. */
    int adjusted = n->start_gap || n->end_gap || n->walk_dm || n->parking;
    int height = adjusted ? 128 : 174;
    n->level = 0;
    while (n->level < map_max_zoom(n->map) &&
           (right-left > (414 << n->level) || bottom-top > (height << n->level)))
        ++n->level;
    n->center = (Point){(left+right)/2, (top+bottom)/2};
    if (adjusted) {
        /* Keep the lower pin clear of the caption, but use the spare
           space below short routes to avoid the upper turn indicator. */
        int lowest_center = bottom - (52 << n->level);
        if (n->center.y < lowest_center)
            n->center.y = clamp(lowest_center,-map_half_h(n->map),map_half_h(n->map)-1);
    }
    n->cursor = n->follow = 0;
    n->pan_us = n->return_left = 0;
}

static void reset_route(Nav *n)
{
    ++n->route_version;
    n->notice = NOTICE_NONE;
    n->off_count = n->near_finish = n->rerouted = 0;
    n->departure_fixes=n->departure_retry=0;
    route_free(&n->route);
    n->playing = n->arrived = n->crossing = 0;
    n->leg = 0;
    n->leg_metres = n->travelled = 0;
    n->walk_dm=0;
    n->parking=PARK_NONE;
    n->parking_point=(Point){0};
    n->start_gap = n->end_gap = n->approaching = 0;
    n->start=n->end=-1;
}

/* A short extra path is kept with the current car route. Its IDs are
   valid only on the final map. A stop or a border is never a drop-off. */
void nav_prepare_walk(Nav *n)
{
    if (n->mode!=CAR || nav_transit(n) || nav_has_next_stop(n) || n->ferry ||
        n->result!=ROUTED || !n->route.count || n->walk_dm) return;
    Point end=nav_at(n,n->route.count-1);
    float gap=distance(end,n->to);
    if (parking_found(n->parking)) {
        /* Local plans already own this path. On a cross-map trip only
           the length was kept until we actually opened the final map. */
        if (!n->route.walk && !parking_walk(n->map,end,n->to,&n->route.walk)) {
            n->end_gap=(int)roundf(gap);
            return;
        }
        n->end_gap=n->route.walk ? (int)roundf(gap) : 0;
    } else {
        if (gap<=CAR_ACCESS_METRES) return;
        /* Never announce arrival at a displaced end of the road. */
        n->end_gap=(int)roundf(gap);
        if (n->route.count==1 && distance(n->from,end)>WALK_JOIN_METRES) return;
        n->route.walk=route_continuation(n->map,end,n->to);
    }
    if (n->route.walk) {
        n->walk_dm=n->route.walk->dm;
        if (n->route.count==1 && n->gps==MANUAL) start_walk(n);
    }
}

static void setup_walk(Nav *n)
{
    n->start=n->route.ids[0];
    n->end=n->route.ids[n->route.count-1];
    n->approaching=n->gps==GPS_OK && distance(n->position,nav_at(n,0))>tolerance(n);
    n->near_finish=n->gps==GPS_OK && n->route.dm<350 &&
                   distance(n->position,nav_at(n,n->route.count-1))<12;
    n->arrived=n->gps==MANUAL && n->route.count==1;
}

/* Move ownership before freeing the driving path. No second search or
   file I/O at the handoff. Keep the receiver fix and camera intact. */
static void start_walk(Nav *n)
{
    int demo=n->playing;
    Route *walk=n->route.walk;
    n->route.walk=NULL;
    reset_route(n);
    nav_clear_parts(n);
    n->mode=FOOT;
    n->walking=1;
    n->route=*walk;
    free(walk);
    n->from=nav_at(n,0);
    n->address_start=0;
    n->recovery=(Reacquire){0};
    n->receiver.confirm_move=0;
    n->playing=demo;
    if (!n->gps_locked) {
        n->position=n->from;
        if (n->follow) n->center=n->position;
    }
    setup_walk(n);
}

void nav_rebuild(Nav *n)
{
    /* A boat shape has no routable road IDs between its terminals. */
    if (n->ferry && n->route.count && n->exit_node && nav_transit(n)) return;
    reset_route(n);
    n->local_ferry_check=!n->walking && !n->parts && n->plan==TRIP && !(map_options(n->mode) & ROUTE_NO_FERRY);
    /* A requested live origin has no usable start node until the fix is
       accepted. This also covers changing profile or finish while waiting. */
    if (n->gps_pending) {
        n->result=WAITING_GPS;
        return;
    }
    if (n->plan!=TRIP) {
        n->result=MAP_ONLY;
        return;
    }
    if (n->walking) {
        /* Detours, GPS reacquisition and profile changes stay on foot. */
        int found=route_walk(n->map,n->from,n->to,&n->route);
        n->result=found<0 ? OUT_OF_MEMORY : found ? ROUTED : NO_ROUTE;
        if (found==1) setup_walk(n);
        return;
    }
    int transit=nav_transit(n);
    if ((n->parts>1 && n->part<n->parts && !n->exit_node) ||
        (transit && !n->map->regional && n->exit_node>=n->map->node_count)) {
        /* A fresh GPS start may still be waiting for the cross-map plan. */
        n->result=NO_ROUTE;
        return;
    }
    /* A single nearest-node scan per side covers both the normal and
       extended radii. Only the fallback may displace either endpoint. */
    n->start = map_nearest(n->map, n->from, n->mode, 0, RECOVERY_METRES);
    int final_car=n->mode==CAR && !transit && !nav_has_next_stop(n);
    int parked=0;
    if (final_car && n->start>=0 && map_parking()!=PARK_OFF) {
        Parking p;
        parked=route_park(n->map,n->start,n->from,n->to,&p,&n->route);
        n->parking=p.status;
        n->parking_point=p.point;
    }
    if (parked) n->end=(int)n->route.ids[n->route.count-1];
    else n->end=transit ? (int)n->exit_node : map_nearest(n->map,n->to,n->mode,1,RECOVERY_METRES);
    int extended=0;
    if (n->start>=0 && n->end<0 && final_car &&
        map_nearest(n->map,n->to,FOOT,1,WALK_GOAL_METRES)>=0) {
        /* Larger parks may contain no vehicle access in the normal
           recovery circle. Accept this only with a real walking path. */
        extended=1;
        n->end=map_nearest(n->map,n->to,CAR,1,WALK_ACCESS_METRES);
    }
    if (n->start < 0 || n->end < 0) {
        n->result = NO_ROAD;
        return;
    }
    int first = n->start, last = n->end;
    float before = distance(n->from,nav_node(n,first));
    float after = distance(n->to,nav_node(n,last));
    /* If even the smallest possible extended offsets cover the whole
       journey, a different pair cannot make a useful road route. */
    int at_access=final_car && first==last && before<=WALK_JOIN_METRES && after>CAR_ACCESS_METRES;
    if (!parked && !at_access && (before > SNAP_METRES || after > SNAP_METRES) &&
        (first == last || before+after >= distance(n->from,n->to))) {
        n->result = NO_ROUTE;
        return;
    }
    /* A nearby road may be on the opposite carriageway or have no link
       into the next region. During recovery only the origin may move. */
    int ok;
    if (parked) ok=1;
    else if (!transit && !extended)
        ok=route_find_accessible(n->map,first,last,n->mode,n->from,n->to,&n->route);
    else if (n->map->regional)
        ok=region_find_path(n->map,first,last,n->mode,&n->from,NULL,RECOVERY_METRES,&n->route);
    else
        ok=route_find_near(n->map,first,last,n->mode,&n->from,NULL,&n->route);
    n->result = ok < 0 ? OUT_OF_MEMORY : ok ? ROUTED : extended ? NO_ROAD : NO_ROUTE;
    if (ok != 1) return;
    n->start = n->route.ids[0];
    n->end = n->route.ids[n->route.count-1];
    if (first != n->start) before = distance(n->from,nav_node(n,n->start));
    if (last != n->end) after = distance(n->to,nav_node(n,n->end));
    if (first != n->start || before > SNAP_METRES) n->start_gap = (int)roundf(before);
    if (last != n->end || after > SNAP_METRES) n->end_gap = (int)roundf(after);
    nav_prepare_walk(n);
    if (n->walking) return;
    if (!n->route.walk && (extended || (at_access && after>SNAP_METRES))) {
        reset_route(n);
        n->result=extended ? NO_ROAD : NO_ROUTE;
        return;
    }
    n->approaching = n->gps == GPS_OK && n->start_gap > tolerance(n);
    /* A real start in a car park or courtyard can be off the road even
       inside the normal snap radius. Wait for the user to reach the path
       instead of treating a stationary first fix as a detour. */
    if (n->gps==GPS_OK && !n->approaching && before>tolerance(n)) {
        RouteProjection p;
        if (maneuver_project(n,&p) && p.off_route>tolerance(n)) n->approaching=1;
    }
    /* A sparse graph can snap two distant fixes to the same node. */
    if (n->gps == GPS_OK) {
        n->near_finish = (!n->walk_dm || n->fix.speed_kmh<=9) &&
                         n->route.dm < 350 && distance(n->position, nav_node(n,n->end)) < 12;
        if (transit && n->route.count==1 && n->near_finish) finish(n);
    } else
        n->arrived = !transit && n->route.count == 1;
}

void nav_init(Nav *n, Map *map)
{
    *n = (Nav){ .map = map, .from = map->demo[0], .to = map->demo[1], .mode = CAR };
    nav_rebuild(n);
    nav_overview(n);
}

void nav_clear_parts(Nav *n)
{
    n->mode=nav_selected_mode(n);
    n->walking=0;
    n->walk_dm=0;
    n->parking=PARK_NONE;
    n->parking_point=(Point){0};
    n->part=n->parts=n->exit_node=n->onward_dm=0;
    n->ferries=n->ferry=n->boarding=n->seasonal=n->local_ferry_check=0;
    n->water_scale=1;
    n->crossing=0;
}

void nav_clear_trip(Nav *n)
{
    nav_forget_stops(n);
    nav_clear_parts(n);
    n->plan=BROWSE;
    n->recovery=(Reacquire){0};
    n->receiver.confirm_move=0;
    n->gps_suspect=n->missed_fixes=0;
    n->gps_pending=n->address_start=n->start_menu=0;
    n->destination[0]=n->place_name[0]=0;
    n->to=(Point){0};
    n->from=n->gps_locked ? n->position : n->center;
    n->return_left=n->pan_us=0;
    if (n->gps==MANUAL) n->follow=0;
    n->cursor=!n->follow;
    if (n->follow && n->gps_locked) n->center=n->position;
    nav_rebuild(n);
}

void nav_init_map(Nav *n, Map *map)
{
    *n=(Nav){.map=map,.mode=CAR,.center=map->demo[0],.level=2};
    nav_clear_trip(n);
}

void nav_show_place(Nav *n, Point point, const char *label)
{
    n->place=n->center=point;
    snprintf(n->place_name,sizeof(n->place_name),"%s",label);
    n->level=1;
    n->cursor=1;
    n->follow=n->pan_us=n->return_left=0;
}

void nav_mode(Nav *n)
{
    nav_set_mode(n,n->mode == CAR ? FOOT : n->mode == FOOT ? BIKE : CAR);
}

void nav_set_mode(Nav *n,unsigned mode)
{
    if (mode==MAP_CHOICE) {
        nav_clear_trip(n);
        return;
    }
    if ((!n->walking && mode==n->mode) || (mode!=CAR && mode!=FOOT && mode!=BIKE)) return;
    n->walking=0;
    n->mode=mode;
    nav_profile_changed(n);
}

/* Mode, season and routing preferences may invalidate the planned exits. */
void nav_profile_changed(Nav *n)
{
    int was_overview = !n->cursor && !n->follow;
    n->stop_error=0;
    n->exit_node=0;
    n->ferry=n->boarding=n->ferries=n->seasonal=0;
    n->recovery=(Reacquire){0};
    n->receiver.confirm_move=0;
    if (n->plan!=TRIP) return;
    if (n->gps_locked && !n->gps_pending) n->from=n->position;
    if (n->parts>1 && !n->gps_pending) {
        /* Node IDs belong to one routing profile. Wait for journey_sync
           to choose the new crossings before attempting another search. */
        reset_route(n);
        n->result=NO_ROUTE;
        return;
    }
    nav_rebuild(n);
    if (was_overview && !n->gps_pending) nav_overview(n);
}

void nav_pan(Nav *n, int dx, int dy)
{
    if (!dx && !dy) return;
    n->pan_us = 0;
    int scale = 1 << n->level;
    n->center.x = clamp(n->center.x + dx*scale, -map_half_w(n->map), map_half_w(n->map)-1);
    n->center.y = clamp(n->center.y + dy*scale, -map_half_h(n->map), map_half_h(n->map)-1);
    n->cursor = 1;
    n->follow = 0;
}

static void recenter(Nav *n)
{
    n->place_name[0]=0;
    n->cursor=0;
    n->follow=1;
    n->pan_us=n->return_left=0;
    n->center=n->position;
}

/* Preserve the selected finish and mode. Never use a cursor, demo start,
   or a reading from before a long visit to the map browser as a live fix. */
void nav_from_gps(Nav *n,unsigned now)
{
    const GpsMonitor *m=&n->receiver;
    int ready=n->gps==GPS_OK && n->gps_locked && !n->gps_suspect && !m->stale &&
              now-m->now<=2 && (!m->acquired || m->data.utc<0 || now-m->stamp_since<=2);
    n->place_name[0]=0;
    if (n->plan==BROWSE || n->plan==ORIGIN_ONLY) {
        nav_clear_trip(n);
        n->follow=1;
        n->cursor=0;
        if (ready) {
            recenter(n);
            n->level=n->follow_zoom;
        }
        return;
    }
    n->gps_pending=!ready;
    n->pan_us=n->return_left=0;
    if (ready) {
        n->plan=TRIP;
        n->address_start=0;
        n->from=n->position;
        recenter(n);
        n->level=n->follow_zoom;
    } else {
        n->center=n->to;
        n->level=2;
        n->cursor=n->follow=0;
    }
    nav_rebuild(n);
}

/* Advance by real time on the map only, independently of demo speed,
   animation steps and the receiver's one-second reporting interval. */
int nav_follow_tick(Nav *n,unsigned elapsed_us,int delay_seconds,int interactive)
{
    int previous=n->return_left;
    if (delay_seconds<=0 || delay_seconds>60 || !n->cursor || n->follow ||
        n->result!=ROUTED || n->route.count<2 || n->arrived ||
        (!n->playing && (n->gps!=GPS_OK || !n->gps_locked || n->gps_suspect))) {
        n->pan_us=n->return_left=0;
        return previous!=0;
    }
    if (!interactive) return 0;
    if (!n->playing && (!heading_moving(n) ||
        (n->receiver.data.utc>=0 && n->receiver.now!=n->receiver.stamp_since))) {
        n->pan_us=n->return_left=0;
        return previous!=0;
    }
    unsigned limit=(unsigned)delay_seconds*1000000u;
    if (n->pan_us>=limit || elapsed_us>=limit-n->pan_us) {
        recenter(n);
        return 1;
    }
    n->pan_us+=elapsed_us;
    n->return_left=delay_seconds-(int)(n->pan_us/1000000u);
    return n->return_left!=previous;
}

static void select_point(Nav *n, int destination, const char *label)
{
    nav_forget_stops(n);
    if (!destination && nav_transit(n)) {
        /* The old exit is not a user-selected destination on this map. */
        n->plan=BROWSE;
        n->destination[0]=0;
        n->to=(Point){0};
    }
    nav_clear_parts(n);
    n->place_name[0]=0;
    if (destination) {
        if (n->plan!=TRIP) {
            n->plan=(n->plan==ORIGIN_ONLY || n->gps_locked) ? TRIP : GOAL_ONLY;
            if (n->gps!=MANUAL && (!n->gps_locked || n->gps!=GPS_OK || n->gps_suspect))
                n->gps_pending=1;
        }
        snprintf(n->destination,sizeof(n->destination),"%s",label ? label : "");
        n->to = n->center;
        if (n->gps == GPS_OK) n->from = n->position;
    } else {
        n->plan=(n->plan==BROWSE || n->plan==ORIGIN_ONLY) ? ORIGIN_ONLY : TRIP;
        n->address_start = label != NULL;
        n->from = n->center;
    }
    nav_rebuild(n);
    if (destination && n->result == ROUTED) nav_overview(n);
}

void nav_set(Nav *n, int destination)
{
    select_point(n,destination,NULL);
}

void nav_address(Nav *n, Point point, const char *label, int destination)
{
    n->center = point;
    n->level = 1;
    n->cursor = n->follow = 0;
    select_point(n,destination,label);
    if (!destination && n->result == ROUTED) nav_overview(n);
}

void nav_play(Nav *n)
{
    if (n->gps_pending) {
        n->receiver.open=1;
        return;
    }
    if (n->gps != MANUAL) {
        if (n->gps_locked) {
            recenter(n);
            n->level=n->follow_zoom;
        } else {
            n->follow=1;
            n->cursor=0;
        }
        return;
    }
    if (n->plan==BROWSE) {
        n->plan=TRIP;
        n->place_name[0]=0;
        n->from=n->map->demo[0];
        n->to=n->map->demo[1];
        nav_rebuild(n);
        nav_overview(n);
    } else if (n->plan!=TRIP) {
        n->place_name[0]=0;
        n->center=n->plan==ORIGIN_ONLY ? n->from : n->to;
        return;
    }
    if (n->route.count<2 && !(nav_transit(n) && n->route.count)) return;
    if (n->playing) {
        if (n->cursor) {
            recenter(n);
            return;
        }
        n->playing = 0;
        n->travelled = 0;
        n->leg = 0;
        n->leg_metres = 0;
        nav_overview(n);
        return;
    }
    n->playing = n->follow = 1;
    n->notice = NOTICE_NONE;
    n->cursor = n->arrived = 0;
    n->leg = 0;
    n->leg_metres = n->travelled = 0;
    n->center = n->position = nav_node(n, n->start);
    n->level = n->follow_zoom;
    if (n->route.count==1) finish(n);
}

void nav_advance(Nav *n, float seconds)
{
    if (!n->playing || n->help || n->crossing) return;
    /* Accelerated playback with elapsed time independent of rendering speed. */
    float step = seconds * DEMO_SPEED;
    n->travelled += step;
    if (n->ferry) step/=n->water_scale;
    while (n->leg+1 < n->route.count) {
        Point a = nav_at(n,n->leg);
        Point b = nav_at(n,n->leg+1);
        float length = distance(a, b);
        float scale=route_scale(&n->route,n->leg);
        float remaining=(length-n->leg_metres)*scale;
        if (step < remaining) {
            n->leg_metres+=step/scale;
            float t = n->leg_metres / length;
            n->position = (Point){a.x + (int)roundf((b.x-a.x)*t), a.y + (int)roundf((b.y-a.y)*t)};
            break;
        }
        step-=remaining;
        n->leg_metres=0;
        n->position = b;
        ++n->leg;
    }
    if (n->ferry && n->travelled*10>=n->route.dm) {
        n->leg=n->route.count-1;
        n->position=nav_at(n,n->leg);
    }
    if (n->follow) n->center = n->position;
    if (n->leg+1 == n->route.count) finish(n);
}

/* gps_poll is called at 1 Hz. Keep the last accepted anchor through
   outages. Bound the time allowance so that a stuck 10 km jump cannot
   promote itself to a valid position by being repeated. */
static void miss_fix(Nav *n)
{
    if (n->missed_fixes < 11) ++n->missed_fixes;
    n->off_count = n->near_finish = 0;
}

static int plausible(const Nav *n, Point p)
{
    int per_second = n->mode == CAR ? 55 : n->mode == BIKE ? 18 : 6;
    int error = n->mode == CAR ? 25 : 14;
    float step = distance(n->position,p);
    if (n->ferry && per_second<25) per_second=25;
    if (route_ride(&n->route,n->leg) ||
        (n->leg && n->leg_metres==0 && route_ride(&n->route,n->leg-1))) per_second=55;
    if (step <= error + per_second) return 1;
    /* A rejected fix cannot become credible just by lingering in place,
       even if the growing outage allowance would otherwise admit it. */
    if (n->gps_suspect && distance(n->rejected,p) < 30) return 0;
    return step <= error + per_second * (1+n->missed_fixes);
}

/* A one-second GPS step can cross the exit and end outside the last
   segment's normal tolerance. Only accept that shortcut on the final
   stretch, with the exit close to the observed line of travel. */
static int passes_exit(const Nav *n, Point next, float speed_kmh)
{
    Point exit=nav_at(n,n->route.count-1);
    float step=distance(n->position,next);
    float speed=fmaxf(0,speed_kmh/3.6f);
    float radius=n->mode==CAR ? 8+fminf(speed*.2f,8) : 5;
    if (n->ferry) {
        /* Actual courses can differ substantially from the OSM line. An
           accepted position near the real disembarkation point is decisive. */
        return distance(next,exit)<=35 && distance(next,nav_at(n,0))>distance(next,exit);
    }
    if (n->route.dm/10.0-n->travelled>step+radius+1) return 0;
    if (distance(next,exit)<=radius) return 1;
    if (n->off_count || n->approaching || step<1 || step>120) return 0;
    float dx=next.x-n->position.x, dy=next.y-n->position.y;
    float x=exit.x-n->position.x, y=exit.y-n->position.y;
    float along=(dx*x+dy*y)/step;
    return along>=0 && along<=step && fabsf(dx*y-dy*x)<=radius*step;
}

/* A boundary can also be the literal edge of the projection. Allow just
   the small overrun needed to test a crossing, never a distant GPS jump. */
static int beyond_edge(const Nav *n, const GpsFix *fix, Point *next)
{
    if (!(fabs(fix->lat)<=90 && fabs(fix->lon)<=180)) return 0;
    double x=map_lon_delta(fix->lon,n->map->lon)*n->map->m_per_lon;
    double y=(n->map->lat-fix->lat)*111320;
    if (!(fabs(x-n->position.x)<=120 && fabs(y-n->position.y)<=120)) return 0;
    *next=(Point){(int)round(x),(int)round(y)};
    return 1;
}

/* Preserve the current path until we have a different, usable route.
   The temporary Nav borrows the map but owns its new route exclusively. */
static void detour(Nav *n)
{
    if (!n->off_count) n->off_start = n->position;
    if (n->off_count < 3) ++n->off_count;
    int movement = n->mode == CAR ? 12 : n->mode == BIKE ? 8 : 5;
    if (n->off_count < 3 || distance(n->off_start,n->position) < movement) return;

    Nav candidate = *n;
    candidate.route = (Route){0};
    candidate.from = n->position;
    nav_rebuild(&candidate);
    if (candidate.result != ROUTED || candidate.approaching ||
        (!candidate.walk_dm && candidate.end_gap > (n->walk_dm ? 0 : n->end_gap)) ||
        (candidate.route.count == n->route.count - n->leg &&
         !memcmp(candidate.route.ids,n->route.ids+n->leg,candidate.route.count*sizeof(uint32_t)))) {
        route_free(&candidate.route);
        n->off_start = n->position;
        n->off_count = 1;
        return;
    }
    route_free(&n->route);
    *n = candidate;
    if (!n->crossing) {
        n->rerouted = 1;
        n->notice = NOTICE_REROUTE;
    }
}

/* A TRN1 line is shown as chords joining the calls. Count actual track
   metres in the trip counter, keeping projection offsets in map metres. */
static double trip_progress(const Nav *n,uint32_t stop,float offset,float projected)
{
    if (!n->route.ride_count) return projected;
    double metres=offset*route_scale(&n->route,stop)-n->leg_metres*route_scale(&n->route,n->leg);
    for (uint32_t i=n->leg;i<stop;i++)
        metres+=distance(nav_at(n,i),nav_at(n,i+1))*route_scale(&n->route,i);
    return metres>0 ? metres : 0;
}

static void follow_route(Nav *n, float lookahead)
{
    if (n->arrived || n->crossing) return;
    if (n->result != ROUTED) {
        if (distance(n->position,n->from) >= 15) {
            n->from = n->position;
            nav_rebuild(n);
        }
        return;
    }
    RouteProjection p;
    if (n->ferry) {
        if (maneuver_project_ahead(n,&p,lookahead) && p.off_route<5000) {
            n->leg=p.leg;
            n->leg_metres=p.leg_metres;
            n->travelled+=p.advanced*n->water_scale;
        }
        return; /* Never request a road detour at sea. */
    }
    const RailRide *ride=route_ride(&n->route,n->leg);
    if (ride) {
        /* A vehicle may be well away from a chord between stops.
           A trusted fix beside the destination station ends this ride. */
        if (distance(n->position,nav_at(n,ride->last))<12) {
            n->travelled+=trip_progress(n,ride->last,0,0);
            n->leg=ride->last;
            n->leg_metres=0;
            n->off_count=0;
            if (n->leg+1==n->route.count) n->near_finish=1;
            return;
        }
        if (maneuver_project_ahead(n,&p,fmaxf(lookahead,1200)) && p.leg<=ride->last && p.off_route<1500) {
            n->travelled+=trip_progress(n,p.leg,p.leg_metres,p.advanced);
            n->leg=p.leg;
            n->leg_metres=p.leg_metres;
            n->off_count=0;
        }
        return;
    }
    if (n->approaching)
        lookahead = fmaxf(lookahead,distance(n->position,nav_node(n,n->start))*1.5f);
    if (!maneuver_project_ahead(n,&p,lookahead) || p.off_route > tolerance(n)) {
        n->near_finish = 0;
        if (n->approaching) return;
        detour(n);
        return;
    }
    n->approaching = 0;
    n->off_count = 0;
    n->travelled += trip_progress(n,p.leg,p.leg_metres,p.advanced);
    n->leg = p.leg;
    n->leg_metres = p.leg_metres;
    /* Passing a drop-off in traffic is not a switch to walking. */
    if ((!n->walk_dm || n->fix.speed_kmh<=9) &&
        distance(n->position,nav_node(n,n->end)) < 12 &&
        n->route.dm/10.0f - n->travelled < 35) {
        if (++n->near_finish >= 2) finish(n);
    } else n->near_finish = 0;
}

/* A late fix during a ride is not a missed connection. Only reconsider
   while still approaching the scheduled boarding, or stopped at the
   actual platform. Give a vehicle time to start moving before replanning.
   A manual preview freezes the clock at the requested time. */
static int missed_boarding(const Nav *n,unsigned *elapsed)
{
    if (n->route.timetable!=1 || n->result!=ROUTED || n->arrived || n->crossing ||
        n->fix.speed_kmh>9 || n->off_count) return 0;
    for (unsigned i=0;i<n->route.ride_count;i++) {
        const RailRide *r=n->route.rides+i;
        if (n->leg>=r->last) continue;
        if (r->scheduled!=1) return 0; /* A headway estimate cannot identify a missed train. */
        unsigned platform=route_platform(&n->route,i);
        if (n->leg>platform || (n->leg>=r->first &&
            (distance(n->position,nav_at(n,platform))>25 || (n->leg==platform && n->leg_metres>20)))) return 0;
        unsigned date,seconds;
        if (!map_departure(&date,&seconds)) return 0;
        int days=map_day(date)-map_day(n->route.plan_date);
        if (days<0) return 0;
        *elapsed=days*86400u+seconds;
        return *elapsed>=r->departure+60 && *elapsed>=n->departure_retry;
    }
    return 0;
}

static void check_departure(Nav *n)
{
    unsigned now;
    if (!missed_boarding(n,&now)) { n->departure_fixes=0; return; }
    if (++n->departure_fixes<3) return;
    n->departure_fixes=0;
    n->departure_retry=now+60;
    Nav candidate=*n;
    candidate.route=(Route){0};
    candidate.from=n->position;
    nav_rebuild(&candidate);
    if (candidate.result!=ROUTED || candidate.approaching || candidate.end_gap>n->end_gap ||
        (candidate.route.ride_count && candidate.route.timetable!=1)) {
        route_free(&candidate.route);
        return;
    }
    /* A later run of the same line can have identical route point IDs. */
    route_free(&n->route);
    *n=candidate;
    if (!n->crossing) {
        n->rerouted=1;
        n->notice=NOTICE_REROUTE;
    }
}

void nav_receive(Nav *n, int status, const GpsFix *fix)
{
    if (n->gps == MANUAL) {
        n->notice = NOTICE_NONE;
        n->playing = n->arrived = 0;
        n->travelled = n->leg_metres = 0;
        n->leg = 0;
    }
    if (status <= 0 || !fix) {
        n->departure_fixes=0;
        n->recovery=(Reacquire){0};
        n->receiver.confirm_move=0;
        miss_fix(n);
        n->gps_error = status;
        n->gps = status < 0 ? GPS_ERROR : SEARCHING;
        return;
    }
    Point next;
    int inside = map_project(n->map, fix->lat, fix->lon, &next);
    int passed=(nav_transit(n) || nav_has_next_stop(n)) && n->gps_locked && !n->gps_pending &&
               n->result==ROUTED && n->route.count &&
               (inside || (nav_transit(n) && beyond_edge(n,fix,&next))) && passes_exit(n,next,fix->speed_kmh);
    if (passed) inside=1;
    /* Free map displays the receiver itself. A large displacement needs
       corroboration only when it could change an active trip. */
    int protect=n->plan==TRIP && (n->result==ROUTED || n->gps_pending);
    if (protect && n->gps_locked && (!inside || !plausible(n,next))) {
        if (!n->gps_suspect) n->rejected = inside ? next : n->position;
        n->gps_suspect = 1;
        n->departure_fixes = 0;
        n->gps = GPS_OK; /* Show the last trusted position and path. */
        miss_fix(n);
        return;
    }
    n->recovery=(Reacquire){0};
    n->receiver.confirm_move=0;
    n->fix = *fix;
    if (!inside) {
        n->gps_locked=n->gps_suspect=0;
        n->heading=(Heading){0};
        n->gps = OUTSIDE;
        return;
    }
    if (!protect && n->gps_locked && distance(n->position,next)>80)
        n->heading=(Heading){0}; /* Don't turn toward a displacement during an outage. */
    float lookahead = 150;
    if (n->gps_locked && n->missed_fixes)
        lookahead = fmaxf(lookahead, distance(n->position,next)*1.5f);
    n->position = next;
    n->gps_suspect = n->missed_fixes = 0;
    n->gps = GPS_OK;
    n->address_start = 0;
    if (n->follow) n->center = n->position;
    if (n->plan==BROWSE || n->plan==ORIGIN_ONLY) {
        if (!n->gps_locked && n->follow) n->level=n->follow_zoom;
        n->gps_locked=1;
        n->plan=BROWSE;
        n->from=n->position;
        heading_fix(n);
        return;
    }
    n->plan=TRIP;
    if (n->gps_locked && !n->gps_pending) {
        if (passed) finish(n);
        else {
            follow_route(n,lookahead);
            check_departure(n);
        }
    } else {
        if (n->gps_pending) {
            n->gps_pending=0;
            recenter(n);
        }
        n->gps_locked = 1;
        if (n->follow) n->level = n->follow_zoom;
        n->from = n->position;
        nav_rebuild(n);
    }
    heading_fix(n);
}

/* Only compare fields from the receiver. Reserved bytes, local diagnostics
   and unused satellite slots are not evidence of a fresh measurement. */
static int same_search_data(const GpsReport *a, const GpsReport *b)
{
    if (a->state != b->state || a->utc != b->utc || a->quality != b->quality ||
        a->mode != b->mode || a->used != b->used || a->fix.satellites != b->fix.satellites)
        return 0;
    for (int i = 0; i < a->fix.satellites; ++i) {
        const GpsSatellite *s = &a->sv[i], *t = &b->sv[i];
        if (s->id != t->id || s->elev != t->elev || s->azimuth != t->azimuth ||
            s->snr != t->snr || s->used != t->used) return 0;
    }
    return 1;
}

static void monitor_search(GpsMonitor *m, int status, const GpsReport *r, unsigned seconds)
{
    /* A gap in the 1 Hz poll stream (e.g. browsing maps) proves nothing.
       These warnings never invalidate a fix or restart the USB session. */
    int searching = status == 0 && (r->state == GPS_WORKING || r->state == GPS_BUSY);
    if (!searching || !m->watching || seconds - m->now > 3 || !same_search_data(&m->data,r))
        m->unchanged_since = seconds;
    m->watching = searching;
    int data = r->state == GPS_WORKING && (r->utc >= 0 || r->fix.satellites > 0);
    unsigned elapsed = seconds - m->unchanged_since;
    m->frozen = searching && data && elapsed >= 60;
    m->slow = searching && !data && elapsed >= 120;
}

/* A short, consistent track along the remaining route can recover from
   a long tunnel or outage without asking the router for a new path.
   Project the first fix over a wider interval only once. Each subsequent
   point must make local forward progress, including at a crossing. */
static int resume_route(Nav *n, const GpsFix *fix)
{
    const Reacquire *r=&n->recovery;
    if (n->result!=ROUTED || n->arrived || !reacquire_moving(r)) return 0;
    const ReacquireSample *track=r->sample+r->count-4;
    Nav probe=*n; /* Borrow the existing path read-only for projection. */
    float first=0, progress=0;
    for (int i=0;i<4;i++) {
        Point p=track[i].p;
        float step=distance(probe.position,p);
        float limit=i ? 2*step+12 : 2*step+500;
        probe.position=p;
        RouteProjection at;
        if (!maneuver_project_ahead(&probe,&at,limit) || at.off_route>tolerance(n))
            return 0;
        if (!i) first=at.advanced;
        else {
            if (at.advanced<.35f*step || at.advanced>1.6f*step+3) return 0;
            progress+=at.advanced;
        }
        probe.leg=at.leg;
        probe.leg_metres=at.leg_metres;
    }
    float net=distance(track[0].p,track[3].p);
    if (progress<.75f*net || progress>1.6f*net+2) return 0;

    n->position=probe.position;
    if (n->follow) n->center=n->position;
    n->fix=*fix;
    n->travelled+=trip_progress(n,probe.leg,probe.leg_metres,first+progress);
    n->leg=probe.leg;
    n->leg_metres=probe.leg_metres;
    n->notice=NOTICE_NONE;
    n->gps_suspect=n->missed_fixes=n->approaching=n->off_count=n->near_finish=0;
    n->receiver.confirm_move=0;
    n->heading=(Heading){.has_fix=1,.anchor=track[0].p};
    n->recovery=(Reacquire){0};
    heading_fix(n);
    return 1;
}

/* A confirmed change of anchor starts a fresh projection. Never count
   the gap as travelled distance, a detour sample or an arrival. */
static void accept_relocation(Nav *n, const GpsFix *fix)
{
    int reroute=n->result==ROUTED && !n->arrived;
    int level=n->level;
    n->gps_locked=n->gps_suspect=n->missed_fixes=0;
    n->heading=(Heading){0};
    nav_receive(n,1,fix);
    if (n->follow) n->level=level;
    if (reroute && n->result==ROUTED && !n->near_finish && !n->crossing) {
        n->rerouted=1;
        n->notice=NOTICE_REROUTE;
    }
}

int nav_can_relocate(const Nav *n, unsigned now)
{
    const GpsMonitor *m=&n->receiver;
    return n->gps==GPS_OK && n->gps_locked && n->gps_suspect && n->recovery.stable &&
           !m->stale && m->data.utc==n->recovery.utc && m->now==n->recovery.seconds &&
           m->now==m->stamp_since && now-m->now<=2;
}

int nav_relocate(Nav *n, unsigned now)
{
    GpsMonitor *m=&n->receiver;
    if (!nav_can_relocate(n,now)) return 0;
    if (!m->confirm_move || now-m->confirm_since>10) {
        m->confirm_move=1;
        m->confirm_since=now;
        return 0;
    }
    GpsFix fix=m->data.fix;
    if (!m->data.speed_valid) fix.speed_kmh=-1;
    accept_relocation(n,&fix);
    recenter(n);
    n->level=n->follow_zoom;
    return 1;
}

void nav_report(Nav *n, int status, const GpsReport *r, unsigned seconds)
{
    GpsMonitor *m = &n->receiver;
    if (!r) {
        /* Starting or retrying keeps the last trusted navigation anchor. */
        int stamp = m->resume_stamp;
        if (!stamp && m->acquired && m->data.utc >= 0) stamp = m->data.utc + 1;
        *m = (GpsMonitor){.open = 1, .now = seconds, .waiting_since = seconds,
                          .resume_stamp = stamp,
                          .data.utc = -1, .start_error = status < 0};
        nav_receive(n,status,NULL);
        return;
    }
    monitor_search(m,status,r,seconds);
    if (m->selected) {
        int id = m->data.sv[m->selected-1].id;
        m->selected = 0;
        for (int i = 0; i < r->fix.satellites; ++i)
            if (r->sv[i].id == id) { m->selected = i+1; break; }
    }
    if (m->resume_stamp && status == 1) {
        if (r->utc + 1 == m->resume_stamp) {
            m->now = seconds;
            m->data = *r;
            m->stale = 1;
            m->stamp_since = m->waiting_since;
            nav_receive(n,0,NULL);
            return;
        }
        m->resume_stamp = 0;
    }
    /* A stationary coordinate is fine. A frozen UTC timestamp on repeated
       fixes cannot confirm arrival or keep navigation running indefinitely. */
    int repeat = status == 1 && r->utc >= 0 && r->utc == m->data.utc &&
                 (n->gps == GPS_OK || n->gps == OUTSIDE || m->stale);
    if (!repeat) m->stamp_since = seconds;
    m->stale = repeat && seconds - m->stamp_since >= 15;
    if (m->stale) status = 0;
    if (n->gps == GPS_OK || n->gps == OUTSIDE) m->waiting_since = seconds;
    m->now = seconds;
    m->data = *r;
    if (repeat && !m->stale) {
        m->confirm_move=0;
        return;
    }
    if (status == 1) m->acquired = 1;
    GpsFix fix=r->fix;
    if (!r->speed_valid) fix.speed_kmh=-1;
    nav_receive(n,status,&fix);
    if (status==1 && n->gps_suspect) {
        Point p;
        if (!map_project(n->map,fix.lat,fix.lon,&p)) {
            n->recovery=(Reacquire){0};
        } else {
            int moving=reacquire_update(&n->recovery,route_ride(&n->route,n->leg)?CAR:n->mode,p,r,seconds);
            if (!resume_route(n,&fix) && moving) accept_relocation(n,&fix);
        }
        if (!n->recovery.stable || seconds-m->confirm_since>10) m->confirm_move=0;
    }
}

void nav_satellite(Nav *n, int step)
{
    GpsMonitor *m = &n->receiver;
    int count = 1 + m->data.fix.satellites;
    m->selected = (m->selected + count + step) % count;
}

void nav_disconnect(Nav *n)
{
    int was_fixed = n->gps_locked;
    int pending=n->gps_pending;
    n->gps_pending=0;
    n->receiver = (GpsMonitor){0};
    n->recovery=(Reacquire){0};
    n->heading = (Heading){0};
    n->gps_locked = n->gps_suspect = n->missed_fixes = 0;
    n->gps = MANUAL;
    n->follow = 0;
    n->gps_error = 0;
    if (n->plan!=TRIP) {
        n->cursor=1;
        if (pending) nav_rebuild(n);
        return;
    }
    if (was_fixed || n->travelled > 0 || pending) {
        if (was_fixed || n->travelled>0) n->from = n->position;
        nav_rebuild(n);
        if (pending) nav_overview(n);
    }
}
