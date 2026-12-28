// gcc -O3 -std=c11 -fopenmp -Isrc/psp/include -c src/psp/map/vector.c -o vector.o
// gcc -c src/psp/ui/font.S -o font.o
// g++ -O3 -std=c++17 -fopenmp -static src/maps/native/vector_tiles.cpp vector.o font.o -lz -o vector_tiles
// vector_tiles --center LAT LON tiles.bin input.geo [...]  (CWD contains assets/font.bin)
// WLD1 projection. VTA2 uses a common 1 km sector for z0..2, two
// generalized vector levels, then RTA's pre-rendered overview images.
// A separate LBL1 file makes baked captions reversible on newer viewers.
#include <filesystem>
#include <memory>
extern "C" {
#include "../../psp/include/vector.h"
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wreturn-type"
#define main region_tiles_main
#include "region_tiles.cpp"
#undef main
#pragma GCC diagnostic pop

namespace vta {
constexpr int DETAIL=2, OVERVIEW=5, EXTENT=1024, BLEED=24;
// Match the fixed-size buffers used by src/psp/map/region_tiles.c on the PSP.
constexpr unsigned MAX_RAW=512*1024, MAX_PACKED=256*1024;
constexpr unsigned DENSE=20*1024, PIXELS=1+TILE*TILE, MAX_LABELS=4096;

struct TileResult {
    Bytes packed,fast,patch;
    unsigned raw_size=0,label_bytes=0;
};

// Features stay in painter order. Four high bits identify the layer;
// label records follow all shapes. Each sector has its own compact list.
struct Caption { Label label; int z; };
struct Sectors {
    int z,side;
    vector<vector<unsigned>> refs;
    vector<Caption> labels;
    explicit Sectors(int level) : z(level),side((2*HALF)>>(z+8)),refs(side*side) {
        for(int k=1;k<=12;++k) {
            if((k==4 && z>3) || (k>=5 && widths[z][k-5]==0)) continue;
            const auto &layer=shapes[k];
            for(unsigned i=0;i<layer.size();++i) {
                Box b=layer[i].box;
                int minimum=z==DETAIL ? 2 : 2<<z;
                if(k<=4 && (b.r-b.x<minimum || b.b-b.y<minimum)) continue;
                assign(b,(k<=4 ? 4 : BLEED)<<(z-2),(unsigned(k)<<28)|i);
            }
        }
        for(int level=z==DETAIL?0:z;level<=z;++level) captions(level);
    }
    void assign(Box b,int pad,unsigned ref) {
        int l=max(0,(b.x-pad)>>(z+8)),r=min(side-1,(b.r+pad)>>(z+8));
        int a=max(0,(b.y-pad)>>(z+8)),d=min(side-1,(b.b+pad)>>(z+8));
        for(int y=a;y<=d;++y) for(int x=l;x<=r;++x) refs[y*side+x].push_back(ref);
    }
    // Place text in global screen pixels once per zoom. Duplicate labels
    // touching a border, with their halo, so both sides use the same origin.
    void captions(int zoom) {
        unordered_set<uint64_t> seen,used;
        int scale=1<<zoom;
        for(size_t id=0;id<names.size();++id) {
            const Name& n=names[id];
            if(n.kind>=14) {
                if(zoom<2 || (zoom<4 && n.kind<17)) continue;
            } else if(n.kind<8 || n.kind<7+zoom) continue;
            int size=n.kind>=17?2:1, w=width(n.text,size);
            if(!w || w>264) continue;
            int x=n.p.x/scale,y=n.p.y/scale;
            double angle=0;
            if(n.kind<14) {
                if(hypot(n.d.x,n.d.y)<scale*max(30,w*2/3)) continue;
                angle=atan2(n.d.y,n.d.x);
                if(angle> PI/2) angle-=PI;
                if(angle<-PI/2) angle+=PI;
            }
            int rw=int(abs(cos(angle))*w*.5+abs(sin(angle))*11)+4;
            int rh=int(abs(sin(angle))*w*.5+abs(cos(angle))*11)+4;
            if(x<rw || y<rh || x+rw>=HALF*2/scale || y+rh>=HALF*2/scale) continue;
            uint64_t key=hash<string>{}(n.text)^(uint64_t(x/240)<<30)^(uint64_t(y/240)<<44);
            if(seen.count(key)) continue;
            int l=(x-rw)/12,r=(x+rw)/12,a=(y-rh)/12,b=(y+rh)/12;
            bool overlaps=false;
            for(int j=a;j<=b && !overlaps;++j) for(int i=l;i<=r;++i)
                if(used.count((uint64_t(j)<<32)+i)){overlaps=true;break;}
            if(overlaps) continue;
            for(int j=a;j<=b;++j) for(int i=l;i<=r;++i) used.insert((uint64_t(j)<<32)+i);
            seen.insert(key);
            assign({(x-rw)*scale,(y-rh)*scale,(x+rw)*scale,(y+rh)*scale},3*scale,
                0xf0000000u|unsigned(labels.size()));
            labels.push_back({{id,x,y,size,w,angle},zoom});
        }
    }
};

static bool equal(P a,P b) { return a.x==b.x && a.y==b.y; }
static void append(vector<P>& dst,P p) {
    if(!dst.empty() && equal(dst.back(),p)) return;
    dst.push_back(p);
}

// The WKB loader joins holes to the shell with paired opposing edges.
// Clip the combined contour by each half-plane. Computing crossings in
// increasing axis order makes both copies of a bridge exactly coincident.
template<bool Y,bool lower> static void trim(const vector<P>& from,vector<P>& to) {
    to.clear();
    if(from.empty()) return;
    constexpr int edge=lower?-4:EXTENT+4;
    P a=from.back();
    auto axis=[](P p){return Y?p.y:p.x;};
    auto along=[](P p){return Y?p.x:p.y;};
    auto inside=[&](P p){return lower ? axis(p)>=edge : axis(p)<=edge;};
    for(P b:from) {
        if(inside(a)!=inside(b)) {
            P l=a,r=b;
            if(axis(l)>axis(r)) swap(l,r);
            double t=double(edge-axis(l))/(axis(r)-axis(l));
            int c=int(floor(along(l)+(along(r)-along(l))*t+.5));
            append(to,Y ? P{c,edge} : P{edge,c});
        }
        if(inside(b)) append(to,b);
        a=b;
    }
}

static bool clip(P& p,P& q) {
    constexpr int lo=-BLEED, hi=EXTENT+BLEED;
    if(min(p.x,q.x)>hi || max(p.x,q.x)<lo || min(p.y,q.y)>hi || max(p.y,q.y)<lo) return false;
    double start=0,end=1;
    auto bound=[&](int a,int b) {
        if(a>=lo && a<=hi && b>=lo && b<=hi) return;
        double l=double(lo-a)/(b-a),r=double(hi-a)/(b-a);
        if(l>r) swap(l,r);
        start=max(start,l);end=min(end,r);
    };
    bound(p.x,q.x); bound(p.y,q.y);
    if(start>=end) return false;
    auto point=[&](double t) {
        return P{int(floor(p.x+(q.x-p.x)*t+.5)),int(floor(p.y+(q.y-p.y)*t+.5))};
    };
    P a=point(start),b=point(end);
    p=a; q=b;
    return !equal(p,q);
}

// Remove collinear vertices at native resolution. At coarser levels a
// quarter-pixel tolerance suppresses staircase vertices after snapping.
static void simplify(vector<P>& pts,int tol) {
    size_t n=0;
    for(P c:pts) {
        if(n>=2) {
            P a=pts[n-2],b=pts[n-1];
            int x=c.x-a.x,y=c.y-a.y;
            int d=(b.x-a.x)*y-(b.y-a.y)*x;
            if((b.x-a.x)*(c.x-b.x)+(b.y-a.y)*(c.y-b.y)>=0 &&
                int64_t(d)*d<=tol*(x*x+y*y)) --n;
        }
        pts[n++]=c;
    }
    pts.resize(n);
}

struct Encoder {
    vector<P> pts,temporary;
    int x0,y0,shift;
    Bytes raw,pixels,delta,background;
    P local(P v) const {
        int bias=(1<<shift)>>1;
        return {((v.x+bias)>>shift)-x0,((v.y+bias)>>shift)-y0};
    }
    void word(int value) {
        raw.push_back(Byte(value));
        raw.push_back(Byte(uint16_t(value)>>8));
    }
    void emit(int k) {
        bool area=k<=4;
        if(area && !pts.empty() && equal(pts.front(),pts.back())) pts.pop_back();
        simplify(pts,shift?1:0);
        if(pts.size()<(area?3u:2u)) return;
        if(pts.size()>UINT16_MAX) throw runtime_error("too many vertices in one clipped feature");
        Box box;
        for(auto p:pts) {
            box.x=min(box.x,p.x); box.y=min(box.y,p.y);
            box.r=max(box.r,p.x); box.b=max(box.b,p.y);
        }
        if(area && (box.x>=EXTENT || box.y>=EXTENT || box.r<=0 || box.b<=0 ||
                    box.x==box.r || box.y==box.b)) return;
        raw.push_back(k); raw.push_back(0);
        word(int(pts.size()));word(box.x);word(box.y);word(box.r);word(box.b);
        for(P p:pts) {word(p.x);word(p.y);}
    }
    void polygon(int k,const Shape& shape) {
        pts.clear();
        for(unsigned i=shape.begin;i<shape.end;++i) append(pts,local(geometry[i]));
        auto &b=shape.box;
        if((b.x>>shift)<x0) {trim<false,true>(pts,temporary);pts.swap(temporary);}
        if((b.r>>shift)>=x0+EXTENT) {trim<false,false>(pts,temporary);pts.swap(temporary);}
        if((b.y>>shift)<y0) {trim<true,true>(pts,temporary);pts.swap(temporary);}
        if((b.b>>shift)>=y0+EXTENT) {trim<true,false>(pts,temporary);pts.swap(temporary);}
        emit(k);
    }
    void road(int k,const Shape& shape) {
        pts.clear();
        P last=local(geometry[shape.begin]);
        for(unsigned i=shape.begin+1;i<shape.end;++i) {
            P p=last,q=last=local(geometry[i]);
            if(!clip(p,q)) continue;
            if(!pts.empty() && !equal(pts.back(),p)) {
                emit(k);
                pts.clear();
            }
            if(pts.empty()) pts.push_back(p);
            pts.push_back(q);
        }
        emit(k);
    }
    void caption(const Label& l,int z,int origin_x,int origin_y) {
        const auto *s=(const unsigned char*)names[l.id].text.c_str();
        size_t start=raw.size();
        raw.push_back(0x80+z);raw.push_back(l.size);
        word(0);
        word(l.x-origin_x);word(l.y-origin_y);
        word(lround(cos(l.angle)*16384));word(lround(sin(l.angle)*16384));word(l.w);
        while(*s) raw.push_back(next_id(s));
        raw[start+2]=Byte(raw.size()-start-14);
        if(raw.size()&1) raw.push_back(0);
    }
    static void compress(Raster& codec,Bytes& data,Bytes& out) {
#ifdef USE_LIBDEFLATE
        out.resize(libdeflate_zlib_compress_bound(codec.compressor,data.size()));
        size_t len=libdeflate_zlib_compress(codec.compressor,data.data(),data.size(),out.data(),out.size());
        if(!len) throw runtime_error("compression");
        out.resize(len);
#else
        auto &z=codec.zlib;
        deflateReset(&z);
        out.resize(compressBound(data.size()));
        z.next_in=data.data(); z.avail_in=data.size();
        z.next_out=out.data();z.avail_out=out.size();
        if(deflate(&z,Z_FINISH)!=Z_STREAM_END)throw runtime_error("compression");
        out.resize(z.total_out);
#endif
    }
    // CRC is over the original decoded raster, including text. The delta
    // returns exactly the palette indices hidden by ink and antialiasing.
    void patch(Raster& codec,TileResult& out,const Byte* original,const Byte* base,size_t start) {
        if(start>=raw.size()) return;
        if(raw.size()-start>MAX_LABELS) throw runtime_error("LBL1 captions exceed 4096 bytes");
        out.label_bytes=unsigned(raw.size()-start);
        uint32_t crc=crc32(0,original,TILE*TILE);
        delta.resize(4+TILE*TILE+out.label_bytes);
        memcpy(delta.data(),&crc,4);
        for(unsigned k=0;k<TILE*TILE;++k) delta[4+k]=original[k]^base[k];
        memcpy(delta.data()+4+TILE*TILE,raw.data()+start,out.label_bytes);
        compress(codec,delta,out.patch);
    }
    void overview(const Grid& grid,int id,Raster& codec,array<TileResult,16>& out) {
        const auto& labels=grid.q[id].labels;
        codec.draw(grid,id,false);
        if(!labels.empty()) {
            background.resize(16*TILE*TILE);
            for(int j=0;j<16;++j) {
                codec.sample_tile(j);
                memcpy(background.data()+j*TILE*TILE,codec.canvas,TILE*TILE);
            }
            for(const auto& l:labels) codec.label(l);
        }
        for(int j=0;j<16;++j) {
            codec.compress_tile(j,out[j].packed);
            if(labels.empty()) continue;
            int x=codec.x0/SS+(j%4)*TILE,y=codec.y0/SS+(j/4)*TILE;
            raw.clear();
            for(const auto& l:labels) {
                // Include halos on both sides of every tile boundary.
                double c=abs(cos(l.angle)),s=abs(sin(l.angle));
                int rx=int(c*l.w*.5+s*12)+5,ry=int(s*l.w*.5+c*12)+5;
                if(l.x+rx<=x || l.y+ry<=y || l.x-rx>=x+TILE || l.y-ry>=y+TILE) continue;
                caption(l,grid.z,x,y);
            }
            patch(codec,out[j],codec.canvas,background.data()+j*TILE*TILE,0);
        }
    }
    void pack(const Sectors& grid,int x,int y,Raster& codec,const VectorStyle& style,TileResult& out) {
        x0=x*EXTENT;y0=y*EXTENT;shift=grid.z-2;
        raw.clear();
        size_t text_start=SIZE_MAX;
        for(auto ref:grid.refs[y*grid.side+x]) {
            int k=ref>>28;
            unsigned i=ref&0x0fffffffu;
            if(k==15) {
                if(text_start==SIZE_MAX) text_start=raw.size();
                const auto& text=grid.labels[i];
                caption(text.label,text.z,(x0<<shift)>>text.z,(y0<<shift)>>text.z);
            }
            else if(k<=4) polygon(k,shapes[k][i]);
            else road(k,shapes[k][i]);
        }
        if(raw.empty()) return;
        out.raw_size=unsigned(raw.size());
        compress(codec,raw,out.packed);
        // The shared full-resolution sector must remain vector. On z3 and
        // z4 offer a pre-rendered alternative only for expensive geometry.
        if(grid.z>DETAIL && raw.size()>DENSE) {
            pixels.resize(PIXELS);
            pixels[0]=255;
            bool success;
#ifndef _WIN32
            // On non-Windows hosts vector.c uses shared scratch arrays.
            #pragma omp critical(vta_render)
#endif
            {
                success=vector_draw(&style,raw.data(),raw.size(),grid.z,x,y,pixels.data()+1);
                if(success && text_start!=SIZE_MAX)
                    success=vector_draw(&style,raw.data(),text_start,grid.z,x,y,codec.canvas);
            }
            if(!success) throw runtime_error("cannot pre-render dense vector tile");
            compress(codec,pixels,out.fast);
            if(out.fast.size()*4>out.packed.size()*5) out.fast.clear();
            if(!out.fast.empty()) patch(codec,out,pixels.data()+1,codec.canvas,text_start);
        }
    }
};

static unsigned groups(int z) { return ((2*HALF-1)>>(z+10))+1; }

// Owing to the wide WLD1 projection, even a city has over three million
// slots. Each VTA2 page stores the 1024 payload-relative offsets plus
// one sentinel. Only the small page directory uses absolute addresses.
constexpr size_t PAGE=1024;
static uint64_t write_index(fstream& f,const vector<uint32_t>& offsets,
                            uint64_t table,uint64_t scratch) {
    size_t count=offsets.size()-1,pages=(count+PAGE-1)/PAGE;
    vector<uint32_t> pos(pages+1);
    Bytes packed(compressBound((PAGE+1)*4));
    f.seekp(table+pos.size()*4);
    for(size_t page=0;page<pages;++page) {
        pos[page]=uint32_t(f.tellp());
        size_t first=page*PAGE;
        size_t bytes=(min(PAGE,count-first)+1)*4;
        uLongf len=packed.size();
        if(compress2(packed.data(),&len,(const Byte*)&offsets[first],bytes,Z_BEST_COMPRESSION)!=Z_OK)
            throw runtime_error("cannot compress tile index");
        f.write((char*)packed.data(),len);
    }
    pos.back()=uint32_t(f.tellp());
    if(pos.back()>scratch) throw runtime_error("tile index overflow");
    uint64_t final_size=uint64_t(pos.back())+offsets.back();
    if(final_size>INT32_MAX) throw runtime_error("Atlas exceeds signed file offsets");
    f.seekp(table);
    f.write((const char*)pos.data(),pos.size()*4);
    // Close the reserved gap in-place, copying forward in bounded chunks.
    // No second temporary atlas is needed even for very large maps.
    vector<char> buf(1<<20);
    for(uint64_t i=0;i<offsets.back();i+=buf.size()) {
        size_t n=min<uint64_t>(buf.size(),offsets.back()-i);
        f.seekg(scratch+i); f.read(buf.data(),n);
        f.seekp(pos.back()+i); f.write(buf.data(),n);
    }
    return final_size;
}

// Sparse and independent of VTA2. Keep only the compressed corrections
// for tiles that were actually stored as pixels, in atlas index order.
struct LabelArchive {
    struct Packet { uint32_t index; Bytes data; };
    vector<Packet> packets;
    unsigned largest=0;
    void add(uint32_t index,TileResult& tile) {
        if(tile.patch.empty()) return;
        largest=max(largest,tile.label_bytes);
        packets.push_back({index,move(tile.patch)});
    }
    void save(const string& atlas,uint32_t atlas_size) const {
        string path=atlas;
        if(path.size()>=4 && path.compare(path.size()-4,4,".bin")==0) path.resize(path.size()-4);
        path+=".lbl";
        ofstream f(path+".tmp",ios::binary|ios::trunc);
        f.exceptions(ios::failbit|ios::badbit);
        f.write("LBL1",4);
        uint32_t count=uint32_t(packets.size());
        uint32_t header[]={atlas_size,count};
        f.write((char*)header,sizeof(header));
        uint32_t offset=12+8*(count+1);
        for(const auto& tile:packets) {
            uint32_t entry[]={tile.index,offset};
            f.write((char*)entry,sizeof(entry));
            if(tile.data.size()>INT32_MAX-offset) throw runtime_error("LBL1 exceeds signed file offsets");
            offset+=uint32_t(tile.data.size());
        }
        uint32_t end[]={UINT32_MAX,offset};
        f.write((char*)end,sizeof(end));
        for(const auto& tile:packets) f.write((const char*)tile.data.data(),tile.data.size());
        f.close();
        if(rename((path+".tmp").c_str(),path.c_str())!=0)
            throw runtime_error("move completed .lbl.tmp file to destination manually");
        cerr<<"LBL1 "<<offset<<" bytes; "<<count<<" tiles; max captions "<<largest<<" bytes"<<endl;
    }
};

static void save_vta(const string& path,double started) {
    unsigned count=0;
    for(int z=DETAIL;z<=last_level;++z) count+=16*groups(z)*groups(z);
    vector<uint32_t> offsets(count+1,0);
    fstream f(path+".tmp",ios::binary|ios::in|ios::out|ios::trunc);
    f.exceptions(ios::failbit|ios::badbit);
    f.write("VTA2",4);
    uint32_t header[]={unsigned(HALF),unsigned(HALF),unsigned(last_level-DETAIL+1),count};
    f.write((char*)header,sizeof(header));
    f.write((char*)palette,sizeof(palette));
    auto bounds_offset=f.tellp();
    uint32_t bounds[]={0,0,OVERVIEW};
    f.write((char*)bounds,sizeof(bounds));
    f.write((char*)blend,sizeof(blend));
    uint64_t index_offset=f.tellp();
    size_t pages=(count+PAGE-1)/PAGE;
    uint64_t scratch=index_offset+(pages+1)*4+pages*compressBound((PAGE+1)*4);
    f.seekp(scratch);
    uint64_t cursor=0;
    size_t index=0;
    LabelArchive labels;
    VectorStyle style{};
    memcpy(style.blend,blend,sizeof(blend));
    style.first_raster=OVERVIEW;
    size_t saved=0,previews=0;
    constexpr int batch=1024;
    omp_set_num_threads(min(8,omp_get_max_threads()));
    for(int z=last_level;z>=DETAIL;--z) {
        unique_ptr<Grid> overview;
        unique_ptr<Sectors> detail;
        if(z>=OVERVIEW) {
            overview=make_unique<Grid>(z);
            overview->prepare();
        } else detail=make_unique<Sectors>(z);
        int blocks=groups(z),n=blocks*blocks;
        unsigned max_raw=0,max_packed=0;
        for(int first=0;first<n;first+=batch) {
            int m=min(batch,n-first);
            vector<array<TileResult,16>> results(m);
            exception_ptr failed;
            #pragma omp parallel
            {
                Raster raster;
                Encoder data;
                #pragma omp for schedule(dynamic,2)
                for(int i=0;i<m;++i) {
                    int id=first+i;
                    try {
                        if(overview) {
                            auto &w=overview->q[id];
                            bool empty=w.labels.empty();
                            for(int k=1;k<=12 && empty;++k) empty=w.refs[k].empty();
                            if(empty) continue;
                            data.overview(*overview,id,raster,results[i]);
                        } else {
                            for(int j=0;j<16;++j) {
                                int x=id%blocks*4+j%4, y=id/blocks*4+j/4;
                                data.pack(*detail,x,y,raster,style,results[i][j]);
                            }
                        }
                    } catch(...) {
                        #pragma omp critical
                        { if(!failed) failed=current_exception(); }
                    }
                }
            }
            if(failed) rethrow_exception(failed);
            // Decide in disk order, independently of worker scheduling.
            // A slightly larger ready-made tile can only spend bytes
            // already saved elsewhere. Leave room for index variation.
            for(auto &result:results) for(auto &tile:result) {
                bool ready=!tile.fast.empty() && (tile.fast.size()<=tile.packed.size()
                    || tile.fast.size()+65536<=tile.packed.size()+saved);
                if(ready) {
                    saved=saved+tile.packed.size()-tile.fast.size();
                    ++previews;
                }
                const auto &t=ready?tile.fast:tile.packed;
                if(overview || ready) labels.add(uint32_t(index),tile);
                unsigned length=ready?PIXELS:tile.raw_size;
                if(length>MAX_RAW) throw runtime_error("vector sector exceeds 512 KiB on PSP");
                max_raw=max(max_raw,length);
                if(t.size()>MAX_PACKED) throw runtime_error("compressed sector exceeds 256 KiB on PSP");
                offsets.at(index++)=cursor;
                if(!t.empty()) f.write((char*)t.data(),t.size());
                cursor+=t.size();
                max_packed=max(max_packed,unsigned(t.size()));
                if(cursor>=2147483648u) throw runtime_error("Atlas exceeds signed file offsets");
            }
            if((first/batch)%16==15 || first+m==n)
                cerr<<"z"<<z<<" "<<first+m<<"/"<<n<<"  "<<cursor/1048576<<" MiB  "
                    <<int(omp_get_wtime()-started)<<" s  max_raw "<<max_raw<<" max_packed "<<max_packed<<endl;
        }
        bounds[0]=max(bounds[0],max_raw);
        bounds[1]=max(bounds[1],max_packed);
    }
    if(index!=count) throw runtime_error("unexpected index size");
    offsets.back()=cursor;
    f.seekp(bounds_offset);
    f.write((char*)bounds,sizeof(bounds));
    uint64_t size=write_index(f,offsets,index_offset,scratch);
    f.close();
    filesystem::resize_file(path+".tmp",size);
    if(rename((path+".tmp").c_str(),path.c_str())!=0)
        throw runtime_error("move completed .tmp atlas to destination manually");
    labels.save(path,uint32_t(size));
    cerr<<"VTA2 "<<size<<" bytes; max_raw "<<bounds[0]<<" max_packed "<<bounds[1]
        <<"; dense "<<previews<<" tiles saving "<<saved<<" bytes"<<endl;
}

// Preflight the small GEO record headers before the legacy WKB reader.
// Layer 13 is a drawing color, never an input shape. Detect short final
// records as well as truncated headers before starting a large export.
static uint64_t inspect(const char *path) {
    ifstream input(path,ios::binary);
    if(!input) throw runtime_error(path);
    uint64_t bytes=0;
    for(;;) {
        uint8_t header[14];
        if(!input.read((char*)header,sizeof(header))) {
            if(input.eof() && !input.gcount()) break;
            throw runtime_error(string("truncated geometry header in ")+path);
        }
        uint32_t length;
        memcpy(&length,header+8,4);
        int kind=header[12],chars=header[13];
        if(!kind || kind==13 || kind>18 || !length || length>256u*1024*1024)
            throw runtime_error(string("invalid geometry header in ")+path);
        input.ignore(length+chars);
        if(input.gcount()!=length+chars) throw runtime_error(string("truncated geometry in ")+path);
        bytes+=sizeof(header)+length+chars;
    }
    return bytes;
}
} // namespace vta

int main(int argc,char **argv) try {
    if(argc<6 || strcmp(argv[1],"--center") || !coordinate(argv[2],center_lat,90)
       || abs(center_lat)>=90 || !coordinate(argv[3],center_lon,180)) {
        cerr<<"Usage: vector_tiles --center LAT LON tiles.bin input.geo [...]"<<endl;
        return 1;
    }
    HALF=786432; first_level=vta::DETAIL; last_level=13;
    east=111320*cos(center_lat*PI/180);
    double start=omp_get_wtime();
    colors();
    ifstream file("assets/font.bin",ios::binary);
    font.assign(istreambuf_iterator<char>(file),istreambuf_iterator<char>());
    if(font.size()<BITMAP) throw runtime_error("missing font");
    uint64_t bytes=0;
    for(int i=5;i<argc;++i) bytes+=vta::inspect(argv[i]);
    geometry.reserve(min<uint64_t>(60000000,bytes/16));
    ids.reserve(min<uint64_t>(7500000,bytes/130));
    for(int i=5;i<argc;++i) load(argv[i]);
    ids.clear(); ids.rehash(0);
    bool has_shapes=false;
    for(const auto& layer:shapes) if(!layer.empty()) has_shapes=true;
    if(!has_shapes) throw runtime_error("no geometry in the selected map area");
    sort(names.begin(),names.end(),[](const Name& a,const Name& b) {
        if(a.kind!=b.kind)return a.kind>b.kind;
        if(a.kind>=14 && a.text.size()!=b.text.size())return a.text.size()<b.text.size();
        return abs(a.d.x)+abs(a.d.y)>abs(b.d.x)+abs(b.d.y);
    });
    vta::save_vta(argv[4],start);
    return 0;
} catch(const exception& error) {
    cerr<<"vector_tiles: "<<error.what()<<endl;
    return 1;
}
