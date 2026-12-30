#pragma once
#include "native_rig_math.hpp"
#include "native_weapon_kl2_math.hpp"
namespace NativeReloadKL2Math {
using namespace NativeCameraMath;
struct Blend {
    std::uintptr_t player=0;std::uint32_t ack=UINT32_MAX,tick=0;float weight=0;
    float Step(std::uintptr_t actor,std::uint32_t reference,std::uint32_t now,bool active){
        if(player!=actor||ack!=reference||!tick||std::uint32_t(now-tick)>250){player=actor;ack=reference;tick=now;weight=0;}
        const float delta=float(std::uint32_t(now-tick))/120.f;tick=now;
        weight=std::clamp(weight+(active?delta:-delta),0.f,1.f);return weight;
    }
};
// Preserve the original animated supporting wrist in the gun hand's frame.
// No model/physics bones are written: caller feeds this target into draw IK.
inline bool Target(const CameraPose& rawGunHand,const CameraPose& trackedGunHand,const CameraPose& nativeSupport,
                   const CameraPose& controllerSupport,float weight,CameraPose& output){
    if(!std::isfinite(weight)||weight<=0||weight>1)return false;
    CameraPose animated;if(!NativeWeaponKL2Math::Remap(rawGunHand,trackedGunHand,nativeSupport,animated))return false;
    Quat q;if(!NativeRigMath::RelativeRotation(controllerSupport.basis,animated.basis,q))return false;
    const float angle=std::acos(std::clamp(q.w,-1.f,1.f));const float sine=std::sin(angle);
    Quat part{0,0,0,1};if(sine>1e-6f){const float factor=std::sin(angle*weight)/sine;part={q.x*factor,q.y*factor,q.z*factor,std::cos(angle*weight)};}
    CameraPose result;result.position=Add(Scale(controllerSupport.position,1-weight),Scale(animated.position,weight));
    result.basis={Rotate(part,controllerSupport.basis.forward),Rotate(part,controllerSupport.basis.up),Rotate(part,controllerSupport.basis.right)};
    if(!ValidatePose(result,.05f))return false;output=result;return true;
}
}
