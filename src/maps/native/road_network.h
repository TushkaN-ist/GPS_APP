#pragma once
#include "../../psp/include/region_format.h"
#include <cstdint>
#include <vector>
#include <cstdio>
#include <stdexcept>
using namespace std;
// Common expansion of directed raw edges into turn-aware routing states.
using U = uint32_t;
struct Node { int32_t x, y; U first; };
struct Edge { U to; uint16_t dm; uint8_t modes, kind; };
struct Ban { U incoming, outgoing, modes; };
struct XY { int x,y; };
static_assert(sizeof(Node)==12 && sizeof(Edge)==8 && sizeof(Ban)==12);
static_assert(sizeof(RoadHeader)==32 && sizeof(Place)==12 && sizeof(Link)==12 && sizeof(Snap)==8);

static void need(bool ok,const char* msg) { if(!ok) throw runtime_error(msg); }
template<class T> void read_all(FILE* f, vector<T>& v) {
    need(fread(v.data(),sizeof(T),v.size(),f)==v.size(),"Incomplete graph");
}
template<class T> void write_all(FILE* f,const T* data,size_t n) {
    need(fwrite(data,sizeof(T),n,f)==n,"Write failed");
}
template<class T> void release(vector<T>& v) { vector<T>().swap(v); }

static U cost(Edge e, U mode) {
    const U car[]={100,240,145,115,100,100}, bike[]={100,110,110,140,180,210};
    U multiplier=mode==1 ? car[e.kind] : mode==4 ? bike[e.kind] : 100;
    return (e.dm*multiplier+99)/100;
}

struct ImportedNetwork {
    vector<XY> xy;
    vector<uint8_t> flags;
    vector<U> source,target,weight;
    void import(const char *file,U mode) {
        FILE* f=fopen(file,"rb");
        U counts[3];
        need(f && fread(counts,4,3,f)==3,"Cannot read graph header");
        U n=counts[0], e=counts[1];
        vector<Node> nodes(n+1);
        vector<Edge> edges(e);
        vector<Ban> bans(counts[2]);
        read_all(f,nodes); read_all(f,edges); read_all(f,bans);
        fclose(f);
        need(n && nodes[n].first==e,"Bad node index");
        vector<U> id(n,~0u), arrival(e,~0u);
        U total=0;
        for(U v=0;v<n;++v) {
            need(nodes[v].first<=nodes[v+1].first,"Invalid road data");
            for(U j=nodes[v].first;j<nodes[v+1].first;++j) if(edges[j].modes&mode) {
                need(edges[j].to<n && edges[j].kind<6 && edges[j].dm,"Invalid edge");
                id[v]=id[edges[j].to]=0;
                ++total;
            }
        }
        xy.reserve(n + bans.size());
        for(U i=0;i<n;++i) if(id[i]==0) {
            id[i]=xy.size();
            xy.push_back({nodes[i].x,nodes[i].y});
        }
        // Split only arrivals subject to a turn restriction. The unrestricted
        // vertex remains a legal starting point. Split copies are goal-only
        // for snapping, and can continue only on permitted outgoing arcs.
        U base=xy.size();
        for(auto b:bans) if(b.modes&mode) {
            need(b.incoming<e && b.outgoing<e,"Invalid ban");
            if(arrival[b.incoming]!=~0u) continue;
            arrival[b.incoming]=xy.size();
            xy.push_back(xy[id[edges[b.incoming].to]]);
        }
        flags.resize(xy.size());
        source.reserve(total+8*bans.size());target.reserve(source.capacity());weight.reserve(source.capacity());
        auto emit=[&](U x,U j){
            auto a=edges[j];
            if(!(a.modes&mode)) return;
            U y=arrival[j]==~0u?id[a.to]:arrival[j];
            if(x==y) return;
            source.push_back(x);target.push_back(y);weight.push_back(cost(a,mode));
            if(x<base) flags[x]|=1;
            flags[y]|=2;
        };
        for(U i=0;i<n;++i) if(id[i]!=~0u)
            for(U j=nodes[i].first;j<nodes[i+1].first;++j) emit(id[i],j);
        for(U i=0,h;i<bans.size();i=h) {
            U in=bans[i].incoming;
            h=i+1;
            while(h<bans.size() && bans[h].incoming==in) ++h;
            if(arrival[in]==~0u) continue;
            U via=edges[in].to;
            for(U j=nodes[via].first;j<nodes[via+1].first;++j) {
                bool blocked=false;
                for(U k=i;k<h;++k) if(bans[k].outgoing==j && (bans[k].modes&mode)) blocked=true;
                if(!blocked) emit(arrival[in],j);
            }
        }
        printf("Mode %u: %zu vertices, %zu arcs, %zu turn states\n",mode,xy.size(),source.size(),xy.size()-base);
    }
};
