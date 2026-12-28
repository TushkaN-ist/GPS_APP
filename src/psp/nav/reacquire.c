#include "reacquire.h"

#include <math.h>
#include <string.h>

static int speed_limit(unsigned mode)
{
    return mode == CAR ? 55 : mode == BIKE ? 18 : mode == FOOT ? 6 : 0;
}

static int usable(const GpsReport *g, int max_speed)
{
    if (!g || g->state != GPS_WORKING || g->utc < 0 || g->utc >= 86400 ||
        g->quality < 1 || g->quality > 2 || g->mode < 1 || g->mode > 2)
        return 0;

    /* Some receivers omit HDOP or the satellite usage flags. An omitted
       value is different from an explicitly poor measurement. */
    if (!isnan(g->hdop) && (g->hdop < 0 || g->hdop > 4)) return 0;
    if (g->used && (g->used < 3 || g->used > GPS_MAX_SV)) return 0;
    if (g->fix.satellites && (g->fix.satellites < 3 || g->fix.satellites > GPS_MAX_SV))
        return 0;
    return !g->speed_valid || (isfinite(g->fix.speed_kmh) &&
           g->fix.speed_kmh >= 0 && g->fix.speed_kmh <= max_speed*3.6f);
}

static float length(float x, float y)
{
    return sqrtf(x*x+y*y);
}

/* Bound the whole cloud, not just the distance from the preceding fix.
   Compare the first and last three readings to tolerate noisy endpoints
   while keeping sustained drift out of the manual confirmation prompt. */
static int stationary(const ReacquireSample *s, int n)
{
    Point lo = s->p, hi = lo;
    int known = 0;
    for (int i = 0; i < n; ++i) {
        if (s[i].speed > 65) return 0;
        known += s[i].speed >= 0;
        Point p = s[i].p;
        if (p.x < lo.x) lo.x = p.x;
        if (p.x > hi.x) hi.x = p.x;
        if (p.y < lo.y) lo.y = p.y;
        if (p.y > hi.y) hi.y = p.y;
    }
    if (length(hi.x-lo.x,hi.y-lo.y) > 40) return 0;
    int dx = 0, dy = 0;
    for (int i = 0; i < 3; ++i) {
        dx += s[n-1-i].p.x - s[i].p.x;
        dy += s[n-1-i].p.y - s[i].p.y;
    }
    return length(dx,dy) <= 3 * (known*2 >= n ? 14 : 5);
}

static int moving(const ReacquireSample *s, int n, int elapsed, unsigned mode, int quick)
{
    int known = 0, slow = 0, sum = 0;
    int threshold = mode == CAR ? 110 : mode == BIKE ? 80 : 65;
    for (int i = 0; i < n; ++i) {
        if (s[i].speed < 0) continue;
        ++known;
        sum += s[i].speed;
        if (s[i].speed < threshold) ++slow;
    }
    if ((quick && slow) || slow*3 > known || (s[n-1].speed >= 0 && s[n-1].speed < threshold))
        return 0;

    int max_speed = speed_limit(mode);
    float dx = s[n-1].p.x - s[0].p.x, dy = s[n-1].p.y - s[0].p.y;
    float net = length(dx,dy);
    /* A short run within a typical scatter cloud can look like motion
       by chance. Only a longer baseline permits a six-second decision. */
    if ((!quick && elapsed < 8 && net < 48) || net > max_speed*elapsed + 3) return 0;
    if (known*3 >= n*2) {
        /* Compare observed displacement with the independent GPS speed.
           Neither high reported speed nor a single large step is enough. */
        int minimum = mode == CAR ? 25 : mode == BIKE ? 16 : 9;
        if (quick) minimum = mode == CAR ? 18 : mode == BIKE ? 10 : 6;
        float expected = sum * .01f * elapsed / known;
        if (net < minimum || net < .66f*expected-2 || net > 1.6f*expected+3) return 0;
    } else {
        /* Without speed, require more time and a longer baseline. */
        int minimum = mode == CAR ? 40 : mode == BIKE ? 25 : 16;
        if (quick) minimum = mode == CAR ? 30 : mode == BIKE ? 16 : 10;
        if ((!quick && elapsed < 8) || net < minimum) return 0;
    }

    /* Measure progress along the overall displacement. Require it at
       both ends of the window, with no dominant hop or large reversal. */
    float path = 0, first = 0, last = 0;
    int forward = 0, third = (n-1)/3;
    for (int i = 1; i < n; ++i) {
        float x = s[i].p.x - s[i-1].p.x, y = s[i].p.y - s[i-1].p.y;
        float step = length(x,y);
        float along = (x*dx+y*dy)/net;
        float expected = net*s[i].gps_dt/elapsed;
        if (step > max_speed*s[i].gps_dt+4) return 0;
        if (quick) {
            /* With just three steps, all must advance at a comparable
               rate. Reject sideways wobble, a stop or a single large hop. */
            if (along < .5f*expected || along > 1.5f*expected || step > 1.24f*along)
                return 0;
        } else if (along < -2 || step > .5f*net+1) return 0;
        path += step;
        if (i <= third) first += along;
        if (i >= n-third) last += along;
        if (along >= .2f*expected) ++forward;
    }
    if (quick) return path <= 1.12f*net;
    return forward*3 >= 2*(n-1) && path <= (mode == FOOT ? 1.8f : 1.5f)*net &&
           first >= .12f*net && last >= .12f*net;
}

int reacquire_moving(const Reacquire *r)
{
    if (!r || r->count < 4 || r->good < 4 || r->stable) return 0;
    const ReacquireSample *s = r->sample+r->count-4;
    int elapsed = s[1].gps_dt+s[2].gps_dt+s[3].gps_dt;
    int wall = s[1].local_dt+s[2].local_dt+s[3].local_dt;
    if (elapsed < 3 || wall < 3 || elapsed > wall+1 || wall > elapsed+1 ||
        !moving(s,4,elapsed,r->mode,1)) return 0;

    /* Reject the forward half of a repeated back-and-forth excursion.
       Earlier points may veto a shortcut, but never establish motion. */
    float dx = s[3].p.x-s[0].p.x, dy = s[3].p.y-s[0].p.y;
    float net = length(dx,dy);
    for (int i = 0; i < r->count-4; ++i) {
        Point p = r->sample[i].p;
        float ahead = (p.x-s[0].p.x)*dx + (p.y-s[0].p.y)*dy;
        if (ahead > net*(.15f*net+1)) return 0;
    }
    return 1;
}

int reacquire_update(Reacquire *r, unsigned mode, Point candidate,
                     const GpsReport *g, unsigned seconds)
{
    if (!r) return 0;
    int max_speed = speed_limit(mode);
    if (!max_speed || !usable(g,max_speed)) {
        *r = (Reacquire){0};
        return 0;
    }

    int speed = g->speed_valid ? (int)(g->fix.speed_kmh*(100/3.6f)+.5f) : -1;
    unsigned local = seconds - r->seconds;
    int dt = (g->utc - r->utc + 86400) % 86400;
    if (r->count) {
        float step = length(candidate.x-r->last.x,candidate.y-r->last.y);
        int limit = max_speed*dt + 6;
        /* A stationary receiver can wander tens of metres, especially
           on foot. Only the manual test can admit such short-range noise. */
        if (speed <= 65 && limit < 40) limit = 40;
        if (mode != r->mode || !local || local > 3 || !dt || dt > 3 ||
            dt > (int)local+1 || dt+1 < (int)local || step > limit) r->count = 0;
    }
    if (r->count == (int)(sizeof(r->sample)/sizeof(*r->sample))) {
        --r->count;
        memmove(r->sample,r->sample+1,r->count*sizeof(*r->sample));
    }
    if (!r->count) {
        r->good = 0;
        dt = 0;
        local = 0;
    }
    /* A short window also needs positive evidence of signal quality. */
    int hdop = g->hdop > 0;
    if ((!hdop && !g->used) || (hdop && g->hdop > 3) || (g->used && g->used < 4))
        r->good = 0;
    else if (r->good < 4) ++r->good;
    r->sample[r->count++] = (ReacquireSample){candidate,speed,dt,local};
    r->last = candidate;
    r->seconds = seconds;
    r->mode = mode;
    r->utc = g->utc;
    r->stable = 0;

    /* Use both clocks. A repeated or accelerated GPS timestamp cannot
       manufacture eight seconds of observations. Try recent suffixes so
       that starting to move after a long stop does not require a reset. */
    int elapsed = 0, wall = 0;
    for (int i = r->count-2; i >= 0; --i) {
        elapsed += r->sample[i+1].gps_dt;
        wall += r->sample[i+1].local_dt;
        int n = r->count-i;
        if (n < 5 || elapsed < 6 || wall < 6 || elapsed > wall+1 || wall > elapsed+1)
            continue;
        if (elapsed >= 8 && wall >= 8 && stationary(r->sample+i,n)) {
            r->stable = 1;
            return 0;
        }
        if (elapsed <= 10 && wall <= 10 && moving(r->sample+i,n,elapsed,mode,0))
            return 1;
    }
    return 0;
}
