#ifndef GPS_VECTOR_H
#define GPS_VECTOR_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t max_raw, max_packed, first_raster;
    uint8_t blend[16][16][5];
} VectorStyle;

/* Private copy for a cached tile. The sector supplying it can be evicted
   independently. Centres are relative to the 256-pixel tile at this zoom. */
typedef struct VectorLabels {
    uint16_t length;
    uint8_t bytes[4096];
} VectorLabels;

typedef struct {
    uint8_t code, size;
    uint16_t count;
    int16_t x, y, cosine, sine;
    uint16_t width;
} VectorCaption;

int vector_labels_valid(const VectorLabels *labels, int level);
enum { CAPTION_STRIDE=284, CAPTION_HEIGHT=26, CAPTION_GLYPHS=264 };
/* Label and IDs have already passed stream validation. Zero is transparent,
   one is the halo, remaining values give ink coverage over the halo. */
void vector_caption_mask(const VectorCaption *l, const uint8_t *ids, uint8_t *out);
int vector_base(const VectorStyle *style, const uint8_t *data, size_t length,
                int level, int tx, int ty, uint8_t *pixels, VectorLabels *labels);

/* The vector atlas uses a common 1 km sector at levels 0..2. Higher levels carry
   simplified geometry or a ready-made small-scale overview. */
int vector_draw(const VectorStyle *style, const uint8_t *data, size_t length,
                int level, int tx, int ty, uint8_t *pixels);
#endif
