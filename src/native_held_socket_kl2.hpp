#pragma once
#include "native_head_kl2_ownership.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "native_weapon_kl2_math.hpp"
#include <cstring>
namespace NativeHeldSocketKL2 {
// A scripted grant can enable the hand while its attachment still represents
// the cinematic. Never turn that first frame into a permanent VR calibration.
// Qualify a steady native mesh/wrist relationship on distinct stereo pairs;
// all subsequent stance/recoil poses use the acquired immutable socket.
struct Settling {
    NativeWeaponKL2Math::GripKey key{};
    NativeCameraMath::CameraPose candidate{};
    std::uint32_t since=0,tick=0;std::uint64_t pair=0;
    unsigned observations=0;bool valid=false;
    bool Step(const NativeWeaponKL2Math::GripKey& next,const NativeCameraMath::CameraPose& raw,
              float units,std::uint32_t now,std::uint64_t currentPair,bool eligible,
              NativeCameraMath::CameraPose& output){
        using namespace NativeWeaponKL2Math;
        if(!eligible||!Known(next)||!currentPair||!NativeCameraMath::ValidatePose(raw,.05f)){*this={};return false;}
        float metres=0,degrees=0;
        const bool restart=!valid||!Same(key,next)||now-tick>250||
            !PoseDifference(candidate,raw,units,metres,degrees)||metres>.002f||degrees>1.f;
        if(restart){key=next;candidate=raw;since=now;pair=currentPair;observations=1;valid=true;}
        else if(pair!=currentPair){pair=currentPair;++observations;}
        tick=now;
        if(observations<4||now-since<200)return false;
        output=candidate;return true;
    }
};
// Native167101..1671B8 stores geometry,role,basis36,position12 in actor+88's
// 0x44-byte attachment record. This is the authored item-to-attacher pose,
// independent of a cutscene/equip GPU WORLD's transitional placement.
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t player,std::uintptr_t weapon,
                                   std::uintptr_t root,unsigned hand,Reader read,NativeCameraMath::CameraPose& out){
    namespace H=NativeHeadKL2Ownership;namespace W=NativeWeaponKL2Ownership;
    std::uintptr_t local=0;std::uint32_t actualRoot=0;
    if(hand>1||!W::CurrentPlayer(image,read,local)||local!=player||
       !W::Read(weapon+4,actualRoot,read)||actualRoot!=root||!W::HeldBy(image,player,weapon,hand,read))return false;
    H::Snapshot snapshot;if(!H::Capture(player,read,snapshot))return false;
    for(unsigned i=0;i<snapshot.count;++i){const auto& record=snapshot.records[i];
        if(record.geometry!=root||record.role!=W::kHeldAttacherRole[hand])continue;
        NativeCameraMath::CameraPose pose;std::memcpy(&pose,record.native.data(),sizeof(pose));
        H::Record current;
        if(!NativeCameraMath::ValidatePose(pose,.05f)||!H::StillAttached(snapshot,i,read)||
           !H::Read(snapshot.component+0x18+i*sizeof(current),current,read)||std::memcmp(&current,&record,sizeof(current))||
           !W::HeldBy(image,player,weapon,hand,read))return false;
        out=pose;return true;
    }return false;
}
}
