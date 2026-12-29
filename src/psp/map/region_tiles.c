#include "region_tiles.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* RTA1 stores levels 11..0. RTA2 stores 13..1 and level 0 is enlarged
   from one quadrant of a level-1 tile. Each 4x4 tile block is
   consecutive on disk so a moving viewport reuses the same index pages.
   Two adjacent offsets describe one payload: zero bytes for the background,
   one for a solid region, more for a compressed image or vector geometry. */
enum { PER_PAGE = 1024, CACHE = 4, RAW = TILE_SIZE*TILE_SIZE };
typedef struct {
    char signature[4];
    uint32_t half_w,half_h,levels,count;
    uint32_t palette[256];
} Header;
typedef struct {
    uint32_t slot;
    uint32_t offsets[PER_PAGE+1];
} Page;
/* LBL1 captions and TRK1 railway lines use sparse, sorted sector indices.
   Keep a single page per layer and the first tile ID of each page. */
enum { LAYER_PAGE=256 };
typedef struct { char magic[4]; uint32_t atlas_size, count; } LabelHeader;
typedef struct { char magic[4]; uint32_t count; double lat, lon, scale; } TrackHeader;
typedef struct { uint32_t tile, offset; } LayerPair;
typedef struct {
    MapStream *f;
    uint32_t count, size, loaded, header;
    LayerPair pairs[LAYER_PAGE+1];
    uint32_t first[];
} LayerIndex;
typedef struct {
    MapStream *f;
    uint32_t start[WIDE_MAX_ZOOM+1], count, table, begin, end, parent;
    VectorStyle style;
    LayerIndex *labels, *tracks;
    uint32_t *pages;
    Page page[CACHE];
    unsigned next;
    unsigned char src[RAW+1024];
} Atlas;

/* A single map thread services all previews. Reuse sectors when scrolling
   across several 256 m children or zooming. Keep separate storage for the
   compressed input so a failed read cannot invalidate other maps' tiles. */
enum { MAX_PACKED=256*1024, SECTOR_BYTES=512*1024, SLOTS=12 };
typedef struct { unsigned gen, index, offset, length; } Sector;
static Sector sector[SLOTS];
static uint8_t arena[SECTOR_BYTES] __attribute__((aligned(64))), packed[MAX_PACKED] __attribute__((aligned(4)));
static unsigned cursor, next_sector;

_Static_assert(sizeof(VectorStyle)==1292,"Unexpected vector style layout");
_Static_assert(sizeof(Header)==1044 && TILE_SIZE==256, "Unexpected atlas layout");
_Static_assert(sizeof(LabelHeader)==12 && sizeof(TrackHeader)==32 && sizeof(LayerPair)==8, "Unexpected layer layout");

static int read_at(MapStream *f, uint32_t offset, void *target, uint32_t bytes)
{
    return !mapio_seek(f,(long)offset,SEEK_SET) && mapio_read(target,1,bytes,f)==bytes;
}

static LayerIndex *open_layer(const Map *m, const Atlas *a, int tracks)
{
    if (!a->pages) return NULL; /* VTA2 only. */
    MapStream *f=map_file(m,tracks ? "tiles.trk" : "tiles.lbl");
    if (!f) return NULL;
    LayerIndex *idx=NULL;
    uint32_t count, header;
    if (tracks) {
        TrackHeader h;
        if (mapio_read(&h,sizeof(h),1,f)!=1 || memcmp(h.magic,"TRK1",4) ||
            h.lat!=m->lat || h.lon!=m->lon || h.scale!=m->m_per_lon) goto fail;
        count=h.count; header=sizeof(h);
    } else {
        LabelHeader h;
        if (mapio_read(&h,sizeof(h),1,f)!=1 || memcmp(h.magic,"LBL1",4) || h.atlas_size!=a->end) goto fail;
        count=h.count; header=sizeof(h);
    }
    if (!count || count>(tracks ? a->count : a->start[2]) || mapio_seek(f,0,SEEK_END)) goto fail;
    long bytes=mapio_tell(f);
    uint32_t begin=header+(count+1)*sizeof(LayerPair);
    if (bytes<=(long)begin || bytes>INT32_MAX) goto fail;
    uint32_t pages=(count+LAYER_PAGE-1)/LAYER_PAGE;
    idx=malloc(sizeof(*idx)+pages*sizeof(uint32_t));
    if (!idx) goto fail;
    idx->f=f;
    idx->count=count;
    idx->header=header;
    idx->size=(uint32_t)bytes;
    /* Read once in disk order, carrying the next block's first entry
       across the boundary. The last entry is the file-size sentinel. */
    LayerPair next;
    if (!read_at(f,header,&next,sizeof(next)) || next.offset!=begin) goto fail;
    for (unsigned p=0; p<pages; ++p) {
        unsigned n=count-p*LAYER_PAGE;
        if (n>LAYER_PAGE) n=LAYER_PAGE;
        idx->first[p]=next.tile;
        idx->pairs[0]=next;
        if (mapio_read(idx->pairs+1,sizeof(LayerPair),n,f)!=n) goto fail;
        for (unsigned j=0; j<n; ++j) {
            const LayerPair *r=&idx->pairs[j];
            if (r->tile>=(tracks ? 3u<<24 : a->start[2]) || r->tile>=r[1].tile || r->offset>=r[1].offset)
                goto fail;
        }
        next=idx->pairs[n];
    }
    if (next.tile!=UINT32_MAX || next.offset!=idx->size) goto fail;
    idx->loaded=pages-1;
    return idx;
fail:
    mapio_close(f);
    free(idx);
    return NULL;
}

static const LayerPair *layer_pair(LayerIndex *idx, uint32_t index)
{
    if (!idx || index<idx->first[0]) return NULL;
    unsigned lo=0, hi=(idx->count+LAYER_PAGE-1)/LAYER_PAGE;
    while (lo+1<hi) {
        unsigned mid=(lo+hi)/2;
        if (idx->first[mid]<=index) lo=mid;
        else hi=mid;
    }
    unsigned start=lo*LAYER_PAGE, n=idx->count-start;
    if (n>LAYER_PAGE) n=LAYER_PAGE;
    if (idx->loaded!=lo) {
        idx->loaded=UINT32_MAX;
        if (!read_at(idx->f,idx->header+start*sizeof(LayerPair),
                     idx->pairs,(n+1)*sizeof(LayerPair))) return NULL;
        idx->loaded=lo;
    }
    lo=0; hi=n;
    while (lo<hi) {
        unsigned mid=(lo+hi)/2;
        if (idx->pairs[mid].tile<index) lo=mid+1;
        else hi=mid;
    }
    const LayerPair *r=&idx->pairs[lo];
    if (lo==n || r->tile!=index || r->offset>=r[1].offset || r[1].offset>idx->size) return NULL;
    return r;
}

/* Corrections are optional. A missing, corrupt or mismatched packet must
   leave the original tile intact, including its pre-rendered lettering. */
static void separate_labels(Atlas *a, uint32_t index, int z, uint8_t *pixels, VectorLabels *labels)
{
    if (!labels || z<3) return;
    LayerIndex *idx=a->labels;
    const LayerPair *r=layer_pair(idx,index);
    if (!r) return;
    /* The vector input is no longer needed here. Reuse its buffer for
       the decoded CRC, XOR mask and records, never evicting any sector. */
    uLongf dst=4+RAW+sizeof(labels->bytes);
    uLong src=r[1].offset-r->offset;
    if (src>sizeof(packed)-dst) return;
    uint8_t *in=src<=sizeof(a->src) ? a->src : packed+dst;
    if (!read_at(idx->f,r->offset,in,src) ||
        uncompress2(packed,&dst,in,&src)!=Z_OK || src!=r[1].offset-r->offset || dst<=4+RAW)
        return;
    uint32_t crc;
    memcpy(&crc,packed,4);
    if (crc32(0,pixels,RAW)!=crc) return;
    labels->length=(uint16_t)(dst-4-RAW);
    memcpy(labels->bytes,packed+4+RAW,labels->length);
    if (!vector_labels_valid(labels,z)) {
        labels->length=0;
        return;
    }
    for (unsigned i=0; i<RAW; i+=4) {
        uint32_t mask, word;
        memcpy(&mask,packed+4+i,4);
        if (!mask) continue;
        memcpy(&word,pixels+i,4);
        word^=mask;
        memcpy(pixels+i,&word,4);
    }
}

int region_tiles_open(Map *m)
{
    if (!m) return 0;
    m->tiles = NULL;
    Atlas *a = calloc(1,sizeof(*a));
    if (!a) return 0;
    a->f = map_file(m,"tiles.bin");
    Header h;
    uint32_t first,last;
    int first_level=m->regional==2 ? 1 : 0, last_level=map_max_zoom(m);
    if (!a->f || mapio_read(&h,sizeof(h),1,a->f)!=1) goto failed;
    a->table = sizeof(h);
    int sparse=!memcmp(h.signature,"VTA2",4);
    if (m->regional==2 && (sparse || !memcmp(h.signature,"VTA1",4))) {
        if (mapio_read(&a->style,sizeof(a->style),1,a->f)!=1 ||
            a->style.first_raster<3 || a->style.first_raster>6 ||
            a->style.max_raw>SECTOR_BYTES || a->style.max_packed>MAX_PACKED) goto failed;
        first_level=2;
        a->table+=sizeof(a->style);
    } else if (memcmp(h.signature,first_level?"RTA2":"RTA1",4)) goto failed;
    if (h.half_w!=(unsigned)map_half_w(m) || h.half_h!=(unsigned)map_half_h(m) ||
        h.levels!=(unsigned)(last_level-first_level+1)) goto failed;
    for (int z=last_level; z>=first_level; --z) {
        uint32_t columns = ((2*h.half_w-1)>>(10+z))+1;
        uint32_t rows = ((2*h.half_h-1)>>(10+z))+1;
        a->start[z] = a->count;
        a->count += 16*columns*rows;
    }
    if (h.count!=a->count || mapio_seek(a->f,0,SEEK_END)) goto failed;
    long bytes=mapio_tell(a->f);
    if (bytes<=0 || bytes>INT32_MAX) goto failed;
    a->end=(uint32_t)bytes;
    if (sparse) {
        /* Only the directory (~12 KiB) stays resident. A page contains
           relative offsets, including the first offset of the next page. */
        unsigned n=(a->count+PER_PAGE-1)/PER_PAGE, size=4*(n+1);
        a->pages=malloc(size);
        if (!a->pages || !read_at(a->f,a->table,a->pages,size) ||
            a->pages[0]!=a->table+size || a->pages[n]>a->end) goto failed;
        for (unsigned i=0;i<n;++i)
            if (a->pages[i]>=a->pages[i+1] ||
                a->pages[i+1]-a->pages[i]>sizeof(a->src)) goto failed;
        a->begin=a->pages[n];
    } else {
        a->begin = a->table+4*(a->count+1);
        if (!read_at(a->f,a->table,&first,4) || first!=a->begin ||
            !read_at(a->f,a->begin-4,&last,4) || last<a->begin || last!=a->end) goto failed;
    }
    memcpy(m->palette,h.palette,sizeof(h.palette));
    m->vector_tiles = first_level==2;
    a->labels=open_layer(m,a,0);
    a->tracks=open_layer(m,a,1);
    m->tiles = a;
    return 1;
failed:
    if (a->f) mapio_close(a->f);
    free(a->pages);
    free(a);
    return 0;
}

void region_tiles_release(Map *m)
{
    if (!m || !m->tiles) return;
    Atlas *a = m->tiles;
    if (a->f) mapio_close(a->f);
    a->f=NULL;
    if (a->labels) {
        mapio_close(a->labels->f);
        free(a->labels);
        a->labels=NULL;
    }
    if (a->tracks) {
        mapio_close(a->tracks->f);
        free(a->tracks);
        a->tracks=NULL;
        for (int i=0;i<SLOTS;i++)
            if (sector[i].gen==m->generation && (sector[i].index&0x80000000u)) sector[i].length=0;
    }
}

int region_tiles_reopen(Map *m)
{
    Atlas *a=m->tiles;
    if (!a) return 1;
    Header h;
    const char *tag=m->vector_tiles ? (a->pages ? "VTA2" : "VTA1") :
                    (m->regional==2 ? "RTA2" : "RTA1");
    unsigned first=m->vector_tiles ? 2 : m->regional==2 ? 1 : 0;
    a->f=map_file(m,"tiles.bin");
    if (!a->f || mapio_read(&h,sizeof(h),1,a->f)!=1 || memcmp(h.signature,tag,4) ||
        h.half_w!=(unsigned)map_half_w(m) || h.half_h!=(unsigned)map_half_h(m) ||
        h.levels!=map_max_zoom(m)+1-first || h.count!=a->count ||
        memcmp(h.palette,m->palette,sizeof(h.palette))) return 0;
    if (m->vector_tiles) {
        VectorStyle style;
        if (mapio_read(&style,sizeof(style),1,a->f)!=1 || memcmp(&style,&a->style,sizeof(style))) return 0;
    }
    if (mapio_seek(a->f,0,SEEK_END) || mapio_tell(a->f)!=(long)a->end) return 0;
    a->labels=open_layer(m,a,0);
    a->tracks=open_layer(m,a,1);
    return 1;
}

void region_tiles_close(Map *m)
{
    if (!m || !m->tiles) return;
    Atlas *a = m->tiles;
    region_tiles_release(m);
    free(a->pages);
    free(a);
    m->tiles = NULL;
}

static const uint32_t *offset_pair(Atlas *a, uint32_t index)
{
    unsigned slot=index/PER_PAGE+1;
    for (unsigned j=0;j<CACHE;++j)
        if (a->page[j].slot==slot) return a->page[j].offsets+index%PER_PAGE;
    Page *page = a->page + (a->next++ % CACHE);
    uint32_t first=index-index%PER_PAGE;
    uint32_t n=a->count-first;
    if (n>PER_PAGE) n=PER_PAGE;
    page->slot=0;
    if (a->pages) {
        uint32_t pos=a->pages[slot-1],len=a->pages[slot]-pos;
        uLongf dst=(n+1)*4;
        uLong src=len;
        if (!read_at(a->f,pos,a->src,len) ||
            uncompress2((Bytef*)page->offsets,&dst,a->src,&src)!=Z_OK ||
            dst!=(n+1)*4 || src!=len) return NULL;
        for (unsigned i=0;i<=n;++i) {
            if (page->offsets[i]>a->end-a->begin) return NULL;
            page->offsets[i]+=a->begin;
            if (i && page->offsets[i]<page->offsets[i-1]) return NULL;
        }
        if ((!first && page->offsets[0]!=a->begin) ||
            (first+n==a->count && page->offsets[n]!=a->end)) return NULL;
    } else if (!read_at(a->f,a->table+4*first,page->offsets,(n+1)*4)) return NULL;
    page->slot=slot;
    return page->offsets+index%PER_PAGE;
}

/* Sample a 128x128 quadrant. Integer replication keeps palette indices
   valid and aligns adjacent tiles with the same metre grid as the roads. */
static void enlarge(uint8_t *out, const uint8_t *in, int quadrant)
{
    const int half=TILE_SIZE/2;
    in+=(quadrant>>1)*half*TILE_SIZE+(quadrant&1)*half;
    for (int j=0;j<half;++j) {
        for (int i=0;i<half;++i)
            out[2*i]=out[2*i+1]=in[i];
        memcpy(out+TILE_SIZE,out,TILE_SIZE);
        out+=2*TILE_SIZE;
        in+=TILE_SIZE;
    }
}

static int draw_sector(Atlas *a, uint32_t index, const uint8_t *data, size_t length,
                       int z, int x, int y, uint8_t *pixels, VectorLabels *labels)
{
    if (!vector_base(&a->style,data,length,z,x,y,pixels,labels)) return 0;
    if (length==1+RAW && data[0]==255) separate_labels(a,index,z,pixels,labels);
    return 1;
}

/* The atlas and rail layer share the same bounded arena. High-bit IDs are
   reserved for TRK1. A sector is never evicted during its own rendering. */
static uint8_t *reserve_sector(unsigned bytes)
{
    if (cursor+bytes>SECTOR_BYTES) cursor=0;
    for (int i=0;i<SLOTS;i++) {
        Sector *s=&sector[i];
        if (s->offset<cursor+bytes && s->offset+s->length>cursor) s->length=0;
    }
    return arena+cursor;
}

static void store_sector(unsigned gen, unsigned index, unsigned size)
{
    sector[next_sector++%SLOTS]=(Sector){gen,index,cursor,size};
    cursor+=(size+3)&~3u;
}

static const Sector *find_sector(unsigned gen, unsigned index)
{
    for (int i=0;i<SLOTS;++i) {
        const Sector *s=&sector[i];
        if (s->length && s->gen==gen && s->index==index) return s;
    }
    return NULL;
}

static int base_tile(Map *m, int level, int x, int y, uint8_t *pixels, VectorLabels *labels)
{
    if (labels) labels->length=0;
    if (!m || !m->tiles || !pixels || level<0 || level>map_max_zoom(m) ||
        (unsigned)x > ((2u*map_half_w(m)-1)>>(8+level)) ||
        (unsigned)y > ((2u*map_half_h(m)-1)>>(8+level))) return 0;
    Atlas *a=m->tiles;
    if (!a->f) return 0;
    int quadrant=-1;
    int z=level,tx=x,ty=y;
    if (m->vector_tiles && level<2) {
        x>>=2-level; y>>=2-level; level=2;
    } else if (m->regional==2 && !level) {
        quadrant=(y&1)*2+(x&1);
        x>>=1; y>>=1; level=1;
    }
    uint32_t columns=((2*map_half_w(m)-1)>>(10+level))+1;
    uint32_t index=a->start[level]+16*((y/4)*columns+x/4)+4*(y%4)+x%4;
    if (quadrant>=0 && a->parent==index+1) {
        enlarge(pixels,a->src,quadrant);
        return 1;
    }
    int geometry=m->vector_tiles && (unsigned)level<a->style.first_raster;
    if (geometry) {
        const Sector *s=find_sector(m->generation,index);
        if (s) return draw_sector(a,index,arena+s->offset,s->length,z,tx,ty,pixels,labels);
    }
    const uint32_t *off=offset_pair(a,index);
    if (!off || off[0]<a->begin || off[1]<off[0] || off[1]>a->end) return 0;
    uint32_t len=off[1]-off[0];
    if (m->vector_tiles && len>a->style.max_packed && len>1) return 0;
    if (geometry && len>1) {
        if (!read_at(a->f,off[0],packed,len)) return 0;
        uLong src=len;
        uLongf dst=a->style.max_raw;
        uint8_t *target=reserve_sector(dst);
        if (uncompress2(target,&dst,packed,&src)!=Z_OK || src!=len ||
            !draw_sector(a,index,target,dst,z,tx,ty,pixels,labels)) return 0;
        store_sector(m->generation,index,dst);
        return 1;
    }
    if (len) a->parent=0;
    if (len>sizeof(a->src) || (len && !read_at(a->f,off[0],a->src,len))) return 0;
    if (len<=1) {
        memset(pixels,len ? a->src[0] : 0,RAW);
        separate_labels(a,index,z,pixels,labels);
        return 1;
    }
    uLongf dest=RAW;
    uLong src=len;
    if (uncompress2(pixels,&dest,a->src,&src)!=Z_OK || dest!=RAW || src!=len) return 0;
    if (quadrant>=0) {
        /* Reuse the compressed input buffer to cache the decoded parent for
           adjacent children, without allocating a second tile on the PSP. */
        memcpy(a->src,pixels,RAW);
        a->parent=index+1;
        enlarge(pixels,a->src,quadrant);
    } else separate_labels(a,index,z,pixels,labels);
    return 1;
}

/* Coordinates are biased by 12 units so strokes can bleed over sector
   boundaries. The upper four bits of the final ordinate select the style. */
enum { TRACK_YARD, TRACK_TUNNEL, TRACK_TRAM, TRACK_MAIN, TRACK_PAD=12, TRACK_MAX=1024+2*TRACK_PAD };
typedef struct { uint16_t x,y,u,v; } Track;

static const Sector *track_sector(Atlas *a,unsigned gen,uint32_t key)
{
    unsigned id=0x80000000u|key;
    const Sector *s=find_sector(gen,id);
    if (s) return s;
    const LayerPair *r=layer_pair(a->tracks,key);
    if (!r) return NULL;
    uLong src=r[1].offset-r->offset;
    uLongf dst=124*1024;
    uint8_t *data=packed+MAX_PACKED/2;
    if (src>MAX_PACKED/2 || !read_at(a->tracks->f,r->offset,packed,src) ||
        uncompress2(data,&dst,packed,&src)!=Z_OK || src!=r[1].offset-r->offset ||
        !dst || dst%sizeof(Track)) return NULL;
    const Track *lines=(const Track*)data;
    for (unsigned i=0;i<dst/sizeof(Track);++i) {
        const Track *p=lines+i;
        if (p->x>TRACK_MAX || p->y>TRACK_MAX || p->u>TRACK_MAX ||
            (p->v&4095)>TRACK_MAX || (p->v>>12)>TRACK_MAIN) return NULL;
    }
    memcpy(reserve_sector(dst),data,dst);
    store_sector(gen,id,dst);
    return find_sector(gen,id);
}

/* Rasterize only visible runs. Ink and halo use the existing indexed
   palette, so day/night switches need neither new geometry nor a redraw. */
static void track_line(uint8_t *pixels,int x,int y,int u,int v,int kind,int z,uint8_t shade)
{
    if ((x<-1 && u<-1) || (x>256 && u>256) || (y<-1 && v<-1) || (y>256 && v>256)) return;
    int vertical=abs(u-x)<abs(v-y);
    if (vertical) { int t=x; x=y; y=t; t=u; u=v; v=t; }
    if (x>u) { int t=x; x=u; u=t; t=y; y=v; v=t; }
    int first=x<0 ? 0 : x, last=u>255 ? 255 : u;
    int delta=x==u ? 0 : ((v-y)*65536)/(u-x);
    int minor=y*65536+(first-x)*delta+32768;
    for (int i=first;i<=last;++i,minor+=delta) {
        int j=minor>>16;
        if (kind==TRACK_MAIN && z<2 && (j==-1 || j==256)) {
            int edge=j==-1 ? 0 : 255;
            pixels[vertical ? i*256+edge : edge*256+i]=14;
        }
        if ((unsigned)j>255 || (kind==TRACK_TUNNEL && (i&7)>=4)) continue;
        uint8_t *p=pixels+(vertical ? i*256+j : j*256+i);
        if (kind==TRACK_MAIN && z<2) {
            int step=vertical ? 1 : 256;
            if (j>0) p[-step]=14;
            if (j<255) p[step]=14;
            *p=(i&8) ? 15 : 14;
        } else *p=shade;
    }
}

int region_tile_base(Map *m,int level,int x,int y,uint8_t *pixels,VectorLabels *labels)
{
    if (!base_tile(m,level,x,y,pixels,labels)) return 0;
    Atlas *a=m->tiles;
    if (!a->tracks || level>6) return 1;
    int lod=level<=2 ? 0 : level<=4 ? 1 : 2;
    int shift=level-2*lod, bits=2-shift, mask=(1<<bits)-1;
    unsigned key=(lod<<24)|((y>>bits)<<12)|(x>>bits);
    const Sector *s=track_sector(a,m->generation,key);
    if (!s) return 1;
    const Track *lines=(const Track*)(arena+s->offset);
    int left=(x&mask)*256,top=(y&mask)*256;
    for (unsigned i=0;i<s->length/sizeof(Track);++i) {
        const Track *p=lines+i;
        int kind=p->v>>12;
        if ((kind==TRACK_YARD && level>1) || (kind==TRACK_TUNNEL && level>3)) continue;
        int strength=kind==TRACK_MAIN ? (level<4 ? 4 : 3) : kind==TRACK_YARD ? 2 : 3;
        track_line(pixels,((p->x-TRACK_PAD)>>shift)-left,((p->y-TRACK_PAD)>>shift)-top,
                   ((p->u-TRACK_PAD)>>shift)-left,(((p->v&4095)-TRACK_PAD)>>shift)-top,
                   kind,level,a->style.blend[0][14][strength]);
    }
    /* The viewer draws the cached captions and route after this pass. */
    return 1;
}

int region_tile(Map *m, int level, int x, int y, uint8_t *pixels)
{
    return region_tile_base(m,level,x,y,pixels,NULL);
}
