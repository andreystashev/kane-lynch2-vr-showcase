#include "native_weapon_kl2_math.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "native_head_kl2_ownership.hpp"
#include "native_weapon_kl2_scope.hpp"
#include "native_weapon_spread_kl2.hpp"
#include "native_weapon_world_entry_kl2.hpp"
#include "native_world_preparation_kl2.hpp"
#include "native_support_grip_kl2_math.hpp"
#include "hand_transfer.hpp"
#include "grip_fingers_kl2.hpp"
#include <cstdio>
#include <map>
#include <limits>
#include <vector>

namespace {
using namespace NativeCameraMath;
namespace Ownership=NativeWeaponKL2Ownership;
unsigned checks=0,failures=0;
void Check(bool value,const char* message){++checks;if(!value){++failures;std::printf("FAIL: %s\n",message);}}
void WorldPreparationChecks(){
    namespace Prep=NativeWorldPreparationKL2;
    Check(!Prep::Select(Prep::Automatic,true,false,false)&&Prep::Select(Prep::Automatic,true,false,true)==1,
          "automatic preparation requires observed shared hierarchy work");
    Check(!Prep::Select(Prep::Automatic,false,false,true)&&!Prep::Select(3,true,true,true),
          "unverified executable and validation failures disable preparation");
    Check(!Prep::Select(9,true,false,true)&&!Prep::Select(4,true,false,true)&&Prep::Select(7,true,false,false)==7,
          "unknown modes fall back and verification is explicit");
    Prep::Cache products{};
    Prep::Key left{1234,0,1,0x027F},right{1234,1,1,0x027F};
    CameraPose model{},view{},product{};
    model.basis.forward.x=.5f;product.basis.right.z=-.2f;
    const auto match=[&](Prep::Key k){return products.Find(k,model.basis,view.basis);};
    Check(!match(left),"WORLD preparation starts empty");
    products.Store(left,model.basis,view.basis,product.basis);
    model.position={2,3,4};view.position={-4,5,6};
    const auto* hit=match(right);
    Check(hit&&hit->side==0&&!std::memcmp(&hit->result,&product.basis,sizeof product.basis),
        "stereo translation changes do not invalidate the shared basis");
    Check(!match({1235,1,1,0x027F})&&!match({0,1,1,0x027F})&&!match({1234,2,1,0x027F}),
          "different, absent and auxiliary tickets are ineligible");
    Check(!match({1234,1,0,0x027F})&&!match({1234,1,2,0x027F}),"never borrow across pose buffer switches");
    Check(!match({1234,1,1,0x037F})&&!match({1234,1,1,0x027E}),"changed x87 precision and unmasked exceptions reject");
    view.basis.forward.y=-0.f;
    Check(!match(right),"signed zero in camera basis invalidates byte identity");
    view.basis.forward.y=0.f;
    const auto previous=Prep::Cache::Index(model.basis);
    model.basis.right.z=-.99f;
    Check(Prep::Cache::Index(model.basis)==previous&&!match(right),"same bucket with different model never reuses an orientation");
    model.basis.right.z=-1.f;
    auto invalid=product.basis;
    invalid.up.z=std::numeric_limits<float>::infinity();
    products.Store(left,model.basis,view.basis,invalid);
    Check(match(right)&&match(right)->result.right.z==product.basis.right.z,"invalid native result is not cached");
    products.Store(right,model.basis,view.basis,product.basis);
    Check(!match(left)&&match(right),"the right eye cannot seed an earlier eye");
    const auto unreadable=[](std::uintptr_t,void*,std::size_t){return false;};
    Check(!Prep::Qualified(0,Prep::Binder,unreadable)&&!Prep::Qualified(0x400000,Prep::Binder,unreadable),
        "unknown binaries and unavailable code fail closed");
}
void InlineWorldChecks(){
    namespace World=NativeWeaponWorldEntryKL2;
    const auto at=[](std::uintptr_t address){return reinterpret_cast<const void*>(address);};
    constexpr std::uintptr_t entry=0x100000;
    Check(World::Inline(at(entry+0x20),entry,0)&&World::Inline(at(entry+0x50),entry,1),
        "both exact live Geom WORLD slots permit borrowing their parent entry");
    Check(!World::Inline(at(entry+0x20),entry,1)&&!World::Inline(at(entry+0xe0),entry,0)&&
        !World::Inline(at(entry-0x10000),entry,0)&&!World::Inline(at(entry+0x20),entry,2),
        "wrong index, derived rigid WORLD and billboard stack values retain the guarded reader");
    Check(!World::Inline(at(entry+0xfe0),entry+0xfc0,0)&&!World::Inline(at(entry+0x21),entry+1,0),
        "cross-page and unaligned entries retain the guarded reader");
    Check(World::PosePage(entry,entry+0x20,0,false)&&World::PosePage(entry,entry+0x110,1,true),
        "inline and rigid inspection stays on the exact live pose page");
    Check(!World::PosePage(entry,entry+0xe0,0,false)&&!World::PosePage(entry+0xf00,entry+0xfe0,0,true)&&
          !World::PosePage(entry+1,entry+0x21,0,false)&&!World::PosePage(entry,entry+0x80,2,false),
        "no cross-page, wrong hypothesis or misaligned header borrowing");
    if constexpr(sizeof(void*)==4){
        alignas(4096) static std::uint32_t fields[0x1a8/4];
        constexpr std::uintptr_t image=0x400000;
        const auto address=reinterpret_cast<std::uintptr_t>(fields);
        fields[0]=image+World::GeomVtable;fields[0x15c/4]=19;fields[0x160/4]=27;fields[0x198/4]=0xa00100;
        Ownership::MeshEntry proof;
        Check(World::Inline(at(address+0x50),address,1)&&World::Capture(image,address,proof)&&
            proof.instances[0]==19&&proof.instances[1]==27&&proof.geometry==0xa00100,
            "borrowed live entry copies the same two instance counts and geometry identity");
        fields[0]=image+Kl2NativeStartLayout::Standard.skeleton.rigidGeometryType;
        Check(World::CapturePage(image,address,proof,Kl2NativeStartLayout::Standard.skeleton)&&proof.geometry==0xa00100,
              "rigid header uses the same entry fields");
        fields[0]=0;
        Check(!World::CapturePage(image,address,proof,Kl2NativeStartLayout::Standard.skeleton),"non-mesh page rejected");
        fields[0]=image+0x79a00c;
        Check(!World::Capture(image,address,proof),"rigid vtable still uses the ordinary guarded path");
    }
}
bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<.0001f;}
bool Near(const CameraPose& a,const CameraPose& b) {
    return Near(a.position,b.position)&&Near(a.basis.forward,b.basis.forward)&&
        Near(a.basis.up,b.basis.up)&&Near(a.basis.right,b.basis.right);
}
CameraPose Pose(float yaw,float pitch,Vec3 position) {
    const Quat y{0,std::sin(yaw/2),0,std::cos(yaw/2)},p{std::sin(pitch/2),0,0,std::cos(pitch/2)};
    const auto q=Multiply(y,p);CameraPose pose;
    pose.basis={Rotate(q,pose.basis.forward),Rotate(q,pose.basis.up),Rotate(q,pose.basis.right)};
    pose.position=position;return pose;
}
struct Memory {
    std::map<std::uintptr_t,std::uint8_t> bytes;
    template<class T> void Put(std::uintptr_t address,const T& value) {
        const auto* source=reinterpret_cast<const std::uint8_t*>(&value);
        for(unsigned i=0;i<sizeof(value);++i)bytes[address+i]=source[i];
    }
    bool Read(std::uintptr_t address,void* value,std::size_t size) const {
        auto* destination=static_cast<std::uint8_t*>(value);
        for(std::size_t i=0;i<size;++i) {
            const auto found=bytes.find(address+i);
            if(found==bytes.end())return false;
            destination[i]=found->second;
        }
        return true;
    }
};
void OwnershipChecks() {
    Memory memory;
    constexpr std::uintptr_t image=0x400000,data=0x220000,player=0x230000;
    constexpr std::uint32_t weapon=0x240000,geometry=0x250000,child=0x260000,weaponVt=0x270000;
    memory.Put(image+Ownership::kLocalGameDataRva,std::uint32_t(data));
    memory.Put(data,std::uint32_t(image+Ownership::kGameDataVtableRva));
    memory.Put(data+0x898,std::int8_t{3});
    memory.Put(data+0x828+3*4,std::uint32_t(player));
    memory.Put(player,std::uint32_t(image+Ownership::kPlayerVtableRva));
    memory.Put(weapon,weaponVt);
    memory.Put(weaponVt+Ownership::kTargetSetterSlot,std::uint32_t(image+Ownership::kTargetSetterRva));
    memory.Put(weapon+4,geometry);memory.Put(geometry+0x60,weapon);memory.Put(geometry+0x50,std::uint32_t{0});
    for(unsigned side=0;side<2;++side) {
        const auto hand=player+Ownership::kHandOffset[side];
        memory.Put(hand,std::uint32_t(image+Ownership::kHandVtableRva));
        memory.Put(hand+0x60,weapon);memory.Put(hand+0x64,std::uint8_t{1});
        // Values from KL2 model setup and the live equipped-item capture.
        // Keep the fixture independent of the implementation constants: using
        // kHeldAttacherRole here would reproduce the original 20/25 mistake.
        memory.Put(hand+0x68,std::uint32_t(side?31:32));
    }
    auto read=[&](std::uintptr_t address,void* value,std::size_t size){return memory.Read(address,value,size);};
    std::uintptr_t current=0;
    Check(Ownership::CurrentPlayer(image,read,current)&&current==player,"native signed local slot resolves exact current actor");
    Check(Ownership::HeldBy(image,player,weapon,0,read),"native left attacher role32 carries direct held firearm");
    Check(Ownership::HeldBy(image,player,weapon,1,read),"native right attacher role31 carries direct held firearm");
    Check(!Ownership::HeldBy(image,player,weapon,2,read),"invalid hand side cannot read beyond actor");
    {
        Memory render=memory;
        const auto hand=player+Ownership::kHandOffset[1];
        for(unsigned i=0;i<0x6C;++i)render.bytes.try_emplace(hand+i,0);
        unsigned reads=0;
        const auto renderRead=[&](auto address,auto* value,auto size){++reads;return render.Read(address,value,size);};
        Check(Ownership::HeldByWindow(image,player,weapon,1,renderRead)&&reads==5,
              "render window proves hand, virtual setter and exact geometry in five reads");
        render.Put(hand+0x64,std::uint32_t{0x01000000});
        Check(!Ownership::HeldByWindow(image,player,weapon,1,renderRead),"unrelated hand padding cannot enable a disabled item");
        render.Put(hand+0x64,std::uint8_t{1});
        render.Put(hand+0x68,std::uint32_t{25});
        Check(!Ownership::HeldByWindow(image,player,weapon,1,renderRead),"render window rejects changed attachment role");
        render.Put(hand+0x68,std::uint32_t{31});
        render.Put(geometry+0x60,std::uint32_t(player));
        Check(!Ownership::HeldByWindow(image,player,weapon,1,renderRead),"render window rejects lost live geometry backlink");
        Check(Ownership::HeldByWindow(image,player,weapon,1,read),"unreadable hand padding falls back to narrow ownership proof");
    }
    Ownership::Held held;
    const auto untouched=memory.bytes;
    Check(Ownership::Capture(image,read,held)&&held.player==player&&held.weapon[0]==weapon&&held.weapon[1]==weapon,
          "two native hand references capture one long gun without guessing inventory");
    Check(memory.bytes==untouched,"all ownership reads preserve native game memory");
    memory.Put(child+0x60,std::uint32_t{0});memory.Put(child+0x50,geometry);
    std::uintptr_t owner=0;unsigned side=0;
    Check(Ownership::MeshOwner(image,held,geometry,read,owner,side)&&owner==weapon&&side==1,
          "shared held gun root prefers the native right wrist");
    Check(Ownership::MeshOwner(image,held,child,read,owner,side)&&owner==weapon&&side==1,
          "authored rigid child mesh resolves its exact parent firearm root");
    {
        Memory scene=memory;
        for(auto node:{child,geometry})for(unsigned n=0;n<20;++n)scene.bytes.try_emplace(node+0x50+n,0);
        NativeGeometryKL2::Prefix prefix(5);
        std::uint32_t parent=0;
        auto live=[&](auto p,void* dst,std::size_t bytes){return scene.Read(p,dst,bytes);};
        Check(prefix.Capture(child,parent,live)&&parent==geometry&&prefix.Capture(geometry,parent,live),
              "head walk can read both links of an actual held child");
        Check(!prefix.Excludes(child,geometry,5)&&!prefix.Excludes(child,child,5)&&
              !prefix.Excludes(child,child+16,6)&&!prefix.Excludes(child+4,child+16,5),
              "draw prefix cannot reject an ancestor, a new frame or another mesh");
        NativeGeometryKL2::Prefix complete(6);
        complete.nodes[0]={child,0,0};complete.count=1;
        Check(complete.Excludes(child,geometry,6),"completed unrelated path skips repeated portable and stowed checks");
        complete.Discard();
        Check(!complete.Excludes(child,geometry,6),"unreadable path keeps the ownership fallback");
        NativeGeometryKL2::Prefix pathToRoot(7);
        pathToRoot.Complete(child,live);
        Check(pathToRoot.count>=2&&!pathToRoot.Excludes(child,geometry,7),"portable root stays eligible after completing the path");
        NativeGeometryKL2::Prefix::DrawLinks links;
        NativeGeometryKL2::Prefix fresh(23),same(23),next(24);
        fresh.Complete(child,live,&links);
        unsigned misses=0;
        auto missing=[&](auto,void*,std::size_t){++misses;return false;};
        same.Complete(child,missing,&links);
        Check(!misses&&same.count==fresh.count&&!same.Excludes(child,geometry,23),"same draw can share topology but not reject a live ancestor");
        next.Complete(child,missing,&links);
        Check(misses==1&&!next.usable,"cached parents expire with the draw");
        NativeGeometryKL2::Prefix circular(7);
        circular.Complete(child,[&](auto,void* dst,std::size_t size){
            std::memset(dst,0,size);
            const auto loop=std::uint32_t(child);
            std::memcpy(dst,&loop,sizeof(loop));return true;
        });
        Check(!circular.usable&&!circular.Excludes(child,geometry,7),"a cyclic chain has no ownership proof");
        auto match=[&](){return Ownership::MeshOwner(image,held,child,live,owner,side,nullptr,5,false,Ownership::Layout::Standard,&prefix);};
        Check(match()&&owner==weapon&&side==1,"held child keeps live right wrist proof");
        scene.Put(child+0x50,std::uint32_t{0});
        Check(!match(),"detached child cannot borrow a stale positive path");
        scene.Put(child+0x50,geometry);
        scene.Put(player+Ownership::kHandOffset[1]+0x64,std::uint8_t{0});
        Check(match()&&side==0,"live ownership change selects the other hand");
        scene.Put(geometry+0x60,std::uint32_t{0});
        Check(!match(),"live owner removal invalidates prefix");
    }
    memory.Put(child+0x50,child);
    Check(!Ownership::MeshOwner(image,held,child,read,owner,side),"cyclic unrelated geometry chain rejected");
    memory.Put(child+0x60,weapon);memory.Put(child+0x50,std::uint32_t{0});
    Check(!Ownership::MeshOwner(image,held,child,read,owner,side),"owner pointer alone cannot impersonate the firearm root");
    memory.bytes=untouched;
    const auto right=player+Ownership::kHandOffset[1],left=player+Ownership::kHandOffset[0];
    memory.Put(right+0x64,std::uint8_t{0});
    Check(!Ownership::HeldBy(image,player,weapon,1,read),"disabled right hand rejects cached held item");
    Check(Ownership::MeshOwner(image,held,geometry,read,owner,side)&&side==0,"left-only held item uses its actual wrist");
    memory.Put(left+0x60,std::uint32_t{0});
    Check(!Ownership::MeshOwner(image,held,geometry,read,owner,side),"drop immediately retires both cached item owners");
    // Reproduce the actual failing session: left item absent, right item
    // enabled, right attachment role31, exact firearm virtual and backlink.
    memory.bytes=untouched;memory.Put(left+0x60,std::uint32_t{0});memory.Put(left+0x64,std::uint8_t{0});
    Check(Ownership::Capture(image,read,held)&&held.weapon[0]==0&&held.weapon[1]==weapon,
          "live KL2 right-only role31 firearm is captured with empty left hand");
    Check(Ownership::MeshOwner(image,held,geometry,read,owner,side)&&owner==weapon&&side==1,
          "live right-only firearm root reaches the right wrist remap");
    memory.Put(right+0x68,std::uint32_t{25});
    Check(!Ownership::HeldBy(image,player,weapon,1,read),"constructor RIGHT_HAND wrist role25 is not the equipped attacher role");
    Check(!Ownership::MeshOwner(image,held,geometry,read,owner,side),"cached ownership cannot bypass an attachment-role change");
    memory.bytes=untouched;memory.Put(left+0x68,std::uint32_t{20});
    Check(!Ownership::HeldBy(image,player,weapon,0,read),"constructor LEFT_HAND wrist role20 is not the equipped attacher role");
    memory.bytes=untouched;memory.Put(left+0x68,std::uint32_t{31});memory.Put(right+0x68,std::uint32_t{32});
    Check(!Ownership::HeldBy(image,player,weapon,0,read)&&!Ownership::HeldBy(image,player,weapon,1,read),
          "opposite-side attachment roles cannot authorize a firearm");
    memory.bytes=untouched;memory.Put(right+0x68,std::uint32_t{36});
    Check(!Ownership::HeldBy(image,player,weapon,1,read),"head attachment role cannot authorize a held firearm");
    memory.bytes=untouched;memory.Put(weaponVt+Ownership::kTargetSetterSlot,std::uint32_t{0x123456});
    Check(!Ownership::Firearm(image,weapon,read)&&!Ownership::HeldBy(image,player,weapon,0,read),
          "non-firearm held items never enter native firearm hooks");
    memory.bytes=untouched;memory.Put(geometry+0x60,std::uint32_t(player));
    Check(!Ownership::HeldBy(image,player,weapon,0,read),"weapon geometry backlink must identify exact held weapon");
    memory.bytes=untouched;memory.Put(data+0x898,std::int8_t{-1});
    current=0xabcdef;
    Check(!Ownership::CurrentPlayer(image,read,current)&&current==0xabcdef,"missing local slot preserves output");
    memory.Put(data+0x898,std::int8_t{28});
    Check(!Ownership::CurrentPlayer(image,read,current),"index beyond embedded actor table rejected");
    memory.Put(data+0x898,std::int8_t{-128});
    Check(!Ownership::CurrentPlayer(image,read,current),"negative sign-extended actor index rejected");
    memory.bytes=untouched;memory.Put(player,std::uint32_t{0x123456});
    Check(!Ownership::CurrentPlayer(image,read,current),"NPC or stale player vtable cannot inherit controller weapon");
    Check(!Ownership::Address(0xfffffff0u,0x100)&&!Ownership::Address(0,4),"x86 address bounds protect all native pointer reads");
}
void MeshEntryChecks(){
    Memory memory;constexpr std::uintptr_t image=0x400000,entry=0x800000;
    std::uint32_t native[103]{};native[0]=image+0x799FD0;native[87]=3;native[88]=4;native[102]=0x910000;
    memory.Put(entry,native);const auto original=memory.bytes;unsigned calls=0;
    auto read=[&](std::uintptr_t at,void* out,std::size_t size){++calls;return memory.Read(at,out,size);};
    Ownership::MeshEntry proof;bool recognized=false;
    Check(Ownership::CaptureMeshEntry(image,entry,read,proof,recognized)&&recognized&&proof.instances[0]==3&&proof.instances[1]==4&&proof.geometry==0x910000,
          "one entry snapshot recovers independent native 15C/160/198 wire fields");
    Check(calls==1&&memory.bytes==original,"one bounded read preserves all native memory");
    calls=0;auto narrow=[&](std::uintptr_t at,void* out,std::size_t size){++calls;return size<=64&&memory.Read(at,out,size);};
    Ownership::MeshEntry fallback;
    Check(Ownership::CaptureMeshEntry(image,entry,narrow,fallback,recognized)&&recognized&&fallback.geometry==proof.geometry&&fallback.instances[0]==proof.instances[0]&&fallback.instances[1]==proof.instances[1],
          "unreadable full window retains exact narrow-read behavior");
    Check(calls==3,"fallback tries full window then original vtable and tail reads");
    for(unsigned vt:{0x799ED4u,0x799F94u,0x799FD0u,0x79A00Cu}){memory.Put(entry,std::uint32_t(image+vt));Check(Ownership::CaptureMeshEntry(image,entry,read,proof,recognized),"all four qualified native entry types supported");}
    memory.Put(entry,std::uint32_t(image+0x799FD1));
    Check(!Ownership::CaptureMeshEntry(image,entry,read,proof,recognized)&&!recognized,"nearby unqualified vtable never grants entry proof");
    memory.Put(entry,std::uint32_t(image+0x799FD0));memory.Put(entry+0x198,std::uint32_t{0});proof.geometry=0xabcdef;
    Check(!Ownership::CaptureMeshEntry(image,entry,read,proof,recognized)&&recognized&&proof.geometry==0xabcdef,"missing geometry preserves output and recognized entry semantics");
    Check(!Ownership::CaptureMeshEntry(image,0xfffffff0u,read,proof,recognized)&&!recognized,"wrapped x86 window cannot authorize a mesh");
}
void MeshEntryWindowChecks(){
    constexpr std::uintptr_t image=0x400000,derived=0x800000,inlineEntry=derived+0xC0;
    Memory memory;std::uint8_t region[604]{};memory.Put(derived,region);
    const auto fields=[&](std::uintptr_t entry,std::uint32_t vtable,std::uint32_t geometry){
        memory.Put(entry,vtable);memory.Put(entry+0x15C,std::uint32_t{3});memory.Put(entry+0x160,std::uint32_t{4});memory.Put(entry+0x198,geometry);
    };
    struct Result {bool valid=false,inlineRecognized=false;std::uintptr_t entry=0;Ownership::MeshEntry mesh{{71,72},73};};
    const auto same=[](const Result& a,const Result& b){return a.valid==b.valid&&a.inlineRecognized==b.inlineRecognized&&a.entry==b.entry&&
        a.mesh.instances[0]==b.mesh.instances[0]&&a.mesh.instances[1]==b.mesh.instances[1]&&a.mesh.geometry==b.mesh.geometry;};
    // The production route tries the inline hypothesis first. A recognized
    // inline entry can never fall through to an unrelated rigid hypothesis.
    // The second address accepts ONLY BonesRigid, not all four entry classes.
    const auto select=[&](std::uintptr_t first,bool combined,auto raw){
        Ownership::MeshEntryWindow window(first);Result result;
        const auto read=[&](std::uintptr_t at,void* output,std::size_t size){return combined?window.Read(at,output,size,raw):raw(at,output,size);};
        if(Ownership::CaptureMeshEntry(image,first,read,result.mesh,result.inlineRecognized)){
            result.valid=true;result.entry=first;return result;
        }
        if(result.inlineRecognized||first<0x10000+0xC0)return result;
        std::uint32_t vt=0;const auto second=first-0xC0;
        bool ignored=false;
        if(Ownership::Read(second,vt,read)&&vt==image+0x79A00C&&
           Ownership::CaptureMeshEntry(image,second,read,result.mesh,ignored)){
            result.valid=true;result.entry=second;
        }
        return result;
    };
    std::vector<std::pair<std::uintptr_t,std::size_t>> calls;
    bool failCombined=false,narrowOnly=false;
    const auto read=[&](std::uintptr_t at,void* output,std::size_t size){
        calls.push_back({at,size});
        if((failCombined&&size==Ownership::MeshEntryWindow::Bytes)||(narrowOnly&&size>64)){
            // A failed self-RPM may have already overwritten a destination.
            if(output&&size)std::memset(output,0xA5,size/2);return false;
        }
        return memory.Read(at,output,size);
    };
    Check(Ownership::MeshEntryWindow::Bytes==604&&sizeof(Ownership::MeshEntryWindow)<=624,
          "combined entry storage has a fixed small stack footprint and no allocator");
    {Ownership::MeshEntryWindow lazy(inlineEntry);Check(calls.empty(),"creating an invocation-local window is read-free for negative cache hits");}
    for(unsigned first:{0x799ED4u,0x799F94u,0x799FD0u,0x79A00Cu,0x799FD1u,0u})
        for(unsigned second:{0x799ED4u,0x799F94u,0x799FD0u,0x79A00Cu,0x799FD1u,0u}){
            fields(inlineEntry,image+first,0x910000);fields(derived,image+second,0x920000);
            const auto untouched=memory.bytes;calls.clear();const auto old=select(inlineEntry,false,read);const auto oldCalls=calls.size();
            calls.clear();const auto fast=select(inlineEntry,true,read);
            Check(same(old,fast)&&memory.bytes==untouched,"combined and original entry selection agree for every valid/invalid type combination without native writes");
            Check(calls.size()==1&&calls[0].first==derived&&calls[0].second==604,
                  "both entry hypotheses use one complete604-byte self-read");
            const bool firstValid=Ownership::MeshEntryType(image,image+first);
            Check(fast.valid==(firstValid||second==0x79A00C)&&
                  (!fast.valid||fast.entry==(firstValid?inlineEntry:derived)),"derived fallback remains BonesRigid-only and cannot override a recognized inline entry");
            Check(oldCalls==(firstValid?1u:second==0x79A00C?3u:2u),"one combined read replaces the previous one/two/three-read type route");
        }
    fields(inlineEntry,image+0x799FD0,0);fields(derived,image+0x79A00C,0x920000);
    calls.clear();const auto missing=select(inlineEntry,true,read);
    Check(!missing.valid&&missing.inlineRecognized&&missing.mesh.geometry==73&&calls.size()==1,
          "recognized entry with missing geometry preserves output and never authorizes the second hypothesis");
    fields(inlineEntry,image+0x799FD1,0x910000);
    // Only bytes irrelevant to either narrow proof are unreadable. A merged
    // read and the rigid full window fail, but original vtable/tail succeed.
    memory.bytes.erase(derived+0x70);calls.clear();const auto oldGap=select(inlineEntry,false,read);const auto oldGapCalls=calls.size();
    calls.clear();const auto combinedGap=select(inlineEntry,true,read);
    unsigned mergedAttempts=0;for(const auto& call:calls)if(call.second==604)++mergedAttempts;
    Check(oldGap.valid&&same(oldGap,combinedGap)&&calls.size()==oldGapCalls+1&&mergedAttempts==1,
          "an unreadable gap preserves exact original narrow fallback after one failed merged attempt");
    memory.Put(derived+0x70,std::uint8_t{0});failCombined=true;
    calls.clear();const auto oldPartial=select(inlineEntry,false,read);const auto oldPartialCalls=calls.size();
    calls.clear();const auto partial=select(inlineEntry,true,read);mergedAttempts=0;for(const auto& call:calls)if(call.second==604)++mergedAttempts;
    Check(same(oldPartial,partial)&&partial.valid&&calls.size()==oldPartialCalls+1&&mergedAttempts==1,
          "partial merged destination bytes are never used and the second hypothesis does not retry the failed window");
    narrowOnly=true;calls.clear();const auto oldNarrow=select(inlineEntry,false,read);const auto oldNarrowCalls=calls.size();
    calls.clear();const auto fastNarrow=select(inlineEntry,true,read);
    Check(same(oldNarrow,fastNarrow)&&fastNarrow.valid&&calls.size()==oldNarrowCalls+1,
          "unreadable full windows retain the old recognized/vtable/tail narrow-reader behavior");
    narrowOnly=false;failCombined=false;
    for(const auto unavailable:{derived,derived+0x15C,derived+0x160,derived+0x198,inlineEntry}){
        const auto original=memory.bytes;memory.bytes.erase(unavailable);
        calls.clear();const auto old=select(inlineEntry,false,read);calls.clear();const auto fast=select(inlineEntry,true,read);
        Check(same(old,fast),"unavailable required fields have the same rejection/output semantics through combined fallback");memory.bytes=original;
    }
    fields(inlineEntry,image+0x799FD0,0x930000);const auto previous=select(inlineEntry,true,read);
    fields(inlineEntry,image+0x799FD0,0x940000);calls.clear();const auto replaced=select(inlineEntry,true,read);
    Check(previous.valid&&previous.mesh.geometry==0x930000&&replaced.valid&&replaced.mesh.geometry==0x940000&&calls.size()==1,
          "a second Mesh invocation rereads a changed native object rather than retaining the previous window");
    // The inline candidate remains valid at the lowest allowed address, even
    // when the unused preceding rigid hypothesis lies below the read bound.
    Memory edge;std::uint32_t entry[103]{};entry[0]=image+0x799FD0;entry[87]=3;entry[88]=4;entry[102]=0x950000;edge.Put(0x10000,entry);
    unsigned edgeCalls=0;auto edgeRead=[&](std::uintptr_t at,void* output,std::size_t size){++edgeCalls;return edge.Read(at,output,size);};
    const auto edgeResult=select(0x10000,true,edgeRead);
    Check(edgeResult.valid&&edgeResult.mesh.geometry==0x950000&&edgeCalls==1,
          "invalid preceding envelope does not block a readable original inline entry at the x86 lower bound");
    for(const auto first:{std::uintptr_t{0},std::uintptr_t{0x10},std::uintptr_t{0xfffffff0u}}){
        calls.clear();const auto old=select(first,false,read);calls.clear();const auto fast=select(first,true,read);
        Check(same(old,fast)&&!fast.valid,"invalid and overflowing entry hypotheses preserve original rejection");
    }
    const auto untouched=memory.bytes;Ownership::MeshEntryWindow scoped(inlineEntry);
    calls.clear();std::uint32_t vtable=0;
    Check(scoped.Read(inlineEntry,&vtable,sizeof(vtable),read)&&vtable==image+0x799FD0&&calls.size()==1&&calls[0].second==4,
          "an unarmed four-byte type probe stays one fresh narrow read after an earlier frame gate");
    calls.clear();Ownership::MeshEntry selected;bool recognized=false;
    const auto entryRead=[&](std::uintptr_t at,void* output,std::size_t size){return scoped.Read(at,output,size,read);};
    Check(Ownership::CaptureMeshEntry(image,inlineEntry,entryRead,selected,recognized)&&recognized&&calls.size()==1&&calls[0].second==604,
          "only an actual full entry request initializes the lazy combined snapshot");
    Check(scoped.Read(derived,&vtable,sizeof(vtable),read)&&vtable==image+0x79A00C&&calls.size()==1,
          "the later rigid type probe reuses the same initialized per-call snapshot");
    constexpr std::uintptr_t elsewhere=0xA00000;memory.Put(elsewhere,std::uint32_t{17});std::uint32_t value=0;
    Check(scoped.Read(elsewhere,&value,sizeof(value),read)&&value==17,"unrelated ownership fields always use the original fresh reader");
    memory.Put(elsewhere,std::uint32_t{19});
    Check(scoped.Read(elsewhere,&value,sizeof(value),read)&&value==19&&calls.size()==3,
          "an entry window never caches unrelated ownership reads");
    memory.bytes=untouched;
}
void SharedLinkChecks(){
    namespace Head=NativeHeadKL2Ownership;
    Memory memory;
    constexpr std::uintptr_t child=0x220000,parent=0x230000;
    std::uint32_t links[5]={parent,0,0,0,0};memory.Put(child+0x50,links);
    links[0]=0;memory.Put(parent+0x50,links);
    Head::Snapshot head;head.count=1;head.records[0].role=7;head.records[0].geometry=0x250000;
    Head::Match match;Head::Reject reason{};
    unsigned reads=0;
    auto read=[&](auto at,void* dst,std::size_t bytes){++reads;return memory.Read(at,dst,bytes);};
    NativeGeometryKL2::Prefix path(7);
    Check(!Head::Resolve(head,child,read,match,reason,nullptr,7,&path)&&reason==Head::Reject::Geometry&&reads==2,
          "head traversal reads two bounded geometry windows");
    Ownership::Held held;held.player=0x270000;held.weapon[0]=0x280000;
    std::uintptr_t owner=0;unsigned side=0;
    auto check=[&](unsigned generation){
        return Ownership::MeshOwner(0x400000,held,child,read,owner,side,nullptr,generation,false,Ownership::Layout::Standard,&path);
    };
    Check(!check(7)&&reads==2,"unrelated gun traversal needs no additional process reads");
    Check(!check(8)&&reads==4,"different generation reads both records again");
    Check(!path.At(0,parent,7)&&!path.At(1,child,7)&&!path.At(0,child,0),"exact depth and active generation required");
    memory.bytes.erase(parent+0x55);reads=0;
    NativeGeometryKL2::Prefix narrow(7);
    Check(!Head::Resolve(head,child,read,match,reason,nullptr,7,&narrow)&&reason==Head::Reject::Geometry&&reads==3&&narrow.count==0,
          "a short read discards the prefix and preserves the narrow head lookup");
    memory.Put(parent+0x50,std::uint32_t(child));
    Check(!Head::Resolve(head,child,read,match,reason,nullptr,7,&narrow)&&reason==Head::Reject::Hierarchy,
          "invalid hierarchy still rejected after short read");
}
void HierarchyCacheChecks() {
    Memory memory;constexpr std::uintptr_t image=0x400000,root=0x300000;
    Ownership::Held held;held.player=0x230000;held.weapon[1]=0x240000;
    // Independent scene meshes share four parent GROUPs, as in the actual
    // native render hierarchy; compare complete uncached/cached outcomes.
    for(unsigned n=0;n<200;++n){std::uint32_t links[5]{};links[0]=root+3*0x100;memory.Put(0x500000+n*0x100+0x50,links);}
    // Parent link window is at geometry+50 too.
    for(unsigned n=0;n<4;++n){std::uint32_t links[5]{};links[0]=n?root+(n-1)*0x100:0;memory.Put(root+n*0x100+0x50,links);}
    unsigned reads=0;const auto reader=[&](std::uintptr_t at,void* out,std::size_t size){++reads;return memory.Read(at,out,size);};
    std::uintptr_t owner=0;unsigned side=0;Ownership::NegativeMeshCache negatives;
    for(unsigned n=0;n<200;++n)Check(!Ownership::MeshOwner(image,held,0x500000+n*0x100,reader,owner,side),"uncached scene siblings remain unowned");
    const auto baseline=reads;reads=0;
    for(unsigned n=0;n<200;++n)Check(!Ownership::MeshOwner(image,held,0x500000+n*0x100,reader,owner,side,&negatives,1),"cached scene siblings remain unowned");
    Check(reads<baseline/3,"shared ancestor negatives remove over two thirds of reader calls");
    Check(!negatives.Contains(root,2,held),"new GPU generation cannot inherit ancestor rejection");
    auto changed=held;changed.weapon[1]++;Check(!negatives.Contains(root,1,changed),"held-item change retires ancestor negatives");
    changed=held;changed.player++;Check(!negatives.Contains(root,1,changed),"actor change retires ancestor negatives");
    constexpr std::uintptr_t cycle=0x800000,missing=0x810000;
    std::uint32_t links[5]{};links[0]=cycle;memory.Put(cycle+0x50,links);
    Check(!Ownership::MeshOwner(image,held,cycle,reader,owner,side,&negatives,1)&&!negatives.Contains(cycle,1,held),"cycle cannot seed negative ancestry");
    Check(!Ownership::MeshOwner(image,held,missing,reader,owner,side,&negatives,1)&&!negatives.Contains(missing,1,held),"failed read cannot seed negative ancestry");
    links[0]=0;links[4]=static_cast<std::uint32_t>(held.weapon[1]);memory.Put(missing+0x50,links);
    Check(!Ownership::MeshOwner(image,held,missing,reader,owner,side,&negatives,1)&&!negatives.Contains(missing,1,held),"potential held owner still requires fresh root/hand proof");
}
void SpreadChecks() {
    namespace Spread=NativeWeaponSpreadKL2;
    const auto bits=[](float value){std::uint32_t word;std::memcpy(&word,&value,4);return word;};
    const auto angle=[](std::uint32_t word){float value;std::memcpy(&value,&word,4);return value;};
    for(unsigned category=0;category<=24;++category){
        const bool allowed=category<=4||(category>=15&&category<=17);
        float previous=0;
        for(float native:{.01f,.1f,1.f,2.f,5.f,8.f,16.f,90.f}){
            auto one=bits(native),two=one;
            Check(Spread::Reduce(one,category,false)==allowed&&Spread::Reduce(two,category,true)==allowed,
                "only pistols, revolvers, SMGs, machine guns and rifles use the reduced cone");
            if(!allowed){
                Check(one==bits(native)&&two==one,"pump, shotgun, launchers and unrecognized families keep exact native spread");
                continue;
            }
            Check(angle(one)>previous&&angle(one)<native,"burst spread keeps increasing without reaching the native angle");
            Check(angle(two)>0&&std::fabs(angle(two)-.7f*angle(one))<.00001f,"proved support further tightens spread without eliminating it");
            if(category==2){
                auto rifle=bits(native);Spread::Reduce(rifle,4,false);
                Check(angle(one)<angle(rifle)&&angle(one)<1.25f,"SMG sustained burst remains under 1.25 degrees");
                auto shortAk=bits(native),longAk=bits(native);
                Spread::Reduce(shortAk,4,false,0,29);Spread::Reduce(longAk,4,false,0,32);
                Check(shortAk==one&&longAk==rifle,"Zastava M85 uses compact spread while AK74 retains rifle spread");
                auto braced=bits(native),loose=bits(native);
                Spread::Reduce(braced,2,true,1);Spread::Reduce(loose,2,false,1);
                Check(angle(braced)>0&&angle(braced)<angle(two)&&loose==one,"only actual supported contact earns stock accuracy");
            }
            previous=angle(one);
        }
    }
    for(std::uint32_t word:{bits(0.f),bits(-1.f),bits(91.f),0x7fc00042u,0x7f800000u}){
        const auto old=word;
        Check(!Spread::Reduce(word,2,true)&&old==word,"preserve zero, invalid and implausible angles bit for bit");
    }
}
void ShotSourceChecks() {
    Memory memory;
    constexpr std::uint32_t image=0x400000,weapon=0x240000,root=0x250000,model=0x260000;
    constexpr std::uint32_t marker=0x270000,markerGeometry=0x280000;
    // Encode the independently disassembled KL2 contract literally. KL1's
    // Fire slot344, template+C0 and muzzle+150 must all fail these fixtures.
    memory.Put(weapon,std::uint32_t(image+0x7C042C));
    memory.Put(image+0x7C042C+0x2CC,std::uint32_t(image+0x136DC0));
    memory.Put(image+0x7C042C+0x340,std::uint32_t(image+0x0CB7A0));
    memory.Put(image+0x7C042C+0x254,std::uint32_t(image+0x3CB080));
    memory.Put(weapon+4,root);memory.Put(root+0x60,weapon);
    memory.Put(weapon+0xC4,model);memory.Put(model,std::uint32_t(image+0x7BF61C));
    memory.Put(model+0x1A4,marker);memory.Put(marker+4,markerGeometry);memory.Put(markerGeometry+0x60,marker);
    const auto original=memory.bytes;
    auto read=[&](std::uintptr_t at,void* output,std::size_t size){return memory.Read(at,output,size);};
    Ownership::ShotSource source;
    Check(Ownership::CaptureShotSource(image,weapon,read,source)&&source.root==root&&source.markerGeometry==markerGeometry,
          "KL2 FF Fire resolves exact native template muzzle marker");
    Check(memory.bytes==original,"shot source inspection cannot write native data");
    {
        constexpr std::uint32_t data=0x220000,player=0x230000;
        memory.Put(image+Ownership::kLocalGameDataRva,data);
        memory.Put(data,image+Ownership::kGameDataVtableRva);
        memory.Put(data+0x898,std::int8_t{0});memory.Put(data+0x828,player);
        memory.Put(player,image+Ownership::kPlayerVtableRva);memory.Put(model+0xac,2u);
        for(unsigned hand:{0u,1u}){
            const auto slot=player+Ownership::kHandOffset[hand];
            memory.Put(slot,image+Ownership::kHandVtableRva);memory.Put(slot+0x60,weapon);
            memory.Put(slot+0x64,std::uint8_t{1});memory.Put(slot+0x68,Ownership::kHeldAttacherRole[hand]);
            std::uint32_t category=UINT32_MAX;
            const auto owned=[&](unsigned target,unsigned actualModel){
                return NativeWeaponSpreadKL2::OwnedCategory(image,player,weapon,hand,source,target,actualModel,read,category);
            };
            Check(owned(weapon+0xc8,model)&&category==2,"current local SMG binds to either native hand");
            Check(!owned(weapon+0xcc,model)&&!owned(weapon+0xc8,model+4),"other target or model cannot inherit the modifier");
            const auto ownedBytes=memory.bytes;
            for(auto address:{data+0x828,slot+0x60,slot+0x64,weapon+0xc4,model+0x1a4,model+0xac}){
                memory.bytes.erase(address);
                Check(!owned(weapon+0xc8,model),"lost player, hand, source or category leaves the native shot unchanged");
                memory.bytes=ownedBytes;
            }
            memory.Put(slot+0x60,0u);
        }
        memory.bytes=original;
    }
    for(auto address:{std::uintptr_t(root+0x60),std::uintptr_t(markerGeometry+0x60),
                     std::uintptr_t(image+0x7C042C+0x340),std::uintptr_t(image+0x7C042C+0x254),
                     std::uintptr_t(weapon+0xC4),std::uintptr_t(model+0x1A4)}) {
        memory.bytes=original;memory.Put(address,std::uint32_t{0});
        const Ownership::ShotSource sentinel{0xabcdef,0x123456};source=sentinel;
        Check(!Ownership::CaptureShotSource(image,weapon,read,source)&&source.root==sentinel.root&&
              source.markerGeometry==sentinel.markerGeometry,"missing/replaced shot relationship preserves outputs");
    }
    memory.bytes=original;memory.Put(model,std::uint32_t{image+0x7A3E6C});
    Check(!Ownership::CaptureShotSource(image,weapon,read,source),"a firearm instance cannot impersonate its template");
    memory.bytes=original;memory.Put(weapon,std::uint32_t(image+0x7A3E6C));
    memory.Put(image+0x7A3E6C+0x2CC,std::uint32_t(image+0x136DC0));
    memory.Put(image+0x7A3E6C+0x340,std::uint32_t(image+0x355A60));
    memory.Put(image+0x7A3E6C+0x254,std::uint32_t(image+0x3CB080));
    memory.Put(model,std::uint32_t(image+0x7A4CE4));
    Check(Ownership::CaptureShotSource(image,weapon,read,source),"KL2 base Fire uses independently validated base template");
}
void ShotSourceWindowChecks() {
    constexpr std::uint32_t image=0x400000,weapon=0x240000,root=0x250000,model=0x260000;
    constexpr std::uint32_t marker=0x270000,geometry=0x280000;
    const Ownership::ShotSource sentinel{0x111111,0x222222,0x333333,0x444444};
    const Ownership::ShotSource expectedSource{root,geometry,model,marker};
    const auto same=[](const Ownership::ShotSource& a,const Ownership::ShotSource& b){
        return a.root==b.root&&a.markerGeometry==b.markerGeometry&&a.model==b.model&&a.marker==b.marker;
    };
    for(bool ff:{false,true})for(bool ffTemplate:{false,true}) {
        Memory memory;const std::uint32_t vt=image+(ff?0x7C042C:0x7A3E6C);
        std::uint32_t instance[0xC8/4]{},functions[(0x344-0x254)/4]{},modelFields[0x1A8/4]{};
        instance[0]=vt;instance[1]=root;instance[0xC4/4]=model;
        functions[0]=image+0x3CB080;functions[(0x2CC-0x254)/4]=image+0x136DC0;
        functions[(0x340-0x254)/4]=image+(ff?0x0CB7A0:0x355A60);
        modelFields[0]=image+(ffTemplate?0x7BF61C:0x7A4CE4);modelFields[0x1A4/4]=marker;
        memory.Put(weapon,instance);memory.Put(vt+0x254,functions);memory.Put(model,modelFields);
        memory.Put(root+0x60,weapon);memory.Put(marker+4,geometry);memory.Put(geometry+0x60,marker);
        const auto original=memory.bytes;unsigned calls=0;
        auto read=[&](std::uintptr_t at,void* out,std::size_t size){++calls;return memory.Read(at,out,size);};
        Ownership::ShotSource old=sentinel,fast=sentinel;
        Check(Ownership::CaptureShotSource(image,weapon,read,old)&&calls==12,"original shot ownership oracle uses twelve narrow reads");
        calls=0;
        Check(Ownership::CaptureShotSourceWindow(image,weapon,read,fast)&&same(old,fast),"six-read snapshot equals original base/FF weapon and both accepted template families");
        Check(calls==6&&memory.bytes==original,"fresh bounded source windows halve successful reader calls without native writes");
        const std::uintptr_t fields[]={weapon,weapon+4,weapon+0xC4,vt+0x254,vt+0x2CC,vt+0x340,
            root+0x60,model,model+0x1A4,marker+4,geometry+0x60};
        for(auto at:fields){
            memory.bytes=original;memory.Put(at,std::uint32_t{0});old=sentinel;fast=sentinel;
            const bool expected=Ownership::CaptureShotSource(image,weapon,read,old);
            const bool observed=Ownership::CaptureShotSourceWindow(image,weapon,read,fast);
            Check(!expected&&observed==expected&&same(old,fast)&&same(fast,sentinel),"every positive field/backlink failure agrees with original and preserves complete output");
        }
        memory.bytes=original;
        const std::uintptr_t windows[]={weapon,vt+0x254,model};
        const unsigned expectedCalls[]={13,14,16};
        for(unsigned n=0;n<3;++n){
            calls=0;fast=sentinel;
            auto partial=[&](std::uintptr_t at,void* out,std::size_t size){
                ++calls;if(at==windows[n]&&size>4){memory.Read(at,out,4);return false;}return memory.Read(at,out,size);
            };
            Check(Ownership::CaptureShotSourceWindow(image,weapon,partial,fast)&&same(fast,expectedSource),"a partially copied full window falls back to the complete original source proof");
            Check(calls==expectedCalls[n],"window failure executes original twelve-read proof after only preceding attempts");
        }
        // Unused unreadable bytes may invalidate a whole window while all
        // original narrow fields remain readable: this must not reject a gun.
        for(auto hole:{std::uintptr_t(weapon+0x80),std::uintptr_t(vt+0x258),std::uintptr_t(model+0x100)}){
            memory.bytes=original;memory.bytes.erase(hole);old=sentinel;fast=sentinel;
            Check(Ownership::CaptureShotSource(image,weapon,read,old)&&Ownership::CaptureShotSourceWindow(image,weapon,read,fast)&&same(old,fast),"unreadable unused object bytes preserve original positive ownership through fallback");
        }
        memory.bytes=original;
        for(auto field:fields){
            memory.bytes=original;memory.bytes.erase(field);old=sentinel;fast=sentinel;
            const bool expected=Ownership::CaptureShotSource(image,weapon,read,old);
            Check(Ownership::CaptureShotSourceWindow(image,weapon,read,fast)==expected&&!expected&&same(old,fast),"each unavailable required field remains rejected by full-window and narrow fallback paths");
        }
    }
    Memory memory;auto read=[&](std::uintptr_t at,void* out,std::size_t size){return memory.Read(at,out,size);};
    for(auto at:{std::uintptr_t{0},std::uintptr_t{0xfffffff0u}}){
        Ownership::ShotSource source=sentinel;
        Check(!Ownership::CaptureShotSourceWindow(image,at,read,source)&&same(source,sentinel),"invalid/wrapped source window cannot grant ownership or mutate output");
    }
}
void TwoHandRenderedShotChecks(){
    namespace Support=NativeSupportGripKL2Math;
    const Support::Key key{1,2,3,4,5,6,7,8,9};
    const auto localPose=[](float yaw,float pitch,Vec3 position){
        const Quat y{0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)},p{std::sin(pitch*.5f),0,0,std::cos(pitch*.5f)};
        const auto q=Multiply(y,p);
        return CameraPose{{Rotate(q,{0,0,1}),Rotate(q,{0,1,0}),Rotate(q,{1,0,0})},position};
    };
    for(float units:{50.f,100.f,200.f})for(bool positiveMarker:{false,true}){
        const auto physicalGun=Pose(.25f,-.2f,{2*units,1.4f*units,-3*units});
        const auto supportSocket=localPose(.2f,.1f,{.35f*units,.04f*units,-.03f*units});
        const auto stableGrip=localPose(.1f,.04f,{.045f*units,-.025f*units,.01f*units});
        const auto child=localPose(-.2f,.1f,{.03f*units,.015f*units,.1f*units});
        const auto marker=localPose(positiveMarker?0.f:3.14159265358979323846f,0,{.48f*units,0,0});
        auto physicalSupport=NativeWeaponKL2Math::ToWorld(physicalGun,supportSocket);
        Support::State state;state.valid=state.pressed=state.held=true;state.key=key;state.tick=1000;
        state.units=units;state.socket=supportSocket;state.weight=1;
        CameraPose gun,support;
        Check(Support::AimedTargets(state,key,supportSocket,physicalGun,physicalSupport,units,1016,1,1,true,false,gun,support),
            "held two-hand transform feeds existing rendered native firearm pipeline");
        const auto firstGun=gun;physicalSupport.position.y+=.15f*units;
        Check(Support::AimedTargets(state,key,supportSocket,physicalGun,physicalSupport,units,1032,2,1,true,false,gun,support)&&
              Dot(gun.basis.right,firstGun.basis.right)<.97f,
            "moving only the support controller steers actual gun while primary-controller pose is unchanged");
        const auto renderItem=NativeHandTransfer::Item(gun,stableGrip,1,1);
        const auto renderPart=NativeWeaponKL2Math::ToWorld(renderItem,child);
        CameraPose reconstructed;
        Check(NativeWeaponKL2Math::ParentFrame(renderPart,child,reconstructed)&&Near(reconstructed,renderItem),
            "authored child meshes and gun root share the same bimanual item frame");
        const auto itemLocalSupport=NativeWeaponKL2Math::ToLocal(renderItem,support);
        Check(Near(itemLocalSupport,NativeWeaponKL2Math::ToLocal(stableGrip,supportSocket)),
            "support wrist stays at its exact authored item socket while both-hand aim changes");
        CameraPose attachment;Vec3 muzzle,target;bool barrel=false;
        Check(NativeWeaponKL2Math::Shot(gun,gun,renderItem,marker,units,attachment,muzzle,target,true,&barrel)&&barrel,
            "both accepted signed marker families retain native barrel aiming under two-hand rotation");
        const auto worldMarker=NativeWeaponKL2Math::ToWorld(renderItem,marker);
        const auto expectedAxis=Scale(worldMarker.basis.right,positiveMarker?1.f:-1.f);
        Check(Near(attachment,renderItem)&&Near(muzzle,worldMarker.position)&&
            Near(Scale(Subtract(target,muzzle),1.f/(100*units)),expectedAxis),
            "rendered gun, visible muzzle/green ray and immutable native Fire attachment use one final transform");
        const auto frozenAttachment=attachment;const auto frozenOrigin=muzzle,frozenTarget=target;
        physicalSupport.position.z+=.2f*units;
        Support::AimedTargets(state,key,supportSocket,physicalGun,physicalSupport,units,1036,2,1,true,false,gun,support);
        const auto secondEyeItem=NativeHandTransfer::Item(gun,stableGrip,1,1);
        Check(NativeWeaponKL2Math::Shot(gun,gun,secondEyeItem,marker,units,attachment,muzzle,target,true,&barrel)&&
            !std::memcmp(&attachment,&frozenAttachment,sizeof(attachment))&&
            !std::memcmp(&muzzle,&frozenOrigin,sizeof(muzzle))&&!std::memcmp(&target,&frozenTarget,sizeof(target)),
            "pair-frozen two-hand targets give both eyes bitwise matching muzzle and shot transform");
    }
}
void ShotMathChecks() {
    for(int yaw=-180;yaw<=180;yaw+=15)for(int pitch=-75;pitch<=75;pitch+=15) {
        const auto rawWrist=Pose(-.9f,.35f,{-4000,160,950});
        const auto finalWrist=Pose(yaw*.0174532925f,pitch*.0174532925f,{-3980,155,940});
        const auto localGrip=Pose(.27f,-.16f,{3,-4,10});
        const auto attachment=NativeWeaponKL2Math::ToWorld(rawWrist,localGrip);
        const auto marker=Pose(-.4f,.1f,{.06f,14.8f,45.8f});
        CameraPose corrected;Vec3 muzzle{},target{};
        const auto rawCopy=rawWrist,finalCopy=finalWrist,attachmentCopy=attachment,markerCopy=marker;
        Check(NativeWeaponKL2Math::Shot(rawWrist,finalWrist,attachment,marker,100,corrected,muzzle,target),
              "native shot composes a tracked muzzle under independent TPS/controller orientations");
        Check(Near(NativeWeaponKL2Math::ToLocal(finalWrist,corrected),localGrip),
              "actual firing attachment retains the same authored grip as visible weapon");
        const auto visibleMuzzle=NativeWeaponKL2Math::ToWorld(corrected,marker);
        Check(Near(muzzle,visibleMuzzle.position),"actual shot begins at visible muzzle instead of old TPS wrist");
        Check(Near(Scale(Subtract(target,muzzle),.0001f),finalWrist.basis.right),
              "native projectile ray points along controller fingers regardless of actor yaw");
        Check(!std::memcmp(&rawCopy,&rawWrist,sizeof(rawWrist))&&!std::memcmp(&finalCopy,&finalWrist,sizeof(finalWrist))&&
              !std::memcmp(&attachmentCopy,&attachment,sizeof(attachment))&&!std::memcmp(&markerCopy,&marker,sizeof(marker)),
              "shot solve preserves original wrists, attachment and muzzle geometry");
    }
    const auto wrist=Pose(.3f,-.2f,{6,7,8}),attachment=Pose(.4f,.5f,{20,15,40});
    auto marker=Pose(0,0,{0,0,40});CameraPose corrected=attachment;Vec3 muzzle{1,2,3},target{4,5,6};
    Check(NativeWeaponKL2Math::Shot(wrist,wrist,attachment,marker,100,corrected,muzzle,target)&&
          !std::memcmp(&corrected,&attachment,sizeof(attachment)),"unchanged wrist keeps exact native firing attachment");
    const auto beforeAttachment=corrected;const auto beforeMuzzle=muzzle,beforeTarget=target;
    marker.position.x=std::numeric_limits<float>::quiet_NaN();
    Check(!NativeWeaponKL2Math::Shot(wrist,wrist,attachment,marker,100,corrected,muzzle,target),
          "non-finite muzzle rejects shot steering");
    Check(!std::memcmp(&corrected,&beforeAttachment,sizeof(corrected))&&Near(muzzle,beforeMuzzle)&&Near(target,beforeTarget),
          "rejected shot preserves all caller outputs");
    marker=Pose(0,0,{0,0,301});
    Check(!NativeWeaponKL2Math::Shot(wrist,wrist,attachment,marker,100,corrected,muzzle,target),
          "unbounded muzzle offset cannot launch from a remote marker");
    marker=Pose(0,0,{0,0,40});
    Check(!NativeWeaponKL2Math::Shot(wrist,wrist,attachment,marker,0,corrected,muzzle,target),
          "invalid world scale cannot steer native Fire");
}
void RenderedShotChecks() {
    for(int yaw=-180;yaw<=180;yaw+=30) {
        // Independent fixture: native animation advances between GPU display
        // and simulation Fire. Mixing that later attachment with old wrists
        // reproduces a side jump even with a motionless tracked controller.
        const auto gpuWrist=Pose(-.4f,.2f,{-500,155,600});
        const auto trackedWrist=Pose(yaw*.0174532925f,-.15f,{-480,150,610});
        const auto authoredGrip=Pose(.2f,-.1f,{3,-2,8});
        const auto gpuItem=NativeWeaponKL2Math::ToWorld(gpuWrist,authoredGrip);
        auto cpuAttachment=gpuItem;cpuAttachment.position=Add(cpuAttachment.position,{25,3,-7});
        const auto localMuzzle=Pose(0,0,{0,0,37});
        const auto expectedAttachment=NativeWeaponKL2Math::ToWorld(trackedWrist,authoredGrip);
        const auto expectedMuzzle=NativeWeaponKL2Math::ToWorld(expectedAttachment,localMuzzle).position;
        CameraPose frozen;Vec3 origin,target;
        Check(NativeWeaponKL2Math::Shot(gpuWrist,trackedWrist,gpuItem,localMuzzle,100,frozen,origin,target)&&
              Near(frozen,expectedAttachment)&&Near(origin,expectedMuzzle),
              "same rendered GPU item and wrists keep shot at visible muzzle under actor/controller yaw");
        CameraPose oldAttachment;Vec3 oldOrigin,oldTarget;
        Check(NativeWeaponKL2Math::Shot(gpuWrist,trackedWrist,cpuAttachment,localMuzzle,100,
              oldAttachment,oldOrigin,oldTarget)&&!Near(oldOrigin,expectedMuzzle),
              "regression fixture detects old mixed CPU attachment/GPU wrist side jump");
        // First drawn entry can be a rigid child. Its derived part WORLD is
        // not the item root; remove the entire authored child chain first.
        const auto childA=Pose(-.3f,.17f,{4,1,-2}),childB=Pose(.13f,-.22f,{-1,2,5});
        const auto childToItem=NativeWeaponKL2Math::ToWorld(childA,childB);
        const auto childWorld=NativeWeaponKL2Math::ToWorld(gpuItem,childToItem);
        CameraPose recovered;
        Check(NativeWeaponKL2Math::ParentFrame(childWorld,childToItem,recovered)&&Near(recovered,gpuItem),
              "two authored child transforms recover exact GPU item root");
        Check(NativeWeaponKL2Math::Shot(gpuWrist,trackedWrist,recovered,localMuzzle,100,
              frozen,origin,target)&&Near(origin,expectedMuzzle),
              "first rigid child draw yields same muzzle as direct root draw");
        const auto originalChild=childWorld;auto invalid=childToItem;
        invalid.position.z=std::numeric_limits<float>::infinity();
        const auto previous=recovered;
        Check(!NativeWeaponKL2Math::ParentFrame(childWorld,invalid,recovered)&&Near(recovered,previous)&&
              Near(childWorld,originalChild),"invalid child chain cannot publish a firing frame or change native WORLD");
    }
}
void PendingMuzzleChecks() {
    using Pending=NativeWeaponKL2Math::PendingMuzzle;
    using Exit=Pending::Exit;
    const Vec3 nativeOrigin{100,170,600},visibleOrigin{105,165,625};
    Pending pending;
    Check(pending.Resolve(nativeOrigin)==Exit::Inactive,"no scoped pending muzzle leaves native field alone");
    Check(!pending.Prepare({},visibleOrigin)&&pending.Resolve({})==Exit::Inactive,
          "zero native muzzle retains marker/attachment path instead of enabling an override");
    Check(!pending.Prepare(nativeOrigin,{})&&!pending.active,"zero tracked origin cannot impersonate valid pending WORLD");
    Check(pending.Prepare(nativeOrigin,visibleOrigin)&&Near(pending.previous,nativeOrigin)&&Near(pending.temporary,visibleOrigin),
          "nonzero pending TPS origin is replaced by exact rendered muzzle for this shot");
    Check(pending.Resolve(visibleOrigin)==Exit::Restore,
          "early native Fire return restores an unused pending temporary");
    Check(pending.Resolve({})==Exit::Consumed,
          "native FF Fire consumption stays zero and cannot replay old TPS muzzle next shot");
    Check(pending.Resolve({-0.f,0.f,-0.f})==Exit::Consumed,"signed native zero still represents consumed muzzle");
    Check(pending.Resolve({108,166,626})==Exit::Changed,
          "new native muzzle written during Fire is never overwritten by old scoped value");
    Check(pending.Resolve({std::numeric_limits<float>::quiet_NaN(),165,625})==Exit::Changed,
          "unexpected nonfinite exit field is not overwritten by stale scoped value");
    Pending invalid;
    Check(!invalid.Prepare({100,std::numeric_limits<float>::infinity(),600},visibleOrigin)&&!invalid.active,
          "nonfinite native pending source fails closed before any temporary write");
    Check(!invalid.Prepare(nativeOrigin,{105,165,std::numeric_limits<float>::quiet_NaN()})&&!invalid.active,
          "nonfinite rendered muzzle cannot enter native Fire");
}
void NativeOriginChecks() {
    using Helper=NativeWeaponKL2Math::OriginHelper;
    const Vec3 muzzle{105,165,625};
    const auto controller=Pose(.8f,-.2f,{100,160,600}).basis.right;
    // Independent native offsets: FF Fire projects to the actor plane plus
    // 20cm, then can back up 150cm. None may move a tracked shot's start past
    // a close target or beside the displayed muzzle.
    auto adjusted=Add(muzzle,Scale(controller,20.f));
    Check(NativeWeaponKL2Math::RestoreNativeOrigin(Helper::Blend,0x0CBBC4,muzzle,adjusted)&&Near(adjusted,muzzle),
          "native actor-plane origin projection cannot move tracked projectile beyond visible muzzle");
    adjusted=Add(muzzle,Scale(controller,-150.f));
    Check(NativeWeaponKL2Math::RestoreNativeOrigin(Helper::Shift,0x0CBDDF,muzzle,adjusted)&&Near(adjusted,muzzle),
          "native optional TPS origin adjustment retains rendered muzzle");
    adjusted=Add(muzzle,Scale(controller,-150.f));
    Check(NativeWeaponKL2Math::RestoreNativeOrigin(Helper::Shift,0x0CBDF9,muzzle,adjusted)&&Near(adjusted,muzzle),
          "native backwards TPS muzzle cannot move physical shot behind the controller");
    for(auto helper:{Helper::Blend,Helper::Shift})for(auto caller:{std::uintptr_t{0},std::uintptr_t{0x0CBBC3},
            std::uintptr_t{0x0CBBC5},std::uintptr_t{0x0CBDDE},std::uintptr_t{0x0CBDF8},std::uintptr_t{0x2B8200}}) {
        adjusted={1,2,3};const auto native=adjusted;
        Check(!NativeWeaponKL2Math::RestoreNativeOrigin(helper,caller,muzzle,adjusted)&&Near(adjusted,native),
              "unrelated native vector helper caller retains its original geometry result");
    }
    adjusted={1,2,3};
    Check(!NativeWeaponKL2Math::RestoreNativeOrigin(Helper::Blend,0x0CBDDF,muzzle,adjusted)&&Near(adjusted,{1,2,3}),
          "ret4 shift callsite cannot authorize ret8 blend helper");
    Check(!NativeWeaponKL2Math::RestoreNativeOrigin(Helper::Shift,0x0CBBC4,muzzle,adjusted)&&Near(adjusted,{1,2,3}),
          "ret8 blend callsite cannot authorize ret4 shift helper");
    Check(!NativeWeaponKL2Math::RestoreNativeOrigin(Helper::Blend,0x0CBBC4,
          {1,std::numeric_limits<float>::quiet_NaN(),3},adjusted)&&Near(adjusted,{1,2,3}),
          "invalid frozen muzzle cannot overwrite native origin output");
}
void NestedFireChecks() {
    struct Context {bool active=false;std::uintptr_t weapon=0;Vec3 muzzle{};bool ffFire=false;};
    using Scope=NativeWeaponKL2Scope::SuspendForeignFire<Context>;
    const Context local{true,0x240000,{105,165,625},true};
    Context context=local;
    const Vec3 npcMuzzle{-200,170,350};Vec3 npcOrigin=npcMuzzle;
    {
        Scope npc(context,0x340000);
        Check(!context.active&&!context.ffFire&&context.weapon==0,
              "nested different-item native Fire suspends outer local shot authorization");
        // Both NPC and local FF Fire reach the same return address. Active
        // TLS is the required extra gate: HeldBy(outer item) alone would pass.
        if(context.active&&context.ffFire)
            NativeWeaponKL2Math::RestoreNativeOrigin(NativeWeaponKL2Math::OriginHelper::Blend,
                                                     0x0CBBC4,context.muzzle,npcOrigin);
        Check(Near(npcOrigin,npcMuzzle),"nested NPC reaching local FF helper callsite keeps its own origin");
    }
    Check(context.active&&context.weapon==local.weapon&&context.ffFire&&Near(context.muzzle,local.muzzle),
          "return from nested NPC restores exact outer firearm snapshot and authorization");
    {
        Scope base(context,local.weapon);
        Check(context.active&&context.weapon==local.weapon&&Near(context.muzzle,local.muzzle),
              "same-item FF to base native linkage retains current rendered muzzle scope");
    }
    auto early=[&] {
        Scope first(context,0x340000);
        {
            Scope deeper(context,0x440000);
            Check(!context.active,"deeper native callback cannot reactivate suspended outer scope");
        }
        Check(!context.active,"deeper return leaves foreign Fire untracked until its body returns");
        return;
    };
    early();
    Check(context.active&&context.weapon==local.weapon&&Near(context.muzzle,local.muzzle),
          "early native callback return restores the outer shot before following pellets");
    Context inactive;
    {
        Scope idle(inactive,0x340000);
        Check(!inactive.active,"foreign-Fire scope cannot activate an originally untracked call");
    }
    Check(!inactive.active&&inactive.weapon==0,"untracked scope remains unchanged after nested return");
}
void RigidNativeScopeChecks() {
    using namespace NativeWeaponKL2Scope;
    unsigned depth=0;
    Check(!BypassRigidInnerWorld(depth,0x119716),"rigid return address without native call scope cannot bypass mesh proof");
    {
        RigidNativeCall outer(depth);
        Check(depth==1&&BypassRigidInnerWorld(depth,0x119716),"only the scoped native rigid stack WORLD bypasses duplicate classification");
        Check(!BypassRigidInnerWorld(depth,0x119715)&&!BypassRigidInnerWorld(depth,0x119717)&&!BypassRigidInnerWorld(depth,0x1501A7),
              "other WORLD callers retain full mesh ownership even inside a rigid call");
        {
            RigidNativeCall nested(depth);
            Check(depth==2&&BypassRigidInnerWorld(depth,0x119716),"nested native rigid binder keeps only its exact inner WORLD bypass");
        }
        Check(depth==1,"nested rigid native return preserves outer scope");
    }
    Check(depth==0&&!BypassRigidInnerWorld(depth,0x119716),"post-rigid binder regains mandatory full mesh proof");
    const auto early=[&]{RigidNativeCall scope(depth);return depth;};
    Check(early()==1&&depth==0,"early return releases native rigid depth before post-binder remap");
}
void VisualDiagnosticChecks() {
    CameraPose identity;identity.basis={{0,0,1},{0,1,0},{1,0,0}};
    auto marker=identity;marker.position={0,0,40};
    CameraPose world;Vec3 ray,dots;
    Check(NativeWeaponKL2Math::MarkerAim(identity,marker,{10,0,0},world,ray,dots)&&Near(ray,{1,0,0})&&
          Near(dots,{0,0,1})&&Near(world.position,{0,0,40}),
          "diagnostic reports all marker axes and identifies right alignment without rotating target");
    marker.basis={{1,0,0},{0,1,0},{0,0,-1}};
    Check(NativeWeaponKL2Math::MarkerAim(identity,marker,{10,0,0},world,ray,dots)&&Near(dots,{1,0,0}),
          "different authored marker convention is observed as forward alignment without hardcoded barrel axis");
    const auto beforeWorld=world;const auto beforeRay=ray,beforeDots=dots;
    Check(!NativeWeaponKL2Math::MarkerAim(identity,marker,{},world,ray,dots)&&Near(world,beforeWorld)&&
          Near(ray,beforeRay)&&Near(dots,beforeDots),"zero diagnostic aim ray leaves all outputs untouched");
    auto invalid=identity;invalid.basis.right=invalid.basis.up;
    Check(!NativeWeaponKL2Math::MarkerAim(invalid,marker,{1,0,0},world,ray,dots),
          "corrupt item basis cannot yield misleading marker-axis diagnostic");
    const auto grip=Pose(.2f,-.1f,{3,-2,8});
    const auto wrist1=Pose(-.6f,.2f,{-500,155,600}),wrist2=Pose(1.1f,-.3f,{800,145,-600});
    const auto item1=NativeWeaponKL2Math::ToWorld(wrist1,grip),item2=NativeWeaponKL2Math::ToWorld(wrist2,grip);
    float metres=-1,degrees=-1;
    Check(NativeWeaponKL2Math::PoseDifference(NativeWeaponKL2Math::ToLocal(wrist1,item1),
          NativeWeaponKL2Math::ToLocal(wrist2,item2),100,metres,degrees)&&metres<.00001f&&degrees<.06f,
          "wrist-local grip diagnostic ignores ordinary common-world locomotion and yaw");
    const auto before=Pose(0,0,{}),after=Pose(.5235987756f,0,{25,0,0});
    Check(NativeWeaponKL2Math::PoseDifference(before,after,100,metres,degrees)&&
          std::fabs(metres-.25f)<.00001f&&std::fabs(degrees-30.f)<.001f,
          "known lateral and angular recoil register as 25cm and 30deg instead of being hidden by world remap");
    metres=12;degrees=34;
    Check(!NativeWeaponKL2Math::PoseDifference(before,after,0,metres,degrees)&&metres==12&&degrees==34,
          "invalid unit scale preserves diagnostic sentinels");
    invalid=after;invalid.position.x=std::numeric_limits<float>::quiet_NaN();
    Check(!NativeWeaponKL2Math::PoseDifference(before,invalid,100,metres,degrees)&&metres==12&&degrees==34,
          "nonfinite pose cannot publish fabricated zero recoil deltas");
}
void RecoilGripChecks() {
    using namespace NativeWeaponKL2Math;
    const GripKey key{0x10000,0x20000,0x30000,0x40000,0x50000,0x60000,7,3,1,0x70000,0x80000};
    for(float units:{50.f,100.f,200.f}) {
        const auto baseline=Pose(.21f,-.13f,{.085f*units,-.058f*units,.031f*units});
        auto recoiled=baseline;
        const float angle=26.733f*.0174532925f;
        const Quat kick{0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
        recoiled.basis={Rotate(kick,baseline.basis.forward),Rotate(kick,baseline.basis.up),Rotate(kick,baseline.basis.right)};
        recoiled.position=Add(baseline.position,{.03152f*units,0,0});
        GripState state;GripObservation observed;CameraPose output;
        Check(StabilizeGrip(state,key,baseline,units,1000,1,output,observed)&&Near(output,baseline)&&observed.reset,
              "new exact item keeps its measured authored grip before any actual shot");
        Check(ArmGrip(state,key,output,units,1010)&&StabilizeGrip(state,key,recoiled,units,1040,2,output,observed)&&
              observed.held&&!observed.bypassed&&Near(output,baseline),
              "observed 3.152cm/26.733deg recoil is held at the pre-shot authored grip");
        Check(std::fabs(observed.rawMetres-.03152f)<.00001f&&std::fabs(observed.rawDegrees-26.733f)<.01f&&
              observed.renderedMetres<.00001f&&observed.renderedDegrees<.06f,
              "raw and stabilized recoil measurements remain separate instead of hiding the native animation change");
        for(unsigned elapsed=100;elapsed<=900;elapsed+=100)
            Check(StabilizeGrip(state,key,recoiled,units,1010+elapsed,2+elapsed/100,output,observed)&&
                  observed.held&&Near(output,baseline),"measured long native recoil stays rigid through 900ms without a tracking gap");
        Check(StabilizeGrip(state,key,recoiled,units,1960,12,output,observed)&&observed.held,
              "post-hold recoil returns through a valid rigid pose blend");
        float distance=0,degrees=0;
        Check(PoseDifference(baseline,output,units,distance,degrees)&&std::fabs(distance-.01576f)<.00001f&&
              std::fabs(degrees-13.3665f)<.02f&&ValidatePose(output,.001f),
              "half recovery halves translation and rotation without scaling or shearing the gun");
        const auto paired=output;
        Check(StabilizeGrip(state,key,baseline,units,1970,12,output,observed)&&Near(output,paired),
              "second eye and later parts reuse one stabilized grip decision for the same stereo pair");
        Check(StabilizeGrip(state,key,recoiled,units,2010,13,output,observed)&&Near(output,recoiled)&&!observed.held,
              "1000ms after the last actual origin event native grip animation is live again");
        Check(ArmGrip(state,key,baseline,units,2080),"new actual shot arms another bounded window");
        auto reload=baseline;reload.position.x+=.101f*units;
        Check(StabilizeGrip(state,key,reload,units,2100,14,output,observed)&&observed.bypassed&&!observed.held&&Near(output,reload),
              "reload/manipulation over10cm bypasses recoil stabilization immediately");
        Check(StabilizeGrip(state,key,recoiled,units,2110,15,output,observed)&&Near(output,recoiled)&&!observed.held,
              "the bypassed shot cannot re-arm itself when a later frame returns under the thresholds");
        Check(ArmGrip(state,key,baseline,units,2180),"orientation bound fixture arms from a new actual shot");
        const auto large=Pose(3.04f,0,{.7f*units,0,0});
        Check(StabilizeGrip(state,key,large,units,2190,16,output,observed)&&observed.bypassed&&Near(output,large),
              "observed large70cm/174deg manipulation remains entirely native");
        auto rotated=baseline;const float tooFar=35.1f*.0174532925f;
        const Quat spin{0,0,std::sin(tooFar/2),std::cos(tooFar/2)};
        rotated.basis={Rotate(spin,baseline.basis.forward),Rotate(spin,baseline.basis.up),Rotate(spin,baseline.basis.right)};
        Check(ArmGrip(state,key,baseline,units,2280)&&StabilizeGrip(state,key,rotated,units,2290,17,output,observed)&&
              observed.bypassed&&Near(output,rotated),"rotation alone over35deg cannot be mistaken for small recoil");
        for(unsigned changed=0;changed<9;++changed) {
            auto other=key;
            switch(changed){case 0:++other.player;break;case 1:++other.item;break;case 2:++other.root;break;
                case 3:++other.model;break;case 4:++other.marker;break;case 5:++other.markerGeometry;break;
                case 6:++other.recenterAck;break;case 7:++other.scene;break;default:other.hand=0;}
            Check(ArmGrip(state,key,baseline,units,2380)&&StabilizeGrip(state,other,recoiled,units,2390,18,output,observed)&&
                  observed.reset&&!observed.held&&Near(output,recoiled),"actor/item/root/model/marker/reference/scene/hand replacement revokes old recoil identity");
        }
        Check(ArmGrip(state,key,baseline,units,2480)&&StabilizeGrip(state,key,recoiled,units,2780,20,output,observed)&&
              observed.reset&&!observed.held&&Near(output,recoiled),"scene/tracking gap cannot revive a stale recoil baseline");
        GripState burst;CameraPose burstOutput=baseline;
        Check(ArmGrip(burst,key,baseline,units,3000),"rapid burst starts from the real rendered pre-shot grip");
        for(unsigned shot=1;shot<=100;++shot) {
            const unsigned now=3000+shot*40;
            Check(ArmGrip(burst,key,burstOutput,units,now)&&
                  StabilizeGrip(burst,key,recoiled,units,now+5,shot,burstOutput,observed)&&Near(burstOutput,baseline),
                  "rapid actual shots retain one pre-burst baseline without cumulative grip drift");
            const auto rawWrist=Pose(shot*.03f,-.2f,{float(shot)*units,155,-400});
            const auto tracked=Pose(-float(shot)*.02f,.3f,{-float(shot)*units,140,700});
            const auto rawItem=ToWorld(rawWrist,recoiled);
            const auto child=Pose(.04f,-.08f,{2,1,4.f*std::sin(float(shot))});
            const auto rawPart=ToWorld(rawItem,child),renderItem=ToWorld(tracked,burstOutput);
            const auto renderedPart=ToWorld(renderItem,ToLocal(rawItem,rawPart));
            Check(Near(ToLocal(renderItem,renderedPart),child),"each current slide/magazine child transform stays live during root recoil suppression");
            const auto marker=Pose(.2f,.1f,{3,0,20});CameraPose attachment;Vec3 muzzle,target;
            Check(Shot(tracked,tracked,renderItem,marker,units,attachment,muzzle,target)&&Near(attachment,renderItem)&&
                  Near(muzzle,ToWorld(renderItem,marker).position),"Fire and every rendered gun part use the same stabilized item root and authored marker");
            const auto direction=Scale(Subtract(target,muzzle),1.f/(100*units));
            Check(Near(direction,tracked.basis.right),"stabilizing visual recoil never introduces an arbitrary barrel-angle correction to the accepted ray");
        }
        const auto sentinel=output;const auto before=state;auto unknown=key;unknown.recenterAck=UINT32_MAX;
        Check(!StabilizeGrip(state,unknown,recoiled,units,2880,21,output,observed)&&Near(output,sentinel)&&state.tick==before.tick,
              "unknown identity cannot change caller output or retained recoil state");
        auto invalid=recoiled;invalid.position.y=NAN;
        Check(!StabilizeGrip(state,key,invalid,units,2880,21,output,observed)&&Near(output,sentinel),
              "nonfinite native pose cannot publish a fabricated grip correction");
    }
}
void TrackedSocketChecks() {
    using namespace NativeWeaponKL2Math;
    // Real quiet / pre-Fire KL2 pistol grip and rigid part from 0.3.9.
    const CameraPose quiet{{{.9853500f,-.1705429f,0},{.1705433f,.9853507f,0},{0,0,-1}},
                            {8.218016f,-5.116532f,2.355204f}};
    const CameraPose firing{{{.9777731f,-.0114998f,-.2093483f},{-.0014526f,.9980993f,-.0616105f},
                              {-.2096591f,-.0605452f,-.9758982f}}, {8.5425f,-5.8397f,3.0974f}};
    const CameraPose part{{{-1,0,0},{0,.9853499f,-.1705429f},{0,.1705430f,.9853497f}},
                           {.355176f,3.639848f,-8.970179f}};
    const auto correctPart=ToWorld(quiet,part),biasedPart=ToWorld(firing,part);
    Check(Dot(correctPart.basis.right,Vec3{1,0,0})>.999f,"measured quiet rigid-part +X follows wrist fingers");
    Check(Dot(biasedPart.basis.right,Vec3{1,0,0})<.98f,"measured pre-Fire socket already rotates the visible part away from its quiet pose");
    for(float units:{1.f,100.f,1000.f}) {
        SocketState state;GripKey key{1,2,3,4,5,6,7,8,1,9,10};GripObservation seen;CameraPose output;
        auto base=quiet,raw=firing,child=part;
        base.position=Scale(base.position,units/100);raw.position=Scale(raw.position,units/100);child.position=Scale(child.position,units/100);
        Check(StabilizeTrackedGrip(state,key,raw,units,980,UINT64_MAX,output,seen,false)&&!state.valid&&Near(output,raw),"first draw during firing cannot establish a corrupted physical socket");
        Check(StabilizeTrackedGrip(state,key,base,units,1000,0,output,seen)&&seen.reset,"socket captures fresh quiet held item");
        for(unsigned frame=1;frame<=180;++frame) {
            const auto original=raw;
            Check(StabilizeTrackedGrip(state,key,raw,units,1000+frame*16,frame,output,seen,false)&&seen.held&&!seen.bypassed,
                  "pre-Fire and sustained TPS firing stance cannot re-baseline physical grip");
            const auto wrist=Pose(frame*.03f,frame*.005f,{10,20,30});
            const auto rendered=ToWorld(ToWorld(wrist,output),child);
            Check(Near(ToLocal(wrist,rendered),ToWorld(base,child)),"tracked controller motion preserves quiet visible barrel socket beyond one-second recoil timeout");
            Check(Near(raw,original),"socket correction never edits native animation source");
        }
        auto reload=Pose(1.1f,.5f,Add(base.position,Vec3{.25f*units,0,0}));
        Check(StabilizeTrackedGrip(state,key,reload,units,3900,200,output,seen)&&seen.bypassed&&Near(output,reload),"large reload remains live");
        Check(StabilizeTrackedGrip(state,key,raw,units,3916,201,output,seen)&&seen.bypassed&&Near(output,raw),"reload recovery cannot snap back at the 35-degree boundary");
        Check(StabilizeTrackedGrip(state,key,base,units,3932,202,output,seen)&&seen.held&&Near(output,base),"returning to the physical socket resumes tracking without adopting reload pose");
        auto changed=key;++changed.item;
        Check(StabilizeTrackedGrip(state,changed,raw,units,3948,203,output,seen)&&seen.reset&&Near(output,raw),"new held firearm acquires its own authored grip");
        ++changed.scene;
        Check(StabilizeTrackedGrip(state,changed,base,units,3964,204,output,seen)&&seen.reset&&Near(output,base),"scene transition retires old socket");
        auto invalid=raw;invalid.position.x=NAN;const auto sentinel=output;
        Check(!StabilizeTrackedGrip(state,changed,invalid,units,3980,205,output,seen)&&Near(output,sentinel),"invalid native data cannot replace grip output");
        SocketState maxPair;
        Check(StabilizeTrackedGrip(maxPair,key,base,units,4000,UINT64_MAX,output,seen)&&Near(output,base),"first pair initializes even at wrap sentinel");
    }
}

}
namespace {
void SignedMarkerReplayChecks(){
    using namespace NativeWeaponKL2Math;
    // Actual same-pair gun wrist + rendered world-marker poses from six
    // 0.5.15 pointer families. Local marker/item matrices were not recorded;
    // use their observed world composite with identity local for this replay.
    struct Sample {CameraPose wrist,marker;Vec3 oldRay;int sign;};
    const Sample samples[]={
        {{{{-0.06559f,-0.05356f,-0.99641f},{-0.38748f,0.92156f,-0.02403f},{-0.91954f,-0.38451f,0.0812f}},{1758.3071f,119.2889f,4346.7793f}},{{{-0.07254113f,-0.07930179f,-0.9942088f},{-0.5308065f,0.847006f,-0.0288302f},{-0.8443838f,-0.5256394f,0.1035362f}},{1702.857f,98.96406f,4349.43f}},{-0.9195408f,-0.3845137f,0.08120327f},1},
        {{{{-0.58725f,0.40773f,0.69921f},{0.34738f,0.90721f,-0.23727f},{0.73107f,-0.10355f,0.6744f}},{2184.3662f,117.6181f,4664.9395f}},{{{-0.402543f,0.4092444f,0.8188277f},{0.3724627f,0.8903341f,-0.2618773f},{0.8362001f,-0.1995658f,0.5108246f}},{2233.388f,117.2234f,4695.331f}},{0.7310688f,-0.1035539f,0.6743996f},1},
        {{{{-0.02026f,0.11865f,0.99273f},{0.35462f,0.92923f,-0.10382f},{0.93479f,-0.34994f,0.0609f}},{2249.3318f,116.7963f,4744.7837f}},{{{-0.1918437f,-0.09881226f,-0.9764398f},{0.3583524f,0.9191725f,-0.1634228f},{-0.9136631f,0.3812603f,0.1409275f}},{2273.406f,114.4026f,4744.403f}},{0.913663f,-0.3812602f,-0.1409274f},-1},
        {{{{0.49375f,-0.01106f,0.86953f},{0.31184f,0.93567f,-0.16517f},{0.81177f,-0.35271f,-0.46543f}},{2250.0635f,123.0253f,4733.4253f}},{{{-0.6659534f,0.02812735f,-0.7454639f},{0.2847227f,0.9332261f,-0.2191424f},{-0.6895214f,0.3581887f,0.6294916f}},{2270.418f,120.7488f,4720.528f}},{0.689522f,-0.3581889f,-0.629492f},-1},
        {{{{0.86079f,0.04722f,0.50676f},{-0.03421f,0.9988f,-0.03496f},{0.50781f,-0.01276f,-0.86138f}},{879.0761f,145.1784f,6556.2837f}},{{{0.8775149f,0.02926609f,0.4786564f},{0.05206213f,0.9864241f,-0.1557574f},{0.4767155f,-0.1615991f,-0.864076f}},{910.0145f,147.7483f,6506.051f}},{0.5078063f,-0.0127575f,-0.8613768f},1},
        {{{{0.99538f,0.08951f,-0.03471f},{-0.0957f,0.95377f,-0.28489f},{-0.0076f,-0.28689f,-0.95793f}},{1817.3629f,115.055f,7111.3843f}},{{{0.9973781f,0.0659917f,-0.02975007f},{-0.0723341f,0.8926995f,-0.4448157f},{0.002795971f,-0.4457997f,-0.8951282f}},{1819.465f,100.4441f,7054.087f}},{-0.00760155f,-0.2868937f,-0.9579323f},1},
        {{{{-0.52378f,0.70147f,-0.48331f},{0.75945f,0.64153f,0.10805f},{-0.38585f,0.31046f,0.86876f}},{156.3909f,94.2723f,5397.1323f}},{{{0.5426518f,-0.6864631f,0.4840443f},{0.6700864f,0.7012746f,0.2433153f},{0.5064735f,-0.1923156f,-0.8405355f}},{148.2783f,107.2643f,5419.667f}},{-0.5064734f,0.1923155f,0.8405352f},-1},
        {{{{0.97515f,-0.18717f,0.11852f},{0.19074f,0.98145f,-0.01942f},{0.11269f,-0.04155f,-0.99276f}},{857.7654f,115.5642f,6561.873f}},{{{-0.9833122f,0.1588933f,0.08861183f},{0.156278f,0.9870677f,-0.03575776f},{0.09314753f,0.02131312f,0.9954233f}},{860.9758f,121.1744f,6536.906f}},{-0.09314761f,-0.02131314f,-0.9954242f},-1},
        {{{{-0.93037f,0.0292f,-0.36545f},{0.01452f,0.99898f,0.04286f},{-0.36633f,-0.03457f,0.92984f}},{3047.7605f,1723.5615f,-12911.4834f}},{{{-0.9522863f,0.01692416f,-0.3047411f},{-0.03280145f,0.9870059f,0.1573171f},{-0.3034424f,-0.1598062f,0.9393541f}},{3026.535f,1725.891f,-12856.59f}},{-0.3663289f,-0.03457131f,0.9298429f},1},
        {{{{-0.83954f,0.12913f,-0.52773f},{0.08129f,0.99026f,0.11299f},{-0.53719f,-0.05196f,0.84186f}},{2973.9175f,1722.8965f,-13275.2422f}},{{{-0.8734011f,0.1155991f,-0.4730845f},{0.01240587f,0.9763879f,0.2156796f},{-0.4868444f,-0.1825052f,0.8542098f}},{2942.926f,1724.142f,-13225.17f}},{-0.5371885f,-0.05196059f,0.8418601f},1},
        {{{{-0.80338f,0.28443f,0.52315f},{0.55014f,0.69075f,0.46926f},{0.22789f,-0.6648f,0.71141f}},{3588.5247f,1715.0848f,-11863.4971f}},{{{0.8159134f,-0.2664293f,-0.5131302f},{0.5620387f,0.5737076f,0.5957995f},{-0.1356481f,0.7745171f,-0.6178376f}},{3595.168f,1701.194f,-11841.02f}},{0.1356481f,-0.7745169f,0.6178375f},-1},
        {{{{-0.97197f,-0.08981f,0.21726f},{-0.03114f,0.96519f,0.25968f},{0.23302f,-0.24564f,0.94094f}},{4492.6572f,1721.7461f,-11055.627f}},{{{0.9704799f,0.1134696f,-0.2128258f},{-0.01362321f,0.9067997f,0.4213468f},{-0.2407998f,0.4060078f,-0.8815743f}},{4496.342f,1719.403f,-11028.73f}},{0.2407998f,-0.4060077f,0.8815742f},-1}
    };
    const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{0,0,0}};
    for(const auto& sample:samples){
        CameraPose attachment;Vec3 muzzle,target;bool used=false;
        Check(Shot(sample.wrist,sample.wrist,sample.marker,identity,100,attachment,muzzle,target,true,&used)&&used,
            "recorded outward positive and negative marker conventions qualify without an angular offset");
        const auto world=ToWorld(sample.marker,identity);
        const auto expected=Scale(world.basis.right,float(sample.sign));
        const auto ray=Scale(Subtract(target,muzzle),.0001f);
        Check(Dot(ray,expected)>.99998f,"corrected ray coincides with recorded signed marker axis");
        Check(Near(muzzle,world.position)&&Near(attachment,sample.marker),
            "signed convention does not move muzzle or item attachment");
        if(sample.sign>0)Check(Dot(sample.oldRay,expected)<.991f,
            "positive-marker replay exposes the old eight-to-twelve-degree wrist fallback error");
        else{
            const auto historical=Add(world.position,Scale(expected,10000.f/std::sqrt(Dot(expected,expected))));
            Check(!std::memcmp(&target,&historical,sizeof(target)),"accepted negative-marker path remains bitwise historical");
        }
    }
    CameraPose item;Vec3 muzzle,target;bool used=true;
    auto inward=identity;inward.position={-20,0,0};
    Check(Shot(identity,identity,inward,identity,100,item,muzzle,target,true,&used)&&!used,
        "positive marker pointing toward rather than away from grip is rejected");
    auto sideways=identity;sideways.position={0,0,20};
    Check(Shot(identity,identity,sideways,identity,100,item,muzzle,target,true,&used)&&!used,
        "positive marker needs a second outward muzzle-line proof");
    auto oblique=identity;oblique.position={20,0,0};oblique.basis={{0,0,1},{-1,0,0},{0,1,0}};
    Check(Shot(identity,identity,oblique,identity,100,item,muzzle,target,true,&used)&&!used,
        "an unrelated perpendicular marker axis cannot replace the finger ray");
    auto far=identity;far.position={301,0,0};
    Check(Shot(identity,identity,far,identity,100,item,muzzle,target,true,&used)&&!used,
        "an implausibly distant positive marker cannot qualify a barrel direction");
    auto positive=identity;positive.position={20,0,0};
    Check(Shot(identity,identity,positive,identity,100,item,muzzle,target,false,&used)&&!used,
        "barrel-aim setting off preserves historical finger behavior for positive assets");
}
}

int main() {
    WorldPreparationChecks();
    SignedMarkerReplayChecks();
    {
        using namespace NativeWeaponKL2Math;
        const auto wrist=Pose(.4f,.2f,{100,200,300}),socket=Pose(.1f,.2f,{8,-5,2});
        const auto item=NativeHandTransfer::Item(wrist,socket,0,1);
        Check(Near(item.position,ToWorld(wrist,Pose(0,0,{8,5,-2})).position),"opposite wrist conversion uses the same rigid transform for socket position and orientation");
        const auto old=ToWorld(NativeHandTransfer::Wrist(wrist,0,1),socket);
        Check(Near(item.basis.right,old.basis.right)&&Near(item.basis.up,old.basis.up),"left position fitting preserves accepted gun orientation");
        Check(Near(NativeHandTransfer::Item(wrist,socket,1,1),ToWorld(wrist,socket)),"native right socket is unchanged");
        std::array<NativeRigMath::Bone,33> source{},target{};
        for(auto& b:source)b={Pose(0,0,{}).basis,{}};
        target=source;GripFingersKL2::Chains right,left;right.wrist=1;left.wrist=17;
        source[1]={Pose(0,0,{}).basis,{}};target[17]={wrist.basis,wrist.position};
        for(unsigned f=0;f<5;++f)for(unsigned j=0;j<3;++j){
            const unsigned r=2+f*3+j,l=18+f*3+j;right.index[f][j]=r;left.index[f][j]=l;
            const Vec3 donor{1+(j?3.f:0.f),float(f)*3.f+(j==2?-3.f:0.f),0};
            source[r].position=donor;
            target[l].position=Add(wrist.position,Transform(wrist.basis,{1+3.f*j,float(f)*3.f,0}));
        }
        const auto savedSource=source,savedTarget=target;
        Check(GripFingersKL2::Mirror(source.data(),target.data(),33,right,left,100),"qualified native curled fingers produce a left gripping pose");
        for(unsigned f=0;f<5;++f){
            Check(Near(target[left.index[f][0]].position,savedTarget[left.index[f][0]].position),"left finger MCP root remains anatomical");
            const auto delta=Subtract(target[left.index[f][2]].position,target[left.index[f][1]].position);
            Check(Near(delta,Scale(wrist.basis.up,3)),"distal finger curls toward mirrored native direction");
        }
        Check(!std::memcmp(source.data(),savedSource.data(),sizeof(source))&&!std::memcmp(&target[17],&savedTarget[17],sizeof(target[17])),
            "native donor and tracked wrist remain unchanged");
        auto invalid=left;invalid.index[0][0]=255;const auto sentinel=target;
        Check(!GripFingersKL2::Mirror(source.data(),target.data(),33,right,invalid,100)&&!std::memcmp(target.data(),sentinel.data(),sizeof(target)),
            "unknown finger topology cannot partially edit the palette");
    }
    {
        using namespace NativeWeaponKL2Math;
        SocketState socket;GripKey key{1,2,3,4,5,6,7,8,1,9,10};GripObservation observation;CameraPose output;
        const auto quiet=Pose(0,0,{3,2,1});
        Check(StabilizeTrackedGrip(socket,key,quiet,100,1000,1,output,observation,true,false),"fixed socket acquires quiet grip");
        for(unsigned i=0;i<70;++i){const auto raw=Pose(.7f+float(i)*.02f,.9f,{30,-24,12});
            Check(StabilizeTrackedGrip(socket,key,raw,100,1010+i*10,2+i,output,observation,true,false)&&
                Near(output,quiet)&&observation.held&&!observation.bypassed,"crouch/cover large TPS poses cannot release fixed firearm socket");}
        auto resumed=key;++resumed.scene;++resumed.recenterAck;
        Check(StabilizeTrackedGrip(socket,resumed,Pose(1,1,{30,30,30}),100,4000,200,output,observation,false,false)&&Near(output,quiet),
            "same owned firearm retains canonical grip after pause/recenter in a crouched pose");
        Ownership::NegativeMeshCache cache;Ownership::Held held{1,{2,3}};
        Check(!cache.Contains(0x10000,1,held),"negative mesh cache begins empty");cache.Reject(0x10000,1,held);
        Check(cache.Contains(0x10000,1,held)&&!cache.Contains(0x10000,2,held),"negative mesh result expires at the next GPU generation");
        auto other=held;other.player=4;Check(!cache.Contains(0x10000,1,other),"different local player invalidates negative proof");
        other=held;other.weapon[0]=4;Check(!cache.Contains(0x10000,1,other),"changed held slots invalidate negative proof");
        NativeHandTransfer::State transfer;NativeHandTransfer::Key tk{1,2,3,4};Vec3 pos[2]={{0,0,0},{.1f,0,0}};float grips[2]{};
        std::uint32_t now=1000;const auto step=[&](bool reload=false,bool eligible=true){now+=20;return transfer.Step(tk,pos,grips,eligible,reload,now);};
        const auto hold=[&](){for(unsigned i=0;i<100;++i)step();return transfer.hand;};
        Check(step()==1,"new firearm starts in native controller hand");
        grips[0]=1;Check(step()==1&&hold()==0,"two-second near left grip transfers firearm");
        Check(step()==0,"held grip does not repeatedly transfer");
        grips[1]=1;Check(step()==0&&hold()==0,"held primary grip makes a fresh right grip support rather than steal the firearm");
        grips[0]=0;Check(step()==1,"releasing donor grip transfers to the deliberately held recipient grip");
        grips[0]=0;step();pos[0].x=1;grips[0]=1;
        Check(step()==1&&hold()==1,"remote hand cannot take firearm");
        grips[0]=0;pos[0].x=0;step();grips[0]=1;
        Check(step(true)==1,"reload owns hand transitions");
        Check(step()==1&&hold()==1,"release after reload is required before another grab");
        grips[0]=grips[1]=0;step();grips[0]=1;
        Check(step()==1&&hold()==0,"fresh two-second grip rearms transfer after reload");
        Check(step(false,false)==1,"ownership loss restores native default");
        const auto wrist=Pose(.5f,.2f,{1,2,3});const auto opposite=NativeHandTransfer::Wrist(wrist,0,1);
        Check(ValidatePose(opposite)&&Near(opposite.basis.right,wrist.basis.right)&&
            Near(NativeHandTransfer::Wrist(opposite,1,0),wrist),"opposite wrist conversion preserves finger ray and is reversible");
    }
    {
        Memory memory;constexpr std::uintptr_t image=0x400000,leaf=0x2000000,root=0x2100000;
        memory.Put(leaf+0x50,std::array<std::uint32_t,5>{std::uint32_t(root),0,0,0,0x2200000});
        memory.Put(root+0x50,std::array<std::uint32_t,5>{0,0,0,0,0x2300000});
        unsigned reads=0;const auto read=[&](auto at,auto* value,auto size){++reads;return memory.Read(at,value,size);};
        Ownership::Held held;held.player=0x2400000;held.weapon[1]=0x2500000;
        std::uintptr_t weapon=42;unsigned side=17;
        Check(!Ownership::MeshOwner(image,held,leaf,read,weapon,side)&&reads==2,"unowned two-node hierarchy uses two bounded coherent link reads");
        Check(weapon==42&&side==17,"batching cannot authorize unrelated actor/scene roots");
    }
    {
        const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{0,0,0}};
        const float tilt=.1713819f,c=std::cos(tilt),s=std::sin(tilt);
        const CameraPose marker{{{0,0,-1},{s,c,0},{-c,s,0}},{8,3,0}};
        for(unsigned i=0;i<73;++i){
            const Quat q{0,std::sin(float(i)*.041f),0,std::cos(float(i)*.041f)};
            CameraPose wrist{{Rotate(q,identity.basis.forward),Rotate(q,identity.basis.up),Rotate(q,identity.basis.right)},
                {float(i),150,-20}};
            CameraPose item;Vec3 origin,target;bool used=false;
            Check(NativeWeaponKL2Math::Shot(identity,wrist,identity,marker,100,item,origin,target,true,&used)&&used,"qualified barrel marker selects the physical bore ray");
            const auto world=NativeWeaponKL2Math::ToWorld(wrist,marker);
            Check(Near(Scale(Subtract(target,origin),.0001f),Scale(world.basis.right,-1)),"native target follows visible muzzle orientation through VR rotation");
            Check(Near(origin,world.position)&&Near(item,wrist),"barrel aim preserves muzzle position and accepted physical grip");
            Check(std::fabs(Dot(Scale(Subtract(target,origin),.0001f),wrist.basis.right)-c)<.0001f,"angular correction is distance independent");
        }
        CameraPose item;Vec3 origin,target;bool used=true;
        Check(NativeWeaponKL2Math::Shot(identity,identity,identity,identity,100,item,origin,target,true,&used)&&!used,
            "reversed marker convention cannot reverse the shot");
        Check(Near(Scale(Subtract(target,origin),.0001f),identity.basis.right),"unqualified marker preserves historical finger ray");
    }
    {
        using namespace NativeWeaponKL2Math;
        const CameraPose wrist{{{0,0,1},{0,1,0},{1,0,0}},{0,0,0}};
        const CameraPose marker{{{0,0,-1},{0,1,0},{-1,0,0}},{8,1,0}};
        const auto itemAt=[&](float degrees){
            const float angle=degrees*.0174532925f;const Quat turn{0,0,std::sin(angle*.5f),std::cos(angle*.5f)};
            CameraPose item=wrist;item.basis={Rotate(turn,item.basis.forward),Rotate(turn,item.basis.up),Rotate(turn,item.basis.right)};return item;
        };
        const auto bad=itemAt(56.982f),good=itemAt(11.599f);
        // Actual retained21 item1641531392 frame13:50:57 and13:51:00.
        // Marker's authored transform is baked into this WORLD for this
        // axis-only replay; no unrecorded model identity or local pose is
        // inferred from the diagnostic.
        const CameraPose recordedBadWrist{{{-.45302f,.12323f,-.88294f},{.21754f,.97574f,.02457f},{-.86455f,.18094f,.46884f}},
            {3208.5759f,133.5491f,4117.501f}};
        const CameraPose recordedBadMarker{{{.8470576f,-.5136272f,.1366861f},{.5277893f,.8431954f,-.1022749f},{.06272205f,-.1587745f,-.9853207f}},
            {3192.913f,128.271f,4124.771f}};
        const CameraPose recordedGoodWrist{{{-.82884f,.13392f,-.54322f},{.13817f,.98985f,.03321f},{-.54215f,.04754f,.83893f}},
            {3129.207f,128.689f,3917.2241f}};
        const CameraPose recordedGoodMarker{{{.9115868f,-.1971792f,.3607382f},{.1840228f,.9803663f,.07084149f},{.3676233f,-.001806069f,-.9299725f}},
            {3117.629f,137.1172f,3940.281f}};
        Check(!CanAcquireAuthoredSocket(recordedBadWrist,recordedBadMarker,wrist,100),"actual retained bad marker/wrist frame fails the existing signed authored-axis qualification");
        Check(CanAcquireAuthoredSocket(recordedGoodWrist,recordedGoodMarker,wrist,100),"actual later marker/wrist frame from the same retained item passes coherent acquisition proof");
        Check(!CanAcquireAuthoredSocket(wrist,bad,marker,100),"retained21 56.98-degree equip witness cannot become a permanent canonical socket");
        Check(CanAcquireAuthoredSocket(wrist,good,marker,100),"later coherent 11.60-degree native grip can establish its real authored socket");
        SocketState socket;GripKey key{1,2,3,4,5,6,7,8,1,9,10};GripObservation observed;CameraPose output;
        Check(StabilizeTrackedGrip(socket,key,ToLocal(wrist,bad),100,1000,1,output,observed,
            CanAcquireAuthoredSocket(wrist,bad,marker,100),false)&&!socket.valid&&observed.bypassed,
            "bad new equip source is deferred without freezing its intermediate TPS pose");
        Check(StabilizeTrackedGrip(socket,key,ToLocal(wrist,good),100,1020,2,output,observed,
            CanAcquireAuthoredSocket(wrist,good,marker,100),false)&&socket.valid&&observed.held&&Near(output,good),
            "same source acquires as soon as native authored barrel/wrist proof becomes coherent");
        const auto accepted=socket;
        Check(RetainsSocket(socket,key,100)&&StabilizeTrackedGrip(socket,key,ToLocal(wrist,bad),100,1040,3,output,observed,false,false)&&
            Near(output,accepted.socket)&&observed.held&&!observed.bypassed,"cover/recoil drift does not invalidate an already accepted physical socket");
        auto other=key;++other.item;++other.root;
        Check(!RetainsSocket(socket,other,100)&&StabilizeTrackedGrip(socket,other,ToLocal(wrist,bad),100,1060,4,output,observed,false,false)&&
            Same(socket.key,key),"another item cannot inherit or replace the previous socket using an unqualified equip pose");
        auto positive=marker;positive.basis={{0,0,1},{0,1,0},{1,0,0}};
        Check(CanAcquireAuthoredSocket(wrist,wrist,positive,100),"positive-X authored barrel still requires the existing outward-muzzle proof");
        positive.position.x=-8;
        Check(!CanAcquireAuthoredSocket(wrist,wrist,positive,100),"positive-X backwards muzzle cannot manufacture socket permission");
        auto invalid=marker;invalid.position.x=std::numeric_limits<float>::quiet_NaN();
        Check(!CanAcquireAuthoredSocket(wrist,wrist,invalid,100)&&!CanAcquireAuthoredSocket(wrist,wrist,marker,0),"nonfinite marker/invalid scale cannot acquire a socket");
        for(unsigned category:{0u,1u,2u,3u,15u,17u,UINT32_MAX}){
            Check(NativeHandTransfer::OneHanded(true,category)==(category<=2),"typed pistol/revolver/SMG share single-hand inventory eligibility");
            Check(!NativeHandTransfer::OneHanded(false,category),"unknown model/category cannot transfer a firearm");
        }
        NativeHandTransfer::State transfer;NativeHandTransfer::Key tk{1,2,3,4};Vec3 positions[2]={{.1f,0,0},{0,0,0}};float grips[2]{};
        transfer.Step(tk,positions,grips,NativeHandTransfer::OneHanded(true,0),false,1000);grips[0]=1;
        for(unsigned now=1020;now<=3020;now+=20)transfer.Step(tk,positions,grips,NativeHandTransfer::OneHanded(true,0),false,now);
        Check(transfer.hand==0,"typed pistol retains the requested deliberate two-second near-grip transfer");
        Check(transfer.Step(tk,positions,grips,NativeHandTransfer::OneHanded(false,0),false,3040)==1,"lost typed source retires cosmetic alias safely");
        Check(transfer.Step(tk,positions,grips,NativeHandTransfer::OneHanded(true,0),false,3060)==1,"restored source cannot carry an old held grip into a new transfer");
        grips[0]=0;transfer.Step(tk,positions,grips,true,false,3080);grips[0]=1;
        Check(transfer.Step(tk,positions,grips,true,true,3100)==1&&transfer.Step(tk,positions,grips,true,false,3120)==1,
            "reload consumes the transfer edge and requires a new grip after it ends");
    }
    OwnershipChecks();
    SharedLinkChecks();
    HierarchyCacheChecks();
    MeshEntryChecks();
    MeshEntryWindowChecks();
    InlineWorldChecks();
    SpreadChecks();
    ShotSourceChecks();ShotSourceWindowChecks();TwoHandRenderedShotChecks();ShotMathChecks();RenderedShotChecks();PendingMuzzleChecks();NativeOriginChecks();NestedFireChecks();RigidNativeScopeChecks();VisualDiagnosticChecks();RecoilGripChecks();TrackedSocketChecks();
    // Both authored grips keep their complete offsets under independent body
    // yaw and controller pitch, including a rigid child model offset.
    for(int side=0;side<2;++side)for(int yaw=-180;yaw<=180;yaw+=15)for(int pitch=-75;pitch<=75;pitch+=15) {
        const float sign=side?1.f:-1.f;
        const auto raw=Pose(-.71f,.24f,{-1234,168,976});
        const auto solved=Pose(yaw*.0174532925f,pitch*.0174532925f,{-1200+sign*20,150,950});
        const auto grip=Pose(.21f*sign,-.37f,{sign*3,-4,12});
        const auto mesh=NativeWeaponKL2Math::ToWorld(raw,grip);
        const auto rawCopy=raw,solvedCopy=solved,meshCopy=mesh;CameraPose result;
        Check(NativeWeaponKL2Math::Remap(raw,solved,mesh,result),"valid authored weapon grip remaps");
        Check(Near(NativeWeaponKL2Math::ToLocal(solved,result),grip),"full wrist-to-weapon offset survives tracked remap");
        Check(Near(raw,rawCopy)&&Near(solved,solvedCopy)&&Near(mesh,meshCopy),"authored wrist/model poses stay read-only");
        Vec3 point;
        Check(NativeWeaponKL2Math::AimPoint(solved,100,point),"native target accepts finite controller wrist ray");
        Check(Near(Scale(Subtract(point,solved.position),.0001f),solved.basis.right),
              "aim target points 100 metres along actual solved wrist fingers");
    }
    const auto wrist=Pose(.3f,-.2f,{6,7,8}),mesh=Pose(.4f,.5f,{20,15,40});CameraPose output;
    Check(NativeWeaponKL2Math::Remap(wrist,wrist,mesh,output)&&!std::memcmp(&mesh,&output,sizeof(mesh)),
          "untracked unchanged wrist preserves exact mesh bytes");
    const auto sentinel=output;auto invalid=wrist;invalid.position.x=std::numeric_limits<float>::quiet_NaN();
    Check(!NativeWeaponKL2Math::Remap(invalid,wrist,mesh,output),"invalid raw wrist rejected");
    Check(!NativeWeaponKL2Math::Remap(wrist,invalid,mesh,output),"invalid solved wrist rejected");
    Check(!NativeWeaponKL2Math::Remap(wrist,wrist,invalid,output),"invalid authored mesh rejected");
    invalid=wrist;invalid.basis.right=invalid.basis.forward;
    Check(!NativeWeaponKL2Math::Remap(invalid,wrist,mesh,output),"degenerate native grip rejected");
    Check(!std::memcmp(&sentinel,&output,sizeof(output)),"failed remap preserves caller output");
    Vec3 point{1,2,3};const auto pointBefore=point;
    Check(!NativeWeaponKL2Math::AimPoint(wrist,0,point)&&Near(point,pointBefore),"invalid world scale preserves target");
    Check(!NativeWeaponKL2Math::AimPoint(invalid,100,point),"degenerate wrist cannot steer a native shot");
    NativeWeaponKL2Math::SocketArchive archive;NativeWeaponKL2Math::SocketState canonical;
    canonical.valid=true;canonical.key={1,2,3,4,5,6,7,8,1,9,10};canonical.socket.position={1,2,3};
    archive.Remember(canonical);auto restored=canonical;restored.valid=false;
    auto rigReplacement=canonical.key;++rigReplacement.rigModel;
    Check(!RetainsSocket(canonical,rigReplacement,100)&&!archive.Restore(rigReplacement,100,1000,restored),
          "mission rig replacement cannot reuse a different skeleton's grip or MCP frame");
    rigReplacement=canonical.key;++rigReplacement.rigRest;
    Check(!RetainsSocket(canonical,rigReplacement,100)&&!archive.Restore(rigReplacement,100,1000,restored),
          "reused model address with a new skeleton rest allocation cannot reuse the old socket");
    auto restoredKey=canonical.key;restoredKey.scene=9;restoredKey.recenterAck=10;
    Check(archive.Restore(restoredKey,100,1000,restored)&&Near(restored.socket,canonical.socket),"switch back restores previously qualified exact socket in cover");
    auto foreign=restoredKey;++foreign.item;Check(!archive.Restore(foreign,100,1000,restored),"different item cannot borrow socket");
    foreign=restoredKey;++foreign.player;Check(!archive.Restore(foreign,100,1000,restored),"foreign actor cannot borrow socket");
    foreign=restoredKey;foreign.hand=0;Check(!archive.Restore(foreign,100,1000,restored),"native opposite hand cannot borrow socket");
    Check(!archive.Restore(restoredKey,101,1000,restored),"changed world scale rejects socket");
    std::printf("KL2 native weapon: %u checks, %u failures.\n",checks,failures);return failures?1:0;
}
