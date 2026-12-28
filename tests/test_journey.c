#include "journey.h"
#include "maneuver.h"
#include "view.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *cities[]={"maps/tolyatti/map.bin","maps/syzran/map.bin"};
static uint32_t frame[STRIDE*HEIGHT];

static void check_view(Nav *n, Point p, int city)
{
    MapView view=view_make(p,0,53,FOLLOW_Y);
    assert(view_draw_trip(&view,n->map,n->detail,frame));
    if (city) {
        assert(n->detail && n->detail->file && n->detail->offsets && !n->detail->nodes);
        assert(view.east_scale!=1);
        Point nearby={p.x+155,p.y-40}, local, center;
        assert(journey_project(n->map,nearby,n->detail,&local));
        assert(journey_project(n->map,p,n->detail,&center));
        MapView actual=view_make(center,0,53,FOLLOW_Y);
        Point a=view_project(&view,nearby), b=view_project(&actual,local);
        assert(abs(a.x-b.x)<=2 && abs(a.y-b.y)<=2);
    } else assert(!n->detail && view.east_scale==1);
    view=view_north_up(p,9);
    assert(view_draw_trip(&view,n->map,n->detail,frame) && view.east_scale==1);
}

static GpsFix fix(const Map *m, Point p)
{
    return (GpsFix){.lat=m->lat-p.y/111320.0, .lon=m->lon+p.x/m->m_per_lon,
                    .course=-1, .satellites=7};
}

static void test_trip(const Catalog *c, int reverse, unsigned mode, int gps)
{
    Journey journey={0};
    Map map, target, far;
    assert(map_open(&map,cities[reverse]));
    assert(map_preview(&target,cities[!reverse]));
    char path[MAP_PATH];
    Picker picker;
    assert(map_path(&map,"addresses.bin",path));
    search_init(&picker,&map,path);
    assert(picker.ids);
    Nav n={.map=&map,.from=map.demo[reverse],.to=map.demo[!reverse],
           .voice=VOICE_ON,.mode=mode};
    nav_rebuild(&n);
    assert(n.result==ROUTED);
    if (gps) {
        GpsFix here=fix(&map,n.from);
        n.follow=1;
        nav_receive(&n,1,&here);
        n.receiver.acquired=1;
        assert(n.gps_locked && n.gps==GPS_OK);
    }
    unsigned version=n.route_version;
    uint32_t *ids=n.route.ids;
    if (map_probe(&far,"maps/moscow/map.bin")) {
        assert(!journey_available(&n,&far));
        assert(journey_plan(&journey,&n,&picker,c,&far,far.demo[1],far.city,NULL));
        assert(n.route.ids==ids && n.route_version==version && picker.ids && !map.regional);
    }
    assert(journey_available(&n,&target));
    Point goal=target.demo[!reverse];
    const char *error=journey_plan(&journey,&n,&picker,c,&target,goal,target.city,NULL);
    if (error) fprintf(stderr,"%s\n",error);
    assert(!error && n.route_version==version+1 && n.result==ROUTED);
    assert(n.map==&map && map.regional && n.detail && n.detail->lon!=target.lon);
    assert(n.gps_locked==gps && n.follow==gps && n.receiver.acquired==gps);
    assert(n.voice==VOICE_ON && n.mode==mode && !strcmp(n.destination,target.city));
    assert(n.route.count>100 && n.route.dm>750000 && n.route.dm<1600000);
    assert(!n.start_gap && !n.end_gap);
    assert(picker.ids && picker.book.house_count==(reverse ? 17322 : 13465));
    ids=n.route.ids;
    version=n.route_version;
    unsigned city_generation=n.detail->generation;
    check_view(&n,n.from,1);
    /* A point in the rectangular atlas but well outside the road extract
       must fail atomically, even with a linked trip already in progress. */
    Point empty={REGION_HALF_W-2,REGION_HALF_H-2};
    assert(journey_plan(&journey,&n,&picker,c,&map,empty,"unreachable",NULL));
    assert(n.route.ids==ids && n.route_version==version && n.detail && picker.ids);
    assert(n.detail->generation==city_generation && !strcmp(n.destination,target.city));
    if (gps) {
        /* Repeated outliers in the other city cannot open its map. */
        GpsFix jump=fix(&map,n.to);
        for (int i=0;i<20;i++) {
            nav_receive(&n,1,&jump);
            journey_sync(&journey,&n,&picker);
            assert(n.gps_suspect && n.detail && n.detail->generation==city_generation);
        }
    } else {
        /* Browse alone cannot trigger a handover to the destination. */
        n.center=n.to;
        journey_sync(&journey,&n,&picker);
        assert(n.detail && n.detail->generation==city_generation);
        nav_play(&n);
    }
    int step=mode==CAR?20:mode==BIKE?10:4;
    int outside=0, entered=0, turns=0;
    for (uint32_t i=1;i<n.route.count && !n.arrived;i++) {
        Point a=nav_at(&n,i-1),b=nav_at(&n,i);
        double length=hypot(b.x-a.x,b.y-a.y);
        assert(length<=302);
        int parts=gps ? (int)ceil(length/step) : 1;
        for (int j=1;j<=parts && !n.arrived;j++) {
            if (gps) {
                double u=(double)j/parts;
                Point p={a.x+(int)round(u*(b.x-a.x)),a.y+(int)round(u*(b.y-a.y))};
                GpsFix f=fix(&map,p);
                nav_receive(&n,1,&f);
                assert(!n.gps_suspect);
            } else nav_advance(&n,(float)length/DEMO_SPEED);
            double distance=n.travelled;
            uint32_t leg=n.leg;
            journey_sync(&journey,&n,&picker);
            assert(n.route.ids==ids && n.route_version==version && n.leg==leg &&
                   n.travelled==distance && n.gps_locked==gps && n.voice==VOICE_ON);
            if (!n.detail && !outside) {
                assert(!picker.ids && !journey.detail.file);
                outside=1;
                check_view(&n,n.position,0);
            }
            if (n.detail && n.detail->lon==target.lon && !entered) {
                assert(outside && n.detail->generation!=city_generation);
                assert(picker.ids && picker.book.house_count==(reverse ? 13465 : 17322));
                entered=1;
            }
        }
        Maneuver m=maneuver_next(&n);
        if (m.type && m.metres>0 && outside && !entered) turns++;
    }
    if (!n.arrived && gps) {
        GpsFix f=fix(&map,nav_at(&n,n.route.count-1));
        nav_receive(&n,1,&f);
    } else if (!n.arrived) nav_advance(&n,1);
    journey_sync(&journey,&n,&picker);
    assert(n.arrived && n.notice==NOTICE_ARRIVAL && outside && entered && turns);
    assert(n.route_version==version && n.detail && n.detail->lon==target.lon);
    check_view(&n,n.position,1);
    search_begin(&picker);
    search_accept(&picker);
    if (picker.stage==PICK_HOUSE) search_accept(&picker);
    assert(picker.stage==PICK_LOCATION);
    Point address, roundtrip;
    assert(journey_project(n.detail,picker.location,&map,&address));
    assert(journey_project(&map,address,n.detail,&roundtrip));
    assert(abs(roundtrip.x-picker.location.x)<=1 && abs(roundtrip.y-picker.location.y)<=1);
    printf("%s %s mode %u: %.1f m, %u points, regional transit and arrival OK\n",
           gps?"GPS":"demo",reverse?"SYZ-TLT":"TLT-SYZ",mode,n.route.dm/10.,n.route.count);
    /* Restarting a demo returns to the departure city. If a picker is open,
       leave its borrowed address data intact until the picker closes. */
    if (!gps) {
        uint32_t *book=picker.ids;
        nav_play(&n);
        journey_sync(&journey,&n,&picker);
        assert(n.detail->lon==target.lon && book==picker.ids && picker.stage==PICK_LOCATION);
        picker.stage=PICK_OFF;
        journey_sync(&journey,&n,&picker);
        assert(n.detail->lon!=target.lon && picker.ids && n.detail->generation!=city_generation);
    }
    search_free(&picker);
    journey_close(&journey);
    route_free(&n.route);
    map_close(&map);
    map_close(&target);
}

int main(void)
{
    Catalog c={0};
    catalog_scan(&c,NULL);
    for (int gps=0;gps<=1;gps++)
        for (int reverse=0;reverse<=1;reverse++)
            for (unsigned mode=CAR;mode<=BIKE;mode<<=1)
                test_trip(&c,reverse,mode,gps);
    catalog_free(&c);
    return 0;
}
