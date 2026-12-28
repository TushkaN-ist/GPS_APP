#include "search.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void enter(Picker *s, const char *input)
{
    while (*input) {
        const char *key = NULL;
        for (int y=0; y<KEY_ROWS && !key; ++y) {
            for (int x=0; x<KEY_COLS; ++x) {
                if (search_layout_key(s,x,y)) continue;
                const char *test = search_key(s,x,y);
                if (test && !strncmp(test,input,strlen(test))) {
                    key = test;
                    while (search_entry(s)->y != y) search_move(s,0,1,0);
                    while (search_entry(s)->x != x) search_move(s,1,0,0);
                    break;
                }
            }
        }
        assert(key);
        input += strlen(key);
        search_type(s,0);
    }
}

static Point locate(Picker *s, const char *query, const char *name, const char *town)
{
    search_begin(s);
    enter(s,query);
    int i=0;
    while (i<s->count && (strcmp(search_name(s,i),name) || strcmp(search_town(s,i),town))) ++i;
    assert(i<s->count);
    search_move(s,0,0,i);
    search_accept(s);
    assert(s->stage == PICK_HOUSE && !strcmp(search_item(s,0),"Вся улица"));
    enter(s,"1");
    assert(s->count && !strcmp(s->book.numbers+address_house(&s->book,s->ids[0]).number,"1"));
    search_accept(s);
    assert(s->stage == PICK_LOCATION && strstr(s->label,town));
    printf("%s at %d, %d (result %d)\n",s->label,s->location.x,s->location.y,i+1);
    search_back(s);
    assert(s->stage == PICK_HOUSE && !strcmp(search_entry(s)->text,"1"));
    search_back(s);
    assert(s->stage == PICK_STREET && search_entry(s)->selected == i);
    return s->location;
}

/* The old fixture collapses different buildings under the same number.
   Enable this check only for an ADR2 rebuilt from the Moscow PBF pair. */
static int check_conflicts(Picker *s)
{
    static const struct {
        const char *street, *town, *number;
        int count;
        Point points[3];
    } cases[] = {
        {"Борзые","Борзые","9",2,{{-34345,-20186},{-34554,-19362}}},
        {"Борзые","Борзые","15",2,{{-34660,-19779},{-34680,-19380}}},
        {"Борзые","Борзые","17",2,{{-34660,-19724},{-34758,-19355}}},
        {"Борзые","Борзые","16",3,{{-34659,-19752},{-34498,-20122},{-34706,-19375}}},
        {"Борзые","Борзые","18",3,{{-34663,-19691},{-34466,-20309},{-34736,-19334}}},
        {"Борзые","Борзые","22",3,{{-34753,-19416},{-34299,-20868},{-34333,-20262}}},
        {"Южная улица","Чехов-8","6",2,{{-22416,53146},{-22386,53149}}}
    };
    Addresses *a = &s->book;
    int ok = 1;
    for (size_t t=0; t<sizeof(cases)/sizeof(cases[0]); ++t) {
        int count = address_matches(a,-1,cases[t].street,s->ids);
        int street = -1;
        for (int i=0; i<count; ++i) {
            const Street *row = &a->streets[s->ids[i]];
            if (strcmp(address_text(a,row->name),cases[t].street) ||
                strcmp(address_text(a,row->town),cases[t].town)) continue;
            if (street != -1) return 0;
            street = (int)s->ids[i];
        }
        if (street < 0) return 0;
        search_begin(s);
        int selected = 0;
        while (selected<s->count && (int)s->ids[selected]!=street) ++selected;
        assert(selected<s->count);
        search_move(s,0,0,selected);
        search_accept(s);
        assert(s->stage==PICK_HOUSE);
        enter(s,cases[t].number);
        count = s->count;
        int exact = 0, seen = 0;
        for (int i=0; i<count; ++i) {
            House house = address_house(a,s->ids[i]);
            /* A prefix search for 9 can also include 90 and 9A. */
            if (strcmp(a->numbers+house.number,cases[t].number)) continue;
            ++exact;
            char label[32];
            snprintf(label,sizeof(label),"%s[%d/%d]",cases[t].number,exact,cases[t].count);
            assert(!strcmp(search_item(s,i),label));
            search_move(s,0,0,i-search_entry(s)->selected);
            search_accept(s);
            assert(s->stage==PICK_LOCATION && strstr(s->label,label));
            assert(s->location.x==house.x && s->location.y==house.y);
            search_back(s);
            for (int j=0; j<cases[t].count; ++j) {
                Point p = cases[t].points[j];
                if (house.x == p.x && house.y == p.y) seen |= 1 << j;
            }
        }
        int match = exact == cases[t].count && seen == (1 << cases[t].count)-1;
        printf("%s, %s, %s: %d/%d exact results, coordinates %s\n",
               cases[t].town,cases[t].street,cases[t].number,exact,cases[t].count,match?"OK":"FAILED");
        ok &= match;
    }
    return ok;
}

int main(int argc, char **argv)
{
    if (argc > 3 || (argc == 3 && strcmp(argv[2],"--conflicts"))) {
        fprintf(stderr,"Usage: %s [addresses.bin [--conflicts]]\n",argv[0]);
        return 2;
    }
    Map m = {.regional=1,.lat=55.65,.lon=37.6,.m_per_lon=111320*cos(55.65*3.141592653589793/180.0)};
    const char *path = argc>1 ? argv[1] : "tests/fixtures/maps/moscow/addresses.bin";
    Picker s;
    search_init(&s,&m,path);
    assert(s.ids);
    Addresses *a = &s.book;
    assert(a->regional && a->file && a->houses && !a->city_houses);
    uint32_t count=0;
    for (uint32_t i=0; i<a->street_count; ++i) {
        assert(address_load(a,i));
        count += a->loaded_count;
    }
    assert(count==a->house_count);
    assert(!address_load(a,a->street_count));
    printf("Verified %u streets and %u houses\n",a->street_count,count);
    if (argc == 3 && !check_conflicts(&s)) {
        search_free(&s);
        return 1;
    }
    Point city = locate(&s,"АР","улица Арбат","Москва");
    Point north = locate(&s,"ХИМ МИР","проспект Мира","Химки");
    Point south = locate(&s,"КОЛОМ КР","улица Красина","Коломна");
    assert(city.y<0 && north.y<city.y && south.y>32767 && south.x>32767);
    search_free(&s);
    m.regional = 0;
    assert(!addresses_open(a,&m,path));
    assert(!a->file && !a->streets && !a->houses);
    m.regional = 1;
    m.lon = 49.41;
    assert(!addresses_open(a,&m,path));
    puts("Regional address search passed.");
}
