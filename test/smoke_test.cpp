#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdio>
#include <vector>
#include <cstdint>

using FnGetFileVersionInfoSizeW = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
using FnGetFileVersionInfoW     = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
using FnVerQueryValueW          = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);

int main() {
    wchar_t dllPath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, dllPath, MAX_PATH);
    wchar_t* slash = wcsrchr(dllPath, L'\\');
    if (slash) *(slash + 1) = L'\0';
    wcscat_s(dllPath, L"version.dll");

    HMODULE hVer = LoadLibraryW(dllPath);
    if (!hVer) {
        std::printf("FAIL: LoadLibraryW(%ls) failed, err=%lu\n", dllPath, GetLastError());
        return 1;
    }

    auto pSize  = reinterpret_cast<FnGetFileVersionInfoSizeW>(GetProcAddress(hVer, "GetFileVersionInfoSizeW"));
    auto pInfo  = reinterpret_cast<FnGetFileVersionInfoW>(GetProcAddress(hVer, "GetFileVersionInfoW"));
    auto pQuery = reinterpret_cast<FnVerQueryValueW>(GetProcAddress(hVer, "VerQueryValueW"));

    if (!pSize || !pInfo || !pQuery) {
        std::printf("FAIL: GetProcAddress missing export(s)\n");
        FreeLibrary(hVer);
        return 2;
    }

    const wchar_t* target = L"C:\\Windows\\System32\\notepad.exe";
    DWORD dummy = 0;
    DWORD sz = pSize(target, &dummy);
    if (sz == 0) {
        std::printf("FAIL: GetFileVersionInfoSizeW returned 0, err=%lu\n", GetLastError());
        FreeLibrary(hVer);
        return 3;
    }

    std::vector<uint8_t> buf(sz);
    if (!pInfo(target, 0, sz, buf.data())) {
        std::printf("FAIL: GetFileVersionInfoW failed, err=%lu\n", GetLastError());
        FreeLibrary(hVer);
        return 4;
    }

    VS_FIXEDFILEINFO* ffi = nullptr;
    UINT ffiLen = 0;
    if (!pQuery(buf.data(), L"\\", reinterpret_cast<LPVOID*>(&ffi), &ffiLen) || !ffi) {
        std::printf("FAIL: VerQueryValueW failed\n");
        FreeLibrary(hVer);
        return 5;
    }

    std::printf("PASS: notepad.exe version via proxy version.dll = %u.%u.%u.%u (sz=%lu)\n",
                HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
                HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS), sz);

    FreeLibrary(hVer);
    return 0;
}
