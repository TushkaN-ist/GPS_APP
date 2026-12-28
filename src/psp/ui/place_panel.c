#include "lang.h"
#include "place_panel.h"
#include "places.h"
#include "draw.h"

#include <stdio.h>
#include <string.h>

#define NIGHT COLOR(0a1a2a)
#define RULE COLOR(2c455d)
#define FOCUS COLOR(2554be)
#define CROSS COLOR(80baff)
#define SQUARE COLOR(f4a5d6)
#define BACK COLOR(ff8087)

static void star(int x,int y,uint32_t color,int filled)
{
    /* The bottom three rows are split into the two lower tips. */
    static const int span[]={0,0,1,1,2,2,8,7,6,5,4,4,5,5,5,6};
    if (filled) {
        for (int i=0;i<16;++i) {
            int gap=i<=12 ? 0 : (i-12)*2-1;
            int w=span[i]-gap+1;
            rect(x-span[i],y+i-8,w,1,color);
            rect(x+gap,y+i-8,w,1,color);
        }
    } else {
        for (int d=-1;d<=1;d+=2) {
            line(x,y-8,x+3*d,y-3,1,color);
            line(x+3*d,y-3,x+8*d,y-2,1,color);
            line(x+8*d,y-2,x+4*d,y+2,1,color);
            line(x+4*d,y+2,x+5*d,y+7,1,color);
            line(x+5*d,y+7,x,y+4,1,color);
        }
    }
}

static void clock_icon(int x,int y,uint32_t color,uint32_t bg)
{
    circle(x,y,8,color);
    circle(x,y,6,bg);
    line(x,y-4,x,y,1,color);
    line(x,y,x+3,y+2,1,color);
}

void place_star_draw(const Picker *s,int y)
{
    if (s->place_message) {
        int w=width(NORMAL,lang_text(s->place_message))+24;
        if (w>WIDTH-18) w=WIDTH-18;
        pill(9,y,w,24,NAVY);
        fitted(21,y+17,NORMAL,GOLD,lang_text(s->place_message),w-24);
        return;
    }
    const char *action=s->starred ? tr(UNSTAR) : tr(STAR);
    pill(9,y,width(NORMAL,action)+69,24,NAVY);
    star(24,y+12,GOLD,s->starred);
    pill(39,y+4,21,16,COLOR(364f66));
    text(46,y+16,SMALL,WHITE,"R");
    text(66,y+17,NORMAL,WHITE,action);
}

static void tabs(const Picker *s)
{
    rect(0,0,WIDTH,44,NAVY);
    rect(0,43,WIDTH,1,RULE);
    for (int i=0;i<2;++i) {
        int x=43+i*201;
        int key=i ? 445 : 9;
        int current=i==s->favorites;
        char count[12];
        snprintf(count,sizeof(count),"%d",
                 i ? s->places->favorite_count : s->places->recent_count);
        pill(key,12,26,18,COLOR(364f66));
        text(key+9,25,NORMAL,WHITE,i ? "R" : "L");
        if (current) rect(x,41,192,3,MINT);
        if (i) star(x+21,21,GOLD,1);
        else clock_icon(x+21,21,current ? MINT : MUTED,NAVY);
        text(x+40,27,LARGE,current ? WHITE : MUTED,i ? tr(FAVORITES) : tr(RECENT));
        pill(x+153,11,32,20,current ? MINT : RULE);
        text(x+169-width(NORMAL,count)/2,25,NORMAL,current ? NAVY : MUTED,count);
    }
}

static void centered(int y,int size,uint32_t color,const char *label)
{
    text(CX-width(size,label)/2,y,size,color,label);
}

static void confirm(const Picker *s,const Place *place)
{
    int clear=s->place_dialog==2;
    clock_icon(CX,81,GOLD,NIGHT);
    centered(121,LARGE,WHITE,clear ? tr(CLEAR_HISTORY) : tr(REMOVE_RECENT));
    if (clear) centered(153,TITLE,MUTED,tr(CLEAR_WARNING));
    else {
        const char *label=search_label(s,place->label);
        int w=width(TITLE,label);
        fitted(w<=436 ? CX-w/2 : 22,153,TITLE,GOLD,label,436);
    }
    centered(186,NORMAL,MINT,tr(KEEP_FAVORITES));
    button(16,1,CROSS,clear ? tr(CLEAR) : tr(DELETE));
    if (!clear) button(176,2,SQUARE,tr(CLEAR_ALL));
    button(399,0,BACK,clear ? tr(CANCEL) : tr(BACK));
}

/* Regional address labels often already end in ", <city>". Keep the
   locality on its own line without repeating it on the street line. */
static void address(const Picker *s,const Place *p,int y,int selected)
{
    char name[ADDRESS_SIZE];
    size_t n=strlen(p->label),city=strlen(p->city);
    if (city && n>city+2 && !strcmp(p->label+n-city,p->city) &&
        !strncmp(p->label+n-city-2,", ",2)) n-=city+2;
    memcpy(name,p->label,n);
    name[n]=0;
    const char *label=search_label(s,name);
    int size=width(TITLE,label)>388 ? NORMAL : TITLE;
    fitted(49,y+(city ? 16 : 24),size,WHITE,label,388);
    if (city) fitted(49,y+32,NORMAL,selected ? MINT : MUTED,search_label(s,p->city),388);
}

void place_list_draw(const Picker *s)
{
    const Places *p=s->places;
    const Place *items=s->favorites ? p->favorites : p->recent;
    int count=s->favorites ? p->favorite_count : p->recent_count;
    int row=s->place_row[s->favorites];
    rect(0,0,WIDTH,HEIGHT,NIGHT);
    tabs(s);
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    if (s->place_dialog && count) {
        confirm(s,&items[row]);
        return;
    }
    if (!count) {
        if (s->favorites) star(CX,100,GOLD,1);
        else clock_icon(CX,100,MINT,NIGHT);
        centered(140,LARGE,WHITE,s->favorites ? tr(NO_FAVORITES) :
                                              tr(NO_HISTORY));
        centered(169,NORMAL,MUTED,s->favorites ?
                 tr(HINT_FAVORITES) :
                 tr(HINT_HISTORY));
        button(16,3,MINT,tr(ADDRESS_SEARCH));
    } else {
        int visible=s->place_message ? 4 : 5;
        int top=row-visible/2;
        if (top>count-visible) top=count-visible;
        if (top<0) top=0;
        for (int j=0;j<visible && top+j<count;++j) {
            const Place *place=&items[top+j];
            int y=47+j*39, selected=top+j==row;
            if (selected) {
                rect(8,y,458,38,FOCUS);
                rect(8,y,3,38,MINT);
                line(449,y+14,454,y+19,1,WHITE);
                line(454,y+19,449,y+24,1,WHITE);
            } else if (top+j+1<count && top+j+1!=row)
                rect(19,y+38,437,1,RULE);
            if (s->favorites || places_favorite(p,place)) star(28,y+19,GOLD,1);
            else clock_icon(28,y+19,selected ? MINT : MUTED,selected ? FOCUS : NIGHT);
            address(s,place,y,selected);
        }
        if (count>visible) {
            int h=visible*39-1, thumb=h*visible/count;
            rect(471,47,3,h,RULE);
            rect(471,47+(h-thumb)*top/(count-visible),3,thumb,MINT);
        }
        button(15,1,CROSS,tr(OPEN));
        button(104,3,MINT,tr(SEARCH));
        button(172,2,SQUARE,s->favorites || places_favorite(p,&items[row]) ?
                             tr(REMOVE) : tr(STAR));
        if (!s->favorites) {
            pill(272,250,47,16,COLOR(364f66));
            text(277,262,SMALL,WHITE,"START");
            text(324,262,NORMAL,WHITE,tr(DELETE));
        }
    }
    button(414,0,BACK,tr(BACK));
    if (s->place_message) {
        rect(0,210,WIDTH,34,NAVY);
        rect(0,210,3,34,GOLD);
        fitted(14,232,NORMAL,GOLD,lang_text(s->place_message),452);
    }
}
