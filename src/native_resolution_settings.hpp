#pragma once
#include "graphics_profile.hpp"

// The pinned game's SharpGraphics=0 selects its 1024x600 scene buffer even
// with a 4K backbuffer (RVA 280549, 4BBABC). Use its own setting, no EXE patch.
namespace NativeResolutionSettings {
inline bool Read(const wchar_t* registry,GraphicsProfile::Value& value,std::wstring& error){
    GraphicsProfile::Registry r;
    auto result=RegOpenKeyExW(HKEY_CURRENT_USER,registry,0,KEY_QUERY_VALUE|KEY_WOW64_32KEY,&r.key);
    if(result==ERROR_FILE_NOT_FOUND){value={};return true;}
    if(result!=ERROR_SUCCESS)return GameRenderer::Fail(error,L"Cannot read native resolution setting.");
    DWORD type=0,size=4,number=0;result=RegQueryValueExW(r.key,L"SharpGraphics",nullptr,&type,reinterpret_cast<BYTE*>(&number),&size);
    if(result==ERROR_FILE_NOT_FOUND){value={};return true;}
    if(result!=ERROR_SUCCESS||type!=REG_DWORD||size!=4)return GameRenderer::Fail(error,L"Unknown SharpGraphics type; setting preserved.");
    value={number,true};return true;
}
inline bool Write(const wchar_t* registry,GraphicsProfile::Value value,std::wstring& error){
    GraphicsProfile::Registry r;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,registry,0,nullptr,0,KEY_SET_VALUE|KEY_WOW64_32KEY,nullptr,&r.key,nullptr)!=ERROR_SUCCESS)
        return GameRenderer::Fail(error,L"Cannot update native resolution setting.");
    const auto result=value.present?RegSetValueExW(r.key,L"SharpGraphics",0,REG_DWORD,reinterpret_cast<const BYTE*>(&value.value),4):RegDeleteValueW(r.key,L"SharpGraphics");
    return result==ERROR_SUCCESS||(!value.present&&result==ERROR_FILE_NOT_FOUND)?true:GameRenderer::Fail(error,L"Cannot write SharpGraphics.");
}
inline bool Apply(const wchar_t* registry,const std::wstring& directory,const std::wstring& backup,bool enabled,std::wstring& error,const char* gameHash=kSupportedSha256){
    using namespace GraphicsProfile;
    Value current{},original{};if(!Read(registry,current,error))return false;
    if(GameRenderer::Exists(backup)){
        if(!GameRenderer::Regular(backup))return GameRenderer::Fail(error,L"Invalid native resolution backup.");
        wchar_t text[32768];GetPrivateProfileStringW(L"Identity",L"Directory",L"",text,32768,backup.c_str());
        if(Directory(directory)!=text||GetPrivateProfileIntW(L"Identity",L"Schema",0,backup.c_str())!=1)
            return GameRenderer::Fail(error,L"Native resolution backup belongs to another game folder.");
        GetPrivateProfileStringW(L"Identity",L"ExeSHA256",L"",text,32768,backup.c_str());
        if(LauncherSettings::Detail::Wide(gameHash)!=text)return GameRenderer::Fail(error,L"Native resolution backup identity mismatch.");
        GetPrivateProfileStringW(L"Original",L"SharpGraphics",L"",text,32768,backup.c_str());
        if(!wcscmp(text,L"Absent"))original={};
        else{wchar_t* end=nullptr;errno=0;const auto number=wcstoull(text,&end,10);
            if(errno||!*text||text[0]==L'-'||!end||*end||number>0xffffffffull)return GameRenderer::Fail(error,L"Invalid original SharpGraphics value.");
            original={static_cast<DWORD>(number),true};}
    }else{
        if(!enabled)return true;
        original=current;
        const std::wstring text=L"\xFEFF[Identity]\r\nSchema=1\r\nDirectory="+Directory(directory)+L"\r\nExeSHA256="+
            LauncherSettings::Detail::Wide(gameHash)+L"\r\n[Original]\r\nSharpGraphics="+
            (original.present?std::to_wstring(original.value):L"Absent")+L"\r\n";
        LauncherSettings::Detail::Handle file(CreateFileW(backup.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        DWORD written=0;const DWORD bytes=static_cast<DWORD>(text.size()*sizeof(wchar_t));
        if(!file||!WriteFile(file.value,text.data(),bytes,&written,nullptr)||written!=bytes||!FlushFileBuffers(file.value))
            return GameRenderer::Fail(error,L"Cannot preserve original SharpGraphics; setting unchanged.");
    }
    return Write(registry,enabled?Value{1,true}:original,error);
}
inline bool Prepare(const std::wstring& /*package*/,const std::wstring& game,std::wstring& error){
    char hash[65];if(!HashSupportedGameFile(game.c_str(),hash)||!GameRenderer::NoGame(error))return false;
    const auto directory=LauncherConnection::Detail::Parent(LauncherConnection::Detail::Full(game));
    constexpr bool enabled=true;
    LauncherSettings::Detail::Handle lock(CreateFileW(GameRenderer::Join(directory,L".kl2-vr-native-resolution-lock").c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    if(!lock)return GameRenderer::Fail(error,L"Native resolution is being changed by another launcher.");
    return Apply(GraphicsProfile::Key,directory,GameRenderer::Join(directory,L".kl2-vr-native-resolution-original.ini"),enabled,error,hash);
}
}
