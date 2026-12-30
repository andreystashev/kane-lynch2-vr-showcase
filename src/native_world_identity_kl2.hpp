#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <algorithm>

// One exact WORLD call in the native StandardMesh batch renderer uses a
// freshly constructed stack-local identity pose. It cannot be an inline
// mesh/rigid-entry WORLD. All other callers retain the ordinary ownership
// checks, including eye/caster weapon, head and stowed attachments.
namespace NativeWorldIdentityKL2 {
constexpr std::uint32_t CallerRva=0xC6C0,ReturnRva=0xC822;
constexpr std::uint32_t CallSpanRva=0xC804,CallSpanBytes=0x1E;
constexpr std::uint32_t InitializerRva=0x3F07A0,InitializerBytes=0x1F;
constexpr std::uint32_t CallerBytes=0x41D;
constexpr std::uint64_t CallerFingerprint=0x90f9c81f5050ed28ull;

inline bool Bypass(bool qualified,std::uintptr_t callerRva){
    return qualified&&callerRva==ReturnRva;
}
inline bool Address(std::uintptr_t address,std::size_t bytes){
    return address>=0x10000&&bytes&&bytes<=UINT32_MAX&&address<=UINT32_MAX-bytes;
}
template<class Read,std::size_t N> bool Match(Read& read,std::uintptr_t at,const unsigned char (&expected)[N]){
    static_assert(N<=64,"bounded native instruction proof");
    unsigned char bytes[N]{};
    return Address(at,N)&&read(at,bytes,N)&&!std::memcmp(bytes,expected,N);
}
// One-time installation proof, after the existing supported-EXE gate. The
// reader copies code/data only; no stack read, TEB heuristic, native call,
// mesh identity cache or new memory/coverage authorization is involved.
template<class Read> bool Qualified(Read read,std::uintptr_t image){
    if(!Address(image,0x798288))return false;
    const unsigned char prologue[]={0x55,0x8b,0xec,0x83,0xec,0x7c,0xa1,0xe0,0x9e,0xd4,0,
        0x33,0xc5,0x89,0x45,0xfc,0x53,0x56,0x8b,0xf1};
    // EBP stays fixed across the native dynamic allocations. The entire
    // straight-line fragment constructs [EBP-7C] before passing it to WORLD;
    // no branch or forwarded caller argument can select another source.
    const unsigned char call[]={0x8d,0x4d,0x84,0xe8,0x94,0x3f,0x3e,0,0xd9,0xee,0x8d,0x4d,0x84,
        0xd9,0x55,0xb0,0x51,0xd9,0x55,0xac,0x8b,0xcf,0xd9,0x5d,0xa8,0xe8,0x7e,0x67,0x43,0};
    // Native basis order is forward/up/right. The caller separately zeros
    // translation at +24/+28/+2C, establishing the complete48-byte pose.
    const unsigned char initializer[]={0xd9,0xe8,0xd9,0x51,0x18,0xd9,0xee,0xd9,0x51,0x1c,
        0xd9,0x51,0x20,0xd9,0x51,0x0c,0xd9,0x51,0x14,0xd9,0x11,0xd9,0x59,4,
        0xd9,0x51,0x10,0xd9,0x59,8,0xc3};
    std::uint32_t select=0,draw=0;
    if(!read(image+0x798264+8,&select,4)||select!=image+0x3EAB90||
       !read(image+0x798264+0x20,&draw,4)||draw!=image+CallerRva||
       !Match(read,image+CallerRva,prologue)||!Match(read,image+CallSpanRva,call)||
       !Match(read,image+InitializerRva,initializer))return false;
    // Pin the complete inspected method too. Unexpected control flow or a
    // different callback path must fail closed instead of widening the skip.
    unsigned char bytes[256];std::uint64_t hash=14695981039346656037ull;
    for(unsigned offset=0;offset<CallerBytes;){
        const auto size=std::min<unsigned>(sizeof(bytes),CallerBytes-offset);
        if(!read(image+CallerRva+offset,bytes,size))return false;
        for(unsigned i=0;i<size;++i){hash^=bytes[i];hash*=1099511628211ull;}
        offset+=size;
    }
    return hash==CallerFingerprint;
}
}
