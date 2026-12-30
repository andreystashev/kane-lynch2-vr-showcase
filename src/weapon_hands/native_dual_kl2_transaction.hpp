#pragma once
#include "native_dual_kl2_ownership.hpp"
namespace NativeDualKL2Transaction {
namespace D=NativeDualKL2Ownership;namespace W=NativeWeaponKL2Ownership;
enum class MoveResult {Ready,Inventory,Reference,SourceChanged,Postcondition};
// Native is a simulation-thread backend, not a writer supplied by a worker.
// Native attachment routines own all state transitions and callbacks.
template<class Reader,class Native> MoveResult MoveRightToLeft(std::uintptr_t image,std::uintptr_t player,
    std::uint32_t scene,Reader read,Native& native,D::Pair& out){
    D::Pair before;
    if(!D::Capture(image,player,read,before)||before.leftHeld||!before.rightHeld||
       !D::EmptyReceiver(image,player,0,read))return MoveResult::Inventory;
    if(!D::Current(image,before.inventory,before.right,read)||!native.Reference(before.right)||
       !W::HeldBy(image,player,before.right.item,1,read)||!native.Context(player)||!native.Scene(scene))return MoveResult::Reference;
    native.DetachRight(player);native.InvalidateVisual();
    // A native callback can retire/remove an item. Never attach or roll back
    // a pointer if its generation or inventory membership has changed.
    if(!D::Current(image,before.inventory,before.right,read)||!native.Reference(before.right)||!native.Scene(scene)||
       !D::EmptyReceiver(image,player,0,read))return MoveResult::SourceChanged;
    native.AttachLeft(player,before.right.item);native.InvalidateVisual();D::Pair after;
    if(!D::Capture(image,player,read,after)||!after.leftHeld||after.rightHeld||
       !D::Same(before.right,after.left)||!native.Scene(scene))return MoveResult::Postcondition;
    out=after;return MoveResult::Ready;
}
template<class Reader,class Native> MoveResult MoveLeftToRight(std::uintptr_t image,std::uintptr_t player,
    std::uint32_t scene,Reader read,Native& native,D::Pair& out){
    D::Pair before;
    if(!D::Capture(image,player,read,before)||before.rightHeld||!before.leftHeld||
       !D::EmptyReceiver(image,player,1,read))return MoveResult::Inventory;
    if(!D::Current(image,before.inventory,before.left,read)||!native.Reference(before.left)||
       !W::HeldBy(image,player,before.left.item,0,read)||!native.Context(player)||!native.Scene(scene))return MoveResult::Reference;
    native.DetachLeft(player);native.InvalidateVisual();
    if(!D::Current(image,before.inventory,before.left,read)||!native.Reference(before.left)||!native.Scene(scene)||
       !D::EmptyReceiver(image,player,1,read))return MoveResult::SourceChanged;
    native.AttachRight(player,before.left.item);native.InvalidateVisual();D::Pair after;
    if(!D::Capture(image,player,read,after)||!after.rightHeld||after.leftHeld||
       !D::Same(before.left,after.right)||!native.Scene(scene))return MoveResult::Postcondition;
    out=after;return MoveResult::Ready;
}
struct Route {
    bool active=false;
    std::uintptr_t player=0,oldRight=0,nextRight=0;
    D::Item left{};
    std::uint32_t scene=0;
};
// A VR input epoch also changes for an ordinary pause. Retain only an
// independently re-observed native LEFT item, never a raw pointer from the
// preceding scene. Pool lifetime, inventory identity and active controller
// must all agree before new commands can be armed.
inline bool RebindOwnedLeft(const D::Inventory& expected,const D::Item& left,
                            const D::Pair& fresh,const D::Controller& controller){
    if(!left.item||!fresh.leftHeld||!D::SameIdentity(expected,fresh.inventory)||
       !D::Same(left,fresh.left)||!controller.qualified||!controller.address||
       !D::OwnedController(controller,fresh.inventory.player))return false;
    const auto& active=fresh.rightHeld?fresh.right:fresh.left;
    return controller.item==active.item&&controller.model==active.source.model;
}
inline bool RightOnly(const Route& scope,std::uintptr_t player,std::uint32_t scene,
                      const D::Pair& fresh,std::uintptr_t& item,unsigned& side){
    if(!scope.active||!player||scope.player!=player||!scope.scene||scope.scene!=scene||
       fresh.inventory.player!=player||!fresh.leftHeld||!D::Same(scope.left,fresh.left)||
       (fresh.rightHeld&&fresh.right.item!=scope.oldRight&&fresh.right.item!=scope.nextRight))return false;
    item=fresh.rightHeld?fresh.right.item:0;side=1;return true;
}
}
