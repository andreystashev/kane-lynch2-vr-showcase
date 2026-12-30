#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

extern "C" unsigned WINAPI KL2NormalizeHookBytes(const void*,void*,SIZE_T);
extern "C" unsigned WINAPI KL2CopyNormalizedHookBytes(const void*,void*,SIZE_T);
extern "C" BOOL WINAPI KL2HookBytesOverlap(const void*,SIZE_T);

// Metadata about this module's own pointer-slot replacements. Only the copy
// supplied by a caller is normalized; source memory and validator outcomes
// are never changed. Width is DWORD in the x86 game, native width in fixtures.
namespace NativeOriginalView {
namespace Detail {
constexpr unsigned Capacity=512,Variants=16;
struct Record {std::uintptr_t address=0,original=0,values[Variants]{};unsigned count=0;};
inline Record records[Capacity]{};
inline unsigned used=0;
inline SRWLOCK lock=SRWLOCK_INIT;
inline bool Span(const void* source,SIZE_T bytes,std::uintptr_t& begin,std::uintptr_t& end){
    begin=reinterpret_cast<std::uintptr_t>(source);
    if(!bytes||bytes>UINTPTR_MAX-begin)return false;end=begin+bytes;return true;
}
inline bool Known(const Record& record,std::uintptr_t value){
    if(value==record.original)return true;
    for(unsigned i=0;i<record.count;++i)if(record.values[i]==value)return true;
    return false;
}
inline bool LiveKnown(const Record& record){
    std::uintptr_t live=0;SIZE_T read=0;const DWORD error=GetLastError();
    const bool readable=ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(record.address),&live,sizeof(live),&read)!=FALSE;
    SetLastError(error);return readable&&read==sizeof(live)&&Known(record,live);
}
// Caller holds the registry's exclusive lock through publication or removal.
inline bool RecordSlotLocked(void** address,void* original,void* replacement){
    const auto at=reinterpret_cast<std::uintptr_t>(address),before=reinterpret_cast<std::uintptr_t>(original),after=reinterpret_cast<std::uintptr_t>(replacement);
    if(!address||!original||!replacement||at>UINTPTR_MAX-sizeof(void*))return false;
    if(before==after)return true;
    unsigned index=0;for(;index<used&&records[index].address!=at;++index){}
    bool okay=true;
    if(index==used){
        if(used==Capacity)okay=false;
        else {records[index].address=at;records[index].original=before;++used;}
    }
    if(okay){auto& record=records[index];
        if(!Known(record,before))okay=false;
        else if(!Known(record,after)){
            if(record.count==Variants)okay=false;
            else record.values[record.count++]=after;
        }
    }
    return okay;
}
inline bool LiveDestination(std::uintptr_t first,std::uintptr_t last){
    for(unsigned i=0;i<used;++i)if(first<records[i].address+sizeof(void*)&&records[i].address<last)return true;
    return false;
}
inline unsigned NormalizeSlotsLocked(std::uintptr_t first,std::uintptr_t last,void* copied){
    unsigned changed=0;
    for(unsigned i=0;i<used;++i){const auto& record=records[i];
        if(first>=record.address+sizeof(void*)||record.address>=last)continue;
        const auto begin=first>record.address?first:record.address;
        const auto end=last<record.address+sizeof(void*)?last:record.address+sizeof(void*);
        const auto offset=begin-record.address,count=end-begin;
        auto* output=static_cast<unsigned char*>(copied)+(begin-first);
        bool owned=false;
        for(unsigned v=0;v<record.count&&!owned;++v)
            owned=std::memcmp(output,reinterpret_cast<const unsigned char*>(&record.values[v])+offset,count)==0;
        if(!owned)continue;
        if(count<sizeof(void*)&&!LiveKnown(record))continue;
        const auto* originalBytes=reinterpret_cast<const unsigned char*>(&record.original)+offset;
        for(std::size_t b=0;b<count;++b)if(output[b]!=originalBytes[b]){output[b]=originalBytes[b];++changed;}
    }
    return changed;
}
}
inline bool RecordSlot(void** address,void* original,void* replacement){
    AcquireSRWLockExclusive(&Detail::lock);
    const bool okay=Detail::RecordSlotLocked(address,original,replacement);
    ReleaseSRWLockExclusive(&Detail::lock);return okay;
}
inline bool PublishSlot(void** address,void* original,void* replacement,bool install){
    using namespace Detail;
    AcquireSRWLockExclusive(&lock);
    if(!RecordSlotLocked(address,original,replacement)){ReleaseSRWLockExclusive(&lock);return false;}
    DWORD protection=0,unused=0;
    if(!VirtualProtect(address,sizeof(void*),PAGE_READWRITE,&protection)){ReleaseSRWLockExclusive(&lock);return false;}
    void* expected=install?original:replacement;
    void* value=install?replacement:original;
    const bool changed=InterlockedCompareExchangePointer(address,value,expected)==expected;
    const bool restored=VirtualProtect(address,sizeof(void*),protection,&unused)!=FALSE;
    if(changed&&!restored){
        InterlockedCompareExchangePointer(address,expected,value);
        VirtualProtect(address,sizeof(void*),protection,&unused);
    }
    ReleaseSRWLockExclusive(&lock);return changed&&restored;
}
inline bool HasOverlap(const void* source,SIZE_T bytes){
    using namespace Detail;std::uintptr_t first=0,last=0;
    if(!Span(source,bytes,first,last))return false;
    if(KL2HookBytesOverlap(source,bytes))return true;
    bool result=false;AcquireSRWLockShared(&lock);
    for(unsigned i=0;i<used;++i)if(first<records[i].address+sizeof(void*)&&records[i].address<last){result=true;break;}
    ReleaseSRWLockShared(&lock);return result;
}
inline unsigned Normalize(const void* source,void* copied,SIZE_T bytes){
    using namespace Detail;std::uintptr_t first=0,last=0,copyFirst=0,copyLast=0;
    if(!copied||!Span(source,bytes,first,last)||!Span(copied,bytes,copyFirst,copyLast)||
       (first<copyLast&&copyFirst<last))return 0;
    AcquireSRWLockShared(&lock);
    const bool liveDestination=LiveDestination(copyFirst,copyLast)||KL2HookBytesOverlap(copied,bytes)!=FALSE;
    ReleaseSRWLockShared(&lock);if(liveDestination)return 0;
    unsigned changed=KL2NormalizeHookBytes(source,copied,bytes);
    AcquireSRWLockShared(&lock);
    changed+=NormalizeSlotsLocked(first,last,copied);
    ReleaseSRWLockShared(&lock);return changed;
}
// Readable source and disjoint writable scratch are the caller's contract.
// Hold data publication stable while the MinHook layer atomically snapshots
// its code mutations. Release both locks before invoking any native updater.
inline unsigned CopyNormalized(const void* source,void* copied,SIZE_T bytes){
    using namespace Detail;std::uintptr_t first=0,last=0,copyFirst=0,copyLast=0;
    if(!source||!copied||!Span(source,bytes,first,last)||!Span(copied,bytes,copyFirst,copyLast)||
       (first<copyLast&&copyFirst<last))return 0;
    AcquireSRWLockShared(&lock);
    if(LiveDestination(copyFirst,copyLast)||KL2HookBytesOverlap(copied,bytes)){ReleaseSRWLockShared(&lock);return 0;}
    unsigned changed=KL2CopyNormalizedHookBytes(source,copied,bytes);
    changed+=NormalizeSlotsLocked(first,last,copied);
    ReleaseSRWLockShared(&lock);return changed;
}
}
