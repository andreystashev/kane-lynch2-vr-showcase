#pragma once
#include <windows.h>
#include <d3d9.h>
#include "native_camera_math.hpp"
#include "release_policy.hpp"
#include <array>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <string>

// Opt-in observation of named market materials and a bounded two-eye window
// refraction capture. Retire after screen-sampling draws from both eyes or
// the fixed name/draw budgets; an untextured normal mask is not completion.
// No native selector, masks, matrices, textures or render states are written.
namespace NativeMarketProbeKL2 {
using Vec3=NativeCameraMath::Vec3;
enum class Kind:unsigned {None,Shark,Ice,Window};
constexpr unsigned Capacity=32;
inline std::atomic<bool> enabled{false};
inline bool marketEnabled=false,windowEnabled=false;
inline std::atomic<unsigned> windowEyes{0},windowMaskEyes{0},windowNameAttempts{0},windowDrawAttempts{0};
inline std::uintptr_t image=0;
inline std::wstring folder;
struct Source {std::uintptr_t camera=0,state=0;Vec3 eye{};std::uint64_t pair=0;unsigned eyeIndex=0;};
struct Context {Kind kind=Kind::None;Source source{};std::uintptr_t instance=0,entry=0,geometry=0;};
inline thread_local Context current;
struct Object {
    std::uintptr_t entry=0,geometry=0,source=0;Kind kind=Kind::None;
    Vec3 world{},eye{};DWORD bindTick=0,drawTick=0,cpuTick=0;
    std::uint64_t binds=0,draws=0,cpuCalls=0,pair=0;unsigned eyeIndex=0;
    float scale=0,distance=0;unsigned selected=0,prepared=0,children=0,childMask=0,allowedChildMask=0,entryFlags=0;
    std::uint32_t excludeFlags=0,entryVtable=0,ownerVtable=0;std::uintptr_t nativeResult=0;bool childReadComplete=false,tracked=false;
};
struct Texture {unsigned width=0,height=0,levels=0,lod=0,min=0,mag=0,mip=0,maxMip=0;float bias=0;unsigned usage=0,format=0;};
struct Raster {
    DWORD tick=0;std::uintptr_t entry=0;unsigned drawKind=0,eye=0;std::uint64_t pair=0,vsHash=0,psHash=0;
    DWORD zEnable=0,zWrite=0,zFunc=0,cull=0,alphaTest=0,alphaRef=0,alphaFunc=0,alphaBlend=0;
    std::array<Texture,8> textures{};float vs[64]{},ps[64]{},world[12]{},view[12]{},worldView[12]{},projection[16]{};
    bool vsValid=false,psValid=false,nativeStateValid=false;char material[192]{};
    unsigned targetWidth=0,targetHeight=0,targetFormat=0;
};
struct Data {unsigned count=0,overflow=0;std::uint64_t materialMatches[3]{},unboundDraws=0,nameAttempts=0,nameReadable=0;std::array<Object,Capacity> objects{};Raster raster[6]{};};
inline SRWLOCK lock=SRWLOCK_INIT;
inline Data data;
inline std::array<std::atomic<std::uintptr_t>,256> watched{};
inline std::atomic<DWORD> lastRaster[6]{};
inline bool Address(std::uintptr_t at,std::size_t n){return at>=0x10000&&n<=UINT32_MAX&&at<=UINT32_MAX-n;}
inline bool Read(std::uintptr_t at,void* out,std::size_t n){SIZE_T got=0;return Address(at,n)&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,n,&got)&&got==n;}
template<class T>bool Value(std::uintptr_t at,T& out){return Read(at,&out,sizeof(out));}
inline Kind Classify(const char* name){
    if(!name)return Kind::None;
    char folded[192]{};unsigned n=0;for(;n+1<sizeof(folded)&&name[n];++n){char c=name[n];if(c=='\\')c='/';if(c>='A'&&c<='Z')c=char(c-'A'+'a');folded[n]=c;}
    if(name[n])return Kind::None;
    const char* leaf=std::strrchr(folded,'/');leaf=leaf?leaf+1:folded;
    const bool rain=!std::strncmp(leaf,"rain",4)||std::strstr(leaf,"_rain")||std::strstr(leaf,"droplet");
    if(leaf!=folded&&std::strncmp(folded,"levels/",7)&&!(windowEnabled&&rain&&!std::strncmp(folded,"effects/",8)))return Kind::None;
    if(!std::strcmp(leaf,"flesh_all_tigershark_01"))return Kind::Shark;
    if(!std::strcmp(leaf,"glass_l01_ice block_01a")||!std::strcmp(leaf,"glass_l01_ice block_01b"))return Kind::Ice;
    if(windowEnabled&&(rain||std::strstr(leaf,"window")||std::strstr(leaf,"glass")||std::strstr(leaf,"refraction")))return Kind::Window;
    return Kind::None;
}
inline void Initialize(const void* anchor,std::uintptr_t base){
    image=base;HMODULE module=nullptr;wchar_t path[MAX_PATH]{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(anchor),&module))return;
    const auto n=GetModuleFileNameW(module,path,MAX_PATH);if(!n||n>=MAX_PATH)return;
    folder=path;const auto slash=folder.find_last_of(L"\\/");if(slash==std::wstring::npos)return;folder.resize(slash+1);
    const auto policy=Kl2ReleasePolicy::Read(folder+L"vr.ini");const bool diagnostic=!policy.quiet;
    marketEnabled=diagnostic&&GetPrivateProfileIntW(L"Diagnostics",L"MarketVisibilityTrace",0,(folder+L"vr.ini").c_str())!=0;
    // Explicitly armed read-only window diagnosis also works in a quiet test
    // package with logging opted in. Clean release profiles remain unarmed.
    windowEnabled=policy.logging&&GetPrivateProfileIntW(L"Diagnostics",L"WindowRefractionTrace",0,(folder+L"vr.ini").c_str())!=0;
    enabled=marketEnabled||windowEnabled;
}
inline bool Name(std::uintptr_t at,char (&out)[192]){
    for(unsigned i=0;i<sizeof(out);i+=16){char chunk[16]{};if(!Read(at+i,chunk,sizeof(chunk)))return false;
        for(unsigned j=0;j<sizeof(chunk);++j){out[i+j]=chunk[j];if(!chunk[j])return true;
            if(static_cast<unsigned char>(chunk[j])<32||static_cast<unsigned char>(chunk[j])>126)return false;}}
    return false;
}
struct MaterialScope {
    Context previous=current;
    MaterialScope(std::uintptr_t instance,const Source& source){
        current={};if(!enabled.load(std::memory_order_relaxed)||!image||!Address(instance,12)||!source.camera||!source.state||!NativeCameraMath::Finite(source.eye))return;
        if(!marketEnabled&&(windowEyes.load(std::memory_order_relaxed)==3||windowDrawAttempts.load(std::memory_order_relaxed)>=128||windowNameAttempts.load(std::memory_order_relaxed)>=8192))return;
        // The pinned wrapper immediately reads the same valid native header.
        std::uint32_t header[3]{};std::memcpy(header,reinterpret_cast<const void*>(instance),sizeof(header));
        if(header[0]!=image+0x797A84)return;
        struct Cached {std::uintptr_t instance=0,name=0;Kind kind=Kind::None;};
        static thread_local std::array<Cached,256> cache{};
        auto& saved=cache[(instance>>5)&255];
        if(saved.instance!=instance||saved.name!=header[1]){char name[192]{};++windowNameAttempts;const bool readable=Name(header[1],name);
            saved={instance,header[1],readable?Classify(name):Kind::None};
            AcquireSRWLockExclusive(&lock);++data.nameAttempts;if(readable)++data.nameReadable;ReleaseSRWLockExclusive(&lock);}
        if(saved.kind==Kind::None)return;
        if(!marketEnabled&&saved.kind!=Kind::Window)return;
        if(saved.kind==Kind::Window&&(source.eyeIndex>1||(windowEyes.load()&(1u<<source.eyeIndex))))return;
        current.kind=saved.kind;current.source=source;current.instance=instance;
        AcquireSRWLockExclusive(&lock);++data.materialMatches[unsigned(saved.kind)-1];ReleaseSRWLockExclusive(&lock);
    }
    ~MaterialScope(){current=previous;}
};
inline bool MeshType(std::uint32_t vt){const auto rva=vt-image;return rva==0x799ED4||rva==0x799F94||rva==0x799FD0||rva==0x79A00C||rva==0x790C4C||rva==0x790DB8;}
inline void World(std::uintptr_t entry,const NativeCameraMath::CameraPose* world,std::uintptr_t state){
    if(!enabled.load(std::memory_order_relaxed)||current.kind==Kind::None||state!=current.source.state||!world)return;
    std::uint32_t vt=0,geometry=0;NativeCameraMath::CameraPose pose{};
    if(!Value(entry,vt)||!MeshType(vt)||!Value(entry+0x198,geometry)||!geometry||!Read(reinterpret_cast<std::uintptr_t>(world),&pose,sizeof(pose)))return;
    // Native props can have scale/shear. Observe their finite WORLD without
    // imposing the rigid camera/hand-pose orthonormality requirement.
    float values[12]{};std::memcpy(values,&pose,sizeof(values));for(float value:values)if(!std::isfinite(value))return;
    current.entry=entry;current.geometry=geometry;const auto now=GetTickCount();
    AcquireSRWLockExclusive(&lock);
    unsigned slot=0;for(;slot<data.count;++slot)if(data.objects[slot].entry==entry&&data.objects[slot].geometry==geometry)break;
    if(slot==data.count){
        if(slot==Capacity){++data.overflow;ReleaseSRWLockExclusive(&lock);return;}
        ++data.count;auto& object=data.objects[slot];object.entry=entry;object.geometry=geometry;object.kind=current.kind;
        auto& key=watched[(entry>>4)&255];const auto old=key.load();key=(!old||old==entry)?entry:UINT32_MAX;
    }
    auto& object=data.objects[slot];object.source=current.source.camera;object.world=pose.position;object.eye=current.source.eye;
    object.pair=current.source.pair;object.eyeIndex=current.source.eyeIndex;object.bindTick=now;++object.binds;
    ReleaseSRWLockExclusive(&lock);
}
// The real main EntryHook invokes this after native selector+prepare. The
// +A byte is reported as prepared, never treated as resident geometry proof.
inline void CPU(std::uintptr_t entry,const void* options,std::uintptr_t result,std::uintptr_t callerRva,bool tracked,std::uintptr_t source){
    if(!enabled.load(std::memory_order_relaxed)||!options||callerRva!=0x96F16)return;
    const auto key=watched[(entry>>4)&255].load(std::memory_order_relaxed);if(key!=entry&&key!=UINT32_MAX)return;
    const auto now=GetTickCount();Object object;unsigned slot=0;
    AcquireSRWLockShared(&lock);for(;slot<data.count;++slot)if(data.objects[slot].entry==entry){object=data.objects[slot];break;}
    const bool found=slot<data.count;ReleaseSRWLockShared(&lock);
    if(!found||(object.cpuTick&&now-object.cpuTick<250)||now-object.bindTick>30000||(source&&source!=object.source))return;
    std::uint32_t geometry=0,vt=0,children=0;std::uint16_t count=0,flags=0;std::uint8_t prepared=0;
    if(!Value(entry,vt)||!MeshType(vt)||!Value(entry+0x198,geometry)||geometry!=object.geometry||!Value(entry+6,count)||!Value(entry+4,flags)||
       !Value(entry+0x14,children)||!Value(entry+0xA,prepared)||!Value(entry+0x144,object.excludeFlags))return;
    const auto at=reinterpret_cast<std::uintptr_t>(options);
    if(!Value(at,object.scale)||!Value(at+0x14,object.distance)||!Value(at+0x18,object.selected)||
       !std::isfinite(object.scale)||!std::isfinite(object.distance))return;
    std::uint32_t owner=0;object.ownerVtable=0;
    if(Value(geometry+0x60,owner)&&owner)Value(owner,object.ownerVtable);
    object.entryVtable=vt;object.prepared=prepared;object.entryFlags=flags;object.children=count;object.childMask=object.allowedChildMask=0;
    object.childReadComplete=count<=256;
    for(unsigned i=0;object.childReadComplete&&i<count;++i){std::uint32_t child=0,excluded=0;std::uint8_t mask=0;
        if(!Value(children+i*4,child)||!Value(child+0xC,excluded)||!Value(child+0x10,mask)){object.childReadComplete=false;break;}
        object.childMask|=mask;if(!(excluded&object.excludeFlags))object.allowedChildMask|=mask;}
    object.cpuTick=now;++object.cpuCalls;object.nativeResult=result;object.tracked=tracked;
    AcquireSRWLockExclusive(&lock);auto& destination=data.objects[slot];
    // Keep concurrent GPU timestamps/counters; publish only this CPU sample.
    if(destination.entry==entry&&destination.geometry==geometry){
        destination.scale=object.scale;destination.distance=object.distance;destination.selected=object.selected;destination.prepared=object.prepared;
        destination.children=object.children;destination.childMask=object.childMask;destination.allowedChildMask=object.allowedChildMask;
        destination.entryVtable=object.entryVtable;destination.ownerVtable=object.ownerVtable;destination.entryFlags=object.entryFlags;destination.excludeFlags=object.excludeFlags;destination.childReadComplete=object.childReadComplete;
        destination.cpuTick=object.cpuTick;destination.cpuCalls=object.cpuCalls;destination.nativeResult=result;destination.tracked=tracked;
    }
    ReleaseSRWLockExclusive(&lock);
}
inline std::uint64_t ShaderCode(IDirect3DDevice9* device,bool pixel){
    IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
    if(pixel){if(FAILED(device->GetPixelShader(&ps))||!ps)return 0;}else if(FAILED(device->GetVertexShader(&vs))||!vs)return 0;
    UINT n=0;HRESULT result=pixel?ps->GetFunction(nullptr,&n):vs->GetFunction(nullptr,&n);
    std::array<unsigned char,16384> bytes{};std::uint64_t hash=0;
    if(SUCCEEDED(result)&&n&&n<=bytes.size()&&SUCCEEDED(pixel?ps->GetFunction(bytes.data(),&n):vs->GetFunction(bytes.data(),&n))){
        hash=14695981039346656037ULL;for(unsigned i=0;i<n;++i){hash^=bytes[i];hash*=1099511628211ULL;}
        static std::uint64_t saved[16]{};static unsigned used=0;bool exists=false;
        for(unsigned i=0;i<used;++i)if(saved[i]==hash)exists=true;
        if(!exists&&used<16&&!folder.empty()){
            wchar_t path[MAX_PATH]{};
            const int length=std::swprintf(path,MAX_PATH,L"%lsKaneLynch2VR-market-%ls-%llu.bin",folder.c_str(),pixel?L"ps":L"vs",static_cast<unsigned long long>(hash));
            FILE* out=length>0&&length<MAX_PATH?_wfopen(path,L"wb"):nullptr;
            if(out){const bool complete=std::fwrite(bytes.data(),1,n,out)==n;std::fclose(out);if(complete)saved[used++]=hash;}}
    }
    if(vs)vs->Release();if(ps)ps->Release();return hash;
}
inline unsigned SampledSlots(const std::uint32_t* words,std::size_t count){
    if(!words||count<2||(words[0]!=0xFFFF0300&&words[0]!=0xFFFF0200))return 0;
    unsigned mask=0;for(std::size_t at=1;at<count;){const auto token=words[at],op=token&65535u;if(token==0xFFFF)break;
        const auto step=op==0xFFFE?1+((token>>16)&32767u):1+((token>>24)&15u);if(step<2||step>count-at)return 0;
        if((op==66||op==93||op==95)&&step>=4){const auto sampler=words[at+3];const unsigned type=((sampler>>28)&7)|((sampler>>8)&24),slot=sampler&2047;
            if(type==10&&slot<8)mask|=1u<<slot;}
        at+=step;
    }return mask;
}
inline unsigned SampledSlots(IDirect3DDevice9* device){
    IDirect3DPixelShader9* shader=nullptr;if(FAILED(device->GetPixelShader(&shader))||!shader)return 0;
    std::array<std::uint32_t,4096> words{};UINT bytes=sizeof words;unsigned mask=0;
    if(SUCCEEDED(shader->GetFunction(words.data(),&bytes))&&bytes%4==0)mask=SampledSlots(words.data(),bytes/4);shader->Release();return mask;
}
inline void Draw(IDirect3DDevice9* device,unsigned kind){
    if(!enabled.load(std::memory_order_relaxed)||current.kind==Kind::None)return;
    const bool window=current.kind==Kind::Window;
    bool screenTexture=false;
    if(window){if(windowDrawAttempts.fetch_add(1)>=128||current.source.eyeIndex>1)return;
        // The first observed shader was an untextured normal mask, not the
        // pass sampling the world. Do not retire the probe on that mask.
        const auto sampled=SampledSlots(device);
        for(unsigned i=0;i<8;++i){if(!(sampled&(1u<<i)))continue;IDirect3DBaseTexture9* base=nullptr;
            if(SUCCEEDED(device->GetTexture(i,&base))&&base&&base->GetType()==D3DRTYPE_TEXTURE){D3DSURFACE_DESC d{};
                if(SUCCEEDED(static_cast<IDirect3DTexture9*>(base)->GetLevelDesc(0,&d))&&(d.Usage&D3DUSAGE_RENDERTARGET)&&d.Width>=64&&d.Height>=64)screenTexture=true;}
            if(base)base->Release();}
    }
    const auto now=GetTickCount();const unsigned family=window?(screenTexture?4:2)+current.source.eyeIndex:unsigned(current.kind)-1;
    if(family>=6)return;
    AcquireSRWLockExclusive(&lock);bool found=false;
    for(unsigned i=0;i<data.count;++i){auto& object=data.objects[i];if(object.entry==current.entry&&object.geometry==current.geometry){++object.draws;object.drawTick=now;found=true;break;}}
    if(!found)++data.unboundDraws;ReleaseSRWLockExclusive(&lock);
    const auto last=lastRaster[family].load();if(last&&(window||now-last<500))return;lastRaster[family]=now;
    Raster sample;sample.tick=now;sample.entry=current.entry;sample.drawKind=kind;sample.eye=current.source.eyeIndex;sample.pair=current.source.pair;
    std::uint32_t name=0;if(Value(current.instance+4,name)&&name)Name(name,sample.material);
    IDirect3DSurface9* target=nullptr;if(SUCCEEDED(device->GetRenderTarget(0,&target))&&target){D3DSURFACE_DESC d{};if(SUCCEEDED(target->GetDesc(&d))){sample.targetWidth=d.Width;sample.targetHeight=d.Height;sample.targetFormat=d.Format;}target->Release();}
    device->GetRenderState(D3DRS_ZENABLE,&sample.zEnable);device->GetRenderState(D3DRS_ZWRITEENABLE,&sample.zWrite);device->GetRenderState(D3DRS_ZFUNC,&sample.zFunc);
    device->GetRenderState(D3DRS_CULLMODE,&sample.cull);device->GetRenderState(D3DRS_ALPHATESTENABLE,&sample.alphaTest);
    device->GetRenderState(D3DRS_ALPHAREF,&sample.alphaRef);device->GetRenderState(D3DRS_ALPHAFUNC,&sample.alphaFunc);device->GetRenderState(D3DRS_ALPHABLENDENABLE,&sample.alphaBlend);
    sample.vsValid=SUCCEEDED(device->GetVertexShaderConstantF(0,sample.vs,16));sample.psValid=SUCCEEDED(device->GetPixelShaderConstantF(0,sample.ps,16));
    sample.nativeStateValid=Read(current.source.state+0x9C,sample.world,sizeof(sample.world))&&Read(current.source.state+0xCC,sample.view,sizeof(sample.view))&&
        Read(current.source.state+0xFC,sample.worldView,sizeof(sample.worldView))&&Read(current.source.state+0x414,sample.projection,sizeof(sample.projection));
    sample.vsHash=ShaderCode(device,false);sample.psHash=ShaderCode(device,true);
    for(unsigned i=0;i<sample.textures.size();++i){IDirect3DBaseTexture9* base=nullptr;
        if(SUCCEEDED(device->GetTexture(i,&base))&&base&&base->GetType()==D3DRTYPE_TEXTURE){auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};auto& t=sample.textures[i];
            if(SUCCEEDED(texture->GetLevelDesc(0,&desc))){t.width=desc.Width;t.height=desc.Height;t.levels=texture->GetLevelCount();t.lod=texture->GetLOD();t.usage=desc.Usage;t.format=desc.Format;}
            const auto sampler=[&](D3DSAMPLERSTATETYPE state,unsigned& out){DWORD value=0;if(SUCCEEDED(device->GetSamplerState(i,state,&value)))out=value;};
            DWORD bias=0;sampler(D3DSAMP_MINFILTER,t.min);sampler(D3DSAMP_MAGFILTER,t.mag);
            sampler(D3DSAMP_MIPFILTER,t.mip);sampler(D3DSAMP_MAXMIPLEVEL,t.maxMip);device->GetSamplerState(i,D3DSAMP_MIPMAPLODBIAS,&bias);std::memcpy(&t.bias,&bias,4);}
        if(base)base->Release();}
    AcquireSRWLockExclusive(&lock);data.raster[family]=sample;ReleaseSRWLockExclusive(&lock);
    if(window&&sample.vsHash&&sample.psHash&&sample.nativeStateValid){if(screenTexture)windowEyes.fetch_or(1u<<sample.eye);else windowMaskEyes.fetch_or(1u<<sample.eye);}
}
inline Data Snapshot(){AcquireSRWLockShared(&lock);const auto result=data;ReleaseSRWLockShared(&lock);return result;}
inline void Floats(FILE* out,const float* p,unsigned count){std::fputc('[',out);for(unsigned i=0;i<count;++i){if(i)std::fputc(',',out);if(std::isfinite(p[i]))std::fprintf(out,"%.7g",p[i]);else std::fputs("null",out);}std::fputc(']',out);}
inline void WriteJSON(FILE* out){
    std::fprintf(out,"\"windowRefractionCapture\":{\"maskEyes\":%u,\"screenSampleEyes\":%u,\"drawAttempts\":%u,\"drawBudget\":128},",windowMaskEyes.load(),windowEyes.load(),windowDrawAttempts.load());
    const auto s=Snapshot();std::fprintf(out,"\"marketVisibilityTrace\":{\"enabled\":%s,\"readOnly\":true,\"mainCpuPathOnly\":true,\"windowEyes\":%u,\"nameAttempts\":%llu,\"nameReadable\":%llu,\"matches\":[%llu,%llu,%llu],\"overflow\":%u,\"unboundDraws\":%llu,\"objects\":[",
        enabled?"true":"false",windowEyes.load(),static_cast<unsigned long long>(s.nameAttempts),static_cast<unsigned long long>(s.nameReadable),static_cast<unsigned long long>(s.materialMatches[0]),static_cast<unsigned long long>(s.materialMatches[1]),static_cast<unsigned long long>(s.materialMatches[2]),s.overflow,static_cast<unsigned long long>(s.unboundDraws));
    for(unsigned i=0;i<s.count;++i){if(i)std::fputc(',',out);const auto& o=s.objects[i];
        std::fprintf(out,"{\"entryVtable\":%u,\"ownerVtable\":%u,\"entry\":%u,\"geometry\":%u,\"source\":%u,\"kind\":%u,\"bindTick\":%lu,\"drawTick\":%lu,\"cpuTick\":%lu,\"binds\":%llu,\"draws\":%llu,\"cpuCalls\":%llu,\"world\":",
            unsigned(o.entryVtable),unsigned(o.ownerVtable),unsigned(o.entry),unsigned(o.geometry),unsigned(o.source),unsigned(o.kind),o.bindTick,o.drawTick,o.cpuTick,static_cast<unsigned long long>(o.binds),static_cast<unsigned long long>(o.draws),static_cast<unsigned long long>(o.cpuCalls));
        Floats(out,&o.world.x,3);std::fputs(",\"eye\":",out);Floats(out,&o.eye.x,3);
        std::fprintf(out,",\"scale\":%.8g,\"distance\":%.7g,\"selected\":%u,\"prepared\":%u,\"children\":%u,\"childMask\":%u,\"allowedChildMask\":%u,\"entryFlags\":%u,\"excludeFlags\":%u,\"primitives\":%u,\"childReadComplete\":%s,\"tracked\":%s}",
            o.scale,o.distance,o.selected,o.prepared,o.children,o.childMask,o.allowedChildMask,o.entryFlags,o.excludeFlags,unsigned(o.nativeResult),o.childReadComplete?"true":"false",o.tracked?"true":"false");}
    std::fputs("],\"raster\":[",out);
    for(unsigned i=0;i<6;++i){if(i)std::fputc(',',out);const auto& r=s.raster[i];
        std::fprintf(out,"{\"tick\":%lu,\"entry\":%u,\"eye\":%u,\"pair\":%llu,\"vsHash\":%llu,\"psHash\":%llu,\"z\":[%lu,%lu,%lu],\"cull\":%lu,\"alpha\":[%lu,%lu,%lu,%lu],\"textures\":[",
            r.tick,unsigned(r.entry),r.eye,static_cast<unsigned long long>(r.pair),static_cast<unsigned long long>(r.vsHash),static_cast<unsigned long long>(r.psHash),r.zEnable,r.zWrite,r.zFunc,r.cull,r.alphaTest,r.alphaRef,r.alphaFunc,r.alphaBlend);
        for(unsigned slot=0;slot<8;++slot){if(slot)std::fputc(',',out);const auto& t=r.textures[slot];std::fprintf(out,"[%u,%u,%u,%u,%u,%u,%u,%u,",t.width,t.height,t.levels,t.lod,t.min,t.mag,t.mip,t.maxMip);if(std::isfinite(t.bias))std::fprintf(out,"%.7g,%u,%u]",t.bias,t.usage,t.format);else std::fprintf(out,"null,%u,%u]",t.usage,t.format);}
        std::fputs("],\"material\":\"",out);for(unsigned n=0;n<sizeof(r.material)&&r.material[n];++n){if(r.material[n]=='\\'||r.material[n]=='\"')std::fputc('\\',out);if(static_cast<unsigned char>(r.material[n])>=32)std::fputc(r.material[n],out);}
        std::fprintf(out,"\",\"target\":[%u,%u,%u],\"vsValid\":%s,\"psValid\":%s,\"nativeStateValid\":%s,\"world\":",r.targetWidth,r.targetHeight,r.targetFormat,r.vsValid?"true":"false",r.psValid?"true":"false",r.nativeStateValid?"true":"false");
        Floats(out,r.world,12);std::fputs(",\"view\":",out);Floats(out,r.view,12);std::fputs(",\"worldView\":",out);Floats(out,r.worldView,12);std::fputs(",\"projection\":",out);Floats(out,r.projection,16);
        std::fputs(",\"vs\":",out);Floats(out,r.vs,64);std::fputs(",\"ps\":",out);Floats(out,r.ps,64);std::fputc('}',out);}
    std::fputs("]},",out);
}
}
