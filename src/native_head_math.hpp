#pragma once
#include "native_camera_math.hpp"
#include <array>
#include <cstdint>

// A head vertex can blend HEAD, NECK, a second neck joint and the separate
// neck muscle. Collapsing HEAD alone leaves triangles between that point and
// the untouched influences. All verified influences must share one point.
namespace NativeHeadMath {
constexpr unsigned MaximumBones=128;
// Preserve a visible native head only during an exact owned authored action.
// The optical centre must already be outside a conservative 30cm head/hair
// envelope. Both eyes reuse one pair decision; normal first person is unchanged.
struct AuthoredHeadView {
    std::uintptr_t player=0,model=0,action=0;
    std::uint32_t ack=UINT32_MAX,tick=0;
    std::uint64_t pair=0;bool original=false;float scale=0;
    bool Original(std::uintptr_t owner,std::uintptr_t rig,std::uintptr_t authored,std::uint32_t recenter,
                  std::uint64_t pairId,std::uint32_t now,NativeCameraMath::Vec3 eye,
                  NativeCameraMath::Vec3 nativeHeadEye,float units){
        using namespace NativeCameraMath;
        if(!owner||!rig||!authored||recenter==UINT32_MAX||!pairId||!Finite(eye)||!Finite(nativeHeadEye)||
           !std::isfinite(units)||units<1||units>1000){*this={};return false;}
        if(player==owner&&model==rig&&action==authored&&ack==recenter&&pair==pairId&&scale==units&&now-tick<=100)return original;
        const auto delta=Subtract(eye,nativeHeadEye);const float squared=Dot(delta,delta),limit=.30f*units;
        if(!std::isfinite(squared)){*this={};return false;}
        *this={owner,rig,authored,recenter,now,pairId,squared>limit*limit,units};return original;
    }
};
struct Mask {
    std::array<std::uint8_t,MaximumBones> bones{};
    unsigned pivot=MaximumBones,count=0;
    bool includesNeck=false,includesHelper=false;
};
inline bool Descendant(unsigned index,unsigned ancestor,const std::uint32_t* parents) {
    while(index>ancestor)index=parents[index];
    return index==ancestor;
}
inline bool BuildMask(unsigned count,const std::uint32_t* parents,unsigned head,unsigned neck,
                      unsigned neckHelper,unsigned leftArm,unsigned rightArm,Mask& output) {
    if(!parents||count<2||count>MaximumBones||!head||head>=count)return false;
    for(unsigned i=1;i<count;++i)if(parents[i]>=i)return false;
    const auto armsOutside=[&](unsigned ancestor) {
        return leftArm>0&&leftArm<count&&rightArm>0&&rightArm<count&&
            !Descendant(leftArm,ancestor,parents)&&!Descendant(rightArm,ancestor,parents);
    };
    if(!armsOutside(head))return false;
    Mask next;next.pivot=head;
    if(neck>0&&neck<head&&Descendant(head,neck,parents)&&armsOutside(neck)) {
        next.pivot=neck;next.includesNeck=true;
    }
    for(unsigned i=next.pivot;i<count;++i)if(Descendant(i,next.pivot,parents)) {
        next.bones[i]=1;++next.count;
    }
    // The named helper is a sibling branch of NECK under the same torso
    // joint on the actual KL2 rig. Never accept an arbitrary torso/arm helper.
    if(next.includesNeck&&neckHelper>0&&neckHelper<count&&
       parents[neckHelper]==parents[neck]&&armsOutside(neckHelper)&&
       !Descendant(head,neckHelper,parents)) {
        for(unsigned i=neckHelper;i<count;++i)if(Descendant(i,neckHelper,parents)&&!next.bones[i]) {
            next.bones[i]=1;++next.count;
        }
        next.includesHelper=true;
    }
    output=next;return true;
}
inline bool CollapseMatrix(NativeCameraMath::Vec3 point,std::array<float,12>& matrix) {
    if(!NativeCameraMath::Finite(point))return false;
    matrix.fill(0);matrix[3]=point.x;matrix[7]=point.y;matrix[11]=point.z;return true;
}
inline bool CollapseWorld(const NativeCameraMath::CameraPose& centre,float units,
                          NativeCameraMath::CameraPose& output) {
    using namespace NativeCameraMath;
    if(!ValidatePose(centre,.05f)||!std::isfinite(units)||units<=0.f||units>100000.f)return false;
    CameraPose result;
    result.basis={{0,0,0},{0,0,0},{0,0,0}};
    result.position=Add(centre.position,Scale(centre.basis.forward,-units));
    if(!Finite(result.position))return false;
    output=result;return true;
}
}
