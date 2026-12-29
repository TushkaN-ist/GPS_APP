/* Host test. Link the same sources as test_timetable except region_route.c,
   included below. An optional M5 WLD1 descriptor runs actual timed journeys.
   All rule changes are made in memory, never in the installation. */
#include <assert.h>
#include "nav.h"
#include "../src/psp/nav/region_route.c"

static void set_rules(Map *map,const char *rules)
{
    Roads *db=map->roads;
    if (!db->changes) db->changes=calloc(1,sizeof(*db->changes));
    assert(db->changes);
    *db->changes=(struct MapChanges){0};
    while (*rules) {
        char line[128];
        size_t n=strcspn(rules,"\n");
        assert(n<sizeof(line));
        memcpy(line,rules,n);
        line[n]=0;
        parse_map_rule(map,db->changes,line);
        rules+=n;
        if (*rules) ++rules;
    }
}

static void pattern_test(void)
{
    Map map={.roads=calloc(1,sizeof(Roads))};
    assert(map.roads);
    set_rules(&map,"20261228 20261228 metro 1\n"
                   "20261228 20261228 train d3\n"
                   "20261228 20261228 train 7234\n"
                   "20261228 20261228 train 7108\n"
                   "20261228 20261228 train 7001/7002\n"
                   "20261228 20261228 bus *\n"
                   "20261228 20261228 tram т1\n"
                   "20261228 20261228 trolley 9");
    static const struct { unsigned kind,offset,closed; const char *label; } refs[]={
        {1,0,1,"1"},{1,15,0,"10"},{1,30,0,"1А"},{1,0,1,"1"},
        {2,2047,1,"D3"},{2,2060,0,"D4"},{2,2070,0,"D30"},
        {2,2080,1,"7233/7234/7235"},{2,2098,1,"7107;7108"},{2,2110,0,"71080"},
        {3,17,1,"5"},{4,19,1,"Т1"},{4,33,0,"9"},{5,33,1,"9"},{5,35,0,"90"}
    };
    static const struct { unsigned id,number,closed; } trains[]={
        {3,7000,1},{4,7000,0},{1,7233|(7234u<<16),1},{0,7108,1},
        {0,7109,0},{0,7001|(7002u<<16),1},{0,7001,0}
    };
    enum { BASE=sizeof refs/sizeof(*refs), COUNT=BASE+sizeof trains/sizeof(*trains) };
    RailLine lines[COUNT]={0};
    uint32_t clock[BASE]={0};
    char text[2120]={0};
    for (unsigned i=0;i<BASE;i++) {
        strcpy(text+refs[i].offset,refs[i].label);
        lines[i]=(RailLine){.kind=refs[i].kind,.label=refs[i].offset,.flags=1};
    }
    for (unsigned i=BASE;i<COUNT;i++)
        lines[i]=(RailLine){.kind=2,.label=trains[i-BASE].number,.id=trains[i-BASE].id,.flags=1};
    FILE *file=tmpfile();
    assert(file && fwrite(text,1,sizeof text,file)==sizeof text);
    RailData d={.h={.lines=COUNT,.strings=sizeof text},.l=lines,.file=mapio_wrap(file),
                .clock={.base=BASE,.data=clock}};
    assert(d.file);
    map_set_departure(1,20261227,0);
    assert(rail_closures(&map,&d,ROUTE_TRANSIT_MASK));
    for (unsigned i=0;i<COUNT;i++) assert(line_allowed(lines+i,FOOT,ROUTE_TRANSIT_MASK));
    map_set_departure(0,20261228,0);
    assert(rail_closures(&map,&d,ROUTE_TRANSIT_MASK));
    for (unsigned i=0;i<COUNT;i++) {
        int closed=i<BASE ? refs[i].closed : trains[i-BASE].closed;
        assert(line_allowed(lines+i,FOOT,ROUTE_TRANSIT_MASK)==!closed);
        if (lines[i].kind<=2) assert(line_allowed(lines+i,BIKE,ROUTE_RAIL_MASK)==!closed);
    }
    mapio_close(d.file);
    map_close(&map);
    puts("TRN and RLT line restrictions passed.");
}

static void journey_test(Map *map,Point from,Point to,unsigned options,int timed,
                         const char *rule,const char *blocked,unsigned kind)
{
    char text[128];
    snprintf(text,sizeof text,"20261228 20261228 %s",rule);
    set_rules(map,text);
    map_set_transfer_minutes(2);
    map_set_options(FOOT,options);
    for (int active=0;active<=1;active++) {
        map_set_departure(timed,active ? 20261228 : 20261229,7*3600+45*60);
        Nav n;
        nav_init_map(&n,map);
        nav_set_mode(&n,FOOT);
        nav_address(&n,from,"",0);
        nav_address(&n,to,"",1);
        assert(n.result==ROUTED && n.route.transit_status!=TRANSIT_ERROR);
        assert(n.route.timetable==timed);
        printf("%s %s %s",timed?"timed":"TRN",rule,active?"blocked":"open");
        int found=0;
        for (unsigned i=0;i<n.route.ride_count;i++) {
            const RailRide *ride=n.route.rides+i;
            printf(" | %s",ride->line);
            if (ride->type==kind && (!blocked || !strcmp(ride->line,blocked))) found=1;
            if (active && !strcmp(rule,"train D3")) assert(strncmp(ride->line,"D3 ",3));
        }
        puts("");
        assert(found==!active);
        route_free(&n.route);
    }
}

int main(int argc,char **argv)
{
    setbuf(stdout,NULL);
    pattern_test();
    if (argc>1) {
        Map map;
        assert(map_open(&map,argv[1]));
        Point sokolniki={-377154,-154658},mytishchi={-371850,-168630};
        for (int timed=0;timed<=1;timed++) {
            journey_test(&map,sokolniki,mytishchi,ROUTE_RAIL_MASK,timed,"metro 1","1",1);
            journey_test(&map,sokolniki,mytishchi,ROUTE_RAIL_MASK,timed,"train *",NULL,2);
        }
        journey_test(&map,sokolniki,mytishchi,ROUTE_RAIL_MASK,1,"train 7108","7108",2);
        Point yelokhovo={-377481,-152779},khimki={-391830,-166243};
        journey_test(&map,yelokhovo,khimki,ROUTE_TRANSIT_MASK,1,"train D3","D3 7231/7232",2);
        journey_test(&map,yelokhovo,khimki,ROUTE_TRANSIT_MASK,1,"train 7232","D3 7231/7232",2);
        Point vdnh={-379653,-158426},yasny={-381014,-164294};
        journey_test(&map,vdnh,yasny,ROUTE_BUS,1,"bus 533","533",3);
        map_close(&map);
    }
    return 0;
}
