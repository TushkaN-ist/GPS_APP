#include "address.h"

#include <stdlib.h>
#include <string.h>

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "Address indexes require a little-endian target"
#endif
typedef struct {
    char magic[4];
    uint32_t streets, houses, bytes;
    double lat, lon, m_per_lon;
} AddressHeader;

/* ADR2 starts with the same header and appends page information. */
typedef struct {
    uint32_t data_bytes, page_bytes, max_houses, reserved;
} RegionalIndex;

typedef struct {
    int32_t x, y;
    uint32_t count, bytes;
} Page;

_Static_assert(sizeof(AddressHeader)==40 && sizeof(Street)==12 && sizeof(CityHouse)==8,
               "Unexpected ADR1 layout");
_Static_assert(sizeof(RegionalIndex)==16 && sizeof(House)==12 && sizeof(Page)==16,
               "Unexpected ADR2 layout");

/* One input character can yield two bytes (Cyrillic, or e.g. oe). */
enum { MAX_CHARS = 255, KEY_SIZE = MAX_CHARS * 2 + 1 };

/* Input is NUL-terminated. A truncated sequence stops at the terminator. */
static int next_char(const unsigned char **s)
{
    unsigned c = *(*s)++;
    if (c < 128) return (int)c;
    if (c < 0xc2 || c > 0xf4) return -1;
    int extra = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    c &= 63u >> extra;
    for (int i = 0; i < extra; ++i) {
        unsigned b = *(*s)++;
        if ((b & 0xc0) != 0x80) return -1;
        c = (c << 6) | (b & 63);
    }
    if ((extra == 2 && c < 0x800) || (extra == 3 && c < 0x10000) ||
        (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff) return -1;
    return (int)c;
}

static int valid_pool(const char *pool, uint32_t bytes, int *accented)
{
    if (pool[bytes-1]) return 0;
    const unsigned char *p = (const unsigned char *)pool;
    const unsigned char *end = p + bytes;
    unsigned count = 0;
    while (p < end) {
        int c = next_char(&p);
        if (!c) count = 0;
        else if (c < 32 || (c >= 127 && c < 160) || ++count > MAX_CHARS) return 0;
        if (accented && ((c>=192 && c<=383) || c==U'ẞ' || (c>=0x300 && c<=0x36f)))
            *accented=1;
    }
    return 1;
}

static int valid_entry(const char *pool, uint32_t bytes, uint32_t offset,
                       int x, int y, int width, int height)
{
    return offset < bytes && (!offset || !pool[offset-1]) && pool[offset] &&
           x >= -width && x < width && y >= -height && y < height;
}

void addresses_release_file(Addresses *a)
{
    if (!a) return;
    if (a->file) mapio_close(a->file);
    a->file=NULL;
}

void addresses_close(Addresses *a)
{
    if (!a) return;
    addresses_release_file(a);
    address_aliases(a,NULL,NULL);
    free(a->streets);
    free(a->city_houses);
    free(a->houses);
    free(a->strings);
    *a = (Addresses){0};
}

static int read_city(Addresses *a, const AddressHeader *h)
{
    if (h->streets > 12000 || h->houses > 120000 || h->bytes > 1024*1024) return 0;
    MapStream *f = a->file;
    size_t street_bytes = (h->streets+1)*sizeof(Street);
    size_t house_bytes = h->houses*sizeof(CityHouse);
    long expected = (long)(sizeof(*h) + street_bytes + house_bytes + h->bytes);
    if (mapio_seek(f,0,SEEK_END) || mapio_tell(f) != expected || mapio_seek(f,sizeof(*h),SEEK_SET))
        return 0;

    a->streets = malloc(street_bytes);
    if (house_bytes) a->city_houses = malloc(house_bytes);
    a->numbers = a->strings = malloc(h->bytes);
    if (!a->streets || !a->strings || (house_bytes && !a->city_houses) ||
        mapio_read(a->streets,1,street_bytes,f) != street_bytes ||
        (house_bytes && mapio_read(a->city_houses,1,house_bytes,f) != house_bytes) ||
        mapio_read(a->strings,1,h->bytes,f) != h->bytes || !valid_pool(a->strings,h->bytes,NULL) ||
        a->streets[0].first || a->streets[h->streets].first != h->houses)
        return 0;
    for (uint32_t i = 0; i < h->streets; ++i) {
        const Street *s = &a->streets[i];
        if (s->first > s[1].first ||
            !valid_entry(a->strings,h->bytes,s->name,s->x,s->y,HALF_W,HALF_H))
            return 0;
        uint32_t count = s[1].first-s->first;
        if (count > a->max_houses) a->max_houses = count;
    }
    for (uint32_t i = 0; i < h->houses; ++i) {
        const CityHouse *b = &a->city_houses[i];
        if (!valid_entry(a->strings,h->bytes,b->number,b->x,b->y,HALF_W,HALF_H)) return 0;
    }
    mapio_close(f);
    a->file = NULL;
    return 1;
}

/* ADR2 keys are followed by their original UTF-8 labels. Earlier exporters
   replaced accents with separators. Flag those labels during validation,
   using a spare bit in the in-memory offset (dictionary limit 3.5 MiB).
   No second index or scan of all display strings on every keystroke. */
#define REFOLD (UINT32_C(1) << 31)
static int prepare_label(const Addresses *a, uint32_t bytes, uint32_t *ref)
{
    uint32_t offset=*ref;
    if (offset >= bytes || (offset && a->strings[offset-1])) return 0;
    const char *key = a->strings+offset;
    const char *label = key+strlen(key)+1;
    if (label >= a->strings+bytes || !*label) return 0;
    int accented=0;
    if (!valid_pool(label,strlen(label)+1,&accented)) return 0;
    if (accented) *ref |= REFOLD;
    return 1;
}

const char *address_text(const Addresses *a, uint32_t offset)
{
    const char *entry = a->strings+(offset & ~REFOLD);
    return a->regional ? entry+strlen(entry)+1 : entry;
}

House address_house(const Addresses *a, uint32_t id)
{
    if (a->regional) return a->houses[id];
    const CityHouse *h = &a->city_houses[id];
    return (House){h->number,h->x,h->y};
}

static int read_region(Addresses *a, const AddressHeader *h)
{
    MapStream *f = a->file;
    RegionalIndex r;
    if (mapio_read(&r,sizeof(r),1,f) != 1 || h->streets > 200000 || h->houses > 10000000 ||
        h->bytes > 3584*1024 || r.data_bytes > 512*1024*1024 ||
        !r.page_bytes || r.page_bytes > 1024*1024 || r.max_houses > h->houses)
        return 0;
    size_t street_bytes = (h->streets+1)*sizeof(Street);
    uint32_t ids = h->streets > r.max_houses ? h->streets : r.max_houses+1;
    if (street_bytes + h->bytes + r.page_bytes + ids*sizeof(uint32_t) > 3584*1024)
        return 0;
    a->data_offset = (long)(sizeof(*h)+sizeof(r)+street_bytes+h->bytes);
    if (mapio_seek(f,0,SEEK_END) || mapio_tell(f) != a->data_offset + (long)r.data_bytes ||
        mapio_seek(f,sizeof(*h)+sizeof(r),SEEK_SET)) return 0;
    a->streets = malloc(street_bytes);
    a->houses = malloc(r.page_bytes);
    a->strings = malloc(h->bytes);
    if (!a->streets || !a->houses || !a->strings ||
        mapio_read(a->streets,1,street_bytes,f) != street_bytes ||
        mapio_read(a->strings,1,h->bytes,f) != h->bytes || a->strings[h->bytes-1] ||
        a->streets[0].offset || a->streets[h->streets].offset != r.data_bytes)
        return 0;
    for (uint32_t i = 0; i < h->streets; ++i) {
        Street *s = &a->streets[i];
        if (s[1].offset > r.data_bytes || s[1].offset < s->offset+sizeof(Page) ||
            s[1].offset - s->offset > r.page_bytes+sizeof(Page) ||
            !prepare_label(a,h->bytes,&s->name) || !prepare_label(a,h->bytes,&s->town)) return 0;
    }
    a->page_bytes = r.page_bytes;
    a->max_houses = r.max_houses;
    return 1;
}

int addresses_open(Addresses *a, const Map *map, const char *path)
{
    if (!a) return 0;
    *a = (Addresses){.current=-1};
    if (!map || !path || !(a->file=mapio_open(path))) return 0;
    AddressHeader h;
    a->regional = map->regional;
    if (mapio_read(&h,sizeof(h),1,a->file) != 1 ||
        memcmp(h.magic,a->regional ? "ADR2" : "ADR1",4) ||
        !h.streets || !h.bytes || h.lat != map->lat ||
        h.lon != map->lon || h.m_per_lon != map->m_per_lon ||
        !(a->regional ? read_region(a,&h) : read_city(a,&h))) {
        addresses_close(a);
        return 0;
    }
    a->street_count = h.streets;
    a->house_count = h.houses;
    return 1;
}

int addresses_reopen(Addresses *a, const Map *m)
{
    if (!a || !a->regional || !a->streets) return 1; /* ADR1 is fully resident. */
    addresses_release_file(a);
    if (!m || m->regional!=a->regional) return 0;
    /* Addresses belong to the selected city, including on a shared atlas. */
    char path[MAP_PATH];
    int n=snprintf(path,sizeof(path),"%saddresses.bin",m->directory);
    if (n<0 || n>=MAP_PATH) return 0;
    MapStream *f=mapio_open(path);
    if (!f) return 0;
    AddressHeader h;
    RegionalIndex r;
    uint32_t bytes=a->data_offset-sizeof(h)-sizeof(r)-(a->street_count+1)*sizeof(Street);
    if (mapio_read(&h,sizeof(h),1,f)!=1 || memcmp(h.magic,"ADR2",4) ||
        h.streets!=a->street_count || h.houses!=a->house_count || h.bytes!=bytes ||
        h.lat!=m->lat || h.lon!=m->lon || h.m_per_lon!=m->m_per_lon ||
        mapio_read(&r,sizeof(r),1,f)!=1 || r.data_bytes!=a->streets[a->street_count].offset ||
        r.max_houses!=a->max_houses || r.page_bytes!=a->page_bytes ||
        mapio_seek(f,0,SEEK_END) || mapio_tell(f)!=a->data_offset+(long)r.data_bytes) {
        mapio_close(f);
        return 0;
    }
    a->file=f;
    return 1;
}

int address_load(Addresses *a, uint32_t id)
{
    if (!a || id >= a->street_count) return 0;
    if ((int)id == a->current) return 1;
    if (a->regional && !a->file) return 0;
    a->current = -1;
    a->loaded_count = 0;
    const Street *s = &a->streets[id];
    if (!a->regional) {
        a->location = (Point){s->x,s->y};
        a->loaded_count = s[1].first-s->first;
        a->current = (int)id;
        return 1;
    }
    uint32_t bytes = s[1].offset - s->offset - sizeof(Page);
    Page p;
    int half=a->regional==2 ? WIDE_HALF : REGION_HALF_W;
    if (bytes > a->page_bytes || mapio_seek(a->file,a->data_offset+s->offset,SEEK_SET) ||
        mapio_read(&p,sizeof(p),1,a->file) != 1 || p.count > a->max_houses ||
        p.x < -half || p.x >= half || p.y < -half || p.y >= half ||
        p.bytes > bytes || p.count*sizeof(House)+p.bytes != bytes ||
        (bytes && mapio_read(a->houses,1,bytes,a->file) != bytes)) return 0;
    a->numbers = (char *)(a->houses+p.count);
    if (p.bytes && !valid_pool(a->numbers,p.bytes,NULL)) return 0;
    for (uint32_t i = 0; i < p.count; ++i) {
        const House *b = &a->houses[i];
        if (!valid_entry(a->numbers,p.bytes,b->number,b->x,b->y,
                         half,half)) return 0;
    }
    a->location = (Point){p.x,p.y};
    a->loaded_count = p.count;
    a->current = (int)id;
    return 1;
}

/* OSM uses both Cyrillic and Latin glyphs for identical house suffixes. */
static unsigned house_letter(unsigned c)
{
    static const char latin[] = "abcehkmoptxy";
    static const unsigned russian[] = {U'а',U'в',U'с',U'е',U'н',U'к',U'м',U'о',U'р',U'т',U'х',U'у'};
    if (c < 'a' || c > 'z') return c;
    const char *hit = strchr(latin,(int)c);
    return hit ? russian[hit-latin] : c;
}

static void shorten(char *key, const char *long_form, const char *short_form)
{
    size_t from = strlen(long_form), to = strlen(short_form);
    while ((key = strstr(key,long_form))) {
        memcpy(key,short_form,to);
        memmove(key+to,key+from,strlen(key+from)+1);
        key += to;
    }
}

/* Latin-1 and Latin Extended-A folded for the A-Z keyboard. A dot marks
   punctuation or a multi-letter expansion handled below. */
static unsigned latin_base(unsigned c, unsigned *tail)
{
    static const char base[] =
        "aaaaaa.ceeeeiiiidnooooo.ouuuuy.." /* U+00C0 */
        "aaaaaa.ceeeeiiiidnooooo.ouuuuy.y"
        "aaaaaaccccccccddddeeeeeeeeeegggg" /* U+0100 */
        "gggghhhhiiiiiiiiii..jjkkklllllll"
        "lllnnnnnnnnnoooooo..rrrrrrssssss"
        "ssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    _Static_assert(sizeof(base)==193,"Unexpected Latin fold table");
    if (c>=192 && c<=383 && base[c-192]!='.') return base[c-192];
    switch (c) {
    case U'Æ': case U'æ': *tail='e'; return 'a';
    case U'Œ': case U'œ': *tail='e'; return 'o';
    case U'Ĳ': case U'ĳ': *tail='j'; return 'i';
    case U'Þ': case U'þ': *tail='h'; return 't';
    case U'ẞ': case U'ß': *tail='s'; return 's';
    default: return c;
    }
}

static int normalize(const char *text, int house, int regional, char *out)
{
    const unsigned char *p = (const unsigned char *)text;
    unsigned len = 0, chars = 0;
    while (*p) {
        int decoded = next_char(&p);
        if (decoded < 0 || ++chars > MAX_CHARS) return 0;
        unsigned c = (unsigned)decoded;
        if (c>=0x300 && c<=0x36f) continue; /* Decomposed accent. */
        if ((c>=192 && c<=383) || c==U'ẞ') {
            unsigned tail=0;
            c=latin_base(c,&tail);
            if (tail) {
                out[len++]=(char)c;
                out[len++]=(char)tail;
                continue;
            }
        }
        if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        if (c >= U'А' && c <= U'Я') c += U'а'-U'А';
        if (c == U'Ё' || c == U'ё') c = U'е';
        if (house) c = house_letter(c);
        if (c >= U'а' && c <= U'я') {
            if (regional && !house) {
                out[len++] = (char)(0xe0 + c - U'а');
                continue;
            }
            out[len++] = (char)(0xc0 | (c >> 6));
            out[len++] = (char)(0x80 | (c & 63));
        } else if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                   (house && (c == '/' || c == '-'))) {
            out[len++] = (char)c;
        } else if (!house && len && out[len-1] != ' ') {
            out[len++] = ' ';
        }
    }
    if (len && out[len-1] == ' ') --len;
    out[len] = 0;
    if (house) {
        shorten(out,"корпус","к");
        shorten(out,"корп","к");
        shorten(out,"строение","с");
        shorten(out,"стр","с");
        shorten(out,"ст","с");
    }
    return 1;
}

static const char *translate_key(const Addresses *a, uint32_t ref, char *key)
{
    const char *original = address_text(a,ref);
    char text[KEY_SIZE];
    text[0] = 0;
    a->translate(a->alias_path,original,text,sizeof(text));
    if (!text[0] || !strcmp(text,original) || !normalize(text,0,a->regional,key) || !*key)
        return NULL;
    return key;
}

/* A directory entry covers 32 bytes of the source dictionary. Build a
   bitmap of referenced offsets, then reuse those words for offsets into
   the translated pool. Repeated towns and street names are translated
   once, in source order. The pool holds only a byte tag and a C string
   per changed label, so no unaligned integer accesses are needed. */
enum { ALIAS_STEP = 32*1024, ALIAS_LIMIT = 1024*1024 };

void address_aliases(Addresses *a, AddressTranslate translate, const char *path)
{
    if (!a) return;
    free(a->alias_index);
    free(a->alias_keys);
    a->alias_index = NULL;
    a->alias_ranks = NULL;
    a->alias_keys = NULL;
    a->alias_blocks = 0;
    a->translate = NULL;
    if (!translate || !a->street_count || !a->streets || !a->strings) return;
    if (!path) path = "";
    size_t bytes = strlen(path)+1;
    if (bytes > sizeof(a->alias_path)) return;
    memmove(a->alias_path,path,bytes);
    a->translate = translate;

    uint32_t last = 0;
    for (uint32_t i = 0; i < a->street_count; ++i) {
        const Street *s = &a->streets[i];
        if ((s->name & ~REFOLD) > last) last = s->name & ~REFOLD;
        if (a->regional && (s->town & ~REFOLD) > last) last = s->town & ~REFOLD;
    }
    uint32_t blocks = last/32 + 1;
    uint32_t *index = a->alias_index = calloc(blocks+1,sizeof(*index)+1);
    if (!index) return; /* Lookup translates uncached labels on demand. */
    a->alias_ranks = (unsigned char *)(index+blocks+1);
    for (uint32_t i = 0; i < a->street_count; ++i) {
        uint32_t ref = a->streets[i].name & ~REFOLD;
        index[ref/32] |= UINT32_C(1) << (ref%32);
        if (a->regional) {
            ref = a->streets[i].town & ~REFOLD;
            index[ref/32] |= UINT32_C(1) << (ref%32);
        }
    }
    uint32_t used = 0, capacity = 0;
    for (uint32_t i = 0; i < blocks; ++i) {
        uint32_t mask = index[i];
        index[i] = used;
        while (mask) {
            unsigned tag = __builtin_ctz(mask);
            mask &= mask-1;
            char key[KEY_SIZE];
            if (!translate_key(a,i*32+tag,key)) continue;
            uint32_t len = strlen(key)+1;
            if (used+1+len > capacity) {
                if (capacity >= ALIAS_LIMIT) return;
                char *pool = realloc(a->alias_keys,capacity+ALIAS_STEP);
                if (!pool) return;
                a->alias_keys = pool;
                capacity += ALIAS_STEP;
            }
            a->alias_keys[used++] = (char)tag;
            memcpy(a->alias_keys+used,key,len);
            used += len;
        }
        a->alias_blocks = i+1;
    }
    index[blocks] = used;
}

static const char *alias_key(const Addresses *a, uint32_t ref, char *scratch)
{
    ref &= ~REFOLD;
    uint32_t block = ref/32;
    if (block >= a->alias_blocks) return translate_key(a,ref,scratch);
    uint32_t end = a->alias_index[block+1];
    for (uint32_t p = a->alias_index[block]; p < end; ) {
        const char *entry = a->alias_keys+p;
        if ((unsigned)*entry == ref%32) return entry+1;
        p += strlen(entry+1)+2;
    }
    return NULL;
}

/* Prefer word starts in either spelling over substring matches. */
static int term_rank(const char *s, const char *alias, const char *q)
{
    int rank = -1;
    while (s) {
        /* Short keyboard queries, often one character. Avoid repeated
           calls into newlib's general substring search on the PSP. */
        for (const char *p = s; *p; ++p) {
            if (*p != *q) continue;
            unsigned j = 1;
            while (q[j] && p[j] == q[j]) ++j;
            if (q[j]) continue;
            if (p == s || p[-1] == ' ') return 0;
            rank = 1;
        }
        s = alias;
        alias = NULL;
    }
    return rank;
}

/* A query can mix both spellings and fields. Each row is ranked once. */
static int street_rank(const char *name, const char *town, const char *terms,
                       const char *name_alias, const char *town_alias)
{
    int rank = 0, on_street = 0;
    for (const char *q = terms; *q; q += strlen(q)+1) {
        int match = term_rank(name,name_alias,q);
        if (match >= 0) on_street = 1;
        else if (town) match = term_rank(town,town_alias,q);
        if (match < 0) return -1;
        if (match) rank = 1;
    }
    return on_street ? rank : 1;
}

static const char *regional_key(const Addresses *a, uint32_t ref, char *scratch)
{
    if ((ref & REFOLD) && normalize(address_text(a,ref),0,1,scratch)) return scratch;
    return a->strings+(ref & ~REFOLD);
}

/* One byte per dictionary block remembers the last matched label for this
   query. Five bits identify the exact offset, two encode miss/word/part.
   Most towns and many street names are shared by several ADR2 rows. */
static int label_rank(const Addresses *a, uint32_t ref, const char *q)
{
    unsigned tag = ref%32;
    uint32_t block = (ref & ~REFOLD)/32;
    unsigned char *slot = block < a->alias_blocks ? a->alias_ranks+block : NULL;
    if (slot && *slot && (*slot & 31u) == tag) return (*slot >> 5)-2;
    char name[KEY_SIZE], alt[KEY_SIZE];
    int rank = term_rank(regional_key(a,ref,name),alias_key(a,ref,alt),q);
    if (slot) *slot = (unsigned char)(tag | ((rank+2)<<5));
    return rank;
}

static int filter(const Addresses *a, int street, const char *query, uint32_t *ids,
                  uint32_t previous)
{
    if (!a || !a->streets || !query || !ids || street < -1 ||
        (street >= 0 && (uint32_t)street >= a->street_count)) return 0;
    int house = street >= 0;
    uint32_t first = 0, end = a->street_count;
    if (house) {
        if (a->regional) {
            if (street != a->current) return 0;
            end = a->loaded_count;
        } else {
            first = a->streets[street].first;
            end = a->streets[street+1].first;
        }
    }
    char key[KEY_SIZE+1], name[KEY_SIZE];
    if (!normalize(query,house,a->regional,key)) return 0;
    size_t len = strlen(key);
    if (!len) {
        for (uint32_t i = first; i < end; ++i) ids[i-first] = i;
        return (int)(end-first);
    }
    key[len+1] = 0;
    int single = 1;
    for (size_t i = 0; i < len; ++i) if (key[i] == ' ') {
        key[i] = 0;
        single = 0;
    }

    /* Restore dictionary order before re-ranking: previous IDs are in two
       ranked buckets. On memory pressure a full search is equivalent. */
    uint32_t *bits = NULL;
    if (!house && previous < end) {
        if (!previous) return 0;
        bits = calloc((end+31)/32,sizeof(*bits));
        if (bits) for (uint32_t i = 0; i < previous; ++i)
            if (ids[i] < end) bits[ids[i]/32] |= UINT32_C(1) << (ids[i]%32);
    }
    int cache = !house && a->regional && a->alias_blocks && single &&
                (!bits || previous > a->alias_blocks/32);
    if (cache) memset(a->alias_ranks,0,a->alias_blocks);

    /* Two stable buckets in the caller's result space. */
    uint32_t front = 0, back = end-first;
    for (uint32_t i = first; i < end; ++i) {
        if (bits) {
            uint32_t mask = bits[i/32] & (UINT32_MAX << (i%32));
            if (!mask) { i |= 31; continue; }
            i = (i & ~31u) + __builtin_ctz(mask);
        }
        int rank;
        if (house) {
            if (!normalize(a->numbers+address_house(a,i).number,1,0,name)) continue;
            if (strncmp(name,key,len)) continue;
            rank = name[len] != 0;
        } else if (cache) {
            const Street *s = &a->streets[i];
            rank = label_rank(a,s->name,key);
            if (rank < 0 && label_rank(a,s->town,key) >= 0) rank = 1;
        } else {
            const Street *s = &a->streets[i];
            char town[KEY_SIZE], alt_name[KEY_SIZE], alt_town[KEY_SIZE];
            const char *n = name, *t = NULL, *an = NULL, *at = NULL;
            if (a->regional) {
                n = regional_key(a,s->name,name);
                t = regional_key(a,s->town,town);
            } else if (!normalize(a->strings+s->name,0,0,name)) continue;
            if (a->translate) {
                an = alias_key(a,s->name,alt_name);
                if (a->regional) at = alias_key(a,s->town,alt_town);
            }
            rank = street_rank(n,t,key,an,at);
        }
        if (rank == 0) ids[front++] = i;
        if (rank == 1) ids[--back] = i;
    }
    free(bits);
    uint32_t count = end-first-back;
    for (uint32_t i = 0; i < count/2; ++i) {
        uint32_t tmp = ids[back+i];
        ids[back+i] = ids[end-first-1-i];
        ids[end-first-1-i] = tmp;
    }
    memmove(ids+front,ids+back,count*sizeof(*ids));
    return (int)(front+count);
}

int address_matches(const Addresses *a, int street, const char *query, uint32_t *ids)
{
    return filter(a,street,query,ids,UINT32_MAX);
}

int address_refine(const Addresses *a, const char *query, uint32_t *ids, uint32_t previous_count)
{
    return filter(a,-1,query,ids,previous_count);
}
