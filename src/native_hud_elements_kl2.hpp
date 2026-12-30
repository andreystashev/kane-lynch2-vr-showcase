#pragma once
#include "native_weapon_icon_kl2_math.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cwchar>
namespace NativeHudElementsKL2 {
enum class Item:unsigned {Weapon,Pickup,Poi,Goal,Partner,Loot,Compass,WeaponHint,Tutorial,Caption,Checkpoint,
    DeathCam,FollowCam,Announcement,Intro,Outro,HeistOutro,PointsPopup,Headline,Roster,Timer,Objective,ButtonMashing,HumanShield,Escape,
    CustomControls,CustomInfoPrompt,CustomVault,Reticle,HitMarkers,Vault,Count};
enum class Mode:unsigned {Hidden,Y,Always};
enum class Placement:unsigned {World,LeftHand,RightHand,Screen};
struct Definition {const wchar_t* key;std::uint32_t vtable;const wchar_t* description;const wchar_t* example;Mode mode;Placement placement;float width,above;bool custom=false;};
using M=Mode;using P=Placement;
inline constexpr std::array<Definition,unsigned(Item::Count)> Definitions{{
 {L"Weapon",0x7BE8C0,L"Current weapon, reserve and magazine above the shoulder slot",L"120     ▰▰▰     025",M::Y,P::RightHand,.12f,.14f},
 {L"Pickup",0x7BE844,L"Interaction and pickup prompts",L"Grip to pick up. Y to interact.",M::Always,P::LeftHand,.10f,.18f},
 {L"Poi",0x7BE77C,L"Find an objective",L"Y (hold) Loot area / Escape area",M::Always,P::LeftHand,.14f,-.06f},
 {L"Goal",0x7BE950,L"Distance and direction to the objective",L"Escape area, 20 m",M::Y,P::World,.10f,0},
 {L"Partner",0x7BDFA4,L"Partner name and cash",L"Kane / Jean / $0",M::Y,P::World,.10f,0},
 {L"Loot",0x7BDBA4,L"Loot marker",L"$",M::Y,P::World,.10f,0},
 {L"Compass",0x7BDC68,L"Direction indicator",L"Direction",M::Hidden,P::LeftHand,.12f,.22f},
 {L"WeaponHint",0x7BE738,L"Weapon help",L"Reload",M::Always,P::RightHand,.20f,.28f},
 {L"Tutorial",0x7BE0B0,L"Tutorial message",L"Mission tutorial",M::Always,P::Screen,.50f,0},
 {L"Caption",0x7BE800,L"Dialogue subtitles",L"Dialogue",M::Always,P::Screen,.50f,0},
 {L"Checkpoint",0x7BDBE4,L"Checkpoint time and save status",L"Checkpoint",M::Always,P::Screen,.50f,0},
 {L"DeathCam",0x7BDCC8,L"Arcade death camera",L"ZFADeathCamDisplay",M::Always,P::Screen,.50f,0},
 {L"FollowCam",0x7BDD04,L"Spectator camera",L"ZFAFollowCamDisplay",M::Always,P::Screen,.50f,0},
 {L"Announcement",0x7BDD34,L"Arcade announcement",L"Looting has started. Trust no-one.",M::Always,P::Screen,.50f,0},
 {L"Intro",0x7BDD98,L"Arcade round introduction",L"Round start",M::Always,P::Screen,.50f,0},
 {L"Outro",0x7BDDC8,L"Arcade round results",L"Round results",M::Always,P::Screen,.50f,0},
 {L"HeistOutro",0x7BDE28,L"Heist results",L"Heist results",M::Always,P::Screen,.50f,0},
 {L"PointsPopup",0x7BDE64,L"Change in score",L"+$1000",M::Always,P::Screen,.50f,0},
 {L"Headline",0x7BDEA8,L"Arcade headline",L"Stage name",M::Always,P::Screen,.50f,0},
 {L"Roster",0x7BDF6C,L"Player names and round scores",L"Player / Total score / Round",M::Y,P::LeftHand,.155f,.153f},
 {L"Timer",0x7BDFEC,L"Round timer",L"05:45",M::Y,P::LeftHand,.053f,.036f},
 {L"Objective",0x7BE11C,L"Current mission objective",L"Mission objective",M::Always,P::Screen,.50f,0},
 {L"ButtonMashing",0x7BE8F0,L"Repeated input prompt",L"Tap repeatedly",M::Always,P::Screen,.50f,0},
 {L"HumanShield",0x7BE920,L"Human shield actions",L"Action",M::Always,P::LeftHand,.20f,.22f},
 {L"Escape",0x7BE9D0,L"Arcade escape prompt",L"Escape",M::Always,P::Screen,.50f,0},
 {L"CustomControls",0,L"Legacy control cards",L"Y hold: info / Stick: move / B tap: crouch",M::Hidden,P::LeftHand,.30f,0,true},
 {L"CustomInfoPrompt",0,L"Legacy wrist prompt",L"Hold Y for info",M::Hidden,P::LeftHand,.20f,0,true},
 {L"CustomVault",0,L"Legacy vault prompt",L"Hold B  Vault",M::Hidden,P::RightHand,.23f,.105f,true},
 {L"Reticle",0x7BDC14,L"Native reticle at the aim point",L"Reticle",M::Always,P::World,.10f,0},
 {L"HitMarkers",0,L"Hit confirmation",L"Hit",M::Always,P::World,.10f,0},
 {L"Vault",0x7BE9A0,L"Vault over a low obstacle",L"B (hold)",M::Always,P::RightHand,.06f,.04f}
}};
struct Option {Mode mode;Placement placement;float width,above;float across=0;};
struct Viewport {float x=0,y=0,w=1,h=1;};
inline bool RemapViewport(float* rows,const Viewport& from,const Viewport& to){
    if(!rows||!std::isfinite(from.x)||!std::isfinite(from.y)||!std::isfinite(from.w)||!std::isfinite(from.h)||
       !std::isfinite(to.x)||!std::isfinite(to.y)||!std::isfinite(to.w)||!std::isfinite(to.h)||from.w<=0||from.h<=0||to.w<=0||to.h<=0)return false;
    const float sx=from.w/to.w,sy=from.h/to.h;
    const float dx=(2*from.x+from.w-2*to.x-to.w)/to.w,dy=(2*to.y+to.h-2*from.y-from.h)/to.h;
    for(unsigned i=0;i<4;++i){rows[i]=rows[i]*sx+rows[12+i]*dx;rows[4+i]=rows[4+i]*sy+rows[12+i]*dy;}return true;
}
inline constexpr Option Default(Item i){const auto& d=Definitions[unsigned(i)];return {d.mode,d.placement,d.width,d.above,i==Item::Timer?.043f:i==Item::Pickup?.11f:0.f};}
inline constexpr bool Visible(Mode mode,bool y){return mode==Mode::Always||(mode==Mode::Y&&y);}
// PlayerInfo record 15 cycles reload, shoulder and pickup lessons even
// when neither gun is reloading. The targeted Grip label belongs to Pickup.
inline constexpr bool WeaponLesson(Mode mode,bool y,bool physicalInventory){
    return !physicalInventory&&Visible(mode,y);
}
struct WristSize {float width,maxHeight;};
inline constexpr WristSize WristPanel(Item item,float width,bool physical){
    if(!physical)return {width,0};
    const float scaled=width*.90f;
    // Short Y (hold) strings must not expand to fill the POI column.
    if(item==Item::Poi)return {std::min(scaled,.098f),.012f};
    return {scaled,0};
}
inline Item Native(std::uint32_t vtable){for(unsigned i=0;i<Definitions.size();++i)if(Definitions[i].vtable&&Definitions[i].vtable==vtable)return Item(i);return Item::Count;}
inline NativeWeaponIconKL2Math::Bounds Source(Item item){
    // One authored rectangle for every layer of each complete widget. Do not
    // centre each text/background batch on its own bounds or merge all panels.
    if(item==Item::Roster)return {-1.f,.05f,-.15f,1.f};
    if(item==Item::Timer)return {.55f,1.f,.65f,1.f};
    return {-1,1,-1,1};
}
inline Mode ParseMode(const wchar_t* s,Mode fallback){if(!_wcsicmp(s,L"always"))return M::Always;if(!_wcsicmp(s,L"y"))return M::Y;if(!_wcsicmp(s,L"hidden"))return M::Hidden;return fallback;}
inline Placement ParsePlacement(const wchar_t* s,Placement fallback){if(!_wcsicmp(s,L"left"))return P::LeftHand;if(!_wcsicmp(s,L"right"))return P::RightHand;if(!_wcsicmp(s,L"screen"))return P::Screen;if(!_wcsicmp(s,L"world"))return P::World;return fallback;}
inline const wchar_t* Name(Mode m){return m==M::Always?L"always":m==M::Y?L"y":L"hidden";}
inline const wchar_t* Name(Placement p){return p==P::LeftHand?L"left":p==P::RightHand?L"right":p==P::Screen?L"screen":L"world";}
}
