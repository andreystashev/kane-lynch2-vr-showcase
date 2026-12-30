#pragma once
#include "native_camera_math.hpp"
#include <cstdint>
#include <algorithm>

// Filter only the animation part of the owned eye during an actual reload.
// Actor translation and later HMD pose remain live. No gameplay/rig writes.
namespace NativeReloadCameraKL2Math {
using namespace NativeCameraMath;
struct Key {
    std::uintptr_t player=0,model=0,rest=0;
    std::uint32_t reference=UINT32_MAX,scene=0;
};
inline bool Same(const Key& a,const Key& b) {
    return a.player==b.player&&a.model==b.model&&a.rest==b.rest&&
        a.reference==b.reference&&a.scene==b.scene;
}
struct State {
    Key key{};
    bool valid=false,reloading=false,holding=false,blocked=false;
    std::uint32_t tick=0;
    float units=100,weight=0;
    Vec3 root{},offset{},held{};
};
inline bool Eye(State& state,const Key& key,const CameraPose& root,Vec3 live,float units,
                std::uint32_t now,bool reload,bool postureTransition,Vec3& output,float& weight) {
    if(!key.player||!key.model||!key.rest||key.reference==UINT32_MAX||!key.scene||
       !ValidatePose(root,.05f)||!Finite(live)||!std::isfinite(units)||units<1||units>1000)return false;
    const auto offset=Subtract(live,root.position);
    if(offset.y<.5f*units||offset.y>2.5f*units)return false;
    const auto travel=Subtract(root.position,state.root);
    const bool reset=!state.valid||!Same(state.key,key)||state.units!=units||
        now-state.tick>250||Dot(travel,travel)>.25f*units*units;
    State next=reset?State{}:state;
    if(reset) {
        next.valid=true;next.key=key;next.units=units;
        next.offset=next.held=offset;
        // Joining an in-progress reload has no reliable pre-animation eye.
        next.blocked=reload;next.reloading=reload;
    }
    if(postureTransition||(next.holding&&std::fabs(offset.y-next.held.y)>.2f*units)) {
        next.holding=false;next.weight=0;next.blocked=reload;
    }
    if(!reset&&reload&&!next.reloading&&!next.blocked&&!postureTransition) {
        next.held=next.offset;next.holding=true;next.weight=1;
    }
    if(!reload) {
        next.blocked=false;
        next.weight=std::max(0.f,next.weight-float(now-next.tick)/120.f);
        if(next.weight==0)next.holding=false;
    }
    const auto filtered=Add(Scale(next.held,next.weight),Scale(offset,1-next.weight));
    const auto result=Add(root.position,filtered);
    if(!Finite(result))return false;
    next.offset=filtered;next.root=root.position;next.tick=now;next.reloading=reload;
    state=next;output=result;weight=next.weight;return true;
}
}
