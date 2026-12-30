#pragma once
#include <cstdint>
// Native ZPlayerInfoDisplay::Update already cleared record15.visible before
// this exact TutorialWeaponLocate lookup. Its existing null-result branch
// leaves both record glyph/text hidden. Other lookup callers are untouched.
#if defined(__i386__)
extern "C" {
inline void* KL2HudSearchLookupOriginal=nullptr;
inline void* KL2HudSearchAfterLookup=nullptr;
using KL2HudSearchCheck=int(__cdecl*)(void*);
inline KL2HudSearchCheck KL2HudSearchPredicate=nullptr;
__attribute__((naked)) inline void KL2HudSearchLookupThunk(){
    __asm__ volatile(
        "pushfl\n\t"
        "pushal\n\t"
        "movl %esp, %ebp\n\t"
        "subl $528, %esp\n\t"
        "andl $-16, %esp\n\t"
        "fxsave (%esp)\n\t"
        "subl $12, %esp\n\t"
        "pushl 4(%ebp)\n\t" // saved ESI: exact display, not font or manager
        "calll *_KL2HudSearchPredicate\n\t"
        "addl $16, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jnz 1f\n\t"
        "fxrstor (%esp)\n\t"
        "movl %ebp, %esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "jmpl *_KL2HudSearchLookupOriginal\n\t"
        "1:\n\t"
        "fxrstor (%esp)\n\t"
        "movl %ebp, %esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "leal 12(%esp), %esp\n\t" // skipped native thiscall's three DWORD args
        "xorl %eax, %eax\n\t" // original caller explicitly accepts null
        "jmpl *_KL2HudSearchAfterLookup\n\t");
}
}
#endif
