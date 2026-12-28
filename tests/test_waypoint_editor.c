/* Replay discrete button presses through the actual modal PSP editor.
   This executable runs only under BENCH=11 on an isolated Memory Stick. */
#include <pspctrl.h>
static int scripted_pad(SceCtrlData *data,int count);
#define sceCtrlPeekBufferPositive scripted_pad
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#undef sceCtrlPeekBufferPositive
#include <math.h>

static uint32_t pixels[STRIDE*HEIGHT] __attribute__((aligned(64)));
static const char *script;
static int release_button,failed,number;
static FILE *logfile;

static void save_screen(void)
{
    char path[64];
    snprintf(path,sizeof(path),"ms0:/editor-%02d.bgr",++number);
    FILE *out=fopen(path,"wb");
    if (!out) { failed++; return; }
    for (unsigned y=0;y<HEIGHT;y++) {
        unsigned row[WIDTH];
        for (unsigned x=0;x<WIDTH;x++) {
            unsigned c=pixels[y*STRIDE+x];
            row[x]=(c&0xff00)|((c&255)<<16)|((c>>16)&255);
        }
        if (fwrite(row,sizeof(row),1,out)!=1) failed++;
    }
    fclose(out);
}

static int scripted_pad(SceCtrlData *data,int count)
{
    (void)count;
    *data=(SceCtrlData){.Lx=128,.Ly=128};
    if (release_button) { release_button=0; return 1; }
    while (*script=='!') { save_screen(); ++script; }
    if (!*script) {
        fprintf(logfile,"Unexpected prompt after frame %d\n",number);
        failed++;
        running=0;
        return 1;
    }
    switch (*script++) {
    case 'x': data->Buttons=PSP_CTRL_CROSS; break;
    case 'o': data->Buttons=PSP_CTRL_CIRCLE; break;
    case 'q': data->Buttons=PSP_CTRL_SQUARE; break;
    case 't': data->Buttons=PSP_CTRL_TRIANGLE; break;
    case 'd': data->Buttons=PSP_CTRL_DOWN; break;
    case 'u': data->Buttons=PSP_CTRL_UP; break;
    case 'r': data->Buttons=PSP_CTRL_RIGHT; break;
    case 'l': data->Buttons=PSP_CTRL_LEFT; break;
    case 'R': data->Buttons=PSP_CTRL_RTRIGGER; break;
    case 'L': data->Buttons=PSP_CTRL_LTRIGGER; break;
    case 's': data->Buttons=PSP_CTRL_START; break;
    default: failed++; running=0; break;
    }
    release_button=1;
    return 1;
}

#define CHECK(test) do { if (!(test)) { fprintf(logfile,"Failed line %d: %s\n",__LINE__,#test); ++failed; goto done; } } while (0)

int main(void)
{
    sceDisplaySetMode(0,WIDTH,HEIGHT);
    logfile=fopen("ms0:/ui.txt","w");
    if (!logfile) return 1;
    setbuf(logfile,NULL);
    preferences=settings_defaults();
    lang_set("ru");
    saved_init("ms0:/test-places.bin");
    static Map m;
    static Picker picker;
    static Journey j;
    static Nav n;
    Catalog catalog={0};
    unsigned held=0;
    Waypoint address={0},favorite={0},coordinate={0},other={0};
    CHECK(map_open(&m,"maps/penza/map.bin"));
    nav_init_map(&n,&m);
    CHECK(map_project(&m,53.507800,49.420400,&n.from));
    CHECK(map_project(&m,55.752810,37.611290,&n.to));
    CHECK(map_project(&m,53.195796,45.019800,&n.center));
    n.plan=TRIP;
    n.level=1;
    strcpy(n.destination,"Москва");
    nav_rebuild(&n);
    CHECK(n.result==ROUTED);
    n.mode_menu=CAR;
    ui_draw(&n,&picker,maneuver_next(&n),pixels);
    save_screen();
    n.mode_menu=0;
    script="!dx!ss!R!x";
    CHECK(wp_choose(&address,0,&catalog,&n,&picker,&held,pixels) && !*script);
    fprintf(logfile,"Address: %s\n",address.label);
    script="ddx!xx";
    CHECK(wp_choose(&favorite,0,&catalog,&n,&picker,&held,pixels) && !*script);
    CHECK(!strcmp(address.label,favorite.label) && fabs(address.point.lat-favorite.point.lat)<1e-6);
    script="dddx!rrrd!x";
    CHECK(wp_choose(&coordinate,0,&catalog,&n,&picker,&held,pixels) && !*script);
    CHECK(fabs(coordinate.point.lat-map_coordinates(&m,n.center).lat+.01)<.000002);
    fprintf(logfile,"Coordinate: %s\n",coordinate.label);
    script="ux!dxxx";
    CHECK(wp_choose(&other,0,&catalog,&n,&picker,&held,pixels) && !*script);
    CHECK(strcmp(other.path,"maps/penza/map.bin"));
    fprintf(logfile,"Map: %s\n",other.path);
    script="!xx!x!xdddxrrrdxuL!Rq!s";
    edit_waypoints(&j,&n,&picker,pixels,&held);
    CHECK(!*script && n.result==ROUTED && n.stop==1 && n.stops==2 && !n.stop_error);
    CHECK(!strcmp(j.stops.points[1].label,"Москва"));
    CHECK(fabs(j.stops.points[0].point.lat-53.195796)<.00002);
    fprintf(logfile,"Stops: %s -> %s (%d m)\n",n.destination,j.stops.points[1].label,nav_remaining_metres(&n));
    ui_draw(&n,&picker,maneuver_next(&n),pixels);
    save_screen();
    unsigned previous=n.route_version;
    script="uqo";
    edit_waypoints(&j,&n,&picker,pixels,&held);
    CHECK(!*script && n.route_version==previous && n.stops==2);
    lang_set("en");
    script="!x!dddx!ooo";
    edit_waypoints(&j,&n,&picker,pixels,&held);
    CHECK(!*script && n.stops==2 && n.route_version==previous);
done:
    fprintf(logfile,"finished %d, frames %d\n",failed,number);
    fclose(logfile);
    search_free(&picker);
    journey_close(&j);
    route_free(&n.route);
    map_close(&m);
    catalog_free(&catalog);
    FILE *result=fopen("ms0:/result.txt","w");
    if (result) { fprintf(result,"errors=%d\n",failed); fclose(result); }
    sceKernelExitGame();
    return failed!=0;
}
