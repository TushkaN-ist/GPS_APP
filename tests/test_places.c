#include "places.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define FILE_NAME "build/tests/test_places_roundtrip.bin"

static Place house(int number)
{
    Place p={.point={53.5152,49.2672+number*0.0001},.city="Тольятти"};
    snprintf(p.label,sizeof(p.label),"ул. Фрунзе, %d",number);
    return p;
}

static void check_place(const Place *a,const Place *b)
{
    assert(!strcmp(a->label,b->label) && !strcmp(a->city,b->city));
    assert(fabs(a->point.lat-b->point.lat)<0.00001);
    assert(fabs(a->point.lon-b->point.lon)<0.00001);
}

static void identity(void)
{
    Places p={0};
    Place a=house(1), b=house(2), near=a, far=a, other=a;
    strcpy(near.city,"Самарская обл.");
    near.point.lon+=0.00002; /* About 1.3 m at the latitude of Tolyatti. */
    far.point.lat+=0.00003;
    strcpy(other.label,"Второй вход");
    assert(places_remember(&p,&a)==1 && places_remember(&p,&a)==0);
    assert(places_remember(&p,&b)==1 && places_remember(&p,&near)==1);
    assert(p.recent_count==2 && !strcmp(p.recent[0].label,a.label));
    check_place(&p.recent[1],&b);
    assert(places_remember(&p,&p.recent[1])==1);
    check_place(&p.recent[0],&b);
    assert(places_remember(&p,&far)==1 && places_remember(&p,&other)==1);
    assert(p.recent_count==4);
    assert(places_toggle(&p,&a)==1 && places_favorite(&p,&near)==1);
    assert(!places_favorite(&p,&far) && !places_favorite(&p,&other));
    assert(places_toggle(&p,&near)==1 && !p.favorite_count && p.recent_count==4);
}

static void corrupt(const char *path)
{
    FILE *f=fopen(path,"r+b");
    assert(f && !fseek(f,-1,SEEK_END));
    int byte=fgetc(f);
    assert(byte!=EOF && !fseek(f,-1,SEEK_END));
    assert(fputc(byte^1,f)!=EOF && !fclose(f));
}

static void clean(void)
{
    remove(FILE_NAME);
    remove(FILE_NAME ".bak");
    remove(FILE_NAME ".tmp");
}

int main(void)
{
    identity();
    clean();
    Places p={0}, loaded;
    assert(!places_load(&loaded,FILE_NAME) && !loaded.recent_count && !loaded.favorite_count);
    for (int i=1;i<=FAVORITE_LIMIT;i++) {
        Place value=house(i);
        assert(places_remember(&p,&value)==1 && places_toggle(&p,&value)==1);
    }
    Place extra=house(FAVORITE_LIMIT+1);
    assert(places_toggle(&p,&extra)==-1 && !places_favorite(&p,&extra));
    assert(places_save(&p,FILE_NAME)==1 && places_load(&loaded,FILE_NAME)==1);
    assert(loaded.recent_count==RECENT_LIMIT && loaded.favorite_count==FAVORITE_LIMIT);
    for (int i=0;i<FAVORITE_LIMIT;i++) {
        Place expected=house(FAVORITE_LIMIT-i);
        if (i<RECENT_LIMIT) check_place(&loaded.recent[i],&expected);
        assert(places_favorite(&loaded,&expected)==1);
        check_place(&loaded.favorites[i],&p.favorites[i]);
    }

    Place removed=loaded.favorites[1];
    assert(places_remove(&loaded,1,1)==1 && !places_favorite(&loaded,&removed));
    check_place(&loaded.favorites[1],&p.favorites[2]);
    assert(places_remove(&loaded,0,1)==1 && loaded.recent_count==RECENT_LIMIT-1);
    check_place(&loaded.recent[1],&p.recent[2]);
    assert(places_remove(&loaded,0,-1)==-1);
    assert(places_remove(&loaded,1,loaded.favorite_count)==-1);
    assert(places_clear_recent(&loaded)==1 && places_clear_recent(&loaded)==0);
    assert(places_save(&loaded,FILE_NAME)==1 && places_load(&loaded,FILE_NAME)==1);
    assert(!loaded.recent_count && loaded.favorite_count==FAVORITE_LIMIT-1);
    assert(!places_favorite(&loaded,&removed));

    /* A full list still permits unpinning, and the slot can be reused. */
    assert(places_toggle(&p,&removed)==1 && places_toggle(&p,&extra)==1);
    assert(places_favorite(&p,&extra) && !places_favorite(&p,&removed));
    corrupt(FILE_NAME);
    assert(places_load(&loaded,FILE_NAME)==1);
    assert(loaded.recent_count==RECENT_LIMIT && loaded.favorite_count==FAVORITE_LIMIT);
    assert(places_favorite(&loaded,&removed));
    corrupt(FILE_NAME ".bak");
    assert(places_load(&loaded,FILE_NAME)==0);
    assert(!loaded.recent_count && !loaded.favorite_count);
    clean();
    puts("Places tests passed.");
    return 0;
}
