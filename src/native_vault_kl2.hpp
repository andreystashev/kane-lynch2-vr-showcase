#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include "native_camera_math.hpp"
namespace NativeVaultKL2 {
constexpr std::uint32_t CanVault=0x3A8480,GetBody=0x3A26D0,TryVault=0x2FD880;
constexpr std::uint32_t Contact=0xF840,Scan=0x449700;
constexpr std::uint32_t GetGraph=0x33C180;
constexpr std::uint32_t GetRoot=0x457110;
inline bool ScopedOrigin(std::uintptr_t root,std::uintptr_t requested,std::uintptr_t caller){
    return root&&root==requested&&(caller==0x449759||caller==0x3A855E||caller==0x2197AA);
}
inline bool ScopedGraph(std::uintptr_t actor,std::uintptr_t requested,std::uintptr_t graph,std::uintptr_t caller){
    return actor&&actor==requested&&graph&&(caller==0x3A84DE||caller==0x3A84EF);
}
// The scanner is queried directly; no cover-entry flags or actor context are
// written. Only these two nested CanVault callers may see the local candidate.
inline bool ScopedContact(std::uintptr_t actor,std::uintptr_t requested,std::uintptr_t body,std::uintptr_t caller){
    return actor&&actor==requested&&body&&caller==0x3A8497;
}
inline bool ScopedBody(std::uintptr_t actor,std::uintptr_t requested,std::uintptr_t body,std::uintptr_t caller){
    return actor&&actor==requested&&body&&caller==0x3A84AD;
}
// Original vault input caller RVA4FC49..4FC77 uses these three contracts.
// CanVault still requires a cover contact: scoped scanner candidates below
// replace that prerequisite while preserving native clearance tests/action.
template<class Reader>bool Profile(std::uintptr_t image,Reader read){
    constexpr unsigned char can[]={0x81,0xEC,0xCC,0,0,0,0x57,0x8B,0xF9,0x80,0xBF,0x54,0x29,0,0,0,0x75,9,0xE8};
    constexpr unsigned char body[]={0x56,0x8B,0xF1,0x8B,0x0D};
    constexpr unsigned char attempt[]={0x83,0xEC,0x30,0x56,0x8B,0xF1,0xE8,0x55,0xC3,0xD4,0xFF,0x8B,6,0x8B,0x90,0x88,3,0,0,0x8B,0xCE,0xFF,0xD2,0x83,0xF8,0x2B};
    constexpr unsigned char caller[]={0x8B,0x85,0x18,8,0,0,0xC1,0xE8,0x0A,0x24,1,0x88,0x44,0x24,0x24,0x8B,0x4C,0x24,0x24,0x51,0x8B,0xCD,0xE8,0x6C,0x2A,0x35,0,0x50,0x8B,0xCD,0xE8,0x14,0xDC,0x2A,0};
    constexpr unsigned char predicate[]={0x8B,0xCE,0xE8,0xC4,0xAB,0x0A,0,0x84,0xC0};
    constexpr unsigned char epilogue[]={0x32,0xC0,0x5E,0x83,0xC4,0x30,0xC2,8,0};
    constexpr unsigned char contact[]={0x56,0x8B,0xF1,0x80,0xBE,0x54,0x29,0,0,0};
    constexpr unsigned char scan[]={0x81,0xEC,0x94,2,0,0,0xD9,5};
    constexpr unsigned char scanCall[]={0x8B,0x96,0x64,0x2D,0,0,0x8B,0x44,0x24,0x1C,0x8B,0x8E,0x10,0x28,0,0,0x52,0x50,0xE8};
    constexpr unsigned char graph[]={0x56,0x8B,0xF1,0x8B,0x0D};
    constexpr unsigned char root[]={0xD9,0xE8,0x53,0x56,0x8B,0x74,0x24,0x0C};
    unsigned char bytes[sizeof(caller)]{};std::uint32_t global=0;std::int32_t relative=0;
    const auto match=[&](std::uintptr_t at,const auto& expected){return read(image+at,bytes,sizeof(expected))&&!std::memcmp(bytes,expected,sizeof(expected));};
    return match(CanVault,can)&&match(GetBody,body)&&
        NativeWeaponKL2Ownership::Read(image+GetBody+5,global,read)&&global==image+NativeWeaponKL2Ownership::kLocalGameDataRva&&
        match(TryVault,attempt)&&match(0x4FC49,caller)&&match(0x2FD8B5,predicate)&&match(0x2FD93C,epilogue)&&
        match(Contact,contact)&&match(Scan,scan)&&match(GetGraph,graph)&&match(GetRoot,root)&&match(0x18FA1D,scanCall)&&
        NativeWeaponKL2Ownership::Read(image+CanVault+19,relative,read)&&image+CanVault+23+relative==image+Contact;
}
inline bool Facing(const NativeCameraMath::CameraPose& eye,NativeCameraMath::Vec3 point,float units){
    using namespace NativeCameraMath;
    Vec3 forward{eye.basis.forward.x,0,eye.basis.forward.z},delta=Subtract(point,eye.position);delta.y=0;
    const float f=Dot(forward,forward),d=Dot(delta,delta);
    return ValidatePose(eye)&&Finite(point)&&units>=1&&units<=1000&&f>.04f&&d<units*units*1.4f*1.4f&&
        d>1e-6f&&Dot(forward,delta)>.25f*std::sqrt(f*d);
}
// Invalid/stale input and scene/recenter changes require a fresh release.
// Each held request is consumed once, including rejected obstacle queries.
class Edge {
public:
    bool Step(bool valid,bool pressed,std::uint32_t scene,std::uint32_t origin,std::uint32_t now){
        if(!valid||scene!=scene_||origin!=origin_){scene_=scene;origin_=origin;armed_=false;return false;}
        if(!pressed){armed_=true;return false;}
        if(!armed_)return false;armed_=false;
        if(attempted_&&now-last_<600)return false;
        attempted_=true;last_=now;return true;
    }
private:
    bool armed_=false,attempted_=false;
    std::uint32_t scene_=0,origin_=0,last_=0;
};
}
