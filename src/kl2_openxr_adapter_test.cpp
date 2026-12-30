// Production OpenXR compositor with a private fake XR runtime and real WARP
// textures. Never creates a real XR instance, session, game or input event.
#ifdef __clang__
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#endif
#define KL2_OPENXR_HOST
#define wmain KL2OpenXRUnusedMain
#include "kane_lynch2_vr_host.cpp"
#undef wmain
#include <map>
#include <deque>
#include <cstdlib>
#include <limits>
#include "hands_math.hpp"
#include "native_hands_math.hpp"

namespace XRFixture {
using namespace KL2OpenXR;
unsigned checks=0,waits=0,begins=0,ends=0,actualLayers=0,locateViews=0,profiles=0;
unsigned poseQueries=0;XrResult syncResult=XR_SUCCESS;
bool render=true,viewsValid=true,waited=false,begun=false;
bool aimActive[2]={true,true},aimOrientationValid[2]={true,true},gripPositionValid[2]={true,true},invalidAim[2]={false,false},invalidGripPosition[2]={false,false},invalidGripOrientation=false;
bool aimTracked[2]={true,true},gripTracked[2]={true,true},velocityAvailable=false;
XrQuaternionf gripOrientation{.70710678f,0,0,.70710678f};
XrQuaternionf aimOrientation[2]={{0,0,0,1},{0,0,0,1}};
unsigned destroyedGrip=0,destroyedAim=0;
XrSpaceLocationFlags locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
XrTime now=1000000000;XrPosef head=Identity();
float fovScale=1;std::string calls;std::deque<XrSessionState> events;
std::vector<XrCompositionLayerProjectionView> lastProjection;
std::vector<XrCompositionLayerQuad> lastQuads;
std::vector<unsigned> displayFrameLayers;
XrSpace projectionSpace=XR_NULL_HANDLE;std::vector<XrReferenceSpaceCreateInfo> references;
std::map<XrSwapchain,ID3D11Texture2D*> images;std::map<XrSwapchain,int> imageState;
unsigned chainsCreated=0,chainsDestroyed=0,retiredTargets=0;
std::map<XrSwapchain,Chain*> watchedChains;
bool rejectArray=false;
unsigned runtimeImageCount=1;std::map<XrSwapchain,std::vector<ID3D11Texture2D*>> extraImages;
std::map<XrSwapchain,unsigned> nextImageIndex;
bool rejectAcquire=false;
using ContextFlush=void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*);
ContextFlush originalFlush=nullptr;ID3D11DeviceContext* flushContext=nullptr;unsigned flushCalls=0;
std::uintptr_t handle=100;std::map<std::string,XrPath> paths;
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void STDMETHODCALLTYPE ObserveFlush(ID3D11DeviceContext* context){
    Check(context==flushContext&&originalFlush,"observe only the fixture-owned immediate context");
    ++flushCalls;calls+='F';originalFlush(context);
}
struct WatchFlush {
    // SDK ID3D11DeviceContext has115 slots, Flush at111. Change only this
    // private WARP object's vptr, never a shared DLL vtable or a real runtime.
    std::array<void*,115> table{};void** original=nullptr;ID3D11DeviceContext* context=nullptr;
    explicit WatchFlush(ID3D11DeviceContext* value):context(value){
        Check(context&&!flushContext,"one private context flush observer at a time");
        auto** identity=reinterpret_cast<void***>(context);original=*identity;
        std::memcpy(table.data(),original,sizeof(table));originalFlush=reinterpret_cast<ContextFlush>(table[111]);
        table[111]=reinterpret_cast<void*>(&ObserveFlush);flushContext=context;flushCalls=0;*identity=table.data();
    }
    ~WatchFlush(){*reinterpret_cast<void***>(context)=original;flushContext=nullptr;originalFlush=nullptr;}
};
template<class T>T Handle(){return reinterpret_cast<T>(++handle);}
XrResult XRAPI_PTR CreateSession(XrInstance,const XrSessionCreateInfo* create,XrSession* output){
    Check(create&&create->next&&static_cast<const XrGraphicsBindingD3D11KHR*>(create->next)->device!=nullptr,"OpenXR session uses the exact supplied D3D11 device");
    *output=Handle<XrSession>();return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySession(XrSession){return XR_SUCCESS;}
XrResult XRAPI_PTR DestroyInstance(XrInstance){return XR_SUCCESS;}
XrResult XRAPI_PTR Spaces(XrSession,unsigned capacity,unsigned* count,XrReferenceSpaceType* output){*count=2;if(capacity){output[0]=XR_REFERENCE_SPACE_TYPE_STAGE;output[1]=XR_REFERENCE_SPACE_TYPE_VIEW;}return XR_SUCCESS;}
XrResult XRAPI_PTR Reference(XrSession,const XrReferenceSpaceCreateInfo* create,XrSpace* output){references.push_back(*create);*output=Handle<XrSpace>();return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySpace(XrSpace space){for(unsigned hand=0;hand<2;++hand){if(space==state.actions.spaces[hand])++destroyedGrip;if(space==state.actions.aimSpaces[hand])++destroyedAim;}return XR_SUCCESS;}
XrResult XRAPI_PTR Formats(XrSession,unsigned capacity,unsigned* count,std::int64_t* output){*count=2;if(capacity){output[0]=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;output[1]=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;}return XR_SUCCESS;}
XrResult XRAPI_PTR Path(XrInstance,const char* name,XrPath* output){auto& path=paths[name];if(!path)path=++handle;*output=path;return XR_SUCCESS;}
XrResult XRAPI_PTR ActionSet(XrInstance,const XrActionSetCreateInfo*,XrActionSet* output){*output=Handle<XrActionSet>();return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySet(XrActionSet){return XR_SUCCESS;}
XrResult XRAPI_PTR Action(XrActionSet,const XrActionCreateInfo*,XrAction* output){*output=Handle<XrAction>();return XR_SUCCESS;}
XrResult XRAPI_PTR ActionSpace(XrSession,const XrActionSpaceCreateInfo*,XrSpace* output){*output=Handle<XrSpace>();return XR_SUCCESS;}
unsigned hapticCalls=0;
XrResult XRAPI_PTR Vibration(XrSession session,const XrHapticActionInfo* info,const XrHapticBaseHeader* base){
    Check(session==state.session&&info->action==state.actions.haptic&&
          info->subactionPath==state.actions.hands[hapticCalls],"controller feedback reaches the requested hand");
    const auto* vibration=reinterpret_cast<const XrHapticVibration*>(base);
    Check(base->type==XR_TYPE_HAPTIC_VIBRATION&&vibration->duration==32000000&&
          vibration->amplitude==.34f,"short bounded OpenXR pulse");
    ++hapticCalls;
    return XR_SUCCESS;
}
XrResult XRAPI_PTR Suggest(XrInstance,const XrInteractionProfileSuggestedBinding* info){++profiles;Check(info->countSuggestedBindings>=10,"controller profile contains pose, trigger, grip and menu/stick actions");
    for(unsigned hand=0;hand<2;++hand){const std::string prefix=hand?"/user/hand/right":"/user/hand/left";
        for(const auto& expected:std::array<std::pair<XrAction,const char*>,3>{{{state.actions.haptic,"/output/haptic"},{state.actions.pose,"/input/grip/pose"},{state.actions.aimPose,"/input/aim/pose"}}}){
            const auto found=paths.find(prefix+expected.second);bool bound=false;
            if(found!=paths.end())for(unsigned i=0;i<info->countSuggestedBindings;++i)if(info->suggestedBindings[i].action==expected.first&&info->suggestedBindings[i].binding==found->second)bound=true;
            Check(bound,"each supported interaction profile binds the correct hand's grip, aim and vibration actions");}}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Attach(XrSession,const XrSessionActionSetsAttachInfo*){return XR_SUCCESS;}
XrResult XRAPI_PTR Poll(XrInstance,XrEventDataBuffer* output){if(events.empty())return XR_EVENT_UNAVAILABLE;
    auto* value=reinterpret_cast<XrEventDataSessionStateChanged*>(output);*value={XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};value->session=state.session;value->state=events.front();events.pop_front();return XR_SUCCESS;}
XrResult XRAPI_PTR BeginSession(XrSession,const XrSessionBeginInfo*){calls+='S';return XR_SUCCESS;}
XrResult XRAPI_PTR EndSession(XrSession){calls+='s';return XR_SUCCESS;}
XrResult XRAPI_PTR Wait(XrSession,const XrFrameWaitInfo*,XrFrameState* output){Check(!waited&&!begun,"xrWaitFrame never overlaps an unfinished frame");calls+='W';++waits;waited=true;
    now+=16666667;output->predictedDisplayTime=now;output->predictedDisplayPeriod=16666667;output->shouldRender=render?XR_TRUE:XR_FALSE;return XR_SUCCESS;}
XrResult XRAPI_PTR Begin(XrSession,const XrFrameBeginInfo*){Check(waited&&!begun,"every xrBeginFrame follows exactly one wait");calls+='B';++begins;waited=false;begun=true;return XR_SUCCESS;}
XrResult XRAPI_PTR End(XrSession,const XrFrameEndInfo* info){Check(begun&&!waited,"every xrEndFrame matches an open frame");calls+='E';++ends;begun=false;
    Check(info->displayTime==now&&info->environmentBlendMode==XR_ENVIRONMENT_BLEND_MODE_OPAQUE,"end frame retains exact predicted display time and opaque blend mode");
    lastProjection.clear();lastQuads.clear();projectionSpace=XR_NULL_HANDLE;actualLayers=info->layerCount;displayFrameLayers.push_back(actualLayers);
    for(unsigned n=0;n<info->layerCount;++n){if(info->layers[n]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION){
            const auto* layer=reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[n]);projectionSpace=layer->space;
            lastProjection.assign(layer->views,layer->views+layer->viewCount);}
        else if(info->layers[n]->type==XR_TYPE_COMPOSITION_LAYER_QUAD)lastQuads.push_back(*reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[n]));}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Locate(XrSpace space,XrSpace,XrTime time,XrSpaceLocation* output){Check(time==now,"tracking uses the current predicted OpenXR time");output->locationFlags=locationFlags;
    output->pose=head;for(unsigned hand=0;hand<2;++hand){
        if(space==state.actions.spaces[hand]){output->locationFlags=(gripPositionValid[hand]?XR_SPACE_LOCATION_POSITION_VALID_BIT:0)|(gripTracked[hand]?XR_SPACE_LOCATION_POSITION_TRACKED_BIT:0)|
                (invalidGripOrientation?0:XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
            output->pose.position={invalidGripPosition[hand]?std::numeric_limits<float>::quiet_NaN():(hand?.28f:-.28f),1.65f,-.8f};
            output->pose.orientation=invalidGripOrientation?XrQuaternionf{std::numeric_limits<float>::quiet_NaN(),0,0,0}:gripOrientation;
            if(output->next){auto* velocity=static_cast<XrSpaceVelocity*>(output->next);velocity->velocityFlags=velocityAvailable?XR_SPACE_VELOCITY_LINEAR_VALID_BIT:0;velocity->linearVelocity={.1f,-.2f,.3f};}}
        if(space==state.actions.aimSpaces[hand]){output->locationFlags=(aimOrientationValid[hand]?XR_SPACE_LOCATION_ORIENTATION_VALID_BIT:0)|(aimTracked[hand]?XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT:0);
            output->pose.orientation=aimOrientation[hand];if(invalidAim[hand])output->pose.orientation.w=std::numeric_limits<float>::quiet_NaN();
            output->pose.position={std::numeric_limits<float>::quiet_NaN(),99,98};}}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Views(XrSession,const XrViewLocateInfo* info,XrViewState* output,unsigned capacity,unsigned* count,XrView* views){++locateViews;
    Check(info->displayTime==now&&info->space==state.world&&capacity==2,"runtime eye calibration uses predicted views in the shared world origin");
    *count=2;output->viewStateFlags=viewsValid?(XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT):0;
    for(unsigned eye=0;eye<2;++eye){views[eye]={XR_TYPE_VIEW};views[eye].pose=Compose(head,{{0,0,0,1},{eye?.032f:-.032f,0,0}});
        const XrQuaternionf cant={0,eye?.015f:-.015f,0,std::sqrt(1-.015f*.015f)};
        views[eye].pose.orientation=Multiply(head.orientation,cant);
        views[eye].fov={std::atan(-(eye?1.1f:1.4f)*fovScale),std::atan((eye?1.4f:1.1f)*fovScale),std::atan(1.25f*fovScale),std::atan(-1.05f*fovScale)};}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Sync(XrSession,const XrActionsSyncInfo*){return syncResult;}
XrResult XRAPI_PTR PoseState(XrSession,const XrActionStateGetInfo* info,XrActionStatePose* output){
    ++poseQueries;
    const unsigned hand=info->subactionPath==state.actions.hands[1]?1:0;
    output->isActive=(info->action!=state.actions.aimPose||aimActive[hand])?XR_TRUE:XR_FALSE;return XR_SUCCESS;}
XrResult XRAPI_PTR FloatState(XrSession,const XrActionStateGetInfo* info,XrActionStateFloat* output){output->isActive=XR_TRUE;
    output->currentState=info->action==state.actions.trigger?.7f:.6f;return XR_SUCCESS;}
XrResult XRAPI_PTR BoolState(XrSession,const XrActionStateGetInfo* info,XrActionStateBoolean* output){output->isActive=XR_TRUE;
    output->currentState=info->action==state.actions.primary||info->action==state.actions.click;return XR_SUCCESS;}
XrResult XRAPI_PTR VectorState(XrSession,const XrActionStateGetInfo*,XrActionStateVector2f* output){output->isActive=XR_TRUE;output->currentState={.2f,-.3f};return XR_SUCCESS;}
XrResult XRAPI_PTR Swapchain(XrSession,const XrSwapchainCreateInfo* info,XrSwapchain* output){D3D11_TEXTURE2D_DESC desc{};desc.Width=info->width;desc.Height=info->height;
    if(rejectArray&&info->arraySize>1)return XR_ERROR_FEATURE_UNSUPPORTED;
    desc.MipLevels=1;desc.ArraySize=info->arraySize;desc.Format=static_cast<DXGI_FORMAT>(info->format);desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* texture=nullptr;if(FAILED(state.device->CreateTexture2D(&desc,nullptr,&texture)))return XR_ERROR_RUNTIME_FAILURE;
    *output=Handle<XrSwapchain>();images[*output]=texture;imageState[*output]=0;++chainsCreated;
    for(unsigned index=1;index<runtimeImageCount;++index){texture=nullptr;
        Check(SUCCEEDED(state.device->CreateTexture2D(&desc,nullptr,&texture)),"create separate runtime texture for every rotating swapchain image");extraImages[*output].push_back(texture);}
    return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySwapchain(XrSwapchain chain){auto watched=watchedChains.find(chain);if(watched!=watchedChains.end()){
        for(auto* target:watched->second->targets){Check(target==nullptr,"cached RTV is released before the runtime destroys its swapchain image");++retiredTargets;}
        watchedChains.erase(watched);}
    auto found=images.find(chain);if(found!=images.end()){KL2OpenXR::Release(found->second);images.erase(found);++chainsDestroyed;}
    for(auto*& image:extraImages[chain])KL2OpenXR::Release(image);extraImages.erase(chain);nextImageIndex.erase(chain);imageState.erase(chain);return XR_SUCCESS;}
XrResult XRAPI_PTR SwapchainImages(XrSwapchain chain,unsigned capacity,unsigned* count,XrSwapchainImageBaseHeader* output){*count=1+static_cast<unsigned>(extraImages[chain].size());
    if(capacity){auto* targets=reinterpret_cast<XrSwapchainImageD3D11KHR*>(output);targets[0].texture=images[chain];
        for(unsigned index=1;index<*count;++index)targets[index].texture=extraImages[chain][index-1];}return XR_SUCCESS;}
XrResult XRAPI_PTR Acquire(XrSwapchain chain,const XrSwapchainImageAcquireInfo*,unsigned* index){calls+='A';if(rejectAcquire)return XR_ERROR_RUNTIME_FAILURE;
    Check(imageState[chain]==0,"OpenXR image acquired only once");imageState[chain]=1;
    *index=nextImageIndex[chain]++%(1+static_cast<unsigned>(extraImages[chain].size()));return XR_SUCCESS;}
XrResult XRAPI_PTR WaitImage(XrSwapchain chain,const XrSwapchainImageWaitInfo* info){Check(imageState[chain]==1&&info->timeout==XR_INFINITE_DURATION,"OpenXR image is waited before any GPU write");imageState[chain]=2;calls+='I';return XR_SUCCESS;}
XrResult XRAPI_PTR ReleaseImage(XrSwapchain chain,const XrSwapchainImageReleaseInfo*){Check(imageState[chain]==2,"OpenXR release follows acquire and wait");imageState[chain]=0;calls+='R';return XR_SUCCESS;}
void ConfigureApi(){auto& api=state.api;
    api.ApplyHapticFeedback=&Vibration;
    api.CreateSession=&CreateSession;api.DestroySession=&DestroySession;api.DestroyInstance=&DestroyInstance;api.EnumerateReferenceSpaces=&Spaces;
    api.CreateReferenceSpace=&Reference;api.DestroySpace=&DestroySpace;api.EnumerateSwapchainFormats=&Formats;api.StringToPath=&Path;
    api.CreateActionSet=&ActionSet;api.DestroyActionSet=&DestroySet;api.CreateAction=&Action;api.CreateActionSpace=&ActionSpace;
    api.SuggestInteractionProfileBindings=&Suggest;api.AttachSessionActionSets=&Attach;api.PollEvent=&Poll;api.BeginSession=&BeginSession;api.EndSession=&EndSession;
    api.WaitFrame=&Wait;api.BeginFrame=&Begin;api.EndFrame=&End;api.LocateSpace=&Locate;api.LocateViews=&Views;
    api.SyncActions=&Sync;api.GetActionStatePose=&PoseState;api.GetActionStateFloat=&FloatState;api.GetActionStateBoolean=&BoolState;api.GetActionStateVector2f=&VectorState;
    api.CreateSwapchain=&Swapchain;api.DestroySwapchain=&DestroySwapchain;api.EnumerateSwapchainImages=&SwapchainImages;
    api.AcquireSwapchainImage=&Acquire;api.WaitSwapchainImage=&WaitImage;api.ReleaseSwapchainImage=&ReleaseImage;}
void Bind(Renderer& renderer){renderer.session=reinterpret_cast<ovrSession>(&state);renderer.getHmd=&Hmd;renderer.getEye=&Eye;renderer.getSize=&Size;
    renderer.getStatus=&Status;renderer.getTracking=&Tracking;renderer.getDisplayTime=&DisplayTime;renderer.getTime=&Time;
    renderer.getInput=&Input;renderer.recenter=&Recenter;renderer.lastError=&ErrorInfo;renderer.createChain=&CreateChain;
    renderer.chainLength=&ChainLength;renderer.chainIndex=&ChainIndex;renderer.chainBuffer=&ChainBuffer;
    renderer.commitChain=&CommitChain;renderer.destroyChain=&DestroyChain;renderer.submit=&Submit;
    renderer.device=state.device;renderer.device->AddRef();renderer.context=state.context;renderer.context->AddRef();}
std::vector<unsigned char> Read(ID3D11Texture2D* texture,unsigned slice=0){D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;
    ID3D11Texture2D* staging=nullptr;Check(SUCCEEDED(state.device->CreateTexture2D(&desc,nullptr,&staging)),"create isolated readback texture");
    state.context->CopyResource(staging,texture);D3D11_MAPPED_SUBRESOURCE mapped{};
    Check(SUCCEEDED(state.context->Map(staging,slice,D3D11_MAP_READ,0,&mapped)),"read back actual composed WARP pixels");
    std::vector<unsigned char> out(std::size_t(desc.Width)*desc.Height*4);
    for(unsigned y=0;y<desc.Height;++y)std::memcpy(out.data()+std::size_t(y)*desc.Width*4,static_cast<const unsigned char*>(mapped.pData)+std::size_t(y)*mapped.RowPitch,desc.Width*4);
    state.context->Unmap(staging,slice);KL2OpenXR::Release(staging);return out;}
unsigned White(const std::vector<unsigned char>& image){unsigned count=0;for(std::size_t p=0;p+3<image.size();p+=4)if(image[p]>180&&image[p+1]>180&&image[p+2]>180)++count;return count;}
ovrResult OVR_CDECL ForeignCommit(ovrSession,ovrTextureSwapChain){calls+='C';return ovrSuccess;}
void CheckGpuUploadFlush(){
    constexpr unsigned width=32,height=16;
    const auto savedError=state.error;char savedMessage[sizeof(state.message)];std::memcpy(savedMessage,state.message,sizeof(savedMessage));
    Renderer renderer;Bind(renderer);Check(renderer.EnsureChains(width,height),"create private XR chains for actual GPU-upload flush ordering");
    std::vector<unsigned char> pixels(width*height*4);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const auto at=(y*width+x)*4;
        pixels[at]=static_cast<unsigned char>(x*7);pixels[at+1]=static_cast<unsigned char>(y*13);
        pixels[at+2]=static_cast<unsigned char>((x+y)*5);pixels[at+3]=255;}
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.Usage=D3D11_USAGE_DEFAULT;
    const D3D11_SUBRESOURCE_DATA initial{pixels.data(),width*4,0};GPUFrame::Object<ID3D11Texture2D> gpuSource;
    Check(SUCCEEDED(state.device->CreateTexture2D(&desc,&initial,gpuSource.Put())),"GPU copy source on the same private device");
    {
        WatchFlush watch(renderer.context);calls.clear();
        Check(renderer.context==state.context&&renderer.commitChain==&CommitChain,"production XR upload uses the known immediate context and flushing commit");
        Check(renderer.Upload(0,nullptr,width*4,gpuSource.p)&&renderer.Upload(1,nullptr,width*4,gpuSource.p),"both actual GPU uploads commit successfully without a pre-commit dispatch");
        Check(flushCalls==2&&calls=="AIFRAIFR","each eye flushes once after its XR draw and before image release, with no preceding upload flush");
    }
    for(unsigned eye=0;eye<2;++eye){auto* chain=reinterpret_cast<Chain*>(renderer.chains[eye]);
        Check(Read(chain->texture)==pixels&&Read(images[chain->handle])==pixels,"batched dispatch preserves every durable bridge and acquired XR pixel");}
    {
        WatchFlush watch(renderer.context);calls.clear();renderer.commitChain=&ForeignCommit;
        Check(renderer.Upload(0,nullptr,width*4,gpuSource.p),"foreign compositor adapter remains supported");
        Check(flushCalls==1&&calls=="FC","unqualified commit keeps its explicit GPU upload flush before the callback");
        renderer.commitChain=&CommitChain;
    }
    auto* chain=reinterpret_cast<Chain*>(renderer.chains[0]);
    {
        WatchFlush watch(renderer.context);calls.clear();rejectAcquire=true;
        Check(!renderer.Upload(0,nullptr,width*4,gpuSource.p),"failed known XR acquire rejects the GPU upload");
        Check(flushCalls==1&&calls=="AF"&&imageState[chain->handle]==0,"acquire failure flushes queued bridge/source reads while leaving runtime image ownership untouched");
        rejectAcquire=false;
    }
    Check(Read(chain->texture)==pixels,"failed acquire still submits the queued durable bridge copy before unwinding");
    {
        WatchFlush watch(renderer.context);calls.clear();auto* target=chain->targets[0];chain->targets[0]=nullptr;
        Check(!renderer.Upload(0,nullptr,width*4,gpuSource.p),"failed XR draw rejects the GPU upload");
        Check(flushCalls==1&&calls=="AIRF"&&imageState[chain->handle]==0,"failed runtime draw releases the waited image and flushes queued source reads before upload returns");
        chain->targets[0]=target;
    }
    state.error=savedError;std::memcpy(state.message,savedMessage,sizeof(savedMessage));
}
void CheckDirectImageWrites(){
    constexpr unsigned width=32,height=16;
    const auto originalFormat=state.format;const auto originalCount=runtimeImageCount;
    const bool wasRecording=recorderEnabled,wasRelease=releaseMode;
    state.format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;runtimeImageCount=3;releaseMode=false;recorderEnabled=false;
    Renderer renderer;Bind(renderer);Check(renderer.EnsureChains(width,height),"create rotating XR swapchains for direct writes");
    std::vector<unsigned char> pixels(width*height*4),sentinel(pixels.size(),73);
    for(unsigned i=0;i<pixels.size();++i)pixels[i]=static_cast<unsigned char>(i*7);
    auto* chain=reinterpret_cast<Chain*>(renderer.chains[0]);
    state.context->UpdateSubresource(chain->texture,0,nullptr,sentinel.data(),width*4,0);
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{pixels.data(),width*4,0};GPUFrame::Object<ID3D11Texture2D> gpu;
    Check(SUCCEEDED(state.device->CreateTexture2D(&desc,&data,gpu.Put())),"create BGRA source for direct XR projection upload");
    auto lease=std::make_shared<GPUFrame::ImageLease>();lease->section=std::make_shared<GPUFrame::Section>();
    auto& section=*lease->section;section.mapping.p=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(GPUFrame::Shared),nullptr);
    section.shared=static_cast<GPUFrame::Shared*>(MapViewOfFile(section.mapping.p,FILE_MAP_ALL_ACCESS,0,0,sizeof(GPUFrame::Shared)));
    Check(section.shared!=nullptr,"map private lease for direct release fence");
    auto& slot=section.shared->slots[0];slot.generation=lease->generation=1;slot.state=GPUFrame::Reading;lease->value=1;
    GPUFrame::Object<ID3D11Device5> device5;
    Check(SUCCEEDED(state.device->QueryInterface(__uuidof(ID3D11Device5),reinterpret_cast<void**>(device5.Put())))&&
          SUCCEEDED(state.context->QueryInterface(__uuidof(ID3D11DeviceContext4),reinterpret_cast<void**>(lease->context.Put())))&&
          SUCCEEDED(device5->CreateFence(0,D3D11_FENCE_FLAG_NONE,__uuidof(ID3D11Fence),reinterpret_cast<void**>(lease->done.Put()))),"real source-read completion fence");
    lease->texture.p=gpu.p;gpu->AddRef();lease->opaque=std::make_shared<GPUFrame::OpaqueCopy>();
    Check(lease->opaque->Create(state.device)&&SUCCEEDED(state.device->CreateShaderResourceView(gpu.p,nullptr,lease->srv.Put())),"prepare real alpha-normalizing quad upload");
    {
        WatchFlush watch(renderer.context);calls.clear();
        Check(renderer.Upload(0,pixels.data(),width*4)&&renderer.Upload(0,nullptr,width*4,gpu.p)&&
              renderer.Upload(0,nullptr,width*4,gpu.p,lease,true),"direct CPU, private GPU, and leased stereo writes succeed");
        Check(calls=="AIFRAIFRAIFR"&&flushCalls==3,"all direct writes acquire, wait, flush, and release once");
    }
    for(const auto& image:chain->images)Check(Read(image.texture)==pixels,"all encoded RGB bytes reach the acquired image directly");
    Check(Read(chain->texture)==sentinel&&renderer.xrDirectImageWrites==3&&lease->used,"release writes bypass the bridge and mark leased source for fencing");
    Check(renderer.Upload(0,nullptr,width*4,gpu.p,lease,false),"alpha-blended quad still uses the opaque source shader");
    auto opaque=pixels;for(unsigned i=3;i<opaque.size();i+=4)opaque[i]=255;
    Check(Read(chain->images[0].texture)==opaque&&Read(chain->texture)==opaque&&renderer.xrDirectImageWrites==3,"quad and mirror retain opaque alpha and correct colour");
    auto sectionOwner=lease->section;lease.reset();Check(slot.state==GPUFrame::Free,"GPU source slot retires through its real D3D11 fence");
    recorderEnabled=true;Check(renderer.Upload(0,pixels.data(),width*4)&&Read(chain->texture)==pixels&&renderer.xrDirectImageWrites==3,"recording-enabled host keeps the durable mirror source current");
    releaseMode=wasRelease;recorderEnabled=wasRecording;runtimeImageCount=originalCount;state.format=originalFormat;
}
void CheckStereoArray(){
    const auto fmt=state.format;const bool recording=recorderEnabled;
    state.format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;recorderEnabled=false;
    Renderer r;Bind(r);constexpr unsigned w=32,h=16;
    rejectArray=true;
    Check(r.EnsureChains(w,h,true)&&!r.stereoArray&&r.chains[0]!=r.chains[1],"array refusal falls back to two chains");
    r.CloseChains();rejectArray=false;
    Check(r.EnsureChains(w,h,true)&&r.stereoArray&&r.chains[0]==r.chains[1],"stereo projection shares one acquired image");
    auto* chain=reinterpret_cast<Chain*>(r.chains[0]);CapturedEye pair[2]{};
    for(unsigned i=0;i<2;++i){
        auto& e=pair[i];e.metadata.width=w;e.metadata.height=h;e.metadata.stride=w*4;
        e.pixels.assign(w*h*4,i?181:23);
        r.layer.Fov[i]={1,1,1,1};r.layer.RenderPose[i].Orientation.w=1;
    }
    calls.clear();
    Check(UploadStereoArray(r,pair)&&calls=="AIR","one acquire/wait/release covers both eyes");
    auto* image=chain->images[0].texture;
    Check(Read(image)==pair[0].pixels&&Read(image,1)==pair[1].pixels,"left and right have different correct pixels");
    Check(r.SubmitStereo(state.displayTime*1e-9)&&lastProjection.size()==2&&
          lastProjection[0].subImage.swapchain==lastProjection[1].subImage.swapchain&&
          lastProjection[0].subImage.imageArrayIndex==0&&lastProjection[1].subImage.imageArrayIndex==1,
          "exact projection layer slice indices");
    ovrSessionStatus status{};Check(r.Status(status),"restart mock frame");
    pair[1].pixels.clear();calls.clear();
    Check(!UploadStereoArray(r,pair)&&calls.empty(),"missing right eye cannot overwrite the left slice");
    D3D11_TEXTURE2D_DESC desc{};image->GetDesc(&desc);desc.ArraySize=1;
    for(unsigned i=0;i<2;++i){
        auto& e=pair[i];e.pixels.assign(w*h*4,i?67:130);
        const D3D11_SUBRESOURCE_DATA data{e.pixels.data(),w*4,0};
        ID3D11Texture2D* gpu=nullptr;
        Check(SUCCEEDED(state.device->CreateTexture2D(&desc,&data,&gpu)),"private GPU eye");
        e.gpuImage.reset(gpu,[](ID3D11Texture2D* tex){tex->Release();});e.transport=VRIPC::kGPU;
    }
    Check(UploadStereoArray(r,pair)&&Read(image)==pair[0].pixels&&Read(image,1)==pair[1].pixels,"second pair replaces both GPU slices");
    // Arm Record after the headset has already committed a stereo array.
    // Reopening it on the same swapchain must refresh the selected eye.
    const bool savedRelease=releaseMode;releaseMode=true;
    for(unsigned side:{0u,1u,0u}){
        MirrorDesc md{};md.Width=w;md.Height=h;md.MirrorOptions=side?4:2;
        ovrMirrorTexture value=nullptr;
        Check(OVR_SUCCESS(CreateMirror(nullptr,nullptr,&md,&value)),"start recording on an existing array");
        auto* mirror=reinterpret_cast<Mirror*>(value);
        const ovrLayerHeader* layers[]={&r.layer.Header};
        r.layer.Fov[0]=r.layer.Fov[1]={.5f,.5f,1,1};
        for(unsigned step=0;step<3;++step){
            for(unsigned i=0;i<2;++i){
                auto& eye=pair[i];
                eye.pixels.assign(w*h*4,static_cast<unsigned char>(27+step*31+i*73));
                for(unsigned at=3;at<eye.pixels.size();at+=4)eye.pixels[at]=255;
                state.context->UpdateSubresource(eye.gpuImage.get(),0,nullptr,eye.pixels.data(),w*4,0);
            }
            calls.clear();
            Check(UploadStereoArray(r,pair)&&calls=="AIR","recording keeps one acquire for two eyes");
            Check(state.MirrorLayers(layers,1)&&Read(mirror->texture)==pair[side].pixels,
                  "recording follows the requested live GPU array slice");
            Check(Read(image)==pair[0].pixels&&Read(image,1)==pair[1].pixels,
                  "recording does not mix headset eye images");
        }
        DestroyMirror(nullptr,value);
    }
    {
        // Drive the actual capture ring and recorder mapping through repeated
        // F10/F11 requests without starting a game or acquiring a headset.
        const DWORD pid=0x72000000u+GetCurrentProcessId();
        wchar_t name[100]{};RecordingIPC::MappingName(name,100,pid);
        const HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(RecordingIPC::Shared),name);
        Check(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS,"private array recorder mapping");
        auto* data=static_cast<RecordingIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(RecordingIPC::Shared)));
        Check(data!=nullptr,"map array recorder channel");
        data->magic=RecordingIPC::Magic;data->version=RecordingIPC::Version;data->bytes=sizeof(*data);data->gamePid=pid;
        RecordingMirror::Capture capture(pid);
        const ovrLayerHeader* layers[]={&r.layer.Header};
        unsigned now=1500,submitted=0;
        auto tick=[&]{capture.Tick(nullptr,r.session,state.device,state.context,now,1,++submitted,true);now+=20;};
        for(unsigned side:{0u,1u,0u}){
            auto& request=data->request;
            request.sequence=1;request.heartbeatTick=now;request.recorderPid=GetCurrentProcessId();
            request.eye=side;request.fps=60;request.width=128;request.height=64;request.sequence=2;
            tick();
            Check(state.mirrors.size()==1&&r.DirectOpenXRImage(),"Record preserves direct paired transport");
            const auto before=data->response.frameId;
            unsigned previous=0;
            for(unsigned step=0;step<6;++step){
                const unsigned expected=46+side*75+step*13;
                auto& eye=pair[side];
                for(unsigned at=0;at<eye.pixels.size();at+=4)eye.pixels[at]=static_cast<unsigned char>(expected);
                state.context->UpdateSubresource(eye.gpuImage.get(),0,nullptr,eye.pixels.data(),w*4,0);
                Check(UploadStereoArray(r,pair)&&state.MirrorLayers(layers,1),"render array into recording mirror");
                tick();
                if(step==0)Check(data->response.frameId==before,"no blank startup image");
                else Check(data->response.frameId==before+step&&data->response.width==128&&data->response.height==64&&
                           data->pixels[(32*128+64)*4]==previous,"published recorder pixels advance with selected eye");
                previous=expected;
                // Wait only in the fixture to make the previous copy deterministic.
                state.context->Flush();Read(state.mirrors.front()->texture);
            }
            // Drain the last GPU copy, then continue presenting the held
            // stereo pair. There should be no further 1080p readback.
            tick();
            const auto held=data->response.frameId;
            for(unsigned repeat=0;repeat<3;++repeat){
                Check(state.MirrorLayers(layers,1)&&!state.mirrors.front()->ready,"held pair has no new recording copy");
                tick();
                Check(data->response.frameId==held,"held pair retires once");
            }
            data->demandTag=RecordingIPC::DemandTag;
            data->readerTick=now-180;
            tick();
            Check(state.mirrors.front()->paused,"slow recorder pauses mirror only");
            Check(UploadStereoArray(r,pair)&&state.MirrorLayers(layers,1)&&
                  Read(image)==pair[0].pixels&&Read(image,1)==pair[1].pixels,"stalled encoder leaves both eyes live");
            data->readerTick=now;
            tick();
            Check(!state.mirrors.front()->paused&&!state.mirrors.front()->ready,"resume waits for a fresh pair");
            Check(UploadStereoArray(r,pair)&&state.MirrorLayers(layers,1),"first live projection after idle");
            tick();state.context->Flush();Read(state.mirrors.front()->texture);tick();
            Check(data->response.frameId==held+1&&data->pixels[(32*128+64)*4]==previous,"resumed reader receives selected eye");
            data->demandTag=0;
            request.sequence=3;request.heartbeatTick=0;request.sequence=4;
            tick();Check(state.mirrors.empty()&&r.stereoArray,"stop releases only the recording bridge");
            now+=550;
        }
        capture.Close();UnmapViewOfFile(data);CloseHandle(mapping);
    }
    {
        KL2Spectator::Window spectator;
        Check(spectator.Open(state.device,false),"create hidden DXGI spectator on test device");
        const ovrLayerHeader* layers[]={&r.layer.Header};
        Check(UploadStereoArray(r,pair)&&state.MirrorLayers(layers,1),"render selected projection to desktop GPU window");
        auto* preview=state.mirrors.front();
        Check(preview->width==1920&&preview->height==1080&&preview->eye==0&&preview->ready,
              "spectator is a rectilinear left eye");
        const auto frame=Read(preview->texture);
        const auto centre=(540*1920+960)*4;
        Check(frame[centre]==pair[0].pixels[0]&&Read(image)==pair[0].pixels&&Read(image,1)==pair[1].pixels,
              "desktop preview shows the left eye and retains both headset slices");
        spectator.Tick();
        Check(spectator.Active(),"presenting the desktop swapchain preserves the preview");
        spectator.Close();
        Check(state.mirrors.empty()&&r.stereoArray,"closing the preview leaves headset swapchain live");
    }
    releaseMode=savedRelease;
    Check(r.Upload(0,pair[1].pixels.data(),w*4)&&Read(image)==pair[1].pixels,"menu writes array slice zero");
    for(unsigned i=0;i<7;++i)state.ObserveEnd(true,70000);
    Check(!RecoverSlowSubmission(r,true),"short stall does not tear down images");
    state.ObserveEnd(true,70000);
    Check(!RecoverSlowSubmission(r,false)&&RecoverSlowSubmission(r,true)&&r.xrRebuilds==1&&
          r.EnsureChains(w,h,true)&&!r.stereoArray,"replace both chains only for a fresh pair after sustained slow ends");
    state.slowEnds=8;Check(!RecoverSlowSubmission(r,true),"no repeated chain churn");state.slowEnds=0;
    state.format=fmt;recorderEnabled=recording;
}
struct Shared9Source {
    std::shared_ptr<SharedD3D9::Section> section;
    unsigned width,height;
    Shared9Source(unsigned w,unsigned h):width(w),height(h){
        section=SharedD3D9::OpenSection(GetCurrentProcessId(),SharedD3D9::Born(GetCurrentProcess()),true);
        Check(bool(section),"private Shared9 source identity");
    }
    void Start(GPUFrame::Consumer& gpu){
        Check(gpu.opaque->Create(state.device)&&gpu.shared9.Open(GetCurrentProcessId(),state.device,state.context,true),"start Shared9 consumer on XR adapter");
        gpu.direct=true;auto& request=section->shared->source;
        InterlockedIncrement(&request.sequence);++request.request;request.width=width;request.height=height;request.adapter=gpu.shared9.adapter;
        InterlockedIncrement(&request.sequence);
        Check(gpu.Tick()&&gpu.shared9.Active(),"real Shared9 allocation and offer");
    }
    VRIPC::EyeMetadata Publish(unsigned slot,unsigned frame,unsigned kind=VRIPC::kSceneFrame){
        auto& shared=*section->shared;auto& s=shared.slots[slot];
        Check(SharedD3D9::Change(s,shared.offer.generation,SharedD3D9::Free,SharedD3D9::Writing),"publish only into free Shared9 slot");
        VRIPC::EyeMetadata m{};m.width=width;m.height=height;m.stride=width*4;m.frameId=frame;m.poseValid=kind;m.tick=GetTickCount();
        m.sensorTime=1;m.headOrientation[3]=1;for(auto& f:m.fov)f=1;
        s.metadata=m;s.mask=kind==VRIPC::kSceneFrame?1u<<(slot/SharedD3D9::PerEye):3u;s.epoch=1;++s.serial;
        Check(SharedD3D9::Change(s,shared.offer.generation,SharedD3D9::Writing,SharedD3D9::Ready),"completed Shared9 publication");return m;
    }
};
void CheckShared9Direct(){
    using namespace SharedD3D9;
    constexpr unsigned w=32,h=16,r=PerEye;
    const auto oldFormat=state.format;const bool recording=recorderEnabled,release=releaseMode;
    const auto savedError=state.error;char savedMessage[sizeof(state.message)];std::memcpy(savedMessage,state.message,sizeof(savedMessage));
    state.format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;recorderEnabled=false;releaseMode=false;
    Renderer renderer;Bind(renderer);Check(renderer.EnsureChains(w,h)&&renderer.DirectOpenXRImage(),"Shared9 direct projection eligibility");
    Shared9Source source(w,h);auto& mapping=*source.section->shared;
    unsigned char left[w*h*4],right[w*h*4];for(unsigned i=0;i<sizeof(left);++i){left[i]=static_cast<unsigned char>(i*3);right[i]=static_cast<unsigned char>(i*5+17);}
    VRIPC::EyeMetadata metadata[2]{};ID3D11Texture2D* images[2]{},*preserve[2]{};
    std::shared_ptr<GPUFrame::ImageLease> leases[2];
    std::shared_ptr<Consumer::Generation> previous;
    {
        GPUFrame::Consumer gpu;source.Start(gpu);
        auto take=[&](bool direct){return gpu.ReadLatestScenePair(0,0,1,metadata,images,leases,preserve,direct);};
        source.Publish(0,20);Check(!take(true)&&Load(mapping.slots[0].state)==Ready,"partial Shared9 pair remains unpublished");
        source.Publish(r,21);
        state.context->UpdateSubresource(gpu.shared9.active->texture[0].p,0,nullptr,left,w*4,0);
        state.context->UpdateSubresource(gpu.shared9.active->texture[r].p,0,nullptr,right,w*4,0);
        VRIPC::SharedFrames announced{};announced.gamePid=GetCurrentProcessId();
        for(unsigned eye=0;eye<2;++eye){auto& e=announced.eyes[eye];e.sequence=2;e.transport=VRIPC::kGPU;e.transportEpoch=1;e.metadata=mapping.slots[eye*r].metadata;}
        CapturedEye captured[2]{};bool changed[2]{};
        ReadEyes(announced,captured,0,changed,&gpu,true,renderer.releaseUploadedSources&&renderer.DirectOpenXRImage());
        Check(changed[0]&&changed[1]&&MatchingSceneEyes(captured),"normal host reader acquired one complete shared projection");
        for(unsigned eye=0;eye<2;++eye){images[eye]=captured[eye].gpuImage.get();leases[eye]=std::move(captured[eye].gpuLease);captured[eye].gpuImage.reset();}
        Check(leases[0]&&leases[1]&&images[0]==gpu.shared9.active->texture[0].p&&images[1]==gpu.shared9.active->texture[r].p,"both acquired images alias shared ring only for a full scene pair");
        rejectAcquire=true;Check(!renderer.Upload(0,nullptr,w*4,images[0],leases[0],true),"failed XR acquisition cancels an unsubmitted shared read");rejectAcquire=false;
        for(auto& lease:leases)lease.reset();
        Check(Load(mapping.slots[0].state)==Ready&&Load(mapping.slots[r].state)==Ready&&take(true),"failure returns both unused slots for retry");
        for(unsigned eye=0;eye<2;++eye){
            Check(renderer.Upload(eye,nullptr,w*4,images[eye],leases[eye],true),"direct shared source copied to OpenXR image");
            const auto* expected=eye?right:left;auto* chain=reinterpret_cast<Chain*>(renderer.chains[eye]);
            const auto pixels=Read(chain->images[(nextImageIndex[chain->handle]-1)%chain->images.size()].texture);
            Check(!std::memcmp(pixels.data(),expected,pixels.size()),"both independent encoded eye images retain every byte");
            leases[eye].reset();
        }
        Check(Load(mapping.slots[0].state)==ReadPending&&Load(mapping.slots[r].state)==ReadPending,"queued shared reads must pass through per-slot GPU events");
        auto drain=[&]{const auto start=GetTickCount();while(!gpu.shared9.active->Poll()&&GetTickCount()-start<2000)SwitchToThread();
            Check(gpu.shared9.active->Poll(),"Shared9 completion event retired");};
        drain();
        for(unsigned eye=0;eye<2;++eye){state.context->UpdateSubresource(gpu.shared9.active->texture[eye*r].p,0,nullptr,eye?left:right,w*4,0);
            auto* chain=reinterpret_cast<Chain*>(renderer.chains[eye]);const auto pixels=Read(chain->images[(nextImageIndex[chain->handle]-1)%chain->images.size()].texture);
            Check(!std::memcmp(pixels.data(),eye?right:left,pixels.size()),"held projection survives producer reuse of both slots");}
        {
            Renderer array;Bind(array);
            Check(array.EnsureChains(w,h,true)&&array.stereoArray,"paired Shared9 host");
            source.Publish(0,22);source.Publish(r,23);
            ReadEyes(announced,captured,0,changed,&gpu,true,true);
            Check(changed[0]&&changed[1]&&MatchingSceneEyes(captured)&&captured[0].gpuLease&&captured[1].gpuLease,
                  "both leases acquired before opening the array");
            rejectAcquire=true;
            Check(!UploadStereoArray(array,captured)&&!captured[0].gpuLease->used&&!captured[1].gpuLease->used,
                  "unavailable array consumes neither source");
            rejectAcquire=false;calls.clear();
            Check(UploadStereoArray(array,captured)&&calls=="AIR"&&captured[0].gpuLease->used&&captured[1].gpuLease->used,
                  "one XR release covers both Shared9 reads");
            Check(ReleaseUploadedSources(captured)==2&&Load(mapping.slots[0].state)==ReadPending&&
                  Load(mapping.slots[r].state)==ReadPending,"both copies retire only after source GPU fences");
            drain();
            auto* chain=reinterpret_cast<Chain*>(array.chains[0]);
            auto* held=chain->images[0].texture;
            for(unsigned i=0;i<2;++i){
                state.context->UpdateSubresource(gpu.shared9.active->texture[i*r].p,0,nullptr,i?right:left,w*4,0);
                const auto pixels=Read(held,i);
                Check(!std::memcmp(pixels.data(),i?left:right,pixels.size()),"both array slices survive immediate producer reuse");
            }
        }
        const auto panel=source.Publish(0,24,VRIPC::kUiFrame);VRIPC::EyeMetadata shown{};ID3D11Texture2D* panelImage=nullptr;std::shared_ptr<GPUFrame::ImageLease> panelLease;
        Check(gpu.ReadLatestPanel(0,0,1,panel,shown,panelImage,panelLease)&&!panelLease&&panelImage!=images[0],"scene to panel uses its durable opaque image");
        const auto panelPixels=Read(panelImage);bool opaque=true;for(unsigned i=3;i<panelPixels.size();i+=4)opaque=opaque&&panelPixels[i]==255;
        Check(opaque,"panel alpha stays opaque on a scene to menu transition");
        drain();source.Publish(0,26);source.Publish(r,27);
        recorderEnabled=true;Check(!renderer.DirectOpenXRImage()&&take(false)&&!leases[0]&&!leases[1],"recording reads both durable eye images");
        drain();recorderEnabled=false;source.Publish(0,28);source.Publish(r,29);
        Check(take(true)&&leases[0]&&leases[1],"panel to projection restores both direct sources");
        previous=leases[0]->shared9;
        Check(renderer.Upload(0,nullptr,w*4,images[0],leases[0],true),"left upload queued before consumer shutdown");
    }
    {
        GPUFrame::Consumer restarted;source.Start(restarted);
        source.Publish(0,30);source.Publish(r,31);
        for(auto& lease:leases)lease.reset();
        Check(previous->leases==0&&Load(mapping.slots[0].state)==Ready&&Load(mapping.slots[r].state)==Ready,
              "late used and unused lease destructors preserve restarted producer slots");
        const auto start=GetTickCount();while(!previous->Poll()&&GetTickCount()-start<2000)SwitchToThread();
        Check(previous->Poll()&&Load(mapping.slots[0].state)==Ready,"stale GPU completion cannot free a new generation");
    }
    state.format=oldFormat;recorderEnabled=recording;releaseMode=release;
    state.error=savedError;std::memcpy(state.message,savedMessage,sizeof(savedMessage));
}
void CheckDirectGpuBridge(){
    // Exercise the real upload shader/target and XR blitter without requiring
    // shared-fence support from the fake-runtime WARP fixture. The CPU upload
    // supplies a colour baseline for all supported runtime target formats.
    constexpr unsigned width=32,height=16;
    std::vector<unsigned char> pixels(width*height*4),opaquePixels;
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const auto at=(y*width+x)*4;
        pixels[at]=static_cast<unsigned char>(x*7);pixels[at+1]=static_cast<unsigned char>(y*13);
        pixels[at+2]=static_cast<unsigned char>((x+y)*5);pixels[at+3]=static_cast<unsigned char>((x*11+y*3)%256);}
    opaquePixels=pixels;for(std::size_t at=3;at<opaquePixels.size();at+=4)opaquePixels[at]=255;
    D3D11_TEXTURE2D_DESC sourceDesc{};sourceDesc.Width=width;sourceDesc.Height=height;
    sourceDesc.MipLevels=sourceDesc.ArraySize=sourceDesc.SampleDesc.Count=1;sourceDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    sourceDesc.Usage=D3D11_USAGE_IMMUTABLE;sourceDesc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{pixels.data(),width*4,0};
    GPUFrame::Object<ID3D11Texture2D> source;GPUFrame::Object<ID3D11ShaderResourceView> sourceView;
    Check(SUCCEEDED(state.device->CreateTexture2D(&sourceDesc,&data,source.Put()))&&
        SUCCEEDED(state.device->CreateShaderResourceView(source.p,nullptr,sourceView.Put())),"real BGRA GPU source with non-opaque alpha");
    GPUFrame::OpaqueCopy copy;Check(copy.Create(state.device),"production opaque GPU upload shader");
    const auto savedFormat=state.format;const auto createdBefore=chainsCreated,destroyedBefore=chainsDestroyed,targetsBefore=retiredTargets;
    ID3D11Buffer* immutableGeometry=nullptr;
    for(const auto format:{DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM,
                          DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM}){
        state.format=format;ovrTextureSwapChainDesc desc{};desc.Width=width;desc.Height=height;ovrTextureSwapChain value=nullptr;
        Check(OVR_SUCCESS(CreateChain(nullptr,nullptr,&desc,&value)),"create GPU-upload bridge for BGRA/RGBA and sRGB/UNORM runtime formats");
        auto* chain=reinterpret_cast<Chain*>(value);
        Check(chain->targets.size()==chain->images.size()&&chain->targets[0],"cache one RTV for every enumerated runtime image at chain creation");
        auto* cachedTarget=chain->targets[0];watchedChains[chain->handle]=chain;
        D3D11_RENDER_TARGET_VIEW_DESC runtimeTarget{};cachedTarget->GetDesc(&runtimeTarget);
        Check(runtimeTarget.Format==format,"cached runtime RTV retains the negotiated BGRA/RGBA and sRGB/UNORM format");
        state.context->UpdateSubresource(chain->texture,0,nullptr,opaquePixels.data(),width*4,0);
        Check(OVR_SUCCESS(CommitChain(nullptr,value)),"CPU fallback colour baseline through the production XR commit");
        ID3D11Buffer* geometry=nullptr;UINT stride=0,offset=0;state.context->IAGetVertexBuffers(0,1,&geometry,&stride,&offset);
        D3D11_BUFFER_DESC geometryDesc{};if(geometry)geometry->GetDesc(&geometryDesc);
        Check(geometry&&geometryDesc.Usage==D3D11_USAGE_IMMUTABLE&&!geometryDesc.CPUAccessFlags&&stride==sizeof(Blitter::Vertex)&&offset==0,
            "actual full-eye commit binds immutable geometry and requires no vertex Map/Unmap");
        if(!immutableGeometry){immutableGeometry=geometry;immutableGeometry->AddRef();}
        Check(geometry==immutableGeometry,"all eye chains reuse the same immutable full-image vertex buffer");KL2OpenXR::Release(geometry);
        const auto baseline=Read(images[chain->handle]);
        GPUFrame::UploadTarget target;
        Check(target.Create(state.device,chain->texture)&&target.rtv.p&&!target.intermediate.p,
            "OpenXR bridge accepts the production direct GPU target without an intermediate texture or copy");
        D3D11_RENDER_TARGET_VIEW_DESC rtv{};target.rtv->GetDesc(&rtv);
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};chain->view->GetDesc(&srv);
        Check(rtv.Format==DXGI_FORMAT_B8G8R8A8_UNORM&&srv.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
            "direct upload avoids double sRGB encoding while the durable XR source retains its sRGB view");
        copy.Draw(state.context,sourceView.p,target.rtv.p,width,height);
        Check(Read(chain->texture)==opaquePixels,"direct GPU upload preserves every BGRA pixel and makes source alpha opaque");
        Check(OVR_SUCCESS(CommitChain(nullptr,value))&&Read(images[chain->handle])==baseline,
            "direct GPU upload and CPU fallback compose identical XR pixels for every runtime format");
        Check(chain->targets[0]==cachedTarget,"repeated acquired-image commits retain the cached RTV identity");
        const auto handle=chain->handle;DestroyChain(nullptr,value);
        Check(images.find(handle)==images.end(),"GPU-upload bridge recreation releases its private XR image");
    }
    KL2OpenXR::Release(immutableGeometry);
    Check(chainsCreated-createdBefore==4&&chainsDestroyed-destroyedBefore==4&&retiredTargets-targetsBefore==4&&watchedChains.empty(),
        "four format/chain recreations retire every cached target before destroying each runtime image");
    state.format=savedFormat;
}
void CheckCachedMirror(){
    constexpr unsigned width=32,height=16;std::vector<unsigned char> pixels(width*height*4);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const auto at=(y*width+x)*4;
        pixels[at]=static_cast<unsigned char>(x*7);pixels[at+1]=static_cast<unsigned char>(y*13);
        pixels[at+2]=static_cast<unsigned char>((x+y)*5);pixels[at+3]=255;}
    const auto createdBefore=chainsCreated,destroyedBefore=chainsDestroyed,targetsBefore=retiredTargets;
    const auto mirrorsBefore=state.mirrors.size();ovrTextureSwapChainDesc desc{};desc.Width=width;desc.Height=height;
    ovrTextureSwapChain value=nullptr;runtimeImageCount=3;
    Check(OVR_SUCCESS(CreateChain(nullptr,nullptr,&desc,&value)),"create a three-image runtime swapchain for cached-target rotation");runtimeImageCount=1;
    auto* chain=reinterpret_cast<Chain*>(value);watchedChains[chain->handle]=chain;
    Check(chain->targets.size()==3&&chain->targets[0]!=chain->targets[1]&&chain->targets[1]!=chain->targets[2],
        "each rotating runtime image has its own persistent target view");
    for(unsigned index=0;index<3;++index){pixels[0]=static_cast<unsigned char>(17+index*19);
        state.context->UpdateSubresource(chain->texture,0,nullptr,pixels.data(),width*4,0);
        Check(OVR_SUCCESS(CommitChain(nullptr,value))&&Read(chain->images[index].texture)==pixels,
            "acquired index selects its own cached target and preserves every patterned sRGB pixel");}
    MirrorDesc mirrorDesc{};mirrorDesc.Width=width;mirrorDesc.Height=height;ovrMirrorTexture mirrorValue=nullptr;
    Check(OVR_SUCCESS(CreateMirror(nullptr,nullptr,&mirrorDesc,&mirrorValue)),"create a persistent recording mirror target");
    auto* mirror=reinterpret_cast<Mirror*>(mirrorValue);auto* cachedTarget=mirror->target;
    Check(cachedTarget!=nullptr,"recording mirror caches its RTV at creation");
    ovrLayerEyeFov projection{};projection.Header.Type=ovrLayerType_EyeFov;
    for(unsigned eye=0;eye<2;++eye){projection.ColorTexture[eye]=value;projection.Viewport[eye]={{0,0},{width,height}};
        projection.Fov[eye]={.5f,.5f,1,1};projection.RenderPose[eye].Orientation.w=1;}
    const ovrLayerHeader* projectionLayers[]={&projection.Header};
    Check(state.MirrorLayers(projectionLayers,1)&&Read(mirror->texture)==pixels,
        "cached mirror projection preserves orientation, aspect and exact patterned sRGB pixels");
    Check(state.MirrorLayers(projectionLayers,1)&&mirror->target==cachedTarget&&Read(mirror->texture)==pixels,
        "repeated mirror composition reuses its target without changing pixels");
    ID3D11Buffer* geometry=nullptr;UINT stride=0,offset=0;state.context->IAGetVertexBuffers(0,1,&geometry,&stride,&offset);
    D3D11_BUFFER_DESC geometryDesc{};if(geometry)geometry->GetDesc(&geometryDesc);
    Check(geometry&&geometryDesc.Usage==D3D11_USAGE_DYNAMIC,"cropped/perspective mirror quads retain their dynamic geometry path");KL2OpenXR::Release(geometry);
    ovrLayerQuad quad{};quad.Header.Type=ovrLayerType_Quad;quad.ColorTexture=value;quad.Viewport={{0,0},{width,height}};
    quad.QuadPoseCenter.Orientation.z=1;quad.QuadPoseCenter.Position.z=-1;quad.QuadSize={2,1};
    const ovrLayerHeader* rotatedLayers[]={&projection.Header,&quad.Header};auto reversed=pixels;
    for(unsigned at=0;at<width*height;++at)for(unsigned channel=0;channel<4;++channel)reversed[at*4+channel]=pixels[(width*height-1-at)*4+channel];
    const auto beforeIdle=Read(mirror->texture);
    mirror->paused=true;
    Check(state.MirrorLayers(rotatedLayers,2)&&Read(mirror->texture)==beforeIdle,
        "a blocked reader can skip the mirror without losing its texture");
    mirror->paused=false;
    Check(state.MirrorLayers(rotatedLayers,2)&&Read(mirror->texture)==reversed,
        "perspective mirror quad retains its 180-degree rotation and alpha-layer composition");
    for(unsigned at=0;at<width*height;++at){pixels[at*4]=30;pixels[at*4+1]=70;pixels[at*4+2]=110;pixels[at*4+3]=128;}
    state.context->UpdateSubresource(chain->texture,0,nullptr,pixels.data(),width*4,0);
    Check(state.MirrorLayers(rotatedLayers,2),"compose premultiplied alpha quad through the cached mirror target");
    const auto alphaPixels=Read(mirror->texture);bool alphaCorrect=true;
    const auto blended=[](unsigned value){const double encoded=value/255.0,linear=encoded<=.04045?encoded/12.92:std::pow((encoded+.055)/1.055,2.4);
        const double result=linear*(2-128/255.0);return static_cast<int>(std::lround(255*(result<=.0031308?result*12.92:1.055*std::pow(result,1/2.4)-.055)));};
    const int expected[4]={blended(30),blended(70),blended(110),192};
    for(unsigned at=0;at<width*height;++at)for(unsigned channel=0;channel<4;++channel)
        if(std::abs(static_cast<int>(alphaPixels[at*4+channel])-expected[channel])>1)alphaCorrect=false;
    Check(alphaCorrect,"cached mirror keeps linear sRGB blending and premultiplied source alpha for every pixel");
    DestroyMirror(nullptr,mirrorValue);
    mirrorDesc.Width=16;Check(OVR_SUCCESS(CreateMirror(nullptr,nullptr,&mirrorDesc,&mirrorValue)),"recreate mirror with a different aspect ratio");mirror=reinterpret_cast<Mirror*>(mirrorValue);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const auto at=(y*width+x)*4;
        pixels[at]=static_cast<unsigned char>(x*7);pixels[at+1]=static_cast<unsigned char>(y*13);pixels[at+2]=static_cast<unsigned char>((x+y)*5);pixels[at+3]=255;}
    state.context->UpdateSubresource(chain->texture,0,nullptr,pixels.data(),width*4,0);
    for(unsigned eye=0;eye<2;++eye){projection.Viewport[eye]={{8,0},{16,height}};projection.Fov[eye]={1,1,1,1};}
    std::vector<unsigned char> cropped(16*height*4);
    for(unsigned y=0;y<height;++y)std::memcpy(cropped.data()+y*16*4,pixels.data()+(y*width+8)*4,16*4);
    Check(state.MirrorLayers(projectionLayers,1)&&Read(mirror->texture)==cropped,
        "cached mirror keeps the projection viewport's cropped UVs after target resize");
    DestroyMirror(nullptr,mirrorValue);DestroyChain(nullptr,value);
    Check(chainsCreated-createdBefore==1&&chainsDestroyed-destroyedBefore==1&&retiredTargets-targetsBefore==3&&watchedChains.empty()&&
          state.mirrors.size()==mirrorsBefore&&extraImages.empty(),"rotating XR targets and both resized mirror targets retire cleanly");
}
void CheckFlatPanelGeometry(){
    // Exercise actual Renderer -> OpenXR layer conversion with a separate
    // owned pair, leaving the surrounding stereo/held-frame checks intact.
    const auto savedHmd=state.hmd;const auto leftEye=state.eyes[0],rightEye=state.eyes[1];
    state.eyes[0].Fov={.53f,.42f,.48f,.60f};state.eyes[1].Fov={.49f,.58f,.57f,.44f};
    for(unsigned eye=0;eye<2;++eye)state.hmd.DefaultEyeFov[eye]=state.eyes[eye].Fov;
    {
        Renderer renderer;Bind(renderer);ovrSessionStatus status{};XrExtent2Df initialSize{};
        Check(renderer.panelDistance==2.4f,"new flat screens start at the farther2.4m default");
        unsigned iteration=0;
        for(const auto size:std::array<std::pair<unsigned,unsigned>,5>{{{128,72},{256,144},{128,96},{72,128},{384,216}}}){
            Check(renderer.EnsureChains(size.first,size.second),"graphics resize creates current menu/video/loading chains");
            std::vector<unsigned char> pixels(std::size_t(size.first)*size.second*4,255);
            Check(renderer.Upload(0,pixels.data(),size.first*4)&&renderer.Upload(1,pixels.data(),size.first*4),
                "upload actual resized flat images before changing presentation mode");
            Check(renderer.Status(status)&&renderer.SubmitScope()&&lastQuads.size()==1,
                "actual native optic submits an overscan quad before returning to a flat screen");
            const auto opticSize=lastQuads[0].size;
            // Retire all cached geometry too, not only the usual optic size.
            renderer.quad.QuadPoseCenter.Position={8,9,-.1f};renderer.quad.QuadPoseCenter.Orientation={0,.6f,0,.8f};
            renderer.quad.Viewport={{3,4},{5,6}};renderer.quad.Header.Flags=0;
            Check(renderer.Status(status)&&renderer.SubmitQuad(0)&&lastQuads.size()==1,
                "actual flat screen submits after optic and stale viewport/pose state");
            const auto& panel=lastQuads[0];const auto* chain=reinterpret_cast<Chain*>(renderer.chains[0]);
            Check(panel.space==state.view&&panel.subImage.swapchain==chain->handle&&panel.subImage.imageArrayIndex==0&&
                  panel.subImage.imageRect.offset.x==0&&panel.subImage.imageRect.offset.y==0&&
                  panel.subImage.imageRect.extent.width==static_cast<int>(size.first)&&
                  panel.subImage.imageRect.extent.height==static_cast<int>(size.second),
                "submitted flat layer selects the complete current source image after every resize");
            Check(panel.pose.position.x==0&&panel.pose.position.y==0&&panel.pose.position.z==-2.4f&&
                  panel.pose.orientation.x==0&&panel.pose.orientation.y==0&&panel.pose.orientation.z==0&&panel.pose.orientation.w==1&&
                  renderer.quad.Header.Flags==(ovrLayerFlag_HighQuality|ovrLayerFlag_HeadLocked),
                "flat layer rebuilds centred head-locked geometry at2.4m without inherited pose or flags");
            Check(panel.size.width/(2*2.4f)<=.44f*.85f+.00001f&&panel.size.height/(2*2.4f)<=.42f*.85f+.00001f&&
                  std::fabs(panel.size.width/panel.size.height-float(size.first)/size.second)<.00001f,
                "actual submitted menu fits85percent of both eyes narrow asymmetric FOV without changing aspect");
            Check(panel.size.width<opticSize.width&&panel.size.height<opticSize.height,
                "returning from the optic discards its deliberate overscan in both axes");
            if(!iteration)initialSize={panel.size.width,panel.size.height};
            if(iteration==1)Check(std::fabs(panel.size.width-initialSize.width)<.00001f&&std::fabs(panel.size.height-initialSize.height)<.00001f,
                "same-aspect resolution change preserves actual angular flat-screen size");
            ++iteration;
        }
    }
    state.hmd=savedHmd;state.eyes[0]=leftEye;state.eyes[1]=rightEye;
}
}
int main(){
    using namespace XRFixture;using namespace KL2OpenXR;
    ConfigureApi();state.instance=Handle<XrInstance>();state.system=1;head.position.y=1.7f;
    ID3D11Device* device=nullptr;ID3D11DeviceContext* context=nullptr;D3D_FEATURE_LEVEL level{};
    Check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,&level,&context)),"private D3D11 WARP textures; no real runtime or HMD");
    Check(state.Attach(device),"production session/actions attached through private XR API");KL2OpenXR::Release(device);KL2OpenXR::Release(context);
    Check(profiles==5&&references.size()==3,"Quest/Index/Vive/WMR/HP controller bindings and floor/view spaces");
    {
        Renderer renderer;Bind(renderer);Source source;source.pid=GetCurrentProcessId();
        source.mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(VRIPC::SharedFrames),nullptr);
        source.shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(source.mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
        Check(source.shared!=nullptr,"isolated compact KL2 image header");std::memset(source.shared,0,sizeof(*source.shared));
        source.shared->magic=VRIPC::kMagic;source.shared->version=VRIPC::kVersion;source.shared->bytes=sizeof(*source.shared);source.shared->gamePid=source.pid;
        ovrSessionStatus status{};source.PublishConfiguration(renderer);Check(!source.shared->hostReady,"placeholder FOV cannot authorize native stereo");
        events.push_back(XR_SESSION_STATE_READY);events.push_back(XR_SESSION_STATE_FOCUSED);viewsValid=false;
        const auto pulse=InventoryFeedback::Pattern(InventoryFeedback::Cue::Draw);
        renderer.InventoryTap(1,pulse);
        Check(!hapticCalls,"no controller feedback before focus");
        Check(renderer.Status(status)&&!Configured(),"session starts without any game image");
        renderer.InventoryTap(0,pulse);
        renderer.InventoryTap(1,pulse);
        Check(hapticCalls==2,"both controls receive independent feedback");source.PublishConfiguration(renderer);
        Check(!source.shared->hostReady&&FinishIdle(),"invalid first views keep game waiting while XR frame ends");
        viewsValid=true;Check(renderer.Status(status)&&Configured(),"runtime tracked stereo calibrates actual IPD/FOV");source.PublishConfiguration(renderer);
        Check(source.shared->hostReady&&std::fabs(source.shared->eyeOffset[1][0]-source.shared->eyeOffset[0][0]-.064f)<1e-5f&&source.shared->eyeFov[0][0]!=source.shared->eyeFov[0][1],"real asymmetric eye calibration reaches game IPC");
        source.shared->recommendedWidth[0]=777;source.PublishConfiguration(renderer);Check(source.shared->recommendedWidth[0]==777,"published calibration remains immutable without a readiness boundary");
        head=Identity();head.position.y=1.7f;source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(source.lastHands.head.flags==3&&source.lastHands.hands[0].flags==3&&source.lastHands.hands[1].flags==3,"actual host publishes both tracked controllers to KL2 hands IPC");
        Check(source.lastHands.trigger[0]==.7f&&source.lastHands.grip[1]==.6f,"per-hand trigger and grip use common controller mapping");
        for(unsigned hand=0;hand<2;++hand){const auto& pose=source.lastHands.hands[hand];
            Check(std::fabs(pose.orientation[0])<1e-6f&&pose.orientation[3]==1.f,"90-degree-up grip orientation is not applied to pointing wrist");
            Check(std::fabs(pose.position[0]-(hand?.28f:-.28f))<1e-6f&&pose.position[1]==1.65f&&pose.position[2]==-.8f,"handle position retained while unusable aim position is ignored");}
        Check(!source.lastHands.velocityValid[0]&&!source.lastHands.velocityValid[1],"absent runtime velocity is not advertised as a known zero velocity");
        HandsIPC::Consumer channel;Check(channel.Open(source.pid),"native KL2 hands channel opens actual published packet");
        const XrQuaternionf profilesGrip[]={{.70710678f,0,0,.70710678f},{-.70710678f,0,0,.70710678f},{0,0,.70710678f,.70710678f},{0,0,-.70710678f,.70710678f},{0,0,0,1}};
        for(const auto grip:profilesGrip){
            gripOrientation=grip;Check(renderer.Status(status),"Touch/Index/Vive/WMR/HP profile grip-axis variation");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
            HandsIPC::Frame packet{};Check(channel.Read(packet,GetTickCount()),"actual pointer-free hands IPC packet reaches downstream math");
            for(unsigned hand=0;hand<2;++hand){
                const auto& pose=packet.hands[hand];Check(HandsMath::ValidPose(pose),"native hand validity accepts tracked aim/grip packet");
                const NativeCameraMath::Quat q{pose.orientation[0],pose.orientation[1],pose.orientation[2],pose.orientation[3]};
                float rotation[9];const NativeCameraMath::Vec3 axes[]={NativeCameraMath::Rotate(q,{1,0,0}),NativeCameraMath::Rotate(q,{0,1,0}),NativeCameraMath::Rotate(q,{0,0,1})};
                for(unsigned i=0;i<3;++i){rotation[i*3]=axes[i].x;rotation[i*3+1]=axes[i].y;rotation[i*3+2]=axes[i].z;}
                const NativeCameraMath::CameraPose camera{{{0,0,1},{0,1,0},{1,0,0}},{0,170,0}};NativeCameraMath::CameraPose target;
                Check(NativeHandsMath::ControllerTarget(camera,camera.position,{0,0,0,1},rotation,{pose.position[0],pose.position[1],pose.position[2]},
                    {packet.head.position[0],packet.head.position[1],packet.head.position[2]},hand,100,1.5f,target),"production rig target consumes published OpenXR orientation without another pitch conversion");
                Check(std::fabs(target.basis.right.x)<1e-5f&&std::fabs(target.basis.right.y)<1e-5f&&target.basis.right.z>.999f,"native wrist fingers remain forward rather than 90 degrees up");
                NativeCameraMath::Vec3 origin,tip;const float headQ[]={0,0,0,1},eye[]={0,0,0};
                Check(HandsMath::EyePoint(pose,hand,{0,0,0},headQ,packet.head.position,eye,origin)&&HandsMath::EyePoint(pose,hand,{.1f,0,0},headQ,packet.head.position,eye,tip)&&
                    std::fabs(tip.y-origin.y)<1e-5f&&tip.z-origin.z>.099f,"fallback hand geometry agrees with native rig pointing axis");
            }
        }
        velocityAvailable=true;Check(renderer.Status(status),"runtime grip velocity becomes available");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(source.lastHands.velocityValid[0]&&source.lastHands.linearVelocity[0][1]==-.2f,"real grip velocity retained for tracked throw/reload consumers");velocityAvailable=false;
        gripTracked[0]=false;Check(renderer.Status(status),"available left grip pose temporarily loses tracking");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(!HandsMath::ValidPose(source.lastHands.hands[0])&&HandsMath::ValidPose(source.lastHands.hands[1]),"available-but-untracked grip cannot drive native rig; other hand retained");gripTracked[0]=true;
        aimTracked[1]=false;Check(renderer.Status(status),"available right aim pose temporarily loses tracking");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(HandsMath::ValidPose(source.lastHands.hands[0])&&!HandsMath::ValidPose(source.lastHands.hands[1]),"available-but-untracked aim cannot drive native rig; other hand retained");aimTracked[1]=true;
        aimOrientation[0]={0,.70710678f,0,.70710678f};aimOrientation[1]={0,-.70710678f,0,.70710678f};
        Check(renderer.Status(status),"opposite per-hand pointing orientations sampled");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(source.lastHands.hands[0].orientation[1]>.7f&&source.lastHands.hands[1].orientation[1]<-.7f,"left/right aim orientations stay independent through actual IPC publisher");
        invalidAim[0]=true;Check(renderer.Status(status)&&!state.tracking.HandStatusFlags[0]&&state.tracking.HandStatusFlags[1],"invalid left aim never poisons right tracking");
        invalidAim[0]=false;gripPositionValid[1]=false;Check(renderer.Status(status)&&state.tracking.HandStatusFlags[0]&&!state.tracking.HandStatusFlags[1],"missing right grip position disables only right hand");
        gripPositionValid[1]=true;invalidGripPosition[0]=true;Check(renderer.Status(status)&&!state.tracking.HandStatusFlags[0]&&state.tracking.HandStatusFlags[1],"nonfinite runtime grip position rejected");
        invalidGripPosition[0]=false;aimOrientation[0]=aimOrientation[1]={0,0,0,1};Check(renderer.Status(status),"restore both controllers");
        CheckDirectGpuBridge();CheckCachedMirror();CheckGpuUploadFlush();CheckDirectImageWrites();CheckShared9Direct();CheckStereoArray();
        Check(renderer.EnsureChains(64,64),"actual common host creates OpenXR-backed chains");
        std::vector<unsigned char> blue(64*64*4);for(std::size_t i=0;i<blue.size();i+=4){blue[i]=255;blue[i+3]=255;}
        Check(renderer.Upload(0,blue.data(),64*4)&&renderer.Upload(1,blue.data(),64*4),"production upload acquires/waits/writes/releases both XR-owned images");
        Check(calls.find("AIRAIR")!=std::string::npos,"image ownership order retained");
        auto* left=reinterpret_cast<Chain*>(renderer.chains[0]);const auto gpu=Read(images[left->handle]);Check(gpu[0]>250&&gpu[1]<3&&gpu[2]<3,"actual WARP blit preserves BGRA source colour");
        for(unsigned eye=0;eye<2;++eye){renderer.layer.Fov[eye]=renderer.eyeDescription[eye].Fov;renderer.layer.RenderPose[eye].Orientation.w=1;renderer.layer.RenderPose[eye].Position=renderer.eyeDescription[eye].HmdToEyeOffset;}
        Check(renderer.SubmitStereo(state.displayTime*1e-9)&&lastProjection.size()==2&&projectionSpace==state.world,"both native eye images submit one tracked stereo projection");
        CapturedEye captured[2]{};
        for(unsigned eye=0;eye<2;++eye){auto& f=captured[eye].metadata;f.poseValid=VRIPC::kSceneFrame;f.frameId=20+eye;
            f.width=f.height=64;f.stride=256;f.sensorTime=1;f.tick=10+eye;f.headOrientation[3]=1;
            for(auto& v:f.fov)v=1;captured[eye].uploaded=true;}
        Check(MatchingSceneEyes(captured),"one pose and generation identifies a complete CPU stereo pair");
        captured[1].transportEpoch=1;Check(!MatchingSceneEyes(captured),"matching IDs from different generations cannot form a projection");
        captured[0].transportEpoch=1;captured[1].metadata.headPosition[0]=1;Check(!MatchingSceneEyes(captured),"matching IDs with different sampled heads cannot form a projection");
        renderer.SetRenderMode("scene");bool changed[2]{};ReadEyes(*source.shared,captured,0,changed,nullptr);
        Check(!captured[0].uploaded&&!captured[1].uploaded&&renderer.CanHoldStereo()&&renderer.Status(status)&&renderer.SubmitStereo(0)&&lastProjection.size()==2,
            "producer epoch rollover discards source images while the previously committed projection stays visible");
        Check(renderer.Status(status)&&renderer.SubmitQuad(0)&&lastQuads.size()==1&&lastQuads[0].space==state.view,"mono menu remains a head-locked quad");
        const auto submitted=renderer.submitted;render=false;Check(renderer.Status(status)&&renderer.SubmitQuad(0)&&renderer.submitted==submitted&&actualLayers==0,"shouldRender=false ends an empty frame without fake image count");render=true;
        // The real host must re-submit the committed image on EVERY runtime
        // display frame. The old Meta millisecond gate could skip one when
        // WaitFrame woke sooner than submitInterval; FinishIdle then submitted
        // zero layers and visibly blanked SteamVR/VDXR until the next image.
        const auto frameStart=displayFrameLayers.size(),ownershipStart=calls.size();
        const auto leftPose=renderer.layer.RenderPose[0],rightPose=renderer.layer.RenderPose[1];
        for(const DWORD hz:{60u,72u,80u,90u,120u})for(unsigned kind=0;kind<6;++kind){
            Check(renderer.Status(status),"start a runtime-paced repeated scene/panel/scope frame");
            if(FrameSubmissionDue(false,0,1000/hz)){
                const bool okay=kind<2?renderer.SubmitStereo(0):kind<4?renderer.SubmitQuad(0):renderer.SubmitScope();
                Check(okay,"repeated committed layer submitted without any new source upload");
            }
            Check(FinishIdle()&&displayFrameLayers.back()==1,"every renderable held OpenXR frame retains its visible image below the Meta timer threshold");
        }
        Check(displayFrameLayers.size()==frameStart+30&&calls.substr(ownershipStart).find('A')==std::string::npos,
            "runtime cadence reuses released committed swapchain images without reacquire or extra GPU copies");
        Check(!std::memcmp(&renderer.layer.RenderPose[0],&leftPose,sizeof(leftPose))&&!std::memcmp(&renderer.layer.RenderPose[1],&rightPose,sizeof(rightPose)),
            "held display frames retain the image's original stereo tracking poses");
        Check(!FrameSubmissionDue(true,1000,1),"no submission is due after the OpenXR frame has already ended");
        render=false;Check(renderer.Status(status),"start a runtime frame that explicitly requests no rendering");
        Check(FrameSubmissionDue(false,0,16)&&renderer.SubmitStereo(0)&&FinishIdle()&&displayFrameLayers.back()==0,
            "shouldRender=false still deliberately ends an empty display frame");render=true;
        CheckFlatPanelGeometry();
        events.push_back(XR_SESSION_STATE_VISIBLE);Check(renderer.Status(status),"visible unfocused session remains renderable");
        ovrInputState input{};Check(OVR_SUCCESS(Input(renderer.session,ovrControllerType_Touch,&input))&&!input.ControllerType&&!input.Buttons,"focus loss releases buttons/controllers");
        events.push_back(XR_SESSION_STATE_FOCUSED);Check(renderer.Status(status),"focus resumes");const auto queries=poseQueries;syncResult=XR_SESSION_NOT_FOCUSED;
        Check(renderer.Status(status)&&!state.input.ControllerType&&!state.tracking.HandStatusFlags[0]&&poseQueries==queries,"positive not-focused sync status never reuses stale hand input");
        syncResult=XR_SUCCESS;Check(renderer.Status(status)&&state.input.ControllerType==ovrControllerType_Touch,"successful synchronized frame restores both hands");
        const auto world=state.world;const auto ack=source.shared->recenterAck;locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;source.shared->recenterRequest=1;source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(state.world==world&&source.shared->recenterAck==ack&&source.shared->recenterRequest==1&&renderer.error==0,"untracked recenter preserves old origin and remains pending");
        locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(source.shared->recenterRequest==0&&source.shared->recenterAck==ack+1&&renderer.error==0,"tracked recenter atomically acknowledges replacement origin");
        wchar_t temporary[MAX_PATH]{},folder[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
        Check(GetTempFileNameW(temporary,L"KXR",0,folder)&&DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr),"private release-file guard directory");
        const auto oldDirectory=outputDirectory;outputDirectory=std::wstring(folder)+L"\\";const auto report=outputDirectory+L"KaneLynch2VRHost-status.json";
        const auto wasQuiet=releaseMode,wasStatus=statusLogging,wasLogging=loggingEnabled,wasRecorder=recorderEnabled;
        const auto ini=outputDirectory+L"vr.ini";
        const auto policy=[&](bool enabled){
            FILE* settings=_wfopen(ini.c_str(),L"wb");Check(settings!=nullptr,"own release logging policy INI");
            Check(std::fprintf(settings,"[Diagnostics]\nReleaseMode=1\nEnableLogging=%u\n[Logging]\nStatusLogging=1\n[Launcher]\nRecorderEnabled=1\n",enabled?1u:0u)>0&&
                  std::fclose(settings)==0,"write explicit release diagnostic opt-in");
            WritePrivateProfileStringW(nullptr,nullptr,nullptr,ini.c_str());
            const auto value=Kl2ReleasePolicy::Read(ini);
            releaseMode=value.quiet;statusLogging=value.status;loggingEnabled=value.logging;recorderEnabled=value.recorder;
            Check(releaseMode&&!recorderEnabled&&statusLogging==enabled&&loggingEnabled==enabled,"real release policy keeps recorder blocked for either diagnostic choice");
        };
        policy(false);
        WriteStatus(renderer,&source,status,nullptr,"release_guard");
        Check(GetFileAttributesW(report.c_str())==INVALID_FILE_ATTRIBUTES,"default release creates no host status despite stale StatusLogging=1");
        {FILE* saved=_wfopen(report.c_str(),L"wb");Check(saved&&std::fwrite("retained",1,8,saved)==8,"own sentinel report");std::fclose(saved);}
        WriteStatus(renderer,&source,status,nullptr,"release_guard");
        {char bytes[9]{};FILE* saved=_wfopen(report.c_str(),L"rb");Check(saved&&std::fread(bytes,1,8,saved)==8&&!std::strcmp(bytes,"retained"),"quiet release never truncates an existing report");std::fclose(saved);}
        policy(true);WriteStatus(renderer,&source,status,nullptr,"release_diagnostic_opt_in");
        {char bytes[16384]{};FILE* saved=_wfopen(report.c_str(),L"rb");Check(saved!=nullptr,"opt-in release writes real host status");
            const auto size=std::fread(bytes,1,sizeof(bytes)-1,saved);std::fclose(saved);
            Check(size>8&&std::strstr(bytes,"\"backend\":\"OpenXR\"")&&std::strstr(bytes,"release_diagnostic_opt_in"),"opt-in status contains actual OpenXR state instead of the sentinel");}
        const auto request=outputDirectory+L"KaneLynch2VR-capture.request";
        {FILE* stale=_wfopen(request.c_str(),L"wb");Check(stale&&std::fwrite("capture",1,7,stale)==7,"private stale research capture request");std::fclose(stale);}
        CapturedEye captureEyes[2]{};captureEyes[0].metadata.width=captureEyes[0].metadata.height=64;captureEyes[0].metadata.stride=64*4;
        captureEyes[0].transport=VRIPC::kGPU;captureEyes[0].gpuImage=std::shared_ptr<ID3D11Texture2D>(images[left->handle],[](ID3D11Texture2D*){});
        MaybeCaptureEyes(renderer,captureEyes,false,0);
        Check(GetFileAttributesW(request.c_str())!=INVALID_FILE_ATTRIBUTES,"release ignores stale capture request without consuming it");
        Check(GetFileAttributesW((outputDirectory+L"captures").c_str())==INVALID_FILE_ATTRIBUTES&&GetFileAttributesW((outputDirectory+L"KaneLynch2VR-capture-result.json").c_str())==INVALID_FILE_ATTRIBUTES,
            "opt-in release still creates no capture directory, BMP or result JSON despite a valid GPU source");
        policy(false);WriteStatus(renderer,&source,status,nullptr,"disabled_again");
        {char bytes[16384]{};FILE* saved=_wfopen(report.c_str(),L"rb");Check(saved!=nullptr,"disabling diagnostics preserves prior status");
            std::fread(bytes,1,sizeof(bytes)-1,saved);std::fclose(saved);
            Check(std::strstr(bytes,"release_diagnostic_opt_in")&&!std::strstr(bytes,"disabled_again"),"disabled release does not overwrite history from the previous opt-in");}
        Check(DeleteFileW(request.c_str()),"private stale capture request removed by its test owner");
        Check(DeleteFileW(report.c_str())&&DeleteFileW(ini.c_str())&&RemoveDirectoryW(folder),"private report guard cleaned");
        outputDirectory=oldDirectory;releaseMode=wasQuiet;statusLogging=wasStatus;loggingEnabled=wasLogging;recorderEnabled=wasRecorder;
        events.push_back(XR_SESSION_STATE_STOPPING);Check(renderer.Status(status)&&!state.running&&FinishIdle(),"STOPPING closes session/frame ownership cleanly");
        source.shared->hostReady=0;
    }
    state.Close();Check(images.empty()&&!begun&&!waited,"every XR swapchain/frame released");Check(destroyedGrip==2&&destroyedAim==2,"all grip and aim action spaces destroyed exactly once");
    std::printf("KL2 production OpenXR fake-runtime/WARP: %u checks PASS; zero real HMD/game/input sessions.\n",checks);return 0;
}
