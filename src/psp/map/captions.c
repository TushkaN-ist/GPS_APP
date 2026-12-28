#include "captions.h"
#include "street_names.h"
#include "ui_font.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Cache glyph coverage, independent of both map palette and camera angle.
   Only the visible names need masks. No pointer into a sector survives. */
enum { Q=14, ONE=1<<Q, SLOTS=12 };
typedef struct {
    unsigned used, last_frame;
    VectorCaption label;
    uint8_t ids[CAPTION_GLYPHS];
    uint8_t mask[CAPTION_HEIGHT*CAPTION_STRIDE];
    int width, flip, previous_sine;
} Name;

static Name names[SLOTS];
static unsigned tick, serial;
static uint32_t ink[256];

/* Reverse the compact alphabet shared by VTA, LBL and src/tools/Art.cs.
   The exporter only stores code points that fit in one or two UTF-8 bytes. */
static void decode(char *dst,const uint8_t *ids,int count)
{
    static const unsigned special[]={1025,1105,169,176};
    for (int i=0;i<count;++i) {
        int id=ids[i];
        if (id<95) *dst++=(char)(32+id);
        else {
            unsigned c=id<159 ? 1040u+id-95 : special[id-159];
            *dst++=(char)(0xc0|(c>>6));
            *dst++=(char)(0x80|(c&63));
        }
    }
    *dst=0;
}

static int measure(const char *text,int size)
{
    const unsigned char *p=(const unsigned char *)text;
    int width=0;
    while (*p) width+=ui_glyph(&p,size,NULL)[4];
    return width;
}

/* Preserve the exporter's collision rectangle, including across tile edges.
   Prefer a smaller font to heavy compression. The inverse sampler can fit
   the last quarter of the width without resampling the glyphs twice. */
static int localized_mask(const Map *map,Name *name)
{
    const VectorCaption *l=&name->label;
    char source[CAPTION_GLYPHS*2+1],text[CAPTION_GLYPHS*4+1];
    decode(source,name->ids,l->count);
    street_map_name(map,source,text,sizeof(text));
    if (!text[0] || !strcmp(source,text)) {
        vector_caption_mask(l,name->ids,name->mask);
        return l->width;
    }

    int size=l->size, width=measure(text,size);
    while (size && (width>CAPTION_GLYPHS || width*4>l->width*5))
        width=measure(text,--size);
    int limit=l->width*4/3;
    if (limit>CAPTION_GLYPHS) limit=CAPTION_GLYPHS;
    if (width>limit) {
        const unsigned char *p=(const unsigned char *)text;
        size_t keep=0;
        int left=limit-measure("…",size);
        while (*p) {
            left-=ui_glyph(&p,size,NULL)[4];
            if (left<0 || p>(const unsigned char *)text+sizeof(text)-sizeof("…")) break;
            keep=p-(const unsigned char *)text;
        }
        strcpy(text+keep,"…");
    }

    int pen=10;
    const unsigned char *p=(const unsigned char *)text;
    memset(name->mask,0,sizeof(name->mask));
    while (*p) {
        const uint8_t *bitmap;
        const uint8_t *g=ui_glyph(&p,size,&bitmap);
        uint32_t offset;
        memcpy(&offset,g,4);
        const uint8_t *alpha=bitmap+offset;
        int x=pen+(int8_t)g[7],y=18+(int8_t)g[8];
        for (int j=0;j<g[6];++j) for (int k=0;k<g[5];++k) {
            if ((unsigned)(x+k-1)<CAPTION_STRIDE-2 && (unsigned)(y+j-1)<CAPTION_HEIGHT-2) {
                uint8_t *a=name->mask+(y+j)*CAPTION_STRIDE+x+k;
                if (*a<*alpha) *a=*alpha;
            }
            ++alpha;
        }
        pen+=g[4];
    }
    /* Match vector_caption_mask's halo in place. Only weak pixels change,
       so writes cannot introduce a strong neighbour for the next pixel. */
    for (int y=1;y<CAPTION_HEIGHT-1;++y) {
        uint8_t *row=name->mask+y*CAPTION_STRIDE;
        for (int x=1;x<pen+4 && x<CAPTION_STRIDE-1;++x) {
            uint8_t *a=row+x;
            if (*a<36)
                *a=a[-1]>48 || a[1]>48 || a[-CAPTION_STRIDE]>48 || a[CAPTION_STRIDE]>48;
        }
    }
    return pen-10;
}

static const Name *lookup(const Map *map,const VectorCaption *l, const uint8_t *ids, int *co, int *si)
{
    Name *entry=&names[0];
    int flip=*co<0 || (!*co && *si>0);
    for (int i=0;i<SLOTS;i++) {
        Name *p=&names[i];
        if (p->used && p->label.size==l->size && p->label.count==l->count && p->label.width==l->width &&
            p->label.cosine==l->cosine && p->label.sine==l->sine &&
            !memcmp(p->ids,ids,l->count)) {
            /* Hold the previous reading direction within two degrees of
               vertical. A real half-turn also reverses the sine. */
            if (serial-p->last_frame<=1 && abs(*co)<572 && abs(*si-p->previous_sine)<1024)
                flip=p->flip;
            entry=p;
            goto ready;
        }
        if (p->used<entry->used) entry=p;
    }
    entry->label=*l;
    memcpy(entry->ids,ids,l->count);
    entry->width=localized_mask(map,entry);
ready:
    entry->used=++tick;
    entry->last_frame=serial;
    entry->flip=flip;
    entry->previous_sine=*si;
    if (flip) { *co=-*co; *si=-*si; }
    return entry;
}

static void shades(const uint32_t *palette)
{
    uint32_t halo=palette[15],text=palette[14];
    if (ink[1]==halo && ink[255]==text) return;
    for (unsigned a=1;a<256;a++) {
        uint32_t color=0xff000000u;
        for (int bit=0;bit<=16;bit+=8) {
            unsigned h=(halo>>bit)&255, t=(text>>bit)&255;
            color|=((h*(255-a)+t*a+127)/255)<<bit;
        }
        ink[a]=color;
    }
    ink[1]=halo;
}

/* Compose the road baseline with the camera's inverse rotation. Reversing
   both axes around the same centre rotates the name without mirroring it.
   Draw at screen resolution, so the map sampler never resamples the font. */
static void paint(const MapView *v,const Map *map,const VectorCaption *l,const uint8_t *ids,
                  float dx,float dy,uint32_t *frame)
{
    float cx=CX+dx*v->cosine+dy*v->sine;
    float cy=v->anchor_y+dy*v->cosine-dx*v->sine;
    int co=(int)roundf(l->cosine*v->cosine+l->sine*v->sine);
    int si=(int)roundf(l->sine*v->cosine-l->cosine*v->sine);
    int rx=((abs(co)*l->width+abs(si)*24)>>15)+4;
    int ry=((abs(si)*l->width+abs(co)*24)>>15)+4;
    int x0=(int)cx-rx,x1=(int)cx+rx+1,y0=(int)cy-ry,y1=(int)cy+ry+1;
    if (x0<0) x0=0;
    if (x1>WIDTH) x1=WIDTH;
    if (y0<TOP) y0=TOP;
    if (y1>FOOTER) y1=FOOTER;
    if (x0>=x1 || y0>=y1 || !l->width) return;
    const Name *name=lookup(map,l,ids,&co,&si);
    int du=co,dv=si;
    if (name->width>l->width) {
        du=du*name->width/l->width;
        dv=dv*name->width/l->width;
    }
    int start=(19+name->width)*(ONE/2)+(int)roundf((x0-cx)*du+(y0-cy)*dv);
    int base=25*(ONE/2)+(int)roundf((y0-cy)*co-(x0-cx)*si);
    for (int y=y0;y<y1;++y,start+=dv,base+=co) {
        uint32_t *row=frame+y*STRIDE;
        int u=start,t=base;
        for (int x=x0;x<x1;++x,u+=du,t-=si) {
            int a=u>>Q,b=t>>Q;
            if ((unsigned)b>=CAPTION_HEIGHT-1 || (unsigned)a>=CAPTION_STRIDE-1) continue;
            const uint8_t *p=name->mask+b*CAPTION_STRIDE+a;
            /* Sample at glyph pixel centres. Skip empty neighbourhoods before
               interpolating to keep the cost proportional to visible ink. */
            unsigned tl=p[0],tr=p[1],bl=p[CAPTION_STRIDE],br=p[CAPTION_STRIDE+1];
            if (!(tl|tr|bl|br)) continue;
            unsigned fx=(u>>(Q-8))&255,fy=(t>>(Q-8))&255;
            unsigned top=tl*(256-fx)+tr*fx,btm=bl*(256-fx)+br*fx;
            unsigned coverage=(top*(256-fy)+btm*fy+32768)>>16;
            if (coverage) row[x]=ink[coverage];
        }
    }
}

void captions_draw(const MapView *v,const Map *map,const CaptionTile *tiles,
                   int count,const uint32_t *palette,uint32_t *frame)
{
    ++serial;
    if (!count) return;
    static unsigned generation,language;
    unsigned version=street_language_version();
    if (generation!=map->generation || language!=version) {
        generation=map->generation;
        language=version;
        for (int i=0;i<SLOTS;i++) names[i].used=0;
    }
    shades(palette);
    float scale=1<<v->level;
    float center_x=(v->center_x+map_half_w(map))/scale+.5f;
    float center_y=(v->center_y+map_half_h(map))/scale+.5f;
    /* The exporter duplicates a label in every tile it crosses. Draw it
       once, even if its centre lies beyond the current viewport. */
    Point seen[96];
    int used=0;
    for (int i=0;i<count;++i) {
        const CaptionTile *tile=&tiles[i];
        const uint8_t *it=tile->labels->bytes,*end=it+tile->labels->length;
        while (it<end) {
            const VectorCaption *l=(const VectorCaption *)it;
            const uint8_t *ids=it+sizeof(*l);
            it=ids+((l->count+1)&~1);
            int x=tile->x+l->x,y=tile->y+l->y;
            int k=0;
            while (k<used && (seen[k].x!=x || seen[k].y!=y)) ++k;
            if (k<used) continue;
            if (used<(int)(sizeof(seen)/sizeof(seen[0]))) seen[used++]=(Point){x,y};
            paint(v,map,l,ids,x-center_x,y-center_y,frame);
        }
    }
}
