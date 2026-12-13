#include "pdc_mod.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwchar>

namespace {

HANDLE g_initThread = nullptr;
bool   g_isAbleton  = false;

bool IsAbletonLiveProcess() {
    wchar_t path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return false;

    const wchar_t* file = wcsrchr(path, L'\\');
    file = file ? (file + 1) : path;

    return _wcsnicmp(file, L"Ableton Live", 12) == 0;
}

DWORD WINAPI InitModThreadProc(LPVOID) {
    azlb::StartMod();
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_isAbleton = IsAbletonLiveProcess();
        if (g_isAbleton) {
            g_initThread = CreateThread(nullptr, 0, InitModThreadProc, nullptr, 0, nullptr);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_isAbleton && !lpReserved) {
            if (g_initThread) {
                WaitForSingleObject(g_initThread, 2000);
                CloseHandle(g_initThread);
                g_initThread = nullptr;
            }
            azlb::StopMod();
        }
    }
    return TRUE;
}
