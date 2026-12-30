// Production readback lifecycle on a private HAL target; no game/headset.
#include "../src/d3d9_capture.cpp"
#include <cstdlib>
#include <cstdio>
namespace {
unsigned checks=0,cpuCalls=0,expectedWidth=64,expectedHeight=64;int gpuResult=-1;
using CreateTarget=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,UINT,D3DFORMAT,D3DMULTISAMPLE_TYPE,
                                                DWORD,BOOL,IDirect3DSurface9**,HANDLE*);
CreateTarget originalCreateTarget=nullptr;
HRESULT lockableCreationResult=E_OUTOFMEMORY;
unsigned lockableCreations=0;
void Check(bool okay,const char* why){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
HRESULT STDMETHODCALLTYPE FaultLockableTarget(IDirect3DDevice9* device,UINT width,UINT height,D3DFORMAT format,
                                              D3DMULTISAMPLE_TYPE samples,DWORD quality,BOOL lockable,
                                              IDirect3DSurface9** surface,HANDLE* shared) {
    if(!lockable)return originalCreateTarget(device,width,height,format,samples,quality,lockable,surface,shared);
    ++lockableCreations;
    *surface=nullptr;
    return lockableCreationResult;
}
bool OnCPU(const std::uint8_t* data,bool opaque,unsigned w,unsigned h,unsigned stride,std::uint64_t,unsigned,void*){
    ++cpuCalls;
    Check(w==expectedWidth&&h==expectedHeight&&stride>=w*4&&opaque,"CPU image dimensions, stride and alpha contract");
    Check(data!=nullptr,"mapped CPU pixels");
    const auto lastPixel=data+std::size_t(stride)*(h-1)+std::size_t(w-1)*4;
    for(const auto* pixel:{data,lastPixel})
        Check(pixel[0]==0x56&&pixel[1]==0x34&&pixel[2]==0x12,"native CPU image colour survives readback");
    return true;
}
int OnGPU(IDirect3DDevice9*,IDirect3DSurface9*,unsigned,unsigned,std::uint64_t,unsigned,void*){return gpuResult;}
IDirect3DSurface9* MultisampledTarget(IDirect3DDevice9* device,UINT width,UINT height) {
    IDirect3DSurface9* target=nullptr;
    Check(SUCCEEDED(device->CreateRenderTarget(width,height,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_4_SAMPLES,
          0,FALSE,&target,nullptr))&&target,"create private 4x MSAA render target");
    IDirect3DSurface9* previous=nullptr;
    Check(SUCCEEDED(device->GetRenderTarget(0,&previous))&&previous,"retain native render target");
    Check(SUCCEEDED(device->SetRenderTarget(0,target)),"bind private MSAA target");
    Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xff123456,1,0)),"draw known MSAA image");
    Check(SUCCEEDED(device->SetRenderTarget(0,previous)),"restore native render target");
    Release(previous);
    return target;
}
void CheckSameSize(IDirect3DDevice9* device,IDirect3DSurface9* target,bool multisampled) {
    const auto previous=cpuCalls;
    Check(SUCCEEDED(Capture(device,target))&&cpuCalls==previous+1,"same-size capture");
    const bool direct=lockableResolveSurface!=nullptr;
    Check(direct?(!systemSurface&&!resolveSurface):lockableResolveDisabled&&systemSurface&&(!multisampled||resolveSurface),
          "lockable resolve avoids system readback or remembers compatibility fallback");
    auto* cached=direct?lockableResolveSurface:systemSurface;
    Check(SUCCEEDED(Capture(device,target))&&cpuCalls==previous+2&&cached==(direct?lockableResolveSurface:systemSurface),
          "same source reuses its mapped surface");
    std::printf("Same-size %s readback: %s.\n",multisampled?"4x MSAA":"1x",direct?"lockable target":"standard fallback");
    gpuResult=1;
    Check(Capture(device,target)==S_OK&&!resourceDevice&&!lockableResolveSurface&&!systemSurface&&!resolveSurface&&
          cpuCalls==previous+2,"GPU handoff retires the complete readback cache");
    gpuResult=-1;

    if(direct) {
        lockableCreations=0;
        lockableCreationResult=E_OUTOFMEMORY;
        constexpr unsigned createTargetSlot=28;
        void* method=(*reinterpret_cast<void***>(device))[createTargetSlot];
        Check(MH_Initialize()==MH_OK,"initialize private D3D9 fault injection");
        Check(MH_CreateHook(method,reinterpret_cast<void*>(&FaultLockableTarget),
              reinterpret_cast<void**>(&originalCreateTarget))==MH_OK&&MH_EnableHook(method)==MH_OK,
              "inject failure only for lockable target creation");
        Check(Capture(device,target)==E_OUTOFMEMORY&&!systemSurface&&!lockableResolveDisabled&&
              lockableCreations==1&&cpuCalls==previous+2,"lockable OOM propagates without another allocation");
        lockableCreationResult=D3DERR_NOTAVAILABLE;
        Check(SUCCEEDED(Capture(device,target))&&systemSurface&&(!multisampled||resolveSurface)&&lockableResolveDisabled&&
              !lockableResolveSurface&&lockableCreations==2&&cpuCalls==previous+3,
              "lockable compatibility failure falls back to readback in the same capture");
        Check(SUCCEEDED(Capture(device,target))&&lockableCreations==2&&cpuCalls==previous+4,
              "successive frames skip a known unsupported resolve");
        Check(MH_RemoveHook(method)==MH_OK&&MH_Uninitialize()==MH_OK,"remove private D3D9 fault injection");
    }
    AfterPresent(D3DERR_DEVICELOST);
    Check(!resourceDevice&&!resolveSurface&&!lockableResolveSurface&&!systemSurface&&!lockableResolveDisabled,
          "device loss releases same-size surfaces and allows a fresh capability check");
}
void CheckMSAA(IDirect3D9* d3d,IDirect3DDevice9* device) {
    if(FAILED(d3d->CheckDeviceMultiSampleType(0,D3DDEVTYPE_HAL,D3DFMT_A8R8G8B8,TRUE,
                                             D3DMULTISAMPLE_4_SAMPLES,nullptr))) {
        std::puts("4x MSAA unsupported by fixture HAL.");
        return;
    }
    IDirect3DSurface9* target=MultisampledTarget(device,64,64);
    CheckSameSize(device,target,true);
    Release(target);

    D3DCAPS9 caps{};
    Check(SUCCEEDED(device->GetDeviceCaps(&caps)),"query fixture device extent limit");
    constexpr UINT wide=4096;
    if(caps.MaxTextureWidth<wide) {
        std::puts("Oversized MSAA test exceeds fixture HAL dimensions.");
        return;
    }
    target=MultisampledTarget(device,wide,64);
    const auto extent=FrameCopy::Fit(wide,64,kMaxWidth,kMaxHeight);
    expectedWidth=extent.width;expectedHeight=extent.height;
    const auto beforeScaled=cpuCalls;
    Check(SUCCEEDED(Capture(device,target))&&cpuCalls==beforeScaled+1&&
          multisampleResolveSurface&&resolveSurface&&systemSurface&&!lockableResolveSurface,
          "oversized MSAA resolves at native dimensions then scales to CPU transport");
    D3DSURFACE_DESC native{},fitted{};
    Check(SUCCEEDED(multisampleResolveSurface->GetDesc(&native))&&native.Width==wide&&native.Height==64&&
          native.MultiSampleType==D3DMULTISAMPLE_NONE,"native resolve retains extent without multisampling");
    Check(SUCCEEDED(resolveSurface->GetDesc(&fitted))&&fitted.Width==extent.width&&fitted.Height==extent.height&&
          fitted.MultiSampleType==D3DMULTISAMPLE_NONE,"scaled resolve fits transport dimensions");
    AfterPresent(D3DERR_DEVICELOST);
    Check(!resourceDevice&&!multisampleResolveSurface&&!resolveSurface&&!lockableResolveSurface&&!systemSurface,
          "device loss releases every capture surface");
    Release(target);
}
void CheckSharedOpaquePublish(){
    constexpr unsigned width=3840,height=2160,row=width*4,stride=row+4;
    const std::size_t bytes=std::size_t(row)*height;
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,static_cast<DWORD>(bytes),nullptr);
    Check(mapping!=nullptr,"allocate 4K shared CPU transport");
    auto* writer=static_cast<std::uint8_t*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,bytes));
    const auto* reader=static_cast<const std::uint8_t*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,bytes));
    Check(writer&&reader&&!(reinterpret_cast<std::uintptr_t>(writer)%64),"publish into an aligned mapping with a separate reader");
    std::vector<std::uint8_t> source(std::size_t(stride)*height+1);
    auto* unaligned=source.data()+1;
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<row;++x)
        unaligned[std::size_t(y)*stride+x]=static_cast<std::uint8_t>(x^y);
    Check(FrameCopy::BGRA(writer,unaligned,width,height,stride,true),"publish opaque 4K from an unaligned, padded source");
    bool correct=true;
    for(unsigned y=0;y<height&&correct;++y)for(unsigned x=0;x<row;++x){
        const auto value=(x%4==3)?0xff:static_cast<std::uint8_t>(x^y);
        if(reader[std::size_t(y)*row+x]!=value){correct=false;break;}
    }
    Check(correct,"all shared RGB bytes intact and every alpha byte opaque");
    UnmapViewOfFile(reader);UnmapViewOfFile(writer);CloseHandle(mapping);
}
}
int main(){
    HWND window=CreateWindowW(L"STATIC",L"KL2 private readback lifecycle",WS_POPUP,0,0,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(window!=nullptr,"private hidden window");IDirect3D9* d3d=Direct3DCreate9(D3D_SDK_VERSION);Check(d3d!=nullptr,"native D3D9 factory");
    D3DPRESENT_PARAMETERS p{};p.Windowed=TRUE;p.SwapEffect=D3DSWAPEFFECT_DISCARD;p.hDeviceWindow=window;p.BackBufferWidth=p.BackBufferHeight=64;p.BackBufferFormat=D3DFMT_A8R8G8B8;
    IDirect3DDevice9* device=nullptr;Check(SUCCEEDED(d3d->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,&p,&device)),"actual private HAL device");
    IDirect3DSurface9* target=nullptr;Check(SUCCEEDED(device->CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr)),"private target");
    Check(SUCCEEDED(device->ColorFill(target,nullptr,0xFF123456)),"native source pixels");callback=&OnCPU;gpuCallback=&OnGPU;
    Check(SUCCEEDED(Capture(device,target))&&systemSurface&&cpuCalls==1,"CPU fallback creates real readback cache");
    gpuResult=1;Check(Capture(device,target)==S_OK&&!systemSurface&&!resolveSurface&&pixels.capacity()==0&&cpuCalls==1,"GPU handoff frees CPU surfaces/scratch");
    gpuResult=0;Check(Capture(device,target)==S_FALSE&&!systemSurface&&cpuCalls==1,"busy GPU does not recreate CPU cache");
    gpuResult=-1;Check(SUCCEEDED(Capture(device,target))&&systemSurface&&cpuCalls==2,"CPU fallback recreates readback with intact pixels");
    ReleaseCaptureResources();
    nativeD3D9=IsSystemD3D9(GetModuleHandleW(L"d3d9.dll"));
    Check(nativeD3D9.load(),"qualify the system Direct3D9 provider");
    CheckSameSize(device,target,false);
    Release(target);
    CheckMSAA(d3d,device);
    CheckSharedOpaquePublish();
    ReleaseResources();device->Release();d3d->Release();DestroyWindow(window);
    std::printf("KL2 actual HAL CPU/GPU readback lifetime: %u checks PASS.\n",checks);
}
