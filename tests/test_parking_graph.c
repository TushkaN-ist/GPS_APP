#include "nav.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>

#define DIRECTORY "build/tests/parking-graph/"
#define INDEX DIRECTORY "parking.bin"
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))

/* A one-way GPS1 road runs 0 -> 1 -> 2 -> 3 -> 4. All three lots have a
   footpath to 4. A disconnected driveway 6 -> 5 and a dead-end footpath
   7 -> 8 put two unusable lots even closer to 4. */
static Node nodes[]={
    {0,0,0},{800,0,1},{900,0,4},{960,0,6},{1000,0,7},
    {1000,-20,7},{1000,-100,8},{1000,30,9},{1000,130,10},{0,0,10}
};
static Edge edges[]={
    {1,8000,CAR,0},
    {2,1000,CAR,0},{4,2000,FOOT,0},{7,2023,CAR,0},
    {3,600,CAR,0},{4,1000,FOOT,0},
    {4,400,CAR|FOOT,0},
    {4,200,FOOT,0},{5,800,CAR,0},{8,1000,FOOT,0}
};
static uint8_t access[COUNT(nodes)-1];
static Map map={
    .lat=53.536,.lon=49.41,.m_per_lon=66123,.directory=DIRECTORY,
    .node_count=COUNT(nodes)-1,.edge_count=COUNT(edges),
    .nodes=nodes,.edges=edges,.access=access,.demo={{0,0},{1000,0}}
};

typedef struct { int32_t x,y; uint32_t fee; } Lot;
static const Lot lots[]={{1000,-20,1},{800,0,1},{900,0,2},{961,0,0},{1000,30,2}};

static void write_index(const Lot *records,uint32_t count)
{
    const double coordinates[]={map.lat,map.lon,map.m_per_lon};
    /* MinGW's runtime lacks the C11 exclusive fopen mode. Refuse to
       overwrite anything in the private test directory. */
    assert(!fopen(INDEX,"rb") && errno==ENOENT);
    FILE *f=fopen(INDEX,"wb");
    assert(f && sizeof(Lot)==12 && fwrite("PRK1",4,1,f)==1);
    assert(fwrite(&count,4,1,f)==1 && fwrite(coordinates,sizeof(coordinates),1,f)==1);
    if (count) assert(fwrite(records,sizeof(*records),count,f)==count);
    assert(!fclose(f));
}

static void drive(Nav *n,unsigned filter,unsigned status,int end,unsigned metres)
{
    map_set_parking(filter);
    nav_init(n,&map);
    assert(n->result==ROUTED && n->mode==CAR && !n->walking);
    assert(n->parking==status && n->start==0 && n->end==end && !n->start_gap);
    assert(n->to.x==map.demo[1].x && n->to.y==map.demo[1].y);
    assert(n->walk_dm==10*metres && !!n->route.walk==!!metres);
    if (metres) {
        assert(n->route.walk->ids[0]==(unsigned)end);
        assert(n->route.walk->dm==n->walk_dm && !n->route.walk->ride_count);
    }
}

static void expect(unsigned filter,unsigned status,int end,unsigned metres)
{
    Nav n;
    drive(&n,filter,status,end,metres);
    route_free(&n.route);
}

static void check_filters(void)
{
    write_index(lots,COUNT(lots));
    expect(PARK_OFF,PARK_NONE,4,0);
    expect(PARK_FREE,PARK_UNPAID,1,200); /* 5 cannot be reached by car. */
    expect(PARK_PAID,PARK_CHARGED,2,100); /* 7 cannot reach 4 on foot. */
    Nav n;
    drive(&n,PARK_ANY,PARK_UNKNOWN,3,40);
    assert(n.parking_point.x==961 && nav_node(&n,n.end).x==960);
    assert(nav_remaining_metres(&n)==1000);

    /* No parking at a user stop or map boundary. Re-enable it only for
       the actual destination, then verify the handoff and arrival. */
    n.stop=1; n.stops=2;
    nav_rebuild(&n);
    assert(n.result==ROUTED && n.end==4 && n.parking==PARK_NONE && !n.route.walk);
    n.stop=2; n.part=1; n.parts=2; n.exit_node=2;
    nav_rebuild(&n);
    assert(n.result==ROUTED && n.end==2 && n.parking==PARK_NONE && !n.walk_dm);
    n.part=2;
    nav_rebuild(&n);
    assert(n.parking==PARK_UNKNOWN && n.end==3 && n.walk_dm==400);
    nav_play(&n);
    nav_advance(&n,18);
    assert(n.playing && n.walking && n.mode==FOOT && !n.notice && !n.arrived);
    assert(n.parking==PARK_NONE && !n.route.walk && nav_remaining_metres(&n)==40);
    nav_advance(&n,1);
    assert(n.arrived && n.notice==NOTICE_ARRIVAL);
    route_free(&n.route);
    assert(!remove(INDEX));
}

static void check_short_walk(void)
{
    /* Up to 15 m the parking space itself is the arrival point. Beyond
       that a selected lot must keep even a sub-50 m pedestrian route. */
    const int gaps[]={15,16,30,40,50};
    for (unsigned i=0;i<COUNT(gaps);i++) {
        int gap=gaps[i];
        nodes[3].x=1000-gap;
        edges[4].dm=(100-gap)*10;
        edges[6].dm=gap*10;
        Lot lot={nodes[3].x,0,1};
        write_index(&lot,1);
        expect(PARK_FREE,PARK_UNPAID,3,gap>15 ? gap : 0);
        assert(!remove(INDEX));
    }
}

static void check_fallback(void)
{
    expect(PARK_ANY,PARK_MISSING,4,0);
    write_index(NULL,0);
    expect(PARK_ANY,PARK_NOT_FOUND,4,0);
    assert(!remove(INDEX));
    write_index(lots+3,1); /* Unknown is neither free nor paid. */
    expect(PARK_FREE,PARK_NOT_FOUND,4,0);
    expect(PARK_PAID,PARK_NOT_FOUND,4,0);
    assert(!remove(INDEX));
    Lot broken={800,0,3};
    write_index(&broken,1);
    expect(PARK_ANY,PARK_MISSING,4,0);
    assert(!remove(INDEX));
    /* The ordinary automatic walk must survive a failed parking search. */
    map.demo[1]=(Point){1000,130};
    expect(PARK_PAID,PARK_MISSING,7,100);
    write_index(lots+3,1);
    expect(PARK_FREE,PARK_NOT_FOUND,7,100);
    assert(!remove(INDEX));
}

int main(void)
{
    for (unsigned i=0;i<map.node_count;i++)
        for (unsigned j=nodes[i].first;j<nodes[i+1].first;j++) {
            access[i]|=edges[j].modes;
            access[edges[j].to]|=edges[j].modes<<4;
        }
    map_set_options(FOOT,ROUTE_TRANSIT_MASK);
    check_filters();
    check_fallback();
    map.demo[1]=(Point){1000,0};
    check_short_walk();
    puts("GPS1 parking: fees, disconnected legs, short walks, stops and fallback passed.");
    return 0;
}
