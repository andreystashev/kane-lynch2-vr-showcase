#pragma once
#include "release_policy.hpp"
#include "native_camera_kl2.hpp"
#include <d3d9.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <array>
#include <initializer_list>

// Opt-in one-shot actual-draw evidence. No constants, shaders or render state
// are changed. Bound shader bytecode and constants are read synchronously
// before the original draw. Native ownership comes from render-thread TLS.
namespace NativeRenderProbeKL2 {
inline std::atomic<bool> enabled{false};
inline std::wstring folder;
inline std::atomic<unsigned> count{0};
inline std::atomic<unsigned> attempts{0};
constexpr unsigned DrawCapacity=12,DrawMaximumAttempts=1024;
// Call before expensive native-device qualification. Each probe has its own
// one-shot allowance: exhausting owned VS evidence must not disable PS/blits.
inline bool WantDraw() noexcept {
    return enabled.load(std::memory_order_relaxed)&&count.load(std::memory_order_relaxed)<DrawCapacity&&
        attempts.load(std::memory_order_relaxed)<DrawMaximumAttempts;
}
inline std::atomic_flag busy=ATOMIC_FLAG_INIT;
inline std::uint64_t seen[DrawCapacity]{}; // render-thread owned, bounded diagnostic
inline unsigned unique=0;
// Fullscreen passes do not have owned geometry/VS provenance. Keep their
// actual PS evidence in the same opt-in probe, with its own fixed allowance.
// Render hooks capture bounded memory only; the worker publishes files.
constexpr unsigned PixelCapacity=64,PixelMaximumBytes=4096;
inline std::atomic<bool> windowPixels{false};
struct PixelSample {
    DWORD tick=0,thread=0,viewport[2]{},target[2]{};
    unsigned kind=0,bytes=0;std::uint64_t fingerprint=0;
    bool constantsValid=false;float constants[8*4]{};
    unsigned char code[PixelMaximumBytes]{};
};
inline SRWLOCK pixelLock=SRWLOCK_INIT;
inline std::array<PixelSample,PixelCapacity> pixelSamples{};
inline unsigned pixelCount=0,pixelExported=0;
inline std::atomic<bool> pixelsFull{false};
inline bool WantPixel() noexcept {return enabled.load(std::memory_order_relaxed)&&!pixelsFull.load(std::memory_order_relaxed);}
inline bool HavePixel(std::uint64_t fingerprint,unsigned bytes){
    AcquireSRWLockShared(&pixelLock);bool found=false;
    for(unsigned i=0;i<pixelCount;++i)if(pixelSamples[i].fingerprint==fingerprint&&pixelSamples[i].bytes==bytes){found=true;break;}
    ReleaseSRWLockShared(&pixelLock);return found;
}
constexpr unsigned BlitCapacity=12;
struct BlitSample {
    DWORD tick=0,thread=0,sourceWidth=0,sourceHeight=0,destinationWidth=0,destinationHeight=0;
    unsigned caller=0,filter=0;HRESULT result=S_OK;
    bool sourceSpecified=false,destinationSpecified=false,sourceReadable=false,destinationReadable=false;
    RECT source{},destination{};
};
inline SRWLOCK blitLock=SRWLOCK_INIT;
inline std::array<BlitSample,BlitCapacity> blitSamples{};
inline unsigned blitCount=0,blitExported=0;
inline std::atomic<bool> blitsFull{false};
inline bool WantBlit() noexcept {return enabled.load(std::memory_order_relaxed)&&!blitsFull.load(std::memory_order_relaxed);}
inline void CaptureBlit(IDirect3DSurface9* source,const RECT* sourceRect,IDirect3DSurface9* destination,
                        const RECT* destinationRect,D3DTEXTUREFILTERTYPE filter,HRESULT result,unsigned caller){
    if(!WantBlit()||!source||!destination)return;
    AcquireSRWLockExclusive(&blitLock);
    if(blitCount>=BlitCapacity){blitsFull.store(true,std::memory_order_relaxed);ReleaseSRWLockExclusive(&blitLock);return;}
    BlitSample sample;sample.caller=caller;sample.filter=unsigned(filter);sample.result=result;
    D3DSURFACE_DESC desc{};if(SUCCEEDED(source->GetDesc(&desc))){sample.sourceWidth=desc.Width;sample.sourceHeight=desc.Height;}
    if(SUCCEEDED(destination->GetDesc(&desc))){sample.destinationWidth=desc.Width;sample.destinationHeight=desc.Height;}
    sample.sourceSpecified=sourceRect!=nullptr;sample.destinationSpecified=destinationRect!=nullptr;
    SIZE_T got=0;
    sample.sourceReadable=!sourceRect||(ReadProcessMemory(GetCurrentProcess(),sourceRect,&sample.source,sizeof(RECT),&got)&&got==sizeof(RECT));
    sample.destinationReadable=!destinationRect||(ReadProcessMemory(GetCurrentProcess(),destinationRect,&sample.destination,sizeof(RECT),&got)&&got==sizeof(RECT));
    for(unsigned n=0;n<blitCount;++n){const auto& old=blitSamples[n];
        if(old.caller==sample.caller&&old.filter==sample.filter&&old.result==sample.result&&
           old.sourceWidth==sample.sourceWidth&&old.sourceHeight==sample.sourceHeight&&
           old.destinationWidth==sample.destinationWidth&&old.destinationHeight==sample.destinationHeight&&
           old.sourceSpecified==sample.sourceSpecified&&old.destinationSpecified==sample.destinationSpecified&&
           old.sourceReadable==sample.sourceReadable&&old.destinationReadable==sample.destinationReadable&&
           !std::memcmp(&old.source,&sample.source,sizeof(RECT))&&!std::memcmp(&old.destination,&sample.destination,sizeof(RECT))){
            ReleaseSRWLockExclusive(&blitLock);return;}}
    sample.tick=GetTickCount();sample.thread=GetCurrentThreadId();blitSamples[blitCount++]=sample;
    if(blitCount==BlitCapacity)blitsFull.store(true,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&blitLock);
}
inline bool PixelFamily(const unsigned char* code,unsigned bytes){
    for(const char* name:{"texCensor","texSmear","smearBuffer","texOldFrameBuffer"}){
        const auto length=std::strlen(name);
        for(unsigned at=0;at+length<=bytes;++at)if(!std::memcmp(code+at,name,length))return true;
    }
    return false;
}
inline void CapturePixel(IDirect3DDevice9* device,const void* code,unsigned bytes,unsigned qualifiedCaller=0){
    if(!WantPixel()||!device||!code||bytes<8||bytes>PixelMaximumBytes||bytes%4)return;
    const auto* raw=static_cast<const unsigned char*>(code);
    // Caller0 is a classified-cache miss on the verified native device.
    // Restrict it to a postprocess CTAB family; known fullscreen callers can
    // also preserve a stripped or unexpected shader for diagnosis.
    if(!qualifiedCaller&&!windowPixels.load(std::memory_order_relaxed)&&!PixelFamily(raw,bytes))return;
    std::uint64_t fingerprint=14695981039346656037ULL;
    for(unsigned n=0;n<bytes;++n){fingerprint^=raw[n];fingerprint*=1099511628211ULL;}
    AcquireSRWLockExclusive(&pixelLock);
    if(pixelCount>=PixelCapacity){pixelsFull.store(true,std::memory_order_relaxed);ReleaseSRWLockExclusive(&pixelLock);return;}
    for(unsigned n=0;n<pixelCount;++n)if(pixelSamples[n].kind==qualifiedCaller&&pixelSamples[n].fingerprint==fingerprint&&pixelSamples[n].bytes==bytes&&
        !std::memcmp(pixelSamples[n].code,raw,bytes)){ReleaseSRWLockExclusive(&pixelLock);return;}
    auto& sample=pixelSamples[pixelCount++];sample.tick=GetTickCount();sample.thread=GetCurrentThreadId();
    sample.kind=qualifiedCaller;sample.bytes=bytes;sample.fingerprint=fingerprint;std::memcpy(sample.code,raw,bytes);
    sample.constantsValid=SUCCEEDED(device->GetPixelShaderConstantF(0,sample.constants,8));
    D3DVIEWPORT9 viewport{};if(SUCCEEDED(device->GetViewport(&viewport))){sample.viewport[0]=viewport.Width;sample.viewport[1]=viewport.Height;}
    IDirect3DSurface9* target=nullptr;if(SUCCEEDED(device->GetRenderTarget(0,&target))&&target){
        D3DSURFACE_DESC desc{};if(SUCCEEDED(target->GetDesc(&desc))){sample.target[0]=desc.Width;sample.target[1]=desc.Height;}}
    if(target)target->Release();if(pixelCount==PixelCapacity)pixelsFull.store(true,std::memory_order_relaxed);ReleaseSRWLockExclusive(&pixelLock);
}
inline void Initialize(const void* address) {
    HMODULE module=nullptr;wchar_t path[MAX_PATH]{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(address),&module))return;
    const DWORD length=GetModuleFileNameW(module,path,MAX_PATH);
    if(!length||length>=MAX_PATH)return;
    folder=path;const auto slash=folder.find_last_of(L"\\/");if(slash==std::wstring::npos)return;
    folder.resize(slash+1);
    enabled=!Kl2ReleasePolicy::Read(folder+L"vr.ini").quiet&&GetPrivateProfileIntW(L"VR",L"RenderProbe",0,(folder+L"vr.ini").c_str())==1;
    windowPixels=enabled.load()&&(GetPrivateProfileIntW(L"Diagnostics",L"WindowRefractionTrace",0,(folder+L"vr.ini").c_str())==1||
        GetPrivateProfileIntW(L"Diagnostics",L"WindowShaderProbe",0,(folder+L"vr.ini").c_str())==1);
}
inline void Array(FILE* file,const char* name,const float* values,unsigned size) {
    std::fprintf(file,"\"%s\":[",name);
    for(unsigned n=0;n<size;++n) {
        if(n)std::fputc(',',file);
        if(std::isfinite(values[n]))std::fprintf(file,"%.9g",values[n]);else std::fputs("null",file);
    }
    std::fputc(']',file);
}
inline void ExportBlits(){
    if(!enabled.load(std::memory_order_relaxed)||folder.empty())return;
    std::array<BlitSample,BlitCapacity> samples;unsigned count=0;
    AcquireSRWLockShared(&blitLock);count=blitCount;
    if(count==blitExported){ReleaseSRWLockShared(&blitLock);return;}samples=blitSamples;ReleaseSRWLockShared(&blitLock);
    const auto path=folder+L"KaneLynch2VR-render-probe-blits.json",temporary=path+L".tmp";
    FILE* file=_wfopen(temporary.c_str(),L"wb");if(!file)return;
    std::fprintf(file,"{\"readOnly\":true,\"pid\":%lu,\"capacity\":%u,\"samples\":[",GetCurrentProcessId(),BlitCapacity);
    for(unsigned n=0;n<count;++n){const auto& s=samples[n];if(n)std::fputc(',',file);
        std::fprintf(file,"{\"tick\":%lu,\"thread\":%lu,\"callerRva\":%u,\"sourceSize\":[%lu,%lu],\"destinationSize\":[%lu,%lu],"
            "\"sourceRectSpecified\":%s,\"destinationRectSpecified\":%s,\"sourceRectReadable\":%s,\"destinationRectReadable\":%s,"
            "\"sourceRect\":[%ld,%ld,%ld,%ld],\"destinationRect\":[%ld,%ld,%ld,%ld],\"filter\":%u,\"hresult\":%ld}",
            s.tick,s.thread,s.caller,s.sourceWidth,s.sourceHeight,s.destinationWidth,s.destinationHeight,
            s.sourceSpecified?"true":"false",s.destinationSpecified?"true":"false",s.sourceReadable?"true":"false",s.destinationReadable?"true":"false",
            s.source.left,s.source.top,s.source.right,s.source.bottom,s.destination.left,s.destination.top,s.destination.right,s.destination.bottom,
            s.filter,static_cast<long>(s.result));}
    std::fputs("]}\n",file);const bool okay=std::ferror(file)==0;const bool closed=std::fclose(file)==0;
    if(okay&&closed&&MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))blitExported=count;
}
inline void ExportPixels(){
    if(!enabled.load(std::memory_order_relaxed)||folder.empty())return;
    ExportBlits();
    for(;;){
        PixelSample sample;
        AcquireSRWLockShared(&pixelLock);
        if(pixelExported>=pixelCount){ReleaseSRWLockShared(&pixelLock);return;}
        sample=pixelSamples[pixelExported];ReleaseSRWLockShared(&pixelLock);
        const auto stem=folder+L"KaneLynch2VR-render-probe-ps-"+std::to_wstring(pixelExported);
        FILE* binary=_wfopen((stem+L".bin").c_str(),L"wb");if(!binary)return;
        const bool binaryWritten=std::fwrite(sample.code,1,sample.bytes,binary)==sample.bytes;
        const bool binaryClosed=std::fclose(binary)==0;if(!binaryWritten||!binaryClosed)return;
        FILE* file=_wfopen((stem+L".json").c_str(),L"wb");if(!file)return;
        std::fprintf(file,"{\"readOnly\":true,\"pid\":%lu,\"thread\":%lu,\"tick\":%lu,\"qualifiedCaller\":%u,"
            "\"psBytes\":%u,\"psFingerprint\":%llu,\"viewport\":[%lu,%lu],\"target\":[%lu,%lu],\"constantsValid\":%s,",
            GetCurrentProcessId(),sample.thread,sample.tick,sample.kind,sample.bytes,static_cast<unsigned long long>(sample.fingerprint),
            sample.viewport[0],sample.viewport[1],sample.target[0],sample.target[1],sample.constantsValid?"true":"false");
        Array(file,"psConstants",sample.constants,8*4);std::fputs("}\n",file);
        const bool complete=std::ferror(file)==0;const bool closed=std::fclose(file)==0;if(!complete||!closed)return;
        ++pixelExported;
    }
}
inline void CaptureImpl(IDirect3DDevice9* device,unsigned kind) {
    if(!enabled.load(std::memory_order_relaxed)||count.load(std::memory_order_relaxed)>=DrawCapacity)return;
    NativeCameraKL2::DrawProbe native;
    if(!NativeCameraKL2::ReadDrawProbe(native))return;
    IDirect3DVertexShader9* vs=nullptr;
    if(FAILED(device->GetVertexShader(&vs))||!vs)return;
    struct Release {IDirect3DVertexShader9* p;~Release(){p->Release();}} release{vs};
    UINT size=0;if(FAILED(vs->GetFunction(nullptr,&size))||size<8||size>65536)return;
    std::vector<unsigned char> code(size);
    if(FAILED(vs->GetFunction(code.data(),&size))||size!=code.size())return;
    std::uint64_t fingerprint=14695981039346656037ULL;
    for(auto byte:code){fingerprint^=byte;fingerprint*=1099511628211ULL;}
    for(unsigned n=0;n<unique;++n)if(seen[n]==fingerprint)return;
    if(unique>=DrawCapacity)return;
    float constants[256*4]{};
    if(FAILED(device->GetVertexShaderConstantF(0,constants,256)))return;
    const unsigned index=count.fetch_add(1);if(index>=DrawCapacity)return;
    seen[unique++]=fingerprint;
    const auto stem=folder+L"KaneLynch2VR-render-probe-"+std::to_wstring(index);
    FILE* binary=_wfopen((stem+L"-vs.bin").c_str(),L"wb");
    if(!binary)return;
    const bool written=std::fwrite(code.data(),1,code.size(),binary)==code.size();std::fclose(binary);
    if(!written)return;
    FILE* file=_wfopen((stem+L".json").c_str(),L"wb");if(!file)return;
    std::fprintf(file,"{\"readOnly\":true,\"pid\":%lu,\"thread\":%lu,\"tick\":%lu,\"drawKind\":%u,"
        "\"eye\":%u,\"pairId\":%llu,\"state\":%lu,\"special\":%u,\"vsBytes\":%u,\"vsFingerprint\":%llu,",
        GetCurrentProcessId(),GetCurrentThreadId(),GetTickCount(),kind,native.frame.eye,
        static_cast<unsigned long long>(native.frame.pairId),static_cast<unsigned long>(native.state),
        native.special,size,static_cast<unsigned long long>(fingerprint));
    Array(file,"world",reinterpret_cast<const float*>(&native.world),12);std::fputc(',',file);
    Array(file,"view",reinterpret_cast<const float*>(&native.view),12);std::fputc(',',file);
    Array(file,"worldView",reinterpret_cast<const float*>(&native.worldView),12);std::fputc(',',file);
    Array(file,"projection",native.projection,16);std::fputc(',',file);
    Array(file,"expectedProjection",native.expectedProjection,16);std::fputc(',',file);
    Array(file,"fov",native.frame.fov,4);std::fputc(',',file);
    Array(file,"rawHeadOrientation",native.frame.rawHeadOrientation,4);std::fputc(',',file);
    Array(file,"vsConstants",constants,256*4);std::fputs("}\n",file);std::fclose(file);
}
inline void Capture(IDirect3DDevice9* device,unsigned kind) noexcept {
    if(!WantDraw()||busy.test_and_set(std::memory_order_acquire))return;
    struct Leave {~Leave(){busy.clear(std::memory_order_release);}} leave;
    // Another render thread may have spent the last allowance between the
    // first load and acquiring the serialization flag. Never exceed the cap.
    if(!WantDraw())return;
    // Missing native ownership (title/menus) must not exhaust the mission's
    // sample allowance. Recheck inside CaptureImpl before the D3D reads.
    NativeCameraKL2::DrawProbe native;if(!NativeCameraKL2::ReadDrawProbe(native))return;
    ++attempts;
    try {CaptureImpl(device,kind);}catch(...) { /* Diagnostic failure retains original draw. */ }
}
}
