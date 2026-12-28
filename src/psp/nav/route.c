#include "route.h"

#include <stdlib.h>
#include <string.h>

#define UNSEEN UINT32_MAX
#define ROOT_EDGE (UINT32_MAX - 1u)

/* Each state is the directed edge used to arrive at a node. */
typedef struct {
    uint32_t *heap, *parent;
    uint64_t *score;
    uint32_t size;
} Search;

/* Maximum of projections onto unit vectors (1,0), (24,7)/25, (4,3)/5
   and their reflections, rounded down to decimetres. This is a consistent
   lower bound for edges rounded up to decimetres, without a square root. */
static uint32_t estimate(const Node *a, const Node *b)
{
    int x = abs(a->x - b->x), y = abs(a->y - b->y);
    int u = x > y ? x : y, v = x > y ? y : x;
    int h = 10 * u;
    int slope = (48 * u + 14 * v) / 5;
    if (slope > h) h = slope;
    if (8 * u + 6 * v > h) h = 8 * u + 6 * v;
    return (uint32_t)h;
}

static void push(Search *s, uint32_t edge, uint64_t score)
{
    uint32_t i = s->size++;
    s->score[edge] = score;
    while (i) {
        uint32_t p = (i - 1) / 2;
        if (s->score[s->heap[p]] <= score) break;
        s->heap[i] = s->heap[p];
        i = p;
    }
    s->heap[i] = edge;
}

static uint32_t pop(Search *s)
{
    uint32_t first = s->heap[0], last = s->heap[--s->size];
    uint32_t i = 0;
    while (2 * i + 1 < s->size) {
        uint32_t child = 2 * i + 1;
        if (child + 1 < s->size &&
            s->score[s->heap[child + 1]] < s->score[s->heap[child]]) ++child;
        if (s->score[last] <= s->score[s->heap[child]]) break;
        s->heap[i] = s->heap[child];
        i = child;
    }
    s->heap[i] = last;
    return first;
}

/* Bans are sorted by (incoming, outgoing). Advance through outgoing
   edges and their corresponding bans together after this lookup. */
static uint32_t first_ban(const Map *m, uint32_t incoming)
{
    uint32_t lo = 0, hi = m->ban_count;
    if (incoming == ROOT_EDGE) return hi;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (m->bans[mid].in_edge < incoming) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* Static preferences, in hundredths of the physical distance. Service
   roads are expensive for through traffic, arterials for cycling. */
static uint32_t cost(const Edge *edge, unsigned mode)
{
    if (map_options(mode)&ROUTE_SHORTEST) return edge->dm;
    static const unsigned car[] = {100, 240, 145, 115, 100, 100};
    static const unsigned bike[] = {100, 110, 110, 140, 180, 210};
    unsigned factor = mode == CAR ? car[edge->kind] : mode == BIKE ? bike[edge->kind] : 100;
    return (edge->dm * factor + 99) / 100;
}

static int build_path(const Map *m, uint32_t start, const uint32_t *parent,
                      uint32_t last, Route *out)
{
    uint32_t count = 1, i;
    uint64_t distance = 0;
    for (i = last; i != ROOT_EDGE; i = parent[i]) {
        ++count;
        distance += m->edges[i].dm;
    }
    if (distance > UINT32_MAX) return -1;
    out->ids = malloc(count * sizeof(*out->ids));
    if (!out->ids) return -1;
    out->count = count;
    out->dm = (uint32_t)distance;
    out->ids[0] = start;
    for (i = last; i != ROOT_EDGE; i = parent[i])
        out->ids[--count] = m->edges[i].to;
    return 1;
}

static int squared_distance(const Node *node, const Point *point)
{
    int dx = node->x - point->x, dy = node->y - point->y;
    return dx*dx + dy*dy;
}

/* Require sqrt(before) + sqrt(after) < sqrt(direct) for substitutes.
   This also excludes loops and short trips that would be mostly gaps.
   All three arguments are squared distances in local map coordinates. */
static int shorter_gaps(int before, int after, int direct)
{
    int64_t rest = (int64_t)direct - before - after;
    return rest > 0 && rest*rest > 4LL*before*after;
}

/* Origins are tried nearest first. Every edge already explored was
   reachable from a closer origin, with the same legal continuations. */
static uint32_t next_origin(const Map *m, const Search *s, unsigned mode, const Point *point,
                            uint32_t goal, int best)
{
    uint32_t id = UNSEEN;
    for (uint32_t i = 0; i < m->node_count; ++i) {
        int d = squared_distance(&m->nodes[i],point);
        if (d >= best || i == goal) continue;
        for (uint32_t j = m->nodes[i].first; j < m->nodes[i+1].first; ++j) {
            if ((m->edges[j].modes & mode) && s->parent[j] == UNSEEN) {
                best = d;
                id = i;
                break;
            }
        }
    }
    return id;
}

static int find_path(const Map *m, uint32_t start, uint32_t goal, unsigned mode,
                     const Point *origin, const Point *destination, int radius, Route *out)
{
    Search s = {0};
    uint32_t node = start, incoming = ROOT_EDGE;
    uint32_t closest = UNSEEN, best_start = start, initial = start;
    int limit = radius*radius+1, best_end = limit;
    uint64_t distance = 0;
    int result = -1;

    if (!out) return -1;
    *out = (Route){0};
    if (m && m->regional)
        return region_find_path(m,start,goal,mode,origin,destination,radius,out);
    if (!m || !m->nodes || start >= m->node_count || goal >= m->node_count ||
        (mode != CAR && mode != FOOT && mode != BIKE) ||
        (m->edge_count && !m->edges) || (m->ban_count && !m->bans) ||
        m->edge_count > UINT32_MAX / sizeof(*s.score) ||
        m->nodes[0].first || m->nodes[m->node_count].first != m->edge_count)
        return -1;
    if (!map_has_options(m,mode)) return 0;
    if (start == goal) return build_path(m, start, NULL, ROOT_EDGE, out);
    if (!m->edge_count) return 0;
    int start_d = origin ? squared_distance(&m->nodes[start],origin) : 0;
    int direct = 0;
    if (destination) {
        int dx = (origin ? origin->x : m->nodes[start].x) - destination->x;
        int dy = (origin ? origin->y : m->nodes[start].y) - destination->y;
        direct = dx*dx + dy*dy;
    }

    /* 16 bytes per directed edge. Keep only parents during reconstruction. */
    s.heap = malloc(m->edge_count * sizeof(*s.heap));
    s.parent = malloc(m->edge_count * sizeof(*s.parent));
    s.score = malloc(m->edge_count * sizeof(*s.score));
    if (!s.heap || !s.parent || !s.score) goto done;
    memset(s.parent, 0xff, m->edge_count * sizeof(*s.parent));

    for (;;) {
        uint32_t b = first_ban(m, incoming);
        uint32_t first = m->nodes[node].first, end = m->nodes[node + 1].first;
        if (first > end || end > m->edge_count) goto done;
        for (uint32_t i = first; i < end; ++i) {
            const Edge *e = &m->edges[i];
            unsigned banned = 0;
            if (!(e->modes & mode) || s.parent[i] != UNSEEN) continue;
            while (b < m->ban_count && m->bans[b].in_edge == incoming &&
                   m->bans[b].out_edge <= i) {
                if (m->bans[b].out_edge == i) banned |= m->bans[b].modes;
                ++b;
            }
            if (banned & mode) continue;
            if (e->to >= m->node_count || !e->dm || e->kind > 5) goto done;

            /* Consistency orders popped states by nondecreasing g+h. At this
               node h is constant, and e has a fixed cost. The first arrival
               allowed to take e is therefore optimal for e. Queue it once. */
            s.parent[i] = incoming;
            push(&s, i, distance + cost(e,mode) + estimate(&m->nodes[e->to], &m->nodes[goal]));
        }
        if (!s.size) {
            /* A nearby isolated driveway may lead only a few metres
               towards the goal. Look for a better pair on another road
               before settling for that short fragment. */
            if (origin && start_d < limit) {
                uint32_t alt = next_origin(m,&s,mode,origin,goal,limit);
                if (alt != UNSEEN) {
                    node = start = alt;
                    start_d = squared_distance(&m->nodes[start],origin);
                    incoming = ROOT_EDGE;
                    distance = 0;
                    continue;
                }
            }
            result = closest != UNSEEN;
            start = best_start;
            incoming = closest;
            break;
        }
        incoming = pop(&s);
        node = m->edges[incoming].to;
        distance = s.score[incoming] - estimate(&m->nodes[node], &m->nodes[goal]);
        if (node == goal && (start == initial || !destination)) {
            result = 1;
            break;
        }
        if (destination && node != start) {
            int d = squared_distance(&m->nodes[node],destination);
            int gap = start_d > d ? start_d : d;
            /* A smaller maximum gap always prefers two normal snaps
               over any extended one. Keep the closer origin on ties,
               then the nearer endpoint for that origin. Never return
               a loop to the start as progress towards a missing goal. */
            if ((gap < limit || (gap == limit && closest != UNSEEN &&
                                 start == best_start && d < best_end)) &&
                shorter_gaps(start_d,d,direct)) {
                best_start = start;
                limit = gap;
                best_end = d;
                closest = incoming;
            }
            /* The nearest eligible destination is a lower bound for
               every later origin; none can improve this pair. */
            if (node == goal) {
                result = closest != UNSEEN;
                start = best_start;
                incoming = closest;
                break;
            }
        }
    }
done:
    free(s.heap);
    free(s.score);
    if (result == 1) result = build_path(m, start, s.parent, incoming, out);
    free(s.parent);
    return result;
}

int route_find_near(const Map *m, uint32_t start, uint32_t goal, unsigned mode,
                    const Point *origin, const Point *destination, Route *out)
{
    return find_path(m,start,goal,mode,origin,destination,SNAP_METRES,out);
}

int route_find_accessible(const Map *m, uint32_t start, uint32_t goal, unsigned mode,
                          Point origin, Point destination, Route *out)
{
    return find_path(m,start,goal,mode,&origin,&destination,RECOVERY_METRES,out);
}

int route_find(const Map *m, uint32_t start, uint32_t goal, unsigned mode, Route *out)
{
    return route_find_near(m,start,goal,mode,NULL,NULL,out);
}

int route_walk(const Map *m,Point from,Point to,Route *out)
{
    int a=map_nearest(m,from,FOOT,0,WALK_JOIN_METRES);
    if (a<0) return 0;
    int b=map_nearest(m,to,FOOT,1,WALK_GOAL_METRES);
    if (b<0) return 0;
    /* Strict snaps. Ordinary route recovery may move an endpoint by
       hundreds of metres or use transit, both unsuitable at this seam. */
    return m->regional ? region_walk_path(m,a,b,out) : route_find(m,a,b,FOOT,out);
}

Route *route_continuation(const Map *m,Point from,Point to)
{
    int64_t x=from.x-to.x,y=from.y-to.y;
    if (x*x+y*y<=CAR_ACCESS_METRES*CAR_ACCESS_METRES) return NULL;
    Route *walk=calloc(1,sizeof(*walk));
    if (!walk) return NULL;
    if (route_walk(m,from,to,walk)==1 && walk->count>1 && walk->dm) return walk;
    route_free(walk);
    free(walk);
    return NULL;
}

#include "parking.inc"

void route_free(Route *route)
{
    if (!route) return;
    if (route->walk) {
        route_free(route->walk);
        free(route->walk);
    }
    free(route->ids);
    free(route->points);
    free(route->bounds);
    free(route->rides);
    *route = (Route){0};
}
