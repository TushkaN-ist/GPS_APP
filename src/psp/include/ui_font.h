#ifndef GPS_UI_FONT_H
#define GPS_UI_FONT_H

#include <stdint.h>

/* Keep the atlas font's fixed IDs independent of extra UI characters.
   Both fonts are baked by src/tools/Art.cs and embedded in the EBOOT. */
extern const uint8_t font_data[];
extern const uint16_t font_ui[];
enum { UI_GLYPHS = 163, UI_RECORD = 9 };

static inline unsigned ui_next_codepoint(const unsigned char **s)
{
    unsigned c = *(*s)++;
    if (c < 128) return c;
    if (c < 0xc2 || c > 0xf4) return '?';
    unsigned n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    c &= 0x3f >> n;
    for (unsigned i=0; i<n; ++i) {
        if ((**s & 0xc0) != 0x80) return '?';
        c = (c << 6) | (*(*s)++ & 63);
    }
    if ((n == 2 && c < 0x800) || n == 3) return '?';
    return c;
}

static inline const uint8_t *ui_glyph(const unsigned char **s, int size, const uint8_t **bitmap)
{
    unsigned c = ui_next_codepoint(s);
    const uint8_t *data = font_data;
    int count = UI_GLYPHS, id;
    if (c >= 32 && c < 127) id = c-32;
    else if (c >= 1040 && c <= 1103) id = 95+c-1040;
    else if (c == 1025) id = 159;
    else if (c == 1105) id = 160;
    else if (c == 169) id = 161;
    else if (c == 176) id = 162;
    else if (c == 160 || c == 0x202f) id = 0;
    else {
        const uint16_t *points = font_ui+1;
        int lo = 0, hi = font_ui[0];
        while (lo < hi) {
            int mid = (lo+hi)/2;
            if (points[mid] < c) lo = mid+1;
            else hi = mid;
        }
        if (lo < font_ui[0] && points[lo] == c) {
            count = font_ui[0];
            data = (const uint8_t *)(points+count);
            id = lo;
        } else id = '?'-32;
    }
    if (bitmap) *bitmap = data + 4*count*UI_RECORD;
    return data + UI_RECORD*(size*count + id);
}

#endif
