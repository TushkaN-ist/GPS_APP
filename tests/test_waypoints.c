/* Real offline maps, the same driver on the host and in PPSSPP. Only
   journey_sync advances a waypoint or changes the active road network. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>
#include "lang.h"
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
    const char *name,*area,*label;
    GeoPoint point;
} Pin;

static const Pin pins[]={
    {"gap","osm-belarus","Точка вне дороги",{54.011000,27.386000}},
    {"minsk","osm-belarus","Минск",{53.902300,27.561800}},
    {"vitebsk","osm-belarus","Витебск",{55.191000,30.205000}},
    {"orsha","osm-belarus","Орша",{54.508400,30.417900}},
    {"moscow","moscow","Москва",{55.752810,37.611290}},
    {"penza","penza","Пенза",{53.195796,45.019800}},
    {"ryazan","ryazan","Рязань",{54.614202,39.712597}},
    {"tolyatti","tolyatti","Тольятти",{53.507800,49.420400}},
    {"smolensk","osm-smolenskaya-oblast","Смоленск",{54.782000,32.045000}},
    {"orenburg","osm-orenburgskaya-oblast","Оренбург",{51.768000,55.097000}},
    {"aktobe","osm-kazakhstan-zapad","Актобе",{50.283000,57.167000}},
    {"astana","osm-kazakhstan-severo-vostok","Астана",{51.169000,71.449000}},
    {"almaty","osm-kazakhstan-yugo-vostok","Алматы",{43.238000,76.946000}}
};

typedef struct {
    char id[32];
    int gps,shots,rolling,edit;
    unsigned count; /* All destinations, including the final one. */
    const Pin *pin[MAX_TARGETS+1]; /* pin[0] is the origin. */
} Query;

static int parse(Query *t,char *input)
{
    char driver[8];
    int pos=0;
    if (sscanf(input,"%31s%d%7s%n",t->id,&t->shots,driver,&pos)!=3) return 0;
    t->rolling=!strcmp(driver,"rolling");
    t->edit=!strcmp(driver,"edit") || !strcmp(driver,"editgps");
    t->gps=t->rolling || !strcmp(driver,"gps") || !strcmp(driver,"editgps");
    if (!t->edit && !t->gps && strcmp(driver,"demo")) return 0;
    const char *space=" \r\n\t";
    unsigned count=0;
    for (char *s=strtok(input+pos,space);s;s=strtok(NULL,space)) {
        const Pin *at=NULL;
        for (unsigned i=0;i<sizeof(pins)/sizeof(*pins);i++) if (!strcmp(pins[i].name,s)) at=pins+i;
        if (!at || count>=sizeof(t->pin)/sizeof(*t->pin)) return 0;
        t->pin[count++]=at;
    }
    if (count<3) return 0;
    t->count=count-1;
    return 1;
}

static const char *map_file_for(const Catalog *c,const Pin *pin)
{
    char path[MAP_PATH];
    snprintf(path,sizeof(path),"maps/%s/map.bin",pin->area);
    for (int i=0;i<c->count;++i) {
        const MapEntry *e=c->entries+i;
        if (!e->problem && !strcasecmp(e->path,path)) return e->path;
    }
    return NULL;
}

static const char *network(const Pin *pin)
{
    return strncmp(pin->area,"osm-",4) ? "m5" : pin->area;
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
                    .speed_kmh=60};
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
    double lead=fmin(5,length);
    double dx=(end.x-p.x)/length,dy=(end.y-p.y)/length;
    n->position=(Point){end.x-(int)round(lead*dx),end.y-(int)round(lead*dy)};
    n->leg_metres=(float)(length-lead);
    n->travelled=n->route.dm/10.-lead;
    n->approaching=0;
    if (straddle) {
        double extra=17;
        end.x+=(int)round(extra*dx);
        end.y+=(int)round(extra*dy);
    }
    GpsFix sample=sample_at(n,end);
    if (!straddle) sample.speed_kmh=0;
    if (n->part<=1) {
        unsigned stop=n->stop,part=n->part;
        GpsFix jump=sample;
        jump.lat+=.1;
        send_fix(n,jump);
        if (!n->gps_suspect || n->crossing || n->arrived) return 0;
        journey_sync(j,n,picker);
        if (n->part!=part || n->stop!=stop || n->stop_error) return 0;
    }
    send_fix(n,sample);
    if (!nav_transit(n) && !n->arrived && n->near_finish==1) send_fix(n,sample);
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

static int same_goal(const Nav *n,const Journey *j,const Query *t,unsigned stop)
{
    if (!stop || stop>t->count || n->stop!=stop || n->stops!=t->count ||
        strcmp(n->destination,t->pin[stop]->label)) return 0;
    Waypoint goal;
    if (!journey_goal(j,n,&goal)) return 0;
    const Pin *last=t->pin[t->count];
    return !strcmp(goal.label,last->label) &&
           fabs(goal.point.lat-last->point.lat)<1e-6 && fabs(goal.point.lon-last->point.lon)<1e-6;
}

/* An unsuccessful edit must leave the running route and live GPS unchanged. */
static int reject_edits(const Query *t,const Catalog *c,Journey *j,Nav *n,Picker *picker)
{
    unsigned version=n->route_version;
    const uint32_t *ids=n->route.ids;
    const BorderTrip *via=j->via;
    Waypoint wrong[2]={j->stops.points[0],j->stops.points[0]};
    if (!journey_stops(j,n,picker,c,NULL,0,NULL) ||
        !journey_stops(j,n,picker,c,j->stops.points,MAX_TARGETS+1,NULL) ||
        !journey_stops(j,n,picker,c,wrong,2,NULL)) return 0;
    wrong[1]=j->stops.points[1];
    strcpy(wrong[1].path,"maps/missing/map.bin");
    if (!journey_stops(j,n,picker,c,wrong,2,NULL)) return 0;
    if (!strcmp(t->id,"local") || !strcmp(t->id,"replace")) {
        /* Same coordinate as the valid fallback finish in the gap case.
           A required stop 298 m off the road must not replace the live trip. */
        const Pin *gap=NULL;
        for (unsigned i=0;i<sizeof(pins)/sizeof(*pins);i++) if (!strcmp(pins[i].name,"gap")) gap=pins+i;
        if (!gap) return 0;
        const char *path=map_file_for(c,gap);
        if (!path) return 0;
        strcpy(wrong[0].path,path);
        wrong[0].point=gap->point;
        wrong[1]=j->stops.points[1];
        const char *why=journey_stops(j,n,picker,c,wrong,2,NULL);
        if (!why || (strcmp(why,tr(WP_SKIPPED)) && strcmp(why,tr(WP_UNREACHABLE)))) return 0;
    }
    return n->route_version==version && n->route.ids==ids && j->via==via &&
           tracking(n,t->gps) && same_goal(n,j,t,1);
}

static int run_trip(const Query *t,const Catalog *c,FILE *plans,FILE *legs)
{
    Waypoint points[MAX_TARGETS]={0};
    Journey j={0};
    Map m={0};
    Nav n={0};
    Picker picker={0};
    const char *status="catalog",*error="";
    unsigned visited=0,switches=0,count=0,plan=0,slow=0,total=0,predicted=0,min_changes=0;
    int end_gap=-1;
    const char *path=map_file_for(c,t->pin[0]);
    if (!path) goto done;
    for (unsigned i=1;i<=t->count;i++) {
        const Pin *pin=t->pin[i];
        const char *target=map_file_for(c,pin);
        if (!target) goto done;
        if (strcmp(network(t->pin[i-1]),network(pin))) ++min_changes;
        Waypoint *w=&points[i-1];
        strcpy(w->path,target);
        w->point=pin->point;
        snprintf(w->label,sizeof(w->label),"%s",pin->label);
    }
    status="origin";
    if (!map_open(&m,path)) goto done;
    nav_init_map(&n,&m);
    n.north_up=1;
    n.follow_zoom=2;
    GeoPoint start=t->pin[0]->point;
    if (!map_project(&m,start.lat,start.lon,&n.from)) goto done;
    n.center=n.from;
    n.plan=ORIGIN_ONLY;
    if (m.shared[0]) journey_index(&j,&m,c);
    journey_sync(&j,&n,&picker);
    status="addresses";
    if (!pick_book(&picker,n.detail ? n.detail : n.map)) goto done;

    GpsFix here=sample_at(&n,n.from);
    here.speed_kmh=0;
    unsigned seconds=45;
    Point pin=n.from;
    if (t->edit) {
        /* Start towards the same finish without any stops. Replace that
           route while driving, without losing the live origin or playback. */
        status="initial_trip";
        Waypoint *end=&points[t->count-1];
        if (journey_stops(&j,&n,&picker,c,end,1,t->gps?&seconds:NULL)) goto done;
        if (t->gps) {
            n.gps=SEARCHING;
            send_fix(&n,here);
            seconds=n.receiver.now;
        }
        journey_sync(&j,&n,&picker);
        if (!t->gps) {
            nav_play(&n);
            nav_advance(&n,1.f);
        }
        if (!tracking(&n,t->gps) || n.result!=ROUTED || n.crossing || n.arrived ||
            strcmp(end->label,n.destination)) goto done;
        pin=n.position;
        search_free(&picker); /* Mirrors the editor. */
    }
    unsigned now=tick();
    const char *why=journey_stops(&j,&n,&picker,c,points,t->count,t->gps?&seconds:NULL);
    status="plan";
    if (why) { error=why; goto done; }
    /* A caller may immediately reuse its editor buffer after committing. */
    memset(points,0,sizeof(points));
    if (t->gps && !t->edit) {
        status="gps_pending";
        if (!n.gps_pending || n.result!=WAITING_GPS || n.route.count) goto done;
        n.gps=SEARCHING;
        send_fix(&n,here);
    }
    journey_sync(&j,&n,&picker);
    plan=tick()-now;
    status="first_stop";
    if (n.gps_pending || n.stop_error || n.result!=ROUTED || !n.route.count ||
        !same_goal(&n,&j,t,1)) goto done;
    if (t->edit && (n.from.x!=pin.x || n.from.y!=pin.y || !tracking(&n,t->gps))) goto done;
    predicted=n.route.dm+n.onward_dm+n.after_stops_dm;
    status="overview";
    if (!capture(t,&n,&picker,1,"overview")) goto done;
    if (!t->gps && !t->edit) nav_play(&n);
    journey_sync(&j,&n,&picker);
    if (t->count>2 || t->edit || !strcmp(t->id,"local")) {
        status="bad_edit";
        if (!reject_edits(t,c,&j,&n,&picker)) goto done;
    }

    /* Each iteration consumes the path currently loaded by the application.
       The cap detects a repeated border or failing-to-advance stop. */
    unsigned expected_walk=0;
    for (count=1;count<=128;count++) {
        unsigned stop=visited+1,part=n.part,parts=n.parts;
        unsigned dm=n.route.dm,size=n.route.count,version=n.route_version,later=n.after_stops_dm;
        unsigned shape=0,elapsed=0,mem=arena();
        int transit=nav_transit(&n),last=!transit && stop==t->count,gap=-1;
        unsigned walk=n.walk_dm;
        const char *kind=transit?"map":walk?"dropoff":n.walking?"walk":last?"finish":"waypoint";
        char area[32]="",after[32]="";
        const Pin *target=t->pin[stop];
        status="leg";
        if (!tracking(&n,t->gps) || n.arrived || n.crossing ||
            n.mode!=(expected_walk ? FOOT : CAR) || !!expected_walk!=!!n.walking ||
            (expected_walk && (expected_walk!=dm || n.route.ride_count || walk)) ||
            ((walk || n.walking) && !last) ||
            !size || n.result!=ROUTED || n.stop_error || !same_goal(&n,&j,t,stop) ||
            !border_area(n.map,area) || (part && part>parts)) goto leg_done;
        status="remaining";
        if (!!later!=(stop<t->count) ||
            abs(nav_remaining_metres(&n)-(int)((dm+n.onward_dm+later+walk)/10))>1) goto leg_done;
        status="addresses";
        if (!pick_book(&picker,n.detail?n.detail:n.map)) goto leg_done;
        if (!strcmp(t->id,"m5")) {
            char detail[MAP_PATH];
            status="m5_view";
            if (!n.detail || !map_path(n.detail,"map.bin",detail) ||
                strcasecmp(detail,map_file_for(c,t->pin[stop-1]))) goto leg_done;
        }
        Point end=nav_at(&n,size-1);
        GeoPoint finish=map_coordinates(n.map,end);
        if (!transit) {
            Point goal;
            status="wrong_target";
            if (strcmp(area,network(target)) ||
                !map_project(n.map,target->point.lat,target->point.lon,&goal) ||
                abs(n.to.x-goal.x)>1 || abs(n.to.y-goal.y)>1) goto leg_done;
            gap=(int)round(hypot(goal.x-end.x,goal.y-end.y));
            if (gap>(n.walking ? WALK_GOAL_METRES : walk ? WALK_ACCESS_METRES : RECOVERY_METRES)) goto leg_done;
        }
        total+=dm;
        for (unsigned i=0;i<size;i++) {
            Point p=nav_at(&n,i);
            shape=crc32(shape,(const Bytef *)&p,sizeof(p));
        }
        status="entry_frame";
        if (!capture(t,&n,&picker,count,"entry")) goto leg_done;
        if (t->gps) {
            status="gps_edge";
            if (!gps_edge(&n,&j,&picker,transit || (t->rolling && !last))) goto leg_done;
        } else {
            if (t->shots && !transit && dm>15000) {
                nav_advance(&n,(dm/10.f-300)/DEMO_SPEED);
                journey_sync(&j,&n,&picker);
                status="approach";
                if (n.arrived || n.crossing || n.route_version!=version ||
                    !same_goal(&n,&j,t,stop) || !capture(t,&n,&picker,count,"approach")) goto leg_done;
            }
            nav_advance(&n,(float)fmax(0,dm/10.-n.travelled)/DEMO_SPEED+2);
        }
        status="crossing";
        if (!last && (!n.crossing || n.arrived || n.notice==NOTICE_ARRIVAL)) goto leg_done;
        now=tick();
        journey_sync(&j,&n,&picker);
        elapsed=tick()-now;
        if (elapsed>slow) slow=elapsed;
        status="sync";
        if (n.crossing || n.stop_error || !border_area(n.map,after)) goto leg_done;
        if (!last || walk) {
            status="continue";
            if (n.arrived || n.notice==NOTICE_ARRIVAL || !tracking(&n,t->gps) ||
                n.result!=ROUTED || !n.route.count) goto leg_done;
        }
        if (transit) {
            status="map_change";
            if (!strcmp(area,after) || n.route_version==version || n.part<=part ||
                !same_goal(&n,&j,t,stop)) goto leg_done;
            Point seam;
            if (!map_project(n.map,finish.lat,finish.lon,&seam)) goto leg_done;
            Point edge=nav_at(&n,0);
            if (hypot(edge.x-seam.x,edge.y-seam.y)>4) goto leg_done;
            ++switches;
        } else if (walk) {
            status="walk";
            Point start=nav_at(&n,0);
            if (!n.walking || n.mode!=FOOT || n.walk_dm || n.route.dm!=walk ||
                n.route_version==version || !same_goal(&n,&j,t,stop) || strcmp(area,after) ||
                hypot(start.x-end.x,start.y-end.y)>WALK_JOIN_METRES) goto leg_done;
            expected_walk=walk;
        } else if (!last) {
            status="next_stop";
            if (!same_goal(&n,&j,t,stop+1) || strcmp(area,after)) goto leg_done;
            ++visited;
        } else {
            end_gap=gap;
            if (!strcmp(t->id,"m5")) {
                char detail[MAP_PATH];
                status="m5_finish";
                if (!n.detail || !map_path(n.detail,"map.bin",detail) ||
                    strcasecmp(detail,map_file_for(c,target))) goto leg_done;
            }
            status="arrival";
            if (!n.arrived || n.playing || n.onward_dm || !same_goal(&n,&j,t,stop) ||
                n.notice!=(n.end_gap ? NOTICE_NONE : NOTICE_ARRIVAL) ||
                (!strcmp(target->name,"gap") && n.end_gap<=SNAP_METRES) ||
                nav_remaining_metres(&n) || switches<min_changes || (!min_changes && switches)) goto leg_done;
            status="distance";
            if (!t->rolling && total!=predicted) goto leg_done;
            /* No spontaneous repeat when the next frame is processed. */
            journey_sync(&j,&n,&picker);
            if (!n.arrived || !same_goal(&n,&j,t,stop) || n.route_version!=version ||
                !capture(t,&n,&picker,count,"arrival")) goto leg_done;
        }
        status=NULL;
leg_done:
        fprintf(legs,"%s\t%u\t%u\t%s\t%s\t%u\t%u\t%s\t%s\t%s\t%u\t%08x\t%u\t%u\t%d\t%u\t%u\t%s\n",
            t->id,count,stop,target->name,t->pin[t->count]->name,part,parts,area,after,kind,
            size,shape,dm,later,gap,elapsed,mem,status ? status : "ok");
        fflush(legs);
        if (status || (last && !walk)) goto done;
    }
    status="too_many_legs";
done:
    fprintf(plans,"%s\t%s\t%s\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%d\t%d\t%s\t%s\n",
        t->id,t->edit ? (t->gps?"editgps":"edit") : t->rolling?"rolling":t->gps?"gps":"demo",t->pin[0]->name,t->pin[t->count]->name,
        t->count-1,visited,switches,count,predicted,total,plan,slow,arena(),end_gap,n.arrived,
        status ? status : "ok",error);
    fflush(plans);
    search_free(&picker);
    journey_close(&j);
    route_free(&n.route);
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
    FILE *input=fopen("cases.txt","r"),*plans=fopen(REPORT "trips.tsv","w"),*legs=fopen(REPORT "legs.tsv","w");
    if (!input || !plans || !legs) return 1;
    fputs("id\tdriver\torigin\tfinish\tstops\tvisited\tswitches\tlegs\tpredicted_dm\ttravelled_dm\tplan_us\tmax_next_us\tarena\tend_gap\tarrived\tstatus\terror\n",plans);
    fputs("id\tleg\tstop\ttarget\tfinish\tpart\tparts\tarea\tnext\tkind\tpoints\tshape_crc32\tdm\tafter_stops_dm\tgap_m\tnext_us\tarena\tstatus\n",legs);
    Catalog c={0};
    catalog_scan(&c,NULL);
    unsigned scan=tick()-start;
    char line[512];
    while (fgets(line,sizeof(line),input)) {
        Query t={0};
        if (!parse(&t,line)) { ++failed; break; }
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
