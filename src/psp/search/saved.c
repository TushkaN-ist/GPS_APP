#include "lang.h"
#include "saved.h"

#include <stdio.h>
#include <string.h>

static Places book;
static char filename[MAP_PATH];
static int unsaved,prune_backup;

void saved_init(const char *path)
{
    int len=snprintf(filename,sizeof(filename),"%s",path);
    if (len<0 || len>=(int)sizeof(filename)) filename[0]=0;
    places_load(&book,filename);
    unsaved=prune_backup=0;
}

static void save(Picker *s,int changed)
{
    if (changed<0) {
        s->place_message=TXT_PLACES_ADD_FAIL;
        return;
    }
    if (changed || unsaved) {
        unsaved=!places_save(&book,filename);
        /* Rotate once more on explicit deletion, so restoring the backup
           cannot bring back a removed address or a cleared history. */
        if (!unsaved && prune_backup) {
            unsaved=!places_save(&book,filename);
            if (!unsaved) prune_backup=0;
        }
        if (unsaved) s->place_message=TXT_PLACES_WRITE_FAIL;
    }
}

static int count(const Picker *s)
{
    return s->favorites ? book.favorite_count : book.recent_count;
}

static void list(Picker *s)
{
    int *row=&s->place_row[s->favorites];
    if (*row>=count(s)) *row=count(s) ? count(s)-1 : 0;
    s->stage=PICK_PLACES;
    s->from_places=0;
    s->place_dialog=0;
}

void saved_begin(Picker *s)
{
    s->places=&book;
    s->place_message=TXT_NONE;
    s->place_row[0]=s->place_row[1]=0;
    s->favorites=!book.recent_count && book.favorite_count;
    s->from_places=0;
    s->list_first=book.recent_count || book.favorite_count;
    if (s->list_first) list(s);
    else search_begin(s);
}

/* Only an address that reached its map preview belongs in the history.
   The address database's row and house numbers can change on re-export. */
static void preview(Picker *s,const Place *place)
{
    s->stage=PICK_LOCATION;
    s->place_message=TXT_NONE;
    s->place_point=place->point;
    strcpy(s->place_city,place->city);
    strcpy(s->label,place->label);
    s->starred=places_favorite(&book,place);
    save(s,places_remember(&book,place));
    s->place_row[0]=0;
}

void saved_result(Picker *s,const Map *index)
{
    Place place={.point=map_coordinates(index,s->location)};
    const char *city=index->city;
    if (s->book.regional && (unsigned)s->street<s->book.street_count) {
        const char *town=address_text(&s->book,s->book.streets[s->street].town);
        if (*town && strlen(town)<sizeof(place.city)) city=town;
    }
    strcpy(place.city,city);
    strcpy(place.label,s->label);
    s->from_places=0;
    preview(s,&place);
}

static void star(Picker *s,const Place *place)
{
    int marked=places_favorite(&book,place);
    if (!marked && book.favorite_count==FAVORITE_LIMIT) {
        s->place_message=TXT_FAV_FULL;
        return;
    }
    int changed=places_toggle(&book,place);
    if (changed>0 && marked) prune_backup=1;
    if (changed>0) s->starred=!marked;
    save(s,changed);
    if (s->place_row[1]>=book.favorite_count)
        s->place_row[1]=book.favorite_count ? book.favorite_count-1 : 0;
}

void saved_action(Picker *s,const Map *map,enum SavedAction action)
{
    s->place_message=TXT_NONE;
    if (s->stage==PICK_LOCATION && action==SAVED_MARK) {
        Place place={.point=s->place_point};
        strcpy(place.city,s->place_city);
        strcpy(place.label,s->label);
        star(s,&place);
        return;
    }
    if (s->stage!=PICK_PLACES) {
        if (action==SAVED_LIST || (action==SAVED_BACK &&
            ((s->stage==PICK_LOCATION && s->from_places) ||
             (s->stage==PICK_STREET && s->list_first)))) list(s);
        else if (action==SAVED_BACK) search_back(s);
        return;
    }

    int *row=&s->place_row[s->favorites];
    int total=count(s);
    if (s->place_dialog) {
        if (action==SAVED_BACK) s->place_dialog=0;
        else if (action==SAVED_MARK) s->place_dialog=2;
        else if (action==SAVED_OPEN) {
            prune_backup=1;
            save(s,s->place_dialog==2 ? places_clear_recent(&book) :
                                       places_remove(&book,0,*row));
            list(s);
        }
        return;
    }
    if (action==SAVED_BACK) {
        if (s->list_first) s->stage=PICK_OFF;
        else search_begin(s);
    } else if (action==SAVED_KEYBOARD) {
        if (s->ids) search_begin(s);
        else s->place_message=TXT_PLACES_NO_SEARCH;
    } else if (action==SAVED_TAB) {
        s->favorites=!s->favorites;
        list(s);
    } else if (total) {
        if (action==SAVED_UP || action==SAVED_DOWN)
            *row=(*row+total+(action==SAVED_UP ? -1 : 1))%total;
        else if (action==SAVED_DELETE && !s->favorites) s->place_dialog=1;
        else if (action==SAVED_OPEN || action==SAVED_MARK) {
            /* The mutation can reorder or remove the selected row. */
            Place place=s->favorites ? book.favorites[*row] : book.recent[*row];
            if (action==SAVED_MARK) star(s,&place);
            else if (!map_project(map,place.point.lat,place.point.lon,&s->location))
                s->place_message=TXT_PLACES_OUTSIDE;
            else {
                s->from_places=1;
                preview(s,&place);
            }
        }
    }
}
