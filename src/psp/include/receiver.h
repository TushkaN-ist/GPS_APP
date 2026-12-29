#ifndef APP_RECEIVER_H
#define APP_RECEIVER_H

#include "nav.h"

/* UI thread. USB commands supersede any older reply, never the running
   call itself. No PSP firmware calls or waits on this side of the queue. */
void receiver_start(Nav *nav, int panel, unsigned seconds);
void receiver_stop(void);
void receiver_resume(Nav *nav, unsigned now, unsigned seconds);
int receiver_tick(Nav *nav, unsigned now, unsigned seconds);

/* The platform wakes one persistent worker for each command. */
int receiver_wake(void);
void receiver_work(void);
void receiver_shutdown(void);

#endif
