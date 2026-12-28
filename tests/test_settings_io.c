/* Run the PSP implementation against a two-file Memory Stick with
   short transfers, open/read/write/close faults and damaged readback. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>
#include "settings.h"
#include "map.h"
#define __psp__ 1
#include "../src/psp/app/settings.c"

#define INI "ms0:/PSP/GPS_VEC/settings.ini"
#define BUSY ((int)0x80020320u)
typedef struct { char bytes[256]; unsigned len; } Slot;
static Slot slots[2];
enum { NORMAL, OPEN_FAIL, READ_FAIL, PREV_FAIL, WRITE_FAIL, VERIFY_FAIL, CLOSE_FAIL };
static int fault,once,opened,writing,writes,waits;
static unsigned pos;

static int inject(int error)
{
    if (fault!=error) return 0;
    if (once) fault=NORMAL;
    return 1;
}

SceUID sceIoOpen(const char *file,int flags,int mode)
{
    (void)mode;
    assert(!opened);
    int index=!!strcmp(file,INI);
    if (index) assert(!strcmp(file,INI ".bak"));
    if (inject(OPEN_FAIL)) return BUSY;
    writing=!!(flags&PSP_O_WRONLY);
    if (writing) {
        assert((flags&PSP_O_TRUNC) && (flags&PSP_O_CREAT));
        slots[index].len=0;
        ++writes;
    } else if (!slots[index].len) return FILE_ABSENT;
    pos=0;
    return opened=index+1;
}

int sceIoRead(SceUID fd,void *data,SceSize size)
{
    assert(fd==opened && !writing);
    Slot *s=&slots[fd-1];
    if (pos && inject(READ_FAIL)) return BUSY;
    if (size>17) size=17;
    if (size>s->len-pos) size=s->len-pos;
    memcpy(data,s->bytes+pos,size);
    pos+=size;
    return (int)size;
}

int sceIoWrite(SceUID fd,const void *data,SceSize size)
{
    assert(fd==opened && writing);
    Slot *s=&slots[fd-1];
    if (pos && inject(fd==1 ? WRITE_FAIL : PREV_FAIL)) return BUSY;
    if (size>13) size=13;
    assert(pos+size<=sizeof(s->bytes));
    memcpy(s->bytes+pos,data,size);
    if (!pos && fd==1 && inject(VERIFY_FAIL)) s->bytes[0]='?';
    pos+=size;
    s->len=pos;
    return (int)size;
}

int sceIoClose(SceUID fd)
{
    assert(fd==opened);
    opened=0;
    return !writing && inject(CLOSE_FAIL) ? BUSY : 0;
}

int sceKernelDelayThread(SceUInt delay)
{
    assert(!opened && delay && delay<=100000);
    ++waits;
    return 0;
}

int main(void)
{
    Settings a=settings_defaults(),b,loaded;
    a.winter_mask=FOOT;
    a.options[0]=10;
    a.options[1]=321;
    a.timetable=0;
    b=a;
    b.options[2]=63;
    b.parking=PARK_PAID;
    assert(settings_save(&a,INI) && writes==1);
    assert(settings_save(&a,INI) && writes==1);
    static const int stage[]={SAVE_OK,SAVE_READ,SAVE_READ,SAVE_PREVIOUS,SAVE_WRITE,SAVE_VERIFY,SAVE_READ};
    for (int fail=OPEN_FAIL;fail<=CLOSE_FAIL;fail++) {
        fault=fail;
        once=waits=writes=0;
        assert(!settings_save(&b,INI) && !opened && waits==1);
        SettingsIssue e=settings_last_error();
        assert(e.stage==stage[fail]);
        assert(e.code==(fail==VERIFY_FAIL ? 0u : (unsigned)BUSY));
        if (e.stage==SAVE_READ) assert(!writes);
        fault=NORMAL;
        assert(settings_load(&loaded,INI) && !settings_changed_modes(&loaded,&a));
        /* Recovery works in the same process, without abandoning the draft. */
        assert(settings_save(&b,INI) && settings_last_error().stage==SAVE_OK);
        assert(settings_load(&loaded,INI) && !settings_changed_modes(&loaded,&b));
        assert(settings_save(&a,INI));
        fault=fail;
        once=1;
        waits=0;
        assert(settings_save(&b,INI) && !opened && waits==1);
        assert(settings_last_error().stage==SAVE_OK && settings_load(&loaded,INI));
        assert(!settings_changed_modes(&loaded,&b));
        assert(settings_save(&a,INI));
    }
    puts("PSP settings I/O: partial transfers, failure diagnostics, retry and recovery passed.");
    return 0;
}
