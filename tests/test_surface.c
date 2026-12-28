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
static unsigned surface_time(void) {return sceKernelGetSystemTimeLow();}
#else
#include <time.h>
#define REPORT "../pc/"
static unsigned surface_time(void) {return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC);}
#endif

typedef struct {
    unsigned kind;
    const char *line,*from,*to;
    unsigned walk_before;
} Boarding;
typedef struct {
    const char *label;
    Point from,to;
    unsigned mode,flags;
    Boarding expected[4];
} SurfaceTest;

/* Real stop coordinates in the M5 WLD1 projection. */
static const SurfaceTest surface_cases[]={
    /* Togliatti. The return is a different service, with access on foot. */
    {"trolley",{376285,98732},{377706,96548},FOOT,ROUTE_TROLLEY,
        {{5,"14","Детский сад Соловушка","12 квартал",0}}},
    {"trolley-back",{377706,96548},{376285,98732},FOOT,ROUTE_TROLLEY,
        {{5,"13","Заводская","Детский сад Соловушка",0}}},
    {"trolley-off",{376285,98732},{377706,96548},FOOT,ROUTE_BUS|ROUTE_TRAM,
        {{3,"303","Детский сад Соловушка","12 квартал",0}}},
    {"bus-46",{385648,94000},{384091,96578},FOOT,ROUTE_BUS,
        {{3,"46","КуйбышевАзот","Октябрьская улица",0}}},
    /* This PTv1 direction includes unnamed calls between named stops. */
    {"bus-131",{377706,96548},{384117,99138},FOOT,ROUTE_BUS,
        {{3,"Маршрутка 131","12 квартал","Дом природы",0}}},
    {"bus-131-back",{384117,99138},{377706,96548},FOOT,ROUTE_BUS,{{0}}},
    {"trolley-shortest",{376285,98732},{377706,96548},FOOT,ROUTE_TROLLEY|ROUTE_SHORTEST,{{0}}},
    {"trolley-restricted",{376285,98732},{377706,96548},FOOT,
        ROUTE_TROLLEY|ROUTE_NO_TOLL|ROUTE_NO_DIRT|ROUTE_NO_FERRY,
        {{5,"14","Детский сад Соловушка","12 квартал",0}}},
    {"trolley-bike",{376285,98732},{377706,96548},BIKE,ROUTE_SURFACE_MASK,{{0}}},
    {"trolley-car",{376285,98732},{377706,96548},CAR,ROUTE_SURFACE_MASK,{{0}}},

    /* Penza. The bus and trolleybus serve the same two stops. */
    {"bus",{98552,133675},{97824,136883},FOOT,ROUTE_BUS,
        {{3,"70","Центральный Рынок","Универсам",0}}},
    {"bus-off",{98552,133675},{97824,136883},FOOT,ROUTE_TRAM|ROUTE_TROLLEY,
        {{5,"2","Центральный Рынок","Универсам",0}}},
    {"bus-bike",{98552,133675},{97824,136883},BIKE,ROUTE_BUS,{{0}}},
    {"bus-none",{98552,133675},{97824,136883},FOOT,0,{{0}}},
    {"bus-all",{98552,133675},{97824,136883},FOOT,ROUTE_TRANSIT_MASK,
        {{3,"70","Центральный Рынок","Универсам",0}}},

    /* Samara. Check a road transfer as well as a shared platform. */
    {"tram",{436984,127115},{438048,129681},FOOT,ROUTE_TRAM,
        {{4,"21","Больница имени Середавина","улица Ставропольская",0}}},
    {"tram-off",{436984,127115},{438048,129681},FOOT,ROUTE_BUS|ROUTE_TROLLEY,
        {{3,"51","Улица Ташкентская","улица Ставропольская",0},
         {3,"9","улица Ставропольская","улица Советская",1}}},
    {"tram-bike",{436984,127115},{438048,129681},BIKE,ROUTE_TRAM,{{0}}},
    {"bus-metro",{430135,134801},{439585,132152},FOOT,ROUTE_TRANSIT_MASK,
        {{3,"56","улица Пензенская","Станция метро «Гагаринская»",0},
         {1,"1","Гагаринская","Юнгородок",1}}},
    {"metro-only",{430135,134801},{439585,132152},FOOT,ROUTE_METRO,
        {{1,"1","Московская","Юнгородок",0}}},
    {"three-buses",{430135,134801},{439585,132152},FOOT,ROUTE_BUS,
        {{3,"56","улица Пензенская","улица Тухачевского",0},
         {3,"41","улица Тухачевского","Площадь имени Кирова",0},
         {3,"21","Площадь имени Кирова","Авиагородок",0}}},
    {"trolley-metro",{429279,134567},{439585,132152},FOOT,ROUTE_TROLLEY|ROUTE_METRO,
        {{5,"20","Пригородный автовокзал / ЦУМ \"Самара\"",
                 "Станция метро \"Московская\" / Клиники Медуниверситет",0},
         {1,"1","Московская","Юнгородок",1}}},
    {"tram-train",{438344,131531},{440768,122213},FOOT,ROUTE_TRAM|ROUTE_TRAIN,
        {{4,"8","Площадь имени Кирова","Средневолжская",0},
         {2,"=> Жигулёвское море","Средневолжская","Козелковская",1}}},
    {"samara-mixed",{436035,124754},{439585,132152},FOOT,ROUTE_TRANSIT_MASK,
        {{3,"50","Пионерлагерь имени Гагарина","улица Аминева",0},
         {4,"7","улица Аминева","улица Фадеева",1},
         {3,"55","улица Фадеева","Станция метро «Безымянка»",1},
         {1,"1","Безымянка","Юнгородок",1}}},

    /* Moscow. Mixed transfers and a bicycle allowed on the D1. */
    {"tram-bus",{-382844,-135090},{-381046,-140306},FOOT,ROUTE_TRANSIT_MASK,
        {{4,"1","Чертаново-Центральное","Верхний Чертановский пруд",0},
         {3,"с929","Верхний Чертановский пруд","Театр «Шалом»",1}}},
    {"tram-metro",{-375856,-155248},{-384551,-147371},FOOT,ROUTE_TRAM|ROUTE_METRO,
        {{4,"7","Трамвайное депо имени Русакова","Метро «Сокольники»",0},
         {1,"1","Сокольники","Спортивная",1}}},
    {"tram-commuter",{-381720,-153784},{-373916,-145507},FOOT,ROUTE_TRAM|ROUTE_TRAIN,
        {{4,"7","Селезнёвская улица","МЦД Площадь трёх вокзалов",0},
         {2,"Шаховская => Тула","Площадь трёх вокзалов","Текстильщики",1}}},
    {"bus-mcc",{-392047,-153539},{-383202,-145500},FOOT,ROUTE_TRANSIT_MASK,
        {{3,"301","Хорошёвский мост","МЦК Хорошёво",0},
         {2,"14","Хорошёво","Площадь Гагарина",1}}},
    {"moscow-mixed",{-376402,-156499},{-382844,-135090},FOOT,ROUTE_TRANSIT_MASK,
        {{4,"4","Большая Оленья улица","Метро «Сокольники»",0},
         {1,"1","Сокольники","Библиотека имени Ленина",1},
         {1,"9","Боровицкая","Пражская",1},
         {3,"с960","Метро «Пражская»","Чертаново-Центральное",1}}},
    {"long-surface",{-389755,-179577},{-382597,-136328},FOOT,ROUTE_SURFACE_MASK,
        {{3,"25","Станция МЦД Лобня","Заболотье",0},
         {3,"т78","Заболотье","Метро «Верхние Лихоборы»",0},
         {3,"м40","Метро «Верхние Лихоборы»","Метро «Китай-город»",0},
         {3,"н8","Метро «Китай-город»","Кинотеатр «Ашхабад»",1}}},
    /* Hold endpoints constant to separate road restrictions from transit. */
    {"long-walk",{-389755,-179577},{-384624,-114841},FOOT,0,{{0}}},
    {"long-road",{-389755,-179577},{-384624,-114841},FOOT,
        ROUTE_NO_TOLL|ROUTE_NO_DIRT|ROUTE_NO_FERRY,{{0}}},
    {"long-open",{-389755,-179577},{-384624,-114841},FOOT,ROUTE_TRANSIT_MASK,
        {{2,"<= Лобня","Лобня","Тимирязевская",0},
         {1,"9","Тимирязевская","Дмитровская",1},
         {2,"Шаховская => Тула","Дмитровская","Подольск",1}}},
    {"long-restricted",{-389755,-179577},{-384624,-114841},FOOT,
        ROUTE_TRANSIT_MASK|ROUTE_NO_TOLL|ROUTE_NO_DIRT|ROUTE_NO_FERRY,
        {{2,"<= Лобня","Лобня","Тимирязевская",0},
         {1,"9","Тимирязевская","Дмитровская",1},
         {2,"Шаховская => Тула","Дмитровская","Подольск",1}}},
    {"bike-train",{-389755,-179577},{-402975,-141628},BIKE,ROUTE_TRAIN|ROUTE_SURFACE_MASK,
        {{2,"D1","Лобня","Одинцово",0}}}
};

static int play_surface(Nav *n)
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

/* Synthetic 1 Hz input along access walks, rides and transfers. Include
   a lateral offset on rides to exercise snapping on a curved street. */
static int fixes_surface(Nav *n,unsigned *seen)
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
        double step=!ride ? 2.0 : ride->type<3 ? 23.0 : 12.0;
        double deviation=!ride ? 0 : ride->type<3 ? 60.0 : 20.0;
        int steps=(int)ceil(len/step);
        for (int k=1;k<=steps;k++) {
            double t=k/(double)steps,offset=fmin(deviation,len/20)*sin(3.141592653589793*t);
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
            /* Confirm that navigation actually leaves the vehicle for the
               walking path and sees each new ride after the transfer. */
            for (unsigned j=0;j<n->route.ride_count;j++) {
                const RailRide *r=n->route.rides+j;
                if (n->leg>=r->first && n->leg<r->last) *seen|=1u<<(2*j);
                if (!j) continue;
                unsigned first=n->route.rides[j-1].last;
                if (i-1==(first+r->first-1)/2 && n->leg>=first &&
                    n->leg<r->first && !route_ride(&n->route,n->leg))
                    *seen|=1u<<(2*j-1);
            }
        }
    }
    fix.speed_kmh=0;
    for (int k=0;k<4 && !n->arrived;k++) nav_receive(n,1,&fix);
    if (!n->arrived || nav_remaining_metres(n)) fprintf(stderr,"GPS arrival check, leg %u, near %d, off %d, remaining %d\n",
                             n->leg,n->near_finish,n->off_count,nav_remaining_metres(n));
    return n->arrived && n->notice==NOTICE_ARRIVAL && !n->rerouted &&
        version==n->route_version && nav_remaining_metres(n)==0;
}

static int surface_case(Map *map,FILE *log,FILE *legs,const SurfaceTest *t)
{
    unsigned time=surface_time();
    map_set_options(t->mode,t->flags);
    unsigned flags=map_options(t->mode);
    int from=region_nearest(map,t->from,t->mode,0,SNAP_METRES);
    int to=region_nearest(map,t->to,t->mode,1,SNAP_METRES);
    Route path={0};
    int result=from<0||to<0 ? -1 : route_find(map,from,to,t->mode,&path);
    unsigned elapsed=surface_time()-time;
    unsigned count=0;
    while (count<4 && t->expected[count].kind) ++count;
    int ok=result==1 && path.count>=2 && path.dm && path.cost &&
        path.ids[0]==(uint32_t)from && path.ids[path.count-1]==(uint32_t)to &&
        path.ride_count==count &&
        flags==(t->mode==FOOT ? t->flags : t->flags&~ROUTE_SURFACE_MASK);
    unsigned seen=0,required=0;
    for (unsigned j=0;j<path.ride_count;j++) {
        const RailRide *r=path.rides+j;
        const Boarding *e=j<count ? t->expected+j : NULL;
        unsigned begin=j?path.rides[j-1].last:0;
        if (!e || r->type!=e->kind || strcmp(r->line,e->line) ||
            strcmp(r->name,e->from) || strcmp(r->to,e->to) ||
            begin>r->first || r->first>=r->last || r->last>=path.count ||
            route_ride(&path,r->first)!=r || route_ride(&path,r->last-1)!=r) ok=0;
        unsigned walk_dm=0;
        required|=1u<<(2*j);
        if (j && e && e->walk_before) {
            required|=1u<<(2*j-1);
            if (!begin || r->first<=begin || r->first+1>=path.count) ok=0;
            else {
                /* Include the two short connectors to the actual stops.
                   Nodes in between must exist in the MCZ2 foot graph. */
                double metres=0;
                for (unsigned p=begin;p<=r->first+1;p++) {
                    Point a=path.points[p-1],b=path.points[p];
                    metres+=hypot(b.x-a.x,b.y-a.y);
                    if (p<=r->first) {
                        Point v=region_node(map,FOOT,path.ids[p]);
                        if (!path.ids[p] || v.x!=b.x || v.y!=b.y ||
                            (p<r->first && route_ride(&path,p))) ok=0;
                    }
                }
                walk_dm=(unsigned)(10*metres+0.5);
                if (!walk_dm || walk_dm>6500) ok=0;
            }
        } else if (j && begin!=r->first) ok=0;
        fprintf(legs,"%s\t%u\t%u\t%s\t%s\t%s\t%u\t%u\t%u\n",
                t->label,j+1,r->type,r->line,r->name,r->to,r->first,r->last,walk_dm);
    }
    fflush(legs);
    Nav n={.map=map,.route=path,.from=t->from,.to=t->to,.mode=t->mode,
           .start=from,.end=to,.plan=TRIP,.result=ROUTED};
    int demo=result==1 && play_surface(&n);
    int gps=path.ride_count ? fixes_surface(&n,&seen) : -1;
    ok=ok && demo && gps!=0 && seen==required;
    fprintf(log,"%s\t%u\t%u\t%u\t%d\t%u\t%u\t%u\t%u\t%d\t%d\t%u\t%u\t%s\n",
        t->label,t->mode,t->flags,flags,result,path.count,path.dm,path.cost,path.ride_count,
        demo,gps,seen,elapsed,ok?"ok":"FAILED");
    fflush(log);
    route_free(&n.route);
    return ok;
}

int main(void)
{
    Map db={0};
    FILE *log=fopen(REPORT "surface.tsv","w"),*legs=fopen(REPORT "surface-legs.tsv","w");
    if (!log || !legs) return 1;
    fputs("test\tmode\tflags\tactive\tresult\tpoints\tdm\tcost\trides\tdemo\tgps\tseen\tplan_us\tstatus\n",log);
    fputs("test\tride\ttype\tline\tfrom\tto\tfirst\tlast\twalk_dm\n",legs);
    int count=0,failed=0;
    if (!map_probe(&db,"map.bin") || !region_open_roads(&db)) failed=1;
    else for (unsigned i=0;i<sizeof(surface_cases)/sizeof(*surface_cases);++i) {
        ++count;
        if (!surface_case(&db,log,legs,surface_cases+i)) ++failed;
    }
    region_close_roads(&db);
    fclose(log);
    fclose(legs);
    FILE *result=fopen(REPORT "surface-result.txt","w");
    if (result) {
        fprintf(result,"tests=%d failed=%d\n",count,failed);
        fclose(result);
    }
#ifdef __psp__
    sceKernelExitGame();
#endif
    return !count||failed;
}
