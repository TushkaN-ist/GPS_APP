#include "address.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char fixture[] = "build/tests/address-test.bin";
static const Map city = {.lat=53.536, .lon=49.41, .m_per_lon=66123.0};

typedef struct {
    char magic[4];
    uint32_t streets, houses, bytes;
    double lat, lon, m_per_lon;
} Header;

enum { STREETS = 5, HOUSES = 8 };
typedef struct {
    Header header;
    Street streets[STREETS+1];
    CityHouse houses[HOUSES];
    char strings[512];
} Data;

static uint32_t put_string(Data *d, const char *text)
{
    uint32_t offset = d->header.bytes;
    size_t size = strlen(text)+1;
    assert(offset+size <= sizeof(d->strings));
    memcpy(d->strings+offset,text,size);
    d->header.bytes += (uint32_t)size;
    return offset;
}

static Data sample(void)
{
    Data d = {0};
    d.header = (Header){"ADR1",STREETS,HOUSES,0,city.lat,city.lon,city.m_per_lon};
    const char *streets[] = {"улица Пушкина", "улица Ёлочная", "проспект Степана Разина",
                             "Широкая улица", "Тестовая GPS-улица"};
    const char *houses[] = {"1", "12А", "12 к.1", "12", "12 стр. 2", "12/3", "12-Б", "120"};
    for (unsigned i = 0; i < STREETS; ++i) {
        d.streets[i].name = put_string(&d,streets[i]);
        d.streets[i].first = i < 2 ? i : HOUSES;
    }
    d.streets[STREETS].first = HOUSES;
    for (unsigned i = 0; i < HOUSES; ++i) d.houses[i].number = put_string(&d,houses[i]);
    return d;
}

static void save(const Data *d, size_t bytes)
{
    FILE *f = fopen(fixture,"wb");
    assert(f && fwrite(&d->header,sizeof(Header),1,f) == 1);
    assert(fwrite(d->streets,sizeof(Street),STREETS+1,f) == STREETS+1);
    assert(fwrite(d->houses,sizeof(CityHouse),HOUSES,f) == HOUSES);
    assert(fwrite(d->strings,1,bytes,f) == bytes);
    assert(!fclose(f));
}

static void matches(void)
{
    Data d = sample();
    save(&d,d.header.bytes);
    Addresses a;
    uint32_t ids[HOUSES];
    Map wrong = city;
    wrong.regional = 1;
    assert(!addresses_open(&a,&wrong,fixture));
    assert(addresses_open(&a,&city,fixture));
    assert(!a.regional && !a.file && a.city_houses && !a.houses);
    assert(a.street_count == STREETS && a.house_count == HOUSES);
    assert(address_matches(&a,-1,"",ids) == STREETS);
    for (unsigned i = 0; i < STREETS; ++i) assert(ids[i] == i);
    assert(address_matches(&a,-1,"ЕЛОЧ",ids) == 1 && ids[0] == 1);
    assert(address_matches(&a,-1,"ёло",ids) == 1 && ids[0] == 1);
    assert(address_matches(&a,-1,"  раЗИ   сТеп  ",ids) == 1 && ids[0] == 2);
    assert(address_matches(&a,-1,"GPS ул.",ids) == 1 && ids[0] == 4);
    assert(address_matches(&a,-1,"тест-gps",ids) == 1 && ids[0] == 4);
    assert(address_matches(&a,-1,"рази пуш",ids) == 0);
    assert(address_matches(&a,-1,"Ш",ids) == 2 && ids[0] == 3 && ids[1] == 0);
    assert(address_matches(&a,-1,"лиц",ids) == 4);
    assert(ids[0] == 0 && ids[1] == 1 && ids[2] == 3 && ids[3] == 4);
    assert(address_matches(&a,1," ",ids) == HOUSES-1);
    for (unsigned i = 0; i < HOUSES-1; ++i) assert(ids[i] == i+1);
    assert(address_matches(&a,1,"12",ids) == HOUSES-1);
    assert(!memcmp(ids,(uint32_t[]){3,1,2,4,5,6,7},7*sizeof(uint32_t)));
    assert(address_matches(&a,1,"12a",ids) == 1 && ids[0] == 1);
    assert(address_matches(&a,1,"12 а",ids) == 1 && ids[0] == 1);
    assert(address_matches(&a,1,"12корпус 1",ids) == 1 && ids[0] == 2);
    assert(address_matches(&a,1,"12K1",ids) == 1 && ids[0] == 2);
    assert(address_matches(&a,1,"12 c2",ids) == 1 && ids[0] == 4);
    assert(address_matches(&a,1,"12 строение 2",ids) == 1 && ids[0] == 4);
    assert(address_matches(&a,1,"12/3",ids) == 1 && ids[0] == 5);
    assert(address_matches(&a,1,"12-б",ids) == 1 && ids[0] == 6);
    assert(!address_matches(&a,1,"2",ids));
    assert(!address_matches(&a,2,"",ids));
    assert(!address_matches(&a,-2,"",ids));
    assert(!address_matches(&a,STREETS,"",ids));
    assert(!address_matches(&a,-1,"\xd0",ids));
    addresses_close(&a);
    assert(!address_matches(&a,-1,"",ids));
    addresses_close(&a);
}

static void reject(Data *d, size_t bytes)
{
    Addresses a;
    save(d,bytes);
    assert(!addresses_open(&a,&city,fixture));
    assert(!a.streets && !a.city_houses && !a.houses && !a.strings && !a.file);
}

static void latin_search(void)
{
    Street street={.name=0};
    Addresses a={.street_count=1,.streets=&street};
    uint32_t id;
    a.strings="Große Füße à Łódź, Sœur, España";
    assert(address_matches(&a,-1,"GROSSE FUSSE LODZ SOEUR ESPANA",&id)==1);
    a.strings="Avenue des Champs-E\u0301lyse\u0301es";
    assert(address_matches(&a,-1,"CHAMPS ELYSEES",&id)==1);
}

static void malformed(void)
{
    Data d = sample();
    size_t size = d.header.bytes;
    reject(&d,size-1);
    reject(&d,size+1);
    d.header.magic[3] = '2'; reject(&d,size);
    d = sample(); d.header.lon += .1; reject(&d,size);
    d = sample(); d.header.lat += .1; reject(&d,size);
    d = sample(); d.header.m_per_lon += 1; reject(&d,size);
    d = sample(); d.header.houses = UINT32_MAX; reject(&d,size);
    d = sample(); d.header.streets = UINT32_MAX; reject(&d,size);
    d = sample(); d.header.bytes = UINT32_MAX; reject(&d,size);
    d = sample(); d.streets[0].name = 1; reject(&d,size);
    d = sample(); d.streets[0].first = 1; reject(&d,size);
    d = sample(); d.streets[1].first = HOUSES+1; reject(&d,size);
    d = sample(); d.streets[STREETS].first = HOUSES-1; reject(&d,size);
    d = sample(); d.streets[2].x = HALF_W; reject(&d,size);
    d = sample(); d.houses[0].y = -HALF_H-1; reject(&d,size);
    d = sample(); d.houses[3].number = d.header.bytes; reject(&d,size);
    d = sample(); d.strings[size-1] = '1'; reject(&d,size);
    d = sample(); d.strings[size-2] = (char)0xf0; reject(&d,size);
    d = sample(); d.strings[0] = 0; reject(&d,size);
    d = sample(); memcpy(d.strings,"\xed\xa0\x80",3); reject(&d,size);
}

/* Switch between two formats at the same projection. An index from the
   previous map must never be accepted just because its origin matches. */
static void switch_formats(void)
{
    Map region = city;
    region.regional = 1;
    Addresses a;
    /* A legacy ADR2 index keeps original labels but splits accented words. */
    const char labels[] = "park acc s villa y y\0Park Accès Villa Yéyé\0town m nchen\0Town München";
    Header header = {"ADR2",1,1,sizeof(labels),region.lat,region.lon,region.m_per_lon};
    House house = {0,50001,-45001};
    const char number[] = "42";
    uint32_t page_size = sizeof(house)+sizeof(number);
    uint32_t page[] = {50000,45000,1,sizeof(number)};
    uint32_t index[] = {sizeof(page)+page_size,page_size,1,0};
    Street streets[] = {{.name=0,.town=sizeof("park acc s villa y y\0Park Accès Villa Yéyé"),.offset=0},
                        {.offset=index[0]}};
    FILE *f = fopen(fixture,"wb");
    assert(f && fwrite(&header,sizeof(header),1,f)==1);
    assert(fwrite(index,sizeof(index),1,f)==1);
    assert(fwrite(streets,sizeof(streets),1,f)==1);
    assert(fwrite(labels,sizeof(labels),1,f)==1);
    assert(fwrite(page,sizeof(page),1,f)==1);
    assert(fwrite(&house,sizeof(house),1,f)==1);
    assert(fwrite(number,sizeof(number),1,f)==1);
    assert(!fclose(f));
    assert(!addresses_open(&a,&city,fixture));
    assert(addresses_open(&a,&region,fixture));
    uint32_t id = 5;
    assert(address_matches(&a,-1,"TOWN PARK",&id)==1 && id==0);
    assert(!strcmp(address_text(&a,a.streets[0].name),"Park Accès Villa Yéyé"));
    assert(!strcmp(address_text(&a,a.streets[0].town),"Town München"));
    assert(address_matches(&a,-1,"Yeye MUNCHEN",&id)==1 && id==0);
    assert(address_matches(&a,-1,"ACCES München",&id)==1);
    assert(address_matches(&a,-1,"Yéyé",&id)==1);
    assert(!address_matches(&a,-1,"ACCES MADRID",&id));
    assert(!address_matches(&a,0,"42",&id));
    assert(address_load(&a,0));
    assert(a.location.x==50000 && a.location.y==45000);
    assert(address_matches(&a,0,"42",&id)==1 && id==0);
    assert(address_house(&a,id).x==50001 && address_house(&a,id).y==-45001);
    addresses_close(&a);
    assert(!a.regional && !a.file && !a.streets && !a.numbers);

    Data d = sample();
    save(&d,d.header.bytes);
    assert(!addresses_open(&a,&region,fixture));
    assert(addresses_open(&a,&city,fixture));
    assert(address_load(&a,1) && a.loaded_count==HOUSES-1);
    uint32_t ids[HOUSES];
    assert(address_matches(&a,1,"12А",ids)==1 && ids[0]==1);
    assert(!strcmp(a.numbers+address_house(&a,ids[0]).number,"12А"));
    addresses_close(&a);
}

/* Optional integration check on the supplied data. Read the actual GPS1
   origin rather than hardcoding one particular edition of the map. */
static void real_addresses(const char *path, const char *map_path)
{
    Header h;
    FILE *file = fopen(map_path,"rb");
    assert(file && fread(&h,sizeof(h),1,file) == 1 && !memcmp(h.magic,"GPS1",4));
    fclose(file);
    Map map = {.lat=h.lat, .lon=h.lon, .m_per_lon=h.m_per_lon};
    Addresses a;
    assert(addresses_open(&a,&map,path));
    uint32_t capacity = a.street_count > a.house_count ? a.street_count : a.house_count;
    uint32_t *ids = malloc(capacity*sizeof(*ids));
    assert(ids);
    for (uint32_t s = 0; s < a.street_count; ++s) {
        int count = address_matches(&a,-1,a.strings+a.streets[s].name,ids);
        int found = 0;
        for (int i = 0; i < count; ++i) if (ids[i] == s) found = 1;
        assert(found);
        for (uint32_t j = a.streets[s].first; j < a.streets[s+1].first; ++j) {
            count = address_matches(&a,(int)s,a.strings+address_house(&a,j).number,ids);
            found = 0;
            for (int i = 0; i < count; ++i) if (ids[i] == j) found = 1;
            assert(found);
        }
    }
    printf("Verified %u streets and %u houses.\n",a.street_count,a.house_count);
    free(ids);
    addresses_close(&a);
}

int main(int argc, char **argv)
{
    matches();
    latin_search();
    malformed();
    switch_formats();
    if (argc == 3) real_addresses(argv[1],argv[2]);
    puts("Address tests passed.");
    return 0;
}
