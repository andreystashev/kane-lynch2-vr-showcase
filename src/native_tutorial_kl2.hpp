#pragma once
#include <windows.h>
#include <array>
#include <atomic>
#include <memory>
#include <algorithm>
#include <cstring>
#include "native_virtual_slots.hpp"
#include "native_tutorial_kl2_text.hpp"
#include "vr_inventory_kl2.hpp"

namespace NativeTutorialKL2 {
using Options=NativeTutorialKL2Text::Options;
using Context=bool(*)(Options&);
using Lookup=const char*(__thiscall*)(void*,const char*,const char*,int);
inline std::uintptr_t image=0;inline Lookup original=nullptr;inline Context context=nullptr;
inline std::atomic<bool> installed{false};
inline std::atomic<std::uint64_t> candidates{0},adapted{0},rejected{0};
inline std::atomic<std::uint64_t> calls{0},enabledCalls{0},prefixes{0},ownerRejected{0};
inline std::atomic<unsigned> cached{0};
inline bool Read(std::uintptr_t at,void* output,std::size_t n){SIZE_T got=0;return at>=0x10000&&n&&n<=64&&at<=UINT32_MAX-n&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),output,n,&got)&&got==n;}
template<class Reader>bool Text(std::uintptr_t at,std::size_t limit,Reader read,std::string& output){
    if(at<0x10000||limit>2048||at>UINT32_MAX-limit)return false;std::string next;
    while(next.size()<limit){char bytes[32]{};auto n=(std::min)(sizeof bytes,limit-next.size());
        if(!read(at+next.size(),bytes,n)){n=1;if(!read(at+next.size(),bytes,n))return false;}
        for(std::size_t i=0;i<n;++i){if(!bytes[i]){output=std::move(next);return true;}next+=bytes[i];}
    }
    return false;
}
template<class Reader>bool Owned(std::uintptr_t module,std::uintptr_t self,Reader read){
    std::uint32_t global=0,manager=0,owner=0,vt=0,after=0;
    const auto word=[&](std::uintptr_t at,std::uint32_t& value){return at>=0x10000&&at<=UINT32_MAX-4&&read(at,&value,4);};
    return module&&word(module+0x9D2640,global)&&word(global+0xAC,manager)&&word(manager+0x94,owner)&&owner==self&&
        word(self,vt)&&vt==module+0x759FB0&&word(manager+0x94,after)&&after==owner;
}
struct Entry {std::string source,key,section,result;Options options;};
inline std::array<std::unique_ptr<Entry>,256> entries;
inline SRWLOCK cacheLock=SRWLOCK_INIT;
inline const char* Remember(std::string section,std::string key,std::string source,std::string result,Options options){
    // Returned addresses can be retained by native callers. Entries are never
    // overwritten or evicted during this process, including language changes.
    const auto same=[&](const auto& old){return old&&old->source==source&&old->key==key&&old->section==section&&old->options==options;};
    AcquireSRWLockShared(&cacheLock);const char* hit=nullptr;for(const auto& old:entries)if(same(old)){hit=old->result.c_str();break;}ReleaseSRWLockShared(&cacheLock);if(hit)return hit;
    auto entry=std::make_unique<Entry>(Entry{std::move(source),std::move(key),std::move(section),std::move(result),options});
    AcquireSRWLockExclusive(&cacheLock);const char* answer=nullptr;
    for(const auto& old:entries)if(old&&old->source==entry->source&&old->key==entry->key&&old->section==entry->section&&
        old->options==options){answer=old->result.c_str();break;}
    if(!answer)for(auto& slot:entries)if(!slot){slot=std::move(entry);answer=slot->result.c_str();++cached;break;}
    ReleaseSRWLockExclusive(&cacheLock);return answer;
}
inline const char* __fastcall LookupHook(void* self,void*,const char* section,const char* key,int player){
    const char* native=original(self,section,key,player);const auto error=GetLastError();const char* result=native;++calls;
    try{
        Options options;
        if(native&&installed&&context&&context(options)){
            ++enabledCalls;
            // Most native lookups are menus/dialogue. Reject their key prefixes
            // before copying a section or localized body.
            char prefix[4]{},path[4]{};const bool keyReadable=Read(reinterpret_cast<std::uintptr_t>(key),prefix,sizeof prefix);
            const auto pathPrefix=[](const char* value){return (value[0]=='L'&&value[1]>='0'&&value[1]<='9'&&value[2]>='0'&&value[2]<='9')||!std::memcmp(value,"AllL",4)||!std::memcmp(value,"Scen",4);};
            const bool interfaceSection=Read(reinterpret_cast<std::uintptr_t>(section),path,sizeof path)&&!std::memcmp(path,"AllL",4);
            const bool combined=keyReadable&&!prefix[0]&&Read(reinterpret_cast<std::uintptr_t>(section),path,sizeof path)&&pathPrefix(path);
            if(interfaceSection||combined||(keyReadable&&(pathPrefix(prefix)||!std::memcmp(prefix,"Tuto",4)))){
                ++prefixes;if(!Owned(image,reinterpret_cast<std::uintptr_t>(self),Read)){++ownerRejected;SetLastError(error);return native;}
                std::string s,k,text,changed;
                if(Text(reinterpret_cast<std::uintptr_t>(key),129,Read,k)&&Text(reinterpret_cast<std::uintptr_t>(section),289,Read,s)){
                    NativeTutorialKL2Text::NormalizePath(s,k);
                    if(!NativeTutorialKL2Text::Tutorial(s,k)&&s!="AllLevels/Interface"&&s!="AllLevels/Interface/UseActions"){SetLastError(error);return native;}
                    ++candidates;
                    options.physicalInventory=VrInventoryKL2::Enabled();
                    if(Text(reinterpret_cast<std::uintptr_t>(native),2048,Read,text)&&NativeTutorialKL2Text::Adapt(s,k,text,options,changed)&&Owned(image,reinterpret_cast<std::uintptr_t>(self),Read)){
                        if(const auto* saved=Remember(std::move(s),std::move(k),std::move(text),std::move(changed),options)){result=saved;++adapted;}else ++rejected;
                    }else ++rejected;
                }
            }
        }
    }catch(...){++rejected;}
    SetLastError(error);return result;
}
template<class Reader>bool Profile(std::uintptr_t module,Reader read){
    const auto match=[&](std::uintptr_t rva,const auto& wanted){unsigned char bytes[32]{};return read(module+rva,bytes,sizeof wanted)&&!std::memcmp(bytes,wanted,sizeof wanted);};
    const unsigned char entry[]={0x81,0xEC,0xD4,0,0,0,0xA1,0xE0,0x9E,0xD4,0};
    const unsigned char tail[]={0x81,0xC4,0xD4,0,0,0,0xC2,0x0C,0};
    const unsigned char constructor[]={0xC7,0,0xB0,0x9F,0xB5,0};
    std::uint32_t method=0;
    return module&&match(0x99D0,entry)&&match(0x9BC6,tail)&&match(0x46CD6D,constructor)&&
        read(module+0x759FB0,&method,4)&&method==module+0x99D0;
}
inline bool Install(std::uintptr_t module,Context gate,void(*log)(const char*)){
    if(installed)return true;if(!gate||!Profile(module,Read))return false;
    image=module;context=gate;original=reinterpret_cast<Lookup>(module+0x99D0);
    const std::array<NativeVirtualSlots::Slot,1> slots{{{reinterpret_cast<void**>(module+0x759FB0),reinterpret_cast<void*>(original),reinterpret_cast<void*>(&LookupHook)}}};
    if(!NativeVirtualSlots::Install(slots))return false;installed=true;
    if(log)log("KL2 tutorial text: qualified localization lookup slot; named tutorial tokens only, original language/prose and contextual actions retained.");return true;
}
template<class Reader>bool WeaponHint(std::uintptr_t module,std::uintptr_t display,std::uintptr_t player,Reader read,std::string& output){
    const auto word=[&](std::uintptr_t at,std::uint32_t& value){return at>=0x10000&&at<=UINT32_MAX-4&&read(at,&value,4);};
    std::uint32_t vt=0,owner=0,font=0,block=0,method=0,after=0;unsigned char visible=0;
    if(!module||!player||!word(display,vt)||vt!=module+0x7BE738||!word(display+0x10,owner)||owner!=player||
       !read(display+0x9C0,&visible,1)||visible!=1||!word(display+0x9E4,font)||!word(font,vt)||
       (vt!=module+0x7AB45C&&vt!=module+0x7AC554&&vt!=module+0x7AD6BC)||
       !word(std::uintptr_t(vt)+0x244,method)||method!=module+0x496E50||!word(font+0xA4,block)||!block)return false;
    std::string text;
    if(!Text(std::uintptr_t(block)+12,1024,read,text)||text.empty()||!NativeTutorialKL2Text::Utf8(text)||text.find_first_of("{}")!=text.npos||
       !word(font+0xA4,after)||after!=block||!word(display+0x9E4,after)||after!=font||
       !read(display+0x9C0,&visible,1)||visible!=1||!word(display+0x10,after)||after!=player)return false;
    output=std::move(text);return true;
}
}
