// Spawn tooltip: "mass: <filled> (<empty> Empty)" and a Dimensions line, by two mid-hooks in the game's tooltip
// builder right after it formats the mass and the cost. Every game offset used here is spelled out in, or read out
// of, a byte window of native_patterns.h that must match exactly once; a missing window switches off only what needs it.
#include "spawn_info.h"
#include "native_patterns.h"
#include "spawn_math.h"
#include "compartments.h"
#include "qol_status.h"

#include "log.h"
#include "native_patch.h"
#include "resolve.h"
#include "sdk.h"
#include "settings_copy/native_patterns.h"
#include "xray/xray.h"

#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <string>
#include <memory>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace spawn_info {
namespace {
using Ptr = uintptr_t;
using hull::operator+;
struct NativeString { char* data; uint32_t length, capacity; };
using Reserve = void (*)(NativeString*, uint32_t);
using SettingsGetter = const uint8_t* (*)();

Reserve reserve = nullptr;
SettingsGetter settings_getter = nullptr; // null: fluid weight unavailable (empty mass only)
bool water_fields = false;                // fluid_type/fill/kind offsets confirmed
Ptr water_vtable = 0;
Ptr door_manual_vtable = 0, door_custom_vtable = 0;
std::unique_ptr<hull::Geometry> geometry;
bool tank_fields = false, door_fields=false;
std::atomic<bool> bad_layout_logged{false};

// Field offsets read out of the code windows (native_patterns.h) at install.
struct Fields {
    int32_t vehicle = 0;      // the editor's vehicle
    int32_t empty = 0;        // the vehicle's empty mass
    int32_t parts = 0;        // a body's parts ring
    int32_t body_mass = 0;    // a body's redistributed mass, its compensating gravity right after
    int32_t body_gravity = 0;
};
Fields fields;

template <class T> T rd(Ptr p, size_t off) { T v; std::memcpy(&v, reinterpret_cast<const void*>(p + off), sizeof v); return v; }

// Native ring {T* data; u32 cap; u32 head; u32 count}.
template <class F> bool each(Ptr ring, F&& f) {
    const Ptr data = rd<Ptr>(ring, 0);
    const uint32_t cap = rd<uint32_t>(ring, 8), head = rd<uint32_t>(ring, 0xc), count = rd<uint32_t>(ring, 0x10);
    if (!count) return true;
    if (!data || !cap || count > cap || count > 1000000) return false;
    for (uint32_t i = 0; i < count; ++i) f(rd<Ptr>(data, ((uint64_t(head) + i) % cap) * 8));
    return true;
}

template<class F> void records(Ptr ring, size_t stride, F&& f) {
    const Ptr data=rd<Ptr>(ring,0);
    const uint32_t cap=rd<uint32_t>(ring,8),head=rd<uint32_t>(ring,12),count=rd<uint32_t>(ring,16);
    if (!count) return;
    if (!data || !cap || count>cap || count>100000) throw std::runtime_error("invalid geometry list");
    for (uint32_t i=0;i<count;++i) f(data+((uint64_t(head)+i)%cap)*stride);
}

bool load_geometry(Ptr getter) {
    auto g=std::make_unique<hull::Geometry>();
    const Ptr table=reinterpret_cast<Ptr(*)()>(getter)();
    if (!table) return false;
    for (int c=0;c<58;++c) {
        g->matrices[c]=rd<hull::Mat>(table,0x1320+c*0x24);
        if (!hull::valid_rotation(g->matrices[c])) return false;
        records(table+c*0x30+8,0x38,[&](Ptr e) {
            const int id=rd<int>(e,0);
            if (id<0 || id>=264 || rd<int>(e,4)!=c) throw std::runtime_error("invalid face edge");
            g->faces[c].push_back({id,rd<hull::Vec>(e,8),rd<hull::Vec>(e,0x14)});
        });
        if (g->faces[c].empty() || g->faces[c].size()>8) return false;
    }
    for (int e=0;e<264;++e) {
        records(rd<Ptr>(table,0xae0+e*8)+0x20,24,[&](Ptr n) {
            const int code=rd<int>(n,20),edge=rd<int>(n,16);
            if(code<0 || code>=58 || edge<0 || edge>=264) throw std::runtime_error("invalid face neighbour");
            g->adjacent[e].push_back({rd<hull::Vec>(n,4),edge,code});
        });
        if(g->adjacent[e].empty() || g->adjacent[e].size()>64) return false;
    }
    geometry=std::move(g);
    return true;
}

bool guarded_geometry(Ptr getter) {
    __try { return load_geometry(getter); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct PartGeometry {
    hull::PartGeometry data;
    bool supported=true;
};
// Geometry is never changed after it's read, so a background fluid job can share it.
using SharedGeometry = std::shared_ptr<const PartGeometry>;
std::unordered_map<Ptr,SharedGeometry> definitions;
PartGeometry read_geometry(Ptr surfaces,Ptr masks) {
    PartGeometry g;
    records(surfaces,8,[&](Ptr p) {
        const Ptr s=rd<Ptr>(p,0);
        g.data.surfaces.push_back({rd<hull::Vec>(s,0),rd<int>(s,12),rd<hull::Mat>(s,20),rd<int>(s,56)});
    });
    records(masks,0x3c,[&](Ptr p) { g.data.voxels.push_back({rd<hull::Vec>(p,0),rd<uint32_t>(p,56)}); });
    return g;
}

struct Water { hull::Vec pos,direction; int kind,type; float fill,capacity; };
struct BodyCache { double fluid=0; bool unknown=false; };
Ptr cached_vehicle=0;

// Change detection only (never stored), word at a time.
constexpr uint64_t kSeed=1469598103934665603ull;
inline uint64_t mix(uint64_t h,uint64_t w) { h^=w; h*=0x9E3779B97F4A7C15ull; return h^(h>>29); }
uint64_t fingerprint(uint64_t h,const void* data,size_t size) {
    const auto* bytes=static_cast<const uint8_t*>(data);
    for(;size>=8;size-=8,bytes+=8) { uint64_t w; std::memcpy(&w,bytes,8); h=mix(h,w); }
    if(size) { uint64_t w=0; std::memcpy(&w,bytes,size); h=mix(h,w|uint64_t(size)<<56); }
    return h;
}
template<class T> void hash_value(uint64_t& h,const T& value) { h=fingerprint(h,&value,sizeof value); }

// A part's own geometry (microcontrollers), cached by part until its native lists change.
struct Special {
    uint64_t content=0, seen=0;
    bool valid=false, box=false;
    SharedGeometry geometry;
    int lo[3]{}, hi[3]{};
};
std::unordered_map<Ptr,Special> specials;
uint64_t generation=0;

// Exactly the fields read_geometry() takes from the two native lists.
uint64_t special_content(Ptr special) {
    uint64_t h=kSeed;
    const Ptr surfaces=special+0x300, masks=special+0x318;
    h=mix(h,rd<uint32_t>(surfaces,16));
    records(surfaces,8,[&](Ptr p) {
        const Ptr s=rd<Ptr>(p,0);
        h=fingerprint(h,reinterpret_cast<const void*>(s),16);
        h=fingerprint(h,reinterpret_cast<const void*>(s+20),40);
    });
    h=mix(h,rd<uint32_t>(masks,16));
    records(masks,0x3c,[&](Ptr p) { h=fingerprint(h,reinterpret_cast<const void*>(p),12); h=mix(h,rd<uint32_t>(p,56)); });
    return h;
}

// Everything the summary reads from one part, and a fingerprint of it.
struct PartInfo {
    Ptr vt=0, def=0, special=0;
    int pos[3]{}, rot[9]{};
    uint64_t key=0, content=0;
    bool dynamic_door=false, door_candidate=false, water=false;
};
bool read_part(Ptr part,PartInfo& p) {
    p.vt=rd<Ptr>(part,0);
    std::memcpy(p.pos, reinterpret_cast<const void*>(part + 0x18), sizeof p.pos);
    std::memcpy(p.rot, reinterpret_cast<const void*>(part + 0x30), sizeof p.rot);
    p.def=rd<Ptr>(part,0x58);
    uint64_t h=mix(mix(mix(kSeed,part),p.vt),p.def);
    h=fingerprint(h,p.pos,sizeof p.pos); h=fingerprint(h,p.rot,sizeof p.rot);
    if(!p.def) { p.key=h; return false; }
    if(geometry) {
        p.special=reinterpret_cast<Ptr(*)(Ptr)>(rd<Ptr>(p.vt,0x120))(part);
        if(p.special) { p.content=special_content(p.special); h=mix(h,p.content); }
        p.door_candidate=door_fields && rd<int>(p.def,0xe08)==5 && (rd<uint8_t>(p.def,0x2b8)&0x40);
        p.dynamic_door=p.door_candidate && reinterpret_cast<Ptr(*)(Ptr)>(rd<Ptr>(p.vt,0x60))(part)!=0;
        h=mix(h,p.special?1:0); h=mix(h,p.dynamic_door);
    }
    p.water=water_fields && water_vtable && p.vt==water_vtable;
    if(p.water) {
        h=mix(h,uint32_t(rd<int>(p.def,0xecc))); h=mix(h,uint32_t(rd<int>(part,0x588)));
        h=mix(h,rd<uint32_t>(part,0x590)); h=mix(h,tank_fields?rd<uint32_t>(part,0x5a0):0);
    }
    p.key=h;
    return true;
}

// One body's share of the summary, reused while its parts read the same.
struct BodyState {
    bool valid=false, weighed=false, pending=false;
    uint64_t context=0, weigh_hash=0, pending_hash=0, seen=0;
    std::vector<SharedGeometry> own;  // per-part geometry (microcontrollers, doors) the parts point into
    std::vector<Ptr> parts;       // native part list at the last rebuild
    std::vector<uint64_t> keys;   // read_part() fingerprint per entry
    std::vector<uint32_t> watch;
    uint32_t cursor=0;
    Bounds bounds;
    bool layout_ok=true, has_water=false;
    BodyCache weight;
    size_t drag_missed=0, drag_faces=0; // compartments.h drag_glitch: faces the walk leaves out, the body's outer faces
    std::vector<Ptr> drag_parts;  // the parts that cause it (only compared with live ones, never read)
    uint64_t drag_hash=0;         // what they are for; the last ones stay while the next check runs
};
std::unordered_map<Ptr,BodyState> bodies;
std::vector<hull::Part> scratch_parts;
std::vector<Ptr> scratch_refs; // the native part of each of them
std::vector<Water> scratch_water;
bool async_weigh = false; // the hooks check and weigh hulls in the background; the probe does it inline

// unsealed: the body has the drag glitch, so the game finds none of its sealed spaces and spawners in them stay empty.
BodyCache weigh_body(const std::vector<hull::Part>& parts,const std::vector<Water>& water,
                    bool supported,bool doors,double per_unit,double gas_unit,bool unsealed) {
    BodyCache result;
    std::vector<hull::Compartment> compartments;
    std::vector<hull::Contents> contents;
    std::unordered_map<hull::Vec,size_t,hull::VecHash> cell_compartment;
    hull::Masks masks;
    hull::Masks pipes;
    bool registered=false;
    // Fuel is loaded before the remaining fluid types.
    for(int pass=0;pass<2;++pass) for(const Water& w:water) {
        if (((w.type==1 || w.type==2)?0:1)!=pass) continue;
        if(w.kind==8 || w.kind==20) {
            if(!tank_fields) { result.unknown=true; continue; }
            result.fluid+=hull::prefab_amount(w.capacity,w.kind,w.type,w.fill);
        } else if(w.kind==7 && w.type<13 && w.fill>0) {
            if(unsealed) continue;
            if(!supported || doors || !geometry) { result.unknown=true; continue; }
            if(!registered) {
                masks=hull::registration(*geometry,parts);
                hull::register_panels(*geometry,masks,hull::door_panels(parts));
                pipes=hull::pipe_registration(parts);
                registered=true;
            }
            const hull::Vec sample=w.pos+w.direction;
            auto hit=cell_compartment.find(sample);
            size_t ci=0;
            if(hit!=cell_compartment.end()) ci=hit->second;
            else {
                int code=0;
                for(int d=0;d<6;++d) if(hull::axes[d]==w.direction) code=d;
                const auto face=masks.find(w.pos);
                if(face!=masks.end() && !(face->second&(1ull<<code))) continue;
                auto c=hull::compartment(*geometry,masks,w.pos,code,pipes);
                if(!c.complete) { result.unknown=true; continue; }
                if(c.cells.find(sample)==c.cells.end()) continue;
                ci=compartments.size();
                for(const auto& [v,f]:c.cells) cell_compartment.emplace(v,ci);
                contents.emplace_back(c.capacity);
                compartments.push_back(std::move(c));
            }
            contents[ci].spawn(w.type,w.fill);
        }
    }
    for(const hull::Contents& c:contents) {
        result.fluid+=c.liquid()*per_unit+c.excess_gas()*gas_unit;
    }
    return result;
}

// The drag glitch check (the game's face pass over the body's parts): the faces left out (0: no glitch) and the outer
// faces. Tens of ms on a big body.
struct DragCheck { size_t missed=0, faces=0; std::vector<uint32_t> parts; };
DragCheck check_drag(const std::vector<hull::Part>& parts) {
    DragCheck r;
    try {
        hull::DragFaces faces;
        const hull::Drag d=hull::drag_glitch(*geometry,parts,4000000,&faces);
        if(d!=hull::Drag::unknown) {
            r.faces=faces.biggest;
            if(d==hull::Drag::glitch) { r.missed=faces.biggest?faces.biggest:1; r.parts=std::move(faces.parts); }
        }
    }
    catch(const std::exception&) { r=DragCheck{}; }
    return r;
}

std::vector<Ptr> refs_of(const DragCheck& d,const std::vector<Ptr>& refs) {
    std::vector<Ptr> out;
    for(const uint32_t i:d.parts) if(i<refs.size()) out.push_back(refs[i]);
    return out;
}

// The drag check and the compartment fill for fluid spawners run on one background thread, on copies: the parts, the water list and
// shared, never-changed geometry. It reads no game memory. The newest job per body replaces an older queued one.
struct WeighJob {
    Ptr body=0;
    uint64_t hash=0;
    std::vector<hull::Part> parts;
    std::vector<Ptr> refs; // the native parts, only handed back
    std::vector<Water> water;
    std::vector<SharedGeometry> keep; // keeps every geometry the parts point into alive
    bool supported=true, doors=false;
    bool check=false, fill=false; // what there is to do: the drag check, the compartment fill
    double per_unit=0, gas_unit=0;
};
struct WeighResult { uint64_t hash=0; bool fill=false; DragCheck drag; std::vector<Ptr> drag_parts; BodyCache weight; };
struct Weigher {
    std::mutex mx;
    std::condition_variable wake;
    std::unordered_map<Ptr,WeighJob> queued;
    std::unordered_map<Ptr,WeighResult> done;
    bool started=false;
};
// Never destroyed: the detached worker may still be waiting on it while the process exits.
Weigher& weigher() { static auto* w=new Weigher; return *w; }

bool weigh_job(const WeighJob& job,WeighResult* out) {
    try {
        if(job.check) { out->drag=check_drag(job.parts); out->drag_parts=refs_of(out->drag,job.refs); }
        if(job.fill)
            out->weight=weigh_body(job.parts,job.water,job.supported,job.doors,job.per_unit,job.gas_unit,out->drag.missed>0);
        return true;
    }
    catch(...) { return false; }
}
bool guarded_weigh(const WeighJob* job,WeighResult* out) {
    __try { return weigh_job(*job,out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void weigh_worker() {
    Weigher& w=weigher();
    for(;;) {
        WeighJob job;
        {
            std::unique_lock lock(w.mx);
            w.wake.wait(lock,[&] { return !w.queued.empty(); });
            auto it=w.queued.begin();
            job=std::move(it->second);
            w.queued.erase(it);
        }
        WeighResult result;
        result.hash=job.hash; result.fill=job.fill;
        if(!guarded_weigh(&job,&result)) { result.weight=BodyCache{}; result.weight.unknown=true; }
        std::lock_guard lock(w.mx);
        w.done[job.body]=result;
    }
}
void submit(WeighJob&& job) {
    Weigher& w=weigher();
    std::lock_guard lock(w.mx);
    w.done.erase(job.body);
    w.queued[job.body]=std::move(job);
    if(!w.started) { w.started=true; std::thread(weigh_worker).detach(); }
    w.wake.notify_one();
}
bool take(Ptr body,uint64_t hash,WeighResult& out) {
    Weigher& w=weigher();
    std::lock_guard lock(w.mx);
    auto it=w.done.find(body);
    if(it==w.done.end() || it->second.hash!=hash) return false;
    out=it->second;
    w.done.erase(it);
    return true;
}
void forget_jobs() {
    Weigher& w=weigher();
    std::lock_guard lock(w.mx);
    w.queued.clear(); w.done.clear();
}

struct Summary {
    double empty = 0, fluid = 0;
    bool fluid_known = false, uncounted_spawners = false, layout_ok = true;
    bool fluid_pending = false; // a spawner compartment is still being filled in the background
    size_t drag_missed = 0, drag_faces = 0; // faces the hull passes leave out, outer faces of all bodies
    std::vector<Ptr> drag_parts;            // the parts that cause it
    bool drag_glitch() const { return hull::drag_matters(drag_missed, drag_faces); }
    Bounds bounds;
};

WeightRule read_rule() {
    WeightRule r;
    const uint8_t* g = settings_getter();
    auto f = [&](size_t off) { float v; std::memcpy(&v, g + off, 4); return v; };
    r.water_density = f(0xc8); r.divisor_base = f(0xa4); r.divisor_range = f(0xa8);
    r.heavy_from = f(0xac); r.heavy_span = f(0xb0); r.heavy_exponent = f(0xb4); r.liquid_factor = f(0xcc);
    r.gas_factor = f(0xd0);
    return r;
}

bool current(Ptr body,BodyState& b,uint64_t context) {
    if(!b.valid || b.context!=context) return false;
    const Ptr ring=body+fields.parts;
    const Ptr data=rd<Ptr>(ring,0);
    const uint32_t cap=rd<uint32_t>(ring,8),head=rd<uint32_t>(ring,0xc),count=rd<uint32_t>(ring,0x10);
    if(count!=b.parts.size()) return false;
    if(!count) return true;
    if(!data || !cap || count>cap) return false;
    for(uint32_t i=0,slot=head%cap;i<count;++i) {
        if(rd<Ptr>(data,uint64_t(slot)*8)!=b.parts[i]) return false;
        if(++slot==cap) slot=0;
    }
    auto same=[&](uint32_t i) {
        const Ptr part=b.parts[i];
        if(!part) return true;
        PartInfo p;
        read_part(part,p);
        if(p.special) if(auto it=specials.find(part); it!=specials.end()) it->second.seen=generation;
        return p.key==b.keys[i];
    };
    for(uint32_t i:b.watch) if(!same(i)) return false;
    const uint32_t slice=std::min(count,std::max<uint32_t>(256,count/8+1));
    for(uint32_t n=0;n<slice;++n) {
        if(b.cursor>=count) b.cursor=0;
        if(!same(b.cursor++)) return false;
    }
    return true;
}

// Reads every part of the body again: bounds, hull geometry and fluid weight.
void rebuild(Ptr body,BodyState& b,uint64_t context,double per_unit,double gas_unit) {
    b.valid=false;
    b.parts.clear(); b.keys.clear(); b.watch.clear(); b.own.clear(); b.cursor=0;
    b.bounds=Bounds{}; b.layout_ok=true; b.has_water=false;
    scratch_parts.clear(); scratch_refs.clear(); scratch_water.clear();
    bool supported=true,doors=!door_manual_vtable || !door_custom_vtable;
    uint64_t hash=context;
    if (!each(body + fields.parts, [&](Ptr part) {
            const uint32_t index=static_cast<uint32_t>(b.parts.size());
            b.parts.push_back(part);
            b.keys.push_back(0);
            if (!part) return;
            PartInfo p;
            const bool readable=read_part(part,p);
            b.keys[index]=p.key;
            hash=mix(hash,p.key);
            if(!readable) { b.layout_ok=false; return; }
            if(p.water || p.special || p.door_candidate) b.watch.push_back(index);
            const Ptr def=p.def;
            int dmin[3], dmax[3];
            std::memcpy(dmin, reinterpret_cast<const void*>(def + 0xc0), sizeof dmin);
            std::memcpy(dmax, reinterpret_cast<const void*>(def + 0xcc), sizeof dmax);
            for (int a = 0; a < 3; ++a)
                if (dmin[a] > dmax[a] || dmin[a] < -64 || dmax[a] > 64) { b.layout_ok = false; return; }
            if(!b.bounds.add_part(p.pos, p.rot, dmin, dmax)) { b.layout_ok=false; return; }
            hull::Mat rotation; std::memcpy(rotation.data(),p.rot,sizeof p.rot);
            const hull::Vec position{p.pos[0],p.pos[1],p.pos[2]};
            if(geometry) {
                SharedGeometry g;
                if(p.special) {
                    Special& sp=specials[part];
                    sp.seen=generation;
                    if(!sp.valid || sp.content!=p.content) {
                        sp.valid=false;
                        auto fresh=std::make_shared<PartGeometry>(read_geometry(p.special+0x300,p.special+0x318));
                        sp.box=!fresh->data.voxels.empty();
                        for(int a=0;a<3;++a) { sp.lo[a]=INT32_MAX; sp.hi[a]=INT32_MIN; }
                        for(const auto& voxel:fresh->data.voxels) for(int a=0;a<3;++a) {
                            sp.lo[a]=std::min(sp.lo[a],voxel.pos[a]); sp.hi[a]=std::max(sp.hi[a],voxel.pos[a]);
                        }
                        sp.geometry=std::move(fresh);
                        sp.content=p.content;
                        sp.valid=true;
                    }
                    g=sp.geometry;
                    b.own.push_back(g);
                    if(hull::valid_rotation(rotation)) {
                        // A signed permutation maps the voxels' box onto their transformed box exactly.
                        if(sp.box && !b.bounds.add_part(p.pos,p.rot,sp.lo,sp.hi)) b.layout_ok=false;
                    } else {
                        const int zero[3]{};
                        const int id[9]={1,0,0,0,1,0,0,0,1};
                        for(const auto& voxel:g->data.voxels) {
                            const auto v=hull::transform(rotation,voxel.pos)+position;
                            if(!b.bounds.add_part(v.data(),id,zero,zero)) b.layout_ok=false;
                        }
                    }
                } else {
                    auto it=definitions.find(def);
                    if(it==definitions.end())
                        it=definitions.emplace(def,std::make_shared<PartGeometry>(read_geometry(def+0x60,def+0xa8))).first;
                    g=it->second;
                }
                supported=supported && g->supported;
                const Ptr vt=p.vt;
                if(vt==door_manual_vtable || vt==door_custom_vtable || p.dynamic_door) {
                    if(!door_fields) doors=true;
                    else {
                        // A door gets its own copy: shared geometry is never changed.
                        auto door=std::make_shared<PartGeometry>(*g);
                        auto& d=door->data.door;
                        d.kind=vt==door_manual_vtable?-2:rd<int>(def,0xe08);
                        d.flags=rd<uint8_t>(def,0x40);
                        d.normal=rd<hull::Vec>(def,0xe0c); d.side=rd<hull::Vec>(def,0xe18);
                        d.up=rd<hull::Vec>(def,0xe24); d.base=rd<hull::Vec>(def,0xe38);
                        d.width=rd<int>(def,0xe30); d.height=rd<int>(def,0xe34);
                        g=door;
                        b.own.push_back(g);
                    }
                }
                scratch_parts.push_back({position,rotation,&g->data});
                scratch_refs.push_back(part);
            }
            if (p.water) {
                const int kind = rd<int>(def, 0xecc);
                const float fill = rd<float>(part, 0x590);
                const int type=rd<int>(part,0x588);
                if(!std::isfinite(fill) || fill<0 || fill>1 || type<0 || type>13) { b.layout_ok=false; return; }
                hull::Vec direction={p.rot[3],p.rot[4],p.rot[5]};
                if(rd<uint8_t>(def,0x40)&2) for(int& a:direction) a=-a;
                const float cap=tank_fields?rd<float>(part,0x5a0):0;
                if(!std::isfinite(cap) || cap<0 || cap>1.0e9f) { b.layout_ok=false; return; }
                if(kind!=7 || hull::valid_rotation(rotation))
                    scratch_water.push_back({position,direction,kind,type,fill,cap});
            }
        }))
        b.layout_ok = false;
    b.has_water=!scratch_water.empty();
    hash_value(hash,supported); hash_value(hash,doors);
    const bool known=b.weighed && b.weigh_hash==hash && b.drag_hash==hash;
    if(!known && !(b.pending && b.pending_hash==hash)) {
        b.pending=false;
        // Slow on a big body: the drag check and a spawner's compartment fill. Tanks and spawner-free bodies are weighed
        // right here.
        const bool check=geometry && supported && !doors;
        const bool fill=std::any_of(scratch_water.begin(),scratch_water.end(),
            [](const Water& w) { return w.kind==7 && w.type<13 && w.fill>0; });
        const bool later=async_weigh && (check || fill);
        if(!later || !check) {
            const DragCheck d=check?check_drag(scratch_parts):DragCheck{};
            b.drag_missed=d.missed; b.drag_faces=d.faces; b.drag_hash=hash; b.drag_parts=refs_of(d,scratch_refs);
        }
        b.weighed=!(later && fill);
        if(b.weighed) {
            b.weight=weigh_body(scratch_parts,scratch_water,supported,doors,per_unit,gas_unit,b.drag_missed>0);
            b.weigh_hash=hash;
        }
        if(later) {
            WeighJob job;
            job.body=body; job.hash=hash;
            job.parts=scratch_parts; job.refs=scratch_refs; job.water=scratch_water;
            job.keep=b.own;
            for(const auto& [def,g]:definitions) job.keep.push_back(g);
            job.supported=supported; job.doors=doors; job.check=check; job.fill=fill;
            job.per_unit=per_unit; job.gas_unit=gas_unit;
            submit(std::move(job));
            b.pending=true; b.pending_hash=hash;
        }
    }
    b.context=context;
    b.valid=true;
}

Summary summarize(Ptr editor) {
    Summary s;
    const Ptr vehicle = rd<Ptr>(editor, fields.vehicle);
    if (!vehicle) { s.layout_ok = false; return s; }
    s.empty = rd<float>(vehicle, fields.empty);
    if(vehicle!=cached_vehicle) {
        bodies.clear(); specials.clear(); definitions.clear(); cached_vehicle=vehicle;
        if(async_weigh) forget_jobs();
    }
    const bool weigh = settings_getter != nullptr;
    const WeightRule rule = weigh ? read_rule() : WeightRule{};
    for(float f:{rule.water_density,rule.liquid_factor,rule.gas_factor,rule.divisor_base,rule.divisor_range,
                 rule.heavy_from,rule.heavy_span,rule.heavy_exponent})
        if(!std::isfinite(f)) { s.layout_ok=false; return s; }
    s.uncounted_spawners=!water_fields || !water_vtable;
    ++generation;
    std::vector<const BodyState*> glitched; // per body, with what its walk misses (an unordered_map keeps its entries where they are)
    std::vector<size_t> missed;
    bool complete = each(vehicle, [&](Ptr body) {
        if (!body) return;
        const float body_gravity=weigh?rd<float>(body,fields.body_gravity):0;
        if(!std::isfinite(body_gravity) || body_gravity<0) { s.layout_ok=false; return; }
        const float body_mass=weigh?rd<float>(body,fields.body_mass):0;
        const double per_unit = weigh ? liquid_mass_per_unit(rule, body_mass,body_gravity) : 0;
        WeightRule gas_rule=rule; gas_rule.liquid_factor=rule.gas_factor;
        const double gas_unit=weigh?liquid_mass_per_unit(gas_rule,body_mass,body_gravity):0;
        uint64_t context=kSeed;
        hash_value(context,rule); hash_value(context,per_unit); hash_value(context,gas_unit); hash_value(context,weigh);
        BodyState& b=bodies[body];
        b.seen=generation;
        if(!current(body,b,context)) rebuild(body,b,context,per_unit,gas_unit);
        if(!b.layout_ok || !s.bounds.merge(b.bounds)) s.layout_ok=false;
        if(b.pending) {
            WeighResult r;
            if(take(body,b.pending_hash,r)) {
                b.drag_missed=r.drag.missed; b.drag_faces=r.drag.faces; b.drag_hash=b.pending_hash; b.drag_parts=r.drag_parts;
                if(r.fill) { b.weight=r.weight; b.weigh_hash=b.pending_hash; b.weighed=true; }
                b.pending=false;
            }
        }
        s.drag_missed += b.drag_missed; s.drag_faces += b.drag_faces;
        glitched.push_back(&b); missed.push_back(b.drag_missed);
        if(!b.weighed) { s.fluid_pending=true; return; }
        s.fluid+=b.weight.fluid;
        s.uncounted_spawners=s.uncounted_spawners || b.weight.unknown || (!weigh && b.has_water);
    });
    for(const size_t i:hull::drag_bodies(missed,s.drag_faces))
        s.drag_parts.insert(s.drag_parts.end(),glitched[i]->drag_parts.begin(),glitched[i]->drag_parts.end());
    if(!complete) s.layout_ok=false;
    else {
        std::erase_if(bodies,[](const auto& entry) { return entry.second.seen!=generation; });
        std::erase_if(specials,[](const auto& entry) { return entry.second.seen!=generation; });
    }
    s.fluid_known = s.fluid > 0;
    return s;
}

void set_text(NativeString* str, const std::string& text) {
    reserve(str, static_cast<uint32_t>(text.size() + 1));
    if (!str->data) return;
    std::memcpy(str->data, text.c_str(), text.size() + 1);
    str->length = static_cast<uint32_t>(text.size());
}

// Last summary, computed at the mass site and reused at the cost site of the same build call.
Summary last;
bool summarized = false;     // `last` holds a real summary (not just the start-up placeholder)
uint64_t last_attempt_ms = 0;

// No C++ objects needing unwinding in this frame, so SEH is allowed: a bad read turns into "show the game's text".
void summarize_into(Ptr editor, Summary* out) { *out = summarize(editor); }
bool safe_summarize(Ptr editor, Summary* out) {
    __try {
        summarize_into(editor, out);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool checked_summarize(Ptr editor,Summary* out) {
    try { return safe_summarize(editor,out); } catch (...) { return false; }
}

// The Spawn tooltip's body text label. The tool tooltip fades its own children (title, separator, body) by their
// alpha byte rather than hiding itself, so the body's alpha says whether the tooltip is on screen.
Ptr text_vtable = 0;
size_t alpha_offset = 0;
bool styles_hooked = false;  // the tooltip layout hook gives styles <1>..<3> the axis colours
Ptr spawn_label = 0;         // the latest Spawn tooltip body label, recorded when the game lays it out
std::string marker;          // the mass text written this frame: finds the Spawn tooltip among the tool tooltips

size_t find_alpha_offset() {
    if (!text_vtable) return 0;
    const auto* code = reinterpret_cast<const uint8_t*>(rd<Ptr>(text_vtable, 30 * 8));
    static constexpr uint8_t shape[] = {0x44, 0x38, 0x41, 0x00, 0x74, 0x04, 0x44, 0x88, 0x41, 0x00, 0xC3};
    for (size_t i = 0; i < sizeof shape; ++i) if (i != 3 && i != 9 && code[i] != shape[i]) return 0;
    return code[3] == code[9] && code[3] >= 0x20 ? code[3] : 0;
}

bool label_alpha(Ptr label, uint8_t* out) {
    __try {
        if (rd<Ptr>(label, 0) != text_vtable) return false;
        *out = rd<uint8_t>(label, alpha_offset);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Read the vehicle only while the tooltip shows (any alpha, so also while it fades). Without the alpha binding,
// every frame.
bool tooltip_shown() {
    if (!alpha_offset || !text_vtable) return true;
    uint8_t alpha = 0;
    return spawn_label && label_alpha(spawn_label, &alpha) && alpha > 0;
}

bool contains(const char* data, uint32_t length, const std::string& needle) {
    return !needle.empty() && length >= needle.size() &&
           std::string_view(data, length).find(needle) != std::string_view::npos;
}

// Tool tooltip layout, after the game set style <1>: on the Spawn tooltip's body, colour styles <1>..<3> by axis.
void style_hook(swml4::patch::Registers& r) {
    __try {
        const Ptr label = r.rbx;
        const auto* text = reinterpret_cast<const NativeString*>(r.r14 + patterns::kTooltipText);
        if (!text->data || text->length > 65536 || !contains(text->data, text->length, marker)) return;
        auto* styles = reinterpret_cast<uint8_t*>(label + patterns::kStyleRecords);
        for (int n = 0; n < 4; ++n) if (styles[patterns::kStyleStride * n + 4] > 1) return; // not the records we know
        for (int n = 1; n <= 3; ++n)
            std::memcpy(styles + patterns::kStyleStride * n, &kAxisColour[n - 1], sizeof(uint32_t));
        spawn_label = label;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool read_empty(Ptr editor, double* out) {
    __try {
        const Ptr vehicle = rd<Ptr>(editor, fields.vehicle);
        if (!vehicle) return false;
        *out = rd<float>(vehicle, fields.empty);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The game builds this text every editor frame, shown or not, and rebuilds the tooltip whenever the text changes,
// which restarts its fade-in. So changes are looked for every 250 ms while it's hidden too (the check is cheap; a
// spawner's compartment fill starts in the background right away): by the time the cursor reaches Spawn the text is
// usually final. While the tooltip shows (or without the alpha binding), every frame.
constexpr uint64_t kHiddenCheckMs = 250;
// While the mouse is on Spawn and the tooltip says the vehicle has the drag glitch: the parts that cause it flash red, the rest of it see-through (xray.h).
void flash_drag_parts() {
    static std::vector<Ptr> shown;
    const bool on = alpha_offset && tooltip_shown() && summarized && last.layout_ok && last.drag_glitch();
    const std::vector<Ptr> none;
    const std::vector<Ptr>& wanted = on ? last.drag_parts : none;
    if (wanted == shown) return;
    shown = wanted;
    xray::flash(shown);
}
void mass_hook(swml4::patch::Registers& r) {
    const uint64_t now = GetTickCount64();
    double empty = 0;
    const bool readable = read_empty(r.r13, &empty);
    const bool due = tooltip_shown() || now - last_attempt_ms >= kHiddenCheckMs;
    if (due) {
        last_attempt_ms = now;
        if (!checked_summarize(r.r13, &last)) { last = Summary{}; last.layout_ok = false; }
        summarized = true;
    }
    flash_drag_parts();
    std::string text;
    if (!summarized) {
        // Not looked at yet: say so. This text also lets the layout hook recognise the Spawn tooltip.
        if (!readable) return;
        text = pending_mass_text(empty);
    } else if (!last.layout_ok) {
        if (!bad_layout_logged.exchange(true)) swlog("spawn info: the editor vehicle didn't read as expected; showing the game's own numbers");
        marker.clear();
        return;
    } else if (last.fluid_pending) {
        text = pending_mass_text(last.empty);
    } else {
        text = mass_text(last.empty + last.fluid, last.empty, last.fluid_known, last.uncounted_spawners);
    }
    auto* str = reinterpret_cast<NativeString*>(r.rbp - 0x31);
    set_text(str, text);
    marker = text;
}

void cost_hook(swml4::patch::Registers& r) {
    if (!summarized || !last.layout_ok || last.bounds.empty()) return;
    auto* str = reinterpret_cast<NativeString*>(r.rbp - 0x11);
    if (!str->data) return;
    // A red line before the dimensions when a body has the drag glitch (style <1> is the red the layout hook sets).
    const std::string glitch = !last.drag_glitch() ? std::string()
        : styles_hooked ? std::string("\n<1>Drag glitch is present<0>") : std::string("\nDrag glitch is present");
    set_text(str, std::string(str->data, str->length) + glitch + dimensions_text(last.bounds, styles_hooked));
}

Ptr find(const char* name, const char* pattern) {
    const Ptr at = native_find_pattern(pattern);
    if (!at) swlog("spawn info: game code \"%s\" not found (game updated?)", name);
    return at;
}

// A field displacement read out of a window: a plausible struct offset or 0.
int32_t disp(Ptr window, int at) {
    const int32_t v = rd<int32_t>(window, at);
    return v > 0 && v < 0x10000 && v % 4 == 0 ? v : 0;
}

// The hull task's settings and formula windows, the newest form first (each name matches on its own builds only).
Ptr find_form(const char* name, const char* newest, const char* earlier) {
    if (const Ptr at = native_find_pattern(newest)) return at;
    return find(name, earlier);
}

// The body fields the fluid weight reads, from the mass redistribution window. Its vehicle mass must be the one the
// tooltip shows.
bool bind_body_fields() {
    const Ptr at = find("body_gravity", patterns::body_gravity);
    if (!at) return false;
    const int32_t mass = disp(at, patterns::body_mass_read), gravity = disp(at, patterns::body_gravity_write);
    if (!mass || mass != disp(at, patterns::body_mass_write) || mass != disp(at, patterns::body_mass_again) ||
        gravity != mass + 4 || disp(at, patterns::vehicle_mass_add) != fields.empty ||
        disp(at, patterns::vehicle_mass_store) != fields.empty) {
        swlog("spawn info: the body mass fields read differently than expected");
        return false;
    }
    fields.body_mass = mass;
    fields.body_gravity = gravity;
    return true;
}

void bind_fluid() {
    if (const Ptr st = find_form("settings", patterns::settings_1_15_28, patterns::settings);
        st && find_form("formula", patterns::formula_1_15_28, patterns::formula) && bind_body_fields()) {
        const int32_t rel=rd<int32_t>(st,1);
        settings_getter = reinterpret_cast<SettingsGetter>(st + 5 + rel);
    }
    water_fields = find("water_type", patterns::water_type) && find("water_fill", patterns::water_fill) &&
                   find("water_kind", patterns::water_kind);
    water_vtable = native_find_vtable("c_scene_vehicle_component_water");
    door_manual_vtable=native_find_vtable("c_scene_vehicle_component_door_manual");
    door_custom_vtable=native_find_vtable("c_scene_vehicle_component_door_custom");
    tank_fields=find("tank_capacity",patterns::tank_capacity)!=0;
    door_fields=find("door_kind",patterns::door_kind) && find("door_base",patterns::door_base) &&
        find("door_size",patterns::door_size) && find("door_dynamic",patterns::door_dynamic);
    if(const Ptr getter=find("geometry_getter",patterns::geometry_getter);
       getter && find("surface_source",patterns::surface_source) && find("mask_source",patterns::mask_source)) {
        try { if(!guarded_geometry(getter)) geometry.reset(); } catch (...) { geometry.reset(); }
    }
}

// The 5 bytes each mid-hook relocates (the last instructions of the windows above).
constexpr uint8_t kMassExpected[] = {0x90, 0x4C, 0x89, 0x75, 0xDF};
constexpr uint8_t kCostExpected[] = {0x90, 0x48, 0x89, 0x7D, 0x9F};

// The editor's vehicle, its empty mass and the bodies' parts ring, from the tooltip builder's own code: both of its
// windows must name the same vehicle field, and the parts ring must be one {data, cap, head, count} record.
bool bind_fields(Ptr mass_site, Ptr parts_loop) {
    fields.vehicle = disp(mass_site, patterns::mass_site_vehicle);
    fields.empty = disp(mass_site, patterns::mass_site_empty);
    fields.parts = disp(parts_loop, patterns::parts_loop_data);
    const bool ok = fields.vehicle && fields.empty && fields.parts &&
                    disp(parts_loop, patterns::parts_loop_vehicle) == fields.vehicle &&
                    disp(parts_loop, patterns::parts_loop_cap) == fields.parts + 8 &&
                    disp(parts_loop, patterns::parts_loop_head) == fields.parts + 0xc &&
                    disp(parts_loop, patterns::parts_loop_count) == fields.parts + 0x10;
    if (!ok) swlog("spawn info: the editor vehicle fields read differently than expected");
    return ok;
}
} // namespace

bool install() {
    for (auto& p : esc::patterns::all)
        if (!reserve && !std::strcmp(p.name, "string_reserve")) reserve = reinterpret_cast<Reserve>(native_find_pattern(p.bytes));
    const Ptr mass_site = find("mass_site", patterns::mass_site);
    const Ptr cost_site = find("cost_site", patterns::cost_site);
    const Ptr parts_loop = find("parts_loop", patterns::parts_loop);
    const bool walk = parts_loop && find("part_transform", patterns::part_transform);
    if (!reserve || !mass_site || !cost_site || !walk || !bind_fields(mass_site, parts_loop)) {
        qol::status(qol::spawn_info, "unavailable: the game's tooltip code differs from the supported version");
        return false;
    }
    bind_fluid();
    async_weigh = true;
    text_vtable = native_find_vtable("c_ui_element_text");
    alpha_offset = find_alpha_offset();
    static constexpr uint8_t kStyleExpected[] = {0x44, 0x88, 0xBB, 0xB9, 0x00, 0x00, 0x00};
    if (const Ptr styles = find("tooltip_styles", patterns::tooltip_styles); styles && text_vtable)
        styles_hooked = swml4::patch::mid_hook(reinterpret_cast<uint8_t*>(styles + patterns::tooltip_styles_hook_offset),
                                               kStyleExpected, sizeof kStyleExpected, &style_hook);
    if (!styles_hooked) alpha_offset = 0; // the Spawn label is found by the same hook

    const Ptr mass_at = mass_site + patterns::mass_hook_offset, cost_at = cost_site + patterns::cost_hook_offset;
    if (!swml4::patch::mid_hook(reinterpret_cast<uint8_t*>(mass_at), kMassExpected, sizeof kMassExpected, &mass_hook) ||
        !swml4::patch::mid_hook(reinterpret_cast<uint8_t*>(cost_at), kCostExpected, sizeof kCostExpected, &cost_hook)) {
        qol::status(qol::spawn_info, "unavailable: could not patch the spawn tooltip");
        return false;
    }
    swlog("spawn info: on (fluid weight rule %s, water parts %s, hull geometry %s, prefab tanks %s, doors %s, "
          "coloured dimensions %s, read %s)",
          settings_getter ? "found" : "MISSING", water_fields && water_vtable ? "found" : "MISSING",
          geometry?"found":"MISSING",tank_fields?"found":"MISSING",door_fields?"found":"MISSING",
          styles_hooked ? "on" : "MISSING", alpha_offset ? "only while the tooltip shows" : "every frame");
    qol::status(qol::spawn_info, "on");
    return true;
}
} // namespace spawn_info
