#include "standby.h"

static _Atomic unsigned latest, handled;

void standby_notify(unsigned event)
{
    unsigned previous = latest;
    /* RESUME_COMPLETE can arrive on a later battery event. Do not recover
       twice if the RESUMING fallback has already completed. */
    if (event == WAKE_COMPLETE && previous == handled &&
        (previous & 3) == WAKE_BEGIN) return;
    if (previous != handled && (previous & 3) == event) return;
    latest = ((previous + 4) & ~3u) | event;
}

unsigned standby_generation(void)
{
    return latest;
}

int standby_pending(void)
{
    return latest != handled;
}

unsigned standby_ready(unsigned now)
{
    static unsigned seen, since;
    unsigned ticket = latest;
    if (ticket == handled) return 0;
    if (ticket != seen) {
        since = now;
        seen = ticket;
    }
    /* Leave the Memory Stick time to remount. RESUMING is sufficient
       even if the firmware never sends COMPLETE. Also bound the wait for
       an interrupted power-switch request while code is still running. */
    unsigned delay = (ticket & 3) == WAKE_COMPLETE ? 500000u :
                     (ticket & 3) == WAKE_BEGIN ? 1500000u : 5000000u;
    return now - since >= delay ? ticket : 0;
}

void standby_finish(unsigned ticket)
{
    handled = ticket;
}
