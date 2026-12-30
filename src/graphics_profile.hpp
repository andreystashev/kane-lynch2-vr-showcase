#pragma once
#include "game_renderer.hpp"
#include <d3d9.h>
#include <array>
#include <cstdlib>
#include <cerrno>

namespace GraphicsProfile {
enum class Kind {Keep,Fast,Balanced,Quality,Restore,Unknown};
inline constexpr const wchar_t* Names[]={L"Keep",L"Fast",L"Balanced",L"Quality",L"Restore"};
inline constexpr const wchar_t* Key=L"Software\\IO Interactive\\Kane & Lynch 2: Dog Days\\Graphics";
inline constexpr const wchar_t* Keys[]={L"FullscreenID",L"DisplayWidth",L"DisplayHeight",L"WindowWidth",L"WindowHeight",L"VSync",
    L"RefreshRate",L"TrippleBuffering",L"Multisampling",L"EnableSSAO",L"EnableShadows",L"ShadowDetail",L"AspectRatio"};
struct Value {DWORD value=0;bool present=false;};
using Values=std::array<Value,13>;
inline constexpr unsigned VSyncIndex=5;
struct Registry {HKEY key=nullptr;~Registry(){if(key)RegCloseKey(key);}};
inline Kind Parse(const wchar_t* name){for(unsigned i=0;i<5;++i)if(!_wcsicmp(name,Names[i]))return static_cast<Kind>(i);return Kind::Unknown;}
inline bool Read(const wchar_t* path,Values& values,std::wstring& error){
    Registry r;const auto opened=RegOpenKeyExW(HKEY_CURRENT_USER,path,0,KEY_QUERY_VALUE|KEY_WOW64_32KEY,&r.key);
    if(opened==ERROR_FILE_NOT_FOUND){values={};return true;}
    if(opened!=ERROR_SUCCESS)return GameRenderer::Fail(error,L"Cannot read the game's graphics settings.");
    for(unsigned i=0;i<values.size();++i){DWORD type=0,size=4,value=0;const auto result=RegQueryValueExW(r.key,Keys[i],nullptr,&type,reinterpret_cast<BYTE*>(&value),&size);
        if(result==ERROR_FILE_NOT_FOUND){values[i]={};continue;}
        if(result!=ERROR_SUCCESS||type!=REG_DWORD||size!=4)return GameRenderer::Fail(error,L"Unknown graphics setting type; original values preserved.");
        values[i]={value,true};
    }return true;
}
inline bool Write(const wchar_t* path,const Values& values,std::wstring& error){
    Registry r;if(RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_SET_VALUE|KEY_WOW64_32KEY,nullptr,&r.key,nullptr)!=ERROR_SUCCESS)
        return GameRenderer::Fail(error,L"Cannot update the game's graphics settings.");
    for(unsigned i=0;i<values.size();++i){const auto& v=values[i];const auto result=v.present?
        RegSetValueExW(r.key,Keys[i],0,REG_DWORD,reinterpret_cast<const BYTE*>(&v.value),4):RegDeleteValueW(r.key,Keys[i]);
        if(result!=ERROR_SUCCESS&&!(result==ERROR_FILE_NOT_FOUND&&!v.present))return GameRenderer::Fail(error,L"Writing graphics settings failed.");
    }return true;
}
inline bool WriteVSync(const wchar_t* path,Value value,std::wstring& error){
    Registry r;if(RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_SET_VALUE|KEY_WOW64_32KEY,nullptr,&r.key,nullptr)!=ERROR_SUCCESS)
        return GameRenderer::Fail(error,L"Cannot update the game's VSync setting.");
    const auto result=value.present?RegSetValueExW(r.key,Keys[VSyncIndex],0,REG_DWORD,reinterpret_cast<const BYTE*>(&value.value),4):
        RegDeleteValueW(r.key,Keys[VSyncIndex]);
    return result==ERROR_SUCCESS||(!value.present&&result==ERROR_FILE_NOT_FOUND)?true:
        GameRenderer::Fail(error,L"Writing the game's VSync setting failed.");
}
inline bool Equivalent(const Values& a,const Values& b){
    for(unsigned i=0;i<a.size();++i)if(a[i].present!=b[i].present||(a[i].present&&a[i].value!=b[i].value))return false;
    return true;
}
inline std::wstring Directory(const std::wstring& path){return LauncherSettings::Detail::Lower(LauncherConnection::Detail::Full(path));}
inline bool SaveOriginal(const std::wstring& backup,const std::wstring& directory,const Values& values,std::wstring& error,const char* gameHash=kSupportedSha256){
    std::wstring text=L"\xFEFF[Identity]\r\nSchema=1\r\nDirectory="+Directory(directory)+L"\r\nExeSHA256="+
        LauncherSettings::Detail::Wide(gameHash)+L"\r\n[Original]\r\n";
    for(unsigned i=0;i<values.size();++i)text+=std::wstring(Keys[i])+L"="+(values[i].present?std::to_wstring(values[i].value):L"Absent")+L"\r\n";
    LauncherSettings::Detail::Handle file(CreateFileW(backup.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));DWORD written=0;
    const DWORD bytes=static_cast<DWORD>(text.size()*sizeof(wchar_t));
    return file&&WriteFile(file.value,text.data(),bytes,&written,nullptr)&&written==bytes&&FlushFileBuffers(file.value)?true:
        GameRenderer::Fail(error,L"Cannot preserve original graphics settings; profile not applied.");
}
inline bool LoadOriginal(const std::wstring& backup,const std::wstring& directory,Values& values,std::wstring& error,const char* gameHash=kSupportedSha256){
    if(!GameRenderer::Regular(backup))return GameRenderer::Fail(error,L"Original graphics backup is missing or invalid.");
    wchar_t value[32768];GetPrivateProfileStringW(L"Identity",L"Directory",L"",value,32768,backup.c_str());
    if(Directory(directory)!=value)return GameRenderer::Fail(error,L"Graphics backup belongs to another game folder.");
    GetPrivateProfileStringW(L"Identity",L"ExeSHA256",L"",value,32768,backup.c_str());
    if(LauncherSettings::Detail::Wide(gameHash)!=value||GetPrivateProfileIntW(L"Identity",L"Schema",0,backup.c_str())!=1)
        return GameRenderer::Fail(error,L"Graphics backup identity was changed.");
    for(unsigned i=0;i<values.size();++i){GetPrivateProfileStringW(L"Original",Keys[i],L"",value,32768,backup.c_str());
        if(!wcscmp(value,L"Absent")){values[i]={};continue;}
        wchar_t* end=nullptr;errno=0;const auto number=wcstoull(value,&end,10);
        if(errno||!*value||value[0]==L'-'||!end||*end||number>0xffffffffull)return GameRenderer::Fail(error,L"Graphics backup contains invalid values.");
        values[i]={static_cast<DWORD>(number),true};
    }return true;
}
struct Mode {unsigned id=0,width=0,height=0,refresh=0;};
inline bool FindMode(unsigned adapter,unsigned width,unsigned height,unsigned prefer,Mode& selected){
    HMODULE library=LoadLibraryExW(L"d3d9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!library)return false;
    using Create=IDirect3D9*(WINAPI*)(UINT);const auto create=reinterpret_cast<Create>(GetProcAddress(library,"Direct3DCreate9"));
    IDirect3D9* api=create?create(D3D_SDK_VERSION):nullptr;bool found=false;
    if(api&&adapter<api->GetAdapterCount())for(unsigned i=0,n=api->GetAdapterModeCount(adapter,D3DFMT_X8R8G8B8);i<n;++i){
        D3DDISPLAYMODE m{};if(FAILED(api->EnumAdapterModes(adapter,D3DFMT_X8R8G8B8,i,&m))||m.Width!=width||m.Height!=height)continue;
        if(!found||m.RefreshRate==prefer||(selected.refresh!=prefer&&m.RefreshRate>selected.refresh))selected={i,width,height,m.RefreshRate};found=true;
    }
    if(api)api->Release();FreeLibrary(library);return found;
}
inline Values Plan(Kind kind,const Values& current,Mode mode){
    Values next=current;const DWORD fields[]={mode.id,mode.width,mode.height,mode.width,mode.height,0,mode.refresh,0,0,
        kind==Kind::Quality?1u:0u,1,kind==Kind::Fast?0u:kind==Kind::Quality?2u:1u,1777};
    for(unsigned i=0;i<next.size();++i)next[i]={fields[i],true};return next;
}
// Testable transaction, with an isolated registry key in fixtures. Production
// uses only the game's own graphics key and a durable per-game backup.
template<class Writer> inline bool ApplyWithWriter(const wchar_t* registry,const std::wstring& directory,const std::wstring& backup,
    Kind kind,Mode mode,std::wstring& error,bool forceImmediate,Writer write,const char* gameHash=kSupportedSha256){
    if(kind==Kind::Keep&&!forceImmediate)return true;if(kind==Kind::Unknown)return GameRenderer::Fail(error,L"Unknown graphics profile.");
    Values current{},original{};if(!Read(registry,current,error))return false;
    if(GameRenderer::Exists(backup)){if(!LoadOriginal(backup,directory,original,error,gameHash))return false;}
    else{if(kind==Kind::Restore)return GameRenderer::Fail(error,L"Original graphics backup does not exist yet.");
        if(!SaveOriginal(backup,directory,current,error,gameHash))return false;original=current;}
    auto next=kind==Kind::Restore?original:kind==Kind::Keep?current:Plan(kind,current,mode);
    if(kind==Kind::Keep)next[VSyncIndex]={0,true};
    if(Equivalent(next,current)||write(next,error))return true;
    const auto failure=error;std::wstring rollback;
    if(!write(current,rollback))error=failure+L" Restoring the previous graphics settings also failed: "+rollback;
    return false;
}
inline bool Apply(const wchar_t* registry,const std::wstring& directory,const std::wstring& backup,Kind kind,Mode mode,
                  std::wstring& error,bool forceImmediate=false,const char* gameHash=kSupportedSha256){
    return ApplyWithWriter(registry,directory,backup,kind,mode,error,forceImmediate,
        [&](const Values& values,std::wstring& failure){return kind==Kind::Keep?
            WriteVSync(registry,values[VSyncIndex],failure):Write(registry,values,failure);},gameHash);
}
inline bool Prepare(const std::wstring& /*package*/,const std::wstring& game,std::wstring& error){
    // Resolution and quality belong to the game's own menu. Ignore stale VR
    // Fast/Balanced/Quality/Restore selections, including direct EXE launches.
    constexpr auto kind=Kind::Keep;constexpr bool forceImmediate=true;Mode mode;
    char hash[65];if(!HashSupportedGameFile(game.c_str(),hash)||!GameRenderer::NoGame(error))return false;
    const auto directory=LauncherConnection::Detail::Parent(LauncherConnection::Detail::Full(game));
    LauncherSettings::Detail::Handle lock(CreateFileW(GameRenderer::Join(directory,L".kl2-vr-graphics-lock").c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    if(!lock)return GameRenderer::Fail(error,L"Graphics profile is being changed by another launcher.");
    return Apply(Key,directory,GameRenderer::Join(directory,L".kl2-vr-graphics-original.ini"),kind,mode,error,forceImmediate,hash);
}
}
