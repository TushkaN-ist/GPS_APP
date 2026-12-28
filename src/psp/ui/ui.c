#include "street_names.h"
#include "translit.h"
#include "lang.h"
#include "ui.h"
#include "place_panel.h"
#include "theme.h"
#include "draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

/* During recovery none of the usual map or address streams is usable. */
void ui_storage(uint32_t *frame)
{
    draw_begin(frame);
    rect(0,0,WIDTH,HEIGHT,NIGHT_PANEL);
    rect(0,0,WIDTH,TOP,NAVY);
    text(18,21,TITLE,WHITE,tr(RESUMING));
    text(24,100,LARGE,GOLD,tr(STICK_ERROR));
    text(24,132,NORMAL,WHITE,tr(STICK_CHECK));
    text(24,154,NORMAL,MUTED,tr(STICK_RETRY));
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(18,1,COLOR(80baff),tr(RETRY));
    button(164,0,COLOR(ff8087),tr(EXIT_APP));
}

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

/* A trusted position lets us keep the path on screen through a GPS
   outage. The marker stays amber until live measurements resume. */
static int hide_route(const Nav *n)
{
    return n->gps_pending || (n->gps != MANUAL && !n->gps_locked);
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

static uint32_t transit_color(unsigned type,int night)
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

static void chevrons(const Nav *n, const MapView *view, Point a, uint32_t simplified)
{
    int moving = n->playing || n->gps_locked;
    Point end = view_project(view, nav_node(n,n->end));
    uint32_t ink=theme_is_night() ? COLOR(062d58) : WHITE;
    float next = 42;
    uint32_t first=simplified ? 0 : moving ? n->leg+1 : 1;
    uint32_t count=simplified ? simplified : n->route.count;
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

static void pin(Point b)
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

static void parking_sign(int x,int y,int small)
{
    int r=small ? 8 : 11, size=small ? NORMAL : LARGE;
    rect(x-r-1,y-r-1,2*r+3,2*r+3,WHITE);
    rect(x-r,y-r,2*r+1,2*r+1,COLOR(1754ba));
    text(x-width(size,"P")/2,y+(small ? 5 : 7),size,WHITE,"P");
}

/* Preserve the true destination, even when a short walk projects onto
   the same pixel as the last road node. The stub points to the road. */
static Point parking_badge(const Nav *n,Point road,Point goal,int tracking_y)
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
    Point badge=parking_badge(n,road,target,tracking_y);
    line(road.x,road.y,badge.x,badge.y,3,WHITE);
    line(road.x,road.y,badge.x,badge.y,1,NAVY);
    parking_sign(badge.x,badge.y,0);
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
    if (route->count >= 2 && !hide_route(n) && !n->arrived) {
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
                        if (type) ink=transit_color(type,night);
                    }
                    line(a.x,a.y,b.x,b.y,pass ? 3 : 5,ink);
                }
                a = b;
            }
        }
        chevrons(n,view,start,simplified);
        for (unsigned j=0;j<route->ride_count;++j) {
            const RailRide *ride=route->rides+j;
            for (int k=0;k<2;++k) {
                uint32_t index=k ? ride->last : ride->first;
                if (index>=route->count || (moving && index<=n->leg)) continue;
                Point p=view_project(view,nav_at(n,index));
                circle(p.x,p.y,7,casing);
                circle(p.x,p.y,6,transit_color(ride->type,night));
                circle(p.x,p.y,3,casing);
            }
        }
        if (n->approaching || (n->start_gap && !moving)) {
            Point from = view_project(view,n->approaching ? n->position : n->from);
            offset_line(start,from,1);
        }
    }
    if (!tracking && !hide_route(n) && (moving || n->arrived || n->start >= 0 ||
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
            if (!hide_route(n)) {
                if (n->walk_dm) walk_preview(n,view,b,target,casing);
                else offset_line(b,target,n->end_gap && !n->arrived && !parked);
                if (parked) parking_pin(n,b,target,tracking ? view->anchor_y : 0);
            }
            b = target;
        }
        pin(b);
    }
    if (n->place_name[0]) pin(view_project(view,n->place));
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

static void arrow(int x, int y)
{
    for (int j = 0; j < 17; ++j) {
        int w = (j*7+6)/16, cut = max(0,j-12);
        rect(x-w,y+j,w-cut+1,1,MINT);
        rect(x+cut,y+j,w-cut+1,1,COLOR(36bece));
    }
}

static void distance_string(char *buf, int m)
{
    if (m >= 1000)
        snprintf(buf,40,tr(DISTANCE_KM),(m+5)/1000,((m+5)%1000)/10);
    else
        snprintf(buf,40,tr(DISTANCE_M),m);
}

static int walk_metres(const Nav *n)
{
    return max(1,(int)((n->walk_dm+5)/10));
}

static const char *transit_kind(const RailRide *ride)
{
    static const Message types[]={TXT_TRANSIT_STOP,TXT_METRO,TXT_COMMUTER,TXT_BUS,TXT_TRAM,TXT_TROLLEY};
    unsigned type=ride->type;
    if (type==2 && ride->scheduled==2 && !strcmp(ride->line,"14")) return tr(MCC);
    return lang_text(types[type<sizeof(types)/sizeof(types[0]) ? type : 0]);
}

static const char *timetable_label(const RailRide *rides,unsigned count)
{
    unsigned exact=0,interval=0,rail=0;
    for (unsigned i=0;i<count;i++) {
        exact+=rides[i].scheduled==1;
        interval+=rides[i].scheduled==2;
        rail+=rides[i].type==2;
    }
    if (!exact && !interval) return tr(BUS_PLAN_ESTIMATE);
    if (interval==count) return tr(TIMETABLE_INTERVAL);
    if (exact!=count) return tr(BUS_PLAN_MIXED);
    if (!rail) return tr(TIMETABLE_BUS);
    return rail==count ? tr(TIMETABLE_RAIL) : tr(TIMETABLE_ARCHIVE);
}

static void departure_time(char buf[12],unsigned seconds,int scheduled)
{
    snprintf(buf,12,"%s%02u:%02u%s",scheduled==2 ? "~" : "",
             seconds/3600%24,seconds/60%60,seconds>=86400 ? "+1" : "");
}

static void station_times(const RailRide *ride,const RailRide *transfer,int board,int gps,int top,int w)
{
    char times[96],note[96],departure[12],arrival[12];
    departure_time(departure,ride->departure,ride->scheduled);
    departure_time(arrival,ride->arrival,ride->scheduled);
    snprintf(times,sizeof(times),"%s - %s  %s",departure,arrival,tr(BUS_PLAN_TIME));
    if (board) {
        unsigned minutes=ride->wait/60,seconds=ride->wait%60;
        /* The original wait is a planning allowance, not a live countdown. */
        if (ride->scheduled==2)
            snprintf(note,sizeof(note),gps ? tr(INTERVAL_GPS) : tr(INTERVAL_WAIT),minutes+!!seconds);
        else if (gps && minutes) snprintf(note,sizeof(note),tr(BUS_PLAN_GPS_MIN),minutes+!!seconds);
        else if (gps) snprintf(note,sizeof(note),tr(BUS_PLAN_GPS_SEC),seconds);
        else if (!seconds) snprintf(note,sizeof(note),tr(BUS_PLAN_WAIT),minutes);
        else if (!minutes) snprintf(note,sizeof(note),tr(BUS_PLAN_WAIT_SEC),seconds);
        else snprintf(note,sizeof(note),tr(BUS_PLAN_WAIT_BOTH),minutes,seconds);
    } else if (transfer && transfer->scheduled) {
        char next[12];
        departure_time(next,transfer->departure,transfer->scheduled);
        snprintf(times,sizeof(times),tr(BUS_PLAN_EXIT),arrival);
        snprintf(note,sizeof(note),tr(BUS_PLAN_NEXT),next);
    } else {
        snprintf(note,sizeof(note),"%s",timetable_label(ride,1));
    }
    int size=width(NORMAL,times)+width(NORMAL,note)>w-35 ? SMALL : NORMAL;
    int left=width(size,times);
    if (left+width(size,note)>w-35) {
        /* Reserve both clocks even alongside the GPS speed badge. */
        if (!board && transfer && transfer->scheduled)
            snprintf(times,sizeof(times),"%s %s",arrival,tr(BUS_PLAN_TIME));
        else snprintf(times,sizeof(times),"%s-%s %s",departure,arrival,tr(BUS_PLAN_TIME));
        left=width(size,times);
    }
    int space=w-35-left;
    if (space<width(size,note)) {
        if (board && ride->scheduled==2) {
            snprintf(note,sizeof(note),tr(INTERVAL_COMPACT),ride->wait/60+!!(ride->wait%60));
            space+=6;
        } else if (!board && !(transfer && transfer->scheduled)) {
            snprintf(times,sizeof(times),"%s %s",arrival,tr(BUS_PLAN_TIME));
            space=w-35-width(size,times);
        }
    }
    fitted(22,top+59,size,MINT,times,w-26);
    if (space>16) fitted(w-4-min(space,width(size,note)),top+59,size,GOLD,note,space);
}

/* The railway database uses operating names, often too wide for a
   480-pixel display. Show the passenger-facing Moscow terminal instead. */
static const char *terminal_name(const char *s)
{
    static const char *const labels[][2]={
        {"Москва-Пассажирская-Ярославская","Ярославский вокзал"},
        {"Москва-Пассажирская-Смоленская","Белорусский вокзал"},
        {"Москва-Пассажирская-Курская","Курский вокзал"},
        {"Москва-Пассажирская-Казанская","Казанский вокзал"},
        {"Москва-Пассажирская-Киевская","Киевский вокзал"},
        {"Москва-Пассажирская-Павелецкая","Павелецкий вокзал"},
        {"Москва-Пассажирская","Ленинградский вокзал"},
        {"Москва-Бутырская","Савёловский вокзал"},
        {"Москва-Рижская","Рижский вокзал"}
    };
    for (unsigned i=0;i<sizeof(labels)/sizeof(labels[0]);++i)
        if (!strcmp(s,labels[i][0])) return labels[i][1];
    return s;
}

static void station_card(const RailRide *ride,const RailRide *transfer,int board,int gps,const char *distance,int top,int space)
{
    const char *station=board ? ride->name : ride->to, *route_name=ride->line;
    if (ride->scheduled==1 && ride->type==2) station=terminal_name(station);
    const char *connection=transfer ? transfer->line : "";
    char name[192],service[96],link[96],title[192],action[96],change[192];
    if (translit_latin(lang_code())) {
        translit_name(name,sizeof(name),station,lang_code());
        translit_name(service,sizeof(service),route_name,lang_code());
        translit_name(link,sizeof(link),connection,lang_code());
        station=name;
        route_name=service;
        connection=link;
    }
    if (!*station) station=ride->type>=3 ? tr(TRANSIT_STOP) : tr(STATION);
    snprintf(title,sizeof(title),"%s  %s",transit_kind(ride),route_name);
    snprintf(action,sizeof(action),"%s  %s",board ? tr(TRAIN_BOARD) : tr(TRAIN_EXIT),distance);
    int action_size=width(NORMAL,action)>136 ? SMALL : NORMAL;
    int right=min(136,width(action_size,action));
    if (width(SMALL,title)+right+36>space) {
        snprintf(action,sizeof(action),"%s  %s",board ? tr(BUS_PLAN_BOARD) : tr(BUS_PLAN_OFF),distance);
        action_size=SMALL;
        right=min(136,width(action_size,action));
        if (ride->scheduled==1 && ride->type==2 && width(SMALL,title)+right+36>space)
            snprintf(title,sizeof(title),"%s",route_name);
    }
    int station_width=width(TITLE,station);
    int label_size=station_width>space-26 ? NORMAL : TITLE;
    if (label_size==NORMAL) station_width=width(NORMAL,station);
    int preview=0;
    if (transfer && *connection) {
        /* Reserve the full stop name before adding an onward line. A
           compact line number alone can fit even with the GPS panel. */
        snprintf(change,sizeof(change),"%s %s",transit_kind(transfer),connection);
        int room=space-26-station_width;
        if (width(NORMAL,change)+24<=room) connection=change;
        int need=width(NORMAL,connection)+24;
        if (need<=room) preview=need;
    }
    int w=min(space,max(222,max(station_width+26+preview,width(NORMAL,title)+right+36)));
    if (ride->scheduled) w=space;
    int height=ride->scheduled ? 66 : 49;
    int service_size=width(NORMAL,title)>w-right-36 ? SMALL : NORMAL;
    uint32_t accent=transit_color(ride->type,1);
    if (theme_is_night()) rect(8,top-1,w+2,height+2,COLOR(37506b));
    rect(9,top,w,height,theme_is_night() ? NIGHT_PANEL : NAVY);
    rect(9,top,4,height,accent);
    fitted(22,top+17,service_size,accent,title,w-right-36);
    fitted(w-right-3,top+17,action_size,MINT,action,right);
    fitted(22,top+39,label_size,WHITE,station,w-26-preview);
    if (preview) {
        int x=w+20-preview, y=top+35;
        uint32_t color=transit_color(transfer->type,1);
        line(x-14,y-4,x-10,y,1,color);
        line(x-14,y+4,x-10,y,1,color);
        text(x,top+39,NORMAL,color,connection);
    }
    if (ride->scheduled) station_times(ride,transfer,board,gps,top,w);
}

/* Keep the pickup clock visible when walking directions precede the stop.
   Never skip an earlier ride with only estimated service. */
static void walking_departure(const Nav *n,int top,int space)
{
    if (n->route.timetable!=1 || n->ferries) return;
    for (unsigned i=0;i<n->route.ride_count;i++) {
        const RailRide *ride=&n->route.rides[i];
        if (n->leg>=ride->last) continue;
        if (!ride->scheduled || n->leg>=ride->first) return;
        char converted[96],title[192],clock[12],when[64];
        const char *service=ride->line;
        if (translit_latin(lang_code())) {
            translit_name(converted,sizeof(converted),service,lang_code());
            service=converted;
        }
        snprintf(title,sizeof(title),"%s  %s",transit_kind(ride),service);
        departure_time(clock,ride->departure,ride->scheduled);
        snprintf(when,sizeof(when),"%s  %s",clock,tr(BUS_PLAN_TIME));
        int right=min(122,width(NORMAL,when));
        if (ride->scheduled==1 && ride->type==2 && width(NORMAL,title)+right+36>space)
            snprintf(title,sizeof(title),"%s",service);
        int w=min(space,width(NORMAL,title)+right+42);
        uint32_t color=transit_color(ride->type,1);
        rect(9,top,w,21,theme_is_night() ? NIGHT_PANEL : NAVY);
        rect(9,top,4,21,color);
        fitted(22,top+15,NORMAL,color,title,w-right-36);
        fitted(w-right-3,top+15,NORMAL,MINT,when,right);
        return;
    }
}

static void turn_card(const Nav *n, Maneuver next, const MapView *view, int space)
{
    if (next.type == TURN_NONE || n->arrived) return;
    int near = next.metres <= maneuver_near(n->mode);
    uint32_t accent = near ? GOLD : MINT;
    int handoff=next.type==TURN_ARRIVE && n->walk_dm;
    int parking=!n->walking && !nav_transit(n) && parking_found(n->parking);
    int to_parking=parking && next.type==TURN_ARRIVE;
    char dist[40];
    distance_string(dist,handoff && !to_parking && !next.metres ? walk_metres(n) : next.metres);
    const RailRide *ride=maneuver_station(&n->route,next);
    int w = max(n->end_gap && next.type == TURN_ARRIVE ? 148 : 127,56+width(LARGE,dist));
    if (to_parking || handoff)
        w=min(space,max(w,56+width(NORMAL,to_parking ? tr(TO_PARKING) : tr(WALK_IN))));
    if (ride) w=space;
    int left=9,top=41;
    if (!n->follow && !n->cursor && n->gps==MANUAL) {
        Point dest=view_project(view,n->to), start=view_project(view,n->from);
        int extra=ride ? (ride->scheduled ? 17 : 0) :
                  (n->route.timetable==1 && n->route.ride_count && next.type!=TURN_ARRIVE ? 23 : 0);
        if ((dest.x<w+24 && dest.y<117+extra) || (start.x<w+24 && start.y<102+extra)) top=146-extra;
        if (n->walk_dm || parking) {
            /* The third marker may occupy the remaining left corner.
               Try both sides, reserving room for the compass and caption. */
            Point stop=view_project(view,nav_node(n,n->end));
            if (parking) stop=parking_badge(n,stop,dest,0);
            for (int i=0;i<4;i++) {
                int x=i<2 ? 9 : WIDTH-50-w, y=i%2 ? 146 : 41;
                if (dest.x>x-14 && dest.x<x+w+14 && dest.y>y-4 && dest.y<y+78) continue;
                if (start.x>x-13 && start.x<x+w+13 && start.y>y-13 && start.y<y+62) continue;
                if (stop.x>x-20 && stop.x<x+w+20 && stop.y>y-16 && stop.y<y+81) continue;
                left=x; top=y;
                break;
            }
        }
    }
    if (ride) {
        const RailRide *transfer=next.type==TURN_ALIGHT ? route_ride(&n->route,ride->last) : NULL;
        /* Show the next departure before leaving the vehicle even when
           there is a separate walking leg between the two platforms. */
        if (!transfer && next.type==TURN_ALIGHT && ride+1<n->route.rides+n->route.ride_count &&
            ride[1].scheduled) transfer=ride+1;
        station_card(ride,transfer,next.type==TURN_BOARD,n->gps!=MANUAL,dist,top,w);
        return;
    }
    uint32_t bg=theme_is_night() ? NIGHT_PANEL : NAVY;
    if (theme_is_night()) rect(left-1,top-1,w+2,51,COLOR(37506b));
    rect(left,top,w,49,bg);
    rect(left,top,3,49,accent);
    const char *action;
    int x=left+24,y=top+24;
    if (to_parking) {
        action=tr(TO_PARKING);
        parking_sign(x,y,0);
    } else if (handoff) {
        action=next.metres ? tr(WALK_IN) : tr(WALK);
        ui_profile_icon(x,y,FOOT,accent,bg);
    } else if (next.type == TURN_ARRIVE) {
        action = n->end_gap ? tr(TO_END) : nav_has_next_stop(n) ? tr(WP_TO) : tr(TO_GOAL);
        line(x-7,y+11,x-7,y-11,1,accent);
        for (int i = 0; i < 13; ++i)
            rect(x-5+i,y-11+i/2,1,13-i,accent);
    } else if (next.type == TURN_UTURN) {
        action = tr(UTURN);
        line(x+8,y+11,x+8,y-5,2,accent);
        line(x+8,y-5,x+4,y-10,2,accent);
        line(x+4,y-10,x-3,y-10,2,accent);
        line(x-3,y-10,x-7,y-5,2,accent);
        line(x-7,y-5,x-7,y+6,2,accent);
        for (int k = -1; k <= 1; k += 2)
            line(x-7,y+6,x-7+k*5,y,2,accent);
    } else {
        int side = next.type == TURN_RIGHT ? 1 : -1;
        action = side > 0 ? tr(RIGHT) : tr(LEFT);
        line(x-7*side,y+11,x-7*side,y-1,2,accent);
        line(x-7*side,y-1,x-3*side,y-5,2,accent);
        line(x-3*side,y-5,x+10*side,y-5,2,accent);
        for (int k = -1; k <= 1; k += 2)
            line(x+10*side,y-5,x+4*side,y-5+k*6,2,accent);
    }
    fitted(left+46,top+18,NORMAL,accent,action,w-50);
    text(left+45,top+40,LARGE,WHITE,dist);
    if (next.type!=TURN_ARRIVE) walking_departure(n,top+51,space);
}

static void compass(float bearing)
{
    circle(455,56,17,theme_is_night() ? COLOR(617c97) : WHITE);
    circle(455,56,15,NAVY);
    float angle = bearing * 0.01745329252f;
    float c = cosf(angle), s = sinf(angle);
    for (int j = -12; j <= 12; ++j) {
        for (int i = -12; i <= 12; ++i) {
            float x = i*c-j*s, y = i*s+j*c;
            float d = 4.5f - fabsf(x) - 0.36f*fabsf(y);
            if (d > 0) pixel(455+i,56+j,y < 0 ? COLOR(ff6469) : WHITE,
                             (unsigned)(fminf(1,d)*255));
        }
    }
    circle(455,56,2,NAVY);
}

enum { START_HINT = FOOTER-31 };

static void map_legend(const Nav *n, float bearing)
{
    compass(bearing);
    const int scale[] = {50,100,200,500,1000,2000,5000,10000,20000,40000,80000,160000,320000,640000};
    int m = scale[n->level], w = m>>n->level;
    char info[32];
    snprintf(info,sizeof(info),"%d %s",m < 1000 ? m : m/1000,m < 1000 ? tr(M) : tr(KM));
    uint32_t bg=theme_is_night() ? NIGHT_PANEL : WHITE;
    uint32_t fg=theme_is_night() ? NIGHT_INK : NAVY;
    int bottom=n->start_menu ? START_HINT : FOOTER;
    rect(7,bottom-24,w+12,21,bg);
    text(13+(w-width(SMALL,info))/2,bottom-13,SMALL,fg,info);
    rect(13,bottom-8,w,2,fg);
    rect(13,bottom-11,2,4,fg);
    rect(11+w,bottom-11,2,4,fg);
    const char *credit = "© OpenStreetMap contributors  /  ODbL";
    w = width(SMALL,credit);
    rect(WIDTH-w-10,bottom-14,w+10,14,bg);
    text(WIDTH-w-5,bottom-3,SMALL,fg,credit);
}

void ui_snowflake(int x,int y,uint32_t ink)
{
    line(x,y-8,x,y+8,1,ink);
    for (int d=-1;d<=1;d+=2) line(x-7,y+4*d,x+7,y-4*d,1,ink);
}

void ui_profile_icon(int x,int y,unsigned mode,uint32_t ink,uint32_t bg)
{
    if (mode==CAR) {
        for (int i=0;i<7;i++) rect(x-7-i/2,y-9+i,15+2*(i/2),1,ink);
        for (int i=0;i<5;i++) rect(x-5-i/2,y-7+i,11+2*(i/2),1,bg);
        rect(x-12,y-2,25,9,ink);
        for (int s=-1;s<=1;s+=2) {
            rect(x+8*s-2,y+5,5,5,ink);
            circle(x+8*s,y+2,2,bg);
        }
        rect(x-4,y+3,9,2,bg);
    } else if (mode==FOOT) {
        circle(x+3,y-10,3,ink);
        line(x+1,y-5,x-2,y+2,2,ink);
        line(x+1,y-5,x-6,y-3,1,ink);
        line(x-6,y-3,x-8,y+1,1,ink);
        line(x+1,y-5,x+5,y,1,ink);
        line(x+5,y,x+9,y,1,ink);
        line(x-2,y+2,x+4,y+5,1,ink);
        line(x+4,y+5,x+6,y+11,1,ink);
        line(x-2,y+2,x-4,y+7,1,ink);
        line(x-4,y+7,x-9,y+11,1,ink);
    } else {
        for (int s=-1;s<=1;s+=2) {
            circle(x+s*9,y+5,6,ink);
            circle(x+s*9,y+5,4,bg);
        }
        line(x-9,y+5,x-3,y-4,1,ink);
        line(x-9,y+5,x,y+5,1,ink);
        line(x-4,y-7,x,y+5,1,ink);
        line(x,y+5,x+6,y-4,1,ink);
        line(x-3,y-4,x+6,y-4,1,ink);
        line(x+5,y-8,x+9,y+5,1,ink);
        rect(x+4,y-9,6,2,ink);
        rect(x-7,y-8,6,2,ink);
    }
}

static void mode_choices(const Nav *n,float bearing)
{
    const char *names[]={tr(CAR),tr(WALK),tr(BIKE),tr(MAP_ONLY)};
    rect(0,0,WIDTH,TOP,NAVY);
    arrow(18,7);
    text(35,22,LARGE,WHITE,tr(MODE_TITLE));
    for (int s=-1;s<=1;s+=2) {
        line(393,16+4*s,397,16+8*s,1,MINT);
        line(401,16+4*s,397,16+8*s,1,MINT);
    }
    text(410,21,NORMAL,MUTED,tr(CHOOSE));
    map_legend(n,bearing);
    rect(45,48,390,172,NIGHT_PANEL);
    rect(46,49,388,170,COLOR(425d76));
    rect(47,50,386,168,NAVY);
    for (int i=0;i<4;i++) {
        unsigned mode=CAR<<i;
        int y=71+42*i;
        int selected=n->mode_menu==mode;
        uint32_t bg=selected ? COLOR(2554be) : NAVY;
        if (selected) {
            rect(47,y-21,386,42,bg);
            rect(47,y-21,4,42,MINT);
        } else if (i && n->mode_menu!=(mode>>1))
            rect(62,y-21,356,1,COLOR(364f66));
        if (mode==MAP_CHOICE) {
            uint32_t ink=selected ? MINT : MUTED;
            for (int j=0;j<3;j++) {
                int x=65+j*8, dy=j==1 ? 3 : -3;
                line(x,y-8-dy/2,x+8,y-8+dy/2,1,ink);
                line(x,y+8-dy/2,x+8,y+8+dy/2,1,ink);
                line(x,y-8-dy/2,x,y+8-dy/2,1,ink);
            }
            line(89,y-9,89,y+7,1,ink);
        } else {
            ui_profile_icon(77,y,mode,selected ? MINT : MUTED,bg);
            int winter=map_winter(mode);
            const char *season=winter ? tr(WINTER) : tr(SUMMER);
            pill(241,y-11,73,22,winter ? COLOR(214568) : COLOR(483b27));
            fitted(277-min(width(NORMAL,season),63)/2,y+5,NORMAL,
                   winter ? COLOR(ade4ff) : GOLD,season,63);
        }
        fitted(107,y+6,LARGE,WHITE,names[i],mode==MAP_CHOICE ? 206 : 130);
        if (n->plan==BROWSE && mode==n->mode)
            fitted(326,y+4,NORMAL,MUTED,tr(FOR_TRIP),102);
        if (mode==(n->plan==BROWSE ? MAP_CHOICE : n->mode)) {
            fitted(326,y+4,NORMAL,MINT,tr(CURRENT),71);
            line(401,y,406,y+5,1,MINT);
            line(406,y+5,416,y-6,1,MINT);
        }
    }
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(21,1,COLOR(80baff),n->mode_menu==MAP_CHOICE && (n->plan!=BROWSE || n->place_name[0]) ?
           tr(MAP_CLEAR) : tr(SELECT));
    if (n->mode_menu!=MAP_CHOICE) button(122,3,MINT,tr(SETTINGS));
    pill(227,250,42,16,COLOR(364f66));
    text(231,262,SMALL,WHITE,"START");
    fitted(274,262,NORMAL,MINT,tr(WP_TITLE),122);
    button(401,0,COLOR(ff8087),tr(CANCEL));
}

static void start_choices(const Nav *n,int valid)
{
    rect(0,0,WIDTH,TOP,NAVY);
    arrow(18,7);
    text(35,21,TITLE,WHITE,tr(ORIGIN));
    if ((n->plan==TRIP || n->plan==GOAL_ONLY) && !nav_transit(n)) {
        circle(336,16,4,COLOR(ff737e));
        text(348,20,NORMAL,MUTED,tr(KEEP_DEST));
    }
    map_legend(n,0);
    if (!valid) {
        const char *error=tr(READ_ERROR);
        pill(9,41,width(NORMAL,error)+22,22,NAVY);
        text(20,56,NORMAL,GOLD,error);
    }

    rect(0,START_HINT,WIDTH,FOOTER-START_HINT,COLOR(192f46));
    rect(0,START_HINT,3,FOOTER-START_HINT,MINT);
    circle(22,228,7,MINT);
    text(22-width(SMALL,"i")/2,232,SMALL,NAVY,"i");
    text(37,233,NORMAL,WHITE,tr(ORIGIN_HINT));
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(21,3,MINT,tr(MY_POSITION));
    button(188,1,COLOR(80baff),tr(MAP_POINT));
    button(414,0,COLOR(ff8087),tr(BACK));
}

static const char *parking_status(const Nav *n)
{
    if (n->walking || n->plan!=TRIP || hide_route(n)) return "";
    switch (n->parking) {
    case PARK_UNKNOWN: return tr(PARK_FEE_UNSET);
    case PARK_UNPAID: return tr(PARK_FEE_FREE);
    case PARK_CHARGED: return tr(PARK_FEE_PAID);
    case PARK_MISSING: return tr(PARK_NO_DATA);
    case PARK_NOT_FOUND: return tr(PARK_NO_MATCH);
    default: return "";
    }
}

static void destination_label(const Nav *n, const MapView *view)
{
    char gap[128] = {0};
    char walk[96] = {0};
    const char *parking=parking_status(n);
    int found=parking_found(n->parking) && !n->walking;
    int start = !n->arrived && !n->playing && n->gps == MANUAL ? n->start_gap : 0;
    int end = nav_transit(n) || n->walk_dm || found ? 0 : n->end_gap;
    if (n->walk_dm && !hide_route(n)) {
        char distance[40];
        distance_string(distance,walk_metres(n));
        snprintf(walk,sizeof(walk),tr(WALK_NEXT),distance);
    }
    if (n->approaching && n->gps == GPS_OK) {
        Point a = nav_node(n,n->start);
        int d = (int)roundf(hypotf(n->position.x-a.x,n->position.y-a.y));
        snprintf(gap,sizeof(gap),*parking ? tr(PARK_APPROACH) : tr(GAP_APPROACH),d);
    } else if (start && end) {
        snprintf(gap,sizeof(gap),tr(GAP_BOTH),start,end);
    } else if (start) {
        snprintf(gap,sizeof(gap),tr(GAP_START),start);
    } else if (end) {
        snprintf(gap,sizeof(gap),tr(GAP_END),end);
    }
    const char *name=n->place_name[0] ? n->place_name : n->destination;
    if (!*gap && !*walk && !*name && !*parking) return;
    if (*gap && *walk && *parking && *name) {
        /* Only the start offset remains. Put it between the scale bar
           and attribution instead of hiding the destination or distance. */
        int w=min(146,width(SMALL,gap)+16);
        rect(102,222,w,18,NAVY);
        fitted(110,235,SMALL,GOLD,gap,w-16);
        *gap=0;
    }
    const char *destination=lang_map(name);
    char path[MAP_PATH],label[ADDRESS_SIZE*2];
    if (*name && destination==name) {
        const Map *map=n->detail ? n->detail : n->map;
        street_address(map_path(map,"tiles.nam",path) ? path : "",destination,label,sizeof(label));
        destination=label;
    }
    char numbered[ADDRESS_SIZE*2+64];
    if (n->stops>1 && !n->place_name[0]) {
        char progress[56];
        snprintf(progress,sizeof(progress),nav_has_next_stop(n) ? tr(WP_PROGRESS) : tr(WP_END),
                 n->stop,n->stops);
        snprintf(numbered,sizeof(numbered),"%s   %s",progress,destination);
        destination=numbered;
    }
    /* Keep parking and the onward distance legible, including when a
       recovered start also needs a warning. Trim the address first. */
    int psize=*parking && *gap ? SMALL : NORMAL;
    int pad=found ? 40 : 22;
    int p=*parking ? min(192,width(psize,parking)+pad) : 0;
    int size=(*walk && *name) || p ? SMALL : NORMAL;
    int f=*walk ? min(p && *gap ? 164 : 204,width(psize,walk)+22) : 0;
    int room=(f || p ? 460 : 360)-f-p;
    int max_gap=p ? room-(*name ? 60 : 0) : f ? (*name ? 192 : room) : 310;
    int g=*gap ? min(max_gap,width(size,gap)+22) : 0;
    int a=*name ? min(room-g,width(NORMAL,destination)+34) : 0;
    int span=a+g+p+f,x=CX-span/2;
    int y=f || p || n->walking ? 198 : 204;
    /* Keep a long address clear of the finish pin in the route overview. */
    Point pin_at=view_project(view,n->place_name[0] ? n->place : n->to);
    if ((n->place_name[0] || !nav_transit(n)) && pin_at.y>=y-4 && pin_at.y<=y+52) {
        if (pin_at.x+16+span<=WIDTH-8) x=max(x,pin_at.x+16);
        else if (pin_at.x-16-span>=8) x=min(x,pin_at.x-16-span);
    }
    rect(x,y,span,22,NAVY);
    if (a) {
        circle(x+11,y+11,4,nav_has_next_stop(n) ? GOLD : COLOR(ff737e));
        int font=p && width(NORMAL,destination)>a-28 ? SMALL : NORMAL;
        fitted(x+22,y+15,font,WHITE,destination,a-28);
    }
    if (g) {
        rect(x+a,y+3,2,16,GOLD);
        fitted(x+a+11,y+15,size,GOLD,gap,g-22);
    }
    if (p) {
        int left=x+a+g;
        if (found) parking_sign(left+15,y+11,1);
        else rect(left,y+3,2,16,GOLD);
        uint32_t ink=n->parking==PARK_UNPAID ? MINT : GOLD;
        fitted(left+pad-10,y+15,psize,ink,parking,p-pad);
    }
    if (f) {
        rect(x+a+g+p,y+3,2,16,MINT);
        fitted(x+a+g+p+11,y+15,psize,MINT,walk,f-22);
    }
}

static void chrome(const Nav *n, int valid, Maneuver next, float bearing, const MapView *view)
{
    const char *mode = n->mode == CAR ? tr(CAR_SHORT) : n->mode == FOOT ? tr(WALK) : tr(BIKE);
    char info[144];
    char coordinates[48];
    if (n->plan==BROWSE) {
        GeoPoint p=map_coordinates(n->map,n->center);
        snprintf(coordinates,sizeof(coordinates),"%.5f   %.5f",p.lat,p.lon);
        mode=tr(MAP);
    }
    rect(0,0,WIDTH,TOP,NAVY);
    if (n->walking) ui_profile_icon(18,16,FOOT,MINT,NAVY);
    else arrow(18,7);
    int x;
    if (n->result == ROUTED && !hide_route(n)) {
        distance_string(info,nav_remaining_metres(n));
        x = WIDTH-13-width(LARGE,info);
        if (!n->arrived) text(x,23,LARGE,WHITE,info);
    } else x = WIDTH-12;
    char train_date[64];
    const char *status = n->plan==BROWSE ? coordinates : n->gps_pending ? tr(START_HERE) : hide_route(n) ? "GPS" :
                         n->arrived ? (n->walk_dm ? tr(WALK) : tr(END)) :
                         n->ferry ? tr(FERRY) : n->playing ? tr(DEMO_ACTIVE) :
                         n->gps != MANUAL ? "GPS" : tr(ROUTE);
    if (n->plan==TRIP && n->result==ROUTED && n->route.timetable && n->route.ride_count &&
        !n->arrived && !n->gps_pending && n->gps==MANUAL && !n->playing && !hide_route(n)) {
        status=timetable_label(n->route.rides,n->route.ride_count);
        int timed_train=0,all_exact=1;
        for (unsigned j=0;j<n->route.ride_count;j++) {
            const RailRide *ride=n->route.rides+j;
            if (ride->scheduled!=1) all_exact=0;
            if (ride->type==2) timed_train=1;
        }
        if (all_exact && timed_train && n->route.plan_date) {
            unsigned date=n->route.plan_date;
            snprintf(train_date,sizeof(train_date),tr(TRAIN_PLAN_DATE),date%100,date/100%100);
            status=train_date;
        }
    }
    int right = n->arrived ? WIDTH-14 : x-10;
    int start = right-width(NORMAL,status);
    text(start,20,NORMAL,n->playing || n->arrived ? GOLD : MUTED,status);
    if (n->result==ROUTED && n->parts>1 && n->part) {
        char stage[32];
        snprintf(stage,sizeof(stage),"%u/%u",n->part,n->parts);
        start-=width(NORMAL,stage)+10;
        text(start,20,NORMAL,MINT,stage);
    }
    int sound = n->plan==TRIP && n->voice != VOICE_ON ? 10+width(SMALL,tr(MUTED)) : 0;
    int room = start - 35 - 29 - width(TITLE,mode) - sound - 8;
    const char *city=lang_map(n->detail ? n->detail->city : n->map->city);
    int title = min(width(TITLE,city),room);
    fitted(35,21,TITLE,WHITE,city,title);
    if (n->plan!=BROWSE && map_winter(n->mode))
        ui_snowflake(35+title+14,16,COLOR(ade4ff));
    else rect(35+title+14,9,1,14,COLOR(4a6078));
    x = text(35+title+29,21,TITLE,MINT,mode);
    if (sound) text(x+10,20,SMALL,GOLD,tr(MUTED));

    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(16,0,COLOR(ff8087),tr(START));
    button(81,1,COLOR(80baff),tr(FINISH));
    button(154,2,COLOR(f4a5d6),tr(MODE));
    button(226,3,MINT,"GPS");
    pill(270,250,44,16,COLOR(364f66));
    text(275,262,SMALL,WHITE,"START");
    int browsing=!n->gps_pending && n->cursor && !n->arrived &&
                 (n->playing || (n->gps_locked && n->gps!=MANUAL));
    text(320,262,NORMAL,WHITE,n->gps_pending ? tr(STATUS) :
         browsing || n->plan==ORIGIN_ONLY || n->plan==GOAL_ONLY ? tr(CENTER) :
         n->gps != MANUAL ? (n->follow ? tr(CENTER) : tr(GO)) : n->playing ? tr(STOP) : tr(DEMO));
    pill(376,250,50,16,COLOR(364f66));
    text(381,262,SMALL,WHITE,"SELECT");
    text(432,262,NORMAL,MINT,tr(SEARCH));
    map_legend(n,bearing);

    info[0] = 0;
    if (!valid) snprintf(info,sizeof(info),"%s",tr(READ_ERROR));
    else if (n->stop_error)
        snprintf(info,sizeof(info),"%s",n->stop_error==2 ? tr(WP_SKIPPED) : tr(WP_FAIL));
    else if (n->gps == SEARCHING) {
        const GpsReport *r = &n->receiver.data;
        if (n->receiver.restoring) snprintf(info,sizeof(info),"%s",tr(RESUME_GPS));
        else if (nav_gps_retry(n)) snprintf(info,sizeof(info),"GPS   %s",gps_caption(n));
        else if (r->state == GPS_WORKING)
            snprintf(info,sizeof(info),tr(SAT_STATS),
                     n->gps_pending && !(r->mode && r->quality) ? tr(WAIT_GPS) : gps_caption(n),
                     r->fix.satellites,r->used);
        else snprintf(info,sizeof(info),"GPS   %s",gps_caption(n));
    }
    else if (n->gps == GPS_ERROR && n->gps_error == GPS_TIMEOUT)
        snprintf(info,sizeof(info),"%s",tr(GPS_CHECK));
    else if (n->gps == GPS_ERROR) snprintf(info,sizeof(info),tr(BANNER_GPS_ERROR),(unsigned)n->gps_error);
    else if (n->gps == OUTSIDE) snprintf(info,sizeof(info),tr(OUTSIDE),n->fix.lat,n->fix.lon);
    else if (n->gps_suspect) snprintf(info,sizeof(info),"%s",
            nav_can_relocate(n,n->receiver.now) ? tr(GPS_MOVE_READY) :
            nav_checking_position(n) ? tr(GPS_CHECK_MOVE) :
            n->gps_pending ? tr(JUMP_WAIT) : tr(JUMP_LAST));
    else if (n->gps_pending) snprintf(info,sizeof(info),"%s",tr(WAIT_GPS));
    else if (n->plan==GOAL_ONLY || n->plan==ORIGIN_ONLY)
        snprintf(info,sizeof(info),"%s",n->plan==GOAL_ONLY ? tr(PICK_ORIGIN) : tr(PICK_END));
    else if (n->off_count) snprintf(info,sizeof(info),"%s",tr(DEVIATION));
    else if (n->result==NO_ROAD &&
             (map_options(n->mode) & ROUTE_ROAD_MASK) &&
             !map_has_options(n->map,n->mode))
        snprintf(info,sizeof(info),"%s",tr(UPDATE_ROADS));
    else if (n->result == NO_ROAD)
        snprintf(info,sizeof(info),tr(NO_NEARBY_ROAD),RECOVERY_METRES,
                 n->start < 0 ? tr(FROM_START) : tr(FROM_GOAL));
    else if (n->result == NO_ROUTE) snprintf(info,sizeof(info),"%s",tr(ROUTE_MISSING));
    else if (n->result == OUT_OF_MEMORY) snprintf(info,sizeof(info),"%s",tr(ROUTE_ERROR));
    else {
        int card_space=284;
        if (n->plan==TRIP && n->result==ROUTED && n->ferries && !n->arrived) {
            double left=n->route.dm/10.0-n->travelled;
            int moving=n->playing || n->gps_locked;
            char notice[128];
            if (n->ferry || (n->boarding && moving && left<=1500)) {
                char dist[40];
                distance_string(dist,left>0 ? (int)left : 0);
                snprintf(notice,sizeof(notice),"%s  %s",n->ferry ? tr(FERRY_LAND) : tr(FERRY_BOARD),dist);
            } else {
                snprintf(notice,sizeof(notice),"%s",n->seasonal ? tr(FERRY_SEASON) : tr(FERRY_CHECK));
            }
            if (!moving || n->ferry || (n->boarding && left<=1500) || (n->part==1 && n->travelled<250)) {
                int top=n->ferry ? 41 : 98;
                pill(9,top,min(420,width(NORMAL,notice)+22),22,NAVY);
                fitted(20,top+15,NORMAL,GOLD,notice,398);
            }
        }
        if (n->gps == GPS_OK) {
            const GpsReport *r = &n->receiver.data;
            char speed[48] = "-";
            if (r->speed_valid) snprintf(speed,sizeof(speed),"%.0f",(double)n->fix.speed_kmh);
            snprintf(info,sizeof(info),tr(SAT_SPEED),
                     r->mode == 2 ? "3D" : "2D",r->used,r->fix.satellites,speed);
            int w = min(192,width(NORMAL,info));
            card_space=min(card_space,415-w-16);
            pill(415-w,44,w+16,20,NAVY);
            fitted(423-w,58,NORMAL,MINT,info,w);
            info[0] = 0;
        }
        if (n->arrived ? !n->walk_dm : n->rerouted && n->travelled < 40) {
            const char *label = n->arrived ? (n->end_gap ? tr(TRIP_DONE) : tr(ARRIVED)) :
                                tr(REROUTED);
            int w = min(208,width(NORMAL,label)+40);
            int x = n->arrived ? 9 : WIDTH-49-w, y = n->arrived ? 41 : 70;
            if (!n->arrived) card_space=min(card_space,x-16);
            pill(x,y,w,23,NAVY);
            line(x+10,y+11,x+14,y+15,1,MINT);
            line(x+14,y+15,x+21,y+8,1,MINT);
            fitted(x+28,y+16,NORMAL,MINT,label,w-40);
        }
        if (n->plan==TRIP) turn_card(n,next,view,card_space);
    }
    if (info[0]) {
        pill(9,41,min(420,width(NORMAL,info)+22),22,NAVY);
        fitted(20,56,NORMAL,GOLD,info,398);
    }
    if (browsing && n->return_left>0) {
        snprintf(info,sizeof(info),tr(RETURN_IN),n->return_left);
        int w=width(NORMAL,info)+38, left=CX-w/2;
        pill(left,166,w,25,NAVY);
        circle(left+16,178,7,MINT);
        circle(left+16,178,5,NAVY);
        line(left+16,178,left+16,175,1,MINT);
        line(left+16,178,left+18,179,1,MINT);
        text(left+29,183,NORMAL,WHITE,info);
    }
    destination_label(n,view);
}

static void help(const Nav *n)
{
    const char *keys[] = {tr(PAD), "L / R", tr(CIRCLE_CROSS), tr(SQUARE),
                          tr(TRIANGLE), "START", "SELECT", tr(AFTER_SEARCH)};
    const char *actions[] = {tr(HELP_PAN), tr(HELP_ZOOM),
        tr(HELP_PINS), tr(HELP_MODE),
        tr(HELP_GPS),
        n->gps == MANUAL ? tr(HELP_DEMO) : tr(HELP_CENTER),
        tr(HELP_SEARCH),
        tr(HELP_ORIGIN)};
    rect(0,0,WIDTH,HEIGHT,NAVY);
    text(22,31,LARGE,WHITE,tr(CONTROLS));
    for (int i = 0; i < 8; ++i) {
        fitted(22,53+i*18,NORMAL,MINT,keys[i],146);
        fitted(173,53+i*18,NORMAL,WHITE,actions[i],298);
    }
    rect(22,196,436,1,COLOR(44596e));
    text(22,216,NORMAL,WHITE,tr(VOICE));
    const char *state = n->voice == VOICE_ON ? tr(ON) :
                        n->voice == VOICE_MUTED ? tr(OFF) : tr(UNAVAILABLE);
    text(181,216,NORMAL,n->voice == VOICE_ON ? MINT : GOLD,state);
    if (n->voice != VOICE_UNAVAILABLE) {
        pill(297,203,44,17,COLOR(364f66));
        text(302,216,SMALL,WHITE,"START");
        text(349,216,NORMAL,WHITE,n->voice == VOICE_ON ? tr(DISABLE) : tr(ENABLE));
    } else text(296,216,NORMAL,MUTED,tr(VOICE_FILE));
    fitted(22,236,NORMAL,MUTED,tr(WP_LONG),438);
    fitted(224,26,NORMAL,MINT,tr(HELP_MENU),242);
    button(28,0,COLOR(ff8087),tr(BACK));
    button(178,2,COLOR(f4a5d6),tr(RESET_ROUTE));
}

static void magnifier(int x, int y, uint32_t background)
{
    line(x+4,y+4,x+9,y+9,2,MINT);
    circle(x,y,7,MINT);
    circle(x,y,5,background);
}

static void keyboard(const Picker *s, int choosing)
{
    const Entry *e = search_entry(s);
    int house = s->stage == PICK_HOUSE;
    char tmp[64];
    rect(0,0,WIDTH,HEIGHT,NAVY);
    magnifier(20,16,NAVY);
    fitted(40,23,TITLE,WHITE,house ? search_street(s) : tr(ADDRESS_SEARCH),317);
    text(373,22,NORMAL,MINT,house ? tr(STEP_HOUSE) : tr(STEP_STREET));
    rect(10,38,460,32,COLOR(213c56));
    if (*e->text) {
        const char *start = e->text;
        while (*start && width(TITLE,start) > 425) {
            ++start;
            while ((*start & 0xc0) == 0x80) ++start;
        }
        int right = text(21,59,TITLE,WHITE,start);
        rect(right+3,46,2,16,MINT);
    } else {
        rect(21,46,2,16,MINT);
        text(30,59,NORMAL,MUTED,house ? tr(TYPE_NUMBER) :
             s->book.regional ? tr(TYPE_CITY) :
             tr(TYPE_STREET));
    }

    text(11,90,NORMAL,MUTED,tr(KEYBOARD));
    text(248,90,NORMAL,MUTED,house ? tr(NUMBERS) : tr(STREETS));
    snprintf(tmp,sizeof(tmp),"%d / %d",s->count ? e->selected+1 : 0,s->count);
    text(469-width(NORMAL,tmp),90,NORMAL,MINT,tmp);
    for (int y = 0; y < KEY_ROWS; ++y) {
        for (int x = 0; x < KEY_COLS; ++x) {
            const char *key = search_key(s,x,y);
            if (!key) continue;
            int space = *key == ' ', toggle=search_layout_key(s,x,y);
            int w = space || toggle ? 42 : 20;
            int selected = x == e->x && y == e->y;
            int size = space ? SMALL : toggle ? NORMAL : TITLE;
            if (space) key = tr(SPACE);
            int px = 10 + (x+toggle)*22, py = 98 + y*28;
            rect(px,py,w,25,selected ? MINT : COLOR(29435d));
            fitted(px+max(1,(w-width(size,key))/2),py+17,size,selected ? NAVY : WHITE,key,w-2);
        }
    }

    if (!s->count) {
        text(248,147,TITLE,WHITE,tr(NO_RESULTS));
        text(248,168,NORMAL,MUTED,tr(SHORTEN));
    }
    int top = max(0,min(s->count-5,e->selected-2));
    for (int i = top; i < min(top+5,s->count); ++i) {
        int y = 98+(i-top)*28;
        int chosen = i == e->selected;
        if (chosen) {
            rect(241,y,229,25,COLOR(2554be));
            rect(241,y,3,25,MINT);
        } else {
            rect(248,y+25,218,1,COLOR(29435d));
        }
        if (!house && s->book.regional) {
            fitted(251,y+11,NORMAL,chosen ? WHITE : COLOR(d3e2ef),search_name(s,i),202);
            fitted(251,y+23,SMALL,chosen ? MINT : MUTED,search_town(s,i),202);
            if (chosen) text(456,y+17,NORMAL,WHITE,">");
            continue;
        }
        const char *name = search_item(s,i);
        if (house && s->ids[i] != UINT32_MAX) {
            snprintf(tmp,sizeof(tmp),tr(NUMBER),name);
            name = tmp;
        }
        int size = width(TITLE,name) <= 202 ? TITLE : NORMAL;
        fitted(251,y+17,size,chosen ? WHITE : COLOR(d3e2ef),name,202);
        if (chosen) text(456,y+17,NORMAL,WHITE,">");
    }
    rect(0,FOOTER,WIDTH,1,COLOR(364f66));
    button(15,1,COLOR(80baff),tr(TYPE));
    button(75,2,COLOR(f4a5d6),!house && !*e->text ? tr(PLACES) : tr(ERASE));
    text(153,262,NORMAL,MINT,"L/R");
    text(177,262,NORMAL,WHITE,tr(LIST));
    text(231,262,SMALL,MINT,"START");
    text(269,262,NORMAL,WHITE,tr(SELECT));
    button(341,0,COLOR(ff8087),tr(BACK));
    if (!choosing) button(407,3,MINT,tr(HELP));
}

static void preview(const Nav *n, const Picker *s, uint32_t *frame)
{
    Nav view = *n;
    if (!s->from_places && n->detail && !n->detail->regional) view.map=n->detail;
    view.center = s->location;
    view.level = 1;
    MapView area = view_north_up(view.center,view.level);
    int valid = s->from_places ? view_draw_trip(&area,n->map,n->detail,frame) :
                                 view_draw(&area,view.map,frame);
    rect(0,0,WIDTH,TOP,NAVY);
    magnifier(19,15,NAVY);
    fitted(39,22,TITLE,WHITE,search_label(s,s->label),426);
    map_legend(&view,0);
    pin((Point){CX,CY});
    if (!valid) text(12,56,TITLE,theme_is_night() ? GOLD : NAVY,tr(READ_ERROR));
    else place_star_draw(s,41);
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(17,1,COLOR(80baff),tr(ROUTE_HERE));
    button(142,3,MINT,tr(FROM_ME));
    button(224,2,COLOR(f4a5d6),tr(START));
    button(295,0,COLOR(ff8087),tr(BACK));
    pill(358,250,50,16,COLOR(364f66));
    text(363,262,SMALL,WHITE,"SELECT");
    text(414,262,NORMAL,MINT,tr(SHOW_PLACE));
}

static void ui_choose_point(Nav *n,const Picker *s,const char *message,uint32_t *frame,int stop)
{
    draw_begin(frame);
    if (s->stage==PICK_PLACES) {
        place_list_draw(s);
        return;
    }
    if (s->stage==PICK_STREET || s->stage==PICK_HOUSE) {
        keyboard(s,1);
        return;
    }
    int address=s->stage==PICK_LOCATION;
    Nav view=*n;
    if (address) {
        view.center=s->location;
        view.level=1;
    }
    MapView area=view_make(view.center,view.level,0,CY);
    int valid=view_draw(&area,n->map,frame);
    rect(0,0,WIDTH,TOP,NAVY);
    arrow(18,7);
    text(35,21,TITLE,MINT,stop ? tr(WP_TARGET) : tr(FINISH));
    fitted(105,21,TITLE,WHITE,address && s->from_places ? search_label(s,s->place_city) : lang_map(n->map->city),210);
    text(331,20,NORMAL,MUTED,address ? tr(ADDRESS) : tr(ZOOM_KEYS));
    map_legend(&view,0);
    pin((Point){CX,CY});
    if (address) {
        const char *label=search_label(s,s->label);
        int w=min(width(NORMAL,label)+26,336);
        rect(CX-w/2,192,w,24,NAVY);
        fitted(CX-w/2+13,209,NORMAL,WHITE,label,w-26);
    }
    if (!valid) message=tr(READ_ERROR);
    if (address && !message) place_star_draw(s,41);
    if (message) {
        int w=width(NORMAL,message);
        pill(9,41,w+24,24,NAVY);
        text(21,58,NORMAL,GOLD,message);
    }
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(16,1,COLOR(80baff),stop ? tr(WP_SAVE) : tr(ROUTE_PLAN));
    if (!stop) button(177,3,MINT,tr(FROM_ME));
    else if (!address) button(163,3,MINT,"GPS");
    pill(256,250,50,16,COLOR(364f66));
    text(261,262,SMALL,WHITE,"SELECT");
    text(312,262,NORMAL,MINT,address ? tr(TO_MAP) : tr(ADDRESS_SEARCH));
    button(414,0,COLOR(ff8087),tr(BACK));
}

void ui_finish(Nav *n,const Picker *s,const char *message,uint32_t *frame)
{
    ui_choose_point(n,s,message,frame,0);
}

void ui_waypoint(Nav *n,const Picker *s,const char *message,uint32_t *frame)
{
    ui_choose_point(n,s,message,frame,1);
}

void ui_draw(Nav *n, const Picker *picker, Maneuver next, uint32_t *frame)
{
    draw_begin(frame);
    if (n->receiver.open) {
        gps_panel(n);
        return;
    }
    if (n->help) {
        help(n);
        return;
    }
    if (picker->stage==PICK_PLACES) {
        place_list_draw(picker);
        return;
    }
    if (picker->stage == PICK_MISSING) {
        rect(0,0,WIDTH,HEIGHT,NAVY);
        text(24,92,LARGE,GOLD,tr(NO_SEARCH));
        text(24,125,NORMAL,WHITE,tr(NO_SEARCH_INDEX));
        text(24,145,NORMAL,MUTED,tr(CHANGE_MAP));
        button(32,0,COLOR(ff8087),tr(TO_MAP));
        button(151,3,MINT,tr(HELP));
        return;
    }
    if (picker->stage == PICK_LOCATION) {
        preview(n,picker,frame);
        return;
    }
    if (picker->stage != PICK_OFF) {
        keyboard(picker,0);
        return;
    }
    int tracking = !n->start_menu && !n->gps_pending && heading_active(n);
    float bearing = tracking && !n->north_up ? n->heading.angle : 0;
    Point center=n->start_menu ? n->start_point : n->center;
    MapView view = tracking ? view_make(n->center,n->level,bearing,n->north_up ? CY : FOLLOW_Y)
                            : view_north_up(center,n->level);
    if (tracking && n->playing) route_position(n,&view.center_x,&view.center_y);
    int valid = view_draw_trip(&view,n->map,n->detail,frame);
    path(n,&view,tracking);
    if (n->mode_menu) mode_choices(n,bearing);
    else if (n->start_menu) start_choices(n,valid);
    else chrome(n,valid,next,bearing,&view);
}
