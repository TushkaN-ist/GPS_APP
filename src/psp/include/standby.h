#ifndef APP_STANDBY_H
#define APP_STANDBY_H

enum { SLEEP_BEGIN = 1, WAKE_BEGIN, WAKE_COMPLETE };

/* Single producer: PSP power callback. No device I/O from the callback. */
void standby_notify(unsigned event);
unsigned standby_generation(void);
int standby_pending(void);

/* Main thread only. A nonzero ticket permits reopening files. A second
   sleep during recovery leaves another ticket outstanding. */
unsigned standby_ready(unsigned now_us);
void standby_finish(unsigned ticket);

#endif
