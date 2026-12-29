/* Part of region_route.c. A closure lives in the same integer metre grid
   as the road geometry. Test the actual segments, never a shortcut chord. */
enum { CLOSURE_RETRIES=8, CLOSURE_ARCS=32 };
typedef struct { uint32_t from,to,via; } ClosedArc;
typedef struct {
    ClosedArc arcs[CLOSURE_ARCS];
    unsigned count;
} ClosedArcs;

/* Bounds checks avoid almost all multiplications on long routes. A tangent
   counts as closed. Wide-map coordinates fit 64-bit dot/cross products, but
   the squared cross product needs the extra range of a double. */
static int closed_segment(const Roads *db,Point a,Point b)
{
    for (unsigned i=0;i<db->closure_count;i++) {
        const RoadClosure *c=db->closures+i;
        int64_t radius=c->radius;
        int64_t x=(int64_t)c->center.x-a.x,y=(int64_t)c->center.y-a.y;
        int64_t dx=(int64_t)b.x-a.x,dy=(int64_t)b.y-a.y;
        if ((x>radius && x-dx>radius) || (x< -radius && x-dx< -radius) ||
            (y>radius && y-dy>radius) || (y< -radius && y-dy< -radius)) continue;
        int64_t length=dx*dx+dy*dy,along=x*dx+y*dy,rr=radius*radius;
        if (along<=0) {
            if (x*x+y*y<=rr) return 1;
        } else if (along>=length) {
            if ((x-dx)*(x-dx)+(y-dy)*(y-dy)<=rr) return 1;
        } else {
            double cross=(double)(x*dy-y*dx);
            if (cross*cross<=(double)rr*length) return 1;
        }
    }
    return 0;
}

/* Always store keys in travel direction, even for the reverse frontier.
   The middle vertex distinguishes alternate shortcuts with the same ends. */
static int closed_arc(const ClosedArcs *skip,uint32_t from,uint32_t to,uint32_t via)
{
    for (unsigned i=0;i<skip->count;i++) {
        const ClosedArc *a=skip->arcs+i;
        if (from==a->from && to==a->to && via==a->via) return 1;
    }
    return 0;
}
