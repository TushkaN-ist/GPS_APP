#include "input.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>

static void check_hold(unsigned button)
{
    MapInput state={0};
    unsigned start=UINT_MAX-200000u; /* Cross the PSP clock wrap. */
    MapActions a=map_input(&state,1,button,button,start);
    assert(!a.pressed && !a.settings && !a.waypoints);
    a=map_input(&state,1,0,0,start+649999u);
    assert(a.pressed==button && !a.settings && !a.waypoints);

    map_input(&state,1,button,button,0);
    a=map_input(&state,1,button,0,650000u);
    assert(!a.pressed && a.settings==(button==PSP_CTRL_SELECT) &&
           a.waypoints==(button==PSP_CTRL_START));
    a=map_input(&state,1,0,0,700000u);
    assert(!a.pressed && !a.settings && !a.waypoints);

    /* A modal screen consumes its own buttons and cancels pending taps. */
    map_input(&state,1,button,button,0);
    a=map_input(&state,0,button,button,50000u);
    assert(a.pressed==button);
    a=map_input(&state,1,0,0,800000u);
    assert(!a.pressed && !a.settings && !a.waypoints);
}

static void check_zoom(unsigned trigger)
{
    MapInput state={0};
    MapActions a=map_input(&state,1,trigger,trigger,0);
    assert(!a.pressed && !a.maps);
    a=map_input(&state,1,trigger,0,139999u);
    assert(!a.pressed && !a.maps);
    a=map_input(&state,1,PAD_TRIGGERS,PAD_TRIGGERS^trigger,140000u);
    assert(a.maps);
    a=map_input(&state,1,0,0,180000u);
    assert(!a.pressed && !a.maps);

    /* Holding one trigger produces exactly one zoom step. */
    a=map_input(&state,1,trigger|PSP_CTRL_CROSS,trigger|PSP_CTRL_CROSS,0);
    assert(a.pressed==PSP_CTRL_CROSS);
    a=map_input(&state,1,trigger,0,140000u);
    assert(a.pressed==trigger);
    a=map_input(&state,1,0,0,160000u);
    assert(!a.pressed);
    map_input(&state,1,trigger,trigger,0);
    a=map_input(&state,1,0,0,100u);
    assert(a.pressed==trigger);
}

int main(void)
{
    check_hold(PSP_CTRL_SELECT);
    check_hold(PSP_CTRL_START);
    check_zoom(PSP_CTRL_LTRIGGER);
    check_zoom(PSP_CTRL_RTRIGGER);

    unsigned held=PSP_CTRL_CROSS|PSP_CTRL_DOWN;
    assert(input_repeat(held,held,0)==held);
    assert(!input_repeat(held,0,349999u));
    assert(input_repeat(held,0,350000u)==PSP_CTRL_DOWN);
    assert(!input_repeat(held,0,439999u));
    assert(input_repeat(held,0,440000u)==PSP_CTRL_DOWN);
    input_reset_repeat();
    assert(!input_repeat(held,0,900000u));
    puts("PSP controls: taps, holds, L+R, key repeat and clock wrap passed.");
    return 0;
}
