// Tiny x86 SEH boundary around an in-process read of a live render object.
// Compiled with the same Clang, Windows MS ABI, so a read fault cannot
// unwind C++ objects in the game or change its exception handlers.
#if !defined(_MSC_VER) || !defined(_M_IX86)
#error Build this translation unit with the x86 SEH options from game-module.json
#endif

// The native Windows SDK is not needed. Only the Win32 x86 prefix of
// EXCEPTION_RECORD and the first field of EXCEPTION_POINTERS are used.
typedef struct {
    unsigned code, flags;
    void *nested, *instruction;
    unsigned count;
    unsigned data[2];
} Fault;
typedef struct { const Fault *record; } Info;
void *_exception_info(void);
void *memcpy(void *, const void *, unsigned);
static int sourceFault(const Info *info, const void *source, unsigned size) {
    const Fault *e = info->record;
    return (e->code == 0xc0000005u || e->code == 0xc0000006u) &&
           e->count >= 2 && e->data[0] == 0 && e->data[1] - (unsigned)source < size;
}

// The call must stay inside the guarded range. Do not lower it to a
// non-throwing builtin. Both valid and inaccessible memory are
// covered by the x86 test for this object.
__declspec(noinline) int KL2CopyRenderBytes(void *out, const void *source, unsigned size) {
    __try {
        memcpy(out,source,size);
        return 1;
    } __except(sourceFault((const Info *)_exception_info(),source,size)) {
        return 0;
    }
}

// The native palette binder wrote this aligned slot immediately before
// our callback. Replace that exact binding only while it is still current.
// Never swallow a fault at any other address or in a calling function.
long _InterlockedCompareExchange(volatile long *,long,long);
#pragma intrinsic(_InterlockedCompareExchange)
static int slotFault(const Info *info, const volatile long *slot) {
    const Fault *e = info->record;
    return (e->code == 0xc0000005u || e->code == 0xc0000006u) &&
           e->count >= 2 && e->data[0] <= 1 && e->data[1] - (unsigned)slot < 4;
}
// Keep the actual instruction in a callee. Clang can otherwise place
// an intrinsic outside the SEH call-site range on x86.
static __declspec(noinline) int replaceSlot(volatile long *slot,long expected,long next) {
    return _InterlockedCompareExchange(slot,next,expected)==expected;
}
__declspec(noinline) int KL2BindRenderPalette(volatile long *slot,long expected,long next) {
    __try {
        return replaceSlot(slot,expected,next);
    } __except(slotFault((const Info *)_exception_info(),slot)) {
        return 0;
    }
}
