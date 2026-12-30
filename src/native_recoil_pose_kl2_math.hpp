#pragma once
#include "native_rig_math.hpp"

// Local player's DRAW pose only. A stationary shot may not replace the VR
// avatar's feet/torso with a third-person firing stance. Tracking arm IK is
// applied afterwards; source animation, actor transform and collision stay live.
namespace NativeRecoilPoseKL2Math {
using namespace NativeCameraMath;
using NativeRigMath::Bone;
struct Key {
    std::uintptr_t player=0,model=0,rest=0;
    std::uint32_t reference=UINT32_MAX,count=0,scene=0;
};
inline bool Same(const Key& a,const Key& b) {
    return a.player==b.player&&a.model==b.model&&a.rest==b.rest&&a.reference==b.reference&&a.count==b.count&&a.scene==b.scene;
}
inline bool Known(const Key& key) {
    return key.player&&key.model&&key.rest&&key.reference!=UINT32_MAX&&key.scene&&key.count>1&&key.count<=NativeRigMath::MaximumBones;
}
struct State {
    Key key{};
    bool valid=false,cached=false,active=false;
    std::uint32_t tick=0,shot=0;
    float units=100.f,height=0;
    Vec3 root{},eyeOffset{};
    std::array<Bone,NativeRigMath::MaximumBones> pose{};
    std::array<std::uint8_t,NativeRigMath::MaximumBones> recovered{};
};
inline bool Eye(State& state,const Key& key,const CameraPose& root,Vec3 currentEye,float units,
                std::uint32_t now,std::uint32_t shot,bool stationary,Vec3& output) {
    if(!Known(key)||!ValidatePose(root,.05f)||!Finite(currentEye)||!std::isfinite(units)||units<1||units>1000)return false;
    const bool reset=!state.valid||!Same(state.key,key)||state.units!=units||now-state.tick>250;
    if(reset) {state={};state.valid=true;state.key=key;state.units=units;state.shot=shot;}
    const auto travel=Subtract(root.position,state.root);
    const float height=currentEye.y-root.position.y;
    if(!stationary||(state.cached&&(Dot(travel,travel)>.02f*.02f*units*units||std::fabs(height-state.height)>.2f*units))) {
        state.active=false;state.cached=false;state.shot=shot;
    } else if(state.cached&&shot&&shot!=state.shot&&now-shot<=250) {
        state.active=true;state.shot=shot;
    }
    state.tick=now;
    output=state.active?Add(root.position,state.eyeOffset):currentEye;
    return Finite(output);
}
inline bool Pose(State& state,const Key& key,const CameraPose& root,Vec3 currentEye,float units,
                 std::uint32_t now,std::uint32_t shot,bool stationary,const Bone* input,
                 const std::uint8_t* recovered,Bone* output,std::uint8_t* changed,bool& held) {
    if(!input||!recovered||!output||!changed||!Known(key))return false;
    for(unsigned i=0;i<key.count;++i)if(recovered[i]&&!ValidatePose({input[i].basis,input[i].position},.05f))return false;
    Vec3 unused;
    if(!Eye(state,key,root,currentEye,units,now,shot,stationary,unused))return false;
    held=state.active;
    if(held) {
        for(unsigned i=0;i<key.count;++i)if(recovered[i]&&state.recovered[i]) {
            if(std::memcmp(input+i,state.pose.data()+i,sizeof(Bone)))changed[i]=1;
            output[i]=state.pose[i];
        }
    } else if(stationary) {
        std::memcpy(state.pose.data(),input,key.count*sizeof(Bone));
        std::memcpy(state.recovered.data(),recovered,key.count);
        state.root=root.position;state.eyeOffset=Subtract(currentEye,root.position);
        state.height=currentEye.y-root.position.y;state.cached=true;
    }
    return true;
}
// Small, deterministic kick of the tracked hand/prop, not a whole-body pose.
// The pointing axis is unchanged, retaining the accepted controller ray.
inline float HandKickMetres(std::uint32_t now,std::uint32_t shot) {
    if(!shot||now-shot>=120)return 0.f;
    const auto age=now-shot;
    return .008f*(age<30?float(age)/30.f:float(120-age)/90.f);
}
}
