#pragma once
#include <cstdint>
namespace NativePickupHandKL2 {
// A short filtered grip request survives the native pickup animation. Only a
// NEW equipped item, in the same player/scene/calibration, may consume it.
struct State {
    std::uintptr_t player=0,previous=0,before=0;
    std::uint32_t scene=0,reference=UINT32_MAX,tick=0,requested=0;
    unsigned hand=2;bool observed=false,pressed=false;
    unsigned Step(std::uintptr_t actor,std::uint32_t epoch,std::uint32_t ack,std::uintptr_t right,
                  bool inputValid,unsigned inputHand,std::uint32_t inputTick,std::uint32_t now){
        if(!actor||!epoch||ack==UINT32_MAX){*this={};return 2;}
        const bool down=inputValid&&inputHand<2&&inputTick&&std::int32_t(now-inputTick)>=0&&now-inputTick<=100;
        if(player!=actor||scene!=epoch||reference!=ack){
            *this={};player=actor;scene=epoch;reference=ack;pressed=down;
            previous=right;tick=now;observed=true;return 2;
        }
        if(down&&!pressed){
            before=observed&&now-tick<=250?previous:right;hand=inputHand;requested=now;
        }
        pressed=down;
        unsigned result=2;
        if(hand<2){
            if(now-requested>2000)hand=2;
            else if(right&&right!=before){result=hand;hand=2;}
        }
        previous=right;tick=now;observed=true;return result;
    }
};
}
