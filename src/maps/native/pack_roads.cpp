// Compress independently seekable road pages. Virtual offsets and all CH
// records stay byte-for-byte identical. The PSP only needs one profile index.
#include "../../psp/include/region_format.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
#include <stdexcept>
#include <zlib.h>

using namespace std;
namespace {
constexpr unsigned PAGE=4096, BATCH=1024;
void check(bool ok, const char* message) {
    if (!ok) throw runtime_error(message);
}
struct Block {
    unsigned char src[PAGE], dst[PAGE+64];
    uLongf bytes;
    bool ok;
};
}

int main(int argc, char **argv) try {
    check(argc==3 && strcmp(argv[1],argv[2]),"Usage: pack_roads roadsN.bin packed.bin");
    FILE *src=fopen(argv[1],"rb");
    RoadHeader h;
    check(src && fread(&h,sizeof(h),1,src)==1 && !memcmp(h.magic,"MCH2",4) &&
          h.bytes>sizeof(h) && h.bytes<=INT32_MAX && !fseek(src,0,SEEK_END) &&
          ftell(src)==long(h.bytes) && !fseek(src,0,SEEK_SET),"Bad MCH2");
    FILE *out=fopen(argv[2],"wb");
    check(out,"Cannot create MCZ2");
    setvbuf(out,nullptr,_IOFBF,1024*1024);
    memcpy(h.magic,"MCZ2",4);
    unsigned count=(h.bytes+PAGE-1)/PAGE;
    vector<uint32_t> offsets(count+1);
    offsets[0]=sizeof(h)+4*offsets.size();
    check(fwrite(&h,sizeof(h),1,out)==1 && fwrite(offsets.data(),4,offsets.size(),out)==offsets.size(),"Header failed");
    vector<Block> batch(BATCH);
    for (unsigned base=0;base<count;base+=BATCH) {
        int n=min(BATCH,count-base);
        for (int i=0;i<n;++i) {
            unsigned size=min(PAGE,h.bytes-(base+i)*PAGE);
            check(fread(batch[i].src,1,size,src)==size,"Bad source page");
        }
        #pragma omp parallel for schedule(dynamic,16)
        for (int i=0;i<n;++i) {
            Block &b=batch[i];
            unsigned size=min(PAGE,h.bytes-(base+i)*PAGE);
            b.bytes=sizeof(b.dst);
            unsigned char copy[PAGE];
            uLongf actual=PAGE;
            b.ok=compress2(b.dst,&b.bytes,b.src,size,4)==Z_OK &&
                 uncompress(copy,&actual,b.dst,b.bytes)==Z_OK &&
                 actual==size && !memcmp(copy,b.src,size);
        }
        for (int i=0;i<n;++i) {
            Block &b=batch[i];
            check(b.ok && fwrite(b.dst,1,b.bytes,out)==b.bytes,"Bad compressed page");
            offsets[base+i+1]=offsets[base+i]+b.bytes;
        }
    }
    check(ftell(out)==long(offsets.back()) && !fseek(out,sizeof(h),SEEK_SET) &&
          fwrite(offsets.data(),4,offsets.size(),out)==offsets.size() && !fclose(out),"Index failed");
    fclose(src);
    printf("Mode %u: %u pages verified, %u -> %u bytes (%.1f%% saved)\n",h.mode,count,h.bytes,
           offsets.back(),100.-100.*offsets.back()/h.bytes);
    return 0;
} catch(const exception& e) {
    fprintf(stderr,"%s\n",e.what());
    return 1;
}
