#pragma once
#include "kl2_native_start_layout.hpp"
#include "native_camera_kl2_math.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include <cstdint>
#include <cstddef>

namespace NativeCameraKL2Anchor {
using namespace NativeCameraMath;
struct Geometry {
    CameraPose pose{};
    std::uint8_t properties[0x20]{};
    std::uint32_t parent=0;
};
static_assert(offsetof(Geometry,parent)==0x50,"KL2 native geometry parent ABI");
enum class Failure : unsigned { Profile, Player, Camera, CameraType, Link, World, Position, Cabin, Centre, Yaw, Stable, Count };
struct Anchor {
    Vec3 position{};
    std::uintptr_t player=0,camera=0;
    bool headBone=false;
    CameraPose playerWorld{};
};
inline Vec3 Transform(const Basis& basis,Vec3 value) {
    return NativeCameraKL2Math::CameraVector(basis,value.x,value.y,value.z);
}
template<class Reader> bool World(std::uintptr_t address,Reader read,CameraPose& output) {
    CameraPose result{{{0,0,1},{0,1,0},{1,0,0}},{0,0,0}};
    std::uintptr_t visited[32]{};
    for(unsigned count=0;address&&count<32;++count) {
        for(unsigned n=0;n<count;++n)if(visited[n]==address)return false;
        visited[count]=address;
        Geometry geometry{};
        if(!read(address,&geometry,sizeof(geometry))||!ValidatePose(geometry.pose))return false;
        result.position=Add(Transform(geometry.pose.basis,result.position),geometry.pose.position);
        result.basis={Transform(geometry.pose.basis,result.basis.forward),
                      Transform(geometry.pose.basis,result.basis.up),
                      Transform(geometry.pose.basis,result.basis.right)};
        address=geometry.parent;
        if(!address){if(!ValidatePose(result))return false;output=result;return true;}
    }
    return false;
}

// Use the local slot and its owned geometry before replacing the camera origin.
template<class Reader> bool Current(std::uintptr_t image,std::uintptr_t expectedCamera,
                                   float units,unsigned heightMm,Reader read,Anchor& output,
                                   const Kl2NativeStartLayout::Layout& profile=Kl2NativeStartLayout::Standard,
                                   Failure* reason=nullptr) {
    const auto fail=[&](Failure value){if(reason)*reason=value;return false;};
    if(!image||!expectedCamera||!std::isfinite(units)||units<1||units>1000||
       heightMm<500||heightMm>2500)return fail(Failure::Profile);
    std::uint32_t vt=0,camera=0,geometry=0,backlink=0;
    std::uintptr_t player=0;
    const auto at=[&](std::uintptr_t address,auto& value){return read(address,&value,sizeof(value));};
    if(!NativeWeaponKL2Ownership::CurrentPlayer(image,read,player,profile.player))return fail(Failure::Player);
    if(!at(player+0xBD0,camera)||camera!=expectedCamera)return fail(Failure::Camera);
    if(!at(camera,vt)||vt!=image+profile.camera.cameraType)return fail(Failure::CameraType);
    if(!at(player+4,geometry)||!at(geometry+0x60,backlink)||backlink!=player)return fail(Failure::Link);
    CameraPose world;
    if(!World(geometry,read,world))return fail(Failure::World);
    Anchor result;
    // Explicit configurable eye-height fallback. It is a player-root anchor,
    // not a claim that this coordinate is an animated skeleton head joint.
    result.position=Add(world.position,Transform(world.basis,{0,heightMm*.001f*units,0}));
    result.player=player;result.camera=camera;
    result.playerWorld=world;
    if(!Finite(result.position))return fail(Failure::Position);
    output=result;return true;
}
}
