/* Part of region_route.c. TRN1 describes stop patterns. SCH1 adds dated trips.
   A round adds one ride. Between rides the same platform is free to reuse.
   A change of platform requires a verified path on the current foot graph. */
enum {
    RAIL_ROUNDS=4, RAIL_NEAR=12, RAIL_KINDS=5, RAIL_PER_TYPE=4,
    RAIL_MAX_FILE=16*1024*1024, RAIL_PAGE=2048, RAIL_CACHE=131072,
    WALK_RADIUS=400, WALK_LIMIT=650, WALK_SNAP=75, WALK_BUCKETS=8192,
    WALK_TRIES=6, WALK_CAP=WALK_TRIES*(RAIL_ROUNDS-1),
    WALK_DM_PER_SECOND=13, RAIL_CLOSED=128 /* temporary flag, never valid on disk */
};
typedef struct { Point p; uint32_t name; } RailStation;
typedef struct { uint32_t first; uint16_t count; uint8_t kind,flags; uint32_t label,id; } RailLine;
typedef struct { uint16_t station,flags; uint32_t metres,seconds; } RailCall;
typedef struct { uint32_t version,stations,lines,calls,strings; } RailHeader;
typedef struct { uint32_t first,last; } RailWindow;
typedef struct {
    uint32_t *data;
    RailWindow *windows;
    RailCall *calls;
    uint32_t *service; /* Optional RLT1 v2 calendar for each train. */
    unsigned lines,base,count,day[3],active,shift;
} RailClock;
typedef struct {
    RailHeader h;
    RailClock clock;
    unsigned start,speed;
    unsigned reserve; /* Transfer margin in the same units as walk costs. */
    struct Schedule *schedule;
    RailStation *s;
    RailLine *l;
    RailCall *c;
    MapStream *file;
    unsigned call_offset, text_offset, capacity, first, length;
} RailData;
typedef struct {
    uint32_t cost;
    uint16_t line,enter,leave,previous;
    uint32_t board; /* Relative departure in seconds + 1, or zero for estimates. */
} RailLabel;
typedef struct { unsigned station,node,distance,cost; } RailAccess;
typedef struct { unsigned cost,from; } Boarding;
typedef struct { unsigned from,to,cost; Route path; } Walk;
typedef struct {
    uint16_t *head,*next;
    Walk walks[WALK_CAP];
    unsigned count;
} Transfers;
typedef struct {
    RailLabel legs[RAIL_ROUNDS];
    RailAccess in,out;
    unsigned rounds,cost;
} TransitPlan;
_Static_assert(sizeof(RailStation)==12 && sizeof(RailLine)==16 && sizeof(RailCall)==12,"Invalid TRN1 layout");

static int line_allowed(const RailLine *l,unsigned mode,unsigned flags)
{
    return !(l->flags&RAIL_CLOSED) && (flags & (ROUTE_METRO<<(l->kind-1))) &&
           (mode==FOOT || (l->kind<=2 && (l->flags&1)));
}

static int valid_stop(RailCall c,unsigned mode,unsigned action)
{
    return (c.flags&action) && (mode==FOOT || !(c.flags&4));
}

/* Normally only the selected journey needs names. Keep them on the stick. */
static int rail_string(RailData *d,uint32_t offset,char *dest,unsigned cap)
{
    if (offset>=d->h.strings) return 0;
    unsigned n=d->h.strings-offset;
    if (n>cap) n=cap;
    return !mapio_seek(d->file,d->text_offset+offset,SEEK_SET) &&
        mapio_read(dest,1,n,d->file)==n && map_valid_name(dest,n);
}

/* Different feeds use e.g. т1 and Т1 for the same service. Fold case in
   ASCII and Russian, retaining letters that distinguish 4 from 4А. */
static void rail_fold(char *ref)
{
    for (unsigned char *p=(unsigned char *)ref;*p;p++) {
        if (*p>='A' && *p<='Z') *p+='a'-'A';
        else if (*p==0xd0 && p[1]>=0x90 && p[1]<=0xaf) {
            if (p[1]<0xa0) p[1]+=32;
            else { *p=0xd1; p[1]-=32; }
            ++p;
        } else if (*p==0xd0 && p[1]==0x81) { *p++=0xd1; *p=0x91; }
    }
}

/* RLT1 stores one or two train numbers in the two halves of label.
   Parse the small rule set once, not the thousands of individual trips. */
static uint32_t rail_train_key(const char *ref)
{
    char *end;
    if (*ref<'1' || *ref>'9') return 0;
    unsigned long first=strtoul(ref,&end,10);
    if (first>65535) return 0;
    if (!*end) return (uint32_t)first;
    if (*end!='/' || end[1]<'1' || end[1]>'9') return 0;
    unsigned long last=strtoul(end+1,&end,10);
    return *end || last>65535 ? 0 : (uint32_t)first | (uint32_t)last<<16;
}

/* A TRN1 train ref can have three numbers, or use ';' instead of '/'. */
static int rail_ref_matches(const char *ref,const LineClosure *rule,uint32_t number)
{
    if (!strcmp(ref,rule->line)) return 1;
    if (!number || number>65535) return 0;
    size_t n=strlen(rule->line);
    while (*ref) {
        size_t len=strcspn(ref,"/;");
        if (len==n && !memcmp(ref,rule->line,n)) return 1;
        ref+=len;
        if (*ref) ++ref;
    }
    return 0;
}

/* Mark all matching directions and patterns after joining SCH1/RLT1.
   Both stop selection and every transfer round consult line_allowed.
   Indices and stop offsets must stay unchanged for the clock overlays. */
static int rail_closures(const Map *m,RailData *d,unsigned flags)
{
    LineClosure rules[MAX_MAP_RULES];
    int count=map_line_closures(m,rules,MAX_MAP_RULES);
    if (!count) return 1;
    if (count<0 || count>MAX_MAP_RULES) return 0;
    unsigned all=0,check=0,diameters=0;
    uint32_t numbers[MAX_MAP_RULES]={0};
    for (int j=0;j<count;j++) {
        LineClosure *r=rules+j;
        if (!r->kind || r->kind>RAIL_KINDS || !map_valid_name(r->line,sizeof r->line)) return 0;
        unsigned bit=ROUTE_METRO<<(r->kind-1);
        if (!(flags&bit)) continue;
        if (!strcmp(r->line,"*")) { all|=bit; continue; }
        check|=bit;
        rail_fold(r->line);
        if (r->kind==2) {
            if (r->line[0]=='d' && r->line[1]>='1' && r->line[1]<='4' && !r->line[2])
                diameters|=1u<<(r->line[1]-'0');
            else numbers[j]=rail_train_key(r->line);
        }
    }
    if (!(all|check)) return 1;
    /* Labels are pooled in export order. Avoid a Memory Stick seek per
       direction when a busy surface network has a temporary restriction. */
    enum { BLOCK=2048, REF=sizeof(rules[0].line) };
    char page[BLOCK+REF-1];
    unsigned base=0,end=0;
    for (unsigned i=0;i<d->h.lines;i++) {
        RailLine *l=d->l+i;
        unsigned bit=ROUTE_METRO<<(l->kind-1);
        if (all&bit) { l->flags|=RAIL_CLOSED; continue; }
        if (!(check&bit) || (i<d->clock.lines && d->clock.data[i]==UINT32_MAX)) continue;
        if (d->clock.data && i>=d->clock.base) {
            if (diameters&(1u<<l->id)) l->flags|=RAIL_CLOSED;
            for (int j=0;j<count;j++) {
                uint32_t n=numbers[j];
                if (n && (n==l->label || n==(l->label&65535) || n==(l->label>>16)))
                    l->flags|=RAIL_CLOSED;
            }
            continue;
        }
        unsigned offset=l->label;
        if (offset<base || offset>=end) {
            unsigned bytes=d->h.strings-offset;
            if (bytes>sizeof page) bytes=sizeof page;
            if (mapio_seek(d->file,d->text_offset+offset,SEEK_SET) ||
                mapio_read(page,1,bytes,d->file)!=bytes) return 0;
            base=offset;
            end=base+BLOCK;
        }
        unsigned size=d->h.strings-offset;
        if (size>REF) size=REF;
        char ref[REF];
        memcpy(ref,page+(offset-base),size);
        if (!map_valid_name(ref,size)) { l->flags|=RAIL_CLOSED; continue; }
        rail_fold(ref);
        for (int j=0;j<count;j++)
            if (l->kind==rules[j].kind && rail_ref_matches(ref,rules+j,numbers[j])) {
                l->flags|=RAIL_CLOSED;
                break;
            }
    }
    return 1;
}

/* Read most regional call tables in one sequential block. A larger table
   uses a small moving window, including on machines low on free heap. */
static const RailCall *rail_call(RailData *d,unsigned i)
{
    if (i>=d->h.calls) return i-d->h.calls<d->clock.count ? d->clock.calls+(i-d->h.calls) : NULL;
    if (i-d->first>=d->length) {
        unsigned first=i-i%d->capacity;
        unsigned n=d->h.calls-first;
        if (n>d->capacity) n=d->capacity;
        d->length=0;
        if (mapio_seek(d->file,d->call_offset+first*sizeof(RailCall),SEEK_SET) ||
            mapio_read(d->c,sizeof(RailCall),n,d->file)!=n) return NULL;
        d->first=first;
        d->length=n;
    }
    return d->c+(i-d->first);
}

static int rail_load(RailData *d,MapStream *f)
{
    char magic[4];
    RailHeader *h=&d->h;
    d->file=f;
    if (mapio_read(magic,1,4,f)!=4 || memcmp(magic,"TRN1",4) ||
        mapio_read(h,sizeof(*h),1,f)!=1 || h->version!=1 || !h->stations || !h->lines ||
        h->stations>65535 || h->lines>65535 || !h->calls || h->calls>1000000 ||
        !h->strings || h->strings>RAIL_MAX_FILE) return 0;
    unsigned bytes=12*h->stations+16*h->lines;
    d->call_offset=24+bytes;
    d->text_offset=d->call_offset+12*h->calls;
    unsigned size=d->text_offset+h->strings;
    if (size>RAIL_MAX_FILE+24 || mapio_seek(f,0,SEEK_END) || mapio_tell(f)!=(long)size ||
        mapio_seek(f,24,SEEK_SET)) return 0;
    d->s=malloc(bytes);
    if (!d->s || mapio_read(d->s,1,bytes,f)!=bytes) return 0;
    d->l=(RailLine *)(d->s+h->stations);
    for (unsigned i=0;i<h->stations;i++) {
        Point p=d->s[i].p;
        if (p.x < -WIDE_HALF || p.x>=WIDE_HALF || p.y < -WIDE_HALF || p.y>=WIDE_HALF ||
            d->s[i].name>=h->strings) return 0;
    }
    unsigned at=0;
    for (unsigned i=0;i<h->lines;i++) {
        RailLine *l=&d->l[i];
        if (l->first!=at || l->count<2 || l->count>h->calls-at || l->label>=h->strings ||
            !l->kind || l->kind>RAIL_KINDS || (l->flags&~15)) return 0;
        at+=l->count;
    }
    if (at!=h->calls) return 0;
    if (h->calls<=RAIL_CACHE) {
        d->capacity=h->calls;
        d->c=malloc(d->capacity*sizeof(*d->c));
    }
    if (!d->c) {
        d->capacity=RAIL_PAGE;
        d->c=malloc(d->capacity*sizeof(*d->c));
    }
    return !!d->c;
}

static int rail_usable(RailData *d,unsigned mode,unsigned flags,uint16_t *usable)
{
    int boarding=0;
    for (unsigned i=0;i<d->h.lines;i++) {
        RailLine *l=&d->l[i];
        if (!line_allowed(l,mode,flags) || (i<d->clock.lines && d->clock.data[i]==UINT32_MAX)) continue;
        if (d->clock.service && i>=d->clock.base &&
            !((d->clock.service[i-d->clock.base]>>d->clock.shift)&7)) continue;
        unsigned bit=1u<<(l->kind-1);
        for (unsigned j=0;j<l->count;j++) {
            const RailCall *c=rail_call(d,l->first+j);
            if (!c || c->station>=d->h.stations || (c->flags&~7) || c->metres>2000000 ||
                (l->first<d->h.calls && (c->seconds>86400 ||
                 (j+1<l->count && (!c->metres || !c->seconds))))) return 0;
            if (valid_stop(*c,mode,1)) { usable[c->station]|=bit; boarding=1; }
            if (valid_stop(*c,mode,2)) usable[c->station]|=bit<<RAIL_KINDS;
        }
    }
    return boarding ? 1 : -1;
}

static unsigned rail_distance(Point a,Point b)
{
    float x=(float)(a.x-b.x),y=(float)(a.y-b.y);
    return (unsigned)(sqrtf(x*x+y*y)*10+0.5f);
}

/* Retain a bounded number of access walks per service. Use CH costs in
   both directions, including turn and road exclusions. A platform may
   connect to an eligible road only inside the ordinary snap radius. */
static unsigned rail_access(RailData *d,const Map *m,unsigned mode,uint32_t endpoint,
                            unsigned flags,int end,const uint16_t *usable,RailAccess *access)
{
    Point pin=region_node(m,mode,endpoint);
    unsigned count=0;
    for (unsigned kind=1;kind<=RAIL_KINDS;kind++) {
        unsigned bit=1u<<(kind-1);
        if (!(flags&(bit*ROUTE_METRO))) continue;
        unsigned take=kind<=2 ? 3 : RAIL_PER_TYPE;
        unsigned limit=kind>2 ? 20000u : mode==FOOT ? 120000u : 300000u;
        RailAccess list[RAIL_NEAR];
        unsigned n=0;
        for (unsigned s=0;s<d->h.stations;s++) {
            if (!(usable[s]&(bit<<(end*RAIL_KINDS)))) continue;
            unsigned dist=rail_distance(d->s[s].p,pin);
            if (dist>limit) continue;
            unsigned j=n;
            while (j && list[j-1].distance>dist) {
                if (j<RAIL_NEAR) list[j]=list[j-1];
                --j;
            }
            if (j<RAIL_NEAR) list[j]=(RailAccess){s,0,dist,0};
            if (n<RAIL_NEAR) ++n;
        }
        unsigned selected=0;
        for (unsigned j=0;j<n && selected<take;j++) {
            unsigned s=list[j].station;
            unsigned k=0;
            while (k<count && access[k].station!=s) ++k;
            if (k<count) { ++selected; continue; }
            Point p=d->s[s].p;
            int id=region_nearest(m,p,mode,!end,SNAP_METRES);
            if (id<0) continue;
            Reach r={0};
            int ok=road_query(m,end?(uint32_t)id:endpoint,end?endpoint:(uint32_t)id,mode,
                              end?&p:NULL,end?NULL:&p,SNAP_METRES,NULL,&r);
            if (ok!=1) continue;
            unsigned gap=rail_distance(p,region_node(m,mode,r.node));
            if (gap<=10*SNAP_METRES && r.cost<UINT32_MAX-3*gap) {
                access[count++]=(RailAccess){s,r.node,gap,r.cost+gap*((flags&ROUTE_SHORTEST)||mode==FOOT?1:3)};
                ++selected;
            }
        }
    }
    return count;
}

/* A 512 m grid bounds the transfer search to nine buckets per reachable
   stop. Membership is restricted to stations where boarding is allowed. */
static unsigned walk_bucket(unsigned x,unsigned y)
{
    return (x*2654435761u+y*2246822519u)&(WALK_BUCKETS-1);
}

static int walk_grid(Transfers *t,const RailData *d,const uint16_t *usable)
{
    t->head=calloc(WALK_BUCKETS+d->h.stations,sizeof(uint16_t));
    if (!t->head) return 0;
    t->next=t->head+WALK_BUCKETS;
    for (unsigned i=0;i<d->h.stations;i++) {
        if (!(usable[i]&((1u<<RAIL_KINDS)-1))) continue;
        Point p=d->s[i].p;
        unsigned b=walk_bucket((p.x+WIDE_HALF)>>9,(p.y+WIDE_HALF)>>9);
        t->next[i]=t->head[b];
        t->head[b]=(uint16_t)(i+1);
    }
    return 1;
}

static Walk *walk_lookup(Transfers *t,unsigned a,unsigned b)
{
    for (unsigned j=0;j<t->count;j++)
        if (t->walks[j].from==a && t->walks[j].to==b) return t->walks+j;
    return NULL;
}

/* Include the whole walk and then the user's buffer. Preserve the old
   one-minute floor between timed rides even with no extra buffer. */
static unsigned transfer_cost(const RailData *d,const RailLabel *from,unsigned walk)
{
    if (walk>UINT32_MAX-d->reserve) return UINT32_MAX;
    unsigned cost=walk+d->reserve;
    unsigned floor=from->board ? 60*d->speed : 0;
    return cost<floor ? floor : cost;
}

/* Straight-line costs are optimistic guesses for the search only. Never
   put one in a route. After reconstructing candidates we price their walk
   on MCZ2, blacklist disconnected pairs and run the rounds again. */
static void transfers_to(const RailData *d,Transfers *t,const RailLabel *prev,
                         Boarding *boarding,unsigned best)
{
    /* Timed services have minute precision. Two vehicles at the same
       printed minute are not a guaranteed connection. Access to the
       first vehicle is independent of this interchange allowance. */
    for (unsigned i=0;i<d->h.stations;i++) {
        unsigned cost=prev[i].cost;
        unsigned wait=transfer_cost(d,prev+i,0);
        boarding[i]=(Boarding){cost>UINT32_MAX-wait ? UINT32_MAX : cost+wait,i};
    }
    if (!t->head) return;
    for (unsigned i=0;i<d->h.stations;i++) {
        unsigned cost=prev[i].cost;
        if (cost>=best) continue;
        Point p=d->s[i].p;
        int x=(p.x+WIDE_HALF)>>9,y=(p.y+WIDE_HALF)>>9;
        for (int v=y-1;v<=y+1;++v) for (int u=x-1;u<=x+1;++u) {
            unsigned k=t->head[walk_bucket(u,v)];
            while (k) {
                unsigned j=k-1;
                k=t->next[j];
                if (cost>=boarding[j].cost) continue;
                Point q=d->s[j].p;
                int dx=q.x-p.x,dy=q.y-p.y;
                if (abs(dx)>WALK_RADIUS || abs(dy)>WALK_RADIUS ||
                    dx*dx+dy*dy>WALK_RADIUS*WALK_RADIUS) continue;
                unsigned gap=rail_distance(p,q);
                if (gap>=boarding[j].cost-cost) continue;
                Walk *w=walk_lookup(t,i,j);
                if (w) gap=w->cost;
                gap=transfer_cost(d,prev+i,gap);
                if (gap<boarding[j].cost-cost) boarding[j]=(Boarding){cost+gap,i};
            }
        }
    }
}

#include "timetable.inc"
#include "rail_clock.inc"

static int rail_scan(RailData *d,unsigned mode,unsigned flags,const Boarding *prev,
                     RailLabel *next,unsigned best,int changing)
{
    static const unsigned wait_seconds[]={0,180,480,300,240,300};
    unsigned speed=mode==FOOT ? 13 : 50;
    for (unsigned i=0;i<d->h.lines;i++) {
        const RailLine *l=d->l+i;
        if (!line_allowed(l,mode,flags) || (i<d->clock.lines && d->clock.data[i]==UINT32_MAX)) continue;
        if (d->clock.data && i>=d->clock.base) {
            if (!train_scan(d,i,prev,next,best)) return 0;
            continue;
        }
        if (i<d->clock.lines && d->clock.data[i]) {
            if (!window_scan(d,i,mode,prev,next,best,changing)) return 0;
            continue;
        }
        if (d->schedule && i>=d->schedule->h.first) {
            if (!timed_scan(d,i,prev,next,best)) return 0;
            continue;
        }
        unsigned wait=flags&ROUTE_SHORTEST ? 0 : wait_seconds[l->kind]*speed;
        /* An estimated wait already covers part or all of the minimum.
           Only charge the excess on top of the buffered boarding time. */
        if (changing) wait=wait>d->reserve ? wait-d->reserve : 0;
        uint64_t riding=UINT32_MAX;
        unsigned board=0,previous=0;
        for (unsigned j=0;j<l->count;j++) {
            const RailCall *c=rail_call(d,l->first+j);
            if (!c || c->station>=d->h.stations) return 0;
            RailLabel *target=next+c->station;
            if (riding<best && riding<target->cost && valid_stop(*c,mode,2))
                *target=(RailLabel){(uint32_t)riding,i,board,j,previous,0};
            const Boarding *b=prev+c->station;
            if (b->cost<best && (uint64_t)b->cost+wait<riding && valid_stop(*c,mode,1)) {
                riding=(uint64_t)b->cost+wait;
                board=j;
                previous=b->from;
            }
            riding+=flags&ROUTE_SHORTEST ? 10*c->metres : speed*c->seconds;
        }
    }
    return 1;
}

/* Release the round labels before allocating a CH search, keeping the
   peak small even on maps with tens of thousands of platforms. */
static int transit_search(RailData *d,unsigned mode,unsigned flags,Transfers *walk,
                          RailAccess *in,unsigned nin,RailAccess *out,unsigned nout,
                          TransitPlan *plan)
{
    unsigned n=d->h.stations;
    RailLabel *labels=malloc(n*(RAIL_ROUNDS+1)*sizeof(*labels));
    Boarding *prev=malloc(n*sizeof(*prev));
    unsigned rounds=0,exit=0;
    int found=-1;
    if (!labels || !prev) goto done;
    memset(labels,255,n*(RAIL_ROUNDS+1)*sizeof(*labels));
    for (unsigned i=0;i<nin;i++) labels[in[i].station].cost=in[i].cost;
    for (unsigned r=1;r<=RAIL_ROUNDS;r++) {
        RailLabel *next=labels+n*r;
        if (r==1) {
            for (unsigned i=0;i<n;i++) prev[i]=(Boarding){labels[i].cost,i};
        } else transfers_to(d,walk,next-n,prev,plan->cost);
        if (!rail_scan(d,mode,flags,prev,next,plan->cost,r>1)) goto done;
        for (unsigned j=0;j<nout;j++) {
            uint64_t cost=(uint64_t)next[out[j].station].cost+out[j].cost;
            if (cost<plan->cost) {plan->cost=(uint32_t)cost; rounds=r; exit=j;}
        }
    }
    if (!rounds) { found=0; goto done; }
    plan->rounds=rounds;
    plan->out=out[exit];
    unsigned station=plan->out.station;
    for (unsigned r=rounds;r;r--) {
        RailLabel leg=labels[r*n+station];
        if (leg.line>=d->h.lines || leg.enter>=leg.leave ||
            leg.leave>=d->l[leg.line].count || leg.previous>=n) goto done;
        plan->legs[r-1]=leg;
        station=leg.previous;
    }
    for (unsigned i=0;i<nin;i++) {
        if (in[i].station==station) {
            plan->in=in[i];
            found=1;
            break;
        }
    }
done:
    free(prev);
    free(labels);
    return found;
}

static Walk *walk_check(Transfers *t,const Map *m,const RailData *d,unsigned a,unsigned b)
{
    Walk *w=walk_lookup(t,a,b);
    if (w || t->count>=WALK_CAP) return w;
    w=t->walks+t->count++;
    *w=(Walk){.from=a,.to=b,.cost=UINT32_MAX};
    Point p=d->s[a].p,q=d->s[b].p;
    int start=region_nearest(m,p,FOOT,0,WALK_SNAP);
    int end=region_nearest(m,q,FOOT,1,WALK_SNAP);
    Route *r=&w->path;
    if (start<0 || end<0 || road_path(m,start,end,FOOT,&p,&q,WALK_SNAP,r)!=1) return w;
    unsigned first=rail_distance(p,r->points[0]),last=rail_distance(q,r->points[r->count-1]);
    if (first<=10*WALK_SNAP && last<=10*WALK_SNAP && r->dm<=10*WALK_LIMIT &&
        r->dm+first+last<=10*WALK_LIMIT && r->cost<UINT32_MAX-first-last) {
        w->cost=r->cost+first+last;
    } else route_free(r);
    return w;
}

static int verify_changes(TransitPlan *p,Transfers *walk,const Map *m,RailData *d)
{
    /* A real path may cost more than the initial straight-line estimate.
       Slack before a departure absorbs the difference, but a missed bus
       invalidates this candidate. The next search knows the actual walk. */
    int64_t change=0;
    for (unsigned i=1;i<p->rounds;++i) {
        RailLabel *leg=p->legs+i;
        const RailCall *stop=rail_call(d,d->l[leg->line].first+leg->enter);
        if (!stop || stop->station>=d->h.stations) return 0;
        unsigned a=leg->previous,b=stop->station;
        const RailLabel *prior=&p->legs[i-1];
        unsigned walk_cost=transfer_cost(d,prior,0);
        if (a!=b) {
            Walk *w=walk_lookup(walk,a,b);
            if (!w) {
                w=walk_check(walk,m,d,a,b);
                if (!w || w->cost==UINT32_MAX) return 0;
                unsigned estimate=rail_distance(d->s[a].p,d->s[b].p);
                change+=(int64_t)transfer_cost(d,prior,w->cost)-transfer_cost(d,prior,estimate);
            }
            if (w->cost==UINT32_MAX) return 0;
            walk_cost=transfer_cost(d,prior,w->cost);
        }
        if (leg->board) {
            /* A frequency-based wait starts at the actual platform arrival.
               Unlike a fixed departure, it cannot absorb a longer transfer. */
            if (change && leg->line<d->clock.lines) return 0;
            uint64_t ready=(uint64_t)p->legs[i-1].cost+walk_cost;
            if (ready>(leg->board-1)*d->speed) return 0;
            change=0;
        } else {
            int64_t adjusted=leg->cost+change;
            if (adjusted<0 || adjusted>=UINT32_MAX) return 0;
            leg->cost=(unsigned)adjusted;
        }
    }
    int64_t score=p->cost+change;
    if (score<0 || score>=UINT32_MAX) return 0;
    p->cost=(uint32_t)score;
    return 1;
}

static void copy_walk(Route *out,unsigned pos,const Route *walk)
{
    memcpy(out->ids+pos,walk->ids,walk->count*sizeof(uint32_t));
    memcpy(out->points+pos,walk->points,walk->count*sizeof(Point));
}

static int rail_join(const Map *m,unsigned mode,uint32_t start,uint32_t goal,RailData *d,
                     const TransitPlan *plan,Transfers *walk,Route *out)
{
    unsigned rounds=plan->rounds;
    const Route *connection[RAIL_ROUNDS]={0};
    unsigned station=plan->in.station,extras=1;
    for (unsigned i=0;i<rounds;i++) {
        RailLabel leg=plan->legs[i];
        extras+=leg.leave-leg.enter;
        const RailCall *stop=rail_call(d,d->l[leg.line].first+leg.enter);
        if (!stop || stop->station>=d->h.stations) return 0;
        if (leg.previous!=stop->station) {
            Walk *w=walk_lookup(walk,leg.previous,stop->station);
            if (!i || !w || !w->path.count || w->cost==UINT32_MAX) return 0;
            connection[i]=&w->path;
            extras+=w->path.count+1;
        }
    }
    Route a={0},z={0},result={0};
    int ok=0;
    if (road_path(m,start,plan->in.node,mode,NULL,NULL,0,&a)!=1 ||
        road_path(m,plan->out.node,goal,mode,NULL,NULL,0,&z)!=1) goto done;
    if (a.count+z.count+extras>CAP) goto done;
    result.count=a.count+z.count+extras;
    result.ids=malloc(result.count*sizeof(uint32_t));
    result.points=malloc(result.count*sizeof(Point));
    result.rides=calloc(1,rounds*sizeof(RailRide)+result.count*sizeof(float));
    if (!result.ids || !result.points || !result.rides) goto done;
    float *scales=(float *)(result.rides+rounds);
    result.ride_count=rounds;
    result.cost=plan->cost;
    copy_walk(&result,0,&a);
    unsigned pos=a.count;
    for (unsigned i=0;i<rounds;i++) {
        RailRide *ride=&result.rides[i];
        RailLabel l=plan->legs[i];
        RailLine line=d->l[l.line];
        if (l.previous!=station) goto done;
        const RailCall *call=rail_call(d,line.first+l.enter);
        if (!call || call->station>=d->h.stations) goto done;
        station=call->station;
        if (connection[i]) {
            copy_walk(&result,pos,connection[i]);
            pos+=connection[i]->count;
        }
        if (l.board) {
            unsigned ready=i ? plan->legs[i-1].cost : plan->in.cost;
            if (connection[i]) ready+=walk_lookup(walk,l.previous,station)->cost;
            unsigned seconds=(ready+d->speed-1)/d->speed;
            if (seconds>l.board-1) goto done;
            ride->scheduled=l.line<d->clock.lines ? 2 : 1;
            ride->departure=d->start+l.board-1;
            ride->arrival=d->start+l.cost/d->speed;
            /* Display all time on the platform, including the reserve. */
            ride->wait=l.board-1-seconds;
            if (i && ride->wait*d->speed<d->reserve) goto done;
        }
        ride->type=line.kind;
        ride->first=pos-1;
        ride->scales=scales+ride->first;
        if (!i || connection[i]) {
            result.ids[pos]=0;
            result.points[pos++]=d->s[station].p;
        }
        if (d->clock.data && l.line>=d->clock.base) {
            unsigned a=line.label&65535,b=line.label>>16;
            char number[20];
            if (b) snprintf(number,sizeof(number),"%u/%u",a,b);
            else snprintf(number,sizeof(number),"%u",a);
            if (line.id) snprintf(ride->line,sizeof(ride->line),"D%u %s",(unsigned)line.id,number);
            else snprintf(ride->line,sizeof(ride->line),"%s",number);
        } else if (!rail_string(d,line.label,ride->line,sizeof(ride->line))) goto done;
        if (!rail_string(d,d->s[station].name,ride->name,sizeof(ride->name))) goto done;
        for (unsigned j=l.enter+1;j<=l.leave;j++) {
            unsigned metres=call->metres;
            call=rail_call(d,line.first+j);
            if (!call || call->station>=d->h.stations) goto done;
            station=call->station;
            result.ids[pos]=0;
            result.points[pos]=d->s[station].p;
            double dx=result.points[pos].x-result.points[pos-1].x;
            double dy=result.points[pos].y-result.points[pos-1].y;
            if (!dx && !dy) goto done;
            scales[pos-1]=(float)(metres/sqrt(dx*dx+dy*dy));
            pos++;
        }
        if (!rail_string(d,d->s[station].name,ride->to,sizeof(ride->to))) goto done;
        ride->last=pos-1+(i+1==rounds || connection[i+1]!=NULL);
    }
    if (pos+z.count!=result.count || station!=plan->out.station) goto done;
    copy_walk(&result,pos,&z);
    double metres=0;
    for (unsigned j=1;j<result.count;j++) {
        double x=result.points[j].x-result.points[j-1].x,y=result.points[j].y-result.points[j-1].y;
        metres+=sqrt(x*x+y*y)*route_scale(&result,j-1);
    }
    if (metres>UINT32_MAX/10.0) goto done;
    result.dm=(uint32_t)(10*metres+0.5);
    index_geometry(&result);
    route_free(out);
    *out=result;
    ok=1;
done:
    if (!ok) route_free(&result);
    route_free(&a);
    route_free(&z);
    return ok;
}

static int rail_plan(const Map *m,unsigned mode,uint32_t start,uint32_t goal,Route *out)
{
    unsigned flags=map_options(mode);
    out->transit_status=TRANSIT_NONE;
    if (!(flags&ROUTE_TRANSIT_MASK) || (mode!=FOOT && mode!=BIKE) || start==goal) return 0;
    MapStream *f=NULL;
    RailData d={0};
    Schedule timetable={0};
    int clock_ok=!(flags&ROUTE_SHORTEST) && map_departure(&timetable.date,&timetable.start);
    int requested=mode==FOOT && clock_ok && (flags&ROUTE_SURFACE_MASK);
    if (requested) {
        MapStream *times=map_file(m,"schedule.bin");
        if (times) {
            f=map_file(m,"scheduled.bin");
            if (f && rail_load(&d,f) && timetable_load(&timetable,&d,m,times)) {
                d.schedule=&timetable;
            } else {
                if (f) mapio_close(f);
                free(d.s);
                free(d.c);
                free(timetable.cal);
                d=(RailData){0};
                f=NULL;
            }
            mapio_close(times);
        }
    }
    Transfers walk={0};
    uint16_t *usable=NULL;
    int success=0,reason=TRANSIT_ERROR;
    if (!f) {
        f=map_file(m,"transit.bin");
        if (!f) { reason=TRANSIT_NO_DATA; goto done; }
        if (!rail_load(&d,f)) goto done;
    }
    d.speed=mode==FOOT ? WALK_DM_PER_SECOND : 50;
    d.start=timetable.start;
    if (clock_ok && (flags&ROUTE_RAIL_MASK)) {
        MapStream *rail=map_file(m,"railtime.bin");
        if (rail) {
            requested=1;
            rail_clock_load(&d,rail,timetable.date);
            mapio_close(rail);
        }
    }
    if (mode==FOOT && (d.schedule || d.clock.data))
        d.reserve=map_transfer_minutes()*60*d.speed;
    if (!rail_closures(m,&d,flags)) goto done;
    usable=calloc(d.h.stations,sizeof(*usable));
    if (!usable) goto done;
    int available=rail_usable(&d,mode,flags,usable);
    if (!available) goto done;
    if (available<0) { reason=TRANSIT_NO_LINES; goto done; }
    RailAccess from[RAIL_KINDS*RAIL_PER_TYPE],to[RAIL_KINDS*RAIL_PER_TYPE];
    unsigned nfrom=rail_access(&d,m,mode,start,flags,0,usable,from);
    if (!nfrom) { reason=TRANSIT_NO_START; goto done; }
    unsigned nto=rail_access(&d,m,mode,goal,flags,1,usable,to);
    if (!nto) { reason=TRANSIT_NO_END; goto done; }
    if (mode==FOOT) walk_grid(&walk,&d,usable);
    TransitPlan best={.cost=out->count ? out->cost : UINT32_MAX};
    /* A bounded search cannot prove no other ride exists. Report the
       actual comparison used, rather than promising a faster alternative. */
    reason=flags&ROUTE_SHORTEST ? TRANSIT_NOT_SHORTER : TRANSIT_NOT_FASTER;
    for (unsigned attempt=0;attempt<WALK_TRIES;++attempt) {
        TransitPlan test={.cost=best.cost};
        int found=transit_search(&d,mode,flags,&walk,from,nfrom,to,nto,&test);
        if (found<0) { reason=TRANSIT_ERROR; break; }
        if (!found) break;
        unsigned estimate=test.cost;
        if (!verify_changes(&test,&walk,m,&d)) { reason=TRANSIT_NO_TRANSFER; continue; }
        if (test.cost<best.cost) best=test;
        if (test.cost<=estimate) break;
    }
    if (best.rounds) {
        success=rail_join(m,mode,start,goal,&d,&best,&walk,out);
        if (!success) reason=TRANSIT_ERROR;
    }
done:
    if (!success && out->count) out->transit_status=reason;
    for (unsigned i=0;i<walk.count;i++) route_free(&walk.walks[i].path);
    free(walk.head);
    out->timetable=d.schedule || d.clock.data ? 1 : requested ? -1 : 0;
    if (out->timetable==1) out->plan_date=timetable.date;
    free(d.clock.data);
    if (d.schedule) free(timetable.cal);
    free(d.s);
    free(d.c);
    free(usable);
    if (f) mapio_close(f);
    return success;
}
