#include "view.h"
#include "ui.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static Map map;
static uint32_t frame[STRIDE * HEIGHT];

/* R encodes the column, G the row. Each 256 px tile has a distinct
   offset and sharp stripes, so a misplaced tile or a seam is visible. */
static int channel(int code)
{
    return 10 + (code & 1)*80 + (code >> 1)*14;
}

int map_tile(Map *m, int level, int x, int y, uint8_t *pixels)
{
    assert(m == &map && level >= 0 && level <= MAX_ZOOM);
    assert(x >= 0 && x*TILE_SIZE < (HALF_W*2 >> level));
    assert(y >= 0 && y*TILE_SIZE < (HALF_H*2 >> level));
    for (int j = 0; j < TILE_SIZE; ++j)
        for (int i = 0; i < TILE_SIZE; ++i)
            pixels[j*TILE_SIZE+i] = (x%8)*2 + (i/16)%2 +
                                   16*((y%8)*2 + (j/16)%2);
    return 1;
}

/* Independent bilinear reference. The two axes are separable. */
static double expected(double coord)
{
    int i = (int)floor(coord);
    double t = coord - i;
    return (1-t)*channel((i/256%8)*2 + i/16%2) +
           t*channel(((i+1)/256%8)*2 + (i+1)/16%2);
}

static void check(Point center, int level, float bearing, int anchor)
{
    const uint32_t untouched = 0x12345678, outside = 0xffe1ded4;
    int scale = 1 << level, w = 2*HALF_W/scale, h = 2*HALF_H/scale;
    double angle = bearing * acos(-1.0)/180, c = cos(angle), s = sin(angle);
    MapView v = view_make(center,level,bearing,anchor);
    Point origin = view_project(&v,center);
    assert(origin.x == WIDTH/2 && origin.y == anchor);
    Point ahead = {center.x+40*scale,center.y-24*scale};
    Point projected = view_project(&v,ahead);
    assert(fabs(projected.x-origin.x - (40*c-24*s)) <= 1);
    assert(fabs(projected.y-origin.y - (-40*s-24*c)) <= 1);

    for (int i = 0; i < STRIDE*HEIGHT; ++i) frame[i] = untouched;
    assert(view_draw(&v,&map,frame));
    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < STRIDE; ++x) {
            uint32_t color = frame[y*STRIDE+x];
            if (x >= WIDTH || y < 32 || y >= 244) {
                assert(color == untouched);
                continue;
            }
            assert(color != untouched);
            double u = (center.x+HALF_W)/(double)scale + c*(x-WIDTH/2) - s*(y-anchor);
            double t = (center.y+HALF_H)/(double)scale + s*(x-WIDTH/2) + c*(y-anchor);
            /* Q14 rotation has up to 0.012 pixel error at the corners. */
            if (u < -0.02 || u > w+0.02 || t < -0.02 || t > h+0.02) {
                assert(color == outside);
            } else if (u >= 1 && u < w-1 && t >= 1 && t < h-1) {
                /* Allow fixed-point rounding across high-contrast edges. */
                assert(fabs((color & 255) - expected(u)) < 5);
                assert(fabs(((color >> 8) & 255) - expected(t)) < 5);
            }
        }
    }
}

int main(void)
{
    for (int i = 0; i < 256; ++i)
        map.palette[i] = 0xff390000u | (channel(i/16) << 8) | channel(i%16);
    /* The anchor falls exactly on the intersection of four tiles. */
    const float angles[] = {0, 30, 45, 90, 135, 180, 236, 270, 359.5f};
    for (unsigned i = 0; i < sizeof(angles)/sizeof(*angles); ++i)
        check((Point){0,0},0,angles[i],166);
    for (int z = 0; z <= MAX_ZOOM; ++z)
        check((Point){256,-384},z,63,138);
    check((Point){-HALF_W+5,-HALF_H+20},0,312,166);
    check((Point){HALF_W-8,HALF_H-16},1,24,166);
    check((Point){159,-257},4,117,166);
    /* The demo can move less than a metre between frames. */
    MapView demo = view_make((Point){0,0},0,90,FOLLOW_Y);
    demo.center_x = -0.5f;
    assert(view_draw(&demo,&map,frame));
    int red = frame[FOLLOW_Y*STRIDE+CX] & 255;
    assert(fabs(red - expected(HALF_W-0.5)) < 2);
    /* North-up overview uses the original, unfiltered map pixels. */
    MapView overview = view_north_up((Point){3,5},3);
    assert(view_draw(&overview,&map,frame));
    assert((frame[CY*STRIDE+CX] & 255) == expected(HALF_W/8));
    assert(((frame[CY*STRIDE+CX] >> 8) & 255) == expected(HALF_H/8));
    puts("Map view tests passed.");
    return 0;
}
