#pragma once
#include <cstdint>

namespace FramePresentation {
enum class Kind {Scene,Panel,Hold};
struct Policy {
    bool hadScene=false,missing=false;
    std::uint32_t missingSince=0;
    void Reset(){*this={};}
    Kind Select(bool stereo,bool forcePanel,bool loading,bool validScene,bool tracked,
                std::uint32_t now,bool nativeMovie=false,bool nativeMenu=false) {
        // A native full-screen movie owns the complete captured surface, even
        // if a 3D camera was visited behind it. Publish every decoded source
        // frame to both eyes; it must neither wait for nor advance an eye pair.
        // A proved pause/options window owns the full screen even while its
        // background continues rendering a tracked gameplay camera.
        if(!stereo||forcePanel||loading||nativeMovie||nativeMenu){Reset();return Kind::Panel;}
        if(validScene){hadScene=true;missing=false;return Kind::Scene;}
        if(!hadScene)return Kind::Panel;
        if(!missing){missing=true;missingSince=now;}
        // A movie/UI pass without a tracked camera should not wait half a
        // second for a missing second eye. Retain a longer grace period for
        // a partially steered frame, never pair it with another source pose.
        return now-missingSince<(tracked?500u:100u)?Kind::Hold:Kind::Panel;
    }
};
}
