/* Compare MCZ2 + OPT1 routes on real M5 road data and audit the unpacked
   geometry against RoadTags.cs output independently of the CH compiler. */
#include "route.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#ifdef __psp__
#define main navigator_main
#include "../src/psp/app/main.c"
#undef main
#define REPORT "ms0:/"
static unsigned road_clock(void) { return sceKernelGetSystemTimeLow(); }
#else
#include <time.h>
#define REPORT "../pc/"
static unsigned road_clock(void) { return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC); }
#endif

static const double trips[][4]={
    {55.7522,37.6156,56.3333,36.7333}, /* Moscow to Klin */
    {55.7522,37.6156,55.437,37.755},   /* Moscow to Domodedovo */
    {53.52,49.39,53.188,50.093}        /* Tolyatti to Samara */
};
typedef struct { unsigned dm,short_score,crc; } Measurement;
_Static_assert(sizeof(Point)==8,"CRC requires two little-endian 32-bit coordinates");

#ifndef __psp__
typedef struct { Point from,to; uint32_t bits; } Mark;
_Static_assert(sizeof(Mark)==20,"RoadTags.cs record size");
static Mark *marks;
static size_t mark_count;

/* An independent, sorted index of *directed* tags. Merge duplicate records,
   retaining all restrictions on coincident ways. */
static int by_segment(const void *x,const void *y) { return memcmp(x,y,2*sizeof(Point)); }
static int load_marks(void)
{
    FILE *f=fopen("tags.raw","rb");
    if (!f) return 0;
    fseek(f,0,SEEK_END);
    long bytes=ftell(f);
    rewind(f);
    if (bytes<=0 || bytes%sizeof(Mark) || !(marks=malloc(bytes)) ||
        fread(marks,1,bytes,f)!=(size_t)bytes) { fclose(f); return 0; }
    fclose(f);
    size_t count=bytes/sizeof(Mark);
    qsort(marks,count,sizeof(Mark),by_segment);
    for (size_t i=0;i<count;i++) {
        if (mark_count && !by_segment(marks+i,marks+mark_count-1))
            marks[mark_count-1].bits|=marks[i].bits;
        else marks[mark_count++]=marks[i];
    }
    return 1;
}

static unsigned lookup_mark(Point a,Point b)
{
    Mark key={a,b,0};
    Mark *m=bsearch(&key,marks,mark_count,sizeof(Mark),by_segment);
    return m ? m->bits : 0;
}

static int audit_marks(const Route *r,unsigned pair,unsigned flags,int *paid,int *dirt)
{
    *paid=*dirt=0;
    for (unsigned i=1;i<r->count;i++) {
        Point a=r->points[i-1],b=r->points[i];
        unsigned f=lookup_mark(a,b),rev=lookup_mark(b,a);
        unsigned gates=lookup_mark(a,a)|lookup_mark(b,b);
        *paid+=!!((f&CAR) || (rev&(CAR<<3)) || (gates&CAR));
        *dirt+=!!((f|rev)&64);
    }
    if ((flags&ROUTE_NO_TOLL) && *paid) return 0;
    if ((flags&ROUTE_NO_DIRT) && *dirt) return 0;
    if (pair==0 && !(flags&ROUTE_NO_TOLL) && !*paid) return 0;
    if (pair==2 && !(flags&ROUTE_NO_DIRT) && !*dirt) return 0;
    return 1;
}
#endif

/* A perfect-square distance must not gain a decimetre through differences
   in PSP libm rounding. Verify both sides of the ceiling using integers. */
static unsigned segment_dm(Point a,Point b)
{
    int64_t dx=10LL*(a.x-b.x),dy=10LL*(a.y-b.y);
    uint64_t squared=dx*dx+dy*dy;
    unsigned n=(unsigned)sqrt((double)squared);
    while ((uint64_t)n*n<squared) ++n;
    while (n && (uint64_t)(n-1)*(n-1)>=squared) --n;
    return n ? n : 1;
}

static int check_trip(Map *map,FILE *log,unsigned pair,unsigned flags,Point a,Point b,Measurement *results)
{
    unsigned begin=road_clock();
    map_set_options(CAR,flags);
    int from=region_nearest(map,a,CAR,0,500),to=region_nearest(map,b,CAR,1,500);
    Route r={0};
    int found=from<0||to<0 ? -1 : route_find_accessible(map,from,to,CAR,a,b,&r);
    unsigned elapsed=road_clock()-begin,score=0,crc=0;
    int toll=-1,dirt=-1;
    int ok=found==1 && r.count>1 && r.dm && r.cost && r.points && !r.ride_count;
    if (ok) {
        crc=(unsigned)crc32(0,(const Bytef *)r.points,r.count*sizeof(Point));
        for (unsigned i=1;i<r.count;i++) score+=segment_dm(r.points[i-1],r.points[i]);
        results[flags]=(Measurement){r.dm,score,crc};
        if (flags&ROUTE_SHORTEST) {
            Measurement fast=results[flags&~ROUTE_SHORTEST];
            ok=score==r.cost && score<=fast.short_score && r.dm<=fast.dm;
            if (pair>0) ok=ok && r.dm<fast.dm && crc!=fast.crc;
        }
        if (pair==0 && (flags&ROUTE_NO_TOLL))
            ok=ok && crc!=results[flags&~ROUTE_NO_TOLL].crc;
        if (pair==2 && (flags&ROUTE_NO_DIRT))
            ok=ok && crc!=results[flags&~ROUTE_NO_DIRT].crc;
#ifndef __psp__
        if (!audit_marks(&r,pair,flags,&toll,&dirt)) ok=0;
#endif
    }
    fprintf(log,"%u\t%u\t%d\t%u\t%u\t%u\t%u\t%08x\t%d\t%d\t%u\t%s\n",
        pair,flags,found,r.count,r.dm,r.cost,score,crc,toll,dirt,elapsed,ok?"ok":"FAILED");
    fflush(log);
    route_free(&r);
    return ok;
}

int main(void)
{
    Map db={0};
    FILE *log=fopen(REPORT "routes.tsv","w");
    if (!log) return 1;
    fputs("pair\tflags\tresult\tpoints\tdm\tcost\tshort_score\tcrc32\ttoll\tdirt\tplan_us\tstatus\n",log);
    int count=0,failed=0;
#ifndef __psp__
    if (!load_marks()) { fprintf(stderr,"Cannot load tags.raw\n"); failed=1; }
#endif
    if (!map_probe(&db,"map.bin") || !region_open_roads(&db)) failed=1;
    if (!failed) for (unsigned pair=0;pair<sizeof(trips)/sizeof(*trips);pair++) {
        Point a,b;
        Measurement results[8]={{0}};
        if (!map_project(&db,trips[pair][0],trips[pair][1],&a) ||
            !map_project(&db,trips[pair][2],trips[pair][3],&b)) { failed++; continue; }
        for (unsigned flags=0;flags<=7;flags++) {
            ++count;
            if (!check_trip(&db,log,pair,flags,a,b,results)) ++failed;
        }
    }
    region_close_roads(&db);
#ifndef __psp__
    free(marks);
#endif
    fclose(log);
    FILE *result=fopen(REPORT "routes-result.txt","w");
    if (result) {
        fprintf(result,"tests=%d failed=%d\n",count,failed);
        fclose(result);
    }
#ifdef __psp__
    sceKernelExitGame();
#endif
    return !count||failed;
}
