/* Same fixtures, planner and playback on the PC and the PSP. */
#include <stdint.h>
#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#include <malloc.h>
#define REPORT "ms0:/"
static unsigned now_us(void) { return sceKernelGetSystemTimeLow(); }
static int heap_bytes(void) { return mallinfo().uordblks; }
#else
#include <time.h>
#define REPORT "../pc/"
static unsigned now_us(void) { return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC); }
static int heap_bytes(void) { return 0; }
#endif
#include "journey.h"
#include "lang.h"
#include "maneuver.h"
#include <math.h>
#include <string.h>

typedef struct { const char *map; double lat,lon; } Pin;
enum { WEST,EAST,BESTYAKH,MAGADAN,YAKUTSK,PETERSBURG,KALININGRAD,VANINO,SAKHALIN,MOSCOW,
       SEVASTOPOL,KRASNODAR,CHUKOTKA_W,CHUKOTKA_E,ANADYR,UGOLNYE_KOPI,
       OMSUKCHAN,OMOLON,VILYUY_E,VILYUY_W,KOLYMA_N,KOLYMA_S,ONEGA_W,ONEGA_E };
static const Pin pins[]={
    /* R-504 nodes 2886242747 and 2226215408 are on the roads, not the
       ferry endpoints. They test both approaches and the missing link. */
    {"osm-yakutiya-yug",62.6371259,134.8006345},
    {"osm-yakutiya-yug",62.6761158,135.0401312},
    {"osm-yakutiya-yug",61.9585178,129.9085574},
    {"osm-magadanskaya-oblast",59.5642553,150.8078080},
    {"osm-yakutiya-yug",62.0279475,129.7322891},
    {"osm-sankt-peterburg",59.9387,30.315},
    {"osm-kaliningradskaya-oblast",54.7103585,20.5088643},
    {"osm-khabarovskiy-kray-yug",49.0904172,140.2608713},
    {"osm-sakhalinskaya-oblast",46.9569784,142.7272299},
    {"moscow",55.7522,37.6156},
    {"osm-sevastopol",44.6052129,33.5223930},
    {"osm-krasnodarskiy-kray",45.0356026,38.9774897},
    /* A-384 road pair w908501985 and w908498446 meets at the date line. */
    {"osm-chukotka-zapad",66.6406355,179.9980902},
    {"osm-chukotka-vostok",66.6401761,-179.9895716},
    {"osm-chukotka-zapad",64.7305937,177.5069577},
    {"osm-chukotka-zapad",64.7421280,177.6917508},
    {"osm-magadanskaya-oblast",62.5124384,155.7829431},
    {"osm-chukotka-zapad",65.2321900,160.5383849},
    {"osm-yakutiya-yugo-zapad",62.2435529,116.1734651},
    {"osm-yakutiya-yugo-zapad",62.2640960,116.1325890},
    {"osm-magadanskaya-oblast",63.9064110,145.4877210},
    {"osm-magadanskaya-oblast",63.8462150,145.5816940},
    {"osm-arkhangel-skaya-obl-yug",63.8992591,38.0623052},
    {"osm-arkhangel-skaya-obl-yug",63.9085381,38.0960738}
};

typedef struct { GeoPoint a,b; } Ports;
enum { ALDAN, LENA, ESTUARY, BALTIC, TATAR, VILYUY, BRIDGE, MERIDIAN, ICE_LENA, ICE_ANADYR,
       ICE_VILYUY, WINTER_TRAIL, KOLYMA, ICE_ONEGA };
static const Ports ports[]={
    {{62.6311788,134.8273569},{62.6453903,135.0296753}},
    {{62.1074938,129.8098269},{61.9740005,129.9042267}},
    {{64.7364782,177.5325053},{64.7361324,177.6402980}},
    {{59.6640950,28.4148070},{54.6343761,19.9241115}},
    {{49.0781970,140.2656730},{47.0458400,142.0420620}},
    {{62.2534476,116.1637884},{62.2542845,116.1538321}}
};

typedef struct { const char *name; int from,to; unsigned mode; int crossing,reverse,denied; unsigned winter; } Test;
static const Test cases[]={
    {"aldan",WEST,EAST,CAR,ALDAN,0,0,0},
    {"aldan-west",EAST,WEST,CAR,ALDAN,1,0,0},
    {"magadan",BESTYAKH,MAGADAN,CAR,ALDAN,0,0,0},
    {"bestyakh",MAGADAN,BESTYAKH,CAR,ALDAN,1,0,0},
    {"aldan-foot",WEST,EAST,FOOT,ALDAN,0,1,0},
    {"aldan-bike",WEST,EAST,BIKE,ALDAN,0,1,0},
    {"lena",YAKUTSK,BESTYAKH,CAR,LENA,0,0,0},
    {"lena-west",BESTYAKH,YAKUTSK,CAR,LENA,1,0,0},
    {"lena-foot",YAKUTSK,BESTYAKH,FOOT,LENA,0,0,0},
    {"lena-bike",YAKUTSK,BESTYAKH,BIKE,LENA,0,0,0},
    {"anadyr",ANADYR,UGOLNYE_KOPI,CAR,ESTUARY,0,0,0},
    {"baltic",PETERSBURG,KALININGRAD,CAR,BALTIC,0,0,0},
    {"sakhalin",VANINO,SAKHALIN,CAR,TATAR,0,0,0},
    {"sakhalin-foot",VANINO,SAKHALIN,FOOT,TATAR,0,0,0},
    {"moscow-baltic",MOSCOW,KALININGRAD,CAR,BALTIC,0,0,0},
    {"moscow-sakhalin",MOSCOW,SAKHALIN,CAR,TATAR,0,0,0},
    {"yakutsk-magadan",YAKUTSK,MAGADAN,CAR,ALDAN,0,0,0},
    {"moscow-magadan",MOSCOW,MAGADAN,CAR,ALDAN,0,0,0},
    {"a290",SEVASTOPOL,KRASNODAR,CAR,BRIDGE,0,0,0},
    {"a384",CHUKOTKA_W,CHUKOTKA_E,CAR,MERIDIAN,0,0,0},
    {"a384-west",CHUKOTKA_E,CHUKOTKA_W,CAR,MERIDIAN,1,0,0},
    /* The same endpoints change between summer ferries and winter roads. */
    {"winter-lena",YAKUTSK,BESTYAKH,CAR,ICE_LENA,0,0,CAR},
    {"winter-lena-west",BESTYAKH,YAKUTSK,CAR,ICE_LENA,1,0,CAR},
    {"winter-lena-foot",YAKUTSK,BESTYAKH,FOOT,ICE_LENA,0,0,FOOT},
    {"winter-lena-bike",YAKUTSK,BESTYAKH,BIKE,ICE_LENA,0,0,BIKE},
    {"mixed-lena-foot",YAKUTSK,BESTYAKH,FOOT,LENA,0,0,CAR|BIKE},
    {"mixed-lena-bike",YAKUTSK,BESTYAKH,BIKE,LENA,0,0,CAR|FOOT},
    {"mixed-lena",YAKUTSK,BESTYAKH,CAR,LENA,0,0,FOOT|BIKE},
    {"switch-lena",YAKUTSK,BESTYAKH,CAR,LENA,0,0,0},
    {"switch-anadyr",ANADYR,UGOLNYE_KOPI,CAR,ESTUARY,0,0,0},
    {"winter-anadyr",ANADYR,UGOLNYE_KOPI,CAR,ICE_ANADYR,0,0,CAR},
    {"winter-anadyr-foot",ANADYR,UGOLNYE_KOPI,FOOT,ICE_ANADYR,0,0,FOOT},
    {"winter-anadyr-bike",ANADYR,UGOLNYE_KOPI,BIKE,ICE_ANADYR,0,1,BIKE},
    {"summer-vilyuy",VILYUY_E,VILYUY_W,CAR,VILYUY,0,0,0},
    {"winter-vilyuy",VILYUY_E,VILYUY_W,CAR,ICE_VILYUY,0,0,CAR},
    /* w99798471 has route=ferry + ice_road=yes and no highway tag. */
    {"summer-onega",ONEGA_W,ONEGA_E,CAR,ICE_ONEGA,0,1,0},
    {"winter-onega",ONEGA_W,ONEGA_E,CAR,ICE_ONEGA,0,0,CAR},
    {"winter-aldan",WEST,EAST,CAR,ALDAN,0,1,CAR},
    {"winter-magadan",BESTYAKH,MAGADAN,CAR,ALDAN,0,1,CAR|FOOT|BIKE},
    {"summer-omolon",OMSUKCHAN,OMOLON,CAR,WINTER_TRAIL,0,1,0},
    {"winter-omolon",OMSUKCHAN,OMOLON,CAR,WINTER_TRAIL,0,0,CAR},
    {"winter-omsukchan",OMOLON,OMSUKCHAN,CAR,WINTER_TRAIL,1,0,CAR},
    {"switch-omolon",OMSUKCHAN,OMOLON,CAR,WINTER_TRAIL,0,0,CAR},
    /* Non-seasonal roads and sailings must remain usable with winter on. */
    {"summer-kolyma",KOLYMA_N,KOLYMA_S,CAR,KOLYMA,0,0,0},
    {"winter-kolyma",KOLYMA_N,KOLYMA_S,CAR,KOLYMA,0,0,CAR},
    {"winter-a384",CHUKOTKA_W,CHUKOTKA_E,CAR,MERIDIAN,0,0,CAR|FOOT|BIKE},
    {"winter-sakhalin",VANINO,SAKHALIN,CAR,TATAR,0,0,CAR},
    {"winter-sakhalin-foot",VANINO,SAKHALIN,FOOT,TATAR,0,0,FOOT},
    {"winter-baltic",PETERSBURG,KALININGRAD,CAR,BALTIC,0,0,CAR},
    {"winter-moscow-baltic",MOSCOW,KALININGRAD,CAR,BALTIC,0,0,CAR}
};

static int book(Picker *s,const Map *m)
{
    char path[MAP_PATH];
    if (!map_path(m,"addresses.bin",path)) return 0;
    search_init(s,m,path);
    return s->ids && s->book.house_count && address_load(&s->book,s->book.street_count/2);
}

static int same_location(GeoPoint a, GeoPoint b)
{
    /* Different atlas projections round to the nearest metre. Account
       for the change in longitude sign at the date line as well. */
    double delta=fabs(a.lon-b.lon);
    return fabs(a.lat-b.lat)<.0001 && (delta<.0002 || fabs(delta-360)<.0002);
}

/* Interior OSM nodes on each tested road. A route that snaps to another
   nearby road, crosses on a boat or bypasses the selected lane must fail. */
static int road_marker(const Test *t,GeoPoint p)
{
    switch (t->crossing) {
    case BRIDGE: return fabs(p.lat-45.2955)<.004 && fabs(p.lon-36.517)<.005;
    case ICE_LENA: {
        /* Outbound w660704956 and inbound w660704960 are one-way for
           vehicles. Pedestrians may use either lane. */
        int east=same_location(p,(GeoPoint){62.0288169,129.8704489});
        int west=same_location(p,(GeoPoint){62.0285086,129.8738315});
        return t->mode==FOOT ? east || west : t->reverse ? west : east;
    }
    case ICE_ANADYR: return same_location(p,(GeoPoint){64.7458536,177.5250249}); /* w1243996828 */
    case ICE_VILYUY: return same_location(p,(GeoPoint){62.2534476,116.1637884}); /* w27493811 */
    case WINTER_TRAIL: return same_location(p,(GeoPoint){64.9315861,159.9311901}); /* w415932335 */
    case KOLYMA: return same_location(p,(GeoPoint){63.8685100,145.5020660}); /* w131003069 */
    case ICE_ONEGA: return same_location(p,(GeoPoint){63.9029675,38.0790466}); /* w99798471 */
    default: return 0;
    }
}

static int has_marker(const Test *t,const Nav *n)
{
    int start=0;
    for (unsigned k=0;k<n->route.count;++k) {
        GeoPoint p=map_coordinates(n->map,nav_at(n,k));
        if (road_marker(t,p)) start=1;
        if (start && (t->crossing!=ICE_VILYUY || same_location(p,ports[VILYUY].b))) return 1;
    }
    return 0;
}

/* Probe actual road availability on the selected graph for all profiles.
   The Anadyr crossing expressly excludes bicycles. */
static int ice_profiles(const Test *t, const Map *m)
{
    GeoPoint marker;
    unsigned allowed;
    switch (t->crossing) {
    case LENA: case ICE_LENA:
        marker=(GeoPoint){62.0288169,129.8704489};
        allowed=CAR|FOOT|BIKE;
        break;
    case ESTUARY: case ICE_ANADYR:
        marker=(GeoPoint){64.7458536,177.5250249};
        allowed=CAR|FOOT;
        break;
    case ICE_ONEGA:
        marker=(GeoPoint){63.9029675,38.0790466};
        allowed=CAR|FOOT|BIKE;
        break;
    default: return 1;
    }
    Point p;
    if (!map_project(m,marker.lat,marker.lon,&p)) return 0;
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1)
        if ((map_nearest(m,p,mode,0,15)>=0)!=!!(mode & t->winter & allowed)) return 0;
    return 1;
}

/* Follow the settings controller's close/replace protocol without dropping
   the active map, its address book, the receiver or the selected finish. */
static int change_season(Journey *j,Nav *n,Picker *picker,unsigned mask)
{
    int changed=map_winter(n->mode)!=!!(n->mode & mask);
    Map candidate=*n->map;
    candidate.roads=NULL;
    map_set_winter_mask(mask);
    if (!region_open_roads(&candidate)) return 0;
    region_close_roads(n->map);
    n->map->roads=candidate.roads;
    if (changed) nav_profile_changed(n);
    journey_sync(j,n,picker);
    return 1;
}

static int same_point(Point a,Point b) { return a.x==b.x && a.y==b.y; }

static const char *switch_route(const Test *t,Journey *j,Nav *n,Picker *picker,Point goal)
{
    if (!j->via || j->via->count!=3 || !j->via->legs[1].geometry ||
        n->result!=ROUTED || !n->seasonal || n->ferries!=1 || !same_point(j->via->goal,goal))
        return "switch_source";
    BorderLeg old=j->via->legs[1];
    Point origin=n->from;
    unsigned version=n->route_version;
    uint32_t distance=n->route.dm+n->onward_dm;
    nav_play(n);
    nav_advance(n,.25f);
    if (!change_season(j,n,picker,FOOT) || !n->playing || !n->seasonal ||
        n->route_version!=version || !j->via || j->via->winter) return "switch_unrelated";

    Test ice=*t;
    ice.winter=CAR|FOOT;
    ice.crossing=t->crossing==LENA ? ICE_LENA : ICE_ANADYR;
    if (!change_season(j,n,picker,ice.winter) || n->result!=ROUTED || j->via ||
        n->parts || n->ferry || n->boarding || n->ferries || n->seasonal || n->onward_dm ||
        n->exit_node || n->route_version==version || !same_point(origin,n->from) ||
        !same_point(goal,n->to) || !ice_profiles(&ice,n->map) || !has_marker(&ice,n))
        return "switch_ice";
    Route stale={0};
    int result=border_route(n->map,&old,n->mode,&stale);
    route_free(&stale);
    if (result!=BORDER_INVALID) return "stale_ferry";
    version=n->route_version;
    if (!change_season(j,n,picker,0) || n->result!=ROUTED || !j->via || j->via->winter ||
        !n->seasonal || !n->boarding || n->ferries!=1 || n->route_version==version ||
        !same_point(j->via->goal,goal) || !same_point(origin,n->from) ||
        n->route.dm+n->onward_dm!=distance || !ice_profiles(t,n->map)) return "switch_summer";
    return NULL;
}

/* The destination survives losing the only usable interregional crossing.
   On recovery all legs must refer to the current season's graph. */
static const char *switch_trail(Journey *j,Nav *n,Picker *picker,Point goal)
{
    if (!j->via || !j->via->winter || n->result!=ROUTED || !nav_transit(n) ||
        !same_point(j->via->goal,goal)) return "trail_source";
    uint32_t distance=n->route.dm+n->onward_dm;
    nav_play(n);
    nav_advance(n,.25f);
    if (!change_season(j,n,picker,0) || n->result!=NO_ROUTE || n->route.count ||
        n->playing || n->arrived || n->crossing || n->ferries || n->exit_node ||
        !j->via || !same_point(j->via->goal,goal)) return "trail_summer";
    if (!change_season(j,n,picker,CAR) || n->result!=ROUTED || !nav_transit(n) ||
        !j->via || !j->via->winter || !same_point(j->via->goal,goal) ||
        n->route.dm+n->onward_dm!=distance) return "trail_recover";
    return NULL;
}

/* Exercise both a same-map fallback and a mandatory interregional link.
   The route must stop before boarding, but keep the real destination so a
   change back to an allowed profile can rebuild the entire trip. */
static const char *switch_ferry(Journey *j,Nav *n,Picker *picker,Point goal,int local)
{
    if (!j->via || j->via->count!=3 || !j->via->legs[1].geometry ||
        n->mode!=CAR || n->result!=ROUTED || !n->boarding || n->ferries!=1)
        return "ferry_source";
    BorderLeg old=j->via->legs[1];
    uint32_t distance=n->route.dm+n->onward_dm;
    unsigned version=n->route_version;
    unsigned roads=map_options(CAR) & ROUTE_ROAD_MASK;
    nav_play(n);
    nav_advance(n,.25f);
    map_set_options(BIKE,roads|ROUTE_NO_FERRY);
    journey_sync(j,n,picker);
    if (!n->playing || n->route_version!=version || !n->boarding ||
        map_options(CAR)!=roads || map_options(FOOT)!=roads) return "ferry_unrelated";
    map_set_options(CAR,roads|ROUTE_NO_FERRY);
    nav_profile_changed(n);
    journey_sync(j,n,picker);
    if (n->result!=NO_ROUTE || n->route.count || n->playing || n->arrived ||
        n->crossing || n->ferries || n->boarding || n->ferry || n->exit_node ||
        n->onward_dm || n->notice!=NOTICE_NONE ||
        (local ? j->via || !same_point(n->to,goal) : !j->via || !same_point(j->via->goal,goal)))
        return "ferry_not_cancelled";
    Route stale={0};
    int result=border_route(n->map,&old,CAR,&stale);
    route_free(&stale);
    if (result!=BORDER_INVALID) return "stale_boarding";
    nav_set_mode(n,FOOT);
    journey_sync(j,n,picker);
    if (n->result!=ROUTED || !j->via || j->via->mode!=FOOT || !n->boarding ||
        n->ferries!=1 || !same_point(j->via->goal,goal)) return "ferry_foot";
    if (local) {
        nav_set_mode(n,BIKE);
        journey_sync(j,n,picker);
        if (n->result!=NO_ROUTE || j->via || n->route.count || n->ferries ||
            !same_point(n->to,goal)) return "ferry_bike";
    }
    map_set_options(CAR,roads);
    nav_set_mode(n,CAR);
    journey_sync(j,n,picker);
    if (n->result!=ROUTED || !j->via || !n->boarding || n->ferries!=1 ||
        !same_point(j->via->goal,goal) || n->route.dm+n->onward_dm!=distance ||
        map_options(BIKE)!=(roads|ROUTE_NO_FERRY)) return "ferry_restore";
    return NULL;
}

static int run(const Test *t, unsigned options, const Catalog *catalog, FILE *log, FILE *legs)
{
    const Pin a=pins[t->from], b=pins[t->to];
    int local=!strcmp(a.map,b.map);
    int road=t->crossing>=BRIDGE;
    int two_rivers=t->from==YAKUTSK && t->to==MAGADAN;
    GeoPoint previous={0};
    Map m={0}, target={0};
    Picker picker={0}, other={0};
    Journey j={0};
    Nav n={0};
    Point goal;
    char path[MAP_PATH];
    unsigned plan_us=0, switches=0, parts=0, ferries=0, sailed=0;
    uint32_t total=0, travelled=0, water=0;
    int found=0, gap=-1;
    const char *status="winter_mask";
    fprintf(log,"%s\t%u\t",t->name,t->mode);
    fflush(log);
    map_set_winter_mask(t->winter);
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        if (!!map_winter(mode)!=!!(mode & t->winter)) goto done;
        map_set_options(mode,mode==t->mode ? options : options & ROUTE_ROAD_MASK);
    }
    status="options";
    if (map_options(t->mode)!=options) goto done;
    status="source";
    snprintf(path,sizeof(path),"maps/%s/map.bin",a.map);
    if (!map_open(&m,path)) goto done;
    status="missing_options";
    if ((options & ROUTE_ROAD_MASK) && !map_has_options(&m,t->mode)) goto done;
    if (t->winter) {
        status="reopen";
        map_release_files(&m);
        if (!map_reopen(&m)) goto done;
    }
    status="ice_profiles";
    if (!ice_profiles(t,&m)) goto done;
    status="start_addresses";
    nav_init_map(&n,&m);
    nav_set_mode(&n,t->mode);
    if (!map_project(&m,a.lat,a.lon,&n.center)) goto done;
    nav_set(&n,0);
    if (m.shared[0]) journey_index(&j,&m,catalog);
    journey_sync(&j,&n,&picker);
    if (!picker.ids && !book(&picker,&m)) goto done;
    status="goal";
    if (!local && (!border_path(b.map,path) || !map_preview(&target,path))) goto done;
    if (!map_project(local ? &m : &target,b.lat,b.lon,&goal)) goto done;
    unsigned start;
    if (local) {
        status="approach";
        if (map_nearest(&m,n.from,t->mode,0,RECOVERY_METRES)<0 ||
            map_nearest(&m,goal,t->mode,1,RECOVERY_METRES)<0) goto done;
        n.center=goal;
        start=now_us();
        nav_set(&n,1);
        journey_sync(&j,&n,&picker);
        plan_us=now_us()-start;
        if (t->denied) {
            status=n.result==NO_ROUTE && !n.ferries && !n.route.count ? NULL : "profile";
            goto done;
        }
        if (!strncmp(t->name,"switch-",7)) {
            status=switch_route(t,&j,&n,&picker,goal);
            if (status) goto done;
        }
    } else {
        status="unavailable";
        if (!journey_available(&n,&target)) goto done;
        search_free(&picker);
        status="target_addresses";
        if (!book(&other,&target)) goto done;
        start=now_us();
        status=journey_plan(&j,&n,&picker,catalog,&target,goal,t->name,NULL);
        plan_us=now_us()-start;
        if (t->denied) {
            status=status && !strcmp(status,tr(NO_BORDER_PATH)) && !j.via && !n.route.count
                ? NULL : "profile";
            goto done;
        }
        if (status) goto done;
        search_free(&other);
        map_close(&target);
        status="start_addresses";
        if (!picker.ids && !book(&picker,n.detail ? n.detail : n.map)) goto done;
        if (!strcmp(t->name,"switch-omolon")) {
            status=switch_trail(&j,&n,&picker,goal);
            if (status) goto done;
        }
    }
    if (!strncmp(t->name,"profile-",8)) {
        status=switch_ferry(&j,&n,&picker,goal,local);
        if (status) goto done;
    }
    parts=n.parts ? n.parts : 1;
    ferries=n.ferries;
    total=n.route.dm+n.onward_dm;
    uint32_t planned_cost=j.via ? j.via->cost : n.route.cost;
    uint64_t cost=0;
    status="invalid_plan";
    if (n.result!=ROUTED || nav_transit(&n)!=(!road || !local) ||
        ferries!=(road ? 0u : two_rivers ? 2u : 1u)) goto done;
    nav_play(&n);
    for (unsigned i=0;i<parts;++i) {
        char area[32];
        status="invalid_leg";
        if (n.result!=ROUTED || !n.route.count || !n.playing || !n.follow ||
            !border_area(n.map,area) || n.mode!=t->mode || (!local && strcmp(n.destination,t->name))) goto done;
        unsigned part=n.part;
        int transit=nav_transit(&n);
        GeoPoint p=map_coordinates(n.map,nav_at(&n,0));
        GeoPoint q=map_coordinates(n.map,nav_at(&n,n.route.count-1));
        if (i && !same_location(p,previous)) { status="discontinuity"; goto done; }
        if (t->crossing==MERIDIAN && i && fabs(p.lon-previous.lon)>359.999 &&
            fabs(p.lat-66.6406653)<.0001 && fabs(p.lat-previous.lat)<.0001) found=1;
        if (road && t->crossing!=MERIDIAN && !found && !n.ferry) found=has_marker(t,&n);
        previous=q;
        fprintf(legs,"%s\t%u\t%s\t%d\t%d\t%d\t%u\t%u\t%u\t%.6f\t%.6f\t%.6f\t%.6f\t%d\t",
                t->name,part ? part : 1,area,n.ferry,n.boarding,n.seasonal,n.route.count,n.route.dm,n.onward_dm,
                p.lat,p.lon,q.lat,q.lon,heap_bytes());
        fflush(legs);
        travelled+=n.route.dm;
        cost+=n.ferry ? n.route.dm : n.route.cost;
        unsigned delay=0;
        status="remaining";
        if (travelled+n.onward_dm!=total || n.ferries!=(int)(ferries-sailed)) goto end_leg;
        status="seasonal";
        if (!!n.seasonal!=(n.ferries && (t->crossing==ALDAN || t->crossing==LENA ||
                                       t->crossing==ESTUARY || t->crossing==VILYUY))) goto end_leg;
        float seconds=n.route.dm/(10.f*DEMO_SPEED);
        if (n.ferry) {
            status="unexpected_ferry";
            if (road) goto end_leg;
            ++sailed;
            water+=n.route.dm;
            int crossing=two_rivers && sailed==1 ? LENA : t->crossing;
            Ports line=ports[crossing];
            if (crossing==ALDAN) {
                double east=t->reverse ? p.lon : q.lon;
                if (east<134.99) line=(Ports){{62.6306649,134.8319757},{62.6526253,134.9645823}};
                else if (east<135.02) line.b=(GeoPoint){62.648082,135.015254};
            } else if (crossing==LENA && !t->reverse && t->mode==CAR) {
                /* The outbound one-way lane ends beyond the gate. */
                line.b=(GeoPoint){61.9730386,129.9075075};
            } else if (crossing==TATAR && t->mode==FOOT) {
                line=(Ports){{49.078332,140.265178},{47.046963,142.042584}};
            }
            int match=same_location(p,t->reverse ? line.b : line.a) &&
                      same_location(q,t->reverse ? line.a : line.b);
            if (!match) goto end_leg;
            found=1;
            status="mid_crossing";
            nav_advance(&n,seconds/2);
            journey_sync(&j,&n,&picker);
            if (!n.ferry || n.crossing || n.arrived || n.notice==NOTICE_ARRIVAL ||
                maneuver_next(&n).type!=TURN_NONE || n.part!=part) goto end_leg;
            seconds/=2;
        }
        nav_advance(&n,seconds+1);
        if (transit) {
            status="premature_finish";
            if (!n.crossing || n.arrived || n.notice==NOTICE_ARRIVAL || !n.playing) goto end_leg;
            int boarding=n.boarding;
            start=now_us();
            journey_sync(&j,&n,&picker);
            delay=now_us()-start;
            ++switches;
            status="switch";
            if (n.crossing || n.part<=part || n.arrived || !n.playing || !n.follow ||
                !!n.ferry!=!!boarding) goto end_leg;
            status=NULL;
        } else {
            journey_sync(&j,&n,&picker);
            gap=(int)round(hypot(n.position.x-goal.x,n.position.y-goal.y));
            status="shortest_cost";
            if ((options & ROUTE_SHORTEST) && cost!=planned_cost) goto end_leg;
            status="missing_crossing";
            if (!found || sailed!=ferries || (road ? water!=0 : !water)) goto end_leg;
            status="arrival";
            if (n.arrived && !n.playing && !n.crossing && !n.ferry && !strcmp(area,b.map) &&
                n.notice==(n.end_gap ? NOTICE_NONE : NOTICE_ARRIVAL) && gap<=RECOVERY_METRES &&
                total==travelled) status=NULL;
        }
end_leg:
        fprintf(legs,"%u\t%s\n",delay,status ? status : "ok");
        fflush(legs);
        if (status || !transit) goto done;
    }
    status="too_many_legs";
done:
    fprintf(log,"%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%d\t%d\t%s\n",
            parts,switches,ferries,sailed,total,travelled,water,plan_us,n.arrived,gap,
            status ? status : t->denied ? "blocked" : "ok");
    fflush(log);
    search_free(&picker);
    search_free(&other);
    journey_close(&j);
    route_free(&n.route);
    map_close(&target);
    map_close(&m);
    return !status;
}

int main(void)
{
    FILE *list=fopen("cases.txt","r"),*log=fopen(REPORT "ferries.tsv","w");
    FILE *legs=fopen(REPORT "ferry-legs.tsv","w");
    if (!list || !log || !legs) return 1;
    fputs("test\tmode\tparts\tswitches\tferries\tsailed\tplanned_dm\ttravelled_dm\twater_dm\tplan_us\tarrived\tgap_m\tstatus\n",log);
    fputs("test\tpart\tarea\tferry\tboarding\tseasonal\tpoints\tdm\tonward_dm\tfrom_lat\tfrom_lon\tto_lat\tto_lon\theap_used\tswitch_us\tstatus\n",legs);
    Catalog catalog={0};
    unsigned start=now_us();
    catalog_scan(&catalog,NULL);
    unsigned scan=now_us()-start;
    char name[64];
    int count=0, failed=0;
    unsigned roads=0;
    /* A numeric first line selects a custom road variant. Existing case
       lists begin with a letter, so the failed numeric conversion is safe. */
    if (fscanf(list,"%u",&roads)==1 && roads>ROUTE_ROAD_MASK) return 1;
    while (fscanf(list,"%63s",name)==1) {
        /* Reuse the exact pins and access checks of the positive cases. */
        unsigned options=!strncmp(name,"noferry-",8) ? ROUTE_NO_FERRY : 0;
        const char *base=(options || !strncmp(name,"profile-",8)) ? name+8 : name;
        options|=roads;
        const Test *test=NULL;
        for (unsigned i=0;i<sizeof(cases)/sizeof(*cases);++i)
            if (!strcmp(cases[i].name,base)) test=cases+i;
        ++count;
        if (!test) { ++failed; continue; }
        Test fixture=*test;
        fixture.name=name;
        if ((options & ROUTE_NO_FERRY) && fixture.crossing<BRIDGE) fixture.denied=1;
        if (!run(&fixture,options,&catalog,log,legs)) ++failed;
    }
    map_set_winter_mask(0);
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) map_set_options(mode,0);
    fclose(list);
    fclose(log);
    fclose(legs);
    FILE *result=fopen(REPORT "ferries-result.txt","w");
    if (result) {
        fprintf(result,"maps=%d incomplete=%d tests=%d failed=%d scan_us=%u total_us=%u\n",
                catalog.count,catalog.incomplete,count,failed,scan,now_us()-start);
        fclose(result);
    }
    catalog_free(&catalog);
#ifdef __psp__
    sceKernelExitGame();
#endif
    return failed || !count;
}
