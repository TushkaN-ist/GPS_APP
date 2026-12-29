/* Two tram stops near a bus. The first is closer, but isolated. Only the
   second has a way through, via a corner on the real pedestrian graph. */
#include "nav.h"
#include "maneuver.h"
#include <zlib.h>
#include "region_format.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define DIR "build/tests/transfers/"
enum { START, BUS, BLOCKED, BEND, TRAM, END, N };
static const Point pts[N]={{100,100},{3000,100},{3100,100},{3100,210},{3200,100},{6400,100}};
static uint32_t ids[N];
static void roads(unsigned mode)
{
    char path[80];
    snprintf(path,sizeof(path),DIR "roads%u.bin",mode);
    FILE *f=fopen(path,"wb");
    assert(f);
    unsigned base=sizeof(RoadHeader)+4*(GRID_CELLS+1),begin=base+sizeof(Snap)*N;
    RoadHeader header={"MCH2",1,mode,N,begin,begin+N*sizeof(Place)+2*sizeof(Link),2,0};
    uint32_t x=begin;
    for (unsigned i=0;i<N;i++) {
        ids[i]=x;
        x+=sizeof(Place)+(i==BUS || i==BEND ? sizeof(Link) : 0);
    }
    assert(x==header.bytes);
    if (mode==FOOT) {
        /* Single OPT1 page with no changes to the distance weights. */
        FILE *opt=fopen(DIR "opt2.bin","wb");
        uint32_t data[]={0,1,FOOT,header.bytes,0,begin,40,1,40,40};
        memcpy(data,"OPT1",4);
        assert(opt && fwrite(data,sizeof(data),1,opt)==1 && !fclose(opt));
    }
    assert(fwrite(&header,sizeof(header),1,f)==1);
    static uint32_t grid[GRID_CELLS+1];
    unsigned index=0;
    for (unsigned i=0;i<=GRID_CELLS;i++) {
        grid[i]=base+index*sizeof(Snap);
        while (index<N && i==(unsigned)((GRID_SIDE/2)*GRID_SIDE+GRID_SIDE/2+(pts[index].x>>11))) ++index;
    }
    assert(index==N && fwrite(grid,sizeof(grid),1,f)==1);
    for (unsigned i=0;i<N;i++) {
        Snap s={(pts[i].x&2047)|CAN_USE,pts[i].y|CAN_USE,ids[i]};
        assert(fwrite(&s,sizeof(s),1,f)==1);
    }
    for (unsigned i=0;i<N;i++) {
        Place p={pts[i].x,pts[i].y,i==BUS || i==BEND,0};
        assert(fwrite(&p,sizeof(p),1,f)==1);
        if (p.forward) {
            Link l={ids[i==BUS ? BEND : TRAM],1487,0};
            assert(fwrite(&l,sizeof(l),1,f)==1);
        }
    }
    assert(!fclose(f));
}

static void transit(unsigned flags,int broken,unsigned platform)
{
    FILE *f=fopen(DIR "transit.bin","wb");
    assert(f);
    const char strings[]="Stop\0Bus\0Bad\0Good";
    uint32_t h[]={0,1,N,3,6,sizeof(strings)};
    memcpy(h,"TRN1",4);
    assert(fwrite(h,sizeof(h),1,f)==1);
    for (unsigned i=0;i<N;i++) {
        int32_t s[]={pts[i].x,pts[i].y,0};
        assert(fwrite(s,sizeof(s),1,f)==1);
    }
    for (unsigned i=0;i<3;i++) {
        uint32_t l[]={2*i,2|((i ? 4u : 3u)<<16),5+4*i,i};
        assert(fwrite(l,sizeof(l),1,f)==1);
    }
    uint32_t calls[][3]={
        {START|(1u<<16),2900,300},{BUS|(2u<<16),0,0},
        {BLOCKED|(1u<<16),3300,310},{END|(2u<<16),0,0},
        {platform|(flags<<16),3200,340},{END|(2u<<16),0,0}
    };
    if (broken) calls[4][0]|=0xffff;
    assert(fwrite(calls,sizeof(calls),1,f)==1);
    assert(fwrite(strings,sizeof(strings),1,f)==1 && !fclose(f));
}

/* Same graph with the clock enabled. A straight 200 m transfer takes
   154 seconds, the actual 297.4 m via BEND takes 229. This costs a tram. */
static void write_file(const char *file,const void *ptr,unsigned bytes)
{
    FILE *f=fopen(file,"wb");
    assert(f && fwrite(ptr,1,bytes,f)==bytes && !fclose(f));
}

static void scheduled(void)
{
    uint8_t map[112]={'W','L','D','1',1},trn[256];
    write_file(DIR "map.bin",map,sizeof(map));
    FILE *f=fopen(DIR "transit.bin","rb");
    assert(f);
    unsigned bytes=fread(trn,1,sizeof(trn),f);
    assert(feof(f) && !fclose(f));
    write_file(DIR "scheduled.bin",trn,bytes);
    /* Monday 08:00, next at 08:20, also a 25:00 night service.
       The inaccessible tram is always tempting. On the good tram a
       later express overtakes the 08:11 stopping service. */
    uint32_t data[]={
        20261228,20261231,1, 20261228,20261231,2,
        0,0,3|(1<<16), 3,2,1|(1<<16), 4,4,5|(2<<16)
    };
    uint16_t trips[][3]={
        {480,0,0},{500,0,0},{1500,0,0},
        {487,0,0},
        {70,1,1},{488,0,1},{491,0,0},{492,0,1},{511,0,1}
    };
    uint8_t times[]={0,5,0,4,0,20,0,6};
    uLong sum=crc32(0,(const Bytef *)data,sizeof(data));
    sum=crc32(sum,(const Bytef *)trips,sizeof(trips));
    sum=crc32(sum,times,sizeof(times));
    uint32_t h[]={0,1,crc32(0,map,sizeof(map)),crc32(0,trn,bytes),3,0,2,9,sizeof(times),sum};
    memcpy(h,"SCH1",4);
    f=fopen(DIR "schedule.bin","wb");
    assert(f && fwrite(h,sizeof(h),1,f)==1 && fwrite(data,sizeof(data),1,f)==1 &&
           fwrite(trips,sizeof(trips),1,f)==1 && fwrite(times,sizeof(times),1,f)==1 && !fclose(f));
}

static void timetable_tests(Map *m)
{
    assert(map_day(20000101)==0 && map_day(20240229)+1==map_day(20240301));
    assert(map_day(20260229)<0 && map_day(20260100)<0);
    map_set_options(FOOT,ROUTE_BUS|ROUTE_TRAM);
    map_set_departure(1,20261228,480*60);
    scheduled();
    Route r={0};
    assert(map_transfer_minutes()==TRANSFER_DEFAULT_MINUTES);
    map_set_transfer_minutes(0);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1);
    assert(r.timetable==1 && r.ride_count==2 && r.rides[0].scheduled && r.rides[1].scheduled);
    assert(r.rides[0].departure==480*60 && r.rides[0].arrival==485*60 && !r.rides[0].wait);
    assert(r.rides[1].departure==492*60 && r.rides[1].arrival==498*60);
    assert(r.rides[1].wait==7*60-229 && r.cost==18*60*13);
    route_free(&r);

    /* A 229 s walk leaves 191 s. A three-minute reserve fits. A
       four-minute reserve fits only the optimistic 200 m walk. */
    unsigned bike_version=map_timetable_version(BIKE);
    unsigned foot_version=map_timetable_version(FOOT);
    for (unsigned minutes=3;minutes<=5;minutes++) {
        map_set_transfer_minutes(minutes);
        assert(route_find(m,ids[START],ids[END],FOOT,&r)==1);
        assert(r.ride_count==2 && r.rides[0].departure==480*60 && !r.rides[0].wait);
        assert(r.rides[1].departure==(minutes==3 ? 492u : 511u)*60);
        assert(r.rides[1].wait==(minutes==3 ? 7u : 26u)*60-229);
        assert(r.cost==(minutes==3 ? 18u : 37u)*60*13);
        route_free(&r);
    }
    assert(map_timetable_version(BIKE)==bike_version && map_timetable_version(FOOT)!=foot_version);
    map_set_transfer_minutes(31);
    assert(map_transfer_minutes()==30);
    /* There is still a valid connection after midnight. */
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1);
    assert(r.rides[1].departure==(1440+70)*60 && r.rides[1].wait>=30*60);
    route_free(&r);
    map_set_transfer_minutes(0);

    map_set_departure(1,20261228,480*60+1);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1);
    assert(r.rides[0].departure==500*60 && r.rides[0].wait==1199 && r.rides[1].departure==511*60);
    route_free(&r);
    map_set_departure(1,20261229,59*60);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1);
    assert(r.rides[0].departure==3600 && r.rides[1].departure==4200 && r.rides[1].wait==71);
    route_free(&r);
    map_set_transfer_minutes(2);
    assert(!route_find(m,ids[START],ids[END],FOOT,&r));
    map_set_transfer_minutes(0);
    map_set_departure(1,20261229,61*60);
    assert(!route_find(m,ids[START],ids[END],FOOT,&r)); /* last bus gone */
    map_set_transfer_minutes(30);
    map_set_departure(0,0,0);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1 && !r.timetable && !r.rides[0].scheduled);
    assert(r.cost==2974u+13*(300+300+240+340));
    route_free(&r);
    map_set_departure(1,20310101,0);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1 && r.timetable==-1 && !r.rides[0].scheduled);
    route_free(&r);

    map_set_transfer_minutes(0);
    /* At the same stop there is no walk. Departure exactly at the
       threshold is accepted. An extra minute requires a later tram. */
    transit(1,0,BUS);
    scheduled();
    map_set_departure(1,20261228,480*60);
    for (unsigned minutes=3;minutes<=4;minutes++) {
        map_set_transfer_minutes(minutes);
        assert(route_find(m,ids[START],ids[END],FOOT,&r)==1);
        assert(r.ride_count==2 && r.rides[1].first==r.rides[0].last);
        assert(r.rides[1].wait==(minutes==3 ? 3u : 7u)*60);
        route_free(&r);
    }
    transit(1,0,TRAM);
    scheduled();
    map_set_transfer_minutes(0);
    /* Freeze then advance the planning clock in lieu of waiting in real time. */
    map_set_departure(1,20261228,479*60);
    m->m_per_lon=111320;
    Nav n={.map=m,.plan=TRIP,.mode=FOOT,.to=pts[END],.from=pts[START],
           .position=pts[START],.gps=GPS_OK,.gps_locked=1};
    nav_rebuild(&n);
    assert(n.result==ROUTED && n.route.ride_count==2 && n.route.rides[0].departure==480*60);
    map_set_transfer_minutes(5);
    nav_profile_changed(&n);
    assert(n.route.ride_count==2 && n.route.rides[1].departure==511*60);
    map_set_transfer_minutes(2);
    nav_profile_changed(&n);
    assert(n.route.ride_count==2 && n.route.rides[1].departure==492*60);
    GeoPoint pos=map_coordinates(m,n.position);
    GpsFix fix={.lat=pos.lat,.lon=pos.lon};
    unsigned version=n.route_version;
    map_set_departure(1,20261228,480*60+59);
    for (int i=0;i<4;i++) nav_receive(&n,1,&fix);
    map_set_departure(1,20261228,481*60);
    for (int i=0;i<2;i++) nav_receive(&n,1,&fix);
    assert(n.route_version==version);
    nav_receive(&n,1,&fix);
    assert(n.route_version==version+1 && n.notice==NOTICE_REROUTE);
    assert(n.route.ride_count==2 && n.route.rides[0].departure==500*60);
    assert(n.route.rides[1].wait>=2*60);
    map_set_transfer_minutes(0);
    assert(maneuver_next(&n).type==TURN_BOARD);
    route_free(&n.route);

    /* A mismatched TRN1, truncated SCH1 and absent data must all preserve the base graph. */
    write_file(DIR "scheduled.bin","TRN1",4);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1 && r.timetable==-1);
    route_free(&r);
    scheduled();
    write_file(DIR "schedule.bin","SCH1",4);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1 && r.timetable==-1);
    route_free(&r);
    assert(!remove(DIR "schedule.bin") && !remove(DIR "scheduled.bin"));
    map_set_departure(1,0,0);
}

/* A separately published train, with a dwell time before departure.
   Verify the RLT1 reader without a Moscow download or a wall clock. */
static void rail_clock_tests(Map *m)
{
    uint8_t graph[256];
    FILE *f=fopen(DIR "transit.bin","rb");
    assert(f);
    unsigned size=fread(graph,1,sizeof(graph),f);
    assert(feof(f) && !fclose(f));
    for (unsigned i=0;i<3;i++) graph[24+12*N+i*16+6]=i ? 2 : 1;
    write_file(DIR "transit.bin",graph,size);
    uint32_t file[]={
        0,1,crc32(0,graph,size),0,20261227,20270125,3,4,1,2,0,
        1,UINT32_MAX,UINT32_MAX,
        480*60,79200,481*60,79200,482*60,79200,483*60,79200,
        0,2|(2u<<16),6012,0,
        TRAM|(1u<<16),3200,490|(492u<<16),END|(2u<<16),0,500|(500u<<16)
    };
    memcpy(file,"RLT1",4);
    file[10]=crc32(0,(const Bytef *)(file+11),sizeof(file)-44);
    write_file(DIR "railtime.bin",file,sizeof(file));
    Route r={0};
    map_set_options(FOOT,ROUTE_METRO|ROUTE_TRAIN);
    map_set_departure(1,20261228,479*60);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1 && r.timetable==1 && r.ride_count==2);
    assert(r.rides[0].scheduled==2 && r.rides[0].departure==480*60 && r.rides[0].arrival==485*60);
    assert(r.rides[1].scheduled==1 && !strcmp(r.rides[1].line,"6012"));
    assert(r.rides[1].departure==492*60 && r.rides[1].arrival==500*60 && r.rides[1].wait==191);
    route_free(&r);
    map_set_transfer_minutes(4);
    assert(!route_find(m,ids[START],ids[END],FOOT,&r));
    map_set_transfer_minutes(0);
    /* 31 Dec and 1 Jan are both odd. The service after midnight must
       select the correct parity even when projected from the previous day. */
    map_set_departure(1,20261231,23*3600+40*60);
    assert(route_find(m,ids[START],ids[END],FOOT,&r)==1 && r.timetable==1);
    assert(r.rides[0].departure==(1440+481)*60);
    route_free(&r);
    map_set_departure(1,20261228,479*60);
    for (unsigned fault=0;fault<4;fault++) {
        uint32_t tmp[sizeof(file)/4];
        memcpy(tmp,file,sizeof(file));
        if (fault==0) tmp[2]^=1; /* Different graph */
        if (fault==1) tmp[10]^=1; /* Broken payload */
        if (fault==2) {
            tmp[26]=N|(1u<<16);
            tmp[10]=crc32(0,(const Bytef *)(tmp+11),sizeof(tmp)-44);
        }
        write_file(DIR "railtime.bin",tmp,fault==3 ? 36 : sizeof(tmp));
        assert(route_find(m,ids[START],ids[END],FOOT,&r)==1 && r.timetable==-1 && r.ride_count==2);
        assert(!r.rides[0].scheduled && !r.rides[1].scheduled);
        route_free(&r);
    }
    /* v2 inserts a date mask between the metro windows and train records.
       28 Dec is day 2. A missed train may be boarded the next day only
       if the origin calendar explicitly includes that date. */
    uint32_t v2[sizeof(file)/4+1];
    memcpy(v2,file,22*4);
    memcpy(v2+23,file+22,sizeof(file)-22*4);
    v2[1]=2;
    unsigned masks[]={4,4,8,2,4,0,1u<<31};
    unsigned dates[]={20261228,20261229,20261228,20261228,20261228,20261228,20261228};
    unsigned board[]={492,0,1440+492,492,0,0,0};
    for (unsigned i=0;i<sizeof(masks)/sizeof(*masks);i++) {
        unsigned offset=(i==3 || i==4) ? 1440 : 0;
        v2[22]=masks[i];
        v2[29]=(offset+490)|((offset+492)<<16);
        v2[32]=(offset+500)|((offset+500)<<16);
        v2[10]=crc32(0,(const Bytef *)(v2+11),sizeof(v2)-44);
        write_file(DIR "railtime.bin",v2,sizeof(v2));
        map_set_departure(1,dates[i],i==2 ? 501*60 : 479*60);
        int found=route_find(m,ids[START],ids[END],FOOT,&r);
        if (i>=5) assert(found==1 && r.timetable==-1 && !r.rides[1].scheduled);
        else if (!board[i]) assert(!found);
        else assert(found==1 && r.timetable==1 && r.ride_count==2 &&
                    r.rides[1].departure==board[i]*60);
        route_free(&r);
    }
    assert(!remove(DIR "railtime.bin"));
    map_set_departure(1,0,0);
}

int main(void)
{
    Map m={.regional=2,.directory=DIR};
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) roads(mode);
    assert(region_open_roads(&m));
    Route r={0};
    transit(1,0,TRAM);
    map_set_departure(0,0,0); /* Ignore fixtures left by a previous interrupted run. */
    /* A direct walk remains available even if a mode is missing, the stops
       are out of range, or no connection beats the selected objective. */
    static const struct { unsigned flags,reason; } walking[]={
        {0,TRANSIT_NONE},
        {ROUTE_METRO,TRANSIT_NO_LINES},
        {ROUTE_BUS,TRANSIT_NO_START},
        {ROUTE_TRAM,TRANSIT_NO_END},
        {ROUTE_BUS|ROUTE_TRAM,TRANSIT_NOT_FASTER},
        {ROUTE_BUS|ROUTE_TRAM|ROUTE_SHORTEST,TRANSIT_NOT_SHORTER}
    };
    for (unsigned i=0;i<sizeof(walking)/sizeof(*walking);i++) {
        map_set_options(FOOT,walking[i].flags);
        assert(route_find(&m,ids[BUS],ids[TRAM],FOOT,&r)==1);
        assert(!r.ride_count && r.transit_status==walking[i].reason);
        route_free(&r);
    }
    map_set_options(FOOT,ROUTE_BUS);
    assert(!route_find(&m,ids[START],ids[END],FOOT,&r));
    for (unsigned shortest=0;shortest<=1;shortest++) {
        map_set_options(FOOT,ROUTE_BUS|ROUTE_TRAM|shortest);
        assert(route_find(&m,ids[START],ids[END],FOOT,&r)==1);
        assert(r.transit_status==TRANSIT_NONE);
        assert(r.ride_count==2 && !strcmp(r.rides[0].line,"Bus") && !strcmp(r.rides[1].line,"Good"));
        unsigned a=r.rides[0].last,b=r.rides[1].first;
        assert(b==a+2 && r.ids[a]==ids[BUS] && r.ids[a+1]==ids[BEND] && r.ids[b]==ids[TRAM]);
        assert(!route_ride(&r,a) && !route_ride(&r,a+1));
        assert(r.dm==63973 && r.cost==(shortest ? 63974u : 2974u+13*(300+300+240+340)));
        route_free(&r);
    }
    timetable_tests(&m);
    rail_clock_tests(&m);
    map_set_options(FOOT,ROUTE_BUS|ROUTE_TRAM);
    transit(2,0,TRAM); /* exit only */
    assert(!route_find(&m,ids[START],ids[END],FOOT,&r));
    transit(1,1,TRAM);
    assert(!route_find(&m,ids[START],ids[END],FOOT,&r));
    assert(route_find(&m,ids[BUS],ids[TRAM],FOOT,&r)==1 && r.transit_status==TRANSIT_ERROR);
    route_free(&r);
    assert(!remove(DIR "transit.bin"));
    assert(route_find(&m,ids[BUS],ids[TRAM],FOOT,&r)==1 && !r.ride_count);
    assert(r.transit_status==TRANSIT_NO_DATA);
    route_free(&r);
    region_close_roads(&m);
    puts("Walk verification, scheduled transfers, missed bus, rail dwell, midnight, parity and fallback passed.");
    return 0;
}
