#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include "lang.h"

enum { THEME_DAY, THEME_NIGHT, THEME_AUTO };

typedef struct {
    int return_seconds; /* 0 disables automatic recentering */
    int north_up, muted;
    int zoom;           /* log2 of metres per pixel when starting guidance */
    int deadzone;       /* absolute stick displacement from 128 */
    int theme;
    char language[PACK_CODE], voice[PACK_CODE];
    int winter_mask;   /* One bit per mode: car 1, foot 2, bike 4. */
    unsigned options[3]; /* Car, foot, bike. Indexed by mode >> 1. */
    int timetable; /* Moscow clock shared by the fast walking and cycling profiles. */
    unsigned transfer_minutes; /* Walking only, after the walk to a scheduled connection. */
    unsigned parking; /* Car only. Separate from road exclusions and transit flags. */
    unsigned departure_date, departure_seconds; /* Session only, YYYYMMDD=0 follows the clock. */
} Settings;

enum {
    SET_RETURN, SET_NORTH, SET_VOICE, SET_ZOOM, SET_STICK, SET_THEME, SET_LANGUAGE, SET_PACK,
    SET_PROFILE, SET_SEASON, SET_PRIORITY, SET_TOLL, SET_DIRT, SET_FERRY, SET_METRO, SET_TRAIN,
    SET_BUS, SET_TRAM, SET_TROLLEY, SET_TIMETABLE, SET_TRANSFER, SET_DEPART,
    SET_DEPART_DATE, SET_DEPART_HOUR, SET_DEPART_MIN, SET_COUNT,
    /* After ferries, the car page has one row in place of public transport. */
    SET_PARKING=SET_METRO
};

Settings settings_defaults(void);
/* Load returns zero with defaults if neither saved copy is usable. */
int settings_load(Settings *s, const char *path);
enum { SAVE_OK, SAVE_INVALID, SAVE_READ, SAVE_PREVIOUS, SAVE_WRITE, SAVE_VERIFY };
typedef struct { int stage; unsigned code; } SettingsIssue;
SettingsIssue settings_last_error(void);
/* The caller owns the directory. Unchanged settings count as success. */
int settings_save(const Settings *s, const char *path);
void settings_adjust(Settings *s, int row, int direction);
/* Except for the shared clock, controls affect the selected profile. Row SET_PROFILE
   changes which profile is being edited, not the current travel mode. */
unsigned settings_route_adjust(Settings *s, unsigned mode, int row, int direction);
/* Exclusive end of the options shown for this profile. */
int settings_route_end(unsigned mode);
int settings_visible_end(const Settings *s, unsigned mode);
unsigned settings_route_flag(int row);
void settings_reset_page(Settings *s, int row, unsigned mode);
unsigned settings_changed_modes(const Settings *a, const Settings *b);
void settings_apply_routes(const Settings *s);

#endif
