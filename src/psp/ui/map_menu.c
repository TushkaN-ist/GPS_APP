#include "lang.h"
#include "map_menu.h"
#include "theme.h"
#include <string.h>

enum { DIVIDER = 225, MENU_TOP = 42, ROW = 49 };

void map_menu_page(Catalog *c, int direction)
{
    if (c->count<=MAP_MENU_ROWS) return;
    int pages=(c->count+MAP_MENU_ROWS-1)/MAP_MENU_ROWS;
    int page=(c->selected/MAP_MENU_ROWS+direction+pages)%pages;
    int next=page*MAP_MENU_ROWS+c->selected%MAP_MENU_ROWS;
    c->selected=next<c->count ? next : c->count-1;
}

static void heading(void)
{
    rect(0,0,WIDTH,MENU_TOP,NAVY);
    rect(0,MENU_TOP-1,WIDTH,1,COLOR(324961));
    /* Folded map, with a darker central panel. */
    for (int i=0;i<21;i++) {
        int d = i<7 ? 6-i : i<14 ? i-7 : 20-i;
        rect(14+i,11+d/2,1,16,i<7 ? MINT : i<14 ? COLOR(35a8ae) : COLOR(71dbdf));
    }
    fitted(46,28,LARGE,WHITE,tr(MAP_MENU),166);
}

static void center(int left, int right, int y, int size, uint32_t color, const char *s)
{
    int w = width(size,s);
    if (w>right-left) w = right-left;
    fitted((left+right-w)/2,y,size,color,s,right-left);
}

static void details(const MapEntry *e, char *out, size_t size)
{
    if (e->problem || !e->houses) {
        snprintf(out,size,"%s",e->problem ? lang_text(e->problem) : tr(NO_INDEX));
        return;
    }
    unsigned n=e->houses;
    const char *unit=lang_houses(n);
    char count[24];
    if (n>=1000000) snprintf(count,sizeof(count),"%u %03u %03u",n/1000000,n/1000%1000,n%1000);
    else if (n>=1000) snprintf(count,sizeof(count),"%u %03u",n/1000,n%1000);
    else snprintf(count,sizeof(count),"%u",n);
    snprintf(out,size,"%s  /  %s %s",e->regional==2 ? tr(MAP) : e->regional ? tr(REGION) : tr(CITY),count,unit);
}

static int preview(const MapEntry *entry, uint32_t *frame)
{
    Map m;
    if (!map_preview(&m,entry->path)) return 0;
    int z=m.regional ? 6 : 5;
    Point center={(m.demo[0].x+m.demo[1].x)/2,(m.demo[0].y+m.demo[1].y)/2};
    center.x -= ((DIVIDER+WIDTH)/2-CX)*(1<<z);
    MapView v=view_north_up(center,z);
    int ok=view_draw(&v,&m,frame);
    map_close(&m);
    return ok;
}

static void item(const MapEntry *e, int y, int selected, int active)
{
    int x=20;
    if (selected) {
        rect(9,y,DIVIDER-18,ROW-3,COLOR(2554be));
        rect(9,y,3,ROW-3,MINT);
        line(DIVIDER-25,y+19,DIVIDER-21,y+23,1,WHITE);
        line(DIVIDER-25,y+27,DIVIDER-21,y+23,1,WHITE);
    } else {
        rect(17,y+ROW-2,DIVIDER-35,1,COLOR(30475f));
    }
    if (active) {
        circle(x+3,y+14,3,MINT);
        x+=12;
    }
    const char *title=lang_map(e->title);
    int size=width(TITLE,title)<=DIVIDER-x-32 ? TITLE : NORMAL;
    fitted(x,y+20,size,WHITE,title,DIVIDER-x-32);
    char desc[96];
    details(e,desc,sizeof(desc));
    fitted(20,y+37,NORMAL,e->problem ? GOLD : selected ? MINT : MUTED,desc,DIVIDER-48);
}

void map_menu_loading(const MapEntry *entry,uint32_t *frame)
{
    draw_begin(frame);
    rect(0,0,WIDTH,HEIGHT,NAVY);
    center(12,WIDTH-12,122,LARGE,WHITE,lang_map(entry->title));
    center(12,WIDTH-12,150,TITLE,MINT,tr(MAP_LOADING));
}

void map_menu_draw(Catalog *c, int can_return, int linked, int scrolling,
                   const char *error, uint32_t *frame)
{
    draw_begin(frame);
    rect(0,0,WIDTH,HEIGHT,NAVY);
    MapEntry *e=c->count ? &c->entries[c->selected] : NULL;
    if (!e) {
        center(10,470,98,LARGE,WHITE,tr(NO_MAPS));
        center(10,470,129,TITLE,MINT,tr(MAP_FOLDER));
        center(10,470,162,NORMAL,MUTED,tr(MAP_UNPACK));
        center(10,470,182,NORMAL,MUTED,tr(MAP_REFRESH));
    } else {
        const char *title=lang_map(e->title);
        int size=width(NORMAL,title)<=WIDTH-DIVIDER-12 ? NORMAL : SMALL;
        /* A transient preview failure must not disable Cross or Triangle. */
        Message problem=e->problem;
        if (!scrolling && !problem && !preview(e,frame)) problem=TXT_READ_ERROR;
        if (problem) {
            rect(DIVIDER,MENU_TOP,WIDTH-DIVIDER,FOOTER-MENU_TOP,COLOR(213c56));
            center(DIVIDER+8,472,120,TITLE,GOLD,lang_text(problem));
            center(DIVIDER+8,472,145,NORMAL,WHITE,e->path);
            center(DIVIDER+8,472,171,NORMAL,MUTED,tr(MAP_CHECK));
        } else if (scrolling) {
            /* Keep fast page repeats free of tile reads and rasterization. */
            rect(DIVIDER,MENU_TOP,WIDTH-DIVIDER,FOOTER-MENU_TOP,COLOR(213c56));
            center(DIVIDER+6,WIDTH-6,138,size,WHITE,title);
            char desc[96];
            details(e,desc,sizeof(desc));
            center(DIVIDER+6,WIDTH-6,159,NORMAL,MINT,desc);
        } else {
            /* A truncated row can hide the difference between two regions. */
            if (width(NORMAL,title)>DIVIDER-(c->active==c->selected ? 32 : 20)-32) {
                rect(DIVIDER,MENU_TOP,WIDTH-DIVIDER,21,COLOR(213c56));
                center(DIVIDER+6,WIDTH-6,MENU_TOP+15,size,WHITE,title);
            }
            const char *credit="© OpenStreetMap contributors  /  ODbL";
            int night=theme_is_night();
            rect(DIVIDER,FOOTER-16,WIDTH-DIVIDER,16,night ? NIGHT_PANEL : WHITE);
            center(DIVIDER+1,WIDTH-1,FOOTER-4,SMALL,night ? NIGHT_INK : NAVY,credit);
        }
        rect(0,MENU_TOP,DIVIDER,FOOTER-MENU_TOP,NAVY);
        int start=c->selected/MAP_MENU_ROWS*MAP_MENU_ROWS;
        for (int i=start;i<c->count && i<start+MAP_MENU_ROWS;i++)
            item(&c->entries[i],MENU_TOP+5+(i-start)*ROW,i==c->selected,i==c->active);
        if (c->count<=3 && can_return && (linked || c->active!=c->selected) && !e->problem) {
            text(17,207,NORMAL,GOLD,tr(RESET_GPS));
            text(17,225,NORMAL,MINT,tr(SET_FINISH));
        } else if (c->count<=3) {
            pill(16,213,50,19,COLOR(364f66));
            text(25,227,NORMAL,MINT,"L + R");
            text(74,227,NORMAL,MUTED,tr(INTERCITY));
        }
    }
    heading();
    char info[64];
    if (c->incomplete) snprintf(info,sizeof(info),"%s",tr(INCOMPLETE));
    else if (c->count>MAP_MENU_ROWS) snprintf(info,sizeof(info),"< %d / %d >",c->selected+1,c->count);
    else snprintf(info,sizeof(info),"%d / %d",e?c->selected+1:0,c->count);
    int right=WIDTH-16-width(TITLE,info);
    pill(218,12,53,18,COLOR(364f66));
    text(224,25,SMALL,WHITE,"SELECT");
    fitted(280,26,NORMAL,MINT,tr(SETTINGS),right-286);
    text(right,27,TITLE,c->incomplete?GOLD:MINT,info);
    rect(0,FOOTER,WIDTH,1,COLOR(364f66));
    int x=19;
    if (e) {
        button(x,1,COLOR(80baff),tr(OPEN));
        x+=108;
    }
    button(x,2,COLOR(f4a5d6),tr(REFRESH));
    if (can_return) {
        if (e && !e->problem) button(252,3,MINT,tr(FINISH_HERE));
        button(391,0,COLOR(ff8087),tr(BACK));
    }
    else if (e) text(281,262,NORMAL,MUTED,tr(LINK_MAPS));
    else button(391,0,COLOR(ff8087),tr(EXIT));
    if (error) {
        rect(DIVIDER+7,157,WIDTH-DIVIDER-14,62,NAVY);
        int size=width(TITLE,error)>WIDTH-DIVIDER-22 ? NORMAL : TITLE;
        center(DIVIDER+11,WIDTH-11,181,size,GOLD,error);
        center(DIVIDER+11,WIDTH-11,203,NORMAL,WHITE,can_return ? tr(KEPT_ROUTE) : tr(MAP_CHECK));
    }
}
