#include "native_vault_kl2.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <fstream>
namespace {
unsigned checks=0;
void Check(bool ok,const char* label){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
}
int main(int argc,char** argv){
    NativeVaultKL2::Edge edge;
    NativeCameraMath::CameraPose eye{{{0,0,1},{0,1,0},{1,0,0}},{20,170,40}};
    Check(NativeVaultKL2::Facing(eye,{20,0,120},100)&&!NativeVaultKL2::Facing(eye,{20,0,-40},100),"action faces the physical camera, independent of hidden actor yaw");
    eye.position.y=95;Check(NativeVaultKL2::Facing(eye,{20,0,120},100),"crouching preserves horizontal obstacle eligibility");
    Check(NativeVaultKL2::ScopedContact(1,1,2,0x3A8497),"only owned explicit CanVault may replace cover-contact requirement");
    Check(!NativeVaultKL2::ScopedContact(3,1,2,0x3A8497)&&!NativeVaultKL2::ScopedContact(1,1,2,0x4F557),"NPC and ordinary cover callers retain native contact");
    Check(NativeVaultKL2::ScopedBody(1,1,2,0x3A84AD),"CanVault may read a queried obstacle without actor B50 writes");
    Check(!NativeVaultKL2::ScopedBody(3,1,2,0x3A84AD)&&!NativeVaultKL2::ScopedBody(1,1,0,0x3A84AD)&&!NativeVaultKL2::ScopedBody(1,1,2,0x4F3C0),"foreign, missing or non-query body reads remain native");
    Check(!edge.Step(true,true,1,1,100),"first held input requires release");
    Check(!edge.Step(true,false,1,1,110)&&edge.Step(true,true,1,1,120),"one released-then-pressed intent authorizes a single query");
    Check(!edge.Step(true,true,1,1,140),"held pulse is consumed once");
    edge.Step(true,false,1,1,200);Check(!edge.Step(true,true,1,1,210),"rapid repeated queries obey600ms cooldown");
    edge.Step(true,false,1,1,700);Check(edge.Step(true,true,1,1,720),"deliberate subsequent request can try another obstacle");
    edge.Step(false,false,1,1,750);Check(!edge.Step(true,true,1,1,1500),"missing IPC input cannot rearm a held request");
    edge.Step(true,false,1,1,1600);Check(!edge.Step(true,true,2,1,1700),"scene change fences an old gesture");
    edge.Step(true,false,2,1,1800);Check(!edge.Step(true,true,2,2,1900),"recenter change fences an old gesture");
    edge.Step(true,false,2,2,2000);Check(edge.Step(true,true,2,2,2100),"release in the current context rearms traversal");
    for(int index=1;index<argc;++index){
        std::ifstream file(argv[index],std::ios::binary);std::vector<unsigned char> data((std::istreambuf_iterator<char>(file)),{});
        Check(data.size()>1024,"read original PE without launching game");
        const auto u32=[&](std::size_t at){std::uint32_t v=0;if(at+4<=data.size())std::memcpy(&v,data.data()+at,4);return v;};
        const auto u16=[&](std::size_t at){std::uint16_t v=0;if(at+2<=data.size())std::memcpy(&v,data.data()+at,2);return v;};
        const auto pe=u32(0x3C);Check(u32(pe)==0x4550&&u16(pe+4)==0x14C,"x86 executable PE");
        const auto base=u32(pe+24+28),table=pe+24+u16(pe+20);const auto count=u16(pe+6);
        const auto read=[&](std::uintptr_t at,void* out,std::size_t size){
            if(at<base)return false;const auto rva=at-base;
            for(unsigned section=0;section<count;++section){const auto s=table+40*section,start=u32(s+12),bytes=u32(s+16),raw=u32(s+20);
                if(rva>=start&&rva-start+size<=bytes&&raw+rva-start+size<=data.size()){
                    std::memcpy(out,data.data()+raw+rva-start,size);return true;}}
            return false;
        };
        Check(NativeVaultKL2::Profile(base,read),"original free-standing vault caller, predicate, body getter and ret8 ABI match");
        for(const auto mutate:{NativeVaultKL2::CanVault,NativeVaultKL2::GetBody,NativeVaultKL2::GetGraph,NativeVaultKL2::TryVault,0x4FC49u,0x2FD8B5u,0x2FD93Cu,NativeVaultKL2::Contact,NativeVaultKL2::Scan,0x18FA1Du}){
            const auto changed=[&](std::uintptr_t at,void* out,std::size_t size){const bool ok=read(at,out,size);if(ok&&at==base+mutate)static_cast<unsigned char*>(out)[0]^=1;return ok;};
            Check(!NativeVaultKL2::Profile(base,changed),"changed native contract disables traversal");
        }
        std::printf("Original vault profile PASS: %s\n",argv[index]);
    }
    std::printf("KL2 native vault boundary: %u checks PASS; no native action calls or game launches.\n",checks);
}
