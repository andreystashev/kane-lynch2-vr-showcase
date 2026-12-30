#pragma once
#include <cstdint>

namespace MissionTransitionKL2 {
// The worker observes the loader. Only the presenting thread may retire
// stereo resources, including a transition completed between Presents.
struct RenderState {
    std::uint32_t retired=0;
    bool Enter(std::uint32_t epoch){
        if(epoch==retired)return false;
        retired=epoch;
        return true;
    }
};
struct StallLog {
    std::uint32_t epoch=0,armed=0,logged=0;
    unsigned count=0;
    bool Due(std::uint32_t id,bool loading,std::uint32_t now,std::uint32_t lastFrame,std::uint32_t gap){
        if(id!=epoch){epoch=id;armed=now;logged=count=0;}
        if(!id||!lastFrame||count>=3)return false;
        if(loading)armed=now;
        if(now-armed>45000||(count&&now-logged<6000))return false;
        if(now-lastFrame<1800&&gap<1800)return false;
        ++count;logged=now;return true;
    }
};
}
