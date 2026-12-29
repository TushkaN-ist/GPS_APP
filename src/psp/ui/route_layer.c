#include "ui_internal.h"
#include "draw.h"
#include "theme.h"

#include <math.h>
#include <stdlib.h>

/* In north-up mode turn just the vehicle, using the filtered bearing. */
static void vehicle(Point anchor, int uncertain, float direction)
{
    float angle=direction*0.01745329252f;
    float c=cosf(angle),s=sinf(angle);
    int night=theme_is_night();
    uint32_t left = uncertain ? COLOR(f9b451) : night ? COLOR(56ceff) : COLOR(32a4ff);
    uint32_t right = uncertain ? COLOR(c27b11) : night ? COLOR(1974db) : COLOR(1261ec);
    uint32_t rim = night ? COLOR(d7f3ff) : WHITE;
    for (int j = -21; j <= 19; ++j) {
        for (int i = -18; i <= 18; ++i) {
            float local=i*c+j*s, dy=j*c-i*s;
            float dx = fabsf(local);
            float side = (0.445f*(dy+16) - dx)*0.913f;
            float bottom = (7 + dx*0.43f - dy)*0.92f;
            float d = fminf(side,bottom);
            float shadow = fminf(side-0.8f,bottom+1.84f);
            int x = anchor.x+i, y = anchor.y+j;
            if (shadow > -3) pixel(x,y,NAVY,(unsigned)(fminf(shadow+3,1)*145));
            if (d > -2.6f) pixel(x,y,rim,(unsigned)(fminf(d+2.6f,1)*255));
            if (d > -0.5f) pixel(x,y,local < 0 ? left : right,(unsigned)(fminf(d+0.5f,1)*255));
        }
    }
}

/* Keep the sub-metre position for smooth demo motion. The same point
   anchors the original route while confirming a GPS detour. */
static void route_position(const Nav *n, float *x, float *y)
{
    Point a = nav_at(n,n->leg);
    *x = a.x;
    *y = a.y;
    if (n->leg+1 >= n->route.count) return;
    Point b = nav_at(n,n->leg+1);
    float dx = b.x-a.x, dy = b.y-a.y, len = sqrtf(dx*dx+dy*dy);
    if (len < 1) return;
    *x += dx*n->leg_metres/len;
    *y += dy*n->leg_metres/len;
}

/* A 300 km trip can have thousands of line segments. At street zoom,
   skip entire blocks outside the enclosing square of the rotated screen.
   The first segment is always drawn from the actual GPS position. */
static int skip_distant(const Route *route,const MapView *view,uint32_t *i,Point *a)
{
    uint32_t begin=*i-1;
    if (!route->bounds || begin%ROUTE_BLOCK) return 0;
    int x=(int)view->center_x,y=(int)view->center_y,r=310<<view->level;
    uint32_t end=begin;
    while (end+1<route->count) {
        RouteBounds b=route->bounds[end/ROUTE_BLOCK];
        if (b.left<=x+r && b.right>=x-r && b.top<=y+r && b.bottom>=y-r) break;
        end+=ROUTE_BLOCK;
    }
    if (end==begin) return 0;
    *i=end;
    if (end<route->count) *a=view_project(view,route->points[end]);
    return 1;
}

/* A multi-day route has many vertices per pixel in the overview. Collapse
   tiny runs for the overlay alone, then reuse the projections for the halo,
   centre line and arrows. Guidance always sees the full resolution route. */
enum { MAX_OVERVIEW=1024 };
static Point overview[MAX_OVERVIEW];
static uint8_t overview_transit[MAX_OVERVIEW];

/* Rides are ordered by their first vertex. The segment ending at i
   belongs to a ride only after its boarding point. */
static unsigned transit_segment(const Route *r,uint32_t i,unsigned *ride)
{
    while (*ride<r->ride_count && r->rides[*ride].last<i) ++*ride;
    if (*ride<r->ride_count && r->rides[*ride].first<i) return r->rides[*ride].type;
    return 0;
}

uint32_t ui_transit_color(unsigned type,int night)
{
    switch (type) {
    case 1: return night ? COLOR(db9bff) : COLOR(8c35bf);
    case 2: return night ? COLOR(ffae71) : COLOR(cd520d);
    case 3: return night ? COLOR(91ea79) : COLOR(228749);
    case 4: return night ? COLOR(ff8ca5) : COLOR(c32554);
    case 5: return night ? COLOR(60ecdc) : COLOR(00847f);
    default: return night ? MINT : BLUE;
    }
}

static uint32_t overview_path(const Nav *n,const MapView *view,uint32_t first)
{
    const Route *r=&n->route;
    if (view->level<4 || !r->points || first>=r->count || r->count-first<256) return 0;
    int spacing=2<<view->level;
    Point prev=r->points[first-1];
    uint32_t used=0;
    unsigned ride=0;
    for (uint32_t i=first;i<r->count;++i) {
        Point p=r->points[i];
        unsigned type=r->ride_count ? transit_segment(r,i,&ride) : 0;
        int station=ride<r->ride_count && (i==r->rides[ride].first || i==r->rides[ride].last);
        if (!station && i+1<r->count && abs(p.x-prev.x)<spacing && abs(p.y-prev.y)<spacing) continue;
        if (used==MAX_OVERVIEW) return 0;
        if (r->ride_count) overview_transit[used]=type;
        overview[used++]=view_project(view,p);
        prev=p;
    }
    return used;
}

static void chevrons(const Nav *n, const MapView *view, Point a,
                     uint32_t first, uint32_t count, int simplified)
{
    Point end = view_project(view, nav_node(n,n->end));
    uint32_t ink=theme_is_night() ? COLOR(062d58) : WHITE;
    float next = 42;
    for (uint32_t i=first;i<count;++i) {
        if (!simplified && i>first && skip_distant(&n->route,view,&i,&a)) {
            next=42;
            continue;
        }
        Point b = simplified ? overview[i] : view_project(view,nav_at(n,i));
        int dx = b.x-a.x, dy = b.y-a.y;
        float len = sqrtf((float)dx*dx+(float)dy*dy);
        for (; next < len; next += 68) {
            float u = dx/len, v = dy/len;
            int cx = a.x+(int)roundf(next*u), cy = a.y+(int)roundf(next*v);
            int ex = end.x-cx, ey = end.y-cy;
            if ((float)ex*ex + (float)ey*ey < 400 || cx < 0 || cx >= WIDTH || cy < TOP || cy >= FOOTER)
                continue;
            for (int side = -2; side <= 2; side += 4)
                line(cx,cy,cx+(int)roundf(-3*u-side*v),cy+(int)roundf(-3*v+side*u),1,ink);
        }
        next -= len;
        a = b;
    }
}

void ui_pin(Point b)
{
    uint32_t rim=theme_is_night() ? NIGHT_INK : WHITE;
    for (int pass = 0; pass < 2; ++pass) {
        int pad = pass ? 0 : 2;
        uint32_t c = pass ? RED : rim;
        for (int j = 0; j <= 10; ++j) {
            int r = j*7/10+pad;
            rect(b.x-r, b.y-j, 2*r+1, 1, c);
        }
        circle(b.x,b.y-14,9+pad,c);
    }
    circle(b.x,b.y-14,4,rim);
}

/* Dots measure an offset only. Never extend the blue road route across
   an unverified connection to an address, cursor or live GPS point. */
static void offset_line(Point road, Point target, int recovered)
{
    int dx = target.x-road.x, dy = target.y-road.y;
    int length = (int)sqrtf((float)dx*dx + (float)dy*dy);
    uint32_t dot=theme_is_night() ? GOLD : NAVY;
    for (int k = 7; k < length; k += 7) {
        int x = road.x + dx*k/length, y = road.y + dy*k/length;
        if (recovered) circle(x,y,3,WHITE);
        circle(x,y,2,dot);
    }
    if (recovered) {
        circle(road.x,road.y,7,WHITE);
        circle(road.x,road.y,6,NAVY);
        circle(road.x,road.y,4,GOLD);
    }
}

void ui_parking_sign(int x,int y,int small)
{
    int r=small ? 8 : 11, size=small ? NORMAL : LARGE;
    rect(x-r-1,y-r-1,2*r+3,2*r+3,WHITE);
    rect(x-r,y-r,2*r+1,2*r+1,COLOR(1754ba));
    text(x-width(size,"P")/2,y+(small ? 5 : 7),size,WHITE,"P");
}

/* Preserve the true destination, even when a short walk projects onto
   the same pixel as the last road node. The stub points to the road. */
Point ui_parking_badge(const Nav *n,Point road,Point goal,int tracking_y)
{
    Point badge={road.x,road.y-15};
    if (badge.x>420 && badge.y<90) badge.y=90;
    if (badge.x>210 && badge.x<=420) {
        if (n->gps==GPS_OK && badge.y<80) badge.y=80;
        if (n->rerouted && n->travelled<40 && badge.y>55 && badge.y<109) badge.y=109;
    }
    if ((tracking_y || n->cursor) && badge.x<182 && badge.y<106) badge.y=106;
    badge.y=max(TOP+14,min(183,badge.y));
    /* A pin directly beside the arrow can block both the node and
       the first offset. Try the opposite side before moving farther. */
    const int offsets[]={0,-27,27,-54,54};
    for (unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++) {
        int x=road.x+offsets[i];
        if (x<14 || x>WIDTH-15) continue;
        if (abs(x-goal.x)<26 && abs(badge.y-goal.y+12)<31) continue;
        if (tracking_y && abs(x-CX)<28 && abs(badge.y-tracking_y)<32) continue;
        badge.x=x;
        break;
    }
    return badge;
}

static void parking_pin(const Nav *n,Point road,Point target,int tracking_y)
{
    if (road.x<0 || road.x>=WIDTH || road.y<TOP || road.y>=FOOTER) return;
    Point badge=ui_parking_badge(n,road,target,tracking_y);
    line(road.x,road.y,badge.x,badge.y,3,WHITE);
    line(road.x,road.y,badge.x,badge.y,1,NAVY);
    ui_parking_sign(badge.x,badge.y,0);
}

/* Only the verified footpath gets a solid line. Keep any gap between
   the road and the first path node, or the last node and the pin, dotted. */
static void walk_preview(const Nav *n,const MapView *view,Point road,Point target,uint32_t casing)
{
    const Route *walk=n->route.walk;
    if (!walk || !walk->count) return;
    Point start=view_project(view,route_point(n->map,walk,0));
    Point end=view_project(view,route_point(n->map,walk,walk->count-1));
    offset_line(road,start,0);
    uint32_t ink=theme_is_night() ? MINT : COLOR(00816d);
    for (int pass=0;pass<2;++pass) {
        Point a=start;
        for (uint32_t i=1;i<walk->count;++i) {
            if (skip_distant(walk,view,&i,&a)) continue;
            Point b=view_project(view,route_point(n->map,walk,i));
            if (a.x!=b.x || a.y!=b.y)
                line(a.x,a.y,b.x,b.y,pass ? 2 : 4,pass ? ink : casing);
            a=b;
        }
    }
    offset_line(end,target,0);
    if (parking_found(n->parking)) return;
    /* A small dot is enough when the pedestrian symbol would hide
       the destination or sit under the compass. */
    int compact=(abs(road.x-target.x)<30 && abs(road.y-target.y)<32) ||
                (road.x>420 && road.y<100);
    int radius=compact ? 6 : 15;
    int y=compact ? road.y : road.y-12;
    circle(road.x,y,radius+2,casing);
    circle(road.x,y,radius,NAVY);
    if (compact) circle(road.x,y,4,MINT);
    else ui_profile_icon(road.x,y,FOOT,MINT,NAVY);
}

static void path(const Nav *n, const MapView *view, int tracking)
{
    const Route *route = &n->route;
    int night=theme_is_night();
    uint32_t route_color=night ? COLOR(3abcff) : BLUE;
    uint32_t casing=night ? COLOR(05274b) : WHITE;
    int moving = n->playing || n->gps_locked;
    int uncertain = n->gps_suspect || (n->gps != MANUAL && n->gps != GPS_OK);
    RoadClosure closures[16];
    int total=map_road_closures(n->map,n->mode,closures,16);
    for (int i=0;i<total;i++) {
        Point p=view_project(view,closures[i].center);
        if (p.x < -10 || p.x >= WIDTH+10 || p.y < -10 || p.y >= HEIGHT+10) continue;
        circle(p.x,p.y,8,WHITE);
        circle(p.x,p.y,7,COLOR(d13230));
        rect(p.x-5,p.y-2,11,4,WHITE);
    }
    if (route->count >= 2 && !ui_hide_route(n) && !n->arrived) {
        Point origin = moving ? n->position : nav_node(n,n->start);
        int projected = n->off_count || n->approaching || uncertain;
        if (projected) {
            float x, y;
            route_position(n,&x,&y);
            origin = (Point){(int)roundf(x),(int)roundf(y)};
        }
        Point start = tracking && !projected ? (Point){CX,view->anchor_y}
                                                : view_project(view,origin);
        uint32_t first=moving ? n->leg+1 : 1;
        uint32_t simplified=overview_path(n,view,first);
        uint32_t count=simplified ? simplified : route->count;
        if (simplified) first=0;
        for (int pass = 0; pass < 2; ++pass) {
            Point a = start;
            unsigned ride=0;
            for (uint32_t i=first;i<count;++i) {
                if (!simplified && i>first && skip_distant(route,view,&i,&a)) continue;
                Point b = simplified ? overview[i] : view_project(view, nav_at(n,i));
                if (b.x != a.x || b.y != a.y) {
                    uint32_t ink=pass ? route_color : casing;
                    if (pass && route->ride_count) {
                        unsigned type=simplified ? overview_transit[i] : transit_segment(route,i,&ride);
                        if (type) ink=ui_transit_color(type,night);
                    }
                    line(a.x,a.y,b.x,b.y,pass ? 3 : 5,ink);
                }
                a = b;
            }
        }
        chevrons(n,view,start,first,count,simplified!=0);
        for (unsigned j=0;j<route->ride_count;++j) {
            const RailRide *ride=route->rides+j;
            for (int k=0;k<2;++k) {
                uint32_t index=k ? ride->last : ride->first;
                if (index>=route->count || (moving && index<=n->leg)) continue;
                Point p=view_project(view,nav_at(n,index));
                circle(p.x,p.y,7,casing);
                circle(p.x,p.y,6,ui_transit_color(ride->type,night));
                circle(p.x,p.y,3,casing);
            }
        }
        if (n->approaching || (n->start_gap && !moving)) {
            Point from = view_project(view,n->approaching ? n->position : n->from);
            offset_line(start,from,1);
        }
    }
    if (!tracking && !ui_hide_route(n) && (moving || n->arrived || n->start >= 0 ||
                                        n->plan==ORIGIN_ONLY)) {
        Point p = moving ? n->position :
                  n->arrived ? nav_node(n,n->end) :
                  (n->start_gap || n->plan==ORIGIN_ONLY) ? n->from : nav_node(n,n->start);
        Point a = view_project(view, p);
        circle(a.x,a.y+1,10,night ? NIGHT_PANEL : COLOR(8998ac));
        circle(a.x,a.y,10,night ? NIGHT_INK : WHITE);
        circle(a.x,a.y,7,uncertain ? COLOR(c27b11) : night ? COLOR(1974db) : BLUE);
        circle(a.x,a.y,3,WHITE);
    }
    if ((n->plan==TRIP || n->plan==GOAL_ONLY) && !nav_transit(n)) {
        Point b = view_project(view, !n->gps_pending && n->result == ROUTED ? nav_node(n,n->end) : n->to);
        int parked=parking_found(n->parking) && !n->walking && n->result==ROUTED;
        if (*n->destination || n->end_gap || n->walk_dm || n->walking || parked) {
            Point target = view_project(view,n->to);
            if (!ui_hide_route(n)) {
                if (n->walk_dm) walk_preview(n,view,b,target,casing);
                else offset_line(b,target,n->end_gap && !n->arrived && !parked);
                if (parked) parking_pin(n,b,target,tracking ? view->anchor_y : 0);
            }
            b = target;
        }
        ui_pin(b);
    }
    if (n->place_name[0]) ui_pin(view_project(view,n->place));
    if (tracking) vehicle((Point){CX,view->anchor_y}, uncertain,
                          n->north_up ? n->heading.angle : 0);
    if ((n->cursor && !(n->place_name[0] && n->center.x==n->place.x &&
                        n->center.y==n->place.y)) || n->start_menu) {
        for (int i = 0; i < 2; i++) {
            uint32_t c = night ? (i ? WHITE : NIGHT_PANEL) : (i ? NAVY : WHITE);
            int r = i ? 1 : 2;
            for (int k = -1; k <= 1; k += 2) {
                line(CX+5*k,CY,CX+11*k,CY,r,c);
                line(CX,CY+5*k,CX,CY+11*k,r,c);
            }
        }
    }
}

int ui_draw_route_map(const Nav *n,MapView *view,int tracking,uint32_t *frame)
{
    if (tracking && n->playing) route_position(n,&view->center_x,&view->center_y);
    int valid=view_draw_trip(view,n->map,n->detail,frame);
    path(n,view,tracking);
    return valid;
}
