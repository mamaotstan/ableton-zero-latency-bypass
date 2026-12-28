#include "pdc_mod.h"
#include "hook.h"
#include "menu_ui.h"
#include "resolver.h"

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
#include <string>
#include <vector>

namespace azlb {

namespace {

enum class TriState : int {
    No      = 0,
    Yes     = 1,
    Unknown = 2,
};

ResolvedOffsets g_offsets = {};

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

// --- Fail-safe 3-state device inspection ---

TriState GetDeviceActiveState(void* device) {
    if (!IsPlausiblePtr(device) || g_offsets.offIsActiveProp == 0 || g_offsets.offPropBoolValue == 0) {
        return TriState::Unknown;
    }
    void* activeProp = nullptr;
    if (!SafeReadPtr(device, g_offsets.offIsActiveProp, &activeProp) || !IsPlausiblePtr(activeProp)) {
        return TriState::Unknown;
    }
    uint8_t isActive = 0;
    if (!SafeReadU8(activeProp, g_offsets.offPropBoolValue, &isActive)) {
        return TriState::Unknown;
    }
    return isActive != 0 ? TriState::Yes : TriState::No;
}

TriState GetDeviceOnAutomatedState(void* device) {
    if (!IsPlausiblePtr(device) ||
        g_offsets.offOnParam == 0 ||
        g_offsets.offParamTimeable == 0 ||
        g_offsets.offTimeableAutoState == 0) {
        return TriState::Unknown;
    }
    void* onParam = nullptr;
    if (!SafeReadPtr(device, g_offsets.offOnParam, &onParam) || !IsPlausiblePtr(onParam)) {
        return TriState::Unknown;
    }
    void* timeable = nullptr;
    if (!SafeReadPtr(onParam, g_offsets.offParamTimeable, &timeable) || !IsPlausiblePtr(timeable)) {
        return TriState::Unknown;
    }
    int32_t rawAuto = 0;
    if (!SafeReadI32(timeable, g_offsets.offTimeableAutoState, &rawAuto)) {
        return TriState::Unknown;
    }
    const int32_t autoState = (rawAuto == -99) ? 0 : rawAuto;
    return autoState != 0 ? TriState::Yes : TriState::No;
}

bool ComputeShouldZero(void* device, BypassMode mode) {
    if (mode == BypassMode::LiveDefault || !IsPlausiblePtr(device)) {
        return false;
    }
    if (GetDeviceActiveState(device) != TriState::No) {
        return false;
    }
    if (mode == BypassMode::StudioForceAll) {
        return true;
    }
    // Fail-safe: Smart FL only zeroes when automation state is provably No.
    return GetDeviceOnAutomatedState(device) == TriState::No;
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
    if (!resolvedDevice && g_offsets.offUnitDevice != 0) {
        SafeReadPtr(unit, g_offsets.offUnitDevice, &resolvedDevice);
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
        if (g_offsets.offSolverNeedsLatencyCalc != 0) {
            SafeWriteU8(solver, g_offsets.offSolverNeedsLatencyCalc, 1);
        }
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
    if (!SafeReadPtr(module, g_offsets.offModuleLatNode, &latNode) || !IsPlausiblePtr(latNode)) {
        return;
    }

    int32_t effLatency = 0;
    if (!SafeReadI32(latNode, g_offsets.offLatNodeEffLatency, &effLatency) || effLatency <= 0) {
        return;
    }

    void* cur = nullptr;
    if (!SafeReadPtr(module, g_offsets.offModuleParent, &cur)) {
        return;
    }

    constexpr int kMaxHops = 32;
    void* visited[kMaxHops] = {};
    int visitedCount = 0;

    void* firstInactiveUnit      = nullptr;
    void* firstInactiveDevice    = nullptr;
    bool  anyInactive            = false;
    bool  anyInactiveAutoOrUnk   = false;
    bool  chainBroken            = false;

    AcquireSRWLockShared(&g_devicesLock);
    for (int hop = 0; hop < kMaxHops; ++hop) {
        if (cur == nullptr) {
            break; // Clean root termination
        }
        if (!IsPlausiblePtr(cur)) {
            chainBroken = true;
            break;
        }
        for (int v = 0; v < visitedCount; ++v) {
            if (visited[v] == cur) {
                chainBroken = true; // Cycle detected
                break;
            }
        }
        if (chainBroken) break;
        visited[visitedCount++] = cur;

        void* dev = FindDeviceForUnitUnsafe(cur);
        if (dev) {
            const TriState activeState = GetDeviceActiveState(dev);
            if (activeState == TriState::No) {
                anyInactive = true;
                if (!firstInactiveDevice) {
                    firstInactiveUnit   = cur;
                    firstInactiveDevice = dev;
                }
                if (mode == BypassMode::StudioSmartFL && GetDeviceOnAutomatedState(dev) != TriState::No) {
                    anyInactiveAutoOrUnk = true;
                }
            } else if (activeState == TriState::Unknown && mode == BypassMode::StudioSmartFL) {
                anyInactiveAutoOrUnk = true;
            }
        }

        void* next = nullptr;
        if (!SafeReadPtr(cur, g_offsets.offModuleParent, &next)) {
            chainBroken = true;
            break;
        }
        if (next == cur) {
            chainBroken = true;
            break;
        }
        cur = next;
        if (hop == kMaxHops - 1 && cur != nullptr) {
            chainBroken = true; // Exceeded hop limit without reaching root
        }
    }

    const bool shouldZero = anyInactive &&
        (mode == BypassMode::StudioForceAll || (!anyInactiveAutoOrUnk && !chainBroken));
    ReleaseSRWLockShared(&g_devicesLock);

    if (shouldZero) {
        if (SafeWriteI32(latNode, g_offsets.offLatNodeEffLatency, 0)) {
            int32_t ownLat = 0;
            SafeReadI32(latNode, g_offsets.offLatNodeOwnLatency, &ownLat);
            if (g_zeroLogBudget.fetch_sub(1, std::memory_order_relaxed) > 0) {
                LogLine("Zeroed PDC: mod=%p unit=%p dev=%p ownLatency=%d samples (eff was %d)",
                        module, firstInactiveUnit, firstInactiveDevice, ownLat, effLatency);
            }
        }
    }
}

bool InstallAllHooks() {
    HMODULE hMain = GetModuleHandleW(nullptr);
    PeImageView img;
    if (!PeImageView::FromLoadedModule(hMain, img)) {
        LogLine("ERROR: Failed to parse loaded Ableton Live PE64 image");
        return false;
    }

    ResolvedTargets resolved;
    std::string diag;
    if (!ResolveAbletonTargets(img, resolved, diag)) {
        LogLine("ERROR: %s", diag.c_str());
        return false;
    }

    g_offsets = resolved.offsets;
    LogLine("%s", diag.c_str());

    const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(hMain);

    struct TargetSpec {
        const char* name;
        uint32_t    rva;
        InlineHook* hook;
        void*       detour;
        void**      origOut;
    };

    TargetSpec specs[] = {
        { "ADeviceUnit::ConnectModel",      resolved.rvaConnectModel,    &g_hookConnect,      reinterpret_cast<void*>(&DetourConnectModel),    reinterpret_cast<void**>(&g_origConnect) },
        { "ADeviceUnit::DisconnectModel",   resolved.rvaDisconnectModel, &g_hookDisconnect,   reinterpret_cast<void*>(&DetourDisconnectModel), reinterpret_cast<void**>(&g_origDisconnect) },
        { "APdcSolver::NeedsUpdate",        resolved.rvaNeedsUpdate,     &g_hookNeedsUpdate,  reinterpret_cast<void*>(&DetourNeedsUpdate),     reinterpret_cast<void**>(&g_origNeedsUpdate) },
        { "AModule::ResetLatencyForSolver", resolved.rvaResetLatency,    &g_hookResetLatency, reinterpret_cast<void*>(&DetourResetLatency),    reinterpret_cast<void**>(&g_origResetLatency) },
    };

    constexpr size_t kNumSpecs = sizeof(specs) / sizeof(specs[0]);
    size_t installedCount = 0;

    for (size_t i = 0; i < kNumSpecs; ++i) {
        void* targetAddr = reinterpret_cast<void*>(baseAddr + specs[i].rva);
        if (!InstallInlineHook(*specs[i].hook, targetAddr, specs[i].detour, specs[i].origOut)) {
            LogLine("ERROR: InstallInlineHook failed for %s @ RVA 0x%X", specs[i].name, specs[i].rva);
            for (size_t r = installedCount; r > 0; --r) {
                RemoveInlineHook(*specs[r - 1].hook);
                *specs[r - 1].origOut = nullptr;
            }
            return false;
        }
        ++installedCount;
        LogLine("Hooked %s @ %p (RVA 0x%X, prologue=%zu bytes)",
                specs[i].name, targetAddr, specs[i].rva, specs[i].hook->prologueLen);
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
    LogLine("=== AbletonZeroLatencyBypass v0.3.0 starting (PID=%lu, exe=%ls) ===",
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
