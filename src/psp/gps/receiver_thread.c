/* PSP thread ownership for the asynchronous USB receiver. The command
   queue and response handling are independent of the platform in receiver.c. */
#include <pspkernel.h>
#include "receiver.h"
#include "standby.h"

static SceUID gps_worker = -1;
static _Atomic int gps_closing;

static int gps_thread(SceSize size, void *data)
{
    (void)size;
    (void)data;
    while (!gps_closing) {
        receiver_work();
        if (!gps_closing) sceKernelSleepThread();
    }
    if (!standby_pending()) gps_stop();
    return 0;
}

int receiver_wake(void)
{
    if (gps_worker >= 0) return sceKernelWakeupThread(gps_worker);
    gps_worker = sceKernelCreateThread("Receiver",gps_thread,0x22,0x6000,PSP_THREAD_ATTR_USER,NULL);
    if (gps_worker < 0) return gps_worker;
    int result = sceKernelStartThread(gps_worker,0,NULL);
    if (result < 0) {
        sceKernelDeleteThread(gps_worker);
        gps_worker = -1;
    }
    return result;
}

void receiver_shutdown(void)
{
    if (gps_worker < 0) return;
    gps_closing = 1;
    sceKernelWakeupThread(gps_worker);
    /* A blocked driver must not trap HOME. Never tear down its modules
       concurrently or kill a thread executing inside the firmware. */
    SceUInt timeout = 500000;
    if (sceKernelWaitThreadEnd(gps_worker,&timeout) >= 0)
        sceKernelDeleteThread(gps_worker);
}
