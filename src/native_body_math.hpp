#pragma once

#include "native_camera_math.hpp"
#include "native_rig_math.hpp"
#include <algorithm>
#include <cstdint>

// Visual avatar root only. No gameplay transform or animated bone is changed.
namespace NativeBodyMath {
using namespace NativeCameraMath;
constexpr float Pi=3.14159265358979323846f;
constexpr float Radians(float degrees){return degrees*Pi/180.f;}

inline float Wrap(float angle){return std::atan2(std::sin(angle),std::cos(angle));}
inline bool Heading(Vec3 forward,float& output) {
    if(!Finite(forward)||forward.x*forward.x+forward.z*forward.z<1e-6f)return false;
    output=std::atan2(forward.z,forward.x);return true;
}
inline Vec3 Transform(const Basis& basis,Vec3 point) {
    return Add(Add(Scale(basis.right,point.x),Scale(basis.up,point.y)),Scale(basis.forward,point.z));
}
inline Vec3 RotateHeading(Vec3 point,float radians) {
    const float cosine=std::cos(radians),sine=std::sin(radians);
    return {point.x*cosine-point.z*sine,point.y,point.x*sine+point.z*cosine};
}

// The camera and arm targets use one optical centre; a yaw-only correction
// around the animated native head does not keep the visual shoulders there.
// Translate only the exact owned draw root horizontally, never its ground Y.
// Reject an unrelated/outdated camera rather than moving the body across a
// scene. The full 3D separation participates in that guard even though Y is
// intentionally not copied to the feet.
inline bool AlignHead(const CameraPose& root,Vec3 headLocal,Vec3 headCentre,
                      float units,CameraPose& output) {
    if(!ValidatePose(root,.05f)||!Finite(headLocal)||!Finite(headCentre)||
       !std::isfinite(units)||units<1.f||units>1000.f)return false;
    const Vec3 head=Add(root.position,Transform(root.basis,headLocal));
    Vec3 offset=Subtract(headCentre,head);
    if(!Finite(offset)||Dot(offset,offset)>2.25f*units*units)return false;
    offset.y=0.f;
    CameraPose next=root;next.position=Add(root.position,offset);
    if(!ValidatePose(next,.05f))return false;
    output=next;return true;
}

// Small stationary roomscale offsets bend the upper body. Beyond this
// budget the visible root follows the HMD; camera/capsule are never moved.
struct LeanState {bool valid=false;std::uint64_t pair=0;std::uint32_t tick=0;float radius=.18f;};
inline bool LeanBudget(LeanState& state,Vec3 physical,float units,bool moving,std::uint64_t pair,std::uint32_t tick,Vec3& output){
    if(!Finite(physical)||!pair||!std::isfinite(units)||units<1||units>1000)return false;
    auto next=state;const float target=moving?.045f:.18f;
    if(!next.valid||tick-next.tick>250){next={true,pair,tick,target};}
    else if(pair!=next.pair){const float t=1.f-std::exp(-float(tick-next.tick)*.001f/.12f);next.radius+=(target-next.radius)*t;next.tick=tick;next.pair=pair;}
    physical.y=0;const float distance=std::sqrt(Dot(physical,physical))/units;
    const float retained=next.radius*std::tanh(distance/next.radius);
    output=distance>0?Scale(physical,retained/distance):Vec3{};state=next;return true;
}
// Rotate only the resource-named SPINE subtree, before wrist IK. The head
// target keeps the original spine-to-eye length; legs/feet retain native pose.
inline bool LeanTorso(NativeRigMath::Bone* pose,const std::uint32_t* parents,unsigned count,
                      const std::uint8_t* recovered,std::uint8_t* changed,unsigned spine,unsigned head,
                      unsigned left,unsigned right,Vec3 anatomicalEye,const CameraPose& root,Vec3 lean,float units,unsigned leftLeg,unsigned rightLeg){
    if(!pose||!parents||!recovered||!changed||count>NativeRigMath::MaximumBones||!spine||spine>=count||
       head>=count||left>=count||right>=count||leftLeg>=count||rightLeg>=count||leftLeg==rightLeg||!recovered[spine]||!recovered[head]||!recovered[left]||!recovered[right]||
       !ValidatePose(root,.05f)||!Finite(lean)||!Finite(anatomicalEye)||!std::isfinite(units)||units<1||units>1000)return false;
    for(unsigned i=1;i<count;++i)if(parents[i]>=i)return false;
    if(NativeRigMath::Descendant(leftLeg,spine,parents)||NativeRigMath::Descendant(rightLeg,spine,parents)||!NativeRigMath::Descendant(head,spine,parents)||!NativeRigMath::Descendant(left,spine,parents)||!NativeRigMath::Descendant(right,spine,parents))return false;
    lean.y=0;if(Dot(lean,lean)<.000001f*units*units||Dot(lean,lean)>.19f*.19f*units*units)return false;
    const auto pivot=pose[spine].position,from=Subtract(anatomicalEye,pivot);
    if(from.y<.25f*units||from.y>1.2f*units)return false;
    auto target=Add(from,NativeRigMath::Inverse(root.basis,lean));const float length2=Dot(from,from);
    const float y2=length2-target.x*target.x-target.z*target.z;if(y2<=0)return false;target.y=std::sqrt(y2);
    Quat rotation;if(!NativeRigMath::Align(from,target,rotation)||rotation.w<std::cos(Radians(25)*.5f))return false;
    auto next=std::array<NativeRigMath::Bone,NativeRigMath::MaximumBones>{};
    std::copy(pose,pose+count,next.begin());
    for(unsigned i=spine;i<count;++i)if(recovered[i]&&NativeRigMath::Descendant(i,spine,parents)){
        auto& bone=next[i];bone.position=Add(pivot,Rotate(rotation,Subtract(bone.position,pivot)));
        bone.basis={Rotate(rotation,bone.basis.forward),Rotate(rotation,bone.basis.up),Rotate(rotation,bone.basis.right)};
        if(!ValidatePose({bone.basis,bone.position},.05f))return false;}
    for(unsigned i=spine;i<count;++i)if(recovered[i]&&NativeRigMath::Descendant(i,spine,parents)){pose[i]=next[i];changed[i]=1;}
    return true;
}

struct FollowState {
    bool valid=false;
    std::uintptr_t player=0;
    std::uint64_t pairId=0;
    std::uint32_t tick=0;
    float yaw=0.f;
    float animationYaw=0.f,rawTorsoYaw=0.f;
    float bindYawOffset=0.f,actualYawOffset=0.f;
    bool bindValid=false;
    bool shoulderValid=false,shoulderMeasured=false;
};

// The verified standard shoulder map supplies anatomical RIGHT-minus-LEFT.
// Its cross product with world UP points FORWARD independently of the
// entity root axis; the draw's actual bone geometry supplies that heading.
inline bool ShoulderHeading(const CameraPose& root,Vec3 rightMinusLeft,float& actualYaw) {
    if(!ValidatePose(root,.05f)||!Finite(rightMinusLeft))return false;
    const Vec3 worldRight=Transform(root.basis,rightMinusLeft);
    const float length2=Dot(worldRight,worldRight);
    const float horizontal2=worldRight.x*worldRight.x+worldRight.z*worldRight.z;
    // A nearly vertical line has unstable azimuth even when its absolute
    // projection is nonzero. Require at least 20% of its length horizontally.
    if(!std::isfinite(length2)||length2<1e-8f||horizontal2<length2*.04f)return false;
    return Heading(Cross(worldRight,{0,1,0}),actualYaw);
}
inline bool TorsoHeading(const CameraPose& root,Vec3 rawShoulderLine,Vec3 bindShoulderLine,
                         float& actualYaw,float& animationYaw) {
    float rawYaw=0.f,bindYaw=0.f;
    if(!ShoulderHeading(root,rawShoulderLine,rawYaw)||!ShoulderHeading(root,bindShoulderLine,bindYaw))return false;
    actualYaw=rawYaw;animationYaw=Wrap(rawYaw-bindYaw);return true;
}

// Looking vertically has no reliable azimuth. Retain this player's last
// accepted visual heading, or start from its measured anatomical shoulders.
// This affects only body-facing; the real pitched/rolled eye remains intact
// for projection and controller targets. Unknown geometry is never guessed.
inline bool FacingView(std::uintptr_t player,const FollowState& state,const CameraPose& rawRoot,
                       Vec3 rawShoulderLine,Vec3 bindShoulderLine,const CameraPose& trackedEye,
                       CameraPose& output) {
    if(!player||!ValidatePose(rawRoot,.05f)||!ValidatePose(trackedEye,.05f))return false;
    const auto forward=trackedEye.basis.forward;
    if(forward.x*forward.x+forward.z*forward.z>=.05f*.05f) {output=trackedEye;return true;}
    float yaw=0.f;
    if(state.valid&&state.player==player&&std::isfinite(state.yaw))yaw=state.yaw;
    else if(!ShoulderHeading(rawRoot,rawShoulderLine,yaw)&&!ShoulderHeading(rawRoot,bindShoulderLine,yaw))return false;
    CameraPose next=trackedEye;const float cosine=std::cos(yaw),sine=std::sin(yaw);
    next.basis={{cosine,0,sine},{0,1,0},{sine,0,-cosine}};
    if(!ValidatePose(next,.05f))return false;
    output=next;return true;
}

// Cache the visual world heading once per stereo pair, then preserve each
// draw's original animated head pivot. The native skeleton keeps animating;
// the same pair never takes a second smoothing step for its other eye.
inline bool Adjust(FollowState& state,std::uintptr_t player,const CameraPose& rawRoot,
                   Vec3 rawHeadLocal,Vec3 rawShoulderLine,Vec3 bindShoulderLine,
                   const CameraPose& trackedEye,std::uint64_t pairId,
                   std::uint32_t tick,CameraPose& output,bool faceView=false) {
    float rawYaw=0.f,targetYaw=0.f;
    if(!player||!pairId||!ValidatePose(rawRoot,.05f)||!ValidatePose(trackedEye,.05f)||
       !Finite(rawHeadLocal)||!Finite(rawShoulderLine)||!Finite(bindShoulderLine)||
       !Heading(rawRoot.basis.forward,rawYaw)||
       !Heading(trackedEye.basis.forward,targetYaw))return false;
    const bool reset=!state.valid||state.player!=player;
    FollowState next=reset?FollowState{}:state;
    float bindYaw=0.f;
    if(ShoulderHeading(rawRoot,bindShoulderLine,bindYaw)) {
        next.bindYawOffset=Wrap(bindYaw-rawYaw);next.bindValid=true;
    }
    next.shoulderMeasured=ShoulderHeading(rawRoot,rawShoulderLine,next.rawTorsoYaw);
    if(next.shoulderMeasured) {
        next.shoulderValid=true;next.actualYawOffset=Wrap(next.rawTorsoYaw-rawYaw);
        if(next.bindValid)next.animationYaw=Wrap(next.actualYawOffset-next.bindYawOffset);
    } else if(next.bindValid) {
        next.rawTorsoYaw=Wrap(rawYaw+next.bindYawOffset+next.animationYaw);
    } else if(next.shoulderValid) {
        next.rawTorsoYaw=Wrap(rawYaw+next.actualYawOffset);
    } else {
        return false;
    }
    if(!std::isfinite(next.animationYaw)||!std::isfinite(next.rawTorsoYaw)||!std::isfinite(next.bindYawOffset))return false;
    if(reset) {
        next.valid=true;next.player=player;next.pairId=pairId;next.tick=tick;next.yaw=faceView?targetYaw:next.rawTorsoYaw;
    } else if(next.pairId!=pairId) {
        if(!std::isfinite(next.yaw))return false;
        const float elapsed=std::min(static_cast<float>(tick-next.tick)*.001f,.1f);
        const float error=Wrap(targetYaw-next.yaw);
        constexpr float deadzone=Radians(35.f);
        if(faceView)next.yaw=targetYaw;
        else if(std::fabs(error)>deadzone) {
            const float rate=Radians(std::fabs(error)>Radians(90.f)?240.f:180.f);
            const float correction=error-std::copysign(deadzone,error);
            next.yaw=Wrap(next.yaw+std::clamp(correction,-rate*elapsed,rate*elapsed));
        }
        next.pairId=pairId;next.tick=tick;
    }
    if(!std::isfinite(next.yaw))return false;
    const float delta=Wrap(next.yaw-next.rawTorsoYaw);
    CameraPose result=rawRoot;
    if(delta!=0.f) {
        const Vec3 headWorld=Add(rawRoot.position,Transform(rawRoot.basis,rawHeadLocal));
        result.basis={RotateHeading(rawRoot.basis.forward,delta),RotateHeading(rawRoot.basis.up,delta),
                      RotateHeading(rawRoot.basis.right,delta)};
        result.position=Subtract(headWorld,Transform(result.basis,rawHeadLocal));
    }
    if(!ValidatePose(result,.05f))return false;
    output=result;state=next;return true;
}
}
