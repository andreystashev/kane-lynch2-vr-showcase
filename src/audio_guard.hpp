#pragma once
#include <windows.h>
#include <string>

// A hidden launcher child owns only KL2's per-application audio preference.
// Start before resuming a suspended game, or immediately after qualifying the
// official Steam PID before window/VR waits; it restores on game exit.
namespace AudioGuard {
bool Start(DWORD gamePid,const std::wstring& folder);
int Run(DWORD gamePid,const std::wstring& folder,HANDLE verifiedGame);
}
