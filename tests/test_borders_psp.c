/* PPSSPP integration test. Same 14 MiB app heap, no user settings or GPS. */
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#include "borders.h"
#include <malloc.h>
#include <math.h>

typedef struct {
    const char *name, *area;
    double lat, lon;
    unsigned mode;
} Trip;

static const Trip trips[]={
    {"Petersburg","osm-sankt-peterburg",59.9387,30.315,CAR},
    {"Petersburg","osm-sankt-peterburg",59.9387,30.315,FOOT},
    {"Petersburg","osm-sankt-peterburg",59.9387,30.315,BIKE},
    {"Vladivostok","osm-primorskiy-kray",43.116,131.884,CAR},
    {"Moscow","m5",55.75281,37.61129,CAR}
};

static int open_book(Picker *s,const Map *m)
{
    char path[MAP_PATH];
    if (!map_path(m,"addresses.bin",path)) return 0;
    search_init(s,m,path);
    return s->ids && s->book.house_count && address_load(&s->book,s->book.street_count/2);
}

/* Record allocator snapshots, not the instantaneous allocation peak.
   Arena includes free blocks retained by newlib between routing queries. */
static int run_trip(const Trip *t, const Catalog *catalog, FILE *summary, FILE *legs)
{
    Journey j={0};
    Nav n={0};
    Picker picker={0}, search={0};
    Map m={0}, target={0};
    Point goal;
    char path[MAP_PATH], area[32];
    unsigned plan_us=0, switch_us=0, slowest=0, parts=0, passed=0;
    uint32_t travelled=0, predicted=0;
    int before=0, after=0, gap=-1;
    const char *status="origin";

    fprintf(summary,"%s\t%u\t",t->name,t->mode);
    fflush(summary);
    int inbound=!strcmp(t->area,"m5");
    if (!map_open(&m,inbound ? "maps/osm-sankt-peterburg/map.bin" : "maps/moscow/map.bin")) goto done;
    nav_init_map(&n,&m);
    nav_set_mode(&n,t->mode);
    if (!map_project(&m,inbound ? 59.9387 : 55.7522,inbound ? 30.315 : 37.6156,&n.from)) goto done;
    n.center=n.from;
    n.plan=ORIGIN_ONLY;
    if (m.shared[0]) journey_index(&j,&m,catalog);
    journey_sync(&j,&n,&picker);
    if (!picker.ids && !open_book(&picker,&m)) goto done;

    status="target";
    if (!border_path(t->area,path) || !map_preview(&target,inbound ? "maps/moscow/map.bin" : path) ||
        !map_project(&target,t->lat,t->lon,&goal)) goto done;
    status="not_available";
    if (!journey_available(&n,&target)) goto done;
    /* Mirror choose_finish: only the target's index stays open while
       planning. Reacquire the local book after closing the preview. */
    search_free(&picker);
    status="target_addresses";
    if (!open_book(&search,&target)) goto done;
    before=mallinfo().uordblks;
    unsigned start=sceKernelGetSystemTimeLow();
    status=journey_plan(&j,&n,&picker,catalog,&target,goal,t->name,NULL);
    plan_us=sceKernelGetSystemTimeLow()-start;
    after=mallinfo().uordblks;
    if (status) goto done;
    search_free(&search);
    map_close(&target);
    status="start_addresses";
    if (!picker.ids && !open_book(&picker,n.detail ? n.detail : n.map)) goto done;

    status="plan";
    if (n.result!=ROUTED || !nav_transit(&n) || n.part!=1 || !n.route.count) goto done;
    parts=n.parts;
    predicted=n.route.dm+n.onward_dm;
    nav_play(&n);
    for (unsigned i=0;i<parts;++i) {
        status="leg";
        if (!n.playing || !n.follow || n.result!=ROUTED || n.mode!=t->mode ||
            !n.route.count || !border_area(n.map,area) || strcmp(n.destination,t->name))
            goto done;
        int transit=nav_transit(&n);
        unsigned part=n.part, version=n.route_version;
        struct mallinfo info=mallinfo();
        fprintf(legs,"%s\t%u\t%u\t%u\t%s\t%u\t%u\t%u\t%u\t%d\t%d\t",
                t->name,t->mode,part,parts,area,n.route.count,n.route.dm,n.onward_dm,
                picker.book.house_count,info.uordblks,info.arena);
        fflush(legs);
        travelled+=n.route.dm;
        /* Use the actual demo endpoint logic, including zero-length legs.
           The extra second absorbs rounding of the distance in decimetres. */
        nav_advance(&n,n.route.dm/(10.f*DEMO_SPEED)+1);
        unsigned elapsed=0;
        if (transit) {
            status="premature_finish";
            if (!n.crossing || n.arrived || n.notice==NOTICE_ARRIVAL ||
                !n.playing || !n.follow) goto leg_done;
            start=sceKernelGetSystemTimeLow();
            journey_sync(&j,&n,&picker);
            elapsed=sceKernelGetSystemTimeLow()-start;
            switch_us+=elapsed;
            if (elapsed>slowest) slowest=elapsed;
            status="switch";
            if (n.crossing || n.arrived || !n.playing || !n.follow ||
                n.route_version==version || (nav_transit(&n) && n.part<=part)) goto leg_done;
            ++passed;
            status=NULL;
        } else {
            journey_sync(&j,&n,&picker);
            gap=(int)round(hypot(n.position.x-goal.x,n.position.y-goal.y));
            status="arrival";
            if (n.arrived && !n.playing && !n.crossing && !strcmp(area,t->area) &&
                n.notice==(n.end_gap ? NOTICE_NONE : NOTICE_ARRIVAL) &&
                gap<=RECOVERY_METRES && passed && travelled) status=NULL;
        }
leg_done:
        fprintf(legs,"%u\t%s\n",elapsed,status ? status : "ok");
        fflush(legs);
        if (status || !transit) goto done;
    }
    status="too_many_legs";
done:
    fprintf(summary,"%u\t%u\t%u\t%u\t%u\t%u\t%u\t%d\t%d\t%d\t%d\t%d\t%s\n",
            parts,passed,predicted,travelled,plan_us,switch_us,slowest,before,after,
            mallinfo().arena,n.arrived,gap,status ? status : "ok");
    fflush(summary);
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
    FILE *summary=fopen("ms0:/borders.tsv","w");
    FILE *legs=fopen("ms0:/border-legs.tsv","w");
    if (!summary || !legs) {
        sceKernelExitGame();
        return 1;
    }
    fputs("target\tmode\tparts\tswitches\tpredicted_dm\ttravelled_dm\tplan_us\tswitch_us\tmax_switch_us\theap_before\theap_after\tarena\tarrived\tgap_m\tstatus\n",summary);
    fputs("target\tmode\tpart\tparts\tarea\tpoints\tdm\tonward_dm\thouses\theap_used\tarena\tswitch_us\tstatus\n",legs);
    fflush(summary);
    fflush(legs);
    unsigned start=sceKernelGetSystemTimeLow();
    Catalog catalog={0};
    catalog_scan(&catalog,NULL);
    unsigned scan=sceKernelGetSystemTimeLow()-start;
    int failed=0;
    for (unsigned i=0;i<sizeof(trips)/sizeof(*trips);++i)
        if (!run_trip(trips+i,&catalog,summary,legs)) ++failed;
    fclose(legs);
    fclose(summary);
    FILE *result=fopen("ms0:/borders-result.txt","w");
    if (result) {
        fprintf(result,"maps=%d incomplete=%d failed=%d scan_us=%u total_us=%u\n",
                catalog.count,catalog.incomplete,failed,scan,sceKernelGetSystemTimeLow()-start);
        fclose(result);
    }
    catalog_free(&catalog);
    sceKernelExitGame();
    return failed!=0;
}
