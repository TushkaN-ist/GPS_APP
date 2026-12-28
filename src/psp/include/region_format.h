#ifndef MOSCOW_FORMAT_H
#define MOSCOW_FORMAT_H
#include <stdint.h>
/* Little-endian, 32-bit file positions. Zero is reserved for "no vertex".
   Cell offsets and the upper graph are both addressed in bytes. */
/* WLD1 uses MCH2 and larger cells. The number of cells, the structure
   layout and absolute byte offsets remain the same for both formats. */
enum { GRID_BITS = 9, WIDE_GRID_BITS = 11, GRID_SIDE = 768, GRID_CELLS = GRID_SIDE * GRID_SIDE,
       GRID_HALF = (GRID_SIDE/2)<<GRID_BITS, WIDE_GRID_HALF = (GRID_SIDE/2)<<WIDE_GRID_BITS,
       CAN_USE = 0x8000, REGION_VERSION = 1 };
typedef struct {
    char magic[4];
    uint32_t version, mode, vertices, vertex_begin, bytes, original, shortcuts;
} RoadHeader;
typedef struct { uint16_t x, y; uint32_t vertex; } Snap;
typedef struct { int32_t x, y; uint16_t forward, backward; } Place;
typedef struct { uint32_t to, weight, via; } Link;
#endif
