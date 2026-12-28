#include "theme.h"
#include "draw.h"

#include <string.h>

/* All map views share the display preference. Route, GPS and cached tile
   indices are independent of time and never change during a theme switch. */
static int night;

ThemeLocation theme_location(const Nav *n,const GeoPoint *preview)
{
    /* Only navigation's accepted fix is stable across a frozen receiver
       or a rejected jump. Never follow the cursor or the raw GPS report. */
    if (n->gps_locked) {
        int live=n->gps==GPS_OK && !n->gps_suspect;
        return (ThemeLocation){live ? SUN_GPS : SUN_LAST_GPS,{n->fix.lat,n->fix.lon}};
    }
    if (n->map && nav_has_position(n))
        return (ThemeLocation){SUN_DEMO,map_coordinates(n->map,n->position)};
    if (preview) return (ThemeLocation){SUN_MAP,*preview};
    if (n->map) return (ThemeLocation){SUN_START,map_coordinates(n->map,n->from)};
    return (ThemeLocation){0};
}

int theme_update(int mode,int solar_night)
{
    static int last_auto;
    if (solar_night==0 || solar_night==1) last_auto=solar_night;
    int next=mode==THEME_NIGHT || (mode==THEME_AUTO && last_auto);
    int changed=next!=night;
    night=next;
    return changed;
}

int theme_is_night(void)
{
    return night;
}

/* Colour keys are shared by src/maps/csharp/Tiles.cs and src/maps/native/region_tiles.cpp.
   Look up actual colours because GPS1 and the regional formats allocate
   different palette indices, including for label halos and thin roads. */
typedef struct { uint32_t day, dark; } Swatch;
static const Swatch base[]={
    {COLOR(f2efe9),COLOR(152233)}, /* ground */
    {COLOR(e6e4e6),COLOR(222d42)}, /* industrial */
    {COLOR(badfc1),COLOR(193d38)}, /* parks */
    {COLOR(97d4eb),COLOR(103f62)}, /* water */
    {COLOR(d7d1c9),COLOR(2b3c53)}, /* buildings */
    {COLOR(c5b39f),COLOR(75685b)}, /* paths */
    {COLOR(ffffff),COLOR(50647e)}, /* service and local roads */
    {COLOR(fffdf5),COLOR(70859d)},
    {COLOR(ffdc91),COLOR(a88c68)},
    {COLOR(ffca76),COLOR(d4a15e)}, /* motorways */
    {COLOR(cdc9c2),COLOR(0c1625)}, /* road edge */
    {COLOR(526170),COLOR(d5e2ef)}, /* label ink */
    {COLOR(fffefa),COLOR(101b2c)}  /* label halo */
};

uint32_t theme_outside(void)
{
    return night ? base[0].dark : 0xffe1ded4;
}

static uint32_t mix(uint32_t a,uint32_t b,int t,int rounding)
{
    uint32_t out=0xff000000u;
    for (int s=0;s<24;s+=8)
        out|=((((a>>s)&255)*(4-t)+((b>>s)&255)*t+rounding)/4)<<s;
    return out;
}

static void build_palette(const uint32_t *src,uint32_t *dst,int rounding)
{
    /* Reconstruct the three coverage steps using the original compiler's
       rounding. A blended edge should stay between its two new colours. */
    enum { N=sizeof(base)/sizeof(*base) };
    Swatch colors[N+3*N*(N-1)/2];
    memcpy(colors,base,sizeof(base));
    int count=N;
    for (int a=1;a<N;++a) for (int b=0;b<a;++b) {
        for (int t=1;t<4;++t) {
            colors[count++]=(Swatch){mix(base[a].day,base[b].day,t,rounding),
                                      mix(base[a].dark,base[b].dark,t,2)};
        }
    }
    for (int i=0;i<256;++i) {
        int j=0;
        while (j<count && colors[j].day!=src[i]) ++j;
        if (j<count) dst[i]=colors[j].dark;
        else {
            /* Unused slots or custom artwork: keep a muted blue-grey tone. */
            unsigned c=src[i];
            unsigned y=(3*(c&255)+6*((c>>8)&255)+((c>>16)&255))/10;
            unsigned v=(255-y)*3/4;
            dst[i]=COLOR(152233)+v*0x010101u;
        }
    }
}

const uint32_t *theme_palette(const Map *m)
{
    if (!night) return m->palette;
    static uint32_t source[256], dark[256];
    static int cached=-1;
    static unsigned generation;
    int rounding=m->regional ? 2 : 0;
    if (cached!=rounding || !m->generation || generation!=m->generation) {
        if (cached!=rounding || memcmp(source,m->palette,sizeof(source))) {
            memcpy(source,m->palette,sizeof(source));
            build_palette(source,dark,rounding);
            cached=rounding;
        }
        generation=m->generation;
    }
    return dark;
}
