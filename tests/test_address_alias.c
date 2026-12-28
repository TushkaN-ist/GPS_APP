#include "address.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int calls;

static void translate(const char *path, const char *original, char *out, size_t cap)
{
    ++calls;
    const char *text = original;
    if (!strcmp(original,"улица Фрунзе"))
        text = !strcmp(path,"fr") ? "Rue Frunzé" : "Frunze Street";
    else if (!strcmp(original,"Москва")) text = "Moscow";
    else if (!strcmp(original,"Тольятти")) text = "Tolyatti";
    else if (!strcmp(original,"Spark")) text = "Park Avenue";
    else if (!strcmp(original,"Road")) text = "Sparky";
    else if (!strcmp(original,"München")) text = "Мюнхен";
    else if (!strcmp(original,"No alias")) text = "";
    else if (!strcmp(original,"Bad UTF8")) text = "\xd0";
    assert(snprintf(out,cap,"%s",text) < (int)cap);
}

static void check_refinement(const Addresses *a, const char *const *steps)
{
    uint32_t ids[16], full[16];
    assert(a->street_count <= 16);
    int count = address_matches(a,-1,"",ids);
    for (int i = 0; steps[i]; ++i) {
        int expected = address_matches(a,-1,steps[i],full);
        count = address_refine(a,steps[i],ids,count);
        assert(count==expected && !memcmp(ids,full,count*sizeof(*ids)));
    }
}

/* ADR2 keys use one byte per Russian letter. Multiple references share
   each dictionary entry, and short labels share cache buckets. */
static void region(void)
{
    static const char labels[] =
        "road\0Road\0"
        "spark\0Spark\0"
        "park\0Park\0"
        "\xf3\xeb\xe8\xf6\xe0 \xf4\xf0\xf3\xed\xe7\xe5\0улица Фрунзе\0"
        "\xec\xee\xf1\xea\xe2\xe0\0Москва\0"
        "\xf2\xee\xeb\xfc\xff\xf2\xf2\xe8\0Тольятти\0"
        "m nchen\0München\0"
        "no alias\0No alias\0"
        "bad utf8\0Bad UTF8";
    enum { ROAD, SPARK, PARK, FRUNZE, MOSCOW, TOLYATTI, MUNICH, NONE, BAD, LABELS };
    uint32_t refs[LABELS], p = 0;
    for (int i = 0; i < LABELS; ++i) {
        refs[i] = p;
        p += strlen(labels+p)+1;
        p += strlen(labels+p)+1;
    }
    assert(p == sizeof(labels));
    refs[MUNICH] |= UINT32_C(1)<<31; /* Legacy accent folding flag. */
    const Street rows[] = {
        {.name=refs[ROAD], .town=refs[MOSCOW]},
        {.name=refs[SPARK], .town=refs[MOSCOW]},
        {.name=refs[PARK], .town=refs[MUNICH]},
        {.name=refs[FRUNZE], .town=refs[MOSCOW]},
        {.name=refs[FRUNZE], .town=refs[TOLYATTI]},
        {.name=refs[NONE], .town=refs[PARK]},
        {.name=refs[BAD], .town=refs[MUNICH]},
    };
    enum { COUNT = sizeof(rows)/sizeof(rows[0]) };
    Addresses a = {.regional=2,.street_count=COUNT};
    a.streets = malloc(sizeof(rows));
    a.strings = malloc(sizeof(labels));
    assert(a.streets && a.strings);
    memcpy(a.streets,rows,sizeof(rows));
    memcpy(a.strings,labels,sizeof(labels));
    uint32_t ids[COUNT];
    const char *steps[] = {"p","pa","par","park","park ","park m","park mu",
                           "park mun","park munch","park munchen","park munchen 1",
                           "park munchen 12",NULL};
    check_refinement(&a,steps);
    assert(!address_matches(&a,-1,"Frunze",ids));
    assert(address_matches(&a,-1,"ФРУНЗЕ Москва",ids)==1 && ids[0]==3);

    calls = 0;
    char path[] = "en";
    address_aliases(&a,translate,path);
    assert(calls==LABELS);
    assert(address_matches(&a,-1,"",ids)==COUNT);
    assert(address_matches(&a,-1,"FRUNZE",ids)==2 && ids[0]==3 && ids[1]==4);
    assert(address_matches(&a,-1,"Москва fru",ids)==1 && ids[0]==3);
    assert(address_matches(&a,-1,"TOLYATTI ФРУ",ids)==1 && ids[0]==4);
    assert(address_matches(&a,-1,"street улица MOSC",ids)==1 && ids[0]==3);
    assert(address_matches(&a,-1,"фрунзе MOSCOW frunze",ids)==1 && ids[0]==3);
    assert(address_matches(&a,-1,"munchen парк",ids)==0);
    assert(address_matches(&a,-1,"MUNCHEN park",ids)==1 && ids[0]==2);
    assert(address_matches(&a,-1,"Мюнхен park",ids)==1 && ids[0]==2);
    assert(address_matches(&a,-1,"BAD UTF8",ids)==1 && ids[0]==6);
    /* Both street prefixes precede a substring and a town-only match.
       Spark matches both spellings and must still appear exactly once. */
    assert(address_matches(&a,-1,"park",ids)==4);
    assert(!memcmp(ids,(uint32_t[]){1,2,0,5},4*sizeof(*ids)));
    check_refinement(&a,steps);
    check_refinement(&a,(const char *[]){
        "Ф","ФР","ФРУ","ФРУ ","ФРУ M","ФРУ MO","ФРУ MOS","ФРУ MOSCOW",NULL
    });
    assert(calls==LABELS);

    /* Simulate a cache cut short by an allocation failure. */
    strcpy(path,"fr");
    a.alias_blocks = 1;
    assert(address_matches(&a,-1,"Street Москва",ids)==1 && ids[0]==3);
    assert(address_matches(&a,-1,"park",ids)==4);
    assert(!memcmp(ids,(uint32_t[]){1,2,0,5},4*sizeof(*ids)));
    check_refinement(&a,steps);
    assert(calls>LABELS);

    address_aliases(&a,translate,path);
    assert(!address_matches(&a,-1,"Street",ids));
    assert(address_matches(&a,-1,"Rue FRUNZE",ids)==2);
    address_aliases(&a,NULL,NULL);
    assert(!a.alias_keys && !a.alias_index && !a.alias_ranks && !a.translate);
    assert(!address_matches(&a,-1,"Rue",ids));
    assert(address_matches(&a,-1,"Фрунзе",ids)==2);
    assert(address_matches(&a,-1,"park",ids)==3);
    assert(!memcmp(ids,(uint32_t[]){2,1,5},3*sizeof(*ids)));

    address_aliases(&a,translate,"en");
    addresses_close(&a);
    assert(!a.alias_keys && !a.alias_index && !a.alias_ranks && !a.translate);
}

static void city(void)
{
    char labels[] = "улица Фрунзе\0" "12А\0" "12";
    Street rows[] = {{.name=0,.first=0},{.first=2}};
    CityHouse houses[] = {{.number=sizeof("улица Фрунзе")}, {.number=sizeof("улица Фрунзе\0" "12А")}};
    Addresses a = {.street_count=1,.house_count=2,.streets=rows,.strings=labels,
                   .city_houses=houses,.numbers=labels};
    uint32_t ids[2];
    calls = 0;
    address_aliases(&a,translate,"en");
    check_refinement(&a,(const char *[]){"f","fr","fru","frun","frunz","frunze",NULL});
    assert(address_matches(&a,-1,"Фрунзе",ids)==1 && ids[0]==0);
    assert(address_matches(&a,-1,"frunze ул",ids)==1 && ids[0]==0);
    assert(address_matches(&a,-1,"STREET",ids)==1 && ids[0]==0);
    assert(address_matches(&a,0,"12A",ids)==1 && ids[0]==0);
    assert(address_matches(&a,0,"12",ids)==2 && ids[0]==1 && ids[1]==0);
    assert(!address_matches(&a,0,"Street",ids));
    assert(calls==1);
    address_aliases(&a,NULL,NULL);
}

int main(void)
{
    region();
    city();
    puts("Address alias tests passed.");
    return 0;
}
