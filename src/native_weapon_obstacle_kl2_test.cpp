#include "native_weapon_obstacle_kl2_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
namespace O=NativeWeaponObstacleKL2Math;
using namespace NativeCameraMath;
unsigned checks=0;
void Check(bool okay,const char* why){++checks;if(!okay){std::printf("FAIL: %s\n",why);std::exit(1);}}
struct Box {
    Vec3 lo,hi;
    bool operator()(Vec3 from,Vec3 to,float& fraction)const{
        const auto delta=Subtract(to,from);float enter=0,leave=1;const float a[]={from.x,from.y,from.z},d[]={delta.x,delta.y,delta.z};
        const float low[]={lo.x,lo.y,lo.z},high[]={hi.x,hi.y,hi.z};
        for(unsigned i=0;i<3;++i){if(std::fabs(d[i])<.00001f){if(a[i]<low[i]||a[i]>high[i]){fraction=1;return true;}continue;}
            float t0=(low[i]-a[i])/d[i],t1=(high[i]-a[i])/d[i];if(t0>t1)std::swap(t0,t1);enter=(std::max)(enter,t0);leave=(std::min)(leave,t1);
            if(enter>leave){fraction=1;return true;}}
        fraction=(std::min)(.999999f,std::clamp(enter,0.f,1.f));return true;
    }
};
O::Request Request(float units){O::Request r;r.key={1,2,3,4,5,6,7,8,9,1};r.units=units;r.tick=1000;r.pair=1;
    const Basis b{{0,0,1},{0,1,0},{1,0,0}};r.wrist={b,{0,units,0}};r.grip={b,{}};r.marker={b,{0,0,.3f*units}};r.actorRoot={b,{}};return r;}
int main(){
    for(float units:{1.f,100.f,300.f}){
        auto r=Request(units);O::State state;CameraPose safe;bool blocked=false;
        const Box wall{{-1000*units,-1000*units,.6f*units},{1000*units,1000*units,.7f*units}};
        Check(O::Solve(state,r,wall,safe,blocked)&&!blocked,"clear firearm keeps the exact authored grip");
        for(unsigned i=1;i<=11;++i){r.wrist.position.z=float(i)*.05f*units;r.tick+=30;++r.pair;
            Check(O::Solve(state,r,wall,safe,blocked)&&ValidatePose(safe,.05f),"approaching a wall produces a proper short-stock pose");
            const auto muzzle=NativeWeaponKL2Math::ToWorld(NativeWeaponKL2Math::ToWorld(safe,r.grip),r.marker);
            if(i==6)Check(blocked&&safe.basis.forward.y==0&&safe.position.z<r.wrist.position.z&&
                O::Distance(safe.position,r.wrist.position)<=.04f*units,"shallow wall contact pulls straight back and keeps sights level");
            Check(muzzle.position.z<=.6001f*units,"raising the muzzle clears the surface during a normal approach");
            Check(O::Distance(safe.position,r.wrist.position)<=.0601f*units,"contact cannot pull the weapon hand away from its current controller");}
        Check(blocked&&safe.basis.forward.y>0,"a frontal obstacle raises the gun instead of pinning the wrist in world space");
        r.wrist.position.z=0;r.tick+=30;
        Check(O::Solve(state,r,wall,safe,blocked)&&!blocked&&O::Distance(safe.position,r.wrist.position)<.0001f*units,"withdrawing immediately recovers the physical target");
        r.wrist.position.z=.45f*units;r.tick+=30;Check(O::Solve(state,r,wall,safe,blocked)&&blocked,"contact is reacquired before the door test");
        const Box door{{-.2f*units,-1000*units,.6f*units},{.2f*units,1000*units,.7f*units}};
        r.wrist.position.x=.5f*units;r.tick+=30;
        Check(O::Solve(state,r,door,safe,blocked)&&!blocked&&O::Distance(safe.position,r.wrist.position)<.0001f*units,"moving beyond an open door edge releases the weapon without sweeping from an old wrist");
        r.wrist.position.x=-.5f*units;r.tick+=30;
        Check(O::Solve(state,r,door,safe,blocked)&&!blocked&&safe.position.x==r.wrist.position.x,"passing the other way across the doorway cannot retain a distant world-space contact");
        const auto before=state;const auto prior=safe;
        Check(!O::Solve(state,r,[](Vec3,Vec3,float&){return false;},safe,blocked)&&!std::memcmp(&state,&before,sizeof(state))&&!std::memcmp(&safe,&prior,sizeof(safe)),"unknown geometry cannot corrupt the prior result");
        r.key.item=20;r.wrist.position={0,units,0};r.tick+=30;
        Check(O::Solve(state,r,wall,safe,blocked)&&!blocked,"weapon switching cannot inherit another item's contact");
        r.marker.position.z=.8f*units;r.key.item=21;r.wrist.position.z=.1f*units;r.tick+=30;
        Check(O::Solve(state,r,wall,safe,blocked)&&blocked&&safe.basis.forward.y>0&&O::Distance(safe.position,r.wrist.position)<=.0601f*units,"long barrels enter a bounded high-ready pose instead of dragging the hand backwards");
        r=Request(units);state={};Check(O::Solve(state,r,wall,safe,blocked),"crossing test begins outside the wall");
        r.wrist.position.z=.55f*units;r.tick+=30;Check(O::Solve(state,r,wall,safe,blocked),"crossing witness sees approach");
        r.wrist.position.z=.8f*units;r.tick+=30;Check(O::Solve(state,r,wall,safe,blocked)&&blocked&&state.occluded&&safe.basis.forward.y>0,"whole firearm beyond the wall stays folded and occluded even when barrel rays are clear");
        Check(O::Distance(safe.position,r.wrist.position)<=.0601f*units,"deep penetration never stretches the hand away from controller");
        r.wrist.position.z=.4f*units;r.tick+=30;Check(O::Solve(state,r,wall,safe,blocked)&&!state.occluded,"withdrawal through the same observed surface clears occlusion before leaving short-stock range");
        r.wrist.position.z=.8f*units;r.tick+=30;Check(O::Solve(state,r,wall,safe,blocked)&&state.occluded,"crossing the surface again reacquires deep obstruction");
        r.wrist.position.x=.5f*units;r.tick+=30;Check(O::Solve(state,r,door,safe,blocked)&&!state.occluded,"passing the door edge revalidates and releases the deep contact");
        r.wrist.position={0,units,0};r.tick+=30;Check(O::Solve(state,r,wall,safe,blocked)&&!state.occluded&&!blocked,"withdrawal restores the authored gun pose");
        r=Request(units);r.wrist.position.z=.45f*units;r.wrist.position.y=.7f*units;state={};
        const Box cover{{-10*units,-10*units,.6f*units},{10*units,.85f*units,.7f*units}};
        Check(O::Solve(state,r,cover,safe,blocked)&&blocked,"low cover obstructs a crouched barrel before the hand rises");
        r.wrist.position.y=units;r.tick+=30;
        Check(O::Solve(state,r,cover,safe,blocked)&&!blocked&&O::Distance(safe.position,r.wrist.position)<.0001f*units,"raising the gun above cover immediately frees the actual authored pose without a retained side deflection");
        const Quat roll{0,0,.70710678f,.70710678f};r.wrist.basis={Rotate(roll,{0,0,1}),Rotate(roll,{0,1,0}),Rotate(roll,{1,0,0})};
        Check(O::HighReady(r,35,0,safe)&&safe.basis.forward.y>.5f&&std::fabs(safe.basis.forward.x)<.0001f,"rolled current controller lifts the muzzle along world up, never using an old sideways local axis");
        r=Request(units);r.wrist.position.z=.45f*units;r.tick+=30;
        for(float sign:{-1.f,1.f}){
            auto tilted=Request(units);
            tilted.actorRoot.basis={{0,0,1},{-sign*.8f,.6f,0},{.6f,sign*.8f,0}};
            tilted.marker.position=Scale(Vec3{.52f,.04f,sign*.06f},units);
            if(sign<0){tilted.marker.basis.right={-1,0,0};tilted.marker.basis.forward={0,0,-1};}
            Check(O::Valid(tilted)&&O::HighReady(tilted,45,0,safe),"offset marker and leaning actor have a valid lift");
            CameraPose attachment;Vec3 muzzle,target;bool barrel=false;
            Check(NativeWeaponKL2Math::Shot(safe,safe,safe,tilted.marker,units,attachment,muzzle,target,true,&barrel)&&barrel&&
                  std::fabs(target.z-muzzle.z)<.0001f*units&&target.y-muzzle.y>70*units&&target.x-muzzle.x>70*units,
                  "contact raises the exact signed Fire ray without sideways yaw");
        }
        const Box grazingEdge{{.003f*units,-10*units,.6f*units},{.009f*units,10*units,.7f*units}};
        Check(O::Solve(state,r,grazingEdge,safe,blocked)&&!blocked,"one padded side grazing a door cannot divert a clear barrel centre");
        r.wrist.position.x=std::numeric_limits<float>::quiet_NaN();
        Check(!O::Solve(state,r,wall,safe,blocked),"invalid controller data cannot enter the solver");
    }
    std::printf("KL2 authored firearm obstacle solver: %u checks PASS.\n",checks);
}
