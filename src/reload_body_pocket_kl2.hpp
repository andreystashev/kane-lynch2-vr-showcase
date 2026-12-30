#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
#include <cstdint>

// Inventory reach volumes, never attachment/bone frames. With only an HMD and
// two controllers a neck turn cannot be distinguished from a torso turn. Use
// a generous belt band instead of inventing a moving left-hip heading. Its
// centre is the same fresh physical optical centre used by ControllerTarget;
// native actor rotation and virtual turn cannot rotate a circular target away
// from the hand. No inventory volume changes the accepted magazine hand pose.
namespace ReloadBodyPocketKL2 {
using namespace NativeCameraMath;
struct Input {
    std::uintptr_t player=0;std::uint32_t scene=0,reference=UINT32_MAX,tick=0,sample=0;std::uint64_t pairId=0;
    float units=100;CameraPose head{};
    // Only a plausible foot-plane Y can limit a crouched belt's height. Native
    // root X/Z, authored model axes, shoulders and actor yaw never locate it.
    Vec3 rootAnchor{};bool rootAnchorValid=false;
};
struct Volume {
    CameraPose pose{};Vec3 shoulder{};float units=100;bool floorBounded=false;float floor=0;
};
inline bool Band(const Volume& volume,Vec3 centre,Vec3 point,float radius,float radialHalf,float heightHalf,float extraMetres){
    if(!ValidatePose(volume.pose,.05f)||!Finite(centre)||!Finite(point)||!std::isfinite(volume.units)||volume.units<1||volume.units>1000||
       !std::isfinite(extraMetres)||extraMetres<0||extraMetres>.08f)return false;
    const auto d=Scale(Subtract(point,centre),1.f/volume.units);
    const float radial=(std::sqrt(d.x*d.x+d.z*d.z)-radius)/(radialHalf+extraMetres);
    const float vertical=d.y/(heightHalf+extraMetres);
    return radial*radial+vertical*vertical<=1.f;
}
inline bool Contains(const Volume& volume,Vec3 point,float extraMetres=0){
    // 10..48 cm from the body's estimated centre, with a 24 cm vertical half
    // extent. Left hip remains reachable after physical as well as stick turns.
    return Band(volume,volume.pose.position,point,.29f,.19f,.24f,extraMetres);
}
inline bool ShoulderContains(const Volume& volume,Vec3 point){
    // Wide reach around either ear/shoulder, including a hand lifted above
    // eye level. Circular axes remain independent of head and stick yaw.
    return Band(volume,volume.shoulder,point,.35f,.25f,.32f,0);
}
inline bool BeltReach(Vec3 delta,bool emptyWell){
    if(!Finite(delta))return false;
    // The side of the torso stays reachable with the elbow folded while
    // seated or down. Keep the centreline and forward floor reach clear.
    if(emptyWell){
        const float x=std::fabs(delta.x);
        const bool folded=delta.y>-.43f;
        return x>=(folded?.14f:.09f)&&x<=(folded?.41f:.46f)&&
            delta.y>=-.94f&&delta.y<=-.26f&&delta.z>=(folded?-.155f:-.255f)&&
            delta.z<=(folded?.05f:.215f);
    }
    const float x=(std::fabs(delta.x)-.265f)/.105f;
    const float z=(delta.z+.025f)/.12f;
    const float y=(delta.y+.675f)/.115f;
    return x*x+z*z+y*y<=1.f;
}
// Both hands share a tracking-space belt. Follow an upright side step
// even with the controllers down. A lean should not drag it to the floor.
struct Belt {
    Vec3 origin{},right{1,0,0};
    bool valid=false;
    void Update(Vec3 head,Vec3 axis,bool reset,const Vec3* reaching=nullptr){
        axis.y=0;
        const float norm=Dot(axis,axis);
        const auto movement=Subtract(head,origin);
        const bool moved=movement.x*movement.x+movement.z*movement.z>.40f*.40f;
        const bool relocate=reset||!valid||moved;
        // Looking around while the free wrist is already at the belt must
        // not rotate the pocket away. A real step still translates it.
        const bool planted=!relocate&&reaching&&BeltReach(Local(*reaching),true);
        if(planted&&movement.y<.12f&&movement.x*movement.x+movement.z*movement.z<.09f*.09f)return;
        if(relocate||movement.y>-.12f){
            // Compare the entire lean with the standing height, not just the
            // last frame (small per-frame changes would follow every bend).
            origin={head.x,relocate?head.y:std::max(head.y,origin.y),head.z};
            if(!planted&&norm>.25f)right=Scale(axis,1.f/std::sqrt(norm));
            valid=true;
        }
    }
    Vec3 Reach(Vec3 wrist,Vec3 head,Vec3 axis)const{
        // After a crouch or shoulder draw the last upright basis can be
        // stale. Only accept the current reference inside a real side pocket.
        const auto old=Local(wrist);
        // Once the headset descends substantially, an upright hip may
        // coincide with the chest. Do not reach into that stale volume.
        const bool lowered=origin.y-head.y>.24f;
        if(!lowered&&BeltReach(old,false))return old;
        Belt current;
        current.Update(head,axis,true);
        const auto live=current.Local(wrist);
        if(lowered||BeltReach(live,false)||(!BeltReach(old,true)&&BeltReach(live,true)))return live;
        return old;
    }
    Vec3 Local(Vec3 wrist)const{
        const auto delta=Subtract(wrist,origin);
        return {Dot(delta,right),delta.y,Dot(delta,Cross(right,{0,1,0}))};
    }
};
inline bool WantsSpare(Vec3 delta,bool emptyWell,bool /*pressed*/,bool /*aimed*/,bool /*nearObject*/=false){
    // Physical inventory shares Grip with floor loot. X/A declares the
    // reload intent. Before ejection the belt never consumes a squeeze.
    return emptyWell&&BeltReach(delta,true);
}
struct ReachWindow {
    std::uint32_t start=0;
    bool active=false;
    bool Try(Vec3 delta,bool pressed,bool available,bool aimed,std::uint32_t now){
        if(!available){active=false;return false;}
        if(pressed){
            start=now;
            active=!aimed&&Finite(delta)&&delta.y<-.23f&&delta.y>-.95f&&
                std::fabs(delta.x)>.075f&&std::fabs(delta.x)<.50f&&std::fabs(delta.z)<.31f;
            return true;
        }
        if(aimed||now-start>280)active=false;
        return active;
    }
};
inline bool CanSupply(const Volume& volume,Vec3 point,bool emptyWell){
    if(!std::isfinite(volume.units)||volume.units<1||volume.units>1000)return false;
    auto delta=Scale(Subtract(point,volume.shoulder),1.f/volume.units);
    delta.y-=.14f;
    // Non-VR-inventory callers retain the original radial reach.
    const float r=(std::hypot(delta.x,delta.z)-.245f)/(emptyWell?.195f:.105f);
    const float y=(-delta.y-.675f)/(emptyWell?.185f:.105f);
    return r*r+y*y<=1.f&&(!volume.floorBounded||point.y>=volume.floor+.24f*volume.units);
}
struct State {
    bool valid=false;std::uintptr_t player=0;std::uint32_t scene=0,reference=UINT32_MAX,lastTick=0;
    std::uint64_t pairId=0;float units=100;Volume volume{};
    void Reset(){*this={};}
    bool Step(const Input& in,Volume& output){
        if(!in.player||!in.scene||in.reference==UINT32_MAX||!in.pairId||!in.sample||in.tick-in.sample>150||
           !ValidatePose(in.head,.05f)||!std::isfinite(in.units)||in.units<1||in.units>1000)return false;
        const bool reset=!valid||player!=in.player||scene!=in.scene||reference!=in.reference||
            std::fabs(units-in.units)>in.units*.01f||in.tick-lastTick>300||in.pairId<pairId;
        if(!reset&&in.pairId==pairId){output=volume;return true;}
        Volume next;next.units=in.units;next.pose.position=in.head.position;next.shoulder=in.head.position;
        next.pose.position.y-=.72f*in.units;next.shoulder.y-=.14f*in.units;
        const float height=(in.head.position.y-in.rootAnchor.y)/in.units;
        next.floorBounded=in.rootAnchorValid&&Finite(in.rootAnchor)&&height>=.5f&&height<=2.4f;
        if(next.floorBounded)next.floor=in.rootAnchor.y;
        if(next.floorBounded)next.pose.position.y=std::clamp(next.pose.position.y,in.rootAnchor.y+.35f*in.units,in.rootAnchor.y+1.04f*in.units);
        valid=true;player=in.player;scene=in.scene;reference=in.reference;pairId=in.pairId;lastTick=in.tick;units=in.units;volume=next;
        output=volume;return true;
    }
};
}
