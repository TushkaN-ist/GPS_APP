#include "street_names.h"
#include "lang.h"
#include "translit.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* NAM1 (little endian). Load just the chosen translations and, where needed,
   the common restoration of accents lost in old atlas glyph IDs. No file
   handle survives loading, including on suspend or a switch to another map. */
typedef struct {
    char code[16];
    uint32_t offset, packed, size, count;
} Entry;

typedef struct {
    uint32_t *offsets;
    const char *pool;
    uint32_t count;
} Dictionary;

enum { EXACT, BASE, GLYPHS, TABLES, LIMIT=2*1024*1024 };
static Dictionary dictionaries[TABLES];
static char current_path[MAP_PATH], language[PACK_CODE];
static unsigned version;

static void clear_tables(void)
{
    for (int i=0;i<TABLES;++i) {
        free(dictionaries[i].offsets);
        dictionaries[i]=(Dictionary){0};
    }
}

unsigned street_language_version(void)
{
    const char *code=lang_code();
    if (strcmp(language,code)) {
        strcpy(language,code);
        current_path[0]=0;
        ++version;
        clear_tables();
    }
    return version;
}

static int valid(const Dictionary *d,size_t size)
{
    /* Check every pair once so binary search may use ordinary strcmp. */
    size_t pos=0;
    for (uint32_t i=0;i<d->count;++i) {
        if (d->offsets[i]!=pos) return 0;
        for (int j=0;j<2;++j) {
            const char *end=memchr(d->pool+pos,0,size-pos);
            if (!end || end==d->pool+pos) return 0;
            pos=(size_t)(end-d->pool)+1;
        }
        if (i && strcmp(d->pool+d->offsets[i-1],d->pool+d->offsets[i])>=0) return 0;
    }
    return pos==size;
}

static void load(MapStream *f,const Entry *e,Dictionary *d)
{
    if (!e->count || e->size>LIMIT || e->count>e->size/8 ||
        !e->packed || e->packed>LIMIT || e->offset>0x7fffffffu-e->packed ||
        mapio_seek(f,(long)e->offset,SEEK_SET)) return;
    uint32_t *data=malloc(e->size);
    if (!data) return;
    unsigned char *packed=malloc(e->packed);
    uLongf bytes=e->size;
    int ok=packed && mapio_read(packed,1,e->packed,f)==e->packed &&
           uncompress((Bytef *)data,&bytes,packed,e->packed)==Z_OK && bytes==e->size;
    free(packed);
    Dictionary result={data,(const char *)(data+e->count),e->count};
    if (ok && valid(&result,e->size-e->count*4)) *d=result;
    else free(data);
}

static void select_names(const char *path)
{
    street_language_version();
    if (!path || strlen(path)>=sizeof(current_path)) path="";
    if (!strcmp(path,current_path)) return;
    clear_tables();
    strcpy(current_path,path);
    if (!*path) return;
    MapStream *f=mapio_open(path);
    if (!f) return;
    char code[PACK_CODE],base[PACK_CODE];
    strcpy(code,language);
    for (char *p=code;*p;++p) {
        if (*p=='_') *p='-';
        if (*p>='A' && *p<='Z') *p+='a'-'A';
    }
    strcpy(base,code);
    base[strcspn(base,"-")]=0;
    char magic[4];
    uint32_t count;
    Entry selected[TABLES]={0};
    if (mapio_read(magic,1,4,f)==4 && !memcmp(magic,"NAM1",4) &&
        mapio_read(&count,4,1,f)==1 && count<=2048) {
        for (uint32_t i=0;i<count;++i) {
            Entry item;
            if (mapio_read(&item,sizeof(item),1,f)!=1) break;
            if (!strncmp(item.code,code,16)) selected[EXACT]=item;
            else if (!strncmp(item.code,base,16)) selected[BASE]=item;
            else if (!strncmp(item.code,"*",16)) selected[GLYPHS]=item;
        }
        for (int i=0;i<TABLES;++i) load(f,&selected[i],&dictionaries[i]);
    }
    mapio_close(f);
}

static const char *lookup(int table,const char *key)
{
    const Dictionary *d=&dictionaries[table];
    uint32_t lo=0,hi=d->count;
    while (lo<hi) {
        uint32_t mid=lo+(hi-lo)/2;
        const char *s=d->pool+d->offsets[mid];
        int cmp=strcmp(s,key);
        if (!cmp) return s+strlen(s)+1;
        if (cmp<0) lo=mid+1;
        else hi=mid;
    }
    return NULL;
}

static void copy_text(char *out,size_t cap,const char *src)
{
    if (!cap) return;
    size_t n=strlen(src);
    if (n>=cap) {
        n=cap-1;
        while (n && (src[n]&0xc0)==0x80) --n;
    }
    memcpy(out,src,n);
    out[n]=0;
}

static void localize(const char *src,char *out,size_t cap)
{
    const char *name=lookup(EXACT,src);
    if (!name) name=lookup(BASE,src);
    if (name) copy_text(out,cap,name);
    else if (!strcmp(language,"ru") && ((unsigned char)src[0]==0xd0 || (unsigned char)src[0]==0xd1))
        copy_text(out,cap,src);
    else {
        translit_name(out,cap,src,language);
        if (cap && !*out && *src) copy_text(out,cap,src);
    }
}

void street_name(const char *path,const char *original,char *out,size_t cap)
{
    select_names(path);
    localize(original,out,cap);
}

void street_map_name(const Map *map,const char *original,char *out,size_t cap)
{
    char path[MAP_PATH];
    select_names(map_path(map,"tiles.nam",path) ? path : "");
    const char *full=lookup(GLYPHS,original);
    localize(full ? full : original,out,cap);
}

/* Match the building suffixes kept by src/maps/csharp/Addresses.cs. A number in
   "8 Марта" or "1-я улица" is part of a name and must not hide that name. */
static int house_part(const char *s)
{
    if (!strncmp(s,"вл",strlen("вл")) || !strncmp(s,"блок",strlen("блок")))
        return strpbrk(s,"0123456789")!=NULL;
    if (*s<'0' || *s>'9') return 0;
    const char *suffix=strchr(s,' ');
    if (!suffix) return 1;
    ++suffix;
    return !strncmp(suffix,"к",strlen("к")) || !strncmp(suffix,"с",strlen("с")) ||
           !strncmp(suffix,"лит",strlen("лит")) || !strncmp(suffix,"блок",strlen("блок")) ||
           !strncmp(suffix,"вл",strlen("вл"));
}

/* History and route labels have the form "street[, number][, town]".
   Preserve literal house suffixes such as 12Б and 7к1. */
void street_address(const char *path,const char *original,char *out,size_t cap)
{
    if (!cap) return;
    select_names(path);
    const char *p=original;
    while (1) {
        const char *end=strstr(p,", ");
        char part[256];
        size_t len=end ? (size_t)(end-p) : strlen(p);
        if (len>=sizeof(part)) len=sizeof(part)-1;
        memcpy(part,p,len);
        part[len]=0;
        if (p!=original && house_part(part))
            copy_text(out,cap,part);
        else localize(part,out,cap);
        size_t n=strlen(out);
        if (!end || cap<=n+3) return;
        out[n]=',';
        out[n+1]=' ';
        out+=n+2;
        cap-=n+2;
        p=end+2;
    }
}
