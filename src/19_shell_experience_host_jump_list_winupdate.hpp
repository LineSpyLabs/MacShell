// =============================================================================
// SHELL EXPERIENCE HOST: JUMP LIST HEADER CLEANUP
// =============================================================================
// Windows 11 renders taskbar app Jump Lists (JumpViewUI.dll) inside
// ShellExperienceHost.exe. When loaded into that process, only this lightweight
// branch runs — no dock or taskbar hooks are touched.

HANDLE g_shellHostWatchThread = nullptr;
DWORD g_shellHostWatchThreadId = 0;
std::mutex g_shellHostThreadsMutex;
std::vector<DWORD> g_shellHostThreads;

void PolishCurrentShellWindowJumpLists() {
    if (g_unloading) return;
    if (ReloadSettingsIfFileChanged()) {
        g_switcherStyleGen++;
        RefreshSwitcherSurfacesOnThread();
    }
    Try([&] {
        auto win = wux::Window::Current();
        if (!win) return;
        if (auto content = win.Content().try_as<wux::FrameworkElement>()) {
            HandleJumpViewElement(content);
            PolishJumpViewRoot(content);
        }
        for (auto const& popup : wuxm::VisualTreeHelper::GetOpenPopups(win)) {
            if (auto child = popup.Child().try_as<wux::FrameworkElement>()) {
                HandleJumpViewElement(child);
                PolishJumpViewRoot(child);
            }
        }
    }, L"ShellHost JumpList");
}

void PolishShellHostOnWindowThread(void*) {
    if (g_unloading) return;
    ReloadSettingsIfFileChanged();
    if (!g_settings.menuStyleEnabled && !g_settings.hideJumpListHeaders) {
        RefreshSwitcherSurfacesOnThread();
        return;
    }
    DWORD tid = GetCurrentThreadId();
    {
        std::lock_guard lock(g_shellHostThreadsMutex);
        if (std::find(g_shellHostThreads.begin(), g_shellHostThreads.end(), tid) ==
            g_shellHostThreads.end()) {
            g_shellHostThreads.push_back(tid);
        }
    }
    // Never call HookTaskView()/Wh_ApplyHookOperations() from inside a WH_CALLWNDPROC
    // SendMessage callback; defer JumpList styling cleanly via DispatcherQueue!
    if (auto dq = winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
        StopShellHostTimersOnThread();
        for (int delayMs : {35, 140, 320}) {
            auto timer = dq.CreateTimer();
            timer.Interval(std::chrono::milliseconds(delayMs));
            timer.IsRepeating(false);
            auto weakTimer = winrt::make_weak(timer);
            auto pending = TrackPendingCallback();
            timer.Tick([tid, weakTimer, pending](auto const&, auto const&) {
                if (auto fired = weakTimer.get()) {
                    std::lock_guard lock(g_jumpViewMutex);
                    g_shellHostTimers.remove_if([&](ShellHostTimer const& entry) {
                        return entry.thread == tid && entry.timer == fired;
                    });
                }
                if (!g_unloading) PolishCurrentShellWindowJumpLists();
            });
            {
                std::lock_guard lock(g_jumpViewMutex);
                g_shellHostTimers.push_back({tid, timer});
            }
            timer.Start();
        }
    }
}

void ResetShellHostShrinkOnWindowThread(void*) {
    if (!g_unloading) ResetJumpListShrinkOnThread();
}

void CALLBACK OnShellHostWindowEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject,
                                     LONG idChild, DWORD, DWORD) {
    if (g_unloading || !hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    bool isHide = (event == EVENT_OBJECT_HIDE || event == EVENT_OBJECT_CLOAKED);
    bool isShow = (event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_UNCLOAKED ||
                   event == EVENT_SYSTEM_FOREGROUND);
    if (!isHide && !isShow) return;
    WCHAR cls[96]{};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    if (!wcscmp(cls, L"Windows.UI.Core.CoreWindow") ||
        !wcscmp(cls, L"ApplicationFrameWindow") ||
        !wcscmp(cls, L"Xaml_WindowedPopupClass") ||
        !wcscmp(cls, L"XamlExplorerHostIslandWindow")) {
        ReloadSettingsIfFileChanged();
        if (isShow) {
            SetWindowDisplayAffinity(hwnd, g_settings.menuShowInScreenshots ? WDA_NONE
                                                                            : kExcludeFromCapture);
        }
        if (!g_settings.menuStyleEnabled && !g_settings.hideJumpListHeaders) return;
        RunFromWindowThread(
            hwnd, isHide ? ResetShellHostShrinkOnWindowThread : PolishShellHostOnWindowThread,
            nullptr);
    }
}

DWORD WINAPI ShellHostWatchThreadProc(void* readyEvent) {
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    if (readyEvent) SetEvent((HANDLE)readyEvent);
    if (g_unloading) return 0;

    // Attach to any already-existing ShellExperienceHost CoreWindows on all threads.
    EnumWindows(
        [](HWND w, LPARAM) -> BOOL {
            if (g_unloading) return FALSE;
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            if (pid != GetCurrentProcessId()) return TRUE;
            WCHAR cls[64]{};
            GetClassNameW(w, cls, ARRAYSIZE(cls));
            if (!wcscmp(cls, L"Windows.UI.Core.CoreWindow") ||
                !wcscmp(cls, L"ApplicationFrameWindow")) {
                RunFromWindowThread(w, PolishShellHostOnWindowThread, nullptr);
            }
            return TRUE;
        },
        0);

    // Watch ALL threads of ShellExperienceHost.exe (idThread = 0) so the lazy
    // JumpView CoreWindow thread is caught the moment any app is right-clicked.
    HWINEVENTHOOK hShow = SetWinEventHook(
        EVENT_OBJECT_SHOW, EVENT_OBJECT_UNCLOAKED, nullptr, OnShellHostWindowEvent,
        GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
    HWINEVENTHOOK hFg = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnShellHostWindowEvent,
        GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);

    while (!g_unloading && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (hShow) UnhookWinEvent(hShow);
    if (hFg) UnhookWinEvent(hFg);
    return 0;
}

void InitShellHostJumpLists() {
    if (g_shellHostWatchThread || g_unloading) return;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    g_shellHostWatchThread =
        CreateThread(nullptr, 0, ShellHostWatchThreadProc, ready, 0, &g_shellHostWatchThreadId);
    if (g_shellHostWatchThread) WaitForSingleObject(ready, 2000);
    CloseHandle(ready);
}

void UninitShellHostJumpLists() {
    if (g_shellHostWatchThread) {
        PostThreadMessageW(g_shellHostWatchThreadId, WM_QUIT, 0, 0);
        WaitForSingleObject(g_shellHostWatchThread, 3000);
        CloseHandle(g_shellHostWatchThread);
        g_shellHostWatchThread = nullptr;
        g_shellHostWatchThreadId = 0;
    }
    std::vector<DWORD> tids;
    {
        std::lock_guard lock(g_shellHostThreadsMutex);
        tids.swap(g_shellHostThreads);
    }
    for (DWORD tid : tids) {
        HWND w = nullptr;
        EnumThreadWindows(
            tid,
            [](HWND h, LPARAM l) -> BOOL {
                *(HWND*)l = h;
                return FALSE;
            },
            (LPARAM)&w);
        if (w) {
            RunFromWindowThread(w, [](void*) {
                PutBackSwitcherSurfaces();
                ReleaseJumpViewsOnThread();
            }, nullptr);
        }
    }
    for (int i = 0; i < 40 && g_pendingCallbacks > 0; i++) Sleep(15);
}

// =============================================================================
// HOOKS: MAXIMIZED WINDOWS
// =============================================================================
// Maximized windows reach down to the dock, and magnified icons rise over them:
// - Auto-hide is turned on, so Windows keeps no space for the taskbar, which
//   is kept from hiding (as in "Taskbar auto-hide when maximized").
// - With Auto-hide Off, an app bar keeps the dock's strip free on each screen.
//   Otherwise windows always have the whole screen, so none is moved when the
//   dock shows or hides.
// - The taller taskbar window is clipped to that strip while not magnifying,
//   and to the tray (if shown) while the dock is hidden.

constexpr UINT kTraySettingMessage = WM_USER + 0x1CA;  // TrayUI::_HandleTrayPrivateSettingMessage
constexpr WPARAM kTraySettingAutoHideGet = 3;
constexpr WPARAM kTraySettingAutoHideSet = 4;
constexpr UINT_PTR kTrayHideTimer = 2;

// Saved per user, so auto-hide is put back even after Explorer restarts.
bool g_managingAutoHide = false;
bool g_autoHideBefore = false;

std::wstring UserValueName(PCWSTR name) {
    static std::wstring sid = [] {
        std::wstring result;
        HANDLE token;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return result;
        alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
        DWORD size;
        PWSTR text;
        if (GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size) &&
            ConvertSidToStringSidW(((TOKEN_USER*)buffer)->User.Sid, &text)) {
            result = text;
            LocalFree(text);
        }
        CloseHandle(token);
        return result;
    }();
    return std::wstring(name) + L"_" + sid;
}

using TrayUI__Hide_t = void(WINAPI*)(void* pThis);
TrayUI__Hide_t TrayUI__Hide_Original;
using CSecondaryTray__AutoHide_t = void(WINAPI*)(void* pThis, bool param1);
CSecondaryTray__AutoHide_t CSecondaryTray__AutoHide_Original;

// Only with the hook that keeps the taskbar from hiding: without taskbar.dll's
// symbols, turning auto-hide on would really hide it, and the dock with it.
// Otherwise the dock stays as Windows lays the taskbar out, and a setting left
// on by an earlier session is put back.
bool KeepTaskbarShown() { return !g_unloading && g_settings.dockEnabled && TrayUI__Hide_Original; }

void ApplyAutoHide() {
    HWND tb = FindTaskbar();
    if (!tb) return;
    if (KeepTaskbarShown()) {
        if (!g_managingAutoHide) {
            g_autoHideBefore = SendMessage(tb, kTraySettingMessage, kTraySettingAutoHideGet, 0);
            g_managingAutoHide = true;
        }
        SendMessage(tb, kTraySettingMessage, kTraySettingAutoHideSet, TRUE);
    } else if (g_managingAutoHide) {
        SendMessage(tb, kTraySettingMessage, kTraySettingAutoHideSet, g_autoHideBefore);
        g_managingAutoHide = false;
    }
    Wh_SetIntValue(UserValueName(L"managingAutoHide").c_str(), g_managingAutoHide);
    Wh_SetIntValue(UserValueName(L"autoHideBefore").c_str(), g_autoHideBefore);
}

void WINAPI TrayUI__Hide_Hook(void* pThis) {
    if (!KeepTaskbarShown()) return TrayUI__Hide_Original(pThis);
    if (HWND tb = FindTaskbar()) KillTimer(tb, kTrayHideTimer);
}

void WINAPI CSecondaryTray__AutoHide_Hook(void* pThis, bool param1) {
    if (!KeepTaskbarShown()) return CSecondaryTray__AutoHide_Original(pThis, param1);
    // Otherwise kept shown: Windows' hide is skipped.
}

// The strip kept free: the dock and the gap under it, at least as tall as the
// stock taskbar. The tray, when it shows, is added to it (see TaskbarRegion).
int StripHeight(UINT dpi) {
    float height = std::max(g_size.bottomGap + g_size.dockHeight, (float)kStockTaskbarHeight);
    return MulDiv((int)std::ceil(height), dpi, 96);
}

// While an app's icon slides in or out of a shown dock, Windows' animation can
// rise past the strip, so the whole window shows for a moment.
constexpr UINT kIconsMovingMs = 800;
ULONGLONG g_iconsMovingUntil = 0;

bool IconsMoving() { return GetTickCount64() < g_iconsMovingUntil && !DockHidden(); }

void NoteIconsMoving() {
    HWND w = g_modWindow;
    if (!w || !SetTimer(w, kIconsMovingTimer, kIconsMovingMs, nullptr)) return;
    g_iconsMovingUntil = GetTickCount64() + kIconsMovingMs;
    ScheduleOverWindows(false);
}

// No region (null) shows the whole window.
HRGN TaskbarRegion(HWND tb) {
    RECT window;
    if (!KeepTaskbarShown() || (g_dockExpanded && !DockFullyHidden()) || IconsMoving() ||
        !GetWindowRect(tb, &window)) {
        return nullptr;
    }
    int width = window.right - window.left, height = window.bottom - window.top;
    UINT dpi = GetDpiForWindow(tb);
    bool monHidden = false;
    if (g_settings.dockMonitorMode == DockMonitorMode::PrimaryOnly) {
        if (HWND prim = FindTaskbar(); prim && tb != prim) monHidden = true;
    } else if (g_settings.dockMonitorMode == DockMonitorMode::ActiveMonitor) {
        POINT curPt{};
        if (GetCursorPos(&curPt)) {
            HMONITOR curM = MonitorFromPoint(curPt, MONITOR_DEFAULTTONEAREST);
            if (curM && MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST) != curM) monHidden = true;
        }
    }
    bool trayShown = TrayShown() && !g_taskViewOpen;
    HRGN region = (g_taskViewOpen || DockFullyHidden() || monHidden)
                      ? CreateRectRgn(0, 0, 0, 0)
                      : CreateRectRgn(0, std::max(0, height - StripHeight(dpi)), width, height);
    if (!trayShown) return region;
    // The tray region, anchored to Left/Right and Top/Center/Bottom with relative fine offsets.
    int trayWidth = TrayWidthFor(width, height);
    if (trayWidth <= 0) trayWidth = MulDiv(200, dpi, 96);
    int padExtra = MulDiv((int)std::ceil(TrayPlateLeft()) + std::abs(g_settings.trayOffsetX) + 8, dpi, 96);
    int trayW = std::min(width, trayWidth + padExtra);
    int trayH = std::min(height, MulDiv((int)std::ceil(TrayRowSpan()) + 6, dpi, 96));
    int tLeft = TrayIsLeftSide() ? 0 : std::max(0, width - trayW);
    int tRight = TrayIsLeftSide() ? std::min(width, trayW) : width;
    int tTop = std::max(0, height - trayH);
    int tBottom = height;
    auto va = TrayVerticalAlignment();
    if (va == wux::VerticalAlignment::Top) {
        tTop = 0;
        tBottom = std::min(height, trayH);
    } else if (va == wux::VerticalAlignment::Center) {
        int offY = MulDiv(g_settings.trayOffsetY, dpi, 96);
        tTop = std::clamp((height - trayH) / 2 - offY, 0, std::max(0, height - trayH));
        tBottom = std::min(height, tTop + trayH);
    }
    HRGN tray = CreateRectRgn(tLeft, tTop, tRight, tBottom);
    CombineRgn(region, region, tray, RGN_OR);
    DeleteObject(tray);
    return region;
}

void ClipTaskbars() {
    ForEachTaskbarWindow([](HWND tb, bool) {
        HRGN want = TaskbarRegion(tb);
        HRGN have = CreateRectRgn(0, 0, 0, 0);
        bool hasRegion = GetWindowRgn(tb, have) != ERROR;
        bool same = want ? hasRegion && EqualRgn(have, want) : !hasRegion;
        DeleteObject(have);
        if (!same) SetWindowRgn(tb, want, TRUE);  // the window owns it now
        else if (want) DeleteObject(want);
    });
}

struct AppBar {
    HWND hwnd;
    RECT rect;
};
std::vector<AppBar> g_appBars;

void RemoveAppBars() {
    for (auto& bar : g_appBars) {
        APPBARDATA abd{sizeof(abd)};
        abd.hWnd = bar.hwnd;
        SHAppBarMessage(ABM_REMOVE, &abd);
        DestroyWindow(bar.hwnd);
    }
    g_appBars.clear();
}

void AddAppBar(RECT const& rect) {
    HWND w = CreateWindowEx(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kWindowClass, L"", WS_POPUP, 0, 0,
                            0, 0, nullptr, nullptr, ModuleInstance(), nullptr);
    if (!w) return;
    g_appBars.push_back({w, rect});

    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = w;
    abd.uCallbackMessage = kAppBarMessage;
    SHAppBarMessage(ABM_NEW, &abd);
    abd.uEdge = ABE_BOTTOM;
    abd.rc = rect;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    abd.rc.top = abd.rc.bottom - (rect.bottom - rect.top);
    SHAppBarMessage(ABM_SETPOS, &abd);
}

// Only changed when they differ: changes are announced to all app bars, these
// included, which would otherwise loop.
void UpdateAppBars() {
    std::vector<RECT> want;
    if (KeepTaskbarShown() && g_settings.autoHide == AutoHide::Off) {
        ForEachTaskbarWindow([&want](HWND tb, bool) {
            HMONITOR monitor = MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST);
            MONITORINFO info{sizeof(info)};
            UINT dpiX, dpiY;
            if (!GetMonitorInfo(monitor, &info) ||
                FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) {
                return;
            }
            RECT rect = info.rcMonitor;
            rect.top = rect.bottom - StripHeight(dpiY);
            want.push_back(rect);
        });
    }
    bool same = want.size() == g_appBars.size();
    for (size_t i = 0; same && i < want.size(); i++) same = EqualRect(&want[i], &g_appBars[i].rect);
    if (same) return;
    RemoveAppBars();
    if (want.empty() || !RegisterWindowClass()) return;
    for (auto& rect : want) AddAppBar(rect);
}

// Run once from the message loop for any number of requests.
// 1 = update, 2 = and auto-hide.
int g_overWindowsPending = 0;

void ScheduleOverWindows(bool autoHide) {
    bool post = g_overWindowsPending == 0;
    g_overWindowsPending = std::max(g_overWindowsPending, autoHide ? 2 : 1);
    if (!post) return;
    HWND w = EnsureModWindow();
    if (!w || !PostMessage(w, kUpdateOverWindowsMessage, 0, 0)) g_overWindowsPending = 0;
}

void UpdateOverWindows() {
    int pending = std::exchange(g_overWindowsPending, 0);
    if (g_unloading || !pending) return;
    if (pending == 2) ApplyAutoHide();
    UpdateAppBars();
    ClipTaskbars();
}

// Also done whenever a taskbar appears, as the mod often loads first.
void ApplyMagnifyOverWindows() {
    if (HWND tb = FindTaskbar()) {
        RunFromWindowThread(tb, [](void*) { ScheduleOverWindows(true); }, nullptr);
    }
}

LRESULT CALLBACK ModWindowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case kAppBarMessage:
            if (wParam == ABN_POSCHANGED) ScheduleOverWindows(false);
            return 0;
        case WM_DISPLAYCHANGE:
            ScheduleOverWindows(false);
            ScheduleMaximizedCheck();
            break;
        case kUpdateOverWindowsMessage:
            UpdateOverWindows();
            return 0;
        case kTrashChangedMessage:
            CheckRecycleBinSoon();
            return 0;
        case kTrashCheckedMessage:
            if (!g_unloading) Try(UpdateTrashIcons);
            return 0;
        case kMoveExplorerMessage:
            if (!g_unloading) MoveExplorerNow();
            return 0;
        case kGlassStopMessage:
            Try(GlassShutdown, L"Liquid Glass stop");
            return 0;
        case kGlassFreezeMessage:
            if (!g_unloading) Try(ToggleGlassFrozen, L"Liquid Glass freeze");
            return 0;
        case kGlassFrameMessage:
            g_glassFramePosted = false;  // the next picture asks again
            if (!g_unloading && g_glassActive) Try(GlassTick, L"Liquid Glass");
            return 0;
        case kApplyConfigMessage:
            if (!g_unloading) {
                void ApplyLiveSettings();
                Try(ApplyLiveSettings, L"ApplyLiveSettings");
            }
            return 0;
        case kRestyleOverflowMessage:
            if (!g_unloading) RefreshTrayOverflowNow();
            return 0;
        case kWeatherUpdatedMessage:
            if (!g_unloading) Try(UpdateLiveWidgetIcons, L"Weather update");
            return 0;
        case kCommitExtraDragMessage:
            if (!g_unloading) Try(CommitPendingExtraDrag, L"Commit dock drag");
            return 0;
        case kStackPopupClosedMessage:
            g_folderStackFlyoutOpen = false;
            g_folderStackMenuFor = nullptr;
            if (!g_unloading) StartFrames();
            return 0;
        case kOpenStackBuilderMessage:
            if (!g_unloading) OpenSettingsForStackSlot((size_t)wParam);
            return 0;
        case kOpenSettingsFromSpotMessage:
            if (!g_unloading) OpenSettingsWindow();
            return 0;
        case kInvokeTrayAppMessage:
            if (!g_unloading) Try([&] { InvokeTrayAppOnUiThread((int)wParam, lParam != 0); }, L"InvokeTrayApp");
            return 0;
        case kShowTrayFallbackMenuMessage:
            if (!g_unloading) Try([&] { ShowTrayAppFallbackMenuOnUiThread((TrayFallbackMenuReq*)lParam); }, L"TrayFallbackMenu");
            else delete (TrayFallbackMenuReq*)lParam;
            return 0;
        case kRefreshTrayAppsMessage:
            if (!g_unloading) {
                Try([&] {
                    auto snapSig = []() -> std::wstring {
                        std::lock_guard lk(g_trayAppsSnapMutex);
                        std::wstring s;
                        for (auto const& it : g_trayAppsSnap) {
                            s += it.cleanName; s += L'|'; s += it.exePath; s += L';';
                        }
                        return s;
                    };
                    std::wstring before = snapSig();
                    RefreshTrayAppsSnapshotOnUiThread(true);
                    if (snapSig() != before) DockStackPopup::NotifyTrayAppsChanged();
                }, L"RefreshTrayApps");
            }
            return 0;
        case kToggleDockAutoHideMessage:
            if (!g_unloading) {
                PCWSTR nextAh = (g_settings.autoHide == AutoHide::On) ? L"never" : L"always";
                UpdateStackSettingAndApply(L"dockSize.autoHide", nextAh);
            }
            return 0;
        case kTogglePowerSaverMessage:
            if (!g_unloading) {
                bool next = !g_powerSaverActive.load(std::memory_order_relaxed);
                g_powerSaverOverride.store(next ? 1 : 0, std::memory_order_relaxed);
                g_powerSaverActive.store(next, std::memory_order_relaxed);
                void ApplyLiveSettings();
                Try(ApplyLiveSettings, L"TogglePowerSaver");
                void SyncSettingsWindowPowerSaver();
                SyncSettingsWindowPowerSaver();
            }
            return 0;

        case WM_TIMER:
            if (wParam == kPollTimer) {
                Try(OnPollTimer);
                return 0;
            }
            if (wParam == kGlassTimer) {
                if (g_unloading) KillTimer(hWnd, kGlassTimer);
                else Try(GlassTick, L"Liquid Glass");
                return 0;
            }
            if (wParam == kTrayClipTimer) {
                KillTimer(hWnd, kTrayClipTimer);
                ScheduleOverWindows(false);
                return 0;
            }
            if (wParam == kIconsMovingTimer) {
                KillTimer(hWnd, kIconsMovingTimer);
                ScheduleOverWindows(false);  // clipped again
                return 0;
            }
            if (wParam == kMaximizedCheckTimer) {
                KillTimer(hWnd, kMaximizedCheckTimer);
                CheckWindowMaximized();
                return 0;
            }
            if (wParam == kSquircleRetryTimer) {
                KillTimer(hWnd, kSquircleRetryTimer);
                if (!g_unloading) RetrySquircles();
                return 0;
            }
            if (wParam == kPopupPolishTimer) {
                if (g_unloading || --g_popupPolishTicks <= 0) KillTimer(hWnd, kPopupPolishTimer);
                if (!g_unloading) Try(StyleTaskbarFlyoutPopups, L"Popup polish");
                return 0;
            }
            if (wParam == kLiveWidgetTimer) {
                if (g_unloading || !HasLiveWidget() || !g_settings.dockEnabled) {
                    KillTimer(hWnd, kLiveWidgetTimer);
                } else {
                    Try(UpdateLiveWidgetIcons, L"Live widget tick");
                }
                return 0;
            }
            if (wParam == kReapplyTimer) {
                // 4, 8 and 12 seconds after the taskbar was found.
                if (++g_reapplyCount >= 3) KillTimer(hWnd, kReapplyTimer);
                if (!g_unloading) ScheduleOverWindows(true);
                return 0;
            }
            break;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

// =============================================================================
// HOOK INSTALLATION
// =============================================================================

bool HookTaskbarDllSymbols() {
    HMODULE module = LoadLibraryEx(L"taskbar.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return false;

    WindhawkUtils::SYMBOL_HOOK taskbarDllHooks[] = {
        {{LR"(public: void __cdecl TrayUI::_StuckTrayChange(void))"},
         &TrayUI__StuckTrayChange_Original},
        {{LR"(public: void __cdecl TrayUI::_HandleSettingChange(struct HWND__ *,unsigned int,unsigned __int64,__int64))"},
         &TrayUI__HandleSettingChange_Original, TrayUI__HandleSettingChange_Hook},
        // Maximized windows
        {{LR"(public: void __cdecl TrayUI::_Hide(void))"},
         &TrayUI__Hide_Original, TrayUI__Hide_Hook, true},
        {{LR"(private: void __cdecl CSecondaryTray::_AutoHide(bool))"},
         &CSecondaryTray__AutoHide_Original, CSecondaryTray__AutoHide_Hook, true},
        // Jump list placement
        {{LR"(protected: long __cdecl CTaskListWnd::_ComputeJumpViewPosition(struct ITaskBtnGroup *,int,struct Windows::Foundation::Point &,enum Windows::UI::Xaml::HorizontalAlignment &,enum Windows::UI::Xaml::VerticalAlignment &)const )"},
         &CTaskListWnd_ComputeJumpViewPosition_Original, CTaskListWnd_ComputeJumpViewPosition_Hook, true},
        {{LR"(struct tagRECT __cdecl ToRawPixelsInDesktopCoordinates(struct winrt::Windows::Foundation::Rect const &,unsigned int,struct HWND__ *))"},
         &ToRawPixelsInDesktopCoordinates_Original, ToRawPixelsInDesktopCoordinates_Hook, true},
        // Window previews, older builds (gone in 10.0.26100.8313 and later)
        {{LR"(protected: long __cdecl CTaskListWnd::_DisplayExtendedUI(struct ITaskBtnGroup *,int,unsigned long,int))"},
         &CTaskListWnd__DisplayExtendedUI_Original, CTaskListWnd__DisplayExtendedUI_Hook, true},
        {{LR"(protected: void __cdecl CTaskListWnd::_ShowToolTip(enum ShowToolTipFlags))"},
         &CTaskListWnd__ShowToolTip_Original, CTaskListWnd__ShowToolTip_Hook, true},
        {{LR"(public: virtual int __cdecl CTaskListThumbnailWnd::DisplayUI(struct ITaskBtnGroup *,struct ITaskItem *,struct ITaskItem *,unsigned long))"},
         &CTaskListThumbnailWnd_DisplayUI_Original, CTaskListThumbnailWnd_DisplayUI_Hook, true},
        {{LR"(public: virtual void __cdecl CTaskListThumbnailWnd::LayoutThumbnails(void))"},
         &CTaskListThumbnailWnd_LayoutThumbnails_Original, CTaskListThumbnailWnd_LayoutThumbnails_Hook, true},
    };
    return WindhawkUtils::HookSymbols(module, taskbarDllHooks, ARRAYSIZE(taskbarDllHooks));
}

// The name the symbol extraction script expects for a list of hooks that
// isn't one of the hook arrays itself.
using COMBINED_SH = WindhawkUtils::SYMBOL_HOOK;

// Newer builds keep the tray in SystemTray.dll, older ones in Taskbar.View.dll.
std::vector<COMBINED_SH> GetTrayHooks() {
    // SystemTray.dll, Taskbar.View.dll
    WindhawkUtils::SYMBOL_HOOK trayHooks[] = {
        {{LR"(private: double __cdecl winrt::SystemTray::implementation::SystemTrayController::GetFrameSize(enum winrt::WindowsUdk::UI::Shell::TaskbarSize))"},
         &SystemTrayController_GetFrameSize_Original, SystemTray_GetFrameSize_Hook<SystemTrayController_GetFrameSize_Original>, true},
        {{LR"(private: double __cdecl winrt::SystemTray::implementation::SystemTraySecondaryController::GetFrameSize(enum winrt::WindowsUdk::UI::Shell::TaskbarSize))"},
         &SystemTraySecondaryController_GetFrameSize_Original, SystemTray_GetFrameSize_Hook<SystemTraySecondaryController_GetFrameSize_Original>, true},
        {{LR"(private: void __cdecl winrt::SystemTray::implementation::SystemTrayController::UpdateFrameSize(void))"},
         &SystemTrayController_UpdateFrameSize_Address, nullptr, true},
        {{LR"(private: void __cdecl winrt::SystemTray::implementation::SystemTraySecondaryController::UpdateFrameSize(void))"},
         &SystemTraySecondaryController_UpdateFrameSize_Original, SystemTray_UpdateFrameSize_Hook<SystemTraySecondaryController_UpdateFrameSize_Original>, true},
        {{LR"(public: __cdecl winrt::impl::consume_Windows_UI_Xaml_IFrameworkElement<struct winrt::SystemTray::SystemTrayFrame>::Height(double)const )"},
         &SystemTrayFrame_Height_Original, SystemTrayFrame_Height_Hook, true},
        {{LR"(void __cdecl winrt::impl::consume_general<struct winrt::Windows::UI::Xaml::IFrameworkElement,struct winrt::SystemTray::SystemTrayFrame,int (__cdecl winrt::impl::abi<struct winrt::Windows::UI::Xaml::IFrameworkElement,void>::type::*)(double) noexcept,double &>(struct winrt::SystemTray::SystemTrayFrame const *,int (__cdecl winrt::impl::abi<struct winrt::Windows::UI::Xaml::IFrameworkElement,void>::type::*)(double) noexcept,double &))"},
         &SystemTrayFrame_SetDouble_Original, SystemTrayFrame_SetDouble_Hook, true},
    };
    return {std::make_move_iterator(std::begin(trayHooks)),
            std::make_move_iterator(std::end(trayHooks))};
}

bool HookTaskbarViewSymbols(HMODULE module, bool withTray) {
    // Taskbar.View.dll
    WindhawkUtils::SYMBOL_HOOK taskbarViewHooks[] = {
        {{LR"(public: static double __cdecl winrt::Taskbar::implementation::TaskbarConfiguration::GetFrameSize(enum winrt::WindowsUdk::UI::Shell::TaskbarSize))"},
         &TaskbarConfiguration_GetFrameSize_Original, TaskbarConfiguration_GetFrameSize_Hook, true},
#ifdef _M_ARM64
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskbarConfiguration::UpdateFrameSize(void))"},
         &TaskbarConfiguration_UpdateFrameSize_Address, nullptr, true},
        {{LR"(public: void __cdecl winrt::event<struct winrt::delegate<> >::operator()<>(void))"},
         &Event_operator_call_Original, Event_operator_call_Hook, true},
#endif
        {{LR"(public: __cdecl winrt::impl::consume_Windows_UI_Xaml_IFrameworkElement<struct winrt::Taskbar::implementation::TaskbarFrame>::MaxHeight(double)const )"},
         &TaskbarFrame_MaxHeight_Original, nullptr, true},
        {{LR"(public: __cdecl winrt::impl::consume_Windows_UI_Xaml_IFrameworkElement<struct winrt::Taskbar::implementation::TaskbarFrame>::Height(double)const )"},
         &TaskbarFrame_Height_Original, TaskbarFrame_Height_Hook, true},  // gone in 24H2
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskbarController::OnGroupingModeChanged(void))"},
         &TaskbarController_OnGroupingModeChanged_Address, nullptr, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskbarController::UpdateFrameHeight(void))"},
         &TaskbarController_UpdateFrameHeight_Original, TaskbarController_UpdateFrameHeight_Hook, true},
        // Pointer
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskbarFrame,struct winrt::Windows::UI::Xaml::Controls::IControlOverrides>::OnPointerMoved(void *))"},
         &TaskbarFrame_OnPointerMoved_Original, TaskbarFrame_OnPointerMoved_Hook, true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskbarFrame,struct winrt::Windows::UI::Xaml::Controls::IControlOverrides>::OnPointerExited(void *))"},
         &TaskbarFrame_OnPointerExited_Original, TaskbarFrame_OnPointerExited_Hook, true},
        // Window previews
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::HoverFlyoutModel::TransitionToFlyoutVisibleStickyState(struct winrt::hstring))"},
         &HoverFlyoutModel_TransitionToFlyoutVisibleStickyState_Original, HoverFlyoutModel_TransitionToFlyoutVisibleStickyState_Hook, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::HoverFlyoutController::ShowTaskListButtonHoverFlyout(class std::vector<struct winrt::weak_ref<struct winrt::Windows::UI::Xaml::FrameworkElement>,class std::allocator<struct winrt::weak_ref<struct winrt::Windows::UI::Xaml::FrameworkElement> > >,struct winrt::Windows::Foundation::Collections::IVector<struct winrt::Windows::Foundation::IInspectable> const &,enum winrt::WindowsUdk::UI::Shell::InputDeviceKind,enum winrt::WindowsUdk::UI::Shell::TaskbarFlyoutKind))"},
         &HoverFlyoutController_ShowTaskListButtonHoverFlyout_Original, HoverFlyoutController_ShowTaskListButtonHoverFlyout_Hook, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::HoverFlyoutController::ShowTaskListButtonHoverFlyout(class std::vector<struct winrt::weak_ref<struct winrt::Windows::UI::Xaml::FrameworkElement>,class std::allocator<struct winrt::weak_ref<struct winrt::Windows::UI::Xaml::FrameworkElement> > >,struct winrt::Windows::Foundation::Collections::IVector<struct winrt::Windows::Foundation::IInspectable> const &,enum winrt::WindowsUdk::UI::Shell::InputDeviceKind))"},
         &HoverFlyoutController_ShowTaskListButtonHoverFlyout_Old_Original, HoverFlyoutController_ShowTaskListButtonHoverFlyout_Old_Hook, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::FlyoutFrame::UpdateFlyoutPosition(void))"},
         &FlyoutFrame_UpdateFlyoutPosition_Original, FlyoutFrame_UpdateFlyoutPosition_Hook, true},
        // Jump list placement
        {{LR"(public: void __cdecl winrt::Taskbar::implementation::TaskbarResources::OnTaskListButtonContextRequested(struct winrt::Windows::UI::Xaml::UIElement const &,struct winrt::Windows::UI::Xaml::Input::ContextRequestedEventArgs const &))"},
         &TaskbarResources_OnTaskListButtonContextRequested_Original, TaskbarResources_OnTaskListButtonContextRequested_Hook, true},
        {{LR"(public: static void __cdecl winrt::Taskbar::implementation::TaskListButtonHandlers::HandleContextRequested(struct winrt::Windows::UI::Xaml::UIElement const &,struct winrt::Windows::UI::Xaml::Input::ContextRequestedEventArgs const &))"},
         &TaskListButtonHandlers_HandleContextRequested_Original, TaskListButtonHandlers_HandleContextRequested_Hook, true},
        // Dragging
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::OnDragStartedGesture(struct winrt::Windows::Foundation::Point))"},
         &TaskListButton_OnDragStartedGesture_Original, TaskListButton_OnDragStartedGesture_Hook, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateDrag(struct winrt::Windows::Foundation::Point))"},
         &TaskListButton_UpdateDrag_Original, TaskListButton_UpdateDrag_Hook, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::OnDragCompletedGesture(void))"},
         &TaskListButton_OnDragCompletedGesture_Original, TaskListButton_OnDragCompletedGesture_Hook, true},
        {{LR"(public: struct winrt::Taskbar::implementation::DropPlaceholder __cdecl winrt::Taskbar::implementation::TaskListDragOperation::GetDropPlaceholder(class std::vector<struct winrt::Windows::Foundation::Rect,class std::allocator<struct winrt::Windows::Foundation::Rect> > const &,struct std::pair<unsigned int,unsigned int>,struct winrt::Windows::Foundation::Rect,enum winrt::Taskbar::implementation::RearrangeDirection,struct winrt::Taskbar::implementation::GroupBoundsCalculator const *,bool))",
          // Older builds lack the last parameter; passing it anyway is harmless.
          LR"(public: struct winrt::Taskbar::implementation::DropPlaceholder __cdecl winrt::Taskbar::implementation::TaskListDragOperation::GetDropPlaceholder(class std::vector<struct winrt::Windows::Foundation::Rect,class std::allocator<struct winrt::Windows::Foundation::Rect> > const &,struct std::pair<unsigned int,unsigned int>,struct winrt::Windows::Foundation::Rect,enum winrt::Taskbar::implementation::RearrangeDirection,struct winrt::Taskbar::implementation::GroupBoundsCalculator const *))"},
         &TaskListDragOperation_GetDropPlaceholder_Original, TaskListDragOperation_GetDropPlaceholder_Hook, true},
        // Icon resolution
        {{LR"(public: double __cdecl winrt::Taskbar::implementation::TaskbarConfiguration::GetIconHeightInViewPixels(void))"},
         &TaskbarConfiguration_GetIconHeightInViewPixels_Original, TaskbarConfiguration_GetIconHeightInViewPixels_Hook, true},
        {{LR"(public: struct winrt::Taskbar::implementation::TaskbarFrameMetrics __cdecl winrt::Taskbar::implementation::TaskbarFrame::GetMetrics(void)const )"},
         &TaskbarFrame_GetMetrics_Original, TaskbarFrame_GetMetrics_Hook, true},
        {{LR"(public: void __cdecl winrt::Taskbar::implementation::TaskListButton::IconHeight(double))"},
         &TaskListButton_IconHeight_Address, nullptr, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateButtonPadding(void))"},
         &TaskListButton_UpdateButtonPadding_Original, ButtonUpdate_Hook<TaskListButton_UpdateButtonPadding_Original>, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateVisualStates(void))"},
         &TaskListButton_UpdateVisualStates_Original, ButtonUpdate_Hook<TaskListButton_UpdateVisualStates_Original>, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateIconColumnDefinition(void))"},
         &TaskListButton_UpdateIconColumnDefinition_Original, TaskListButton_UpdateIconColumnDefinition_Hook, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateMultiWindowClip(void))"},
         &TaskListButton_UpdateMultiWindowClip_Original, StockIconHeight_Hook<TaskListButton_UpdateMultiWindowClip_Original>, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::CreateMultiWindowClip(void))"},
         &TaskListButton_CreateMultiWindowClip_Original, StockIconHeight_Hook<TaskListButton_CreateMultiWindowClip_Original>, true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateBadge(void))"},
         &TaskListButton_UpdateBadge_Original, TaskListButton_UpdateBadge_Hook, true},
        {{LR"(public: void __cdecl winrt::Taskbar::implementation::TaskListButton::OverlayIcon(struct winrt::Windows::Storage::Streams::IRandomAccessStream const &))"},
         &TaskListButton_OverlayIcon_Original, TaskListButton_OverlayIcon_Hook, true},
        {{LR"(public: double __cdecl winrt::Taskbar::implementation::ExperienceToggleButton::IconHeight(void)const )"},
         &ExperienceToggleButton_IconHeight_get, nullptr, true},
        {{LR"(public: void __cdecl winrt::Taskbar::implementation::ExperienceToggleButton::IconHeight(double))"},
         &ExperienceToggleButton_IconHeight_Original, DockIconHeight_Hook<ExperienceToggleButton_IconHeight_Original>, true},
        {{LR"(protected: virtual void __cdecl winrt::Taskbar::implementation::ExperienceToggleButton::UpdateButtonPadding(void))"},
         &ExperienceToggleButton_UpdateButtonPadding_Original, ExperienceToggleButton_UpdateButtonPadding_Hook, true},
        {{LR"(public: void __cdecl winrt::Microsoft::Windows::Taskbar::implementation::TaskbarComponentHost::IconHeight(double))"},
         &TaskbarComponentHost_IconHeight_Original, DockIconHeight_Hook<TaskbarComponentHost_IconHeight_Original>, true},
    };
    // On builds with the tray here too, its symbols are looked up in the same call.
    std::vector<COMBINED_SH> allHooks(std::make_move_iterator(std::begin(taskbarViewHooks)),
                                      std::make_move_iterator(std::end(taskbarViewHooks)));
    if (withTray) {
        for (auto& hook : GetTrayHooks()) allHooks.push_back(std::move(hook));
    }
    if (!WindhawkUtils::HookSymbols(module, allHooks.data(), allHooks.size())) return false;
    if (TaskListButton_IconHeight_Address) GetIconHeightOffset();  // found up front
    if (withTray) HookTrayUpdateFrameSize();
#ifdef _M_ARM64
    HookFrameSizeUpdate();
#endif
    return true;
}

bool HookTraySymbols(HMODULE module) {
    auto systemTrayHooks = GetTrayHooks();
    if (!WindhawkUtils::HookSymbols(module, systemTrayHooks.data(), systemTrayHooks.size())) {
        return false;
    }
    HookTrayUpdateFrameSize();
    return true;
}

// Taskbar.View.dll before version 2604 contains the system tray too.
bool TaskbarViewHasTray(HMODULE module) {
    HRSRC res = FindResource(module, MAKEINTRESOURCE(VS_VERSION_INFO), RT_VERSION);
    HGLOBAL global = res ? LoadResource(module, res) : nullptr;
    void* data = global ? LockResource(global) : nullptr;
    VS_FIXEDFILEINFO* info = nullptr;
    UINT size = 0;
    if (!data || !VerQueryValue(data, L"\\", (void**)&info, &size) || !size) return false;
    return HIWORD(info->dwFileVersionMS) < 2604;
}

std::atomic<bool> g_taskbarViewHooked = false;
std::atomic<bool> g_trayHooked = false;

// Logs the features whose hooks didn't take, for bug reports. When a DLL's
// symbols can't be had (as right after some Windows updates), every hook in it
// is missing at once. Only hooks present on all supported builds are listed.
void LogMissingHooks() {
    struct {
        const void* hook;
        PCWSTR feature;
    } hooks[] = {
        {(void*)TrayUI__HandleSettingChange_Original, L"size changes before Explorer restarts"},
        {(void*)TrayUI__Hide_Original, L"Auto-hide (taskbar.dll)"},
        {(void*)CTaskListWnd_ComputeJumpViewPosition_Original, L"right-click menu placement"},
#ifdef _M_ARM64
        {(void*)TaskbarConfiguration_UpdateFrameSize_Address, L"the taller taskbar"},
#else
        {(void*)TaskbarConfiguration_GetFrameSize_Original, L"the taller taskbar"},
#endif
        {(void*)TaskbarFrame_OnPointerMoved_Original, L"magnification"},
        {(void*)TaskbarConfiguration_GetIconHeightInViewPixels_Original, L"Use High Resolution Icons"},
        {(void*)TaskListButton_OnDragStartedGesture_Original, L"Keep File Explorer First"},
    };
    int missing = 0;
    for (auto& h : hooks) {
        if (h.hook) continue;
        Wh_Log(L"Not hooked, so not working: %s", h.feature);
        missing++;
    }
    if (!missing) Wh_Log(L"All hooks in place");
}

// Hooks whichever taskbar DLLs are loaded and not hooked yet. Returns whether
// anything new was hooked.
bool HookTaskbarModules() {
    bool hooked = false;
    if (HMODULE view = GetModuleHandle(L"Taskbar.View.dll");
        view && !g_taskbarViewHooked.exchange(true)) {
        bool withTray = !GetModuleHandle(L"SystemTray.dll") && TaskbarViewHasTray(view) &&
                        !g_trayHooked.exchange(true);
        HookTaskbarViewSymbols(view, withTray);
        LogMissingHooks();
        hooked = true;
    }
    if (HMODULE tray = GetModuleHandle(L"SystemTray.dll"); tray && !g_trayHooked.exchange(true)) {
        HookTraySymbols(tray);
        hooked = true;
    }
    return hooked;
}

// The taskbar's DLLs load late when Explorer starts after the mod.
using LoadLibraryExW_t = decltype(&LoadLibraryExW);
LoadLibraryExW_t LoadLibraryExW_Original;
HMODULE WINAPI LoadLibraryExW_Hook(LPCWSTR name, HANDLE file, DWORD flags) {
    HMODULE module = LoadLibraryExW_Original(name, file, flags);
    if (module && (!g_taskbarViewHooked || !g_trayHooked) && HookTaskbarModules()) {
        Wh_ApplyHookOperations();
    }
    return module;
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/09_dock_menus.hpp
// Purpose: Empty-space hit zones and right-click Dock Settings menu.
// <<< MODULE_HEADER_END
// =============================================================================
// DOCK RIGHT-CLICK MENU (Empty Space -> Edit Dock Settings)
// =============================================================================

bool g_dockMenuOpen = false;
ULONGLONG g_dockMenuClosedAt = 0;

void ShowDockContextMenuAtAnchor(wux::FrameworkElement const& anchor) {
    SuppressLabel();
    wuxc::MenuFlyout menu;
    ApplyMenuFlyoutTheme(menu, anchor);

    auto addItem = [&](PCWSTR text, std::function<void()> action) {
        wuxc::MenuFlyoutItem item;
        item.Text(text);
        item.Click([action](wf::IInspectable const&, wux::RoutedEventArgs const&) { action(); });
        menu.Items().Append(item);
    };

    addItem(L"Edit Dock Settings", [] { OpenSettingsWindow(); });
    menu.Items().Append(wuxc::MenuFlyoutSeparator());
    addItem(L"Task Manager", [] {
        ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    });
    addItem(L"Windows Taskbar Settings", [] {
        ShellExecuteW(nullptr, L"open", L"ms-settings:taskbar", nullptr, nullptr, SW_SHOWNORMAL);
    });

    menu.Placement(wuxc::Primitives::FlyoutPlacementMode::Top);
    menu.Opened([](auto&&, auto&&) {
        g_dockMenuOpen = true;
        StyleTaskbarFlyoutPopups();
    });
    menu.Closed([](auto&&, auto&&) {
        g_dockMenuOpen = false;
        g_dockMenuClosedAt = GetTickCount64();
    });
    menu.ShowAt(anchor);
}

[[clang::no_destroy]] wuxm::ImageSource g_zoneTransparentPixel{nullptr};

wuxm::ImageSource ZoneTransparentPixel() {
    if (!g_zoneTransparentPixel) {
        std::vector<BYTE> px(4, 0);
        Try([&] { g_zoneTransparentPixel = BitmapFromPixels(1, 1, px); });
    }
    return g_zoneTransparentPixel;
}

void InitDockZoneEl(DockZoneEl& z, wuxc::Panel const& panel, bool isMenu) {
    wuxc::Grid box;
    PlaceInPanel(panel, box);
    box.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
    box.UseLayoutRounding(false);
    box.IsHitTestVisible(false);

    // Expose a named UIA node + transparent ImageAutomationPeer (matching
    // RecycleBinButton) so third-party taskbar context-menu hooks like Nilesoft
    // Shell recognize dock zones as active dock controls rather than empty taskbar
    // background and let XAML deliver RightTapped/ContextRequested cleanly.
    PCWSTR uiaName = isMenu ? L"Dock Settings" : L"Dock Space";
    PCWSTR uiaId = isMenu ? L"DockSettingsButton" : L"DockGapSpacer";
    wux::Automation::AutomationProperties::SetName(box, uiaName);
    wux::Automation::AutomationProperties::SetAutomationId(box, uiaId);

    wuxc::Image uiaImg;
    uiaImg.Stretch(wuxm::Stretch::Fill);
    uiaImg.IsHitTestVisible(false);
    if (auto px = ZoneTransparentPixel()) uiaImg.Source(px);
    wux::Automation::AutomationProperties::SetName(uiaImg, uiaName);
    wux::Automation::AutomationProperties::SetAutomationId(uiaImg, uiaId);
    box.Children().Append(uiaImg);

    wuxc::Border anchor{nullptr};
    if (isMenu) {
        anchor = wuxc::Border();
        anchor.HorizontalAlignment(wux::HorizontalAlignment::Left);
        anchor.VerticalAlignment(wux::VerticalAlignment::Top);
        anchor.Width(1);
        anchor.Height(0);
        anchor.Margin({0, -kTrashMenuLift * g_size.icon / kDefaultIconSize, 0, 0});
        anchor.IsHitTestVisible(false);
        box.Children().Append(anchor);
    }

    // Append at the very end of panel.Children() so hit-testing always runs
    // ABOVE both `row` (app buttons) AND `p.trash` (Recycle Bin).
    panel.Children().Append(box);
    z.box = box;
    z.anchor = anchor;
    z.isMenu = isMenu;

    // Swallow only genuine left-button clicks so empty dock space & gaps never
    // launch a neighboring app, while never interfering with touchpad 2-finger
    // right-taps or right-click gestures.
    z.pointerPressed = box.PointerPressed(
        winrt::auto_revoke,
        [](wf::IInspectable const&, wuxi::PointerRoutedEventArgs const& e) {
            if (g_unloading || g_dragging || g_dragStarting) return;
            Try([&] {
                auto props = e.GetCurrentPoint(nullptr).Properties();
                if (props.IsLeftButtonPressed() || props.IsRightButtonPressed()) {
                    TriggerDockGlassRippleAtCursor();
                }
                if (props.IsLeftButtonPressed() && !props.IsRightButtonPressed()) {
                    e.Handled(true);
                }
            });
        });
    z.tapped = box.Tapped(
        winrt::auto_revoke,
        [](wf::IInspectable const&, wuxi::TappedRoutedEventArgs const& e) {
            if (!g_unloading) e.Handled(true);
        });

    if (isMenu) {
        auto openMenu = [weakBox = winrt::make_weak(box), weakAnchor = winrt::make_weak(anchor)](
                            float clickX, bool hasClickX) {
            if (!g_rightClickMenu || g_unloading) return;
            static ULONGLONG lastOpened = 0;
            ULONGLONG now = GetTickCount64();
            if (g_dockMenuOpen || g_trashMenuFor.get() || g_folderStackFlyoutOpen ||
                (now - lastOpened) < 250 || (now - g_dockMenuClosedAt) < 400) return;
            lastOpened = now;
            auto b = weakBox.get();
            auto a = weakAnchor.get();
            if (!b || !a) return;
            Try([&] {
                float bw = std::max(0.0f, (float)b.ActualWidth());
                float ax = hasClickX ? std::clamp(clickX, 0.0f, bw) : bw * 0.5f;
                float lift = -kTrashMenuLift * g_size.icon / kDefaultIconSize;
                a.Margin({ax, lift, 0, 0});
                b.UpdateLayout();
                ShowDockContextMenuAtAnchor(a);
            }, L"Dock menu");
        };
        z.rightTapped = box.RightTapped(
            winrt::auto_revoke,
            [openMenu](wf::IInspectable const& sender, wuxi::RightTappedRoutedEventArgs const& e) {
                if (g_unloading) return;
                TriggerDockGlassRippleAtCursor();
                e.Handled(true);
                if (!g_rightClickMenu) return;
                if (auto el = sender.try_as<wux::UIElement>()) {
                    openMenu(e.GetPosition(el).X, true);
                } else {
                    openMenu(0, false);
                }
            });
        z.contextRequested = box.ContextRequested(
            winrt::auto_revoke,
            [openMenu](wux::UIElement const& sender, wuxi::ContextRequestedEventArgs const& e) {
                if (g_unloading) return;
                e.Handled(true);
                if (!g_rightClickMenu) return;
                wf::Point pt{0, 0};
                if (e.TryGetPosition(sender, pt)) openMenu(pt.X, true);
                else openMenu(0, false);
            });
    } else {
        // Inter-icon gap shields: swallow stray left clicks only, never block icon right-clicks.
    }
}

void PlaceDockZone(DockZoneEl& z, float x, float y, float w, float h, bool active) {
    if (!z.box) return;
    if (!active || w < 1.0f || h < 1.0f) {
        if (z.visible) {
            z.box.Visibility(Visibility::Collapsed);
            z.visible = false;
        }
        if (z.hitTest) {
            z.box.IsHitTestVisible(false);
            z.hitTest = false;
        }
        return;
    }
    if (std::fabs(x - z.x) > 0.25f || std::fabs(y - z.y) > 0.25f) {
        z.box.Margin({x, y, 0, 0});
        z.x = x;
        z.y = y;
    }
    if (std::fabs(w - z.w) > 0.25f) {
        z.box.Width(w);
        z.w = w;
    }
    if (std::fabs(h - z.h) > 0.25f) {
        z.box.Height(h);
        z.h = h;
    }
    if (!z.visible) {
        z.box.Visibility(Visibility::Visible);
        z.visible = true;
    }
    if (!z.hitTest) {
        z.box.IsHitTestVisible(true);
        z.hitTest = true;
    }
}

void UpdateDockZones(Plate& p) {
    auto panel = p.panel.get();
    auto row = p.row.get();
    if (!panel || !row) return;

    bool dockShown = !g_unloading && !g_dragging && !g_dragStarting && !g_extraDrag.active &&
                     !g_extraDrag.holdingPostDrop &&
                     !DockFullyHidden() &&
                     p.surface.root && p.surface.root.Visibility() == Visibility::Visible;
    float pillLeft = p.width > 0 ? p.left : p.baseLeft;
    float pillW = p.width > 0 ? p.width : p.baseWidth;
    if (!dockShown || pillW <= 0) {
        for (auto& z : p.menuZones) PlaceDockZone(z, 0, 0, 0, 0, false);
        for (auto& z : p.gapShields) PlaceDockZone(z, 0, 0, 0, 0, false);
        return;
    }

    float pillRight = pillLeft + pillW;
    float pillTop = p.top;
    float pillH = g_size.dockHeight;
    float pillBottom = pillTop + pillH;
    float unmagTop = pillTop + g_size.padY;
    float iconBottom = unmagTop + g_size.icon;

    struct IconSpan {
        float left, right;
        bool magnified;
        bool dividerAfter;
    };
    std::vector<IconSpan> spans;

    auto hasDividerAfter = [&](wux::FrameworkElement const& el) {
        for (auto const& d : p.dividers) {
            if (d.element && d.element.Visibility() == Visibility::Visible && d.after.get() == el) return true;
        }
        return false;
    };

    auto hasWidgetDivAfter = [&](int wi) {
        for (auto const& d : p.dividers) {
            if (d.element && d.element.Visibility() == Visibility::Visible && d.afterWidgetIdx == wi) return true;
        }
        return false;
    };
    auto hasFolderDivAfter = [&](int fi) {
        for (auto const& d : p.dividers) {
            if (d.element && d.element.Visibility() == Visibility::Visible && d.afterFolderIdx == fi) return true;
        }
        return false;
    };
    auto hasTrashDivAfter = [&]() {
        for (auto const& d : p.dividers) {
            if (d.element && d.element.Visibility() == Visibility::Visible && d.afterTrash) return true;
        }
        return false;
    };
    auto hasStartDivAfter = [&]() {
        for (auto const& d : p.dividers) {
            if (d.element && d.element.Visibility() == Visibility::Visible && d.afterStart) return true;
        }
        return false;
    };
    auto isRightRowItem = [&](RowItem const& it) {
        if (it.trash) return p.trashIsRight;
        if (it.startTile) return p.startIsRight;
        if (it.folderStackIdx >= 0) {
            if (auto* fs = FolderStackAt(p, it.folderStackIdx)) return fs->isRightPlaced;
        }
        if (it.liveWidgetIdx >= 0) {
            if (auto* lw = LiveWidgetAt(p, it.liveWidgetIdx)) return lw->isRightPlaced;
        }
        return false;
    };

    if (g_rowParent.get() == row && !g_row.empty()) {
        for (size_t i = 0; i < g_row.size(); i++) {
            auto const& item = g_row[i];
            float cx = p.originX + item.center + item.shift;
            float half = g_size.icon * item.scale * 0.5f;
            bool divAfter = false;
            if (!item.trash && !item.startTile && item.liveWidgetIdx < 0 && item.folderStackIdx < 0) {
                if (auto el = item.element.get()) divAfter = hasDividerAfter(el);
            } else if (item.liveWidgetIdx >= 0) {
                divAfter = hasWidgetDivAfter(item.liveWidgetIdx);
            } else if (item.folderStackIdx >= 0) {
                divAfter = hasFolderDivAfter(item.folderStackIdx);
            } else if (item.trash) {
                divAfter = hasTrashDivAfter();
            } else if (item.startTile) {
                divAfter = hasStartDivAfter();
            }
            if (!divAfter && !isRightRowItem(item) && PlateRightItemCount(p) > 0 && p.divider &&
                p.divider.Visibility() == Visibility::Visible && i + 1 < g_row.size() &&
                isRightRowItem(g_row[i + 1])) {
                divAfter = true;
            }
            spans.push_back({cx - half, cx + half, item.scale > 1.02f, divAfter});
        }
    } else {
        auto icons = GetIcons(row);
        std::sort(icons.begin(), icons.end(),
                  [](Icon const& a, Icon const& b) { return a.left < b.left; });
        for (size_t i = 0; i < icons.size(); i++) {
            float cx = p.originX + icons[i].left + icons[i].width * 0.5f;
            float half = g_size.icon * 0.5f;
            bool divAfter = hasDividerAfter(icons[i].element) ||
                            (PlateRightItemCount(p) > 0 && p.divider &&
                             p.divider.Visibility() == Visibility::Visible && i + 1 == icons.size());
            spans.push_back({cx - half, cx + half, false, divAfter});
        }
        int fIdx = 0;
        for (auto const& fs : p.folderStacks) {
            if (fs.root && fs.root.Visibility() == Visibility::Visible) {
                float cx = p.originX + fs.center;
                float half = g_size.icon * 0.5f;
                spans.push_back({cx - half, cx + half, false, hasFolderDivAfter(fIdx)});
            }
            fIdx++;
        }
        int wIdx = 0;
        for (auto const& lw : p.liveWidgets) {
            if (lw.root && lw.root.Visibility() == Visibility::Visible) {
                float cx = p.originX + lw.center;
                float half = g_size.icon * 0.5f;
                spans.push_back({cx - half, cx + half, false, hasWidgetDivAfter(wIdx)});
            }
            wIdx++;
        }
        if (p.trash && p.trash.Visibility() == Visibility::Visible) {
            float cx = p.originX + p.trashCenter;
            float half = g_size.icon * 0.5f;
            spans.push_back({cx - half, cx + half, false, hasTrashDivAfter()});
        }
        if (p.startTile && p.startTile.Visibility() == Visibility::Visible) {
            float cx = p.originX + p.startCenter;
            float half = g_size.icon * 0.5f;
            spans.push_back({cx - half, cx + half, false, hasStartDivAfter()});
        }
        std::sort(spans.begin(), spans.end(),
                  [](IconSpan const& a, IconSpan const& b) { return a.left < b.left; });
    }

    if (spans.empty()) {
        for (auto& z : p.menuZones) PlaceDockZone(z, 0, 0, 0, 0, false);
        for (auto& z : p.gapShields) PlaceDockZone(z, 0, 0, 0, 0, false);
        return;
    }

    struct RectF {
        float x, y, w, h;
    };
    std::vector<RectF> menuRects;
    std::vector<RectF> gapRects;

    // 1. Left end padding (full dock height).
    float leftW = spans.front().left - pillLeft;
    if (leftW > 1.0f) menuRects.push_back({pillLeft, pillTop, leftW, pillH});

    // 2. Right end padding (full dock height, sits above p.trash's outer margin).
    float rightW = pillRight - spans.back().right;
    if (rightW > 1.0f) menuRects.push_back({spans.back().right, pillTop, rightW, pillH});

    // 3. Bottom padding (full width, never overlaps icons because icons grow upward).
    float botH = pillBottom - iconBottom;
    if (botH > 1.0f) menuRects.push_back({pillLeft, iconBottom, pillW, botH});

    // 4. Top padding segments over unmagnified spans (never blocks magnified icons).
    float topH = unmagTop - pillTop;
    if (topH > 1.0f) {
        float segStart = spans.front().left;
        for (auto const& sp : spans) {
            if (sp.magnified) {
                if (sp.left - segStart > 1.0f) {
                    menuRects.push_back({segStart, pillTop, sp.left - segStart, topH});
                }
                segStart = std::max(segStart, sp.right);
            }
        }
        if (spans.back().right - segStart > 1.0f) {
            menuRects.push_back({segStart, pillTop, spans.back().right - segStart, topH});
        }
    }

    // 5. Dividers -> menuZone (full dock height, inset 2px from neighbor icon edges);
    //    adjacent icon gaps -> narrow left-click-only shield (never overlaps icon right-click).
    for (size_t i = 0; i + 1 < spans.size(); i++) {
        float gx = spans[i].right + 2.0f;
        float gw = (spans[i + 1].left - 2.0f) - gx;
        if (gw <= 2.0f) continue;
        if (spans[i].dividerAfter) {
            menuRects.push_back({gx, pillTop, gw, pillH});
        } else if (gw > 4.0f) {
            gapRects.push_back({gx, unmagTop, gw, iconBottom - unmagTop});
        }
    }

    auto syncPool = [&](std::vector<DockZoneEl>& pool, std::vector<RectF> const& rects,
                        bool isMenu) {
        while (pool.size() < rects.size()) {
            auto& z = pool.emplace_back();
            InitDockZoneEl(z, panel, isMenu);
        }
        for (size_t i = 0; i < pool.size(); i++) {
            if (i < rects.size()) {
                PlaceDockZone(pool[i], rects[i].x, rects[i].y, rects[i].w, rects[i].h, true);
            } else {
                PlaceDockZone(pool[i], 0, 0, 0, 0, false);
            }
        }
    };

    syncPool(p.menuZones, menuRects, true);
    syncPool(p.gapShields, gapRects, false);
}

void UnhookDockContextMenus() {
    g_zoneTransparentPixel = nullptr;
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/10_volume_hud.hpp
// Purpose: namespace MacHud — Hardware Direct2D/DirectWrite Volume, Brightness, Mic Mute, Caps Lock & Virtual Desktop HUD (6 styles), dock scroll volume, and native OSD suppression.
// <<< MODULE_HEADER_END
