#pragma once
#include "native_camera_math.hpp"
#include "kl2_native_start_layout.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include <cstdint>
#include <array>

// ActionMarkerDisplay (ObjectView / Y) visits both the dynamic vector and
// the inline mission records. Type 29 stores the actual firearm, not its
// selector id. Only the simulation consumes these addresses, within one tick.
namespace VrActionGunsKL2 {
namespace W=NativeWeaponKL2Ownership;
inline bool available=false;
template<class Reader> bool Sites(std::uint32_t base,Reader read){
    using namespace Kl2NativeStartLayout;
    constexpr unsigned char manager[]={0x8b,0x89,0xe0,0x15,0,0};
    constexpr unsigned char vector[]={0x8b,0x79,4};
    constexpr unsigned char start[]={0x8d,0x7c,2,0x14};
    constexpr unsigned char step[]={0x83,0x44,0x24,0x2c,0x68};
    constexpr unsigned char tag[]={0x83,0xf8,0x1d};
    constexpr unsigned char gun[]={0x8b,0x1f};
    constexpr unsigned char active[]={0x80,0x79,0x64,0};
    constexpr unsigned char owner[]={0x83,0x7a,0x5c,0};
    constexpr unsigned char size[]={0x8b,0x41,0x10,0xc3};
    return Pointer(read,0x50630a,base,W::kLocalGameDataRva)&&Bytes(read,0x50630e,manager)&&
        DirectCall(read,0x506314,0x55e8c0)&&Bytes(read,0x55e8c0,size)&&Bytes(read,0x505e3b,vector)&&
        Bytes(read,0x506393,start)&&Bytes(read,0x506914,step)&&Bytes(read,0x506485,tag)&&
        Bytes(read,0x50648e,gun)&&Bytes(read,0x299fc0,active)&&Bytes(read,0x299fd5,owner);
}
struct Record {
    std::uint32_t gun;
    NativeCameraMath::Vec3 position;
    std::uint32_t pad[3],type,unused[9],player,tail[7];
    std::uint8_t active,padding[3];
    bool Weapon()const{
        return active&&type==29&&gun&&(player==0||player==UINT32_MAX)&&NativeCameraMath::Finite(position);
    }
};
static_assert(sizeof(Record)==0x68&&offsetof(Record,active)==0x64&&offsetof(Record,player)==0x44);
struct Header {
    std::uint32_t first,last,capacity,count;
    bool Same(const Header& other)const{
        return first==other.first&&last==other.last&&count==other.count;
    }
};
struct Source {
    std::uintptr_t manager=0;
    Header head{};
    template<class Reader>bool Current(std::uintptr_t data,Reader read)const{
        std::uint32_t current=0;Header next{};
        return W::Read(data+0x15e0,current,read)&&manager==current&&
            W::Read(manager+4,next,read)&&head.Same(next);
    }
    template<class Reader,class Emit>void Visit(std::uintptr_t data,Reader read,Emit emit){
        if(!available||!W::Read(data+0x15e0,manager,read)||!manager||!W::Read(manager+4,head,read))return;
        const auto scan=[&](std::uintptr_t begin,unsigned count){
            if(!begin||!count||count>1024||!W::Address(begin,sizeof(Record)*count))return;
            Record block[16];
            for(unsigned i=0;i<count;i+=16){
                const unsigned n=count-i<16?count-i:16;
                const auto at=begin+i*sizeof(Record);
                if(!read(at,block,n*sizeof(Record)))break;
                for(unsigned j=0;j<n;++j)
                    if(block[j].Weapon())emit(at+j*sizeof(Record),block[j]);
            }
        };
        scan(manager+0x14,head.count);
        if(head.last>head.first&&(head.last-head.first)%sizeof(Record)==0)
            scan(head.first,(head.last-head.first)/sizeof(Record));
    }
    template<class Reader>bool Confirm(std::uintptr_t data,std::uintptr_t at,std::uintptr_t item,Reader read)const{
        Record live{};
        return at&&Current(data,read)&&W::Read(at,live,read)&&live.Weapon()&&live.gun==item;
    }
};
}
