// =============================================================================
// AUTO-HIDE
// =============================================================================
// The dock slides down out of view; the taskbar window stays, so the hot
// corners keep working. It comes back when the pointer reaches the bottom edge
// below it, and slides away once the pointer and any menu it opened are gone.
// Hybrid does this only while a window is maximized.

constexpr float kDockSlideMs = 250;
constexpr int kDockHideTicks = 6;  // polls, about half a second

bool g_dockRevealed = false;
float g_dockShown = 1;  // 0 hidden to 1 shown, animated
int g_dockAwayTicks = 0;
bool g_windowMaximized = false;  // for Hybrid
std::atomic<bool> g_taskViewOpen = false;
std::atomic<ULONGLONG> g_dockPreviewUntil = 0;
std::atomic<ULONGLONG> g_trayPreviewUntil = 0;

bool DockPreviewActive() {
    ULONGLONG until = g_dockPreviewUntil.load(std::memory_order_relaxed);
    return until != 0 && GetTickCount64() < until;
}

bool TrayPreviewActive() {
    ULONGLONG until = g_trayPreviewUntil.load(std::memory_order_relaxed);
    return until != 0 && GetTickCount64() < until;
}

void ScheduleOverWindows(bool autoHide);
void ClipTaskbars();
void HideLabel();
bool IsFlyout(HWND hwnd, bool popups);
int StripHeight(UINT dpi);

bool UsesWindowAutoHide() {
    return g_settings.autoHide == AutoHide::Hybrid || g_settings.autoHide == AutoHide::Maximized;
}

bool DockHides() {
    return g_settings.autoHide == AutoHide::On || g_taskViewOpen ||
           (UsesWindowAutoHide() && g_windowMaximized);
}
bool DockHidden() { return !g_extraDrag.active && !g_extraDrag.holdingPostDrop && !g_folderStackFlyoutOpen && !DockPreviewActive() && DockHides() && !g_dockRevealed; }
bool DockFullyHidden() { return DockHidden() && g_dockShown <= 0; }

void RevealDock(bool reveal) {
    g_dockAwayTicks = 0;
    if (reveal == g_dockRevealed) return;
    g_dockRevealed = reveal;
    if (!reveal) g_pointerOver = false;
    ScheduleOverWindows(false);  // the window is clipped to what's shown
    StartFrames();
}

// The dock's span along the bottom of monitor `m`, in pixels.
bool DockSpanOn(RECT const& m, LONG& left, LONG& right) {
    bool found = false;
    for (auto& p : *g_plates) {
        auto panel = p.panel.get();
        auto root = panel ? panel.XamlRoot() : nullptr;
        auto content = root ? root.Content().try_as<wux::FrameworkElement>() : nullptr;
        if (!content || p.baseWidth <= 0) continue;
        double scale = root.RasterizationScale();
        bool otherMonitor = std::fabs(content.ActualWidth() * scale - (m.right - m.left)) > 2;
        if (otherMonitor && g_plates->size() > 1) continue;
        float x = panel.TransformToVisual(content).TransformPoint({0, 0}).X + p.baseLeft;
        LONG l = m.left + std::lround(x * scale);
        LONG r = m.left + std::lround((x + p.baseWidth) * scale);
        left = found ? std::min(left, l) : l;
        right = found ? std::max(right, r) : r;
        found = true;
    }
    return found;
}

// ---- Hybrid ----
// Maximized means spanning a dock's screen from edge to edge, or being snapped
// (as in Snap layouts), and reaching down to the dock. A window merely touching
// the dock doesn't count. Checked when a window moves, shows, hides, closes or
// comes to the front, at most every kMaximizedCheckMs, rather than polled.

constexpr UINT kMaximizedCheckMs = 50;
std::vector<HWINEVENTHOOK> g_windowEventHooks;
bool g_maximizedCheckPending = false;

bool IsAppWindow(HWND w, bool allowForegroundAppCloak = false) {
    if (!IsWindowVisible(w) || IsIconic(w)) return false;
    if (GetWindowLongPtr(w, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
    constexpr DWORD kDwmCloakedApp = 0x00000001;  // DWM_CLOAKED_APP (e.g. launch genie animation)
    DWORD cloaked = 0;  // on another desktop, suspended UWP, or cloaked during animation
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        if (!allowForegroundAppCloak || cloaked != kDwmCloakedApp || w != GetForegroundWindow()) {
            return false;
        }
    }
    WCHAR cls[64];
    if (!GetClassName(w, cls, ARRAYSIZE(cls))) return false;
    for (PCWSTR shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
                         L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow",
                         L"MacDockStackPopupWnd", L"MacDockSpotlightWnd",
                         kWindowClass, L"Windhawk_" WH_MOD_ID L"_SettingsUI",
                         L"Windhawk_" WH_MOD_ID L"_MacHud"}) {
        if (!wcscmp(cls, shell)) return false;
    }
    return true;
}

// In Hybrid mode: true while any visible app window overlaps the dock's area.
// In Maximized Only mode: true only while a visible app window is maximized,
// spans a dock's screen edge-to-edge, or is snapped down to the bottom edge.
bool IsWindowMaximized() {
    // Increase this (e.g. to 4 or 8) if you want Hybrid mode to hide slightly
    // before a window touches the dock.
    constexpr LONG kDockOverlapMargin = 0;
    bool maximizedOnly = g_settings.autoHide == AutoHide::Maximized;

    struct Screen {
        HMONITOR monitor;
        UINT dpi;
        RECT rect;
        LONG dockLeft;
        LONG dockRight;
        LONG dockTop;
    };
    std::vector<Screen> screens;
    ForEachTaskbarWindow([&screens](HWND tb, bool) {
        HMONITOR monitor = MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        UINT dpiX, dpiY;
        if (GetMonitorInfo(monitor, &mi) &&
            SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) {
            LONG dockLeft = mi.rcMonitor.left;
            LONG dockRight = mi.rcMonitor.right;
            Try([&] {
                LONG l = 0, r = 0;
                if (g_plates && DockSpanOn(mi.rcMonitor, l, r)) {
                    dockLeft = l;
                    dockRight = r;
                }
            });
            LONG dockTop = mi.rcMonitor.bottom - StripHeight(dpiY);
            screens.push_back({monitor, dpiY, mi.rcMonitor, dockLeft - kDockOverlapMargin,
                               dockRight + kDockOverlapMargin, dockTop - kDockOverlapMargin});
        }
    });

    struct Search {
        std::vector<Screen>* screens;
        bool maximizedOnly;
        bool found = false;
    } search{&screens, maximizedOnly};
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            auto& search = *(Search*)l;
            RECT r;
            if (!IsAppWindow(w, true)) return TRUE;
            bool zoomed = IsZoomed(w) != FALSE;
            bool useWindowRect =
                zoomed ||
                FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) ||
                r.right <= r.left || r.bottom <= r.top;
            if (useWindowRect && !GetWindowRect(w, &r)) return TRUE;
            // Skip zero-sized helper windows.
            if (r.right <= r.left || r.bottom <= r.top) return TRUE;
            HMONITOR winMonitor =
                search.maximizedOnly ? MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) : nullptr;
            for (auto& s : *search.screens) {
                bool overlapsX = r.left < s.dockRight && r.right > s.dockLeft;
                bool overlapsY = r.top < s.rect.bottom && r.bottom >= s.dockTop;
                if (!search.maximizedOnly) {
                    if (overlapsX && overlapsY) {
                        search.found = true;
                        return FALSE;
                    }
                } else {
                    if (zoomed && winMonitor == s.monitor && overlapsY) {
                        search.found = true;
                        return FALSE;
                    }
                    LONG tol = std::max<LONG>(8L, MulDiv(10, (int)s.dpi, 96));
                    bool atLeft = r.left <= s.rect.left + tol;
                    bool atRight = r.right >= s.rect.right - tol;
                    bool atTop = r.top <= s.rect.top + tol;
                    bool atBottom = r.bottom >= s.rect.bottom - tol && r.top < s.rect.bottom;
                    bool spansWidth = atLeft && atRight && overlapsY;
                    bool snappedBottom = atBottom && (atLeft || atRight || atTop) && overlapsX;
                    if (spansWidth || snappedBottom) {
                        search.found = true;
                        return FALSE;
                    }
                }
            }
            return TRUE;
        },
        (LPARAM)&search);
    return search.found;
}

ULONGLONG g_dockHideUntil = 0;  // cooldown so mouse jitter doesn't bounce the dock back up
bool g_dockDismissing = false;  // locks out mid-slide re-reveal until the dock finishes hiding
HWND g_pendingDismissHwnd = nullptr;
ULONGLONG g_pendingDismissUntil = 0;

bool IsShellChromeWindow(HWND w) {
    WCHAR cls[64];
    if (!w || !GetClassNameW(w, cls, ARRAYSIZE(cls))) return false;
    for (PCWSTR shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
                         L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow",
                         L"MacDockStackPopupWnd", L"MacDockSpotlightWnd",
                         kWindowClass, L"Windhawk_" WH_MOD_ID L"_SettingsUI",
                         L"Windhawk_" WH_MOD_ID L"_MacHud"}) {
        if (!wcscmp(cls, shell)) return true;
    }
    return false;
}

// Windows already have the whole screen in Hybrid, so the dock slides away,
// unless the pointer's on it, when it waits until it's been gone for half a
// second. With `dismissNow` (when an app window opens, restores, or takes focus
// over the dock), start the smooth slide-down immediately and lock out mid-slide
// re-reveal until the dock finishes hiding so launch hitches (e.g. File Explorer
// or Windhawk) never bounce the dock back up over the window.
void SetWindowMaximized(bool maximized, bool dismissNow = false) {
    if (maximized == g_windowMaximized &&
        !(maximized && dismissNow && (g_dockRevealed || (g_dockShown > 0 && !g_dockDismissing)))) {
        return;
    }
    g_windowMaximized = maximized;
    g_dockRevealed = maximized && g_pointerOver && !dismissNow;
    g_dockAwayTicks = 0;
    if (!maximized) {
        g_dockHideUntil = 0;
        g_dockDismissing = false;
        g_pendingDismissHwnd = nullptr;
        g_pendingDismissUntil = 0;
    } else if (dismissNow && !g_folderStackFlyoutOpen) {
        g_pointerOver = false;
        g_dockExpanded = false;
        g_dockDismissing = g_dockShown > 0.0f;
        g_dockHideUntil = GetTickCount64() + (ULONGLONG)kDockSlideMs + 100;
        HideLabel();
    }
    ScheduleOverWindows(false);  // the clip
    StartFrames();
}

void ScheduleMaximizedCheck() {
    if (g_maximizedCheckPending || g_windowEventHooks.empty()) return;
    HWND w = g_modWindow;
    g_maximizedCheckPending = w && SetTimer(w, kMaximizedCheckTimer, kMaximizedCheckMs, nullptr);
}

void CheckWindowMaximized() {
    g_maximizedCheckPending = false;
    if (!g_unloading && UsesWindowAutoHide()) {
        bool maximized = IsWindowMaximized();
        bool dismissNow = false;
        if (maximized && g_pendingDismissHwnd && GetTickCount64() <= g_pendingDismissUntil) {
            HWND fg = GetForegroundWindow();
            if (fg == g_pendingDismissHwnd && IsAppWindow(fg, true) && !IsFlyout(fg, true)) {
                dismissNow = true;
                g_pendingDismissHwnd = nullptr;
                g_pendingDismissUntil = 0;
            }
        }
        SetWindowMaximized(maximized, dismissNow);
    }
}

void CALLBACK OnWindowEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild,
                            DWORD, DWORD) {
    if (g_unloading || !hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    if (UsesWindowAutoHide()) {
        ULONGLONG now = GetTickCount64();
        if (g_pendingDismissHwnd && now > g_pendingDismissUntil) {
            g_pendingDismissHwnd = nullptr;
            g_pendingDismissUntil = 0;
        }

        bool isRestoreOrFocus =
            event == EVENT_SYSTEM_MINIMIZEEND || event == EVENT_SYSTEM_FOREGROUND;
        bool isShow = event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_UNCLOAKED;
        bool isCloak = event == EVENT_OBJECT_CLOAKED;
        bool isMove = event == EVENT_OBJECT_LOCATIONCHANGE;
        bool isForeground = (hwnd == GetForegroundWindow());

        // Track newly focused/restored/shown foreground windows even while still
        // DWM-cloaked or at an initial smaller rect (Win11 File Explorer, Windhawk)
        // so follow-up CLOAKED / UNCLOAKED / SHOW / LOCATIONCHANGE events dismiss immediately.
        if ((isRestoreOrFocus || ((isShow || isCloak) && isForeground)) &&
            !IsShellChromeWindow(hwnd) && !IsFlyout(hwnd, true)) {
            g_pendingDismissHwnd = hwnd;
            g_pendingDismissUntil = now + 1500;
        }

        bool mouseHeld =
            ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000) != 0;
        bool isForegroundShow = isShow && (!g_windowMaximized || isForeground);
        bool isForegroundCloak =
            isCloak && isForeground &&
            (!g_windowMaximized || g_dockRevealed || hwnd == g_pendingDismissHwnd);
        bool isForegroundMove =
            isMove && isForeground && !mouseHeld &&
            (!g_windowMaximized || hwnd == g_pendingDismissHwnd);

        if ((isRestoreOrFocus || isForegroundShow || isForegroundCloak || isForegroundMove) &&
            IsAppWindow(hwnd, true) && !IsFlyout(hwnd, true)) {
            if (IsWindowMaximized()) {
                if (g_maximizedCheckPending) {
                    g_maximizedCheckPending = false;
                    if (HWND w = g_modWindow) KillTimer(w, kMaximizedCheckTimer);
                }
                if (hwnd == g_pendingDismissHwnd) {
                    g_pendingDismissHwnd = nullptr;
                    g_pendingDismissUntil = 0;
                }
                SetWindowMaximized(true, true);
                return;
            }
        }
    }
    ScheduleMaximizedCheck();
}

// On the taskbar's thread, whose message loop delivers the events.
void WatchWindows(bool watch) {
    if (watch == !g_windowEventHooks.empty()) return;
    if (!watch) {
        for (HWINEVENTHOOK hook : g_windowEventHooks) UnhookWinEvent(hook);
        g_windowEventHooks.clear();
        return;
    }
    constexpr std::pair<DWORD, DWORD> kEvents[] = {
        {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
        {EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE},  // and EVENT_OBJECT_SHOW
        {EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE},
        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},
    };
    for (auto [first, last] : kEvents) {
        HWINEVENTHOOK hook =
            SetWinEventHook(first, last, nullptr, OnWindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (hook) g_windowEventHooks.push_back(hook);
    }
}

// ---- Task View ----
// The dock slides away while Task View's open, whatever Auto-hide is set to,
// and the tray with it, so Task View's row of desktops can sit at the bottom
// (see TASK VIEW).

std::vector<HWINEVENTHOOK> g_taskViewHooks;
HWND g_taskViewWindow = nullptr;

// Explorer's full-screen Task View window, on the MultitaskingView thread.
bool IsTaskViewWindow(HWND w) {
    constexpr DWORD kAppChromeBand = 5;  // ZBID_IMMERSIVE_APPCHROME
    using GetWindowBand_t = BOOL(WINAPI*)(HWND hwnd, DWORD* band);
    static auto getWindowBand =
        (GetWindowBand_t)GetProcAddress(GetModuleHandle(L"user32.dll"), "GetWindowBand");
    DWORD pid = 0, band = 0;
    DWORD tid = GetWindowThreadProcessId(w, &pid);
    WCHAR cls[64];
    BOOL cloaked = FALSE;
    if (!tid || pid != GetCurrentProcessId() || !IsWindowVisible(w) ||
        (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
         cloaked) ||
        !GetClassName(w, cls, ARRAYSIZE(cls)) || wcscmp(cls, L"XamlExplorerHostIslandWindow") ||
        !getWindowBand || !getWindowBand(w, &band) || band != kAppChromeBand) {
        return false;
    }
    HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    if (!thread) return false;
    PWSTR description = nullptr;
    bool found = SUCCEEDED(GetThreadDescription(thread, &description)) && description &&
                 !wcscmp(description, L"MultitaskingView");
    if (description) LocalFree(description);
    CloseHandle(thread);
    return found;
}

void SetTaskViewOpen(HWND w) {
    if ((w != nullptr) == g_taskViewOpen) return;
    g_taskViewWindow = w;
    g_taskViewOpen = w != nullptr;
    g_dockRevealed = false;
    g_dockAwayTicks = 0;
    ScheduleOverWindows(false);  // the clip
    StartFrames();
}

void CALLBACK OnTaskViewEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild,
                              DWORD, DWORD) {
    if (g_unloading || !hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    bool shown = event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_UNCLOAKED;
    if (!shown && hwnd == g_taskViewWindow) {
        SetTaskViewOpen(nullptr);
    } else if (shown) {
        WCHAR cls[64];
        if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) &&
            !wcscmp(cls, L"Xaml_WindowedPopupClass")) {
            void SchedulePopupPolish();
            SchedulePopupPolish();
        } else if (!g_taskViewOpen && !(GetAsyncKeyState(VK_MENU) & 0x8000) &&
                   IsTaskViewWindow(hwnd)) {
            SetTaskViewOpen(hwnd);  // not Alt+Tab, which shares its thread
        }
    }
}

// On the taskbar's thread, like WatchWindows. Explorer's own windows only.
void WatchTaskView(bool watch) {
    if (watch == !g_taskViewHooks.empty()) return;
    if (!watch) {
        for (HWINEVENTHOOK hook : g_taskViewHooks) UnhookWinEvent(hook);
        g_taskViewHooks.clear();
        SetTaskViewOpen(nullptr);
        return;
    }
    constexpr std::pair<DWORD, DWORD> kEvents[] = {
        {EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE},  // and EVENT_OBJECT_SHOW
        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},
    };
    for (auto [first, last] : kEvents) {
        HWINEVENTHOOK hook = SetWinEventHook(first, last, nullptr, OnTaskViewEvent,
                                             GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
        if (hook) g_taskViewHooks.push_back(hook);
    }
}

// Disables Windows' kernel Menu Selection Fade (SPI_SETSELECTIONFADE) while Win32 Menu Glass is
// active so clicking a menu item never snapshots alpha=0 transparent side margins into a solid black
// strip. Uses fWinIni = 0 (session-only; never dirties registry) and restores original state on off/unload.
std::mutex g_selFadeMutex;
bool g_selFadeDisabledByMod = false;
bool g_selFadeOrigEnabled = false;

bool WantDisableMenuSelectionFade() {
    if (g_unloading || !g_settings.menuStyleEnabled || !g_settings.menuBlurWin32) return false;
    Look ml = MenuLook();
    return ml.blur > 0 && ml.background != Background::None;
}

void SyncMenuSelectionFade(bool disable) {
    if (g_isShellHost || g_isAppProcess) return;
    std::lock_guard lk(g_selFadeMutex);
    if (disable) {
        if (g_selFadeDisabledByMod) return;
        BOOL cur = FALSE;
        bool hadSaved = Wh_GetIntValue(L"sf_saved", 0) != 0;
        bool savedOrig = Wh_GetIntValue(L"sf_orig", 0) != 0;
        if (SystemParametersInfoW(SPI_GETSELECTIONFADE, 0, &cur, 0)) {
            if (cur) {
                g_selFadeOrigEnabled = true;
                Wh_SetIntValue(L"sf_orig", 1);
                Wh_SetIntValue(L"sf_saved", 1);
                SystemParametersInfoW(SPI_SETSELECTIONFADE, 0, (PVOID)(INT_PTR)FALSE, 0);
                g_selFadeDisabledByMod = true;
            } else if (hadSaved && savedOrig) {
                g_selFadeOrigEnabled = true;
                g_selFadeDisabledByMod = true;
            }
        }
    } else {
        bool shouldRestore = false;
        if (g_selFadeDisabledByMod) {
            shouldRestore = g_selFadeOrigEnabled;
            g_selFadeDisabledByMod = false;
            g_selFadeOrigEnabled = false;
        } else if (Wh_GetIntValue(L"sf_saved", 0) != 0 && Wh_GetIntValue(L"sf_orig", 0) != 0) {
            shouldRestore = true;
        }
        if (shouldRestore) {
            SystemParametersInfoW(SPI_SETSELECTIONFADE, 0, (PVOID)(INT_PTR)TRUE, 0);
        }
        if (Wh_GetIntValue(L"sf_saved", 0) != 0) {
            Wh_SetIntValue(L"sf_saved", 0);
        }
    }
}

// ---- Polling ----

void UpdateAutoHide(POINT p, RECT const& m, UINT dpi, bool held, bool fullscreen) {
    if (!DockHides() || g_taskViewOpen) return;
    LONG left = 0, right = 0;
    bool inSpan = DockSpanOn(m, left, right) && p.x >= left && p.x <= right;
    if (!g_dockRevealed) {
        if (inSpan && p.y >= m.bottom - 3 && !fullscreen && !g_dockDismissing &&
            GetTickCount64() >= g_dockHideUntil) {
            RevealDock(true);
        }
        return;
    }
    bool nearDock = inSpan && p.y >= m.bottom - StripHeight(dpi);
    extern bool g_dockMenuOpen;
    if (nearDock || g_pointerOver || g_dockMenuOpen || g_folderStackFlyoutOpen || held ||
        IsFlyout(WindowFromPoint(p), true) || IsFlyout(GetForegroundWindow(), false)) {
        g_dockAwayTicks = 0;
    } else if (++g_dockAwayTicks >= kDockHideTicks) {
        RevealDock(false);
    }
}

// =============================================================================
// LABELS
// =============================================================================
// The name of the app under the pointer, above its icon as on a Mac, in place
// of Windows' tooltips. It rises above the taskbar, so it's a click-through
// window of its own: a solid light pill with a soft glow.

constexpr float kLabelHeight = 30;       // the box, without its arrow
constexpr float kLabelPadX = 11;
constexpr float kLabelFontSize = 14;
constexpr float kLabelGlowReach = 0.3f;     // inner glow, as a share of the height
constexpr float kLabelGlowStrength = 0.24f; // inner glow, as a share of the fill's opacity
constexpr float kLabelArrow = 7.5f;      // arrow height
constexpr float kLabelArrowHalf = 8.5f;  // half the arrow's width
constexpr float kLabelArrowTip = 2;      // rounding at its tip
constexpr float kLabelArrowBase = 4.5f;  // rounding where it meets the pill
constexpr float kLabelGap = 6;           // between the arrow and a magnified icon
constexpr float kLabelDockGap = 3;       // between the arrow and the dock's top edge
constexpr Color kLabelInkOnLight{255, 0x0A, 0x0A, 0x0A};
constexpr Color kLabelInkOnDark{255, 0xF5, 0xF5, 0xF5};

struct Label {
    HWND hwnd = nullptr;
    std::wstring text;
    RECT rect{};  // on screen, as drawn
    bool shown = false;
    uint64_t styleSig = 0;
};

Label g_label;
bool g_labelSuppressed = false;  // by a menu, until the pointer leaves the dock

// ---- Name ----

// The first text in Windows' own tooltip: the app's name.
std::wstring FirstText(wf::IInspectable const& value, int depth = 0) {
    if (!value || depth > 4) return {};
    if (auto s = value.try_as<wf::IPropertyValue>(); s && s.Type() == wf::PropertyType::String) {
        return std::wstring(s.GetString());
    }
    if (auto text = value.try_as<wuxc::TextBlock>()) return std::wstring(text.Text());
    if (auto control = value.try_as<wuxc::ContentControl>()) {
        return FirstText(control.Content(), depth + 1);
    }
    if (auto panel = value.try_as<wuxc::Panel>()) {
        for (auto const& child : panel.Children()) {
            if (auto text = FirstText(child, depth + 1); !text.empty()) return text;
        }
    }
    return {};
}

std::wstring AppName(wux::FrameworkElement const& button) {
    std::wstring name = FirstText(wuxc::ToolTipService::GetToolTip(button));
    if (name.empty()) {
        // "App - 2 running windows", without the count.
        name = wux::Automation::AutomationProperties::GetName(button);
        size_t dash = name.rfind(L" - ");
        if (dash != name.npos && std::any_of(name.begin() + dash, name.end(),
                                             [](wchar_t c) { return iswdigit(c); })) {
            name.resize(dash);
        }
    }
    return name.substr(0, name.find(L'\n'));
}

// ---- Window ----

void HideLabel() {
    if (g_label.shown) ShowWindow(g_label.hwnd, SW_HIDE);
    g_label.shown = false;
}

void SuppressLabel() {
    g_labelSuppressed = true;
    HideLabel();
}

void MatchGlassCaptureVisibility(HWND hwnd);

HWND EnsureLabelWindow() {
    if (g_label.hwnd) return g_label.hwnd;
    if (!EnsureGdiplus() || !RegisterWindowClass()) return nullptr;
    g_label.hwnd = CreateWindowEx(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        kWindowClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, ModuleInstance(), nullptr);
    // Its arrow reaches into the margin of screen Liquid Glass bends.
    if (g_label.hwnd) MatchGlassCaptureVisibility(g_label.hwnd);
    return g_label.hwnd;
}

void DestroyLabel() {
    if (g_label.hwnd) DestroyWindow(g_label.hwnd);
    g_label = {};
}

// ---- Drawing ----

// A pill and its arrow as one shape. The arrow's three corners are rounded.
void LabelShape(Gdiplus::GraphicsPath& path, float w, float h, float scale) {
    using Gdiplus::PointF;
    float i = 0.5f, d = h - 2 * i, b = h - i;  // fully round ends; b is the pill's bottom
    float cx = w / 2, tipRound = kLabelArrowTip * scale, baseRound = kLabelArrowBase * scale;
    PointF right{cx + kLabelArrowHalf * scale, b}, tip{cx, b + kLabelArrow * scale};
    PointF left{cx - kLabelArrowHalf * scale, b};

    // `distance` from `from` toward `to`.
    auto toward = [](PointF from, PointF to, float distance) {
        float dx = to.X - from.X, dy = to.Y - from.Y, length = std::hypot(dx, dy);
        return PointF{from.X + dx / length * distance, from.Y + dy / length * distance};
    };
    // Rounds the corner at `c`, from `a` to `b`, as a quadratic curve.
    auto corner = [&path](PointF a, PointF c, PointF b) {
        path.AddBezier(a, PointF{a.X + (c.X - a.X) * 2 / 3, a.Y + (c.Y - a.Y) * 2 / 3},
                       PointF{b.X + (c.X - b.X) * 2 / 3, b.Y + (c.Y - b.Y) * 2 / 3}, b);
    };

    path.AddArc(i, i, d, d, 180, 90);
    path.AddArc(w - i - d, i, d, d, 270, 90);
    path.AddArc(w - i - d, i, d, d, 0, 90);
    corner(PointF{right.X + baseRound, b}, right, toward(right, tip, baseRound));
    corner(toward(tip, right, tipRound), tip, toward(tip, left, tipRound));
    corner(toward(left, tip, baseRound), left, PointF{left.X - baseRound, b});
    path.AddArc(i, i, d, d, 90, 90);
    path.CloseFigure();
}

// The label's font, at the screen's `scale` (follows Fonts -> Dock Hover Labels).
struct LabelFont {
    std::unique_ptr<Gdiplus::FontFamily> family;
    Gdiplus::Font font;
    Gdiplus::StringFormat format;

    explicit LabelFont(float scale)
        : family(MakeGdiplusFontFamily(g_settings.fontLabels)),
          font(family.get(), kLabelFontSize * scale, Gdiplus::FontStyleRegular,
               Gdiplus::UnitPixel) {
        format.SetAlignment(Gdiplus::StringAlignmentCenter);
        format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    }
};

// How wide `text` is drawn. The label is placed each frame while icons move,
// so it's measured again only when the name, scale, or selected font changes.
float LabelTextWidth(std::wstring const& text, float scale) {
    static std::wstring measuredText, measuredFont;
    static uint64_t measuredGen = 0;
    static float measuredScale = 0, measuredWidth = 0;
    uint64_t curGen = g_fontStoreGen.load(std::memory_order_relaxed);
    if (text == measuredText && scale == measuredScale && g_settings.fontLabels == measuredFont &&
        curGen == measuredGen) {
        return measuredWidth;
    }
    namespace gp = Gdiplus;
    LabelFont label(scale);
    gp::RectF bounds;
    gp::Bitmap probe(1, 1, PixelFormat32bppPARGB);
    gp::Graphics g(&probe);
    g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
    g.MeasureString(text.c_str(), (INT)text.size(), &label.font, gp::PointF(0, 0), &label.format,
                    &bounds);
    measuredText = text;
    measuredFont = g_settings.fontLabels;
    measuredGen = curGen;
    measuredScale = scale;
    measuredWidth = bounds.Width;
    return measuredWidth;
}

// With its arrow's tip at `tip`, on screen.
void DrawLabel(std::wstring const& text, POINT tip, float scale) {
    namespace gp = Gdiplus;
    int h = (int)std::round(kLabelHeight * scale);
    // Never narrower than the round ends and the arrow's base, or a short name's
    // arrow would run into the curves.
    float minWidth = h + 2 * (kLabelArrowHalf + kLabelArrowBase) * scale;
    int w = (int)std::ceil(std::max(LabelTextWidth(text, scale) + 2 * kLabelPadX * scale,
                                    minWidth));
    int height = h + (int)std::ceil(kLabelArrow * scale) + 1;
    RECT rect{tip.x - w / 2, tip.y - height, tip.x - w / 2 + w, tip.y};

    // Cache AppsUseLightTheme for 1s to avoid per-frame registry reads during 120fps hover movement
    static ULONGLONG s_lastAppsThemeTick = 0;
    static bool s_cachedAppsLight = true;
    ULONGLONG nowLblTick = GetTickCount64();
    if (s_lastAppsThemeTick == 0 || (nowLblTick - s_lastAppsThemeTick) >= 1000ULL) {
        DWORD appsLight = 1, sz = sizeof(appsLight);
        if (RegGetValueW(HKEY_CURRENT_USER,
                         L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &appsLight, &sz) ==
            ERROR_SUCCESS) {
            s_cachedAppsLight = (appsLight != 0);
        }
        s_lastAppsThemeTick = nowLblTick;
    }
    bool sysLight = s_cachedAppsLight;

    BgImageSpec const& tipImg = EffectiveTooltipBgImage();
    uint64_t styleSig = 1469598103934665603ULL;
    auto mixL = [&](uint64_t v) { styleSig ^= v; styleSig *= 1099511628211ULL; };
    mixL(sysLight ? 1ULL : 0ULL);
    mixL((uint64_t)(int)std::lround(scale * 1000.0f));
    mixL((uint64_t)g_settings.tooltipBackground);
    mixL((uint64_t)g_settings.tooltipOpacity);
    mixL(((uint64_t)g_settings.tooltipColor[0] << 16) | ((uint64_t)g_settings.tooltipColor[1] << 8) |
         (uint64_t)g_settings.tooltipColor[2]);
    mixL((uint64_t)EffectiveGlobalAppearance());
    mixL((uint64_t)g_settings.globalLook.background);
    mixL(((uint64_t)g_settings.globalLook.color[0] << 16) | ((uint64_t)g_settings.globalLook.color[1] << 8) |
         (uint64_t)g_settings.globalLook.color[2]);
    mixL(g_settings.dockChameleon ? (uint64_t)(1000 + g_settings.dockChameleonStrength) : 0ULL);
    mixL(g_settings.dockGlassTint
             ? (((uint64_t)g_settings.dockGlassTintStrength << 24) |
                ((uint64_t)g_settings.dockGlassTintColor[0] << 16) |
                ((uint64_t)g_settings.dockGlassTintColor[1] << 8) |
                (uint64_t)g_settings.dockGlassTintColor[2])
             : 0ULL);
    mixL(g_fontStoreGen.load(std::memory_order_relaxed));
    for (wchar_t ch : g_settings.fontLabels) mixL((uint64_t)ch);
    mixL((uint64_t)tipImg.source);
    if (tipImg.Active()) {
        for (wchar_t ch : tipImg.path) mixL((uint64_t)ch);
        mixL((uint64_t)tipImg.opacity);
        mixL((uint64_t)tipImg.blur);
        mixL((uint64_t)tipImg.cropX);
        mixL((uint64_t)tipImg.cropY);
        mixL((uint64_t)tipImg.cropZoom);
        mixL((tipImg.solid ? 2ULL : 0ULL) | (tipImg.keepTint ? 1ULL : 0ULL));
    }

    if (g_label.shown && text == g_label.text && g_label.styleSig == styleSig &&
        (g_label.rect.right - g_label.rect.left) == w &&
        (g_label.rect.bottom - g_label.rect.top) == height) {
        if (EqualRect(&rect, &g_label.rect)) return;
        // Zero-redraw move fast path: reposition layered window without allocating a DIB or redrawing GDI+
        POINT pos{rect.left, rect.top};
        if (UpdateLayeredWindow(g_label.hwnd, nullptr, &pos, nullptr, nullptr, nullptr, 0, nullptr, 0)) {
            g_label.rect = rect;
            return;
        }
    }

    LabelFont label(scale);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    if (HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0)) {
        {
            gp::Bitmap canvas(w, height, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            gp::Graphics g(&canvas);
            g.Clear(gp::Color(0, 0, 0, 0));
            g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
            gp::GraphicsPath path;
            LabelShape(path, (float)w, (float)h, scale);
            Background tipBg = g_settings.tooltipBackground;
            int tipOp = g_settings.tooltipOpacity;
            uint8_t tipR = g_settings.tooltipColor[0];
            uint8_t tipG = g_settings.tooltipColor[1];
            uint8_t tipB = g_settings.tooltipColor[2];
            if (tipBg == Background::Sync) {
                Look gl = GlobalLook(true);
                if (g_settings.dockChameleon) ApplyWallpaperChameleon(gl);
                uint8_t tRgb[3]{}; int tStr = 0;
                if (ResolveGlobalGlassTint(tRgb, tStr)) ApplyColorTintToLook(gl, tRgb, tStr);
                tipBg = gl.background;
                if (tipBg == Background::Custom) {
                    tipR = gl.color[0]; tipG = gl.color[1]; tipB = gl.color[2];
                }
            }
            bool tooltipIsLight = sysLight;
            Color fillColor{0, 0xCC, 0xCC, 0xCC};
            if (tipBg != Background::None) {
                BYTE alpha = (BYTE)std::clamp(tipOp * 255 / 100, 0, 255);
                if (tipBg == Background::Custom) {
                    tooltipIsLight = IsLightColor(tipR, tipG, tipB);
                    fillColor = Color{alpha, tipR, tipG, tipB};
                } else {
                    tooltipIsLight = (tipBg == Background::Light) ||
                                     (tipBg == Background::System && sysLight);
                    fillColor = tooltipIsLight ? Color{alpha, 0xEA, 0xEC, 0xF2}
                                               : Color{alpha, 0x24, 0x26, 0x2E};
                }
            }

            bool drewTipImg = false;
            bool drewSolidTipImg = false;
            if (tipImg.Active()) {
                std::vector<BYTE> tipPx;
                float avgLum = 0.5f;
                if (RenderFocalBgImage(tipImg, w, height, tipPx, true, &avgLum)) {
                    gp::GraphicsState stClip = g.Save();
                    g.SetClip(&path);
                    gp::Bitmap tipBmp(w, height, w * 4, PixelFormat32bppPARGB, tipPx.data());
                    g.DrawImage(&tipBmp, 0, 0, w, height);
                    g.Restore(stClip);
                    drewTipImg = true;
                    drewSolidTipImg = tipImg.solid;
                    if (tipImg.solid || tipImg.opacity >= 45) tooltipIsLight = (avgLum > 0.54f);
                }
            }
            if (tipBg != Background::None && (!drewTipImg || tipImg.KeepGlassOverlay())) {
                Color veil = fillColor;
                if (drewTipImg) {
                    veil.A = (BYTE)std::clamp((int)fillColor.A * 42 / 100, 18, 128);
                }
                gp::SolidBrush fill(GdiColor(veil));
                g.FillPath(&fill, &path);
                if (drewTipImg && veil.A >= 85) tooltipIsLight = IsLightColor(veil.R, veil.G, veil.B);
            }

            if (tipBg != Background::None || drewTipImg) {
                gp::Pen tipRim(tooltipIsLight ? gp::Color(48, 0, 0, 0) : gp::Color(58, 255, 255, 255),
                               std::max(1.0f, 1.0f * scale));
                g.DrawPath(&tipRim, &path);
            }

            // The dock's inner glow, flipped past the box's bottom into the arrow.
            Color glow = GlowColor(fillColor, kLabelGlowStrength);
            gp::Color colors[kGlowSteps * 2];
            gp::REAL positions[kGlowSteps * 2];
            int i = 0;
            for (auto [offset, strength] : GlowStops(kLabelGlowReach)) {
                Color color = glow;
                color.A = (uint8_t)std::lround(glow.A * strength);
                colors[i] = GdiColor(color);
                positions[i++] = offset;
            }
            if (!drewSolidTipImg) {
                gp::LinearGradientBrush glowBrush(gp::PointF(0, 0), gp::PointF(0, (gp::REAL)h),
                                                  GdiColor(glow), GdiColor(glow));
                glowBrush.SetInterpolationColors(colors, positions, kGlowSteps * 2);
                glowBrush.SetWrapMode(gp::WrapModeTileFlipY);
                g.FillPath(&glowBrush, &path);
            }

            Color ink = tooltipIsLight ? kLabelInkOnLight : kLabelInkOnDark;
            gp::SolidBrush inkBrush(GdiColor(ink));
            g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
            g.DrawString(text.c_str(), (INT)text.size(), &label.font,
                         gp::RectF(0, 0, (gp::REAL)w, (gp::REAL)h), &label.format, &inkBrush);
        }
        HGDIOBJ old = SelectObject(dc, bmp);
        POINT pos{rect.left, rect.top}, zero{};
        SIZE size{w, height};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(g_label.hwnd, nullptr, &pos, &size, dc, &zero, 0, &blend, ULW_ALPHA);
        SelectObject(dc, old);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);

    if (!g_label.shown) {
        SetWindowPos(g_label.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    g_label = {g_label.hwnd, text, rect, true, styleSig};
}

// The taskbar on `monitor`. Finding one enumerates every top-level window, too
// slow for each frame, so the last one found is kept while it's still there.
// On the taskbar's thread.
HWND TaskbarOnMonitor(HMONITOR monitor) {
    static HWND found = nullptr;
    DWORD pid = 0;
    WCHAR cls[32];
    if (found && GetWindowThreadProcessId(found, &pid) && pid == GetCurrentProcessId() &&
        GetClassName(found, cls, ARRAYSIZE(cls)) &&
        (!_wcsicmp(cls, L"Shell_TrayWnd") || !_wcsicmp(cls, L"Shell_SecondaryTrayWnd")) &&
        MonitorFromWindow(found, MONITOR_DEFAULTTONEAREST) == monitor) {
        return found;
    }
    found = nullptr;
    ForEachTaskbarWindow([&](HWND tb, bool) {
        if (!found && MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST) == monitor) found = tb;
    });
    return found;
}

// A point in the plate's panel, on screen, with the window of the taskbar under
// the pointer (its content starts at the window's corner). Returns the screen's
// scale, or 0 when it can't tell.
float PanelToScreen(Plate& p, wf::Point point, POINT& out, RECT& window) {
    auto panel = p.panel.get();
    auto root = panel ? panel.XamlRoot() : nullptr;
    auto content = root ? root.Content() : nullptr;
    POINT cursor;
    HWND taskbar = nullptr;
    if (content && GetCursorPos(&cursor)) {
        taskbar = TaskbarOnMonitor(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST));
    }
    if (!taskbar || !GetWindowRect(taskbar, &window)) return 0;
    float scale = (float)root.RasterizationScale();
    auto at = panel.TransformToVisual(content).TransformPoint(point);
    out = {window.left + std::lround(at.X * scale), window.top + std::lround(at.Y * scale)};
    return scale;
}

// With its arrow's tip at (`x`, `tipY`) in the plate's panel.
void ShowLabel(Plate& p, std::wstring const& name, float x, float tipY) {
    POINT tip;
    RECT window;
    float scale = name.empty() ? 0 : PanelToScreen(p, {x, tipY}, tip, window);
    if (scale <= 0 || !EnsureLabelWindow()) return HideLabel();
    DrawLabel(name, tip, scale);
}

// Where the label's arrow tip goes over an icon `height` tall, as magnified
// (icons grow from their bottom): never lower than the dock's top edge.
float LabelTipY(Plate const& p, float height) {
    float bottom = p.top + g_size.padY + g_size.icon;
    return std::min(bottom - height - kLabelGap, p.top - kLabelDockGap);
}

// Over the icon under the pointer.
void UpdateLabel(Plate* p) {
    if (!p || !g_pointerOver || g_dragging || g_extraDrag.active || g_extraDrag.holdingPostDrop || DockHidden()) {
        return HideLabel();
    }
    if (!g_settings.tooltips) {
        HideLabel();
        if (g_settings.hideStartTooltip) {
            for (auto& item : g_row) {
                float x = item.center + item.shift;
                if (std::fabs(g_pointerX - x) > item.width * item.scale / 2) continue;
                if (auto el = item.element.get()) HideStockToolTip(el);
                break;
            }
        }
        return;
    }
    if (g_labelSuppressed) return HideLabel();
    for (auto& item : g_row) {
        float x = item.center + item.shift;
        if (std::fabs(g_pointerX - x) > item.width * item.scale / 2) continue;
        if (item.folderStackIdx >= 0) {
            if (auto* fs = FolderStackAt(*p, item.folderStackIdx)) {
                auto name = FolderStackDisplayName(fs->slotIndex);
                return ShowLabel(*p, name, p->originX + x, LabelTipY(*p, g_size.icon * item.scale));
            }
        }
        if (item.liveWidgetIdx >= 0) {
            if (auto* lw = LiveWidgetAt(*p, item.liveWidgetIdx)) {
                return ShowLabel(*p, LiveWidgetTooltipText(lw->mode), p->originX + x,
                                 LabelTipY(*p, g_size.icon * item.scale) + item.liftY);
            }
        }
        if (item.trash) {
            PCWSTR name = UseTrashName() ? L"Trash" : L"Recycle Bin";
            float tipY = LabelTipY(*p, TrashArtHeight(p->trashState == 1) * item.scale);
            return ShowLabel(*p, name, p->originX + x, tipY);
        }
        if (item.startTile) {
            return ShowLabel(*p, L"Start", p->originX + x, LabelTipY(*p, g_size.icon * item.scale) + item.liftY);
        }
        auto el = item.element.get();
        if (!el) break;
        HideStockToolTip(el);
        auto name = UseFinderName() && IsFileExplorer(el) ? L"Finder" : AppName(el);
        return ShowLabel(*p, name, p->originX + x, LabelTipY(*p, g_size.icon * item.scale));
    }
    HideLabel();
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/07_liquid_glass_and_frames.hpp
// Purpose: Liquid Glass D3D11/D2D1 refraction engine, OnFrame animation loop, System Tray styling & hot corners, visual-tree scanning, pointer tracking, and ResetAll.
// <<< MODULE_HEADER_END
// =============================================================================
// LIQUID GLASS
// =============================================================================
// The dock's rim bends what's behind it, as in MacOS-Style-LiquidGlass. The
// blur above is a composition effect, and composition has no effect that moves
// pixels around; only DWM sees what's behind a window (Open Fluid Glass bends
// it there, in DWM's own shader, which a mod in Explorer can't reach). So the
// dock bends a picture of the screen instead: the bottom of it, through the
// Desktop Duplication API, bent and blurred by Direct2D into a composition
// surface that takes the blur's place. The taskbars and the labels are left out
// of that picture, and so out of screenshots, or the dock would bend itself.
//
// Win+Ctrl+Shift+G freezes it, so the dock shows in screenshots. Win+Ctrl+Shift+K
// stops it until the settings are next saved, from a thread of its own, so it
// works even if the taskbar's thread is stuck. Everything else is on the
// taskbar's thread. If anything fails, the frosted blur comes back.

MIDL_INTERFACE("25297D5C-3AD4-4C9C-B5CF-E36A38512330")
IDockCompositorInterop : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE CreateCompositionSurfaceForHandle(HANDLE swapChain,
                                                                        void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCompositionSurfaceForSwapChain(IUnknown* swapChain,
                                                                           void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateGraphicsDevice(IUnknown* renderingDevice,
                                                           void** result) = 0;
};
__CRT_UUID_DECL(IDockCompositorInterop, 0x25297d5c, 0x3ad4, 0x4c9c, 0xb5, 0xcf, 0xe3, 0x6a, 0x38,
                0x51, 0x23, 0x30)

MIDL_INTERFACE("FD04E6E3-FE0C-4C3C-AB19-A07601A576EE")
IDockDrawingSurfaceInterop : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE BeginDraw(const RECT* updateRect, REFIID iid,
                                                void** updateObject, POINT* updateOffset) = 0;
    virtual HRESULT STDMETHODCALLTYPE EndDraw() = 0;
    virtual HRESULT STDMETHODCALLTYPE Resize(SIZE sizePixels) = 0;
    virtual HRESULT STDMETHODCALLTYPE Scroll(const RECT* scrollRect, const RECT* clipRect,
                                             int offsetX, int offsetY) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResumeDraw() = 0;
    virtual HRESULT STDMETHODCALLTYPE SuspendDraw() = 0;
};
__CRT_UUID_DECL(IDockDrawingSurfaceInterop, 0xfd04e6e3, 0xfe0c, 0x4c3c, 0xab, 0x19, 0xa0, 0x76,
                0x01, 0xa5, 0x76, 0xee)

constexpr GUID kDisplacementMapId = {  // CLSID_D2D1DisplacementMap
    0xedc48364, 0x0417, 0x4111, {0x94, 0x50, 0x43, 0x84, 0x5f, 0xa9, 0xf8, 0x90}};
constexpr GUID kCropId = {  // CLSID_D2D1Crop
    0xe23f7110, 0x0e9a, 0x4324, {0xaf, 0x47, 0x6a, 0x2c, 0x0c, 0x46, 0xf3, 0x5b}};
constexpr GUID kBorderId = {  // CLSID_D2D1Border
    0x2a2d49c0, 0x4acf, 0x43c7, {0x8c, 0x6a, 0x7c, 0x4a, 0x27, 0x87, 0x4d, 0x27}};

constexpr DWORD kExcludeFromCapture = 0x11;  // WDA_EXCLUDEFROMCAPTURE
constexpr UINT kGlassTickMs = 16;            // ~60 Hz cadence for smooth Liquid Glass updates
constexpr DWORD kCaptureWaitMs = 16;         // prompt capture polling with minimal frame jitter
constexpr ULONGLONG kGlassUnseenMs = 2000;   // out of sight this long, the screens are let go
constexpr ULONGLONG kCaptureSettleMs = 150;  // after the taskbars leave the picture
constexpr ULONGLONG kCaptureRetryMs = 2000;
constexpr int kGlassMaxFailures = 5;         // then it's off until the settings change
constexpr float kGlassStripMargin = 8;       // above the dock, in the picture kept

std::atomic<bool> g_glassStopped = false;  // by the emergency stop; saved
bool g_glassFailed = false;                // too often, this session
std::atomic<bool> g_glassActive = false;   // capturing, the taskbars out of the picture
std::atomic<bool> g_glassFrozen = false;   // capture paused, the taskbars shown to it
std::atomic<bool> g_settingsNeedFullCapture = false;  // SettingsUI Live Glass open
std::atomic<HWND> g_settingsLiveHwnd = nullptr;
constexpr UINT kSettingsReleaseDuplMsg = WM_APP + 22;
ULONGLONG g_glassExcludedAt = 0;           // when the taskbars last left the picture
ULONGLONG g_glassRetryAt = 0;              // after a failure
int g_glassFailures = 0;
UINT g_glassTickInterval = 0;              // the timer's, as set
uint64_t g_glassFrames = 0;                // pictures taken from the captures, numbering them
ULONGLONG g_glassUnseenSince = 0;          // when no dock or tray was last shown
// A dock or tray is shown, so the capture threads ask for their pictures to be
// drawn; and one has, not yet handled (only one asks at a time).
std::atomic<bool> g_glassWatching = false;
std::atomic<bool> g_glassFramePosted = false;

std::wstring UserValueName(PCWSTR name);
void StartHotkeys();
void StopHotkeys();

bool DockGlassWanted() {
    if (g_settings.dockLook.background == Background::Sync && !IsGlobalGlass()) {
        return false;
    }
    if (EffectiveDockBgImage().Active()) return false;
    return g_settings.dockEnabled && g_settings.glassStyle != GlassStyle::Off &&
           EffectiveDockLook().background != Background::None && !g_glassStopped &&
           !g_glassFailed && !g_unloading;
}

bool TrayGlassWanted() {
    if (g_settings.trayLook.background == Background::Sync && !IsGlobalGlass()) {
        return false;
    }
    if (EffectiveTrayBgImage().Active()) return false;
    return g_settings.dockEnabled && EffectiveTrayGlass().style != GlassStyle::Off &&
           TrayLook().background != Background::None && !g_glassStopped &&
           !g_glassFailed && !g_unloading;
}

bool TaskbarGlassWanted() {
    return DockGlassWanted() || TrayGlassWanted();
}

bool AnyOverlayUsesLiquidGlass() {
    if (g_glassStopped || g_glassFailed || g_unloading) return false;
    bool swSyncOk = (g_settings.switcherLook.background != Background::Sync) || IsGlobalGlass();
    bool pvSyncOk = (g_settings.previewLook.background != Background::Sync) || IsGlobalGlass();
    bool hdSyncOk = (g_settings.hudLook.background != Background::Sync) || IsGlobalGlass();
    bool sw = g_settings.switcherEnabled && swSyncOk && !EffectiveSwitcherBgImage().Active() &&
              EffectiveSwitcherGlass().style != GlassStyle::Off &&
              SwitcherLook().background != Background::None;
    bool pv = g_settings.previewStyleEnabled && pvSyncOk && !EffectivePreviewBgImage().Active() &&
              EffectivePreviewGlass().style != GlassStyle::Off &&
              PreviewLook().background != Background::None;
    bool hudHasSurfaceImg = (g_settings.hudStyle == HudStyle::RotaryDial)
                                ? EffectiveDialPipeBgImage().Active()
                                : EffectiveHudBgImage().Active();
    bool hd = g_settings.hudEnabled && hdSyncOk && !hudHasSurfaceImg &&
              EffectiveHudGlass().style != GlassStyle::Off &&
              HudLook().background != Background::None;
    return g_isShellHost ? false : (sw || pv || hd);
}

bool GlassWanted() {
    return TaskbarGlassWanted() || AnyOverlayUsesLiquidGlass();
}

// ---- Screenshots ----

// Whether screenshots and recordings leave out the taskbars and the dock's
// labels (the mod's layered windows). Any of Explorer's threads can call it.
void SetCaptureExcluded(bool excluded) {
    bool excludeTaskbar = excluded && !g_settings.dockShowInScreenshots;
    bool excludeLabels = !g_settings.tooltipShowInScreenshots || excludeTaskbar;
    bool excludeOverlays = !g_settings.switcherShowInScreenshots;
    bool excludeMenus = !g_settings.menuShowInScreenshots;
    DWORD tbAffinity = excludeTaskbar ? kExcludeFromCapture : WDA_NONE;
    DWORD lblAffinity = excludeLabels ? kExcludeFromCapture : WDA_NONE;
    DWORD ovAffinity = excludeOverlays ? kExcludeFromCapture : WDA_NONE;
    DWORD menuAffinity = excludeMenus ? kExcludeFromCapture : WDA_NONE;
    if (!excludeTaskbar || TaskbarGlassWanted()) {
        ForEachTaskbarWindow([tbAffinity](HWND tb, bool) {
            if (!SetWindowDisplayAffinity(tb, tbAffinity)) {
                Wh_Log(L"Liquid Glass: can't change whether screenshots show the taskbar: %u",
                       GetLastError());
            }
        });
    }
    struct ExcludeArgs {
        DWORD labelAffinity;
        DWORD overlayAffinity;
        DWORD menuAffinity;
    } args{lblAffinity, ovAffinity, menuAffinity};
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            auto const& a = *(ExcludeArgs const*)l;
            DWORD pid = 0;
            WCHAR cls[64];
            if (GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId() &&
                GetClassName(w, cls, ARRAYSIZE(cls))) {
                bool isLabel = !wcscmp(cls, kWindowClass) &&
                               (GetWindowLongPtr(w, GWL_EXSTYLE) & WS_EX_LAYERED);
                bool isMenuPopup = !wcscmp(cls, L"Xaml_WindowedPopupClass");
                bool isOverlay = !wcscmp(cls, L"XamlExplorerHostIslandWindow") ||
                                 !wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") ||
                                 !wcscmp(cls, L"TaskListThumbnailWnd") ||
                                 !wcscmp(cls, L"MultitaskingViewFrame") ||
                                 !wcscmp(cls, L"Windows.UI.Core.CoreWindow");
                if (isLabel) SetWindowDisplayAffinity(w, a.labelAffinity);
                else if (isMenuPopup) SetWindowDisplayAffinity(w, a.menuAffinity);
                else if (isOverlay) SetWindowDisplayAffinity(w, a.overlayAffinity);
            }
            return TRUE;
        },
        (LPARAM)&args);
}

// A new label window respects both Hover Label Show-in-Screenshots and Liquid Glass capture state.
void MatchGlassCaptureVisibility(HWND hwnd) {
    bool exclude = !g_settings.tooltipShowInScreenshots ||
                   (g_glassActive && TaskbarGlassWanted() && !g_glassFrozen &&
                    !g_settings.dockShowInScreenshots);
    SetWindowDisplayAffinity(hwnd, exclude ? kExcludeFromCapture : WDA_NONE);
}

// ---- Direct2D ----

template <typename T>
void SetEffectValue(ID2D1Effect* effect, UINT32 index, T const& value) {
    winrt::check_hresult(effect->SetValue(index, D2D1_PROPERTY_TYPE_UNKNOWN, (const BYTE*)&value,
                                          sizeof(value)));
}

winrt::com_ptr<ID2D1Effect> GlassEffect(ID2D1DeviceContext* ctx, GUID const& id,
                                        ID2D1Image* input) {
    winrt::com_ptr<ID2D1Effect> effect;
    winrt::check_hresult(ctx->CreateEffect(id, effect.put()));
    effect->SetInput(0, input, TRUE);
    return effect;
}

winrt::com_ptr<ID2D1Image> EffectOutput(ID2D1Effect* effect) {
    winrt::com_ptr<ID2D1Image> image;
    effect->GetOutput(image.put());
    return image;
}

D2D1_MATRIX_3X2_F D2DTranslation(float x, float y) {
    D2D1_MATRIX_3X2_F m{};
    m._11 = m._22 = 1;
    m._31 = x;
    m._32 = y;
    return m;
}

D2D1_MATRIX_3X2_F D2DRotation(float deg, float cx, float cy) {
    float rad = deg * 0.01745329252f;
    float c = std::cos(rad), s = std::sin(rad);
    D2D1_MATRIX_3X2_F m{};
    m._11 = c;
    m._12 = s;
    m._21 = -s;
    m._22 = c;
    m._31 = cx - cx * c + cy * s;
    m._32 = cy - cx * s - cy * c;
    return m;
}

D2D1_MATRIX_3X2_F D2DScale(float sx, float sy, float cx, float cy) {
    D2D1_MATRIX_3X2_F m{};
    m._11 = sx;
    m._22 = sy;
    m._31 = cx - cx * sx;
    m._32 = cy - cy * sy;
    return m;
}

D2D1_MATRIX_3X2_F D2DRotScale(float deg, float sc, float cx, float cy) {
    float rad = deg * 0.01745329252f;
    float c = std::cos(rad) * sc, s = std::sin(rad) * sc;
    D2D1_MATRIX_3X2_F m{};
    m._11 = c;
    m._12 = s;
    m._21 = -s;
    m._22 = c;
    m._31 = cx - cx * c + cy * s;
    m._32 = cy - cx * s - cy * c;
    return m;
}

// Each color channel times `scale`, plus `offset`; with `clamp`, held within
// 0 to 1 (see SetBlurVisual).
winrt::com_ptr<ID2D1Image> ColorScale(ID2D1DeviceContext* ctx, ID2D1Image* input, float scale,
                                      float offset, bool clamp,
                                      std::vector<winrt::com_ptr<ID2D1Effect>>& keep) {
    auto& effect = keep.emplace_back(GlassEffect(ctx, kColorMatrixId, input));
    D2D1_MATRIX_5X4_F matrix{};
    matrix.m[0][0] = matrix.m[1][1] = matrix.m[2][2] = scale;
    matrix.m[3][3] = 1;
    matrix.m[4][0] = matrix.m[4][1] = matrix.m[4][2] = offset;
    SetEffectValue(effect.get(), 0, matrix);
    SetEffectValue(effect.get(), 2, (BOOL)clamp);
    return EffectOutput(effect.get());
}

// Luminance-preserving saturation boost (vibrancyPct = 100..160) via D2D1ColorMatrix.
winrt::com_ptr<ID2D1Image> ApplyGlassVibrancy(ID2D1DeviceContext* ctx, ID2D1Image* input,
                                              int vibrancyPct,
                                              std::vector<winrt::com_ptr<ID2D1Effect>>& keep) {
    if (vibrancyPct <= 100) {
        winrt::com_ptr<ID2D1Image> out;
        out.copy_from(input);
        return out;
    }
    float s = std::clamp((float)vibrancyPct / 100.0f, 1.0f, 1.8f);
    float inv = 1.0f - s;
    float rW = inv * 0.2126f, gW = inv * 0.7152f, bW = inv * 0.0722f;
    auto& effect = keep.emplace_back(GlassEffect(ctx, kColorMatrixId, input));
    D2D1_MATRIX_5X4_F m{};
    m.m[0][0] = rW + s; m.m[0][1] = rW;     m.m[0][2] = rW;
    m.m[1][0] = gW;     m.m[1][1] = gW + s; m.m[1][2] = gW;
    m.m[2][0] = bW;     m.m[2][1] = bW;     m.m[2][2] = bW + s;
    m.m[3][3] = 1.0f;
    SetEffectValue(effect.get(), 0, m);
    SetEffectValue(effect.get(), 2, (BOOL)TRUE);
    return EffectOutput(effect.get());
}

// Isolates one RGB channel (ch: 0=R, 1=G, 2=B) with A=1 so D2DColorMatrix's
// premultiplied alpha pass preserves G and B; B8G8R8A8_UNORM PLUS clamps A to 1.
winrt::com_ptr<ID2D1Image> IsolateGlassChannel(ID2D1DeviceContext* ctx, ID2D1Image* input, int ch,
                                               std::vector<winrt::com_ptr<ID2D1Effect>>& keep) {
    auto& effect = keep.emplace_back(GlassEffect(ctx, kColorMatrixId, input));
    D2D1_MATRIX_5X4_F m{};
    m.m[ch][ch] = 1.0f;
    m.m[3][3] = 1.0f;
    SetEffectValue(effect.get(), 0, m);
    SetEffectValue(effect.get(), 2, (BOOL)TRUE);
    return EffectOutput(effect.get());
}

// 128x128 seamless frosted micro-grain pixel table (built once, shared across D2D contexts).
std::vector<BYTE> const& GlassGrainPixels128() {
    static const std::vector<BYTE> kGrain = [] {
        std::vector<BYTE> px(128u * 128u * 4u, 0);
        uint32_t s = 0x517CC1B7u;
        for (size_t i = 0; i < 128u * 128u; ++i) {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            uint32_t v = (s >> 24) & 0xFFu;
            // Subtle centered etched-quartz sparkle (bright specks & soft midtones)
            uint8_t c = (v > 148u) ? 255 : (v < 96u ? 20 : 128);
            uint8_t a = (v > 148u) ? (uint8_t)(45 + ((v - 148u) * 140u) / 107u)
                      : (v < 96u ? (uint8_t)(28 + ((96u - v) * 72u) / 96u) : 14);
            px[i * 4 + 0] = (BYTE)((c * a) / 255u);
            px[i * 4 + 1] = (BYTE)((c * a) / 255u);
            px[i * 4 + 2] = (BYTE)((c * a) / 255u);
            px[i * 4 + 3] = a;
        }
        return px;
    }();
    return kGrain;
}

void DrawGlassGrainOverlay(ID2D1DeviceContext* ctx, D2D1_RECT_F const& bounds, int grainPct,
                           winrt::com_ptr<ID2D1Bitmap1>* cacheBmp = nullptr,
                           winrt::com_ptr<ID2D1BitmapBrush1>* cacheBrush = nullptr) {
    if (!ctx || grainPct <= 0) return;
    float op = std::clamp((float)grainPct / 20.0f * 0.42f, 0.0f, 0.45f);
    if (cacheBmp && cacheBrush) {
        if (!*cacheBmp || !*cacheBrush) {
            *cacheBrush = nullptr;
            *cacheBmp = nullptr;
            auto const& px = GlassGrainPixels128();
            D2D1_BITMAP_PROPERTIES1 props{{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED},
                                          96, 96, D2D1_BITMAP_OPTIONS_NONE, nullptr};
            if (FAILED(ctx->CreateBitmap(D2D1_SIZE_U{128, 128}, px.data(), 128 * 4, &props, cacheBmp->put()))) {
                return;
            }
            D2D1_BITMAP_BRUSH_PROPERTIES1 bProps{D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP,
                                                 D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR};
            D2D1_BRUSH_PROPERTIES baseProps{op, D2DTranslation(0.0f, 0.0f)};
            if (FAILED(ctx->CreateBitmapBrush(cacheBmp->get(), &bProps, &baseProps, cacheBrush->put()))) {
                *cacheBmp = nullptr;
                return;
            }
        } else {
            (*cacheBrush)->SetOpacity(op);
        }
        ctx->FillRectangle(&bounds, cacheBrush->get());
        return;
    }
    auto const& px = GlassGrainPixels128();
    D2D1_BITMAP_PROPERTIES1 props{{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED},
                                  96, 96, D2D1_BITMAP_OPTIONS_NONE, nullptr};
    winrt::com_ptr<ID2D1Bitmap1> bmp;
    if (FAILED(ctx->CreateBitmap(D2D1_SIZE_U{128, 128}, px.data(), 128 * 4, &props, bmp.put()))) {
        return;
    }
    D2D1_BITMAP_BRUSH_PROPERTIES1 bProps{D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP,
                                         D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR};
    D2D1_BRUSH_PROPERTIES baseProps{op, D2DTranslation(0.0f, 0.0f)};
    winrt::com_ptr<ID2D1BitmapBrush1> brush;
    if (SUCCEEDED(ctx->CreateBitmapBrush(bmp.get(), &bProps, &baseProps, brush.put()))) {
        ctx->FillRectangle(&bounds, brush.get());
    }
}

void DrawGlassCausticAndRipple(ID2D1DeviceContext* ctx, float w, float h, float k,
                               float causticX, float causticY, float causticAlpha,
                               float rippleX, float rippleY, float ripplePhase) {
    if (!ctx || w <= 2.0f || h <= 2.0f) return;
    // Interactive Rim Specular Caustic along top & bottom glass bevels closest to cursor
    if (causticAlpha > 0.01f && causticX >= -20.0f && causticX <= w + 20.0f) {
        float cx = std::clamp(causticX, 0.0f, w);
        float rx = std::clamp(h * 1.45f, 48.0f * k, 180.0f * k);
        float ry = std::clamp(h * 0.24f, 5.0f * k, 18.0f * k);
        float topWeight = std::clamp(1.15f - (causticY / std::max(1.0f, h)) * 0.65f, 0.35f, 1.0f);
        float botWeight = std::clamp(0.45f + (causticY / std::max(1.0f, h)) * 0.60f, 0.30f, 0.95f);

        float cMul = std::clamp((float)g_settings.glassCausticIntensity / 100.0f, 0.0f, 2.0f);
        auto drawBevelSheen = [&](float cy, float strength) {
            float a0 = std::clamp(0.42f * strength * causticAlpha * cMul, 0.0f, 0.92f);
            float a1 = std::clamp(0.16f * strength * causticAlpha * cMul, 0.0f, 0.55f);
            if (a0 <= 0.004f) return;
            D2D1_GRADIENT_STOP stops[3] = {
                {0.0f, {1.0f, 1.0f, 1.0f, a0}},
                {0.45f, {0.90f, 0.96f, 1.0f, a1}},
                {1.0f, {1.0f, 1.0f, 1.0f, 0.0f}},
            };
            winrt::com_ptr<ID2D1GradientStopCollection> coll;
            if (FAILED(ctx->CreateGradientStopCollection(stops, 3, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, coll.put()))) return;
            D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES rgp{{cx, cy}, {0.0f, 0.0f}, rx, ry};
            winrt::com_ptr<ID2D1RadialGradientBrush> br;
            if (SUCCEEDED(ctx->CreateRadialGradientBrush(&rgp, nullptr, coll.get(), br.put()))) {
                D2D1_ELLIPSE ell{{cx, cy}, rx, ry};
                ctx->FillEllipse(&ell, br.get());
            }
        };
        drawBevelSheen(1.5f * k, topWeight);
        drawBevelSheen(h - 1.5f * k, botWeight * 0.72f);
    }

    // Traveling bevel caustic shimmer along top & bottom dock glass rims as the ripple wave passes
    // (pure edge-light catch, zero drawn circle ring)
    if (ripplePhase > 0.001f && ripplePhase < 1.0f && rippleX >= -20.0f && rippleX <= w + 20.0f) {
        float ripEase = 1.0f - (1.0f - ripplePhase) * (1.0f - ripplePhase);
        float spread = (12.0f * k) + ripEase * std::max(h * 2.85f, 210.0f * k);
        float env = std::sin(ripplePhase * 3.14159265f) * (1.0f - ripplePhase * 0.35f);
        float pulseRx = std::clamp(h * 0.72f, 26.0f * k, 84.0f * k);
        float pulseRy = std::clamp(h * 0.19f, 4.5f * k, 13.0f * k);
        auto drawRimPulse = [&](float px, float py, float weight) {
            if (px < -pulseRx || px > w + pulseRx) return;
            float a0 = std::clamp(0.56f * env * weight, 0.0f, 0.85f);
            float a1 = std::clamp(0.22f * env * weight, 0.0f, 0.45f);
            if (a0 <= 0.006f) return;
            D2D1_GRADIENT_STOP stops[3] = {
                {0.0f, {1.0f, 1.0f, 1.0f, a0}},
                {0.48f, {0.86f, 0.96f, 1.0f, a1}},
                {1.0f, {1.0f, 1.0f, 1.0f, 0.0f}},
            };
            winrt::com_ptr<ID2D1GradientStopCollection> coll;
            if (FAILED(ctx->CreateGradientStopCollection(stops, 3, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, coll.put()))) return;
            D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES rgp{{px, py}, {0.0f, 0.0f}, pulseRx, pulseRy};
            winrt::com_ptr<ID2D1RadialGradientBrush> br;
            if (SUCCEEDED(ctx->CreateRadialGradientBrush(&rgp, nullptr, coll.get(), br.put()))) {
                D2D1_ELLIPSE ell{{px, py}, pulseRx, pulseRy};
                ctx->FillEllipse(&ell, br.get());
            }
        };
        drawRimPulse(rippleX - spread, 1.5f * k, 1.0f);
        drawRimPulse(rippleX + spread, 1.5f * k, 1.0f);
        drawRimPulse(rippleX - spread, h - 1.5f * k, 0.78f);
        drawRimPulse(rippleX + spread, h - 1.5f * k, 0.78f);
        (void)rippleY;
    }
}

// A function from a system DLL, looked up as the mod's headers or libraries
// may lack it. The DLL is one the mod imports, so it's already loaded and no
// reference is added; failing that, it's loaded from System32 only.
template <typename F>
F LoadSystemFunction(PCWSTR dll, PCSTR name) {
    HMODULE module = GetModuleHandleW(dll);
    if (!module) module = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto f = module ? (F)GetProcAddress(module, name) : nullptr;
    if (!f) winrt::throw_hresult(E_NOINTERFACE);
    return f;
}

// Direct3D calls made outside Direct2D take its lock, as composition shares the
// device.
struct GlassLock {
    ID2D1Multithread* lock;
    explicit GlassLock(ID2D1Multithread* l) : lock(l) {
        if (lock) lock->Enter();
    }
    ~GlassLock() {
        if (lock) lock->Leave();
    }
};

