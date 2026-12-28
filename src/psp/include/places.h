#ifndef APP_PLACES_H
#define APP_PLACES_H

#include "search.h"

enum { RECENT_LIMIT=20, FAVORITE_LIMIT=40 };

typedef struct {
    GeoPoint point;
    char label[ADDRESS_SIZE];
    char city[32];
} Place;

typedef struct Places {
    int recent_count, favorite_count;
    Place recent[RECENT_LIMIT], favorites[FAVORITE_LIMIT];
} Places;

/* The caller owns the directory. Load tries .bak, then clears both lists. */
int places_load(Places *p,const char *path);
int places_save(const Places *p,const char *path);
int places_favorite(const Places *p,const Place *place);

/* Mutations return 1 for a change, 0 for no change and -1 for failure. */
int places_remember(Places *p,const Place *place);
int places_toggle(Places *p,const Place *place);
int places_remove(Places *p,int favorites,int index);
int places_clear_recent(Places *p);

#endif
