#include "input.h"

enum {
    ZOOM_DELAY_US = 140000,
    LONG_PRESS_US = 650000,
    FIRST_REPEAT_US = 350000,
    NEXT_REPEAT_US = 90000
};

/* A tap is delivered on release. Once a long press fires, releasing the
   button must not trigger its short action in the newly opened screen. */
static unsigned button_hold(PendingButton *pending, unsigned mask, unsigned held,
                            unsigned *pressed, unsigned now, unsigned delay)
{
    if (*pressed & mask) {
        pending->button = *pressed & mask;
        pending->since = now;
        *pressed &= ~mask;
    }
    if (!pending->button) return 0;
    int elapsed = now - pending->since >= delay;
    if (!elapsed && (held & pending->button)) return 0;
    unsigned button = pending->button;
    pending->button = 0;
    if (!elapsed) *pressed |= button;
    return elapsed ? button : 0;
}

MapActions map_input(MapInput *state, int on_map, unsigned held, unsigned pressed, unsigned now)
{
    MapActions actions = {.pressed = pressed};
    if (!on_map) {
        *state = (MapInput){0};
        return actions;
    }
    /* The triggers rarely land on the same frame. Give the second one
       time to arrive before changing zoom, even if the menu is cancelled. */
    if ((pressed & PAD_TRIGGERS) && (held & PAD_TRIGGERS) == PAD_TRIGGERS) {
        *state = (MapInput){0};
        actions.maps = 1;
        return actions;
    }
    unsigned zoom = button_hold(&state->zoom, PAD_TRIGGERS, held, &actions.pressed, now, ZOOM_DELAY_US);
    actions.pressed |= zoom;
    actions.settings = !!button_hold(&state->select, PSP_CTRL_SELECT, held, &actions.pressed, now, LONG_PRESS_US);
    actions.waypoints = !!button_hold(&state->start, PSP_CTRL_START, held, &actions.pressed, now, LONG_PRESS_US);
    if (actions.waypoints) *state = (MapInput){0};
    return actions;
}

static unsigned repeating_buttons, last_repeat, repeat_delay;

void input_reset_repeat(void)
{
    repeating_buttons = 0;
}

/* Confirmation must never repeat across two screens. List actions still
   consult the original press separately from movement and deletion. */
unsigned input_repeat(unsigned held, unsigned pressed, unsigned now)
{
    unsigned buttons = held & (PAD_DIRECTIONS | PAD_TRIGGERS | PSP_CTRL_SQUARE);
    if (buttons != repeating_buttons) {
        repeating_buttons = buttons;
        last_repeat = now;
        repeat_delay = FIRST_REPEAT_US;
    } else if (buttons && now - last_repeat >= repeat_delay) {
        last_repeat = now;
        repeat_delay = NEXT_REPEAT_US;
        pressed |= buttons;
    }
    return pressed;
}
