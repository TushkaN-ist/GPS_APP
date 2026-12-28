// Generate a raw regional graph, then compare the real C/PSP query against
// Dijkstra on the uncontracted directed edges. The oracle never reads OPT1.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <queue>
#include <stdexcept>
#include <vector>
extern "C" {
#include "route.h"
}
using namespace std;
using U = uint32_t;
constexpr U all = CAR|FOOT|BIKE, inf = UINT32_MAX;
struct Arc { U from; Edge edge; U toll; bool dirt; };
struct RawNode { Point p; U first; };
struct Mark { Point a,b; U mask; };
static_assert(sizeof(RawNode)==12 && sizeof(Edge)==8 && sizeof(Ban)==12 && sizeof(Mark)==20);
static vector<Point> points = {
    {0,0},{100,0},{200,0}, {0,-48},{200,-48}, {0,90},{200,90},
    {100,34},{100,165}, {300,0},{390,-30},{390,30}, {0,300},{100,300}
};
static vector<Arc> arcs;
static vector<Mark> tags;
static vector<Ban> bans;
static vector<U> gate;
static vector<vector<U>> adj;
static constexpr U grid = 14;
static bool dense;

static void check(bool valid,const char* why) {
    if(!valid) throw runtime_error(why);
}
static bool same(Point x,Point y) { return x.x==y.x && x.y==y.y; }

static void road(U a,U b,U kind,U forward=all,U backward=all,U toll=0,U reverse=0,bool dirt=false) {
    Point p=points[a], q=points[b];
    auto dm=uint16_t(ceil(10*hypot(p.x-q.x,p.y-q.y)));
    check(dm>0 && dm<=3000,"Invalid fixture distance");
    if(forward) arcs.push_back({a,{b,dm,uint8_t(forward),uint8_t(kind)},toll,dirt});
    if(backward) arcs.push_back({b,{a,dm,uint8_t(backward),uint8_t(kind)},reverse,dirt});
    if(toll||reverse||dirt) tags.push_back({p,q,toll|(reverse<<3)|(dirt?64u:0u)});
}
static U edge(U a,U b) {
    for(U i:adj[a]) if(arcs[i].edge.to==b) return i;
    throw runtime_error("Expanded route uses a nonexistent or reversed arc");
}

static void fixture() {
    // 0 -> 2: short dirt road, faster motorway with a directional toll,
    // longer paved alternative, and two mode-specific cycle/foot links.
    road(0,1,1,all,all,0,0,true); road(1,2,1,all,all,0,0,true);
    road(0,3,5); road(3,4,5,all,all,CAR|BIKE); road(4,2,5);
    road(0,5,3); road(5,6,3); road(6,2,3);
    road(0,7,0,FOOT|BIKE,FOOT); road(7,2,0,FOOT|BIKE,FOOT);
    road(5,8,2); road(8,6,2,all,all,0,FOOT);
    // One directed bridge into a loop, and a disconnected two-node island.
    road(2,9,3,all,0); road(9,10,3); road(10,11,3); road(11,9,3);
    road(12,13,2);
    // Several compressed pages and long chains of shortcuts, with a fixed
    // pseudo-random mix of surface, toll, class and direction.
    U seed=0x75bb3b21;
    auto next=[&](){seed=1664525u*seed+1013904223u; return seed>>8;};
    const int width=dense?22:10, height=dense?16:8;
    for(int y=0;y<height;y++) for(int x=0;x<width;x++)
        points.push_back({-2350+x*97+int(next()%17),1800+y*101+int(next()%13)});
    auto link=[&](U a,U b,bool diagonal){
        U k=next()%6, f=diagonal?1+(next()%7):all, r=diagonal?next()%8:all;
        U toll=next()%5==0?1+(next()%7):0;
        U reverse=next()%6==0?1+(next()%7):0;
        bool dirt=next()%5==0;
        road(a,b,k,f,r,toll,reverse,dirt);
    };
    for(int y=0;y<height;y++) for(int x=0;x<width;x++){
        U v=grid+y*width+x;
        if(x) link(v-1,v,false);
        if(y) link(v-width,v,false);
        if(x&&y&&(dense||next()%3==0)) link(v-width-1,v,true);
        if(dense){
            // More than eight arcs in and out at the interior hubs force
            // OPT1 to defer their contraction past the first score limit.
            if(x+1<width && y) link(v-width+1,v,false);
            if(x>=2) link(v-2,v,false);
            if(y>=2) link(v-2*width,v,false);
            if(y>=2 && x) link(v-2*width-1,v,true);
        }
    }
    gate.resize(points.size());
    gate[9]=CAR;
    tags.push_back({points[9],points[9],256|CAR});
    stable_sort(arcs.begin(),arcs.end(),[](auto& a,auto& b){return a.from<b.from;});
    adj.resize(points.size());
    for(U j=0;j<arcs.size();++j) adj[arcs[j].from].push_back(j);
    // Entering junction 5 from 0 cannot lead directly to 6 on a bicycle.
    bans.push_back({edge(0,5),edge(5,6),BIKE});
}

template<class T> static void write(FILE* f,const T& t) {
    check(fwrite(&t,sizeof(t),1,f)==1,"Writing fixture failed");
}
static void generate() {
    FILE* f=fopen("raw.bin","wb");
    check(f,"Cannot open raw.bin");
    write(f,U(points.size())); write(f,U(arcs.size())); write(f,U(bans.size()));
    U first=0;
    for(U i=0;i<points.size();++i){
        write(f,RawNode{points[i],first});
        first+=adj[i].size();
    }
    write(f,RawNode{{},first});
    for(auto& a:arcs) write(f,a.edge);
    for(auto b:bans) write(f,b);
    check(fclose(f)==0,"Closing raw.bin failed");
    f=fopen("tags.raw","wb");
    check(f,"Cannot open tags.raw");
    for(auto m:tags) write(f,m);
    check(fclose(f)==0,"Closing tags.raw failed");
}

// Model turn restrictions by keeping the incoming raw edge as the state.
static U weight(U prev,U i,U mode,U mask) {
    const Arc& a=arcs[i];
    if(!(a.edge.modes&mode)) return inf;
    if((mask&ROUTE_NO_DIRT)&&a.dirt) return inf;
    if((mask&ROUTE_NO_TOLL)&&((a.toll|gate[a.from]|gate[a.edge.to])&mode)) return inf;
    for(auto ban:bans)
        if(ban.in_edge==prev && ban.out_edge==i && (ban.modes&mode)) return inf;
    static const U car[]={100,240,145,115,100,100}, bike[]={100,110,110,140,180,210};
    U factor=(mask&ROUTE_SHORTEST)||mode==FOOT?100:
             mode==CAR?car[a.edge.kind]:bike[a.edge.kind];
    return (factor*a.edge.dm+99)/100;
}

static vector<U> dijkstra(U from,U mode,U mask,U trace=inf) {
    vector<U> best(points.size(),inf), dist(arcs.size()+1,inf);
    vector<U> prev(dist.size(),inf);
    using Item=pair<U,U>;
    priority_queue<Item,vector<Item>,greater<Item>> q;
    U source=arcs.size();
    dist[source]=0;
    q.emplace(0,source);
    while(!q.empty()){
        auto [cost,in]=q.top(); q.pop();
        if(cost!=dist[in]) continue;
        U v=in==source?from:arcs[in].edge.to;
        best[v]=min(best[v],cost);
        if(v==trace) {
            vector<U> path;
            for(U j=in;j!=source;j=prev[j]) path.push_back(arcs[j].edge.to);
            fprintf(stderr,"Dijkstra: %u",from);
            for(auto j=path.rbegin();j!=path.rend();++j) fprintf(stderr," -> %u",*j);
            fprintf(stderr,"\n");
            break;
        }
        for(U j:adj[v]){
            U w=weight(in,j,mode,mask);
            if(w==inf||cost+w>=dist[j]) continue;
            dist[j]=cost+w;
            prev[j]=in;
            q.emplace(cost+w,j);
        }
    }
    return best;
}

static void geometry(const Route& route,U a,U b,U mode,U mask) {
    check(route.count>=2&&same(route.points[0],points[a])&&
          same(route.points[route.count-1],points[b]),"Wrong route endpoints");
    U cost=0, prev=inf;
    double length=0;
    for(U j=1;j<route.count;j++){
        Point p=route.points[j], last=route.points[j-1];
        auto it=find_if(points.begin(),points.end(),[&](Point q){return same(p,q);});
        check(it!=points.end(),"Unknown expanded vertex");
        U id=U(it-points.begin()), i=edge(a,id);
        U w=weight(prev,i,mode,mask);
        check(w!=inf,"Expanded shortcut violates a restriction");
        cost+=w;
        length+=hypot(p.x-last.x,p.y-last.y);
        a=id; prev=i;
    }
    check(cost==route.cost,"Expanded geometry has a different cost");
    check(abs(int(route.dm)-int(10*length+0.5))<=1,"Wrong route length");
}

static void compare() {
    Map db={}; db.regional=2;
    check(region_open_roads(&db),"Cannot open MCZ2 files");
    U ok=0,none=0;
    for(U mask:{0u,7u,2u,5u,1u,6u,3u,4u}) for(U mode:{CAR,FOOT,BIKE}){
        map_set_options(mode,mask);
        U n=0,missing=0;
        for(U a=0;a<points.size();a++) {
            if(dense && a<grid && a!=0) continue;
            if(a>=grid){
                if(!dense && (a-grid)%9) continue;
                if(dense && a-grid!=0 && a-grid!=21 && a-grid!=170 && a-grid!=330 && a-grid!=351) continue;
            }
            if(a==7 && mode==CAR) continue; // Foot/cycle link has no car vertex.
            auto oracle=dijkstra(a,mode,mask);
            if(mode==CAR && a==0){
                if(mask==0) check(oracle[2]==2960,"Expected fastest toll road");
                if(mask==1) check(oracle[2]==2000,"Expected shortest dirt road");
                if(mask==7) check(oracle[2]==3800,"Expected paved detour");
                if(mask&ROUTE_NO_TOLL) check(oracle[10]==inf,"Expected blocked toll gate");
            }
            if(mode==CAR && a==2 && mask==ROUTE_NO_TOLL)
                check(oracle[0]==2960,"Toll should apply only in the other direction");
            if(a==10) check(oracle[2]==inf,"Bridge allows no return trip");
            if(!dense && mode==BIKE && a==14 && mask==7)
                check(oracle[77]==8282,"Lost shortest path across the 56 -> 67 arc");
            int start=region_nearest(&db,points[a],mode,0,0);
            check(start>=0,"Failed to snap source");
            for(U b=0;b<points.size();b++){
                if(a==b || (a<grid)!=(b<grid)) continue;
                if(b==7 && mode==CAR) continue;
                if(b>=grid){
                    if(!dense && (b-grid)%7) continue;
                    if(dense && (b-grid)!=351-(a-grid) && b-grid!=99) continue;
                }
                // At a split turn vertex, a single goal snap may represent
                // only one arrival state. We test traversals through it.
                if(mode==BIKE && b==5) continue;
                int goal=region_nearest(&db,points[b],mode,1,0);
                check(goal>=0,"Failed to snap destination");
                Route route={};
                int status=region_find_path(&db,start,goal,mode,nullptr,nullptr,0,&route);
                try {
                    if(oracle[b]==inf){
                        check(status==0,"Disconnected destination became reachable");
                        ++missing;
                    } else {
                        check(status==1,"Expected a connected route");
                        check(oracle[b]==route.cost,"Suboptimal cost");
                        geometry(route,a,b,mode,mask);
                        ++n;
                    }
                } catch(...) {
                    fprintf(stderr,"mode=%u flags=%u from=%u to=%u expected=%u actual=%u status=%d\n",
                        mode,mask,a,b,oracle[b],route.cost,status);
                    dijkstra(a,mode,mask,b);
                    fprintf(stderr,"CH route:");
                    for(U k=0;k<route.count;k++)
                        for(U v=0;v<points.size();v++)
                            if(same(points[v],route.points[k])) fprintf(stderr,"%s%u",k?" -> ":" ",v);
                    fprintf(stderr,"\n");
                    throw;
                }
                route_free(&route);
            }
        }
        check(n && missing,"Missing coverage");
        ok+=n; none+=missing;
        printf("mode=%u mask=%u connected=%u disconnected=%u\n",mode,mask,n,missing);
    }
    region_close_roads(&db);
    printf("MCZ2 + OPT1: %u Dijkstra comparisons passed (%u paths, %u disconnected).\n",ok+none,ok,none);
}

int main(int argc,char** argv) try {
    setvbuf(stdout,nullptr,_IONBF,0);
    if(argc>1 && !strcmp(argv[argc-1],"--dense")) { dense=true; --argc; }
    fixture();
    if(argc==2 && !strcmp(argv[1],"--generate")) generate();
    else if(argc==1) compare();
    else throw runtime_error("Usage: compare [--generate] [--dense]");
    return 0;
} catch(const exception& e) {
    fprintf(stderr,"%s\n",e.what());
    return 1;
}
