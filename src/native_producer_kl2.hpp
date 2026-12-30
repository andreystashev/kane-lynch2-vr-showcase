#pragma once
#include <windows.h>
#include <emmintrin.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include "render_read_kl2.hpp"
#include "native_root_pose_kl2.hpp"
#include "MinHook.h"

namespace NativeProducerKL2 {
using Ptr=std::uintptr_t;
using Q=std::uint64_t;
constexpr unsigned Sort=1,Lod=2,Delivery=4,Nodes=8,Check=16,Default=Sort|Lod|Nodes;
inline unsigned Select(unsigned v){return v<=15||v==27||v==31?v:0;}
inline std::atomic<unsigned> requested{Default},active{0},available{0};
inline std::atomic<bool> fault{false};
// Independent of the original 1 ms polling experiment. The wait hook
// is only installed at startup when explicitly enabled or in the default
// Shared9 mode. No process priorities or CPU assignments are changed.
constexpr unsigned LateCopy=1,RadixOrder=2,DefaultPacing=LateCopy|RadixOrder;
inline unsigned Pacing(unsigned v){return v<=3?v:0;}
inline std::atomic<unsigned> pacing{DefaultPacing},activePacing{0};
struct Stats {
    Q radix=0;
    Q sortTicks=0;
    Q points=0,directions=0,walkChecked=0,poses=0,poseChecks=0;
    Q sorts=0,sorted=0,checked=0,ties=0,entries=0,errors=0;
    Q reads=0,primed=0,direct=0,compared=0;
};
inline Stats totals{};
inline SRWLOCK lock=SRWLOCK_INIT;
inline Stats Snapshot(){
    AcquireSRWLockShared(&lock);auto s=totals;ReleaseSRWLockShared(&lock);return s;
}
inline thread_local RenderReadKL2::Window pages;
struct Scope {
    inline static thread_local Scope* current=nullptr;
    inline static thread_local unsigned depth=0,warmSort=0,warmLod=0,warmNodes=0,warmPoses=0;
    Scope* prior=current;
    Stats s{};
    unsigned mode=0,pace=0;
    bool checkSort=false,checkNodes=false;
    explicit Scope(bool paired){
        const unsigned bits=available.load(std::memory_order_acquire);
        unsigned want=requested.load(std::memory_order_relaxed);
        if(!depth&&paired&&!fault.load(std::memory_order_acquire))
            mode=(want&Check)?((bits&want)==(want&15)?want:0):want&bits;
        if(!depth){
            active.store(mode,std::memory_order_relaxed);
            pace=paired?pacing.load(std::memory_order_relaxed):0;
            activePacing.store(pace,std::memory_order_relaxed);
        }
        current=mode?this:nullptr;
        ++depth;
        if(!mode)return;
        checkSort=(mode&Check)||warmSort<4;
        checkNodes=(mode&Check)||warmNodes<4;
        if(mode&Lod)pages.Begin(((mode&Check)||warmLod<4)?7:3,RenderReadKL2::Extend,RenderReadKL2::Cross);
    }
    void Fail(){++s.errors;fault.store(true);current=nullptr;}
    ~Scope(){
        --depth;
        if(mode&Lod){
            const auto& c=pages.counts;
            s.reads=c.reads;s.primed=c.primed;s.direct=c.direct;s.compared=c.checked;
            if(c.faults||c.different)Fail();
            pages.mode=0;
        }
        current=prior;
        if(!mode)return;
        if(!s.errors){
            if(warmSort<4&&s.checked)++warmSort;
            if(warmNodes<4&&s.points>s.poses&&s.directions>3*s.poses)++warmNodes;
            if(warmPoses<4&&s.poseChecks)++warmPoses;
            if(warmLod<4&&s.compared)++warmLod;
        }
        AcquireSRWLockExclusive(&lock);
        totals.sortTicks+=s.sortTicks;
        totals.radix+=s.radix;
        totals.points+=s.points;totals.directions+=s.directions;totals.walkChecked+=s.walkChecked;
        totals.poses+=s.poses;totals.poseChecks+=s.poseChecks;
        totals.sorts+=s.sorts;totals.sorted+=s.sorted;totals.checked+=s.checked;totals.ties+=s.ties;
        totals.entries+=s.entries;totals.errors+=s.errors;
        totals.reads+=s.reads;totals.primed+=s.primed;totals.direct+=s.direct;totals.compared+=s.compared;
        ReleaseSRWLockExclusive(&lock);
    }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
template<class Reader> inline bool Read(Ptr at,void* data,std::size_t bytes,Reader slow){
    auto* scope=Scope::current;
    if(!scope||!(scope->mode&Lod))return slow();
    return pages.Read(RenderReadKL2::Scene,at,data,bytes,slow);
}
using Compare=int(__cdecl*)(const void*,const void*);
using SortFn=void(__cdecl*)(void*,std::size_t,std::size_t,Compare);
using U=std::uint32_t;
struct Item {U key,owner,entry;};
inline constexpr unsigned Limit=4096;
// Native comparison is signed subtraction of the sort keys, then the
// owner pointers. After both ranges have been checked, a stable byte
// sort (owner first, key second) has exactly the same strict order.
inline void Radix(Item* items,unsigned count,Item* work){
    unsigned bins[8][256]{};
    for(unsigned i=0;i<count;++i){
        const auto& row=items[i];
        for(unsigned j=0;j<4;++j){
            ++bins[j][(row.owner>>(8*j))&255];
            ++bins[j+4][(row.key>>(8*j))&255];
        }
    }
    auto* src=items;
    for(unsigned j=0;j<8;++j){
        auto* offsets=bins[j];
        const unsigned shift=(j&3)*8;
        const auto byte=[&](const Item& row){return ((j<4?row.owner:row.key)>>shift)&255;};
        if(offsets[byte(src[0])]==count)continue;
        unsigned prefix=0;
        for(unsigned i=0;i<256;++i){
            const auto size=offsets[i];
            offsets[i]=prefix;prefix+=size;
        }
        Item* dst=src==items?work:items;
        for(unsigned i=0;i<count;++i)dst[offsets[byte(src[i])]++]=src[i];
        src=dst;
    }
    if(src!=items)std::memcpy(items,src,count*sizeof(Item));
}
inline bool SortItems(Item* items,unsigned n,Item* work=nullptr){
    if(n<2||n>Limit)return false;
    U lo=~0u,hi=0;
    for(unsigned i=0;i<n;++i){
        lo=(std::min)(lo,items[i].key);hi=(std::max)(hi,items[i].key);
        if(items[i].owner>INT32_MAX)return false;
    }
    // The native comparator subtracts 32-bit fields. Decline signed wraparound.
    if(hi-lo>INT32_MAX)return false;
    if(work)Radix(items,n,work);
    else std::sort(items,items+n,[](const Item& a,const Item& b){
        return a.key<b.key||(a.key==b.key&&a.owner<b.owner);
    });
    // Different queue entries can compare equal. Preserve CRT tie ordering.
    for(unsigned i=1;i<n;++i)
        if(items[i].owner==items[i-1].owner&&items[i].entry!=items[i-1].entry)return false;
    return true;
}
// These two native builders walk local transforms from child to root.
// A vector is only 12 bytes. Never load or store a fourth component.
struct PoseNode {
    float basis[9],offset[3];
    unsigned char tail[32];
    const PoseNode* parent;
};
static_assert(offsetof(PoseNode,parent)==0x50);
inline bool FpMode(unsigned cw,unsigned csr){return (cw&0xf3f)==0x3f&&(csr&0xffc0)==0x1f80;}
template<bool point> inline bool Chain(const PoseNode* p,const float* input,float* result){
    __m128 v=_mm_setr_ps(input[0],input[1],input[2],0);
    for(unsigned depth=0;p;p=p->parent,++depth){
        if(depth>=64||reinterpret_cast<Ptr>(input)-reinterpret_cast<Ptr>(p)<sizeof(PoseNode)||
           reinterpret_cast<Ptr>(p)-reinterpret_cast<Ptr>(input)<12)return false;
        const auto x=_mm_shuffle_ps(v,v,0);
        const auto y=_mm_shuffle_ps(v,v,0x55);
        const auto z=_mm_shuffle_ps(v,v,0xaa);
        // Keep the original x87 single-precision order, including the
        // two separate additions. The unused lane is inside the node.
        const auto row=[&](unsigned offset){
            __m128 data;
            std::memcpy(&data,reinterpret_cast<const unsigned char*>(p)+offset,16);
            return data;
        };
        const auto a=_mm_mul_ps(x,row(24));
        const auto b=_mm_mul_ps(y,row(12));
        const auto c=_mm_mul_ps(z,row(0));
        v=_mm_add_ps(_mm_add_ps(a,b),c);
        if(point)v=_mm_add_ps(v,row(36));
    }
    const auto mask=_mm_set1_epi32(0x7f800000);
    const auto bad=_mm_cmpeq_epi32(_mm_and_si128(_mm_castps_si128(v),mask),mask);
    if(_mm_movemask_epi8(bad)&4095)return false;
    alignas(16) float dst[4];_mm_store_ps(dst,v);
    std::memcpy(result,dst,12);return true;
}
// The native pose builder starts with Z,Y,X basis rows and a zero
// origin. Carry all four vectors through the same *live* parent chain.
// Lane zero is the point. Scalar addition preserves the sign of every
// zero in the three direction lanes. No intermediate matrices or FMA.
struct PoseResult {float rows[12];};
inline bool Overlap(const void* a,unsigned an,const void* b,unsigned bn){
    const auto x=reinterpret_cast<Ptr>(a),y=reinterpret_cast<Ptr>(b);
    return x-y<bn||y-x<an;
}
inline bool BuildPose(const PoseNode* node,const float* basis,const float* origin,PoseResult& answer){
    if(!node||!basis||!origin||Overlap(basis,36,origin,12))return false;
    __m128 x=_mm_setr_ps(0,0,0,1),y=_mm_setr_ps(0,0,1,0),z=_mm_setr_ps(0,1,0,0);
    unsigned depth=0;
    for(auto p=node;p;p=p->parent){
        if(++depth>64||Overlap(p,sizeof(*p),basis,36)||Overlap(p,sizeof(*p),origin,12))return false;
        const auto column=[&](unsigned i){
            const auto a=_mm_mul_ps(x,_mm_set1_ps(p->basis[6+i]));
            const auto b=_mm_mul_ps(y,_mm_set1_ps(p->basis[3+i]));
            const auto c=_mm_mul_ps(z,_mm_set1_ps(p->basis[i]));
            return _mm_add_ss(_mm_add_ps(_mm_add_ps(a,b),c),_mm_load_ss(p->offset+i));
        };
        const auto nx=column(0),ny=column(1),nz=column(2);
        x=nx;y=ny;z=nz;
    }
    const auto mask=_mm_set1_epi32(0x7f800000);
    const auto invalid=[&](__m128 v){return _mm_cmpeq_epi32(_mm_and_si128(_mm_castps_si128(v),mask),mask);};
    if(_mm_movemask_epi8(_mm_or_si128(invalid(x),_mm_or_si128(invalid(y),invalid(z)))))return false;
    __m128 w=_mm_setzero_ps();
    _MM_TRANSPOSE4_PS(x,y,z,w);
    _mm_storeu_ps(answer.rows,y);
    _mm_storeu_ps(answer.rows+3,z);
    _mm_storeu_ps(answer.rows+6,w);
    std::memcpy(answer.rows+9,&x,12);
    return true;
}
#if defined(__i386__) || defined(_M_IX86)
inline Ptr image=0;
using Walk=void(__thiscall*)(const PoseNode*,float*);
inline Walk original[2]{};
template<bool point> void __fastcall Transform(const PoseNode* node,void*,float* out){
    auto* scope=Scope::current;
    if(!scope||!(scope->mode&Nodes)||!out||!node)return original[point](node,out);
    unsigned short cw;
    __asm__ volatile("fnstcw %0":"=m"(cw));
    float answer[3];
    if(!FpMode(cw,_mm_getcsr())||!Chain<point>(node,out,answer))return original[point](node,out);
    if(point)++scope->s.points;else ++scope->s.directions;
    if(scope->checkNodes){
        ++scope->s.walkChecked;
        original[point](node,out);
        if(std::memcmp(answer,out,12))scope->Fail();
    }else std::memcpy(out,answer,12);
}
using PoseFn=void(__thiscall*)(const PoseNode*,float*,float*);
inline PoseFn originalPose=nullptr;
inline void __fastcall TransformPose(const PoseNode* node,void*,float* basis,float* origin){
    if(const auto filter=NativeRootPoseKL2::filter){
        const auto caller=reinterpret_cast<Ptr>(__builtin_return_address(0));
        originalPose(node,basis,origin);
        filter(reinterpret_cast<Ptr>(node),caller,origin);
        return;
    }
    auto* scope=Scope::current;
    if(!scope||!(scope->mode&Nodes))return originalPose(node,basis,origin);
    unsigned short cw;
    __asm__ volatile("fnstcw %0":"=m"(cw));
    PoseResult answer;
    if(!FpMode(cw,_mm_getcsr())||!BuildPose(node,basis,origin,answer))return originalPose(node,basis,origin);
    ++scope->s.poses;scope->s.directions+=3;++scope->s.points;
    if((scope->mode&Check)||Scope::warmPoses<4){
        // The native builder calls the individual detours. Bypass them
        // during comparison to keep the original x87 path as the oracle.
        Scope::current=nullptr;
        originalPose(node,basis,origin);
        Scope::current=scope;
        ++scope->s.poseChecks;scope->s.walkChecked+=4;
        if(std::memcmp(answer.rows,basis,36)||std::memcmp(answer.rows+9,origin,12))scope->Fail();
        return;
    }
    std::memcpy(basis,answer.rows,36);
    std::memcpy(origin,answer.rows+9,12);
}
template<class Reader> void InstallNodes(Ptr base,Reader read){
    struct Block {U at,n;Q checksum;};
    constexpr Block code[]={{0x317890,53,0x9b2c17fa9b05ed2eull},{0x3b3020,65,0x48f9b266936f39adull},
        {0x2be1c0,105,0xb7adbf15c06eceebull},{0x2a4d0,47,0x9b765361230fdc97ull}};
    const auto matches=[&](Block v){
        unsigned char bytes[105];if(v.n>sizeof(bytes)||!read(v.at,bytes,v.n))return false;
        Q sum=14695981039346656037ull;
        for(unsigned n=0;n<v.n;++n)sum=(sum^bytes[n])*1099511628211ull;
        return sum==v.checksum;
    };
    for(auto v:code)if(!matches(v))return;
    constexpr Block pose{NativeRootPoseKL2::Getter,98,0x44984aa99b678096ull};
    const bool poseMatches=matches(pose);
    for(unsigned i=0;i<2;++i){
        auto* target=reinterpret_cast<void*>(base+code[i].at);
        if(MH_CreateHook(target,reinterpret_cast<void*>(i?&Transform<true>:&Transform<false>),
                         reinterpret_cast<void**>(original+i))!=MH_OK)return;
        if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return;}
    }
    available.fetch_or(Nodes);
    if(!poseMatches)return;
    auto* target=reinterpret_cast<void*>(base+pose.at);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&TransformPose),reinterpret_cast<void**>(&originalPose))!=MH_OK)return;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return;}
    NativeRootPoseKL2::producerImage.store(base,std::memory_order_release);
}
inline SortFn stockSort=nullptr;
inline void __cdecl Order(void* base,std::size_t count,std::size_t size,Compare compare){
    auto* scope=Scope::current;
    if(!scope||!(scope->mode&Sort)||size!=4||count<16||count>Limit||
       reinterpret_cast<Ptr>(compare)!=image+0xbe440||
       reinterpret_cast<Ptr>(__builtin_return_address(0))!=image+0x96f2c)return stockSort(base,count,size,compare);
    ++scope->s.sorts;
    // All input pointers are read by the native comparison. No object or
    // key survives this call. Do not sort the live array until qualified.
    static thread_local Item items[Limit];
    auto* entries=static_cast<U*>(base);
    for(unsigned i=0;i<count;++i){
        const U owner=*reinterpret_cast<const U*>(entries[i]);
        items[i]={*reinterpret_cast<const U*>(owner+16),owner,entries[i]};
    }
    static thread_local Item work[Limit];
    const bool radix=(scope->pace&RadixOrder)&&count>=256;
    LARGE_INTEGER before{},after{};QueryPerformanceCounter(&before);
    if(!SortItems(items,count,radix?work:nullptr)){
        ++scope->s.ties;
        return stockSort(base,count,size,compare);
    }
    QueryPerformanceCounter(&after);scope->s.sortTicks+=after.QuadPart-before.QuadPart;
    if(radix)++scope->s.radix;
    scope->s.entries+=count;
    if(scope->checkSort){
        stockSort(base,count,size,compare);++scope->s.checked;
        for(unsigned i=0;i<count;++i)if(entries[i]!=items[i].entry){scope->Fail();break;}
    }else{
        for(unsigned i=0;i<count;++i)entries[i]=items[i].entry;
        ++scope->s.sorted;
    }
}
template<class Reader> void Install(Ptr base,Reader read){
    available.fetch_or(Lod);
    if(IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE))InstallNodes(base,read);
    constexpr unsigned char key[]={0x8b,0x44,0x24,0x04,0x8b,0,0x8b,0x4c,0x24,0x08,0x8b,0x10,0x8b,0x09,0x8b,0x09,
        0x8b,0x42,0x10,0x2b,0x41,0x10,0x75,0x04,0x8b,0xc2,0x2b,0xc1,0xc3};
    constexpr unsigned char call[]={0x68,0x40,0xe4,0x4b,0,0x6a,4,0x57,0x55,0xff,0x15,0x58,4,0xb1,0};
    unsigned char data[sizeof key]{};
    if(base!=0x400000||!read(0xbe440,data,sizeof key)||std::memcmp(data,key,sizeof key)||
       !read(0x96f1d,data,sizeof call)||std::memcmp(data,call,sizeof call))return;
    // Restrict the import replacement to the game. Every other caller,
    // comparator, width or thread is forwarded without inspecting its input.
    auto* slot=reinterpret_cast<void**>(base+0x710458);
    auto* q=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"msvcr90.dll"),"qsort"));
    if(!q||*slot!=q)return;
    image=base;stockSort=reinterpret_cast<SortFn>(q);
    DWORD old=0;
    if(!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&old))return;
    bool ok=InterlockedCompareExchangePointer(slot,reinterpret_cast<void*>(&Order),q)==q;
    DWORD ignored=0;VirtualProtect(slot,sizeof(void*),old,&ignored);
    if(ok)available.fetch_or(Sort);
}
#else
template<class Reader> void Install(Ptr,Reader){}
#endif
}
