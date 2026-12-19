// =============================================================================
// POLLING: HOT CORNERS AND AUTO-HIDE
// =============================================================================
// The pointer is checked a dozen times a second. Neither corner fires over
// full screen apps or while dragging.

bool g_cornerArmed[4] = {true, true, true, true};
ULONGLONG g_cornerEnterAt[4] = {0, 0, 0, 0};
int g_trayAwayTicks = 0;

bool AnyHotCornerActive() {
    for (int i = 0; i < 4; i++) {
        if (g_settings.hotCorners[i] != HotCornerAction::Off) return true;
    }
    return false;
}

// Whether `hwnd` belongs to a menu or panel, like those the dock and tray
// open. With `popups`, an app's own pop-ups count too.
bool IsFlyout(HWND hwnd, bool popups) {
    HWND root = hwnd ? GetAncestor(hwnd, GA_ROOT) : nullptr;
    WCHAR cls[96];
    if (!root || !GetClassNameW(root, cls, ARRAYSIZE(cls))) return false;
    for (PCWSTR notFlyout : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW"}) {
        if (!wcscmp(cls, notFlyout)) return false;
    }
    for (PCWSTR flyout :
         {L"#32768" /* menus */, L"Xaml_WindowedPopupClass", L"XamlExplorerHostIslandWindow",
          L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow",
          L"MacDockStackPopupWnd", L"MacDockSpotlightWnd",
          L"Windows.UI.Core.CoreWindow", L"ControlCenterWindow"}) {
        if (!wcscmp(cls, flyout)) return true;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(root, &pid);
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        WCHAR path[MAX_PATH];
        DWORD size = ARRAYSIZE(path);
        bool shell = false;
        if (QueryFullProcessImageNameW(process, 0, path, &size)) {
            PCWSTR file = wcsrchr(path, L'\\');
            file = file ? file + 1 : path;
            shell = !_wcsicmp(file, L"ShellExperienceHost.exe") ||
                    !_wcsicmp(file, L"ShellHost.exe");
        }
        CloseHandle(process);
        if (shell) return true;
    }

    if (!popups) return false;
    LONG_PTR style = GetWindowLongPtrW(root, GWL_STYLE);
    LONG_PTR ex = GetWindowLongPtrW(root, GWL_EXSTYLE);
    return (ex & WS_EX_TOPMOST) && (style & WS_POPUP) && !(style & WS_CAPTION);
}


void UpdatePolling() {
    HWND w = EnsureModWindow();
    if (!w) return;
    auto& s = g_settings;
    bool dockOn = s.dockEnabled && !g_unloading;
    bool autoHide = dockOn && s.autoHide != AutoHide::Off;
    if (dockOn &&
        (AnyHotCornerActive() || s.tray == Show::HotCorner || autoHide ||
         s.trayHideTooltips || s.dockChameleon || s.dockMonitorMode == DockMonitorMode::ActiveMonitor ||
         DockPreviewActive() || TrayPreviewActive() ||
         HasFolderStack() || HasLiveWidget() || s.recycleBin || s.allowMoveStartTrash)) {
        SetTimer(w, kPollTimer, 80, nullptr);
    } else {
        KillTimer(w, kPollTimer);
    }
    if ((!dockOn || s.tray != Show::HotCorner) && g_trayRevealed) {
        g_trayRevealed = false;
        if (dockOn) ApplyTrayFrames();
    }
    if (!autoHide) {
        g_dockRevealed = false;  // starts hidden when turned on
        g_dockDismissing = false;
    }
    bool watchWindows = dockOn && UsesWindowAutoHide();
    if (!watchWindows) {
        g_windowMaximized = false;
        g_dockDismissing = false;
        g_pendingDismissHwnd = nullptr;
        g_pendingDismissUntil = 0;
    }
    WatchWindows(watchWindows);
    if (watchWindows) ScheduleMaximizedCheck();  // as things are now, at the new dock size
    WatchTaskView(dockOn);
    SyncMenuSelectionFade(WantDisableMenuSelectionFade());
}

// Windows drops keypresses we send while an administrator window is in front.
bool AdminWindowInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    bool elevated = true;  // a token we can't read is above us too
    HANDLE token;
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION elevation;
        DWORD size;
        elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
                   elevation.TokenIsElevated;
        CloseHandle(token);
    }
    CloseHandle(process);
    return elevated;
}

// Presses the keys in order, then lets go of them in reverse.
bool PressKeys(std::initializer_list<WORD> held) {
    std::vector<INPUT> keys;
    for (WORD key : held) keys.push_back({INPUT_KEYBOARD, {.ki = {key}}});
    for (auto key = std::rbegin(held); key != std::rend(held); ++key)
        keys.push_back({INPUT_KEYBOARD, {.ki = {*key, 0, KEYEVENTF_KEYUP}}});
    return SendInput((UINT)keys.size(), keys.data(), sizeof(INPUT)) == keys.size();
}

// The Windows key gives Start the focus. When it can't be pressed, the taskbar is asked.
void OpenStart() {
    if (!AdminWindowInFront() && PressKeys({VK_LWIN})) return;
    if (HWND tb = FindTaskbar()) PostMessage(tb, WM_SYSCOMMAND, SC_TASKLIST, 0);
}

// Windows key + Tab, or Task View's own shortcut when the keys can't be pressed.
void OpenTaskView() {
    if (!AdminWindowInFront() && PressKeys({VK_LWIN, VK_TAB})) return;
    ShellExecuteW(nullptr, nullptr, L"explorer.exe", L"shell:::{3080F90E-D7AD-11D9-BD98-0000947B0257}",
                  nullptr, SW_SHOWNORMAL);
}

void OpenShowDesktop() {
    if (!AdminWindowInFront() && PressKeys({VK_LWIN, 'D'})) return;
    ShellExecuteW(nullptr, nullptr, L"explorer.exe", L"shell:::{3080F90D-D7AD-11D9-BD98-0000947B0257}",
                  nullptr, SW_SHOWNORMAL);
}

void OpenQuickSettings() {
    if (!AdminWindowInFront() && PressKeys({VK_LWIN, 'A'})) return;
    ShellExecuteW(nullptr, nullptr, L"ms-actioncenter:controlcenter/", nullptr, nullptr,
                  SW_SHOWNORMAL);
}

void OpenNotificationCenter() {
    if (!AdminWindowInFront() && PressKeys({VK_LWIN, 'N'})) return;
    ShellExecuteW(nullptr, nullptr, L"ms-actioncenter:", nullptr, nullptr, SW_SHOWNORMAL);
}

void PutDisplayToSleep() {
    QueueUserWorkItem(
        [](PVOID) -> DWORD {
            Sleep(320);
            SendNotifyMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2);
            return 0;
        },
        nullptr, WT_EXECUTEDEFAULT);
}

void ToggleAudioMute() {
    static constexpr GUID kClsidMmDev = {
        0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
    static constexpr GUID kIidMmDev = {
        0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
    static constexpr GUID kIidEpVol = {
        0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};
    IMMDeviceEnumerator* enumerator = nullptr;
    if (SUCCEEDED(CoCreateInstance(kClsidMmDev, nullptr, CLSCTX_ALL, kIidMmDev,
                                   (void**)&enumerator)) && enumerator) {
        IMMDevice* device = nullptr;
        bool done = false;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) && device) {
            IAudioEndpointVolume* epVol = nullptr;
            if (SUCCEEDED(device->Activate(kIidEpVol, CLSCTX_ALL, nullptr, (void**)&epVol)) && epVol) {
                BOOL muted = FALSE;
                if (SUCCEEDED(epVol->GetMute(&muted))) {
                    epVol->SetMute(!muted, nullptr);
                    done = true;
                }
                epVol->Release();
            }
            device->Release();
        }
        enumerator->Release();
        if (done) return;
    }
    if (!AdminWindowInFront()) PressKeys({VK_VOLUME_MUTE});
}

void RunCustomCornerCommand(std::wstring const& raw) {
    size_t a = raw.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return;
    size_t b = raw.find_last_not_of(L" \t\r\n");
    std::wstring cmd = raw.substr(a, b - a + 1);
    if (cmd.empty()) return;
    std::wstring file, params;
    if (cmd.front() == L'"') {
        size_t endQ = cmd.find(L'"', 1);
        if (endQ != std::wstring::npos) {
            file = cmd.substr(1, endQ - 1);
            if (endQ + 1 < cmd.size()) {
                size_t ps = cmd.find_first_not_of(L" \t", endQ + 1);
                if (ps != std::wstring::npos) params = cmd.substr(ps);
            }
        } else {
            file = cmd.substr(1);
        }
    } else if (GetFileAttributesW(cmd.c_str()) != INVALID_FILE_ATTRIBUTES ||
               cmd.find(L"://") != std::wstring::npos ||
               cmd.rfind(L"ms-", 0) == 0 || cmd.rfind(L"shell:", 0) == 0) {
        file = cmd;
    } else {
        size_t sp = cmd.find(L' ');
        if (sp != std::wstring::npos) {
            file = cmd.substr(0, sp);
            size_t ps = cmd.find_first_not_of(L" \t", sp + 1);
            if (ps != std::wstring::npos) params = cmd.substr(ps);
        } else {
            file = cmd;
        }
    }
    if (file.empty()) return;
    ShellExecuteW(nullptr, L"open", file.c_str(),
                  params.empty() ? nullptr : params.c_str(), nullptr, SW_SHOWNORMAL);
}

void TriggerHotCorner(int idx) {
    switch (g_settings.hotCorners[idx]) {
        case HotCornerAction::Off: return;
        case HotCornerAction::TaskView: OpenTaskView(); return;
        case HotCornerAction::Start: OpenStart(); return;
        case HotCornerAction::ShowDesktop: OpenShowDesktop(); return;
        case HotCornerAction::QuickSettings: OpenQuickSettings(); return;
        case HotCornerAction::Notifications: OpenNotificationCenter(); return;
        case HotCornerAction::LockScreen: LockWorkStation(); return;
        case HotCornerAction::DisplaySleep: PutDisplayToSleep(); return;
        case HotCornerAction::MuteAudio: ToggleAudioMute(); return;
        case HotCornerAction::DockSettings: OpenSettingsWindow(); return;
        case HotCornerAction::Spotlight: MacSpotlight::Toggle(-1); return;
        case HotCornerAction::SiriAI: MacSpotlight::Toggle(5); return;
        case HotCornerAction::RegionSnip: MacSpotlight::StartSnip(); return;
        case HotCornerAction::Custom: RunCustomCornerCommand(g_settings.hotCornerCmds[idx]); return;
        case HotCornerAction::SystemTray: return;
    }
}

// Whether an app is full screen on `monitor`, whose bounds are `m`, as games
// and videos are. Windows' own answer (SHQueryUserNotificationState) can stay
// "full screen" after an exclusive full screen game is minimized or switched
// away from, which left the corners and the hidden dock blocked over the
// desktop until the game closed. So it's trusted only for presentation mode;
// otherwise it's the window in front, without a title bar (unlike a maximized
// one), covering the whole screen.
bool FullScreenAppOn(HMONITOR monitor, RECT const& m) {
    QUERY_USER_NOTIFICATION_STATE state;
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_PRESENTATION_MODE) {
        return true;
    }
    HWND w = GetForegroundWindow();
    if (!w || !IsAppWindow(w) || MonitorFromWindow(w, MONITOR_DEFAULTTONULL) != monitor) {
        return false;  // none, minimized, the desktop or the shell's, or on another screen
    }
    if ((GetWindowLongPtr(w, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return false;
    RECT r;
    return GetWindowRect(w, &r) && r.left <= m.left && r.top <= m.top && r.right >= m.right &&
           r.bottom >= m.bottom;
}

void OnTaskbarPointerExited();

bool PointInSystemTrayOrOverflow(POINT pt);
bool CloseOpenTrayTooltips(POINT p);

void OnPollTimer() {
    POINT p;
    if (g_unloading || !GetCursorPos(&p)) return;
    ULONGLONG nowTick = GetTickCount64();
    HMONITOR monitor = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    static HMONITOR s_cachedMon = nullptr;
    static RECT s_cachedMonRc{};
    static UINT s_cachedDpiY = 96;
    static ULONGLONG s_cachedMonAt = 0;
    if (monitor != s_cachedMon || (nowTick - s_cachedMonAt) >= 1000) {
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfo(monitor, &mi)) return;
        UINT dpiX = 96, dpiY = 96;
        GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
        s_cachedMon = monitor;
        s_cachedMonRc = mi.rcMonitor;
        s_cachedDpiY = dpiY ? dpiY : 96;
        s_cachedMonAt = nowTick;
    }
    RECT const& m = s_cachedMonRc;
    UINT dpiY = s_cachedDpiY;
    float scale = dpiY / 96.0f;

    constexpr int edge = 2;
    bool top = p.y <= m.top + edge;
    bool bottom = p.y >= m.bottom - 1 - edge;
    bool leftEdge = p.x <= m.left + edge;
    bool rightEdge = p.x >= m.right - 1 - edge;
    bool inCorner[4] = {
        top && leftEdge,     // 0: Top-Left
        top && rightEdge,    // 1: Top-Right
        bottom && leftEdge,  // 2: Bottom-Left
        bottom && rightEdge  // 3: Bottom-Right
    };
    bool held = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000;
    // Only asked on screen edges/corners where the answer is needed, not every poll.
    bool checkFs = bottom || leftEdge || rightEdge || inCorner[0] || inCorner[1];
    bool fullscreen = checkFs && FullScreenAppOn(monitor, m);
    bool blocked = held || fullscreen || g_taskViewOpen || MacSpotlight::IsSnipActive();

    int away = (int)(40 * scale);
    bool awayCorner[4] = {
        p.x > m.left + away || p.y > m.top + away,
        p.x < m.right - away || p.y > m.top + away,
        p.x > m.left + away || p.y < m.bottom - away,
        p.x < m.right - away || p.y < m.bottom - away
    };
    for (int i = 0; i < 4; i++) {
        if (g_settings.hotCorners[i] == HotCornerAction::Off) {
            g_cornerArmed[i] = true;
            g_cornerEnterAt[i] = 0;
            continue;
        }
        if (inCorner[i] && g_cornerArmed[i] && !blocked) {
            if (g_settings.hotCornerDelayMs <= 0) {
                g_cornerArmed[i] = false;
                g_cornerEnterAt[i] = 0;
                TriggerHotCorner(i);
            } else {
                if (g_cornerEnterAt[i] == 0) g_cornerEnterAt[i] = nowTick;
                else if (nowTick - g_cornerEnterAt[i] >= (ULONGLONG)g_settings.hotCornerDelayMs) {
                    g_cornerArmed[i] = false;
                    g_cornerEnterAt[i] = 0;
                    TriggerHotCorner(i);
                }
            }
        } else {
            if (!inCorner[i]) g_cornerEnterAt[i] = 0;
            if (awayCorner[i]) g_cornerArmed[i] = true;
        }
    }

    if (g_settings.tray == Show::HotCorner) {
        int zoneW = std::max(WidestTray(), (int)(200 * scale)) +
                    (int)((TrayPlateLeft() + 16) * scale);
        int zoneH = (int)((TrayRowSpan() + 8) * scale);
        int tbH = (int)std::lround(std::max((double)g_taskbarHeight, kStockTaskbarHeight) * scale);
        int offXPx = (int)std::lround(g_settings.trayOffsetX * scale);
        int offYPx = (int)std::lround(g_settings.trayOffsetY * scale);
        bool isLeft = TrayIsLeftSide();
        int zoneLeft = isLeft ? std::clamp((int)m.left + std::max(0, offXPx), (int)m.left, (int)m.right - zoneW)
                              : std::clamp((int)m.right - zoneW + std::min(0, offXPx), (int)m.left, (int)m.right - zoneW);
        int zoneRight = std::min((int)m.right, zoneLeft + zoneW);
        int zoneTop = m.bottom - zoneH;
        int zoneBot = m.bottom;
        if (g_settings.trayAnchor == TrayAnchor::TopLeft || g_settings.trayAnchor == TrayAnchor::TopRight) {
            zoneTop = std::max((int)m.bottom - tbH - 8, (int)m.bottom - tbH - offYPx);
            zoneBot = std::min((int)m.bottom, zoneTop + zoneH);
        } else if (g_settings.trayAnchor == TrayAnchor::Left || g_settings.trayAnchor == TrayAnchor::Right) {
            int cy = m.bottom - tbH / 2 - offYPx;
            zoneTop = std::max((int)m.bottom - tbH - 8, cy - zoneH / 2);
            zoneBot = std::min((int)m.bottom, zoneTop + zoneH);
        }
        bool overTray = p.x >= zoneLeft && p.x <= zoneRight && p.y >= zoneTop && p.y <= zoneBot;
        bool inWakeZone = false;
        switch (g_settings.trayAnchor) {
            case TrayAnchor::BottomLeft:
                inWakeZone = (p.x <= zoneLeft + (int)(20 * scale) && p.y >= m.bottom - (int)(16 * scale)) || inCorner[2];
                break;
            case TrayAnchor::TopLeft:
                inWakeZone = (p.x <= m.left + (int)(6 * scale) && p.y >= zoneTop && p.y <= zoneBot) || inCorner[0];
                break;
            case TrayAnchor::TopRight:
                inWakeZone = (p.x >= m.right - 1 - (int)(6 * scale) && p.y >= zoneTop && p.y <= zoneBot) || inCorner[1];
                break;
            case TrayAnchor::Left:
                inWakeZone = (p.x <= m.left + (int)(6 * scale) && p.y >= zoneTop && p.y <= zoneBot);
                break;
            case TrayAnchor::Right:
                inWakeZone = (p.x >= m.right - 1 - (int)(6 * scale) && p.y >= zoneTop && p.y <= zoneBot);
                break;
            case TrayAnchor::BottomRight:
            default:
                inWakeZone = (p.x >= zoneRight - (int)(20 * scale) && p.y >= m.bottom - (int)(16 * scale)) || inCorner[3];
                break;
        }
        bool reveal = g_trayRevealed;
        if (inWakeZone && !blocked) {
            reveal = true;
            g_trayAwayTicks = 0;
        } else if (g_trayRevealed) {
            int delayTicks = std::max(1, (g_settings.trayHideDelayMs + 40) / 80);
            bool ovOpen = false;
            if (g_silentOverflowWake.load(std::memory_order_acquire) == 0) {
                auto checkOvOpen = [](HWND w) -> bool {
                    if (!w || !IsWindow(w) || !IsWindowVisible(w)) return false;
                    RECT ovRc{};
                    return GetWindowRect(w, &ovRc) && ovRc.left > -20000 && ovRc.top > -20000 &&
                           (ovRc.right - ovRc.left) > 16 && (ovRc.bottom - ovRc.top) > 16;
                };
                HWND ov = g_trayOverflowHwnd.load();
                if (!ov || !IsWindow(ov)) ov = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
                ovOpen = checkOvOpen(ov) || checkOvOpen(FindWindowW(L"NotifyIconOverflowWindow", nullptr));
            }
            if (overTray || ovOpen || IsFlyout(WindowFromPoint(p), true)) g_trayAwayTicks = 0;
            else if (++g_trayAwayTicks >= delayTicks) reveal = false;
        }
        if (reveal != g_trayRevealed) {
            g_trayRevealed = reveal;
            ApplyTrayFrames();
            if (reveal) GlassTrayRevealed();  // its glass, fresh, before it slides in
            // The window's clip follows the tray, once it's slid out of view.
            if (reveal) ScheduleOverWindows(false);
            else if (HWND w = g_modWindow) SetTimer(w, kTrayClipTimer, (UINT)TraySlideOutMs(), nullptr);
        }
    }

    if (g_settings.autoHide != AutoHide::Off) UpdateAutoHide(p, m, dpiY, held, fullscreen);
    if (g_settings.dockMonitorMode == DockMonitorMode::ActiveMonitor) {
        static HMONITOR s_lastActiveMon = nullptr;
        if (monitor != s_lastActiveMon) {
            s_lastActiveMon = monitor;
            ScheduleOverWindows(false);
            StartFrames();
        }
    }

    // Live Wallpaper Chameleon watch (checks wallpaper file timestamp every ~2.5s)
    if (g_settings.dockChameleon) {
        static ULONGLONG s_lastWallPoll = 0;
        if (nowTick - s_lastWallPoll >= 2500) {
            s_lastWallPoll = nowTick;
            if (PollWallpaperChameleonChanged()) {
                if (HWND mw = g_modWindow.load()) PostMessageW(mw, kApplyConfigMessage, 0, 0);
            }
        }
    }

    // Auto Power Saving Mode watch (switches Glass <-> Solid Dark/Light on low battery or Energy Saver)
    {
        static ULONGLONG s_lastPwrPoll = 0;
        if (nowTick - s_lastPwrPoll >= 2500) {
            s_lastPwrPoll = nowTick;
            if (PollPowerSaverState()) {
                if (HWND mw = g_modWindow.load()) PostMessageW(mw, kApplyConfigMessage, 0, 0);
                void SyncSettingsWindowPowerSaver();
                SyncSettingsWindowPowerSaver();
            }
        }
    }

    // Drive live preview reveal/dismiss transitions when editing Dock or System Tray settings.
    {
        static bool s_wasDockPrev = false, s_wasTrayPrev = false;
        bool curDockPrev = DockPreviewActive();
        bool curTrayPrev = TrayPreviewActive();
        if (curDockPrev != s_wasDockPrev) {
            s_wasDockPrev = curDockPrev;
            ScheduleOverWindows(false);
            StartFrames();
            if (!curDockPrev && !curTrayPrev) UpdatePolling();
        }
        if (curTrayPrev != s_wasTrayPrev) {
            s_wasTrayPrev = curTrayPrev;
            ApplyTrayFrames();
            if (curTrayPrev) {
                GlassTrayRevealed();
                ScheduleOverWindows(false);
            } else {
                if (HWND mw = g_modWindow) SetTimer(mw, kTrayClipTimer, (UINT)TraySlideOutMs(), nullptr);
                if (!curDockPrev) UpdatePolling();
            }
        }
    }

    // Recover from missed PointerExited events (e.g. Win32 popup menus like
    // Nilesoft Shell stealing mouse input directly from the taskbar window).
    if (g_pointerOver && !g_dragging && !g_trashMenuFor.get()) {
        bool stillOver = false;
        if (Plate* plate = GetRowPlate(g_rowParent.get())) {
            if (auto panel = plate->panel.get()) {
                if (auto root = panel.XamlRoot()) {
                    if (auto content = root.Content()) {
                        HWND tb = PlateWindow(*plate);
                        if (!tb) tb = TaskbarOnMonitor(monitor);
                        HWND under = WindowFromPoint(p);
                        HWND underRoot = under ? GetAncestor(under, GA_ROOT) : nullptr;
                        bool overDockOrShadow = (tb && underRoot == tb);
                        if (!overDockOrShadow && tb && underRoot && !DockStackPopup::ContainsScreenPoint(p)) {
                            WCHAR uCls[64]{};
                            if (GetClassNameW(underRoot, uCls, ARRAYSIZE(uCls)) &&
                                !_wcsicmp(uCls, L"MacDockStackPopupWnd")) {
                                overDockOrShadow = true;
                            }
                        }
                        RECT tbRect{};
                        if (overDockOrShadow && GetWindowRect(tb, &tbRect) &&
                            PtInRect(&tbRect, p)) {
                            float k = (float)root.RasterizationScale();
                            auto origin = panel.TransformToVisual(content).TransformPoint({0, 0});
                            float px = (p.x - tbRect.left) / k - origin.X;
                            float py = (p.y - tbRect.top) / k - origin.Y;
                            float minX = std::min(plate->left, plate->baseLeft);
                            float maxX = std::max(plate->left + plate->width,
                                                  plate->baseLeft + plate->baseWidth);
                            stillOver = px >= minX && px <= maxX && py >= 0;
                        }
                    }
                }
            }
        }
        if (!stillOver) OnTaskbarPointerExited();
    }

    if (!g_isShellHost && g_settings.dockEnabled && g_settings.trayHideTooltips) {
        static ULONGLONG s_lastInTrayMs = 0;
        bool inTrayNow = PointInSystemTrayOrOverflow(p);
        if (inTrayNow) s_lastInTrayMs = nowTick;
        if (inTrayNow || (s_lastInTrayMs > 0 && (nowTick - s_lastInTrayMs) < 600)) {
            CloseOpenTrayTooltips(p);
        }
    }

    // Guard against Windows shifting the centered taskbar icon row when tray icons (like Mic privacy) appear/disappear
    if (g_settings.dockEnabled && g_plates && !g_dragging && !g_extraDrag.active && !g_extraDrag.holdingPostDrop) {
        static ULONGLONG s_lastOriginCheckMs = 0;
        if (nowTick - s_lastOriginCheckMs >= 320) {
            s_lastOriginCheckMs = nowTick;
            bool originDrifted = false;
            auto snapEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(160);
            for (auto& pl : *g_plates) {
                auto r = pl.row.get();
                auto pan = pl.panel.get();
                if (!r || !pan || pl.baseWidth <= 0.0f) continue;
                Try([&] {
                    auto org = r.TransformToVisual(pan).TransformPoint({0, 0});
                    if (std::fabs(org.X - pl.originX) > 0.5f) {
                        pl.snapUntil = snapEnd;
                        originDrifted = true;
                    }
                });
            }
            if (originDrifted) MarkPlatesDirty();
        }
    }
}

// =============================================================================
// SCANNING
// =============================================================================
// The hooks report each taskbar (one per monitor), whose tree is then walked.

std::vector<winrt::weak_ref<wux::FrameworkElement>> g_frames;
int g_reapplyCount = 0;

// ---- Keeping icons still ----
// Windows bounces an app's icon as its windows open, close, minimize or are
// restored, moving it by its Translation (as noted in "Vertical Taskbar for
// Windows 11"). With "Keep Icons Still", the icon's Translation animation is
// taken away, and for a moment after each change to a button, every app icon
// is held in place each frame: any animation of its Translation stopped, and
// its Translation put back to none.

constexpr auto kHoldIconsFor = std::chrono::milliseconds(1500);

struct StillIcon {
    winrt::weak_ref<wux::UIElement> icon;
    wux::Vector3Transition original{nullptr};  // its Translation animation, to put back
    bool cleared = false;
};

[[clang::no_destroy]] std::optional<std::list<StillIcon>> g_stillIcons{std::in_place};
winrt::event_token g_holdToken{};
bool g_holdingIcons = false;
std::chrono::steady_clock::time_point g_holdIconsUntil;
// Each way of holding an icon is given up for good once Windows refuses it, so
// a refusal isn't repeated (and logged) every frame.
bool g_iconTranslationUsable = true;
bool g_iconVisualsUsable = true;

void HoldIcon(StillIcon& s, wux::UIElement const& icon) {
    if (!g_iconTranslationUsable) return;
    try {
        if (auto transition = icon.TranslationTransition()) {
            if (!s.cleared) {
                s.original = transition;
                s.cleared = true;
            }
            icon.TranslationTransition(nullptr);
        }
    } catch (...) {
        g_iconTranslationUsable = false;
        Wh_Log(L"Keep Icons Still: the icon's Translation can't be used");
        return;
    }
    if (g_iconVisualsUsable) {
        try {
            wuxh::ElementCompositionPreview::GetElementVisual(icon).StopAnimation(L"Translation");
        } catch (...) {
            g_iconVisualsUsable = false;
        }
    }
    // Set even when it reads as none, as a stopped animation can leave the icon
    // where it was: a different value first makes sure none is applied.
    try {
        icon.Translation({0, 0.01f, 0});
        icon.Translation({0, 0, 0});
    } catch (...) {
        g_iconTranslationUsable = false;
        Wh_Log(L"Keep Icons Still: the icon's Translation can't be set");
    }
}

void StopHoldingIcons() {
    if (!g_holdingIcons) return;
    wuxm::CompositionTarget::Rendering(g_holdToken);
    g_holdingIcons = false;
}

// Each frame for a moment, from now.
void HoldIconsAWhile() {
    if (!g_settings.keepIconsStill || g_unloading || g_stillIcons->empty()) return;
    g_holdIconsUntil = std::chrono::steady_clock::now() + kHoldIconsFor;
    if (g_holdingIcons) return;
    g_holdToken = wuxm::CompositionTarget::Rendering([](wf::IInspectable const&,
                                                        wf::IInspectable const&) {
        if (g_unloading || std::chrono::steady_clock::now() > g_holdIconsUntil) {
            return StopHoldingIcons();
        }
        for (auto& s : *g_stillIcons) {
            if (auto icon = s.icon.get()) Try([&] { HoldIcon(s, icon); }, L"Keep icons still");
        }
    });
    g_holdingIcons = true;
}

// An app's icon (Icon, or DefaultIcon for some apps).
void KeepIconStill(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    if (!g_settings.keepIconsStill || !IsAppButton(button)) return;
    g_stillIcons->remove_if([](StillIcon const& s) { return !s.icon.get(); });
    for (auto& s : *g_stillIcons) {
        if (s.icon.get() == el) return HoldIcon(s, el);
    }
    auto& s = g_stillIcons->emplace_back();
    s.icon = winrt::make_weak<wux::UIElement>(el);
    HoldIcon(s, el);
}

// Their Translation animations back.
void ReleaseStillIcons() {
    StopHoldingIcons();
    for (auto& s : *g_stillIcons) {
        auto icon = s.icon.get();
        if (icon && s.cleared) Try([&] { icon.TranslationTransition(s.original); });
    }
    g_stillIcons->clear();
}

// Everything the mod changes in one button. Safe to call again.
void ProcessButton(wux::FrameworkElement const& button) {
    UpdateStartHidden(button);
    Button& b = TrackButton(button);
    ApplySpacing(button);
    ApplyButtonWidth(b, button);
    ApplyHitClip(button);
    ApplyIconColumn(b);
    HideStockToolTip(button);
    ForEachDescendant(button, 6, [&](wux::FrameworkElement const& el) {
        auto name = el.Name();
        if (name == L"Icon") {
            TrackIconImage(el);
            UpdateAppIcon(el, button);
            UpdateStartLogo(el, button);
            KeepIconStill(el, button);
        } else if (name == L"DefaultIcon") {
            TrackIconImage(el);  // shown in place of Icon for some apps
            KeepIconStill(el, button);
        } else if (name == L"OverlayIcon") {
            TrackOverlayBadge(el, button);
        } else if (name == L"BadgeControl" || winrt::get_class_name(el) == L"Taskbar.Badge") {
            TrackBadgeControl(el, button);
        } else if (name == L"RunningIndicator") {
            TrackIndicator(el, button);
        } else if (name == L"ProgressIndicator") {
            TrackProgress(el, button);
        } else if ((name == L"BackgroundElement" || name == L"MultiWindowElement") &&
                   el.try_as<wuxc::Border>()) {
            HideHighlight(el);
        }
        return true;
    });
    // Place newly created unpinned buttons at the dock's vertical baseline
    // immediately so they don't flash above the dock before MeasurePlate runs.
    if (button.ActualHeight() > 0 &&
        GetRowPlate(wuxm::VisualTreeHelper::GetParent(button))) {
        ReapplyButton(button);
    }
}

void HookTaskView();
std::atomic<DWORD> g_taskbarThreadId = 0;

namespace MacHud {
enum class HudPreviewKind { None = 0, Volume, Brightness, Mic, Desktop, CapsLock };
void AdjustVolume(float delta);
void AccumulateDockWheel(int delta, bool horizontal);
bool PointInDockRects(POINT pt);
void Start();
void Stop();
void OnSettingsChanged(HudPreviewKind previewKind);
bool ShouldSuppressNativeOsd(HWND w, RECT const* proposedRect = nullptr);
void PublishDockRects(std::vector<RECT> rects, bool wheelAllowed);
}  // namespace MacHud

void PublishDockHitRects() {
    if (g_isShellHost || g_unloading) return;
    if (!g_settings.dockEnabled) {
        std::vector<RECT> rects;
        if (g_settings.hudDockScrollVolume) {
            ForEachTaskbarWindow([&](HWND tb, bool) {
                RECT rc{};
                if (IsWindowVisible(tb) && GetWindowRect(tb, &rc) &&
                    rc.right > rc.left && rc.bottom > rc.top) {
                    rects.push_back(rc);
                }
            });
        }
        MacHud::PublishDockRects(std::move(rects), !rects.empty());
        return;
    }
    bool allowed = !DockHidden() && !g_dragging && g_dockShown > 0.25f;
    std::vector<RECT> rects;
    ForEachTaskbarWindow([&](HWND tb, bool) {
        HMONITOR mon = MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        UINT dpiX = 96, dpiY = 96;
        if (!GetMonitorInfoW(mon, &mi)) return;
        GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
        if (mi.dwFlags & MONITORINFOF_PRIMARY) {
            float scale = dpiY / 96.0f;
            int iconCenterY = (int)std::lround(
                mi.rcMonitor.bottom - (g_size.bottomGap + g_size.padY + g_size.icon * 0.5f) * scale);
            Wh_SetIntValue(L"mg_dockCenterY", iconCenterY);
        }
        if (!allowed || !g_plates) return;
        LONG l = 0, r = 0;
        if (!DockSpanOn(mi.rcMonitor, l, r)) return;
        int stripH = StripHeight(dpiY);
        LONG padX = (LONG)std::lround(20.0f * dpiY / 96.0f);
        LONG topY = mi.rcMonitor.bottom - stripH - (LONG)std::lround(20.0f * dpiY / 96.0f);
        rects.push_back({l - padX, topY, r + padX, mi.rcMonitor.bottom});
    });
    MacHud::PublishDockRects(std::move(rects), allowed);
}

struct DockWheelXamlHook {
    winrt::weak_ref<wux::UIElement> target;
    wf::IInspectable handler{nullptr};
};
[[clang::no_destroy]] std::optional<std::list<DockWheelXamlHook>> g_dockWheelXamlHooks{
    std::in_place};
HHOOK g_taskbarWheelMsgHook = nullptr;
HHOOK g_trayCopyDataHook = nullptr;

// Passively sniffs Shell_NotifyIcon WM_COPYDATA packets sent to Shell_TrayWnd so Background Apps
// right-clicks & left-clicks can forward directly to the real tray app window (AltSnap, Windhawk, etc.)!
LRESULT CALLBACK TaskbarTrayCopyDataProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && lParam && !g_unloading) {
        auto const* cwp = reinterpret_cast<CWPSTRUCT const*>(lParam);
        if (cwp->message == WM_COPYDATA && cwp->lParam) {
            auto const* cds = reinterpret_cast<COPYDATASTRUCT const*>(cwp->lParam);
            if (cds->dwData == 1 && cds->lpData && cds->cbData >= 32) {
                BYTE const* p = reinterpret_cast<BYTE const*>(cds->lpData);
                DWORD sig = 0, msg = 0, cbSize = 0;
                memcpy(&sig, p + 0, 4);
                memcpy(&msg, p + 4, 4);
                memcpy(&cbSize, p + 8, 4);
                if (sig == 0x34753423u && cbSize >= 24 && 8u + cbSize <= cds->cbData) {
                    int32_t hwnd32 = 0;
                    UINT uid = 0, flags = 0, cbMsg = 0;
                    memcpy(&hwnd32, p + 12, 4);
                    memcpy(&uid, p + 16, 4);
                    memcpy(&flags, p + 20, 4);
                    memcpy(&cbMsg, p + 24, 4);
                    HWND target = (HWND)(intptr_t)hwnd32;
                    if (target) {
                        if (msg == NIM_DELETE) {
                            std::lock_guard lk(g_sniffedTrayMutex);
                            g_sniffedTrayIcons.erase(
                                std::remove_if(g_sniffedTrayIcons.begin(), g_sniffedTrayIcons.end(),
                                               [&](SniffedTrayIcon const& e) {
                                                   return e.hwnd == target && e.uid == uid;
                                               }),
                                g_sniffedTrayIcons.end());
                        } else if (msg == NIM_ADD || msg == NIM_MODIFY || msg == NIM_SETVERSION) {
                            std::wstring tip;
                            UINT ver = 0;
                            bool hasVer = (msg == NIM_SETVERSION);
                            // Unicode NOTIFYICONDATA32: cbSize >= 152 (v1=152, v2=936, v3=952, v4=956)
                            if (cbSize >= 152 && cbSize != 488 && cbSize != 504 && cbSize != 508) {
                                if ((flags & NIF_TIP) && cds->cbData > 32u) {
                                    size_t maxChars = (cbSize >= 280) ? 128u : 64u;
                                    size_t availChars = (cds->cbData - 32u) / sizeof(WCHAR);
                                    maxChars = std::min(maxChars, availChars);
                                    if (maxChars > 0) {
                                        WCHAR const* wp = reinterpret_cast<WCHAR const*>(p + 32);
                                        size_t len = wcsnlen(wp, maxChars);
                                        if (len > 0) tip.assign(wp, len);
                                    }
                                }
                                if (hasVer && cbSize >= 808 && 8u + 808u <= cds->cbData) {
                                    memcpy(&ver, p + 8u + 800u, 4);
                                }
                            } else if (cbSize >= 88) {
                                // ANSI NOTIFYICONDATA32 (v1=88, v2=488, v3=504, v4=508)
                                if ((flags & NIF_TIP) && cds->cbData > 32u) {
                                    size_t maxChars = (cbSize >= 160) ? 128u : 64u;
                                    size_t availChars = (size_t)(cds->cbData - 32u);
                                    maxChars = std::min(maxChars, availChars);
                                    if (maxChars > 0) {
                                        char const* ap = reinterpret_cast<char const*>(p + 32);
                                        size_t len = strnlen(ap, maxChars);
                                        if (len > 0) {
                                            int wn = MultiByteToWideChar(CP_ACP, 0, ap, (int)len, nullptr, 0);
                                            if (wn > 0) {
                                                tip.resize((size_t)wn);
                                                MultiByteToWideChar(CP_ACP, 0, ap, (int)len, tip.data(), wn);
                                            }
                                        }
                                    }
                                }
                                if (hasVer && cbSize >= 424 && 8u + 424u <= cds->cbData) {
                                    memcpy(&ver, p + 8u + 416u, 4);
                                }
                            }

                            DWORD pid = 0;
                            GetWindowThreadProcessId(target, &pid);
                            std::lock_guard lk(g_sniffedTrayMutex);
                            if (g_sniffedTrayIcons.size() > 96) {
                                g_sniffedTrayIcons.erase(
                                    std::remove_if(g_sniffedTrayIcons.begin(), g_sniffedTrayIcons.end(),
                                                   [](SniffedTrayIcon const& e) { return !IsWindow(e.hwnd); }),
                                    g_sniffedTrayIcons.end());
                            }
                            SniffedTrayIcon* entry = nullptr;
                            for (auto& e : g_sniffedTrayIcons) {
                                if (e.hwnd == target && e.uid == uid) { entry = &e; break; }
                            }
                            if (!entry) {
                                g_sniffedTrayIcons.push_back({});
                                entry = &g_sniffedTrayIcons.back();
                                entry->hwnd = target;
                                entry->uid = uid;
                            }
                            if ((flags & NIF_MESSAGE) && cbMsg != 0) entry->callbackMsg = cbMsg;
                            if (hasVer) entry->uVersion = ver;
                            if (!tip.empty()) entry->tip = std::move(tip);
                            if (pid != 0 && entry->pid != pid) {
                                entry->pid = pid;
                                if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
                                    WCHAR pbuf[MAX_PATH * 2]{};
                                    DWORD plen = ARRAYSIZE(pbuf);
                                    if (QueryFullProcessImageNameW(hp, 0, pbuf, &plen) && pbuf[0]) {
                                        entry->exePath.assign(pbuf, plen);
                                        size_t sl = entry->exePath.find_last_of(L"\\/");
                                        entry->exeLeafLow = LowerCaseStr(
                                            (sl != std::wstring::npos) ? entry->exePath.substr(sl + 1) : entry->exePath);
                                    }
                                    CloseHandle(hp);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return CallNextHookEx(g_trayCopyDataHook, nCode, wParam, lParam);
}

// Intercepts Precision Touchpad 2-finger vertical & horizontal scroll messages
// (WM_MOUSEWHEEL / WM_MOUSEHWHEEL) posted directly to Shell_TrayWnd or its XAML
// InputSite child windows (Precision Touchpads bypass WH_MOUSE_LL!).
LRESULT CALLBACK TaskbarGetMessageWheelProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && wParam == PM_REMOVE && lParam && !g_unloading) {
        auto* msg = (MSG*)lParam;
        constexpr UINT kWmPointerWheel = 0x024E;
        constexpr UINT kWmPointerHWheel = 0x024F;
        if (msg->message == WM_MOUSEWHEEL || msg->message == WM_MOUSEHWHEEL ||
            msg->message == kWmPointerWheel || msg->message == kWmPointerHWheel) {
            POINT pt{(short)LOWORD(msg->lParam), (short)HIWORD(msg->lParam)};
            if (pt.x == 0 && pt.y == 0) GetCursorPos(&pt);
            short delta = (short)HIWORD(msg->wParam);
            bool horiz = (msg->message == WM_MOUSEHWHEEL || msg->message == kWmPointerHWheel);
            if (!horiz && delta != 0) {
                if (DockStackPopup::ContainsScreenPoint(pt)) {
                    DockStackPopup::PostScrollDelta((int)std::lround(-(double)delta * 74.0 / 120.0));
                    msg->message = WM_NULL;
                    return CallNextHookEx(g_taskbarWheelMsgHook, nCode, wParam, lParam);
                }
                if (MacSpotlight::ContainsScreenPoint(pt)) {
                    MacSpotlight::PostScrollDelta((int)std::lround(-(double)delta * 76.0 / 120.0));
                    msg->message = WM_NULL;
                    return CallNextHookEx(g_taskbarWheelMsgHook, nCode, wParam, lParam);
                }
            } else if (horiz && delta != 0 && MacSpotlight::ContainsScreenPoint(pt)) {
                MacSpotlight::PostHScrollDelta((int)std::lround((double)delta * 76.0 / 120.0));
                msg->message = WM_NULL;
                return CallNextHookEx(g_taskbarWheelMsgHook, nCode, wParam, lParam);
            }
            if (g_settings.hudDockScrollVolume) {
                bool overDock = !MacSpotlight::ContainsScreenPoint(pt) &&
                                !DockStackPopup::ContainsScreenPoint(pt) &&
                                (MacHud::PointInDockRects(pt) ||
                                 (g_pointerOver && !g_dragging && !DockHidden()));
                if (overDock && delta != 0) {
                    MacHud::AccumulateDockWheel(delta, horiz);
                    msg->message = WM_NULL;
                }
            }
        }
    }
    return CallNextHookEx(g_taskbarWheelMsgHook, nCode, wParam, lParam);
}

void UnhookDockWheel() {
    if (g_trayCopyDataHook) {
        UnhookWindowsHookEx(g_trayCopyDataHook);
        g_trayCopyDataHook = nullptr;
    }
    if (g_taskbarWheelMsgHook) {
        UnhookWindowsHookEx(g_taskbarWheelMsgHook);
        g_taskbarWheelMsgHook = nullptr;
    }
    if (g_dockWheelXamlHooks) {
        for (auto& h : *g_dockWheelXamlHooks) {
            if (auto el = h.target.get(); el && h.handler) {
                Try([&] {
                    el.RemoveHandler(wux::UIElement::PointerWheelChangedEvent(), h.handler);
                });
            }
        }
        g_dockWheelXamlHooks->clear();
    }
    MacHud::PublishDockRects({}, false);
}

void HookDockWheel(wux::FrameworkElement const& frame) {
    PublishDockHitRects();
    if (!g_taskbarWheelMsgHook && !g_unloading) {
        g_taskbarWheelMsgHook = SetWindowsHookExW(WH_GETMESSAGE, TaskbarGetMessageWheelProc,
                                                  nullptr, GetCurrentThreadId());
    }
    if (!g_trayCopyDataHook && !g_unloading) {
        g_trayCopyDataHook = SetWindowsHookExW(WH_CALLWNDPROC, TaskbarTrayCopyDataProc,
                                               nullptr, GetCurrentThreadId());
    }
    if (!frame || !g_dockWheelXamlHooks) return;
    for (auto& h : *g_dockWheelXamlHooks) {
        if (h.target.get() == frame) return;
    }
    auto onWheel = wuxi::PointerEventHandler(
        [](wf::IInspectable const&, wuxi::PointerRoutedEventArgs const& e) {
            if (g_unloading || !g_settings.hudDockScrollVolume) return;
            if (g_dragging || DockHidden()) return;
            POINT pt{};
            GetCursorPos(&pt);
            if (!g_pointerOver && !MacHud::PointInDockRects(pt)) return;
            Try([&] {
                auto props = e.GetCurrentPoint(nullptr).Properties();
                int delta = props.MouseWheelDelta();
                if (delta == 0) return;
                bool horiz = props.IsHorizontalMouseWheel();
                MacHud::AccumulateDockWheel(delta, horiz);
                e.Handled(true);
            });
        });
    wf::IInspectable boxed = winrt::box_value(onWheel);
    frame.AddHandler(wux::UIElement::PointerWheelChangedEvent(), boxed, true);
    g_dockWheelXamlHooks->push_back({winrt::make_weak(frame.as<wux::UIElement>()), boxed});
}

void NoteTaskbarFrame(wux::FrameworkElement const& frame) {
    if (!g_taskbarThreadId.load()) g_taskbarThreadId.store(GetCurrentThreadId());
    if (!frame) return;
    for (auto& f : g_frames) {
        if (f.get() == frame) return;
    }
    g_frames.push_back(winrt::make_weak(frame));
    Try([&] { HookDockWheel(frame); }, L"Dock wheel");
    MarkPlatesDirty();
    ScheduleOverWindows(true);
    UpdatePolling();
    HookTaskView();
    UpdateGlass();

    // While Windows starts, Explorer can leave the taskbar behind windows.
    // Applying auto-hide and the app bars again over the next seconds fixes it.
    static bool reapplying = false;
    if (!reapplying) {
        if (HWND w = EnsureModWindow()) reapplying = SetTimer(w, kReapplyTimer, 4000, nullptr);
    }
}

// ---- Tray: background ----
// Behind the tray's icons and clock, on a layer at the back of its row: a
// background like the dock's, through which what's behind the tray shows no
// brighter than Brightness Limit (or, under dark text, no darker than its
// opposite) while Cap Per-Pixel Brightness is on, so the text stays readable;
// and, with Text and Icon Shadow on, a shadow under each item. The row is a
// grid on older builds and a stack on newer ones (since 26200.9457), where the
// layer is an item of its own at the end, with no size: so it's a canvas, and
// what's on it is placed from where the tray's items are.

constexpr float kTrayPlateRadius = 0.3f;    // of its height, as the dock's
constexpr float kDefaultDockHeight = kDefaultIconSize + 2 * 12;  // at Size 60, for the glow

// One of the tray's items (the ^ button and its icons, the system icons, the
// clock), on the layer.
struct TrayItem {
    wux::FrameworkElement element{nullptr};
    wf::Rect rect;
};

// A shadow under one item: a sprite whose drop shadow is masked by a live copy
// of the item as drawn (a visual surface), so it follows the item's own shapes
// and changes with it, like the clock's time.
struct TrayItemShadow {
    winrt::weak_ref<wux::FrameworkElement> item;
    wuc::SpriteVisual sprite{nullptr};
    wuc::CompositionVisualSurface surface{nullptr};
    wf::Rect rect{0, 0, -1, -1};  // in the shadow host, as last placed
};

struct TrayDecor {
    winrt::weak_ref<wuxc::Panel> grid;             // SystemTrayFrameGrid, a grid or a stack
    winrt::weak_ref<wux::FrameworkElement> frame;  // its parent, in Windows' theme
    Surface surface;                               // on the layer
    wf::Rect surfaceRect{0, 0, -1, -1};            // on the layer, as last placed
    wuxc::Canvas layer{nullptr};
    wux::FrameworkElement::LayoutUpdated_revoker layoutUpdated;

    // Shadows, on the layer over the background, around the items.
    wuxc::Canvas shadowHost{nullptr};              // none with Text and Icon Shadow off
    wuc::ContainerVisual shadows{nullptr};
    std::vector<TrayItemShadow> itemShadows;
    wf::Rect shadowBounds{0, 0, -1, -1};           // the host on the layer, as last placed

    GlassPlate glass;  // while it matches the dock (see LIQUID GLASS: DOCKS AND TRAYS)
};

[[clang::no_destroy]] std::optional<std::list<TrayDecor>> g_trayDecor{std::in_place};

// Whether the tray's text is light, by Windows' theme.
bool TrayTextLight(TrayDecor const& t) { return !SystemIsLight(t.frame.get()); }

// Brightness Limit, with Cap Per-Pixel Brightness on, for the tray's text.
ToneLimit TrayTone(TrayDecor const& t) {
    return ToneFor(EffectiveTrayBrightnessLimit(), TrayTextLight(t));
}

// ---- Tray: shadow ----

// Dark under light text and light under dark, unless a color's set.
Color TrayShadowColor(TrayDecor const& t) {
    auto& s = g_settings;
    if (!s.trayShadowAuto) {
        auto [r, g, b] = s.trayShadowColor;
        return Color{255, r, g, b};
    }
    return TrayTextLight(t) ? Color{255, 0, 0, 0} : Color{255, 0xFF, 0xFF, 0xFF};
}

void StyleTrayShadow(TrayDecor const& t, wuc::DropShadow const& shadow) {
    auto& s = g_settings;
    shadow.Color(TrayShadowColor(t));
    shadow.Opacity(s.trayShadowOpacity);
    shadow.BlurRadius(s.trayShadowBlur);
    shadow.Offset({s.trayShadowX, s.trayShadowY, 0});
}

// In a new color, as Windows' theme changes.
void RestyleTrayShadows(TrayDecor& t) {
    for (auto& item : t.itemShadows) {
        auto shadow = item.sprite ? item.sprite.Shadow().try_as<wuc::DropShadow>() : nullptr;
        if (shadow) StyleTrayShadow(t, shadow);
    }
}

void RemoveTrayShadow(TrayDecor& t, TrayItemShadow& item) {
    Try([&] {
        if (t.shadows && item.sprite) t.shadows.Children().Remove(item.sprite);
        if (item.surface) item.surface.SourceVisual(nullptr);
    });
    item.sprite = nullptr;
    item.surface = nullptr;
}

void RemoveTrayShadows(TrayDecor& t) {
    for (auto& item : t.itemShadows) RemoveTrayShadow(t, item);
    t.itemShadows.clear();
    if (t.shadowHost) {
        Try([&] { wuxh::ElementCompositionPreview::SetElementChildVisual(t.shadowHost, nullptr); });
    }
    t.shadows = nullptr;
    t.shadowBounds = {0, 0, -1, -1};
}

// A shadow under each of `items`, in a host over `bounds`, all on the layer.
// Items that are gone lose theirs.
void PlaceTrayShadows(TrayDecor& t, std::vector<TrayItem> const& items, wf::Rect bounds) {
    if (!t.shadowHost) return;
    if (!t.shadows) {
        auto compositor =
            wuxh::ElementCompositionPreview::GetElementVisual(t.shadowHost).Compositor();
        t.shadows = compositor.CreateContainerVisual();
        wuxh::ElementCompositionPreview::SetElementChildVisual(t.shadowHost, t.shadows);
    }
    std::erase_if(t.itemShadows, [&](TrayItemShadow& shadow) {
        auto el = shadow.item.get();
        bool kept = el && std::any_of(items.begin(), items.end(),
                                      [&](TrayItem const& item) { return item.element == el; });
        if (!kept) RemoveTrayShadow(t, shadow);
        return !kept;
    });
    if (items.empty() || bounds.Width <= 0 || bounds.Height <= 0) return;

    auto moved = [](float a, float b) { return std::fabs(a - b) > 0.25f; };
    auto& was = t.shadowBounds;
    if (moved(bounds.X, was.X) || moved(bounds.Y, was.Y)) {
        wuxc::Canvas::SetLeft(t.shadowHost, bounds.X);
        wuxc::Canvas::SetTop(t.shadowHost, bounds.Y);
    }
    if (moved(bounds.Width, was.Width) || moved(bounds.Height, was.Height)) {
        t.shadowHost.Width(bounds.Width);
        t.shadowHost.Height(bounds.Height);
    }
    was = bounds;

    auto compositor = t.shadows.Compositor();
    for (auto& item : items) {
        auto found = std::find_if(t.itemShadows.begin(), t.itemShadows.end(),
                                  [&](TrayItemShadow const& shadow) {
                                      return shadow.item.get() == item.element;
                                  });
        TrayItemShadow* shadow = found != t.itemShadows.end() ? &*found : nullptr;
        if (!shadow) {
            auto& added = t.itemShadows.emplace_back();
            added.item = winrt::make_weak(item.element);
            added.surface = compositor.CreateVisualSurface();
            added.surface.SourceVisual(
                wuxh::ElementCompositionPreview::GetElementVisual(item.element));
            auto mask = compositor.CreateSurfaceBrush(added.surface);
            mask.Stretch(wuc::CompositionStretch::None);  // 1:1, from the top left
            mask.HorizontalAlignmentRatio(0);
            mask.VerticalAlignmentRatio(0);
            auto drop = compositor.CreateDropShadow();
            drop.Mask(mask);
            StyleTrayShadow(t, drop);
            added.sprite = compositor.CreateSpriteVisual();
            added.sprite.Shadow(drop);
            t.shadows.Children().InsertAtTop(added.sprite);
            shadow = &added;
        }
        wf::Rect at{item.rect.X - bounds.X, item.rect.Y - bounds.Y, item.rect.Width,
                    item.rect.Height};
        auto& last = shadow->rect;
        if (moved(at.X, last.X) || moved(at.Y, last.Y)) shadow->sprite.Offset({at.X, at.Y, 0});
        if (moved(at.Width, last.Width) || moved(at.Height, last.Height)) {
            shadow->sprite.Size({at.Width, at.Height});
            shadow->surface.SourceSize({at.Width, at.Height});
        }
        last = at;
    }
}

float TrayCornerRadius(float h) {
    return h * 0.36f * (std::clamp(g_settings.trayRoundness, 0, 100) / 100.0f);
}

void ShapeTraySurface(TrayDecor& t) {
    float w = t.surfaceRect.Width, h = t.surfaceRect.Height;
    if (!t.surface.root || w <= 0 || h <= 0) return;
    // Matching the dock, its glow is as deep as the dock's; otherwise it's in
    // proportion to its own height.
    float glow = g_settings.trayMatchDock ? g_settings.glowSize * g_size.icon / kDefaultIconSize
                                          : g_settings.glowSize * h / kDefaultDockHeight;
    ShapeSurface(t.surface, TrayLook(), w, h, TrayCornerRadius(h), glow);
}

HWND TrayWindow(wux::XamlRoot const& root);

std::mutex g_trayScreenRectsMutex;
[[clang::no_destroy]] std::vector<RECT> g_trayScreenRects;

void PublishTrayScreenRects() {
    std::vector<RECT> rects;
    if (g_trayDecor && g_settings.dockEnabled && g_settings.tray != Show::Hidden) {
        for (auto const& t : *g_trayDecor) {
            auto grid = t.grid.get();
            auto& r = t.surfaceRect;
            if (!grid || !t.layer || !t.surface.root ||
                t.surface.root.Visibility() != Visibility::Visible ||
                r.Width <= 0 || r.Height <= 0) {
                continue;
            }
            Try([&] {
                auto root = grid.XamlRoot();
                auto content = root ? root.Content() : nullptr;
                HWND window = content ? TrayWindow(root) : nullptr;
                RECT screen{};
                if (!window || !IsWindowVisible(window) || !GetWindowRect(window, &screen)) return;
                float k = (float)root.RasterizationScale();
                auto at = t.layer.TransformToVisual(content).TransformPoint({r.X, r.Y});
                int pad = (int)std::lround(14.0f * k);
                RECT rc{
                    screen.left + (LONG)std::floor(at.X * k) - pad,
                    screen.top + (LONG)std::floor(at.Y * k) - pad,
                    screen.left + (LONG)std::ceil((at.X + r.Width) * k) + pad,
                    screen.top + (LONG)std::ceil((at.Y + r.Height) * k) + pad,
                };
                rects.push_back(rc);
            });
        }
    }
    std::lock_guard lock(g_trayScreenRectsMutex);
    g_trayScreenRects.swap(rects);
}

bool PointInSystemTrayOrOverflow(POINT pt) {
    HWND ovHwnd = g_trayOverflowHwnd.load();
    if (!ovHwnd || !IsWindow(ovHwnd)) {
        ovHwnd = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
        if (ovHwnd) g_trayOverflowHwnd.store(ovHwnd);
    }
    if (ovHwnd && IsWindowVisible(ovHwnd)) {
        RECT ovRc{};
        if (GetWindowRect(ovHwnd, &ovRc) && PtInRect(&ovRc, pt)) return true;
    }
    if (HWND legacyOv = FindWindowW(L"NotifyIconOverflowWindow", nullptr);
        legacyOv && IsWindowVisible(legacyOv)) {
        RECT ovRc{};
        if (GetWindowRect(legacyOv, &ovRc) && PtInRect(&ovRc, pt)) return true;
    }
    std::lock_guard lock(g_trayScreenRectsMutex);
    for (auto const& rc : g_trayScreenRects) {
        if (PtInRect(&rc, pt)) return true;
    }
    return false;
}

extern winrt::weak_ref<wux::FrameworkElement> g_trayOverflowRoot;
bool IsElementInsideSystemTrayOrOverflow(wux::DependencyObject const& obj);

[[clang::no_destroy]] std::vector<winrt::weak_ref<wuxc::ToolTip>> g_suppressedTrayTips;

void RestoreSuppressedTrayTooltips() {
    for (auto const& w : g_suppressedTrayTips) {
        if (auto tip = w.get()) {
            Try([&] {
                if (tip.Visibility() != Visibility::Visible) tip.Visibility(Visibility::Visible);
                if (tip.Opacity() != 1.0) tip.Opacity(1.0);
            });
        }
    }
    g_suppressedTrayTips.clear();
}

void RememberSuppressedTrayTip(wuxc::ToolTip const& tip) {
    g_suppressedTrayTips.erase(
        std::remove_if(g_suppressedTrayTips.begin(), g_suppressedTrayTips.end(),
                       [](auto const& w) { return !w.get(); }),
        g_suppressedTrayTips.end());
    for (auto const& w : g_suppressedTrayTips) {
        if (w.get() == tip) return;
    }
    g_suppressedTrayTips.push_back(winrt::make_weak(tip));
}

bool CloseOpenTrayTooltips(POINT p) {
    if (!g_settings.trayHideTooltips) return false;
    bool inTray = PointInSystemTrayOrOverflow(p);
    bool closedAny = false;
    auto closeTipsOnRoot = [&](wux::XamlRoot const& xr, bool isOverflowRoot) {
        if (!xr) return;
        Try([&] {
            for (auto const& pop : wuxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(xr)) {
                auto ch = pop.Child();
                if (!ch) continue;
                wuxc::ToolTip tip = ch.try_as<wuxc::ToolTip>();
                if (!tip) {
                    if (auto fe = ch.try_as<wux::FrameworkElement>()) {
                        auto cls = winrt::get_class_name(fe);
                        if (cls == L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter" ||
                            cls == L"Windows.UI.Xaml.Controls.FlyoutPresenter") {
                            continue;
                        }
                        ForEachDescendant(fe, 2, [&](wux::FrameworkElement const& sub) {
                            if (tip) return false;
                            if (auto t = sub.try_as<wuxc::ToolTip>()) {
                                tip = t;
                                return false;
                            }
                            return true;
                        });
                    }
                }
                if (!tip) continue;
                bool match = isOverflowRoot || inTray;
                if (!match) {
                    if (auto ptgt = tip.PlacementTarget();
                        ptgt && IsElementInsideSystemTrayOrOverflow(ptgt)) {
                        match = true;
                    }
                }
                if (!match) continue;
                RememberSuppressedTrayTip(tip);
                Try([&] {
                    if (tip.Opacity() != 0.0) tip.Opacity(0.0);
                    if (tip.Visibility() != Visibility::Collapsed) tip.Visibility(Visibility::Collapsed);
                });
                Try([&] {
                    if (tip.IsOpen()) tip.IsOpen(false);
                });
                Try([&] {
                    if (pop.IsOpen()) pop.IsOpen(false);
                });
                closedAny = true;
            }
        });
    };
    for (auto const& f : g_frames) {
        if (auto fr = f.get()) closeTipsOnRoot(fr.XamlRoot(), false);
    }
    if (g_trayDecor) {
        for (auto const& t : *g_trayDecor) {
            if (auto fr = t.frame.get()) closeTipsOnRoot(fr.XamlRoot(), false);
        }
    }
    if (auto ov = g_trayOverflowRoot.get()) {
        closeTipsOnRoot(ov.XamlRoot(), true);
    }
    return closedAny;
}

void ApplyTrayNoToolTip(wux::FrameworkElement const& el) {
    auto tipDp = wuxc::ToolTipService::ToolTipProperty();
    auto val = wuxc::ToolTipService::GetToolTip(el);
    if (!val) return;
    if (auto tip = val.try_as<wuxc::ToolTip>()) {
        HideToolTipOnElement(el, true, false);
        return;
    }
    auto local = el.ReadLocalValue(tipDp);
    if (local && local.try_as<wux::Data::BindingExpression>()) return;
    if (Override* o = FindOverride(el, tipDp)) o->original = local;
    wuxc::ToolTipService::SetToolTip(el, nullptr);
}

void ApplyTrayTooltipsOnRoot(wux::FrameworkElement const& root, bool hide) {
    if (!root) return;
    auto tipDp = wuxc::ToolTipService::ToolTipProperty();
    auto handleOne = [&](wux::FrameworkElement const& el) {
        auto val = wuxc::ToolTipService::GetToolTip(el);
        if (auto tip = val ? val.try_as<wuxc::ToolTip>() : nullptr) {
            HideToolTipOnElement(el, hide, false);
            return;
        }
        if (!hide) {
            if (FindOverride(el, tipDp)) Release(el, tipDp);
            return;
        }
        if (!val) return;
        auto local = el.ReadLocalValue(tipDp);
        if (local && local.try_as<wux::Data::BindingExpression>()) return;
        Track(el, tipDp, ApplyTrayNoToolTip);
        ApplyTrayNoToolTip(el);
    };
    handleOne(root);
    ForEachDescendant(root, 12, [&](wux::FrameworkElement const& ch) {
        handleOne(ch);
        return true;
    });
}

void UpdateTrayTooltips() {
    if (g_unloading || g_isShellHost) return;
    bool hide = g_settings.dockEnabled && g_settings.trayHideTooltips;
    if (!hide) RestoreSuppressedTrayTooltips();
    if (g_trayDecor) {
        for (auto const& t : *g_trayDecor) {
            if (auto fr = t.frame.get()) {
                Try([&] { ApplyTrayTooltipsOnRoot(fr, hide); }, L"Tray tooltips");
            }
        }
    }
}

// Around the tray's items, inset from its row's top and bottom. Placed again
// as they move or resize, and reshaped when its size changes. Their shadows
// follow them.
void PlaceTraySurface(TrayDecor& t, wuxc::Panel const& grid) {
    auto& root = t.surface.root;
    if (!root) return;
    constexpr float kMax = std::numeric_limits<float>::max();
    float left = kMax, right = -kMax, top = kMax, bottom = -kMax;
    std::vector<TrayItem> items;
    for (auto const& child : grid.Children()) {
        auto el = child.try_as<wux::FrameworkElement>();
        if (!el || el == t.layer || el.Visibility() != Visibility::Visible ||
            el.ActualWidth() <= 0 || el.ActualHeight() <= 0) {
            continue;
        }
        auto at = el.TransformToVisual(t.layer).TransformPoint({0, 0});
        float w = (float)el.ActualWidth(), h = (float)el.ActualHeight();
        items.push_back({el, {at.X, at.Y, w, h}});
        left = std::min(left, at.X);
        right = std::max(right, at.X + w);
        top = std::min(top, at.Y);
        bottom = std::max(bottom, at.Y + h);
    }
    Try([&] { PlaceTrayShadows(t, items, {left, top, right - left, bottom - top}); },
        L"Tray shadow");
    auto row = grid.TransformToVisual(t.layer).TransformPoint({0, 0});
    float insetX = kTrayPlateInsetX - (float)g_settings.trayPaddingX;
    float insetY = kTrayPlateInsetY - (float)g_settings.trayPaddingY;
    wf::Rect rect{left + insetX - kTrayLeftExtra, row.Y + insetY,
                  right - left - 2 * insetX + kTrayLeftExtra,
                  (float)grid.ActualHeight() - 2 * insetY};
    if (left > right || rect.Width <= 0 || rect.Height <= 0) {
        if (root.Visibility() != Visibility::Collapsed) root.Visibility(Visibility::Collapsed);
        return;
    }
    if (root.Visibility() != Visibility::Visible) root.Visibility(Visibility::Visible);
    auto& was = t.surfaceRect;
    auto moved = [](float a, float b) { return std::fabs(a - b) > 0.25f; };
    if (moved(rect.X, was.X) || moved(rect.Y, was.Y)) {
        wuxc::Canvas::SetLeft(root, rect.X);
        wuxc::Canvas::SetTop(root, rect.Y);
    }
    bool resized = moved(rect.Width, was.Width) || moved(rect.Height, was.Height);
    if (resized) {
        root.Width(rect.Width);
        root.Height(rect.Height);
    }
    was = rect;
    if (resized) ShapeTraySurface(t);
    PublishTrayScreenRects();
}

void ApplyTrayLook(TrayDecor& t) {
    if (!t.surface.root) return;
    t.glass.dirty = true;  // its brightness limit may have changed with the theme
    Look look = TrayLook();
    bool light;
    Color fill = LookFill(look, SystemIsLight(t.frame.get()), light);
    BgImageSpec trayImg = EffectiveTrayBgImage();
    if (trayImg.Active() && (trayImg.solid || trayImg.opacity >= 45)) {
        bool imgLight = light;
        if (SampleBgImageIsLight(trayImg, 4.2f, imgLight)) light = imgLight;
    }
    ApplySurfaceLook(t.surface, look, fill, light, TrayTone(t), false, false, &trayImg);
    ShapeTraySurface(t);
    RestyleTrayShadows(t);
    if (auto fr = t.frame.get()) {
        Try([&] { ApplyTrayTooltipsOnRoot(fr, g_settings.dockEnabled && g_settings.trayHideTooltips); },
            L"Tray tooltips");
    }
}

void ApplyTrayLooks() {
    if (!g_trayDecor) return;
    for (auto& t : *g_trayDecor) Try([&] { ApplyTrayLook(t); }, L"Tray background");
}

