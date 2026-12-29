/* A synthetic, all-background VTA2 atlas exercises the real TRK1 cache and
   tile loader without requiring downloaded maps or the route planner. */
#include "region_tiles.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

enum { GOOD, MISSING, WRONG_GRID, BAD_INDEX, BAD_SEGMENT, TRUNCATED };
static int fixture;
static uint8_t pixels[256*256+2];
#define PIXEL(x,y) pixels[1+(y)*256+(x)]

static void put(FILE *f,const void *bytes,size_t n)
{
    assert(fwrite(bytes,1,n,f)==n);
}

static void atlas(FILE *f)
{
    uint32_t header[260]={WIDE_HALF,WIDE_HALF,12,0};
    for (int z=13;z>=2;--z) {
        unsigned groups=((2*WIDE_HALF-1)>>(z+10))+1;
        header[3]+=16*groups*groups;
    }
    VectorStyle style={.first_raster=5,.max_raw=65537,.max_packed=65537};
    for (unsigned i=0;i<5;i++) style.blend[0][14][i]=10+i;
    put(f,"VTA2",4);
    put(f,header,sizeof(header));
    put(f,&style,sizeof(style));
    uint32_t pages=(header[3]+1023)/1024;
    uint32_t offset=2336+4*(pages+1);
    uint8_t compressed[128],empty[4100]={0};
    uLongf length=sizeof(compressed);
    assert(compress(compressed,&length,empty,sizeof(empty))==Z_OK);
    for (unsigned i=0;i<=pages;++i) {
        put(f,&offset,4);
        offset+=(uint32_t)length;
    }
    for (unsigned i=0;i<pages;++i) put(f,compressed,length);
}

MapStream *map_file(const Map *m,const char *name)
{
    if (!strcmp(name,"tiles.lbl")) return NULL;
    if (fixture==MISSING && !strcmp(name,"tiles.trk")) return NULL;
    FILE *f=tmpfile();
    assert(f);
    if (!strcmp(name,"tiles.bin")) atlas(f);
    else {
        assert(!strcmp(name,"tiles.trk"));
        uint32_t count=1;
        double geo[]={m->lat+(fixture==WRONG_GRID),m->lon,m->m_per_lon};
        uint16_t lines[]={
            12, 32, 1036, 32,            /* yard */
            12, 52, 1036, 52+(1<<12),   /* tunnel */
            12, 72, 1036, 72+(2<<12),   /* tram */
            12, 92, 1036, 92+(3<<12),   /* main line */
            268,12, 268, 1036+(3<<12)   /* exactly on a tile edge */
        };
        if (fixture==BAD_SEGMENT) lines[3]=0xffff;
        uint8_t compressed[128];
        uLongf length=sizeof(compressed);
        assert(compress(compressed,&length,(const Bytef*)lines,sizeof(lines))==Z_OK);
        if (fixture==TRUNCATED) length--;
        uint32_t index[]={0,48,UINT32_MAX,48+(uint32_t)length+(fixture==BAD_INDEX)};
        put(f,"TRK1",4);
        put(f,&count,4);
        put(f,geo,sizeof(geo));
        put(f,index,sizeof(index));
        put(f,compressed,length);
    }
    rewind(f);
    return mapio_wrap(f);
}

int main(void)
{
    Map m={.regional=2,.generation=1,.lat=54.4,.lon=43.5,.m_per_lon=64802};
    pixels[0]=pixels[sizeof(pixels)-1]=0x71;
    assert(region_tiles_open(&m));
    assert(region_tile(&m,0,0,0,pixels+1));
    assert(PIXEL(25,20)==12 && PIXEL(32,40)==13 && !PIXEL(36,40) && PIXEL(25,60)==13);
    assert(PIXEL(32,80)==14 && PIXEL(40,80)==15 && PIXEL(40,79)==14 && PIXEL(40,81)==14);
    assert(PIXEL(255,60)==14);
    assert(region_tile(&m,0,1,0,pixels+1));
    assert(PIXEL(1,44)==14 && PIXEL(24,80)==15);
    assert(region_tile(&m,2,0,0,pixels+1));
    assert(PIXEL(10,20)==14 && !PIXEL(10,5));
    assert(region_tile(&m,0,4,0,pixels+1) && !PIXEL(40,80));
    for (fixture=MISSING;fixture<=TRUNCATED;fixture++) {
        region_tiles_release(&m);
        assert(region_tiles_reopen(&m));
        assert(region_tile(&m,0,0,0,pixels+1));
        for (int i=1;i<=65536;++i) assert(!pixels[i]);
    }
    region_tiles_close(&m);
    assert(pixels[0]==0x71 && pixels[sizeof(pixels)-1]==0x71);
    puts("Rail drawing, clipping, reopen and optional layer tests passed.");
    return 0;
}
