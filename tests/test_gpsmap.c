/* Reproduce PSP 32-bit file positions and a logical offset above 4 GiB
   without allocating a large test fixture. Generate payload bytes on read. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>
#include <assert.h>
#include <string.h>
#include <zlib.h>
enum { N=4, DIR=80*N, PREFIX=48+DIR, CAP=1420*1024*1024-PREFIX };
static uint8_t bytes[4][PREFIX];
static unsigned index_now;
static unsigned size[4];
static long location;
static FILE *trial_open(const char *p, const char *m) {
    (void)m;
    index_now=strlen(p)>8 ? (unsigned)atoi(p+9)-1 : 0;
    assert(index_now<4);
    location=0;
    return tmpfile();
}
static size_t trial_read(void *p,size_t n,size_t cnt,FILE *f) {
    (void)f;
    size_t take=n*cnt;
    assert(location+take<=size[index_now]);
    if(location<PREFIX) {
        assert(location+take<=PREFIX);
        memcpy(p,bytes[index_now]+location,take);
    } else {
        for(size_t i=0;i<take;i++)
            ((uint8_t*)p)[i]=(uint8_t)(((uint64_t)index_now*CAP+location-PREFIX+i)%251);
    }
    location+=(long)take;
    return cnt;
}
static long trial_tell(FILE *f) {(void)f;return location;}
static int trial_seek(FILE *f,long n,int mode) {
    (void)f;
    location=n+(mode==SEEK_SET ? 0 : mode==SEEK_CUR ? location : (long)size[index_now]);
    assert(location>=0 && (unsigned long)location<=size[index_now]);
    return 0;
}
#define fopen trial_open
#define fread trial_read
#define fseek trial_seek
#define ftell trial_tell
#include "../src/psp/map/map_io.c"
#undef fopen
#undef fread
#undef fseek
#undef ftell
int main(void) {
    uint32_t lengths[]={INT32_MAX,INT32_MAX,31,400000000};
    uint64_t pos=0,offsets[N];
    for(int i=0;i<N;i++) {
        uint8_t *entry=bytes[0]+48+80*i;
        entry[0]='A'+i;
        memcpy(entry+64,&pos,8);
        memcpy(entry+72,lengths+i,4);
        offsets[i]=pos;
        pos+=lengths[i];
    }
    assert(offsets[3]>UINT32_MAX && pos>UINT32_MAX);
    for(unsigned i=0;i<4;i++) {
        uint32_t h[]={0x314d5047,48,i,4,0,1,2,3,N,crc32(0,bytes[0]+48,DIR),CAP,i==3?(uint32_t)(pos-(uint64_t)i*CAP):CAP};
        memcpy(bytes[i],h,48);size[i]=PREFIX+h[11];
        if(i) memcpy(bytes[i]+48,bytes[0]+48,DIR);
    }
    assert(mapio_check("x.gpsmap"));
    /* Wrong volume, ID mismatch, directory damage and truncation. */
    for (unsigned i=8;i<=48;i+=8) {
        bytes[2][i]^=1;
        assert(!mapio_check("x.gpsmap") && !bundles);
        bytes[2][i]^=1;
    }
    --size[3];
    assert(!mapio_check("x.gpsmap") && !bundles);
    ++size[3];
    assert(!mapio_open("x.gpsmap/missing") && !bundles);
    MapStream *a=mapio_open("x.gpsmap/A"), *d=mapio_open("x.gpsmap/D");
    assert(a && d);
    assert(!mapio_seek(a,0,SEEK_END) && mapio_tell(a)==INT32_MAX);
    assert(mapio_seek(a,1,SEEK_CUR) && mapio_seek(a,LONG_MIN,SEEK_END));
    assert(!mapio_seek(a,-1,SEEK_END) && mapio_getc(a)==(INT32_MAX-1)%251);
    assert(mapio_getc(d)==(int)(offsets[3]%251));
    uint8_t data[1024];
    uint64_t first=(uint64_t)3*CAP-512;
    assert(!mapio_seek(d,(long)(first-offsets[3]),SEEK_SET) && mapio_read(data,sizeof data,1,d)==1);
    for(size_t i=0;i<sizeof data;i++) assert(data[i]==(first+i)%251);
    assert(mapio_tell(a)==INT32_MAX);
    assert(mapio_getc(a)==EOF && !mapio_error(a));
    assert(!mapio_seek(a,0,SEEK_SET) && mapio_getc(a)==0);
    assert(mapio_getc(d)==(int)((first+sizeof data)%251));
    assert(!mapio_close(d) && !mapio_close(a) && !bundles);
    puts("Simulated >4 GiB archive, INT32_MAX section, crossing volume after 4 GiB OK");
}
