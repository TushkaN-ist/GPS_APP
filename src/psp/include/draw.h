#ifndef APP_DRAW_H
#define APP_DRAW_H

#include "view.h"

/* PSP display mode 8888 stores red in the low byte. */
#define COLOR(c) (0xff000000u | ((0x##c & 255u) << 16) | (0x##c & 0xff00u) | (0x##c >> 16))
#define NAVY COLOR(13263b)
#define WHITE COLOR(ffffff)
#define MUTED COLOR(b5c5d6)
#define MINT COLOR(65efd0)
#define BLUE COLOR(265bf2)
#define RED COLOR(e94250)
#define GOLD COLOR(ffcf7a)
#define NIGHT_PANEL COLOR(0d192a)
#define NIGHT_INK COLOR(c5d7e8)

enum { SMALL, NORMAL, TITLE, LARGE };

void draw_begin(uint32_t *frame);
void pixel(int x, int y, uint32_t c, unsigned a);
void rect(int x, int y, int w, int h, uint32_t c);
void circle(int x, int y, int r, uint32_t c);
void pill(int x, int y, int w, int h, uint32_t c);
void line(int x, int y, int u, int v, int r, uint32_t color);
int text(int x, int baseline, int size, uint32_t color, const char *str);
int width(int size, const char *str);
void fitted(int x, int baseline, int size, uint32_t color, const char *str, int space);
void button(int x, int shape, uint32_t c, const char *name);

#endif
