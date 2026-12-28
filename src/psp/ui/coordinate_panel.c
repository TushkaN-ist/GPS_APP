#include "coordinate_panel.h"
#include "draw.h"
#include "lang.h"

#include <math.h>

enum { LAT=0, LON=9, END=19, UNIT=1000000 };
#define ALERT COLOR(ff8991)

static void set_row(CoordinatePanel *panel,int start,int end,double value)
{
    /* A projected cursor can lie beyond a pole. Keep such a row visibly
       invalid until corrected instead of accepting a different location. */
    double magnitude=fabs(value);
    int ceiling=start==LAT ? 100*UNIT : 200*UNIT;
    int number=!(magnitude<ceiling/(double)UNIT) ? ceiling-1 : (int)(magnitude*UNIT+0.5);
    if (number>=ceiling) number=ceiling-1;
    panel->digits[start]=value<0;
    for (int i=end-1;i>start;i--) {
        panel->digits[i]=number%10;
        number/=10;
    }
}

void coordinate_begin(CoordinatePanel *panel,GeoPoint point)
{
    set_row(panel,LAT,LON,point.lat);
    set_row(panel,LON,END,point.lon);
    panel->cursor=LAT+1;
}

static int magnitude(const CoordinatePanel *panel,int start)
{
    int value=0,end=start==LAT ? LON : END;
    for (int i=start+1;i<end;i++) value=10*value+panel->digits[i];
    return value;
}

static int valid(const CoordinatePanel *panel,int start)
{
    return magnitude(panel,start)<=(start==LAT ? 90 : 180)*UNIT;
}

static double degrees(const CoordinatePanel *panel,int start)
{
    double value=magnitude(panel,start)/(double)UNIT;
    return panel->digits[start] ? -value : value;
}

int coordinate_edit(CoordinatePanel *panel,int dx,int dy,int accept,int cancel,GeoPoint *result)
{
    if (cancel) return -1;
    int pos=panel->cursor;
    if (accept) {
        if (!valid(panel,LAT) || !valid(panel,LON)) {
            if (valid(panel,pos<LON ? LAT : LON)) panel->cursor=pos<LON ? LON+1 : LAT+1;
            return 0;
        }
        if (!result) return 0;
        *result=(GeoPoint){degrees(panel,LAT),degrees(panel,LON)};
        return 1;
    }
    if (dx) panel->cursor=(pos+(dx>0 ? 1 : END-1))%END;
    else if (dy) {
        int base=(pos==LAT || pos==LON || pos==LON+1) ? 2 : 10;
        panel->digits[pos]=(panel->digits[pos]+(dy<0 ? 1 : base-1))%base;
    }
    return 0;
}

static void chevron(int x,int y,int dx,int dy,uint32_t color)
{
    line(x-4*dx-4*dy,y-4*dy+4*dx,x,y,1,color);
    line(x-4*dx+4*dy,y-4*dy-4*dx,x,y,1,color);
}

static void row(const CoordinatePanel *panel,int start,int top)
{
    int lat=start==LAT,end=lat ? LON : END;
    int active=panel->cursor>=start && panel->cursor<end;
    int negative=panel->digits[start],ok=valid(panel,start);
    uint32_t accent=!ok ? ALERT : active ? MINT : MUTED;
    const char *side=lat ? (negative ? tr(COORD_SOUTH) : tr(COORD_NORTH)) :
                           (negative ? tr(COORD_WEST) : tr(COORD_EAST));
    rect(10,top,460,68,active ? COLOR(193650) : NAVY);
    rect(10,top,3,68,active || !ok ? accent : COLOR(375470));
    fitted(27,top+29,TITLE,WHITE,lat ? tr(COORD_LAT) : tr(COORD_LON),104);
    int direction=negative ? -1 : 1;
    chevron(32,top+46,lat ? 0 : direction,lat ? -direction : 0,accent);
    fitted(46,top+50,NORMAL,accent,side,86);
    rect(141,top+13,1,42,COLOR(3c5872));

    /* Align decimal points in both rows and skip punctuation when moving. */
    for (int i=start;i<end;i++) {
        int x=424-28*(end-1-i)-(i<end-6 ? 9 : 0);
        int focus=i==panel->cursor;
        char ch[2]={(char)(i==start ? (negative ? '-' : '+') : '0'+panel->digits[i]),0};
        if (focus) {
            rect(x-12,top+18,25,32,ok ? COLOR(265bf2) : COLOR(9c354b));
            chevron(x,top+7,0,-1,accent);
            chevron(x,top+60,0,1,accent);
        } else rect(x-8,top+49,17,1,active ? COLOR(53718d) : COLOR(354e68));
        uint32_t ink=focus ? WHITE : !ok ? ALERT : i==start ? accent : active ? WHITE : NIGHT_INK;
        text(x-width(LARGE,ch)/2,top+41,LARGE,ink,ch);
    }
    circle(265,top+40,2,accent);
    text(444,top+41,LARGE,accent,"°");
}

void coordinate_draw(uint32_t *frame,const CoordinatePanel *panel)
{
    draw_begin(frame);
    rect(0,0,WIDTH,HEIGHT,COLOR(0a1a2a));
    rect(0,0,WIDTH,40,NAVY);
    circle(25,20,9,MINT);
    circle(25,20,7,NAVY);
    for (int d=-1;d<=1;d+=2) {
        line(25+5*d,20,25+12*d,20,1,MINT);
        line(25,20+5*d,25,20+12*d,1,MINT);
    }
    circle(25,20,2,MINT);
    fitted(46,27,LARGE,WHITE,tr(COORD_TITLE),186);
    int w=width(NORMAL,tr(COORD_DEGREES));
    fitted(377-(w<136 ? w : 136),25,NORMAL,MUTED,tr(COORD_DEGREES),136);
    pill(389,9,78,22,COLOR(24435c));
    text(428-width(NORMAL,"WGS 84")/2,25,NORMAL,MINT,"WGS 84");

    row(panel,LAT,51);
    row(panel,LON,129);
    rect(0,208,WIDTH,36,COLOR(192f46));
    int here=panel->cursor<LON ? LAT : LON;
    if (!valid(panel,LAT) || !valid(panel,LON)) {
        int bad=valid(panel,here) ? (here==LAT ? LON : LAT) : here;
        circle(24,226,8,ALERT);
        text(24-width(NORMAL,"!")/2,231,NORMAL,NAVY,"!");
        fitted(42,231,NORMAL,WHITE,bad==LAT ? tr(COORD_LAT_LIMIT) : tr(COORD_LON_LIMIT),423);
    } else {
        chevron(36,226,-1,0,MINT);
        chevron(52,226,1,0,MINT);
        fitted(65,231,NORMAL,WHITE,tr(COORD_CHOOSE),159);
        chevron(281,219,0,-1,MINT);
        chevron(281,233,0,1,MINT);
        fitted(296,231,NORMAL,WHITE,tr(CHANGE),164);
    }
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    button(21,1,COLOR(80baff),tr(COORD_ACCEPT));
    button(399,0,COLOR(ff8991),tr(CANCEL));
}
