/* Test proposed demo points with exactly the PSP reader and routing limits.
   Run in the staging map directory, with integer coordinates on stdin. */
#include "route.h"
#include "address.h"
#include <string.h>

static unsigned length(const Map *m, Point a, Point b, unsigned mode)
{
    int from = region_nearest(m,a,mode,0,SNAP_METRES);
    int to = region_nearest(m,b,mode,1,SNAP_METRES);
    if (from<0 || to<0 || from==to) return 0;
    Route route = {0};
    int found = region_find_path(m,from,to,mode,NULL,NULL,0,&route);
    unsigned dm = found==1 && route.count>1 ? route.dm : 0;
    route_free(&route);
    return dm;
}

static int check_addresses(Map *m)
{
    Addresses a={0};
    if (!map_probe(m,"map.bin") || !addresses_open(&a,m,"addresses.bin")) return 1;
    int ok=1;
    for (uint32_t i=0;ok && i<a.street_count;i++) ok=address_load(&a,i);
    addresses_close(&a);
    return !ok;
}

static int check_map(Map *m)
{
    static uint8_t pixels[TILE_SIZE*TILE_SIZE];
    if (!map_open(m,"map.bin")) return 1;
    int ok=m->vector_tiles && length(m,m->demo[0],m->demo[1],CAR);
    for (int i=0;ok && i<2;i++) {
        for (int z=0;ok && z<=map_max_zoom(m);z++) {
            int x=(m->demo[i].x+map_half_w(m))/(TILE_SIZE<<z);
            int y=(m->demo[i].y+map_half_h(m))/(TILE_SIZE<<z);
            ok=map_tile(m,z,x,y,pixels);
        }
    }
    map_close(m);
    /* Validate every declared winter override with the real PSP reader.
       A sample trip selected on the summer network need not exist in winter. */
    map_set_winter_mask(CAR|FOOT|BIKE);
    if (!map_probe(m,"map.bin") || !region_open_roads(m)) ok=0;
    region_close_roads(m);
    return !ok;
}

int main(int argc,char **argv)
{
    Map m = {.regional=2};
    if (argc==2 && !strcmp(argv[1],"--addresses")) return check_addresses(&m);
    if (argc==2 && !strcmp(argv[1],"--map")) return check_map(&m);
    if (!region_open_roads(&m)) return 1;
    Point a,b;
    unsigned index=0, best=0;
    while (scanf("%d%d%d%d",&a.x,&a.y,&b.x,&b.y)==4) {
        ++index;
        unsigned car=length(&m,a,b,CAR);
        if (!car) continue;
        unsigned foot=length(&m,a,b,FOOT), bike=length(&m,a,b,BIKE);
        unsigned score = 1 + !!foot + !!bike;
        if (score>best) {
            printf("%u %u %u %u\n",index,car,foot,bike);
            best=score;
            if (best==3) break;
        }
    }
    region_close_roads(&m);
    return 0;
}
