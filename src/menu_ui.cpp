#include "menu_ui.h"
#include "pdc_mod.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <atomic>

namespace azlb {

namespace {

constexpr UINT WM_AZLB_SYNC_MENU = WM_APP + 201;
constexpr int  HOTKEY_TOGGLE_ID  = 0x415A; // 'AZ'

constexpr UINT IDM_MODE_SMART    = 0xD501;
constexpr UINT IDM_MODE_FORCE    = 0xD502;
constexpr UINT IDM_MODE_LIVE     = 0xD503;
constexpr UINT IDM_FORCE_RECALC  = 0xD504;
constexpr UINT IDM_OPEN_LOG      = 0xD505;

HWND      g_mainHwnd       = nullptr;
WNDPROC   g_origWndProc    = nullptr;
HMENU     g_zlbPopup       = nullptr;
int       g_lastSyncedMode = -1;
ULONGLONG g_lastPollTick   = 0;
bool      g_hotkeyRegged   = false;
std::atomic<bool> g_uiDirty{ true };

const wchar_t* TopBarTitleForMode(BypassMode mode) {
    switch (mode) {
        case BypassMode::StudioSmartFL:  return L"ZLB: Smart FL";
        case BypassMode::StudioForceAll: return L"ZLB: Force All";
        case BypassMode::LiveDefault:    return L"ZLB: Concert (OFF)";
        default:                         return L"ZLB";
    }
}

void SyncPopupCheckmarks(BypassMode mode) {
    if (!g_zlbPopup || !IsMenu(g_zlbPopup)) return;
    UINT checkedId = IDM_MODE_SMART;
    if (mode == BypassMode::StudioForceAll) checkedId = IDM_MODE_FORCE;
    else if (mode == BypassMode::LiveDefault) checkedId = IDM_MODE_LIVE;
    CheckMenuRadioItem(g_zlbPopup, IDM_MODE_SMART, IDM_MODE_LIVE, checkedId, MF_BYCOMMAND);
}

bool EnsurePopupMenuCreated() {
    if (g_zlbPopup && IsMenu(g_zlbPopup)) {
        return true;
    }
    g_zlbPopup = CreatePopupMenu();
    if (!g_zlbPopup) {
        return false;
    }
    AppendMenuW(g_zlbPopup, MF_STRING, IDM_MODE_SMART, L"Studio: Smart FL (skip automated Device On)");
    AppendMenuW(g_zlbPopup, MF_STRING, IDM_MODE_FORCE, L"Studio: Force All (zero all disabled devices)");
    AppendMenuW(g_zlbPopup, MF_STRING, IDM_MODE_LIVE,  L"Live / Concert Mode (Ableton Default PDC)");
    AppendMenuW(g_zlbPopup, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(g_zlbPopup, MF_STRING, IDM_FORCE_RECALC, L"Force Recalc PDC Now");
    AppendMenuW(g_zlbPopup, MF_STRING, IDM_OPEN_LOG,     L"Open Log File");
    g_lastSyncedMode = -1;
    return true;
}

void SyncMenuBar() {
    if (!g_mainHwnd || !IsWindow(g_mainHwnd)) return;

    HMENU hMenuBar = GetMenu(g_mainHwnd);
    if (!hMenuBar || !IsMenu(hMenuBar)) {
        return;
    }

    const int topCount = GetMenuItemCount(hMenuBar);
    if (topCount < 5) {
        return;
    }

    if (!EnsurePopupMenuCreated()) {
        return;
    }

    int foundPos = -1;
    for (int i = 0; i < topCount; ++i) {
        if (GetSubMenu(hMenuBar, i) == g_zlbPopup) {
            foundPos = i;
            break;
        }
    }

    const BypassMode mode = GetBypassMode();
    const int modeInt = static_cast<int>(mode);
    const wchar_t* title = TopBarTitleForMode(mode);

    if (foundPos < 0) {
        if (AppendMenuW(hMenuBar, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(g_zlbPopup), title)) {
            g_lastSyncedMode = modeInt;
            SyncPopupCheckmarks(mode);
            DrawMenuBar(g_mainHwnd);
            LogLine("Injected native menu item '%ls' into Ableton menu bar (HWND=%p)", title, g_mainHwnd);
        }
    } else if (g_lastSyncedMode != modeInt) {
        ModifyMenuW(hMenuBar, static_cast<UINT>(foundPos),
                    MF_BYPOSITION | MF_POPUP | MF_STRING,
                    reinterpret_cast<UINT_PTR>(g_zlbPopup), title);
        g_lastSyncedMode = modeInt;
        SyncPopupCheckmarks(mode);
        DrawMenuBar(g_mainHwnd);
    }
}

LRESULT CALLBACK MenuSubclassWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_AZLB_SYNC_MENU:
            g_uiDirty.store(false, std::memory_order_release);
            SyncMenuBar();
            return 0;

        case WM_INITMENUPOPUP:
            if (g_zlbPopup && reinterpret_cast<HMENU>(wParam) == g_zlbPopup) {
                SyncPopupCheckmarks(GetBypassMode());
                return 0;
            }
            break;

        case WM_UNINITMENUPOPUP:
            if (g_zlbPopup && reinterpret_cast<HMENU>(wParam) == g_zlbPopup) {
                return 0;
            }
            break;

        case WM_MENUSELECT: {
            if (g_zlbPopup && lParam != 0) {
                HMENU hSelectedMenu = reinterpret_cast<HMENU>(lParam);
                if (hSelectedMenu == g_zlbPopup) {
                    return 0;
                }
                if (hSelectedMenu == GetMenu(hwnd) && (HIWORD(wParam) & MF_POPUP) != 0) {
                    if (GetSubMenu(hSelectedMenu, static_cast<int>(LOWORD(wParam))) == g_zlbPopup) {
                        return 0;
                    }
                }
            }
            break;
        }

        case WM_COMMAND: {
            const UINT cmd = LOWORD(wParam);
            if (HIWORD(wParam) == 0 && lParam == 0 && cmd >= IDM_MODE_SMART && cmd <= IDM_OPEN_LOG) {
                switch (cmd) {
                    case IDM_MODE_SMART:
                        SetBypassMode(BypassMode::StudioSmartFL, true);
                        break;
                    case IDM_MODE_FORCE:
                        SetBypassMode(BypassMode::StudioForceAll, true);
                        break;
                    case IDM_MODE_LIVE:
                        SetBypassMode(BypassMode::LiveDefault, true);
                        break;
                    case IDM_FORCE_RECALC:
                        RequestForceRecalc();
                        break;
                    case IDM_OPEN_LOG:
                        ShellExecuteW(nullptr, L"open", GetLogFilePath(), nullptr, nullptr, SW_SHOWNORMAL);
                        break;
                }
                return 0;
            }
            break;
        }

        case WM_HOTKEY:
            if (wParam == HOTKEY_TOGGLE_ID) {
                HWND fg = GetForegroundWindow();
                DWORD fgPid = 0;
                if (fg) GetWindowThreadProcessId(fg, &fgPid);
                if (fgPid == GetCurrentProcessId()) {
                    ToggleConcertMode();
                }
                return 0;
            }
            break;

        case WM_NCDESTROY: {
            WNDPROC orig = g_origWndProc;
            if (g_hotkeyRegged) {
                UnregisterHotKey(hwnd, HOTKEY_TOGGLE_ID);
                g_hotkeyRegged = false;
            }
            if (orig) {
                SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
                g_origWndProc = nullptr;
            }
            g_mainHwnd = nullptr;
            return orig ? CallWindowProcW(orig, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }

    return g_origWndProc
        ? CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam)
        : DefWindowProcW(hwnd, msg, wParam, lParam);
}

struct EnumMainWinCtx {
    DWORD pid  = 0;
    HWND  hwnd = nullptr;
};

BOOL CALLBACK EnumFindAbletonMainProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumMainWinCtx*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;

    wchar_t cls[128] = {};
    if (GetClassNameW(hwnd, cls, 128) > 0 && _wcsnicmp(cls, L"AbletonVst", 10) == 0) {
        return TRUE;
    }

    wchar_t title[256] = {};
    if (GetWindowTextW(hwnd, title, 256) == 0 || wcsstr(title, L"Ableton Live") == nullptr) {
        return TRUE;
    }

    HMENU hMenu = GetMenu(hwnd);
    if (!hMenu || GetMenuItemCount(hMenu) < 5) return TRUE;

    ctx->hwnd = hwnd;
    return FALSE;
}

bool TryAttachMainWindow() {
    if (g_mainHwnd && IsWindow(g_mainHwnd)) {
        return true;
    }
    g_mainHwnd = nullptr;
    g_origWndProc = nullptr;
    g_hotkeyRegged = false;

    EnumMainWinCtx ctx = { GetCurrentProcessId(), nullptr };
    EnumWindows(EnumFindAbletonMainProc, reinterpret_cast<LPARAM>(&ctx));
    if (!ctx.hwnd) {
        return false;
    }

    // Must be called on the window's own UI thread.
    if (GetWindowThreadProcessId(ctx.hwnd, nullptr) != GetCurrentThreadId()) {
        return false;
    }

    g_mainHwnd = ctx.hwnd;
    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_mainHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(MenuSubclassWndProc)));

    if (!g_origWndProc) {
        LogLine("WARNING: SetWindowLongPtrW subclass failed (err=%lu)", GetLastError());
        g_mainHwnd = nullptr;
        return false;
    }

    if (RegisterHotKey(g_mainHwnd, HOTKEY_TOGGLE_ID, MOD_CONTROL | MOD_ALT | MOD_SHIFT, 'L')) {
        g_hotkeyRegged = true;
    } else {
        LogLine("WARNING: Failed to register hotkey Ctrl+Alt+Shift+L on main window (err=%lu)", GetLastError());
    }

    LogLine("Attached menu subclass to Ableton main window HWND=%p", g_mainHwnd);
    return true;
}

} // namespace

void PollMenuUI() {
    const bool dirty = g_uiDirty.load(std::memory_order_acquire);
    const ULONGLONG now = GetTickCount64();
    if (!dirty && (now - g_lastPollTick) < 400ULL) {
        return;
    }
    g_lastPollTick = now;

    if (TryAttachMainWindow()) {
        g_uiDirty.store(false, std::memory_order_release);
        SyncMenuBar();
    }
}

void NotifyMenuUIChanged() {
    g_uiDirty.store(true, std::memory_order_release);
    if (g_mainHwnd && IsWindow(g_mainHwnd)) {
        PostMessageW(g_mainHwnd, WM_AZLB_SYNC_MENU, 0, 0);
    }
}

void ShutdownMenuUI() {
    if (g_mainHwnd && IsWindow(g_mainHwnd)) {
        if (g_hotkeyRegged) {
            UnregisterHotKey(g_mainHwnd, HOTKEY_TOGGLE_ID);
            g_hotkeyRegged = false;
        }
        if (g_zlbPopup && IsMenu(g_zlbPopup)) {
            HMENU hMenuBar = GetMenu(g_mainHwnd);
            if (hMenuBar && IsMenu(hMenuBar)) {
                int cnt = GetMenuItemCount(hMenuBar);
                for (int i = 0; i < cnt; ++i) {
                    if (GetSubMenu(hMenuBar, i) == g_zlbPopup) {
                        RemoveMenu(hMenuBar, static_cast<UINT>(i), MF_BYPOSITION);
                        DrawMenuBar(g_mainHwnd);
                        break;
                    }
                }
            }
        }
        if (g_origWndProc) {
            SetWindowLongPtrW(g_mainHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
            g_origWndProc = nullptr;
        }
    }
    if (g_zlbPopup && IsMenu(g_zlbPopup)) {
        DestroyMenu(g_zlbPopup);
    }
    g_zlbPopup = nullptr;
    g_mainHwnd = nullptr;
}

} // namespace azlb
