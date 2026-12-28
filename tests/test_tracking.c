#include "nav.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Original road 0 -> 1 -> 2, detour 1 -> 3 -> 4 -> 5 -> 2.
   The erroneous fix lands on a routable road 6 -> 7 -> 2, still in bounds. */
static Node nodes[] = {
    {0,0,0}, {100,0,1}, {300,0,3}, {100,60,3}, {100,100,4},
    {300,100,5}, {100,10000,6}, {100,5000,7}, {0,0,8}
};
static Edge edges[] = {
    {1,1000,CAR,0}, {2,2000,CAR,0}, {3,600,CAR,0}, {4,400,CAR,0},
    {5,2000,CAR,0}, {2,1000,CAR,0}, {7,50000,CAR,0}, {2,50040,CAR,0}
};
enum { BOTH = CAR | (CAR << 4) };
static uint8_t access[] = {CAR, BOTH, CAR << 4, BOTH, BOTH, BOTH, CAR, BOTH};
static Map map = {
    .lat=53.536, .lon=49.41, .m_per_lon=66123,
    .nodes=nodes, .edges=edges, .access=access, .node_count=8, .edge_count=8,
    .demo={{0,0},{300,0}}
};

/* Each fix represents one poll at 1 Hz. */
static void fix_at(Nav *n, int x, int y, int heading)
{
    GpsFix fix = {.lat=map.lat-y/111320.0, .lon=map.lon+x/map.m_per_lon,
                  .speed_kmh=36, .course=heading, .satellites=8};
    nav_receive(n,1,&fix);
}

static void reach_junction(Nav *n)
{
    nav_init(n,&map);
    nav_receive(n,0,NULL);
    fix_at(n,0,0,90);
    nav_play(n);
    assert(n->gps == GPS_OK && n->follow && n->result == ROUTED);
    unsigned version = n->route_version;
    for (int x = 10; x <= 100; x += 10) fix_at(n,x,0,90);
    assert(n->route_version == version && !n->rerouted && !n->arrived);
    assert(n->route.count == 3 && n->travelled == 100);
}

static void check_pending(const Nav *n)
{
    assert(n->gps_pending && n->result==WAITING_GPS && !n->route.count);
    assert(!n->playing && !n->arrived && !n->travelled);
    assert(n->to.x==300 && n->to.y==100 && !strcmp(n->destination,"Office"));
}

static void test_gps_start(void)
{
    Nav n;
    nav_init(&n,&map);
    nav_address(&n,(Point){300,100},"Office",1);
    nav_from_gps(&n,10);
    check_pending(&n);
    nav_set_mode(&n,BIKE);
    assert(n.mode==BIKE);
    check_pending(&n);
    nav_set_mode(&n,CAR);
    nav_report(&n,0,NULL,10);
    nav_advance(&n,5);
    check_pending(&n);
    nav_disconnect(&n);
    assert(n.gps==MANUAL && !n.gps_pending && n.result==ROUTED && n.route.count);
    assert(n.end==5 && !strcmp(n.destination,"Office"));

    nav_from_gps(&n,20);
    nav_report(&n,0,NULL,20);
    fix_at(&n,100,0,180);
    assert(!n.gps_pending && n.follow && n.gps_locked && n.result==ROUTED);
    assert(n.start==1 && n.end==5 && !strcmp(n.destination,"Office"));

    GpsReport r={.utc=100,.fix={.lat=map.lat-10/111320.,.lon=map.lon+100/map.m_per_lon}};
    nav_report(&n,1,&r,21);
    nav_pan(&n,10,0);
    nav_from_gps(&n,23); /* A two-second-old fix is still fresh. */
    assert(!n.gps_pending && n.follow && n.result==ROUTED);
    assert(n.from.x==100 && n.from.y==10 && n.end==5);
    nav_from_gps(&n,24);
    check_pending(&n);
    fix_at(&n,100,10000,180);
    assert(n.gps_suspect && n.position.y==10);
    check_pending(&n);
    fix_at(&n,100,20,180);
    assert(!n.gps_pending && n.follow && n.result==ROUTED && n.from.y==20);

    /* Each of these vetoes a start even with a recent poll. */
    n.receiver.now=25;
    n.receiver.stale=1;
    nav_from_gps(&n,25);
    check_pending(&n);
    n.receiver.stale=0;
    fix_at(&n,100,30,180);
    fix_at(&n,100,10000,180);
    nav_from_gps(&n,25);
    check_pending(&n);
    fix_at(&n,100,40,180);
    nav_receive(&n,0,NULL);
    nav_from_gps(&n,25);
    check_pending(&n);
    fix_at(&n,100,50,180);
    assert(!n.gps_pending && n.follow && n.result==ROUTED && n.from.y==50);
    assert(n.end==5 && !strcmp(n.destination,"Office"));
    route_free(&n.route);

    nav_init(&n,&map);
    nav_from_gps(&n,100);
    nav_report(&n,0,NULL,100);
    for (int i=0;i<5;i++) fix_at(&n,0,-45,90);
    assert(n.result==ROUTED && n.approaching && !n.off_count && !n.rerouted);
    fix_at(&n,0,0,90);
    assert(!n.approaching && !n.off_count && n.follow);
    route_free(&n.route);
}

static void test_jump(void)
{
    Nav n;
    reach_junction(&n);
    unsigned version = n.route_version;
    Point center = n.center;
    for (int second = 0; second < 20*60; ++second) {
        /* Lose the signal briefly, then keep receiving the same bogus area.
           Even plausible reported speed must not override a 10 km jump. */
        if (second == 300 || second == 301) nav_receive(&n,0,NULL);
        else {
            int drift = second < 600 ? 0 : second%5-2;
            fix_at(&n,100+drift,10000-drift,90);
            assert(n.gps_suspect);
        }
        assert(n.position.x == 100 && n.position.y == 0);
        assert(n.center.x == center.x && n.center.y == center.y);
        assert(n.travelled == 100 && n.leg == 1 && n.leg_metres == 0);
        assert(n.route_version == version && !n.rerouted && !n.arrived);
    }
    fix_at(&n,110,0,90);
    assert(!n.gps_suspect && n.gps == GPS_OK && n.position.x == 110);
    assert(n.travelled == 110 && n.route_version == version && !n.rerouted);

    /* A deliberate receiver restart can establish a new reference point. */
    nav_disconnect(&n);
    nav_receive(&n,0,NULL);
    fix_at(&n,100,10000,0);
    assert(!n.gps_suspect && n.position.y == 10000 && !n.rerouted);
    assert(n.result == ROUTED && n.start == 6 && n.end == 2);

    /* A spurious fix exactly on the finish after a signal outage must
       not generate an arrival event either. */
    version = n.route_version;
    nav_receive(&n,0,NULL);
    for (int i = 0; i < 10; ++i) {
        fix_at(&n,300,0,0);
        assert(n.gps_suspect && !n.arrived && !n.rerouted);
        assert(n.route_version == version && n.position.y == 10000);
    }
    fix_at(&n,100,9990,0);
    assert(!n.gps_suspect && !n.arrived && n.travelled == 10);
    route_free(&n.route);
}

static void test_transient(void)
{
    Nav n;
    reach_junction(&n);
    unsigned version = n.route_version;
    fix_at(&n,100,40,90);
    assert(n.route_version == version && !n.rerouted);
    fix_at(&n,100,0,90);
    /* A frozen fix with nonzero reported speed is not continued movement. */
    for (int i = 0; i < 30; ++i) {
        fix_at(&n,100,40,90);
        assert(n.route_version == version && !n.rerouted);
    }
    fix_at(&n,100,0,90);
    fix_at(&n,110,0,90);
    assert(n.route_version == version && !n.rerouted && !n.gps_suspect);
    assert(n.position.x == 110 && n.position.y == 0);
    route_free(&n.route);
}

static void test_recovery(void)
{
    Nav n;
    reach_junction(&n);
    unsigned version = n.route_version;
    /* A repeated jump to the end 200 m away is still invalid even after
       the normal signal-loss allowance has grown past that distance. */
    for (int i = 0; i < 30; ++i) {
        fix_at(&n,300,i%3,90);
        assert(n.gps_suspect && !n.arrived && n.notice == NOTICE_NONE);
        assert(n.travelled == 100 && n.route_version == version);
    }
    fix_at(&n,110,0,90);
    assert(!n.gps_suspect && n.travelled == 110);
    for (int i = 0; i < 8; ++i) nav_receive(&n,0,NULL);
    /* Advance along the original road through an actual signal outage. */
    fix_at(&n,275,0,90);
    assert(n.travelled == 275 && n.route_version == version && !n.off_count);
    fix_at(&n,290,0,90);
    assert(!n.arrived && n.notice == NOTICE_NONE);
    fix_at(&n,280,0,90);
    assert(!n.arrived);
    fix_at(&n,294,0,90);
    fix_at(&n,299,0,90);
    assert(n.arrived && n.notice == NOTICE_ARRIVAL);
    route_free(&n.route);
}

static void test_failed_reroute(void)
{
    Nav n;
    reach_junction(&n);
    unsigned version = n.route_version;
    const uint32_t *ids = n.route.ids;
    /* A detour into a disconnected component must not erase the old path. */
    uint8_t original = edges[3].modes;
    edges[3].modes = 0;
    for (int y = 10; y <= 60; y += 10) fix_at(&n,100,y,180);
    assert(n.route.ids == ids && n.result == ROUTED && n.route_version == version);
    assert(!n.rerouted && n.notice == NOTICE_NONE);
    edges[3].modes = original;
    fix_at(&n,100,0,0);
    assert(!n.off_count && n.route.ids == ids);
    route_free(&n.route);
}

static void test_detour(void)
{
    Nav n;
    reach_junction(&n);
    unsigned version = n.route_version;
    for (int y = 10; y <= 100; y += 10) {
        fix_at(&n,100,y,180);
        if (y < 60) assert(n.route_version == version && !n.rerouted);
    }
    assert(n.route_version == version+1 && n.rerouted && !n.arrived);
    assert(n.notice == NOTICE_REROUTE);
    n.notice = NOTICE_NONE;
    assert(n.result == ROUTED && n.end == 2 && n.route.count >= 3);
    assert(n.route.ids[n.route.count-2] == 5);
    for (int x = 110; x <= 300; x += 10) fix_at(&n,x,100,90);
    for (int y = 90; y >= 20; y -= 10) fix_at(&n,300,y,0);
    assert(!n.arrived);
    fix_at(&n,300,10,0);
    fix_at(&n,300,0,0);
    assert(n.arrived);
    assert(n.notice == NOTICE_ARRIVAL);
    n.notice = NOTICE_NONE;
    /* Crossing the arrival threshold again must not restart guidance. */
    for (int i = 0; i < 8; ++i) {
        fix_at(&n,300,i%2 ? 0 : 14,0);
        assert(n.arrived && n.route_version == version+1 && n.notice == NOTICE_NONE);
    }
    route_free(&n.route);
}

static void test_slow_profiles(void)
{
    for (unsigned i = 0; i < map.edge_count; ++i) edges[i].modes |= FOOT | BIKE;
    for (unsigned i = 0; i < map.node_count; ++i) {
        if (access[i] & CAR) access[i] |= FOOT | BIKE;
        if (access[i] & (CAR << 4)) access[i] |= (FOOT | BIKE) << 4;
    }
    for (unsigned mode = FOOT; mode <= BIKE; mode <<= 1) {
        Nav n;
        reach_junction(&n);
        while (n.mode != mode) nav_mode(&n);
        n.level = 2; /* The user zoomed out. */
        unsigned version = n.route_version;
        for (int i = 0; i < 30; ++i) fix_at(&n,100,10000,180);
        assert(n.gps_suspect && n.route_version == version);
        fix_at(&n,100,0,180);
        for (int y = 1; y <= 15; ++y) fix_at(&n,100,y,180);
        assert(!n.off_count && !n.gps_suspect);
        for (int i = 0; i < 10; ++i) fix_at(&n,100,16,180);
        assert(n.off_count && n.route_version == version && !n.rerouted);
        for (int y = 17; y <= 60; ++y) fix_at(&n,100,y,180);
        assert(n.rerouted && n.route_version == version+1 && n.level == 2);
        assert(n.notice == NOTICE_REROUTE && n.mode == mode && n.follow);
        route_free(&n.route);
    }
}

static void test_crossing(void)
{
    Nav n;
    reach_junction(&n);
    n.part=1;
    n.parts=3;
    n.exit_node=2;
    n.onward_dm=12345;
    strcpy(n.destination,"Town");
    for (int x=150;x<=250;x+=50) fix_at(&n,x,0,90);
    fix_at(&n,280,0,90);
    assert(!n.crossing);
    fix_at(&n,100,10000,180);
    assert(n.gps_suspect && !n.crossing);
    /* Neither endpoint is in the arrival circle. The second fix is past
       the normal off-route tolerance but the track crosses the exit. */
    GpsFix passed={.lat=map.lat,.lon=map.lon+332/map.m_per_lon,.speed_kmh=185,.course=90};
    nav_receive(&n,1,&passed);
    assert(n.crossing && !n.arrived && !n.notice && n.follow && !n.gps_suspect);
    assert(n.position.x==332 && n.fix.lon==passed.lon && n.leg==n.route.count-1);
    assert(!strcmp(n.destination,"Town") && nav_remaining_metres(&n)==1234);
    route_free(&n.route);

    reach_junction(&n);
    n.part=1;
    n.parts=2;
    n.exit_node=2;
    for (int y=10;y<=100;y+=10) fix_at(&n,100,y,180);
    assert(n.rerouted && n.notice==NOTICE_REROUTE && !n.crossing);
    assert(n.end==2 && n.exit_node==2 && nav_transit(&n));
    for (int x=110;x<=300;x+=10) fix_at(&n,x,100,90);
    for (int y=90;y>=20;y-=10) fix_at(&n,300,y,0);
    assert(!n.crossing);
    fix_at(&n,300,5,0);
    assert(n.crossing && !n.notice && !n.arrived);
    route_free(&n.route);

    reach_junction(&n);
    n.part=1;
    n.parts=2;
    n.exit_node=2;
    for (int x=150;x<=250;x+=50) fix_at(&n,x,0,90);
    fix_at(&n,280,0,90);
    fix_at(&n,280,45,180);
    assert(n.off_count && !n.crossing && !n.arrived);
    route_free(&n.route);
}

static void test_search_monitor(void)
{
    Nav n;
    nav_init(&n,&map);
    unsigned now = 1000;
    nav_report(&n,0,NULL,now);
    GpsReport r = {.utc=-1};
    GpsMonitor *m = &n.receiver;

    /* A busy device or an empty sky alone cannot prove frozen data. */
    for (r.state = GPS_BUSY; r.state <= GPS_WORKING; ++r.state) {
        for (int i = 0; i <= 120; ++i) {
            nav_report(&n,0,&r,now++);
            assert(!m->frozen && m->slow == (i == 120));
        }
    }

    r.state = GPS_WORKING;
    r.fix.satellites = 4;
    for (int i = 0; i < 4; ++i) r.sv[i] = (GpsSatellite){.id=i+1,.snr=30};
    for (int i = 0; i <= 60; ++i) {
        r.sv[0].reserved[0] = i;
        r.sv[4].snr = i; /* Outside the reported list. */
        nav_report(&n,0,&r,now++);
        assert(!m->slow && m->frozen == (i == 60));
        assert(n.gps == SEARCHING && !m->stale && !m->acquired);
    }
    ++r.sv[3].snr;
    nav_report(&n,0,&r,now++);
    assert(!m->frozen);

    /* Each change, even to a single angle, starts a new observation. */
    for (int i = 1; i < 180; ++i) {
        if (i == 60) ++r.sv[3].azimuth;
        if (i == 120) ++r.mode;
        nav_report(&n,0,&r,now++);
        assert(!m->frozen && !m->slow);
    }
    now += 90;
    nav_report(&n,0,&r,now++);
    assert(!m->frozen);
    r.fix.satellites = 0;
    r.utc = 0; /* UTC alone counts, including midnight. */
    for (int i = 0; i <= 60; ++i) {
        nav_report(&n,0,&r,now++);
        assert(!m->slow && m->frozen == (i == 60));
    }
    nav_report(&n,0,NULL,now); /* Resume or manual retry. */
    assert(!m->frozen && !m->slow);
    for (int i = 0; i <= 60; ++i) {
        nav_report(&n,0,&r,now++);
        assert(m->frozen == (i == 60));
    }

    r.quality = 1;
    r.fix.lat = map.lat;
    r.fix.lon = map.lon;
    for (r.utc = 1; r.utc <= 150; ++r.utc) {
        nav_report(&n,1,&r,now++);
        assert(n.gps == GPS_OK && !m->frozen && !m->slow && !m->stale);
    }
    route_free(&n.route);
}

static void test_receiver_monitor(void)
{
    Nav n;
    nav_init(&n,&map);
    nav_report(&n,0,NULL,5);
    assert(n.gps == SEARCHING && n.receiver.open && !n.gps_locked);
    GpsReport r = {.state=GPS_WORKING, .utc=-1, .fix.satellites=32};
    for (int i = 0; i < 32; ++i) r.sv[i].id = i+1;
    nav_report(&n,0,&r,6);
    nav_satellite(&n,-1);
    assert(n.receiver.selected == 32);
    nav_satellite(&n,1);
    assert(!n.receiver.selected);
    nav_satellite(&n,1);
    r.sv[0].id = 32;
    r.sv[31].id = 1;
    nav_report(&n,0,&r,90);
    assert(n.receiver.selected == 32 && !n.gps_locked && !n.receiver.stale);
    r.fix.satellites = 8;
    nav_report(&n,0,&r,91);
    assert(!n.receiver.selected && n.receiver.waiting_since == 5);

    r.fix.lat = map.lat;
    r.fix.lon = map.lon;
    r.utc = 86399;
    r.quality = 1;
    r.mode = 2;
    nav_report(&n,1,&r,100);
    assert(n.gps == GPS_OK && n.gps_locked && n.receiver.acquired);
    unsigned version = n.route_version;
    r.fix.lon += 30/map.m_per_lon;
    nav_report(&n,1,&r,114);
    assert(n.gps == GPS_OK && n.position.x == 0 && !n.receiver.stale);
    nav_report(&n,1,&r,115);
    assert(n.receiver.stale && n.gps == SEARCHING && n.gps_locked);
    nav_report(&n,1,&r,180);
    assert(n.receiver.stale && n.position.x == 0);
    r.utc = 0; /* UTC midnight, valid fresh data. */
    nav_report(&n,1,&r,181);
    assert(n.gps == GPS_OK && !n.receiver.stale && n.position.x == 30);
    r.utc = -1; /* Unknown clock is not evidence of a frozen clock. */
    nav_report(&n,1,&r,200);
    nav_report(&n,1,&r,280);
    assert(!n.receiver.stale && n.gps == GPS_OK);

    r.fix.lat = map.lat-10000/111320.;
    nav_report(&n,1,&r,281);
    assert(n.gps_suspect && n.fix.lat == map.lat && n.receiver.data.fix.lat == r.fix.lat);
    r = (GpsReport){ .utc=-1 };
    nav_report(&n,-12,&r,282);
    assert(n.gps == GPS_ERROR && n.gps_error == -12 && n.receiver.open);
    nav_report(&n,-15,NULL,284);
    assert(n.receiver.start_error && n.gps_error == -15);
    nav_report(&n,0,NULL,286);
    assert(n.gps == SEARCHING && !n.gps_error && n.gps_locked);
    assert(n.position.x == 30 && n.route_version == version);
    nav_disconnect(&n);
    assert(!n.receiver.open && !n.receiver.acquired && n.gps == MANUAL);
    route_free(&n.route);
}

static void sample(Nav *n, int x, int y, int speed, unsigned second)
{
    GeoPoint p=map_coordinates(&map,(Point){x,y});
    GpsReport r={.state=GPS_WORKING,.mode=2,.quality=1,.utc=(int)(second%86400),
        .hdop=1.3f,.used=6,.speed_valid=1,
        .fix={.lat=p.lat,.lon=p.lon,.speed_kmh=speed,.course=0,.satellites=8}};
    nav_report(n,1,&r,second);
}

static void test_resume_route(void)
{
    Nav n;
    nav_init(&n,&map);
    sample(&n,100,10000,36,86395);
    nav_play(&n);
    assert(n.start==6 && n.end==2 && n.result==ROUTED);
    unsigned version=n.route_version;
    const uint32_t *ids=n.route.ids;
    /* After an outage, four reports follow the same road, crossing a
       graph vertex and midnight. Do not speak a detour or rebuild. */
    for (int i=0;i<4;i++) {
        sample(&n,105,5010-10*i,36,86398+i);
        if (i<3) assert(n.gps_suspect && n.position.y==10000 && !n.travelled);
    }
    assert(n.route_version==version && n.route.ids==ids && n.notice==NOTICE_NONE);
    assert(n.position.y==4980 && n.center.y==4980 && !n.gps_suspect);
    assert(n.leg==1 && n.travelled>5019 && n.travelled<5021 && !n.arrived);

    /* A stationary point on the correct road, driving backwards and a
       perpendicular crossing must not receive the expedited acceptance. */
    for (int i=0;i<45;i++) sample(&n,220,2000,36,86402+i);
    assert(n.gps_suspect && n.position.y==4980);
    for (int i=0;i<4;i++) sample(&n,140,1000+10*i,36,86447+i);
    assert(n.gps_suspect && n.position.y==4980);
    for (int i=0;i<4;i++) sample(&n,140+10*i,1000,36,86451+i);
    assert(n.gps_suspect && n.position.y==4980);
    /* Sustained travel too far from the line also needs the longer test. */
    for (int i=0;i<4;i++) sample(&n,500,3000-10*i,36,86455+i);
    assert(n.gps_suspect && n.position.y==4980);
    sample(&n,101,4970,36,86459);
    assert(!n.gps_suspect && !n.recovery.count && n.route_version==version);
    route_free(&n.route);
}

static void test_move_during_outage(void)
{
    Nav n;
    reach_junction(&n);
    unsigned version=n.route_version;
    strcpy(n.destination,"Office");
    /* Moving off the old trip needs a longer sequence. A broken streak
       and pre-sleep data cannot be combined with the new one. */
    for (int i=0;i<5;i++) sample(&n,100,10000-i*10,36,20+i);
    nav_report(&n,0,NULL,25);
    assert(!n.recovery.count && n.gps_suspect);
    for (int i=0;i<7;i++) {
        sample(&n,100,9950-i*10,36,26+i);
        if (i<6) assert(n.gps_suspect && n.route_version==version && n.position.y==0);
    }
    assert(n.gps_locked && !n.gps_suspect && !n.recovery.count && n.position.y==9890);
    assert(n.center.y==9890 && n.from.y==9890 && n.route_version==version+1);
    assert(n.start==6 && n.end==2 && n.notice==NOTICE_REROUTE && !n.arrived);
    assert(!n.travelled && !strcmp(n.destination,"Office"));
    route_free(&n.route);
}

static void test_stopped_jump(void)
{
    Nav n;
    reach_junction(&n);
    for (int i=0;i<90;i++) sample(&n,100,10000,0,20+i);
    assert(n.gps_suspect && n.position.y==0 && nav_can_relocate(&n,109));
    assert(!nav_relocate(&n,109) && n.receiver.confirm_move);
    assert(!nav_can_relocate(&n,112) && !nav_relocate(&n,112));
    sample(&n,100,10000,0,113);
    assert(!n.receiver.confirm_move && !nav_can_relocate(&n,113));
    for (int i=1;i<=8;i++) sample(&n,100,10000,0,113+i);
    assert(nav_can_relocate(&n,121));
    assert(!nav_relocate(&n,121) && n.receiver.confirm_move);
    sample(&n,100,9999,0,122);
    assert(nav_relocate(&n,122) && !n.receiver.confirm_move && !n.gps_suspect);
    assert(n.position.y==9999 && n.center.y==9999 && n.end==2);
    route_free(&n.route);
}

static void test_free_displacement(void)
{
    Nav n;
    reach_junction(&n);
    sample(&n,100,10000,0,1);
    assert(n.gps_suspect);
    nav_clear_trip(&n);
    unsigned version=n.route_version;
    sample(&n,100,10000,0,2);
    assert(n.position.y==10000 && n.center.y==10000 && !n.gps_suspect);
    sample(&n,0,0,0,3);
    assert(n.position.y==0 && !n.recovery.count && n.result==MAP_ONLY);
    sample(&n,100,10000,0,3); /* Repeated UTC is not a fresh position. */
    assert(n.position.y==0);
    sample(&n,0,20000,0,4);
    assert(n.gps==OUTSIDE && !n.gps_locked && !n.gps_suspect);
    sample(&n,100,9000,0,5);
    assert(n.gps==GPS_OK && n.gps_locked && n.position.y==9000 && n.center.y==9000);
    assert(n.route_version==version && !n.route.count && !n.arrived && !n.notice);
}

int main(void)
{
    test_gps_start();
    test_search_monitor();
    test_receiver_monitor();
    test_jump();
    test_resume_route();
    test_move_during_outage();
    test_stopped_jump();
    test_free_displacement();
    test_transient();
    test_recovery();
    test_failed_reroute();
    test_detour();
    test_crossing();
    test_slow_profiles();
    puts("GPS tracking tests passed.");
    return 0;
}
