/* The view and theme fixtures supply only synthetic raster tiles. */
#include "region_tiles.h"

int region_tile_base(Map *m,int level,int x,int y,uint8_t *pixels,VectorLabels *labels)
{
    labels->length=0;
    return map_tile(m,level,x,y,pixels);
}

#include "street_names.h"
unsigned street_language_version(void) { return 1; }
void street_map_name(const Map *map,const char *original,char *out,size_t cap)
{
    (void)map;
    snprintf(out,cap,"%s",original);
}
