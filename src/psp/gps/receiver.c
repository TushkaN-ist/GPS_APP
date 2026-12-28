#include "receiver.h"
#include "standby.h"

enum { IDLE, RUNNING, DONE };
enum { NONE, START, POLL, STOP, RESUME };
enum { SECOND = 1000000, TIMEOUT = 5 * SECOND };

/* Single outstanding call. Publishing RUNNING transfers the static slot
   to the worker. DONE transfers it back. A timed-out driver still owns
   the slot until it returns, including during a manual retry or exit. */
static _Atomic int state, cancelled;
static struct {
    int command, result;
    unsigned generation, accepted_at;
    int confirmed;
    GpsReport report;
} slot;

/* Only the worker touches the USB driver. It never has access to a Nav,
   a route, or a stack buffer belonging to the UI. */
void receiver_work(void)
{
    if (state != RUNNING) return;
    int result = -1;
    if (!cancelled && !standby_pending() && slot.generation == standby_generation()) {
        if (slot.command == POLL) {
            /* The previous reply still belongs to this slot. Only the UI
               thread can confirm it passed the route's jump/stale filters. */
            if (slot.confirmed) gps_confirm(&slot.report,slot.accepted_at,slot.generation);
            if (!cancelled && !standby_pending() && slot.generation==standby_generation())
                result = gps_poll(&slot.report);
        }
        else if (slot.command == RESUME) result = gps_resume();
        else {
            result = gps_stop();
            if (slot.command == START && !result && !cancelled && !standby_pending() &&
                slot.generation == standby_generation()) result = gps_start();
        }
    }
    slot.result = result;
    state = DONE;
}

/* Main-thread state. A pending action also invalidates an old reply. */
static int pending, expired, wake_probe;
static unsigned sent, last_poll, resumed;

void receiver_start(Nav *n, int panel, unsigned seconds)
{
    pending = START;
    wake_probe = 0;
    nav_report(n,0,NULL,seconds);
    n->receiver.open = panel;
    n->receiver.data.state = GPS_BUSY;
}

void receiver_stop(void)
{
    pending = STOP;
    wake_probe = 0;
}

void receiver_resume(Nav *n, unsigned now, unsigned seconds)
{
    if (n->gps == MANUAL || n->gps == GPS_ERROR) {
        if (state != IDLE || pending) receiver_stop();
        return;
    }
    /* A cached pre-sleep fix cannot trigger arrival, a new route or a
       voice prompt. Keep the route and the last trusted jump-filter anchor. */
    GpsMonitor *m = &n->receiver;
    int panel = m->open,diagnostics=m->diagnostics;
    nav_report(n,0,NULL,seconds);
    m->open = panel;
    m->diagnostics=diagnostics;
    m->restoring = 1;
    m->data.state = GPS_BUSY;
    n->heading.velocity = 0;
    n->heading.motion_fixes = 0;
    pending = RESUME;
    wake_probe = 1;
    resumed = sent = now;
    expired = 0;
}

static int active(const Nav *n)
{
    return n->gps != MANUAL && n->gps != GPS_ERROR;
}

static void failure(Nav *n, int error, unsigned seconds)
{
    int panel = n->receiver.open,diagnostics=n->receiver.diagnostics;
    nav_report(n,error,NULL,seconds);
    n->receiver.open = panel;
    n->receiver.diagnostics=diagnostics;
    wake_probe = 0;
}

static int reply(Nav *n, unsigned now, unsigned seconds)
{
    slot.confirmed=0;
    if (pending || expired || slot.generation != standby_generation() || !active(n))
        return 0;
    int result = slot.result;
    if (slot.command != POLL) {
        if (result < 0) {
            failure(n,result,seconds);
            return 1;
        }
        last_poll = now - SECOND;
        return 0;
    }
    /* Do not use a sample held while the user was in the map catalogue. */
    if (now - sent > 2 * SECOND) return 0;
    n->receiver.restoring = 0;
    /* Only a lost driver/session warrants one restart. BUSY and ABSENT are
       normal states while the accessory reconnects and need no teardown. */
    if (wake_probe && ((unsigned)result == 0x80244001u || (unsigned)result == 0x80244002u)) {
        pending = START;
        wake_probe = 0;
        n->receiver.restoring = 1;
        return 1;
    }
    if (slot.report.state != GPS_BUSY && slot.report.state != GPS_ABSENT) wake_probe = 0;
    const GpsMonitor *m=&n->receiver;
    int dt=(slot.report.utc-m->data.utc+86400)%86400;
    int consecutive=n->gps==GPS_OK && !n->gps_suspect && !m->stale &&
        m->data.utc>=0 && slot.report.utc>=0 && dt>0 && dt<=3 &&
        seconds-m->now<=3 && seconds-m->stamp_since<=3;
    Point previous=n->position;
    nav_report(n,result,&slot.report,seconds);
    if (consecutive && result==1 && n->gps==GPS_OK && !n->gps_suspect && !m->stale) {
        /* Free browsing shows the newest fix immediately. Seed the next
           start only from a pair consistent with local travel. */
        float dx=n->position.x-previous.x, dy=n->position.y-previous.y;
        float limit=25+55*dt;
        if (dx*dx+dy*dy<=limit*limit) {
            slot.confirmed=1;
            slot.accepted_at=seconds;
        }
    }
    return 1;
}

int receiver_tick(Nav *n, unsigned now, unsigned seconds)
{
    if (standby_pending()) return 0;
    int dirty = 0;
    if (n->gps == SEARCHING && n->receiver.restoring && n->receiver.now != seconds) {
        n->receiver.now = seconds;
        dirty = n->receiver.open;
    }
    if (state == RUNNING) {
        /* A retry may be queued while the previous call is still stuck.
           Give it a new deadline but never create a second USB worker. */
        if (expired && pending == START) {
            expired = 0;
            sent = now;
        }
        if (active(n) && now - sent >= TIMEOUT) {
            cancelled = 1;
            expired = 1;
            pending = NONE;
            failure(n,GPS_TIMEOUT,seconds);
            return 1;
        }
        return dirty;
    }
    if (state == DONE) {
        dirty |= reply(n,now,seconds);
        state = IDLE;
    }
    if (pending == RESUME && now - resumed < SECOND) return dirty;
    if (!pending && (!active(n) || now - last_poll < SECOND)) return dirty;
    slot.command = pending ? pending : POLL;
    if (pending || slot.generation!=standby_generation() || seconds-slot.accepted_at>2)
        slot.confirmed=0;
    slot.generation = standby_generation();
    if (standby_pending()) return dirty;
    pending = NONE;
    expired = 0;
    sent = now;
    if (slot.command == POLL) last_poll = now;
    cancelled = 0;
    state = RUNNING;
    int err = receiver_wake();
    if (err < 0) {
        state = IDLE;
        if (active(n)) failure(n,err,seconds);
        return 1;
    }
    return dirty;
}
