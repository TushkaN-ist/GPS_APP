/* RLT1 is an optional, short-lived overlay. It supplies explicit commuter
   trips, plus first/last trains for each directed metro and MCC segment.
   The original TRN1 (and the bus SCH1, if active) remains usable on error. */
typedef struct {
    char magic[4];
    uint32_t version,plain_crc,scheduled_crc,first,last,lines,windows,trains,calls,crc;
} RailClockHeader;
_Static_assert(sizeof(RailClockHeader)==44,"Invalid RLT1 header");

static int rail_clock_load(RailData *d,MapStream *file,unsigned date)
{
    RailClockHeader h;
    if (mapio_read(&h,sizeof(h),1,file)!=1 || memcmp(h.magic,"RLT1",4) || (h.version!=1 && h.version!=2) ||
        h.lines>d->h.lines || !h.lines || h.windows>64000 || !h.windows ||
        h.trains>12000 || !h.trains || h.trains+d->h.lines>65535 ||
        h.calls>160000 || !h.calls) return 0;
    int today=map_day(date),from=map_day(h.first),to=map_day(h.last);
    if (from<0 || today<from || today>to || to-from>30) return 0;
    /* v2 adds one bit per service date, including the day before the
       snapshot. The last day may occupy bit 31. v1 trains run daily. */
    unsigned size=h.lines*4+h.windows*8+h.trains*(h.version==2 ? 20 : 16)+h.calls*12;
    if (mapio_seek(file,0,SEEK_END) || mapio_tell(file)!=(long)(size+sizeof(h)) ||
        mapio_seek(file,sizeof(h),SEEK_SET)) return 0;
    if (d->schedule ? d->schedule->h.transit_crc!=h.scheduled_crc :
                      !timetable_transit(d,h.plain_crc)) return 0;

    /* Keep the original line numbers, including those in SCH1. The clock
       block owns a combined line array and the new train calls. */
    unsigned prefix=d->h.lines*16;
    uint32_t *data=malloc(size+prefix);
    if (!data) return 0;
    if (mapio_read(data,1,size,file)!=size || crc32(0,(Bytef *)data,size)!=h.crc) goto bad;
    RailWindow *windows=(RailWindow *)(data+h.lines);
    uint32_t *calendar=(uint32_t *)(windows+h.windows);
    RailLine *lines=(RailLine *)(calendar+(h.version==2 ? h.trains : 0));
    RailCall *calls=(RailCall *)(lines+h.trains);
    unsigned offset=0;
    for (unsigned i=0;i<h.lines;i++) {
        const RailLine *l=d->l+i;
        if (l->kind>2) goto bad;
        if (data[i]==UINT32_MAX) { if (l->kind!=2) goto bad; continue; }
        if (!data[i]) continue;
        if (data[i]!=offset+1 || 4u*(l->count-1)>h.windows-offset) goto bad;
        offset+=4u*(l->count-1);
    }
    if (offset!=h.windows) goto bad;
    for (unsigned i=0;i<h.windows;i++) {
        const RailWindow *w=windows+i;
        if (!w->first && !w->last) continue;
        if (!w->first || w->first>=DAY_SECONDS || w->last<=w->first || w->last>=2*DAY_SECONDS) goto bad;
    }
    unsigned at=0;
    uint32_t allowed=UINT32_MAX>>(30-(to-from));
    for (unsigned i=0;i<h.trains;i++) {
        if (h.version==2 && (!calendar[i] || (calendar[i]&~allowed))) goto bad;
        RailLine *l=lines+i;
        if (l->first!=at || l->kind!=2 || l->count<2 || l->count>255 || l->count>h.calls-at ||
            l->id>4 || l->flags!=!!l->id || !(l->label&65535)) goto bad;
        unsigned prev=0;
        for (unsigned j=0;j<l->count;j++) {
            RailCall c=calls[at++];
            unsigned arr=c.seconds&65535,dep=c.seconds>>16;
            if (arr<prev || dep<arr || dep>=2880 || c.station>=d->h.stations ||
                c.flags!=(j==0 ? 1 : j+1==l->count ? 2 : 3) ||
                (j+1<l->count && (!c.metres || c.metres>85000))) goto bad;
            prev=dep;
        }
        l->first+=d->h.calls;
    }
    if (at!=h.calls) goto bad;
    memmove(lines+d->h.lines,lines,h.trains*16+h.calls*12);
    memcpy(lines,d->l,prefix);
    d->clock=(RailClock){.data=data,.windows=windows,.lines=h.lines,.base=d->h.lines,
        .calls=(RailCall *)(lines+d->h.lines+h.trains),.count=h.calls,
        .service=h.version==2 ? calendar : NULL,.shift=(unsigned)(today-from)};
    d->l=lines;
    d->h.lines+=h.trains;
    /* Day parity refers to the service date, including journeys continuing
       beyond midnight. A month boundary can have two odd days in a row. */
    unsigned y=date/10000,m=date/100%100,dom=date%100;
    unsigned prevmonth=m==1 ? (y-1)*100+12 : y*100+m-1;
    unsigned prevday=dom>1 ? dom-1 : (unsigned)(today-map_day(prevmonth*100+1));
    unsigned nextday=map_day(date+1)>=0 ? dom+1 : 1;
    unsigned dates[]={prevday,dom,nextday};
    for (int k=0;k<3;k++) {
        d->clock.day[k]=(dates[k]&1)+2*((today+k+4)%7>=5);
        if (today+k-1>=from && today+k-1<=to) d->clock.active|=1u<<k;
    }
    return 1;
bad:
    free(data);
    return 0;
}

static int train_scan(const RailData *d,unsigned i,const Boarding *prev,RailLabel *next,unsigned best)
{
    const RailLine *l=d->l+i;
    const RailCall *calls=d->clock.calls+(l->first-d->h.calls);
    int speed=(int)d->speed;
    unsigned limit=DAY_SECONDS*d->speed;
    if (best<limit) limit=best;
    /* The published calendar belongs to the train's origin, not to
       the date printed on the passenger's intermediate platform clock. */
    unsigned days=d->clock.service ? d->clock.service[i-d->clock.base]>>d->clock.shift : 7u;
    for (int k=0;k<3;k++) {
        if (!(days&(1u<<k))) continue;
        int base=(k-1)*DAY_SECONDS-(int)d->start;
        if ((base+(int)(calls[l->count-1].seconds>>16)*60)<0 || base*speed>=(int)limit) continue;
        unsigned board=0,enter=0,previous=0;
        for (unsigned j=0;j<l->count;j++) {
            const RailCall *c=calls+j;
            int arrival=base+(int)(c->seconds&65535)*60;
            if (arrival*speed>=(int)limit) break;
            if (board) {
                RailLabel *target=next+c->station;
                unsigned cost=(unsigned)arrival*d->speed;
                if (cost<target->cost)
                    *target=(RailLabel){cost,i,enter,j,previous,board};
                continue;
            }
            int departure=base+(int)(c->seconds>>16)*60;
            if (departure<0 || !(c->flags&1) || prev[c->station].cost>(unsigned)(departure*speed)) continue;
            int day=k+(int)(c->seconds>>16)/1440;
            if (day>2 || !(d->clock.active&(1u<<day))) continue;
            board=(unsigned)departure+1;
            enter=j;
            previous=prev[c->station].from;
        }
    }
    return 1;
}

/* Metro service is not a list of exact departures. Price half a headway
   after the passenger reaches the platform, bounded by the published
   first and last trains. No synthetic sequence of minute-exact trains. */
static unsigned rail_interval_wait(const RailLine *l,unsigned type,unsigned now)
{
    unsigned m=now/60;
    if (l->kind==2) {
        int peak=type>=2 ? m>=750 && m<1080 :
                 (m>=450 && m<690) || (m>=960 && m<1260);
        return peak ? 120 : 240;
    }
    /* On the circular line the operator publishes a 90-second peak
       headway. Other lines keep a conservative three-minute allowance. */
    if (type<2 && (l->id==300607 || l->id==1462011) &&
        ((m>=480 && m<540) || (m>=1080 && m<1140))) return 45;
    return 180;
}

static int window_scan(RailData *d,unsigned i,unsigned mode,const Boarding *prev,RailLabel *next,
                       unsigned best,int changing)
{
    const RailLine *l=d->l+i;
    const RailWindow *bounds=d->clock.windows+d->clock.data[i]-1;
    unsigned speed=d->speed,limit=DAY_SECONDS*speed;
    if (best<limit) limit=best;
    for (int k=0;k<3;k++) {
        if (!(d->clock.active&(1u<<k))) continue;
        int base=(k-1)*DAY_SECONDS-(int)d->start;
        if (base*(int)speed>=(int)limit) continue;
        unsigned riding=UINT32_MAX,enter=0,previous=0,board=0;
        for (unsigned j=0;j<l->count;j++) {
            const RailCall *c=rail_call(d,l->first+j);
            if (!c) return 0;
            RailLabel *target=next+c->station;
            if (riding<limit && riding<target->cost && valid_stop(*c,mode,2))
                *target=(RailLabel){riding,i,enter,j,previous,board};
            if (j+1==l->count) break;
            RailWindow w=bounds[4*j+d->clock.day[k]];
            /* Missing station data: use only the general metro service
               window. All such rides are explicitly marked approximate. */
            if (!w.first) w=(RailWindow){(6*60+5)*60,25*3600};
            int end=base+(int)w.last;
            if (end<0 || riding>(unsigned)end*speed) riding=UINT32_MAX;
            int begin=base+(int)w.first;
            if (riding!=UINT32_MAX && begin>0 && riding<(unsigned)begin*speed)
                riding=(unsigned)begin*speed;
            const Boarding *b=prev+c->station;
            if (b->cost<limit && valid_stop(*c,mode,1)) {
                int ready=(int)((b->cost+speed-1)/speed)-base;
                /* The closing time applies to entering or changing, not
                   to passengers who have already boarded the train. */
                if (ready<=25*3600 && ready<=(int)w.last) {
                    /* The headway estimate counts towards the buffer.
                       Never round down past the earliest allowed boarding. */
                    int arrival=ready-(changing ? (int)(d->reserve/speed) : 0);
                    int when=arrival<=(int)w.first ? (int)w.first :
                        arrival+(int)rail_interval_wait(l,d->clock.day[k],(unsigned)arrival);
                    if (when<ready) when=ready;
                    if (when>(int)w.last) when=(int)w.last;
                    unsigned dep=(unsigned)(base+when);
                    if (dep*speed<riding) {
                        riding=dep*speed;
                        board=dep+1; enter=j; previous=b->from;
                    }
                }
            }
            if (riding<limit) riding+=c->seconds*speed;
            else riding=UINT32_MAX;
        }
    }
    return 1;
}
