#pragma once
#include <windows.h>
#include <array>
#include "native_original_view.hpp"

namespace NativeVirtualSlots {
struct Slot {void** address;void* original;void* replacement;};
inline bool Replace(const Slot& slot,bool install){
    return NativeOriginalView::PublishSlot(slot.address,slot.original,slot.replacement,install);
}
template<std::size_t N>bool Install(const std::array<Slot,N>& slots){
    // Validate the entire set before publishing any replacement. Callers
    // publish their original function pointers before entering this routine.
    for(const auto& slot:slots){
        void* actual=nullptr;SIZE_T bytes=0;
        if(!slot.address||!slot.original||!slot.replacement||
           !ReadProcessMemory(GetCurrentProcess(),slot.address,&actual,sizeof(actual),&bytes)||
           bytes!=sizeof(actual)||actual!=slot.original)return false;
    }
    std::size_t installed=0;
    for(;installed<N;++installed)if(!Replace(slots[installed],true))break;
    if(installed==N)return true;
    while(installed){--installed;Replace(slots[installed],false);}
    return false;
}
}
