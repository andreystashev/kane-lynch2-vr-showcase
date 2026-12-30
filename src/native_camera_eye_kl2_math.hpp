#pragma once
#include "native_recoil_pose_kl2_math.hpp"

// The optical anchor has its own lifetime. A retained DRAW pose can be tens
// of centimetres from the current anatomical eye; its cached offset must not
// become a new camera origin when idle/firing pose ownership changes.
namespace NativeCameraEyeKL2Math {
using namespace NativeCameraMath;
using Key=NativeRecoilPoseKL2Math::Key;
constexpr std::uint32_t ShotHoldMs=220;
constexpr float DeadZoneMetres=.003f,ResponseSeconds=.08f,RebaseMetresPerSecond=.35f;
struct State {
    Key key{};std::uint64_t ownership=0;
    bool valid=false,holding=false,neutralKnown=false,ground=false;
    std::uint32_t tick=0,shot=0;
    float units=100;
    Vec3 root{},offset{},neutral{};
};
inline bool Eye(State& state,const Key& key,std::uint64_t ownership,const CameraPose& root,
                Vec3 live,float units,std::uint32_t now,std::uint32_t shot,
                bool postureTransition,Vec3& output,float* suppressionWeight=nullptr,bool stationary=false,bool locomotion=false,const Vec3* settledEye=nullptr,bool postureKnown=false){
    if(!NativeRecoilPoseKL2Math::Known(key)||!ValidatePose(root,.05f)||!Finite(live)||
       !std::isfinite(units)||units<1||units>1000)return false;
    const auto current=Subtract(live,root.position);
    if(current.y<.5f*units||current.y>2.5f*units||current.x*current.x+current.z*current.z>2.25f*units*units)return false;
    const auto travel=Subtract(root.position,state.root);
    const bool reset=!state.valid||state.ground!=locomotion||!NativeRecoilPoseKL2Math::Same(state.key,key)||state.ownership!=ownership||
        state.units!=units||now-state.tick>250||Dot(travel,travel)>.5f*.5f*units*units;
    const bool keepNeutral=state.valid&&state.ground==locomotion&&state.neutralKnown&&state.key.player==key.player&&state.key.model==key.model&&state.key.rest==key.rest&&
        state.key.reference==key.reference&&state.key.count==key.count&&state.key.scene==key.scene&&state.units==units;
    State next=reset?State{}:state;if(reset&&keepNeutral){next.neutralKnown=true;next.neutral=state.neutral;}
    if(reset){next.valid=true;next.key=key;next.ownership=ownership;next.units=units;
        next.offset=keepNeutral?next.neutral:current;next.shot=shot;}
    const bool posture=postureTransition||(!postureKnown&&!reset&&std::fabs(current.y-next.offset.y)>.28f*units);
    if(posture){next.offset=current;next.holding=false;next.shot=shot;next.neutralKnown=false;}
    else if(!reset){
        const bool recent=shot&&now-shot<=ShotHoldMs;
        if(recent&&shot!=next.shot){next.shot=shot;next.holding=true;}
        if(!recent||!next.shot||now-next.shot>ShotHoldMs)next.holding=false;
        if(!next.holding&&!stationary&&!(locomotion&&next.neutralKnown)){
            const auto delta=Subtract(current,next.offset);const float distance=std::sqrt(Dot(delta,delta));
            const float dt=float(now-next.tick)*.001f;
            if(distance>DeadZoneMetres*units&&dt>0){
                const float response=distance*(1.f-std::exp(-dt/ResponseSeconds));
                const float step=std::min({distance-DeadZoneMetres*units,response,RebaseMetresPerSecond*units*dt});
                next.offset=Add(next.offset,Scale(delta,step/distance));
            }
        }
    }
    if(locomotion&&!posture){
        if(!next.neutralKnown&&stationary&&settledEye&&Finite(*settledEye)){
            const auto donor=Subtract(*settledEye,root.position);const auto difference=Subtract(*settledEye,live);
            if(donor.y>=.5f*units&&donor.y<=2.5f*units&&Dot(difference,difference)<=.2f*.2f*units*units){
                // A genuine settled DRAW donor defines eye height. Recoil or
                // a walking/stop frame is never its calibration source.
                next.neutral=donor;next.neutralKnown=true;
            }
        }
        if(next.neutralKnown){
            const auto delta=Subtract(next.neutral,next.offset);const float distance=std::sqrt(Dot(delta,delta));
            const float limit=reset?distance:RebaseMetresPerSecond*units*float(now-next.tick)*.001f;
            if(distance>0)next.offset=Add(next.offset,Scale(delta,(std::min)(distance,limit)/distance));
        }
    }
    // Follow genuine actor translation in the same tick. The offset stays in
    // world axes: native root yaw cannot rotate a stale eye around the actor.
    const auto result=Add(root.position,next.offset);
    if(!Finite(result))return false;
    next.ground=locomotion;next.root=root.position;next.tick=now;state=next;output=result;
    if(suppressionWeight)*suppressionWeight=next.holding?1.f:0.f;
    return true;
}
inline Vec3 GroundCentre(Vec3 eye,Vec3 root,float units){
    // Keep a small anatomical offset around the native movement axis. The
    // separately composed HMD lean still controls the full optical motion.
    const Vec3 horizontal{eye.x-root.x,0,eye.z-root.z};
    const float radius=.025f*units,length=std::sqrt(Dot(horizontal,horizontal));
    if(length<=radius)return eye;
    return Add({root.x,eye.y,root.z},Scale(horizontal,radius/length));
}
}
