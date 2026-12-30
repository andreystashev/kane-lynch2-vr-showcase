#pragma once
#include "kl2_native_start_layout.hpp"
#include <array>
#include <cstdint>
#include <cstring>
// The loader sequence owns a separate screen outside the GUI window stack.
// Read-only global state, independently qualified against its native lifetime.
namespace NativeLoadingKL2 {
struct State {bool valid=false,active=false,resourcesComplete=false;};
template<class Read> bool Profile(std::uintptr_t image,Read read,std::uintptr_t ownedBegin=0,
                                  const Kl2NativeStartLayout::Loading& profile=Kl2NativeStartLayout::Standard.loading){
    const auto store=[&](std::uint32_t rva,std::uint32_t flag,unsigned char value){
        std::array<unsigned char,7> bytes{};
        if(!read(image+rva,bytes.data(),bytes.size())||bytes[0]!=0xc6||bytes[1]!=5||bytes[6]!=value)return false;
        std::uint32_t address=0;std::memcpy(&address,bytes.data()+2,sizeof(address));
        return address==image+flag;
    };
    std::uint32_t begin=0,end=0;
    return image&&
        store(profile.setActive,profile.state,1)&&store(profile.setComplete,profile.state+2,1)&&
        store(profile.clear,profile.state,0)&&store(profile.clear+7,profile.state+2,0)&&
        read(image+profile.beginSlot,&begin,4)&&(begin==image+profile.begin||(ownedBegin&&begin==ownedBegin))&&
        read(image+profile.endSlot,&end,4)&&end==image+profile.end;
}
template<class Read> State Observe(std::uintptr_t image,Read read,std::uintptr_t ownedBegin=0,
                                   const Kl2NativeStartLayout::Loading& profile=Kl2NativeStartLayout::Standard.loading){
    State result;if(!Profile(image,read,ownedBegin,profile))return result;
    std::array<unsigned char,3> first{},last{};
    if(!read(image+profile.state,first.data(),first.size())||
       !read(image+profile.state,last.data(),last.size())||first!=last||
       first[0]>1||first[1]>1||first[2]>1)return result;
    result.valid=true;result.active=first[0]!=0;result.resourcesComplete=first[2]!=0;return result;
}
}
