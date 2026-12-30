#pragma once
#include "native_head_kl2_ownership.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "native_throwable_kl2_ownership.hpp"
#include <array>
#include <cstdint>

// Read-only KL2 profile. RVA46C050 attaches a stored item to a body role and
// saves its generation-checked item handle in actor+BC8. RVA35E8F0 resolves,
// clears and detaches that same slot. No native functions are called here.
namespace NativeStowedWeaponKL2Ownership {
namespace Attached=NativeHeadKL2Ownership;
namespace Weapon=NativeWeaponKL2Ownership;
constexpr std::uint32_t ManagerRva=0xA0FF90,StowedOffset=0xBC8;
// Conservative read bounds, not inferred native allocation sizes.
constexpr unsigned MaximumPoolSlots=1u<<20,MinimumStride=0x70,MaximumStride=1u<<16;
inline bool BodyRole(unsigned role){return role==34||role==35;}
struct Match {
    std::uintptr_t player=0,weapon=0,root=0,component=0;
    unsigned role=0,slot=0;
    std::uint32_t handle=0;
};
struct Snapshot {
    std::uintptr_t image=0,player=0,weapon=0,root=0,extraActiveItem=0;
    std::uintptr_t manager=0,pool=0,base=0,generations=0;
    unsigned count=0,stride=0,index=0,generation=0,role=0,slot=0;
    std::uint32_t handle=0;
    Attached::Snapshot attachments{};
};
// Negative ancestry only; a cache hit can retain native rendering, never hide.
// Tokens exclude unobserved assets and expire at the caller's owned generation.
struct NegativeAncestors {
    struct Token {
        std::uintptr_t image=0,player=0,weapon=0,root=0,extraActiveItem=0,manager=0,pool=0,base=0,generations=0,component=0;
        unsigned count=0,stride=0,index=0,generation=0,role=0,slot=0,attachmentCount=0;
        std::uint32_t handle=0;
        explicit Token(const Snapshot& s):image(s.image),player(s.player),weapon(s.weapon),root(s.root),extraActiveItem(s.extraActiveItem),
            manager(s.manager),pool(s.pool),base(s.base),generations(s.generations),component(s.attachments.component),
            count(s.count),stride(s.stride),index(s.index),generation(s.generation),role(s.role),slot(s.slot),
            attachmentCount(s.attachments.count),handle(s.handle){}
        Token()=default;
        bool operator==(const Token& s)const{return image==s.image&&player==s.player&&weapon==s.weapon&&root==s.root&&extraActiveItem==s.extraActiveItem&&
            manager==s.manager&&pool==s.pool&&base==s.base&&generations==s.generations&&component==s.component&&count==s.count&&stride==s.stride&&
            index==s.index&&generation==s.generation&&role==s.role&&slot==s.slot&&attachmentCount==s.attachmentCount&&handle==s.handle;}
    };
    struct Entry {std::uintptr_t address=0;std::uint64_t generation=0;Token token{};};
    std::array<Entry,512> entries{};
    static unsigned Index(std::uintptr_t at){return static_cast<unsigned>((at>>4)^(at>>13))&511;}
    bool Contains(std::uintptr_t at,const Snapshot& s,std::uint64_t generation)const{
        const auto& e=entries[Index(at)];return at&&generation&&e.address==at&&e.generation==generation&&e.token==Token(s);
    }
    void Reject(std::uintptr_t at,const Snapshot& s,std::uint64_t generation){entries[Index(at)]={at,generation,Token(s)};}
};
template<class T,class Reader> bool Read(std::uintptr_t at,T& value,Reader read){return Attached::Read(at,value,read);}

// Equivalent to the normal (generation checked) branch of native RVA A880.
// The 0x40000000 fast-handle branch intentionally has no authorization here.
template<class Reader> bool ResolveHandle(std::uintptr_t image,std::uint32_t handle,Reader read,Snapshot& out) {
    if(!handle||(handle&0x40000000u))return false;
    std::uint32_t manager=0,pool=0,base=0,generations=0,stride=0,count=0;
    if(!Read(image+ManagerRva,manager,read)||!Read(manager+0xC,pool,read)||
       !Read(pool+4,stride,read)||stride<MinimumStride||stride>MaximumStride||
       !Read(pool+8,count,read)||!count||count>MaximumPoolSlots||
       !Read(pool+0xC,base,read)||!Read(pool+0x10,generations,read))return false;
    const std::uint64_t bytes=std::uint64_t(stride)*count;
    if(bytes>UINT32_MAX||!Attached::Address(base,static_cast<std::size_t>(bytes))||
       !Attached::Address(generations,std::size_t(count)*2))return false;
    const unsigned encoded=handle-1,index=encoded%count,generation=encoded/count;
    std::uint16_t actual=0;
    // Encoder46CA10 rejects negative signed generation values.
    if(generation>0x7FFF||!Read(generations+std::uintptr_t(index)*2,actual,read)||actual!=generation)return false;
    const auto root=std::uintptr_t(base)+std::uintptr_t(index)*stride;
    std::uint32_t weapon=0,backlink=0,vtable=0;
    if(!Read(root+0x60,weapon,read)||!Read(weapon+4,backlink,read)||backlink!=root||
       !Read(weapon,vtable,read)||(vtable!=image+Weapon::kBaseWeaponVtableRva&&vtable!=image+Weapon::kFFWeaponVtableRva)||
       !Weapon::Firearm(image,weapon,read))return false;
    out.manager=manager;out.pool=pool;out.base=base;out.generations=generations;
    out.stride=stride;out.count=count;out.index=index;out.generation=generation;
    out.handle=handle;out.root=root;out.weapon=weapon;return true;
}

template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t expectedPlayer,Reader read,
                                    Snapshot& out,std::uintptr_t extraActiveItem=0) {
    Snapshot next;next.image=image;next.extraActiveItem=extraActiveItem;
    if(!Weapon::CurrentPlayer(image,read,next.player)||next.player!=expectedPlayer||
       !Read(next.player+StowedOffset,next.handle,read)||!ResolveHandle(image,next.handle,read,next))return false;
    // Reject raw item pointers even if their hand vtable/role/enabled flag is
    // invalid. WeaponHand transfer changes the physical wrist, not this item.
    for(const auto offset:Weapon::kHandOffset) {
        std::uint32_t item=0;
        if(!Read(next.player+offset+0x60,item,read)||item==next.weapon)return false;
    }
    if(extraActiveItem&&extraActiveItem==next.weapon)return false;
    if(!Attached::Capture(next.player,read,next.attachments))return false;
    bool found=false;
    for(unsigned slot=0;slot<next.attachments.count;++slot) {
        const auto& record=next.attachments.records[slot];
        if(record.geometry!=next.root)continue;
        // An ambiguous duplicate or an active hand role cannot authorize hide.
        if(found||!BodyRole(record.role))return false;
        found=true;next.slot=slot;next.role=record.role;
    }
    if(!found)return false;
    out=next;return true;
}


// Carry actions and streamed room changes can both leave BC8 empty while
// the local firearm is still attached to a back socket. Require a unique
// body record and revalidate its owner and attachment on every positive.
struct CarryBodySnapshot {
    struct Gun {std::uintptr_t item=0,root=0;std::uint32_t reference=0;unsigned slot=0,role=0;};
    std::uintptr_t image=0,player=0;
    bool inventoryBody=false;
    NativeThrowableKL2Ownership::Snapshot carry{};
    Attached::Snapshot attachments{};
    std::array<Gun,Attached::MaximumAttachments> guns{};unsigned count=0;
};
template<class Reader> bool CaptureCarryBody(std::uintptr_t image,std::uintptr_t player,Reader read,CarryBodySnapshot& output,bool physical=false){
    CarryBodySnapshot s;s.image=image;s.player=player;
    std::uint32_t carry=0;
    if(physical&&Read(player+0x2D48,carry,read)&&!carry){
        std::uintptr_t actor=0;
        if(!player||!Weapon::CurrentPlayer(image,read,actor)||actor!=player)return false;
        s.inventoryBody=true;
    }else if(!NativeThrowableKL2Ownership::Capture(image,player,read,s.carry))return false;
    if(!Attached::Capture(player,read,s.attachments))return false;
    for(unsigned slot=0;slot<s.attachments.count;++slot){
        const auto& record=s.attachments.records[slot];if(!BodyRole(record.role)||!record.geometry)continue;
        bool unique=true;for(unsigned j=0;j<s.attachments.count;++j)if(j!=slot&&s.attachments.records[j].geometry==record.geometry)unique=false;
        if(!unique)continue;
        std::uint32_t item=0,root=0,vt=0,reference=0;
        if(!Read(std::uintptr_t(record.geometry)+0x60,item,read)||item==s.carry.item||
           !Read(std::uintptr_t(item)+4,root,read)||root!=record.geometry||!Read(item,vt,read)||
           (vt!=image+Weapon::kBaseWeaponVtableRva&&vt!=image+Weapon::kFFWeaponVtableRva)||
           !Weapon::Firearm(image,item,read)||!Read(std::uintptr_t(item)+0x54,reference,read)||!reference)continue;
        s.guns[s.count++]={item,root,reference,slot,record.role};
    }
    if(!s.count)return false;output=s;return true;
}
template<class Reader> bool ResolveCarryBody(const CarryBodySnapshot& s,std::uintptr_t geometry,Reader read,Match& out){
    std::array<std::uintptr_t,8> seen{};
    for(unsigned depth=0;geometry&&depth<seen.size();++depth){
        if(!Attached::Address(geometry,0x70))return false;
        for(unsigned j=0;j<depth;++j)if(seen[j]==geometry)return false;seen[depth]=geometry;
        for(unsigned i=0;i<s.count;++i)if(geometry==s.guns[i].root){
            CarryBodySnapshot current;
            if(!CaptureCarryBody(s.image,s.player,read,current,s.inventoryBody)||s.inventoryBody!=current.inventoryBody||
               (!s.inventoryBody&&!NativeThrowableKL2Ownership::Same(s.carry,current.carry))||
               current.attachments.component!=s.attachments.component)return false;
            const auto& old=s.guns[i];
            for(unsigned j=0;j<current.count;++j){const auto& gun=current.guns[j];
                if(gun.item==old.item&&gun.root==old.root&&gun.reference==old.reference&&gun.slot==old.slot&&gun.role==old.role){
                    out={s.player,gun.item,gun.root,current.attachments.component,gun.role,gun.slot,0};return true;
                }
            }return false;
        }
        std::uint32_t parent=0;if(!Read(geometry+0x50,parent,read))return false;geometry=parent;
    }return false;
}

// A caller can capture once for an immutable owned VR draw generation. A
// positive hierarchy match always redoes ownership; snapshots cannot preserve
// permission across stow/draw/switch, local-player replacement or pool reuse.
template<class Reader> bool Resolve(const Snapshot& snapshot,std::uintptr_t geometry,Reader read,Match& out,
                                    NegativeAncestors* negatives=nullptr,std::uint64_t generation=0) {
    if(!snapshot.root||!snapshot.weapon||!snapshot.player)return false;
    std::array<std::uintptr_t,8> seen{};
    const auto rejectChain=[&](unsigned count){
        if(negatives&&generation)for(unsigned i=0;i<count;++i)negatives->Reject(seen[i],snapshot,generation);
        return false;
    };
    for(unsigned depth=0;geometry&&depth<seen.size();++depth) {
        if(!Attached::Address(geometry,0x70))return false;
        for(unsigned i=0;i<depth;++i)if(seen[i]==geometry)return false;
        seen[depth]=geometry;
        if(geometry==snapshot.root) {
            Snapshot current;
            if(!Capture(snapshot.image,snapshot.player,read,current,snapshot.extraActiveItem)||
               current.weapon!=snapshot.weapon||current.root!=snapshot.root||current.handle!=snapshot.handle||
               current.manager!=snapshot.manager||current.pool!=snapshot.pool||current.base!=snapshot.base||
               current.generations!=snapshot.generations||current.count!=snapshot.count||current.stride!=snapshot.stride||
               current.index!=snapshot.index||current.generation!=snapshot.generation||
               current.attachments.component!=snapshot.attachments.component||current.role!=snapshot.role||current.slot!=snapshot.slot)return false;
            out={current.player,current.weapon,current.root,current.attachments.component,current.role,current.slot,current.handle};return true;
        }
        if(negatives&&negatives->Contains(geometry,snapshot,generation))return rejectChain(depth);
        std::uint32_t parent=0;if(!Read(geometry+0x50,parent,read))return false;geometry=parent;
        if(!geometry)return rejectChain(depth+1);
    }
    return false;
}
template<class Reader> bool Resolve(std::uintptr_t image,std::uintptr_t player,std::uintptr_t geometry,
                                    Reader read,Match& out,std::uintptr_t extraActiveItem=0) {
    Snapshot snapshot;
    return Capture(image,player,read,snapshot,extraActiveItem)&&Resolve(snapshot,geometry,read,out);
}
}
