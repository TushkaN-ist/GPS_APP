/* Render against a deterministic dictionary so language, glyph mapping,
   cropping and mask lifetime are testable without a particular OSM file. */
#include "captions.h"
#include "street_names.h"
#include "ui_font.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static Map map;
static VectorLabels labels;
static unsigned version,calls;
static const char *expected,*translation;
static uint32_t first[STRIDE*HEIGHT],second[STRIDE*HEIGHT];

unsigned street_language_version(void) { return version; }

void street_map_name(const Map *m,const char *original,char *out,size_t cap)
{
    assert(m==&map && !strcmp(original,expected));
    ++calls;
    snprintf(out,cap,"%s",translation ? translation : original);
}

static int set_label(const char *text,const uint8_t *ids,int count,int size)
{
    expected=text;
    VectorCaption c={128,size,count,0,0,16384,0,0};
    for (int i=0;i<count;++i) c.width+=font_data[UI_RECORD*(size*UI_GLYPHS+ids[i])+4];
    memcpy(labels.bytes,&c,sizeof(c));
    memcpy(labels.bytes+sizeof(c),ids,count);
    labels.length=sizeof(c)+((count+1)&~1);
    assert(vector_labels_valid(&labels,0));
    return c.width;
}

static void render(int co,int si,int offset,uint32_t *frame)
{
    /* Two copies exercise deduplication at a tile border. */
    CaptionTile tile={HALF_W+offset,HALF_H,&labels};
    CaptionTile tiles[]={tile,tile};
    MapView v={-.5f,-.5f,0,CY,co,si,1};
    memset(frame,0,sizeof(first));
    captions_draw(&v,&map,tiles,2,map.palette,frame);
}

int main(void)
{
    const uint8_t frunze[]={95+51,95+43,'.'-32,0,95+20,95+48,95+51,95+45,95+39,95+37};
    const uint8_t rue[]={'R'-32,'u'-32,'e'-32};
    map.palette[14]=0xff264765;
    map.palette[15]=0xffffffff;
    int width=set_label("ул. Фрунзе",frunze,sizeof(frunze),1);
    render(1,0,500,first);
    assert(!calls);
    render(1,0,0,first);
    render(-1,0,0,second);
    assert(calls==1 && !memcmp(first,second,sizeof(first)));

    ++version;
    translation="Rue";
    render(1,0,0,second);
    assert(calls==2 && memcmp(first,second,sizeof(first)));
    translation=NULL;
    set_label("Rue",rue,sizeof(rue),1);
    render(1,0,0,first);
    assert(calls==3 && !memcmp(first,second,sizeof(first)));

    set_label("ул. Фрунзе",frunze,sizeof(frunze),1);
    translation="Rue Yéyé";
    ++version;
    render(0,1,0,first);
    render(0,-1,0,second);
    assert(calls==4 && !memcmp(first,second,sizeof(first)));
    ++version;
    translation="Rue Y?y?";
    render(0,1,0,second);
    assert(memcmp(first,second,sizeof(first)));

    translation="A much longer name with many more letters than the original";
    ++version;
    render(1,0,0,first);
    render(-1,0,0,second);
    assert(!memcmp(first,second,sizeof(first)));
    int changed=0;
    for (int i=0;i<STRIDE*HEIGHT;++i) if (first[i]) {
        int x=i%STRIDE;
        assert(x>=CX-width/2-3 && x<=CX+width/2+3);
        ++changed;
    }
    assert(changed>50);
    ++map.generation;
    translation=NULL;
    render(1,0,0,second);
    assert(calls==7 && memcmp(first,second,sizeof(first)));
    puts("Localized caption tests passed.");
    return 0;
}
