#pragma once
#include <array>
#include <cstdint>
#include <cstring>

// Read-only ownership of KL2's full-screen Bink player. Do not infer a movie
// from absent camera matrices or from an arbitrary Bink DLL/texture: the native
// OnBeginPlay singleton, concrete vtable and live player flag must all agree.
namespace NativeVideoKL2 {
struct State {
    bool valid=false,active=false;
    std::uint32_t width=0,height=0,frames=0,frame=0;
    std::uintptr_t player=0,bink=0;
};
template<class Read> bool Profile(std::uintptr_t image,Read read) {
    const auto match=[&](std::uintptr_t rva,const auto& wanted){
        std::array<unsigned char,16> found{};
        return read(image+rva,found.data(),wanted.size())&&
            !std::memcmp(found.data(),wanted.data(),wanted.size());
    };
    const auto slot=[&](std::uintptr_t rva,std::uintptr_t target){
        std::uint32_t found=0;
        return read(image+rva,&found,sizeof(found))&&found==image+target;
    };
    return image&&
        // OnBeginPlay owns the singleton before opening its Bink handle.
        match(0xDF00D,std::array<unsigned char,6>{0x89,0x2D,0xA4,0x74,0x54,1})&&
        match(0xDF09B,std::array<unsigned char,10>{0x89,0x85,0xC8,1,0,0,0x85,0xC0,0x74,7})&&
        match(0xDF0A5,std::array<unsigned char,7>{0xC6,0x85,0xB0,1,0,0,1})&&
        // This player's render checks active, then copies decoded frames into
        // the renderer's native movie surface (the EXE's sole CopyToBuffer).
        match(0x76366,std::array<unsigned char,7>{0x80,0xBE,0xB0,1,0,0,0})&&
        match(0x7645C,std::array<unsigned char,7>{0x50,0xFF,0x15,0x50,7,0xB1,0})&&
        match(0x9CACC,std::array<unsigned char,13>{0x8B,0x86,0xC8,1,0,0,0x50,0xFF,0x15,0x3C,7,0xB1,0})&&
        match(0x9CB08,std::array<unsigned char,7>{0xC6,0x86,0xB0,1,0,0,0})&&
        // Destruction retires the singleton before closing/freeing the player.
        match(0x3D0288,std::array<unsigned char,6>{0xC7,6,0x58,0x2A,0xBB,0})&&
        match(0x3D0294,std::array<unsigned char,5>{0xA3,0xA4,0x74,0x54,1})&&
        slot(0x7B2A58,0x9CAC0)&&slot(0x7B2A70,0xDF000)&&slot(0x7B2A7C,0x76360);
}

// Caller may cache only this immutable executable qualification. The live
// State must be observed again each capture; read failures never retain active.
template<class Read> State ObserveQualified(std::uintptr_t image,Read read) {
    State out;
    const auto word=[&](std::uintptr_t at,std::uint32_t& value){return read(at,&value,sizeof(value));};
    std::uint32_t player=0,vt=0,bink=0;
    unsigned char active=0;
    if(!image||!word(image+0x11474A4,player))return out;
    if(!player){out.valid=true;return out;}
    if(player<0x10000||player>UINT32_MAX-0x1CC||!word(player,vt)||vt!=image+0x7B2A58||
       !read(player+0x1B0,&active,1)||active>1)return out;
    if(active) {
        std::array<std::uint32_t,4> description{};
        if(!word(player+0x1C8,bink)||bink<0x10000||bink>UINT32_MAX-sizeof(description)||
           !read(bink,description.data(),sizeof(description))||
           description[0]<16||description[0]>16384||description[1]<16||description[1]>16384||
           !description[2]||description[2]>10000000||description[3]>description[2])return out;
        out.width=description[0];out.height=description[1];out.frames=description[2];out.frame=description[3];
    }
    // Closing/replacing the movie while it is sampled cannot keep a stale
    // player or handle classified as a current full-screen movie.
    std::uint32_t current=0;unsigned char currentActive=0;
    if(!word(image+0x11474A4,current)||current!=player||
       !word(player,current)||current!=vt||
       !read(player+0x1B0,&currentActive,1)||currentActive!=active||
       (active&&(!word(player+0x1C8,current)||current!=bink)))return {};
    out.valid=true;out.active=active!=0;out.player=player;out.bink=bink;
    return out;
}
template<class Read> State Observe(std::uintptr_t image,Read read) {
    return Profile(image,read)?ObserveQualified(image,read):State{};
}
}
