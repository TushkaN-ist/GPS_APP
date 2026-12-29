#include "search.h"
#include "street_names.h"
#include "translit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Both alphabets share the same digit row and two wide buttons at the
   end of the last letter row. The right button shows the other alphabet. */
enum { SWITCH_ROW=3, SWITCH_COL=7 };
static const char *const keys[2][KEY_ROWS-1][KEY_COLS] = {
    {
        {"А","Б","В","Г","Д","Е","Ж","З","И","Й"},
        {"К","Л","М","Н","О","П","Р","С","Т","У"},
        {"Ф","Х","Ц","Ч","Ш","Щ","Ъ","Ы","Ь","Э"},
        {"Ю","Я","Ё","-","/","."," ","ABC"}
    }, {
        {"A","B","C","D","E","F","G","H","I","J"},
        {"K","L","M","N","O","P","Q","R","S","T"},
        {"U","V","W","X","Y","Z","'","&",",","#"},
        {"(",")","+","-","/","."," ","АБВ"}
    }
};
static const char *const digits[KEY_COLS] = {"1","2","3","4","5","6","7","8","9","0"};

static int row(int stage, int y)
{
    return stage == PICK_HOUSE ? (y+KEY_ROWS-1)%KEY_ROWS : y;
}

int search_layout_key(const Picker *s, int x, int y)
{
    return x==SWITCH_COL && row(s->stage,y)==SWITCH_ROW;
}

const char *search_key(const Picker *s, int x, int y)
{
    int r=row(s->stage,y);
    return r==KEY_ROWS-1 ? digits[x] : keys[!!s->latin][r][x];
}

static Entry *active(Picker *s)
{
    return s->stage == PICK_HOUSE ? &s->house_entry : &s->street_entry;
}

const Entry *search_entry(const Picker *s)
{
    return s->stage == PICK_HOUSE ? &s->house_entry : &s->street_entry;
}

static void refresh(Picker *s,int refine)
{
    Entry *e = active(s);
    int street = s->stage == PICK_STREET ? -1 : s->street;
    int extra = street >= 0 && !e->text[0];
    /* Warm the localized index once when opening the keyboard, before
       accepting rapid key presses. Keep it until the map or language changes. */
    if (street<0 && !s->book.translate)
        address_aliases(&s->book,street_name,s->names_path);
    if (extra) s->ids[0] = UINT32_MAX;
    if (street<0 && refine)
        s->count = address_refine(&s->book,e->text,s->ids,s->count);
    else s->count = extra + address_matches(&s->book,street,e->text,s->ids+extra);
    if (e->selected >= s->count) e->selected = 0;
}

void search_language(Picker *s)
{
    unsigned language=street_language_version();
    if (language==s->language) return;
    s->language=language;
    s->latin=translit_latin(lang_code());
    address_aliases(&s->book,NULL,NULL);
    if (s->stage==PICK_STREET) {
        s->street_entry.selected=0;
        refresh(s,0);
    }
}

void search_init(Picker *s, const Map *map, const char *path)
{
    *s = (Picker){0};
    if (!map_path(map,"tiles.nam",s->names_path)) s->names_path[0]=0;
    if (!addresses_open(&s->book,map,path)) return;
    search_language(s);
    uint32_t capacity = s->book.street_count;
    if (s->book.max_houses >= capacity) capacity = s->book.max_houses+1;
    s->ids = malloc(capacity * sizeof(*s->ids));
    if (!s->ids) addresses_close(&s->book);
}

void search_init_map(Picker *s, const Map *map)
{
    char path[MAP_PATH];
    search_init(s,map,map_path(map,"addresses.bin",path) ? path : NULL);
}

void search_free(Picker *s)
{
    free(s->ids);
    addresses_close(&s->book);
    *s = (Picker){0};
}

void search_begin(Picker *s)
{
    s->stage = PICK_OFF;
    search_language(s);
    s->stage = s->ids ? PICK_STREET : PICK_MISSING;
    s->street_entry = (Entry){0};
    s->street = -1;
    if (s->ids) refresh(s,0);
}

void search_back(Picker *s)
{
    if (s->stage == PICK_LOCATION) {
        s->stage = s->book.loaded_count ? PICK_HOUSE : PICK_STREET;
    } else if (s->stage == PICK_HOUSE) {
        s->stage = PICK_STREET;
    } else {
        s->stage = PICK_OFF;
        return;
    }
    refresh(s,0);
}

void search_move(Picker *s, int dx, int dy, int step)
{
    Entry *e = active(s);
    e->y = (e->y+dy+KEY_ROWS)%KEY_ROWS;
    int columns = row(s->stage,e->y) == SWITCH_ROW ? SWITCH_COL+1 : KEY_COLS;
    if (e->x >= columns) e->x = columns-1;
    e->x = (e->x+dx+columns)%columns;
    if (s->count) e->selected = (e->selected+step+s->count)%s->count;
}

void search_type(Picker *s, int erase)
{
    Entry *e = active(s);
    size_t len = strlen(e->text);
    if (erase) {
        if (!len) return;
        do { --len; } while (len && (e->text[len] & 0xc0) == 0x80);
        e->text[len] = 0;
    } else {
        if (search_layout_key(s,e->x,e->y)) {
            s->latin = !s->latin;
            return;
        }
        const char *key = search_key(s,e->x,e->y);
        if (!key || len + strlen(key) >= sizeof(e->text) ||
            (*key == ' ' && (!len || e->text[len-1] == ' '))) return;
        strcpy(e->text+len,key);
    }
    e->selected = 0;
    refresh(s,!erase);
}

const char *search_name(const Picker *s, int index)
{
    static char name[ADDRESS_SIZE*2];
    street_name(s->names_path,address_text(&s->book,s->book.streets[s->ids[index]].name),name,sizeof(name));
    return name;
}

const char *search_town(const Picker *s, int index)
{
    if (!s->book.regional) return "";
    static char town[ADDRESS_SIZE*2];
    street_name(s->names_path,address_text(&s->book,s->book.streets[s->ids[index]].town),town,sizeof(town));
    return town;
}

static const char *full_name(const Picker *s, int id)
{
    static char buf[ADDRESS_SIZE];
    const Street *street = &s->book.streets[id];
    const char *name = address_text(&s->book,street->name);
    if (!s->book.regional) return name;
    const char *town = address_text(&s->book,street->town);
    if (!strcmp(name,town)) return name;
    snprintf(buf,sizeof(buf),"%s, %s",name,town);
    return buf;
}

const char *search_label(const Picker *s,const char *label)
{
    static char display[ADDRESS_SIZE*2];
    street_address(s->names_path,label,display,sizeof(display));
    return display;
}

const char *search_street(const Picker *s)
{
    return search_label(s,full_name(s,s->street));
}

static int prefix_bytes(const char *text, int limit)
{
    int n = (int)strlen(text);
    if (n <= limit) return n;
    while (limit && (text[limit] & 0xc0) == 0x80) --limit;
    return limit;
}

/* Equal numbers are adjacent in the address file. Use that order even
   after a prefix search has moved exact matches to the top of the list.
   ADR1 IDs are absolute, ADR2 IDs start at zero on every street page. */
static const char *house_label(const Picker *s, uint32_t id)
{
    const Addresses *book = &s->book;
    const char *number = book->numbers + address_house(book,id).number;
    uint32_t first = book->regional ? 0 : book->streets[s->street].first;
    uint32_t end = first + book->loaded_count;
    uint32_t lo = id, hi = id+1;
    while (lo > first && !strcmp(number,book->numbers + address_house(book,lo-1).number)) --lo;
    while (hi < end && !strcmp(number,book->numbers + address_house(book,hi).number)) ++hi;
    if (hi-lo == 1) return number;

    /* No space before '[': street_address keeps the literal house suffix
       (including 12А in English) when localizing a preview or a saved place. */
    static char display[56]; /* Leave room for "Дом " in the keyboard row. */
    char suffix[24];
    int n = snprintf(suffix,sizeof(suffix),"[%u/%u]",(unsigned)(id-lo+1),(unsigned)(hi-lo));
    int bytes = prefix_bytes(number,(int)sizeof(display)-1-n);
    memcpy(display,number,bytes);
    strcpy(display+bytes,suffix);
    return display;
}

const char *search_item(const Picker *s, int index)
{
    uint32_t id = s->ids[index];
    if (s->stage == PICK_STREET) return search_label(s,full_name(s,(int)id));
    return id == UINT32_MAX ? tr(STREET_ONLY) : house_label(s,id);
}

void search_accept(Picker *s)
{
    if (!s->count || (s->stage != PICK_STREET && s->stage != PICK_HOUSE)) return;
    uint32_t id = s->ids[active(s)->selected];
    if (s->stage == PICK_STREET) {
        s->street = (int)id;
        if (!address_load(&s->book,id)) {
            s->stage = PICK_MISSING;
            return;
        }
        if (s->book.loaded_count) {
            s->stage = PICK_HOUSE;
            s->house_entry = (Entry){0};
            refresh(s,0);
            return;
        }
        id = UINT32_MAX;
    }
    if (id == UINT32_MAX) {
        s->location = s->book.location;
        snprintf(s->label,sizeof(s->label),"%s",full_name(s,s->street));
    } else {
        House house = address_house(&s->book,id);
        s->location = (Point){house.x,house.y};
        const Street *street = &s->book.streets[s->street];
        const char *name = address_text(&s->book,street->name);
        const char *town = s->book.regional ? address_text(&s->book,street->town) : name;
        const char *number = house_label(s,id);
        int bytes = (int)strlen(name);
        if (number != s->book.numbers + house.number)
            bytes = prefix_bytes(name,(int)sizeof(s->label)-3-(int)strlen(number));
        if (!strcmp(name,town)) snprintf(s->label,sizeof(s->label),"%.*s, %s",bytes,name,number);
        else snprintf(s->label,sizeof(s->label),"%.*s, %s, %s",bytes,name,number,town);
    }
    s->stage = PICK_LOCATION;
}
