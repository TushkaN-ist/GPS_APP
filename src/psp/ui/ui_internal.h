#ifndef GPS_UI_INTERNAL_H
#define GPS_UI_INTERNAL_H

#include "ui.h"

static inline int min(int a, int b) { return a < b ? a : b; }
static inline int max(int a, int b) { return a > b ? a : b; }

/* A trusted position lets us keep the path on screen through a GPS
   outage. The marker stays amber until live measurements resume. */
static inline int ui_hide_route(const Nav *n)
{
    return n->gps_pending || (n->gps != MANUAL && !n->gps_locked);
}

/* Navigation map and address selection use the same markers and scale. */
void ui_arrow(int x,int y);
void ui_map_legend(int level,int start_menu,float bearing);
void ui_pin(Point p);
void ui_parking_sign(int x,int y,int small);
Point ui_parking_badge(const Nav *n,Point road,Point goal,int tracking_y);
uint32_t ui_transit_color(unsigned type,int night);

int ui_draw_route_map(const Nav *n,MapView *view,int tracking,uint32_t *frame);
void ui_draw_search(const Nav *n,const Picker *picker,uint32_t *frame);

#endif
