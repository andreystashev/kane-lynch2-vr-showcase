#pragma once
#include "native_hud_kl2.hpp"
#include "native_hud_kl2_math.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include <array>
#include <cmath>
#include <cstdint>

// KL2-only world-space hand panels. No native calls, no source-buffer writes.
namespace NativeHandHudKL2 {
using namespace NativeCameraMath;
using Frame=NativeHudKL2::HandFrame;
inline bool Fresh(const Frame& f,std::uintptr_t player,std::uint64_t pair,std::uint32_t now) {
    return player&&f.player==player&&pair&&f.pairId==pair&&f.recenterAck!=UINT32_MAX&&
        now-f.tick<=100&&f.weaponHand<2&&std::isfinite(f.unitsPerMetre)&&f.unitsPerMetre>=1&&
        f.unitsPerMetre<=1000&&ValidatePose(f.centre,.05f)&&(f.tracked[0]||f.tracked[1])&&
        (!f.tracked[0]||ValidatePose(f.wrist[0],.05f))&&(!f.tracked[1]||ValidatePose(f.wrist[1],.05f));
}
struct Panel {Vec3 centre{},right{},up{};float width=0,height=0;};
inline bool NearHand(const Frame& f,unsigned side,float width,float height,float across,float above,Panel& out) {
    if(side>1||!f.tracked[side]||!ValidatePose(f.wrist[side],.05f)||!ValidatePose(f.centre,.05f)||
       !std::isfinite(f.unitsPerMetre)||f.unitsPerMetre<1||f.unitsPerMetre>1000||
       !std::isfinite(width)||!std::isfinite(height)||width<=0||width>.5f||height<=0||height>.4f||
       !std::isfinite(across)||!std::isfinite(above)||std::fabs(across)>.4f||std::fabs(above)>.4f)return false;
    const auto delta=Subtract(f.wrist[side].position,f.centre.position);
    const float distance=Dot(delta,delta)/(f.unitsPerMetre*f.unitsPerMetre);
    if(!std::isfinite(distance)||distance<.0144f||distance>2.25f)return false;
    // One stereo-centre plane per hand. Every widget shares the same
    // baseline and depth, including the arcade roster and the clock.
    Panel next;
    next.right=f.centre.basis.right;
    next.up=f.centre.basis.up;
    next.centre=Add(f.wrist[side].position,Scale(Add(Scale(next.right,across),Scale(next.up,above)),f.unitsPerMetre));
    // Keep a close wrist from inflating the whole stack over the face.
    const float depth=Dot(delta,f.centre.basis.forward)/f.unitsPerMetre;
    if(depth<.10f)return false;
    if(depth<.34f)next.centre=Add(next.centre,Scale(f.centre.basis.forward,(.34f-depth)*f.unitsPerMetre));
    next.width=width*f.unitsPerMetre;next.height=height*f.unitsPerMetre;out=next;return true;
}
// Wrist-up facing (both anatomical sides accepted), raised left hand, and gaze.
// This deliberately has no centre-screen substitute when the hand is absent.
inline bool LeftHelpGesture(const Frame& f) {
    if(!f.tracked[0]||!ValidatePose(f.wrist[0],.05f)||!ValidatePose(f.centre,.05f)||
       !std::isfinite(f.unitsPerMetre)||f.unitsPerMetre<1||f.unitsPerMetre>1000)return false;
    const auto delta=Subtract(f.wrist[0].position,f.centre.position);
    const float distance=std::sqrt(Dot(delta,delta));
    if(!std::isfinite(distance)||distance<.15f*f.unitsPerMetre||distance>.85f*f.unitsPerMetre||
       Dot(delta,f.centre.basis.up)<-.35f*f.unitsPerMetre)return false;
    const auto direction=Scale(delta,1.f/distance);
    return Dot(direction,f.centre.basis.forward)>.60f&&std::fabs(Dot(direction,f.wrist[0].basis.up))>.45f;
}
struct HelpDwell {
    std::uintptr_t player=0;std::uint32_t scene=0,ack=UINT32_MAX,since=0;bool eligible=false;std::uint32_t lastTick=0;
    bool Step(const Frame& f,std::uint32_t epoch,std::uint32_t now) {
        if(player!=f.player||scene!=epoch||ack!=f.recenterAck){*this={};player=f.player;scene=epoch;ack=f.recenterAck;}
        if(!epoch||!LeftHelpGesture(f)){eligible=false;lastTick=now;return false;}
        // A render/focus pause is not continuous wrist dwell. Keep the same
        // bounded250ms continuity window as native gameplay context freshness.
        if(!eligible||std::int32_t(now-since)<0||std::int32_t(now-lastTick)<0||now-lastTick>250){eligible=true;since=now;}
        lastTick=now;
        return now-since>=300;
    }
};
struct Vertex {float x=0,y=0,z=0,rhw=1;std::uint32_t color=0xFFFFFFFFu;float u=0,v=0;};
inline bool Project(const CameraPose& eye,const float* p,unsigned width,unsigned height,Vec3 world,float u,float v,Vertex& out) {
    if(!p||!width||!height||width>16384||height>16384||!ValidatePose(eye,.05f)||!Finite(world))return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(p[i]))return false;
    const auto d=Subtract(world,eye.position);const Vec3 c{Dot(d,eye.basis.right),Dot(d,eye.basis.up),Dot(d,eye.basis.forward)};
    const float x=c.x*p[0]+c.y*p[4]+c.z*p[8]+p[12],y=c.x*p[1]+c.y*p[5]+c.z*p[9]+p[13];
    const float w=c.x*p[3]+c.y*p[7]+c.z*p[11]+p[15];
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(w)||w<=1e-4f||std::fabs(x/w)>8||std::fabs(y/w)>8)return false;
    out={(x/w+1)*float(width)*.5f-.5f,(1-y/w)*float(height)*.5f-.5f,0,1.f/w,0xFFFFFFFFu,u,v};return true;
}
inline bool Quad(const Panel& panel,const CameraPose& eye,const float* p,unsigned width,unsigned height,std::array<Vertex,6>& out) {
    if(!Finite(panel.centre)||!Finite(panel.right)||!Finite(panel.up)||!std::isfinite(panel.width)||!std::isfinite(panel.height)||
       panel.width<=0||panel.height<=0||std::fabs(Dot(panel.right,panel.right)-1)>.05f||
       std::fabs(Dot(panel.up,panel.up)-1)>.05f||std::fabs(Dot(panel.right,panel.up))>.05f)return false;
    const auto corner=[&](float x,float y){return Add(panel.centre,Add(Scale(panel.right,x*panel.width*.5f),Scale(panel.up,y*panel.height*.5f)));};
    Vertex a,b,c,d;
    if(!Project(eye,p,width,height,corner(-1,1),0,0,a)||!Project(eye,p,width,height,corner(1,1),1,0,b)||
       !Project(eye,p,width,height,corner(1,-1),1,1,c)||!Project(eye,p,width,height,corner(-1,-1),0,1,d))return false;
    out={a,b,c,a,c,d};return true;
}
inline const wchar_t* CoverHint(bool known,bool covered,bool available,bool directVault=false){
    if(directVault)return known&&covered?L"B tap: leave cover":available?L"Hold B: vault":nullptr;
    if(known&&covered)return L"B tap: exit | hold+stick: move";
    return available?L"Hold B: enter cover":nullptr;
}
struct Ammo {std::uintptr_t player=0,weapon=0;unsigned magazine=0,reserve=0,nativeSide=0;bool dualHeld=false;};
template<class Reader> bool CaptureAmmo(std::uintptr_t image,std::uintptr_t expectedPlayer,Reader read,Ammo& output) {
    namespace Own=NativeWeaponKL2Ownership;
    Own::Held held;if(!Own::Capture(image,read,held)||held.player!=expectedPlayer)return false;
    std::uint32_t raw[2]{};
    for(unsigned side=0;side<2;++side)if(!Own::Read(expectedPlayer+Own::kHandOffset[side]+0x60,raw[side],read)||
        (raw[side]&&raw[side]!=held.weapon[side]))return false;
    if(raw[0]&&raw[0]==raw[1])return false; // duplicate slots are not independent weapons
    const bool dual=held.weapon[0]&&held.weapon[1];
    const unsigned side=held.weapon[1]?1:0;const auto weapon=held.weapon[side];
    std::uint32_t vt=0,get=0,encoded[2]{},after[2]{};std::uintptr_t current=0;
    if(dual){std::uint32_t leftVt=0,leftGetter=0;
        if(!Own::Read(held.weapon[0],leftVt,read)||(leftVt!=image+Own::kBaseWeaponVtableRva&&leftVt!=image+Own::kFFWeaponVtableRva)||
           !Own::Read(std::uintptr_t(leftVt)+0x2FC,leftGetter,read)||leftGetter!=image+0x111F50)return false;
    }
    if(!weapon||!Own::Read(weapon,vt,read)||(vt!=image+Own::kBaseWeaponVtableRva&&vt!=image+Own::kFFWeaponVtableRva)||
       !Own::Read(std::uintptr_t(vt)+0x2FC,get,read)||get!=image+0x111F50||
       !Own::Address(weapon+0xDC,sizeof(encoded))||!read(weapon+0xDC,encoded,sizeof(encoded)))return false;
    const auto magazine=encoded[0]^0xBEEBBEEBu,reserve=encoded[1]^0xBEEBBEEBu;
    if(magazine>10000||reserve>1000000||!Own::HeldBy(image,expectedPlayer,weapon,side,read)||
       (dual&&!Own::HeldBy(image,expectedPlayer,held.weapon[0],0,read))||
       !read(weapon+0xDC,after,sizeof(after))||encoded[0]!=after[0]||encoded[1]!=after[1]||
       !Own::CurrentPlayer(image,read,current)||current!=expectedPlayer)return false;
    for(unsigned checkSide=0;checkSide<2;++checkSide){std::uint32_t afterItem=0;
        if(!Own::Read(expectedPlayer+Own::kHandOffset[checkSide]+0x60,afterItem,read)||afterItem!=raw[checkSide])return false;}
    output={expectedPlayer,weapon,magazine,reserve,side,dual};return true;
}
enum class Button {None,X,A};
inline unsigned RecoveryKey(unsigned id,unsigned family){
    if(id!=12&&id!=13)return 0;
    return family==3||family==5?'C':(family==0||family==4)?'E':0;
}
inline Button ActionButton(unsigned family,bool shield) {
    if(family==0||family==3||family==4)return Button::X;
    if(family==1)return shield?Button::None:Button::A;
    if(family==2)return shield?Button::A:Button::X;
    return Button::None;
}
inline const wchar_t* Action(unsigned id,bool shield) {
    switch(id){
    case 2:return L"Rappel";case 3:return L"Use mounted weapon";case 4:return L"Leave mounted weapon";
    case 8:return L"Use";case 9:return L"Throw weapon";case 10:return L"Throw object";
    case 11:return shield?L"Throw / release":nullptr;
    case 12:case 13:return L"Get up";case 14:case 15:return L"Pick up";
    case 16:return L"Pick up weapon";case 17:return L"Pick up explosive";
    case 18:return L"Kick door";case 23:case 24:return L"Close combat";
    case 25:return L"Open passage";case 26:return L"Cancel passage";
    default:return nullptr; // Unknown MiniGame/QTE/POI/co-op speech is not invented.
    }
}
inline bool HideGrabPrompt(unsigned id,bool physical,bool shield){
    // The local UseActions CloseCombat variants include the hold-to-grab
    // instruction. An already active scripted shield has its own release.
    return physical&&!shield&&(id==23||id==24);
}
inline bool ActionPrompt(unsigned id,unsigned family,bool shield) {
    if(!shield&&RecoveryKey(id,family))return true;
    // HaveHumanShield is native Use (throw/release), never label its F command
    // with the same text. A/execution has a separate proven shield guide.
    return Action(id,shield)&&ActionButton(family,shield)!=Button::None&&!(id==11&&family!=0&&family!=4);
}
inline bool EmptyReload(const Ammo& ammo,bool shield){return ammo.weapon&&!shield&&!ammo.magazine&&ammo.reserve>0;}
}
