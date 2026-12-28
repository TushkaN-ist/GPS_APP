#ifndef APP_VIEW_H
#define APP_VIEW_H

#include "map.h"

enum { WIDTH = 480, HEIGHT = 272, STRIDE = 512, TOP = 32, FOOTER = 244,
       CX = WIDTH/2, CY = (TOP+FOOTER)/2, FOLLOW_Y = 166 };

/* Both the inverse sampler and the overlay projection use this transform.
   The centre can move by fractions of a metre between demo frames. */
typedef struct {
    float center_x, center_y;
    int level, anchor_y;
    float cosine, sine, east_scale;
} MapView;

MapView view_make(Point center, int level, float bearing, int anchor_y);
MapView view_north_up(Point center, int level);
Point view_project(const MapView *v, Point world);
int view_draw_trip(MapView *v, Map *region, Map *detail, uint32_t *frame);
int view_draw(const MapView *v, Map *m, uint32_t *frame);

#endif
