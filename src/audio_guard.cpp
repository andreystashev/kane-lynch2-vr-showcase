#define WIN32_LEAN_AND_MEAN
#include "audio_guard.hpp"
#include "audio_route.hpp"
#include "vr_ipc.hpp"
#include "release_policy.hpp"
#include "kl2_launch_connection.hpp"
#include "kl2_audio_ipc.hpp"
#include "kl2_recording_audio.hpp"
#include "kl2_audio_lifecycle.hpp"
#include "kl2_steamvr_audio.hpp"
#include <cstdio>

namespace AudioGuard { namespace {
FILE* logFile=nullptr;
bool statusEnabled=true;
std::wstring EventName(DWORD pid){return L"Local\\KaneLynch2VR.AudioReady."+std::to_wstring(pid);}
void Log(const char* text){if(logFile){std::fprintf(logFile,"[%lu] %s\n",GetTickCount(),text);std::fflush(logFile);}}
std::string Escape(const std::string& value){
    std::string result;for(unsigned char c:value){if(c=='"'||c=='\\')result+='\\';if(c>=32)result+=char(c);}return result;
}
void Status(const std::wstring& folder,DWORD pid,const char* phase,const AudioRoute::Status& value){
    if(!statusEnabled)return;
    const auto path=folder+L"KaneLynch2VR-audio-status.json";
    const auto temporary=path+L".tmp";
    FILE* file=_wfopen(temporary.c_str(),L"wb");if(!file)return;
    std::fprintf(file,"{\n  \"version\":\"0.5.7\",\"gamePid\":%lu,\"phase\":\"%s\",\n"
        "  \"state\":\"%s\",\"device\":\"%s\",\"message\":\"%s\",\n"
        "  \"policyAvailable\":%s,\"applied\":%s,\"verified\":%s,\n"
        "  \"activeSessions\":%u,\"headsetSessions\":%u,\"error\":%ld\n}\n",
        pid,phase,Escape(value.state).c_str(),Escape(value.deviceName).c_str(),Escape(value.message).c_str(),
        value.policyAvailable?"true":"false",value.applied?"true":"false",value.verified?"true":"false",
        value.sessions,value.verifiedSessions,static_cast<long>(value.error));std::fclose(file);
    MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING);
}
bool HostReady(DWORD pid){
    wchar_t name[128]{};VRIPC::MappingName(name,128,pid);
    HANDLE mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);if(!mapping)return false;
    const auto* shared=static_cast<const VRIPC::SharedFrames*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,offsetof(VRIPC::SharedFrames,eyes)));
    const bool ready=shared&&shared->magic==VRIPC::kMagic&&shared->version==VRIPC::kVersion&&
        shared->bytes==sizeof(VRIPC::SharedFrames)&&shared->gamePid==pid&&shared->captureEnabled&&!shared->shutdown&&
        shared->hostReady&&GetTickCount()-DWORD(shared->hostHeartbeatTick)<5000;
    if(shared)UnmapViewOfFile(shared);CloseHandle(mapping);return ready;
}
bool AudioHint(DWORD pid,const std::wstring& folder,Kl2AudioIPC::Frame& frame){
    wchar_t name[100]{};Kl2AudioIPC::Name(name,100,pid);
    HANDLE mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);if(!mapping)return false;
    const auto* shared=static_cast<const Kl2AudioIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(Kl2AudioIPC::Shared)));
    const bool fresh=Kl2AudioIPC::Read(shared,pid,GetTickCount(),frame);
    if(shared)UnmapViewOfFile(shared);CloseHandle(mapping);if(!fresh)return false;
    // Stale or unrelated same-user mappings are not an endpoint authority.
    // The fresh publisher must still be our matching live host executable.
    HANDLE host=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,static_cast<DWORD>(frame.hostPid));if(!host)return false;
    wchar_t executable[32768]{};DWORD size=32768;
    const auto expected=Kl2LauncherPaths::Join(folder,frame.kind==1?L"KaneLynch2VRHost.exe":L"KaneLynch2OpenXRHost.exe");
    const bool valid=WaitForSingleObject(host,0)==WAIT_TIMEOUT&&QueryFullProcessImageNameW(host,0,executable,&size)&&VrModIni::Same(executable,expected);
    CloseHandle(host);return valid;
}
}
bool Start(DWORD pid,const std::wstring& folder){
    const auto ini=folder+L"vr.ini";
    if(!GetPrivateProfileIntW(L"Audio",L"Enabled",1,ini.c_str())||
       !GetPrivateProfileIntW(L"VR",L"AutoStart",1,ini.c_str()))return true;
    const auto ownerName=L"Local\\KaneLynch2VR.AudioOwner."+std::to_wstring(pid);
    HANDLE existing=OpenMutexW(SYNCHRONIZE,FALSE,ownerName.c_str());
    if(existing){CloseHandle(existing);return true;}
    wchar_t exe[32768]{};const DWORD length=GetModuleFileNameW(nullptr,exe,32768);
    if(!length||length>=32768)return false;
    HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,EventName(pid).c_str());if(!ready)return false;
    std::wstring command=L"\""+std::wstring(exe)+L"\" --audio-route "+std::to_wstring(pid);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
    const bool created=CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
        nullptr,folder.c_str(),&startup,&process)!=FALSE;
    bool initialized=false;
    if(created){HANDLE handles[]{ready,process.hProcess};initialized=WaitForMultipleObjects(2,handles,FALSE,4000)==WAIT_OBJECT_0;
        CloseHandle(process.hThread);CloseHandle(process.hProcess);}
    CloseHandle(ready);return initialized;
}
int Run(DWORD pid,const std::wstring& folder,HANDLE game){
    // One helper per game PID, including repeated --attach calls.
    const auto mutexName=L"Local\\KaneLynch2VR.AudioOwner."+std::to_wstring(pid);
    HANDLE owner=CreateMutexW(nullptr,TRUE,mutexName.c_str());
    if(!owner)return 20;
    if(GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(owner);return 0;}
    // Serialize a bootstrap/real-game respawn sharing one journal. The old
    // helper releases this only after it has finished restoring its route.
    HANDLE journalOwner=CreateMutexW(nullptr,FALSE,L"Local\\KaneLynch2VR.AudioJournalOwner");
    const DWORD locked=journalOwner?WaitForSingleObject(journalOwner,3500):WAIT_FAILED;
    if(locked!=WAIT_OBJECT_0&&locked!=WAIT_ABANDONED){
        if(journalOwner)CloseHandle(journalOwner);ReleaseMutex(owner);CloseHandle(owner);return 21;
    }
    const auto policy=Kl2ReleasePolicy::Read(folder+L"vr.ini");statusEnabled=policy.status;
    if(!policy.quiet)logFile=_wfopen((folder+L"KaneLynch2VR-audio.log").c_str(),L"wb");
    wchar_t mode[32]{},runtime[32768]{};const auto ini=folder+L"vr.ini";
    GetPrivateProfileStringW(L"Connection",L"Mode",L"Auto",mode,32,ini.c_str());
    GetPrivateProfileStringW(L"Connection",L"RuntimeJson",L"",runtime,32768,ini.c_str());
    auto configured=Kl2AudioLifecycle::ConfiguredFamily(mode,runtime);
    Kl2LaunchConnection::Plan plan;std::wstring connectionError;
    if(Kl2LaunchConnection::Prepare(folder,plan,connectionError))
        configured=Kl2AudioLifecycle::ConfiguredFamily(VrModConnection::Name(plan.connection.mode),plan.connection.runtimeJson);
    // A Background OpenVR client must be isolated from the OpenXR host.
    // This launcher child never initializes an OpenXR instance or compositor.
    const auto steamManifest=configured=="SteamVR"&&!plan.connection.runtimeJson.empty()?plan.connection.runtimeJson:
        VrModConnection::DiscoverRuntime(VrModConnection::Mode::SteamVR);
    Kl2SteamVRAudio::GuardQuery steamAudio(steamManifest);
    AudioRoute::Initialize(folder,pid,Log);
    // A suspended GOG game has not opened audio yet. Steam's official process
    // is already running: route at its first qualified PID, before VR waits.
    AudioRoute::Tick(steamAudio.Endpoint(L"",configured,true,GetTickCount()),configured,true);Status(folder,pid,"before_game_audio",AudioRoute::Snapshot());
    HANDLE ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,EventName(pid).c_str());
    if(ready){SetEvent(ready);CloseHandle(ready);}
    Kl2Playback::Publisher playback(pid);
    Kl2AudioLifecycle::Gate gate{GetTickCount(),false};
    while(WaitForSingleObject(game,1000)==WAIT_TIMEOUT){
        const bool hostReady=HostReady(pid),active=gate.Active(GetTickCount(),hostReady);
        std::wstring endpoint;auto backend=configured;Kl2AudioIPC::Frame hint;
        if(hostReady&&AudioHint(pid,folder,hint)){
            endpoint=hint.guid;backend=Kl2AudioLifecycle::RuntimeFamily(hint.runtime,configured,static_cast<unsigned>(hint.kind));
        }
        endpoint=steamAudio.Endpoint(endpoint,backend,active,GetTickCount());
        AudioRoute::Tick(endpoint,backend,active);
        const auto route=AudioRoute::Snapshot();
        playback.Publish(active&&route.verified&&route.state=="routed",route.deviceId);
        Status(folder,pid,active?"running":"waiting_vr",route);
    }
    auto finalStatus=AudioRoute::Snapshot();
    const bool restored=AudioRoute::Shutdown();
    finalStatus.state=restored?"restored":"restore_failed";
    finalStatus.message=restored?"Previous per-application preferences restored or a manual selection preserved.":
        "Audio preference restore failed; recovery journal retained for the next launch. Check Windows Volume mixer.";
    finalStatus.applied=!restored&&finalStatus.applied;finalStatus.verified=false;
    finalStatus.error=restored?S_OK:E_FAIL;
    Status(folder,pid,"stopped",finalStatus);
    if(logFile){std::fclose(logFile);logFile=nullptr;}
    ReleaseMutex(journalOwner);CloseHandle(journalOwner);ReleaseMutex(owner);CloseHandle(owner);return 0;
}
}
