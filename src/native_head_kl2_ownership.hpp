#pragma once
#include "native_geometry_links_kl2.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

// KL2 owns attachments through RAW geometry pointers, not KL1 geometry ZREFs.
// RVA1670D0 appends 0x44-byte records at component+18 (count+14, limit12).
// RVA3E06C0 passes actor+88 to that append; RVA5F720 searches the same records.
namespace NativeHeadKL2Ownership {
constexpr unsigned MaximumAttachments=12;
enum class Reject : unsigned {
    None=0, NoFrame, WrongThread, EntryType, LocalPlayer, Rig, AttachmentRead,
    NoHeadSlot, Geometry, Hierarchy, Stale, World, Count
};
inline const char* RejectName(Reject value) {
    constexpr const char* names[]={"none","no_owned_eye_frame","wrong_render_thread","unsupported_entry",
        "local_player_changed","head_rig_unavailable","attachment_read_failed","no_head_attachment",
        "geometry_not_head_attachment","invalid_geometry_hierarchy","attachment_changed","nonfinite_world"};
    return static_cast<unsigned>(value)<static_cast<unsigned>(Reject::Count)?names[static_cast<unsigned>(value)]:"unknown";
}
struct Record {
    std::uint32_t geometry=0,role=0;
    std::array<std::uint8_t,0x3C> native{};
};
static_assert(sizeof(Record)==0x44,"KL2 raw attached-geometry record");
struct Snapshot {
    std::uintptr_t player=0,component=0;
    unsigned count=0;
    std::array<Record,MaximumAttachments> records{};
};
inline bool Address(std::uintptr_t address,std::size_t bytes) {
    return bytes<=UINT32_MAX&&address>=0x10000&&address<=UINT32_MAX-bytes;
}
template<class T,class Reader> bool Read(std::uintptr_t at,T& output,Reader read) {
    return Address(at,sizeof(output))&&read(at,&output,sizeof(output));
}
template<class Reader> bool CurrentPlayer(std::uintptr_t image,Reader read,std::uintptr_t& output) {
    std::uint32_t data=0,vt=0,actor=0;std::int8_t slot=-1;
    if(!Read(image+0x9D265C,data,read)||!Read(data,vt,read)||vt!=image+0x7BEE6C||
       !Read(data+0x898,slot,read)||slot<0||slot>=28||
       !Read(data+0x828+static_cast<unsigned>(slot)*4,actor,read)||
       !Read(actor,vt,read)||vt!=image+0x7B45F4)return false;
    output=actor;return true;
}
inline bool HeadRole(std::uint32_t role) {return role==7||role==36;}
template<class Reader> bool Capture(std::uintptr_t player,Reader read,Snapshot& output) {
    std::uint32_t component=0,count=0;
    if(!Read(player+0x88,component,read)||!component||!Read(component+0x14,count,read)||
       count>MaximumAttachments)return false;
    Snapshot next;next.player=player;next.component=component;next.count=count;
    if(count&&(!Address(component+0x18,count*sizeof(Record))||
       !read(component+0x18,next.records.data(),count*sizeof(Record))))return false;
    output=next;return true;
}
template<class Reader> bool StillAttached(const Snapshot& snapshot,unsigned slot,Reader read) {
    std::uint32_t component=0,count=0;Record record;
    return slot<snapshot.count&&slot<MaximumAttachments&&
        Read(snapshot.player+0x88,component,read)&&component==snapshot.component&&
        Read(component+0x14,count,read)&&count<=MaximumAttachments&&slot<count&&
        Read(component+0x18+slot*sizeof(Record),record,read)&&
        record.geometry==snapshot.records[slot].geometry&&record.role==snapshot.records[slot].role;
}
inline bool SameAttachments(const Snapshot& a,const Snapshot& b){
    if(a.player!=b.player||a.component!=b.component||a.count!=b.count||a.count>MaximumAttachments)return false;
    for(unsigned i=0;i<a.count;++i)
        if(a.records[i].geometry!=b.records[i].geometry||a.records[i].role!=b.records[i].role)return false;
    return true;
}
struct Match {std::uintptr_t root=0,owner=0;unsigned slot=0,role=0;};
// Negative hierarchy paths only. Exact attachment records are checked before
// a cache hit; nothing here can authorize hiding an object. Scope is the same
// immutable GPU generation as the caller's attachment/geometry snapshot.
struct NegativeAncestors {
    struct Entry {std::uintptr_t address=0,player=0,component=0;std::uint64_t generation=0;};
    std::array<Entry,4096> entries{};
    static unsigned Index(std::uintptr_t at){return static_cast<unsigned>((at>>4)^(at>>13))&4095;}
    bool Contains(std::uintptr_t at,const Snapshot& frame,std::uint64_t generation)const{
        const auto& e=entries[Index(at)];return generation&&e.address==at&&e.generation==generation&&e.player==frame.player&&e.component==frame.component;
    }
    void Reject(std::uintptr_t at,const Snapshot& frame,std::uint64_t generation){entries[Index(at)]={at,frame.player,frame.component,generation};}
};
// Only HEAD/head-attacher records of THIS actor authorize the root/children.
// A bare scene parent, ZHair type, material or proximity is never ownership.
template<class Reader> bool Resolve(const Snapshot& snapshot,std::uintptr_t geometry,Reader read,
                                    Match& output,Reject& reason,NegativeAncestors* negatives=nullptr,std::uint64_t generation=0,
                                    NativeGeometryKL2::Prefix* prefix=nullptr) {
    if(snapshot.count>MaximumAttachments){reason=Reject::AttachmentRead;return false;}
    bool hasHead=false;
    for(unsigned slot=0;slot<snapshot.count;++slot)
        if(HeadRole(snapshot.records[slot].role)&&Address(snapshot.records[slot].geometry,0x70))hasHead=true;
    if(!hasHead){reason=Reject::NoHeadSlot;return false;}
    std::array<std::uintptr_t,8> seen{};
    const auto rejectChain=[&](unsigned count){if(negatives&&generation)for(unsigned n=0;n<count;++n)negatives->Reject(seen[n],snapshot,generation);reason=Reject::Geometry;return false;};
    for(unsigned depth=0;geometry&&depth<seen.size();++depth) {
        if(!Address(geometry,0x70)){reason=Reject::Hierarchy;return false;}
        for(unsigned previous=0;previous<depth;++previous)if(seen[previous]==geometry){reason=Reject::Hierarchy;return false;}
        seen[depth]=geometry;
        for(unsigned slot=0;slot<snapshot.count;++slot) {
            const auto& record=snapshot.records[slot];
            if(!HeadRole(record.role)||record.geometry!=geometry)continue;
            if(!StillAttached(snapshot,slot,read)){reason=Reject::Stale;return false;}
            std::uint32_t owner=0;
            if(!Read(geometry+0x60,owner,read)){reason=Reject::Hierarchy;return false;}
            // Bare native geometry and a second actor-owned geometry are
            // legal. Separate objects must point back to this exact root.
            if(owner&&owner!=snapshot.player) {
                std::uint32_t backlink=0;
                if(!Read(owner+4,backlink,read)||backlink!=geometry){reason=Reject::Hierarchy;return false;}
            }
            output={geometry,owner,slot,record.role};reason=Reject::None;return true;
        }
        if(negatives&&negatives->Contains(geometry,snapshot,generation))return rejectChain(depth);
        std::uint32_t parent=0;
        if(!(prefix&&prefix->Capture(geometry,parent,read))&&!Read(geometry+0x50,parent,read)){reason=Reject::Hierarchy;return false;}
        geometry=parent;
        if(!geometry)return rejectChain(depth+1);
    }
    reason=geometry?Reject::Hierarchy:Reject::Geometry;return false;
}
}
