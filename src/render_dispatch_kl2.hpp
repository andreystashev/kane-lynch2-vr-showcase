#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include "render_read_kl2.hpp"

extern "C" int KL2BindRenderPalette(volatile long *slot,long expected,long next);

namespace RenderDispatchKL2 {
using U=std::uint64_t;
constexpr unsigned Wake=1, Mapped=2, Head=4, Palette=8, Check=16, Joint=32, Matrix=64;
constexpr unsigned Default=Wake|Mapped|Head|Palette|Joint|Matrix;
inline unsigned Select(unsigned m){
    return !(m&~(Wake|Mapped|Head|Palette|Joint|Matrix))||m==31||m==63||m==127 ? m : 0;
}
inline std::atomic<unsigned> requested{Default},active{0};
inline std::atomic<bool> blocked{false};
struct Stats {
    U matrix=0,matrixChecked=0,matrixSaved=0;
    U joint=0,jointChecked=0,jointSaved=0;
    U slotHits=0,slotChecks=0;
    U polls=0,ready=0,mapped=0,bytes=0,checked=0,head=0,headChecked=0,errors=0;
};
inline SRWLOCK gate=SRWLOCK_INIT;
inline Stats totals{};
inline Stats Snapshot(){
    AcquireSRWLockShared(&gate);const auto s=totals;ReleaseSRWLockShared(&gate);return s;
}
struct Scope {
    unsigned mode;
    std::uintptr_t paletteSlot=0;
    Stats s{};
    inline static thread_local Scope* current=nullptr;
    Scope* previous=current;
    explicit Scope(bool owns):mode(owns&&RenderReadKL2::Consumer::depth==1&&!blocked.load()?
        Select(requested.load(std::memory_order_relaxed)):0){
        current=mode?this:nullptr;
        if(RenderReadKL2::Consumer::depth==1)active.store(mode,std::memory_order_relaxed);
    }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
    ~Scope(){
        current=previous;
        if(!mode&&!s.errors)return;
        AcquireSRWLockExclusive(&gate);
        totals.matrix+=s.matrix;totals.matrixChecked+=s.matrixChecked;totals.matrixSaved+=s.matrixSaved;
        totals.joint+=s.joint;totals.jointChecked+=s.jointChecked;totals.jointSaved+=s.jointSaved;
        totals.slotHits+=s.slotHits;totals.slotChecks+=s.slotChecks;
        totals.polls+=s.polls;totals.ready+=s.ready;
        totals.mapped+=s.mapped;totals.bytes+=s.bytes;totals.checked+=s.checked;
        totals.head+=s.head;totals.headChecked+=s.headChecked;totals.errors+=s.errors;
        ReleaseSRWLockExclusive(&gate);
    }
    void Fail(){++s.errors;blocked.store(true);current=nullptr;}
    static Scope* Get(unsigned bit){
        return current&&(current->mode&bit)&&RenderReadKL2::Consumer::depth==1?current:nullptr;
    }
    // Only the worker that submitted the copies can query D3D9. Never
    // wait, flush the device or consume another signal to publish them.
    void Progress(bool (*poll)(bool)){
        if(!(mode&Wake)||!poll)return;
        const auto saved=GetLastError();
        if(poll(false)){++s.polls;if(!poll(true))++s.ready;}
        SetLastError(saved);
    }
};
// Only an exact, aligned slot that passed VirtualQuery on this native
// queue can avoid a second query. Neither its owner nor its contents are
// cached. Every bind still re-reads the live slot and the skeleton cache.
template<class Query> bool PaletteSlot(std::uintptr_t at,Query query,bool& guarded){
    guarded=false;
    auto* scope=Scope::Get(Palette);
    if(!scope||at<0x10000||at>0x7ffefffcu||(at&3))return query();
    if(at!=scope->paletteSlot){
        if(!query())return false;
        scope->paletteSlot=at;
        return true;
    }
    ++scope->s.slotHits;
    if(scope->mode&Check){
        ++scope->s.slotChecks;
        if(!query()){scope->Fail();return false;}
    }
    guarded=true;
    return true;
}
inline bool Bind(std::uintptr_t address,std::uintptr_t expected,std::uintptr_t next){
    if((address&3)||address<0x10000||address>0x7ffefffcu||!expected||!next)return false;
    return KL2BindRenderPalette(reinterpret_cast<volatile long*>(address),long(expected),long(next))!=0;
}
constexpr unsigned Limit=16384;
inline bool Bounded(std::uintptr_t address,std::size_t bytes){
    return bytes&&bytes<=Limit&&address>=0x10000u&&address<=0x7fff0000u-bytes;
}
// Called inside Cache::Capture, after matching the still-mapped native
// allocation and write token under the HUD lock. Do not retain its pointer.
template<class Stock> bool MappedCopy(std::uintptr_t address,DWORD writer,void* dest,std::size_t bytes,Stock stock){
    auto* scope=Scope::Get(Mapped);
    if(!scope||writer!=GetCurrentThreadId()||!Bounded(address,bytes))return stock();
    static thread_local unsigned primed=0;
    const bool check=(scope->mode&Check)||primed<64;
    static thread_local unsigned char buffer[Limit];
    if(!KL2CopyRenderBytes(check?buffer:dest,reinterpret_cast<const void*>(address),unsigned(bytes))){
        scope->Fail();return stock();
    }
    ++scope->s.mapped;scope->s.bytes+=bytes;
    if(!check)return true;
    ++scope->s.checked;
    const bool valid=stock();
    if(!valid||std::memcmp(buffer,dest,bytes))scope->Fail();
    else if(primed<64)++primed;
    return valid;
}
}
