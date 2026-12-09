// Force-included into every file of the Riptide simulator build: the plugin's clocks follow the simulated time.
#pragma once
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef __cplusplus
extern double g_simTime;
inline BOOL simQPF(LARGE_INTEGER* f) { f->QuadPart = 1000000; return TRUE; }
inline BOOL simQPC(LARGE_INTEGER* c) { c->QuadPart = (LONGLONG)(g_simTime * 1e6); return TRUE; }
inline DWORD simTick() { return (DWORD)(g_simTime * 1000); }
inline ULONGLONG simTick64() { return (ULONGLONG)(g_simTime * 1000); }
#define QueryPerformanceFrequency simQPF
#define QueryPerformanceCounter simQPC
#define GetTickCount simTick
#define GetTickCount64 simTick64
#endif
