// ---- Adding and removing ----

void AddTrayDecor(wux::FrameworkElement const& row) {
    auto grid = row.try_as<wuxc::Panel>();
    if (!grid || !g_trayDecor) return;
    g_trayDecor->remove_if([](TrayDecor const& t) { return !t.grid.get(); });
    for (auto& t : *g_trayDecor) {
        if (t.grid.get() == grid) return;
    }

    auto& t = g_trayDecor->emplace_back();
    t.grid = winrt::make_weak(grid);
    t.frame = winrt::make_weak(
        wuxm::VisualTreeHelper::GetParent(grid).try_as<wux::FrameworkElement>());

    // Behind everything else in the tray.
    t.layer = wuxc::Canvas();
    t.layer.IsHitTestVisible(false);
    wuxc::Canvas::SetZIndex(t.layer, -1000);
    if (auto g = grid.try_as<wuxc::Grid>()) {
        wuxc::Grid::SetRowSpan(t.layer, std::max(1, (int)g.RowDefinitions().Size()));
        wuxc::Grid::SetColumnSpan(t.layer, std::max(1, (int)g.ColumnDefinitions().Size()));
    }
    BuildSurface(t.surface);
    t.layer.Children().Append(t.surface.root);
    if (g_settings.trayShadow) {
        t.shadowHost = wuxc::Canvas();  // over the background, under the items
        t.shadowHost.IsHitTestVisible(false);
        t.layer.Children().Append(t.shadowHost);
    }
    grid.Children().Append(t.layer);
    ApplyTrayLook(t);  // shaped once it's placed, as the layout updates
    t.layoutUpdated = t.layer.LayoutUpdated(
        winrt::auto_revoke, [weak = winrt::make_weak(t.layer)](auto&&, auto&&) {
            if (!g_trayDecor) return;
            for (auto& t : *g_trayDecor) {
                auto grid = t.grid.get();
                if (t.layer == weak.get() && grid) {
                    Try([&] { PlaceTraySurface(t, grid); }, L"Tray layer");
                }
            }
        });
    Wh_Log(L"Tray background added (in a %s)", winrt::get_class_name(grid).c_str());
}

// Everything added to the trays taken out. `final` once unloading; otherwise
// they're added again as the trays are next found.
void RemoveTrayDecor(bool final) {
    if (final) RestoreSuppressedTrayTooltips();
    if (!g_trayDecor) return;
    for (auto& t : *g_trayDecor) {
        t.layoutUpdated.revoke();
        RemoveSurfaceBlur(t.surface);
        RemoveTrayShadows(t);
        auto grid = t.grid.get();
        if (!grid) continue;
        uint32_t index;
        if (t.layer) Try([&] {
            if (grid.Children().IndexOf(t.layer, index)) grid.Children().RemoveAt(index);
        });
    }
    if (final) g_trayDecor.reset();
    else g_trayDecor->clear();
    {
        std::lock_guard lock(g_trayScreenRectsMutex);
        g_trayScreenRects.clear();
    }
}

// The system tray is elsewhere in the same tree as `frame`.
void ScanTray(wux::FrameworkElement const& frame) {
    auto root = frame.XamlRoot();
    auto content = root ? root.Content() : nullptr;
    if (!content) return;
    ForEachDescendant(content, 10, [](wux::FrameworkElement const& el) {
        auto type = winrt::get_class_name(el);
        if (type == L"Taskbar.TaskbarFrame") return false;
        if (type != L"SystemTray.SystemTrayFrame") return true;
        FixTrayFrame(el);
        ForEachDescendant(el, 1, [](wux::FrameworkElement const& child) {
            if (child.Name() == L"SystemTrayFrameGrid") {
                FixTrayRow(child);
                Try([&] { AddTrayDecor(child); }, L"Tray background");
            }
            return false;
        });
        return false;
    });
}

void ScanTaskbars() {
    if (!g_settings.dockEnabled) return;
    std::erase_if(g_frames, [](auto& f) { return !f.get(); });
    g_buttons->remove_if([](Button const& b) { return !b.element.get(); });
    g_overrides->remove_if([](Override const& o) { return !o.element.get(); });
    ForgetGoneIndicators();

    auto isNativeOverflowBtn = [](wux::FrameworkElement const& el) -> bool {
        auto cls = winrt::get_class_name(el);
        auto name = el.Name();
        auto aid = wux::Automation::AutomationProperties::GetAutomationId(el);
        std::wstring_view cv(cls), nv(name), av(aid);
        return cv.find(L"Overflow") != std::wstring_view::npos ||
               nv.find(L"Overflow") != std::wstring_view::npos ||
               av.find(L"Overflow") != std::wstring_view::npos;
    };

    for (auto& f : g_frames) {
        auto frame = f.get();
        if (!frame) continue;
        ForEachDescendant(frame, 12, [&](wux::FrameworkElement const& el) {
            auto type = winrt::get_class_name(el);
            if (isNativeOverflowBtn(el)) {
                if (g_settings.fullDockBehavior == FullDockBehavior::Shrink) {
                    HideHighlight(el);
                } else {
                    // Keep Windows' overflow button clean and prevent its ellipsis dots
                    // from scaling into giant white circles or spawning stray highlights.
                    ForEachDescendant(el, 5, [](wux::FrameworkElement const& child) {
                        auto cn = child.Name();
                        if ((cn == L"BackgroundElement" || cn == L"MultiWindowElement") &&
                            child.try_as<wuxc::Border>()) {
                            HideHighlight(child);
                        }
                        return true;
                    });
                }
                return false;
            }
            if (type == L"Taskbar.TaskListButton" || type == L"Taskbar.ExperienceToggleButton") {
                ProcessButton(el);
                return false;
            }
            if (type == L"Taskbar.TaskbarBackground") {
                HideBackground(el);
                return false;
            }
            // Hide Windows' native full-height overflow/taskbar separator lines (our own
            // dock dividers have empty Name() so they are never touched).
            auto nm = el.Name();
            if (!nm.empty()) {
                std::wstring_view nv(nm);
                if (nv.find(L"Separator") != std::wstring_view::npos ||
                    nv.find(L"OverflowDivider") != std::wstring_view::npos) {
                    HideHighlight(el);
                    return false;
                }
            }
            return true;
        });
        ScanTray(frame);
    }
}

// =============================================================================
// LIQUID GLASS: DOCKS AND TRAYS
// =============================================================================
// Which backgrounds get the glass, and when: each dock, and each tray while
// "Match Dock Style" is on (the rest is in LIQUID GLASS). A tray keeps its own
// brightness limit, which suits the text on it. It slides in and out by its hot
// corner with the glass it last drew, right once it's in place.

// The taskbar window the tray in `root` is in: its dock's.
HWND TrayWindow(wux::XamlRoot const& root) {
    if (!g_plates) return nullptr;
    for (auto& p : *g_plates) {
        auto panel = p.panel.get();
        if (panel && panel.XamlRoot() == root) return PlateWindow(p);
    }
    return nullptr;
}

// Where `t`'s background is on screen, at rest (not slid away). False while it
// can't have the glass.
bool TraySpot(TrayDecor& t, GlassSpot& spot) {
    auto grid = t.grid.get();
    auto& r = t.surfaceRect;
    auto& background = t.surface.root;
    if (!TrayGlassWanted() || !grid || !t.layer || !background ||
        background.Visibility() != Visibility::Visible || r.Width <= 0 || r.Height <= 0) {
        return false;
    }
    auto root = grid.XamlRoot();
    auto content = root ? root.Content() : nullptr;
    HWND window = content ? TrayWindow(root) : nullptr;
    RECT screen;
    if (!window || !GetWindowRect(window, &screen)) return false;
    float k = (float)root.RasterizationScale();
    auto at = t.layer.TransformToVisual(content).TransformPoint({r.X, r.Y});
    spot.window = window;
    spot.x = screen.left + at.X * k;
    spot.y = screen.top + at.Y * k;
    spot.w = r.Width * k;
    spot.h = r.Height * k;
    spot.k = k;
    spot.radius = SquircleRadius(spot.w, spot.h, TrayCornerRadius(r.Height) * k);
    spot.tone = TrayTone(t);  // as ApplyTrayLook
    spot.params = EffectiveTrayGlass();
    return true;
}

// `t`'s glass let go, and with `blur`, the frosted blur back if it was shown.
void ReleaseTrayGlass(TrayDecor& t, bool blur) {
    if (ForgetGlass(t.surface, t.glass) && blur && !g_unloading) {
        Try([&] { ApplyTrayLook(t); }, L"Frosted glass");
    }
}

void RefreshSwitcherSurfaces();

void ReleaseAllGlass(bool blur) {
    if (g_plates) {
        for (auto& p : *g_plates) ReleaseGlass(p, blur);
    }
    if (g_trayDecor) {
        for (auto& t : *g_trayDecor) ReleaseTrayGlass(t, blur);
    }
    if (blur && !g_unloading) Try(RefreshSwitcherSurfaces);
}

void MarkAllGlassDirty() {
    if (g_plates) {
        for (auto& p : *g_plates) p.glass.dirty = true;
    }
    if (g_trayDecor) {
        for (auto& t : *g_trayDecor) t.glass.dirty = true;
    }
}

// ---- On and off ----

// Liquid Glass off: the blur back, the captures stopped, and the taskbars back
// in screenshots.
void GlassShutdown() {
    if (HWND w = g_modWindow) KillTimer(w, kGlassTimer);
    g_glassTickInterval = 0;
    g_glassWatching = false;
    g_glassUnseenSince = 0;
    ReleaseAllGlass(true);
    {
        std::lock_guard guard(g_glassSharedMutex);
        g_captures.clear();  // their threads told to stop
        g_glassDevice = GlassDevice{};
    }
    if (g_unloading) JoinWorkers();
    else ReapWorkers();
    g_glassFrozen = false;
    if (g_glassActive.exchange(false)) {
        SetCaptureExcluded(false);
        Wh_Log(L"Liquid Glass off: frosted glass, and the taskbar shows in screenshots");
    }
}

// Something failed: everything's let go and made again in a moment, unless it
// keeps failing.
void GlassFailed() {
    if (++g_glassFailures >= kGlassMaxFailures) {
        g_glassFailed = true;
        Wh_Log(L"Liquid Glass failed %d times: off until the settings are next saved",
               g_glassFailures);
        return GlassShutdown();
    }
    ReleaseAllGlass(true);
    {
        std::lock_guard guard(g_glassSharedMutex);
        g_captures.clear();
        g_glassDevice = GlassDevice{};
    }
    g_glassRetryAt = GetTickCount64() + kCaptureRetryMs;
}

// On or off, as the settings and the emergency stop say. Its hotkeys are only
// taken once it's been turned on.
void UpdateGlass() {
    // The shortcuts are taken from every other program, so only while Liquid Glass is active anywhere.
    if (TaskbarGlassWanted() || AnyOverlayUsesLiquidGlass()) StartHotkeys();
    else StopHotkeys();
    if (!GlassWanted()) return GlassShutdown();
    if (!EnsureModWindow()) return;
    if (HWND sh = g_settingsLiveHwnd.load(); sh && IsWindow(sh)) {
        PostMessageW(sh, kSettingsReleaseDuplMsg, 0, 0);
    }
    if (!g_glassActive) {
        g_glassActive = true;
        g_glassExcludedAt = GetTickCount64();
        if (!g_glassFrozen) SetCaptureExcluded(true);
        Wh_Log(L"Liquid Glass on (dock=%d, tray=%d, overlays=%d) — Win+Ctrl+Shift+G freezes; K stops",
               DockGlassWanted() ? 1 : 0, TrayGlassWanted() ? 1 : 0,
               AnyOverlayUsesLiquidGlass() ? 1 : 0);
    } else {
        if (!TaskbarGlassWanted() || g_settings.dockShowInScreenshots || g_glassFrozen) {
            ForEachTaskbarWindow([](HWND tb, bool) { SetWindowDisplayAffinity(tb, WDA_NONE); });
        } else {
            SetCaptureExcluded(true);
        }
        if (!DockGlassWanted() && g_plates) {
            for (auto& p : *g_plates) ReleaseGlass(p, true);
        }
        if (!TrayGlassWanted() && g_trayDecor) {
            for (auto& t : *g_trayDecor) ReleaseTrayGlass(t, true);
        }
    }
    SetGlassTimer(kGlassTickMs);
}

bool DocksShown() { return DockGlassWanted() && g_plates && !DockFullyHidden(); }
bool TraysShown() {
    return TrayGlassWanted() && g_trayDecor && TrayShown();
}

// The captures looked after, and the glass drawn again wherever it moved or
// there's a new picture behind it: on a timer, and as soon as a capture's
// thread has a new picture (kGlassFrameMessage). A dock slid away or a tray
// slid out keeps what it last drew, to come back with.
void GlassTick() {
    if (!GlassWanted()) return GlassShutdown();
    ReapWorkers();
    bool overlaysNeed = AnyOverlayUsesLiquidGlass();
    bool settingsNeed = g_settingsNeedFullCapture.load();
    g_glassWatching = DocksShown() || TraysShown() || overlaysNeed || settingsNeed;
    if (!g_glassWatching) {  // nothing to bend; it catches up after
        // A while out of sight (auto-hide, a fullscreen game), the screens are
        // let go. The last pictures are kept, to come back with.
        ULONGLONG now = GetTickCount64();
        if (!g_glassUnseenSince) g_glassUnseenSince = now;
        if (now - g_glassUnseenSince >= kGlassUnseenMs) {
            std::lock_guard guard(g_glassSharedMutex);
            for (auto& c : g_captures) c.worker.Stop();
        }
        return;
    }
    g_glassUnseenSince = 0;
    struct Job {
        Surface* surface;
        GlassPlate* glass;
        GlassSpot spot;
        GlassCapture* capture;
    };
    bool failed = false;
    try {
        ULONGLONG now = GetTickCount64();
        {
            std::lock_guard guard(g_glassSharedMutex);
            for (auto& c : g_captures) c.used = false;
        }
        std::vector<Job> jobs;
        if (DocksShown()) {
            for (auto& p : *g_plates) {
                Job job{&p.surface, &p.glass};
                if (PlateSpot(p, job.spot)) job.capture = CaptureFor(job.spot.window, p.glass, now);
                if (job.capture) jobs.push_back(job);
                else if (p.surface.glassShown) ReleaseGlass(p, true);
            }
        }
        if (TraysShown()) {
            for (auto& t : *g_trayDecor) {
                Job job{&t.surface, &t.glass};
                if (TraySpot(t, job.spot)) job.capture = CaptureFor(job.spot.window, t.glass, now);
                if (job.capture) jobs.push_back(job);
                else if (t.surface.glassShown) ReleaseTrayGlass(t, true);
            }
        }
        // Keep full-monitor captures warm whenever any overlay (Alt+Tab, Task View, Hover Previews,
        // or Menus) uses Liquid Glass — even while the dock itself is auto-hidden or in Task View!
        if (overlaysNeed || settingsNeed) {
            bool excludeTaskbar = TaskbarGlassWanted();
            struct MonEnum {
                bool excludeTaskbar;
                ULONGLONG now;
            } me{excludeTaskbar, now};
            EnumDisplayMonitors(
                nullptr, nullptr,
                [](HMONITOR mon, HDC, LPRECT, LPARAM l) -> BOOL {
                    auto const& m = *(MonEnum const*)l;
                    HWND tb = m.excludeTaskbar ? TaskbarOnMonitor(mon) : nullptr;
                    CaptureForMonitor(mon, tb, m.now);
                    return TRUE;
                },
                (LPARAM)&me);
        }
        {
            std::lock_guard guard(g_glassSharedMutex);
            g_captures.remove_if([](GlassCapture const& c) { return !c.used; });
            if (!g_glassFrozen) {
                for (auto& c : g_captures) TakeStrip(c);
            }
        }
        for (auto& job : jobs) {
            if (!job.capture->strip) continue;  // its first picture's still to come
            if (!DrawGlassSafely(*job.surface, *job.glass, job.spot, *job.capture)) {
                failed = true;
                break;
            }
        }
        void UpdateSwitcherGlassOnThread();
        Try(UpdateSwitcherGlassOnThread, L"Overlay Liquid Glass");
    } catch (...) {
        Wh_Log(L"Liquid Glass failed (0x%08X): frosted glass for now", winrt::to_hresult());
        failed = true;
    }
    if (failed) return GlassFailed();
}

// While the dock moves (magnifying, sliding), its glass is redrawn where it is
// now, from the newest picture. From the frame loop.
void FollowGlass() {
    if (!g_glassActive || !DocksShown()) return;
    if (!g_glassWatching.exchange(true)) RequestGlassTick();  // coming back: captures restarted
    try {
        for (auto& p : *g_plates) {
            GlassSpot spot;
            if (!p.surface.glassShown || !PlateSpot(p, spot)) continue;
            SharedStripSnap snap;
            if (CopySharedGlassStrip(p.glass.monitor, snap) && snap.strip) {
                try {
                    DrawGlassFromStrip(p.surface, p.glass, spot, snap.strip.get(), snap.stripRect,
                                       snap.screen, snap.frame, nullptr);
                } catch (...) {
                    Wh_Log(L"Liquid Glass: drawing failed (0x%08X): frosted glass for now",
                           winrt::to_hresult());
                    return GlassFailed();
                }
            }
        }
    } catch (...) {
        Wh_Log(L"Liquid Glass failed (0x%08X): frosted glass for now", winrt::to_hresult());
        GlassFailed();
    }
}

// The tray's about to slide in, carrying its glass: drawn first, from a fresh
// picture of the screen.
void GlassTrayRevealed() {
    if (!g_glassActive || !TraysShown()) return;
    for (auto& t : *g_trayDecor) t.glass.dirty = true;
    GlassTick();
}

// Win+Ctrl+Shift+G. Frozen, the glass keeps bending the last picture of the
// screen (still right as the dock moves over it) and the taskbar shows in
// screenshots. Thawed, the capture starts again once it's out of them.
void SyncSettingsWindowGlassFreeze(bool frozen);

void ToggleGlassFrozen() {
    if (!g_glassActive) {
        SyncSettingsWindowGlassFreeze(!g_glassFrozen);
        return;
    }
    g_glassFrozen = !g_glassFrozen;
    if (g_glassFrozen) {
        {
            std::lock_guard guard(g_glassSharedMutex);
            for (auto& c : g_captures) c.worker.Stop();  // its pictures would hold the taskbar
        }
        SetCaptureExcluded(false);
        Wh_Log(L"Liquid Glass frozen: the taskbar shows in screenshots");
    } else {
        SetCaptureExcluded(true);
        g_glassExcludedAt = GetTickCount64();
        MarkAllGlassDirty();
        Wh_Log(L"Liquid Glass thawed: following the screen again");
    }
    SyncSettingsWindowGlassFreeze(g_glassFrozen);
    MessageBeep(MB_OK);
}

// =============================================================================
// POINTER
// =============================================================================

// Over the dock means within the plate's width, gaps included. `pointIn` gives
// the pointer in an element's coordinates.
template <typename F>
void OnDockPointer(Plate* plate, F pointIn) {
    wux::UIElement row{nullptr};
    bool inSpan = false, over = false;
    float panelX = 0, panelY = 0;
    if (plate && plate->width > 0 && plate->surface.root.Visibility() == Visibility::Visible) {
        row = plate->row.get();
        auto panel = plate->panel.get();
        if (row && panel) {
            // Never less than unmagnified, so a shrinking edge doesn't regrow
            // under a still pointer. Above the dock counts only while magnifying.
            auto point = pointIn(panel);
            panelX = point.X;
            panelY = point.Y;
            inSpan = point.X >= std::min(plate->left, plate->baseLeft) &&
                     point.X <= std::max(plate->left + plate->width,
                                         plate->baseLeft + plate->baseWidth);
            over = inSpan &&
                   (point.Y >= plate->top || (g_pointerOver && g_rowParent.get() == row));
        }
    }
    if (DockHidden()) {
        if (inSpan && !DockFullyHidden() && !g_dockDismissing &&
            GetTickCount64() >= g_dockHideUntil) {
            RevealDock(true);  // back over it as it slides away
        }
        return;
    }
    if (!over) {
        g_labelSuppressed = false;
        if (g_pointerOver) {
            g_pointerOver = false;
            StartFrames();
        }
        return;
    }
    if (g_rowParent.get() != row) BuildRow(row);
    g_pointerX = pointIn(row).X;
    g_pointerPanelX = panelX;
    g_pointerPanelY = panelY;
    g_pointerOver = true;
    StartFrames();
}

void OnTaskbarPointerMoved(wux::FrameworkElement const& frame,
                           wuxi::PointerRoutedEventArgs const& e) {
    CheckDragging();
    NoteTaskbarFrame(frame);
    for (auto& p : *g_plates) {
        if (p.frame.get() != frame) continue;
        NoteGlassWindow(p);  // the pointer's screen is the plate's
        return OnDockPointer(&p, [&](wux::UIElement const& el) {
            return e.GetCurrentPoint(el).Position();
        });
    }
    OnDockPointer(nullptr, [](wux::UIElement const&) { return wf::Point{}; });
}

// While the Recycle Bin's menu is open, from the cursor's position on screen,
// over the taskbar the menu was opened on.
bool FollowPointerUnderTrashMenu() {
    static HWND taskbar = nullptr;
    auto trash = g_trashMenuFor.get();
    if (!trash) {
        taskbar = nullptr;
        return false;
    }
    for (auto& p : *g_plates) {
        if (p.trash != trash) continue;
        auto panel = p.panel.get();
        auto root = panel ? panel.XamlRoot() : nullptr;
        auto content = root ? root.Content() : nullptr;
        POINT cursor;
        RECT window;
        if (!content || !GetCursorPos(&cursor)) return true;
        if (!taskbar) {
            HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
            ForEachTaskbarWindow([&](HWND tb, bool) {
                if (!taskbar && MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST) == monitor) {
                    taskbar = tb;
                }
            });
        }
        if (!taskbar || !GetWindowRect(taskbar, &window) || !PtInRect(&window, cursor)) {
            if (g_pointerOver) OnTaskbarPointerExited();
            return true;
        }
        float scale = (float)root.RasterizationScale();
        wf::Point at{(cursor.x - window.left) / scale, (cursor.y - window.top) / scale};
        OnDockPointer(&p, [&](wux::UIElement const& el) {
            return content.TransformToVisual(el).TransformPoint(at);
        });
        return true;
    }
    return false;
}

void OnTaskbarPointerExited() {
    if (g_extraDrag.active || g_extraDrag.holdingPostDrop) return;
    // Ignore transient PointerExited events triggered when gliding across divider
    // hit-zones or between the app row and the Recycle Bin while still over the dock.
    if (g_pointerOver && !g_dragging && !g_unloading && !DockHidden()) {
        POINT cur{};
        if (GetCursorPos(&cur)) {
            if (Plate* plate = GetRowPlate(g_rowParent.get())) {
                if (auto panel = plate->panel.get()) {
                    if (auto root = panel.XamlRoot()) {
                        if (auto content = root.Content()) {
                            HWND tb = PlateWindow(*plate);
                            HWND under = WindowFromPoint(cur);
                            HWND underRoot = under ? GetAncestor(under, GA_ROOT) : nullptr;
                            RECT tbRect{};
                            if (tb && underRoot == tb && GetWindowRect(tb, &tbRect) &&
                                PtInRect(&tbRect, cur)) {
                                float k = (float)root.RasterizationScale();
                                auto orig = panel.TransformToVisual(content).TransformPoint({0, 0});
                                float px = (cur.x - tbRect.left) / k - orig.X;
                                float py = (cur.y - tbRect.top) / k - orig.Y;
                                float minX = std::min(plate->left, plate->baseLeft);
                                float maxX = std::max(plate->left + plate->width,
                                                      plate->baseLeft + plate->baseWidth);
                                if (px >= minX && px <= maxX && py >= 0) {
                                    StartFrames();
                                    return;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    g_pointerOver = false;
    g_labelSuppressed = false;
    StartFrames();
}

// =============================================================================
// RESET
// =============================================================================

void RemoveAppBars();
void ClipTaskbars();

// Restores the stock Windows 11 taskbar live when Enable macOS Dock is turned off,
// while keeping the mod window, hooks, Volume/Brightness HUD, and Settings window alive.
void SuspendDockOnTaskbarThread() {
    StopFrames();
    WatchWindows(false);
    WatchTaskView(false);
    Try(DestroyLabel);
    Try(UnhookDockContextMenus);
    Try([] { RemovePlates(false); });
    Try(StopTrash);
    ClearFolderStackIconCache();
    g_folderStackFlyoutOpen = false;
    g_folderStackMenuFor = nullptr;
    ClearLiveWidgetSources();
    g_liveWidgetMenuOpen = false;
    g_liveWidgetMenuFor = nullptr;
    if (HWND mw = g_modWindow.load()) KillTimer(mw, kLiveWidgetTimer);
    if (g_buttons) {
        for (auto& b : *g_buttons) {
            auto el = b.element.get();
            if (!el) continue;
            Try([&] {
                ReleaseButton(b);
                SetScale(el, 1.0f);
                wuxh::ElementCompositionPreview::SetIsTranslationEnabled(el, false);
            });
        }
        g_buttons->clear();
    }
    if (g_trayFrames) {
        for (auto& t : *g_trayFrames) {
            t.sizeChanged.revoke();
            auto el = t.element.get();
            if (el && t.corner) Try([&] { ResetTraySlide(el); });
        }
        g_trayFrames->clear();
    }
    Try([] { RemoveTrayDecor(true); });
    Try(RemoveStartIcons);
    Try(ReleaseStillIcons);
    Try(UndimDragged);
    Try(StopSettlingIcons);
    RestoreIndicators();
    RestoreOverrides();
    RemoveAppBars();
    ClipTaskbars();
    CancelSquircleRenders();
    g_iconSwaps.clear();
    g_squircleCache.clear();
    g_row.clear();
    g_rowParent = nullptr;
    g_pointerOver = false;
    g_dockExpanded = false;
    g_dockRevealed = false;
    g_dockDismissing = false;
    g_trayRevealed = false;
    g_windowMaximized = false;
    g_maxGrowth = g_lastGrowth = g_growLeftEase = 0;
    g_fullDockScale = 1.0f;
    Try(UpdateGlass, L"Liquid Glass");
    Try(PublishDockHitRects);
}

void ResetAll() {
    StopFrames();
    Try(GlassShutdown);  // the taskbar back in screenshots
    WatchWindows(false);
    WatchTaskView(false);
    SyncMenuSelectionFade(false);
    Try(DestroyLabel);
    Try(UnhookDockContextMenus);
    Try(UnhookDockWheel);
    Try([] { RemovePlates(false); });
    {
        std::lock_guard lock(g_d2dMutex);
        g_d2d = nullptr;
    }
    Try(StopTrash);
    ClearFolderStackIconCache();
    g_folderStackFlyoutOpen = false;
    g_folderStackMenuFor = nullptr;
    ClearLiveWidgetSources();
    g_liveWidgetMenuOpen = false;
    g_liveWidgetMenuFor = nullptr;
    if (HWND mw = g_modWindow.load()) KillTimer(mw, kLiveWidgetTimer);
    for (auto& b : *g_buttons) {
        auto el = b.element.get();
        if (!el) continue;
        Try([&] {
            ReleaseButton(b);
            SetScale(el, 1.0f);
            wuxh::ElementCompositionPreview::SetIsTranslationEnabled(el, false);
        });
    }
    if (g_trayFrames) {
        for (auto& t : *g_trayFrames) {
            t.sizeChanged.revoke();
            auto el = t.element.get();
            if (el && t.corner) Try([&] { ResetTraySlide(el); });
        }
    }
    Try([] { RemoveTrayDecor(true); });
    Try(RemoveStartIcons);
    Try(ReleaseStillIcons);
    Try(UndimDragged);
    Try(StopSettlingIcons);
    RestoreIndicators();
    RestoreOverrides();
    RemoveAppBars();
    ClipTaskbars();  // unclipped, as g_unloading is set
    if (HWND w = g_modWindow.exchange(nullptr)) DestroyWindow(w);

    g_finderIconSource.reset();
    g_iconPackSources.clear();
    {
        std::lock_guard lock(g_iconPackMutex);
        g_iconPackExact.clear();
        g_iconPackNorm.clear();
        g_iconPackDarkExact.clear();
        g_iconPackDarkNorm.clear();
        g_iconPackAliasMap.clear();
    }
    CancelSquircleRenders();
    g_iconSwaps.clear();
    g_squircleCache.clear();
    g_row.clear();
    g_rowParent = nullptr;
    g_frames.clear();
    g_trayFrames.reset();
    // Last, as everything above reads them, and nothing does after.
    g_buttons.reset();
    g_plates.reset();
    g_indicators.reset();
    g_overrides.reset();
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/08_explorer_hooks_and_overlays.hpp
// Purpose: Taskbar element/height/icon/preview hooks, Alt+Tab & Task View frosted/Liquid Glass styling, ShellExperienceHost Jump Lists, maximized window hooks, and hook install.
// <<< MODULE_HEADER_END
namespace MacGenie {
bool HandleShowWindow(HWND hWnd, int nCmdShow, BOOL(WINAPI* orig)(HWND, int), BOOL& outRes);
bool HandleSetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy,
                        UINT uFlags, BOOL(WINAPI* orig)(HWND, HWND, int, int, int, int, UINT),
                        BOOL& outRes);
}  // namespace MacGenie
// =============================================================================
// HOOKS: TASKBAR ELEMENTS
// =============================================================================

using VoidMethod_t = void(WINAPI*)(void* pThis);
using GetDouble_t = double(WINAPI*)(void* pThis);
using SetDouble_t = void(WINAPI*)(void* pThis, double value);

// In a hook on a taskbar element's method, the element is the interface at
// pThis + 3 pointers (as in "Taskbar Labels").
wux::FrameworkElement ElementFromThis(void* pThis) {
    winrt::Windows::Foundation::IUnknown unknown;
    winrt::copy_from_abi(unknown, (void**)pThis + 3);
    return unknown.try_as<wux::FrameworkElement>();
}

// An app button updated itself: the dock's changes go in before it's drawn.
void OnTaskListButtonUpdated(void* pThis) {
    if (g_unloading) return;
    Try([&] {
        if (auto button = ElementFromThis(pThis)) {
            NoteTaskbarFrame(FindTaskbarFrame(button));
            if (!g_settings.dockEnabled) return;
            ProcessButton(button);
            if (Button* b = FindButton(button)) b->impl = pThis;
            HoldIconsAWhile();  // as its state changes, Windows may bounce its icon
        }
    }, L"Button update");
}

// ---- Pointer (as in "Taskbar Dock Animation") ----

using TaskbarFrame_OnPointer_t = int(WINAPI*)(void* pThis, void* pArgs);

wux::FrameworkElement TaskbarFrameFromThis(void* pThis) {
    wux::FrameworkElement element{nullptr};
    ((::IUnknown*)pThis)->QueryInterface(winrt::guid_of<wux::FrameworkElement>(),
                                         winrt::put_abi(element));
    if (!element || winrt::get_class_name(element) != L"Taskbar.TaskbarFrame") return nullptr;
    return element;
}

TaskbarFrame_OnPointer_t TaskbarFrame_OnPointerMoved_Original;
int WINAPI TaskbarFrame_OnPointerMoved_Hook(void* pThis, void* pArgs) {
    int result = TaskbarFrame_OnPointerMoved_Original(pThis, pArgs);
    if (g_unloading) return result;
    Try([&] {
        if (auto frame = TaskbarFrameFromThis(pThis)) {
            if (!g_settings.dockEnabled) {
                NoteTaskbarFrame(frame);
                return;
            }
            wuxi::PointerRoutedEventArgs args{nullptr};
            ((::IUnknown*)pArgs)->QueryInterface(winrt::guid_of<wuxi::PointerRoutedEventArgs>(),
                                                 winrt::put_abi(args));
            if (args) OnTaskbarPointerMoved(frame, args);
        }
    });
    return result;
}

TaskbarFrame_OnPointer_t TaskbarFrame_OnPointerExited_Original;
int WINAPI TaskbarFrame_OnPointerExited_Hook(void* pThis, void* pArgs) {
    int result = TaskbarFrame_OnPointerExited_Original(pThis, pArgs);
    if (!g_unloading && g_settings.dockEnabled) Try([&] {
        if (TaskbarFrameFromThis(pThis)) OnTaskbarPointerExited();
    });
    return result;
}

// ---- Jump list placement (as in "Multirow taskbar for Windows 11") ----
// Centered on where the button is, not where layout put it (File Explorer), and
// as high as without the room left for the icons' bounce.

bool g_placingJumpList = false;
bool g_hasJumpListButton = false;
wf::Rect g_jumpListButton{};  // in its taskbar's XAML content
std::atomic<ULONGLONG> g_lastRightClickTick = 0;

template <typename F>
void OpenJumpListFor(wux::UIElement const& sender, F original) {
    g_lastRightClickTick.store(GetTickCount64(), std::memory_order_relaxed);
    if (!g_settings.dockEnabled) {
        original();
        if (!g_unloading) {
            void SchedulePopupPolish();
            SchedulePopupPolish();
        }
        return;
    }
    SuppressLabel();
    g_hasJumpListButton = false;
    if (!g_unloading) Try([&] {
        auto button = sender.try_as<wux::FrameworkElement>();
        auto root = button ? button.XamlRoot() : nullptr;
        auto content = root ? root.Content() : nullptr;
        if (content && FindButton(button)) {
            g_jumpListButton = button.TransformToVisual(content).TransformBounds(
                {0, 0, (float)button.ActualWidth(), (float)button.ActualHeight()});
            g_hasJumpListButton = true;
        }
    });
    original();
    g_hasJumpListButton = false;
    if (!g_unloading) {
        void SchedulePopupPolish();
        SchedulePopupPolish();
    }
}

using TaskbarResources_OnTaskListButtonContextRequested_t =
    void(WINAPI*)(void* pThis, wux::UIElement const& sender, void* args);
TaskbarResources_OnTaskListButtonContextRequested_t
    TaskbarResources_OnTaskListButtonContextRequested_Original;
void WINAPI TaskbarResources_OnTaskListButtonContextRequested_Hook(
    void* pThis, wux::UIElement const& sender, void* args) {
    OpenJumpListFor(sender, [&] {
        TaskbarResources_OnTaskListButtonContextRequested_Original(pThis, sender, args);
    });
}

// The same, on builds that skip the one above.
using TaskListButtonHandlers_HandleContextRequested_t =
    void(WINAPI*)(wux::UIElement const& sender, void* args);
TaskListButtonHandlers_HandleContextRequested_t
    TaskListButtonHandlers_HandleContextRequested_Original;
void WINAPI TaskListButtonHandlers_HandleContextRequested_Hook(wux::UIElement const& sender,
                                                              void* args) {
    OpenJumpListFor(sender, [&] {
        TaskListButtonHandlers_HandleContextRequested_Original(sender, args);
    });
}

using CTaskListWnd_ComputeJumpViewPosition_t =
    HRESULT(WINAPI*)(void* pThis, void* taskBtnGroup, int param2, wf::Point* point,
                     wux::HorizontalAlignment* horizontal, wux::VerticalAlignment* vertical);
CTaskListWnd_ComputeJumpViewPosition_t CTaskListWnd_ComputeJumpViewPosition_Original;
HRESULT WINAPI CTaskListWnd_ComputeJumpViewPosition_Hook(void* pThis, void* taskBtnGroup,
                                                         int param2, wf::Point* point,
                                                         wux::HorizontalAlignment* horizontal,
                                                         wux::VerticalAlignment* vertical) {
    g_lastRightClickTick.store(GetTickCount64(), std::memory_order_relaxed);
    g_placingJumpList = true;
    HRESULT hr = CTaskListWnd_ComputeJumpViewPosition_Original(pThis, taskBtnGroup, param2,
                                                               point, horizontal, vertical);
    g_placingJumpList = false;
    return hr;
}

using ToRawPixelsInDesktopCoordinates_t = RECT(WINAPI*)(wf::Rect const& rect, UINT dpi,
                                                         HWND hWnd);
ToRawPixelsInDesktopCoordinates_t ToRawPixelsInDesktopCoordinates_Original;
RECT WINAPI ToRawPixelsInDesktopCoordinates_Hook(wf::Rect const& rect, UINT dpi, HWND hWnd) {
    if (!g_settings.dockEnabled || !g_placingJumpList || !g_hasJumpListButton || g_unloading) {
        return ToRawPixelsInDesktopCoordinates_Original(rect, dpi, hWnd);
    }
    if (g_jumpListButton.Width <= 1.0f || rect.Height <= 1.0f) {
        return ToRawPixelsInDesktopCoordinates_Original(rect, dpi, hWnd);
    }
    wf::Rect moved = rect;
    moved.X = g_jumpListButton.X;
    moved.Width = g_jumpListButton.Width;
    float maxRoom = std::max(0.0f, moved.Height - 16.0f);
    float room = std::min(g_size.bounceRoom, maxRoom);
    moved.Y += room;
    moved.Height -= room;
    return ToRawPixelsInDesktopCoordinates_Original(moved, dpi, hWnd);
}

// ---- Dragging (as in "Multirow taskbar for Windows 11") ----
// While File Explorer is kept first, its drag never starts. Other apps go no
// further than the first and last spots they can take, where they'd land if
// dropped there, so nothing jumps on release. Points are in the button row's
// coordinates.

winrt::weak_ref<wux::FrameworkElement> g_blockedDrag;
float g_dragMinX = 0, g_dragMaxX = 0;
bool g_dragLimited = false;

// The pointer's range that keeps the dragged icon within those spots: the icons
// of the first app (the second, after a File Explorer kept first) and the last,
// as they are when the drag starts.
void LimitDrag(wux::FrameworkElement const& button, wf::Point start) {
    g_dragLimited = false;
    auto row = wuxm::VisualTreeHelper::GetParent(button).try_as<wux::UIElement>();
    if (!row) return;
    std::vector<Icon> apps;
    const Icon* dragged = nullptr;
    auto icons = GetIcons(row);
    for (auto& icon : icons) {
        if (IsAppButton(icon.element)) apps.push_back(icon);
    }
    std::sort(apps.begin(), apps.end(), [](Icon const& a, Icon const& b) { return a.left < b.left; });
    for (auto& icon : apps) {
        if (icon.element == button) dragged = &icon;
    }
    if (apps.size() < 2 || !dragged) return;
    auto iconLeft = [](Icon const& i) { return i.left + (i.width - g_size.icon) / 2; };
    bool pastExplorer = g_settings.explorerFirst && IsFileExplorer(apps[0].element);
    g_dragMinX = start.X + iconLeft(apps[pastExplorer ? 1 : 0]) - iconLeft(*dragged);
    g_dragMaxX = start.X + iconLeft(apps.back()) - iconLeft(*dragged);
    g_dragLimited = g_dragMinX <= g_dragMaxX;
}

bool IsBlockedDrag(void* pThis) {
    bool blocked = false;
    Try([&] {
        auto button = g_blockedDrag.get();
        blocked = button && ElementFromThis(pThis) == button;
    });
    return blocked;
}

using TaskListButton_DragPoint_t = void(WINAPI*)(void* pThis, wf::Point point);

TaskListButton_DragPoint_t TaskListButton_OnDragStartedGesture_Original;
void WINAPI TaskListButton_OnDragStartedGesture_Hook(void* pThis, wf::Point point) {
    if (!g_settings.dockEnabled) {
        TaskListButton_OnDragStartedGesture_Original(pThis, point);
        return;
    }
    bool explorer = false;
    if (!g_unloading) Try([&] {
        auto button = ElementFromThis(pThis);
        explorer = g_settings.explorerFirst && button && IsFileExplorer(button);
        if (explorer) g_blockedDrag = winrt::make_weak(button);
    });
    if (explorer) return;
    {
        struct DragStartGuard {
            bool& flag;
            DragStartGuard(bool& f) : flag(f) { flag = true; }
            ~DragStartGuard() { flag = false; }
        } guard(g_dragStarting);
        TaskListButton_OnDragStartedGesture_Original(pThis, point);
    }
    if (g_unloading) return;
    g_dragging = true;
    Try([&] {
        if (auto button = ElementFromThis(pThis)) {
            LimitDrag(button, point);
            DimDragged(button);
        }
        HideDots();
        StartFrames();
    }, L"Drag start");
}

TaskListButton_DragPoint_t TaskListButton_UpdateDrag_Original;
void WINAPI TaskListButton_UpdateDrag_Hook(void* pThis, wf::Point point) {
    if (IsBlockedDrag(pThis)) return;
    if (g_dragLimited && g_dragging && !g_unloading) {
        point.X = std::clamp(point.X, g_dragMinX, g_dragMaxX);
    }
    TaskListButton_UpdateDrag_Original(pThis, point);
    if (g_dragging && !g_unloading) Try(FlattenDragged);
}

VoidMethod_t TaskListButton_OnDragCompletedGesture_Original;
void WINAPI TaskListButton_OnDragCompletedGesture_Hook(void* pThis) {
    if (IsBlockedDrag(pThis)) {
        g_blockedDrag = nullptr;
        return;
    }
    TaskListButton_OnDragCompletedGesture_Original(pThis);
    if (!g_unloading) Try(EndDragging, L"Drag end");
}

// ---- File Explorer first ----
// Moved there for real by the taskbar's own drag, its drop aimed before every
// app. Again whenever an app's dropped before it. Given up after a few tries in
// a row, in case it ever goes wrong; the count starts over whenever File
// Explorer is found first, however it got there.

bool g_movingExplorer = false;
winrt::weak_ref<wux::FrameworkElement> g_explorerMoved;  // this time round
std::wstring UserValueName(PCWSTR name);

using TaskListDragOperation_GetDropPlaceholder_t =
    void*(WINAPI*)(void* pThis, void* result, void* itemBounds, UINT64 itemRange,
                   wf::Rect dragBounds, int rearrangeDirection, void* groupBoundsCalculator,
                   bool param7);
TaskListDragOperation_GetDropPlaceholder_t TaskListDragOperation_GetDropPlaceholder_Original;
void* WINAPI TaskListDragOperation_GetDropPlaceholder_Hook(void* pThis, void* result,
                                                           void* itemBounds, UINT64 itemRange,
                                                           wf::Rect dragBounds,
                                                           int rearrangeDirection,
                                                           void* groupBoundsCalculator,
                                                           bool param7) {
    // Left of the leftmost app (a std::vector's first two members are its begin
    // and end), narrowed to a sliver.
    auto bounds = (wf::Rect* const*)itemBounds;
    if (g_movingExplorer && bounds && bounds[0] != bounds[1]) {
        float x = std::numeric_limits<float>::max();
        for (auto* r = bounds[0]; r != bounds[1]; r++) x = std::min(x, r->X);
        dragBounds.X = x - 2;
        dragBounds.Width = 2;
    }
    return TaskListDragOperation_GetDropPlaceholder_Original(pThis, result, itemBounds, itemRange,
                                                             dragBounds, rearrangeDirection,
                                                             groupBoundsCalculator, param7);
}

bool CanMoveExplorer(wux::FrameworkElement const& explorer, int tries) {
    Button* b = FindButton(explorer);
    return b && b->impl && tries < 3 && TaskListButton_OnDragStartedGesture_Original &&
           TaskListButton_UpdateDrag_Original && TaskListButton_OnDragCompletedGesture_Original &&
           TaskListDragOperation_GetDropPlaceholder_Original &&
           ElementFromThis(b->impl) == explorer;
}

// Once layout is done, from the mod window's message.
void MoveExplorerFirst(wux::FrameworkElement const& explorer) {
    int tries = Wh_GetIntValue(UserValueName(L"explorerMoves").c_str(), 0);
    if (g_explorerMoved.get() == explorer || !CanMoveExplorer(explorer, tries)) return;
    HWND w = EnsureModWindow();
    if (w && PostMessage(w, kMoveExplorerMessage, 0, 0)) {
        g_explorerMoved = winrt::make_weak(explorer);
    }
}

void MoveExplorerNow() {
    auto explorer = g_explorerMoved.get();
    auto name = UserValueName(L"explorerMoves");
    int tries = Wh_GetIntValue(name.c_str(), 0);
    if (!g_settings.explorerFirst || g_dragging || !explorer || !CanMoveExplorer(explorer, tries)) {
        // A drag started in the meantime: tried again once it's over.
        if (g_dragging) g_explorerMoved = nullptr;
        return;
    }
    Try([&] {
        void* impl = FindButton(explorer)->impl;
        Wh_SetIntValue(name.c_str(), tries + 1);
        auto offset = explorer.ActualOffset();
        wf::Point at{offset.x + (float)explorer.ActualWidth() / 2,
                     offset.y + (float)explorer.ActualHeight() / 2};
        g_movingExplorer = true;
        TaskListButton_OnDragStartedGesture_Original(impl, at);
        TaskListButton_UpdateDrag_Original(impl, {at.X - 1, at.Y});
        TaskListButton_OnDragCompletedGesture_Original(impl);
    }, L"Moving File Explorer");
    g_movingExplorer = false;
    MarkPlatesDirty();
}

// File Explorer is first: the tries start over. Storage is read once a session,
// and again only after a move.
void NoteExplorerFirst() {
    static bool checked = false;
    if (checked && !g_explorerMoved.get()) return;
    checked = true;
    g_explorerMoved = nullptr;
    auto name = UserValueName(L"explorerMoves");
    if (Wh_GetIntValue(name.c_str(), 0)) Wh_SetIntValue(name.c_str(), 0);
}

// =============================================================================
// HOOKS: TASKBAR HEIGHT
// =============================================================================
// Based on m417z's "Taskbar height and icon size", trimmed to the height.
// Everything passes straight through when g_taskbarHeight is 0.

std::atomic<bool> g_applyingHeight = false;
std::atomic<bool> g_trayResized = false;  // since the last height change
thread_local bool g_inTrayUpdateFrameSize = false;

// enumTaskbarSize: 0 = small, 1 = regular, 2 = large.
bool OverrideHeight(int enumTaskbarSize) {
    return g_taskbarHeight > 0 && (enumTaskbarSize == 1 || enumTaskbarSize == 2);
}

// The offset `regex` captures (in hex) from the first of the `limit`
// instructions from `code` it matches, or 0. Stops at a ret.
LONG OffsetFromDisasm(const void* code, int limit, std::regex const& regex) {
    auto p = (BYTE*)code;
    for (int i = 0; p && i < limit; i++) {
        WH_DISASM_RESULT result;
        if (!Wh_Disasm(p, &result)) break;
        p += result.length;
        std::string_view text = result.text;
        if (text == "ret") break;
        std::match_results<std::string_view::const_iterator> match;
        if (std::regex_match(text.begin(), text.end(), match, regex)) {
            size_t offset = 0;
            std::from_chars(&*match[1].first, &*match[1].first + match[1].length(), offset, 16);
            return offset > 0 && offset <= 0xFFFF ? (LONG)offset : 0;
        }
    }
    return 0;
}

// ---- The taskbar window ----

using TaskbarConfiguration_GetFrameSize_t = double(WINAPI*)(int enumTaskbarSize);
TaskbarConfiguration_GetFrameSize_t TaskbarConfiguration_GetFrameSize_Original;
double WINAPI TaskbarConfiguration_GetFrameSize_Hook(int enumTaskbarSize) {
    return OverrideHeight(enumTaskbarSize)
               ? g_taskbarHeight
               : TaskbarConfiguration_GetFrameSize_Original(enumTaskbarSize);
}

#ifdef _M_ARM64
// On ARM64, GetFrameSize is inlined into UpdateFrameSize, so the size it
// stores is replaced just before its change event fires. Its offset is read
// from str dN, [xN, #offset].
thread_local double* g_updatingFrameSize = nullptr;
VoidMethod_t TaskbarConfiguration_UpdateFrameSize_Address;  // hooked by address, below
VoidMethod_t TaskbarConfiguration_UpdateFrameSize_Original;

LONG FrameSizeOffset() {
    static LONG offset = [] {
        LONG found = OffsetFromDisasm((void*)TaskbarConfiguration_UpdateFrameSize_Address, 0x80,
                                      std::regex(R"(str\s+d\d+, \[x\d+, #0x([0-9a-f]+)\])"));
        if (found) Wh_Log(L"Frame size offset: 0x%X", found);
        else Wh_Log(L"Frame size offset not found");
        return found;
    }();
    return offset;
}

void WINAPI TaskbarConfiguration_UpdateFrameSize_Hook(void* pThis) {
    LONG offset = FrameSizeOffset();
    g_updatingFrameSize = offset ? (double*)((BYTE*)pThis + offset) : nullptr;
    TaskbarConfiguration_UpdateFrameSize_Original(pThis);
    g_updatingFrameSize = nullptr;
}

VoidMethod_t Event_operator_call_Original;
void WINAPI Event_operator_call_Hook(void* pThis) {
    if (g_updatingFrameSize && g_taskbarHeight > 0) *g_updatingFrameSize = g_taskbarHeight;
    Event_operator_call_Original(pThis);
}

void HookFrameSizeUpdate() {
    if (!TaskbarConfiguration_UpdateFrameSize_Address ||
        TaskbarConfiguration_UpdateFrameSize_Original) {
        return;
    }
    FrameSizeOffset();  // found up front
    WindhawkUtils::SetFunctionHook(TaskbarConfiguration_UpdateFrameSize_Address,
                                   TaskbarConfiguration_UpdateFrameSize_Hook,
                                   &TaskbarConfiguration_UpdateFrameSize_Original);
}
#endif

