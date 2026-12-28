#ifndef GPS_MAP_MENU_H
#define GPS_MAP_MENU_H
#include "catalog.h"
#include "draw.h"

enum { MAP_MENU_ROWS=4 };

void map_menu_page(Catalog *c, int direction);
void map_menu_draw(Catalog *c, int can_return, int linked, int scrolling,
                   const char *error, uint32_t *frame);
void map_menu_loading(const MapEntry *entry, uint32_t *frame);

#endif
