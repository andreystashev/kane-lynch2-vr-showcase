#pragma once

#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include "MinHook.h"
#include "render_dispatch_kl2.hpp"
#include "render_read_kl2.hpp"
#include "native_material_kl2.hpp"
#include "native_producer_kl2.hpp"
#include "render_counters_kl2.hpp"
#include "kl2_native_start_layout.hpp"

namespace NativeStereoFenceKL2 {
using Ptr=std::uintptr_t;
using FindTicket=std::uint64_t(*)(Ptr draw);
struct Stats { std::uint64_t waits=0,timeouts=0;double medianMs=0,worstMs=0;
    // Summed separately to measure producer work outside the native wait.
    std::uint64_t waitUs=0,gaps=0,gapUs=0,producerCpuUs=0;
    std::uint64_t splits=0,parallelUs=0,tailUs=0,beforeBuildUs=0;
};
inline std::uint64_t ThreadUs(){
    FILETIME create{},exit{},kernel{},user{};
    if(!GetThreadTimes(GetCurrentThread(),&create,&exit,&kernel,&user))return UINT64_MAX;
    const auto ticks=[](FILETIME t){return (std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    return (ticks(kernel)+ticks(user))/10;
}
namespace Detail {
using Signal=BOOL(WINAPI*)(HANDLE);
using Consume=Ptr(__cdecl*)(Ptr);
inline Signal nativeSignal=nullptr;
inline Consume consume=nullptr;
inline Ptr image=0;
inline auto layout=Kl2NativeStartLayout::Standard.fence;
inline HANDLE returned=nullptr;
inline FindTicket findTicket=nullptr;
inline thread_local std::uint64_t workerTicket=0;
inline std::atomic<Ptr> waitingRenderer{0},waitingDraw{0};
inline std::atomic<std::uint64_t> pending{0},done{0},cancelledThrough{0};
inline SRWLOCK statsLock=SRWLOCK_INIT;
inline Stats totals{};
inline std::array<double,64> durations{};
inline LARGE_INTEGER frequency{};
inline SRWLOCK dispatchLifetime=SRWLOCK_INIT;
inline SRWLOCK workerLock=SRWLOCK_INIT;
inline Ptr pinnedRenderer=0;
inline DWORD pinnedId=0;
inline HANDLE pinnedThread=nullptr;
inline Ptr Field(Ptr p,unsigned off){return *reinterpret_cast<const Ptr*>(p+off);}
inline bool PrepareWorker(Ptr renderer){
    if(!*reinterpret_cast<const unsigned char*>(renderer+0x11B5))return true;
    const auto native=reinterpret_cast<HANDLE>(Field(renderer,0x11C8));
    const DWORD id=native?GetThreadId(native):0;
    if(!id)return false;
    AcquireSRWLockShared(&workerLock);
    const bool ready=pinnedRenderer==renderer&&pinnedId==id&&pinnedThread&&WaitForSingleObject(pinnedThread,0)==WAIT_TIMEOUT;
    ReleaseSRWLockShared(&workerLock);
    if(ready)return true;
    HANDLE pin=nullptr;
    if(!DuplicateHandle(GetCurrentProcess(),native,GetCurrentProcess(),&pin,SYNCHRONIZE,FALSE,0))return false;
    if(!TryAcquireSRWLockExclusive(&workerLock)){CloseHandle(pin);return false;}
    if(pending.load(std::memory_order_acquire)){ReleaseSRWLockExclusive(&workerLock);CloseHandle(pin);return false;}
    if(pinnedThread)CloseHandle(pinnedThread);
    pinnedRenderer=renderer;pinnedId=id;pinnedThread=pin;
    ReleaseSRWLockExclusive(&workerLock);
    return true;
}
inline void Retire(std::uint64_t ticket){
    auto prior=cancelledThrough.load(std::memory_order_relaxed);
    while(prior<ticket&&!cancelledThrough.compare_exchange_weak(prior,ticket,std::memory_order_release)){}
}
inline std::atomic<std::uint64_t> released{0},completionTicks{0};
inline void Complete(std::uint64_t ticket){
    if(!ticket||pending.load(std::memory_order_acquire)!=ticket)return;
    LARGE_INTEGER now{};QueryPerformanceCounter(&now);
    completionTicks.store(now.QuadPart,std::memory_order_release);
    done.store(ticket,std::memory_order_release);SetEvent(returned);
}
inline bool WaitForWorker(std::uint64_t ticket,HANDLE workerThread,DWORD limitMs,ULONGLONG started=GetTickCount64(),bool permitSplit=false){
    const HANDLE objects[]={returned,workerThread};
    const DWORD count=workerThread?2:1;
    bool timedOut=false,separateWaits=false;
    while(done.load(std::memory_order_acquire)!=ticket){
        const auto elapsed=GetTickCount64()-started;
        if(!timedOut&&elapsed>=limitMs){Retire(ticket);timedOut=true;}
        if(permitSplit&&!timedOut&&released.load(std::memory_order_acquire)==ticket)break;
        if(separateWaits){
            // A failed wait is never proof that the worker released its queue. Check the two owned handles separately.
            if(workerThread&&WaitForSingleObject(workerThread,0)==WAIT_OBJECT_0){Retire(ticket);break;}
            if(WaitForSingleObject(returned,16)==WAIT_FAILED)Sleep(1);
            MSG message{};PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);
            continue;
        }
        const DWORD wait=timedOut?INFINITE:static_cast<DWORD>(limitMs-elapsed);
        // A D3D worker may synchronously send a window message to its owning thread.
        // During a late drain, service these sends without consuming posted input or running a game tick.
        const DWORD result=timedOut?MsgWaitForMultipleObjectsEx(count,objects,wait,QS_SENDMESSAGE,MWMO_INPUTAVAILABLE):
            WaitForMultipleObjects(count,objects,FALSE,wait);
        if(result==WAIT_FAILED){separateWaits=true;continue;}
        if(workerThread&&result==WAIT_OBJECT_0+1){Retire(ticket);break;}
        if(timedOut&&result==WAIT_OBJECT_0+count){MSG message{};PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);}
    }
    return timedOut;
}
struct InFlight {
    std::uint64_t ticket=0;
    ULONGLONG start=0;
    LARGE_INTEGER sent{},opened{};
    std::uint64_t gapUs=0,cpuUs=0;
    bool gap=false;
};
inline InFlight job{}; // dispatchLifetime protects both waits, no lock spans the simulation update
inline thread_local std::uint64_t producerTicket=0;
inline thread_local LARGE_INTEGER returnedAt{};
inline thread_local std::uint64_t returnCpu=UINT64_MAX;
inline std::atomic<Ptr> qualifiedRendererType{0};
inline thread_local Ptr preparationRenderer=0;
inline std::atomic<unsigned> requestedOverlap{0},overlap{0};
inline std::atomic<ULONGLONG> expires{0};
inline std::uint64_t Micros(LONGLONG ticks){
    return static_cast<std::uint64_t>((std::max)(0.,double(ticks)*1000000./frequency.QuadPart));
}
inline void Finalize(bool timedOut,LARGE_INTEGER end,LARGE_INTEGER resumed){
    const bool split=job.opened.QuadPart!=0;
    const auto wait=split ? job.opened.QuadPart-job.sent.QuadPart+end.QuadPart-resumed.QuadPart :
                            end.QuadPart-job.sent.QuadPart;
    const auto elapsed=Micros(wait);
    const auto finish=static_cast<LONGLONG>(completionTicks.load(std::memory_order_acquire));
    const auto parallel=split?Micros((std::min)(resumed.QuadPart,finish)-job.opened.QuadPart):0;
    pending.store(0,std::memory_order_release);
    AcquireSRWLockExclusive(&statsLock);
    durations[totals.waits%durations.size()]=elapsed/1000.;
    ++totals.waits;if(timedOut)++totals.timeouts;
    totals.waitUs+=elapsed;
    if(job.gap){++totals.gaps;totals.gapUs+=job.gapUs;totals.producerCpuUs+=job.cpuUs;}
    if(split){
        ++totals.splits;totals.parallelUs+=parallel;
        totals.tailUs+=Micros(end.QuadPart-resumed.QuadPart);
        totals.beforeBuildUs+=Micros(resumed.QuadPart-job.opened.QuadPart);
    }
    if(elapsed/1000.>totals.worstMs)totals.worstMs=elapsed/1000.;
    ReleaseSRWLockExclusive(&statsLock);
    job={};
    // The next gap includes useful producer work before the join but not
    // the second wait itself. The worker time must not be added a second time.
    if(split) {
        returnedAt.QuadPart+=end.QuadPart-resumed.QuadPart;
    }else {returnedAt=end;returnCpu=ThreadUs();}
}
inline void Join(){
    if(!pending.load(std::memory_order_acquire))return;
    const auto error=GetLastError();
    AcquireSRWLockExclusive(&dispatchLifetime);
    if(job.ticket&&job.opened.QuadPart){
        AcquireSRWLockShared(&workerLock);
        LARGE_INTEGER resumed{},end{};QueryPerformanceCounter(&resumed);
        const bool late=WaitForWorker(job.ticket,pinnedThread,120,job.start,false);
        QueryPerformanceCounter(&end);
        Finalize(late,end,resumed);
        ReleaseSRWLockShared(&workerLock);
    }
    ReleaseSRWLockExclusive(&dispatchLifetime);
    SetLastError(error);
}
inline BOOL WINAPI DispatchSignal(HANDLE event){
    if(reinterpret_cast<Ptr>(__builtin_return_address(0))!=image+layout.dispatch+27)return nativeSignal(event);
    Join();producerTicket=0;
    const Ptr system=Field(image,layout.globals);
    const Ptr renderer=system?Field(system,0x970):0;
    if(!renderer||Field(renderer,0x11D4)!=reinterpret_cast<Ptr>(event))return nativeSignal(event);
    const Ptr draw=Field(renderer,0xFC);
    const auto ticket=findTicket(draw);if(!ticket)return nativeSignal(event);
    // The producer acquired this actual native thread before it could attach the second camera.
    // Keep our own handle alive through the wait, including native Reset/worker termination.
    AcquireSRWLockExclusive(&dispatchLifetime);
    AcquireSRWLockShared(&workerLock);
    if(renderer!=pinnedRenderer||!pinnedThread){
        ReleaseSRWLockShared(&workerLock);ReleaseSRWLockExclusive(&dispatchLifetime);Retire(ticket);return nativeSignal(event);
    }
    HANDLE thread=pinnedThread;
    waitingRenderer.store(renderer,std::memory_order_relaxed);waitingDraw.store(draw,std::memory_order_relaxed);
    const auto start=GetTickCount64();
    const auto dispatchCpu=ThreadUs();
    LARGE_INTEGER sentAt{};QueryPerformanceCounter(&sentAt);
    job={ticket,start,sentAt};
    if(returnedAt.QuadPart&&sentAt.QuadPart>returnedAt.QuadPart&&dispatchCpu!=UINT64_MAX&&
       returnCpu!=UINT64_MAX&&dispatchCpu>=returnCpu){
        job.gap=true;job.gapUs=Micros(sentAt.QuadPart-returnedAt.QuadPart);job.cpuUs=dispatchCpu-returnCpu;
    }
    const auto expected=qualifiedRendererType.load(std::memory_order_acquire);
    const bool eligible=expected&&preparationRenderer==renderer&&Field(renderer,0)==expected&&Field(renderer,0xfc)==draw&&
        !*reinterpret_cast<const unsigned char*>(draw+0xa8668);
    overlap.store(eligible?requestedOverlap.load(std::memory_order_relaxed):0,std::memory_order_relaxed);
    released.store(0,std::memory_order_relaxed);
    completionTicks.store(0,std::memory_order_relaxed);
    expires.store(start+120,std::memory_order_relaxed);
    preparationRenderer=0;
    pending.store(ticket,std::memory_order_release);
    const BOOL submitted=nativeSignal(event);
    const DWORD nativeError=GetLastError();
    bool timedOut=false;
    if(submitted)timedOut=WaitForWorker(ticket,thread,120,start,true);else Retire(ticket);
    LARGE_INTEGER end{};QueryPerformanceCounter(&end);
    if(submitted&&!timedOut&&released.load(std::memory_order_acquire)==ticket&&done.load(std::memory_order_acquire)!=ticket){
        job.opened=end;returnedAt=end;returnCpu=ThreadUs();
        producerTicket=ticket;
    }else Finalize(timedOut,end,end);
    ReleaseSRWLockShared(&workerLock);
    ReleaseSRWLockExclusive(&dispatchLifetime);
    SetLastError(nativeError);return submitted;
}
using Wait=DWORD(WINAPI*)(HANDLE,DWORD);
using Probe=bool(*)(bool poll);
inline Probe idlePoll=nullptr,wakePoll=nullptr;
inline thread_local bool idle=false,lateCopy=false;
inline std::atomic<std::uint64_t> idleProbes{0},idlePublished{0};
inline DWORD WaitForQueue(Wait wait,HANDLE handle,Probe probe,bool late=false){
    if(!probe||!probe(false))return wait(handle,INFINITE);
    const auto saved=GetLastError();
    // This is the native wait for the next submission, after signalling
    // DrawEnd. A signal always wins, and is consumed exactly once.
    // Most submissions arrive in under 4 ms. If the producer is late,
    // retire the previous copies without waiting for another scene draw.
    // A second timeout covers a copy which was still in flight at 4 ms.
    for(unsigned i=0;i<2;++i){
        DWORD code=wait(handle,late?4:1);
        if(code!=WAIT_TIMEOUT)return code;
        idleProbes.fetch_add(1,std::memory_order_relaxed);
        const bool pending=probe(true);
        SetLastError(saved);
        if(!pending){idlePublished.fetch_add(1,std::memory_order_relaxed);break;}
    }
    return wait(handle,INFINITE);
}
extern "C" {
inline void* KL2NextWake=nullptr;
__attribute__((used,noinline)) inline DWORD __cdecl KL2NextQueue(Wait wait,HANDLE event){
    const bool check=idle,late=lateCopy;
    idle=false;lateCopy=false;
    return WaitForQueue(wait,event,check?idlePoll:nullptr,late);
}
__attribute__((naked)) inline void KL2NextQueueBridge(){
    __asm__ __volatile__("pushl %edx\n\tpushl %ebx\n\tcall _KL2NextQueue\n\taddl $8, %esp\n\tjmp *_KL2NextWake");
}
}
template<class Reader> void InstallIdle(Ptr base,Reader read,Probe callback){
    constexpr unsigned char site[]={0x8b,0x96,0xd4,0x11,0,0,0x6a,0xff,0x52,0xff,0xd3};
    constexpr unsigned char load[]={0x8b,0x1d,0x3c,2,0xb1,0};
    unsigned char data[sizeof site]{};
    Ptr waiter=0;
    if(!callback||base!=0x400000||!read(0x16136a,data,sizeof site)||std::memcmp(data,site,sizeof site)||
       !read(0x161353,data,sizeof load)||std::memcmp(data,load,sizeof load)||
       !read(0x71023c,&waiter,4)||waiter!=reinterpret_cast<Ptr>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"WaitForSingleObject")))return;
    void* where=reinterpret_cast<void*>(base+0x161370);
    KL2NextWake=reinterpret_cast<void*>(base+0x161375);
    idlePoll=callback;
    // Hook just the five bytes that push INFINITE and the device event
    // and call EBX. Resume at the existing generation latch on every exit.
    if(MH_CreateHook(where,reinterpret_cast<void*>(&KL2NextQueueBridge),nullptr)!=MH_OK)return;
    if(MH_EnableHook(where)==MH_OK)NativeProducerKL2::available.fetch_or(NativeProducerKL2::Delivery);
    else MH_RemoveHook(where);
}
inline Ptr __cdecl RunConsumer(Ptr draw){
    const auto ticket=workerTicket;
    const bool ours=ticket&&pending.load(std::memory_order_acquire)==ticket&&
        reinterpret_cast<Ptr>(__builtin_return_address(0))==image+layout.workerCall+5;
    // A settings change can invalidate eligibility while this queue is still owned by the native worker.
    const bool accepted=ours&&draw==waitingDraw.load(std::memory_order_relaxed)&&findTicket(draw)==ticket;
    if(ours&&!accepted)Retire(ticket);
    Ptr result;
    {
        RenderReadKL2::Consumer scope(accepted);
        RenderCountersKL2::Submission batch(accepted&&(RenderReadKL2::window.submission&RenderReadKL2::Batch));
        NativeMaterialKL2::Scope material(accepted);
        RenderDispatchKL2::Scope dispatch(accepted);
        dispatch.Progress(wakePoll);
        result=consume(draw);
    }
    const bool early=NativeProducerKL2::active.load(std::memory_order_relaxed)&NativeProducerKL2::Delivery;
    lateCopy=!early&&(NativeProducerKL2::activePacing.load(std::memory_order_relaxed)&NativeProducerKL2::LateCopy);
    idle=idlePoll&&accepted&&(early||lateCopy);
    if(ours){workerTicket=0;const DWORD error=GetLastError();Complete(ticket);SetLastError(error);}
    return result;
}
extern "C" {
inline void* KL2StereoWakeOriginal=nullptr;
inline void* KL2StereoSkipOriginal=nullptr;
__attribute__((used,noinline)) inline void __cdecl KL2StereoWorkerWake(Ptr renderer){
    const auto ticket=pending.load(std::memory_order_acquire);
    // Latch the generation after the native DeviceUpdate wait, before either Consume or its reset/stop branch.
    // The tail of an earlier skipped job cannot complete a newly submitted generation.
    workerTicket=ticket&&waitingRenderer.load(std::memory_order_relaxed)==renderer?ticket:0;
}
__attribute__((naked)) inline void KL2StereoWakeBridge(){
    __asm__ __volatile__("pushfl\n\tpushal\n\tpushl %esi\n\tcall _KL2StereoWorkerWake\n\taddl $4, %esp\n\tpopal\n\tpopfl\n\tjmp *_KL2StereoWakeOriginal");
}
__attribute__((used,noinline)) inline void __cdecl KL2StereoSkippedWork(Ptr renderer){
    const auto ticket=workerTicket;workerTicket=0;
    if(ticket&&pending.load(std::memory_order_acquire)==ticket&&waitingRenderer.load(std::memory_order_relaxed)==renderer){
        const DWORD error=GetLastError();Retire(ticket);Complete(ticket);SetLastError(error);
    }
}
// The native worker already chose the reset/termination branch. Resume its original DrawEnd/ResetDevice sequence.
__attribute__((naked)) inline void KL2StereoSkipBridge(){
    __asm__ __volatile__("pushfl\n\tpushal\n\tpushl %esi\n\tcall _KL2StereoSkippedWork\n\taddl $4, %esp\n\tpopal\n\tpopfl\n\tjmp *_KL2StereoSkipOriginal");
}
}

}
// Only the native render worker may open this exact generation. This is
// permission to start the next simulation update, never to reuse its queue.
inline std::atomic<std::uint64_t> verified{0},mismatches{0};
inline std::atomic<bool> suspended{false};
inline thread_local std::uint64_t verifiedTicket=0;
inline bool IsOpen(std::uint64_t ticket){
    return ticket&&Detail::workerTicket==ticket&&Detail::released.load(std::memory_order_acquire)==ticket;
}
// The renderer can enter the next view many times. Count a completed
// pair only once, and never reuse the previous ticket's check.
inline bool CheckPair(std::uint64_t ticket,bool matches){
    if(!IsOpen(ticket))return true;
    if(ticket<=Detail::cancelledThrough.load(std::memory_order_acquire))return false;
    if(!matches){
        ++mismatches;suspended.store(true,std::memory_order_release);Detail::Retire(ticket);
        return false;
    }
    if(verifiedTicket!=ticket){verifiedTicket=ticket;++verified;}
    return true;
}
inline bool CanOpen(std::uint64_t ticket,unsigned phase){
    using namespace Detail;
    return ticket&&phase>=1&&phase<=2&&!suspended.load(std::memory_order_acquire)&&
        workerTicket==ticket&&pending.load(std::memory_order_acquire)==ticket&&
        overlap.load(std::memory_order_relaxed)==phase&&released.load(std::memory_order_relaxed)!=ticket&&
        ticket>cancelledThrough.load(std::memory_order_acquire)&&GetTickCount64()<expires.load(std::memory_order_relaxed);
}
inline void Open(std::uint64_t ticket,unsigned phase){
    using namespace Detail;
    if(!CanOpen(ticket,phase))return;
    released.store(ticket,std::memory_order_release);
    SetEvent(returned);
}
inline std::uint64_t ProducerTicket(){
    const auto ticket=Detail::producerTicket;
    return ticket&&ticket>Detail::cancelledThrough.load(std::memory_order_acquire)?ticket:0;
}
inline void EndBuild(){Detail::producerTicket=0;}
inline void QualifyProducer(std::uintptr_t type){Detail::qualifiedRendererType.store(type,std::memory_order_release);}
inline void BeginPreparation(std::uintptr_t renderer){
    Detail::Join();Detail::preparationRenderer=renderer;
}
inline void BeforeBuild(){Detail::Join();}
// During a level transition a provisional right-eye camera can be replaced
// within the first pair. Wait for consecutive successful publications from
// this player and camera before the producer may run ahead again.
struct VisibilityHistory {
    struct Key {std::uint64_t present;Ptr player,source;std::uint32_t scene;long recenter;};
    Key last{};
    unsigned streak=0;
    bool Follows(Key next)const{
        return last.present&&next.present==last.present+1&&last.player==next.player&&
            last.source==next.source&&last.scene==next.scene&&last.recenter==next.recenter;
    }
    void Published(Key next){
        streak=Follows(next)?2u:1u;
        last=next;
    }
    bool Ready(Key next)const{return streak>=2&&Follows(next);}
};
inline constexpr unsigned DefaultOverlap=2;
inline void SetOverlap(unsigned value){Detail::requestedOverlap.store(value<=2?value:0);}
inline unsigned ActiveOverlap(){return Detail::overlap.load();}
// On a transition to an independent native producer, detach our camera only after the last submitted worker releases it.
class RegistrationTransition {
    bool held;
public:
    explicit RegistrationTransition(bool transition):held(transition){if(held)AcquireSRWLockShared(&Detail::dispatchLifetime);}
    ~RegistrationTransition(){if(held)ReleaseSRWLockShared(&Detail::dispatchLifetime);}
    RegistrationTransition(const RegistrationTransition&)=delete;
    RegistrationTransition& operator=(const RegistrationTransition&)=delete;
};
inline bool PrepareRenderer(std::uintptr_t renderer){return Detail::PrepareWorker(renderer);}
inline Stats Snapshot(){
    using namespace Detail;
    AcquireSRWLockShared(&statsLock);
    auto copy=durations;Stats out=totals;
    ReleaseSRWLockShared(&statsLock);
    const auto count=static_cast<std::size_t>((std::min)(static_cast<std::uint64_t>(copy.size()),out.waits));
    if(count){std::sort(copy.begin(),copy.begin()+count);out.medianMs=(copy[(count-1)/2]+copy[count/2])*.5;}
    return out;
}
inline bool CanPublish(std::uint64_t ticket){
    using namespace Detail;
    if(!ticket||ticket<=cancelledThrough.load(std::memory_order_acquire))return false;
    if(released.load(std::memory_order_acquire)==ticket&&pending.load(std::memory_order_acquire)==ticket&&GetTickCount64()>=expires.load()){
        Retire(ticket);return false;
    }
    return true;
}
inline void Cancel(){
    using namespace Detail;
    const auto ticket=pending.load(std::memory_order_acquire);
    if(ticket)Retire(ticket);
}
inline bool Install(Ptr base,FindTicket lookup,
                    const Kl2NativeStartLayout::Fence& profile=Kl2NativeStartLayout::Standard.fence){
    using namespace Detail;
    const auto readRva=[base](std::uint32_t rva,void* out,std::size_t bytes){
        SIZE_T count=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(base+rva),out,bytes,&count)&&count==bytes;
    };
    if(!lookup||!Kl2NativeStartLayout::RendererFenceSites(readRva,static_cast<std::uint32_t>(base),profile))return false;
    if(!QueryPerformanceFrequency(&frequency)||frequency.QuadPart<=0)return false;
    auto** import=reinterpret_cast<void**>(base+profile.signalImport);
    nativeSignal=reinterpret_cast<Signal>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"SetEvent"));
    if(!nativeSignal||*import!=reinterpret_cast<void*>(nativeSignal))return false;
    returned=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!returned)return false;
    image=base;findTicket=lookup;layout=profile;
    void* targets[]={reinterpret_cast<void*>(base+layout.consumer),reinterpret_cast<void*>(base+layout.skip),reinterpret_cast<void*>(base+layout.wake+2)};
    void* detours[]={reinterpret_cast<void*>(&RunConsumer),reinterpret_cast<void*>(&KL2StereoSkipBridge),reinterpret_cast<void*>(&KL2StereoWakeBridge)};
    void** originals[]={reinterpret_cast<void**>(&consume),&KL2StereoSkipOriginal,&KL2StereoWakeOriginal};
    unsigned created=0;
    for(;created<3;++created)if(MH_CreateHook(targets[created],detours[created],originals[created])!=MH_OK)break;
    bool ok=created==3;
    if(ok)for(unsigned i=0;i<3;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){ok=false;break;}
    if(ok)ok=MH_ApplyQueued()==MH_OK;
    if(ok){
        DWORD previous=0;
        ok=VirtualProtect(import,sizeof(void*),PAGE_READWRITE,&previous)!=FALSE;
        if(ok){
            auto expected=reinterpret_cast<void*>(nativeSignal);
            ok=InterlockedCompareExchangePointer(import,reinterpret_cast<void*>(&DispatchSignal),expected)==expected;
            DWORD ignored=0;VirtualProtect(import,sizeof(void*),previous,&ignored);
        }
    }
    if(!ok){
        while(created){--created;MH_DisableHook(targets[created]);MH_RemoveHook(targets[created]);}
        CloseHandle(returned);returned=nullptr;
    }
    return ok;
}
}
