#include "journey.h"
#include "map_menu.h"
#include "maneuver.h"
#include "theme.h"
#include "view.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t frame[STRIDE*HEIGHT];
static const char *path[]={"maps/tolyatti/map.bin","maps/moscow/map.bin"};
static unsigned checks;

static void draw(Nav *n, Point p, int zoom)
{
    MapView view=view_make(p,zoom,zoom ? 0 : 132,FOLLOW_Y);
    assert(view_draw_trip(&view,n->map,n->detail,frame));
    Point at=view_project(&view,p);
    assert(at.x==CX && at.y==FOLLOW_Y);
    checks++;
}

static GpsFix fix(const Map *m, Point p)
{
    return (GpsFix){.lat=m->lat-p.y/111320.0, .lon=m->lon+p.x/m->m_per_lon,
                    .course=-1, .satellites=7};
}

static void installed(const Catalog *c)
{
    assert(c->count>=8);
    for (int i=0;i<c->count;i++) {
        const MapEntry *e=&c->entries[i];
        assert(!e->problem && e->houses);
        Map m;
        assert(map_open(&m,e->path));
        char file[MAP_PATH];
        assert(map_path(&m,"addresses.bin",file));
        Picker s;
        search_init(&s,&m,file);
        assert(s.ids && s.book.house_count==e->houses);
        assert(address_load(&s.book,s.book.street_count-1));
        search_free(&s);
        Nav n;
        nav_init(&n,&m);
        printf("%s (%u): ",e->path,e->houses);
        for (int k=0;k<3;k++) {
            if (k) nav_mode(&n);
            printf("mode %d result %d %.0f m  ",n.mode,n.result,n.route.dm/10.);
            assert(n.result==ROUTED && n.route.count>1);
        }
        puts("");
        for (int z=0;z<=map_max_zoom(&m);++z) draw(&n,n.from,z);
        route_free(&n.route);
        map_close(&m);
    }
}

static void delayed_start(Catalog *c)
{
    Journey j={0};
    Map m,target;
    Picker s={0};
    /* Select Moscow from another page while Tolyatti stays active. The
       Triangle action can arrive before the first tile preview is drawn. */
    int start=-1,goal_index=-1;
    for (int i=0;i<c->count;++i) {
        if (!strcmp(c->entries[i].path,path[0])) start=i;
        if (!strcmp(c->entries[i].path,path[1])) goal_index=i;
    }
    assert(start>=0 && goal_index>=0);
    c->active=c->selected=start;
    for (int i=0;i<c->count && c->selected/MAP_MENU_ROWS!=goal_index/MAP_MENU_ROWS;++i)
        map_menu_page(c,1);
    assert(c->selected/MAP_MENU_ROWS==goal_index/MAP_MENU_ROWS);
    catalog_move(c,goal_index-c->selected);
    map_menu_draw(c,1,1,1,NULL,frame);
    assert(c->active==start && c->selected==goal_index && !c->entries[c->selected].problem);
    assert(map_open(&m,c->entries[c->active].path) && map_preview(&target,c->entries[c->selected].path));
    char file[MAP_PATH];
    assert(map_path(&target,"addresses.bin",file));
    Picker search;
    search_init(&search,&target,file);
    assert(search.ids && search.book.house_count==c->entries[c->selected].houses);
    search_begin(&search);
    search_accept(&search);
    if (search.stage==PICK_HOUSE) search_accept(&search);
    assert(search.stage==PICK_LOCATION);
    search_free(&search);
    Nav n;
    nav_init(&n,&m);
    GpsFix here=fix(&m,m.demo[0]);
    /* A disconnected manual start must not block selecting a GPS goal. */
    n.from=(Point){WIDE_HALF-5,WIDE_HALF-5};
    unsigned now=42;
    assert(!journey_plan(&j,&n,&s,c,&target,target.demo[1],target.city,&now));
    assert(n.gps_pending && n.result==WAITING_GPS && !n.route.count);
    Point goal=n.to;
    nav_report(&n,0,NULL,now);
    nav_receive(&n,1,&here);
    journey_sync(&j,&n,&s);
    assert(n.result==ROUTED && n.follow && !n.gps_pending && n.route.dm>9000000);
    assert(n.to.x==goal.x && n.to.y==goal.y && !strcmp(n.destination,target.city));
    assert(n.detail && strstr(n.detail->directory,"tolyatti"));
    search_free(&s);
    journey_close(&j);
    route_free(&n.route);
    map_close(&m);
    map_close(&target);
    puts("Delayed GPS origin for Tolyatti to Moscow OK");
}

static void trip(const Catalog *c, unsigned mode, int reverse, int gps)
{
    /* Exercise the shared tile cache with both palettes on the same roads. */
    theme_update(THEME_AUTO,reverse);
    Journey j={0};
    Map m, target;
    assert(map_open(&m,path[reverse]) && map_preview(&target,path[!reverse]));
    Picker s={0};
    Nav n={.map=&m,.mode=mode,.from=m.demo[reverse],.to=m.demo[!reverse],.voice=VOICE_ON};
    nav_rebuild(&n);
    assert(n.result==ROUTED);
    if (gps) {
        GpsFix here=fix(&m,n.from);
        n.follow=1;
        nav_receive(&n,1,&here);
        n.receiver.acquired=1;
        assert(n.gps_locked && n.gps==GPS_OK);
    }
    clock_t start=clock();
    assert(journey_available(&n,&target));
    const char *error=journey_plan(&j,&n,&s,c,&target,target.demo[!reverse],target.city,NULL);
    if (error) printf("Error: %s\n",error);
    assert(!error && n.result==ROUTED && n.detail && s.ids);
    printf("%s %s mode %u: %.1f m, %u points, %.3f s, gaps %d/%d\n",
           gps?"GPS":"demo",reverse?"MSK-TLT":"TLT-MSK",mode,n.route.dm/10.,
           n.route.count,(clock()-start)/(double)CLOCKS_PER_SEC,n.start_gap,n.end_gap);
    assert(n.map==&m && m.regional==2 && n.route.dm>7500000 && n.route.dm<16000000);
    assert(n.route.count>1000 && !n.start_gap && !n.end_gap);
    assert(n.gps_locked==gps && n.follow==gps && n.receiver.acquired==gps);
    assert(n.voice==VOICE_ON && n.mode==mode && !strcmp(n.destination,target.city));
    uint32_t *ids=n.route.ids;
    unsigned version=n.route_version;
    if (gps) {
        GpsFix jump=fix(&m,n.to);
        for (int i=0;i<30;i++) {
            nav_receive(&n,1,&jump);
            journey_sync(&j,&n,&s);
            assert(n.gps_suspect && n.detail && strstr(n.detail->directory,reverse?"moscow":"tolyatti"));
        }
    } else {
        draw(&n,n.center,n.level);
        nav_play(&n);
    }
    int step=mode==CAR?20:mode==BIKE?10:4;
    int seen[64]={0},regions=0,previous=-1;
    double next=0;
    for (uint32_t i=1;i<n.route.count && !n.arrived;i++) {
        Point a=nav_at(&n,i-1),b=nav_at(&n,i);
        double length=hypot(b.x-a.x,b.y-a.y);
        assert(length<=302);
        int parts=gps ? (int)ceil(length/step) : 1;
        for (int k=1;k<=parts && !n.arrived;k++) {
            if (gps) {
                double u=(double)k/parts;
                Point p={a.x+(int)round(u*(b.x-a.x)),a.y+(int)round(u*(b.y-a.y))};
                GpsFix f=fix(&m,p);
                nav_receive(&n,1,&f);
                assert(!n.gps_suspect);
            } else nav_advance(&n,(float)length/DEMO_SPEED);
            double distance=n.travelled;
            uint32_t leg=n.leg;
            journey_sync(&j,&n,&s);
            assert(n.route.ids==ids && n.route_version==version && n.leg==leg &&
                   n.travelled==distance && n.gps_locked==gps && n.voice==VOICE_ON);
            if (previous!=j.active) {
                printf("  km %.2f => %s\n",distance/1000.,n.detail?n.detail->directory:"shared atlas");
                assert(n.detail && s.ids && j.active>=0 && j.active<64);
                if (n.detail->regional==2 && !seen[j.active]++) regions++;
                previous=j.active;
                draw(&n,n.position,0);
                assert(s.book.house_count && address_load(&s.book,s.book.street_count/2));
            }
            if (distance>=next) {
                draw(&n,n.position,1);
                assert(maneuver_next(&n).metres>=0);
                next+=10000;
            }
        }
    }
    if (!n.arrived && gps) {
        GpsFix f=fix(&m,nav_at(&n,n.route.count-1));
        nav_receive(&n,1,&f);
    } else if (!n.arrived) nav_advance(&n,1);
    journey_sync(&j,&n,&s);
    printf("Arrived %d, notice %d, %.1f m tracked, %d regional areas\n",
           n.arrived,n.notice,n.travelled,regions);
    assert(n.arrived && n.notice==NOTICE_ARRIVAL && regions>=4);
    assert(n.route_version==version && n.detail && strstr(n.detail->directory,reverse?"tolyatti":"moscow"));
    uint32_t expected = 0;
    for (int i=0;i<c->count;++i)
        if (!strcmp(c->entries[i].path,path[!reverse])) expected=c->entries[i].houses;
    assert(s.ids && expected && s.book.house_count==expected);
    draw(&n,n.position,0);
    search_free(&s);
    journey_close(&j);
    route_free(&n.route);
    map_close(&m);
    map_close(&target);
}

int main(int argc, char **argv)
{
    setbuf(stdout,NULL);
    Catalog c={0};
    catalog_scan(&c,NULL);
    if (argc==1) {
        installed(&c);
        delayed_start(&c);
    }
    for (int gps=0;gps<=1;gps++)
        for (int reverse=0;reverse<=1;reverse++)
            for (unsigned mode=CAR;mode<=BIKE;mode<<=1)
                if (argc==1 || mode==(unsigned)atoi(argv[1])) trip(&c,mode,reverse,gps);
    catalog_free(&c);
    printf("Highway OK, %u views rendered\n",checks);
    return 0;
}
