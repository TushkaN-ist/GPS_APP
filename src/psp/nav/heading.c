#include "heading.h"
#include "nav.h"

#include <math.h>

static float normalize(float a)
{
    if (a < 0) a += 360;
    return a >= 360 ? a-360 : a;
}

static float difference(float a, float b)
{
    float d = a-b;
    return d > 180 ? d-360 : d < -180 ? d+360 : d;
}

static float bearing(float x, float y)
{
    /* Local map coordinates increase eastwards and southwards. */
    return normalize(atan2f(x,-y) * 57.2957795f);
}

/* Use a short chord ahead of the unrounded position. This damps tiny
   bends in the polyline and starts turning just before a sharp corner. */
static float road_bearing(const Nav *n, float fallback)
{
    if (n->result != ROUTED || n->leg >= n->route.count) return fallback;
    float left = n->mode == CAR ? 7 : n->mode == BIKE ? 4 : 3;
    Point a = nav_at(n,n->leg);
    float x = 0, y = 0;
    for (uint32_t i = n->leg+1; i < n->route.count && left > 0; ++i) {
        Point b = nav_at(n,i);
        float dx = b.x-a.x, dy = b.y-a.y;
        a = b;
        float len = sqrtf(dx*dx+dy*dy);
        float offset = i == n->leg+1 ? n->leg_metres : 0;
        if (len <= offset) continue;
        float step = fminf(left,len-offset);
        x += dx*(step/len);
        y += dy*(step/len);
        left -= step;
    }
    return x*x+y*y > 0.001f ? bearing(x,y) : fallback;
}

int heading_active(const Nav *n)
{
    return n->follow && !n->cursor && !n->arrived &&
           (n->playing || (n->gps != MANUAL && n->gps_locked));
}

int heading_moving(const Nav *n)
{
    return n->fix.speed_kmh >= (n->mode == CAR ? 4.0f : 1.8f) ||
           (n->fix.speed_kmh < 0 && n->heading.motion_fixes > 0);
}

void heading_fix(Nav *n)
{
    if (n->gps != GPS_OK || n->gps_suspect) return;
    Heading *h = &n->heading;
    float speed = n->fix.speed_kmh, course = n->fix.course;
    int moving = speed >= (n->mode == CAR ? 4.0f : 1.8f);
    int valid = course >= 0 && course < 360;
    if (!h->has_fix) {
        h->has_fix = 1;
        h->anchor = n->position;
        h->has_course = moving && valid;
        h->target = h->has_course ? course : 0;
        h->active = 0;
        return;
    }
    float x = n->position.x-h->anchor.x, y = n->position.y-h->anchor.y;
    float distance2 = x*x+y*y;
    /* A receiver may supply positions without speed. Wait for 12 m of
       net movement in this case, rather than following jitter at rest. */
    /* At 1 Hz this bridges short gaps between reliable bearings, even
       when the receiver reports no speed. Never override a reported stop. */
    if (speed >= 0) h->motion_fixes=0;
    else if (distance2 >= 12*12) h->motion_fixes=n->mode==FOOT ? 12 : 5;
    else if (h->motion_fixes) --h->motion_fixes;
    if (!moving && distance2 < 12*12) {
        if (h->active) h->target = h->angle;
        h->velocity = 0;
        return;
    }
    /* Accumulate small steps for a usable bearing, particularly on foot.
       A repeated fix cannot change the heading, even at nonzero speed. */
    if (distance2 < 3*3) return;
    h->anchor = n->position;
    h->has_course = 1;
    float observed = bearing(x,y);
    if (!moving || !valid || fabsf(difference(course,observed)) > 60) course = observed;
    if (fabsf(difference(course,h->target)) > 1.0f) h->target = course;
}

int heading_update(Nav *n, float seconds)
{
    Heading *h = &n->heading;
    if (!heading_active(n)) {
        int changed = h->active;
        h->active = 0;
        h->angle = h->velocity = 0;
        return changed;
    }
    /* A destination may be selected while stopped, after the first fix.
       Use its initial road only until movement supplies a true course. */
    if (n->playing || (!h->active && !h->has_course))
        h->target = road_bearing(n,h->target);
    if (!h->active) {
        h->active = 1;
        h->angle = h->target;
        h->velocity = 0;
        return 1;
    }
    if (seconds <= 0 || (!n->playing && (n->gps != GPS_OK || n->gps_suspect)))
        return 0;
    float error = difference(h->angle,h->target);
    if (error == 0 && h->velocity == 0) return 0;
    /* Exact critically damped response on the shortest arc. No frame-rate
       dependent blend factors; settle completely so idle GPS can sleep. */
    const float k = 8.0f;
    float dt = fminf(seconds,0.1f);
    float decay = expf(-k*dt);
    float change = (h->velocity+k*error)*dt;
    float old = h->angle;
    error = (error+change)*decay;
    h->velocity = (h->velocity-k*change)*decay;
    if (fabsf(error) < 0.05f && fabsf(h->velocity) < 0.5f)
        error = h->velocity = 0;
    h->angle = normalize(h->target+error);
    return old != h->angle;
}
