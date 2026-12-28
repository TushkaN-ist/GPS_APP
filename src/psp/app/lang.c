#include "lang.h"
#include "map.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The built-ins work even with a bare EBOOT. Extensions override English
   one message at a time, keeping just the active file in memory. */
typedef struct { const char *key,*ru,*en; } Translation;
static const Translation strings[TXT_COUNT]={
#define MSG(key, ru, en) [TXT_##key]={#key,ru,en},
#include "lang_strings.h"
#include "lang_gps.h"
#undef MSG
};

typedef struct { char code[PACK_CODE], name[48], path[48]; } Pack;
static Pack languages[PACK_LIMIT]={{"ru","Русский",""},{"en","English",""}};
static Pack voices[PACK_LIMIT];
static int language_count=2,voice_count,current;
static const char *custom[TXT_COUNT];
static char pool[32768];

int pack_code_valid(const char *code)
{
    if (!code || !*code) return 0;
    for (int i=0;i<PACK_CODE;++i) {
        char c=code[i];
        if (!c) return 1;
        if (!(c>='a' && c<='z') && !(c>='A' && c<='Z') &&
            !(c>='0' && c<='9') && c!='_' && c!='-') return 0;
    }
    return 0;
}

static int find(const Pack *list,int n,const char *code)
{
    for (int i=0;i<n;++i) if (!strcasecmp(list[i].code,code)) return i;
    return -1;
}

/* A file supplies the format string to snprintf. Require the exact sequence
   of known conversions, including precision, and reject any extra '%'. */
static int compatible(const char *base,const char *value)
{
    for (;;) {
        base=strchr(base,'%');
        value=strchr(value,'%');
        if (!base || !value) return base==value;
        const char *end=strpbrk(base+1,"sduXf");
        if (!end || strncmp(base,value,end-base+1)) return 0;
        value+=end-base+1;
        base=end+1;
    }
}

static int read_ini(Pack *p,int load)
{
    FILE *f=fopen(p->path,"rb");
    if (!f) return 0;
    char line[256];
    int found=0;
    size_t used=0;
    for (int row=0; row<1024 && fgets(line,sizeof(line),f); ++row) {
        if (!strchr(line,'\n') && !feof(f)) {
            int c;
            while ((c=fgetc(f))!=EOF && c!='\n') {}
            continue;
        }
        line[strcspn(line,"\r\n")]=0;
        char *key=line;
        if (!row && !strncmp(key,"\xef\xbb\xbf",3)) key+=3;
        if (*key=='#' || *key==';') continue;
        char *value=strchr(key,'=');
        if (!value) continue;
        *value++=0;
        size_t n=strlen(value)+1;
        if (n>144 || !map_valid_name(value,n)) continue;
        if (!strcmp(key,"NAME") && n<=sizeof(p->name)) {
            if (!load) memcpy(p->name,value,n);
            found=1;
            if (!load) break;
        }
        if (!load || used+n>sizeof(pool)) continue;
        for (int id=1;id<TXT_COUNT;++id) {
            if (strcmp(key,strings[id].key)) continue;
            if (compatible(strings[id].en,value)) {
                memcpy(pool+used,value,n);
                custom[id]=pool+used;
                used+=n;
            }
            break;
        }
    }
    int ok=found && !ferror(f);
    fclose(f);
    return ok;
}

static int by_code(const void *a,const void *b)
{
    return strcasecmp(((const Pack *)a)->code,((const Pack *)b)->code);
}

static void scan(const char *dir,const char *prefix,const char *suffix,
                 Pack *list,int *count,int (*probe)(const char *))
{
    DIR *d=opendir(dir);
    if (!d) return;
    struct dirent *entry;
    size_t start=strlen(prefix),ext=strlen(suffix);
    while (*count<PACK_LIMIT && (entry=readdir(d))) {
        const char *name=entry->d_name;
        size_t n=strlen(name);
        if (n<=start+ext || n>=start+ext+PACK_CODE ||
            strncasecmp(name,prefix,start) || strcasecmp(name+n-ext,suffix)) continue;
        Pack p={0};
        memcpy(p.code,name+start,n-start-ext);
        if (!pack_code_valid(p.code) || !strcasecmp(p.code,"auto") ||
            find(list,*count,p.code)>=0) continue;
        if (probe) {
            strcpy(p.path,name);
            if (!probe(p.path)) continue;
        } else {
            snprintf(p.path,sizeof(p.path),"languages/%.20s",name);
            if (!read_ini(&p,0)) continue;
        }
        list[(*count)++]=p;
    }
    closedir(d);
}

void packs_scan(int (*probe)(const char *))
{
    language_count=2;
    current=0;
    voice_count=1;
    strcpy(voices[0].code,"auto");
    scan("languages","",".ini",languages,&language_count,NULL);
    if (probe) scan(".","voice_",".bin",voices,&voice_count,probe);
    qsort(languages+2,language_count-2,sizeof(Pack),by_code);
    qsort(voices+1,voice_count-1,sizeof(Pack),by_code);
}

void pack_step(char code[PACK_CODE],int voice,int direction)
{
    if (!direction) return;
    const Pack *list=voice ? voices : languages;
    int count=voice ? voice_count : language_count;
    if (!count) return;
    int i=find(list,count,code);
    if (i<0) i=0;
    strcpy(code,list[(i+count+(direction>0?1:-1))%count].code);
}

const char *pack_name(const char *code)
{
    int i=find(languages,language_count,code);
    return i<0 ? code : languages[i].name;
}

const char *pack_path(const char *voice)
{
    int i=find(voices,voice_count,voice);
    return i>0 ? voices[i].path : NULL;
}

const char *pack_voice(const char *language,const char *choice)
{
    if (pack_path(choice)) return choice;
    if (pack_path(language)) return language;
    if (pack_path("ru")) return "ru";
    return voice_count>1 ? voices[1].code : "";
}

void lang_set(const char *code)
{
    int i=find(languages,language_count,code);
    if (i<0) i=0;
    if (i==current) return;
    if (i>=2) {
        memset(custom,0,sizeof(custom));
        if (!read_ini(&languages[i],1)) i=1;
    }
    current=i;
}

const char *lang_code(void) { return languages[current].code; }

const char *lang_text(Message key)
{
    if (key==TXT_NONE || (unsigned)key>=TXT_COUNT) return "";
    if (current>=2 && custom[key]) return custom[key];
    return current ? strings[key].en : strings[key].ru;
}

const char *lang_map(const char *original)
{
    if (current!=0) {
        for (int id=TXT_CITY_TLT;id<=TXT_REGION_ULY_SHORT;++id)
            if (!strcmp(original,strings[id].ru)) return lang_text((Message)id);
    }
    return original;
}

const char *lang_houses(unsigned count)
{
    if (current==0) {
        if (count%100>=11 && count%100<=14) return tr(HOUSES_MANY);
        if (count%10==1) return tr(HOUSE_ONE);
        if (count%10>=2 && count%10<=4) return tr(HOUSES_FEW);
    }
    return count==1 ? tr(HOUSE_ONE) : tr(HOUSES_MANY);
}
