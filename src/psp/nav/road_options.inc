/* Part of region_route.c. Each options page describes edits for vertices
   starting in one 4 KiB block of the original Place array. Do not retain
   pointers to edits or arcs across queries. */
enum { OPTION_PAGE=32768, OPTION_CACHE=48, OPTION_ARCS=8192 };
typedef struct {
    uint32_t key,bytes;
    uint8_t data[4096];
} OptionPage;
struct OptionData {
    MapStream *file;
    uint32_t mode,count,*offsets,size,large_key,large_size;
    uint8_t packed[OPTION_PAGE+64],large[OPTION_PAGE];
    OptionPage cache[OPTION_CACHE];
    Link links[OPTION_ARCS];
};

static void options_close(Roads *db)
{
    OptionData *d=db->options;
    if (!d) return;
    if (d->file) mapio_close(d->file);
    free(d->offsets);
    free(d);
    db->options=NULL;
}

static int options_open(const Map *m,unsigned mode)
{
    Roads *db=m->roads;
    if (!(map_options(mode)&ROUTE_ROAD_MASK)) return 1;
    if (db->options && db->options->mode==mode) return 1;
    options_close(db);
    OptionData *d=db->options=calloc(1,sizeof(*d));
    if (!d) return 0;
    Profile *profile=&db->profiles[mode];
    RoadHeader *base=&profile->header;
    char name[]="opt1.bin";
    name[3]=(char)('0'+mode);
    uint32_t h[8];
    d->file=map_file(m,name);
    if (!d->file || mapio_read(h,sizeof(h),1,d->file)!=1 || memcmp(h,"OPT1",4) ||
        h[1]!=1 || h[2]!=mode || h[3]!=base->bytes || h[4]!=profile->packed_size ||
        h[5]!=base->vertex_begin || h[6]>INT32_MAX ||
        h[7]!=(base->bytes-base->vertex_begin+4095)/4096 ||
        mapio_seek(d->file,0,SEEK_END) || mapio_tell(d->file)!=(long)h[6] || mapio_seek(d->file,32,SEEK_SET))
        goto fail;
    d->count=h[7];
    d->size=h[6];
    d->offsets=malloc((d->count+1)*4);
    if (!d->offsets || mapio_read(d->offsets,4,d->count+1,d->file)!=d->count+1 ||
        d->offsets[0]!=32+4*(d->count+1) || d->offsets[d->count]!=d->size) goto fail;
    for (unsigned i=0;i<d->count;i++)
        if (d->offsets[i+1]<d->offsets[i] || d->offsets[i+1]-d->offsets[i]>sizeof(d->packed)) goto fail;
    d->mode=mode;
    return 1;
fail:
    options_close(db);
    return 0;
}

static uint32_t option_number(const uint8_t **at,const uint8_t *end)
{
    uint32_t v=0;
    for (unsigned s=0;s<32 && *at<end;s+=7) {
        uint32_t b=*(*at)++;
        if (s==28 && b>15) break;
        v|=(b&127)<<s;
        if (b<128) return v;
    }
    return UINT32_MAX;
}

static int option_edits(OptionData *d,uint32_t rel,int reverse,
                        const uint8_t **record,const uint8_t **end)
{
    uint32_t block=rel>>12,key=(rel&4095)/2+reverse;
    if (block>=d->count) return 0;
    uint32_t start=d->offsets[block],n=d->offsets[block+1]-start;
    *record=*end=NULL;
    if (!n) return 1;
    OptionPage *c=&d->cache[block%OPTION_CACHE];
    const uint8_t *data=c->data;
    uLongf bytes=c->bytes;
    if (d->large_key==block+1) {
        bytes=d->large_size;
        data=d->large;
    } else if (c->key!=block+1) {
        d->large_key=0;
        bytes=OPTION_PAGE;
        if (mapio_seek(d->file,start,SEEK_SET) || mapio_read(d->packed,1,n,d->file)!=n ||
            uncompress(d->large,&bytes,d->packed,n)!=Z_OK || !bytes) return 0;
        if (bytes<=sizeof(c->data)) {
            memcpy(c->data,d->large,bytes);
            c->key=block+1;
            c->bytes=bytes;
        } else {
            d->large_key=block+1;
            d->large_size=bytes;
            data=d->large;
        }
    }
    for (unsigned pos=0;pos<bytes;) {
        if (bytes-pos<4) return 0;
        unsigned id=data[pos]+256u*data[pos+1], length=data[pos+2]+256u*data[pos+3];
        pos+=4;
        if (length>bytes-pos) return 0;
        if (key<id) break;
        if (key==id) {
            *record=data+pos;
            *end=*record+length;
            break;
        }
        pos+=length;
    }
    return 1;
}

static int option_links(Roads *db,unsigned mode,uint32_t vertex,Place p,int dir,
                        const Link **links,unsigned *count)
{
    OptionData *d=db->options;
    unsigned flags=map_options(mode)&ROUTE_ROAD_MASK;
    uint32_t begin=db->profiles[mode].header.vertex_begin,size=db->profiles[mode].header.bytes;
    unsigned original=dir?p.backward:p.forward,n=original;
    uint32_t offset=vertex+sizeof(Place)+(dir?p.forward:0)*sizeof(Link);
    const uint8_t *at,*end;
    if (!d || d->mode!=mode || !flags || n>=OPTION_ARCS ||
        !read_bytes(db,mode,offset,d->links,n*sizeof(Link)) ||
        !option_edits(d,vertex-begin,dir,&at,&end)) return 0;
    while (at!=end) {
        uint32_t code=option_number(&at,end),index=code>>2;
        if (index>original || ((code&1) && at==end)) return 0;
        int active=!(code&1) || (*at++ & (1u<<flags));
        Link a;
        if (index) a=d->links[index-1];
        else {
            a.to=option_number(&at,end);
            a.weight=option_number(&at,end);
            a.via=option_number(&at,end);
        }
        if (code&2) {
            uint32_t distance=option_number(&at,end);
            if (distance==UINT32_MAX || !distance) return 0;
            if (flags&ROUTE_SHORTEST) a.weight=distance;
        }
        if (!a.weight || a.weight==UINT32_MAX || a.to<begin || a.to>=size ||
            (a.via && (a.via<begin || a.via>=size))) return 0;
        if (index) {
            if (!active) a.weight=0;
            d->links[index-1]=a;
        } else if (active) {
            if (n>=OPTION_ARCS) return 0;
            d->links[n++]=a;
        }
    }
    *links=d->links;
    *count=n;
    return 1;
}
