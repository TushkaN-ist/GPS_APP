#ifndef GPS_CAPTIONS_H
#define GPS_CAPTIONS_H

#include "view.h"
#include "vector.h"

/* Tile coordinates in pixels at the current zoom. The pointers live
   only for the current gather + draw, never across cache replacement. */
typedef struct {
    int x,y;
    const VectorLabels *labels;
} CaptionTile;

void captions_draw(const MapView *view, const Map *map, const CaptionTile *tiles,
                   int count, const uint32_t *palette, uint32_t *frame);

#endif
