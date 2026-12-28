#include "draw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t frame[STRIDE*HEIGHT], expected[STRIDE*HEIGHT];

static void render(int size, const char *s)
{
    memset(frame,0,sizeof(frame));
    int advance = text(0,30,size,WHITE,s);
    assert(advance > 0 && advance == width(size,s));
    assert(memchr(frame,0xff,sizeof(frame)));
}

int main(void)
{
    draw_begin(frame);
    const char *samples[] = {
        "Ё", "я", "°", "©", "ß", "Ä", "ü", "œ", "Œ", "Ç", "ñ", "í", "¿", "¡",
        "ї", "є", "і", "ґ", "ў", "Ў", "Ә", "ә", "Ғ", "ғ", "Қ", "қ", "Ң", "ң", "Ө", "ө",
        "Ұ", "ұ", "Ү", "ү", "Һ", "һ", "І", "Ł", "ą", "ż", "ğ", "İ", "’", "№", "…"
    };
    for (int size=SMALL; size<=LARGE; ++size) {
        render(size,"?");
        memcpy(expected,frame,sizeof(frame));
        for (size_t i=0; i<sizeof(samples)/sizeof(*samples); ++i) {
            render(size,samples[i]);
            assert(memcmp(frame,expected,sizeof(frame)));
        }
        /* Unknown characters and incomplete code points yield one fallback
           glyph without absorbing the next valid letter or the terminator. */
        assert(width(size,"\xf0\x9f\x9a\x97") == width(size,"?"));
        assert(width(size,"\xe2\x80") == width(size,"?"));
        assert(width(size,"\xc3" "A") == width(size,"?A"));
        assert(width(size,"a\xc2\xa0" "b") == width(size,"a b"));
        render(size,"Ёœ’Ü...");
        memcpy(expected,frame,sizeof(frame));
        memset(frame,0,sizeof(frame));
        fitted(0,30,size,WHITE,"Ёœ’ÜШирокая",width(size,"Ёœ’Ü..."));
        assert(!memcmp(frame,expected,sizeof(frame)));
    }
    puts("Multilingual UI font tests passed.");
    return 0;
}
