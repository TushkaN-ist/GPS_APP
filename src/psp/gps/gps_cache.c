#include "gps_cache.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

enum { PATH_CAP = 512, MAX_AGE = 24*60*60, PAYLOAD = 24, RECORD = PAYLOAD+4 };
enum { MISSING, IO_ERROR, BROKEN, GOOD };

static int valid_time(uint64_t utc)
{
    /* Zero denotes an unset clock. Reject negative time_t cast to unsigned
       and dates beyond the four-digit calendar. */
    return utc && utc <= UINT64_C(253402300799);
}

static int valid(const GpsSeed *s)
{
    return s && valid_time(s->utc) &&
           isfinite(s->lat) && fabsf(s->lat) <= 90 &&
           isfinite(s->lon) && fabsf(s->lon) <= 180 &&
           (s->lat != 0 || s->lon != 0) &&
           isfinite(s->altitude) && fabsf(s->altitude) <= 10000;
}

/* GSC1: three binary32 values, uint64 UTC and CRC32, little endian.
   Copy fields separately so neither ABI padding nor alignment matters. */
_Static_assert(sizeof(float)==4, "Expected binary32 GPS coordinates");

static void copy_le(void *dst, const void *src, size_t size)
{
    const uint16_t one = 1;
    if (*(const unsigned char *)&one) memcpy(dst,src,size);
    else {
        unsigned char *d = dst;
        const unsigned char *s = src;
        for (size_t i = 0; i < size; ++i) d[i] = s[size-1-i];
    }
}

static void encode(unsigned char buf[RECORD], const GpsSeed *s)
{
    memcpy(buf,"GSC1",4);
    copy_le(buf+4,&s->lat,4);
    copy_le(buf+8,&s->lon,4);
    copy_le(buf+12,&s->altitude,4);
    copy_le(buf+16,&s->utc,8);
    uint32_t sum = crc32(0,buf,PAYLOAD);
    copy_le(buf+PAYLOAD,&sum,4);
}

static int read_one(const char *path, GpsSeed *s)
{
    FILE *f = fopen(path,"rb");
    if (!f) return MISSING;
    unsigned char buf[RECORD+1];
    size_t n = fread(buf,1,sizeof(buf),f);
    int error = ferror(f);
    if (fclose(f) || error) return IO_ERROR;
    if (n != RECORD || memcmp(buf,"GSC1",4)) return BROKEN;

    uint32_t sum;
    copy_le(&sum,buf+PAYLOAD,4);
    if (sum != crc32(0,buf,PAYLOAD)) return BROKEN;
    copy_le(&s->lat,buf+4,4);
    copy_le(&s->lon,buf+8,4);
    copy_le(&s->altitude,buf+12,4);
    copy_le(&s->utc,buf+16,8);
    return valid(s) ? GOOD : BROKEN;
}

static int companion(char out[PATH_CAP], const char *path, const char suffix[5])
{
    if (!path || !*path) return 0;
    size_t n = strlen(path);
    if (n > PATH_CAP-5) return 0;
    memcpy(out,path,n);
    memcpy(out+n,suffix,5);
    return 1;
}

static void discard(const char *path)
{
    GpsSeed unused;
    int state = read_one(path,&unused);
    if (state == GOOD || state == BROKEN) remove(path);
}

int gps_cache_load(const char *path, uint64_t now, GpsSeed *out)
{
    if (!out) return 0;
    *out = (GpsSeed){0};
    char sidecar[PATH_CAP];
    if (!valid_time(now) || !companion(sidecar,path,".tmp")) return 0;
    /* A sleep or power cut can leave the staging file behind. */
    discard(sidecar);
    companion(sidecar,path,".bak");
    GpsSeed s;
    int state = read_one(path,&s);
    if (state == GOOD) discard(sidecar);
    else if (read_one(sidecar,&s) != GOOD) return 0;
    if (s.utc > now || now-s.utc > MAX_AGE) return 0;

    /* After interruption between renames the old record is still usable,
       even on read-only media. A .tmp file has never been committed. */
    if (state == MISSING || (state == BROKEN && !remove(path))) rename(sidecar,path);
    *out = s;
    return 1;
}

static int same(const GpsSeed *a, const GpsSeed *b)
{
    return a->utc == b->utc && a->lat == b->lat &&
           a->lon == b->lon && a->altitude == b->altitude;
}

int gps_cache_save(const char *path, const GpsSeed *seed)
{
    char backup[PATH_CAP], temp[PATH_CAP];
    if (!valid(seed) || !companion(backup,path,".bak") || !companion(temp,path,".tmp"))
        return 0;
    GpsSeed check;
    int state = read_one(path,&check);
    if (state == IO_ERROR) return 0;
    if (state == GOOD && same(&check,seed)) return 1;

    unsigned char buf[RECORD];
    encode(buf,seed);
    FILE *f = fopen(temp,"wb");
    if (!f) return 0;
    int written = fwrite(buf,1,RECORD,f) == RECORD && !ferror(f);
    if (fclose(f) || !written || read_one(temp,&check) != GOOD || !same(&check,seed))
        goto fail;

    /* FAT cannot replace an existing file in a single rename. Keep the
       verified old record reachable until the new one has been published. */
    if (state == GOOD) {
        remove(backup);
        if (rename(path,backup)) goto fail;
    } else if (state == BROKEN && remove(path)) goto fail;
    if (rename(temp,path)) {
        if (state == GOOD) rename(backup,path);
        goto fail;
    }
    remove(backup); /* One current seed, no retained previous positions. */
    return 1;
fail:
    remove(temp);
    return 0;
}
