#pragma once
#include <cstdint>
// The native type-5 branch consumes a header after two native helper calls.
// Check at that consumption point, not at a guessed entry vtable upstream.
// A null packet takes the existing count-zero exit; valid packets execute the
// original instructions. No exception handler, live queue edit or fake return.
extern "C" {
inline void* KL2FontHeaderOriginal=nullptr;
inline void* KL2FontHeaderContinue=nullptr;
inline volatile std::uint32_t KL2FontHeaderEmpty=0,KL2FontHeaderEntry=0;
__attribute__((naked)) inline void KL2FontHeaderGuard(){
    __asm__ volatile(
        "pushfl\n\t"
        "testl %edi, %edi\n\t"
        "jz 1f\n\t"
        "popfl\n\t"
        "jmpl *_KL2FontHeaderOriginal\n\t"
        "1:\n\t"
        "lock incl _KL2FontHeaderEmpty\n\t"
        "movl %esi, _KL2FontHeaderEntry\n\t"
        "popfl\n\t"
        "movl $0, %esi\n\t"
        "movl $0, %edi\n\t"
        "jmpl *_KL2FontHeaderContinue\n\t");
}
inline void* KL2SpriteHeaderOriginal=nullptr;
inline void* KL2SpriteHeaderEmptyExit=nullptr;
__attribute__((naked)) inline void KL2SpriteHeaderGuard(){
    __asm__ volatile(
        "pushfl\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "popfl\n\t"
        "jmpl *_KL2SpriteHeaderOriginal\n\t"
        "1:\n\t"
        "lock incl _KL2FontHeaderEmpty\n\t"
        "movl %esi, _KL2FontHeaderEntry\n\t"
        "popfl\n\t"
        "jmpl *_KL2SpriteHeaderEmptyExit\n\t");
}
}
