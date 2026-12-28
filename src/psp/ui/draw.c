#include "draw.h"
#include "ui_font.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static uint32_t *screen;

void draw_begin(uint32_t *frame) { screen = frame; }

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

void pixel(int x, int y, uint32_t c, unsigned a)
{
    if ((unsigned)x >= WIDTH || (unsigned)y >= HEIGHT || !a) return;
    uint32_t *dst = screen + y * STRIDE + x;
    if (a >= 255) {
        *dst = c;
    } else {
        unsigned b = 256-a;
        uint32_t rb = (c & 0xff00ff)*a + (*dst & 0xff00ff)*b;
        uint32_t g = (c & 0xff00)*a + (*dst & 0xff00)*b;
        *dst = 0xff000000 | ((rb >> 8) & 0xff00ff) | ((g >> 8) & 0xff00);
    }
}

void rect(int x, int y, int w, int h, uint32_t c)
{
    for (int j = max(0,y); j < min(HEIGHT,y+h); ++j)
        for (int i = max(0,x); i < min(WIDTH,x+w); ++i)
            screen[j*STRIDE+i] = c;
}

void circle(int x, int y, int r, uint32_t c)
{
    if (x+r < 0 || y+r < 0 || x-r >= WIDTH || y-r >= HEIGHT) return;
    for (int j = -r; j <= r; ++j)
        for (int i = -r; i <= r; ++i) {
            int d = r*r - i*i - j*j;
            if (d >= -r) pixel(x+i, y+j, c, min(255, 128 + d*128/r));
        }
}

void pill(int x, int y, int w, int h, uint32_t c)
{
    int r = h/2;
    circle(x+r, y+r, r, c);
    circle(x+w-r, y+r, r, c);
    rect(x+r, y, w-2*r, 2*r+1, c);
}

/* Draw round-ended strokes in screen space. Only scan visible pixels on
   the major axis, even when a long street runs off screen at maximum zoom. */
void line(int x, int y, int u, int v, int r, uint32_t color)
{
    if (max(x,u)+r < 0 || min(x,u)-r >= WIDTH ||
        max(y,v)+r < 0 || min(y,v)-r >= HEIGHT) return;
    circle(x, y, r, color);
    circle(u, v, r, color);
    int vertical = abs(u-x) < abs(v-y);
    int a = vertical ? y : x, b = vertical ? v : u;
    int p = vertical ? x : y, q = vertical ? u : v;
    if (a == b) return;
    float slope = (float)(q-p) / (b-a);
    float radius = r * sqrtf(1 + slope*slope);
    int end = min(vertical ? HEIGHT-1 : WIDTH-1, max(a,b));
    for (int i = max(0,min(a,b)); i <= end; ++i) {
        float center = p + slope*(i-a);
        int start = (int)floorf(center-radius);
        int last = (int)ceilf(center+radius);
        for (int j = start; j <= last; ++j) {
            float alpha = radius + 0.5f - fabsf(j-center);
            if (alpha > 0) pixel(vertical ? j : i, vertical ? i : j, color,
                                 alpha >= 1 ? 255 : (unsigned)(alpha*255));
        }
    }
}

int text(int x, int baseline, int size, uint32_t color, const char *str)
{
    const unsigned char *s = (const unsigned char *)str;
    while (*s) {
        const uint8_t *bitmap;
        const uint8_t *g = ui_glyph(&s,size,&bitmap);
        if (color) {
            uint32_t offset;
            memcpy(&offset, g, sizeof(offset));
            const uint8_t *alpha = bitmap + offset;
            for (int j = 0; j < g[6]; ++j)
                for (int i = 0; i < g[5]; ++i)
                    pixel(x+(int8_t)g[7]+i, baseline+(int8_t)g[8]+j, color, *alpha++);
        }
        x += g[4];
    }
    return x;
}

int width(int size, const char *str) { return text(0,0,size,0,str); }

void fitted(int x, int baseline, int size, uint32_t color, const char *str, int space)
{
    if (width(size,str) <= space) {
        text(x,baseline,size,color,str);
        return;
    }
    char tmp[256];
    int left = space - width(size,"...");
    const unsigned char *p = (const unsigned char *)str;
    size_t keep = 0;
    while (*p) {
        left -= ui_glyph(&p,size,NULL)[4];
        size_t used = p - (const unsigned char *)str;
        if (left < 0 || used > sizeof(tmp)-4) break;
        keep = used;
    }
    memcpy(tmp,str,keep);
    memcpy(tmp+keep,"...",4);
    text(x,baseline,size,color,tmp);
}

void button(int x, int shape, uint32_t c, const char *name)
{
    int y = 258;
    if (shape == 0) {
        circle(x,y,6,c);
        circle(x,y,4,NAVY);
    } else if (shape == 1) {
        line(x-4,y-4,x+4,y+4,1,c);
        line(x+4,y-4,x-4,y+4,1,c);
    } else if (shape == 2) {
        rect(x-5,y-5,11,11,c);
        rect(x-3,y-3,7,7,NAVY);
    } else {
        line(x,y-6,x-6,y+4,1,c);
        line(x,y-6,x+6,y+4,1,c);
        line(x-6,y+4,x+6,y+4,1,c);
    }
    text(x+11,y+4,NORMAL,WHITE,name);
}
