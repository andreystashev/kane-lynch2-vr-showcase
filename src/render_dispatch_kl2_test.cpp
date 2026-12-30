#define WIN32_LEAN_AND_MEAN
#include "render_dispatch_kl2.hpp"
#include <cstdio>
#include <cstdlib>
static unsigned checks;
void require(bool test,const char* message){
    ++checks;
    if(!test){std::fprintf(stderr,"%s\n",message);std::exit(1);}
}
using namespace RenderDispatchKL2;
static unsigned polls=0;
bool probe(bool run){++polls;SetLastError(12);return !run;}
int main(){
    auto* mem=static_cast<unsigned char*>(VirtualAlloc(nullptr,32768,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    require(mem!=nullptr,"allocation");
    const auto at=reinterpret_cast<std::uintptr_t>(mem);
    auto* slot=reinterpret_cast<unsigned*>(mem);
    *slot=42;
    require(Bind(at,42,54)&&*slot==54,"exact");
    require(!Bind(at,42,40)&&*slot==54,"replaced");
    require(!Bind(at,0,40)&&!Bind(at+1,54,2)&&!Bind(0,54,32)&&!Bind(at,54,0),"invalid");
    DWORD was=0;
    require(VirtualProtect(mem,4096,PAGE_READONLY,&was)&&!Bind(at,54,1)&&*slot==54,"read only");
    require(VirtualProtect(mem,4096,PAGE_NOACCESS,&was)&&!Bind(at,54,1),"inaccessible");
    require(VirtualProtect(mem,4096,PAGE_READWRITE,&was)&&*slot==54,"restore");
    for(unsigned i=0;i<256;++i)require(Select(i)==((i&~111u)==0||i==31||i==63||i==127?i:0),"option");
    unsigned queries=0;
    bool guarded=false;
    const auto query=[&]{++queries;return true;};
    require(PaletteSlot(at,query,guarded)&&!guarded&&queries==1,"native fallback");
    requested=15;
    {
        RenderReadKL2::Consumer queue(true);
        Scope primary(true);
        SetLastError(55);
        primary.Progress(probe);
        require(polls==2&&primary.s.polls==1&&primary.s.ready==1&&GetLastError()==55,"one probe, no wait");
        require(PaletteSlot(at,query,guarded)&&!guarded&&queries==2,"first");
        require(PaletteSlot(at,query,guarded)&&guarded&&queries==2,"same");
        require(PaletteSlot(at+4,query,guarded)&&!guarded&&queries==3,"different field");
        {
            RenderReadKL2::Consumer nested(true);
            Scope inner(true);
            require(!Scope::Get(Head)&&PaletteSlot(at+4,query,guarded)&&!guarded&&queries==4,"nested");
        }
        require(Scope::Get(Head)==&primary,"restore");
        unsigned char dst[Limit+8]{};
        unsigned called=0;
        for(unsigned i=0;i<Limit+8;++i)mem[i]=static_cast<unsigned char>(i*3);
        auto copy=[&](DWORD owner,unsigned bytes){return MappedCopy(at,owner,dst,bytes,[&]{++called;std::memcpy(dst,mem,bytes);return true;});};
        for(unsigned i=0;i<200;++i){
            mem[0]=static_cast<unsigned char>(i);
            unsigned n=1+(i*541)%Limit;
            require(copy(GetCurrentThreadId(),n)&&!std::memcmp(mem,dst,n),"exact copy");
        }
        require(primary.s.checked==64&&primary.s.mapped==200&&called==64,"warmup");
        require(copy(0,96)&&copy(GetCurrentThreadId(),Limit+1)&&called==66,"foreign writer and limit");
        require(!Bounded(0,1)&&!Bounded(at,0)&&!Bounded(0x7ffeffff,2),"bounds");
    }
    requested=31;
    {
        RenderReadKL2::Consumer queue(true);
        Scope s(true);
        require(PaletteSlot(at+4,query,guarded)&&!guarded&&queries==5,"expires");
        require(PaletteSlot(at+4,query,guarded)&&guarded&&queries==6&&s.s.slotChecks==1,"verify");
        unsigned char dst=0;
        require(MappedCopy(at,GetCurrentThreadId(),&dst,1,[&](){dst=mem[0]^64;return true;})&&dst==(mem[0]^64)&&blocked&&!Scope::current,"preserve native and disable");
    }
    {
        RenderReadKL2::Consumer queue(true);
        Scope s(true);require(!s.mode&&!Scope::current&&Snapshot().errors==1,"sticky failure");
    }
    blocked=false;
    {
        RenderReadKL2::Consumer queue(true);
        Scope s(true);
        unsigned char d=0;
        require(VirtualProtect(mem,4096,PAGE_NOACCESS,&was),"revoke");
        require(!MappedCopy(at,GetCurrentThreadId(),&d,1,[](){return false;})&&blocked,"read fault");
    }
    require(VirtualFree(mem,0,MEM_RELEASE),"free");
    std::printf("KL2 dispatch %u passed\n",checks);
}
