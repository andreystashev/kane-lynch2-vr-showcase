#pragma once
#include "native_weapon_kl2_optic.hpp"
#include <cstring>

namespace NativeScopeKL2Render {
using NativeWeaponKL2Optic::Key;
enum class Capture {Continue,PublishMono,Hold};
inline Capture SelectCapture(bool renderedOptic,bool panelInterrupt,bool freshOpticProof){
    if(!renderedOptic||panelInterrupt)return Capture::Continue;
    return freshOpticProof?Capture::PublishMono:Capture::Hold;
}
// Several owned Kind1 packets can contribute to one source image. A later
// ordinary packet must not relabel an earlier magnified draw as HMD stereo,
// and a late successful optic cannot make the previous ordinary draws mono.
struct RenderHistory {
    bool optic=false,ordinary=false;
    void Observe(bool magnified){if(magnified)optic=true;else ordinary=true;}
    void Reset(){*this={};}
    Capture Select(bool panelInterrupt,bool freshOpticProof)const{
        return SelectCapture(optic,panelInterrupt,freshOpticProof&&!ordinary);
    }
};
inline bool Projection(const float* p){
    if(!p)return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(p[i]))return false;
    return p[0]>.01f&&p[0]<100&&p[5]>.01f&&p[5]<100&&p[10]>=.999f&&p[10]<1000&&p[14]<0&&
        std::fabs(p[11]-1)<.0001f&&std::fabs(p[15])<.0001f&&
        std::fabs(p[1])<.0001f&&std::fabs(p[2])<.0001f&&std::fabs(p[3])<.0001f&&
        std::fabs(p[4])<.0001f&&std::fabs(p[6])<.0001f&&std::fabs(p[7])<.0001f&&
        std::fabs(p[12])<.0001f&&std::fabs(p[13])<.0001f;
}
struct State {
    Key owner{};
    bool baselineValid=false;
    float baseline[16]{},magnification=0;
    std::uint32_t tick=0;
    // Retain the real unzoomed native P only while precision/intent are both
    // quiet. An interpolating native zoom must never become its own baseline.
    bool Observe(const Key& key,const float* nativeP,bool quiet,bool precisionActive,std::uint32_t now){
        if(!key.Valid()||(nativeP&&!Projection(nativeP))){*this={};return false;}
        if(!NativeWeaponKL2Optic::Same(owner,key)||now-tick>1000){*this={};owner=key;}
        // A missing exact packet cannot authorize this draw. Retain only an
        // existing same-owner hip baseline for a bounded transient gap; do
        // not refresh its lease or substitute it for the absent native P.
        if(!nativeP){magnification=0;return false;}
        tick=now;magnification=0;
        if(quiet){std::memcpy(baseline,nativeP,sizeof(baseline));baselineValid=true;return false;}
        if(!baselineValid||!precisionActive)return false;
        const float x=nativeP[0]/baseline[0],y=nativeP[5]/baseline[5];
        if(!std::isfinite(x)||!std::isfinite(y)||x<1.25f||y<1.25f||x>16||y>16||
            std::fabs(x-y)>.03f*std::max(x,y))return false;
        magnification=.5f*(x+y);return true;
    }
};
}
