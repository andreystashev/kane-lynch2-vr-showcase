#pragma once
#include "native_camera_kl2_anchor.hpp"
#include "native_weapon_kl2_ownership.hpp"

namespace NativeHelicopterKL2 {
using namespace NativeCameraMath;
namespace W=NativeWeaponKL2Ownership;
constexpr unsigned PassengerVtable=0x7B5A1C,PassengerId=14,HeliVtable=0x7CB33C,GroupVtable=0x79C6CC;
struct Cabin {
    std::uintptr_t player=0,movement=0,geometry=0,parent=0,carrier=0;
    std::uint32_t seats[2]{},bones[2]{};
    CameraPose local{},frame{};
};
inline Vec3 LocalVector(const Basis& frame,Vec3 value){return {Dot(frame.right,value),Dot(frame.up,value),Dot(frame.forward,value)};}
inline Vec3 WorldVector(const Basis& frame,Vec3 value){return NativeCameraKL2Math::CameraVector(frame,value.x,value.y,value.z);}
inline CameraPose Local(const CameraPose& frame,const CameraPose& pose){
    return {{LocalVector(frame.basis,pose.basis.forward),LocalVector(frame.basis,pose.basis.up),LocalVector(frame.basis,pose.basis.right)},
        LocalVector(frame.basis,Subtract(pose.position,frame.position))};
}
inline CameraPose World(const CameraPose& frame,const CameraPose& pose){
    return {{WorldVector(frame.basis,pose.basis.forward),WorldVector(frame.basis,pose.basis.up),WorldVector(frame.basis,pose.basis.right)},
        Add(frame.position,WorldVector(frame.basis,pose.position))};
}
inline bool Same(const Cabin& a,const Cabin& b){
    return a.player==b.player&&a.movement==b.movement&&a.geometry==b.geometry&&a.parent==b.parent&&a.carrier==b.carrier&&
        a.seats[0]==b.seats[0]&&a.seats[1]==b.seats[1]&&a.bones[0]==b.bones[0]&&a.bones[1]==b.bones[1];
}
// HeliPassenger reads these two native seat references at RVA1060D0.
// The player's root remains a child of the script-driven seat ZGROUP. Never
// detach it or replace that group's transform with an independent world pose.
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t player,Reader read,Cabin& output){
    Cabin c;c.player=player;std::uintptr_t current=0;std::uint32_t value=0,owner=0,other=0,carrierGeometry=0;
    NativeCameraKL2Anchor::Geometry root;
    if(!W::CurrentPlayer(image,read,current)||current!=player||!W::Read(player+0x6B4,value,read)||!value)return false;
    c.movement=value;
    if(!W::Read(c.movement,value,read)||value!=image+PassengerVtable||
       !W::Read(c.movement+0x44,value,read)||value!=PassengerId||
       !W::Read(c.movement+0x38,owner,read)||owner!=player||
       !W::Read(c.movement+0x54,owner,read)||owner!=player||
       !W::Read(player+4,value,read)||!value)return false;
    c.geometry=value;
    if(!W::Read(c.geometry+0x60,owner,read)||owner!=player||!W::Read(c.geometry,root,read)||
       !ValidatePose(root.pose)||!root.parent)return false;
    c.local=root.pose;c.parent=root.parent;
    if(!W::Read(c.parent+0x60,owner,read)||!W::Read(owner,value,read)||value!=image+GroupVtable||
       !W::Read(owner+4,value,read)||value!=c.parent||!NativeCameraKL2Anchor::World(c.parent,read,c.frame))return false;
    for(unsigned i=0;i<2;++i){
        if(!W::Read(player+0xD50+4*i,c.seats[i],read)||!c.seats[i]||
           !W::Read(c.seats[i],value,read)||!value||!W::Read(c.seats[i]+4,c.bones[i],read)||c.bones[i]>5)return false;
        if(i&&value!=c.carrier)return false;c.carrier=value;
    }
    if(!W::Read(c.carrier,value,read)||value!=image+HeliVtable||
       !W::Read(c.carrier+4,carrierGeometry,read)||!W::Read(carrierGeometry+0x60,owner,read)||owner!=c.carrier||
       !W::Read(player+0x6B4,other,read)||other!=c.movement||
       !W::Read(c.geometry+0x50,other,read)||other!=c.parent||
       !W::Read(player+0xD50,other,read)||other!=c.seats[0]||!W::Read(player+0xD54,other,read)||other!=c.seats[1])return false;
    output=c;return true;
}
// Ordinary teleport rejection applies to motion WITHIN the cabin. Its
// scripted world translation and banking are a change of reference frame.
inline bool FollowPair(const CameraPose& captured,const Cabin& before,const Cabin& current,
                       const Vec3* head,float units,CameraPose& output){
    if(!Same(before,current)||!ValidatePose(before.frame)||!ValidatePose(current.frame)||!ValidatePose(captured)||
       !ValidatePose(before.local)||!ValidatePose(current.local)||!std::isfinite(units)||units<1||units>1000)return false;
    const Vec3 delta=Subtract(current.local.position,before.local.position);
    if(Dot(delta,delta)>.25f*units*units)return false;
    auto local=Local(before.frame,captured);local.position=Add(local.position,delta);
    if(head){
        if(!Finite(*head))return false;
        const auto h=LocalVector(current.frame.basis,Subtract(*head,current.frame.position));
        const auto offset=Subtract(h,current.local.position);
        if(offset.y<.5f*units||offset.y>2.5f*units||offset.x*offset.x+offset.z*offset.z>2.25f*units*units)return false;
        local.position.y=h.y;
    }
    const auto next=World(current.frame,local);if(!ValidatePose(next))return false;output=next;return true;
}
// L09 passenger markers in the helicopter BODY frame span Z=-328..127cm.
// Keep the whole passenger cabin available, rather than a small box around
// whichever seat currently drives the native attachment group.
constexpr float FloorMinX=-135.f,FloorMaxX=65.f,FloorMinZ=-355.f,FloorMaxZ=205.f;
inline Vec3 CabinPoint(const CameraPose& seatInHeli,Vec3 local){
    return Add(seatInHeli.position,WorldVector(seatInHeli.basis,local));
}
// Solve the native seat floor plane for a desired helicopter-local X/Z.
// Preserving local Y avoids moving the actor vertically on a banking floor.
inline bool FloorLocal(const CameraPose& seatInHeli,float x,float z,float y,Vec3& output){
    if(!ValidatePose(seatInHeli)||!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))return false;
    const auto& b=seatInHeli.basis;const float det=b.right.x*b.forward.z-b.forward.x*b.right.z;
    if(!std::isfinite(det)||std::fabs(det)<.5f)return false;
    x-=seatInHeli.position.x+b.up.x*y;z-=seatInHeli.position.z+b.up.z*y;
    const Vec3 next{(x*b.forward.z-b.forward.x*z)/det,y,(b.right.x*z-x*b.right.z)/det};
    if(!Finite(next))return false;output=next;return true;
}
inline bool Walk(Vec3 position,const CameraPose& seatInHeli,const Basis& seat,const CameraPose& eye,float right,float forward,
                 float seconds,float units,bool crouched,Vec3& output){
    if(!Finite(position)||!ValidatePose(seatInHeli)||!ValidatePose({seat,{}})||!ValidatePose(eye)||!std::isfinite(seconds)||seconds<0||seconds>.05f||
       !std::isfinite(units)||units<1||units>1000||!std::isfinite(right)||!std::isfinite(forward)||
       std::fabs(right)>1||std::fabs(forward)>1)return false;
    const auto current=CabinPoint(seatInHeli,position);
    if(current.x<FloorMinX-1||current.x>FloorMaxX+1||current.z<FloorMinZ-1||current.z>FloorMaxZ+1)return false;
    const auto f=LocalVector(seat,eye.basis.forward);Vec3 direction{f.x,0,f.z};const float length=std::sqrt(Dot(direction,direction));
    if(length<.15f)return false;direction=Scale(direction,1.f/length);
    Vec3 move=Add(Scale(direction,forward),Scale(Vec3{direction.z,0,-direction.x},right));
    const float size=std::sqrt(Dot(move,move));if(size>1)move=Scale(move,1.f/size);
    const auto proposed=CabinPoint(seatInHeli,Add(position,Scale(move,seconds*units*(crouched?.45f:.75f))));
    return FloorLocal(seatInHeli,(std::clamp)(proposed.x,FloorMinX,FloorMaxX),
        (std::clamp)(proposed.z,FloorMinZ,FloorMaxZ),position.y,output);
}
// Native entity vslot88 forwards to root local-position setter F0920. It
// marks the geometry dirty through3C8C30, unlike raw writes into the matrix.
template<class Reader> bool SetterProfile(std::uintptr_t image,Reader read){
    std::uint32_t slot=0;unsigned char thunk[8]{},setter[8]{};std::int32_t relative=0;
    const unsigned char wanted[]={0x51,0xD9,0x41,0x24,0x8B,0x54,0x24,8};
    if(!W::Read(image+W::kPlayerVtableRva+0x88,slot,read)||slot!=image+0x2A5E20||
       !read(image+0x2A5E20,thunk,8)||std::memcmp(thunk,"\x8B\x49\x04\xE9",4)||
       !read(image+0xF0920,setter,8)||std::memcmp(setter,wanted,8))return false;
    std::memcpy(&relative,thunk+4,4);return image+0x2A5E28+relative==image+0xF0920;
}
}
