#include "map_io.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum { HEADER=48, RECORD=80, NAME=64, MAX_RECORDS=2048, MAX_VOLUMES=128 };

typedef struct Bundle {
    struct Bundle *next;
    char *path;                 /* Room for the .002 .. .128 suffix. */
    size_t length;
    FILE *file;
    long physical;
    unsigned references, volume, volumes, entries;
    uint32_t begin, capacity, last;
    const uint8_t **index;
    uint8_t header[HEADER], directory[];
} Bundle;

struct MapStream {
    FILE *plain;
    Bundle *bundle;
    uint64_t offset;
    uint32_t length, position;
    int error;
};

static Bundle *bundles;

/* Decode the on-disk fields explicitly, including potentially unaligned
   section offsets. Only the logical concatenation can exceed INT32_MAX. */
static uint32_t u32le(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

static uint64_t section_offset(const uint8_t *entry)
{
    return u32le(entry+64) | (uint64_t)u32le(entry+68)<<32;
}

static unsigned char lower(unsigned char c)
{
    return c>='A' && c<='Z' ? c+('a'-'A') : c;
}

static int equal_n(const char *a, const char *b, size_t n)
{
    for (size_t i=0; i<n; ++i) {
        if (lower(a[i])!=lower(b[i])) return 0;
        if (!a[i]) break;
    }
    return 1;
}

static int valid_name(const uint8_t *name)
{
    unsigned start=0;
    for (unsigned i=0;i<NAME;++i) {
        if (!name[i] || name[i]=='/') {
            if (i==start || (i==start+1 && name[start]=='.')) return 0;
            if (!name[i]) {
                for (++i;i<NAME;++i) if (name[i]) return 0;
                return 1;
            }
            start=i+1;
        } else if (name[i]<32 || name[i]>126 || name[i]=='\\' || name[i]==':' ||
                   (i && name[i-1]=='.' && name[i]=='.')) return 0;
    }
    return 0; /* Not NUL-terminated. */
}

static int by_name(const void *left, const void *right)
{
    const uint8_t *a=*(const uint8_t *const *)left;
    const uint8_t *b=*(const uint8_t *const *)right;
    while (*a && lower(*a)==lower(*b)) { ++a; ++b; }
    return (int)lower(*a)-(int)lower(*b);
}

static int directory_valid(Bundle *b)
{
    if (crc32(0,b->directory,b->entries*RECORD)!=u32le(b->header+36)) return 0;
    uint64_t size=0;
    for (unsigned i=0;i<b->entries;++i) {
        const uint8_t *e=b->directory+i*RECORD;
        uint32_t bytes=u32le(e+72);
        if (!valid_name(e) || !bytes || bytes>INT32_MAX || section_offset(e)!=size) return 0;
        b->index[i]=e;
        size+=bytes;
    }
    qsort(b->index,b->entries,sizeof(*b->index),by_name);
    for (unsigned i=1;i<b->entries;++i)
        if (!by_name(b->index+i-1,b->index+i)) return 0;
    uint64_t previous=(uint64_t)(b->volumes-1)*b->capacity;
    if (size<=previous || size>previous+b->capacity) return 0;
    b->last=(uint32_t)(size-previous);
    return 1;
}

static int volume_size(Bundle *b, const uint8_t *header, unsigned volume)
{
    uint32_t payload=volume+1==b->volumes ? b->last : b->capacity;
    return u32le(header+44)==payload && !fseek(b->file,0,SEEK_END) &&
           ftell(b->file)==(long)(b->begin+payload);
}

/* Close the previous volume first, even during validation. On later disk
   switches recheck the set ID, index, directory CRC field and file size. */
static int select_volume(Bundle *b, unsigned volume, int verify_directory)
{
    if (b->file && b->volume==volume) return 1;
    if (b->file) fclose(b->file);
    b->physical=-1;
    if (volume) snprintf(b->path+b->length,5,".%03u",volume+1);
    b->file=fopen(b->path,"rb");
    b->path[b->length]=0;
    if (!b->file) return 0;
    uint8_t h[HEADER];
    if (fread(h,1,HEADER,b->file)!=HEADER || memcmp(h,b->header,8) ||
        u32le(h+8)!=volume || memcmp(h+12,b->header+12,32)) goto fail;
    if (verify_directory) {
        uint8_t buf[8*RECORD];
        for (unsigned i=0;i<b->entries*RECORD;) {
            unsigned n=b->entries*RECORD-i;
            if (n>sizeof(buf)) n=sizeof(buf);
            if (fread(buf,1,n,b->file)!=n || memcmp(buf,b->directory+i,n)) goto fail;
            i+=n;
        }
    }
    if (!volume_size(b,h,volume)) goto fail;
    b->volume=volume;
    return 1;
fail:
    fclose(b->file);
    b->file=NULL;
    return 0;
}

static Bundle *acquire(const char *path, size_t len)
{
    if (!len || len>SIZE_MAX-5) return NULL;
    for (Bundle *b=bundles;b;b=b->next) {
        if (b->length!=len) continue;
#if defined(__psp__) || defined(_WIN32)
        if (equal_n(b->path,path,len)) {
#else
        if (!memcmp(b->path,path,len)) {
#endif
            ++b->references;
            return b;
        }
    }
    char *first=malloc(len+5);
    if (!first) return NULL;
    memcpy(first,path,len);
    first[len]=0;
    FILE *f=fopen(first,"rb");
    uint8_t h[HEADER];
    Bundle *b=NULL;
    if (!f || fread(h,1,HEADER,f)!=HEADER || memcmp(h,"GPM1",4) ||
        u32le(h+4)!=HEADER || u32le(h+8)) goto fail;
    uint32_t entries=u32le(h+32), volumes=u32le(h+12), capacity=u32le(h+40);
    if (!entries || entries>MAX_RECORDS || !volumes || volumes>MAX_VOLUMES ||
        !capacity || capacity>INT32_MAX-HEADER-entries*RECORD) goto fail;
    b=calloc(1,sizeof(*b)+entries*RECORD);
    if (!b) goto fail;
    b->path=first;
    b->length=len;
    b->file=f;
    b->physical=-1;
    b->references=1;
    b->volumes=volumes;
    b->entries=entries;
    b->begin=HEADER+entries*RECORD;
    b->capacity=capacity;
    b->index=malloc(entries*sizeof(*b->index));
    memcpy(b->header,h,HEADER);
    if (!b->index || fread(b->directory,RECORD,entries,f)!=entries ||
        !directory_valid(b) || !volume_size(b,h,0)) goto fail;
    for (unsigned i=1;i<volumes;++i)
        if (!select_volume(b,i,1)) goto fail;
    b->next=bundles;
    bundles=b;
    return b;
fail:
    if (b) {
        f=b->file;
        free(b->index);
    }
    if (f) fclose(f);
    free(first);
    free(b);
    return NULL;
}

static int release(Bundle *b)
{
    if (--b->references) return 0;
    Bundle **link=&bundles;
    while (*link!=b) link=&(*link)->next;
    *link=b->next;
    int result=b->file ? fclose(b->file) : 0;
    free(b->path);
    free(b->index);
    free(b);
    return result;
}

int mapio_check(const char *first)
{
    Bundle *b=first ? acquire(first,strlen(first)) : NULL;
    return b && !release(b);
}

MapStream *mapio_wrap(FILE *file)
{
    if (!file) return NULL;
    MapStream *s=calloc(1,sizeof(*s));
    if (s) s->plain=file;
    else fclose(file);
    return s;
}

int mapio_packed(const MapStream *s) { return s && s->bundle; }

static const char *separator(const char *path,const char *extension,size_t n)
{
    while ((path=strchr(path,'.')) && !equal_n(path,extension,n)) ++path;
    return path;
}

int mapio_sibling(const char *dir,const char *suffix,const char *name,char *out,size_t cap)
{
    const char *dot=separator(dir,".gpsmap/",8);
    if (!dot) return 0;
    int n=snprintf(out,cap,"%.*s%s%s%s",(int)(dot-dir),dir,suffix,name ? dot+8 : "",name ? name : "");
    return n>0 && (size_t)n<cap;
}

MapStream *mapio_open(const char *path)
{
    if (!path) return NULL;
    const char *suffix=separator(path,".gpsmap/",8);
    size_t skip=8;
    if (!suffix) { suffix=separator(path,".gpsdata/",9); skip=9; }
    if (!suffix) return mapio_wrap(fopen(path,"rb"));
    const char *name=suffix+skip;
    if (!*name) return NULL;
    Bundle *b=acquire(path,(size_t)(name-path)-1);
    if (!b) return NULL;
    const uint8_t *key=(const uint8_t*)name;
    const uint8_t **entry=bsearch(&key,b->index,b->entries,sizeof(*b->index),by_name);
    MapStream *s=entry ? calloc(1,sizeof(*s)) : NULL;
    if (!s) { release(b); return NULL; }
    s->bundle=b;
    s->offset=section_offset(*entry);
    s->length=u32le(*entry+72);
    return s;
}

size_t mapio_read(void *dest, size_t bytes, size_t count, MapStream *s)
{
    if (!s || !bytes || !count) return 0;
    if (!dest || count>SIZE_MAX/bytes) { s->error=1; return 0; }
    if (s->plain) return fread(dest,bytes,count,s->plain);
    Bundle *b=s->bundle;
    size_t want=bytes*count, done=0;
    if (want>s->length-s->position) want=s->length-s->position;
    while (done<want) {
        uint64_t pos=s->offset+s->position;
        unsigned volume=b->volumes==1 ? 0 : (unsigned)(pos/b->capacity);
        uint32_t within=(uint32_t)(pos-(uint64_t)volume*b->capacity);
        long offset=(long)(b->begin+within);
        size_t n=b->capacity-within;
        if (n>want-done) n=want-done;
        if (!select_volume(b,volume,0) ||
            (b->physical!=offset && fseek(b->file,offset,SEEK_SET))) break;
        size_t got=fread((uint8_t*)dest+done,1,n,b->file);
        done+=got;
        s->position+=(uint32_t)got;
        if (got!=n) break;
        b->physical=offset+(long)n;
    }
    if (done<want) {
        s->error=1;
        b->physical=-1;
        if (b->file) clearerr(b->file);
    }
    return done/bytes;
}

int mapio_seek(MapStream *s, long offset, int origin)
{
    if (!s) return -1;
    if (s->plain) return fseek(s->plain,offset,origin);
    long base;
    switch (origin) {
    case SEEK_SET: base=0; break;
    case SEEK_CUR: base=(long)s->position; break;
    case SEEK_END: base=(long)s->length; break;
    default: return -1;
    }
    if (offset < -base || offset > (long)s->length-base) return -1;
    s->position=(uint32_t)(base+offset);
    return 0;
}

long mapio_tell(MapStream *s)
{
    if (!s) return -1;
    return s->plain ? ftell(s->plain) : (long)s->position;
}

int mapio_getc(MapStream *s)
{
    if (s && s->plain) return fgetc(s->plain);
    uint8_t c;
    return mapio_read(&c,1,1,s) ? c : EOF;
}

char *mapio_gets(char *dest, int size, MapStream *s)
{
    if (!dest || size<=0 || !s) return NULL;
    if (s->plain) return fgets(dest,size,s->plain);
    int n=0;
    while (n<size-1) {
        int c=mapio_getc(s);
        if (c==EOF) {
            if (!n || s->error) return NULL;
            break;
        }
        dest[n++]=(char)c;
        if (c=='\n') break;
    }
    dest[n]=0;
    return dest;
}

int mapio_error(MapStream *s)
{
    return !s || s->error || (s->plain && ferror(s->plain));
}

int mapio_close(MapStream *s)
{
    if (!s) return EOF;
    int result=s->plain ? fclose(s->plain) : release(s->bundle);
    free(s);
    return result;
}
