/* Real M5 parking index, controlled copies of the same network for negative
   cases. Check the indexed candidates against an exhaustive independent
   scan, then follow each selected path through the navigation code. */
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


static const Point start_pin={-362397,-175495},arch={-379896,-158773},metro={-379743,-158107};
static Point direct;
enum { ARCH, METRO, AT_LOT, FOUND=-1 };
typedef struct {
    const char *name,*fixture;
    int target,filter,expected;
} Case;
static const Case cases[]={
    {"any",NULL,ARCH,PARK_ANY,FOUND},
    {"free",NULL,ARCH,PARK_FREE,PARK_UNPAID},
    {"paid",NULL,ARCH,PARK_PAID,PARK_CHARGED},
    {"direct",NULL,AT_LOT,PARK_PAID,PARK_CHARGED},
    {"parked",NULL,ARCH,PARK_PAID,PARK_NONE},
    {"gps",NULL,ARCH,PARK_ANY,FOUND},
    {"off",NULL,ARCH,PARK_OFF,PARK_NONE},
    {"unknown","unknown",ARCH,PARK_ANY,PARK_UNKNOWN},
    {"no-free","unknown",ARCH,PARK_FREE,PARK_NOT_FOUND},
    {"no-paid","unknown",ARCH,PARK_PAID,PARK_NOT_FOUND},
    {"missing","missing",ARCH,PARK_ANY,PARK_MISSING},
    {"missing-direct","missing",METRO,PARK_ANY,PARK_MISSING},
    {"truncated","truncated",ARCH,PARK_ANY,PARK_MISSING},
    {"grid","grid",ARCH,PARK_ANY,PARK_MISSING},
    {"badfee","badfee",ARCH,PARK_ANY,PARK_MISSING},
    {"duplicate","duplicate",ARCH,PARK_ANY,PARK_MISSING}
};

typedef struct { Point p; uint32_t fee; } Record;
typedef struct { char magic[4]; uint32_t count; double lat,lon,scale; } Header;
_Static_assert(sizeof(Header)==32 && sizeof(Record)==12,"PRK1 layout");
static unsigned fees[3],index_crc;
static Parking local[4096];
static unsigned nearby;

static int scan(const Map *m)
{
    FILE *f=fopen("links/m5/parking.bin","rb");
    if (!f) return 0;
    Header h;
    int ok=0;
    if (fread(&h,sizeof(h),1,f)!=1 || memcmp(h.magic,"PRK1",4) ||
        h.lat!=m->lat || h.lon!=m->lon || h.scale!=m->m_per_lon) goto done;
    index_crc=crc32(0,(const Bytef *)&h,sizeof(h));
    Point last={0};
    for (unsigned i=0;i<h.count;) {
        Record records[256];
        unsigned count=h.count-i;
        if (count>256) count=256;
        if (fread(records,sizeof(*records),count,f)!=count) goto done;
        index_crc=crc32(index_crc,(const Bytef *)records,count*sizeof(*records));
        for (unsigned j=0;j<count;j++,i++) {
            Record r=records[j];
            if (r.fee>2 || r.p.x < -map_half_w(m) || r.p.x>=map_half_w(m) ||
                r.p.y < -map_half_h(m) || r.p.y>=map_half_h(m) ||
                (i && (r.p.y<last.y || (r.p.y==last.y && r.p.x<=last.x)))) goto done;
            last=r.p;
            ++fees[r.fee];
            int64_t x=r.p.x-arch.x,y=r.p.y-arch.y,d=x*x+y*y;
            if (d>4000000) continue;
            if (nearby>=sizeof(local)/sizeof(*local)) goto done;
            local[nearby++]=(Parking){r.p,PARK_UNKNOWN+r.fee,(unsigned)d};
        }
    }
    ok=fgetc(f)==EOF && !ferror(f) && nearby && fees[0] && fees[1] && fees[2];
done:
    fclose(f);
    return ok;
}

static int ordered(const void *a,const void *b)
{
    const Parking *x=a,*y=b;
    if (x->dist2!=y->dist2) return (int)x->dist2-(int)y->dist2;
    if (x->point.y!=y->point.y) return x->point.y-y->point.y;
    return x->point.x-y->point.x;
}

static int same(Point a,Point b)
{
    return a.x==b.x && a.y==b.y;
}

/* PRK1 searches a small latitude band. Do not rely on that algorithm to
   count or order the reference points, including ties on squared distance. */
static int candidates(const Map *m,unsigned filter)
{
    ParkingList list={0};
    parking_near(m,arch,filter,&list);
    unsigned n=0;
    for (unsigned i=0;i<nearby && n<PARK_LIMIT;i++) {
        const Parking *p=&local[i];
        if ((filter==PARK_FREE && p->status!=PARK_UNPAID) ||
            (filter==PARK_PAID && p->status!=PARK_CHARGED)) continue;
        if (n>=list.count || !same(p->point,list.choice[n].point) ||
            p->dist2!=list.choice[n].dist2 || p->status!=list.choice[n].status) return 0;
        ++n;
    }
    return n && n==list.count;
}

static int check_index(void)
{
    Map m={0};
    if (!map_probe(&m,"maps/moscow/map.bin") || !scan(&m)) return 0;
    qsort(local,nearby,sizeof(*local),ordered);
    return candidates(&m,PARK_ANY) && candidates(&m,PARK_FREE) && candidates(&m,PARK_PAID);
}

static int snapshot(Nav *n,Picker *picker,const char *prefix,const char *label)
{
#ifdef __psp__
    char path[96];
    snprintf(path,sizeof(path),REPORT "%s-%s.bgr",prefix,label);
    if (n) ui_draw(n,picker,maneuver_next(n),pixels);
    else {
        Settings s=settings_defaults();
        s.parking=map_parking();
        settings_draw(&s,SET_PARKING,CAR,0,0,&sun,pixels);
    }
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
    (void)n; (void)picker; (void)prefix; (void)label;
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
    int approach=0;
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
            if (mode==CAR && !approach && !stopped &&
                n->route.dm/10.0-n->travelled<=101) {
                if (!snapshot(n,p,"gps","approach")) return 0;
                approach=1;
            }
            if (n->mode!=mode || n->arrived) return stopped && (mode!=CAR || approach);
            if (n->route_version!=version || n->result!=ROUTED || n->crossing) return 0;
        }
    }
    return 0;
}


static int check_trip(const Case *s,const Catalog *c,FILE *out)
{
    Map m={0};
    Nav n={0};
    Journey j={0};
    Picker p={0};
    int gps=!strcmp(s->name,"gps");
    int parked=!strcmp(s->name,"parked");
    const char *failure=NULL;
    char path[80]="maps/moscow/map.bin";
    if (s->fixture) snprintf(path,sizeof(path),"fixtures/%s/map.bin",s->fixture);
    Point goal=s->target==ARCH ? arch : s->target==METRO ? metro : direct;
    const char *label=s->target==ARCH ? "Главный вход ВДНХ" : s->target==METRO ? "Метро ВДНХ" : "";
    unsigned car=0,walk=0,drive_crc=0,walk_crc=0,total=0,offset=0,gap=0,plan=0,parking=0;
    int arrived=0;
    Point pin={0},stop={0};
    Route reference={0};
#define CHECK(test,reason) do { if (!(test)) { failure=reason; goto done; } } while (0)
    CHECK(map_open(&m,path),"map");
    map_set_parking(s->filter ? (unsigned)s->filter : PARK_ANY);
    map_set_options(FOOT,ROUTE_TRANSIT_MASK);
    map_set_departure(1,20261228,27900);
    nav_init_map(&n,&m);
    n.north_up=1;
    n.follow_zoom=0;
    journey_index(&j,&m,c);
    unsigned now=ticks();
    if (gps) {
        n.gps=SEARCHING;
        nav_address(&n,goal,label,1);
        nav_from_gps(&n,0);
        journey_sync(&j,&n,&p);
        CHECK(n.gps_pending && !n.walk_dm && n.result==WAITING_GPS && n.parking==PARK_NONE,"pending");
        report_fix(&n,start_pin,0);
    } else {
        nav_address(&n,parked ? (Point){direct.x+1,direct.y} : start_pin,
                    parked ? "Парковка" : "Ивантеевка",0);
        nav_address(&n,goal,label,1);
    }
    journey_sync(&j,&n,&p);
    if (!s->filter) {
        CHECK(parking_found(n.parking),"before-off");
        map_set_parking(PARK_OFF);
        now=ticks();
        nav_profile_changed(&n);
        journey_sync(&j,&n,&p);
    }
    plan=ticks()-now;
    parking=n.parking;
    pin=n.parking_point;
    if (parked) {
        /* Starting one metre from the drop-off must not leave the user
           waiting for a one-vertex driving route to start playing. */
        stop=direct;
        walk=n.route.dm;
        walk_crc=shape(&n.route);
        total=nav_remaining_metres(&n);
        CHECK(n.walking && n.mode==FOOT && !n.walk_dm && n.result==ROUTED &&
              n.route.count>1 && !n.arrived && n.notice!=NOTICE_ARRIVAL &&
              !parking && same(n.to,goal) && !strcmp(n.destination,label) &&
              route_walk(&m,direct,goal,&reference)==1 && reference.dm==walk &&
              shape(&reference)==walk_crc && total==walk/10,"parked");
        nav_play(&n);
        nav_advance(&n,(walk/10.f+2.f)/DEMO_SPEED);
        journey_sync(&j,&n,&p);
        arrived=n.arrived;
        gap=offset_m(n.position,goal);
        CHECK(arrived && gap<=WALK_GOAL_METRES && n.notice==NOTICE_ARRIVAL &&
              !nav_remaining_metres(&n),"parked-arrival");
        goto done;
    }
    CHECK(n.mode==CAR && !n.walking && n.result==ROUTED && n.route.points &&
          n.route.count>1 && !n.arrived && !n.gps_pending && !n.route.ride_count,"car");
    car=n.route.dm;
    walk=n.walk_dm;
    drive_crc=shape(&n.route);
    stop=nav_at(&n,n.route.count-1);
    total=nav_remaining_metres(&n);
    CHECK(car && total==(car+walk)/10 && same(goal,n.to) && !strcmp(n.destination,label),"total");
    CHECK(s->expected==FOUND ? parking_found(parking) : parking==(unsigned)s->expected,"parking");
    if (parking_found(parking)) {
        offset=offset_m(pin,stop);
        CHECK(offset<=PARK_SNAP_METRES && offset_m(pin,goal)<=2000,"access");
        unsigned matches=0;
        for (unsigned i=0;i<nearby;i++)
            if (same(local[i].point,pin) && local[i].status==parking) ++matches;
        CHECK(matches==1 && map_nearest(&m,pin,CAR,1,PARK_SNAP_METRES)==n.end,"indexed-choice");
    } else CHECK(!pin.x && !pin.y,"stale-marker");
    if (!strcmp(s->name,"paid")) direct=stop;
    CHECK(!!walk==(s->target==ARCH),"continuation");
    if (walk) {
        CHECK(n.route.walk && n.route.walk->dm==walk && n.route.walk->count>1,"walk-preview");
        CHECK(route_walk(&m,stop,goal,&reference)==1 && reference.dm==walk &&
              shape(&reference)==shape(n.route.walk) && !reference.ride_count,"foot-route");
    }
    if (!gps && strcmp(s->name,"truncated") && strcmp(s->name,"grid") &&
        strcmp(s->name,"duplicate") && strcmp(s->name,"badfee")) {
        CHECK(snapshot(&n,&p,s->name,"preview"),"preview");
        if (parking_found(parking)) {
            Nav split=n;
            split.level=1;
            split.center=(Point){(stop.x+goal.x)/2,(stop.y+goal.y)/2};
            while (split.level<5 && (abs(stop.x-goal.x)>(380<<split.level) ||
                   abs(stop.y-goal.y)>(110<<split.level))) ++split.level;
            CHECK(snapshot(&split,&p,s->name,"map"),"map-frame");
            split.destination[0]=0;
            CHECK(snapshot(&split,&p,s->name,"pin"),"no-address");
            lang_set("en");
            int english=snapshot(&split,&p,s->name,"en");
            lang_set("ru");
            CHECK(english,"english");
        }
    }
    unsigned version=n.route_version;
    if (gps) {
        CHECK(follow_fixes(&n,&j,&p),"drive-gps");
    } else {
        nav_play(&n);
        nav_advance(&n,(car/10.f-40.f)/DEMO_SPEED);
        journey_sync(&j,&n,&p);
        CHECK(n.playing && !n.arrived && n.notice!=NOTICE_ARRIVAL &&
              n.parking==parking && n.mode==CAR && n.walk_dm==walk,"approach");
        if (parking_found(parking)) CHECK(snapshot(&n,&p,s->name,"card"),"card");
        nav_advance(&n,50.f/DEMO_SPEED);
        if (walk) CHECK(!n.arrived && n.notice!=NOTICE_ARRIVAL,"premature");
        journey_sync(&j,&n,&p);
    }
    if (walk) {
        CHECK(n.mode==FOOT && n.walking && !n.walk_dm && n.result==ROUTED &&
              n.route_version!=version && !n.crossing && !n.arrived && n.notice!=NOTICE_ARRIVAL &&
              n.parking==PARK_NONE && !n.parking_point.x && !n.parking_point.y &&
              n.follow && (gps ? n.gps_locked : n.playing),"switch");
        walk_crc=shape(&n.route);
        CHECK(n.route.dm==walk && !n.route.ride_count && walk_crc==shape(&reference) &&
              !n.end_gap && same(goal,n.to) && !strcmp(n.destination,label) &&
              nav_remaining_metres(&n)==(int)(walk/10) &&
              offset_m(nav_at(&n,0),stop)<=WALK_JOIN_METRES,"walk");
        if (gps || parking_found(parking)) CHECK(snapshot(&n,&p,s->name,"walking"),"walk-frame");
        version=n.route_version;
        if (gps) CHECK(follow_fixes(&n,&j,&p),"walk-gps");
        else {
            nav_advance(&n,(walk/10.f+2.f)/DEMO_SPEED);
            journey_sync(&j,&n,&p);
        }
    }
    arrived=n.arrived;
    gap=offset_m(n.position,goal);
    CHECK(arrived && n.notice==NOTICE_ARRIVAL && !n.playing && !nav_remaining_metres(&n) &&
          !n.crossing && !n.walk_dm && n.route_version==version && same(n.to,goal) &&
          gap<=WALK_GOAL_METRES && !strcmp(n.destination,label),"arrival");
    if (gps) CHECK(snapshot(&n,&p,s->name,"arrival"),"arrival-frame");
    n.notice=NOTICE_NONE;
    journey_sync(&j,&n,&p);
    CHECK(n.arrived && n.notice==NOTICE_NONE && n.route_version==version,"repeat");
    nav_clear_trip(&n);
    CHECK(n.mode==CAR && !n.walking && !n.walk_dm && n.parking==PARK_NONE &&
          !n.parking_point.x && !n.parking_point.y && !n.route.count,"clear");
done:
    fprintf(out,"%s\t%d\t%u\t%d\t%d\t%d\t%d\t%u\t%u\t%u\t%u\t%u\t%08x\t%08x\t%d\t%u\t%s\n",
            s->name,s->filter,parking,pin.x,pin.y,stop.x,stop.y,offset,car,walk,total,gap,
            drive_crc,walk_crc,arrived,plan,failure ? failure : "ok");
    fflush(out);
    search_free(&p);
    journey_close(&j);
    route_free(&reference);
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
    unsigned jobs=sizeof(cases)/sizeof(*cases),failed=!check_index();
    FILE *log=fopen(REPORT "parking.tsv","w");
    if (!log) return 1;
    fputs("test\tfilter\tparking\tx\ty\tstop_x\tstop_y\toffset_m\tcar_dm\twalk_dm\ttotal_m\tfinal_gap_m\tcar_crc\twalk_crc\tarrived\tplan_us\tstatus\n",log);
    for (unsigned i=0;i<jobs;i++) failed+=!check_trip(cases+i,&c,log);
    fclose(log);
    catalog_free(&c);
    map_set_parking(PARK_FREE);
    if (!snapshot(NULL,NULL,"settings","ru")) ++failed;
    map_set_parking(PARK_PAID);
    lang_set("en");
    if (!snapshot(NULL,NULL,"settings","en")) ++failed;
    FILE *result=fopen(REPORT "result.txt","w");
    if (result) {
        fprintf(result,"jobs=%u failed=%u unknown=%u free=%u paid=%u nearby=%u crc=%08x\n",
                jobs,failed,fees[0],fees[1],fees[2],nearby,index_crc);
        fclose(result);
    }
#ifdef __psp__
    sceKernelExitGame();
#endif
    return failed!=0;
}
