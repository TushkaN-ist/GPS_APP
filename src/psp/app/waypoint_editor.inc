/* This editor owns a draft, not the live journey. Release the old address
   book while browsing another map, as in the two-point destination browser. */
enum { WP_MAP, WP_SEARCH, WP_PLACES, WP_GPS, WP_ATLAS, WP_SOURCES };

static void wp_header(const char *title,const char *detail,uint32_t *frame)
{
    draw_begin(frame);
    rect(0,0,WIDTH,HEIGHT,NAVY);
    rect(0,0,WIDTH,38,NIGHT_PANEL);
    fitted(14,26,LARGE,WHITE,title,275);
    int w=width(NORMAL,detail);
    fitted(w<160 ? WIDTH-16-w : 302,24,NORMAL,MINT,detail,163);
    rect(0,243,WIDTH,1,COLOR(425970));
}

static void wp_list(const Waypoint *points,int count,int end,int row,const Nav *n,
                    const char *message,uint32_t *frame)
{
    char label[96];
    const char *mode=nav_selected_mode(n)==FOOT ? tr(WALK) : n->mode==BIKE ? tr(BIKE) : tr(CAR);
    snprintf(label,sizeof(label),"%s    %d / %d",mode,count,MAX_WAYPOINTS);
    wp_header(tr(WP_TITLE),label,frame);
    Point origin=(!nav_has_position(n) && (n->plan==BROWSE || n->plan==GOAL_ONLY))
                  ? n->center : nav_origin(n);
    GeoPoint pos=map_coordinates(n->map,origin);
    int x=text(17,58,NORMAL,MINT,tr(START));
    snprintf(label,sizeof(label),"%+.5f   %+.5f",pos.lat,pos.lon);
    fitted(x+14,58,NORMAL,MUTED,n->gps!=MANUAL ? tr(MY_POSITION) : label,280);
    text(408,58,SMALL,MUTED,"WGS 84");
    char names[MAP_PATH],localized[ADDRESS_SIZE*2];
    const Map *active=n->detail ? n->detail : n->map;
    if (!map_path(active,"tiles.nam",names)) names[0]=0;
    int first=row>4 ? row-4 : 0;
    for (int i=first;i<count+2 && i<first+5;i++) {
        int y=66+(i-first)*30;
        int selected=i==row,add=i==count,final=i>count;
        uint32_t bg=selected ? COLOR(2554be) : NAVY;
        uint32_t ink=add ? MINT : final ? COLOR(ff9393) : GOLD;
        if (selected) {
            rect(9,y,462,29,bg);
            rect(9,y,4,29,MINT);
        }
        if (i>first) line(30,y-9,30,y+7,1,COLOR(55748e));
        circle(30,y+14,9,ink);
        if (!final) {
            if (add) strcpy(label,"+"); else snprintf(label,sizeof(label),"%d",i+1);
            text(30-width(NORMAL,label)/2,y+18,NORMAL,NAVY,label);
        } else circle(30,y+14,4,bg);
        const char *name=add ? tr(WP_ADD) : tr(WP_NEW_END);
        if (!add && (!final || end)) {
            const char *raw=points[final ? count : i].label;
            name=lang_map(raw);
            if (name==raw && strcmp(lang_code(),"ru")) {
                street_address(names,raw,localized,sizeof(localized));
                name=localized;
            }
        }
        fitted(50,y+20,TITLE,add ? MINT : WHITE,name,320);
        if (final) fitted(386,y+19,NORMAL,ink,tr(FINISH),76);
        else if (selected && !add && count>1) text(408,y+19,NORMAL,MINT,"L / R");
    }
    const char *hint=row<count ? tr(WP_LIST_HINT) :
                     row==count && count==MAX_WAYPOINTS ? tr(WP_CAP) :
                     row==count ? tr(WP_ADD_HINT) : tr(WP_START_HINT);
    fitted(14,234,NORMAL,message ? GOLD : MUTED,message ? message : hint,452);
    button(16,1,COLOR(80baff),tr(SELECT));
    button(123,3,MINT,tr(FROM_ME));
    pill(221,250,44,16,COLOR(364f66));
    text(226,262,SMALL,WHITE,"START");
    fitted(270,262,NORMAL,WHITE,tr(WP_ROUTE),106);
    button(385,0,COLOR(ff8087),tr(CANCEL));
}

static void wp_sources(int option,const Map *map,const char *message,uint32_t *frame)
{
    const char *options[]={tr(WP_MAP),tr(ADDRESS_SEARCH),tr(WP_BOOK),tr(WP_COORD),tr(WP_OTHER)};
    wp_header(tr(WP_SAVE),lang_map(map->city),frame);
    for (int i=0;i<WP_SOURCES;i++) {
        int y=46+i*34;
        if (i==option) {
            rect(12,y,456,32,COLOR(2554be));
            rect(12,y,4,32,MINT);
        }
        circle(31,y+16,4,i==option ? MINT : COLOR(668299));
        fitted(49,y+22,TITLE,i==WP_ATLAS ? MINT : WHITE,options[i],365);
        if (i==option) text(440,y+22,TITLE,MINT,">");
    }
    fitted(16,233,NORMAL,message ? GOLD : MUTED,message ? message : tr(WP_MAP_HINT),446);
    button(18,1,COLOR(80baff),tr(SELECT));
    button(390,0,COLOR(ff8087),tr(BACK));
}

/* The regular map browser's Cross action resets the journey. Here the
   selection changes only the draft point's projection and address book. */
static int wp_maps(Catalog *c,const char *current,Nav *n,Picker *picker,
                   unsigned *held,uint32_t *frame)
{
    if (!c->entries) {
        wp_header(tr(MAP_LOADING),"",frame);
        present(frame);
        catalog_scan(c,current);
    }
    for (int i=0;i<c->count;i++)
        if (!strcasecmp(current,c->entries[i].path)) c->selected=i;
    int dirty=1,scroll=0;
    while (running) {
        if (standby_pending()) { recover(n,picker,NULL,NULL,held,frame); dirty=1; continue; }
        if (dirty) {
            map_menu_draw(c,0,0,scroll,NULL,frame);
            rect(215,7,160,29,NAVY);
            fitted(224,26,NORMAL,MINT,tr(WP_TARGET),144);
            rect(0,244,480,28,NAVY);
            button(18,1,COLOR(80baff),tr(SELECT));
            button(390,0,COLOR(ff8087),tr(BACK));
            present(frame);
            dirty=0;
        }
        SceCtrlData pad;
        if (!read_pad(&pad) || standby_pending()) continue;
        unsigned pressed=pad.Buttons & ~*held;
        *held=pad.Buttons;
        unsigned keys=repeating(pad.Buttons,pressed,sceKernelGetSystemTimeLow());
        if (pressed & PSP_CTRL_CIRCLE) return 0;
        if (c->count && (pressed & PSP_CTRL_CROSS) && !c->entries[c->selected].problem) return 1;
        if (keys & (PSP_CTRL_UP|PSP_CTRL_DOWN|PSP_CTRL_LEFT|PSP_CTRL_RIGHT)) {
            if (keys & (PSP_CTRL_UP|PSP_CTRL_DOWN)) catalog_move(c,keys&PSP_CTRL_DOWN ? 1 : -1);
            else map_menu_page(c,keys&PSP_CTRL_RIGHT ? 1 : -1);
            scroll=dirty=1;
        } else if (scroll && !(pad.Buttons&(PSP_CTRL_UP|PSP_CTRL_DOWN|PSP_CTRL_LEFT|PSP_CTRL_RIGHT))) {
            scroll=0;
            dirty=1;
        }
        if (!dirty) sceDisplayWaitVblankStart();
    }
    return 0;
}

static int wp_choose(Waypoint *point,int editing,Catalog *catalog,Nav *n,Picker *picker,
                     unsigned *held,uint32_t *frame)
{
    enum { SOURCE, PIN, COORDS };
    int state=SOURCE,option=WP_MAP,dirty=1,done=0,retry=0;
    char path[MAP_PATH],book[MAP_PATH];
    Map target={0};
    Picker search={0};
    Nav browse={.map=&target};
    CoordinatePanel digits;
    const char *message=NULL;
    const Map *active=n->detail ? n->detail : n->map;
    if (editing) strcpy(path,point->path);
    else if (!map_path(active,"map.bin",path)) return -1;
    GeoPoint cursor=editing ? point->point : map_coordinates(n->map,n->center);
    int level=editing ? 1 : n->level;
    if (!map_preview(&target,path)) return -1;
    if (!map_project(&target,cursor.lat,cursor.lon,&browse.center)) browse.center=target.demo[0];
    browse.level=level>map_max_zoom(&target) ? map_max_zoom(&target) : level;
    while (running) {
        if (standby_pending()) { recover(n,picker,&target,&search,held,frame); dirty=1; continue; }
        if (dirty) {
            if (state==COORDS) coordinate_draw(frame,&digits);
            else if (state==SOURCE) wp_sources(option,&target,message,frame);
            else ui_waypoint(&browse,&search,message,frame);
            present(frame);
            dirty=0;
        }
        SceCtrlData pad;
        if (!read_pad(&pad) || standby_pending()) continue;
        unsigned pressed=pad.Buttons & ~*held;
        *held=pad.Buttons;
        unsigned keys=repeating(pad.Buttons,pressed,sceKernelGetSystemTimeLow());
        int dx=!!(keys&PSP_CTRL_RIGHT)-!!(keys&PSP_CTRL_LEFT);
        int dy=!!(keys&PSP_CTRL_DOWN)-!!(keys&PSP_CTRL_UP);
        if (keys) { dirty=1; message=NULL; }
        if (state==COORDS) {
            int ok=coordinate_edit(&digits,dx,dy,pressed&PSP_CTRL_CROSS,pressed&PSP_CTRL_CIRCLE,&cursor);
            if (ok<0) { retry=0; state=SOURCE; }
            else if (ok) {
                if (map_project(&target,cursor.lat,cursor.lon,&browse.center)) {
                    point->point=cursor;
                    snprintf(point->label,sizeof(point->label),"%+.6f  %+.6f",cursor.lat,cursor.lon);
                    done=1;
                    break;
                }
                message=tr(WP_OUTSIDE);
                retry=1;
                option=WP_ATLAS;
                state=SOURCE;
            }
        } else if (state==SOURCE) {
            if (pressed&PSP_CTRL_CIRCLE) break;
            if (dy) option=(option+dy+WP_SOURCES)%WP_SOURCES;
            if (pressed&PSP_CTRL_CROSS) {
                if (option==WP_ATLAS) {
                    if (!retry) cursor=map_coordinates(&target,browse.center);
                    search_free(&search);
                    map_close(&target);
                    if (wp_maps(catalog,path,n,picker,held,frame)) {
                        const MapEntry *entry=catalog->entries+catalog->selected;
                        strcpy(path,entry->path);
                        if (!retry) cursor=entry->start;
                        browse.level=3;
                        option=retry ? WP_GPS : WP_MAP;
                        if (retry) state=COORDS;
                    }
                    if (!map_preview(&target,path)) { done=-1; break; }
                    if (!map_project(&target,cursor.lat,cursor.lon,&browse.center))
                        browse.center=target.demo[0];
                } else if (option==WP_GPS) {
                    if (!retry) coordinate_begin(&digits,map_coordinates(&target,browse.center));
                    state=COORDS;
                } else {
                    retry=0;
                    state=PIN;
                    if (option!=WP_MAP) {
                        if (!search.ids) search_init(&search,&target,
                            map_path(&target,"addresses.bin",book)?book:NULL);
                        saved_begin(&search);
                        if (option==WP_SEARCH) {
                            search.list_first=0;
                            search_begin(&search);
                        } else {
                            search.stage=PICK_PLACES;
                            search.list_first=1;
                            search.favorites=1;
                        }
                    }
                }
            }
        } else if ((search.stage==PICK_OFF || search.stage==PICK_LOCATION) && (pressed&PSP_CTRL_CROSS)) {
            if (search.stage==PICK_LOCATION) {
                point->point=search.place_point;
                snprintf(point->label,sizeof(point->label),"%s",search.label);
            } else {
                point->point=map_coordinates(&target,browse.center);
                snprintf(point->label,sizeof(point->label),"%s  %+.5f  %+.5f",
                         target.city,point->point.lat,point->point.lon);
            }
            done=1;
            break;
        } else if (search.stage!=PICK_OFF) {
            unsigned k=search.stage==PICK_LOCATION ?
                pressed & (PSP_CTRL_SELECT|PSP_CTRL_CIRCLE|PSP_CTRL_RTRIGGER) : keys;
            if (search.stage!=PICK_PLACES) k &= ~PSP_CTRL_TRIANGLE;
            if ((k&PSP_CTRL_SELECT) && search.stage==PICK_LOCATION) browse.center=search.location;
            picker_controls(&browse,&search,k,pressed & k,1);
            if (search.stage==PICK_OFF && !(k&PSP_CTRL_SELECT)) state=SOURCE;
        } else if (pressed&PSP_CTRL_CIRCLE) state=SOURCE;
        else if (pressed&PSP_CTRL_TRIANGLE) {
            coordinate_begin(&digits,map_coordinates(&target,browse.center));
            state=COORDS;
        } else if (pressed&PSP_CTRL_SELECT) {
            if (!search.ids) search_init(&search,&target,map_path(&target,"addresses.bin",book)?book:NULL);
            saved_begin(&search);
        } else if (pan_zoom(&browse,pad,pressed)) dirty=1;
        if (search.stage==PICK_MISSING) {
            search.stage=PICK_OFF;
            state=SOURCE;
            message=tr(NO_ADDRESS);
        }
        if (!dirty) sceDisplayWaitVblankStart();
    }
    if (done>0) strcpy(point->path,path);
    search_free(&search);
    map_close(&target);
    return done;
}

static void edit_waypoints(Journey *j,Nav *n,Picker *picker,uint32_t *frame,unsigned *held)
{
    Waypoint draft[MAX_TARGETS]={0};
    Catalog catalog={0};
    int count=0,dirty=1;
    const char *message=NULL;
    voice_cancel();
    if (nav_has_next_stop(n)) {
        for (unsigned i=n->stop-1;i+1<n->stops;i++) draft[count++]=j->stops.points[i];
    }
    int end=journey_goal(j,n,draft+count);
    int row=count;
    search_free(picker);
    while (running) {
        if (standby_pending()) { recover(n,picker,NULL,NULL,held,frame); dirty=1; continue; }
        if (dirty) {
            wp_list(draft,count,end,row,n,message,frame);
            present(frame);
            dirty=0;
        }
        SceCtrlData pad;
        if (!read_pad(&pad) || standby_pending()) continue;
        unsigned pressed=pad.Buttons & ~*held;
        *held=pad.Buttons;
        unsigned keys=repeating(pad.Buttons,pressed,sceKernelGetSystemTimeLow());
        if (!keys) { sceDisplayWaitVblankStart(); continue; }
        dirty=1;
        message=NULL;
        if (pressed&PSP_CTRL_CIRCLE) break;
        if (keys&(PSP_CTRL_UP|PSP_CTRL_DOWN)) {
            row=(row+(keys&PSP_CTRL_DOWN ? 1 : count+1))%(count+2);
        } else if (row<count && (pressed&(PSP_CTRL_LTRIGGER|PSP_CTRL_RTRIGGER))) {
            int other=row+(pressed&PSP_CTRL_LTRIGGER ? -1 : 1);
            if (other>=0 && other<count) {
                Waypoint tmp=draft[row];
                draft[row]=draft[other];
                draft[other]=tmp;
                row=other;
            }
        } else if (row<count && (pressed&PSP_CTRL_SQUARE)) {
            memmove(&draft[row],&draft[row+1],(count-row)*sizeof(*draft));
            count--;
        } else if (pressed&PSP_CTRL_CROSS) {
            if (row==count && count==MAX_WAYPOINTS) { message=tr(WP_CAP); continue; }
            int editing=row<count || (row>count && end);
            Waypoint point=editing ? draft[row>count ? count : row] : (Waypoint){0};
            int result=wp_choose(&point,editing,&catalog,n,picker,held,frame);
            if (result<0) message=tr(READ_ERROR);
            else if (result>0) {
                if (row==count) {
                    draft[count+1]=draft[count];
                    draft[count++]=point;
                    row=count;
                } else if (row>count) { draft[count]=point; end=1; }
                else draft[row]=point;
            }
        } else if (pressed&(PSP_CTRL_START|PSP_CTRL_TRIANGLE)) {
            if (!end) { row=count+1; message=tr(WP_MISSING); continue; }
            wp_list(draft,count,end,row,n,tr(CALCULATING),frame);
            present(frame);
            int live=(pressed&PSP_CTRL_TRIANGLE) || n->gps!=MANUAL || n->gps_pending;
            unsigned now=gps_seconds();
            message=journey_stops(j,n,picker,catalog.count ? &catalog : NULL,draft,count+1,
                                  live ? &now : NULL);
            if (!message) {
                if (live) ensure_receiver(n);
                break;
            }
        }
    }
    catalog_free(&catalog);
    if (!picker->ids) {
        const Map *active=n->detail ? n->detail : n->map;
        char path[MAP_PATH];
        search_init(picker,active,map_path(active,"addresses.bin",path) ? path : NULL);
    }
}
