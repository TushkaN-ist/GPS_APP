#ifndef APP_MAP_H
#define APP_MAP_H

#include <stdint.h>
#include "map_io.h"

enum { CAR = 1, FOOT = 2, BIKE = 4 };
enum { ROUTE_SHORTEST=1, ROUTE_NO_TOLL=2, ROUTE_NO_DIRT=4, ROUTE_NO_FERRY=8,
       ROUTE_METRO=16, ROUTE_TRAIN=32, ROUTE_BUS=64, ROUTE_TRAM=128, ROUTE_TROLLEY=256,
       ROUTE_ROAD_MASK=7, ROUTE_RAIL_MASK=48, ROUTE_SURFACE_MASK=448, ROUTE_TRANSIT_MASK=496 };
enum { PARK_OFF, PARK_ANY, PARK_FREE, PARK_PAID };
enum { TRANSFER_DEFAULT_MINUTES=5, TRANSFER_MAX_MINUTES=30 };
enum { SNAP_METRES = 200, RECOVERY_METRES = 500, WALK_ACCESS_METRES = 2000 };
enum { TILE_SIZE = 256, MAX_ZOOM = 7, HALF_W = 16384, HALF_H = 12288 };
enum { REGION_MAX_ZOOM = 11, REGION_HALF_W = 196608, REGION_HALF_H = 196608 };
enum { WIDE_HALF = 786432, WIDE_MAX_ZOOM = 13 };
enum { MAP_PATH = 512 };

/* Local metres, east and south positive. The final node is a sentinel. */
typedef struct { int16_t x, y; uint32_t first; } Node;
typedef struct { uint32_t to; uint16_t dm; uint8_t modes, kind; } Edge;
typedef struct { uint32_t in_edge, out_edge, modes; } Ban;
typedef struct { int x, y; } Point;
typedef struct { double lat, lon; } GeoPoint;
typedef struct { Point center; unsigned radius, modes; } RoadClosure;
typedef struct { unsigned kind; char line[48]; } LineClosure;

typedef struct {
    uint32_t node_count, edge_count, ban_count;
    Node *nodes;
    Edge *edges;
    Ban *bans;
    double lat, lon, m_per_lon;
    char city[32];
    Point demo[2];
    MapStream *file;
    uint32_t palette[256], *offsets;
    uint8_t *access;
    int regional;
    int vector_tiles;
    unsigned generation;
    char directory[MAP_PATH];
    char shared[32]; /* WLD1: optional links/<name> with the common atlas and roads. */
    uint32_t season_bytes[6]; /* Summer car/foot/bike, then winter overrides. */
    void *tiles, *roads;
} Map;

int map_road_closures(const Map *m, unsigned mode, RoadClosure *out, unsigned cap);
int map_line_closures(const Map *m, LineClosure *out, unsigned cap);

static inline double map_lon_delta(double lon,double origin)
{
    double delta=lon-origin;
    return delta>180 ? delta-360 : delta < -180 ? delta+360 : delta;
}

static inline GeoPoint map_coordinates(const Map *m, Point p)
{
    return (GeoPoint){m->lat-p.y/111320.0, map_lon_delta(m->lon+p.x/m->m_per_lon,0)};
}

static inline int map_half_w(const Map *m) { return m->regional==2 ? WIDE_HALF : m->regional ? REGION_HALF_W : HALF_W; }
static inline int map_half_h(const Map *m) { return m->regional==2 ? WIDE_HALF : m->regional ? REGION_HALF_H : HALF_H; }
static inline int map_max_zoom(const Map *m) { return m->regional==2 ? WIDE_MAX_ZOOM : m->regional ? REGION_MAX_ZOOM : MAX_ZOOM; }

/* Probe reads the header only. Preview skips the road graph. */
unsigned map_parking(void);
void map_set_parking(unsigned choice);
unsigned map_options(unsigned mode);
void map_set_options(unsigned mode,unsigned flags);
int map_has_options(const Map *m,unsigned mode);
/* Moscow timetable clock. Zero date selects the device UTC clock plus 3 h. */
void map_set_departure(int enabled,unsigned date,unsigned seconds);
/* Minimum time left on the platform after a transfer walk. */
void map_set_transfer_minutes(unsigned minutes);
unsigned map_transfer_minutes(void);
unsigned map_timetable_version(unsigned mode);
int map_departure(unsigned *date,unsigned *seconds);
int map_day(unsigned date); /* Days since 2000-01-01 or -1 on invalid input. */
void map_set_winter_mask(unsigned mask);
int map_winter(unsigned mode);
int map_probe(Map *map, const char *path);
int map_preview(Map *map, const char *path);
/* Same WLD1 files and projection, even for different local address books. */
int map_same_atlas(const Map *a, const Map *b);
int map_valid_name(const char *text, size_t size);
int map_path(const Map *m, const char *name, char path[MAP_PATH]);
MapStream *map_file(const Map *m, const char *name);
int map_open(Map *map, const char *path);
void map_close(Map *map);
/* Call release on ALL live maps and address books before opening anything
   on resume. Reopen keeps the in-memory graph, indexes and generation.
   A failed reopen leaves the streams closed and may be retried. */
void map_release_files(Map *map);
int map_reopen(Map *map);
int map_project(const Map *map, double lat, double lon, Point *point);
int map_nearest(const Map *map, Point p, unsigned mode, int destination, int radius);
int map_tile(Map *map, int level, int x, int y, uint8_t *pixels);
int region_open_roads(Map *map);
void region_release_roads(Map *map);
int region_reopen_roads(Map *map);
void region_close_roads(Map *map);
/* Prepare with the proposed winter mask active. On failure or rollback
   restore the previous mask before routing again. No change returns
   success with a NULL transaction, safe to pass to finish. */
typedef struct RoadChange RoadChange;
int region_prepare_change(Map *m,RoadChange **change);
void region_finish_change(Map *m,RoadChange *change,int commit);
Point region_node(const Map *map, unsigned mode, uint32_t offset);
int region_nearest(const Map *m, Point p, unsigned mode, int destination, int radius);
int region_tile(Map *m, int level, int x, int y, uint8_t *pixels);

#endif
