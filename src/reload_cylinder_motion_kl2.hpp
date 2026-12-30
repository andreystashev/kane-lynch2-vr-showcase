#pragma once
#include "physical_reload_kl2.hpp"
// Learn draw-local poses from one real native reload; no animation replay.
namespace ReloadCylinderMotionKL2 {
using namespace NativeCameraMath;
struct Bone {unsigned id=UINT32_MAX;CameraPose closed{},latest{},open{};Vec3 centre{};std::uint32_t tick=0;bool haveClosed=false,haveLatest=false,haveOpen=false;};
// Each hand can retain an open cylinder when the other weapon is selected.
// The simulation publishes both weights with the same stereo snapshot.
struct Travel {
    std::uint64_t item=0;
    float weight=0;
    float Step(std::uint64_t id,bool open,float dt){
        if(item!=id){item=id;weight=0;}
        const float step=std::clamp(dt,0.f,.05f)/.14f;
        return weight=std::clamp(weight+(open?step:-step),0.f,1.f);
    }
};
struct State {
    Bone bones[16]{};unsigned cylinder=UINT32_MAX,samples=0;float peak=0;std::uint32_t peakTick=0;bool collecting=false,ready=false;
    Bone* Find(unsigned id){for(auto& b:bones)if(b.id==id)return &b;for(auto& b:bones)if(b.id==UINT32_MAX){b.id=id;return &b;}return nullptr;}
    void Begin(){if(ready)return;collecting=true;samples=0;peak=0;peakTick=0;for(auto& b:bones){b.haveLatest=b.haveOpen=false;}}
    void Sample(unsigned id,bool isCylinder,const CameraPose& local,Vec3 centre,float units,std::uint32_t tick){
        if(ready||!ValidatePose(local,.05f)||!Finite(centre)||!std::isfinite(units)||units<1||units>1000)return;
        auto* b=Find(id);if(!b)return;
        if(!collecting){b->closed=local;b->centre=centre;b->haveClosed=true;if(isCylinder)cylinder=id;return;}
        if(!b->haveClosed)return;b->latest=local;b->tick=tick;b->haveLatest=true;
        if(isCylinder){cylinder=id;const auto delta=Scale(Subtract(centre,b->centre),1.f/units);
            const float score=Dot(delta,delta)+.0025f*(1.f-std::clamp(Dot(local.basis.forward,b->closed.basis.forward),-1.f,1.f));
            ++samples;if(score>peak&&Dot(delta,delta)<.15f*.15f){peak=score;peakTick=tick;
                for(auto& part:bones)if(part.haveClosed&&part.haveLatest&&tick-part.tick<=40){part.open=part.latest;part.haveOpen=true;}}}
        if(id!=cylinder&&peakTick&&tick-peakTick<=20){b->open=local;b->haveOpen=true;}
    }
    bool Finish(bool completed){collecting=false;const auto* b=Find(cylinder);
        ready=completed&&samples>=3&&peak>.004f*.004f&&b&&b->haveClosed&&b->haveOpen;return ready;}
    // Apply the original bone displacement in this draw's closed-bone
    // basis. A frame contact from another wrist must never move the gun.
    bool OpenWorld(unsigned id,const CameraPose& closedWorld,CameraPose& out)const{
        if(!ready||!ValidatePose(closedWorld,.05f))return false;
        for(const auto& b:bones)if(b.id==id&&b.haveClosed&&b.haveOpen){
            out=NativeWeaponKL2Math::ToWorld(closedWorld,NativeWeaponKL2Math::ToLocal(b.closed,b.open));
            return ValidatePose(out,.05f);
        }
        return false;
    }
    bool Open(unsigned id,const CameraPose& current,CameraPose& output)const{
        if(!ready||!ValidatePose(current,.05f))return false;
        for(const auto& b:bones)if(b.id==id&&b.haveClosed&&b.haveOpen){
            const auto next=NativeWeaponKL2Math::ToWorld(b.open,NativeWeaponKL2Math::ToLocal(b.closed,current));
            if(!ValidatePose(next,.05f))return false;output=next;return true;}
        return false;
    }
};
}
