#pragma once

#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <emmintrin.h>
#include "MinHook.h"
#include "render_read_kl2.hpp"
#include "render_dispatch_kl2.hpp"

namespace NativeMaterialKL2 {
using Word=std::uint32_t;
using Ptr=std::uintptr_t;
constexpr unsigned Arrays=1,Batch=2,Verify=4,Default=Arrays|Batch;
inline unsigned Select(unsigned m){return m<=3||m==7?m:0;}
inline std::atomic<unsigned> requested{Default},active{0},available{0};
inline std::atomic<bool> fault{false};
struct Stats {
    std::uint64_t arrays=0,checked=0,groups=0,verified=0,saved=0,errors=0;
};
inline Stats totals{};
inline SRWLOCK lock=SRWLOCK_INIT;
inline Stats Snapshot(){
    AcquireSRWLockShared(&lock);auto r=totals;ReleaseSRWLockShared(&lock);return r;
}
struct Window {
    unsigned mode=0;
    Stats counts{};
    void Invalidate(){
        ++counts.errors;mode=0;fault.store(true,std::memory_order_release);
    }
};
inline thread_local Window work;
struct Scope {
    bool own;
    explicit Scope(bool accepted):own(RenderReadKL2::Consumer::depth==1){
        if(!own)return;
        unsigned value=accepted&&!fault.load(std::memory_order_acquire)?requested.load(std::memory_order_relaxed):0;
        const auto bits=available.load(std::memory_order_acquire);
        work.mode=(value&bits)==(value&3)?value:0;
        active.store(work.mode,std::memory_order_relaxed);work.counts={};
    }
    ~Scope(){
        if(!own)return;
        work.mode=0;
        auto& c=work.counts;
        AcquireSRWLockExclusive(&lock);
        totals.arrays+=c.arrays;totals.checked+=c.checked;
        totals.groups+=c.groups;totals.verified+=c.verified;totals.saved+=c.saved;totals.errors+=c.errors;
        ReleaseSRWLockExclusive(&lock);
    }
};
inline bool Enabled(unsigned flag){return (work.mode&flag)&&RenderReadKL2::Consumer::depth==1;}

// The game's matrix setter passes row-major source data to a transposed
// float4x4. Keep unusual exponents (including signalling NaNs) on x87.
inline bool Pack(const float* src,float* dest,unsigned count){
    if(count!=4&&count!=16)return false;
    __m128 a=_mm_loadu_ps(src);
    __m128 b,c,d;
    __m128i bad;
    const auto special=[](__m128 v){
        const auto mask=_mm_set1_epi32(0x7f800000);
        const auto bits=_mm_and_si128(_mm_castps_si128(v),mask);
        return _mm_cmpeq_epi32(bits,mask);
    };
    bad=special(a);
    if(count==16){
        b=_mm_loadu_ps(src+4);c=_mm_loadu_ps(src+8);d=_mm_loadu_ps(src+12);
        bad=_mm_or_si128(_mm_or_si128(bad,special(b)),_mm_or_si128(special(c),special(d)));
        if(_mm_movemask_epi8(bad))return false;
        _MM_TRANSPOSE4_PS(a,b,c,d);
        _mm_storeu_ps(dest+4,b);_mm_storeu_ps(dest+8,c);_mm_storeu_ps(dest+12,d);
    }else if(_mm_movemask_epi8(bad))return false;
    _mm_storeu_ps(dest,a);return true;
}
#if defined(__i386__) || defined(_M_IX86)
// Valid only for the checked 32-bit effect implementation and the game's
// two callers below. Never retain an effect or a parameter between draws.
inline Word& Ref(Ptr address,unsigned offset=0){return *reinterpret_cast<Word*>(address+offset);}
inline Ptr game=0,library=0;
constexpr unsigned SetSite=0x165ef0,CommitReturn=0x4e73e6;
using Setter=HRESULT(__thiscall*)(void*,const float*,unsigned);
using Notify=void(__thiscall*)(void*,Ptr);
using Commit=HRESULT(__stdcall*)(Ptr);
inline Setter stockSet=nullptr;
inline Commit stockCommit=nullptr;
inline Notify notifyChange=nullptr;
inline bool HasTable(Ptr fx){return Ref(fx)==library+0xcc88&&Ref(fx,0x5c)==4;}

inline bool FirstArray(unsigned n){
    static thread_local unsigned primed=0;
    if(primed&n)return false;
    primed|=n;return true;
}
inline HRESULT __thiscall SetArray(void* object,const float* data,unsigned n){
    const auto stock=[&]{return stockSet(object,data,n);};
    if(!Enabled(Arrays)||(n!=16&&n!=4)||!data)return stock();
    const auto obj=reinterpret_cast<Ptr>(object);
    const auto key=Ref(obj,0x14);
    if((key&0x80000003u)!=0x80000003u)return stock();
    auto fx=Ref(Ref(Ref(obj,0x10),0x14),0x14);
    if(!HasTable(fx))return stock();
    const auto parameter=~key,info=Ref(parameter,4);
    if(Ref(info)!=3||Ref(info,0x10)!=0)return stock();
    if(n==16){
        if(Ref(info,4)!=2||Ref(info,20)!=4||Ref(info,24)!=4)return stock();
    }else if(Ref(info,4)!=1||Ref(info,20)*Ref(info,24)!=4)return stock();
    auto* dest=reinterpret_cast<float*>(Ref(parameter));
    if(reinterpret_cast<Ptr>(data)-reinterpret_cast<Ptr>(dest)<4*n||
       reinterpret_cast<Ptr>(dest)-reinterpret_cast<Ptr>(data)<4*n)return stock();
    auto& s=work.counts;
    const bool compare=(work.mode&Verify)||FirstArray(n);
    alignas(16) float candidate[16];
    if(!Pack(data,compare?candidate:dest,n))return stock();
    ++s.arrays;
    const auto stamp=Ref(Ref(fx,0x3c));
    if(compare){
        const auto hr=stock();++s.checked;
        if(hr!=S_OK||Ref(Ref(parameter,8))!=stamp||std::memcmp(candidate,dest,4*n))work.Invalidate();
        return hr;
    }
    // Preserve the stock shared parameter update, including the dirty
    // notification even for a value that already compares equal.
    Ref(fx,0x2c)=0;Ref(Ref(parameter,8))=stamp;
    if(Ref(Ref(fx,0x44)))notifyChange(reinterpret_cast<void*>(fx),parameter);
    return HRESULT(Ref(fx,0x2c));
}

// Match the two ordered float bindings of a rigid draw. The state manager
// must receive both matrix rows and the entire following vector range.
// Leave palettes, shared dependencies, preshaders and mixed passes native.
struct Part {
    Ptr dirty,state,source,scratch;
};
struct Plan {
    Word stamp,previous,width;
    Part p[2];
};
inline bool PlanGroup(Ptr fx,Plan& plan){
    if(Ref(fx,0x130)!=2||!HasTable(fx)||(Ref(fx,0x138)&0x45)!=0x40||Ref(fx,0x2c)||
       Ref(Ref(fx,0xc))!=library+0xf230)return false;
    const auto manager=Ref(Ref(fx,0xc),0xc);
    if(!manager||Ref(manager)!=game+0x76713c||!Ref(manager,4))return false;
    const auto list=Ref(fx,0x12c),links=Ref(fx,0xdc),dirty=Ref(fx,0x128),states=Ref(fx,0x4c);
    plan.previous=Ref(Ref(fx,0x64));plan.stamp=Ref(Ref(fx,0x3c));
    if(plan.stamp<=plan.previous||plan.stamp==UINT32_MAX||Ref(fx,0x64)==Ref(fx,0x3c))return false;
    for(unsigned k=0;k<2;++k){
        const unsigned index=Ref(list,4*k),reg=4*k;
        if(index>=Ref(fx,0xd0))return false;
        const auto entries=Ref(links,4*index);
        if(!entries||!Ref(entries)||Ref(entries,4))return false;
        const auto entry=Ref(entries),record=Ref(entry);
        const auto state=states+0x6c*(Ref(entry,12)&0xffffu);
        const unsigned flags=Ref(record,0x10),n=flags&65535;
        if(Ref(record,8)!=0xc000000||(flags&0x620000)!=0x600000||
           (Ref(record,0x14)&65535u)!=reg||!(Ref(state,12)&1)||
           (k?(n!=1&&n!=3):n!=4))return false;
        const auto desc=Ref(record,12),change=Ref(record,4);
        if(!change||Ref(change)<=plan.previous||Ref(desc,0x18)!=index||
           Ref(desc,0x50)!=((n<<16)|reg)||Ref(desc,0x5c)!=16*n)return false;
        plan.p[k]={dirty+index,state,Ref(desc,0x58),Ref(record)};
        plan.width=n;
    }
    // The same pass can own two independent bindings. Contiguity is
    // required for the register range only, never for the CPU buffers.
    const auto a=plan.p[0].scratch,b=plan.p[1].scratch;
    return plan.p[0].dirty!=plan.p[1].dirty&&a&&b&&b-a>=64&&a-b>=16*plan.width;
}
inline void Gather(const Plan& plan,float* rows){
    std::memcpy(rows,reinterpret_cast<void*>(plan.p[0].source),64);
    if(plan.width==3)std::memcpy(rows+16,reinterpret_cast<void*>(plan.p[1].source),48);
    else std::memcpy(rows+16,reinterpret_cast<void*>(plan.p[1].source),16);
}
inline bool Matches(Ptr fx,const Plan& plan,const float* rows){
    if(Ref(fx,0x130)||Ref(fx,0x38)!=plan.previous||Ref(Ref(fx,0x64))!=plan.stamp||
       Ref(Ref(fx,0x3c))!=plan.stamp+1||Ref(fx,0x2c))return false;
    for(auto& p:plan.p)if(*reinterpret_cast<const unsigned char*>(p.dirty)||Ref(p.state,0x10)!=plan.stamp)return false;
    // Query the actual D3D9 device. The effect's own state-manager
    // adapter implements the setter but has no working getter.
    float actual[28];
    auto* device=reinterpret_cast<IDirect3DDevice9*>(Ref(Ref(Ref(fx,0xc),0xc),4));
    return device->GetVertexShaderConstantF(0,actual,4+plan.width)==S_OK&&
        !std::memcmp(actual,rows,16*(4+plan.width))&&
        !std::memcmp(reinterpret_cast<void*>(plan.p[0].scratch),rows,64)&&
        !std::memcmp(reinterpret_cast<void*>(plan.p[1].scratch),rows+16,16*plan.width);
}
// The final parameter in these two passes is bound to both VS and PS.
// Only the exact, consecutive VS[0..4] and PS[0] or PS[0..3] layouts
// qualify. No register gaps, palettes or retained per-effect pointers.
inline bool jointManager=false;
struct JointPlan {
    Word previous,stamp,count;
    Part parts[4];
    unsigned pixelRows;
};
inline unsigned JointBytes(unsigned i,unsigned count){
    return i==0?64u:(count==3&&i==1?48u:16u);
}
inline bool Separate(Ptr a,unsigned n,Ptr b,unsigned m){
    return a&&b&&a-b>=m&&b-a>=n;
}
inline bool JointLayout(Ptr fx,JointPlan& out){
    const auto n=Ref(fx,0x130);
    if((n!=2&&n!=3)||!HasTable(fx)||(Ref(fx,0x138)&0x45)!=0x40||Ref(fx,0x2c)||
       Ref(Ref(fx,0xc))!=library+0xf230)return false;
    const auto manager=Ref(Ref(fx,0xc),0xc);
    if(!manager||Ref(manager)!=game+0x76713c||!Ref(manager,4))return false;
    const auto list=Ref(fx,0x12c),links=Ref(fx,0xdc),dirty=Ref(fx,0x128),states=Ref(fx,0x4c);
    out.previous=Ref(Ref(fx,0x64));out.stamp=Ref(Ref(fx,0x3c));
    if(out.stamp<=out.previous||out.stamp==UINT32_MAX||Ref(fx,0x64)==Ref(fx,0x3c))return false;
    out.count=n;out.pixelRows=n==3?4:1;
    const auto last=Ref(list,4*(n-1));
    if(last>=Ref(fx,0xd0))return false;
    const auto pair=Ref(links,4*last);
    if(!pair||!Ref(pair)||!Ref(pair,4)||Ref(pair,8))return false;
    for(unsigned i=0;i<=n;++i){
        const auto index=i<n-1?Ref(list,4*i):last;
        if(index>=Ref(fx,0xd0)||!*reinterpret_cast<const unsigned char*>(dirty+index))return false;
        const auto entries=Ref(links,4*index);
        if(!entries||!Ref(entries)||(i<n-1&&Ref(entries,4)))return false;
        const auto entry=Ref(entries,i==n?4:0),record=Ref(entry);
        const auto state=states+0x6c*(Ref(entry,12)&65535u);
        const bool pixel=i==n||(i==1&&n==3);
        const unsigned reg=i==n?out.pixelRows-1:(i==n-1?4:0);
        const unsigned bytes=JointBytes(i,n);
        if(Ref(record,8)!=(pixel?0x0d000000u:0x0c000000u)||
           Ref(record,0x10)!=(0x1700000u|bytes/16)||(Ref(record,0x14)&65535u)!=reg||
           !(Ref(state,12)&1))return false;
        const auto desc=Ref(record,12),change=Ref(record,4);
        if(!change||Ref(change)<=out.previous||Ref(desc,0x18)!=index||
           (Ref(desc,0x50)>>16)!=bytes/16||Ref(desc,0x5c)!=bytes)return false;
        const auto src=Ref(desc,0x58),dst=Ref(record);
        if(!Separate(src,bytes,dst,bytes))return false;
        for(unsigned j=0;j<i;++j){
            const auto& before=out.parts[j];
            const auto size=JointBytes(j,n);
            if((i<n&&before.dirty==dirty+index)||!Separate(src,bytes,before.scratch,size)||
               !Separate(dst,bytes,before.source,size)||!Separate(dst,bytes,before.scratch,size))return false;
        }
        out.parts[i]={dirty+index,state,src,dst};
    }
    return true;
}
inline const float* JointRows(const float* rows,unsigned i,unsigned n){
    return rows+(i==0?0:i==n?(n==3?32:20):i==n-1?16:20);
}
inline bool CheckJoint(Ptr fx,IDirect3DDevice9* device,const JointPlan& plan,const float* rows){
    if(Ref(fx,0x130)||Ref(fx,0x38)!=plan.previous||Ref(Ref(fx,0x64))!=plan.stamp||
       Ref(Ref(fx,0x3c))!=plan.stamp+1||Ref(fx,0x2c))return false;
    for(unsigned i=0;i<=plan.count;++i){
        const auto& p=plan.parts[i];
        if(*reinterpret_cast<const unsigned char*>(p.dirty)||Ref(p.state,0x10)!=plan.stamp||
            std::memcmp(reinterpret_cast<void*>(p.scratch),JointRows(rows,i,plan.count),JointBytes(i,plan.count)))return false;
    }
    float actual[36];
    return device->GetVertexShaderConstantF(0,actual,5)==S_OK&&
           device->GetPixelShaderConstantF(0,actual+20,plan.pixelRows)==S_OK&&
           !std::memcmp(actual,rows,16*(5+plan.pixelRows));
}
inline HRESULT CommitJoint(Ptr fx,RenderDispatchKL2::Scope& scope){
    JointPlan plan;
    if(!jointManager||!JointLayout(fx,plan))return stockCommit(fx);
    const auto n=plan.count;
    auto* device=reinterpret_cast<IDirect3DDevice9*>(Ref(Ref(Ref(fx,0xc),0xc),4));
    alignas(16) float rows[36];
    std::memcpy(rows,reinterpret_cast<void*>(plan.parts[0].source),64);
    std::memcpy(rows+16,reinterpret_cast<void*>(plan.parts[n-1].source),16);
    if(n==3)std::memcpy(rows+20,reinterpret_cast<void*>(plan.parts[1].source),48);
    std::memcpy(rows+(n==3?32:20),reinterpret_cast<void*>(plan.parts[n].source),16);
    static thread_local unsigned warm[4]{};
    ++scope.s.joint;
    if((scope.mode&RenderDispatchKL2::Check)||(work.mode&Verify)||warm[n]<128){
        const auto hr=stockCommit(fx);
        ++scope.s.jointChecked;
        if(hr!=S_OK||!CheckJoint(fx,device,plan,rows))scope.Fail();
        else if(warm[n]<128)++warm[n];
        return hr;
    }
    if(device->SetVertexShaderConstantF(0,rows,5)!=S_OK||
       device->SetPixelShaderConstantF(0,rows+20,plan.pixelRows)!=S_OK){
        scope.Fail();return stockCommit(fx);
    }
    Ref(fx,0x38)=plan.previous;
    Ref(Ref(fx,0x64))=plan.stamp;Ref(Ref(fx,0x3c))=plan.stamp+1;
    for(unsigned i=0;i<=n;++i){
        const auto& p=plan.parts[i];
        *reinterpret_cast<unsigned char*>(p.dirty)=0;Ref(p.state,0x10)=plan.stamp;
        std::memcpy(reinterpret_cast<void*>(p.scratch),JointRows(rows,i,n),JointBytes(i,n));
    }
    Ref(fx,0x130)=0;
    // Check the first actual batches as well as the unmodified warm-up.
    if(warm[n]<192){
        if(!CheckJoint(fx,device,plan,rows))scope.Fail();
        else ++warm[n];
    }
    scope.s.jointSaved+=n-1;
    return S_OK;
}
// This stock pass has thirteen 4x4 matrices, nine individual vertex
// constants and four parameters with extra bindings. VS register 61 is a hole: never
// copy, zero or re-submit it. The native pass owns every other register.
constexpr unsigned MatrixRegister(unsigned i){
    return i<13?i*4 : i==13?52 : i<18?57+(i-14) : i<22?53+(i-18) : 62+(i-22);
}
struct MatrixPlan {
    struct Entry {Ptr record,state,scratch;} parts[22];
    Word stamp,previous;
    alignas(16) float rows[61*4];
};
inline bool MatrixLayout(Ptr fx,MatrixPlan& out){
    if(Ref(fx,0x130)!=26||!HasTable(fx)||(Ref(fx,0x138)&0x45)!=0x40||Ref(fx,0x2c)||
       Ref(Ref(fx,0xc))!=library+0xf230)return false;
    const auto manager=Ref(Ref(fx,0xc),0xc);
    if(!manager||Ref(manager)!=game+0x76713c||!Ref(manager,4))return false;
    const auto list=Ref(fx,0x12c),links=Ref(fx,0xdc),dirty=Ref(fx,0x128),states=Ref(fx,0x4c);
    out.previous=Ref(Ref(fx,0x64));out.stamp=Ref(Ref(fx,0x3c));
    if(out.stamp<=out.previous||out.stamp==UINT32_MAX||Ref(fx,0x64)==Ref(fx,0x3c))return false;
    // Tail bindings include effect evaluations. They and register 61
    // remain entirely native. Never fold them into the prefix.
    for(unsigned i=22;i<26;++i){
        const auto index=Ref(list,4*i);
        if(index>=Ref(fx,0xd0))return false;
        const auto entries=Ref(links,4*index);
        if(!entries||!Ref(entries)||!Ref(entries,4)||Ref(entries,8))return false;
        const auto r=Ref(Ref(entries)),tail=Ref(Ref(entries,4));
        if(Ref(r,8)!=0x0c000000u||Ref(r,16)!=(i==25?0x1710001u:0x1700001u)||
           (Ref(r,20)&65535u)!=MatrixRegister(i)||Ref(tail,8)!=0x11000000u||Ref(tail,16)!=0x1910000u)return false;
    }
    Ptr lowIn=~Ptr(0),highIn=0,lowOut=~Ptr(0),highOut=0;
    for(unsigned i=0;i<22;++i){
        const auto index=Ref(list,4*i);
        if(index>=Ref(fx,0xd0)||!*reinterpret_cast<const unsigned char*>(dirty+index))return false;
        const auto entries=Ref(links,4*index);
        if(!entries||!Ref(entries)||Ref(entries,4))return false;
        const auto entry=Ref(entries),record=Ref(entry);
        const auto state=states+0x6c*(Ref(entry,12)&65535u);
        const auto reg=MatrixRegister(i),width=i<13?4u:1u;
        if(Ref(record,8)!=0x0c000000u||Ref(record,16)!=(0x1700000u|width)||
           (Ref(record,20)&65535u)!=reg||!(Ref(state,12)&1))return false;
        const auto desc=Ref(record,12),change=Ref(record,4);
        if(!change||Ref(change)<=out.previous||Ref(desc,0x18)!=index||
           Ref(desc,0x50)!=((width<<16)|reg)||Ref(desc,0x5c)!=width*16)return false;
        const auto src=Ref(desc,0x58),dst=Ref(record);
        if(!src||!dst||src>0x7fff0000u-width*16||dst>0x7fff0000u-width*16)return false;
        lowIn=(std::min)(src,lowIn);highIn=(std::max)(highIn,src+width*16);
        lowOut=(std::min)(dst,lowOut);highOut=(std::max)(highOut,dst+width*16);
        out.parts[i]={record,state,dst};
        if(i<13)std::memcpy(out.rows+reg*4,reinterpret_cast<const void*>(src),64);
        else std::memcpy(out.rows+reg*4,reinterpret_cast<const void*>(src),16);
    }
    return highIn<=lowOut||highOut<=lowIn;
}
inline bool MatchMatrices(Ptr fx,IDirect3DDevice9* device,const MatrixPlan& plan){
    if(Ref(fx,0x130)||Ref(fx,0x38)!=plan.previous||Ref(Ref(fx,0x64))!=plan.stamp||
       Ref(Ref(fx,0x3c))!=plan.stamp+1||Ref(fx,0x2c))return false;
    for(unsigned i=0;i<22;++i){
        const auto& p=plan.parts[i];
        if((Ref(p.record,16)&0x20000u)||Ref(p.state,0x10)!=plan.stamp||
           std::memcmp(reinterpret_cast<void*>(p.scratch),plan.rows+MatrixRegister(i)*4,i<13?64:16))return false;
    }
    float actual[61*4];
    return device->GetVertexShaderConstantF(0,actual,61)==S_OK&&!std::memcmp(actual,plan.rows,sizeof actual);
}
inline HRESULT CommitMatrices(Ptr fx,RenderDispatchKL2::Scope& scope){
    MatrixPlan plan;
    if(!MatrixLayout(fx,plan))return stockCommit(fx);
    auto* device=reinterpret_cast<IDirect3DDevice9*>(Ref(Ref(Ref(fx,0xc),0xc),4));
    static thread_local unsigned warm=0;
    ++scope.s.matrix;
    if((scope.mode&RenderDispatchKL2::Check)||(work.mode&Verify)||warm<128){
        ++scope.s.matrixChecked;
        const auto hr=stockCommit(fx);
        if(hr!=S_OK||!MatchMatrices(fx,device,plan))scope.Fail();
        else if(warm<128)++warm;
        return hr;
    }
    if(device->SetVertexShaderConstantF(0,plan.rows,61)!=S_OK){
        scope.Fail();return stockCommit(fx);
    }
    // Mirror the qualified commit's per-record state immediately before
    // walking the rest. Its second pass clears the processed flags. Keep
    // the list, count, global stamps and dirty bits under D3DX control.
    for(unsigned i=0;i<22;++i){
        const auto& p=plan.parts[i];
        std::memcpy(reinterpret_cast<void*>(p.scratch),plan.rows+MatrixRegister(i)*4,i<13?64:16);
        Ref(p.state,0x10)=plan.stamp;
        Ref(p.record,16)|=0x20000u;
    }
    const auto hr=stockCommit(fx);
    if(warm<192){
        if(hr!=S_OK||!MatchMatrices(fx,device,plan))scope.Fail();
        else ++warm;
    }
    scope.s.matrixSaved+=21;
    return hr;
}
inline HRESULT __stdcall CommitGroup(Ptr fx){
    Plan plan;
    if(!Enabled(Batch)||reinterpret_cast<Ptr>(__builtin_return_address(0))!=game+CommitReturn)return stockCommit(fx);
    if(Ref(fx,0x130)==26){
        if(auto* scope=RenderDispatchKL2::Scope::Get(RenderDispatchKL2::Matrix))return CommitMatrices(fx,*scope);
        return stockCommit(fx);
    }
    if(!PlanGroup(fx,plan)){
        if(auto* scope=RenderDispatchKL2::Scope::Get(RenderDispatchKL2::Joint))return CommitJoint(fx,*scope);
        return stockCommit(fx);
    }
    auto* device=reinterpret_cast<IDirect3DDevice9*>(Ref(Ref(Ref(fx,0xc),0xc),4));
    alignas(16) float rows[28];
    Gather(plan,rows);
    auto& counts=work.counts;
    ++counts.groups;
    static thread_local unsigned warm[4]{};
    if((work.mode&Verify)||warm[plan.width]<64){
        const auto hr=stockCommit(fx);
        ++counts.verified;
        if(hr!=S_OK||!Matches(fx,plan,rows))work.Invalidate();
        else if(warm[plan.width]<64)++warm[plan.width];
        return hr;
    }
    const auto result=device->SetVertexShaderConstantF(0,rows,4+plan.width);
    if(result!=S_OK){work.Invalidate();return stockCommit(fx);}
    ++counts.saved;
    Ref(fx,0x38)=plan.previous;
    Ref(Ref(fx,0x64))=plan.stamp;
    Ref(Ref(fx,0x3c))=plan.stamp+1;
    for(unsigned k=0;k<2;++k){
        const auto& p=plan.p[k];
        *reinterpret_cast<unsigned char*>(p.dirty)=0;
        Ref(p.state,0x10)=plan.stamp;
    }
    std::memcpy(reinterpret_cast<void*>(plan.p[0].scratch),rows,64);
    if(plan.width==3)std::memcpy(reinterpret_cast<void*>(plan.p[1].scratch),rows+16,48);
    else std::memcpy(reinterpret_cast<void*>(plan.p[1].scratch),rows+16,16);
    Ref(fx,0x130)=0;
    return S_OK;
}
inline bool VerifyLibrary(Ptr dx){
    struct PartCode {unsigned offset,size;std::uint64_t sum;};
    constexpr PartCode code[]={
        {0xf8559,954,0x23fc1f0e8afe353full},{0xf3eeb,148,0x5b5703b83aca0fbeull},
        {0xf1bb1,63,0x76acf250bbc81172ull},{0xfc1dc,368,0xbb5183f551fc0edbull},
        {0xfc70a,30,0x4564d7c498c67f90ull},{0xfc019,446,0x4985bf6871246640ull}};
    auto* h=reinterpret_cast<const IMAGE_NT_HEADERS*>(dx+reinterpret_cast<const IMAGE_DOS_HEADER*>(dx)->e_lfanew);
    if(h->FileHeader.TimeDateStamp!=0x4a6d13bb||h->OptionalHeader.SizeOfImage!=0x1e5000)return false;
    for(auto& part:code){
        unsigned char bytes[954];
        std::memcpy(bytes,reinterpret_cast<const void*>(dx+part.offset),part.size);
        // Only these two operands in the setter are relocated by the loader.
        if(part.offset==0xf8559){
            for(unsigned rva:{0xf877bu,0xf88b7u}){
                Word address;
                std::memcpy(&address,bytes+rva-part.offset,4);
                address-=dx-0x10000000u;
                std::memcpy(bytes+rva-part.offset,&address,4);
            }
        }
        std::uint64_t hash=14695981039346656037ull;
        for(unsigned i=0;i<part.size;++i)hash=(hash^bytes[i])*1099511628211ull;
        if(hash!=part.sum)return false;
    }
    return Ref(dx,0xf230+94*4)==dx+0xfc70a&&Ref(dx,0xcc88+32*4)==dx+0xf8559&&Ref(dx,0xcc88+65*4)==dx+0xfc1dc;
}
inline bool Hook(Ptr address,void* callback,void** stock){
    auto* target=reinterpret_cast<void*>(address);
    if(MH_CreateHook(target,callback,stock)!=MH_OK)return false;
    if(MH_EnableHook(target)==MH_OK)return true;
    MH_RemoveHook(target);return false;
}
template<class Read> void Install(Ptr image,Read read){
    const auto dx=reinterpret_cast<Ptr>(GetModuleHandleW(L"d3dx9_42.dll"));
    if(!dx||!VerifyLibrary(dx))return;
    constexpr unsigned char setter[]={0x8b,0x41,0x10,0x8b,0x50,0x14,0x8b,0x42,0x14,0x8b,0x49,0x14,
        0x8b,0x10,0x8b,0x92,0x80,0,0,0,0x56,0x8b,0x74,0x24,0x0c,0x56,0x8b,0x74,0x24,0x0c,
        0x56,0x51,0x50,0xff,0xd2,0x5e,0xc2,8,0};
    constexpr unsigned char caller[]={0x8b,0x4d,0,0x8b,0x91,4,1,0,0,0x55,0xff,0xd2};
    constexpr unsigned char manager[]={0x8b,0x44,0x24,4,0x8b,0x40,4,0x8b,8,0x89,0x44,0x24,4,0x8b,0x81,0x78,1,0,0,0xff,0xe0};
    Word forward=0;
    unsigned char bytes[sizeof(setter)]{};
    if(!read(0x76713c+14*4,&forward,4)||forward!=image+0x138020||
       !read(0x138020,bytes,sizeof(manager))||std::memcmp(bytes,manager,sizeof(manager))||
       !read(SetSite,bytes,sizeof(setter))||std::memcmp(bytes,setter,sizeof(setter))||
       !read(CommitReturn-sizeof(caller),bytes,sizeof(caller))||std::memcmp(bytes,caller,sizeof(caller)))return;
    // Verify the pixel setter independently. Unknown wrappers still use
    // the ordinary effect commit, without disabling the earlier VS path.
    constexpr unsigned char pixel[]={0x8b,0x44,0x24,4,0x8b,0x40,4,0x8b,8,0x89,0x44,0x24,4,0x8b,0x81,0xb4,1,0,0,0xff,0xe0};
    constexpr unsigned char adapter[]={0x8b,0xff,0x55,0x8b,0xec,0xff,0x75,0x14,0x8b,0x45,0x08,0xff,0x75,0x10,0x8b,0x40,
        0x0c,0xff,0x75,0x0c,0x8b,0x08,0x50,0xff,0x51,0x48,0x5d,0xc2,0x10,0};
    jointManager=Ref(dx,0xf230+109*4)==dx+0xfc773&&
        !std::memcmp(reinterpret_cast<const void*>(dx+0xfc773),adapter,sizeof adapter)&&
        read(0x76713c+18*4,&forward,4)&&forward==image+0x3278e0&&
        read(0x3278e0,bytes,sizeof pixel)&&!std::memcmp(bytes,pixel,sizeof pixel);
    game=image;library=dx;notifyChange=reinterpret_cast<Notify>(dx+0xf3eeb);
    unsigned mask=0;
    if(Hook(image+SetSite,reinterpret_cast<void*>(&SetArray),reinterpret_cast<void**>(&stockSet)))mask|=Arrays;
    if(Hook(dx+0xfc1dc,reinterpret_cast<void*>(&CommitGroup),reinterpret_cast<void**>(&stockCommit)))mask|=Batch;
    available.store(mask,std::memory_order_release);
}
#else
template<class Read> void Install(Ptr,Read){}
#endif
}
