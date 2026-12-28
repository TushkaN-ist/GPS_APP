#include "places.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

static int counts(const Places *p)
{
    return p && (unsigned)p->recent_count<=RECENT_LIMIT &&
           (unsigned)p->favorite_count<=FAVORITE_LIMIT;
}

static int valid(const Place *v)
{
    return v && v->label[0] && memchr(v->label,0,sizeof(v->label)) &&
           memchr(v->city,0,sizeof(v->city)) &&
           fabs(v->point.lat)<=90 && fabs(v->point.lon)<=180;
}

static int find(const Place *list,int count,const Place *v)
{
    for (int i=0;i<count;i++) {
        if (strcmp(list[i].label,v->label)) continue;
        GeoPoint a=list[i].point, b=v->point;
        double dy=(a.lat-b.lat)*111320.0;
        if (fabs(dy)>2) continue;
        double dl=fabs(a.lon-b.lon);
        if (dl>180) dl=360-dl;
        double dx=dl*111320.0*cos((a.lat+b.lat)*0.008726646259971648);
        if (dx*dx+dy*dy<=4) return i;
    }
    return -1;
}

int places_remember(Places *p,const Place *v)
{
    if (!counts(p) || !valid(v)) return -1;
    int i=find(p->recent,p->recent_count,v);
    if (!i) return 0;
    Place copy=*v; /* v can point into the list being reordered. */
    if (i<0) {
        if (p->recent_count<RECENT_LIMIT) ++p->recent_count;
        i=p->recent_count-1;
    }
    memmove(p->recent+1,p->recent,i*sizeof(Place));
    p->recent[0]=copy;
    return 1;
}

int places_favorite(const Places *p,const Place *v)
{
    return counts(p) && valid(v) && find(p->favorites,p->favorite_count,v)>=0;
}

int places_toggle(Places *p,const Place *v)
{
    if (!counts(p) || !valid(v)) return -1;
    int i=find(p->favorites,p->favorite_count,v);
    if (i>=0) return places_remove(p,1,i);
    if (p->favorite_count==FAVORITE_LIMIT) return -1;
    p->favorites[p->favorite_count++]=*v;
    return 1;
}

int places_remove(Places *p,int favorites,int i)
{
    if (!counts(p)) return -1;
    Place *list=favorites ? p->favorites : p->recent;
    int *count=favorites ? &p->favorite_count : &p->recent_count;
    if (i<0 || i>=*count) return -1;
    --*count;
    memmove(list+i,list+i+1,(*count-i)*sizeof(Place));
    memset(list+*count,0,sizeof(Place));
    return 1;
}

int places_clear_recent(Places *p)
{
    if (!counts(p)) return -1;
    if (!p->recent_count) return 0;
    memset(p->recent,0,sizeof(p->recent));
    p->recent_count=0;
    return 1;
}

/* PLC1, two byte counts, recents then favorites, CRC32 over header and
   active records. Little-endian binary64 coordinates and zero-padded text. */
_Static_assert(sizeof(double)==8 && sizeof(Place)==208,"Unexpected PLC1 layout");

static void little(void *value,size_t size)
{
    const uint16_t one=1;
    if (*(const unsigned char *)&one) return;
    unsigned char *b=value;
    for (size_t i=0;i<size/2;i++) {
        unsigned char tmp=b[i];
        b[i]=b[size-1-i];
        b[size-1-i]=tmp;
    }
}

static void convert(Place *v)
{
    little(&v->point.lat,8);
    little(&v->point.lon,8);
}

enum { MISSING, BROKEN, GOOD };

/* A null output checks an existing file without allocating a second list. */
static int read_one(Places *p,const char *path,uint32_t *sum)
{
    FILE *f=fopen(path,"rb");
    if (!f) return MISSING;
    unsigned char h[6];
    uint32_t stored,crc;
    int result=BROKEN;
    if (fread(h,sizeof(h),1,f)!=1 || memcmp(h,"PLC1",4) ||
        h[4]>RECENT_LIMIT || h[5]>FAVORITE_LIMIT) goto done;
    crc=crc32(0,h,sizeof(h));
    for (int i=0;i<h[4]+h[5];i++) {
        Place v;
        if (fread(&v,sizeof(v),1,f)!=1) goto done;
        crc=crc32(crc,(const Bytef *)&v,sizeof(v));
        convert(&v);
        if (!valid(&v)) goto done;
        if (p) {
            if (i<h[4]) p->recent[i]=v;
            else p->favorites[i-h[4]]=v;
        }
    }
    if (fread(&stored,sizeof(stored),1,f)!=1 || fgetc(f)!=EOF || ferror(f)) goto done;
    little(&stored,sizeof(stored));
    if (stored!=crc) goto done;
    if (sum) *sum=crc;
    if (p) {
        p->recent_count=h[4];
        p->favorite_count=h[5];
    }
    result=GOOD;
done:
    fclose(f);
    return result;
}

static int write_all(const Places *p,FILE *f,uint32_t *sum)
{
    unsigned char h[6]={'P','L','C','1',p->recent_count,p->favorite_count};
    uint32_t crc=crc32(0,h,sizeof(h));
    if (fwrite(h,sizeof(h),1,f)!=1) return 0;
    for (int i=0;i<h[4]+h[5];i++) {
        const Place *v=i<h[4] ? &p->recent[i] : &p->favorites[i-h[4]];
        if (!valid(v)) return 0;
        Place out={.point=v->point};
        strcpy(out.label,v->label);
        strcpy(out.city,v->city);
        convert(&out);
        crc=crc32(crc,(const Bytef *)&out,sizeof(out));
        if (fwrite(&out,sizeof(out),1,f)!=1) return 0;
    }
    *sum=crc;
    little(&crc,sizeof(crc));
    return fwrite(&crc,sizeof(crc),1,f)==1;
}

static int companion(char *out,const char *path,const char *suffix)
{
    if (!path || !*path) return 0;
    int n=snprintf(out,MAP_PATH,"%s%s",path,suffix);
    return n>0 && n<MAP_PATH;
}

int places_load(Places *p,const char *path)
{
    if (!p) return 0;
    char backup[MAP_PATH];
    memset(p,0,sizeof(*p));
    if (!companion(backup,path,".bak")) return 0;
    if (read_one(p,path,NULL)==GOOD) return 1;
    memset(p,0,sizeof(*p));
    if (read_one(p,backup,NULL)==GOOD) return 1;
    memset(p,0,sizeof(*p));
    return 0;
}

int places_save(const Places *p,const char *path)
{
    char backup[MAP_PATH],temp[MAP_PATH];
    if (!counts(p) || !companion(backup,path,".bak") || !companion(temp,path,".tmp")) return 0;
    uint32_t sum,check;
    FILE *f=fopen(temp,"wb");
    if (!f) return 0;
    int written=write_all(p,f,&sum);
    if (fclose(f) || !written || read_one(NULL,temp,&check)!=GOOD || sum!=check) goto fail;

    /* FAT needs the old name free. Never replace a good backup with a
       damaged primary, and never publish an unverified temporary file. */
    int state=read_one(NULL,path,NULL);
    if (state==GOOD) {
        remove(backup);
        if (rename(path,backup)) goto fail;
    } else if (state==BROKEN && remove(path)) goto fail;
    if (!rename(temp,path)) return 1;
    if (state==GOOD) rename(backup,path);
fail:
    remove(temp);
    return 0;
}
