#ifndef APP_INPUT_H
#define APP_INPUT_H

#include <pspctrl.h>

enum {
    PAD_DIRECTIONS = PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN,
    PAD_TRIGGERS = PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER
};

typedef struct {
    unsigned button, since;
} PendingButton;

typedef struct {
    PendingButton zoom, select, start;
} MapInput;

typedef struct {
    unsigned pressed;
    int maps, settings, waypoints;
} MapActions;

/* Only the unobstructed map interprets taps, holds and the L+R chord.
   Pass an initially zeroed state and clear it after standby. */
MapActions map_input(MapInput *state, int on_map, unsigned held, unsigned pressed, unsigned now);

/* One repeat timer is shared by the active menu and its child screens. */
unsigned input_repeat(unsigned held, unsigned pressed, unsigned now);
void input_reset_repeat(void);

#endif
