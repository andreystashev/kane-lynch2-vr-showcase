#pragma once
#include <cstdint>

// GPU-frame pair sequencing, independent of the headset runtime. A source
// pose is sampled for Eye()==0 and held unchanged until Eye()==1 completes.
namespace StereoPair {
class Sequence {
    unsigned eye_=0;
    std::uint64_t pair_=1;
public:
    unsigned Eye() const { return eye_; }
    std::uint64_t FrameId() const { return pair_*2+eye_; }
    void CompleteEye() {
        if(eye_==1){++pair_;eye_=0;}else eye_=1;
    }
    // Recenter, lost tracking, or a timeout cancels the partial pair. Never
    // reuse its left image with a right image from a different source pose.
    void Restart() { ++pair_;eye_=0; }
};
} // namespace StereoPair
