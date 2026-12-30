#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>

// Fresh installer profiles are quiet. Explicit diagnostic logging may enable
// logs/status/history. Automatic hotkey startup stays disabled in release.
// An explicitly launched desktop recorder can request the mirror separately.
namespace Kl2ReleasePolicy {
struct Policy {
    bool quiet=false,status=true,performance=true,recorder=true;
    bool logging=true;
};
inline Policy Read(const std::wstring& ini) {
    Policy result;
    result.quiet=GetPrivateProfileIntW(L"Diagnostics",L"ReleaseMode",0,ini.c_str())!=0;
    const bool optIn=GetPrivateProfileIntW(L"Diagnostics",L"EnableLogging",0,ini.c_str())!=0;
    result.logging=!result.quiet||optIn;
    result.status=result.logging&&(optIn||GetPrivateProfileIntW(L"Logging",L"StatusLogging",1,ini.c_str())!=0);
    result.performance=result.status&&(optIn||GetPrivateProfileIntW(L"Diagnostics",L"PerformanceLogging",1,ini.c_str())!=0);
    result.recorder=!result.quiet&&GetPrivateProfileIntW(L"Launcher",L"RecorderEnabled",1,ini.c_str())!=0;
    return result;
}
}
