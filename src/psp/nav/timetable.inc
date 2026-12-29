/* Part of rail.inc. SCH1 and its companion TRN1 are read-only and optional.
   No trip table or clock is kept alive across suspend or route changes. */
enum { DAY_SECONDS=86400, DM_PER_MINUTE=60*WALK_DM_PER_SECOND, MAX_TIMED_STOPS=255 };
typedef struct {
    char magic[4];
    uint32_t version,map_crc,transit_crc,lines,first,calendars,trips,bytes,crc;
} ScheduleHeader;
typedef struct { uint32_t first,last,days; } ServiceCalendar;
typedef struct { uint32_t first,offset; uint16_t count,patterns; } TimedLine;
typedef struct { uint16_t minute,calendar,pattern; } TimedTrip;
typedef struct Schedule {
    ScheduleHeader h;
    ServiceCalendar *cal;
    TimedLine *lines;
    TimedTrip *trips;
    uint8_t *profiles;
    unsigned date,start;
} Schedule;
_Static_assert(sizeof(ScheduleHeader)==40 && sizeof(ServiceCalendar)==12 &&
               sizeof(TimedLine)==12 && sizeof(TimedTrip)==6,"Invalid SCH1 layout");

static int timetable_map(const Map *m,uint32_t expected)
{
    /* The eight M5 map headers have different names, but one common WLD1. */
    char path[MAP_PATH];
    if (m->shared[0]) snprintf(path,sizeof(path),"links/%s/map.bin",m->shared);
    else if (!map_path(m,"map.bin",path)) return 0;
    MapStream *f=mapio_open(path);
    if (!f) return 0;
    uint8_t header[112];
    int ok=mapio_read(header,1,sizeof(header),f)==sizeof(header) && mapio_getc(f)==EOF &&
           !memcmp(header,"WLD1",4) && crc32(0,header,sizeof(header))==expected;
    mapio_close(f);
    return ok;
}

static int timetable_transit(RailData *d,uint32_t expected)
{
    /* The call cache is still empty. Use it as scratch, retaining the calls
       if they fit. This also verifies the block of names used by the UI. */
    uLong sum=crc32(0,(const Bytef *)"TRN1",4);
    sum=crc32(sum,(const Bytef *)&d->h,sizeof(d->h));
    sum=crc32(sum,(const Bytef *)d->s,d->call_offset-24);
    unsigned left=12*d->h.calls;
    while (left) {
        unsigned bytes=left<12*d->capacity ? left : 12*d->capacity;
        if (mapio_read(d->c,1,bytes,d->file)!=bytes) return 0;
        sum=crc32(sum,(const Bytef *)d->c,bytes);
        left-=bytes;
    }
    if (d->capacity>=d->h.calls) d->length=d->h.calls;
    uint8_t block[4096];
    left=d->h.strings;
    while (left) {
        unsigned bytes=left<sizeof(block) ? left : sizeof(block);
        if (mapio_read(block,1,bytes,d->file)!=bytes) return 0;
        sum=crc32(sum,block,bytes);
        left-=bytes;
    }
    return sum==expected;
}

/* Convert weekday masks to three bits for service yesterday, today and
   tomorrow. A bus departing at 25:00 belongs to the previous service day. */
static int timetable_load(Schedule *s,RailData *d,const Map *m,MapStream *f)
{
    ScheduleHeader *h=&s->h;
    if (mapio_read(h,sizeof(*h),1,f)!=1 || memcmp(h->magic,"SCH1",4) || h->version!=1 ||
        h->lines!=d->h.lines || h->first>=h->lines || !h->calendars || h->calendars>65535 ||
        !h->trips || h->trips>500000 || !h->bytes || h->bytes>4000000) return 0;
    unsigned n=h->lines-h->first;
    unsigned size=h->calendars*12+n*12+h->trips*6+h->bytes;
    if (size>4*1024*1024 || mapio_seek(f,0,SEEK_END) || mapio_tell(f)!=(long)(size+sizeof(*h)) ||
        mapio_seek(f,sizeof(*h),SEEK_SET) || !timetable_map(m,h->map_crc) ||
        !timetable_transit(d,h->transit_crc)) return 0;
    s->cal=malloc(size);
    if (!s->cal || mapio_read(s->cal,1,size,f)!=size ||
        crc32(0,(const Bytef *)s->cal,size)!=h->crc) return 0;
    s->lines=(TimedLine *)(s->cal+h->calendars);
    s->trips=(TimedTrip *)(s->lines+n);
    s->profiles=(uint8_t *)(s->trips+h->trips);
    int day=map_day(s->date),active=0;
    for (unsigned i=0;i<h->calendars;i++) {
        ServiceCalendar *cal=s->cal+i;
        int a=map_day(cal->first),b=map_day(cal->last);
        if (a<0 || b<a || cal->days>127) return 0;
        unsigned mask=0;
        for (int k=-1;k<=1;k++) {
            int v=day+k;
            if (v>=a && v<=b && (cal->days & (1u<<((v+5)%7)))) mask|=1u<<(k+1);
        }
        active|=mask;
        cal->days=mask;
    }
    if (!active) return 0;
    unsigned first=0,offset=0;
    for (unsigned i=0;i<n;i++) {
        const TimedLine *p=s->lines+i;
        const RailLine *l=d->l+h->first+i;
        unsigned bytes=p->patterns*(unsigned)l->count;
        if ((l->kind<3 || l->kind>5) || l->count>MAX_TIMED_STOPS ||
            !p->count || !p->patterns || p->first!=first || p->count>h->trips-first ||
            p->offset!=offset || bytes>h->bytes-offset) return 0;
        unsigned last=0;
        for (unsigned k=0;k<p->count;k++) {
            const TimedTrip *t=s->trips+first+k;
            if (t->calendar>=h->calendars || t->pattern>=p->patterns ||
                t->minute<last || t->minute>=2880) return 0;
            last=t->minute;
        }
        for (unsigned j=0;j<bytes;j+=l->count) {
            const uint8_t *v=s->profiles+offset+j;
            if (*v) return 0;
            for (unsigned k=1;k<l->count;k++) if (v[k]<v[k-1]) return 0;
        }
        first+=p->count;
        offset+=bytes;
    }
    return first==h->trips && offset==h->bytes;
}

/* Scan *trips*, not the next stop on a fictitious continuous service.
   A later departure can overtake an earlier bus. Only departures sharing
   the same running-time profile dominate each other after boarding. */
static int timed_scan(RailData *d,unsigned line,const Boarding *prev,RailLabel *next,unsigned best)
{
    const Schedule *s=d->schedule;
    const TimedLine *p=s->lines+(line-s->h.first);
    const RailLine *l=d->l+line;
    unsigned limit=DAY_SECONDS*WALK_DM_PER_SECOND;
    if (best<limit) limit=best;
    if (!limit) return 1;
    unsigned ready[MAX_TIMED_STOPS],first=l->count,earliest=limit;
    RailCall calls[MAX_TIMED_STOPS];
    for (unsigned i=0;i<l->count;i++) {
        const RailCall *c=rail_call(d,l->first+i);
        if (!c || c->station>=d->h.stations) return 0;
        calls[i]=*c;
        ready[i]=c->flags&1 ? prev[c->station].cost : UINT32_MAX;
        if (ready[i]<earliest) {
            earliest=ready[i];
            if (first==l->count) first=i;
        }
    }
    if (first+1>=l->count) return 1;
    const TimedTrip *trips=s->trips+p->first;
    const uint8_t *profiles=s->profiles+p->offset;
    for (int day=-1;day<=1;day++) {
        int base=(day*DAY_SECONDS-(int)s->start)*WALK_DM_PER_SECOND;
        if (base>=(int)limit) break;
        if (base+(trips[p->count-1].minute+255)*DM_PER_MINUTE<(int)earliest) continue;
        uint8_t boarded[256];
        unsigned cached=p->patterns<sizeof(boarded) ? p->patterns : sizeof(boarded);
        memset(boarded,255,cached);
        for (unsigned k=0;k<p->count;k++) {
            const TimedTrip *trip=trips+k;
            int dep=base+trip->minute*DM_PER_MINUTE;
            if (dep>=(int)limit) break;
            if (!(s->cal[trip->calendar].days & (1u<<(day+1)))) continue;
            const uint8_t *minutes=profiles+trip->pattern*l->count;
            if (dep+minutes[l->count-1]*DM_PER_MINUTE<(int)earliest) continue;
            unsigned end=trip->pattern<cached ? boarded[trip->pattern] : 255;
            if (end>=l->count) end=l->count-1;
            unsigned j=first;
            for (;j<end;j++) {
                int when=dep+minutes[j]*DM_PER_MINUTE;
                if (when>=0 && ready[j]<=(unsigned)when) break;
            }
            if (j>=end) continue;
            if (trip->pattern<cached) boarded[trip->pattern]=(uint8_t)j;
            unsigned board=(unsigned)(dep+minutes[j]*DM_PER_MINUTE)/WALK_DM_PER_SECOND+1;
            unsigned previous=prev[calls[j].station].from;
            for (unsigned a=j+1;a<l->count;a++) {
                unsigned arrival=(unsigned)(dep+minutes[a]*DM_PER_MINUTE);
                if (arrival>=limit) break;
                RailLabel *target=next+calls[a].station;
                if ((calls[a].flags&2) && arrival<target->cost)
                    *target=(RailLabel){arrival,line,j,a,previous,board};
            }
        }
    }
    return 1;
}
