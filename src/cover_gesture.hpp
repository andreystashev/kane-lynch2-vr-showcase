#pragma once
#include <cstdint>
namespace ControllerInput {
// Release keeps cover; a separate hold begun IN cover owns traversal.
class CoverGesture {
public:
    bool Step(bool pressed,bool& crouched,bool known,bool covered,std::uint32_t now,bool moving=false) {
        advance_=false;
        if(entryPulse_&&(now-pulseStart_>=120||(known&&covered)))entryPulse_=false;
        if(exitPending_&&known&&(!covered||now-exitStart_>=600))exitPending_=false;
        if(pressed&&!pressed_){
            start_=now;wasCrouched_=crouched;startedCovered_=known&&covered&&!exitPending_;
            crouched=true;long_=entrySent_=exitPulse_=false;
        }
        if((pressed||pressed_)&&now-start_>=350){long_=true;crouched=true;}
        if(!pressed&&pressed_){
            if(long_){
                crouched=true;
                // A stalled host may first observe the350ms threshold on
                // release. The completed hold still owns one entry command.
                if(!startedCovered_&&!entrySent_&&!(known&&covered)){
                    entrySent_=entryPulse_=true;pulseStart_=now;
                }
            }
            else if(startedCovered_){
                crouched=true;
                if(known&&covered){exitPulse_=exitPending_=true;pulseStart_=exitStart_=now;}
            }
            else crouched=!wasCrouched_;
        }
        pressed_=pressed;
        if(!pressed){
            // Releasing just after350ms must not truncate the native tap
            // to one host poll. Finish the bounded command independently.
            if(entryPulse_)return true;
            if(exitPulse_&&now-pulseStart_<60)return true;
            exitPulse_=false;return false;
        }
        if(!long_)return entryPulse_;
        if(startedCovered_){
            // Stale feedback must not initiate a cover transfer.
            advance_=known&&covered&&moving;return advance_;
        }
        if(known&&covered)return false;
        // TapCover enters; do not let the initial hold also trigger a vault.
        if(!entrySent_||(known&&!covered&&now-pulseStart_>=400)){
            entrySent_=entryPulse_=true;pulseStart_=now;
        }
        return entryPulse_;
    }
    bool Busy()const{return entryPulse_||(pressed_&&long_)||exitPulse_;}
    bool AdvanceHeld()const{return advance_;}
    bool AllowPeek(bool known,bool covered)const{return known&&covered&&!exitPending_;}
    void Reset(){*this={};}
private:
    bool pressed_=false,wasCrouched_=false,startedCovered_=false,long_=false;
    bool entrySent_=false,entryPulse_=false,exitPulse_=false,advance_=false,exitPending_=false;
    std::uint32_t start_=0,pulseStart_=0,exitStart_=0;
};
}
