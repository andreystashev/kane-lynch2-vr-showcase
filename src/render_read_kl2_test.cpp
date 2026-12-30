#define WIN32_LEAN_AND_MEAN
#include "render_read_kl2.hpp"
#include "render_counters_kl2.hpp"
#include "native_colour_kl2.hpp"
#include <limits>
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks=0;
void Check(bool ok,const char* why){
    ++checks;
    if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}
}
}
static void CheckVertexColours(){
    using namespace NativeColourKL2;
    Check(Compatible(0x7f,0x1fa1)&&!Compatible(0x27f,0x1f80)&&!Compatible(0x77f,0x1f80)&&
          !Compatible(0x7f,0x9fc0)&&!Compatible(0x7f,0x3f80),"precision and rounding gates");
    Channels v{};
    Input input[32]{};
    Output output[32]{};
    const auto pack=[](float value){return Word(int(value*255.f+.5f));};
    for(int i=0;i<32;++i){
        v.r[i]=i/31.f;v.g[i]=.5f;v.b[i]=(31-i)/31.f;v.a[i]=1;
        v.r2[i]=-1;v.g2[i]=1.5f;v.b2[i]=0;
        v.x[i]=2;v.y[i]=0;v.z[i]=-2;
        input[i]={Word(42+i),std::uint16_t(33*i),65535};
    }
    Check(Transform(output,input,32,v),"complete native vertex block");
    for(unsigned i=0;i<32;++i){
        const auto& c=output[i];
        Check(c.primary==((255u<<24)+(pack(v.r[i])<<16)+(128u<<8)+pack(v.b[i]))&&
            c.secondary==((255u<<24)+(pack(-1)<<16)+(pack(1.5f)<<8))&&c.direction==0xff7f00u&&
            c.colour==42+i&&c.u==1.f&&c.v==33*i*(1.f/65535.f),"channels, clipping, wrap and UV");
    }
    Check(Transform(output,nullptr,4,v)&&output[3].colour==0xffffffffu&&!output[3].u&&!output[3].v,"no extra channels");
    Check(!Transform(output,input,33,v)&&!Transform(output,input,31,v)&&!Transform(output,input,0,v),"partial and long blocks");
    v.b[31]=std::numeric_limits<float>::infinity();
    Check(!Transform(output,input,32,v),"non-finite colour");
    v.b[31]=1e9f;
    Check(!Transform(output,input,32,v),"large colour");
    {
        Scope outer(true,true);
        Check(Scope::active==&outer,"qualified producer");
        {Scope inner(true,false);Check(!Scope::active,"nested build calls native");}
        Check(Scope::active==&outer,"outer producer restored");
    }
    Check(!Scope::active,"no colour conversion outside BuildViews");
}
int main(){
    CheckVertexColours();
    using namespace RenderReadKL2;
    static_assert(sizeof(void*)==4);
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    auto* p=static_cast<unsigned char*>(VirtualAlloc(nullptr,12288,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    Check(p,"fixture allocation");
    const auto at=reinterpret_cast<std::uintptr_t>(p);
    unsigned value=0;
    Check(!Window::Eligible(0,4)&&!Window::Eligible(0xfffffff0,64)&&!Window::Eligible(at,0)&&
          !Window::Eligible(at,513)&&!Window::Eligible(at+4094,4)&&Window::Eligible(at+4092,4),"span bounds");
    for(unsigned i=0;i<8192;++i)p[i]=static_cast<unsigned char>(i*31);
    unsigned char copy[Window::ExtendedBytes];
    for(unsigned n=1;n<=Window::ExtendedBytes;++n){
        Check(KL2CopyRenderBytes(copy,p+4096-n,n)&&!std::memcmp(copy,p+4096-n,n),"exact read at page end");
    }
    Check(!Select(4)&&!Select(5)&&!Select(8)&&Select(7)==7,"modes");
    for(unsigned i=0;i<32;++i){
        const bool valid=i<=3||i==7||(i>=8&&i<=11)||i==15;
        Check(SubmissionMode(i)==(valid?i:0u),"submission masks");
    }
    SetSubmission(0);
    Set(Both);
    {
        Consumer ignored(false);
        Check(Read(Hands,at,&value,4)&&!window.counts.reads,"unqualified consumer");
    }
    {
        Consumer activeScope(true);
        Check(Read(Hands,at,&value,4)&&window.counts.primed==1&&!window.counts.direct,"page first read");
        p[0]=34;
        Check(Read(Weapon,at,&value,4)&&value%256==34&&window.counts.direct==1,"fresh value, same page");
        Check(Read(Weapon,at+4094,&value,4)&&window.counts.direct==1,"straddling pages use Windows");
        {Consumer inner(true);Check(Read(Weapon,at,&value,4)&&window.counts.direct==1,"nested consumer");}
        Set(Hands);
        Check(Read(Weapon,at,&value,4)&&window.counts.direct==2,"mode latched for whole submission");
    }
    {
        Consumer next(true);
        Check(Read(Weapon,at,&value,4)&&window.counts.primed==0,"disabled category");
        Check(Read(Hands,at,&value,4)&&window.counts.primed==1&&!window.counts.direct,"page expires with draw");
    }
    Window cold;
    cold.Begin(Both);
    Check(!cold.Read(Hands,at,&value,4,[](){return false;})&&cold.counts.rejected==1,"unreadable page stays cold");
    Check(cold.Read(Hands,at,&value,4,[](){return true;})&&cold.counts.primed==1&&!cold.counts.direct,"retry uses stock");
    Window compare;
    compare.Begin(Both|Verify);
    auto stock=[&](){std::memcpy(&value,p,4);return true;};
    Check(compare.Read(Hands,at,&value,4,stock)&&compare.Read(Hands,at,&value,4,stock)&&
          compare.counts.checked==1&&!compare.counts.different,"verification agrees");
    Check(compare.Read(Hands,at,&value,4,[&](){value=21;return true;})&&value==21&&
          compare.counts.different==1&&!compare.mode,"mismatch returns stock and disables");
    {
        Window extra;
        bool used=false;
        const auto run=[&](unsigned kind,unsigned n,unsigned offset=0){
            used=false;
            return extra.Read(kind,at+offset,copy,n,[&](){
                used=true;
                if(n<=sizeof copy)std::memcpy(copy,p+offset,n);
                return true;
            });
        };
        extra.Begin(Both,0);
        Check(run(Scene,4)&&used&&run(Hands,604)&&used&&!extra.counts.reads,"stock submission");
        extra.Begin(Hands,Extend);
        Check(run(Scene,4)&&used&&run(Hands,604)&&used&&!extra.counts.reads,"limited mask");
        extra.Begin(Both,Extend);
        Check(run(Scene,4)&&used&&extra.counts.primed==1,"prime scene page");
        Check(run(Scene,604)&&!used&&!std::memcmp(p,copy,604),"scene read");
        Check(run(Weapon,620)&&!used&&!std::memcmp(p,copy,620),"weapon read");
        Check(run(Hands,640,3456)&&!used&&!std::memcmp(p+3456,copy,640),"upper bound");
        Check(run(Hands,641)&&used&&run(Scene,640,3457)&&used,"size or crossing");
        Check(extra.counts.wide==3&&extra.counts.scene==1,"scene and wide telemetry");
        extra.Begin(Both,7);
        Check(run(Weapon,4)&&used&&run(Weapon,4)&&!used,"legacy reads remain direct");
        Check(run(Scene,4)&&used&&run(Hands,620)&&used&&extra.counts.checked==2&&
              !extra.counts.different,"verify only extended reads");
        Check(extra.Read(Scene,at,copy,4,[&](){copy[0]^=1;return true;})&&
              !extra.mode&&extra.counts.different==1,"scene mismatch disables");
    }
    {
        using namespace RenderCountersKL2;
        {Submission off(false);Increment(World);Check(Total(World)==1,"immediate");}
        {
            Submission batch(true);
            for(unsigned i=0;i<Count;++i)Increment(i);
            Check(Total(World)==1&&!Total(Draw3),"pending");
            {Submission inner(true);Increment(Mesh);Check(Total(Mesh)==1,"nested immediate");}
            Increment(Draw3);
        }
        Check(Total(Mesh)==2&&Total(World)==2&&Total(Draw3)==2&&flushed==Count+1,"exact flush");
        {Submission batch(true);Increment(Mesh);}
        Check(Total(Mesh)==3&&flushed==Count+2,"no double accounting");
    }
    {
        Window span;
        const auto edge=at+4096-128;
        const auto reference=[&](){std::memcpy(copy,p+4096-128,604);return true;};
        Check(QueueMode(0)==0&&QueueMode(15)==15&&!QueueMode(12)&&!QueueMode(32),"queue modes");
        span.Begin(Both,Extend,0);
        Check(span.Read(Hands,edge,copy,604,reference)&&!span.counts.reads,"two pages disabled");
        span.Begin(Both,Batch,Cross);
        Check(span.Read(Hands,edge,copy,604,reference)&&!span.counts.reads,"require extended reader");
        span.Begin(Both,Extend,Cross);
        Check(span.Read(Scene,at,copy,4,reference)&&span.counts.primed==1,"first page primed");
        Check(span.Read(Hands,edge,copy,604,reference)&&span.counts.primed==2&&!span.counts.cross,"second page cold");
        p[4096+200]^=1;
        Check(span.Read(Hands,edge,copy,604,[](){return false;})&&
              !std::memcmp(copy,p+4096-128,604)&&span.counts.cross==1,"two adjacent live pages");
        Check(!span.Read(Hands,edge,copy,641,[](){return false;})&&span.counts.cross==1,"reject overlong ranges");
        span.Begin(Both,Extend,15);
        Check(span.Read(Hands,edge,copy,604,reference)&&span.Read(Hands,edge,copy,604,reference)&&
              span.counts.checked==1&&!span.counts.different,"verify crossing");
        Check(span.Read(Hands,edge,copy,604,[&](){reference();copy[603]^=1;return true;})&&
              span.counts.different==1&&!span.mode,"second page mismatch");
        span.Begin(Both,Extend,Cross);
        DWORD protection=0;
        Check(span.Read(Scene,edge,copy,604,reference)&&VirtualProtect(p+4096,4096,PAGE_NOACCESS,&protection),
              "prime then revoke second page");
        Check(!span.Read(Scene,edge,copy,604,[](){return false;})&&!span.mode&&span.counts.faults==1,"second page fault caught");
        DWORD ignored=0;
        Check(VirtualProtect(p+4096,4096,protection,&ignored),"restore second page");
    }
    DWORD old=0;
    {
        Consumer batch(true);
        Check(Read(Hands,at,&value,4),"prime test page");
        Check(VirtualProtect(p,4096,PAGE_NOACCESS,&old),"make page inaccessible");
        Check(!Read(Hands,at,&value,4)&&window.counts.faults==1&&!window.mode,"fault falls back to system reader");
        Check(VirtualProtect(p,4096,old,&old),"restore fixture");
    }
    {Consumer batch(true);Check(!window.mode&&faulted&&Read(Hands,at,&value,4),"fault disables later batches");}
    Check(Snapshot().faults==1&&Snapshot().direct==2,"lifetime totals");
    Check(VirtualFree(p,0,MEM_RELEASE),"free fixture");
    std::printf("KL2 render reads: %u checks passed.\n",checks);
}
