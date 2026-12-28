#include "route.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check_path(const Route *r, const uint32_t *ids, uint32_t count, uint32_t dm)
{
    assert(r->count == count && r->dm == dm);
    assert(memcmp(r->ids, ids, count * sizeof(*ids)) == 0);
}

static void test_profiles(void)
{
    Node nodes[] = {{0,0,0}, {4,0,2}, {0,3,3}, {8,0,4}, {0,0,5}};
    Edge edges[] = {
        {1,40,CAR|FOOT|BIKE,0}, {2,30,CAR,0}, {3,40,CAR|FOOT|BIKE,0},
        {1,50,CAR,0}, {0,80,FOOT,0}
    };
    Ban bans[] = {{0,2,CAR}, {0,2,BIKE}, {3,2,FOOT}};
    Map m = {.node_count=4, .edge_count=5, .ban_count=3,
             .nodes=nodes, .edges=edges, .bans=bans};
    Route r = {0};
    assert(route_find(&m, 0, 3, CAR, &r) == 1);
    check_path(&r, (uint32_t[]){0,2,1,3}, 4, 120);
    route_free(&r);
    assert(route_find(&m, 0, 3, FOOT, &r) == 1);
    check_path(&r, (uint32_t[]){0,1,3}, 3, 80);
    route_free(&r);
    assert(route_find(&m, 0, 3, BIKE, &r) == 0);
    assert(route_find(&m, 3, 0, CAR, &r) == 0);
    assert(route_find(&m, 1, 3, BIKE, &r) == 1);
    check_path(&r, (uint32_t[]){1,3}, 2, 40);
    route_free(&r);
    assert(route_find(&m, 0, 4, CAR, &r) == -1);
    assert(route_find(&m, 4, 1, CAR, &r) == -1);
    assert(route_find(&m, 1, 3, 0, &r) == -1);
    assert(!r.ids && !r.count && !r.dm);
    route_free(&r);
}

static void test_revisit(void)
{
    Node nodes[] = {{-1,0,0}, {0,0,1}, {0,-1,3}, {1,0,4}, {0,0,4}};
    Edge edges[] = {{1,10,CAR,0}, {2,10,CAR,0}, {3,10,CAR,0}, {1,10,CAR,0}};
    Ban bans[] = {{0,2,CAR}};
    Map m = {.node_count=4, .edge_count=4, .ban_count=1,
             .nodes=nodes, .edges=edges, .bans=bans};
    Route r = {0};
    assert(route_find(&m, 0, 3, CAR, &r) == 1);
    check_path(&r, (uint32_t[]){0,1,2,1,3}, 5, 40);
    route_free(&r);
}

static void test_preferences(void)
{
    /* A short service road and a slightly longer main road. */
    Node nodes[] = {{0,0,0}, {0,0,2}, {0,0,3}, {0,0,4}, {0,0,4}};
    Edge edges[] = {{1,100,7,1}, {2,110,7,4}, {3,100,7,1}, {3,110,7,4}};
    Map m = {.node_count=4, .edge_count=4, .nodes=nodes, .edges=edges};
    Route r = {0};
    for (unsigned mode = CAR; mode <= BIKE; mode <<= 1) {
        assert(route_find(&m,0,3,mode,&r) == 1);
        assert(r.ids[1] == (mode == CAR ? 2u : 1u));
        assert(r.dm == (mode == CAR ? 220u : 200u));
        route_free(&r);
    }
}

static void test_empty(void)
{
    Node nodes[3] = {0};
    Map m = {.node_count=2, .nodes=nodes};
    Route r = {0};
    assert(route_find(&m, 1, 1, CAR, &r) == 1);
    check_path(&r, (uint32_t[]){1}, 1, 0);
    route_free(&r);
    assert(route_find(&m, 0, 1, CAR, &r) == 0);
    assert(route_find(NULL, 0, 1, CAR, &r) == -1);
}

static void test_nearby_roads(void)
{
    /* A detached service road at either end of the journey. */
    Node nodes[] = {{0,0,0}, {2,0,1}, {20,0,2}, {480,0,3}, {500,0,4}, {505,0,5}, {0,0,6}};
    Edge edges[] = {{1,20,CAR,1}, {0,20,CAR,1}, {3,4600,CAR,4},
                    {2,4600,CAR,4}, {5,50,CAR,1}, {4,50,CAR,1}};
    Map m = {.node_count=6,.edge_count=6,.nodes=nodes,.edges=edges};
    Point start = {0,0}, end = {500,0}, far = {700,0};
    Route r;
    assert(route_find(&m,0,4,CAR,&r) == 0);
    assert(route_find_near(&m,0,4,CAR,&start,&end,&r) == 1);
    check_path(&r,(uint32_t[]){2,3},2,4600);
    route_free(&r);
    assert(route_find_near(&m,0,4,CAR,&start,&far,&r) == 0);
    assert(route_find_near(&m,0,3,CAR,&start,NULL,&r) == 1);
    check_path(&r,(uint32_t[]){2,3},2,4600);
    route_free(&r);
    /* A 2 m fragment on the nearest driveway would leave a 498 m gap.
       The central road reduces both gaps to just 20 m. */
    assert(route_find_accessible(&m,0,4,CAR,start,end,&r) == 1);
    check_path(&r,(uint32_t[]){2,3},2,4600);
    route_free(&r);
    assert(route_find_accessible(&m,0,4,CAR,start,far,&r) == 1);
    check_path(&r,(uint32_t[]){2,3},2,4600);
    route_free(&r);
}

static void test_recovery(void)
{
    /* The only connection to the last node includes a prohibited turn
       for drivers. Do not ignore that turn or skip the 500 m limit. */
    Node nodes[] = {{0,0,0},{800,0,1},{1300,0,2},{0,0,2}};
    Edge edges[] = {{1,8000,7,0},{2,5000,7,0}};
    Ban ban = {0,1,CAR};
    Map m = {.node_count=3,.nodes=nodes,.edge_count=2,.edges=edges,.bans=&ban,.ban_count=1};
    Point a = {0,0}, b = {1300,0};
    Route r;
    assert(route_find_accessible(&m,0,2,CAR,a,b,&r) == 1);
    check_path(&r,(uint32_t[]){0,1},2,8000);
    route_free(&r);
    assert(route_find_accessible(&m,0,2,BIKE,a,b,&r) == 1);
    check_path(&r,(uint32_t[]){0,1,2},3,13000);
    route_free(&r);
    b.x++;
    assert(route_find_accessible(&m,0,2,CAR,a,b,&r) == 0 && !r.count);

    /* Going back to the start, or moving both pins farther than the
       requested trip, is not a usable substitute. */
    Node isolated[] = {{70,0,0},{-120,0,1},{-200,0,2},{150,0,3},{0,0,3}};
    Edge roads[] = {{1,1900,CAR,0},{0,1900,CAR,0},{3,3500,CAR,0}};
    m = (Map){.node_count=4,.nodes=isolated,.edge_count=3,.edges=roads};
    b.x = 100;
    assert(!route_find_accessible(&m,0,3,CAR,a,b,&r) && !r.ids);
}

/* Compare A* with exhaustive relaxation on small random directed graphs. */
enum { N = 6, E = N * (N - 1) };

static uint32_t reference(const Map *m, uint32_t start, uint32_t goal, unsigned mode)
{
    uint32_t d[E], best = start == goal ? 0 : UINT32_MAX;
    for (uint32_t i = 0; i < m->edge_count; ++i)
        d[i] = i >= m->nodes[start].first && i < m->nodes[start + 1].first &&
               (m->edges[i].modes & mode) ? m->edges[i].dm : UINT32_MAX;
    for (uint32_t k = 0; k < m->edge_count; ++k) {
        int changed = 0;
        for (uint32_t i = 0; i < m->edge_count; ++i) {
            uint32_t n = m->edges[i].to;
            if (d[i] == UINT32_MAX) continue;
            if (n == goal && d[i] < best) best = d[i];
            for (uint32_t j = m->nodes[n].first; j < m->nodes[n+1].first; ++j) {
                if (!(m->edges[j].modes & mode) || d[i] + m->edges[j].dm >= d[j]) continue;
                uint32_t b;
                for (b = 0; b < m->ban_count; ++b)
                    if (m->bans[b].in_edge == i && m->bans[b].out_edge == j &&
                        (m->bans[b].modes & mode)) break;
                if (b == m->ban_count) {
                    d[j] = d[i] + m->edges[j].dm;
                    changed = 1;
                }
            }
        }
        if (!changed) break;
    }
    return best;
}

static void test_random(void)
{
    srand(12345);
    for (int round = 0; round < 64; ++round) {
        Node nodes[N+1];
        Edge edges[E];
        Ban bans[E*N];
        Map m = {.node_count=N, .nodes=nodes, .edges=edges, .bans=bans};
        for (int n = 0; n < N; ++n) {
            nodes[n].x = (int16_t)(rand() % 33 - 16);
            nodes[n].y = (int16_t)(rand() % 33 - 16);
        }
        for (uint32_t n = 0; n < N; ++n) {
            nodes[n].first = m.edge_count;
            for (uint32_t t = 0; t < N; ++t) {
                if (n == t || rand() % 4 == 0) continue;
                int x = nodes[n].x - nodes[t].x, y = nodes[n].y - nodes[t].y;
                uint16_t dm = 1;
                while (dm * dm < 100 * (x * x + y * y)) ++dm;
                edges[m.edge_count++] = (Edge){t, dm, (uint8_t)(1 + rand() % 7), 0};
            }
        }
        nodes[N].first = m.edge_count;
        for (uint32_t i = 0; i < m.edge_count; ++i) {
            uint32_t n = edges[i].to;
            for (uint32_t j = nodes[n].first; j < nodes[n+1].first; ++j)
                if (rand() % 3 == 0) bans[m.ban_count++] = (Ban){i,j,1u+(unsigned)rand()%7};
        }
        for (uint32_t a = 0; a < N; ++a)
            for (uint32_t b = 0; b < N; ++b)
                for (unsigned mode = CAR; mode <= BIKE; mode <<= 1) {
                    Route r = {0};
                    uint32_t expected = reference(&m, a, b, mode);
                    assert(route_find(&m, a, b, mode, &r) == (expected != UINT32_MAX));
                    if (expected != UINT32_MAX) {
                        assert(r.dm == expected && r.count && r.ids[0] == a);
                        assert(r.ids[r.count - 1] == b);
                    }
                    route_free(&r);
                }
    }
}

static void test_capacity(void)
{
    Map m = {.node_count=85000, .edge_count=195000};
    Route r = {0};
    m.nodes = calloc(m.node_count + 1, sizeof(*m.nodes));
    m.edges = malloc(m.edge_count * sizeof(*m.edges));
    assert(m.nodes && m.edges);
    for (int length = 5000; length <= 6000; length += 1000) {
        uint32_t i = 0;
        for (uint32_t n = 0; n < m.node_count; ++n) {
            m.nodes[n].x = (int16_t)(n % 2 ? length : 0);
            m.nodes[n].first = i;
            /* A large parallel fan-out at the start, then a long chain. */
            while (n + 1 < m.node_count && i < m.edge_count - (m.node_count - n - 2))
                m.edges[i++] = (Edge){n + 1, (uint16_t)(length * 10), CAR, 0};
        }
        m.nodes[m.node_count].first = i;
        int result = route_find(&m, 0, m.node_count - 1, CAR, &r);
        if (length == 5000) {
            assert(result == 1 && r.count == m.node_count && r.dm == 4249950000u);
            for (uint32_t n = 0; n < r.count; ++n) assert(r.ids[n] == n);
        } else {
            assert(result == -1 && !r.ids); /* distance exceeds uint32_t */
        }
        route_free(&r);
    }
    free(m.nodes);
    free(m.edges);
}

int main(void)
{
    test_profiles();
    test_preferences();
    test_revisit();
    test_empty();
    test_nearby_roads();
    test_recovery();
    test_random();
    test_capacity();
    puts("Route tests passed.");
    return 0;
}
