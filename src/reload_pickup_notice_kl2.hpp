#pragma once
#include "native_hand_hud_kl2.hpp"
#include <cmath>

// The same simulation target drives X/E and the normal action card on the
// hand. There is no additional world label, round counter or pickup receipt.
namespace ReloadPickupActionKL2 {
using namespace NativeCameraMath;
inline const wchar_t* Text(){return L"X  Take ammo";}
template<class Feedback> bool Available(const Feedback& feedback,const NativeHandHudKL2::Frame& hands,
    std::uint32_t now,bool nativeAction,bool shield) {
    return !nativeAction&&!shield&&feedback.targetAvailable&&feedback.targetRounds>0&&feedback.targetRounds<=10000&&
        feedback.player&&feedback.player==hands.player&&now-feedback.tick<=150&&Finite(feedback.target)&&
        ValidatePose(hands.centre,.05f)&&std::isfinite(hands.unitsPerMetre)&&hands.unitsPerMetre>=1&&hands.unitsPerMetre<=1000&&
        std::isfinite(feedback.unitsPerMetre)&&std::fabs(feedback.unitsPerMetre-hands.unitsPerMetre)<=hands.unitsPerMetre*.01f;
}
}
