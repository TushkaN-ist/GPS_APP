#include "ui_internal.h"
#include "draw.h"
#include "lang.h"
#include "place_panel.h"
#include "theme.h"

#include <stdio.h>

enum { ADDRESS_ZOOM=1 };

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
    Map *map=n->detail && !n->detail->regional ? n->detail : n->map;
    MapView area=view_north_up(s->location,ADDRESS_ZOOM);
    int valid=s->from_places ? view_draw_trip(&area,n->map,n->detail,frame) :
                               view_draw(&area,map,frame);
    rect(0,0,WIDTH,TOP,NAVY);
    magnifier(19,15,NAVY);
    fitted(39,22,TITLE,WHITE,search_label(s,s->label),426);
    ui_map_legend(area.level,n->start_menu,0);
    ui_pin((Point){CX,CY});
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

static int draw_search_input(const Picker *s,int choosing)
{
    if (s->stage==PICK_PLACES) place_list_draw(s);
    else if (s->stage==PICK_STREET || s->stage==PICK_HOUSE) keyboard(s,choosing);
    else return 0;
    return 1;
}

void ui_draw_search(const Nav *n,const Picker *picker,uint32_t *frame)
{
    if (draw_search_input(picker,0)) return;
    if (picker->stage==PICK_LOCATION) {
        preview(n,picker,frame);
        return;
    }
    rect(0,0,WIDTH,HEIGHT,NAVY);
    text(24,92,LARGE,GOLD,tr(NO_SEARCH));
    text(24,125,NORMAL,WHITE,tr(NO_SEARCH_INDEX));
    text(24,145,NORMAL,MUTED,tr(CHANGE_MAP));
    button(32,0,COLOR(ff8087),tr(TO_MAP));
    button(151,3,MINT,tr(HELP));
}

static void ui_choose_point(Nav *n,const Picker *s,const char *message,uint32_t *frame,int stop)
{
    draw_begin(frame);
    if (draw_search_input(s,1)) return;
    int address=s->stage==PICK_LOCATION;
    MapView area=view_make(address ? s->location : n->center,address ? ADDRESS_ZOOM : n->level,0,CY);
    int valid=view_draw(&area,n->map,frame);
    rect(0,0,WIDTH,TOP,NAVY);
    ui_arrow(18,7);
    text(35,21,TITLE,MINT,stop ? tr(WP_TARGET) : tr(FINISH));
    fitted(105,21,TITLE,WHITE,address && s->from_places ? search_label(s,s->place_city) : lang_map(n->map->city),210);
    text(331,20,NORMAL,MUTED,address ? tr(ADDRESS) : tr(ZOOM_KEYS));
    ui_map_legend(area.level,n->start_menu,0);
    ui_pin((Point){CX,CY});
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
