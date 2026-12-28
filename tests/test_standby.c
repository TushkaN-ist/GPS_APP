#include "receiver.h"
#include "standby.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Advance UI and firmware independently. Not calling receiver_work
   simulates a stuck call without relying on wall-clock time or threads. */
enum { SECOND = 1000000 };
static unsigned now;
static int jobs, starts, stops, probes, polls, result = 1, start_error;
static GpsReport sample;
static int confirmations, confirmed_utc, suspend_on_confirm;
static unsigned confirmed_at;
static double confirmed_lat;
void gps_confirm(const GpsReport *r,unsigned seconds,unsigned generation)
{
    assert(!standby_pending() && standby_generation()==generation);
    assert(r->utc>=0 && seconds<=now/SECOND);
    confirmed_utc=r->utc;
    confirmed_at=seconds;
    confirmed_lat=r->fix.lat;
    ++confirmations;
    if (suspend_on_confirm) standby_notify(SLEEP_BEGIN);
}

int receiver_wake(void) { ++jobs; return 0; }
int gps_start(void) { ++starts; return start_error; }
int gps_stop(void) { ++stops; return 0; }
int gps_resume(void) { ++probes; return 0; }
int gps_poll(GpsReport *r)
{
    ++polls;
    *r = sample;
    return result;
}

static int tick(Nav *n, unsigned us)
{
    now += us;
    return receiver_tick(n,now,now/SECOND);
}

static void complete(Nav *n)
{
    receiver_work();
    tick(n,1000);
}

static void test_events(void)
{
    assert(!standby_pending() && !standby_ready(10));
    standby_notify(SLEEP_BEGIN);
    assert(standby_pending() && !standby_ready(100));
    standby_notify(WAKE_BEGIN);
    assert(!standby_ready(200));
    standby_notify(WAKE_COMPLETE);
    assert(!standby_ready(300) && !standby_ready(500299));
    unsigned ticket = standby_ready(500300);
    assert(ticket);
    standby_notify(SLEEP_BEGIN); /* Second sleep in the middle of recovery. */
    standby_finish(ticket);
    assert(standby_pending() && !standby_ready(500310));
    standby_notify(WAKE_BEGIN); /* No COMPLETE, timer crosses the 32-bit wrap. */
    unsigned start = 0xfff00000u;
    assert(!standby_ready(start));
    assert(!standby_ready(start+1499999));
    ticket = standby_ready(start+1500000);
    assert(ticket);
    standby_finish(ticket);
    standby_notify(WAKE_COMPLETE); /* Late completion must not start another recovery. */
    assert(!standby_pending());
    standby_notify(SLEEP_BEGIN);
    assert(!standby_ready(500) && standby_ready(500+5*SECOND));
    standby_finish(standby_ready(500+5*SECOND));
}

static void cycle(Nav *n)
{
    int before = jobs;
    standby_notify(SLEEP_BEGIN);
    tick(n,SECOND);
    standby_notify(WAKE_BEGIN);
    tick(n,SECOND);
    standby_notify(WAKE_COMPLETE);
    assert(!standby_ready(now));
    tick(n,500000);
    unsigned ticket = standby_ready(now);
    assert(ticket && jobs == before);
    receiver_resume(n,now,now/SECOND);
    standby_finish(ticket);
    tick(n,SECOND-1);
    assert(jobs == before);
}

static void test_resume(Nav *n)
{
    nav_play(n);
    nav_advance(n,0.2f);
    double travelled=n->travelled;
    cycle(n);
    assert(n->gps==MANUAL && n->playing && travelled==n->travelled && !jobs);
    nav_play(n);
    nav_from_gps(n,now/SECOND);
    receiver_start(n,0,now/SECOND);
    tick(n,0);
    complete(n); /* Open succeeded, first poll outstanding. */
    assert(n->gps_pending && n->gps==SEARCHING && !n->receiver.open);
    receiver_work(); /* Completed just before sleep but not delivered to the UI. */
    cycle(n);
    assert(n->gps_pending && n->receiver.restoring && !n->gps_locked);
    tick(n,1);
    complete(n);
    complete(n);
    assert(n->gps==GPS_OK && n->gps_locked && !n->gps_pending && n->follow);
    assert(probes==1 && starts==1 && n->result==ROUTED && !n->receiver.open);
    const uint32_t *ids=n->route.ids;
    unsigned version=n->route_version;
    Point last=n->position;
    n->receiver.open=1;
    n->off_count=2;
    n->near_finish=1;
    n->receiver.selected=1;
    for (int i=0;i<20;++i) {
        cycle(n);
        assert(n->gps==SEARCHING && n->receiver.open && !n->receiver.selected);
        assert(n->receiver.restoring && !n->receiver.data.fix.satellites);
        assert(!n->off_count && !n->near_finish && n->gps_locked && n->follow);
        tick(n,1);
        complete(n);
        complete(n); /* Same UTC as before standby. */
        assert(n->receiver.stale && n->gps==SEARCHING && !n->arrived);
        assert(n->position.x==last.x && n->position.y==last.y);
        sample.utc=(sample.utc+1)%86400;
        tick(n,SECOND);
        complete(n);
        assert(n->gps==GPS_OK && !n->receiver.stale && n->receiver.open);
        assert(n->route.ids==ids && n->route_version==version && n->follow);
    }
    assert(probes==21 && starts==1);
    tick(n,SECOND); /* Still queued when the callback fires. */
    int count=polls;
    standby_notify(SLEEP_BEGIN);
    complete(n);
    assert(polls==count);
    cycle(n);
    tick(n,1);
    complete(n);
    sample.state=GPS_BUSY;
    result=0;
    for (int i=0;i<60;i++) {
        complete(n);
        assert(n->gps==SEARCHING && starts==1);
        tick(n,SECOND);
    }
    result=(int)0x80244002u; /* Firmware lost the session. Restart only once. */
    complete(n);
    complete(n);
    assert(starts==2);
    complete(n);
    tick(n,SECOND);
    assert(n->gps==GPS_ERROR && n->gps_error==result && starts==2);
    cycle(n);
    tick(n,SECOND);
    assert(n->gps==GPS_ERROR && starts==2);
}

static void test_hung(Nav *n)
{
    result=1;
    sample.state=GPS_WORKING;
    sample.utc++;
    receiver_start(n,1,now/SECOND);
    tick(n,1);
    complete(n);
    complete(n);
    assert(n->gps==GPS_OK);
    tick(n,SECOND);
    int dispatched=jobs;
    for (int i=0;i<49;i++) assert(!tick(n,100000));
    assert(tick(n,100000) && n->gps==GPS_ERROR && n->gps_error==GPS_TIMEOUT);
    tick(n,SECOND);
    assert(jobs==dispatched);
    receiver_work(); /* Late reply is discarded, even if valid. */
    tick(n,1);
    assert(n->gps==GPS_ERROR && n->gps_error==GPS_TIMEOUT);
    receiver_start(n,1,now/SECOND);
    tick(n,1);
    complete(n);
    complete(n);
    assert(n->gps==SEARCHING && n->receiver.stale);
    sample.utc++;
    tick(n,SECOND);
    complete(n);
    assert(n->gps==GPS_OK);
    tick(n,SECOND);
    dispatched=jobs;
    cycle(n);
    tick(n,6*SECOND);
    assert(n->gps==GPS_ERROR && jobs==dispatched);
    receiver_start(n,1,now/SECOND);
    tick(n,1);
    assert(n->gps==SEARCHING && jobs==dispatched);
    tick(n,5*SECOND);
    assert(n->gps_error==GPS_TIMEOUT && jobs==dispatched);
    receiver_stop();
    nav_disconnect(n);
    tick(n,SECOND);
    assert(jobs==dispatched && n->gps==MANUAL);
    complete(n);
    complete(n);
    assert(jobs==dispatched+1 && n->gps==MANUAL);
    start_error=-123;
    receiver_start(n,1,now/SECOND);
    tick(n,1);
    complete(n);
    assert(n->gps_error==-123 && n->receiver.start_error && n->receiver.open);
}

/* The worker confirms the previous accepted sample before reading this one. */
static void next_sample(Nav *n, int utc, int expected_utc)
{
    int before=confirmations, count=polls;
    unsigned accepted=n->receiver.now;
    double lat=n->receiver.data.fix.lat;
    sample.utc=utc;
    tick(n,SECOND);
    complete(n);
    assert(polls==count+1);
    assert(confirmations==before+(expected_utc>=0));
    if (expected_utc>=0) {
        assert(confirmed_utc==expected_utc && confirmed_at==accepted);
        assert(confirmed_lat==lat);
    }
}

static void test_confirmations(Nav *n)
{
    assert(!confirmations);
    nav_disconnect(n);
    start_error=0;
    sample.utc=86399;
    receiver_start(n,1,now/SECOND);
    tick(n,1);
    complete(n);
    complete(n);
    assert(n->gps==GPS_OK && !confirmations);
    next_sample(n,0,-1); /* UTC midnight is a normal one-second step. */
    next_sample(n,1,0);
    next_sample(n,1,1);
    for (int i=0;i<16;++i) next_sample(n,1,-1);
    assert(n->receiver.stale);
    next_sample(n,2,-1);
    next_sample(n,3,-1);

    /* A long UI pause expires both the queued confirmation and the pair. */
    now+=5*SECOND;
    next_sample(n,4,-1);
    next_sample(n,5,-1);
    next_sample(n,5,5);
    /* A short freeze can break the pair before the 15 s stale warning. */
    for (int i=0;i<6;++i) next_sample(n,5,-1);
    assert(!n->receiver.stale);
    next_sample(n,6,-1);
    next_sample(n,7,-1);
    next_sample(n,12,7); /* A gap in receiver UTC also breaks the pair. */
    next_sample(n,13,-1);
    double lat=sample.fix.lat;
    sample.fix.lat+=0.09;
    next_sample(n,14,13);
    assert(n->gps_suspect);
    sample.fix.lat=lat;
    next_sample(n,15,-1);
    next_sample(n,16,-1);
    result=0;
    next_sample(n,17,16);
    result=1;
    next_sample(n,18,-1);
    next_sample(n,19,-1);
    next_sample(n,-1,19); /* Missing clock. */
    next_sample(n,20,-1);
    next_sample(n,21,-1);

    /* Standby after dispatch must invalidate a pending write. */
    int before=confirmations, count=polls;
    tick(n,SECOND);
    standby_notify(SLEEP_BEGIN);
    complete(n);
    assert(confirmations==before && polls==count);
    cycle(n);
    tick(n,1);
    complete(n);
    complete(n);
    assert(n->receiver.stale && confirmations==before);
    next_sample(n,22,-1);
    next_sample(n,23,-1);
    next_sample(n,24,23);

    /* The callback may also interrupt the write itself. Do not start
       the next firmware read if the power generation changed. */
    suspend_on_confirm=1;
    count=polls;
    tick(n,SECOND);
    complete(n);
    suspend_on_confirm=0;
    assert(standby_pending() && confirmations==before+2 && confirmed_utc==24 && polls==count);
    cycle(n);
    tick(n,1);
    complete(n);
    complete(n);
    assert(n->receiver.stale && confirmations==before+2);

    /* Free map shows even a large step straight away. It must not be
       persisted as the next acquisition seed on a single measurement. */
    nav_clear_trip(n);
    Point old=n->position;
    sample.fix.lat+=.04;
    next_sample(n,25,-1);
    assert(!n->gps_suspect && n->position.y<old.y-4000);
    sample.fix.lat=lat;
    next_sample(n,26,-1);
    assert(n->position.y==old.y);
    next_sample(n,27,-1);
    next_sample(n,28,27);

    /* A queued poll can time out before the worker gets any CPU time.
       Its previous fix has already expired when it finally runs. */
    next_sample(n,29,28);
    next_sample(n,30,29);
    before=confirmations;
    count=polls;
    tick(n,SECOND);
    assert(tick(n,6*SECOND) && n->gps==GPS_ERROR && n->gps_error==GPS_TIMEOUT);
    complete(n);
    assert(confirmations==before && polls==count);
}

int main(void)
{
    test_events();
    Map map;
    Nav n;
    assert(map_open(&map,"tests/fixtures/maps/tolyatti/map.bin"));
    nav_init(&n,&map);
    GeoPoint start=map_coordinates(&map,n.from);
    sample=(GpsReport){.utc=86399,.mode=2,.quality=1,.state=GPS_WORKING,
        .fix={.lat=start.lat,.lon=start.lon,.satellites=7}};
    test_resume(&n);
    test_hung(&n);
    test_confirmations(&n);
    route_free(&n.route);
    map_close(&map);
    puts("Standby, stale responses, USB recovery and watchdog tests passed.");
    return 0;
}
