#pragma once
#include <algorithm>
#include "native_weapon_kl2_math.hpp"
#include "native_recoil_pose_kl2_math.hpp"

namespace NativeThrowableKL2Math {
using namespace NativeCameraMath;
// Input already includes the common grip release gain. For a cylinder the
// trailing wrist often points down by the time the fingers open. Compensate
// shallow pitches only. Do not redirect the azimuth or turn a drop into a toss.
inline Vec3 PortableLaunch(Vec3 v) {
    if (!Finite(v)) return {};
    const float horizontal = std::sqrt(v.x*v.x + v.z*v.z);
    const float speed = std::sqrt(Dot(v,v));
    if (!std::isfinite(speed)) return {};
    const float effort = std::clamp((speed - 1.f) / 3.f, 0.f, 1.f);
    const float flat = std::clamp((horizontal - std::fabs(v.y)) / (horizontal * .65f + .01f), 0.f, 1.f);
    const float gain = 1.f + .55f * effort;
    Vec3 out{v.x * gain, v.y * (1.f + .16f * effort), v.z * gain};
    out.y += effort * flat * (std::min)(2.1f, .24f * horizontal);
    const float length = std::sqrt(Dot(out,out));
    return length > 16.f ? Scale(out,16.f/length) : out;
}

// Native14E17F..14E22C: role31 world frame composed with ZThrowable's
// authored position+60 / basis+6C (getter103FB0). Preserve the handle offset,
// never a measured TPS object-to-body displacement or nearest-hand guess.
inline bool AuthoredSocket(const CameraPose& wrist,const CameraPose& attachment,
                           const CameraPose& authored,float units,CameraPose& socket){
    if(!ValidatePose(wrist,.05f)||!ValidatePose(attachment,.05f)||!ValidatePose(authored,.05f)||
       !std::isfinite(units)||units<1||units>1000)return false;
    const auto local=NativeWeaponKL2Math::ToLocal(wrist,attachment);
    const auto candidate=NativeWeaponKL2Math::ToWorld(local,authored);
    if(!ValidatePose(candidate,.05f))return false;
    socket=candidate;return true;
}
// Rotate the hanging body about the handle, not about its centre of mass.
// Role 31 uses wrist-local +X along the palm and +Y toward the knuckles.
// The portable socket is authored for role 31. Undo the anatomical
// left-wrist rotation here since Item() reapplies it at draw and release.
inline Vec3 HandleCentre(unsigned side,Vec3 palm,const Vec3* measured,float units){
    auto centre=Add(palm,Scale({.008f,0,.026f},units));
    if(measured&&Finite(*measured)){
        const auto diff=Subtract(*measured,palm);
        if(Dot(diff,diff)<.065f*.065f*units*units)centre=*measured;
    }
    return side?centre:Vec3{centre.x,-centre.y,-centre.z};
}
inline CameraPose HandleCarry(CameraPose socket,float units,const Vec3* attachment=nullptr,const Vec3* palm=nullptr){
    const Vec3 pivot{.092f*units,0,0};
    const auto handle=attachment&&Finite(*attachment)?*attachment:pivot;
    const auto centre=palm&&Finite(*palm)&&Dot(*palm,*palm)<.22f*.22f*units*units?*palm:pivot;
    const auto tilt=[](Vec3 v){return Vec3{.374607f*v.x-.927184f*v.y,.927184f*v.x+.374607f*v.y,v.z};};
    socket.position=Add(centre,tilt(Subtract(socket.position,handle)));
    socket.basis={tilt(socket.basis.forward),tilt(socket.basis.up),tilt(socket.basis.right)};
    return socket;
}
// Bounds from the native 0x70100 resources in the campaign PRM. Match
// all six coordinates before applying model-local contacts in centimetres.
enum class Portable { Other, Extinguisher, Cylinder, FuelCan };
inline Portable Model(Vec3 low,Vec3 high){
    auto matches=[](Vec3 p,Vec3 ref){auto v=Subtract(p,ref);return Dot(v,v)<.04f;};
    if(matches(low,{-10.25f,0,-7.5f})&&matches(high,{11.98f,51.4f,7.5f}))return Portable::Extinguisher;
    if(matches(low,{-17.29f,.45f,-16.98f})&&matches(high,{18.83f,54.14f,19.15f}))return Portable::Cylinder;
    if(matches(low,{-17.27f,0,-7.49f})&&matches(high,{17.92f,40,7.62f}))return Portable::FuelCan;
    return Portable::Other;
}
inline bool SeatPortable(CameraPose& socket,Vec3 centre,Portable model,const CameraPose& local){
    if(model==Portable::Other||!ValidatePose(socket,.05f)||!ValidatePose(local,.05f)||!Finite(centre))return false;
    const auto point=[&](Vec3 p){return Add(local.position,NativeWeaponKL2Math::Transform(local.basis,p));};
    Vec3 grip=point({-5.9f,47.7f,0});
    // The fuel can's top bar spans x=-11.9..3.6, offset from the cap.
    if(model==Portable::FuelCan)grip=point({-4.15f,39.1f,.07f});
    if(model==Portable::Cylinder){
        // Keep the handle nearest the native attachment on a two-ear cap.
        const auto pivot=NativeWeaponKL2Math::Inverse(socket.basis,Subtract(centre,socket.position));
        const auto a=point({-5.58f,44,-8.78f}),b=point({7.11f,44,10.94f});
        const auto da=Subtract(a,pivot),db=Subtract(b,pivot);
        grip=Dot(da,da)<Dot(db,db)?a:b;
    }
    const auto next=Subtract(centre,NativeWeaponKL2Math::Transform(socket.basis,grip));
    const auto correction=Subtract(next,socket.position);
    if(!Finite(next)||Dot(correction,correction)>65.f*65.f)return false;
    socket.position=next;
    return true;
}
inline bool ThrowFromHand(Vec3 native,const CameraPose& centre,Vec3 origin,float units,Vec3& direction){
    if(!Finite(native)||!Finite(origin)||!ValidatePose(centre,.05f)||!std::isfinite(units)||units<1||units>1000)return false;
    const float length=std::sqrt(Dot(native,native));
    if(!std::isfinite(length)||length<1e-5f||length>100000)return false;
    // Converge the release from the actual grip toward the gaze, with a
    // shallow lift for the native gravity arc. The high hand stays high.
    const auto fromEye=Subtract(origin,centre.position);
    if(Dot(fromEye,fromEye)>2.25f*units*units)return false;
    auto launch=Subtract(Scale(centre.basis.forward,9.f*units),fromEye);
    launch.y+=.16f*std::hypot(launch.x,launch.z);
    const float distance=std::sqrt(Dot(launch,launch));
    if(!std::isfinite(distance)||distance<units)return false;
    direction=Scale(launch,length/distance);return Finite(direction);
}
struct alignas(16) PhysicsPose {float rotation[12]{},translation[4]{};};
static_assert(sizeof(PhysicsPose)==0x40&&offsetof(PhysicsPose,translation)==0x30,"native throwable Havok transform");
inline bool SetReleasePosition(PhysicsPose& pose,Vec3 origin){
    for(float v:pose.rotation)if(!std::isfinite(v))return false;
    if(!Finite(origin)||!std::isfinite(pose.translation[3]))return false;
    pose.translation[0]=origin.x*.01f;pose.translation[1]=origin.y*.01f;pose.translation[2]=origin.z*.01f;
    return true;
}
inline bool ReleasePose(const CameraPose& target,PhysicsPose& pose){
    if(!ValidatePose(target,.05f))return false;
    // Native 0xA7DB0 converts the game's F/U/R storage into Havok X/Y/Z columns.
    const Vec3 columns[]={target.basis.right,target.basis.up,target.basis.forward};
    for(unsigned i=0;i<3;++i){
        pose.rotation[i*4]=columns[i].x;pose.rotation[i*4+1]=columns[i].y;
        pose.rotation[i*4+2]=columns[i].z;pose.rotation[i*4+3]=0;
    }
    return SetReleasePosition(pose,target.position);
}
struct MotionKey {std::uintptr_t player=0,item=0,action=0;std::uint32_t reference=UINT32_MAX,scene=0;};
inline bool Same(const MotionKey& a,const MotionKey& b){return a.player==b.player&&a.item==b.item&&a.action==b.action&&a.reference==b.reference&&a.scene==b.scene;}
inline float Ease(float t){t=std::clamp(t,0.f,1.f);return t*t*(3.f-2.f*t);}
struct Motion {
    bool valid=false,winding=false;
    MotionKey key{};
    std::uint32_t tick=0,phaseTick=0;
    std::uint64_t pair=0;
    float units=100,wind=0,follow=0,startWind=0,startFollow=0;
};
// Controller-relative arm animation in a level head frame. The native
// action still gives us the exact transition from attached item to release.
inline bool ArmMotion(Motion& state,const MotionKey& key,bool throwing,bool preRelease,const CameraPose& centre,
                      const CameraPose& controller,float units,std::uint32_t now,std::uint64_t pair,CameraPose& output){
    if(!key.player||!key.item||!key.action||key.reference==UINT32_MAX||!key.scene||!pair||
       !ValidatePose(centre,.05f)||!ValidatePose(controller,.05f)||!std::isfinite(units)||units<1||units>1000)return false;
    const bool winding=throwing&&preRelease;
    const bool reset=!state.valid||!Same(state.key,key)||state.units!=units||now-state.tick>250||pair<state.pair;
    if(reset&&!throwing){state={};return false;}
    if(reset){state={};state.valid=true;state.key=key;state.units=units;state.winding=winding;state.phaseTick=now;}
    if(state.pair!=pair){
        if(winding!=state.winding){
            state.startWind=state.wind;state.startFollow=state.follow;state.phaseTick=now;state.winding=winding;
        }
        const float elapsed=float(now-state.phaseTick);
        state.wind=winding?state.startWind+(1.f-state.startWind)*Ease(elapsed/105.f):state.startWind*(1.f-Ease(elapsed/95.f));
        state.follow=winding?state.startFollow*(1.f-Ease(elapsed/55.f)):Ease(elapsed/55.f)*(1.f-Ease((elapsed-55.f)/145.f));
        state.tick=now;state.pair=pair;
    }
    Vec3 right;
    if(!NativeArmMath::Unit({centre.basis.right.x,0,centre.basis.right.z},right)&&
       !NativeArmMath::Unit({centre.basis.forward.z,0,-centre.basis.forward.x},right))return false;
    const Vec3 up{0,1,0},forward=Cross(right,up);
    const auto shift=Add(Add(Scale(forward,units*(-.12f*state.wind+.06f*state.follow)),Scale(up,units*(.045f*state.wind+.015f*state.follow))),
        Scale(right,units*.025f*state.wind));
    const float halfAngle=.5f*(-.18f*state.wind+.12f*state.follow);
    const float sine=std::sin(halfAngle);
    const Quat pitch{right.x*sine,right.y*sine,right.z*sine,std::cos(halfAngle)};
    output={{Rotate(pitch,controller.basis.forward),Rotate(pitch,controller.basis.up),Rotate(pitch,controller.basis.right)},
        Add(controller.position,shift)};
    return (state.wind>0||state.follow>0)&&ValidatePose(output,.05f);
}

using BodyKey=NativeRecoilPoseKL2Math::Key;
using NativeRigMath::Bone;
struct Retention {
    BodyKey key{};
    std::uint64_t ownership=0;
    std::uint32_t tick=0,release=0;
    unsigned posture=0;
    float units=0;
    bool valid=false,holding=false;
    float Update(const BodyKey& current,std::uint64_t owner,unsigned stance,float scale,std::uint32_t now,bool throwing){
        if(!valid||!NativeRecoilPoseKL2Math::Same(key,current)||owner!=ownership||posture!=stance||units!=scale||now-tick>200){
            *this={};return 0;
        }
        tick=now;
        if(throwing){holding=true;release=0;return 1;}
        if(holding){holding=false;release=now;}
        return release?1.f-Ease(float(now-release)/170.f):0.f;
    }
    void Capture(const BodyKey& current,std::uint64_t owner,unsigned stance,float scale,std::uint32_t now){
        *this={current,owner,now,0,stance,scale,true,false};
    }
};
struct Torso {
    Retention retention{};
    std::array<Bone,NativeRigMath::MaximumBones> donor{};
    std::array<std::uint8_t,NativeRigMath::MaximumBones> known{};
    Vec3 parent{};
};
inline bool HoldTorso(Torso& state,const BodyKey& key,std::uint64_t owner,unsigned stance,float units,
                      std::uint32_t now,bool holdingItem,bool throwing,unsigned spine,unsigned left,unsigned right,const std::uint32_t* parents,
                      Bone* pose,const std::uint8_t* recovered,std::uint8_t* changed,
                      unsigned leftMuscle=NativeRigMath::MaximumBones,unsigned rightMuscle=NativeRigMath::MaximumBones){
    if(!state.retention.valid&&!holdingItem)return false;
    const auto count=key.count;
    if(!NativeRecoilPoseKL2Math::Known(key)||!spine||spine>=count||left<=spine||right<=spine||left>=count||right>=count||
       parents[spine]>=spine||!recovered[spine]||!recovered[parents[spine]]||
       !NativeRigMath::Descendant(left,spine,parents)||!NativeRigMath::Descendant(right,spine,parents)){
        state.retention={};return false;
    }
    const auto parent=pose[parents[spine]].position;
    if(leftMuscle<count&&parents[leftMuscle]!=parents[left])leftMuscle=NativeRigMath::MaximumBones;
    if(rightMuscle<count&&parents[rightMuscle]!=parents[right])rightMuscle=NativeRigMath::MaximumBones;
    const float weight=state.retention.Update(key,owner,stance,units,now,throwing);
    if(weight<=0){
        if(!throwing&&holdingItem){state.retention.Capture(key,owner,stance,units,now);state.parent=parent;
            std::copy_n(pose,count,state.donor.begin());std::copy_n(recovered,count,state.known.begin());}
        else state.retention={};
        return false;
    }
    const auto shift=Subtract(parent,state.parent);
    if(Dot(shift,shift)>.4f*.4f*units*units){state.retention={};return false;}
    // Hold the view's torso relative to live pelvis translation. Legs and
    // their locomotion are outside this branch. Carry the live arm subtrees
    // with their corrected shoulders so IK can solve both controllers next.
    std::array<Bone,NativeRigMath::MaximumBones> live;
    std::copy_n(pose,count,live.begin());
    std::array<bool,NativeRigMath::MaximumBones> moved{};
    for(unsigned i=spine;i<count;++i){
        if(!recovered[i]||!NativeRigMath::Descendant(i,spine,parents))continue;
        CameraPose result;
        if(NativeRigMath::Descendant(i,left,parents)||NativeRigMath::Descendant(i,right,parents)||
           NativeRigMath::Descendant(i,leftMuscle,parents)||NativeRigMath::Descendant(i,rightMuscle,parents)){
            const unsigned p=parents[i];if(!moved[p])continue;
            const auto local=NativeRigMath::ToModel({live[p].basis,live[p].position},{live[i].basis,live[i].position});
            result=NativeRigMath::ToWorld({pose[p].basis,pose[p].position},{local.basis,local.position});
        }else{
            if(!state.known[i]||!NativeWeaponKL2Math::BlendGrip({live[i].basis,live[i].position},
                {state.donor[i].basis,Add(state.donor[i].position,shift)},weight,result))continue;
        }
        pose[i]={result.basis,result.position};changed[i]=1;moved[i]=true;
    }
    return true;
}
}
