#include "release_policy.hpp"
#include "performance_log.hpp"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstdlib>
namespace fs=std::filesystem;
static unsigned checks=0;
static void Check(bool v,const char* name){++checks;if(!v){std::fprintf(stderr,"FAIL %s\n",name);std::exit(1);}}
int main(){
    wchar_t parent[MAX_PATH]{},unique[MAX_PATH]{};
    Check(GetTempPathW(MAX_PATH,parent)!=0&&GetTempFileNameW(parent,L"krp",0,unique)!=0,"unique owned temporary path");
    Check(DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr),"private fixture directory");
    const fs::path root=unique,ini=root/L"vr.ini";
    const auto write=[&](const char* data){std::ofstream out(ini,std::ios::binary);out<<data;out.close();Check(bool(out),"fixture INI written");WritePrivateProfileStringW(nullptr,nullptr,nullptr,ini.c_str());};
    auto p=Kl2ReleasePolicy::Read(ini.wstring());Check(!p.quiet&&p.logging&&p.status&&p.performance&&p.recorder,"missing setting retains research tooling");
    write("[Diagnostics]\nReleaseMode=1\nPerformanceLogging=1\n[Logging]\nStatusLogging=1\n[Launcher]\nRecorderEnabled=1\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());Check(p.quiet&&!p.logging&&!p.status&&!p.performance&&!p.recorder,"release defaults ignore stale individual diagnostic/recording switches");
    {std::ofstream out(root/L"KaneLynch2VR-status.json");out<<"{\"pid\":77,\"updatedTick\":"<<GetTickCount()<<"}";}
    PerformanceLog::Recorder recorder;recorder.Tick(root.wstring(),77,"fixture");
    Check(!recorder.Active()&&recorder.Path().empty()&&!fs::exists(root/L"logs"),"release performance writer does not create even a log directory with valid source status");
    write("[Diagnostics]\nReleaseMode=1\nEnableLogging=1\nPerformanceLogging=0\n[Logging]\nStatusLogging=0\n[Launcher]\nRecorderEnabled=1\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());
    Check(p.quiet&&p.logging&&p.status&&p.performance&&!p.recorder,
          "explicit release logging enables logs/status/history while preserving quiet boundary and blocking recorder auto-start");
    write("[Diagnostics]\nReleaseMode=1\nEnableLogging=1\nPerformanceLogging=1\n[Logging]\nStatusLogging=1\n[Launcher]\nRecorderEnabled=0\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());Check(p.quiet&&p.logging&&p.status&&p.performance&&!p.recorder,"release diagnostic opt-in cannot arm the recorder");
    write("[Diagnostics]\nReleaseMode=1\nEnableLogging=0\nPerformanceLogging=1\n[Logging]\nStatusLogging=1\n[Launcher]\nRecorderEnabled=1\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());Check(p.quiet&&!p.logging&&!p.status&&!p.performance&&!p.recorder,"turning diagnostic opt-in off restores a quiet release despite other switches");
    write("[Diagnostics]\nReleaseMode=0\nPerformanceLogging=1\n[Logging]\nStatusLogging=0\n[Launcher]\nRecorderEnabled=0\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());Check(!p.quiet&&p.logging&&!p.status&&!p.performance&&!p.recorder,"explicit research toggles remain respected when opt-in is absent");
    write("[Diagnostics]\nReleaseMode=0\nPerformanceLogging=0\n[Logging]\nStatusLogging=1\n[Launcher]\nRecorderEnabled=1\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());Check(!p.quiet&&p.logging&&p.status&&!p.performance&&p.recorder,"development performance and recorder settings stay independent");
    write("[Diagnostics]\nReleaseMode=0\nEnableLogging=1\nPerformanceLogging=0\n[Logging]\nStatusLogging=0\n[Launcher]\nRecorderEnabled=0\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());Check(!p.quiet&&p.logging&&p.status&&p.performance&&!p.recorder,"diagnostic opt-in enables the requested history without changing development recorder permission");
    write("[Diagnostics]\nReleaseMode=0\nEnableLogging=0\nPerformanceLogging=1\n[Logging]\nStatusLogging=0\n[Launcher]\nRecorderEnabled=1\n");
    p=Kl2ReleasePolicy::Read(ini.wstring());Check(!p.quiet&&p.logging&&!p.status&&!p.performance&&p.recorder,"explicitly absent opt-in preserves separate development status and recorder switches");
    // Delete only the three exact files this fixture created, never recurse.
    Check(DeleteFileW((root/L"KaneLynch2VR-status.json").c_str())&&DeleteFileW(ini.c_str())&&RemoveDirectoryW(root.c_str()),"remove only this fixture's files");
    std::printf("KL2 release policy: %u checks PASS; no game/runtime opened\n",checks);
}
