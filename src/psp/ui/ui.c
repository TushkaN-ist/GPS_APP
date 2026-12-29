#include "street_names.h"
#include "translit.h"
#include "lang.h"
#include "ui_internal.h"
#include "theme.h"
#include "draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

void ui_arrow(int x, int y)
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
    uint32_t accent=ui_transit_color(ride->type,1);
    if (theme_is_night()) rect(8,top-1,w+2,height+2,COLOR(37506b));
    rect(9,top,w,height,theme_is_night() ? NIGHT_PANEL : NAVY);
    rect(9,top,4,height,accent);
    fitted(22,top+17,service_size,accent,title,w-right-36);
    fitted(w-right-3,top+17,action_size,MINT,action,right);
    fitted(22,top+39,label_size,WHITE,station,w-26-preview);
    if (preview) {
        int x=w+20-preview, y=top+35;
        uint32_t color=ui_transit_color(transfer->type,1);
        line(x-14,y-4,x-10,y,1,color);
        line(x-14,y+4,x-10,y,1,color);
        text(x,top+39,NORMAL,color,connection);
    }
    if (ride->scheduled) station_times(ride,transfer,board,gps,top,w);
}

/* Also show the next service on a walking approach without a timetable.
   Otherwise this leg can look like a route entirely on foot. */
static void walking_departure(const Nav *n,int top,int space)
{
    if (n->ferries) return;
    for (unsigned i=0;i<n->route.ride_count;i++) {
        const RailRide *ride=&n->route.rides[i];
        if (n->leg>=ride->last) continue;
        if (n->leg>=ride->first) return;
        char converted[96],title[192],clock[12],when[64];
        const char *service=ride->line;
        if (translit_latin(lang_code())) {
            translit_name(converted,sizeof(converted),service,lang_code());
            service=converted;
        }
        snprintf(title,sizeof(title),"%s  %s",transit_kind(ride),service);
        if (ride->scheduled) {
            departure_time(clock,ride->departure,ride->scheduled);
            snprintf(when,sizeof(when),"%s  %s",clock,tr(BUS_PLAN_TIME));
        } else snprintf(when,sizeof(when),"%s",tr(PT_NEXT));
        int right=min(122,width(NORMAL,when));
        if (ride->scheduled==1 && ride->type==2 && width(NORMAL,title)+right+36>space)
            snprintf(title,sizeof(title),"%s",service);
        int w=min(space,width(NORMAL,title)+right+42);
        uint32_t color=ui_transit_color(ride->type,1);
        rect(9,top,w,21,theme_is_night() ? NIGHT_PANEL : NAVY);
        rect(9,top,4,21,color);
        fitted(22,top+15,NORMAL,color,title,w-right-36);
        fitted(w-right-3,top+15,NORMAL,MINT,when,right);
        return;
    }
}

static const char *transit_note(const Nav *n)
{
    if (n->mode!=FOOT || n->walking || n->playing || n->ferries || n->cursor ||
        n->result!=ROUTED || (n->gps!=MANUAL && n->travelled>=40)) return NULL;
    switch (n->route.transit_status) {
    case TRANSIT_NO_DATA: return tr(PT_NO_DATA);
    case TRANSIT_ERROR: return tr(PT_ERROR);
    case TRANSIT_NO_LINES: return tr(PT_NO_LINES);
    case TRANSIT_NO_START: return tr(PT_NO_START);
    case TRANSIT_NO_END: return tr(PT_NO_END);
    case TRANSIT_NO_TRANSFER: return tr(PT_NO_TRANSFER);
    case TRANSIT_NOT_SHORTER: return tr(PT_NOT_SHORTER);
    case TRANSIT_NOT_FASTER: return tr(PT_NOT_FASTER);
    default: return NULL;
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
    const char *note=transit_note(n);
    int w = max(n->end_gap && next.type == TURN_ARRIVE ? 148 : 127,56+width(LARGE,dist));
    if (to_parking || handoff)
        w=min(space,max(w,56+width(NORMAL,to_parking ? tr(TO_PARKING) : tr(WALK_IN))));
    if (ride) w=space;
    int left=9,top=41;
    if (!n->follow && !n->cursor && n->gps==MANUAL) {
        Point dest=view_project(view,n->to), start=view_project(view,n->from);
        int extra=ride ? (ride->scheduled ? 17 : 0) :
                  (note || (n->route.ride_count && next.type!=TURN_ARRIVE) ? 23 : 0);
        if ((dest.x<w+24 && dest.y<117+extra) || (start.x<w+24 && start.y<102+extra)) top=146-extra;
        if (n->walk_dm || parking) {
            /* The third marker may occupy the remaining left corner.
               Try both sides, reserving room for the compass and caption. */
            Point stop=view_project(view,nav_node(n,n->end));
            if (parking) stop=ui_parking_badge(n,stop,dest,0);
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
        ui_parking_sign(x,y,0);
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
    if (note) {
        int size=width(NORMAL,note)>398 ? SMALL : NORMAL;
        int label=min(420,width(size,note)+22);
        rect(9,top+51,label,21,bg);
        rect(9,top+51,4,21,GOLD);
        fitted(21,top+66,size,GOLD,note,label-22);
    } else if (next.type!=TURN_ARRIVE) walking_departure(n,top+51,space);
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

void ui_map_legend(int level,int start_menu,float bearing)
{
    compass(bearing);
    const int scale[] = {50,100,200,500,1000,2000,5000,10000,20000,40000,80000,160000,320000,640000};
    int m = scale[level], w = m>>level;
    char info[32];
    snprintf(info,sizeof(info),"%d %s",m < 1000 ? m : m/1000,m < 1000 ? tr(M) : tr(KM));
    uint32_t bg=theme_is_night() ? NIGHT_PANEL : WHITE;
    uint32_t fg=theme_is_night() ? NIGHT_INK : NAVY;
    int bottom=start_menu ? START_HINT : FOOTER;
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
    ui_arrow(18,7);
    text(35,22,LARGE,WHITE,tr(MODE_TITLE));
    for (int s=-1;s<=1;s+=2) {
        line(393,16+4*s,397,16+8*s,1,MINT);
        line(401,16+4*s,397,16+8*s,1,MINT);
    }
    text(410,21,NORMAL,MUTED,tr(CHOOSE));
    ui_map_legend(n->level,n->start_menu,bearing);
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
    ui_arrow(18,7);
    text(35,21,TITLE,WHITE,tr(ORIGIN));
    if ((n->plan==TRIP || n->plan==GOAL_ONLY) && !nav_transit(n)) {
        circle(336,16,4,COLOR(ff737e));
        text(348,20,NORMAL,MUTED,tr(KEEP_DEST));
    }
    ui_map_legend(n->level,n->start_menu,0);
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
    if (n->walking || n->plan!=TRIP || ui_hide_route(n)) return "";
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
    if (n->walk_dm && !ui_hide_route(n)) {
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
        if (found) ui_parking_sign(left+15,y+11,1);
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
    else ui_arrow(18,7);
    int x;
    if (n->result == ROUTED && !ui_hide_route(n)) {
        distance_string(info,nav_remaining_metres(n));
        x = WIDTH-13-width(LARGE,info);
        if (!n->arrived) text(x,23,LARGE,WHITE,info);
    } else x = WIDTH-12;
    char train_date[64];
    const char *status = n->plan==BROWSE ? coordinates : n->gps_pending ? tr(START_HERE) : ui_hide_route(n) ? "GPS" :
                         n->arrived ? (n->walk_dm ? tr(WALK) : tr(END)) :
                         n->ferry ? tr(FERRY) : n->playing ? tr(DEMO_ACTIVE) :
                         n->gps != MANUAL ? "GPS" : tr(ROUTE);
    if (n->plan==TRIP && n->result==ROUTED && n->route.timetable && n->route.ride_count &&
        !n->arrived && !n->gps_pending && n->gps==MANUAL && !n->playing && !ui_hide_route(n)) {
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
    ui_map_legend(n->level,n->start_menu,bearing);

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
    if (picker->stage!=PICK_OFF) {
        ui_draw_search(n,picker,frame);
        return;
    }
    int tracking = !n->start_menu && !n->gps_pending && heading_active(n);
    float bearing = tracking && !n->north_up ? n->heading.angle : 0;
    Point center=n->start_menu ? n->start_point : n->center;
    MapView view = tracking ? view_make(n->center,n->level,bearing,n->north_up ? CY : FOLLOW_Y)
                            : view_north_up(center,n->level);
    int valid=ui_draw_route_map(n,&view,tracking,frame);
    if (n->mode_menu) mode_choices(n,bearing);
    else if (n->start_menu) start_choices(n,valid);
    else chrome(n,valid,next,bearing,&view);
}
