#pragma once
#include <cmath>
#include <cstdint>
#include <limits>
namespace NativeDualKL2Trigger {
struct Key {
    std::uintptr_t player=0,item=0,root=0,model=0,marker=0,markerGeometry=0;
    std::uint32_t itemReference=0,scene=0,recenterAck=UINT32_MAX;
};
inline bool Same(const Key& a,const Key& b){return a.player==b.player&&a.item==b.item&&a.root==b.root&&a.model==b.model&&
    a.marker==b.marker&&a.markerGeometry==b.markerGeometry&&a.itemReference==b.itemReference&&a.scene==b.scene&&a.recenterAck==b.recenterAck;}
struct Command {bool press=false,release=false;};
// GOG/Steam item +104. M77, Desert Eagle, revolvers and the two Hawks
// report mode 2. Their controller normally releases the trigger for them.
// SA61, MAC-10 and the automatic rifles report mode 4.
inline bool SupportedMode(std::uint32_t mode){return mode==1||mode==2||mode==4;}
inline bool UpdateRequested(Command command,bool nativeDown,bool blocked,bool ownerMatches,std::uint32_t mode){
    if(command.release||blocked||!SupportedMode(mode))return false;
    return command.press||(mode==4&&nativeDown&&ownerMatches);
}
struct FilteredInput {bool valid=false,pressed=false;std::uint32_t tick=0;};
inline bool Fresh(const FilteredInput& input,std::uint32_t now){return input.valid&&now-input.tick<=100;}
inline float Value(const FilteredInput& input,std::uint32_t now){return Fresh(input,now)?(input.pressed?1.f:0.f):std::numeric_limits<float>::quiet_NaN();}
inline bool SamePressed(const FilteredInput& expected,const FilteredInput& current,std::uint32_t now){
    return Fresh(expected,now)&&Fresh(current,now)&&expected.pressed&&current.pressed&&expected.tick==current.tick;
}
struct GameplayEpochGate {
    std::uint32_t epoch=0;bool known=false,waitingRelease=true;
    struct Result {bool reset=false,allow=false;};
    Result Step(std::uint32_t nextEpoch,bool active,std::uint32_t activationTick,
                bool haveVisual,std::uint32_t visualTick,std::uint32_t inputTick,float trigger,std::uint32_t filteredTick){
        Result out;
        if(!known||epoch!=nextEpoch){epoch=nextEpoch;known=true;waitingRelease=true;out.reset=true;}
        if(!active){waitingRelease=true;return out;}
        // Render publication alone cannot turn a pre-focus released input
        // into a release after activation. Require the actual input sample
        // as well; both DWORD comparisons tolerate a GetTickCount wrap.
        if(!haveVisual||visualTick-activationTick>=0x80000000u||inputTick==activationTick||inputTick-activationTick>=0x80000000u||
           filteredTick==activationTick||filteredTick-activationTick>=0x80000000u||
           !std::isfinite(trigger)||trigger<0||trigger>1)return out;
        if(waitingRelease){if(trigger>.35f)return out;waitingRelease=false;}
        out.allow=true;return out;
    }
};
struct State {
    Key key{};std::uint32_t tick=0;bool valid=false,pressed=false,blocked=true,nativeDown=false;
    Command Step(const Key& next,float trigger,bool eligible,std::uint32_t now){
        const bool input=std::isfinite(trigger)&&trigger>=0&&trigger<=1;
        const bool known=eligible&&input&&next.player&&next.item&&next.root&&next.model&&next.marker&&next.markerGeometry&&
            next.itemReference&&next.scene&&next.recenterAck!=UINT32_MAX;
        const bool reset=!known||!valid||!Same(key,next)||now-tick>150;
        if(reset){const bool release=nativeDown;*this={};key=next;tick=now;valid=known;
            // Missing input never constitutes a release. A carried trigger
            // must go up after context/owner/tracking/hand changes.
            pressed=!input||trigger>.55f;blocked=pressed;return {false,release};}
        const bool down=trigger>(pressed?.35f:.55f),edge=down&&!pressed;
        pressed=down;if(!down)blocked=false;
        Command out;out.release=nativeDown&&!down;if(out.release)nativeDown=false;
        out.press=edge&&!blocked;if(out.press)nativeDown=true;tick=now;return out;
    }
};
}
