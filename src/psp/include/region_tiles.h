#ifndef APP_REGION_TILES_H
#define APP_REGION_TILES_H
#include "map.h"
#include "vector.h"

/* Lifecycle of the regional atlas behind map_tile(). MSK1 uses RTA1.
   WLD1 uses RTA2, with a synthesized level 0 and stored levels 1..13. */
int region_tiles_open(Map *map);
void region_tiles_release(Map *map);
int region_tiles_reopen(Map *map);
void region_tiles_close(Map *map);
/* With a label buffer, return the text-free background whenever available.
   The caller owns the copied label records even after sector eviction. */
int region_tile_base(Map *map, int level, int x, int y, uint8_t *pixels, VectorLabels *labels);

#endif
