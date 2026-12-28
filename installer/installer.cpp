#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

constexpr int IDC_COMBO_PATH  = 201;
constexpr int IDC_BTN_BROWSE  = 202;
constexpr int IDC_LBL_STATUS  = 203;
constexpr int IDC_BTN_INSTALL = 204;
constexpr int IDC_BTN_UNINST  = 205;
constexpr int IDC_BTN_REFRESH = 206;
constexpr int IDC_BTN_LOGS    = 207;

enum class DllState {
    NotInstalled,
    InstalledAZLB,
    LegacyVersionDll,
    OtherAvrtDll,
};

struct AbletonInstall {
    std::wstring programDir;
    std::wstring exeName;
    std::wstring exeVersion;
    DllState     dllState = DllState::NotInstalled;
};

HFONT                        g_fontUI      = nullptr;
HFONT                        g_fontBold    = nullptr;
HWND                         g_hwndMain    = nullptr;
HWND                         g_comboPath   = nullptr;
HWND                         g_lblStatus   = nullptr;
HWND                         g_btnInstall  = nullptr;
HWND                         g_btnUninst   = nullptr;
std::vector<AbletonInstall>  g_installs;

std::wstring ToLower(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(towlower(ch));
    return s;
}

std::wstring TrimTrailingSlashes(std::wstring s) {
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) {
        s.pop_back();
    }
    return s;
}

bool ContainsCaseInsensitive(const std::wstring& hay, const std::wstring& needle) {
    return ToLower(hay).find(ToLower(needle)) != std::wstring::npos;
}

bool ContainsAsciiMarker(const std::vector<uint8_t>& bytes, const char* marker) {
    const size_t mlen = std::strlen(marker);
    if (bytes.size() < mlen) return false;
    auto it = std::search(bytes.begin(), bytes.end(), marker, marker + mlen);
    return it != bytes.end();
}

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 64LL * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD read = 0;
    BOOL ok = ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &read, nullptr);
    CloseHandle(h);
    return ok && read == out.size();
}

DllState InspectDllState(const std::wstring& dir) {
    const std::wstring avrtPath = dir + L"\\avrt.dll";
    DWORD avrtAttrs = GetFileAttributesW(avrtPath.c_str());
    if (avrtAttrs != INVALID_FILE_ATTRIBUTES && !(avrtAttrs & FILE_ATTRIBUTE_DIRECTORY)) {
        std::vector<uint8_t> bytes;
        if (ReadFileBytes(avrtPath, bytes) && ContainsAsciiMarker(bytes, "AbletonZeroLatencyBypass")) {
            return DllState::InstalledAZLB;
        }
        return DllState::OtherAvrtDll;
    }

    const std::wstring verPath = dir + L"\\version.dll";
    DWORD verAttrs = GetFileAttributesW(verPath.c_str());
    if (verAttrs != INVALID_FILE_ATTRIBUTES && !(verAttrs & FILE_ATTRIBUTE_DIRECTORY)) {
        std::vector<uint8_t> bytes;
        if (ReadFileBytes(verPath, bytes) && ContainsAsciiMarker(bytes, "AbletonZeroLatencyBypass")) {
            return DllState::LegacyVersionDll;
        }
    }
    return DllState::NotInstalled;
}

bool HasLegacyAzlbVersionDll(const std::wstring& dir) {
    const std::wstring verPath = dir + L"\\version.dll";
    DWORD attrs = GetFileAttributesW(verPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }
    std::vector<uint8_t> bytes;
    return ReadFileBytes(verPath, bytes) && ContainsAsciiMarker(bytes, "AbletonZeroLatencyBypass");
}

std::wstring ReadExeVersion(const std::wstring& exePath) {
    DWORD dummy = 0;
    DWORD sz = GetFileVersionInfoSizeW(exePath.c_str(), &dummy);
    if (sz == 0) return L"Unknown";
    std::vector<uint8_t> buf(sz);
    if (!GetFileVersionInfoW(exePath.c_str(), 0, sz, buf.data())) return L"Unknown";

    struct LangAndCodePage {
        WORD wLanguage;
        WORD wCodePage;
    };
    LangAndCodePage* trans = nullptr;
    UINT transBytes = 0;
    if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation",
                       reinterpret_cast<LPVOID*>(&trans), &transBytes) &&
        trans && transBytes >= sizeof(LangAndCodePage)) {
        const wchar_t* keys[] = { L"ProductVersion", L"FileVersion" };
        for (const wchar_t* key : keys) {
            wchar_t subBlock[128] = {};
            swprintf_s(subBlock, L"\\StringFileInfo\\%04x%04x\\%s",
                       trans[0].wLanguage, trans[0].wCodePage, key);
            wchar_t* strVal = nullptr;
            UINT strLen = 0;
            if (VerQueryValueW(buf.data(), subBlock, reinterpret_cast<LPVOID*>(&strVal), &strLen) &&
                strVal && strLen > 0 && wcscmp(strVal, L"1.0.0.1") != 0) {
                return std::wstring(strVal);
            }
        }
    }

    VS_FIXEDFILEINFO* ffi = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\", reinterpret_cast<LPVOID*>(&ffi), &len) || !ffi) {
        return L"Unknown";
    }
    wchar_t ver[64] = {};
    swprintf_s(ver, L"%u.%u.%u.%u",
               HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
               HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS));
    return ver;
}

bool IsAbletonRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    bool running = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsnicmp(pe.szExeFile, L"Ableton Live", 12) == 0) {
                running = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return running;
}

void TryAddCandidateDir(const std::wstring& rawDir, std::unordered_set<std::wstring>& seen,
                        std::vector<AbletonInstall>& out) {
    std::wstring dir = TrimTrailingSlashes(rawDir);
    if (dir.empty()) return;

    DWORD attrs = GetFileAttributesW(dir.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) return;

    const std::wstring key = ToLower(dir);
    if (seen.count(key)) return;

    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = FindFirstFileW((dir + L"\\Ableton Live*.exe").c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;

    std::wstring exeName;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            exeName = fd.cFileName;
            break;
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    if (exeName.empty()) return;

    seen.insert(key);
    AbletonInstall info;
    info.programDir = dir;
    info.exeName    = exeName;
    info.exeVersion = ReadExeVersion(dir + L"\\" + exeName);
    info.dllState   = InspectDllState(dir);
    out.push_back(std::move(info));
}

void ScanAbletonRoot(const std::wstring& root, std::unordered_set<std::wstring>& seen,
                     std::vector<AbletonInstall>& out) {
    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = FindFirstFileW((root + L"\\Live*").c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            const std::wstring base = root + L"\\" + fd.cFileName;
            TryAddCandidateDir(base + L"\\Program", seen, out);
            TryAddCandidateDir(base, seen, out);
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
}

std::wstring ReadRegString(HKEY hKey, const wchar_t* valueName) {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD type = 0;
    DWORD cb = sizeof(buf);
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS) {
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            return std::wstring(buf);
        }
    }
    return {};
}

void ScanUninstallHive(HKEY root, REGSAM samExtra, std::unordered_set<std::wstring>& seen,
                     std::vector<AbletonInstall>& out) {
    HKEY hUninstall = nullptr;
    if (RegOpenKeyExW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
                      0, KEY_READ | samExtra, &hUninstall) != ERROR_SUCCESS) {
        return;
    }

    DWORD index = 0;
    wchar_t subName[256] = {};
    while (true) {
        DWORD subLen = 256;
        LONG rc = RegEnumKeyExW(hUninstall, index++, subName, &subLen, nullptr, nullptr, nullptr, nullptr);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) continue;

        HKEY hApp = nullptr;
        if (RegOpenKeyExW(hUninstall, subName, 0, KEY_READ | samExtra, &hApp) != ERROR_SUCCESS) continue;

        const std::wstring disp = ReadRegString(hApp, L"DisplayName");
        if (ContainsCaseInsensitive(disp, L"Ableton Live")) {
            std::wstring loc = ReadRegString(hApp, L"InstallLocation");
            if (!loc.empty()) {
                loc = TrimTrailingSlashes(loc);
                TryAddCandidateDir(loc + L"\\Program", seen, out);
                TryAddCandidateDir(loc, seen, out);
            }
            std::wstring icon = ReadRegString(hApp, L"DisplayIcon");
            if (!icon.empty()) {
                if (icon.front() == L'"') {
                    size_t q = icon.find(L'"', 1);
                    if (q != std::wstring::npos) icon = icon.substr(1, q - 1);
                } else {
                    size_t comma = icon.rfind(L',');
                    if (comma != std::wstring::npos) icon = icon.substr(0, comma);
                }
                size_t slash = icon.rfind(L'\\');
                if (slash != std::wstring::npos) {
                    const std::wstring parent = icon.substr(0, slash);
                    TryAddCandidateDir(parent + L"\\Program", seen, out);
                    TryAddCandidateDir(parent, seen, out);
                }
            }
        }
        RegCloseKey(hApp);
    }
    RegCloseKey(hUninstall);
}

std::vector<AbletonInstall> DetectAbletonInstalls() {
    std::unordered_set<std::wstring> seen;
    std::vector<AbletonInstall> out;

    auto envOrDefault = [](const wchar_t* var, const wchar_t* fallback) -> std::wstring {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableW(var, buf, MAX_PATH);
        return (n > 0 && n < MAX_PATH) ? std::wstring(buf) : std::wstring(fallback);
    };

    ScanAbletonRoot(envOrDefault(L"ProgramData", L"C:\\ProgramData") + L"\\Ableton", seen, out);
    ScanAbletonRoot(envOrDefault(L"ProgramFiles", L"C:\\Program Files") + L"\\Ableton", seen, out);
    ScanAbletonRoot(envOrDefault(L"ProgramFiles(x86)", L"C:\\Program Files (x86)") + L"\\Ableton", seen, out);

    ScanUninstallHive(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, seen, out);
    ScanUninstallHive(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, seen, out);
    ScanUninstallHive(HKEY_CURRENT_USER, 0, seen, out);
    return out;
}

std::wstring GetSourceDllPath() {
    wchar_t selfPath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return {};
    std::wstring p(selfPath);
    size_t slash = p.rfind(L'\\');
    if (slash == std::wstring::npos) return {};
    return p.substr(0, slash + 1) + L"avrt.dll";
}

bool ValidateSourceDll(const std::wstring& srcPath, DWORD* outSize) {
    if (outSize) *outSize = 0;
    if (srcPath.empty()) return false;
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(srcPath, bytes)) return false;
    if (!ContainsAsciiMarker(bytes, "AbletonZeroLatencyBypass")) return false;
    if (outSize) *outSize = static_cast<DWORD>(bytes.size());
    return true;
}

std::wstring GetCurrentComboDir() {
    int len = GetWindowTextLengthW(g_comboPath);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(g_comboPath, &s[0], len + 1);
    s.resize(static_cast<size_t>(len));
    return TrimTrailingSlashes(s);
}

const wchar_t* DllStateLabel(DllState st) {
    switch (st) {
        case DllState::InstalledAZLB:    return L"Installed (avrt.dll proxy - v0.3+)";
        case DllState::LegacyVersionDll: return L"Legacy v0.2.x installed (version.dll - click Update Mod to migrate)";
        case DllState::OtherAvrtDll:     return L"Blocked (unknown third-party avrt.dll found)";
        case DllState::NotInstalled:
        default:                         return L"Not installed";
    }
}

void UpdateStatusUI() {
    const std::wstring dir = GetCurrentComboDir();
    if (dir.empty()) {
        SetWindowTextW(g_lblStatus, L"No Ableton Live installation selected. Click Browse... to pick your Ableton Program folder.");
        EnableWindow(g_btnInstall, FALSE);
        EnableWindow(g_btnUninst, FALSE);
        return;
    }

    std::unordered_set<std::wstring> seen;
    std::vector<AbletonInstall> matched;
    TryAddCandidateDir(dir, seen, matched);

    const bool running = IsAbletonRunning();
    wchar_t msg[1024] = {};

    if (matched.empty()) {
        swprintf_s(msg, L"Folder: %s\r\nStatus: Ableton Live*.exe not found in this folder.", dir.c_str());
        EnableWindow(g_btnInstall, FALSE);
        EnableWindow(g_btnUninst, FALSE);
    } else {
        const auto& m = matched[0];
        swprintf_s(msg,
                   L"Executable: %s (v%s)\r\nMod status: %s\r\nProcess: %s",
                   m.exeName.c_str(),
                   m.exeVersion.c_str(),
                   DllStateLabel(m.dllState),
                   running ? L"Ableton Live is RUNNING (close it before installing/uninstalling)" : L"Ready");
        EnableWindow(g_btnInstall, (m.dllState != DllState::OtherAvrtDll) ? TRUE : FALSE);
        EnableWindow(g_btnUninst, (m.dllState == DllState::InstalledAZLB || m.dllState == DllState::LegacyVersionDll) ? TRUE : FALSE);
        SetWindowTextW(g_btnInstall, (m.dllState == DllState::InstalledAZLB || m.dllState == DllState::LegacyVersionDll) ? L"Update Mod" : L"Install Mod");
    }
    SetWindowTextW(g_lblStatus, msg);
}

void RefreshDetectedInstalls() {
    const std::wstring prev = GetCurrentComboDir();
    SendMessageW(g_comboPath, CB_RESETCONTENT, 0, 0);
    g_installs = DetectAbletonInstalls();

    int selectIdx = 0;
    for (size_t i = 0; i < g_installs.size(); ++i) {
        SendMessageW(g_comboPath, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(g_installs[i].programDir.c_str()));
        if (!prev.empty() && ToLower(prev) == ToLower(g_installs[i].programDir)) {
            selectIdx = static_cast<int>(i);
        }
    }
    if (!g_installs.empty()) {
        SendMessageW(g_comboPath, CB_SETCURSEL, static_cast<WPARAM>(selectIdx), 0);
    } else if (!prev.empty()) {
        SetWindowTextW(g_comboPath, prev.c_str());
    }
    UpdateStatusUI();
}

void PromptAdminRelaunch(HWND hwnd) {
    if (MessageBoxW(hwnd,
                    L"Writing to this folder requires Administrator privileges.\n\nRelaunch installer as Administrator?",
                    L"Permission Required", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        wchar_t selfPath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"runas", selfPath, nullptr, nullptr, SW_SHOWNORMAL)) > 32) {
            DestroyWindow(hwnd);
        }
    }
}

void DoInstall(HWND hwnd) {
    const std::wstring dir = GetCurrentComboDir();
    if (dir.empty()) return;
    if (IsAbletonRunning()) {
        MessageBoxW(hwnd, L"Ableton Live is currently running.\nPlease close Ableton Live first, then try again.",
                    L"Ableton Running", MB_OK | MB_ICONWARNING);
        UpdateStatusUI();
        return;
    }

    if (InspectDllState(dir) == DllState::OtherAvrtDll) {
        MessageBoxW(hwnd, L"An unknown third-party avrt.dll already exists in this folder.\nRefusing to overwrite it.",
                    L"Safety Check", MB_OK | MB_ICONERROR);
        return;
    }

    const std::wstring srcPath = GetSourceDllPath();
    DWORD srcSize = 0;
    if (!ValidateSourceDll(srcPath, &srcSize)) {
        MessageBoxW(hwnd,
                    L"Could not find a valid avrt.dll next to AZLB-Installer.exe.\n\nPlease extract the full ZIP archive so avrt.dll and AZLB-Installer.exe are in the same folder.",
                    L"Missing avrt.dll", MB_OK | MB_ICONERROR);
        return;
    }

    const std::wstring dstPath = dir + L"\\avrt.dll";
    if (!CopyFileW(srcPath.c_str(), dstPath.c_str(), FALSE)) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            PromptAdminRelaunch(hwnd);
        } else {
            wchar_t errMsg[256] = {};
            swprintf_s(errMsg, L"Failed to copy avrt.dll to %s (error %lu).", dstPath.c_str(), err);
            MessageBoxW(hwnd, errMsg, L"Install Failed", MB_OK | MB_ICONERROR);
        }
        return;
    }

    bool removedLegacy = false;
    if (HasLegacyAzlbVersionDll(dir)) {
        const std::wstring legacyPath = dir + L"\\version.dll";
        if (DeleteFileW(legacyPath.c_str())) {
            removedLegacy = true;
        }
    }

    UpdateStatusUI();
    MessageBoxW(hwnd,
                removedLegacy
                    ? L"Updated and migrated from legacy version.dll to avrt.dll!\n\nLaunch Ableton Live and use 'ZLB: Smart FL' in the top menu bar (or Ctrl+Alt+Shift+L) to switch modes."
                    : L"Installed successfully!\n\nLaunch Ableton Live and use 'ZLB: Smart FL' in the top menu bar (or Ctrl+Alt+Shift+L) to switch modes.",
                L"Ableton Zero-Latency Bypass", MB_OK | MB_ICONINFORMATION);
}

void DoUninstall(HWND hwnd) {
    const std::wstring dir = GetCurrentComboDir();
    if (dir.empty()) return;
    if (IsAbletonRunning()) {
        MessageBoxW(hwnd, L"Ableton Live is currently running.\nPlease close Ableton Live first, then try again.",
                    L"Ableton Running", MB_OK | MB_ICONWARNING);
        UpdateStatusUI();
        return;
    }

    const DllState st = InspectDllState(dir);
    const bool hasLegacy = HasLegacyAzlbVersionDll(dir);
    if (st != DllState::InstalledAZLB && !hasLegacy) {
        MessageBoxW(hwnd, L"Ableton Zero-Latency Bypass is not installed in this folder.",
                    L"Uninstall", MB_OK | MB_ICONINFORMATION);
        UpdateStatusUI();
        return;
    }

    if (st == DllState::InstalledAZLB) {
        const std::wstring dstPath = dir + L"\\avrt.dll";
        if (!DeleteFileW(dstPath.c_str())) {
            DWORD err = GetLastError();
            if (err == ERROR_ACCESS_DENIED) {
                PromptAdminRelaunch(hwnd);
            } else {
                wchar_t errMsg[256] = {};
                swprintf_s(errMsg, L"Failed to remove %s (error %lu).", dstPath.c_str(), err);
                MessageBoxW(hwnd, errMsg, L"Uninstall Failed", MB_OK | MB_ICONERROR);
            }
            return;
        }
    }

    if (hasLegacy) {
        const std::wstring legacyPath = dir + L"\\version.dll";
        if (!DeleteFileW(legacyPath.c_str())) {
            DWORD err = GetLastError();
            if (err == ERROR_ACCESS_DENIED) {
                PromptAdminRelaunch(hwnd);
            } else {
                wchar_t errMsg[256] = {};
                swprintf_s(errMsg, L"Failed to remove legacy %s (error %lu).", legacyPath.c_str(), err);
                MessageBoxW(hwnd, errMsg, L"Uninstall Failed", MB_OK | MB_ICONERROR);
            }
            return;
        }
    }

    UpdateStatusUI();
    MessageBoxW(hwnd, L"Uninstalled cleanly.", L"Ableton Zero-Latency Bypass", MB_OK | MB_ICONINFORMATION);
}

void DoBrowse(HWND hwnd) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        return;
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(L"Select Ableton Live Program Folder");

    if (SUCCEEDED(dlg->Show(hwnd))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR pszPath = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                std::wstring chosen = TrimTrailingSlashes(pszPath);
                CoTaskMemFree(pszPath);

                // If user picked the parent (e.g. Live 12 Suite) instead of ...\Program, prefer ...\Program if valid
                std::unordered_set<std::wstring> seen;
                std::vector<AbletonInstall> tmp;
                TryAddCandidateDir(chosen + L"\\Program", seen, tmp);
                if (!tmp.empty()) {
                    chosen = tmp[0].programDir;
                }
                SetWindowTextW(g_comboPath, chosen.c_str());
                UpdateStatusUI();
            }
            item->Release();
        }
    }
    dlg->Release();
}

void DoOpenLogs() {
    wchar_t localAppData[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    std::wstring dir = (n > 0 && n < MAX_PATH - 64)
        ? (std::wstring(localAppData) + L"\\AbletonZeroLatencyBypass")
        : L"C:\\AbletonZeroLatencyBypass";
    CreateDirectoryW(dir.c_str(), nullptr);
    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

LRESULT CALLBACK InstallerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            NONCLIENTMETRICSW ncm = {};
            ncm.cbSize = sizeof(ncm);
            SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
            g_fontUI = CreateFontIndirectW(&ncm.lfMessageFont);
            LOGFONTW boldLf = ncm.lfMessageFont;
            boldLf.lfWeight = FW_SEMIBOLD;
            boldLf.lfHeight = MulDiv(boldLf.lfHeight, 115, 100);
            g_fontBold = CreateFontIndirectW(&boldLf);

            auto setFont = [](HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE); };

            HWND hTitle = CreateWindowW(L"STATIC", L"Ableton Zero-Latency Bypass (Live 12 & 13 x64 — Dynamic)",
                                        WS_CHILD | WS_VISIBLE, 18, 16, 480, 24, hwnd, nullptr, nullptr, nullptr);
            setFont(hTitle, g_fontBold);

            HWND hSub = CreateWindowW(L"STATIC", L"Removes PDC latency from disabled plugins without deleting them. Switch modes inside Ableton's top menu bar.",
                                      WS_CHILD | WS_VISIBLE, 18, 42, 485, 32, hwnd, nullptr, nullptr, nullptr);
            setFont(hSub, g_fontUI);

            HWND hLblFolder = CreateWindowW(L"STATIC", L"Ableton Live Program folder:",
                                            WS_CHILD | WS_VISIBLE, 18, 84, 300, 18, hwnd, nullptr, nullptr, nullptr);
            setFont(hLblFolder, g_fontUI);

            g_comboPath = CreateWindowW(L"COMBOBOX", L"",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                                        18, 104, 395, 160, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_COMBO_PATH)),
                                        nullptr, nullptr);
            setFont(g_comboPath, g_fontUI);

            HWND hBrowse = CreateWindowW(L"BUTTON", L"Browse...",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                         422, 103, 86, 25, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_BROWSE)),
                                         nullptr, nullptr);
            setFont(hBrowse, g_fontUI);

            g_lblStatus = CreateWindowW(L"STATIC", L"",
                                        WS_CHILD | WS_VISIBLE | SS_LEFT,
                                        18, 142, 490, 68, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LBL_STATUS)),
                                        nullptr, nullptr);
            setFont(g_lblStatus, g_fontUI);

            g_btnInstall = CreateWindowW(L"BUTTON", L"Install Mod",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                         18, 222, 125, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_INSTALL)),
                                         nullptr, nullptr);
            setFont(g_btnInstall, g_fontUI);

            g_btnUninst = CreateWindowW(L"BUTTON", L"Uninstall",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                        152, 222, 105, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_UNINST)),
                                        nullptr, nullptr);
            setFont(g_btnUninst, g_fontUI);

            HWND hRefresh = CreateWindowW(L"BUTTON", L"Refresh",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                          266, 222, 105, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_REFRESH)),
                                          nullptr, nullptr);
            setFont(hRefresh, g_fontUI);

            HWND hLogs = CreateWindowW(L"BUTTON", L"Open Logs",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                       403, 222, 105, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_LOGS)),
                                       nullptr, nullptr);
            setFont(hLogs, g_fontUI);

            RefreshDetectedInstalls();
            return 0;
        }

        case WM_COMMAND: {
            const int id   = LOWORD(wParam);
            const int code = HIWORD(wParam);
            if (id == IDC_COMBO_PATH && (code == CBN_SELCHANGE || code == CBN_EDITCHANGE)) {
                if (code == CBN_SELCHANGE) {
                    int idx = static_cast<int>(SendMessageW(g_comboPath, CB_GETCURSEL, 0, 0));
                    if (idx >= 0 && idx < static_cast<int>(g_installs.size())) {
                        SetWindowTextW(g_comboPath, g_installs[idx].programDir.c_str());
                    }
                }
                UpdateStatusUI();
            } else if (id == IDC_BTN_BROWSE) {
                DoBrowse(hwnd);
            } else if (id == IDC_BTN_INSTALL) {
                DoInstall(hwnd);
            } else if (id == IDC_BTN_UNINST) {
                DoUninstall(hwnd);
            } else if (id == IDC_BTN_REFRESH) {
                RefreshDetectedInstalls();
            } else if (id == IDC_BTN_LOGS) {
                DoOpenLogs();
            }
            return 0;
        }

        case WM_DESTROY:
            if (g_fontUI) DeleteObject(g_fontUI);
            if (g_fontBold) DeleteObject(g_fontBold);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int RunDetectSelfTest() {
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* dummy = nullptr;
            freopen_s(&dummy, "CONOUT$", "w", stdout);
        }
    }
    const auto list = DetectAbletonInstalls();
    std::printf("Detected Ableton Live installations: %zu\n", list.size());
    for (const auto& item : list) {
        std::printf("  path=%ls | exe=%ls | version=%ls | state=%ls\n",
                    item.programDir.c_str(), item.exeName.c_str(),
                    item.exeVersion.c_str(), DllStateLabel(item.dllState));
    }
    const std::wstring srcPath = GetSourceDllPath();
    DWORD dllSize = 0;
    bool hasSideBySide = ValidateSourceDll(srcPath, &dllSize);
    std::printf("Side-by-side avrt.dll (%ls): %s (%lu bytes)\n",
                srcPath.c_str(), hasSideBySide ? "OK" : "MISSING", dllSize);
    return (hasSideBySide && !list.empty()) ? 0 : 1;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    if (lpCmdLine && wcsstr(lpCmdLine, L"--check-detect") != nullptr) {
        return RunDetectSelfTest();
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = InstallerWndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AZLBInstallerWindow";
    RegisterClassExW(&wc);

    RECT rc = { 0, 0, 526, 272 };
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    g_hwndMain = CreateWindowExW(0, wc.lpszClassName, L"Ableton Zero-Latency Bypass — Installer",
                                 style, x, y, w, h, nullptr, nullptr, hInstance, nullptr);
    if (!g_hwndMain) {
        CoUninitialize();
        return 1;
    }

    ShowWindow(g_hwndMain, nCmdShow);
    UpdateWindow(g_hwndMain);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(g_hwndMain, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
