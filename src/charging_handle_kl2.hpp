#pragma once
#include "smg_bolt_kl2.hpp"
#include <atomic>

// Rigid weapons with no slide bone. Reuse a span of their own index
// buffer and replace only POSITION0 for the extra draw.
namespace ChargingHandleKL2 {
using SmgBoltKL2::Point;
constexpr std::uint64_t Identity(std::uintptr_t item,std::uint32_t ref){
    return item&&ref?(std::uint64_t(ref)<<32)|std::uint32_t(item):0;
}
// Only the visual part returns under spring tension. The existing reload
// state machine owns detents, chambering and round ejection.
struct ReturnStroke {
    std::uint64_t owner=0;
    std::uint32_t start=0;
    float initial=0;
    float Sample(std::uint64_t key,std::uint32_t now,bool released,float before){
        if(!key){owner=0;return 0;}
        if(released){owner=key;start=now;initial=std::clamp(before,0.f,.075f);}
        const auto elapsed=now-start;
        if(owner!=key||elapsed>=65){owner=0;return 0;}
        const auto t=1.f-float(elapsed)/65.f;
        return initial*t*t;
    }
};
// Coordinates measured in the original PRM. X follows the barrel. The
// other two axes account for the rake and roll of the authored model.
constexpr Point Model(float x,float y,float z){
    return {.98534828f*x+.17054266f*y-.00198434f*z,
            -.17044672f*x+.98507369f*y+.02403575f*z,
            -.00605384f*x+.02334536f*y-.99970913f*z};
}

struct Part;
struct Draw {Part* part;std::uint64_t key;float cm;bool eye;};
inline thread_local Draw pending{};
struct Mesh {
    const unsigned frameVertices,frameTriangles,firstVertex,vertices,firstTriangle,triangles;
    void (*const shape)(Point*,float);
    bool Matches(unsigned n,unsigned t)const{return n==frameVertices&&t==frameTriangles;}
};
struct Part : Mesh {
    const unsigned category;
    const Point centre,port,halfMetres;
    const float gripSpan;
    const Mesh* detailed=nullptr;
    const Mesh* Select(unsigned n,unsigned t)const{
        if(detailed&&detailed->Matches(n,t))return detailed;
        return Matches(n,t)?static_cast<const Mesh*>(this):nullptr;
    }
    std::atomic<std::uint32_t> detailedDraws{0},unmatched{0},lastVertices{0},lastTriangles{0};
    // A successful eye draw authorises the gesture for this particular
    // item generation only. A shadow draw cannot enable a hidden part.
    std::atomic<std::uint64_t> visible{0};
    std::atomic<std::uint32_t> draws{0},failures{0};
    void Arm(std::uint64_t key,float travel,bool eye){
        if(!key||!std::isfinite(travel))return;
        pending={this,key,std::clamp(travel*100.f,0.f,7.5f),eye};
        SmgBoltKL2::next.triangles=frameTriangles;
        SmgBoltKL2::next.vertices=frameVertices;
    }
    void Acknowledge(std::uint64_t key,bool ok){
        if(!ok){++failures;return;}
        ++draws;
        visible.store(key,std::memory_order_release);
    }
};
}
