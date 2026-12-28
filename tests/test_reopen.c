#include "address.h"
#include "route.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#else
#include <unistd.h>
#endif

static uint8_t before[TILE_SIZE*TILE_SIZE], after[TILE_SIZE*TILE_SIZE];

static int sample(Map *m, int point, uint8_t *pixels)
{
    Point p=m->demo[point];
    return map_tile(m,0,(map_half_w(m)+p.x)/TILE_SIZE,(map_half_h(m)+p.y)/TILE_SIZE,pixels);
}

static void city(void)
{
    Map m;
    Addresses a;
    assert(map_open(&m,"tests/fixtures/maps/tolyatti/map.bin"));
    assert(addresses_open(&a,&m,"tests/fixtures/maps/tolyatti/addresses.bin"));
    assert(!a.file && sample(&m,0,before));
    Node *nodes=m.nodes;
    map_release_files(&m);
    addresses_release_file(&a);
    assert(!m.file && !sample(&m,0,after));
    assert(addresses_reopen(&a,&m) && address_load(&a,0));
    /* Reject a different edition without modifying the map on disk. */
    ++m.edge_count;
    assert(!map_reopen(&m) && !m.file);
    --m.edge_count;
    assert(map_reopen(&m) && m.nodes==nodes);
    assert(sample(&m,0,after) && !memcmp(before,after,sizeof(before)));
    assert(map_reopen(&m) && sample(&m,1,after));
    addresses_close(&a);
    map_close(&m);
}

static void regional(const char *current, const char *destination)
{
    Map m,preview,detail;
    Addresses a;
    char path[MAP_PATH];
    assert(map_open(&m,current) && map_preview(&preview,destination));
    assert(map_probe(&detail,current) && map_path(&detail,"addresses.bin",path));
    assert(addresses_open(&a,&detail,path) && a.file && a.street_count>2);
    assert(sample(&m,0,before) && address_load(&a,0));
    unsigned generation=m.generation;
    void *tiles=m.tiles, *roads=m.roads;
    Street *index=a.streets;
    Point start=m.demo[0], finish=m.demo[1];
    int from=map_nearest(&m,start,CAR,0,SNAP_METRES);
    int to=map_nearest(&m,finish,CAR,1,SNAP_METRES);
    Route r={0};
    assert(from>=0 && to>=0 && route_find_accessible(&m,from,to,CAR,start,finish,&r)==1);
    for (unsigned i=0;i<6;i++) {
        map_release_files(&m);
        map_release_files(&preview);
        map_release_files(&detail);
        addresses_release_file(&a);
        assert(!sample(&m,0,after) && !sample(&preview,1,after));
        assert(map_nearest(&m,start,CAR,0,SNAP_METRES)<0);
        assert(!address_load(&a,i+1) && a.current==(int)i);
        /* Missing card on first attempt and a mismatched atlas on second. */
        Map missing=detail;
        strcpy(missing.directory,"nonexistent/");
        assert(!addresses_reopen(&a,&missing) && !a.file);
        m.palette[0]^=1;
        assert(!map_reopen(&m) && !sample(&m,0,after));
        m.palette[0]^=1;
        assert(map_reopen(&m) && map_reopen(&detail) && map_reopen(&preview));
        assert(m.tiles==tiles && m.roads==roads && m.generation==generation && !preview.roads);
        assert(addresses_reopen(&a,&detail) && a.file && a.streets==index && a.current==(int)i);
        assert(address_load(&a,i+1));
        assert(sample(&m,0,after) && !memcmp(before,after,sizeof(before)));
        assert(sample(&preview,1,after) && sample(&m,1,after));
        for (unsigned mode=CAR;mode<=BIKE;mode<<=1)
            assert(map_nearest(&m,start,mode,0,SNAP_METRES)>=0);
        Point p=region_node(&m,CAR,r.ids[0]);
        assert(p.x==r.points[0].x && p.y==r.points[0].y);
    }
    route_free(&r);
    addresses_close(&a);
    map_close(&detail);
    map_close(&preview);
    map_release_files(&m);
    map_close(&m);
    printf("Regional suspend/reopen OK (%s)\n",current);
}

int main(void)
{
    Map m={0};
    Addresses a={0};
    assert(map_reopen(&m) && addresses_reopen(&a,NULL));
    city();
    if (map_probe(&m,"tests/fixtures/maps/moscow/map.bin"))
        regional("tests/fixtures/maps/moscow/map.bin","tests/fixtures/maps/moscow/map.bin");
    if (chdir("Vector/GPS_VEC")==0)
        regional("maps/tolyatti/map.bin","maps/moscow/map.bin");
    puts("Map and address stream recovery passed.");
    return 0;
}
