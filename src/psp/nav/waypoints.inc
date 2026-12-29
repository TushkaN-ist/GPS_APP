/* A user stop may take many border legs. Keep only the active path and
   the measured lengths of later legs, never road IDs from a previous map. */
int journey_goal(const Journey *j,const Nav *n,Waypoint *out)
{
    if (n->stops && n->stops<=MAX_TARGETS) {
        *out=j->stops.points[n->stops-1];
        return 1;
    }
    if (n->plan!=TRIP && n->plan!=GOAL_ONLY) return 0;
    Map header;
    const Map *m=n->map;
    Point pin=n->to;
    if (j->via && n->parts) {
        if (!border_path(j->via->target,out->path) || !map_probe(&header,out->path)) return 0;
        m=&header;
        pin=j->via->goal;
    } else if (!map_path(m,"map.bin",out->path)) return 0;
    out->point=map_coordinates(m,pin);
    snprintf(out->label,sizeof(out->label),"%s",*n->destination ? n->destination : m->city);
    return 1;
}

static const char *plan_local(Journey *j,Nav *n,const Catalog *catalog,Point goal,
                              const char *label,const unsigned *gps_now,int intermediate)
{
    char a[32];
    Nav trial=*n;
    trial.route=(Route){0};
    nav_clear_parts(&trial);
    nav_forget_stops(&trial);
    if (intermediate) { trial.stop=1; trial.stops=2; }
    trial.from=n->crossing ? n->position :
        (!nav_has_position(n) && (n->plan==BROWSE || n->plan==GOAL_ONLY) ? n->center : nav_origin(n));
    trial.to=goal;
    trial.plan=TRIP;
    trial.help=trial.start_menu=0;
    trial.place_name[0]=0;
    trial.receiver.confirm_move=0;
    trial.recovery=(Reacquire){0};
    snprintf(trial.destination,sizeof(trial.destination),"%s",label);
    if (gps_now) nav_from_gps(&trial,*gps_now);
    else nav_rebuild(&trial);
    if (!trial.gps_pending && trial.result!=ROUTED) {
        if (trial.result==NO_ROUTE && !(map_options(trial.mode)&ROUTE_NO_FERRY) &&
            border_area(n->map,a)) {
            trial.part=1;
            trial.parts=2;
            int status=start_trip(j,n,&trial,a,trial.to,catalog,gps_now!=NULL);
            if (!status) return NULL;
            return status==BORDER_OFFROAD && intermediate ? tr(WP_UNREACHABLE) : error_message(status);
        }
        route_free(&trial.route);
        return trial.result==OUT_OF_MEMORY ? tr(NO_MEMORY) :
               trial.result==NO_ROAD ? tr(NO_ROAD) : tr(NO_ROUTE);
    }
    if (intermediate && !trial.gps_pending && trial.end_gap>SNAP_METRES) {
        route_free(&trial.route);
        return tr(WP_SKIPPED);
    }
    if (!gps_now && !trial.gps_pending && !(trial.follow && trial.gps_locked))
        nav_overview(&trial);
    free(j->via);
    j->via=NULL;
    route_free(&n->route);
    *n=trial;
    return NULL;
}

static const char *to_stop(Journey *j,Nav *n,Picker *picker,const Catalog *catalog,
                           const Waypoint *stop,const unsigned *gps_now,int intermediate)
{
    Map target;
    Point goal;
    if (!map_probe(&target,stop->path)) return tr(READ_ERROR);
    if (!map_project(&target,stop->point.lat,stop->point.lon,&goal)) return tr(WP_OUTSIDE);
    char a[32],b[32];
    int local=!strcasecmp(n->map->directory,target.directory) ||
              (border_area(n->map,a) && border_area(&target,b) && !strcmp(a,b));
    if (local) {
        if (!map_project(n->map,stop->point.lat,stop->point.lon,&goal)) return tr(WP_OUTSIDE);
        return plan_local(j,n,catalog,goal,stop->label,gps_now,intermediate);
    }
    if (border_area(n->map,a) && border_area(&target,b))
        return plan_across(j,n,catalog,b,goal,stop->label,gps_now,intermediate);
    return plan_link(j,n,picker,catalog,&target,goal,stop->label,gps_now,intermediate);
}

/* Probe legs in isolation before committing the first one. A bad later
   point leaves the user's original map, route and GPS session untouched. */
static const char *measure_stops(WaypointPlan *list,unsigned count,unsigned first,
                                 const Catalog *catalog,unsigned mode)
{
    for (unsigned i=first;i<count;i++) {
        const Waypoint *from=&list->points[i-1];
        Map m;
        if (!map_open(&m,from->path)) return tr(READ_ERROR);
        Nav trial={.map=&m,.mode=mode,.plan=ORIGIN_ONLY};
        Picker tmp={0};
        Journey j={0};
        const char *error=tr(WP_OUTSIDE);
        if (map_project(&m,from->point.lat,from->point.lon,&trial.from)) {
            error=to_stop(&j,&trial,&tmp,catalog,&list->points[i],NULL,i+1<count);
            if (!error) {
                if (trial.result!=ROUTED) error=tr(NO_ROUTE);
                else if (trial.route.dm==0 && !nav_transit(&trial)) error=tr(WP_SAME);
                else if (i+1<count && trial.end_gap>SNAP_METRES) error=tr(WP_SKIPPED);
                else {
                    uint64_t dm=(uint64_t)trial.route.dm+trial.onward_dm+trial.walk_dm;
                    list->length[i]=dm>UINT32_MAX ? UINT32_MAX : (uint32_t)dm;
                }
            }
        }
        search_free(&tmp);
        route_free(&trial.route);
        journey_close(&j);
        map_close(&m);
        if (error) return error;
    }
    list->mode=mode;
    list->options=map_options(mode);
    list->timetable_version=map_timetable_version(mode);
    list->walk_options=walk_options(mode);
    list->winter=map_winter(mode);
    return NULL;
}

static void store_progress(const WaypointPlan *list,Nav *n,unsigned stop,unsigned count)
{
    n->stop=stop;
    n->stops=count;
    n->stop_error=0;
    n->after_stops_dm=0;
    for (unsigned i=stop;i<count;i++) {
        uint32_t dm=list->length[i];
        n->after_stops_dm=dm>UINT32_MAX-n->after_stops_dm ? UINT32_MAX : n->after_stops_dm+dm;
    }
}

const char *journey_stops(Journey *j,Nav *n,Picker *picker,const Catalog *catalog,
                          const Waypoint *points,unsigned count,const unsigned *gps_now)
{
    if (!count || count>MAX_TARGETS || !points) return tr(WP_MISSING);
    WaypointPlan draft={0};
    for (unsigned i=0;i<count;i++) {
        if (!memchr(points[i].path,0,MAP_PATH) || !memchr(points[i].label,0,ADDRESS_SIZE))
            return tr(READ_ERROR);
        if (i && fabs(points[i].point.lat-points[i-1].point.lat)<0.000001 &&
                 fabs(points[i].point.lon-points[i-1].point.lon)<0.000001) return tr(WP_SAME);
        draft.points[i]=points[i];
    }
    const char *error=measure_stops(&draft,count,1,catalog,nav_selected_mode(n));
    if (error) return error;
    int resume=n->playing && !gps_now;
    error=to_stop(j,n,picker,catalog,draft.points,gps_now,count>1);
    if (error) return error;
    j->stops=draft;
    store_progress(&j->stops,n,1,count);
    if (resume && !n->playing && n->result==ROUTED) nav_play(n);
    return NULL;
}

static void sync_stops(Journey *j,Nav *n,Picker *picker)
{
    if (!nav_has_next_stop(n) || n->plan!=TRIP || n->gps_pending || n->stop_error ||
        picker->stage!=PICK_OFF) return;
    WaypointPlan *list=&j->stops;
    if (list->mode!=n->mode || list->winter!=(unsigned)map_winter(n->mode) ||
        list->options!=map_options(n->mode) || list->walk_options!=walk_options(n->mode) ||
        list->timetable_version!=map_timetable_version(n->mode)) {
        if (measure_stops(list,n->stops,n->stop,NULL,n->mode)) {
            list->mode=0; /* A partial measurement cannot be reused on retry. */
            n->stop_error=1;
            n->after_stops_dm=0;
            n->playing=0;
            return;
        }
        store_progress(list,n,n->stop,n->stops);
    }
    while (nav_has_next_stop(n) && n->result==ROUTED && !nav_transit(n) &&
           (n->crossing || n->arrived)) {
        unsigned next=n->stop+1,total=n->stops;
        int demo=n->playing;
        n->notice=NOTICE_NONE;
        if (!n->gps_locked) n->position=nav_at(n,n->route.count-1);
        n->crossing=1;
        n->arrived=0;
        if (n->end_gap>SNAP_METRES || to_stop(j,n,picker,NULL,&list->points[next-1],NULL,next<total)) {
            n->stop_error=n->end_gap>SNAP_METRES ? 2 : 1;
            n->playing=0;
            n->after_stops_dm=0;
            break;
        }
        store_progress(list,n,next,total);
        if (demo && !n->playing) nav_play(n);
        if (n->follow) n->center=n->position;
    }
}
