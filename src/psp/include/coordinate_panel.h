#ifndef APP_COORDINATE_PANEL_H
#define APP_COORDINATE_PANEL_H

#include "map.h"

/* Signed decimal degrees. Keep the signs independent of the magnitudes so
   the user can choose the hemisphere before entering a value near zero. */
typedef struct {
    uint8_t digits[19]; /* +/- DD dddddd, +/- DDD dddddd */
    uint8_t cursor;
} CoordinatePanel;

void coordinate_begin(CoordinatePanel *panel,GeoPoint point);
/* Right and down are positive. Only a successful accept writes result.
   Returns 1 on accept, -1 on cancel and 0 while the editor is open. */
int coordinate_edit(CoordinatePanel *panel,int dx,int dy,int accept,int cancel,GeoPoint *result);
void coordinate_draw(uint32_t *frame,const CoordinatePanel *panel);

#endif
