#pragma once
// Hand transfer and support operate on controller poses. Inventory
// ownership stays with the native item until a separate inventory action.
namespace Stable029 {inline constexpr bool Enabled=true;}
#include "native_weapon_kl2_math.hpp"
#include "hand_transfer.hpp"
#include "shoulder_stock.hpp"
namespace Stable029Transfer {
using namespace NativeCameraMath;
inline bool OneHanded(bool typedTemplate,std::uint32_t category){return typedTemplate&&category<=2;}
// Production hands and the native-return path share one deliberate gesture.
// Keep the accepted Stable029 item/wrist mapping below unchanged.
using Key=NativeHandTransfer::Key;
struct State:NativeHandTransfer::State {
    unsigned Step(Key next,const Vec3 positions[2],const float grips[2],bool eligible,bool reload,std::uint32_t now,unsigned initial=1){
        return NativeHandTransfer::State::Step(next,positions,grips,eligible,reload,now,initial,false);
    }
};
// Wrist finger axis is common; palm/thumb axes are mirrored between hands.
inline CameraPose Wrist(CameraPose pose,unsigned physical,unsigned authored){
    if(physical!=authored){pose.basis.forward=Scale(pose.basis.forward,-1);pose.basis.up=Scale(pose.basis.up,-1);}
    return pose;
}
inline CameraPose Item(const CameraPose& physicalWrist,const CameraPose& authoredSocket,unsigned physical,unsigned authored){
    auto result=NativeWeaponKL2Math::ToWorld(Wrist(physicalWrist,physical,authored),authoredSocket);
    if(physical!=authored){
        // Anatomical palm reflection mirrors wrist Y only. The proper basis
        // conversion rotates Y/Z for gun orientation, but doing that to the
        // grip position also reverses palm depth and displaces the left gun.
        auto position=authoredSocket.position;position.y=-position.y;
        result.position=Add(physicalWrist.position,NativeWeaponKL2Math::Transform(physicalWrist.basis,position));
    }
    return result;
}
}

#include "native_reload_kl2_math.hpp"
#include <cstdint>

namespace Stable029Support {
using namespace NativeCameraMath;
struct Key {
    std::uintptr_t player=0,model=0,weapon=0;
    std::uint32_t reference=UINT32_MAX,scene=0;
    std::uintptr_t root=0,weaponModel=0,marker=0,markerGeometry=0;
    unsigned primaryHand=1;
};
inline bool Same(const Key& a,const Key& b) {
    return a.player==b.player&&a.model==b.model&&a.weapon==b.weapon&&
        a.reference==b.reference&&a.scene==b.scene&&a.root==b.root&&a.weaponModel==b.weaponModel&&
        a.marker==b.marker&&a.markerGeometry==b.markerGeometry&&a.primaryHand==b.primaryHand;
}
struct State {
    Key key{};
    bool valid=false,pressed=false,held=false;
    std::uint32_t tick=0;
    float units=100,weight=0;
    CameraPose socket{};
    // A steering correction is controller-local, so release can return to the
    // moving primary controller over the same blend instead of freezing world
    // orientation. Cache the complete targets once per stereo pair.
    bool aimValid=false,pairValid=false,pairSupport=false;
    float aimQuality=0,pairGrip=0;
    std::uint64_t pair=0;
    CameraPose aimLocal{},pairGun{},pairTarget{};
    ShoulderStock::Contact stock{};
};
struct ArmAnchor {
    bool adjusted=false,boundsRejected=false;
    float reachScale=1,extensionMetres=0,unanchoredErrorMetres=0;
};
// Preserve the game's authored elbow side, transporting its bend plane with
// the shoulder-to-wrist direction rather than forcing every foregrip outward.
inline bool AuthoredPole(const NativeArmMath::Joints& native,Vec3 shoulder,Vec3 wrist,Vec3& pole){
    Vec3 axis,bend;Quat swing;
    if(!NativeArmMath::Unit(Subtract(native.wrist,native.shoulder),axis))return false;
    const auto upper=Subtract(native.elbow,native.shoulder);
    if(!NativeArmMath::Unit(Subtract(upper,Scale(axis,Dot(upper,axis))),bend)||
       !NativeRigMath::Align(axis,Subtract(wrist,shoulder),swing))return false;
    const auto result=Rotate(swing,bend);if(!Finite(result))return false;pole=result;return true;
}
// Transport the authored elbow with the weapon-hand orientation as well as
// its reach. An axis-only swing leaves the elbow behind when the rifle rolls,
// forcing the forearm to absorb the whole controller rotation as a twist.
inline bool AuthoredWristPole(const NativeArmMath::Joints& native,const Basis& nativeWrist,
                             const CameraPose& target,Vec3 shoulder,Vec3& pole,bool opposite=false){
    Vec3 axis,bend;
    if(!ValidatePose({nativeWrist,native.wrist},.05f)||!ValidatePose(target,.05f)||
       !NativeArmMath::Unit(Subtract(target.position,shoulder),axis))return false;
    auto local=NativeRigMath::Inverse(nativeWrist,Subtract(native.elbow,native.shoulder));
    if(opposite)local.y=-local.y;
    const auto rotated=NativeRigMath::Transform(target.basis,local);
    if(!NativeArmMath::Unit(Subtract(rotated,Scale(axis,Dot(rotated,axis))),bend))
        return !opposite&&AuthoredPole(native,shoulder,target.position,pole);
    pole=bend;return true;
}
// Idle/recoil holds can retain a previous one-hand animation. Seed only the
// supporting subtree from the current authored two-hand pose, translated to
// the frozen shoulder. The body and the foregrip end-effector stay fixed.
inline bool SeedAuthoredArm(const NativeRigMath::Bone* held,const NativeRigMath::Bone* native,
                           const std::uint32_t* parents,unsigned count,unsigned upper,
                           const NativeRigMath::ArmHelpers& helpers,NativeRigMath::Bone* output){
    if(!held||!native||!parents||!output||!upper||upper>=count||count>NativeRigMath::MaximumBones)return false;
    const auto delta=Subtract(held[upper].position,native[upper].position);if(!Finite(delta))return false;
    std::array<NativeRigMath::Bone,NativeRigMath::MaximumBones> next;
    std::memcpy(next.data(),held,count*sizeof(*held));
    for(unsigned i=1;i<count;++i)if(NativeRigMath::AffectedByArm(i,upper,parents,helpers)){
        if(!ValidatePose({native[i].basis,native[i].position},.05f))return false;
        next[i]=native[i];next[i].position=Add(next[i].position,delta);
    }
    std::memcpy(output,next.data(),count*sizeof(*output));return true;
}
// A held foregrip is an end-effector constraint. Ordinary anatomical IK can
// clamp its wrist away from the frozen item socket, visibly sliding the hand
// along the gun. Adapt ONLY this draw-local supporting arm's segment lengths;
// keep its shoulder, wrist-local hand/finger dimensions and all proper bases.
// Primary gun IK, native bones/physics and non-held arms retain ordinary IK.
inline bool SolveAnchoredArm(const NativeRigMath::Bone* input,const std::uint32_t* parents,unsigned count,
                            unsigned upper,unsigned lower,unsigned wrist,const CameraPose& target,Vec3 pole,
                            NativeRigMath::Bone* output,NativeRigMath::Result& result,
                            const NativeRigMath::ArmOptions& options,float units,ArmAnchor& anchor) {
    anchor={};
    if(!input||!parents||!output||!std::isfinite(units)||units<1||units>1000)return false;
    std::array<NativeRigMath::Bone,NativeRigMath::MaximumBones> solved;
    NativeRigMath::Result ordinary;
    if(!NativeRigMath::SolveArm(input,parents,count,upper,lower,wrist,target,pole,solved.data(),ordinary,options))return false;
    const auto error=Subtract(target.position,solved[wrist].position);
    anchor.unanchoredErrorMetres=NativeArmMath::Length(error)/units;
    if(!ordinary.clamped){std::memcpy(output,solved.data(),count*sizeof(*output));result=ordinary;return true;}
    const auto shoulder=input[upper].position,elbow=input[lower].position,hand=input[wrist].position;
    const float a=NativeArmMath::Length(Subtract(elbow,shoulder)),b=NativeArmMath::Length(Subtract(hand,elbow));
    const float sum=a+b,requested=NativeArmMath::Length(Subtract(target.position,shoulder));
    // Qualified human-arm data only. Extreme calibration/source poses must
    // not produce unbounded scale or drag a shoulder/whole body to a weapon.
    if(a<.10f*units||a>.65f*units||b<.10f*units||b>.65f*units||requested>1.5f*units){anchor.boundsRejected=true;return false;}
    const float margin=std::min(std::min(a,b)*.01f,std::max(sum*1e-5f,1e-6f));
    float nextA=a,nextB=b;
    if(requested>sum-margin){const float scale=(requested+2*margin)/(sum-margin);nextA*=scale;nextB*=scale;}
    else {nextA=nextB=sum*.5f;} // Preserve total length for a folded-arm target.
    const float upperScale=nextA/a,lowerScale=nextB/b;
    anchor.reachScale=std::max(upperScale,lowerScale);anchor.extensionMetres=(nextA+nextB-sum)/units;
    if(anchor.reachScale>2.f||anchor.extensionMetres>.5f){anchor.boundsRejected=true;return false;}
    std::array<NativeRigMath::Bone,NativeRigMath::MaximumBones> adjusted;
    std::memcpy(adjusted.data(),input,count*sizeof(*input));
    const auto nextElbow=Add(shoulder,Scale(Subtract(elbow,shoulder),upperScale));
    const auto nextHand=Add(nextElbow,Scale(Subtract(hand,elbow),lowerScale));
    const auto& helpers=options.helpers;
    for(unsigned i=1;i<count;++i)if(NativeRigMath::AffectedByArm(i,upper,parents,helpers)){
        if(NativeRigMath::Descendant(i,wrist,parents))
            adjusted[i].position=Add(nextHand,Subtract(input[i].position,hand));
        else if(NativeRigMath::Descendant(i,lower,parents)||
                (helpers.foreTwist<count&&NativeRigMath::Descendant(i,helpers.foreTwist,parents)))
            adjusted[i].position=Add(nextElbow,Scale(Subtract(input[i].position,elbow),lowerScale));
        else adjusted[i].position=Add(shoulder,Scale(Subtract(input[i].position,shoulder),upperScale));
    }
    NativeRigMath::Result reached;
    if(!NativeRigMath::SolveArm(adjusted.data(),parents,count,upper,lower,wrist,target,pole,solved.data(),reached,options))return false;
    // Remove only the solver's tiny straight/folded singularity margin.
    const auto correction=Subtract(target.position,solved[wrist].position);
    if(NativeArmMath::Length(correction)>.001f*units)return false;
    for(unsigned i=wrist;i<count;++i)if(NativeRigMath::Descendant(i,wrist,parents))
        solved[i].position=Add(solved[i].position,correction);
    solved[wrist].position=target.position;reached.joints.wrist=target.position;reached.clamped=true;
    anchor.adjusted=true;std::memcpy(output,solved.data(),count*sizeof(*output));result=reached;return true;
}
// Capture both the authored supporting wrist and item root from the SAME
// native draw. The item uses a stable wrist socket in VR, so a raw wrist to
// wrist offset no longer describes its foregrip after a TPS posture change.
inline bool AuthoredSocket(const CameraPose& nativeGun,const CameraPose& nativeSupport,
                           const CameraPose& nativeItem,const CameraPose& stableGrip,
                           float units,CameraPose& output) {
    if(!std::isfinite(units)||units<1||units>1000||!ValidatePose(nativeGun,.05f)||
       !ValidatePose(nativeSupport,.05f)||!ValidatePose(nativeItem,.05f)||!ValidatePose(stableGrip,.05f))return false;
    const auto separated=[&](Vec3 value){
        value=Scale(value,1.f/units);const float distance=Dot(value,value);
        return distance>=.16f*.16f&&distance<=.75f*.75f;
    };
    if(!separated(Subtract(nativeSupport.position,nativeGun.position)))return false;
    const auto socket=NativeWeaponKL2Math::ToWorld(stableGrip,
        NativeWeaponKL2Math::ToLocal(nativeItem,nativeSupport));
    if(!ValidatePose(socket,.05f)||!separated(socket.position))return false;
    output=socket;return true;
}
// The caller supplies fresh item/source ownership proof and, when available,
// an item-relative anchor from AuthoredSocket for acquiring a new grip.
// Acquire only on a fresh grip near that pose. Once held, the virtual hand
// stays on the foregrip until grip release/reload/ownership loss; physical
// controller distance is an acquisition gate, not an implicit release button.
// This does not move an inventory item between native actor hand slots.
inline bool Target(State& state,const Key& key,const CameraPose& authoredSocket,
                   const CameraPose& trackedGun,const CameraPose& controller,float units,std::uint32_t now,
                   float grip,bool eligible,bool reload,CameraPose& output,bool candidateValid=true) {
    if(!std::isfinite(grip)||grip<0||grip>1||!std::isfinite(units)||units<1||units>1000||
       !ValidatePose(trackedGun,.05f)||!ValidatePose(controller,.05f)) {state={};return false;}
    const bool known=key.player&&key.model&&key.weapon&&key.reference!=UINT32_MAX&&key.scene&&
        key.root&&key.weaponModel&&key.marker&&key.markerGeometry;
    const bool reset=!state.valid||!Same(state.key,key)||state.units!=units||now-state.tick>250;
    if(reset){state={};state.valid=known;state.key=key;state.units=units;state.tick=now;state.pressed=grip>.55f;}
    const bool pressed=grip>(state.pressed?.4f:.55f),edge=pressed&&!state.pressed;
    const float dt=float(now-state.tick);state.tick=now;state.pressed=pressed;
    if(!known||!eligible||reload||!pressed)state.held=false;
    // A firing/chamber animation may temporarily remove the native supporting
    // pose. Its absence cannot release an already held SAME owned item; only
    // fresh acquisition needs a valid authored candidate.
    if(edge&&known&&eligible&&!reload&&candidateValid&&ValidatePose(authoredSocket,.05f)) {
        const auto separation=Scale(authoredSocket.position,1.f/units);
        const float distance=Dot(separation,separation);
        const auto mapped=NativeWeaponKL2Math::ToWorld(trackedGun,authoredSocket);
        if(distance>=.16f*.16f&&distance<=.75f*.75f&&ValidatePose(mapped,.05f)) {
            const auto reach=Scale(Subtract(controller.position,mapped.position),1.f/units);
            if(Dot(reach,reach)<=.18f*.18f) {
                state.socket=authoredSocket;state.held=true;
            }
        }
    }
    const auto support=NativeWeaponKL2Math::ToWorld(trackedGun,state.socket);
    // Ownership loss must not blend a stale socket from another weapon.
    if(!known||!eligible||reload){state.weight=0;return false;}
    state.weight=std::clamp(state.weight+(state.held?dt:-dt)/120.f,0.f,1.f);
    if(state.weight<=0)return false;
    return NativeReloadKL2Math::Target(trackedGun,trackedGun,support,controller,state.weight,output);
}
// Shortest proper swing of the AUTHORED grip-to-foregrip vector onto the
// physical hand line, preserving the primary controller's roll. Off-axis
// authored sockets are not replaced by an assumed wrist/barrel +X vector.
inline bool AimSupport(const CameraPose& primary,Vec3 localSupport,Vec3 physicalLine,
                       float units,CameraPose& output,float& quality) {
    if(!ValidatePose(primary,.05f)||!Finite(localSupport)||!Finite(physicalLine)||
       !std::isfinite(units)||units<1||units>1000)return false;
    auto from=NativeWeaponKL2Math::Transform(primary.basis,localSupport);
    const float a=std::sqrt(Dot(from,from)),b=std::sqrt(Dot(physicalLine,physicalLine));
    if(!std::isfinite(a)||!std::isfinite(b)||a<.16f*units||a>.75f*units)return false;
    // The support wrist can remain attached while controllers come
    // together. A short lever magnifies lateral motion into a large yaw.
    // Keep the contact, but return steering to the firing hand as the
    // measured span collapses relative to this weapon's authored reach.
    const float shortSpan=std::clamp(.46f*a,.08f*units,.17f*units);
    const float fullSpan=std::clamp(.74f*a,.16f*units,.25f*units);
    quality=0;output=primary;
    if(b<=shortSpan)return true;
    from=Scale(from,1.f/a);const auto to=Scale(physicalLine,1.f/b);
    const float cosine=std::clamp(Dot(from,to),-1.f,1.f);
    const auto ramp=[](float value){const float t=std::clamp(value,0.f,1.f);return t*t*(3.f-2.f*t);};
    // Preserve full roll and steering for deliberate sweeps (~44 degrees).
    // A hand moving across the trigger wrist cannot pull the barrel with it.
    quality=ramp((b-shortSpan)/(fullSpan-shortSpan))*ramp((1.5f-b/units)/.3f)*ramp((cosine-.18f)/.54f);
    if(quality<=0)return true;
    const auto axis=Cross(from,to);
    const auto turn=[&](Vec3 v){return Add(v,Add(Cross(axis,v),Scale(Cross(axis,Cross(axis,v)),1.f/(1.f+cosine))));};
    CameraPose next=primary;
    next.basis={turn(primary.basis.forward),turn(primary.basis.up),turn(primary.basis.right)};
    if(!ValidatePose(next,.05f))return false;
    output=next;return true;
}
// Fresh ownership/source proof is supplied by the caller before EVERY call.
// Only gesture/steering evaluation is pair-frozen; this cache never authorizes
// an old item, tracking pose, reload, transferred hand or authored interaction.
inline bool AimedTargets(State& state,const Key& key,const CameraPose& authoredSocket,
                        const CameraPose& primary,const CameraPose& controller,float units,std::uint32_t now,
                        std::uint64_t pair,float grip,bool eligible,bool reload,
                        CameraPose& gun,CameraPose& support,bool candidateValid=true,const ShoulderStock::Frame* stock=nullptr) {
    gun=primary;
    const bool fresh=state.valid&&Same(state.key,key)&&state.units==units&&now-state.tick<=250&&
        eligible&&!reload&&std::isfinite(grip)&&grip>=0&&grip<=1&&
        ValidatePose(primary,.05f)&&ValidatePose(controller,.05f);
    if(fresh&&state.pairValid&&state.pair==pair&&state.pairGrip==grip){
        gun=state.pairGun;if(state.pairSupport)support=state.pairTarget;return state.pairSupport;
    }
    bool active=Target(state,key,authoredSocket,primary,controller,units,now,grip,eligible,reload,support,candidateValid);
    if(!active||!state.held)state.stock={};
    if(active){
        if(state.held){
            CameraPose aimed;float quality=0;
            const auto line=ShoulderStock::Steer(state.stock,stock,primary.position,Subtract(controller.position,primary.position),units,now);
            if(!AimSupport(primary,state.socket.position,line,units,aimed,quality)){
                state.aimValid=false;state.aimQuality=0;
            } else {
                state.aimQuality=quality;
                state.aimValid=quality>0;
                if(state.aimValid)state.aimLocal=NativeWeaponKL2Math::ToLocal(primary,aimed);
                else state.stock={};
            }
        }
        if(state.aimValid&&state.aimQuality>0){
            const auto aimed=NativeWeaponKL2Math::ToWorld(primary,state.aimLocal);
            if(!NativeWeaponKL2Math::BlendGrip(primary,aimed,state.weight*state.aimQuality,gun))gun=primary;
            // Aiming is orientation-only: preserve the primary grip position
            // exactly, including submillimetre motion and the native hand kick.
            gun.position=primary.position;
        }
        const auto attached=NativeWeaponKL2Math::ToWorld(gun,state.socket);
        active=NativeReloadKL2Math::Target(gun,gun,attached,controller,state.weight,support);
    }
    state.pairValid=eligible&&!reload&&state.valid;state.pair=pair;state.pairGrip=grip;
    state.pairGun=gun;state.pairSupport=active;if(active)state.pairTarget=support;
    return active;
}
}
