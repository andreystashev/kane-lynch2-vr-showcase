#pragma once
#include "launcher_paths.hpp"

// Call only after the caller proved the selected EXE's supported Steam SHA.
// The plan is resolved before renderer/graphics changes or any Steam request.
// It never launches a process, writes configuration or touches game resources.
namespace Kl2SteamLaunch {
struct Plan {std::wstring game,client;};
struct Sources {std::wstring registeredGame;std::vector<std::wstring> clients;};
inline std::wstring Normalize(std::wstring path){
    for(auto& c:path)if(c==L'/')c=L'\\';
    if(path.rfind(L"\\\\?\\",0)==0)path.erase(0,4);
    return VrModConnection::AbsolutePath(path)?VrModConnection::Detail::Full(path):std::wstring{};
}
inline bool File(const std::wstring& path){const auto attributes=GetFileAttributesW(path.c_str());return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);}
inline bool Client(const std::wstring& requested,std::wstring& output){
    const auto path=Normalize(requested),parent=VrModConnection::Detail::Parent(path);DWORD type=0;
    if(path.empty()||!File(path)||!File(Kl2LauncherPaths::Join(parent,L"steamclient.dll"))||
       !GetBinaryTypeW(path.c_str(),&type)||(type!=SCS_32BIT_BINARY&&type!=SCS_64BIT_BINARY))return false;
    output=path;return true;
}
inline std::vector<std::wstring> ClientCandidates(){
    std::vector<std::wstring> result;using VrModConnection::Detail::Registry;
    for(auto root:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE})for(auto view:{KEY_WOW64_32KEY,KEY_WOW64_64KEY}){
        const auto direct=Registry(root,L"SOFTWARE\\Valve\\Steam",L"SteamExe",view);
        const auto directory=Registry(root,L"SOFTWARE\\Valve\\Steam",L"InstallPath",view);
        const auto userDirectory=Registry(root,L"SOFTWARE\\Valve\\Steam",L"SteamPath",view);
        for(const auto& value:{direct,Kl2LauncherPaths::Join(directory,L"steam.exe"),Kl2LauncherPaths::Join(userDirectory,L"steam.exe")})
            if(!Normalize(value).empty())result.push_back(value);
    }
    return result;
}
inline bool Prepare(const std::wstring& selected,const Sources& sources,Plan& plan,std::wstring& error){
    plan={};error.clear();const auto game=Normalize(selected),registered=Normalize(sources.registeredGame);
    if(game.empty()||registered.empty()||!VrModIni::Same(game,registered)||!File(game)){
        error=L"Select the registered Steam App 28000 installation with Find game. The selected Steam executable is not its installed location. No renderer or graphics settings were changed.";return false;
    }
    std::wstring client;
    for(const auto& candidate:sources.clients)if(Client(candidate,client)){plan={game,client};return true;}
    error=L"The installed Steam client was not found. Install or repair Steam and retry. No renderer or graphics settings were changed.";return false;
}
inline bool Prepare(const std::wstring& selected,Plan& plan,std::wstring& error){return Prepare(selected,{Kl2LauncherPaths::Discover(),ClientCandidates()},plan,error);}
}
