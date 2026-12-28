#include "settings.h"
#include "map.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

#define INI "build/tests/night-settings.ini"
#define BAK INI ".bak"
#define TMP INI ".tmp"

static void check(Settings s,int seconds,int north,int muted,int zoom,int stick)
{
    assert(s.return_seconds==seconds && s.north_up==north && s.muted==muted &&
           s.zoom==zoom && s.deadzone==stick);
}

static void write_bad(const char *path)
{
    FILE *f=fopen(path,"wb");
    assert(f && fputs("version=1\nreturn_seconds=20\n",f)>=0);
    assert(!fclose(f));
}

static void fixture(const char *path, int version, const char *extra)
{
    char text[256];
    int n=snprintf(text,sizeof(text),"version=%d\nreturn_seconds=45\nnorth_up=1\n"
                   "muted=1\nzoom=3\ndeadzone=64\n%s",version,extra);
    assert(n>0 && n<(int)sizeof(text));
    FILE *f=fopen(path,"wb");
    assert(f && fprintf(f,"%scrc32=%08lx\n",text,(unsigned long)crc32(0,(const Bytef *)text,n))>0);
    assert(!fclose(f));
}

static void check_version(const char *path, int expected)
{
    int version=0;
    FILE *f=fopen(path,"rb");
    assert(f && fscanf(f,"version=%d",&version)==1 && version==expected);
    assert(!fclose(f));
}

static void clean(void)
{
    remove(INI);
    remove(BAK);
    remove(TMP);
}

static void check_seasons(void)
{
    Settings s=settings_defaults(),loaded;
    assert(!s.winter_mask);
    for (int mask=0;mask<=7;++mask) {
        for (int mode=CAR;mode<=BIKE;mode<<=1) {
            int before=s.winter_mask;
            settings_route_adjust(&s,mode,SET_SEASON,0);
            assert(s.winter_mask==before);
            settings_route_adjust(&s,mode,SET_SEASON,1);
            assert(s.winter_mask==(before^mode));
            if ((s.winter_mask^mask)&mode) settings_route_adjust(&s,mode,SET_SEASON,-1);
        }
        assert(s.winter_mask==mask);
        assert(settings_save(&s,INI) && settings_load(&loaded,INI));
        assert(loaded.winter_mask==mask);
        check_version(INI,9);
    }
    s.winter_mask=8;
    assert(!settings_save(&s,INI));
    s.winter_mask=-1;
    assert(!settings_save(&s,INI));
    assert(settings_load(&s,INI) && s.winter_mask==7);
    s.muted=1;
    settings_reset_page(&s,SET_LANGUAGE,FOOT);
    assert(!s.muted && s.winter_mask==7);
    s.muted=1;
    settings_reset_page(&s,SET_SEASON,FOOT);
    assert(s.muted && s.winter_mask==(CAR|BIKE));
    /* A changed but in-range mask must fail the checksum, restoring
       the previous save (foot and bike only). */
    FILE *file=fopen(INI,"r+b");
    char line[64];
    assert(file);
    while (fgets(line,sizeof(line),file) && strncmp(line,"winter_mask=",12)) {}
    assert(!strcmp(line,"winter_mask=7\n"));
    assert(!fseek(file,-2,SEEK_CUR) && fputc('3',file)=='3' && !fclose(file));
    assert(settings_load(&s,INI) && s.winter_mask==(FOOT|BIKE));
    clean();
}

static void check_profiles(void)
{
    Settings base=settings_defaults(),s=base,t;
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) assert(!s.options[mode>>1]);
    unsigned profile=CAR;
    for (unsigned mode=FOOT;mode<=BIKE;mode<<=1) {
        profile=settings_route_adjust(&s,profile,SET_PROFILE,1);
        assert(profile==mode);
    }
    assert(settings_route_adjust(&s,profile,SET_PROFILE,1)==CAR);
    assert(settings_route_adjust(&s,CAR,SET_PROFILE,-1)==BIKE);
    assert(!settings_changed_modes(&s,&base));
    const unsigned flags[]={
        ROUTE_SHORTEST,ROUTE_NO_TOLL,ROUTE_NO_DIRT,ROUTE_NO_FERRY,ROUTE_METRO,ROUTE_TRAIN,
        ROUTE_BUS,ROUTE_TRAM,ROUTE_TROLLEY
    };
    assert(settings_route_end(CAR)==SET_PARKING+1 && settings_route_end(BIKE)==SET_BUS &&
           settings_route_end(FOOT)==SET_COUNT);
    assert(ROUTE_SURFACE_MASK==(ROUTE_BUS|ROUTE_TRAM|ROUTE_TROLLEY));
    assert(ROUTE_TRANSIT_MASK==(ROUTE_SURFACE_MASK|ROUTE_RAIL_MASK));
    for (unsigned mode=CAR;mode<=BIKE;mode<<=1) {
        for (int row=SET_PRIORITY;row<SET_TIMETABLE;++row) {
            Settings before=s;
            if (mode==CAR && row==SET_PARKING) continue; /* Checked separately. */
            unsigned flag=row<settings_route_end(mode) ? flags[row-SET_PRIORITY] : 0;
            assert(settings_route_flag(row)==flags[row-SET_PRIORITY]);
            assert(settings_route_adjust(&s,mode,row,1)==mode);
            assert((before.options[mode>>1] ^ s.options[mode>>1])==flag);
            assert(settings_changed_modes(&s,&before)==(flag ? mode : 0));
            assert(settings_route_adjust(&s,mode,row,-1)==mode);
            assert(!settings_changed_modes(&s,&before));
        }
    }
    s.options[0]=ROUTE_METRO;
    assert(!settings_save(&s,INI));
    s.options[0]=ROUTE_TRAIN;
    assert(!settings_save(&s,INI));
    s=base;
    s.options[1]=512;
    assert(!settings_save(&s,INI));
    for (unsigned flag=ROUTE_BUS;flag<=ROUTE_TROLLEY;flag<<=1) {
        s=base;
        s.options[2]=flag;
        assert(!settings_save(&s,INI));
        s=base;
        s.options[0]=flag;
        assert(!settings_save(&s,INI));
    }
    s=base;
    s.winter_mask=CAR|BIKE;
    s.options[0]=ROUTE_SHORTEST|ROUTE_NO_TOLL;
    s.options[1]=ROUTE_NO_DIRT|ROUTE_METRO;
    s.options[2]=ROUTE_NO_FERRY|ROUTE_TRAIN;
    assert(settings_changed_modes(&s,&base)==(CAR|FOOT|BIKE));
    settings_reset_page(&s,SET_RETURN,BIKE);
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    assert(t.options[0]==3 && t.options[1]==20 && t.options[2]==40 && t.winter_mask==5);
    settings_apply_routes(&t);
    assert(map_options(CAR)==3 && map_options(FOOT)==20 && map_options(BIKE)==40);
    assert(map_winter(CAR) && !map_winter(FOOT) && map_winter(BIKE));
    settings_reset_page(&t,SET_PRIORITY,BIKE);
    assert(t.options[0]==3 && t.options[1]==20 && !t.options[2] && t.winter_mask==CAR);
    assert(settings_changed_modes(&s,&t)==BIKE);
    settings_apply_routes(&base);
    assert(!map_options(CAR) && !map_options(FOOT) && !map_options(BIKE));
    assert(!map_winter(CAR) && !map_winter(BIKE));
    clean();
    fixture(INI,4,"theme=1\nlanguage=en\nvoice=custom-1\nwinter_mask=5\n");
    assert(settings_load(&s,INI) && s.winter_mask==5);
    assert(!s.options[0] && !s.options[1] && !s.options[2]);
    check_version(INI,4);
    assert(settings_save(&s,INI));
    check_version(BAK,4);
    check_version(INI,9);
    s.options[1]=ROUTE_TRAIN;
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    assert(t.options[1]==ROUTE_TRAIN && t.winter_mask==5);
    assert(t.theme==THEME_NIGHT && !strcmp(t.language,"en") && !strcmp(t.voice,"custom-1"));
    FILE *file=fopen(INI,"r+b");
    char line[64];
    assert(file);
    while (fgets(line,sizeof(line),file) && strncmp(line,"route_foot=",11)) {}
    assert(!strcmp(line,"route_foot=32\n"));
    assert(!fseek(file,-2,SEEK_CUR) && fputc('3',file)=='3' && !fclose(file));
    assert(settings_load(&s,INI) && !s.options[1] && s.winter_mask==5);
    clean();
    fixture(INI,5,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=16\nroute_foot=1\nroute_bike=1\n");
    assert(!settings_load(&s,INI));
    fixture(INI,5,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=1\nroute_foot=2\n");
    assert(!settings_load(&s,INI));
    fixture(INI,5,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=1\nroute_foot=64\nroute_bike=1\n");
    assert(!settings_load(&s,INI));
    fixture(INI,6,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=1\nroute_foot=512\nroute_bike=1\n");
    assert(!settings_load(&s,INI));
    fixture(INI,6,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=1\nroute_foot=1\nroute_bike=64\n");
    assert(!settings_load(&s,INI));
    fixture(INI,5,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=15\nroute_foot=63\nroute_bike=63\n");
    assert(settings_load(&s,INI) && s.options[0]==15 && s.options[1]==63 && s.options[2]==63);
    assert(!(s.options[1]&ROUTE_SURFACE_MASK));
    check_version(INI,5);
    assert(settings_save(&s,INI));
    check_version(BAK,5);
    check_version(INI,9);
    assert(settings_load(&t,INI) && !settings_changed_modes(&s,&t));
    assert(t.winter_mask==1 && t.theme==THEME_NIGHT && !strcmp(t.language,"en"));
    for (unsigned mask=0;mask<=7;++mask) {
        t=s;
        t.options[1]|=mask<<6;
        assert(settings_save(&t,INI) && settings_load(&t,INI));
        assert(t.options[0]==15 && t.options[1]==(63|(mask<<6)) && t.options[2]==63);
        assert(settings_changed_modes(&s,&t)==(mask ? FOOT : 0));
        settings_apply_routes(&t);
        assert(map_options(FOOT)==t.options[1]);
    }
    assert(t.options[1]==511);
    settings_reset_page(&t,SET_TROLLEY,FOOT);
    assert(!t.options[1] && t.options[0]==15 && t.options[2]==63);
    settings_route_adjust(&t,FOOT,SET_TROLLEY,-1);
    assert(settings_save(&t,INI) && settings_load(&s,INI) && s.options[1]==256);
    write_bad(INI);
    assert(settings_load(&s,INI) && s.options[1]==511);
    settings_apply_routes(&base);
    clean();
}

static void check_timetable(void)
{
    Settings s=settings_defaults(),before=s,t;
    assert(s.timetable && !s.departure_date && !s.departure_seconds);
    assert(settings_visible_end(&s,FOOT)==SET_DEPART_DATE);
    assert(settings_visible_end(&s,BIKE)==SET_BUS && settings_visible_end(&s,CAR)==SET_PARKING+1);
    for (int i=SET_TIMETABLE;i<SET_COUNT;i++) {
        assert(!settings_route_flag(i));
        settings_route_adjust(&s,BIKE,i,1);
        settings_route_adjust(&s,CAR,i,1);
    }
    assert(!settings_changed_modes(&before,&s));
    settings_route_adjust(&s,FOOT,SET_TIMETABLE,1);
    assert(!s.timetable && settings_changed_modes(&before,&s)==(FOOT|BIKE));
    assert(settings_visible_end(&s,FOOT)==SET_TRANSFER);
    assert(settings_save(&s,INI) && settings_load(&t,INI) && !t.timetable);
    settings_reset_page(&s,SET_RETURN,FOOT);
    settings_reset_page(&s,SET_PROFILE,BIKE);
    assert(!s.timetable);
    settings_reset_page(&s,SET_PROFILE,FOOT);
    assert(s.timetable);
    map_set_departure(1,20240228,23*3600+59*60+44);
    settings_route_adjust(&s,FOOT,SET_DEPART,1);
    assert(s.departure_date==20240228 && s.departure_seconds==86340);
    assert(settings_visible_end(&s,FOOT)==SET_COUNT);
    assert(settings_changed_modes(&s,&before)==(FOOT|BIKE));
    settings_route_adjust(&s,FOOT,SET_DEPART_DATE,1);
    assert(s.departure_date==20240229);
    settings_route_adjust(&s,FOOT,SET_DEPART_DATE,1);
    assert(s.departure_date==20240301);
    settings_route_adjust(&s,FOOT,SET_DEPART_DATE,-1);
    assert(s.departure_date==20240229);
    s.departure_date=20260131;
    settings_route_adjust(&s,FOOT,SET_DEPART_DATE,2);
    assert(s.departure_date==20260228);
    s.departure_date=20261231;
    settings_route_adjust(&s,FOOT,SET_DEPART_DATE,1);
    assert(s.departure_date==20270101);
    settings_route_adjust(&s,FOOT,SET_DEPART_DATE,-2);
    assert(s.departure_date==20261201);
    settings_route_adjust(&s,FOOT,SET_DEPART_HOUR,1);
    settings_route_adjust(&s,FOOT,SET_DEPART_MIN,1);
    assert(s.departure_seconds==0);
    settings_route_adjust(&s,FOOT,SET_DEPART_HOUR,-1);
    settings_route_adjust(&s,FOOT,SET_DEPART_MIN,-1);
    assert(s.departure_seconds==86340);
    settings_reset_page(&s,SET_LANGUAGE,FOOT);
    assert(s.departure_date==20261201 && s.departure_seconds==86340);
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    assert(t.timetable && !t.departure_date && !t.departure_seconds);
    assert(settings_changed_modes(&s,&t)==(FOOT|BIKE));
    settings_route_adjust(&s,FOOT,SET_DEPART,1);
    assert(!settings_changed_modes(&s,&before));
    map_set_departure(1,0,0);
    s.timetable=2;
    assert(!settings_save(&s,INI));
    clean();
    fixture(INI,6,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=1\nroute_foot=511\nroute_bike=1\n");
    assert(settings_load(&s,INI) && s.timetable && !s.departure_date && s.options[1]==511);
    assert(settings_save(&s,INI));
    check_version(BAK,6);
    check_version(INI,9);
    clean();
    fixture(INI,7,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\nroute_car=1\nroute_foot=1\nroute_bike=1\ntimetable=2\n");
    assert(!settings_load(&s,INI));
    clean();
}

static void check_transfer(void)
{
    Settings base=settings_defaults(),s=base,t;
    assert(base.transfer_minutes==5 && TRANSFER_MAX_MINUTES==30);
    assert(SET_TRANSFER<settings_visible_end(&s,FOOT));
    assert(SET_TRANSFER>=settings_visible_end(&s,CAR) && SET_TRANSFER>=settings_visible_end(&s,BIKE));
    settings_route_adjust(&s,FOOT,SET_TRANSFER,0);
    settings_route_adjust(&s,BIKE,SET_TRANSFER,1);
    settings_route_adjust(&s,CAR,SET_TRANSFER,1);
    assert(!settings_changed_modes(&base,&s));

    for (unsigned i=5;i>0;i--) {
        settings_route_adjust(&s,FOOT,SET_TRANSFER,-1);
        assert(s.transfer_minutes==i-1);
    }
    settings_route_adjust(&s,FOOT,SET_TRANSFER,-1);
    assert(!s.transfer_minutes && settings_changed_modes(&s,&base)==FOOT);
    settings_apply_routes(&s);
    assert(map_transfer_minutes()==0);
    assert(settings_save(&s,INI) && settings_load(&t,INI) && !t.transfer_minutes);
    for (unsigned i=1;i<=TRANSFER_MAX_MINUTES;i++) {
        settings_route_adjust(&s,FOOT,SET_TRANSFER,1);
        assert(s.transfer_minutes==i);
    }
    settings_route_adjust(&s,FOOT,SET_TRANSFER,1);
    assert(s.transfer_minutes==TRANSFER_MAX_MINUTES);
    assert(settings_save(&s,INI) && settings_load(&t,INI) && t.transfer_minutes==30);
    settings_apply_routes(&t);
    assert(map_transfer_minutes()==30);
    settings_route_adjust(&s,FOOT,SET_TIMETABLE,1);
    settings_route_adjust(&s,FOOT,SET_TRANSFER,-1);
    settings_reset_page(&s,SET_RETURN,FOOT);
    settings_reset_page(&s,SET_PROFILE,BIKE);
    assert(!s.timetable && s.transfer_minutes==30);
    settings_reset_page(&s,SET_TRANSFER,FOOT);
    assert(s.timetable && s.transfer_minutes==5 && !settings_changed_modes(&s,&base));
    settings_apply_routes(&s);
    assert(map_transfer_minutes()==5);
    s.transfer_minutes=31;
    assert(!settings_save(&s,INI));
    clean();

    /* A v7 clock setting survives migration even with the schedule disabled. */
    const char *legacy="theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\n"
                       "route_car=1\nroute_foot=511\nroute_bike=1\ntimetable=0\n";
    fixture(INI,7,legacy);
    assert(settings_load(&s,INI) && s.transfer_minutes==5 && !s.timetable && s.options[1]==511);
    assert(settings_save(&s,INI));
    check_version(BAK,7);
    check_version(INI,9);
    assert(settings_load(&t,INI) && !settings_changed_modes(&s,&t));
    clean();
    fixture(INI,8,legacy);
    assert(!settings_load(&s,INI));
    fixture(INI,8,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\n"
                  "route_car=1\nroute_foot=1\nroute_bike=1\ntimetable=1\ntransfer_minutes=31\n");
    assert(!settings_load(&s,INI) && s.transfer_minutes==5);
    clean();
}

static void check_parking(void)
{
    Settings base=settings_defaults(),s=base,t;
    assert(base.parking==PARK_ANY);
    assert(SET_PARKING==SET_FERRY+1 && settings_visible_end(&s,CAR)==SET_PARKING+1);
    assert(settings_route_adjust(&s,CAR,SET_PARKING,0)==CAR && s.parking==PARK_ANY);
    const unsigned cycle[]={PARK_FREE,PARK_PAID,PARK_OFF,PARK_ANY};
    for (unsigned i=0;i<sizeof(cycle)/sizeof(cycle[0]);i++) {
        assert(settings_route_adjust(&s,CAR,SET_PARKING,1)==CAR);
        assert(s.parking==cycle[i] && !s.options[0]);
        assert(settings_changed_modes(&s,&base)==(s.parking==PARK_ANY ? 0 : CAR));
        assert(settings_save(&s,INI) && settings_load(&t,INI) && t.parking==s.parking);
        settings_apply_routes(&t);
        assert(map_parking()==cycle[i] && !map_options(CAR));
    }
    settings_route_adjust(&s,CAR,SET_PARKING,-1);
    assert(s.parking==PARK_OFF);
    settings_route_adjust(&s,CAR,SET_PARKING,-1);
    assert(s.parking==PARK_PAID);
    /* The same screen position is Metro for walkers and cyclists. */
    settings_route_adjust(&s,FOOT,SET_METRO,1);
    settings_route_adjust(&s,BIKE,SET_METRO,1);
    assert(s.parking==PARK_PAID && s.options[1]==ROUTE_METRO && s.options[2]==ROUTE_METRO);
    settings_reset_page(&s,SET_RETURN,CAR);
    settings_reset_page(&s,SET_PROFILE,FOOT);
    settings_reset_page(&s,SET_PROFILE,BIKE);
    assert(s.parking==PARK_PAID && settings_changed_modes(&s,&base)==CAR);
    settings_reset_page(&s,SET_PARKING,CAR);
    assert(s.parking==PARK_ANY && !settings_changed_modes(&s,&base));
    s.parking=PARK_PAID+1;
    assert(!settings_save(&s,INI) && settings_last_error().stage==SAVE_INVALID);
    clean();
    const char *legacy="theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\n"
                       "route_car=15\nroute_foot=511\nroute_bike=63\ntimetable=0\ntransfer_minutes=30\n";
    fixture(INI,8,legacy);
    assert(settings_load(&s,INI) && s.parking==PARK_ANY && !s.timetable && s.transfer_minutes==30);
    assert(s.options[0]==15 && s.options[1]==511 && s.options[2]==63);
    check_version(INI,8);
    strcpy(s.language,"abcdefghijklmnop");
    strcpy(s.voice,"abcdefghijklmnop");
    s.parking=PARK_FREE;
    assert(settings_save(&s,INI) && settings_load(&t,INI) && t.parking==PARK_FREE);
    assert(!strcmp(t.language,s.language) && !strcmp(t.voice,s.voice));
    check_version(BAK,8);
    check_version(INI,9);
    write_bad(INI);
    assert(settings_load(&t,INI) && t.parking==PARK_ANY && t.transfer_minutes==30);
    clean();
    fixture(INI,9,legacy);
    assert(!settings_load(&s,INI));
    fixture(INI,9,"theme=1\nlanguage=en\nvoice=auto\nwinter_mask=1\n"
                  "route_car=1\nroute_foot=1\nroute_bike=1\ntimetable=1\ntransfer_minutes=0\nparking=4\n");
    assert(!settings_load(&s,INI) && s.parking==PARK_ANY);
    clean();
}

int main(void)
{
    Settings s,t;
    clean();
    check_seasons();
    check_profiles();
    check_timetable();
    check_transfer();
    check_parking();
    assert(!settings_load(&s,INI));
    check(s,15,0,0,0,36);
    assert(s.theme==THEME_AUTO);
    assert(!fopen(INI,"rb"));

    settings_adjust(&s,SET_THEME,1);
    assert(s.theme==THEME_DAY);
    settings_adjust(&s,SET_THEME,-1);
    assert(s.theme==THEME_AUTO);
    settings_adjust(&s,SET_THEME,-1);
    assert(s.theme==THEME_NIGHT);

    static const int delays[]={20,30,45,60,0,5,10,15};
    for (unsigned i=0;i<sizeof(delays)/sizeof(delays[0]);i++) {
        settings_adjust(&s,SET_RETURN,1);
        assert(s.return_seconds==delays[i]);
    }
    settings_adjust(&s,SET_RETURN,-1);
    settings_adjust(&s,SET_NORTH,1);
    settings_adjust(&s,SET_VOICE,-1);
    settings_adjust(&s,SET_ZOOM,-1);
    settings_adjust(&s,SET_STICK,1);
    settings_adjust(&s,SET_STICK,0);
    settings_adjust(&s,SET_COUNT,1);
    settings_adjust(&s,-1,-1);
    check(s,10,1,1,4,48);
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    check(t,10,1,1,4,48);
    assert(t.theme==THEME_NIGHT);
    assert(settings_save(&s,INI) && !fopen(BAK,"rb"));
    s.return_seconds=999;
    assert(!settings_save(&s,INI));
    assert(!settings_save(&t,"build/tests/no-settings-folder/file.ini"));
    assert(!settings_save(&t,NULL) && !settings_save(NULL,INI));

    s=settings_defaults();
    s.return_seconds=0;
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    check(t,0,0,0,0,36);
    assert(t.theme==THEME_AUTO);
    /* A valid but altered value must not pass the record checksum. */
    FILE *f=fopen(INI,"r+b");
    assert(f && !fseek(f,(long)strlen("version=9\nreturn_seconds="),SEEK_SET));
    assert(fputc('5',f)=='5' && !fclose(f));
    assert(settings_load(&t,INI));
    check(t,10,1,1,4,48);
    assert(t.theme==THEME_NIGHT);
    assert(settings_save(&s,INI));
    assert(settings_load(&t,INI));
    check(t,0,0,0,0,36);

    /* Simulate interruption between rotating the old file and publishing
       the next one. A temporary file has never been committed. */
    assert(!rename(INI,TMP));
    assert(settings_load(&t,INI));
    check(t,10,1,1,4,48);
    write_bad(INI);
    write_bad(BAK);
    assert(!settings_load(&t,INI));
    check(t,15,0,0,0,36);
    assert(t.theme==THEME_AUTO);
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    check(t,0,0,0,0,36);
    clean();

    /* A v1 load alone must not write to the memory stick. A later save
       migrates even unchanged values and keeps the v1 backup readable. */
    fixture(INI,1,"");
    assert(settings_load(&s,INI));
    check(s,45,1,1,3,64);
    assert(s.theme==THEME_AUTO && !s.winter_mask && s.transfer_minutes==5 && s.parking==PARK_ANY);
    check_version(INI,1);
    assert(settings_save(&s,INI));
    check_version(INI,9);
    check_version(BAK,1);
    write_bad(INI);
    assert(settings_load(&t,INI));
    check(t,45,1,1,3,64);
    assert(t.theme==THEME_AUTO);
    assert(settings_save(&t,INI));
    t.theme=THEME_DAY;
    assert(settings_save(&t,INI) && settings_load(&s,INI));
    check(s,45,1,1,3,64);
    assert(s.theme==THEME_DAY);
    s.theme=3;
    assert(!settings_save(&s,INI));
    assert(settings_load(&t,INI) && t.theme==THEME_DAY);
    clean();
    fixture(INI,2,"theme=1\n");
    assert(settings_load(&s,INI) && s.theme==THEME_NIGHT && !s.winter_mask);
    assert(!strcmp(s.language,"ru") && !strcmp(s.voice,"auto"));
    check(s,45,1,1,3,64);
    check_version(INI,2);
    settings_adjust(&s,SET_LANGUAGE,1);
    assert(!strcmp(s.language,"en"));
    strcpy(s.voice,"ru");
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    check_version(INI,9);
    check_version(BAK,2);
    assert(!strcmp(t.language,"en") && !strcmp(t.voice,"ru"));
    assert(t.theme==THEME_NIGHT);
    check(t,45,1,1,3,64);
    strcpy(t.voice,"../no");
    assert(!settings_save(&t,INI));
    clean();
    /* Correct CRC alone cannot legitimise a malformed setting. */
    fixture(INI,2,"theme=3\n");
    assert(!settings_load(&s,INI) && s.theme==THEME_AUTO);
    fixture(INI,2,"");
    assert(!settings_load(&s,INI));
    fixture(INI,1,"theme=0\n");
    assert(!settings_load(&s,INI));
    fixture(INI,3,"theme=0\n");
    assert(!settings_load(&s,INI));
    fixture(INI,3,"theme=1\nlanguage=bad/code\nvoice=ru\n");
    assert(!settings_load(&s,INI));
    fixture(INI,4,"theme=1\nlanguage=ru\nvoice=auto\n");
    assert(!settings_load(&s,INI));
    fixture(INI,4,"theme=1\nlanguage=ru\nvoice=auto\nwinter_mask=8\n");
    assert(!settings_load(&s,INI));
    fixture(INI,3,"theme=1\nlanguage=ru\nvoice=auto\nwinter_mask=1\n");
    assert(!settings_load(&s,INI));
    fixture(INI,3,"theme=1\nlanguage=fr\nvoice=custom-1\n");
    assert(settings_load(&s,INI) && !strcmp(s.language,"fr") && !strcmp(s.voice,"custom-1"));
    assert(!s.winter_mask);
    check_version(INI,3);
    settings_route_adjust(&s,BIKE,SET_SEASON,1);
    assert(settings_save(&s,INI) && settings_load(&t,INI));
    check_version(INI,9);
    check_version(BAK,3);
    assert(t.winter_mask==BIKE && t.theme==THEME_NIGHT);
    assert(!strcmp(t.language,"fr") && !strcmp(t.voice,"custom-1"));
    write_bad(INI);
    assert(settings_load(&t,INI) && !t.winter_mask);
    clean();
    puts("Settings tests passed.");
    return 0;
}
