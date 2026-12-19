
BOOL Wh_ModInit() {
    if (IsCurrentProcessName(L"ShellExperienceHost.exe")) {
        g_isShellHost = true;
        ReloadSettingsIfFileChanged();
        Wh_Log(L"MacShell: Jump List helper active in ShellExperienceHost.exe");
        return TRUE;
    }
    if (!IsCurrentProcessName(L"explorer.exe")) {
        g_isAppProcess = true;
        g_isAppFrameHost = IsCurrentProcessName(L"ApplicationFrameHost.exe");
        MacGenie::Init(false, g_isAppFrameHost);
        Win32MenuGlass::Init();
        return TRUE;
    }

    g_isExplorer = true;
    g_lastOpenSettingsFlag = Wh_GetIntSetting(L"openSettingsNow") != 0;
    g_lastResetSettingsFlag = Wh_GetIntSetting(L"resetSettings") != 0;
    LoadSettings();
    g_managingAutoHide = Wh_GetIntValue(UserValueName(L"managingAutoHide").c_str(), 0);
    g_autoHideBefore = Wh_GetIntValue(UserValueName(L"autoHideBefore").c_str(), 0);
    g_glassStopped = Wh_GetIntValue(UserValueName(L"glassStopped").c_str(), 0) != 0;
    if (g_glassStopped) {
        Wh_Log(L"Liquid Glass is off after an emergency stop; save this mod's settings to turn "
               L"it back on");
    }
    g_shellJobWork = CreateThreadpoolWork(RunShellJob, nullptr, nullptr);

    if (!HookTaskbarDllSymbols()) Wh_Log(L"taskbar.dll hooks failed; height won't change");
    HookTaskbarModules();

    if (HMODULE kb = GetModuleHandle(L"kernelbase.dll")) {
        if (auto p = GetProcAddress(kb, "LoadLibraryExW")) {
            WindhawkUtils::SetFunctionHook((LoadLibraryExW_t)p, LoadLibraryExW_Hook,
                                           &LoadLibraryExW_Original);
        }
    }
    // Window previews.
    if (HMODULE win32u = GetModuleHandle(L"win32u.dll")) {
        if (auto p = GetProcAddress(win32u, "NtUserShowWindow")) {
            WindhawkUtils::SetFunctionHook((ShowWindow_t)p, ShowWindow_Hook, &ShowWindow_Original);
        }
        if (auto p = GetProcAddress(win32u, "NtUserEnableWindow")) {
            WindhawkUtils::SetFunctionHook((EnableWindow_t)p, EnableWindow_Hook,
                                           &EnableWindow_Original);
        }
    }
    WindhawkUtils::SetFunctionHook(MapWindowPoints, MapWindowPoints_Hook,
                                   &MapWindowPoints_Original);
    WindhawkUtils::SetFunctionHook(SetWindowPos, SetWindowPos_Hook, &SetWindowPos_Original);
    MacGenie::Init(true, false);
    Win32MenuGlass::Init();
    g_dockShown = g_settings.autoHide == AutoHide::On ? 0 : 1;  // starts hidden
    return TRUE;
}

// Applying the height also makes the taskbar update its buttons, which runs
// the hooks that find them.
void Wh_ModAfterInit() {
    if (g_isShellHost) {
        InitShellHostJumpLists();
        return;
    }
    if (g_isAppProcess) return;
    SyncMenuSelectionFade(WantDisableMenuSelectionFade());
    if (g_settings.dockEnabled && g_taskbarHeight > 0) ApplyTaskbarHeight();
    if (g_settings.dockEnabled) ApplyMagnifyOverWindows();
    else if (HWND tb = FindTaskbar()) {
        RunFromWindowThread(tb, [](void*) { Try(PublishDockHitRects); }, nullptr);
    }
    MacHud::Start();
    MacSpotlight::Start();
    PrewarmTrayOverflowOnceAsync();
}

// Runs before the hooks are removed, which the taskbar needs to go back to its
// normal height and icon size.
static void ReleaseSharedD2dAndBgCaches() {
    {
        std::lock_guard lock(g_d2dMutex);
        g_d2d = nullptr;
    }
    {
        std::lock_guard lock(g_bgSourceMutex);
        g_bgSourceCache.clear();
    }
    {
        std::lock_guard lock(g_bgLumMutex);
        g_bgLumCache.clear();
    }
}

void Wh_ModBeforeUninit() {
    g_unloading = true;
    MacGenie::BeforeUninit();
    if (g_isShellHost) {
        UninitShellHostJumpLists();
        ReleaseSharedD2dAndBgCaches();
        ShutdownGdiplus();
        return;
    }
    if (g_isAppProcess) {
        Win32MenuGlass::Uninit();
        return;
    }
    SyncMenuSelectionFade(false);
    Win32MenuGlass::Uninit();
    MacSpotlight::Stop();
    SiriAI::WipeKeyVaultInMemory();
    DockStackPopup::Shutdown();
    MacHud::Stop();
    CloseSettingsWindow();
    RestoreTaskViews();

    // The elements first, so the taskbar sizes its icons itself below. Then any
    // cancelled async work's callbacks, which the taskbar's thread runs meanwhile.
    if (HWND tb = FindTaskbar()) RunFromWindowThread(tb, [](void*) { ResetAll(); }, nullptr);
    StopHotkeys();
    // In case the taskbar's thread couldn't run ResetAll: the capture threads
    // stopped, and the taskbar back in screenshots.
    JoinWorkers();
    DrainDetachedWorkers(4000);
    SeamlessGpuBlur::ReleaseIfIdle();
    if (g_glassActive) SetCaptureExcluded(false);
    for (int i = 0; i < 100 && g_pendingCallbacks > 0; i++) Sleep(20);
    ApplyAutoHide();

    // Shell jobs first: they end by checking the Recycle Bin.
    for (PTP_WORK* work : {&g_shellJobWork, &g_trashWork, &g_weatherWork}) {
        if (!*work) continue;
        WaitForThreadpoolWorkCallbacks(*work, FALSE);
        CloseThreadpoolWork(*work);
        *work = nullptr;
    }

    // All worker threads & threadpool callbacks have now exited: safely tear down
    // shared D2D factory, bg caches, private fonts, GDI+, and window classes before DLL unmap!
    ReleaseSharedD2dAndBgCaches();
    ShutdownCustomFonts();
    ShutdownGdiplus();
    HINSTANCE hInst = ModuleInstance();
    UnregisterClass(kWindowClass, hInst);
    UnregisterClassW(kTrayMenuHostCls, hInst);
    UnregisterClassW(L"MacDockSnipToastWnd", hInst);
    UnregisterClassW(L"MacDockPinnedSnipWnd", hInst);
    UnregisterClassW(L"MacDockRegionSnipWnd", hInst);
    UnregisterClassW(L"MacDockClockAlertWnd", hInst);
    UnregisterClassW(L"MacDockSpotEvReply", hInst);
    UnregisterClassW(L"MacDockClipDragGhost", hInst);

    // Waits for the tray to take the stock height while the hooks are still in,
    // as it may do so after this message is handled.
    if (g_taskbarHeight > 0) {
        g_taskbarHeight = 0;
        g_size.iconLoadSize = 0;
        g_trayResized = false;
        ApplyTaskbarHeight();
        for (int i = 0; i < 40 && !g_trayResized; i++) Sleep(50);
        Wh_Log(L"Tray %s its height back", g_trayResized ? L"set" : L"didn't set");
    }
}

void Wh_ModUninit() {
    if (!g_isShellHost) MacGenie::Uninit();
}

// Minimal Windhawk Settings tab handler: right-click menu toggle, open window
// trigger, and emergency reset trigger.
void Wh_ModSettingsChanged() {
    if (g_isShellHost) {
        RefreshJumpViews();
        return;
    }
    if (g_isAppProcess) {
        MacGenie::EnsureSettingsFresh();
        return;
    }
    g_rightClickMenu = Wh_GetIntSetting(L"rightClickMenu") != 0;
    bool openNow = Wh_GetIntSetting(L"openSettingsNow") != 0;
    bool resetNow = Wh_GetIntSetting(L"resetSettings") != 0;

    if (resetNow && !g_lastResetSettingsFlag) {
        g_powerSaverOverride.store(-1, std::memory_order_relaxed);
        {
            std::lock_guard lock(g_cfgMutex);
            PopulateDefaultConfig(g_cfg);
            SaveConfigToFile(ConfigFilePath(), g_cfg);
        }
        ApplyLiveSettings();
        if (HWND h = SettingsUI::g_hwnd.load()) PostMessageW(h, WM_CLOSE, 0, 0);
    }
    g_lastResetSettingsFlag = resetNow;

    if (openNow != g_lastOpenSettingsFlag) {
        g_lastOpenSettingsFlag = openNow;
        OpenSettingsWindow();
    }
}