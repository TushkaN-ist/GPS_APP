#include "maneuver.h"

#include <float.h>
#include <math.h>

static Point vertex(const Nav *n, uint32_t i)
{
    return nav_at(n,i);
}

static float length(Point a, Point b)
{
    float x = b.x - a.x, y = b.y - a.y;
    return sqrtf(x*x + y*y);
}

static int has_path(const Nav *n)
{
    return n && n->map &&
           (n->route.points || n->map->nodes) &&
           n->route.ids && n->leg < n->route.count;
}

int maneuver_project(const Nav *n, RouteProjection *out)
{
    return maneuver_project_ahead(n,out,150);
}

int maneuver_project_ahead(const Nav *n, RouteProjection *out, float limit)
{
    if (!out || !has_path(n) || limit <= 0) return 0;
    Point a = vertex(n, n->leg);
    uint32_t last = n->route.count - 1;
    /* A stop, its access road and the next line can run parallel. Do not
       skip a transfer by snapping to a later ride or to its access walk. */
    for (unsigned j=0;j<n->route.ride_count;++j) {
        const RailRide *ride=n->route.rides+j;
        if (ride->last<=n->leg || ride->first>=ride->last || ride->last>last) continue;
        /* On the initial approach the first reliable fix may already
           be aboard. Between rides finish the walk before boarding. */
        last=j && n->leg<ride->first ? ride->first : ride->last;
        break;
    }
    float advanced = 0, best = FLT_MAX;
    /* A nearby parallel street or the other half of a loop can be closer
       than the current street. Only search a short distance along the path. */
    for (uint32_t i = n->leg; i < last; ++i) {
        Point b = vertex(n,i+1);
        float len = length(a,b);
        if (len > 0) {
            float dx = b.x - a.x, dy = b.y - a.y;
            float x = n->position.x - a.x, y = n->position.y - a.y;
            float start = i == n->leg ? n->leg_metres : 0;
            if (start > len) start = len;
            float stop = start + (limit - advanced);
            if (stop > len) stop = len;
            float s = (x*dx + y*dy) / len;
            if (s < start) s = start;
            if (s > stop || (stop == len && s > len - 0.001f)) s = stop;
            x -= dx * (s / len);
            y -= dy * (s / len);
            float error = x*x + y*y;
            if (error < best) {
                best = error;
                out->leg = s == len ? i+1 : i;
                out->leg_metres = s == len ? 0 : s;
                out->advanced = advanced + (s - start);
            }
            /* A fix rounded to whole map metres can be up to sqrt(0.5)
               metres from its segment. At a crossing a much later leg may
               fit the rounded point exactly. Prefer the first valid match. */
            if (stop < len || best <= 0.501f) break;
            advanced += len - start;
            if (advanced >= limit) break;
        }
        a = b;
    }
    if (best == FLT_MAX) {
        /* One vertex, or only duplicate vertices remaining. */
        *out = (RouteProjection){last, 0, 0, length(n->position,a)};
    } else {
        out->off_route = sqrtf(best);
    }
    return 1;
}

/* Y grows southwards, so positive heading changes are right turns. */
static float change(Point u, Point v)
{
    float dot = (float)u.x*v.x + (float)u.y*v.y;
    float cross = (float)u.x*v.y - (float)u.y*v.x;
    /* Ignore deviations below 3 degrees, common with rounded metre positions. */
    if (dot > 0 && fabsf(cross) < 0.05241f * dot) return 0;
    return atan2f(cross,dot) * 57.29578f;
}

enum { MIN_TURN = 42, MAX_SPAN = 28, MAX_GAP = 15 };

typedef struct {
    float angle, span, gap, at;
    uint32_t index;
} Bend;

static Maneuver instruction(Bend b)
{
    int type = fabsf(b.angle) >= 150 ? TURN_UTURN : b.angle > 0 ? TURN_RIGHT : TURN_LEFT;
    int m = (int)(b.at + 0.5f);
    return (Maneuver){type, m > 0 ? m : 1, b.index};
}

const RailRide *maneuver_station(const Route *route, Maneuver cue)
{
    if (cue.type!=TURN_BOARD && cue.type!=TURN_ALIGHT) return NULL;
    for (unsigned i=0;i<route->ride_count;++i) {
        const RailRide *ride=route->rides+i;
        if ((cue.type==TURN_BOARD ? ride->first : ride->last)==cue.index) return ride;
    }
    return NULL;
}

Maneuver maneuver_next(const Nav *n)
{
    if (!has_path(n) || n->ferry || n->result != ROUTED || n->crossing || n->gps_suspect || n->off_count || n->approaching ||
        (n->gps != MANUAL && n->gps != GPS_OK))
        return (Maneuver){0};
    uint32_t last = n->route.count - 1;
    if (n->arrived) return nav_transit(n) ? (Maneuver){0} : (Maneuver){TURN_ARRIVE, 0, last};

    RouteProjection pos = {n->leg, n->leg_metres, 0, 0};
    if (n->gps == GPS_OK) maneuver_project(n, &pos);
    if (pos.leg == last)
        return nav_transit(n) ? (Maneuver){0} : (Maneuver){TURN_ARRIVE, (int)(pos.off_route + 0.5f), last};

    /* A rail curve is not a pedestrian turn. Keep the look-ahead and
       the bend rewind strictly inside the current walking/cycling section. */
    uint32_t first=0;
    int boarding=0;
    for (unsigned k=0;k<n->route.ride_count;++k) {
        const RailRide *ride=n->route.rides+k;
        if (ride->first>=ride->last || ride->last>=n->route.count) continue;
        if (pos.leg>=ride->last) {
            first=ride->last;
            continue;
        }
        if (pos.leg<ride->first) {
            last=ride->first;
            boarding=1;
            break;
        }
        if (pos.leg==ride->first && pos.leg_metres==0 && !n->playing && n->gps==MANUAL)
            return (Maneuver){TURN_BOARD,0,ride->first};
        /* GPS at the boarding platform is not evidence that the passenger
           has boarded. Keep the departure visible during the wait. */
        if (n->gps==GPS_OK && ride->scheduled && n->fix.speed_kmh<=9) {
            unsigned platform=route_platform(&n->route,k);
            if (pos.leg<platform || (pos.leg==platform && pos.leg_metres<=20)) {
                float gap=length(n->position,vertex(n,platform));
                if (pos.leg<platform || gap<=25)
                    return (Maneuver){TURN_BOARD,gap<12 ? 0 : (int)(gap+0.5f),ride->first};
            }
        }
        float distance=-pos.leg_metres*route_scale(&n->route,pos.leg);
        for (uint32_t j=pos.leg;j<ride->last;++j)
            distance+=length(vertex(n,j),vertex(n,j+1))*route_scale(&n->route,j);
        return (Maneuver){TURN_ALIGHT,distance>0 ? (int)(distance+0.5f) : 0,ride->last};
    }

    /* Include the approach to a bend that the user is already traversing.
       This keeps a rounded corner from being announced again at each node. */
    uint32_t i = pos.leg;
    float d = -pos.leg_metres;
    if (pos.leg_metres <= MAX_GAP) {
        while (i>first) {
            float previous = length(vertex(n,i-1),vertex(n,i));
            d -= previous;
            --i;
            if (previous > MAX_GAP) break;
        }
    }
    Point prev = {0,0}, a = vertex(n,i), anchor = a;
    Bend bend = {0};
    for (; i < last; ++i) {
        /* Remove floating-point drift from rewinding over the approach. */
        if (i == pos.leg) d = -pos.leg_metres;
        Point b = vertex(n,i+1);
        Point v = {b.x-anchor.x, b.y-anchor.y};
        float len = length(a,b);
        a = b;
        /* A metre of rounding can turn a short jog into two right angles.
           Accumulate such segments for direction, still count their length. */
        float delta = 0;
        if (v.x <= -2 || v.x >= 2 || v.y <= -2 || v.y >= 2) {
            anchor = b;
            if (prev.x || prev.y) delta = change(prev,v);
            prev = v;
        }
        /* Accumulate a split corner only over a short, same-direction arc.
           Preserve two distinct sharp turns even on a short connecting road. */
        if (bend.angle && ((!bend.index && bend.span > MAX_SPAN) ||
                           bend.gap > MAX_GAP || delta*bend.angle < 0 ||
                           (fabsf(delta) >= 60 && fabsf(bend.angle) >= 60))) {
            if (bend.at > 0) return instruction(bend);
            bend = (Bend){0};
        }
        if (delta) {
            bend.gap = 0;
            /* A longer continuous arc is still one turn. Freeze its type
               after the local window instead of labelling it a U-turn. */
            if (bend.span <= MAX_SPAN) bend.angle += delta;
            if (!bend.index && fabsf(bend.angle) >= MIN_TURN) {
                bend.index = i;
                bend.at = d;
            }
        }
        /* Local lengths avoid cancellation at 15/28 m thresholds when
           the route origin moves by a fraction of a metre between frames. */
        if (bend.angle) {
            bend.span += len;
            bend.gap += len;
        }
        d += len;
    }
    if (bend.at > 0) return instruction(bend);
    if (boarding) return (Maneuver){TURN_BOARD,(int)(d+0.5f),last};
    if (nav_transit(n)) return (Maneuver){0};
    return (Maneuver){TURN_ARRIVE, (int)(d + 0.5f), last};
}
