#pragma once
#include "native_camera_math.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include <array>
#include <cstdint>
#include <cstring>

// Private, simulation-thread-only bridge to the exact native ZParticle effect
// used by FF Fire's cartridge branch. This emits the game's spent-case asset;
// it does not create a live bullet, invoke Fire or modify any ammunition.
namespace NativeReloadCartridgeKL2 {
using namespace NativeCameraMath;
namespace Own=NativeWeaponKL2Ownership;
constexpr std::uint32_t ResolverRva=0x4CCDE0,EmitterRva=0x385670,EmitterVtableRva=0x79E20C;
struct Input {
    std::uintptr_t player=0,item=0;unsigned nativeSide=1,eventSerial=0;
    std::uint32_t scene=0,reference=UINT32_MAX,tick=0,now=0;
    float unitsPerMetre=100;Vec3 position{},velocity{};
    // Native callee stores the low byte as particle flags. Zero requests an
    // ordinary world particle; no actor attachment/ref-count pointer is used.
    std::uint8_t flags=0;
};
struct Packet {std::uintptr_t emitter=0;unsigned asset=0;Vec3 position{},velocity{};std::uint32_t clock=0,flags=0;};
using NativeEmitter=void(__thiscall*)(void*,std::uint32_t,const Vec3*,const Vec3*,std::uint32_t,std::uint32_t,std::uintptr_t,std::uintptr_t,float,float);
inline void Dispatch(const Packet& packet,std::uintptr_t method){
    reinterpret_cast<NativeEmitter>(method)(reinterpret_cast<void*>(packet.emitter),packet.asset,&packet.position,&packet.velocity,packet.clock,packet.flags,0,0,-1.f,-1.f);
}
template<class Reader> bool Equal(std::uintptr_t at,const void* expected,std::size_t size,Reader read){
    if(!Own::Address(at,size)||size>128)return false;std::array<unsigned char,128> bytes{};
    return read(at,bytes.data(),size)&&!std::memcmp(bytes.data(),expected,size);
}
template<class Reader> bool Profile(std::uintptr_t image,Reader read){
    if(!Own::Address(image,0xA0FF94))return false;
    const auto value=[&](std::uintptr_t at,std::uint32_t expected){std::uint32_t actual=0;return Own::Read(at,actual,read)&&actual==expected;};
    // Resolver: __cdecl(handle), delegates to generation-checked registry then
    // returns its resource+60. The native emitter is not a weapon vtable.
    const unsigned char resolver[]={0x8B,0x44,0x24,0x04,0x8B,0x0D,0,0,0,0,0x50,0xE8,0,0xA2,0xEC,0xFF,0xC3};
    auto resolve=std::array<unsigned char,sizeof(resolver)>{};std::memcpy(resolve.data(),resolver,sizeof(resolver));
    const auto registry=std::uint32_t(image+0xA0FF90);std::memcpy(resolve.data()+6,&registry,4);
    const unsigned char resource[]={0x8B,0x44,0x24,0x04,0x50,0xE8,0x86,0x38,0xC7,0xFF,0x85,0xC0,0x74,0x06,0x8B,0x40,0x60,0xC2,0x04,0,0x33,0xC0,0xC2,0x04,0};
    const unsigned char generation[]={0x8B,0x44,0x24,0x04,0xA9,0,0,0,0x40,0x74,0x15,0x8B,0x49,0x0C,0xC1,0xE8,0x07,0x25,0xFF,0xFF,0x7F,0,0x0F,0xAF,0x41,0x04,0x03,0x41,0x0C,0xC2,0x04,0,0x85,0xC0,0x74,0x27,0x8B,0x49,0x0C,0x48,0x83,0xF8,0xFF,0x74,0x1E,0x56,0x8B,0x71,0x08,0x33,0xD2,0xF7,0xF6,0x8B,0x71,0x10,0x66,0x39,0x04,0x56};
    const unsigned char emitterHead[]={0xD9,0xE8,0x83,0xEC,0x14,0x53,0x55,0x56,0x8B,0xE9,0x8B,0xB4,0xC5,0x0C,0x02,0,0,0x57,0x8D,0xBC,0xC5,0x10,0x02,0,0};
    const unsigned char emitterReturns[]={0x5F,0x5E,0x5D,0x5B,0x83,0xC4,0x14,0xC2,0x24,0,0x33,0xC0,0x88,0x47,0x34,0x5F,0x5E,0x5D,0x5B,0x83,0xC4,0x14,0xC2,0x24,0,0x5F,0xDD,0xD9,0x5E,0xDD,0xD8,0x5D,0x5B,0x83,0xC4,0x14,0xC2,0x24,0};
    const unsigned char ctor[]={0x68,0,0x19,0,0,0x66,0x89,0x86,0x18,0x1B,0,0,0x8D,0x86,0x14,0x02,0,0,0x53,0x50};
    const unsigned char baseCaller[]={0x83,0xBE,0x18,0x01,0,0,0,0x8B,0x44,0x24,0x48,0x8B,0x80,0xA8,0x01,0,0};
    const unsigned char call[]={0xD9,0x05,0,0,0,0,0x8B,0x4C,0x24,0x58,0x8B,0x15,0,0,0,0,0x83,0xEC,0x08,0xD9,0x54,0x24,0x04,0xD9,0x1C,0x24,0x6A,0,0x6A,0,0x51,0x51,0x8B,0x4A,0x48,0x8B,0xC4,0x89,0x08,0x8B,0x13,0x8B,0x92,0xE0,0x01,0,0,0x8D,0x44,0x24,0x58,0x50,0x8B,0x86,0x18,0x01,0,0,0x8D,0x8C,0x24,0x8C,0,0,0,0x51,0x50,0x8B,0xCB,0xFF,0xD2};
    auto site=std::array<unsigned char,sizeof(call)>{};std::memcpy(site.data(),call,sizeof(call));
    const auto minusOne=std::uint32_t(image+0x73E980),clock=std::uint32_t(image+0x9D2640);
    std::memcpy(site.data()+2,&minusOne,4);std::memcpy(site.data()+12,&clock,4);
    return Equal(image+ResolverRva,resolve.data(),resolve.size(),read)&&Equal(image+0x396FF0,resource,sizeof(resource),read)&&Equal(image+0xA880,generation,sizeof(generation),read)&&
        value(image+EmitterVtableRva+0x1E0,std::uint32_t(image+EmitterRva))&&
        value(image+EmitterRva,0x0424448B)&&value(image+EmitterRva+6,std::uint32_t(image+0x759200))&&
        Equal(image+EmitterRva+10,emitterHead,sizeof(emitterHead),read)&&Equal(image+0x385B49,emitterReturns,sizeof(emitterReturns),read)&&
        Equal(image+0x416F58,ctor,sizeof(ctor),read)&&value(image+0x416F08,std::uint32_t(image+EmitterVtableRva))&&
        Equal(image+0xCC98B,site.data(),site.size(),read)&&Equal(image+0x3560A5,baseCaller,sizeof(baseCaller),read)&&value(image+0x73E980,0xBF800000u);
}
struct State {
    std::uintptr_t image=0,player=0,item=0;std::uint32_t scene=0,reference=UINT32_MAX;unsigned lastSerial=0;
    template<class Reader> bool Initialize(std::uintptr_t module,Reader read){*this={};if(!Profile(module,read))return false;image=module;return true;}
    template<class Reader,class Fresh,class Resolve,class Spawn> bool EmitAcceptedRound(const Input& in,Reader read,Fresh fresh,Resolve resolve,Spawn spawn){
        if(!image||!in.player||!in.item||in.nativeSide>1||!in.eventSerial||!in.scene||in.reference==UINT32_MAX||in.now-in.tick>150||
           !std::isfinite(in.unitsPerMetre)||in.unitsPerMetre<1||in.unitsPerMetre>1000||!Finite(in.position)||!Finite(in.velocity)||
           Dot(in.velocity,in.velocity)>100.f*in.unitsPerMetre*in.unitsPerMetre||!fresh()||
           !Own::HeldBy(image,in.player,in.item,in.nativeSide,read))return false;
        std::uintptr_t current=0;if(!Own::CurrentPlayer(image,read,current)||current!=in.player)return false;
        if(player==in.player&&item==in.item&&scene==in.scene&&reference==in.reference&&in.eventSerial<=lastSerial)return false;
        std::uint32_t weaponVt=0,asset=0,handle=0;
        if(!Own::Read(in.item,weaponVt,read)||(weaponVt!=image+Own::kBaseWeaponVtableRva&&weaponVt!=image+Own::kFFWeaponVtableRva)||
           !Own::Read(in.item+0x118,asset,read)||!asset||asset>800||!Own::Read(in.item+0x10C,handle,read)||!handle)return false;
        // The only preparatory native call resolves a handle through the exact
        // game's generation table. No item/template/bone query or update runs.
        if(!fresh())return false;const auto emitter=resolve(handle);std::uint32_t vt=0,method=0,definition=0,pool=0,free=0,bucket=0;
        std::array<unsigned char,0x138> effect{};
        if(!Own::Read(emitter,vt,read)||vt!=image+EmitterVtableRva||!Own::Read(std::uintptr_t(vt)+0x1E0,method,read)||method!=image+EmitterRva||
           !Own::Read(emitter+asset*8+0x20C,definition,read)||!definition||!Own::Address(definition,effect.size())||!read(definition,effect.data(),effect.size())||
           !Own::Read(emitter+asset*8+0x210,bucket,read)||bucket>64||!Own::Read(emitter+0x1B14,pool,read)||!pool||
           !Own::Read(std::uintptr_t(pool)+0x41900,free,read)||free>64)return false;
        std::uint32_t sameAsset=0,sameHandle=0,sameVt=0;
        if(!fresh()||!Own::CurrentPlayer(image,read,current)||current!=in.player||!Own::HeldBy(image,in.player,in.item,in.nativeSide,read)||!Own::Read(in.item+0x118,sameAsset,read)||sameAsset!=asset||
           !Own::Read(in.item+0x10C,sameHandle,read)||sameHandle!=handle||!Own::Read(emitter,sameVt,read)||sameVt!=vt)return false;
        std::uint32_t game=0,clock=0;if(!Own::Read(image+0x9D2640,game,read)||!game||!Own::Read(std::uintptr_t(game)+0x48,clock,read)||!fresh())return false;
        Packet packet{emitter,asset,in.position,in.velocity,clock,in.flags};
        // Record before dispatch so a reentrant callback cannot emit twice.
        player=in.player;item=in.item;scene=in.scene;reference=in.reference;lastSerial=in.eventSerial;spawn(packet);return true;
    }
    template<class Reader,class Fresh> bool EmitAcceptedRound(const Input& in,Reader read,Fresh fresh){
        static_assert(sizeof(void*)==4,"KL2 cartridge emission is x86 only");
        using Resolver=std::uintptr_t(__cdecl*)(std::uint32_t);
        return EmitAcceptedRound(in,read,fresh,[&](std::uint32_t handle){return reinterpret_cast<Resolver>(image+ResolverRva)(handle);},
            [&](const Packet& packet){Dispatch(packet,image+EmitterRva);});
    }
};
}
