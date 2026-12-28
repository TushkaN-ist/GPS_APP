#include "solar.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static const GeoPoint moscow={55.7500,37.6167}, tolyatti={53.5167,49.4000};

static void check_date(void)
{
    assert(solar_minutes(2000,1,1,0,0)==0);
    assert(solar_minutes(2000,3,1,0,0)==60*1440);
    int leap=solar_minutes(2024,2,29,0,0);
    assert(leap!=SOLAR_INVALID && leap==solar_minutes(2024,2,28,23,59)+1);
    assert(solar_minutes(2024,3,1,0,0)==leap+1440);
    assert(solar_minutes(2026,1,1,0,0)==solar_minutes(2025,12,31,23,59)+1);
    assert(solar_minutes(2026,2,29,0,0)==SOLAR_INVALID);
    assert(solar_minutes(2100,2,29,0,0)==SOLAR_INVALID);
    assert(solar_minutes(2026,4,31,0,0)==SOLAR_INVALID);
    assert(solar_minutes(2026,0,1,0,0)==SOLAR_INVALID);
    assert(solar_minutes(2026,1,1,24,0)==SOLAR_INVALID);
    assert(solar_minutes(2026,1,1,0,60)==SOLAR_INVALID);
}

static void check_edges(int start, GeoPoint p, SolarEvents e)
{
    assert(e.rise>=0 && e.rise<1440 && e.set>=0 && e.set<1440);
    assert(solar_night(start+e.rise-1,p)==1);
    assert(solar_night(start+e.rise,p)==0);
    assert(solar_night(start+e.set-1,p)==0);
    assert(solar_night(start+e.set,p)==1);
}

/* Local times on the 21st of each month in 2026, rounded to minutes.
   https://www.timeanddate.com/sun/russia/moscow and /sun/russia/tolyatti */
static void city(GeoPoint p, int offset, int month, int rise, int set)
{
    int start=solar_minutes(2026,month,21,0,0)-60*offset;
    SolarEvents e=solar_events(start,p);
    assert(abs(e.rise-rise)<=2 && abs(e.set-set)<=2);
    check_edges(start,p,e);
}

static void check_sun(void)
{
    city(moscow,3,3,6*60+29,18*60+44);
    city(moscow,3,6,3*60+44,21*60+18);
    city(moscow,3,12,8*60+57,15*60+57);
    city(tolyatti,4,3,6*60+42,18*60+57);
    city(tolyatti,4,6,4*60+12,21*60+15);
    city(tolyatti,4,12,8*60+56,16*60+24);

    int utc=solar_minutes(2026,6,21,17,45);
    assert(solar_night(utc,moscow)==0 && solar_night(utc,tolyatti)==1);
    assert(solar_night(solar_minutes(2026,12,21,17,45),moscow)==1);

    /* A console on UTC-1 sees Moscow's sunset before the following
       sunrise. That sunrise belongs to the next UTC date. */
    int start=solar_minutes(2026,6,21,1,0);
    SolarEvents e=solar_events(start,moscow);
    assert(e.set<e.rise && solar_night(start,moscow)==0);
    check_edges(start,moscow,e);
    assert(solar_events(start+e.rise,moscow).rise==0);
}

static void check_polar(void)
{
    GeoPoint north={78,15}, south={-78,15};
    int june=solar_minutes(2026,6,21,0,0), dec=solar_minutes(2026,12,21,0,0);
    SolarEvents a=solar_events(june,north), b=solar_events(dec,north);
    assert(a.rise==-1 && a.set==-1 && b.rise==-1 && b.set==-1);
    assert(solar_night(june,north)==0 && solar_night(dec+720,north)==1);
    assert(solar_night(june+720,south)==1 && solar_night(dec,south)==0);
}

int main(void)
{
    check_date();
    check_sun();
    check_polar();
    assert(solar_night(SOLAR_INVALID,moscow)==-1);
    assert(solar_night(0,(GeoPoint){91,0})==-1);
    assert(solar_night(0,(GeoPoint){0,-181})==-1);
    assert(solar_night(0,(GeoPoint){NAN,0})==-1);
    puts("Solar tests passed.");
    return 0;
}
