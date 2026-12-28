/* BENCH=13. The launcher supplies a private Memory Stick and an M5 atlas.
   Drive the actual profile editor. Keep the report in RAM until the last
   readback so logging does not consume another PSP file handle. */
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main

enum { RUNS=128 };
static Nav test_nav;
static Picker test_picker;
static Map test_map;
static struct {
    unsigned mode,car,foot,bike,transfer,elapsed;
    int winter,archive,active,bytes,error,loaded;
    SettingsIssue issue;
    const char *status;
} results[RUNS];

static void press(unsigned key)
{
    static unsigned now;
    now+=100000;
    if (editor.active) {
        edit_settings(&test_nav,key,key,now);
        if (editor.active) edit_settings(&test_nav,0,0,now+50000);
    } else controls(&test_nav,&test_picker,(SceCtrlData){.Buttons=key,.Lx=128,.Ly=128},key,now);
}

static int select_row(int row)
{
    if (!editor.active) return 0;
    if ((row>=SET_PROFILE)!=(editor.row>=SET_PROFILE)) press(PSP_CTRL_RTRIGGER);
    for (int i=0;i<SET_COUNT && editor.row!=row;i++) press(PSP_CTRL_DOWN);
    return editor.row==row;
}

static int change(int row,int steps)
{
    if (!select_row(row)) return 0;
    for (int i=0;i<abs(steps);i++) press(steps<0 ? PSP_CTRL_LEFT : PSP_CTRL_RIGHT);
    return 1;
}

static int all_options(unsigned mode)
{
    if (!select_row(SET_PROFILE)) return 0;
    for (int i=0;i<3 && editor.profile!=mode;i++) press(PSP_CTRL_RIGHT);
    int last=mode==FOOT ? SET_TROLLEY : mode==BIKE ? SET_TRAIN : SET_PARKING;
    for (int i=SET_SEASON;i<=last;i++) if (!change(i,1)) return 0;
    return editor.profile==mode;
}

/* Use the longest supported identifiers, both selected via the pack lists. */
static int maximal(void)
{
    return change(SET_RETURN,-4) && change(SET_NORTH,1) && change(SET_VOICE,1) &&
           change(SET_ZOOM,-1) && change(SET_STICK,-2) &&
           change(SET_LANGUAGE,-1) && change(SET_PACK,-1) &&
           all_options(CAR) && all_options(BIKE) && all_options(FOOT) &&
           change(SET_TRANSFER,30) && change(SET_DEPART,1) && change(SET_DEPART_MIN,1) &&
           editor.draft.return_seconds==60 && editor.draft.deadzone==64 &&
           editor.draft.zoom==4 && editor.draft.muted && editor.draft.north_up &&
           editor.draft.transfer_minutes==30 && editor.draft.departure_date && editor.draft.parking==PARK_FREE &&
           editor.draft.options[0]==15 && editor.draft.options[1]==511 &&
           editor.draft.options[2]==63 && editor.draft.winter_mask==7 &&
           strlen(editor.draft.language)==16 && strlen(editor.draft.voice)==16;
}

static int same_saved(const Settings *a,const Settings *b)
{
    return a->return_seconds==b->return_seconds && a->north_up==b->north_up &&
           a->muted==b->muted && a->zoom==b->zoom && a->deadzone==b->deadzone &&
           a->theme==b->theme && !strcmp(a->language,b->language) &&
           !strcmp(a->voice,b->voice) && a->winter_mask==b->winter_mask &&
           !memcmp(a->options,b->options,sizeof(a->options)) &&
           a->timetable==b->timetable && a->transfer_minutes==b->transfer_minutes && a->parking==b->parking;
}

static const char *exercise(unsigned i)
{
    Nav *n=&test_nav;
    unsigned mode=(i%2) ? BIKE : FOOT;
    if (i==1) {
        /* Replan a short live route on each of the first changes, then
           keep the atlas, all three road files and address index open. */
        nav_address(n,(Point){-379743,-158107},"Метро ВДНХ",0);
        nav_address(n,(Point){-379896,-158773},"Главный вход ВДНХ",1);
        if (n->result!=ROUTED) return "initial-route";
    } else if (i==5) nav_clear_trip(n);
    results[i].active=n->plan==TRIP;
    results[i].mode=mode;
    press(PSP_CTRL_SQUARE);
    for (int k=0;k<4 && n->mode_menu!=mode;k++) press(PSP_CTRL_DOWN);
    if (n->mode_menu!=mode) return "mode-list";
    press(PSP_CTRL_TRIANGLE);
    if (!editor.active || editor.profile!=mode || editor.row!=SET_PROFILE) return "editor";
    if (!i) {
        if (!maximal()) return "maximal";
    } else {
        int row=SET_PRIORITY+(int)(i/2)%(mode==FOOT ? 9 : 6);
        if (!change(row,1)) return "option";
        if (i%10<2 && !change(SET_SEASON,1)) return "season";
        if (mode==FOOT) {
            if (i%16==0 && !change(SET_TIMETABLE,1)) return "archive";
            if (editor.draft.timetable && !change(SET_TRANSFER,-1)) return "transfer";
        }
    }
    Settings expected=editor.draft,actual,previous=preferences;
    if (same_saved(&preferences,&expected)) return "unchanged";
    results[i].car=expected.options[0];
    results[i].foot=expected.options[1];
    results[i].bike=expected.options[2];
    results[i].transfer=expected.transfer_minutes;
    results[i].winter=expected.winter_mask;
    results[i].archive=expected.timetable;
    unsigned t=sceKernelGetSystemTimeLow();
    press(PSP_CTRL_CROSS);
    results[i].elapsed=sceKernelGetSystemTimeLow()-t;
    results[i].issue=settings_last_error();
    results[i].error=editor.error;
    SceIoStat st;
    results[i].bytes=sceIoGetstat(SETTINGS_PATH,&st)<0 ? -1 : (int)st.st_size;
    results[i].loaded=settings_load(&actual,SETTINGS_PATH);
    if (editor.error==1) return "save-error";
    if (editor.error==2) return "season-error";
    if (editor.active || !same_saved(&preferences,&expected)) return "apply";
    if (results[i].bytes<=0 || !results[i].loaded || !same_saved(&actual,&expected) ||
        actual.departure_date || actual.departure_seconds) return "readback";
    if (i) {
        Settings backup;
        if (!settings_load(&backup,SETTINGS_PATH ".bak") || !same_saved(&backup,&previous))
            return "backup";
    }
    if (map_transfer_minutes()!=expected.transfer_minutes || map_parking()!=expected.parking || !test_map.roads ||
        !test_picker.ids || !test_picker.book.house_count) return "runtime";
    for (unsigned p=CAR;p<=BIKE;p<<=1)
        if (map_options(p)!=actual.options[p>>1] || !!map_winter(p)!=!!(actual.winter_mask&p))
            return "profile";
    press(PSP_CTRL_CROSS);
    if (n->mode_menu || n->mode!=mode || (results[i].active && n->result!=ROUTED)) return "selection";
    return NULL;
}

int main(void)
{
    /* A copied test EBOOT must never replace a user's settings. The
       launcher creates this marker only on a fresh isolated stick. */
    SceIoStat st;
    if (sceIoGetstat("ms0:/settings-bench-only.txt",&st)<0 ||
        sceIoGetstat(SETTINGS_PATH,&st)>=0 || sceIoGetstat(SETTINGS_PATH ".bak",&st)>=0) {
        sceKernelExitGame();
        return 1;
    }
    unsigned count=0,failed=0;
    const char *startup="map";
    preferences=settings_defaults();
    settings_apply_routes(&preferences);
    packs_scan(voice_probe);
    lang_set(preferences.language);
    sceIoMkdir(SETTINGS_DIR,0777);
    if (!map_open(&test_map,"maps/moscow/map.bin")) goto done;
    nav_init_map(&test_nav,&test_map);
    startup="voice";
    test_nav.voice=load_voice();
    if (test_nav.voice==VOICE_UNAVAILABLE) goto done;
    startup="addresses";
    char path[MAP_PATH];
    if (!map_path(&test_map,"addresses.bin",path)) goto done;
    search_init(&test_picker,&test_map,path);
    if (!test_picker.ids || !test_picker.book.house_count) goto done;
    startup="ok";
    for (;count<RUNS;count++) {
        const char *error=exercise(count);
        results[count].status=error ? error : "ok";
        if (!error) continue;
        failed++;
        if (editor.active) press(PSP_CTRL_CIRCLE);
        if (test_nav.mode_menu) press(PSP_CTRL_CIRCLE);
        if (!count || !results[count].error) { ++count; break; }
    }
done:
    voice_close();
    search_free(&test_picker);
    route_free(&test_nav.route);
    map_close(&test_map);
    FILE *f=fopen("ms0:/settings.tsv","w");
    if (f) {
        fputs("iteration\tmode\tcar\tfoot\tbike\twinter\tarchive\ttransfer\tactive_route\tbytes\tloaded\terror\tstage\tcode\tsave_us\tstatus\n",f);
        for (unsigned i=0;i<count;i++) {
            fprintf(f,"%u\t%u\t%u\t%u\t%u\t%d\t%d\t%u\t%d\t%d\t%d\t%d\t%d\t%08X\t%u\t%s\n",
                    i+1,results[i].mode,results[i].car,results[i].foot,results[i].bike,results[i].winter,
                    results[i].archive,results[i].transfer,results[i].active,results[i].bytes,results[i].loaded,
                    results[i].error,results[i].issue.stage,results[i].issue.code,results[i].elapsed,results[i].status);
        }
        fclose(f);
    }
    f=fopen("ms0:/result.txt","w");
    if (f) {
        fprintf(f,"startup=%s saves=%u failed=%u\n",startup,count,failed);
        fclose(f);
    }
    sceKernelExitGame();
    return failed || count!=RUNS;
}
