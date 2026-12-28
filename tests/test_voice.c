#include "voice.h"
#include "player.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Model the PSP channel and check actual PCM against the installed pack. */
enum { LEFT = 9, RIGHT, UTURN, ARRIVE, REROUTE, N };
static uint32_t sizes[N];
static FILE *pack;
static int opened, fail_open, fail_close, calls, stops, first, second;
static float remaining;

int player_open(void)
{
    assert(!opened);
    return opened = !fail_open;
}

int player_busy(void) { return remaining > 0; }

void player_stop(void)
{
    assert(opened);
    if (player_busy()) {
        ++stops;
        remaining = 0.02f;
    }
}

int player_close(void)
{
    if (fail_close) return 0;
    remaining = 0;
    opened = 0;
    return 1;
}

static int identify(const int16_t *samples, uint32_t count)
{
    int16_t buffer[512];
    fseek(pack, 4+sizeof(sizes), SEEK_SET);
    for (int i = 0; i < N; ++i) {
        if (sizes[i] != count) {
            fseek(pack, sizes[i]*2, SEEK_CUR);
            continue;
        }
        int same = 1;
        for (uint32_t j = 0; j < count; j += 512) {
            size_t k = count-j < 512 ? count-j : 512;
            assert(fread(buffer, 2, k, pack) == k);
            if (memcmp(samples+j, buffer, 2*k)) same = 0;
        }
        if (same) return i;
    }
    assert(0);
    return -1;
}

int player_say(const int16_t *a, uint32_t na, const int16_t *b, uint32_t nb)
{
    assert(opened && !player_busy() && a && na);
    ++calls;
    first = identify(a, na);
    second = b ? identify(b, nb) : -1;
    remaining = (na + nb) / 44100.0f;
    return 1;
}

static void test_pack(const char *path)
{
    const char *bad = "build/tests/voice-invalid.bin";
    assert(!voice_probe(NULL) && !voice_probe("build/tests/no-such-voice.bin"));
    assert(voice_probe(path) && !opened);
    assert(!voice_open("build/tests/no-such-voice.bin"));
    FILE *f = fopen(bad,"wb");
    assert(f);
    fwrite("VPS2",1,4,f);
    fwrite(sizes, sizeof(sizes), 1, f);
    fclose(f);
    assert(!voice_probe(bad) && !voice_open(bad)); /* truncated PCM */
    f = fopen(bad,"wb");
    assert(f);
    fwrite("VPS2",1,4,f);
    uint32_t invalid[N] = {UINT32_MAX};
    fwrite(invalid, sizeof(invalid), 1, f);
    fclose(f);
    assert(!voice_probe(bad) && !voice_open(bad));
    /* A plausible manifest must match the exact file length. */
    f = fopen(bad,"wb");
    assert(f);
    for (int i=0;i<N;++i) invalid[i]=4410;
    assert(fwrite("VPS2",1,4,f)==4 && fwrite(invalid,sizeof(invalid),1,f)==1);
    assert(!fseek(f,N*4410*2-1,SEEK_CUR) && fputc(0,f)!=EOF && !fclose(f));
    assert(voice_probe(bad) && !opened);
    f=fopen(bad,"ab");
    assert(f && fputc(0,f)!=EOF && !fclose(f));
    assert(!voice_probe(bad) && !voice_open(bad));
    remove(bad);
    fail_open = 1;
    assert(!voice_open(path));
    fail_open = 0;
    assert(voice_open(path) && opened);
    fail_close = 1;
    assert(!voice_open(path) && opened);
    fail_close = 0;
    assert(voice_open(path) && opened);
}

static void test_gps(void)
{
    Nav n = {.result=ROUTED, .voice=VOICE_ON, .mode=CAR};
    Maneuver m = {TURN_LEFT, 100, 3};
    voice_update(&n,m,0);
    assert(!calls); /* route preview */
    n.gps = GPS_OK;
    n.fix.speed_kmh = 45;
    m.metres = 101;
    voice_update(&n,m,0);
    assert(!calls);
    m.metres = 96;
    voice_update(&n,m,0);
    assert(calls == 1 && first == 4 && second == LEFT);
    /* Browsing packs must not change cue state, stop the channel or replace
       the active clip sizes, even with a different voice on the stick. */
    float playing = remaining;
    assert(voice_probe("assets/voice_public.bin") && !voice_probe("tests/fixtures/maps/tolyatti/map.bin"));
    assert(opened && remaining==playing && stops==0 && calls==1);
    remaining = 0;
    for (int i = 0; i < 8; ++i) {
        m.metres = 101 - (i%2)*5;
        voice_update(&n,m,0);
    }
    assert(calls == 1);
    /* The same route index and turn direction on a new path are valid. */
    ++n.route_version;
    n.fix.speed_kmh = 90;
    m.metres = 196;
    voice_update(&n,m,0);
    assert(calls == 2 && first == 6 && second == LEFT);
    m = (Maneuver){TURN_RIGHT, 60, 4};
    voice_update(&n,m,0);
    assert(calls == 2 && stops == 1);
    remaining = 0;
    voice_update(&n,m,0);
    assert(calls == 3 && first == RIGHT && second == -1);
    n.gps = SEARCHING;
    voice_update(&n,m,0);
    assert(stops == 2);
    remaining = 0;
    n.gps = GPS_OK;
    m.metres = 3;
    voice_update(&n,m,0);
    assert(calls == 3); /* Too late even for the short version. */
    n.fix.speed_kmh = 4;
    n.mode = FOOT;
    m = (Maneuver){TURN_UTURN,26,6};
    voice_update(&n,m,0);
    assert(calls == 3);
    m.metres = 25;
    voice_update(&n,m,0);
    assert(calls == 4 && first == 1 && second == UTURN);
    n.voice = VOICE_MUTED;
    voice_update(&n,m,0);
    assert(stops == 3);
    remaining = 0;
    voice_update(&n,m,0);
    assert(calls == 4);
    n.voice = VOICE_ON;
    n.mode = BIKE;
    m.metres = 50;
    voice_update(&n,m,0);
    assert(calls == 5 && first == 2 && second == UTURN);
    remaining = 0;
    n.arrived = 1;
    voice_update(&n,(Maneuver){TURN_ARRIVE,0,9},0);
    assert(calls == 5);
}

static void test_pause(void)
{
    int initial = calls;
    Nav n = {.result=ROUTED, .playing=1, .voice=VOICE_ON, .mode=CAR};
    Maneuver m = {TURN_LEFT,50,1};
    voice_update(&n,m,1);
    assert(calls == initial);
    voice_update(&n,m,0);
    assert(player_busy() && calls == initial+1);
    voice_update(&n,m,1);
    assert(remaining < 0.03f);
    remaining = 0;
    voice_update(&n,m,0);
    assert(calls == initial+2); /* Replay the interrupted prompt. */
    remaining = 0;
    voice_update(&n,m,1);
    voice_update(&n,m,0);
    assert(calls == initial+2); /* A finished prompt stays finished. */
    n.playing = 0;
    voice_update(&n,m,0);
}

static void test_notices(void)
{
    Nav n = {.result=ROUTED, .voice=VOICE_ON, .gps=GPS_OK, .mode=CAR};
    Maneuver m = {TURN_LEFT, 100, 1};
    int initial = calls;
    n.part=1;
    n.parts=2;
    n.notice=NOTICE_ARRIVAL;
    voice_update(&n,(Maneuver){TURN_ARRIVE,0,1},0);
    assert(!n.notice && calls==initial);
    n.part=n.parts;
    n.walk_dm=3062;
    n.notice=NOTICE_ARRIVAL;
    voice_update(&n,(Maneuver){TURN_ARRIVE,0,1},0);
    assert(!n.notice && calls==initial);
    n.walk_dm=0;
    voice_update(&n,m,0);
    ++n.route_version;
    n.notice = NOTICE_REROUTE;
    voice_update(&n,m,0);
    assert(calls == initial+1 && n.notice && remaining <= 0.02f);
    remaining = 0;
    voice_update(&n,m,0);
    assert(calls == initial+2 && first == REROUTE && second == -1 && !n.notice);
    voice_update(&n,m,0);
    assert(remaining > 0.1f && calls == initial+2);
    remaining = 0;
    voice_update(&n,m,0);
    assert(calls == initial+3 && second == LEFT);
    remaining = 0;
    n.part=2;
    n.arrived = 1;
    n.notice = NOTICE_ARRIVAL;
    for (int i = 0; i < 10; ++i) {
        voice_update(&n,(Maneuver){TURN_ARRIVE,0,9},0);
        if (!i) assert(remaining > 0.1f);
        remaining = 0;
    }
    assert(calls == initial+4 && first == ARRIVE && second == -1 && !n.notice);
    n.voice = VOICE_MUTED;
    n.notice = NOTICE_ARRIVAL;
    voice_update(&n,m,0);
    n.voice = VOICE_ON;
    voice_update(&n,m,0);
    assert(calls == initial+4 && !n.notice);
}

static void test_rail(void)
{
    RailRide ride={.first=2,.last=5,.type=2};
    Nav n={.result=ROUTED,.voice=VOICE_ON,.mode=FOOT,.gps=GPS_OK,
           .route={.rides=&ride,.ride_count=1}};
    voice_cancel();
    remaining=0;
    int start=calls,cancelled=stops;
    Maneuver turn={TURN_LEFT,25,1};
    voice_update(&n,turn,0);
    assert(calls==start+1 && player_busy());
    n.leg=2;
    /* A cached turn cannot continue over boarding, even if the GPS
       projection and UI are updated on different frames. */
    voice_update(&n,turn,0);
    assert(stops==cancelled+1);
    remaining=0;
    voice_update(&n,(Maneuver){TURN_ALIGHT,25,5},0);
    voice_update(&n,(Maneuver){TURN_RIGHT,25,3},0);
    n.leg=1;
    voice_update(&n,(Maneuver){TURN_BOARD,25,2},0);
    voice_update(&n,(Maneuver){TURN_LEFT,25,2},0);
    assert(calls==start+1);
    n.leg=5;
    voice_update(&n,(Maneuver){TURN_RIGHT,25,6},0);
    assert(calls==start+2 && second==RIGHT);
    remaining=0;
    voice_cancel();
}

static void test_demo(void)
{
    Map map;
    Nav n;
    assert(map_open(&map,"tests/fixtures/maps/tolyatti/map.bin"));
    nav_init(&n,&map);
    n.voice = VOICE_ON;
    for (unsigned mode = CAR; mode <= BIKE; mode <<= 1) {
        int initial = calls, cancelled = stops;
        uint32_t previous = 0;
        int turns = 0;
        nav_play(&n);
        for (int tick = 0; n.playing; ++tick) {
            assert(tick < 20000);
            Maneuver m = maneuver_next(&n);
            if (m.index != previous) {
                if (m.type != TURN_ARRIVE) ++turns;
                previous = m.index;
            }
            float speed = voice_update(&n,m,0);
            assert(speed > 0 && speed <= DEMO_SPEED);
            remaining -= 0.1f;
            nav_advance(&n, 0.1f*speed/DEMO_SPEED);
        }
        voice_update(&n,maneuver_next(&n),0);
        assert(n.arrived && first == ARRIVE && turns+1 == calls-initial);
        assert(stops == cancelled);
        printf("Mode %u: %d turns plus arrival, no interrupted prompts.\n",mode,turns);
        remaining = 0;
        voice_update(&n,maneuver_next(&n),0);
        assert(turns+1 == calls-initial);
        nav_mode(&n);
    }
    route_free(&n.route);
    map_close(&map);
}

static void check_voice(const char *path)
{
    calls = stops = 0;
    pack = fopen(path,"rb");
    assert(pack);
    fseek(pack,4,SEEK_SET);
    assert(fread(sizes,sizeof(sizes),1,pack) == 1);
    test_pack(path);
    test_gps();
    test_pause();
    test_notices();
    test_rail();
    test_demo();
    voice_close();
    assert(!opened);
    /* A legacy pack should still speak turns but ignore both new events.
       Reopen in the same process to catch stale pointers into a VPS2. */
    const char *legacy = "build/tests/voice-legacy.bin";
    FILE *f = fopen(legacy,"wb");
    assert(f);
    fwrite("VPS1",1,4,f);
    fwrite(sizes,sizeof(*sizes),ARRIVE,f);
    fseek(pack,4+sizeof(sizes),SEEK_SET);
    for (int i = 0; i < ARRIVE; ++i) {
        for (uint32_t j = 0; j < sizes[i]*2; ++j) fputc(fgetc(pack),f);
    }
    fclose(f);
    assert(voice_probe(legacy) && !opened && voice_open(legacy));
    int before = calls;
    Nav n = {.result=ROUTED, .voice=VOICE_ON, .gps=GPS_OK, .mode=CAR};
    n.notice = NOTICE_REROUTE;
    voice_update(&n,(Maneuver){TURN_LEFT,100,1},0);
    assert(calls == before+1 && second == LEFT && !n.notice);
    remaining = 0;
    n.notice = NOTICE_ARRIVAL;
    n.arrived = 1;
    voice_update(&n,(Maneuver){TURN_ARRIVE,0,2},0);
    assert(calls == before+1 && !n.notice);
    voice_close();
    remove(legacy);
    fclose(pack);
}

int main(void)
{
    check_voice("assets/voice_public.bin");
    check_voice("assets/voice_en.bin");
    /* A fresh checkout has no personal recordings. Test the local VPS2
       pack when present, without requiring anyone to distribute it. */
    FILE *local = fopen("Vector/GPS_VEC/voice_ru.bin","rb");
    if (local) {
        char tag[4];
        assert(fread(tag,1,4,local) == 4);
        fclose(local);
        if (!memcmp(tag,"VPS2",4)) check_voice("Vector/GPS_VEC/voice_ru.bin");
        else assert(!memcmp(tag,"VPS1",4));
    }
    return 0;
}
