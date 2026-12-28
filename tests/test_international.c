/* End-to-end tests for region and country changes, using the same trip
   descriptions and production navigation functions on the PC and PSP. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>
#include "journey.h"
#include "maneuver.h"

#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#include <malloc.h>
#define REPORT "ms0:/"
static unsigned tick(void) { return sceKernelGetSystemTimeLow(); }
static unsigned arena(void) { return (unsigned)mallinfo().arena; }
#else
#include <time.h>
#define REPORT "../pc/"
static unsigned tick(void) { return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC); }
static unsigned arena(void) { return 0; }
#endif

typedef struct {
    char id[48],from[32],to[32],label[96];
    int lat1,lon1,lat2,lon2;
    unsigned mode,shots,gps;
} Query;

static unsigned country(const char *id)
{
    if (!strncasecmp(id,"osm-belarus",11)) return 2;
    if (!strncasecmp(id,"osm-kazakhstan",14)) return 4;
    return 1;
}

/* A wide grid can project points outside the polygon of its region.
   For a country prefix, choose among maps with a usable nearby road.
   Fold a possible tie deterministically, independently of readdir order. */
static const char *resolve_map(const Catalog *c,const char *pattern,int lat,int lon,
                               unsigned mode,int destination)
{
    size_t n=strlen(pattern);
    int prefix=n && pattern[n-1]=='*';
    if (prefix) --n;
    const char *result=NULL;
    double score=0;
    for (int i=0;i<c->count;++i) {
        const MapEntry *e=c->entries+i;
        const char *path=e->path;
        /* FAT enumeration may return short directory names in upper case. */
        if (e->problem || strncasecmp(path,"maps/",5) || strncasecmp(path+5,pattern,n)) continue;
        if (!prefix) {
            if (path[5+n]=='/') return path;
            continue;
        }
        Map m={0};
        Point p;
        if (!map_probe(&m,path) || !map_project(&m,lat/1e6,lon/1e6,&p) ||
            !region_open_roads(&m)) { map_close(&m); continue; }
        int node=map_nearest(&m,p,mode,destination,RECOVERY_METRES);
        if (node>=0) {
            Point q=region_node(&m,mode,(unsigned)node);
            double distance=hypot(q.x-p.x,q.y-p.y);
            double r=hypot(p.x,p.y)+(distance>SNAP_METRES ? 2e6 : 0);
            if (!result || r<score || (r==score && strcasecmp(path,result)<0)) {
                result=path;
                score=r;
            }
        }
        map_close(&m);
    }
    return result;
}

static int pick_book(Picker *s,const Map *m)
{
    if (!s->ids) {
        char path[MAP_PATH];
        if (!map_path(m,"addresses.bin",path)) return 0;
        search_init(s,m,path);
    }
    return s->ids && s->book.house_count && address_load(&s->book,s->book.street_count/2);
}

static GpsFix sample_at(const Nav *n,Point p)
{
    GeoPoint q=map_coordinates(n->map,p);
    return (GpsFix){.lat=q.lat,.lon=q.lon,.satellites=7,.course=-1,
                    .speed_kmh=n->mode==CAR ? 80 : n->mode==BIKE ? 28 : 5};
}

static void send_fix(Nav *n,GpsFix fix)
{
    unsigned now=n->receiver.now+1;
    GpsReport r={.fix=fix,.state=GPS_WORKING,.quality=1,.mode=3,.used=fix.satellites,
                 .utc=(int)(now%86400),.speed_valid=1,.hdop=1};
    nav_report(n,1,&r,now);
}

static int tracking(const Nav *n,int gps)
{
    return n->follow && (gps ? n->gps_locked && n->gps==GPS_OK && !n->gps_suspect : n->playing);
}

/* Fast forward to the last edge. Only a receiver report can trigger the crossing.
   The first sample is intentionally wrong, then simulate passing the
   junction between polls, alternating with an exact fix on the node. */
static int gps_edge(Nav *n,Journey *j,Picker *picker,int straddle)
{
    if (n->route.count<2) return 0;
    n->leg=n->route.count-2;
    Point p=nav_at(n,n->leg),end=nav_at(n,n->leg+1);
    double length=hypot(end.x-p.x,end.y-p.y);
    if (length==0) return 0;
    double lead=fmin(n->mode==CAR ? 5 : n->mode==BIKE ? 2 : 1,length);
    double dx=(end.x-p.x)/length,dy=(end.y-p.y)/length;
    n->position=(Point){end.x-(int)round(lead*dx),end.y-(int)round(lead*dy)};
    n->leg_metres=(float)(length-lead);
    n->travelled=n->route.dm/10.-lead;
    n->approaching=0;
    if (straddle) {
        double extra=n->mode==CAR ? 17 : n->mode==BIKE ? 6 : 1;
        end.x+=(int)round(extra*dx);
        end.y+=(int)round(extra*dy);
    }
    GpsFix sample=sample_at(n,end);
    if (!nav_transit(n)) sample.speed_kmh=0;
    if (n->part==1) {
        GpsFix jump=sample;
        jump.lat+=.1;
        send_fix(n,jump);
        if (!n->gps_suspect || n->crossing || n->arrived) return 0;
        journey_sync(j,n,picker);
        if (n->part!=1) return 0;
    }
    send_fix(n,sample);
    if (!nav_transit(n) && !n->arrived) send_fix(n,sample);
    return 1;
}

#ifdef __psp__
static uint32_t frame[STRIDE*HEIGHT] __attribute__((aligned(64)));
#endif

static int capture(const Query *t,Nav *n,Picker *picker,unsigned part,const char *label)
{
#ifdef __psp__
    if (!t->shots) return 1;
    char path[128];
    snprintf(path,sizeof(path),REPORT "%s-%02u-%s.bgr",t->id,part,label);
    ui_draw(n,picker,maneuver_next(n),frame);
    present(frame);
    FILE *f=fopen(path,"wb");
    if (!f) return 0;
    int ok=1;
    for (unsigned y=0;y<HEIGHT && ok;y++) {
        uint32_t row[WIDTH];
        for (unsigned x=0;x<WIDTH;x++) {
            uint32_t c=frame[y*STRIDE+x];
            row[x]=(c&0xff00)|((c&255)<<16)|((c>>16)&255);
        }
        ok=fwrite(row,sizeof(row),1,f)==1;
    }
    return fclose(f)==0 && ok;
#else
    (void)t;(void)n;(void)picker;(void)part;(void)label;
    return 1;
#endif
}

static int run_trip(const Query *t,const Catalog *c,FILE *plans,FILE *legs)
{
    Map m={0},target={0};
    Journey j={0};
    Nav n={0};
    Picker picker={0},search={0};
    Point goal;
    char source[32]="",dest[32]="";
    const char *status="origin",*error="";
    unsigned parts=0,switches=0,crossings=0,countries=0,plan=0,slow=0;
    unsigned predicted=0,measured=0,first_gap=0;
    int end_gap=-1;
    const char *from=resolve_map(c,t->from,t->lat1,t->lon1,t->mode,0);
    const char *to=resolve_map(c,t->to,t->lat2,t->lon2,t->mode,1);
    if (!from || !map_open(&m,from) || !border_area(&m,source)) goto done;
    nav_init_map(&n,&m);
    nav_set_mode(&n,t->mode);
    n.north_up=1;
    n.follow_zoom=2;
    if (!map_project(&m,t->lat1/1e6,t->lon1/1e6,&n.from)) goto done;
    n.center=n.from;
    n.plan=ORIGIN_ONLY;
    if (m.shared[0]) journey_index(&j,&m,c);
    journey_sync(&j,&n,&picker);
    status="origin_addresses";
    if (!pick_book(&picker,&m)) goto done;
    status="target";
    if (!to || !map_preview(&target,to) || !border_area(&target,dest) ||
        !map_project(&target,t->lat2/1e6,t->lon2/1e6,&goal)) goto done;
    status="not_available";
    if (!journey_available(&n,&target)) goto done;
    /* Hold the target index, as in choose_finish. Restore the origin's
       picker only after releasing the target map and address book. */
    search_free(&picker);
    status="target_addresses";
    if (!pick_book(&search,&target)) goto done;
    GpsFix here=sample_at(&n,n.from);
    unsigned now=tick(),seconds=45;
    const char *why=journey_plan(&j,&n,&picker,c,&target,goal,t->label,t->gps?&seconds:NULL);
    if (!why && t->gps) {
        status="gps_pending";
        if (!n.gps_pending || n.result!=WAITING_GPS || n.route.count) goto done;
        n.gps=SEARCHING;
        here.speed_kmh=0;
        send_fix(&n,here);
        journey_sync(&j,&n,&picker);
        status="gps_start";
        if (n.gps_pending || !tracking(&n,1)) goto done;
    }
    plan=tick()-now;
    status="plan";
    if (why) { error=why; goto done; }
    search_free(&search);
    map_close(&target);
    if (!j.via || n.result!=ROUTED || !nav_transit(&n) || n.part!=1 || !n.route.count) goto done;
    parts=n.parts;
    predicted=n.route.dm+n.onward_dm;
    first_gap=n.start_gap;
    status="start_addresses";
    if (!pick_book(&picker,n.detail ? n.detail : n.map)) goto done;
    status="overview";
    if (!capture(t,&n,&picker,1,"overview")) goto done;
    if (!t->gps) nav_play(&n);
    for (unsigned i=0;i<parts;++i) {
        char area[32],after[32]="";
        unsigned part=n.part,version=n.route_version;
        status="leg";
        if (!tracking(&n,t->gps) || n.mode!=t->mode || !n.route.count || n.result!=ROUTED ||
            !border_area(n.map,area) || !part || part>parts || !j.via || j.via->current+1!=part ||
            strcmp(n.destination,t->label) || strcmp(j.via->legs[part-1].area,area)) goto done;
        int transit=nav_transit(&n);
        int international=transit && country(area)!=country(j.via->legs[part].area);
        countries|=country(area);
        unsigned points=n.route.count,dm=n.route.dm,onward=n.onward_dm,walk=n.walk_dm;
        if (walk && (transit || t->mode!=CAR)) goto done;
        unsigned elapsed=0,houses=picker.book.house_count;
        unsigned mem=arena();
        /* Compare every route vertex, not only lengths, on both little-endian builds. */
        uint32_t shape=0;
        for (unsigned k=0;k<points;++k) {
            Point p=nav_at(&n,k);
            shape=crc32(shape,(const Bytef *)&p,sizeof(p));
        }
        GeoPoint finish=map_coordinates(n.map,nav_at(&n,points-1));
        double seam=0;
        measured+=dm;
        status="address_book";
        if (!picker.ids || !houses || !address_load(&picker.book,picker.book.street_count-1)) goto leg_done;
        status="frame";
        if (t->shots && (!i || !transit || international || part==2)) {
            if (!capture(t,&n,&picker,part,"entry")) goto leg_done;
            if (!t->gps && dm>18000) {
                nav_advance(&n,(dm/10.f-700)/DEMO_SPEED);
                journey_sync(&j,&n,&picker);
                if (n.route_version!=version || n.crossing || n.arrived ||
                    !capture(t,&n,&picker,part,"approach")) goto leg_done;
            }
        }
        /* Exercise normal endpoint detection. Do not select or reload
           a region in test code while a trip is in progress. */
        if (t->gps) {
            status="gps_edge";
            if (!gps_edge(&n,&j,&picker,transit && (international || part%2))) goto leg_done;
        } else nav_advance(&n,(float)fmax(0,dm/10.-n.travelled)/DEMO_SPEED+2);
        if (transit) {
            status="premature_arrival";
            if (!n.crossing || n.arrived || n.notice==NOTICE_ARRIVAL ||
                !tracking(&n,t->gps)) goto leg_done;
            now=tick();
            journey_sync(&j,&n,&picker);
            elapsed=tick()-now;
            if (elapsed>slow) slow=elapsed;
            status="switch";
            if (n.crossing || n.arrived || n.notice==NOTICE_ARRIVAL || !tracking(&n,t->gps) ||
                n.route_version==version || n.part<=part || !n.route.count ||
                !border_area(n.map,after)) goto leg_done;
            ++switches;
            if (country(area)!=country(after)) ++crossings;
            GeoPoint start=map_coordinates(n.map,nav_at(&n,0));
            double dy=(finish.lat-start.lat)*111320;
            double dx=map_lon_delta(finish.lon,start.lon)*111320*cos(finish.lat*0.0174532925199433);
            seam=hypot(dx,dy);
            status="seam";
            if (seam>4) goto leg_done;
            status="frame";
            if (international && !capture(t,&n,&picker,n.part,"handoff")) goto leg_done;
        } else {
            journey_sync(&j,&n,&picker);
            if (walk) {
                status="walk";
                if (!n.walking || n.mode!=FOOT || n.arrived || n.notice==NOTICE_ARRIVAL ||
                    !tracking(&n,t->gps) || n.route.dm!=walk || n.route.ride_count ||
                    n.walk_dm || strcmp(n.destination,t->label)) goto leg_done;
                for (uint32_t k=0;k<n.route.count;++k) {
                    Point p=nav_at(&n,k);
                    shape=crc32(shape,(const Bytef *)&p,sizeof(p));
                }
                points+=n.route.count;
                dm+=walk;
                measured+=walk;
                finish=map_coordinates(n.map,nav_at(&n,n.route.count-1));
                if (t->gps) {
                    if (!gps_edge(&n,&j,&picker,0)) goto leg_done;
                } else nav_advance(&n,walk/550.f+2);
                journey_sync(&j,&n,&picker);
            }
            end_gap=(int)round(hypot(n.position.x-goal.x,n.position.y-goal.y));
            status="arrival";
            if (!n.arrived || n.playing || n.crossing || n.onward_dm || strcmp(area,dest) ||
                n.to.x!=goal.x || n.to.y!=goal.y || n.notice!=(n.end_gap ? NOTICE_NONE : NOTICE_ARRIVAL) ||
                end_gap>RECOVERY_METRES || !switches || measured!=predicted || !measured) goto leg_done;
            status="countries";
            unsigned required=country(source)|country(dest);
            if (required==(2|4)) required|=1; /* Belarus to Kazakhstan via Russia */
            if ((countries&required)!=required) goto leg_done;
            status="frame";
            if (!capture(t,&n,&picker,part,"arrival")) goto leg_done;
        }
        status=NULL;
leg_done:
        fprintf(legs,"%s\t%u\t%u\t%s\t%s\t%u\t%08x\t%u\t%u\t%u\t%u\t%u\t%u\t%d\t%d\t%s\n",
            t->id,part,parts,area,after,points,(unsigned)shape,dm,onward,houses,elapsed,mem,(unsigned)round(100*seam),
            (int)round(finish.lat*1e6),(int)round(finish.lon*1e6),status ? status : "ok");
        fflush(legs);
        if (status || !transit) goto done;
    }
    status="too_many_legs";
done:
    fprintf(plans,"%s\t%u\t%s\t%s\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%d\t%d\t%s\t%s\n",
        t->id,t->mode,t->gps ? "gps" : "demo",source,dest,parts,switches,crossings,countries,predicted,measured,
        plan,slow,arena(),first_gap,end_gap,n.arrived,status ? status : "ok",error);
    fflush(plans);
    search_free(&search);
    search_free(&picker);
    journey_close(&j);
    route_free(&n.route);
    map_close(&target);
    map_close(&m);
    return !status;
}

int main(void)
{
#ifdef __psp__
    sceDisplaySetMode(0,WIDTH,HEIGHT);
#endif
    lang_set("ru");
    unsigned start=tick(),jobs=0,failed=0;
    FILE *input=fopen("trips.tsv","r"),*plans=fopen(REPORT "trips.tsv","w"),*legs=fopen(REPORT "legs.tsv","w");
    if (!input || !plans || !legs) return 1;
    fputs("id\tmode\tdriver\torigin\tdestination\tparts\tswitches\tcrossings\tcountries\tpredicted_dm\ttravelled_dm\tplan_us\tmax_switch_us\tarena\tstart_gap\tend_gap\tarrived\tstatus\terror\n",plans);
    fputs("id\tpart\tparts\tarea\tnext\tpoints\tshape_crc32\tdm\tonward_dm\thouses\tswitch_us\tarena\tseam_cm\tlat_e6\tlon_e6\tstatus\n",legs);
    Catalog c={0};
    catalog_scan(&c,NULL);
    unsigned scan=tick()-start;
    char line[512];
    while (fgets(line,sizeof(line),input)) {
        Query t={0};
        if (sscanf(line,"%47s%31s%d%d%31s%d%d%u%u%u %95[^\r\n]",t.id,t.from,&t.lat1,&t.lon1,
                   t.to,&t.lat2,&t.lon2,&t.mode,&t.shots,&t.gps,t.label)!=11) { ++failed; break; }
        ++jobs;
        if (!run_trip(&t,&c,plans,legs)) ++failed;
    }
    fclose(input);
    fclose(plans);
    fclose(legs);
    FILE *out=fopen(REPORT "result.txt","w");
    if (out) {
        fprintf(out,"maps=%d incomplete=%d jobs=%u failed=%u scan_us=%u total_us=%u\n",
                c.count,c.incomplete,jobs,failed,scan,tick()-start);
        fclose(out);
    }
    catalog_free(&c);
#ifdef __psp__
    sceKernelExitGame();
#endif
    return !jobs || failed;
}
