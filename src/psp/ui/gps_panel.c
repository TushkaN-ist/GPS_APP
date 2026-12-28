#include "ui.h"
#include "draw.h"
#include "gps_sky.h"
#include "lang.h"

#include <math.h>
#include <stdio.h>

#define NIGHT COLOR(0a1a2a)
#define GRID COLOR(2c455d)
#define ALERT COLOR(ff8991)

static int fixed(const Nav *n)
{
    return n->gps == GPS_OK || n->gps == OUTSIDE;
}

/* Shared by the map and the detail view. A satellite count alone never
   promotes a searching receiver to a valid 2D or 3D solution. */
const char *gps_caption(const Nav *n)
{
    const GpsMonitor *m = &n->receiver;
    const GpsReport *r = &m->data;
    if (n->gps == GPS_ERROR && n->gps_error == GPS_TIMEOUT) return tr(GPS_NO_RESPONSE);
    if (n->gps == GPS_ERROR) return m->start_error ? tr(GPS_START_ERROR) : tr(GPS_READ_ERROR);
    if (m->restoring) return tr(GPS_RESUMING);
    if (m->stale) return tr(GPS_STALE_DATA);
    if (m->frozen) return tr(GPS_FROZEN);
    if (m->slow) return tr(GPS_SLOW);
    if (fixed(n)) {
        if (nav_checking_position(n)) return tr(GPS_REVIEW);
        if (n->gps_suspect) return tr(GPS_POSITION_JUMP);
        if (r->quality == 2) return r->mode == 2 ? "DGPS 3D" : "DGPS 2D";
        return r->mode == 2 ? "GPS 3D" : "GPS 2D";
    }
    if (r->state == GPS_ABSENT) return tr(GPS_NO_RECEIVER);
    if (r->state == GPS_OTHER) return tr(GPS_UNRECOGNIZED);
    if (r->state == GPS_BUSY) return tr(GPS_INITIALIZING);
    if (r->state != GPS_WORKING) return tr(GPS_UNKNOWN_STATE);
    if (r->mode && r->quality) return tr(GPS_DATA_ERROR);
    if (m->acquired) return tr(GPS_FIX_LOST);
    return r->fix.satellites ? tr(GPS_WAIT_FIX) : tr(GPS_FIND_SATELLITES);
}

static const char *error_reason(int code)
{
    switch ((unsigned)code) {
        case 0x80244001: return tr(GPS_DRIVER_OFF);
        case 0x80244002: return tr(GPS_NOT_OPEN);
        case 0x80244003: return tr(GPS_ALREADY_OPEN);
        case 0x80244004: return tr(GPS_UNAVAILABLE);
        case 0x80244005: return tr(GPS_RECEIVER_BUSY);
        case 0x80244006: return tr(GPS_ACCESS_DENIED);
        case 0x80244007: return tr(GPS_INVALID_PARAM);
        case 0x80244010: return tr(GPS_DRIVER_ERROR);
        case 0x802440ff: return tr(GPS_NO_INIT_DATA);
        default: return tr(GPS_USB_ERROR);
    }
}

static const char *guidance(const Nav *n)
{
    const GpsMonitor *m = &n->receiver;
    const GpsReport *r = &m->data;
    if (n->gps == GPS_ERROR && n->gps_error == GPS_TIMEOUT)
        return tr(GPS_HINT_TIMEOUT);
    if (n->gps == GPS_ERROR) return tr(GPS_HINT_ERROR);
    if (m->restoring) return tr(GPS_HINT_RESUMING);
    if (m->stale) return tr(GPS_HINT_STALE);
    if (m->frozen) return tr(GPS_HINT_FROZEN);
    if (m->slow) return r->state==GPS_BUSY ? tr(GPS_HINT_BUSY) : tr(GPS_HINT_EMPTY);
    if (fixed(n)) {
        if (nav_checking_position(n)) return tr(GPS_CHECK_MOVE);
        if (n->gps_suspect) return tr(GPS_HINT_JUMP);
        if (n->gps == OUTSIDE) return tr(GPS_HINT_OUTSIDE);
        if (r->mode == 1) return tr(GPS_HINT_2D);
        return tr(GPS_HINT_FIX);
    }
    if (r->state == GPS_ABSENT) return tr(GPS_HINT_ATTACH);
    if (r->state == GPS_OTHER) return tr(GPS_HINT_DEVICE);
    if (r->state == GPS_BUSY) return tr(GPS_HINT_STARTING);
    if (r->state != GPS_WORKING) return tr(GPS_HINT_RESTART);
    if (r->mode && r->quality) return tr(GPS_HINT_INVALID);
    if (!r->fix.satellites) return tr(GPS_HINT_SKY);
    if (r->fix.satellites < 3) return tr(GPS_HINT_FEW);
    int signals = 0;
    for (int i = 0; i < r->fix.satellites; ++i) signals += r->sv[i].snr > 0;
    if (signals < 3) return tr(GPS_HINT_SIGNAL);
    return tr(GPS_HINT_WAIT);
}

static void centred(int x, int y, int size, uint32_t color, const char *s)
{
    text(x - width(size,s)/2,y,size,color,s);
}

static uint32_t signal_color(const GpsSatellite *s)
{
    return s->used == 1 ? MINT : GOLD;
}

static void header(const Nav *n, uint32_t accent)
{
    const GpsMonitor *m = &n->receiver;
    char buf[64];
    rect(0,0,WIDTH,TOP,NAVY);
    /* Crosshair icon. */
    circle(20,16,8,MINT);
    circle(20,16,6,NAVY);
    for (int d = -1; d <= 1; d += 2) {
        rect(19,15+d*9,3,3,MINT);
        rect(19+d*9,15,3,3,MINT);
    }
    circle(20,16,3,MINT);
    text(38,21,TITLE,WHITE,tr(GPS_TITLE));
    const char *caption = gps_caption(n);
    int w = width(NORMAL,caption);
    pill(CX-w/2-14,5,w+30,21,NIGHT);
    circle(CX-w/2-3,16,3,accent);
    text(CX-w/2+5,20,NORMAL,accent,caption);

    int utc = m->data.utc;
    unsigned t = m->now - (m->stale ? m->stamp_since : m->waiting_since);
    if (n->gps == GPS_ERROR) snprintf(buf,sizeof(buf),"PSP-290");
    else if (!fixed(n))
        snprintf(buf,sizeof(buf),"%s %02u:%02u",m->stale ? tr(GPS_LAG) : tr(GPS_ELAPSED),t/60,t%60);
    else if (utc >= 0)
        snprintf(buf,sizeof(buf),"%02d:%02d:%02d UTC",utc/3600,utc/60%60,utc%60);
    else snprintf(buf,sizeof(buf),"PSP-290");
    text(466-width(NORMAL,buf),20,NORMAL,MUTED,buf);
}

/* North at top, elevation from horizon (outer circle) to zenith (centre).
   Retain the measured directions even when labels would overlap. */
static void sky(const Nav *n, uint32_t visible)
{
    enum { X = 92, Y = 122, R = 70 };
    const GpsMonitor *m = &n->receiver;
    const GpsReport *r = &m->data;
    circle(X,Y,R,COLOR(50718c));
    circle(X,Y,R-1,COLOR(10253b));
    for (int i = 2; i > 0; --i) {
        circle(X,Y,i*R/3,GRID);
        circle(X,Y,i*R/3-1,COLOR(10253b));
    }
    rect(X-R+1,Y,2*R-1,1,GRID);
    rect(X,Y-R+1,1,2*R-1,GRID);
    for (int a = 0; a < 360; a += 15) {
        float rad = a*0.01745329252f;
        circle(X+(int)roundf((R-3)*sinf(rad)),Y-(int)roundf((R-3)*cosf(rad)),1,MUTED);
    }
    circle(X,Y,2,MUTED);
    centred(X,46,NORMAL,MINT,tr(GPS_NORTH));
    centred(X,207,NORMAL,MUTED,tr(GPS_SOUTH));
    centred(10,Y+4,NORMAL,MUTED,tr(GPS_WEST));
    centred(174,Y+4,NORMAL,MUTED,tr(GPS_EAST));

    int count = r->fix.satellites;
    if (!visible) {
        if (count && n->gps == SEARCHING && r->state == GPS_WORKING) {
            const char *wait = tr(GPS_WAIT_ANGLES);
            int w = width(NORMAL,wait);
            if (w > 112) w = 112;
            pill(X-w/2-8,Y-10,w+16,20,NIGHT);
            fitted(X-w/2,Y+4,NORMAL,MUTED,wait,w);
        }
        return;
    }
    Point points[GPS_MAX_SV];
    for (int i = 0; i < count; ++i) {
        if (!(visible & (UINT32_C(1) << i))) continue;
        const GpsSatellite *s = &r->sv[i];
        float az = s->azimuth*0.01745329252f;
        float radius = R * (90-s->elev)/90.0f;
        points[i] = (Point){X + (int)roundf(radius*sinf(az)),Y - (int)roundf(radius*cosf(az))};
    }
    for (int k = 0; k <= count; ++k) {
        int selected = k == count;
        int i = selected ? m->selected-1 : k;
        if (i < 0 || i >= count || (!selected && i == m->selected-1)) continue;
        if (!(visible & (UINT32_C(1) << i))) continue;
        const GpsSatellite *s = &r->sv[i];
        int x = points[i].x, y = points[i].y;
        int crowded = 0;
        for (int j = 0; j < count; ++j) {
            if (i == j || !(visible & (UINT32_C(1) << j))) continue;
            int dx = x-points[j].x, dy = y-points[j].y;
            if (dx*dx+dy*dy < 19*19) crowded = 1;
        }
        uint32_t color = signal_color(s);
        if (crowded && !selected) {
            circle(x,y,5,NIGHT);
            circle(x,y,4,color);
        } else {
            char id[8];
            snprintf(id,sizeof(id),"%u",(unsigned)s->id);
            int size = s->id >= 100 ? 11 : 9;
            if (selected) circle(x,y,size+3,WHITE);
            circle(x,y,size+1,NIGHT);
            circle(x,y,size,color);
            centred(x,y+4,SMALL,NIGHT,id);
        }
    }
}

static void signal_graph(const Nav *n)
{
    const GpsMonitor *m = &n->receiver;
    const GpsReport *r = &m->data;
    char buf[64];
    int count = r->fix.satellites;
    int online = r->state == GPS_WORKING && n->gps != GPS_ERROR;
    circle(196,49,4,GOLD);
    text(206,53,NORMAL,MUTED,tr(GPS_VISIBLE));
    snprintf(buf,sizeof(buf),"%d",count);
    text(250,54,TITLE,WHITE,online ? buf : "-");
    circle(290,49,4,MINT);
    text(300,53,NORMAL,MUTED,tr(GPS_USED));
    snprintf(buf,sizeof(buf),"%d",r->used);
    text(371,54,TITLE,MINT,online ? buf : "-");
    text(429,53,SMALL,MUTED,tr(GPS_DBHZ));
    rect(192,61,276,1,GRID);
    if (!count) {
        const char *headline = tr(GPS_NO_SIGNAL);
        const char *sub = tr(GPS_ACTIVE);
        if (n->gps == GPS_ERROR && n->gps_error == GPS_TIMEOUT) {
            headline = tr(GPS_UNRESPONSIVE);
            sub = tr(GPS_TIMEOUT_DETAIL);
        } else if (n->gps == GPS_ERROR) {
            headline = error_reason(n->gps_error);
            snprintf(buf,sizeof(buf),tr(GPS_ERROR_CODE),(unsigned)n->gps_error);
            sub = buf;
        } else if (m->restoring) {
            headline = tr(GPS_CONNECTING);
            sub = tr(GPS_CHECKING);
        } else if (r->state != GPS_WORKING) {
            headline = r->state == GPS_ABSENT ? tr(GPS_NOT_FOUND) :
                       r->state == GPS_OTHER ? tr(GPS_CHECK_DEVICE) :
                       r->state == GPS_BUSY ? tr(GPS_STARTING) : tr(GPS_CHECK_RECEIVER);
            snprintf(buf,sizeof(buf),tr(GPS_USB_STATE),r->state);
            sub = buf;
        } else if (fixed(n)) {
            headline = tr(GPS_NO_LIST);
            sub = tr(GPS_HAS_FIX);
        }
        centred(330,93,TITLE,WHITE,headline);
        centred(330,115,NORMAL,MUTED,sub);
        return;
    }
    /* Every column uses the same scale, 0 to 60 dB-Hz. Always print
       the receiver's value, even if it exceeds the scale. */
    int base = m->selected ? (m->selected-1)/GPS_PAGE_SIZE*GPS_PAGE_SIZE : 0;
    for (int i = 0; i < GPS_PAGE_SIZE; ++i) {
        int idx = base+i, x = 203 + i*23;
        if (idx >= count) break;
        const GpsSatellite *s = &r->sv[idx];
        uint32_t c = signal_color(s);
        int selected = idx+1 == m->selected;
        if (selected) rect(x-10,63,21,74,COLOR(324961));
        int h = s->snr > 60 ? 40 : (s->snr*40+30)/60;
        rect(x-6,80,12,40,GRID);
        rect(x-6,120-h,12,h,c);
        snprintf(buf,sizeof(buf),"%u",(unsigned)s->snr);
        centred(x,75,SMALL,c,buf);
        snprintf(buf,sizeof(buf),"%02u",(unsigned)s->id);
        centred(x,133,SMALL,WHITE,buf);
        if (selected) rect(x-9,136,18,2,WHITE);
    }
}

static void metrics(const Nav *n, uint32_t visible)
{
    const GpsMonitor *m = &n->receiver;
    const GpsReport *r = &m->data;
    char hdop[48] = "-", alt[48] = "-", speed[48] = "-", info[112];
    if (fixed(n)) {
        if (isfinite(r->hdop)) snprintf(hdop,sizeof(hdop),"%.1f",(double)r->hdop);
        if (isfinite(r->altitude)) snprintf(alt,sizeof(alt),tr(GPS_ALT_VALUE),(double)r->altitude);
        if (r->speed_valid) snprintf(speed,sizeof(speed),tr(GPS_SPEED_VALUE),(double)r->fix.speed_kmh);
    }
    rect(192,140,276,1,GRID);
    text(193,155,NORMAL,MUTED,"HDOP");
    text(274,155,NORMAL,MUTED,tr(GPS_ALTITUDE));
    text(370,155,NORMAL,MUTED,tr(GPS_SPEED));
    fitted(193,175,TITLE,WHITE,hdop,73);
    fitted(274,175,TITLE,WHITE,alt,89);
    fitted(370,175,TITLE,WHITE,speed,98);

    if (m->selected) {
        const GpsSatellite *s = &r->sv[m->selected-1];
        if (visible & (UINT32_C(1) << (m->selected-1)))
            snprintf(info,sizeof(info),tr(GPS_ANGLES),
                     (unsigned)s->id,(unsigned)s->azimuth,(unsigned)s->elev);
        else snprintf(info,sizeof(info),tr(GPS_NO_ANGLES),(unsigned)s->id);
    } else if (fixed(n)) {
        char course[24] = "-";
        if (r->fix.course >= 0) snprintf(course,sizeof(course),"%d°",(int)roundf(r->fix.course)%360);
        snprintf(info,sizeof(info),tr(GPS_COORDS),r->fix.lat,r->fix.lon,course);
    } else if (n->gps == GPS_ERROR) {
        snprintf(info,sizeof(info),"%s",tr(GPS_HALTED));
    } else if (m->stale) {
        snprintf(info,sizeof(info),"%s",tr(GPS_LAST_REPLY));
    } else if (r->state != GPS_WORKING) {
        snprintf(info,sizeof(info),"%s",tr(GPS_NO_FIX));
    } else {
        snprintf(info,sizeof(info),"%s",tr(GPS_REQUIRED));
    }
    uint32_t color = m->selected ? signal_color(&r->sv[m->selected-1]) : MUTED;
    fitted(193,198,NORMAL,color,info,276);
}

static void diagnostic_line(int row,const char *label,const char *value,uint32_t color)
{
    int y=101+row*28;
    rect(14,y,452,1,GRID);
    fitted(18,y+19,NORMAL,MUTED,label,172);
    fitted(198,y+19,NORMAL,color,value,265);
}

static void diagnostics(const Nav *n)
{
    const GpsMonitor *m=&n->receiver;
    const GpsReport *r=&m->data;
    const GpsAssistance *a=&r->aid;
    char stamp[24]="-",signals[24],delay[32]="-",value[96];
    if (r->utc>=0) snprintf(stamp,sizeof(stamp),"%02d:%02d:%02d",r->utc/3600,r->utc/60%60,r->utc%60);
    int count=0;
    for (int i=0;i<r->fix.satellites;++i) count+=r->sv[i].snr>0;
    snprintf(signals,sizeof(signals),"%d / %d",count,r->fix.satellites);
    if (m->watching || m->stale)
        snprintf(delay,sizeof(delay),tr(GPS_SECONDS),m->now-(m->stale ? m->stamp_since : m->unchanged_since));
    const char *names[]={"UTC",tr(GPS_SIGNALS),tr(GPS_FROZEN)};
    const char *stats[]={stamp,signals,delay};
    for (int i=0;i<3;++i) {
        int x=14+i*153;
        rect(x,40,146,53,COLOR(192f46));
        centred(x+73,57,NORMAL,MUTED,names[i]);
        centred(x+73,83,TITLE,i==2 && nav_gps_retry(n) ? GOLD : WHITE,stats[i]);
    }
    const char *power=a->power==GPS_POWER_FULL ? tr(GPS_POWER_ACTIVE) :
                      a->power==GPS_POWER_UNKNOWN ? tr(GPS_POWER_UNKNOWN_LABEL) : tr(GPS_POWER_NORMAL);
    diagnostic_line(0,tr(GPS_POWER),power,a->power==GPS_POWER_FULL ? MINT : WHITE);
    const char *initial=a->seed==GPS_SEED_SENT ? tr(GPS_SEED_USED) :
                        a->seed==GPS_SEED_READY ? tr(GPS_SEED_LOADED) :
                        a->seed==GPS_SEED_FAILED ? tr(GPS_SEED_FAIL) :
                        a->seed==GPS_SEED_SKIPPED ? tr(GPS_SEED_UNUSED) : tr(GPS_SEED_EMPTY);
    diagnostic_line(1,tr(GPS_INITIAL),initial,a->seed==GPS_SEED_SENT ? MINT :
                    a->seed==GPS_SEED_FAILED ? GOLD : WHITE);
    diagnostic_line(2,tr(GPS_RECENT),a->position==GPS_POS_SAVED ? tr(GPS_SAVED) :
                    a->position==GPS_POS_ERROR ? tr(GPS_SAVE_FAILED) : tr(GPS_NOT_SAVED),
                    a->position==GPS_POS_SAVED ? MINT : a->position==GPS_POS_ERROR ? GOLD : WHITE);
    const char *storage=a->storage==GPS_MS_READY ? tr(GPS_MS_SELECTED) :
                        a->storage==GPS_MS_SAVED ? tr(GPS_SAVED) :
                        a->storage==GPS_MS_WAIT ? tr(GPS_MS_PENDING) :
                        a->storage==GPS_MS_ERROR ? tr(GPS_SAVE_FAILED) :
                        a->storage==GPS_MS_UNAVAILABLE ? tr(GPS_MS_MISSING) : "-";
    if (a->storage_error && a->storage!=GPS_MS_WAIT) {
        snprintf(value,sizeof(value),"%s  0x%08X",storage,(unsigned)a->storage_error);
        storage=value;
    }
    diagnostic_line(3,tr(GPS_AID_FILE),storage,a->storage==GPS_MS_SAVED ? MINT :
                    a->storage==GPS_MS_ERROR || a->storage==GPS_MS_UNAVAILABLE ? GOLD : WHITE);
}

void gps_panel(const Nav *n)
{
    const GpsMonitor *m = &n->receiver;
    int err = nav_gps_retry(n) || m->data.state < GPS_BUSY ||
              m->data.state > GPS_WORKING || (!fixed(n) && m->data.mode && m->data.quality);
    uint32_t color = err ? ALERT : fixed(n) && !n->gps_suspect ? MINT : GOLD;
    rect(0,0,WIDTH,HEIGHT,NIGHT);
    header(n,color);
    if (m->diagnostics && !m->confirm_move) diagnostics(n);
    else {
        uint32_t visible = gps_sky_mask(&m->data,fixed(n));
        sky(n,visible);
        signal_graph(n);
        metrics(n,visible);
    }
    rect(0,213,WIDTH,31,COLOR(192f46));
    rect(0,213,3,31,color);
    int move=!m->selected && nav_can_relocate(n,m->now);
    if (move) {
        char message[144];
        int metres=(int)roundf(hypotf(n->position.x-n->recovery.last.x,
                                      n->position.y-n->recovery.last.y));
        snprintf(message,sizeof(message),m->confirm_move ? tr(GPS_MOVE_PROMPT) :
                 tr(GPS_REVIEW_MOVE),metres);
        fitted(13,233,NORMAL,GOLD,message,457);
    } else if (m->selected && !n->gps_suspect && fixed(n)) {
        const GpsSatellite *s = &m->data.sv[m->selected-1];
        char detail[144];
        snprintf(detail,sizeof(detail),tr(GPS_DETAIL),
                 (unsigned)s->id,s->used == 1 ? tr(GPS_IN_FIX) : tr(GPS_NOT_IN_FIX),(unsigned)s->snr);
        fitted(13,233,NORMAL,signal_color(s),detail,457);
    } else fitted(13,233,NORMAL,color,m->diagnostics && fixed(n) && !n->gps_suspect &&
                  n->gps!=OUTSIDE ? tr(GPS_AID_HINT) : guidance(n),457);
    rect(0,FOOTER,WIDTH,HEIGHT-FOOTER,NAVY);
    if (move && m->confirm_move) {
        button(16,0,COLOR(ff8087),tr(CANCEL));
        button(332,1,COLOR(80baff),tr(GPS_MOVE_YES));
        return;
    }
    button(16,0,COLOR(ff8087),tr(GPS_TO_MAP));
    button(117,3,MINT,tr(GPS_TURN_OFF));
    if (m->selected && !nav_gps_retry(n)) button(232,1,COLOR(80baff),tr(GPS_OVERVIEW));
    else button(232,2,COLOR(f4a5d6),m->diagnostics ? tr(GPS_OVERVIEW) : tr(GPS_DIAGNOSTICS));
    if (nav_gps_retry(n)) button(359,1,COLOR(80baff),tr(GPS_RETRY));
    else if (move) button(367,1,COLOR(80baff),tr(GPS_MOVE));
    else if (!m->diagnostics && m->data.fix.satellites) {
        char page[48];
        if (m->selected) snprintf(page,sizeof(page),tr(GPS_INDEX),m->selected,m->data.fix.satellites);
        else snprintf(page,sizeof(page),"%s",tr(GPS_SATELLITES));
        pill(345,250,42,16,COLOR(364f66));
        text(354,262,SMALL,WHITE,"L / R");
        text(394,262,NORMAL,WHITE,page);
    }
}
