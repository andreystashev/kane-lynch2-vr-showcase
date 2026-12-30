#pragma once
#include <windows.h>
#include <MinHook.h>
extern "C" void WINAPI KL2NativePhaseConfigure(void*,void*);
extern "C" MH_STATUS WINAPI KL2NativePhaseAllow(BOOL);
extern "C" BOOL WINAPI KL2NativePhaseAllowed();
extern "C" DWORD WINAPI KL2NativePhaseEpoch();
extern "C" MH_STATUS WINAPI KL2NativePhaseResume(DWORD);
extern "C" MH_STATUS WINAPI KL2NativePhaseFault();
extern "C" BOOL WINAPI KL2NativePhaseKnown();
