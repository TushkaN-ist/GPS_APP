#ifndef GPS_APP_GPS_H
#define GPS_APP_GPS_H

#include <stdint.h>

enum { GPS_ABSENT, GPS_OTHER, GPS_BUSY, GPS_WORKING };
enum { GPS_TIMEOUT = -10001 }; /* Local watchdog, not a PSP firmware error. */
enum { GPS_MAX_SV = 32, GPS_PAGE_SIZE = 12 };

/* PSP-290 satellite record, also used by the sky plot before a fix. */
typedef struct {
    uint8_t id, elev;
    uint16_t azimuth;
    uint8_t snr, used, reserved[2];
} GpsSatellite;

typedef struct {
    double lat, lon;           /* Decimal degrees, south and west negative. */
    float speed_kmh, course;   /* Ground speed and clockwise degrees from north, -1 if invalid. */
    int satellites;           /* Satellites in view, including unused ones. */
} GpsFix;

/* Optional PSP-290 functions are independent of normal position fixes. */
enum { GPS_MS_UNKNOWN, GPS_MS_READY, GPS_MS_WAIT, GPS_MS_SAVED, GPS_MS_ERROR, GPS_MS_UNAVAILABLE };
enum { GPS_SEED_NONE, GPS_SEED_READY, GPS_SEED_SENT, GPS_SEED_SKIPPED, GPS_SEED_FAILED };
enum { GPS_POWER_UNKNOWN, GPS_POWER_FULL, GPS_POWER_RESTORED, GPS_POWER_DEFAULT };
enum { GPS_POS_NONE, GPS_POS_SAVED, GPS_POS_ERROR };
typedef struct {
    int storage, seed, power, position;
    int storage_error;
} GpsAssistance;

/* One complete poll. Separate from the last position trusted by navigation. */
typedef struct {
    GpsFix fix;
    int state, quality, mode, used;
    int utc, speed_valid;     /* UTC seconds since midnight or -1. */
    float hdop, altitude;     /* NAN if unknown. Height only for 3D fixes. */
    GpsSatellite sv[GPS_MAX_SV];
    GpsAssistance aid;
} GpsReport;

/* Call on one thread. Start returns 0 on success or a negative PSP error. */
int gps_start(void);
/* Reuse a live session. Restore USB activation if it was lost in sleep. */
int gps_resume(void);

/* Refreshes the report even without a fix. Only 1 permits navigation.
   0 keeps polling, a negative PSP error requires restarting the session. */
int gps_poll(GpsReport *report);

/* Worker only. Called for fresh fixes already accepted by navigation. */
void gps_confirm(const GpsReport *report,unsigned seconds,unsigned generation);
int gps_stop(void);

#endif
