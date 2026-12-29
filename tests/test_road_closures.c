/* Run inside a fresh scratch directory with a copy or hard link of the
   Samara export named osm-samara.gpsmap. The test owns its patch file. */
#include "route.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define MAP "osm-samara.gpsmap/map.bin"
#define PATCH "osm-samara.gpspatch"

static void patch(Map *m,const char *kind,Point center,unsigned radius)
{
    GeoPoint geo=map_coordinates(m,center);
    assert(!fopen(PATCH,"rb"));
    FILE *f=fopen(PATCH,"wb");
    assert(f);
    fprintf(f,"20261201 20261231 %s %.9f %.9f %u\n",kind,geo.lat,geo.lon,radius);
    assert(fclose(f)==0);
    map_release_files(m);
    assert(map_reopen(m));
    assert(remove(PATCH)==0);
}

/* Independent distance check, including the interiors of long segments. */
static double distance_to_route(const Route *path,Point p)
{
    double best=1e20;
    for (unsigned i=1;i<path->count;++i) {
        Point a=path->points[i-1], b=path->points[i];
        double x=b.x-a.x,y=b.y-a.y,len=x*x+y*y;
        double t=len ? ((p.x-a.x)*x+(p.y-a.y)*y)/len : 0;
        t=fmax(0,fmin(t,1));
        best=fmin(best,hypot(p.x-a.x-t*x,p.y-a.y-t*y));
    }
    return best;
}

static void check(Map *m,unsigned mode,const char *kind,unsigned options)
{
    map_set_options(mode,options);
    map_set_departure(0,20261130,0);
    int start=map_nearest(m,m->demo[0],mode,0,500);
    int goal=map_nearest(m,m->demo[1],mode,1,500);
    assert(start>=0 && goal>=0);
    Route base={0},route={0};
    int ok=route_find(m,start,goal,mode,&base);
    printf("%s flags=%u base status %d, %u nodes, %u dm\n",kind,options,ok,base.count,base.dm);
    assert(ok==1 && base.count>2);
    unsigned detours=0,blocked=0,eligible=0;
    for (unsigned i=1;i<base.count;++i) {
        Point a=base.points[i-1],b=base.points[i];
        if (hypot(a.x-b.x,a.y-b.y)>=24) ++eligible;
    }
    unsigned seen=0;
    for (unsigned i=1;i<base.count && detours+blocked<12;++i) {
        Point a=base.points[i-1],b=base.points[i];
        if (hypot(a.x-b.x,a.y-b.y)<24) continue;
        if (seen++ < (detours+blocked)*(eligible-1)/11) continue;
        Point mid={(a.x+b.x)/2,(a.y+b.y)/2};
        assert(distance_to_route(&base,mid)<1);
        patch(m,kind,mid,8);
        map_set_departure(0,20261201,0);
        RoadClosure rule[16];
        assert(map_road_closures(m,mode,rule,16)==1);
        assert(!map_road_closures(m,mode==CAR?FOOT:CAR,rule,16));
        int ok=route_find(m,start,goal,mode,&route);
        assert(ok>=0);
        if (ok) {
            assert(route.count>1 && route.ids[0]==(unsigned)start && route.ids[route.count-1]==(unsigned)goal);
            assert(route.cost>=base.cost);
            assert(distance_to_route(&route,mid)>8);
            ++detours;
            route_free(&route);
        } else {
            assert(!route.count && !route.ids && !route.points);
            ++blocked;
        }
    }
    printf("%s flags=%u: %u detours, %u disconnected, no closed road crossed\n",kind,options,detours,blocked);
    assert(detours);
    Point at=base.points[0];
    patch(m,"road",at,5);
    map_set_departure(1,20261231,0);
    assert(!route_find(m,start,goal,mode,&route));
    assert(!route_find(m,start,start,mode,&route));
    assert(!route_find_accessible(m,start,goal,mode,m->demo[0],m->demo[1],&route));
    assert(!route.count && !route.ids && !route.points);
    map_set_departure(1,20270101,0);
    assert(route_find(m,start,goal,mode,&route)==1 && route.cost==base.cost && route.dm==base.dm);
    route_free(&route);
    route_free(&base);
}

int main(void)
{
    Map m;
    assert(map_open(&m,MAP));
    check(&m,CAR,"car",0);
    check(&m,FOOT,"foot",0);
    check(&m,BIKE,"bike",0);
    map_set_winter_mask(CAR|FOOT|BIKE);
    RoadChange *change=NULL;
    assert(region_prepare_change(&m,&change));
    region_finish_change(&m,change,1);
    check(&m,CAR,"car",ROUTE_SHORTEST | ROUTE_NO_TOLL);
    map_close(&m);
    return 0;
}
