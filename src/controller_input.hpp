#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "cover_gesture.hpp"
#include "weapon_hands/throw_motion.hpp"
#include "native_arcade_escape_kl2.hpp"

// Platform-independent Touch mapping. The host supplies only controller data
// and applies the resulting desired key/button state through SendInput.
namespace ControllerInput {
enum class Context { Suspended, Menu, Game, Actions, Inventory, Map };
enum class TurnMode { Mouse,Snap,Smooth };
enum Button : std::uint32_t {
    A=1u<<0, B=1u<<1, X=1u<<2, Y=1u<<3,
    LThumb=1u<<4, RThumb=1u<<5, Menu=1u<<6
};
enum Key : unsigned {
    Enter=0x0d, Shift=0x10, Control=0x11, CapsLock=0x14, Escape=0x1b,
    Space=0x20, Home=0x24, Left=0x25, Up=0x26, Right=0x27, Down=0x28
};
struct Input {
    float leftX=0,leftY=0,rightX=0,rightY=0;
    float leftTrigger=0,rightTrigger=0,leftGrip=0,rightGrip=0;
    std::uint32_t buttons=0;
    // Game publishes the actual horizontal view relative to its input camera.
    // Positive yaw points toward the game's native right direction.
    float movementYaw=0;
    bool movementYawValid=false;
    bool coverKnown=false,covered=false,weaponLeft=false,humanShield=false;
    bool stanceKnown=false,nativeCrouched=false;
    // Fresh game-owned sniper/eye alignment proof, not an ordinary LT aim.
    bool sniperAim=false;
    unsigned pickupMask=0;
    bool physicalInventory=false,weaponPrompt=false,propUse=false,carryingProp=false,manualEject=false;
    unsigned heldWeapons=0;
    unsigned recoveryKey=0;
    bool vaultAction=false;
    bool nativeTraversal=false;
    unsigned escapePrompts=0;
};
struct Settings {
    float deadzone=0.35f,trigger=0.55f,mouseSensitivity=14.f;
    float menuThreshold=0.55f,menuMouseSensitivity=10.f;
    bool rightStickPitch=false,menuWasd=true,menuMouse=false,movementHeadRelative=true;
    bool leftTriggerAim=false,yOpensMenu=false;
    // KL2's pinned InputAction table differs from Contracts: C is cover,
    // Q cycles weapons, and its menu input actions use arrow keys.
    bool kaneLynch2=false;
    bool holdCover=true;
    bool directVault=false;
    bool crouchToggle=false;
    TurnMode turnMode=TurnMode::Mouse;
    float snapTurnDegrees=30.f,smoothTurnDegreesPerSecond=90.f;
};
struct Output {
    std::array<bool,256> keys{};
    bool leftMouse=false,rightMouse=false,recenter=false,gameplayHud=false,secondaryFire=false;
    // Ctrl remains a desired stance for movement policy. Only actual B/A intent
    // authorizes the host's native rising-edge adapter, never a posture seed.
    bool crouchIntentOwned=false;
    bool coverBusy=false,sprintRequested=false;
    bool vaultRequested=false;
    bool recoveryRequested=false;
    unsigned pickupHand=2,ejectHand=2;
    unsigned escapeActions=0;
    float mouseX=0,mouseY=0;
    float turnYawDelta=0;
};
// Convert repeated menu key pulses into one native queue event per edge.
// Direction repeats have release phases; held confirm/back must not repeat.
class NativeMenuEdges {
public:
    unsigned Step(const Output& out) {
        const unsigned keys[]={Down,Up,Left,Right,Enter,Home,Escape};
        const unsigned messages[]={0x7B,0x7C,0x7D,0x7E,0x7F,0x81,0x86};
        unsigned mask=0;for(unsigned i=0;i<7;++i)if(out.keys[keys[i]])mask|=1u<<i;
        const auto fresh=mask&~previous_;previous_=mask;
        for(int i=6;i>=0;--i)if(fresh&(1u<<i))return messages[i];
        return 0;
    }
    void Reset(){previous_=0;}
private:unsigned previous_=0;
};

class RepeatingDirection {
public:
    // Deliberate press/release pulses also work in menus using DirectInput
    // state edges, which do not receive Windows keyboard auto-repeat.
    bool Step(int direction,std::uint32_t now) {
        if(!direction){Reset();return false;}
        if(direction!=direction_) {
            direction_=direction;pulseStart_=now;nextPulse_=now+350;
        } else if(static_cast<std::int32_t>(now-nextPulse_)>=0) {
            pulseStart_=now;nextPulse_=now+160;
        }
        return now-pulseStart_<60;
    }
    void Reset(){direction_=0;pulseStart_=nextPulse_=0;}
private:
    int direction_=0;
    std::uint32_t pulseStart_=0,nextPulse_=0;
};

class PressPulse {
public:
    bool Step(bool pressed,std::uint32_t now,std::uint32_t duration=60) {
        if(pressed&&!pressed_){start_=now;running_=true;}
        pressed_=pressed;
        if(running_&&now-start_>=duration)running_=false;
        return running_;
    }
    void Reset(){pressed_=running_=false;start_=0;}
private:
    bool pressed_=false,running_=false;
    std::uint32_t start_=0;
};

// The native weapon cycle is a tap; a deliberate Y hold reveals HUD and turns toward the game point of interest.
// Missing intermediate polls must never turn a long hold into a weapon tap.
inline float PointOfInterestTurn(float bearing,std::uint32_t elapsedMs){
    if(!std::isfinite(bearing)||std::fabs(bearing)<.035f)return 0;
    // Native target feedback arrives slower than host tracking. A constant
    // 90deg/s step overshot the goal while repeatedly consuming an old angle.
    // Proportional braking stays stable through the native frame delay.
    const float speed=std::clamp(bearing*3.f,-1.5707963268f,1.5707963268f);
    return speed*std::min(elapsedMs,25u)/1000.f;
}
class HudButton {
public:
    struct Result {bool tap=false,show=false;};
    Result Step(bool down,std::uint32_t now){
        if(down&&!down_){start_=now;held_=false;}
        if(down_&&now-start_>=350)held_=true;
        const Result result{down_&&!down&&!held_,down&&held_};down_=down;return result;
    }
    void Reset(){down_=held_=false;start_=0;}
private:
    bool down_=false,held_=false;std::uint32_t start_=0;
};

class TraversalButton {
public:
    struct Result {bool tap=false,vault=false;};
    Result Step(bool down,bool available,std::uint32_t now){
        if(down&&!down_){start_=now;held_=sent_=false;}
        if((down||down_)&&now-start_>=350)held_=true;
        if((down||down_)&&held_&&available&&!sent_){sent_=true;pulse_=true;pulseStart_=now;}
        const bool tap=down_&&!down&&!held_;down_=down;
        if(pulse_&&now-pulseStart_>=120)pulse_=false;
        return {tap,pulse_};
    }
    void Reset(){*this={};}
private:
    bool down_=false,held_=false,sent_=false,pulse_=false;
    std::uint32_t start_=0,pulseStart_=0;
};

// A stationary tap reloads. Movement during the press reserves A for sprint,
// even if the stick returns to centre before A is released.
class ReloadSprintButton {
public:
    struct Result {bool reload=false,sprint=false;};
    Result Step(bool down,bool moving,bool sprintEligible,std::uint32_t now){
        if(down&&!down_){start_=now;moved_=false;}
        moved_|=(down||down_)&&moving;
        const bool held=(down||down_)&&now-start_>=350;
        const Result result{down_&&!down&&!moved_&&!held,down&&held&&moving&&sprintEligible};
        down_=down;return result;
    }
    void Reset(){*this={};}
private:bool down_=false,moved_=false;std::uint32_t start_=0;
};

class Mapper {
public:
    Output Step(const Input& raw,const Settings& settings,Context context,
                std::uint32_t now,bool active=true) {
        Output result{};
        if(!active||context==Context::Suspended){Reset();return result;}
        const float dt=initialized_?std::min(50.f,float(now-lastTick_)):0.f;
        if(!initialized_||context_!=context) {
            // Holding fire while closing a menu must not fire in the mission;
            // held sticks also need to return to centre after a mode/focus change.
            blockedButtons_=raw.buttons;
            blockedAnalog_=AnalogButtons(raw,settings.trigger);
            sniperAimBlocked_=raw.sniperAim;
            leftBlocked_=std::hypot(raw.leftX,raw.leftY)>settings.deadzone;
            rightBlocked_=std::hypot(raw.rightX,raw.rightY)>settings.deadzone;
            vertical_.Reset();horizontal_.Reset();menuDirection_=0;
            confirm_.Reset();back_.Reset();reload_.Reset();map_.Reset();inventory_.Reset();zoomOut_.Reset();
            hudButton_.Reset();
            reloadSprint_.Reset();reloadTap_.Reset();ResetPickup();
            recenterConsumed_=false;context_=context;initialized_=true;
            crouched_=crouchPressed_=sprintPressed_=false;crouchIntentOwned_=false;coverGesture_.Reset();recoveryPulse_.Reset();traversalButton_.Reset();
        }
        if(settings.kaneLynch2&&raw.humanShield!=humanShield_){
            humanShield_=raw.humanShield;blockedButtons_|=raw.buttons&(A|B|X|Y);
            blockedAnalog_|=AnalogButtons(raw,settings.trigger)&12u;
            reload_.Reset();inventory_.Reset();hudButton_.Reset();coverGesture_.Reset();recoveryPulse_.Reset();traversalButton_.Reset();
            reloadSprint_.Reset();reloadTap_.Reset();ResetPickup();
            crouched_=crouchPressed_=false;crouchIntentOwned_=false;
            sniperAimBlocked_|=raw.sniperAim;
        }
        const unsigned prompts=settings.kaneLynch2&&context==Context::Game?raw.escapePrompts&NativeArcadeEscapeKL2::Mask:0;
        const unsigned changed=prompts^escapePrompts_;
        if(changed&NativeArcadeEscapeKL2::Share){
            blockedButtons_|=raw.buttons&(X|Y);
            inventory_.Reset();hudButton_.Reset();ResetPickup();
        }
        if(changed&NativeArcadeEscapeKL2::Hold){
            blockedButtons_|=raw.buttons&A;
            reload_.Reset();reloadSprint_.Reset();reloadTap_.Reset();
        }
        escapePrompts_=prompts;
        lastTick_=now;
        blockedButtons_&=raw.buttons;
        const auto analog=AnalogButtons(raw,settings.trigger);
        if(settings.kaneLynch2&&(raw.weaponLeft!=weaponLeft_||raw.heldWeapons!=previousWeapons_||raw.physicalInventory!=physical_)){
            if(!raw.physicalInventory||raw.weaponLeft!=weaponLeft_||raw.physicalInventory!=physical_)blockedAnalog_|=analog&3;
            else blockedAnalog_|=analog&(raw.heldWeapons^previousWeapons_)&3;
            // A pending off-hand press belongs to that dual grip. Dropping
            // either weapon must not promote it to a reload of the survivor.
            if(raw.physicalInventory&&physical_&&raw.heldWeapons!=previousWeapons_){
                reloadHand_=directEject_=2;
                reloadTap_.Reset();
                if(previousWeapons_==3)blockedButtons_|=raw.buttons&(A|X);
            }
            if(raw.physicalInventory!=physical_){blockedButtons_|=raw.buttons&(A|X|Y);ResetPickup();reloadTap_.Reset();hudButton_.Reset();}
            weaponLeft_=raw.weaponLeft;previousWeapons_=raw.heldWeapons;physical_=raw.physicalInventory;
        }
        blockedAnalog_&=analog;
        sniperAimBlocked_=sniperAimBlocked_&&raw.sniperAim;
        if(std::hypot(raw.leftX,raw.leftY)<=settings.deadzone)leftBlocked_=false;
        if(std::hypot(raw.rightX,raw.rightY)<=settings.deadzone)rightBlocked_=false;
        Input input=raw;
        input.buttons&=~blockedButtons_;
        if(settings.kaneLynch2&&raw.nativeTraversal){
            blockedButtons_|=raw.buttons&B;input.buttons&=~(raw.buttons&B);
            traversalButton_.Reset();crouchIntentOwned_=false;
        }
        if(settings.kaneLynch2&&raw.recoveryKey!=recoveryKey_){
            recoveryKey_=raw.recoveryKey;coverGesture_.Reset();recoveryPulse_.Reset();traversalButton_.Reset();
            crouchIntentOwned_=false;crouched_=crouchPressed_=false;
            if(!recoveryKey_){blockedButtons_|=raw.buttons&B;input.buttons&=~B;}
        }
        if(leftBlocked_)input.leftX=input.leftY=0;
        if(rightBlocked_)input.rightX=input.rightY=0;
        const auto available=analog&~blockedAnalog_;
        const bool leftTrigger=(available&1)!=0,rightTrigger=(available&2)!=0;
        const bool leftGrip=(available&4)!=0,rightGrip=(available&8)!=0;
        const auto recenterMask=settings.kaneLynch2?RThumb:(LThumb|RThumb);
        const bool physicalRecenterHeld=(raw.buttons&recenterMask)!=0;
        const bool chord=(input.buttons&recenterMask)==recenterMask;
        if(!physicalRecenterHeld)recenterConsumed_=false;
        if(!chord)recenterHolding_=false;
        else if(!recenterHolding_){recenterHolding_=true;recenterStart_=now;}
        result.recenter=chord&&!recenterConsumed_&&(!settings.kaneLynch2||now-recenterStart_>=650);
        if(result.recenter){
            recenterConsumed_=true;crouched_=crouchPressed_=sprintPressed_=false;crouchIntentOwned_=false;coverGesture_.Reset();recoveryPulse_.Reset();traversalButton_.Reset();
            inventory_.Reset();hudButton_.Reset();
            reloadSprint_.Reset();reloadTap_.Reset();ResetPickup();reload_.Reset();
            // Calibration invalidates all carried gameplay edges, not just
            // deferred A/Y gestures. Each held control must release first.
            blockedButtons_|=raw.buttons;blockedAnalog_|=analog;
            leftBlocked_=std::hypot(raw.leftX,raw.leftY)>settings.deadzone;
            rightBlocked_=std::hypot(raw.rightX,raw.rightY)>settings.deadzone;
        }
        // A recenter gesture owns both sticks until both clicks are released.
        // It must not also crouch, walk, turn, confirm or fire in the new view.
        if(recenterConsumed_&&physicalRecenterHeld){
            // The chord itself is filtered after activation. Its physical
            // release still owns the boundary, including newly pressed input.
            blockedButtons_|=raw.buttons;blockedAnalog_|=analog;
            if(std::hypot(raw.leftX,raw.leftY)>settings.deadzone)leftBlocked_=true;
            if(std::hypot(raw.rightX,raw.rightY)>settings.deadzone)rightBlocked_=true;
            return result;
        }
        const bool menuButton=(input.buttons&Menu)!=0;
        if(context==Context::Game) {
            if(prompts&NativeArcadeEscapeKL2::Share){
                if(input.buttons&X)result.escapeActions|=NativeArcadeEscapeKL2::Share;
                input.buttons&=~X;
                input.pickupMask=0;
            }
            if(prompts&NativeArcadeEscapeKL2::Hold){
                if(input.buttons&A)result.escapeActions|=NativeArcadeEscapeKL2::Hold;
                input.buttons&=~A;
            }
            float x=input.leftX,y=input.leftY;
            const bool movementReady=!settings.movementHeadRelative||
                (input.movementYawValid&&std::isfinite(input.movementYaw));
            if(movementReady&&std::hypot(x,y)>settings.deadzone) {
                if(settings.movementHeadRelative) {
                    const float sine=std::sin(input.movementYaw),cosine=std::cos(input.movementYaw);
                    const float bodyX=x*cosine+y*sine;
                    y=y*cosine-x*sine;x=bodyX;
                }
                // Eight stable sectors, including diagonals. Applying a second
                // square deadzone after rotation would distort the direction.
                const float edge=std::hypot(x,y)*0.38268343f;
                result.keys['W']=y>edge;result.keys['S']=y<-edge;
                result.keys['A']=x<-edge;result.keys['D']=x>edge;
            }
            const bool physical=settings.kaneLynch2&&input.physicalInventory;
            if(!(input.buttons&Y))weaponUseBlocked_=false;
            if(physical&&input.weaponPrompt&&(input.buttons&Y))weaponUseBlocked_=true;
            const bool use=(input.buttons&(physical?Y:X))!=0&&(!physical||!weaponUseBlocked_);
            result.keys['E']=settings.kaneLynch2?use&&(!physical||!input.weaponPrompt):rightGrip||(input.buttons&A)!=0;
            // Holding Y for the HUD must never start a native grab. Physical
            // strikes run independently. Keep legacy X and scripted releases.
            result.keys['F']=settings.kaneLynch2&&!physical&&!input.humanShield&&use;
            if(physical&&input.propUse&&input.weaponPrompt&&!input.humanShield&&!input.nativeTraversal&&!prompts)
                result.keys['E']=true;
            if(settings.kaneLynch2&&!physical){
                const bool fresh[2]={leftGrip&&!pickupGripHeld_[0],rightGrip&&!pickupGripHeld_[1]};
                pickupGripHeld_[0]=leftGrip;pickupGripHeld_[1]=rightGrip;
                if(pickupHand_<2&&now-pickupStarted_>=250)pickupHand_=2;
                const unsigned candidates=(fresh[0]&&(input.pickupMask&1)?1u:0u)|(fresh[1]&&(input.pickupMask&2)?2u:0u);
                const bool request=pickupHand_==2&&!input.humanShield&&!(input.buttons&X)&&(candidates==1||candidates==2);
                if(request){pickupHand_=candidates==1?0:1;pickupStarted_=now;}
                if(input.humanShield||(input.buttons&X)){pickupPulse_.Reset();pickupHand_=2;}
                if(pickupPulse_.Step(request,now)){
                    if(pickupHand_<2&&(input.pickupMask&(1u<<pickupHand_)))result.keys['E']=true;
                }
                // The native input consumer may run after the context caption
                // vanished. Retain only the hand metadata, never a stale E.
                result.pickupHand=pickupHand_;
            }
            // Cover is a gameplay action (also needed for traversal/recovery),
            // independent of physical VR aiming. Reserve grips for hand use.
            result.keys['C']=settings.kaneLynch2&&!settings.directVault&&!input.humanShield&&!settings.holdCover&&leftTrigger;
            result.keys[Shift]=!settings.kaneLynch2&&leftGrip;
            const bool primary=reload_.Step((input.buttons&(settings.kaneLynch2?A:B))!=0,now);
            result.keys['R']=primary&&!settings.kaneLynch2;
            if(settings.kaneLynch2&&input.humanShield)result.keys['F']=primary;
            if(!settings.kaneLynch2)result.keys['M']=map_.Step((input.buttons&X)!=0,now);
            // Hold Y reveals HUD and native ObjectView (including Locate weapons).
            // Native PointOfInterest Y and the automatic camera turn stay off.
            if(settings.kaneLynch2){
                const auto hud=hudButton_.Step((input.buttons&Y)!=0,now);
                result.keys['Q']=inventory_.Step(!physical&&hud.tap&&!input.humanShield&&!(prompts&NativeArcadeEscapeKL2::Share),now);result.gameplayHud=hud.show;result.keys['O']=hud.show;
            }else result.keys['Q']=!settings.yOpensMenu&&inventory_.Step((input.buttons&Y)!=0,now);
            result.keys[Escape]=back_.Step(menuButton||(!settings.kaneLynch2&&settings.yOpensMenu&&(input.buttons&Y)!=0),now);
            const bool recovering=settings.kaneLynch2&&(input.recoveryKey=='C'||input.recoveryKey=='E');
            const bool crouchPressed=!(settings.kaneLynch2&&input.humanShield)&&!recovering&&(input.buttons&(settings.kaneLynch2?B:RThumb))!=0;
            const bool moving=result.keys['W']||result.keys['A']||result.keys['S']||result.keys['D'];
            // Before our first gesture, follow genuine native posture. Once
            // B owns the intent, delayed Ctrl feedback cannot undo a stand.
            if(settings.kaneLynch2&&!crouchIntentOwned_&&input.stanceKnown){
                crouched_=input.nativeCrouched;
            }
            if(settings.kaneLynch2&&crouchPressed&&!settings.directVault)crouchIntentOwned_=true;
            if(recovering){
                traversalButton_.Reset();
                const bool held=(input.buttons&B)!=0;
                const bool pulse=recoveryPulse_.Step(held,now,140);
                result.recoveryRequested=input.recoveryKey=='C'&&(held||pulse);
                result.keys[input.recoveryKey]=result.keys[input.recoveryKey]||held||pulse;
                result.keys[Control]=false;result.coverBusy=true;
            } else if(settings.kaneLynch2&&settings.directVault) {
                const auto action=traversalButton_.Step(crouchPressed,input.vaultAction&&!use&&!input.nativeTraversal,now);
                if(action.tap){crouched_=!crouched_;crouchIntentOwned_=true;}
                result.vaultRequested=action.vault;result.coverBusy=action.vault||input.nativeTraversal;
                result.keys['C']=false;
                result.keys[Control]=crouched_&&!input.nativeTraversal;
            } else if(settings.kaneLynch2&&settings.holdCover) {
                result.keys['C']=coverGesture_.Step(crouchPressed,crouched_,input.coverKnown,input.covered,now,moving);
                result.coverBusy=coverGesture_.Busy();
                result.keys[Control]=crouched_;
            } else if(settings.kaneLynch2&&settings.crouchToggle) {
                if(crouchPressed&&!crouchPressed_)crouched_=!crouched_;
                result.keys[Control]=crouched_;
            } else result.keys[Control]=(!settings.kaneLynch2&&!settings.leftTriggerAim&&leftTrigger)||crouchPressed;
            crouchPressed_=crouchPressed;
            result.crouchIntentOwned=settings.kaneLynch2&&!input.humanShield&&!recovering&&crouchIntentOwned_;
            if(settings.kaneLynch2) {
                const bool sprintPressed=(input.buttons&LThumb)!=0;
                // Running is a preference, not a transient held key. Keep it
                // across menu/focus/recenter and let a fresh click always work.
                const bool lowPose=result.keys[Control]||(input.stanceKnown&&input.nativeCrouched)||
                    (input.coverKnown&&input.covered);
                if(sprintPressed&&!sprintPressed_&&!input.humanShield&&!lowPose) {
                    sprinting_=!sprinting_;
                }
                sprintPressed_=sprintPressed;
                // Native WASD is an ordinary run; Shift is fast sprint.
                // Crouch always uses its native run, retaining standing choice.
                result.keys[CapsLock]=moving&&!sprinting_&&!lowPose&&!input.humanShield;
                // B owns recovery. A/X can still eject the held weapon's magazine
                // on the ground, without asking the character to get up.
                if(physical&&!input.humanShield){
                    // A physical offhand request stays on its original hand.
                    // Only stock reloads wait for primary promotion.
                    const unsigned buttons=input.buttons&(A|X);
                    const unsigned fresh=buttons&~reloadButtons_;reloadButtons_=buttons;
                    const unsigned primaryHand=input.weaponLeft?0:1;
                    if(fresh&&input.heldWeapons&&!input.nativeTraversal){
                        reloadHand_=input.heldWeapons==3?(fresh==X?0:fresh==A?1:primaryHand):primaryHand;
                        reloadRequested_=now;
                        independentRequest_=input.heldWeapons==3&&input.manualEject&&reloadHand_!=primaryHand;
                    }
                    if(independentRequest_&&(input.heldWeapons!=3||reloadHand_==primaryHand))reloadHand_=2;
                    if(input.heldWeapons==3&&reloadHand_<2&&
                       (input.leftGrip<=ThrowMotion::Release||input.rightGrip<=ThrowMotion::Release))reloadHand_=2;
                    if(now-reloadRequested_>350||!(input.heldWeapons&(1u<<reloadHand_))||input.nativeTraversal)reloadHand_=2;
                    const bool ready=reloadHand_==primaryHand;
                    if(ready)reloadHand_=2;
                    // In physical mode the legacy pickup metadata is free.
                    result.pickupHand=reloadHand_;
                    // Choose the route once per press. A manual eject goes to
                    // simulation only, never into the game's full-body R action.
                    if(ready)directEject_=input.manualEject?primaryHand:2;
                    if(reloadTap_.Step(ready,now,100)&&input.heldWeapons){
                        if(directEject_==2)result.keys['R']=true;
                        else if(directEject_==primaryHand)result.ejectHand=directEject_;
                    }
                    result.sprintRequested=!recovering&&moving&&sprintPressed&&!lowPose&&!result.coverBusy;
                    if(result.sprintRequested){result.keys[Shift]=true;result.keys[CapsLock]=false;}
                }else if(!input.humanShield&&!recovering){
                    const auto action=reloadSprint_.Step((input.buttons&A)!=0,moving,
                        !crouchPressed&&!result.coverBusy&&!(input.coverKnown&&input.covered),now);
                    result.keys['R']=reloadTap_.Step(action.reload,now);
                    result.sprintRequested=action.sprint;
                    if(action.sprint){
                        // A owns a real stand intent. Wait for native posture
                        // acknowledgement before holding Shift; do not fight
                        // a crouch toggle with sprint in the same game update.
                        crouched_=false;crouchIntentOwned_=true;
                        result.crouchIntentOwned=true;result.keys[Control]=false;
                        result.keys[CapsLock]=false;
                        result.keys[Shift]=input.stanceKnown&&!input.nativeCrouched;
                    }
                }else{
                    if(recovering&&!input.humanShield)blockedButtons_|=input.buttons&A;
                    reloadSprint_.Reset();reloadTap_.Reset();ResetPickup();
                }
            }
            result.rightMouse=settings.kaneLynch2?
                !input.humanShield&&((input.sniperAim&&!sniperAimBlocked_)||
                    (!settings.directVault&&settings.holdCover&&coverGesture_.AllowPeek(input.coverKnown,input.covered)&&moving&&!coverGesture_.AdvanceHeld())):
                settings.leftTriggerAim&&leftTrigger;
            result.leftMouse=settings.kaneLynch2&&input.weaponLeft?leftTrigger:rightTrigger;
            // Independent native LEFT must consume the same context/focus/
            // calibration filtering as ordinary synthesized mouse fire.
            result.secondaryFire=settings.kaneLynch2&&!input.humanShield&&leftTrigger;
            if(physical&&!input.humanShield){
                const bool grip[2]={input.leftGrip>.4f,input.rightGrip>.4f};
                const unsigned lead=input.weaponLeft?0:1;
                result.leftMouse=result.leftMouse&&grip[lead]&&(input.heldWeapons&(1u<<lead));
                result.secondaryFire=input.heldWeapons==3&&grip[1-lead]&&(lead?leftTrigger:rightTrigger);
                // Native mouse fire throws the portable. Keep the filtered
                // trigger on the independent channel until grip release.
                if(input.carryingProp){
                    result.secondaryFire=result.leftMouse&&input.heldWeapons==(1u<<lead);
                    result.leftMouse=false;
                }
            }
            const float turn=StickSpeed(input.rightX,settings.deadzone);
            if(settings.turnMode==TurnMode::Mouse)result.mouseX=turn*settings.mouseSensitivity*(dt/16.6f);
            else if(!recenterConsumed_) {
                if(settings.turnMode==TurnMode::Smooth)
                    result.turnYawDelta=turn*settings.smoothTurnDegreesPerSecond*(3.1415926536f/180000.f)*dt;
                else {
                    if(std::hypot(input.rightX,input.rightY)<=settings.deadzone)snapArmed_=true;
                    if(snapArmed_&&std::fabs(input.rightX)>=.65f&&std::fabs(input.rightX)>=std::fabs(input.rightY)) {
                        result.turnYawDelta=std::copysign(settings.snapTurnDegrees*(3.1415926536f/180.f),input.rightX);
                        snapArmed_=false;
                    }
                }
            }
            if(settings.turnMode==TurnMode::Mouse&&settings.rightStickPitch)
                result.mouseY=-StickSpeed(input.rightY,settings.deadzone)*settings.mouseSensitivity*(dt/16.6f);
        } else {
            float menuX=input.leftX,menuY=input.leftY;
            if(settings.kaneLynch2&&!settings.menuMouse&&
               std::hypot(input.rightX,input.rightY)>std::hypot(menuX,menuY)) {
                menuX=input.rightX;menuY=input.rightY;
            }
            menuDirection_=MenuDirection(menuX,menuY,settings.menuThreshold,menuDirection_);
            const bool verticalPulse=vertical_.Step(std::abs(menuDirection_)==2?menuDirection_:0,now);
            const bool horizontalPulse=horizontal_.Step(std::abs(menuDirection_)==1?menuDirection_:0,now);
            // Contracts' native SelectForward/Backward/Left/Right actions
            // follow WASD in the retail configuration, including pause menus.
            result.keys[settings.menuWasd?'W':Up]=verticalPulse&&menuDirection_==2;
            result.keys[settings.menuWasd?'S':Down]=verticalPulse&&menuDirection_==-2;
            result.keys[settings.menuWasd?'A':Left]=horizontalPulse&&menuDirection_==-1;
            result.keys[settings.menuWasd?'D':Right]=horizontalPulse&&menuDirection_==1;
            const bool confirm=confirm_.Step((input.buttons&A)!=0||(!settings.menuMouse&&rightTrigger),now);
            const bool back=back_.Step(menuButton||(input.buttons&B)!=0||(settings.kaneLynch2&&(input.buttons&Y)!=0)||
                (context==Context::Inventory&&(input.buttons&Y)!=0)||
                (context==Context::Map&&(input.buttons&X)!=0),now);
            if(context==Context::Inventory) {
                // Native inventory equips with LMB and closes with RMB; Enter
                // is only a main/pause-menu confirmation in this game.
                result.leftMouse=confirm;result.rightMouse=back;
            } else if(context==Context::Map) {
                result.leftMouse=confirm;
                result.rightMouse=zoomOut_.Step(leftTrigger,now);
                result.keys['M']=back;
            } else {
                result.keys[Enter]=confirm;result.keys[Escape]=back;
            }
            if(context==Context::Menu) {
                // The equipment screen advances with the native Right Arrow
                // action, independently of WASD item navigation and Enter.
                const bool nextScreen=map_.Step((input.buttons&X)!=0,now);
                result.keys[settings.kaneLynch2?Home:Right]=
                    result.keys[settings.kaneLynch2?Home:Right]||nextScreen;
            }
            if(settings.menuMouse) {
                result.leftMouse=result.leftMouse||rightTrigger;
                result.mouseX=StickSpeed(input.rightX,settings.deadzone)*settings.menuMouseSensitivity*(dt/16.6f);
                result.mouseY=-StickSpeed(input.rightY,settings.deadzone)*settings.menuMouseSensitivity*(dt/16.6f);
            }
        }
        return result;
    }
    void Reset() {
        initialized_=false;lastTick_=0;blockedButtons_=blockedAnalog_=0;
        sniperAimBlocked_=false;
        leftBlocked_=rightBlocked_=recenterConsumed_=false;menuDirection_=0;
        recenterHolding_=false;recenterStart_=0;
        snapArmed_=true;
        // Release all synthesized input, preserving the user's walk/run choice.
        crouched_=crouchPressed_=sprintPressed_=false;crouchIntentOwned_=false;
        coverGesture_.Reset();recoveryPulse_.Reset();traversalButton_.Reset();
        recoveryKey_=0;
        escapePrompts_=0;
        hudButton_.Reset();
        reloadSprint_.Reset();reloadTap_.Reset();ResetPickup();
        vertical_.Reset();horizontal_.Reset();
        confirm_.Reset();back_.Reset();reload_.Reset();map_.Reset();inventory_.Reset();zoomOut_.Reset();
    }
private:
    void ResetPickup(){independentRequest_=false;directEject_=2;reloadHand_=2;reloadButtons_=0;pickupPulse_.Reset();pickupGripHeld_[0]=pickupGripHeld_[1]=false;pickupHand_=2;pickupStarted_=0;}
    static std::uint32_t AnalogButtons(const Input& input,float threshold) {
        return (input.leftTrigger>threshold?1u:0u)|(input.rightTrigger>threshold?2u:0u)|
            (input.leftGrip>threshold?4u:0u)|(input.rightGrip>threshold?8u:0u);
    }
    static float StickSpeed(float value,float deadzone) {
        if(!std::isfinite(value)||std::fabs(value)<=deadzone)return 0;
        return std::copysign((std::min(1.f,std::fabs(value))-deadzone)/(1.f-deadzone),value);
    }
    static int MenuDirection(float x,float y,float threshold,int current) {
        const bool vertical=std::fabs(y)>=std::fabs(x);
        const float magnitude=vertical?std::fabs(y):std::fabs(x);
        const int candidate=vertical?(y>0?2:-2):(x>0?1:-1);
        // A little hysteresis avoids rapid release/re-press near the threshold.
        if(magnitude>=threshold)return candidate;
        if(candidate==current&&magnitude>=threshold*0.65f)return current;
        return 0;
    }
    bool initialized_=false,leftBlocked_=false,rightBlocked_=false,recenterConsumed_=false;
    bool snapArmed_=true;
    bool crouched_=false,crouchPressed_=false,crouchIntentOwned_=false;
    unsigned directEject_=2,reloadHand_=2,reloadButtons_=0,previousWeapons_=0;std::uint32_t reloadRequested_=0;bool physical_=false,weaponUseBlocked_=false,independentRequest_=false;
    bool weaponLeft_=false,humanShield_=false,sniperAimBlocked_=false;
    CoverGesture coverGesture_;
    PressPulse recoveryPulse_;unsigned recoveryKey_=0,escapePrompts_=0;
    TraversalButton traversalButton_;
    HudButton hudButton_;
    ReloadSprintButton reloadSprint_;
    bool sprinting_=false,sprintPressed_=false;
    bool recenterHolding_=false;
    std::uint32_t recenterStart_=0;
    Context context_=Context::Suspended;
    std::uint32_t lastTick_=0,blockedButtons_=0,blockedAnalog_=0;
    int menuDirection_=0;
    RepeatingDirection vertical_,horizontal_;
    PressPulse confirm_,back_,reload_,reloadTap_,map_,inventory_,zoomOut_;
    PressPulse pickupPulse_;bool pickupGripHeld_[2]{};unsigned pickupHand_=2;
    std::uint32_t pickupStarted_=0;
};
} // namespace ControllerInput
