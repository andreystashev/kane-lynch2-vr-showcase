#pragma once

#include "native_camera_math.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NativeCameraKL2Math {
using namespace NativeCameraMath;

struct PairIdentity {
    bool valid=false;
    std::uintptr_t source=0,player=0;
    std::uint64_t id=0;
    bool anchored=false;
};
enum class PairDecision { Fresh,Reuse,Reject };
// Failed LEFT captures keep the same ID but must refresh the native origin.
// Once LEFT is published, RIGHT can use only that exact source/player/mode.
inline PairDecision ChoosePair(const PairIdentity& previous,unsigned eye,
                               std::uint64_t id,std::uintptr_t source,
                               std::uintptr_t player,bool anchored) {
    if(eye>1||!source)return PairDecision::Reject;
    if(eye==0)return PairDecision::Fresh;
    return previous.valid&&previous.id==id&&previous.source==source&&
           previous.player==player&&previous.anchored==anchored?PairDecision::Reuse:PairDecision::Reject;
}

// The render queue can draw both eyes of one simulation update. Only
// reuse its validated centre for the identical tracking sample and root.
// Player, source camera and pair identity are checked by ChoosePair first.
struct CentreStamp {
    std::uint64_t generation=0;
    std::uint32_t tick=0;
    long recenter=0;
    double sensor=0;
    float units=0;
    bool Same(const CentreStamp& other,Vec3 root,Vec3 now)const{
        return generation&&generation==other.generation&&tick==other.tick&&
            recenter==other.recenter&&sensor==other.sensor&&units==other.units&&
            Finite(root)&&root.x==now.x&&root.y==now.y&&root.z==now.z;
    }
};

// Alternating eyes are rendered in different simulation frames. Preserve
// the pair's heading and horizontal anatomical offset, but follow native
// locomotion immediately. Freezing the whole first-eye centre leaves the
// second eye/hands behind the moving actor. Native posture height stays live;
// an animated neck turn must not move the pair's common horizontal pivot.
inline bool FollowPairCentre(const CameraPose& captured,Vec3 capturedRoot,
                             Vec3 currentRoot,const Vec3* currentHead,
                             float units,CameraPose& output) {
    if(!ValidatePose(captured)||!Finite(capturedRoot)||!Finite(currentRoot)||
       !std::isfinite(units)||units<1.f||units>1000.f||
       (currentHead&&!Finite(*currentHead)))return false;
    const auto delta=Subtract(currentRoot,capturedRoot);
    if(Dot(delta,delta)>.5f*.5f*units*units)return false;
    if(currentHead) {
        const auto local=Subtract(*currentHead,currentRoot);
        if(local.y<.5f*units||local.y>2.5f*units||
           local.x*local.x+local.z*local.z>1.5f*1.5f*units*units)return false;
    }
    CameraPose next=captured;
    next.position=Add(captured.position,delta);
    if(currentHead)next.position.y=currentHead->y;
    if(!ValidatePose(next))return false;
    output=next;return true;
}

// Layout proved by the KL2 CameraSpace constructor at RVA 0x47E340.
// All pointer-sized fields in this engine structure are x86 DWORDs.
struct Space {
    Basis basis;
    Vec3 position;
    float planes[12][4]{};
    float fog[4]{};
    std::uint32_t colour=0;
    float nearUnits=0,farUnits=0;
    float horizontalFov=0,alternateFov=0,perspective=0,scaleX=0,aspect=0;
    float clipRectangle[4]{};
    float projectionScale=0;
    Vec3 positionCache;
    std::uint32_t planeCount=0,resource=0;
    std::uint8_t orthographic=0,flag149=0,flag14A=0,flag14B=0;
    std::uint32_t sourceCamera=0;
};
static_assert(offsetof(Space,position)==0x24,"KL2 CameraSpace position ABI");
static_assert(offsetof(Space,planes)==0x30,"KL2 CameraSpace planes ABI");
static_assert(offsetof(Space,nearUnits)==0x104,"KL2 CameraSpace depth ABI");
static_assert(offsetof(Space,horizontalFov)==0x10C,"KL2 CameraSpace FOV ABI");
static_assert(offsetof(Space,projectionScale)==0x130,"KL2 CameraSpace projection scale ABI");
static_assert(offsetof(Space,positionCache)==0x134,"KL2 CameraSpace position cache ABI");
static_assert(offsetof(Space,planeCount)==0x140,"KL2 CameraSpace plane count ABI");
static_assert(offsetof(Space,sourceCamera)==0x14C&&sizeof(Space)==0x150,"KL2 CameraSpace ABI");

// Diagnostic only: Apply currently assumes native near/far/right/left/up/down
// in slots0..5. The native plane container has an index list, so report that
// assumption from the actual copied coefficients before changing any policy.
struct ClipLayout {bool finite=false,canonical=false;};
inline ClipLayout DescribeClipLayout(const Space& space) {
    ClipLayout out;
    if(space.planeCount<6||space.planeCount>12)return out;
    for(unsigned plane=0;plane<space.planeCount;++plane)
        for(float coefficient:space.planes[plane])if(!std::isfinite(coefficient))return out;
    out.finite=true;
    const auto zero=[](float value){return std::fabs(value)<.001f;};
    const auto* nearPlane=space.planes[0];const auto* farPlane=space.planes[1];
    const auto* right=space.planes[2];const auto* left=space.planes[3];
    const auto* up=space.planes[4];const auto* down=space.planes[5];
    out.canonical=zero(nearPlane[0])&&zero(nearPlane[1])&&nearPlane[2]<-.9f&&nearPlane[3]>=0&&
        zero(farPlane[0])&&zero(farPlane[1])&&farPlane[2]>.9f&&farPlane[3]<=0&&
        right[0]>0&&zero(right[1])&&right[2]<0&&zero(right[3])&&
        left[0]<0&&zero(left[1])&&left[2]<0&&zero(left[3])&&
        zero(up[0])&&up[1]>0&&up[2]<0&&zero(up[3])&&
        zero(down[0])&&down[1]<0&&down[2]<0&&zero(down[3]);
    return out;
}

inline Vec3 CameraVector(const Basis& basis,float x,float y,float z) {
    return Add(Add(Scale(basis.right,x),Scale(basis.up,y)),Scale(basis.forward,z));
}

struct BinocularVisibility {
    Vec3 apexFromEye{};
    float nearExtension=0,farExtension=0;
    bool valid=false;
};

// A single cone can enclose both parallel eye frustums at their existing
// angles if its apex sits behind both eye origins. Coordinates here are in
// the native camera basis (+Z forward), with distances in game units.
inline BinocularVisibility VisibilityFromEyes(const float (&offset)[2][3],const float* outerFov,
                                              unsigned sourceEye,float units){
    if(sourceEye>1||!ValidFov(outerFov)||!std::isfinite(units)||units<=0||units>1000)return {};
    Vec3 eyes[2];
    for(unsigned eye=0;eye<2;++eye){
        for(float v:offset[eye])if(!std::isfinite(v)||std::fabs(v)>.2f)return {};
        eyes[eye]=Scale({offset[eye][0],offset[eye][1],-offset[eye][2]},units);
    }
    Vec3 apex=Scale(Add(eyes[0],eyes[1]),.5f);
    apex.z=std::min(eyes[0].z,eyes[1].z);
    for(const auto& e:eyes){
        const float dx=e.x-apex.x,dy=e.y-apex.y;
        const float retreat=std::max({-dx/outerFov[0],dx/outerFov[1],dy/outerFov[2],-dy/outerFov[3]});
        apex.z=std::min(apex.z,e.z-retreat);
    }
    return {Subtract(apex,eyes[sourceEye]),std::min(eyes[0].z,eyes[1].z)-apex.z,
            std::max(eyes[0].z,eyes[1].z)-apex.z,true};
}

inline bool PositionBinocularVisibility(Space& space,const BinocularVisibility& bounds,
                                        float renderNear){
    // Extra portal planes belong to the engine's current origin. Keep those
    // volumes intact until a world-space mapping is available for each plane.
    if(!bounds.valid||space.orthographic||space.planeCount!=6||!DescribeClipLayout(space).canonical||
       !std::isfinite(renderNear)||renderNear<=0.f||!std::isfinite(space.nearUnits)||space.nearUnits<=0.f||
       !std::isfinite(space.farUnits)||space.farUnits<=space.nearUnits)return false;
    const auto offset=bounds.apexFromEye;
    const auto origin=Add(space.position,CameraVector(space.basis,offset.x,offset.y,offset.z));
    const float nearDepth=std::min(renderNear,space.nearUnits)+bounds.nearExtension;
    const float farDepth=space.farUnits+bounds.farExtension;
    if(!Finite(origin)||!std::isfinite(nearDepth)||!std::isfinite(farDepth)||nearDepth<=0.f||farDepth<=nearDepth)return false;
    space.position=origin;
    space.nearUnits=nearDepth;
    space.farUnits=farDepth;
    space.planes[1][3]-=space.planes[1][2]*bounds.farExtension;
    return true;
}

// KL2's cached world/WV setter (RVA4A1E90) accepts a model-view cached by an
// earlier pass. Unlike the regular binder RVA442FA0, it does not combine the
// model with the current camera. Rebuild that exact packed WV before the
// setter so a cached third-person camera cannot replace a tracked-eye view.
// Model roots may legitimately contain scale/reflection; only the VIEW must
// be rigid. This follows RVA403060 + RVA3470C0, including WV translation.
inline bool ComposeWorldView(const CameraPose& world,const CameraPose& view,CameraPose& output) {
    if(!ValidatePose(view)||!Finite(world.basis.forward)||!Finite(world.basis.up)||
       !Finite(world.basis.right)||!Finite(world.position))return false;
    const auto transform=[&](Vec3 value){return CameraVector(view.basis,value.x,value.y,value.z);};
    CameraPose result{{transform(world.basis.forward),transform(world.basis.up),transform(world.basis.right)},
                       Add(transform(world.position),view.position)};
    if(!Finite(result.basis.forward)||!Finite(result.basis.up)||!Finite(result.basis.right)||
       !Finite(result.position))return false;
    output=result;return true;
}

// Exact inverse-pose convention from native transpose RVA 0x170D90 and
// kind1 GPU decoder +0xCC. This is not a D3D 4x4 matrix.
inline bool ViewFromWorld(const CameraPose& world,CameraPose& view) {
    if(!ValidatePose(world))return false;
    const auto& b=world.basis;
    CameraPose result;
    result.basis={{b.right.z,b.up.z,b.forward.z},{b.right.y,b.up.y,b.forward.y},
                  {b.right.x,b.up.x,b.forward.x}};
    result.position={-Dot(b.right,world.position),-Dot(b.up,world.position),-Dot(b.forward,world.position)};
    if(!ValidatePose(result))return false;
    view=result;return true;
}
inline bool WorldFromView(const CameraPose& view,CameraPose& world) {
    if(!ValidatePose(view))return false;
    const auto& b=view.basis;
    CameraPose result;
    result.basis={{b.right.z,b.up.z,b.forward.z},{b.right.y,b.up.y,b.forward.y},
                  {b.right.x,b.up.x,b.forward.x}};
    result.position=Scale(CameraVector(result.basis,view.position.x,view.position.y,view.position.z),-1.f);
    if(!ValidatePose(result))return false;
    world=result;return true;
}
inline void EyePlane(const CameraPose& eye,float plane[4]) {
    plane[0]=-eye.basis.forward.x;plane[1]=-eye.basis.forward.y;plane[2]=-eye.basis.forward.z;
    plane[3]=Dot(eye.basis.forward,eye.position);
}

// A third-person camera's downward pitch must not become the player's neck
// pitch when moving its origin to the head. Preserve its horizontal heading;
// the tracked headset contributes all pitch and roll after this operation.
inline bool YawOnlyBase(const CameraPose& input,CameraPose& output) {
    if(!ValidatePose(input))return false;
    const Vec3 horizontal{input.basis.forward.x,0.f,input.basis.forward.z};
    const float length2=Dot(horizontal,horizontal);
    if(!std::isfinite(length2)||length2<1e-6f)return false;
    CameraPose result=input;
    result.basis.forward=Scale(horizontal,1.f/std::sqrt(length2));
    result.basis.up={0.f,1.f,0.f};
    result.basis.right=Cross(result.basis.up,result.basis.forward);
    if(!ValidatePose(result))return false;
    output=result;return true;
}
inline bool CharacterBase(const CameraPose& root,Vec3 facing,CameraPose& out){
    if(!YawOnlyBase(root,out))return false;
    facing.y=0;
    const float n=Dot(facing,facing);
    out.basis.forward=Finite(facing)&&n>.01f?Scale(facing,1.f/std::sqrt(n)):Scale(out.basis.forward,-1.f);
    out.basis.right=Cross(out.basis.up,out.basis.forward);
    return ValidatePose(out);
}


// Advance once per stereo pair. Filter animation only, before HMD and IPD.
// The root translation is live even while the animated shoulders oscillate.
struct CharacterStabilizer {
    std::uintptr_t player=0;
    std::uint32_t tick=0,ack=0;
    Vec3 root{},offset{},forward{};
    bool turning=false;
    void Advance(std::uintptr_t actor,std::uint32_t reference,std::uint32_t now,
                 Vec3 at,float units,CameraPose& view){
        const auto shift=Subtract(at,root);
        const auto relative=Subtract(view.position,at);
        if(!player||player!=actor||ack!=reference||now-tick>250||Dot(shift,shift)>4*units*units){
            forward=view.basis.forward;offset=relative;turning=false;
        }else{
            const float dt=.001f*float(now-tick);
            const auto target=view.basis.forward;
            const float angle=std::atan2(Cross(forward,target).y,Dot(forward,target));
            if(std::fabs(angle)>=1.04719f)turning=true;
            if(turning){
                const float yaw=std::atan2(forward.x,forward.z)+angle*(1-std::exp(-dt/.105f));
                forward={std::sin(yaw),0,std::cos(yaw)};
                if(std::fabs(angle)<.065f)turning=false;
            }
            const auto d=Subtract(relative,offset);
            const float length=std::sqrt(Dot(d,d));
            if(length>.024f*units){
                const float gain=(std::max)(1-std::exp(-dt/.16f),1-.09f*units/length);
                offset=Add(offset,Scale(d,gain));
            }
        }
        root=at;player=actor;ack=reference;tick=now;
        view.basis.forward=forward;view.basis.right=Cross(view.basis.up,forward);
        view.position=Add(at,offset);
    }
};

// ZGeomRef::GetWorldTransform walks local geometry and its parents. Editing
// only a render-entry cache does not change those independent consumers.
inline bool WorldToLocal(const CameraPose& world,const CameraPose& parent,CameraPose& output) {
    if(!ValidatePose(world)||!ValidatePose(parent))return false;
    const auto inverse=[&](Vec3 vector) {
        return Vec3{Dot(vector,parent.basis.right),Dot(vector,parent.basis.up),Dot(vector,parent.basis.forward)};
    };
    CameraPose result;
    result.position=inverse(Subtract(world.position,parent.position));
    result.basis={inverse(world.basis.forward),inverse(world.basis.up),inverse(world.basis.right)};
    if(!ValidatePose(result))return false;
    output=result;return true;
}

// CPU culling runs before the next GPU eye. Retain the confirmed local HMD
// offset, but transport it with the current authored camera instead of leaving
// visibility behind a moving vehicle or camera cut. Only an exact qualified
// scripted camera may use this path; ordinary player anchors stay unchanged.
inline bool FollowNativeCamera(const CameraPose& before,const CameraPose& eye,
                               const CameraPose& current,CameraPose& output){
    CameraPose local;if(!ValidatePose(current)||!WorldToLocal(eye,before,local))return false;
    const auto transform=[&](Vec3 v){return CameraVector(current.basis,v.x,v.y,v.z);};
    CameraPose next{{transform(local.basis.forward),transform(local.basis.up),transform(local.basis.right)},
                    Add(current.position,transform(local.position))};
    if(!ValidatePose(next))return false;output=next;return true;
}

// Tracking supplies only a rigid affine view delta. Validate that contract
// before using the transpose as the rotation inverse, and leave output intact
// when any component is missing, nonfinite, scaled or reflected.
inline bool InvertViewDelta(const float* delta,float (&output)[4][4]) {
    if(!delta)return false;
    for(unsigned n=0;n<16;++n)if(!std::isfinite(delta[n]))return false;
    if(std::fabs(delta[3])>1e-4f||std::fabs(delta[7])>1e-4f||
       std::fabs(delta[11])>1e-4f||std::fabs(delta[15]-1.f)>1e-4f)return false;
    Vec3 rows[3]={{delta[0],delta[1],delta[2]},
                  {delta[4],delta[5],delta[6]},
                  {delta[8],delta[9],delta[10]}};
    for(unsigned r=0;r<3;++r) {
        if(std::fabs(Dot(rows[r],rows[r])-1.f)>.025f)return false;
        for(unsigned c=r+1;c<3;++c)if(std::fabs(Dot(rows[r],rows[c]))>.025f)return false;
    }
    if(Dot(Cross(rows[0],rows[1]),rows[2])<.95f)return false;
    float result[4][4]{};
    for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)result[r][c]=delta[c*4+r];
    for(unsigned c=0;c<3;++c)
        result[3][c]=-(delta[12]*result[0][c]+delta[13]*result[1][c]+delta[14]*result[2][c]);
    result[3][3]=1.f;
    for(const auto& row:result)for(float value:row)if(!std::isfinite(value))return false;
    std::memcpy(output,result,sizeof(result));return true;
}

// A player-root/head anchor already supplies the origin. Remove only the
// original camera's forward dolly; keep room-scale lean and the SDK eye offset.
inline bool RemoveForwardDolly(const float* delta,float dollyUnits,float (&output)[16]) {
    float inverse[4][4];
    if(!std::isfinite(dollyUnits)||dollyUnits<0||dollyUnits>4000.f||!InvertViewDelta(delta,inverse))return false;
    float result[16];std::memcpy(result,delta,sizeof(result));
    for(unsigned axis=0;axis<3;++axis)result[12+axis]+=dollyUnits*delta[8+axis];
    std::memcpy(output,result,sizeof(result));return true;
}

// The provider's delta transforms original camera coordinates into eye
// coordinates. Its inverse therefore expresses the eye's pose in the original
// camera. Native rows are F/U/R; ordinary D3D camera rows are R/U/F.
inline bool ApplyPose(const CameraPose& base,const float* viewDelta,CameraPose& output) {
    if(!viewDelta||!ValidatePose(base))return false;
    float inverse[4][4];
    if(!InvertViewDelta(viewDelta,inverse))return false;
    for(unsigned row=0;row<3;++row)
        if(std::fabs(inverse[row][3])>1e-4f)return false;
    if(std::fabs(inverse[3][3]-1.f)>1e-4f)return false;
    CameraPose result;
    result.basis.forward=CameraVector(base.basis,inverse[2][0],inverse[2][1],inverse[2][2]);
    result.basis.up=CameraVector(base.basis,inverse[1][0],inverse[1][1],inverse[1][2]);
    result.basis.right=CameraVector(base.basis,inverse[0][0],inverse[0][1],inverse[0][2]);
    result.position=Add(base.position,CameraVector(base.basis,inverse[3][0],inverse[3][1],inverse[3][2]));
    if(!ValidatePose(result))return false;
    output=result;return true;
}

inline bool Apply(Space& space,const float* viewDelta,const float* renderFov,
                  const float* cullingFov,float nearUnits) {
    if(space.orthographic||space.planeCount<6||space.planeCount>12||
       !ValidFov(renderFov)||!ValidFov(cullingFov)||!std::isfinite(nearUnits)||
       nearUnits<=0.f||!std::isfinite(space.farUnits)||space.farUnits<=nearUnits)return false;
    CameraPose pose;
    if(!ApplyPose({space.basis,space.position},viewDelta,pose))return false;
    Space result=space;
    result.basis=pose.basis;result.position=pose.position;
    result.positionCache=result.position;
    // Native CPU projection uses perspective/z and aspect. Enclose
    // both asymmetric eyes symmetrically for portal/bounds visibility; GPU
    // projection remains the actual per-eye frustum.
    const float horizontal=std::max(cullingFov[0],cullingFov[1]);
    const float vertical=std::max(cullingFov[2],cullingFov[3]);
    result.horizontalFov=2.f*std::atan(horizontal);
    result.alternateFov=result.horizontalFov;
    result.perspective=0.5f/horizontal;
    result.scaleX=1.f;
    result.aspect=horizontal/vertical;
    result.projectionScale=1.f;
    if(!ApplyClipFov(&result.planes[0][0],cullingFov))return false;
    result.nearUnits=nearUnits;
    // Depth planes are already local, outward, normalized by the constructor.
    if(result.planes[0][2]<-0.9f)result.planes[0][3]=nearUnits;
    space=result;
    return true;
}
}
