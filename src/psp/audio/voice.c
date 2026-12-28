#include "voice.h"
#include "player.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* VPS2 appends two event clips to VPS1. See src/tools/VoicePack.cs. */
static const int distances[] = {10, 25, 50, 75, 100, 150, 200, 300, 500};
enum { RATE = 44100, LEFT = sizeof(distances)/sizeof(*distances),
       RIGHT, UTURN, ARRIVE, REROUTE, CLIPS };

static int16_t *pcm;
static uint32_t count[CLIPS];
static const int16_t *clip[CLIPS];
static struct {
    unsigned route;
    uint32_t index;
    int type, spoken, event;
    float speed;
} cue;

void voice_close(void)
{
    if (pcm && !player_close()) return;
    free(pcm);
    pcm = NULL;
    memset(clip, 0, sizeof(clip));
    memset(&cue, 0, sizeof(cue));
}

static unsigned read_header(FILE *f, uint32_t sizes[CLIPS], uint32_t *total)
{
    char tag[4];
    if (fread(tag, 1, 4, f) != 4) return 0;
    unsigned slots = !memcmp(tag,"VPS1",4) ? ARRIVE : !memcmp(tag,"VPS2",4) ? CLIPS : 0;
    if (!slots || fread(sizes,sizeof(*sizes),slots,f) != slots) return 0;
    *total = 0;
    for (unsigned i = 0; i < slots; ++i) {
        if (sizes[i] < RATE/10 || sizes[i] > RATE*3) return 0;
        *total += sizes[i];
    }
    if (*total > RATE * (slots == ARRIVE ? 25u : 31u)) return 0;
    return slots;
}

int voice_probe(const char *path)
{
    FILE *f = path ? fopen(path,"rb") : NULL;
    if (!f) return 0;
    uint32_t sizes[CLIPS], total;
    unsigned slots = read_header(f,sizes,&total);
    int ok = slots && !fseek(f,0,SEEK_END) &&
             ftell(f) == (long)(4 + slots*sizeof(*sizes) + total*sizeof(*pcm));
    return !fclose(f) && ok;
}

int voice_open(const char *path)
{
    voice_close();
    if (pcm) return 0; /* The previous player is still shutting down. */
    FILE *f = path ? fopen(path,"rb") : NULL;
    if (!f) return 0;
    int ok = 0;
    uint32_t total;
    unsigned slots = read_header(f,count,&total);
    if (!slots) goto done;
    pcm = malloc(total * sizeof(*pcm));
    if (!pcm || fread(pcm, sizeof(*pcm), total, f) != total ||
        fgetc(f) != EOF || ferror(f)) goto done;
    clip[0] = pcm;
    for (unsigned i = 1; i < slots; ++i) clip[i] = clip[i-1] + count[i-1];
    ok = player_open();
done:
    fclose(f);
    if (!ok) voice_close();
    return ok;
}

/* Allow about seven seconds at speed, rounding up to a recorded distance.
   Keep the normal visual warning distance as the minimum for each mode. */
static int warning_distance(unsigned mode, float mps)
{
    int i = 0;
    while (i+1 < LEFT && (distances[i] < maneuver_near(mode) ||
                           distances[i] < mps*7)) ++i;
    return distances[i];
}

static int distance_clip(int metres, int demo)
{
    /* A real fix can skip a threshold, so use the nearest recording.
       The demo advances in small steps and can wait for the next one. */
    int i = 0;
    while (i+1 < LEFT) {
        int limit = demo ? distances[i+1]-3 : (distances[i]+distances[i+1])/2;
        if (metres <= limit) break;
        ++i;
    }
    return i;
}

void voice_cancel(void)
{
    if (cue.type || cue.event) player_stop();
    memset(&cue, 0, sizeof(cue));
}

float voice_update(Nav *n, Maneuver m, int demo_paused)
{
    if ((nav_transit(n) || nav_has_next_stop(n) || n->walk_dm) && n->notice==NOTICE_ARRIVAL) n->notice=NOTICE_NONE;
    if (!pcm || n->voice != VOICE_ON || n->result != ROUTED ||
        n->crossing || n->gps_suspect || (n->gps != MANUAL && n->gps != GPS_OK)) {
        n->notice = NOTICE_NONE;
        voice_cancel();
        return DEMO_SPEED;
    }

    /* A notice takes priority over an obsolete turn. Wait for in-flight
       buffers, then consume it once, including after a demo has stopped. */
    if (n->notice) {
        int id = n->notice == NOTICE_ARRIVAL ? ARRIVE : REROUTE;
        voice_cancel();
        if (clip[id]) {
            if (player_busy()) return DEMO_SPEED;
            cue.event = player_say(clip[id],count[id],NULL,0);
            cue.route = n->route_version;
        }
        n->notice = NOTICE_NONE;
    }
    if (cue.event) {
        if (cue.route != n->route_version || n->playing) voice_cancel();
        else if (player_busy()) return DEMO_SPEED;
        else cue.event = 0;
    }
    if ((!n->playing && n->gps != GPS_OK) || n->off_count ||
        n->arrived || m.type < TURN_LEFT || m.type > TURN_UTURN) {
        voice_cancel();
        return DEMO_SPEED;
    }
    /* A frame may still carry a previous turn while a fix advances
       past the station. Drop it before touching the speech queue. */
    for (unsigned i=0;i<n->route.ride_count;++i) {
        const RailRide *ride=n->route.rides+i;
        if ((ride->first<=n->leg && n->leg<ride->last) ||
            (ride->first<=m.index && m.index<=ride->last)) {
            voice_cancel();
            return DEMO_SPEED;
        }
    }

    /* A recalculation can reuse exactly the same vertex index. Never queue
       audio across a route change or let a passed turn finish speaking. */
    if (cue.route != n->route_version || cue.index != m.index || cue.type != m.type) {
        if (player_busy()) player_stop();
        cue.route = n->route_version;
        cue.index = m.index;
        cue.type = m.type;
        cue.spoken = 0;
        cue.speed = DEMO_SPEED;
    }
    if (n->playing && demo_paused) {
        if (player_busy()) {
            player_stop();
            cue.spoken = 0;
        }
        return cue.speed;
    }
    if (cue.spoken) return cue.speed;

    float mps = n->gps == GPS_OK ? fmaxf(0,n->fix.speed_kmh) / 3.6f : 0;
    if (m.metres > warning_distance(n->mode, mps)) return DEMO_SPEED;
    if (player_busy()) return 0; /* Wait for cancelled buffers to drain. */

    int d = distance_clip(m.metres, n->playing);
    if (n->playing) {
        cue.speed = n->mode == CAR ? 12.5f : n->mode == BIKE ? 6.0f : 3.5f;
        if (m.metres > distances[d]+2) return cue.speed;
    }
    /* GPS on a short connecting road: wait for a better distance if
       possible, shorten the phrase if necessary, skip a missed warning. */
    int action = m.type == TURN_LEFT ? LEFT : m.type == TURN_RIGHT ? RIGHT : UTURN;
    float duration = count[action] / (float)RATE;
    float full = duration + count[d] / (float)RATE;
    if (m.metres < mps * duration) return DEMO_SPEED;
    int prefix = abs(distances[d] - m.metres)*4 <= m.metres &&
                 m.metres >= mps * (full + 0.6f);
    if (!prefix && mps > 0 && m.metres > mps * (full + 2.0f) &&
        m.metres > distances[0]) return DEMO_SPEED;

    if (prefix)
        cue.spoken = player_say(clip[d], count[d], clip[action], count[action]);
    else
        cue.spoken = player_say(clip[action], count[action], NULL, 0);
    if (n->playing && cue.spoken) {
        float limit = (m.metres-0.5f) / ((prefix ? full : duration) + 0.7f);
        cue.speed = fminf(cue.speed, limit);
    }
    return cue.speed;
}
