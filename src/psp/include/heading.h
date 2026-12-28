#ifndef APP_HEADING_H
#define APP_HEADING_H

#include "map.h"

struct Nav;

typedef struct {
    float angle;                 /* View bearing, degrees clockwise from north. */
    float target, velocity;
    Point anchor;                /* Last fix used for displacement bearing. */
    int has_fix, has_course, active;
    int motion_fixes; /* Recent displacement if GPS speed is unavailable. */
} Heading;

int heading_active(const struct Nav *n);
int heading_moving(const struct Nav *n);
/* Only accepted GPS positions may change the bearing target. */
void heading_fix(struct Nav *n);
/* Call between fixes as well. Returns nonzero when the view changes. */
int heading_update(struct Nav *n, float seconds);

#endif
