#ifndef GPS_LANG_H
#define GPS_LANG_H

/* Persist file identifiers, never directory positions. */
enum { PACK_CODE=17, PACK_LIMIT=32 };
int pack_code_valid(const char *code);
void packs_scan(int (*probe)(const char *path));
void pack_step(char code[PACK_CODE],int voice,int direction);
const char *pack_name(const char *code);
const char *pack_voice(const char *language,const char *choice);
const char *pack_path(const char *voice);

typedef enum {
    TXT_NONE,
#define MSG(key, ...) TXT_##key,
#include "lang_strings.h"
#include "lang_gps.h"
#undef MSG
    TXT_COUNT
} Message;

void lang_set(const char *code);
const char *lang_code(void);
const char *lang_text(Message key);
#define tr(key) lang_text(TXT_##key)

/* Translate published map names only for display. Keep the original data
   for lookups, sorting, file names and saved addresses. */
const char *lang_map(const char *original);
const char *lang_houses(unsigned count);
#endif
