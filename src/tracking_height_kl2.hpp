#pragma once
#include <cmath>
#include <algorithm>
namespace TrackingHeightKL2 {
// A seated calibration must not add the entire sit-to-stand distance to the
// game's standing eye height. Raise only the upper reference; negative head
// movement still represents a physical crouch. Tracking coordinates are metres.
inline bool RaiseReference(float head,float& reference,bool enabled){
    if(!enabled||!std::isfinite(head)||!std::isfinite(reference))return false;
    const float next=std::max(reference,head-.06f);
    if(next<=reference)return false;reference=next;return true;
}
inline bool Usable(bool mounted,bool present,bool visible,bool lost,bool quitting){
    return mounted&&present&&visible&&!lost&&!quitting;
}
}
