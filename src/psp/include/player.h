#ifndef GPS_PLAYER_H
#define GPS_PLAYER_H

#include <stdint.h>

/* Call from the main thread. PCM is signed 16-bit mono at 44100 Hz.
   Counts are samples. Keep both clips in memory until player_close succeeds. */
int player_open(void);
/* Returns 0 instead of queueing a prompt if one is already playing.
   Use NULL, 0 for an absent second clip. */
int player_say(const int16_t *first, uint32_t first_count,
               const int16_t *second, uint32_t second_count);
int player_busy(void);
/* Also safe from a power callback. A submitted block may finish playing. */
void player_stop(void);
/* Returns 0 if the worker has not exited yet. The caller must retain PCM. */
int player_close(void);

#endif
