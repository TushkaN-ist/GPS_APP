/* Regional offline routing. Only upward arcs are needed in the search. Each shortcut
   records its middle vertex so the full geometry can be expanded on demand. */
#include "route.h"
#include "region_format.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum { PAGE_BITS=12, PAGE_BYTES=1<<PAGE_BITS, PAGE_COUNT=256 };
typedef struct {
    MapStream *f;
    RoadHeader header;
    int winter_file;
    uint32_t packed_size; /* Zero for uncompressed MCH1 or MCH2. */
} Profile;
struct RoadChange {
    Profile profiles[3]; /* Indexed by mode >> 1. Only replaced profiles own a stream. */
};
typedef struct {
    uint32_t key;
    uint8_t data[PAGE_BYTES];
} Page;
typedef struct OptionData OptionData;
typedef struct {
    RoadClosure closures[16];
    unsigned closure_count,closure_mode;
    OptionData *options;
    struct MapChanges *changes;
    Profile profiles[5];
    int half, bits;
    uint32_t *offsets;
    unsigned indexed;
    uint8_t packed[PAGE_BYTES+64];
    Page pages[PAGE_COUNT];
} Roads;

#include "map_updates.inc"

_Static_assert(sizeof(RoadHeader)==32 && sizeof(Snap)==8 && sizeof(Place)==12 &&
               sizeof(Link)==12 && REGION_HALF_W==(int)GRID_HALF && REGION_HALF_H==(int)GRID_HALF &&
               WIDE_HALF==(int)WIDE_GRID_HALF, "Unexpected regional road layout");

static int use_winter_file(const Map *m,unsigned mode)
{
    return map_winter(mode) && m->season_bytes[3+(mode>>1)];
}

static int eligible(const Map *m,unsigned mode)
{
    const Roads *db=m->roads;
    return (mode==CAR || mode==FOOT || mode==BIKE) &&
           db->profiles[mode].winter_file==use_winter_file(m,mode);
}

static void options_close(Roads *db);

void region_release_roads(Map *m)
{
    Roads *db=m->roads;
    if (!db) return;
    options_close(db);
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        Profile *p=&db->profiles[mode];
        if (p->f) mapio_close(p->f);
        p->f=NULL;
    }
}

void region_close_roads(Map *m)
{
    Roads *db=m->roads;
    if (!db) return;
    region_release_roads(m);
    free(db->changes);
    free(db->offsets);
    free(db);
    m->roads=NULL;
}

/* MCZ2 keeps the original virtual byte addresses. The on-disk table has
   one absolute offset for each compressed page plus an EOF sentinel. */
static int profile_size(Profile *p)
{
    RoadHeader *h=&p->header;
    if (mapio_seek(p->f,0,SEEK_END)) return 0;
    long size=mapio_tell(p->f);
    if (memcmp(h->magic,"MCZ2",4)) return size==(long)h->bytes;
    uint32_t count=(h->bytes+PAGE_BYTES-1)>>PAGE_BITS;
    uint32_t start=sizeof(*h)+4*(count+1), first,last;
    if (size<=(long)start || size>INT32_MAX || mapio_seek(p->f,sizeof(*h),SEEK_SET) ||
        mapio_read(&first,4,1,p->f)!=1 || first!=start || mapio_seek(p->f,start-4,SEEK_SET) ||
        mapio_read(&last,4,1,p->f)!=1 || last!=(uint32_t)size) return 0;
    p->packed_size=last;
    return 1;
}

static int open_profile(Map *m, unsigned mode, Profile *p)
{
    char file[]="roads1.bin";
    file[5]=(char)('0'+mode);
    p->winter_file=use_winter_file(m,mode);
    p->f=map_file(m,file);
    RoadHeader *h=&p->header;
    const int wide=m->regional==2;
    return p->f && mapio_read(h,sizeof(*h),1,p->f)==1 &&
           (!memcmp(h->magic,wide?"MCH2":"MCH1",4) || (wide && !memcmp(h->magic,"MCZ2",4))) &&
           h->mode==mode && h->version==REGION_VERSION && h->bytes<=INT32_MAX &&
           h->vertices && h->vertices<=30000000 &&
           h->vertex_begin==sizeof(*h)+(GRID_CELLS+1)*4+h->vertices*sizeof(Snap) &&
           h->bytes==h->vertex_begin+(uint64_t)h->vertices*sizeof(Place)+
                     ((uint64_t)h->original+h->shortcuts)*sizeof(Link) &&
           profile_size(p);
}

int region_reopen_roads(Map *m)
{
    Roads *db=m->roads;
    if (!db) return 1; /* Preview */
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        Profile copy={0};
        Profile *p=&db->profiles[mode];
        if (!open_profile(m,mode,&copy) || copy.winter_file!=p->winter_file ||
            memcmp(&copy.header,&p->header,sizeof(p->header)) ||
            copy.packed_size!=p->packed_size) {
            if (copy.f) mapio_close(copy.f);
            return 0; /* map_reopen releases all partial results. */
        }
        p->f=copy.f;
    }
    read_map_changes(m,db);
    return 1;
}

int region_open_roads(Map *m)
{
    Roads *db=calloc(1,sizeof(*db));
    if (!db) return 0;
    const int wide=m->regional==2;
    db->bits=wide ? WIDE_GRID_BITS : GRID_BITS;
    db->half=wide ? WIDE_GRID_HALF : GRID_HALF;
    m->roads=db;
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        if (!open_profile(m,mode,&db->profiles[mode])) {
            region_close_roads(m);
            return 0;
        }
    }
    read_map_changes(m,db);
    return 1;
}

static int read_page(Roads *db,unsigned mode,uint32_t block,Page *page)
{
    Profile *p=&db->profiles[mode];
    uint32_t pos=block<<PAGE_BITS, size=p->header.bytes-pos;
    if (size>PAGE_BYTES) size=PAGE_BYTES;
    if (!p->packed_size)
        return !mapio_seek(p->f,(long)pos,SEEK_SET) && mapio_read(page->data,1,size,p->f)==size;

    uint32_t count=(p->header.bytes+PAGE_BYTES-1)>>PAGE_BITS;
    if (db->indexed!=mode) {
        free(db->offsets);
        db->offsets=malloc((count+1)*4);
        db->indexed=mode;
        if (db->offsets && (mapio_seek(p->f,sizeof(RoadHeader),SEEK_SET) ||
            mapio_read(db->offsets,4,count+1,p->f)!=count+1)) {
            free(db->offsets);
            db->offsets=NULL;
        }
    }
    uint32_t pair[2];
    if (db->offsets) memcpy(pair,db->offsets+block,sizeof(pair));
    else if (mapio_seek(p->f,sizeof(RoadHeader)+4*block,SEEK_SET) || mapio_read(pair,4,2,p->f)!=2)
        return 0;
    uint32_t bytes=pair[1]-pair[0];
    if (!bytes || bytes>sizeof(db->packed) || pair[0]<sizeof(RoadHeader)+4*(count+1) ||
        pair[1]>p->packed_size || pair[1]<=pair[0] || mapio_seek(p->f,pair[0],SEEK_SET) ||
        mapio_read(db->packed,1,bytes,p->f)!=bytes) return 0;
    uLongf actual=size;
    return uncompress(page->data,&actual,db->packed,bytes)==Z_OK && actual==size;
}

static int read_bytes(Roads *db,unsigned mode,uint32_t offset,void *target,unsigned bytes)
{
    Profile *p=&db->profiles[mode];
    uint8_t *dst=target;
    if (!p->f || offset>p->header.bytes || bytes>p->header.bytes-offset) return 0;
    while (bytes) {
        uint32_t block=offset>>PAGE_BITS, key=(mode<<24)|block;
        Page *page=&db->pages[block%PAGE_COUNT];
        if (page->key!=key) {
            page->key=0;
            if (!read_page(db,mode,block,page)) return 0;
            page->key=key;
        }
        unsigned start=offset&(PAGE_BYTES-1), n=PAGE_BYTES-start;
        if (n>bytes) n=bytes;
        memcpy(dst,page->data+start,n);
        dst+=n; offset+=n; bytes-=n;
    }
    return 1;
}

#include "road_options.inc"
#include "road_closures.inc"

/* During a settings save keep the old graph usable for rollback. Even a
   mask change may use the same files in an area without winter overrides. */
int region_prepare_change(Map *m,RoadChange **change)
{
    if (!change) return 0;
    *change=NULL;
    if (!m || !m->roads) return 1;
    RoadChange *pending=NULL;
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        if (eligible(m,mode)) continue;
        if (!pending) {
            pending=calloc(1,sizeof(*pending));
            if (!pending) return 0;
        }
        if (!open_profile(m,mode,&pending->profiles[mode>>1])) {
            region_finish_change(m,pending,0);
            return 0;
        }
    }
    *change=pending;
    return 1;
}

void region_finish_change(Map *m,RoadChange *change,int commit)
{
    if (!change) return;
    Roads *db=m ? m->roads : NULL;
    unsigned changed=0;
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        Profile *p=&change->profiles[mode>>1];
        if (!p->f) continue;
        if (!commit || !db) {
            mapio_close(p->f);
            continue;
        }
        Profile *old=&db->profiles[mode];
        if (old->f) mapio_close(old->f);
        *old=*p;
        changed|=mode;
    }
    free(change);
    if (!changed) return;
    /* A page key encodes mode and offset, but not the season. */
    for (unsigned i=0;i<PAGE_COUNT;i++)
        if (changed & (db->pages[i].key>>24)) db->pages[i].key=0;
    if (changed & db->indexed) {
        free(db->offsets);
        db->offsets=NULL;
        db->indexed=0;
    }
    if (db->options && (changed & db->options->mode)) options_close(db);
}

static int place(Roads *db,unsigned mode,uint32_t id,Place *v)
{
    return id>=db->profiles[mode].header.vertex_begin && read_bytes(db,mode,id,v,sizeof(*v)) &&
           v->forward+v->backward<8192 && v->x>=-db->half && v->x<db->half &&
           v->y>=-db->half && v->y<db->half;
}

Point region_node(const Map *m,unsigned mode,uint32_t id)
{
    Place v;
    if (m && m->roads && eligible(m,mode) && place(m->roads,mode,id,&v)) return (Point){v.x,v.y};
    return (Point){0};
}

typedef int (*Visit)(void *,uint32_t,uint32_t);

/* Recovery still uses 500 m. A more distant car access point may be
   considered only when a pedestrian path can complete the trip. */
static int nearby(Roads *db,Point p,unsigned mode,int destination,int radius,
                  Visit visit,void *ctx)
{
    if (p.x < -db->half || p.x >= db->half ||
        p.y < -db->half || p.y >= db->half ||
        radius<0 || radius>WALK_ACCESS_METRES) return 0;
    const int bits=db->bits, mask=(1<<bits)-1;
    int x0=p.x+db->half,y0=p.y+db->half;
    int left=(x0-radius)>>bits, right=(x0+radius)>>bits;
    int top=(y0-radius)>>bits,bottom=(y0+radius)>>bits;
    if (left<0) left=0;
    if (top<0) top=0;
    if (right>=GRID_SIDE) right=GRID_SIDE-1;
    if (bottom>=GRID_SIDE) bottom=GRID_SIDE-1;
    for (int y=top;y<=bottom;++y) {
        uint32_t row[2+(2*WALK_ACCESS_METRES+511)/512];
        if (!read_bytes(db,mode,sizeof(RoadHeader)+4*(y*GRID_SIDE+left),
                        row,4*(right-left+2))) return 0;
        for (int x=left;x<=right;++x) {
            uint32_t a=row[x-left], b=row[x-left+1];
            if (a<sizeof(RoadHeader)+4*(GRID_CELLS+1) || b<a || (b-a)%sizeof(Snap) ||
                b>db->profiles[mode].header.vertex_begin) return 0;
            for (;a<b;a+=sizeof(Snap)) {
                Snap s;
                if (!read_bytes(db,mode,a,&s,sizeof(s))) return 0;
                if (!((destination?s.y:s.x)&CAN_USE)) continue;
                int dx=(x<<bits)+(s.x&mask)-x0,dy=(y<<bits)+(s.y&mask)-y0;
                int d=dx*dx+dy*dy;
                if (d<=radius*radius && !visit(ctx,s.vertex,d)) return 0;
            }
        }
    }
    return 1;
}

typedef struct { uint32_t node,gap; } Closest;

static int pick(void *ctx,uint32_t id,uint32_t gap)
{
    Closest *c=ctx;
    if (gap<c->gap) *c=(Closest){id,gap};
    return 1;
}

int region_nearest(const Map *m,Point p,unsigned mode,int destination,int radius)
{
    Closest c={0,UINT32_MAX};
    if (!m || !m->roads || !eligible(m,mode) ||
        !options_open(m,mode) || !nearby(m->roads,p,mode,destination,radius,pick,&c) || !c.node) return -1;
    return (int)c.node;
}

/* Index zero is the sentinel in each direction. The hash and heap use
   16-bit indices; the file positions and distances remain full-width. */
typedef struct {
    uint32_t node,cost,gap,via;
    uint16_t parent,heap_index;
} State;
enum { CAP=65536, SLOTS=2*CAP };
typedef struct {
    State states[CAP];
    uint16_t slot[SLOTS],heap[CAP];
    unsigned count,size;
} Frontier;
typedef struct {
    Frontier f[2];
    ClosedArcs skip;
    uint16_t meet[2];
    uint32_t worst,first,last,cost;
    int64_t direct;
    int fallback;
} Query;

static uint16_t *find(Frontier *f,uint32_t key)
{
    unsigned h=((key>>2)*2654435761u) >> 15;
    while (f->slot[h] && f->states[f->slot[h]].node!=key) h=(h+1)&(SLOTS-1);
    return &f->slot[h];
}

static int less(Frontier *f,unsigned a,unsigned b)
{
    State *x=f->states+a,*y=f->states+b;
    return x->gap!=y->gap ? x->gap<y->gap : x->cost<y->cost;
}

static void put(Frontier *f,unsigned i,uint16_t v)
{
    f->heap[i]=v;
    f->states[v].heap_index=i;
}

static int relax(Frontier *f,uint32_t id,uint32_t cost,uint32_t gap,
                 uint16_t parent,uint32_t via)
{
    uint16_t *slot=find(f,id);
    unsigned i;
    if (!*slot) {
        if (f->count==CAP-1) return 0;
        *slot=++f->count;
        i=++f->size;
    } else {
        State *v=f->states+*slot;
        if (gap>v->gap || (gap==v->gap && cost>=v->cost)) return 1;
        i=v->heap_index;
        if (!i) return 0;
    }
    uint16_t at=*slot;
    f->states[at]=(State){id,cost,gap,via,parent,0};
    while (i>1 && less(f,at,f->heap[i/2])) {
        put(f,i,f->heap[i/2]);
        i/=2;
    }
    put(f,i,at);
    return 1;
}

static int seed(void *ctx,uint32_t node,uint32_t gap)
{
    return relax(ctx,node,0,gap,0,0);
}

static uint16_t pop_min(Frontier *f)
{
    uint16_t top=f->heap[1],last=f->heap[f->size--];
    f->states[top].heap_index=0;
    unsigned i=1;
    while (2*i<=f->size) {
        unsigned child=2*i;
        if (child<f->size && less(f,f->heap[child+1],f->heap[child])) ++child;
        if (!less(f,f->heap[child],last)) break;
        put(f,i,f->heap[child]);
        i=child;
    }
    if (f->size) put(f,i,last);
    return top;
}

static void join(Query *q,uint16_t left,uint16_t right)
{
    State *a=&q->f[0].states[left], *b=&q->f[1].states[right];
    uint32_t x=a->gap,y=b->gap, worst=x>y?x:y;
    if (a->cost>UINT32_MAX-b->cost) return;
    uint32_t cost=a->cost+b->cost;
    if (q->fallback) {
        int64_t r=q->direct-x-y;
        if (!cost || r<=0 || r*r<=4LL*x*y) return;
    }
    if (worst>q->worst) return;
    if (worst==q->worst) {
        if (x>q->first) return;
        if (x==q->first && (y>q->last || (y==q->last && cost>=q->cost))) return;
    }
    q->worst=worst; q->first=x; q->last=y; q->cost=cost;
    q->meet[0]=left; q->meet[1]=right;
}

static int upward(Roads *db,unsigned mode,Frontier *f,uint16_t ix,int dir,const ClosedArcs *skip)
{
    const State *v=&f->states[ix];
    Place p;
    if (!place(db,mode,v->node,&p)) return 0;
    uint32_t offset=v->node+sizeof(Place)+(dir?p.forward:0)*sizeof(Link);
    unsigned length=dir?p.backward:p.forward;
    const Link *edited=NULL;
    if ((map_options(mode)&ROUTE_ROAD_MASK) && !option_links(db,mode,v->node,p,dir,&edited,&length)) return 0;
    for (unsigned j=0;j<length;++j) {
        Link a;
        if (edited) {
            a=edited[j];
            if (!a.weight) continue;
        } else if (!read_bytes(db,mode,offset+j*sizeof(Link),&a,sizeof(a))) return 0;
        if (skip && closed_arc(skip,dir?a.to:v->node,dir?v->node:a.to,a.via)) continue;
        if (!a.weight || a.weight>UINT32_MAX-v->cost ||
            !relax(f,a.to,v->cost+a.weight,v->gap,ix,a.via)) return 0;
    }
    return 1;
}

static int search(Query *q,Roads *db,unsigned mode)
{
    q->worst=q->cost=UINT32_MAX;
    for (int dir=0;q->f[0].size || q->f[1].size;dir^=1) {
        Frontier *f=&q->f[dir],*opposite=&q->f[!dir];
        if (!f->size) continue;
        uint16_t ix=pop_min(f);
        const State *v=&f->states[ix];
        if (v->gap>q->worst || (!q->fallback && v->cost>q->cost)) {
            f->size=0;
            continue;
        }
        uint16_t other=*find(opposite,v->node);
        if (other) join(q,dir?other:ix,dir?ix:other);
        if (!upward(db,mode,f,ix,dir,q->skip.count ? &q->skip : NULL)) return -1;
    }
    return !!q->meet[0];
}

/* Every path on a contraction hierarchy has a peak. Keep just the
   endpoint's upward search in memory. The precomputed opposite half
   is read once in fixed-size blocks, even for hundreds of exits. */
int region_reach(const Map *m,unsigned mode,Point pin,int reverse,int fallback,
                 MapStream *labels,unsigned count,Reach *reach,unsigned ports)
{
    if (!m || !m->roads || !eligible(m,mode) || !labels || !reach || !ports) return -1;
    Roads *db=m->roads;
    if (!options_open(m,mode)) return -1;
    Frontier *f=calloc(1,sizeof(*f));
    if (!f) return -1;
    int result=-1;
    for (unsigned i=0;i<ports;i++) reach[i]=(Reach){UINT32_MAX,0,UINT32_MAX};
    if (fallback) {
        if (!nearby(db,pin,mode,reverse,RECOVERY_METRES,seed,f)) goto done;
    } else {
        int near=region_nearest(m,pin,mode,reverse,RECOVERY_METRES);
        /* border_plan validates any extended destination on foot before
           releasing the target map. Origins keep the usual snap limit. */
        if (near<0 && reverse && mode==CAR)
            near=region_nearest(m,pin,mode,reverse,WALK_ACCESS_METRES);
        if (near<0) { result=0; goto done; }
        if (!seed(f,near,0)) goto done;
    }
    if (!f->size) { result=0; goto done; }
    while (f->size) {
        uint16_t at=pop_min(f);
        State *v=f->states+at;
        /* The normal path reconstruction fields are free in a label query. */
        v->via=v->parent ? f->states[v->parent].via : v->node;
        if (!upward(db,mode,f,at,reverse,NULL)) goto done;
    }
    struct Label { uint32_t hub,local,cost; } block[512];
    while (count) {
        unsigned n=count>512 ? 512 : count;
        if (mapio_read(block,sizeof(block[0]),n,labels)!=n) goto done;
        count-=n;
        for (unsigned i=0;i<n;++i) {
            struct Label b=block[i];
            if (b.local>=ports || b.hub<db->profiles[mode].header.vertex_begin ||
                b.hub>=db->profiles[mode].header.bytes) goto done;
            uint16_t ix=*find(f,b.hub);
            if (!ix) continue;
            const State *v=f->states+ix;
            Reach *r=reach+b.local;
            if (b.cost>=UINT32_MAX-v->cost) continue;
            uint32_t cost=b.cost+v->cost;
            if (v->gap<r->gap || (v->gap==r->gap && cost<r->cost))
                *r=(Reach){cost,v->via,v->gap};
        }
    }
    result=1;
done:
    free(f);
    return result;
}

/* Unpack shortcuts only along the winning route. Keeping these coordinates
   in RAM avoids any graph reads per segment during map rendering. */
typedef struct {
    Route *route;
    Roads *db;
    unsigned mode,allocated;
    unsigned seen;
    Point first,previous;
    int clipped;
    double metres;
} Path;

static int append(Path *p,uint32_t node)
{
    Route *r=p->route;
    if (r && r->count==p->allocated) {
        if (p->allocated>=CAP) return 0;
        p->allocated=p->allocated?p->allocated*2:128;
        void *ids=realloc(r->ids,p->allocated*sizeof(*r->ids));
        if (!ids) return 0;
        r->ids=ids;
        void *xy=realloc(r->points,p->allocated*sizeof(*r->points));
        if (!xy) return 0;
        r->points=xy;
    }
    Place v;
    if (!place(p->db,p->mode,node,&v)) return 0;
    if (p->db->closure_count) {
        if (p->seen>=CAP) return 0;
        Point next={v.x,v.y};
        if (!p->seen) p->first=next;
        else if (!p->clipped && closed_segment(p->db,p->previous,next)) p->clipped=1;
        p->previous=next;
        ++p->seen;
    }
    if (!r) return 1; /* Check stop access without storing a second route. */
    if (r->count) {
        Point last=r->points[r->count-1];
        float x=v.x-last.x,y=v.y-last.y;
        /* Match GPS projection. Rounding up thousands of links separately
           can leave hundreds of phantom metres at the finish. */
        p->metres+=sqrtf(x*x+y*y);
    }
    r->ids[r->count]=node;
    r->points[r->count++]=(Point){v.x,v.y};
    return 1;
}

static int expand(Path *p,uint32_t a,uint32_t b,uint32_t via,unsigned depth)
{
    if (!via) return append(p,b);
    Place x;
    if (depth>=128 || !place(p->db,p->mode,via,&x)) return 0;
    uint32_t first=UINT32_MAX,second=UINT32_MAX;
    for (int dir=0;dir<=1;dir++) {
        const Link *edited=NULL;
        unsigned n=dir?x.backward:x.forward;
        if ((map_options(p->mode)&ROUTE_ROAD_MASK) &&
            !option_links(p->db,p->mode,via,x,dir,&edited,&n)) return 0;
        for (unsigned i=0;i<n;++i) {
            Link arc;
            if (edited) arc=edited[i];
            else if (!read_bytes(p->db,p->mode,via+sizeof(Place)+(i+(dir?x.forward:0))*sizeof(Link),&arc,sizeof(arc))) return 0;
            if (arc.weight && arc.to==(dir?a:b)) {
                if (dir) first=arc.via;
                else second=arc.via;
                break;
            }
        }
    }
    return first!=UINT32_MAX && second!=UINT32_MAX &&
           expand(p,a,via,first,depth+1) && expand(p,via,b,second,depth+1);
}

static int expand_arc(Query *q,Path *p,uint32_t a,uint32_t b,uint32_t via)
{
    p->clipped=0;
    if (!expand(p,a,b,via,0)) return 0;
    if (p->clipped && q->skip.count<CLOSURE_ARCS)
        q->skip.arcs[q->skip.count++]=(ClosedArc){a,b,via};
    return 1;
}

static int reconstruct(Query *q,Path *p)
{
    Frontier *f=&q->f[0];
    unsigned count=0;
    for (uint16_t i=q->meet[0];i;i=f->states[i].parent) f->heap[count++]=i;
    if (!append(p,f->states[f->heap[count-1]].node)) return 0;
    while (--count) {
        State *a=&f->states[f->heap[count]],*b=&f->states[f->heap[count-1]];
        if (!expand_arc(q,p,a->node,b->node,b->via)) return 0;
    }
    f=&q->f[1];
    for (State *a=&f->states[q->meet[1]];a->parent;) {
        State *b=&f->states[a->parent];
        if (!expand_arc(q,p,a->node,b->node,a->via)) return 0;
        a=b;
    }
    return 1;
}

static void index_geometry(Route *r)
{
    if (r->count<=ROUTE_BLOCK) return;
    r->bounds=malloc(((r->count-1+ROUTE_BLOCK-1)/ROUTE_BLOCK)*sizeof(*r->bounds));
    if (!r->bounds) return;
    for (unsigned i=0;i+1<r->count;i+=ROUTE_BLOCK) {
        Point p=r->points[i];
        RouteBounds b={p.x,p.y,p.x,p.y};
        for (unsigned j=i+1;j<=i+ROUTE_BLOCK && j<r->count;j++) {
            p=r->points[j];
            if (p.x<b.left) b.left=p.x;
            if (p.x>b.right) b.right=p.x;
            if (p.y<b.top) b.top=p.y;
            if (p.y>b.bottom) b.bottom=p.y;
        }
        r->bounds[i/ROUTE_BLOCK]=b;
    }
}

/* Each stop access or transfer is another CH query. Only hash slots and
   counters need clearing. State and heap entries are initialized on insertion. */
static void reset_query(Query *q)
{
    for (unsigned i=0;i<2;++i) {
        Frontier *f=&q->f[i];
        memset(f->slot,0,sizeof(f->slot));
        f->count=f->size=0;
        q->meet[i]=0;
    }
    q->fallback=0;
    q->direct=0;
    q->first=q->last=0;
}

static const State *query_seed(const Query *q,unsigned side)
{
    const State *states=q->f[side].states;
    const State *v=&states[q->meet[side]];
    while (v->parent) v=&states[v->parent];
    return v;
}

static int road_query(const Map *m,uint32_t start,uint32_t goal,unsigned mode,
                      const Point *origin,const Point *destination,int radius,
                      Route *out,Reach *access)
{
    if (!m || !m->roads || (!out && !access) || !eligible(m,mode)) return -1;
    if (!options_open(m,mode)) return 0;
    Query *q=malloc(sizeof(*q));
    if (!q) return -1;
    reset_query(q);
    q->skip.count=0;
    Roads *db=m->roads;
    /* Stop access, transfers and the final joined path share a snapshot. */
    if (db->closure_mode!=mode) {
        int n=map_road_closures(m,mode,db->closures,16);
        if (n<0 || n>16) { free(q); return -1; }
        db->closure_count=(unsigned)n;
        db->closure_mode=mode;
    }
    int status=seed(&q->f[0],start,0) && seed(&q->f[1],goal,0) ? search(q,db,mode) : -1;
    if (!status && (origin||destination)) {
        reset_query(q);
        q->fallback=1;
        Point a=origin?*origin:region_node(m,mode,start);
        Point b=destination?*destination:region_node(m,mode,goal);
        int64_t x=a.x-b.x,y=a.y-b.y;
        q->direct=x*x+y*y;
        /* Cap before squaring when comparing the two offsets. */
        if (q->direct>4000000) q->direct=4000000;
        int ok0=origin?nearby(db,a,mode,0,radius,seed,&q->f[0]):seed(&q->f[0],start,0);
        int ok1=destination?nearby(db,b,mode,1,radius,seed,&q->f[1]):seed(&q->f[1],goal,0);
        status=ok0 && ok1 ? search(q,db,mode) : -1;
    }
    /* A fixed hierarchy can hide a closed segment several shortcuts deep.
       Exclude every affected top-level arc and retry on the same road nodes.
       Never snap to the far side of the closure to manufacture a detour. */
    unsigned gap=0;
    for (unsigned attempt=0;status==1;attempt++) {
        if (!attempt && (q->fallback || access)) {
            const State *a=query_seed(q,0), *b=query_seed(q,1);
            start=a->node;
            goal=b->node;
            gap=origin ? a->gap : b->gap;
        }
        unsigned previous=q->skip.count;
        Path path={.route=out,.db=db,.mode=mode};
        if ((out || db->closure_count) && !reconstruct(q,&path)) {
            route_free(out);
            status=-1;
            break;
        }
        /* No detour can escape a closed endpoint. In particular do not
           spend the retry budget on the many potential transfer walks. */
        if (!attempt && path.seen && (path.seen==1 || q->skip.count!=previous) &&
            (closed_segment(db,path.first,path.first) || closed_segment(db,path.previous,path.previous))) {
            route_free(out);
            status=0;
            break;
        }
        if (q->skip.count==previous) {
            if (access) *access=(Reach){q->cost,origin ? start : goal,gap};
            else {
                out->dm=(uint32_t)(10*path.metres+0.5);
                out->cost=q->cost;
                index_geometry(out);
            }
            break;
        }
        route_free(out);
        if (attempt==CLOSURE_RETRIES || q->skip.count==CLOSURE_ARCS) {
            status=0;
            break;
        }
        reset_query(q);
        status=seed(&q->f[0],start,0) && seed(&q->f[1],goal,0) ? search(q,db,mode) : -1;
    }
    free(q);
    return status;
}

static int road_path(const Map *m,uint32_t start,uint32_t goal,unsigned mode,
                     const Point *origin,const Point *destination,int radius,Route *out)
{
    return road_query(m,start,goal,mode,origin,destination,radius,out,NULL);
}

int region_walk_path(const Map *m,uint32_t start,uint32_t goal,Route *out)
{
    if (m && m->roads) ((Roads *)m->roads)->closure_mode=0;
    return road_path(m,start,goal,FOOT,NULL,NULL,0,out);
}

#include "rail.inc"

int region_find_path(const Map *m,uint32_t start,uint32_t goal,unsigned mode,
                     const Point *origin,const Point *destination,int radius,Route *out)
{
    if (m && m->roads) ((Roads *)m->roads)->closure_mode=0;
    int status=road_path(m,start,goal,mode,origin,destination,radius,out);
    if (status>=0 && rail_plan(m,mode,start,goal,out)) return 1;
    return status;
}
