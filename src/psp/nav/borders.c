#include "borders.h"
#include "region_format.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

/* BDR1/BDR2 index map-local MCZ2 offsets. Only the small directory, paired
   ports and Dijkstra labels are resident during planning. The two endpoint
   label streams and matrix rows are consumed straight from Memory Stick. */
enum { MAX_AREAS=128, MAX_PORTS=16384, LOCAL=384, MAX_LEGS=512, NONE=65535 };
typedef struct {
    char magic[4];
    uint32_t mode,areas,ports,bytes,crc;
} Header;
typedef struct {
    char id[32];
    double lat,lon,scale;
    uint32_t road_bytes,begin,first,count,matrix,up,up_count,down,down_count,reserved;
} Area;
typedef struct { uint32_t node; Point xy; uint16_t peer,ferry; } Port;
typedef struct { uint32_t from,to,geo,count,dm,forward,backward,flags; } Sailing;
_Static_assert(sizeof(Sailing)==32,"Unexpected ferry layout");
typedef struct { uint32_t cost,dm; } Transfer;
_Static_assert(sizeof(Header)==24 && sizeof(Area)==96 && sizeof(Port)==16 && sizeof(Transfer)==8,
               "Unexpected border directory layout");

typedef struct {
    MapStream *file;
    Header h;
    Area *areas;
    Port *port;
    Sailing *water;
    uint32_t ferries, data_begin;
    unsigned options;
    unsigned char *owner;
    unsigned char absent[MAX_AREAS], verified[MAX_AREAS];
} Network;

static int valid_id(const char *id)
{
    size_t n=strlen(id);
    return n && n<32 && (!strcmp(id,"m5") || (n>4 && !strncmp(id,"osm-",4))) &&
           strspn(id,"abcdefghijklmnopqrstuvwxyz0123456789-")==n;
}

static int part_prefix(const char *id)
{
    int n=(int)strlen(id)-4;
    return n>4 && id[n]=='-' && id[n+1]=='p' &&
        strspn(id+n+2,"0123456789")==2 ? n : 0;
}

int border_area(const Map *m,char id[32])
{
    if (!m || m->regional!=2) return 0;
    const char *s=m->directory;
    if (*m->shared) s=m->shared;
    else if (!strncasecmp(s,"maps/",5)) s+=5;
    else if (!strncasecmp(s,"links/",6)) s+=6;
    else return 0;
    size_t n=strcspn(s,"/");
    if (n>7 && !strncasecmp(s+n-7,".gpsmap",7)) {
        const char *part=s+n;
        size_t base=n-7;
        if (base>=32) return 0;
        if (!strcmp(part,"/")) n=base;
        else {
            if (base+4>=32 || strlen(part)!=5 || strncasecmp(part,"/p",2) ||
                strspn(part+2,"0123456789")!=2 || part[4]!='/') return 0;
            memcpy(id,s,base);
            memcpy(id+base,"-p00",5);
            id[base+2]=part[2];
            id[base+3]=part[3];
            s=id;
            n=base+4;
        }
        for (size_t i=0;i<n;++i) id[i]=(s[i]>='A' && s[i]<='Z') ? s[i]+32 : s[i];
        id[n]=0;
        return valid_id(id);
    }
    if (!n || n>=32 || (s[n] && s[n+1])) return 0;
    for (size_t i=0;i<n;++i) id[i]=(s[i]>='A' && s[i]<='Z') ? s[i]+32 : s[i];
    id[n]=0;
    return valid_id(id);
}

int border_path(const char *id,char path[MAP_PATH])
{
    if (!valid_id(id)) return 0;
    int n=part_prefix(id);
    if (n) {
        snprintf(path,MAP_PATH,"maps/%.*s.gpsmap/%s/map.bin",n,id,id+n+1);
        MapStream *probe=mapio_open(path);
        if (probe) { mapio_close(probe); return 1; }
    }
    if (strcmp(id,"m5")) {
        snprintf(path,MAP_PATH,"maps/%s.gpsmap/map.bin",id);
        MapStream *probe=mapio_open(path);
        if (probe) { mapio_close(probe); return 1; }
    }
    snprintf(path,MAP_PATH,"%s/%s/map.bin",!strcmp(id,"m5") ? "links" : "maps",id);
    return 1;
}

static int area_index(const Network *g,const char *id)
{
    for (unsigned i=0;i<g->h.areas;++i) if (!strcmp(g->areas[i].id,id)) return (int)i;
    return -1;
}

/* The optional directory groups whole map networks, not individual roads.
   In particular, a domestic trip must not pick a faster foreign network.
   Keep the old behaviour for packs which predate the directory. */
static void domestic_networks(Network *g,int start,int finish)
{
    MapStream *f=mapio_open("links/countries.tsv");
    if (!f) return;
    uint16_t code[MAX_AREAS]={0};
    char line[48];
    while (mapio_gets(line,sizeof(line),f)) {
        line[strcspn(line,"\r\n")]=0;
        char *cc=strchr(line,'\t');
        if (!cc) continue;
        *cc++=0;
        if (strlen(cc)!=2 || cc[0]<'A' || cc[0]>'Z' || cc[1]<'A' || cc[1]>'Z') continue;
        int i=area_index(g,line);
        if (i>=0) code[i]=(uint16_t)(cc[0]*256+cc[1]);
    }
    mapio_close(f);
    if (!code[start] || code[start]!=code[finish]) return;
    for (unsigned i=0;i<g->h.areas;i++)
        if (code[i]!=code[start]) g->absent[i]=1;
}

static void release(Network *g)
{
    if (g->file) mapio_close(g->file);
    free(g->water);
    free(g->areas);
    free(g->port);
    free(g->owner);
}

static int section(const Header *h,uint32_t offset,uint64_t size)
{
    return (!size && !offset) || (offset>=sizeof(Header)+sizeof(Area)*h->areas+sizeof(Port)*h->ports
           && offset<=h->bytes && size<=h->bytes-offset);
}

/* Only options that change local road weights or access select a new
   matrix. Ferry restrictions are applied when relaxing a transfer. */
static MapStream *open_index(unsigned mode,unsigned options,const char *source)
{
    char file[40],path[84];
    const char *season=map_winter(mode) ? "winter/" : "";
    unsigned flags=options & ROUTE_ROAD_MASK;
    if (flags) snprintf(file,sizeof(file),"%sopt%u/borders%u.bin",season,flags,mode);
    else snprintf(file,sizeof(file),"%sborders%u.bin",season,mode);
    /* A second split export must not replace the first BDR set or M5.
       The exporter reserves the suffix -pNN for a part of that set. */
    if (source && valid_id(source)) {
        int n=part_prefix(source);
        if (n) {
            snprintf(path,sizeof(path),"maps/%.*s.gpsmap/links/%s",n,source,file);
            MapStream *packed=mapio_open(path);
            if (packed) return packed;
            snprintf(path,sizeof(path),"links/%.*s/%s",n,source,file);
            MapStream *f=mapio_open(path);
            if (f) return f;
        }
    }
    snprintf(path,sizeof(path),"links/borders.gpsmap/links/%s",file);
    MapStream *index=mapio_open(path);
    if (index) return index;
    snprintf(path,sizeof(path),"links/%s",file);
    return mapio_open(path);
}

static int read_network(Network *g,unsigned mode,const char *source)
{
    if (mode!=CAR && mode!=FOOT && mode!=BIKE) return BORDER_INVALID;
    g->options=map_options(mode);
    MapStream *f=g->file=open_index(mode,g->options,source);
    if (!f) return BORDER_MISSING;
    Header *h=&g->h;
    if (mapio_read(h,sizeof(*h),1,f)!=1 || (memcmp(h->magic,"BDR1",4) && memcmp(h->magic,"BDR2",4)) ||
        h->mode!=mode || !h->areas || h->areas>MAX_AREAS ||
        !h->ports || h->ports>MAX_PORTS || h->bytes>INT32_MAX ||
        mapio_seek(f,0,SEEK_END) || mapio_tell(f)!=(long)h->bytes || mapio_seek(f,sizeof(*h),SEEK_SET))
        return BORDER_INVALID;
    g->areas=malloc(h->areas*sizeof(Area));
    g->port=malloc(h->ports*sizeof(Port));
    g->owner=malloc(h->ports);
    if (!g->areas || !g->port || !g->owner) return BORDER_MEMORY;
    if (mapio_read(g->areas,sizeof(Area),h->areas,f)!=h->areas ||
        mapio_read(g->port,sizeof(Port),h->ports,f)!=h->ports) return BORDER_INVALID;
    uLong crc=crc32(0,(const Bytef *)g->areas,h->areas*sizeof(Area));
    crc=crc32(crc,(const Bytef *)g->port,h->ports*sizeof(Port));
    g->data_begin=sizeof(*h)+h->areas*sizeof(Area)+h->ports*sizeof(Port);
    if (h->magic[3]=='2') {
        if (mapio_read(&g->ferries,4,1,f)!=1 || !g->ferries || g->ferries>256) return BORDER_INVALID;
        uint32_t bytes=g->ferries*sizeof(Sailing);
        g->water=malloc(bytes);
        if (!g->water) return BORDER_MEMORY;
        if (mapio_read(g->water,1,bytes,f)!=bytes) return BORDER_INVALID;
        crc=crc32(crc,(const Bytef *)&g->ferries,4);
        crc=crc32(crc,(const Bytef *)g->water,bytes);
        g->data_begin+=4+bytes;
        for (unsigned i=0;i<g->ferries;i++) {
            const Sailing *s=g->water+i;
            if (s->from>=h->ports || s->to>=h->ports || s->from==s->to ||
                g->port[s->from].peer!=s->to || g->port[s->to].peer!=s->from ||
                g->port[s->from].ferry!=i+1 || g->port[s->to].ferry!=i+1 ||
                !s->dm || s->dm>15000000 || !s->forward || !s->backward ||
                (s->forward==UINT32_MAX && s->backward==UINT32_MAX) || s->flags>1 || (map_winter(mode) && s->flags) ||
                s->count<2 || s->count>4096 || s->geo!=g->data_begin ||
                !section(h,s->geo,8*s->count+4)) return BORDER_INVALID;
            g->data_begin+=8*s->count+4;
        }
    }
    if (crc!=h->crc) return BORDER_INVALID;
    unsigned first=0,variant=((g->options & ROUTE_ROAD_MASK)<<1) | (unsigned)map_winter(mode);
    for (unsigned i=0;i<h->areas;i++) {
        const Area *a=g->areas+i;
        if (a->reserved!=variant || !memchr(a->id,0,32) || !valid_id(a->id) || area_index(g,a->id)!=(int)i ||
            !(fabs(a->lat)<90 && fabs(a->lon)<=180 && a->scale>0 && a->scale<=111320) ||
            a->first!=first || a->count>LOCAL || a->count>h->ports-first ||
            (a->count && a->matrix<g->data_begin) || (a->up_count && a->up<g->data_begin) ||
            (a->down_count && a->down<g->data_begin) ||
            !section(h,a->matrix,sizeof(Transfer)*a->count*a->count) ||
            !section(h,a->up,12ull*a->up_count) || !section(h,a->down,12ull*a->down_count))
            return BORDER_INVALID;
        memset(g->owner+first,i,a->count);
        first+=a->count;
    }
    if (first!=h->ports) return BORDER_INVALID;
    for (unsigned i=0;i<first;i++) {
        const Port *p=g->port+i;
        const Area *a=g->areas+g->owner[i];
        if (p->peer>=first || g->port[p->peer].peer!=i || p->ferry>g->ferries ||
            (!p->ferry && g->owner[p->peer]==g->owner[i]) ||
            p->node<a->begin || p->node>INT32_MAX ||
            p->xy.x < -WIDE_HALF || p->xy.x>=WIDE_HALF ||
            p->xy.y < -WIDE_HALF || p->xy.y>=WIDE_HALF) return BORDER_INVALID;
        if (p->ferry) {
            const Sailing *s=g->water+p->ferry-1;
            if (s->from!=i && s->to!=i) return BORDER_INVALID;
            continue;
        }
        const Area *b=g->areas+g->owner[p->peer];
        Point q=g->port[p->peer].xy;
        double dy=(a->lat-b->lat)*111320.0-p->xy.y+q.y;
        double dx=map_lon_delta(a->lon+p->xy.x/a->scale,b->lon+q.x/b->scale)*fmin(a->scale,b->scale);
        if (fabs(dx)>2 || fabs(dy)>2) return BORDER_INVALID;
    }
    return BORDER_OK;
}

int border_available(const char *source,const char *target,unsigned mode)
{
    Network g={0};
    int ok=read_network(&g,mode,source)==BORDER_OK;
    if (ok) {
        int a=area_index(&g,source),b=area_index(&g,target);
        ok=a>=0 && b>=0 && g.areas[a].count && g.areas[b].count;
    }
    release(&g);
    return ok;
}

static int profile(const Map *m,unsigned mode,uint32_t size,uint32_t begin)
{
    if ((map_options(mode) & ROUTE_ROAD_MASK) && !map_has_options(m,mode)) return 0;
    char name[]="roads1.bin";
    name[5]=(char)('0'+mode);
    MapStream *f=map_file(m,name);
    if (!f) return 0;
    RoadHeader h;
    int ok=mapio_read(&h,sizeof(h),1,f)==1 && !memcmp(h.magic,"MCZ2",4) &&
           h.mode==mode && h.version==REGION_VERSION && h.vertex_begin==begin &&
           !mapio_seek(f,0,SEEK_END) && mapio_tell(f)==(long)size;
    mapio_close(f);
    return ok;
}

static int matches(const Map *m,const Area *a,unsigned mode)
{
    return m->regional==2 && m->lat==a->lat && m->lon==a->lon && m->m_per_lon==a->scale &&
           profile(m,mode,a->road_bytes,a->begin);
}

/* Check only the chosen corridor. When a partial installation is used,
   exclude a missing/stale intermediate atlas and try another corridor. */
static int installed(Network *g,unsigned i)
{
    if (g->verified[i]) return 1;
    const Area *a=g->areas+i;
    char path[MAP_PATH];
    Map m;
    int ok=border_path(a->id,path) && map_probe(&m,path) && matches(&m,a,g->h.mode);
    if (ok) {
        MapStream *tiles=map_file(&m,"tiles.bin");
        if (tiles) mapio_close(tiles);
        else ok=0;
    }
    g->absent[i]=!ok;
    g->verified[i]=ok;
    return ok;
}

static int endpoints(Network *g,const Map *m,int index,Point pin,int reverse,int fallback,Reach *r)
{
    const Area *a=g->areas+index;
    if (mapio_seek(g->file,reverse ? a->up : a->down,SEEK_SET)) return BORDER_INVALID;
    int ok=region_reach(m,g->h.mode,pin,reverse,fallback,g->file,
                        reverse ? a->up_count : a->down_count,r,a->count);
    return ok<0 ? BORDER_MEMORY : ok ? BORDER_OK : BORDER_OFFROAD;
}

/* One queue entry per arrival port. Relaxing a matrix row includes the
   zero-cost transition to the identical OSM node on the other atlas. */
typedef struct {
    uint32_t cost,dm;
    uint16_t parent,position;
} Label;
typedef struct { Label *labels; uint16_t *heap; unsigned size; } Queue;

static void put(Queue *q,unsigned i,uint16_t v)
{
    q->labels[v].position=i;
    q->heap[i]=v;
}

static void push(Queue *q,unsigned v,unsigned parent,uint32_t cost,uint32_t dm)
{
    Label *a=q->labels+v;
    if (cost>=a->cost) return;
    unsigned i=a->position ? a->position : ++q->size;
    a->cost=cost;
    a->parent=parent;
    a->dm=dm;
    while (i>1 && q->labels[q->heap[i/2]].cost>cost) {
        put(q,i,q->heap[i/2]);
        i/=2;
    }
    put(q,i,v);
}

static unsigned pop(Queue *q)
{
    unsigned v=q->heap[1],last=q->heap[q->size--],i=1;
    q->labels[v].position=0;
    while (2*i<=q->size) {
        unsigned k=2*i;
        if (k<q->size && q->labels[q->heap[k+1]].cost<q->labels[q->heap[k]].cost) ++k;
        if (q->labels[last].cost<=q->labels[q->heap[k]].cost) break;
        put(q,i,q->heap[k]);
        i=k;
    }
    if (q->size) put(q,i,last);
    return v;
}

enum { CACHE_ROWS=4, SMALL_AREA=80 };
typedef struct {
    uint32_t start;
    Transfer cells[SMALL_AREA*SMALL_AREA];
} Matrix;

/* Small matrices are cheap to read sequentially. Even in the largest
   atlas or under memory pressure we only need one bounded scratch row. */
static const Transfer *read_row(MapStream *file,const Area *a,unsigned row,
                                Matrix *cache,unsigned *hand,Transfer *scratch)
{
    unsigned n=a->count;
    if (cache && n<=SMALL_AREA) {
        for (unsigned i=0;i<CACHE_ROWS;++i)
            if (cache[i].start==a->matrix) return cache[i].cells+row*n;
        Matrix *m=cache+((*hand)++%CACHE_ROWS);
        if (mapio_seek(file,a->matrix,SEEK_SET) ||
            mapio_read(m->cells,sizeof(Transfer),n*n,file)!=n*n) return NULL;
        m->start=a->matrix;
        return m->cells+row*n;
    }
    if (mapio_seek(file,a->matrix+row*n*sizeof(Transfer),SEEK_SET) ||
        mapio_read(scratch,sizeof(Transfer),n,file)!=n) return NULL;
    return scratch;
}

static uint32_t fare(const Network *g,unsigned departure)
{
    const Port *p=g->port+departure;
    if (!p->ferry) return 0;
    /* Matches the no-service sentinel on one-way crossings. The queue
       checks it for departures from the origin and all later transfers. */
    if (g->options & ROUTE_NO_FERRY) return UINT32_MAX;
    const Sailing *s=g->water+p->ferry-1;
    uint32_t cost=s->from==departure ? s->forward : s->backward;
    return (g->options & ROUTE_SHORTEST) && cost!=UINT32_MAX ? s->dm : cost;
}

/* An island with only ferry links cannot be reached by land. Check this
   over the in-memory area directory before scanning mainland matrices.
   The detailed search still has to connect the actual road vertices. */
static int land_connection(const Network *g,unsigned start,unsigned finish)
{
    unsigned char seen[MAX_AREAS]={0},queue[MAX_AREAS];
    unsigned end=1;
    queue[0]=start;
    seen[start]=1;
    for (unsigned head=0;head<end;head++) {
        const Area *a=g->areas+queue[head];
        for (unsigned j=0;j<a->count;j++) {
            const Port *p=g->port+a->first+j;
            if (p->ferry) continue;
            unsigned next=g->owner[p->peer];
            if (seen[next] || g->absent[next]) continue;
            if (next==finish) return 1;
            queue[end++]=next;
            seen[next]=1;
        }
    }
    return 0;
}

static int shortest(Network *g,int start,int finish,const Reach *from,const Reach *to,
                    Queue *q,Matrix *cache,unsigned *best)
{
    const Area *a=g->areas+start;
    for (unsigned i=0;i<g->h.ports;i++) q->labels[i]=(Label){.cost=UINT32_MAX};
    q->size=0;
    for (unsigned i=0;i<a->count;i++) {
        unsigned peer=g->port[a->first+i].peer;
        uint32_t price=fare(g,a->first+i);
        if (!g->absent[g->owner[peer]] && from[i].cost<UINT32_MAX-price)
            push(q,peer,NONE,from[i].cost+price,0);
    }
    /* Overlapping PBFs may represent the same route at slightly different
       scales. A small transfer penalty prevents ping-pong between atlases.
       Never add it to the physical length shown to the driver. */
    unsigned change=g->h.mode==CAR ? 10000 : g->h.mode==BIKE ? 2500 : 800;
    if (g->options & ROUTE_SHORTEST) change=0;
    unsigned hand=0;
    uint32_t limit=UINT32_MAX;
    *best=NONE;
    while (q->size) {
        unsigned v=pop(q),area=g->owner[v];
        uint32_t cost=q->labels[v].cost;
        if (cost>=limit) break;
        a=g->areas+area;
        unsigned row=v-a->first;
        if ((int)area==finish && to[row].cost<limit-cost) {
            limit=cost+to[row].cost;
            *best=v;
        }
        Transfer scratch[LOCAL];
        const Transfer *next=read_row(g->file,a,row,cache,&hand,scratch);
        if (!next) return BORDER_INVALID;
        for (unsigned j=0;j<a->count;++j) {
            if (j==row || limit-cost<=change || next[j].cost>=limit-cost-change) continue;
            unsigned peer=g->port[a->first+j].peer;
            if (g->absent[g->owner[peer]]) continue;
            uint32_t sum=cost+next[j].cost+change,price=fare(g,a->first+j);
            if (price<limit-sum) push(q,peer,v,sum+price,next[j].dm);
        }
    }
    return *best==NONE ? BORDER_DISCONNECTED : BORDER_OK;
}

static void set_area(BorderLeg *leg,const Area *a)
{
    strcpy(leg->area,a->id);
    leg->road_bytes=a->road_bytes;
    leg->vertex_begin=a->begin;
}

static int trace(Network *g,const Map *m,const Map *end,Point goal,int start,
                 const Reach *from,const Reach *to,const Label *labels,
                 unsigned best,BorderTrip **result)
{
    unsigned count=1;
    for (unsigned i=best;i!=NONE;i=labels[i].parent)
        if ((count+=g->port[i].ferry ? 2 : 1)>MAX_LEGS) return BORDER_INVALID;
    BorderTrip *t=calloc(1,sizeof(*t)+count*sizeof(BorderLeg));
    if (!t) return BORDER_MEMORY;
    t->mode=g->h.mode;
    t->winter=map_winter(t->mode);
    t->options=g->options;
    for (unsigned k=0;k<count;k++) {
        t->legs[k].mode=t->mode;
        t->legs[k].winter=t->winter;
        t->legs[k].options=t->options;
    }
    t->count=count;
    t->goal=goal;
    const Area *last=g->areas+g->owner[best];
    t->cost=labels[best].cost+to[best-last->first].cost;
    strcpy(t->target,last->id);
    BorderLeg *b=t->legs+count-1;
    b->exit=to[best-last->first].node;
    b->finish=region_node(end,t->mode,b->exit);
    unsigned i=best;
    while (i!=NONE) {
        const Port *p=g->port+i;
        set_area(b,g->areas+g->owner[i]);
        b->entry=p->node;
        b->start=p->xy;
        if (p->ferry) {
            const Sailing *s=g->water+p->ferry-1;
            const Area *src=g->areas+g->owner[p->peer],*dst=g->areas+g->owner[i];
            --b;
            set_area(b,src);
            b->entry=g->port[p->peer].node;
            b->exit=INT32_MAX; /* Virtual exit, never used for road lookup. */
            b->start=g->port[p->peer].xy;
            double x=(dst->lon-src->lon+p->xy.x/dst->scale)*src->scale;
            double y=(src->lat-dst->lat)*111320+p->xy.y;
            if (!(fabs(x)<WIDE_HALF && fabs(y)<WIDE_HALF)) { free(t); return BORDER_INVALID; }
            b->finish=(Point){(int)round(x),(int)round(y)};
            b->geometry=s->geo;
            b->points=s->count;
            b->reverse=s->from==i;
            b->seasonal=s->flags;
            b->onward_dm=b->sailing_dm=s->dm;
        }
        --b;
        b->exit=g->port[p->peer].node;
        b->finish=g->port[p->peer].xy;
        /* Fill the suffix sums after measuring the final local path. */
        b->onward_dm=labels[i].dm;
        if (labels[i].parent==NONE) {
            const Area *a=g->areas+start;
            set_area(b,a);
            b->entry=from[p->peer-a->first].node;
            b->start=region_node(m,t->mode,b->entry);
        }
        i=labels[i].parent;
    }
    *result=t;
    return BORDER_OK;
}

/* Geometry is loaded only at boarding, from the departure atlas. Include
   the two shore points in the CRC and retain no file handles across sleep. */
static int sailing_route(const Map *m,const BorderLeg *b,unsigned mode,Route *out)
{
    MapStream *f=open_index(mode,b->options,b->area);
    if (!f) return BORDER_MISSING;
    int status=BORDER_INVALID;
    unsigned count=b->points;
    if (count<2 || count>4096 || mapio_seek(f,b->geometry,SEEK_SET)) goto done;
    out->points=malloc(count*sizeof(Point));
    out->ids=calloc(count,sizeof(uint32_t));
    if (!out->points || !out->ids) { status=BORDER_MEMORY; goto done; }
    uint32_t checksum=0;
    if (mapio_read(out->points,sizeof(Point),count,f)!=count || mapio_read(&checksum,4,1,f)!=1 ||
        crc32(0,(const Bytef *)out->points,count*sizeof(Point))!=checksum) goto done;
    for (unsigned i=0;i<count;i++) {
        Point p=out->points[i];
        if (!map_project(m,p.x/1e7,p.y/1e7,out->points+i)) goto done;
    }
    if (b->reverse) for (unsigned i=0;i<count/2;i++) {
        Point p=out->points[i];
        out->points[i]=out->points[count-1-i];
        out->points[count-1-i]=p;
    }
    Point first=out->points[0],last=out->points[count-1];
    if (abs(first.x-b->start.x)>1 || abs(first.y-b->start.y)>1 ||
        abs(last.x-b->finish.x)>2 || abs(last.y-b->finish.y)>2) goto done;
    out->ids[0]=b->entry;
    out->ids[count-1]=b->exit;
    out->count=count;
    out->dm=b->sailing_dm;
    status=BORDER_OK;
done:
    mapio_close(f);
    if (status) route_free(out);
    return status;
}

int border_route(const Map *m,const BorderLeg *b,unsigned mode,Route *out)
{
    if (b->mode!=mode || b->winter!=(unsigned)map_winter(mode) || (b->winter && b->seasonal) ||
        b->options!=map_options(mode) || (b->geometry && (b->options & ROUTE_NO_FERRY)))
        return BORDER_INVALID;
    if (b->geometry) return sailing_route(m,b,mode,out);
    if (!profile(m,mode,b->road_bytes,b->vertex_begin)) return BORDER_INVALID;
    int ok=route_find(m,b->entry,b->exit,mode,out);
    if (ok!=1 || !out->count) return ok<0 ? BORDER_MEMORY : BORDER_DISCONNECTED;
    Point a=out->points[0],z=out->points[out->count-1];
    if (a.x!=b->start.x || a.y!=b->start.y || z.x!=b->finish.x || z.y!=b->finish.y) {
        route_free(out);
        return BORDER_INVALID;
    }
    return BORDER_OK;
}

/* Neither endpoint's routing cache needs to be duplicated for transit
   regions. Only a short-lived road reader is opened for the final pin. */
static int plan(Network *g,const Map *m,Point origin,Map *end,Point goal,
                const Catalog *catalog,int start,int finish,unsigned filter,BorderTrip **result)
{
    const Area *a=g->areas+start,*z=g->areas+finish;
    if (!a->count || !z->count) return BORDER_DISCONNECTED;
    if (start==finish) {
        if (g->options & ROUTE_NO_FERRY) return BORDER_DISCONNECTED;
        unsigned i=0;
        for (;i<a->count;i++) {
            Port p=g->port[a->first+i];
            if (p.ferry && g->owner[p.peer]==start) break;
        }
        if (i==a->count) return BORDER_DISCONNECTED;
    }
    if (!matches(m,a,g->h.mode) || !matches(end,z,g->h.mode)) return BORDER_INVALID;
    if (!region_open_roads(end)) return BORDER_INVALID;
    g->verified[start]=g->verified[finish]=1;
    if (start==finish) {
        /* Same-map fallback is confined to local water links. */
        for (unsigned i=0;i<g->h.areas;i++) g->absent[i]=i!=(unsigned)start;
    } else if (catalog) {
        for (unsigned i=0;i<g->h.areas;i++) {
            if (g->verified[i] || !strcmp(g->areas[i].id,"m5")) continue;
            char path[MAP_PATH];
            if (!border_path(g->areas[i].id,path)) return BORDER_INVALID;
            g->absent[i]=1;
            for (int k=0;k<catalog->count;k++)
                if (!catalog->entries[k].problem && !strcasecmp(path,catalog->entries[k].path)) {
                    g->absent[i]=0;
                    break;
                }
        }
    }
    if (start!=finish) domestic_networks(g,start,finish);
    if ((g->options & ROUTE_NO_FERRY) && !land_connection(g,start,finish)) return BORDER_DISCONNECTED;
    Queue q={0};
    q.labels=malloc(g->h.ports*sizeof(Label));
    q.heap=malloc((g->h.ports+1)*sizeof(uint16_t));
    Reach *pins=malloc((2*a->count+z->count)*sizeof(Reach));
    Matrix *cache=NULL;
    int status=BORDER_MEMORY;
    if (!q.labels || !q.heap || !pins) goto done;
    /* Reuse the origin labels and matrix rows across candidate lots. Only
       the selected distance survives closing the destination road reader. */
    ParkingList lots;
    unsigned reason=parking_near(end,goal,filter,&lots);
    int ready[2]={0};
    Reach *to=pins+2*a->count;
    for (;;) {
        Parking p={.status=reason};
        Route *walk=NULL;
        int car=parking_next(end,goal,&lots,&p,&walk);
        unsigned walk_dm=walk ? walk->dm : 0;
        if (walk) { route_free(walk); free(walk); }
        for (int fallback=0;fallback<=1;fallback++) {
            Reach *from=pins+fallback*a->count;
            if (!ready[fallback]) {
                status=endpoints(g,m,start,origin,0,fallback,from);
                if (status) goto done;
                ready[fallback]=1;
            }
            /* A parking endpoint is fixed. Never move it to a different
               road during recovery, even when the start needs recovery. */
            if (!fallback || car<0) {
                status=endpoints(g,end,finish,car<0 ? goal : p.point,1,fallback,to);
                if (status) break;
            }
            if (!cache) cache=calloc(CACHE_ROWS,sizeof(Matrix));
            for (;;) {
                unsigned best;
                status=shortest(g,start,finish,from,to,&q,cache,&best);
                if (status) break;
                int missing=0;
                for (unsigned i=best;i!=NONE;i=q.labels[i].parent)
                    if (!installed(g,g->owner[i])) missing=1;
                if (missing) continue;
                if (car>=0 && to[best-z->first].node!=(unsigned)car) {
                    status=BORDER_DISCONNECTED;
                    break;
                }
                status=trace(g,m,end,goal,start,from,to,q.labels,best,result);
                if (!status) {
                    (*result)->parking=p;
                    (*result)->walk_dm=walk_dm;
                }
                break;
            }
            if (status!=BORDER_DISCONNECTED) break;
        }
        if (car<0 || (status!=BORDER_DISCONNECTED && status!=BORDER_OFFROAD)) break;
    }
done:
    free(cache);
    free(q.labels);
    free(q.heap);
    free(pins);
    return status;
}

int border_plan(const Map *m,Point origin,const char *target,Point goal,
                const Catalog *catalog,unsigned mode,unsigned parking,BorderTrip **result)
{
    *result=NULL;
    char source[32],path[MAP_PATH];
    Map end;
    if (!border_area(m,source) || !border_path(target,path) || !map_probe(&end,path))
        return BORDER_MISSING;
    Network g={0};
    int status=read_network(&g,mode,source);
    if (!status) {
        int start=area_index(&g,source),finish=area_index(&g,target);
        if (start<0 || finish<0 || (start==finish && !g.ferries)) status=BORDER_MISSING;
        else status=plan(&g,m,origin,&end,goal,catalog,start,finish,
                         mode==CAR ? parking : PARK_OFF,result);
    }
    release(&g);
    if (!status) {
        BorderTrip *t=*result;
        Route route={0};
        status=border_route(&end,t->legs+t->count-1,mode,&route);
        if (!status && mode==CAR && !parking_found(t->parking.status)) {
            Point drop=t->legs[t->count-1].finish;
            Route *walk=route_continuation(&end,drop,goal);
            if (walk) {
                t->walk_dm=walk->dm;
                route_free(walk);
                free(walk);
            } else if (hypot(drop.x-goal.x,drop.y-goal.y)>RECOVERY_METRES) status=BORDER_OFFROAD;
        }
        if (!status) {
            uint32_t suffix=route.dm;
            for (unsigned i=t->count-1;i>0;--i) {
                uint32_t dm=t->legs[i-1].onward_dm;
                t->legs[i-1].onward_dm=suffix;
                if (dm>UINT32_MAX-suffix) { status=BORDER_INVALID; break; }
                suffix+=dm;
            }
        }
        route_free(&route);
        if (status) { free(t); *result=NULL; }
    }
    region_close_roads(&end);
    return status;
}
