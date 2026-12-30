#pragma once
#include "kl2_compatibility_scan.hpp"
#include "kl2_native_start_layout.hpp"
#include "steam_launch_preflight.hpp"
#include <algorithm>
#include <tlhelp32.h>

namespace Kl2CompatibilityReport {
using Kl2CompatibilityScan::Image;
inline void PrintText(const std::wstring& text){
    DWORD written=0;
    if(!WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE),text.data(),static_cast<DWORD>(text.size()),&written,nullptr)){
        VrModIni::File message;message.text=text;
        std::string bytes;
        if(VrModIni::Encode(message,bytes))std::fputs(bytes.c_str(),stdout);
    }
    std::fflush(stdout);
}
struct Handle {
    HANDLE value=nullptr;
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle()=default;
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
};
class Report {
    Handle file_;
    const ULONGLONG start_=GetTickCount64();
    bool healthy_=true;
public:
    std::wstring path;
    bool Open(const std::wstring& folder){
        SYSTEMTIME now{};GetSystemTime(&now);
        wchar_t name[96]{};
        std::swprintf(name,std::size(name),L"KL2-compatibility-%04u%02u%02u-%02u%02u%02u-%03u-%lu.jsonl",
            unsigned(now.wYear),unsigned(now.wMonth),unsigned(now.wDay),unsigned(now.wHour),unsigned(now.wMinute),
            unsigned(now.wSecond),unsigned(now.wMilliseconds),GetCurrentProcessId());
        path=folder+L"\\"+name;
        file_.value=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        return file_.value!=INVALID_HANDLE_VALUE;
    }
    void Write(const std::string& record){
        if(!healthy_||record.empty()||record.front()!='{')return;
        const auto data="{\"elapsedMs\":"+std::to_string(GetTickCount64()-start_)+","+record.substr(1)+"\n";
        DWORD wrote=0;
        healthy_=WriteFile(file_.value,data.data(),static_cast<DWORD>(data.size()),&wrote,nullptr)&&
            wrote==data.size()&&FlushFileBuffers(file_.value);
    }
    int Finish(const char* outcome,const wchar_t* help=nullptr){
        Write(std::string("{\"event\":\"finished\",\"outcome\":\"")+outcome+"\"}");
        if(help)PrintText(std::wstring(help)+L"\n");
        PrintText((healthy_?L"Report saved to ":L"Report write failed. Partial report at ")+path+L"\n");
        return healthy_?0:4;
    }
};
inline const char* CheckName(ExeCheck check){
    switch(check){
    case ExeCheck::Known:return "known_original";
    case ExeCheck::ValveFingerprint:return "compatible_valve_signed";
    case ExeCheck::ValveLowViolence:return "steam_low_violence";
    case ExeCheck::UnsignedExact:return "unsigned_exact";
    case ExeCheck::Format:return "incompatible_format";
    case ExeCheck::Layout:return "different_layout";
    case ExeCheck::Native:return "different_native_data";
    case ExeCheck::Resources:return "different_resources";
    case ExeCheck::Untrusted:return "signature_unverified";
    default:return "unreadable";
    }
}
inline void CheckNativeStartSites(HANDLE file,const Image& image,const ExecutableIdentity& identity,Report& report){
    using namespace Kl2NativeStartLayout;
    const auto* layout=Find(identity);
    if(!layout)return;
    const auto readRva=[&](std::uint32_t rva,void* out,std::size_t bytes){
        for(const auto& section:{image.text,image.readOnly}){
            if(rva<section.rva)continue;
            const auto offset=rva-section.rva;
            if(offset<section.bytes&&bytes<=section.bytes-offset)
                return GameProfileDetail::ReadAt(file,std::uint64_t(section.raw)+offset,out,static_cast<DWORD>(bytes));
        }
        return false;
    };
    const auto flag=[](bool value){return value?"true":"false";};
    const auto base=image.preferredBase;
    report.Write(std::string("{\"event\":\"native_start_sites\",\"layout\":\"")+layout->name+
        "\",\"cameraCore\":"+flag(CameraCore(readRva,base,layout->camera))+
        ",\"cameraGetters\":"+flag(CameraAnchors(readRva,layout->camera))+
        ",\"stereoCallSites\":"+flag(StereoSites(readRva,layout->stereo))+
        ",\"stereoSlots\":"+flag(StereoSlots(readRva,base,layout->stereo))+
        ",\"rendererFenceSites\":"+flag(RendererFenceSites(readRva,base,layout->fence))+"}");
}
inline bool ScanDisk(const std::wstring& selected,Report& report,ExecutableIdentity& identity,bool& parsed){
    parsed=false;
    GameProfileDetail::File file(selected.c_str());LARGE_INTEGER size{};
    if(file.value==INVALID_HANDLE_VALUE||!GetFileSizeEx(file.value,&size)||size.QuadPart<=0||
       size.QuadPart>Kl2CompatibilityScan::MaxImage){
        report.Write("{\"event\":\"file_unavailable\"}");return false;
    }
    if(!InspectExecutable(selected.c_str(),identity))return false;
    report.Write(std::string("{\"event\":\"executable\",\"sha256\":\"")+identity.sha256+"\",\"classification\":\""+
        CheckName(identity.check)+"\",\"valveSignatureVerified\":"+(identity.valveSignatureValid?"true":"false")+
        ",\"supported\":"+(identity.Supported()?"true":"false")+"}");
    const auto read=[&](std::uint64_t offset,void* data,DWORD count){return GameProfileDetail::ReadAt(file.value,offset,data,count);};
    Image image;
    parsed=Kl2CompatibilityScan::Parse(read,size.QuadPart,false,image);
    if(parsed){
        report.Write(Kl2CompatibilityScan::Snapshot("disk_addresses",image,Kl2CompatibilityScan::Scan(image,read,false)));
        CheckNativeStartSites(file.value,image,identity,report);
    }else report.Write("{\"event\":\"disk_layout_unreadable\"}");
    return true;
}
inline bool ScanProcess(DWORD pid,HANDLE process,const std::wstring& expected,Report& report){
    Handle list;
    list.value=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
    MODULEENTRY32W candidate{};candidate.dwSize=sizeof(candidate);
    if(list.value==INVALID_HANDLE_VALUE||!Module32FirstW(list.value,&candidate)||
       !candidate.szExePath[0]||!VrModIni::Same(Kl2SteamLaunch::Normalize(candidate.szExePath),expected)||
       !candidate.modBaseAddr||!candidate.modBaseSize||candidate.modBaseSize>Kl2CompatibilityScan::MaxImage)return false;
    const auto base=reinterpret_cast<std::uintptr_t>(candidate.modBaseAddr);
    if(base>UINTPTR_MAX-candidate.modBaseSize)return false;
    const auto read=[&](std::uint64_t rva,void* output,DWORD count){
        if(rva>candidate.modBaseSize||count>candidate.modBaseSize-rva)return false;
        auto address=base+static_cast<std::uintptr_t>(rva);
        auto* bytes=static_cast<unsigned char*>(output);
        while(count){
            MEMORY_BASIC_INFORMATION region{};
            if(!VirtualQueryEx(process,reinterpret_cast<void*>(address),&region,sizeof(region))||
               reinterpret_cast<std::uintptr_t>(region.AllocationBase)!=base||region.Type!=MEM_IMAGE||region.State!=MEM_COMMIT||
               (region.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
            const auto regionBase=reinterpret_cast<std::uintptr_t>(region.BaseAddress);
            if(address<regionBase||address-regionBase>=region.RegionSize)return false;
            const auto available=region.RegionSize-(address-regionBase);
            const auto chunk=available<count?static_cast<DWORD>(available):count;SIZE_T actual=0;
            if(!ReadProcessMemory(process,reinterpret_cast<void*>(address),bytes,chunk,&actual)||actual!=chunk)return false;
            address+=chunk;bytes+=chunk;count-=chunk;
        }
        return true;
    };
    Image image;
    if(!Kl2CompatibilityScan::Parse(read,candidate.modBaseSize,true,image))return false;
    const auto matches=Kl2CompatibilityScan::Scan(image,read,true);
    report.Write(Kl2CompatibilityScan::Snapshot("live_addresses",image,matches));
    return std::any_of(matches.begin(),matches.end(),[](const auto& match){return match.readable;});
}
}
