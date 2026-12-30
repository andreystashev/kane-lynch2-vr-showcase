#pragma once
#include "native_weapon_kl2_ownership.hpp"

namespace NativeReloadKL2Profile {
namespace Layout=Kl2NativeStartLayout;

template<class Read>
bool ActionSites(const Read& read,std::uint32_t base,const Layout::Reload& p){
    constexpr unsigned char start[]={0x83,0xec,0x10,0x53,0x55,0x56,0x8b,0xf1,0x8b,0x4e,0x0c};
    constexpr unsigned char update[]={0x83,0xec,8,0x53,0x56,0x8b,0xf1,0x80,0x7e,0x51,0};
    constexpr unsigned char end[]={0x53,0x56,0x8b,0xf1,0x8b,0x4e,0x0c,0x8b,1,0x8b,0x50,8};
    return Layout::Bytes(read,p.start,start)&&Layout::Bytes(read,p.update,update)&&Layout::Bytes(read,p.end,end)&&
        Layout::Pointer(read,p.actionType+8,base,p.start)&&Layout::Pointer(read,p.actionType+0x10,base,p.update)&&
        Layout::Pointer(read,p.actionType+0x14,base,p.end);
}

template<class Read>
bool AmmoSlots(std::uintptr_t base,std::uint32_t table,const Read& read,const Layout::Layout& profile){
    namespace W=NativeWeaponKL2Ownership;
    const bool friendly=table==base+profile.weapon.friendlyType;
    if(!friendly&&table!=base+profile.weapon.baseType)return false;
    const auto& p=profile.reload;
    std::uint32_t getter=0,setter=0,capacity=0,reserve=0;
    return W::Read(table+0x2FC,getter,read)&&getter==base+p.getCount&&
        W::Read(table+0x300,setter,read)&&setter==base+(friendly?p.setFriendlyCount:p.setCount)&&
        W::Read(table+0x304,capacity,read)&&capacity==base+p.capacity&&
        W::Read(table+0x308,reserve,read)&&reserve==base+(friendly?p.setFriendlyReserve:p.setReserve);
}
template<class Read>
bool AmmoSites(const Read& read,std::uint32_t base,const Layout::Layout& profile){
    const auto& p=profile.reload;
    constexpr unsigned char get[]={0x8b,0x81,0xdc,0,0,0,0x35,0xeb,0xbe,0xeb,0xbe,0xc3};
    constexpr unsigned char set[]={0x8b,0x44,0x24,4,0x35,0xeb,0xbe,0xeb,0xbe,0x89,0x81,0xdc,0,0,0,0xc2,4,0};
    constexpr unsigned char reserve[]={0x8b,0x44,0x24,4,0x35,0xeb,0xbe,0xeb,0xbe,0x89,0x81,0xe0,0,0,0,0xc2,4,0};
    constexpr unsigned char capacity[]={0x56,0x8b,0xf1,0x83,0x7e,0x54,0,0x75,5,0x83,0xc8,0xff};
    const auto absolute=[&](std::uintptr_t at,void* out,std::size_t bytes){
        return at>=base&&read(static_cast<std::uint32_t>(at-base),out,bytes);
    };
    return Layout::Bytes(read,p.getCount,get)&&Layout::Bytes(read,p.setCount,set)&&
        Layout::Bytes(read,p.setReserve,reserve)&&Layout::Bytes(read,p.capacity,capacity)&&
        AmmoSlots(base,base+profile.weapon.baseType,absolute,profile)&&
        AmmoSlots(base,base+profile.weapon.friendlyType,absolute,profile);
}

template<class Read>
bool DescriptorSites(const Read& read,std::uint32_t base,const Layout::ReloadRender& p){
    unsigned char descriptor[]={0x8b,0x44,0x24,4,0x85,0xc0,0x79,7,0x25,0xff,0xff,0xff,0x7f,0xeb,7,0x8b,4,0x85,
        0,0,0,0,0x66,0x83,0x78,2,7,0x74,5,0x33,0xc0,0xc2,4,0,0xf6,0x40,0x0c,1,0x74,0xf5,0x8b,0x40,0x10,0x8b,0x0c,0x85,
        0,0,0,0,0x8b,0x51,4,0x8b,4,0x95,0,0,0,0,0xc2,4,0};
    const std::uint32_t pool=base+p.descriptorPool;
    for(unsigned offset:{18u,46u,56u})std::memcpy(descriptor+offset,&pool,sizeof(pool));
    return Layout::Bytes(read,p.descriptor,descriptor);
}

template<class Read>
bool RenderSites(const Read& read,std::uint32_t base,const Layout::Layout& profile){
    const auto& p=profile.reloadRender;
    constexpr unsigned char standard[]={0x51,0x8b,0x44,0x24,8,0x53,0x8b,0x1d};
    constexpr unsigned char old[]={0x51,0x55,0x8b,0xe9,0x56,0x8b,0x75,4,0x83,0x7e,0x38,0};
    constexpr unsigned char layer[]={0x8b,0x41,0x0c,0x8b,0x48,0x14,0x8b,0x54,0x24,0x0c};
    constexpr unsigned char fallback[]={0x56,0x8b,0x74,0x24,8,0x56,0xe8};
    constexpr unsigned char world[]={0x53,0x8b,0xd9,0x56,0x8b,0x74,0x24,0x0c,0x57,0x8d,0x93,0x9c,0,0,0};
    return Layout::Bytes(read,p.packetDraw[0],standard)&&Layout::Pointer(read,p.packetDraw[0]+sizeof(standard),base,p.renderGlobal)&&
        Layout::Bytes(read,p.packetDraw[1],old)&&Layout::Bytes(read,p.layerApply,layer)&&
        Layout::Bytes(read,p.fallback,fallback)&&Layout::Bytes(read,profile.camera.bindWorld,world)&&
        Layout::Pointer(read,p.packetTypes[0]+4,base,p.packetDraw[0])&&
        Layout::Pointer(read,p.packetTypes[1]+4,base,p.packetDraw[1])&&
        Layout::Pointer(read,p.layerType+4,base,p.layerApply);
}
}
