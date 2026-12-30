#pragma once
#include <array>
#include <cstdint>
namespace NativeLegacyHudKL2 {
struct Entry {std::uint32_t vtable,draw,slot;};
// All are exact IDisplayInterface-derived HUD classes (init43AB00). Preserve
// checkpoint date/time and ZTextDisplay: its +8 draw renders the caption-only
// info controller+1088, populated by its subtitle controller+28. Keeping only
// the subtitle updates while blocking the parent draw hides native dialogue.
// SavingGameDisplay7BEA38 and optional VR crosshair/hand-HUD stay separate.
inline constexpr std::array<Entry,23> Entries{{
    {0x7BDBE4,0x2E5320,8},{0x7BDCC8,0x4BC500,8},{0x7BDD04,0x223480,8},
    {0x7BDD34,0x0895B0,8},{0x7BDD98,0x368C40,8},{0x7BDDC8,0x503830,8},
    {0x7BDE28,0x177E70,8},{0x7BDE64,0x149480,8},{0x7BDEA8,0x24AAD0,8},
    {0x7BDF6C,0x1E60F0,8},{0x7BDFA4,0x2BA110,8},{0x7BDFEC,0x41E090,8},
    {0x7BE024,0x3A75C0,8},{0x7BE068,0x409650,12},{0x7BE0B0,0x0F5C90,8},
    {0x7BE0E0,0x33FDD0,8},{0x7BE11C,0x4E89B0,8},{0x7BE800,0x0776B0,8},
    {0x7BE8F0,0x08F4B0,8},{0x7BE920,0x3546F0,8},{0x7BE950,0x4E2060,8},
    {0x7BE9D0,0x1D7E00,8},{0x7BE7B8,0x3B4470,12}
}};
inline bool Block(std::uint32_t vtable,bool scene){if(!scene||vtable==0x7BDBE4||vtable==0x7BE800)return false;for(const auto& e:Entries)if(e.vtable==vtable)return true;return false;}
inline constexpr bool StaticPanel(std::uint32_t vtable){
    switch(vtable){
    case 0x7BDCC8:case 0x7BDD04:case 0x7BDD34:case 0x7BDD98:case 0x7BDDC8:
    case 0x7BDE28:case 0x7BDE64:case 0x7BDEA8:case 0x7BDFEC:
    case 0x7BE11C:case 0x7BE8F0:case 0x7BE920:case 0x7BE9D0:return true;
    default:return false;
    }
}
inline bool Restored(std::uint32_t vtable,bool markers,bool tutorials){
    if(vtable==0x7BE0B0)return tutorials;
    // Restore the game's arcade announcement/intro/outro/player-list/time,
    // loot score and escape displays. Camera effects remain separate.
    if(!markers)return false;
    switch(vtable){
    case 0x7BDCC8:case 0x7BDD04:case 0x7BDD34:case 0x7BDD98:
    case 0x7BDDC8:case 0x7BDE28:case 0x7BDE64:case 0x7BDEA8:
    case 0x7BDF6C:case 0x7BDFA4:case 0x7BDFEC:case 0x7BE11C:
    case 0x7BE8F0:case 0x7BE920:case 0x7BE950:case 0x7BE9D0:return true;
    default:return false;
    }
}
}
