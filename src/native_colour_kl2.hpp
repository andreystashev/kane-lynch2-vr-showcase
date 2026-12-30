#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <emmintrin.h>

// In the standard renderer one native job packs up to 32 vertex records.
// This step only converts the game's existing attributes. Geometry, draw
// order and the position of each eye stay with their native producers.
namespace NativeColourKL2 {
constexpr std::uint32_t Entry=0x7bb50;
struct Part {std::uint32_t offset,size;std::uint64_t hash;};
inline constexpr Part parts[]={
    {Entry,282,0xd6f90e365e0a52c7ull},{0x40ac5e,92,0x19bf2895cd489f1bull},
    {0x4631e0,194,0x5cbd7cfaf9ca4bcbull},
    {0x3a8a50,149,0xa107bf42c254f2ceull},{0x68d330,28,0x02f712d7d6dbc276ull},
};
template<class Reader> bool Qualified(Reader read){
    unsigned char bytes[282];
    double scale=0,bias=0,normal=0,uv=0;
    if(!read(0x7654a0,&scale,sizeof scale)||!read(0x735790,&bias,sizeof bias)||
       !read(0x7283d8,&normal,sizeof normal)||!read(0x785298,&uv,sizeof uv)||
       uv!=double(1.f/65535.f)||scale!=255.0||bias!=0.5||normal!=127.5)return false;
    for(const auto& part:parts){
        if(part.size>sizeof bytes||!read(part.offset,bytes,part.size))return false;
        std::uint64_t hash=14695981039346656037ull;
        for(unsigned i=0;i<part.size;++i)hash=(hash^bytes[i])*1099511628211ull;
        if(hash!=part.hash)return false;
    }
    return true;
}
using Word=std::uint32_t;
struct Input {Word colour;std::uint16_t v,u;};
struct Output {Word primary,direction,secondary,colour;float u,v;};
static_assert(sizeof(Input)==8&&sizeof(Output)==24);
struct Channels {float a[32],unused[3][32],r[32],g[32],b[32],x[32],y[32],z[32],r2[32],g2[32],b2[32];};
static_assert(sizeof(Channels)==13*32*sizeof(float));
using Function=void(__thiscall*)(void*,Output*,const void*,const Input*,unsigned);
inline Function original=nullptr;
inline std::uintptr_t image=0;
struct Stats {std::uint64_t calls=0,checked=0,different=0,skipped=0;};
inline SRWLOCK lock=SRWLOCK_INIT;
inline Stats totals;
inline std::atomic<bool> faulted{false},validated{false};
inline Stats Snapshot(){
    AcquireSRWLockShared(&lock);const auto result=totals;ReleaseSRWLockShared(&lock);
    return result;
}
struct Scope {
    inline static thread_local Scope* active=nullptr;
    inline static thread_local unsigned depth=0;
    Scope* previous=active;
    bool verify;
    Stats stats;
    // Always shadow the first eligible build, even in normal play.
    Scope(bool use,bool check):verify(check||!validated.load(std::memory_order_relaxed)){
        active=use&&!depth&&!faulted.load(std::memory_order_relaxed)?this:nullptr;
        ++depth;
    }
    ~Scope(){
        --depth;
        active=faulted.load(std::memory_order_relaxed)?nullptr:previous;
        if(stats.checked&&!stats.different)validated.store(true,std::memory_order_relaxed);
        if(!stats.calls&&!stats.skipped)return;
        AcquireSRWLockExclusive(&lock);
        totals.calls+=stats.calls;totals.skipped+=stats.skipped;
        totals.checked+=stats.checked;totals.different+=stats.different;
        ReleaseSRWLockExclusive(&lock);
    }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
inline bool Compatible(unsigned cw,unsigned csr){
    // x87 single precision, round to nearest, masked exceptions, matching
    // MXCSR without DAZ/FTZ. Do not change any of the game's FP controls.
    return (cw&0xf3f)==0x3f&&(csr&0xffc0)==0x1f80;
}
inline bool Transform(Output* dest,const Input* source,unsigned n,const Channels& v){
    if(!n||n>32||n%4)return false;
    // The engine truncates colour components to signed 64 bits. For these
    // finite inputs the conversions also fit signed 32 bits. Colours use
    // wrapping addition. Only direction components saturate.
    __m128i invalid=_mm_setzero_si128();
    const auto load=[&](const float* ptr){
        const auto x=_mm_loadu_ps(ptr);
        auto bits=_mm_and_si128(_mm_castps_si128(x),_mm_set1_epi32(0x7fffffff));
        invalid=_mm_or_si128(invalid,_mm_cmpgt_epi32(bits,_mm_set1_epi32(0x4a800000)));
        return x;
    };
    for(unsigned i=0;i<n;i+=4){
        const auto channel=[&](const float* c){
            return _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(load(c+i),_mm_set1_ps(255.f)),_mm_set1_ps(.5f)));
        };
        const auto normal=[&](const float* c){
            const auto scale=_mm_set1_ps(127.5f);
            auto x=_mm_add_ps(_mm_mul_ps(load(c+i),scale),scale);
            return _mm_cvttps_epi32(_mm_min_ps(_mm_set1_ps(255.f),_mm_max_ps(_mm_setzero_ps(),x)));
        };
        const auto rgb=[](__m128i r,__m128i g,__m128i b){
            return _mm_add_epi32(_mm_add_epi32(_mm_slli_epi32(r,16),_mm_slli_epi32(g,8)),b);
        };
        const auto alpha=_mm_slli_epi32(channel(v.a),24);
        const auto p=_mm_add_epi32(alpha,rgb(channel(v.r),channel(v.g),channel(v.b)));
        const auto s=_mm_add_epi32(alpha,rgb(channel(v.r2),channel(v.g2),channel(v.b2)));
        const auto d=rgb(normal(v.x),normal(v.y),normal(v.z));
        alignas(16) Word first[4],second[4],direction[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(first),p);
        _mm_store_si128(reinterpret_cast<__m128i*>(second),s);
        _mm_store_si128(reinterpret_cast<__m128i*>(direction),d);
        for(unsigned lane=0;lane<4;++lane){
            Input info{0xffffffffu,0,0};
            if(source)std::memcpy(&info,source+i+lane,sizeof info);
            const Output out{first[lane],direction[lane],second[lane],info.colour,
                             info.u*(1.f/65535.f),info.v*(1.f/65535.f)};
            std::memcpy(dest+i+lane,&out,sizeof out);
        }
    }
    return !_mm_movemask_epi8(invalid);
}
inline void __fastcall Convert(void* self,void*,Output* dest,const void* geometry,const Input* source,unsigned n){
    auto* scope=Scope::active;
    if(!scope||reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=image+0x40acba)
        return original(self,dest,geometry,source,n);
    unsigned short cw;
    __asm__ volatile("fnstcw %0":"=m"(cw));
    // Scratch channels are live only for this call. Never write a partial
    // block to a mapped vertex buffer or read that buffer for comparison.
    const auto& channels=*reinterpret_cast<const Channels*>(image+0xaf6170);
    Output result[32];
    if(!Compatible(cw,_mm_getcsr())||!Transform(result,source,n,channels)){
        scope->stats.skipped+=n;
        return original(self,dest,geometry,source,n);
    }
    scope->stats.calls+=n;
    if(scope->verify){
        Output stock[32];
        original(self,stock,geometry,source,n);
        scope->stats.checked+=n;
        if(std::memcmp(result,stock,n*sizeof(Output))){
            ++scope->stats.different;
            faulted.store(true,std::memory_order_relaxed);
            Scope::active=nullptr;
        }
        std::memcpy(dest,stock,n*sizeof(Output));
    }else std::memcpy(dest,result,n*sizeof(Output));
}
}
