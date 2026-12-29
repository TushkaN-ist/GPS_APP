#include "journey.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#endif

/* This uses the same catalogue, planner and streaming switch as the PSP. */
static void crossing(const char *prefix,unsigned mode,int reverse)
{
    char start[32],finish[32],path[MAP_PATH];
    snprintf(start,sizeof start,"%s-p0%d",prefix,reverse ? 2 : 1);
    snprintf(finish,sizeof finish,"%s-p0%d",prefix,reverse ? 1 : 2);
    assert(border_available(start,finish,mode));
    assert(!border_available(start,"osm-missing",mode));
    Map map,other;
    assert(border_path(start,path) && map_open(&map,path));
    assert(border_path(finish,path) && map_probe(&other,path));
    Journey journey={0};
    Picker picker={0};
    Catalog catalog={0};
    catalog_scan(&catalog,NULL);
    Nav nav;
    nav_init_map(&nav,&map);
    nav_set_mode(&nav,mode);
    Point end;
    assert(map_project(&map,53,reverse ? 50.119 : 50.001,&nav.from));
    assert(map_project(&other,53,reverse ? 50.001 : 50.119,&end));
    nav.plan=ORIGIN_ONLY;
    nav.center=nav.from;
    assert(journey_available(&nav,&other));
    const char *why=journey_plan(&journey,&nav,&picker,&catalog,&other,end,"Goal",NULL);
    if (why) fprintf(stderr,"%s: %s\n",prefix,why);
    assert(!why && nav.parts==2 && nav.part==1 && journey.via);
    map_close(&other);
    nav_play(&nav);
    unsigned total=nav.route.dm+nav.onward_dm;
    assert(total>75000 && total<86000);
    nav_advance(&nav,nav.route.dm/(10.f*DEMO_SPEED)+1);
    assert(nav.crossing && !nav.arrived);
    journey_sync(&journey,&nav,&picker);
    assert(nav.part==2 && !nav.crossing && nav.route.count && nav.follow);
    char id[32];
    assert(border_area(nav.map,id) && !strcmp(id,finish));
    nav_advance(&nav,nav.route.dm/(10.f*DEMO_SPEED)+1);
    assert(nav.arrived && nav.to.x==end.x && nav.to.y==end.y);
    nav_clear_trip(&nav);
    journey_sync(&journey,&nav,&picker);
    search_free(&picker);
    journey_close(&journey);
    route_free(&nav.route);
    map_close(&map);
    catalog_free(&catalog);
}

int main(void)
{
    unsigned count=0;
    for (unsigned winter=0;winter<=1;winter++) {
        map_set_winter_mask(winter ? 7 : 0);
        for (unsigned mode=1;mode<=4;mode*=2)
            for (unsigned mask=0;mask<=7;mask++) {
                map_set_options(mode,mask);
                for (int reverse=0;reverse<=1;reverse++) {
                    crossing("osm-test",mode,reverse);
                    crossing("osm-test-2",mode,reverse);
                    count+=2;
                }
            }
    }
#ifdef __psp__
    FILE *result=fopen("ms0:/parts-result.txt","w");
    if (!result) return 1;
    fprintf(result,"routes=%u\n",count);
    fclose(result);
    sceKernelExitGame();
#else
    printf("%u routes across generated parts, switching and arrival OK\n",count);
#endif
    return 0;
}
