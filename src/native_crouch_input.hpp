#pragma once
#include <cstdint>

// The native HoldCrouch input is a debounced rising-latch toggle, not a held
// posture setter. Convert our desired Ctrl stance only at the host boundary.
namespace NativeCrouchInput {
constexpr std::uint32_t MinimumPulseMs=60,MaximumPulseMs=350,ReleaseGapMs=60;
constexpr std::uint32_t MaximumFeedbackAgeMs=250,AcknowledgementGraceMs=350;
struct Feedback {
    bool known=false,crouched=false;
    std::uint32_t tick=0;
    bool Fresh(std::uint32_t now)const{return known&&tick&&std::int32_t(now-tick)>=0&&now-tick<MaximumFeedbackAgeMs;}
};
class Adapter {
public:
    // owned: a real B gesture or moving A hold owns desired, never an initial native
    // posture seed. allowed excludes menu/focus/calibration/cover/actions.
    bool Step(bool owned,bool allowed,bool desired,const Feedback& feedback,std::uint32_t now){
        if(!owned){Reset();return false;}
        if(!haveIntent_||latest_!=desired){haveIntent_=true;latest_=desired;pending_=true;++revision_;}
        if(!allowed){
            if(down_){released_=now;haveRelease_=true;}
            down_=awaiting_=pending_=false;
            // A consumed contextual gesture must not resume as an unsolicited
            // stand/crouch command once that action/cover ends.
            return false;
        }
        const bool fresh=feedback.Fresh(now);
        if(down_){
            const bool ack=fresh&&std::int32_t(feedback.tick-started_)>=0&&feedback.crouched==activeTarget_;
            if(!fresh||(ack&&now-started_>=MinimumPulseMs)||now-started_>=MaximumPulseMs){
                down_=false;released_=now;haveRelease_=true;awaiting_=!ack;
                if(ack)pending_=latest_!=feedback.crouched;
                return false;
            }
            return true;
        }
        if(awaiting_){
            const bool ack=fresh&&std::int32_t(feedback.tick-started_)>=0&&feedback.crouched==activeTarget_;
            if(ack){awaiting_=false;pending_=latest_!=feedback.crouched;}
            else if(now-released_>=AcknowledgementGraceMs){
                awaiting_=false;++unacknowledged_;
                if(revision_==attemptedRevision_)pending_=false;
            }else return false;
        }
        if(!pending_||!fresh||(haveRelease_&&now-released_<ReleaseGapMs))return false;
        if(feedback.crouched==latest_){pending_=false;return false;}
        // At most one attempt for an unchanged intent. Native action locks or
        // a paused/slower game clock may reject the bounded350ms pulse; never
        // keep toggling until something eventually appears to work.
        if(attemptedRevision_==revision_){pending_=false;return false;}
        attemptedRevision_=revision_;activeTarget_=latest_;started_=now;down_=true;++attempts_;
        return true;
    }
    // Keep diagnostics monotonic across release/context boundaries; reset must
    // never issue an inverse posture command or replay the consumed request.
    void Reset(){const auto attempts=attempts_,unacknowledged=unacknowledged_;*this={};
        attempts_=attempts;unacknowledged_=unacknowledged;}
    bool Pending()const{return pending_||down_||awaiting_;}
    bool Down()const{return down_;}
    std::uint32_t Attempts()const{return attempts_;}
    std::uint32_t Unacknowledged()const{return unacknowledged_;}
private:
    bool haveIntent_=false,latest_=false,pending_=false,down_=false,awaiting_=false;
    bool activeTarget_=false,haveRelease_=false;
    std::uint32_t revision_=0,attemptedRevision_=0,started_=0,released_=0,attempts_=0,unacknowledged_=0;
};
}
