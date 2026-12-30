#pragma once
#include "reload_cylinder_motion_kl2.hpp"
#include "reload_magwell_profiles_kl2.hpp"
namespace ReloadCylinderCacheKL2 {
using namespace NativeCameraMath;
struct Entry {
    ReloadMagwellProfilesKL2::Signature frame{},cylinder{};float units=0;
    std::uint32_t cylinderBone=UINT32_MAX,ids[16]{};CameraPose closed[16]{},open[16]{};
};
inline bool Matches(const Entry& e,const ReloadMagwellProfilesKL2::Signature& frame,const ReloadMagwellProfilesKL2::Signature& cylinder,float units){
    return e.units==units&&ReloadMagwellProfilesKL2::Same(e.frame,frame)&&ReloadMagwellProfilesKL2::Same(e.cylinder,cylinder);
}
inline bool Restore(const Entry& e,ReloadCylinderMotionKL2::State& out){
    if(!std::isfinite(e.units)||e.units<1||e.units>1000||e.cylinderBone>=128)return false;
    ReloadCylinderMotionKL2::State next;bool cylinder=false;
    for(unsigned i=0;i<16;++i){if(e.ids[i]==UINT32_MAX)continue;if(e.ids[i]>=128)return false;
        for(unsigned j=0;j<i;++j)if(e.ids[j]==e.ids[i])return false;
        if(!ValidatePose(e.closed[i],.05f)||!ValidatePose(e.open[i],.05f))return false;
        const auto closed=Scale(e.closed[i].position,1.f/e.units),open=Scale(e.open[i].position,1.f/e.units);
        const auto travel=Subtract(open,closed);
        if(Dot(closed,closed)>.6f*.6f||Dot(open,open)>.6f*.6f||Dot(travel,travel)>.12f*.12f)return false;
        auto& b=next.bones[i];b.id=e.ids[i];b.closed=e.closed[i];b.open=e.open[i];b.haveClosed=b.haveOpen=true;
        cylinder|=b.id==e.cylinderBone;
    }
    if(!cylinder)return false;next.cylinder=e.cylinderBone;next.samples=3;next.ready=true;out=next;return true;
}
inline bool Capture(const ReloadCylinderMotionKL2::State& state,const ReloadMagwellProfilesKL2::Signature& frame,
    const ReloadMagwellProfilesKL2::Signature& cylinder,float units,Entry& output){
    if(!state.ready)return false;Entry e;e.frame=frame;e.cylinder=cylinder;e.units=units;e.cylinderBone=state.cylinder;
    for(unsigned i=0;i<16;++i){const auto& b=state.bones[i];e.ids[i]=UINT32_MAX;
        if(b.id>=128||!b.haveClosed||!b.haveOpen)continue;e.ids[i]=b.id;e.closed[i]=b.closed;e.open[i]=b.open;}
    ReloadCylinderMotionKL2::State check;if(!Restore(e,check))return false;output=e;return true;
}
inline std::uint32_t Checksum(const void* bytes,std::size_t count){const auto* p=static_cast<const unsigned char*>(bytes);std::uint32_t h=2166136261u;for(std::size_t i=0;i<count;++i){h^=p[i];h*=16777619u;}return h;}
}
