**[English](README.md)** | **[Русский](README.ru.md)**

# Ableton Zero-Latency Bypass

**FL Studio-style zero-latency plugin bypass for Ableton Live 12 & 13 Beta (Windows x64).**

In Ableton Live, turning off a plugin via its yellow `Device On` button keeps its full Plugin Delay Compensation (PDC) buffer active — forcing you to delete high-latency plugins (Pro-L 2, Linear Phase EQs, Soothe, Ozone, native Limiter, etc.) when tracking vocals or MIDI, and reconfigure them afterward.

**Ableton Zero-Latency Bypass** hooks Live's internal PDC solver in memory (without patching any files on disk) so disabled devices drop their PDC latency to `0` samples — just like FL Studio's mixer slot mute switch — while keeping all presets, parameter states, automation, and sidechain routing intact.

---

## Download & 1-Click Install

1. Close Ableton Live.
2. Download **`AZLB-v0.2.0-win64.zip`** from the **[Latest Release](https://github.com/mamaotstan/ableton-zero-latency-bypass/releases/latest)** and extract both `AZLB-Installer.exe` and `version.dll` into a folder.
3. Run `AZLB-Installer.exe` — it automatically finds your Ableton Live installation (`ProgramData`, `Program Files`, and Windows Registry) and lets you **Install / Update** or **Uninstall** in one click.

> **Open-Source Transparency & SmartScreen:** The installer does **not** embed or unpack any hidden binaries — `version.dll` sits right next to `AZLB-Installer.exe` in the ZIP and is simply copied via `CopyFileW`. All builds are also compiled transparently via [GitHub Actions](.github/workflows/build.yml) from the source in this repository. Because community binaries are unsigned, Windows SmartScreen may still prompt on first launch; you can verify SHA-256 hashes or build from source with `.\build.ps1`.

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

Instead of wrapping plugins or modifying `Ableton Live 12 Suite.exe` on disk, `AZLB-Installer.exe` places a lightweight `version.dll` proxy beside the executable:

1. **Pure Passthrough for Helpers:** Only activates inside `Ableton Live*.exe`; helper tools in the same folder (`Push3.exe`, `InstallHelper.exe`, etc.) pass straight through to `System32\version.dll`.
2. **In-Memory AOB Hooks with Atomic Rollback:** Scans `.text` at startup for `ADeviceUnit::ConnectModel`, `ADeviceUnit::DisconnectModel`, `APdcSolver::NeedsUpdate`, and `AModule::ResetLatencyForSolver`. If any signature does not match uniquely (e.g., on an untested Live version), it aborts cleanly with zero patches applied.
3. **Preserves `ownLatency`:** When a device is turned off, only the solver's effective latency (`+0x60`) is zeroed — the device's true `ownLatency` (`+0x5c`) is never overwritten, so turning the plugin back on (or switching to Concert Mode) lets Ableton's native solver restore exact sample-accurate compensation across all tracks, groups, and sends.

---

## Supported Versions

- Tested on **Ableton Live 12 (12.3.5)**, **Ableton Live 12.4 (12.4.25b4)**, and **Ableton Live 13 Beta (13.0b25)** (Windows x64) — one universal `version.dll` automatically selects the right profile at startup. Live 12.4.25b3 uses the same 12.4 profile.
- Safe passthrough fallback if a future Ableton update alters the scanned functions.

---

## Build from Source

Requires **Visual Studio Build Tools / MSVC (x64)** and **Windows 10/11 SDK**:

```powershell
.\build.ps1
```

Outputs:
- `build\version.dll` — the proxy mod DLL
- `build\smoke_test.exe` — verifies all `version.dll` forwarding exports
- `build\AZLB-Installer.exe` — standalone GUI installer
- `build\AZLB-v0.2.0-win64.zip` — release archive containing `AZLB-Installer.exe` and `version.dll`

CLI install/uninstall scripts are also available:
```powershell
.\install.ps1
.\uninstall.ps1
```

---

## Verification / VirusTotal (`v0.2.0`)

- **`AZLB-v0.2.0-win64.zip`** (`SHA-256: 20077F1236BA24532E2CDA389100E2A160C5E71A639C17A488696D8A872E0CF5`) — [VirusTotal Report](https://www.virustotal.com/gui/file/20077f1236ba24532e2cda389100e2a160c5e71a639c17a488696d8a872e0cf5)
- **`AZLB-Installer.exe`** (`SHA-256: 59FBBE033221DEFF5AF5E5C6B9B0C6EE9B8EA0405EABAEDC5E566965C7B045B7`) — [VirusTotal Report](https://www.virustotal.com/gui/file/59fbbe033221deff5af5e5c6b9b0c6ee9b8ea0405eabaedc5e566965c7b045b7)
- **`version.dll`** (`SHA-256: 19512D6CF08DD3DDD14E9E49D9179F3914300335A8265E65F864CBA3BA8E0A8E`) — [VirusTotal Report](https://www.virustotal.com/gui/file/19512d6cf08dd3ddd14e9e49d9179f3914300335a8265e65f864cba3ba8e0a8e)

---

## Config & Logs

- Config: `%LOCALAPPDATA%\AbletonZeroLatencyBypass\config.ini`
- Log: `%LOCALAPPDATA%\AbletonZeroLatencyBypass\azlb.log` (automatically rotated at 512 KB to `azlb.old.log`)

---

## Disclaimer

Unofficial community tool provided under the [MIT License](LICENSE). Always test your projects before live performances and keep backups of important `.als` sets.
