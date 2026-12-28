#include "solar.h"

#include <math.h>

static int days_before(int year)
{
    int y=year-1;
    return y*365+y/4-y/100+y/400;
}

int solar_minutes(int year,int month,int day,int hour,int minute)
{
    static const int start[]={0,31,59,90,120,151,181,212,243,273,304,334,365};
    if (year<1800 || year>2200 || month<1 || month>12 ||
        (unsigned)hour>=24 || (unsigned)minute>=60) return SOLAR_INVALID;
    int leap=year%4==0 && (year%100!=0 || year%400==0);
    if (day<1 || day>start[month]-start[month-1]+(month==2 && leap)) return SOLAR_INVALID;
    int days=days_before(year)-days_before(2000)+start[month-1]+(month>2 && leap)+day-1;
    return days*1440+hour*60+minute;
}

static int valid(GeoPoint p)
{
    return fabs(p.lat)<=90 && fabs(p.lon)<=180;
}

/* USNO approximate solar coordinates (aa.usno.navy.mil/faq/sun_approx).
   Dot the Sun's equatorial unit vector with the local vertical. This avoids
   division by cos(latitude), including at the poles. Evaluate the middle of
   each minute so the switch agrees with the nearest minute in settings. */
static double horizon(int utc,GeoPoint p)
{
    const double rad=0.017453292519943295;
    double d=(utc+0.5)/1440.0-0.5;  /* Days since J2000 noon. */
    double g=rad*(357.529+0.98560028*d);
    double q=280.459+0.98564736*d;
    double lambda=rad*(q+1.915*sin(g)+0.020*sin(2*g));
    double tilt=rad*(23.439-0.00000036*d);
    double angle=rad*(q+p.lon+(utc%1440+0.5)/4.0-180.0);
    double latitude=p.lat*rad;
    double x=cos(lambda), y=sin(lambda)*cos(tilt), z=sin(lambda)*sin(tilt);
    double altitude=sin(latitude)*z+cos(latitude)*(x*cos(angle)+y*sin(angle));
    /* Apparent upper limb at the horizon, standard refraction included. */
    return altitude-sin(-0.833*rad);
}

int solar_night(int utc,GeoPoint p)
{
    if (utc==SOLAR_INVALID || !valid(p)) return -1;
    return horizon(utc,p)<0;
}

SolarEvents solar_events(int midnight_utc,GeoPoint p)
{
    SolarEvents events={-1,-1};
    if (midnight_utc==SOLAR_INVALID || !valid(p)) return events;
    /* Only the settings panel needs today's times. Scan in clock order,
       allowing a sunset first, one event or neither. Earth's rotation and
       the Sun's motion change the vertical component by less than 0.0045
       per minute. Skip only minutes that cannot reach the horizon. */
    int night=horizon(midnight_utc-1,p)<0;
    for (int i=0;i<1440;) {
        double height=horizon(midnight_utc+i,p);
        int next=height<0;
        if (night!=next) {
            if (next) events.set=i;
            else events.rise=i;
            if (events.rise>=0 && events.set>=0) break;
            night=next;
        }
        int step=(int)(fabs(height)/0.0045);
        i+=step>1 ? step : 1;
    }
    return events;
}
