#pragma once
#include "kl2_native_start_layout.hpp"
#include <array>
#include <cstdint>
#include <cstring>

// Read-only native GUI ownership. A pause/options window can be drawn over
// a perfectly valid 3D scene. This proof owns both menu input and complete
// flat-screen presentation; a background camera does not make GUI stereo.
namespace NativeMenuKL2 {
struct State {
    bool valid=false,open=false;
    std::uint32_t depth=0;
    std::uintptr_t elements=0,manager=0;
};
inline State Fresh(const State& state,std::uint32_t observed,std::uint32_t now){
    if(!observed||static_cast<std::int32_t>(now-observed)<0||now-observed>250)return {};
    return state;
}
inline bool OwnsScreen(const State& state){return state.valid&&state.open&&state.depth>0&&state.depth<=256;}
template<class Read> bool Profile(std::uintptr_t image,Read read,
                                  const Kl2NativeStartLayout::Menu& profile=Kl2NativeStartLayout::Standard.menu) {
    const auto match=[&](std::uintptr_t rva,const auto& wanted){
        std::array<unsigned char,16> found{};
        return read(image+rva,found.data(),wanted.size())&&
               !std::memcmp(found.data(),wanted.data(),wanted.size());
    };
    // The game's own SteamIPCFailure opening path obtains the window manager
    // through GameData+824 -> +4, then checks its live open-window stack.
    return image&&match(profile.getElements,std::array<unsigned char,9>{0x8B,0x80,0x24,0x08,0,0,0x8B,0x48,4})&&
        match(profile.checkDepth,std::array<unsigned char,7>{0x83,0xB9,0x28,3,0,0,0})&&
        match(profile.compareDepth,std::array<unsigned char,6>{0x39,0xBD,0x28,3,0,0})&&
        match(profile.close,std::array<unsigned char,6>{0xFF,0x8E,0x28,3,0,0})&&
        // ZMercsMenuElements' native input command handler skips resetting
        // player input routes while this same window stack is nonempty.
        match(profile.dispatch,std::array<unsigned char,12>{0x8B,0x46,4,0x83,0xB8,0x28,3,0,0,0,0x7F,0x47});
}
template<class Read> State Observe(std::uintptr_t image,Read read,
                                   const Kl2NativeStartLayout::Layout& profile=Kl2NativeStartLayout::Standard) {
    State out;
    if(!Profile(image,read,profile.menu))return out;
    const auto word=[&](std::uintptr_t address,std::uint32_t& value){return read(address,&value,sizeof(value));};
    std::uint32_t data=0,vt=0,elements=0,manager=0,count=0;
    if(!word(image+profile.player.data,data)||!data||!word(data,vt)||vt!=image+profile.player.dataType||
       !word(data+0x824,elements)||!elements||!word(elements,vt)||vt!=image+profile.menu.elementsType||
       !word(elements+4,manager)||!manager||!word(manager,vt)||
       vt<image+0x710000||vt>=image+0x8D7000||
       !word(manager+0x328,count)||count>256)return out;
    // A GUI teardown/scene replacement cannot authorize input using pointers
    // captured before the replacement or a half-updated stack count.
    std::uint32_t current=0;
    if(!word(image+profile.player.data,current)||current!=data||
       !word(data+0x824,current)||current!=elements||
       !word(elements+4,current)||current!=manager||
       !word(manager+0x328,current)||current!=count)return out;
    out.valid=true;out.open=count!=0;out.depth=count;out.elements=elements;out.manager=manager;
    return out;
}
}
