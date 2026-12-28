#include "pdc_mod.h"
#include "hook.h"
#include "menu_ui.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace azlb {

namespace {

// Verified AOB signatures shared across Ableton Live 12.3.5, 12.4.25, & 13.0b25 (x64)
constexpr const char* kSigDisconnectModel =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 50 48 8B A9 38 01 00 00 48 8D B1 A8 00";
constexpr size_t kPrologueDisconnectModel = 15;

constexpr const char* kSigNeedsUpdate =
    "48 89 5C 24 08 57 48 83 EC 20 80 B9 42 01 00 00 00 75 ?? 80 B9 43 01 00 00 00 75 ?? 48 83 B9 48";
constexpr size_t kPrologueNeedsUpdate = 17;

constexpr const char* kSigResetLatency =
    "40 53 48 83 EC 20 48 8B 99 00 01 00 00 48 85 DB 74 ?? 48 8B 01 FF 90 90 01 00 00 48 8B 88 88 00";
constexpr size_t kPrologueResetLatency = 16;

// Shared struct offsets
constexpr size_t kOffUnitDevice             = 0xA8;
constexpr size_t kOffModuleParent           = 0x40;
constexpr size_t kOffModuleLatNode          = 0x100;
constexpr size_t kOffLatNodeOwnLatency      = 0x5C;
constexpr size_t kOffLatNodeEffLatency      = 0x60;
constexpr size_t kOffSolverNeedsLatencyCalc = 0x143;
constexpr size_t kOffPropBoolValue          = 0x68;

struct DeviceOffsets {
    size_t offIsActiveProp;
    size_t offOnParam;
    size_t offParamTimeable;
    size_t offTimeableAutoState;
};

struct VersionProfile {
    const char*   name;
    const char*   sigConnectModel;
    size_t        prologueConnectModel;
    DeviceOffsets offsets;
};

constexpr VersionProfile kProfiles[] = {
    {
        "Live 12 (12.3.5)",
        "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 89 91 A8 00 00 00 48 8B F9 48 8B 89 80 00 00 00",
        15,
        { 0x158, 0x128, 0x1E8, 0xF8 }
    },
    {
        "Live 12 (12.4)",
        "40 56 57 48 83 EC 58 48 89 91 A8 00 00 00 48 8B F1 48 8B 89 80 00 00 00 48 8B 92 28 01 00 00",
        14,
        { 0x158, 0x128, 0x1E8, 0xF8 }
    },
    {
        "Live 13 Beta (13.0b25)",
        "40 56 57 48 83 EC 58 48 89 91 A8 00 00 00 48 8B F1 48 8B 89 80 00 00 00 48 8B 92 08 01 00 00",
        14,
        { 0x138, 0x108, 0x1F0, 0xFC }
    },
};

DeviceOffsets g_offsets = kProfiles[0].offsets;

struct DeviceEntry {
    void* unit         = nullptr;
    void* device       = nullptr;
    bool  lastWantZero = false;
};

using FnConnectModel    = void(__fastcall*)(void* unit, void* device);
using FnDisconnectModel = void(__fastcall*)(void* unit, void* device);
using FnNeedsUpdate     = bool(__fastcall*)(void* solver);
using FnResetLatency    = void(__fastcall*)(void* module);

InlineHook g_hookConnect;
InlineHook g_hookDisconnect;
InlineHook g_hookNeedsUpdate;
InlineHook g_hookResetLatency;

FnConnectModel    g_origConnect      = nullptr;
FnDisconnectModel g_origDisconnect   = nullptr;
FnNeedsUpdate     g_origNeedsUpdate  = nullptr;
FnResetLatency    g_origResetLatency = nullptr;

SRWLOCK                  g_devicesLock = SRWLOCK_INIT;
std::vector<DeviceEntry> g_devices;

std::atomic<int>  g_mode{ static_cast<int>(BypassMode::StudioSmartFL) };
std::atomic<int>  g_lastStudioMode{ static_cast<int>(BypassMode::StudioSmartFL) };
std::atomic<bool> g_forceRecalc{ false };
std::atomic<int>  g_zeroLogBudget{ 16 };
std::atomic<bool> g_stopping{ false };

SRWLOCK g_logLock = SRWLOCK_INIT;
wchar_t g_configDir[MAX_PATH]  = {};
wchar_t g_configPath[MAX_PATH] = {};
wchar_t g_logPath[MAX_PATH]    = {};

// --- Pure SEH helpers (no C++ objects inside so /EHsc compiles cleanly) ---

inline bool IsPlausiblePtr(const void* p) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return addr >= 0x10000ULL && addr < 0x00007FFFFFFFFFFFULL && (addr & 0x3ULL) == 0;
}

bool SafeReadPtr(const void* base, size_t offset, void** out) {
    if (!IsPlausiblePtr(base) || !out) return false;
    __try {
        *out = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + offset);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = nullptr;
        return false;
    }
}

bool SafeReadU8(const void* base, size_t offset, uint8_t* out) {
    if (!IsPlausiblePtr(base) || !out) return false;
    __try {
        *out = *(static_cast<const uint8_t*>(base) + offset);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = 0;
        return false;
    }
}

bool SafeReadI32(const void* base, size_t offset, int32_t* out) {
    if (!IsPlausiblePtr(base) || !out) return false;
    __try {
        *out = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(base) + offset);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = 0;
        return false;
    }
}

bool SafeWriteU8(void* base, size_t offset, uint8_t val) {
    if (!IsPlausiblePtr(base)) return false;
    __try {
        *(static_cast<uint8_t*>(base) + offset) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteI32(void* base, size_t offset, int32_t val) {
    if (!IsPlausiblePtr(base)) return false;
    __try {
        *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(base) + offset) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// --- Paths, config, logging ---

void InitPaths() {
    wchar_t localAppData[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 64) {
        swprintf_s(g_configDir, MAX_PATH, L"%s\\AbletonZeroLatencyBypass", localAppData);
    } else {
        swprintf_s(g_configDir, MAX_PATH, L"C:\\AbletonZeroLatencyBypass");
    }
    CreateDirectoryW(g_configDir, nullptr);
    swprintf_s(g_configPath, MAX_PATH, L"%s\\config.ini", g_configDir);
    swprintf_s(g_logPath, MAX_PATH, L"%s\\azlb.log", g_configDir);

    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (GetFileAttributesExW(g_logPath, GetFileExInfoStandard, &fad)) {
        constexpr DWORD kMaxLogBytes = 512 * 1024;
        if (fad.nFileSizeHigh > 0 || fad.nFileSizeLow > kMaxLogBytes) {
            wchar_t oldLogPath[MAX_PATH] = {};
            swprintf_s(oldLogPath, MAX_PATH, L"%s\\azlb.old.log", g_configDir);
            MoveFileExW(g_logPath, oldLogPath, MOVEFILE_REPLACE_EXISTING);
        }
    }
}

void LoadConfig() {
    int mode = GetPrivateProfileIntW(L"Settings", L"Mode", 0, g_configPath);
    if (mode < 0 || mode > 2) mode = 0;

    int lastStudio = GetPrivateProfileIntW(L"Settings", L"LastStudioMode", 0, g_configPath);
    if (lastStudio != 0 && lastStudio != 1) lastStudio = 0;
    if (mode == 0 || mode == 1) lastStudio = mode;

    g_mode.store(mode, std::memory_order_release);
    g_lastStudioMode.store(lastStudio, std::memory_order_release);
}

void SaveConfig() {
    wchar_t buf[16] = {};
    swprintf_s(buf, 16, L"%d", g_mode.load(std::memory_order_relaxed));
    WritePrivateProfileStringW(L"Settings", L"Mode", buf, g_configPath);

    swprintf_s(buf, 16, L"%d", g_lastStudioMode.load(std::memory_order_relaxed));
    WritePrivateProfileStringW(L"Settings", L"LastStudioMode", buf, g_configPath);
}

// --- Device inspection ---

bool IsDeviceActive(void* device) {
    if (!IsPlausiblePtr(device)) return true;
    void* activeProp = nullptr;
    uint8_t isActive = 1;
    if (!SafeReadPtr(device, g_offsets.offIsActiveProp, &activeProp) || !IsPlausiblePtr(activeProp)) {
        return true;
    }
    if (!SafeReadU8(activeProp, kOffPropBoolValue, &isActive)) {
        return true;
    }
    return isActive != 0;
}

bool IsDeviceOnAutomated(void* device) {
    if (!IsPlausiblePtr(device)) return false;
    void* onParam = nullptr;
    if (!SafeReadPtr(device, g_offsets.offOnParam, &onParam) || !IsPlausiblePtr(onParam)) {
        return false;
    }
    void* timeable = nullptr;
    if (!SafeReadPtr(onParam, g_offsets.offParamTimeable, &timeable) || !IsPlausiblePtr(timeable)) {
        return false;
    }
    int32_t rawAuto = 0;
    if (!SafeReadI32(timeable, g_offsets.offTimeableAutoState, &rawAuto)) {
        return false;
    }
    const int32_t autoState = (rawAuto == -99) ? 0 : rawAuto;
    return autoState != 0;
}

bool ComputeShouldZero(void* device, BypassMode mode) {
    if (mode == BypassMode::LiveDefault || !IsPlausiblePtr(device)) {
        return false;
    }
    if (IsDeviceActive(device)) {
        return false;
    }
    if (mode == BypassMode::StudioForceAll) {
        return true;
    }
    return !IsDeviceOnAutomated(device);
}

void* FindDeviceForUnitUnsafe(void* unit) {
    for (const auto& entry : g_devices) {
        if (entry.unit == unit) {
            return entry.device;
        }
    }
    return nullptr;
}

// --- Hooks ---

void __fastcall DetourConnectModel(void* unit, void* device) {
    if (g_origConnect) {
        g_origConnect(unit, device);
    }
    if (g_stopping.load(std::memory_order_relaxed) || !unit) return;

    void* resolvedDevice = device;
    if (!resolvedDevice) {
        SafeReadPtr(unit, kOffUnitDevice, &resolvedDevice);
    }

    const BypassMode mode = GetBypassMode();
    const bool wantZero = ComputeShouldZero(resolvedDevice, mode);

    AcquireSRWLockExclusive(&g_devicesLock);
    bool updated = false;
    for (auto& entry : g_devices) {
        if (entry.unit == unit) {
            entry.device       = resolvedDevice;
            entry.lastWantZero = wantZero;
            updated            = true;
            break;
        }
    }
    if (!updated && resolvedDevice) {
        g_devices.push_back({ unit, resolvedDevice, wantZero });
    }
    ReleaseSRWLockExclusive(&g_devicesLock);
}

void __fastcall DetourDisconnectModel(void* unit, void* device) {
    if (!g_stopping.load(std::memory_order_relaxed) && unit) {
        AcquireSRWLockExclusive(&g_devicesLock);
        for (size_t i = 0; i < g_devices.size(); ++i) {
            if (g_devices[i].unit == unit) {
                g_devices[i] = g_devices.back();
                g_devices.pop_back();
                break;
            }
        }
        ReleaseSRWLockExclusive(&g_devicesLock);
    }

    if (g_origDisconnect) {
        g_origDisconnect(unit, device);
    }
}

bool __fastcall DetourNeedsUpdate(void* solver) {
    PollMenuUI();

    bool res = g_origNeedsUpdate ? g_origNeedsUpdate(solver) : false;
    if (g_stopping.load(std::memory_order_relaxed) || !solver) {
        return res;
    }

    const BypassMode mode = GetBypassMode();
    const bool force = g_forceRecalc.exchange(false, std::memory_order_acq_rel);
    bool stateChanged = false;
    size_t devCount = 0;

    AcquireSRWLockExclusive(&g_devicesLock);
    devCount = g_devices.size();
    for (auto& entry : g_devices) {
        const bool wantZero = ComputeShouldZero(entry.device, mode);
        if (wantZero != entry.lastWantZero) {
            entry.lastWantZero = wantZero;
            stateChanged = true;
        }
    }
    ReleaseSRWLockExclusive(&g_devicesLock);

    if (force || stateChanged) {
        SafeWriteU8(solver, kOffSolverNeedsLatencyCalc, 1);
        g_zeroLogBudget.store(16, std::memory_order_relaxed);
        LogLine("PDC recalc triggered (force=%d, stateChanged=%d, mode=%ls, tracked=%zu)",
                force ? 1 : 0, stateChanged ? 1 : 0, GetModeDisplayName(mode), devCount);
        return true;
    }

    return res;
}

void __fastcall DetourResetLatency(void* module) {
    if (g_origResetLatency) {
        g_origResetLatency(module);
    }
    if (g_stopping.load(std::memory_order_relaxed) || !module) {
        return;
    }

    const BypassMode mode = GetBypassMode();
    if (mode == BypassMode::LiveDefault) {
        return;
    }

    void* latNode = nullptr;
    if (!SafeReadPtr(module, kOffModuleLatNode, &latNode) || !IsPlausiblePtr(latNode)) {
        return;
    }

    int32_t effLatency = 0;
    if (!SafeReadI32(latNode, kOffLatNodeEffLatency, &effLatency) || effLatency <= 0) {
        return;
    }

    void* cur = nullptr;
    if (!SafeReadPtr(module, kOffModuleParent, &cur)) {
        return;
    }

    void* firstInactiveUnit   = nullptr;
    void* firstInactiveDevice = nullptr;
    bool  anyInactive         = false;
    bool  anyInactiveAuto     = false;

    AcquireSRWLockShared(&g_devicesLock);
    for (int hop = 0; hop < 32 && IsPlausiblePtr(cur); ++hop) {
        void* dev = FindDeviceForUnitUnsafe(cur);
        if (dev && !IsDeviceActive(dev)) {
            anyInactive = true;
            if (!firstInactiveDevice) {
                firstInactiveUnit   = cur;
                firstInactiveDevice = dev;
            }
            if (mode == BypassMode::StudioSmartFL && IsDeviceOnAutomated(dev)) {
                anyInactiveAuto = true;
            }
        }
        void* next = nullptr;
        if (!SafeReadPtr(cur, kOffModuleParent, &next) || next == cur) {
            break;
        }
        cur = next;
    }
    const bool shouldZero = anyInactive && (mode == BypassMode::StudioForceAll || !anyInactiveAuto);
    ReleaseSRWLockShared(&g_devicesLock);

    if (shouldZero) {
        SafeWriteI32(latNode, kOffLatNodeEffLatency, 0);
        int32_t ownLat = 0;
        SafeReadI32(latNode, kOffLatNodeOwnLatency, &ownLat);
        if (g_zeroLogBudget.fetch_sub(1, std::memory_order_relaxed) > 0) {
            LogLine("Zeroed PDC: mod=%p unit=%p dev=%p ownLatency=%d samples (eff was %d)",
                    module, firstInactiveUnit, firstInactiveDevice, ownLat, effLatency);
        }
    }
}

bool InstallAllHooks() {
    const VersionProfile* matchedProfile = nullptr;
    void* connectAddr = nullptr;

    for (const auto& prof : kProfiles) {
        size_t matches = 0;
        void* addr = FindUniquePatternInText(prof.sigConnectModel, &matches, true);
        if (addr) {
            matchedProfile = &prof;
            connectAddr    = addr;
            break;
        }
    }

    if (!matchedProfile || !connectAddr) {
        LogLine("ERROR: No matching Ableton Live profile found for ADeviceUnit::ConnectModel");
        return false;
    }

    g_offsets = matchedProfile->offsets;
    LogLine("Matched Ableton profile: %s", matchedProfile->name);

    struct TargetSpec {
        const char* name;
        const char* sig;
        size_t      prologueLen;
        InlineHook* hook;
        void*       detour;
        void**      origOut;
    };

    TargetSpec specs[] = {
        { "ADeviceUnit::ConnectModel",      matchedProfile->sigConnectModel, matchedProfile->prologueConnectModel, &g_hookConnect,      reinterpret_cast<void*>(&DetourConnectModel),    reinterpret_cast<void**>(&g_origConnect) },
        { "ADeviceUnit::DisconnectModel",   kSigDisconnectModel,             kPrologueDisconnectModel,             &g_hookDisconnect,   reinterpret_cast<void*>(&DetourDisconnectModel), reinterpret_cast<void**>(&g_origDisconnect) },
        { "APdcSolver::NeedsUpdate",        kSigNeedsUpdate,                 kPrologueNeedsUpdate,                 &g_hookNeedsUpdate,  reinterpret_cast<void*>(&DetourNeedsUpdate),     reinterpret_cast<void**>(&g_origNeedsUpdate) },
        { "AModule::ResetLatencyForSolver", kSigResetLatency,                kPrologueResetLatency,                &g_hookResetLatency, reinterpret_cast<void*>(&DetourResetLatency),    reinterpret_cast<void**>(&g_origResetLatency) },
    };

    constexpr size_t kNumSpecs = sizeof(specs) / sizeof(specs[0]);
    void* addrs[kNumSpecs] = {};
    addrs[0] = connectAddr;

    // Phase 1: Verify remaining AOB signatures match uniquely before patching anything.
    for (size_t i = 1; i < kNumSpecs; ++i) {
        size_t matches = 0;
        addrs[i] = FindUniquePatternInText(specs[i].sig, &matches, true);
        if (!addrs[i]) {
            LogLine("ERROR: AOB scan failed for %s (matches=%zu)", specs[i].name, matches);
            return false;
        }
    }

    // Phase 2: Install hooks atomically (roll back all if any fails).
    const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    size_t installedCount = 0;

    for (size_t i = 0; i < kNumSpecs; ++i) {
        const uintptr_t rva = reinterpret_cast<uintptr_t>(addrs[i]) - baseAddr;
        if (!InstallInlineHook(*specs[i].hook, addrs[i], specs[i].detour, specs[i].prologueLen, specs[i].origOut)) {
            LogLine("ERROR: InstallInlineHook failed for %s @ RVA 0x%llX",
                    specs[i].name, static_cast<unsigned long long>(rva));
            for (size_t r = installedCount; r > 0; --r) {
                RemoveInlineHook(*specs[r - 1].hook);
                *specs[r - 1].origOut = nullptr;
            }
            return false;
        }
        ++installedCount;
        LogLine("Hooked %s @ %p (RVA 0x%llX)", specs[i].name, addrs[i], static_cast<unsigned long long>(rva));
    }

    return true;
}

} // namespace

void LogLine(const char* fmt, ...) {
    if (!g_logPath[0]) return;

    SYSTEMTIME st = {};
    GetLocalTime(&st);

    char msg[1024] = {};
    va_list ap;
    va_start(ap, fmt);
    vsnprintf_s(msg, sizeof(msg), _TRUNCATE, fmt, ap);
    va_end(ap);

    char line[1152] = {};
    int len = sprintf_s(line, sizeof(line), "[%02u:%02u:%02u.%03u] %s\r\n",
                        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);
    if (len <= 0) return;

    AcquireSRWLockExclusive(&g_logLock);
    HANDLE hFile = CreateFileW(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, line, static_cast<DWORD>(len), &written, nullptr);
        CloseHandle(hFile);
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

BypassMode GetBypassMode() {
    return static_cast<BypassMode>(g_mode.load(std::memory_order_acquire));
}

BypassMode GetLastStudioMode() {
    return static_cast<BypassMode>(g_lastStudioMode.load(std::memory_order_acquire));
}

void SetBypassMode(BypassMode mode, bool triggerRecalc) {
    const int val = static_cast<int>(mode);
    g_mode.store(val, std::memory_order_release);
    if (mode == BypassMode::StudioSmartFL || mode == BypassMode::StudioForceAll) {
        g_lastStudioMode.store(val, std::memory_order_release);
    }
    SaveConfig();
    LogLine("Mode switched to: %ls", GetModeDisplayName(mode));
    if (triggerRecalc) {
        g_forceRecalc.store(true, std::memory_order_release);
    }
    NotifyMenuUIChanged();
}

void ToggleConcertMode() {
    const BypassMode cur = GetBypassMode();
    if (cur == BypassMode::LiveDefault) {
        SetBypassMode(GetLastStudioMode(), true);
    } else {
        SetBypassMode(BypassMode::LiveDefault, true);
    }
}

void RequestForceRecalc() {
    g_forceRecalc.store(true, std::memory_order_release);
    LogLine("Manual PDC recalc requested");
}

const wchar_t* GetModeDisplayName(BypassMode mode) {
    switch (mode) {
        case BypassMode::StudioSmartFL:  return L"Studio (Smart FL)";
        case BypassMode::StudioForceAll: return L"Studio (Force All)";
        case BypassMode::LiveDefault:    return L"Live / Concert Mode (Ableton Default)";
        default:                         return L"Unknown";
    }
}

const wchar_t* GetLogFilePath() {
    return g_logPath;
}

void StartMod() {
    InitPaths();
    LoadConfig();

    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    LogLine("=== AbletonZeroLatencyBypass starting (PID=%lu, exe=%ls) ===",
            GetCurrentProcessId(), exePath);
    LogLine("Loaded config: mode=%ls", GetModeDisplayName(GetBypassMode()));

    if (!InstallAllHooks()) {
        LogLine("Initialization aborted due to hook error (running in passthrough mode).");
        return;
    }

    LogLine("Initialization complete. Native menu bar switcher active; hotkey: Ctrl+Alt+Shift+L");
}

void StopMod() {
    g_stopping.store(true, std::memory_order_release);
    ShutdownMenuUI();
    RemoveInlineHook(g_hookResetLatency);
    RemoveInlineHook(g_hookNeedsUpdate);
    RemoveInlineHook(g_hookDisconnect);
    RemoveInlineHook(g_hookConnect);
    LogLine("=== AbletonZeroLatencyBypass unloaded ===");
}

} // namespace azlb
