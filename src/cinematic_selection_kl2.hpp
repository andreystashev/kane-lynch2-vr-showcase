#pragma once
#include "native_cinematic_kl2_math.hpp"
#include <string_view>
#include <cstdint>
namespace CinematicSelectionKL2 {
using NativeCinematicKL2Math::Owner;
// Cutscene archives referenced by Locations/*/*_Main.zip, excluding movies.
inline constexpr const char* Names[]={
    "L00_Intro_Apartment",
    "L00_Intro_Torture",
    "L01_Brady",
    "L01_Intro_Shanghai",
    "L01_Outro_Suicide",
    "L02_Garage_Door",
    "L02_Intro_Glazer",
    "L02_Intro_Glazer_Part_B",
    "L02_Outro_Act_01",
    "L02_Outro_Act_02",
    "L03_Hsing_Part_01",
    "L03_Hsing_Part_02",
    "L03_Hsing_Part_03",
    "L03_Intro_Sweatshop",
    "L03_Intro_Sweatshop_Act_02",
    "L03_Outro_Argue",
    "L04_Restaurant",
    "L05_Apartment",
    "L05_Lynch_Freaks",
    "L05_Standoff",
    "L06_Dumpster",
    "L06_Kill_Hsing",
    "L06_Peptalk",
    "L06_Walk_To_Torture",
    "L07_Glazer_Dies_Act_01",
    "L07_Glazer_Dies_Act_02",
    "L07_Intro_Drydock",
    "L08_Caught",
    "L09_Crash",
    "L09_Hijack",
    "L10_Elevator_Crash",
    "L10_The_End",
    "L10_Wrecked",
    "L11_Outro",
};
constexpr unsigned Unknown=sizeof(Names)/sizeof(Names[0]);
inline unsigned Match(std::string_view name){
    if(name.size()>4&&name.substr(name.size()-4)==".zip")name.remove_suffix(4);
    const auto p=name.find_last_of("/\\");
    if(p!=name.npos)name.remove_prefix(p+1);
    for(unsigned i=0;i<Unknown;++i)if(name==Names[i])return i;
    return Unknown;
}
// Retail builds may omit authored names. Only accept exact archive/node
// names on the live camera ancestry. Never guess from a scene's order.
template<class Reader> unsigned Identify(const Owner& owner,Reader read){
    std::uint32_t node=owner.geometry;
    const auto inspect=[&](std::uint32_t addr,unsigned count){
        std::uint32_t fields[16]{};
        if(addr<0x10000||addr>UINT32_MAX-64||!read(addr,fields,4*count))return Unknown;
        for(unsigned i=0;i<count;++i){
            const auto p=fields[i];
            char data[64]{};
            if(p<0x10000||p>UINT32_MAX-64||!read(p,data,64))continue;
            unsigned size=0;while(size<64&&data[size])++size;
            if(size>=5&&size<64){
                const auto id=Match({data,size});
                if(id!=Unknown)return id;
            }
        }
        return Unknown;
    };
    for(int depth=0;depth<5&&node>=0x10000&&node<UINT32_MAX-128;++depth){
        std::uint32_t parent=0,entity=0;
        if(!read(node+0x50,&parent,4)||!read(node+0x60,&entity,4))break;
        if(!depth&&entity!=owner.camera)return Unknown;
        for(auto id:{inspect(node+0x30,8),inspect(node+0x64,6),
                     entity>=0x10000&&entity<UINT32_MAX-64?inspect(entity+8,7):Unknown})
            if(id!=Unknown)return id;
        if(node==parent)break;
        node=parent;
    }
    return Unknown;
}
struct Selection {
    Owner last{};
    std::uint32_t tick=0;
    unsigned index=Unknown;
    bool enabled=true,pressed=false;
    template<class Reader> bool Update(Owner owner,std::uint32_t now,bool key,const bool* options,Reader read){
        if(last.script!=owner.script||last.camera!=owner.camera||last.geometry!=owner.geometry||now-tick>250){
            index=Identify(owner,read);
            enabled=options[index];
            pressed=key;
        }
        if(key&&!pressed)enabled=!enabled;
        pressed=key;last=owner;tick=now;
        return enabled;
    }
};
}
