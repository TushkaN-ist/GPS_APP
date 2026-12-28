/* PSP entry point for tools/test_russia_psp.ps1. Keep the release app's
   module attributes, 14 MiB heap and renderer, with no GPS or user saves. */
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main

static uint32_t image[STRIDE*HEIGHT] __attribute__((aligned(64)));
typedef struct {
    unsigned preview_us, open_us, address_us, route_us;
    uint32_t dm[3];
} Result;

static int sample_addresses(Picker *s, uint32_t expected)
{
    Addresses *a=&s->book;
    if (!s->ids || !expected || a->house_count!=expected || !a->street_count) return 0;
    if (!address_load(a,0) || !address_load(a,a->street_count/2) ||
        !address_load(a,a->street_count-1)) return 0;
    search_begin(s);
    if (!s->count) return 0;
    search_accept(s);
    if (s->stage==PICK_HOUSE) search_accept(s);
    return s->stage==PICK_LOCATION;
}

static const char *check_map(Catalog *c, Result *result)
{
    const MapEntry *entry=&c->entries[c->selected];
    if (entry->problem || entry->regional!=2) return "catalog";
    map_menu_draw(c,0,0,1,NULL,image);
    unsigned start=sceKernelGetSystemTimeLow();
    map_menu_draw(c,0,0,0,NULL,image);
    result->preview_us=sceKernelGetSystemTimeLow()-start;
    if (entry->problem) return "preview";
    present(image);

    Map m;
    start=sceKernelGetSystemTimeLow();
    if (!map_open(&m,entry->path)) return "map_open";
    result->open_us=sceKernelGetSystemTimeLow()-start;

    Picker picker;
    char path[MAP_PATH];
    start=sceKernelGetSystemTimeLow();
    search_init(&picker,&m,map_path(&m,"addresses.bin",path) ? path : NULL);
    int addresses=sample_addresses(&picker,entry->houses);
    result->address_us=sceKernelGetSystemTimeLow()-start;

    /* Keep the address index resident during the three routing queries. */
    Nav nav;
    start=sceKernelGetSystemTimeLow();
    nav_init(&nav,&m);
    for (int i=0;i<3;++i) {
        nav_set_mode(&nav,1u<<i);
        if (nav.mode==(1u<<i) && nav.result==ROUTED && nav.route.points && nav.route.count>1)
            result->dm[i]=nav.route.dm;
    }
    result->route_us=sceKernelGetSystemTimeLow()-start;
    MapView view=view_north_up(m.demo[0],0);
    int drawn=view_draw(&view,&m,image);
    if (drawn) present(image);
    route_free(&nav.route);
    search_free(&picker);
    map_close(&m);

    if (!addresses) return "addresses";
    if (!drawn) return "detail";
    for (int i=0;i<3;++i) if (!result->dm[i]) return "route";
    return NULL;
}

int main(void)
{
    sceDisplaySetMode(0,WIDTH,HEIGHT);
    FILE *f=fopen("ms0:/catalog.tsv","w");
    if (!f) {
        sceKernelExitGame();
        return 1;
    }
    fputs("index\tpath\ttitle\thouses\tpreview_us\topen_us\taddress_us\troute_us\tcar_dm\tfoot_dm\tbike_dm\tstatus\n",f);
    fflush(f);
    unsigned start=sceKernelGetSystemTimeLow();
    Catalog c={0};
    catalog_scan(&c,NULL);
    unsigned scan=sceKernelGetSystemTimeLow()-start;
    int failed=0;
    for (int i=0;i<c.count;++i) {
        /* Visit the first item of each new page using the right D-pad action. */
        if (i && !(i%MAP_MENU_ROWS)) {
            catalog_move(&c,1-MAP_MENU_ROWS);
            map_menu_page(&c,1);
        } else if (i) catalog_move(&c,1);
        const MapEntry *entry=&c.entries[i];
        fprintf(f,"%d\t%s\t%s\t%u\t",i+1,entry->path,entry->title,entry->houses);
        fflush(f);
        Result result={0};
        const char *error=c.selected==i ? check_map(&c,&result) : "selection";
        if (error) ++failed;
        fprintf(f,"%u\t%u\t%u\t%u\t%u\t%u\t%u\t%s\n",
                result.preview_us,result.open_us,result.address_us,result.route_us,
                result.dm[0],result.dm[1],result.dm[2],error ? error : "ok");
        fflush(f);
    }
    fclose(f);
    FILE *summary=fopen("ms0:/catalog-result.txt","w");
    if (summary) {
        fprintf(summary,"maps=%d incomplete=%d failed=%d scan_us=%u total_us=%u\n",
                c.count,c.incomplete,failed,scan,sceKernelGetSystemTimeLow()-start);
        fclose(summary);
    }
    catalog_free(&c);
    sceKernelExitGame();
    return failed!=0;
}
