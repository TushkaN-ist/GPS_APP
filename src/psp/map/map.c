#include "map.h"
#include "region_tiles.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>
#ifdef __psp__
#include <psptypes.h>
#include <psprtc.h>
#else
#include <time.h>
#endif

/* GPS1 is written little-endian by src/maps/csharp/CityExtract.cs. Both supported targets
   (PSP and the PC test build) can read the tables directly into memory. */
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "GPS1 requires a little-endian target"
#endif
typedef struct {
    char magic[4];
    uint32_t nodes, edges, bans;
    double lat, lon, m_per_lon;
    char city[32];
    Point demo[2];
} Header;

typedef struct {
    char magic[4];
    uint32_t version;
    double lat, lon, m_per_lon;
    char city[32];
    Point demo[2];
} RegionHeader;

_Static_assert(sizeof(RegionHeader) == 80, "Unexpected MSK1 header layout");

_Static_assert(sizeof(Header) == 88 && sizeof(Point) == 8 && sizeof(double) == 8,
               "Unexpected GPS1 header layout");
_Static_assert(sizeof(Node) == 8 && sizeof(Edge) == 8 && sizeof(Ban) == 12,
               "Unexpected GPS1 graph layout");

enum { ALL_MODES = CAR | FOOT | BIKE, TILE_BYTES = TILE_SIZE * TILE_SIZE };

static unsigned winter_mask, options[5];
static int timetable_enabled=1;
static unsigned departure_date,departure_time;
static unsigned transfer_minutes=TRANSFER_DEFAULT_MINUTES;
static unsigned timetable_version,foot_version;

void map_set_transfer_minutes(unsigned minutes)
{
    if (minutes>TRANSFER_MAX_MINUTES) minutes=TRANSFER_MAX_MINUTES;
    if (minutes!=transfer_minutes) ++foot_version;
    transfer_minutes=minutes;
}

unsigned map_transfer_minutes(void) { return transfer_minutes; }

/* A plan may cache the lengths of legs not currently in memory. */
unsigned map_timetable_version(unsigned mode)
{
    if (mode==FOOT) return timetable_version+foot_version;
    return mode==BIKE ? timetable_version : 0;
}

int map_day(unsigned date)
{
    static const int start[]={0,31,59,90,120,151,181,212,243,273,304,334,365};
    int year=(int)(date/10000)-2000, month=date/100%100, day=date%100;
    if (year<0 || year>99 || month<1 || month>12 || !day) return -1;
    int leap=year%4==0;
    if (day>start[month]-start[month-1]+(leap && month==2)) return -1;
    return year*365+(year+3)/4+start[month-1]+(leap && month>2)+day-1;
}

void map_set_departure(int enabled,unsigned date,unsigned seconds)
{
    if (timetable_enabled!=!!enabled || departure_date!=date || departure_time!=seconds)
        ++timetable_version;
    timetable_enabled=!!enabled;
    departure_date=date;
    departure_time=seconds;
}

int map_departure(unsigned *date,unsigned *seconds)
{
    *date=departure_date;
    *seconds=departure_time;
    if (!departure_date) {
#ifdef __psp__
        pspTime t;
        if (sceRtcGetCurrentClock(&t,180)<0) return 0;
        *date=t.year*10000u+t.month*100u+t.day;
        *seconds=t.hour*3600u+t.minutes*60u+t.seconds;
#else
        time_t now=time(NULL)+3*3600;
        const struct tm *t=gmtime(&now);
        if (!t) return 0;
        *date=(t->tm_year+1900)*10000u+(t->tm_mon+1)*100u+t->tm_mday;
        *seconds=t->tm_hour*3600u+t->tm_min*60u+t->tm_sec;
#endif
    }
    return timetable_enabled && *seconds<86400 && map_day(*date)>=0;
}

static unsigned parking_filter;
unsigned map_parking(void) { return parking_filter; }
void map_set_parking(unsigned choice)
{
    parking_filter=choice<=PARK_PAID ? choice : PARK_OFF;
}

unsigned map_options(unsigned mode)
{
    return mode==CAR || mode==FOOT || mode==BIKE ? options[mode] : 0;
}

void map_set_options(unsigned mode,unsigned flags)
{
    if (mode!=CAR && mode!=FOOT && mode!=BIKE) return;
    unsigned allowed=ROUTE_ROAD_MASK|ROUTE_NO_FERRY;
    if (mode==FOOT) allowed|=ROUTE_TRANSIT_MASK;
    if (mode==BIKE) allowed|=ROUTE_RAIL_MASK;
    options[mode]=flags & allowed;
}

int map_has_options(const Map *m,unsigned mode)
{
    if (!m || (mode!=CAR && mode!=FOOT && mode!=BIKE)) return 0;
    if (!m->regional) return !(map_options(mode)&(ROUTE_NO_TOLL|ROUTE_NO_DIRT));
    char name[]="opt1.bin";
    name[3]=(char)('0'+mode);
    MapStream *f=map_file(m,name);
    if (!f) return 0;
    mapio_close(f);
    return 1;
}

void map_set_winter_mask(unsigned mask) { winter_mask=mask & ALL_MODES; }
int map_winter(unsigned mode) { return !!(winter_mask & mode); }

static int inside(int x, int y)
{
    return x >= -HALF_W && x < HALF_W && y >= -HALF_H && y < HALF_H;
}

static int valid_coordinates(double lat, double lon)
{
    return isfinite(lat) && isfinite(lon) && fabs(lat) <= 90 && fabs(lon) <= 180;
}

/* Reject truncated names and malformed UTF-8 before passing them to the UI. */
int map_valid_name(const char *text, size_t size)
{
    if (!text || !size || !*text) return 0;
    const unsigned char *s = (const unsigned char *)text;
    for (size_t i = 0; i < size;) {
        unsigned lead = s[i++];
        if (!lead) return 1;
        if (lead < 32 || lead == 127) return 0;
        if (lead < 0x80) continue;
        if (lead < 0xc2 || lead > 0xf4) return 0;
        unsigned extra = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if (size - i <= extra ||
            (lead == 0xe0 && s[i] < 0xa0) || (lead == 0xed && s[i] >= 0xa0) ||
            (lead == 0xf0 && s[i] < 0x90) || (lead == 0xf4 && s[i] >= 0x90))
            return 0;
        while (extra--)
            if ((s[i++] & 0xc0) != 0x80) return 0;
    }
    return 0;
}

static int valid_header(const Header *h)
{
    return !memcmp(h->magic, "GPS1", 4) &&
           h->nodes && h->nodes <= 150000 && h->edges && h->edges <= 300000 &&
           h->bans <= 50000 && valid_coordinates(h->lat, h->lon) &&
           h->m_per_lon > 0 && h->m_per_lon <= 111320 &&
           map_valid_name(h->city, sizeof(h->city)) &&
           inside(h->demo[0].x, h->demo[0].y) && inside(h->demo[1].x, h->demo[1].y);
}

static int index_graph(Map *m)
{
    const Node *nodes = m->nodes;
    if (nodes[0].first || nodes[m->node_count].first != m->edge_count)
        return 0;
    for (uint32_t i = 0; i < m->node_count; ++i) {
        if (!inside(nodes[i].x, nodes[i].y) || nodes[i].first > nodes[i + 1].first)
            return 0;
    }

    /* One byte per node. The low nibble marks departures, the high one
       arrivals. This keeps snapping independent of the number of edges. */
    m->access = calloc(m->node_count, sizeof(*m->access));
    if (!m->access) return 0;
    for (uint32_t i = 0; i < m->node_count; ++i) {
        for (uint32_t j = nodes[i].first; j < nodes[i + 1].first; ++j) {
            const Edge *e = &m->edges[j];
            if (e->to >= m->node_count || !e->dm || !e->modes ||
                (e->modes & ~ALL_MODES) || e->kind > 5)
                return 0;
            /* A* needs edge lengths >= straight-line distance. The map
               diagonal fits in 40960 metres, so squared metres fit in int. */
            int dx = nodes[i].x - nodes[e->to].x;
            int dy = nodes[i].y - nodes[e->to].y;
            if ((uint32_t)e->dm * e->dm / 100 < (uint32_t)(dx * dx + dy * dy))
                return 0;
            m->access[i] |= e->modes;
            m->access[e->to] |= e->modes << 4;
        }
    }
    for (uint32_t i = 0; i < m->ban_count; ++i) {
        const Ban *b = &m->bans[i];
        if (b->in_edge >= m->edge_count || b->out_edge >= m->edge_count) return 0;
        const Edge *in = &m->edges[b->in_edge], *out = &m->edges[b->out_edge];
        if (b->out_edge < nodes[in->to].first || b->out_edge >= nodes[in->to + 1].first ||
            !b->modes || (b->modes & ~(in->modes & out->modes)))
            return 0;
        if (i && (b->in_edge < b[-1].in_edge ||
                  (b->in_edge == b[-1].in_edge && b->out_edge < b[-1].out_edge)))
            return 0;
    }
    return 1;
}

static int tile_count(int half_extent, int level)
{
    int step = TILE_SIZE << level;
    return (2 * half_extent + step - 1) / step;
}

static int level_start(int level)
{
    int total = 0;
    for (int z = 0; z < level; ++z)
        total += tile_count(HALF_W, z) * tile_count(HALF_H, z);
    return total;
}

static int read_tiles_index(Map *m)
{
    int count = level_start(MAX_ZOOM + 1);
    m->offsets = malloc((count + 1) * sizeof(*m->offsets));
    if (!m->offsets || mapio_read(m->palette, sizeof(m->palette), 1, m->file) != 1 ||
        mapio_read(m->offsets, sizeof(*m->offsets), count + 1, m->file) != (size_t)count + 1)
        return 0;
    long first = mapio_tell(m->file);
    if (first < 0 || m->offsets[0] != (unsigned long)first || mapio_seek(m->file, 0, SEEK_END))
        return 0;
    long end = mapio_tell(m->file);
    if (end < 0 || m->offsets[count] != (unsigned long)end) return 0;

    uLong limit = compressBound(TILE_BYTES);
    for (int i = 0; i < count; ++i) {
        uint32_t a = m->offsets[i], b = m->offsets[i + 1];
        if (b <= a || b - a > limit) return 0;
    }
    return 1;
}

void map_close(Map *m)
{
    if (!m) return;
    region_close_roads(m);
    region_tiles_close(m);
    if (m->file) mapio_close(m->file);
    free(m->nodes);
    free(m->edges);
    free(m->bans);
    free(m->access);
    free(m->offsets);
    *m = (Map){0};
}

int map_path(const Map *m, const char *name, char path[MAP_PATH])
{
    int common=m->shared[0] && (!strncmp(name,"tiles",5) || !strncmp(name,"roads",5) || !strncmp(name,"opt",3) || !strcmp(name,"transit.bin") || !strcmp(name,"parking.bin") ||
                                !strcmp(name,"schedule.bin") || !strcmp(name,"scheduled.bin") || !strcmp(name,"railtime.bin") ||
                                !strncmp(name,"winter/",7) || !strcmp(name,"seasons.bin"));
    int len = common ? snprintf(path,MAP_PATH,"links/%s/%s",m->shared,name)
                     : snprintf(path,MAP_PATH,"%s%s",m->directory,name);
    return len >= 0 && len < MAP_PATH;
}

MapStream *map_file(const Map *m, const char *name)
{
    char path[MAP_PATH];
    /* Update all timetable sections together. SCH1 and RLT1 additionally
       check the map and transit CRCs before using any service. */
    if ((!strcmp(name,"schedule.bin") || !strcmp(name,"scheduled.bin") || !strcmp(name,"railtime.bin")) &&
        mapio_sibling(m->directory,".gpsdata/",name,path,sizeof(path))) {
        MapStream *file=mapio_open(path);
        if (file) return file;
    }
    uint32_t expected=0;
    char winter[]="winter/roads1.bin";
    char alt[]="winter/opt1.bin";
    if (m->season_bytes[0] && !strncmp(name,"opt",3) && name[3] && strchr("124",name[3]) &&
        !strcmp(name+4,".bin") && map_winter(name[3]-'0') && m->season_bytes[3+((name[3]-'0')>>1)]) {
        alt[10]=name[3];
        name=alt;
    }
    if (m->season_bytes[0] && !strncmp(name,"roads",5) && name[5] &&
        strchr("124",name[5]) && !strcmp(name+6,".bin")) {
        unsigned mode=name[5]-'0', i=mode>>1;
        expected=m->season_bytes[i];
        if (map_winter(mode) && m->season_bytes[3+i]) {
            winter[12]=name[5];
            name=winter;
            expected=m->season_bytes[3+i];
        }
    }
    MapStream *f=map_path(m,name,path) ? mapio_open(path) : NULL;
    if (f && expected && (mapio_seek(f,0,SEEK_END) || mapio_tell(f)!=(long)expected || mapio_seek(f,0,SEEK_SET))) {
        mapio_close(f);
        return NULL;
    }
    return f;
}

/* SEAS is optional for maps with one common road graph. A declared
   winter profile must open at its exact size. Missing media or a failed
   copy must never select the summer file instead. */
static int seasons(Map *m)
{
    MapStream *f=map_file(m,"seasons.bin");
    if (!f) return 1;
    char magic[4];
    int ok=mapio_read(magic,1,4,f)==4 && !memcmp(magic,"SEAS",4) &&
           mapio_read(m->season_bytes,4,6,f)==6 && mapio_getc(f)==EOF && !mapio_error(f);
    mapio_close(f);
    for (unsigned i=0;i<6 && ok;i++) {
        uint32_t bytes=m->season_bytes[i];
        if ((i<3 || bytes) && (bytes<32 || bytes>INT32_MAX)) ok=0;
    }
    return ok;
}

enum { HEADER_ONLY, PREVIEW, FULL };

static int load_map(Map *m, const char *path, int how)
{
    static unsigned generation;
    Header h;
    if (!m) return 0;
    *m = (Map){0};
    if (!path || strlen(path) >= MAP_PATH) return 0;
    /* Every sidecar is relative to this descriptor, never the active cwd. */
    size_t dir = strlen(path);
    while (dir && path[dir-1]!='/' && path[dir-1]!='\\') --dir;
    memcpy(m->directory,path,dir);
    if (!(m->file = mapio_open(path))) return 0;
    char magic[4];
    if (mapio_read(magic,1,4,m->file)!=4 || mapio_seek(m->file,0,SEEK_SET)) goto fail;
    if (how != HEADER_ONLY) m->generation = ++generation;
    int wide=!memcmp(magic,"WLD1",4);
    if (wide || !memcmp(magic,"MSK1",4)) {
        RegionHeader r;
        if (mapio_read(&r,sizeof(r),1,m->file)!=1 || r.version!=1 ||
            !valid_coordinates(r.lat,r.lon) || !(r.m_per_lon>0 && r.m_per_lon<=111320) ||
            !map_valid_name(r.city,sizeof(r.city))) goto fail;
        m->regional = wide ? 2 : 1;
        if (wide) {
            if (mapio_read(m->shared,1,sizeof(m->shared),m->file)!=sizeof(m->shared) ||
                !memchr(m->shared,0,sizeof(m->shared)) ||
                m->shared[strspn(m->shared,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")]) goto fail;
            if (*m->shared) {
                char owner[64];
                snprintf(owner,sizeof(owner),"links/%s/map.bin",m->shared);
                MapStream *file=mapio_open(owner);
                RegionHeader h;
                if (!file) goto fail;
                int ok=mapio_read(&h,sizeof(h),1,file)==1 && !memcmp(h.magic,"WLD1",4) &&
                    h.version==r.version && h.lat==r.lat && h.lon==r.lon && h.m_per_lon==r.m_per_lon;
                mapio_close(file);
                if (!ok) goto fail;
            }
        }
        for (int i=0;i<2;++i)
            if (r.demo[i].x < -map_half_w(m) || r.demo[i].x >= map_half_w(m) ||
                r.demo[i].y < -map_half_h(m) || r.demo[i].y >= map_half_h(m)) goto fail;
        /* Pin a packed directory until the tiles take a reference, so
           checking seasons and opening the map do not rescan all volumes. */
        if (!mapio_packed(m->file)) {
            mapio_close(m->file);
            m->file = NULL;
        }
        m->lat = r.lat;
        m->lon = r.lon;
        m->m_per_lon = r.m_per_lon;
        memcpy(m->city,r.city,sizeof(m->city));
        memcpy(m->demo,r.demo,sizeof(m->demo));
        if (wide && !seasons(m)) goto fail;
        if (how != HEADER_ONLY && (!region_tiles_open(m) || (how == FULL && !region_open_roads(m)))) goto fail;
        if (m->file) {
            mapio_close(m->file);
            m->file = NULL;
        }
        return 1;
    }
    if (mapio_read(&h, sizeof(h), 1, m->file) != 1 || !valid_header(&h)) goto fail;
    m->node_count = h.nodes;
    m->edge_count = h.edges;
    m->ban_count = h.bans;
    m->lat = h.lat;
    m->lon = h.lon;
    m->m_per_lon = h.m_per_lon;
    memcpy(m->city, h.city, sizeof(h.city));
    memcpy(m->demo, h.demo, sizeof(h.demo));

    if (how == HEADER_ONLY) {
        mapio_close(m->file);
        m->file = NULL;
        return 1;
    }
    if (how == PREVIEW) {
        long graph = (h.nodes+1)*sizeof(Node) + h.edges*sizeof(Edge) + h.bans*sizeof(Ban);
        if (mapio_seek(m->file,graph,SEEK_CUR) || !read_tiles_index(m)) goto fail;
        return 1;
    }
    m->nodes = malloc((h.nodes + 1) * sizeof(Node));
    m->edges = malloc(h.edges * sizeof(Edge));
    if (h.bans) m->bans = malloc(h.bans * sizeof(Ban));
    if (!m->nodes || !m->edges || (h.bans && !m->bans) ||
        mapio_read(m->nodes, sizeof(Node), h.nodes + 1, m->file) != h.nodes + 1 ||
        mapio_read(m->edges, sizeof(Edge), h.edges, m->file) != h.edges ||
        (h.bans && mapio_read(m->bans, sizeof(Ban), h.bans, m->file) != h.bans) ||
        !index_graph(m) || !read_tiles_index(m))
        goto fail;
    return 1;
fail:
    map_close(m);
    return 0;
}

int map_open(Map *m, const char *path) { return load_map(m,path,FULL); }
int map_probe(Map *m, const char *path) { return load_map(m,path,HEADER_ONLY); }
int map_preview(Map *m, const char *path) { return load_map(m,path,PREVIEW); }

int map_same_atlas(const Map *a,const Map *b)
{
    char first[MAP_PATH],second[MAP_PATH];
    return a && b && a->regional==2 && b->regional==2 &&
           a->lat==b->lat && a->lon==b->lon && a->m_per_lon==b->m_per_lon &&
           !memcmp(a->season_bytes,b->season_bytes,sizeof(a->season_bytes)) &&
           map_path(a,"tiles.bin",first) && map_path(b,"tiles.bin",second) &&
           !strcasecmp(first,second);
}

void map_release_files(Map *m)
{
    if (!m) return;
    region_tiles_release(m);
    region_release_roads(m);
    if (m->file) mapio_close(m->file);
    m->file=NULL;
}

/* All map reads seek to an absolute offset. Only reopen the streams, so
   an active route and the indexes can stay in RAM throughout suspend. */
int map_reopen(Map *m)
{
    if (!m || (!m->offsets && !m->tiles && !m->roads)) return 1;
    map_release_files(m);
    if (!m->regional) {
        Header h;
        m->file=map_file(m,"map.bin");
        if (m->file && mapio_read(&h,sizeof(h),1,m->file)==1 && !memcmp(h.magic,"GPS1",4) &&
            h.nodes==m->node_count && h.edges==m->edge_count && h.bans==m->ban_count &&
            h.lat==m->lat && h.lon==m->lon && h.m_per_lon==m->m_per_lon &&
            !memcmp(h.city,m->city,sizeof(h.city)) && !memcmp(h.demo,m->demo,sizeof(h.demo)) &&
            !mapio_seek(m->file,0,SEEK_END) && mapio_tell(m->file)==(long)m->offsets[level_start(MAX_ZOOM+1)])
            return 1;
    } else {
        char path[MAP_PATH];
        Map header;
        if (map_path(m,"map.bin",path) && map_probe(&header,path) &&
            header.regional==m->regional && !strcmp(header.shared,m->shared) &&
            header.lat==m->lat && header.lon==m->lon && header.m_per_lon==m->m_per_lon &&
            !memcmp(header.city,m->city,sizeof(m->city)) && !memcmp(header.demo,m->demo,sizeof(m->demo)) &&
            !memcmp(header.season_bytes,m->season_bytes,sizeof(m->season_bytes)) &&
            region_tiles_reopen(m) && region_reopen_roads(m)) return 1;
    }
    map_release_files(m);
    return 0;
}

int map_project(const Map *m, double lat, double lon, Point *point)
{
    if (!m || !point || !valid_coordinates(lat, lon) || !(m->m_per_lon > 0))
        return 0;
    double x = round(map_lon_delta(lon,m->lon) * m->m_per_lon);
    double y = round((m->lat - lat) * 111320);
    if (!(x >= -map_half_w(m) && x < map_half_w(m) && y >= -map_half_h(m) && y < map_half_h(m))) return 0;
    *point = (Point){(int)x, (int)y};
    return 1;
}

int map_nearest(const Map *m, Point p, unsigned mode, int destination, int radius)
{
    if (m && m->regional) return region_nearest(m,p,mode,destination,radius);
    if (!m || !m->nodes || !m->access || radius < 0 || !inside(p.x, p.y) ||
        (mode != CAR && mode != FOOT && mode != BIKE)) return -1;
    unsigned mask = destination ? mode << 4 : mode;
    uint64_t best = (uint64_t)radius * radius;
    int found = -1;
    for (uint32_t i = 0; i < m->node_count; ++i) {
        if (!(m->access[i] & mask)) continue;
        int dx = p.x - m->nodes[i].x, dy = p.y - m->nodes[i].y;
        uint32_t distance = dx * dx + dy * dy;
        if (distance < best || (distance == best && found < 0)) {
            best = distance;
            found = (int)i;
            if (!distance) break;
        }
    }
    return found;
}

int map_tile(Map *m, int level, int x, int y, uint8_t *pixels)
{
    if (m && m->regional) return region_tile(m,level,x,y,pixels);
    if (!m || !m->file || !m->offsets || !pixels || level < 0 || level > MAX_ZOOM ||
        x < 0 || x >= tile_count(HALF_W, level) || y < 0 || y >= tile_count(HALF_H, level))
        return 0;
    int i = level_start(level) + y * tile_count(HALF_W, level) + x;
    uint32_t start = m->offsets[i], size = m->offsets[i + 1] - start;
    if (mapio_seek(m->file, (long)start, SEEK_SET)) return 0;
    uint8_t *data = malloc(size);
    if (!data) return 0;
    uLong packed = size, raw = TILE_BYTES;
    int ok = mapio_read(data, 1, size, m->file) == size &&
             uncompress2(pixels, &raw, data, &packed) == Z_OK &&
             raw == TILE_BYTES && packed == size;
    free(data);
    return ok;
}
