#pragma once
#include "native_geometry_links_kl2.hpp"
#include "kl2_native_start_layout.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NativeWeaponKL2Ownership {
namespace Layout=Kl2NativeStartLayout;
constexpr std::uint32_t kLocalGameDataRva=Layout::Standard.player.data,kGameDataVtableRva=Layout::Standard.player.dataType;
constexpr std::uint32_t kPlayerVtableRva=Layout::Standard.player.playerType,kHandVtableRva=Layout::Standard.weapon.handType;
constexpr std::uint32_t kTargetSetterRva=Layout::Standard.weapon.targetSetter,kTargetSetterSlot=0x2CC;
constexpr std::uint32_t kBaseWeaponVtableRva=Layout::Standard.weapon.baseType,kFFWeaponVtableRva=Layout::Standard.weapon.friendlyType;
constexpr std::uint32_t kBaseTemplateVtableRva=Layout::Standard.weapon.baseTemplate,kFFTemplateVtableRva=Layout::Standard.weapon.friendlyTemplate;
constexpr std::uint32_t kBaseFireRva=Layout::Standard.weapon.baseFire,kFFFireRva=Layout::Standard.weapon.friendlyFire,kAttachmentRva=Layout::Standard.weapon.attachment;
constexpr std::uint32_t kPendingMuzzleSetterRva=0x77650,kPendingMuzzleOffset=0x140;
constexpr std::uint32_t kHandOffset[2]={0x310,0x388};
// The base actor constructor starts with wrist roles 20/25. Model setup at
// RVA3EA443/3EA46D replaces hand+68 with LEFT_HAND_ATTACHER (32) and
// RIGHT_HAND_ATTACHER (31); the native attach/detach setter consumes that role.
// These are attachment roles, not the wrist bones used for visual remapping.
constexpr std::uint32_t kHeldAttacherRole[2]={32,31};
inline bool Address(std::uintptr_t value,std::size_t bytes) {
    return bytes<=UINT32_MAX&&value>=0x10000&&value<=UINT32_MAX-bytes;
}
template<class T,class Reader> bool Read(std::uintptr_t address,T& value,Reader read) {
    return Address(address,sizeof(value))&&read(address,&value,sizeof(value));
}
template<class Reader> bool CurrentPlayer(std::uintptr_t image,Reader read,std::uintptr_t& output,
                                          const Layout::LocalPlayer& profile=Layout::Standard.player,bool window=false) {
    std::uint32_t data=0,vt=0,player=0;std::int8_t slot=-1;
    if(!Read(image+profile.data,data,read))return false;
    // Sample the local slot and its table in one bounded read. The table
    // and the actor type are re-read on every invocation, including retries.
    struct Table {std::uint32_t players[28];std::int8_t current;};
    Table table;
    static_assert(offsetof(Table,current)==0x898-0x828,"KL2 local slot");
    if(!Read(data,vt,read)||vt!=image+profile.dataType)return false;
    if(window&&Address(data,0x899)&&read(data+0x828,&table,std::size_t{0x71})){
        slot=table.current;
        if(slot<0||slot>=28)return false;
        player=table.players[static_cast<unsigned>(slot)];
    }else if(!Read(data+0x898,slot,read)||slot<0||slot>=28||
             !Read(data+0x828+static_cast<unsigned>(slot)*4,player,read))return false;
    if(!Read(player,vt,read)||vt!=image+profile.playerType)return false;
    output=player;return true;
}
template<class Reader> bool Firearm(std::uintptr_t image,std::uintptr_t weapon,Reader read,
                                     const Layout::Weapon& profile=Layout::Standard.weapon) {
    std::uint32_t vt=0,setter=0;
    return Read(weapon,vt,read)&&Read(vt+kTargetSetterSlot,setter,read)&&setter==image+profile.targetSetter;
}
struct ShotSource {std::uintptr_t root=0,markerGeometry=0,model=0,marker=0;};
template<class Reader> bool CaptureShotSource(std::uintptr_t image,std::uintptr_t weapon,
                                            Reader read,ShotSource& output,
                                            const Layout::Weapon& profile=Layout::Standard.weapon) {
    std::uint32_t vt=0,fire=0,attachment=0,root=0,owner=0,model=0,modelVt=0,marker=0,geometry=0;
    if(!Firearm(image,weapon,read,profile)||!Read(weapon,vt,read)||
       (vt!=image+profile.baseType&&vt!=image+profile.friendlyType)||
       !Read(vt+0x340,fire,read)||fire!=image+(vt==image+profile.baseType?profile.baseFire:profile.friendlyFire)||
       !Read(vt+0x254,attachment,read)||attachment!=image+profile.attachment||
       !Read(weapon+4,root,read)||!Read(root+0x60,owner,read)||owner!=weapon||
       !Read(weapon+0xC4,model,read)||!Read(model,modelVt,read)||
       (modelVt!=image+profile.baseTemplate&&modelVt!=image+profile.friendlyTemplate)||
       !Read(model+0x1A4,marker,read)||!marker||!Read(marker+4,geometry,read)||
       !Read(geometry+0x60,owner,read)||owner!=marker)return false;
    output={root,geometry,model,marker};return true;
}
// Rendering-only coherent field windows. Every relationship is proved again;
// this is not an ownership cache. Whole-window failures retain the original
// narrow reader, including objects whose unused bytes cross unreadable pages.
template<class Reader> bool CaptureShotSourceWindow(std::uintptr_t image,std::uintptr_t weapon,
                                                  Reader read,ShotSource& output,
                                                  const Layout::Weapon& profile=Layout::Standard.weapon) {
    std::uint32_t instance[0xC8/4]{},functions[(0x344-0x254)/4]{},modelFields[0x1A8/4]{};
    if(!Address(weapon,sizeof(instance))||!read(weapon,instance,sizeof(instance)))
        return CaptureShotSource(image,weapon,read,output,profile);
    const auto vt=instance[0];
    if(vt!=image+profile.baseType&&vt!=image+profile.friendlyType)return false;
    if(!Address(std::uintptr_t(vt)+0x254,sizeof(functions))||
       !read(std::uintptr_t(vt)+0x254,functions,sizeof(functions)))
        return CaptureShotSource(image,weapon,read,output,profile);
    if(functions[(kTargetSetterSlot-0x254)/4]!=image+profile.targetSetter||
       functions[(0x340-0x254)/4]!=image+(vt==image+profile.baseType?profile.baseFire:profile.friendlyFire)||
       functions[0]!=image+profile.attachment)return false;
    const auto root=instance[1],model=instance[0xC4/4];std::uint32_t owner=0,geometry=0;
    if(!Read(std::uintptr_t(root)+0x60,owner,read)||owner!=weapon)return false;
    if(!Address(model,sizeof(modelFields))||!read(model,modelFields,sizeof(modelFields)))
        return CaptureShotSource(image,weapon,read,output,profile);
    if(modelFields[0]!=image+profile.baseTemplate&&modelFields[0]!=image+profile.friendlyTemplate)return false;
    const auto marker=modelFields[0x1A4/4];
    if(!marker||!Read(std::uintptr_t(marker)+4,geometry,read)||
       !Read(std::uintptr_t(geometry)+0x60,owner,read)||owner!=marker)return false;
    output={root,geometry,model,marker};return true;
}
template<class Reader> bool HeldBy(std::uintptr_t image,std::uintptr_t player,
                                 std::uintptr_t weapon,unsigned side,Reader read,
                                 const Layout::Layout& profile=Layout::Standard) {
    if(side>1||!Address(player,kHandOffset[side]+0x6C))return false;
    const auto hand=player+kHandOffset[side];
    std::uint32_t vt=0,item=0,attacher=0,geometry=0,owner=0;std::uint8_t enabled=0;
    return Read(player,vt,read)&&vt==image+profile.player.playerType&&
        Read(hand,vt,read)&&vt==image+profile.weapon.handType&&
        Read(hand+0x60,item,read)&&item==weapon&&Read(hand+0x64,enabled,read)&&enabled&&
        Read(hand+0x68,attacher,read)&&attacher==kHeldAttacherRole[side]&&Firearm(image,weapon,read,profile.weapon)&&
        Read(weapon+4,geometry,read)&&Read(geometry+0x60,owner,read)&&owner==weapon;
}
// The render path repeats the live hand and item proof for each owned draw.
// Read adjacent fields together, falling back to narrow reads if a window
// includes unreadable padding. Every check still uses this invocation's data.
template<class Reader> bool HeldByWindow(std::uintptr_t image,std::uintptr_t player,
                                       std::uintptr_t weapon,unsigned side,Reader read,
                                       const Layout::Layout& profile=Layout::Standard) {
    if(side>1||!Address(player,kHandOffset[side]+0x6C))return false;
    std::uint32_t playerVtable=0,hand[0x6C/4],item[2],setter=0,owner=0;
    if(!Read(player,playerVtable,read)||playerVtable!=image+profile.player.playerType)return false;
    if(!Read(player+kHandOffset[side],hand,read))return HeldBy(image,player,weapon,side,read,profile);
    if(hand[0]!=image+profile.weapon.handType||hand[0x60/4]!=weapon||
       !reinterpret_cast<const unsigned char*>(hand)[0x64]||hand[0x68/4]!=kHeldAttacherRole[side])return false;
    if(!Read(weapon,item,read))return HeldBy(image,player,weapon,side,read,profile);
    return Read(std::uintptr_t(item[0])+kTargetSetterSlot,setter,read)&&setter==image+profile.weapon.targetSetter&&
        Read(std::uintptr_t(item[1])+0x60,owner,read)&&owner==weapon;
}
struct Held {
    std::uintptr_t player=0,weapon[2]{};
};
// Negative results only, valid for one owned GPU draw generation and held set.
// A hit cannot authorize or transform geometry. Positive proofs stay fresh.
template<unsigned Capacity> struct NegativeMeshCacheSet {
    static_assert(Capacity&&!(Capacity&(Capacity-1)),"power-of-two negative cache");
    struct Entry {std::uintptr_t entry=0;std::uint64_t generation=0;Held held{};};
    Entry entries[Capacity]{};
    static unsigned Index(std::uintptr_t entry){return static_cast<unsigned>((entry>>4)^(entry>>13))&(Capacity-1);}
    bool Contains(std::uintptr_t at,std::uint64_t generation,const Held& held)const{
        const auto& e=entries[Index(at)];return at&&generation&&e.entry==at&&e.generation==generation&&
            e.held.player==held.player&&e.held.weapon[0]==held.weapon[0]&&e.held.weapon[1]==held.weapon[1];
    }
    void Reject(std::uintptr_t at,std::uint64_t generation,const Held& held){entries[Index(at)]={at,generation,held};}
};
using NegativeMeshCache=NegativeMeshCacheSet<4096>;
struct MeshEntry {std::uint32_t instances[2]{},geometry=0;};
// A WORLD source has two native entry hypotheses: inline root at source-20,
// or a BonesRigid derived WORLD at source-E0 (both include the pose index).
// Read their overlapping header windows once, lazily, within ONE Mesh call.
// No pointer/ownership verdict survives this object's stack lifetime. A
// failed/partial combined read is never reused: every request then delegates
// to the original reader, preserving its narrow/page-edge fallbacks.
class MeshEntryWindow {
public:
    static constexpr std::size_t EntryBytes=0x19C,HypothesisGap=0xC0,Bytes=EntryBytes+HypothesisGap;
    explicit MeshEntryWindow(std::uintptr_t inlineEntry):base_(inlineEntry>=HypothesisGap?inlineEntry-HypothesisGap:0){}
    MeshEntryWindow(const MeshEntryWindow&)=delete;
    MeshEntryWindow& operator=(const MeshEntryWindow&)=delete;
    template<class Reader> bool Read(std::uintptr_t address,void* output,std::size_t bytes,Reader read){
        if(output&&bytes&&Address(base_,Bytes)&&address>=base_&&address-base_<Bytes&&bytes<=Bytes-(address-base_)){
            if(!attempted_){
                // A frame/negative gate can reject the first hypothesis
                // before CaptureMeshEntry. A later4-byte type probe must
                // remain one fresh narrow read, not activate a large copy.
                if(bytes!=EntryBytes||(address!=base_&&address!=base_+HypothesisGap))return read(address,output,bytes);
                attempted_=true;readable_=read(base_,window_,Bytes);
            }
            if(readable_){std::memcpy(output,window_+(address-base_),bytes);return true;}
        }
        return read(address,output,bytes);
    }
private:
    std::uintptr_t base_=0;
    bool attempted_=false,readable_=false;
    unsigned char window_[Bytes];
};
static_assert(MeshEntryWindow::Bytes==604,"two native entry hypotheses use one bounded604-byte window");
inline bool MeshEntryType(std::uintptr_t image,std::uint32_t vtable,const Layout::Skeleton& s=Layout::Standard.skeleton){
    return vtable==image+s.geometryType||vtable==image+s.secondaryGeometryType||
        vtable==image+s.bonesType||vtable==image+s.rigidGeometryType;
}
// One bounded kernel read instead of separate vtable/tail syscalls. Never
// directly dereference arbitrary heap pointers. If a complete window is not
// readable, retain the original narrow reads (including recognized output).
template<class Reader> bool CaptureMeshEntry(std::uintptr_t image,std::uintptr_t entry,Reader read,MeshEntry& out,bool& recognized,
                                            const Layout::Skeleton& profile=Layout::Standard.skeleton){
    recognized=false;std::uint32_t window[0x19C/4]{};
    if(Address(entry,sizeof(window))&&read(entry,window,sizeof(window))){
        if(!MeshEntryType(image,window[0],profile))return false;recognized=true;
        if(!window[0x198/4])return false;
        out={{window[0x15C/4],window[0x160/4]},window[0x198/4]};return true;
    }
    std::uint32_t vt=0,tail[16]{};
    if(!Read(entry,vt,read)||!MeshEntryType(image,vt,profile))return false;recognized=true;
    if(!Address(entry+0x15C,sizeof(tail))||!read(entry+0x15C,tail,sizeof(tail)))return false;
    if(!tail[15])return false;out={{tail[0],tail[1]},tail[15]};return true;
}
template<class Reader> bool Capture(std::uintptr_t image,Reader read,Held& output,
                                     const Layout::Layout& profile=Layout::Standard) {
    Held next;
    if(!CurrentPlayer(image,read,next.player,profile.player))return false;
    for(unsigned side=0;side<2;++side) {
        std::uint32_t item=0;
        if(Read(next.player+kHandOffset[side]+0x60,item,read)&&
           HeldBy(image,next.player,item,side,read,profile))next.weapon[side]=item;
    }
    output=next;return true;
}
// Mesh entry+198 is an actual ZGeomRef*. Descendants of an exact held item
// may be separate authored gun parts. Parent traversal cannot infer ownership
// from inventory membership or merely being near the player.
template<class Reader> bool MeshOwner(std::uintptr_t image,const Held& held,
    std::uintptr_t geometry,Reader read,std::uintptr_t& weapon,unsigned& side,
    NegativeMeshCache* negatives=nullptr,std::uint64_t generation=0,bool renderWindow=false,
    const Layout::Layout& profile=Layout::Standard,const NativeGeometryKL2::Prefix* prefix=nullptr,std::uint64_t negativeTag=0) {
    if(!negativeTag)negativeTag=generation;
    const auto initial=geometry;
    bool borrowed=false;
    std::uintptr_t seen[8]{};
    const auto rejectChain=[&](unsigned count){if(negatives&&negativeTag)for(unsigned n=0;n<count;++n)negatives->Reject(seen[n],negativeTag,held);return false;};
    bool potentialHeldRoot=false;
    for(unsigned depth=0;geometry&&depth<8;++depth) {
        for(unsigned previous=0;previous<depth;++previous)if(seen[previous]==geometry)return false;
        if(negatives&&negatives->Contains(geometry,negativeTag,held))return potentialHeldRoot?false:rejectChain(depth);
        seen[depth]=geometry;std::uint32_t owner=0,parent=0;
        const auto* cached=prefix?prefix->At(depth,geometry,generation):nullptr;
        bool linked=true;
        if(cached){borrowed=true;parent=cached->parent;owner=cached->owner;}
        else{
            std::uint32_t link[5];
            linked=Address(geometry+0x50,sizeof(link))&&read(geometry+0x50,link,sizeof(link));
            if(linked){parent=link[0];owner=link[4];}
            else if(!Read(geometry+0x60,owner,read))return false;
        }
        // Replay the whole live path, including the child links, for any
        // possible firearm. A copied link can only reject unrelated meshes.
        if(borrowed&&owner&&(owner==held.weapon[0]||owner==held.weapon[1]))
            return MeshOwner(image,held,initial,read,weapon,side,negatives,generation,renderWindow,profile,nullptr,negativeTag);
        for(int candidate=1;candidate>=0;--candidate) {
            std::uint32_t root=0;
            if(owner&&held.weapon[candidate]==owner)potentialHeldRoot=true;
            if(owner&&held.weapon[candidate]==owner&&Read(owner+4,root,read)&&root==geometry&&
               (renderWindow?HeldByWindow(image,held.player,owner,candidate,read,profile):
                             HeldBy(image,held.player,owner,candidate,read,profile))) {
                weapon=owner;side=static_cast<unsigned>(candidate);return true;
            }
        }
        if(!linked&&!Read(geometry+0x50,parent,read))return false;
        geometry=parent;
        // Only a complete, successfully read chain can seed negatives. A
        // failed read, cycle, depth overflow or potentially held owner cannot.
        if(!geometry&&!potentialHeldRoot)return rejectChain(depth+1);
    }
    return false;
}
}
