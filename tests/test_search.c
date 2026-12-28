#include "search.h"
#include "maneuver.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Enter text using only keys available on the PSP. */
static void enter(Picker *s, const char *input)
{
    while (*input) {
        const char *key = NULL;
        for (int y = 0; y < KEY_ROWS && !key; ++y) {
            for (int x = 0; x < KEY_COLS; ++x) {
                if (search_layout_key(s,x,y)) continue;
                const char *candidate = search_key(s,x,y);
                if (candidate && !strncmp(candidate,input,strlen(candidate))) {
                    while (search_entry(s)->y != y) search_move(s,0,1,0);
                    while (search_entry(s)->x != x) search_move(s,1,0,0);
                    key = candidate;
                    break;
                }
            }
        }
        assert(key);
        input += strlen(key);
        search_type(s,0);
    }
}

static void locate(Picker *s, const char *query, const char *name, const char *number)
{
    search_begin(s);
    enter(s,query);
    int i = 0;
    while (i < s->count && strcmp(search_item(s,i),name)) ++i;
    assert(i < s->count);
    search_move(s,0,0,i);
    search_accept(s);
    assert(s->stage == PICK_HOUSE && !strcmp(search_street(s),name));
    enter(s,number);
    assert(s->count);
    search_accept(s);
    assert(s->stage == PICK_LOCATION);
}

static void switch_layout(Picker *s)
{
    int y=s->stage==PICK_HOUSE ? 4 : 3;
    while (search_entry(s)->y!=y) search_move(s,0,1,0);
    while (search_entry(s)->x!=0) search_move(s,1,0,0);
    search_move(s,-1,0,0);
    assert(search_entry(s)->x==7 && search_layout_key(s,7,y));
    assert(!strcmp(search_key(s,7,y),s->latin ? "АБВ" : "ABC"));
    Entry before=*search_entry(s);
    int was=s->latin, count=s->count;
    search_type(s,0);
    assert(s->latin!=was && s->count==count);
    assert(!strcmp(before.text,search_entry(s)->text));
    assert(before.selected==search_entry(s)->selected);
}

static void latin_keyboard(void)
{
    char names[]="Allée des Érables\0Мост GPS";
    char numbers[]="10D";
    Street streets[]={{.name=0,.first=0},{.name=sizeof("Allée des Érables"),.first=1},{.first=1}};
    CityHouse house={0,42,12};
    uint32_t ids[2];
    Picker s={.ids=ids,.book={.current=-1,.street_count=2,.streets=streets,.strings=names,
                               .numbers=numbers,.city_houses=&house}};
    lang_set("en");
    search_begin(&s);
    assert(s.latin);
    switch_layout(&s);
    search_move(&s,0,0,1);
    switch_layout(&s);
    assert(s.latin);
    enter(&s,"ALLEE ERABLES");
    assert(s.count==1 && !strcmp(search_item(&s,0),"Allée des Érables"));
    search_accept(&s);
    assert(s.stage==PICK_HOUSE && !strcmp(search_key(&s,0,0),"1"));
    enter(&s,"10");
    switch_layout(&s);
    switch_layout(&s);
    enter(&s,"D");
    assert(s.count==1);
    search_accept(&s);
    assert(s.stage==PICK_LOCATION && !strcmp(s.label,"Allée des Érables, 10D"));
    search_begin(&s);
    assert(s.latin);
    enter(&s,"GPS ");
    switch_layout(&s);
    enter(&s,"МОСТ");
    assert(s.count==1 && !strcmp(search_item(&s,0),"Most GPS"));
    lang_set("ru");
    search_language(&s);
    assert(!s.latin && s.count==1 && !strcmp(search_item(&s,0),"Мост GPS"));
    address_aliases(&s.book,NULL,NULL);
}

static void house_variants(int regional, int english)
{
    /* Two different offsets carry the same spelling. In ADR1 the adjacent
       streets also have matching numbers and must stay outside the group. */
    char numbers[]="12А\0" "12А\0" "12А1";
    enum { SECOND=sizeof("12А"), UNIQUE=2*SECOND };
    char city_names[]="А\0улица Новая\0Я";
    Street city[]={{.first=0},{.name=sizeof("А"),.first=1},
                   {.name=sizeof("А\0улица Новая"),.first=4},{.first=5}};
    CityHouse buildings[]={{0,1,2},{0,10,20},{SECOND,31,42},{UNIQUE,52,63},{UNIQUE,70,80}};
    char region_names[]="novaya\0улица Новая\0kazan\0Казань";
    Street region[]={{.name=0,.town=sizeof("novaya\0улица Новая")},{.offset=0}};
    House page[]={{0,10,20},{SECOND,31,42},{UNIQUE,52,63}};
    uint32_t ids[4];
    Picker s={.ids=ids,.book={.numbers=numbers,.current=regional ? 0 : -1,
        .regional=regional,.loaded_count=regional ? 3 : 0,.street_count=regional ? 1 : 3,
        .streets=regional ? region : city,.strings=regional ? region_names : city_names,
        .houses=page,.city_houses=buildings}};
    lang_set(english ? "en" : "ru");
    search_begin(&s);
    if (!regional) search_move(&s,0,0,1);
    search_accept(&s);
    assert(s.stage==PICK_HOUSE && s.count==4);
    assert(!strcmp(search_item(&s,0),english ? "Entire street" : "Вся улица"));
    assert(!strcmp(search_item(&s,1),"12А[1/2]"));
    assert(!strcmp(search_item(&s,2),"12А[2/2]"));
    assert(!strcmp(search_item(&s,3),"12А1"));
    enter(&s,english ? "12A" : "12А");
    assert(s.count==3 && !strcmp(search_item(&s,0),"12А[1/2]"));
    search_accept(&s);
    assert(s.stage==PICK_LOCATION && s.location.x==10 && s.location.y==20);
    assert(!strcmp(s.label,regional ? "улица Новая, 12А[1/2], Казань" : "улица Новая, 12А[1/2]"));
    char saved[ADDRESS_SIZE];
    strcpy(saved,s.label);
    search_back(&s);
    search_move(&s,0,0,1);
    search_accept(&s);
    assert(s.stage==PICK_LOCATION && s.location.x==31 && s.location.y==42);
    assert(!strcmp(s.label,regional ? "улица Новая, 12А[2/2], Казань" : "улица Новая, 12А[2/2]"));
    assert(strstr(search_label(&s,s.label),", 12А[2/2]"));
    assert(strstr(search_label(&s,saved),", 12А[1/2]"));
    search_back(&s);
    assert(s.stage==PICK_HOUSE && search_entry(&s)->selected==1);
    enter(&s,"1"); /* No match on the digits of the display-only marker. */
    assert(s.count==1 && !strcmp(search_item(&s,0),"12А1"));
    search_accept(&s);
    assert(s.location.x==52 && s.location.y==63);
    assert(!strcmp(s.label,regional ? "улица Новая, 12А1, Казань" : "улица Новая, 12А1"));
    address_aliases(&s.book,NULL,NULL);
    lang_set("ru");
}

static void test_search(Map *m)
{
    Picker s;
    search_init(&s,m,"src/psp/include/map.h");
    search_begin(&s);
    assert(s.stage == PICK_MISSING);
    search_back(&s);
    assert(s.stage == PICK_OFF);
    search_free(&s);

    search_init(&s,m,"tests/fixtures/maps/tolyatti/addresses.bin");
    search_begin(&s);
    assert(!s.latin);
    assert(s.stage == PICK_STREET && s.count == (int)s.book.street_count);
    search_move(&s,0,0,-1);
    assert(search_entry(&s)->selected == s.count-1);
    search_move(&s,0,0,1);
    assert(!search_entry(&s)->selected);
    enter(&s,"ФРУЪ");
    assert(!s.count);
    search_accept(&s);
    assert(s.stage == PICK_STREET);
    search_type(&s,1);
    assert(!strcmp(search_entry(&s)->text,"ФРУ") && s.count == 1);
    search_accept(&s);
    assert(s.stage == PICK_HOUSE && !strcmp(search_item(&s,0),"Вся улица"));
    search_accept(&s);
    assert(s.stage == PICK_LOCATION && !strcmp(s.label,"улица Фрунзе"));
    search_back(&s);
    enter(&s,"12");
    search_accept(&s);
    assert(!strcmp(s.label,"улица Фрунзе, 12"));
    Point home = s.location;
    search_back(&s);
    assert(s.stage == PICK_HOUSE && !strcmp(search_entry(&s)->text,"12"));
    search_back(&s);
    assert(s.stage == PICK_STREET && !strcmp(search_entry(&s)->text,"ФРУ"));

    Nav n;
    nav_init(&n,m);
    nav_address(&n,home,s.label,1);
    assert(!strcmp(n.destination,"улица Фрунзе, 12"));
    assert(n.result == ROUTED && n.to.x == home.x && n.to.y == home.y);
    for (int mode = 0; mode < 3; mode++) {
        assert(n.route.count > 1 && maneuver_next(&n).metres > 0);
        printf("Frunze 12, mode %u: %u dm\n",n.mode,n.route.dm);
        nav_mode(&n);
    }

    locate(&s,"КОММУН","Коммунальная улица","40/4А");
    assert(!strcmp(s.label,"Коммунальная улица, 40/4А"));
    nav_address(&n,s.location,s.label,0);
    assert(n.address_start && n.result == ROUTED);
    assert(!strcmp(n.destination,"улица Фрунзе, 12"));
    locate(&s,"ЛЕНИНА","улица Ленина","44К3");
    assert(!strcmp(s.label,"улица Ленина, 44 к3"));
    nav_address(&n,s.location,s.label,1);
    assert(n.result == ROUTED);
    nav_set(&n,1);
    assert(!n.destination[0]);
    route_free(&n.route);

    /* A disconnected driveway must work for the cursor as well as an address. */
    nav_init(&n,m);
    locate(&s,"ПУГАЧЕВ","2-й Пугачёвский проезд","54");
    int nearest = map_nearest(m,s.location,CAR,1,SNAP_METRES);
    nav_address(&n,s.location,s.label,1);
    assert(n.result == ROUTED && n.end != nearest);
    Point last = nav_node(&n,n.end);
    int dx = last.x-s.location.x, dy = last.y-s.location.y;
    assert(dx*dx+dy*dy <= SNAP_METRES*SNAP_METRES);
    int alternative = n.end;
    n.center = s.location;
    nav_set(&n,1);
    assert(n.result == ROUTED && n.end == alternative && n.end_gap && !*n.destination);
    assert(n.to.x == s.location.x && n.to.y == s.location.y);
    locate(&s,"БОРКОВ","Борковская улица","14");
    nav_address(&n,s.location,s.label,1);
    for (unsigned mode = CAR; mode <= BIKE; mode <<= 1) {
        assert(n.mode == mode && n.result == ROUTED && n.route.count > 1);
        assert(n.end_gap == 243 && !n.start_gap);
        assert(n.to.x == s.location.x && n.to.y == s.location.y);
        assert(!strcmp(n.destination,s.label));
        nav_play(&n);
        nav_advance(&n,n.route.dm/550.0f+1);
        assert(n.arrived && !n.playing && n.notice == NOTICE_NONE);
        nav_mode(&n);
    }
    /* Nearest road is within 200 m but cut off, reachable one is farther. */
    locate(&s,"СЕВЕРН","Северная улица","111");
    nav_address(&n,s.location,s.label,1);
    assert(n.result == ROUTED && n.end_gap == 239 && !n.start_gap);
    /* Same point is outside the car network but reachable on foot. */
    nav_address(&n,(Point){3526,4082},"Кунеевская улица",1);
    assert(n.result == NO_ROAD && !n.route.count && !n.end_gap);
    nav_mode(&n);
    assert(n.result == ROUTED && n.end_gap == 250);
    route_free(&n.route);

    search_begin(&s);
    int i = 0;
    while (i < s.count && s.book.streets[i].first != s.book.streets[i+1].first) ++i;
    assert(i < s.count);
    search_move(&s,0,0,i);
    search_accept(&s);
    assert(s.stage == PICK_LOCATION);
    search_back(&s);
    assert(s.stage == PICK_STREET && search_entry(&s)->selected == i);
    search_free(&s);
}

int main(void)
{
    latin_keyboard();
    for (int english=0; english<2; ++english) {
        house_variants(0,english);
        house_variants(2,english);
    }
    Map m;
    assert(map_open(&m,"tests/fixtures/maps/tolyatti/map.bin"));
    test_search(&m);
    map_close(&m);
    puts("Search and routing tests passed.");
    return 0;
}
