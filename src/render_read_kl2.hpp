#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>

extern "C" int KL2CopyRenderBytes(void* out,const void* source,unsigned size);

// Scope the fast path to the active native consumer. Never use it to
// inspect a gameplay pointer from another thread or another submission.
namespace RenderReadKL2 {
enum Source : unsigned { Hands=1, Weapon=2, Scene=8 };
constexpr unsigned Both=Hands|Weapon, Verify=4;
inline unsigned Select(unsigned mode){
    return mode==Hands||mode==Weapon||mode==Both||mode==(Both|Verify)?mode:0;
}
// The original hand/weapon mask controls model reads independently.
// RenderSubmission controls scene reads, local statistics and vertex colours.
constexpr unsigned Extend=1, Batch=2, Colour=8, DefaultSubmission=Extend|Batch|Colour;
inline unsigned SubmissionMode(unsigned value){
    return (value&~Colour)<=3||value==7||value==15?value:0;
}
inline std::atomic<unsigned> submissionRequested{DefaultSubmission},submissionActive{0};
inline void SetSubmission(unsigned value){
    submissionRequested.store(SubmissionMode(value),std::memory_order_relaxed);
}
// Queue settings are independent of RenderSubmission. Verification
// compares all three paths and returns the stock result.
constexpr unsigned Cross=1, FrameKeys=2, Lens=4, QueueVerify=8, DefaultQueue=Cross|FrameKeys|Lens;
inline unsigned QueueMode(unsigned value){return value<=7||value==15?value:0;}
inline std::atomic<unsigned> queueRequested{DefaultQueue},queueActive{0};
inline void SetQueue(unsigned value){queueRequested.store(QueueMode(value),std::memory_order_relaxed);}
struct Stats {
    std::uint64_t windows=0,reads=0,primed=0,rejected=0,direct=0,checked=0,different=0,faults=0;
    std::uint64_t scene=0,wide=0,cross=0,frames=0,compared=0,stale=0;
    std::uint64_t lenses=0,lensChecked=0,lensMismatch=0;
};
struct Window {
    // Store page identities, never a pointer to the read result or a copy
    // of a game field. The first successful system read primes a page.
    static constexpr unsigned Slots=2048,Bytes=512,ExtendedBytes=640;
    std::uintptr_t pages[Slots]{};
    unsigned mode=0,submission=0,queue=0;
    Stats counts{};
    void Begin(unsigned selected,unsigned options=0,unsigned work=0){
        queue=QueueMode(work);
        mode=Select(selected);submission=SubmissionMode(options);counts={};
        if(mode)std::memset(pages,0,sizeof pages);
    }
    static bool Eligible(std::uintptr_t at,std::size_t n,unsigned limit=Bytes,bool allowCross=false){
        return n&&n<=limit&&at>=0x10000&&at<=0x7fff0000u-n&&(allowCross||(at&4095u)<=4096-n);
    }
    template<class Reader>
    bool Read(unsigned kind,std::uintptr_t address,void* dst,std::size_t bytes,Reader stock){
        const bool extra=(submission&Extend)&&(mode&Both)==Both;
        if(!(kind==Scene?extra:(mode&kind)!=0))return stock();
        const unsigned limit=extra?ExtendedBytes:Bytes;
        if(!Eligible(address,bytes,limit,extra&&(queue&Cross)))return stock();
        // Every covered page must have a successful Windows read from
        // this queue. A missing tag primes both with one full-range read.
        const bool spans=(address&4095u)>4096-bytes;
        ++counts.reads;
        const auto page=address>>12;
        const auto last=page+unsigned(spans);
        auto& known=pages[(page^(page>>9))&(Slots-1)];
        auto& endPage=pages[(last^(last>>9))&(Slots-1)];
        if(known!=page||(spans&&endPage!=last)){
            if(!stock()){
                if(spans){known=0;endPage=0;}
                ++counts.rejected;return false;
            }
            known=page;
            if(spans)endPage=last;
            ++counts.primed;
            return true;
        }
        if(spans)++counts.cross;
        if(kind==Scene)++counts.scene;
        if(bytes>Bytes)++counts.wide;
        if((mode&Verify)||(spans&&(queue&QueueVerify))||((submission&Verify)&&(kind==Scene||bytes>Bytes))){
            unsigned char sample[ExtendedBytes];
            const bool fast=KL2CopyRenderBytes(sample,reinterpret_cast<const void*>(address),bytes)!=0;
            const bool ok=stock();
            ++counts.checked;
            if(!fast){++counts.faults;known=0;endPage=0;mode=0;}
            if(ok!=fast||(ok&&std::memcmp(dst,sample,bytes))){++counts.different;mode=0;}
            return ok;
        }
        if(KL2CopyRenderBytes(dst,reinterpret_cast<const void*>(address),bytes)){
            ++counts.direct;
            return true;
        }
        known=0;endPage=0;++counts.faults;mode=0;
        return stock();
    }
};

inline std::atomic<unsigned> requested{0},active{0};
inline std::atomic<bool> faulted{false};
inline thread_local Window window;
inline SRWLOCK guard=SRWLOCK_INIT;
inline Stats totals{};
inline void Set(unsigned mode){requested.store(Select(mode),std::memory_order_relaxed);}
inline Stats Snapshot(){
    AcquireSRWLockShared(&guard);auto value=totals;ReleaseSRWLockShared(&guard);
    return value;
}
struct Consumer {
    bool outer;
    inline static thread_local unsigned depth=0;
    explicit Consumer(bool eligible):outer(!depth++){
        if(!outer)return;
        const auto mode=eligible&&!faulted.load(std::memory_order_relaxed)?requested.load(std::memory_order_relaxed):0;
        const auto options=eligible?submissionRequested.load(std::memory_order_relaxed):0u;
        const auto work=eligible?queueRequested.load(std::memory_order_relaxed):0u;
        window.Begin(mode,options,work);
        queueActive.store(work,std::memory_order_relaxed);
        submissionActive.store(options,std::memory_order_relaxed);
        active.store(mode,std::memory_order_relaxed);
    }
    Consumer(const Consumer&)=delete;
    Consumer& operator=(const Consumer&)=delete;
    ~Consumer(){
        --depth;
        if(!outer)return;
        window.mode=0;
        const auto& c=window.counts;
        if(c.different||c.faults){faulted.store(true);active.store(0);}
        AcquireSRWLockExclusive(&guard);
        ++totals.windows;totals.reads+=c.reads;totals.primed+=c.primed;totals.rejected+=c.rejected;totals.direct+=c.direct;
        totals.checked+=c.checked;totals.different+=c.different;totals.faults+=c.faults;
        totals.scene+=c.scene;totals.wide+=c.wide;totals.cross+=c.cross;
        totals.frames+=c.frames;totals.compared+=c.compared;totals.stale+=c.stale;
        totals.lenses+=c.lenses;totals.lensChecked+=c.lensChecked;totals.lensMismatch+=c.lensMismatch;
        ReleaseSRWLockExclusive(&guard);
    }
};
inline bool Read(Source kind,std::uintptr_t address,void* out,std::size_t count){
    const auto stock=[&](){
        SIZE_T bytes=0;
        return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),out,count,&bytes)&&bytes==count;
    };
    if(Consumer::depth!=1)return stock();
    return window.Read(kind,address,out,count,stock);
}
}
