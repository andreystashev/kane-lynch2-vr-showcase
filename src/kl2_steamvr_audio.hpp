#pragma once
#include "launcher/settings/connection.hpp"
// Functions are resolved explicitly; the upstream header must not emit import-library references.
#ifndef OPENVR_BUILD_STATIC
#define OPENVR_BUILD_STATIC
#define KL2_OPENVR_HEADER_STATIC
#endif
#include "../vendor/openvr.h"
#ifdef KL2_OPENVR_HEADER_STATIC
#undef OPENVR_BUILD_STATIC
#undef KL2_OPENVR_HEADER_STATIC
#endif
#include <array>
#include <utility>

// Only the separate launcher audio guard may use this Background OpenVR client.
// Never initialize/shut down OpenVR inside the OpenXR compositor process: the
// SteamVR runtime shares that connection with its live OpenXR instance.
namespace Kl2SteamVRAudio {
struct Api {
    decltype(&vr::VR_InitInternal2) initialize=nullptr;
    decltype(&vr::VR_ShutdownInternal) shutdown=nullptr;
    decltype(&vr::VR_GetGenericInterface) getInterface=nullptr;
};
struct Result {std::wstring endpoint,error;};
inline Result Read(const Api& api){
    Result out;if(!api.initialize||!api.shutdown||!api.getInterface){out.error=L"Installed SteamVR audio query exports are unavailable.";return out;}
    vr::EVRInitError error=vr::VRInitError_None;
    api.initialize(&error,vr::VRApplication_Background,nullptr);
    if(error!=vr::VRInitError_None){out.error=L"SteamVR background audio query is unavailable. Start SteamVR before retrying.";return out;}
    struct Shutdown {const Api& api;~Shutdown(){api.shutdown();}} shutdown{api};
    auto* system=static_cast<vr::IVRSystem*>(api.getInterface(vr::IVRSystem_Version,&error));
    if(!system||error!=vr::VRInitError_None){out.error=L"The installed SteamVR IVRSystem interface cannot report headset audio.";return out;}
    std::array<char,2048> value{};vr::ETrackedPropertyError property=vr::TrackedProp_Success;
    const auto count=system->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,vr::Prop_Audio_DefaultPlaybackDeviceId_String,value.data(),static_cast<std::uint32_t>(value.size()),&property);
    if(property!=vr::TrackedProp_Success||count<2||count>value.size()||value[count-1]!=0||std::memchr(value.data(),0,count-1)){
        out.error=L"SteamVR did not identify its HMD playback device.";return out;}
    const auto size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(count-1),nullptr,0);
    if(!size){out.error=L"SteamVR returned an invalid headset audio identifier.";return out;}
    out.endpoint.resize(static_cast<std::size_t>(size));
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(count-1),out.endpoint.data(),size)!=size){out.endpoint.clear();out.error=L"SteamVR returned an invalid headset audio identifier.";}
    return out;
}
inline Result ReadInstalled(const std::wstring& manifest){
    Result out;
    if(!VrModConnection::AbsolutePath(manifest)){out.error=L"SteamVR runtime manifest path is unavailable.";return out;}
    const auto library=VrModConnection::Detail::Join(VrModConnection::Detail::Parent(manifest),
        sizeof(void*)==8?L"bin\\win64\\openvr_api.dll":L"bin\\win32\\openvr_api.dll");
    // Validate architecture before asking Windows to load the user's runtime.
    VrModConnection::Detail::Handle file(CreateFileW(library.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    IMAGE_DOS_HEADER dos{};DWORD count=0;IMAGE_NT_HEADERS nt{};LARGE_INTEGER offset{};
    if(!file||!ReadFile(file.value,&dos,sizeof(dos),&count,nullptr)||count!=sizeof(dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<64||dos.e_lfanew>4*1024*1024){out.error=L"Installed SteamVR OpenVR library is unavailable.";return out;}
    offset.QuadPart=dos.e_lfanew;
    if(!SetFilePointerEx(file.value,offset,nullptr,FILE_BEGIN)||!ReadFile(file.value,&nt,sizeof(nt),&count,nullptr)||count!=sizeof(nt)||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=(sizeof(void*)==8?IMAGE_FILE_MACHINE_AMD64:IMAGE_FILE_MACHINE_I386)||
       nt.OptionalHeader.Magic!=(sizeof(void*)==8?IMAGE_NT_OPTIONAL_HDR64_MAGIC:IMAGE_NT_OPTIONAL_HDR32_MAGIC)){out.error=L"Installed SteamVR OpenVR library has the wrong architecture.";return out;}
    const auto module=LoadLibraryExW(library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module){out.error=L"Could not load installed SteamVR's audio query interface.";return out;}
    struct Module {HMODULE value;~Module(){FreeLibrary(value);}} owned{module};
    Api api;api.initialize=reinterpret_cast<decltype(api.initialize)>(GetProcAddress(module,"VR_InitInternal2"));api.shutdown=reinterpret_cast<decltype(api.shutdown)>(GetProcAddress(module,"VR_ShutdownInternal"));api.getInterface=reinterpret_cast<decltype(api.getInterface)>(GetProcAddress(module,"VR_GetGenericInterface"));
    return Read(api);
}
// This object lives only in LaunchVR --audio-route, which never creates an
// OpenXR instance. Keep slow runtime queries away from compositor/frame work.
class GuardQuery {
public:
    using Query=Result(*)(const std::wstring&);
    explicit GuardQuery(std::wstring manifest,Query query=&ReadInstalled):manifest_(std::move(manifest)),query_(query){}
    std::wstring Endpoint(const std::wstring& hint,const std::string& backend,bool active,DWORD now){
        if(!hint.empty()||!active||backend!="SteamVR")return hint;
        if(!query_||!VrModConnection::AbsolutePath(manifest_))return {};
        if(!attempted_||DWORD(now-tick_)>=2000){cached_=query_(manifest_);tick_=now;attempted_=true;}
        return cached_.endpoint;
    }
private:
    std::wstring manifest_;Query query_=nullptr;Result cached_;DWORD tick_=0;bool attempted_=false;
};
}
