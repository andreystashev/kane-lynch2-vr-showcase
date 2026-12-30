#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include <cmath>
#include <cstring>

// Worker-side observation only. A typed template category is not permission
// to mutate native aim/camera state or to manufacture another equipped item.
namespace NativeWeaponKL2Context {
namespace Owner=NativeWeaponKL2Ownership;
struct Hand {
    bool qualified=false,categoryKnown=false,sniper=false;
    bool scopeFovKnown=false,scopeCapable=false;
    std::uintptr_t item=0,root=0,model=0,marker=0,markerGeometry=0;
    std::uint32_t category=0;
    float authoredFovDegrees=0,scopeMagnification=0;
};
enum class CameraReject : unsigned {
    None,Player,Controller,ControllerType,Owner,RenderCamera,RenderLink,RenderType,
    BaselineFov,InputModeRead,AimInputRead,Changed
};
inline const char* CameraRejectName(CameraReject value){
    switch(value){case CameraReject::None:return "none";case CameraReject::Player:return "player";
        case CameraReject::Controller:return "controller";case CameraReject::ControllerType:return "controller_type";
        case CameraReject::Owner:return "owner";case CameraReject::RenderCamera:return "render_camera";
        case CameraReject::RenderLink:return "render_link";case CameraReject::RenderType:return "render_type";
        case CameraReject::BaselineFov:return "baseline_fov";case CameraReject::InputModeRead:return "input_mode_read";
        case CameraReject::AimInputRead:return "aim_input_read";case CameraReject::Changed:return "camera_changed";}
    return "unknown";
}
struct Camera {
    bool qualified=false,nativeAimInputKnown=false,nativeAimInputActive=false;
    std::uintptr_t controller=0,renderCamera=0,owner=0,playerRenderCamera=0;
    std::uint32_t controllerVtable=0,renderVtable=0,baseFovBits=0;
    CameraReject rejectReason=CameraReject::None;
    std::uint8_t inputMode=0;
    float baseFovRadians=0;
};
struct Snapshot {
    bool qualified=false,duplicateItem=false,precisionKnown=false,precisionActive=false;
    std::uintptr_t player=0;
    float precision=0;
    Camera camera;
    Hand hands[2]{};
};
inline bool RifleScopeFamily(std::uint32_t category){return category==15||category==16||category==17;}
inline float AuthoredMagnification(float baseRadians,float authoredDegrees){
    if(!std::isfinite(baseRadians)||baseRadians<=.05f||baseRadians>=3.1f||
       !std::isfinite(authoredDegrees)||authoredDegrees<=0||authoredDegrees>=177.6f)return 0;
    // Native RVA4A4EBB uses template degrees and qword RVA7699B0 radians
    // conversion. Baseline is controller+53C, not tracked/zoomed GPU P.
    constexpr double DegreesToRadians=.01745329238474369;
    const float authoredRadians=static_cast<float>(authoredDegrees*DegreesToRadians);
    const float ratio=std::tan(baseRadians*.5f)/std::tan(authoredRadians*.5f);
    return std::isfinite(ratio)&&ratio>0?ratio:0;
}
inline bool Same(const Camera& a,const Camera& b){
    return a.qualified&&b.qualified&&a.controller==b.controller&&a.renderCamera==b.renderCamera&&
        a.inputMode==b.inputMode&&a.baseFovRadians==b.baseFovRadians;
}
// Input setup RVA20A610..619 stores controller+24 in player+BD0. Exact
// ZFFCamera1+540 owner and normal FOV+53C are independent of the VR camera.
// Player+2720 bit2 is a persistent input-mode gate, NOT a scope toggle.
template<class Reader> bool CaptureCamera(std::uintptr_t image,std::uintptr_t player,Reader read,Camera& output){
    std::uint32_t vt=0,controller=0,renderCamera=0,owner=0,current=0,bits=0;Camera next;
    const auto reject=[&](CameraReject reason){next.rejectReason=reason;output=next;return false;};
    if(!Owner::Read(player,vt,read)||vt!=image+Owner::kPlayerVtableRva)return reject(CameraReject::Player);
    const bool haveController=Owner::Read(player+0xBD8,controller,read);next.controller=controller;
    if(!haveController||!controller)return reject(CameraReject::Controller);
    if(!Owner::Read(controller,next.controllerVtable,read)||next.controllerVtable!=image+0x7B76A4)return reject(CameraReject::ControllerType);
    const bool haveOwner=Owner::Read(controller+0x540,owner,read);next.owner=owner;
    if(!haveOwner||owner!=player)return reject(CameraReject::Owner);
    const bool haveRender=Owner::Read(controller+0x24,renderCamera,read);next.renderCamera=renderCamera;
    if(!haveRender||!renderCamera)return reject(CameraReject::RenderCamera);
    const bool haveLink=Owner::Read(player+0xBD0,current,read);next.playerRenderCamera=current;
    if(!haveLink||current!=renderCamera)return reject(CameraReject::RenderLink);
    if(!Owner::Read(renderCamera,next.renderVtable,read)||next.renderVtable!=image+0x79BEB4)return reject(CameraReject::RenderType);
    if(!Owner::Read(controller+0x53C,next.baseFovBits,read))return reject(CameraReject::BaselineFov);
    float baseline=0;std::memcpy(&baseline,&next.baseFovBits,sizeof(baseline));
    // JSON-facing float is always finite; raw integer bits retain NaN/Inf.
    next.baseFovRadians=std::isfinite(baseline)?baseline:0;
    if(!std::isfinite(baseline)||baseline<=.05f||baseline>=3.1f)return reject(CameraReject::BaselineFov);
    if(!Owner::Read(player+0x2720,next.inputMode,read))return reject(CameraReject::InputModeRead);
    if(!Owner::Read(player+0x818,bits,read))return reject(CameraReject::AimInputRead);
    // Sufficient exact IsAiming branch RVA251000. Acknowledgement after an
    // aim request, never a pre-request gate (that would deadlock injected RMB).
    next.nativeAimInputKnown=true;next.nativeAimInputActive=(bits&0x40)!=0;
    next.qualified=true;output=next;return true;
}
inline bool ScopeCapable(const Camera& camera,std::uint32_t category,bool authoredKnown,float authoredDegrees,float* magnification=nullptr){
    const float ratio=authoredKnown?AuthoredMagnification(camera.baseFovRadians,authoredDegrees):0;
    if(magnification)*magnification=ratio;
    return camera.qualified&&(camera.inputMode&2)&&RifleScopeFamily(category)&&authoredKnown&&ratio>=1.25f;
}
inline bool Same(const Hand& a,const Hand& b){return a.qualified==b.qualified&&a.categoryKnown==b.categoryKnown&&
    a.item==b.item&&a.root==b.root&&a.model==b.model&&a.marker==b.marker&&a.markerGeometry==b.markerGeometry&&
    (!a.categoryKnown||a.category==b.category)&&a.scopeFovKnown==b.scopeFovKnown&&a.scopeCapable==b.scopeCapable&&
    a.authoredFovDegrees==b.authoredFovDegrees&&a.scopeMagnification==b.scopeMagnification;}
template<class Reader> Hand CaptureHand(std::uintptr_t image,std::uintptr_t player,unsigned side,Reader read,const Camera* camera=nullptr){
    Hand out;std::uint32_t item=0;
    if(!Owner::Read(player+Owner::kHandOffset[side]+0x60,item,read)||!item||!Owner::HeldBy(image,player,item,side,read))return out;
    Owner::ShotSource source;
    if(!Owner::CaptureShotSourceWindow(image,item,read,source))return out;
    out.qualified=true;out.item=item;out.root=source.root;out.model=source.model;out.marker=source.marker;out.markerGeometry=source.markerGeometry;
    out.categoryKnown=Owner::Read(source.model+0xAC,out.category,read)&&out.category<18;
    // Keep the enum/debug meaning. Scoped16/17 variants need a positive
    // authored-FOV/camera proof, not a blanket family allowlist.
    out.sniper=out.categoryKnown&&out.category==15;
    float authored=0;
    out.scopeFovKnown=Owner::Read(source.model+0x2A8,authored,read)&&std::isfinite(authored)&&authored>=0&&authored<177.6f;
    out.authoredFovDegrees=out.scopeFovKnown?authored:0;
    if(camera&&out.categoryKnown)out.scopeCapable=ScopeCapable(*camera,out.category,out.scopeFovKnown,out.authoredFovDegrees,&out.scopeMagnification);
    return out;
}
template<class Reader> bool Capture(std::uintptr_t image,Reader read,Snapshot& output){
    Snapshot out;if(!Owner::CurrentPlayer(image,read,out.player))return false;
    CaptureCamera(image,out.player,read,out.camera);
    for(unsigned side=0;side<2;++side)out.hands[side]=CaptureHand(image,out.player,side,read,&out.camera);
    float threshold=0;
    out.precisionKnown=Owner::Read(out.player+0x95C,out.precision,read)&&std::isfinite(out.precision)&&out.precision>=0&&out.precision<=1.01f&&
        Owner::Read(image+0x8E8A08,threshold,read)&&std::isfinite(threshold)&&threshold>.1f&&threshold<1;
    out.precisionActive=out.precisionKnown&&out.precision>=threshold;
    if(!out.precisionKnown)out.precision=0;
    std::uintptr_t player=0;
    for(unsigned side=0;side<2;++side)if(!Same(out.hands[side],CaptureHand(image,out.player,side,read,&out.camera)))return false;
    Camera after;
    if(!CaptureCamera(image,out.player,read,after)||!Same(out.camera,after)){
        if(after.qualified){after.qualified=false;after.rejectReason=CameraReject::Changed;}
        out.camera=after;for(auto& hand:out.hands){hand.scopeCapable=false;hand.scopeMagnification=0;}
    }else out.camera=after;
    if(!Owner::CurrentPlayer(image,read,player)||player!=out.player)return false;
    out.duplicateItem=out.hands[0].qualified&&out.hands[1].qualified&&out.hands[0].item==out.hands[1].item;
    out.qualified=true;output=out;return true;
}
}
