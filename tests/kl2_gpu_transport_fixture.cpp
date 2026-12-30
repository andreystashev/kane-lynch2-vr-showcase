// Real cross-architecture transport test. No game, headset or input injection.
#include <windows.h>
#include <cstdio>
#include <vector>
#include <string>
#include <cstdlib>
#if defined(_WIN64)
#define wmain KL2ProductionHostMain
#include "../src/kane_lynch2_vr_host.cpp"
#undef wmain
#else
#include "../src/vr_bridge.cpp"
// The transport fixture has no player, magazine or gameplay controller.
bool NativeReloadKL2::IndependentEject(){return false;}
bool NativeReloadKL2::ManualEjectAvailable(std::uintptr_t,std::uintptr_t,std::uint32_t){return false;}
#endif

struct FixtureControl {
    LUID adapter;
    volatile LONG ready, request, ack, stop, failures, pause, paused,emptyGenerationCleared;
    unsigned width, height, mask, color, cpu, consumerChecks, direct, rightFirst,scenePair,pendingPanel,halfScene,monoKind;
    unsigned rightColor;
    std::uint64_t pairLeftId,panelExpectedId;
};
static unsigned checks=0;
static void (*beforeFailureExit)()=nullptr;
static void Check(bool value,const char* label) {
    ++checks;if(!value){std::fprintf(stderr,"FAIL: %s (Win32 %lu)\n",label,GetLastError());if(beforeFailureExit)beforeFailureExit();std::exit(1);}
}
template<class F> static bool Until(F f,DWORD milliseconds=10000) {
    const DWORD start=GetTickCount();do{if(f())return true;Sleep(1);}while(DWORD(GetTickCount()-start)<milliseconds);return false;
}
static void ControlName(wchar_t* name,DWORD pid){swprintf(name,100,L"Local\\KL2GPUFixture-%lu",pid);}

#if defined(_WIN64)
static ovrResult OVR_CDECL FakeIndex(ovrSession,ovrTextureSwapChain,int* index){*index=0;return ovrSuccess;}
static ovrResult OVR_CDECL FakeCommit(ovrSession,ovrTextureSwapChain){return ovrSuccess;}
static ovrResult OVR_CDECL FakeHandsInput(ovrSession,ovrControllerType,ovrInputState* input){
    *input={};input->ControllerType=ovrControllerType_Touch;return ovrSuccess;
}
static bool VerifyTexture(Renderer& r,ID3D11Texture2D* image,unsigned expected) {
    D3D11_TEXTURE2D_DESC desc{};image->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    GPUFrame::Object<ID3D11Texture2D> staging;
    if(FAILED(r.device->CreateTexture2D(&desc,nullptr,staging.Put())))return false;
    r.context->CopyResource(staging.p,image);D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(r.context->Map(staging.p,0,D3D11_MAP_READ,0,&mapped)))return false;
    bool ok=true;for(unsigned y=0;y<desc.Height;++y)for(unsigned x=0;x<desc.Width;++x)
        if(const auto pixel=reinterpret_cast<const unsigned*>(static_cast<const unsigned char*>(mapped.pData)+y*mapped.RowPitch)[x];pixel!=expected){
            if(ok)std::fprintf(stderr,"pixel %u,%u actual=%08x expected=%08x\n",x,y,pixel,expected);ok=false;}
    r.context->Unmap(staging.p,0);return ok;
}
int wmain(int argc,wchar_t** argv) {
    _wfreopen(L".cache-build\\gpu-consumer-058.log",L"w",stderr);setvbuf(stderr,nullptr,_IONBF,0);
    Check(argc==2,"consumer PID argument");const DWORD pid=wcstoul(argv[1],nullptr,10);wchar_t name[100];ControlName(name,pid);
    GPUFrame::Handle controlMap;controlMap.p=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    Check(controlMap.p!=nullptr,"consumer control mapping");
    auto* control=static_cast<FixtureControl*>(MapViewOfFile(controlMap.p,FILE_MAP_ALL_ACCESS,0,0,sizeof(FixtureControl)));
    Check(control!=nullptr,"consumer control view");
    VRIPC::MappingName(name,100,pid);GPUFrame::Handle frameMap;frameMap.p=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    Check(frameMap.p!=nullptr,"production frame mapping");
    auto* frames=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(frameMap.p,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
    Check(frames&&frames->version==VRIPC::kVersion,"production ABI");
    GPUFrame::Object<IDXGIFactory4> factory;GPUFrame::Object<IDXGIAdapter1> adapter;
    Check(SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4),reinterpret_cast<void**>(factory.Put()))),"DXGI factory");
    Check(SUCCEEDED(factory->EnumAdapterByLuid(control->adapter,__uuidof(IDXGIAdapter1),reinterpret_cast<void**>(adapter.Put()))),"same GPU LUID");
    Renderer renderer;D3D_FEATURE_LEVEL level;
    Check(SUCCEEDED(D3D11CreateDevice(adapter.p,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,&renderer.device,&level,&renderer.context)),"consumer D3D11 device");
    renderer.chainIndex=FakeIndex;renderer.commitChain=FakeCommit;
    {
        VRIPC::SharedFrames wire{};Source handSource;handSource.shared=&wire;
        handSource.pid=GetCurrentProcessId()+0x40000000u;
        HandsIPC::Producer incumbent;
        Check(incumbent.Open(handSource.pid),"hands test incumbent channel claimed");
        Renderer handRenderer;handRenderer.getInput=FakeHandsInput;
        ovrTrackingState tracking{};tracking.StatusFlags=ovrStatus_OrientationTracked|ovrStatus_PositionTracked;
        tracking.HeadPose.ThePose.Orientation.w=1;
        for(unsigned side=0;side<2;++side){tracking.HandPoses[side].ThePose.Orientation.w=1;tracking.HandStatusFlags[side]=tracking.StatusFlags;}
        ovrSessionStatus visible{};visible.HmdPresent=visible.HmdMounted=visible.IsVisible=ovrTrue;
        handSource.PublishHands(handRenderer,tracking,visible,1);
        Check(!handSource.hands.Ready(),"hands recovery never steals a still-live producer");
        incumbent.Close();handSource.handsRetryTick=GetTickCount()-1001;
        handSource.PublishHands(handRenderer,tracking,visible,2);
        HandsIPC::Consumer readHands;HandsIPC::Frame sample;
        Check(handSource.hands.Ready()&&readHands.Open(handSource.pid)&&readHands.Read(sample,GetTickCount())&&
              sample.mounted&&sample.hands[0].flags==3&&sample.hands[1].flags==3,"hands channel recovers after incumbent release without restarting head/session");
        handSource.hands.Close();handSource.handsRetryTick=GetTickCount()-1001;
        handSource.PublishHands(handRenderer,tracking,visible,3);
        Check(readHands.Read(sample,GetTickCount())&&sample.sensorTime==3,"existing hands consumer recovers after channel close/reclaim");
        handSource.shared=nullptr; // The fixture's stack wire is not an owned mapping.
    }
    GPUFrame::Consumer gpu;Check(gpu.Open(pid,renderer.device,renderer.context,true,control->direct!=0),"production GPU consumer");
    CapturedEye eyes[2];LONG last=0;InterlockedExchange(&control->ready,1);
    while(!control->stop) {
        InterlockedExchange(&frames->hostHeartbeatTick,GetTickCount());
        if(control->pause){
            for(auto& eye:eyes){eye.gpuImage.reset();eye.gpuLease.reset();}
            InterlockedExchange(&control->paused,1);Sleep(1);continue;
        }
        InterlockedExchange(&control->paused,0);gpu.Tick();
        GPUFrame::Header currentHeader{};
        if(GPUFrame::ReadHeader(*gpu.shared,currentHeader)&&!currentHeader.generation&&!gpu.generation&&!gpu.texture[0].p&&!gpu.ready.p)
            InterlockedExchange(&control->emptyGenerationCleared,1);
        const LONG request=InterlockedCompareExchange(&control->request,0,0);
        if(request!=last) {
            bool complete=true;
            if(control->halfScene==1){
                const auto previous=eyes[0].metadata;bool changed[2]{};
                ReadEyes(*frames,eyes,0,changed,&gpu);
                Check(!changed[0]&&!changed[1]&&!std::memcmp(&eyes[0].metadata,&previous,sizeof(previous)),
                      "UI->scene keeps prior display while only LEFT scene is announced");
                Check(!eyes[0].gpuLease&&!eyes[1].gpuLease,"complete-pair mode never pins an independent half-scene lease");
                const auto slot=frames->eyes[0].gpuSlot;
                Check(slot<GPUFrame::SlotCount&&GPUFrame::Atomic(gpu.shared->slots[slot].state)==GPUFrame::Ready&&
                      gpu.shared->slots[slot].metadata.frameId==control->pairLeftId,
                      "first completed LEFT scene remains Ready for the subsequent RIGHT instead of Reading");
                last=request;InterlockedExchange(&control->ack,request);Sleep(1);continue;
            }else if(control->halfScene==2){
                bool changed[2]{};ReadEyes(*frames,eyes,0,changed,&gpu);
                if(!changed[0]||!changed[1]){Sleep(1);continue;}
                Check(eyes[0].metadata.frameId==control->pairLeftId&&eyes[1].metadata.frameId==control->pairLeftId+1,
                      "first full scene pair is recovered immediately after the UI->scene partial publication");
            }else if(control->scenePair){
                bool changed[2]{};ReadEyes(*frames,eyes,0,changed,&gpu);
                if(!changed[0]||!changed[1]){Sleep(1);continue;}
                Check(eyes[0].metadata.frameId==control->pairLeftId&&eyes[1].metadata.frameId==control->pairLeftId+1,"ring consumer recovers exact matching pair");
                if(!control->rightColor)
                    Check(eyes[0].metadata.frameId!=frames->eyes[0].metadata.frameId,"complete pair survives an unmatched newer left eye");
            }else if(control->pendingPanel){
                bool changed[2]{};ReadEyes(*frames,eyes,0,changed,&gpu);
                if(!changed[0]||eyes[0].metadata.frameId!=control->panelExpectedId){Sleep(1);continue;}
                Check(eyes[0].metadata.frameId<frames->eyes[0].metadata.frameId,"completed UIA is read while newer published UIB fence is pending");
                Check(gpu.panelFramesRead&&gpu.olderPanelFramesRead,"completed older-panel recovery is visible in source counters");
                Check(!eyes[1].sequence&&!eyes[1].gpuLease&&!eyes[1].gpuImage,"recovered mono panel uses one source lease");
            }else if(control->mask==3){
                const auto* cpu=frames->eyes[1].transport==VRIPC::kCPU&&cpuPixelReader.Open(frames->gamePid,frames->eyes[1].transportEpoch)?cpuPixelReader.shared->pixels[1]:nullptr;
                if(control->rightFirst&&!ReadEye(frames->eyes[1],eyes[1],0,&gpu,1,nullptr,true,cpu)){Sleep(1);continue;}
                bool changed[2]{};ReadEyes(*frames,eyes,0,changed,&gpu);
                if(!eyes[0].sequence||eyes[0].metadata.frameId!=frames->eyes[0].metadata.frameId){Sleep(1);continue;}
                Check(!eyes[1].sequence&&!eyes[1].gpuLease&&!eyes[1].gpuImage,"duplicate mono releases right-first lease");
            }
            for(unsigned side=0;side<2;++side)if(control->mask&(1u<<side)) {
                if(!control->scenePair&&control->mask==3&&side==1)continue;
                const auto* cpu=frames->eyes[side].transport==VRIPC::kCPU&&cpuPixelReader.Open(frames->gamePid,frames->eyes[side].transportEpoch)?cpuPixelReader.shared->pixels[side]:nullptr;
                if(!control->scenePair&&control->mask!=3&&!ReadEye(frames->eyes[side],eyes[side],0,&gpu,side,nullptr,true,cpu)){complete=false;continue;}
                if(control->monoKind&&!control->scenePair&&control->mask==3&&!control->halfScene)
                    Check(eyes[side].metadata.poseValid==control->monoKind,"production mono transport preserves exact UI/scope kind instead of relabelling an older image");
                D3D11_TEXTURE2D_DESC desc{};desc.Width=control->width;desc.Height=control->height;
                desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;
                desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
                renderer.gpuTargets[side].clear();
                for(auto* t:renderer.textures[side])t->Release();renderer.textures[side].clear();
                ID3D11Texture2D* target=nullptr;
                Check(SUCCEEDED(renderer.device->CreateTexture2D(&desc,nullptr,&target)),"fake compositor destination");
                renderer.textures[side].push_back(target);renderer.chains[side]=reinterpret_cast<ovrTextureSwapChain>(1);
                renderer.width=control->width;renderer.height=control->height;
                const bool kind=control->cpu?!eyes[side].gpuImage:bool(eyes[side].gpuImage);
                if(control->width>VRIPC::kMaxWidth){
                    // An oversized GPU token is legal; relabelling it CPU
                    // must fail BEFORE touching the bounded CPU pixel arena.
                    auto& frame=frames->eyes[side];const auto transport=frame.transport;
                    InterlockedIncrement(&frame.sequence);frame.transport=VRIPC::kCPU;MemoryBarrier();InterlockedIncrement(&frame.sequence);
                    CapturedEye rejected;
                    Check(!ReadEye(frame,rejected,0,&gpu,side)&&rejected.pixels.empty(),"oversized CPU metadata rejected before pixel copy");
                    InterlockedIncrement(&frame.sequence);frame.transport=transport;MemoryBarrier();InterlockedIncrement(&frame.sequence);
                }
                const bool uploaded=kind&&renderer.Upload(side,eyes[side].pixels.data(),eyes[side].metadata.stride,eyes[side].gpuImage.get(),eyes[side].gpuLease);
                const unsigned expected=side&&control->rightColor?control->rightColor:control->color;
                if(!uploaded||!VerifyTexture(renderer,target,expected)){
                    std::fprintf(stderr,"request=%ld side=%u direct=%u uploaded=%u GPU=%u lease=%u size=%u expected=%08x reason=%s error=%s\n",
                        request,side,control->direct,unsigned(uploaded),unsigned(bool(eyes[side].gpuImage)),unsigned(bool(eyes[side].gpuLease)),control->width,expected,gpu.reason,renderer.errorText);
                    InterlockedIncrement(&control->failures);
                }
                if(request==1){
                    wchar_t folder[MAX_PATH],path[MAX_PATH];GetTempPathW(MAX_PATH,folder);Check(GetTempFileNameW(folder,L"K2G",0,path)!=0,"diagnostic fixture path");
                    Check(SaveEyeBMP(renderer,eyes[side],path),"production one-shot GPU capture");
                    FILE* image=_wfopen(path,L"rb");unsigned char bytes[58]{};Check(image&&fread(bytes,1,sizeof(bytes),image)==sizeof(bytes),"BMP header and first pixel");
                    if(image)fclose(image);unsigned color=0;std::memcpy(&color,bytes+54,4);
                    Check(bytes[0]=='B'&&bytes[1]=='M'&&color==control->color,"captured BGRA colour");DeleteFileW(path);
                }
            }
            // Requests select one eye; mono tests read the shared left slot once.
            if(complete){
                ReleaseUploadedSources(eyes);
                Check(!eyes[0].gpuLease&&!eyes[1].gpuLease,"last queued upload/capture releases direct source leases");
                last=request;InterlockedExchange(&control->ack,request);}
        }
        Sleep(1);
    }
    Check(gpu.copies>=6&&gpu.bytesAvoided>0,"GPU copies and avoided CPU bytes");
    Check(control->direct?(gpu.directReads>=6&&renderer.gpuDirectUploads>=6&&!renderer.gpuUploadFallbacks):
          (!gpu.directReads&&!renderer.gpuDirectUploads),"selected direct/baseline path actually executes");
    control->consumerChecks=checks;
    std::printf("x64 production ReadEye/Upload: %u checks, failures=%ld, copies=%llu, bytesAvoided=%llu\n",
        checks,control->failures,(unsigned long long)gpu.copies,(unsigned long long)gpu.bytesAvoided);
    const int result=control->failures?1:0;UnmapViewOfFile(frames);UnmapViewOfFile(control);return result;
}
#else
// The blocked queue is always released on scope exit. Check uses std::exit,
// so it invokes the same cleanup explicitly before leaving a failed test;
// otherwise even a failed wait/assert could strand an unsignalled GPU wait.
struct QueuedFenceBlock {
    GPUFrame::Object<ID3D12Fence> fence;
    static inline ID3D12Fence* pending=nullptr;
    static void ReleasePending(){if(pending)pending->Signal(1);}
    QueuedFenceBlock(ID3D12Device* device,ID3D12CommandQueue* queue){
        Check(!pending&&!beforeFailureExit,"only one fixture queue block may be armed");
        Check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,__uuidof(ID3D12Fence),reinterpret_cast<void**>(fence.Put()))),"pending panel gate fence");
        pending=fence.p;beforeFailureExit=ReleasePending;
        Check(SUCCEEDED(queue->Wait(fence.p,1)),"enqueue asynchronous pending-panel gate without CPU wait");
    }
    void Signal(){Check(SUCCEEDED(fence->Signal(1)),"release pending-panel GPU queue gate");}
    ~QueuedFenceBlock(){ReleasePending();pending=nullptr;beforeFailureExit=nullptr;}
};
int wmain(int argc,wchar_t** argv) {
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* p) __attribute__((stdcall))->LONG{
        HMODULE module=nullptr;wchar_t path[MAX_PATH]{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(p->ExceptionRecord->ExceptionAddress),&module);GetModuleFileNameW(module,path,MAX_PATH);
        std::fprintf(stderr,"Fixture exception %08lx at EIP=%08lx, address=%08llx, checks=%u, moduleRVA=%08lx\n",p->ExceptionRecord->ExceptionCode,p->ContextRecord->Eip,
            static_cast<unsigned long long>(p->ExceptionRecord->ExceptionInformation[1]),checks,p->ContextRecord->Eip-reinterpret_cast<DWORD>(module));
        std::fwprintf(stderr,L"Module: %ls\n",path);
        if(auto* gpu=VRBridge::gpu.load())std::fprintf(stderr,"GPU operation: %s\n",gpu->reason);
        std::fflush(stderr);return EXCEPTION_EXECUTE_HANDLER;});
    Check(argc==2||argc==3,"x64 consumer executable argument");
    Check(VRBridge::OpenMapping(),"production frame allocation");
    auto* frames=VRBridge::mapping.load();VRBridge::requested=true;
    frames->captureEnabled=frames->hostReady=1;frames->hostHeartbeatTick=GetTickCount();
    auto* producer=new GPUFrame::Producer;Check(producer->Open(GetCurrentProcessId()),"production GPU allocation");VRBridge::gpu=producer;
    HMODULE system=LoadLibraryExW(L"d3d9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    using Create9=IDirect3D9*(WINAPI*)(UINT,Args9On12*,UINT);
    auto create=reinterpret_cast<Create9>(GetProcAddress(system,"Direct3DCreate9On12"));Check(create!=nullptr,"system On12 entry point");
    Args9On12 args{};args.enable=TRUE;GPUFrame::Object<IDirect3D9> d3d;d3d.p=create(D3D_SDK_VERSION,&args,1);Check(d3d.p!=nullptr,"On12 factory");
    const bool msaa=argc==3&&std::wcscmp(argv[2],L"msaa")==0;
    HWND window=CreateWindowExW(0,L"STATIC",L"KL2 transport fixture",WS_POPUP,0,0,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(window!=nullptr,"hidden source window");D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_A8R8G8B8;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    if(msaa){
        pp.BackBufferWidth=128;pp.BackBufferHeight=96;pp.BackBufferFormat=D3DFMT_X8R8G8B8;
        for(auto samples:{D3DMULTISAMPLE_4_SAMPLES,D3DMULTISAMPLE_2_SAMPLES})
            if(SUCCEEDED(d3d->CheckDeviceMultiSampleType(0,D3DDEVTYPE_HAL,pp.BackBufferFormat,TRUE,samples,nullptr))){pp.MultiSampleType=samples;break;}
        if(pp.MultiSampleType==D3DMULTISAMPLE_NONE){std::puts("On12 MSAA skipped: adapter reports neither 4x nor 2x support.");return 0;}
    }
    GPUFrame::Object<IDirect3DDevice9> device;
    Check(SUCCEEDED(d3d->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,&pp,device.Put())),"On12 device");
    GPUFrame::Object<Device9On12> bridge;GPUFrame::Object<ID3D12Device> d12;
    Check(SUCCEEDED(device->QueryInterface(iid9on12,reinterpret_cast<void**>(bridge.Put()))),"real On12 interface");
    Check(SUCCEEDED(bridge->GetD3D12Device(__uuidof(ID3D12Device),reinterpret_cast<void**>(d12.Put()))),"real D3D12 source");
    wchar_t name[100];ControlName(name,GetCurrentProcessId());GPUFrame::Handle controlMap;
    controlMap.p=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(FixtureControl),name);
    auto* control=static_cast<FixtureControl*>(MapViewOfFile(controlMap.p,FILE_MAP_ALL_ACCESS,0,0,sizeof(FixtureControl)));
    Check(control!=nullptr,"fixture control allocation");*control={};control->adapter=d12->GetAdapterLuid();control->direct=argc==2||msaa;
    GPUFrame::Handle job;job.p=CreateJobObjectW(nullptr,nullptr);JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    Check(job.p&&SetInformationJobObject(job.p,JobObjectExtendedLimitInformation,&limit,sizeof(limit)),"fixture child lifetime");
    std::wstring command=L"\""+std::wstring(argv[1])+L"\" "+std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    Check(CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child),"x64 consumer process");
    GPUFrame::Handle process;process.p=child.hProcess;CloseHandle(child.hThread);
    Check(AssignProcessToJobObject(job.p,process.p),"consumer joins fixture lifetime");
    Check(Until([&]{return control->ready||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"consumer startup timeout");Check(control->ready,"consumer ready");
    GPUFrame::Object<IDirect3DSurface9> surface;
    auto makeSurface=[&](unsigned size,D3DFORMAT format,unsigned height=0){surface.Reset();Check(SUCCEEDED(device->CreateRenderTarget(size,height?height:size,format,D3DMULTISAMPLE_NONE,0,FALSE,surface.Put(),nullptr)),"source texture");};
    if(msaa)Check(SUCCEEDED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,surface.Put())),"On12 MSAA swapchain backbuffer");
    else makeSurface(64,D3DFMT_A8R8G8B8);
    std::uint64_t id=0;LONG request=0;
    auto send=[&](unsigned side,unsigned size,unsigned color,bool cpu=false,unsigned mask=0,unsigned height=0,unsigned monoKind=VRIPC::kUiFrame){
        control->width=size;control->height=height?height:size;control->mask=mask?mask:1u<<side;control->color=color;control->cpu=cpu;
        control->monoKind=monoKind;
        VRIPC::EyeMetadata metadata{};metadata.width=size;metadata.height=control->height;metadata.stride=size*4;metadata.tick=GetTickCount();
        metadata.frameId=++id;metadata.poseValid=monoKind;
        const auto filled=msaa?device->Clear(0,nullptr,D3DCLEAR_TARGET,color&0xffffffu,1.f,0):device->ColorFill(surface.p,nullptr,color&0xffffffu);
        Check(SUCCEEDED(filled),"source colour fill");
        if(cpu){std::vector<unsigned> pixels(size*control->height,color);
            for(unsigned eye=0;eye<2;++eye)if(control->mask&(1u<<eye))
                Check(VRBridge::Publish(eye,metadata,reinterpret_cast<const std::uint8_t*>(pixels.data())),"CPU fallback publish");}
        else {int result=0;Check(Until([&]{result=VRBridge::PublishGPU(device.p,surface.p,mask?mask:1u<<side,metadata,false);
                return result==1;}),"GPU publication recovers within bounded startup/Reset window");
            if(result<0)std::fprintf(stderr,"GPU reason: %s source=%ux%u checks=%u gen=%u consumer=%ld enabled=%ld age=%lu cpu=%ld\n",producer->reason,size,control->height,checks,producer->generation,
                GPUFrame::Atomic(producer->shared->consumerPid),GPUFrame::Atomic(producer->shared->consumerEnabled),
                GetTickCount()-DWORD(GPUFrame::Atomic(producer->shared->consumerTick)),GPUFrame::Atomic(producer->shared->cpuRequested));
            Check(result==1,"GPU publish without fallback");}
        MemoryBarrier();InterlockedExchange(&control->request,++request);
        Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"consumer read timeout");
        Check(control->ack==request&&!control->failures,"exact opaque BGRA through production compositor upload");
    };
    const auto checkQueue=[&]{
        constexpr auto expected=D3D12_COMMAND_LIST_TYPE_DIRECT;
        const auto& g=*producer->active;
        Check(g.queue->GetDesc().Type==expected,"On12 relay uses DIRECT queue");
        for(const auto& list:g.list)Check(list.p->GetType()==expected,"all eye command lists match On12 queue");
    };
    const auto pair4K=[&]{
        control->width=3840;control->height=2160;control->mask=3;control->scenePair=1;
        control->pairLeftId=(id+2)&~std::uint64_t{1};
        control->color=0xff245681;control->rightColor=0xff8c5e23;
        VRIPC::EyeMetadata pair{};pair.width=3840;pair.height=2160;pair.stride=3840*4;
        pair.poseValid=VRIPC::kSceneFrame;pair.headOrientation[3]=1;for(auto& f:pair.fov)f=1;
        pair.tick=GetTickCount();
        for(unsigned eye=0;eye<2;++eye){
            pair.frameId=control->pairLeftId+eye;
            const auto rgb=(eye?control->rightColor:control->color)&0xffffffu;
            Check(SUCCEEDED(device->ColorFill(surface.p,nullptr,rgb)),"4K eye fill");
            Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,1u<<eye,pair,true)==1;}),"publish distinct 4K scene eyes");
        }
        MemoryBarrier();InterlockedExchange(&control->request,++request);
        Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"4K pair timeout");
        Check(control->ack==request&&!control->failures,"matched 4K scene pair, all left and right pixels");
        id=pair.frameId;control->scenePair=0;control->rightColor=0;
        checkQueue();
    };
    if(msaa){
        for(unsigned eye=0;eye<2;++eye)send(eye,128,0xff234567u+eye,false,0,96);
        Check(!VRBridge::gpuMsaaResolve.p,"same-size On12 MSAA needs only the final normalization texture");
        for(unsigned i=0;i<4;++i)send(i&1,64,0xff345678u+i,false,0,48);
        Check(VRBridge::gpuMsaaResolve.p&&VRBridge::gpuMsaaDesc.Width==128&&VRBridge::gpuMsaaDesc.Height==96,
              "MSAA preserves a source-sized intermediate through GPU resize and format conversion");
        VRBridge::InvalidateGPU();
        Check(!VRBridge::gpuResolve&&!VRBridge::gpuMsaaResolve.p,"Reset releases both normalization surfaces");
        Check(SUCCEEDED(device->CreateRenderTarget(3840,2160,D3DFMT_X8R8G8B8,pp.MultiSampleType,0,FALSE,surface.Put(),nullptr)),
              "4K multisampled source");
        pair4K();
        VRBridge::InvalidateGPU();
        InterlockedExchange(&control->stop,1);
        Check(WaitForSingleObject(process.p,10000)==WAIT_OBJECT_0,"MSAA consumer shutdown");
        DWORD code=1;GetExitCodeProcess(process.p,&code);Check(code==0,"MSAA consumer success");
        std::printf("On12 %ux MSAA: x86 GPU %u checks, x64 opaque pixels %u checks PASS\n",unsigned(pp.MultiSampleType),checks,control->consumerChecks);
        UnmapViewOfFile(control);return 0;
    }
    for(unsigned i=0;i<4;++i)send(i&1,64,0xff123456u+i*0x10203u);
    Check(producer->active->physicalTextures==4&&VRBridge::Snapshot().gpuPhysicalTextures==4&&
        VRBridge::Snapshot().gpuSharedTextureBytes>0,
        "production status counts all four physical GPU allocations and their D3D12 allocation bytes");
    send(0,64,0xffa15423,true);send(0,64,0xff112233,false,3);
    // Repeated UI publications and right-first acquisition must not pin both
    // left slots. Each request is real cross-process producer/host code.
    for(unsigned i=0;i<8;++i){control->rightFirst=i&1;send(0,64,0xff18324au+i,false,3);}
    for(unsigned i=0;i<GPUFrame::SlotCount;++i)Check(GPUFrame::Atomic(producer->shared->slots[i].state)!=GPUFrame::Reading,"uploaded source does not pin either ring slot while waiting for the next pair");
    control->rightFirst=0;
    Check(VRBridge::Snapshot().cpuPixelMappingBytes==0,"GPU frame releases the entire unused x86 CPU pixel mapping");
    send(0,64,0xff436b29,true,3,0,VRIPC::kScopeFrame);
    for(unsigned i=0;i<4;++i){control->rightFirst=i&1;send(0,64,0xff542a67u+i,false,3,0,VRIPC::kScopeFrame);}
    control->rightFirst=0;send(0,64,0xff2f496b,false,3);
    VRBridge::InvalidateGPU();makeSurface(3840,D3DFMT_X8R8G8B8,2160);
    send(0,3840,0xff6f4931,false,0,2160);send(1,3840,0xff294c81,false,0,2160);
    pair4K();
    send(0,3840,0xff326b49,false,3,2160,VRIPC::kScopeFrame);
    send(0,3840,0xff516c83,true,3,2160);
    Check(frames->eyes[0].transport==VRIPC::kCPU&&frames->eyes[1].transport==VRIPC::kCPU&&
          frames->eyes[0].metadata.width==3840&&frames->eyes[1].metadata.height==2160,
          "full4K CPU left/right pixels survive the actual x86 producer and x64 compositor upload");
    Check(VRBridge::Snapshot().cpuPixelMappingBytes==sizeof(CPUFrame::Shared),"CPU fallback lazily maps both full-resolution images");
    auto oversized=frames->eyes[0].metadata;oversized.width=3841;oversized.stride=3841*4;
    Check(!VRBridge::Publish(0,oversized,reinterpret_cast<const std::uint8_t*>(&oversized)),"producer rejects CPU dimensions beyond v14 arena before copy");
    VRBridge::InvalidateGPU();makeSurface(96,D3DFMT_X8R8G8B8);send(1,96,0xffb12a53);send(0,96,0xff3f4a79);
    Check(producer->generation>=2,"Reset creates new shared generation");
    Check(VRBridge::Snapshot().cpuPixelMappingBytes==0,"returning to GPU releases the CPU arena after full4K fallback");
    InterlockedExchange(&control->emptyGenerationCleared,0);
    VRBridge::InvalidateGPU();surface.Reset();pp.BackBufferWidth=pp.BackBufferHeight=128;
    Check(Until([&]{return control->emptyGenerationCleared!=0;}),"stable Reset generation0 releases host duplicate textures/fences before producer recreation");
    Check(SUCCEEDED(device->Reset(&pp)),"actual D3D9 Reset after releasing DEFAULT resources");
    producer->rejected=device.p;producer->creationRetryable=true;producer->rejectedAt=GetTickCount()-2000;
    makeSurface(128,D3DFMT_X8R8G8B8);send(0,128,0xff7f4b19);send(1,128,0xff523486);
    Check(producer->active&&!producer->rejected,"transient rejected-device state recovers GPU publication without host restart");
    InterlockedExchange(&control->pause,1);Check(Until([&]{return control->paused!=0;}),"release source leases before pair batching");
    const auto firstPair=(id+2)&~std::uint64_t{1};
    control->scenePair=1;control->pairLeftId=firstPair+4;control->mask=3;control->color=0xff426781;
    Check(SUCCEEDED(device->ColorFill(surface.p,nullptr,control->color)),"scene pair GPU colour");
    // Wrap both rings and then publish another left eye. The newest complete
    // pair must survive the second left-slot overwrite until the host reads.
    for(unsigned n=0;n<7;++n){VRIPC::EyeMetadata pair{};pair.width=pair.height=128;pair.stride=512;pair.tick=GetTickCount();
        pair.frameId=firstPair+n;pair.poseValid=VRIPC::kSceneFrame;pair.headOrientation[3]=1;for(auto& f:pair.fov)f=1;
        Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,1u<<(n&1),pair,true)==1;}),"batch three complete pairs and a newer left eye");}
    id=firstPair+6;MemoryBarrier();InterlockedExchange(&control->request,++request);InterlockedExchange(&control->pause,0);
    Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"complete pair read timeout");
    Check(control->ack==request&&!control->failures,"both matching scene eyes pass production opaque upload and pixel validation");
    control->scenePair=0;
    // Start a fresh ring while the consumer is still ticking: generation ACK
    // must not wait on a paused consumer. No new request is posted, so it can
    // acknowledge resources without acquiring panelA before the race starts.
    VRBridge::InvalidateGPU();
    control->width=control->height=128;control->mask=3;control->cpu=0;control->rightFirst=0;
    constexpr unsigned panelA=0xff315579,panelB=0xff794631;
    VRIPC::EyeMetadata panel{};panel.width=panel.height=128;panel.stride=512;panel.poseValid=VRIPC::kUiFrame;
    panel.frameId=++id;panel.tick=GetTickCount();control->panelExpectedId=panel.frameId;
    Check(SUCCEEDED(device->ColorFill(surface.p,nullptr,panelA&0xffffffu)),"completed panelA source colour");
    Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,3,panel,false)==1;}),"publish completed panelA before queue gate");
    Check(Until([&]{return producer->active->ready->GetCompletedValue()>=producer->active->next;}),"panelA GPU fence completes before pending panelB");
    InterlockedExchange(&control->pause,1);Check(Until([&]{return control->paused!=0;}),"release leases before pending UI fence race");
    {
        QueuedFenceBlock gate(producer->active->device.p,producer->active->queue.p);
        Check(SUCCEEDED(device->ColorFill(surface.p,nullptr,panelB&0xffffffu)),"pending panelB source colour");
        panel.frameId=++id;panel.tick=GetTickCount();
        Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,3,panel,false)==1;}),"publish panelB token while its GPU queue is gated");
        Check(producer->active->ready->GetCompletedValue()<producer->active->next,"latest IPC panelB token is genuinely GPU-incomplete");
        control->pendingPanel=1;control->color=panelA;MemoryBarrier();
        InterlockedExchange(&control->request,++request);InterlockedExchange(&control->pause,0);
        Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"host recovers completed panelA without waiting for panelB");
        Check(control->ack==request&&!control->failures,"panelA pixels pass actual production ReadEyes and opaque Upload while panelB is blocked");
        Check(producer->active->ready->GetCompletedValue()<producer->active->next,"successful panelA read never signals pending panelB fence");
        control->pendingPanel=0;control->color=panelB;gate.Signal();MemoryBarrier();
        InterlockedExchange(&control->request,++request);
        Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"host advances to panelB after its real GPU fence completes");
        Check(control->ack==request&&!control->failures,"newest panelB pixels pass actual production upload after unblock");
    }
    // Repeat the exact real pending-fence race for native optic kind3. Its
    // recovery must never select a leftover UI slot or lose the mono kind.
    InterlockedExchange(&control->pause,1);Check(Until([&]{return control->paused!=0;}),"pause before pending scope source");
    panel.poseValid=VRIPC::kScopeFrame;panel.frameId=++id;panel.tick=GetTickCount();
    constexpr unsigned scopeA=0xff385e71,scopeB=0xff714e38;
    Check(SUCCEEDED(device->ColorFill(surface.p,nullptr,scopeA&0xffffffu)),"scopeA source colour");
    Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,3,panel,false)==1;}),"publish completed native scopeA");
    Check(Until([&]{return producer->active->ready->GetCompletedValue()>=producer->active->next;}),"scopeA fence completes before scopeB gate");
    control->panelExpectedId=panel.frameId;control->monoKind=VRIPC::kScopeFrame;
    {
        QueuedFenceBlock gate(producer->active->device.p,producer->active->queue.p);
        Check(SUCCEEDED(device->ColorFill(surface.p,nullptr,scopeB&0xffffffu)),"pending scopeB source colour");
        panel.frameId=++id;panel.tick=GetTickCount();
        Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,3,panel,false)==1;}),"publish scopeB while its ready fence is genuinely pending");
        Check(producer->active->ready->GetCompletedValue()<producer->active->next,"scopeB fence is not accidentally complete");
        control->pendingPanel=1;control->color=scopeA;MemoryBarrier();InterlockedExchange(&control->request,++request);InterlockedExchange(&control->pause,0);
        Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"host recovers completed native scopeA without waiting");
        Check(control->ack==request&&!control->failures,"scopeA exact opaque pixels pass actual production ReadEyes/Upload with kind3");
        Check(producer->active->ready->GetCompletedValue()<producer->active->next,"reading scopeA cannot signal pending scopeB");
        control->pendingPanel=0;control->color=scopeB;gate.Signal();MemoryBarrier();InterlockedExchange(&control->request,++request);
        Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"host advances to native scopeB once its fence completes");
        Check(control->ack==request&&!control->failures,"scopeB pixels and kind3 remain exact through the real GPU transport");
    }
    send(0,128,0xff315579,false,3); // preserve the original UI->partial scene test below
    // First publish only the LEFT scene, with the prior RIGHT still UI. The
    // host must keep that source Ready until a complete pair is available.
    InterlockedExchange(&control->pause,1);Check(Until([&]{return control->paused!=0;}),"pause before partial UI->scene transition");
    control->pairLeftId=(id+2)&~std::uint64_t{1};control->halfScene=1;control->color=0xff284c73;
    Check(SUCCEEDED(device->ColorFill(surface.p,nullptr,control->color&0xffffffu)),"partial scene source colour");
    VRIPC::EyeMetadata firstScene{};firstScene.width=firstScene.height=128;firstScene.stride=512;
    firstScene.tick=GetTickCount();firstScene.frameId=control->pairLeftId;firstScene.poseValid=VRIPC::kSceneFrame;
    firstScene.headOrientation[3]=1;for(auto& f:firstScene.fov)f=1;
    Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,1,firstScene,true)==1;}),"publish first LEFT scene while RIGHT retains UI");
    Check(Until([&]{return producer->active->ready->GetCompletedValue()>=producer->active->next;}),"first partial LEFT is genuinely GPU completed");
    MemoryBarrier();InterlockedExchange(&control->request,++request);InterlockedExchange(&control->pause,0);
    Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"host checks partial scene without claiming it");
    Check(control->ack==request&&!control->failures,"partial LEFT remains available for complete-pair reader");
    control->halfScene=2;control->scenePair=1;control->mask=3;firstScene.frameId++;
    Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,2,firstScene,true)==1;}),"publish matching RIGHT scene after partial transition check");
    MemoryBarrier();InterlockedExchange(&control->request,++request);
    Check(Until([&]{return control->ack==request||WaitForSingleObject(process.p,0)==WAIT_OBJECT_0;}),"host recovers the FIRST complete UI->scene pair");
    Check(control->ack==request&&!control->failures,"first scene pair passes exact pixel upload after unclaimed half");
    id=firstScene.frameId;control->halfScene=0;control->scenePair=0;
    InterlockedExchange(&control->pause,1);Check(Until([&]{return control->paused!=0;}),"pause consumer");
    VRIPC::EyeMetadata m{};m.width=m.height=128;m.stride=512;m.poseValid=VRIPC::kUiFrame;m.tick=GetTickCount();
    for(unsigned i=0;i<2;++i){m.frameId=++id;Check(Until([&]{return VRBridge::PublishGPU(device.p,surface.p,1,m,false)==1;}),"fill eye ring after asynchronous lease fence");}
    for(unsigned i=0;i<2;++i)InterlockedExchange(&producer->shared->slots[i].state,GPUFrame::Reading);
    m.frameId=++id;const DWORD busyStart=GetTickCount();Check(VRBridge::PublishGPU(device.p,surface.p,1,m,false)==0,"busy ring drops frame");
    Check(DWORD(GetTickCount()-busyStart)<100,"busy ring does not block rendering");
    producer->DeviceUnavailable(device.p,HRESULT(0x887A0005L));
    const auto copiesBeforeRemoval=producer->copies;const auto generationBeforeRemoval=producer->generation;
    for(unsigned i=0;i<8;++i)Check(VRBridge::PublishGPU(device.p,surface.p,1,m,false)==0,"removed device holds output instead of requesting CPU allocations");
    const auto removedState=VRBridge::Snapshot();
    Check(producer->unavailable==device.p&&producer->copies==copiesBeforeRemoval&&producer->generation==generationBeforeRemoval,"removed device never recreates its GPU generation");
    Check(removedState.cpuPixelMappingBytes==0&&removedState.gpuCreateResult==HRESULT(0x887A0005L),"removal keeps exact HRESULT without allocating a CPU arena");
    VRBridge::InvalidateGPU();Check(!producer->unavailable,"native Reset explicitly unlocks the removed-device gate");
    InterlockedExchange(&control->pause,0);send(0,128,0xff518327);
    Check(producer->active&&producer->generation>generationBeforeRemoval,"GPU recovers after qualified reset; removed-device injection did not poison healthy transport");
    checkQueue();
    InterlockedExchange(&control->pause,0);InterlockedExchange(&control->stop,1);
    Check(WaitForSingleObject(process.p,10000)==WAIT_OBJECT_0,"consumer shutdown");DWORD code=1;GetExitCodeProcess(process.p,&code);Check(code==0,"consumer success");
    std::printf("x86 production PublishGPU/CPU: %u checks; x64 ReadEye/Upload/capture: %u checks; copies=%llu, busy=%llu, generations=%u PASS\n",checks,control->consumerChecks,
        (unsigned long long)producer->copies,(unsigned long long)producer->busy,producer->generation);
    VRBridge::InvalidateGPU();surface.Reset();device.Reset();DestroyWindow(window);UnmapViewOfFile(control);return 0;
}
#endif
