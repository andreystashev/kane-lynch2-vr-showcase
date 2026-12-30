#pragma once
#include "native_camera_math.hpp"
#include "native_rig_math.hpp"
#include <cstring>
#include <cstdint>

namespace NativeWeaponKL2Math {
using namespace NativeCameraMath;
inline Vec3 Transform(const Basis& basis,Vec3 point) {
    return Add(Add(Scale(basis.right,point.x),Scale(basis.up,point.y)),Scale(basis.forward,point.z));
}
inline Vec3 Inverse(const Basis& basis,Vec3 point) {
    return {Dot(point,basis.right),Dot(point,basis.up),Dot(point,basis.forward)};
}
inline CameraPose ToLocal(const CameraPose& root,const CameraPose& world) {
    return {{Inverse(root.basis,world.basis.forward),Inverse(root.basis,world.basis.up),
             Inverse(root.basis,world.basis.right)},Inverse(root.basis,Subtract(world.position,root.position))};
}
inline CameraPose ToWorld(const CameraPose& root,const CameraPose& local) {
    return {{Transform(root.basis,local.basis.forward),Transform(root.basis,local.basis.up),
             Transform(root.basis,local.basis.right)},Add(root.position,Transform(root.basis,local.position))};
}
// GPU entries can belong to an authored child (for example a slide). Its
// inline WORLD already contains the child chain, whereas the template muzzle
// is in the item root's frame. Remove the chain before composing the muzzle.
inline bool ParentFrame(const CameraPose& childWorld,const CameraPose& childToParent,CameraPose& output) {
    if(!ValidatePose(childWorld,.05f)||!ValidatePose(childToParent,.05f))return false;
    CameraPose inverse;
    inverse.basis={Inverse(childToParent.basis,{0,0,1}),Inverse(childToParent.basis,{0,1,0}),
                   Inverse(childToParent.basis,{1,0,0})};
    inverse.position=Inverse(childToParent.basis,Scale(childToParent.position,-1));
    const auto result=ToWorld(childWorld,inverse);
    if(!ValidatePose(result,.05f))return false;
    output=result;return true;
}
// FF Fire consumes a nonzero one-shot WORLD muzzle at item+140 by zeroing
// all components. Restore only an unused temporary; never resurrect a consumed
// muzzle or overwrite a newer native write made during the original Fire.
inline bool ZeroMuzzle(Vec3 point) {return point.x==0.f&&point.y==0.f&&point.z==0.f;}
struct PendingMuzzle {
    Vec3 previous{},temporary{};
    bool active=false;
    enum class Exit {Inactive,Consumed,Restore,Changed};
    bool Prepare(Vec3 pending,Vec3 tracked) {
        if(!Finite(pending)||!Finite(tracked)||ZeroMuzzle(pending)||ZeroMuzzle(tracked))return false;
        previous=pending;temporary=tracked;active=true;return true;
    }
    Exit Resolve(const Vec3& current) const {
        if(!active)return Exit::Inactive;
        if(ZeroMuzzle(current))return Exit::Consumed;
        return !std::memcmp(&current,&temporary,sizeof(current))?Exit::Restore:Exit::Changed;
    }
};
enum class OriginHelper {Blend,Shift};
// Caller classification alone does not authorize a shot. The adapter also
// requires the thread-local actual FF Fire and exact current held ownership.
inline bool RestoreNativeOrigin(OriginHelper helper,std::uintptr_t returnRva,Vec3 muzzle,Vec3& output) {
    const bool exact=helper==OriginHelper::Blend?returnRva==0x0CBBC4:
        returnRva==0x0CBDDF||returnRva==0x0CBDF9;
    if(!exact||!Finite(muzzle))return false;
    output=muzzle;return true;
}
// Diagnostic geometry only; never used to rotate or steer a weapon. All
// marker axes are retained so a later capture can establish the actual asset
// convention without assuming that a convenient axis is the visible barrel.
inline bool MarkerAim(const CameraPose& item,const CameraPose& localMarker,Vec3 ray,
                      CameraPose& worldMarker,Vec3& normalizedRay,Vec3& dots) {
    if(!ValidatePose(item,.05f)||!ValidatePose(localMarker,.05f)||!Finite(ray))return false;
    const float length=std::sqrt(Dot(ray,ray));
    if(!std::isfinite(length)||length<.001f)return false;
    const auto marker=ToWorld(item,localMarker);
    const auto direction=Scale(ray,1.f/length);
    if(!ValidatePose(marker,.05f))return false;
    worldMarker=marker;normalizedRay=direction;
    dots={Dot(marker.basis.forward,direction),Dot(marker.basis.up,direction),Dot(marker.basis.right,direction)};
    return true;
}
inline bool PoseDifference(const CameraPose& first,const CameraPose& second,float units,
                           float& metres,float& degrees) {
    if(!ValidatePose(first,.05f)||!ValidatePose(second,.05f)||!std::isfinite(units)||units<1.f||units>1000.f)return false;
    const auto delta=Subtract(second.position,first.position);
    const float cosine=(Dot(first.basis.forward,second.basis.forward)+Dot(first.basis.up,second.basis.up)+
                        Dot(first.basis.right,second.basis.right)-1.f)*.5f;
    const float clamped=cosine< -1.f?-1.f:cosine>1.f?1.f:cosine;
    const float distance=std::sqrt(Dot(delta,delta))/units;
    const float angle=std::acos(clamped)*57.2957795131f;
    if(!std::isfinite(distance)||!std::isfinite(angle))return false;
    metres=distance;degrees=angle;return true;
}
struct GripKey {
    std::uintptr_t player=0,item=0,root=0,model=0,marker=0,markerGeometry=0;
    std::uint32_t recenterAck=UINT32_MAX,scene=0;
    unsigned hand=2;
    // Socket and MCP coordinates belong to the character skeleton as well
    // as the weapon asset. A mission can keep the item while replacing it.
    std::uintptr_t rigModel=0,rigRest=0;
};
inline bool Known(const GripKey& k) {
    return k.player&&k.item&&k.root&&k.model&&k.marker&&k.markerGeometry&&
        k.recenterAck!=UINT32_MAX&&k.scene&&k.hand<2&&k.rigModel&&k.rigRest;
}
inline bool Same(const GripKey& a,const GripKey& b) {
    return a.player==b.player&&a.item==b.item&&a.root==b.root&&a.model==b.model&&
        a.marker==b.marker&&a.markerGeometry==b.markerGeometry&&a.recenterAck==b.recenterAck&&
        a.scene==b.scene&&a.hand==b.hand&&a.rigModel==b.rigModel&&a.rigRest==b.rigRest;
}
inline bool BlendGrip(const CameraPose& held,const CameraPose& live,float liveWeight,CameraPose& output) {
    if(!ValidatePose(held,.05f)||!ValidatePose(live,.05f)||!std::isfinite(liveWeight)||liveWeight<0||liveWeight>1)return false;
    if(liveWeight==0){output=held;return true;}
    if(liveWeight==1){output=live;return true;}
    Quat rotation;
    if(!NativeRigMath::RelativeRotation(held.basis,live.basis,rotation))return false;
    if(rotation.w<0)rotation={-rotation.x,-rotation.y,-rotation.z,-rotation.w};
    Quat partial;
    if(!NormalizeQuaternion({rotation.x*liveWeight,rotation.y*liveWeight,rotation.z*liveWeight,
                              1.f+(rotation.w-1.f)*liveWeight},partial))return false;
    CameraPose next{{Rotate(partial,held.basis.forward),Rotate(partial,held.basis.up),Rotate(partial,held.basis.right)},
                    Add(Scale(held.position,1.f-liveWeight),Scale(live.position,liveWeight))};
    if(!ValidatePose(next,.05f))return false;
    output=next;return true;
}
struct GripState {
    bool valid=false,active=false;
    GripKey key{};
    float units=100.f;
    std::uint32_t tick=0,shotTick=0;
    std::uint64_t pair=UINT64_MAX;
    CameraPose baseline{},pairGrip{};
};
// Live 0.3.7 traces retained the full 3.15cm/26.73deg native grip kick
// beyond 500ms; the animation returns around 800ms. The previous 120+100ms
// policy released into that still-recoiled pose and re-baselined later shots.
constexpr std::uint32_t GripHoldMs=900,GripRecoveryMs=100,GripDurationMs=GripHoldMs+GripRecoveryMs;
struct GripObservation {
    bool reset=false,held=false,bypassed=false;
    float rawMetres=0,rawDegrees=0,renderedMetres=0,renderedDegrees=0;
};
// VR holds the item in one physical socket, independent of the native TPS
// idle -> firing -> recoil wrist/attacher animation. Capturing only at Fire
// is too late: the item has already rotated ~12 degrees before that event.
// Large reload/manipulation poses pass through without replacing the socket;
// returning to the same grip resumes it. Mechanical child transforms stay live.
struct SocketState {
    bool valid=false;
    GripKey key{};
    float units=100.f;
    std::uint32_t tick=0;
    std::uint64_t pair=UINT64_MAX;
    CameraPose socket{},pairGrip{};
    bool pairBypassed=false,manipulating=false;
    CameraPose sourcePalm{};
    bool palmKnown=false;
    CameraPose targetPalm{};
    bool targetPalmKnown=false;
    // The same authored socket can be mapped to either physical hand.
    CameraPose oppositePalm{};
    bool oppositePalmKnown=false;
};
inline bool RetainsSocket(const SocketState& state,const GripKey& key,float units){
    auto asset=key;asset.scene=state.key.scene;asset.recenterAck=state.key.recenterAck;
    return state.valid&&Same(state.key,asset)&&state.units==units;
}
// A weapon switch must not discard a previously qualified palm socket. Only
// the exact item/root/asset/hand/character-rig tuple can restore it, after live ownership
// proof in the caller. This cache never grants draw or firing permission.
struct SocketArchive {
    SocketState values[16]{};unsigned cursor=0;
    void Remember(const SocketState& state){
        if(!state.valid||!Known(state.key)||!ValidatePose(state.socket,.05f))return;
        for(auto& value:values)if(RetainsSocket(value,state.key,state.units)){value=state;return;}
        values[cursor++%16]=state;
    }
    bool Restore(const GripKey& key,float units,std::uint32_t now,SocketState& state)const{
        for(const auto& value:values)if(RetainsSocket(value,key,units)){
            state=value;state.key=key;state.tick=now;state.pair=UINT64_MAX;
            state.pairBypassed=false;state.manipulating=false;return true;
        }
        return false;
    }
};
inline bool StabilizeTrackedGrip(SocketState& state,const GripKey& key,const CameraPose& raw,
                                  float units,std::uint32_t now,std::uint64_t pair,
                                  CameraPose& output,GripObservation& observation,bool mayAcquire=true,bool allowNativeManipulation=true) {
    if(!Known(key)||!ValidatePose(raw,.05f)||!std::isfinite(units)||units<1||units>1000)return false;
    const bool reset=!state.valid||!Same(state.key,key)||state.units!=units||now-state.tick>250;
    const bool retainSocket=!allowNativeManipulation&&RetainsSocket(state,key,units);
    if(reset&&!mayAcquire&&!retainSocket) {
        output=raw;observation={};observation.bypassed=true;return true;
    }
    SocketState next=reset&&!retainSocket?SocketState{}:state;GripObservation found;found.reset=reset;
    if(reset){next.valid=true;next.key=key;next.units=units;if(!retainSocket)next.socket=raw;next.pair=UINT64_MAX;}
    if(!PoseDifference(next.socket,raw,units,found.rawMetres,found.rawDegrees))return false;
    if(reset||next.pair!=pair) {
        if(!allowNativeManipulation)next.manipulating=false;
        else if(found.rawMetres>.1f||found.rawDegrees>35.f)next.manipulating=true;
        else if(found.rawMetres<.005f&&found.rawDegrees<2.f)next.manipulating=false;
        next.pairBypassed=next.manipulating;
        next.pairGrip=next.pairBypassed?raw:next.socket;next.pair=pair;
    }
    found.bypassed=next.pairBypassed;found.held=!found.bypassed;
    if(!PoseDifference(next.socket,next.pairGrip,units,found.renderedMetres,found.renderedDegrees))return false;
    next.tick=now;state=next;output=next.pairGrip;observation=found;return true;
}
// Arm only from the exact rendered snapshot used by a verified native firing
// origin. Repeated shots preserve the pre-burst baseline, never an accumulated
// offset or a convenient constant barrel rotation.
inline bool ArmGrip(GripState& state,const GripKey& key,const CameraPose& renderedGrip,
                    float units,std::uint32_t shotTick) {
    if(!Known(key)||!ValidatePose(renderedGrip,.05f)||!std::isfinite(units)||units<1||units>1000||!shotTick)return false;
    const bool continuing=state.valid&&Same(state.key,key)&&state.units==units&&
        shotTick-state.tick<=250&&state.active&&shotTick-state.shotTick<GripDurationMs;
    GripState next=continuing?state:GripState{};
    if(!continuing)next.baseline=renderedGrip;
    next.valid=true;next.active=true;next.key=key;next.units=units;next.shotTick=shotTick;
    next.tick=shotTick;next.pair=UINT64_MAX;state=next;return true;
}
// Local item root only. Each draw's fresh child/slide transform is composed
// AFTER this decision; native source transforms and animation are untouched.
inline bool StabilizeGrip(GripState& state,const GripKey& key,const CameraPose& rawGrip,float units,
                          std::uint32_t now,std::uint64_t pair,CameraPose& output,GripObservation& observed) {
    if(!Known(key)||!pair||!ValidatePose(rawGrip,.05f)||!std::isfinite(units)||units<1||units>1000)return false;
    const bool reset=!state.valid||!Same(state.key,key)||state.units!=units||now-state.tick>250||
        (state.pair!=UINT64_MAX&&pair<state.pair);
    GripState next=reset?GripState{}:state;GripObservation result;result.reset=reset;
    if(reset){next.valid=true;next.key=key;next.units=units;next.baseline=rawGrip;}
    CameraPose rendered=rawGrip;
    if(next.active&&now-next.shotTick<GripDurationMs) {
        if(!PoseDifference(next.baseline,rawGrip,units,result.rawMetres,result.rawDegrees))return false;
        // Reloads, holsters or large item manipulation are not recoil. Once
        // bypassed, this same shot cannot re-arm itself on a smaller frame.
        if(result.rawMetres>.1f||result.rawDegrees>35.f) {next.active=false;result.bypassed=true;}
        else {
            const auto age=now-next.shotTick;
            const float liveWeight=age<=GripHoldMs?0.f:float(age-GripHoldMs)/GripRecoveryMs;
            if(next.pair==pair)rendered=next.pairGrip;
            else if(!BlendGrip(next.baseline,rawGrip,liveWeight,rendered))return false;
            result.held=liveWeight<1.f;
            if(!PoseDifference(next.baseline,rendered,units,result.renderedMetres,result.renderedDegrees))return false;
        }
    } else next.active=false;
    next.pair=pair;next.pairGrip=rendered;next.tick=now;
    state=next;output=rendered;observed=result;return true;
}
// Preserve the game's authored grip/per-part offset instead of putting the
// model origin at the controller origin. Source poses are never modified.
inline bool Remap(const CameraPose& rawWrist,const CameraPose& trackedWrist,
                  const CameraPose& rawMesh,CameraPose& output) {
    if(!ValidatePose(rawWrist,.05f)||!ValidatePose(trackedWrist,.05f)||!ValidatePose(rawMesh,.05f))return false;
    if(!std::memcmp(&rawWrist,&trackedWrist,sizeof(rawWrist))){output=rawMesh;return true;}
    const auto result=ToWorld(trackedWrist,ToLocal(rawWrist,rawMesh));
    if(!ValidatePose(result,.05f))return false;
    output=result;return true;
}
inline bool AimPoint(const CameraPose& wrist,float unitsPerMetre,Vec3& output) {
    if(!ValidatePose(wrist,.05f)||!std::isfinite(unitsPerMetre)||unitsPerMetre<1||unitsPerMetre>1000)return false;
    // The native wrist's +X/fingers is the last F/U/R row. The arm solver
    // maps that direction onto the Touch controller's physical -Z ray.
    const auto point=Add(wrist.position,Scale(wrist.basis.right,100.f*unitsPerMetre));
    if(!Finite(point))return false;
    output=point;return true;
}
// Both obstacle lift and Fire must use the very same signed marker.
inline bool BarrelDirection(const CameraPose& finalWrist,const CameraPose& barrel,float unitsPerMetre,Vec3& direction){
    // Keep the accepted -X convention unchanged. Some actual long-gun
    // markers use +X: qualify that sign only when it points both along the
    // tracked fingers AND outward from the real grip toward the muzzle.
    // A marker's position alone or a convenient fixed angular offset is not
    // permission to aim along an unrelated/reversed model axis.
    direction=finalWrist.basis.right;
    const auto markerRay=Scale(barrel.basis.right,-1);
    if(Dot(markerRay,direction)>=.8660254f){direction=markerRay;return true;}
    else if(Dot(barrel.basis.right,direction)>=.8660254f){
        const auto outward=Subtract(barrel.position,finalWrist.position);
        const float squared=Dot(outward,outward);
        if(std::isfinite(squared)&&squared>.000001f*unitsPerMetre*unitsPerMetre&&
           squared<=9.f*unitsPerMetre*unitsPerMetre&&
           Dot(barrel.basis.right,Scale(outward,1.f/std::sqrt(squared)))>=.8660254f){
            direction=barrel.basis.right;return true;
        }
    }
    return false;
}
// The actual native Fire composes the template's local muzzle marker with
// its attachment. Apply the SAME wrist correction as the visible mesh, then
// start the controller ray at the resulting muzzle, preserving the grip.
inline bool Shot(const CameraPose& rawWrist,const CameraPose& finalWrist,
                 const CameraPose& nativeAttachment,const CameraPose& localMuzzle,
                 float unitsPerMetre,CameraPose& attachment,Vec3& muzzle,Vec3& target,bool barrelAim=false,bool* usedBarrel=nullptr) {
    CameraPose corrected;
    if(!std::isfinite(unitsPerMetre)||unitsPerMetre<1.f||unitsPerMetre>1000.f||
       !ValidatePose(localMuzzle,.05f)||
       Dot(localMuzzle.position,localMuzzle.position)>9.f*unitsPerMetre*unitsPerMetre||
       !Remap(rawWrist,finalWrist,nativeAttachment,corrected))return false;
    const auto barrel=ToWorld(corrected,localMuzzle);
    if(!ValidatePose(barrel,.05f))return false;
    auto direction=finalWrist.basis.right;
    const bool qualified=barrelAim&&BarrelDirection(finalWrist,barrel,unitsPerMetre,direction);
    const float length=std::sqrt(Dot(direction,direction));
    if(!std::isfinite(length)||length<.9f||length>1.1f)return false;
    const auto aim=Add(barrel.position,Scale(direction,100.f*unitsPerMetre/length));
    if(!Finite(aim))return false;
    attachment=corrected;muzzle=barrel.position;target=aim;if(usedBarrel)*usedBarrel=qualified;return true;
}
inline bool RebaseMuzzle(const CameraPose& previousWrist,const CameraPose& currentWrist,float units,
                         Vec3& muzzle,Vec3& direction){
    if(!ValidatePose(previousWrist,.05f)||!ValidatePose(currentWrist,.05f)||
       !std::isfinite(units)||units<1.f||units>1000.f||!Finite(muzzle)||!Finite(direction))return false;
    const auto offset=Subtract(muzzle,previousWrist.position);
    const float axisLength=Dot(direction,direction);
    if(Dot(offset,offset)>9.f*units*units||axisLength<.81f||axisLength>1.21f)return false;
    const auto local=NativeRigMath::Inverse(previousWrist.basis,offset);
    const auto localAim=NativeRigMath::Inverse(previousWrist.basis,direction);
    const auto position=Add(currentWrist.position,Transform(currentWrist.basis,local));
    const auto aim=Transform(currentWrist.basis,localAim);
    if(!Finite(position)||!NativeArmMath::Unit(aim,direction))return false;
    muzzle=position;return true;
}
// New physical sockets must come from an already coherent native equip pose.
// Reuse the exact signed authored-axis rules used by Shot; a transient TPS
// equip/cover pose may otherwise freeze a sideways weapon indefinitely.
inline bool CanAcquireAuthoredSocket(const CameraPose& nativeWrist,const CameraPose& nativeItem,
                                     const CameraPose& localMuzzle,float units){
    CameraPose attachment;Vec3 muzzle,target;bool qualified=false;
    return Shot(nativeWrist,nativeWrist,nativeItem,localMuzzle,units,attachment,muzzle,target,true,&qualified)&&qualified;
}
}
