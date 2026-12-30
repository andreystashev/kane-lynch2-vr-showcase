// KaneLynch2VRHost.exe (x64): Meta compositor host for Kane & Lynch 2: Dog Days.
// Reads alternating-eye kSceneFrame pairs, mono UI panels or native scope images
// from the game's VRIPC shared mapping, publishes live LibOVR tracking back
// into the mapping for the game's transform hook, and submits either a
// tracked stereo EyeFov layer or a head-locked quad, mirroring the Blood
// Money / Contracts host.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#define OVR_CAPI_NO_UTILS
#include "oculus/OVR_CAPI.h"
#include "oculus/OVR_CAPI_D3D.h"
#include "vr_ipc.hpp"
#include "vr_inventory_feedback.hpp"
#include "cpu_frame_ipc.hpp"
#include "frame_metrics.hpp"
#include "cpu_timer.hpp"
#include "controller_input.hpp"
#include "tracking_height_kl2.hpp"
#include "native_crouch_input.hpp"
#include "gpu_frame_consumer.hpp"
#include "hands_ipc.hpp"
#include "mono_frame_policy.hpp"
#ifdef KL2_OPENXR_HOST
#include "kl2_openxr_adapter.hpp"
#define GetProcAddress KL2OpenXR::MirrorExport
#endif
#include "recording_mirror.hpp"
#ifdef KL2_OPENXR_HOST
#undef GetProcAddress
#include "kl2_spectator.hpp"
#endif
#include "game_process_log.hpp"
#include "meta_runtime.hpp"
#include "release_policy.hpp"
#include "diagnostic_session.hpp"
#include "kl2_host_audio.hpp"

static_assert(sizeof(void*)==8,"The Meta compositor host must be compiled for x64.");
static_assert(sizeof(ovrTrackingState)==312,"Unexpected LibOVR tracking ABI.");

namespace {
[[maybe_unused]] constexpr int kRuntimeMissing=-91001,kExportMissing=-91002;
constexpr int kGraphicsFailed=-91003;
constexpr int kBadFrame=-91004,kSourceMissing=-91005,kSourceProtocol=-91006;
FILE* logFile=nullptr;
std::wstring outputDirectory;
Kl2Diagnostics::Session diagnosticSession;
std::atomic<std::uint64_t> textLogBytes{0};
bool releaseMode=false,loggingEnabled=true,statusLogging=true,recorderEnabled=true;
std::uint64_t expectedGameCreation=0;
#ifdef KL2_OPENXR_HOST
constexpr const char* kBackend="OpenXR";
constexpr const wchar_t* kDiagnosticSource=L"openxr-host";
#else
constexpr const char* kBackend="Meta";
constexpr const wchar_t* kDiagnosticSource=L"meta-host";
#endif

void LogOutput(const char* message) {
    if(!loggingEnabled)return;
    std::printf("%s\n",message);std::fflush(stdout);
    if(!logFile)return;
    char line[4096]{};const auto result=std::snprintf(line,sizeof(line),"[%lu] %s\n",GetTickCount(),message);
    if(result<=0)return;
    const auto bytes=std::min<std::uint64_t>(static_cast<unsigned>(result),sizeof(line)-1);
    constexpr std::uint64_t limit=32ull*1024*1024;
    auto prior=textLogBytes.load(std::memory_order_relaxed);
    do{if(prior>limit-bytes)return;}while(!textLogBytes.compare_exchange_weak(prior,prior+bytes,std::memory_order_relaxed));
    const bool written=std::fwrite(line,1,static_cast<std::size_t>(bytes),logFile)==bytes;
    if(std::fflush(logFile)!=0||!written)diagnosticSession.Error("Host text log write failed");
}
void Log(const char* message) {
    if(!loggingEnabled)return;
    diagnosticSession.Observe(message);LogOutput(message);
}
void LogError(const char* message) {
    if(!loggingEnabled)return;
    diagnosticSession.Error(message);LogOutput(message);
}
void OpenDiagnostics(DWORD pid,HANDLE process) {
    if(!loggingEnabled||!process||!diagnosticSession.Open(outputDirectory,pid,kDiagnosticSource,"0.7.3",process))return;
    logFile=_wfopen(diagnosticSession.Path(L"KaneLynch2VRHost.log").c_str(),L"ab");
    if(!logFile)diagnosticSession.Error("Cannot open host text log");
    char message[160]{};std::snprintf(message,sizeof(message),"Kane & Lynch 2 %s compositor host 0.7.3 (x64), source PID=%lu.",kBackend,pid);Log(message);
}

template<class T> void Release(T*& resource) {
    if(resource){resource->Release();resource=nullptr;}
}
template<class T> bool Resolve(HMODULE module,const char* name,T& function) {
    function=reinterpret_cast<T>(GetProcAddress(module,name));return function!=nullptr;
}

bool FrameSubmissionDue(bool updated,DWORD elapsed,DWORD interval) {
#ifdef KL2_OPENXR_HOST
    // xrWaitFrame already paces the host. Every begun XR frame must keep the
    // committed scene/panel layer, even when the source game has no new pair.
    // A second millisecond throttle falls through to FinishIdle's zero-layer
    // EndFrame and blanks one display frame (SteamVR and VDXR alike).
    (void)updated;(void)elapsed;(void)interval;
    return KL2OpenXR::state.frameBegun;
#else
    return updated||elapsed>=interval;
#endif
}

// K&L renders nothing while its window is unfocused, and compositor pacing
// benefits from short sleeps; request 1 ms timer resolution for the run.
class ScopedTimerResolution {
public:
    ScopedTimerResolution() {
        module_=LoadLibraryExW(L"winmm.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        TimerFunction begin=nullptr;
        if(module_&&Resolve(module_,"timeBeginPeriod",begin)&&
           Resolve(module_,"timeEndPeriod",end_)&&begin(1)==0) {
            active_=true;
            Log("Host scheduling: 1 ms timer resolution requested for compositor capture.");
        }
    }
    ~ScopedTimerResolution() {
        if(active_)end_(1);
        if(module_)FreeLibrary(module_);
    }
    ScopedTimerResolution(const ScopedTimerResolution&)=delete;
    ScopedTimerResolution& operator=(const ScopedTimerResolution&)=delete;
private:
    using TimerFunction=UINT(WINAPI*)(UINT);
    HMODULE module_=nullptr;
    TimerFunction end_=nullptr;
    bool active_=false;
};

bool FinitePose(const ovrPosef& pose) {
    const auto& q=pose.Orientation;const auto& p=pose.Position;
    const float length=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return std::isfinite(length)&&length>0.9f&&length<1.1f&&
        std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
}

ovrVector3f Rotate(const ovrQuatf& q,const ovrVector3f& value) {
    const ovrVector3f twiceCross{2*(q.y*value.z-q.z*value.y),
        2*(q.z*value.x-q.x*value.z),2*(q.x*value.y-q.y*value.x)};
    return {value.x+q.w*twiceCross.x+q.y*twiceCross.z-q.z*twiceCross.y,
        value.y+q.w*twiceCross.y+q.z*twiceCross.x-q.x*twiceCross.z,
        value.z+q.w*twiceCross.z+q.x*twiceCross.y-q.y*twiceCross.x};
}

class Renderer {
public:
    HMODULE module=nullptr;
    ovrSession session=nullptr;
    bool initialized=false;
    ovrHmdDesc hmd{};
    ovrEyeRenderDesc eyeDescription[2]{};
    ovrSizei recommendedSize[2]{};
    ovrTextureSwapChain chains[2]{};
    ID3D11Device* device=nullptr;
    ID3D11DeviceContext* context=nullptr;
    std::vector<ID3D11Texture2D*> textures[2];
    std::vector<std::shared_ptr<GPUFrame::UploadTarget>> gpuTargets[2];
    unsigned width=0,height=0;
    int error=0;
    char errorText[512]="Starting Meta compositor.";
    ovrResult lastSubmit=ovrSuccess;
    ovrSessionStatus previousStatus{};
    bool statusKnown=false;
    bool gpuActive=false;
    const char* gpuReason="disabled";
    std::uint64_t gpuCopies=0,gpuBytesAvoided=0;
    std::uint64_t gpuDirectUploads=0,gpuUploadFallbacks=0,xrDirectImageWrites=0,newScenePairs=0;
    bool stereoArray=false;
    unsigned xrRebuilds=0;
    bool gpuCompletePairs=true;std::uint64_t gpuScenePairsRead=0,gpuPanelFramesRead=0,gpuPanelOlderFramesRead=0;
    bool releaseUploadedSources=true;std::uint64_t gpuSourceLeasesReleased=0;
    FrameMetrics::RateWindow pairRate;
    unsigned long long submitted=0;
    FrameMetrics::RateWindow submitRate;
    std::uint64_t uploadCalls=0,uploadTotalUs=0,submitTotalUs=0;
    ovrLayerQuad quad{};
    ovrLayerEyeFov layer{};
    float panelWidth=3.6f,panelDistance=2.4f;
    const char* renderMode="waiting";
    decltype(&ovr_Initialize) initialize=nullptr;
    decltype(&ovr_Shutdown) shutdown=nullptr;
    decltype(&ovr_Create) create=nullptr;
    decltype(&ovr_Destroy) destroy=nullptr;
    decltype(&ovr_SetTrackingOriginType) setOrigin=nullptr;
    decltype(&ovr_GetHmdDesc) getHmd=nullptr;
    decltype(&ovr_GetRenderDesc) getEye=nullptr;
    decltype(&ovr_GetFovTextureSize) getSize=nullptr;
    decltype(&ovr_GetTrackingState) getTracking=nullptr;
    decltype(&ovr_GetTimeInSeconds) getTime=nullptr;
    decltype(&ovr_GetPredictedDisplayTime) getDisplayTime=nullptr;
    decltype(&ovr_GetSessionStatus) getStatus=nullptr;
    decltype(&ovr_GetLastErrorInfo) lastError=nullptr;
    decltype(&ovr_RecenterTrackingOrigin) recenter=nullptr;
    decltype(&ovr_GetInputState) getInput=nullptr;
#ifndef KL2_OPENXR_HOST
    decltype(&ovr_GetTouchHapticsDesc) describeHaptics=nullptr;
    decltype(&ovr_SubmitControllerVibration) submitHaptics=nullptr;
#endif
    void InventoryTap(unsigned hand, InventoryFeedback::Pulse pulse) const {
#ifdef KL2_OPENXR_HOST
        KL2OpenXR::Tap(hand,pulse.milliseconds,pulse.amplitude);
#else
        if (!session || !describeHaptics || !submitHaptics || hand>1) return;
        const auto side=hand?ovrControllerType_RTouch:ovrControllerType_LTouch;
        const auto desc=describeHaptics(session,side);
        if (desc.SampleSizeInBytes!=1 || desc.SampleRateHz<=0 || desc.SampleRateHz>2000) return;
        // A finite buffer always ends, even while loading or after focus loss.
        std::array<unsigned char,128> samples{};
        const int length=static_cast<int>((desc.SampleRateHz*pulse.milliseconds+999)/1000);
        const int count=(std::max)(length,desc.SubmitMinSamples);
        if (length<=0 || count>desc.SubmitMaxSamples || count>int(samples.size())) return;
        std::fill_n(samples.begin(),length,static_cast<unsigned char>(pulse.amplitude*255));
        const ovrHapticsBuffer buffer{samples.data(),count,ovrHapticsBufferSubmit_Enqueue};
        submitHaptics(session,side,&buffer);
#endif
    }
    decltype(&ovr_CreateTextureSwapChainDX) createChain=nullptr;
    decltype(&ovr_GetTextureSwapChainLength) chainLength=nullptr;
    decltype(&ovr_GetTextureSwapChainCurrentIndex) chainIndex=nullptr;
    decltype(&ovr_GetTextureSwapChainBufferDX) chainBuffer=nullptr;
    decltype(&ovr_CommitTextureSwapChain) commitChain=nullptr;
    decltype(&ovr_DestroyTextureSwapChain) destroyChain=nullptr;
    decltype(&ovr_SubmitFrame) submit=nullptr;

    ~Renderer(){Close();}
    void Error(int code,const char* text) {
        error=code;std::snprintf(errorText,sizeof(errorText),"%s",text);std::fprintf(stderr,"%s\n",errorText);
        LogError(errorText);
    }
    void ApiError(ovrResult result,const char* operation) {
        ovrErrorInfo info{};if(lastError)lastError(&info);
        char message[512];std::snprintf(message,sizeof(message),"%s failed (%d): %.420s",operation,result,info.ErrorString);
        Error(result,message);
    }
    bool Hr(HRESULT result,const char* operation) {
        if(SUCCEEDED(result))return true;
        char message[256];std::snprintf(message,sizeof(message),"%s failed (HRESULT 0x%08lx).",operation,static_cast<unsigned long>(result));
        Error(kGraphicsFailed,message);return false;
    }
    void CloseChains() {
        if(stereoArray){chains[1]=nullptr;stereoArray=false;}
        for(unsigned eye=0;eye<2;++eye) {
            gpuTargets[eye].clear();
            for(auto& texture:textures[eye])Release(texture);
            textures[eye].clear();
            if(chains[eye]&&destroyChain&&session)destroyChain(session,chains[eye]);
            chains[eye]=nullptr;
        }
        width=height=0;quad={};layer={};
    }
    void Close() {
        CloseChains();Release(context);Release(device);
        if(session&&destroy)destroy(session);session=nullptr;
        if(initialized&&shutdown)shutdown();initialized=false;
        if(module)FreeLibrary(module);module=nullptr;
    }
    bool Connect() {
#ifdef KL2_OPENXR_HOST
        KL2OpenXR::SetLog(&Log);KL2OpenXR::SetErrorLog(&LogError);
        initialize=&KL2OpenXR::Initialize;shutdown=&KL2OpenXR::Shutdown;
        create=&KL2OpenXR::Create;destroy=&KL2OpenXR::DestroySession;setOrigin=&KL2OpenXR::SetOrigin;
        getHmd=&KL2OpenXR::Hmd;getEye=&KL2OpenXR::Eye;getSize=&KL2OpenXR::Size;
        getTracking=&KL2OpenXR::Tracking;getTime=&KL2OpenXR::Time;getDisplayTime=&KL2OpenXR::DisplayTime;
        getStatus=&KL2OpenXR::Status;lastError=&KL2OpenXR::ErrorInfo;recenter=&KL2OpenXR::Recenter;getInput=&KL2OpenXR::Input;
        createChain=&KL2OpenXR::CreateChain;chainLength=&KL2OpenXR::ChainLength;chainIndex=&KL2OpenXR::ChainIndex;
        chainBuffer=&KL2OpenXR::ChainBuffer;commitChain=&KL2OpenXR::CommitChain;destroyChain=&KL2OpenXR::DestroyChain;submit=&KL2OpenXR::Submit;
#else
        const auto runtime=MetaRuntime::Load();module=runtime.module;
        if(!module){Error(kRuntimeMissing,runtime.message.c_str());return false;}
        Log(runtime.message.c_str());
        const char* missing=nullptr;
#define GET(member,name) if(!missing&&!Resolve(module,name,member))missing=name
        GET(initialize,"ovr_Initialize");GET(shutdown,"ovr_Shutdown");
        GET(create,"ovr_Create");GET(destroy,"ovr_Destroy");
        GET(setOrigin,"ovr_SetTrackingOriginType");
        GET(getHmd,"ovr_GetHmdDesc");GET(getEye,"ovr_GetRenderDesc");
        GET(getSize,"ovr_GetFovTextureSize");GET(getTracking,"ovr_GetTrackingState");
        GET(getTime,"ovr_GetTimeInSeconds");GET(getDisplayTime,"ovr_GetPredictedDisplayTime");
        GET(getStatus,"ovr_GetSessionStatus");GET(lastError,"ovr_GetLastErrorInfo");
        GET(recenter,"ovr_RecenterTrackingOrigin");
        GET(getInput,"ovr_GetInputState");
        Resolve(module,"ovr_GetTouchHapticsDesc",describeHaptics);
        Resolve(module,"ovr_SubmitControllerVibration",submitHaptics);
        GET(createChain,"ovr_CreateTextureSwapChainDX");
        GET(chainLength,"ovr_GetTextureSwapChainLength");
        GET(chainIndex,"ovr_GetTextureSwapChainCurrentIndex");
        GET(chainBuffer,"ovr_GetTextureSwapChainBufferDX");
        GET(commitChain,"ovr_CommitTextureSwapChain");
        GET(destroyChain,"ovr_DestroyTextureSwapChain");GET(submit,"ovr_SubmitFrame");
#undef GET
        if(missing){char message[160];std::snprintf(message,sizeof(message),"Meta runtime is missing export %s.",missing);Error(kExportMissing,message);return false;}
#endif
        ovrInitParams params{};params.Flags=ovrInit_RequestVersion;
        params.RequestedMinorVersion=OVR_MINOR_VERSION;params.ConnectionTimeoutMS=2000;
        ovrResult result=initialize(&params);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_Initialize");return false;}
        initialized=true;
        ovrGraphicsLuid luid{};result=create(&session,&luid);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_Create");return false;}
        result=setOrigin(session,ovrTrackingOrigin_FloorLevel);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_SetTrackingOriginType(FloorLevel)");return false;}
        hmd=getHmd(session);
        for(unsigned eye=0;eye<2;++eye){
            eyeDescription[eye]=getEye(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye]);
            recommendedSize[eye]=getSize(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye],1.0f);
        }
        IDXGIFactory1* factory=nullptr;
        if(!Hr(CreateDXGIFactory1(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(&factory)),"CreateDXGIFactory1"))return false;
        IDXGIAdapter1* selected=nullptr;
        for(unsigned index=0;;++index){
            IDXGIAdapter1* adapter=nullptr;
            if(factory->EnumAdapters1(index,&adapter)==DXGI_ERROR_NOT_FOUND)break;
            if(!adapter)break;
            DXGI_ADAPTER_DESC1 desc{};
            if(SUCCEEDED(adapter->GetDesc1(&desc))&&std::memcmp(&desc.AdapterLuid,luid.Reserved,sizeof(luid.Reserved))==0){selected=adapter;break;}
            adapter->Release();
        }
        factory->Release();
        if(!selected){Error(kGraphicsFailed,"The runtime's graphics adapter LUID is unavailable. The host must use the headset's GPU.");return false;}
        D3D_FEATURE_LEVEL level{};
#ifdef KL2_OPENXR_HOST
        const D3D_FEATURE_LEVEL choices[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
        std::vector<D3D_FEATURE_LEVEL> levels;for(auto choice:choices)if(choice>=KL2OpenXR::state.requirements.minFeatureLevel)levels.push_back(choice);
        HRESULT hr=levels.empty()?E_FAIL:D3D11CreateDevice(selected,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels.data(),static_cast<unsigned>(levels.size()),D3D11_SDK_VERSION,&device,&level,&context);
#else
        HRESULT hr=D3D11CreateDevice(selected,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,&device,&level,&context);
#endif
        selected->Release();
        if(!Hr(hr,"D3D11CreateDevice on headset adapter"))return false;
#ifdef KL2_OPENXR_HOST
        if(!KL2OpenXR::AttachDevice(device)){ApiError(KL2OpenXR::state.error,"OpenXR graphics/session setup");return false;}
#endif
        char message[240];std::snprintf(message,sizeof(message),"PC VR compositor connected: %.64s; IPD %.4f m; refresh %.1f Hz.",
            hmd.ProductName,eyeDescription[1].HmdToEyeOffset.x-eyeDescription[0].HmdToEyeOffset.x,hmd.DisplayRefreshRate);Log(message);
        error=0;std::snprintf(errorText,sizeof(errorText),"Meta compositor connected; waiting for game frames.");
        return true;
    }
    bool Status(ovrSessionStatus& out) {
        // The installed runtime may append status fields beyond SDK 1.10.
        struct Storage{ovrSessionStatus value;unsigned char extra[64];} storage{};
        ovrResult result=getStatus(session,&storage.value);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_GetSessionStatus");return false;}
        out=storage.value;
#ifdef KL2_OPENXR_HOST
        if(KL2OpenXR::Configured()){
            hmd=getHmd(session);
            for(unsigned eye=0;eye<2;++eye){eyeDescription[eye]=getEye(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye]);
                recommendedSize[eye]=getSize(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye],1.f);}
        }
#endif
        if(!statusKnown||std::memcmp(&previousStatus,&out,sizeof(out))!=0){
            char message[200];std::snprintf(message,sizeof(message),"PC VR session: visible=%d present=%d mounted=%d displayLost=%d shouldQuit=%d.",
                out.IsVisible,out.HmdPresent,out.HmdMounted,out.DisplayLost,out.ShouldQuit);Log(message);
            if(!out.IsVisible)Log("Headset output is not visible yet. Enter the PC VR environment and close its desktop/dashboard overlay.");
            previousStatus=out;statusKnown=true;
        }
        return true;
    }
    bool EnsureChains(unsigned imageWidth,unsigned imageHeight,[[maybe_unused]] bool allowArray=false) {
        if(width==imageWidth&&height==imageHeight&&chains[0]&&chains[1])return true;
        if(!VRIPC::ValidImageDimensions(imageWidth,imageHeight,VRIPC::kGPU)){
            Error(kBadFrame,"Capture dimensions are outside the shared-frame limits.");return false;
        }
        CloseChains();
        for(unsigned eye=0;eye<2;++eye){
            ovrTextureSwapChainDesc desc{};
            desc.Type=ovrTexture_2D;desc.Format=OVR_FORMAT_B8G8R8A8_UNORM_SRGB;
            desc.ArraySize=1;desc.Width=static_cast<int>(imageWidth);desc.Height=static_cast<int>(imageHeight);
            desc.MipLevels=1;desc.SampleCount=1;desc.StaticImage=ovrFalse;
            desc.MiscFlags=ovrTextureMisc_DX_Typeless;desc.BindFlags=ovrTextureBind_DX_RenderTarget;
#ifdef KL2_OPENXR_HOST
            if(!eye&&allowArray&&DirectOpenXRImage()&&!xrRebuilds)desc.ArraySize=2;
#endif
            ovrResult result=createChain(session,device,&desc,&chains[eye]);
            if(desc.ArraySize==2&&OVR_FAILURE(result)){
                Log("OpenXR stereo array unavailable. Using separate eye swapchains.");
                desc.ArraySize=1;
                result=createChain(session,device,&desc,&chains[eye]);
            }
            if(OVR_FAILURE(result)){ApiError(result,"ovr_CreateTextureSwapChainDX");return false;}
            int count=0;result=chainLength(session,chains[eye],&count);
            if(OVR_FAILURE(result)||count<1||count>16){ApiError(OVR_FAILURE(result)?result:ovrError_InvalidParameter,"ovr_GetTextureSwapChainLength");return false;}
            textures[eye].resize(static_cast<unsigned>(count),nullptr);
            for(int index=0;index<count;++index){
                result=chainBuffer(session,chains[eye],index,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&textures[eye][static_cast<unsigned>(index)]));
                if(OVR_FAILURE(result)){ApiError(result,"ovr_GetTextureSwapChainBufferDX");return false;}
            }
            if(desc.ArraySize==2){chains[1]=chains[0];stereoArray=true;break;}
        }
        width=imageWidth;height=imageHeight;
        layer.Header.Type=ovrLayerType_EyeFov;layer.Header.Flags=ovrLayerFlag_HighQuality;
        for(unsigned eye=0;eye<2;++eye){layer.ColorTexture[eye]=chains[eye];layer.Viewport[eye].Size={static_cast<int>(width),static_cast<int>(height)};}
        quad.Header.Type=ovrLayerType_Quad;quad.Header.Flags=ovrLayerFlag_HighQuality|ovrLayerFlag_HeadLocked;
        quad.ColorTexture=chains[0];
        quad.Viewport={};quad.Viewport.Size={static_cast<int>(width),static_cast<int>(height)};
        quad.QuadPoseCenter={};quad.QuadPoseCenter.Orientation.w=1;
        quad.QuadPoseCenter.Position.z=-panelDistance;
        quad.QuadSize={panelWidth,panelWidth*static_cast<float>(height)/static_cast<float>(width)};
        char message[128];std::snprintf(message,sizeof(message),stereoArray?"OpenXR stereo array created: %u x %u BGRA sRGB.":"Two eye swapchains created: %u x %u BGRA sRGB.",width,height);Log(message);
        return true;
    }
    bool DirectOpenXRImage()const{
#ifdef KL2_OPENXR_HOST
        const auto& xr=KL2OpenXR::state;
        return commitChain==&KL2OpenXR::CommitChain&&context==xr.context&&xr.format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB&&
            (releaseMode||!recorderEnabled)&&(xr.mirrors.empty()||stereoArray);
#else
        return false;
#endif
    }
    bool Upload(unsigned eye,const unsigned char* pixels,unsigned stride,ID3D11Texture2D* gpuImage=nullptr,
                const std::shared_ptr<GPUFrame::ImageLease>& lease={},[[maybe_unused]] bool stereoProjection=false) {
        const auto uploadStart=FrameMetrics::Counter();
#ifdef KL2_OPENXR_HOST
        auto& xr=KL2OpenXR::state;
        // Production BGRA captures already contain display-encoded RGB. A
        // projection ignores texture alpha, but a quad with a raw GPU lease
        // still needs the opaque-alpha shader. Recording uses the durable bridge.
        if(DirectOpenXRImage()&&xr.mirrors.empty()&&(!lease||stereoProjection)&&(gpuImage||pixels)){
            auto& chain=*reinterpret_cast<KL2OpenXR::Chain*>(chains[eye]);
            if(!xr.CommitImage(chain,[&](unsigned index){
                auto* target=chain.images[index].texture;
                if(gpuImage){context->CopySubresourceRegion(target,0,0,0,0,gpuImage,0,nullptr);if(lease)lease->used=true;}
                else context->UpdateSubresource(target,0,nullptr,pixels,stride,0);
                return SUCCEEDED(device->GetDeviceRemovedReason());
            })){ApiError(xr.error,"OpenXR direct image upload");return false;}
            ++xrDirectImageWrites;if(lease)++gpuDirectUploads;
            uploadTotalUs+=FrameMetrics::Microseconds(uploadStart);++uploadCalls;return true;
        }
#endif
        // OpenXR's known commit draws on this same immediate context and
        // flushes before releasing the acquired runtime image. Batch the
        // preceding bridge write into that dispatch. Meta and foreign commit
        // adapters retain their own pre-commit flush. A failed commit (or an
        // earlier device error) must still submit any queued shared-source
        // reads before the upload unwinds and its source lease can retire.
        struct PendingUpload {
            ID3D11DeviceContext* context;bool pending=false;
            ~PendingUpload(){if(pending)context->Flush();}
        } dispatch{context};
        int index=0;ovrResult result=chainIndex(session,chains[eye],&index);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_GetTextureSwapChainCurrentIndex");return false;}
        if(index<0||static_cast<unsigned>(index)>=textures[eye].size()){Error(kBadFrame,"Meta returned an invalid swapchain texture index.");return false;}
        auto* targetImage=textures[eye][static_cast<unsigned>(index)];
        if(gpuImage){
            if(lease){
                gpuTargets[eye].resize(textures[eye].size());auto& target=gpuTargets[eye][static_cast<unsigned>(index)];
                if(!target){auto next=std::make_shared<GPUFrame::UploadTarget>();
                    if(!next->Create(device,targetImage)){Error(kGraphicsFailed,"Cannot create Meta GPU upload target.");return false;}
                    target=std::move(next);}
                lease->Draw(target->rtv.p,width,height);
                if(target->intermediate.p){context->CopyResource(targetImage,target->intermediate.p);++gpuUploadFallbacks;}
                else ++gpuDirectUploads;
            }else context->CopyResource(targetImage,gpuImage);
#ifdef KL2_OPENXR_HOST
            dispatch.pending=context==KL2OpenXR::state.context&&commitChain==&KL2OpenXR::CommitChain;
#endif
            if(!dispatch.pending)context->Flush();
            if(!Hr(device->GetDeviceRemovedReason(),"Meta GPU upload"))return false;
        }
        else if(pixels)context->UpdateSubresource(textures[eye][static_cast<unsigned>(index)],0,nullptr,pixels,stride,0);
        else return false;
        result=commitChain(session,chains[eye]);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_CommitTextureSwapChain");return false;}
        dispatch.pending=false; // The qualified same-context XR commit flushed.
        uploadTotalUs+=FrameMetrics::Microseconds(uploadStart);++uploadCalls;return true;
    }
    bool CanHoldStereo() const {
        // Epoch resets discard producer images. The compositor still owns
        // the last complete projection and its original render poses.
        return chains[0]&&chains[1]&&(!std::strcmp(renderMode,"scene")||!std::strcmp(renderMode,"scene_hold"));
    }
    void SetRenderMode(const char* mode) {
        if(std::strcmp(renderMode,mode)==0)return;
        const bool ordinaryPairWait=(std::strcmp(renderMode,"scene")==0&&std::strcmp(mode,"scene_hold")==0)||
            (std::strcmp(renderMode,"scene_hold")==0&&std::strcmp(mode,"scene")==0);
        renderMode=mode;
        if(ordinaryPairWait)return; // Expected alternating-eye pairing, not a log event every frame.
        char message[160];std::snprintf(message,sizeof(message),"Compositor render mode: %s.",mode);Log(message);
        if(std::strcmp(mode,"stale")==0)Log("Source frames stopped updating; holding the last committed layer. Return focus to the game window.");
    }
    bool SubmitQuad(double /*sampleTime*/,bool scope=false) {
        float fov[2][4]{};
        for(unsigned eye=0;eye<2;++eye){const auto& view=eyeDescription[eye].Fov;
            fov[eye][0]=view.LeftTan;fov[eye][1]=view.RightTan;fov[eye][2]=view.UpTan;fov[eye][3]=view.DownTan;}
        MonoFrame::Extent extent;
        if(scope){
            if(!MonoFrame::ScopeExtent(fov,width,height,panelDistance,extent)){
                Error(kBadFrame,"Cannot size native mono scope for the actual HMD FOV.");return false;
            }
        }else if(!MonoFrame::PanelExtent(fov,width,height,panelWidth,panelDistance,extent)){
            Error(kBadFrame,"Cannot fit the native flat screen to the actual HMD FOV.");return false;
        }
        // Rebuild all presentation geometry from this image. A previous
        // optic, viewport or graphics size cannot leak into a later menu.
        quad={};quad.Header.Type=ovrLayerType_Quad;quad.Header.Flags=ovrLayerFlag_HighQuality|ovrLayerFlag_HeadLocked;
        quad.ColorTexture=chains[0];quad.Viewport.Size={static_cast<int>(width),static_cast<int>(height)};
        quad.QuadPoseCenter.Orientation={0,0,0,1};
        quad.QuadPoseCenter.Position={0,0,-extent.distance};quad.QuadSize={extent.width,extent.height};
        const ovrLayerHeader* layers[]={&quad.Header};
        ovrViewScaleDesc scale{};scale.HmdSpaceToWorldScaleInMeters=1.0f;
        const auto submitStart=FrameMetrics::Counter();
        lastSubmit=submit(session,static_cast<long long>(submitted+1),&scale,layers,1);
        if(OVR_FAILURE(lastSubmit)){ApiError(lastSubmit,"ovr_SubmitFrame");return false;}
#ifdef KL2_OPENXR_HOST
        if(!KL2OpenXR::LastSubmissionHadLayers())return true;
#endif
        submitTotalUs+=FrameMetrics::Microseconds(submitStart);
        submitRate.Observe(GetTickCount());++submitted;return true;
    }
    bool SubmitScope(){return SubmitQuad(0,true);}
    bool SubmitClear(){
        // A menu/context/stale scope proof must retire the previously held
        // optic layer even when the game has not produced its next image.
        const auto submitStart=FrameMetrics::Counter();
        lastSubmit=submit(session,static_cast<long long>(submitted+1),nullptr,nullptr,0);
        if(OVR_FAILURE(lastSubmit)){ApiError(lastSubmit,"ovr_SubmitFrame(clear scope)");return false;}
        submitTotalUs+=FrameMetrics::Microseconds(submitStart);submitRate.Observe(GetTickCount());++submitted;return true;
    }
    bool SubmitStereo(double sampleTime) {
        // A held layer still describes its original tracking sample. Clearing
        // this timestamp during the half-pair interval obscures source latency.
        if(std::isfinite(sampleTime)&&sampleTime>0)layer.SensorSampleTime=sampleTime;
        const ovrLayerHeader* layers[]={&layer.Header};
        ovrViewScaleDesc scale{};scale.HmdSpaceToWorldScaleInMeters=1.0f;
        for(unsigned eye=0;eye<2;++eye)scale.HmdToEyeOffset[eye]=eyeDescription[eye].HmdToEyeOffset;
        const auto submitStart=FrameMetrics::Counter();
        lastSubmit=submit(session,static_cast<long long>(submitted+1),&scale,layers,1);
        if(OVR_FAILURE(lastSubmit)){ApiError(lastSubmit,"ovr_SubmitFrame");return false;}
#ifdef KL2_OPENXR_HOST
        if(!KL2OpenXR::LastSubmissionHadLayers())return true;
#endif
        submitTotalUs+=FrameMetrics::Microseconds(submitStart);
        submitRate.Observe(GetTickCount());++submitted;return true;
    }
};

// Only query the already-owned runtime here. In SteamVR, calling OpenVR
// Init/Shutdown in this process invalidates its live OpenXR connection.
// The separate launcher audio guard owns any Background OpenVR query.
struct AudioEndpointQuery {
    std::wstring runtime;
#ifdef KL2_OPENXR_HOST
    XrInstance instance=XR_NULL_HANDLE;
    PFN_xrGetAudioOutputDeviceGuidOculus getGuid=nullptr;
    std::wstring initialGuid;
    explicit AudioEndpointQuery(Renderer&){
        wchar_t name[128]{};MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,KL2OpenXR::state.runtimeName,-1,name,128);
        runtime=name;instance=KL2OpenXR::state.instance;initialGuid=KL2OpenXR::state.audioGuid;
        if(KL2OpenXR::state.api.GetInstanceProcAddr&&
            KL2OpenXR::state.api.GetInstanceProcAddr(instance,"xrGetAudioOutputDeviceGuidOculus",reinterpret_cast<PFN_xrVoidFunction*>(&getGuid))!=XR_SUCCESS)
            getGuid=nullptr;
    }
    static std::wstring Read(void* context){auto& self=*static_cast<AudioEndpointQuery*>(context);wchar_t guid[128]{};
        if(self.getGuid){if(self.getGuid(self.instance,guid)==XR_SUCCESS&&!guid[127]&&guid[0])return guid;}
        else if(!self.initialGuid.empty())return self.initialGuid;
        return {};
    }
#else
    using GetGuid=ovrResult(OVR_CDECL*)(wchar_t*);
    GetGuid getGuid=nullptr;
    explicit AudioEndpointQuery(Renderer& renderer):runtime(L"Meta"){
        getGuid=reinterpret_cast<GetGuid>(GetProcAddress(renderer.module,"ovr_GetAudioDeviceOutGuidStr"));
    }
    static std::wstring Read(void* context){auto& self=*static_cast<AudioEndpointQuery*>(context);wchar_t guid[128]{};
        return self.getGuid&&OVR_SUCCESS(self.getGuid(guid))&&!guid[127]?std::wstring(guid):std::wstring{};
    }
#endif
};

struct Source {
    HANDLE mapping=nullptr,process=nullptr;
    VRIPC::SharedFrames* shared=nullptr;
    DWORD pid=0;
    bool identityQualified=false;
    HandsIPC::Producer hands;
    DWORD handsRetryTick=0;
    HandsIPC::Frame lastHands{};
    ovrResult handsInputResult=ovrSuccess;
    unsigned handsControllerType=0;
    ~Source() {
        if(shared){InterlockedExchange(&shared->hostReady,0);UnmapViewOfFile(shared);}
        if(mapping)CloseHandle(mapping);if(process)CloseHandle(process);
    }
    bool Open(DWORD gamePid,std::uint64_t expectedCreation=0) {
        pid=gamePid;
        process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,pid);
        if(!process)process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if(!process){LogError("Cannot open the source game process.");return false;}
        if(expectedCreation){
            FILETIME created{},ended{},kernel{},user{};
            if(!GetProcessTimes(process,&created,&ended,&kernel,&user)||
               ((std::uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime)!=expectedCreation){
                LogError("Source game creation identity mismatch; refusing a reused PID.");return false;
            }
        }
        identityQualified=true;
        // Keep the retained identity and open its sink before mapping/IPC
        // checks can fail, so their exact startup error is preserved.
        OpenDiagnostics(pid,process);
        wchar_t name[100];VRIPC::MappingName(name,100,pid);
        const DWORD deadline=GetTickCount()+5000;
        do {
            mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
            if(mapping)break;
            if(WaitForSingleObject(process,0)!=WAIT_TIMEOUT)break;
            Sleep(50);
        }while(static_cast<LONG>(deadline-GetTickCount())>0);
        if(!mapping){LogError("The game's VR capture mapping is absent. Enable capture with F9 first.");return false;}
        shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
        if(!shared){LogError("Cannot map the game's VR frame buffers.");return false;}
        if(shared->magic!=VRIPC::kMagic||shared->version!=VRIPC::kVersion||shared->bytes!=sizeof(VRIPC::SharedFrames)||shared->gamePid!=pid){
            InterlockedExchange(&shared->hostError,kSourceProtocol);
            LogError("Game capture and VR host use incompatible IPC versions.");return false;
        }
        InterlockedExchange(&shared->hostReady,0);InterlockedExchange(&shared->hostError,0);
        InterlockedExchange(&shared->hostSubmittedFrames,0);
        InterlockedExchange(&shared->trackingTick,0);
        // Preserve the sequence and origin generation across host restarts.
        // An idle game may not render while hostReady is zero and must still
        // reject an eye sample from the previous host when rendering resumes.
        const auto prior=static_cast<DWORD>(InterlockedCompareExchange(&shared->trackingSequence,0,0));
        InterlockedExchange(&shared->trackingSequence,static_cast<LONG>((prior+2u)&~1u));
        InterlockedExchange(&shared->recenterRequest,0);
        InterlockedIncrement(&shared->recenterAck);
        if(!hands.Open(pid))LogError("Hands tracking channel could not be claimed; head tracking remains available.");
        return true;
    }
    bool Running() const {
        return shared&&InterlockedCompareExchange(&shared->captureEnabled,0,0)!=0&&
            InterlockedCompareExchange(&shared->shutdown,0,0)==0&&
            WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    void PublishConfiguration(const Renderer& renderer) {
#ifdef KL2_OPENXR_HOST
        // Placeholder symmetric FOV cannot authorize stereo game rendering.
        if(!KL2OpenXR::Configured()){InterlockedExchange(&shared->hostReady,0);return;}
#endif
        if(InterlockedCompareExchange(&shared->hostReady,0,0))return;
        for(unsigned eye=0;eye<2;++eye){
            const auto& offset=renderer.eyeDescription[eye].HmdToEyeOffset;
            const auto& fov=renderer.hmd.DefaultEyeFov[eye];
            shared->eyeOffset[eye][0]=offset.x;shared->eyeOffset[eye][1]=offset.y;shared->eyeOffset[eye][2]=offset.z;
            shared->eyeFov[eye][0]=fov.LeftTan;shared->eyeFov[eye][1]=fov.RightTan;
            shared->eyeFov[eye][2]=fov.UpTan;shared->eyeFov[eye][3]=fov.DownTan;
            shared->recommendedWidth[eye]=static_cast<unsigned>(renderer.recommendedSize[eye].w);
            shared->recommendedHeight[eye]=static_cast<unsigned>(renderer.recommendedSize[eye].h);
        }
        MemoryBarrier();InterlockedExchange(&shared->hostReady,1);
    }
    static HandsIPC::Pose HandPose(const ovrPosef& source,unsigned flags) {
        HandsIPC::Pose pose{};
        if(!FinitePose(source))return pose;
        pose.orientation[0]=source.Orientation.x;pose.orientation[1]=source.Orientation.y;
        pose.orientation[2]=source.Orientation.z;pose.orientation[3]=source.Orientation.w;
        pose.position[0]=source.Position.x;pose.position[1]=source.Position.y;pose.position[2]=source.Position.z;
        if(flags&ovrStatus_OrientationTracked)pose.flags|=HandsIPC::kOrientation;
        if(flags&ovrStatus_PositionTracked)pose.flags|=HandsIPC::kPosition;
        return pose;
    }
    void PublishHands(const Renderer& renderer,const ovrTrackingState& tracking,
                      const ovrSessionStatus& sessionStatus,double sampledAt) {
        const DWORD now=GetTickCount();
        // Another host may still be releasing this channel during F9/Link
        // recovery. A one-time claim failure must not disable hands forever.
        if(!hands.Ready()&&(!handsRetryTick||DWORD(now-handsRetryTick)>=1000)){
            handsRetryTick=now;
            if(hands.Open(pid))Log("Hands tracking channel claimed/recovered.");
        }
        HandsIPC::Frame frame{};
        frame.tick=GetTickCount();frame.sensorTime=sampledAt;
        frame.recenterAck=static_cast<std::uint32_t>(InterlockedCompareExchange(&shared->recenterAck,0,0));
        frame.present=sessionStatus.HmdPresent!=ovrFalse;
        frame.mounted=sessionStatus.HmdMounted&&sessionStatus.IsVisible&&!sessionStatus.DisplayLost&&!sessionStatus.ShouldQuit;
        frame.head=HandPose(tracking.HeadPose.ThePose,tracking.StatusFlags);
        // The installed runtime can append fields beyond the vendored SDK.
        struct Storage {ovrInputState input;unsigned char extra[64];} storage{};
        handsInputResult=renderer.getInput?renderer.getInput(renderer.session,ovrControllerType_Touch,&storage.input):ovrError_Unsupported;
        const bool inputValid=OVR_SUCCESS(handsInputResult);handsControllerType=storage.input.ControllerType;
        for(unsigned side=0;side<2;++side) {
            if(!inputValid||(storage.input.ControllerType&(1u<<side))==0)continue;
            frame.hands[side]=HandPose(tracking.HandPoses[side].ThePose,tracking.HandStatusFlags[side]);
            const auto& velocity=tracking.HandPoses[side].LinearVelocity;
            if((frame.hands[side].flags&HandsIPC::kPosition)&&std::isfinite(velocity.x)&&std::isfinite(velocity.y)&&
               std::isfinite(velocity.z)&&velocity.x*velocity.x+velocity.y*velocity.y+velocity.z*velocity.z<=900.f){
                frame.linearVelocity[side][0]=velocity.x;frame.linearVelocity[side][1]=velocity.y;frame.linearVelocity[side][2]=velocity.z;
                frame.velocityValid[side]=1;
            }
            const float grip=storage.input.HandTrigger[side],trigger=storage.input.IndexTrigger[side];
            if(std::isfinite(grip)&&grip>=-.01f&&grip<=1.01f)frame.grip[side]=std::clamp(grip,0.f,1.f);
            if(std::isfinite(trigger)&&trigger>=-.01f&&trigger<=1.01f)frame.trigger[side]=std::clamp(trigger,0.f,1.f);
        }
        lastHands=frame;hands.Publish(frame);
    }
    // Latest predicted head pose for the game's transform hook; also serves
    // F7/stick-chord recenter requests coming from the game.
    void PublishTracking(Renderer& renderer,const ovrSessionStatus& sessionStatus) {
        if(sessionStatus.ShouldRecenter)InterlockedExchange(&shared->recenterRequest,1);
        if(InterlockedCompareExchange(&shared->recenterRequest,0,0)!=0) {
            // Never let the game adopt the old origin after acknowledging a
            // recenter. Ack and invalidation belong to the tracking seqlock,
            // so a reader cannot combine an old pose with the new origin ID.
            InterlockedIncrement(&shared->trackingSequence);
            InterlockedExchange(&shared->trackingTick,0);
            ovrResult result=renderer.recenter?renderer.recenter(renderer.session):ovrSuccess;
            bool deferred=false;
#ifdef KL2_OPENXR_HOST
            deferred=result==ovrError_InvalidOperation&&!KL2OpenXR::state.error;
#endif
            if(OVR_FAILURE(result)){if(!deferred)renderer.ApiError(result,"ovr_RecenterTrackingOrigin");}
            else {
                turnYaw=0;
                InterlockedExchange(&shared->recenterRequest,0);
                InterlockedIncrement(&shared->recenterAck);
                Log("Tracking origin recentered at the game's request.");
            }
            MemoryBarrier();InterlockedIncrement(&shared->trackingSequence);
        }
        // Pose requests otherwise run once per idle compositor iteration,
        // contending with the game's render thread between eye-pair updates.
        // QPC gives a real 2 ms limit even when GetTickCount has a coarse timer.
        if(lastTrackingPoll&&FrameMetrics::Microseconds(lastTrackingPoll)<2000)return;
        lastTrackingPoll=FrameMetrics::Counter();
        const double displayTime=renderer.getDisplayTime(renderer.session,static_cast<long long>(renderer.submitted+1));
        const double sampledAt=renderer.getTime();
        const ovrTrackingState tracking=renderer.getTracking(renderer.session,displayTime,ovrFalse);
        const bool worn=TrackingHeightKL2::Usable(sessionStatus.HmdMounted,sessionStatus.HmdPresent,sessionStatus.IsVisible,sessionStatus.DisplayLost,sessionStatus.ShouldQuit);
        if(!worn)trackingWorn=false;
        if(!worn||(tracking.StatusFlags&ovrStatus_OrientationTracked)==0||!FinitePose(tracking.HeadPose.ThePose)) {
            PublishHands(renderer,tracking,sessionStatus,sampledAt);
            InterlockedExchange(&shared->trackingTick,0);return;
        }
        const auto& q=tracking.HeadPose.ThePose.Orientation;
        const auto& p=tracking.HeadPose.ThePose.Position;
        InterlockedIncrement(&shared->trackingSequence);
        if(!trackingWorn){InterlockedIncrement(&shared->recenterAck);trackingWorn=true;}
        shared->trackingOrientation[0]=q.x;shared->trackingOrientation[1]=q.y;
        shared->trackingOrientation[2]=q.z;shared->trackingOrientation[3]=q.w;
        shared->trackingPosition[0]=p.x;shared->trackingPosition[1]=p.y;shared->trackingPosition[2]=p.z;
        shared->trackingSensorTime=sampledAt;
        shared->trackingTurnYaw=turnYaw;
        MemoryBarrier();
        InterlockedExchange(&shared->trackingTick,static_cast<LONG>(GetTickCount()));
        InterlockedIncrement(&shared->trackingSequence);
        PublishHands(renderer,tracking,sessionStatus,sampledAt);
    }
    std::uint64_t lastTrackingPoll=0;
    bool trackingWorn=false;
    float turnYaw=0;
};

struct CapturedEye {
    FrameMetrics::RateWindow sourceRate;
    std::uint64_t readCalls=0,readTotalUs=0,rejectedReads=0;
    LONG sequence=0;
    VRIPC::EyeMetadata metadata{};
    std::vector<unsigned char> pixels;
    std::vector<unsigned char> readScratch;
    std::shared_ptr<ID3D11Texture2D> gpuImage;
    std::shared_ptr<GPUFrame::ImageLease> gpuLease;
    std::uint32_t transportEpoch=0;
    std::uint32_t gpuSlot=0;
    std::uint32_t transport=VRIPC::kCPU;
    LONG uploadedSequence=0;
    std::uint64_t uploadedFrameId=0;
    std::uint32_t uploadedKind=0,uploadedEpoch=0;
    bool uploaded=false;
};

#ifdef KL2_OPENXR_HOST
// Never publish just one slice. A held layer owns the last full pair even
// after the two source leases return to the producer.
bool UploadStereoArray(Renderer& renderer,CapturedEye (&eyes)[2]){
    auto& xr=KL2OpenXR::state;
    const auto start=FrameMetrics::Counter();
    auto& chain=*reinterpret_cast<KL2OpenXR::Chain*>(renderer.chains[0]);
    for(const auto& eye:eyes){
        if(eye.metadata.width!=chain.width||eye.metadata.height!=chain.height||
           (!eye.gpuImage&&(eye.transport!=VRIPC::kCPU||eye.metadata.stride<chain.width*4||
             eye.pixels.size()<std::size_t(eye.metadata.stride)*chain.height)))return false;
    }
    if(!xr.CommitImage(chain,[&](unsigned index){
        auto* target=chain.images[index].texture;
        // Array submissions bypass CommitChain. Keep only the requested
        // projection in the single-slice bridge used by MirrorLayers.
        // Do this before the source leases retire. Never sample a released
        // OpenXR swapchain image or rebuild the headset chains on Ctrl+F10.
        auto* mirror=xr.mirrors.empty()?nullptr:xr.mirrors.front();
        for(unsigned side=0;side<2;++side){
            auto& eye=eyes[side];
            const bool record=mirror&&!mirror->paused&&mirror->eye==side;
            if(eye.gpuImage){
                renderer.context->CopySubresourceRegion(target,side,0,0,0,eye.gpuImage.get(),0,nullptr);
                if(record)renderer.context->CopySubresourceRegion(chain.texture,0,0,0,0,eye.gpuImage.get(),0,nullptr);
                if(eye.gpuLease){eye.gpuLease->used=true;++renderer.gpuDirectUploads;}
            }else if(record){
                renderer.context->UpdateSubresource(chain.texture,0,nullptr,eye.pixels.data(),eye.metadata.stride,0);
                renderer.context->CopySubresourceRegion(target,side,0,0,0,chain.texture,0,nullptr);
            }else renderer.context->UpdateSubresource(target,side,nullptr,eye.pixels.data(),eye.metadata.stride,0);
        }
        return SUCCEEDED(renderer.device->GetDeviceRemovedReason());
    })){renderer.ApiError(xr.error,"OpenXR stereo pair upload");return false;}
    for(auto* mirror:xr.mirrors)if(mirror&&!mirror->paused)mirror->arrayUpdated=true;
    renderer.xrDirectImageWrites+=2;renderer.uploadCalls+=2;
    renderer.uploadTotalUs+=FrameMetrics::Microseconds(start);
    return true;
}
bool RecoverSlowSubmission(Renderer& renderer,bool newPair){
    auto& xr=KL2OpenXR::state;
    if(!newPair||renderer.xrRebuilds||!renderer.DirectOpenXRImage()||xr.slowEnds<8)return false;
    // The previous xrEndFrame has returned. Both replacement sources are
    // present and no images are acquired. Never rebuild on a held frame.
    Log("Repeated slow xrEndFrame. Recreating both eye buffers once on a fresh pair.");
    renderer.CloseChains();++renderer.xrRebuilds;xr.slowEnds=0;return true;
}
#endif

bool MatchingSceneEyes(const CapturedEye (&eyes)[2]){
    const auto& left=eyes[0].metadata;const auto& right=eyes[1].metadata;
    return left.poseValid==VRIPC::kSceneFrame&&right.poseValid==VRIPC::kSceneFrame&&
        eyes[0].transportEpoch==eyes[1].transportEpoch&&eyes[0].transport==eyes[1].transport&&
        !(left.frameId&1)&&(right.frameId&1)&&left.frameId/2==right.frameId/2&&
        left.width==right.width&&left.height==right.height&&left.stride==right.stride&&
        FrameMetrics::TickGap(left.tick,right.tick)<=100&&SharedD3D9::SamePose(left,right);
}

// Meta owns the destination texture after Upload. After the LAST queued
// source read (including explicit capture), release direct source leases now,
// instead of pinning one of only two slots per eye until another pair arrives.
// ImageLease queues its done fence before making the slot reusable.
unsigned ReleaseUploadedSources(CapturedEye (&eyes)[2]){
    // Both copies are already queued on the same immediate context. Keep
    // per-eye completion queries but flush once, on release of the last eye.
    const auto& first=eyes[0].gpuLease;
    const auto& second=eyes[1].gpuLease;
    if(first&&second&&first.use_count()==1&&second.use_count()==1&&first->used&&second->used&&
       first->shared9&&first->shared9==second->shared9&&first->slotIndex!=second->slotIndex)
        first->deferSharedFlush=true;
    unsigned released=0;for(auto& eye:eyes)if(eye.gpuLease){eye.gpuImage.reset();eye.gpuLease.reset();++released;}return released;
}

// Explicit one-shot diagnostic only. Normal GPU transport never maps pixels.
bool SaveEyeBMP(Renderer& renderer,const CapturedEye& eye,const std::wstring& path){
    const auto& m=eye.metadata;if(!VRIPC::ValidImageDimensions(m.width,m.height,eye.gpuImage?VRIPC::kGPU:VRIPC::kCPU))return false;
    std::vector<unsigned char> pixels;
    if(eye.gpuImage){
        D3D11_TEXTURE2D_DESC desc{};eye.gpuImage->GetDesc(&desc);
        if(desc.Width!=m.width||desc.Height!=m.height)return false;
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        GPUFrame::Object<ID3D11Texture2D> staging;GPUFrame::Object<ID3D11Query> event;
        D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
        if(FAILED(renderer.device->CreateTexture2D(&desc,nullptr,staging.Put()))||FAILED(renderer.device->CreateQuery(&query,event.Put())))return false;
        renderer.context->CopyResource(staging.p,eye.gpuImage.get());renderer.context->End(event.p);renderer.context->Flush();
        const DWORD start=GetTickCount();HRESULT ready;
        while((ready=renderer.context->GetData(event.p,nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE&&DWORD(GetTickCount()-start)<1000)Sleep(1);
        if(ready!=S_OK)return false;
        D3D11_MAPPED_SUBRESOURCE mapped{};if(FAILED(renderer.context->Map(staging.p,0,D3D11_MAP_READ,0,&mapped)))return false;
        pixels.resize(std::size_t(m.width)*m.height*4);
        for(unsigned y=0;y<m.height;++y)std::memcpy(pixels.data()+std::size_t(y)*m.width*4,static_cast<unsigned char*>(mapped.pData)+std::size_t(y)*mapped.RowPitch,m.width*4);
        renderer.context->Unmap(staging.p,0);
        // A direct lease exposes native alpha (often zero). Meta's opaque
        // draw sets it to one; diagnostic BMPs must show the same bytes.
        for(std::size_t alpha=3;alpha<pixels.size();alpha+=4)pixels[alpha]=255;
    }else{if(eye.pixels.size()<std::size_t(m.stride)*m.height)return false;pixels=eye.pixels;}
    BITMAPFILEHEADER header{};BITMAPINFOHEADER info{};header.bfType=0x4D42;header.bfOffBits=sizeof(header)+sizeof(info);header.bfSize=header.bfOffBits+static_cast<DWORD>(pixels.size());
    info.biSize=sizeof(info);info.biWidth=m.width;info.biHeight=-static_cast<LONG>(m.height);info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;
    FILE* file=_wfopen(path.c_str(),L"wb");if(!file)return false;
    const bool ok=std::fwrite(&header,1,sizeof(header),file)==sizeof(header)&&std::fwrite(&info,1,sizeof(info),file)==sizeof(info)&&std::fwrite(pixels.data(),1,pixels.size(),file)==pixels.size();
    std::fclose(file);return ok;
}
void MaybeCaptureEyes(Renderer& renderer,const CapturedEye eyes[2],bool stereo,unsigned monoEye){
    // A stale research request must not trigger GPU readback, consume the
    // request file or create screenshots in an installed release.
    if(releaseMode)return;
    // A held compositor layer can outlive its released source. Defer a new
    // capture request until fresh source images are acquired; do not consume
    // the request and misreport this expected lifetime as a failed readback.
    for(unsigned side=0;side<(stereo?2u:1u);++side){const auto& e=eyes[stereo?side:monoEye];
        if(e.transport==VRIPC::kGPU&&!e.gpuImage)return;}
    static DWORD last=0;const DWORD now=GetTickCount();if(last&&DWORD(now-last)<200)return;last=now;
    const auto request=outputDirectory+L"KaneLynch2VR-capture.request";
    if(GetFileAttributesW(request.c_str())==INVALID_FILE_ATTRIBUTES)return;
    if(!DeleteFileW(request.c_str()))return;
    const auto directory=outputDirectory+L"captures";CreateDirectoryW(directory.c_str(),nullptr);
    const auto prefix=L"capture-"+std::to_wstring(now);bool ok=true;
    for(unsigned eye=0;eye<2;++eye)ok=SaveEyeBMP(renderer,eyes[stereo?eye:monoEye],directory+L"\\"+prefix+(eye?L"-right.bmp":L"-left.bmp"))&&ok;
    const auto& left=eyes[stereo?0:monoEye].metadata;const auto& right=eyes[stereo?1:monoEye].metadata;
    const auto report=[&](const std::wstring& path){FILE* f=_wfopen(path.c_str(),L"w");if(!f)return;
        std::fprintf(f,"{\"ok\":%s,\"tick\":%lu,\"stereo\":%s,\"leftFrameId\":%llu,\"rightFrameId\":%llu,\"leftKind\":%u,\"rightKind\":%u,\"gpu\":%s,\"prefix\":\"capture-%lu\"}\n",
            ok?"true":"false",now,stereo?"true":"false",(unsigned long long)left.frameId,(unsigned long long)right.frameId,left.poseValid,right.poseValid,
            eyes[stereo?0:monoEye].gpuImage?"true":"false",now);std::fclose(f);};
    report(directory+L"\\"+prefix+L".json");report(outputDirectory+L"KaneLynch2VR-capture-result.json");
    Log(ok?"Explicit diagnostic eye capture saved (one-shot GPU readback).":"Explicit eye capture failed; see capture result.");
}

bool ValidMetadata(const VRIPC::EyeMetadata& metadata,bool stereo,unsigned transport=VRIPC::kCPU) {
    return MonoFrame::ValidMetadata(metadata,stereo,transport);
}

CPUFrame::Reader cpuPixelReader;
bool ReadEye(const VRIPC::EyeFrame& shared,CapturedEye& eye,DWORD minimumTick,GPUFrame::Consumer* gpu=nullptr,unsigned side=0,
             const CapturedEye* monoCache=nullptr,bool allowGPUScene=true,const std::uint8_t* cpuData=nullptr) {
    auto* sequence=const_cast<volatile LONG*>(&shared.sequence);
    const LONG before=InterlockedCompareExchange(sequence,0,0);
    if(before==0||(before&1)!=0)return false;
    const auto transport=shared.transport,epoch=shared.transportEpoch,slot=shared.gpuSlot;
    if(before==eye.sequence&&epoch==eye.transportEpoch)return false;
    const auto readStart=FrameMetrics::Counter();
    VRIPC::EyeMetadata metadata{};std::memcpy(&metadata,&shared.metadata,sizeof(metadata));
    MemoryBarrier();if(before!=InterlockedCompareExchange(sequence,0,0)||shared.transportEpoch!=epoch)return false;
    if(!ValidMetadata(metadata,false,transport)||static_cast<LONG>(metadata.tick-minimumTick)<0)return false;
    // Complete-pair mode must not pin a lone scene source during UI->scene
    // publication. ReadLatestScenePair can claim only Ready slots; borrowing
    // one eye here would leave it Reading and shrink that eye's ring to one.
    if(!allowGPUScene&&transport==VRIPC::kGPU&&metadata.poseValid==VRIPC::kSceneFrame)return false;
    if(transport==VRIPC::kGPU) {
        ID3D11Texture2D* image=nullptr;std::shared_ptr<GPUFrame::ImageLease> lease;
        // Both UI eyes can refer to one LEFT-ring slot. Reuse a right-first
        // lease rather than trying to reclaim Reading or pinning both slots.
        if(MonoFrame::Kind(metadata.poseValid)&&monoCache&&monoCache->gpuImage&&
           monoCache->transportEpoch==epoch&&monoCache->gpuSlot==slot&&
           !std::memcmp(&monoCache->metadata,&metadata,sizeof(metadata))){
            lease=monoCache->gpuLease;image=monoCache->gpuImage.get();
        }else if(!gpu||!gpu->Read(side,slot,epoch,metadata,image,eye.gpuImage.get(),&lease))return false;
        MemoryBarrier();if(before!=InterlockedCompareExchange(sequence,0,0)||shared.transportEpoch!=epoch)return false;
        if(lease)eye.gpuImage={lease,image};
        else {image->AddRef();eye.gpuImage={image,[](auto* p){p->Release();}};}
        eye.gpuLease=std::move(lease);eye.pixels.clear();
    } else if(transport==VRIPC::kCPU) {
        const std::size_t bytes=static_cast<std::size_t>(metadata.stride)*metadata.height;
        if(!cpuData)return false;
        eye.readScratch.resize(bytes);std::memcpy(eye.readScratch.data(),cpuData,bytes);
        MemoryBarrier();const LONG after=InterlockedCompareExchange(sequence,0,0);
        if(before!=after||(after&1)!=0||shared.transportEpoch!=epoch){++eye.rejectedReads;return false;}
        eye.pixels.swap(eye.readScratch);eye.gpuImage.reset();eye.gpuLease.reset();
    } else return false;
    eye.sequence=before;eye.transportEpoch=epoch;eye.gpuSlot=slot;eye.metadata=metadata;
    eye.transport=transport;
    eye.readTotalUs+=FrameMetrics::Microseconds(readStart);++eye.readCalls;
    eye.sourceRate.Observe(GetTickCount());return true;
}

void ReadEyes(const VRIPC::SharedFrames& shared,CapturedEye (&eyes)[2],DWORD minimumTick,bool (&changed)[2],GPUFrame::Consumer* gpu,bool completePairs=true,bool directShared9Projection=false){
    const auto epoch=shared.eyes[0].transportEpoch;
    const bool wantsCPU=shared.eyes[0].transport==VRIPC::kCPU||shared.eyes[1].transport==VRIPC::kCPU;
    const bool cpuReady=wantsCPU&&cpuPixelReader.Open(shared.gamePid,epoch);
    if(!wantsCPU)cpuPixelReader.Close();
    const auto cpuData=[&](unsigned side)->const std::uint8_t*{
        return cpuReady&&shared.eyes[side].transportEpoch==epoch?cpuPixelReader.shared->pixels[side]:nullptr;
    };
    if(eyes[0].transportEpoch!=epoch){eyes[0]={};eyes[1]={};eyes[0].transportEpoch=eyes[1].transportEpoch=epoch;}
    bool gpuScene=completePairs&&gpu;LONG sequences[2]{};
    for(unsigned side=0;side<2&&gpuScene;++side){const auto& e=shared.eyes[side];
        sequences[side]=InterlockedCompareExchange(const_cast<volatile LONG*>(&e.sequence),0,0);
        const auto transport=e.transport,kind=e.metadata.poseValid,eyeEpoch=e.transportEpoch;MemoryBarrier();
        gpuScene=sequences[side]&&!(sequences[side]&1)&&transport==VRIPC::kGPU&&kind==VRIPC::kSceneFrame&&eyeEpoch==epoch&&
            sequences[side]==InterlockedCompareExchange(const_cast<volatile LONG*>(&e.sequence),0,0);
    }
    if(gpuScene){
        changed[0]=changed[1]=false;VRIPC::EyeMetadata metadata[2]{};ID3D11Texture2D* images[2]{};
        std::shared_ptr<GPUFrame::ImageLease> leases[2];ID3D11Texture2D* preserve[2]={eyes[0].gpuImage.get(),eyes[1].gpuImage.get()};
        const auto after=eyes[1].metadata.poseValid==VRIPC::kSceneFrame?eyes[1].metadata.frameId:0;
        const auto begin=FrameMetrics::Counter();
        if(!gpu->ReadLatestScenePair(after,minimumTick,epoch,metadata,images,leases,preserve,directShared9Projection))return;
        for(unsigned side=0;side<2;++side){const auto& e=shared.eyes[side];
            // A newly published UI frame/Reset wins over an older scene pair.
            const auto before=InterlockedCompareExchange(const_cast<volatile LONG*>(&e.sequence),0,0);
            const auto eyeEpoch=e.transportEpoch,transport=e.transport,kind=e.metadata.poseValid;MemoryBarrier();
            if(!before||(before&1)||before!=InterlockedCompareExchange(const_cast<volatile LONG*>(&e.sequence),0,0)||
                eyeEpoch!=epoch||transport!=VRIPC::kGPU||kind!=VRIPC::kSceneFrame||!ValidMetadata(metadata[side],true,VRIPC::kGPU))return;
        }
        for(unsigned side=0;side<2;++side){auto& eye=eyes[side];
            if(leases[side])eye.gpuImage={leases[side],images[side]};
            else {images[side]->AddRef();eye.gpuImage={images[side],[](auto* p){p->Release();}};}
            eye.gpuLease=std::move(leases[side]);eye.pixels.clear();eye.metadata=metadata[side];eye.transportEpoch=epoch;
            eye.transport=VRIPC::kGPU;
            eye.sequence=static_cast<LONG>((static_cast<unsigned>(eye.sequence)+2)&0x7fffffff);if(!eye.sequence)eye.sequence=2;
            eye.sourceRate.Observe(GetTickCount());eye.readTotalUs+=FrameMetrics::Microseconds(begin);++eye.readCalls;changed[side]=true;
        }
        return;
    }
    VRIPC::EyeMetadata announced{};
    const unsigned monoSlots=gpu&&gpu->shared9.Active()?SharedD3D9::PerEye:2u;
    if(gpu&&GPUFrame::ReadPanelAnnouncement(shared,gpu->pid,epoch,announced,monoSlots)){
        changed[0]=changed[1]=false;
        VRIPC::EyeMetadata metadata{};ID3D11Texture2D* image=nullptr;std::shared_ptr<GPUFrame::ImageLease> lease;unsigned slot=0;
        const auto after=eyes[0].metadata.poseValid==announced.poseValid?eyes[0].metadata.frameId:0;
        DWORD monoMinimum=minimumTick;
        if(eyes[0].metadata.poseValid!=announced.poseValid)for(const auto& old:eyes)
            if(old.sequence&&static_cast<LONG>(old.metadata.tick-monoMinimum)>0)monoMinimum=old.metadata.tick;
        const auto begin=FrameMetrics::Counter();
        if(gpu->ReadLatestPanel(after,monoMinimum,epoch,announced,metadata,image,lease,eyes[0].gpuImage.get(),&slot)){
            VRIPC::EyeMetadata current{};
            // Recheck published kind/epoch/producer after claiming the slot.
            // Destroying an unused direct lease returns it to Ready safely.
            if(!GPUFrame::ReadPanelAnnouncement(shared,gpu->pid,epoch,current,monoSlots)||
               !GPUFrame::PanelWithinAnnouncement(metadata,current))return;
            auto& eye=eyes[0];
            if(lease)eye.gpuImage={lease,image};
            else{image->AddRef();eye.gpuImage={image,[](auto* p){p->Release();}};}
            eye.gpuLease=std::move(lease);eye.pixels.clear();eye.metadata=metadata;eye.transportEpoch=epoch;eye.gpuSlot=slot;
            eye.transport=VRIPC::kGPU;
            eye.sequence=static_cast<LONG>((static_cast<unsigned>(eye.sequence)+2)&0x7fffffff);if(!eye.sequence)eye.sequence=2;
            eye.sourceRate.Observe(GetTickCount());eye.readTotalUs+=FrameMetrics::Microseconds(begin);++eye.readCalls;
            eyes[1].gpuImage.reset();eyes[1].gpuLease.reset();eyes[1].sequence=0;
            changed[0]=true;changed[1]=false;return;
        }
    }
    changed[0]=ReadEye(shared.eyes[0],eyes[0],minimumTick,gpu,0,&eyes[1],!completePairs,cpuData(0));changed[1]=false;
    const auto& right=shared.eyes[1];
    const LONG sequence=InterlockedCompareExchange(const_cast<volatile LONG*>(&right.sequence),0,0);
    VRIPC::EyeMetadata metadata{};std::memcpy(&metadata,&right.metadata,sizeof(metadata));
    const auto rightEpoch=right.transportEpoch;
    MemoryBarrier();
    const bool duplicate=sequence&&!(sequence&1)&&eyes[0].sequence&&MonoFrame::Kind(metadata.poseValid)&&
        rightEpoch==eyes[0].transportEpoch&&!std::memcmp(&metadata,&eyes[0].metadata,sizeof(metadata))&&
        sequence==InterlockedCompareExchange(const_cast<volatile LONG*>(&right.sequence),0,0)&&right.transportEpoch==rightEpoch;
    if(duplicate){
        // The already committed Meta texture survives; omitted source leases
        // must not keep a second left-ring slot in Reading indefinitely.
        eyes[1].gpuImage.reset();eyes[1].gpuLease.reset();eyes[1].sequence=0;
    }else changed[1]=ReadEye(right,eyes[1],minimumTick,gpu,1,nullptr,!completePairs,cpuData(1));
    MemoryBarrier();
    if(shared.eyes[0].transportEpoch!=epoch){changed[0]=changed[1]=false;eyes[0].sequence=eyes[1].sequence=0;}
}

ovrPosef EyePose(const VRIPC::EyeMetadata& frame,const ovrVector3f& offset) {
    ovrPosef pose{{frame.headOrientation[0],frame.headOrientation[1],frame.headOrientation[2],frame.headOrientation[3]},
        {frame.headPosition[0],frame.headPosition[1],frame.headPosition[2]}};
    const auto rotated=Rotate(pose.Orientation,offset);
    pose.Position.x+=rotated.x;pose.Position.y+=rotated.y;pose.Position.z+=rotated.z;return pose;
}

// ---- Touch controller to keyboard/mouse translation (SendInput) ----
struct Controls : ControllerInput::Settings {
    bool inventoryHaptics=true;
    bool enabled=true;
    bool nativeMenus=true;
    // A controller action may restore the game window's focus; K&L stops
    // rendering entirely while unfocused, so this matters more than in most.
    bool focusOnAction=true;
};

bool SendKey(WORD vk,bool down) {
    INPUT input{};input.type=INPUT_KEYBOARD;input.ki.wVk=vk;
    // Old DirectInput titles read scancodes and ignore virtual-key events
    // (Kane & Lynch imports DINPUT8.dll like the Hitman titles).
    const UINT scan=MapVirtualKeyW(vk,MAPVK_VK_TO_VSC_EX);
    if(scan) {
        input.ki.wVk=0;input.ki.wScan=static_cast<WORD>(scan&0xff);
        input.ki.dwFlags|=KEYEVENTF_SCANCODE;
        if((scan&0xff00)==0xe000)input.ki.dwFlags|=KEYEVENTF_EXTENDEDKEY;
    }
    if(!down)input.ki.dwFlags|=KEYEVENTF_KEYUP;
    return SendInput(1,&input,sizeof(INPUT))==1;
}
bool SendMouseButton(DWORD downFlag,DWORD upFlag,bool down) {
    INPUT input{};input.type=INPUT_MOUSE;
    input.mi.dwFlags=down?downFlag:upFlag;
    return SendInput(1,&input,sizeof(INPUT))==1;
}

bool ReadMovementYaw(VRIPC::SharedFrames* shared,DWORD now,float& yaw) {
    const LONG before=InterlockedCompareExchange(&shared->movementSequence,0,0);
    if(before==0||(before&1)!=0)return false;
    const DWORD tick=static_cast<DWORD>(InterlockedCompareExchange(&shared->movementTick,0,0));
    const float value=shared->movementYaw;
    MemoryBarrier();
    const LONG after=InterlockedCompareExchange(&shared->movementSequence,0,0);
    if(before!=after||(after&1)!=0||tick==0||now-tick>250||!std::isfinite(value))return false;
    yaw=value;return true;
}
// Same existing gameplay mailbox/seqlock, with its tick retained for native
// crouch acknowledgement. No IPC field or layout change.
bool ReadControlGameplay(VRIPC::SharedFrames* shared,DWORD now,LONG& flags,DWORD& tick){
    const auto before=InterlockedCompareExchange(&shared->gameplaySequence,0,0);
    const auto sampledTick=static_cast<DWORD>(shared->gameplayTick);const auto sampledFlags=shared->gameplayFlags;MemoryBarrier();
    if(shared->version!=VRIPC::kVersion||!before||(before&1)||!sampledTick||
       static_cast<LONG>(now-sampledTick)<0||now-sampledTick>=250||
       before!=InterlockedCompareExchange(&shared->gameplaySequence,0,0))return false;
    flags=sampledFlags;tick=sampledTick;return true;
}

struct GameWindowSearch {
    DWORD pid=0;
    HWND window=nullptr;
    std::uint64_t area=0;
    unsigned priority=0;
};
BOOL CALLBACK FindGameWindow(HWND window,LPARAM argument) {
    auto& search=*reinterpret_cast<GameWindowSearch*>(argument);
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    if(pid!=search.pid||!IsWindowVisible(window)||GetWindow(window,GW_OWNER)!=nullptr||
       (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)!=0)return TRUE;
    RECT client{};
    if(!GetClientRect(window,&client))return TRUE;
    const auto width=std::max<LONG>(0,client.right-client.left),height=std::max<LONG>(0,client.bottom-client.top);
    const auto area=static_cast<std::uint64_t>(width)*height;
    if(!area)return TRUE;
    // KL2 may cover secondary monitors with an additional black window.
    // Its area can exceed the actual game; identify the game before using area.
    wchar_t className[128]{},title[256]{};
    GetClassNameW(window,className,128);GetWindowTextW(window,title,256);
    const unsigned priority=(_wcsicmp(className,L"kaneandlynch")==0?2u:0u)+
        (_wcsicmp(title,L"Kane & Lynch 2 - Dog Days")==0?1u:0u);
    if(priority>search.priority||(priority==search.priority&&area>search.area)) {
        search.window=window;search.area=area;search.priority=priority;
    }
    return TRUE;
}
bool FocusGameWindow(DWORD gamePid) {
    GameWindowSearch search;search.pid=gamePid;
    EnumWindows(&FindGameWindow,reinterpret_cast<LPARAM>(&search));
    if(!search.window)return false;
    // Create the host thread's message queue before attaching input queues.
    // No keyboard or mouse events are synthesized to bypass foreground rules.
    MSG message{};PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE);
    const DWORD thread=GetCurrentThreadId();
    const DWORD foregroundThread=GetWindowThreadProcessId(GetForegroundWindow(),nullptr);
    const DWORD gameThread=GetWindowThreadProcessId(search.window,nullptr);
    const bool attachedForeground=foregroundThread&&foregroundThread!=thread&&
        AttachThreadInput(thread,foregroundThread,TRUE)!=FALSE;
    const bool attachedGame=gameThread&&gameThread!=thread&&gameThread!=foregroundThread&&
        AttachThreadInput(thread,gameThread,TRUE)!=FALSE;
    if(IsIconic(search.window))ShowWindow(search.window,SW_RESTORE);
    BringWindowToTop(search.window);
    SetForegroundWindow(search.window);
    SetActiveWindow(search.window);
    SetFocus(search.window);
    if(attachedGame)AttachThreadInput(thread,gameThread,FALSE);
    if(attachedForeground)AttachThreadInput(thread,foregroundThread,FALSE);
    return GetForegroundWindow()==search.window;
}

class TouchInput {
    InventoryFeedback::Reader feedback_;
    // Hold Y now reveals HUD only. Keep the goal steering implementation
    // below disabled for a possible later opt-in, in both host variants.
#if 0
    DWORD pointTurnTick_=0;
#endif
public:
    ~TouchInput(){ReleaseAll();}
    void Poll(const Renderer& renderer,const Controls& controls,DWORD now,
              Source& source,ControllerInput::Context context,const ovrSessionStatus& status) {
        DWORD foregroundPid=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
        const bool active=controls.enabled&&renderer.getInput&&
            status.IsVisible&&status.HmdPresent&&status.HmdMounted;
        if(!active){if(source.shared)VRIPC::PublishHudIntent(*source.shared,false,now);Suspend();focusActivity_=false;lastPoll=now;return;}
        if(lastPoll&&now-lastPoll<3)return;
        lastPoll=now;
        // The installed runtime may append fields beyond SDK 1.10.
        struct Storage{ovrInputState value;unsigned char extra[64];} storage{};
        if(OVR_FAILURE(renderer.getInput(renderer.session,ovrControllerType_Touch,&storage.value))){if(source.shared)VRIPC::PublishHudIntent(*source.shared,false,now);Suspend();focusActivity_=false;return;}
        const ovrInputState& input=storage.value;
        const unsigned connected=input.ControllerType&ovrControllerType_Touch;
        if(!connected){if(source.shared)VRIPC::PublishHudIntent(*source.shared,false,now);Suspend();focusActivity_=false;return;}
        ControllerInput::Input sample{};
        for(unsigned hand=0;hand<2;++hand) {
            if((connected&(1u<<hand))==0)continue;
            const float x=input.Thumbstick[hand].x,y=input.Thumbstick[hand].y;
            const float trigger=input.IndexTrigger[hand],grip=input.HandTrigger[hand];
            if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(trigger)||!std::isfinite(grip)||
                std::fabs(x)>1.01f||std::fabs(y)>1.01f||trigger<-.01f||trigger>1.01f||grip<-.01f||grip>1.01f) {
                if(source.shared)VRIPC::PublishHudIntent(*source.shared,false,now);Suspend();focusActivity_=false;return;
            }
            if(hand==ovrHand_Left) {
                sample.leftX=x;sample.leftY=y;sample.leftTrigger=trigger;sample.leftGrip=grip;
                if(input.Buttons&ovrButton_X)sample.buttons|=ControllerInput::X;
                if(input.Buttons&ovrButton_Y)sample.buttons|=ControllerInput::Y;
                if(input.Buttons&ovrButton_LThumb)sample.buttons|=ControllerInput::LThumb;
                if(input.Buttons&ovrButton_Enter)sample.buttons|=ControllerInput::Menu;
            } else {
                sample.rightX=x;sample.rightY=y;sample.rightTrigger=trigger;sample.rightGrip=grip;
                if(input.Buttons&ovrButton_A)sample.buttons|=ControllerInput::A;
                if(input.Buttons&ovrButton_B)sample.buttons|=ControllerInput::B;
                if(input.Buttons&ovrButton_RThumb)sample.buttons|=ControllerInput::RThumb;
            }
        }
        const bool activity=sample.buttons||std::hypot(sample.leftX,sample.leftY)>controls.deadzone||
            std::hypot(sample.rightX,sample.rightY)>controls.deadzone||
            sample.leftTrigger>controls.trigger||sample.rightTrigger>controls.trigger||
            sample.leftGrip>controls.trigger||sample.rightGrip>controls.trigger;
        const bool focusAction=activity&&!focusActivity_;
        focusActivity_=activity;
        if(foregroundPid!=source.pid) {
            if(source.shared)VRIPC::PublishHudIntent(*source.shared,false,now);
            // A controller action may recover the game's window after Dash or
            // the desktop took focus. Consume the whole first action, so it
            // cannot also become fire/confirm when the window becomes active.
            Suspend();
            if(controls.focusOnAction&&focusAction&&(!lastFocusAttempt_||now-lastFocusAttempt_>=1000)) {
                lastFocusAttempt_=now;
                if(FocusGameWindow(source.pid))Log("Game focus restored by controller activity; release controls before playing.");
            }
            return;
        }
        if(context==ControllerInput::Context::Suspended){if(source.shared)VRIPC::PublishHudIntent(*source.shared,false,now);Suspend();return;}
        const auto nativeMenuTick=static_cast<DWORD>(InterlockedCompareExchange(&source.shared->nativeMenuReadyTick,0,0));
        const bool nativeMenuObserved=nativeMenuTick&&now-nativeMenuTick<=250;
        const bool nativeMenuReady=controls.nativeMenus&&nativeMenuObserved;
        if(nativeMenuReady)context=ControllerInput::Context::Menu;
        if(connected!=controllerMask||context!=previousContext) {
            ReleaseAll();mapper.Reset();controllerMask=connected;previousContext=context;
        }
        sample.movementYawValid=ReadMovementYaw(source.shared,now,sample.movementYaw);
        LONG stateFlags=0;DWORD stateTick=0;
        // A missed seqlock read may not reactivate the legacy E/Q mapper.
        sample.physicalInventory=physicalInventory_;
        if(ReadControlGameplay(source.shared,now,stateFlags,stateTick)){
            sample.coverKnown=(stateFlags&1)!=0;sample.covered=(stateFlags&2)!=0;sample.weaponLeft=(stateFlags&4)!=0;
            sample.stanceKnown=(stateFlags&32)!=0;sample.nativeCrouched=(stateFlags&64)!=0;
            sample.humanShield=(stateFlags&8)!=0;sample.sniperAim=(stateFlags&16)!=0&&!nativeMenuObserved;
            sample.pickupMask=(stateFlags>>7)&3;
            physicalInventory_=sample.physicalInventory=(stateFlags&VRIPC::kPhysicalInventory)!=0;
            sample.heldWeapons=(stateFlags>>VRIPC::kHeldShift)&3;
            sample.carryingProp=sample.physicalInventory&&(stateFlags&VRIPC::kCarryingProp)!=0;
            sample.manualEject=sample.physicalInventory&&(stateFlags&VRIPC::kManualEject)!=0;
            if(sample.physicalInventory)sample.pickupMask=0;
            sample.weaponPrompt=(stateFlags&VRIPC::kWeaponPrompt)!=0;
            sample.propUse=(stateFlags&VRIPC::kPropUse)!=0&&now-stateTick<100;
            if (controls.inventoryHaptics && sample.physicalInventory && !sample.humanShield &&
                context==ControllerInput::Context::Game && now-stateTick<=100) {
                feedback_.Update(stateFlags,now,connected,[&](unsigned hand, InventoryFeedback::Pulse pulse){
                    renderer.InventoryTap(hand,pulse);
                });
            } else feedback_={};
            sample.recoveryKey=(stateFlags&1536)==512?'C':(stateFlags&1536)==1024?'E':0;
            sample.vaultAction=(stateFlags&2048)!=0;
            sample.nativeTraversal=(stateFlags&4096)!=0;
            sample.escapePrompts=(stateFlags>>VRIPC::kEscapePromptShift)&NativeArcadeEscapeKL2::Mask;
        }
        auto desired=mapper.Step(sample,controls,context,now);
        if(controls.kaneLynch2){
            const bool allowed=context==ControllerInput::Context::Game&&!desired.recenter&&
                !(sample.coverKnown&&sample.covered)&&!sample.humanShield&&!sample.nativeTraversal&&
                !desired.coverBusy&&!desired.keys['C']&&!desired.keys['E']&&!desired.keys['F']&&!desired.keys['Q']&&!desired.keys['R'];
            const bool target=desired.keys[ControllerInput::Control];
            desired.keys[ControllerInput::Control]=crouch_.Step(desired.crouchIntentOwned,allowed,
                target,{sample.stanceKnown&&sample.coverKnown,sample.nativeCrouched,stateTick},now);
            // Fresh stand feedback can arrive before Ctrl's60ms minimum
            // pulse ends. Complete that pulse before ever pressing Shift.
            if(desired.keys[ControllerInput::Control])desired.keys[ControllerInput::Shift]=false;
            if(crouchAttemptsLogged_!=crouch_.Attempts()||crouchUnackedLogged_!=crouch_.Unacknowledged()){
                crouchAttemptsLogged_=crouch_.Attempts();crouchUnackedLogged_=crouch_.Unacknowledged();
                char message[240];std::snprintf(message,sizeof(message),
                    "Native crouch tick=%lu desired=%u known=%u native=%u feedbackTick=%lu attempts=%u unacknowledged=%u.",
                    now,unsigned(target),unsigned(sample.stanceKnown&&sample.coverKnown),unsigned(sample.nativeCrouched),
                    stateTick,crouchAttemptsLogged_,crouchUnackedLogged_);Log(message);
            }
        }else crouch_.Reset();
        const unsigned controlMask=(sample.buttons&(ControllerInput::A|ControllerInput::B))|
            (unsigned(desired.sprintRequested)<<2)|(unsigned(desired.keys[ControllerInput::Shift])<<3)|
            (unsigned(desired.keys['C'])<<4)|(unsigned(desired.keys[ControllerInput::Control])<<5)|
            (unsigned(desired.keys[ControllerInput::CapsLock])<<6)|(unsigned(desired.coverBusy)<<7)|
            (unsigned(sample.stanceKnown)<<8)|(unsigned(sample.nativeCrouched)<<9)|
            (unsigned(sample.coverKnown)<<10)|(unsigned(sample.covered)<<11);
        if(controlMask!=controlMaskLogged_&&(!controlLogTick_||now-controlLogTick_>=100)){
            char message[320];std::snprintf(message,sizeof(message),
                "Movement controls tick=%lu mask=%u buttons=%u context=%u sprintRequest=%u shift=%u ctrl=%u C=%u walk=%u coverBusy=%u stanceKnown=%u crouched=%u coverKnown=%u covered=%u feedbackTick=%lu.",
                now,controlMask,sample.buttons,unsigned(context),unsigned(desired.sprintRequested),unsigned(desired.keys[ControllerInput::Shift]),
                unsigned(desired.keys[ControllerInput::Control]),unsigned(desired.keys['C']),unsigned(desired.keys[ControllerInput::CapsLock]),
                unsigned(desired.coverBusy),unsigned(sample.stanceKnown),unsigned(sample.nativeCrouched),unsigned(sample.coverKnown),unsigned(sample.covered),stateTick);
            Log(message);controlMaskLogged_=controlMask;controlLogTick_=now;
        }
        if(source.shared)VRIPC::PublishHudIntent(*source.shared,context==ControllerInput::Context::Game&&desired.gameplayHud,now,
            context==ControllerInput::Context::Game&&desired.secondaryFire,
            context==ControllerInput::Context::Game?desired.pickupHand:2,
            context==ControllerInput::Context::Game&&desired.vaultRequested,desired.escapeActions,
            context==ControllerInput::Context::Game&&desired.recoveryRequested,
            context==ControllerInput::Context::Game?desired.ejectHand:2);
        if(context==ControllerInput::Context::Menu&&nativeMenuReady) {
            const unsigned command=menuEdges_.Step(desired);
            if(command&&InterlockedCompareExchange(&source.shared->menuCommandSequence,0,0)==
                        InterlockedCompareExchange(&source.shared->menuCommandAck,0,0)) {
                InterlockedIncrement(&source.shared->menuCommandSequence);
                InterlockedExchange(&source.shared->menuCommand,static_cast<LONG>(command));
                InterlockedExchange(&source.shared->menuCommandTick,static_cast<LONG>(now));
                MemoryBarrier();InterlockedIncrement(&source.shared->menuCommandSequence);
            }
            for(unsigned key:{ControllerInput::Up,ControllerInput::Down,ControllerInput::Left,ControllerInput::Right,
                              ControllerInput::Enter,ControllerInput::Escape,ControllerInput::Home})desired.keys[key]=false;
        } else menuEdges_.Reset();
#if 0 // HUD-only Hold Y: do not move the camera towards the point of interest.
        const DWORD pointElapsed=pointTurnTick_?now-pointTurnTick_:0;pointTurnTick_=now;
        float pointBearing=0;
        if(context==ControllerInput::Context::Game&&desired.gameplayHud&&sample.movementYawValid&&
           std::fabs(sample.rightX)<=controls.deadzone&&source.shared&&VRIPC::ReadPointOfInterestYaw(*source.shared,now,pointBearing))
            desired.turnYawDelta+=ControllerInput::PointOfInterestTurn(pointBearing,pointElapsed);
#endif
        if(sample.movementYawValid&&std::isfinite(desired.turnYawDelta)&&desired.turnYawDelta!=0)
            source.turnYaw=std::remainder(source.turnYaw+desired.turnYawDelta,6.2831853072f);
        if(desired.recenter) {
            InterlockedExchange(&source.shared->recenterRequest,1);
            Log("VR head/hand/body origin calibration requested after holding right stick.");
        }
        mouseX+=desired.mouseX;mouseY+=desired.mouseY;
        if(std::fabs(mouseX)>=1.f||std::fabs(mouseY)>=1.f) {
            INPUT move{};move.type=INPUT_MOUSE;move.mi.dwFlags=MOUSEEVENTF_MOVE;
            move.mi.dx=static_cast<LONG>(std::lround(mouseX));
            move.mi.dy=static_cast<LONG>(std::lround(mouseY));
            if(SendInput(1,&move,sizeof(INPUT))==1) {
                mouseX-=std::lround(mouseX);mouseY-=std::lround(mouseY);
            } else mouseX=mouseY=0;
        }
        // Release old modifiers before pressing new ones. Numeric VK order
        // otherwise sends Shift-down before Ctrl/CapsLock-up on A transitions.
        for(unsigned vk=0;vk<keys.size();++vk)if(!desired.keys[vk])Key(static_cast<WORD>(vk),false);
        for(unsigned vk=0;vk<keys.size();++vk)if(desired.keys[vk])Key(static_cast<WORD>(vk),true);
        Mouse(false,desired.leftMouse);Mouse(true,desired.rightMouse);
    }
private:
    void Suspend() {
        ReleaseAll();mapper.Reset();controllerMask=0;previousContext=ControllerInput::Context::Suspended;
    }
    void ReleaseAll() {
        feedback_={};
        menuEdges_.Reset();
        crouch_.Reset();
        for(unsigned vk=0;vk<keys.size();++vk)Key(static_cast<WORD>(vk),false);
        Mouse(false,false);Mouse(true,false);mouseX=mouseY=0;
        // Undo our own odd number of lock toggles, preserving user lock state.
        if(capsParity_&&SendKey(VK_CAPITAL,true)) {
            SendKey(VK_CAPITAL,false);capsParity_=false;
        }
    }
    void Key(WORD vk,bool down) {
        const auto slot=static_cast<unsigned>(vk&0xff);
        if(slot<keys.size()&&keys[slot]==down)return;
        if(SendKey(vk,down)&&slot<keys.size()) {
            keys[slot]=down;if(vk==VK_CAPITAL&&down)capsParity_=!capsParity_;
        }
    }
    void Mouse(bool right,bool active) {
        bool& previous=mouseButtons[right?1:0];
        if(previous==active)return;
        const DWORD down=right?MOUSEEVENTF_RIGHTDOWN:MOUSEEVENTF_LEFTDOWN;
        const DWORD up=right?MOUSEEVENTF_RIGHTUP:MOUSEEVENTF_LEFTUP;
        if(SendMouseButton(down,up,active))previous=active;
    }
    ControllerInput::Mapper mapper;
    ControllerInput::NativeMenuEdges menuEdges_;
    NativeCrouchInput::Adapter crouch_;
    std::uint32_t crouchAttemptsLogged_=0,crouchUnackedLogged_=0;
    unsigned controlMaskLogged_=~0u;DWORD controlLogTick_=0;
    ControllerInput::Context previousContext=ControllerInput::Context::Suspended;
    bool physicalInventory_=false;
    unsigned controllerMask=0;
    bool focusActivity_=false;
    bool capsParity_=false;
    DWORD lastFocusAttempt_=0;
    DWORD lastPoll=0;
    float mouseX=0,mouseY=0;
    bool mouseButtons[2]{};
    std::array<bool,256>keys{};
};

void WriteStatus(const Renderer& renderer,const Source* source,const ovrSessionStatus& sessionStatus,
    const CapturedEye* eyes,const char* phase) {
    if(!statusLogging)return;
    const auto live=outputDirectory+L"KaneLynch2VRHost-status.json";
    const auto liveTemporary=outputDirectory+L"KaneLynch2VRHost-status-"+std::to_wstring(GetCurrentProcessId())+L".tmp";
    const auto archived=diagnosticSession.Path(L"KaneLynch2VRHost-status.json");
    const auto temporary=diagnosticSession.Ready()?diagnosticSession.Path(L"KaneLynch2VRHost-status.tmp"):liveTemporary;
    FILE* status=_wfopen(temporary.c_str(),L"wb");
    if(!status){diagnosticSession.Error("Cannot open host status output");return;}
    std::fprintf(status,"{\"backend\":\"%s\",",kBackend);
    const DWORD now=GetTickCount();
    const unsigned ageLeft=eyes&&eyes[0].uploaded?now-eyes[0].metadata.tick:0;
    const unsigned ageRight=eyes&&eyes[1].uploaded?now-eyes[1].metadata.tick:0;
    float movementYaw=0;
    const bool movementYawValid=source&&source->shared&&ReadMovementYaw(source->shared,now,movementYaw);
    const bool ready=source&&source->shared?InterlockedCompareExchange(&source->shared->hostReady,0,0)!=0:
        renderer.session&&renderer.device&&std::strstr(phase,"finished")==nullptr&&std::strstr(phase,"error")==nullptr;
#ifdef KL2_OPENXR_HOST
    const auto& xrTiming=KL2OpenXR::state;
    std::fprintf(status,"\n  \"xrStereoArray\":%s,\"xrRebuilds\":%u,\"xrWaitMs\":%.3f,\"xrBeginMs\":%.3f,\"xrImageWaitMs\":%.3f,\"xrEndMs\":%.3f,"
        "\"xrWaitPeakMs\":%.3f,\"xrBeginPeakMs\":%.3f,\"xrImageWaitPeakMs\":%.3f,\"xrEndPeakMs\":%.3f,",
        renderer.stereoArray?"true":"false",renderer.xrRebuilds,xrTiming.waitTime.last*.001,xrTiming.beginTime.last*.001,
        xrTiming.imageTime.last*.001,xrTiming.endTime.last*.001,xrTiming.waitTime.peak*.001,xrTiming.beginTime.peak*.001,
        xrTiming.imageTime.peak*.001,xrTiming.endTime.peak*.001);
#endif
    std::fprintf(status,"\n  \"gpuDirectUploads\":%llu,\"gpuUploadFallbacks\":%llu,\"xrDirectImageWrites\":%llu,\"newScenePairs\":%llu,\"newScenePairHz\":%.2f,\n",
        static_cast<unsigned long long>(renderer.gpuDirectUploads),static_cast<unsigned long long>(renderer.gpuUploadFallbacks),
        static_cast<unsigned long long>(renderer.xrDirectImageWrites),static_cast<unsigned long long>(renderer.newScenePairs),renderer.pairRate.Hz(now));
    std::fprintf(status,"\"panelConfiguredWidthMetres\":%.4f,\"panelConfiguredDistanceMetres\":%.4f,"
        "\"panelRenderedSizeMetres\":[%.4f,%.4f],\"panelRenderedDistanceMetres\":%.4f,"
        "\"panelViewport\":[%d,%d],\n",renderer.panelWidth,renderer.panelDistance,
        renderer.quad.QuadSize.x,renderer.quad.QuadSize.y,-renderer.quad.QuadPoseCenter.Position.z,
        renderer.quad.Viewport.Size.w,renderer.quad.Viewport.Size.h);
    std::fprintf(status,"\"sceneLayerFov\":[[%.6f,%.6f,%.6f,%.6f],[%.6f,%.6f,%.6f,%.6f]],\n",
        renderer.layer.Fov[0].LeftTan,renderer.layer.Fov[0].RightTan,renderer.layer.Fov[0].UpTan,renderer.layer.Fov[0].DownTan,
        renderer.layer.Fov[1].LeftTan,renderer.layer.Fov[1].RightTan,renderer.layer.Fov[1].UpTan,renderer.layer.Fov[1].DownTan);
    if(source)std::fprintf(status,"\"handsChannelReady\":%s,\"handsTick\":%u,\"handsPresent\":%u,\"handsMounted\":%u,\"handsHeadFlags\":%u,\"handsFlags\":[%u,%u],\"handsInputResult\":%d,\"handsControllerType\":%u,\n",
        source->hands.Ready()?"true":"false",source->lastHands.tick,source->lastHands.present,source->lastHands.mounted,
        source->lastHands.head.flags,source->lastHands.hands[0].flags,source->lastHands.hands[1].flags,int(source->handsInputResult),source->handsControllerType);
    std::fprintf(status,"  \"recommendedEyeSize\":[[%d,%d],[%d,%d]],\"hmdPanelSize\":[%d,%d],\n",
        renderer.recommendedSize[0].w,renderer.recommendedSize[0].h,renderer.recommendedSize[1].w,renderer.recommendedSize[1].h,
        renderer.hmd.Resolution.w,renderer.hmd.Resolution.h);
    std::fprintf(status,"  \"gpuCompletePairs\":%s,\"gpuScenePairsRead\":%llu,\n",renderer.gpuCompletePairs?"true":"false",static_cast<unsigned long long>(renderer.gpuScenePairsRead));
    std::fprintf(status,"  \"gpuPanelFramesRead\":%llu,\"gpuPanelOlderFramesRead\":%llu,\n",
        static_cast<unsigned long long>(renderer.gpuPanelFramesRead),static_cast<unsigned long long>(renderer.gpuPanelOlderFramesRead));
    std::fprintf(status,"  \"releaseUploadedSources\":%s,\"gpuSourceLeasesReleased\":%llu,\n",renderer.releaseUploadedSources?"true":"false",static_cast<unsigned long long>(renderer.gpuSourceLeasesReleased));
    std::fprintf(status,"  \"version\":\"0.7.3-kane-lynch2-vr-host\",\"hostPid\":%lu,\"gamePid\":%lu,\"phase\":\"%s\",\n"
        "  \"hostReady\":%s,\"hmdPresent\":%s,\"hmdMounted\":%s,\"visible\":%s,\n"
        "  \"framesSubmitted\":%llu,\"submitResult\":%d,\"error\":%d,\n"
        "  \"sourceWidth\":%u,\"sourceHeight\":%u,\"leftFrameAgeMs\":%u,\"rightFrameAgeMs\":%u,\"renderMode\":\"%s\",\"inputContext\":%ld,\n"
        "  \"movementYawValid\":%s,\"movementYawDeg\":%.2f,\"virtualTurnYawDeg\":%.2f,\n"
        "  \"transport\":\"%s\",\"gpuReason\":\"%s\",\"gpuCopies\":%llu,\"gpuBytesAvoided\":%llu,\"runtimeRefreshHz\":%.2f,\"hostSubmitHz\":%.2f,"
        "\"observedLeftHz\":%.2f,\"observedRightHz\":%.2f,\n"
        "  \"leftFrameId\":%llu,\"rightFrameId\":%llu,\"leftPoseValid\":%u,\"rightPoseValid\":%u,"
        "\"stereoPairAvailable\":%s,\n"
        "  \"ipcReadCpuMeanMs\":%.3f,\"uploadCpuMeanMs\":%.3f,\"submitCpuMeanMs\":%.3f,\"ipcRejectedReads\":%llu\n}\n",
        GetCurrentProcessId(),source?source->pid:0,phase,ready?"true":"false",
        sessionStatus.HmdPresent?"true":"false",sessionStatus.HmdMounted?"true":"false",sessionStatus.IsVisible?"true":"false",
        renderer.submitted,renderer.lastSubmit,renderer.error,renderer.width,renderer.height,ageLeft,ageRight,renderer.renderMode,
        source&&source->shared?InterlockedCompareExchange(&source->shared->inputContext,0,0):0,
        movementYawValid?"true":"false",movementYawValid?movementYaw*57.2957795f:0,
        source?source->turnYaw*57.2957795f:0,
        renderer.gpuActive?"gpu_shared_nt_fences":"cpu_shared_memory",renderer.gpuReason,
        static_cast<unsigned long long>(renderer.gpuCopies),static_cast<unsigned long long>(renderer.gpuBytesAvoided),
        renderer.hmd.DisplayRefreshRate,renderer.submitRate.Hz(now),
        eyes?eyes[0].sourceRate.Hz(now):0,eyes?eyes[1].sourceRate.Hz(now):0,
        static_cast<unsigned long long>(eyes?eyes[0].metadata.frameId:0),
        static_cast<unsigned long long>(eyes?eyes[1].metadata.frameId:0),
        eyes?eyes[0].metadata.poseValid:0,eyes?eyes[1].metadata.poseValid:0,
        eyes&&eyes[0].sequence&&eyes[1].sequence&&
            eyes[0].metadata.poseValid==VRIPC::kSceneFrame&&eyes[1].metadata.poseValid==VRIPC::kSceneFrame&&
            (eyes[0].metadata.frameId&1)==0&&(eyes[1].metadata.frameId&1)==1&&
            eyes[0].metadata.frameId/2==eyes[1].metadata.frameId/2?"true":"false",
        eyes?(eyes[0].readTotalUs+eyes[1].readTotalUs)/(1000.0*std::max<std::uint64_t>(1,eyes[0].readCalls+eyes[1].readCalls)):0,
        renderer.uploadTotalUs/(1000.0*std::max<std::uint64_t>(1,renderer.uploadCalls)),
        renderer.submitTotalUs/(1000.0*std::max<unsigned long long>(1,renderer.submitted)),
        static_cast<unsigned long long>(eyes?eyes[0].rejectedReads+eyes[1].rejectedReads:0));
    const bool statusWritten=std::ferror(status)==0;
    const bool statusClosed=std::fclose(status)==0;
    if(!statusWritten||!statusClosed){diagnosticSession.Error("Host status write failed");return;}
    if(!MoveFileExW(temporary.c_str(),(diagnosticSession.Ready()?archived:live).c_str(),MOVEFILE_REPLACE_EXISTING))
        diagnosticSession.Error("Cannot publish host session status");
    else if(diagnosticSession.Ready()&&
        (!CopyFileW(archived.c_str(),liveTemporary.c_str(),FALSE)||
         !MoveFileExW(liveTemporary.c_str(),live.c_str(),MOVEFILE_REPLACE_EXISTING)))
        diagnosticSession.Error("Cannot publish live host status");
}

int RunCapture(DWORD pid,unsigned seconds) {
    ScopedTimerResolution timerResolution;
    Source source;
    const bool sourceOpened=source.Open(pid,expectedGameCreation);
    Log("VR host source initialization completed.");
    GameProcessLog::Recorder processLog;
    if(loggingEnabled&&diagnosticSession.Ready()&&source.identityQualified)
        if(!processLog.Open(source.process,diagnosticSession.Folder()))Log("Game process log open failed.");
    struct FinishProcessLog {GameProcessLog::Recorder& log;~FinishProcessLog(){log.Finish();}} finishProcessLog{processLog};
    if(!sourceOpened){Log("Source initialization failed.");Renderer unused;unused.error=kSourceMissing;CapturedEye none[2]{};WriteStatus(unused,&source,{},none,"source_missing");return 2;}
    Renderer renderer;
    // Recorder demand is separate from game IPC; destroy before Renderer.
    RecordingMirror::Capture recording(pid);
    const auto settingsPath=outputDirectory+L"vr.ini";
    const unsigned panelWidth=GetPrivateProfileIntW(L"VR",L"PanelWidthMm",3600,settingsPath.c_str());
    const unsigned panelDistance=GetPrivateProfileIntW(L"VR",L"PanelDistanceMm",2400,settingsPath.c_str());
    renderer.panelWidth=(panelWidth>=1500&&panelWidth<=6000?panelWidth:3600)/1000.f;
    renderer.panelDistance=(panelDistance>=750&&panelDistance<=4000?panelDistance:2400)/1000.f;
    if(!renderer.Connect()){
        InterlockedExchange(&source.shared->hostError,renderer.error);
        CapturedEye none[2]{};
        WriteStatus(renderer,&source,{},none,"runtime_error");return 3;
    }
#ifdef KL2_OPENXR_HOST
    KL2Spectator::Window spectator;
    // An existing Steam client does not inherit the launcher's environment.
    const auto previewPath=outputDirectory+L"Spectator.ini";
    if(GetPrivateProfileIntW(L"Display",L"Open",0,previewPath.c_str())==1){
        if(!spectator.Open(renderer.device))Log("Spectator window unavailable. Headset continues.");
    }
#endif
    // Reverse destruction stops the endpoint worker and invalidates its hint
    // before the runtime session, optional DLL or D3D device is released.
    AudioEndpointQuery audioQuery(renderer);
    Kl2HostAudio::Publisher audioHint;
#ifdef KL2_OPENXR_HOST
    constexpr LONG audioKind=2;
#else
    constexpr LONG audioKind=1;
#endif
    if(!audioHint.Open(pid,audioKind,audioQuery.runtime,&AudioEndpointQuery::Read,&audioQuery))
        Log("Runtime audio hint unavailable; the per-game audio helper will keep waiting for a known headset endpoint.");
    source.PublishConfiguration(renderer);
    GPUFrame::Consumer gpu;
    gpu.Open(pid,renderer.device,renderer.context,GetPrivateProfileIntW(L"VR",L"GPUTransport",1,settingsPath.c_str())!=0,
             GetPrivateProfileIntW(L"VR",L"MetaDirectGPUUpload",1,settingsPath.c_str())!=0);
    bool completePairs=GetPrivateProfileIntW(L"VR",L"GPUCompletePairs",1,settingsPath.c_str())!=0;
    renderer.releaseUploadedSources=GetPrivateProfileIntW(L"VR",L"ReleaseUploadedGPUSources",1,settingsPath.c_str())!=0;
    Controls controls;
    controls.inventoryHaptics=GetPrivateProfileIntW(L"Hands",L"InventoryHaptics",1,settingsPath.c_str())!=0;
    controls.enabled=GetPrivateProfileIntW(L"Controls",L"Enabled",1,settingsPath.c_str())!=0;
    controls.focusOnAction=GetPrivateProfileIntW(L"Controls",L"FocusOnAction",1,settingsPath.c_str())!=0;
    controls.mouseSensitivity=static_cast<float>(GetPrivateProfileIntW(L"Controls",L"MouseSensitivity",14,settingsPath.c_str()));
    const unsigned deadzone=GetPrivateProfileIntW(L"Controls",L"DeadzonePercent",35,settingsPath.c_str());
    const unsigned trigger=GetPrivateProfileIntW(L"Controls",L"TriggerPercent",55,settingsPath.c_str());
    controls.deadzone=(deadzone>=5&&deadzone<=70?deadzone:35)/100.f;
    controls.trigger=(trigger>=20&&trigger<=95?trigger:55)/100.f;
    if(controls.mouseSensitivity<1||controls.mouseSensitivity>100)controls.mouseSensitivity=14;
    controls.rightStickPitch=GetPrivateProfileIntW(L"Controls",L"RightStickPitch",0,settingsPath.c_str())!=0;
    controls.menuWasd=GetPrivateProfileIntW(L"Controls",L"MenuWASD",0,settingsPath.c_str())!=0;
    controls.nativeMenus=GetPrivateProfileIntW(L"Controls",L"NativeMenus",1,settingsPath.c_str())!=0;
    // Both sticks select native entries by default. A cursor-only right stick
    // made menu navigation appear unresponsive to users expecting selection.
    controls.menuMouse=GetPrivateProfileIntW(L"Controls",L"MenuMouse",0,settingsPath.c_str())!=0;
    controls.movementHeadRelative=GetPrivateProfileIntW(L"Controls",L"MovementHeadRelative",1,settingsPath.c_str())!=0;
    controls.leftTriggerAim=false;controls.yOpensMenu=false;controls.kaneLynch2=true;
    controls.crouchToggle=GetPrivateProfileIntW(L"Controls",L"CrouchToggle",1,settingsPath.c_str())!=0;
    controls.holdCover=GetPrivateProfileIntW(L"Controls",L"HoldCover",1,settingsPath.c_str())!=0;
    controls.directVault=true;
    const unsigned turnMode=GetPrivateProfileIntW(L"Controls",L"TurnMode",2,settingsPath.c_str());
    controls.turnMode=turnMode==0?ControllerInput::TurnMode::Mouse:
        turnMode==1?ControllerInput::TurnMode::Snap:ControllerInput::TurnMode::Smooth;
    const unsigned snapDegrees=GetPrivateProfileIntW(L"Controls",L"SnapTurnDegrees",30,settingsPath.c_str());
    const unsigned smoothSpeed=GetPrivateProfileIntW(L"Controls",L"SmoothTurnDegreesPerSecond",90,settingsPath.c_str());
    controls.snapTurnDegrees=float(snapDegrees>=15&&snapDegrees<=90?snapDegrees:30);
    controls.smoothTurnDegreesPerSecond=float(smoothSpeed>=30&&smoothSpeed<=240?smoothSpeed:90);
    const unsigned menuSensitivity=GetPrivateProfileIntW(L"Controls",L"MenuMouseSensitivity",10,settingsPath.c_str());
    const unsigned menuThreshold=GetPrivateProfileIntW(L"Controls",L"MenuThresholdPercent",55,settingsPath.c_str());
    controls.menuMouseSensitivity=(menuSensitivity>=1&&menuSensitivity<=100?menuSensitivity:10);
    controls.menuThreshold=(menuThreshold>=35&&menuThreshold<=90?menuThreshold:55)/100.f;
    if(controls.enabled) {
        Log("Touch game: walk; L-click toggles standing run, crouch speed fixed; physical inventory: hold grip, shoulder stow/draw, X/A reload, Y use/hold HUD, hold L-click sprint; R-click hold650ms VR fit; Menu pause.");
        Log(controls.directVault?"B tap crouch/stand/get up; hold350ms accepts the camera-facing Vault action. X keeps ordinary interactions. No cover entry.":"B tap crouch/exit cover; hold enter cover, release keeps cover; second hold+stick traverse/vault. Covered stick requests peek.");
    }
    TouchInput touch;
    CapturedEye eyes[2]{};
    ovrSessionStatus status{};
    DWORD start=GetTickCount(),lastStatus=start,lastWaitingMessage=start,lastSubmitTick=0;
    const DWORD submitInterval=std::max<DWORD>(1,static_cast<DWORD>(1000.f/
        std::max(45.f,renderer.hmd.DisplayRefreshRate)));
    int exitCode=0;
    while(source.Running()&&(!seconds||GetTickCount()-start<seconds*1000)){
        bool submittedThisIteration=false;
        if(!renderer.Status(status)){exitCode=4;break;}
        audioHint.Tick(GetTickCount());
        source.PublishConfiguration(renderer);
        InterlockedExchange(&source.shared->hostHeartbeatTick,static_cast<LONG>(GetTickCount()));
        InterlockedExchange(&source.shared->hostVisible,status.IsVisible?1:0);
        InterlockedExchange(&source.shared->hostHmdPresent,status.HmdPresent?1:0);
        if(status.ShouldQuit||status.DisplayLost){
            renderer.Error(ovrError_DisplayLost,"Meta requested compositor shutdown or the Link display was lost. Toggle F9 after reconnecting.");exitCode=4;break;
        }
        source.PublishTracking(renderer,status);
        gpu.Tick();
        bool changed[2]{};
        ReadEyes(*source.shared,eyes,start,changed,&gpu,completePairs,renderer.releaseUploadedSources&&renderer.DirectOpenXRImage());
        renderer.gpuCompletePairs=completePairs;renderer.gpuScenePairsRead=gpu.scenePairsRead;
        renderer.gpuPanelFramesRead=gpu.panelFramesRead;renderer.gpuPanelOlderFramesRead=gpu.olderPanelFramesRead;
        const DWORD now=GetTickCount();
        const bool fresh[2]={eyes[0].sequence&&now-eyes[0].metadata.tick<=1000,
                             eyes[1].sequence&&now-eyes[1].metadata.tick<=1000};
        const LONG inputContext=InterlockedCompareExchange(&source.shared->inputContext,0,0);
        LONG gameplayFlags=0;const bool gameplayFresh=MonoFrame::ReadGameplay(*source.shared,now,gameplayFlags);
        const auto nativeMenuTick=static_cast<DWORD>(InterlockedCompareExchange(&source.shared->nativeMenuReadyTick,0,0));
        const bool scopeProof=MonoFrame::ScopeProof(inputContext,gameplayFresh,gameplayFlags,nativeMenuTick&&now-nativeMenuTick<=250);
        const unsigned latestEye=fresh[0]&&(!fresh[1]||
            static_cast<LONG>(eyes[0].metadata.tick-eyes[1].metadata.tick)>=0)?0:1;
        renderer.gpuActive=eyes[latestEye].transport==VRIPC::kGPU;renderer.gpuReason=gpu.reason;
        renderer.gpuCopies=gpu.copies;renderer.gpuBytesAvoided=gpu.bytesAvoided;
        const auto latestKind=fresh[latestEye]?eyes[latestEye].metadata.poseValid:0;
        ControllerInput::Context controllerContext=ControllerInput::Context::Suspended;
        if(inputContext==VRIPC::kInputMenu)controllerContext=ControllerInput::Context::Menu;
        else if(inputContext==VRIPC::kInputGame)controllerContext=ControllerInput::Context::Game;
        else if(inputContext==VRIPC::kInputUnknown) {
            if(latestKind==VRIPC::kSceneFrame)controllerContext=ControllerInput::Context::Game;
            else if(latestKind==VRIPC::kUiFrame)controllerContext=ControllerInput::Context::Menu;
        }
        touch.Poll(renderer,controls,now,source,controllerContext,status);
        // Alternating eyes normally differ by one game frame; a moving scene
        // must not pair eyes captured from different tracked-pose pairs. A new
        // panel frame also takes priority over the previous mission's eyes.
        const bool stereo=fresh[0]&&fresh[1]&&inputContext!=VRIPC::kInputSuspended&&MatchingSceneEyes(eyes);
        const unsigned monoEye=latestEye;
        const bool scope=fresh[monoEye]&&latestKind==VRIPC::kScopeFrame&&scopeProof&&now-eyes[monoEye].metadata.tick<=250;
        const bool mono=fresh[monoEye]&&(latestKind==VRIPC::kUiFrame||scope);
        if(stereo||mono) {
            const auto& selected=eyes[stereo?0:monoEye].metadata;
            const bool modeChanged=stereo?
                (std::strcmp(renderer.renderMode,"scene")!=0&&std::strcmp(renderer.renderMode,"scene_hold")!=0):
                std::strcmp(renderer.renderMode,scope?"scope":"panel")!=0&&
                    (!scope||std::strcmp(renderer.renderMode,"scope_hold")!=0);
#ifdef KL2_OPENXR_HOST
            RecoverSlowSubmission(renderer,stereo&&changed[0]&&changed[1]);
#endif
            const bool dimensionsChanged=renderer.width!=selected.width||renderer.height!=selected.height;
            if(!renderer.EnsureChains(selected.width,selected.height,completePairs)){exitCode=5;break;}
            if(dimensionsChanged){eyes[0].uploaded=eyes[1].uploaded=false;changed[0]=changed[1]=true;}
            bool uploadFailed=false,pairUploaded=false;
            for(unsigned eye=0;eye<(stereo?2u:1u);++eye) {
                const unsigned sourceEye=stereo?eye:monoEye;
                const auto& f=eyes[sourceEye].metadata;
                const bool sameCommitted=eyes[eye].uploaded&&eyes[eye].uploadedSequence==eyes[sourceEye].sequence&&
                    eyes[eye].uploadedFrameId==f.frameId&&eyes[eye].uploadedKind==f.poseValid&&
                    eyes[eye].uploadedEpoch==eyes[sourceEye].transportEpoch;
                // A zero-layer scope clear does not erase Meta's committed
                // texture. Re-entering the same optic can reuse it after its
                // direct source lease was already released, without a readback.
                if(sameCommitted&&(!modeChanged||scope))continue;
#ifdef KL2_OPENXR_HOST
                if(stereo&&renderer.stereoArray){
                    if(!pairUploaded&&!UploadStereoArray(renderer,eyes)){uploadFailed=true;break;}
                }else
#endif
                if(!renderer.Upload(eye,eyes[sourceEye].pixels.data(),f.stride,eyes[sourceEye].gpuImage.get(),eyes[sourceEye].gpuLease,stereo)){uploadFailed=true;break;}
                pairUploaded=true;
                if(stereo) {
                    renderer.layer.RenderPose[eye]=EyePose(f,renderer.eyeDescription[eye].HmdToEyeOffset);
                    renderer.layer.Fov[eye]=ovrFovPort{f.fov[2],f.fov[3],f.fov[0],f.fov[1]};
                }
                eyes[eye].uploaded=true;eyes[eye].uploadedSequence=eyes[sourceEye].sequence;
                eyes[eye].uploadedFrameId=f.frameId;eyes[eye].uploadedKind=f.poseValid;
                eyes[eye].uploadedEpoch=eyes[sourceEye].transportEpoch;
            }
            if(uploadFailed){exitCode=5;break;}
            if(stereo&&pairUploaded){++renderer.newScenePairs;renderer.pairRate.Observe(GetTickCount());}
            renderer.SetRenderMode(stereo?"scene":scope?"scope":"panel");
            MaybeCaptureEyes(renderer,eyes,stereo,monoEye);
            if(renderer.releaseUploadedSources)renderer.gpuSourceLeasesReleased+=ReleaseUploadedSources(eyes);
            if(FrameSubmissionDue(changed[0]||changed[1]||modeChanged,GetTickCount()-lastSubmitTick,submitInterval)) {
                const double sampleTime=stereo?std::min(eyes[0].metadata.sensorTime,eyes[1].metadata.sensorTime):0;
                const bool ok=stereo?renderer.SubmitStereo(sampleTime):scope?renderer.SubmitScope():renderer.SubmitQuad(sampleTime);
                if(!ok){exitCode=6;break;}
                // Retire completed GPU work before the next runtime wait.
                if(pairUploaded&&gpu.shared9.active)gpu.shared9.active->Poll();
                lastSubmitTick=GetTickCount();
                submittedThisIteration=true;
                InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
            }
        } else {
            // Hold the last committed layer through short capture stalls.
            const bool hadScope=std::strcmp(renderer.renderMode,"scope")==0||std::strcmp(renderer.renderMode,"scope_hold")==0;
            if(hadScope&&renderer.chains[0]&&MonoFrame::HoldScope(true,scopeProof&&latestKind==VRIPC::kScopeFrame,
                eyes[monoEye].metadata.tick,now)){
                renderer.SetRenderMode("scope_hold");
                if(FrameSubmissionDue(false,now-lastSubmitTick,submitInterval)){
                    if(!renderer.SubmitScope()){exitCode=6;break;}
                    lastSubmitTick=now;submittedThisIteration=true;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            }else if(hadScope){
                if(!renderer.SubmitClear()){exitCode=6;break;}
                lastSubmitTick=now;submittedThisIteration=true;renderer.SetRenderMode("waiting");
                InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
            }else if(renderer.CanHoldStereo()) {
                renderer.SetRenderMode("scene_hold");
                if(FrameSubmissionDue(false,now-lastSubmitTick,submitInterval)) {
                    if(!renderer.SubmitStereo(0)){exitCode=6;break;}
                    lastSubmitTick=now;
                    submittedThisIteration=true;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            } else if(renderer.chains[0]&&
                      (std::strcmp(renderer.renderMode,"panel")==0||std::strcmp(renderer.renderMode,"stale")==0)) {
                renderer.SetRenderMode("stale");
                if(FrameSubmissionDue(false,now-lastSubmitTick,submitInterval)) {
                    if(!renderer.SubmitQuad(0)){exitCode=6;break;}
                    lastSubmitTick=now;
                    submittedThisIteration=true;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            } else renderer.SetRenderMode("waiting");
            if(GetTickCount()-lastWaitingMessage>5000){Log("Waiting for game frames. The game window must stay focused to render.");lastWaitingMessage=GetTickCount();}
        }
        const bool recordingScene=std::strcmp(renderer.renderMode,"scene")==0||std::strcmp(renderer.renderMode,"scene_hold")==0;
        const bool recordingPanel=std::strcmp(renderer.renderMode,"panel")==0||std::strcmp(renderer.renderMode,"stale")==0;
        const bool recordingScope=std::strcmp(renderer.renderMode,"scope")==0||std::strcmp(renderer.renderMode,"scope_hold")==0;
#ifdef KL2_OPENXR_HOST
        if(spectator.Active())spectator.Tick();
        else
#endif
        if(recorderEnabled||releaseMode)recording.Tick(renderer.module,renderer.session,renderer.device,renderer.context,GetTickCount(),
            recordingScene?1u:recordingScope?3u:recordingPanel?2u:0u,renderer.submitted,submittedThisIteration);
        if(GetTickCount()-lastStatus>1000){
            completePairs=GetPrivateProfileIntW(L"VR",L"GPUCompletePairs",1,settingsPath.c_str())!=0;
            renderer.releaseUploadedSources=GetPrivateProfileIntW(L"VR",L"ReleaseUploadedGPUSources",1,settingsPath.c_str())!=0;
            WriteStatus(renderer,&source,status,eyes,renderer.submitted?"submitting":"waiting_for_frames");lastStatus=GetTickCount();}
#ifdef KL2_OPENXR_HOST
        // Even the initial no-image interval must finish the acquired XR
        // frame, or the runtime can never deliver a calibrated first view.
        if(!KL2OpenXR::FinishIdle()){renderer.ApiError(KL2OpenXR::state.error,"OpenXR idle frame");exitCode=6;break;}
        if(!KL2OpenXR::state.running)Sleep(5);
#else
        if(!changed[0]&&!changed[1]&&!submittedThisIteration)Sleep(1);
#endif
    }
    if(renderer.error)InterlockedExchange(&source.shared->hostError,renderer.error);
    InterlockedExchange(&source.shared->hostReady,0);
    WriteStatus(renderer,&source,status,eyes,exitCode?"stopped_error":"stopped");
    Log("Meta compositor host stopped.");return exitCode;
}

int RunDiagnostic(bool pattern,unsigned seconds) {
    Renderer renderer;
    RecordingMirror::Capture recording(GetCurrentProcessId());
    CapturedEye none[2]{};
    if(!renderer.Connect()){WriteStatus(renderer,nullptr,{},none,"runtime_error");return 3;}
    ovrSessionStatus status{};
    if(!renderer.Status(status)){WriteStatus(renderer,nullptr,status,none,"runtime_error");return 4;}
    if(!pattern){
        char message[180];std::snprintf(message,sizeof(message),"Native rendering check: HMD present=%d, mounted=%d; Meta D3D11 device ready.",status.HmdPresent,status.HmdMounted);Log(message);
        WriteStatus(renderer,nullptr,status,none,"check_passed");return 0;
    }
    renderer.SetRenderMode("panel");
    constexpr unsigned width=1024,height=1024;
    if(!renderer.EnsureChains(width,height)){WriteStatus(renderer,nullptr,status,none,"swapchain_error");return 5;}
    std::vector<unsigned char> pixels(width*height*4);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
        unsigned char* color=pixels.data()+(y*width+x)*4;
        const bool line=(x%128)<4||(y%128)<4;
        color[0]=line?90:12;color[1]=line?90:12;color[2]=line?90:12;color[3]=255;
    }
    Log("Submitting a native mono grid diagnostic to the headset.");
    const DWORD start=GetTickCount();
    int exitCode=0;
    while(GetTickCount()-start<seconds*1000){
        if(!renderer.Status(status)||status.ShouldQuit||status.DisplayLost){exitCode=4;break;}
#ifdef KL2_OPENXR_HOST
        if(!KL2OpenXR::state.running||!KL2OpenXR::Configured()){
            if(!KL2OpenXR::FinishIdle()){renderer.ApiError(KL2OpenXR::state.error,"OpenXR diagnostic startup");exitCode=4;break;}
            Sleep(5);continue;
        }
#endif
        if(!renderer.Upload(0,pixels.data(),width*4)){exitCode=5;break;}
        if(!renderer.SubmitQuad(0)){exitCode=6;break;}
        if(recorderEnabled||releaseMode)recording.Tick(renderer.module,renderer.session,renderer.device,renderer.context,GetTickCount(),2,renderer.submitted,true);
        Sleep(10);
    }
#ifdef KL2_OPENXR_HOST
    if(!exitCode&&!renderer.submitted){renderer.Error(-92011,"The OpenXR diagnostic did not become visible before its time limit. Enter the headset PC VR environment and retry.");exitCode=4;}
#endif
    WriteStatus(renderer,nullptr,status,none,exitCode?"diagnostic_error":"diagnostic_finished");
    char message[160];std::snprintf(message,sizeof(message),"Native diagnostic finished: %llu frames submitted; result %d.",renderer.submitted,renderer.lastSubmit);Log(message);return exitCode;
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    DWORD pid=0;bool check=false,pattern=false;unsigned seconds=0;
#ifdef KL2_OPENXR_HOST
    std::wstring probeStatus;
#endif
    for(int i=1;i<argc;++i){
        if(std::wcscmp(argv[i],L"--pid")==0&&i+1<argc)pid=std::wcstoul(argv[++i],nullptr,10);
        else if(std::wcscmp(argv[i],L"--game-creation")==0&&i+1<argc){
            const auto* token=argv[++i];wchar_t* end=nullptr;
            if(!*token||std::wcslen(token)>16||token[0]==L'-'||token[0]==L'+')return 1;
            expectedGameCreation=std::wcstoull(token,&end,16);
            if(!expectedGameCreation||!end||*end)return 1;
        }
        else if(std::wcscmp(argv[i],L"--seconds")==0&&i+1<argc)seconds=std::min(30u,static_cast<unsigned>(std::wcstoul(argv[++i],nullptr,10)));
        else if(std::wcscmp(argv[i],L"--check")==0)check=true;
#ifdef KL2_OPENXR_HOST
        else if(std::wcscmp(argv[i],L"--probe-status")==0&&i+1<argc)probeStatus=argv[++i];
#endif
        else if(std::wcscmp(argv[i],L"--test-pattern")==0)pattern=true;
        else {std::fprintf(stderr,"Usage: KaneLynch2VRHost --pid GAME_PID [--seconds N] | --check | --test-pattern [--seconds N]\n");return 1;}
    }
    if(!pid&&!check&&!pattern){std::fprintf(stderr,"Enable VR output with F9 in the game, or use --check / --test-pattern.\n");return 1;}
    wchar_t path[MAX_PATH];GetModuleFileNameW(nullptr,path,MAX_PATH);
    outputDirectory=path;const auto slash=outputDirectory.find_last_of(L"\\/");
    outputDirectory=slash==std::wstring::npos?L"":outputDirectory.substr(0,slash+1);
    const auto ini=outputDirectory+L"vr.ini";
    const auto policy=Kl2ReleasePolicy::Read(ini);
    releaseMode=policy.quiet;loggingEnabled=policy.logging;statusLogging=policy.status;recorderEnabled=policy.recorder;
    if(check||pattern)OpenDiagnostics(GetCurrentProcessId(),GetCurrentProcess());
#ifdef KL2_OPENXR_HOST
    KL2OpenXR::SetLog(&Log);KL2OpenXR::SetErrorLog(&LogError);
    const int result=check?KL2OpenXR::Probe(probeStatus):pattern?RunDiagnostic(true,seconds?seconds:5):RunCapture(pid,seconds);
#else
    const int result=(check||pattern)?RunDiagnostic(pattern,seconds?seconds:5):RunCapture(pid,seconds);
#endif
    char exitMessage[96]{};std::snprintf(exitMessage,sizeof(exitMessage),"VR host %sexit code=%d.",result?"failure: ":"",result);Log(exitMessage);
    if(logFile){std::fclose(logFile);logFile=nullptr;}return result;
}
