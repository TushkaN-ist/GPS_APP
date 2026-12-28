/* Run from the expanded regional PSP game folder. */
#include "map.h"
#include "nav.h"
#include "maneuver.h"
#include "view.h"
#include "search.h"
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include <time.h>
#include <string.h>

/* Feed metre-rounded GPS fixes along the entire route at one-second
   intervals. A trip across the region used to accumulate enough rounding
   drift to suppress the arrival notice at the last vertex. */
static void check_arrival(Nav *n)
{
    unsigned version=n->route_version;
    n->gps=GPS_OK;
    n->gps_locked=1;
    n->position=nav_at(n,0);
    int step=n->mode==CAR?20:n->mode==FOOT?5:10;
    GpsFix fix={.course=-1,.speed_kmh=step*3.6f};
    for (uint32_t i=1;i<n->route.count && !n->arrived;i++) {
        Point a=nav_at(n,i-1),b=nav_at(n,i);
        int parts=(int)ceil(hypot(b.x-a.x,b.y-a.y)/step);
        for (int j=1;j<=parts;j++) {
            double u=(double)j/parts;
            fix.lat=n->map->lat-(a.y+u*(b.y-a.y))/111320;
            fix.lon=n->map->lon+(a.x+u*(b.x-a.x))/n->map->m_per_lon;
            nav_receive(n,1,&fix);
            assert(n->route_version==version && !n->gps_suspect);
        }
    }
    nav_receive(n,1,&fix);
    assert(n->arrived && n->notice==(n->end_gap?NOTICE_NONE:NOTICE_ARRIVAL));
    n->gps=MANUAL;
    n->gps_locked=0;
}

static void check_path(Nav *n)
{
    assert(n->result==ROUTED && n->route.count>=2 && n->route.dm);
    double metres=0;
    for (uint32_t i=0;i<n->route.count;i++) {
        Point v=nav_at(n,i),p=nav_node(n,n->route.ids[i]);
        assert(p.x==v.x && p.y==v.y);
        if (!i) continue;
        Point prev=nav_at(n,i-1);
        float dx=v.x-prev.x,dy=v.y-prev.y;
        float step=sqrtf(dx*dx+dy*dy);
        assert(step<=6553.5f);
        metres+=step;
    }
    assert(fabs(n->route.dm*0.1-metres)<=0.051);
    check_arrival(n);
    nav_overview(n);
    assert(n->level<=REGION_MAX_ZOOM && maneuver_next(n).metres>=0);
    nav_play(n);
    nav_advance(n,1.0f);
    assert(n->travelled==55);
    nav_advance(n,n->route.dm/550.0f+1);
    assert(n->arrived && !n->playing);
}

static Point xy(Map *m,double lat,double lon)
{
    Point p;
    assert(map_project(m,lat,lon,&p));
    return p;
}

static void pair(Map *map, const char* name, Point a, Point b)
{
    Nav n={.map=map,.from=a,.to=b};
    for (int mode=CAR;mode<=BIKE;mode<<=1) {
        n.mode=mode;
        clock_t t=clock();
        nav_rebuild(&n);
        printf("%s %d => result %d, %.1f m, %u vertices, gaps %d/%d m, %.3f s\n",
               name, mode,n.result,n.route.dm/10.,n.route.count,n.start_gap,n.end_gap,
               (clock()-t)/(double)CLOCKS_PER_SEC);
        fflush(stdout);
        check_path(&n);
    }
    route_free(&n.route);
}

static void check_view(Map *m, Point p)
{
    static uint32_t frame[STRIDE*HEIGHT];
    for (int z=0;z<=REGION_MAX_ZOOM;z++) {
        MapView v=view_make(p,z,63,FOLLOW_Y);
        assert(view_draw(&v,m,frame));
        int x=(p.x+REGION_HALF_W)>>z,y=(p.y+REGION_HALF_H)>>z;
        if(!z) {
            uint8_t pixels[65536];
            assert(map_tile(m,z,x/256,y/256,pixels));
            assert(frame[FOLLOW_Y*STRIDE+CX]==m->palette[pixels[y%256*256+x%256]]);
        }
    }
}

/* Deterministic reservoir samples of actual houses, independent of the
   number of entries on each street. No filtering by road connectivity. */
static uint32_t random_index(uint32_t limit)
{
    static uint32_t state=0x5eeda71u;
    state^=state<<13;
    state^=state>>17;
    state^=state<<5;
    return (uint32_t)(((uint64_t)state*limit)>>32);
}

static void check_sample(Map *m,Addresses *book)
{
    enum { PAIRS=100 };
    Point center=xy(m,55.752,37.617),city[3*PAIRS],region[PAIRS];
    unsigned cities=0,towns=0;
    for (unsigned i=0;i<book->street_count;i++) {
        assert(address_load(book,i));
        for (unsigned j=0;j<book->loaded_count;j++) {
            Point p={book->houses[j].x,book->houses[j].y};
            double radius=hypot(p.x-center.x,p.y-center.y);
            if (radius<=15000) {
                unsigned k=cities<3*PAIRS?cities:random_index(cities+1);
                if (k<3*PAIRS) city[k]=p;
                cities++;
            } else if (radius>=40000) {
                unsigned k=towns<PAIRS?towns:random_index(towns+1);
                if (k<PAIRS) region[k]=p;
                towns++;
            }
        }
    }
    assert(cities>=3*PAIRS && towns>=PAIRS);
    for (int far=0;far<=1;far++) {
        for (int mode=CAR;mode<=BIKE;mode<<=1) {
            Nav n={.map=m,.mode=mode};
            int normal=0,alternate=0,no_road=0,disconnected=0,max_gap=0,past_200=0;
            for (int i=0;i<PAIRS;i++) {
                n.from=city[i+2*PAIRS*far];
                n.to=far?region[i]:city[PAIRS+i];
                nav_rebuild(&n);
                if (n.result==NO_ROAD || n.result==NO_ROUTE)
                    printf("  Unreachable pair %d, mode %d: (%d,%d) -> (%d,%d)\n",
                           i,mode,n.from.x,n.from.y,n.to.x,n.to.y);
                if (n.result==NO_ROAD) ++no_road;
                else if (n.result==NO_ROUTE) ++disconnected;
                else {
                    assert(n.result==ROUTED && n.route.count>0);
                    assert(n.start_gap<=RECOVERY_METRES && n.end_gap<=RECOVERY_METRES);
                    int gap=n.start_gap>n.end_gap?n.start_gap:n.end_gap;
                    if (gap>max_gap) max_gap=gap;
                    if (gap>SNAP_METRES) ++past_200;
                    if (n.start_gap || n.end_gap) ++alternate;
                    else ++normal;
                }
            }
            route_free(&n.route);
            printf("%s %d: normal %d, alternate %d (beyond 200 m: %d, max %d m), no road %d, disconnected %d\n",
                   far?"Outside 40 km":"Inside 15 km",mode,normal,alternate,past_200,max_gap,no_road,disconnected);
            fflush(stdout);
        }
    }
}

int main(int argc,char **argv)
{
    int sample = argc>1 && !strcmp(argv[1],"--sample");
    const char *index = argc>1+sample ? argv[1+sample] : "addresses.bin";
    Map m;
    assert(map_open(&m,"map.bin"));
    Picker s;
    search_init(&s,&m,index);
    assert(s.book.street_count>60000 && s.book.house_count>700000);
    printf("%u street entries, %u houses\n",s.book.street_count,s.book.house_count);
    pair(&m,"Moscow",m.demo[0],m.demo[1]);
    Point arbat={-45,-11322},khimki={-9490,-27613},kolomna={74545,63330};
    pair(&m,"Arbat-Khimki",arbat,khimki);
    pair(&m,"Khimki-Kolomna",khimki,kolomna);
    pair(&m,"Dubna-Serpukhov",xy(&m,56.741,37.175),xy(&m,54.914,37.416));
    pair(&m,"Volokolamsk-Shatura",xy(&m,56.035,35.958),xy(&m,55.576,39.535));
    check_view(&m,arbat);
    check_view(&m,kolomna);
    check_view(&m,(Point){-157000,-147000});
    check_view(&m,(Point){168000,166000});
    check_view(&m,(Point){REGION_HALF_W-1,REGION_HALF_H-1});
    if (sample) check_sample(&m,&s.book);
    search_free(&s);
    map_close(&m);
    puts("Regional map, route, guidance, view and search tests passed.");
}
