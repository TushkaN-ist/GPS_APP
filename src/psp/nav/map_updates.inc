/* Read the small, optional text layer once when opening or resuming a map.
   Keep the dates, not a remembered "closed" bit: the next route query can
   run on another day or at a different user-selected departure date. */
enum { MAX_MAP_RULES=16, MAX_PATCH_BYTES=8192 };

typedef struct {
    unsigned from,until;
    RoadClosure road;
} RoadRule;
typedef struct {
    unsigned from,until;
    LineClosure line;
} LineRule;
struct MapChanges {
    RoadRule roads[MAX_MAP_RULES];
    LineRule lines[MAX_MAP_RULES];
    unsigned road_count,line_count;
};

static char *rule_field(char **cursor)
{
    char *start=*cursor+strspn(*cursor," \t\r\n");
    if (!*start || *start=='#') return NULL;
    *cursor=start+strcspn(start," \t\r\n");
    if (**cursor) *(*cursor)++=0;
    return start;
}

static int rule_date(const char *text,unsigned *value)
{
    if (!text || strlen(text)!=8 || strspn(text,"0123456789")!=8) return 0;
    *value=(unsigned)strtoul(text,NULL,10);
    return map_day(*value)>=0;
}

static int rule_decimal(const char *text,double *value)
{
    if (!text || text[strspn(text,"-.0123456789")]) return 0;
    char *end;
    *value=strtod(text,&end);
    return end!=text && !*end && isfinite(*value);
}

static void parse_map_rule(const Map *m,struct MapChanges *changes,char *line)
{
    unsigned from,until;
    if (!rule_date(rule_field(&line),&from) || !rule_date(rule_field(&line),&until) ||
        from>until) return;
    char *type=rule_field(&line);
    char *arg=rule_field(&line);
    if (!type || !arg) return;
    unsigned modes=!strcmp(type,"car") ? CAR : !strcmp(type,"foot") ? FOOT :
                   !strcmp(type,"bike") ? BIKE : !strcmp(type,"road") ? CAR|FOOT|BIKE : 0;
    if (modes) {
        double lat,lon;
        Point point;
        if (changes->road_count==MAX_MAP_RULES || !rule_decimal(arg,&lat) ||
            !rule_decimal(rule_field(&line),&lon) || !map_project(m,lat,lon,&point)) return;
        char *metres=rule_field(&line);
        if (!metres || strlen(metres)>4 || metres[strspn(metres,"0123456789")] ||
            rule_field(&line)) return;
        unsigned r=(unsigned)strtoul(metres,NULL,10);
        if (r && r<=2000)
            changes->roads[changes->road_count++]=(RoadRule){from,until,{point,r,modes}};
        return;
    }
    static const char *const kinds[]={"metro","train","bus","tram","trolley"};
    if (changes->line_count==MAX_MAP_RULES || strlen(arg)>=sizeof(changes->lines[0].line.line) ||
        !map_valid_name(arg,strlen(arg)+1) || rule_field(&line)) return;
    for (unsigned i=0;i<sizeof(kinds)/sizeof(*kinds);i++) if (!strcmp(type,kinds[i])) {
        LineRule *rule=&changes->lines[changes->line_count++];
        rule->from=from;
        rule->until=until;
        rule->line.kind=i+1;
        strcpy(rule->line.line,arg);
        break;
    }
}

static void read_map_changes(const Map *m,Roads *db)
{
    free(db->changes);
    db->changes=NULL;
    char path[MAP_PATH];
    if (!mapio_sibling(m->directory,".gpspatch",NULL,path,sizeof(path)) &&
        !map_path(m,"updates.gpspatch",path)) return;
    MapStream *file=mapio_open(path);
    if (!file) return;
    long size;
    if (mapio_seek(file,0,SEEK_END) || (size=mapio_tell(file))<1 || size>MAX_PATCH_BYTES ||
        mapio_seek(file,0,SEEK_SET)) { mapio_close(file); return; }
    char *text=malloc((size_t)size+1);
    int ok=text && mapio_read(text,1,size,file)==(size_t)size && !memchr(text,0,size);
    mapio_close(file);
    if (!ok) { free(text); return; }
    text[size]=0;
    struct MapChanges *changes=calloc(1,sizeof(*changes));
    if (changes) {
        char *line=text;
        if (size>=3 && !memcmp(line,"\xef\xbb\xbf",3)) line+=3;
        while (line && *line) {
            char *next=strchr(line,'\n');
            if (next) *next++=0;
            parse_map_rule(m,changes,line);
            line=next;
        }
        if (changes->road_count || changes->line_count) db->changes=changes;
        else free(changes);
    }
    free(text);
}

static unsigned rule_today(void)
{
    unsigned date=0,seconds=0;
    /* Disabling public transport timetables must not disable closures. */
    map_departure(&date,&seconds);
    return map_day(date)>=0 ? date : 0;
}

int map_road_closures(const Map *m,unsigned mode,RoadClosure *out,unsigned cap)
{
    const Roads *db=m ? m->roads : NULL;
    if (!db || !db->changes || !db->changes->road_count || !out) return 0;
    unsigned count=0,today=rule_today();
    for (unsigned i=0;i<db->changes->road_count && count<cap;i++) {
        const RoadRule *r=&db->changes->roads[i];
        if ((r->road.modes&mode) && today>=r->from && today<=r->until) out[count++]=r->road;
    }
    return (int)count;
}

int map_line_closures(const Map *m,LineClosure *out,unsigned cap)
{
    const Roads *db=m ? m->roads : NULL;
    if (!db || !db->changes || !db->changes->line_count || !out) return 0;
    unsigned count=0,today=rule_today();
    for (unsigned i=0;i<db->changes->line_count && count<cap;i++) {
        const LineRule *r=&db->changes->lines[i];
        if (today>=r->from && today<=r->until) out[count++]=r->line;
    }
    return (int)count;
}
