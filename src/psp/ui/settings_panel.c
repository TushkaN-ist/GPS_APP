#include "lang.h"
#include "settings_panel.h"
#include "draw.h"
#include "ui.h"

#include <stdio.h>
#include <string.h>

#define NIGHT COLOR(0a1a2a)
#define RULE COLOR(2c455d)
#define ALERT COLOR(ff8991)

static void chevron(int x, int y, int dx, int dy, uint32_t c)
{
    line(x-4*dx-4*dy,y-4*dy+4*dx,x,y,1,c);
    line(x-4*dx+4*dy,y-4*dy-4*dx,x,y,1,c);
}

static void header(unsigned profile)
{
    rect(0,0,WIDTH,39,NAVY);
    rect(0,39,WIDTH,1,RULE);
    /* Three sliders. The same arrows mark the editable value below. */
    if (profile) ui_profile_icon(25,19,profile,MINT,NAVY);
    else for (int i=0;i<3;i++) {
        int y=12+i*7, x=i==1 ? 29 : 20;
        rect(14,y-1,21,2,MINT);
        circle(x,y,4,NAVY);
        circle(x,y,3,MINT);
    }
    fitted(46,27,LARGE,WHITE,profile ? tr(ROUTING) : tr(SETTINGS),122);
    pill(174,9,23,20,COLOR(2b465e));
    text(181,24,NORMAL,MINT,"R");
    fitted(203,24,NORMAL,WHITE,profile ? tr(GENERAL) : tr(ROUTING),68);
    chevron(284,13,0,-1,MINT);
    chevron(284,27,0,1,MINT);
    text(296,24,NORMAL,MUTED,tr(CHOOSE));
    chevron(374,20,-1,0,MINT);
    chevron(390,20,1,0,MINT);
    text(400,24,NORMAL,MUTED,tr(CHANGE));
}

static void icon(int row, int x, int y, uint32_t c, uint32_t bg, int theme)
{
    switch (row) {
    case SET_PROFILE:
        for (int i=-1;i<=1;++i) {
            rect(x-7,y+5*i-1,2,2,c);
            rect(x-3,y+5*i-1,11,2,c);
        }
        break;
    case SET_PRIORITY:
        circle(x-5,y+5,3,c);
        circle(x+5,y-5,3,c);
        line(x-5,y+5,x-5,y,1,c);
        line(x-5,y,x+5,y,1,c);
        line(x+5,y,x+5,y-5,1,c);
        break;
    case SET_TOLL:
        circle(x,y,8,c);
        circle(x,y,6,bg);
        rect(x-1,y-4,2,9,c);
        line(x-3,y-2,x,y-4,1,c);
        rect(x-3,y+3,6,2,c);
        break;
    case SET_DIRT:
        for (int i=-1;i<=1;i+=2)
            line(x+3*i,y-7,x+7*i,y+7,1,c);
        for (int i=-1;i<=1;++i) circle(x+i,y+4*i,1,c);
        break;
    case SET_FERRY:
        rect(x-4,y-6,9,5,c);
        rect(x-2,y-5,5,3,bg);
        for (int i=0;i<5;++i) rect(x-8+i,y-1+i,17-2*i,1,c);
        rect(x-7,y+5,15,2,c);
        break;
    case SET_METRO:
        line(x-7,y+5,x-5,y-5,1,c);
        line(x-5,y-5,x,y+3,1,c);
        line(x,y+3,x+5,y-5,1,c);
        line(x+5,y-5,x+7,y+5,1,c);
        break;
    case SET_TRAIN:
        rect(x-6,y-7,13,11,c);
        rect(x-4,y-5,9,4,bg);
        for (int i=-1;i<=1;i+=2) {
            circle(x+3*i,y+1,1,bg);
            line(x+3*i,y+4,x+6*i,y+7,1,c);
        }
        break;
    case SET_BUS:
    case SET_TRAM:
    case SET_TROLLEY:
        if (row==SET_TRAM) {
            for (int i=-1;i<=1;i+=2) {
                line(x,y-8,x+4*i,y-6,1,c);
                line(x+4*i,y-6,x,y-4,1,c);
            }
        } else if (row==SET_TROLLEY) {
            line(x-3,y-4,x,y-8,1,c);
            line(x+2,y-4,x+5,y-8,1,c);
        }
        rect(x-7,y-4,15,10,c);
        rect(x-5,y-2,11,4,bg);
        for (int side=-1;side<=1;side+=2) {
            rect(x+side*4-1,y+3,3,1,bg);
            if (row==SET_TRAM) line(x+side*4,y+5,x+side*7,y+8,1,c);
            else rect(x+side*5-1,y+6,3,2,c);
        }
        if (row==SET_BUS) rect(x-3,y-6,7,2,c);
        break;
    case SET_LANGUAGE:
        circle(x,y,8,c);
        circle(x,y,6,bg);
        rect(x-7,y,15,1,c);
        line(x,y-7,x-3,y,1,c);
        line(x-3,y,x,y+7,1,c);
        line(x,y-7,x+3,y,1,c);
        line(x+3,y,x,y+7,1,c);
        break;
    case SET_PACK:
        for (int i=-2;i<=2;++i) {
            int h=i==0 ? 8 : i==1 || i==-1 ? 5 : 2;
            rect(x+i*4-1,y-h,2,h*2+1,c);
        }
        break;
    case SET_TRANSFER:
        for (int d=-1;d<=1;d+=2) {
            line(x-7*d,y-3*d,x+7*d,y-3*d,1,c);
            chevron(x+7*d,y-3*d,d,0,c);
        }
        break;
    case SET_RETURN:
    case SET_TIMETABLE:
    case SET_DEPART:
    case SET_DEPART_HOUR:
    case SET_DEPART_MIN:
        circle(x,y,8,c);
        circle(x,y,6,bg);
        line(x,y-4,x,y,1,c);
        line(x,y,x+3,y+2,1,c);
        break;
    case SET_DEPART_DATE:
        rect(x-7,y-6,15,14,c);
        rect(x-5,y-2,11,8,bg);
        for (int d=-1;d<=1;d+=2) {
            rect(x+4*d-1,y-8,3,3,c);
            rect(x+3*d-1,y,3,3,c);
        }
        break;
    case SET_NORTH:
        line(x+6,y-7,x-7,y,1,c);
        line(x+6,y-7,x,y+7,1,c);
        line(x-7,y,x-1,y+1,1,c);
        line(x-1,y+1,x,y+7,1,c);
        break;
    case SET_VOICE:
        rect(x-8,y-3,5,7,c);
        for (int i=0;i<5;i++) rect(x-4+i,y-3-i,1,7+i*2,c);
        line(x+3,y-2,x+3,y+2,1,c);
        line(x+6,y-5,x+8,y,1,c);
        line(x+6,y+5,x+8,y,1,c);
        break;
    case SET_ZOOM:
        line(x+2,y+2,x+7,y+7,1,c);
        circle(x-2,y-2,6,c);
        circle(x-2,y-2,4,bg);
        rect(x-4,y-2,5,1,c);
        rect(x-2,y-4,1,5,c);
        break;
    case SET_STICK:
        circle(x,y,8,c);
        circle(x,y,6,bg);
        circle(x,y,3,c);
        break;
    case SET_THEME:
        if (theme==THEME_AUTO) {
            /* A split disc distinguishes Auto from both fixed palettes. */
            circle(x,y,8,c);
            circle(x,y,6,bg);
            for (int d=-5;d<=5;++d) {
                int w=5;
                while (w*w+d*d>25) --w;
                rect(x,y+d,w+1,1,c);
            }
        } else if (theme==THEME_DAY) {
            circle(x,y,4,c);
            for (int d=-1;d<=1;d+=2) {
                line(x+6*d,y,x+8*d,y,1,c);
                line(x,y+6*d,x,y+8*d,1,c);
                line(x+4*d,y+4,x+6*d,y+6,1,c);
                line(x+4*d,y-4,x+6*d,y-6,1,c);
            }
        } else {
            circle(x-1,y,8,c);
            circle(x+3,y-3,7,bg);
            rect(x+2,y-5,5,1,c);
            rect(x+4,y-7,1,5,c);
        }
        break;
    }
}

static void format_time(char out[8], int minutes)
{
    if (minutes<0 || minutes>=1440) snprintf(out,8,"--:--");
    else snprintf(out,8,"%02d:%02d",minutes/60,minutes%60);
}

static const char *sun_hint(const ThemeInfo *sun)
{
    const char *const source[]={
        [SUN_MAP]=tr(MAP), [SUN_START]=tr(START), [SUN_DEMO]=tr(DEMO),
        [SUN_GPS]="GPS", [SUN_LAST_GPS]=tr(SUN_LAST)
    };
    if (!sun->source) return tr(SUN_SELECT);
    if (sun->night<0) return tr(SUN_CLOCK);
    static char line[128];
    if (sun->events.rise<0 && sun->events.set<0)
        snprintf(line,sizeof(line),"%s    /    %s",source[sun->source],
                 sun->night ? tr(SUN_POLAR_NIGHT) : tr(SUN_POLAR_DAY));
    else {
        char rise[8],set[8];
        format_time(rise,sun->events.rise);
        format_time(set,sun->events.set);
        snprintf(line,sizeof(line),tr(SUN_TIMES),rise,set,source[sun->source]);
    }
    return line;
}

static int zone_badge(int offset)
{
    char name[20];
    int minutes=offset<0 ? -offset : offset;
    char sign=offset<0 ? '-' : '+';
    if (minutes%60) snprintf(name,sizeof(name),"UTC%c%d:%02d",sign,minutes/60,minutes%60);
    else snprintf(name,sizeof(name),"UTC%c%d",sign,minutes/60);
    int w=width(SMALL,name);
    int x=WIDTH-w-28;
    pill(x,219,w+16,18,COLOR(2b465e));
    text(x+8,232,SMALL,MINT,name);
    return x;
}

static const char *hint(const Settings *s, int row, int unavailable,const ThemeInfo *sun)
{
    switch (row) {
    case SET_LANGUAGE: return tr(HINT_LANGUAGE);
    case SET_PACK: {
        if (unavailable) return tr(HINT_VOICE_MISSING);
        if (strcmp(s->voice,"auto")) return tr(HINT_PACK);
        static char description[192];
        snprintf(description,sizeof(description),tr(HINT_PACK_AUTO),
                 pack_name(pack_voice(s->language,s->voice)));
        return description;
    }
    case SET_RETURN:
        return s->return_seconds ? tr(HINT_TIMER)
                                 : tr(HINT_MANUAL);
    case SET_NORTH:
        return s->north_up ? tr(HINT_NORTH)
                           : tr(HINT_TRACK);
    case SET_VOICE:
        if (unavailable) return tr(HINT_VOICE_MISSING);
        return s->muted ? tr(HINT_MUTED)
                        : tr(HINT_VOICE);
    case SET_ZOOM:
        return tr(HINT_ZOOM);
    case SET_STICK:
        return tr(HINT_STICK);
    case SET_THEME:
        if (s->theme==THEME_DAY) return tr(HINT_DAY);
        if (s->theme==THEME_NIGHT) return tr(HINT_NIGHT);
        return sun_hint(sun);
    }
    return "";
}

static void settings_page(const Settings *s,int selected,unsigned profile,int voice_unavailable)
{
    const char *const labels[SET_COUNT] = {
        [SET_RETURN]=tr(RECENTER), [SET_NORTH]=tr(ORIENTATION),
        [SET_VOICE]=tr(VOICE), [SET_ZOOM]=tr(ZOOM),
        [SET_STICK]=tr(DEADZONE), [SET_THEME]=tr(THEME),
        [SET_LANGUAGE]=tr(LANGUAGE), [SET_PACK]=tr(VOICE_PACK),
        [SET_PROFILE]=tr(PROFILE), [SET_SEASON]=tr(SEASON), [SET_PRIORITY]=tr(PRIORITY),
        [SET_TOLL]=tr(TOLL_ROADS), [SET_DIRT]=tr(DIRT_ROADS), [SET_FERRY]=tr(FERRIES),
        [SET_METRO]=profile==CAR ? tr(PARKING) : tr(METRO), [SET_TRAIN]=tr(TRAINS),
        [SET_BUS]=tr(BUSES), [SET_TRAM]=tr(TRAMS), [SET_TROLLEY]=tr(TROLLEYS),
        [SET_TIMETABLE]=tr(TIMETABLE), [SET_TRANSFER]=tr(TRANSFER),
        [SET_DEPART]=tr(DEPART), [SET_DEPART_DATE]=tr(DEPART_DATE),
        [SET_DEPART_HOUR]=tr(DEPART_HOUR), [SET_DEPART_MIN]=tr(DEPART_MIN)
    };
    char delay[24], scale[32], zone[16], transfer[32];
    snprintf(delay,sizeof(delay),tr(SECONDS),s->return_seconds);
    snprintf(transfer,sizeof(transfer),tr(TRANSFER_MINUTES),s->transfer_minutes);
    snprintf(scale,sizeof(scale),tr(METRES_PIXEL),1<<s->zoom);
    snprintf(zone,sizeof(zone),"%d",s->deadzone);
    unsigned flags=s->options[profile>>1];
    int winter=s->winter_mask & profile;
    char date[16],hour[8],minute[8],depart[96];
    unsigned day=s->departure_date,seconds=s->departure_seconds;
    snprintf(date,sizeof(date),"%02u.%02u.%04u",day%100,day/100%100,day/10000);
    snprintf(hour,sizeof(hour),"%02u",seconds/3600%24);
    snprintf(minute,sizeof(minute),"%02u",seconds/60%60);
    snprintf(depart,sizeof(depart),"%s  %s:%s",tr(DEPART_FIXED),hour,minute);
    const char *values[SET_COUNT] = {
        [SET_RETURN]=s->return_seconds ? delay : tr(OFF),
        [SET_NORTH]=s->north_up ? tr(NORTH_UP) : tr(HEADING_UP),
        [SET_VOICE]=voice_unavailable ? tr(MISSING) : s->muted ? tr(OFF) : tr(ON),
        [SET_ZOOM]=scale, [SET_STICK]=zone,
        [SET_THEME]=s->theme==THEME_DAY ? tr(DAY) : s->theme==THEME_NIGHT ? tr(NIGHT) : tr(AUTO),
        [SET_LANGUAGE]=pack_name(s->language),
        [SET_PACK]=voice_unavailable ? tr(MISSING) :
                   !strcmp(s->voice,"auto") ? tr(AUTO) : pack_name(s->voice),
        [SET_PROFILE]=profile==CAR ? tr(CAR) : profile==FOOT ? tr(WALK) : tr(BIKE),
        [SET_SEASON]=winter ? tr(WINTER) : tr(SUMMER),
        [SET_PRIORITY]=flags & ROUTE_SHORTEST ? tr(SHORTEST) : tr(FASTEST),
        [SET_TOLL]=flags & ROUTE_NO_TOLL ? tr(EXCLUDE) : tr(ALLOW),
        [SET_DIRT]=flags & ROUTE_NO_DIRT ? tr(EXCLUDE) : tr(ALLOW),
        [SET_FERRY]=flags & ROUTE_NO_FERRY ? tr(EXCLUDE) : tr(ALLOW),
        [SET_TIMETABLE]=s->timetable ? tr(TIMETABLE_ARCHIVE) : tr(OFF),
        [SET_TRANSFER]=transfer,
        [SET_DEPART]=day ? depart : tr(DEPART_NOW),
        [SET_DEPART_DATE]=date, [SET_DEPART_HOUR]=hour, [SET_DEPART_MIN]=minute
    };
    if (profile==CAR) {
        values[SET_PARKING]=s->parking==PARK_ANY ? tr(PARK_NEAREST) :
                            s->parking==PARK_FREE ? tr(PARK_FREE_ONLY) :
                            s->parking==PARK_PAID ? tr(PARK_PAID_ONLY) : tr(OFF);
    } else for (int i=SET_METRO;i<SET_TIMETABLE;i++)
        values[i]=flags & settings_route_flag(i) ? tr(ON) : tr(OFF);

    int first=selected>=SET_PROFILE ? SET_PROFILE : 0;
    int rows=(first ? settings_visible_end(s,profile) : SET_PROFILE)-first;
    int visible=rows>8 ? 8 : rows;
    int height=168/visible, scroll=0;
    if (rows>visible) {
        /* Pin the profile, keep the selected option near the centre and
           let the user wrap up from the profile to the final option. */
        scroll=selected-first-visible/2;
        if (scroll<0) scroll=0;
        if (scroll>rows-visible) scroll=rows-visible;
        int track=(visible-1)*height;
        rect(474,42+height,3,track,RULE);
        rect(474,42+height+track*scroll/(rows-1),3,track*(visible-1)/(rows-1),MINT);
    }
    for (int line=0;line<visible;line++) {
        int i=first+line+(line ? scroll : 0);
        int top=42+height*line, y=top+height/2, focus=i==selected;
        int locked=(i==SET_VOICE || i==SET_PACK) && voice_unavailable;
        uint32_t bg=focus ? COLOR(2554be) : NIGHT;
        if (focus) {
            rect(9,top,WIDTH-18,height,bg);
            rect(9,top,3,height,MINT);
            if (!locked) {
                chevron(268,y,-1,0,WHITE);
                chevron(452,y,1,0,WHITE);
            }
        } else if (line+1<visible && i+1!=selected) rect(20,top+height-1,WIDTH-40,1,RULE);
        uint32_t ink=locked ? GOLD : focus ? MINT : MUTED;
        if (i==SET_SEASON) {
            ink=winter ? COLOR(ade4ff) : GOLD;
            if (winter) ui_snowflake(30,y,ink);
            else icon(SET_THEME,30,y,ink,bg,THEME_DAY);
        } else if (profile==CAR && i==SET_PARKING) {
            if (s->parking) ink=MINT;
            rect(22,y-8,17,17,ink);
            rect(23,y-7,15,15,bg);
            text(26,y+5,NORMAL,ink,"P");
        } else {
            if (i==SET_PROFILE || (i>=SET_METRO && (flags & settings_route_flag(i)))) ink=MINT;
            if (i==SET_TIMETABLE && s->timetable) ink=GOLD;
            if (i==SET_TRANSFER && s->transfer_minutes) ink=MINT;
            if (i>=SET_DEPART && day) ink=MINT;
            if ((i==SET_TOLL && (flags & ROUTE_NO_TOLL)) ||
                (i==SET_DIRT && (flags & ROUTE_NO_DIRT)) ||
                (i==SET_FERRY && (flags & ROUTE_NO_FERRY))) ink=GOLD;
            icon(i,30,y,focus ? MINT : MUTED,bg,s->theme);
        }
        fitted(50,y+5,TITLE,locked && !focus ? MUTED : WHITE,labels[i],206);
        int w=width(TITLE,values[i]);
        fitted(360-(w>164 ? 164 : w)/2,y+5,TITLE,ink,values[i],164);
    }
}

static const char *route_hint(const Settings *s,int selected,unsigned profile)
{
    if (profile==CAR && selected==SET_PARKING)
        return s->parking==PARK_OFF ? tr(HINT_PARK_OFF) :
               s->parking==PARK_ANY ? tr(HINT_PARK_ANY) : tr(HINT_PARK_FILTER);
    unsigned flags=s->options[profile>>1];
    if (profile==FOOT && (flags&ROUTE_SHORTEST) &&
        (selected==SET_PRIORITY || (selected>=SET_METRO && selected<=SET_TROLLEY)))
        return tr(HINT_TRANSIT_SHORT);
    switch (selected) {
    case SET_SEASON: return s->winter_mask & profile ? tr(HINT_ICE) : tr(CHECK_CROSSING);
    case SET_PRIORITY: return flags & ROUTE_SHORTEST ? tr(HINT_SHORTEST) : tr(HINT_FASTEST);
    case SET_TOLL: return flags & ROUTE_NO_TOLL ? tr(HINT_EXCLUDE) : tr(HINT_TOLL);
    case SET_DIRT: return flags & ROUTE_NO_DIRT ? tr(HINT_EXCLUDE) : tr(HINT_DIRT);
    case SET_FERRY: return flags & ROUTE_NO_FERRY ? tr(HINT_EXCLUDE) : tr(CHECK_CROSSING);
    case SET_METRO:
    case SET_TRAIN: return profile==BIKE ? tr(HINT_RAIL_BIKE) : tr(HINT_RAIL);
    case SET_BUS:
    case SET_TRAM:
    case SET_TROLLEY: return tr(HINT_SURFACE);
    case SET_TIMETABLE: {
        if (!s->timetable) return tr(HINT_TIMETABLE_OFF);
        unsigned bike=s->options[BIKE>>1];
        if (((flags & ROUTE_SHORTEST) || !(flags & ROUTE_TRANSIT_MASK)) &&
            ((bike & ROUTE_SHORTEST) || !(bike & ROUTE_RAIL_MASK))) return tr(HINT_TIMETABLE_NEED);
        return tr(HINT_TIMETABLE);
    }
    case SET_TRANSFER:
        if ((flags & ROUTE_SHORTEST) || !(flags & ROUTE_TRANSIT_MASK)) return tr(HINT_TIMETABLE_NEED);
        return s->transfer_minutes ? tr(HINT_TRANSFER) : tr(HINT_TRANSFER_ZERO);
    case SET_DEPART: return s->departure_date ? tr(HINT_DEPART) : tr(HINT_DEPART_NOW);
    case SET_DEPART_DATE: return tr(HINT_DEPART_DATE);
    case SET_DEPART_HOUR:
    case SET_DEPART_MIN: return tr(HINT_DEPART_CLOCK);
    default: return tr(HINT_PROFILE);
    }
}

static const char *save_problem(char *out,size_t cap)
{
    SettingsIssue issue=settings_last_error();
    const char *label;
    switch (issue.stage) {
    case SAVE_INVALID: return tr(SAVE_BAD_INPUT);
    case SAVE_READ: label=tr(SAVE_READ_ERROR); break;
    case SAVE_PREVIOUS: label=tr(SAVE_PREV_ERROR); break;
    case SAVE_WRITE: label=tr(SAVE_WRITE_ERROR); break;
    case SAVE_VERIFY: label=tr(SAVE_CHECK_ERROR); break;
    default: return tr(SAVE_FAILED);
    }
    if (!issue.code) return label;
    snprintf(out,cap,"%s  0x%08X",label,issue.code);
    return out;
}

void settings_draw(const Settings *s, int selected, unsigned profile, int voice_unavailable, int error,
                   const ThemeInfo *sun, uint32_t *frame)
{
    int routing=selected>=SET_PROFILE;
    draw_begin(frame);
    rect(0,0,WIDTH,HEIGHT,NIGHT);
    header(routing ? profile : 0);
    settings_page(s,selected,profile,voice_unavailable);

    int caution=selected==SET_SEASON || selected==SET_FERRY ||
                (profile!=CAR && selected>=SET_METRO && selected<=SET_TIMETABLE);
    uint32_t accent=error ? ALERT : caution ? GOLD : MINT;
    rect(0,213,WIDTH,FOOTER-213,COLOR(192f46));
    rect(0,213,3,FOOTER-213,accent);
    circle(22,228,7,accent);
    const char *marker=error || caution ? "!" : "i";
    text(22-width(SMALL,marker)/2,232,SMALL,NAVY,marker);
    int end=WIDTH;
    if (!error && selected==SET_THEME && s->theme==THEME_AUTO && sun->source && sun->night>=0)
        end=zone_badge(sun->offset);
    char problem[176];
    fitted(37,233,NORMAL,error ? ALERT : WHITE,
         error==2 ? tr(SEASON_ERROR) : error ? save_problem(problem,sizeof(problem)) : routing ? route_hint(s,selected,profile)
               : hint(s,selected,voice_unavailable,sun), end-45);

    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(21,1,COLOR(80baff),error ? tr(RETRY) : tr(SAVE));
    button(190,2,COLOR(f4a5d6),tr(RESET));
    button(401,0,ALERT,tr(CANCEL));
}
