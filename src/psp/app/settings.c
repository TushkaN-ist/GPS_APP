#include "settings.h"
#include "map.h"

#include <stdio.h>
#include <string.h>
#include <zlib.h>
#ifdef __psp__
#include <pspiofilemgr.h>
#include <pspthreadman.h>
#else
#include <errno.h>
#endif

enum { PATH_CAP=512, TEXT_CAP=256, VERSION=9 };

Settings settings_defaults(void)
{
    return (Settings){15,0,0,0,36,THEME_AUTO,"ru","auto",0,{0,0,0},1,TRANSFER_DEFAULT_MINUTES,PARK_ANY,0,0};
}

static unsigned supported(unsigned mode)
{
    unsigned flags=ROUTE_SHORTEST | ROUTE_NO_TOLL | ROUTE_NO_DIRT | ROUTE_NO_FERRY;
    if (mode==CAR) return flags;
    if (mode==BIKE) return flags | ROUTE_RAIL_MASK;
    if (mode==FOOT) return flags | ROUTE_TRANSIT_MASK;
    return 0;
}

int settings_route_end(unsigned mode)
{
    return mode==FOOT ? SET_COUNT : mode==BIKE ? SET_BUS : SET_PARKING+1;
}

int settings_visible_end(const Settings *s,unsigned mode)
{
    if (mode==FOOT) {
        if (!s->timetable) return SET_TRANSFER;
        if (!s->departure_date) return SET_DEPART_DATE;
    }
    return settings_route_end(mode);
}

unsigned settings_route_flag(int row)
{
    static const unsigned flags[]={
        ROUTE_SHORTEST, ROUTE_NO_TOLL, ROUTE_NO_DIRT, ROUTE_NO_FERRY, ROUTE_METRO, ROUTE_TRAIN,
        ROUTE_BUS, ROUTE_TRAM, ROUTE_TROLLEY
    };
    return row>=SET_PRIORITY && row<SET_TIMETABLE ? flags[row-SET_PRIORITY] : 0;
}

static int month_days(int year,int month)
{
    static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return days[month-1]+(month==2 && !(year%4) && (year%100 || !(year%400)));
}

/* Manual departure is local wall time. No timezone or time_t conversion. */
static unsigned shift_date(unsigned date,int step)
{
    int year=date/10000,month=date/100%100,day=date%100;
    int by_month=step>1 || step<-1;
    int delta=step>0 ? 1 : -1;
    if (!by_month) day+=delta;
    if (by_month || day<1 || day>month_days(year,month)) {
        month+=delta;
        if (month>12) { month=1; year++; }
        if (month<1) { month=12; year--; }
        if (year<2000 || year>2099) return date;
        if (!by_month) day=delta>0 ? 1 : month_days(year,month);
        else if (day>month_days(year,month)) day=month_days(year,month);
    }
    return year*10000+month*100+day;
}

static void departure_adjust(Settings *s,int row,int direction)
{
    if (row==SET_TIMETABLE) s->timetable=!s->timetable;
    if (!s->timetable || (row==SET_DEPART && s->departure_date)) {
        s->departure_date=s->departure_seconds=0;
    } else if (row==SET_DEPART) {
        unsigned date=0,seconds=0;
        map_departure(&date,&seconds);
        /* Permit a manual choice even when the RTC is unavailable. */
        s->departure_date=map_day(date)>=0 ? date : 20260811;
        s->departure_seconds=seconds<86400 ? seconds/60*60 : 0;
    } else if (s->departure_date) {
        unsigned hour=s->departure_seconds/3600,minute=s->departure_seconds/60%60;
        if (row==SET_DEPART_DATE) s->departure_date=shift_date(s->departure_date,direction);
        if (row==SET_DEPART_HOUR) hour=(hour+(direction>0 ? 1 : 23))%24;
        if (row==SET_DEPART_MIN) minute=(minute+(direction>0 ? 1 : 59))%60;
        s->departure_seconds=hour*3600+minute*60;
    }
}

unsigned settings_route_adjust(Settings *s, unsigned mode, int row, int direction)
{
    if (!s || !direction || !supported(mode)) return mode;
    if (row==SET_PROFILE) {
        if (direction>0) return mode==BIKE ? CAR : mode<<1;
        return mode==CAR ? BIKE : mode>>1;
    }
    if (mode==CAR && row==SET_PARKING) {
        s->parking=(s->parking+(direction>0 ? 1 : PARK_PAID))%(PARK_PAID+1);
        return mode;
    }
    if (row==SET_SEASON) s->winter_mask^=mode;
    if (mode==FOOT && row>=SET_TIMETABLE && row<settings_visible_end(s,mode)) {
        if (row==SET_TRANSFER) {
            if (direction>0 && s->transfer_minutes<TRANSFER_MAX_MINUTES) s->transfer_minutes++;
            if (direction<0 && s->transfer_minutes) s->transfer_minutes--;
        } else departure_adjust(s,row,direction);
    }
    if (row<settings_route_end(mode)) s->options[mode>>1]^=settings_route_flag(row);
    return mode;
}

void settings_reset_page(Settings *s, int row, unsigned mode)
{
    Settings defaults=settings_defaults();
    if (row>=SET_PROFILE) {
        if (!supported(mode)) return;
        s->winter_mask&=~mode;
        s->options[mode>>1]=defaults.options[mode>>1];
        if (mode==CAR) s->parking=defaults.parking;
        if (mode==FOOT) {
            s->timetable=defaults.timetable;
            s->transfer_minutes=defaults.transfer_minutes;
            s->departure_date=s->departure_seconds=0;
        }
    } else {
        defaults.winter_mask=s->winter_mask;
        memcpy(defaults.options,s->options,sizeof(s->options));
        defaults.timetable=s->timetable;
        defaults.transfer_minutes=s->transfer_minutes;
        defaults.parking=s->parking;
        defaults.departure_date=s->departure_date;
        defaults.departure_seconds=s->departure_seconds;
        *s=defaults;
    }
}

static unsigned saved_modes_changed(const Settings *a, const Settings *b)
{
    unsigned changed=a->winter_mask ^ b->winter_mask;
    if (a->timetable!=b->timetable) changed|=FOOT|BIKE;
    if (a->transfer_minutes!=b->transfer_minutes) changed|=FOOT;
    if (a->parking!=b->parking) changed|=CAR;
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1)
        if (a->options[mode>>1]!=b->options[mode>>1]) changed|=mode;
    return changed;
}

unsigned settings_changed_modes(const Settings *a, const Settings *b)
{
    unsigned changed=saved_modes_changed(a,b);
    if (a->departure_date!=b->departure_date || a->departure_seconds!=b->departure_seconds)
        changed|=FOOT|BIKE;
    return changed;
}

void settings_apply_routes(const Settings *s)
{
    map_set_winter_mask(s->winter_mask);
    map_set_transfer_minutes(s->transfer_minutes);
    map_set_parking(s->parking);
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1)
        map_set_options(mode,s->options[mode>>1]);
}

/* The UI and the file decoder share the same set of supported values. */
static const int delays[]={0,5,10,15,20,30,45,60};
static const int thresholds[]={24,36,48,64};
static const int flags[]={0,1};
static const int zooms[]={0,1,2,3,4};
static const int themes[]={THEME_DAY,THEME_NIGHT,THEME_AUTO};

typedef struct { const int *values; int count; } Range;
#define RANGE(a) { a, sizeof(a)/sizeof((a)[0]) }
static const Range ranges[SET_LANGUAGE]={
    RANGE(delays), RANGE(flags), RANGE(flags), RANGE(zooms), RANGE(thresholds), RANGE(themes)
};

static int *field(Settings *s, int row)
{
    switch (row) {
    case SET_RETURN: return &s->return_seconds;
    case SET_NORTH: return &s->north_up;
    case SET_VOICE: return &s->muted;
    case SET_ZOOM: return &s->zoom;
    case SET_STICK: return &s->deadzone;
    case SET_THEME: return &s->theme;
    default: return NULL;
    }
}

static int choice(int row, int value)
{
    for (int i=0;i<ranges[row].count;++i)
        if (ranges[row].values[i]==value) return i;
    return -1;
}

void settings_adjust(Settings *s, int row, int direction)
{
    if (!s || !direction) return;
    if (row==SET_LANGUAGE || row==SET_PACK) {
        pack_step(row==SET_PACK ? s->voice : s->language,row==SET_PACK,direction);
        return;
    }
    int *p=field(s,row);
    if (!p) return;
    Range r=ranges[row];
    int i=choice(row,*p);
    *p=r.values[(i+r.count+(direction>0?1:-1))%r.count];
}

static int valid(Settings s)
{
    for (int i=0;i<SET_LANGUAGE;++i)
        if (choice(i,*field(&s,i))<0) return 0;
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1)
        if (s.options[mode>>1] & ~supported(mode)) return 0;
    return (unsigned)s.timetable<=1 && s.transfer_minutes<=TRANSFER_MAX_MINUTES && s.parking<=PARK_PAID &&
           !(s.winter_mask & ~(CAR|FOOT|BIKE)) &&
           pack_code_valid(s.language) && pack_code_valid(s.voice);
}

/* Canonical ASCII and binary-mode I/O make a copy from Windows readable
   on the PSP. Include every field and the version in the checksum. */
static int encode(const Settings *s, int version, char text[TEXT_CAP])
{
    int n=snprintf(text,TEXT_CAP,
        "version=%d\nreturn_seconds=%d\nnorth_up=%d\nmuted=%d\nzoom=%d\ndeadzone=%d\n",
        version,s->return_seconds,s->north_up,s->muted,s->zoom,s->deadzone);
    if (n<0 || n>=TEXT_CAP) return 0;
    if (version>=2) {
        int extra=snprintf(text+n,TEXT_CAP-n,"theme=%d\n",s->theme);
        if (extra<=0 || extra>=TEXT_CAP-n) return 0;
        n+=extra;
    }
    if (version>=3) {
        int extra=snprintf(text+n,TEXT_CAP-n,"language=%s\nvoice=%s\n",s->language,s->voice);
        if (extra<=0 || extra>=TEXT_CAP-n) return 0;
        n+=extra;
    }
    if (version>=4) {
        int extra=snprintf(text+n,TEXT_CAP-n,"winter_mask=%d\n",s->winter_mask);
        if (extra<=0 || extra>=TEXT_CAP-n) return 0;
        n+=extra;
    }
    if (version>=5) {
        int extra=snprintf(text+n,TEXT_CAP-n,"route_car=%u\nroute_foot=%u\nroute_bike=%u\n",
                           s->options[0],s->options[1],s->options[2]);
        if (extra<=0 || extra>=TEXT_CAP-n) return 0;
        n+=extra;
    }
    if (version>=7) {
        int extra=snprintf(text+n,TEXT_CAP-n,"timetable=%d\n",s->timetable);
        if (extra<=0 || extra>=TEXT_CAP-n) return 0;
        n+=extra;
    }
    if (version>=8) {
        int extra=snprintf(text+n,TEXT_CAP-n,"transfer_minutes=%u\n",s->transfer_minutes);
        if (extra<=0 || extra>=TEXT_CAP-n) return 0;
        n+=extra;
    }
    if (version>=9) {
        int extra=snprintf(text+n,TEXT_CAP-n,"parking=%u\n",s->parking);
        if (extra<=0 || extra>=TEXT_CAP-n) return 0;
        n+=extra;
    }
    unsigned long check=crc32(0,(const Bytef *)text,n);
    int rest=snprintf(text+n,TEXT_CAP-n,"crc32=%08lx\n",check);
    return rest>0 && rest<TEXT_CAP-n ? n+rest : 0;
}

enum { MISSING, BROKEN, LEGACY, GOOD, IO_ERROR };

/* Settings are saved by the UI thread only. Keep the failing operation
   and the original PSP return code even if the storage itself is offline. */
static SettingsIssue last_error;

SettingsIssue settings_last_error(void) { return last_error; }

static int usable(int state) { return state==GOOD || state==LEGACY; }

#ifdef __psp__
/* Bypass newlib's FILE pool and errno translation for the Memory Stick.
   A short read/write is not necessarily EOF. Close every handle, including
   the error paths. Only an actual missing file is treated as absent. */
#define FILE_ABSENT ((int)0x80010002u)
static int transfer(const char *path,char *data,int size,int writing)
{
    int flags=writing ? PSP_O_WRONLY|PSP_O_CREAT|PSP_O_TRUNC : PSP_O_RDONLY;
    SceUID fd=sceIoOpen(path,flags,0777);
    if (fd<0) return fd;
    int done=0;
    while (done<size) {
        int n=writing ? sceIoWrite(fd,data+done,size-done) : sceIoRead(fd,data+done,size-done);
        if (n<=0) {
            if (n<0) done=n;
            break;
        }
        done+=n;
    }
    int closed=sceIoClose(fd);
    return done<0 ? done : closed<0 ? closed : done;
}
#else
#define FILE_ABSENT (-ENOENT)
static int transfer(const char *path,char *data,int size,int writing)
{
    FILE *f=fopen(path,writing ? "wb" : "rb");
    if (!f) return errno ? -errno : -EIO;
    int n=(int)(writing ? fwrite(data,1,size,f) : fread(data,1,size,f));
    if (ferror(f)) n=errno ? -errno : -EIO;
    if (fclose(f) && n>=0) n=errno ? -errno : -EIO;
    return n;
}
#endif

static int decode(Settings *s,char text[TEXT_CAP],size_t n)
{
    char canonical[TEXT_CAP];
    if (!n || n>=TEXT_CAP) return BROKEN;
    text[n]=0;
    /* Check legacy bytes before migration. V1–3 default to summer and
       V1–4 have no routing options. V5 has rail but no surface transit.
       V1–7 inherit the default transfer allowance. V1–8 use nearest parking. */
    Settings v=settings_defaults();
    static const int required[]={0,6,7,9,10,13,13,14,15,16};
    int version=0;
    int fields=sscanf(text,"version=%1d\nreturn_seconds=%2d\nnorth_up=%1d\nmuted=%1d\n"
                      "zoom=%1d\ndeadzone=%2d\ntheme=%1d\nlanguage=%16s\nvoice=%16s\nwinter_mask=%1d\n"
                      "route_car=%2u\nroute_foot=%3u\nroute_bike=%2u\ntimetable=%1d\ntransfer_minutes=%2u\nparking=%1u",
                      &version,&v.return_seconds,&v.north_up,&v.muted,&v.zoom,&v.deadzone,
                      &v.theme,v.language,v.voice,&v.winter_mask,
                      &v.options[0],&v.options[1],&v.options[2],&v.timetable,&v.transfer_minutes,&v.parking);
    if (version<1 || version>VERSION || fields!=required[version] ||
        (version<6 && (v.options[FOOT>>1] & ROUTE_SURFACE_MASK)) ||
        !valid(v) || (size_t)encode(&v,version,canonical)!=n || memcmp(text,canonical,n)) return BROKEN;
    *s=v;
    return version==VERSION ? GOOD : LEGACY;
}

static int companion(char out[PATH_CAP], const char *path, const char *suffix)
{
    if (!path || !*path) return 0;
    int n=snprintf(out,PATH_CAP,"%s%s",path,suffix);
    return n>0 && n<PATH_CAP;
}

static int read_one(Settings *s,const char *path)
{
    char text[TEXT_CAP];
    int n=transfer(path,text,TEXT_CAP,0);
    if (n<0) return n==FILE_ABSENT ? MISSING : IO_ERROR;
    return decode(s,text,n);
}

int settings_load(Settings *s, const char *path)
{
    if (!s) return 0;
    *s=settings_defaults();
    char backup[PATH_CAP];
    if (!companion(backup,path,".bak")) return 0;
    int state=read_one(s,path);
#ifdef __psp__
    if (state==IO_ERROR) {
        sceKernelDelayThread(50000);
        state=read_one(s,path);
    }
#endif
    return usable(state) || usable(read_one(s,backup));
}

static int failed(int stage,int code)
{
    last_error=(SettingsIssue){stage,code<0 ? (unsigned)code : 0};
    return 0;
}

/* Once closed, check the exact canonical bytes (including the CRC).
   No second handle, heap allocation or temporary filename is needed. */
static int store_checked(const char *path,char *data,int len,int stage)
{
    int n=transfer(path,data,len,1);
    if (n!=len) return failed(stage,n);
    char check[TEXT_CAP];
    n=transfer(path,check,TEXT_CAP,0);
    if (n!=len || memcmp(check,data,len))
        return failed(stage==SAVE_PREVIOUS ? SAVE_PREVIOUS : SAVE_VERIFY,n);
    return 1;
}

static int save_once(const char *path,const char *backup,char *data,int len)
{
    char original[TEXT_CAP];
    int n=transfer(path,original,TEXT_CAP,0);
    if (n<0 && n!=FILE_ABSENT) return failed(SAVE_READ,n);
    if (n>0 && n==len && !memcmp(original,data,(size_t)n)) return 1;

    /* FAT cannot atomically replace a file by renaming over it. Reuse
       the two existing slots instead. The last valid version stays in
       the primary until the recovery slot has been written and verified.
       If the primary is incomplete, never write over the recovery slot. */
    Settings old;
    if (n>0 && usable(decode(&old,original,n)) &&
        !store_checked(backup,original,n,SAVE_PREVIOUS)) return 0;
    return store_checked(path,data,len,SAVE_WRITE);
}

int settings_save(const Settings *s,const char *path)
{
    char backup[PATH_CAP],data[TEXT_CAP];
    last_error=(SettingsIssue){0};
    if (!s || !valid(*s) || !companion(backup,path,".bak")) return failed(SAVE_INVALID,0);
    int len=encode(s,VERSION,data);
    if (!len) return failed(SAVE_INVALID,0);
    if (save_once(path,backup,data,len)) return 1;
#ifdef __psp__
    /* A busy card can recover while the draft is still open. Re-read the
       primary first, even if the previous failure was a close error. */
    sceKernelDelayThread(50000);
    last_error=(SettingsIssue){0};
    return save_once(path,backup,data,len);
#else
    return 0;
#endif
}
