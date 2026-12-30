#pragma once
#include "native_camera_math.hpp"
#include <cmath>
#include <cstdint>

namespace ThrowableGripKL2 {
using namespace NativeCameraMath;
inline Vec3 ReleaseVelocity(Vec3 velocity){
    const float speed2=Dot(velocity,velocity);
    if(!std::isfinite(speed2)||speed2<.09f)return {};
    return speed2>144.f?Scale(velocity,12.f/std::sqrt(speed2)):velocity;
}
struct Input {
    std::uint32_t now=0,scene=0,ack=0;
    std::uintptr_t player=0,item=0;
    unsigned free=0;
    bool offer=false,canThrow=false,throwing=false,tracked[2]{},moving[2]{};
    float grip[2]{};
    CameraPose wrist[2]{};
    Vec3 velocity[2]{};
};
struct State {
    std::uintptr_t player=0,item=0;
    std::uint32_t scene=0,ack=0,last=0,take=0,release=0;
    unsigned hand=2;
    bool down[2]{},ready[2]{},released=false,pulsed=false;
    std::uint32_t pulseStart=0;
    CameraPose wrist{};
    Vec3 velocity{};
    bool Matches(std::uintptr_t owner,std::uintptr_t object,std::uint32_t generation,
                 std::uint32_t reference,std::uint32_t now)const{
        return owner&&object&&player==owner&&item==object&&hand<2&&scene==generation&&ack==reference&&
               now-last<=200&&(!released||now-release<=1500);
    }
    // True only for a short native use pulse. Never carry a stale edge
    // through lost tracking, a cutscene, a different object or recenter.
    bool Step(const Input& in){
        if(!in.player){*this={};return false;}
        if(in.player!=player||in.scene!=scene||in.ack!=ack||in.now-last>250){
            *this={};player=in.player;scene=in.scene;ack=in.ack;
        }
        last=in.now;
        if(item&&item!=in.item&&!in.throwing){item=0;hand=2;released=false;}
        bool opened=false;
        for(unsigned h=0;h<2;++h){
            if(!in.tracked[h]||!std::isfinite(in.grip[h])||!ValidatePose(in.wrist[h],.05f)){
                ready[h]=false;down[h]=false;
                continue;
            }
            const bool squeeze=in.grip[h]>(down[h]?.4f:.55f);
            const bool press=ready[h]&&!down[h]&&squeeze;
            if(hand==h&&down[h]&&!squeeze&&ready[h])opened=true;
            if(!squeeze)ready[h]=true;
            down[h]=squeeze;
            if(press&&hand==2&&!in.throwing&&((in.offer&&(in.free&(1u<<h)))||in.item)){
                hand=h;take=in.now;released=false;pulsed=false;
            }
        }
        if(hand>1)return false;
        if(!item&&in.item){item=in.item;take=in.now;}
        if(in.throwing)return false;
        if(opened&&!released){
            released=true;release=in.now;wrist=in.wrist[hand];
            velocity=in.moving[hand]?ReleaseVelocity(in.velocity[hand]):Vec3{};
        }
        if(!item){
            if(in.now-take>1000){hand=2;return false;}
            return in.offer&&in.now-take<85&&in.tracked[hand];
        }
        if(!released)return false;
        if(in.now-release>1500){hand=2;item=0;released=false;return false;}
        // Separate pickup and release edges, even for a very quick toss.
        if(!in.canThrow||in.now-take<100)return false;
        if(!pulsed){pulsed=true;pulseStart=in.now;}
        return in.now-pulseStart<95;
    }
};
}
