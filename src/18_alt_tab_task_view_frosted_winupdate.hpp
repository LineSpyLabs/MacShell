// ---- Alt+Tab & Task View frosted glass ----

constexpr wchar_t kSwitcherSurfaceName[] = L"WindhawkDockSwitcherSurface";

enum class SwitcherKind { Switcher, Preview, TaskViewBg, Menu, TrayOverflow };

bool SwitcherKindEnabled(SwitcherKind kind) {
    switch (kind) {
        case SwitcherKind::Preview:      return g_settings.previewStyleEnabled;
        case SwitcherKind::TaskViewBg:   return g_settings.taskViewBgEnabled;
        case SwitcherKind::Menu:         return g_settings.menuStyleEnabled;
        case SwitcherKind::TrayOverflow: return g_settings.dockEnabled && g_settings.trayStyleOverflow;
        default:                         return g_settings.switcherEnabled;
    }
}

Look LookForSwitcherKind(SwitcherKind kind) {
    switch (kind) {
        case SwitcherKind::Preview:      return PreviewLook();
        case SwitcherKind::Menu:         return MenuLook();
        case SwitcherKind::TrayOverflow:
            return TrayLook();
        default:                         return SwitcherLook();
    }
}

int BrightnessLimitForSwitcherKind(SwitcherKind kind) {
    switch (kind) {
        case SwitcherKind::Preview:      return EffectivePreviewBrightnessLimit();
        case SwitcherKind::Menu:         return EffectiveMenuBrightnessLimit();
        case SwitcherKind::TrayOverflow: return EffectiveTrayBrightnessLimit();
        default:                         return EffectiveSwitcherBrightnessLimit();
    }
}

struct SwitcherSurface {
    DWORD thread = 0;
    SwitcherKind kind = SwitcherKind::Switcher;
    uint64_t styleGen = 0;
    winrt::weak_ref<wux::FrameworkElement> container;
    winrt::weak_ref<wux::FrameworkElement> target;
    winrt::weak_ref<wuxc::Panel> host;
    wuxc::Canvas wrapper{nullptr};  // 0x0 zero-layout-impact wrapper so host Grid can shrink freely
    Surface surface;
    wux::DependencyProperty bgDp{nullptr}, borderDp{nullptr};
    wf::IInspectable originalBg{nullptr}, originalBorder{nullptr};
    int64_t bgToken = 0, borderToken = 0, visToken = 0, brushOpToken = 0;
    bool isSibling = false;
    wux::FrameworkElement::SizeChanged_revoker sizeChanged, hostSizeChanged;
    wux::FrameworkElement::ActualThemeChanged_revoker themeChanged;
    float fallbackRadius = 12;
    float width = -1, height = -1;
    GlassPlate glass;
    HWND excludedHwnd = nullptr;
    winrt::Windows::System::DispatcherQueueTimer glassTimer{nullptr};
};

[[clang::no_destroy]] std::list<SwitcherSurface> g_switcherSurfaces;
std::atomic<uint64_t> g_switcherStyleGen = 1;

bool IsMultitaskingThread() {
    thread_local int cached = -1;
    if (cached < 0) {
        PWSTR desc = nullptr;
        cached = SUCCEEDED(GetThreadDescription(GetCurrentThread(), &desc)) && desc &&
                 !wcscmp(desc, L"MultitaskingView");
        if (desc) LocalFree(desc);
    }
    return cached == 1;
}

bool IsVisibleBrush(wuxm::Brush const& brush) {
    if (!brush) return false;
    if (auto solid = brush.try_as<wuxm::SolidColorBrush>()) return solid.Color().A > 0;
    return true;
}

bool IsAcrylicBrush(wuxm::Brush const& brush) {
    if (!brush) return false;
    auto cls = winrt::get_class_name(brush);
    std::wstring_view view(cls);
    return view.find(L"Acrylic") != std::wstring_view::npos ||
           view.find(L"Backdrop") != std::wstring_view::npos;
}

wuxm::Brush TargetBackground(wux::FrameworkElement const& el, bool includeControls = false) {
    if (auto b = el.try_as<wuxc::Border>()) return b.Background();
    if (auto p = el.try_as<wuxc::Panel>()) return p.Background();
    if (auto r = el.try_as<wuxs::Rectangle>()) return r.Fill();
    if (includeControls) {
        if (auto c = el.try_as<wuxc::Control>()) return c.Background();
    }
    return nullptr;
}

float ReadCornerRadius(wux::FrameworkElement const& el, float fallback) {
    if (auto b = el.try_as<wuxc::Border>()) {
        if (b.CornerRadius().TopLeft > 0) return (float)b.CornerRadius().TopLeft;
    }
    if (auto g = el.try_as<wuxc::Grid>()) {
        if (g.CornerRadius().TopLeft > 0) return (float)g.CornerRadius().TopLeft;
    }
    if (auto r = el.try_as<wuxs::Rectangle>()) {
        if (r.RadiusX() > 0) return (float)r.RadiusX();
    }
    return fallback;
}

void ShapeSwitcherSurface(SwitcherSurface& s) {
    if (s.kind == SwitcherKind::TaskViewBg) return;  // stretches automatically, no squircle clip
    auto target = s.target.get();
    if (!target || !s.surface.root) return;
    float w = (float)target.ActualWidth(), h = (float)target.ActualHeight();
    if (w <= 0 || h <= 0) return;
    if (std::fabs(w - s.width) > 0.25f || std::fabs(h - s.height) > 0.25f) {
        s.surface.root.Width(w);
        s.surface.root.Height(h);
        s.width = w;
        s.height = h;
    }
    if (s.wrapper) {
        Try([&] {
            auto at = s.wrapper.TransformToVisual(target).TransformPoint({0, 0});
            wuxc::Canvas::SetLeft(s.surface.root, -at.X);
            wuxc::Canvas::SetTop(s.surface.root, -at.Y);
        });
    }
    float r = ReadCornerRadius(target, s.fallbackRadius);
    if (s.kind == SwitcherKind::Switcher) r = std::max(r, 12.0f);
    else if (s.kind == SwitcherKind::Preview || s.kind == SwitcherKind::Menu ||
             s.kind == SwitcherKind::TrayOverflow) r = std::max(r, 8.0f);
    float glow = g_settings.glowSize * g_size.icon / kDefaultIconSize;
    ShapeSurface(s.surface, LookForSwitcherKind(s.kind), w, h, r, glow);
    if (s.surface.glassShown) s.glass.dirty = true;
}

GlassParams GlassParamsForSwitcherKind(SwitcherKind kind) {
    if (kind == SwitcherKind::Preview) return EffectivePreviewGlass();
    if (kind == SwitcherKind::TrayOverflow) return EffectiveTrayGlass();
    return EffectiveSwitcherGlass();
}

bool SwitcherUsesLiquidGlass(SwitcherKind kind) {
    if (g_isShellHost || g_glassStopped || g_glassFailed || g_unloading ||
        kind == SwitcherKind::TaskViewBg || kind == SwitcherKind::Menu ||
        kind == SwitcherKind::TrayOverflow) {
        return false;
    }
    if (!SwitcherKindEnabled(kind)) return false;
    if (kind == SwitcherKind::Preview) {
        if (g_settings.previewLook.background == Background::Sync && !IsGlobalGlass()) return false;
        if (EffectivePreviewBgImage().Active()) return false;
    } else {
        if (g_settings.switcherLook.background == Background::Sync && !IsGlobalGlass()) return false;
        if (EffectiveSwitcherBgImage().Active()) return false;
    }
    if (LookForSwitcherKind(kind).background == Background::None) return false;
    return GlassParamsForSwitcherKind(kind).style != GlassStyle::Off;
}

bool IsAncestorOf(wux::DependencyObject const& ancestor, wux::DependencyObject const& node) {
    if (!ancestor || !node) return false;
    wux::DependencyObject cur = node;
    for (int d = 0; cur && d < 40; d++) {
        if (cur == ancestor) return true;
        cur = wuxm::VisualTreeHelper::GetParent(cur);
    }
    return false;
}

// Locates the top-level HWND hosting `target` on the current thread (Alt+Tab, Task View,
// or Win11 Hover Preview FlyoutFrame) and maps `target` to screen pixel coordinates for GPU Liquid Glass.
bool ComputeSwitcherGlassSpot(SwitcherSurface& s, GlassSpot& spot) {
    auto target = s.target.get();
    if (!target || !s.surface.root || target.Visibility() != Visibility::Visible) return false;
    float w = (float)target.ActualWidth(), h = (float)target.ActualHeight();
    if (w <= 2 || h <= 2) return false;
    auto root = target.XamlRoot();
    if (!root) return false;
    float k = (float)root.RasterizationScale();

    wux::UIElement localRoot{nullptr};
    bool isPopup = false;
    Try([&] {
        for (auto const& pop : wuxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(root)) {
            if (auto ch = pop.Child(); ch && IsAncestorOf(ch, target)) {
                localRoot = ch;
                isPopup = true;
                break;
            }
        }
    });
    if (!localRoot) {
        auto content = root.Content();
        if (content && IsAncestorOf(content, target)) {
            localRoot = content;
        } else {
            wux::UIElement visRoot = target;
            for (int d = 0; d < 40; d++) {
                auto parent = wuxm::VisualTreeHelper::GetParent(visRoot).try_as<wux::UIElement>();
                if (!parent) break;
                visRoot = parent;
            }
            localRoot = visRoot;
            if (content && visRoot != content) isPopup = true;
        }
    }

    auto localFe = localRoot ? localRoot.try_as<wux::FrameworkElement>() : nullptr;
    LONG targetPxW = std::lround(w * k);
    LONG targetPxH = std::lround(h * k);
    LONG localPxW = (localFe && localFe.ActualWidth() > 0) ? std::lround(localFe.ActualWidth() * k)
                                                           : targetPxW;
    LONG localPxH = (localFe && localFe.ActualHeight() > 0)
                        ? std::lround(localFe.ActualHeight() * k)
                        : targetPxH;
    LONG rootPxW = std::lround(root.Size().Width * k);
    LONG rootPxH = std::lround(root.Size().Height * k);
    LONG wantW = isPopup ? localPxW : (rootPxW > 0 ? rootPxW : localPxW);
    LONG wantH = isPopup ? localPxH : (rootPxH > 0 ? rootPxH : localPxH);

    bool multitasking = IsMultitaskingThread();
    struct Probe {
        DWORD tid;
        bool isPopup;
        bool multitasking;
        SwitcherKind kind;
        LONG wantW, wantH;
        LONG targetW, targetH;
        HWND best = nullptr;
        LONG bestErr = LONG_MAX;
    } probe{GetCurrentThreadId(), isPopup, multitasking, s.kind, wantW, wantH, targetPxW, targetPxH};

    EnumThreadWindows(
        probe.tid,
        [](HWND wnd, LPARAM l) -> BOOL {
            auto& p = *(Probe*)l;
            if (!IsWindowVisible(wnd)) return TRUE;
            WCHAR cls[64];
            if (!GetClassNameW(wnd, cls, ARRAYSIZE(cls))) return TRUE;

            BOOL cloaked = FALSE;
            bool isCloaked =
                SUCCEEDED(DwmGetWindowAttribute(wnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
                cloaked;
            RECT rc{};
            GetWindowRect(wnd, &rc);
            LONG rw = rc.right - rc.left, rh = rc.bottom - rc.top;

            bool accept = false;
            if (p.multitasking) {
                accept = !wcscmp(cls, L"XamlExplorerHostIslandWindow") ||
                         !wcscmp(cls, L"MultitaskingViewFrame");
            } else if (p.kind == SwitcherKind::TrayOverflow) {
                accept = !wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") ||
                         !wcscmp(cls, L"Xaml_WindowedPopupClass") ||
                         !wcscmp(cls, L"XamlExplorerHostIslandWindow");
            } else if (p.isPopup) {
                accept = !wcscmp(cls, L"Xaml_WindowedPopupClass") ||
                         !wcscmp(cls, L"TaskListThumbnailWnd") ||
                         !wcscmp(cls, L"XamlExplorerHostIslandWindow");
            } else {
                // Win11 24H2/25H2 Hover Preview FlyoutFrame lives in XamlExplorerHostIslandWindow
                accept = !wcscmp(cls, L"XamlExplorerHostIslandWindow") ||
                         !wcscmp(cls, L"TaskListThumbnailWnd") ||
                         !wcscmp(cls, L"Xaml_WindowedPopupClass") ||
                         (p.kind != SwitcherKind::Preview &&
                          (!_wcsicmp(cls, L"Shell_TrayWnd") ||
                           !_wcsicmp(cls, L"Shell_SecondaryTrayWnd")));
            }
            if (!accept || isCloaked || rw < 24 || rh < 20) return TRUE;

            LONG errWant = std::abs(rw - p.wantW) + std::abs(rh - p.wantH);
            LONG errTgt = std::abs(rw - p.targetW) + std::abs(rh - p.targetH);
            LONG err = p.isPopup ? std::min(errWant, errTgt) : errWant;
            if (err < p.bestErr) {
                p.bestErr = err;
                p.best = wnd;
            }
            return TRUE;
        },
        (LPARAM)&probe);

    HWND hostHwnd = nullptr;
    LONG maxErr = std::max(std::lround(180 * k), (wantW + wantH) / 3);
    if (probe.best && probe.bestErr <= maxErr) {
        hostHwnd = probe.best;
    } else if (!isPopup && !multitasking) {
        hostHwnd = TrayWindow(root);
    }
    if (!hostHwnd) return false;

    POINT clientOrg{0, 0};
    if (!ClientToScreen(hostHwnd, &clientOrg)) {
        RECT winRc{};
        if (!GetWindowRect(hostHwnd, &winRc)) return false;
        clientOrg = {winRc.left, winRc.top};
    }

    wf::Point at{0, 0};
    Try([&] {
        if (localRoot) at = target.TransformToVisual(localRoot).TransformPoint({0, 0});
    });
    Try([&] {
        wf::Numerics::float3 tr{0, 0, 0};
        if (wuxh::ElementCompositionPreview::GetElementVisual(target)
                .Properties()
                .TryGetVector3(L"Translation", tr) == wuc::CompositionGetValueStatus::Succeeded) {
            at.X += tr.x;
            at.Y += tr.y;
        }
    });

    spot.window = hostHwnd;
    spot.x = clientOrg.x + at.X * k;
    spot.y = clientOrg.y + at.Y * k;
    spot.w = w * k;
    spot.h = h * k;
    spot.k = k;
    spot.radius = SquircleRadius(spot.w, spot.h, ReadCornerRadius(target, s.fallbackRadius) * k);
    spot.tone = ToneFor(BrightnessLimitForSwitcherKind(s.kind), true);
    spot.params = GlassParamsForSwitcherKind(s.kind);
    return true;
}

void ReleaseSwitcherGlass(SwitcherSurface& s, bool restoreBlur) {
    if (s.glassTimer) {
        Try([&] { s.glassTimer.Stop(); });
        s.glassTimer = nullptr;
    }
    if (s.excludedHwnd) {
        if (IsWindow(s.excludedHwnd)) SetWindowDisplayAffinity(s.excludedHwnd, WDA_NONE);
        s.excludedHwnd = nullptr;
    }
    if (ForgetGlass(s.surface, s.glass) && restoreBlur && !g_unloading) {
        auto target = s.target.get();
        if (target && s.surface.root) {
            Look look = LookForSwitcherKind(s.kind);
            bool light;
            Color fill = LookFill(look, SystemIsLight(target), light);
            BgImageSpec const* img = nullptr;
            if (s.kind == SwitcherKind::TrayOverflow) img = &EffectiveTrayBgImage();
            else if (s.kind == SwitcherKind::Preview) img = &EffectivePreviewBgImage();
            else if (s.kind == SwitcherKind::Menu) img = &EffectiveMenuBgImage();
            else img = &EffectiveSwitcherBgImage();
            ApplySurfaceLook(s.surface, look, fill, light,
                             ToneFor(BrightnessLimitForSwitcherKind(s.kind), true), true, false, img);
            ShapeSwitcherSurface(s);
        }
    }
}

void EnsureSwitcherGlassTimer(SwitcherSurface& s) {
    if (s.glassTimer || (!IsMultitaskingThread() && s.kind != SwitcherKind::Preview && s.kind != SwitcherKind::TrayOverflow)) return;
    if (auto dq = winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
        auto timer = dq.CreateTimer();
        timer.Interval(std::chrono::milliseconds(40));
        timer.IsRepeating(true);
        auto weakTarget = s.target;
        DWORD tid = s.thread;
        timer.Tick([weakTarget, tid](auto const&, auto const&) {
            if (g_unloading) return;
            auto t = weakTarget.get();
            SwitcherSurface* found = nullptr;
            {
                std::lock_guard lock(g_taskViewMutex);
                for (auto& entry : g_switcherSurfaces) {
                    if (entry.thread == tid && entry.target.get() == t) {
                        found = &entry;
                        break;
                    }
                }
            }
            if (!found || !t || t.Visibility() != Visibility::Visible ||
                !SwitcherUsesLiquidGlass(found->kind) || !g_glassActive) {
                if (found) ReleaseSwitcherGlass(*found, true);
                return;
            }
            if (found->excludedHwnd &&
                (!IsWindow(found->excludedHwnd) || !IsWindowVisible(found->excludedHwnd))) {
                ReleaseSwitcherGlass(*found, true);
                return;
            }
            void UpdateSwitcherGlass(SwitcherSurface&);
            UpdateSwitcherGlass(*found);
        });
        s.glassTimer = timer;
        timer.Start();
    }
}

void UpdateSwitcherGlass(SwitcherSurface& s) {
    if (!SwitcherUsesLiquidGlass(s.kind) || !g_glassActive) {
        ReleaseSwitcherGlass(s, true);
        return;
    }
    EnsureSwitcherGlassTimer(s);

    GlassSpot spot;
    if (!ComputeSwitcherGlassSpot(s, spot)) return;

    bool wantExclude = !g_settings.switcherShowInScreenshots && !g_glassFrozen.load();
    if (wantExclude) {
        DWORD aff = 0;
        if (!GetWindowDisplayAffinity(spot.window, &aff) || aff != kExcludeFromCapture) {
            if (SetWindowDisplayAffinity(spot.window, kExcludeFromCapture)) {
                s.excludedHwnd = spot.window;
                s.glass.dirty = true;
            }
        } else {
            s.excludedHwnd = spot.window;
        }
    } else {
        if (s.excludedHwnd && IsWindow(s.excludedHwnd)) {
            SetWindowDisplayAffinity(s.excludedHwnd, WDA_NONE);
        }
        s.excludedHwnd = nullptr;
        DWORD aff = 0;
        if (IsWindow(spot.window) && GetWindowDisplayAffinity(spot.window, &aff) && aff != WDA_NONE) {
            SetWindowDisplayAffinity(spot.window, WDA_NONE);
        }
    }

    HMONITOR mon = MonitorFromWindow(spot.window, MONITOR_DEFAULTTONEAREST);
    SharedStripSnap snap;
    if (!CopySharedGlassStrip(mon, snap) || !snap.strip) {
        RequestGlassTick();
        return;
    }
    Try([&] {
        DrawGlassFromStrip(s.surface, s.glass, spot, snap.strip.get(), snap.stripRect,
                           snap.screen, snap.frame, nullptr, nullptr);
    }, L"Overlay Liquid Glass");
}

void UpdateSwitcherGlassOnThread() {
    DWORD thread = GetCurrentThreadId();
    std::vector<SwitcherSurface*> mine;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& s : g_switcherSurfaces) {
            if (s.thread == thread && SwitcherUsesLiquidGlass(s.kind) && s.target.get()) {
                mine.push_back(&s);
            }
        }
    }
    for (auto* s : mine) UpdateSwitcherGlass(*s);
}

void ResetTrayOverflowHwnd(HWND w) {
    if (!w || !IsWindow(w)) return;
    DWORD defCorner = 0 /* DWMWCP_DEFAULT */;
    DwmSetWindowAttribute(w, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &defCorner, sizeof(defCorner));
    DWORD noBackdrop = 1 /* DWMSBT_NONE */;
    DwmSetWindowAttribute(w, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &noBackdrop, sizeof(noBackdrop));
    struct OvAccPol { int AccentState; int AccentFlags; DWORD GradientColor; int AnimationId; };
    struct OvWcaData { DWORD Attribute; PVOID Data; ULONG SizeOfData; };
    using SetWcaFn = BOOL(WINAPI*)(HWND, OvWcaData*);
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        if (auto fn = (SetWcaFn)GetProcAddress(u32, "SetWindowCompositionAttribute")) {
            OvAccPol pol{};
            OvWcaData d{19, &pol, sizeof(pol)};
            fn(w, &d);
        }
    }
}

void ApplySwitcherLook(SwitcherSurface& s) {
    auto target = s.target.get();
    if (!target || !s.surface.root) return;
    bool useGlass = SwitcherUsesLiquidGlass(s.kind) && g_glassActive;
    if (!useGlass) {
        ReleaseSwitcherGlass(s, false);
    }
    Look look = LookForSwitcherKind(s.kind);
    bool light;
    Color fill = LookFill(look, SystemIsLight(target), light);
    bool fullScreen = s.kind == SwitcherKind::TaskViewBg;
    BgImageSpec imgCopy;
    BgImageSpec const* img = nullptr;
    if (s.kind == SwitcherKind::TrayOverflow) {
        img = &EffectiveTrayBgImage();
    } else if (s.kind == SwitcherKind::Preview) {
        imgCopy = EffectivePreviewBgImage();
        if (imgCopy.Active() && !imgCopy.solid &&
            g_settings.previewBgImage.source == BgImageSource::Sync) {
            imgCopy.backdropBlur = look.blur > 0;
            imgCopy.backdropBlurAmount = look.blur;
        }
        img = &imgCopy;
    } else if (s.kind == SwitcherKind::Menu) {
        imgCopy = EffectiveMenuBgImage();
        if (!g_isShellHost && imgCopy.Active() && !imgCopy.solid &&
            g_settings.menuBgImage.source == BgImageSource::Sync) {
            imgCopy.backdropBlur = look.blur > 0;
            imgCopy.backdropBlurAmount = look.blur;
        }
        img = &imgCopy;
    } else {
        imgCopy = EffectiveSwitcherBgImage();
        if (imgCopy.Active() && !imgCopy.solid &&
            g_settings.switcherBgImage.source == BgImageSource::Sync) {
            imgCopy.backdropBlur = look.blur > 0;
            imgCopy.backdropBlurAmount = look.blur;
        }
        img = &imgCopy;
    }
    Look surfLook = look;
    BgImageSpec surfImgCopy = img ? *img : BgImageSpec{};
    BgImageSpec const* surfImg = img;
    ToneLimit surfTone = ToneFor(BrightnessLimitForSwitcherKind(s.kind), true);
    if (!g_isShellHost && s.kind == SwitcherKind::Menu) {
        bool imgActiveNow = img && img->Active();
        bool effectiveLight = light;
        if (imgActiveNow && (img->solid || img->opacity >= 45)) {
            bool imgLight = light;
            if (SampleBgImageIsLight(*img, 0.85f, imgLight)) effectiveLight = imgLight;
        }
        if (auto cRoot = s.container.get()) {
            Try([&] {
                cRoot.RequestedTheme(effectiveLight ? wux::ElementTheme::Light
                                                    : wux::ElementTheme::Dark);
            });
        }
    }
    if (g_isShellHost && s.kind == SwitcherKind::Menu) {
        // Clear any stale CoreWindow WCA/corner state so transparent shadow margin never shows a box.
        static bool s_clearedShellCoreWca = false;
        if (!s_clearedShellCoreWca) {
            s_clearedShellCoreWca = true;
            struct ClearAccentPolicy { int AccentState; int AccentFlags; DWORD GradientColor; int AnimationId; };
            struct ClearWcaData { DWORD Attribute; PVOID Data; ULONG SizeOfData; };
            using SetWcaFn = BOOL(WINAPI*)(HWND, ClearWcaData*);
            if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
                auto pSetWca = (SetWcaFn)GetProcAddress(u32, "SetWindowCompositionAttribute");
                EnumThreadWindows(
                    GetCurrentThreadId(),
                    [](HWND w, LPARAM lp) -> BOOL {
                        WCHAR cls[64]{};
                        if (!GetClassNameW(w, cls, ARRAYSIZE(cls))) return TRUE;
                        if (!wcscmp(cls, L"Windows.UI.Core.CoreWindow") ||
                            !wcscmp(cls, L"ApplicationFrameWindow")) {
                            DWORD defCorner = 0 /* DWMWCP_DEFAULT */;
                            DwmSetWindowAttribute(w, 33, &defCorner, sizeof(defCorner));
                            if (auto fn = (SetWcaFn)lp) {
                                ClearAccentPolicy pol{};
                                ClearWcaData d{19, &pol, sizeof(pol)};
                                fn(w, &d);
                            }
                        }
                        return TRUE;
                    },
                    (LPARAM)pSetWca);
            }
        }
        bool imgActiveNow = img && img->Active();
        bool effectiveLight = light;
        if (imgActiveNow && (img->solid || img->opacity >= 45)) {
            bool imgLight = light;
            if (SampleBgImageIsLight(*img, 0.85f, imgLight)) effectiveLight = imgLight;
        }
        if (auto cRoot = s.container.get()) {
            Try([&] {
                cRoot.RequestedTheme(effectiveLight ? wux::ElementTheme::Light
                                                    : wux::ElementTheme::Dark);
            });
        }
        // In ShellExperienceHost's UWP AppContainer, Composition CreateHostBackdropBrush inside a
        // 0x0 wrapper renders solid black after reboot. Tune target's native HostBackdrop
        // AcrylicBrush directly for live desktop blur while keeping s.surface.bgImage crisp above it
        // (blurring the image itself only when Menu Image Blur > 0).
        bool wantJumpBlur = (look.background != Background::None) &&
                            (!imgActiveNow || img->WantBackdropBlur()) &&
                            (imgActiveNow ? (img->EffectiveBackdropBlur(look.blur) > 0.0f)
                                          : (look.blur > 0));
        if (s.bgDp) {
            Try([&] {
                if (wantJumpBlur) {
                    wuxm::AcrylicBrush ab{nullptr};
                    if (auto origAb = s.originalBg ? s.originalBg.try_as<wuxm::AcrylicBrush>() : nullptr) {
                        ab = origAb;
                    } else if (auto curAb = target.GetValue(s.bgDp).try_as<wuxm::AcrylicBrush>()) {
                        ab = curAb;
                    } else {
                        ab = wuxm::AcrylicBrush();
                        ab.BackgroundSource(wuxm::AcrylicBackgroundSource::HostBackdrop);
                    }
                    ab.TintColor(Color{255, fill.R, fill.G, fill.B});
                    double tintOp = imgActiveNow
                                        ? (img->KeepGlassOverlay()
                                               ? std::clamp(look.opacity / 140.0, 0.06, 0.45)
                                               : 0.02)
                                        : std::clamp(look.opacity / 100.0, 0.08, 0.88);
                    ab.TintOpacity(tintOp);
                    float effBlur = imgActiveNow ? img->EffectiveBackdropBlur(look.blur) : (float)look.blur;
                    double lumOp = std::clamp(0.22 + (effBlur / 100.0) * 0.65, 0.15, 0.90);
                    Try([&] { ab.TintLuminosityOpacity(wf::IReference<double>(lumOp)); });
                    ab.FallbackColor(Color{(uint8_t)std::clamp((int)std::lround(tintOp * 255.0 + 48.0), 150, 240),
                                           fill.R, fill.G, fill.B});
                    target.SetValue(s.bgDp, ab);
                } else {
                    target.SetValue(s.bgDp, wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
                }
            }, L"JumpList native AcrylicBrush");
        }
        // Disable child SpriteVisual blur in ShellExperienceHost so it never paints a black box.
        surfLook.blur = 0;
        surfTone = {};
        if (wantJumpBlur) surfLook.background = Background::None;
        surfImgCopy.backdropBlur = false;
        surfImgCopy.backdropBlurAmount = 0;
        surfImg = &surfImgCopy;
    }
    ApplySurfaceLook(s.surface, surfLook, fill, light, surfTone, true, fullScreen, surfImg);
    ShapeSwitcherSurface(s);

    if (useGlass) {
        s.glass.dirty = true;
        UpdateSwitcherGlass(s);
    } else if (!g_isShellHost) {
        // Respect per-surface Show in Screenshots toggle even when Liquid Glass is off.
        GlassSpot spot;
        if (ComputeSwitcherGlassSpot(s, spot) && spot.window && IsWindow(spot.window)) {
            bool wantShow = (s.kind == SwitcherKind::Menu) ? g_settings.menuShowInScreenshots
                            : (s.kind == SwitcherKind::TrayOverflow) ? g_settings.dockShowInScreenshots
                                                                     : g_settings.switcherShowInScreenshots;
            SetWindowDisplayAffinity(spot.window, wantShow ? WDA_NONE : kExcludeFromCapture);
            if (s.kind == SwitcherKind::Switcher) {
                WCHAR wCls[64]{};
                if (GetClassNameW(spot.window, wCls, ARRAYSIZE(wCls)) &&
                    (!wcscmp(wCls, L"XamlExplorerHostIslandWindow") ||
                     !wcscmp(wCls, L"MultitaskingViewFrame"))) {
                    DWORD corner = 2 /* DWMWCP_ROUND */;
                    DwmSetWindowAttribute(spot.window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */,
                                          &corner, sizeof(corner));
                }
            } else if (s.kind == SwitcherKind::TrayOverflow) {
                // Reset WCA blur & corner override on TopLevelWindowForOverflowXamlIsland so its
                // transparent shadow margin stays invisible while our XAML surface styles the inner card.
                ResetTrayOverflowHwnd(spot.window);
            }
        }
    }
    s.styleGen = g_switcherStyleGen.load();
}

bool SkipSwitcherSubtree(wux::FrameworkElement const& el) {
    if (el.Name() == kSwitcherSurfaceName) return true;
    auto cls = winrt::get_class_name(el);
    std::wstring_view view(cls);
    for (std::wstring_view skip : {L"ItemsPresenter", L"ItemsRepeater", L"ItemsStackPanel",
                                   L"ItemsWrapGrid", L"ListViewItem", L"GridViewItem",
                                   L"TaskListThumbnail", L"Button", L"TextBlock", L"Image"}) {
        if (view.find(skip) != std::wstring_view::npos) return true;
    }
    return false;
}

wux::FrameworkElement FindBackdropElement(wux::FrameworkElement const& root, bool isAltTab,
                                           bool isOverflow) {
    wf::Size screenSize{0, 0};
    Try([&] {
        if (auto xr = root.XamlRoot()) screenSize = xr.Size();
    });
    bool shellHost = g_isShellHost;
    wux::FrameworkElement acrylic{nullptr}, panelFallback{nullptr}, ctrlFallback{nullptr};
    float panelArea = 0.0f, ctrlArea = 0.0f;
    float minW = isOverflow ? 32.0f : 80.0f;
    float minH = isOverflow ? 28.0f : 30.0f;
    std::function<void(wux::FrameworkElement const&, int)> walk =
        [&](wux::FrameworkElement const& el, int depth) {
            if (acrylic || SkipSwitcherSubtree(el)) return;
            if (el.Visibility() == Visibility::Visible) {
                if (auto brush = TargetBackground(el, shellHost || isOverflow); IsVisibleBrush(brush)) {
                    float w = (float)el.ActualWidth(), h = (float)el.ActualHeight();
                    bool isAcrylic = IsAcrylicBrush(brush);
                    bool isCtrl = !el.try_as<wuxc::Border>() && !el.try_as<wuxc::Panel>() &&
                                  !el.try_as<wuxs::Shape>() && (bool)el.try_as<wuxc::Control>();
                    bool fullscreenScrim = isAltTab && !isAcrylic && screenSize.Width > 0 &&
                                           w >= screenSize.Width - 4 && h >= screenSize.Height - 4;
                    if (isAcrylic && !isCtrl) {
                        acrylic = el;
                        return;
                    }
                    if (!fullscreenScrim && w >= minW && h >= minH) {
                        if (!shellHost && !isOverflow) {
                            if (!panelFallback) panelFallback = el;
                        } else if (isCtrl) {
                            if (w * h > ctrlArea) {
                                ctrlFallback = el;
                                ctrlArea = w * h;
                            }
                        } else if (w * h > panelArea) {
                            panelFallback = el;
                            panelArea = w * h;
                        }
                    }
                }
            }
            if (depth <= 0) return;
            int count = wuxm::VisualTreeHelper::GetChildrenCount(el);
            for (int i = 0; i < count && !acrylic; i++) {
                if (auto child = wuxm::VisualTreeHelper::GetChild(el, i)
                                     .try_as<wux::FrameworkElement>()) {
                    walk(child, depth - 1);
                }
            }
        };
    walk(root, shellHost ? 14 : 8);
    if (acrylic) return acrylic;
    return panelFallback ? panelFallback : ctrlFallback;
}

// Finds Task View's full-screen background element behind the open window list,
// explicitly skipping VirtualDesktopBar and SwitchItemListControl.
wux::FrameworkElement FindTaskViewBackdropElement(wux::FrameworkElement const& root) {
    wf::Size screenSize{0, 0};
    Try([&] {
        if (auto xr = root.XamlRoot()) screenSize = xr.Size();
    });
    wux::FrameworkElement acrylic{nullptr}, fallback{nullptr};
    std::function<void(wux::FrameworkElement const&, int)> walk =
        [&](wux::FrameworkElement const& el, int depth) {
            if (acrylic || SkipSwitcherSubtree(el)) return;
            auto name = el.Name();
            if (name == L"VirtualDesktopBar" || name == L"SwitchItemListControl") return;
            if (el.Visibility() == Visibility::Visible) {
                if (auto brush = TargetBackground(el); IsVisibleBrush(brush)) {
                    float w = (float)el.ActualWidth(), h = (float)el.ActualHeight();
                    bool isFull = screenSize.Width <= 0 ||
                                  (w >= screenSize.Width * 0.8f && h >= screenSize.Height * 0.8f);
                    if (isFull) {
                        if (IsAcrylicBrush(brush)) {
                            acrylic = el;
                            return;
                        }
                        if (!fallback) fallback = el;
                    }
                }
            }
            if (depth <= 0) return;
            int count = wuxm::VisualTreeHelper::GetChildrenCount(el);
            for (int i = 0; i < count && !acrylic; i++) {
                if (auto child = wuxm::VisualTreeHelper::GetChild(el, i)
                                     .try_as<wux::FrameworkElement>()) {
                    walk(child, depth - 1);
                }
            }
        };
    walk(root, 8);
    return acrylic ? acrylic : fallback;
}

void RestoreOneSwitcherSurface(SwitcherSurface& s);

void AttachSwitcherSurface(wux::FrameworkElement const& container, bool isAltTab,
                           SwitcherKind kind = SwitcherKind::Switcher,
                           wux::FrameworkElement const& explicitTarget = nullptr) {
    if (!SwitcherKindEnabled(kind) || g_unloading || !container) return;

    DWORD thread = GetCurrentThreadId();
    uint64_t gen = g_switcherStyleGen.load();

    // Fast path: skip visual-tree walk and redundant restyling when this
    // container is already styled and settings have not changed.
    SwitcherSurface* existing = nullptr;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& s : g_switcherSurfaces) {
            if (s.thread == thread && s.kind == kind && s.container.get() == container && s.target.get()) {
                existing = &s;
                break;
            }
        }
    }
    auto isAttached = [](SwitcherSurface const& s) {
        auto host = s.host.get();
        uint32_t idx = 0;
        wux::UIElement child =
            s.wrapper ? s.wrapper.as<wux::UIElement>() : s.surface.root.as<wux::UIElement>();
        return host && child && host.Children().IndexOf(child, idx);
    };

    if (existing) {
        if (isAttached(*existing)) {
            if (existing->styleGen != gen) {
                ApplySwitcherLook(*existing);
            } else {
                if (existing->kind == SwitcherKind::Preview || existing->kind == SwitcherKind::Menu ||
                    existing->kind == SwitcherKind::TrayOverflow) {
                    ShapeSwitcherSurface(*existing);
                }
                if (SwitcherUsesLiquidGlass(existing->kind) && g_glassActive) {
                    existing->glass.dirty = true;
                    UpdateSwitcherGlass(*existing);
                }
            }
            return;
        }
        std::list<SwitcherSurface> stale;
        {
            std::lock_guard lock(g_taskViewMutex);
            for (auto it = g_switcherSurfaces.begin(); it != g_switcherSurfaces.end(); ++it) {
                if (&*it == existing) {
                    stale.splice(stale.end(), g_switcherSurfaces, it);
                    break;
                }
            }
        }
        for (auto& s : stale) RestoreOneSwitcherSurface(s);
        existing = nullptr;
    }

    auto target = explicitTarget
                      ? explicitTarget
                      : FindBackdropElement(container, isAltTab, kind == SwitcherKind::TrayOverflow);
    if (!target) return;

    std::list<SwitcherSurface> dead;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto it = g_switcherSurfaces.begin(); it != g_switcherSurfaces.end();) {
            auto next = std::next(it);
            if (it->thread == thread && !it->target.get()) {
                dead.splice(dead.end(), g_switcherSurfaces, it);
            } else if (!existing && it->thread == thread && it->target.get() == target) {
                existing = &*it;
            }
            it = next;
        }
    }
    for (auto& s : dead) RestoreOneSwitcherSurface(s);
    if (existing) {
        if (isAttached(*existing)) {
            existing->container = winrt::make_weak(container);
            if (existing->styleGen != gen) {
                ApplySwitcherLook(*existing);
            } else {
                if (existing->kind == SwitcherKind::Preview || existing->kind == SwitcherKind::Menu ||
                    existing->kind == SwitcherKind::TrayOverflow) {
                    ShapeSwitcherSurface(*existing);
                }
                if (SwitcherUsesLiquidGlass(existing->kind) && g_glassActive) {
                    existing->glass.dirty = true;
                    UpdateSwitcherGlass(*existing);
                }
            }
            return;
        }
        std::list<SwitcherSurface> stale;
        {
            std::lock_guard lock(g_taskViewMutex);
            for (auto it = g_switcherSurfaces.begin(); it != g_switcherSurfaces.end(); ++it) {
                if (&*it == existing) {
                    stale.splice(stale.end(), g_switcherSurfaces, it);
                    break;
                }
            }
        }
        for (auto& s : stale) RestoreOneSwitcherSurface(s);
        existing = nullptr;
    }

    // Place the glass layer behind target's content without shifting layout.
    bool fullScreen = kind == SwitcherKind::TaskViewBg;
    // Hover window previews and Jump Lists reuse containers across different sizes and use
    // a 0x0 Canvas wrapper; Alt+Tab, Task View, and TrayOverflow align directly to their Grid
    // so there is never an offset double-box artifact.
    // VirtualDesktopBar in Task View (kind == Switcher && !isAltTab) dynamically adds/removes
    // desktop thumbnails (Desktop 1/2/3/New desktop) — hosting its glass layer inside a 0x0
    // Canvas wrapper prevents explicit Width/Height from skewing layout vs. hit-test bounds!
    bool usePreviewWrapper =
        kind == SwitcherKind::Preview || kind == SwitcherKind::Menu ||
        (kind == SwitcherKind::Switcher && !isAltTab);
    bool isSibling = false;
    wuxc::Panel host{nullptr};
    wuxc::Canvas wrapper{nullptr};
    Surface surf;
    BuildSurface(surf, fullScreen);
    surf.root.Name(kSwitcherSurfaceName);

    auto makeZeroWrapper = [&]() {
        wuxc::Canvas c;
        c.Name(kSwitcherSurfaceName);
        c.Width(0);
        c.Height(0);
        c.HorizontalAlignment(wux::HorizontalAlignment::Left);
        c.VerticalAlignment(wux::VerticalAlignment::Top);
        c.IsHitTestVisible(false);
        c.UseLayoutRounding(false);
        c.Children().Append(surf.root);
        return c;
    };

    auto hAlign = fullScreen ? wux::HorizontalAlignment::Stretch : wux::HorizontalAlignment::Left;
    auto vAlign = fullScreen ? wux::VerticalAlignment::Stretch : wux::VerticalAlignment::Top;

    if (auto grid = target.try_as<wuxc::Grid>()) {
        host = grid;
        int rowSpan = std::max(1, (int)grid.RowDefinitions().Size());
        int colSpan = std::max(1, (int)grid.ColumnDefinitions().Size());
        if (usePreviewWrapper) {
            wrapper = makeZeroWrapper();
            wuxc::Grid::SetRowSpan(wrapper, rowSpan);
            wuxc::Grid::SetColumnSpan(wrapper, colSpan);
            grid.Children().InsertAt(0, wrapper);
        } else {
            wuxc::Grid::SetRowSpan(surf.root, rowSpan);
            wuxc::Grid::SetColumnSpan(surf.root, colSpan);
            surf.root.HorizontalAlignment(hAlign);
            surf.root.VerticalAlignment(vAlign);
            auto pad = grid.Padding();
            surf.root.Margin({-pad.Left, -pad.Top, -pad.Right, -pad.Bottom});
            grid.Children().InsertAt(0, surf.root);
        }
    } else if (auto parentGrid = wuxm::VisualTreeHelper::GetParent(target).try_as<wuxc::Grid>()) {
        uint32_t index = 0;
        if (!parentGrid.Children().IndexOf(target, index)) return;
        host = parentGrid;
        isSibling = true;
        int row = wuxc::Grid::GetRow(target);
        int col = wuxc::Grid::GetColumn(target);
        int rowSpan = wuxc::Grid::GetRowSpan(target);
        int colSpan = wuxc::Grid::GetColumnSpan(target);
        if (usePreviewWrapper) {
            wrapper = makeZeroWrapper();
            wuxc::Grid::SetRow(wrapper, row);
            wuxc::Grid::SetColumn(wrapper, col);
            wuxc::Grid::SetRowSpan(wrapper, rowSpan);
            wuxc::Grid::SetColumnSpan(wrapper, colSpan);
            parentGrid.Children().InsertAt(index, wrapper);
        } else {
            wuxc::Grid::SetRow(surf.root, row);
            wuxc::Grid::SetColumn(surf.root, col);
            wuxc::Grid::SetRowSpan(surf.root, rowSpan);
            wuxc::Grid::SetColumnSpan(surf.root, colSpan);
            surf.root.HorizontalAlignment(fullScreen ? hAlign : target.HorizontalAlignment());
            surf.root.VerticalAlignment(fullScreen ? vAlign : target.VerticalAlignment());
            surf.root.Margin(target.Margin());
            parentGrid.Children().InsertAt(index, surf.root);
        }
    } else if (auto border = target.try_as<wuxc::Border>()) {
        wuxc::Grid childGrid{nullptr};
        if (auto child = border.Child()) {
            childGrid = child.try_as<wuxc::Grid>();
            if (!childGrid) {
                ForEachDescendant(child, 4, [&childGrid](wux::FrameworkElement const& el) {
                    if (childGrid) return false;
                    auto cls = winrt::get_class_name(el);
                    std::wstring_view view(cls);
                    if (view.find(L"ItemsPresenter") != std::wstring_view::npos ||
                        view.find(L"ScrollContentPresenter") != std::wstring_view::npos) {
                        return false;
                    }
                    if (auto g = el.try_as<wuxc::Grid>()) {
                        childGrid = g;
                        return false;
                    }
                    return true;
                });
            }
        }
        if (!childGrid) return;
        host = childGrid;
        wrapper = makeZeroWrapper();
        childGrid.Children().InsertAt(0, wrapper);
    } else if (g_isShellHost && target.try_as<wuxc::Control>()) {
        wuxc::Grid childGrid{nullptr};
        ForEachDescendant(target, 5, [&childGrid](wux::FrameworkElement const& el) {
            if (childGrid) return false;
            auto cls = winrt::get_class_name(el);
            std::wstring_view view(cls);
            if (view.find(L"ItemsPresenter") != std::wstring_view::npos ||
                view.find(L"ScrollContentPresenter") != std::wstring_view::npos) {
                return false;
            }
            if (auto g = el.try_as<wuxc::Grid>()) {
                childGrid = g;
                return false;
            }
            return true;
        });
        if (!childGrid) return;
        host = childGrid;
        wrapper = makeZeroWrapper();
        childGrid.Children().InsertAt(0, wrapper);
    } else {
        return;
    }

    SwitcherSurface* added = nullptr;
    {
        std::lock_guard lock(g_taskViewMutex);
        auto& s = g_switcherSurfaces.emplace_back();
        s.thread = thread;
        s.kind = kind;
        s.isSibling = isSibling;
        s.container = winrt::make_weak(container);
        s.target = winrt::make_weak(target);
        s.host = winrt::make_weak(host);
        s.wrapper = wrapper;
        s.surface = std::move(surf);
        s.fallbackRadius = (kind == SwitcherKind::Preview || kind == SwitcherKind::Menu) ? 8.0f : 12.0f;
        added = &s;
    }

    if (target.try_as<wuxc::Border>()) {
        added->bgDp = wuxc::Border::BackgroundProperty();
        added->borderDp = wuxc::Border::BorderBrushProperty();
    } else if (target.try_as<wuxc::Grid>()) {
        added->bgDp = wuxc::Panel::BackgroundProperty();
        added->borderDp = wuxc::Grid::BorderBrushProperty();
    } else if (target.try_as<wuxc::Panel>()) {
        added->bgDp = wuxc::Panel::BackgroundProperty();
    } else if (target.try_as<wuxs::Shape>()) {
        added->bgDp = wuxs::Shape::FillProperty();
        added->borderDp = wuxs::Shape::StrokeProperty();
    } else if (target.try_as<wuxc::Control>()) {
        added->bgDp = wuxc::Control::BackgroundProperty();
        added->borderDp = wuxc::Control::BorderBrushProperty();
    }

    auto clearDp = [&](wux::DependencyProperty const& dp, wf::IInspectable& saved, int64_t& token) {
        if (!dp) return;
        saved = target.ReadLocalValue(dp);
        target.SetValue(dp, wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
        token = target.RegisterPropertyChangedCallback(
            dp, [weak = winrt::make_weak(target), kind](wux::DependencyObject const&,
                                                        wux::DependencyProperty const& changed) {
                bool on = SwitcherKindEnabled(kind);
                if (g_unloading || !on) return;
                Try([&] {
                    auto el = weak.get();
                    if (!el) return;
                    if (auto brush = el.GetValue(changed).try_as<wuxm::Brush>();
                        IsVisibleBrush(brush)) {
                        el.SetValue(changed, wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
                    }
                });
            });
    };
    if (g_isShellHost && kind == SwitcherKind::Menu) {
        if (added->bgDp) added->originalBg = target.ReadLocalValue(added->bgDp);
        clearDp(added->borderDp, added->originalBorder, added->borderToken);
    } else {
        clearDp(added->bgDp, added->originalBg, added->bgToken);
        clearDp(added->borderDp, added->originalBorder, added->borderToken);
    }
    // For Hidden Icons Overflow (^), clear opaque native plates; for ShellExperienceHost Jump Lists,
    // keep Windows' native HostBackdrop AcrylicBrush alive and clear only non-Acrylic solid plates.
    if (g_isShellHost || kind == SwitcherKind::TrayOverflow) {
        auto shouldClear = [](wuxm::Brush const& br) {
            if (!IsVisibleBrush(br)) return false;
            if (g_isShellHost && IsAcrylicBrush(br)) return false;
            return true;
        };
        auto clearNativePlate = [shouldClear](wux::FrameworkElement const& el) {
            if (!el || el.Name() == kSwitcherSurfaceName) return;
            if (auto b = el.try_as<wuxc::Border>()) {
                if (shouldClear(b.Background())) b.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
                if (IsVisibleBrush(b.BorderBrush())) b.BorderBrush(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
            } else if (auto g = el.try_as<wuxc::Grid>()) {
                if (shouldClear(g.Background())) g.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
                if (IsVisibleBrush(g.BorderBrush())) g.BorderBrush(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
            } else if (auto p = el.try_as<wuxc::Panel>()) {
                if (shouldClear(p.Background())) p.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
            } else if (auto r = el.try_as<wuxs::Rectangle>()) {
                if (shouldClear(r.Fill())) r.Fill(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
            } else if (auto c = el.try_as<wuxc::Control>()) {
                if (shouldClear(c.Background())) c.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
                if (IsVisibleBrush(c.BorderBrush())) c.BorderBrush(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
            }
        };
        wux::DependencyObject up = wuxm::VisualTreeHelper::GetParent(target);
        for (int lv = 0; lv < 4 && up; lv++) {
            if (auto fe = up.try_as<wux::FrameworkElement>()) clearNativePlate(fe);
            up = wuxm::VisualTreeHelper::GetParent(up);
        }
        auto walkRoot = g_isShellHost ? container : target;
        ForEachDescendant(walkRoot, 7, [&](wux::FrameworkElement const& el) {
            if (el.Name() == kSwitcherSurfaceName) return false;
            auto cls = winrt::get_class_name(el);
            std::wstring_view view(cls);
            if (view.find(L"ItemsPresenter") != std::wstring_view::npos ||
                view.find(L"ScrollContentPresenter") != std::wstring_view::npos ||
                view.find(L"ListViewItem") != std::wstring_view::npos ||
                view.find(L"GridViewItem") != std::wstring_view::npos ||
                view.find(L"Button") != std::wstring_view::npos ||
                view.find(L"TextBlock") != std::wstring_view::npos ||
                view.find(L"Image") != std::wstring_view::npos ||
                view.find(L"Icon") != std::wstring_view::npos) {
                return false;
            }
            if (el != target) clearNativePlate(el);
            return true;
        });
    }

    // When placed as a sibling in target's parent Grid, mirror target's live
    // Composition Opacity and Visibility so Task View / Switcher fade-in and
    // 3-finger swipe fade-out transitions never snap off abruptly.
    if (isSibling && added->surface.root) {
        Try([&] {
            auto surfVisual = wuxh::ElementCompositionPreview::GetElementVisual(added->surface.root);
            auto targetVisual = wuxh::ElementCompositionPreview::GetElementVisual(target);
            auto opExpr = surfVisual.Compositor().CreateExpressionAnimation(L"target.Opacity");
            opExpr.SetReferenceParameter(L"target", targetVisual);
            surfVisual.StartAnimation(L"Opacity", opExpr);
        }, L"Switcher sibling opacity");
        added->surface.root.Visibility(target.Visibility());
        added->visToken = target.RegisterPropertyChangedCallback(
            wux::UIElement::VisibilityProperty(),
            [weakSurf = winrt::make_weak(added->surface.root)](
                wux::DependencyObject const& sender, wux::DependencyProperty const&) {
                if (g_unloading) return;
                Try([&] {
                    if (auto s = weakSurf.get()) {
                        if (auto t = sender.try_as<wux::UIElement>()) {
                            if (s.Visibility() != t.Visibility()) s.Visibility(t.Visibility());
                        }
                    }
                });
            });
    }

    // Also mirror live Opacity animations on the original background Brush
    // (if Windows fades the brush directly rather than target.Opacity).
    if (auto origBrush = added->originalBg ? added->originalBg.try_as<wuxm::Brush>() : nullptr) {
        added->brushOpToken = origBrush.RegisterPropertyChangedCallback(
            wuxm::Brush::OpacityProperty(),
            [weakBlur = winrt::make_weak(added->surface.blurHost),
             weakFull = winrt::make_weak(added->surface.fullFill),
             weakFill = winrt::make_weak(added->surface.fill)](
                wux::DependencyObject const& sender, wux::DependencyProperty const&) {
                if (g_unloading) return;
                Try([&] {
                    if (auto b = sender.try_as<wuxm::Brush>()) {
                        double op = b.Opacity();
                        if (auto bh = weakBlur.get()) bh.Opacity(op);
                        if (auto ff = weakFull.get()) ff.Opacity(op);
                        if (auto f = weakFill.get()) f.Opacity(op);
                    }
                });
            });
    }

    auto weakTarget = winrt::make_weak(target);
    auto onResized = [weakTarget, thread](wf::IInspectable const&,
                                          wux::SizeChangedEventArgs const&) {
        if (g_unloading) return;
        auto el = weakTarget.get();
        if (!el) return;
        SwitcherSurface* found = nullptr;
        {
            std::lock_guard lock(g_taskViewMutex);
            for (auto& s : g_switcherSurfaces) {
                if (s.thread == thread && s.target.get() == el) {
                    found = &s;
                    break;
                }
            }
        }
        if (found) {
            Try([&] {
                ShapeSwitcherSurface(*found);
                if (SwitcherUsesLiquidGlass(found->kind) && g_glassActive) {
                    found->glass.dirty = true;
                    UpdateSwitcherGlass(*found);
                }
            });
        }
    };
    added->sizeChanged = target.SizeChanged(winrt::auto_revoke, onResized);
    if (wrapper && host && host != target) {
        added->hostSizeChanged = host.SizeChanged(winrt::auto_revoke, onResized);
    }
    added->themeChanged = target.ActualThemeChanged(
        winrt::auto_revoke,
        [weakTarget, thread](wux::FrameworkElement const&, wf::IInspectable const&) {
            if (g_unloading) return;
            auto el = weakTarget.get();
            if (!el) return;
            SwitcherSurface* found = nullptr;
            {
                std::lock_guard lock(g_taskViewMutex);
                for (auto& s : g_switcherSurfaces) {
                    if (s.thread == thread && s.target.get() == el) {
                        found = &s;
                        break;
                    }
                }
            }
            if (found) Try([&] { ApplySwitcherLook(*found); });
        });

    ApplySwitcherLook(*added);
}


// =============================================================================
// APP PREVIEW CARD STYLING (ALT+TAB & TASK VIEW: LIGHT/DARK/GLASS + CUSTOM IMAGE)
// =============================================================================

struct SwitcherCardOverride {
    DWORD thread = 0;
    winrt::weak_ref<wux::FrameworkElement> element;
    wux::DependencyProperty dp{nullptr};
    wf::IInspectable original{nullptr};
};

constexpr PCWSTR kSwitcherSelOverlayName = L"MacDockSelBorderOverlay";

struct SwitcherCardOverlay {
    DWORD thread = 0;
    winrt::weak_ref<wuxc::Panel> parent;
    winrt::weak_ref<wuxc::Grid> overlay;
};

struct SwitcherCardItemHook {
    DWORD thread = 0;
    winrt::weak_ref<wux::FrameworkElement> item;
    wux::UIElement::GotFocus_revoker gotFocus;
    wux::UIElement::LostFocus_revoker lostFocus;
};

struct SwitcherCardHost {
    DWORD thread = 0;
    winrt::weak_ref<wux::FrameworkElement> root;
    bool isTaskView = false;
    wux::FrameworkElement::LayoutUpdated_revoker layoutUpdated;
    winrt::weak_ref<wuxc::Primitives::Selector> selector;
    wuxc::Primitives::Selector::SelectionChanged_revoker selectionChanged;
    uint64_t lastGen = 0;
};

struct SwitcherCardBrushCache {
    uint64_t keyHash = 0;
    BgImageSpec imgSpec;
    bool imgActive = false;
    bool imgIsLight = false;
    Color selBorderColor{};
    SwitcherCardBorderStyle borderStyle = SwitcherCardBorderStyle::LiquidGlass;
    int borderThickness = 3;
    wuxm::Brush bgBrush{nullptr};
    wuxm::SolidColorBrush rimBrush{nullptr};
    wuxm::SolidColorBrush titleBrush{nullptr};
    wuxm::SolidColorBrush selBorderBrush{nullptr};
};

[[clang::no_destroy]] std::list<SwitcherCardOverride> g_switcherCardOverrides;
[[clang::no_destroy]] std::list<SwitcherCardOverlay> g_switcherCardOverlays;
[[clang::no_destroy]] std::list<SwitcherCardItemHook> g_switcherCardItemHooks;
[[clang::no_destroy]] std::list<SwitcherCardHost> g_switcherCardHosts;
thread_local bool g_applyingSwitcherCards = false;
thread_local SwitcherCardBrushCache g_cardBrushCache;

void SetSwitcherCardProp(DWORD thread, wux::FrameworkElement const& el,
                         wux::DependencyProperty const& dp, wf::IInspectable const& val) {
    if (!el || !dp) return;
    bool saved = false;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto const& o : g_switcherCardOverrides) {
            if (o.thread == thread && o.dp == dp && o.element.get() == el) {
                saved = true;
                break;
            }
        }
        if (!saved) {
            auto orig = el.ReadLocalValue(dp);
            if (orig == wux::DependencyProperty::UnsetValue()) orig = nullptr;
            g_switcherCardOverrides.push_back({thread, winrt::make_weak(el), dp, orig});
        }
    }
    if (!val) el.ClearValue(dp);
    else el.SetValue(dp, val);
}

void RemoveSwitcherCardOverlaysOnThread() {
    DWORD thread = GetCurrentThreadId();
    std::list<SwitcherCardOverlay> toRemove;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto it = g_switcherCardOverlays.begin(); it != g_switcherCardOverlays.end();) {
            auto next = std::next(it);
            if (it->thread == thread) toRemove.splice(toRemove.end(), g_switcherCardOverlays, it);
            it = next;
        }
    }
    for (auto const& ov : toRemove) {
        if (auto p = ov.parent.get()) {
            if (auto g = ov.overlay.get()) {
                Try([&] {
                    uint32_t idx = 0;
                    if (p.Children().IndexOf(g, idx)) {
                        p.Children().RemoveAt(idx);
                    }
                });
            }
        }
    }
}

void RestoreSwitcherCardOverridesOnThread() {
    DWORD thread = GetCurrentThreadId();
    RemoveSwitcherCardOverlaysOnThread();
    std::list<SwitcherCardItemHook> itemHooks;
    std::list<SwitcherCardOverride> toRestore;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto it = g_switcherCardItemHooks.begin(); it != g_switcherCardItemHooks.end();) {
            auto next = std::next(it);
            if (it->thread == thread) itemHooks.splice(itemHooks.end(), g_switcherCardItemHooks, it);
            it = next;
        }
        for (auto it = g_switcherCardOverrides.begin(); it != g_switcherCardOverrides.end();) {
            auto next = std::next(it);
            if (it->thread == thread) toRestore.splice(toRestore.end(), g_switcherCardOverrides, it);
            it = next;
        }
    }
    for (auto& ih : itemHooks) {
        ih.gotFocus.revoke();
        ih.lostFocus.revoke();
    }
    for (auto const& o : toRestore) {
        if (auto el = o.element.get()) {
            Try([&] {
                if (o.original) el.SetValue(o.dp, o.original);
                else el.ClearValue(o.dp);
            });
        }
    }
    g_cardBrushCache = {};
}

void PutBackSwitcherCardHosts() {
    DWORD thread = GetCurrentThreadId();
    std::list<SwitcherCardHost> mine;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto it = g_switcherCardHosts.begin(); it != g_switcherCardHosts.end();) {
            auto next = std::next(it);
            if (it->thread == thread) mine.splice(mine.end(), g_switcherCardHosts, it);
            it = next;
        }
    }
    for (auto& h : mine) {
        h.layoutUpdated.revoke();
        h.selectionChanged.revoke();
    }
    RestoreSwitcherCardOverridesOnThread();
}

void ResolveSwitcherCardPalette(wux::FrameworkElement const& refEl, Color& outBg, Color& outRim,
                                Color& outTitle, Color& outSelBorder, bool& outApplyCard,
                                bool& outApplyBorder, bool& outCardLight) {
    BgImageSpec const& cardImg = EffectiveSwitcherCardBgImage();
    outApplyCard = (g_settings.switcherCardStyle != SwitcherCardStyle::WindowsDefault) ||
                   cardImg.Active();
    outApplyBorder = (g_settings.switcherCardBorder != SwitcherCardBorder::WindowsDefault);
    bool sysLight = SystemIsLight(refEl);
    bool cardLight = false;
    bool glassCard = false;
    BYTE alpha = (BYTE)std::clamp((int)std::lround(g_settings.switcherCardOpacity * 255.0f / 100.0f),
                                  26, 255);

    switch (g_settings.switcherCardStyle) {
        case SwitcherCardStyle::Light:
            cardLight = true;
            glassCard = IsGlobalGlass() || g_settings.switcherCardOpacity < 98;
            outBg = Color{alpha, 248, 250, 255};
            break;
        case SwitcherCardStyle::Dark:
            cardLight = false;
            glassCard = IsGlobalGlass() || g_settings.switcherCardOpacity < 98;
            outBg = Color{alpha, 28, 30, 36};
            break;
        case SwitcherCardStyle::Custom: {
            auto [r, g, b] = g_settings.switcherCardColor;
            cardLight = IsLightColor(r, g, b);
            glassCard = IsGlobalGlass() || g_settings.switcherCardOpacity < 98;
            outBg = Color{alpha, r, g, b};
            break;
        }
        case SwitcherCardStyle::WindowsDefault:
        case SwitcherCardStyle::Sync:
        default: {
            switch (EffectiveGlobalAppearance()) {
                case GlobalAppearance::LightGlass:
                    cardLight = true;
                    glassCard = true;
                    outBg = Color{alpha, 248, 250, 255};
                    break;
                case GlobalAppearance::DarkGlass:
                    cardLight = false;
                    glassCard = true;
                    outBg = Color{alpha, 28, 30, 36};
                    break;
                case GlobalAppearance::Light:
                    cardLight = true;
                    outBg = Color{252, 246, 247, 251};
                    break;
                case GlobalAppearance::Dark:
                    cardLight = false;
                    outBg = Color{252, 30, 31, 36};
                    break;
                case GlobalAppearance::Auto:
                default:
                    cardLight = sysLight;
                    glassCard = true;
                    outBg = cardLight ? Color{alpha, 248, 250, 255} : Color{alpha, 28, 30, 36};
                    break;
            }
            break;
        }
    }

    if (cardImg.Active()) {
        bool imgLight = cardLight;
        if (SampleBgImageIsLight(cardImg, 1.45f, imgLight)) {
            if (cardImg.solid || cardImg.opacity >= 45) cardLight = imgLight;
        }
    }

    outCardLight = cardLight;
    outRim = cardLight ? Color{(BYTE)(glassCard ? 46 : 36), 0, 0, 0}
                       : Color{(BYTE)(glassCard ? 52 : 38), 255, 255, 255};
    outTitle = cardLight ? Color{255, 22, 24, 30} : Color{255, 246, 248, 252};

    if (g_settings.switcherCardBorder == SwitcherCardBorder::Custom) {
        auto [r, g, b] = g_settings.switcherCardBorderColor;
        outSelBorder = Color{255, r, g, b};
    } else if (g_settings.switcherCardBorder == SwitcherCardBorder::Sync) {
        outSelBorder = cardLight ? Color{230, 48, 114, 232} : Color{235, 234, 238, 250};
    } else {
        outSelBorder = DockBadgeAccentColor(cardLight);
    }
}

void EnsureCardBrushes(Color cardBg, Color cardRim, Color cardTitle, Color selBorder) {
    BgImageSpec const& cardImg = EffectiveSwitcherCardBgImage();
    bool imgActive = cardImg.Active();
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(((uint64_t)cardBg.A << 24) | ((uint64_t)cardBg.R << 16) | ((uint64_t)cardBg.G << 8) | cardBg.B);
    mix(((uint64_t)cardRim.A << 24) | ((uint64_t)cardRim.R << 16) | ((uint64_t)cardRim.G << 8) | cardRim.B);
    mix(((uint64_t)cardTitle.A << 24) | ((uint64_t)cardTitle.R << 16) | ((uint64_t)cardTitle.G << 8) | cardTitle.B);
    mix(((uint64_t)selBorder.A << 24) | ((uint64_t)selBorder.R << 16) | ((uint64_t)selBorder.G << 8) | selBorder.B);
    mix((uint64_t)g_settings.switcherCardBorderStyle);
    mix((uint64_t)g_settings.switcherCardBorderThickness);
    mix((uint64_t)g_settings.switcherCardBorder);
    mix(g_settings.switcherCardBorderColor2Custom
            ? (1ull | ((uint64_t)g_settings.switcherCardBorderColor2[0] << 8) |
               ((uint64_t)g_settings.switcherCardBorderColor2[1] << 16) |
               ((uint64_t)g_settings.switcherCardBorderColor2[2] << 24))
            : 0ull);
    mix(imgActive ? 1ull : 0ull);

    if (g_cardBrushCache.bgBrush && g_cardBrushCache.keyHash == h &&
        g_cardBrushCache.imgActive == imgActive && (!imgActive || g_cardBrushCache.imgSpec == cardImg)) {
        return;
    }

    g_cardBrushCache.keyHash = h;
    g_cardBrushCache.imgSpec = cardImg;
    g_cardBrushCache.imgActive = imgActive;
    g_cardBrushCache.selBorderColor = selBorder;
    g_cardBrushCache.borderStyle = g_settings.switcherCardBorderStyle;
    g_cardBrushCache.borderThickness = g_settings.switcherCardBorderThickness;
    g_cardBrushCache.rimBrush = wuxm::SolidColorBrush(cardRim);
    g_cardBrushCache.titleBrush = wuxm::SolidColorBrush(cardTitle);
    g_cardBrushCache.selBorderBrush = wuxm::SolidColorBrush(selBorder);
    g_cardBrushCache.bgBrush = nullptr;

    if (imgActive) {
        Try([&] {
            constexpr int kCW = 320, kCH = 220;
            std::vector<BYTE> px;
            if (RenderFocalBgImage(cardImg, kCW, kCH, px, true)) {
                if (!cardImg.solid && cardImg.KeepGlassOverlay() && EnsureGdiplus()) {
                    namespace gp = Gdiplus;
                    gp::Bitmap bmp(kCW, kCH, kCW * 4, PixelFormat32bppPARGB, px.data());
                    gp::Graphics g(&bmp);
                    BYTE veilA = (BYTE)std::clamp((int)cardBg.A * 45 / 100, 18, 120);
                    gp::SolidBrush veil(gp::Color(veilA, cardBg.R, cardBg.G, cardBg.B));
                    g.FillRectangle(&veil, 0, 0, kCW, kCH);
                }
                if (auto imgSrc = BitmapFromPixels(kCW, kCH, px)) {
                    wuxm::ImageBrush ib;
                    ib.ImageSource(imgSrc);
                    ib.Stretch(wuxm::Stretch::UniformToFill);
                    g_cardBrushCache.bgBrush = ib;
                }
            }
        }, L"Switcher card image");
    }

    // Use a clean translucent SolidColorBrush (not nested AcrylicBrush which falls back to opaque
    // grey inside virtualized Alt+Tab items) so the blurred Alt+Tab glass glows through white/dark cards!
    if (!g_cardBrushCache.bgBrush) {
        g_cardBrushCache.bgBrush = wuxm::SolidColorBrush(cardBg);
    }
}

void ApplySwitcherCardsAndLayout(wux::FrameworkElement const& root, bool isTaskView) {
    if (g_unloading || g_isShellHost || g_applyingSwitcherCards || !root) return;
    bool wantCardStyle = (g_settings.switcherCardStyle != SwitcherCardStyle::WindowsDefault) ||
                         (g_settings.switcherCardBorder != SwitcherCardBorder::WindowsDefault) ||
                         EffectiveSwitcherCardBgImage().Active();
    if (!wantCardStyle) return;

    g_applyingSwitcherCards = true;
    struct Guard { ~Guard() { g_applyingSwitcherCards = false; } } guard;
    DWORD thread = GetCurrentThreadId();

    wux::FrameworkElement listScope = root;
    if (isTaskView) {
        bool foundSwitchList = false;
        ForEachDescendant(root, 6, [&](wux::FrameworkElement const& el) {
            if (el.Name() == L"VirtualDesktopBar") return false;
            if (el.Name() == L"SwitchItemListControl") {
                listScope = el;
                foundSwitchList = true;
                return false;
            }
            return true;
        });
        // On an empty desktop (no open windows), SwitchItemListControl is absent — never fall back
        // to taskViewRoot or we would walk into VirtualDesktopBar and disrupt desktop hover / X buttons!
        if (!foundSwitchList) return;
    }

    Color cardBg{}, cardRim{}, cardTitle{}, selBorder{};
    bool applyCard = false, applyBorder = false, cardLight = false;
    ResolveSwitcherCardPalette(listScope, cardBg, cardRim, cardTitle, selBorder, applyCard,
                               applyBorder, cardLight);
    EnsureCardBrushes(cardBg, cardRim, cardTitle, selBorder);

    wux::ElementTheme wantTheme =
        cardLight ? wux::ElementTheme::Light : wux::ElementTheme::Dark;
    if (applyCard && listScope.RequestedTheme() != wantTheme) {
        SetSwitcherCardProp(thread, listScope, wux::FrameworkElement::RequestedThemeProperty(),
                            winrt::box_value(wantTheme));
    }

    wux::CornerRadius cardCr{(double)g_settings.switcherCardRoundness,
                             (double)g_settings.switcherCardRoundness,
                             (double)g_settings.switcherCardRoundness,
                             (double)g_settings.switcherCardRoundness};

    wuxm::SolidColorBrush clearBr(Color{0, 0, 0, 0});
    wux::Thickness zeroThick{0, 0, 0, 0};

    SwitcherCardBorderStyle bStyle = g_settings.switcherCardBorderStyle;
    double bThick = (double)std::clamp(g_settings.switcherCardBorderThickness, 1, 6);
    double cardR = (double)std::clamp(g_settings.switcherCardRoundness, 0, 20);
    if (!applyCard) cardR = 8.0;  // match Windows 11 default Alt+Tab card corner radius

    // Fallback focus visual (used only if an item lacks an overlay host panel)
    wuxm::Brush fallbackPrimBr = g_cardBrushCache.selBorderBrush;
    wux::Thickness fallbackPrimThick{bThick, bThick, bThick, bThick};
    wux::Thickness fallbackFocusMargin{-1, -1, -1, -1};

    // All 7 border styles render their exact multi-layer geometry inside the card's
    // WinRT XAML overlay so Alt+Tab & 3-finger swipes stay 1:1 with zero clunky native focus box.
    bool styleUsesOverlay = applyBorder;

    // Build a signature key so overlays only rebuild when style/color/thickness/radius/theme changes
    uint64_t overlaySig = g_cardBrushCache.keyHash ^ ((uint64_t)(int)cardR << 40) ^
                          (cardLight ? 0x9E3779B97F4A7C15ull : 0ull);

    // Wire parent Selector::SelectionChanged once per SwitcherCardHost so 3-finger swipes update instantly
    if (applyBorder) {
        wuxc::Primitives::Selector foundSelector{nullptr};
        if (auto s0 = listScope.try_as<wuxc::Primitives::Selector>()) {
            foundSelector = s0;
        } else {
            ForEachDescendant(listScope, 6, [&](wux::FrameworkElement const& el) {
                if (!foundSelector) {
                    if (auto s1 = el.try_as<wuxc::Primitives::Selector>()) {
                        foundSelector = s1;
                        return false;
                    }
                }
                return !foundSelector;
            });
        }
        if (foundSelector) {
            std::lock_guard lock(g_taskViewMutex);
            for (auto& h : g_switcherCardHosts) {
                if (h.thread == thread && h.root.get() == root) {
                    if (h.selector.get() != foundSelector) {
                        h.selectionChanged.revoke();
                        h.selector = winrt::make_weak(foundSelector);
                        auto weakRoot = winrt::make_weak(root);
                        h.selectionChanged = foundSelector.SelectionChanged(
                            winrt::auto_revoke,
                            [weakRoot, isTaskView](wf::IInspectable const&,
                                                   wuxc::SelectionChangedEventArgs const&) {
                                if (g_unloading || g_applyingSwitcherCards) return;
                                if (auto r = weakRoot.get()) {
                                    Try([&] { ApplySwitcherCardsAndLayout(r, isTaskView); });
                                }
                            });
                    }
                    break;
                }
            }
        }
    }

    auto populateOverlay = [&](wuxc::Grid const& ov) {
        ov.Children().Clear();
        ov.Tag(winrt::box_value(overlaySig));
        double innerR = std::max(0.0, cardR);
        wuxm::SolidColorBrush accentBr(Color{255, selBorder.R, selBorder.G, selBorder.B});

        auto mixCol = [](Color a, Color b, float t, BYTE alpha) -> Color {
            t = std::clamp(t, 0.0f, 1.0f);
            auto ch = [t](BYTE x, BYTE y) -> BYTE {
                return (BYTE)std::clamp((int)std::lround(x * (1.0f - t) + y * t), 0, 255);
            };
            return Color{alpha, ch(a.R, b.R), ch(a.G, b.G), ch(a.B, b.B)};
        };
        auto shiftHue = [](Color c, float deg, BYTE alpha) -> Color {
            float r = c.R / 255.0f, g = c.G / 255.0f, b = c.B / 255.0f;
            float mx = std::max({r, g, b}), mn = std::min({r, g, b});
            float d = mx - mn;
            float h = 0.0f, s = (mx > 1e-4f) ? (d / mx) : 0.0f, v = mx;
            if (d > 1e-4f) {
                if (mx == r) h = std::fmod((g - b) / d + 6.0f, 6.0f);
                else if (mx == g) h = (b - r) / d + 2.0f;
                else h = (r - g) / d + 4.0f;
                h *= 60.0f;
            }
            if (s < 0.25f) {
                // Ensure monochrome/Sync borders still shimmer with a tasteful prism palette
                s = 0.78f;
                v = std::max(v, 0.92f);
                h = 205.0f;
            }
            h = std::fmod(h + deg + 720.0f, 360.0f);
            float c1 = v * s;
            float x1 = c1 * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
            float m1 = v - c1;
            float rr = 0, gg = 0, bb = 0;
            if (h < 60.0f) { rr = c1; gg = x1; }
            else if (h < 120.0f) { rr = x1; gg = c1; }
            else if (h < 180.0f) { gg = c1; bb = x1; }
            else if (h < 240.0f) { gg = x1; bb = c1; }
            else if (h < 300.0f) { rr = x1; bb = c1; }
            else { rr = c1; bb = x1; }
            auto toB = [](float f) -> BYTE {
                return (BYTE)std::clamp((int)std::lround(f * 255.0f), 0, 255);
            };
            return Color{alpha, toB(rr + m1), toB(gg + m1), toB(bb + m1)};
        };
        auto addStop = [](wuxm::LinearGradientBrush const& br, double off, Color col) {
            wuxm::GradientStop st;
            st.Offset(off);
            st.Color(col);
            br.GradientStops().Append(st);
        };
        Color whiteCol{255, 255, 255, 255};

        if (bStyle == SwitcherCardBorderStyle::LiquidGlass) {
            // 1. Liquid Glass Specular: soft ambient top sheen + 45° diagonal refractive rim + inner catchlight
            wuxm::LinearGradientBrush sheen;
            sheen.StartPoint({0.5f, 0.0f});
            sheen.EndPoint({0.5f, 1.0f});
            addStop(sheen, 0.0, mixCol(selBorder, whiteCol, 0.55f, 44));
            addStop(sheen, 0.34, mixCol(selBorder, whiteCol, 0.30f, 8));
            addStop(sheen, 0.78, Color{0, selBorder.R, selBorder.G, selBorder.B});
            addStop(sheen, 1.0, mixCol(selBorder, whiteCol, 0.45f, 24));

            wuxc::Border wash;
            wash.IsHitTestVisible(false);
            wash.Background(sheen);
            wash.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(wash);

            wuxm::LinearGradientBrush rimGrad;
            rimGrad.StartPoint({0.0f, 0.0f});
            rimGrad.EndPoint({1.0f, 1.0f});
            addStop(rimGrad, 0.00, mixCol(selBorder, whiteCol, 0.78f, 255));
            addStop(rimGrad, 0.24, Color{225, selBorder.R, selBorder.G, selBorder.B});
            addStop(rimGrad, 0.50, mixCol(selBorder, whiteCol, 0.35f, 74));
            addStop(rimGrad, 0.76, Color{220, selBorder.R, selBorder.G, selBorder.B});
            addStop(rimGrad, 1.00, mixCol(selBorder, whiteCol, 0.72f, 252));

            wuxc::Border outerRim;
            outerRim.IsHitTestVisible(false);
            outerRim.BorderBrush(rimGrad);
            outerRim.BorderThickness({bThick, bThick, bThick, bThick});
            outerRim.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(outerRim);

            wuxm::LinearGradientBrush hairGrad;
            hairGrad.StartPoint({0.0f, 0.0f});
            hairGrad.EndPoint({1.0f, 1.0f});
            addStop(hairGrad, 0.00, Color{135, 255, 255, 255});
            addStop(hairGrad, 0.45, Color{18, 255, 255, 255});
            addStop(hairGrad, 1.00, Color{85, 255, 255, 255});

            double inR = std::max(0.0, innerR - bThick);
            wuxc::Border hairRim;
            hairRim.IsHitTestVisible(false);
            hairRim.Margin({bThick, bThick, bThick, bThick});
            hairRim.BorderBrush(hairGrad);
            hairRim.BorderThickness({1.0, 1.0, 1.0, 1.0});
            hairRim.CornerRadius({inR, inR, inR, inR});
            ov.Children().Append(hairRim);
        } else if (bStyle == SwitcherCardBorderStyle::AuroraPrism) {
            // 2. Aurora Prism: iridescent multi-stop prismatic border + subtle diagonal wash
            Color c0, c1, c2, c3;
            if (g_settings.switcherCardBorderColor2Custom) {
                Color sec{255, g_settings.switcherCardBorderColor2[0],
                          g_settings.switcherCardBorderColor2[1],
                          g_settings.switcherCardBorderColor2[2]};
                c0 = Color{255, selBorder.R, selBorder.G, selBorder.B};
                c1 = mixCol(c0, sec, 0.35f, 255);
                c2 = mixCol(c0, sec, 0.72f, 255);
                c3 = sec;
            } else {
                c0 = shiftHue(selBorder, -46.0f, 255);
                c1 = Color{255, selBorder.R, selBorder.G, selBorder.B};
                c2 = shiftHue(selBorder, +48.0f, 255);
                c3 = shiftHue(selBorder, +94.0f, 255);
            }

            wuxm::LinearGradientBrush washGrad;
            washGrad.StartPoint({0.0f, 0.0f});
            washGrad.EndPoint({1.0f, 1.0f});
            addStop(washGrad, 0.00, Color{30, c0.R, c0.G, c0.B});
            addStop(washGrad, 0.50, Color{6, c1.R, c1.G, c1.B});
            addStop(washGrad, 1.00, Color{26, c2.R, c2.G, c2.B});

            wuxc::Border wash;
            wash.IsHitTestVisible(false);
            wash.Background(washGrad);
            wash.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(wash);

            wuxm::LinearGradientBrush prismGrad;
            prismGrad.StartPoint({0.0f, 0.0f});
            prismGrad.EndPoint({1.0f, 1.0f});
            addStop(prismGrad, 0.00, c0);
            addStop(prismGrad, 0.34, c1);
            addStop(prismGrad, 0.68, c2);
            addStop(prismGrad, 1.00, c3);

            wuxc::Border prismRim;
            prismRim.IsHitTestVisible(false);
            prismRim.BorderBrush(prismGrad);
            prismRim.BorderThickness({bThick, bThick, bThick, bThick});
            prismRim.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(prismRim);

            double inR = std::max(0.0, innerR - bThick);
            wuxc::Border innerHighlight;
            innerHighlight.IsHitTestVisible(false);
            innerHighlight.Margin({bThick, bThick, bThick, bThick});
            innerHighlight.BorderBrush(wuxm::SolidColorBrush(Color{92, 255, 255, 255}));
            innerHighlight.BorderThickness({1.0, 1.0, 0.0, 0.0});
            innerHighlight.CornerRadius({inR, inR, inR, inR});
            ov.Children().Append(innerHighlight);
        } else if (bStyle == SwitcherCardBorderStyle::NeonGlow) {
            // 3. Neon Edge Glow: 3-tier concentric inner bloom + razor-bright neon core + hot filament
            wuxc::Border wideBloom;
            wideBloom.IsHitTestVisible(false);
            wideBloom.BorderBrush(wuxm::SolidColorBrush(Color{36, selBorder.R, selBorder.G, selBorder.B}));
            double tWide = bThick + 6.5;
            wideBloom.BorderThickness({tWide, tWide, tWide, tWide});
            wideBloom.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(wideBloom);

            wuxc::Border midBloom;
            midBloom.IsHitTestVisible(false);
            midBloom.BorderBrush(wuxm::SolidColorBrush(Color{92, selBorder.R, selBorder.G, selBorder.B}));
            double tMid = bThick + 3.0;
            midBloom.BorderThickness({tMid, tMid, tMid, tMid});
            midBloom.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(midBloom);

            wuxc::Border neonCore;
            neonCore.IsHitTestVisible(false);
            neonCore.BorderBrush(accentBr);
            neonCore.BorderThickness({bThick, bThick, bThick, bThick});
            neonCore.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(neonCore);

            double filInset = std::max(0.5, bThick * 0.28);
            double filR = std::max(0.0, innerR - filInset);
            wuxc::Border filament;
            filament.IsHitTestVisible(false);
            filament.Margin({filInset, filInset, filInset, filInset});
            filament.BorderBrush(wuxm::SolidColorBrush(mixCol(selBorder, whiteCol, 0.74f, 220)));
            filament.BorderThickness({1.0, 1.0, 1.0, 1.0});
            filament.CornerRadius({filR, filR, filR, filR});
            ov.Children().Append(filament);
        } else if (bStyle == SwitcherCardBorderStyle::FloatingPill) {
            // 4. Floating Focus Pill: whisper perimeter rim + soft bottom up-glow + single crisp capsule
            wuxc::Border whisperRim;
            whisperRim.IsHitTestVisible(false);
            whisperRim.BorderBrush(wuxm::SolidColorBrush(Color{112, selBorder.R, selBorder.G, selBorder.B}));
            whisperRim.BorderThickness({1.0, 1.0, 1.0, 1.0});
            whisperRim.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(whisperRim);

            wuxm::LinearGradientBrush botGlow;
            botGlow.StartPoint({0.5f, 0.0f});
            botGlow.EndPoint({0.5f, 1.0f});
            addStop(botGlow, 0.0, Color{0, selBorder.R, selBorder.G, selBorder.B});
            addStop(botGlow, 1.0, Color{72, selBorder.R, selBorder.G, selBorder.B});

            wuxc::Border botWash;
            botWash.IsHitTestVisible(false);
            botWash.Height(26.0);
            botWash.VerticalAlignment(wux::VerticalAlignment::Bottom);
            botWash.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
            botWash.Background(botGlow);
            botWash.CornerRadius({0.0, 0.0, innerR, innerR});
            ov.Children().Append(botWash);

            double pillH = std::max(3.5, bThick + 1.5);
            wuxm::LinearGradientBrush pillGrad;
            pillGrad.StartPoint({0.0f, 0.5f});
            pillGrad.EndPoint({1.0f, 0.5f});
            addStop(pillGrad, 0.0, Color{245, selBorder.R, selBorder.G, selBorder.B});
            addStop(pillGrad, 0.5, mixCol(selBorder, whiteCol, 0.42f, 255));
            addStop(pillGrad, 1.0, Color{245, selBorder.R, selBorder.G, selBorder.B});

            wuxc::Border pill;
            pill.IsHitTestVisible(false);
            pill.Height(pillH);
            pill.Width(78.0);
            pill.Margin({0.0, 0.0, 0.0, 7.0});
            pill.HorizontalAlignment(wux::HorizontalAlignment::Center);
            pill.VerticalAlignment(wux::VerticalAlignment::Bottom);
            pill.Background(pillGrad);
            pill.CornerRadius({pillH * 0.5, pillH * 0.5, pillH * 0.5, pillH * 0.5});
            ov.Children().Append(pill);
        } else if (bStyle == SwitcherCardBorderStyle::SideRails) {
            // 5. Side Focus Rails: architectural left & right glowing light rails + soft inward bleed
            wuxc::Border guideRim;
            guideRim.IsHitTestVisible(false);
            guideRim.BorderBrush(wuxm::SolidColorBrush(Color{84, selBorder.R, selBorder.G, selBorder.B}));
            guideRim.BorderThickness({1.0, 1.0, 1.0, 1.0});
            guideRim.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(guideRim);

            wuxm::LinearGradientBrush leftBleedGrad;
            leftBleedGrad.StartPoint({0.0f, 0.5f});
            leftBleedGrad.EndPoint({1.0f, 0.5f});
            addStop(leftBleedGrad, 0.0, Color{76, selBorder.R, selBorder.G, selBorder.B});
            addStop(leftBleedGrad, 1.0, Color{0, selBorder.R, selBorder.G, selBorder.B});

            wuxc::Border leftBleed;
            leftBleed.IsHitTestVisible(false);
            leftBleed.Width(20.0);
            leftBleed.HorizontalAlignment(wux::HorizontalAlignment::Left);
            leftBleed.VerticalAlignment(wux::VerticalAlignment::Stretch);
            leftBleed.Background(leftBleedGrad);
            leftBleed.CornerRadius({innerR, 0.0, 0.0, innerR});
            ov.Children().Append(leftBleed);

            wuxm::LinearGradientBrush rightBleedGrad;
            rightBleedGrad.StartPoint({1.0f, 0.5f});
            rightBleedGrad.EndPoint({0.0f, 0.5f});
            addStop(rightBleedGrad, 0.0, Color{76, selBorder.R, selBorder.G, selBorder.B});
            addStop(rightBleedGrad, 1.0, Color{0, selBorder.R, selBorder.G, selBorder.B});

            wuxc::Border rightBleed;
            rightBleed.IsHitTestVisible(false);
            rightBleed.Width(20.0);
            rightBleed.HorizontalAlignment(wux::HorizontalAlignment::Right);
            rightBleed.VerticalAlignment(wux::VerticalAlignment::Stretch);
            rightBleed.Background(rightBleedGrad);
            rightBleed.CornerRadius({0.0, innerR, innerR, 0.0});
            ov.Children().Append(rightBleed);

            wuxm::LinearGradientBrush railGrad;
            railGrad.StartPoint({0.5f, 0.0f});
            railGrad.EndPoint({0.5f, 1.0f});
            addStop(railGrad, 0.00, Color{95, selBorder.R, selBorder.G, selBorder.B});
            addStop(railGrad, 0.25, Color{255, selBorder.R, selBorder.G, selBorder.B});
            addStop(railGrad, 0.50, mixCol(selBorder, whiteCol, 0.36f, 255));
            addStop(railGrad, 0.75, Color{255, selBorder.R, selBorder.G, selBorder.B});
            addStop(railGrad, 1.00, Color{95, selBorder.R, selBorder.G, selBorder.B});

            double railW = std::max(3.0, bThick + 0.5);
            for (auto ha : {wux::HorizontalAlignment::Left, wux::HorizontalAlignment::Right}) {
                wuxc::Border rail;
                rail.IsHitTestVisible(false);
                rail.Width(railW);
                rail.Margin({3.0, 18.0, 3.0, 18.0});
                rail.HorizontalAlignment(ha);
                rail.VerticalAlignment(wux::VerticalAlignment::Stretch);
                rail.Background(railGrad);
                rail.CornerRadius({railW * 0.5, railW * 0.5, railW * 0.5, railW * 0.5});
                ov.Children().Append(rail);
            }
        } else if (bStyle == SwitcherCardBorderStyle::ProViewfinder) {
            // 6. Pro Viewfinder: faint HUD guide + 4 sculpted corner brackets with smooth rounded tips
            wuxc::Border guide;
            guide.IsHitTestVisible(false);
            guide.BorderBrush(wuxm::SolidColorBrush(Color{56, selBorder.R, selBorder.G, selBorder.B}));
            guide.BorderThickness({1.0, 1.0, 1.0, 1.0});
            guide.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(guide);

            float A    = (float)(20.0 + bThick * 2.2);
            float t    = std::max(1.0f, (float)bThick);
            float capR = t * 0.5f;
            float rOut = std::clamp((float)innerR, 0.0f, std::min(A * 0.55f, std::max(0.0f, A - capR - 2.0f)));
            float rIn  = std::max(0.0f, rOut - t);
            constexpr float kC = 0.55228475f;
            wuxm::SolidColorBrush crispCornerBr(mixCol(selBorder, whiteCol, 0.20f, 255));

            auto addCorner = [&](wux::HorizontalAlignment ha, wux::VerticalAlignment va,
                                 bool flipX, bool flipY) {
                auto pt = [&](float x, float y) -> wf::Point {
                    return {flipX ? (A - x) : x, flipY ? (A - y) : y};
                };
                wuxm::PolyBezierSegment seg;
                wf::Point cur = pt(A - capR, 0.0f);
                auto addLine = [&](wf::Point dst) {
                    seg.Points().Append(cur);
                    seg.Points().Append(dst);
                    seg.Points().Append(dst);
                    cur = dst;
                };
                auto addCubic = [&](wf::Point c1, wf::Point c2, wf::Point dst) {
                    seg.Points().Append(c1);
                    seg.Points().Append(c2);
                    seg.Points().Append(dst);
                    cur = dst;
                };

                // Semicircular rounded tip at end of horizontal arm
                addCubic(pt(A - capR + capR * kC, 0.0f), pt(A, capR - capR * kC), pt(A, capR));
                addCubic(pt(A, capR + capR * kC), pt(A - capR + capR * kC, t), pt(A - capR, t));

                // Inner horizontal edge -> inner corner
                float innerStart = std::max(rOut, t);
                addLine(pt(innerStart, t));
                if (rIn > 0.05f) {
                    addCubic(pt(rOut - rIn * kC, t), pt(t, rOut - rIn * kC), pt(t, rOut));
                }

                // Inner vertical edge -> semicircular rounded tip at end of vertical arm
                addLine(pt(t, A - capR));
                addCubic(pt(t, A - capR + capR * kC), pt(capR + capR * kC, A), pt(capR, A));
                addCubic(pt(capR - capR * kC, A), pt(0.0f, A - capR + capR * kC), pt(0.0f, A - capR));

                // Outer vertical edge -> outer corner -> closes back to horizontal tip
                addLine(pt(0.0f, rOut));
                if (rOut > 0.05f) {
                    addCubic(pt(0.0f, rOut - rOut * kC), pt(rOut - rOut * kC, 0.0f), pt(rOut, 0.0f));
                }

                wuxm::PathFigure fig;
                fig.StartPoint(pt(A - capR, 0.0f));
                fig.IsClosed(true);
                fig.Segments().Append(seg);

                wuxm::PathGeometry geo;
                geo.Figures().Append(fig);

                wuxs::Path cb;
                cb.IsHitTestVisible(false);
                cb.UseLayoutRounding(false);
                cb.Width(A);
                cb.Height(A);
                cb.HorizontalAlignment(ha);
                cb.VerticalAlignment(va);
                cb.Fill(crispCornerBr);
                cb.Data(geo);
                ov.Children().Append(cb);
            };
            addCorner(wux::HorizontalAlignment::Left,  wux::VerticalAlignment::Top,    false, false);
            addCorner(wux::HorizontalAlignment::Right, wux::VerticalAlignment::Top,    true,  false);
            addCorner(wux::HorizontalAlignment::Left,  wux::VerticalAlignment::Bottom, false, true);
            addCorner(wux::HorizontalAlignment::Right, wux::VerticalAlignment::Bottom, true,  true);
        } else if (bStyle == SwitcherCardBorderStyle::TitaniumChrome) {
            // 7. Titanium Chrome: multi-stop brushed anodized metallic bezel + crisp inner shadow + top gleam
            float tintMix = (g_settings.switcherCardBorder == SwitcherCardBorder::Custom) ? 0.56f
                            : (g_settings.switcherCardBorder == SwitcherCardBorder::Sync) ? 0.08f
                                                                                          : 0.22f;
            Color m0 = mixCol(Color{255, 252, 254, 255}, selBorder, tintMix * 0.6f, 255);
            Color m1 = mixCol(Color{255, 196, 202, 214}, selBorder, tintMix, 255);
            Color m2 = mixCol(Color{255, 68, 72, 84}, selBorder, tintMix * 0.8f, 248);
            Color m3 = mixCol(Color{255, 255, 255, 255}, selBorder, tintMix * 0.5f, 255);
            Color m4 = mixCol(Color{255, 134, 140, 154}, selBorder, tintMix, 250);
            Color m5 = mixCol(Color{255, 232, 237, 246}, selBorder, tintMix * 0.65f, 255);

            double inR = std::max(0.0, innerR - bThick);
            wuxc::Border innerShadow;
            innerShadow.IsHitTestVisible(false);
            innerShadow.Margin({bThick, bThick, bThick, bThick});
            innerShadow.BorderBrush(wuxm::SolidColorBrush(Color{135, 8, 10, 14}));
            innerShadow.BorderThickness({1.0, 1.0, 1.0, 1.0});
            innerShadow.CornerRadius({inR, inR, inR, inR});
            ov.Children().Append(innerShadow);

            wuxm::LinearGradientBrush metalGrad;
            metalGrad.StartPoint({0.0f, 0.0f});
            metalGrad.EndPoint({1.0f, 1.0f});
            addStop(metalGrad, 0.00, m0);
            addStop(metalGrad, 0.20, m1);
            addStop(metalGrad, 0.42, m2);
            addStop(metalGrad, 0.58, m3);
            addStop(metalGrad, 0.80, m4);
            addStop(metalGrad, 1.00, m5);

            wuxc::Border metalRim;
            metalRim.IsHitTestVisible(false);
            metalRim.BorderBrush(metalGrad);
            metalRim.BorderThickness({bThick, bThick, bThick, bThick});
            metalRim.CornerRadius({innerR, innerR, innerR, innerR});
            ov.Children().Append(metalRim);

            wuxm::LinearGradientBrush topGleamGrad;
            topGleamGrad.StartPoint({0.0f, 0.5f});
            topGleamGrad.EndPoint({1.0f, 0.5f});
            addStop(topGleamGrad, 0.0, Color{0, 255, 255, 255});
            addStop(topGleamGrad, 0.5, Color{205, 255, 255, 255});
            addStop(topGleamGrad, 1.0, Color{0, 255, 255, 255});

            double gleamPad = std::max(6.0, innerR);
            wuxc::Border topGleam;
            topGleam.IsHitTestVisible(false);
            topGleam.Height(1.5);
            topGleam.Margin({gleamPad, 0.0, gleamPad, 0.0});
            topGleam.VerticalAlignment(wux::VerticalAlignment::Top);
            topGleam.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
            topGleam.Background(topGleamGrad);
            ov.Children().Append(topGleam);
        }
    };

    ForEachDescendant(listScope, 16, [&](wux::FrameworkElement const& el) {
        if (el.Name() == kSwitcherSurfaceName || el.Name() == kSwitcherSelOverlayName ||
            el.Name() == L"VirtualDesktopBar") return false;
        auto cls = winrt::get_class_name(el);
        std::wstring_view v(cls);
        // Strictly match individual window preview cards (SwitchItemListViewItem / ListViewItem /
        // GridViewItem) and NEVER the SwitchItemList container itself!
        bool isListContainer =
            (v.size() >= 14 && v.compare(v.size() - 14, 14, L"SwitchItemList") == 0) ||
            el.Name() == L"SwitchItemListControl";
        if (isListContainer) return true;
        bool isCardItem =
            (v.find(L"SwitchItemListViewItem") != std::wstring_view::npos) ||
            (bool)el.try_as<wuxc::ListViewItem>() || (bool)el.try_as<wuxc::GridViewItem>();
        if (!isCardItem) return true;

        if (applyCard && el.RequestedTheme() != wantTheme) {
            SetSwitcherCardProp(thread, el, wux::FrameworkElement::RequestedThemeProperty(),
                                winrt::box_value(wantTheme));
        }
        if (applyBorder) {
            // Hook GotFocus/LostFocus once per card so keyboard Alt+Tab & 3-finger swipes sync immediately
            bool hooked = false;
            {
                std::lock_guard lock(g_taskViewMutex);
                g_switcherCardItemHooks.remove_if([thread](auto const& ih) {
                    return ih.thread == thread && !ih.item.get();
                });
                for (auto const& ih : g_switcherCardItemHooks) {
                    if (ih.thread == thread && ih.item.get() == el) {
                        hooked = true;
                        break;
                    }
                }
                if (!hooked) {
                    auto& ih = g_switcherCardItemHooks.emplace_back();
                    ih.thread = thread;
                    ih.item = winrt::make_weak(el);
                    auto weakRoot = winrt::make_weak(root);
                    ih.gotFocus = el.GotFocus(
                        winrt::auto_revoke,
                        [weakRoot, isTaskView](wf::IInspectable const&, wux::RoutedEventArgs const&) {
                            if (g_unloading || g_applyingSwitcherCards) return;
                            if (auto r = weakRoot.get()) {
                                Try([&] { ApplySwitcherCardsAndLayout(r, isTaskView); });
                            }
                        });
                    ih.lostFocus = el.LostFocus(
                        winrt::auto_revoke,
                        [weakRoot, isTaskView](wf::IInspectable const&, wux::RoutedEventArgs const&) {
                            if (g_unloading || g_applyingSwitcherCards) return;
                            if (auto r = weakRoot.get()) {
                                Try([&] { ApplySwitcherCardsAndLayout(r, isTaskView); });
                            }
                        });
                }
            }
        }

        bool isSelected = false;
        if (auto selItem = el.try_as<wuxc::Primitives::SelectorItem>()) {
            if (selItem.IsSelected()) isSelected = true;
        }
        if (!isSelected) {
            if (auto ctrl = el.try_as<wuxc::Control>()) {
                if (ctrl.FocusState() != wux::FocusState::Unfocused) isSelected = true;
            }
        }

        wuxc::Panel overlayHost{nullptr};
        wuxc::Grid existingOverlay{nullptr};

        auto styleInner = [&](wux::FrameworkElement const& child) -> bool {
            if (child.Name() == kSwitcherSurfaceName) return false;
            if (child.Name() == kSwitcherSelOverlayName) {
                existingOverlay = child.try_as<wuxc::Grid>();
                return false;
            }
            auto cName = child.Name();
            std::wstring_view nm(cName);
            auto cCls = winrt::get_class_name(child);
            std::wstring_view cv(cCls);

            // Never touch live DWM window thumbnails, close buttons, app icons, or images.
            if (nm == L"ThumbnailHost" || nm == L"ThumbnailCanvas" ||
                nm.find(L"Close") != std::wstring_view::npos ||
                nm.find(L"Dismiss") != std::wstring_view::npos ||
                cv.find(L"Button") != std::wstring_view::npos ||
                cv.find(L"SwapChain") != std::wstring_view::npos ||
                cv.find(L"Image") != std::wstring_view::npos ||
                cv.find(L"Icon") != std::wstring_view::npos) {
                return false;
            }
            if (!overlayHost) {
                if (auto p = child.try_as<wuxc::Panel>()) {
                    overlayHost = p;
                }
            }
            if (applyCard) {
                if (auto tb = child.try_as<wuxc::TextBlock>()) {
                    if (tb.Foreground() != g_cardBrushCache.titleBrush) {
                        SetSwitcherCardProp(thread, tb, wuxc::TextBlock::ForegroundProperty(),
                                            g_cardBrushCache.titleBrush);
                    }
                    return false;
                }
            }
            if (auto b = child.try_as<wuxc::Border>()) {
                if (nm == L"BackgroundBorder" || (applyCard && IsVisibleBrush(b.Background()))) {
                    if (applyCard) {
                        if (b.Background() != g_cardBrushCache.bgBrush) {
                            SetSwitcherCardProp(thread, b, wuxc::Border::BackgroundProperty(),
                                                g_cardBrushCache.bgBrush);
                        }
                        if (b.BorderBrush() != g_cardBrushCache.rimBrush) {
                            SetSwitcherCardProp(thread, b, wuxc::Border::BorderBrushProperty(),
                                                g_cardBrushCache.rimBrush);
                        }
                        if (b.CornerRadius() != cardCr) {
                            SetSwitcherCardProp(thread, b, wuxc::Border::CornerRadiusProperty(),
                                                winrt::box_value(cardCr));
                        }
                    }
                    return true;
                }
            }
            return true;
        };

        ForEachDescendant(el, 8, styleInner);

        if (applyBorder) {
            if (styleUsesOverlay && overlayHost) {
                // Suppress Windows' flat focus rectangle so our crisp multi-layer XAML overlay renders 1:1
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualPrimaryBrushProperty(),
                                    clearBr);
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualSecondaryBrushProperty(),
                                    clearBr);
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualPrimaryThicknessProperty(),
                                    winrt::box_value(zeroThick));
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualSecondaryThicknessProperty(),
                                    winrt::box_value(zeroThick));
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualMarginProperty(),
                                    winrt::box_value(zeroThick));
            } else {
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualPrimaryBrushProperty(),
                                    fallbackPrimBr);
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualSecondaryBrushProperty(),
                                    clearBr);
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualPrimaryThicknessProperty(),
                                    winrt::box_value(fallbackPrimThick));
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualSecondaryThicknessProperty(),
                                    winrt::box_value(zeroThick));
                SetSwitcherCardProp(thread, el, wux::FrameworkElement::FocusVisualMarginProperty(),
                                    winrt::box_value(fallbackFocusMargin));
            }
        }

        if (styleUsesOverlay && overlayHost) {
            if (!existingOverlay) {
                wuxc::Grid ov;
                ov.Name(kSwitcherSelOverlayName);
                ov.IsHitTestVisible(false);
                ov.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
                ov.VerticalAlignment(wux::VerticalAlignment::Stretch);
                wuxc::Canvas::SetZIndex(ov, 999);
                if (auto gHost = overlayHost.try_as<wuxc::Grid>()) {
                    int rows = std::max(1, (int)gHost.RowDefinitions().Size());
                    int cols = std::max(1, (int)gHost.ColumnDefinitions().Size());
                    wuxc::Grid::SetRow(ov, 0);
                    wuxc::Grid::SetColumn(ov, 0);
                    wuxc::Grid::SetRowSpan(ov, rows);
                    wuxc::Grid::SetColumnSpan(ov, cols);
                }
                populateOverlay(ov);
                ov.Visibility(isSelected ? Visibility::Visible : Visibility::Collapsed);
                overlayHost.Children().Append(ov);
                {
                    std::lock_guard lock(g_taskViewMutex);
                    g_switcherCardOverlays.push_back(
                        {thread, winrt::make_weak(overlayHost), winrt::make_weak(ov)});
                }
            } else {
                uint64_t curSig = 0;
                if (auto tag = existingOverlay.Tag()) {
                    if (auto vSig = tag.try_as<uint64_t>()) curSig = *vSig;
                }
                if (curSig != overlaySig) {
                    populateOverlay(existingOverlay);
                }
                Visibility wantVis = isSelected ? Visibility::Visible : Visibility::Collapsed;
                if (existingOverlay.Visibility() != wantVis) {
                    existingOverlay.Visibility(wantVis);
                }
            }
        } else if (existingOverlay) {
            if (existingOverlay.Visibility() != Visibility::Collapsed) {
                existingOverlay.Visibility(Visibility::Collapsed);
            }
        }
        return false;
    });
}

void EnsureSwitcherCardHost(wux::FrameworkElement const& root, bool isTaskView) {
    if (g_unloading || g_isShellHost || !root) return;
    DWORD thread = GetCurrentThreadId();
    uint64_t gen = g_switcherStyleGen.load();
    bool already = false;
    {
        std::lock_guard lock(g_taskViewMutex);
        g_switcherCardHosts.remove_if([thread](auto const& h) {
            return h.thread == thread && !h.root.get();
        });
        for (auto& h : g_switcherCardHosts) {
            if (h.thread == thread && h.root.get() == root) {
                h.isTaskView = isTaskView;
                already = true;
                break;
            }
        }
        if (!already) {
            auto& h = g_switcherCardHosts.emplace_back();
            h.thread = thread;
            h.root = winrt::make_weak(root);
            h.isTaskView = isTaskView;
            h.lastGen = gen;
            auto weakRoot = winrt::make_weak(root);
            h.layoutUpdated = root.LayoutUpdated(
                winrt::auto_revoke, [weakRoot, isTaskView](wf::IInspectable const&, wf::IInspectable const&) {
                    if (g_unloading || g_applyingSwitcherCards) return;
                    if (auto r = weakRoot.get()) {
                        Try([&] { ApplySwitcherCardsAndLayout(r, isTaskView); });
                    }
                });
        }
    }
    Try([&] { ApplySwitcherCardsAndLayout(root, isTaskView); }, L"Switcher cards");
    if (auto dq = winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
        auto weakRoot = winrt::make_weak(root);
        for (int delayMs : {35, 130}) {
            auto timer = dq.CreateTimer();
            timer.Interval(std::chrono::milliseconds(delayMs));
            timer.IsRepeating(false);
            timer.Tick([weakRoot, isTaskView](auto const&, auto const&) {
                if (g_unloading) return;
                if (auto r = weakRoot.get()) {
                    Try([&] { ApplySwitcherCardsAndLayout(r, isTaskView); });
                }
            });
            timer.Start();
        }
    }
}

void RefreshSwitcherCardsOnThread() {
    if (g_unloading || g_isShellHost) return;
    g_cardBrushCache = {};
    bool anyCard = (g_settings.switcherCardStyle != SwitcherCardStyle::WindowsDefault) ||
                   (g_settings.switcherCardBorder != SwitcherCardBorder::WindowsDefault) ||
                   EffectiveSwitcherCardBgImage().Active();
    if (!anyCard) {
        RestoreSwitcherCardOverridesOnThread();
        return;
    }
    DWORD thread = GetCurrentThreadId();
    std::vector<std::pair<wux::FrameworkElement, bool>> roots;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto const& h : g_switcherCardHosts) {
            if (h.thread == thread) {
                if (auto r = h.root.get()) roots.emplace_back(r, h.isTaskView);
            }
        }
    }
    for (auto const& [r, isTv] : roots) {
        Try([&] { ApplySwitcherCardsAndLayout(r, isTv); });
    }
}

void StyleSwitcher(wux::FrameworkElement const& el) {
    bool anyCardOrLayout = (g_settings.switcherCardStyle != SwitcherCardStyle::WindowsDefault) ||
                           (g_settings.switcherCardBorder != SwitcherCardBorder::WindowsDefault) ||
                           EffectiveSwitcherCardBgImage().Active();
    if ((!g_settings.switcherEnabled && !g_settings.taskViewBgEnabled && !anyCardOrLayout) ||
        g_unloading || !IsMultitaskingThread()) {
        return;
    }
    wux::FrameworkElement root = el;
    wux::FrameworkElement taskViewRoot{nullptr};
    for (int i = 0; i < 32; i++) {
        if (winrt::get_class_name(root) == kTaskViewRoot) taskViewRoot = root;
        auto parent = wuxm::VisualTreeHelper::GetParent(root).try_as<wux::FrameworkElement>();
        if (!parent) break;
        root = parent;
    }
    if (!taskViewRoot) {
        ForEachDescendant(root, 3, [&taskViewRoot](wux::FrameworkElement const& child) {
            if (!taskViewRoot && winrt::get_class_name(child) == kTaskViewRoot) {
                taskViewRoot = child;
                return false;
            }
            return !taskViewRoot;
        });
    }
    if (taskViewRoot) {
        if (g_settings.switcherEnabled) {
            wux::FrameworkElement desktops{nullptr};
            ForEachDescendant(taskViewRoot, 4, [&desktops](wux::FrameworkElement const& child) {
                if (!desktops && child.Name() == L"VirtualDesktopBar") {
                    desktops = child;
                    return false;
                }
                return !desktops;
            });
            if (desktops) AttachSwitcherSurface(desktops, false, SwitcherKind::Switcher);
        }
        if (g_settings.taskViewBgEnabled) {
            wux::FrameworkElement existingBg{nullptr};
            DWORD thread = GetCurrentThreadId();
            {
                std::lock_guard lock(g_taskViewMutex);
                for (auto& s : g_switcherSurfaces) {
                    if (s.thread == thread && s.kind == SwitcherKind::TaskViewBg) {
                        if (auto t = s.target.get()) {
                            existingBg = t;
                            break;
                        }
                    }
                }
            }
            if (auto bg = existingBg ? existingBg : FindTaskViewBackdropElement(root)) {
                AttachSwitcherSurface(taskViewRoot, false, SwitcherKind::TaskViewBg, bg);
            }
        }
        EnsureSwitcherCardHost(taskViewRoot, true);
        return;
    }
    if (g_settings.switcherEnabled) AttachSwitcherSurface(root, true, SwitcherKind::Switcher);
    EnsureSwitcherCardHost(root, false);
}

[[clang::no_destroy]] winrt::weak_ref<wux::FrameworkElement> g_previewNativeBgCtrl;

void HidePreviewNativeBg(wux::FrameworkElement const& el) {
    if (!g_settings.previewStyleEnabled || g_unloading) return;
    if (el.Opacity() != 0) el.Opacity(0);
}

void StylePreviewFlyout(wux::FrameworkElement const& frame) {
    if (!frame || g_unloading || !g_settings.previewStyleEnabled) return;
    wux::FrameworkElement bgTarget{nullptr};
    wux::FrameworkElement bgCtrl{nullptr};
    ForEachDescendant(frame, 6, [&](wux::FrameworkElement const& el) {
        auto nm = el.Name();
        if (nm == kSwitcherSurfaceName) return false;
        if (!bgTarget && nm == L"HoverFlyoutBackground") {
            bgTarget = el;
        } else if (!bgCtrl && (nm == L"HoverFlyoutBackgroundControl" ||
                               winrt::get_class_name(el) == L"Taskbar.TaskbarBackground")) {
            bgCtrl = el;
        }
        return true;
    });
    if (bgCtrl) {
        g_previewNativeBgCtrl = winrt::make_weak(bgCtrl);
        Try([&] {
            Track(bgCtrl, wux::UIElement::OpacityProperty(), HidePreviewNativeBg);
            HidePreviewNativeBg(bgCtrl);
        });
    }
    AttachSwitcherSurface(frame, false, SwitcherKind::Preview, bgTarget);
}

[[clang::no_destroy]] winrt::weak_ref<wux::FrameworkElement> g_trayOverflowRoot;

void StyleTrayOverflow(wux::FrameworkElement const& el) {
    if (!g_settings.dockEnabled || !g_settings.trayStyleOverflow || g_unloading || !el) return;
    auto xr = el.XamlRoot();
    if (!xr) return;
    // Skip anything hosted inside the main taskbar frames (that's the normal tray pill).
    for (auto const& f : g_frames) {
        if (auto fr = f.get(); fr && fr.XamlRoot() == xr) return;
    }
    wux::FrameworkElement root = el;
    for (int i = 0; i < 32; i++) {
        auto cls = winrt::get_class_name(root);
        if (cls == L"Taskbar.TaskbarFrame" || cls == L"SystemTray.SystemTrayFrame") return;
        auto parent = wuxm::VisualTreeHelper::GetParent(root).try_as<wux::FrameworkElement>();
        if (!parent) break;
        root = parent;
    }
    if (auto content = xr.Content().try_as<wux::FrameworkElement>()) root = content;
    if (winrt::get_class_name(root) == L"Taskbar.FlyoutFrame") return;
    g_trayOverflowRoot = winrt::make_weak(root);

    // Target Border#OverflowFlyoutBackgroundBorder inside Grid#OverflowRootGrid so glass and
    // custom tray wallpaper hug the inner popup card without spilling into shadow padding.
    wux::FrameworkElement target{nullptr};
    wuxc::Grid rootGrid = (root.Name() == L"OverflowRootGrid") ? root.try_as<wuxc::Grid>() : nullptr;
    ForEachDescendant(root, 10, [&](wux::FrameworkElement const& c) {
        if (target) return false;
        auto nm = c.Name();
        if (nm == kSwitcherSurfaceName) return false;
        if (nm == L"OverflowFlyoutBackgroundBorder") {
            target = c;
            return false;
        }
        if (!rootGrid && nm == L"OverflowRootGrid") {
            rootGrid = c.try_as<wuxc::Grid>();
        }
        return true;
    });
    if (!target && rootGrid) {
        for (auto const& ch : rootGrid.Children()) {
            if (auto b = ch.try_as<wuxc::Border>(); b && b.Name() != kSwitcherSurfaceName) {
                target = b;
                break;
            }
        }
    }
    if (!target) {
        target = FindBackdropElement(root, false, true);
    }
    if (!target) {
        ForEachDescendant(root, 6, [&](wux::FrameworkElement const& c) {
            if (target) return false;
            if (c.Name() == kSwitcherSurfaceName) return false;
            if (c.try_as<wuxc::Border>() && c.ActualWidth() >= 32.0 && c.ActualHeight() >= 28.0) {
                target = c;
                return false;
            }
            return true;
        });
    }
    if (target) {
        AttachSwitcherSurface(root, false, SwitcherKind::TrayOverflow, target);
    }
    Try([&] { ApplyTrayTooltipsOnRoot(root, g_settings.dockEnabled && g_settings.trayHideTooltips); },
        L"Overflow tooltips");
}


std::wstring CleanTrayAppDisplayName(std::wstring raw, std::wstring const& exeFallback = {}) {
    size_t nl = raw.find_first_of(L"\r\n");
    std::wstring s = (nl != std::wstring::npos) ? raw.substr(0, nl) : raw;
    // Collapse whitespace & trim
    std::wstring collapsed;
    collapsed.reserve(s.size());
    bool prevSp = true;
    for (wchar_t ch : s) {
        if (iswspace(ch)) {
            if (!prevSp) { collapsed.push_back(L' '); prevSp = true; }
        } else {
            collapsed.push_back(ch);
            prevSp = false;
        }
    }
    while (!collapsed.empty() && collapsed.back() == L' ') collapsed.pop_back();
    s = std::move(collapsed);

    // Deduplicate concatenated multi-state tooltips like "AltSnap (Off) AltSnap (On)" or "App (Disabled) App (Enabled)"
    if (!s.empty()) {
        size_t p1 = s.find(L'(');
        size_t p2 = (p1 != std::wstring::npos) ? s.find(L')', p1 + 1) : std::wstring::npos;
        if (p1 != std::wstring::npos && p2 != std::wstring::npos && p1 >= 2 && p2 + 1 < s.size()) {
            std::wstring base = s.substr(0, p1);
            while (!base.empty() && base.back() == L' ') base.pop_back();
            std::wstring rest = s.substr(p2 + 1);
            while (!rest.empty() && rest.front() == L' ') rest.erase(rest.begin());
            std::wstring baseLow = LowerCaseStr(base);
            std::wstring restLow = LowerCaseStr(rest);
            if (!baseLow.empty() && restLow.rfind(baseLow, 0) == 0) {
                std::wstring st1 = LowerCaseStr(s.substr(p1 + 1, p2 - p1 - 1));
                size_t p3 = rest.find(L'(');
                size_t p4 = (p3 != std::wstring::npos) ? rest.find(L')', p3 + 1) : std::wstring::npos;
                std::wstring st2 = (p3 != std::wstring::npos && p4 != std::wstring::npos)
                                       ? LowerCaseStr(rest.substr(p3 + 1, p4 - p3 - 1)) : std::wstring();
                bool oppositePair = (st1 == L"off" && st2 == L"on") || (st1 == L"on" && st2 == L"off") ||
                                    (st1 == L"disabled" && st2 == L"enabled") || (st1 == L"enabled" && st2 == L"disabled") ||
                                    (st1 == L"paused" && st2 == L"running") || (st1 == L"inactive" && st2 == L"active");
                s = oppositePair ? base : rest;
            }
        }
    }
    // Deduplicate exact repeated half-string ("AppName AppName")
    if (s.size() >= 5 && (s.size() % 2 == 1)) {
        size_t mid = s.size() / 2;
        if (s[mid] == L' ' && LowerCaseStr(s.substr(0, mid)) == LowerCaseStr(s.substr(mid + 1))) {
            s.resize(mid);
        }
    }
    if (s.size() > 36) {
        size_t dash = s.find(L" - ");
        if (dash != std::wstring::npos && dash >= 3) s.resize(dash);
    }
    if (s.size() > 38) s.resize(38);
    if (s.empty() && !exeFallback.empty()) {
        size_t sl = exeFallback.find_last_of(L"\\/");
        s = (sl != std::wstring::npos) ? exeFallback.substr(sl + 1) : exeFallback;
        if (s.size() > 4 && LowerCaseStr(s.substr(s.size() - 4)) == L".exe") s.resize(s.size() - 4);
    }
    return s;
}

bool ExtractWin32TrayToolbarApps(std::vector<TrayAppSnapshotItem>& out) {
    HWND ov = FindWindowW(L"NotifyIconOverflowWindow", nullptr);
    HWND tb = ov ? FindWindowExW(ov, nullptr, L"ToolbarWindow32", nullptr) : nullptr;
    if (!tb) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(tb, &pid);
    if (pid != GetCurrentProcessId()) return false;
    LRESULT count = SendMessageW(tb, 0x0418 /* TB_BUTTONCOUNT */, 0, 0);
    if (count <= 0 || count > 128) return false;
    struct TbBtn { int iBitmap; int idCommand; BYTE fsState; BYTE fsStyle; BYTE bReserved[6]; DWORD_PTR dwData; INT_PTR iString; };
    struct TrayData { HWND hwnd; UINT uID; UINT uCallbackMessage; DWORD Reserved[2]; HICON hIcon; };
    for (LRESULT i = 0; i < count; ++i) {
        TbBtn btn{};
        if (!SendMessageW(tb, 0x0417 /* TB_GETBUTTON */, (WPARAM)i, (LPARAM)&btn)) continue;
        if (btn.fsState & 0x08 /* TBSTATE_HIDDEN */) continue;
        std::wstring tip;
        if ((uintptr_t)btn.iString > 0xFFFFu) {
            PCWSTR sp = (PCWSTR)btn.iString;
            size_t len = wcsnlen(sp, 256);
            if (len > 0) tip.assign(sp, len);
        }
        TrayData td{};
        if (btn.dwData > 0xFFFFu) memcpy(&td, (void const*)btn.dwData, sizeof(td));
        if (tip.empty() && td.hwnd && IsWindow(td.hwnd)) {
            WCHAR wbuf[256]{};
            GetWindowTextW(td.hwnd, wbuf, ARRAYSIZE(wbuf));
            tip = wbuf;
        }
        std::wstring exePath;
        DWORD tpid = 0;
        if (td.hwnd && IsWindow(td.hwnd)) {
            GetWindowThreadProcessId(td.hwnd, &tpid);
            if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, tpid)) {
                WCHAR pbuf[MAX_PATH * 2]{};
                DWORD plen = ARRAYSIZE(pbuf);
                if (QueryFullProcessImageNameW(hp, 0, pbuf, &plen)) exePath = pbuf;
                CloseHandle(hp);
            }
        }
        if (tip.empty() && !exePath.empty()) {
            size_t sl = exePath.find_last_of(L"\\/");
            tip = (sl != std::wstring::npos) ? exePath.substr(sl + 1) : exePath;
        }
        if (tip.empty()) continue;
        std::wstring clean = CleanTrayAppDisplayName(tip, exePath);
        TrayAppSnapshotItem it;
        it.name = tip;
        it.cleanName = clean;
        it.targetHwnd = td.hwnd;
        it.callbackMsg = td.uCallbackMessage;
        it.uid = td.uID;
        it.pid = tpid;
        it.exePath = exePath;
        out.push_back(std::move(it));
    }
    return !out.empty();
}

std::wstring ResolveRunningExeByHint(std::wstring const& hintName) {
    std::wstring lowH = LowerCaseStr(hintName);
    if (lowH.find(L"windows security") != std::wstring::npos || lowH.find(L"defender") != std::wstring::npos) {
        WCHAR buf[MAX_PATH * 2]{};
        if (ExpandEnvironmentStringsW(L"%SystemRoot%\\System32\\SecurityHealthSystray.exe", buf, ARRAYSIZE(buf)) > 1) {
            if (GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) return buf;
        }
    }
    std::wstring found;
    struct Match { std::wstring normH; std::wstring* out; } m{NormalizeIconKey(hintName), &found};
    if (m.normH.size() < 2) return {};
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        auto& mm = *(Match*)lp;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (!pid || pid == GetCurrentProcessId()) return TRUE;
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!hp) return TRUE;
        WCHAR pbuf[MAX_PATH * 2]{};
        DWORD plen = ARRAYSIZE(pbuf);
        bool ok = QueryFullProcessImageNameW(hp, 0, pbuf, &plen) != 0;
        CloseHandle(hp);
        if (!ok || !pbuf[0]) return TRUE;
        std::wstring full(pbuf, plen);
        size_t sl = full.find_last_of(L"\\/");
        std::wstring leaf = (sl != std::wstring::npos) ? full.substr(sl + 1) : full;
        if (leaf.size() > 4 && LowerCaseStr(leaf.substr(leaf.size() - 4)) == L".exe") leaf.resize(leaf.size() - 4);
        std::wstring nl = NormalizeIconKey(leaf);
        if (nl.size() >= 2 && (mm.normH.find(nl) != std::wstring::npos || nl.find(mm.normH) != std::wstring::npos)) {
            *mm.out = full;
            return FALSE;
        }
        return TRUE;
    }, (LPARAM)&m);
    return found;
}

void RefreshTrayAppsSnapshotOnUiThread(bool preserveOrder) {
    std::vector<TrayAppSnapshotItem> items;
    g_trayAppXamlRefs.clear();

    auto harvestFromXamlRoot = [&](wux::FrameworkElement const& root) {
        if (!root) return;
        std::unordered_set<std::wstring> seen;
        ForEachDescendant(root, 14, [&](wux::FrameworkElement const& el) {
            auto cls = winrt::get_class_name(el);
            std::wstring_view cv(cls);
            bool isNotifyIcon = (cv.find(L"NotifyIconView") != std::wstring_view::npos ||
                                 cv.find(L"NotifyIcon") != std::wstring_view::npos);
            if (!isNotifyIcon) return true;
            if (el.Visibility() != Visibility::Visible) return false;
            std::wstring nm(wux::Automation::AutomationProperties::GetName(el));
            if (nm.empty()) {
                ForEachDescendant(el, 4, [&](wux::FrameworkElement const& sub) {
                    if (!nm.empty()) return false;
                    std::wstring sn(wux::Automation::AutomationProperties::GetName(sub));
                    if (!sn.empty()) nm = std::move(sn);
                    return nm.empty();
                });
            }
            if (nm.empty()) return false;
            std::wstring lowN = LowerCaseStr(nm);
            if (lowN.find(L"show hidden") != std::wstring::npos ||
                lowN.find(L"chevron") != std::wstring::npos ||
                lowN.find(L"overflow") != std::wstring::npos) {
                return false;
            }
            if (!seen.insert(lowN).second) return false;
            std::wstring clean = CleanTrayAppDisplayName(nm);
            TrayAppSnapshotItem it;
            it.name = nm;
            it.cleanName = clean;
            it.exePath = ResolveRunningExeByHint(clean);
            it.xamlIdx = (int)g_trayAppXamlRefs.size();
            g_trayAppXamlRefs.push_back(winrt::make_weak(el));
            items.push_back(std::move(it));
            return false;
        });
    };

    if (auto ovRoot = g_trayOverflowRoot.get()) {
        Try([&] { harvestFromXamlRoot(ovRoot); }, L"Harvest TrayOverflow");
    }

    if (items.empty()) {
        ExtractWin32TrayToolbarApps(items);
    }

    // 2. Query Windows 11 Overflow XAML Island directly via UIA
    if (items.empty()) {
        HWND ovHwnd = g_trayOverflowHwnd.load();
        if (!ovHwnd) ovHwnd = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
        if (ovHwnd && IsWindow(ovHwnd)) {
            static constexpr GUID kClsidUia8 = {0xe22ad333, 0xb25f, 0x460c, {0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9}};
            static constexpr GUID kClsidUia  = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
            static constexpr GUID kIidUia    = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};
            winrt::com_ptr<IUIAutomation> uia;
            HRESULT hrU = CoCreateInstance(kClsidUia8, nullptr, CLSCTX_INPROC_SERVER, kIidUia, uia.put_void());
            if (FAILED(hrU)) hrU = CoCreateInstance(kClsidUia, nullptr, CLSCTX_INPROC_SERVER, kIidUia, uia.put_void());
            if (SUCCEEDED(hrU) && uia) {
                winrt::com_ptr<IUIAutomationElement> rootEl;
                if (SUCCEEDED(uia->ElementFromHandle(ovHwnd, rootEl.put())) && rootEl) {
                    VARIANT vBtn{};
                    vBtn.vt = VT_I4;
                    vBtn.lVal = UIA_ButtonControlTypeId;
                    winrt::com_ptr<IUIAutomationCondition> cond;
                    winrt::com_ptr<IUIAutomationElementArray> arr;
                    if (SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, vBtn, cond.put())) && cond &&
                        SUCCEEDED(rootEl->FindAll(TreeScope_Descendants, cond.get(), arr.put())) && arr) {
                        int len = 0;
                        arr->get_Length(&len);
                        std::unordered_set<std::wstring> seen;
                        for (int i = 0; i < len && i < 64; ++i) {
                            winrt::com_ptr<IUIAutomationElement> el;
                            if (FAILED(arr->GetElement(i, el.put())) || !el) continue;
                            BSTR bName = nullptr;
                            if (FAILED(el->get_CurrentName(&bName)) || !bName) continue;
                            std::wstring nm(bName);
                            SysFreeString(bName);
                            if (nm.empty()) continue;
                            std::wstring lowN = LowerCaseStr(nm);
                            if (lowN.find(L"show hidden") != std::wstring::npos ||
                                lowN.find(L"chevron") != std::wstring::npos ||
                                lowN.find(L"overflow") != std::wstring::npos) {
                                continue;
                            }
                            if (!seen.insert(lowN).second) continue;
                            std::wstring clean = CleanTrayAppDisplayName(nm);
                            TrayAppSnapshotItem it;
                            it.name = nm;
                            it.cleanName = clean;
                            it.exePath = ResolveRunningExeByHint(clean);
                            items.push_back(std::move(it));
                        }
                    }
                }
            }
        }
    }

    // 3. Registry NotifyIconSettings cross-checked against currently running processes (strictly IsPromoted == 0 hidden tray apps ONLY!)
    if (items.empty()) {
        struct RunProcInfo { DWORD pid = 0; std::wstring fullPath; };
        std::unordered_map<std::wstring, RunProcInfo> runningByExe;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{sizeof(pe)};
            if (Process32FirstW(snap, &pe)) {
                do {
                    if (pe.th32ProcessID == 0 || pe.th32ProcessID == GetCurrentProcessId()) continue;
                    std::wstring exeLow = LowerCaseStr(pe.szExeFile);
                    if (exeLow.empty() || runningByExe.count(exeLow)) continue;
                    std::wstring full;
                    if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
                        WCHAR pbuf[MAX_PATH * 2]{};
                        DWORD plen = ARRAYSIZE(pbuf);
                        if (QueryFullProcessImageNameW(hp, 0, pbuf, &plen) && pbuf[0]) {
                            full.assign(pbuf, plen);
                        }
                        CloseHandle(hp);
                    }
                    runningByExe[exeLow] = {pe.th32ProcessID, std::move(full)};
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
        }

        HKEY hNotify = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0, KEY_READ, &hNotify) == ERROR_SUCCESS) {
            struct NotifyCand {
                std::wstring regExe;
                std::wstring leaf;
                std::wstring leafLow;
                std::wstring tip;
                bool hasTip = false;
            };
            std::unordered_set<std::wstring> promotedExes;
            std::vector<NotifyCand> cands;
            WCHAR subName[128]{};
            for (DWORD idx = 0; idx < 512; ++idx) {
                DWORD subLen = ARRAYSIZE(subName);
                if (RegEnumKeyExW(hNotify, idx, subName, &subLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                HKEY hSub = nullptr;
                if (RegOpenKeyExW(hNotify, subName, 0, KEY_READ, &hSub) != ERROR_SUCCESS) continue;
                DWORD promoted = 0, pSz = sizeof(promoted);
                bool hasProm = (RegQueryValueExW(hSub, L"IsPromoted", nullptr, nullptr, (BYTE*)&promoted, &pSz) == ERROR_SUCCESS);
                WCHAR exeBuf[MAX_PATH * 2]{};
                DWORD exeSz = sizeof(exeBuf);
                bool hasExe = (RegQueryValueExW(hSub, L"ExecutablePath", nullptr, nullptr, (BYTE*)exeBuf, &exeSz) == ERROR_SUCCESS && exeBuf[0]);
                WCHAR tipBuf[256]{};
                DWORD tipSz = sizeof(tipBuf);
                bool hasTip = (RegQueryValueExW(hSub, L"InitialTooltip", nullptr, nullptr, (BYTE*)tipBuf, &tipSz) == ERROR_SUCCESS && tipBuf[0]);
                RegCloseKey(hSub);
                if (!hasExe) continue;

                std::wstring regExe(exeBuf);
                if (regExe.size() >= 38 && regExe[0] == L'{' && regExe[37] == L'}') {
                    KNOWNFOLDERID kfId{};
                    PWSTR kfPath = nullptr;
                    if (SUCCEEDED(CLSIDFromString(regExe.substr(0, 38).c_str(), &kfId)) &&
                        SUCCEEDED(SHGetKnownFolderPath(kfId, KF_FLAG_DONT_VERIFY, nullptr, &kfPath)) &&
                        kfPath) {
                        std::wstring expanded(kfPath);
                        CoTaskMemFree(kfPath);
                        if (!expanded.empty() && expanded.back() == L'\\') expanded.pop_back();
                        std::wstring tail = regExe.substr(38);
                        if (!tail.empty() && tail.front() != L'\\' && tail.front() != L'/') {
                            expanded += L'\\';
                        }
                        regExe = expanded + tail;
                    }
                }
                if (regExe.find(L'%') != std::wstring::npos) {
                    WCHAR expBuf[MAX_PATH * 2]{};
                    DWORD expN = ExpandEnvironmentStringsW(regExe.c_str(), expBuf, ARRAYSIZE(expBuf));
                    if (expN > 1 && expN < ARRAYSIZE(expBuf)) regExe.assign(expBuf, expN - 1);
                }
                size_t sl = regExe.find_last_of(L"\\/");
                std::wstring leaf = (sl != std::wstring::npos) ? regExe.substr(sl + 1) : regExe;
                std::wstring leafLow = LowerCaseStr(leaf);
                if (leafLow.empty() || leafLow == L"explorer.exe" || leafLow == L"msedgewebview2.exe") continue;
                if (hasProm && promoted != 0) {
                    promotedExes.insert(leafLow);
                    continue;
                }
                cands.push_back({std::move(regExe), std::move(leaf), std::move(leafLow),
                                 hasTip ? std::wstring(tipBuf) : std::wstring(), hasTip});
            }
            RegCloseKey(hNotify);

            std::unordered_set<std::wstring> seenExes;
            for (auto const& c : cands) {
                if (promotedExes.count(c.leafLow)) continue;  // Promoted on main tray in another subkey
                auto itRun = runningByExe.find(c.leafLow);
                if (itRun == runningByExe.end()) continue;
                if (!seenExes.insert(c.leafLow).second) continue;

                std::wstring disp = CleanTrayAppDisplayName(c.hasTip ? c.tip : c.leaf, c.leaf);
                if (!c.hasTip && disp.size() > 4 && LowerCaseStr(disp.substr(disp.size() - 4)) == L".exe") {
                    disp.resize(disp.size() - 4);
                }
                if (c.leafLow == L"securityhealthsystray.exe") disp = L"Windows Security";
                TrayAppSnapshotItem item;
                item.name = c.hasTip ? c.tip : disp;
                item.cleanName = disp;
                item.pid = itRun->second.pid;
                item.exePath = !itRun->second.fullPath.empty() ? itRun->second.fullPath : c.regExe;
                items.push_back(std::move(item));
            }
        }
    }

    // Attach live sniffed Win32 Shell_NotifyIcon callback handles so right-click opens the app's native tray menu!
    {
        std::lock_guard slk(g_sniffedTrayMutex);
        for (auto& it : items) {
            if (it.targetHwnd && IsWindow(it.targetHwnd) && it.callbackMsg != 0) continue;
            std::wstring itemLeaf;
            if (!it.exePath.empty()) {
                size_t sl = it.exePath.find_last_of(L"\\/");
                itemLeaf = LowerCaseStr((sl != std::wstring::npos) ? it.exePath.substr(sl + 1) : it.exePath);
            }
            std::wstring itemCleanLow = LowerCaseStr(it.cleanName);
            SniffedTrayIcon const* best = nullptr;
            int bestScore = 0;
            for (auto const& sn : g_sniffedTrayIcons) {
                if (!sn.hwnd || !IsWindow(sn.hwnd) || sn.callbackMsg == 0) continue;
                int sc = 0;
                if (it.pid != 0 && sn.pid == it.pid) sc = 100;
                else if (!itemLeaf.empty() && !sn.exeLeafLow.empty() && sn.exeLeafLow == itemLeaf) sc = 90;
                else if (!itemCleanLow.empty() && !sn.tip.empty()) {
                    std::wstring snClean = LowerCaseStr(CleanTrayAppDisplayName(sn.tip));
                    if (snClean == itemCleanLow) sc = 80;
                    else if (snClean.find(itemCleanLow) != std::wstring::npos ||
                             itemCleanLow.find(snClean) != std::wstring::npos) sc = 60;
                }
                if (sc > bestScore) { bestScore = sc; best = &sn; }
            }
            if (best) {
                it.targetHwnd = best->hwnd;
                it.uid = best->uid;
                it.callbackMsg = best->callbackMsg;
                it.uVersion = best->uVersion;
                if (it.pid == 0) it.pid = best->pid;
                if (it.exePath.empty() && !best->exePath.empty()) it.exePath = best->exePath;
            }
        }
    }

    std::lock_guard lk(g_trayAppsSnapMutex);
    if (preserveOrder && !g_trayAppsSnap.empty() && !items.empty()) {
        auto exeLeafKey = [](TrayAppSnapshotItem const& it) -> std::wstring {
            if (it.exePath.empty()) return {};
            size_t sl = it.exePath.find_last_of(L"\\/");
            return LowerCaseStr((sl != std::wstring::npos) ? it.exePath.substr(sl + 1) : it.exePath);
        };
        auto nameKey = [](TrayAppSnapshotItem const& it) -> std::wstring {
            return NormalizeIconKey(!it.cleanName.empty() ? it.cleanName : it.name);
        };
        std::vector<bool> used(items.size(), false);
        std::vector<TrayAppSnapshotItem> ordered;
        ordered.reserve(items.size());
        for (auto const& prev : g_trayAppsSnap) {
            std::wstring prevExe = exeLeafKey(prev);
            std::wstring prevNm = nameKey(prev);
            int matchIdx = -1;
            for (size_t i = 0; i < items.size(); ++i) {
                if (used[i]) continue;
                std::wstring curExe = exeLeafKey(items[i]);
                if (!prevExe.empty() && !curExe.empty() && curExe == prevExe) {
                    matchIdx = (int)i;
                    break;
                }
            }
            if (matchIdx < 0 && !prevNm.empty()) {
                for (size_t i = 0; i < items.size(); ++i) {
                    if (used[i]) continue;
                    std::wstring curNm = nameKey(items[i]);
                    if (!curNm.empty() && (curNm == prevNm ||
                                           (curNm.size() >= 3 && prevNm.size() >= 3 &&
                                            (curNm.find(prevNm) != std::wstring::npos ||
                                             prevNm.find(curNm) != std::wstring::npos)))) {
                        matchIdx = (int)i;
                        break;
                    }
                }
            }
            if (matchIdx >= 0) {
                used[(size_t)matchIdx] = true;
                ordered.push_back(std::move(items[(size_t)matchIdx]));
            }
        }
        for (size_t i = 0; i < items.size(); ++i) {
            if (!used[i]) ordered.push_back(std::move(items[i]));
        }
        g_trayAppsSnap = std::move(ordered);
    } else {
        g_trayAppsSnap = std::move(items);
    }
}

struct TrayFallbackMenuReq {
    TrayAppSnapshotItem item;
    POINT pt{};
};

constexpr WCHAR kTrayMenuHostCls[] = L"MacDockTrayMenuHost_" WH_MOD_ID;

void ShowTrayAppFallbackMenuOnUiThread(TrayFallbackMenuReq* req) {
    if (!req) return;
    if (g_unloading) { delete req; return; }
    // Run TrackPopupMenuEx on a dedicated STA thread with its own private WS_POPUP host window so:
    // 1. Explorer's taskbar UI thread is NEVER blocked (dock magnification keeps running at full speed!)
    // 2. Nilesoft Shell never hijacks the menu (owner is NOT Shell_TrayWnd)
    if (!SpawnDetachedWorker([](LPVOID param) -> DWORD {
        std::unique_ptr<TrayFallbackMenuReq> guard((TrayFallbackMenuReq*)param);
        if (g_unloading) return 0;
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto const& item = guard->item;

        static const bool s_reg = [] {
            WNDCLASSW wc{};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = ModuleInstance();
            wc.lpszClassName = kTrayMenuHostCls;
            return RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }();
        if (!s_reg) {
            if (SUCCEEDED(hrCo)) CoUninitialize();
            return 0;
        }
        HMONITOR mon = MonitorFromPoint(guard->pt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        RECT wrk{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (mon && GetMonitorInfoW(mon, &mi)) wrk = mi.rcWork;
        UINT dx = 96, dy = 96;
        float mDpi = (mon && SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dy > 0)
                         ? (dy / 96.0f) : 1.0f;
        int offX = (int)std::lround(36.0f * mDpi);
        int estMenuW = (int)std::lround(260.0f * mDpi);
        bool placeRight = (guard->pt.x + offX + estMenuW <= wrk.right - 8);
        int menuX = placeRight ? (guard->pt.x + offX) : (guard->pt.x - offX);
        int menuY = std::clamp((int)(guard->pt.y + (int)std::lround(18.0f * mDpi)),
                               (int)(wrk.top + 24), (int)(wrk.bottom - 12));
        UINT alignFl = placeRight ? TPM_LEFTALIGN : TPM_RIGHTALIGN;

        HWND owner = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kTrayMenuHostCls, L"",
                                     WS_POPUP, menuX, menuY, 1, 1,
                                     nullptr, nullptr, ModuleInstance(), nullptr);
        if (!owner) {
            if (SUCCEEDED(hrCo)) CoUninitialize();
            return 0;
        }

        enum { kCmdOpen = 1, kCmdShowOverflow, kCmdOpenLoc, kCmdCopyPath, kCmdCloseApp };
        HMENU m = CreatePopupMenu();
        int cmd = 0;
        if (m) {
            std::wstring disp = !item.cleanName.empty() ? item.cleanName : (!item.name.empty() ? item.name : L"App");
            AppendMenuW(m, MF_STRING, kCmdOpen, (L"Open " + disp).c_str());
            AppendMenuW(m, MF_STRING, kCmdShowOverflow, L"Show Windows Hidden Icons (^)");
            if (!item.exePath.empty()) {
                AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(m, MF_STRING, kCmdOpenLoc, L"Open File Location");
                AppendMenuW(m, MF_STRING, kCmdCopyPath, L"Copy Path");
            }
            if (item.pid != 0) {
                AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(m, MF_STRING, kCmdCloseApp, (L"Close " + disp).c_str());
            }

            AllowSetForegroundWindow(ASFW_ANY);
            SetForegroundWindow(owner);
            cmd = (int)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | alignFl | TPM_BOTTOMALIGN,
                                        menuX, menuY, owner, nullptr);
            PostMessageW(owner, WM_NULL, 0, 0);
            DestroyMenu(m);
        }

        if (cmd == kCmdOpen && !item.exePath.empty()) {
            std::wstring lowE = LowerCaseStr(item.exePath);
            if (lowE.find(L"securityhealth") != std::wstring::npos) {
                ShellExecuteW(nullptr, L"open", L"windowsdefender:", nullptr, nullptr, SW_SHOWNORMAL);
            } else {
                ShellExecuteW(nullptr, L"open", item.exePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        } else if (cmd == kCmdShowOverflow) {
            SpawnDetachedWorker([](LPVOID) -> DWORD {
                HRESULT hrMta = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
                if (tb && IsWindow(tb)) {
                    static constexpr GUID kClsidUia8 = {0xe22ad333, 0xb25f, 0x460c, {0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9}};
                    static constexpr GUID kClsidUia  = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
                    static constexpr GUID kIidUia    = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};
                    static constexpr GUID kIidInvoke = {0xfb377fbe, 0x8ea6, 0x46d5, {0x9c, 0x73, 0x64, 0x99, 0x64, 0x2d, 0x30, 0x59}};
                    winrt::com_ptr<IUIAutomation> uia;
                    if (FAILED(CoCreateInstance(kClsidUia8, nullptr, CLSCTX_INPROC_SERVER, kIidUia, uia.put_void()))) {
                        CoCreateInstance(kClsidUia, nullptr, CLSCTX_INPROC_SERVER, kIidUia, uia.put_void());
                    }
                    winrt::com_ptr<IUIAutomationElement> root;
                    if (uia && SUCCEEDED(uia->ElementFromHandle(tb, root.put())) && root) {
                        VARIANT vBtn{}; vBtn.vt = VT_I4; vBtn.lVal = UIA_ButtonControlTypeId;
                        winrt::com_ptr<IUIAutomationCondition> cond;
                        winrt::com_ptr<IUIAutomationElementArray> arr;
                        if (SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, vBtn, cond.put())) && cond &&
                            SUCCEEDED(root->FindAll(TreeScope_Descendants, cond.get(), arr.put())) && arr) {
                            int n = 0; arr->get_Length(&n);
                            for (int i = 0; i < n && i < 128; ++i) {
                                winrt::com_ptr<IUIAutomationElement> el;
                                if (FAILED(arr->GetElement(i, el.put())) || !el) continue;
                                BSTR bn = nullptr;
                                std::wstring nm;
                                if (SUCCEEDED(el->get_CurrentName(&bn)) && bn) { nm = bn; SysFreeString(bn); }
                                std::wstring low = LowerCaseStr(nm);
                                if (low.find(L"show hidden") != std::wstring::npos ||
                                    low.find(L"chevron") != std::wstring::npos ||
                                    low.find(L"overflow") != std::wstring::npos) {
                                    winrt::com_ptr<IUIAutomationInvokePattern> inv;
                                    if (SUCCEEDED(el->GetCurrentPatternAs(UIA_InvokePatternId, kIidInvoke, inv.put_void())) && inv) {
                                        inv->Invoke();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
                if (SUCCEEDED(hrMta)) CoUninitialize();
                return 0;
            }, nullptr);
        } else if (cmd == kCmdOpenLoc && !item.exePath.empty()) {
            std::wstring arg = L"/select,\"" + item.exePath + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
        } else if (cmd == kCmdCopyPath && !item.exePath.empty()) {
            if (OpenClipboard(owner)) {
                EmptyClipboard();
                size_t bytes = (item.exePath.size() + 1) * sizeof(wchar_t);
                if (HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                    if (void* p = GlobalLock(hg)) { memcpy(p, item.exePath.c_str(), bytes); GlobalUnlock(hg); }
                    SetClipboardData(CF_UNICODETEXT, hg);
                }
                CloseClipboard();
            }
        } else if (cmd == kCmdCloseApp && item.pid != 0) {
            DWORD targetPid = item.pid;
            EnumWindows([](HWND w, LPARAM lp) -> BOOL {
                DWORD p = 0;
                GetWindowThreadProcessId(w, &p);
                if (p == (DWORD)lp) PostMessageW(w, WM_CLOSE, 0, 0);
                return TRUE;
            }, (LPARAM)targetPid);
        }

        DestroyWindow(owner);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return 0;
    }, req)) {
        delete req;
    }
}

void InvokeTrayAppOnUiThread(int idx, bool rightClick) {
    TrayAppSnapshotItem item;
    {
        std::lock_guard lk(g_trayAppsSnapMutex);
        if (idx < 0 || idx >= (int)g_trayAppsSnap.size()) return;
        item = g_trayAppsSnap[idx];
    }
    POINT clickPt{};
    GetCursorPos(&clickPt);

    // Run UIA invocation (left-click InvokePattern / right-click IUIAutomationElement3::ShowContextMenu)
    // on a dedicated MTA worker thread so calling into explorer.exe's own TopLevelWindowForOverflowXamlIsland
    // never deadlocks or fails with RPC_E_CANTCALLOUT_ININPUTSYNCCALL!
    struct TrayInvokeJob {
        TrayAppSnapshotItem item;
        bool rightClick = false;
        POINT clickPt{};
        HWND ovHwnd = nullptr;
        uint64_t gen = 0;
    };
    uint64_t myGen = g_trayInvokeGen.fetch_add(1, std::memory_order_acq_rel) + 1;
    HWND ovHwnd = g_trayOverflowHwnd.load();
    if (!ovHwnd || !IsWindow(ovHwnd)) ovHwnd = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
    auto* job = new TrayInvokeJob{std::move(item), rightClick, clickPt, ovHwnd, myGen};

    if (!SpawnDetachedWorker([](LPVOID param) -> DWORD {
        std::unique_ptr<TrayInvokeJob> j((TrayInvokeJob*)param);
        auto isStale = [&]() -> bool {
            return g_unloading.load(std::memory_order_acquire) ||
                   g_trayInvokeGen.load(std::memory_order_acquire) != j->gen;
        };
        // Brief settle so the floating DockStackPopup finishes hiding and yields foreground cleanly
        Sleep(28);
        if (isStale()) return 0;
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        // Snapshot currently visible top-level popups right before dispatch & publish the click anchor
        // so Win32MenuGlass snaps #32768 menus in-process on frame 1 (zero jump) and Explorer's
        // universal click-distance snapper rescues 32-bit / WPF / WinUI / Electron menus.
        std::unordered_set<HWND> preVisPopups;
        bool publishedClickAnchor = false;
        auto publishClickAnchor = [&]() {
            if (!j->rightClick) return;
            uint32_t tickNow = (uint32_t)(GetTickCount64() & 0xFFFFFFFFu);
            if (tickNow == 0) tickNow = 1;
            int clickGen = (int)(j->gen & 0x7FFFFFFFu);
            if (clickGen == 0) clickGen = 1;
            Wh_SetIntValue(L"tray_click_x", (int)j->clickPt.x);
            Wh_SetIntValue(L"tray_click_y", (int)j->clickPt.y);
            Wh_SetIntValue(L"tray_click_tick", (int)tickNow);
            Wh_SetIntValue(L"tray_click_gen", clickGen);
            publishedClickAnchor = true;
        };
        auto clearClickAnchor = [&]() {
            if (publishedClickAnchor && !isStale()) {
                Wh_SetIntValue(L"tray_click_tick", 0);
            }
            publishedClickAnchor = false;
        };
        struct ClickAnchorCleanup {
            std::function<void()> fn;
            ~ClickAnchorCleanup() { if (fn) fn(); }
        } clickAnchorCleanup{clearClickAnchor};

        auto capturePreVisPopups = [&]() {
            if (!j->rightClick) return;
            preVisPopups.clear();
            g_activeTrayMenuHwnd.store(nullptr, std::memory_order_relaxed);
            EnumWindows([](HWND w, LPARAM lp) -> BOOL {
                if (IsWindowVisible(w)) ((std::unordered_set<HWND>*)lp)->insert(w);
                return TRUE;
            }, (LPARAM)&preVisPopups);
        };

        // RAII guard (must be used under g_trayOverflowInvokeMutex): parks
        // TopLevelWindowForOverflowXamlIsland off-screen at (-28000, -28000) WITHOUT DWMWA_CLOAK
        // during silent ^ wake so XAML & UIA populate every icon normally while NEVER flashing on
        // screen, then hides the overflow window and restores its original coordinates via Release().
        struct SilentOverflowGuard {
            bool active = false;
            HWND ov = nullptr;
            bool shouldHide = false;
            bool hasOrigPos = false;
            int origX = 0, origY = 0;

            void BeginSilent(HWND w, bool willHide) {
                if (!active) {
                    g_silentOverflowSavedX.store(INT_MIN, std::memory_order_relaxed);
                    g_silentOverflowSavedY.store(INT_MIN, std::memory_order_relaxed);
                    g_silentOverflowWake.fetch_add(1, std::memory_order_acq_rel);
                    active = true;
                }
                if (w && IsWindow(w)) {
                    ov = w;
                    if (willHide) shouldHide = true;
                    RECT rc{};
                    if (!hasOrigPos && GetWindowRect(w, &rc) && rc.left > -20000 && rc.top > -20000) {
                        origX = rc.left;
                        origY = rc.top;
                        hasOrigPos = true;
                    }
                    if (SetWindowPos_Original) {
                        SetWindowPos_Original(w, nullptr, -28000, -28000, 0, 0,
                                              SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    } else {
                        SetWindowPos(w, nullptr, -28000, -28000, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    }
                }
            }
            void TrackHwnd(HWND w, bool willHide) {
                if (!w || !IsWindow(w)) return;
                ov = w;
                if (willHide) shouldHide = true;
            }
            void Release() {
                if (!active && !shouldHide && !hasOrigPos) return;
                bool wasActive = active;
                bool wasHide = shouldHide;
                bool hadOrig = hasOrigPos;
                int rx = origX, ry = origY;
                HWND w = (ov && IsWindow(ov)) ? ov : FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
                active = shouldHide = hasOrigPos = false;
                ov = nullptr;

                if (!hadOrig) {
                    int sx = g_silentOverflowSavedX.load(std::memory_order_relaxed);
                    int sy = g_silentOverflowSavedY.load(std::memory_order_relaxed);
                    if (sx > -20000 && sy > -20000) {
                        rx = sx;
                        ry = sy;
                        hadOrig = true;
                    }
                }
                if (w && IsWindow(w)) {
                    if (wasHide) {
                        if (ShowWindow_Original) ShowWindow_Original(w, SW_HIDE);
                        else ShowWindow(w, SW_HIDE);
                    }
                    if (hadOrig) {
                        if (SetWindowPos_Original) {
                            SetWindowPos_Original(w, nullptr, rx, ry, 0, 0,
                                                  SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                        } else {
                            SetWindowPos(w, nullptr, rx, ry, 0, 0,
                                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                        }
                    }
                }
                if (wasActive) {
                    g_silentOverflowWake.fetch_sub(1, std::memory_order_acq_rel);
                }
            }
            ~SilentOverflowGuard() { Release(); }
        };

        bool invoked = false;
        DWORD targetAppPid = j->item.pid;
        // 0. Direct native Win32 Shell_NotifyIcon callback (from live Shell_TrayWnd WM_COPYDATA sniffer or toolbar):
        //    Opens the app's REAL native tray menu (AltSnap, Windhawk, etc.) right at the cursor!
        if (!isStale() && j->item.targetHwnd && IsWindow(j->item.targetHwnd) && j->item.callbackMsg != 0) {
            capturePreVisPopups();
            publishClickAnchor();
            if (targetAppPid == 0) GetWindowThreadProcessId(j->item.targetHwnd, &targetAppPid);
            DWORD tpid = 0;
            GetWindowThreadProcessId(j->item.targetHwnd, &tpid);
            AllowSetForegroundWindow(tpid ? tpid : ASFW_ANY);
            SetForegroundWindow(j->item.targetHwnd);
            if (j->item.uVersion >= 4) {
                WPARAM wpPt = MAKEWPARAM((short)j->clickPt.x, (short)j->clickPt.y);
                if (j->rightClick) {
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, wpPt, MAKELPARAM(WM_RBUTTONUP, (WORD)j->item.uid));
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, wpPt, MAKELPARAM(WM_CONTEXTMENU, (WORD)j->item.uid));
                } else {
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, wpPt, MAKELPARAM(WM_LBUTTONUP, (WORD)j->item.uid));
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, wpPt, MAKELPARAM(0x0400 /* NIN_SELECT */, (WORD)j->item.uid));
                }
            } else {
                if (j->rightClick) {
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, (WPARAM)j->item.uid, WM_RBUTTONDOWN);
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, (WPARAM)j->item.uid, WM_RBUTTONUP);
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, (WPARAM)j->item.uid, WM_CONTEXTMENU);
                } else {
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, (WPARAM)j->item.uid, WM_LBUTTONDOWN);
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, (WPARAM)j->item.uid, WM_LBUTTONUP);
                    PostMessageW(j->item.targetHwnd, j->item.callbackMsg, (WPARAM)j->item.uid, WM_LBUTTONDBLCLK);
                }
            }
            invoked = true;
        }

        // 1. Live Windows 11 XAML NotifyIconView via COM IUIAutomation:
        //    - Left-click:  IUIAutomationInvokePattern::Invoke()
        //    - Right-click: IUIAutomationElement3::ShowContextMenu() (opens the app's REAL native tray menu!)
        if (!invoked && !isStale() &&
            (!j->item.name.empty() || !j->item.cleanName.empty() || !j->item.exePath.empty())) {
            std::unique_lock<std::mutex> ovLock(g_trayOverflowInvokeMutex);
            SilentOverflowGuard ovGuard;
            if (!isStale()) {
                capturePreVisPopups();
                static constexpr GUID kTrayClsidUia8   = {0xe22ad333, 0xb25f, 0x460c, {0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9}};
                static constexpr GUID kTrayClsidUia    = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
                static constexpr GUID kTrayIidUia      = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};
                static constexpr GUID kTrayIidInvoke   = {0xfb377fbe, 0x8ea6, 0x46d5, {0x9c, 0x73, 0x64, 0x99, 0x64, 0x2d, 0x30, 0x59}};
                static constexpr GUID kTrayIidElement3 = {0x8471df34, 0xaee0, 0x4a01, {0xa7, 0xde, 0x7d, 0xb9, 0xaf, 0x12, 0xc2, 0x96}};

                auto stripStatusParen = [](std::wstring s) {
                    size_t p = s.find(L'(');
                    if (p != std::wstring::npos && p > 1) s.resize(p);
                    while (!s.empty() && iswspace(s.back())) s.pop_back();
                    return s;
                };
                std::wstring wantFull  = LowerCaseStr(j->item.name);
                std::wstring wantClean = LowerCaseStr(j->item.cleanName);
                std::wstring wantBase  = stripStatusParen(!wantClean.empty() ? wantClean : wantFull);
                std::wstring wantNorm  = NormalizeIconKey(!wantBase.empty() ? wantBase : (!j->item.cleanName.empty() ? j->item.cleanName : j->item.name));
                std::wstring wantStem;
                if (!j->item.exePath.empty()) {
                    size_t sl = j->item.exePath.find_last_of(L"\\/");
                    std::wstring lf = (sl != std::wstring::npos) ? j->item.exePath.substr(sl + 1) : j->item.exePath;
                    if (lf.size() > 4 && LowerCaseStr(lf.substr(lf.size() - 4)) == L".exe") lf.resize(lf.size() - 4);
                    wantStem = NormalizeIconKey(lf);
                }

                winrt::com_ptr<IUIAutomation> uia;
                HRESULT hrUia = CoCreateInstance(kTrayClsidUia8, nullptr, CLSCTX_INPROC_SERVER, kTrayIidUia, uia.put_void());
                if (FAILED(hrUia)) {
                    hrUia = CoCreateInstance(kTrayClsidUia, nullptr, CLSCTX_INPROC_SERVER, kTrayIidUia, uia.put_void());
                }
                if (SUCCEEDED(hrUia) && uia) {
                    VARIANT vBtn{};
                    vBtn.vt = VT_I4;
                    vBtn.lVal = UIA_ButtonControlTypeId;
                    winrt::com_ptr<IUIAutomationCondition> cond;
                    if (SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, vBtn, cond.put())) && cond) {
                        auto findInOverflow = [&](HWND ovW, int& outCount, int& outScore) -> winrt::com_ptr<IUIAutomationElement> {
                            outCount = 0; outScore = 0;
                            winrt::com_ptr<IUIAutomationElement> best;
                            if (!ovW || !IsWindow(ovW)) return best;
                            winrt::com_ptr<IUIAutomationElement> rootEl;
                            if (FAILED(uia->ElementFromHandle(ovW, rootEl.put())) || !rootEl) return best;
                            winrt::com_ptr<IUIAutomationElementArray> arr;
                            if (FAILED(rootEl->FindAll(TreeScope_Descendants, cond.get(), arr.put())) || !arr) return best;
                            int len = 0;
                            arr->get_Length(&len);
                            outCount = len;
                            for (int i = 0; i < len && i < 160; ++i) {
                                winrt::com_ptr<IUIAutomationElement> el;
                                if (FAILED(arr->GetElement(i, el.put())) || !el) continue;
                                BSTR bName = nullptr;
                                if (FAILED(el->get_CurrentName(&bName)) || !bName) continue;
                                std::wstring nm(bName);
                                SysFreeString(bName);
                                if (nm.empty()) continue;
                                std::wstring low = LowerCaseStr(nm);
                                if (low.find(L"show hidden") != std::wstring::npos ||
                                    low.find(L"chevron") != std::wstring::npos ||
                                    low.find(L"overflow") != std::wstring::npos) {
                                    continue;
                                }
                                std::wstring lowBase = stripStatusParen(low);
                                int sc = 0;
                                if (!wantFull.empty() && low == wantFull) sc = 1000;
                                else if (!wantClean.empty() && low == wantClean) sc = 920;
                                else if (!wantBase.empty() && lowBase == wantBase) sc = 880;
                                else if (!wantBase.empty() && low.rfind(wantBase, 0) == 0) sc = 800;
                                else if (!wantClean.empty() && low.find(wantClean) != std::wstring::npos) sc = 680;
                                else if (!wantFull.empty() && low.find(wantFull) != std::wstring::npos) sc = 620;
                                else {
                                    std::wstring nlow = NormalizeIconKey(lowBase.empty() ? nm : lowBase);
                                    if (!wantNorm.empty() && wantNorm.size() >= 3 &&
                                        (nlow.find(wantNorm) != std::wstring::npos || wantNorm.find(nlow) != std::wstring::npos)) {
                                        sc = 540;
                                    } else if (!wantStem.empty() && wantStem.size() >= 3 &&
                                               (nlow.find(wantStem) != std::wstring::npos || wantStem.find(nlow) != std::wstring::npos)) {
                                        sc = 460;
                                    }
                                }
                                if (sc > outScore) {
                                    outScore = sc;
                                    best = el;
                                    if (sc >= 1000) break;
                                }
                            }
                            return best;
                        };

                        HWND ovW = (j->ovHwnd && IsWindow(j->ovHwnd)) ? j->ovHwnd : FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
                        bool ovWasVisible = (ovW && IsWindow(ovW) && IsWindowVisible(ovW));
                        int ovBtnCount = 0, bestScore = 0;
                        winrt::com_ptr<IUIAutomationElement> bestEl = findInOverflow(ovW, ovBtnCount, bestScore);

                        // Windows 11 keeps TopLevelWindowForOverflowXamlIsland empty until ^ is opened once:
                        // materialize it off-screen at (-28000, -28000) WITHOUT DWMWA_CLOAK so XAML & UIA
                        // populate every icon normally while NEVER flashing visibly on screen!
                        bool wokeOverflow = false;
                        if (!bestEl && ovBtnCount == 0 && !isStale()) {
                            ovGuard.BeginSilent(!ovWasVisible ? ovW : nullptr, !ovWasVisible);
                            HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
                            if (tb && IsWindow(tb)) {
                                winrt::com_ptr<IUIAutomationElement> tbRoot;
                                winrt::com_ptr<IUIAutomationElementArray> tbArr;
                                if (SUCCEEDED(uia->ElementFromHandle(tb, tbRoot.put())) && tbRoot &&
                                    SUCCEEDED(tbRoot->FindAll(TreeScope_Descendants, cond.get(), tbArr.put())) && tbArr) {
                                    int n = 0; tbArr->get_Length(&n);
                                    for (int i = 0; i < n && i < 128; ++i) {
                                        winrt::com_ptr<IUIAutomationElement> el;
                                        if (FAILED(tbArr->GetElement(i, el.put())) || !el) continue;
                                        BSTR bn = nullptr;
                                        if (FAILED(el->get_CurrentName(&bn)) || !bn) continue;
                                        std::wstring low = LowerCaseStr(bn);
                                        SysFreeString(bn);
                                        if (low.find(L"show hidden") != std::wstring::npos ||
                                            low.find(L"chevron") != std::wstring::npos ||
                                            low.find(L"overflow") != std::wstring::npos) {
                                            winrt::com_ptr<IUIAutomationInvokePattern> chevInv;
                                            if (SUCCEEDED(el->GetCurrentPatternAs(UIA_InvokePatternId, kTrayIidInvoke, chevInv.put_void())) && chevInv) {
                                                if (SUCCEEDED(chevInv->Invoke())) wokeOverflow = true;
                                                break;
                                            }
                                        }
                                    }
                                }
                            }
                            if (wokeOverflow) {
                                for (int attempt = 0; attempt < 8 && !bestEl && !isStale(); ++attempt) {
                                    Sleep(30);
                                    ovW = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
                                    if (ovW && IsWindow(ovW)) {
                                        ovGuard.TrackHwnd(ovW, !ovWasVisible);
                                        bestEl = findInOverflow(ovW, ovBtnCount, bestScore);
                                    }
                                }
                            }
                            // Hide the off-screen overflow window and restore its original coordinates
                            // cleanly BEFORE invoking ShowContextMenu()/Invoke() so it never steals focus
                            // or dismisses the app's newly opened tray menu!
                            ovGuard.Release();
                        }

                        if (bestEl && !isStale()) {
                            AllowSetForegroundWindow(ASFW_ANY);
                            if (j->rightClick) {
                                publishClickAnchor();
                                SetCursorPos(j->clickPt.x, j->clickPt.y);
                                winrt::com_ptr<IUIAutomationElement3> el3;
                                if (SUCCEEDED(bestEl->QueryInterface(kTrayIidElement3, el3.put_void())) && el3) {
                                    invoked = SUCCEEDED(el3->ShowContextMenu());
                                }
                            } else {
                                winrt::com_ptr<IUIAutomationInvokePattern> inv;
                                if (SUCCEEDED(bestEl->GetCurrentPatternAs(UIA_InvokePatternId, kTrayIidInvoke, inv.put_void())) && inv) {
                                    invoked = SUCCEEDED(inv->Invoke());
                                }
                            }
                        }
                    }
                }
            }
            ovGuard.Release();
        }

        // 1b. Post-dispatch Menu Rescue & Tracker (fixes Dropshelf / Proton VPN / WPF / WinUI / Electron
        //     menus spawning far from the Fan and keeps the Background Apps Fan open while the menu is active!)
        if (invoked && j->rightClick && !isStale()) {
            HMONITOR hMon = MonitorFromPoint(j->clickPt, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{sizeof(mi)};
            RECT monRc{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
            RECT wrkRc = monRc;
            if (hMon && GetMonitorInfoW(hMon, &mi)) { monRc = mi.rcMonitor; wrkRc = mi.rcWork; }
            UINT dx = 96, dy = 96;
            float mDpi = (hMon && SUCCEEDED(GetDpiForMonitor(hMon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dy > 0)
                             ? (dy / 96.0f) : 1.0f;

            struct FindNewMenuCtx {
                std::unordered_set<HWND> const* preVis;
                DWORD targetPid;
                DWORD selfPid;
                HWND found;
                int bestScore;
            };
            HWND menuHwnd = nullptr;
            for (int attempt = 0; attempt < 28 && !menuHwnd && !isStale(); ++attempt) {
                Sleep(15);
                if (isStale()) break;
                FindNewMenuCtx ctx{&preVisPopups, targetAppPid, GetCurrentProcessId(), nullptr, 0};
                EnumWindows([](HWND w, LPARAM lp) -> BOOL {
                    if (!IsWindowVisible(w)) return TRUE;
                    BOOL cloaked = FALSE;
                    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
                        return TRUE;
                    }
                    auto* c = (FindNewMenuCtx*)lp;
                    if (c->preVis->count(w)) return TRUE;
                    WCHAR cls[96]{};
                    GetClassNameW(w, cls, ARRAYSIZE(cls));
                    if (_wcsicmp(cls, L"MacDockStackPopupWnd") == 0 ||
                        _wcsicmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
                        _wcsicmp(cls, L"NotifyIconOverflowWindow") == 0 ||
                        _wcsicmp(cls, L"SysShadow") == 0 ||
                        _wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
                        _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
                        wcsstr(cls, L"Tooltip") != nullptr || wcsstr(cls, L"tooltips_class") != nullptr) {
                        return TRUE;
                    }
                    RECT r{};
                    if (!GetWindowRect(w, &r)) return TRUE;
                    int rw = r.right - r.left, rh = r.bottom - r.top;
                    if (rw < 48 || rh < 28 || rw > 680 || rh > 820) return TRUE;
                    DWORD wPid = 0;
                    GetWindowThreadProcessId(w, &wPid);
                    if (wPid == c->selfPid && wcscmp(cls, L"#32768") != 0 &&
                        wcsncmp(cls, L"MacDockTrayMenuHost_", 20) != 0) {
                        return TRUE;
                    }
                    LONG_PTR style = GetWindowLongPtrW(w, GWL_STYLE);
                    LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
                    bool isMenuCls = (wcscmp(cls, L"#32768") == 0 ||
                                      wcsstr(cls, L"Popup") != nullptr ||
                                      wcsstr(cls, L"Menu") != nullptr ||
                                      wcsstr(cls, L"DropShadow") != nullptr);
                    bool isPopupLike = ((style & WS_POPUP) != 0) || ((ex & (WS_EX_TOPMOST | WS_EX_TOOLWINDOW)) != 0);
                    int sc = 0;
                    if (wcscmp(cls, L"#32768") == 0) sc = 100;
                    else if (c->targetPid != 0 && wPid == c->targetPid && (isPopupLike || isMenuCls)) sc = 95;
                    else if (isMenuCls && isPopupLike) sc = 80;
                    else if (isPopupLike && (ex & WS_EX_TOPMOST)) sc = 65;
                    else if (isPopupLike) sc = 50;
                    if (sc > c->bestScore) {
                        c->bestScore = sc;
                        c->found = w;
                    }
                    return TRUE;
                }, (LPARAM)&ctx);
                if (ctx.found) menuHwnd = ctx.found;
            }

            if (menuHwnd && IsWindow(menuHwnd) && !isStale()) {
                g_activeTrayMenuHwnd.store(menuHwnd, std::memory_order_relaxed);
                auto snapMenuIfMisplaced = [&](HWND mh) {
                    if (isStale() || !mh || !IsWindow(mh) || !IsWindowVisible(mh)) return;
                    BOOL cloaked = FALSE;
                    if (SUCCEEDED(DwmGetWindowAttribute(mh, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
                        return;
                    }
                    RECT mr{};
                    if (!GetWindowRect(mh, &mr)) return;
                    int mw = mr.right - mr.left, mhPx = mr.bottom - mr.top;
                    if (mw < 48 || mhPx < 28) return;
                    // Universal click-distance check: if ANY tray menu opens more than ~96 DIP away
                    // from the clicked Fan/Grid icon (top-left, left/right hot-corner tray, or another
                    // monitor), snap it cleanly beside clickPt inside the monitor work area.
                    int dxRect = 0;
                    if (j->clickPt.x < mr.left) dxRect = mr.left - j->clickPt.x;
                    else if (j->clickPt.x > mr.right) dxRect = j->clickPt.x - mr.right;
                    int dyRect = 0;
                    if (j->clickPt.y < mr.top) dyRect = mr.top - j->clickPt.y;
                    else if (j->clickPt.y > mr.bottom) dyRect = j->clickPt.y - mr.bottom;
                    float distToMenu = std::hypot((float)dxRect, (float)dyRect);
                    if (distToMenu > 96.0f * mDpi) {
                        int offX = (int)std::lround(34.0f * mDpi);
                        int pad = (int)std::lround(10.0f * mDpi);
                        int nx = (j->clickPt.x + offX + mw <= wrkRc.right - pad)
                                     ? (j->clickPt.x + offX)
                                     : (j->clickPt.x - offX - mw);
                        nx = std::clamp(nx, (int)wrkRc.left + pad, std::max((int)wrkRc.left + pad, (int)wrkRc.right - mw - pad));
                        int ny = j->clickPt.y - mhPx + (int)std::lround(18.0f * mDpi);
                        ny = std::clamp(ny, (int)wrkRc.top + pad, std::max((int)wrkRc.top + pad, (int)wrkRc.bottom - mhPx - pad));
                        SetWindowPos(mh, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                    }
                };
                snapMenuIfMisplaced(menuHwnd);
                // Re-verify after WPF/WinUI/Electron initial layout passes settle
                Sleep(35);
                snapMenuIfMisplaced(menuHwnd);
                Sleep(55);
                snapMenuIfMisplaced(menuHwnd);
            }
        }

        // 2. Fallback:
        //    - Right-click: open a clean context menu right at the cursor (NEVER unexpectedly launch File Explorer!)
        //    - Left-click:  launch/focus executable (e.g. Windhawk, Windows Security, Discord)
        if (!invoked && !isStale()) {
            if (j->rightClick) {
                if (HWND mw = g_modWindow.load()) {
                    auto* req = new TrayFallbackMenuReq{j->item, j->clickPt};
                    if (!PostMessageW(mw, kShowTrayFallbackMenuMessage, 0, (LPARAM)req)) delete req;
                }
            } else if (!j->item.exePath.empty()) {
                std::wstring lowE = LowerCaseStr(j->item.exePath);
                if (lowE.find(L"securityhealth") != std::wstring::npos) {
                    ShellExecuteW(nullptr, L"open", L"windowsdefender:", nullptr, nullptr, SW_SHOWNORMAL);
                } else {
                    ShellExecuteW(nullptr, L"open", j->item.exePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
        }

        if (SUCCEEDED(hrCo)) CoUninitialize();
        return 0;
    }, job)) {
        delete job;
    }
}

void RefreshSwitcherSurfacesOnThread();

void PrewarmTrayOverflowOnceAsync() {
    if (g_unloading || g_isShellHost || g_isAppProcess) return;
    bool hasTrayWidget = false;
    for (auto const& wc : g_settings.liveWidgets) {
        if (wc.mode == LiveWidgetMode::TrayApps) { hasTrayWidget = true; break; }
    }
    if (!hasTrayWidget) return;
    static std::atomic<bool> s_prewarmStarted{false};
    if (s_prewarmStarted.exchange(true, std::memory_order_acq_rel)) return;

    SpawnDetachedWorker([](LPVOID) -> DWORD {
        for (int i = 0; i < 18; ++i) {
            if (g_unloading.load(std::memory_order_acquire)) return 0;
            Sleep(50);
        }
        if (g_unloading.load(std::memory_order_acquire)) return 0;

        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            std::unique_lock<std::mutex> ovLock(g_trayOverflowInvokeMutex);
            HWND ovW = g_trayOverflowHwnd.load();
            if (!ovW || !IsWindow(ovW)) ovW = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
            // If user already opened ^ or it's visible, skip pre-warming completely.
            if (!g_unloading.load(std::memory_order_acquire) && !(ovW && IsWindow(ovW) && IsWindowVisible(ovW))) {
                static constexpr GUID kClsidUia8 = {0xe22ad333, 0xb25f, 0x460c, {0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9}};
                static constexpr GUID kClsidUia  = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
                static constexpr GUID kIidUia    = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};
                static constexpr GUID kIidInvoke = {0xfb377fbe, 0x8ea6, 0x46d5, {0x9c, 0x73, 0x64, 0x99, 0x64, 0x2d, 0x30, 0x59}};
                winrt::com_ptr<IUIAutomation> uia;
                HRESULT hrU = CoCreateInstance(kClsidUia8, nullptr, CLSCTX_INPROC_SERVER, kIidUia, uia.put_void());
                if (FAILED(hrU)) hrU = CoCreateInstance(kClsidUia, nullptr, CLSCTX_INPROC_SERVER, kIidUia, uia.put_void());
                if (SUCCEEDED(hrU) && uia) {
                    VARIANT vBtn{}; vBtn.vt = VT_I4; vBtn.lVal = UIA_ButtonControlTypeId;
                    winrt::com_ptr<IUIAutomationCondition> cond;
                    if (SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, vBtn, cond.put())) && cond) {
                        auto countOvBtns = [&](HWND w) -> int {
                            if (!w || !IsWindow(w)) return 0;
                            winrt::com_ptr<IUIAutomationElement> root;
                            winrt::com_ptr<IUIAutomationElementArray> arr;
                            if (FAILED(uia->ElementFromHandle(w, root.put())) || !root) return 0;
                            if (FAILED(root->FindAll(TreeScope_Descendants, cond.get(), arr.put())) || !arr) return 0;
                            int len = 0; arr->get_Length(&len);
                            return len;
                        };
                        if (countOvBtns(ovW) == 0) {
                            bool hasOrig = false;
                            int origX = 0, origY = 0;
                            g_silentOverflowSavedX.store(INT_MIN, std::memory_order_relaxed);
                            g_silentOverflowSavedY.store(INT_MIN, std::memory_order_relaxed);
                            g_silentOverflowWake.fetch_add(1, std::memory_order_acq_rel);
                            if (ovW && IsWindow(ovW)) {
                                RECT rc{};
                                if (GetWindowRect(ovW, &rc) && rc.left > -20000 && rc.top > -20000) {
                                    origX = rc.left; origY = rc.top; hasOrig = true;
                                }
                                if (SetWindowPos_Original) {
                                    SetWindowPos_Original(ovW, nullptr, -28000, -28000, 0, 0,
                                                          SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                                }
                            }
                            bool woke = false;
                            HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
                            if (tb && IsWindow(tb)) {
                                winrt::com_ptr<IUIAutomationElement> tbRoot;
                                winrt::com_ptr<IUIAutomationElementArray> tbArr;
                                if (SUCCEEDED(uia->ElementFromHandle(tb, tbRoot.put())) && tbRoot &&
                                    SUCCEEDED(tbRoot->FindAll(TreeScope_Descendants, cond.get(), tbArr.put())) && tbArr) {
                                    int n = 0; tbArr->get_Length(&n);
                                    for (int i = 0; i < n && i < 128; ++i) {
                                        winrt::com_ptr<IUIAutomationElement> el;
                                        if (FAILED(tbArr->GetElement(i, el.put())) || !el) continue;
                                        BSTR bn = nullptr;
                                        if (FAILED(el->get_CurrentName(&bn)) || !bn) continue;
                                        std::wstring low = LowerCaseStr(bn);
                                        SysFreeString(bn);
                                        if (low.find(L"show hidden") != std::wstring::npos ||
                                            low.find(L"chevron") != std::wstring::npos ||
                                            low.find(L"overflow") != std::wstring::npos) {
                                            winrt::com_ptr<IUIAutomationInvokePattern> chevInv;
                                            if (SUCCEEDED(el->GetCurrentPatternAs(UIA_InvokePatternId, kIidInvoke, chevInv.put_void())) && chevInv) {
                                                if (SUCCEEDED(chevInv->Invoke())) woke = true;
                                                break;
                                            }
                                        }
                                    }
                                }
                            }
                            if (woke) {
                                for (int attempt = 0; attempt < 8 && !g_unloading.load(std::memory_order_acquire); ++attempt) {
                                    Sleep(30);
                                    ovW = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
                                    if (ovW && IsWindow(ovW) && countOvBtns(ovW) > 0) break;
                                }
                            }
                            if (!ovW || !IsWindow(ovW)) ovW = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
                            if (!hasOrig) {
                                int sx = g_silentOverflowSavedX.load(std::memory_order_relaxed);
                                int sy = g_silentOverflowSavedY.load(std::memory_order_relaxed);
                                if (sx > -20000 && sy > -20000) { origX = sx; origY = sy; hasOrig = true; }
                            }
                            if (ovW && IsWindow(ovW)) {
                                if (ShowWindow_Original) ShowWindow_Original(ovW, SW_HIDE);
                                else ShowWindow(ovW, SW_HIDE);
                                if (hasOrig) {
                                    if (SetWindowPos_Original) {
                                        SetWindowPos_Original(ovW, nullptr, origX, origY, 0, 0,
                                                              SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                                    } else {
                                        SetWindowPos(ovW, nullptr, origX, origY, 0, 0,
                                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                                    }
                                }
                            }
                            g_silentOverflowWake.fetch_sub(1, std::memory_order_acq_rel);
                        }
                    }
                }
            }
        }
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return 0;
    }, nullptr);
}

void RefreshTrayOverflowNow() {
    if (g_unloading) return;
    if (auto root = g_trayOverflowRoot.get()) {
        Try([&] { ApplyTrayTooltipsOnRoot(root, g_settings.dockEnabled && g_settings.trayHideTooltips); },
            L"Overflow tooltips");
    }
    if (!g_settings.dockEnabled || !g_settings.trayStyleOverflow) return;
    HWND ovHwnd = g_trayOverflowHwnd.load();
    if (!ovHwnd || !IsWindow(ovHwnd)) {
        ovHwnd = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr);
        if (ovHwnd) g_trayOverflowHwnd.store(ovHwnd);
    }
    if (ovHwnd) ResetTrayOverflowHwnd(ovHwnd);
    if (auto root = g_trayOverflowRoot.get()) {
        Try([&] { StyleTrayOverflow(root); }, L"TrayOverflow refresh");
    }
    Try(RefreshSwitcherSurfacesOnThread);
}

int g_popupPolishTicks = 0;

void SchedulePopupPolish() {
    HWND w = EnsureModWindow();
    if (!w || g_unloading) return;
    g_popupPolishTicks = 4;
    SetTimer(w, kPopupPolishTimer, 20, nullptr);
}

bool IsJumpListHeaderText(std::wstring const& lower) {
    static constexpr PCWSTR kHeaders[] = {
        L"tasks",           L"recent",          L"frequent",      L"pinned",
        L"most visited",    L"recently closed", L"destinations",  L"recommended",
        L"frequent folders", L"recent folders",
    };
    for (PCWSTR h : kHeaders) {
        if (lower == h) return true;
    }
    return false;
}

bool RowHasVisibleIcon(wux::FrameworkElement const& row) {
    bool found = false;
    ForEachDescendant(row, 6, [&](wux::FrameworkElement const& el) {
        if (found) return false;
        if (el.Visibility() != Visibility::Visible || el.Opacity() <= 0.01) return false;
        if (auto img = el.try_as<wuxc::Image>()) {
            if (img.Source() && img.ActualWidth() > 0 && img.ActualHeight() > 0) {
                found = true;
                return false;
            }
        }
        auto cls = winrt::get_class_name(el);
        std::wstring_view v(cls);
        if ((v == L"Windows.UI.Xaml.Controls.FontIcon" ||
             v == L"Windows.UI.Xaml.Controls.SymbolIcon" ||
             v == L"Windows.UI.Xaml.Controls.PathIcon" ||
             v == L"Windows.UI.Xaml.Controls.BitmapIcon" ||
             v == L"Windows.UI.Xaml.Controls.IconSourceElement") &&
            el.ActualWidth() > 0 && el.ActualHeight() > 0) {
            found = true;
            return false;
        }
        return true;
    });
    return found;
}

// Hides or cleanly left-aligns Jump List section headers (e.g. "Tasks") inside
// taskbar right-click popups without touching clickable action items.
bool PolishJumpListPopup(wux::FrameworkElement const& popupRoot) {
    extern bool g_dockMenuOpen;
    if (!popupRoot || g_unloading || g_dockMenuOpen || g_trashMenuFor.get() || g_folderStackFlyoutOpen) return false;
    if (IsPreviewFrame(popupRoot)) return false;

    std::vector<std::pair<wuxc::TextBlock, std::wstring>> candidates;
    ForEachDescendant(popupRoot, 14, [&](wux::FrameworkElement const& el) {
        if (el.Name() == kSwitcherSurfaceName) return false;
        if (auto tb = el.try_as<wuxc::TextBlock>()) {
            std::wstring lower = LowerTrim(tb.Text());
            if (!lower.empty() && IsJumpListHeaderText(lower)) {
                candidates.emplace_back(tb, std::move(lower));
            }
            return false;
        }
        return true;
    });
    if (candidates.empty()) return false;

    bool changed = false;
    bool hide = g_settings.hideJumpListHeaders;
    for (auto const& [tb, lower] : candidates) {
        wux::FrameworkElement row{nullptr};
        wuxc::Panel listPanel{nullptr};
        bool enabledClickable = false;

        wux::DependencyObject cur = tb;
        for (int depth = 0; cur && cur != popupRoot && depth < 10; depth++) {
            auto parent = wuxm::VisualTreeHelper::GetParent(cur);
            if (auto fe = cur.try_as<wux::FrameworkElement>()) {
                auto cls = winrt::get_class_name(fe);
                std::wstring_view v(cls);
                if (v == L"Windows.UI.Xaml.Controls.MenuFlyoutItem" ||
                    v == L"Windows.UI.Xaml.Controls.MenuFlyoutSubItem" ||
                    v == L"Windows.UI.Xaml.Controls.ToggleMenuFlyoutItem" ||
                    v == L"Windows.UI.Xaml.Controls.Button") {
                    if (auto ctrl = fe.try_as<wuxc::Control>();
                        ctrl && ctrl.IsEnabled() && ctrl.IsHitTestVisible()) {
                        enabledClickable = true;
                    }
                    row = fe;
                } else if (v.find(L"Header") != std::wstring_view::npos ||
                           v == L"Windows.UI.Xaml.Controls.ListViewItem") {
                    row = fe;
                }
                if (auto pPanel = parent ? parent.try_as<wuxc::Panel>() : nullptr) {
                    auto pCls = winrt::get_class_name(pPanel);
                    std::wstring_view pv(pCls);
                    if (pv.find(L"StackPanel") != std::wstring_view::npos) {
                        row = fe;
                        listPanel = pPanel;
                        break;
                    }
                }
            }
            cur = parent;
        }

        if (!row || row == popupRoot) continue;
        // Never touch an enabled clickable menu item that carries an icon (e.g. an app named "Tasks").
        if (enabledClickable && RowHasVisibleIcon(row)) continue;

        // Verify this row only contains this single header label (never a multi-item container).
        bool hasOtherText = false;
        ForEachDescendant(row, 8, [&](wux::FrameworkElement const& el) {
            if (hasOtherText) return false;
            if (auto otherTb = el.try_as<wuxc::TextBlock>(); otherTb && otherTb != tb) {
                std::wstring t = LowerTrim(otherTb.Text());
                if (!t.empty() && t != lower) hasOtherText = true;
            }
            return !hasOtherText;
        });
        if (hasOtherText) continue;

        if (hide) {
            if (row.Visibility() != Visibility::Collapsed) {
                row.Visibility(Visibility::Collapsed);
                changed = true;
            }
            // Also collapse a stray separator if it ends up as the very first visible item.
            if (listPanel) {
                for (auto const& item : listPanel.Children()) {
                    auto fe = item.try_as<wux::FrameworkElement>();
                    if (!fe || fe.Visibility() == Visibility::Collapsed) continue;
                    auto cls = winrt::get_class_name(fe);
                    if (cls == L"Windows.UI.Xaml.Controls.MenuFlyoutSeparator") {
                        fe.Visibility(Visibility::Collapsed);
                        changed = true;
                    }
                    break;
                }
            }
        } else {
            // Keep the header visible, but fix its giant vertical gap and horizontal offset.
            if (row.Visibility() == Visibility::Collapsed) {
                row.Visibility(Visibility::Visible);
                changed = true;
            }
            row.MinHeight(0);
            row.Height(NAN);
            row.Margin({0, 0, 0, 0});
            row.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
            if (auto ctrl = row.try_as<wuxc::Control>()) {
                ctrl.Padding({12, 4, 12, 4});
                ctrl.HorizontalContentAlignment(wux::HorizontalAlignment::Left);
            }
            // Collapse any empty leading icon column in the header's inner Grid.
            ForEachDescendant(row, 4, [&](wux::FrameworkElement const& el) {
                if (auto grid = el.try_as<wuxc::Grid>(); grid && grid.ColumnDefinitions().Size() >= 2) {
                    if (!RowHasVisibleIcon(grid)) {
                        grid.ColumnDefinitions().GetAt(0).Width({0, wux::GridUnitType::Pixel});
                    }
                }
                return true;
            });
            wux::DependencyObject walk = tb;
            for (int d = 0; walk && walk != row && d < 8; d++) {
                if (auto fe = walk.try_as<wux::FrameworkElement>()) {
                    fe.Margin({0, 0, 0, 0});
                    fe.HorizontalAlignment(wux::HorizontalAlignment::Left);
                    fe.VerticalAlignment(wux::VerticalAlignment::Center);
                    if (auto b = fe.try_as<wuxc::Border>()) b.Padding({0, 0, 0, 0});
                    if (auto cp = fe.try_as<wuxc::ContentPresenter>()) cp.Padding({0, 0, 0, 0});
                }
                walk = wuxm::VisualTreeHelper::GetParent(walk);
            }
            tb.Padding({0, 0, 0, 0});
            changed = true;
        }
    }

    if (changed) {
        popupRoot.InvalidateMeasure();
        popupRoot.UpdateLayout();
        DWORD thread = GetCurrentThreadId();
        std::vector<SwitcherSurface*> toReshape;
        {
            std::lock_guard lock(g_taskViewMutex);
            for (auto& s : g_switcherSurfaces) {
                if (s.thread == thread &&
                    (s.kind == SwitcherKind::Switcher || s.kind == SwitcherKind::Menu)) {
                    toReshape.push_back(&s);
                }
            }
        }
        for (auto* s : toReshape) Try([&] { ShapeSwitcherSurface(*s); });
    }
    return changed;
}

// Applies dock-matched frosted glass to open taskbar XAML MenuFlyouts (Start
// Win+X menu, app Jump Lists, dock menu, and Recycle Bin menu) and cleans up
// Jump List section headers like "Tasks".
void StyleTaskbarFlyoutPopups() {
    if (g_unloading) return;
    auto stylePresenter = [](wux::FrameworkElement const& el) -> bool {
        auto cls = winrt::get_class_name(el);
        bool isMenuP = (cls == L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter");
        bool isStackP = false;
        if (!isMenuP && cls == L"Windows.UI.Xaml.Controls.FlyoutPresenter") {
            ForEachDescendant(el, 5, [&](wux::FrameworkElement const& d) {
                if (d.Name() == L"MacDockStackRoot") {
                    isStackP = true;
                    return false;
                }
                return true;
            });
        }
        if (!isMenuP && !isStackP) return true;
        if (g_settings.menuStyleEnabled && wuxm::VisualTreeHelper::GetChildrenCount(el) > 0) {
            if (auto border = wuxm::VisualTreeHelper::GetChild(el, 0).try_as<wuxc::Border>()) {
                AttachSwitcherSurface(el, false, SwitcherKind::Menu, border);
            }
        }
        return false;
    };
    for (auto& f : g_frames) {
        auto frame = f.get();
        auto root = frame ? frame.XamlRoot() : nullptr;
        if (!root) continue;
        Try([&] {
            for (auto const& popup : wuxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(root)) {
                auto child = popup.Child().try_as<wux::FrameworkElement>();
                if (!child) continue;
                if (stylePresenter(child)) {
                    ForEachDescendant(child, 4, stylePresenter);
                }
                PolishJumpListPopup(child);
            }
        }, L"Taskbar flyout blur");
    }
}

void RestoreOneSwitcherSurface(SwitcherSurface& s) {
    Try([&] {
        s.sizeChanged.revoke();
        s.hostSizeChanged.revoke();
        s.themeChanged.revoke();
        if (s.brushOpToken && s.originalBg) {
            if (auto origBrush = s.originalBg.try_as<wuxm::Brush>()) {
                origBrush.UnregisterPropertyChangedCallback(wuxm::Brush::OpacityProperty(),
                                                            s.brushOpToken);
            }
            s.brushOpToken = 0;
        }
        if (s.isSibling && s.surface.root) {
            wuxh::ElementCompositionPreview::GetElementVisual(s.surface.root)
                .StopAnimation(L"Opacity");
        }
        if (auto target = s.target.get()) {
            if (s.visToken) {
                target.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                         s.visToken);
                s.visToken = 0;
            }
            if (s.bgDp && s.bgToken) target.UnregisterPropertyChangedCallback(s.bgDp, s.bgToken);
            if (s.borderDp && s.borderToken) {
                target.UnregisterPropertyChangedCallback(s.borderDp, s.borderToken);
            }
            if (s.bgDp) RestoreLocalValue(target, s.bgDp, s.originalBg);
            if (s.borderDp) RestoreLocalValue(target, s.borderDp, s.originalBorder);
        }
        ReleaseSwitcherGlass(s, false);
        RemoveSurfaceBlur(s.surface);
        if (auto host = s.host.get()) {
            uint32_t index = 0;
            wux::UIElement child =
                s.wrapper ? s.wrapper.as<wux::UIElement>() : s.surface.root.as<wux::UIElement>();
            if (child && host.Children().IndexOf(child, index)) host.Children().RemoveAt(index);
        }
        if (s.wrapper) {
            s.wrapper.Children().Clear();
            s.wrapper = nullptr;
        }
    });
}

void PutBackSwitcherSurfaces() {
    PutBackSwitcherCardHosts();
    DWORD thread = GetCurrentThreadId();
    std::list<SwitcherSurface> mine;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto it = g_switcherSurfaces.begin(); it != g_switcherSurfaces.end();) {
            auto next = std::next(it);
            if (it->thread == thread) mine.splice(mine.end(), g_switcherSurfaces, it);
            it = next;
        }
    }
    for (auto& s : mine) RestoreOneSwitcherSurface(s);
}

void RefreshSwitcherSurfacesOnThread() {
    if (!g_isShellHost && (!g_settings.previewStyleEnabled || g_unloading)) {
        if (auto bg = g_previewNativeBgCtrl.get()) {
            Try([&] { Release(bg, wux::UIElement::OpacityProperty()); });
            g_previewNativeBgCtrl = nullptr;
        }
    }
    DWORD thread = GetCurrentThreadId();
    std::list<SwitcherSurface> toRestore;
    std::vector<SwitcherSurface*> active;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto it = g_switcherSurfaces.begin(); it != g_switcherSurfaces.end();) {
            auto next = std::next(it);
            if (it->thread == thread) {
                if (!it->target.get() || !SwitcherKindEnabled(it->kind)) {
                    toRestore.splice(toRestore.end(), g_switcherSurfaces, it);
                } else {
                    active.push_back(&*it);
                }
            }
            it = next;
        }
    }
    for (auto& s : toRestore) RestoreOneSwitcherSurface(s);
    for (auto* s : active) Try([&] { ApplySwitcherLook(*s); });
    RefreshSwitcherCardsOnThread();
}

void RefreshSwitcherSurfaces() {
    std::vector<DWORD> threads;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& s : g_switcherSurfaces) {
            if (std::find(threads.begin(), threads.end(), s.thread) == threads.end()) {
                threads.push_back(s.thread);
            }
        }
        for (auto& h : g_switcherCardHosts) {
            if (std::find(threads.begin(), threads.end(), h.thread) == threads.end()) {
                threads.push_back(h.thread);
            }
        }
    }
    for (DWORD thread : threads) {
        HWND w = nullptr;
        EnumThreadWindows(
            thread,
            [](HWND h, LPARAM l) -> BOOL {
                *(HWND*)l = h;
                return FALSE;
            },
            (LPARAM)&w);
        if (w) RunFromWindowThread(w, [](void*) { RefreshSwitcherSurfacesOnThread(); }, nullptr);
    }
}

// On the calling thread, the Task Views it owns.
void PutBackTaskViews() {
    PutBackSwitcherSurfaces();
    DWORD thread = GetCurrentThreadId();
    std::list<TaskViewLayout> mine;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto it = g_taskViews.begin(); it != g_taskViews.end();) {
            auto next = std::next(it);
            if (it->thread == thread) mine.splice(mine.end(), g_taskViews, it);
            it = next;
        }
    }
    for (auto& v : mine) {
        Try([&] {
            if (v.settleTimer) {
                v.settleTimer.Stop();
                v.settleTimer = nullptr;
            }
            v.gridSizeChanged.revoke();
            v.windowsSizeChanged.revoke();
            v.desktopsSizeChanged.revoke();
            if (auto wRow = v.wRowRef.get(); wRow && v.wRowHeightToken) {
                wRow.UnregisterPropertyChangedCallback(wuxc::RowDefinition::HeightProperty(),
                                                       v.wRowHeightToken);
            }
            if (auto dRow = v.dRowRef.get(); dRow && v.dRowHeightToken) {
                dRow.UnregisterPropertyChangedCallback(wuxc::RowDefinition::HeightProperty(),
                                                       v.dRowHeightToken);
            }
            if (auto desktops = v.desktops.get()) {
                if (v.desktopMarginToken) {
                    desktops.UnregisterPropertyChangedCallback(
                        wux::FrameworkElement::MarginProperty(), v.desktopMarginToken);
                }
                PutBackTaskViewValues(desktops, v.desktopValues);
            }
            for (auto& o : v.extraOverrides) {
                if (auto target = o.element.get(); target && o.dp) {
                    RestoreLocalValue(target, o.dp, o.original);
                }
            }
            v.extraOverrides.clear();
            if (auto windows = v.windows.get()) {
                if (v.windowsMarginToken) {
                    windows.UnregisterPropertyChangedCallback(
                        wux::FrameworkElement::MarginProperty(), v.windowsMarginToken);
                }
                if (v.windowsRowToken) {
                    windows.UnregisterPropertyChangedCallback(wuxc::Grid::RowProperty(),
                                                              v.windowsRowToken);
                }
                if (v.windowsRowSpanToken) {
                    windows.UnregisterPropertyChangedCallback(wuxc::Grid::RowSpanProperty(),
                                                              v.windowsRowSpanToken);
                }
                PutBackTaskViewValues(windows, v.windowValues);
            }
            if (auto grid = v.grid.get()) {
                RestoreLocalValue(grid, wux::FrameworkElement::MaxHeightProperty(),
                                  v.gridMaxHeight);
                auto rows = grid.RowDefinitions();
                if (rows && rows.Size() == v.rows.size()) {
                    for (uint32_t i = 0; i < rows.Size(); i++) {
                        rows.GetAt(i).Height(v.rows[i]);
                        if (i < v.rowMinHeights.size()) {
                            rows.GetAt(i).MinHeight(v.rowMinHeights[i]);
                        }
                    }
                }
            }
        });
    }
}

struct JumpViewHost {
    DWORD thread = 0;
    winrt::weak_ref<wux::FrameworkElement> root;
    wux::FrameworkElement::SizeChanged_revoker sizeChanged;
    wux::FrameworkElement::LayoutUpdated_revoker layoutUpdated;
    bool polishing = false;
};

[[clang::no_destroy]] std::list<JumpViewHost> g_jumpViewHosts;
std::mutex g_jumpViewMutex;

void ReleaseJumpViewsOnThread();

void RestoreTaskViews() {
    std::vector<DWORD> threads;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& v : g_taskViews) {
            if (std::find(threads.begin(), threads.end(), v.thread) == threads.end()) {
                threads.push_back(v.thread);
            }
        }
        for (auto& s : g_switcherSurfaces) {
            if (std::find(threads.begin(), threads.end(), s.thread) == threads.end()) {
                threads.push_back(s.thread);
            }
        }
    }
    {
        std::lock_guard lock(g_jumpViewMutex);
        for (auto& h : g_jumpViewHosts) {
            if (std::find(threads.begin(), threads.end(), h.thread) == threads.end()) {
                threads.push_back(h.thread);
            }
        }
    }
    for (DWORD thread : threads) {
        HWND w = nullptr;
        EnumThreadWindows(
            thread,
            [](HWND h, LPARAM l) -> BOOL {
                *(HWND*)l = h;
                return FALSE;
            },
            (LPARAM)&w);
        if (w) {
            RunFromWindowThread(w, [](void*) {
                PutBackTaskViews();
                ReleaseJumpViewsOnThread();
            }, nullptr);
        }
    }
}

struct JumpListSavedProp {
    winrt::weak_ref<wux::FrameworkElement> el;
    wf::IInspectable origH{nullptr}, origMinH{nullptr}, origMaxH{nullptr}, origVAlign{nullptr};
    bool shiftedY = false;
};

struct JumpListSavedRow {
    winrt::weak_ref<wuxc::RowDefinition> row;
    wux::GridLength origHeight{1, wux::GridUnitType::Star};
};

struct JumpListShrinkState {
    DWORD thread = 0;
    winrt::weak_ref<wux::FrameworkElement> root;
    int lastVisibleItems = -1;
    bool applied = false;
    std::vector<JumpListSavedProp> saved;
    std::vector<JumpListSavedRow> savedRows;
};

[[clang::no_destroy]] std::list<JumpListShrinkState> g_jlShrinkStates;

void ResetJumpListShrinkOnThread() {
    DWORD tid = GetCurrentThreadId();
    for (auto it = g_jlShrinkStates.begin(); it != g_jlShrinkStates.end();) {
        if (it->thread != tid) {
            ++it;
            continue;
        }
        for (auto& sr : it->savedRows) {
            if (auto rd = sr.row.get()) {
                Try([&] { rd.Height(sr.origHeight); });
            }
        }
        for (auto& sp : it->saved) {
            if (auto fe = sp.el.get()) {
                Try([&] {
                    RestoreLocalValue(fe, wux::FrameworkElement::HeightProperty(), sp.origH);
                    RestoreLocalValue(fe, wux::FrameworkElement::MinHeightProperty(), sp.origMinH);
                    RestoreLocalValue(fe, wux::FrameworkElement::MaxHeightProperty(), sp.origMaxH);
                    RestoreLocalValue(fe, wux::FrameworkElement::VerticalAlignmentProperty(),
                                      sp.origVAlign);
                    if (sp.shiftedY) SetTranslation(fe, 0, 0);
                });
            }
        }
        it = g_jlShrinkStates.erase(it);
    }
}

JumpListShrinkState& ShrinkStateForThread() {
    DWORD tid = GetCurrentThreadId();
    for (auto& st : g_jlShrinkStates) {
        if (st.thread == tid) return st;
    }
    auto& st = g_jlShrinkStates.emplace_back();
    st.thread = tid;
    return st;
}

void SaveShrinkProp(JumpListShrinkState& st, wux::FrameworkElement const& fe, bool shiftedY = false) {
    for (auto& sp : st.saved) {
        if (sp.el.get() == fe) {
            if (shiftedY) sp.shiftedY = true;
            return;
        }
    }
    JumpListSavedProp sp;
    sp.el = winrt::make_weak(fe);
    sp.origH = fe.ReadLocalValue(wux::FrameworkElement::HeightProperty());
    sp.origMinH = fe.ReadLocalValue(wux::FrameworkElement::MinHeightProperty());
    sp.origMaxH = fe.ReadLocalValue(wux::FrameworkElement::MaxHeightProperty());
    sp.origVAlign = fe.ReadLocalValue(wux::FrameworkElement::VerticalAlignmentProperty());
    sp.shiftedY = shiftedY;
    st.saved.push_back(std::move(sp));
}

void SaveShrinkRow(JumpListShrinkState& st, wuxc::RowDefinition const& rd) {
    for (auto const& sr : st.savedRows) {
        if (sr.row.get() == rd) return;
    }
    st.savedRows.push_back({winrt::make_weak(rd), rd.Height()});
}

// Measures unused empty space left below the last visible Jump List item
// (e.g. after "New private window" in Brave or "Search" in YouTube when the
// "Tasks" header was hidden) and tightens the items ListView, its Star Grid row,
// and the Jump List backdrop card downward while keeping the bottom anchored
// right above the dock.
void ShrinkJumpListGap(wux::FrameworkElement const& root, int hiddenHeaders) {
    if (!g_isShellHost || !root || hiddenHeaders <= 0 || g_unloading) return;

    struct LvInfo {
        wuxc::ListView lv{nullptr};
        float topY = 0;
        bool isSystem = false;
        bool isJump = false;
    };
    std::vector<LvInfo> lists;
    ForEachDescendant(root, 18, [&](wux::FrameworkElement const& el) {
        if (auto lv = el.try_as<wuxc::ListView>()) {
            if (lv.Visibility() == Visibility::Visible && lv.ActualHeight() > 16.0) {
                LvInfo info{lv, 0.0f, false, false};
                Try([&] { info.topY = lv.TransformToVisual(root).TransformPoint({0, 0}).Y; });
                std::wstring nm(lv.Name());
                if (LowerTrim(nm).find(L"system") != std::wstring::npos) info.isSystem = true;
                ForEachDescendant(lv, 16, [&](wux::FrameworkElement const& c) {
                    auto cls = winrt::get_class_name(c);
                    std::wstring_view v(cls);
                    if (v == L"JumpViewUI.SystemItemListViewItem") info.isSystem = true;
                    else if (v == L"JumpViewUI.JumpListListViewItem" ||
                             v == L"Windows.UI.Xaml.Controls.ListViewHeaderItem") {
                        info.isJump = true;
                    }
                    return !(info.isSystem || info.isJump);
                });
                lists.push_back(std::move(info));
            }
            return false;
        }
        return true;
    });
    if (lists.empty()) return;

    std::sort(lists.begin(), lists.end(),
              [](LvInfo const& a, LvInfo const& b) { return a.topY < b.topY; });

    wuxc::ListView itemsList{nullptr};
    wuxc::ListView sysList{nullptr};
    for (auto const& l : lists) {
        if (!itemsList && (l.isJump || !l.isSystem)) itemsList = l.lv;
        else if (!sysList && l.isSystem) sysList = l.lv;
    }
    if (!sysList && lists.size() >= 2 && lists.back().lv != itemsList) sysList = lists.back().lv;
    if (!itemsList) return;

    // Never shrink a scrollable Jump List (e.g. File Explorer with many pinned folders).
    wuxc::ScrollViewer sv{nullptr};
    ForEachDescendant(itemsList, 8, [&](wux::FrameworkElement const& el) {
        if (sv) return false;
        if (auto s = el.try_as<wuxc::ScrollViewer>()) {
            sv = s;
            return false;
        }
        return true;
    });
    if (sv && sv.ScrollableHeight() > 1.5) return;

    float maxItemBottomInRoot = -1.0f;
    float maxItemBottomInList = -1.0f;
    int visibleItems = 0;
    // Depth 16 reaches inside ListView -> Border -> ScrollViewer -> Grid ->
    // ScrollContentPresenter -> ItemsPresenter -> ItemsStackPanel -> JumpListListViewItem.
    ForEachDescendant(itemsList, 16, [&](wux::FrameworkElement const& el) {
        auto item = el.try_as<wuxc::ListViewItem>();
        if (!item) return true;
        if (item.Visibility() != Visibility::Visible || item.ActualHeight() <= 1.0) return false;
        Try([&] {
            wf::Rect box{0, 0, (float)item.ActualWidth(), (float)item.ActualHeight()};
            auto bRoot = item.TransformToVisual(root).TransformBounds(box);
            auto bList = item.TransformToVisual(itemsList).TransformBounds(box);
            maxItemBottomInRoot = std::max(maxItemBottomInRoot, bRoot.Y + bRoot.Height);
            maxItemBottomInList = std::max(maxItemBottomInList, bList.Y + bList.Height);
            visibleItems++;
        });
        return false;
    });
    if (visibleItems == 0 || maxItemBottomInRoot <= 0.0f) return;

    // If a different app's Jump List opened in the reused CoreWindow, clear prior shrink first.
    auto& st = ShrinkStateForThread();
    if (st.lastVisibleItems >= 0 &&
        (st.root.get() != root || st.lastVisibleItems != visibleItems)) {
        ResetJumpListShrinkOnThread();
        Try([&] { root.InvalidateMeasure(); });
        return;  // next layout/timer pass measures cleanly from fresh bounds
    }
    if (st.applied && st.root.get() == root && st.lastVisibleItems == visibleItems) return;

    // Measure the true gap between the last Jump List item (e.g. "Search" / "New private window")
    // and the horizontal divider / SystemItemListView below it.
    float nextSectionTop = std::numeric_limits<float>::max();
    if (sysList) {
        Try([&] {
            float sy = sysList.TransformToVisual(root).TransformPoint({0, 0}).Y;
            if (sy > maxItemBottomInRoot - 2.0f) nextSectionTop = std::min(nextSectionTop, sy);
        });
    }
    ForEachDescendant(root, 16, [&](wux::FrameworkElement const& el) {
        if (el.Name() == kSwitcherSurfaceName) return false;
        if (el.Visibility() != Visibility::Visible) return false;
        float h = (float)el.ActualHeight();
        float w = (float)el.ActualWidth();
        if (h > 0.2f && h <= 4.0f && w >= 80.0f &&
            (el.try_as<wuxs::Rectangle>() || el.try_as<wuxc::Border>())) {
            Try([&] {
                float dy = el.TransformToVisual(root).TransformPoint({0, 0}).Y;
                if (dy >= maxItemBottomInRoot - 2.0f && dy < nextSectionTop) {
                    nextSectionTop = dy;
                }
            });
        }
        return true;
    });

    float gapDip = (nextSectionTop < std::numeric_limits<float>::max() * 0.5f)
                       ? (nextSectionTop - maxItemBottomInRoot)
                       : ((float)itemsList.ActualHeight() - maxItemBottomInList);
    constexpr float kDesiredGapDip = 6.0f;
    float slackDip = gapDip - kDesiredGapDip;
    if (slackDip < 6.0f) return;
    slackDip = std::min(slackDip, hiddenHeaders * 52.0f + 24.0f);

    auto& st2 = ShrinkStateForThread();
    st2.root = winrt::make_weak(root);
    st2.lastVisibleItems = visibleItems;
    st2.applied = true;

    // 1. Tighten itemsList so it stops right below its last visible item.
    float wantListH = std::max(28.0f, maxItemBottomInList + kDesiredGapDip);
    if ((float)itemsList.ActualHeight() > wantListH + 2.0f) {
        SaveShrinkProp(st2, itemsList);
        itemsList.MinHeight(0);
        itemsList.Height(wantListH);
        itemsList.MaxHeight(wantListH);
    }

    // 2. Convert Star RowDefinitions hosting itemsList to Auto so the divider and
    //    SystemItemListView pull directly up beneath the last item, and tighten any
    //    fixed ancestor Heights / MinHeights.
    wux::DependencyObject child = itemsList;
    wux::DependencyObject cur = wuxm::VisualTreeHelper::GetParent(itemsList);
    for (int up = 0; up < 10 && cur; up++) {
        if (auto grid = cur.try_as<wuxc::Grid>()) {
            if (auto cfe = child.try_as<wux::FrameworkElement>()) {
                int rIdx = wuxc::Grid::GetRow(cfe);
                auto rows = grid.RowDefinitions();
                if (rIdx >= 0 && rIdx < (int)rows.Size()) {
                    auto rd = rows.GetAt((uint32_t)rIdx);
                    if (rd.Height().GridUnitType == wux::GridUnitType::Star) {
                        SaveShrinkRow(st2, rd);
                        rd.Height({0, wux::GridUnitType::Auto});
                    }
                }
            }
        }
        if (auto fe = cur.try_as<wux::FrameworkElement>()) {
            double h = fe.Height();
            double minH = fe.MinHeight();
            float actH = (float)fe.ActualHeight();
            if (!std::isnan(h) && h > slackDip + 80.0) {
                SaveShrinkProp(st2, fe);
                fe.Height(std::max(80.0, h - slackDip));
            } else if (minH > 0.0 && actH > slackDip + 80.0f && minH > actH - slackDip) {
                SaveShrinkProp(st2, fe);
                fe.MinHeight(std::max(0.0, minH - slackDip));
            }
            if (fe == root) break;
        }
        child = cur;
        cur = wuxm::VisualTreeHelper::GetParent(cur);
    }

    // 3. Locate the active Jump List backdrop card (checking our tracked SwitcherSurface
    //    first because AttachSwitcherSurface clears its original background brush!).
    wux::FrameworkElement card{nullptr};
    {
        DWORD tid = GetCurrentThreadId();
        std::lock_guard lock(g_taskViewMutex);
        for (auto& s : g_switcherSurfaces) {
            if (s.thread == tid && s.kind == SwitcherKind::Menu) {
                if (auto t = s.target.get()) {
                    card = t;
                    break;
                }
            }
        }
    }
    if (!card) card = FindBackdropElement(root, false);
    if (!card) card = root;
    float cardH = (float)card.ActualHeight();
    if (card && cardH > slackDip + 80.0f) {
        double wantCardH = std::max(80.0, (double)cardH - slackDip);
        bool topAligned = card.VerticalAlignment() != wux::VerticalAlignment::Bottom;
        SaveShrinkProp(st2, card, topAligned);
        card.Height(wantCardH);
        card.MaxHeight(wantCardH);
        if (topAligned) SetTranslation(card, 0, slackDip);
    }
    Try([&] {
        root.InvalidateMeasure();
        root.UpdateLayout();
    });
    // Reshape and update any attached Menu glass surface right away.
    DWORD tid = GetCurrentThreadId();
    std::vector<SwitcherSurface*> toUpdate;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& s : g_switcherSurfaces) {
            if (s.thread == tid && s.kind == SwitcherKind::Menu && s.target.get()) {
                toUpdate.push_back(&s);
            }
        }
    }
    for (auto* s : toUpdate) {
        Try([&] { ShapeSwitcherSurface(*s); });
    }
}

bool PolishJumpViewRoot(wux::FrameworkElement const& root) {
    if (!root || g_unloading) return false;
    bool hide = g_isShellHost ? (Wh_GetIntValue(L"hideJumpListHeaders", 1) != 0)
                              : g_settings.hideJumpListHeaders;
    bool changed = false;
    int hiddenHeaders = 0;
    std::vector<wux::FrameworkElement> countedHeaders;
    auto noteHeader = [&](wux::FrameworkElement const& row) {
        for (auto const& prev : countedHeaders) {
            if (prev == row) return;
        }
        countedHeaders.push_back(row);
        hiddenHeaders++;
    };

    auto collapseSingleWrapper = [&](wux::FrameworkElement const& row) {
        wux::Thickness zero{0, 0, 0, 0};
        wux::DependencyObject p = wuxm::VisualTreeHelper::GetParent(row);
        for (int up = 0; up < 3 && p && p != root; up++) {
            auto pfe = p.try_as<wux::FrameworkElement>();
            if (!pfe) break;
            if (wuxm::VisualTreeHelper::GetChildrenCount(p) != 1) break;
            auto cls = winrt::get_class_name(pfe);
            std::wstring_view v(cls);
            if (v.find(L"Panel") != std::wstring_view::npos ||
                v.find(L"ListView") != std::wstring_view::npos ||
                v.find(L"Scroll") != std::wstring_view::npos) {
                break;
            }
            if (pfe.Visibility() != Visibility::Collapsed) {
                pfe.Visibility(Visibility::Collapsed);
                changed = true;
            }
            if (pfe.MinHeight() != 0) pfe.MinHeight(0);
            if (pfe.Height() != 0) pfe.Height(0);
            if (pfe.MaxHeight() != 0) pfe.MaxHeight(0);
            if (pfe.Margin() != zero) pfe.Margin(zero);
            p = wuxm::VisualTreeHelper::GetParent(p);
        }
    };

    auto applyHeaderRow = [&](wux::FrameworkElement const& row, wuxc::TextBlock const& tb) {
        if (hide) {
            noteHeader(row);
            if (row.Visibility() != Visibility::Collapsed) {
                row.Visibility(Visibility::Collapsed);
                changed = true;
            }
            if (row.MinHeight() != 0) row.MinHeight(0);
            if (row.Height() != 0) row.Height(0);
            if (row.MaxHeight() != 0) row.MaxHeight(0);
            wux::Thickness zero{0, 0, 0, 0};
            if (row.Margin() != zero) row.Margin(zero);
            if (auto ctrl = row.try_as<wuxc::Control>()) {
                if (ctrl.Padding() != zero) ctrl.Padding(zero);
            }
            if (tb && tb.Visibility() != Visibility::Collapsed) {
                tb.Visibility(Visibility::Collapsed);
                changed = true;
            }
            collapseSingleWrapper(row);
        } else {
            if (row.Visibility() != Visibility::Visible) {
                row.Visibility(Visibility::Visible);
                changed = true;
            }
            row.MinHeight(0);
            row.Height(NAN);
            row.MaxHeight(std::numeric_limits<double>::infinity());
            row.Margin({0, 0, 0, 0});
            row.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
            if (auto ctrl = row.try_as<wuxc::Control>()) {
                ctrl.Padding({14, 6, 14, 2});
                ctrl.HorizontalContentAlignment(wux::HorizontalAlignment::Left);
            }
            ForEachDescendant(row, 4, [&](wux::FrameworkElement const& child) {
                if (auto grid = child.try_as<wuxc::Grid>();
                    grid && grid.ColumnDefinitions().Size() >= 2 && !RowHasVisibleIcon(grid)) {
                    grid.ColumnDefinitions().GetAt(0).Width({0, wux::GridUnitType::Pixel});
                }
                return true;
            });
            if (tb) {
                wux::DependencyObject walk = tb;
                for (int d = 0; walk && walk != row && d < 8; d++) {
                    if (auto fe = walk.try_as<wux::FrameworkElement>()) {
                        fe.Margin({0, 0, 0, 0});
                        fe.HorizontalAlignment(wux::HorizontalAlignment::Left);
                        fe.VerticalAlignment(wux::VerticalAlignment::Center);
                        if (auto b = fe.try_as<wuxc::Border>()) b.Padding({0, 0, 0, 0});
                        if (auto cp = fe.try_as<wuxc::ContentPresenter>()) cp.Padding({0, 0, 0, 0});
                    }
                    walk = wuxm::VisualTreeHelper::GetParent(walk);
                }
                tb.Padding({0, 0, 0, 0});
                tb.FontSize(12.0);
                tb.Opacity(0.72);
            }
            changed = true;
        }
    };

    // Pass 1: Explicit ListViewHeaderItem / JumpViewUI header containers.
    ForEachDescendant(root, 18, [&](wux::FrameworkElement const& el) {
        auto cls = winrt::get_class_name(el);
        std::wstring_view v(cls);
        if (v == L"Windows.UI.Xaml.Controls.ListViewHeaderItem" ||
            (v.find(L"JumpViewUI.") == 0 && v.find(L"Header") != std::wstring_view::npos)) {
            wuxc::TextBlock headerTb{nullptr};
            ForEachDescendant(el, 6, [&](wux::FrameworkElement const& c) {
                if (headerTb) return false;
                if (auto tb = c.try_as<wuxc::TextBlock>(); tb && !LowerTrim(tb.Text()).empty()) {
                    headerTb = tb;
                    return false;
                }
                return true;
            });
            applyHeaderRow(el, headerTb);
            return false;
        }
        return true;
    });

    // Pass 2: Any JumpViewUI group header TextBlock ("Tasks", "Recent", etc.)
    // hosted in a non-icon ListViewItem / ContentControl / Grid inside ItemsStackPanel.
    std::vector<std::pair<wuxc::TextBlock, std::wstring>> tbs;
    ForEachDescendant(root, 20, [&](wux::FrameworkElement const& el) {
        if (auto tb = el.try_as<wuxc::TextBlock>()) {
            std::wstring lower = LowerTrim(tb.Text());
            if (!lower.empty() && IsJumpListHeaderText(lower)) {
                tbs.emplace_back(tb, std::move(lower));
            }
            return false;
        }
        return true;
    });

    for (auto const& [tb, lower] : tbs) {
        wux::FrameworkElement row{nullptr};
        wux::DependencyObject cur = tb;
        for (int depth = 0; cur && cur != root && depth < 12; depth++) {
            auto parent = wuxm::VisualTreeHelper::GetParent(cur);
            if (auto fe = cur.try_as<wux::FrameworkElement>()) {
                auto cls = winrt::get_class_name(fe);
                std::wstring_view v(cls);
                if (v == L"Windows.UI.Xaml.Controls.ListViewHeaderItem" ||
                    v == L"Windows.UI.Xaml.Controls.ListViewItem" ||
                    v == L"JumpViewUI.JumpListListViewItem" ||
                    v == L"JumpViewUI.SystemItemListViewItem" ||
                    v.find(L"Header") != std::wstring_view::npos) {
                    row = fe;
                    break;
                }
                if (auto pPanel = parent ? parent.try_as<wuxc::Panel>() : nullptr) {
                    auto pCls = winrt::get_class_name(pPanel);
                    std::wstring_view pv(pCls);
                    if (pv.find(L"StackPanel") != std::wstring_view::npos) {
                        row = fe;
                        break;
                    }
                }
            }
            cur = parent;
        }
        if (!row || row == root) continue;
        if (RowHasVisibleIcon(row)) continue;
        bool hasOtherText = false;
        ForEachDescendant(row, 8, [&](wux::FrameworkElement const& el) {
            if (hasOtherText) return false;
            if (auto otherTb = el.try_as<wuxc::TextBlock>(); otherTb && otherTb != tb) {
                std::wstring t = LowerTrim(otherTb.Text());
                if (!t.empty() && t != lower) hasOtherText = true;
            }
            return !hasOtherText;
        });
        if (hasOtherText) continue;
        applyHeaderRow(row, tb);
    }
    if (changed) {
        Try([&] {
            root.InvalidateMeasure();
        });
    }
    if (g_isShellHost) {
        bool isJumpViewTree =
            std::wstring_view(winrt::get_class_name(root)).find(L"JumpViewUI.") == 0;
        if (!isJumpViewTree) {
            ForEachDescendant(root, 14, [&](wux::FrameworkElement const& c) {
                if (isJumpViewTree) return false;
                if (std::wstring_view(winrt::get_class_name(c)).find(L"JumpViewUI.") == 0) {
                    isJumpViewTree = true;
                    return false;
                }
                return true;
            });
        }
        if (isJumpViewTree) {
            if (hide && hiddenHeaders > 0) {
                Try([&] { ShrinkJumpListGap(root, hiddenHeaders); }, L"JumpList shrink");
            } else {
                ResetJumpListShrinkOnThread();
            }
            if (g_settings.menuStyleEnabled) {
                Try([&] { AttachSwitcherSurface(root, false, SwitcherKind::Menu); }, L"JumpList glass");
            } else {
                Try([] { RefreshSwitcherSurfacesOnThread(); });
            }
        }
    }
    return changed;
}

void HandleJumpViewElement(wux::FrameworkElement const& el) {
    if (!el || g_unloading) return;
    wux::FrameworkElement root = el;
    for (int i = 0; i < 32; i++) {
        auto parent = wuxm::VisualTreeHelper::GetParent(root).try_as<wux::FrameworkElement>();
        if (!parent) break;
        root = parent;
    }

    // Only touch trees that actually contain JumpViewUI controls.
    bool isJumpView = std::wstring_view(winrt::get_class_name(el)).find(L"JumpViewUI.") == 0 ||
                      std::wstring_view(winrt::get_class_name(root)).find(L"JumpViewUI.") == 0;
    if (!isJumpView) {
        ForEachDescendant(root, 18, [&](wux::FrameworkElement const& c) {
            if (isJumpView) return false;
            if (std::wstring_view(winrt::get_class_name(c)).find(L"JumpViewUI.") == 0) {
                isJumpView = true;
                return false;
            }
            return true;
        });
    }
    if (!isJumpView) return;

    DWORD thread = GetCurrentThreadId();
    bool newlyTracked = false;
    JumpViewHost* host = nullptr;
    {
        std::lock_guard lock(g_jumpViewMutex);
        g_jumpViewHosts.remove_if([](JumpViewHost const& h) { return !h.root.get(); });
        for (auto& h : g_jumpViewHosts) {
            if (h.thread == thread && h.root.get() == root) {
                host = &h;
                break;
            }
        }
        if (!host) {
            host = &g_jumpViewHosts.emplace_back();
            host->thread = thread;
            host->root = winrt::make_weak(root);
            newlyTracked = true;
        }
    }

    auto weakRoot = winrt::make_weak(root);
    auto runPolish = [weakRoot, thread]() {
        if (g_unloading) return;
        auto r = weakRoot.get();
        if (!r) return;
        {
            std::lock_guard lock(g_jumpViewMutex);
            for (auto& h : g_jumpViewHosts) {
                if (h.thread == thread && h.root.get() == r) {
                    if (h.polishing) return;
                    h.polishing = true;
                    break;
                }
            }
        }
        Try([&] { PolishJumpViewRoot(r); }, L"JumpView polish");
        {
            std::lock_guard lock(g_jumpViewMutex);
            for (auto& h : g_jumpViewHosts) {
                if (h.thread == thread && h.root.get() == r) {
                    h.polishing = false;
                    break;
                }
            }
        }
    };

    if (newlyTracked && host) {
        host->sizeChanged = root.SizeChanged(
            winrt::auto_revoke,
            [runPolish](wf::IInspectable const&, wux::SizeChangedEventArgs const&) {
                runPolish();
            });
    }

    runPolish();
    if (auto dq = winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
        for (int delayMs : {35, 130}) {
            auto timer = dq.CreateTimer();
            timer.Interval(std::chrono::milliseconds(delayMs));
            timer.IsRepeating(false);
            timer.Tick([runPolish](auto const&, auto const&) { runPolish(); });
            timer.Start();
        }
    }
}

void RefreshJumpViews() {
    std::vector<DWORD> threads;
    {
        std::lock_guard lock(g_jumpViewMutex);
        for (auto& h : g_jumpViewHosts) {
            if (std::find(threads.begin(), threads.end(), h.thread) == threads.end()) {
                threads.push_back(h.thread);
            }
        }
    }
    for (DWORD thread : threads) {
        HWND w = nullptr;
        EnumThreadWindows(
            thread,
            [](HWND h, LPARAM l) -> BOOL {
                *(HWND*)l = h;
                return FALSE;
            },
            (LPARAM)&w);
        if (w) {
            RunFromWindowThread(w, [](void*) {
                DWORD tid = GetCurrentThreadId();
                std::vector<wux::FrameworkElement> roots;
                {
                    std::lock_guard lock(g_jumpViewMutex);
                    for (auto& h : g_jumpViewHosts) {
                        if (h.thread == tid) {
                            if (auto r = h.root.get()) roots.push_back(r);
                        }
                    }
                }
                for (auto& r : roots) Try([&] { PolishJumpViewRoot(r); });
            }, nullptr);
        }
    }
}

struct ShellHostTimer {
    DWORD thread = 0;
    winrt::Windows::System::DispatcherQueueTimer timer{nullptr};
};

[[clang::no_destroy]] std::list<ShellHostTimer> g_shellHostTimers;

void StopShellHostTimersOnThread() {
    DWORD tid = GetCurrentThreadId();
    std::list<ShellHostTimer> mine;
    {
        std::lock_guard lock(g_jumpViewMutex);
        for (auto it = g_shellHostTimers.begin(); it != g_shellHostTimers.end();) {
            auto next = std::next(it);
            if (it->thread == tid) mine.splice(mine.end(), g_shellHostTimers, it);
            it = next;
        }
    }
    for (auto& t : mine) {
        if (t.timer) Try([&] { t.timer.Stop(); });
    }
}

void ReleaseJumpViewsOnThread() {
    StopShellHostTimersOnThread();
    ResetJumpListShrinkOnThread();
    DWORD tid = GetCurrentThreadId();
    std::list<JumpViewHost> mine;
    {
        std::lock_guard lock(g_jumpViewMutex);
        for (auto it = g_jumpViewHosts.begin(); it != g_jumpViewHosts.end();) {
            auto next = std::next(it);
            if (it->thread == tid) mine.splice(mine.end(), g_jumpViewHosts, it);
            it = next;
        }
    }
    for (auto& h : mine) {
        h.sizeChanged.revoke();
        h.layoutUpdated.revoke();
    }
}

bool IsJumpViewCode(void* address) {
    HMODULE module = nullptr;
    if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                        (LPCWSTR)address, &module)) {
        return false;
    }
    return module == GetModuleHandleW(L"JumpViewUI.dll");
}

bool IsSystemTrayCode(void* address) {
    HMODULE module = nullptr;
    if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                        (LPCWSTR)address, &module)) {
        return false;
    }
    return module == GetModuleHandleW(L"SystemTray.dll") ||
           module == GetModuleHandleW(L"Taskbar.View.dll") ||
           module == GetModuleHandleW(L"taskbar.dll");
}

bool IsTaskViewCode(void* address) {
    HMODULE module = nullptr;
    if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                        (LPCWSTR)address, &module)) {
        return false;
    }
    return module == GetModuleHandle(L"WindowsInternal.ComposableShell.Experiences.Switcher.dll") ||
           module == GetModuleHandle(L"twinui.pcshell.dll") ||
           module == GetModuleHandleW(L"JumpViewUI.dll") ||
           module == GetModuleHandleW(L"SystemTray.dll") ||
           module == GetModuleHandleW(L"Taskbar.View.dll") ||
           module == GetModuleHandleW(L"taskbar.dll");
}

HRESULT WINAPI HandlerInvoke_Hook(void* pThis, void* sender, void* args) {
    void* target = (*(void***)pThis)[3];
    HandlerInvoke_t original = nullptr;
    bool isJump = false, isTray = false;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& h : g_handlerHooks) {
            if (h.target == target) {
                original = h.original;
                isJump = h.isJumpView;
                isTray = h.isSystemTray;
                break;
            }
        }
    }
    if (!original) return E_UNEXPECTED;
    HRESULT hr = original(pThis, sender, args);
    if (!g_unloading && sender) {
        Try([&] {
            wf::IInspectable source;
            winrt::copy_from_abi(source, sender);
            if (auto el = source.try_as<wux::FrameworkElement>()) {
                auto cls = winrt::get_class_name(el);
                std::wstring_view cv(cls);
                if (isJump || IsJumpViewCode(target) || cv.find(L"JumpViewUI.") == 0) {
                    HandleJumpViewElement(el);
                } else if (cv == L"Taskbar.FlyoutFrame" || IsPreviewFrame(el)) {
                    if (g_settings.previewStyleEnabled) StylePreviewFlyout(el);
                } else if (isTray || IsSystemTrayCode(target) || cv.find(L"SystemTray.") == 0 ||
                           cv.find(L"Overflow") != std::wstring_view::npos) {
                    if (auto xr = el.XamlRoot()) {
                        if (auto rc = xr.Content().try_as<wux::FrameworkElement>()) {
                            if (winrt::get_class_name(rc) == L"Taskbar.FlyoutFrame" && IsPreviewFrame(rc)) {
                                if (g_settings.previewStyleEnabled) StylePreviewFlyout(rc);
                                return;
                            }
                        }
                    }
                    StyleTrayOverflow(el);
                } else {
                    LayOutTaskView(el);
                    StyleSwitcher(el);
                }
            }
        });
    }
    return hr;
}

// A Loaded handler Task View adds: its Invoke is hooked, once per kind.
HRESULT WINAPI LoadedAdd_Hook(void* pThis, void* handler, winrt::event_token* token) {
    void* caller = __builtin_return_address(0);
    HRESULT hr = LoadedAdd_Original(pThis, handler, token);
    void* target = handler ? (*(void***)handler)[3] : nullptr;
    if (FAILED(hr) || g_unloading || !target ||
        (!IsTaskViewCode(caller) && !IsTaskViewCode(target))) {
        return hr;
    }
    bool isJump = IsJumpViewCode(caller) || IsJumpViewCode(target);
    bool isTray = IsSystemTrayCode(caller) || IsSystemTrayCode(target);
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& h : g_handlerHooks) {
            if (h.target == target) {
                h.isJumpView |= isJump;
                h.isSystemTray |= isTray;
                return hr;
            }
        }
        auto& h = g_handlerHooks.emplace_back(HandlerHook{target, nullptr, isJump, isTray});
        if (!WindhawkUtils::SetFunctionHook((HandlerInvoke_t)target, HandlerInvoke_Hook,
                                            &h.original)) {
            g_handlerHooks.pop_back();
            return hr;
        }
    }
    Wh_ApplyHookOperations();
    return hr;
}

using XamlSourceGetContent_t = HRESULT(WINAPI*)(void* pThis, void** value);
using XamlSourcePutContent_t = HRESULT(WINAPI*)(void* pThis, void* value);
XamlSourceGetContent_t XamlSourceGetContent_Original = nullptr;
XamlSourcePutContent_t XamlSourcePutContent_Original = nullptr;

bool IsTrayOverflowContent(wux::FrameworkElement const& el) {
    if (!el) return false;
    if (auto xr = el.XamlRoot()) {
        for (auto const& f : g_frames) {
            if (auto fr = f.get(); fr && fr.XamlRoot() == xr) return false;
        }
    }
    auto cls = winrt::get_class_name(el);
    std::wstring_view cv(cls);
    if (cls == L"Taskbar.TaskbarFrame" || cls == L"SystemTray.SystemTrayFrame") return false;
    if (cls == L"SystemTray.NotificationAreaOverflow" ||
        cv.find(L"Overflow") != std::wstring_view::npos) {
        return true;
    }
    if (cv.find(L"Taskbar.") == 0 || cv.find(L"Switcher") != std::wstring_view::npos ||
        cv.find(L"Flyout") != std::wstring_view::npos) {
        return false;
    }
    bool found = false;
    ForEachDescendant(el, 8, [&](wux::FrameworkElement const& ch) {
        if (found) return false;
        auto nm = ch.Name();
        if (nm == L"OverflowRootGrid" || nm == L"OverflowFlyoutBackgroundBorder") {
            found = true;
            return false;
        }
        auto cCls = winrt::get_class_name(ch);
        if (std::wstring_view(cCls).find(L"NotificationAreaOverflow") != std::wstring_view::npos) {
            found = true;
            return false;
        }
        return true;
    });
    return found;
}

HRESULT WINAPI XamlSourceGetContent_Hook(void* pThis, void** value) {
    HRESULT hr = XamlSourceGetContent_Original(pThis, value);
    if (FAILED(hr) || g_unloading || g_isShellHost || !value || !*value ||
        !g_settings.dockEnabled || !g_settings.trayStyleOverflow) {
        return hr;
    }
    thread_local bool inHook = false;
    if (inHook) return hr;
    inHook = true;
    Try([&] {
        wf::IInspectable source;
        winrt::copy_from_abi(source, *value);
        if (auto el = source.try_as<wux::FrameworkElement>(); el && IsTrayOverflowContent(el)) {
            if (g_trayOverflowRoot.get() != el) g_trayOverflowRoot = winrt::make_weak(el);
            StyleTrayOverflow(el);
        }
    });
    inHook = false;
    return hr;
}

HRESULT WINAPI XamlSourcePutContent_Hook(void* pThis, void* value) {
    HRESULT hr = XamlSourcePutContent_Original(pThis, value);
    if (FAILED(hr) || g_unloading || g_isShellHost || !value ||
        !g_settings.dockEnabled || !g_settings.trayStyleOverflow) {
        return hr;
    }
    thread_local bool inHook = false;
    if (inHook) return hr;
    inHook = true;
    Try([&] {
        wf::IInspectable source;
        winrt::copy_from_abi(source, value);
        if (auto el = source.try_as<wux::FrameworkElement>(); el && IsTrayOverflowContent(el)) {
            g_trayOverflowRoot = winrt::make_weak(el);
            StyleTrayOverflow(el);
        }
    });
    inHook = false;
    return hr;
}

struct FakeComSlotProbe {
    void** vtable;
    int hitSlot;
};

template <size_t N>
int32_t WINAPI FakeComSlotProbeFn(void* pThis, void*, void*, void*, void*) {
    ((FakeComSlotProbe*)pThis)->hitSlot = (int)N;
    return 0;  // S_OK
}

template <size_t... Is>
void** FakeComProbeVtableImpl(std::index_sequence<Is...>) {
    static void* table[] = { (void*)&FakeComSlotProbeFn<Is>... };
    return table;
}

template <typename Interface, typename CallFn>
int ProbeComVtableSlot(CallFn&& call) {
    FakeComSlotProbe fake{FakeComProbeVtableImpl(std::make_index_sequence<64>{}), -1};
    Interface proxy{nullptr};
    winrt::attach_abi(proxy, &fake);
    call(proxy);
    winrt::detach_abi(proxy);
    return fake.hitSlot;
}

using ToolTipPutIsOpen_t = HRESULT(WINAPI*)(void* pThis, uint8_t value);
ToolTipPutIsOpen_t ToolTipPutIsOpen_Original = nullptr;

using VsmGoToState_t = HRESULT(WINAPI*)(void* pThis, void* control, void* stateName,
                                        uint8_t useTransitions, uint8_t* result);
VsmGoToState_t VsmGoToState_Original = nullptr;

bool IsElementInsideSystemTrayOrOverflow(wux::DependencyObject const& obj) {
    if (!obj) return false;
    wux::DependencyObject cur = obj;
    for (int d = 0; cur && d < 36; d++) {
        auto cls = winrt::get_class_name(cur);
        std::wstring_view cv(cls);
        if (cls == L"SystemTray.SystemTrayFrame" ||
            cls == L"SystemTray.NotificationAreaOverflow" ||
            cv.find(L"SystemTray.") == 0 ||
            cv.find(L"NotificationAreaOverflow") != std::wstring_view::npos) {
            return true;
        }
        if (cls == L"Taskbar.TaskbarFrame") return false;
        cur = wuxm::VisualTreeHelper::GetParent(cur);
    }
    return false;
}

HRESULT WINAPI ToolTipPutIsOpen_Hook(void* pThis, uint8_t value) {
    if (value && !g_unloading && !g_isShellHost &&
        g_settings.dockEnabled && g_settings.trayHideTooltips) {
        thread_local bool inTipHook = false;
        if (!inTipHook) {
            inTipHook = true;
            bool suppress = false;
            Try([&] {
                wf::IInspectable src;
                winrt::copy_from_abi(src, pThis);
                if (auto tip = src.try_as<wuxc::ToolTip>()) {
                    if (auto ptgt = tip.PlacementTarget();
                        ptgt && IsElementInsideSystemTrayOrOverflow(ptgt)) {
                        suppress = true;
                    }
                    if (!suppress) {
                        if (auto xr = tip.XamlRoot()) {
                            if (auto content = xr.Content().try_as<wux::FrameworkElement>();
                                content && IsTrayOverflowContent(content)) {
                                suppress = true;
                            }
                        }
                    }
                }
                if (!suppress) {
                    POINT pt{};
                    if (GetCursorPos(&pt) && PointInSystemTrayOrOverflow(pt)) {
                        suppress = true;
                    }
                }
            });
            inTipHook = false;
            if (suppress) return ToolTipPutIsOpen_Original(pThis, 0);
        }
    }
    return ToolTipPutIsOpen_Original(pThis, value);
}

bool HasFreshTrayOverflowSurface(wux::FrameworkElement const& root) {
    DWORD curGen = g_switcherStyleGen.load();
    std::lock_guard lock(g_taskViewMutex);
    for (auto const& s : g_switcherSurfaces) {
        if (s.kind == SwitcherKind::TrayOverflow && s.container.get() == root &&
            s.target.get() && s.styleGen == curGen) {
            return true;
        }
    }
    return false;
}

HRESULT WINAPI VsmGoToState_Hook(void* pThis, void* control, void* stateName,
                                 uint8_t useTransitions, uint8_t* result) {
    HRESULT hr = VsmGoToState_Original(pThis, control, stateName, useTransitions, result);
    if (FAILED(hr) || g_unloading || g_isShellHost || !control || !g_settings.dockEnabled ||
        (!g_settings.trayStyleOverflow && !g_settings.trayHideTooltips && !g_settings.previewStyleEnabled)) {
        return hr;
    }
    thread_local bool inVsmHook = false;
    if (inVsmHook) return hr;
    inVsmHook = true;
    Try([&] {
        wf::IInspectable src;
        winrt::copy_from_abi(src, control);
        auto el = src.try_as<wux::FrameworkElement>();
        if (!el) return;
        auto xr = el.XamlRoot();
        if (!xr) return;
        for (auto const& f : g_frames) {
            if (auto fr = f.get(); fr && fr.XamlRoot() == xr) return;
        }
        auto root = xr.Content().try_as<wux::FrameworkElement>();
        if (!root) root = el;
        if (winrt::get_class_name(root) == L"Taskbar.FlyoutFrame") {
            if (g_settings.previewStyleEnabled && IsPreviewFrame(root)) {
                StylePreviewFlyout(root);
            }
            return;
        }
        bool alreadyKnown = (g_trayOverflowRoot.get() == root);
        bool match = alreadyKnown || IsTrayOverflowContent(root);
        if (!match) return;
        if (!alreadyKnown) g_trayOverflowRoot = winrt::make_weak(root);
        if (g_settings.trayStyleOverflow && !HasFreshTrayOverflowSurface(root)) {
            StyleTrayOverflow(root);
        } else if (g_settings.trayHideTooltips && !alreadyKnown) {
            ApplyTrayTooltipsOnRoot(root, true);
        }
    });
    inVsmHook = false;
    return hr;
}

// On a XAML thread, for the slot shared by every element's add_Loaded,
// IDesktopWindowXamlSource::get_Content/put_Content, IToolTip::put_IsOpen,
// and IVisualStateManagerStatics::GoToState (to capture ^ overflow even after live reload).
void HookTaskView() {
    static bool hooked = false;
    if (std::exchange(hooked, true)) return;
    Try([] {
        bool anyHook = false;
        wuxc::Grid probe;
        auto vtable = *(void***)winrt::get_abi(probe.as<wux::IFrameworkElement>());
        if (WindhawkUtils::SetFunctionHook((LoadedAdd_t)vtable[43], LoadedAdd_Hook,
                                           &LoadedAdd_Original)) {
            anyHook = true;
        }
        if (!g_isShellHost) {
            Try([&] {
                wuxh::DesktopWindowXamlSource srcProbe;
                auto srcVtable =
                    *(void***)winrt::get_abi(srcProbe.as<wuxh::IDesktopWindowXamlSource>());
                if (WindhawkUtils::SetFunctionHook((XamlSourceGetContent_t)srcVtable[6],
                                                   XamlSourceGetContent_Hook,
                                                   &XamlSourceGetContent_Original)) {
                    anyHook = true;
                }
                if (WindhawkUtils::SetFunctionHook((XamlSourcePutContent_t)srcVtable[7],
                                                   XamlSourcePutContent_Hook,
                                                   &XamlSourcePutContent_Original)) {
                    anyHook = true;
                }
                srcProbe.Close();
            }, L"DesktopWindowXamlSource hook");
            Try([&] {
                int tipSlot = ProbeComVtableSlot<wuxc::IToolTip>(
                    [](wuxc::IToolTip const& tip) { tip.IsOpen(false); });
                if (tipSlot >= 6 && tipSlot < 64) {
                    wuxc::ToolTip tipProbe;
                    auto tipVtable = *(void***)winrt::get_abi(tipProbe.as<wuxc::IToolTip>());
                    if (WindhawkUtils::SetFunctionHook((ToolTipPutIsOpen_t)tipVtable[tipSlot],
                                                       ToolTipPutIsOpen_Hook,
                                                       &ToolTipPutIsOpen_Original)) {
                        anyHook = true;
                    }
                }
            }, L"ToolTip put_IsOpen hook");
            Try([&] {
                int vsmSlot = ProbeComVtableSlot<wux::IVisualStateManagerStatics>(
                    [](wux::IVisualStateManagerStatics const& vsm) {
                        vsm.GoToState(nullptr, L"", false);
                    });
                if (vsmSlot >= 6 && vsmSlot < 64) {
                    auto vsmFactory = winrt::get_activation_factory<
                        wux::VisualStateManager, wux::IVisualStateManagerStatics>();
                    auto vsmVtable = *(void***)winrt::get_abi(vsmFactory);
                    if (WindhawkUtils::SetFunctionHook((VsmGoToState_t)vsmVtable[vsmSlot],
                                                       VsmGoToState_Hook,
                                                       &VsmGoToState_Original)) {
                        anyHook = true;
                    }
                }
            }, L"VisualStateManager GoToState hook");
        }
        if (anyHook) {
            Wh_ApplyHookOperations();
        }
    });
}

