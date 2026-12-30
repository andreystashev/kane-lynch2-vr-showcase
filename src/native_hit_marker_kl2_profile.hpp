#pragma once
#include <cstdint>

// Pinned GOG x86 ZHitEnemyDisplay. This is separate from ZCrossHairDisplay,
// damage splatter, waypoints, and the mod's debug aim rays.
namespace NativeHitMarkerKL2Profile {
constexpr std::uint32_t DrawRva=0xFA300,VtableRva=0x7BEA00;
constexpr std::uint32_t PlayerOffset=0x10,CountOffset=0x2D78,PointsOffset=0x2D7C;
constexpr unsigned MaximumCount=10,EntryBytes=0x2C;
enum class Decision {Native,Hide,Reject};
inline Decision Decide(bool exactDisplay,unsigned count,bool hide) {
    if(!exactDisplay||count>MaximumCount)return Decision::Reject;
    return hide?Decision::Hide:Decision::Native;
}
}
