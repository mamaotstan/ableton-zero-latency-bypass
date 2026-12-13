#pragma once

#include <cstdint>

namespace azlb {

enum class BypassMode : int {
    StudioSmartFL  = 0, // Bypassed non-automated devices drop latency to 0
    StudioForceAll = 1, // All bypassed devices drop latency to 0
    LiveDefault    = 2, // 100% Ableton default static PDC behavior (Concert Mode)
};

// Called from background thread once Ableton Live main exe is loaded.
void StartMod();

// Called on DLL_PROCESS_DETACH.
void StopMod();

BypassMode GetBypassMode();
BypassMode GetLastStudioMode();
void SetBypassMode(BypassMode mode, bool triggerRecalc = true);
void ToggleConcertMode();
void RequestForceRecalc();

const wchar_t* GetModeDisplayName(BypassMode mode);
const wchar_t* GetLogFilePath();
void LogLine(const char* fmt, ...);

} // namespace azlb
