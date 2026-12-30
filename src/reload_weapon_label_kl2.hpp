#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include <cstring>

// Read-only native material NAME. Caller first qualifies the owned draw.
// Native1D63D0 ->456A60 ->4E7370 passes the NAME instance as the FIRST layer
// argument. At packet draw state+14 instead contains the child mesh packet.
// NAME factory338C9A passes its string to181A00, stored at instance+4.
namespace ReloadWeaponLabelKL2 {
namespace O=NativeWeaponKL2Ownership;
struct Label {char text[192]{};};
enum class Stage : unsigned {State,Instance,Vtable,Name,Bytes,Prefix,Ready};
struct Trace {Stage stage=Stage::State;std::uintptr_t state=0,instance=0;std::uint32_t vtable=0,name=0;char raw[193]{};};
inline const char* StageName(Stage stage){constexpr const char* names[]={"state","instance","vtable","name","bytes","prefix","ready"};return unsigned(stage)<sizeof(names)/sizeof(names[0])?names[unsigned(stage)]:"unknown";}

template<class Reader> bool CaptureInstance(std::uintptr_t image,std::uintptr_t instance,Reader read,Label& output,Trace* diagnostic=nullptr){
    Trace local;auto& trace=diagnostic?*diagnostic:local;trace={};trace.instance=instance;trace.stage=Stage::Instance;
    if(!O::Read(instance,trace.vtable,read))return false;
    trace.stage=Stage::Vtable;if(trace.vtable!=image+0x797A84)return false;
    trace.stage=Stage::Name;if(!O::Read(instance+4,trace.name,read)||!trace.name)return false;
    Label next;trace.stage=Stage::Bytes;
    for(unsigned i=0;i<sizeof(next.text);++i){char c=0;if(!O::Read(std::uintptr_t(trace.name)+i,c,read))return false;
        if(!c){
            trace.stage=Stage::Prefix;if(i<=8||std::strncmp(next.text,"Weapons/",8))return false;
            trace.stage=Stage::Ready;output=next;return true;
        }
        const auto byte=static_cast<unsigned char>(c);trace.raw[i]=byte>=32&&byte<=126?c:'?';
        if(byte<32||byte>126)return false;next.text[i]=c;
    }
    return false;
}
// Compatibility reader only for a state independently known to hold a NAME
// instance at+14. Packet-draw states no longer satisfy that contract.
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t state,Reader read,Label& output,Trace* diagnostic=nullptr){
    Trace trace;trace.state=state;std::uint32_t instance=0;
    if(!O::Read(state+0x14,instance,read)){if(diagnostic)*diagnostic=trace;return false;}
    const bool result=CaptureInstance(image,instance,read,output,&trace);trace.state=state;if(diagnostic)*diagnostic=trace;return result;
}
}
