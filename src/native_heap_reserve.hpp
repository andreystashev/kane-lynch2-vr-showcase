#pragma once
#include "native_virtual_slots.hpp"
#include "game_process_log.hpp"
#include "profile.hpp"
#include "low_address_arena.hpp"
#include <atomic>
#include <cstring>

// Exact supported Steam/GOG engine fallback. Normal Windows allocations stay unchanged.
// Pool pointers are engine-private: all four game heap imports route OWN
// pointers consistently. Never pass them to an unwrapped external heap API.
namespace NativeHeapReserve {
// PID11184: three live requests need 106131456 page-rounded bytes, before
// the 9224192-byte OpenAL copy. This is a simultaneous working set, not a
// per-transition allowance. All pages return through their real native free.
constexpr SIZE_T ReserveBytes=128u*1024u*1024u;
constexpr std::uintptr_t HeapSlotRva=0x71011C,CallerRva=0x3BB33C;
constexpr std::uintptr_t FreeSlotRva=0x710120,SizeSlotRva=0x710190,ValidateSlotRva=0x710258;
constexpr std::uintptr_t AudioAllocSlotRva=0x710398,AudioFreeSlotRva=0x71039C,AudioCallerRva=0x35DB61,AudioLockSlotRva=0x79ADD0;
constexpr std::uintptr_t AudioConversionCallerRva=0xFB215;
using Allocate=LPVOID(WINAPI*)(HANDLE,DWORD,SIZE_T);
using Free=BOOL(WINAPI*)(HANDLE,DWORD,LPVOID);
using Size=SIZE_T(WINAPI*)(HANDLE,DWORD,LPCVOID);
using Validate=BOOL(WINAPI*)(HANDLE,DWORD,LPCVOID);
using AlignedAllocate=void*(__cdecl*)(SIZE_T,SIZE_T);
using AlignedFree=void(__cdecl*)(void*);
using AudioLock=bool(__thiscall*)(void*,unsigned,unsigned,void**,unsigned*,void**,unsigned*);
struct Stats {
    bool installed=false,addressSpaceKnown=false;
    std::uint64_t reserveBytes=0,freeBytes=0,largestFreeBytes=0,lastRequestBytes=0;
    unsigned failures=0,retries=0,recovered=0,arms=0,armFailures=0,releaseFailures=0;
    std::uint64_t poolCommittedBytes=0,poolPeakBytes=0,poolLargestFreeBytes=0;
    unsigned poolBlocks=0,poolFrees=0,poolRejected=0;
    std::uint64_t poolAllocations=0,poolAllocatedBytes=0,poolFreedBytes=0,poolEmptyCycles=0,poolOldestAgeMs=0;
    unsigned lifetimeLogDropped=0;
    unsigned audioFailures=0,audioRecovered=0,audioNullLocks=0;
    std::uint64_t audioLastRequestBytes=0;
    std::uintptr_t audioLastCallerRva=0;
};
// Steam's native integrity adapter must already own the original-byte view;
// the separately qualified GOG image does not use that Steam-only adapter.
inline bool SupportedIdentity(const char* hash,GameEdition edition=GameEdition::Unsupported){
    if(!hash||std::strlen(hash)!=64)return false;
    for(unsigned i=0;i<64;++i)if(!((hash[i]>='0'&&hash[i]<='9')||(hash[i]>='a'&&hash[i]<='f')))return false;
    if(IsSupportedSha256(hash))return true;
    // Only inspected Steam families may have an unknown raw hash; GOG is exact.
    return edition==GameEdition::Steam;
}
inline bool Eligible(const char* hash,bool steamIntegrityReady,GameEdition edition=GameEdition::Unsupported){
    return SupportedIdentity(hash,edition)&&
        (!(IsSupportedSteamSha256(hash)||edition==GameEdition::Steam)||steamIntegrityReady);
}
namespace Detail {
inline SRWLOCK lock=SRWLOCK_INIT;
inline Allocate original=nullptr;
inline Free originalFree=nullptr;
inline Size originalSize=nullptr;
inline Validate originalValidate=nullptr;
inline AlignedAllocate originalAlignedAllocate=nullptr;
inline AlignedFree originalAlignedFree=nullptr;
inline AudioLock originalAudioLock=nullptr;
inline unsigned char audioOwnerTag=0;
inline std::uintptr_t audioCaller=0;
inline std::uintptr_t audioConversionCaller=0;
inline HANDLE AudioOwner(){return reinterpret_cast<HANDLE>(&audioOwnerTag);}
inline std::uintptr_t caller=0;
inline LowAddressArena arena;
inline HANDLE logFile=INVALID_HANDLE_VALUE;
inline Stats stats{};
inline SIZE_T logBytes=0;
inline unsigned logDropped=0;
inline DWORD lastTick=0;
inline bool phaseKnown=false,lastLoading=false;
inline std::atomic<bool> ready{false};
inline bool FlushCritical(){
    const DWORD savedError=GetLastError();
    const bool okay=FlushFileBuffers(logFile)!=FALSE;
    SetLastError(savedError);return okay;
}
inline void SpaceLocked(){
    const auto space=GameProcessLog::SampleAddressSpace(GetCurrentProcess());
    stats.addressSpaceKnown=space.valid;stats.freeBytes=space.free;stats.largestFreeBytes=space.largestFree;
}
inline void PoolStatsLocked(){
    stats.reserveBytes=arena.Reserved();stats.poolCommittedBytes=arena.Committed();stats.poolPeakBytes=arena.Peak();
    stats.poolLargestFreeBytes=arena.LargestFree();stats.poolBlocks=arena.Count();
    stats.poolAllocations=arena.Allocations();stats.poolAllocatedBytes=arena.AllocatedBytes();
    stats.poolFreedBytes=arena.FreedBytes();stats.poolEmptyCycles=arena.EmptyCycles();stats.poolOldestAgeMs=0;
    stats.lifetimeLogDropped=logDropped;
    const auto now=GetTickCount64();
    for(unsigned i=0;i<arena.Count();++i){const auto age=now-arena.At(i)->createdTick;if(age>stats.poolOldestAgeMs)stats.poolOldestAgeMs=age;}
}
inline void EventLocked(const char* event,SIZE_T requested,bool attempted,bool recovered,DWORD error,
                        const void* pointer=nullptr,const LowAddressArena::Block* block=nullptr,std::uintptr_t sourceRva=0,
                        bool critical=false){
    if(logFile==INVALID_HANDLE_VALUE)return;
    // No heap allocations on this OOM path. Lifetime events are rare fallback
    // allocations, not every engine allocation. Bound this side log; complete
    // cumulative accounting continues in the rotating performance history.
    if(logBytes>=8u*1024u*1024u){++logDropped;return;}
    SYSTEMTIME utc{};GetSystemTime(&utc);char line[1600]{};
    const auto bytes=std::snprintf(line,sizeof(line),
        "{\"event\":\"%s\",\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\",\"pid\":%lu,\"requestBytes\":%llu,\"retryAttempted\":%s,\"recovered\":%s,\"nativeLastError\":%lu,\"reserveBytes\":%llu,\"poolCommittedBytes\":%llu,\"poolLargestFreeBytes\":%llu,\"poolBlocks\":%u,\"poolFrees\":%u,\"addressSpaceKnown\":%s,\"freeBytes\":%llu,\"largestFreeBytes\":%llu,\"pointer\":%llu,\"allocationId\":%llu,\"owner\":%llu,\"blockCommittedBytes\":%llu,\"blockAgeMs\":%llu,\"poolAllocatedBytes\":%llu,\"poolFreedBytes\":%llu,\"poolEmptyCycles\":%llu,\"callerRva\":%llu}\n",
        event,utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,
        GetCurrentProcessId(),static_cast<unsigned long long>(requested),attempted?"true":"false",recovered?"true":"false",error,
        static_cast<unsigned long long>(stats.reserveBytes),static_cast<unsigned long long>(stats.poolCommittedBytes),
        static_cast<unsigned long long>(stats.poolLargestFreeBytes),stats.poolBlocks,stats.poolFrees,stats.addressSpaceKnown?"true":"false",
        static_cast<unsigned long long>(stats.freeBytes),static_cast<unsigned long long>(stats.largestFreeBytes),
        static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)),static_cast<unsigned long long>(block?block->serial:0),
        static_cast<unsigned long long>(block?reinterpret_cast<std::uintptr_t>(block->heap):0),static_cast<unsigned long long>(block?block->committed:0),
        static_cast<unsigned long long>(block?GetTickCount64()-block->createdTick:0),static_cast<unsigned long long>(stats.poolAllocatedBytes),
        static_cast<unsigned long long>(stats.poolFreedBytes),static_cast<unsigned long long>(stats.poolEmptyCycles),
        static_cast<unsigned long long>(sourceRva));
    DWORD written=0;
    if(bytes>0&&bytes<int(sizeof(line))&&WriteFile(logFile,line,DWORD(bytes),&written,nullptr)){
        logBytes+=written;
        // Only rare allocation failures force durability. Per-block lifetime
        // and boundary records keep the ordinary buffered write path.
        if(critical&&written==DWORD(bytes))FlushCritical();
    }
}
inline LPVOID Call(HANDLE heap,DWORD flags,SIZE_T bytes,std::uintptr_t returnAddress){
    auto* result=original(heap,flags,bytes);
    if(result||flags||!bytes||returnAddress!=caller||!ready.load(std::memory_order_acquire))return result;
    const DWORD error=GetLastError();AcquireSRWLockExclusive(&lock);
    ++stats.failures;stats.lastRequestBytes=bytes;
    const bool attempted=arena.Reserved()!=0&&originalValidate(heap,0,nullptr)!=FALSE;
    if(attempted){++stats.retries;result=arena.Allocate(heap,bytes);if(result)++stats.recovered;}
    PoolStatsLocked();SpaceLocked();EventLocked("native_heap_failure",bytes,attempted,result!=nullptr,error,result,arena.Find(result),0,true);
    ReleaseSRWLockExclusive(&lock);SetLastError(error);return result;
}
inline LPVOID WINAPI Hook(HANDLE heap,DWORD flags,SIZE_T bytes){
    return Call(heap,flags,bytes,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));
}
inline bool ValidFlags(DWORD flags){return !(flags&~DWORD(HEAP_NO_SERIALIZE));}
inline BOOL WINAPI FreeHook(HANDLE heap,DWORD flags,LPVOID pointer){
    if(!arena.Contains(pointer))return originalFree(heap,flags,pointer);
    const DWORD error=GetLastError();AcquireSRWLockExclusive(&lock);
    const auto* found=arena.Find(pointer);const auto block=found?*found:LowAddressArena::Block{};
    const bool okay=ValidFlags(flags)&&arena.Free(heap,pointer);
    if(okay)++stats.poolFrees;else ++stats.poolRejected;
    PoolStatsLocked();
    EventLocked(okay?"pool_free":"pool_free_rejected",block.requested,false,okay,okay?0:ERROR_INVALID_PARAMETER,pointer,found?&block:nullptr);
    ReleaseSRWLockExclusive(&lock);SetLastError(okay?error:ERROR_INVALID_PARAMETER);return okay?TRUE:FALSE;
}
inline SIZE_T WINAPI SizeHook(HANDLE heap,DWORD flags,LPCVOID pointer){
    if(!arena.Contains(pointer))return originalSize(heap,flags,pointer);
    const DWORD error=GetLastError();AcquireSRWLockShared(&lock);const auto* block=arena.Find(pointer);
    const bool okay=ValidFlags(flags)&&block&&block->heap==heap;const auto bytes=okay?block->requested:SIZE_T(-1);
    ReleaseSRWLockShared(&lock);SetLastError(okay?error:ERROR_INVALID_PARAMETER);return bytes;
}
inline BOOL WINAPI ValidateHook(HANDLE heap,DWORD flags,LPCVOID pointer){
    if(!arena.Contains(pointer))return originalValidate(heap,flags,pointer);
    const DWORD error=GetLastError();AcquireSRWLockShared(&lock);const auto* block=arena.Find(pointer);
    const bool okay=ValidFlags(flags)&&block&&block->heap==heap;
    ReleaseSRWLockShared(&lock);SetLastError(okay?error:ERROR_INVALID_PARAMETER);return okay?TRUE:FALSE;
}
inline void* __cdecl AlignedAllocateHook(SIZE_T bytes,SIZE_T alignment){
    auto* result=originalAlignedAllocate(bytes,alignment);
    const auto returnAddress=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(result||!bytes||alignment!=16||(returnAddress!=audioCaller&&returnAddress!=audioConversionCaller)||!ready.load(std::memory_order_acquire))return result;
    const DWORD error=GetLastError();AcquireSRWLockExclusive(&lock);
    ++stats.audioFailures;stats.audioLastRequestBytes=bytes;
    stats.audioLastCallerRva=returnAddress==audioConversionCaller?AudioConversionCallerRva:AudioCallerRva;
    result=arena.Allocate(AudioOwner(),bytes);
    if(result)++stats.audioRecovered;PoolStatsLocked();SpaceLocked();
    EventLocked("native_audio_aligned_failure",bytes,true,result!=nullptr,error,result,arena.Find(result),stats.audioLastCallerRva,true);
    ReleaseSRWLockExclusive(&lock);SetLastError(error);return result;
}
inline void __cdecl AlignedFreeHook(void* pointer){
    if(!arena.Contains(pointer)){originalAlignedFree(pointer);return;}
    const DWORD error=GetLastError();AcquireSRWLockExclusive(&lock);
    const auto* found=arena.Find(pointer);const auto block=found?*found:LowAddressArena::Block{};
    const bool okay=arena.Free(AudioOwner(),pointer);
    if(okay)++stats.poolFrees;else ++stats.poolRejected;PoolStatsLocked();
    EventLocked(okay?"audio_pool_free":"audio_pool_free_rejected",block.requested,false,okay,okay?0:ERROR_INVALID_PARAMETER,pointer,found?&block:nullptr);
    ReleaseSRWLockExclusive(&lock);SetLastError(okay?error:ERROR_INVALID_PARAMETER);
}
inline bool __fastcall AudioLockHook(void* object,void*,unsigned offset,unsigned bytes,void** first,unsigned* firstBytes,void** second,unsigned* secondBytes){
    const bool okay=originalAudioLock(object,offset,bytes,first,firstBytes,second,secondBytes);
    if(okay&&bytes&&first&&!*first){
        const DWORD error=GetLastError();AcquireSRWLockExclusive(&lock);++stats.audioNullLocks;
        if(firstBytes)*firstBytes=0;if(secondBytes)*secondBytes=0;
        EventLocked("native_audio_lock_null_rejected",bytes,false,false,error,nullptr,nullptr,0,true);
        ReleaseSRWLockExclusive(&lock);SetLastError(error);return false;
    }
    return okay;
}
inline std::array<NativeVirtualSlots::Slot,7> Slots(std::uintptr_t image){
    // Publish the allocation entry last. The ready gate also makes transient
    // installation/rollback callbacks pass through without creating blocks.
    return {{{reinterpret_cast<void**>(image+FreeSlotRva),reinterpret_cast<void*>(originalFree),reinterpret_cast<void*>(&FreeHook)},
        {reinterpret_cast<void**>(image+SizeSlotRva),reinterpret_cast<void*>(originalSize),reinterpret_cast<void*>(&SizeHook)},
        {reinterpret_cast<void**>(image+ValidateSlotRva),reinterpret_cast<void*>(originalValidate),reinterpret_cast<void*>(&ValidateHook)},
        {reinterpret_cast<void**>(image+AudioFreeSlotRva),reinterpret_cast<void*>(originalAlignedFree),reinterpret_cast<void*>(&AlignedFreeHook)},
        {reinterpret_cast<void**>(image+AudioLockSlotRva),reinterpret_cast<void*>(originalAudioLock),reinterpret_cast<void*>(&AudioLockHook)},
        {reinterpret_cast<void**>(image+AudioAllocSlotRva),reinterpret_cast<void*>(originalAlignedAllocate),reinterpret_cast<void*>(&AlignedAllocateHook)},
        {reinterpret_cast<void**>(image+HeapSlotRva),reinterpret_cast<void*>(original),reinterpret_cast<void*>(&Hook)}}};
}
inline bool Qualify(std::uintptr_t image,const char* hash,GameEdition edition=GameEdition::Unsupported){
    if(!image||!SupportedIdentity(hash,edition))return false;
    constexpr unsigned char prefix[]={0x8B,0x4C,0x24,8,0x8B,0x54,0x24,4,0x49,0x8D,4,0x0A,0xF7,0xD1,0x23,0xC1};
    constexpr unsigned char alloc[]={0x56,0x6A,0,0x50,0xFF,0x15,0x1C,1,0xB1,0};
    // Matching virtual allocator's large-block free: unlink header, recover
    // the ORIGINAL raw pointer, and call the game HeapFree import.
    constexpr unsigned char release[]={0x51,0xE8,0x0B,0x39,0xBE,0xFF,0x8B,0x50,0x0C,0x8B,0x86,0xF8,0x10,0,0,
        0x83,0xC4,4,0x52,0x6A,0,0x50,0xFF,0x15,0x20,1,0xB1,0};
    if(std::memcmp(reinterpret_cast<const void*>(image+0x4E5BA0),prefix,sizeof(prefix))||
       std::memcmp(reinterpret_cast<const void*>(image+0x3BB332),alloc,sizeof(alloc))||
       std::memcmp(reinterpret_cast<const void*>(image+0x482C7F),release,sizeof(release)))return false;
    constexpr unsigned char audio[]={0x56,0x8B,0x74,0x24,0x0C,0x8D,0x46,0x10,0x6A,0x10,0x50,0xFF,0x15,0x98,3,0xB1,0};
    constexpr unsigned char audioFree[]={0xFF,0x15,0x9C,3,0xB1,0};
    // The mono-to-stereo upload owns another aligned allocation through the
    // SAME CRT import. Both source and converted output use its paired free;
    // otherwise PID32008 writes to NULL at FB233 after this allocation fails.
    constexpr unsigned char conversion[]={0x8B,0x7D,0x0C,0x8D,0x54,0x3F,0x10,0x6A,0x10,0x52,
        0xC7,0x45,0xF4,3,0x11,0,0,0xFF,0x15,0x98,3,0xB1,0};
    constexpr unsigned char conversionWrite[]={0x0F,0xB7,0x13,0x66,0x89,0x11};
    constexpr unsigned char conversionRelease[]={0x53,0xFF,0x15,0x9C,3,0xB1,0};
    if(std::memcmp(reinterpret_cast<const void*>(image+0x35DB50),audio,sizeof(audio))||
       std::memcmp(reinterpret_cast<const void*>(image+0xFB24E),audioFree,sizeof(audioFree))||
       std::memcmp(reinterpret_cast<const void*>(image+0xFB1FE),conversion,sizeof(conversion))||
       std::memcmp(reinterpret_cast<const void*>(image+0xFB230),conversionWrite,sizeof(conversionWrite))||
       std::memcmp(reinterpret_cast<const void*>(image+0xFB464),conversionRelease,sizeof(conversionRelease)))return false;
    const std::uintptr_t slots[]={HeapSlotRva,FreeSlotRva,SizeSlotRva,ValidateSlotRva};
    const char* names[]={"HeapAlloc","HeapFree","HeapSize","HeapValidate"};
    for(unsigned i=0;i<4;++i){void* actual=nullptr;SIZE_T read=0;
        const auto expected=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),names[i]));
        if(!expected||!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(image+slots[i]),&actual,sizeof(actual),&read)||
           read!=sizeof(actual)||actual!=expected)return false;
    }
    const auto crt=GetModuleHandleW(L"MSVCR90.dll");
    for(unsigned i=0;i<2;++i){void* actual=nullptr;SIZE_T read=0;
        const auto expected=crt?reinterpret_cast<void*>(GetProcAddress(crt,i?"_aligned_free":"_aligned_malloc")):nullptr;
        if(!expected||!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(image+(i?AudioFreeSlotRva:AudioAllocSlotRva)),&actual,sizeof(actual),&read)||read!=sizeof(actual)||actual!=expected)return false;
    }
    void* lockMethod=nullptr;SIZE_T read=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(image+AudioLockSlotRva),&lockMethod,sizeof(lockMethod),&read)||
       read!=sizeof(lockMethod)||lockMethod!=reinterpret_cast<void*>(image+0x35DB50))return false;
    return true;
}
}
inline bool Install(std::uintptr_t image,const char* hash,const wchar_t* logPath,GameEdition edition=GameEdition::Unsupported){
    using namespace Detail;
    if(stats.installed)return image+CallerRva==caller;
    if(!Qualify(image,hash,edition))return false;
    const auto module=GetModuleHandleW(L"kernel32.dll");
    original=reinterpret_cast<Allocate>(GetProcAddress(module,"HeapAlloc"));
    originalFree=reinterpret_cast<Free>(GetProcAddress(module,"HeapFree"));
    originalSize=reinterpret_cast<Size>(GetProcAddress(module,"HeapSize"));
    originalValidate=reinterpret_cast<Validate>(GetProcAddress(module,"HeapValidate"));caller=image+CallerRva;
    const auto crt=GetModuleHandleW(L"MSVCR90.dll");
    originalAlignedAllocate=reinterpret_cast<AlignedAllocate>(GetProcAddress(crt,"_aligned_malloc"));
    originalAlignedFree=reinterpret_cast<AlignedFree>(GetProcAddress(crt,"_aligned_free"));
    originalAudioLock=reinterpret_cast<AudioLock>(image+0x35DB50);audioCaller=image+AudioCallerRva;
    audioConversionCaller=image+AudioConversionCallerRva;
    if(!arena.Open(ReserveBytes)){++stats.armFailures;return false;}
    if(!NativeVirtualSlots::Install(Slots(image))){arena.Close();return false;}
    if(logPath){
        // Seek once before allowing fallback allocations. GENERIC_WRITE permits
        // critical FlushFileBuffers calls on this pre-opened handle.
        logFile=CreateFileW(logPath,GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        LARGE_INTEGER end{};
        if(logFile!=INVALID_HANDLE_VALUE&&!SetFilePointerEx(logFile,end,nullptr,FILE_END)){
            CloseHandle(logFile);logFile=INVALID_HANDLE_VALUE;
        }
    }
    AcquireSRWLockExclusive(&lock);stats.installed=true;stats.arms=1;PoolStatsLocked();SpaceLocked();
    EventLocked("installed_reusable_pool",0,false,false,0);ReleaseSRWLockExclusive(&lock);
    ready.store(true,std::memory_order_release);return true;
}
inline void Tick(bool loading){
    const DWORD error=GetLastError(),now=GetTickCount();
    const bool transition=!Detail::phaseKnown||loading!=Detail::lastLoading;
    if(!transition&&now-Detail::lastTick<5000)return;Detail::lastTick=now;
    AcquireSRWLockExclusive(&Detail::lock);Detail::SpaceLocked();Detail::PoolStatsLocked();
    if(transition){
        Detail::phaseKnown=true;Detail::lastLoading=loading;
        Detail::EventLocked(loading?"loading_enter":"loading_leave",0,false,false,0);
        // Observe surviving owners at a boundary; never free a buffer simply
        // because the scene changed or because its age exceeded a timeout.
        for(unsigned i=0;i<Detail::arena.Count();++i){
            const auto* block=Detail::arena.At(i);
            Detail::EventLocked("boundary_live_block",block->requested,false,true,0,
                Detail::arena.PointerAt(i),block);
        }
    }
    ReleaseSRWLockExclusive(&Detail::lock);SetLastError(error);
}
inline Stats Snapshot(){AcquireSRWLockShared(&Detail::lock);const auto result=Detail::stats;ReleaseSRWLockShared(&Detail::lock);return result;}
}
