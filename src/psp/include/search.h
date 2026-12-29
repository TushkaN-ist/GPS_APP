#ifndef APP_SEARCH_H
#define APP_SEARCH_H

#include "address.h"
#include "lang.h"

enum { PICK_OFF, PICK_STREET, PICK_HOUSE, PICK_LOCATION, PICK_MISSING, PICK_PLACES };
enum { KEY_COLS = 10, KEY_ROWS = 5, QUERY_SIZE = 65, ADDRESS_SIZE = 160 };

typedef struct {
    char text[QUERY_SIZE];
    int x, y, selected;
} Entry;

typedef struct {
    Addresses book;
    uint32_t *ids;
    int count, stage, street;
    unsigned language;
    char names_path[MAP_PATH];
    int latin; /* Shared by the street and number pads on this map. */
    Entry street_entry, house_entry;
    Point location;
    char label[ADDRESS_SIZE];
    /* A saved preview is projected directly onto the trip map. Search
       results from the keyboard use the local address index instead. */
    const struct Places *places;
    int favorites, place_row[2], place_dialog, starred;
    int from_places, list_first;
    GeoPoint place_point;
    char place_city[32];
    Message place_message;
} Picker;

void search_init(Picker *s, const Map *m, const char *path);
void search_init_map(Picker *s, const Map *map);
void search_free(Picker *s);
void search_language(Picker *s);
const char *search_label(const Picker *s,const char *label);
void search_begin(Picker *s);
void search_back(Picker *s);
void search_move(Picker *s, int dx, int dy, int step);
void search_type(Picker *s, int erase);
void search_accept(Picker *s);
const Entry *search_entry(const Picker *s);
const char *search_key(const Picker *s, int x, int y);
int search_layout_key(const Picker *s, int x, int y);
const char *search_item(const Picker *s, int index);
const char *search_street(const Picker *s);
/* Separate labels for the two lines of each regional street result. */
const char *search_name(const Picker *s, int index);
const char *search_town(const Picker *s, int index);

#endif
