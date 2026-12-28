#include "nav.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The demo follows 0 -> 1 -> 2. Only pedestrians can take 1 -> 3
   directly. Nonzero endpoints make any accidental default pin visible. */
enum { ALL = CAR | FOOT | BIKE, BOTH = ALL | (ALL << 4) };
static Node nodes[] = {{20,30,0}, {120,30,1}, {420,30,3}, {420,230,4}, {0,0,4}};
static Edge edges[] = {{1,1000,ALL,0}, {2,3000,ALL,0}, {3,3606,FOOT,0}, {3,2000,ALL,0}};
static uint8_t access[] = {ALL, BOTH, BOTH, ALL << 4};
static Map map = {
    .lat=53.536, .lon=49.41, .m_per_lon=66123,
    .nodes=nodes, .edges=edges, .access=access, .node_count=4, .edge_count=4,
    .demo={{20,30},{420,30}}
};
static const Point start = {120,30}, goal = {420,230}, place = {180,160};

static int same(Point a, Point b)
{
    return a.x==b.x && a.y==b.y;
}

static void no_route(const Nav *n, int plan)
{
    assert(n->plan==plan && n->result==(n->gps_pending ? WAITING_GPS : MAP_ONLY));
    assert(n->start==-1 && n->end==-1);
    assert(!n->route.ids && !n->route.points && !n->route.bounds && !n->route.count);
    assert(!n->playing && !n->arrived && !n->leg && !n->leg_metres && !n->travelled);
    assert(!n->approaching && !n->rerouted && n->notice==NOTICE_NONE);
}

static void test_points(void)
{
    Nav n;
    nav_init_map(&n,&map);
    no_route(&n,BROWSE);
    assert(n.mode==CAR && n.gps==MANUAL && n.cursor && !n.follow);
    assert(same(n.center,map.demo[0]) && !n.destination[0] && !n.place_name[0]);
    unsigned version=n.route_version;
    nav_show_place(&n,place,"Park");
    nav_set_mode(&n,FOOT);
    nav_overview(&n);
    no_route(&n,BROWSE);
    assert(n.mode==FOOT && n.route_version==version && same(n.center,place));
    assert(same(n.place,place) && !strcmp(n.place_name,"Park") && !n.destination[0]);

    n.center=start;
    nav_set(&n,0);
    no_route(&n,ORIGIN_ONLY);
    assert(same(n.from,start) && !n.place_name[0]);
    nav_pan(&n,12,4);
    nav_play(&n); /* Revisit the only pin instead of loading the demo. */
    no_route(&n,ORIGIN_ONLY);
    assert(same(n.center,start));
    n.center=goal;
    nav_set(&n,1);
    assert(n.plan==TRIP && n.result==ROUTED && n.start==1 && n.end==3);
    assert(n.route.count==2 && n.route.dm==3606);
    nav_set_mode(&n,BIKE);
    assert(n.mode==BIKE && n.route.count==3 && n.route.ids[1]==2 && n.route.dm==5000);
    nav_set_mode(&n,MAP_CHOICE);
    no_route(&n,BROWSE);
    assert(n.mode==BIKE && n.cursor && !n.follow);

    n.center=map.demo[1];
    nav_set(&n,1);
    no_route(&n,GOAL_ONLY);
    n.center=goal;
    nav_set(&n,1);
    nav_set_mode(&n,CAR);
    nav_play(&n);
    no_route(&n,GOAL_ONLY);
    assert(same(n.to,goal) && same(n.center,goal));
    n.center=start;
    nav_set(&n,0);
    assert(n.plan==TRIP && n.result==ROUTED && n.start==1 && n.end==3);
    assert(n.route.count==3 && same(n.from,start) && same(n.to,goal));
    route_free(&n.route);
}

static void test_demo(void)
{
    Nav n;
    nav_init_map(&n,&map);
    nav_show_place(&n,place,"Park");
    nav_play(&n);
    assert(n.playing && n.follow && !n.place_name[0] && n.result==ROUTED);
    assert(same(n.from,map.demo[0]) && same(n.to,map.demo[1]));
    nav_advance(&n,1);
    assert(n.travelled>0 && nav_has_position(&n));
    nav_clear_trip(&n);
    no_route(&n,BROWSE);
    assert(!nav_has_position(&n) && !n.follow && n.cursor);

    nav_address(&n,start,"Home",0);
    no_route(&n,ORIGIN_ONLY);
    nav_address(&n,goal,"Office",1);
    assert(n.result==ROUTED && n.address_start);
    unsigned version=n.route_version;
    nav_show_place(&n,place,"Park");
    assert(n.route_version==version && n.result==ROUTED && same(n.to,goal));
    assert(!strcmp(n.destination,"Office") && !strcmp(n.place_name,"Park"));
    nav_clear_trip(&n);
    no_route(&n,BROWSE);
    assert(!n.address_start && !n.destination[0] && !n.place_name[0] && same(n.center,place));
}

static void report(Nav *n, Point p, unsigned seconds)
{
    GeoPoint geo=map_coordinates(&map,p);
    GpsReport r={.state=GPS_WORKING, .quality=1, .mode=2, .utc=(int)seconds,
                 .fix={.lat=geo.lat,.lon=geo.lon,.course=90,.satellites=7}};
    nav_report(n,1,&r,seconds);
    assert(n->gps==GPS_OK && n->gps_locked && same(n->position,p));
}

static void test_free_gps(void)
{
    Nav n;
    nav_init_map(&n,&map);
    nav_from_gps(&n,10);
    nav_report(&n,0,NULL,10);
    no_route(&n,BROWSE);
    assert(n.follow && !n.gps_pending);
    unsigned version=n.route_version;
    report(&n,start,11);
    assert(n.follow && same(n.center,start) && n.level==n.follow_zoom);
    nav_show_place(&n,place,"Park");
    report(&n,(Point){130,30},12);
    no_route(&n,BROWSE);
    assert(!n.follow && same(n.center,place) && !strcmp(n.place_name,"Park"));
    nav_play(&n); /* GPS recentres without starting a demo. */
    assert(n.follow && same(n.center,n.position) && !n.place_name[0]);
    assert(n.route_version==version && !n.playing);
    nav_address(&n,goal,"Office",1);
    assert(n.result==ROUTED && n.start==1 && n.end==3 && same(n.from,n.position));
    nav_play(&n);
    nav_clear_trip(&n);
    no_route(&n,BROWSE);
    assert(n.follow && n.gps_locked && !n.destination[0]);
    report(&n,(Point){140,30},13);
    assert(same(n.center,n.position) && same(n.from,n.position));
    nav_disconnect(&n);
    no_route(&n,BROWSE);
    assert(n.gps==MANUAL && !n.gps_locked && n.cursor && !n.follow);
}

static void test_waiting_for_start(void)
{
    Nav n;
    nav_init_map(&n,&map);
    /* A late first fix must not resurrect a cancelled destination. */
    nav_from_gps(&n,18);
    nav_report(&n,0,NULL,18);
    nav_address(&n,goal,"Office",1);
    assert(n.gps_pending && n.result==WAITING_GPS);
    nav_clear_trip(&n);
    report(&n,start,19);
    no_route(&n,BROWSE);
    assert(!n.gps_pending && !n.destination[0]);
    nav_disconnect(&n);

    nav_address(&n,goal,"Office",1);
    nav_from_gps(&n,20);
    nav_report(&n,0,NULL,20);
    nav_set_mode(&n,FOOT);
    no_route(&n,GOAL_ONLY);
    assert(n.gps_pending && same(n.to,goal) && !strcmp(n.destination,"Office"));
    nav_disconnect(&n);
    no_route(&n,GOAL_ONLY);
    assert(!n.gps_pending && !strcmp(n.destination,"Office"));
    nav_from_gps(&n,21);
    nav_report(&n,0,NULL,21);
    report(&n,start,22);
    assert(n.plan==TRIP && n.result==ROUTED && !n.gps_pending && n.follow);
    assert(n.mode==FOOT && n.route.count==2 && n.start==1 && n.end==3);
    route_free(&n.route);
}

int main(void)
{
    test_points();
    test_demo();
    test_free_gps();
    test_waiting_for_start();
    puts("Free map, trip planning, demo and GPS tests passed.");
    return 0;
}
