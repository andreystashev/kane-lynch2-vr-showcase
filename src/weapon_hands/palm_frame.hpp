#pragma once
#include "grip_fingers_kl2.hpp"
#include "native_weapon_kl2_math.hpp"

namespace WeaponHandsPalm {
using namespace NativeCameraMath;
// Define the grip contact from the actual MCP roots, not an assumed mirrored
// wrist origin. These roots belong to the wrist and do not change with curl.
inline bool Capture(const NativeRigMath::Bone* bones,unsigned count,const GripFingersKL2::Chains& chain,
                    float units,CameraPose& output){
    if(!bones||chain.wrist>=count||!std::isfinite(units)||units<1||units>1000||
       !ValidatePose({bones[chain.wrist].basis,bones[chain.wrist].position},.05f))return false;
    Vec3 centre{};
    for(unsigned finger=1;finger<5;++finger){
        const auto index=chain.index[finger][0];
        if(!index||index>=count||!Finite(bones[index].position))return false;
        const auto delta=Subtract(bones[index].position,bones[chain.wrist].position);
        const float distance=NativeArmMath::Length(delta)/units;
        if(distance<.01f||distance>.15f)return false;
        for(unsigned previous=1;previous<finger;++previous)if(chain.index[previous][0]==index)return false;
        centre=Add(centre,Scale(bones[index].position,.25f));
    }
    Vec3 fingers,thumb;
    // Native wrist +X is the finger/ray axis (ControllerTarget's contract).
    // Wrist->MCP centre includes palm depth; using it as an axis would tilt
    // the weapon simply because the knuckles sit above the wrist origin.
    if(!NativeArmMath::Unit(bones[chain.wrist].basis.right,fingers))return false;
    const auto across=Subtract(bones[chain.index[1][0]].position,bones[chain.index[4][0]].position);
    if(!NativeArmMath::Unit(Subtract(across,Scale(fingers,Dot(across,fingers))),thumb))return false;
    CameraPose palm{{Cross(fingers,thumb),thumb,fingers},centre};
    if(!ValidatePose(palm,.05f))return false;
    const auto local=NativeWeaponKL2Math::ToLocal({bones[chain.wrist].basis,bones[chain.wrist].position},palm);
    if(!ValidatePose(local,.05f))return false;
    output=local;return true;
}
inline bool Mapping(const CameraPose palms[2],const bool valid[2],unsigned physical,unsigned authored,CameraPose& output){
    if(physical>1||authored>1)return false;
    if(physical==authored){output={{{0,0,1},{0,1,0},{1,0,0}},{}};return true;}
    return valid[0]&&valid[1]&&NativeWeaponKL2Math::ParentFrame(palms[physical],palms[authored],output);
}
}
