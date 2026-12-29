#include "lang.h"
#include "journey.h"

#include <dirent.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct CityArea {
    char path[MAP_PATH];
    int left, top, right, bottom;
    int32_t *polygon;
};

int journey_project(const Map *source, Point p, const Map *target, Point *out)
{
    GeoPoint fix=map_coordinates(source,p);
    return map_project(target,fix.lat,fix.lon,out);
}

/* Headers are only a cheap coverage test. A link is usable for a specific
   trip only after both road snaps and the routing query have succeeded. */
static int next_link(DIR *dir, const Nav *n, const Map *target, Point goal,
                     char path[MAP_PATH], Point *a, Point *b)
{
    Point origin=n->crossing ? n->position : (!nav_has_position(n) &&
                 (n->plan==BROWSE || n->plan==GOAL_ONLY)) ? n->center : nav_origin(n);
    struct dirent *entry;
    while ((entry=readdir(dir))) {
        const char *name=entry->d_name;
        if (!*name || *name=='.' || strpbrk(name,"/\\:")) continue;
        int len=snprintf(path,MAP_PATH,"links/%s/map.bin",name);
        Map header;
        if (len<0 || len>=MAP_PATH || !map_probe(&header,path) || !header.regional) continue;
        if (journey_project(n->map,origin,&header,a) &&
            journey_project(target,goal,&header,b)) return 1;
    }
    return 0;
}

int journey_available(const Nav *n, const Map *target)
{
    if (map_same_atlas(n->map,target)) return 1;
    char source[32],goal[32];
    if (border_area(n->map,source) && border_area(target,goal) && strcmp(source,goal))
        return border_available(source,goal,nav_selected_mode(n));
    DIR *dir=opendir("links");
    if (!dir) return 0;
    char path[MAP_PATH];
    Point a,b;
    int ok=next_link(dir,n,target,target->demo[1],path,&a,&b);
    closedir(dir);
    return ok;
}

static void close_views(Journey *j)
{
    map_close(&j->detail);
    for (int i=0;i<j->count;i++) free(j->cities[i].polygon);
    free(j->cities);
    j->cities=NULL;
    j->count=j->checked=0;
    j->active=-1;
    j->last=(Point){0};
}

void journey_close(Journey *j)
{
    free(j->via);
    j->via=NULL;
    close_views(j);
}

/* POL1 rings use the shared grid. The bounding box is checked before the
   even-odd test, which also handles islands and holes in a regional border. */
static int load_area(CityArea *area, const Map *m)
{
    MapStream *f=map_file(m,"area.bin");
    if (!f) return 0;
    int32_t *data=NULL;
    long bytes;
    if (mapio_seek(f,0,SEEK_END) || (bytes=mapio_tell(f))<36 || bytes>256*1024 || bytes%4 ||
        mapio_seek(f,0,SEEK_SET) || !(data=malloc(bytes)) || mapio_read(data,1,bytes,f)!=(size_t)bytes ||
        memcmp(data,"POL1",4) || data[1]<=0 || data[1]>2048) goto fail;
    const int32_t *q=data+2,*end=data+bytes/4;
    area->left=area->top=WIDE_HALF;
    area->right=area->bottom=-WIDE_HALF;
    for (int ring=0;ring<data[1];ring++) {
        if (q>=end) goto fail;
        int n=*q++;
        if (n<3 || n>(end-q)/2) goto fail;
        for (int i=0;i<n;++i) {
            int x=*q++, y=*q++;
            if (x < -WIDE_HALF || x>=WIDE_HALF || y < -WIDE_HALF || y>=WIDE_HALF) goto fail;
            if (x<area->left) area->left=x;
            if (y<area->top) area->top=y;
            if (x>=area->right) area->right=x+1;
            if (y>=area->bottom) area->bottom=y+1;
        }
    }
    if (q!=end) goto fail;
    area->polygon=data;
    mapio_close(f);
    return 1;
fail:
    free(data);
    mapio_close(f);
    return 0;
}

static int in_polygon(const int32_t *data,Point p)
{
    const int32_t *q=data+2;
    int inside=0;
    for (int ring=0;ring<data[1];ring++) {
        int n=*q++;
        int a=q[2*n-2], b=q[2*n-1];
        for (int i=0;i<n;i++) {
            int x=*q++,y=*q++;
            if ((b>p.y)!=(y>p.y)) {
                int64_t side=(int64_t)(p.x-a)*(y-b)-(int64_t)(p.y-b)*(x-a);
                if ((y>b && side<0) || (y<b && side>0)) inside^=1;
            }
            a=x; b=y;
        }
    }
    return inside;
}

void journey_index(Journey *j, const Map *region, const Catalog *catalog)
{
    j->active=-1;
    if (!catalog) return;
    j->cities=calloc(catalog->count,sizeof(CityArea));
    if (!j->cities) return; /* Keep guidance on the regional atlas. */
    for (int i=0;i<catalog->count;i++) {
        const MapEntry *e=&catalog->entries[i];
        Map m;
        Point center;
        if (e->problem || !map_probe(&m,e->path)) continue;
        CityArea *area=&j->cities[j->count];
        if (m.regional) {
            if (region->regional==2 && m.regional==2 && m.lat==region->lat &&
                m.lon==region->lon && m.m_per_lon==region->m_per_lon && load_area(area,&m)) {
                strcpy(area->path,e->path);
                ++j->count;
            }
            continue;
        }
        if (!map_project(region,m.lat,m.lon,&center)) continue;
        ++j->count;
        strcpy(area->path,e->path);
        double width=HALF_W*region->m_per_lon/m.m_per_lon;
        int half=(int)round(fmin(width,2.0*map_half_w(region)));
        area->left=center.x-half;
        area->right=center.x+half;
        area->top=center.y-HALF_H;
        area->bottom=center.y+HALF_H;
    }
}

static int contains(const CityArea *area, Point p, int inset)
{
    return p.x>=area->left+inset && p.x<area->right-inset &&
           p.y>=area->top+inset && p.y<area->bottom-inset;
}

static const char *error_message(int status)
{
    switch (status) {
    case BORDER_MISSING: return tr(NO_LINK);
    case BORDER_INVALID: return tr(CHECK_LINKS);
    case BORDER_OFFROAD: return tr(NO_ROAD);
    case BORDER_MEMORY: return tr(NO_MEMORY);
    default: return tr(NO_BORDER_PATH);
    }
}

/* On entering the shared atlas, only its small polygon index is needed.
   Avoid scanning the roads and tiles of the entire national catalog. */
static void enter_shared(Journey *j,const Map *m)
{
    DIR *dir=opendir("maps");
    if (!dir) return;
    Catalog views={0};
    struct dirent *e;
    while ((e=readdir(dir))) {
        const char *id=e->d_name;
        if (*id=='.' || !strncasecmp(id,"osm-",4) || strpbrk(id,"/\\:")) continue;
        char path[MAP_PATH];
        int len=snprintf(path,sizeof(path),"maps/%s/map.bin",id);
        Map probe;
        if (len<=0 || len>=MAP_PATH || !map_probe(&probe,path) ||
            strcmp(probe.shared,"m5")) continue;
        MapEntry *p=realloc(views.entries,(views.count+1)*sizeof(*p));
        if (!p) break;
        views.entries=p;
        p[views.count]=(MapEntry){0};
        strcpy(p[views.count++].path,path);
    }
    closedir(dir);
    if (views.count) journey_index(j,m,&views);
    catalog_free(&views);
}

/* A car itinerary also depends on the walking graph, never on a bus
   schedule or the transfer buffer of the normal pedestrian profile. */
static unsigned walk_options(unsigned mode)
{
    return mode==CAR ? (map_options(FOOT)&ROUTE_ROAD_MASK) | (map_winter(FOOT)<<3) |
                       (map_parking()<<4) : 0;
}

static int gap(Point a,Point b)
{
    float dx=a.x-b.x,dy=a.y-b.y;
    return (int)roundf(sqrtf(dx*dx+dy*dy));
}

/* The address and GPS fix are global. Everything used by the renderer,
   maneuver code or local rerouter belongs to precisely one projection. */
static void attach(Nav *n,BorderTrip *t,Route path,Point origin)
{
    BorderLeg *b=t->legs+t->current;
    n->part=t->current+1;
    n->parts=t->count;
    n->parking=t->parking.status;
    n->parking_point=t->parking.point;
    n->ferry=b->geometry!=0;
    n->boarding=nav_transit(n) && b[1].geometry;
    n->ferries=n->seasonal=0;
    for (unsigned i=t->current;i<t->count;i++) {
        if (t->legs[i].geometry) ++n->ferries;
        if (t->legs[i].seasonal) n->seasonal=1;
    }
    n->water_scale=1;
    if (n->ferry) {
        double metres=0;
        for (unsigned i=1;i<path.count;i++) {
            Point a=path.points[i-1],z=path.points[i];
            metres+=hypot(z.x-a.x,z.y-a.y);
        }
        if (metres>0) n->water_scale=(float)(path.dm/(10*metres));
    }
    n->exit_node=nav_transit(n) ? b->exit : 0;
    n->walk_dm=0;
    n->onward_dm=b->onward_dm;
    if (nav_transit(n) && !nav_has_next_stop(n))
        n->onward_dm=t->walk_dm>UINT32_MAX-n->onward_dm ? UINT32_MAX : n->onward_dm+t->walk_dm;
    n->route=path;
    ++n->route_version;
    n->result=ROUTED;
    n->start=b->entry;
    n->end=b->exit;
    n->from=origin;
    n->to=nav_transit(n) ? b->finish : t->goal;
    n->leg=0;
    n->travelled=n->leg_metres=0;
    n->arrived=n->crossing=n->rerouted=n->off_count=n->near_finish=0;
    n->notice=NOTICE_NONE;
    n->recovery=(Reacquire){0};
    n->receiver.confirm_move=0;
    int before=gap(origin,b->start),after=gap(n->to,b->finish);
    n->start_gap=before>SNAP_METRES ? before : 0;
    n->end_gap=after>SNAP_METRES ? after : 0;
    n->approaching=n->gps==GPS_OK && before>(n->mode==CAR ? 30 : 15);
    if (!n->gps_locked) n->position=b->start;
    nav_prepare_walk(n);
    if (path.count==1 && !n->walking) {
        if (nav_transit(n)) n->crossing=!n->approaching;
        else if (n->gps==MANUAL) {
            n->arrived=1;
            if (n->playing && !n->end_gap) n->notice=NOTICE_ARRIVAL;
            n->playing=0;
        }
    }
}

/* Build into a temporary Nav. Until both endpoints and the first path
   succeed, the previous route, current map and receiver remain intact. */
static int start_trip(Journey *j,Nav *n,Nav *trip,const char *target,Point goal,
                      const Catalog *catalog,int live)
{
    BorderTrip *t=NULL;
    if (trip->gps_pending) {
        t=calloc(1,sizeof(*t));
        if (!t) return BORDER_MEMORY;
        strcpy(t->target,target);
        t->goal=goal;
        t->mode=trip->mode;
        t->winter=map_winter(t->mode);
        t->options=map_options(t->mode);
    } else {
        unsigned filter=trip->mode==CAR && !nav_has_next_stop(trip) ? map_parking() : PARK_OFF;
        int status=border_plan(n->map,trip->from,target,goal,catalog,trip->mode,filter,&t);
        if (status) return status;
        if (nav_has_next_stop(trip) && gap(t->goal,t->legs[t->count-1].finish)>SNAP_METRES) {
            free(t);
            return BORDER_OFFROAD;
        }
        if (!trip->parts && n->result==ROUTED &&
            (n->route.cost<=t->cost || (parking_found(n->parking) &&
             (!parking_found(t->parking.status) ||
              gap(n->parking_point,goal)<gap(t->parking.point,goal))))) {
            free(t);
            return BORDER_OK;
        }
        Route route={0};
        status=border_route(n->map,t->legs,trip->mode,&route);
        if (status) { free(t); return status; }
        attach(trip,t,route,trip->from);
        if (live || (trip->gps_locked && trip->follow)) {
            trip->follow=1;
            trip->cursor=0;
            trip->center=trip->position;
            trip->level=trip->follow_zoom;
        } else nav_overview(trip);
    }
    route_free(&n->route);
    free(j->via);
    t->timetable_version=map_timetable_version(t->mode);
    t->walk_options=walk_options(t->mode);
    j->via=t;
    *n=*trip;
    return BORDER_OK;
}

static const char *plan_across(Journey *j,Nav *n,const Catalog *catalog,const char *target,
                               Point goal,const char *label,const unsigned *gps_now,int intermediate)
{
    Nav trip=*n;
    nav_forget_stops(&trip);
    if (intermediate) { trip.stop=1; trip.stops=2; }
    trip.route=(Route){0};
    trip.from=n->crossing ? n->position : (!nav_has_position(n) &&
              (n->plan==BROWSE || n->plan==GOAL_ONLY)) ? n->center : nav_origin(n);
    trip.plan=TRIP;
    trip.playing=trip.arrived=trip.crossing=trip.help=0;
    trip.notice=NOTICE_NONE;
    trip.place_name[0]=0;
    trip.recovery=(Reacquire){0};
    trip.receiver.confirm_move=0;
    nav_clear_parts(&trip);
    trip.part=1;
    trip.parts=2; /* Pending only. The first accepted GPS fix chooses the exits. */
    trip.exit_node=trip.onward_dm=0;
    trip.to=trip.from;
    if (nav_has_position(n)) trip.address_start=0;
    snprintf(trip.destination,sizeof(trip.destination),"%s",label);
    if (gps_now) nav_from_gps(&trip,*gps_now);
    int status=start_trip(j,n,&trip,target,goal,catalog,gps_now!=NULL);
    return status==BORDER_OFFROAD && intermediate ? tr(WP_UNREACHABLE) :
           status ? error_message(status) : NULL;
}

static int next_stage(Journey *j,Nav *n,Picker *picker)
{
    BorderTrip *t=j->via;
    if (t->current+1>=t->count) return BORDER_INVALID;
    const BorderLeg *b=t->legs+t->current+1;
    if (!strcmp((b-1)->area,b->area)) {
        Route route={0};
        int status=border_route(n->map,b,t->mode,&route);
        if (status) return status;
        route_free(&n->route);
        ++t->current;
        attach(n,t,route,b->start);
        if (n->follow) n->center=n->position;
        else if (!n->playing && !n->gps_locked) nav_overview(n);
        return BORDER_OK;
    }
    char path[MAP_PATH];
    Map next;
    if (!border_path(b->area,path) || !map_open(&next,path)) return BORDER_MISSING;
    Route route={0};
    search_free(picker);
    int status=border_route(&next,b,t->mode,&route);
    if (status) {
        map_close(&next);
        search_init_map(picker,nav_address_map(n));
        return status;
    }
    Point center,anchor;
    int visible=journey_project(n->map,n->center,&next,&center);
    if (n->heading.has_fix) {
        n->heading.has_fix=journey_project(n->map,n->heading.anchor,&next,&anchor);
        if (n->heading.has_fix) n->heading.anchor=anchor;
    }
    if (!n->gps_locked || !map_project(&next,n->fix.lat,n->fix.lon,&n->position))
        n->position=b->start;
    if (n->gps_suspect && !journey_project(n->map,n->rejected,&next,&n->rejected))
        n->rejected=n->position;
    n->place_name[0]=0;
    n->address_start=0;
    n->detail=NULL;
    close_views(j);
    route_free(&n->route);
    map_close(n->map);
    *n->map=next;
    ++t->current;
    attach(n,t,route,b->start);
    if (!n->playing && !n->gps_locked) nav_overview(n);
    else n->center=n->follow || !visible ? n->position : center;
    if (!strcmp(b->area,"m5")) enter_shared(j,n->map);
    else search_init_map(picker,nav_address_map(n));
    return BORDER_OK;
}

static void sync_stages(Journey *j,Nav *n,Picker *picker)
{
    BorderTrip *t=j->via;
    if (!t) return;
    if (!n->parts || n->plan!=TRIP) {
        free(t);
        j->via=NULL;
        return;
    }
    if (n->gps_pending || picker->stage!=PICK_OFF) return;
    int status=BORDER_OK;
    if (n->mode!=t->mode || t->winter!=(unsigned)map_winter(n->mode) ||
        t->options!=map_options(n->mode) || !t->count ||
        t->walk_options!=walk_options(n->mode) ||
        t->timetable_version!=map_timetable_version(n->mode)) {
        /* A local ferry can turn into an ordinary ice road. Re-test the
           original goal, not the old boarding point or summer node IDs. */
        char area[32];
        if (!nav_transit(n) || (border_area(n->map,area) && !strcmp(area,t->target))) {
            n->to=t->goal;
            free(t);
            j->via=NULL;
            nav_clear_parts(n);
            nav_rebuild(n);
            return;
        }
        Nav trip=*n;
        trip.route=(Route){0};
        if (n->gps_locked) trip.from=n->position;
        /* Replan from the current atlas, never reuse another mode's offsets. */
        status=start_trip(j,n,&trip,t->target,t->goal,NULL,n->gps_locked && n->follow);
    }
    while (!status && n->crossing && nav_transit(n))
        status=next_stage(j,n,picker);
    if (!status && nav_transit(n) && j->via) {
        n->parking=j->via->parking.status;
        n->parking_point=j->via->parking.point;
    }
    if (status) {
        /* Do not retry I/O every frame or report arrival at a broken link. */
        n->playing=n->arrived=n->crossing=0;
        n->ferry=n->ferries=n->boarding=n->seasonal=0;
        n->notice=NOTICE_NONE;
        n->result=status==BORDER_MEMORY ? OUT_OF_MEMORY :
                  status==BORDER_OFFROAD ? NO_ROAD : NO_ROUTE;
        n->exit_node=n->onward_dm=0;
        route_free(&n->route);
        ++n->route_version;
        j->via->mode=n->mode;
        j->via->winter=map_winter(n->mode);
        j->via->options=map_options(n->mode);
        j->via->timetable_version=map_timetable_version(n->mode);
        j->via->walk_options=walk_options(n->mode);
        n->walk_dm=0;
        if (!j->via->count) {
            free(j->via);
            j->via=NULL;
            nav_clear_parts(n);
            n->plan=ORIGIN_ONLY;
        }
    }
}

static int area_at(const Journey *j,Point p)
{
    int next=-1;
    int64_t smallest=INT64_MAX;
    for (int i=0;i<j->count;i++) {
        const CityArea *a=&j->cities[i];
        if (a->polygon) {
            /* A city index can share the region's vector imagery and roads. */
            int64_t size=(int64_t)(a->right-a->left)*(a->bottom-a->top);
            if (size<smallest && contains(a,p,0) && in_polygon(a->polygon,p)) {
                next=i;
                smallest=size;
            }
        } else if (contains(a,p,40)) {
            next=i; /* Prefer a local GPS1 atlas inside its footprint. */
            break;
        }
    }
    return next;
}

static const char *plan_link(Journey *j,Nav *n,Picker *picker,const Catalog *catalog,
                             const Map *target,Point goal,const char *label,const unsigned *gps_now,
                             int intermediate);

#include "waypoints.inc"

void journey_sync(Journey *j, Nav *n, Picker *picker)
{
    sync_stages(j,n,picker);
    sync_stops(j,n,picker);
    /* A ferry can also beat a long road detour. Only the time-based
       profile charges a minimum boarding cost of 50000. */
    unsigned options=map_options(n->mode);
    unsigned threshold=(options & ROUTE_SHORTEST) ? 0u : 50000u;
    if (!j->via && n->plan==TRIP && n->local_ferry_check &&
        (n->result==NO_ROUTE || (n->result==ROUTED && n->route.cost>threshold)) &&
        !n->gps_pending && picker->stage==PICK_OFF) {
        n->local_ferry_check=0;
        char area[32];
        if (!(options & ROUTE_NO_FERRY) && border_area(n->map,area)) {
            Nav trial=*n;
            trial.route=(Route){0};
            start_trip(j,n,&trial,area,n->to,NULL,n->gps_locked && n->follow);
        }
    }
    if (!j->cities) return;
    n->detail=j->active<0 ? NULL : &j->detail;
    /* Never invalidate a selected street while the user is typing. */
    if (picker->stage!=PICK_OFF) return;
    /* Follow the visible area for address search, independently of
       the origin used to plan a trip across the atlas. */
    Point p=n->plan==TRIP ? nav_origin(n) : n->center;
    if (j->checked && abs(p.x-j->last.x)<35 && abs(p.y-j->last.y)<35) return;
    j->last=p;
    j->checked=1;
    if (j->active>=0 && !j->cities[j->active].polygon && contains(&j->cities[j->active],p,0)) return;
    int next=area_at(j,p);
    /* A handoff is an actual road vertex in an overlap, sometimes just
       outside POL1. Keep the last book on exit. On entry, take the first
       covered portion of the planned road until the fix enters POL1. */
    if (next<0 && j->via && n->plan==TRIP) {
        next=j->active;
        Point last=p;
        for (unsigned i=n->leg;next<0 && i<n->route.count;++i) {
            Point q=nav_at(n,i);
            if (i+1<n->route.count && abs(q.x-last.x)<250 && abs(q.y-last.y)<250) continue;
            next=area_at(j,q);
            last=q;
        }
    }
    if (next==j->active) return;
    map_close(&j->detail);
    n->detail=NULL;
    search_free(picker);
    j->active=-1;
    if (next<0) return;
    CityArea *area=&j->cities[next];
    /* WLD1 regions share a renderer, so only swap metadata and addresses.
       Standalone city packs still need their own detailed raster tiles. */
    if (!(area->polygon ? map_probe(&j->detail,area->path) : map_preview(&j->detail,area->path))) {
        area->right=area->left; /* Broken pack: don't retry every frame. */
        return;
    }
    j->active=next;
    n->detail=&j->detail;
    char path[MAP_PATH];
    if (map_path(n->detail,"addresses.bin",path)) search_init(picker,n->detail,path);
}

const char *journey_plan(Journey *j, Nav *n, Picker *picker, const Catalog *catalog,
                         const Map *target, Point goal, const char *label,const unsigned *gps_now)
{
    if (map_same_atlas(n->map,target))
        return plan_local(j,n,catalog,goal,label,gps_now,0);
    char source[32],dest[32];
    if (border_area(n->map,source) && border_area(target,dest) && strcmp(source,dest))
        return plan_across(j,n,catalog,dest,goal,label,gps_now,0);
    return plan_link(j,n,picker,catalog,target,goal,label,gps_now,0);
}

static const char *plan_link(Journey *j,Nav *n,Picker *picker,const Catalog *catalog,
                             const Map *target,Point goal,const char *label,const unsigned *gps_now,
                             int intermediate)
{
    const char *error=tr(NO_LINK);
    DIR *dir=opendir("links");
    if (!dir) return error;
    char path[MAP_PATH];
    Point a,b;
    while (next_link(dir,n,target,goal,path,&a,&b)) {
        Map region;
        if (!map_open(&region,path)) {
            error=tr(CHECK_LINKS);
            continue;
        }
        /* Borrow the receiver state but never the old graph's route IDs. */
        Nav trip=*n;
        nav_forget_stops(&trip);
        if (intermediate) { trip.stop=1; trip.stops=2; }
        nav_clear_parts(&trip);
        trip.map=&region;
        trip.plan=TRIP;
        trip.place_name[0]=0;
        trip.recovery=(Reacquire){0};
        trip.receiver.confirm_move=0;
        trip.detail=NULL;
        trip.route=(Route){0};
        trip.from=trip.position=a;
        trip.to=b;
        trip.help=0;
        if (trip.gps_locked || trip.playing || trip.arrived) trip.address_start=0;
        if (trip.heading.has_fix &&
            !journey_project(n->map,n->heading.anchor,&region,&trip.heading.anchor))
            trip.heading.has_fix=0;
        if (trip.gps_suspect && !journey_project(n->map,n->rejected,&region,&trip.rejected))
            trip.rejected=a;
        snprintf(trip.destination,sizeof(trip.destination),"%s",label);
        /* Commit the goal on the shared graph even if the PSP-290 is
           still searching. Never require a path from the demo origin. */
        if (gps_now) nav_from_gps(&trip,*gps_now);
        else nav_rebuild(&trip);
        if (!trip.gps_pending && trip.result!=ROUTED) {
            error=trip.result==OUT_OF_MEMORY ? tr(NO_MEMORY) :
                  trip.result==NO_ROAD ? tr(NO_ROAD) : tr(NO_ROUTE);
            route_free(&trip.route);
            map_close(&region);
            continue;
        }
        if (intermediate && !trip.gps_pending && trip.end_gap>SNAP_METRES) {
            error=tr(WP_SKIPPED);
            route_free(&trip.route);
            map_close(&region);
            continue;
        }
        if (!gps_now && !trip.gps_pending) {
            nav_overview(&trip);
            if (n->gps_locked && n->follow) nav_play(&trip);
        }
        search_free(picker);
        journey_close(j);
        route_free(&n->route);
        map_close(n->map);
        *n->map=region;
        trip.map=n->map;
        *n=trip;
        journey_index(j,n->map,catalog);
        journey_sync(j,n,picker);
        error=NULL;
        break;
    }
    closedir(dir);
    return error;
}
