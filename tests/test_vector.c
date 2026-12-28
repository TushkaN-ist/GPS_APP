/* Synthetic sectors isolate projection, clipping and stream validation from
   OSM coverage and make regressions reproducible with just a host compiler. */
#include "vector.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static VectorStyle style;
static uint8_t output[256*256+2], dense[65537];
#define PIXEL(x,y) output[1+256*(y)+(x)]
#define DRAW(data,z,x,y) vector_draw(&style,(const uint8_t*)(data),sizeof(data),z,x,y,output+1)

int main(void)
{
    output[0]=output[sizeof(output)-1]=0x71;
    for (unsigned i=0;i<16;++i)
        for (unsigned j=0;j<16;++j)
            for (unsigned a=0;a<5;++a)
                style.blend[i][j][a]=a>=2?j:i;
    /* A horizontal road must continue on the next child tile. Using the
       wrong major axis swaps rows with columns and leaves only the caps. */
    int16_t road[]={10,2,30,60,430,60, 30,60,430,60};
    assert(DRAW(road,0,0,0));
    assert(PIXEL(80,60)==10 && PIXEL(60,80)==0 && PIXEL(255,60)==10);
    assert(DRAW(road,0,1,0));
    assert(PIXEL(0,60)==10 && PIXEL(165,60)==10 && PIXEL(190,60)==0);
    assert(DRAW(road,1,0,0) && PIXEL(160,30)==10);
    assert(DRAW(road,2,0,0) && PIXEL(80,15)==10);
    int16_t north[]={11,2,70,-24,70,900, 70,-24,70,900};
    assert(DRAW(north,0,0,0) && PIXEL(70,0)==11 && PIXEL(70,254)==11 && !PIXEL(41,70));
    /* Explicit bridge across a courtyard, traversed in both directions. */
    int16_t block[]={4,11,10,10,350,350, 10,10,350,10,350,350,10,350,10,10,
                     50,50,50,90,90,90,90,50,50,50,10,10};
    assert(DRAW(block,0,0,0) && PIXEL(40,70)==4 && PIXEL(75,70)==0 && PIXEL(255,40)==4);
    assert(DRAW(block,0,1,0) && PIXEL(0,40)==4 && PIXEL(94,40)==0);
    assert(DRAW(block,4,0,0) && !PIXEL(10,10));
    int16_t caption[]={128+256,1,125,125,16384,0,10,33};
    assert(DRAW(caption,0,0,0) && memchr(output+1,14,65536));
    assert(DRAW(caption,1,0,0) && !memchr(output+1,14,65536));
    caption[7]=200;
    assert(!DRAW(caption,0,0,0));
    for (unsigned len=1;len<sizeof(road);++len)
        assert(!vector_draw(&style,(const uint8_t*)road,len,0,0,0,output+1));
    road[6]=32767;
    assert(!DRAW(road,0,0,0));
    road[6]=30; road[0]=10+256;
    assert(!DRAW(road,1,0,0));
    dense[0]=255; dense[65536]=123;
    assert(DRAW(dense,3,0,0) && PIXEL(255,255)==123);
    assert(!DRAW(dense,2,0,0));
    assert(output[0]==0x71 && output[sizeof(output)-1]==0x71);
    puts("Vector tests passed.");
    return 0;
}
