#include "nav.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static void settle(Nav *n, float expected)
{
    for (int i = 0; i < 120; ++i) heading_update(n,1.0f/60);
    assert(!heading_update(n,1.0f/60));
    assert(fabsf(n->heading.angle-expected) < 0.01f);
}

static void test_demo(void)
{
    Node nodes[] = {{0,0,0},{0,0,0},{0,-20,0},{20,-20,0},{20,0,0}};
    uint32_t ids[] = {0,1,2,3,4};
    Map map = {.nodes=nodes, .node_count=5};
    Nav n = {.map=&map, .route={.ids=ids,.count=5,.dm=600}, .mode=CAR, .result=ROUTED,
             .playing=1, .follow=1};
    assert(heading_update(&n,0) && n.heading.angle == 0);
    n.leg = 1;
    n.leg_metres = 17;
    assert(heading_update(&n,0.05f));
    assert(n.heading.angle > 0 && n.heading.angle < 10);
    float paused = n.heading.angle;
    assert(!heading_update(&n,0) && n.heading.angle == paused);
    n.leg = 2;
    n.leg_metres = 0;
    settle(&n,90);
    n.leg = 3;
    settle(&n,180);
    n.arrived = 1;
    assert(!heading_active(&n) && heading_update(&n,0) && n.heading.angle == 0);

    /* A one-metre kink should not determine the entire initial view. */
    nodes[1].x = 1;
    n.leg = n.arrived = 0;
    assert(heading_update(&n,0));
    assert(n.heading.angle < 10);
    nav_pan(&n,1,0);
    assert(heading_update(&n,0) && !heading_active(&n) && n.heading.angle == 0);
}

static void test_gps(void)
{
    Nav n = {.follow=1, .mode=CAR, .gps=GPS_OK, .gps_locked=1};
    n.fix = (GpsFix){.speed_kmh=36, .course=359};
    heading_fix(&n);
    assert(heading_update(&n,0) && n.heading.angle == 359);
    n.position.y -= 10;
    n.fix.course = 1;
    heading_fix(&n);
    assert(heading_update(&n,0.1f));
    assert(n.heading.angle > 359 && n.heading.angle < 360);
    settle(&n,1);
    n.position.y -= 10;
    n.fix.course = 359;
    heading_fix(&n);
    assert(heading_update(&n,0.1f));
    assert(n.heading.angle < 1 && n.heading.angle > 0);
    settle(&n,359);

    /* A missing or inconsistent course uses the observed displacement. */
    n.fix.course = -1;
    n.position.x += 10;
    heading_fix(&n);
    Nav slow = n;
    for (int i = 0; i < 5; ++i) heading_update(&slow,0.1f);
    for (int i = 0; i < 30; ++i) heading_update(&n,1.0f/60);
    assert(fabsf(n.heading.angle-slow.heading.angle) < 0.01f);
    float last = n.heading.angle;
    n.gps_suspect = 1;
    assert(heading_active(&n) && !heading_update(&n,0.1f));
    n.gps_suspect = 0;
    n.gps = SEARCHING;
    assert(heading_active(&n) && !heading_update(&n,0.1f));
    assert(n.heading.angle == last);
    n.gps = GPS_OK;
    settle(&n,90);
    n.fix.course = 0;
    n.position.y += 10;
    heading_fix(&n);
    settle(&n,180);

    /* Stale fixes and a drifting course at rest cannot spin the map. */
    n.fix.course = 270;
    heading_fix(&n);
    assert(!heading_update(&n,0.1f));
    n.position.x -= 4;
    n.fix.speed_kmh = 0;
    heading_fix(&n);
    settle(&n,180);
    n.follow = 0;
    assert(heading_update(&n,0) && n.heading.angle == 0);
    n.follow = 1;
    assert(heading_update(&n,0) && n.heading.angle == 180);

    /* Movement with no reported speed still gives a bearing. */
    n.fix.course = -1;
    n.position.x -= 11;
    heading_fix(&n);
    settle(&n,270);
    for (int i = 0; i < 3; ++i) {
        n.position.y -= 4;
        heading_fix(&n);
        if (i < 2) assert(!heading_update(&n,0.1f));
    }
    settle(&n,0);
}

static void test_departure(void)
{
    Nav n = {.gps=GPS_OK, .gps_locked=1, .mode=CAR};
    heading_fix(&n);
    assert(!heading_update(&n,0));
    Node nodes[] = {{0,0,0},{-20,0,0}};
    Map map = {.nodes=nodes, .node_count=2};
    uint32_t ids[] = {0,1};
    n.map = &map;
    n.route = (Route){.ids=ids,.count=2,.dm=200};
    n.result = ROUTED;
    n.follow = 1;
    assert(heading_update(&n,0) && n.heading.angle == 270);
    n.position.y -= 15;
    heading_fix(&n);
    settle(&n,0);
    n.follow = 0;
    heading_update(&n,0);
    n.follow = 1;
    assert(heading_update(&n,0) && n.heading.angle == 0);
}

static void test_routes(void)
{
    Map map;
    Nav n;
    assert(map_open(&map,"tests/fixtures/maps/tolyatti/map.bin"));
    nav_init(&n,&map);
    for (unsigned mode = CAR; mode <= BIKE; mode <<= 1) {
        assert(!heading_active(&n));
        nav_play(&n);
        assert(heading_update(&n,0));
        assert(n.heading.angle > 45 && n.heading.angle < 135);
        while (n.playing) {
            float prev = n.heading.angle;
            nav_advance(&n,1.0f/30);
            heading_update(&n,1.0f/30);
            assert(n.heading.angle >= 0 && n.heading.angle < 360);
            float delta = fabsf(n.heading.angle-prev);
            if (n.playing) assert(fminf(delta,360-delta) < 30);
        }
        assert(!heading_active(&n) && n.heading.angle == 0);
        nav_mode(&n);
    }
    route_free(&n.route);
    map_close(&map);
}

int main(void)
{
    test_demo();
    test_gps();
    test_departure();
    test_routes();
    puts("Heading tests passed.");
    return 0;
}
