#include "catalog.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* name.txt is optional. Reject a partial UTF-8 line instead of passing
   truncated text to the PSP font renderer. */
static void read_title(MapEntry *item, const Map *m)
{
    MapStream *f = map_file(m,"name.txt");
    if (!f) return;
    char line[sizeof(item->title)+6];
    if (mapio_gets(line,sizeof(line),f)) {
        char *name = line;
        if (!strncmp(name,"\xef\xbb\xbf",3)) name += 3;
        while (*name==' ' || *name=='\t') ++name;
        size_t n = strcspn(name,"\r\n");
        while (n && (name[n-1]==' ' || name[n-1]=='\t')) --n;
        name[n] = 0;
        if (n<sizeof(item->title) && map_valid_name(name,n+1))
            memcpy(item->title,name,n+1);
    }
    mapio_close(f);
}

/* Read only the shared prefix. The full index is validated on selection. */
static uint32_t house_count(const Map *m)
{
    MapStream *f = map_file(m,"addresses.bin");
    if (!f) return 0;
    struct {
        char magic[4];
        uint32_t streets,houses,bytes;
        double lat,lon,scale;
    } h;
    int ok = mapio_read(&h,sizeof(h),1,f)==1 && !memcmp(h.magic,m->regional?"ADR2":"ADR1",4)
             && h.lat==m->lat && h.lon==m->lon && h.scale==m->m_per_lon;
    mapio_close(f);
    return ok ? h.houses : 0;
}

static int inspect(MapEntry *entry, const char *folder)
{
    Map m;
    if (!map_probe(&m,entry->path)) {
        /* Missing descriptors are not catalog entries. Only retry failures:
           opening every valid descriptor twice is expensive on a Memory Stick. */
        MapStream *f=mapio_open(entry->path);
        if (!f) return 0;
        mapio_close(f);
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
        MapStream *f = map_file(&m,files[i]);
        if (!f) {
            entry->problem = missing[i];
            break;
        }
        mapio_close(f);
    }
    return 1;
}

static void append_entry(Catalog *c, const MapEntry *entry)
{
    if (c->count%8 == 0) {
        MapEntry *p = realloc(c->entries,(c->count+8)*sizeof(*p));
        if (!p) {
            c->incomplete = 1;
            return;
        }
        c->entries = p;
    }
    c->entries[c->count++]=*entry;
}

static void add(Catalog *c,const char *folder)
{
    MapEntry entry={0};
    int n=folder ? snprintf(entry.path,sizeof(entry.path),"maps/%s/map.bin",folder)
                 : snprintf(entry.path,sizeof(entry.path),"map.bin");
    if (n>=0 && n<MAP_PATH && inspect(&entry,folder ? folder : "map.bin"))
        append_entry(c,&entry);
}

/* A set of physical volumes is one archive. A geographic split, in contrast,
   supplies several selectable regions in the same archive. Keep the directory
   resident while checking names, address counts and the road profiles. */
static void add_archive(Catalog *c,const char *name)
{
    char path[MAP_PATH];
    if (strlen(name)+sizeof("maps//p01/winter/roads1.bin")>sizeof(path)) return;
    snprintf(path,sizeof(path),"maps/%s/map.bin",name);
    MapStream *pin=mapio_open(path);
    if (pin) add(c,name);
    else {
        snprintf(path,sizeof(path),"maps/%s/p01/map.bin",name);
        pin=mapio_open(path);
        if (!pin) {
            MapEntry problem={.problem=TXT_CHECK_GPSMAP};
            snprintf(problem.path,sizeof(problem.path),"maps/%s",name);
            snprintf(problem.title,sizeof(problem.title),"%s",
                     strlen(name)<sizeof(problem.title) && map_valid_name(name,strlen(name)+1) ? name : "GPS map");
            append_entry(c,&problem);
            return;
        }
        for (int i=1;i<=64 && !c->incomplete;i++) {
            char folder[MAP_PATH];
            snprintf(folder,sizeof(folder),"%s/p%02d",name,i);
            int before=c->count;
            add(c,folder);
            if (before==c->count) break;
        }
    }
    mapio_close(pin);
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
            if (!*s || *s=='.' || strpbrk(s,"/\\:")) continue;
            const char *dot=strrchr(s,'.');
            if (dot && !strcasecmp(dot,".gpsmap")) add_archive(c,s);
            else if (dot && (!strcasecmp(dot,".gpsdata") || !strcasecmp(dot,".gpspatch") ||
                     (dot-s>=8 && !strncasecmp(dot-8,".gpsdata.",9)))) continue;
            else if (!dot || dot-s<7 || strncasecmp(dot-7,".gpsmap.",8)) add(c,s);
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
