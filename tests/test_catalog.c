/* Run from tests/fixtures. The same code handles drop-in maps and legacy folders. */
#include "catalog.h"
#include "map_menu.h"
#include "nav.h"
#include "search.h"
#include "view.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check(const MapEntry *entry, int region)
{
    Map m;
    assert(!entry->problem && entry->regional==region);
    assert(map_probe(&m,entry->path));
    assert(!m.nodes && !m.file && !m.tiles && !m.roads);
    assert(map_preview(&m,entry->path));
    assert(m.regional==region && !m.nodes && !m.roads);
    static uint32_t frame[STRIDE*HEIGHT];
    MapView v=view_north_up(m.demo[0],3);
    assert(view_draw(&v,&m,frame));
    unsigned preview=m.generation;
    map_close(&m);

    assert(map_open(&m,entry->path) && m.generation!=preview);
    assert(map_max_zoom(&m)==(region==2 ? WIDE_MAX_ZOOM : region ? REGION_MAX_ZOOM : MAX_ZOOM));
    assert(m.regional==region);
    Point p;
    assert(map_project(&m,m.lat,m.lon+20000/m.m_per_lon,&p)==!!region);
    char path[MAP_PATH];
    assert(map_path(&m,"addresses.bin",path));
    Picker s;
    search_init(&s,&m,path);
    if (entry->houses) {
        assert(s.ids && s.book.house_count==entry->houses);
        assert(s.book.regional==m.regional);
        search_begin(&s);
        assert(s.count>0);
        search_accept(&s);
        assert(s.stage==PICK_HOUSE || s.stage==PICK_LOCATION);
    } else assert(!s.ids);
    Nav n;
    nav_init(&n,&m);
    printf("%s: %u houses",entry->path,entry->houses);
    for (int i=0;i<3;i++) {
        assert(n.result==ROUTED && n.route.count>1);
        assert((n.route.points!=NULL)==!!region);
        MapView view=view_north_up(n.center,n.level);
        assert(view_draw(&view,&m,frame));
        printf(", mode %d %.1f m",n.mode,n.route.dm/10.);
        if (i<2) nav_mode(&n);
    }
    puts("");
    route_free(&n.route);
    search_free(&s);
    map_close(&m);
    assert(!m.file && !m.roads && !m.nodes && !m.tiles);
}

static int locate(const Catalog *c, const char *path)
{
    for (int i=0;i<c->count;i++)
        if (!strcmp(c->entries[i].path,path)) return i;
    return -1;
}

static void large_catalog(Catalog *c)
{
    assert(c->count==94 && MAP_MENU_ROWS==4);
    assert(!strcmp(c->entries[0].title,"A"));
    assert(!strcmp(c->entries[1].title,"B"));
    assert(strlen(c->entries[2].title)==95);
    for (int i=0;i<92;i++) assert(!c->entries[i].problem);
    assert(c->entries[92].problem && c->entries[93].problem);
    catalog_move(c,-1);
    assert(c->selected==93);
    catalog_move(c,2);
    assert(c->selected==1);
    map_menu_page(c,-1);
    assert(c->selected==93);
    map_menu_page(c,1);
    assert(c->selected==1);
    catalog_move(c,2);
    for (int i=7;i<92;i+=4) {
        map_menu_page(c,1);
        assert(c->selected==i);
    }
    map_menu_page(c,1);
    assert(c->selected==93); /* No third or fourth entry on the last page. */

    char active[MAP_PATH];
    strcpy(active,c->entries[91].path);
    catalog_scan(c,active);
    assert(c->active==91 && c->selected==91);
    static uint32_t frame[STRIDE*HEIGHT];
    for (int i=0;i<c->count;++i) {
        assert(c->selected==(91+i)%c->count && c->active==91);
        map_menu_draw(c,1,1,1,NULL,frame);
        catalog_move(c,1);
    }
    MapEntry *entry=&c->entries[c->selected];
    /* A pending preview must not open the atlas or poison the selected
       entry. Confirm that selection still works before and after release. */
    strcpy(entry->path,"missing.bin");
    map_menu_draw(c,1,1,1,NULL,frame);
    assert(!entry->problem);
    map_menu_draw(c,1,1,0,NULL,frame);
    assert(!entry->problem);
    strcpy(entry->path,active);
    strcpy(entry->title,"Архангельская обл. север");
    map_menu_draw(c,1,1,0,NULL,frame);
    assert(!entry->problem);
    lang_set("en");
    map_menu_draw(c,1,1,0,NULL,frame);
    assert(!entry->problem);
    lang_set("ru");
}

int main(int argc, char **argv)
{
    Catalog c={0};
    catalog_scan(&c,NULL);
    assert(c.selected==0 && c.active==-1 && !c.incomplete);
    if (argc>1 && !strcmp(argv[1],"--empty")) {
        assert(c.count==0);
        catalog_move(&c,-1);
        assert(c.selected==0);
    } else if (argc>1 && !strcmp(argv[1],"--fixtures")) {
        large_catalog(&c);
        assert(!c.entries[0].houses);
        check(c.entries,0);
        Map m;
        assert(!map_open(&m,"maps/partial/map.bin"));
        assert(!m.file && !m.roads && !m.tiles);
    } else if (argc>1) {
        int i=locate(&c,argv[1]);
        assert(i>=0);
        check(&c.entries[i],c.entries[i].regional);
    } else {
        const char *city="maps/tolyatti/map.bin", *region="maps/moscow/map.bin";
        assert(c.count>=2);
        for (int i=0;i<6;i++) {
            catalog_scan(&c,i%2?region:city);
            assert(c.active==c.selected && c.active>=0);
            check(&c.entries[c.active],i%2);
        }
    }
    catalog_free(&c);
    assert(!c.entries && !c.count);
    puts("Map selection passed.");
}
