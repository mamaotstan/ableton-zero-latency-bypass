#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>

namespace {

INIT_ONCE g_initOnce = INIT_ONCE_STATIC_INIT;
HMODULE g_realVersionDll = nullptr;

using FnGetFileVersionInfoA        = BOOL(WINAPI*)(LPCSTR, DWORD, DWORD, LPVOID);
using FnGetFileVersionInfoByHandle = uintptr_t(WINAPI*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using FnGetFileVersionInfoExA      = BOOL(WINAPI*)(DWORD, LPCSTR, DWORD, DWORD, LPVOID);
using FnGetFileVersionInfoExW      = BOOL(WINAPI*)(DWORD, LPCWSTR, DWORD, DWORD, LPVOID);
using FnGetFileVersionInfoSizeA    = DWORD(WINAPI*)(LPCSTR, LPDWORD);
using FnGetFileVersionInfoSizeExA  = DWORD(WINAPI*)(DWORD, LPCSTR, LPDWORD);
using FnGetFileVersionInfoSizeExW  = DWORD(WINAPI*)(DWORD, LPCWSTR, LPDWORD);
using FnGetFileVersionInfoSizeW    = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
using FnGetFileVersionInfoW        = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
using FnVerFindFileA               = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT, LPSTR, PUINT);
using FnVerFindFileW               = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT, LPWSTR, PUINT);
using FnVerInstallFileA            = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT);
using FnVerInstallFileW            = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT);
using FnVerLanguageNameA           = DWORD(WINAPI*)(DWORD, LPSTR, DWORD);
using FnVerLanguageNameW           = DWORD(WINAPI*)(DWORD, LPWSTR, DWORD);
using FnVerQueryValueA             = BOOL(WINAPI*)(LPCVOID, LPCSTR, LPVOID*, PUINT);
using FnVerQueryValueW             = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);

struct RealExports {
    FnGetFileVersionInfoA        GetFileVersionInfoA        = nullptr;
    FnGetFileVersionInfoByHandle GetFileVersionInfoByHandle = nullptr;
    FnGetFileVersionInfoExA      GetFileVersionInfoExA      = nullptr;
    FnGetFileVersionInfoExW      GetFileVersionInfoExW      = nullptr;
    FnGetFileVersionInfoSizeA    GetFileVersionInfoSizeA    = nullptr;
    FnGetFileVersionInfoSizeExA  GetFileVersionInfoSizeExA  = nullptr;
    FnGetFileVersionInfoSizeExW  GetFileVersionInfoSizeExW  = nullptr;
    FnGetFileVersionInfoSizeW    GetFileVersionInfoSizeW    = nullptr;
    FnGetFileVersionInfoW        GetFileVersionInfoW        = nullptr;
    FnVerFindFileA               VerFindFileA               = nullptr;
    FnVerFindFileW               VerFindFileW               = nullptr;
    FnVerInstallFileA            VerInstallFileA            = nullptr;
    FnVerInstallFileW            VerInstallFileW            = nullptr;
    FnVerLanguageNameA           VerLanguageNameA           = nullptr;
    FnVerLanguageNameW           VerLanguageNameW           = nullptr;
    FnVerQueryValueA             VerQueryValueA             = nullptr;
    FnVerQueryValueW             VerQueryValueW             = nullptr;
} g_exports;

template <typename T>
inline void LoadSym(T& dst, const char* name) {
    dst = reinterpret_cast<T>(GetProcAddress(g_realVersionDll, name));
}

BOOL CALLBACK InitRealVersionDll(PINIT_ONCE, PVOID, PVOID*) {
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
    const wchar_t dllName[] = L"version.dll";
    for (UINT i = 0; i < sizeof(dllName) / sizeof(wchar_t); ++i) {
        fullPath[len + i] = dllName[i];
    }

    g_realVersionDll = LoadLibraryW(fullPath);
    if (!g_realVersionDll) {
        return FALSE;
    }

    LoadSym(g_exports.GetFileVersionInfoA,        "GetFileVersionInfoA");
    LoadSym(g_exports.GetFileVersionInfoByHandle, "GetFileVersionInfoByHandle");
    LoadSym(g_exports.GetFileVersionInfoExA,      "GetFileVersionInfoExA");
    LoadSym(g_exports.GetFileVersionInfoExW,      "GetFileVersionInfoExW");
    LoadSym(g_exports.GetFileVersionInfoSizeA,    "GetFileVersionInfoSizeA");
    LoadSym(g_exports.GetFileVersionInfoSizeExA,  "GetFileVersionInfoSizeExA");
    LoadSym(g_exports.GetFileVersionInfoSizeExW,  "GetFileVersionInfoSizeExW");
    LoadSym(g_exports.GetFileVersionInfoSizeW,    "GetFileVersionInfoSizeW");
    LoadSym(g_exports.GetFileVersionInfoW,        "GetFileVersionInfoW");
    LoadSym(g_exports.VerFindFileA,               "VerFindFileA");
    LoadSym(g_exports.VerFindFileW,               "VerFindFileW");
    LoadSym(g_exports.VerInstallFileA,            "VerInstallFileA");
    LoadSym(g_exports.VerInstallFileW,            "VerInstallFileW");
    LoadSym(g_exports.VerLanguageNameA,           "VerLanguageNameA");
    LoadSym(g_exports.VerLanguageNameW,           "VerLanguageNameW");
    LoadSym(g_exports.VerQueryValueA,             "VerQueryValueA");
    LoadSym(g_exports.VerQueryValueW,             "VerQueryValueW");
    return TRUE;
}

inline bool EnsureRealLoaded() {
    InitOnceExecuteOnce(&g_initOnce, InitRealVersionDll, nullptr, nullptr);
    return g_realVersionDll != nullptr;
}

} // namespace

extern "C" {

BOOL WINAPI GetFileVersionInfoA(LPCSTR lptstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoA) return FALSE;
    return g_exports.GetFileVersionInfoA(lptstrFilename, dwHandle, dwLen, lpData);
}

uintptr_t WINAPI GetFileVersionInfoByHandle(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoByHandle) return 0;
    return g_exports.GetFileVersionInfoByHandle(a1, a2, a3, a4);
}

BOOL WINAPI GetFileVersionInfoExA(DWORD dwFlags, LPCSTR lpwstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoExA) return FALSE;
    return g_exports.GetFileVersionInfoExA(dwFlags, lpwstrFilename, dwHandle, dwLen, lpData);
}

BOOL WINAPI GetFileVersionInfoExW(DWORD dwFlags, LPCWSTR lpwstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoExW) return FALSE;
    return g_exports.GetFileVersionInfoExW(dwFlags, lpwstrFilename, dwHandle, dwLen, lpData);
}

DWORD WINAPI GetFileVersionInfoSizeA(LPCSTR lptstrFilename, LPDWORD lpdwHandle) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoSizeA) return 0;
    return g_exports.GetFileVersionInfoSizeA(lptstrFilename, lpdwHandle);
}

DWORD WINAPI GetFileVersionInfoSizeExA(DWORD dwFlags, LPCSTR lpwstrFilename, LPDWORD lpdwHandle) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoSizeExA) return 0;
    return g_exports.GetFileVersionInfoSizeExA(dwFlags, lpwstrFilename, lpdwHandle);
}

DWORD WINAPI GetFileVersionInfoSizeExW(DWORD dwFlags, LPCWSTR lpwstrFilename, LPDWORD lpdwHandle) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoSizeExW) return 0;
    return g_exports.GetFileVersionInfoSizeExW(dwFlags, lpwstrFilename, lpdwHandle);
}

DWORD WINAPI GetFileVersionInfoSizeW(LPCWSTR lptstrFilename, LPDWORD lpdwHandle) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoSizeW) return 0;
    return g_exports.GetFileVersionInfoSizeW(lptstrFilename, lpdwHandle);
}

BOOL WINAPI GetFileVersionInfoW(LPCWSTR lptstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    if (!EnsureRealLoaded() || !g_exports.GetFileVersionInfoW) return FALSE;
    return g_exports.GetFileVersionInfoW(lptstrFilename, dwHandle, dwLen, lpData);
}

DWORD WINAPI VerFindFileA(DWORD uFlags, LPCSTR szFileName, LPCSTR szWinDir, LPCSTR szAppDir, LPSTR szCurDir, PUINT puCurDirLen, LPSTR szDestDir, PUINT puDestDirLen) {
    if (!EnsureRealLoaded() || !g_exports.VerFindFileA) return 0;
    return g_exports.VerFindFileA(uFlags, szFileName, szWinDir, szAppDir, szCurDir, puCurDirLen, szDestDir, puDestDirLen);
}

DWORD WINAPI VerFindFileW(DWORD uFlags, LPCWSTR szFileName, LPCWSTR szWinDir, LPCWSTR szAppDir, LPWSTR szCurDir, PUINT puCurDirLen, LPWSTR szDestDir, PUINT puDestDirLen) {
    if (!EnsureRealLoaded() || !g_exports.VerFindFileW) return 0;
    return g_exports.VerFindFileW(uFlags, szFileName, szWinDir, szAppDir, szCurDir, puCurDirLen, szDestDir, puDestDirLen);
}

DWORD WINAPI VerInstallFileA(DWORD uFlags, LPCSTR szSrcFileName, LPCSTR szDestFileName, LPCSTR szSrcDir, LPCSTR szDestDir, LPCSTR szCurDir, LPSTR szTmpFile, PUINT puTmpFileLen) {
    if (!EnsureRealLoaded() || !g_exports.VerInstallFileA) return 0;
    return g_exports.VerInstallFileA(uFlags, szSrcFileName, szDestFileName, szSrcDir, szDestDir, szCurDir, szTmpFile, puTmpFileLen);
}

DWORD WINAPI VerInstallFileW(DWORD uFlags, LPCWSTR szSrcFileName, LPCWSTR szDestFileName, LPCWSTR szSrcDir, LPCWSTR szDestDir, LPCWSTR szCurDir, LPWSTR szTmpFile, PUINT puTmpFileLen) {
    if (!EnsureRealLoaded() || !g_exports.VerInstallFileW) return 0;
    return g_exports.VerInstallFileW(uFlags, szSrcFileName, szDestFileName, szSrcDir, szDestDir, szCurDir, szTmpFile, puTmpFileLen);
}

DWORD WINAPI VerLanguageNameA(DWORD wLang, LPSTR szLang, DWORD cchLang) {
    if (!EnsureRealLoaded() || !g_exports.VerLanguageNameA) return 0;
    return g_exports.VerLanguageNameA(wLang, szLang, cchLang);
}

DWORD WINAPI VerLanguageNameW(DWORD wLang, LPWSTR szLang, DWORD cchLang) {
    if (!EnsureRealLoaded() || !g_exports.VerLanguageNameW) return 0;
    return g_exports.VerLanguageNameW(wLang, szLang, cchLang);
}

BOOL WINAPI VerQueryValueA(LPCVOID pBlock, LPCSTR lpSubBlock, LPVOID* lplpBuffer, PUINT puLen) {
    if (!EnsureRealLoaded() || !g_exports.VerQueryValueA) return FALSE;
    return g_exports.VerQueryValueA(pBlock, lpSubBlock, lplpBuffer, puLen);
}

BOOL WINAPI VerQueryValueW(LPCVOID pBlock, LPCWSTR lpSubBlock, LPVOID* lplpBuffer, PUINT puLen) {
    if (!EnsureRealLoaded() || !g_exports.VerQueryValueW) return FALSE;
    return g_exports.VerQueryValueW(pBlock, lpSubBlock, lplpBuffer, puLen);
}

} // extern "C"
