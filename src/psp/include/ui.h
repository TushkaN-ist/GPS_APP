#ifndef APP_UI_H
#define APP_UI_H
#include "maneuver.h"
#include "search.h"
#include "view.h"

void ui_waypoint(Nav *n,const Picker *s,const char *message,uint32_t *frame);
void ui_finish(Nav *n, const Picker *s, const char *message, uint32_t *frame);
void ui_draw(Nav *nav, const Picker *picker, Maneuver next, uint32_t *frame);
void ui_storage(uint32_t *frame);
void ui_snowflake(int x,int y,uint32_t ink);
void ui_profile_icon(int x,int y,unsigned mode,uint32_t ink,uint32_t bg);
void gps_panel(const Nav *nav);
const char *gps_caption(const Nav *nav);
#endif
