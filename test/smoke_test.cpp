#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>

using FnAvSetMmThreadCharacteristicsW = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
using FnAvSetMmThreadPriority         = BOOL(WINAPI*)(HANDLE, int);
using FnAvQuerySystemResponsiveness   = BOOL(WINAPI*)(HANDLE, PULONG);
using FnAvRevertMmThreadCharacteristics = BOOL(WINAPI*)(HANDLE);

int main() {
    wchar_t dllPath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, dllPath, MAX_PATH);
    wchar_t* slash = wcsrchr(dllPath, L'\\');
    if (slash) *(slash + 1) = L'\0';
    wcscat_s(dllPath, L"avrt.dll");

    HMODULE hAvrt = LoadLibraryW(dllPath);
    if (!hAvrt) {
        std::printf("FAIL: LoadLibraryW(%ls) failed, err=%lu\n", dllPath, GetLastError());
        return 1;
    }

    static const char* kAllExports[] = {
        "AvCreateTaskIndex",
        "AvQuerySystemResponsiveness",
        "AvQueryTaskIndexValue",
        "AvRevertMmThreadCharacteristics",
        "AvRtCreateThreadOrderingGroup",
        "AvRtCreateThreadOrderingGroupExA",
        "AvRtCreateThreadOrderingGroupExW",
        "AvRtDeleteThreadOrderingGroup",
        "AvRtJoinThreadOrderingGroup",
        "AvRtLeaveThreadOrderingGroup",
        "AvRtWaitOnThreadOrderingGroup",
        "AvSetMmMaxThreadCharacteristicsA",
        "AvSetMmMaxThreadCharacteristicsW",
        "AvSetMmThreadCharacteristicsA",
        "AvSetMmThreadCharacteristicsW",
        "AvSetMmThreadPriority",
        "AvSetMultimediaMode",
        "AvTaskIndexYield",
        "AvTaskIndexYieldCancel",
        "AvThreadOpenTaskIndex",
    };

    for (const char* name : kAllExports) {
        if (!GetProcAddress(hAvrt, name)) {
            std::printf("FAIL: missing export %s\n", name);
            FreeLibrary(hAvrt);
            return 2;
        }
    }

    auto pSetChar  = reinterpret_cast<FnAvSetMmThreadCharacteristicsW>(GetProcAddress(hAvrt, "AvSetMmThreadCharacteristicsW"));
    auto pSetPrio  = reinterpret_cast<FnAvSetMmThreadPriority>(GetProcAddress(hAvrt, "AvSetMmThreadPriority"));
    auto pQueryRsp = reinterpret_cast<FnAvQuerySystemResponsiveness>(GetProcAddress(hAvrt, "AvQuerySystemResponsiveness"));
    auto pRevert   = reinterpret_cast<FnAvRevertMmThreadCharacteristics>(GetProcAddress(hAvrt, "AvRevertMmThreadCharacteristics"));

    // 1. Verify invalid handle forwarding to real System32\avrt.dll
    SetLastError(0);
    BOOL badRevert = pRevert(nullptr);
    DWORD badErr = GetLastError();
    if (badRevert != FALSE || badErr != ERROR_INVALID_HANDLE) {
        std::printf("FAIL: AvRevertMmThreadCharacteristics(nullptr) returned %d, err=%lu (expected 0, %lu)\n",
                    badRevert, badErr, static_cast<unsigned long>(ERROR_INVALID_HANDLE));
        FreeLibrary(hAvrt);
        return 3;
    }

    // 2. Test full MMCSS registration cycle when service is available
    DWORD taskIdx = 0;
    SetLastError(0);
    HANDLE hTask = pSetChar(L"Pro Audio", &taskIdx);
    if (hTask) {
        BOOL prioOk = pSetPrio(hTask, 2 /* AVRT_PRIORITY_CRITICAL */);
        ULONG resp = 0;
        BOOL respOk = pQueryRsp(hTask, &resp);
        BOOL revOk = pRevert(hTask);
        if (!prioOk || !revOk) {
            std::printf("FAIL: MMCSS cycle failed (prioOk=%d, respOk=%d, revOk=%d, err=%lu)\n",
                        prioOk, respOk, revOk, GetLastError());
            FreeLibrary(hAvrt);
            return 4;
        }
        std::printf("PASS: avrt.dll proxy verified (20/20 exports, taskIdx=%lu, respOk=%d, resp=%lu%%)\n",
                    taskIdx, respOk, resp);
    } else {
        DWORD err = GetLastError();
        if (err == ERROR_SERVICE_NOT_ACTIVE || err == ERROR_PRIVILEGE_NOT_HELD || err == ERROR_INVALID_TASK_NAME) {
            std::printf("PASS: avrt.dll proxy verified (20/20 exports, invalid-handle fwd OK, MMCSS unavailable err=%lu)\n", err);
        } else {
            std::printf("FAIL: AvSetMmThreadCharacteristicsW failed unexpectedly, err=%lu\n", err);
            FreeLibrary(hAvrt);
            return 5;
        }
    }

    FreeLibrary(hAvrt);
    return 0;
}
