// PC tool only. Turn-aware directed graphs -> one on-disk contraction
// hierarchy per travel profile. Build instructions in tools/region.ps1.
#include "../../psp/include/region_format.h"
#include <routingkit/contraction_hierarchy.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <stdexcept>
#include <vector>
#include <string>
#include <cmath>

using namespace std;
using CH = RoutingKit::ContractionHierarchy;
#include "road_network.h"
struct Network : ImportedNetwork {
    void save(const char* path,U mode,const CH& ch,bool wide) {
        U n=ch.node_count();
        const int half=wide ? WIDE_GRID_HALF : GRID_HALF;
        const int bits=wide ? WIDE_GRID_BITS : GRID_BITS;
        vector<U> cell(GRID_CELLS+1), order(n), offsets(n), btail(ch.backward.head.size());
        auto grid=[&](U v){
            XY p=xy[ch.order[v]];
            need(p.x>=-half && p.x<half && p.y>=-half && p.y<half,"Point outside region");
            return U(((p.y+half)>>bits)*GRID_SIDE+((p.x+half)>>bits));
        };
        for(U v=0;v<n;++v) {
            ++cell[grid(v)+1];
            for(U j=ch.backward.first_out[v];j<ch.backward.first_out[v+1];++j) btail[j]=v;
        }
        for(U i=1;i<=GRID_CELLS;++i) cell[i]+=cell[i-1];
        vector<U> next=cell;
        for(U v=0;v<n;++v) order[next[grid(v)]++]=v;
        RoadHeader h={{'M','C','H','1'},REGION_VERSION,mode,n,0,0,0,0};
        if(wide) h.magic[3]='2';
        size_t pos=sizeof(h)+cell.size()*4+n*sizeof(Snap);
        h.vertex_begin=pos;
        auto degree=[](const CH::Side& a,U v){return a.first_out[v+1]-a.first_out[v];};
        for(auto v:order) {
            offsets[v]=pos;
            U d=degree(ch.forward,v)+degree(ch.backward,v);
            need(d<8192,"Vertex too large");
            pos+=sizeof(Place)+sizeof(Link)*d;
        }
        need(pos<0x7fffffffu,"Profile exceeds PSP seek range");
        h.bytes=pos;
        h.original=ch.forward.is_shortcut_an_original_arc.population_count()+
                   ch.backward.is_shortcut_an_original_arc.population_count();
        h.shortcuts=ch.forward.head.size()+ch.backward.head.size()-h.original;
        printf("Mode %u: %u base arcs, %u shortcuts, %u bytes\n",mode,h.original,h.shortcuts,h.bytes);
        FILE* f=fopen(path,"wb");need(f,"Cannot open output");
        setvbuf(f,nullptr,_IOFBF,1024*1024);
        write_all(f,&h,1);
        for(auto& x:cell) x=sizeof(h)+cell.size()*4+x*sizeof(Snap);
        write_all(f,cell.data(),cell.size());
        const U mask=(1u<<bits)-1;
        for(U v:order) {
            XY p=xy[ch.order[v]];
            U flags_here=flags[ch.order[v]];
            Snap s={uint16_t(((p.x+half)&mask) | (flags_here&1?CAN_USE:0)),
                    uint16_t(((p.y+half)&mask) | (flags_here&2?CAN_USE:0)),offsets[v]};
            write_all(f,&s,1);
        }
        auto arcs=[&](const CH::Side& side,U v){
            for(U j=side.first_out[v];j<side.first_out[v+1];++j) {
                U via=side.is_shortcut_an_original_arc.is_set(j)?0:offsets[btail[side.shortcut_first_arc[j]]];
                Link e={offsets[side.head[j]],side.weight[j],via};
                write_all(f,&e,1);
            }
        };
        for(U v:order) {
            XY p=xy[ch.order[v]];
            Place q={p.x,p.y,uint16_t(degree(ch.forward,v)),uint16_t(degree(ch.backward,v))};
            write_all(f,&q,1); arcs(ch.forward,v); arcs(ch.backward,v);
        }
        need(ftell(f)==long(h.bytes) && !fclose(f),"Truncated profile");
    }
};

int main(int argc,char** argv) try {
    setvbuf(stdout,nullptr,_IONBF,0);
    const bool wide=argc>=2 && string(argv[1])=="--wide";
    if(wide) { ++argv; --argc; }
    need(argc==4,"Usage: region_ch [--wide] raw.bin mode roadsN.bin");
    U mode=atoi(argv[2]);
    need(mode==1||mode==2||mode==4,"Mode must be 1, 2 or 4");
    Network net;
    net.import(argv[1],mode);
    CH ch=CH::build(net.xy.size(),move(net.source),move(net.target),move(net.weight),
                    [](string s){puts(s.c_str());},100);
    RoutingKit::check_contraction_hierarchy_for_errors(ch);
    net.save(argv[3],mode,ch,wide);
    return 0;
} catch(const exception& e) {
    fprintf(stderr,"%s\n",e.what());return 1;
}
