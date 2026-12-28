#include "coordinate_panel.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static void press(CoordinatePanel *panel,int dx,int dy)
{
    assert(coordinate_edit(panel,dx,dy,0,0,NULL)==0);
}

static void expect(CoordinatePanel *panel,double lat,double lon)
{
    GeoPoint result;
    assert(coordinate_edit(panel,0,0,1,0,&result)==1);
    assert(fabs(result.lat-lat)<1e-9 && fabs(result.lon-lon)<1e-9);
}

int main(void)
{
    CoordinatePanel p;
    GeoPoint result={11,12};
    coordinate_begin(&p,(GeoPoint){53.9214624,-63.5001238});
    expect(&p,53.921462,-63.500124);
    press(&p,0,-1);
    expect(&p,63.921462,-63.500124);
    press(&p,-1,0);
    press(&p,0,1);
    expect(&p,-63.921462,-63.500124);
    assert(coordinate_edit(&p,0,0,1,1,&result)==-1);
    assert(result.lat==11 && result.lon==12);

    /* Select west before entering the first nonzero digit. */
    coordinate_begin(&p,(GeoPoint){0,0});
    for (int i=0;i<8;i++) press(&p,1,0);
    press(&p,0,-1);
    for (int i=0;i<9;i++) press(&p,1,0);
    press(&p,0,1);
    expect(&p,0,-0.000009);
    press(&p,0,-1);
    press(&p,1,0);
    press(&p,0,-1);
    press(&p,-1,0);
    press(&p,0,-1);
    expect(&p,0,-0.000001);
    press(&p,1,0);
    press(&p,1,0);
    press(&p,0,-1);
    expect(&p,-10,-0.000001);

    coordinate_begin(&p,(GeoPoint){-90,180});
    expect(&p,-90,180);
    coordinate_begin(&p,(GeoPoint){90,-180});
    expect(&p,90,-180);
    GeoPoint outside[]={{90.000001,180},{-90.000001,0},{0,180.000001},{0,-180.000001},
                        {NAN,0},{0,INFINITY}};
    for (unsigned i=0;i<sizeof(outside)/sizeof(*outside);i++) {
        coordinate_begin(&p,outside[i]);
        assert(coordinate_edit(&p,0,0,1,0,&result)==0);
        assert(result.lat==11 && result.lon==12);
    }
    coordinate_begin(&p,(GeoPoint){45,180.000001});
    assert(!coordinate_edit(&p,0,0,1,0,&result));
    press(&p,0,-1); /* Invalid longitude selected, 180 -> 080. */
    expect(&p,45,80.000001);
    puts("Coordinate entry tests passed.");
}
