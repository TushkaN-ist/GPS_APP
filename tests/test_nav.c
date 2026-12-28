#include "nav.h"
#include "maneuver.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check_tiles(Map *map)
{
    uint8_t pixels[TILE_SIZE*TILE_SIZE];
    int tiles = 0;
    for (int level = 0; level <= MAX_ZOOM; ++level) {
        int step = TILE_SIZE << level;
        for (int y = 0; y*step < 2*HALF_H; ++y)
            for (int x = 0; x*step < 2*HALF_W; ++x) {
                assert(map_tile(map,level,x,y,pixels));
                ++tiles;
            }
    }
    assert(!map_tile(map,-1,0,0,pixels));
    assert(!map_tile(map,MAX_ZOOM+1,0,0,pixels));
    assert(!map_tile(map,0,-1,0,pixels));
    assert(!map_tile(map,MAX_ZOOM,1,0,pixels));
    printf("Read %d tiles.\n",tiles);
}

static GpsFix fix_at(const Map *m, Point p)
{
    return (GpsFix){m->lat-p.y/111320.0, m->lon+p.x/m->m_per_lon, 35, 90, 8};
}

static void check_position(Nav *n)
{
    Map *m = n->map;
    Point p;
    assert(map_project(m,m->lat,m->lon,&p) && !p.x && !p.y);
    assert(!map_project(m,NAN,0,&p));
    assert(!map_project(m,0,INFINITY,&p));
    assert(map_nearest(m,(Point){HALF_W,0},CAR,1,200) < 0);
    nav_receive(n,0,NULL);
    assert(n->gps == SEARCHING);
    nav_receive(n,-42,NULL);
    assert(n->gps == GPS_ERROR && n->gps_error == -42);
    GpsFix outside = {.lat = -89, .lon = 179};
    Point before = n->center;
    nav_receive(n,1,&outside);
    assert(n->gps == OUTSIDE && n->center.x == before.x && n->center.y == before.y);
    nav_play(n);
    assert(n->follow);
    Point start = nav_node(n,n->start);
    GpsFix fix = fix_at(m,start);
    nav_receive(n,1,&fix);
    assert(n->gps == GPS_OK && n->from.x == start.x && n->center.y == start.y && n->level == 0);
    assert(n->route.count > 1);
    Point end = nav_node(n,n->end);
    Point next = nav_node(n,n->route.ids[1]);
    nav_pan(n,3,7);
    before = n->center;
    fix = fix_at(m,next);
    nav_receive(n,1,&fix);
    assert(!n->follow && n->center.x == before.x && n->center.y == before.y);
    assert(n->position.x == next.x && n->position.y == next.y && n->result == ROUTED);
    n->level = 3;
    nav_play(n);
    assert(n->follow && n->center.x == next.x && n->center.y == next.y && n->level == 0);
    fix = fix_at(m,end);
    nav_receive(n,1,&fix);
    assert(!n->arrived && n->gps_suspect && n->position.x == next.x);
    /* A deliberate restart can acquire a distant fix at the destination. */
    nav_disconnect(n);
    nav_receive(n,1,&fix);
    nav_receive(n,1,&fix);
    assert(n->arrived && n->notice == NOTICE_ARRIVAL);
    nav_disconnect(n);
    assert(n->gps == MANUAL);
}

static void check_guidance(void)
{
    Node nodes[] = {{0,0,0},{100,0,1},{100,90,2},{0,0,2}};
    Edge edges[] = {{1,1000,CAR,3},{2,900,CAR,3}};
    uint8_t access[] = {CAR,CAR|(CAR<<4),CAR<<4};
    Map map = {.lat=53.536,.lon=49.41,.m_per_lon=66123,
               .node_count=3,.edge_count=2,.nodes=nodes,.edges=edges,.access=access,
               .demo={{0,0},{100,90}}};
    Nav n;
    nav_init(&n,&map);
    GpsFix fix = fix_at(&map,(Point){0,0});
    nav_receive(&n,1,&fix);
    assert(maneuver_next(&n).metres == 100);
    fix = fix_at(&map,(Point){76,0});
    nav_receive(&n,1,&fix);
    Maneuver action = maneuver_next(&n);
    assert(action.type == TURN_RIGHT && action.metres == 24);
    fix = fix_at(&map,(Point){100,13});
    nav_receive(&n,1,&fix);
    action = maneuver_next(&n);
    assert(action.type == TURN_ARRIVE && action.metres == 77 && n.travelled == 113);
    n.part=1;
    n.parts=2;
    assert(maneuver_next(&n).type==TURN_NONE);
    n.part=2;
    assert(maneuver_next(&n).type==TURN_ARRIVE);
    nav_receive(&n,0,NULL);
    assert(maneuver_next(&n).type == TURN_NONE);
    route_free(&n.route);
}

static void check_parts(void)
{
    Map m;
    assert(map_open(&m,"tests/fixtures/maps/moscow/map.bin"));
    Nav n;
    nav_init(&n,&m);
    assert(n.result==ROUTED && n.route.count>8);
    /* A profile-specific waypoint wins even if a different road is
       closer to the boundary coordinate after projection and rounding. */
    n.part=2;
    n.parts=8;
    n.onward_dm=12000000;
    n.exit_node=n.route.ids[n.route.count-1];
    n.to=nav_at(&n,n.route.count-2);
    assert(map_nearest(&m,n.to,n.mode,1,SNAP_METRES)!=(int)n.exit_node);
    strcpy(n.destination,"Final address");
    nav_rebuild(&n);
    assert(n.result==ROUTED && nav_transit(&n) && n.end==(int)n.exit_node);
    assert(nav_remaining_metres(&n)==1200000+(int)n.route.dm/10);
    nav_play(&n);
    nav_advance(&n,n.route.dm/550.0f+1);
    assert(n.crossing && !n.arrived && !n.notice && n.playing && n.follow);
    assert(nav_remaining_metres(&n)==1200000 && maneuver_next(&n).type==TURN_NONE);
    assert(!strcmp(n.destination,"Final address"));
    nav_set_mode(&n,FOOT);
    assert(n.part==2 && n.parts==8 && n.onward_dm==12000000);
    assert(!n.crossing && !n.exit_node && n.result==NO_ROUTE && !n.route.count);
    nav_rebuild(&n);
    assert(n.result==NO_ROUTE && !n.route.count);
    nav_address(&n,m.demo[1],"New finish",1);
    assert(!n.part && !n.parts && !n.onward_dm && n.result==ROUTED);
    n.part=1;
    n.parts=3;
    n.exit_node=n.end;
    n.center=m.demo[0];
    nav_set(&n,0);
    assert(!n.parts && !n.exit_node && !*n.destination && n.plan==ORIGIN_ONLY);
    n.part=1;
    n.parts=2;
    n.exit_node=123;
    n.onward_dm=100;
    n.crossing=1;
    nav_clear_trip(&n);
    assert(!n.part && !n.parts && !n.onward_dm && !n.exit_node && !n.crossing);
    route_free(&n.route);
    map_close(&m);
}

static void check_recovery(void)
{
    Node nodes[] = {{0,0,0},{100,0,1},{0,0,1}};
    Edge edge = {1,1000,CAR,0};
    uint8_t access[] = {CAR,CAR<<4};
    Map m = {.lat=53.536,.lon=49.41,.m_per_lon=66123,
             .node_count=2,.edge_count=1,.nodes=nodes,.edges=&edge,.access=access,
             .demo={{-240,0},{400,0}}};
    Nav n;
    nav_init(&n,&m);
    assert(n.result == ROUTED && n.route.dm == 1000);
    assert(n.start_gap == 240 && n.end_gap == 300 && n.from.x == -240 && n.to.x == 400);
    n.follow = 1;
    for (int x = -240; x < 0; x += 60) {
        GpsFix fix = fix_at(&m,(Point){x,0});
        nav_receive(&n,1,&fix);
        assert(n.position.x == x && n.approaching && !n.off_count && !n.rerouted);
        assert(maneuver_next(&n).type == TURN_NONE && !n.travelled);
    }
    for (int x = 0; x <= 100; x += 50) {
        GpsFix fix = fix_at(&m,(Point){x,0});
        nav_receive(&n,1,&fix);
        assert(!n.approaching && !n.arrived && !n.rerouted);
        assert(n.travelled == x && n.end_gap == 300);
    }
    GpsFix end = fix_at(&m,(Point){100,0});
    nav_receive(&n,1,&end);
    assert(n.arrived && !n.notice && n.position.x == 100 && n.to.x == 400);
    nav_disconnect(&n);
    n.center = (Point){0,0};
    nav_set(&n,0);
    n.center = (Point){100,0};
    nav_set(&n,1);
    assert(n.result == ROUTED && !n.start_gap && !n.end_gap);
    n.center.x = -501;
    nav_set(&n,0);
    assert(n.result == NO_ROAD && n.start < 0 && !n.route.count);
    route_free(&n.route);
}

/* Small GPS1 graph with a car road, a pedestrian path, and a final
   point which can be moved beyond the usual 500 m recovery circle. */
static void check_last_walk(void)
{
    Node nodes[]={{0,0,0},{300,0,1},{300,0,2},{400,0,3},{0,0,3}};
    Edge edges[]={{1,3000,CAR,0},{0,3000,CAR,0},{3,1000,FOOT,0}};
    uint8_t access[]={CAR|(CAR<<4),CAR|(CAR<<4),FOOT,FOOT<<4};
    Map m={.lat=53.536,.lon=49.41,.m_per_lon=66123,.node_count=4,.edge_count=3,
           .nodes=nodes,.edges=edges,.access=access,.demo={{0,0},{400,0}}};
    Nav n;
    map_set_options(FOOT,ROUTE_TRANSIT_MASK);
    nav_init(&n,&m);
    assert(n.mode==CAR && n.end_gap==100 && n.walk_dm==1000 && n.route.walk);
    assert(nav_remaining_metres(&n)==400);
    nav_play(&n);
    nav_advance(&n,6);
    assert(n.walking && n.mode==FOOT && n.playing && !n.arrived && !n.notice);
    assert(n.route.ids[0]==2 && !n.route.walk && !n.walk_dm && nav_remaining_metres(&n)==100);
    nav_profile_changed(&n);
    assert(n.walking && !n.local_ferry_check && n.route.dm==1000 && !n.route.ride_count);
    nav_address(&n,(Point){0,0},"home",1);
    assert(!n.walking && n.mode==CAR && !n.walk_dm && !n.route.walk && n.result==ROUTED);

    /* Starting at the access point doesn't require playing a zero-length drive. */
    nav_address(&n,m.demo[1],"gate",1);
    assert(n.walking && n.mode==FOOT && n.route.dm==1000);
    nav_set_mode(&n,FOOT);
    assert(!n.walking && n.mode==FOOT);
    nav_clear_trip(&n);
    assert(n.mode==FOOT);
    nav_set_mode(&n,CAR);
    nav_address(&n,m.demo[0],NULL,0);
    nav_address(&n,(Point){350,0},"near",1);
    assert(!n.walk_dm && !n.end_gap);
    nav_address(&n,m.demo[1],"gate",1);
    assert(n.walk_dm);
    n.stop=1;
    n.stops=2;
    nav_rebuild(&n);
    assert(!n.walk_dm && !n.route.walk && !n.end_gap);
    nav_forget_stops(&n);

    /* The foot start cannot be teleported across an unmapped gap. */
    nodes[2].y=WALK_JOIN_METRES+1;
    nav_rebuild(&n);
    assert(n.result==ROUTED && n.end_gap==100 && !n.walk_dm && !n.route.walk);
    nav_play(&n);
    nav_advance(&n,6);
    assert(n.arrived && !n.notice && n.mode==CAR);
    nodes[2].y=0;
    nodes[3].x=1000;
    edges[2].dm=7000;
    nav_address(&n,(Point){1000,0},"park",1);
    assert(n.result==ROUTED && n.route.walk && n.walk_dm==7000 && n.end_gap==700);
    assert(nav_remaining_metres(&n)==1000);
    edges[2].modes=BIKE; /* No traversable connection between the two snaps. */
    nav_rebuild(&n);
    assert(n.result==NO_ROAD && !n.route.count && !n.walk_dm && !n.route.walk);
    assert(map_options(FOOT)==ROUTE_TRANSIT_MASK);
    map_set_options(FOOT,0);
    route_free(&n.route);
}

static void check_water(void)
{
    Map m={.regional=2,.lat=63,.lon=179.999,.m_per_lon=50000};
    Point a;
    assert(map_project(&m,63,-179.999,&a) && a.x==100);
    assert(fabs(map_coordinates(&m,a).lon+179.999)<1e-7);
    m.lon=130;
    Point pts[]={{0,0},{120,0},{120,200}};
    uint32_t ids[]={1,0,INT32_MAX};
    Nav n={.map=&m,.mode=FOOT,.plan=TRIP,.part=2,.parts=3,.exit_node=INT32_MAX,
           .ferry=1,.water_scale=1,.gps=GPS_OK,.gps_locked=1,.result=ROUTED,
           .route={.ids=ids,.points=pts,.count=3,.dm=3200},.end=INT32_MAX};
    assert(maneuver_next(&n).type==TURN_NONE);
    /* A spurious fix at the destination must not leave the ship. */
    GpsFix fix=fix_at(&m,pts[2]);
    nav_receive(&n,1,&fix);
    assert(n.gps_suspect && !n.crossing);
    for(int i=1;i<=8;i++) {
        fix=fix_at(&m,(Point){i*15,i*15});
        nav_receive(&n,1,&fix);
        assert(!n.gps_suspect && !n.off_count && !n.rerouted && !n.crossing);
    }
    for(int y=135;y<=180;y+=15) {
        fix=fix_at(&m,(Point){120,y});
        nav_receive(&n,1,&fix);
        if(n.crossing) break;
    }
    assert(n.crossing && !n.arrived && !n.notice);
    nav_clear_parts(&n);
    assert(!n.ferry && !n.ferries && !n.seasonal && !n.boarding);
}

static void check_edge(void)
{
    Node nodes[]={{HALF_W-100,0,0},{HALF_W-1,0,1},{0,0,1}};
    Edge edge={1,990,CAR,0};
    uint8_t access[]={CAR,CAR|(CAR<<4)};
    Map m={.lat=53.536,.lon=49.41,.m_per_lon=66123,
           .node_count=2,.edge_count=1,.nodes=nodes,.edges=&edge,.access=access,
           .demo={{HALF_W-100,0},{HALF_W-1,0}}};
    Nav n={.map=&m,.mode=CAR,.from=m.demo[0],.to=m.demo[1],.part=1,.parts=2,.exit_node=1};
    GpsFix fix=fix_at(&m,n.from);
    nav_receive(&n,1,&fix);
    assert(!n.crossing && n.result==ROUTED);
    fix=fix_at(&m,(Point){HALF_W-35,0});
    nav_receive(&n,1,&fix);
    assert(!n.crossing);
    fix=fix_at(&m,(Point){HALF_W+20,0});
    nav_receive(&n,1,&fix);
    assert(n.crossing && !n.arrived && !n.notice && n.gps==GPS_OK);
    assert(n.position.x==HALF_W+20 && n.fix.lon==fix.lon && !n.gps_suspect);
    route_free(&n.route);

    n=(Nav){.map=&m,.mode=CAR,.from=m.demo[1],.to=m.demo[1],.part=1,.parts=2,.exit_node=1};
    nav_rebuild(&n);
    assert(n.route.count==1 && !n.arrived && !n.crossing);
    nav_play(&n);
    assert(n.crossing && n.playing && n.follow && !n.arrived && !n.notice);
    fix=fix_at(&m,m.demo[1]);
    nav_receive(&n,1,&fix);
    assert(n.route.count==1 && n.crossing && !n.arrived && !n.notice);
    route_free(&n.route);

    /* A deferred origin needs its actual cross-map plan. No use of the
       previous profile's graph or a coincidentally routable temporary pin. */
    n=(Nav){.map=&m,.mode=CAR,.to=m.demo[1],.parts=2};
    nav_from_gps(&n,11);
    assert(n.gps_pending && n.result==WAITING_GPS);
    fix=fix_at(&m,m.demo[0]);
    nav_receive(&n,1,&fix);
    assert(n.gps_locked && !n.gps_pending && !n.route.count && n.result==NO_ROUTE);
    n.part=1;
    nav_rebuild(&n);
    assert(!n.route.count && n.result==NO_ROUTE && !n.crossing);
    n.part=2;
    nav_rebuild(&n);
    assert(n.result==ROUTED && n.route.count==2);
    route_free(&n.route);
}

int main(int argc, char **argv)
{
    Map m;
    assert(!map_open(&m,"src/psp/include/map.h"));
    assert(map_open(&m,argc > 1 ? argv[1] : "tests/fixtures/maps/tolyatti/map.bin"));
    printf("%u nodes, %u edges, %u bans\n",m.node_count,m.edge_count,m.ban_count);
    check_tiles(&m);
    check_guidance();
    check_recovery();
    check_parts();
    check_edge();
    check_water();
    check_last_walk();
    Nav n;
    nav_init(&n,&m);
    unsigned version=n.route_version;
    nav_set_mode(&n,CAR);
    nav_set_mode(&n,0);
    assert(n.mode==CAR && n.route_version==version);
    nav_set_mode(&n,BIKE);
    assert(n.mode==BIKE && n.route_version==version+1 && n.result==ROUTED);
    nav_set_mode(&n,CAR);
    assert(n.mode==CAR && n.route_version==version+2 && n.result==ROUTED);
    for (unsigned mode = CAR; mode <= BIKE; mode <<= 1) {
        assert(n.mode == mode && n.result == ROUTED && n.route.count > 1);
        printf("Mode %u: %u dm, %u nodes\n",mode,n.route.dm,n.route.count);
        nav_play(&n);
        assert(n.level == 0 && n.follow);
        n.level = 1;
        nav_advance(&n,1);
        assert(n.playing && n.travelled == 55 && n.level == 1);
        version=n.route_version;
        nav_set_mode(&n,mode);
        assert(n.route_version==version && n.playing && n.travelled==55);
        nav_play(&n);
        assert(!n.playing && n.travelled == 0);
        nav_play(&n);
        nav_advance(&n,n.route.dm/550.0f + 1);
        assert(!n.playing && n.arrived && n.notice == NOTICE_ARRIVAL);
        assert(n.position.x == m.nodes[n.end].x && n.position.y == m.nodes[n.end].y);
        nav_mode(&n);
    }
    check_position(&n);
    n.center = (Point){-HALF_W,-HALF_H};
    nav_pan(&n,-20,-20);
    assert(n.center.x == -HALF_W && n.center.y == -HALF_H);
    n.center = m.demo[0];
    nav_set(&n,0);
    n.center = m.demo[1];
    nav_set(&n,1);
    assert(n.result == ROUTED && !n.cursor);
    route_free(&n.route);
    map_close(&m);
    puts("Navigation tests passed.");
    return 0;
}
