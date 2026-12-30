// Actual production detours and MinHook on isolated x86 code. Never starts
// the game or calls its collision/action functions.
#include "native_locomotion_kl2.cpp"
#include "native_producer_kl2.hpp"
#include <vector>
#include <fstream>
#include <cstdlib>
namespace {
unsigned checks=0,contacts=0,bodies=0;bool permitted=true;
void Check(bool ok,const char* why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
bool __thiscall Contact(void*){++contacts;return false;}
std::uintptr_t __thiscall Body(void*){++bodies;return 77;}
void __thiscall Root(void*,NativeCameraMath::Basis*,NativeCameraMath::Vec3* position){*position={-3,77,-7};}
void __thiscall RenderRoot(const NativeProducerKL2::PoseNode*,float*,float* p){p[0]=-3;p[1]=77;p[2]=-7;}
struct Memory {
    unsigned char* data;explicit Memory(unsigned size):data(static_cast<unsigned char*>(VirtualAlloc(nullptr,size,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE))){Check(data!=nullptr,"private x86 code allocation");}
    ~Memory(){VirtualFree(data,0,MEM_RELEASE);}
    std::uintptr_t At()const{return reinterpret_cast<std::uintptr_t>(data);}
};
template<class Function>Function Caller(Memory& memory,unsigned rva,void* hook){
    auto* at=memory.data+rva-5;at[0]=0xE8;
    const auto rel=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(hook)-(memory.At()+rva));
    std::memcpy(at+1,&rel,4);at[5]=0xC3;FlushInstructionCache(GetCurrentProcess(),at,6);return reinterpret_cast<Function>(at);
}
}
namespace NativeDualKL2 {bool SimulationCallbackActive(std::uintptr_t player){return permitted&&player==1;}}
namespace NativeWeaponKL2 {bool RecoilSceneActive(){return false;}std::uint32_t RecoilSceneGeneration(){return 1;}}
namespace NativeAimKL2 {
bool TraceHeadClearance(std::uintptr_t,NativeCameraMath::Vec3,float,float& fade,unsigned& count,std::uint32_t,bool* penetrated,HeadSurface* surface,NativeCameraMath::Vec3){if(surface)*surface={};if(penetrated)*penetrated=false;fade=0;count=6;return true;}

std::uintptr_t SceneToken(std::uintptr_t){return 0;}
bool TraceHeadMotion(std::uintptr_t,NativeCameraMath::Vec3,NativeCameraMath::Vec3,float,NativeCameraMath::Vec3&,bool&,unsigned&){return false;}
}
namespace VRBridge {bool Ready(){return false;}SecondaryFireInput ReadVault(){return {};}Tracking HeadPose(){return {};}}
namespace VRBridge {bool ReadRecovery(){return false;}}
namespace NativeReloadKL2 {bool Active(std::uintptr_t){return false;}bool PhysicalActive(std::uintptr_t){return false;}bool HandGripActive(std::uintptr_t,unsigned){return false;}}
namespace NativeCameraKL2 {bool ReadInteractionCentre(std::uintptr_t,std::int32_t,NativeCameraMath::CameraPose&,float&){return false;}bool ReadInteractionEye(std::uintptr_t,NativeCameraMath::CameraPose&){return false;}bool ReadMovementReference(std::uintptr_t,NativeCameraMath::CameraPose&){return false;}}
int main(int argc,char** argv){
    namespace L=NativeLocomotionKL2;Memory image(0x500000);L::image=image.At();L::originalVaultContact=Contact;L::originalVaultBody=Body;L::originalVaultGraph=Body;L::originalVaultRoot=Root;
    const auto contact=Caller<L::VaultContact>(image,0x3A8497,reinterpret_cast<void*>(&L::VaultContactHook));
    const auto body=Caller<L::VaultBody>(image,0x3A84AD,reinterpret_cast<void*>(&L::VaultBodyHook));
    const auto graph=Caller<L::VaultBody>(image,0x3A84DE,reinterpret_cast<void*>(&L::VaultGraphHook));
    auto* actor=reinterpret_cast<void*>(1);
    Check(!contact(actor)&&body(actor)==77,"outside a direct query both exact native callers remain original");
    {
        L::VaultScope scope(1,99);
        Check(contact(actor)&&body(actor)==99,"owned native geometry query uses scanner body without cover entry");
        Check(!contact(reinterpret_cast<void*>(2))&&body(reinterpret_cast<void*>(2))==77,"NPCs do not inherit the local query");
        Check(!L::VaultContactHook(actor,nullptr)&&L::VaultBodyHook(actor,nullptr)==77,"unrelated callers cannot override native context even in scope");
        permitted=false;Check(!contact(actor)&&body(actor)==77,"stale simulation permission keeps original contact/body");permitted=true;
    }
    Check(!contact(actor)&&body(actor)==77&&L::vaultActor==0&&L::vaultBody==0,"scope exit retires the temporary candidate");
    Check(contacts==5&&bodies==5,"original native getters execute once on every fallback");
    {L::VaultScope scope(1,99,101);Check(graph(actor)==101,"clearance graph comes from the same queried candidate as its body");}
    Check(graph(actor)==77,"original graph is restored outside the query");
    NativeProducerKL2::originalPose=RenderRoot;
    for(bool shared:{false,true}){
        const auto root=shared?reinterpret_cast<std::uintptr_t>(&NativeProducerKL2::TransformPose):
                               reinterpret_cast<std::uintptr_t>(&L::VaultRootHook);
        auto* code=image.data+0x449759-13;const unsigned char args[]={0xFF,0x74,0x24,8,0xFF,0x74,0x24,8};std::memcpy(code,args,8);code[8]=0xE8;
        const auto rel=static_cast<std::int32_t>(root-(image.At()+0x449759));std::memcpy(code+9,&rel,4);
        code[13]=0xC2;code[14]=8;code[15]=0;FlushInstructionCache(GetCurrentProcess(),code,16);
        const auto origin=reinterpret_cast<L::VaultRoot>(code);NativeCameraMath::Basis basis{};NativeCameraMath::Vec3 position{};
        NativeCameraMath::CameraPose eye{{{0,0,1},{0,1,0},{1,0,0}},{120,170,240}};
        {L::VaultScope scope(1,99,101,2,eye);origin(reinterpret_cast<void*>(2),&basis,&position);
            Check(position.x==120&&position.z==240&&position.y==77,"scan starts at physical camera XZ while retaining native ground height");
            origin(reinterpret_cast<void*>(3),&basis,&position);Check(position.x==-3&&position.z==-7,"foreign geometry keeps native coordinates");}
        origin(reinterpret_cast<void*>(2),&basis,&position);Check(position.x==-3&&position.z==-7,"outside query ordinary model transforms are untouched");
    }
    Check(MH_Initialize()==MH_OK,"initialize private detour fixture");
    for(int index=1;index<argc;++index){
        std::ifstream file(argv[index],std::ios::binary);std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)),{});
        Check(bytes.size()>1024,"read original PE");const auto u32=[&](unsigned at){std::uint32_t v;std::memcpy(&v,bytes.data()+at,4);return v;};
        const auto u16=[&](unsigned at){std::uint16_t v;std::memcpy(&v,bytes.data()+at,2);return v;};
        const auto pe=u32(0x3C),table=pe+24+u16(pe+20);Memory mapped(u32(pe+24+56));
        for(unsigned section=0;section<u16(pe+6);++section){const auto at=table+40*section;std::memcpy(mapped.data+u32(at+12),bytes.data()+u32(at+20),u32(at+16));}
        for(const auto rva:{NativeVaultKL2::Contact,NativeVaultKL2::GetBody,NativeVaultKL2::GetGraph,NativeVaultKL2::GetRoot}){
            auto* target=mapped.data+rva;unsigned char saved[32];std::memcpy(saved,target,32);void* trampoline=nullptr;
            Check(MH_CreateHook(target,reinterpret_cast<void*>(&L::VaultContactHook),&trampoline)==MH_OK&&trampoline,"original x86 getter instructions support a real MinHook trampoline");
            Check(MH_EnableHook(target)==MH_OK,"enable private native getter detour");
            Check(MH_DisableHook(target)==MH_OK&&MH_RemoveHook(target)==MH_OK&&!std::memcmp(target,saved,32),"retire private hook with exact original bytes restored");
        }
        L::image=mapped.At();
        // Relocate the absolute data reference in this private section copy.
        auto* absolute=mapped.data+NativeVaultKL2::GetBody+5;
        std::uintptr_t value=0;
        std::memcpy(&value,absolute,4);
        value+=L::image-u32(pe+24+28);
        std::memcpy(absolute,&value,4);
        Check(NativeVaultKL2::Profile(L::image,L::Read),"unmodified scanner profile");
        NativeProducerKL2::InstallNodes(L::image,[](unsigned at,void* out,unsigned size){return L::Read(L::image+at,out,size);});
        Check(NativeRootPoseKL2::producerImage.load()==L::image,"renderer owns shared getter");
        Check(!NativeVaultKL2::Profile(L::image,L::Read),"old scanner would reject renderer hook");
        Check(L::VaultProfile(true),"renderer and vault scanner can coexist");
        for(auto rva:{0x317890u,0x3b3020u,0x457110u}){
            Check(MH_RemoveHook(mapped.data+rva)==MH_OK,"retire fixture renderer hook");
        }
        NativeRootPoseKL2::producerImage=0;
        std::printf("Original getter trampolines PASS: %s\n",argv[index]);
    }
    MH_Uninitialize();std::printf("KL2 vault production detours: %u checks PASS; zero game/native action calls.\n",checks);
}
