#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include "profile.hpp"
#include "profile_timing.hpp"
#include "kl2_native_start_layout.hpp"
#include "native_stereo_post_kl2.hpp"
#include "native_stereo_fence_kl2.hpp"
#include "native_colour_kl2.hpp"

// KL2 already has separate player-one/player-two views, filters and draw surfaces.
// Their priority keys are shared by the native layouts. Camera registration
// belongs to the native producer; the render worker only reads the queued provenance.
namespace NativeStereoViewsKL2 {
struct EyeView {
    unsigned eye=0;
    std::uint32_t tick=0;
    std::uint64_t generation=0;
    std::uintptr_t source=0,view=0,owner=0;
};
using Completed=void(*)(const EyeView&);
namespace Detail {
using P=std::uintptr_t;
using Build=void(__thiscall*)(void*,void*);
using Emit=void(__thiscall*)(void*,P,unsigned,P,P,P,unsigned);
using Bind=void(__thiscall*)(void*);
using CameraListMethod=void(__thiscall*)(void*,P);
inline Build build=nullptr;
inline Bind prepare=nullptr;
inline void __fastcall PrepareNext(void* self,void*){
    // Join at DrawEnd, ahead of the native wait and the visibility walk
    // that precedes BuildViews. The game's event is still consumed by KL2.
    NativeStereoFenceKL2::BeginPreparation(reinterpret_cast<P>(self));
    prepare(self);
}
inline Emit emit=nullptr;
inline Bind bind=nullptr;
inline Completed completed=nullptr;
inline Completed ready=nullptr;
inline P image=0;
inline const Kl2NativeStartLayout::Layout* layout=&Kl2NativeStartLayout::Standard;
// The low bit enables the mode. Every transition invalidates both queued slots and the in-flight draw.
inline std::atomic<std::uint64_t> mode{0};
inline std::atomic<bool> installed{false};
struct Views { P left=0,right=0,source=0; };
struct Transaction { Views views{}; P owner=0; std::uint64_t generation=0,mode=0; std::uint32_t tick=0; bool leftEmitted=false,rightEmitted=false; };
inline std::atomic<std::uint64_t> serial{0};
inline thread_local Transaction building{};
inline thread_local EyeView drawing{};
inline thread_local std::uint64_t drawingMode=0;
inline SRWLOCK recordsLock=SRWLOCK_INIT;
inline Transaction records[2]{};
inline unsigned nextRecord=0;
inline Views attached{}; // Native producer thread only.
inline NativeStereoPostKL2::Lease postGrade;
inline P Field(P p,unsigned offset=0){return *reinterpret_cast<const P*>(p+offset);}
inline bool HasWorldCamera(P source){
    if(!source||Field(source)!=image+layout->camera.cameraType||(Field(source,0x64)&1u))return false;
    const float farPlane=*reinterpret_cast<const float*>(source+0x80);
    return farPlane>=10000.f&&farPlane<1.e9f;
}
inline void UpdateRegistration(P draw,P renderer,bool requested){
    const auto count=Field(draw,0x88);
    if(count>32){postGrade.Release(0,image,layout->stereo.postType);attached={};return;}
    P left=0,right=0;
    for(unsigned i=0;i<count;++i){
        const P view=Field(draw,0x8C+i*4);
        if(!view||Field(view)!=image+layout->stereo.viewType||Field(view,0x48)!=renderer)continue;
        const auto priority=Field(view,0x70);
        if(priority==0x40)left=view;
        if(priority==0x41)right=view;
    }
    const bool separateProducer=*reinterpret_cast<const unsigned char*>(draw+0xA8668)!=0;
    NativeStereoFenceKL2::RegistrationTransition transition(separateProducer&&attached.right);
    const P source=left&&Field(left,0x74)==1?Field(left,0x78):0;
    const bool eligible=requested&&!separateProducer&&left&&right&&HasWorldCamera(source)&&NativeStereoFenceKL2::PrepareRenderer(renderer)
        &&NativeStereoPostKL2::Known(Field(left,0xFC),image,layout->stereo.postType)&&NativeStereoPostKL2::Known(Field(right,0xFC),image,layout->stereo.postType)
        &&Field(left,0xFC)!=Field(right,0xFC)
        &&std::memcmp(reinterpret_cast<const void*>(left+0x4C),reinterpret_cast<const void*>(right+0x4C),16)==0;
    if(attached.right){
        // A scene can destroy its view registry. Never touch a pointer retained from the previous scene.
        if(right==attached.right){
            const auto cameras=Field(right,0x74);
            if(eligible&&cameras==1&&Field(right,0x78)==attached.source&&source==attached.source&&left==attached.left){
                postGrade.Update(Field(left,0xFC),Field(right,0xFC),image,layout->stereo.postType);
                return;
            }
            // If co-op attached another camera, remove just the entry this mod added.
            for(unsigned i=0;i<cameras&&cameras<=16;++i){
                if(Field(right,0x78+4*i)!=attached.source)continue;
                reinterpret_cast<CameraListMethod>(image+layout->stereo.removeCamera)(reinterpret_cast<void*>(right),attached.source);
                break;
            }
        }
        postGrade.Release(right==attached.right?Field(right,0xFC):0,image,layout->stereo.postType);attached={};
    }
    if(!eligible||Field(right,0x74)!=0)return;
    reinterpret_cast<CameraListMethod>(image+layout->stereo.addCamera)(reinterpret_cast<void*>(right),source);
    if(Field(right,0x74)==1&&Field(right,0x78)==source){
        attached={left,right,source};postGrade.Update(Field(left,0xFC),Field(right,0xFC),image,layout->stereo.postType);
    }
}
inline void __fastcall BuildViews(void* self,void*,void* renderer){
    // The stock builder mutates scene flags and geometry before its own
    // event wait. Neither registration nor the first write may cross this join.
    NativeStereoFenceKL2::BeforeBuild();
    building={};
    const auto stamp=mode.load(std::memory_order_acquire);
    if((stamp&1)||attached.right){
        UpdateRegistration(reinterpret_cast<P>(self),reinterpret_cast<P>(renderer),(stamp&1)!=0);
        if(attached.right){
            building.views=attached;building.mode=stamp;
            building.generation=serial.fetch_add(1,std::memory_order_relaxed)+1;
            building.tick=static_cast<std::uint32_t>(Field(Field(image+layout->fence.globals),0x44));
        }
    }
    {
        ProfileTiming::Scope profile(ProfileTiming::BuildViews);
        const auto options=RenderReadKL2::submissionRequested.load(std::memory_order_relaxed);
        NativeColourKL2::Scope colour(building.generation&&(options&RenderReadKL2::Colour),options&RenderReadKL2::Verify);
        NativeProducerKL2::Scope producer(building.generation!=0);
        build(self,renderer);
    }
    NativeStereoFenceKL2::EndBuild();
    building={};
}
inline void PublishRecord(const Transaction& tx){
    AcquireSRWLockExclusive(&recordsLock);
    unsigned index=nextRecord;
    for(unsigned i=0;i<2;++i)if(records[i].owner==tx.owner)index=i;
    records[index]=tx; nextRecord=index^1u;
    ReleaseSRWLockExclusive(&recordsLock);
}
inline void __fastcall EmitView(void* self,void*,P queue,unsigned mode,P work,P view,P scratch,unsigned first){
    auto& tx=building;
    const bool left=tx.generation&&view==tx.views.left;
    const bool right=tx.leftEmitted&&view==tx.views.right&&queue==tx.owner;
    if(first&&!tx.generation&&(Detail::mode.load(std::memory_order_relaxed)&1)){
        Transaction unpaired;unpaired.owner=queue;PublishRecord(unpaired);
    }
    const auto before=(left||right)?Field(queue,8):0;
    if(left||right){
        ProfileTiming::Scope profile(left?ProfileTiming::EmitLeft:ProfileTiming::EmitRight);
        emit(self,queue,mode,work,view,scratch,first);
    }else emit(self,queue,mode,work,view,scratch,first);
    if(left){
        tx.owner=queue;tx.leftEmitted=Field(queue,8)>before;tx.rightEmitted=false;
        PublishRecord(tx); // Retire any older transaction using this queue.
    } else if(right){
        tx.rightEmitted=Field(queue,8)>before;
        PublishRecord(tx);
    }
}
inline void __fastcall BindView(void* self,void*){
    if(drawing.generation&&reinterpret_cast<P>(__builtin_return_address(0))==image+layout->stereo.bindSite+16){
        const P state=Field(reinterpret_cast<P>(self),0x114C);
        const P next=Field(state,0xC);
        const auto prior=drawing;
        drawing={};
        if(next&&Field(next)==image+layout->stereo.viewType&&drawingMode==mode.load(std::memory_order_acquire)){
            const auto priority=Field(next,0x70);
            if((prior.eye==0&&priority==0x41)||(prior.eye==1&&priority==0x60))completed(prior);
        }
    }
    bind(self);
}
inline std::uint64_t TicketForDraw(P draw){
    const auto stamp=mode.load(std::memory_order_acquire);
    if(!(stamp&1)||!draw||Field(draw)!=image+layout->stereo.drawType)return 0;
    const auto selector=Field(draw,0xA8694);if(selector>1)return 0;
    const auto owner=Field(draw,0xA868C+4*selector);
    if(!owner||!Field(owner,8))return 0;
    std::uint64_t ticket=0;
    AcquireSRWLockShared(&recordsLock);
    for(const auto& tx:records)if(tx.owner==owner&&tx.mode==stamp&&tx.rightEmitted)ticket=tx.generation;
    ReleaseSRWLockShared(&recordsLock);
    return ticket;
}
inline bool ChangeSlot(P offset,void* expected,void* replacement){
    auto address=reinterpret_cast<void**>(image+offset);
    DWORD previous=0;
    if(!VirtualProtect(address,sizeof(void*),PAGE_READWRITE,&previous))return false;
    void* old=InterlockedCompareExchangePointer(address,replacement,expected);
    DWORD ignored=0;VirtualProtect(address,sizeof(void*),previous,&ignored);
    return old==expected;
}
}
using FenceStats=NativeStereoFenceKL2::Stats;
inline FenceStats FenceSnapshot(){return NativeStereoFenceKL2::Snapshot();}
inline bool CanPublish(std::uint64_t generation){return NativeStereoFenceKL2::CanPublish(generation);}
inline bool Resolve(std::uintptr_t view,std::uintptr_t owner,EyeView& out){
    using namespace Detail;
    const auto stamp=mode.load(std::memory_order_acquire);
    if(!(stamp&1)||!view||!owner)return false;
    bool matched=false;
    AcquireSRWLockShared(&recordsLock);
    for(const auto& tx:records){
        if(tx.mode!=stamp||tx.owner!=owner||!tx.rightEmitted||(view!=tx.views.left&&view!=tx.views.right))continue;
        out={static_cast<unsigned>(view==tx.views.right),tx.tick,tx.generation,tx.views.source,view,owner};
        matched=true;break;
    }
    ReleaseSRWLockShared(&recordsLock);
    return matched;
}
inline void MarkApplied(const EyeView& eye){
    using namespace Detail;
    const auto stamp=mode.load(std::memory_order_acquire);
    if(!(stamp&1)||!eye.generation||eye.eye>1)return;
    AcquireSRWLockShared(&recordsLock);
    for(const auto& tx:records){
        if(tx.mode!=stamp||tx.owner!=eye.owner||tx.generation!=eye.generation||tx.views.source!=eye.source)continue;
        if(!tx.rightEmitted||(eye.eye?tx.views.right:tx.views.left)!=eye.view)continue;
        drawing=eye;drawingMode=stamp;break;
    }
    ReleaseSRWLockShared(&recordsLock);
}
inline void ViewReady(const EyeView& eye){
    using namespace Detail;
    if(ready&&eye.eye==1&&drawing.eye==1&&drawing.generation==eye.generation&&drawing.owner==eye.owner&&
       drawing.view==eye.view&&drawingMode==mode.load(std::memory_order_acquire))ready(eye);
}
inline void OnPresent(){Detail::drawing={};}
inline void SetEnabled(bool value){
    using namespace Detail;
    value=value&&installed.load(std::memory_order_acquire);
    auto stamp=mode.load(std::memory_order_relaxed);
    while(bool(stamp&1)!=value){
        if(mode.compare_exchange_weak(stamp,stamp+1,std::memory_order_acq_rel)){
            if(!value)NativeStereoFenceKL2::Cancel();
            break;
        }
    }
}
inline bool Install(Completed callback,Completed onReady=nullptr,NativeStereoFenceKL2::Detail::Probe poll=nullptr){
    using namespace Detail;
    if(installed)return callback==completed&&onReady==ready;
    wchar_t file[MAX_PATH]{};ExecutableIdentity identity;
    const DWORD n=GetModuleFileNameW(nullptr,file,MAX_PATH);
    if(!callback||!n||n>=MAX_PATH||!InspectExecutable(file,identity))return false;
    const auto* profile=Kl2NativeStartLayout::Find(identity);
    if(!profile)return false;
    image=reinterpret_cast<P>(GetModuleHandleW(nullptr));
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t bytes){
        SIZE_T count=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(image+rva),out,bytes,&count)&&count==bytes;
    };
    const auto base=static_cast<std::uint32_t>(image);
    if(!Kl2NativeStartLayout::StereoSites(readRva,profile->stereo)||
       !Kl2NativeStartLayout::StereoSlots(readRva,base,profile->stereo)||
       (profile!=&Kl2NativeStartLayout::Standard&&!Kl2NativeStartLayout::StereoRegistration(readRva,base,*profile)))return false;
    layout=profile;
    build=reinterpret_cast<Build>(image+layout->stereo.build.entry);
    emit=reinterpret_cast<Emit>(image+layout->stereo.emit.entry);
    bind=reinterpret_cast<Bind>(image+layout->stereo.bind.entry);
    completed=callback;ready=onReady;
    struct Hook { P slot;void* original;void* replacement; };
    const Hook hooks[]={
        {layout->stereo.bind.slot,reinterpret_cast<void*>(bind),reinterpret_cast<void*>(&BindView)},
        {layout->stereo.emit.slot,reinterpret_cast<void*>(emit),reinterpret_cast<void*>(&EmitView)},
        {layout->stereo.build.slot,reinterpret_cast<void*>(build),reinterpret_cast<void*>(&BuildViews)}};
    unsigned i=0;
    for(;i<3;++i)if(!ChangeSlot(hooks[i].slot,hooks[i].original,hooks[i].replacement))break;
    NativeStereoFenceKL2::Detail::wakePoll=poll;
    if(i!=3||!NativeStereoFenceKL2::Install(image,TicketForDraw,layout->fence)){
        while(i){--i;ChangeSlot(hooks[i].slot,hooks[i].replacement,hooks[i].original);}
        return false;
    }
    if(profile==&Kl2NativeStartLayout::Standard){
        NativeProducerKL2::Install(image,readRva);
        if((NativeProducerKL2::requested.load()&NativeProducerKL2::Delivery)||
           (NativeProducerKL2::pacing.load()&NativeProducerKL2::LateCopy))
            NativeStereoFenceKL2::Detail::InstallIdle(image,readRva,poll);
    }
    // Optional producer boundary, verified independently of the normal
    // stereo hooks. A different renderer keeps the synchronous fence.
    constexpr unsigned char entry[]={0x56,0x8b,0xf1,0x80,0xbe,0xb5,0x11,0,0,0,0x0f,0x84,0xb6,0,0,0};
    constexpr unsigned char wait[]={0x8b,0x86,0xc4,0x11,0,0,0x6a,0xff,0x50,0xff,0x15,0x3c,2,0xb1,0};
    constexpr unsigned char walk[]={0x8b,0x8e,0xfc,0,0,0,0x8b,0x11,0x8b,0x42,0x44,0xff,0xd0,
        0x8b,0x8e,0xfc,0,0,0,0x8b,0x11,0x8b,0x42,0x40,0x56,0xff,0xd0};
    if(profile==&Kl2NativeStartLayout::Standard&&Kl2NativeStartLayout::Bytes(readRva,0x59ac0,entry)&&
       Kl2NativeStartLayout::Bytes(readRva,0x59b11,wait)&&Kl2NativeStartLayout::Bytes(readRva,0x26bb27,walk)&&
       Kl2NativeStartLayout::Pointer(readRva,0x7974f8,base,0x59ac0)){
        prepare=reinterpret_cast<Bind>(image+0x59ac0);
        if(ChangeSlot(0x7974f8,reinterpret_cast<void*>(prepare),reinterpret_cast<void*>(&PrepareNext)))
            NativeStereoFenceKL2::QualifyProducer(image+0x797454);
    }
    if(profile==&Kl2NativeStartLayout::Standard&&IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE)&&
       NativeColourKL2::Qualified(readRva)){
        NativeColourKL2::image=image;
        auto* conversion=reinterpret_cast<void*>(image+NativeColourKL2::Entry);
        if(MH_CreateHook(conversion,reinterpret_cast<void*>(&NativeColourKL2::Convert),
                         reinterpret_cast<void**>(&NativeColourKL2::original))==MH_OK&&MH_EnableHook(conversion)!=MH_OK)
            MH_RemoveHook(conversion);
    }
    if(profile==&Kl2NativeStartLayout::Standard&&IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE))
        NativeMaterialKL2::Install(image,readRva);
    installed=true;return true;
}
}
