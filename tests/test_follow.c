#include "nav.h"

#include <assert.h>
#include <stdio.h>

/* A straight road long enough for a full countdown in every mode. */
static Node nodes[] = {{0,0,0}, {100,0,1}, {5000,0,2}, {0,0,2}};
static Edge edges[] = {{1,1000,7,0}, {2,49000,7,0}};
static uint8_t access[] = {7, 7 | (7<<4), 7<<4};
static Map map = {
    .lat=53.536, .lon=49.41, .m_per_lon=66123,
    .nodes=nodes, .edges=edges, .access=access, .node_count=3, .edge_count=2,
    .demo={{0,0},{5000,0}}
};

enum { SECOND = 1000000 };

static void check_browsing(const Nav *n, Point p)
{
    assert(!n->follow && n->cursor && n->center.x==p.x && n->center.y==p.y);
}

static void check_returned(const Nav *n, const Nav *before)
{
    assert(n->follow && !n->cursor && !n->return_left);
    assert(n->center.x==before->position.x && n->center.y==before->position.y);
    assert(n->playing==before->playing && n->gps==before->gps);
    assert(n->leg==before->leg && n->leg_metres==before->leg_metres);
    assert(n->travelled==before->travelled && n->route_version==before->route_version);
    assert(n->route.ids==before->route.ids && n->notice==before->notice);
}

static void test_demo(void)
{
    Nav n;
    nav_init(&n,&map);
    assert(n.result==ROUTED && n.route.count==3);
    nav_pan(&n,2,-1);
    Point here=n.center;
    nav_follow_tick(&n,30*SECOND,15,1);
    check_browsing(&n,here); /* A route preview is not a running demo. */
    n.follow_zoom=1;
    nav_play(&n);
    assert(n.playing && n.follow && n.level==1);
    nav_pan(&n,2,0);
    nav_follow_tick(&n,14*SECOND,15,1);
    assert(n.return_left==1 && !n.follow);
    nav_pan(&n,0,-1);
    here=n.center;
    n.level=3; /* The user zoomed out while browsing. */
    for (int i=0;i<14;i++) {
        nav_advance(&n,1);
        nav_follow_tick(&n,SECOND,15,1);
        check_browsing(&n,here);
        assert(n.return_left==14-i);
    }
    nav_follow_tick(&n,60*SECOND,15,0); /* A menu covers the map. */
    nav_follow_tick(&n,SECOND-1,15,1);
    check_browsing(&n,here);
    Nav before=n;
    assert(nav_follow_tick(&n,1,15,1));
    check_returned(&n,&before);
    assert(n.level==3 && n.leg==1 && n.travelled>0);
    nav_advance(&n,1);
    assert(n.center.x==n.position.x && n.position.x>before.position.x);

    nav_pan(&n,-1,1);
    here=n.center;
    nav_follow_tick(&n,90*SECOND,0,1);
    check_browsing(&n,here);
    assert(!n.return_left);
    before=n;
    nav_play(&n); /* First START centres, second START stops. */
    check_returned(&n,&before);
    nav_play(&n);
    assert(!n.playing && !n.follow && !n.cursor);

    nav_play(&n);
    nav_pan(&n,-1,0);
    nav_follow_tick(&n,5*SECOND-1,5,1);
    assert(!n.follow && n.return_left==1);
    assert(nav_follow_tick(&n,1,5,1));
    assert(n.follow && !n.cursor);
    nav_pan(&n,2,1);
    nav_advance(&n,100);
    assert(n.arrived && !n.playing);
    here=n.center;
    nav_follow_tick(&n,30*SECOND,15,1);
    check_browsing(&n,here);
    assert(n.notice==NOTICE_ARRIVAL);
    route_free(&n.route);
}

static void fix_at(Nav *n,int x,int y,int speed)
{
    GpsFix fix={.lat=map.lat-y/111320.0, .lon=map.lon+x/map.m_per_lon,
                .speed_kmh=speed, .course=90, .satellites=7};
    nav_receive(n,1,&fix);
}

static void test_gps(void)
{
    Nav n;
    nav_init(&n,&map);
    nav_receive(&n,0,NULL);
    n.follow_zoom=2;
    nav_play(&n);
    fix_at(&n,0,0,0);
    assert(n.gps==GPS_OK && n.gps_locked && n.follow && n.level==2);
    nav_pan(&n,0,-2);
    Point here=n.center;
    for (int i=0;i<20;i++) {
        fix_at(&n,0,0,0);
        nav_follow_tick(&n,SECOND,15,1);
        check_browsing(&n,here); /* Parked. */
    }
    fix_at(&n,10,0,36);
    nav_pan(&n,-1,1);
    n.level=3;
    here=n.center;
    for (int i=1;i<=15;i++) {
        fix_at(&n,10+i*10,0,36);
        Nav before=n;
        int dirty=nav_follow_tick(&n,SECOND,15,1);
        if (i<15) check_browsing(&n,here);
        else {
            assert(dirty && n.level==3 && n.position.x==160);
            check_returned(&n,&before);
        }
    }
    nav_pan(&n,-2,0);
    here=n.center;
    for (int i=0;i<20;i++) {
        fix_at(&n,160,10000,36);
        assert(n.gps_suspect && n.position.y==0);
        nav_follow_tick(&n,SECOND,15,1);
        check_browsing(&n,here);
    }
    nav_receive(&n,0,NULL);
    assert(n.gps==SEARCHING);
    nav_follow_tick(&n,20*SECOND,15,1);
    check_browsing(&n,here);
    fix_at(&n,170,0,36);
    Nav before=n;
    nav_play(&n);
    check_returned(&n,&before);

    n.to=(Point){170,3000};
    nav_rebuild(&n);
    assert(n.result==NO_ROAD);
    nav_pan(&n,2,0);
    here=n.center;
    nav_follow_tick(&n,20*SECOND,15,1);
    check_browsing(&n,here);
    route_free(&n.route);
}

static void test_no_speed(void)
{
    Nav n;
    nav_init(&n,&map);
    nav_mode(&n);
    assert(n.mode==FOOT && n.result==ROUTED);
    nav_receive(&n,0,NULL);
    nav_play(&n);
    fix_at(&n,0,0,-1);
    nav_pan(&n,0,3);
    Point here=n.center;
    /* A receiver without velocity must distinguish drift at rest from
       steady walking. A pedestrian may take many fixes to move 12 m. */
    for (int i=0;i<20;i++) {
        fix_at(&n,i%3-1,0,-1);
        nav_follow_tick(&n,SECOND,5,1);
        check_browsing(&n,here);
    }
    for (int x=1;x<=30;x++) {
        fix_at(&n,x,0,-1);
        nav_follow_tick(&n,SECOND,5,1);
    }
    assert(n.follow && !n.cursor && n.center.x==30);
    nav_pan(&n,0,3);
    here=n.center;
    for (int i=0;i<10;i++) {
        fix_at(&n,30,0,0);
        nav_follow_tick(&n,SECOND,5,1);
        check_browsing(&n,here);
    }
    route_free(&n.route);
}

static void test_receiver_reports(void)
{
    Nav n;
    nav_init(&n,&map);
    nav_report(&n,0,NULL,1);
    nav_play(&n);
    GpsReport r={.state=GPS_WORKING,.mode=2,.utc=20,.speed_valid=1,
                 .fix={.lat=map.lat,.lon=map.lon,.speed_kmh=36,.course=90,.satellites=7}};
    nav_report(&n,1,&r,2);
    nav_pan(&n,1,1);
    Point here=n.center;
    /* A receiver repeating an old timestamp cannot count as motion. */
    for (unsigned i=0;i<8;i++) {
        nav_report(&n,1,&r,3+i);
        nav_follow_tick(&n,SECOND,5,1);
        check_browsing(&n,here);
    }
    /* The hardware reports speed=0 and speed_valid=0 for missing speed. */
    r.speed_valid=0;
    r.fix.speed_kmh=0;
    for (unsigned i=0;i<10;i++) {
        r.utc++;
        r.fix.lon=map.lon+(i+1)*10.0/map.m_per_lon;
        nav_report(&n,1,&r,11+i);
        nav_follow_tick(&n,SECOND,5,1);
    }
    assert(n.follow && !n.cursor && n.center.x==100);
    route_free(&n.route);
}

int main(void)
{
    test_demo();
    test_gps();
    test_no_speed();
    test_receiver_reports();
    puts("Automatic and manual follow tests passed.");
    return 0;
}
