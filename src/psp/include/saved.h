#ifndef GPS_SAVED_H
#define GPS_SAVED_H
#include "places.h"

enum SavedAction {
    SAVED_BACK, SAVED_TAB, SAVED_UP, SAVED_DOWN, SAVED_OPEN,
    SAVED_KEYBOARD, SAVED_MARK, SAVED_DELETE, SAVED_LIST
};

/* One file belongs to the Memory Stick. Picker instances can come and
   go when changing the active address index or choosing another city. */
void saved_init(const char *path);
void saved_begin(Picker *s);
void saved_result(Picker *s,const Map *index);
void saved_action(Picker *s,const Map *map,enum SavedAction action);

#endif
