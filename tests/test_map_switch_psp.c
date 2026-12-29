/* Drive the actual L+R menu with scripted input. Write results only once
   the maps have closed, so diagnostics cannot consume an extra descriptor. */
#include <pspctrl.h>
#include <errno.h>
#include <malloc.h>
#include "map_menu.h"
static int scripted_pad(SceCtrlData *pad,int count);
#define sceCtrlPeekBufferPositive scripted_pad
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#undef sceCtrlPeekBufferPositive

static unsigned step, moves;
static unsigned short keys[64];
static uint32_t frame[STRIDE*HEIGHT] __attribute__((aligned(64)));
static Map active;
static Nav nav;
static Picker picker;
static Journey journey;
static char logbuf[8192];
static unsigned used;
#define LOG(...) do { if (used<sizeof logbuf) used+=snprintf(logbuf+used,sizeof logbuf-used,__VA_ARGS__); } while(0)

static int scripted_pad(SceCtrlData *pad,int count)
{
    (void)count;
    *pad=(SceCtrlData){.Buttons=step<moves ? keys[step++] : (step++&1 ? 0 : PSP_CTRL_CIRCLE),.Lx=128,.Ly=128};
    return 1;
}

/* host0: is much more permissive than a busy Memory Stick. Exercise the
   low-handle path without relying on a particular firmware limit. */
FILE *__real_fopen(const char *,const char *);
int __real_fclose(FILE *);
static unsigned streams,peak,cap,denied,fail_once;
FILE *__wrap_fopen(const char *path,const char *mode)
{
    if (cap && streams>=cap) { ++denied; errno=EMFILE; return NULL; }
    /* Fail one actual road open, not the catalogue's existence check. */
    if (fail_once && step==fail_once && !strcasecmp(path,"maps/osm-solo/roads4.bin")) {
        fail_once=0;
        errno=EIO;
        return NULL;
    }
    FILE *f=__real_fopen(path,mode);
    if (f && ++streams>peak) peak=streams;
    return f;
}

int __wrap_fclose(FILE *f)
{
    if (f) --streams;
    return __real_fclose(f);
}

enum { ROLLBACK=1, RETRY=2 };
static int select_test(const char *path,unsigned button,unsigned fault)
{
    Catalog c={0};
    char cur[MAP_PATH]={0};
    if (nav.map) map_path(nav.detail ? nav.detail : &active,"map.bin",cur);
    catalog_scan(&c,cur);
    moves=step=0;
    int i=0;
    while (i<c.count && strcasecmp(path,c.entries[i].path)) i++;
    if (i==c.count || c.entries[i].problem) {
        LOG("count=%d goal=%s\n",c.count,path);
        for (i=0;i<c.count;i++) LOG("%s error=%d\n",c.entries[i].path,c.entries[i].problem);
        catalog_free(&c); return 0;
    }
    while (c.selected!=i && moves<60) {
        keys[moves++]=PSP_CTRL_DOWN;
        keys[moves++]=0;
        catalog_move(&c,1);
    }
    keys[moves++]=button;
    fail_once=fault ? moves : 0;
    keys[moves++]=0;
    if (fault==RETRY || button==PSP_CTRL_TRIANGLE) {
        keys[moves++]=PSP_CTRL_CROSS;
        keys[moves++]=0;
    }
    catalog_free(&c);
    unsigned held=PSP_CTRL_LTRIGGER|PSP_CTRL_RTRIGGER;
    unsigned version=nav.route_version;
    uint32_t *ids=nav.route.ids;
    int loaded=choose_map(&active,&nav,&picker,&journey,frame,&held);
    int ok=loaded && !fail_once && map_path(&active,"map.bin",cur) && picker.ids &&
            address_load(&picker.book,picker.book.street_count/2);
    if (button==PSP_CTRL_TRIANGLE)
        ok=ok && nav.result==ROUTED && nav.route_version!=version && nav.route.dm>5000000;
    else if (fault==ROLLBACK)
        ok=ok && nav.result==ROUTED && ids && nav.route.ids==ids && nav.route_version==version &&
           strcasecmp(cur,path) && map_nearest(&active,active.demo[0],CAR,0,500)>=0;
    else ok=ok && !strcasecmp(cur,path);
    LOG("%s loaded=%d path=%s ok=%d files=%u peak=%u denied=%u heap=%u addresses=%u\n",path,loaded,cur,ok,
        streams,peak,denied,(unsigned)mallinfo().uordblks,picker.book.house_count);
    return ok;
}

static int select_map(const char *path,unsigned button)
{
    return select_test(path,button,0);
}

static int probe_packed(void)
{
    MapView view=view_north_up(active.demo[0],3);
    int drawn=view_draw(&view,&active,frame);
    Nav planned;
    nav_init(&planned,&active);
    int routed=planned.result==ROUTED && planned.route.dm>0;
    route_free(&planned.route);
    int shared=streams==1;
    map_release_files(&active);
    addresses_release_file(&picker.book);
    int released=streams==0;
    int resumed=map_reopen(&active) && addresses_reopen(&picker.book,&active) &&
                address_load(&picker.book,picker.book.street_count-1) && streams==1;
    LOG("draw=%d routed=%d shared=%d released=%d resumed=%d\n",drawn,routed,shared,released,resumed);
    return drawn && routed && shared && released && resumed;
}

int main(void)
{
    sceDisplaySetMode(0,WIDTH,HEIGHT);
    preferences=settings_defaults();
    settings_apply_routes(&preferences);
    packs_scan(voice_probe);
    lang_set(preferences.language);
    int failures=0;
    Catalog c={0};
    catalog_scan(&c,NULL);
    int incomplete=0,large=0;
    for (int i=0;i<c.count;i++) {
        if (!strcasecmp(c.entries[i].path,"maps/incomplete.gpsmap") &&
            c.entries[i].problem==TXT_CHECK_GPSMAP) ++incomplete;
        static const char prefix[]="maps/osm-large.gpsmap/";
        if (!strncasecmp(c.entries[i].path,prefix,sizeof(prefix)-1) &&
            !c.entries[i].problem) ++large;
    }
    LOG("entries=%d missing-volume=%d\n",c.count,incomplete);
    if (c.count!=6+large || (large && large!=11) || incomplete!=1) ++failures;
    catalog_free(&c);
    if (!select_map("maps/moscow/map.bin",PSP_CTRL_CROSS)) {failures++;goto done;}
    for (int i=0;i<4;i++) {
        if (i==1) { cap=11; peak=streams; }
        if (!select_map("maps/tolyatti/map.bin",PSP_CTRL_CROSS)) ++failures;
        if (!select_map("maps/moscow/map.bin",PSP_CTRL_START)) ++failures;
    }
    if (!select_map("maps/tolyatti/map.bin",PSP_CTRL_TRIANGLE)) ++failures;
    if (!select_test("maps/osm-solo/map.bin",PSP_CTRL_CROSS,ROLLBACK)) ++failures;
    if (!select_test("maps/osm-solo/map.bin",PSP_CTRL_CROSS,RETRY)) ++failures;
    if (!select_map("maps/moscow/map.bin",PSP_CTRL_CROSS)) ++failures;
    if (!select_map("maps/osm-solo/map.bin",PSP_CTRL_CROSS)) ++failures;
    for (int i=0;i<2;++i) {
        if (!select_map("maps/osm-single.gpsmap/map.bin",PSP_CTRL_CROSS) || !probe_packed()) ++failures;
        if (!select_map("maps/osm-vol.gpsmap/map.bin",PSP_CTRL_START) || !probe_packed()) ++failures;
    }
    if (large) {
        if (!select_map("maps/osm-large.gpsmap/p01/map.bin",PSP_CTRL_CROSS) || !probe_packed()) ++failures;
        if (!select_map("maps/osm-large.gpsmap/p11/map.bin",PSP_CTRL_CROSS) || !probe_packed()) ++failures;
        if (!select_map("maps/osm-large.gpsmap/p04/map.bin",PSP_CTRL_CROSS) || !probe_packed()) ++failures;
        if (!select_map("maps/osm-large.gpsmap/p01/map.bin",PSP_CTRL_CROSS) || !probe_packed()) ++failures;
    }
    if (!select_map("maps/tolyatti/map.bin",PSP_CTRL_CROSS)) ++failures;
done:
    voice_close();
    journey_close(&journey);
    route_free(&nav.route);
    search_free(&picker);
    map_close(&active);
    if (streams || !peak || denied) failures++;
    LOG("after=%u failures=%d\n",streams,failures);
    FILE *f=fopen("ms0:/switch.txt","w");
    if (f) {fputs(logbuf,f);fclose(f);}
    sceKernelExitGame();
    return failures!=0;
}
