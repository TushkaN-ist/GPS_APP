/* Alternative entry point. Built only by build_vector.ps1 -Stage Bench. */
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main

static uint32_t image[STRIDE*HEIGHT] __attribute__((aligned(64)));
enum { OVERVIEW, PAN, ROTATE, ZOOM, DEMO, TESTS, FRAMES=120 };
static const char *names[]={"overview","pan","rotate","zoom","demo"};
static const int frames[]={20,FRAMES,FRAMES,20,FRAMES};

static int compare(const void *p, const void *q)
{
    unsigned a=*(const unsigned *)p,b=*(const unsigned *)q;
    return (a>b)-(a<b);
}

static int measure(FILE *f,const char *label,const char *path,int test)
{
    Map m;
    if (!map_open(&m,path)) return 0;
    Nav n;
    nav_init(&n,&m);
    if (n.result!=ROUTED) return 0;
    Point center=m.demo[1]; /* Moscow, same centre and projection on both maps */
    Picker picker={0};
    unsigned usec[FRAMES],cold=0,start=0,vblanks=0;
    int count=frames[test];
    if (test==DEMO) nav_play(&n);
    sceDisplayWaitVblankStart();
    for (int i=-1;i<count;i++) {
        unsigned t=sceKernelGetSystemTimeLow();
        if (test==DEMO || test==OVERVIEW) {
            if (test==DEMO) {
                nav_advance(&n,1.f/30);
                heading_update(&n,1.f/30);
            } else n.center.x+=128;
            ui_draw(&n,&picker,maneuver_next(&n),image);
        } else {
            int k=i<0 ? 0 : i;
            Point p={center.x+k*5,center.y+k*2};
            MapView v=test==ROTATE ? view_make(p,0,k*1.5f,CY) : view_north_up(p,test==ZOOM ? k%5 : 0);
            if (!view_draw(&v,&m,image)) return 0;
        }
        unsigned duration=sceKernelGetSystemTimeLow()-t;
        present(image);
        if (i<0) {
            cold=duration;
            start=sceKernelGetSystemTimeLow();
            vblanks=sceDisplayGetVcount();
        } else usec[i]=duration;
    }
    unsigned elapsed=sceKernelGetSystemTimeLow()-start;
    unsigned blanks=sceDisplayGetVcount()-vblanks;
    qsort(usec,count,sizeof(*usec),compare);
    fprintf(f,"%s,%s,%u,%u,%u,%u,%u,%u,%u,%u\n",label,names[test],count,cold,
            usec[(count-1)/2],usec[(95*count+99)/100-1],usec[count-1],elapsed,blanks,n.route.count);
    fflush(f);
    route_free(&n.route);
    map_close(&m);
    return 1;
}

static void measure_search(void)
{
    FILE *f=fopen("ms0:/vector-search.csv","w");
    if (!f) return;
    fputs("language,query,results,elapsed_us\n",f);
    Map m;
    if (map_probe(&m,"vector/map.bin")) {
        Picker picker;
        search_init(&picker,&m,"vector/addresses.bin");
        for (int test=0;test<2 && picker.ids;++test) {
            lang_set(test ? "ru" : "en");
            unsigned begin=sceKernelGetSystemTimeLow();
            search_begin(&picker);
            fprintf(f,"%s,open,%d,%u\n",lang_code(),picker.count,sceKernelGetSystemTimeLow()-begin);
            const int letters[2][5]={{0,17,1,0,19},{0,16,1,0,18}};
            for (int i=0;i<5;++i) {
                int k=letters[test][i];
                picker.street_entry.x=k%10;
                picker.street_entry.y=k/10;
                unsigned start=sceKernelGetSystemTimeLow();
                search_type(&picker,0);
                unsigned elapsed=sceKernelGetSystemTimeLow()-start;
                fprintf(f,"%s,%s,%d,%u\n",lang_code(),picker.street_entry.text,picker.count,elapsed);
            }
        }
        search_free(&picker);
        map_close(&m);
    }
    fclose(f);
}

int main(void)
{
    sceDisplaySetMode(0, WIDTH, HEIGHT);
    measure_search();
    lang_set("en");
    FILE *f=fopen("ms0:/vector-bench.csv","w");
    if (f) {
        FILE *raster=fopen("raster/map.bin","rb");
        int has_raster=raster!=NULL;
        if (raster) fclose(raster);
        fputs("atlas,scene,frames,cold_us,median_us,p95_us,max_us,elapsed_us,vblanks,route_points\n",f);
        fflush(f);
        for (int i=0;i<TESTS;i++) {
            if ((has_raster && !measure(f,"RTA2","raster/map.bin",i)) ||
                !measure(f,"VTA2","vector/map.bin",i)) {
                fprintf(f,"error,%s\n",names[i]);
                break;
            }
        }
        fclose(f);
    }
    sceKernelExitGame();
    return 0;
}
