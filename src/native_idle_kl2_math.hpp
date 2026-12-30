#pragma once
#include "native_recoil_pose_kl2_math.hpp"
#include "native_weapon_kl2_math.hpp"

// Only a qualified stationary DRAW pose is retained. The native actor root,
// gameplay animation and collision are never written. HMD motion is composed
// after Eye(), and arm IK is applied after Pose().
namespace NativeIdleKL2Math {
using namespace NativeCameraMath;
using NativeRigMath::Bone;
using Key=NativeRecoilPoseKL2Math::Key;
struct State {
    Key key{};
    bool valid=false,cached=false,active=false,actorReference=false;
    std::uint32_t tick=0;
    float units=100.f;
    CameraPose root{},drawRoot{};
    Vec3 eyeOffset{};
    std::array<Bone,NativeRigMath::MaximumBones> pose{};
    std::array<std::uint8_t,NativeRigMath::MaximumBones> recovered{};
};
inline bool Eye(State& state,const Key& key,const CameraPose& root,Vec3 live,float units,
                std::uint32_t now,bool allowed,Vec3& output,bool actorReference=false) {
    if(!NativeRecoilPoseKL2Math::Known(key)||!ValidatePose(root,.05f)||!Finite(live)||
       !std::isfinite(units)||units<1||units>1000)return false;
    const auto travel=Subtract(root.position,state.root.position);
    const auto offset=Subtract(live,root.position);
    // Compare with the captured root, not the previous frame: many small
    // native steps cannot accumulate indefinitely beneath a frozen rig.
    const bool contextChanged=!state.valid||state.actorReference!=actorReference||!NativeRecoilPoseKL2Math::Same(state.key,key)||
        state.units!=units||now-state.tick>250;
    const bool moved=state.cached&&(Dot(travel,travel)>.02f*.02f*units*units||
        (!actorReference&&Dot(root.basis.forward,state.root.basis.forward)<.999390827f)|| // legacy draw yaw; VR body-facing owns actor yaw
        std::fabs(offset.y-state.eyeOffset.y)>.12f*units);
    if(contextChanged||!allowed||moved){state={};state.key=key;state.units=units;state.valid=true;state.actorReference=actorReference;}
    state.tick=now;state.active=allowed&&state.cached;
    // Follow the native actor translation even while idle. This does not
    // block a physical/collision displacement smaller than the retire limit.
    const Vec3 result=state.active?Add(root.position,state.eyeOffset):live;
    if(!Finite(result))return false;
    output=result;return true;
}
inline bool Pose(State& state,const Key& key,const CameraPose& root,Vec3 live,float units,
                 std::uint32_t now,bool allowed,const Bone* input,const std::uint8_t* recovered,
                 Bone* output,std::uint8_t* changed,bool& held,bool actorReference=false,const CameraPose* drawRoot=nullptr) {
    if(!input||!recovered||!output||!changed||!NativeRecoilPoseKL2Math::Known(key))return false;
    if(drawRoot&&!ValidatePose(*drawRoot,.05f))return false;
    for(unsigned i=0;i<key.count;++i)if(recovered[i]&&!ValidatePose({input[i].basis,input[i].position},.05f))return false;
    Vec3 eye;
    if(!Eye(state,key,root,live,units,now,allowed,eye,actorReference))return false;
    held=state.active;
    if(held){
        for(unsigned i=0;i<key.count;++i)if(recovered[i]&&state.recovered[i]){
            if(std::memcmp(input+i,state.pose.data()+i,sizeof(Bone)))changed[i]=1;
            output[i]=state.pose[i];
        }
    }else if(allowed){
        state.root=root;state.drawRoot=drawRoot?*drawRoot:root;state.eyeOffset=Subtract(live,root.position);
        std::memcpy(state.pose.data(),input,key.count*sizeof(Bone));
        std::memcpy(state.recovered.data(),recovered,key.count);
        state.cached=true;
    }
    return true;
}
inline bool DrawRoot(const State& state,const Key& key,const CameraPose& actorRoot,float units,std::uint32_t now,CameraPose& output){
    if(!state.valid||!state.active||!state.cached||!state.actorReference||!NativeRecoilPoseKL2Math::Same(state.key,key)||
       state.units!=units||now-state.tick>100||!ValidatePose(actorRoot,.05f))return false;
    const auto next=NativeWeaponKL2Math::ToWorld(actorRoot,NativeWeaponKL2Math::ToLocal(state.root,state.drawRoot));
    if(!ValidatePose(next,.05f))return false;output=next;return true;
}

}
