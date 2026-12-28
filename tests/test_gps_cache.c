#include "gps_cache.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define CACHE "build/tests/gps-cache-test.bin"
#define TMP CACHE ".tmp"
#define BAK CACHE ".bak"

static const GpsSeed a = {53.51f,49.41f,133.25f,UINT64_C(1790000000)};
static const GpsSeed b = {-33.87f,151.21f,-3.5f,UINT64_C(1790000100)};

static void clean(void)
{
    remove(CACHE);
    remove(TMP);
    remove(BAK);
}

static void expect(const GpsSeed *s, uint64_t now)
{
    GpsSeed result;
    assert(gps_cache_load(CACHE,now,&result));
    assert(result.lat == s->lat && result.lon == s->lon &&
           result.altitude == s->altitude && result.utc == s->utc);
}

static void reject(uint64_t now)
{
    GpsSeed result = b;
    assert(!gps_cache_load(CACHE,now,&result));
    assert(!result.lat && !result.lon && !result.altitude && !result.utc);
}

static void put(const char *path, const unsigned char *data, size_t size)
{
    FILE *f = fopen(path,"wb");
    assert(f && fwrite(data,1,size,f) == size && !fclose(f));
}

static void bounds(void)
{
    clean();
    reject(a.utc);
    assert(!gps_cache_save(NULL,&a) && !gps_cache_save("",&a));
    assert(!gps_cache_save(CACHE,NULL));
    assert(!gps_cache_load(NULL,a.utc,NULL) && !gps_cache_load("",a.utc,NULL));
    char long_path[520];
    memset(long_path,'a',sizeof(long_path)-1);
    long_path[sizeof(long_path)-1] = 0;
    GpsSeed v;
    assert(!gps_cache_save(long_path,&a) && !gps_cache_load(long_path,a.utc,&v));
    assert(!gps_cache_load(NULL,a.utc,&v) && !gps_cache_load(CACHE,a.utc,NULL));

    assert(gps_cache_save(CACHE,&a));
    expect(&a,a.utc);
    expect(&a,a.utc+86400);
    reject(0);
    reject(a.utc-1);
    reject(a.utc+86401);
    reject(UINT64_MAX);

    const GpsSeed bad[] = {
        {90.01f,0,0,a.utc}, {-90.01f,0,0,a.utc}, {0,180.01f,0,a.utc},
        {0,-180.01f,0,a.utc}, {0,-0.0f,0,a.utc}, {0,1,10001,a.utc},
        {0,1,-10001,a.utc}, {NAN,1,0,a.utc}, {1,NAN,0,a.utc},
        {1,1,NAN,a.utc}, {INFINITY,1,0,a.utc}, {1,-INFINITY,0,a.utc},
        {1,1,INFINITY,a.utc}, {1,1,0,0}, {1,1,0,UINT64_MAX},
        {1,1,0,UINT64_C(253402300800)}
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
        assert(!gps_cache_save(CACHE,&bad[i]));
        expect(&a,a.utc);
    }
    const GpsSeed good[] = {
        {-90,0,-10000,a.utc}, {90,0,10000,a.utc}, {0,180,0,a.utc},
        {0,-180,0,UINT64_C(4300000000)}
    };
    for (unsigned i = 0; i < sizeof(good)/sizeof(*good); ++i) {
        assert(gps_cache_save(CACHE,&good[i]));
        expect(&good[i],good[i].utc);
        assert(!fopen(TMP,"rb") && !fopen(BAK,"rb"));
    }
}

static void corruption(void)
{
    clean();
    assert(gps_cache_save(CACHE,&a));
    unsigned char data[29] = {0};
    FILE *f = fopen(CACHE,"rb");
    assert(f && fread(data,1,sizeof(data),f)==28 && !ferror(f) && !fclose(f));
    assert(!memcmp(data,"GSC1",4));
    for (size_t i = 0; i < 28; ++i) {
        put(CACHE,data,i);
        reject(a.utc);
        data[i] ^= 1;
        put(CACHE,data,28);
        reject(a.utc);
        data[i] ^= 1;
    }
    put(CACHE,data,sizeof(data));
    reject(a.utc);

    /* A valid CRC cannot legitimize an out-of-range latitude. */
    memcpy(data+4,"\x00\x00\xb6\x42",4); /* binary32 91.0 */
    uint32_t sum = crc32(0,data,24);
    for (unsigned i = 0; i < 4; ++i) data[24+i] = (unsigned char)(sum >> (8*i));
    put(CACHE,data,28);
    reject(a.utc);
    assert(gps_cache_save(CACHE,&b));
    expect(&b,b.utc);
}

static void recovery(void)
{
    clean();
    assert(gps_cache_save(CACHE,&b));
    assert(!rename(CACHE,TMP));
    reject(b.utc); /* A complete but unpublished temporary file. */
    assert(!fopen(TMP,"rb"));
    assert(gps_cache_save(CACHE,&b));
    assert(!rename(CACHE,BAK));
    expect(&b,b.utc);
    assert(!fopen(BAK,"rb"));
    expect(&b,b.utc);

    /* Power lost after rotating the old file, before publishing the next. */
    assert(gps_cache_save(CACHE,&a));
    assert(!rename(CACHE,BAK));
    put(TMP,(const unsigned char *)"GSC1",4);
    expect(&a,b.utc);
    assert(!rename(CACHE,BAK));
    put(CACHE,(const unsigned char *)"broken",6);
    expect(&a,b.utc);
    assert(!fopen(BAK,"rb"));
    assert(gps_cache_save(CACHE,&b));
    assert(gps_cache_save(CACHE,&b));
    expect(&b,b.utc);
    assert(!fopen(TMP,"rb") && !fopen(BAK,"rb"));
    /* Publication succeeded but cleanup was interrupted. */
    assert(!rename(CACHE,BAK));
    assert(gps_cache_save(TMP,&a));
    assert(!rename(TMP,CACHE));
    expect(&a,b.utc);
    assert(!fopen(BAK,"rb"));
    assert(gps_cache_save(CACHE,&b));
    assert(!rename(CACHE,BAK));
    reject(b.utc+86401);
    reject(b.utc-1);
    assert(gps_cache_save(CACHE,&a));
    expect(&a,a.utc);
    assert(!fopen(BAK,"rb"));
}

static void write_failure(void)
{
    clean();
    assert(gps_cache_save(CACHE,&a));
    /* Block opening the staging file. The primary must remain usable. */
#ifdef _WIN32
    assert(!_mkdir(TMP));
#else
    assert(!mkdir(TMP,0700));
#endif
    assert(!gps_cache_save(CACHE,&b));
    expect(&a,b.utc);
#ifdef _WIN32
    assert(!_rmdir(TMP));
    /* Windows also prevents renaming a file while this handle is open. */
    FILE *locked = fopen(CACHE,"rb");
    assert(locked && !gps_cache_save(CACHE,&b) && !fclose(locked));
    assert(!fopen(TMP,"rb"));
    expect(&a,b.utc);
#else
    assert(!rmdir(TMP));
#endif
    assert(gps_cache_save(CACHE,&b));
    expect(&b,b.utc);
    clean();
}

int main(void)
{
    bounds();
    corruption();
    recovery();
    write_failure();
    puts("GPS cache tests passed.");
    return 0;
}
