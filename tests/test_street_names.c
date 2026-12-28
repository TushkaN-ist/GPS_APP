#include "street_names.h"
#include "search.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

static void fixture(const char *file, int bad_offset)
{
    /* A deliberately non-phonetic English spelling and the legacy label. */
    const char pairs[]="ул. Лесная\0Forest Street\0улица Лесная\0Forest Street";
    uint32_t offsets[]={0,sizeof("ул. Лесная")+sizeof("Forest Street")};
    if (bad_offset) offsets[1]=0xffffffffu;
    unsigned char raw[sizeof(offsets)+sizeof(pairs)],packed[256];
    memcpy(raw,offsets,sizeof(offsets));
    memcpy(raw+sizeof(offsets),pairs,sizeof(pairs));
    uLongf len=sizeof(packed);
    assert(compress(packed,&len,raw,sizeof(raw))==Z_OK);
    FILE *f=fopen(file,"wb");
    assert(f);
    uint32_t n=1,entry[]={40,(uint32_t)len,sizeof(raw),2};
    char code[16]="en";
    fwrite("NAM1",1,4,f);
    fwrite(&n,4,1,f);
    fwrite(code,1,16,f);
    fwrite(entry,4,4,f);
    fwrite(packed,1,len,f);
    assert(!fclose(f));
}

int main(void)
{
    const char *path="build/tests/test-names.nam";
    fixture(path,0);
    lang_set("en");
    unsigned version=street_language_version();
    char out[128];
    street_name(path,"ул. Лесная",out,sizeof(out));
    assert(!strcmp(out,"Forest Street"));
    street_address(path,"улица Лесная, 12Б, Тольятти",out,sizeof(out));
    assert(!strcmp(out,"Forest Street, 12Б, Tolyatti"));
    street_address(path,"улица Лесная, 12 к1, Тольятти",out,sizeof(out));
    assert(!strcmp(out,"Forest Street, 12 к1, Tolyatti"));
    char strings[]="улица Лесная\0улица Фрунзе";
    Street streets[]={{.name=0},{.name=sizeof("улица Лесная")},{.first=0}};
    uint32_t ids[2];
    Picker s={.ids=ids,.book={.street_count=2,.streets=streets,.strings=strings}};
    strcpy(s.names_path,path);
    search_begin(&s);
    assert(s.latin);
    s.street_entry.x=5; /* F */
    search_type(&s,0);
    assert(s.count==2);
    assert(!strcmp(search_item(&s,0),"Forest Street"));
    assert(!strcmp(search_item(&s,1),"ulitsa Frunze"));
    assert(address_matches(&s.book,-1,"Forest Лес",ids)==1 && ids[0]==0);
    assert(address_matches(&s.book,-1,"лесная",ids)==1 && ids[0]==0);
    assert(address_matches(&s.book,-1,"FRUNZE",ids)==1 && ids[0]==1);
    lang_set("ru");
    search_language(&s);
    assert(!s.latin && !s.count && street_language_version()!=version);
    search_type(&s,1);
    assert(s.count==2 && !strcmp(search_item(&s,0),"улица Лесная"));
    assert(!strcmp(search_label(&s,"улица Лесная, 12Б, Тольятти"),"улица Лесная, 12Б, Тольятти"));
    address_aliases(&s.book,NULL,NULL);
    fixture(path,1);
    lang_set("en");
    street_name(path,"улица Лесная",out,sizeof(out));
    assert(!strcmp(out,"ulitsa Lesnaya")); /* malformed offsets */
    street_name("","улица Лесная",out,sizeof(out));
    assert(!strcmp(out,"ulitsa Lesnaya")); /* old atlas */
    remove(path);
    puts("Localized search, map aliases and dictionary recovery passed.");
    return 0;
}
