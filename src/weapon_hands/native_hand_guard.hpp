#pragma once
#include "native_dual_kl2_ownership.hpp"
namespace NativeHandGuardKL2 {
namespace D=NativeDualKL2Ownership;
enum class Decision : unsigned {Native,KeepLeft,RejectRightReclaim};
// Retention only. A successful native transfer invalidates the render
// snapshot; the next native callback may arrive before another eye draw.
inline Decision Decide(const D::Inventory& expected,const D::Item& left,const D::Pair& fresh,
                       unsigned side,std::uint32_t requested,bool context,bool explicitMove){
    if(!context||explicitMove||side>1||!left.item||!fresh.leftHeld||
       !D::SameIdentity(expected,fresh.inventory)||!D::Same(left,fresh.left))return Decision::Native;
    if(side==0&&!requested)return Decision::KeepLeft;
    if(side==1&&requested==left.reference)return Decision::RejectRightReclaim;
    return Decision::Native;
}
}
