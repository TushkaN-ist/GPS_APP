#include "view.h"
#include "theme.h"
#include "region_tiles.h"
#include "captions.h"

#include <math.h>
#include <string.h>

/* The longest span of any rotated 480 x 212 viewport is the diagonal.
   Include space for fractional coordinates and bilinear neighbours. */
enum { Q = 14, ONE = 1 << Q, ROWS = FOOTER-TOP, PATCH = 528, CACHE_SIZE = 32 };
_Static_assert((PATCH-3)*(PATCH-3) >= WIDTH*WIDTH + ROWS*ROWS, "Map patch too small");

static uint8_t patch[PATCH*PATCH] __attribute__((aligned(64)));

typedef struct {
    unsigned used;
    int level, x, y;
    uint8_t pixels[TILE_SIZE*TILE_SIZE];
    VectorLabels labels;
} Tile;

static Tile tiles[CACHE_SIZE];
static unsigned tick;

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

MapView view_make(Point center, int level, float bearing, int anchor_y)
{
    float angle = bearing * 0.01745329252f;
    return (MapView){center.x,center.y,level,anchor_y,cosf(angle),sinf(angle),1.0f};
}

MapView view_north_up(Point center, int level)
{
    /* Sample the static overview on pixel centres so small labels stay
       as sharp as in the original indexed tiles. */
    int scale = 1 << level;
    center.x &= -scale;
    center.y &= -scale;
    return view_make(center,level,0,CY);
}

Point view_project(const MapView *v, Point world)
{
    float dx = (world.x - v->center_x)*v->east_scale, dy = world.y - v->center_y;
    float scale = 1 << v->level;
    return (Point){CX + (int)roundf((dx*v->cosine + dy*v->sine)/scale),
                   v->anchor_y + (int)roundf((dy*v->cosine - dx*v->sine)/scale)};
}

static const Tile *fetch(Map *m, int level, int x, int y)
{
    Tile *t = &tiles[0];
    for (int i = 0; i < CACHE_SIZE; ++i) {
        Tile *slot = &tiles[i];
        if (slot->used && slot->x == x && slot->y == y && slot->level == level) {
            slot->used = ++tick;
            return slot;
        }
        if (slot->used < t->used) t = slot;
    }
    t->used = 0;
    t->labels.length=0;
    if (m->vector_tiles) {
        if (!region_tile_base(m,level,x,y,t->pixels,&t->labels)) return NULL;
    } else if (!map_tile(m,level,x,y,t->pixels)) return NULL;
    t->level = level;
    t->x = x;
    t->y = y;
    t->used = ++tick;
    return t;
}

/* A 528-pixel patch can intersect at most four tiles along either axis.
   All stay resident while the current frame is being painted. */
enum { ACROSS=(PATCH+TILE_SIZE-2)/TILE_SIZE+1 };
_Static_assert(ACROSS*ACROSS<=CACHE_SIZE,"Not enough tiles for one frame");
typedef struct { int count; CaptionTile tiles[ACROSS*ACROSS]; } Captions;

/* Stitch the source rectangle before sampling. The inner loop can then
   interpolate across a tile boundary without a cache lookup per pixel. */
static int gather(Map *m, int z, int left, int top, int right, int bottom, Captions *names)
{
    int w = (2*map_half_w(m)) >> z, h = (2*map_half_h(m)) >> z;
    if (left < 0 || top < 0 || right > w || bottom > h)
        memset(patch,0,sizeof(patch));
    right = min(right,w);
    bottom = min(bottom,h);
    int valid = 1;
    for (int y = max(top,0); y < bottom;) {
        int row = y/TILE_SIZE, rows = min(bottom-y,TILE_SIZE-y%TILE_SIZE);
        for (int x = max(left,0); x < right;) {
            int col = x/TILE_SIZE, cols = min(right-x,TILE_SIZE-x%TILE_SIZE);
            const Tile *tile = fetch(m,z,col,row);
            uint8_t *out = patch + (y-top)*PATCH + (x-left);
            if (!tile) valid = 0;
            else if (tile->labels.length)
                names->tiles[names->count++]=(CaptionTile){col*TILE_SIZE,row*TILE_SIZE,&tile->labels};
            for (int j = 0; j < rows; ++j) {
                if (tile) memcpy(out,tile->pixels+(y%TILE_SIZE+j)*TILE_SIZE+x%TILE_SIZE,cols);
                else memset(out,0,cols);
                out += PATCH;
            }
            x += cols;
        }
        y += rows;
    }
    return valid;
}

/* Blend two channels at once, keeping the PSP's opaque ABGR byte order. */
static inline uint32_t blend(uint32_t a, uint32_t b, unsigned t)
{
    const uint32_t rb = 0x00ff00ff, g = 0x0000ff00;
    uint32_t mix = ((a & rb)*(256-t) + (b & rb)*t) >> 8;
    uint32_t green = ((a & g)*(256-t) + (b & g)*t) >> 8;
    return 0xff000000 | (mix & rb) | (green & g);
}

static inline uint32_t sample(const uint32_t *palette, int u, int v)
{
    const uint8_t *p = patch + (v >> Q)*PATCH + (u >> Q);
    uint8_t a = p[0], b = p[1], c = p[PATCH], d = p[PATCH+1];
    if (a == b && a == c && a == d) return palette[a];
    unsigned tx = (u >> (Q-8)) & 255, ty = (v >> (Q-8)) & 255;
    return blend(blend(palette[a],palette[b],tx),blend(palette[c],palette[d],tx),ty);
}

int view_draw(const MapView *v, Map *m, uint32_t *frame)
{
    /* A Map object is reused across previews and the active trip. */
    static unsigned generation;
    if (generation != m->generation) {
        generation = m->generation;
        for (int i=0; i<CACHE_SIZE; ++i) tiles[i].used = 0;
        tick = 0;
    }
    /* Detail level 0 of the compact atlas samples level 1 directly.
       Interpolate in colour space to keep enlarged labels smooth and
       avoid caching four copies of the same compressed parent tile. */
    const uint32_t *palette=theme_palette(m);
    uint32_t outside=m->regional ? palette[0] : theme_outside();
    int enlarged=m->regional==2 && !m->vector_tiles && !v->level;
    int unit=enlarged ? ONE/2 : ONE;
    int c = (int)roundf(v->cosine*unit), s = (int)roundf(v->sine*unit);
    int z = v->level+enlarged;
    /* Inverse rotation: one screen pixel right advances by (cos,sin),
       one down by (-sin,cos). Keep all map coordinates in Q14. */
    int64_t sx = (int64_t)roundf((v->center_x+map_half_w(m))*(ONE>>z)) - CX*c - (TOP-v->anchor_y)*s;
    int64_t sy = (int64_t)roundf((v->center_y+map_half_h(m))*(ONE>>z)) - CX*s + (TOP-v->anchor_y)*c;
    int ux = (WIDTH-1)*c, uy = (WIDTH-1)*s;
    int vx = -(ROWS-1)*s, vy = (ROWS-1)*c;
    int left   = (sx+min(0,ux)+min(0,vx)) >> Q;
    int top    = (sy+min(0,uy)+min(0,vy)) >> Q;
    int right  = ((sx+max(0,ux)+max(0,vx)) >> Q)+2;
    int bottom = ((sy+max(0,uy)+max(0,vy)) >> Q)+2;
    Captions names={0};
    int valid = gather(m,z,left,top,right,bottom,&names);
    int w = (2*map_half_w(m)) >> z, h = (2*map_half_h(m)) >> z;
    int clipped = left < 0 || top < 0 || right > w || bottom > h;
    int aligned = !enlarged && (s == 0 || c == 0) && !((sx|sy) & (ONE-1));
    sx -= (int64_t)left*ONE;
    sy -= (int64_t)top*ONE;
    for (int y = TOP; y < FOOTER; ++y) {
        uint32_t *dst = frame + y*STRIDE;
        int u = sx, t = sy;
        if (aligned && !clipped) {
            int step = (c + s*PATCH)/ONE;
            int at = (t >> Q)*PATCH + (u >> Q);
            for (int x = 0; x < WIDTH; ++x, at += step)
                dst[x] = palette[patch[at]];
        } else {
            for (int x = 0; x < WIDTH; ++x, u += c, t += s) {
                if (clipped && ((unsigned)(left+(u>>Q)) >= (unsigned)w ||
                                (unsigned)(top+(t>>Q)) >= (unsigned)h))
                    dst[x] = outside;
                else
                    dst[x] = sample(palette,u,t);
            }
        }
        sx -= s;
        sy += c;
    }
    if (names.count) captions_draw(v,m,names.tiles,names.count,palette,frame);
    return valid;
}

/* The route stays in the region's metre grid. When a city can cover the
   entire rotated viewport, transform the camera once and compensate for
   its longitude scale in view_project, including all pins and chevrons. */
int view_draw_trip(MapView *v, Map *region, Map *detail, uint32_t *frame)
{
    v->east_scale=1;
    if (detail && !detail->regional && v->level<=MAX_ZOOM) {
        MapView local=*v;
        double scale=detail->m_per_lon/region->m_per_lon;
        local.center_x=(region->lon-detail->lon)*detail->m_per_lon+v->center_x*scale;
        local.center_y=(detail->lat-region->lat)*111320.0+v->center_y;
        int margin=280<<v->level;
        if (fabsf(local.center_x)+margin<HALF_W && fabsf(local.center_y)+margin<HALF_H &&
            view_draw(&local,detail,frame)) {
            v->east_scale=scale;
            return 1;
        }
    }
    return view_draw(v,region,frame);
}
