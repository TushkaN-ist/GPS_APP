#include "reacquire.h"

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>

static GpsReport fix(float speed)
{
    return (GpsReport){
        .state=GPS_WORKING, .quality=1, .mode=2, .used=6, .hdop=1.3f,
        .speed_valid=speed >= 0, .fix={.satellites=9,.speed_kmh=speed,.course=-1}
    };
}

static int sample(Reacquire *r, unsigned mode, GpsReport *g, int t, int x, int y)
{
    g->utc = (86397+t)%86400; /* Cross midnight and a local counter wrap. */
    return reacquire_update(r,mode,(Point){x,10000+y},g,UINT_MAX-3u+(unsigned)t);
}

static void movement(void)
{
    static const struct {
        unsigned mode;
        float speed;
        int dx, dy, accepted;
    } cases[] = {
        {CAR,36,6,-8,6}, {CAR,18,5,0,8}, {BIKE,14.4f,0,4,8},
        {FOOT,3.6f,-1,0,9}, {FOOT,7.2f,0,2,8},
        {CAR,-1,10,0,8}, {BIKE,-1,-4,0,8}, {FOOT,-1,0,2,8}
    };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); ++i) {
        Reacquire r = {0};
        GpsReport g = fix(cases[i].speed);
        for (int t = 0; t <= cases[i].accepted; ++t) {
            int x = cases[i].dx*t, y = cases[i].dy*t;
            assert(sample(&r,cases[i].mode,&g,t,x,y) == (t == cases[i].accepted));
            assert(!r.stable && r.count == t+1 && r.last.x == x && r.last.y == y+10000);
        }
    }

    /* A missing second is fine if both clocks and displacement agree. */
    Reacquire r = {0};
    GpsReport g = fix(36);
    g.hdop = NAN;
    g.used = 0;
    for (int t = 0; t <= 6; ++t) {
        if (t == 3) continue;
        assert(sample(&r,CAR,&g,t,10*t,t%3-1) == (t == 6));
    }
}

static void stopped(void)
{
    /* A distant fixed point cannot earn automatic acceptance by lingering,
       even with apparently valid speed and an advancing clock. */
    Reacquire r = {0};
    GpsReport g = fix(36);
    for (int t = 0; t < 1200; ++t) {
        assert(!sample(&r,CAR,&g,t,100+t%5,0));
        assert(!r.stable);
    }

    /* Tens of metres of scatter at rest: only manual confirmation. */
    g = fix(0);
    r = (Reacquire){0};
    for (int t = 0; t < 120; ++t) {
        assert(!sample(&r,FOOT,&g,t,(t%3-1)*15,(t%3-1)*6));
        assert(r.stable == (t >= 8));
        assert(r.count <= 11);
    }
    assert(!sample(&r,FOOT,&g,120,100,0) && !r.stable && r.count == 1);

    /* A true departure after a long stop should qualify on recent motion. */
    g = fix(-1);
    r = (Reacquire){0};
    for (int t = 0; t < 50; ++t) assert(!sample(&r,CAR,&g,t,0,0));
    assert(r.stable);
    g = fix(36);
    int accepted = 0;
    for (int t = 50; t < 60 && !accepted; ++t) {
        accepted = sample(&r,CAR,&g,t,10*(t-49),0);
        assert(!r.stable && (!accepted || t >= 54));
    }
    assert(accepted);
}

static void inconsistent(void)
{
    Reacquire r = {0};
    GpsReport g = fix(36);
    /* A chance run of points trending southwest in a 30 m cloud. */
    const Point noise[] = {
        {11,11},{12,-11},{-5,4},{11,9},{14,15},{3,2},
        {2,-1},{-2,-5},{-12,0},{-14,-1},{-15,-7}
    };
    for (int t = 0; t < 11; ++t)
        assert(!sample(&r,CAR,&g,t,noise[t].x,noise[t].y));
    r = (Reacquire){0};
    for (int t = 0; t < 60; ++t) {
        int x = (t%2 ? 10 : 0);
        assert(!sample(&r,CAR,&g,t,x,0));
    }
    /* Repeated corrections, even with a large net displacement. */
    r = (Reacquire){0};
    for (int t = 0; t < 100; ++t)
        assert(!sample(&r,CAR,&g,t,t*10+(t%2)*18,0));
    r = (Reacquire){0};
    for (int t = 0; t < 100; ++t)
        assert(!sample(&r,CAR,&g,t,10000*(t%2),0));
    assert(r.count == 1);
    r = (Reacquire){0};
    for (int t = 0; t < 30; ++t)
        assert(!sample(&r,CAR,&g,t,t+(t>=5 ? 43 : 0),0));

    /* A reported stop, a slow drift, and a speed far below the observed
       displacement must not acquire even a perfectly straight track. */
    const float speeds[] = {0,-1,5};
    for (int i = 0; i < 3; ++i) {
        r = (Reacquire){0};
        g = fix(speeds[i]);
        for (int t = 0; t < 100; ++t) {
            int x = i == 1 ? t : t*10;
            assert(!sample(&r,CAR,&g,t,x,0));
        }
    }
    r = (Reacquire){0};
    g = fix(-1);
    for (int t = 0; t < 60; ++t) assert(!sample(&r,FOOT,&g,t,t,0));
    r = (Reacquire){0};
    for (int t = 0; t < 60; t += 2) assert(!sample(&r,FOOT,&g,t,t,0));
    r = (Reacquire){0};
    for (int t = 0; t < 60; ++t) assert(!sample(&r,BIKE,&g,t,30*t,0));
}

static void time_and_signal(void)
{
    Reacquire r = {0};
    GpsReport g = fix(36);
    for (int kind = 0; kind < 4; ++kind) {
        r = (Reacquire){0};
        for (int t = 0; t < 60; ++t) {
            g.utc = kind == 0 ? 123 : kind == 1 ? 600-t : kind == 2 ? t*2 : t;
            unsigned now = kind == 3 ? 77 : (unsigned)t;
            assert(!reacquire_update(&r,CAR,(Point){t*10,10000},&g,now));
            assert(!r.stable);
        }
    }
    r = (Reacquire){0};
    for (int t = 0; t < 6; ++t) assert(!sample(&r,CAR,&g,t,t*10,0));
    assert(!sample(&r,CAR,&g,20,200,0) && r.count == 1);
    assert(!sample(&r,BIKE,&g,21,210,0) && r.count == 1);

    for (int i = 0; i < 10; ++i) {
        r = (Reacquire){0};
        g = fix(0);
        for (int t = 0; t <= 8; ++t) assert(!sample(&r,CAR,&g,t,0,0));
        assert(r.stable);
        g.utc = 6;
        switch (i) {
        case 0: g.hdop = 8; break;
        case 1: g.used = 2; break;
        case 2: g.quality = 0; break;
        case 3: g.mode = 0; break;
        case 4: g.utc = -1; break;
        case 5: g.utc = 86400; break;
        case 6: g.fix.speed_kmh = NAN; break;
        case 7: g.fix.speed_kmh = 240; break;
        case 8: g.fix.satellites = 2; break;
        case 9: g.state = GPS_BUSY; break;
        }
        assert(!reacquire_update(&r,CAR,(Point){0,10000},&g,6));
        assert(!r.count && !r.stable);
    }
    g = fix(36);
    assert(!sample(&r,FOOT,&g,0,0,0) && !r.count);
    assert(!reacquire_update(&r,0,(Point){0},&g,0) && !r.count);
    assert(!reacquire_update(&r,CAR,(Point){0},NULL,0));
    assert(!reacquire_update(NULL,CAR,(Point){0},&g,0));
}

static void route_motion(void)
{
    /* A shortcut for use with a separate route projection. At three
       seconds none of these tracks qualifies for unconditional adoption. */
    static const struct {
        unsigned mode;
        float speed;
        int metres;
    } cases[] = {
        {CAR,21.6f,18}, {BIKE,12,10}, {FOOT,7.2f,6},
        {CAR,-1,30}, {BIKE,-1,16}, {FOOT,-1,10}
    };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); ++i) {
        for (int short_by = 0; short_by <= 1; ++short_by) {
            Reacquire r = {0};
            GpsReport g = fix(cases[i].speed);
            for (int t = 0; t <= 3; ++t) {
                int x = (cases[i].metres-short_by)*t/3;
                assert(!sample(&r,cases[i].mode,&g,t,-x,0));
                assert(reacquire_moving(&r) == (t == 3 && !short_by));
            }
        }
    }

    GpsReport g = fix(36);
    Reacquire r = {0};
    assert(!reacquire_moving(NULL));
    for (int t = 0; t <= 4; ++t) {
        if (t == 2) continue;
        assert(!sample(&r,CAR,&g,t,0,10*t));
        assert(reacquire_moving(&r) == (t == 4));
    }
    /* A single pause, reversal or sideways hop invalidates the shortcut. */
    const Point bad[] = {{10,0},{5,0},{20,15},{29,0}};
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
        r = (Reacquire){0};
        for (int t = 0; t <= 3; ++t) {
            Point p = t == 2 ? bad[i] : (Point){10*t,0};
            assert(!sample(&r,CAR,&g,t,p.x,p.y));
        }
        assert(!reacquire_moving(&r));
    }

    for (int kind = 0; kind < 4; ++kind) {
        r = (Reacquire){0};
        for (int t = 0; t <= 5; ++t) {
            g = fix(36);
            if (t == 1) {
                if (kind == 0) g.hdop = 3.5f;
                if (kind == 1) g.used = 3;
                if (kind == 2) { g.hdop = NAN; g.used = 0; }
                if (kind == 3) g.fix.speed_kmh = 0;
            }
            assert(!sample(&r,CAR,&g,t,10*t,0));
            assert(reacquire_moving(&r) == (t == 5));
        }
    }
    /* Only the four latest points count after an extended stop. */
    r = (Reacquire){0};
    for (int t = 0; t < 30; ++t) {
        assert(!sample(&r,CAR,&g,t,0,0));
        assert(!reacquire_moving(&r));
    }
    for (int t = 30; t <= 32; ++t) {
        assert(!sample(&r,CAR,&g,t,10*(t-29),0));
        assert(reacquire_moving(&r) == (t == 32));
    }
    assert(!sample(&r,CAR,&g,42,130,0) && !reacquire_moving(&r));

    /* Each return leg has three perfectly even forward steps, but the
       preceding jump backwards identifies a repeated excursion. */
    r = (Reacquire){0};
    for (int t = 0; t < 100; ++t) {
        assert(!sample(&r,CAR,&g,t,10*((t+3)%4),0));
        assert(!reacquire_moving(&r));
    }
}

int main(void)
{
    movement();
    stopped();
    inconsistent();
    time_and_signal();
    route_motion();
    puts("GPS reacquisition tests passed.");
    return 0;
}
