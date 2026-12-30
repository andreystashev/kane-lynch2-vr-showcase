#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
// Bounded diagnostic metadata, opt-in Diagnostics/HudPacketTrace (default off).
// No resource images, shader/geometry payloads or native memory are modified.
namespace NativeHudTraceKL2 {
struct Row {unsigned phase=0,role=0,reason=0,kind=0,count=0,caller=0,vt=0;std::uint64_t hits=0;};
inline SRWLOCK lock=SRWLOCK_INIT;
inline std::atomic<bool> enabled{false};
inline void Initialize(const void* anchor){
    HMODULE module=nullptr;wchar_t path[MAX_PATH]{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(anchor),&module)||
       !GetModuleFileNameW(module,path,MAX_PATH))return;
    auto* tail=std::wcsrchr(path,L'\\');if(!tail)return;tail[1]=0;
    const auto ini=std::wstring(path)+L"vr.ini";
    enabled=GetPrivateProfileIntW(L"Diagnostics",L"HudPacketTrace",0,ini.c_str())==1;
}
inline std::array<Row,96> rows{};inline unsigned used=0;
inline std::array<std::string,32> infoText{};
inline void Info(unsigned record,const std::string& text){if(!enabled.load(std::memory_order_relaxed)||record>=infoText.size())return;
    AcquireSRWLockExclusive(&lock);infoText[record]=text;ReleaseSRWLockExclusive(&lock);}
inline void JsonString(FILE* out,const std::string& text){std::fputc('"',out);for(unsigned char c:text){if(c=='"'||c=='\\')std::fputc('\\',out);if(c<32)std::fprintf(out,"\\u%04x",c);else std::fputc(c,out);}std::fputc('"',out);}
inline std::array<std::uint32_t,29> billboard{};inline unsigned billboardKind=0;
inline std::array<float,16> projection{};inline unsigned projectionReason=0;
struct LayoutSample{unsigned item=0;std::uintptr_t display=0;float source[4]{},reference[4]{},centre[3]{},width=0;};
inline std::array<LayoutSample,16> layouts{};inline unsigned layoutCount=0;
inline void Layout(unsigned item,std::uintptr_t display,const float* source,const float* reference,const float* centre,float width){
    if(!enabled.load(std::memory_order_relaxed))return;
    AcquireSRWLockExclusive(&lock);LayoutSample* sample=nullptr;
    for(unsigned i=0;i<layoutCount;++i)if(layouts[i].item==item&&layouts[i].display==display){sample=&layouts[i];break;}
    if(!sample&&layoutCount<layouts.size())sample=&layouts[layoutCount++];
    if(sample){sample->item=item;sample->display=display;std::memcpy(sample->source,source,sizeof sample->source);std::memcpy(sample->reference,reference,sizeof sample->reference);std::memcpy(sample->centre,centre,sizeof sample->centre);sample->width=width;}
    ReleaseSRWLockExclusive(&lock);
}
inline void Projection(unsigned reason,const float* values){
    if(!enabled.load(std::memory_order_relaxed))return;
    AcquireSRWLockExclusive(&lock);if(!projectionReason){projectionReason=reason;std::memcpy(projection.data(),values,sizeof projection);}ReleaseSRWLockExclusive(&lock);
}
inline void Record(unsigned phase,unsigned role,unsigned reason,unsigned kind=0,unsigned count=0,unsigned caller=0,unsigned vt=0){
    if(!enabled.load(std::memory_order_relaxed))return;
    AcquireSRWLockExclusive(&lock);Row* found=nullptr;
    for(unsigned i=0;i<used;++i){auto& r=rows[i];if(r.phase==phase&&r.role==role&&r.reason==reason&&r.kind==kind&&r.count==count&&r.caller==caller&&r.vt==vt){found=&r;break;}}
    if(!found&&used<rows.size()){found=&rows[used++];*found={phase,role,reason,kind,count,caller,vt,0};}
    if(found)++found->hits;ReleaseSRWLockExclusive(&lock);
}
inline void Billboard(unsigned kind,const void* data,std::size_t bytes){
    if(!enabled.load(std::memory_order_relaxed)||!data)return;
    AcquireSRWLockExclusive(&lock);if(!billboardKind){billboardKind=kind;std::memcpy(billboard.data(),data,std::min(bytes,sizeof billboard));}ReleaseSRWLockExclusive(&lock);
}
inline void Write(FILE* out){
    if(!enabled.load(std::memory_order_relaxed))return;
    AcquireSRWLockShared(&lock);std::fputs("\"nativeHudPacketTrace\":[",out);
    for(unsigned i=0;i<used;++i){const auto& r=rows[i];std::fprintf(out,"%s{\"phase\":%u,\"role\":%u,\"reason\":%u,\"kind\":%u,\"count\":%u,\"caller\":%u,\"vtable\":%u,\"hits\":%llu}",i?",":"",r.phase,r.role,r.reason,r.kind,r.count,r.caller,r.vt,static_cast<unsigned long long>(r.hits));}
    std::fprintf(out,"],\"nativeBillboardSample\":{\"kind\":%u,\"words\":[",billboardKind);
    for(unsigned i=0;i<billboard.size();++i)std::fprintf(out,"%s%u",i?",":"",billboard[i]);
    std::fprintf(out," ]},\"nativeHudProjectionSample\":{\"reason\":%u,\"rows\":[",projectionReason);
    for(unsigned i=0;i<projection.size();++i)std::fprintf(out,"%s%.9g",i?",":"",std::isfinite(projection[i])?projection[i]:0.f);
    std::fputs("]},\"nativeHudLayoutSamples\":[",out);
    for(unsigned i=0;i<layoutCount;++i){const auto& s=layouts[i];std::fprintf(out,"%s{\"item\":%u,\"display\":%u,\"source\":[%.6g,%.6g,%.6g,%.6g],\"reference\":[%.6g,%.6g,%.6g,%.6g],\"centre\":[%.6g,%.6g,%.6g],\"width\":%.6g}",i?",":"",s.item,unsigned(s.display),s.source[0],s.source[1],s.source[2],s.source[3],s.reference[0],s.reference[1],s.reference[2],s.reference[3],s.centre[0],s.centre[1],s.centre[2],s.width);}
    std::fputs("],\"nativeInfoTexts\":[",out);for(unsigned i=0;i<infoText.size();++i){if(i)std::fputc(',',out);JsonString(out,infoText[i]);}
    std::fputs("],",out);ReleaseSRWLockShared(&lock);
}
}
