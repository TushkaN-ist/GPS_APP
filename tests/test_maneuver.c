#include "maneuver.h"

#include <assert.h>
#include <stdio.h>

static void check(const Nav *n, int type, int metres, uint32_t index)
{
    Maneuver m = maneuver_next(n);
    assert(m.type == type && m.metres == metres && m.index == index);
}

static void test_geometry(void)
{
    uint32_t ids[] = {0,1,2,3,4,5};
    Node nodes[] = {{0,0,0},{100,0,0},{100,-8,0},{120,-8,0},{120,0,0},{80,0,0}};
    Map m = {.node_count=6, .nodes=nodes};
    Nav n = {.map=&m, .route={.ids=ids,.count=6,.dm=0}, .result=ROUTED};
    check(&n,TURN_LEFT,100,1);
    n.leg_metres = 86;
    check(&n,TURN_LEFT,14,1);
    n.leg = 1;
    n.leg_metres = 0;
    check(&n,TURN_RIGHT,8,2);
    n.leg = 2;
    check(&n,TURN_RIGHT,20,3);
    n.leg = 3;
    check(&n,TURN_RIGHT,8,4);
    n.leg = 4;
    check(&n,TURN_ARRIVE,40,5);
    n.arrived = 1;
    check(&n,TURN_ARRIVE,0,5);

    n.arrived = 0;
    n.leg = 0;
    ids[2] = ids[0];
    n.route.count = 3;
    check(&n,TURN_UTURN,100,1);
    ids[2] = 2;

    /* A rounded right turn in four small bends is one manoeuvre. */
    Node arc[] = {{0,0,0},{50,0,0},{58,3,0},{64,9,0},{67,17,0},{67,60,0}};
    m.nodes = arc;
    n.route.count = 6;
    check(&n,TURN_RIGHT,59,2);
    n.leg = 1;
    check(&n,TURN_RIGHT,9,2);
    n.leg = 2;
    check(&n,TURN_ARRIVE,60,5);
    n.leg = 3;
    check(&n,TURN_ARRIVE,52,5);

    Node straight[] = {{0,0,0},{20,1,0},{20,1,0},{41,0,0},{61,1,0},{82,0,0}};
    m.nodes = straight;
    n.leg = 0;
    check(&n,TURN_ARRIVE,82,5);
    Node jog[] = {{0,0,0},{50,0,0},{50,1,0},{100,1,0}};
    m.nodes = jog;
    n.route.count = 4;
    check(&n,TURN_ARRIVE,101,3);

    /* Two changes of heading exactly 15 m apart must remain grouped
       regardless of fractional progress on the long approach. */
    Node split[] = {{0,0,0},{250,0,0},{262,9,0},{269,20,0}};
    m.nodes = split;
    for (int step = 0; step < 100; ++step) {
        n.leg_metres = step / 100.0f;
        Maneuver next = maneuver_next(&n);
        assert(next.type == TURN_RIGHT && next.index == 2);
    }
    n.leg_metres = 0;
    n.route.count = 1;
    check(&n,TURN_ARRIVE,0,0);
    n.route.count = 0;
    check(&n,TURN_NONE,0,0);
    check(NULL,TURN_NONE,0,0);
}

static void test_projection(void)
{
    uint32_t ids[] = {0,1,2,3,4};
    Node nodes[] = {{0,0,0},{0,0,0},{100,0,0},{100,80,0},{150,80,0}};
    Map m = {.node_count=5, .nodes=nodes};
    Nav n = {.map=&m, .route={.ids=ids,.count=5,.dm=0}, .result=ROUTED, .gps=GPS_OK};
    RouteProjection p;
    n.position = (Point){32,4};
    check(&n,TURN_RIGHT,68,2);
    assert(maneuver_project(&n,&p));
    assert(p.leg == 1 && p.leg_metres == 32 && p.advanced == 32 && p.off_route == 4);

    /* A noisy fix just behind the last known progress must not rewind. */
    n.leg = 1;
    n.leg_metres = 40;
    check(&n,TURN_RIGHT,60,2);
    assert(maneuver_project(&n,&p) && p.advanced == 0 && p.leg_metres == 40);

    n.position = (Point){100,0};
    check(&n,TURN_LEFT,80,3);
    n.position = (Point){103,18};
    check(&n,TURN_LEFT,62,3);
    assert(maneuver_project(&n,&p));
    assert(p.leg == 2 && p.leg_metres == 18 && p.advanced == 78 && p.off_route == 3);

    n.position = (Point){150,80};
    assert(maneuver_project(&n,&p) && p.advanced == 150 && p.off_route == 40);
    n.leg = p.leg;
    n.leg_metres = p.leg_metres;
    assert(maneuver_project(&n,&p) && p.leg == 4 && p.leg_metres == 0 && p.advanced == 40);
    check(&n,TURN_ARRIVE,0,4);
    n.gps = OUTSIDE;
    check(&n,TURN_NONE,0,0);
    n.gps = SEARCHING;
    check(&n,TURN_NONE,0,0);
    n.gps = GPS_ERROR;
    check(&n,TURN_NONE,0,0);
    n.gps = MANUAL;
    n.result = NO_ROUTE;
    check(&n,TURN_NONE,0,0);
}

static void test_rail(void)
{
    uint32_t ids[]={0,1,2,3,4,5,6,7,8};
    Point points[]={{0,0},{80,0},{80,40},{90,40},{90,140},{80,140},{80,150},{90,150},{90,250}};
    RailRide rides[]={
        {.first=2,.last=5,.type=1,.name="A",.to="B"},
        {.first=5,.last=6,.type=2,.name="B",.to="C"}
    };
    Map map={0};
    Nav n={.map=&map,.mode=FOOT,.result=ROUTED,.playing=1,
           .route={.ids=ids,.points=points,.count=9,.rides=rides,.ride_count=1}};
    check(&n,TURN_RIGHT,80,1);
    n.leg=1;
    n.leg_metres=5;
    check(&n,TURN_BOARD,35,2);
    assert(maneuver_station(&n.route,maneuver_next(&n))==rides);
    n.leg=2;
    n.leg_metres=0;
    check(&n,TURN_ALIGHT,120,5);
    n.leg=3;
    n.leg_metres=12;
    check(&n,TURN_ALIGHT,98,5);
    n.leg=4;
    n.leg_metres=0;
    check(&n,TURN_ALIGHT,10,5);
    n.leg=5;
    /* A 90 degree bend between the tracks and the footway isn't a
       turn. The first actual street corner is ten metres further on. */
    check(&n,TURN_LEFT,10,6);
    n.route.ride_count=2;
    check(&n,TURN_ALIGHT,10,6);
    assert(maneuver_station(&n.route,maneuver_next(&n))==rides+1);
    n.playing=0;
    check(&n,TURN_BOARD,0,5);
    assert(maneuver_station(&n.route,maneuver_next(&n))==rides+1);
    n.leg=6;
    check(&n,TURN_RIGHT,10,7);
    n.gps=GPS_OK;
    n.leg=1;
    n.position=(Point){90,60};
    check(&n,TURN_ALIGHT,90,5);
    n.gps_suspect=1;
    check(&n,TURN_NONE,0,0);
    n.gps_suspect=0;
    n.gps=MANUAL;
    n.leg=7;
    check(&n,TURN_ARRIVE,100,8);
}

static void test_demo(void)
{
    Map m;
    Nav n;
    assert(map_open(&m,"tests/fixtures/maps/tolyatti/map.bin"));
    nav_init(&n,&m);
    for (unsigned mode = CAR; mode <= BIKE; mode <<= 1) {
        assert(n.mode == mode && n.result == ROUTED);
        Maneuver last = maneuver_next(&n);
        assert(last.type == TURN_LEFT && last.metres == 50);
        nav_play(&n);
        unsigned turns = 0;
        /* Travel at 1 m per test step. Do not lose or reannounce turns. */
        while (n.playing) {
            nav_advance(&n,1.0f/55);
            Maneuver current = maneuver_next(&n);
            if (current.index == last.index) {
                assert(current.type == last.type && current.metres <= last.metres);
            } else {
                assert(current.index > last.index && last.metres == 1);
                if (!turns) assert(current.type == TURN_RIGHT && current.metres == 64);
                ++turns;
            }
            last = current;
        }
        assert(last.type == TURN_ARRIVE && last.metres == 0 && turns > 1);
        printf("Mode %u: %u turns, arrival.\n",mode,turns);
        nav_mode(&n);
    }
    route_free(&n.route);
    map_close(&m);
}

int main(void)
{
    test_geometry();
    test_projection();
    test_rail();
    test_demo();
    puts("Maneuver tests passed.");
    return 0;
}
