#include "native_hands_kl2_profile.hpp"
#include "native_head_math.hpp"
#include "native_head_kl2_ownership.hpp"
#include <cstdio>
#include <cstring>
#include <map>

namespace {
unsigned checks=0,failures=0;
void Check(bool value,const char* label){++checks;if(!value){++failures;std::printf("FAIL: %s\n",label);}}
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    template<class T> void Put(std::uintptr_t address,const T& value) {
        const auto* p=reinterpret_cast<const unsigned char*>(&value);
        for(std::size_t i=0;i<sizeof(value);++i)bytes[address+i]=p[i];
    }
    bool Read(std::uintptr_t address,void* output,std::size_t count) const {
        auto* p=static_cast<unsigned char*>(output);
        for(std::size_t i=0;i<count;++i){const auto it=bytes.find(address+i);if(it==bytes.end())return false;p[i]=it->second;}
        return true;
    }
};
void HeadMaskChecks() {
    using NativeCameraMath::Vec3;
    {
        NativeHeadMath::AuthoredHeadView view;
        const auto show=[&](unsigned pair,Vec3 eye,unsigned now=100){return view.Original(1,2,3,4,pair,now,eye,{0,0,0},100);};
        Check(!show(1,{0,0,0}),"authored head still hidden when eye is inside it");
        Check(!show(2,{0,0,30}),"conservative head envelope includes its boundary");
        Check(show(3,{0,0,30.01f}),"authored native head retained when safely outside eye envelope");
        Check(show(3,{0,0,0}),"second eye shares one authored head decision in the same pair");
        Check(!show(4,{0,0,0}),"next pair restores inside-head protection");
        Check(!view.Original(1,2,0,4,5,100,{0,0,100},{0,0,0},100),"normal first person cannot reveal its head from this policy");
        Check(!view.Original(0,2,3,4,5,100,{0,0,100},{0,0,0},100),"unknown player does not reveal authored head");
        Check(!view.Original(1,0,3,4,5,100,{0,0,100},{0,0,0},100),"unknown rig does not reveal authored head");
        Check(!view.Original(1,2,3,UINT32_MAX,5,100,{0,0,100},{0,0,0},100),"unknown calibration cannot reveal head");
        Check(!view.Original(1,2,3,4,0,100,{0,0,100},{0,0,0},100),"unknown pair cannot reveal head");
        Check(!view.Original(1,2,3,4,5,100,{0,0,100},{0,0,0},0),"unknown world scale cannot reveal head");
        Check(show(6,{0,0,100})&&!show(6,{0,0,0},201),"expired pair decision cannot remain visible inside the head");
        Check(show(7,{0,0,100})&&!view.Original(1,2,3,4,7,100,{0,0,0},{0,0,0},200),"changed scale invalidates same-pair visibility");
        Check(!view.Original(1,2,3,4,8,100,{std::numeric_limits<float>::quiet_NaN(),0,100},{0,0,0},100),"nonfinite eye keeps head hidden");
        Check(!view.Original(1,2,3,4,8,100,{0,0,100},{0,std::numeric_limits<float>::infinity(),0},100),"nonfinite native head keeps it hidden");
    }
    // Original live Lynch resource (read-only inspection, 2026-10-27):
    // HEAD=7, NECK=5, neck1=6, neck muscle=94, arm roots=10/18.
    const std::uint32_t parents[]={255,0,1,2,3,4,5,6,7,4,9,10,11,12,10,14,9,4,17,18,19,20,18,22,17,3,1,1,27,28,29,1,31,32,33,0,7,36,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,52,7,7,7,7,7,7,7,7,12,62,63,12,65,66,12,68,69,12,71,72,12,74,75,20,77,78,20,80,81,20,83,84,20,86,87,20,89,90,4,4,4,1,1,1,1,1,1,28,32};
    constexpr unsigned count=sizeof(parents)/sizeof(parents[0]);
    NativeHeadMath::Mask mask;
    Check(NativeHeadMath::BuildMask(count,parents,7,5,94,10,18,mask),"live Lynch head family resolves");
    Check(mask.pivot==5&&mask.includesNeck&&mask.includesHelper,"neck and separate named helper use the neck pivot");
    Check(mask.count==31,"all live head/neck/facial/helper influences included");
    for(unsigned i:{5u,6u,7u,8u,36u,37u,53u,61u,94u})Check(mask.bones[i],"head and neck influences are hidden");
    for(unsigned i:{1u,4u,9u,10u,12u,16u,17u,18u,20u,24u,31u,62u,77u,92u,93u})
        Check(!mask.bones[i],"torso, shoulders, arms, fingers and unrelated helpers remain visible");
    std::array<float,12> collapsed;
    const Vec3 pivot{17,156,-3};
    Check(NativeHeadMath::CollapseMatrix(pivot,collapsed),"finite neck collapse matrix produced");
    const auto transform=[](const std::array<float,12>& matrix,Vec3 point) {
        return Vec3{matrix[0]*point.x+matrix[1]*point.y+matrix[2]*point.z+matrix[3],
                    matrix[4]*point.x+matrix[5]*point.y+matrix[6]*point.z+matrix[7],
                    matrix[8]*point.x+matrix[9]*point.y+matrix[10]*point.z+matrix[11]};
    };
    const auto close=[](Vec3 a,Vec3 b){return std::fabs(a.x-b.x)<.0001f&&std::fabs(a.y-b.y)<.0001f&&std::fabs(a.z-b.z)<.0001f;};
    // Arbitrary vertices and weights spanning the previously uncollapsed
    // neck/helper influences must produce the same position: zero-area mesh.
    for(unsigned i=0;i<=100;++i) {
        const float w=float(i)/100.f;
        const Vec3 a=transform(collapsed,{float(i),172+float(i),-float(i)});
        const Vec3 b=transform(collapsed,{-float(i),190-float(i),float(i)});
        Check(close(NativeCameraMath::Add(NativeCameraMath::Scale(a,w),NativeCameraMath::Scale(b,1-w)),pivot),
              "head/neck blended vertices collapse to one shared point");
    }
    const auto unchanged=collapsed;
    Check(!NativeHeadMath::CollapseMatrix({NAN,0,0},collapsed)&&collapsed==unchanged,"invalid collapse point preserves palette");
    NativeHeadMath::Mask fallback;
    Check(NativeHeadMath::BuildMask(count,parents,7,128,128,10,18,fallback)&&fallback.pivot==7&&
          !fallback.includesNeck&&!fallback.bones[5]&&!fallback.bones[94],"unknown neck topology falls back to verified head subtree");
    Check(NativeHeadMath::BuildMask(count,parents,7,5,9,10,18,fallback)&&!fallback.includesHelper&&!fallback.bones[9],
          "arm/clavicle branch cannot be accepted as a neck helper");
    Check(NativeHeadMath::BuildMask(count,parents,7,4,94,10,18,fallback)&&fallback.pivot==7,
          "ancestor containing arms cannot become a neck collapse root");
    const auto saved=mask;
    Check(!NativeHeadMath::BuildMask(count,parents,7,5,94,7,18,mask)&&!std::memcmp(&saved,&mask,sizeof(mask)),
          "head family containing an arm is rejected without changing output");
    std::array<std::uint32_t,count> invalid;std::memcpy(invalid.data(),parents,sizeof(parents));invalid[6]=7;
    Check(!NativeHeadMath::BuildMask(count,invalid.data(),7,5,94,10,18,mask),"cyclic/non-topological bone hierarchy rejected");
    Check(!NativeHeadMath::BuildMask(count,parents,0,5,94,10,18,mask),"root bone cannot hide the whole body");
    const NativeCameraMath::CameraPose centre{{{1,0,0},{0,1,0},{0,0,-1}},{-2000,160,3000}};
    NativeCameraMath::CameraPose hidden;
    Check(NativeHeadMath::CollapseWorld(centre,100,hidden),"head accessory has a finite draw-local collapse WORLD");
    const auto& basis=hidden.basis;
    const std::array<float,12> world={basis.right.x,basis.up.x,basis.forward.x,hidden.position.x,
        basis.right.y,basis.up.y,basis.forward.y,hidden.position.y,basis.right.z,basis.up.z,basis.forward.z,hidden.position.z};
    for(const Vec3 vertex: {Vec3{0,0,0},Vec3{1000,-8000,42},Vec3{-100000,9000,-5000}}) {
        const auto point=transform(world,vertex);
        Check(close(point,hidden.position)&&NativeCameraMath::Dot(NativeCameraMath::Subtract(point,centre.position),centre.basis.forward)<-99.f,
              "every deformed/billboard/rigid hair vertex maps behind the active eye regardless of its source position");
    }
    const auto lastHidden=hidden;
    Check(!NativeHeadMath::CollapseWorld(centre,NAN,hidden)&&!std::memcmp(&hidden,&lastHidden,sizeof(hidden)),
          "invalid collapse distance preserves caller WORLD");
}
void HeadHierarchyCacheChecks() {
    namespace Own=NativeHeadKL2Ownership;Memory memory;
    Own::Snapshot snapshot;snapshot.player=0x230000;snapshot.component=0x240000;snapshot.count=1;
    constexpr std::uint32_t head=0x250000,root=0x300000;
    snapshot.records[0].geometry=head;snapshot.records[0].role=7;
    memory.Put(snapshot.player+0x88,std::uint32_t(snapshot.component));memory.Put(snapshot.component+0x14,std::uint32_t{1});
    memory.Put(snapshot.component+0x18,snapshot.records[0]);memory.Put(head+0x60,std::uint32_t{0});memory.Put(head+0x50,root);
    for(unsigned n=0;n<4;++n)memory.Put(root+n*0x100+0x50,std::uint32_t(n?root+(n-1)*0x100:0));
    for(unsigned n=0;n<200;++n)memory.Put(0x500000+n*0x100+0x50,std::uint32_t(root+3*0x100));
    unsigned reads=0;const auto reader=[&](std::uintptr_t at,void* out,std::size_t size){++reads;return memory.Read(at,out,size);};
    Own::Match match;Own::Reject reason;Own::NegativeAncestors negatives;
    for(unsigned n=0;n<200;++n)Check(!Own::Resolve(snapshot,0x500000+n*0x100,reader,match,reason),"uncached scene siblings never authorize head hiding");
    const auto baseline=reads;reads=0;
    for(unsigned n=0;n<200;++n)Check(!Own::Resolve(snapshot,0x500000+n*0x100,reader,match,reason,&negatives,1),"cached scene siblings never authorize head hiding");
    Check(reads<baseline/3,"shared head ancestor negatives remove over two thirds of reader calls");
    Check(Own::Resolve(snapshot,head,reader,match,reason,&negatives,1),"exact head record wins before its negative scene parent");
    // The exact-record check also wins if a new snapshot explicitly names a
    // previously negative root; the positive proof must still be fresh.
    auto changed=snapshot;changed.records[0].geometry=root;memory.Put(changed.component+0x18,changed.records[0]);memory.Put(root+0x60,std::uint32_t{0});
    Check(Own::Resolve(changed,root,reader,match,reason,&negatives,1),"negative root cannot bypass an explicit current head attachment");
    memory.Put(changed.player+0x88,std::uint32_t(changed.component+4));
    Check(!Own::Resolve(changed,root,reader,match,reason,&negatives,1)&&reason==Own::Reject::Stale,"cached head candidate still rejects replaced component");
    Check(!negatives.Contains(root,snapshot,2),"new head generation cannot inherit ancestry rejection");
    changed=snapshot;changed.component++;Check(!negatives.Contains(root,changed,1),"component scope isolates negative ancestry");
    constexpr std::uint32_t cycle=0x800000,missing=0x810000;memory.Put(cycle+0x50,cycle);
    Check(!Own::Resolve(snapshot,cycle,reader,match,reason,&negatives,1)&&!negatives.Contains(cycle,snapshot,1),"cyclic head hierarchy cannot seed negatives");
    Check(!Own::Resolve(snapshot,missing,reader,match,reason,&negatives,1)&&!negatives.Contains(missing,snapshot,1),"failed head hierarchy read cannot seed negatives");
}
void HeadAttachmentChecks() {
    namespace Own=NativeHeadKL2Ownership;
    constexpr std::uint32_t image=0x400000,data=0x2000000,player=0x53B01C40,model=0x53F29890;
    constexpr std::uint32_t component=0x5B353C00,head=0x323447B0,gun=0x327534B0,owner=0x2100000;
    constexpr std::uint32_t child=0x2200000,grandchild=0x2300000,foreign=0x2400000;
    Memory memory;
    memory.Put(image+0x9D265C,data);memory.Put(data,image+0x7BEE6Cu);
    memory.Put(data+0x898,std::int8_t(0));memory.Put(data+0x828,player);
    memory.Put(player,image+0x7B45F4u);memory.Put(player+0x70,model);memory.Put(player+0x88,component);
    memory.Put(component+0x14,std::uint32_t(2));
    Own::Record first;first.geometry=head;first.role=7;
    Own::Record second;second.geometry=gun;second.role=31;
    memory.Put(component+0x18,first);memory.Put(component+0x18+0x44,second);
    memory.Put(head+0x60,owner);memory.Put(head+0x50,std::uint32_t(0));memory.Put(owner+4,head);
    memory.Put(child+0x50,head);memory.Put(grandchild+0x50,child);
    memory.Put(gun+0x50,std::uint32_t(0));memory.Put(foreign+0x50,std::uint32_t(0));
    const auto reader=[&](std::uintptr_t at,void* out,std::size_t n){return memory.Read(at,out,n);};
    std::uintptr_t current=0;
    Check(Own::CurrentPlayer(image,reader,current)&&current==player,"head ownership resolves the exact local actor");
    Own::Snapshot snapshot;
    Check(Own::Capture(player,reader,snapshot)&&snapshot.count==2,"KL2 raw attachment snapshot resolves");
    Check(snapshot.records[0].geometry==head&&snapshot.records[0].role==7&&
          snapshot.records[1].geometry==gun&&snapshot.records[1].role==31,
          "actual saved HEAD/gun slots use native 0x44 stride and raw geometry pointers");
    Own::Match match;Own::Reject reason=Own::Reject::World;
    Check(Own::Resolve(snapshot,head,reader,match,reason)&&match.root==head&&match.owner==owner&&
          match.role==7&&reason==Own::Reject::None,"exact local HEAD root accepted");
    Check(Own::Resolve(snapshot,child,reader,match,reason)&&match.root==head,"separate child hair/mesh accepted by actual parent link");
    Check(Own::Resolve(snapshot,grandchild,reader,match,reason),"bounded nested head GROUP geometry accepted");
    const auto original=memory;
    Check(!Own::Resolve(snapshot,gun,reader,match,reason)&&reason==Own::Reject::Geometry,"held gun cannot become a head attachment");
    Check(!Own::Resolve(snapshot,foreign,reader,match,reason)&&reason==Own::Reject::Geometry,"NPC/scene geometry is not hidden by class or proximity");
    memory.Put(child+0x50,grandchild);
    Check(!Own::Resolve(snapshot,grandchild,reader,match,reason)&&reason==Own::Reject::Hierarchy,"cyclic geometry hierarchy rejected");memory=original;
    memory.Put(owner+4,gun);
    Check(!Own::Resolve(snapshot,head,reader,match,reason)&&reason==Own::Reject::Hierarchy,"separate head object's backlink must match exact attached root");memory=original;
    memory.Put(head+0x60,std::uint32_t(0));
    Check(Own::Resolve(snapshot,head,reader,match,reason),"bare native head geometry remains authorized by the exact attachment record");memory=original;
    memory.Put(head+0x60,player);
    Check(Own::Resolve(snapshot,head,reader,match,reason),"second actor-owned HEAD geometry does not require actor+4 to equal its primary root");memory=original;
    memory.Put(player+0x88,std::uint32_t(component+4));
    Check(!Own::Resolve(snapshot,head,reader,match,reason)&&reason==Own::Reject::Stale,"replaced attachment component invalidates cached ownership");memory=original;
    memory.Put(component+0x14,std::uint32_t(0));
    Check(!Own::Resolve(snapshot,head,reader,match,reason)&&reason==Own::Reject::Stale,"detached head record cannot hide recycled geometry");memory=original;
    first.role=31;memory.Put(component+0x18,first);
    Check(!Own::Resolve(snapshot,head,reader,match,reason)&&reason==Own::Reject::Stale,"changed attachment role invalidates head authorization");
    Own::Snapshot nonHead;Check(Own::Capture(player,reader,nonHead),"non-head attachments still have a valid native snapshot");
    Check(!Own::Resolve(nonHead,head,reader,match,reason)&&reason==Own::Reject::NoHeadSlot,"hand/body attachments are explicitly rejected");memory=original;
    first.role=36;memory.Put(component+0x18,first);Check(Own::Capture(player,reader,snapshot),"head-attacher role snapshot captured");
    Check(Own::Resolve(snapshot,head,reader,match,reason)&&match.role==36,"native head-attacher role is supported");memory=original;
    memory.Put(component+0x14,std::uint32_t(13));
    const auto previous=snapshot;
    Check(!Own::Capture(player,reader,snapshot)&&snapshot.count==previous.count&&snapshot.records[0].role==previous.records[0].role,
          "oversized native attachment list rejects without changing snapshot");memory=original;
    snapshot.count=13;
    Check(!Own::Resolve(snapshot,head,reader,match,reason)&&reason==Own::Reject::AttachmentRead,"malformed snapshot bounded before record traversal");
    memory.Put(data+0x898,std::int8_t(-1));
    Check(!Own::CurrentPlayer(image,reader,current),"head ownership rejects absent local slot");memory=original;
    memory.Put(player,image+0x7B45F8u);
    Check(!Own::CurrentPlayer(image,reader,current),"head ownership rejects an unverified player class");memory=original;
    for(unsigned i=0;i<static_cast<unsigned>(Own::Reject::Count);++i)
        Check(std::strcmp(Own::RejectName(static_cast<Own::Reject>(i)),"unknown"),"head rejection reason has a stable diagnostic name");
}
}
int main() {
    using NativeGeometryKL2::StereoScope;
    NativeGeometryKL2::StereoDraw draws;
    const StereoScope scope{35,22,8,0x12340,0x19600,0x24400,4,35,1};
    draws.Begin(scope,16,0);draws.Begin(scope,18,0);draws.Begin(scope,20,1);
    Check(draws.Tag(20,1,8,4)==16,"repeated states share negatives within the same stereo pair");
    Check(draws.Tag(20,0,8,4)==20&&draws.Tag(20,1,9,4)==20&&draws.Tag(20,1,8,5)==20&&
          draws.Tag(21,1,8,4)==21,"pose buffer, ownership, scene and stale generations isolate negatives");
    for(unsigned field=0;field<9;++field){
        auto changed=scope;
        switch(field){
        case 0:++changed.transaction;break;
        case 1:++changed.pair;break;
        case 2:++changed.epoch;break;
        case 3:++changed.actor;break;
        case 4:++changed.model;break;
        case 5:++changed.rest;break;
        case 6:++changed.scene;break;
        case 7:++changed.reference;break;
        case 8:changed.slot=0;break;
        }
        draws.Begin(scope,23,0);draws.Begin(changed,24,1);
        Check(draws.Tag(24,changed.slot,changed.epoch,changed.scene)==24,"changed scope cannot borrow an earlier exclusion");
    }
    draws.Begin({},27,0);draws.Begin({},28,1);
    Check(draws.Tag(28,2,0,0)==28,"no transaction keeps the per-draw path");
    NativeHeadKL2Ownership::Snapshot originalSet{};
    originalSet.player=1;originalSet.component=2;originalSet.count=1;
    originalSet.records[0].geometry=0x30000;originalSet.records[0].role=7;
    auto changedSet=originalSet;
    Check(NativeHeadKL2Ownership::SameAttachments(originalSet,changedSet),"same head roots");
    changedSet.records[0].geometry=0x40000;
    Check(!NativeHeadKL2Ownership::SameAttachments(originalSet,changedSet),"replacing an attachment invalidates exclusions");
    changedSet=originalSet;changedSet.records[0].role=36;
    Check(!NativeHeadKL2Ownership::SameAttachments(originalSet,changedSet),"changing a role invalidates exclusions");
    HeadMaskChecks();
    HeadAttachmentChecks();
    HeadHierarchyCacheChecks();
    using namespace NativeHandsKL2Profile;
    const PaletteBinding binding{11,2,0x10000,0x20000,2,false};
    float uploaded[24]{},pending[24]{};
    Check(binding.Identical(binding,uploaded,pending),"identical active rows leave native GPU selection intact");
    pending[23]=1;
    Check(!binding.Identical(binding,uploaded,pending),"the last float also forces a fresh upload");
    pending[23]=0;
    for(unsigned i=0;i<6;++i){
        auto changed=binding;
        switch(i){
        case 0:++changed.generation;break;
        case 1:++changed.epoch;break;
        case 2:++changed.entry;break;
        case 3:++changed.cache;break;
        case 4:--changed.count;break;
        case 5:changed.shadow=true;break;
        }
        Check(!binding.Identical(changed,uploaded,pending),"changed bind context invalidates identical rows");
    }
    Check(PaletteEntryPage(0x10000)&&PaletteEntryPage(0x11f00),"live binder offsets on one page");
    Check(!PaletteEntryPage(0x11e80)&&!PaletteEntryPage(0x11f01)&&!PaletteEntryPage(0xfffffff0)&&
          !PaletteEntryPage(0),"cross-page, unaligned and invalid entries use the guarded reader");
    constexpr std::uint32_t image=0x400000,data=0x2000000,player=0x2100000,model=0x2200000;
    constexpr std::uint32_t entry=0x2300000,geometry=0x2400000,cache=0x2500000,state=0x2600000;
    Memory memory;
    memory.Put(image+0x9D265C,data);memory.Put(data,image+0x7BEE6Cu);
    memory.Put(data+0x898,std::int8_t(3));memory.Put(data+0x828+3*4,player);
    memory.Put(player,image+0x7B45F4u);memory.Put(player+0x70,model);
    memory.Put(entry,image+0x799FD0u);memory.Put(entry+0x198,geometry);memory.Put(geometry+0x60,player);
    memory.Put(entry+0x258,cache);memory.Put(entry+0x268,std::uint32_t(92));
    // +264 is a timestamp, deliberately different from the actual bone count.
    memory.Put(entry+0x264,std::uint32_t(1234567));memory.Put(model+0x4A0,std::uint32_t(104));
    memory.Put(model+4,std::uint32_t(0x2700000));memory.Put(model+0x10,std::uint32_t(0x2800000));
    memory.Put(image+0xAF4D80,std::uint32_t(1));
    memory.Put(entry+0x15C+4,std::uint32_t(0));memory.Put(state+0x3CC,cache+0x90u);
    NativeCameraMath::CameraPose root{{{0,0,1},{0,1,0},{1,0,0}},{120,30,-900}};
    memory.Put(entry+0x20+sizeof(root),root);
    const auto reader=[&](std::uintptr_t at,void* out,std::size_t n){return memory.Read(at,out,n);};
    OwnedDraw draw;
    Check(Resolve(image,entry,state,reader,draw),"pinned local-player GPU draw resolves");
    Check(draw.player==player&&draw.model==model&&draw.cache==cache&&draw.paletteCount==92&&draw.modelCount==104,
          "native palette count comes from +268 and owned model metadata agrees");
    Check(!std::memcmp(&draw.root,&root,sizeof(root)),"GPU root comes from +20+48*GPUIndex");
    Check(Resolve(image,entry,0,reader,draw),"read-only head inspection can resolve without renderer state");
    const auto original=memory;const auto sentinel=draw;
    {
        OwnedDraw fast;
        Check(Resolve(image,entry,state,reader,fast,Layout::Standard,true)&&fast.player==player,
              "partial entry and slot windows keep narrow validation");
        for(unsigned i=0;i<0x26C;++i)memory.bytes.try_emplace(entry+i,0);
        for(unsigned i=0;i<0x71;++i)memory.bytes.try_emplace(data+0x828+i,0);
        unsigned reads=0;
        auto counted=[&](auto at,void* out,std::size_t n){++reads;return reader(at,out,n);};
        Check(Resolve(image,entry,state,counted,fast,Layout::Standard,true)&&fast.player==player&&
              !std::memcmp(&fast.root,&root,sizeof root)&&fast.paletteCount==92&&reads<=12,
              "batched binder reads preserve the active root, actor and count");
        memory.Put(geometry+0x60,std::uint32_t(player+4));
        Check(!Resolve(image,entry,state,reader,fast,Layout::Standard,true),"new NPC owner is always read live");
        memory.Put(geometry+0x60,player);memory.Put(entry+0x160,std::uint32_t(1));
        Check(!Resolve(image,entry,state,reader,fast,Layout::Standard,true),"active instances reject grouped reads");
        memory.Put(entry+0x160,std::uint32_t(0));memory.Put(data+0x898,std::int8_t(-1));
        Check(!Resolve(image,entry,state,reader,fast,Layout::Standard,true),"bad slot in a complete window fails closed");
        memory=original;
    }
    const auto reject=[&](const char* label) {
        OwnedDraw output=sentinel;
        Check(!Resolve(image,entry,state,reader,output),label);
        Check(!std::memcmp(&output,&sentinel,sizeof(output)),"rejected draw preserves caller output");
    };
    memory.Put(geometry+0x60,std::uint32_t(player+4));reject("NPC geometry cannot receive the player's hands");memory=original;
    memory.Put(data+0x898,std::int8_t(-1));reject("missing local slot rejected");memory=original;
    memory.Put(data+0x898,std::int8_t(28));reject("actor index outside embedded table rejected");memory=original;
    memory.Put(player,image+0x7B45F8u);reject("unverified player vtable rejected");memory=original;
    memory.Put(entry,image+0x79A00Cu);reject("rigid weapon binder is not a skin palette");memory=original;
    memory.Put(state+0x3CC,std::uint32_t(cache+0x94));reject("unexpected bound palette rejected");memory=original;
    memory.Put(entry+0x15C+4,std::uint32_t(1));reject("instanced body geometry rejected");memory=original;
    memory.Put(image+0xAF4D80,std::uint32_t(2));reject("invalid GPU buffer index rejected");memory=original;
    memory.Put(entry+0x268,std::uint32_t(105));reject("palette cannot exceed actual model bone count");memory=original;
    memory.Put(model+0x4A0,std::uint32_t(129));reject("unsupported oversized rig rejected");memory=original;
    root.basis.up={0,0,0};memory.Put(entry+0x20+sizeof(root),root);reject("corrupt native root rejected");memory=original;
    memory.bytes.erase(model+4);reject("stale model pointer rejected");memory=original;
    const auto& regional=Kl2NativeStartLayout::LowViolence;
    memory.Put(image+regional.player.data,data);memory.Put(data,image+regional.player.dataType);
    memory.Put(player,image+regional.player.playerType);memory.Put(entry,image+regional.skeleton.bonesType);
    memory.Put(image+regional.camera.gpuIndex,std::uint32_t(1));
    Check(Resolve(image,entry,state,reader,draw,regional)&&draw.player==player&&draw.paletteCount==92,
          "regional skeleton resolves the same draw relationship through its own types and GPU index");
    Check(!Resolve(image,entry,state,reader,draw),"standard layout rejects regional player and palette");
    memory.Put(entry,image+Kl2NativeStartLayout::Standard.skeleton.bonesType);
    Check(!Resolve(image,entry,state,reader,draw,regional),"regional draw rejects a wrong palette type");
    std::printf("KL2 native skeletal ownership/head hiding: %u checks, %u failures (%u-bit fixture).\n",checks,failures,unsigned(sizeof(void*)*8));
    return failures?1:0;
}
