#pragma once

#include "native_camera_math.hpp"
#include <cstdint>
#include <cstring>
#include <cmath>

// The native WORLD binder copies WORLD, multiplies three basis vectors by
// VIEW, then transforms the position and adds the view translation. Only
// the first three products are independent of the eye position. Keep exact
// native results and execute the native position operations for each eye.
namespace NativeWorldPreparationKL2 {
using NativeCameraMath::Basis;
using NativeCameraMath::CameraPose;
using NativeCameraMath::Vec3;
static_assert(sizeof(Basis)==36 && sizeof(CameraPose)==48);
constexpr std::uint32_t World=0x9C, View=0xCC, WorldView=0xFC;
constexpr std::uintptr_t Binder=0x442FA0, Rotate=0x3470C0, Add=0x2A4D0;
// Mode 8 follows measured reuse of the game's hierarchy within the last
// stereo pair. This is a cost hint only. It never proves the identity of a
// mesh or permits reuse of a transform without matching this ticket.
// Only reuse exact basis products automatically. The independent model
// prefilter (bit 1) stays opt-in after the separate L04 timing runs.
constexpr unsigned Automatic=8;
inline unsigned Select(unsigned requested,bool knownProfile,bool fault,bool sawSharedPath){
    if(!knownProfile||fault)return 0;
    if(requested==Automatic)return sawSharedPath?1u:0u;
    return requested==1||requested==2||requested==3||requested==7?requested:0u;
}
struct Part {std::uintptr_t rva;unsigned size;std::uint64_t fingerprint;};
// Steam/GOG standard layout, checked before installing the WORLD hook.
// Include the complete methods, not just the hooked prologue.
inline constexpr Part Parts[]={
    {Binder,81,0xd5720cda7f943f77ull}, {0x403060,51,0x5844c48240a434efull},
    {Rotate,115,0x7b9b3cbe25db3841ull}, {Add,47,0x9b765361230fdc97ull}
};
template<class Reader> bool Qualified(std::uintptr_t image,std::uintptr_t binder,Reader read){
    if(!image||binder!=Binder)return false;
    for(const auto& part:Parts){
        unsigned char bytes[128];
        if(part.size>sizeof bytes||!read(image+part.rva,bytes,part.size))return false;
        std::uint64_t hash=14695981039346656037ull;
        for(unsigned j=0;j<part.size;++j)hash=(hash^bytes[j])*1099511628211ull;
        if(hash!=part.fingerprint)return false;
    }
    return true;
}
inline bool Finite(const Basis& value){
    std::uint32_t words[9];
    std::memcpy(words,&value,sizeof words);
    for(auto word:words)if((word&0x7f800000u)==0x7f800000u)return false;
    return true;
}
struct Key {
    std::uint64_t ticket;
    unsigned side,slot;
    std::uint16_t control;
    bool Valid()const{return ticket&&side<2&&slot<2&&(control&0x3fu)==0x3fu;}
};
struct Cache {
    struct Entry {
        std::uint64_t ticket=0;
        unsigned side=2,slot=2;
        std::uint16_t control=0;
        Basis world,view,result;
    };
    static constexpr unsigned Slots=256;
    Entry cells[Slots]{};
    static unsigned Index(const Basis& b){
        std::uint32_t bits[9];std::memcpy(bits,&b,sizeof bits);
        auto h=(bits[0]*0x9e3779b1u)^(bits[2]*0x85ebca6bu)^(bits[4]*0xc2b2ae35u)^bits[7];
        return (h^(h>>11)^(h>>21))&(Slots-1);
    }
    const Entry* Find(Key key,const Basis& world,const Basis& view)const{
        const auto& e=cells[Index(world)];
        if(!key.Valid()||e.ticket!=key.ticket||e.side>key.side||e.slot!=key.slot||e.control!=key.control||
           std::memcmp(&world,&e.world,sizeof world)||std::memcmp(&view,&e.view,sizeof view))return nullptr;
        return &e;
    }
    void Store(Key key,const Basis& world,const Basis& view,const Basis& native){
        if(!key.Valid()||!Finite(world)||!Finite(view)||!Finite(native))return;
        cells[Index(world)]={key.ticket,key.side,key.slot,key.control,world,view,native};
    }
};
} // namespace NativeWorldPreparationKL2
