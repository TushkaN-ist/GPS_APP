/* On the same Moscow atlas, compare the automatic continuation with an
   independent walk from the last car node. No GPS hardware is required. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "journey.h"
#include "lang.h"
#include "maneuver.h"

#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#define REPORT "ms0:/"
static unsigned ticks(void) { return sceKernelGetSystemTimeLow(); }
static uint32_t pixels[STRIDE*HEIGHT] __attribute__((aligned(64)));
#else
#include <time.h>
#define REPORT "../pc/"
static unsigned ticks(void) { return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC); }
#endif

/* Same M5 pins as the Ivanteyevka transport comparison. */
static const Point start_pin={-362397,-175495},arch={-379896,-158773},metro={-379743,-158107};
static const char gate_name[]="Главный вход ВДНХ",metro_name[]="Метро ВДНХ";
typedef struct { const char *name; int gps,edit,avoid_tolls; } Scenario;
static const Scenario scenarios[]={
    {"arch",0,0,0}, {"gps",1,0,0}, {"no-tolls",0,0,1}, {"metro",0,1,0}
};

static int snapshot(Nav *n,Picker *picker,const char *label)
{
#ifdef __psp__
    char path[80];
    snprintf(path,sizeof(path),REPORT "%s.bgr",label);
    ui_draw(n, picker, maneuver_next(n), pixels);
    present(pixels);
    FILE *f=fopen(path,"wb");
    if (!f) return 0;
    int ok=1;
    for (unsigned y=0;y<HEIGHT && ok;y++) {
        uint32_t row[WIDTH];
        for (unsigned x=0;x<WIDTH;x++) {
            uint32_t c=pixels[y*STRIDE+x];
            row[x]=(c&0xff00)|((c&255)<<16)|((c>>16)&255);
        }
        ok=fwrite(row,sizeof(row),1,f)==1;
    }
    return fclose(f)==0 && ok;
#else
    (void)n; (void)picker; (void)label;
    return 1;
#endif
}

static unsigned offset_m(Point a,Point b)
{
    return (unsigned)round(hypot(a.x-b.x,a.y-b.y));
}

static unsigned shape(const Route *r)
{
    return crc32(0,(const Bytef *)r->points,r->count*sizeof(Point));
}

static void report_fix(Nav *n,Point p,float kmh)
{
    unsigned now=n->receiver.now+1;
    GeoPoint q=map_coordinates(n->map,p);
    GpsReport r={.state=GPS_WORKING,.mode=3,.quality=1,.used=7,.hdop=1,
                 .utc=(int)(now%86400),.speed_valid=1,
                 .fix={.lat=q.lat,.lon=q.lon,.satellites=7,.course=-1,.speed_kmh=kmh}};
    nav_report(n,1,&r,now);
}

/* Feed the receiver one sample per second along every road edge. Stop at
   the exact handoff so the saved plan and the new walk have the same origin. */
static int follow_fixes(Nav *n,Journey *j,Picker *p)
{
    unsigned mode=n->mode,version=n->route_version,last=n->route.count-1;
    Point end=nav_at(n,last);
    for (unsigned i=1;i<=last+1;i++) {
        Point a=nav_at(n,i-1),b=i<=last ? nav_at(n,i) : end;
        int dx=b.x-a.x,dy=b.y-a.y;
        double metres=hypot(dx,dy);
        int steps=(int)ceil(metres/(mode==CAR ? 14.0 : 1.5));
        if (!steps) steps=1;
        for (int k=1;k<=steps;k++) {
            Point q={a.x+(int)round(dx*(double)k/steps),a.y+(int)round(dy*(double)k/steps)};
            int stopped=i>=last && k==steps;
            if (!stopped && offset_m(q,end)<=12) continue;
            if (mode==CAR && stopped && i==last) {
                /* The driver is still moving. Two nearby fixes must not
                   transfer guidance to the pavement or announce arrival. */
                for (int attempt=0;attempt<2;attempt++) {
                    report_fix(n,q,30.f);
                    journey_sync(j,n,p);
                    if (n->mode!=CAR || n->walking || !n->walk_dm || n->arrived ||
                        n->notice==NOTICE_ARRIVAL || n->near_finish) return 0;
                }
            }
            report_fix(n,q,stopped ? 0 : (float)(metres*3.6/steps));
            if (mode==CAR && (n->arrived || n->notice==NOTICE_ARRIVAL)) return 0;
            if (mode==CAR && stopped && n->walking!=(i==last+1)) return 0;
            journey_sync(j,n,p);
            if (n->gps_suspect || !n->gps_locked || n->gps!=GPS_OK || n->playing) return 0;
            if (n->mode!=mode || n->arrived) return stopped;
            if (n->route_version!=version || n->result!=ROUTED || n->crossing) return 0;
        }
    }
    return 0;
}

static int check_trip(const Scenario *s,const Catalog *catalog,FILE *out)
{
    Journey j={0};
    Picker picker={0};
    Map m={0};
    Nav n={0},reference={0};
    const char *failure=NULL;
    const int frames=s==scenarios;
    Point goal=s->edit ? metro : arch;
    const char *label=s->edit ? metro_name : gate_name;
    unsigned car=0,walk=0,car_gap=0,final_gap=0,driving=0,walking=0,initial=0;
    unsigned plan_us=0,switch_us=0;
    int arrived=0,announced=0;
#define CHECK(test,stage) do { if (!(test)) { failure=stage; goto done; } } while (0)
    map_set_options(CAR,s->avoid_tolls ? ROUTE_NO_TOLL : 0);
    map_set_options(FOOT,ROUTE_TRANSIT_MASK);
    map_set_departure(1,20261228,27900);
    CHECK(map_open(&m,"maps/moscow/map.bin"),"map");
    nav_init_map(&n,&m);
    n.north_up=1;
    n.follow_zoom=0;
    journey_index(&j,&m,catalog);
    unsigned before=ticks();
    if (s->gps) {
        n.gps=SEARCHING;
        nav_address(&n,arch,gate_name,1);
        nav_from_gps(&n,0);
        journey_sync(&j,&n,&picker);
        CHECK(n.gps_pending && !n.walk_dm && n.result==WAITING_GPS,"waiting-gps");
        report_fix(&n,start_pin,0);
    } else {
        nav_address(&n,start_pin,"Ивантеевка",0);
        nav_address(&n,arch,gate_name,1);
    }
    journey_sync(&j,&n,&picker);
    if (s->edit) {
        CHECK(n.walk_dm && n.mode==CAR,"before-edit");
        nav_address(&n,goal,label,1);
        journey_sync(&j,&n,&picker);
    }
    plan_us=ticks()-before;
    CHECK(n.mode==CAR && !n.walking && n.result==ROUTED && n.route.points &&
          n.route.count>1 && !n.arrived && !n.gps_pending && !n.route.ride_count,"car");
    car=n.route.dm;
    walk=n.walk_dm;
    driving=shape(&n.route);
    Point park=nav_at(&n,n.route.count-1);
    car_gap=offset_m(park,goal);
    initial=nav_remaining_metres(&n);
    CHECK(initial==(car+walk)/10 && car>250000 && car<300000,"total");
    if (s->edit) {
        CHECK(!walk && !n.end_gap && car_gap<=SNAP_METRES,"direct-car");
    } else {
        CHECK(walk && car_gap>SNAP_METRES && n.end_gap==(int)car_gap,"preview-gap");
        CHECK(map_options(FOOT)==ROUTE_TRANSIT_MASK,"profile-preserved");
        map_set_options(FOOT,0);
        nav_init_map(&reference,&m);
        nav_set_mode(&reference,FOOT);
        nav_address(&reference,park,NULL,0);
        nav_address(&reference,goal,label,1);
        map_set_options(FOOT,ROUTE_TRANSIT_MASK);
        CHECK(reference.result==ROUTED && reference.route.count>1 &&
              !reference.walking && !reference.walk_dm && !reference.route.ride_count &&
              reference.route.dm==walk && !reference.end_gap,"independent-walk");
        CHECK(!offset_m(nav_at(&reference,0),park),"walk-origin");
    }
    if (frames) CHECK(snapshot(&n,&picker,"01-preview"),"frame-preview");
    unsigned car_version=n.route_version;
    if (!s->gps) {
        nav_play(&n);
        nav_advance(&n,(car/10.f-55.f)/DEMO_SPEED);
        journey_sync(&j,&n,&picker);
        CHECK(n.playing && !n.arrived && n.notice!=NOTICE_ARRIVAL && n.mode==CAR &&
              n.walk_dm==walk && abs(nav_remaining_metres(&n)-(int)(walk/10+55))<=1,"approach");
        if (frames) {
            CHECK(snapshot(&n,&picker,"02-approach"),"frame-approach");
            Nav view=n;
            view.follow=0;
            view.cursor=1;
            view.level=1;
            view.center=(Point){(park.x+goal.x)/2,(park.y+goal.y)/2};
            CHECK(snapshot(&view,&picker,"05-split"),"frame-split");
            lang_set("en");
            int english=snapshot(&view,&picker,"06-english");
            lang_set("ru");
            CHECK(english,"frame-en");
        }
        before=ticks();
        nav_advance(&n,65.f/DEMO_SPEED);
        if (walk) CHECK(n.walking && !n.arrived && n.notice!=NOTICE_ARRIVAL,"premature");
        journey_sync(&j,&n,&picker);
        switch_us=ticks()-before;
    } else {
        CHECK(follow_fixes(&n,&j,&picker),"gps-car");
    }
    if (walk) {
        CHECK(n.mode==FOOT && n.walking && !n.walk_dm && n.result==ROUTED &&
              n.route_version!=car_version && n.route.points && !n.crossing &&
              !n.arrived && n.notice!=NOTICE_ARRIVAL && n.follow &&
              (s->gps ? n.gps_locked : n.playing),"switch");
        walking=shape(&n.route);
        CHECK(map_options(FOOT)==ROUTE_TRANSIT_MASK && !n.route.timetable &&
              n.route.dm==walk && !n.route.ride_count && walking==shape(&reference.route) &&
              n.route.count==reference.route.count && !n.end_gap &&
              nav_remaining_metres(&n)==(int)(walk/10),"walk-shape");
        CHECK(!offset_m(n.to,goal) && !strcmp(n.destination,label),"preserve-goal");
        CHECK(!offset_m(n.position,park),"continuity");
        if (frames) CHECK(snapshot(&n,&picker,"03-walking"),"frame-walking");
    } else {
        CHECK(n.mode==CAR && !n.walking && n.route_version==car_version,"stay-car");
    }
    unsigned last_version=n.route_version;
    final_gap=offset_m(nav_at(&n,n.route.count-1),goal);
    CHECK(final_gap<30,"end-position");
    if (walk && s->gps) {
        CHECK(follow_fixes(&n,&j,&picker),"gps-walk");
    } else if (walk) {
        nav_advance(&n,(walk/10.f+2.f)/DEMO_SPEED);
        journey_sync(&j,&n,&picker);
    }
    arrived=n.arrived;
    announced=n.notice==NOTICE_ARRIVAL;
    CHECK(arrived && announced && !n.playing && !nav_remaining_metres(&n) &&
          !n.crossing && !n.walk_dm && n.route_version==last_version &&
          offset_m(n.position,goal)==final_gap && !strcmp(n.destination,label),"arrival");
    if (frames) CHECK(snapshot(&n,&picker,"04-arrival"),"frame-arrival");
    n.notice=NOTICE_NONE;
    journey_sync(&j,&n,&picker);
    CHECK(n.arrived && n.notice==NOTICE_NONE && n.route_version==last_version,"repeat-arrival");
    nav_clear_trip(&n);
    journey_sync(&j,&n,&picker);
    CHECK(n.mode==CAR && !n.walk_dm && !n.walking && !n.arrived &&
          n.plan==BROWSE && !n.route.count && !nav_remaining_metres(&n),"clear");
done:
    fprintf(out,"%s\t%u\t%u\t%u\t%u\t%u\t%08x\t%08x\t%d\t%d\t%u\t%u\t%s\n",
            s->name,car,walk,initial,car_gap,final_gap,driving,walking,arrived,announced,
            plan_us,switch_us,failure ? failure : "ok");
    fflush(out);
    search_free(&picker);
    journey_close(&j);
    route_free(&reference.route);
    route_free(&n.route);
    map_close(&m);
    return !failure;
#undef CHECK
}

int main(void)
{
#ifdef __psp__
    sceDisplaySetMode(0,WIDTH,HEIGHT);
#endif
    lang_set("ru");
    Catalog c={0};
    catalog_scan(&c,NULL);
    unsigned failed=0,jobs=sizeof(scenarios)/sizeof(*scenarios);
    FILE *log=fopen(REPORT "last-mile.tsv","w");
    if (!log) return 1;
    fputs("test\tcar_dm\twalk_dm\ttotal_m\tcar_gap_m\tfinal_gap_m\tcar_crc\twalk_crc\tarrived\tannounced\tplan_us\tswitch_us\tstatus\n",log);
    for (unsigned i=0;i<jobs;i++) failed+=!check_trip(scenarios+i,&c,log);
    fclose(log);
    catalog_free(&c);
    FILE *result=fopen(REPORT "result.txt","w");
    if (result) {
        fprintf(result,"jobs=%u failed=%u\n",jobs,failed);
        fclose(result);
    }
#ifdef __psp__
    sceKernelExitGame();
#endif
    return failed!=0;
}
