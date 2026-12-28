/* Rasterise a single 256 x 256 indexed tile. Drawing happens synchronously
   on cache miss only. The output follows the same palette as the overview. */
#include "vector.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

enum { SIDE=256, GLYPHS=163, STRIDE=CAPTION_STRIDE, HEIGHT=CAPTION_HEIGHT, HIT_LIMIT=16384 };
extern const uint8_t font_data[];
static const uint8_t widths[][8]={
    {1,7,1,4,7,9,11,12},{1,4,1,3,5,6,8,9},{1,3,1,2,3,5,6,7},
    {0,2,0,1,2,3,4,5},{0,2,0,0,1,2,3,4},{0,1,0,0,1,1,2,3}
};
typedef struct { int16_t x,y; } XY;
typedef struct {
    uint8_t kind, flags;
    uint16_t count;
    XY lo,hi;
} Shape;
typedef VectorCaption Label;
_Static_assert(sizeof(Shape)==12 && sizeof(Label)==14 && sizeof(XY)==4,"Bad VTA1 record layout");
typedef struct {
    uint8_t *dst;
    const VectorStyle *style;
    int x,y,shift,z;
} Canvas;
static int min(int a,int b) { return a<b?a:b; }
static int max(int a,int b) { return a>b?a:b; }

/* Non-overlapping horizontal spans with even/odd parity, including holes.
   The same scratch pool is reused for every polygon. In exceptionally
   complex polygons split the scan into bands before writing any pixels. */
typedef struct { uint16_t x,next; } Crossing;
#if defined(_WIN32) && defined(_OPENMP)
#define SCRATCH static _Thread_local
#else
#define SCRATCH static
#endif
SCRATCH Crossing hits[HIT_LIMIT];
SCRATCH uint16_t head[SIDE];

static int polygon(Canvas *c,const XY *p,int n,uint8_t color,int top,int bottom)
{
    if (bottom<=top) return 1;
    memset(head+top,0,(bottom-top)*sizeof(head[0]));
    int used=0, scale=1<<c->shift;
    int ax=p[n-1].x*scale-4*c->x,ay=p[n-1].y*scale-4*c->y;
    for (int i=0;i<n;i++) {
        int bx=p[i].x*scale-4*c->x,by=p[i].y*scale-4*c->y;
        int x=ax,y=ay,u=bx,v=by;
        ax=bx; ay=by;
        if (y==v) continue;
        if (y>v) { int t=x; x=u; u=t; t=y; y=v; v=t; }
        int first=max(top,(y+1)>>2),end=min(bottom,(v+1)>>2);
        if (first>=end) continue;
        if (used+end-first>=HIT_LIMIT) {
            if (bottom-top<2) return 0;
            int mid=(top+bottom)/2;
            return polygon(c,p,n,color,top,mid) && polygon(c,p,n,color,mid,bottom);
        }
        int dx=u-x,dy=v-y;
        int num=x*dy+dx*(4*first+2-y);
        for (int row=first;row<end;row++,num+=4*dx) {
            int at=num<=0 ? 0 : num>=1024*dy ? SIDE : (num+2*dy)/(4*dy);
            uint16_t *link=&head[row];
            while (*link && hits[*link].x<at) link=&hits[*link].next;
            hits[++used]=(Crossing){at,*link};
            *link=used;
        }
    }
    for (int row=top;row<bottom;row++) {
        for (int i=head[row];i && hits[i].next;) {
            int k=hits[i].next;
            int x=hits[i].x, len=hits[k].x-x;
            if (len) memset(c->dst+row*SIDE+x,color,len);
            i=hits[k].next;
        }
    }
    return 1;
}

/* Blend just the two boundary pixels. Interior road pixels are spans. */
static inline void cover(Canvas *c,uint8_t *dst,int color,int amount)
{
    int old=*dst;
    if (amount>=4) *dst=color;
    else if (amount>0) *dst=old<16 ? c->style->blend[old][color][amount] : amount>=2 ? color : old;
}

static void span(Canvas *c,int y,int left,int right,int vertical,int color)
{
    if ((unsigned)y>=SIDE || right<=0 || left>=1024 || left>=right) return;
    left=max(0,left); right=min(1024,right);
    int l=left>>2,r=(right-1)>>2, step=vertical?SIDE:1;
    uint8_t *dst=c->dst+(vertical?y:y*SIDE);
    if (r==l) {
        cover(c,dst+l*step,color,right-left);
        return;
    }
    cover(c,dst+l*step,color,4-(left&3));
    cover(c,dst+r*step,color,right-r*4);
    if (vertical) {
        for (int i=l+1;i<r;i++) dst[i*SIDE]=color;
    } else if (r>l+1) memset(dst+l+1,color,r-l-1);
}

static void stroke(Canvas *c,const XY *p,int n,int w,int color)
{
    int scale=1<<c->shift;
    int ax=0,ay=0,radius=2*w;
    for (int i=0;i<n;i++) {
        int bx=p[i].x*scale-4*c->x,by=p[i].y*scale-4*c->y;
        int x=ax,y=ay,u=bx,v=by;
        ax=bx;ay=by;
        if (max(x,u)<-radius || min(x,u)>1024+radius ||
            max(y,v)<-radius || min(y,v)>1024+radius) continue;
        if (bx>=-radius && by>=-radius && bx<1024+radius && by<1024+radius) {
            for (int j=(by-radius+1)>>2;j<(by+radius+1)>>2;j++) {
                int d=4*j+2-by;
                int a=(int)(sqrtf((float)(radius*radius-d*d))+.5f);
                span(c,j,bx-a,bx+a,0,color);
            }
        }
        if (!i || (x==u && y==v)) continue;
        int vertical=abs(u-x)<abs(v-y);
        if (vertical) { int t=x; x=y; y=t; t=u; u=v; v=t; }
        if (x>u) { int t=x; x=u; u=t; t=y; y=v; v=t; }
        int first=max(0,(x+1)>>2),end=min(SIDE,(u+1)>>2);
        if (first>=end) continue;
        float slope=(float)(v-y)/(u-x);
        int r=(int)(radius*sqrtf(1+slope*slope)+.5f);
        int dy=(int)(slope*65536);
        int a=y*65536+(4*first+2-x)*dy+32768;
        for (int j=first;j<end;j++,a+=4*dy) {
            int t=a>>16;
            span(c,j,t-r,t+r,!vertical,color);
        }
    }
}

/* Reuse the UI font. The PC has already selected collision-free labels
   and measured their baselines. Only the visible part needs rotation. */
SCRATCH uint8_t mask[HEIGHT][STRIDE];

static int valid_caption(const Label *l,const uint8_t *ids)
{
    if (l->size>=4 || l->width>CAPTION_GLYPHS || l->count>CAPTION_GLYPHS ||
        abs(l->cosine)>16384 || abs(l->sine)>16384) return 0;
    for (int i=0;i<l->count;++i) if (ids[i]>=GLYPHS) return 0;
    return 1;
}

int vector_labels_valid(const VectorLabels *labels,int level)
{
    if (!labels || labels->length>sizeof(labels->bytes) || level<0 || level>13) return 0;
    const uint8_t *it=labels->bytes,*end=it+labels->length;
    while (it<end) {
        if ((size_t)(end-it)<sizeof(Label)) return 0;
        const Label *l=(const Label*)it;
        it+=sizeof(*l);
        int n=(l->count+1)&~1;
        if (l->code!=128+level || end-it<n || !valid_caption(l,it) ||
            l->x < -SIDE || l->x > 2*SIDE || l->y < -SIDE || l->y > 2*SIDE) return 0;
        it+=n;
    }
    return 1;
}

static void glyphs(const Label *l,const uint8_t *ids)
{
    memset(mask,0,sizeof(mask));
    int pen=10;
    for (int i=0;i<l->count;++i) {
        const uint8_t *glyph=font_data+9*(GLYPHS*l->size+ids[i]);
        uint32_t offset;
        memcpy(&offset,glyph,4);
        const uint8_t *src=font_data+GLYPHS*9*4+offset;
        int x=pen+(int8_t)glyph[7],y=18+(int8_t)glyph[8];
        for (int j=0;j<glyph[6];++j) for (int k=0;k<glyph[5];++k) {
            if ((unsigned)(x+k)<STRIDE && (unsigned)(y+j)<HEIGHT)
                mask[y+j][x+k]=max(*src,mask[y+j][x+k]);
            ++src;
        }
        pen+=glyph[4];
    }
}

void vector_caption_mask(const VectorCaption *l,const uint8_t *ids,uint8_t *out)
{
    glyphs(l,ids);
    memset(out,0,HEIGHT*STRIDE);
    for (int y=1;y<HEIGHT-1;++y) {
        for (int x=1;x<STRIDE-1;++x) {
            uint8_t a=mask[y][x];
            if (a>=36) out[y*STRIDE+x]=a;
            else if (mask[y][x-1]>48 || mask[y][x+1]>48 || mask[y-1][x]>48 || mask[y+1][x]>48)
                out[y*STRIDE+x]=1;
        }
    }
}

static int label(Canvas *c,const Label *l,const uint8_t *ids,VectorLabels *list)
{
    if (!valid_caption(l,ids)) return 0;
    int co=l->cosine,si=l->sine;
    int cx=l->x-c->x,cy=l->y-c->y;
    int rx=((abs(co)*l->width+abs(si)*24)>>15)+3;
    int ry=((abs(si)*l->width+abs(co)*24)>>15)+3;
    int x0=max(0,cx-rx),x1=min(SIDE,cx+rx),y0=max(0,cy-ry),y1=min(SIDE,cy+ry);
    if (x1<=x0 || y1<=y0) return 1;
    if (list) {
        size_t bytes=sizeof(*l)+((l->count+1)&~1);
        if (list->length+bytes>sizeof(list->bytes)) return 0;
        Label local=*l;
        local.x=cx;
        local.y=cy;
        uint8_t *dst=list->bytes+list->length;
        memcpy(dst,&local,sizeof(local));
        memcpy(dst+sizeof(local),ids,bytes-sizeof(local));
        list->length+=bytes;
        return 1;
    }
    glyphs(l,ids);
    int start=(20+l->width)*8192+(x0-cx)*co+(y0-cy)*si+((co+si)>>1);
    int base=13*16384+(y0-cy)*co-(x0-cx)*si+((co-si)>>1);
    for (int y=y0;y<y1;++y,start+=si,base+=co) {
        int u=start,v=base;
        uint8_t *row=c->dst+y*SIDE;
        for (int x=x0;x<x1;x++,u+=co,v-=si) {
            int a=u>>14,b=v>>14;
            if ((unsigned)(a-1)>=STRIDE-2 || (unsigned)(b-1)>=HEIGHT-2) continue;
            unsigned alpha=mask[b][a];
            if (alpha>=36) row[x]=c->style->blend[15][14][min(4,(alpha+32)>>6)];
            else if (mask[b][a-1]>48 || mask[b][a+1]>48 || mask[b-1][a]>48 || mask[b+1][a]>48)
                row[x]=15;
        }
    }
    return 1;
}

int vector_base(const VectorStyle *style,const uint8_t *data,size_t length,
                int level,int tx,int ty,uint8_t *pixels,VectorLabels *list)
{
    if (list) list->length=0;
    if (level<0 || level>5 || !style || !data || !pixels) return 0;
    /* Dense, non-shared sectors can be cheaper as pixels even on disk.
       These are rendered by this same function on the exporter's PC. */
    if (level>=3 && length==1+SIDE*SIDE && *data==255) {
        memcpy(pixels,data+1,SIDE*SIDE);
        return 1;
    }
    if (length&1) return 0;
    int shift=max(0,2-level), mask_tiles=(1<<shift)-1;
    Canvas c={pixels,style,(tx&mask_tiles)*SIDE,(ty&mask_tiles)*SIDE,shift,level};
    const uint8_t *end=data+length,*lines=NULL,*labels=NULL;
    memset(pixels,0,SIDE*SIDE);
    for (int pass=0;pass<2;pass++) {
        const uint8_t *it=pass ? lines : data;
        if (!it) break;
        while (it<end) {
            if (*it>=128) { labels=it; break; }
            if ((size_t)(end-it)<sizeof(Shape)) return 0;
            const Shape *s=(const Shape*)it;
            int k=s->kind,n=s->count;
            it+=sizeof(*s);
            if (!k || k>12 || s->flags || n<2 || end-it<n*4) return 0;
            const XY *p=(const XY*)it;
            it+=4*n;
            if (!pass) for (int j=0;j<n;++j)
                if ((unsigned)(p[j].x+1024)>3072 || (unsigned)(p[j].y+1024)>3072) return 0;
            if (k>=5 && !lines) lines=(const uint8_t*)s;
            if (pass ? k<5 : k>=5 && k<9) continue;
            int w=k>=5 ? widths[level][k-5] : 0;
            if ((k==4 && level>3) || (k>=5 && !w)) continue;
            if (s->lo.x < -4096 || s->lo.y < -4096 || s->hi.x>5120 || s->hi.y>5120) return 0;
            int scale=1<<shift, pad=k<5?0:4*(w+1);
            int top=s->lo.y*scale-4*c.y, bottom=s->hi.y*scale-4*c.y;
            if (bottom<-pad || top>=1024+pad ||
                s->hi.x*scale-4*c.x < -pad || s->lo.x*scale-4*c.x >= 1024+pad) continue;
            if (k<5) {
                if (!polygon(&c,p,n,k,max(0,(top+1)>>2),min(SIDE,(bottom+1)>>2))) return 0;
            } else stroke(&c,p,n,w+!pass,pass?k:13);
        }
    }
    while (labels && labels<end) {
        if ((size_t)(end-labels)<sizeof(Label)) return 0;
        const Label *l=(const Label*)labels;
        labels+=sizeof(*l);
        int n=(l->count+1)&~1;
        if (end-labels<n || l->code<128 || l->code>133) return 0;
        if (l->code==128+level && !label(&c,l,labels,list)) return 0;
        labels+=n;
    }
    return 1;
}

/* Preserve the north-up raster used by the PC exporter and tile probes. */
int vector_draw(const VectorStyle *style,const uint8_t *data,size_t length,
                int level,int tx,int ty,uint8_t *pixels)
{
    return vector_base(style,data,length,level,tx,ty,pixels,NULL);
}
