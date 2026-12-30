#pragma once
#include "native_rig_math.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace NativeSkinMath {
using namespace NativeCameraMath;
struct BindLocal {Quat rotation{};Vec3 position{};};
static_assert(sizeof(BindLocal)==28,"K&L bind quaternion/position stride");
// HEAD_ATTACHER is an animated camera/helper, not a rigid anatomical eye:
// KL2 moves it ~50 cm away from HEAD during firing. Keep its authored bind
// eye offset, composed with the real animated HEAD, rather than inheriting
// that independent helper's recoil translation. Caller proves bone roles.
inline bool AnatomicalEye(const CameraPose& bindHead,const CameraPose& bindEye,
                          const NativeRigMath::Bone& head,float units,Vec3& output) {
    if(!ValidatePose(bindHead,.05f)||!ValidatePose(bindEye,.05f)||
       !ValidatePose({head.basis,head.position},.05f)||!std::isfinite(units)||units<1.f||units>1000.f)return false;
    const auto offset=NativeRigMath::Inverse(bindHead.basis,Subtract(bindEye.position,bindHead.position));
    if(Dot(offset,offset)>.35f*.35f*units*units)return false;
    const auto next=Add(head.position,NativeRigMath::Transform(head.basis,offset));
    if(!Finite(next))return false;output=next;return true;
}
// A native F/U/R basis stores conventional local XYZ axes as R/U/F. The
// resulting 3x4 palette was compared with live K&L cache+0x90: maximum error
// 1.9e-5 for torso, head, both wrists and finger roots.
namespace Detail {
inline bool BuildBindRange(const BindLocal* local,const std::uint32_t* parents,unsigned start,unsigned count,CameraPose* output) {
    for(unsigned i=start;i<count;++i) {
        Quat q;if(!NormalizeQuaternion(local[i].rotation,q)||!Finite(local[i].position))return false;
        CameraPose next{{Rotate(q,{0,0,1}),Rotate(q,{0,1,0}),Rotate(q,{1,0,0})},local[i].position};
        if(i) {
            if(parents[i]>=i)return false;
            const auto& parent=output[parents[i]];
            next.position=Add(parent.position,NativeRigMath::Transform(parent.basis,next.position));
            next.basis={NativeRigMath::Transform(parent.basis,next.basis.forward),
                        NativeRigMath::Transform(parent.basis,next.basis.up),NativeRigMath::Transform(parent.basis,next.basis.right)};
        }
        if(!ValidatePose(next,.05f))return false;output[i]=next;
    }
    return true;
}
}
inline bool BindPose(const BindLocal* local,const std::uint32_t* parents,unsigned count,CameraPose* output) {
    return local&&parents&&output&&count>=1&&count<=NativeRigMath::MaximumBones&&
        Detail::BuildBindRange(local,parents,0,count,output);
}

// Native views can bind the same authored skeleton with different animated
// palettes. Cache only the authored cumulative transforms. Compare the live
// input bytes even if the model and rest-pose buffer have the same addresses.
class BindPoseCache {
    static constexpr unsigned Capacity=NativeRigMath::MaximumBones;
    std::array<BindLocal,Capacity> locals{};
    std::array<std::uint32_t,Capacity> hierarchy{};
    std::array<CameraPose,Capacity> bind{};
    unsigned validCount=0;
public:
    bool Resolve(const BindLocal* local,const std::uint32_t* parents,unsigned count,CameraPose* output){
        if(!local||!parents||!output||!count||count>Capacity)return false;
        const auto common=std::min(count,validCount);
        const auto same=common&&!std::memcmp(local,locals.data(),common*sizeof(*local))&&
            !std::memcmp(parents,hierarchy.data(),common*sizeof(*parents));
        if(!same||count>validCount){
            const auto start=same?common:0u;
            validCount=start;
            if(!Detail::BuildBindRange(local,parents,start,count,bind.data()))return false;
            std::copy_n(local+start,count-start,locals.data()+start);
            std::copy_n(parents+start,count-start,hierarchy.data()+start);
            validCount=count;
        }
        std::copy_n(bind.data(),count,output);
        return true;
    }
};
// The authored bind has already been validated by BindPose or BindPoseCache.
inline bool PaletteFromValidatedBind(const CameraPose& bind,const NativeRigMath::Bone& pose,float output[12]) {
    if(!ValidatePose({pose.basis,pose.position},.05f)||!output)return false;
    const auto delta=[&](Vec3 point){return NativeRigMath::Transform(pose.basis,NativeRigMath::Inverse(bind.basis,point));};
    const Vec3 x=delta({1,0,0}),y=delta({0,1,0}),z=delta({0,0,1});
    const Vec3 offset=Subtract(pose.position,delta(bind.position));
    const float result[12]={x.x,y.x,z.x,offset.x,x.y,y.y,z.y,offset.y,x.z,y.z,z.z,offset.z};
    for(float value:result)if(!std::isfinite(value))return false;
    for(unsigned i=0;i<12;++i)output[i]=result[i];return true;
}
inline bool Palette(const CameraPose& bind,const NativeRigMath::Bone& pose,float output[12]) {
    return ValidatePose(bind,.05f)&&PaletteFromValidatedBind(bind,pose,output);
}
// Recover the ORIGINAL animated cumulative pose from the palette currently
// bound for this GPU draw. This avoids a CPU animation snapshot from a newer
// queued frame: P_skin * B_bind = P_animated.
inline bool PoseFromValidatedBind(const CameraPose& bind,const float palette[12],NativeRigMath::Bone& output) {
    if(!palette)return false;
    for(unsigned i=0;i<12;++i)if(!std::isfinite(palette[i]))return false;
    const auto rotate=[&](Vec3 p){return Vec3{
        palette[0]*p.x+palette[1]*p.y+palette[2]*p.z,
        palette[4]*p.x+palette[5]*p.y+palette[6]*p.z,
        palette[8]*p.x+palette[9]*p.y+palette[10]*p.z};};
    NativeRigMath::Bone result;
    result.basis={rotate(bind.basis.forward),rotate(bind.basis.up),rotate(bind.basis.right)};
    result.position=Add(rotate(bind.position),{palette[3],palette[7],palette[11]});
    if(!ValidatePose({result.basis,result.position},.05f))return false;
    output=result;return true;
}
inline bool PoseFromPalette(const CameraPose& bind,const float palette[12],NativeRigMath::Bone& output) {
    return ValidatePose(bind,.05f)&&PoseFromValidatedBind(bind,palette,output);
}
} // namespace NativeSkinMath
