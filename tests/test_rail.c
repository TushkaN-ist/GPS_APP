/* The same WLD1 and TRN1 queries run on a PC and in a PSP-1000 process. */
#include <stdint.h>
#include <string.h>
#include "nav.h"
#include <math.h>
#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#define REPORT "ms0:/"
static unsigned rail_time(void) {return sceKernelGetSystemTimeLow();}
#else
#include <time.h>
#define REPORT "../pc/"
static unsigned rail_time(void) {return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC);}
#endif

enum { NORTH,SOUTH,LOBNYA,ODINTSOVO,YUNGORODOK,ALABINSKAYA,LIKHOBORY,LUZHNIKI,NAKHABINO,PODOLSK };
static const Point rail_pins[]={
    {-378349,-165641},{-385379,-133749}, /* Moscow metro 6, relation 300618 */
    {-389755,-179577},{-402975,-141628}, /* MCD D1, relation 10309185 */
    {439585,132152},{429945,132521},     /* Samara metro 1, relation 173532 */
    {-385347,-161088},{-384857,-147045}, /* MCC, relation 6548266 */
    {-409275,-160454},{-384624,-114841}  /* MCD D2, relation 10309306 */
};
static const char *rail_names[]={"Медведково","Новоясеневская","Лобня","Одинцово",
    "Юнгородок","Алабинская","Лихоборы","Лужники","Нахабино","Подольск"};
typedef struct {
    const char *label;
    unsigned from,to,mode,flags,kind;
} RailTest;
static const RailTest rail_cases[]={
    {"metro",NORTH,SOUTH,FOOT,ROUTE_METRO,1},
    {"metro-reverse",SOUTH,NORTH,FOOT,ROUTE_METRO,1},
    {"metro-off",NORTH,SOUTH,FOOT,0,0},
    {"metro-bike",NORTH,SOUTH,BIKE,ROUTE_METRO,0},
    {"train",LOBNYA,ODINTSOVO,FOOT,ROUTE_TRAIN,2},
    {"train-bike",LOBNYA,ODINTSOVO,BIKE,ROUTE_TRAIN,2},
    {"train-bike-back",ODINTSOVO,LOBNYA,BIKE,ROUTE_TRAIN|ROUTE_NO_FERRY,2},
    {"train-off",LOBNYA,ODINTSOVO,FOOT,0,0},
    {"train-bike-off",LOBNYA,ODINTSOVO,BIKE,0,0},
    {"samara",YUNGORODOK,ALABINSKAYA,FOOT,ROUTE_METRO|ROUTE_TRAIN,1},
    {"mcc",LIKHOBORY,LUZHNIKI,BIKE,ROUTE_TRAIN,2},
    {"diameter-2",NAKHABINO,PODOLSK,BIKE,ROUTE_TRAIN|ROUTE_METRO,2},
    {"metro-shortest",NORTH,SOUTH,FOOT,ROUTE_METRO|ROUTE_SHORTEST,0},
    {"metro-restricted",NORTH,SOUTH,FOOT,ROUTE_METRO|ROUTE_NO_TOLL|ROUTE_NO_DIRT,1}
};

static int play_rail(Nav *n)
{
    int last=nav_remaining_metres(n);
    nav_play(n);
    for (unsigned i=0;n->playing && i<10000;i++) {
        nav_advance(n,0.5f);
        int left=nav_remaining_metres(n);
        if (left>last || left<0) return 0;
        last=left;
    }
    return n->arrived && !n->playing && n->notice==NOTICE_ARRIVAL &&
        n->leg+1==n->route.count && last==0;
}

/* Synthetic 1 Hz input, with a gentle curve up to 60 m from each chord.
   The speed exceeds the normal walking and cycling thresholds. */
static int fixes_rail(Nav *n)
{
    n->gps=GPS_OK;
    n->gps_locked=1;
    n->position=n->route.points[0];
    n->arrived=n->notice=n->leg=0;
    n->travelled=n->leg_metres=0;
    int left=nav_remaining_metres(n);
    unsigned version=n->route_version;
    GpsFix fix={0};
    for (unsigned i=1;i<n->route.count;i++) {
        Point a=n->route.points[i-1],b=n->route.points[i];
        double dx=b.x-a.x,dy=b.y-a.y,len=hypot(dx,dy);
        if (!len) continue;
        const RailRide *ride=route_ride(&n->route,i-1);
        double step=ride ? 23.0 : 4.0;
        int steps=(int)ceil(len/step);
        for (int k=1;k<=steps;k++) {
            double t=k/(double)steps,offset=ride ? fmin(60.0,len/20)*sin(3.141592653589793*t) : 0;
            Point p={a.x+(int)round(t*dx-offset*dy/len),a.y+(int)round(t*dy+offset*dx/len)};
            GeoPoint geo=map_coordinates(n->map,p);
            fix=(GpsFix){geo.lat,geo.lon,(float)(step*3.6),-1,8};
            nav_receive(n,1,&fix);
            if (n->gps_suspect || !n->gps_locked || n->rerouted || version!=n->route_version ||
                n->notice==NOTICE_REROUTE || nav_remaining_metres(n)>left) {
                fprintf(stderr,"GPS lost at %u/%d, leg %u, suspect %d, off %d, remaining %d\n",
                        i,k,n->leg,n->gps_suspect,n->off_count,nav_remaining_metres(n));
                return 0;
            }
            left=nav_remaining_metres(n);
        }
    }
    fix.speed_kmh=0;
    for (int k=0;k<4 && !n->arrived;k++) nav_receive(n,1,&fix);
    if (!n->arrived) fprintf(stderr,"GPS no arrival, leg %u, near %d, off %d, remaining %d\n",
                             n->leg,n->near_finish,n->off_count,nav_remaining_metres(n));
    return n->arrived && n->notice==NOTICE_ARRIVAL && !n->rerouted &&
        version==n->route_version && nav_remaining_metres(n)<=1;
}

static int rail_case(Map *map,FILE *log,const RailTest *t)
{
    unsigned time=rail_time();
    map_set_options(t->mode,t->flags);
    int from=region_nearest(map,rail_pins[t->from],t->mode,0,SNAP_METRES);
    int to=region_nearest(map,rail_pins[t->to],t->mode,1,SNAP_METRES);
    Route path={0};
    int result=from<0||to<0 ? -1 : route_find(map,from,to,t->mode,&path);
    unsigned elapsed=rail_time()-time;
    RailRide empty={0},first=path.ride_count ? path.rides[0] : empty;
    RailRide second=path.ride_count>1 ? path.rides[1] : empty,*r=&first;
    int transfer=t->from==NAKHABINO;
    int ok=result==1 && path.count>=2 && path.dm>0 && path.cost>0 &&
        path.ids[0]==(uint32_t)from && path.ids[path.count-1]==(uint32_t)to &&
        path.ride_count==(unsigned)(transfer?2:!!t->kind) && r->type==t->kind;
    const char *line=t->from==YUNGORODOK?"1":t->from==LIKHOBORY?"14":t->from==NAKHABINO?"D2":
        t->kind==1?"6":t->mode==BIKE?"D1":"Савёлово => Можайск";
    if (t->kind) ok=ok && !strcmp(r->line,line) &&
        !strcmp(r->name,rail_names[t->from]) && !strcmp(r->to,transfer?"Царицыно":rail_names[t->to]) &&
        r->first<r->last && r->last<path.count;
    if (transfer) ok=ok && second.type==2 && !strcmp(second.line,"D2") && !strcmp(second.name,r->to) &&
        !strcmp(second.to,rail_names[t->to]) && second.first==r->last && second.last<path.count;
    Nav n={.map=map,.route=path,.from=rail_pins[t->from],.to=rail_pins[t->to],
           .mode=t->mode,.start=from,.end=to,.plan=TRIP,.result=ROUTED};
    int demo=result==1 && play_rail(&n);
    int gps=-1;
    if (path.ride_count) gps=fixes_rail(&n);
    ok=ok && demo && gps!=0;
    fprintf(log,"%s\t%u\t%u\t%d\t%u\t%u\t%u\t%u\t%u\t%s\t%s\t%s\t%u\t%u\t%s\t%s\t%s\t%d\t%d\t%u\t%s\n",
        t->label,t->mode,t->flags,result,path.count,path.dm,path.cost,path.ride_count,
        r->type,r->line,r->name,r->to,r->first,r->last,second.line,second.name,second.to,
        demo,gps,elapsed,ok?"ok":"FAILED");
    fflush(log);
    route_free(&n.route);
    return ok;
}

int main(void)
{
    Map db={0};
    FILE *log=fopen(REPORT "rail.tsv","w");
    if (!log) return 1;
    fputs("test\tmode\tflags\tresult\tpoints\tdm\tcost\trides\ttype\tline\tfrom\tto\tfirst\tlast\tline2\tfrom2\tto2\tdemo\tgps\tplan_us\tstatus\n",log);
    int count=0, failed=0;
    if (!map_probe(&db,"map.bin") || !region_open_roads(&db)) failed=1;
    else for (unsigned i=0;i<sizeof(rail_cases)/sizeof(*rail_cases);++i) {
        const RailTest *t=rail_cases+i;
        if (t->flags&ROUTE_ROAD_MASK) {
            FILE *opt=fopen("opt2.bin","rb");
            if (!opt) continue;
            fclose(opt);
        }
        ++count;
        if (!rail_case(&db,log,t)) ++failed;
    }
    region_close_roads(&db);
    fclose(log);
    FILE *result=fopen(REPORT "rail-result.txt","w");
    if (result) {
        fprintf(result,"tests=%d failed=%d\n",count,failed);
        fclose(result);
    }
#ifdef __psp__
    sceKernelExitGame();
#endif
    return !count||failed;
}
