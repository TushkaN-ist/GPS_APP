#ifndef GPS_TRANSLIT_H
#define GPS_TRANSLIT_H

#include <stddef.h>

/* Destination script, with optional BCP 47 script overrides, e.g. sr-Latn.
   The navigator's default language is Russian. */
int translit_latin(const char *language);

/* Fallback for names without an OSM translation. Buffers must not overlap.
   The result is NUL-terminated (cap > 0) on a UTF-8 character boundary. */
void translit_name(char *out, size_t cap, const char *original, const char *language);

#endif
