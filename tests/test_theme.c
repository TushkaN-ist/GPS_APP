#include "theme.h"
#include "view.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* First sixteen entries from src/maps/native/region_tiles.cpp in PSP ABGR order. */
static const uint32_t daylight[256]={
    0xffe9eff2u, 0xffe6e4e6u, 0xffc1dfbau, 0xffebd497u,
    0xffc9d1d7u, 0xffebd497u, 0xffebd497u, 0xff9fb3c5u,
    0xffffffffu, 0xffffffffu, 0xfff5fdffu, 0xff91dcffu,
    0xff76caffu, 0xffc2c9cdu, 0xff706152u, 0xfffafeffu
};
static Map map;
static unsigned reads;
static uint32_t frame[STRIDE*HEIGHT], original[STRIDE*HEIGHT];

/* Vertical stripes exercise all base colours on a single row. Count the
   calls so a correct-looking image cannot mask unnecessary tile reads. */
int map_tile(Map *m,int level,int x,int y,uint8_t *pixels)
{
    assert(m==&map && level==0);
    assert(x>=0 && x*TILE_SIZE<2*map_half_w(m));
    assert(y>=0 && y*TILE_SIZE<2*map_half_h(m));
    ++reads;
    for (int i=0;i<TILE_SIZE*TILE_SIZE;++i) pixels[i]=(i%TILE_SIZE)/16;
    return 1;
}

static int brightness(uint32_t color)
{
    return 299*(color&255)+587*((color>>8)&255)+114*((color>>16)&255);
}

static void check_update(int mode,int sun_down,int expected)
{
    int was=theme_is_night();
    assert(theme_update(mode,sun_down)==(expected!=was));
    assert(theme_is_night()==expected);
    assert(!theme_update(mode,sun_down));
}

static void test_overrides(void)
{
    check_update(THEME_AUTO,-1,0); /* No reliable clock yet. */
    check_update(THEME_AUTO,1,1);
    check_update(THEME_AUTO,-1,1);
    check_update(THEME_DAY,-1,0);
    check_update(THEME_AUTO,-1,1);
    check_update(THEME_AUTO,0,0);
    check_update(THEME_NIGHT,-1,1);
    check_update(THEME_AUTO,-1,0);
}

static void test_location(void)
{
    Nav n={0};
    GeoPoint preview={55.75,37.61};
    assert(theme_location(&n,NULL).source==SUN_NONE);
    ThemeLocation here=theme_location(&n,&preview);
    assert(here.source==SUN_MAP && here.point.lon==preview.lon);

    Map atlas={.lat=55,.lon=44,.m_per_lon=64000};
    Map area={.lat=60,.lon=33,.m_per_lon=55000};
    n.map=&atlas;
    n.detail=&area;
    n.from=(Point){320000,111320};
    n.center=n.to=(Point){-400000,-50000};
    here=theme_location(&n,NULL);
    assert(here.source==SUN_START && here.point.lat==54 && here.point.lon==49);
    n.playing=1;
    n.position=(Point){-64000,0};
    here=theme_location(&n,&preview);
    assert(here.source==SUN_DEMO && here.point.lat==55 && here.point.lon==43);
    n.playing=0;
    n.arrived=1;
    n.travelled=72000;
    assert(theme_location(&n,NULL).source==SUN_DEMO);

    n.gps_locked=1;
    n.gps=GPS_OK;
    n.fix=(GpsFix){.lat=53.51,.lon=49.27};
    here=theme_location(&n,&preview);
    assert(here.source==SUN_GPS && here.point.lat==n.fix.lat);
    n.receiver.data.fix=(GpsFix){.lat=60,.lon=90};
    n.gps_suspect=1;
    here=theme_location(&n,NULL);
    assert(here.source==SUN_LAST_GPS && here.point.lon==n.fix.lon);
    n.gps_suspect=0;
    n.gps=SEARCHING;
    assert(theme_location(&n,NULL).source==SUN_LAST_GPS);
}

static void test_view(MapView v,int striped)
{
    check_update(THEME_AUTO,0,0);
    assert(!memcmp(theme_palette(&map),daylight,sizeof(daylight)));
    assert(view_draw(&v,&map,frame));
    assert(reads>0);
    unsigned loaded=reads;
    memcpy(original,frame,sizeof(frame));

    check_update(THEME_AUTO,1,1);
    const uint32_t *night=theme_palette(&map);
    assert(brightness(night[0])*2<brightness(daylight[0]));
    assert(brightness(night[14])>brightness(night[0])); /* Text above land. */
    assert(!memcmp(map.palette,daylight,sizeof(daylight)));
    assert(view_draw(&v,&map,frame));
    assert(reads==loaded);
    assert(frame[CY*STRIDE+CX]==night[0]);
    if (striped) {
        for (int i=0;i<16;++i) {
            int at=CY*STRIDE+CX-128+i*16;
            int index=(8+i)%16;
            assert(original[at]==daylight[index] && frame[at]==night[index]);
        }
    }

    check_update(THEME_DAY,-1,0);
    assert(view_draw(&v,&map,frame));
    assert(reads==loaded);
    assert(!memcmp(frame,original,sizeof(frame)));
    assert(!memcmp(theme_palette(&map),daylight,sizeof(daylight)));
    assert(!memcmp(map.palette,daylight,sizeof(daylight)));
}

static void test_city_edge(void)
{
    /* GPS1 omits duplicate entries, moving label ink from slot 14 to 11. */
    map.regional=map.vector_tiles=0;
    static const int city[]={0,1,2,3,4,7,8,10,11,12,13,14,15};
    for (unsigned i=0;i<sizeof(city)/sizeof(*city);++i)
        map.palette[i]=daylight[city[i]];
    ++map.generation;
    MapView v=view_north_up((Point){-HALF_W+8,0},0);
    assert(view_draw(&v,&map,frame));
    uint32_t outside=frame[CY*STRIDE];
    assert(outside==theme_outside());
    unsigned loaded=reads;
    check_update(THEME_NIGHT,-1,1);
    assert(view_draw(&v,&map,frame));
    uint32_t dark=frame[CY*STRIDE];
    assert(dark==theme_outside() && brightness(dark)*2<brightness(outside));
    assert(brightness(frame[CY*STRIDE+CX+11*16])>brightness(frame[CY*STRIDE+CX]));
    check_update(THEME_DAY,-1,0);
    assert(view_draw(&v,&map,frame));
    assert(frame[CY*STRIDE]==outside && reads==loaded);
    assert(frame[CY*STRIDE+CX+11*16]==daylight[14]);

    /* A custom city palette can even use slot zero for text. That must
       not turn the entire area outside the map bright at night. */
    map.palette[0]=daylight[14];
    map.palette[11]=daylight[0];
    ++map.generation;
    check_update(THEME_NIGHT,-1,1);
    assert(view_draw(&v,&map,frame));
    assert(frame[CY*STRIDE]==dark && brightness(frame[CY*STRIDE+CX])>brightness(dark));
    check_update(THEME_DAY,-1,0);
    assert(view_draw(&v,&map,frame));
    assert(frame[CY*STRIDE]==outside && frame[CY*STRIDE+CX]==daylight[14]);
}

int main(void)
{
    test_overrides();
    test_location();
    memcpy(map.palette,daylight,sizeof(daylight));
    map.generation=1;
    map.regional=2;
    map.vector_tiles=1;
    test_view(view_north_up((Point){8,0},0),1);
    test_view(view_make((Point){8,0},0,37,CY),0); /* Bilinear sampler. */
    test_city_edge();
    puts("Theme tests passed.");
    return 0;
}
