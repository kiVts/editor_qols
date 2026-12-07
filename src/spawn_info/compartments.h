#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace spawn_info::hull {
using Vec = std::array<int, 3>;
using Mat = std::array<int, 9>;
inline constexpr Vec axes[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
inline Vec operator+(Vec a, Vec b) { for (int i=0;i<3;++i) a[i]+=b[i]; return a; }
inline Vec scaled(Vec a,int n) { for(int& x:a) x*=n; return a; }
inline int dot(Vec a,Vec b) { int n=0; for(int i=0;i<3;++i) n+=a[i]*b[i]; return n; }
inline Vec transform(const Mat& m, Vec v) {
    Vec out{};
    for (int a=0;a<3;++a) out[a]=v[0]*m[a]+v[1]*m[a+3]+v[2]*m[a+6];
    return out;
}
inline Mat multiply(const Mat& a, const Mat& b) {
    Mat out{};
    for (int c=0;c<3;++c) for (int r=0;r<3;++r)
        for (int k=0;k<3;++k) out[r+3*c]+=a[r+3*k]*b[k+3*c];
    return out;
}
inline bool valid_rotation(const Mat& r) {
    for (int x:r) if (x < -1 || x > 1) return false;
    for (int a=0;a<3;++a) {
        int row=0,col=0;
        for (int b=0;b<3;++b) { row+=std::abs(r[a+3*b]); col+=std::abs(r[3*a+b]); }
        if (row!=1 || col!=1) return false;
    }
    return true;
}
struct VecHash {
    size_t operator()(const Vec& v) const {
        uint64_t h=1469598103934665603ull;
        for (int a:v) { h^=static_cast<uint32_t>(a); h*=1099511628211ull; }
        return static_cast<size_t>(h);
    }
};
using Masks = std::unordered_map<Vec,uint64_t,VecHash>;
using Cells = std::unordered_map<Vec,float,VecHash>;
struct Edge { int id; Vec a,b; };
struct Candidate { Vec offset; int edge,code; };
struct Geometry {
    std::array<Mat,58> matrices;
    std::array<std::vector<Edge>,58> faces;
    std::array<std::vector<Candidate>,264> adjacent;
};
struct Surface { Vec pos; int orientation; Mat rotation; int shape; };
struct Voxel { Vec pos; uint32_t pipes=0; };
struct Door {
    int kind=-1;
    uint32_t flags=0;
    Vec normal{},side{},up{},base{};
    int width=0,height=0;
};
struct PartGeometry { std::vector<Surface> surfaces; std::vector<Voxel> voxels; Door door; };
struct Part { Vec pos; Mat rotation; const PartGeometry* geometry; };
inline constexpr int mirror[] = {
    1,0,3,2,5,4,7,6,9,8,23,22,25,24,27,26,17,16,19,18,21,20,11,10,13,12,15,14,29,28,
    36,37,38,39,40,41,30,31,32,33,34,35,50,51,52,53,54,55,56,57,42,43,44,45,46,47,48,49};
inline constexpr Vec normals[] = {
    {0,1,-1},{-1,1,0},{0,1,1},{1,1,0},{1,0,-1},{-1,0,-1},
    {0,-1,1},{1,-1,0},{0,-1,-1},{-1,-1,0},{-1,0,1},{1,0,1},
    {1,1,-1},{-1,1,-1},{-1,1,1},{1,1,1},{-1,-1,1},{1,-1,1},{1,-1,-1},{-1,-1,-1},
    {-1,-1,1},{1,-1,1},{1,-1,-1},{-1,-1,-1},{1,1,-1},{-1,1,-1},{-1,1,1},{1,1,1}};
inline uint64_t normalise(uint64_t mask) {
    for (int d=0;d<6;++d) {
        const uint64_t q=(1ull<<(6+d))|(1ull<<(12+d))|(1ull<<(18+d))|(1ull<<(24+d));
        if ((mask&(1ull<<d)) && (mask&q)) mask=(mask&~(1ull<<d))|q;
    }
    return mask;
}
inline void put(Masks& m, Vec v, int c) { m[v]=normalise(m[v]|(1ull<<c)); }
inline std::vector<int> codes(const Geometry& g, const Surface& s, const Mat& rotation) {
    Vec n{};
    if (s.shape==1 || s.shape==2 || s.shape==4 || s.shape==5) {
        n=transform(rotation,axes[s.orientation>=0 && s.orientation<6?s.orientation:0]);
    } else if (s.shape>=6 && s.shape<=8) {
        for (int a=0;a<3;++a) n[a]=s.rotation[a+3]+s.rotation[a+6]-(s.shape==6?0:s.rotation[a]);
        n=transform(rotation,n);
    } else return {};
    if (s.shape==1 || s.shape==4 || s.shape==5) {
        for (int d=0;d<6;++d) if (n==axes[d]) return {d};
    } else if (s.shape==2) {
        for (int d=0;d<6;++d) if (n==axes[d]) {
            const Mat r=multiply(rotation,s.rotation);
            const Mat& m=g.matrices[d];
            const int a=-m[6],b=-m[7],c=-m[8],t=r[8]*c+r[6]*a+b*r[7];
            if (t==-1) return {6+d,12+d};
            if (t==1) return {18+d,24+d};
            if (b*r[1]+r[0]*a+r[2]*c==1) return {12+d,18+d};
            return {24+d,6+d};
        }
    } else {
        const int first=s.shape==6?30:s.shape==7?42:50,last=s.shape==6?42:s.shape==7?50:58;
        for (int c=first;c<last;++c) if (n==normals[c-30]) return {c};
    }
    return {};
}
inline Masks registration(const Geometry& g, const std::vector<Part>& parts) {
    Masks m;
    for (const Part& p:parts) {
        if (!p.geometry || !valid_rotation(p.rotation)) continue;
        for (const Surface& s:p.geometry->surfaces) {
            const Vec v=p.pos+transform(p.rotation,s.pos);
            for (int c:codes(g,s,p.rotation)) {
                put(m,v,c);
                put(m,c<30?v+axes[c%6]:v,mirror[c]);
            }
        }
    }
    return m;
}
inline Masks pipe_registration(const std::vector<Part>& parts) {
    constexpr Vec directions[]={{-1,0,0},{0,-1,0},{0,0,-1},{1,0,0},{0,1,0},{0,0,1}};
    Masks pipes;
    for(const Part& p:parts) if(p.geometry && valid_rotation(p.rotation)) for(const Voxel& v:p.geometry->voxels) {
        if(!v.pipes) continue;
        const Vec pos=p.pos+transform(p.rotation,v.pos);
        for(int d=0;d<6;++d) if(v.pipes&(1u<<d)) {
            const Vec dir=transform(p.rotation,directions[d]);
            for(int n=0;n<6;++n) if(dir==directions[n]) pipes[pos]|=1ull<<n;
        }
    }
    return pipes;
}
struct Panel { Vec pos,normal,side,up; int width,height; bool check_obstruction=false; };
inline std::vector<Panel> door_panels(const std::vector<Part>& parts) {
    std::unordered_map<Vec,size_t,VecHash> occupied;
    std::vector<size_t> pending;
    std::vector<Panel> panels;
    for(size_t i=0;i<parts.size();++i) {
        const Part& p=parts[i];
        if(!p.geometry || !valid_rotation(p.rotation)) continue;
        for(const Voxel& v:p.geometry->voxels) occupied[p.pos+transform(p.rotation,v.pos)]=i;
        if(p.geometry->door.kind==1) pending.push_back(i);
    }
    struct Frame { Vec a,b,da,db,normal; };
    auto frame=[](const Part& p) {
        const auto& d=p.geometry->door;
        const Vec x=scaled(transform(p.rotation,{1,0,0}),d.flags&1?1:-1);
        const Vec y=scaled(transform(p.rotation,{0,1,0}),d.flags&2?-1:1);
        const Vec z=scaled(transform(p.rotation,{0,0,1}),d.flags&4?-1:1);
        switch(d.kind) {
        case 1: return Frame{p.pos+x,p.pos+y,x,y,z};
        case 4: return Frame{p.pos,p.pos+x,scaled(x,-1),x,z};
        case 5: return Frame{p.pos+y+scaled(z,-1),p.pos+y+z,scaled(z,-1),z,scaled(x,-1)};
        default: return Frame{p.pos,p.pos,x,scaled(x,-1),z};
        }
    };
    while(!pending.empty()) {
        const size_t first=pending.front(); pending.erase(pending.begin());
        Frame f=frame(parts[first]);
        const Vec origin_side=f.da,origin_up=f.db,normal=f.normal;
        Vec lo=parts[first].pos,hi=lo;
        auto bounds=[&](Vec v) { for(int a=0;a<3;++a) { lo[a]=std::min(lo[a],v[a]); hi[a]=std::max(hi[a],v[a]); } };
        bounds(f.a); bounds(f.b);
        for(size_t step=0;step<parts.size()*4+1;++step) {
            const Vec target=f.a+f.da;
            if(target==f.b) {
                Vec span{}; for(int a=0;a<3;++a) span[a]=hi[a]-lo[a];
                Vec side=origin_side,up=origin_up;
                int width=dot(side,span),height=dot(up,span);
                if(width<0) { width=-width; side=scaled(side,-1); }
                if(height<0) { height=-height; up=scaled(up,-1); }
                panels.push_back({lo+side+up,normal,side,up,width-2,height-2,true});
                break;
            }
            const auto it=occupied.find(target);
            if(it==occupied.end()) break;
            const Part& p=parts[it->second];
            const int kind=p.geometry->door.kind;
            if(kind!=0 && kind!=1 && kind!=4 && kind!=5) break;
            Frame n=frame(p);
            if(target==n.b && f.da==scaled(n.db,-1)) { std::swap(n.a,n.b); std::swap(n.da,n.db); }
            if(target!=n.a || f.da!=scaled(n.da,-1) || normal!=n.normal) break;
            bounds(n.a); bounds(n.b);
            f.a=n.b; f.da=n.db;
            if(kind==1) pending.erase(std::remove(pending.begin(),pending.end(),it->second),pending.end());
        }
    }
    for(const Part& p:parts) if(p.geometry && p.geometry->door.kind==-2 && valid_rotation(p.rotation)) {
        const Door& d=p.geometry->door;
        auto tr=[&](Vec v) { for(int a=0;a<3;++a) if(d.flags&(1u<<a)) v[a]=-v[a]; return transform(p.rotation,v); };
        panels.push_back({p.pos+tr(d.base),tr(d.normal),tr(d.side),tr(d.up),d.width,d.height,false});
    }
    return panels;
}
inline void register_panels(const Geometry& g,Masks& masks,const std::vector<Panel>& panels) {
    for(const Panel& p:panels) {
        if(p.width<0 || p.height<0) continue;
        if(p.width>512 || p.height>512) throw std::runtime_error("invalid door extent");
        int direction=-1;
        for(int d=0;d<6;++d) if(p.normal==axes[d]) direction=d;
        if(direction<0) throw std::runtime_error("invalid door normal");
        bool obstructed=false;
        if(p.check_obstruction) {
            const Vec end=p.pos+p.normal+scaled(p.side,p.width)+scaled(p.up,p.height);
            Vec lo{},hi{};
            for(int a=0;a<3;++a) { lo[a]=2*std::min(p.pos[a],end[a]); hi[a]=2*std::max(p.pos[a],end[a]); }
            auto interior=[&](Vec v) { for(int a=0;a<3;++a) if(v[a]<=lo[a] || v[a]>=hi[a]) return false; return true; };
            for(int x=0;x<=p.width && !obstructed;++x) for(int y=0;y<=p.height && !obstructed;++y) {
                Vec v=p.pos+scaled(p.side,x)+scaled(p.up,y);
                for(Vec cell:{v,v+p.normal}) {
                    const auto it=masks.find(cell);
                    if(it==masks.end()) continue;
                    for(int c=0;c<58 && !obstructed;++c) if(it->second&(1ull<<c)) for(const Edge& e:g.faces[c]) {
                        if(interior(scaled(cell,2)+e.a) || interior(scaled(cell,2)+e.b)) { obstructed=true; break; }
                    }
                }
            }
        }
        if(obstructed) continue;
        for(int x=0;x<=p.width;++x) for(int y=0;y<=p.height;++y) {
            const Vec v=p.pos+scaled(p.side,x)+scaled(p.up,y);
            put(masks,v,direction); put(masks,v+p.normal,direction^1);
        }
    }
}
struct Compartment {
    Masks own;
    Cells cells;
    float capacity=0;
    bool complete=true;
    bool enclosed=false;
};
inline void scan(Compartment& c, size_t limit=8000000) {
    if (c.own.empty()) { c.complete=false; return; }
    Vec lo=c.own.begin()->first,hi=lo;
    for (const auto& [v,m]:c.own) for (int a=0;a<3;++a) { lo[a]=std::min(lo[a],v[a]); hi[a]=std::max(hi[a],v[a]); }
    uint64_t work=1;
    for (int a=0;a<3;++a) {
        const int64_t span=int64_t(hi[a])-lo[a]+5;
        if (span<=0 || uint64_t(span)>limit || work>limit/uint64_t(span)) { c.complete=false; return; }
        work*=uint64_t(span);
    }
    constexpr auto bits=[](std::initializer_list<int> bs) { uint64_t v=0; for(int b:bs) v|=1ull<<b; return v; };
    constexpr uint64_t A=bits({4,10,16,22,28}),B=bits({30,34,35,38,42,43,48,49,52,53,54,55});
    constexpr uint64_t C=bits({32,36,40,41,44,45,46,47,50,51,56,57}),D=bits({5,11,17,23,29});
    auto at=[&](int x,int y,int z) { auto it=c.own.find({x,y,z}); return it==c.own.end()?0ull:it->second; };
    for (int x=lo[0];x<=hi[0];++x) for (int y=lo[1];y<=hi[1];++y) {
        bool inside=false;
        for (int z=lo[2]-2;z<=hi[2]+1;++z) {
            const uint64_t bc=at(x,y,z);
            if (at(x,y,z-1)&A) inside=true;
            float f=inside?0.5f:0.0f;
            const bool second=(inside && !(bc&B)) || (bc&C);
            if (second) f+=0.5f;
            inside=second && !(at(x,y,z+1)&D);
            if (f>0) { c.capacity+=f*1.5625f; c.cells[{x,y,z}]=f; }
        }
    }
}
inline Compartment compartment(const Geometry& g, const Masks& masks, Vec pos, int code,
                               const Masks& pipes={},size_t limit=1000000) {
    Compartment c;
    Masks seen;
    struct Face { Vec pos; int code; };
    std::vector<Face> todo;
    auto push=[&](Vec v,int n) {
        if (seen[v]&(1ull<<n)) return;
        seen[v]|=1ull<<n;
        todo.push_back({v,n});
    };
    push(pos,code);
    size_t work=0;
    while (!todo.empty()) {
        const Face f=todo.back(); todo.pop_back();
        if (++work>limit) { c.complete=false; return c; }
        put(c.own,f.pos,f.code);
        if(f.code<30 && !pipes.empty()) {
            constexpr Vec pipe_dirs[]={{-1,0,0},{0,-1,0},{0,0,-1},{1,0,0},{0,1,0},{0,0,1}};
            struct PipeStep { Vec pos,travel; bool first; };
            std::vector<PipeStep> queue={{f.pos+axes[f.code%6],axes[f.code%6],true}};
            Masks visited;
            for(size_t index=0;index<queue.size();++index) {
                if(++work>limit) { c.complete=false; return c; }
                const PipeStep s=queue[index];
                int entry=0;
                for(int d=0;d<6;++d) if(s.travel==scaled(pipe_dirs[d],-1)) entry=d;
                if(!s.first) {
                    int side=0;
                    for(int d=0;d<6;++d) if(axes[d]==scaled(s.travel,-1)) side=d;
                    const auto at=masks.find(s.pos);
                    bool found=false;
                    if(at!=masks.end()) for(int n=side;n<30;n+=6) if(at->second&(1ull<<n)) { push(s.pos,n); found=true; break; }
                    if(found) continue;
                }
                if(visited[s.pos]&(1ull<<entry)) continue;
                visited[s.pos]|=1ull<<entry;
                const auto at=pipes.find(s.pos);
                if(at==pipes.end() || !(at->second&(1ull<<entry))) continue;
                for(int d=0;d<6;++d) if(d!=entry && (at->second&(1ull<<d)))
                    queue.push_back({s.pos+pipe_dirs[d],pipe_dirs[d],false});
            }
        }
        for (const Edge& e:g.faces[f.code]) {
            bool found=false;
            for (const Candidate& n:g.adjacent[e.id]) {
                const Vec v=f.pos+n.offset;
                const auto it=masks.find(v);
                if (it!=masks.end() && (it->second&(1ull<<n.code))) {
                    push(v,n.code); found=true; break;
                }
            }
            if (!found) c.complete=false;
        }
    }
    int64_t signed_volume=0;
    auto triple=[](Vec a,Vec b,Vec d) -> int64_t {
        return int64_t(a[0])*(int64_t(b[1])*d[2]-int64_t(b[2])*d[1])+
               int64_t(a[1])*(int64_t(b[2])*d[0]-int64_t(b[0])*d[2])+
               int64_t(a[2])*(int64_t(b[0])*d[1]-int64_t(b[1])*d[0]);
    };
    for(const auto& [v,m]:c.own) for(int n=0;n<58;++n) if(m&(1ull<<n)) {
        Vec relative{};
        for(int a=0;a<3;++a) {
            const int64_t delta=int64_t(v[a])-pos[a];
            if(std::abs(delta)>2048) { c.complete=false; return c; }
            relative[a]=int(delta*2);
        }
        const Vec origin=relative+g.faces[n].front().a;
        for(const Edge& e:g.faces[n]) signed_volume+=triple(origin,relative+e.a,relative+e.b);
    }
    c.enclosed=signed_volume>0;
    if(c.enclosed) scan(c);
    return c;
}
inline bool gas(int type) { return type==3 || type==4 || type==7 || type==10 || type==11 || type==12; }
struct Contents {
    float capacity=0;
    float stored_total=0;
    std::array<float,13> amount{};
    explicit Contents(float cap):capacity(cap) {}
    float total() const { return stored_total; }
    void spawn(int type,float fill) {
        if (type<0 || type>=13) return;
        const float added=std::min(capacity-stored_total,capacity*fill*0.99f);
        amount[type]+=added;
        stored_total+=added;
    }
    float liquid() const { float t=0; for(int i=0;i<13;++i) if(!gas(i)) t+=amount[i]; return t; }
    float excess_gas() const { float t=0; for(int i=0;i<13;++i) if(gas(i)) t+=amount[i]; return std::max(t-capacity/60.0f,0.0f); }
};
inline float prefab_amount(float capacity,int kind,int type,float fill) {
    if (type<0 || type>=13) return 0;
    float amount=capacity*fill*0.99f;
    if (gas(type)) return kind==20?amount:amount/60.0f;
    return amount+capacity/60.0f;
}
} // namespace spawn_info::hull
