#pragma once
#include <cstdint>
// RVA30FA70 is an optimized leaf: ECX/EDX are its only inputs and EAX/CPU
// flags are untouched. A normal C++ wrapper could destroy that opaque EAX
// before calling the trampoline. Foreign callers take a fully restored tail
// jump; only the pinned producer invokes the observer after native execution.
#if defined(__i386__)
extern "C" {
inline void* KL2CameraOriginalProjectionNegate=nullptr;
inline std::uintptr_t KL2CameraProjectionNegateCaller=0;
inline std::uintptr_t KL2CameraProjectionNegateCaller2=0;
void __cdecl KL2CameraObserveProjection(std::uintptr_t caller,void* output,const void* source);
__attribute__((naked)) inline std::uintptr_t __fastcall KL2CameraProjectionNegateThunk(void*,const void*) {
    __asm__ volatile(
        "pushfl\n\t"
        "pushl %eax\n\t"
        "movl 8(%esp), %eax\n\t"
        "cmpl _KL2CameraProjectionNegateCaller, %eax\n\t"
        "je 2f\n\t"
        "cmpl _KL2CameraProjectionNegateCaller2, %eax\n\t"
        "jne 1f\n\t"
        "2:\n\t"
        "popl %eax\n\t"
        "popfl\n\t"
        "calll *_KL2CameraOriginalProjectionNegate\n\t"
        "pushfl\n\t"
        "pushal\n\t"
        "movl %esp, %ebp\n\t"
        "subl $528, %esp\n\t"
        "andl $-16, %esp\n\t"
        "fxsave (%esp)\n\t"
        "subl $4, %esp\n\t" // 16-byte caller alignment after three DWORD arguments
        "movl 20(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "movl 24(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "movl 36(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "calll _KL2CameraObserveProjection\n\t"
        "addl $16, %esp\n\t"
        "fxrstor (%esp)\n\t"
        "movl %ebp, %esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "retl\n\t"
        "1:\n\t"
        "popl %eax\n\t"
        "popfl\n\t"
        "jmpl *_KL2CameraOriginalProjectionNegate\n\t");
}
}
#endif
