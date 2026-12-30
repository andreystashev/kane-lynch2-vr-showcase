#pragma once
#include <cstdint>
namespace NativeGameplayHudKL2 {
enum class Producer {None,Weapon,UseAction,Cover,ActionMarker,CrossHair,PlayerInfo,Direction,StaticPanel};
inline bool Hide(Producer producer,bool vrScene,bool localOwner,bool /*held*/) {
    if(!vrScene||!localOwner)return false;
    return producer==Producer::Cover||producer==Producer::ActionMarker||producer==Producer::PlayerInfo||
        producer==Producer::Weapon||producer==Producer::UseAction;
}
inline bool SkipSprite(Producer producer,std::uint32_t caller,std::uint32_t type) {
    return (producer==Producer::UseAction&&caller==0x35730B&&type==0xB)||
        (producer==Producer::ActionMarker&&(caller==0x505F81||caller==0x506697)&&type==0xA)||
        (producer==Producer::CrossHair&&((type==0xA&&(caller==0x366428||caller==0x366452))||
                                      (type==9&&(caller==0x36647D||caller==0x3664A7))));
}
}
