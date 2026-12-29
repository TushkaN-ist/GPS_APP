#ifndef APP_MAP_IO_H
#define APP_MAP_IO_H

#include <stdio.h>

/* Read-only map streams. All sections of one GPM1 set share a single file
   handle on the map thread. Each stream has its own logical position. */
typedef struct MapStream MapStream;

/* Validate all volumes and their identical directory, without reading data. */
int mapio_check(const char *first);
/* Derive a sibling of a packed map while retaining the path of a part. */
int mapio_sibling(const char *dir,const char *suffix,const char *name,char *out,size_t cap);
MapStream *mapio_open(const char *path);
int mapio_packed(const MapStream *stream);
/* Takes ownership of file, including on allocation failure. */
MapStream *mapio_wrap(FILE *file);
size_t mapio_read(void *dest, size_t bytes, size_t count, MapStream *stream);
int mapio_seek(MapStream *stream, long offset, int origin);
long mapio_tell(MapStream *stream);
int mapio_getc(MapStream *stream);
char *mapio_gets(char *dest, int size, MapStream *stream);
int mapio_error(MapStream *stream);
int mapio_close(MapStream *stream);

#endif
