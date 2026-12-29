/* Identical end-to-end route queries on the Windows host and a PSP-1000.
   The PSP side also renders the actual station cards over the Moscow map. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "nav.h"
#include "maneuver.h"
#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#define REPORT "ms0:/"
static unsigned bench_time(void) { return sceKernelGetSystemTimeLow(); }
#else
#include <time.h>
#define REPORT "../pc/"
static unsigned bench_time(void) { return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC); }
#endif

typedef struct {
    const char *test;
    Point from,to;
    unsigned date,hour,minute,flags;
    int enabled,expected,screens;
    const char *journey;
    unsigned late,missed; /* One-based ride and departure minute of the missed service. */
} Case;

#define TRAM_BUS (ROUTE_TRAM|ROUTE_BUS)
#define CHERTANOVO {-382839,-135088}
#define SHALOM {-381045,-140307}
#define VDNH {-379653,-158426}
#define YASNY {-381014,-164294}
#define LIKHOBORY {-384821,-162022}
#define ASHKHABAD {-382623,-136338}
#define KITAY {-380101,-150727}
#define KOMSOMOLSKAYA {-378638,-153089}
#define YELOKHOVO {-377481,-152779}

/* Expected line@departure-arrival in minutes from local midnight.
   An untimed ride is written without a clock suffix. */
static const Case cases[]={
    {"vdnh",VDNH,YASNY,20261228,7,45,ROUTE_BUS,1,1,1,"533@467-482/61@484-505",0,0},
    {"vdnh-later",VDNH,YASNY,20261228,7,48,ROUTE_BUS,1,1,1,"154@475-488/61@496-517",0,0},
    {"tram",CHERTANOVO,SHALOM,20261228,7,59,TRAM_BUS,1,1,1,"1@480-489/922@491-494/м95@498-509",0,0},
    {"tram-later",CHERTANOVO,SHALOM,20261228,8,0,TRAM_BUS,1,1,1,"1@485-499/Т2@500-508",0,0},
    {"tram-sunday",CHERTANOVO,SHALOM,20261227,7,59,TRAM_BUS,1,1,0,"1@481-499/952@504-510",0,0},
    {"tram-bus",CHERTANOVO,SHALOM,20261228,7,48,TRAM_BUS,1,1,1,"1@470-479/с929@483-500",0,0},
    {"trolley",KOMSOMOLSKAYA,YELOKHOVO,20261228,8,28,ROUTE_TROLLEY,1,1,1,"т@510-517",0,0},
    {"after-hours",CHERTANOVO,SHALOM,20261228,3,0,ROUTE_TRAM,1,1,0,"",0,0},
    {"metro-bus",VDNH,YASNY,20261228,7,45,ROUTE_TRANSIT_MASK,1,1,1,"6/649@487-500",0,0},
    {"night",KITAY,ASHKHABAD,20261229,0,59,ROUTE_BUS,1,1,1,"н8@60-98",0,0},
    {"missed",KITAY,ASHKHABAD,20261229,1,1,ROUTE_BUS,1,1,1,"н8@90-128",0,0},
    {"midnight",LIKHOBORY,ASHKHABAD,20261228,23,56,ROUTE_BUS,1,1,1,"н10@1447-1492/н8@1500-1538",0,0},
    {"gps-connection",VDNH,YASNY,20261228,7,45,ROUTE_BUS,1,1,1,"61@496-517",2,484},
    {"gps-change",CHERTANOVO,SHALOM,20261228,7,48,TRAM_BUS,1,1,1,"16@487-497/952@501-507",2,483},
    {"gps-night",KITAY,ASHKHABAD,20261229,0,59,ROUTE_BUS,1,1,1,"н8@90-128",1,60},
    {"expired",CHERTANOVO,SHALOM,20310102,7,59,TRAM_BUS,1,-1,1,"1/с929",0,0},
    {"disabled",CHERTANOVO,SHALOM,20261228,8,0,TRAM_BUS,0,0,0,"1/с929",0,0},
    {"shortest",CHERTANOVO,SHALOM,20261228,8,0,TRAM_BUS|ROUTE_SHORTEST,1,0,0,"",0,0},
    {"walk-only",CHERTANOVO,SHALOM,20261228,8,0,0,1,0,0,"",0,0}
};

/* December railway snapshot. ~ indicates a headway estimate. */
#define METRO_VDNH {-379743,-158107}
#define ZIL {-379184,-144665}
#define SOKOLNIKI {-377154,-154658}
#define MYTISHCHI {-371850,-168630}
#define KHIMKI {-391830,-166243}
#define KRYUKOVO {-409995,-175874}
#define PODOLSK {-384624,-114841}
#define YAROSLAVL {-378609,-153329}
#define PUSHKINO {-366820,-179461}
#define SHCHELKOVO {-355805,-168010}
#define APRELEVKA {-416825,-128022}
#define KIEV {-384739,-149392}
#define LENINGRAD {-378850,-153492}
#define TRAIN_BUS (ROUTE_TRAIN|ROUTE_BUS)
#define ON_BIKE 1024u
static const Case rail_cases[]={
    {"metro-train",SOKOLNIKI,MYTISHCHI,20261228,7,45,ROUTE_RAIL_MASK,1,1,1,"~1@468-471/7108@480-500",0,0},
    {"late-train",SOKOLNIKI,MYTISHCHI,20261228,7,51,ROUTE_RAIL_MASK,1,1,1,"~1@474-477/6208@485-505",0,0},
    {"missed-train",SOKOLNIKI,MYTISHCHI,20261228,7,45,ROUTE_RAIL_MASK,1,1,1,"6208@485-505",2,480},
    {"bus-train",YELOKHOVO,KHIMKI,20261228,7,50,TRAIN_BUS,1,1,1,"686@473-485/D3 7233/7234@488-521",0,0},
    {"train-bus",KHIMKI,YELOKHOVO,20261228,7,45,TRAIN_BUS,1,1,1,"D3 7335/7336@469-506/м3@510-522",0,0},
    {"metro-d3",YELOKHOVO,KHIMKI,20261228,7,45,ROUTE_TRANSIT_MASK,1,1,1,"~3@471-473/D3 7231/7232@478-511",0,0},
    {"three",YASNY,PODOLSK,20261228,7,45,ROUTE_TRANSIT_MASK,1,1,1,"649@467-482/~6@487-500/D2 7236/7235@510-580",0,0},
    {"metro-mcc",METRO_VDNH,ZIL,20261228,7,45,ROUTE_RAIL_MASK,1,1,1,"~6@468-489/~14@493-502",0,0},
    {"mcc-metro",ZIL,METRO_VDNH,20261228,7,45,ROUTE_RAIL_MASK,1,1,1,"~14@467-475/~6@480-502",0,0},
    {"bus-metro",YASNY,METRO_VDNH,20261228,7,45,ROUTE_METRO|ROUTE_BUS,1,1,1,"649@467-482/~6@487-496",0,0},
    {"first",METRO_VDNH,ZIL,20261228,5,30,ROUTE_METRO,1,1,1,"~6@335-351/~2@359-365",0,0},
    {"sunday",METRO_VDNH,ZIL,20261227,5,30,ROUTE_METRO,1,1,1,"~6@338-372/~16@377-386",0,0},
    {"closed",METRO_VDNH,ZIL,20261228,2,0,ROUTE_METRO,1,1,1,"",0,0},
    {"train-night",KRYUKOVO,KHIMKI,20261228,23,41,ROUTE_TRAIN,1,1,1,"D3 7231/7232@1422-1448",0,0},
    {"bike",KHIMKI,KRYUKOVO,20261228,7,45,ON_BIKE|ROUTE_TRAIN,1,1,1,"D3 7223/7224@472-500",0,0},
    {"off",SOKOLNIKI,MYTISHCHI,20261228,7,45,ROUTE_RAIL_MASK,0,0,0,"1/=> Фрязино",0,0},
    {"weekday",YAROSLAVL,MYTISHCHI,20261228,9,13,ROUTE_TRAIN,1,1,1,"7214@555-575",0,0},
    {"holiday",YAROSLAVL,MYTISHCHI,20270101,9,13,ROUTE_TRAIN,1,1,1,"6706@564-593",0,0},
    {"weekend",YAROSLAVL,MYTISHCHI,20270116,9,13,ROUTE_TRAIN,1,1,0,"6706@564-593",0,0},
    {"resumed",YAROSLAVL,MYTISHCHI,20270111,9,13,ROUTE_TRAIN,1,1,0,"7214@555-575",0,0},
    {"missed-special",YAROSLAVL,MYTISHCHI,20261228,9,13,ROUTE_TRAIN,1,1,1,"6622@558-587",1,555},
    {"special-change",PUSHKINO,YAROSLAVL,20261228,7,57,ROUTE_TRAIN,1,1,1,"6309@479-496/6017@497-518",0,0},
    {"holiday-direct",PUSHKINO,YAROSLAVL,20270101,7,57,ROUTE_TRAIN,1,1,1,"6311@510-557",0,0},
    {"night-origin",MYTISHCHI,SHCHELKOVO,20270111,0,17,ROUTE_TRAIN,1,1,1,"6588@19-45",0,0},
    {"night-gap",MYTISHCHI,SHCHELKOVO,20270116,0,17,ROUTE_TRAIN,1,1,1,"6680@46-71",0,0},
    {"holiday-extra",APRELEVKA,KIEV,20270101,18,2,ROUTE_TRAIN,1,1,1,"6502@1084-1122",0,0},
    {"weekend-normal",APRELEVKA,KIEV,20270116,18,2,ROUTE_TRAIN,1,1,0,"6208@1099-1139",0,0},
    {"cancel-before",LENINGRAD,KRYUKOVO,20261230,0,5,ROUTE_TRAIN,1,1,0,"6802@7-65",0,0},
    {"cancelled",LENINGRAD,KRYUKOVO,20261231,0,5,ROUTE_TRAIN,1,1,1,"6394@57-115",0,0},
    {"cancel-last",LENINGRAD,KRYUKOVO,20270110,0,5,ROUTE_TRAIN,1,1,0,"6394@57-115",0,0},
    {"cancel-after",LENINGRAD,KRYUKOVO,20270111,0,5,ROUTE_TRAIN,1,1,0,"6802@7-65",0,0},
    {"archive-end",SOKOLNIKI,MYTISHCHI,20270126,7,45,ROUTE_RAIL_MASK,1,-1,0,"1/=> Фрязино",0,0}
};

/* Moscow map coordinates for Pervomayskaya Square, Ivanteyevka,
   and VDNKh's main entrance (OSM way 1071555573 and relation 1391529).
   The separate metro destination uses the same pin as the rail tests. */
#define IVANTEEVKA {-362397,-175495}
#define VDNH_GATE {-379896,-158773}
#define BY_CAR 2048u
#define COLD_SEASON 4096u
#define IV_CASE(id,goal,flags,clock,h,m,date,capture) \
    {id,IVANTEEVKA,goal,date,h,m,flags,1,clock,capture,NULL,0,0}
#define IV(id,flags,clock,capture) IV_CASE(id,VDNH_GATE,flags,clock,7,45,20261228,capture)
static const Case ivanteevka_cases[]={
    IV("car",BY_CAR,0,1),
    IV("car-short",BY_CAR|ROUTE_SHORTEST,0,1),
    IV("car-free",BY_CAR|ROUTE_NO_TOLL,0,0),
    IV("car-paved",BY_CAR|ROUTE_NO_DIRT|ROUTE_NO_TOLL,0,0),
    IV("walk",0,0,1),
    IV("walk-short",ROUTE_SHORTEST,0,0),
    IV("bike",ON_BIKE,0,1),
    IV("bike-short",ON_BIKE|ROUTE_SHORTEST,0,1),
    IV("bike-paved",ON_BIKE|ROUTE_NO_DIRT,0,0),
    IV("bike-rail",ON_BIKE|ROUTE_RAIL_MASK,1,1),
    IV_CASE("bike-early",VDNH_GATE,ON_BIKE|ROUTE_RAIL_MASK,1,7,30,20261228,1),
    IV("surface",ROUTE_SURFACE_MASK,1,1),
    IV("metro",ROUTE_METRO,1,0),
    IV("train",ROUTE_TRAIN,1,1),
    IV("rail",ROUTE_RAIL_MASK,1,1),
    IV("bus",ROUTE_BUS,1,0),
    IV("bus-train",ROUTE_BUS|ROUTE_TRAIN,1,0),
    IV("all",ROUTE_TRANSIT_MASK,1,1),
    IV("all-short",ROUTE_TRANSIT_MASK|ROUTE_SHORTEST,0,0),
    IV_CASE("early",VDNH_GATE,ROUTE_TRANSIT_MASK,1,7,10,20261228,1),
    IV_CASE("later",VDNH_GATE,ROUTE_TRANSIT_MASK,1,8,0,20261228,1),
    IV_CASE("weekend",VDNH_GATE,ROUTE_TRANSIT_MASK,1,7,45,20261227,1),
    IV_CASE("to-metro-car",METRO_VDNH,BY_CAR,0,7,45,20261228,0),
    IV_CASE("to-metro-walk",METRO_VDNH,0,0,7,45,20261228,0),
    IV_CASE("to-metro-bike",METRO_VDNH,ON_BIKE,0,7,45,20261228,0),
    IV_CASE("to-metro-all",METRO_VDNH,ROUTE_TRANSIT_MASK,1,7,45,20261228,1),
    IV("winter-car",BY_CAR|COLD_SEASON,0,0),
    IV("winter-bike",ON_BIKE|COLD_SEASON,0,0),
    IV("winter-walk",COLD_SEASON,0,0),
    IV("winter-all",ROUTE_TRANSIT_MASK|COLD_SEASON,1,0)
};

static unsigned gap_metres(Point a,Point b)
{
    return (unsigned)(hypot(a.x-b.x,a.y-b.y)+0.5);
}

/* Distinguish the offset to the nearest routable road from the travel
   distance. Access walks include the short road-to-platform connectors. */
static void profile_row(FILE *report,const Case *c,const Nav *n)
{
    const Route *p=&n->route;
    unsigned before=0,after=0,crc=0;
    int tail=(int)n->walk_dm;
    if (p->count && p->points) {
        before=gap_metres(p->points[0],n->from);
        after=gap_metres(p->points[p->count-1],n->to);
        crc=crc32(0,(const Bytef *)p->points,p->count*sizeof(Point));
        if (p->ride_count) {
            unsigned i=p->rides[p->ride_count-1].last;
            double m=0;
            for (;i<p->count;i++) {
                Point a=p->points[i-1],b=p->points[i];
                m+=hypot(a.x-b.x,a.y-b.y);
            }
            tail=(int)(m*10+0.5);
        }
    }
    fprintf(report,"%s\t%u\t%u\t%u\t%u\t%d\t%d\t%d\t%08x\n",
            c->test,n->mode,map_options(n->mode),before,after,n->start_gap,n->end_gap,tail,crc);
    fflush(report);
}

#ifdef __psp__
static uint32_t image[STRIDE*HEIGHT] __attribute__((aligned(64)));
static Picker book;

/* Record the presented 480x272 pixels in RGB32 bitmap order. Do not copy
   padding at the right edge of the PSP's 512-pixel framebuffer. */
static int save_frame(const char *test,const char *label)
{
    char path[128];
    snprintf(path,sizeof(path),REPORT "%s-%s.bgr",test,label);
    FILE *f=fopen(path,"wb");
    if (!f) return 0;
    present(image);
    int ok=1;
    for (unsigned y=0;y<HEIGHT && ok;y++) {
        uint32_t row[WIDTH];
        for (unsigned x=0;x<WIDTH;x++) {
            uint32_t c=image[y*STRIDE+x];
            row[x]=(c&0xff00)|((c&255)<<16)|((c>>16)&255);
        }
        ok=fwrite(row,sizeof(row),1,f)==1;
    }
    return fclose(f)==0 && ok;
}

static int screenshot(Nav *n,const Case *c,const char *label)
{
    ui_draw(n,&book,maneuver_next(n),image);
    return save_frame(c->test,label);
}

static int settings_shot(void)
{
    Settings s=settings_defaults();
    s.options[FOOT>>1]=TRAM_BUS;
    s.timetable=1;
    s.departure_date=20261228;
    s.departure_seconds=(7*60+45)*60;
    unsigned target=map_transfer_minutes();
    int direction=s.transfer_minutes>target ? -1 : 1;
    for (unsigned i=0;s.transfer_minutes!=target && i<TRANSFER_MAX_MINUTES;i++)
        settings_route_adjust(&s,FOOT,SET_TRANSFER,direction);
    Settings saved;
    if (s.transfer_minutes!=target || !settings_save(&s,"ms0:/transfer.ini") ||
        !settings_load(&saved,"ms0:/transfer.ini") || saved.transfer_minutes!=target) return 0;
    settings_apply_routes(&saved);
    if (map_transfer_minutes()!=target) return 0;
    settings_draw(&s,SET_TRANSFER,FOOT,0,0,&sun,image);
    if (!save_frame("settings","transfer")) return 0;
    lang_set("en");
    settings_draw(&s,SET_TRANSFER,FOOT,0,0,&sun,image);
    if (!save_frame("settings","transfer-en")) return 0;
    lang_set("ru");
    settings_draw(&s,SET_DEPART,FOOT,0,0,&sun,image);
    if (!save_frame("settings","departure")) return 0;
    lang_set("en");
    settings_draw(&s,SET_DEPART,FOOT,0,0,&sun,image);
    int ok=save_frame("settings","en");
    lang_set("ru");
    return ok;
}
#endif

static int play(Nav *n,const Case *c)
{
#ifdef __psp__
    int stage=0;
    if (c->screens && !screenshot(n,c,"plan")) return 0;
    if (!strcmp(c->test,"tram") || !strcmp(c->test,"metro-train")) {
        lang_set("en");
        int rendered=screenshot(n,c,"en");
        lang_set("ru");
        if (!rendered) return 0;
    }
#else
    (void)c;
#endif
    int left=nav_remaining_metres(n);
    nav_play(n);
    for (unsigned i=0;n->playing && i<20000;i++) {
        nav_advance(n,0.25f);
        int next=nav_remaining_metres(n);
        if (next>left || next<0) return 0;
        left=next;
#ifdef __psp__
        if (!c->screens || !n->playing || !n->route.ride_count) continue;
        Maneuver cue=maneuver_next(n);
        if (!stage && cue.type==TURN_ALIGHT && cue.metres<480) {
            n->level=2;
            if (!screenshot(n,c,"exit")) return 0;
            stage=1;
        }
        if (n->route.ride_count<2) continue;
        const RailRide *second=n->route.rides+1;
        if (stage==1 && n->leg>=n->route.rides[0].last && n->leg<second->first && cue.type==TURN_BOARD) {
            n->level=0;
            if (!screenshot(n,c,"change")) return 0;
            stage=2;
        }
        if (stage==3 && n->route.ride_count>=3 && n->leg>=second->last &&
            n->leg<n->route.rides[2].first && cue.type==TURN_BOARD) {
            n->level=0;
            if (!screenshot(n,c,"third")) return 0;
            stage=4;
        }
        if (stage<3 && n->leg>second->first && n->leg<second->last && n->leg_metres>40) {
            n->level=2;
            if (!screenshot(n,c,"second")) return 0;
            stage=3;
        }
#endif
    }
    return !n->playing && n->arrived && n->notice==(n->end_gap ? NOTICE_NONE : NOTICE_ARRIVAL) &&
           n->leg+1==n->route.count && left==0;
}

/* Return the length of the actual walk in decimetres, including the
   connectors to the road network. A shared stop needs no walk. */
static int walk_dm(const Route *p,unsigned j)
{
    const RailRide *r=p->rides+j;
    unsigned start=j ? p->rides[j-1].last : 0;
    if (r->first<start || r->first>=r->last || r->last>=p->count) return -1;
    if (j && start==r->first) return 0;
    double m=0;
    for (unsigned i=j?start:1;i<=r->first+1;i++) {
        Point a=p->points[i-1],b=p->points[i];
        m+=hypot(a.x-b.x,a.y-b.y);
    }
    return (int)(m*10+0.5);
}

/* Replay movement along earlier legs, then wait at the selected platform.
   No reroute before the grace period plus a third stationary fix. */
static int simulate_delay(Nav *n,const Case *c,unsigned *now,unsigned *retry)
{
    unsigned which=c->late;
    if (n->route.ride_count<which) return 0;
    const RailRide *ride=n->route.rides+which-1;
    unsigned depart=ride->departure;
    if (!ride->scheduled || depart!=c->missed*60) return 0;
    unsigned platform=ride->first+((which==1 || ride[-1].last!=ride->first)?1:0);
    unsigned version=n->route_version;
    n->gps=GPS_OK;
    n->gps_locked=1;
    n->position=n->route.points[0];
    n->follow=1;
    n->level=1;
    for (unsigned j=1;j<=platform;j++) {
        Point a=n->route.points[j-1],b=n->route.points[j];
        double dx=b.x-a.x,dy=b.y-a.y;
        int in_vehicle=route_ride(&n->route,j-1)!=NULL;
        unsigned steps=(unsigned)ceil(hypot(dx,dy)/(in_vehicle?10:2));
        for (unsigned k=1;k<=steps;k++) {
            double q=k/(double)steps;
            Point p={a.x+(int)round(q*dx),a.y+(int)round(q*dy)};
            GeoPoint g=map_coordinates(n->map,p);
            GpsFix fix={g.lat,g.lon,in_vehicle?36:5,-1,8};
            nav_receive(n,1,&fix);
            if (n->gps_suspect || !n->gps_locked || n->route_version!=version) return 0;
        }
    }
    GeoPoint g=map_coordinates(n->map,n->position);
    GpsFix fix={g.lat,g.lon,0,-1,8};
    for (unsigned i=57;i<=62;i++) {
        *now=depart+i;
        map_set_departure(1,n->route.plan_date,*now);
        unsigned tick=bench_time();
        nav_receive(n,1,&fix);
        *retry=bench_time()-tick;
        if (n->gps_suspect || !n->gps_locked || (i<62 && n->route_version!=version)) return 0;
    }
    return n->route_version==version+1 && n->rerouted && n->notice==NOTICE_REROUTE &&
           n->route.ride_count && n->route.rides[0].departure>depart;
}

static int run_case(Map *map,FILE *plans,FILE *legs,FILE *profiles,const Case *c)
{
    Nav n;
    nav_init_map(&n,map);
    unsigned mode=c->flags&BY_CAR ? CAR : c->flags&ON_BIKE ? BIKE : FOOT;
    if (!!(c->flags&COLD_SEASON)!=map_winter(mode)) {
        map_set_winter_mask(c->flags&COLD_SEASON ? (CAR|BIKE|FOOT) : 0);
        region_close_roads(map);
        if (!region_open_roads(map)) return 0;
    }
    nav_set_mode(&n,mode);
    n.north_up=1;
    n.follow_zoom=2;
    unsigned start=(c->hour*60+c->minute)*60;
    map_set_options(mode,c->flags&~(BY_CAR|ON_BIKE|COLD_SEASON));
    map_set_departure(c->enabled,c->date,start);
    nav_address(&n,c->from,"",0);
    unsigned tick=bench_time();
    nav_address(&n,c->to,profiles ? (c->to.x==-379743 ? "Метро ВДНХ" : "ВДНХ, главный вход") : "",1);
    unsigned usec=bench_time()-tick;
    unsigned retry=0,now=start;
    int delay_ok=!c->late || simulate_delay(&n,c,&now,&retry);
    Route *p=&n.route;
    int ok=delay_ok && n.result==ROUTED && p->count>1 && p->cost && p->dm && p->ride_count<=4 &&
           p->timetable==c->expected;
    char actual[320]="";
    unsigned ready=now;
    for (unsigned j=0;j<p->ride_count;j++) {
        const RailRide *r=p->rides+j;
        int walk=walk_dm(p,j);
        if (walk<0 || (j && walk>6500) || route_ride(p,r->first)!=r) ok=0;
        char part[96];
        if (r->scheduled) {
            if (r->type<1 || r->type>5 || !(c->flags&(ROUTE_METRO<<(r->type-1)))) ok=0;
            if (j && p->rides[j-1].scheduled && r->departure<ready+60) ok=0;
            if (j && mode==FOOT && r->wait<map_transfer_minutes()*60) ok=0;
            if (p->timetable!=1 || r->arrival<r->departure || r->departure<ready ||
                r->wait>r->departure-ready ||
                (r->scheduled==1 && (r->departure%60 || r->arrival%60)) ||
                (r->scheduled==2 && r->type>2)) ok=0;
            if (!j || p->rides[j-1].scheduled) {
                /* The road compiler rounds each edge up to a decimetre.
                   Account for this on long approaches, plus the clock tick. */
                int approach=(int)(r->departure-ready)-(int)r->wait;
                int edges=(int)(r->first-(j ? p->rides[j-1].last : 0));
                int excess=13*approach-walk;
                if (mode==FOOT && (excess < -26 || excess > (profiles ? 26+edges : 26))) ok=0;
            }
            ready=r->arrival;
            snprintf(part,sizeof(part),"%s%s@%u-%u",r->scheduled==2 ? "~" : "",r->line,r->departure/60,r->arrival/60);
        } else snprintf(part,sizeof(part),"%s",r->line);
        size_t used=strlen(actual);
        snprintf(actual+used,sizeof(actual)-used,"%s%s",j?"/":"",part);
        fprintf(legs,"%s\t%u\t%u\t%s\t%s\t%s\t%d\t%u\t%u\t%u\t%d\t%u\t%u\n",
                c->test,j+1,r->type,r->line,r->name,r->to,r->scheduled,r->departure,
                r->arrival,r->wait,walk,r->first,r->last);
    }
    fflush(legs);
    if (c->late) {
#ifdef __psp__
        if (c->screens && !screenshot(&n,c,"live")) ok=0;
#endif
        n.gps=MANUAL;
        n.gps_locked=0;
        nav_overview(&n);
    }
    if (profiles) profile_row(profiles,c,&n);
    /* At the handoff the walk replaces the driving path. Snapshot the
       original plan, so the report still describes the complete trip. */
    unsigned count=p->count+(p->walk ? p->walk->count : 0),dm=p->dm+n.walk_dm;
    unsigned cost=p->cost,rides=p->ride_count;
    int demo=n.result==ROUTED && play(&n,c);
    if (!demo || (c->journey && strcmp(actual,c->journey)) || (!profiles && n.end_gap)) ok=0;
    if (p->timetable==1 && p->plan_date!=c->date) ok=0;
    fprintf(plans,"%s\t%u\t%u\t%u\t%d\t%d\t%u\t%u\t%u\t%u\t%s\t%d\t%u\t%u\t%u\t%s\n",
            c->test,c->date,start,c->flags,p->timetable,n.result,count,dm,cost,rides,
            actual,demo,usec,now,retry,ok?"ok":"FAILED");
    fflush(plans);
    route_free(p);
    return ok;
}

int main(void)
{
    FILE *plans=fopen(REPORT "timetable.tsv","w"),*legs=fopen(REPORT "timetable-legs.tsv","w");
    if (!plans || !legs) return 1;
    fputs("test\tdate\tstart_s\tflags\ttimetable\tresult\tpoints\tdm\tcost\trides\tjourney\tdemo\tplan_us\tready_s\tretry_us\tstatus\n",plans);
    fputs("test\tride\ttype\tline\tfrom\tto\tscheduled\tdepart_s\tarrive_s\twait_s\twalk_dm\tfirst\tlast\n",legs);
    Map map={0};
    unsigned failed=0,count=0;
    /* Historical timetable fixtures deliberately retain their old
       departure choices. The profile suite exercises the user setting. */
    FILE *marker=fopen("ivanteevka.txt","r");
    int use_profiles=marker!=NULL;
    unsigned minutes=0;
    if (marker) {
        if (fscanf(marker,"%u",&minutes)!=1 || minutes>TRANSFER_MAX_MINUTES) return 1;
        fclose(marker);
    }
    map_set_transfer_minutes(minutes);
    if (!map_open(&map,"maps/moscow/map.bin")) failed++;
    else {
#ifdef __psp__
        sceDisplaySetMode(0,WIDTH,HEIGHT);
        lang_set("ru");
        char address[MAP_PATH];
        if (!map_path(&map,"addresses.bin",address)) failed++;
        else {
            search_init(&book,&map,address);
            if (!book.ids || !book.book.house_count) failed++;
        }
        if (!settings_shot()) failed++;
#endif
        MapStream *rail=map_file(&map,"railtime.bin");
        const Case *list=rail ? rail_cases : cases;
        unsigned total=rail ? sizeof(rail_cases)/sizeof(*rail_cases) : sizeof(cases)/sizeof(*cases);
        if (rail) mapio_close(rail);
        FILE *profiles=NULL;
        if (use_profiles) {
            profiles=fopen(REPORT "profiles.tsv","w");
            if (!profiles) return 1;
            fputs("test\tmode\toptions\tstart_m\tend_m\tstart_gap\tend_gap\ttail_dm\tcrc32\n",profiles);
            list=ivanteevka_cases;
            total=sizeof(ivanteevka_cases)/sizeof(*list);
        }
        for (unsigned i=0;i<total;i++) {
            count++;
            if (!run_case(&map,plans,legs,profiles,list+i)) failed++;
        }
        if (profiles) fclose(profiles);
#ifdef __psp__
        search_free(&book);
#endif
        map_close(&map);
    }
    fclose(plans);
    fclose(legs);
    FILE *result=fopen(REPORT "timetable-result.txt","w");
    if (result) {
        fprintf(result,"tests=%u failed=%u\n",count,failed);
        fclose(result);
    }
#ifdef __psp__
    sceKernelExitGame();
#endif
    return !count||failed;
}
