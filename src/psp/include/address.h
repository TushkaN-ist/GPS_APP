#ifndef APP_ADDRESS_H
#define APP_ADDRESS_H

#include "map.h"

/* Both formats use 12-byte street records. ADR1 has absolute house IDs.
   ADR2 keeps just the current street's houses in memory, with page-local IDs.
   Resolve name and town using address_text(): in ADR2 the in-memory offsets
   can carry an additional flag for accent-insensitive matching. */
typedef struct {
    uint32_t name;
    union {
        struct { uint32_t first; int16_t x, y; };
        struct { uint32_t town, offset; };
    };
} Street;

typedef struct { uint32_t number; int16_t x, y; } CityHouse;
typedef struct { uint32_t number; int32_t x, y; } House;

typedef void (*AddressTranslate)(const char *path, const char *original, char *out, size_t cap);

typedef struct {
    uint32_t street_count, house_count;
    Street *streets;
    CityHouse *city_houses;
    House *houses; /* ADR2 page, including its pool of numbers. */
    char *strings;
    int regional;
    MapStream *file;
    long data_offset;
    uint32_t max_houses, page_bytes, loaded_count;
    int current;
    Point location;
    char *numbers;
    AddressTranslate translate;
    char alias_path[MAP_PATH];
    uint32_t *alias_index, alias_blocks;
    unsigned char *alias_ranks;
    char *alias_keys;
} Addresses;

int addresses_open(Addresses *a, const Map *map, const char *path);
void addresses_release_file(Addresses *a);
int addresses_reopen(Addresses *a, const Map *map);
void addresses_close(Addresses *a);

/* Add translated street and town spellings to the existing search. Rebuild
   on language change. A NULL translator drops the cache and disables aliases. */
void address_aliases(Addresses *a, AddressTranslate translate, const char *path);

/* street == -1: search streets. Otherwise search one street's houses.
   ids must fit the unfiltered list. */
int address_matches(const Addresses *a, int street, const char *query, uint32_t *ids);

/* Street query extended by typing. ids holds the preceding results and
   must still have capacity for the entire street list. */
int address_refine(const Addresses *a, const char *query, uint32_t *ids, uint32_t previous_count);

int address_load(Addresses *a, uint32_t street);
House address_house(const Addresses *a, uint32_t id);
const char *address_text(const Addresses *a, uint32_t offset);

#endif
