#include "saved.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define FILE_NAME "build/tests/test_saved_picker.bin"

static void clean(void)
{
    remove(FILE_NAME);
    remove(FILE_NAME ".bak");
    remove(FILE_NAME ".tmp");
}

int main(void)
{
    clean();
    Map city;
    assert(map_open(&city,"tests/fixtures/maps/tolyatti/map.bin"));
    Picker s;
    search_init(&s,&city,"tests/fixtures/maps/tolyatti/addresses.bin");
    saved_init(FILE_NAME);
    saved_begin(&s);
    assert(s.stage==PICK_STREET);
    saved_action(&s,&city,SAVED_LIST);
    assert(s.stage==PICK_PLACES && !s.places->recent_count);
    saved_action(&s,&city,SAVED_KEYBOARD);
    search_accept(&s);
    if (s.stage==PICK_HOUSE) search_accept(&s);
    assert(s.stage==PICK_LOCATION);
    Point pin=s.location;
    saved_result(&s,&city);
    assert(s.places->recent_count==1 && !s.starred);
    saved_action(&s,&city,SAVED_MARK);
    assert(s.starred && s.places->favorite_count==1);
    saved_action(&s,&city,SAVED_BACK);
    assert(s.stage==PICK_STREET || s.stage==PICK_HOUSE);
    search_free(&s);

    /* A map switch frees the address index. Re-project the persisted
       coordinates in a different grid, even without an address book. */
    saved_init(FILE_NAME);
    saved_begin(&s);
    assert(s.stage==PICK_PLACES && !s.favorites);
    Map atlas={.lat=city.lat+1,.lon=city.lon,.m_per_lon=city.m_per_lon,.regional=2};
    saved_action(&s,&atlas,SAVED_TAB);
    saved_action(&s,&atlas,SAVED_OPEN);
    assert(s.from_places && s.starred && s.stage==PICK_LOCATION);
    assert(s.location.x==pin.x && s.location.y==pin.y+111320);
    assert(s.places->recent_count==1);
    saved_action(&s,&atlas,SAVED_BACK);
    assert(s.stage==PICK_PLACES && s.favorites);
    Map remote={.lat=-45,.lon=-30,.m_per_lon=88000};
    saved_action(&s,&remote,SAVED_OPEN);
    assert(s.stage==PICK_PLACES && s.place_message);
    saved_action(&s,&city,SAVED_TAB);
    saved_action(&s,&city,SAVED_DELETE);
    saved_action(&s,&city,SAVED_BACK);
    assert(!s.place_dialog && s.places->recent_count==1);
    saved_action(&s,&city,SAVED_DELETE);
    saved_action(&s,&city,SAVED_MARK);
    assert(s.place_dialog==2);
    saved_action(&s,&city,SAVED_OPEN);
    assert(!s.places->recent_count && s.places->favorite_count==1);
    assert(!remove(FILE_NAME)); /* Force recovery after history deletion. */
    saved_init(FILE_NAME);
    saved_begin(&s);
    assert(s.favorites && !s.places->recent_count);
    saved_action(&s,&city,SAVED_OPEN);
    assert(s.location.x==pin.x && s.location.y==pin.y && s.places->recent_count==1);
    saved_action(&s,&city,SAVED_MARK);
    saved_action(&s,&city,SAVED_BACK);
    assert(s.stage==PICK_PLACES && !s.places->favorite_count && !s.place_row[1]);
    saved_action(&s,&city,SAVED_TAB);
    saved_action(&s,&city,SAVED_DELETE);
    saved_action(&s,&city,SAVED_OPEN);
    assert(!s.places->recent_count);
    map_close(&city);
    clean();
    puts("Saved address picker tests passed.");
    return 0;
}
