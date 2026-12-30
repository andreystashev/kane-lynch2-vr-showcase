#pragma once
#include <cstdint>
#include <string>

// Audio routing is allowed briefly before the first host starts. Once a host
// has actually been ready, losing it relinquishes the per-game route at once.
// These rules do not enumerate devices or modify any audio preference.
namespace Kl2AudioLifecycle {
constexpr std::uint32_t BootGraceMilliseconds=30000;
struct Gate {
    std::uint32_t started=0;bool seenHost=false;
    bool Active(std::uint32_t now,bool hostReady){
        if(hostReady)seenHost=true;
        return hostReady||(!seenHost&&std::uint32_t(now-started)<BootGraceMilliseconds);
    }
};
namespace Detail {
inline std::wstring Lower(std::wstring value){
    for(auto& c:value)if(c>=L'A'&&c<=L'Z')c=wchar_t(c+(L'a'-L'A'));
    return value;
}
inline std::wstring Trim(std::wstring value){
    const auto first=value.find_first_not_of(L" \t\r\n");if(first==std::wstring::npos)return {};
    return value.substr(first,value.find_last_not_of(L" \t\r\n")-first+1);
}
inline std::string NamedFamily(const std::wstring& value){
    const auto name=Lower(value);
    if(name.find(L"steamvr")!=std::wstring::npos||name.find(L"steamxr")!=std::wstring::npos)return "SteamVR";
    if(name.find(L"virtual desktop")!=std::wstring::npos||name.find(L"virtualdesktop")!=std::wstring::npos||name.find(L"vdxr")!=std::wstring::npos)return "VDXR";
    if(name.find(L"oculus")!=std::wstring::npos||name.find(L"meta")!=std::wstring::npos)return "Meta";
    return {};
}
}
// The selected/resolved profile has priority over an unrelated installed
// runtime. Auto/OpenXR may infer the family from their selected manifest.
inline std::string ConfiguredFamily(std::wstring mode,const std::wstring& runtimeJson=L""){
    mode=Detail::Lower(Detail::Trim(mode));
    if(mode==L"meta")return "Meta";
    if(mode==L"vdxr")return "VDXR";
    if(mode==L"steamvr")return "SteamVR";
    if(mode==L"auto"||mode==L"openxr"){
        const auto family=Detail::NamedFamily(runtimeJson);if(!family.empty())return family;
    }
    return "OpenXR";
}
// kind1 is the native Meta host; kind2 is the actual OpenXR host. Runtime
// identity overrides a configured Auto/Meta bootstrap after backend fallback.
// An unknown OpenXR runtime must not inherit a former Meta route.
inline std::string RuntimeFamily(const std::wstring& runtime,const std::string& configured,unsigned kind){
    if(kind==1)return "Meta";
    const auto family=Detail::NamedFamily(runtime);if(!family.empty())return family;
    if(configured=="VDXR"||configured=="SteamVR")return configured;
    if(kind==0&&configured=="Meta")return "Meta"; // Pre-host bootstrap only.
    return "OpenXR";
}
}
