#include "catalog.h"
#include "nav.h"
#include "search.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Sort a copy: numbering may be ambiguous and equal entries need not be adjacent. */
typedef struct { int x,y; const char *number; } Address;

static int compare_address(const void *p, const void *q)
{
    const Address *a=p, *b=q;
    int number=strcmp(a->number,b->number);
    if (number) return number;
    if (a->x!=b->x) return a->x<b->x ? -1 : 1;
    if (a->y!=b->y) return a->y<b->y ? -1 : 1;
    return 0;
}

static int check_addresses(const Map *m, uint32_t expected)
{
    char path[MAP_PATH];
    Picker picker;
    if (!map_path(m,"addresses.bin",path)) return 0;
    search_init(&picker,m,path);
    Addresses *a=&picker.book;
    Address *rows=malloc(a->max_houses*sizeof(*rows));
    if (!picker.ids || !rows || !expected) {
        printf(" ADR2=invalid houses=%u",expected);
        free(rows);
        search_free(&picker);
        return 0;
    }

    unsigned pages=0, houses=0, duplicates=0, alternatives=0, groups=0;
    for (uint32_t i=0;i<a->street_count;++i) {
        if (!address_load(a,i)) {
            if (pages==i) printf(" first_invalid_page=%u",i);
            continue;
        }
        ++pages;
        houses+=a->loaded_count;
        if (a->loaded_count<2) continue;
        for (uint32_t j=0;j<a->loaded_count;++j) {
            House h=address_house(a,j);
            rows[j]=(Address){h.x,h.y,a->numbers+h.number};
        }
        qsort(rows,a->loaded_count,sizeof(*rows),compare_address);
        for (uint32_t j=1;j<a->loaded_count;++j) {
            if (strcmp(rows[j-1].number,rows[j].number)) continue;
            if (compare_address(rows+j-1,rows+j)) {
                /* Count additional positions separately from true repeats.
                   This is a property of the installed map, not a historical diff. */
                ++alternatives;
                if (j==1 || strcmp(rows[j-2].number,rows[j].number)) ++groups;
                continue;
            }
            if (!duplicates)
                printf(" duplicate=(%s, %s, %s @ %d,%d)",address_text(a,a->streets[i].town),
                       address_text(a,a->streets[i].name),rows[j].number,rows[j].x,rows[j].y);
            ++duplicates;
        }
    }
    printf(" pages=%u/%u houses=%u/%u duplicates=%u",pages,a->street_count,houses,expected,duplicates);
    printf(" ambiguous=%u alternatives=%u",groups,alternatives);
    int ok=pages==a->street_count && houses==a->house_count && houses==expected && !duplicates;
    free(rows);
    search_free(&picker);
    return ok;
}

static int check_tiles(Map *m)
{
    static uint8_t pixels[TILE_SIZE*TILE_SIZE];
    int loaded=0, detailed=0, levels=map_max_zoom(m)+1;
    for (int i=0;i<2;++i) {
        for (int z=0;z<levels;++z) {
            int x=(m->demo[i].x+map_half_w(m))/(TILE_SIZE<<z);
            int y=(m->demo[i].y+map_half_h(m))/(TILE_SIZE<<z);
            if (!map_tile(m,z,x,y,pixels)) {
                printf(" bad_tile=%d/%d/%d",z,x,y);
                continue;
            }
            ++loaded;
            if (memcmp(pixels,pixels+1,sizeof(pixels)-1)) ++detailed;
        }
    }
    printf(" tiles=%d/%d detailed=%d",loaded,2*levels,detailed);
    return loaded==2*levels && detailed>0;
}

static int check_routes(Map *m)
{
    const char *modes[]={"car","foot","bike"};
    Nav n;
    nav_init(&n,m);
    int ok=1;
    for (int i=0;i<3;++i) {
        unsigned mode=1u<<i;
        nav_set_mode(&n,mode);
        if (n.mode!=mode || n.result!=ROUTED || n.route.count<2 || !n.route.points || !n.route.dm) {
            printf(" %s=failed(result=%d,points=%u)",modes[i],n.result,n.route.count);
            ok=0;
        } else printf(" %s=%.1fm",modes[i],n.route.dm/10.);
    }
    route_free(&n.route);
    return ok;
}

static int check_map(const Catalog *catalog, const char *path)
{
    const MapEntry *entry=NULL;
    for (int i=0;i<catalog->count;++i)
        if (!strcmp(catalog->entries[i].path,path)) entry=&catalog->entries[i];
    printf("%s",path);
    if (!entry) {
        printf(" missing from PSP catalog");
        return 0;
    }
    printf(" (%s)",entry->title);
    if (entry->problem) {
        printf(" %s",lang_text(entry->problem));
        return 0;
    }
    Map m;
    if (!map_open(&m,path)) {
        printf(" map_open failed");
        return 0;
    }
    printf(" atlas=%s",m.shared[0] ? m.shared : "standalone");
    int ok=m.regional==2 && entry->regional==m.regional && m.vector_tiles;
    if (!ok) printf(" expected a vector WLD1 map");
    else {
        ok=check_addresses(&m,entry->houses);
        if (!check_tiles(&m)) ok=0;
        if (!check_routes(&m)) ok=0;
    }
    map_close(&m);
    return ok;
}

int main(int argc, char **argv)
{
    setbuf(stdout,NULL);
    if (argc>1 && !strcmp(argv[1],"--winter")) {
        map_set_winter_mask(CAR|FOOT|BIKE);
        ++argv;
        --argc;
    }
    Catalog catalog={0};
    catalog_scan(&catalog,NULL);
    int failed=0;
    for (int i=1;i<argc;++i) {
        int ok=check_map(&catalog,argv[i]);
        printf(" %s rc=%d\n",ok ? "OK" : "FAIL",!ok);
        failed+=!ok;
    }
    int rc=argc<2 || catalog.incomplete || failed;
    printf("Catalog=%d incomplete=%d checked=%d failed=%d rc=%d\n",
           catalog.count,catalog.incomplete,argc-1,failed,rc);
    catalog_free(&catalog);
    return rc;
}
