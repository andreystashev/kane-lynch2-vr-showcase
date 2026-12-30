#pragma once
#include <cstdint>
#include <cstring>
namespace NativeRecoveryKL2 {
constexpr std::uint32_t Commit=0x150E5A;
constexpr std::uint32_t Execute=0x07CE3D,AfterExecute=0x07CE42;
template<class Read>bool WoundedProfile(std::uintptr_t image,Read read){
    // Native wounded action selector reads the local actor's recovery record
    // and registers GetUp/GetUpInCover in input family 5.
    constexpr unsigned char state[]={0x8B,0x86,0x48,0x29,0,0,0x8A,0x40,0x2C,0x84,0xC0,0x74,0x40};
    constexpr unsigned char family[]={0x6A,0x05,0x8B,0xCE,0x83,0xC2,0x0C,0x8B,0xC2,0x50,0xE8};
    unsigned char a[sizeof state],b[sizeof family];
    return read(image+0x150661,a,sizeof a)&&!std::memcmp(a,state,sizeof a)&&
        read(image+0x15069F,b,sizeof b)&&!std::memcmp(b,family,sizeof b);
}
template<class Read>bool Wounded(std::uintptr_t player,Read read,std::uintptr_t expected=0){
    std::uint32_t record=0,after=0;std::uint8_t active=0;
    return player&&read(player+0x2948,&record,sizeof record)&&(!expected||expected==record)&&record>=0x10000&&record<=UINT32_MAX-0x2d&&
        read(record+0x2c,&active,sizeof active)&&active&&read(player+0x2948,&after,sizeof after)&&after==record;
}
inline unsigned Action(unsigned id,unsigned family,bool owned,bool directVault){
    return owned&&directVault&&id==13&&family==5?12:id;
}
enum Route {Original,Ordinary,Requested};
inline Route Execution(unsigned action,unsigned committed,unsigned family,bool owned,bool requested){
    if(!owned||(action!=12&&action!=13))return Original;
    return requested&&committed==12&&family==5?Requested:Ordinary;
}
template<class Read>bool ExecuteProfile(std::uintptr_t image,Read read){
    // The wounded animation controller derives a second action from BL,
    // calls the family predicate, and uses BL again for the cover animation.
    constexpr unsigned char execute[]={0x8B,0x0E,0x33,0xC0,0x84,0xDB,0x0F,0x95,0xC0,0xC6,0x46,0x2C,0x01,
        0x83,0xC0,0x0C,0x50,0xE8,0xAE,0xDA,0x08,0x00,0x84,0xC0,0x75,0x05,0x38,0x46,0x29,0x74,0x0B};
    const unsigned char predicate[]={0x8B,0x91,0x04,0x0D,0,0,0x32,0xC0,0x83,0xFA,0x07};
    const unsigned char animation[]={0x84,0xDB,0x74,0x2F,0x8B,0x0E,0x6A,0x01,0xC6,0x46,0x20,0x01};
    unsigned char a[sizeof execute],b[sizeof predicate],c[sizeof animation];
    return read(image+Execute-17,a,sizeof a)&&!std::memcmp(a,execute,sizeof a)&&
        read(image+0x10A8F0,b,sizeof b)&&!std::memcmp(b,predicate,sizeof b)&&
        read(image+0x07CEBA,c,sizeof c)&&!std::memcmp(c,animation,sizeof c);
}
template<class Read>bool Profile(std::uintptr_t image,Read read){
    // Native selection is complete here. EAX carries the winning ID, EDX the
    // input family and ESI the local player, just before publication to CFC.
    constexpr unsigned char selected[]={0x8B,0x86,0,0x0D,0,0};
    constexpr unsigned char commit[]={0x8B,0x96,0x08,0x0D,0,0,0x89,0x86,0xFC,0x0C,0,0,0x8B,0x86,0x20,0x0D,0,0};
    unsigned char a[sizeof selected],b[sizeof commit];return read(image+0x150E3C,a,sizeof a)&&!std::memcmp(a,selected,sizeof a)&&
        read(image+Commit-6,b,sizeof b)&&!std::memcmp(b,commit,sizeof b);
}
}
