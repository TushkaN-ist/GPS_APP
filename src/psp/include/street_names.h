#ifndef GPS_STREET_NAMES_H
#define GPS_STREET_NAMES_H

#include "map.h"
#include <stddef.h>

unsigned street_language_version(void);
void street_name(const char *path,const char *original,char *out,size_t cap);
/* Saved address labels keep the original spelling, including the house number. */
void street_address(const char *path,const char *original,char *out,size_t cap);
void street_map_name(const Map *map,const char *original,char *out,size_t cap);

#endif
