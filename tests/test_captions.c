#include "captions.h"
#include "region_tiles.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#else
#include <unistd.h>
#endif

static uint32_t first[STRIDE*HEIGHT],second[STRIDE*HEIGHT];
static uint8_t pixels[256*256],blank[256*256];
static Map map;
static VectorLabels left,right;
static CaptionTile tiles[]={{HALF_W-256,HALF_H-256,&left},{HALF_W,HALF_H-256,&right}};

static void render(float degrees,uint32_t *frame,int both,int anchor)
{
    MapView v=view_make((Point){0,0},0,degrees,anchor);
    v.center_x=v.center_y=-0.5f;
    memset(frame,0,sizeof(first));
    captions_draw(&v,&map,tiles,both+1,map.palette,frame);
    unsigned changed=0;
    for (int i=0;i<STRIDE*HEIGHT;i++) if (frame[i]) {
        assert(i/STRIDE>=TOP && i/STRIDE<FOOTER && i%STRIDE<WIDTH);
        ++changed;
    }
    assert(changed>25);
}

static void rotations(void)
{
    /* An asymmetric word spanning the corner of four vector children. */
    VectorStyle style={0};
    int16_t raw[]={128+256,4,256,256,16384,0,33,38+50*256,37+46*256};
    map.palette[14]=0xff264765;
    map.palette[15]=0xffffffff;
    assert(vector_base(&style,(const uint8_t*)raw,sizeof(raw),0,0,0,pixels,&left));
    assert(!memcmp(pixels,blank,sizeof(pixels)) && left.length==sizeof(raw));
    assert(vector_base(&style,(const uint8_t*)raw,sizeof(raw),0,1,0,pixels,&right));
    assert(vector_labels_valid(&left,0) && vector_labels_valid(&right,0));
    assert(!vector_labels_valid(&right,1) && right.length==left.length);
    VectorLabels bad=right;
    bad.length--;
    assert(!vector_labels_valid(&bad,0));
    bad=right;
    bad.bytes[sizeof(VectorCaption)]=255;
    assert(!vector_labels_valid(&bad,0));
    const int angles[]={0,30,60,90,120,165};
    for (unsigned i=0;i<sizeof(angles)/sizeof(*angles);i++) {
        render(angles[i],first,0,CY);
        render(angles[i]+180,second,1,CY);
        assert(!memcmp(first,second,sizeof(first)));
        render(angles[i],second,1,CY);
        assert(!memcmp(first,second,sizeof(first)));
    }
    render(0,first,1,CY);
    map.palette[14]=0xffffffff;
    map.palette[15]=0xff222222;
    render(0,second,1,CY);
    assert(memcmp(first,second,sizeof(first)));
    render(30,first,1,TOP);
    render(210,second,1,FOOTER);
    /* One degree of heading noise across vertical must not reverse the word. */
    render(88,first,1,CY);
    render(89,first,1,CY);
    render(91,second,1,CY);
    unsigned same=0,different=0;
    for (int i=0;i<STRIDE*HEIGHT;i++) {
        if (first[i] && second[i]) same++;
        if (!!first[i]!=!!second[i]) different++;
    }
    assert(same>different*2);
}

/* Check every pre-rendered packet, including the empty edge tile. */
static void atlas(void)
{
    if (chdir("Vector/GPS_VEC")) return;
    FILE *f=fopen("links/m5/tiles.lbl","rb");
    if (!f) return;
    Map m;
    assert(map_preview(&m,"maps/tolyatti/map.bin") && m.vector_tiles);
    uint32_t header[3],pair[2],previous=0;
    assert(fread(header,sizeof(header),1,f)==1 && !memcmp(header,"LBL1",4) && header[2]);
    for (unsigned i=0;i<header[2];i++) {
        assert(fread(pair,sizeof(pair),1,f)==1 && (!i || pair[0]>previous));
        previous=pair[0];
        unsigned index=pair[0],groups=0;
        int z=WIDE_MAX_ZOOM;
        for (;z>=3;--z) {
            groups=((2*WIDE_HALF-1)>>(10+z))+1;
            if (index<16*groups*groups) break;
            index-=16*groups*groups;
        }
        assert(z>=3);
        int x=index/16%groups*4+index%4,y=index/16/groups*4+index/4%4;
        assert(region_tile_base(&m,z,x,y,pixels,&left));
        assert(left.length && vector_labels_valid(&left,z));
        if (i==header[2]/2) {
            region_tiles_release(&m);
            assert(region_tiles_reopen(&m));
            assert(region_tile_base(&m,z,x,y,blank,&right));
            assert(!memcmp(blank,pixels,sizeof(pixels)) && right.length==left.length);
        }
    }
    printf("Checked %u LBL1 packets. ",header[2]);
    fclose(f);
    map_close(&m);
}

int main(void)
{
    rotations();
    atlas();
    puts("Caption tests passed.");
    return 0;
}
