// Read and validate a VTA2 atlas without the source .geo files or a PSP.
// Run these commands from the repository root with build/tests available:
// gcc -std=c11 -O3 -fopenmp -Isrc/psp/include -c src/psp/map/vector.c -o build/tests/test_vector.o
// gcc -c src/psp/ui/font.S -o build/tests/test_font.o
// g++ -std=c++17 -O3 -fopenmp -static tests/test_vector_tiles.cpp build/tests/test_vector.o build/tests/test_font.o -lz -o build/tests/test_vector_tiles.exe
// ./build/tests/test_vector_tiles.exe Vector/GPS_VEC/links/m5/tiles.bin
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <omp.h>
#include <zlib.h>
extern "C" {
#include "../src/psp/include/vector.h"
}

using namespace std;
using Bytes=vector<uint8_t>;
constexpr unsigned HALF=786432, PAGE=1024, PIXELS=256*256, GUARD=128;
struct Header {
    char signature[4];
    uint32_t half_w,half_h,levels,count,palette[256];
    VectorStyle style;
};
static_assert(sizeof(Header)==2336,"Unexpected VTA2 layout");

static unsigned slots(int z) {
    unsigned groups=((2*HALF-1)>>(z+10))+1;
    return 16*groups*groups;
}

static vector<uint32_t> read_index(ifstream& file,const Header& h,uint32_t size) {
    unsigned pages=(h.count+PAGE-1)/PAGE;
    vector<uint32_t> pos(pages+1),offsets(h.count+1);
    file.read((char*)pos.data(),4*pos.size());
    if(pos.front()!=sizeof(h)+4*pos.size() || pos.back()>size)
        throw runtime_error("invalid page directory");
    Bytes compressed(compressBound(4*(PAGE+1)));
    for(unsigned i=0;i<pages;++i) {
        uLong n=pos[i+1]-pos[i];
        if(!n || n>compressed.size()) throw runtime_error("invalid page size");
        file.read((char*)compressed.data(),n);
        unsigned first=i*PAGE;
        uint32_t previous=offsets[first];
        uLongf len=4*(min(PAGE,h.count-first)+1);
        uLongf expected=len;
        if(uncompress2((Bytef*)&offsets[first],&len,compressed.data(),&n)!=Z_OK ||
           len!=expected || n!=pos[i+1]-pos[i] || offsets[first]!=previous)
            throw runtime_error("invalid index page "+to_string(i));
    }
    if(!is_sorted(offsets.begin(),offsets.end()) || offsets.back()!=size-pos.back())
        throw runtime_error("invalid payload offsets");
    return offsets;
}

struct Worker {
    Bytes raw;
    array<uint8_t,PIXELS+2*GUARD> output;
    array<uint8_t,GUARD> guard;
    explicit Worker(const VectorStyle& style):raw(max(PIXELS,style.max_raw)) {
        output.fill(0x55);
        guard.fill(0x55);
    }
    bool check(const VectorStyle& style,int z,const uint8_t* src,unsigned length) {
        bool overview=unsigned(z)>=style.first_raster;
        uLongf size=overview ? PIXELS : style.max_raw;
        uLong source=length;
        if(length>style.max_packed || uncompress2(raw.data(),&size,src,&source)!=Z_OK ||
           source!=length || size==0) return false;
        if(overview) return size==PIXELS;
        // z2 is shared by one 256x256 tile, four z1 and sixteen z0 children.
        // vector_draw only uses the lower bits of tile x,y within the sector.
        for(int zoom=z;zoom>=(z==2?0:z);--zoom) {
            int side=1<<(z-zoom);
            for(int y=0;y<side;++y) for(int x=0;x<side;++x) {
                if(!vector_draw(&style,raw.data(),size,zoom,x,y,output.data()+GUARD) ||
                   memcmp(output.data(),guard.data(),GUARD) ||
                   memcmp(output.data()+GUARD+PIXELS,guard.data(),GUARD)) return false;
            }
        }
        return true;
    }
};

int main(int argc,char** argv) try {
    if(argc!=2) {
        cerr<<"Usage: test_vector_tiles path/to/tiles.bin\n";
        return 2;
    }
    ifstream file(argv[1],ios::binary|ios::ate);
    if(!file) throw runtime_error("cannot open atlas");
    file.exceptions(ios::failbit|ios::badbit);
    auto size=file.tellg();
    if(size<streamoff(sizeof(Header)) || size>INT32_MAX) throw runtime_error("bad atlas size");
    file.seekg(0);
    Header h{};
    file.read((char*)&h,sizeof(h));
    unsigned count=0;
    for(int z=13;z>=2;--z) count+=slots(z);
    if(memcmp(h.signature,"VTA2",4) || h.half_w!=HALF || h.half_h!=HALF ||
       h.levels!=12 || h.count!=count || h.style.max_raw>512*1024 ||
       h.style.max_packed>256*1024 || h.style.first_raster<3 || h.style.first_raster>6)
        throw runtime_error("bad VTA2 header");
    auto offsets=read_index(file,h,uint32_t(size));
#if defined(_WIN32) && defined(_OPENMP)
    omp_set_num_threads(min(8,omp_get_max_threads()));
#else
    // src/psp/map/vector.c uses shared scratch arrays outside the Windows OpenMP build.
    omp_set_num_threads(1);
#endif
    Bytes input;
    unsigned index=0,frames=0;
    for(int z=13;z>=2;--z) {
        unsigned end=index+slots(z),seen=0;
        while(index<end) {
            unsigned next=index;
            // Keep RAM independent of the total atlas size.
            while(next<end && offsets[next+1]-offsets[index]<=16*1024*1024) ++next;
            if(next==index) throw runtime_error("oversized sector");
            input.resize(offsets[next]-offsets[index]);
            if(!input.empty()) file.read((char*)input.data(),input.size());
            unsigned failed=next;
            #pragma omp parallel reduction(+:seen) reduction(min:failed)
            {
                Worker worker(h.style);
                #pragma omp for schedule(dynamic,32)
                for(unsigned i=index;i<next;++i) {
                    unsigned len=offsets[i+1]-offsets[i];
                    if(len<=1) continue; // Background or a solid palette index.
                    if(!worker.check(h.style,z,input.data()+(offsets[i]-offsets[index]),len))
                        failed=min(failed,i);
                    ++seen;
                }
            }
            if(failed<next)
                throw runtime_error("bad compressed data or render at z"+to_string(z)+
                                    ", sector "+to_string(failed));
            index=next;
        }
        if(unsigned(z)<h.style.first_raster) frames+=seen*(z==2?21:1);
        cout<<"z"<<z<<" checked "<<seen<<" compressed blocks"<<endl;
    }
    cout<<"OK: "<<(count+PAGE-1)/PAGE<<" index pages, "<<frames<<" vector_draw calls"<<endl;
    return 0;
} catch(const exception& error) {
    cerr<<"test_vector_tiles: "<<error.what()<<endl;
    return 1;
}
