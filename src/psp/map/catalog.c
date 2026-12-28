#include "catalog.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>

/* name.txt is optional. Reject a partial UTF-8 line instead of passing
   truncated text to the PSP font renderer. */
static void read_title(MapEntry *item, const Map *m)
{
    FILE *f = map_file(m,"name.txt");
    if (!f) return;
    char line[sizeof(item->title)+6];
    if (fgets(line,sizeof(line),f)) {
        char *name = line;
        if (!strncmp(name,"\xef\xbb\xbf",3)) name += 3;
        while (*name==' ' || *name=='\t') ++name;
        size_t n = strcspn(name,"\r\n");
        while (n && (name[n-1]==' ' || name[n-1]=='\t')) --n;
        name[n] = 0;
        if (n<sizeof(item->title) && map_valid_name(name,n+1))
            memcpy(item->title,name,n+1);
    }
    fclose(f);
}

/* Read only the shared prefix. The full index is validated on selection. */
static uint32_t house_count(const Map *m)
{
    FILE *f = map_file(m,"addresses.bin");
    if (!f) return 0;
    struct {
        char magic[4];
        uint32_t streets,houses,bytes;
        double lat,lon,scale;
    } h;
    int ok = fread(&h,sizeof(h),1,f)==1 && !memcmp(h.magic,m->regional?"ADR2":"ADR1",4)
             && h.lat==m->lat && h.lon==m->lon && h.scale==m->m_per_lon;
    fclose(f);
    return ok ? h.houses : 0;
}

static int inspect(MapEntry *entry, const char *folder)
{
    Map m;
    if (!map_probe(&m,entry->path)) {
        /* Missing descriptors are not catalog entries. Only retry failures:
           opening every valid descriptor twice is expensive on a Memory Stick. */
        FILE *f=fopen(entry->path,"rb");
        if (!f) return 0;
        fclose(f);
        entry->problem = TXT_CHECK_MAP;
        const char *fallback = map_valid_name(folder,strlen(folder)+1) &&
                               strlen(folder)<sizeof(entry->title) ? folder : "Map";
        strcpy(entry->title,fallback);
        return 1;
    }
    entry->regional = m.regional;
    /* Maps on a shared atlas have the same projection but different starts. */
    entry->start = map_coordinates(&m,m.demo[0]);
    strcpy(entry->title,m.city);
    read_title(entry,&m);
    entry->houses = house_count(&m);
    if (!m.regional) return 1;
    const char *files[] = {"tiles.bin","roads1.bin","roads2.bin","roads4.bin"};
    const Message missing[] = {TXT_NO_TILES,TXT_NO_ROADS1,TXT_NO_ROADS2,TXT_NO_ROADS4};
    for (unsigned i=0;i<4;i++) {
        FILE *f = map_file(&m,files[i]);
        if (!f) {
            entry->problem = missing[i];
            break;
        }
        fclose(f);
    }
    return 1;
}

static void add(Catalog *c, const char *folder)
{
    MapEntry entry={0};
    int n = folder ? snprintf(entry.path,sizeof(entry.path),"maps/%s/map.bin",folder)
                   : snprintf(entry.path,sizeof(entry.path),"map.bin");
    if (n<0 || n>=MAP_PATH || !inspect(&entry,folder ? folder : "map.bin")) return;
    if (c->count%8 == 0) {
        MapEntry *p = realloc(c->entries,(c->count+8)*sizeof(*p));
        if (!p) {
            c->incomplete = 1;
            return;
        }
        c->entries = p;
    }
    c->entries[c->count++]=entry;
}

static int by_name(const void *p, const void *q)
{
    const MapEntry *a=p, *b=q;
    if (!!a->problem != !!b->problem) return a->problem ? 1 : -1;
    int order = strcmp(a->title,b->title);
    return order ? order : strcmp(a->path,b->path);
}

void catalog_free(Catalog *c)
{
    free(c->entries);
    *c = (Catalog){.active=-1};
}

void catalog_scan(Catalog *c, const char *active_path)
{
    catalog_free(c);
    add(c,NULL);
    DIR *dir = opendir("maps");
    if (dir) {
        struct dirent *d;
        while (!c->incomplete && (d=readdir(dir))) {
            const char *s = d->d_name;
            if (*s && *s!='.' && !strpbrk(s,"/\\:")) add(c,s);
        }
        closedir(dir);
    }
    if (c->count>1) qsort(c->entries,c->count,sizeof(*c->entries),by_name);
    for (int i=0;active_path && i<c->count;++i)
        if (!strcmp(c->entries[i].path,active_path)) c->active=c->selected=i;
}

void catalog_move(Catalog *c, int step)
{
    if (c->count) c->selected=(c->selected+step%c->count+c->count)%c->count;
}
