#ifndef GPS_AID_H
#define GPS_AID_H

#include "gps.h"

/* Internal to the single GPS worker. The UI sees only a snapshot. */
void gps_aid_open(unsigned generation);
void gps_aid_close(unsigned generation);
void gps_aid_sample(unsigned generation,int fixed);
GpsAssistance gps_aid_status(void);

#endif
