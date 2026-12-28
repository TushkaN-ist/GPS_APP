/* Run from a regional map directory. Pass --all for a full read of every real tile.
   Example for inspection: test_region_tiles.exe 55.752 37.619 2 > view.ppm */
#include "map.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static uint8_t tile[256*256];

static void sample(Map *m, double lat, double lon, int level)
{
    const int w=480, h=272;
    uint8_t image[272][480][3]={0};
    assert(level>=0 && level<=REGION_MAX_ZOOM);
    int left=(int)floor((REGION_HALF_W+(lon-m->lon)*m->m_per_lon)/(1<<level))-w/2;
    int top=(int)floor((REGION_HALF_H+(m->lat-lat)*111320)/(1<<level))-h/2;
    for (int j=top>>8;j<=(top+h-1)>>8;++j)
        for (int i=left>>8;i<=(left+w-1)>>8;++i) {
            if (!map_tile(m,level,i,j,tile)) continue;
            for (int y=0;y<256;++y)
                for (int x=0;x<256;++x) {
                    int u=i*256-left+x,v=j*256-top+y;
                    if ((unsigned)u<(unsigned)w && (unsigned)v<(unsigned)h) {
                        uint32_t color=m->palette[tile[y*256+x]];
                        memcpy(image[v][u],&color,3);
                    }
                }
        }
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    printf("P6\n%d %d\n255\n",w,h);
    fwrite(image,sizeof image,1,stdout);
}

int main(int argc,char **argv)
{
    Map m={0};
    assert(map_open(&m,"map.bin") && m.regional);
    if (argc==4) {
        sample(&m,atof(argv[1]),atof(argv[2]),atoi(argv[3]));
        map_close(&m);
        return 0;
    }
    int full=argc>1 && !strcmp(argv[1],"--all");
    int count=0;
    for(int z=0;z<=REGION_MAX_ZOOM;++z) {
        int nx=((2*REGION_HALF_W-1)>>(8+z))+1,ny=((2*REGION_HALF_H-1)>>(8+z))+1;
        assert(!map_tile(&m,z,nx,0,tile));
        assert(!map_tile(&m,z,0,ny,tile));
        assert(!map_tile(&m,z,-1,0,tile));
        assert(map_tile(&m,z,nx-1,ny-1,tile));
        int step=full?1:1+nx*ny/1234;
        for(int i=0;i<nx*ny;i+=step) {
            assert(map_tile(&m,z,i%nx,i/nx,tile));
            ++count;
            if(full) for(int j=0;j<256*256;++j)
                assert(m.palette[tile[j]]>>24==255);
        }
    }
    assert(!map_tile(&m,REGION_MAX_ZOOM+1,0,0,tile));
    assert(!map_tile(&m,-1,0,0,tile));
    map_close(&m);
    assert(!map_tile(&m,0,0,0,tile));
    printf("Read %d tiles across %d levels.\n",count,REGION_MAX_ZOOM+1);
    return 0;
}
