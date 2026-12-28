#include "journey.h"
#include "maneuver.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct { const char *path; double lat,lon; } City;
static const City moscow={"maps/moscow/map.bin",55.7522,37.6156};
static const City tlt={"maps/tolyatti/map.bin",53.5078,49.4204};
static const City spb={"maps/osm-sankt-peterburg/map.bin",59.9387,30.315};
static const City kazan={"maps/osm-tatarstan/map.bin",55.7887,49.1221};
static const City vladi={"maps/osm-primorskiy-kray/map.bin",43.116,131.884};

static void pick(Picker *s,const Nav *n)
{
    char path[MAP_PATH];
    const Map *active=n->detail ? n->detail : n->map;
    if (!s->ids) search_init(s,active,map_path(active,"addresses.bin",path)?path:NULL);
    assert(s->ids && s->book.house_count && address_load(&s->book,0));
}

static GpsFix fix(const Map *m,Point p)
{
    GeoPoint q=map_coordinates(m,p);
    return (GpsFix){.lat=q.lat,.lon=q.lon,.satellites=7,.course=-1,.speed_kmh=60};
}

static void check_failure(Nav *n,Journey *j,Picker *s,Catalog *catalog,Map *target,Point goal)
{
    BorderTrip *old=j->via;
    unsigned *ids=n->route.ids;
    Point pin=n->to;
    Map island;
    assert(map_probe(&island,"maps/osm-kamchatskiy-kray/map.bin"));
    assert(journey_plan(j,n,s,catalog,&island,island.demo[0],"Island",NULL));
    assert(!n->arrived && j->via==old && n->route.ids==ids);
    assert(n->to.x==pin.x && n->to.y==pin.y && !strcmp(n->destination,"Final"));
    Catalog empty={0};
    assert(journey_plan(j,n,s,&empty,target,goal,"Missing maps",NULL));
    assert(j->via==old && n->route.ids==ids && n->result==ROUTED);
    assert(journey_plan(j,n,s,catalog,target,(Point){-WIDE_HALF,-WIDE_HALF},"No road",NULL));
    assert(j->via==old && n->route.ids==ids && n->result==ROUTED);
}

/* The former long walking test crossed the Amur on OSM ways
   1384831466,1240058748,1384831465. Verify the summer refusal in
   both directions and the full trip in winter with the same pins. */
static void no_summer_footpath(Catalog *catalog,City a,City b)
{
    Map m,target;
    Point from,goal;
    BorderTrip *trip=NULL;
    char area[32];
    assert(!map_winter(FOOT));
    assert(map_open(&m,a.path) && map_probe(&target,b.path));
    assert(map_project(&m,a.lat,a.lon,&from) && map_project(&target,b.lat,b.lon,&goal));
    assert(border_area(&target,area));
    assert(border_plan(&m,from,area,goal,catalog,FOOT,PARK_OFF,&trip)==BORDER_DISCONNECTED && !trip);
    printf("summer %s -> %s mode=2 winter road excluded OK\n",a.path,b.path);
    map_close(&m);
}

static void travel(Catalog *c,City a,City b,unsigned mode,int gps,int extra)
{
    Nav n;
    Map m,target;
    Picker picker={0};
    Journey j={0};
    assert(map_open(&m,a.path) && map_preview(&target,b.path));
    nav_init_map(&n,&m);
    nav_set_mode(&n,mode);
    Point goal;
    assert(map_project(&m,a.lat,a.lon,&n.from));
    assert(map_project(&target,b.lat,b.lon,&goal));
    n.plan=ORIGIN_ONLY;
    n.center=n.from;
    if (m.shared[0]) journey_index(&j,&m,c);
    journey_sync(&j,&n,&picker);
    pick(&picker,&n);
    search_free(&picker);
    unsigned now=45;
    GpsFix here=fix(&m,n.from);
    here.speed_kmh=mode==CAR ? 80 : mode==BIKE ? 28 : 5;
    if (gps) n.from=(Point){WIDE_HALF-1,WIDE_HALF-1};
    assert(journey_available(&n,&target));
    const char *error=journey_plan(&j,&n,&picker,c,&target,goal,"Final",gps?&now:NULL);
    if (error) printf("ERROR %s (%s -> %s)\n",error,a.path,b.path);
    assert(!error);
    if (gps) {
        assert(n.gps_pending && n.result==WAITING_GPS && !n.route.count);
        n.gps=SEARCHING;
        nav_receive(&n,1,&here);
        journey_sync(&j,&n,&picker);
        assert(n.gps_locked && !n.gps_pending && n.follow && n.gps==GPS_OK);
    }
    assert(nav_transit(&n) && n.result==ROUTED && n.route.count && n.onward_dm);
    if (mode==FOOT && gps) {
        /* Editing a walking-only margin invalidates a multi-map journey
           even though the road and transport selection flags are equal. */
        map_set_transfer_minutes(8);
        nav_profile_changed(&n);
        journey_sync(&j,&n,&picker);
        assert(n.result==ROUTED && n.exit_node && j.via &&
               j.via->timetable_version==map_timetable_version(FOOT));
        map_set_transfer_minutes(TRANSFER_DEFAULT_MINUTES);
        nav_profile_changed(&n);
        journey_sync(&j,&n,&picker);
        assert(n.result==ROUTED && n.exit_node && j.via);
    }
    if (extra) {
        check_failure(&n,&j,&picker,c,&target,goal);
        nav_set_mode(&n,BIKE);
        journey_sync(&j,&n,&picker);
        assert(n.mode==BIKE && j.via->mode==BIKE && n.result==ROUTED && n.exit_node);
        nav_set_mode(&n,mode);
        journey_sync(&j,&n,&picker);
        assert(n.result==ROUTED && n.mode==mode && j.via->mode==mode);
    }
    map_close(&target);
    pick(&picker,&n);
    if (!gps) nav_play(&n);
    unsigned count=n.parts;
    uint32_t predicted=n.route.dm+n.onward_dm,measured=0;
    for (unsigned i=1;i<=count;i++) {
        assert(j.via && n.part==i && n.parts==count && n.mode==mode);
        assert(j.via->options==map_options(mode));
        assert(!(j.via->options&ROUTE_NO_FERRY) || (!n.ferry && !n.ferries));
        assert(n.follow && n.result==ROUTED && !n.arrived && !n.crossing);
        assert(!strcmp(n.destination,"Final") && n.route.count);
        if (!picker.ids) printf("No book at %s part %u/%u (views %d)\n",m.directory,i,count,j.count);
        assert(picker.ids && address_load(&picker.book,picker.book.street_count-1));
        assert(nav_transit(&n)==(i<count));
        measured+=n.route.dm;
        if (extra && i==2) {
            /* The itinerary itself owns no streams that could go stale. */
            map_release_files(&m);
            assert(map_reopen(&m));
        }
        Point end=nav_at(&n,n.route.count-1);
        GeoPoint border=map_coordinates(&m,end);
        if (gps) {
            /* Alternate fixes on a port with fixes that straddle it. */
            assert(n.route.count>=2);
            n.leg=n.route.count-2;
            Point p=nav_at(&n,n.leg);
            double distance=hypot(p.x-end.x,p.y-end.y);
            double lead=fmin(mode==CAR ? 5.0 : mode==BIKE ? 2.0 : 1.0,distance);
            double t=distance>0 ? lead/distance : 0;
            n.position=(Point){end.x+(int)round((p.x-end.x)*t),end.y+(int)round((p.y-end.y)*t)};
            n.leg_metres=(float)(distance-lead);
            n.travelled=n.route.dm/10.-lead;
            n.approaching=0;
            GpsFix sample=fix(&m,end);
            if (i<count && i%2==0 && distance>0) {
                /* No sample on the border. Cross it between GPS polls. */
                double extra_m=mode==CAR ? 17 : mode==BIKE ? 6 : 1;
                Point past={end.x+(int)round(extra_m*(end.x-p.x)/distance),
                            end.y+(int)round(extra_m*(end.y-p.y)/distance)};
                sample=fix(&m,past);
            }
            sample.speed_kmh=here.speed_kmh;
            if (i==1) {
                GpsFix jump=sample;
                jump.lat+=.1;
                nav_receive(&n,1,&jump);
                assert(n.gps_suspect && !n.crossing && !n.arrived);
                journey_sync(&j,&n,&picker);
                assert(n.part==i);
            }
            nav_receive(&n,1,&sample);
            if (i==count && !n.arrived) nav_receive(&n,1,&sample);
        } else nav_advance(&n,n.route.dm/(10.f*DEMO_SPEED)+1);
        if (i<count) {
            assert(n.crossing && !n.arrived && n.notice!=NOTICE_ARRIVAL);
            assert(n.exit_node==(unsigned)n.end);
            unsigned version=n.route_version;
            if (i==1) {
                picker.stage=PICK_STREET;
                journey_sync(&j,&n,&picker);
                assert(n.part==i && n.crossing && n.route_version==version);
                picker.stage=PICK_OFF;
            }
            journey_sync(&j,&n,&picker);
            assert(n.part==i+1 && !n.crossing && n.route_version!=version);
            assert(n.follow && !n.arrived && n.notice!=NOTICE_ARRIVAL);
            GeoPoint start=map_coordinates(&m,nav_at(&n,0));
            assert(fabs(border.lat-start.lat)<.00002 && fabs(border.lon-start.lon)<.00010);
            if (gps) assert(n.gps_locked && n.gps==GPS_OK && !n.gps_suspect);
            else assert(n.playing);
        }
    }
    /* A pin in a pedestrian zone can be outside the normal driving radius.
       A route to a fallback road must not announce arrival at that pin. */
    assert(n.arrived && n.notice==(n.end_gap ? NOTICE_NONE : NOTICE_ARRIVAL) && !n.onward_dm);
    assert(llabs((long long)measured-predicted)<=(int)count);
    assert(n.to.x==goal.x && n.to.y==goal.y);
    printf("%s %s -> %s mode=%u legs=%u predicted=%.1fm measured=%.1fm gap=%dm OK\n",
           gps?"GPS":"demo",a.path,b.path,mode,count,predicted/10.,measured/10.,n.end_gap);
    nav_clear_trip(&n);
    journey_sync(&j,&n,&picker);
    assert(!j.via && !n.part && !n.onward_dm && n.result==MAP_ONLY);
    search_free(&picker);
    journey_close(&j);
    route_free(&n.route);
    map_close(&m);
}

/* Start with a local stop so the first preview must already include a
   walk on a map which will be opened several border crossings later. */
static void last_mile(Catalog *c)
{
    Nav n;
    Map m,target;
    Picker picker={0};
    Journey j={0};
    const Point gate={-379896,-158773};
    Waypoint stops[2]={{.label="Ligovsky"},{.label="Главный вход ВДНХ"}},final;
    assert(map_open(&m,spb.path) && map_probe(&target,moscow.path));
    nav_init_map(&n,&m);
    n.plan=ORIGIN_ONLY;
    Point stop;
    assert(map_project(&m,spb.lat,spb.lon,&n.from));
    assert(map_project(&m,59.930644,30.357903,&stop));
    /* A real road vertex makes both passes through the planner start
       the next leg at precisely the same point. */
    int id=map_nearest(&m,stop,CAR,1,SNAP_METRES);
    assert(id>=0);
    stop=nav_node(&n,id);
    stops[0].point=map_coordinates(&m,stop);
    stops[1].point=map_coordinates(&target,gate);
    strcpy(stops[0].path,spb.path);
    strcpy(stops[1].path,moscow.path);
    const char *error=journey_stops(&j,&n,&picker,c,stops,2,NULL);
    if (error) printf("ERROR SPb -> Ligovsky -> VDNKh: %s\n",error);
    assert(!error && n.result==ROUTED && n.stop==1 && n.stops==2 && n.after_stops_dm);
    assert(!n.walking && !n.route.walk && !n.walk_dm && n.mode==CAR && !j.via);
    assert(n.parking==PARK_NONE);
    assert(!strcmp(n.destination,stops[0].label) && journey_goal(&j,&n,&final));
    assert(!strcmp(final.label,stops[1].label) && !strcmp(final.path,moscow.path));
    uint32_t driven=n.route.dm;
    int initial=nav_remaining_metres(&n);
    nav_play(&n);
    nav_advance(&n,driven/(10.f*DEMO_SPEED)+1);
    assert(n.crossing && !n.arrived && n.notice!=NOTICE_ARRIVAL && n.mode==CAR);
    assert(n.position.x==stop.x && n.position.y==stop.y);
    journey_sync(&j,&n,&picker);
    assert(n.stop==2 && n.stops==2 && !n.after_stops_dm && !n.stop_error);
    assert(j.via && n.parts>1 && j.via->walk_dm);
    unsigned tariff=map_parking()==PARK_FREE ? PARK_UNPAID : PARK_NONE;
    assert(j.via->parking.status==tariff);
    unsigned parts=n.parts,walk=j.via->walk_dm;
    for (unsigned part=1;part<=parts;part++) {
        assert(n.part==part && n.mode==CAR && !n.walking && n.result==ROUTED);
        assert(n.parking==tariff);
        assert(n.playing && n.follow && !n.arrived && !n.crossing && n.notice!=NOTICE_ARRIVAL);
        assert(!strcmp(n.destination,stops[1].label) && !n.stop_error);
        assert(abs(initial-(int)(driven/10)-nav_remaining_metres(&n))<=2);
        driven+=n.route.dm;
        if (part==parts) break;
        assert(!n.route.walk && !n.walk_dm && n.onward_dm>=walk);
        nav_advance(&n,n.route.dm/(10.f*DEMO_SPEED)+1);
        assert(n.crossing && !n.arrived && n.notice!=NOTICE_ARRIVAL && n.mode==CAR);
        journey_sync(&j,&n,&picker);
    }
    assert(n.route.walk && n.walk_dm==walk && !n.onward_dm);
    assert(n.to.x==gate.x && n.to.y==gate.y);
    Point drop=nav_at(&n,n.route.count-1);
    if (tariff) assert(hypot(drop.x-n.parking_point.x,drop.y-n.parking_point.y)<=PARK_SNAP_METRES);
    assert(hypot(drop.x-gate.x,drop.y-gate.y)>CAR_ACCESS_METRES);
    /* Approach the last car node without reaching it. Demo movement uses
       unrounded segment lengths rather than the summed decimetres. */
    double length=0;
    for (unsigned i=1;i<n.route.count;i++) {
        Point a=nav_at(&n,i-1),b=nav_at(&n,i);
        length+=hypot(b.x-a.x,b.y-a.y);
    }
    assert(length>5);
    nav_advance(&n,(float)(length-5)/DEMO_SPEED);
    journey_sync(&j,&n,&picker);
    assert(n.mode==CAR && !n.walking && !n.arrived && n.notice!=NOTICE_ARRIVAL);
    nav_advance(&n,6.f/DEMO_SPEED);
    journey_sync(&j,&n,&picker);
    assert(n.walking && n.mode==FOOT && nav_selected_mode(&n)==CAR && !j.via && !n.parts);
    assert(!n.route.ride_count && !n.walk_dm && n.route.dm==walk && !n.route.walk);
    assert(n.playing && n.follow && !n.arrived && n.notice!=NOTICE_ARRIVAL);
    assert(nav_remaining_metres(&n)==(int)(walk/10));
    assert(hypot(n.position.x-drop.x,n.position.y-drop.y)<=WALK_JOIN_METRES);
    assert(abs(initial-(int)((driven+walk)/10))<=1);
    nav_advance(&n,walk/(10.f*DEMO_SPEED)+1);
    journey_sync(&j,&n,&picker);
    assert(n.arrived && n.notice==NOTICE_ARRIVAL && !n.playing && !nav_remaining_metres(&n));
    assert(n.to.x==gate.x && n.to.y==gate.y && !strcmp(n.destination,stops[1].label));
    assert(hypot(n.position.x-gate.x,n.position.y-gate.y)<=WALK_GOAL_METRES);
    printf("demo SPb -> Ligovsky -> VDNKh legs=%u initial=%dm car=%.1fm walk=%.1fm parking=%u OK\n",
           parts,initial,driven/10.,walk/10.,tariff);
    search_free(&picker);
    journey_close(&j);
    route_free(&n.route);
    map_close(&m);
}

int main(int argc,char **argv)
{
    setbuf(stdout,NULL);
    if (argc>1 && !strcmp(argv[1],"--wrong-season")) {
        assert(border_available("m5","osm-sankt-peterburg",CAR));
        map_set_winter_mask(CAR);
        assert(!border_available("m5","osm-sankt-peterburg",CAR));
        return 0;
    }
    if (argc>1 && !strcmp(argv[1],"--invalid")) {
        assert(!border_available("m5","osm-sankt-peterburg",CAR));
        return 0;
    }
    if (argc>1 && !strcmp(argv[1],"--winter")) map_set_winter_mask(CAR|FOOT|BIKE);
    Catalog c={0};
    catalog_scan(&c,NULL);
    assert(!c.incomplete && c.count>=8);
    if (argc>1 && !strcmp(argv[1],"--profiles")) {
        for (unsigned winter=0;winter<=1;winter++) {
            map_set_winter_mask(winter ? CAR : 0);
            for (unsigned flags=0;flags<=ROUTE_ROAD_MASK;flags++) {
                map_set_options(CAR,flags|ROUTE_NO_FERRY);
                printf("winter=%u options=%u ",winter,map_options(CAR));
                travel(&c,moscow,spb,CAR,1,0);
            }
        }
        catalog_free(&c);
        return 0;
    }
    if (argc>1 && !strcmp(argv[1],"--corridor")) {
        /* Only the base M5 installation and four northwestern packs. */
        assert(c.count==12);
        for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
            travel(&c,moscow,spb,mode,1,0);
            travel(&c,spb,moscow,mode,0,0);
        }
        catalog_free(&c);
        return 0;
    }
    if (argc==1 || !strcmp(argv[1],"--last-mile")) {
        last_mile(&c);
        FILE *index=fopen("links/m5/parking.bin","rb");
        if (index) {
            fclose(index);
            map_set_parking(PARK_FREE);
            last_mile(&c);
            map_set_parking(PARK_OFF);
        }
        if (argc>1) { catalog_free(&c); return 0; }
    }
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        travel(&c,moscow,spb,mode,1,mode==CAR);
        travel(&c,spb,moscow,mode,0,0);
        travel(&c,tlt,kazan,mode,0,0);
        if (mode==FOOT && !map_winter(mode)) {
            no_summer_footpath(&c,moscow,vladi);
            no_summer_footpath(&c,vladi,moscow);
        } else {
            travel(&c,moscow,vladi,mode,0,0);
            travel(&c,vladi,moscow,mode,0,0);
        }
    }
    catalog_free(&c);
    return 0;
}
