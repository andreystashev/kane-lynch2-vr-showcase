#pragma once
#include <cstdint>

namespace NativeWeaponKL2Scope {
constexpr std::uintptr_t RigidInnerWorldReturnRva=0x119716;
inline bool BypassRigidInnerWorld(unsigned nativeDepth,std::uintptr_t callerRva){
    return nativeDepth&&callerRva==RigidInnerWorldReturnRva;
}
// Active only while executing the original native rigid binder. Its pinned
// inner WORLD is a stack temporary; the post-binder owns the full mesh proof.
class RigidNativeCall {
    unsigned& depth;
public:
    explicit RigidNativeCall(unsigned& value):depth(value){++depth;}
    ~RigidNativeCall(){--depth;}
    RigidNativeCall(const RigidNativeCall&)=delete;
    RigidNativeCall& operator=(const RigidNativeCall&)=delete;
};
// Origin helpers receive vectors, not an item pointer. A callback can enter
// another item's native Fire on the same thread, so its body must not inherit
// the outer local gun's authorization. Same-item FF/base linkage keeps it.
template<class Context> class SuspendForeignFire {
    Context& current;
    Context previous;
    bool suspended;
public:
    SuspendForeignFire(Context& context,std::uintptr_t item)
        :current(context),previous(context),suspended(context.active&&context.weapon!=item) {
        if(suspended)current={};
    }
    ~SuspendForeignFire() {if(suspended)current=previous;}
    SuspendForeignFire(const SuspendForeignFire&)=delete;
    SuspendForeignFire& operator=(const SuspendForeignFire&)=delete;
};
}
