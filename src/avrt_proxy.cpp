#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>

// NOTE: Intentionally do NOT #include <avrt.h> to avoid dllimport conflicts
// with the exported proxy symbols in avrt.def.

namespace {

INIT_ONCE g_initOnce = INIT_ONCE_STATIC_INIT;
HMODULE g_realAvrtDll = nullptr;

using FnUndoc6 = uintptr_t(WINAPI*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

using FnAvQuerySystemResponsiveness     = BOOL(WINAPI*)(HANDLE, PULONG);
using FnAvRevertMmThreadCharacteristics = BOOL(WINAPI*)(HANDLE);
using FnAvRtCreateThreadOrderingGroup   = BOOL(WINAPI*)(PHANDLE, PLARGE_INTEGER, GUID*, PLARGE_INTEGER);
using FnAvRtCreateThreadOrderingGroupExA = BOOL(WINAPI*)(PHANDLE, PLARGE_INTEGER, GUID*, PLARGE_INTEGER, LPCSTR);
using FnAvRtCreateThreadOrderingGroupExW = BOOL(WINAPI*)(PHANDLE, PLARGE_INTEGER, GUID*, PLARGE_INTEGER, LPCWSTR);
using FnAvRtDeleteThreadOrderingGroup   = BOOL(WINAPI*)(HANDLE);
using FnAvRtJoinThreadOrderingGroup     = BOOL(WINAPI*)(PHANDLE, GUID*, BOOL);
using FnAvRtLeaveThreadOrderingGroup    = BOOL(WINAPI*)(HANDLE);
using FnAvRtWaitOnThreadOrderingGroup   = BOOL(WINAPI*)(HANDLE);
using FnAvSetMmMaxThreadCharacteristicsA = HANDLE(WINAPI*)(LPCSTR, LPCSTR, LPDWORD);
using FnAvSetMmMaxThreadCharacteristicsW = HANDLE(WINAPI*)(LPCWSTR, LPCWSTR, LPDWORD);
using FnAvSetMmThreadCharacteristicsA   = HANDLE(WINAPI*)(LPCSTR, LPDWORD);
using FnAvSetMmThreadCharacteristicsW   = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
using FnAvSetMmThreadPriority           = BOOL(WINAPI*)(HANDLE, int);

struct RealExports {
    FnUndoc6                         AvCreateTaskIndex               = nullptr;
    FnAvQuerySystemResponsiveness    AvQuerySystemResponsiveness     = nullptr;
    FnUndoc6                         AvQueryTaskIndexValue           = nullptr;
    FnAvRevertMmThreadCharacteristics AvRevertMmThreadCharacteristics = nullptr;
    FnAvRtCreateThreadOrderingGroup  AvRtCreateThreadOrderingGroup   = nullptr;
    FnAvRtCreateThreadOrderingGroupExA AvRtCreateThreadOrderingGroupExA = nullptr;
    FnAvRtCreateThreadOrderingGroupExW AvRtCreateThreadOrderingGroupExW = nullptr;
    FnAvRtDeleteThreadOrderingGroup  AvRtDeleteThreadOrderingGroup   = nullptr;
    FnAvRtJoinThreadOrderingGroup    AvRtJoinThreadOrderingGroup     = nullptr;
    FnAvRtLeaveThreadOrderingGroup   AvRtLeaveThreadOrderingGroup    = nullptr;
    FnAvRtWaitOnThreadOrderingGroup  AvRtWaitOnThreadOrderingGroup   = nullptr;
    FnAvSetMmMaxThreadCharacteristicsA AvSetMmMaxThreadCharacteristicsA = nullptr;
    FnAvSetMmMaxThreadCharacteristicsW AvSetMmMaxThreadCharacteristicsW = nullptr;
    FnAvSetMmThreadCharacteristicsA  AvSetMmThreadCharacteristicsA   = nullptr;
    FnAvSetMmThreadCharacteristicsW  AvSetMmThreadCharacteristicsW   = nullptr;
    FnAvSetMmThreadPriority          AvSetMmThreadPriority           = nullptr;
    FnUndoc6                         AvSetMultimediaMode             = nullptr;
    FnUndoc6                         AvTaskIndexYield                = nullptr;
    FnUndoc6                         AvTaskIndexYieldCancel          = nullptr;
    FnUndoc6                         AvThreadOpenTaskIndex           = nullptr;
} g_exports;

template <typename T>
inline void LoadSym(T& dst, const char* name) {
    dst = reinterpret_cast<T>(GetProcAddress(g_realAvrtDll, name));
}

BOOL CALLBACK InitRealAvrtDll(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysDir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH - 16) {
        return FALSE;
    }
    wchar_t fullPath[MAX_PATH] = {};
    for (UINT i = 0; i < len; ++i) {
        fullPath[i] = sysDir[i];
    }
    if (fullPath[len - 1] != L'\\') {
        fullPath[len++] = L'\\';
    }
    const wchar_t dllName[] = L"avrt.dll";
    for (UINT i = 0; i < sizeof(dllName) / sizeof(wchar_t); ++i) {
        fullPath[len + i] = dllName[i];
    }

    g_realAvrtDll = LoadLibraryW(fullPath);
    if (!g_realAvrtDll) {
        return FALSE;
    }

    LoadSym(g_exports.AvCreateTaskIndex,               "AvCreateTaskIndex");
    LoadSym(g_exports.AvQuerySystemResponsiveness,     "AvQuerySystemResponsiveness");
    LoadSym(g_exports.AvQueryTaskIndexValue,           "AvQueryTaskIndexValue");
    LoadSym(g_exports.AvRevertMmThreadCharacteristics, "AvRevertMmThreadCharacteristics");
    LoadSym(g_exports.AvRtCreateThreadOrderingGroup,   "AvRtCreateThreadOrderingGroup");
    LoadSym(g_exports.AvRtCreateThreadOrderingGroupExA, "AvRtCreateThreadOrderingGroupExA");
    LoadSym(g_exports.AvRtCreateThreadOrderingGroupExW, "AvRtCreateThreadOrderingGroupExW");
    LoadSym(g_exports.AvRtDeleteThreadOrderingGroup,   "AvRtDeleteThreadOrderingGroup");
    LoadSym(g_exports.AvRtJoinThreadOrderingGroup,     "AvRtJoinThreadOrderingGroup");
    LoadSym(g_exports.AvRtLeaveThreadOrderingGroup,    "AvRtLeaveThreadOrderingGroup");
    LoadSym(g_exports.AvRtWaitOnThreadOrderingGroup,   "AvRtWaitOnThreadOrderingGroup");
    LoadSym(g_exports.AvSetMmMaxThreadCharacteristicsA, "AvSetMmMaxThreadCharacteristicsA");
    LoadSym(g_exports.AvSetMmMaxThreadCharacteristicsW, "AvSetMmMaxThreadCharacteristicsW");
    LoadSym(g_exports.AvSetMmThreadCharacteristicsA,   "AvSetMmThreadCharacteristicsA");
    LoadSym(g_exports.AvSetMmThreadCharacteristicsW,   "AvSetMmThreadCharacteristicsW");
    LoadSym(g_exports.AvSetMmThreadPriority,           "AvSetMmThreadPriority");
    LoadSym(g_exports.AvSetMultimediaMode,             "AvSetMultimediaMode");
    LoadSym(g_exports.AvTaskIndexYield,                "AvTaskIndexYield");
    LoadSym(g_exports.AvTaskIndexYieldCancel,          "AvTaskIndexYieldCancel");
    LoadSym(g_exports.AvThreadOpenTaskIndex,           "AvThreadOpenTaskIndex");
    return TRUE;
}

inline bool EnsureRealLoaded() {
    InitOnceExecuteOnce(&g_initOnce, InitRealAvrtDll, nullptr, nullptr);
    return g_realAvrtDll != nullptr;
}

} // namespace

extern "C" {

uintptr_t WINAPI AvCreateTaskIndex(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6) {
    if (!EnsureRealLoaded() || !g_exports.AvCreateTaskIndex) return 0;
    return g_exports.AvCreateTaskIndex(a1, a2, a3, a4, a5, a6);
}

BOOL WINAPI AvQuerySystemResponsiveness(HANDLE AvrtHandle, PULONG SystemResponsivenessValue) {
    if (!EnsureRealLoaded() || !g_exports.AvQuerySystemResponsiveness) return FALSE;
    return g_exports.AvQuerySystemResponsiveness(AvrtHandle, SystemResponsivenessValue);
}

uintptr_t WINAPI AvQueryTaskIndexValue(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6) {
    if (!EnsureRealLoaded() || !g_exports.AvQueryTaskIndexValue) return 0;
    return g_exports.AvQueryTaskIndexValue(a1, a2, a3, a4, a5, a6);
}

BOOL WINAPI AvRevertMmThreadCharacteristics(HANDLE AvrtHandle) {
    if (!EnsureRealLoaded() || !g_exports.AvRevertMmThreadCharacteristics) return FALSE;
    return g_exports.AvRevertMmThreadCharacteristics(AvrtHandle);
}

BOOL WINAPI AvRtCreateThreadOrderingGroup(PHANDLE Context, PLARGE_INTEGER Period, GUID* ThreadOrderingGuid, PLARGE_INTEGER Timeout) {
    if (!EnsureRealLoaded() || !g_exports.AvRtCreateThreadOrderingGroup) return FALSE;
    return g_exports.AvRtCreateThreadOrderingGroup(Context, Period, ThreadOrderingGuid, Timeout);
}

BOOL WINAPI AvRtCreateThreadOrderingGroupExA(PHANDLE Context, PLARGE_INTEGER Period, GUID* ThreadOrderingGuid, PLARGE_INTEGER Timeout, LPCSTR TaskName) {
    if (!EnsureRealLoaded() || !g_exports.AvRtCreateThreadOrderingGroupExA) return FALSE;
    return g_exports.AvRtCreateThreadOrderingGroupExA(Context, Period, ThreadOrderingGuid, Timeout, TaskName);
}

BOOL WINAPI AvRtCreateThreadOrderingGroupExW(PHANDLE Context, PLARGE_INTEGER Period, GUID* ThreadOrderingGuid, PLARGE_INTEGER Timeout, LPCWSTR TaskName) {
    if (!EnsureRealLoaded() || !g_exports.AvRtCreateThreadOrderingGroupExW) return FALSE;
    return g_exports.AvRtCreateThreadOrderingGroupExW(Context, Period, ThreadOrderingGuid, Timeout, TaskName);
}

BOOL WINAPI AvRtDeleteThreadOrderingGroup(HANDLE Context) {
    if (!EnsureRealLoaded() || !g_exports.AvRtDeleteThreadOrderingGroup) return FALSE;
    return g_exports.AvRtDeleteThreadOrderingGroup(Context);
}

BOOL WINAPI AvRtJoinThreadOrderingGroup(PHANDLE Context, GUID* ThreadOrderingGuid, BOOL Before) {
    if (!EnsureRealLoaded() || !g_exports.AvRtJoinThreadOrderingGroup) return FALSE;
    return g_exports.AvRtJoinThreadOrderingGroup(Context, ThreadOrderingGuid, Before);
}

BOOL WINAPI AvRtLeaveThreadOrderingGroup(HANDLE Context) {
    if (!EnsureRealLoaded() || !g_exports.AvRtLeaveThreadOrderingGroup) return FALSE;
    return g_exports.AvRtLeaveThreadOrderingGroup(Context);
}

BOOL WINAPI AvRtWaitOnThreadOrderingGroup(HANDLE Context) {
    if (!EnsureRealLoaded() || !g_exports.AvRtWaitOnThreadOrderingGroup) return FALSE;
    return g_exports.AvRtWaitOnThreadOrderingGroup(Context);
}

HANDLE WINAPI AvSetMmMaxThreadCharacteristicsA(LPCSTR FirstTask, LPCSTR SecondTask, LPDWORD TaskIndex) {
    if (!EnsureRealLoaded() || !g_exports.AvSetMmMaxThreadCharacteristicsA) return nullptr;
    return g_exports.AvSetMmMaxThreadCharacteristicsA(FirstTask, SecondTask, TaskIndex);
}

HANDLE WINAPI AvSetMmMaxThreadCharacteristicsW(LPCWSTR FirstTask, LPCWSTR SecondTask, LPDWORD TaskIndex) {
    if (!EnsureRealLoaded() || !g_exports.AvSetMmMaxThreadCharacteristicsW) return nullptr;
    return g_exports.AvSetMmMaxThreadCharacteristicsW(FirstTask, SecondTask, TaskIndex);
}

HANDLE WINAPI AvSetMmThreadCharacteristicsA(LPCSTR TaskName, LPDWORD TaskIndex) {
    if (!EnsureRealLoaded() || !g_exports.AvSetMmThreadCharacteristicsA) return nullptr;
    return g_exports.AvSetMmThreadCharacteristicsA(TaskName, TaskIndex);
}

HANDLE WINAPI AvSetMmThreadCharacteristicsW(LPCWSTR TaskName, LPDWORD TaskIndex) {
    if (!EnsureRealLoaded() || !g_exports.AvSetMmThreadCharacteristicsW) return nullptr;
    return g_exports.AvSetMmThreadCharacteristicsW(TaskName, TaskIndex);
}

BOOL WINAPI AvSetMmThreadPriority(HANDLE AvrtHandle, int Priority) {
    if (!EnsureRealLoaded() || !g_exports.AvSetMmThreadPriority) return FALSE;
    return g_exports.AvSetMmThreadPriority(AvrtHandle, Priority);
}

uintptr_t WINAPI AvSetMultimediaMode(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6) {
    if (!EnsureRealLoaded() || !g_exports.AvSetMultimediaMode) return 0;
    return g_exports.AvSetMultimediaMode(a1, a2, a3, a4, a5, a6);
}

uintptr_t WINAPI AvTaskIndexYield(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6) {
    if (!EnsureRealLoaded() || !g_exports.AvTaskIndexYield) return 0;
    return g_exports.AvTaskIndexYield(a1, a2, a3, a4, a5, a6);
}

uintptr_t WINAPI AvTaskIndexYieldCancel(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6) {
    if (!EnsureRealLoaded() || !g_exports.AvTaskIndexYieldCancel) return 0;
    return g_exports.AvTaskIndexYieldCancel(a1, a2, a3, a4, a5, a6);
}

uintptr_t WINAPI AvThreadOpenTaskIndex(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6) {
    if (!EnsureRealLoaded() || !g_exports.AvThreadOpenTaskIndex) return 0;
    return g_exports.AvThreadOpenTaskIndex(a1, a2, a3, a4, a5, a6);
}

} // extern "C"
