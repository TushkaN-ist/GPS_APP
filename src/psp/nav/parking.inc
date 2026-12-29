/* PRK1 follows the coordinates of the road atlas. The sorted latitude
   band is searched on the stick. Retain only the closest candidates in
   RAM, never the full country's parking data. */
typedef struct {
    char magic[4];
    uint32_t count;
    double lat,lon,scale;
} ParkingHeader;

typedef struct { Point point; uint32_t fee; } ParkingRecord;
_Static_assert(sizeof(ParkingHeader)==32 && sizeof(ParkingRecord)==12,
               "Unexpected parking format");

static int parking_record_valid(const Map *m,const ParkingRecord *p)
{
    return p->fee<=2 && p->point.x>=-map_half_w(m) && p->point.x<map_half_w(m) &&
           p->point.y>=-map_half_h(m) && p->point.y<map_half_h(m);
}

static int parking_scan(const Map *m,Point goal,unsigned filter,MapStream *f,ParkingList *out)
{
    ParkingHeader h;
    if (mapio_read(&h,sizeof(h),1,f)!=1 || memcmp(h.magic,"PRK1",4) ||
        h.lat!=m->lat || h.lon!=m->lon || h.scale!=m->m_per_lon ||
        h.count>(INT32_MAX-sizeof(h))/sizeof(ParkingRecord) ||
        mapio_seek(f,0,SEEK_END) || mapio_tell(f)!=(long)(sizeof(h)+h.count*sizeof(ParkingRecord)))
        return 0;
    unsigned lo=0,hi=h.count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        ParkingRecord p;
        if (mapio_seek(f,sizeof(h)+mid*sizeof(p),SEEK_SET) ||
            mapio_read(&p,sizeof(p),1,f)!=1 || !parking_record_valid(m,&p)) return 0;
        if (p.point.y<goal.y-WALK_ACCESS_METRES) lo=mid+1;
        else hi=mid;
    }
    if (mapio_seek(f,sizeof(h)+lo*sizeof(ParkingRecord),SEEK_SET)) return 0;
    int previous=goal.y-WALK_ACCESS_METRES,previous_x=INT32_MIN;
    while (lo<h.count) {
        ParkingRecord block[64];
        unsigned count=h.count-lo;
        if (count>64) count=64;
        if (mapio_read(block,sizeof(*block),count,f)!=count) return 0;
        for (unsigned i=0;i<count;++i) {
            const ParkingRecord *p=block+i;
            if (!parking_record_valid(m,p) || p->point.y<previous ||
                (p->point.y==previous && p->point.x<=previous_x)) return 0;
            previous=p->point.y;
            previous_x=p->point.x;
            int y=p->point.y-goal.y;
            if (y>WALK_ACCESS_METRES) return 1;
            if ((filter==PARK_FREE && p->fee!=1) || (filter==PARK_PAID && p->fee!=2)) continue;
            int x=p->point.x-goal.x;
            if (x < -WALK_ACCESS_METRES || x>WALK_ACCESS_METRES) continue;
            unsigned d=x*x+y*y;
            if (d>WALK_ACCESS_METRES*WALK_ACCESS_METRES) continue;
            unsigned at=out->count;
            while (at && out->choice[at-1].dist2>d) --at;
            if (at==PARK_LIMIT) continue;
            if (out->count<PARK_LIMIT) ++out->count;
            memmove(out->choice+at+1,out->choice+at,(out->count-at-1)*sizeof(Parking));
            out->choice[at]=(Parking){p->point,PARK_UNKNOWN+p->fee,d};
        }
        lo+=count;
    }
    return 1;
}

int parking_near(const Map *m,Point goal,unsigned filter,ParkingList *out)
{
    out->count=out->at=out->tries=0;
    if (!filter || filter>PARK_PAID) return PARK_NONE;
    MapStream *f=map_file(m,"parking.bin");
    if (!f) return PARK_MISSING;
    int ok=parking_scan(m,goal,filter,f,out);
    if (mapio_close(f) || !ok) {
        out->count=0;
        return PARK_MISSING;
    }
    return PARK_NOT_FOUND; /* Until both paths have been verified. */
}

/* A parking space right at the destination needs no separate walk.
   Everywhere else require a connected footpath, even for short walks
   that would normally be within the car arrival radius. */
int parking_walk(const Map *m,Point drop,Point goal,Route **walk)
{
    int64_t x=drop.x-goal.x,y=drop.y-goal.y;
    *walk=NULL;
    if (x*x+y*y<=WALK_JOIN_METRES*WALK_JOIN_METRES) return 1;
    Route *path=calloc(1,sizeof(*path));
    if (!path) return 0;
    int ok=route_walk(m,drop,goal,path)==1;
    if (ok && path->count>1 && path->dm) {
        *walk=path;
        return 1;
    }
    route_free(path);
    free(path);
    return ok && x*x+y*y<=WALK_GOAL_METRES*WALK_GOAL_METRES;
}

/* Rank by distance from the pin to the mapped parking access, not by
   driving distance from the user. Reject unreachable lots and duplicates
   without allowing the normal 500 m recovery to move the chosen lot. */
int parking_next(const Map *m,Point goal,ParkingList *list,Parking *chosen,Route **walk)
{
    while (list->at<list->count && list->tries<PARK_TRIES) {
        Parking p=list->choice[list->at++];
        int car=map_nearest(m,p.point,CAR,1,PARK_SNAP_METRES);
        if (car<0) continue;
        unsigned j=0;
        while (j<list->tries && list->tested[j]!=(unsigned)car) ++j;
        if (j!=list->tries) continue;
        list->tested[list->tries++]=car;
        Point end=m->regional ? region_node(m,CAR,car) :
                  (Point){m->nodes[car].x,m->nodes[car].y};
        if (!parking_walk(m,end,goal,walk)) continue;
        *chosen=p;
        return car;
    }
    return -1;
}

int route_park(const Map *m,unsigned start,Point origin,Point goal,Parking *chosen,Route *out)
{
    ParkingList list;
    *chosen=(Parking){.status=parking_near(m,goal,map_parking(),&list)};
    Parking p;
    Route *walk;
    int car;
    while ((car=parking_next(m,goal,&list,&p,&walk))>=0) {
        Route path={0};
        int ok=find_path(m,start,car,CAR,&origin,NULL,RECOVERY_METRES,&path);
        if (ok!=1) {
            if (walk) { route_free(walk); free(walk); }
            if (ok<0) break;
            continue;
        }
        path.walk=walk;
        Point end=route_point(m,&path,path.count-1);
        int64_t x=origin.x-end.x,y=origin.y-end.y;
        if (path.count==1 && x*x+y*y>WALK_JOIN_METRES*WALK_JOIN_METRES) {
            route_free(&path);
            continue;
        }
        *chosen=p;
        *out=path;
        return 1;
    }
    return 0;
}
