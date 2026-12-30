#pragma once
#include "native_stowed_weapon_kl2_ownership.hpp"
#include <array>
#include <cstdint>
#include <cstring>

// KL2 native inventory and generation-checked references. Observation only;
// permission for an inventory transaction is never inferred from a raw item.
namespace NativeDualKL2Ownership {
namespace W=NativeWeaponKL2Ownership;
namespace Ref=NativeStowedWeaponKL2Ownership;
constexpr unsigned MaximumSelections=64;
struct Inventory {
    std::uintptr_t player=0,address=0,entries=0,registry=0;
    std::uint32_t count=0;
    std::uint8_t linear=0;
    std::array<std::array<std::uint32_t,4>,MaximumSelections> slots{};
};
struct ReferenceToken {
    std::uintptr_t manager=0,pool=0,base=0,generations=0;
    std::uint32_t stride=0,count=0,index=0,generation=0;
};
inline bool Same(const ReferenceToken& a,const ReferenceToken& b){
    return a.manager==b.manager&&a.pool==b.pool&&a.base==b.base&&a.generations==b.generations&&
        a.stride==b.stride&&a.count==b.count&&a.index==b.index&&a.generation==b.generation;
}
struct Item {
    std::uintptr_t item=0;
    W::ShotSource source{};
    std::uint32_t selection=0,reference=0,category=UINT32_MAX,ownerReference=0;
    ReferenceToken lifetime{};
};
inline bool SingleHanded(std::uint32_t category){return category<=2;}
inline bool Same(const W::ShotSource& a,const W::ShotSource& b){return a.root==b.root&&a.model==b.model&&a.marker==b.marker&&a.markerGeometry==b.markerGeometry;}
inline bool Same(const Item& a,const Item& b){return a.item==b.item&&Same(a.source,b.source)&&a.selection==b.selection&&a.reference==b.reference&&a.category==b.category&&a.ownerReference==b.ownerReference&&Same(a.lifetime,b.lifetime);}
inline bool SameIdentity(const Inventory& a,const Inventory& b){return a.player==b.player&&a.address==b.address&&
    a.entries==b.entries&&a.registry==b.registry&&a.count==b.count&&a.linear==b.linear;}
enum class ControllerReject : unsigned {None,Missing,Read,Type,Owner,Item,Activate,Deactivate,Changed,Source};
inline const char* ControllerRejectName(ControllerReject value){
    constexpr const char* names[]={"none","missing","read","type","owner","item","activate","deactivate","changed","source"};
    const auto i=static_cast<unsigned>(value);return i<sizeof(names)/sizeof(names[0])?names[i]:"unknown";
}
struct Controller {
    std::uintptr_t address=0,item=0,model=0;
    std::uint32_t vtable=0,owner=0,alternateOwner=0;
    ControllerReject reject=ControllerReject::None;
    bool qualified=false;
};
inline bool OwnedController(const Controller& c,std::uintptr_t player){
    // Both branches are native: Activate109BD0 and Deactivate1202E0 select
    // +4 when nonzero, otherwise +8. Reject ambiguous and foreign owners.
    return player&&((c.owner==player&&!c.alternateOwner)||(!c.owner&&c.alternateOwner==player));
}
template<class Reader> bool GameAction(std::uintptr_t image,std::uintptr_t player,bool changing,Reader read,std::uintptr_t& out){
    std::uint32_t manager=0,action=0,vt=0,getter=0,id=0,owner=0,after=0;
    if(!W::Read(player+0x19C,manager,read))return false;
    if(!manager){if(changing)return false;out=0;return true;}
    if(!W::Read(manager+4,action,read))return false;
    if(!action){if(changing)return false;out=0;return true;}
    if(!W::Read(action,vt,read)||!W::Read(std::uintptr_t(vt)+4,getter,read)||getter!=image+0x562850||
       !W::Read(action+4,id,read)||!W::Read(action+8,owner,read)||owner!=player||
       (changing?(vt!=image+0x7B5460||id!=0x2F):id!=0)||
       !W::Read(player+0x19C,after,read)||after!=manager||!W::Read(manager+4,after,read)||after!=action)return false;
    out=action;return true;
}
template<class Reader> bool CaptureController(std::uintptr_t image,std::uintptr_t player,Reader read,Controller& out){
    std::uint32_t at=0,fields[6]{},activate=0,deactivate=0,after=0;Controller next;
    const auto reject=[&](ControllerReject reason){next.reject=reason;out=next;return false;};
    const bool have=W::Read(player+0x27AC,at,read);next.address=at;
    if(!have||!at)return reject(ControllerReject::Missing);
    if(!W::Read(at,fields,read))return reject(ControllerReject::Read);
    next.vtable=fields[0];next.owner=fields[1];next.alternateOwner=fields[2];next.item=fields[4];next.model=fields[5];
    if(fields[0]!=image+0x7CADEC)return reject(ControllerReject::Type);
    if(!OwnedController(next,player))return reject(ControllerReject::Owner);
    if(!fields[4]||!fields[5])return reject(ControllerReject::Item);
    if(!W::Read(std::uintptr_t(fields[0])+8,activate,read)||activate!=image+0x109BD0)return reject(ControllerReject::Activate);
    if(!W::Read(std::uintptr_t(fields[0])+0xC,deactivate,read)||deactivate!=image+0x1202E0)return reject(ControllerReject::Deactivate);
    if(!W::Read(player+0x27AC,after,read)||after!=at)return reject(ControllerReject::Changed);
    W::ShotSource source;if(!W::CaptureShotSource(image,fields[4],read,source)||source.model!=fields[5])return reject(ControllerReject::Source);
    std::uint32_t current[6]{};
    if(!W::Read(at,current,read)||std::memcmp(fields,current,sizeof(fields))||
       !W::Read(player+0x27AC,after,read)||after!=at)return reject(ControllerReject::Changed);
    next.qualified=true;out=next;return true;
}
template<class Reader> bool CaptureInventory(std::uintptr_t image,std::uintptr_t player,Reader read,Inventory& out,
                                              const Kl2NativeStartLayout::LocalPlayer& profile=Kl2NativeStartLayout::Standard.player){
    Inventory next;next.player=player;
    std::uintptr_t current=0;std::uint32_t inv=0,owner=0,data=0,registry=0,entries=0,count=0;
    std::uint8_t linear=0;
    if(!W::CurrentPlayer(image,read,current,profile)||current!=player||
       !W::Read(player+0xCEC,inv,read)||!W::Read(inv,owner,read)||owner!=player||
       !W::Read(inv+4,linear,read)||linear>1||!W::Read(inv+8,entries,read)||
       !W::Read(inv+0xC,count,read)||!count||count>MaximumSelections||
       !W::Address(entries,std::size_t(count)*16)||!read(entries,next.slots.data(),std::size_t(count)*16)||
       !W::Read(image+profile.data,data,read)||!W::Read(data+0x15B0,registry,read)||!W::Address(registry,MaximumSelections*4))return false;
    std::uint32_t after[4]{};
    if(!W::Read(inv,after,read)||after[0]!=player||static_cast<std::uint8_t>(after[1])!=linear||after[2]!=entries||after[3]!=count||
       !W::Read(player+0xCEC,owner,read)||owner!=inv||!W::CurrentPlayer(image,read,current,profile)||current!=player)return false;
    next.address=inv;next.entries=entries;next.count=count;next.linear=linear;next.registry=registry;out=next;return true;
}
// Same arithmetic as native reference encoder46CA10, but with range,
// alignment, backlink and signed-generation validation before any division.
template<class Reader> bool Reference(std::uintptr_t image,std::uintptr_t item,std::uintptr_t root,Reader read,std::uint32_t& out,
                                      ReferenceToken* lifetime=nullptr,std::uint32_t managerRva=Ref::ManagerRva){
    std::uint32_t manager=0,pool=0,stride=0,count=0,base=0,generations=0,owner=0,actualRoot=0;
    if(!W::Read(image+managerRva,manager,read)||!W::Read(manager+0xC,pool,read)||
       !W::Read(pool+4,stride,read)||stride<Ref::MinimumStride||stride>Ref::MaximumStride||
       !W::Read(pool+8,count,read)||!count||count>Ref::MaximumPoolSlots||
       !W::Read(pool+0xC,base,read)||!W::Read(pool+0x10,generations,read)||root<base)return false;
    const auto delta=root-base;const std::uint64_t bytes=std::uint64_t(stride)*count;
    if(bytes>UINT32_MAX||!W::Address(base,static_cast<std::size_t>(bytes))||delta>=bytes||delta%stride||
       !W::Address(generations,std::size_t(count)*2))return false;
    const auto index=static_cast<unsigned>(delta/stride);std::uint16_t generation=0;
    if(!W::Read(generations+std::uintptr_t(index)*2,generation,read)||generation>0x7FFF||
       !W::Read(item+4,actualRoot,read)||actualRoot!=root||!W::Read(root+0x60,owner,read)||owner!=item)return false;
    const std::uint64_t handle=std::uint64_t(generation)*count+index+1;
    if(!handle||handle>UINT32_MAX||(handle&0x40000000u))return false;
    out=static_cast<std::uint32_t>(handle);
    if(lifetime)*lifetime={manager,pool,base,generations,stride,count,index,generation};
    return true;
}
inline bool Selection(const Inventory& inv,std::uintptr_t item,std::uint32_t& selection){
    bool found=false;std::uint32_t next=0;
    for(unsigned i=0;i<inv.count;++i){
        if(inv.slots[i][2]!=item)continue;
        const auto id=inv.linear?inv.slots[i][0]:i;
        if(found||!id||id>=MaximumSelections)return false;
        next=id;found=true;
    }
    if(found)selection=next;return found;
}
inline std::uintptr_t Find(const Inventory& inv,std::uint32_t selection){
    if(!selection||selection>=MaximumSelections)return 0;
    if(!inv.linear)return selection<inv.count?inv.slots[selection][2]:0;
    std::uintptr_t out=0;bool found=false;
    for(unsigned i=0;i<inv.count;++i)if(inv.slots[i][0]==selection){if(found)return 0;out=inv.slots[i][2];found=true;}
    return out;
}
template<class Reader> bool CaptureItem(std::uintptr_t image,const Inventory& inv,std::uintptr_t item,Reader read,Item& out){
    Item next;next.item=item;std::uint32_t record=0,fields[3]{},playerRoot=0,playerRef=0;
    if(!Selection(inv,item,next.selection)||Find(inv,next.selection)!=item||
       !W::CaptureShotSource(image,item,read,next.source)||
       !W::Read(next.source.model+0xAC,next.category,read)||!SingleHanded(next.category)||
       !W::Read(inv.registry+next.selection*4,record,read)||!W::Read(record,fields,read)||
       fields[0]!=next.source.model||fields[1]!=next.selection||(fields[2]!=1&&fields[2]!=2)||
       !Reference(image,item,next.source.root,read,next.reference,&next.lifetime)||
       !W::Read(inv.player+4,playerRoot,read)||!Reference(image,inv.player,playerRoot,read,playerRef)||
       !W::Read(item+0x5C,next.ownerReference,read)||next.ownerReference!=playerRef)return false;
    out=next;return true;
}
template<class Reader> bool Current(std::uintptr_t image,const Inventory& expected,const Item& item,Reader read){
    Inventory inv;Item current;
    return CaptureInventory(image,expected.player,read,inv)&&SameIdentity(inv,expected)&&
        CaptureItem(image,inv,item.item,read,current)&&Same(item,current);
}
struct Pair {Inventory inventory{};Item left{},right{};bool leftHeld=false,rightHeld=false;};
template<class Reader>bool EmptyReceiver(std::uintptr_t image,std::uintptr_t player,unsigned side,Reader read){
    if(side>1)return false;
    std::uint32_t vt=0,role=0,item=0;const auto hand=player+W::kHandOffset[side];
    return W::Read(hand,vt,read)&&vt==image+W::kHandVtableRva&&
        W::Read(hand+0x68,role,read)&&role==W::kHeldAttacherRole[side]&&
        W::Read(hand+0x60,item,read)&&!item;
}
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t player,Reader read,Pair& out){
    Pair next;std::uint32_t raw[2]{};
    if(!CaptureInventory(image,player,read,next.inventory))return false;
    for(unsigned side=0;side<2;++side){
        if(!W::Read(player+W::kHandOffset[side]+0x60,raw[side],read))return false;
        if(!raw[side])continue;
        Item& item=side?next.right:next.left;
        if(!W::HeldBy(image,player,raw[side],side,read)||!CaptureItem(image,next.inventory,raw[side],read,item))return false;
        (side?next.rightHeld:next.leftHeld)=true;
    }
    if(next.leftHeld&&next.rightHeld&&(next.left.item==next.right.item||next.left.selection==next.right.selection||next.left.reference==next.right.reference))return false;
    std::uint32_t after=0;
    for(unsigned side=0;side<2;++side)if(!W::Read(player+W::kHandOffset[side]+0x60,after,read)||after!=raw[side])return false;
    out=next;return true;
}
}
