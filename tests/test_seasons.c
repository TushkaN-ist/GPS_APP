/* Synthetic SEAS files and one-vertex graphs. No installed maps needed. */
#include "map.h"
#include "region_format.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

#define DIR "build/tests/season-files/"
#define MAP DIR "map.bin"

static void save(const char *path,const void *data,size_t bytes)
{
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(data,1,bytes,f)==bytes && !fclose(f));
}

static int marker(const Map *m,const char *name)
{
    MapStream *f=map_file(m,name);
    if (!f) return -1;
    int c=mapio_getc(f);
    mapio_close(f);
    return c;
}

enum { VERTEX=sizeof(RoadHeader)+4*(GRID_CELLS+1)+sizeof(Snap) };

/* Summer and winter share the vertex ID but differ in coordinates and
   compression, so stale road pages and stale MCZ2 offsets are observable. */
static uint32_t graph(const char *path,unsigned mode,unsigned x,int level)
{
    static struct {
        RoadHeader h;
        uint32_t grid[GRID_CELLS+1];
        Snap snap;
        Place point;
    } data;
    data.h=(RoadHeader){"MCZ2",1,mode,1,VERTEX,sizeof(data),0,0};
    for (unsigned i=0;i<=GRID_CELLS;i++)
        data.grid[i]=i<=(GRID_SIDE/2)*(GRID_SIDE+1) ? VERTEX-sizeof(Snap) : VERTEX;
    data.snap=(Snap){CAN_USE|x,CAN_USE,VERTEX};
    data.point=(Place){x,0,0,0};
    enum { PAGE=4096, BLOCKS=(sizeof(data)+PAGE-1)/PAGE };
    uint32_t offsets[BLOCKS+1]={0};
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(&data.h,sizeof(data.h),1,f)==1 && fwrite(offsets,sizeof(offsets),1,f)==1);
    for (unsigned i=0;i<BLOCKS;i++) {
        offsets[i]=ftell(f);
        unsigned char packed[PAGE+64];
        uLongf bytes=sizeof(packed);
        unsigned size=sizeof(data)-i*PAGE;
        assert(compress2(packed,&bytes,(const Bytef *)&data+i*PAGE,size>PAGE ? PAGE : size,level)==Z_OK);
        assert(fwrite(packed,1,bytes,f)==bytes);
    }
    offsets[BLOCKS]=ftell(f);
    assert(!fseek(f,sizeof(data.h),SEEK_SET) && fwrite(offsets,sizeof(offsets),1,f)==1 && !fclose(f));
    return offsets[BLOCKS];
}

static void change_season(void)
{
    Map m={.regional=2,.directory=DIR};
    uint32_t *sizes=m.season_bytes;
    sizes[0]=graph(DIR "roads1.bin",CAR,10,1);
    sizes[1]=graph(DIR "roads2.bin",FOOT,20,1);
    sizes[2]=graph(DIR "roads4.bin",BIKE,40,1);
    sizes[4]=graph(DIR "winter/roads2.bin",FOOT,120,9);
    sizes[5]=graph(DIR "winter/roads4.bin",BIKE,140,9);
    assert(sizes[1]!=sizes[4]);
    uint32_t opt[]={0,1,FOOT,VERTEX+sizeof(Place),sizes[1],VERTEX,40,1,40,40};
    memcpy(opt,"OPT1",4);
    save(DIR "opt2.bin",opt,sizeof(opt));
    save(DIR "winter/opt2.bin","bad",3);
    map_set_winter_mask(0);
    map_set_options(FOOT,ROUTE_SHORTEST);
    assert(region_open_roads(&m));
    void *roads=m.roads;
    assert(region_nearest(&m,(Point){20,0},FOOT,0,1)==VERTEX);
    assert(region_node(&m,FOOT,VERTEX).x==20);

    /* A common car file must stay open even when it cannot be reopened. */
    sizes[0]++;
    map_set_winter_mask(CAR);
    RoadChange *change=NULL;
    assert(region_prepare_change(&m,&change) && !change);
    region_finish_change(&m,change,1);

    map_set_winter_mask(CAR|FOOT|BIKE);
    assert(region_prepare_change(&m,&change) && change);
    region_finish_change(&m,change,0); /* Simulate a failed settings write. */
    map_set_winter_mask(CAR);
    assert(m.roads==roads && region_node(&m,FOOT,VERTEX).x==20);
    assert(region_nearest(&m,(Point){20,0},FOOT,0,1)==VERTEX);

    /* An unavailable second candidate must also discard the first. */
    assert(!remove(DIR "winter/roads4.bin"));
    map_set_winter_mask(CAR|FOOT|BIKE);
    assert(!region_prepare_change(&m,&change) && !change);
    sizes[5]=graph(DIR "winter/roads4.bin",FOOT,140,9);
    assert(!region_prepare_change(&m,&change) && !change); /* Wrong header, correct size. */
    map_set_winter_mask(CAR);
    assert(m.roads==roads && region_node(&m,FOOT,VERTEX).x==20);
    sizes[5]=graph(DIR "winter/roads4.bin",BIKE,140,9);
    map_set_winter_mask(CAR|FOOT|BIKE);
    assert(region_prepare_change(&m,&change) && change);
    region_finish_change(&m,change,1);
    assert(m.roads==roads && region_node(&m,FOOT,VERTEX).x==120);
    assert(region_nearest(&m,(Point){120,0},FOOT,0,1)<0); /* No reuse of summer OPT1. */
    map_set_options(FOOT,0);
    assert(region_nearest(&m,(Point){120,0},FOOT,0,1)==VERTEX);
    assert(region_node(&m,CAR,VERTEX).x==10 && region_node(&m,BIKE,VERTEX).x==140);
    map_set_winter_mask(FOOT);
    assert(region_prepare_change(&m,&change) && change);
    region_finish_change(&m,change,1);
    assert(m.roads==roads && region_node(&m,BIKE,VERTEX).x==40 && region_node(&m,FOOT,VERTEX).x==120);
    map_close(&m);
}

int main(void)
{
    struct {
        char magic[4];
        uint32_t version;
        double lat,lon,scale;
        char city[32];
        Point demo[2];
        char shared[32];
    } h={"WLD1",1,55,50,70000,"Test",{{0,0},{1,1}},""};
    uint32_t meta[]={0,32,32,32,32,0,33};
    memcpy(meta,"SEAS",4);
    save(MAP,&h,sizeof(h));
    save(DIR "seasons.bin",meta,sizeof(meta));
    char road[33]="S";
    save(DIR "roads1.bin",road,32);
    save(DIR "roads2.bin",road,32);
    save(DIR "roads4.bin",road,32);
    road[0]='W';
    save(DIR "winter/roads1.bin",road,32);
    save(DIR "winter/roads2.bin",road,32); /* undeclared, must be ignored */
    save(DIR "winter/roads4.bin",road,33);

    Map m;
    assert(map_probe(&m,MAP));
    for(unsigned mask=0;mask<=7;mask++){
        map_set_winter_mask(mask);
        assert(marker(&m,"roads1.bin")==((mask&CAR) ? 'W' : 'S'));
        assert(marker(&m,"roads2.bin")=='S');
        assert(marker(&m,"roads4.bin")==((mask&BIKE) ? 'W' : 'S'));
    }
    assert(!remove(DIR "winter/roads1.bin"));
    save(DIR "winter/roads4.bin",road,32);
    assert(marker(&m,"roads1.bin")==-1 && marker(&m,"roads4.bin")==-1);
    map_set_winter_mask(0);
    assert(marker(&m,"roads1.bin")=='S' && marker(&m,"roads4.bin")=='S');
    save(DIR "seasons.bin",meta,sizeof(meta)-1);
    assert(!map_probe(&m,MAP));
    assert(!remove(DIR "seasons.bin"));
    map_set_winter_mask(7);
    assert(map_probe(&m,MAP) && marker(&m,"roads4.bin")=='S');
    strcpy(m.shared,"m5");
    char path[MAP_PATH];
    assert(map_path(&m,"seasons.bin",path) && !strcmp(path,"links/m5/seasons.bin"));
    assert(map_path(&m,"winter/roads4.bin",path) && !strcmp(path,"links/m5/winter/roads4.bin"));
    change_season();
    puts("Seasonal files: mixed modes, common roads, commit, rollback, caches and missing data OK");
    return 0;
}
