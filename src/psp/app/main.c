#include "lang.h"
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <psppower.h>
#include <psprtc.h>
#include <pspiofilemgr.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "input.h"
#include "street_names.h"

#include "ui.h"
#include "voice.h"
#include "player.h"
#include "standby.h"
#include "receiver.h"

#include "map_menu.h"
#include "journey.h"
#include "coordinate_panel.h"
#include "settings_panel.h"
#include "saved.h"
#include "theme.h"

PSP_MODULE_INFO("GPS_NAV", 0, 0, 21);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(128);
PSP_HEAP_SIZE_KB(14336);

static _Atomic int running = 1;

static int request_exit(int arg1, int arg2, void *common)
{
    (void)arg1;
    (void)arg2;
    (void)common;
    running = 0;
    return 0;
}

static int power_callback(int count, int flags, void *arg)
{
    (void)count;
    (void)arg;
    if (flags & PSP_POWER_CB_RESUME_COMPLETE) standby_notify(WAKE_COMPLETE);
    else if (flags & PSP_POWER_CB_RESUMING) standby_notify(WAKE_BEGIN);
    else if (flags & (PSP_POWER_CB_POWER_SWITCH | PSP_POWER_CB_SUSPENDING | PSP_POWER_CB_STANDBY))
        standby_notify(SLEEP_BEGIN);
    else return 0;
    player_stop(); /* Atomic cancellation only. No driver, file or UI calls here. */
    return 0;
}

static int callbacks(SceSize size, void *data)
{
    (void)size;
    (void)data;
    SceUID cb = sceKernelCreateCallback("Exit", request_exit, NULL);
    if (cb >= 0) sceKernelRegisterExitCallback(cb);
    cb = sceKernelCreateCallback("Power", power_callback, NULL);
    if (cb >= 0) scePowerRegisterCallback(-1, cb);
    while (running) sceKernelSleepThreadCB();
    return 0;
}

static void present(uint32_t *buffer)
{
    static int back;
    uint32_t *vram = (uint32_t *)((uintptr_t)sceGeEdramGetAddr() | 0x40000000u);
    uint32_t *frame = vram + back * (STRIDE*HEIGHT);
    memcpy(frame, buffer, STRIDE*HEIGHT*sizeof(*buffer));
    sceDisplaySetFrameBuf(frame, STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
    back ^= 1;
}

/* Store preferences on the emulated or physical Memory Stick. In PPSSPP
   the directory containing an EBOOT may be a read-only host0: mount. */
#define SETTINGS_DIR "ms0:/PSP/GPS_VEC"
#define SETTINGS_PATH SETTINGS_DIR "/settings.ini"
#define PLACES_PATH SETTINGS_DIR "/places.bin"
#define RESUME_PATH SETTINGS_DIR "/resume.log"

static Settings preferences;
static const char *selected_pack(const Settings *s)
{
    return pack_voice(s->language,s->voice);
}

static int load_voice(void)
{
    const char *path=pack_path(selected_pack(&preferences));
    return path && voice_open(path) ? VOICE_ON : VOICE_UNAVAILABLE;
}

static struct {
    Settings draft;
    int active, row, missing_voice, error;
    unsigned profile;
} editor;

static ThemeInfo sun;

/* UTC determines sunlight even when the route crosses a timezone. Local
   time is only needed to label today's events on the settings screen. */
static int read_utc(int *midnight,int *offset)
{
    pspTime clock;
    if (sceRtcGetCurrentClock(&clock,0)<0) return SOLAR_INVALID;
    int utc=solar_minutes(clock.year,clock.month,clock.day,clock.hour,clock.minutes);
    if (midnight && utc!=SOLAR_INVALID) {
        pspTime local;
        if (sceRtcGetCurrentClockLocalTime(&local)==0 && local.hour<24 && local.minutes<60) {
            /* The two RTC reads may straddle a minute boundary. */
            if (clock.seconds>local.seconds+30) ++utc;
            int date=solar_minutes(local.year,local.month,local.day,0,0);
            int start=utc-local.hour*60-local.minutes;
            if (date!=SOLAR_INVALID && abs(date-start)<=14*60) {
                *midnight=start;
                *offset=date-start;
            }
        }
    }
    return utc;
}

static int refresh_theme(unsigned now,const Nav *nav,const GeoPoint *preview,int force)
{
    static int previous=-1,showing;
    static unsigned checked;
    int mode=preferences.theme;
    int show=editor.active && editor.row==SET_THEME && editor.draft.theme==THEME_AUTO;
    int changed=mode!=previous || show!=showing;
    previous=mode;
    showing=show;
    if (mode!=THEME_AUTO && !show) return theme_update(mode,-1);
    static int utc,midnight,offset;
    if (changed || now-checked>=1000000u) {
        checked=now;
        midnight=SOLAR_INVALID;
        utc=read_utc(show ? &midnight : NULL,&offset);
    } else if (!force) return 0;
    ThemeLocation here=theme_location(nav,preview);
    static int minute,day;
    static ThemeLocation last;
    int moved=last.source!=here.source || last.point.lat!=here.point.lat ||
              last.point.lon!=here.point.lon;
    int update_hint=show && (changed || moved || day!=midnight);
    if (!changed && !moved && minute==utc && !update_hint) return 0;
    minute=utc;
    last=here;
    int dark=here.source ? solar_night(utc,here.point) : -1;
    int dirty=theme_update(mode,dark);
    if (update_hint) {
        /* Calculating the two displayed times is unnecessary in motion. */
        day=midnight;
        sun.source=here.source;
        sun.night=day==SOLAR_INVALID ? -1 : dark;
        sun.offset=offset;
        if (sun.night>=0) sun.events=solar_events(day,here.point);
        dirty=1;
    }
    return dirty;
}

static void apply_preferences(Nav *n)
{
    if (!n->map) return;
    if (n->voice!=VOICE_UNAVAILABLE)
        n->voice=preferences.muted ? VOICE_MUTED : VOICE_ON;
    n->north_up=preferences.north_up;
    if (n->follow && n->follow_zoom!=preferences.zoom && (n->playing || n->gps_locked))
        n->level=preferences.zoom;
    n->follow_zoom=preferences.zoom;
}

static void open_settings(const Nav *n,int row)
{
    editor.draft=preferences;
    editor.row=row;
    editor.profile=n->mode_menu ? n->mode_menu : n->mode;
    if (editor.profile!=FOOT && editor.profile!=BIKE) editor.profile=CAR;
    editor.active=1;
    editor.error=0;
    editor.missing_voice=!*selected_pack(&preferences);
    if (n->map) voice_cancel();
}

static void save_settings(Nav *n)
{
    unsigned changed=settings_changed_modes(&preferences,&editor.draft);
    if (((preferences.winter_mask^editor.draft.winter_mask)&FOOT) ||
        ((preferences.options[FOOT>>1]^editor.draft.options[FOOT>>1])&ROUTE_ROAD_MASK))
        changed|=CAR; /* The last walk is part of the driving plan. */
    RoadChange *change=NULL;
    settings_apply_routes(&editor.draft);
    if (preferences.winter_mask!=editor.draft.winter_mask && n->map && n->map->roads) {
        /* Validate the new profiles before committing. Keep both the
           old route and its open files intact on a missing/corrupt card. */
        if (!region_prepare_change(n->map,&change)) {
            settings_apply_routes(&preferences);
            editor.error=2;
            return;
        }
    }
    sceIoMkdir(SETTINGS_DIR,0777);
    if (!settings_save(&editor.draft,SETTINGS_PATH)) {
        region_finish_change(n->map,change,0);
        settings_apply_routes(&preferences);
        editor.error=1;
        return;
    }
    if (preferences.return_seconds!=editor.draft.return_seconds)
        n->pan_us=n->return_left=0;
    int reload=strcmp(selected_pack(&preferences),selected_pack(&editor.draft));
    preferences=editor.draft;
    map_set_departure(preferences.timetable,preferences.departure_date,preferences.departure_seconds);
    region_finish_change(n->map,change,1);
    if (n->map && (changed & n->mode)) nav_profile_changed(n);
    lang_set(preferences.language);
    if (n->map && (reload || n->voice==VOICE_UNAVAILABLE)) n->voice=load_voice();
    apply_preferences(n);
    editor.active=0;
}

static void draw_settings(uint32_t *frame)
{
    settings_draw(&editor.draft,editor.row,editor.profile,editor.missing_voice,editor.error,&sun,frame);
}

static int axis(int v)
{
    int s = v-128;
    return abs(s) < preferences.deadzone ? 0 : s / 22;
}

static void manual(Nav *n)
{
    if (n->gps != MANUAL) {
        receiver_stop();
        nav_disconnect(n);
    }
}

static int edit_settings(Nav *n,unsigned pressed,unsigned held,unsigned now)
{
    unsigned keys=input_repeat(held,pressed,now);
    if (!keys) return 0;
    editor.error=0;
    if (pressed & PSP_CTRL_CIRCLE) {
        lang_set(preferences.language);
        editor.active=0;
    }
    else if (pressed & PSP_CTRL_CROSS) save_settings(n);
    else if (pressed & PSP_CTRL_SQUARE) {
        settings_reset_page(&editor.draft,editor.row,editor.profile);
        if (editor.row>=SET_PROFILE && editor.row>=settings_visible_end(&editor.draft,editor.profile))
            editor.row=SET_DEPART;
        if (editor.missing_voice) editor.draft.muted=preferences.muted;
    } else if (pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) {
        editor.row=editor.row>=SET_PROFILE ? SET_RETURN : SET_PROFILE;
    } else if (keys & (PSP_CTRL_UP | PSP_CTRL_DOWN)) {
        int base=editor.row>=SET_PROFILE ? SET_PROFILE : 0;
        int rows=base ? settings_visible_end(&editor.draft,editor.profile)-base : SET_PROFILE;
        int delta=(keys & PSP_CTRL_UP) ? -1 : 1;
        editor.row=base+(editor.row-base+rows+delta)%rows;
    } else if (editor.row>=SET_PROFILE) {
        /* Holding a direction must not repeatedly flip an option. */
        unsigned adjust=(editor.row==SET_TRANSFER || editor.row>=SET_DEPART_DATE) ? keys : pressed;
        int step=!!(adjust & PSP_CTRL_RIGHT)-!!(adjust & PSP_CTRL_LEFT);
        if (editor.row==SET_DEPART_DATE && (held & PSP_CTRL_TRIANGLE)) step*=2;
        editor.profile=settings_route_adjust(&editor.draft,editor.profile,editor.row,step);
    } else if (!((editor.row==SET_VOICE || editor.row==SET_PACK) && editor.missing_voice)) {
        int step=!!(keys & PSP_CTRL_RIGHT)-!!(keys & PSP_CTRL_LEFT);
        settings_adjust(&editor.draft,editor.row,step);
    }
    if (editor.active) lang_set(editor.draft.language);
    return 1;
}

static unsigned gps_seconds(void)
{
    return (unsigned)(sceKernelGetSystemTimeWide()/1000000);
}

static void ensure_receiver(Nav *n)
{
    if (n->gps==MANUAL || n->gps==GPS_ERROR)
        receiver_start(n,0,gps_seconds());
}

static int read_pad(SceCtrlData *pad)
{
    if (sceCtrlPeekBufferPositive(pad,1)>0) return 1;
    sceKernelDelayThread(16000);
    return 0;
}

/* Best-effort breadcrumbs for a hard power-off on a real PSP. Only start
   after the map files are readable. One short log per GPS wake, never
   coordinates, timestamps or address strings, no writes on normal polls. */
static int tracing;

static void resume_log(const Nav *n, int begin)
{
    const char *event;
    if (begin) {
        tracing=n->receiver.restoring;
        if (!tracing) return;
        event="maps reopened, resuming GPS";
    } else {
        if (!tracing || n->receiver.restoring) return;
        if (n->gps==SEARCHING) {
            if (tracing>1) return;
            event="receiver replied, waiting for fix";
            tracing=2;
        } else {
            event=n->gps==MANUAL ? "GPS disabled" :
                  n->gps_error==GPS_TIMEOUT ? "GPS timeout" :
                  n->gps==GPS_ERROR ? "GPS error" :
                  n->gps_suspect ? "fix rejected" : "fix received";
            tracing=0;
        }
    }
    FILE *f=fopen(RESUME_PATH,begin ? "wb" : "ab");
    if (!f) { tracing=0; return; }
    fprintf(f,"%s, state=%d, error=0x%08X\n",event,n->receiver.data.state,(unsigned)n->gps_error);
    fclose(f);
}

/* Also used to restore temporarily closed files after a failed map switch.
   Only a real standby event should restart the GPS receiver. */
static void recover(Nav *n, Picker *picker, Map *target, Picker *search,
                    unsigned *held, uint32_t *frame)
{
    voice_cancel();
    n->notice=NOTICE_NONE;
    Addresses *book=n->map ? &picker->book : NULL;
    Addresses *other=search ? &search->book : NULL;
    unsigned attempts=0, failed=0;
    *held=~0u;
    input_reset_repeat();
    int restore=!standby_pending();
    while (running && (restore || standby_pending())) {
        if (standby_pending()) restore=0;
        unsigned ticket=restore ? standby_generation() : standby_ready(sceKernelGetSystemTimeLow());
        if (!restore && !ticket) {
            sceKernelDelayThread(20000);
            continue;
        }
        if (attempts>=4 && failed==ticket) {
            SceCtrlData pad;
            if (!read_pad(&pad)) continue;
            unsigned pressed=pad.Buttons & ~*held;
            *held=pad.Buttons;
            if (pressed & PSP_CTRL_CIRCLE) {
                running=0;
                break;
            }
            if (!(pressed & PSP_CTRL_CROSS)) {
                sceKernelDelayThread(20000);
                continue;
            }
        }
        /* Discard every old descriptor before opening the first new one.
           The OS may assign the same numbers after a remount. */
        map_release_files(n->map);
        map_release_files(n->detail);
        addresses_release_file(book);
        map_release_files(target);
        addresses_release_file(other);
        if (ticket!=standby_generation()) continue;
        int ok=map_reopen(n->map) && map_reopen(n->detail) &&
               addresses_reopen(book,nav_address_map(n)) &&
               map_reopen(target) && addresses_reopen(other,target);
        if (ticket!=standby_generation()) continue;
        if (!ok) {
            if (++attempts<4) {
                sceKernelDelayThread(250000);
                continue;
            }
            failed=ticket;
            ui_storage(frame);
            present(frame);
            continue;
        }
        *held=~0u;
        if (restore) break;
        receiver_resume(n,sceKernelGetSystemTimeLow(),gps_seconds());
        standby_finish(ticket);
        if (!standby_pending()) resume_log(n,1);
    }
}

/* Destination and waypoint browsers handle confirmation themselves.
   Do not send confirmation or auto-repeat to the normal map picker. */
static unsigned target_picker_keys(int stage,unsigned keys,unsigned pressed)
{
    if (stage==PICK_LOCATION)
        return pressed & (PSP_CTRL_SELECT | PSP_CTRL_CIRCLE | PSP_CTRL_RTRIGGER);
    return stage==PICK_PLACES ? keys : keys & ~PSP_CTRL_TRIANGLE;
}

/* Only movement may repeat in the lists. Holding a key must never undo
   a star, delete another entry, or select a button in a new dialog. */
static int picker_controls(Nav *n,Picker *s,unsigned keys,unsigned pressed,int choosing)
{
    if (!keys) return 0;
    if ((keys & PSP_CTRL_SELECT) && (s->stage!=PICK_LOCATION || choosing)) s->stage = PICK_OFF;
    else if (keys & PSP_CTRL_CIRCLE) saved_action(s,n->map,SAVED_BACK);
    else if (s->stage==PICK_PLACES) {
        enum SavedAction action;
        if (pressed & PSP_CTRL_CROSS) action=SAVED_OPEN;
        else if (pressed & PSP_CTRL_SQUARE) action=SAVED_MARK;
        else if (pressed & PSP_CTRL_START) action=SAVED_DELETE;
        else if (pressed & PSP_CTRL_TRIANGLE) action=SAVED_KEYBOARD;
        else if (pressed & (PSP_CTRL_LEFT|PSP_CTRL_RIGHT|PSP_CTRL_LTRIGGER|PSP_CTRL_RTRIGGER))
            action=SAVED_TAB;
        else if (keys & PSP_CTRL_UP) action=SAVED_UP;
        else if (keys & PSP_CTRL_DOWN) action=SAVED_DOWN;
        else return 0;
        saved_action(s,n->map,action);
    }
    else if ((keys & PSP_CTRL_TRIANGLE) && s->stage!=PICK_LOCATION) n->help = 1;
    else if (s->stage == PICK_LOCATION) {
        if (pressed & PSP_CTRL_RTRIGGER) saved_action(s,n->map,SAVED_MARK);
        else if (keys & (PSP_CTRL_CROSS | PSP_CTRL_START | PSP_CTRL_SQUARE | PSP_CTRL_TRIANGLE | PSP_CTRL_SELECT)) {
            int destination = !(keys & PSP_CTRL_SQUARE);
            Point point=s->location;
            if (!s->from_places && n->detail && !journey_project(n->detail,point,n->map,&point)) {
                s->stage=PICK_MISSING;
                return 1;
            }
            if (keys & PSP_CTRL_SELECT) {
                nav_show_place(n,point,s->label);
            } else if (keys & PSP_CTRL_TRIANGLE) {
                if (n->plan!=TRIP) n->plan=GOAL_ONLY;
                nav_forget_stops(n);
                nav_clear_parts(n);
                n->to=point;
                snprintf(n->destination,sizeof(n->destination),"%s",s->label);
                nav_from_gps(n,gps_seconds());
                ensure_receiver(n);
            } else {
                if (!destination) manual(n);
                nav_address(n,point,s->label,destination);
            }
            s->stage = PICK_OFF;
        }
    } else if (s->stage != PICK_MISSING) {
        int dx = !!(keys & PSP_CTRL_RIGHT) - !!(keys & PSP_CTRL_LEFT);
        int dy = !!(keys & PSP_CTRL_DOWN) - !!(keys & PSP_CTRL_UP);
        int step = !!(keys & PSP_CTRL_RTRIGGER) - !!(keys & PSP_CTRL_LTRIGGER);
        if (dx || dy || step) search_move(s,dx,dy,step);
        else if (keys & PSP_CTRL_START) {
            search_accept(s);
            if (s->stage==PICK_LOCATION) saved_result(s,nav_address_map(n));
        } else if (s->stage==PICK_STREET && !s->street_entry.text[0] &&
                   (pressed & PSP_CTRL_SQUARE)) saved_action(s,n->map,SAVED_LIST);
        else if (keys & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE)) {
            const Entry *e=search_entry(s);
            if ((keys & PSP_CTRL_SQUARE) || (pressed & PSP_CTRL_CROSS) ||
                !search_layout_key(s,e->x,e->y))
                search_type(s,keys & PSP_CTRL_SQUARE);
        }
    }
    return 1;
}

static int pan_zoom(Nav *n, SceCtrlData pad, unsigned pressed)
{
    int x = axis(pad.Lx), y = axis(pad.Ly);
    if (pad.Buttons & PSP_CTRL_LEFT) x = -2;
    if (pad.Buttons & PSP_CTRL_RIGHT) x = 2;
    if (pad.Buttons & PSP_CTRL_DOWN) y = 2;
    if (pad.Buttons & PSP_CTRL_UP) y = -2;
    if (x || y) nav_pan(n,x,y);
    if (n->cursor && (pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) n->pan_us=0;
    if ((pressed & PSP_CTRL_LTRIGGER) && n->level < map_max_zoom(n->map)) ++n->level;
    if ((pressed & PSP_CTRL_RTRIGGER) && n->level > 0) --n->level;
    return x || y || (pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER));
}

static int controls(Nav *n, Picker *s, SceCtrlData pad, unsigned pressed, unsigned now)
{
    if (n->mode_menu) {
        if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_SQUARE)) n->mode_menu=0;
        else if ((pressed & PSP_CTRL_TRIANGLE) && n->mode_menu!=MAP_CHOICE)
            open_settings(n,SET_PROFILE);
        else if (pressed & PSP_CTRL_CROSS) {
            unsigned choice=n->mode_menu;
            n->mode_menu=0;
            nav_set_mode(n,choice);
        } else if (pressed & PSP_CTRL_UP)
            n->mode_menu=n->mode_menu==CAR ? MAP_CHOICE : n->mode_menu>>1;
        else if (pressed & PSP_CTRL_DOWN)
            n->mode_menu=n->mode_menu==MAP_CHOICE ? CAR : n->mode_menu<<1;
        else return 0;
        return 1;
    }
    if (n->start_menu) {
        if (pressed & PSP_CTRL_TRIANGLE) {
            nav_from_gps(n,gps_seconds());
            ensure_receiver(n);
        } else if (pressed & PSP_CTRL_CROSS) {
            manual(n);
            n->center=n->start_point;
            nav_set(n,0);
            if (n->result==ROUTED) nav_overview(n);
        } else if (!(pressed & PSP_CTRL_CIRCLE)) return 0;
        n->start_menu=0;
        return 1;
    }
    if (n->receiver.open) {
        unsigned keys = input_repeat(pad.Buttons,pressed,now);
        if (n->receiver.confirm_move) {
            if (pressed & PSP_CTRL_CIRCLE) n->receiver.confirm_move=0;
            else if (pressed & PSP_CTRL_CROSS) {
                if (nav_relocate(n,gps_seconds())) n->receiver.open=0;
            } else return 0;
        } else if (pressed & PSP_CTRL_CIRCLE) n->receiver.open = 0;
        else if (pressed & PSP_CTRL_TRIANGLE) manual(n);
        else if (pressed & PSP_CTRL_SQUARE) {
            n->receiver.diagnostics=!n->receiver.diagnostics;
            n->receiver.selected=0;
        } else if ((pressed & PSP_CTRL_CROSS) && nav_gps_retry(n)) {
            receiver_start(n,1,gps_seconds());
        } else if ((pressed & PSP_CTRL_CROSS) && n->receiver.selected)
            n->receiver.selected = 0;
        else if ((pressed & PSP_CTRL_CROSS) && nav_can_relocate(n,gps_seconds()))
            nav_relocate(n,gps_seconds());
        else if (n->receiver.diagnostics) return 0;
        else if (keys & (PSP_CTRL_LEFT | PSP_CTRL_LTRIGGER)) nav_satellite(n,-1);
        else if (keys & (PSP_CTRL_RIGHT | PSP_CTRL_RTRIGGER)) nav_satellite(n,1);
        else return 0;
        return 1;
    }
    if (n->help) {
        if (pressed & (PSP_CTRL_SELECT | PSP_CTRL_TRIANGLE | PSP_CTRL_CIRCLE)) n->help = 0;
        else if (pressed & PSP_CTRL_LTRIGGER) open_settings(n,SET_RETURN);
        else if ((pressed & PSP_CTRL_START) && n->voice != VOICE_UNAVAILABLE) {
            open_settings(n,SET_VOICE);
            editor.draft.muted=!editor.draft.muted;
            save_settings(n);
        }
        else if (pressed & PSP_CTRL_SQUARE) {
            int voice = n->voice;
            manual(n);
            route_free(&n->route);
            nav_init(n,n->map);
            n->voice = voice;
            apply_preferences(n);
            s->stage = PICK_OFF;
        } else return 0;
        return 1;
    }
    if (s->stage != PICK_OFF) {
        unsigned keys = s->stage == PICK_LOCATION ? pressed : input_repeat(pad.Buttons,pressed,now);
        return picker_controls(n,s,keys,pressed,0);
    }
    if (pressed & PSP_CTRL_SELECT) {
        saved_begin(s);
        return 1;
    }
    if (pressed & PSP_CTRL_TRIANGLE) {
        if (n->gps == MANUAL) {
            n->follow = 1;
            n->cursor = 0;
            receiver_start(n,1,gps_seconds());
        } else n->receiver.open = 1;
        return 1;
    }
    if (pressed & PSP_CTRL_SQUARE) {
        n->mode_menu=n->mode;
        return 1;
    }
    int moved=pan_zoom(n,pad,pressed);
    if (pressed & PSP_CTRL_CIRCLE) {
        n->start_point=n->center;
        n->start_menu=1;
        return 1;
    }
    if (pressed & PSP_CTRL_CROSS) {
        if (n->plan!=TRIP && n->gps!=MANUAL) {
            n->plan=GOAL_ONLY;
            n->to=n->center;
            n->destination[0]=0;
            nav_from_gps(n,gps_seconds());
            ensure_receiver(n);
        } else nav_set(n,1);
    }
    if (pressed & PSP_CTRL_START) nav_play(n);
    return moved || pressed;
}

/* This browser owns only the target's tiles and address book. Backing out
   or failing to route cannot replace the active GPS session or its route. */
static int choose_finish(Journey *journey, Nav *nav, Picker *picker, Catalog *catalog,
                         unsigned *held, uint32_t *frame, const char **error)
{
    MapEntry *entry=&catalog->entries[catalog->selected];
    Map target;
    *error=NULL;
    if (!map_preview(&target,entry->path)) {
        *error=tr(READ_ERROR);
        return 0;
    }
    if (!journey_available(nav,&target)) {
        *error=tr(NO_LINK);
        map_close(&target);
        return 0;
    }
    Nav browse={.map=&target,.center=target.demo[1],.level=3};
    Picker search;
    /* The only address book in use in this modal browser is the target's.
       Keep the active map and GPS session, reclaim the old book on return. */
    search_free(picker);
    search_init_map(&search,&target);
    int dirty=1, planned=0;
    const char *message=NULL;
    while (running) {
        if (standby_pending()) {
            recover(nav,picker,&target,&search,held,frame);
            dirty=1;
            continue;
        }
        dirty |= refresh_theme(sceKernelGetSystemTimeLow(),nav,NULL,dirty);
        if (dirty) {
            ui_finish(&browse,&search,message,frame);
            present(frame);
            dirty=0;
        }
        SceCtrlData pad;
        if (!read_pad(&pad) || standby_pending()) continue;
        unsigned pressed=pad.Buttons & ~*held;
        *held=pad.Buttons;
        int address=search.stage==PICK_LOCATION;
        if ((address || search.stage==PICK_OFF) &&
            (pressed & (PSP_CTRL_CROSS | PSP_CTRL_START | PSP_CTRL_TRIANGLE))) {
            Point goal=address ? search.location : browse.center;
            char label[sizeof(target.city)+ADDRESS_SIZE+2];
            int len=snprintf(label,sizeof(label),"%s, %s",target.city,search.label);
            /* ADR2 already includes the locality, which can differ from
               the region selected in the catalogue. */
            const char *name=target.city;
            if (address) name=target.regional || len>=(int)sizeof(nav->destination)
                               ? search.label : label;
            int live=(pressed & PSP_CTRL_TRIANGLE) || nav->gps_pending;
            ui_finish(&browse,&search,live ? tr(ORIGIN_STARTING) : tr(CALCULATING),frame);
            present(frame);
            /* Planning needs only the target's projection. Leave room for
               the remote road graph, timetable and border index. */
            map_release_files(&target);
            addresses_release_file(&search.book);
            unsigned seconds=gps_seconds();
            message=journey_plan(journey,nav,picker,catalog,&target,goal,name,live ? &seconds : NULL);
            if (!message) {
                if (live) ensure_receiver(nav);
                planned=1;
                break;
            }
            if (!map_reopen(&target) || !addresses_reopen(&search.book,&target)) {
                *error=tr(READ_ERROR);
                break;
            }
            dirty=1;
        } else if (search.stage!=PICK_OFF) {
            unsigned keys=address ? pressed : input_repeat(pad.Buttons,pressed,sceKernelGetSystemTimeLow());
            keys=target_picker_keys(search.stage,keys,pressed);
            if (picker_controls(&browse,&search,keys,pressed & keys,1)) {
                dirty=1;
                message=NULL;
            }
        } else if (pressed & PSP_CTRL_CIRCLE) break;
        else if (pressed & PSP_CTRL_SELECT) {
            saved_begin(&search);
            message=NULL;
            dirty=1;
        } else if (pan_zoom(&browse,pad,pressed)) {
            message=NULL;
            dirty=1;
        }
        if (search.stage==PICK_MISSING) {
            search.stage=PICK_OFF;
            message=tr(NO_ADDRESS);
        }
        if (!dirty) sceDisplayWaitVblankStart();
    }
    search_free(&search);
    map_close(&target);
    if (!picker->ids) search_init_map(picker,nav_address_map(nav));
    return planned;
}

/* The route, GPS session and address index remain valid until commit.
   A shared city descriptor only changes the local directory and demo.
   Move ownership of the live atlas instead of opening a duplicate cache. */
static int open_selection(Map *next,const char *path,Nav *nav,Picker *picker,
                          unsigned *held,uint32_t *frame)
{
    Map *active=nav->map;
    if (!active) return map_open(next,path);
    if (!map_probe(next,path)) return 0;
    if (map_same_atlas(active,next)) {
        next->generation=active->generation;
        next->vector_tiles=active->vector_tiles;
        memcpy(next->palette,active->palette,sizeof(next->palette));
        next->tiles=active->tiles;
        next->roads=active->roads;
        active->tiles=active->roads=NULL;
        return 1;
    }

    /* A VTA2 atlas can hold six streams plus addresses and road options.
       Release the handles first, keeping the old indexes for rollback. */
    map_release_files(active);
    map_release_files(nav->detail);
    addresses_release_file(&picker->book);
    if (map_open(next,path)) return 1;
    recover(nav,picker,NULL,NULL,held,frame);
    return 0;
}

/* Transfer a successfully opened map to the session. A shared city can
   choose a different address book, so finish the handoff before loading it. */
static void activate_map(Map *map,Map *next,Nav *nav,Picker *picker,Journey *journey,Catalog *catalog)
{
    int loaded=nav->map!=NULL;
    int voice=VOICE_UNAVAILABLE;
    if (loaded) {
        voice=nav->voice;
        if (nav->gps!=MANUAL) receiver_stop();
        journey_close(journey);
        search_free(picker);
        route_free(&nav->route);
        map_close(map);
    }
    *map=*next;
    nav_init_map(nav,map);
    *picker=(Picker){0};
    if (map->regional==2 && map->shared[0]) {
        journey_index(journey,map,catalog);
        journey_sync(journey,nav,picker);
    }
    catalog_free(catalog);
    if (!nav->detail) search_init_map(picker,map);
    nav->voice=loaded ? voice : load_voice();
    apply_preferences(nav);
}

/* Keep the active route while browsing. Commit only after a successful open. */
static int choose_map(Map *map, Nav *nav, Picker *picker, Journey *journey,
                      uint32_t *frame, unsigned *held)
{
    Catalog c = {0};
    int loaded = nav->map != NULL;
    const char *error=NULL;
    char current[MAP_PATH]={0};
    if (loaded) map_path(nav_address_map(nav),"map.bin",current);
    if (loaded) voice_cancel();
    catalog_scan(&c,current);
    /* Keep standalone folders from earlier releases directly launchable. */
    int single = !loaded && c.count==1 && !strcmp(c.entries[0].path,"map.bin");
    int dirty=1, scrolling=0;
    const unsigned vertical=PSP_CTRL_UP | PSP_CTRL_DOWN, horizontal=PSP_CTRL_LEFT | PSP_CTRL_RIGHT;
    while (running) {
        if (standby_pending()) {
            recover(nav,picker,NULL,NULL,held,frame);
            dirty=1;
            continue;
        }
        const MapEntry *entry=c.count ? &c.entries[c.selected] : NULL;
        const GeoPoint *preview=entry && !entry->problem ? &entry->start : NULL;
        dirty |= refresh_theme(sceKernelGetSystemTimeLow(),nav,preview,dirty);
        if (dirty && !single) {
            if (editor.active) draw_settings(frame);
            else map_menu_draw(&c,loaded,nav->detail!=NULL,scrolling,error,frame);
            present(frame);
            dirty=0;
        }
        SceCtrlData pad;
        if (!read_pad(&pad) || standby_pending()) continue;
        unsigned pressed = pad.Buttons & ~*held;
        *held = pad.Buttons;
        if (editor.active) {
            dirty=edit_settings(nav,pressed,*held,sceKernelGetSystemTimeLow());
            if (!dirty) sceDisplayWaitVblankStart();
            continue;
        }
        unsigned keys = input_repeat(pad.Buttons,pressed,sceKernelGetSystemTimeLow());
        /* Defer the preview while traversing a large catalog. Selection,
           opening and planning still operate on the highlighted entry. */
        if (scrolling && !(pad.Buttons & (vertical | horizontal))) {
            scrolling=0;
            dirty=1;
        }
        if (single) {
            single=0;
            pressed=PSP_CTRL_CROSS;
            dirty=1;
        }
        if (pressed & PSP_CTRL_CIRCLE) break;
        if (keys) error=NULL;
        if (pressed & PSP_CTRL_SELECT) {
            open_settings(nav,SET_RETURN);
            dirty=1;
        } else if (pressed & PSP_CTRL_SQUARE) {
            catalog_scan(&c,current);
            scrolling=0;
            dirty=1;
        } else if (loaded && c.count && (pressed & PSP_CTRL_TRIANGLE) &&
                   !c.entries[c.selected].problem) {
            if (choose_finish(journey,nav,picker,&c,held,frame,&error)) {
                catalog_free(&c);
                return 1;
            }
            dirty=1;
        } else if (c.count && (pressed & (PSP_CTRL_CROSS | PSP_CTRL_START))) {
            MapEntry *e=&c.entries[c.selected];
            if (c.selected==c.active && !nav->detail) break;
            if (!e->problem) {
                map_menu_loading(e,frame);
                present(frame);
                Map next;
                if (open_selection(&next,e->path,nav,picker,held,frame)) {
                    activate_map(map,&next,nav,picker,journey,&c);
                    return 1;
                }
                error=tr(MAP_OPEN_ERROR);
                dirty=1;
            }
        } else if ((keys & vertical) || (c.count>MAP_MENU_ROWS && (keys & horizontal))) {
            if (keys & vertical) catalog_move(&c,keys & PSP_CTRL_DOWN ? 1 : -1);
            else map_menu_page(&c,keys & PSP_CTRL_RIGHT ? 1 : -1);
            scrolling=c.count>MAP_MENU_ROWS;
            dirty=1;
        }
        if (!dirty) sceDisplayWaitVblankStart();
    }
    catalog_free(&c);
    return loaded;
}

#include "waypoint_editor.inc"

int main(void)
{
    SceUID t = sceKernelCreateThread("ExitThread", callbacks, 0x11, 0x1000, 0, NULL);
    if (t >= 0) sceKernelStartThread(t, 0, NULL);
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    sceDisplaySetMode(0, WIDTH, HEIGHT);
    static uint32_t frame[STRIDE*HEIGHT] __attribute__((aligned(64)));
    Map map;
    Nav nav={0};
    Picker picker;
    Journey journey={0};
    settings_load(&preferences,SETTINGS_PATH);
    settings_apply_routes(&preferences);
    map_set_departure(preferences.timetable,0,0);
    packs_scan(voice_probe);
    lang_set(preferences.language);
    strcpy(preferences.language,lang_code());
    if (!pack_path(preferences.voice)) strcpy(preferences.voice,"auto");
    sceIoMkdir(SETTINGS_DIR,0777);
    saved_init(PLACES_PATH);
    unsigned held=0;
    MapInput input={0};
    int loaded = choose_map(&map,&nav,&picker,&journey,frame,&held);
    unsigned last = sceKernelGetSystemTimeLow();
    int dirty = 1;
    Maneuver next = {0};
    float demo_speed = DEMO_SPEED;
    while (running && loaded) {
        if (standby_pending()) {
            recover(&nav,&picker,NULL,NULL,&held,frame);
            input=(MapInput){0};
            last=sceKernelGetSystemTimeLow();
            dirty=1;
            continue;
        }
        unsigned now = sceKernelGetSystemTimeLow();
        unsigned dt = now-last;
        last = now;
        SceCtrlData pad;
        if (!read_pad(&pad) || standby_pending()) continue;
        unsigned pressed = pad.Buttons & ~held;
        held = pad.Buttons;
        int on_map = !editor.active && !nav.receiver.open && !nav.help &&
                     !nav.start_menu && !nav.mode_menu && picker.stage==PICK_OFF;
        MapActions actions=map_input(&input,on_map,held,pressed,now);
        pressed=actions.pressed;
        if (actions.maps || (!editor.active && nav.help && (pressed & PSP_CTRL_RTRIGGER))) {
            choose_map(&map,&nav,&picker,&journey,frame,&held);
            last=sceKernelGetSystemTimeLow();
            dirty=1;
            demo_speed=DEMO_SPEED;
            continue;
        }
        if (actions.settings) {
            open_settings(&nav,SET_RETURN);
            dirty=1;
        }
        if (actions.waypoints || (!editor.active && nav.mode_menu && (pressed & PSP_CTRL_START))) {
            nav.mode_menu=0;
            edit_waypoints(&journey,&nav,&picker,frame,&held);
            last=sceKernelGetSystemTimeLow();
            dirty=1;
            continue;
        }
        if (editor.active) dirty |= edit_settings(&nav,pressed,held,now);
        else dirty |= controls(&nav,&picker,pad,pressed,now);
        if (dirty && !editor.active) search_language(&picker);
        if (standby_pending()) continue;
        dirty |= receiver_tick(&nav,sceKernelGetSystemTimeLow(),gps_seconds());
        if (standby_pending()) continue;
        if (tracing && dirty) resume_log(&nav,0);
        int paused = editor.active || nav.help || nav.start_menu || nav.mode_menu ||
                     picker.stage != PICK_OFF;
        float seconds = (dt > 250000u ? 250000u : dt) / 1000000.0f;
        if (nav.playing && !paused && !(pressed & PSP_CTRL_START)) {
            nav_advance(&nav, seconds * demo_speed / DEMO_SPEED);
            dirty = 1;
        }
        dirty |= refresh_theme(now,&nav,NULL,dirty && (!nav.playing || pressed));
        int panning=axis(pad.Lx) || axis(pad.Ly) ||
            (held & (PAD_DIRECTIONS|PAD_TRIGGERS)) || (pressed & PAD_TRIGGERS);
        int interactive=on_map && !paused && !nav.receiver.open && !input.select.button;
        dirty |= nav_follow_tick(&nav,panning ? 0 : dt,preferences.return_seconds,interactive);
        if (dirty) {
            journey_sync(&journey,&nav,&picker);
            next = maneuver_next(&nav);
        }
        /* GPS fixes arrive once a second. Animate the view between them
           without changing routing progress or the timing of prompts. */
        if (!paused) dirty |= heading_update(&nav,seconds);
        if (standby_pending()) continue;
        demo_speed = voice_update(&nav, next, paused);
        if (nav.playing || nav.gps == GPS_OK || nav.gps == OUTSIDE ||
            (nav.gps == SEARCHING && nav.receiver.data.state >= GPS_BUSY)) scePowerTick(0);
        if (dirty) {
            if (editor.active) draw_settings(frame);
            else ui_draw(&nav,&picker,next,frame);
            present(frame);
            dirty = 0;
        } else {
            sceDisplayWaitVblankStart();
        }
    }
    receiver_shutdown();
    if (loaded) {
        voice_close();
        search_free(&picker);
        journey_close(&journey);
        route_free(&nav.route);
        map_close(&map);
    }
    sceKernelExitGame();
    return 0;
}
