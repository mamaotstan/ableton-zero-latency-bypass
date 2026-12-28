**[English](README.md)** | **[Русский](README.ru.md)**

# Ableton Zero-Latency Bypass

**FL Studio-style zero-latency plugin bypass for Ableton Live 12 & 13 Beta (Windows x64).**

In Ableton Live, turning off a plugin via its yellow `Device On` button keeps its full Plugin Delay Compensation (PDC) buffer active — forcing you to delete high-latency plugins (Pro-L 2, Linear Phase EQs, Soothe, Ozone, native Limiter, etc.) when tracking vocals or MIDI, and reconfigure them afterward.

**Ableton Zero-Latency Bypass** hooks Live's internal PDC solver in memory (without patching any files on disk) so disabled devices drop their PDC latency to `0` samples — just like FL Studio's mixer slot mute switch — while keeping all presets, parameter states, automation, and sidechain routing intact.

---

## Download & 1-Click Install

1. Close Ableton Live.
2. Download **`AZLB-v0.3.0-win64.zip`** from the **[Latest Release](https://github.com/mamaotstan/ableton-zero-latency-bypass/releases/latest)** and extract both `AZLB-Installer.exe` and `avrt.dll` into a folder.
3. Run `AZLB-Installer.exe` — it automatically finds your Ableton Live installation (`ProgramData`, `Program Files`, and Windows Registry) and lets you **Install / Update** or **Uninstall** in one click (automatically removing any legacy AZLB `version.dll` from v0.2.x).

> **Open-Source Transparency & SmartScreen:** The installer does **not** embed or unpack any hidden binaries — `avrt.dll` sits right next to `AZLB-Installer.exe` in the ZIP and is simply copied via `CopyFileW`. All builds are also compiled transparently via [GitHub Actions](.github/workflows/build.yml) from the source in this repository. Because community binaries are unsigned, Windows SmartScreen may still prompt on first launch; you can verify SHA-256 hashes or build from source with `.\build.ps1`.

---

## Modes & Controls

A native **`ZLB: ...`** menu appears directly in Ableton Live's top menu bar (next to `Help`), letting you switch behavior on the fly without restarting Live:

- **`ZLB: Smart FL`** *(default)* — Disabling a device drops its PDC contribution to `0` samples, **unless** `Device On` is automated (so automated live/mix sets never click or jump during playback, including nested Racks).
- **`ZLB: Force All`** — Drops PDC latency to `0` samples on **all** disabled devices unconditionally (ideal for zero-lag vocal/MIDI overdubbing over heavy mixing chains).
- **`ZLB: Concert (OFF)`** — Restores 100% default Ableton static PDC behavior for live stage performance.

### Controls
- **Top Menu Bar:** Click `ZLB: ...` next to `Help` to switch modes, force a PDC recalculation, or open the log file.
- **Hotkey:** `Ctrl + Alt + Shift + L` (while Ableton Live is focused) toggles between your last-used Studio mode and `Concert (OFF)`.

---

## How It Works

Instead of wrapping plugins or modifying `Ableton Live 12 Suite.exe` on disk, `AZLB-Installer.exe` places a lightweight `avrt.dll` proxy beside the executable:

1. **Pure Passthrough for Helpers & Shim Immunity:** Only activates inside `Ableton Live*.exe`; helper tools in the same folder (`Push3.exe`, `InstallHelper.exe`, etc.) pass straight through to `System32\avrt.dll`. Using `avrt.dll` instead of `version.dll` also ensures AZLB loads even when Windows compatibility shims (`AcLayers.DLL` / `AcGenral.DLL`) are active (e.g., Run as Administrator, DPI overrides, or third-party launchers).
2. **Profile-Free Dynamic Resolution (RTTI + `.pdata` + LOM):** At startup, AZLB resolves all 4 target functions and all 11 struct offsets directly from the running executable — using MSVC RTTI vtables (`ADeviceUnit`, cross-checked with `ADevicePowerSwitch`, `AModule`, and `ABoolModule`), `.pdata` unwind bounds (filtering chained entries), Boost.Python LOM property getters (`is_active`, `automation_state`), and offset-independent structural analysis (`NeedsUpdate`). A built-in x64 instruction decoder computes safe prologue lengths dynamically and relocates RIP-relative instructions when needed. If anything is ambiguous or fails validation, it aborts cleanly with zero patches applied.
3. **Fail-Safe Smart FL & Preserved `ownLatency`:** Device active/automation checks use 3-state logic (`Yes / No / Unknown`), and parent-chain traversal detects cycles or unexpected truncation — so in `Smart FL` mode any unreadable state leaves compensation untouched. When a device is safely zeroed, only effective latency is cleared; `ownLatency` is never overwritten.

---

## Supported Versions

- **Dynamic, profile-free support for Ableton Live 12 & 13 (Windows x64)** — one universal `avrt.dll` resolves hooks and struct offsets at startup without hardcoded version profiles.
- Verified with the dynamic resolver on **Live 12.3.5**, **Live 12.4.17**, and **Live 13 Beta (13.0b25)**.
- Safe passthrough fallback if a future Ableton update alters the resolved structures or methods.

---

## Build from Source

Requires **Visual Studio Build Tools / MSVC (x64)** and **Windows 10/11 SDK**:

```powershell
.\build.ps1
```

Outputs:
- `build\avrt.dll` — the proxy mod DLL
- `build\smoke_test.exe` — verifies all 20 `avrt.dll` forwarding exports
- `build\pdc_test.exe` — verifies PDC modes and 3-state fail-safe logic on synthetic devices
- `build\resolver_test.exe` — verifies x64 decoder, negative PE handling, and (with EXE args) live binary resolution
- `build\AZLB-Installer.exe` — standalone GUI installer
- `build\AZLB-v0.3.0-win64.zip` — release archive containing `AZLB-Installer.exe` and `avrt.dll`

CLI install/uninstall scripts are also available:
```powershell
.\install.ps1
.\uninstall.ps1
```

---

## Verify your download

Compare the ZIP's SHA-256 with the checksum on the [v0.3.0 release page](https://github.com/mamaotstan/ableton-zero-latency-bypass/releases/tag/v0.3.0):

```powershell
Get-FileHash .\AZLB-v0.3.0-win64.zip -Algorithm SHA256
```

---

## Config & Logs

- Config: `%LOCALAPPDATA%\AbletonZeroLatencyBypass\config.ini`
- Log: `%LOCALAPPDATA%\AbletonZeroLatencyBypass\azlb.log` (automatically rotated at 512 KB to `azlb.old.log`)

---

## Disclaimer

Unofficial community tool provided under the [MIT License](LICENSE). Always test your projects before live performances and keep backups of important `.als` sets.
