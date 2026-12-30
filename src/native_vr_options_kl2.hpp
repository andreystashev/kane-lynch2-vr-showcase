#pragma once
#include "vr_options_kl2.hpp"
#include <atomic>
#include <cstring>
#include <windows.h>
#include "MinHook.h"

namespace Kl2VrOptions {
using Parser=bool(__thiscall*)(void*,char*,unsigned,bool);
using Get=int(__thiscall*)(void*);
using Set=void(__thiscall*)(void*,int);
inline Parser parse;
inline Get get;
inline Set set;
inline std::wstring profile;
inline std::uintptr_t image;
inline std::atomic<int> values[std::size(options)];
inline void (*logLine)(const char*);
inline int Index(const void* widget){
    const auto words=static_cast<const std::uintptr_t*>(widget);
    if(words[0]!=image+0x7aee74||!words[1])return -1;
    char name[20]{};SIZE_T got=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(words[1]),name,19,&got)||got!=19)return -1;
    for(unsigned i=0;i<std::size(options);++i)if(std::strcmp(name,options[i].name)==0)return int(i);
    return -1;
}
inline int __fastcall ReadToggle(void* self,void*){
    const int i=Index(self);
    return i<0?get(self):values[i].load();
}
inline void __fastcall WriteToggle(void* self,void*,int value){
    const int i=Index(self);
    if(i<0){set(self,value);return;}
    const auto ret=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
    if((ret!=0x41c2d3&&ret!=0x493573)||unsigned(value)>1||value==values[i])return;
    const auto& o=options[i];
    if(WritePrivateProfileStringW(o.section,o.key,value?L"1":L"0",profile.c_str())){
        values[i]=value;
        logLine(value?"VR options enabled":"VR options disabled");logLine(o.label);
    }else logLine("VR options: could not update vr.ini");
}
inline bool __fastcall Parse(void* self,void*,char* data,unsigned len,bool last){
    if(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==image+0x47ea85&&
       data&&len&&len<=1024*1024){
        std::string edit;
        if(Extend({data,len},edit)){
            logLine("VR options: native XML extended");
            return parse(self,edit.data(),unsigned(edit.size()),last);
        }
    }
    return parse(self,data,len,last);
}
inline bool Install(std::uintptr_t module,const std::wstring& path,void(*logger)(const char*)){
    const auto ptr=[&](unsigned rva){return reinterpret_cast<void*>(module+rva);};
    const auto match=[&](unsigned rva,const char* wanted,size_t n){
        char actual[16]{};SIZE_T read=0;
        return ReadProcessMemory(GetCurrentProcess(),ptr(rva),actual,n,&read)&&read==n&&!std::memcmp(actual,wanted,n);
    };
    if(!match(0x39edf0,"\x8b\x44\x24\x04\x56\x57\x8b\xf9",8)||
       !match(0x47ea80,"\xe8\x6b\x03\xf2\xff\xb0\x01",7)||
       !match(0x41ad20,"\x56\x8b\xf1\x8b\x86\xac\0\0\0",9)||
       !match(0x1cc990,"\x6a\xff\x68",3)||
       !match(0x41c2ce,"\x56\x8b\xcf\xff\xd2\x3b\xde",7)||
       !match(0x49356e,"\x56\x8b\xcf\xff\xd2\x3b\xde",7))return false;
    const std::uintptr_t slots[]={module+0x41ad20,module+0x1cc990};
    if(!match(0x7aef04,reinterpret_cast<const char*>(slots),sizeof(slots)))return false;
    profile=path;image=module;logLine=logger;
    for(unsigned i=0;i<std::size(options);++i){
        const auto& o=options[i];values[i]=GetPrivateProfileIntW(o.section,o.key,o.fallback,path.c_str())!=0;
    }
    const auto enable=[&](unsigned offset,auto fn,auto& original){
        return MH_CreateHook(ptr(offset),reinterpret_cast<void*>(fn),reinterpret_cast<void**>(&original))==MH_OK&&
               MH_EnableHook(ptr(offset))==MH_OK;
    };
    // The XML cannot introduce any new controls before both handlers are ready.
    return enable(0x41ad20,ReadToggle,get)&&enable(0x1cc990,WriteToggle,set)&&enable(0x39edf0,Parse,parse);
}
}
