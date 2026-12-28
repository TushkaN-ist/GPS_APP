// Compute the union of seven metric-specific contraction hierarchies. Keep
// the original vertex offsets so that the PSP can share snaps and geometry.
// A bounded witness search can introduce redundant shortcuts, never removes
// a path unless an actual alternative with the same permissions exists.
#include "../../psp/include/region_format.h"
#include <algorithm>
#include <vector>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <stdexcept>
#include <ctime>
#include <zlib.h>
using namespace std;
using U=uint32_t;
using B=uint8_t;
using Blob=vector<B>;
static const U NIL=~0u, ALL=254, FAST=0x54, SHORT=0xaa;
static void check(bool ok,const char* why){if(!ok) throw runtime_error(why);}
template<class T> void read(FILE* f,T* p,size_t n){check(fread(p,sizeof(T),n,f)==n,"Short read");}
template<class T> void write(FILE* f,T* p,size_t n){check(fwrite(p,sizeof(T),n,f)==n,"Short write");}
static void put(Blob& v,U x){while(x>127){v.push_back(B(x|128));x>>=7;}v.push_back(B(x));}
static void two(Blob& v,U x){check(x<=65535,"Long record");v.push_back(B(x));v.push_back(B(x>>8));}
static double seconds(){return double(clock())/CLOCKS_PER_SEC;}

#include "road_network.h"
#include <numeric>
struct Mark{XY a,b;U flags;};
static U hashxy(XY a,XY b){
    U u=U(a.x)*2654435761u+U(a.y)*2246822519u,v=U(b.x)*2654435761u+U(b.y)*2246822519u;
    u+=v;u^=u>>16;u*=0x7feb352du;return u^(u>>15);
}
static bool eq(XY a,XY b){return a.x==b.x&&a.y==b.y;}
struct Tags {
    vector<Mark> data; vector<U> next,head;
    U mask=1,mode;
    Tags(const char *path,U m):mode(m){
        FILE *f=fopen(path,"rb");check(f!=nullptr,"Missing tags");
        fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
        check(bytes>=0&&bytes%sizeof(Mark)==0,"Invalid marks");data.resize(bytes/sizeof(Mark));
        read(f,data.data(),data.size());fclose(f);
        while(mask<data.size()*2)mask=mask*2+1;
        head.assign(mask+1,NIL);next.resize(data.size());
        for(U i=0;i<data.size();i++){
            auto &a=data[i];U &slot=head[hashxy(a.a,a.b)&mask];
            next[i]=slot;slot=i;
        }
    }
    U flags(XY a,XY b)const{
        U result=0;
        for(U i=head[hashxy(a,b)&mask];i!=NIL;i=next[i]){
            auto &m=data[i];bool f=eq(a,m.a)&&eq(b,m.b);
            if(!f&&!(eq(a,m.b)&&eq(b,m.a)))continue;
            if(m.flags&(f?mode:mode<<3))result|=2;
            if(m.flags&64)result|=4;
        }
        return result;
    }
};
struct Vertex{
    U pos,rank=0,first[2]={NIL,NIL};
};
struct Arc{
    U a,b,fast,dm,via,mask,next[2];
    U cost(U bit)const{return bit&SHORT?dm:fast;}
};
struct Step{U cost,v;bool operator<(const Step& s)const{return cost>s.cost;}};
struct Graph {
    bool score_core=false;
    RoadHeader h;
    U packed,blocked_toll=0,blocked_dirt=0;
    Blob base;
    vector<Vertex> nodes;
    vector<Arc> arcs;
    vector<U> order,id,dist[2],touched[2];
    vector<Step> heap[2];
    vector<Blob> edits;
    const Place &p(U i)const{return *reinterpret_cast<const Place*>(&base[nodes[i].pos]);}
    const Link *links(U i)const{return reinterpret_cast<const Link*>(&p(i)+1);}
    U index(U pos)const{
        check(pos>=h.vertex_begin&&pos<h.bytes&&(pos-h.vertex_begin)%12==0,"Bad vertex");
        U i=id[(pos-h.vertex_begin)/12];check(i!=NIL,"Not a vertex");return i;
    }
    void add(U a,U b,U fast,U dm,U via,U mask){
        U n=arcs.size();
        arcs.push_back({a,b,fast,dm,via,mask,{nodes[a].first[0],nodes[b].first[1]}});
        nodes[a].first[0]=nodes[b].first[1]=n;
    }
    void load(const char *path,const char *tags,const char *raw){
        FILE *f=fopen(path,"rb");check(f!=nullptr,"Missing profile");
        read(f,&h,1);
        check(!memcmp(h.magic,"MCZ2",4)&&h.version==1&&h.bytes<0x80000000u&&h.vertices&&
              h.bytes==h.vertex_begin+12ull*(h.vertices+h.original+h.shortcuts),"Invalid MCZ2");
        U count=(h.bytes+4095)/4096;
        vector<U> ofs(count+1);read(f,ofs.data(),ofs.size());packed=ofs.back();
        check(ofs[0]==32+4*(count+1),"Invalid index");
        base.resize(h.bytes);
        for(U j=0;j<count;j++){
            B buf[4160];U n=ofs[j+1]-ofs[j];check(n&&n<=sizeof(buf),"Bad MCZ2 page");
            read(f,buf,n);uLongf size=min(4096u,h.bytes-j*4096);
            check(uncompress(&base[j*4096],&size,buf,n)==Z_OK && size==min(4096u,h.bytes-j*4096),"Bad MCZ2 data");
        }
        check(fgetc(f)==EOF,"Trailing bytes");fclose(f);
        U n=h.vertices,here=h.vertex_begin;
        nodes.resize(n);id.assign((h.bytes-h.vertex_begin)/12,NIL);
        for(U i=0;i<n;i++){
            check(here<h.bytes,"Invalid places");
            nodes[i].pos=here;id[(here-h.vertex_begin)/12]=i;
            here+=12*(1+p(i).forward+p(i).backward);
        }
        check(here==h.bytes,"Invalid counts");
        vector<U> deg(n);
        for(U i=0;i<n;i++)
            for(U j=0;j<U(p(i).forward+p(i).backward);j++)deg[index(links(i)[j].to)]++;
        for(U i=0;i<n;i++)if(!deg[i])order.push_back(i);
        for(U j=0;j<order.size();j++){
            U v=order[j];nodes[v].rank=j;
            for(U k=0;k<U(p(v).forward+p(v).backward);k++){
                U z=index(links(v)[k].to);if(!--deg[z])order.push_back(z);
            }
        }
        check(order.size()==n,"Hierarchy cycle");
        vector<U>().swap(id);vector<U>().swap(deg);

        // A faster shortcut can replace an original edge entirely in the
        // old profile. Restore ALL raw edges and turn states before changing
        // weights. Equal-position states are assigned bijectively within
        // each access class; no edges are borrowed from the old hierarchy.
        ImportedNetwork net; net.import(raw,h.mode);
        check(net.xy.size()==n,"Mismatched raw state count");
        vector<U> perm(n),old(n),mapping(n);
        iota(perm.begin(),perm.end(),0);iota(old.begin(),old.end(),0);
        const Snap* snaps=reinterpret_cast<const Snap*>(base.data()+h.vertex_begin-8*n);
        auto flags=[&](U i){return (snaps[i].x&CAN_USE?1:0)|(snaps[i].y&CAN_USE?2:0);};
        auto less=[](int x,int y,int f,U a,int X,int Y,int F,U b){
            return x!=X?x<X:y!=Y?y<Y:f!=F?f<F:a<b;
        };
        sort(perm.begin(),perm.end(),[&](U a,U b){
            return less(net.xy[a].x,net.xy[a].y,net.flags[a],a,net.xy[b].x,net.xy[b].y,net.flags[b],b);
        });
        sort(old.begin(),old.end(),[&](U a,U b){
            return less(p(a).x,p(a).y,flags(a),a,p(b).x,p(b).y,flags(b),b);
        });
        for(U i=0;i<n;i++){
            U a=perm[i],b=old[i];
            check(net.xy[a].x==p(b).x&&net.xy[a].y==p(b).y&&flags(b)==net.flags[a]&&snaps[b].vertex==nodes[b].pos,
                  "Raw/MCZ2 projection or access mismatch");
            mapping[a]=b;
        }
        vector<U>().swap(perm);vector<U>().swap(old);
        Tags marks(tags,h.mode);
        vector<B> gate(n);
        for(U i=0;i<n;i++){XY a={p(i).x,p(i).y};gate[i]=marks.flags(a,a)&2;}
        arcs.reserve(h.original+h.shortcuts+h.shortcuts/3+64);
        for(U i=0;i<net.source.size();i++){
            U a=mapping[net.source[i]],b=mapping[net.target[i]];
            XY x={p(a).x,p(a).y},y={p(b).x,p(b).y};
            U f=marks.flags(x,y)|gate[a]|gate[b];
            blocked_toll+=!!(f&2);blocked_dirt+=!!(f&4);
            U allowed=ALL;
            if(f&2)allowed&=0x33;
            if(f&4)allowed&=0x0f;
            double dx=x.x-y.x,dy=x.y-y.y;
            U dm=max(1u,U(ceil(10*sqrt(dx*dx+dy*dy))));
            bool parallel=false;
            for(U j=nodes[a].first[0];j!=NIL;j=arcs[j].next[0])if(arcs[j].b==b){
                arcs[j].fast=min(arcs[j].fast,net.weight[i]);parallel=true;break;
            }
            if(!parallel)add(a,b,net.weight[i],dm,NIL,allowed);
        }
        printf("Mode %u: %u vertices, %zu base arcs, toll %u, dirt %u (%.2fs)\n",h.mode,n,arcs.size(),blocked_toll,blocked_dirt,seconds());
    }
    bool shorter(U a,U b,U rank,U bound,U bit){
        U limit=220;
        for(int dir=0;dir<2;dir++){
            U v=dir?b:a;
            for(U x:touched[dir])dist[dir][x]=NIL;
            dist[dir][v]=0;
            touched[dir].clear();touched[dir].push_back(v);
            heap[dir].clear();heap[dir].push_back({0,v});
        }
        while(limit--&&!heap[0].empty()&&!heap[1].empty()){
            if(heap[0].front().cost+heap[1].front().cost>bound)return false;
            U dir=heap[0].front().cost>heap[1].front().cost;
            auto& pq=heap[dir];
            pop_heap(pq.begin(),pq.end());auto q=pq.back();pq.pop_back();
            if(q.cost!=dist[dir][q.v])continue;
            for(U *it=&nodes[q.v].first[dir];*it!=NIL;){
                auto& e=arcs[*it];U v=dir?e.a:e.b;
                // The current contraction still needs the two incident
                // lists for link creation, but not their reverse copies.
                if(!e.mask||nodes[v].rank<=rank){*it=e.next[dir];continue;}
                it=&e.next[dir];
                if(!(e.mask&bit))continue;
                U cost=q.cost+e.cost(bit);
                if(cost>bound||dist[dir][v]<=cost)continue;
                if(dist[1-dir][v]<=bound-cost)return true;
                if(dist[dir][v]==NIL)touched[dir].push_back(v);
                dist[dir][v]=cost;
                pq.push_back({cost,v});push_heap(pq.begin(),pq.end());
            }
        }
        return false;
    }
    // Only directed witnesses omitting the contracted vertex are eligible.
    U witness(U a,U b,U rank,U fast,U dm,U mask){
        U covered=0;
        for(U left=mask;left;left&=left-1){
            U bit=left&-left;
            if(covered&bit)continue;
            if(shorter(a,b,rank,bit&FAST?fast:dm,bit)) {
                covered|=bit;
                if(h.mode==2)covered|=(bit&FAST)?bit<<1:bit>>1;
            }
        }
        return covered;

    }
    void link(U a,U b,U v,U fast,U dm,U mask){
        if(!mask||a==b)return;
        U here=nodes[a].rank<nodes[b].rank?a:b,other=here==a?b:a;
        U rev=here!=a;
        for(U i=nodes[here].first[rev];i!=NIL;i=arcs[i].next[rev]){
            Arc& e=arcs[i];
            if((rev?e.a:e.b)!=other)continue;
            if(e.fast<=fast)mask&=~(e.mask&FAST);
            if(e.dm<=dm)mask&=~(e.mask&SHORT);
            if(!mask)return;
        }
        // The baseline already selected most shortcuts. Use its via as a
        // cheap witness-search hint only. None of its costs are inherited.
        bool baseline=false;
        const Place &q=p(here);
        auto start=links(here)+(rev?q.forward:0);
        for(U j=0;j<(rev?q.backward:q.forward);j++)if(start[j].to==nodes[other].pos&&start[j].via==nodes[v].pos){baseline=true;break;}
        if(!baseline || score_core)mask&=~witness(a,b,nodes[v].rank,fast,dm,mask);
        if(!mask)return;
        for(U i=nodes[here].first[rev];i!=NIL;i=arcs[i].next[rev]){
            Arc& e=arcs[i];if((rev?e.a:e.b)==other)e.mask&=~mask;
        }
        add(a,b,fast,dm,v,mask);
    }
    void emit(U v,U rev,const vector<U>& list){
        const Place& q=p(v);
        U n=rev?q.backward:q.forward;
        auto orig=links(v)+(rev?q.forward:0);
        Blob& data=edits[v];size_t prefix=data.size();
        auto code=[&](U index,U mask,U fast,U dm,U to,U via){
            if(data.size()==prefix){two(data,((nodes[v].pos-h.vertex_begin)&4095)/2+rev);two(data,0);}
            bool modified=(mask&SHORT)&&fast!=dm;
            put(data,(index<<2)|(mask!=ALL?1:0)|(modified?2:0));
            if(mask!=ALL)data.push_back(B(mask));
            if(!index){put(data,to);put(data,fast);put(data,via);}
            if(modified)put(data,dm);
        };
        // Two variants can use different lower paths through the SAME
        // via node with the same fast cost (even with different lengths).
        // One original slot can represent only one such variant. Account
        // for its mask once and append any other variants explicitly.
        for(U k=0;k<n;k++){
            const auto &l=orig[k];
            U mask=0,dm=l.weight;
            for(U i:list){
                auto &e=arcs[i];
                if(l.to!=nodes[rev?e.a:e.b].pos||l.via!=(e.via==NIL?0:nodes[e.via].pos)||e.fast!=l.weight)continue;
                mask=e.mask;dm=e.dm;e.mask|=256;break;
            }
            if(mask!=ALL||dm!=l.weight)code(k+1,mask,l.weight,dm,0,0);
        }
        for(U i:list){
            auto &e=arcs[i];
            U dest=nodes[rev?e.a:e.b].pos,via=e.via==NIL?0:nodes[e.via].pos;
            if(e.mask&256)e.mask&=ALL;
            else code(0,e.mask,e.fast,e.dm,dest,via);
        }
        if(data.size()!=prefix){
            U len=data.size()-prefix-4;check(len<=65535,"Excessive edits");
            data[prefix+2]=B(len);data[prefix+3]=B(len>>8);
        }
    }
    void build(){
        vector<U> up[2];for(auto& d:dist)d.assign(nodes.size(),NIL);edits.resize(nodes.size());
        // The union of the seven metrics can have a very different top
        // core. Never eliminate a dense hub ahead of its cheaper neighbours.
        // Defer it to the next pass. Only the already contracted ranks have
        // significance to the witness searches.
        vector<pair<U,U>> later;
        U ceiling=64,rank=0;
        while(!order.empty()){
        later.clear();
        score_core=rank>0;
        for(U v:order){
            nodes[v].rank=rank;
            for(U dir:{0u,1u}){
                up[dir].clear();
                for(U i=nodes[v].first[dir];i!=NIL;i=arcs[i].next[dir]){
                    auto &e=arcs[i];if(e.mask&&nodes[dir?e.a:e.b].rank>nodes[v].rank)up[dir].push_back(i);
                }
            }
            U score=up[0].size()*up[1].size();
            if(score>ceiling){
                nodes[v].rank=NIL;
                later.emplace_back(score,v);
                continue;
            }
            emit(v,0,up[0]);emit(v,1,up[1]);
            for(U i:up[1]){
                const auto a=arcs[i];
                for(U j:up[0]){
                    const auto b=arcs[j];
                    link(a.a,b.b,v,a.fast+b.fast,a.dm+b.dm,a.mask&b.mask);
                }
            }
            rank++;
        }
        sort(later.begin(),later.end());
        if(later.size()*4>=order.size()*3)ceiling=max(ceiling+ceiling/3,later[0].first);
        order.clear();
        for(auto pair:later){nodes[pair.second].rank=rank+order.size();order.push_back(pair.second);}
        printf("Remaining %zu, threshold %u %.2fs\n",order.size(),ceiling,seconds());
        }
        check(rank==nodes.size(),"Unprocessed nodes");
        printf("%zu arcs before packing, %.2fs\n",arcs.size(),seconds());
    }
    void save(const char* path){
        FILE *f=fopen(path,"wb");check(f!=nullptr,"Cannot open options output");
        U count=(h.bytes-h.vertex_begin+4095)/4096;
        U header[]={0x3154504f,1,h.mode,h.bytes,packed,h.vertex_begin,0,count};
        vector<U> offsets(count+1);
        write(f,header,8);write(f,offsets.data(),offsets.size());
        Blob buf;U v=0,largest=0;
        for(U j=0;j<count;j++){
            buf.clear();offsets[j]=ftell(f);
            while(v<nodes.size()&&(nodes[v].pos-h.vertex_begin)/4096==j){
                buf.insert(buf.end(),edits[v].begin(),edits[v].end());++v;
            }
            if(buf.empty())continue;
            check(buf.size()<=32768,"Page exceeds PSP limit");largest=max(largest,U(buf.size()));
            B z[32832];uLongf n=sizeof(z);
            check(compress2(z,&n,buf.data(),buf.size(),3)==Z_OK,"Compression failed");write(f,z,n);
        }
        header[6]=offsets.back()=ftell(f);rewind(f);
        write(f,header,8);write(f,offsets.data(),offsets.size());check(!fclose(f),"Close failed");
        printf("%u bytes (%u peak block) in %.2fs\n",header[6],largest,seconds());
    }
};
int main(int argc,char**argv)try{
    setvbuf(stdout,nullptr,_IONBF,0);
    check(argc==5,"Usage: road_options roadsN.bin tags.raw optN.bin raw.bin");
    Graph g;g.load(argv[1],argv[2],argv[4]);g.build();g.save(argv[3]);return 0;
}catch(const exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
