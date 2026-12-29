/* Six standalone maps from Tolyatti to Moscow. No shared M5 atlas. */
#include "journey.h"
#include "view.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#endif

enum { REGIONS=6 };
static const char *names[REGIONS]={"osm-samara","osm-ulyanovsk","osm-penza",
                                   "osm-mordovia","osm-ryazan","osm-moscow"};
/* Original M5 city WLD1 demo pins, converted with map_coordinates:
   tolyatti/map.bin demo[0] and moscow/map.bin demo[1]. */
static const GeoPoint pins[2]={{53.5152084081926,49.2671894270519},
                               {55.7455982752425,37.6302981925510}};
static FILE *report;
static uint32_t pixels[STRIDE*HEIGHT];
static const MapEntry *regions[REGIONS];
#define REQUIRE(expr) do { if (!(expr)) { \
    fprintf(report,"FAIL at line %d: %s\n",__LINE__,#expr); return 0; } } while (0)

static int read_book(Picker *book,const Map *map,uint32_t expected)
{
    if (!book->ids) {
        char path[MAP_PATH];
        REQUIRE(map_path(map,"addresses.bin",path));
        search_init(book,map,path);
    }
    REQUIRE(book->ids && book->book.house_count==expected && book->book.street_count);
    REQUIRE(address_load(&book->book,book->book.street_count/2));
    return 1;
}

static int inspect_regions(const Catalog *list)
{
    REQUIRE(list->count==REGIONS && !list->incomplete);
    for (int i=0;i<REGIONS;i++) {
        char path[MAP_PATH],area[32];
        snprintf(path,sizeof path,"maps/%s.gpsmap/map.bin",names[i]);
        for (int k=0;k<list->count;k++)
            if (!strcasecmp(list->entries[k].path,path)) regions[i]=&list->entries[k];
        const MapEntry *entry=regions[i];
        REQUIRE(entry && !entry->problem && entry->houses);
        Map map;
        REQUIRE(map_open(&map,entry->path));
        REQUIRE(map.regional==2 && !*map.shared && border_area(&map,area));
        REQUIRE(!strcmp(area,names[i]));
        Picker book={0};
        REQUIRE(read_book(&book,&map,entry->houses));
        REQUIRE(address_load(&book.book,book.book.street_count-1));
        MapView view=view_north_up(map.demo[0],3);
        REQUIRE(view_draw(&view,&map,pixels));
        fprintf(report,"%s houses=%u\n",area,entry->houses);
        search_free(&book);
        map_close(&map);
    }
    return 1;
}

static int run_trip(const Catalog *list,int reverse)
{
    int start=reverse ? REGIONS-1 : 0,end=reverse ? 0 : REGIONS-1;
    Journey j={0};
    Picker book={0},destination={0};
    Point goal;
    Map map,target;
    REQUIRE(map_open(&map,regions[start]->path) && map_preview(&target,regions[end]->path));
    REQUIRE(!map_same_atlas(&map,&target));
    Nav n;
    nav_init_map(&n,&map);
    nav_set_mode(&n,CAR);
    REQUIRE(map_project(&map,pins[reverse].lat,pins[reverse].lon,&n.from));
    REQUIRE(map_project(&target,pins[!reverse].lat,pins[!reverse].lon,&goal));
    n.center=n.from;
    n.plan=ORIGIN_ONLY;
    REQUIRE(journey_available(&n,&target));
    /* The destination picker holds its address index during planning. */
    REQUIRE(read_book(&destination,&target,regions[end]->houses));
    const char *why=journey_plan(&j,&n,&book,list,&target,goal,target.city,NULL);
    if (why) fprintf(report,"route error %s\n",why);
    REQUIRE(!why && n.result==ROUTED && n.part==1 && nav_transit(&n));
    search_free(&destination);
    map_close(&target);
    REQUIRE(read_book(&book,&map,regions[start]->houses));
    unsigned count=n.parts,planned=n.route.dm+n.onward_dm,measured=0;
    REQUIRE(planned>7500000 && planned<16000000);
    fprintf(report,"%s metres=%u legs=%u\n",reverse?"MSK-TLT":"TLT-MSK",planned/10,count);
    unsigned seen[REGIONS]={0},distinct=0;
    nav_play(&n);
    for (unsigned leg=1;leg<=count;leg++) {
        REQUIRE(n.part==leg && n.parts==count && n.result==ROUTED && n.route.count);
        REQUIRE(n.playing && n.follow && !n.arrived && !n.crossing);
        char area[32];
        REQUIRE(border_area(n.map,area));
        int i=0;
        while (i<REGIONS && strcmp(area,names[i])) ++i;
        REQUIRE(i<REGIONS && (leg>1 || i==start) && (leg<count || i==end));
        if (!seen[i]++) distinct++;
        /* On a crossing journey_sync must open the new book on its own. */
        REQUIRE(book.ids && read_book(&book,n.map,regions[i]->houses));
        REQUIRE(nav_transit(&n)==(leg<count));
        fprintf(report,"  %s dm=%u houses=%u\n",area,n.route.dm,book.book.house_count);
        fflush(report);
        unsigned version=n.route_version;
        measured+=n.route.dm;
        GeoPoint finish=map_coordinates(n.map,nav_at(&n,n.route.count-1));
        nav_advance(&n,n.route.dm/(10.f*DEMO_SPEED)+1);
        if (leg<count) {
            REQUIRE(n.crossing && !n.arrived && n.notice!=NOTICE_ARRIVAL);
            journey_sync(&j,&n,&book);
            REQUIRE(!n.crossing && n.route_version!=version && n.part==leg+1 && n.route.count);
            GeoPoint begin=map_coordinates(n.map,nav_at(&n,0));
            REQUIRE(fabs(finish.lat-begin.lat)<0.00002 && fabs(finish.lon-begin.lon)<0.00010);
        } else {
            if (n.walking) {
                REQUIRE(n.playing && n.mode==FOOT && n.route.count);
                measured+=n.route.dm;
                fprintf(report,"  walk dm=%u\n",n.route.dm);
                nav_advance(&n,n.route.dm/(10.f*DEMO_SPEED)+1);
            }
            journey_sync(&j,&n,&book);
            REQUIRE(n.arrived && n.notice==NOTICE_ARRIVAL && !n.end_gap);
            REQUIRE(n.to.x==goal.x && n.to.y==goal.y && !n.onward_dm);
        }
    }
    REQUIRE(distinct>=4 && measured<=planned+count && planned<=measured+count);
    fprintf(report,"arrived regions=%u measured_dm=%u\n",distinct,measured);
    search_free(&book);
    journey_close(&j);
    route_free(&n.route);
    map_close(&map);
    return 1;
}

static int schedule_case(Map *map,GeoPoint a,GeoPoint b,unsigned flags,unsigned kind,const char *label)
{
    Point from,to;
    REQUIRE(map_project(map,a.lat,a.lon,&from) && map_project(map,b.lat,b.lon,&to));
    map_set_transfer_minutes(2);
    map_set_options(FOOT,flags);
    /* Check the same stations with a train cancellation and, separately,
       a closed metro line. The middle date is unrestricted. */
    for (unsigned date=20261228;date<=(kind==2 ? 20261230u : 20261229u);date++) {
        map_set_departure(1,date,7*3600+45*60);
        LineClosure lines[16];
        REQUIRE(map_line_closures(map,lines,16)==(date==20261228 ? 3 : date==20261230 ? 1 : 0));
        Nav n;
        nav_init_map(&n,map);
        nav_set_mode(&n,FOOT);
        nav_address(&n,from,"",0);
        nav_address(&n,to,"",1);
        REQUIRE(n.result==ROUTED && n.route.timetable==1 && n.route.ride_count);
        int found=0,timed=0,metro1=0;
        fprintf(report,"date=%u rule=%s",date,label);
        for (unsigned i=0;i<n.route.ride_count;i++) {
            const RailRide *ride=n.route.rides+i;
            fprintf(report," %s@%u",ride->line,ride->departure);
            if (ride->type==kind && !strcmp(ride->line,label)) found=1;
            if (ride->type==kind && ride->scheduled) timed=1;
            if (ride->type==1 && !strcmp(ride->line,"1")) metro1=1;
        }
        fprintf(report,"\n");
        if (date!=20261230) REQUIRE(found==(date==20261229) && timed);
        if (kind==2) REQUIRE(metro1==(date!=20261230));
        route_free(&n.route);
    }
    return 1;
}

static int check_changes(void)
{
    Map m;
    REQUIRE(map_open(&m,regions[0]->path));
    RoadClosure closures[16];
    map_set_departure(0,20300407,0);
    REQUIRE(map_road_closures(&m,CAR,closures,16)==1 && closures[0].radius==35);
    REQUIRE(!map_road_closures(&m,BIKE,closures,16));
    map_set_departure(0,20300408,0);
    REQUIRE(!map_road_closures(&m,CAR,closures,16));
    map_close(&m);
    REQUIRE(map_open(&m,regions[5]->path));
    map_release_files(&m);
    REQUIRE(map_reopen(&m));
    REQUIRE(schedule_case(&m,(GeoPoint){55.789310097,37.679895482},
        (GeoPoint){55.914822134,37.761744897},ROUTE_RAIL_MASK,2,"7108"));
    REQUIRE(schedule_case(&m,(GeoPoint){55.823158462,37.641331815},
        (GeoPoint){55.875871362,37.620329354},ROUTE_BUS,3,"533"));
    map_close(&m);
    return 1;
}

#ifndef __psp__
/* Run with only the Moscow map, then again with an incompatible data file.
   The rail routes must still load as untimed lines from the base map. */
static int check_base(void)
{
    Map m;
    REQUIRE(map_open(&m,"maps/osm-moscow.gpsmap/map.bin"));
    Point a,b;
    REQUIRE(map_project(&m,55.789310097,37.679895482,&a));
    REQUIRE(map_project(&m,55.914822134,37.761744897,&b));
    map_set_options(FOOT,ROUTE_RAIL_MASK);
    map_set_departure(1,20261228,7*3600+45*60);
    Nav n;
    nav_init_map(&n,&m);
    nav_set_mode(&n,FOOT);
    nav_address(&n,a,"",0);
    nav_address(&n,b,"",1);
    REQUIRE(n.result==ROUTED && n.route.ride_count && n.route.timetable!=1);
    for (unsigned i=0;i<n.route.ride_count;i++) REQUIRE(!n.route.rides[i].scheduled);
    route_free(&n.route);
    map_close(&m);
    fprintf(report,"Standalone Moscow with estimated transit times OK\n");
    return 1;
}
#endif

int main(void)
{
#ifdef __psp__
    report=fopen("ms0:/road6-result.txt","w");
    if (!report) { sceKernelExitGame(); return 1; }
#else
    report=stdout;
    FILE *standalone=fopen("test-base-only","rb");
    if (standalone) { fclose(standalone); return !check_base(); }
#endif
    Catalog list={0};
    catalog_scan(&list,NULL);
    map_set_departure(1,20261229,0);
    int ok=inspect_regions(&list) && run_trip(&list,0) && run_trip(&list,1) && check_changes();
    if (ok) {
        map_set_winter_mask(CAR);
        map_set_options(CAR,ROUTE_NO_TOLL);
        fprintf(report,"Winter, no tolls\n");
        ok=run_trip(&list,0);
    }
    catalog_free(&list);
    fprintf(report,"%s\n",ok ? "ROAD6 OK" : "ROAD6 FAILED");
#ifdef __psp__
    fclose(report);
    sceKernelExitGame();
#endif
    return !ok;
}
