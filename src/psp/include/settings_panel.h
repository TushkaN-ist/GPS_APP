#ifndef GPS_SETTINGS_PANEL_H
#define GPS_SETTINGS_PANEL_H

#include <stdint.h>
#include "theme.h"

void settings_draw(const Settings *s, int selected, unsigned profile, int voice_unavailable, int error,
                   const ThemeInfo *sun, uint32_t *frame);

#endif
