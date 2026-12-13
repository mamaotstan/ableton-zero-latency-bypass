**[English](README.md)** | **[Русский](README.ru.md)**

# Ableton Zero-Latency Bypass

**FL Studio-style zero-latency plugin bypass for Ableton Live 12 (Windows x64).**

In Ableton Live, turning off a plugin via its yellow `Device On` button keeps its full Plugin Delay Compensation (PDC) buffer active — forcing you to delete high-latency plugins (Pro-L 2, Linear Phase EQs, Soothe, Ozone, native Limiter, etc.) when tracking vocals or MIDI, and reconfigure them afterward.

**Ableton Zero-Latency Bypass** hooks Live's internal PDC solver in memory (without patching any files on disk) so disabled devices drop their PDC latency to `0` samples — just like FL Studio's mixer slot mute switch — while keeping all presets, parameter states, automation, and sidechain routing intact.

---

## Download & 1-Click Install

1. Close Ableton Live.
2. Download **`AZLB-v0.1.1-win64.zip`** from the **[Latest Release](https://github.com/mamaotstan/ableton-zero-latency-bypass/releases/latest)** and extract both `AZLB-Installer.exe` and `version.dll` into a folder.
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

- Tested on **Ableton Live 12.3.5 (Windows x64)**.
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
- `build\AZLB-v0.1.1-win64.zip` — release archive containing `AZLB-Installer.exe` and `version.dll`

CLI install/uninstall scripts are also available:
```powershell
.\install.ps1
.\uninstall.ps1
```

---

## Verification / VirusTotal (`v0.1.1`)

- **`AZLB-Installer.exe`** (`SHA-256: 9DE4A6F501102B0D2882C666CC70DDA3920A748E855C803F225BF428EA350EB3`) — [VirusTotal Report](https://www.virustotal.com/gui/file/9de4a6f501102b0d2882c666cc70dda3920a748e855c803f225bf428ea350eb3)
- **`version.dll`** (`SHA-256: 3C3EB56B84B6A509270620F06F34DCB465255D9AD1A4AE3D24F5D993D2FF4208`) — [VirusTotal Report](https://www.virustotal.com/gui/file/3c3eb56b84b6a509270620f06f34dcb465255d9ad1a4ae3d24f5d993d2ff4208)
- **`AZLB-v0.1.1-win64.zip`** (`SHA-256: DE7258F00AB4C3773566FFAE409A24A6DAC1BF088817359F8ED7A7D84A1C7728`)

---

## Config & Logs

- Config: `%LOCALAPPDATA%\AbletonZeroLatencyBypass\config.ini`
- Log: `%LOCALAPPDATA%\AbletonZeroLatencyBypass\azlb.log` (automatically rotated at 512 KB to `azlb.old.log`)

---

## Disclaimer

Unofficial community tool provided under the [MIT License](LICENSE). Always test your projects before live performances and keep backups of important `.als` sets.
