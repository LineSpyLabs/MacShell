// =============================================================================
// RUNNING INDICATORS
// =============================================================================
// A round dot in place of Windows' pill. It lives beside the dock, not in the
// button, so it follows its icon sideways without growing. With "App Activity
// Indicators" set to Windows 11 Style, Windows' own pill shows instead, or with
// Hybrid Dots, that pill made round; with None, neither. Its progress bar
// always shows. Windows' own are moved up under the icon.

enum class ProgState { Normal, Paused, Error };

struct Indicator {
    winrt::weak_ref<wux::FrameworkElement> button;
    winrt::weak_ref<wux::FrameworkElement> element;  // Windows' indicator
    winrt::weak_ref<wux::VisualStateGroup> states;
    wux::VisualStateGroup::CurrentStateChanged_revoker stateChanged;
    wux::FrameworkElement::SizeChanged_revoker sizeChanged;

    // Windows' native progress bar + read-only visual-tree handles
    winrt::weak_ref<wux::FrameworkElement> progress;
    winrt::weak_ref<wux::FrameworkElement> progressTrack;
    winrt::weak_ref<wux::FrameworkElement> progressFill;
    winrt::weak_ref<wux::FrameworkElement> progressIndet;
    std::vector<wux::VisualStateGroup::CurrentStateChanged_revoker> progressStateRevokers;
    wux::FrameworkElement::SizeChanged_revoker progressSizeChanged;
    wux::FrameworkElement::SizeChanged_revoker progressFillSizeChanged;
    int64_t progressVisibilityToken = 0;
    int64_t progressOpacityToken = 0;
    int64_t progressValueToken = 0;
    int64_t progressMaxToken = 0;
    int64_t progressIndetVisToken = 0;

    // Windows' native UWP BadgeControl & Win32 OverlayIcon
    winrt::weak_ref<wux::FrameworkElement> badgeCtrl;
    winrt::weak_ref<wux::FrameworkElement> overlayIcon;
    bool overlayStreamSeen = false;
    bool hasOverlayStream = false;
    std::vector<wux::VisualStateGroup::CurrentStateChanged_revoker> badgeStateRevokers;
    wux::FrameworkElement::SizeChanged_revoker badgeSizeChanged;
    wux::FrameworkElement::SizeChanged_revoker overlaySizeChanged;
    int64_t badgeVisToken = 0;
    int64_t badgeOpToken = 0;
    int64_t overlayVisToken = 0;
    int64_t overlaySrcToken = 0;

    // Custom macOS dot (in p.panel beneath row)
    wuxc::Border dot{nullptr};
    winrt::weak_ref<wuxc::Panel> dotPanel;
    float dotLeft = NAN, dotTop = NAN, dotShift = NAN, dotOpacity = NAN;

    // Custom progress bar (macOS overlay above row or Hybrid pill beneath row)
    wuxc::Grid progHost{nullptr};
    wuxc::Border progTrack{nullptr};
    wuxc::Border progFill{nullptr};
    winrt::weak_ref<wuxc::Panel> progPanel;
    float progLeft = NAN, progTop = NAN, progShift = NAN, progShiftY = NAN;
    float progWidth = NAN, progHeight = NAN, progScale = NAN;
    float progFullWidth = NAN, progHostOpacity = NAN, progFillOpacity = NAN;
    float progBorderThick = -1.0f;
    uint32_t progTrackArgb = 0, progFillArgb = 0, progBorderArgb = 0;
    bool progAboveRow = false;
    bool progIndetAnim = false;

    // Smooth morph state between resting running indicator and progress bar
    float progMorph = 0.0f;         // 0 = resting dot/bar, 1 = full progress bar
    bool progTarget = false;
    float lastProgFrac = 0.0f;
    float smoothProgFrac = 0.0f;
    bool lastProgIndet = false;
    ProgState lastProgState = ProgState::Normal;
    float restW = 0.0f, restH = 0.0f;
    Color restColor{};
    bool hasRestColor = false;

    // Custom macOS notification badge (in p.panel above row)
    wuxc::Border macBadge{nullptr};
    wuxc::TextBlock macBadgeText{nullptr};
    winrt::weak_ref<wuxc::Panel> badgePanel;
    std::wstring lastBadgeText;
    int lastBadgeMode = -1;
    float badgeLeft = NAN, badgeTop = NAN, badgeShiftX = NAN, badgeShiftY = NAN, badgeScale = NAN;
};

[[clang::no_destroy]] std::optional<std::list<Indicator>> g_indicators{std::in_place};

// Set while the plates are measured. Dots are only added then, as the taskbar
// doesn't like its tree changing while it updates a button.
bool g_measuringPlates = false;

// While an app's dragged (the taskbar's own drag), nothing's magnified and the
// dots are hidden.
bool g_dragging = false;
bool g_dragStarting = false;

void ReapplyButton(wux::FrameworkElement const& button);

Indicator* FindIndicator(wux::FrameworkElement const& button) {
    if (!g_indicators) return nullptr;
    for (auto& i : *g_indicators) {
        if (i.button.get() == button) return &i;
    }
    return nullptr;
}

Indicator& IndicatorFor(wux::FrameworkElement const& button) {
    if (Indicator* i = FindIndicator(button)) return *i;
    auto& i = g_indicators->emplace_back();
    i.button = winrt::make_weak(button);
    return i;
}

void RefreshButton(winrt::weak_ref<wux::FrameworkElement> const& weak) {
    Try([&] {
        if (auto button = weak.get()) ReapplyButton(button);
    });
}

bool ProgressShown(Indicator const& i) {
    auto el = i.progress.get();
    if (!el || el.Visibility() != Visibility::Visible || el.Opacity() <= 0.05 ||
        el.ActualWidth() <= 0 || el.ActualHeight() <= 0) {
        return false;
    }
    bool explicitlyHidden = false;
    bool explicitlyActive = false;
    auto checkStates = [&](wux::FrameworkElement const& fe) {
        for (auto group : wux::VisualStateManager::GetVisualStateGroups(fe)) {
            auto st = group.CurrentState();
            if (!st) continue;
            std::wstring_view sn(st.Name());
            if (sn.find(L"NoProgress") != std::wstring_view::npos ||
                sn.find(L"Hidden") != std::wstring_view::npos ||
                sn.find(L"Collapsed") != std::wstring_view::npos) {
                explicitlyHidden = true;
            } else if (sn.find(L"Determinate") != std::wstring_view::npos ||
                       sn.find(L"Indeterminate") != std::wstring_view::npos ||
                       sn.find(L"Updating") != std::wstring_view::npos ||
                       sn.find(L"Paused") != std::wstring_view::npos ||
                       sn.find(L"Error") != std::wstring_view::npos) {
                explicitlyActive = true;
            }
        }
    };
    checkStates(el);
    ForEachDescendant(el, 2, [&](wux::FrameworkElement const& child) {
        checkStates(child);
        return true;
    });
    if (explicitlyHidden && !explicitlyActive) return false;
    return true;
}

constexpr float kDotSize = 4;     // the same at every Size, as on a Mac
constexpr float kDotRise = 0.4f;  // its center, up from the dock's bottom, of the padding

wux::VisualStateGroup FindRunningStates(wux::FrameworkElement const& indicator,
                                        wux::FrameworkElement const& button) {
    for (auto current = wuxm::VisualTreeHelper::GetParent(indicator); current;
         current = wuxm::VisualTreeHelper::GetParent(current)) {
        if (auto fe = current.try_as<wux::FrameworkElement>()) {
            for (auto group : wux::VisualStateManager::GetVisualStateGroups(fe)) {
                if (group.Name() == L"RunningIndicatorStates") return group;
            }
        }
        if (current == button) break;
    }
    return nullptr;
}

bool IsRunning(Indicator const& i) {
    auto group = i.states.get();
    if (auto state = group ? group.CurrentState() : nullptr) {
        winrt::hstring name = state.Name();
        if (name == L"ActiveRunningIndicator" || name == L"InactiveRunningIndicator" ||
            name == L"RequestingAttentionRunningIndicator") {
            return true;
        }
        if (std::wstring_view(name).find(L"RunningIndicator") != std::wstring_view::npos) {
            return false;  // another of its states
        }
    }
    // No states to go by: whether Windows shows its indicator.
    auto el = i.element.get();
    return el && el.Visibility() == Visibility::Visible && el.Opacity() > 0.01 &&
           el.ActualWidth() > 0 && el.ActualHeight() > 0;
}

void HideDot(Indicator& i) {
    if (i.dot && i.dot.Visibility() != Visibility::Collapsed) {
        i.dot.Visibility(Visibility::Collapsed);
    }
}

void StopProgIndetAnim(Indicator& i) {
    if (!i.progIndetAnim || !i.progFill) return;
    Try([&] {
        auto vis = wuxh::ElementCompositionPreview::GetElementVisual(i.progFill);
        vis.StopAnimation(L"Translation.X");
        SetTranslation(i.progFill, 0, 0);
    });
    i.progIndetAnim = false;
}

void HideProgressPill(Indicator& i) {
    StopProgIndetAnim(i);
    if (i.progHost && i.progHost.Visibility() != Visibility::Collapsed) {
        i.progHost.Visibility(Visibility::Collapsed);
    }
}

void HideMacBadge(Indicator& i) {
    if (i.macBadge && i.macBadge.Visibility() != Visibility::Collapsed) {
        i.macBadge.Visibility(Visibility::Collapsed);
    }
}

void RemoveProgressPill(Indicator& i) {
    StopProgIndetAnim(i);
    if (!i.progHost) return;
    Try([&] {
        uint32_t index;
        auto panel = i.progPanel.get();
        if (panel && panel.Children().IndexOf(i.progHost, index)) {
            panel.Children().RemoveAt(index);
        }
    });
    i.progHost = nullptr;
    i.progTrack = nullptr;
    i.progFill = nullptr;
    i.progPanel = nullptr;
    i.progLeft = i.progTop = i.progShift = i.progShiftY = NAN;
    i.progWidth = i.progHeight = i.progScale = NAN;
    i.progFullWidth = i.progHostOpacity = i.progFillOpacity = NAN;
    i.progBorderThick = -1.0f;
    i.progTrackArgb = i.progFillArgb = i.progBorderArgb = 0;
    i.progAboveRow = false;
}

void RemoveMacBadge(Indicator& i) {
    if (!i.macBadge) return;
    Try([&] {
        uint32_t index;
        auto panel = i.badgePanel.get();
        if (panel && panel.Children().IndexOf(i.macBadge, index)) {
            panel.Children().RemoveAt(index);
        }
    });
    i.macBadge = nullptr;
    i.macBadgeText = nullptr;
    i.badgePanel = nullptr;
    i.lastBadgeText.clear();
    i.lastBadgeMode = -1;
    i.badgeLeft = i.badgeTop = i.badgeShiftX = i.badgeShiftY = i.badgeScale = NAN;
}

void RemoveDot(Indicator& i) {
    RemoveProgressPill(i);
    RemoveMacBadge(i);
    if (!i.dot) return;
    Try([&] {
        uint32_t index;
        auto panel = i.dotPanel.get();
        if (panel && panel.Children().IndexOf(i.dot, index)) panel.Children().RemoveAt(index);
    });
    i.dot = nullptr;
    i.dotPanel = nullptr;
    i.dotOpacity = NAN;
}

// Where indicators are centered: under the icon, in the dock's bottom padding.
float IndicatorCenterY(Plate const& p) {
    return p.top + g_size.dockHeight - g_size.padY * kDotRise;
}

// Windows' pill or progress bar, in its button: moved to the dots' spot at its
// own size, undoing the button's magnification `s` (see SetScale).
void PlaceStockIndicator(wux::FrameworkElement const& el, wux::FrameworkElement const& button,
                         float s) {
    Plate* p = GetRowPlate(wuxm::VisualTreeHelper::GetParent(button));
    auto visual = wuxh::ElementCompositionPreview::GetElementVisual(el);
    float width = (float)el.ActualWidth(), height = (float)el.ActualHeight();
    float centerY = height / 2;  // in the button, as laid out
    wux::DependencyObject current = el;
    while (current && current != button) {
        if (auto ui = current.try_as<wux::UIElement>()) centerY += ui.ActualOffset().y;
        current = wuxm::VisualTreeHelper::GetParent(current);
    }
    if (!p || !current || s <= 0) {
        visual.Scale({1, 1, 1});
        return SetTranslation(el, 0, 0);
    }
    auto slot = wuxc::Primitives::LayoutInformation::GetLayoutSlot(button);
    float buttonTop = p->originY + slot.Y + (float)button.Margin().Top;
    float pivotY = (float)button.ActualHeight() / 2 + g_size.icon / 2;
    float y = pivotY + (IndicatorCenterY(*p) - p->offsetY - buttonTop - pivotY) / s;
    visual.CenterPoint({width / 2, height / 2, 0});
    visual.Scale({1 / s, 1 / s, 1});
    SetTranslation(el, 0, y - centerY);
}

// ---- Hybrid dots ----
// Windows' own pill made round (as in notdominicc's version), so its states
// still show: the active app in the accent color, an app asking for attention
// in orange. Those states only set its fill; otherwise it's the dots' color.

void ApplyHybridDotShape(wux::FrameworkElement const& el) {
    if (el.Width() != kDotSize) el.Width(kDotSize);
    if (el.Height() != kDotSize) el.Height(kDotSize);
    if (auto r = el.try_as<wuxs::Rectangle>()) {
        if (r.RadiusX() != kDotSize / 2) r.RadiusX(kDotSize / 2);
        if (r.RadiusY() != kDotSize / 2) r.RadiusY(kDotSize / 2);
    }
}

void ShapeHybridDot(wux::FrameworkElement const& el) {
    if (el.try_as<wuxs::Shape>()) Track(el, wuxs::Shape::FillProperty());  // see ColorHybridDot
    Track(el, wux::FrameworkElement::WidthProperty(), ApplyHybridDotShape);
    Track(el, wux::FrameworkElement::HeightProperty(), ApplyHybridDotShape);
    if (el.try_as<wuxs::Rectangle>()) {
        Track(el, wuxs::Rectangle::RadiusXProperty(), ApplyHybridDotShape);
        Track(el, wuxs::Rectangle::RadiusYProperty(), ApplyHybridDotShape);
    }
    ApplyHybridDotShape(el);
}

void UnshapeHybridDot(wux::FrameworkElement const& el) {
    if (!FindOverride(el, wux::FrameworkElement::WidthProperty())) return;
    for (auto& dp : {wux::FrameworkElement::WidthProperty(),
                     wux::FrameworkElement::HeightProperty(), wuxs::Rectangle::RadiusXProperty(),
                     wuxs::Rectangle::RadiusYProperty(), wuxs::Shape::FillProperty()}) {
        Release(el, dp);
    }
}

// Its own fill, under the states' colors. Tracked by ShapeHybridDot.
void ColorHybridDot(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    auto shape = el.try_as<wuxs::Shape>();
    Plate* p = GetRowPlate(wuxm::VisualTreeHelper::GetParent(button));
    if (!shape || !p) return;
    auto local = el.ReadLocalValue(wuxs::Shape::FillProperty()).try_as<wuxm::SolidColorBrush>();
    if (!local || local.Color() != p->dotColor) shape.Fill(wuxm::SolidColorBrush(p->dotColor));
}

void ReadProgressState(Indicator& i, float& outFrac, bool& outIndet, ProgState& outState);

constexpr float kProgMorphMs = 220.0f;

float SmoothStep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

Color LerpColor(Color a, Color b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto ch = [t](uint8_t x, uint8_t y) {
        return (uint8_t)std::clamp((int)std::lround(x + (y - x) * t), 0, 255);
    };
    return {ch(a.A, b.A), ch(a.R, b.R), ch(a.G, b.G), ch(a.B, b.B)};
}

bool ProgressActive(Indicator& i) {
    if (!ProgressShown(i)) return false;
    if (g_settings.progressStyle == ProgressStyle::Windows) return true;
    float frac = 0.0f;
    bool indet = false;
    ProgState st = ProgState::Normal;
    ReadProgressState(i, frac, indet, st);
    return indet || frac > 0.001f;
}

bool ProgressReplacesIndicatorSlot() {
    return g_settings.progressStyle == ProgressStyle::Hybrid ||
           g_settings.progressStyle == ProgressStyle::Windows;
}

void SyncProgressTarget(Indicator& i) {
    bool active = !g_dragging && g_settings.progressStyle != ProgressStyle::Off &&
                  ProgressActive(i);
    if (active) {
        float frac = 0.0f;
        bool indet = false;
        ProgState st = ProgState::Normal;
        ReadProgressState(i, frac, indet, st);
        i.lastProgFrac = frac;
        i.lastProgIndet = indet;
        i.lastProgState = st;
        if (!i.progTarget) {
            i.progTarget = true;
            i.smoothProgFrac = frac;
            if (g_settings.animationMs <= 0) i.progMorph = 1.0f;
            else StartFrames();
        } else if (i.progMorph < 1.0f ||
                   (!indet && std::fabs(i.smoothProgFrac - frac) > 0.002f)) {
            if (g_settings.animationMs <= 0) {
                i.progMorph = 1.0f;
                i.smoothProgFrac = frac;
            } else {
                StartFrames();
            }
        }
    } else if (i.progTarget) {
        i.progTarget = false;
        if (g_settings.animationMs <= 0) i.progMorph = 0.0f;
        else StartFrames();
    } else if (i.progMorph > 0.0f) {
        if (g_settings.animationMs <= 0) i.progMorph = 0.0f;
        else StartFrames();
    }
}

void CaptureRestIndicator(Indicator& i, Plate const& p) {
    auto shown = g_settings.indicators;
    if (shown == Indicators::Dots) {
        i.restW = kDotSize;
        i.restH = kDotSize;
        i.restColor = p.dotColor;
        i.hasRestColor = true;
        return;
    }
    if (shown == Indicators::None) {
        i.restW = kDotSize;
        i.restH = kDotSize;
        i.restColor = p.dotColor;
        i.hasRestColor = false;
        return;
    }
    auto el = i.element.get();
    bool isWinPill = (shown == Indicators::Windows);
    if (isWinPill) {
        if (el && el.ActualWidth() > 1.0 && el.ActualHeight() > 1.0) {
            i.restW = std::clamp((float)el.ActualWidth(), kDotSize, 24.0f);
            i.restH = std::clamp((float)el.ActualHeight(), 3.0f, 4.5f);
        } else if (i.restW <= 0.0f) {
            bool activeWin = false;
            if (auto group = i.states.get()) {
                if (auto st = group.CurrentState()) {
                    auto name = st.Name();
                    activeWin = (name == L"ActiveRunningIndicator" ||
                                 name == L"RequestingAttentionRunningIndicator");
                }
            }
            i.restW = activeWin ? 16.0f : 6.0f;
            i.restH = 3.0f;
        }
    } else {
        i.restW = kDotSize;
        i.restH = kDotSize;
    }
    bool gotColor = false;
    if (el) {
        Try([&] {
            if (auto sh = el.try_as<wuxs::Shape>()) {
                if (auto br = sh.Fill().try_as<wuxm::SolidColorBrush>(); br && br.Color().A > 10) {
                    i.restColor = br.Color();
                    gotColor = true;
                }
            }
        });
    }
    if (gotColor) {
        i.hasRestColor = true;
    } else if (!i.hasRestColor) {
        i.restColor = p.dotColor;
        i.hasRestColor = true;
    }
}

void PlaceStockIndicators(wux::FrameworkElement const& button, float s) {
    Indicator* i = FindIndicator(button);
    if (!i) return;
    float m = i->progMorph;
    float e = SmoothStep01(m);
    if (auto progress = i->progress.get()) {
        Try([&] {
            bool showStockProg = (g_settings.progressStyle == ProgressStyle::Windows) &&
                                 !g_dragging && m > 0.001f;
            wuxh::ElementCompositionPreview::GetElementVisual(progress).Opacity(
                showStockProg ? e : 0.0f);
            if (showStockProg) PlaceStockIndicator(progress, button, s);
        });
    }
    auto el = i->element.get();
    auto shown = g_settings.indicators;
    if (!el) return;
    bool wantsStockRunning =
        (shown == Indicators::HybridDots || shown == Indicators::Windows) && !g_dragging;
    float runOp = 0.0f;
    if (wantsStockRunning) {
        if (g_settings.progressStyle == ProgressStyle::Hybrid) {
            runOp = (i->progHost && m > 0.001f) ? 0.0f : 1.0f;
        } else if (g_settings.progressStyle == ProgressStyle::Windows) {
            runOp = 1.0f - e;
        } else {
            runOp = 1.0f;
        }
    }
    Try([&] {
        wuxh::ElementCompositionPreview::GetElementVisual(el).Opacity(runOp);
        if (runOp > 0.001f) {
            PlaceStockIndicator(el, button, s);
            if (shown == Indicators::HybridDots) ColorHybridDot(el, button);
        }
    });
}

// Centered under the icon. `tx` is how far magnification moves the icon
// sideways. Hands off cleanly to Hybrid/Windows progress during morph.
void PlaceDot(wux::FrameworkElement const& button, float tx) {
    Indicator* i = FindIndicator(button);
    if (!i) return;
    Plate* p = GetRowPlate(wuxm::VisualTreeHelper::GetParent(button));
    auto panel = p ? p->panel.get() : nullptr;
    auto row = p ? p->row.get() : nullptr;
    float m = i->progMorph;
    bool hybridOwnsSlot = (g_settings.progressStyle == ProgressStyle::Hybrid) &&
                          i->progHost && m > 0.001f;
    bool winProgFull = (g_settings.progressStyle == ProgressStyle::Windows) && m >= 0.999f;
    if (!panel || !row || p->baseWidth <= 0 || button.Visibility() != Visibility::Visible ||
        button.ActualWidth() <= 0 || !IsRunning(*i) || g_dragging ||
        g_settings.indicators != Indicators::Dots || hybridOwnsSlot || winProgFull) {
        return HideDot(*i);
    }
    auto slot = wuxc::Primitives::LayoutInformation::GetLayoutSlot(button);
    auto margin = button.Margin();
    float y = slot.Y + (float)margin.Top;
    if (y < -button.ActualHeight() || y > button.ActualHeight()) return HideDot(*i);

    if (i->dot && i->dotPanel.get() != panel) RemoveDot(*i);
    if (!i->dot) {
        if (!g_measuringPlates) return MarkPlatesDirty();
        wuxc::Border dot;
        PlaceInPanel(panel, dot);
        dot.IsHitTestVisible(false);
        dot.UseLayoutRounding(false);
        dot.Background(wuxm::SolidColorBrush(p->dotColor));
        if (!InsertBesideRow(panel, row, dot, false)) return;  // under icons sliding by
        i->dot = dot;
        i->dotPanel = winrt::make_weak(panel);
        i->dotLeft = i->dotTop = i->dotShift = i->dotOpacity = NAN;
    }

    float size = kDotSize;
    if (i->dot.Width() != size) {
        i->dot.Width(size);
        i->dot.Height(size);
        i->dot.CornerRadius({size / 2, size / 2, size / 2, size / 2});
    }
    float centerX = p->originX + slot.X + (float)margin.Left + (float)button.ActualWidth() / 2;
    float centerY = IndicatorCenterY(*p);
    float left = std::round(centerX - size / 2);
    float top = std::round(centerY - size / 2);
    if (left != i->dotLeft || top != i->dotTop) {
        i->dot.Margin({left, top, 0, 0});
        i->dotLeft = left;
        i->dotTop = top;
    }
    if (tx != i->dotShift) {
        SetTranslation(i->dot, tx);
        i->dotShift = tx;
    }
    float dotOp = (g_settings.progressStyle == ProgressStyle::Windows)
                      ? (1.0f - SmoothStep01(m))
                      : 1.0f;
    if (std::fabs(dotOp - i->dotOpacity) > 0.002f || std::isnan(i->dotOpacity)) {
        wuxh::ElementCompositionPreview::GetElementVisual(i->dot).Opacity(dotOp);
        i->dotOpacity = dotOp;
    }
    if (i->dot.Visibility() != Visibility::Visible) i->dot.Visibility(Visibility::Visible);
}

Color DockBadgeAccentColor(bool lightDock) {
    struct NamedAccent { PCWSTR id; uint8_t dr, dg, db, lr, lg, lb; };
    static constexpr NamedAccent kNamed[] = {
        {L"blue",     10, 132, 255,   0, 122, 255},
        {L"purple",  191,  90, 242, 175,  82, 222},
        {L"pink",    255,  55,  95, 240,  42,  82},
        {L"red",     255,  69,  58, 232,  52,  42},
        {L"orange",  255, 159,  10, 240, 136,   0},
        {L"yellow",  230, 184,   0, 214, 158,   0},
        {L"green",    48, 209,  88,  40, 182,  76},
        {L"graphite",142, 142, 147, 128, 128, 134},
    };
    for (auto const& a : kNamed) {
        if (g_settings.uiAccentId == a.id) {
            return lightDock ? Color{255, a.lr, a.lg, a.lb} : Color{255, a.dr, a.dg, a.db};
        }
    }
    uint8_t rgb[3]{};
    if (ParseHexColor(g_settings.uiAccentId, rgb)) return Color{255, rgb[0], rgb[1], rgb[2]};
    DWORD abgr = 0, dsz = sizeof(abgr);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                     RRF_RT_REG_DWORD, nullptr, &abgr, &dsz) == ERROR_SUCCESS) {
        uint8_t r = (uint8_t)(abgr & 0xFF);
        uint8_t g = (uint8_t)((abgr >> 8) & 0xFF);
        uint8_t b = (uint8_t)((abgr >> 16) & 0xFF);
        if (r + g + b > 24) return Color{255, r, g, b};
    }
    return lightDock ? Color{255, 0, 122, 255} : Color{255, 10, 132, 255};
}

std::wstring ReadBadgeText(wux::FrameworkElement const& root) {
    if (!root) return {};
    std::wstring found;
    ForEachDescendant(root, 6, [&](wux::FrameworkElement const& el) {
        if (!found.empty()) return false;
        if (el.Visibility() != Visibility::Visible || el.Opacity() <= 0.01) return false;
        if (auto tb = el.try_as<wuxc::TextBlock>()) {
            std::wstring txt(tb.Text());
            while (!txt.empty() && iswspace(txt.front())) txt.erase(txt.begin());
            while (!txt.empty() && iswspace(txt.back())) txt.pop_back();
            if (!txt.empty()) {
                found = std::move(txt);
                return false;
            }
        }
        return true;
    });
    return found;
}

uint32_t PackColorArgb(Color c) {
    return ((uint32_t)c.A << 24) | ((uint32_t)c.R << 16) | ((uint32_t)c.G << 8) | c.B;
}

void BindProgressParts(Indicator& i, wux::FrameworkElement const& progress) {
    if (!progress) return;
    if (i.progressTrack.get() && i.progressFill.get() && i.progressIndet.get()) return;
    ForEachDescendant(progress, 8, [&](wux::FrameworkElement const& el) {
        auto name = el.Name();
        if (name == L"ProgressBarTrack") {
            i.progressTrack = winrt::make_weak(el);
        } else if (name == L"DeterminateProgressBarIndicator") {
            if (i.progressFill.get() != el) {
                i.progressFill = winrt::make_weak(el);
                i.progressFillSizeChanged = el.SizeChanged(
                    winrt::auto_revoke,
                    [weak = i.button](wf::IInspectable const&, wux::SizeChangedEventArgs const&) {
                        RefreshButton(weak);
                    });
            }
        } else if (name == L"IndeterminateProgressBarIndicator") {
            if (i.progressIndet.get() != el) {
                if (auto oldInd = i.progressIndet.get(); oldInd && i.progressIndetVisToken) {
                    Try([&] {
                        oldInd.UnregisterPropertyChangedCallback(
                            wux::UIElement::VisibilityProperty(), i.progressIndetVisToken);
                    });
                }
                i.progressIndet = winrt::make_weak(el);
                i.progressIndetVisToken = el.RegisterPropertyChangedCallback(
                    wux::UIElement::VisibilityProperty(),
                    [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
                        RefreshButton(weak);
                    });
            }
        }
        return true;
    });
}

// Reads Windows' native ProgressBar value, indeterminate flag, and semantic state
// (read-only: never mutates Microsoft.UI.Xaml.Controls.ProgressBar internals).
void ReadProgressState(Indicator& i, float& outFrac, bool& outIndet, ProgState& outState) {
    outFrac = 0.0f;
    outIndet = false;
    outState = ProgState::Normal;
    auto progress = i.progress.get();
    if (!progress) return;
    BindProgressParts(i, progress);

    if (auto rb = progress.try_as<wuxc::Primitives::RangeBase>()) {
        double lo = rb.Minimum(), hi = rb.Maximum(), val = rb.Value();
        if (hi > lo && val > lo) {
            outFrac = (float)std::clamp((val - lo) / (hi - lo), 0.0, 1.0);
        }
    }
    auto trackEl = i.progressTrack.get();
    auto fillEl = i.progressFill.get();
    if (outFrac <= 0.001f && trackEl && fillEl && trackEl.ActualWidth() > 1.0 &&
        fillEl.ActualWidth() > 0.5) {
        outFrac = (float)std::clamp(fillEl.ActualWidth() / trackEl.ActualWidth(), 0.0, 1.0);
    }

    // Inspect VisualStateGroups on ProgressIndicator for Indeterminate / Paused / Error
    bool stateIndet = false;
    auto checkStates = [&](wux::FrameworkElement const& fe) {
        for (auto group : wux::VisualStateManager::GetVisualStateGroups(fe)) {
            auto st = group.CurrentState();
            if (!st) continue;
            std::wstring_view sn(st.Name());
            if (sn.find(L"Indeterminate") != std::wstring_view::npos) stateIndet = true;
            if (sn.find(L"Error") != std::wstring_view::npos) outState = ProgState::Error;
            else if (sn.find(L"Paused") != std::wstring_view::npos &&
                     outState != ProgState::Error) {
                outState = ProgState::Paused;
            }
        }
    };
    checkStates(progress);
    ForEachDescendant(progress, 2, [&](wux::FrameworkElement const& child) {
        checkStates(child);
        return true;
    });

    auto indetEl = i.progressIndet.get();
    bool indetVis = indetEl && indetEl.Visibility() == Visibility::Visible &&
                    indetEl.Opacity() > 0.05 && indetEl.ActualWidth() > 0.5;
    outIndet = stateIndet || (indetVis && outFrac <= 0.001f);

    // Fallback brush-color inspection for Error (red) and Paused (amber)
    if (outState == ProgState::Normal) {
        auto sampleColor = [&](wux::FrameworkElement const& el) {
            auto sh = el ? el.try_as<wuxs::Shape>() : nullptr;
            auto br = sh ? sh.Fill().try_as<wuxm::SolidColorBrush>() : nullptr;
            if (!br) return false;
            Color c = br.Color();
            if (c.A < 30) return false;
            if (c.R > 175 && c.G < 110 && c.B < 110) {
                outState = ProgState::Error;
                return true;
            }
            if (c.R > 170 && c.G > 125 && c.B < 95) {
                outState = ProgState::Paused;
                return true;
            }
            return false;
        };
        if (!sampleColor(fillEl)) sampleColor(indetEl);
    }
}

// Renders either:
//  - ProgressStyle::Mac    : authentic macOS capsule overlaid across the icon's lower rim (fades/scales smoothly)
//  - ProgressStyle::Hybrid : sleek 4px rounded pill that morphs smoothly out of the resting dot/bar and back
void PlaceProgress(wux::FrameworkElement const& button, float s, float tx) {
    Indicator* i = FindIndicator(button);
    if (!i) return;
    Plate* p = GetRowPlate(wuxm::VisualTreeHelper::GetParent(button));
    auto panel = p ? p->panel.get() : nullptr;
    auto row = p ? p->row.get() : nullptr;
    bool isMac = (g_settings.progressStyle == ProgressStyle::Mac);
    bool isHybrid = (g_settings.progressStyle == ProgressStyle::Hybrid);
    if (!panel || !row || p->baseWidth <= 0 || button.Visibility() != Visibility::Visible ||
        button.ActualWidth() <= 0 || g_dragging || !(isMac || isHybrid)) {
        i->progMorph = 0.0f;
        i->progTarget = false;
        return HideProgressPill(*i);
    }
    if (isHybrid) CaptureRestIndicator(*i, *p);

    auto slot = wuxc::Primitives::LayoutInformation::GetLayoutSlot(button);
    auto margin = button.Margin();
    float y = slot.Y + (float)margin.Top;
    if (y < -button.ActualHeight() || y > button.ActualHeight()) {
        i->progMorph = 0.0f;
        i->progTarget = false;
        return HideProgressPill(*i);
    }

    if (!i->progTarget && i->progMorph <= 0.001f) {
        return HideProgressPill(*i);
    }

    if (i->progHost && (i->progPanel.get() != panel || i->progAboveRow != isMac)) {
        RemoveProgressPill(*i);
    }
    if (!i->progHost) {
        if (!g_measuringPlates) return MarkPlatesDirty();
        wuxc::Grid host;
        PlaceInPanel(panel, host);
        host.IsHitTestVisible(false);
        host.UseLayoutRounding(false);
        if (isMac) wuxc::Canvas::SetZIndex(host, 35);

        wuxc::Border track;
        track.IsHitTestVisible(false);
        track.UseLayoutRounding(false);
        track.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
        track.VerticalAlignment(wux::VerticalAlignment::Stretch);

        wuxc::Border fill;
        fill.IsHitTestVisible(false);
        fill.UseLayoutRounding(false);
        fill.HorizontalAlignment(wux::HorizontalAlignment::Left);
        fill.VerticalAlignment(wux::VerticalAlignment::Stretch);

        track.Child(fill);
        host.Children().Append(track);
        if (!InsertBesideRow(panel, row, host, isMac)) return;
        i->progHost = host;
        i->progTrack = track;
        i->progFill = fill;
        i->progPanel = winrt::make_weak(panel);
        i->progAboveRow = isMac;
        i->progLeft = i->progTop = i->progShift = i->progShiftY = NAN;
        i->progWidth = i->progHeight = i->progScale = NAN;
        i->progFullWidth = i->progHostOpacity = i->progFillOpacity = NAN;
        i->progBorderThick = -1.0f;
        i->progTrackArgb = i->progFillArgb = i->progBorderArgb = 0;
    }

    if (i->progMorph <= 0.001f) {
        return HideProgressPill(*i);
    }

    float m = std::clamp(i->progMorph, 0.0f, 1.0f);
    float e = SmoothStep01(m);
    float frac = i->smoothProgFrac;
    bool indet = i->lastProgIndet;
    ProgState pState = i->lastProgState;

    float fullBarW = 0.0f, fullBarH = 0.0f, borderW = 0.0f;
    Color trackCol{}, borderCol{}, fillCol{};
    if (isMac) {
        fullBarW = std::clamp(std::round(g_size.icon * 0.84f), 22.0f, 68.0f);
        fullBarH = std::clamp(std::round(g_size.icon * 0.14f), 5.0f, 8.0f);
        borderW = 1.0f;
        trackCol = p->isLight ? Color{196, 28, 28, 34} : Color{212, 20, 20, 24};
        borderCol = Color{118, 255, 255, 255};
        if (pState == ProgState::Error) fillCol = Color{255, 255, 69, 58};
        else if (pState == ProgState::Paused) fillCol = Color{255, 255, 214, 10};
        else fillCol = Color{255, 255, 255, 255};
    } else {
        bool winPill = (g_settings.indicators == Indicators::Windows);
        fullBarW = winPill ? std::clamp(std::round(g_size.icon * 0.64f), 24.0f, 38.0f)
                           : std::clamp(std::round(g_size.icon * 0.54f), 20.0f, 32.0f);
        fullBarH = kDotSize;
        borderW = 0.0f;
        trackCol = p->isLight ? Color{56, 0, 0, 0} : Color{76, 255, 255, 255};
        borderCol = Color{0, 0, 0, 0};
        if (pState == ProgState::Error) {
            fillCol = p->isLight ? Color{255, 224, 48, 38} : Color{255, 255, 69, 58};
        } else if (pState == ProgState::Paused) {
            fillCol = p->isLight ? Color{255, 214, 152, 0} : Color{255, 255, 214, 10};
        } else {
            fillCol = p->isLight ? Color{255, 36, 178, 76} : Color{255, 48, 209, 88};
        }
    }

    float curW = fullBarW, curH = fullBarH;
    Color curTrackCol = trackCol;
    float hostOp = e, fillOp = 1.0f;
    if (isHybrid) {
        bool hasRest = IsRunning(*i) && g_settings.indicators != Indicators::None;
        float startW = hasRest && i->restW > 0.0f ? i->restW : kDotSize;
        float startH = hasRest && i->restH > 0.0f ? i->restH : kDotSize;
        curW = startW + (fullBarW - startW) * e;
        curH = startH + (fullBarH - startH) * e;
        curTrackCol = hasRest ? LerpColor(i->restColor, trackCol, e) : trackCol;
        hostOp = hasRest ? 1.0f : e;
        fillOp = hasRest ? std::clamp((e - 0.12f) / 0.68f, 0.0f, 1.0f) : 1.0f;
    }

    float innerW = std::max(2.0f, curW - 2.0f * borderW);
    float innerH = std::max(2.0f, curH - 2.0f * borderW);
    if (std::isnan(i->progFullWidth) || std::fabs(i->progFullWidth - fullBarW) > 0.5f) {
        i->progFullWidth = fullBarW;
        StopProgIndetAnim(*i);
    }
    if (std::isnan(i->progWidth) || std::fabs(i->progWidth - curW) > 0.05f ||
        std::isnan(i->progHeight) || std::fabs(i->progHeight - curH) > 0.05f ||
        i->progBorderThick != borderW) {
        float rOuter = curH * 0.5f;
        float rInner = innerH * 0.5f;
        i->progHost.Width(curW);
        i->progHost.Height(curH);
        i->progTrack.CornerRadius({rOuter, rOuter, rOuter, rOuter});
        i->progTrack.BorderThickness({borderW, borderW, borderW, borderW});
        i->progFill.CornerRadius({rInner, rInner, rInner, rInner});
        i->progWidth = curW;
        i->progHeight = curH;
        i->progBorderThick = borderW;
    }

    uint32_t trackArgb = PackColorArgb(curTrackCol);
    if (trackArgb != i->progTrackArgb) {
        i->progTrack.Background(wuxm::SolidColorBrush(curTrackCol));
        i->progTrackArgb = trackArgb;
    }
    uint32_t borderArgb = PackColorArgb(borderCol);
    if (borderArgb != i->progBorderArgb) {
        i->progTrack.BorderBrush(borderW > 0.0f ? wuxm::SolidColorBrush(borderCol) : nullptr);
        i->progBorderArgb = borderArgb;
    }
    uint32_t fillArgb = PackColorArgb(fillCol);
    if (fillArgb != i->progFillArgb) {
        i->progFill.Background(wuxm::SolidColorBrush(fillCol));
        i->progFillArgb = fillArgb;
    }

    if (indet) {
        float indetW = std::clamp(innerW * 0.42f, std::min(innerH * 1.5f, innerW), innerW);
        if (std::isnan(i->progFill.Width()) || std::fabs((float)i->progFill.Width() - indetW) > 0.1f) {
            i->progFill.Width(indetW);
        }
        if (m >= 0.96f) {
            if (!i->progIndetAnim) {
                Try([&] {
                    wuxh::ElementCompositionPreview::SetIsTranslationEnabled(i->progFill, true);
                    auto vis = wuxh::ElementCompositionPreview::GetElementVisual(i->progFill);
                    auto comp = vis.Compositor();
                    auto anim = comp.CreateScalarKeyFrameAnimation();
                    float travel = std::max(1.0f, innerW - indetW);
                    auto ease = comp.CreateCubicBezierEasingFunction({0.42f, 0.0f}, {0.58f, 1.0f});
                    anim.InsertKeyFrame(0.0f, 0.0f);
                    anim.InsertKeyFrame(0.5f, travel, ease);
                    anim.InsertKeyFrame(1.0f, 0.0f, ease);
                    anim.Duration(std::chrono::milliseconds(1150));
                    anim.IterationBehavior(wuc::AnimationIterationBehavior::Forever);
                    vis.StartAnimation(L"Translation.X", anim);
                    i->progIndetAnim = true;
                });
            }
        } else {
            StopProgIndetAnim(*i);
        }
    } else {
        StopProgIndetAnim(*i);
        float fillW = std::clamp(innerW * frac, std::min(innerH, innerW), innerW);
        if (std::isnan(i->progFill.Width()) || std::fabs((float)i->progFill.Width() - fillW) > 0.1f) {
            i->progFill.Width(fillW);
        }
    }

    float centerX = p->originX + slot.X + (float)margin.Left + (float)button.ActualWidth() * 0.5f;
    float baseCy = 0.0f, dy = 0.0f, pScale = 1.0f;
    if (isMac) {
        float iconBottomY = p->top + g_size.padY + g_size.icon;
        baseCy = iconBottomY - g_size.icon * 0.13f;
        float curCy = iconBottomY - g_size.icon * s * 0.13f;
        dy = curCy - baseCy;
        pScale = s * (0.84f + 0.16f * e);
    } else {
        baseCy = IndicatorCenterY(*p);
    }

    float left = (m >= 0.999f) ? std::round(centerX - curW * 0.5f) : (centerX - curW * 0.5f);
    float top = std::round(baseCy - curH * 0.5f);
    if (std::isnan(i->progLeft) || std::fabs(left - i->progLeft) > 0.05f ||
        std::isnan(i->progTop) || std::fabs(top - i->progTop) > 0.05f) {
        i->progHost.Margin({left, top, 0, 0});
        i->progLeft = left;
        i->progTop = top;
    }
    auto hostVis = wuxh::ElementCompositionPreview::GetElementVisual(i->progHost);
    if (std::fabs(pScale - i->progScale) > 0.002f || std::isnan(i->progScale)) {
        hostVis.CenterPoint({curW * 0.5f, curH * 0.5f, 0.0f});
        hostVis.Scale({pScale, pScale, 1.0f});
        i->progScale = pScale;
    }
    if (std::fabs(hostOp - i->progHostOpacity) > 0.002f || std::isnan(i->progHostOpacity)) {
        hostVis.Opacity(hostOp);
        i->progHostOpacity = hostOp;
    }
    if (std::fabs(fillOp - i->progFillOpacity) > 0.002f || std::isnan(i->progFillOpacity)) {
        wuxh::ElementCompositionPreview::GetElementVisual(i->progFill).Opacity(fillOp);
        i->progFillOpacity = fillOp;
    }
    if (std::fabs(tx - i->progShift) > 0.05f || std::fabs(dy - i->progShiftY) > 0.05f ||
        std::isnan(i->progShift)) {
        SetTranslation(i->progHost, tx, dy);
        i->progShift = tx;
        i->progShiftY = dy;
    }
    if (i->progHost.Visibility() != Visibility::Visible) i->progHost.Visibility(Visibility::Visible);
}

bool BrushHasVisibleColor(wuxm::Brush const& br) {
    if (!br) return false;
    if (auto sb = br.try_as<wuxm::SolidColorBrush>()) return sb.Color().A > 10;
    return true;
}

bool BadgeControlActive(Indicator const& i) {
    auto el = i.badgeCtrl.get();
    if (!el || el.Visibility() != Visibility::Visible || el.Opacity() <= 0.01) return false;
    if (el.ActualWidth() <= 0.5 || el.ActualHeight() <= 0.5) return false;

    // 1. Check VisualStateGroups inside BadgeControl (e.g. NoBadge / BadgeHidden vs active state)
    bool hasExplicitActiveState = false;
    bool hasExplicitHiddenState = false;
    auto checkStates = [&](wux::FrameworkElement const& fe) {
        for (auto group : wux::VisualStateManager::GetVisualStateGroups(fe)) {
            auto st = group.CurrentState();
            if (!st) continue;
            std::wstring_view sname(st.Name());
            if (sname.find(L"NoBadge") != std::wstring_view::npos ||
                sname.find(L"Hidden") != std::wstring_view::npos ||
                sname.find(L"Collapsed") != std::wstring_view::npos ||
                sname == L"None") {
                hasExplicitHiddenState = true;
            } else if (sname.find(L"Badge") != std::wstring_view::npos ||
                       sname.find(L"Glyph") != std::wstring_view::npos ||
                       sname.find(L"Numeric") != std::wstring_view::npos) {
                hasExplicitActiveState = true;
            }
        }
    };
    checkStates(el);
    ForEachDescendant(el, 3, [&](wux::FrameworkElement const& child) {
        checkStates(child);
        return true;
    });
    if (hasExplicitHiddenState && !hasExplicitActiveState) return false;

    // 2. Verify BadgeControl actually renders visible text, glyph, icon, or non-transparent pill
    bool hasVisibleContent = false;
    ForEachDescendant(el, 6, [&](wux::FrameworkElement const& child) {
        if (hasVisibleContent) return false;
        if (child.Visibility() != Visibility::Visible || child.Opacity() <= 0.01) return false;
        if (child.ActualWidth() <= 0.5 || child.ActualHeight() <= 0.5) return true;

        if (auto tb = child.try_as<wuxc::TextBlock>()) {
            std::wstring txt(tb.Text());
            for (wchar_t c : txt) {
                if (!iswspace(c)) {
                    hasVisibleContent = true;
                    return false;
                }
            }
            return false;
        }
        if (auto img = child.try_as<wuxc::Image>()) {
            if (img.Source()) {
                hasVisibleContent = true;
                return false;
            }
            return false;
        }
        auto cls = winrt::get_class_name(child);
        std::wstring_view v(cls);
        if (v == L"Windows.UI.Xaml.Controls.FontIcon" ||
            v == L"Windows.UI.Xaml.Controls.SymbolIcon" ||
            v == L"Windows.UI.Xaml.Controls.PathIcon" ||
            v == L"Windows.UI.Xaml.Controls.BitmapIcon" ||
            v == L"Windows.UI.Xaml.Controls.IconSourceElement") {
            hasVisibleContent = true;
            return false;
        }
        if (auto sh = child.try_as<wuxs::Shape>()) {
            if (BrushHasVisibleColor(sh.Fill())) {
                hasVisibleContent = true;
                return false;
            }
        }
        if (auto bd = child.try_as<wuxc::Border>()) {
            if (BrushHasVisibleColor(bd.Background())) {
                hasVisibleContent = true;
                return false;
            }
        }
        return true;
    });
    return hasVisibleContent;
}

bool OverlayIconActive(Indicator const& i) {
    if (!IsRunning(i)) return false;
    auto el = i.overlayIcon.get();
    if (el) {
        if (el.Visibility() != Visibility::Visible || el.Opacity() <= 0.01) return false;
        if (i.overlayStreamSeen) return i.hasOverlayStream;
        if (auto img = el.try_as<wuxc::Image>();
            img && img.Source() && el.ActualWidth() > 0.5 && el.ActualHeight() > 0.5) {
            return true;
        }
        return false;
    }
    return i.hasOverlayStream;
}

void SyncNativeBadgeOpacity(Indicator& i) {
    auto bs = g_settings.badgeStyle;
    if (auto badge = i.badgeCtrl.get()) {
        bool showNative = (bs == BadgeStyle::Windows);
        Try([&] {
            wuxh::ElementCompositionPreview::GetElementVisual(badge).Opacity(
                showNative ? 1.0f : 0.0f);
            if (showNative) ApplyOverlayPlace(badge);
        });
    }
    if (auto ov = i.overlayIcon.get()) {
        bool showNative =
            (bs == BadgeStyle::Windows) ||
            (bs != BadgeStyle::Off && !g_settings.badgeStyleOverlays);
        Try([&] {
            wuxh::ElementCompositionPreview::GetElementVisual(ov).Opacity(
                showNative ? 1.0f : 0.0f);
            if (showNative) ApplyOverlayPlace(ov);
        });
    }
}

// Renders clean macOS Red Dot, Numbered Pill, or Accent Dot above the icon's top-right corner
// in p.panel so badges never clip behind scaled squircles or Icon Pack artwork.
void PlaceBadge(wux::FrameworkElement const& button, float s, float tx) {
    Indicator* i = FindIndicator(button);
    if (!i) return;
    SyncNativeBadgeOpacity(*i);
    auto bs = g_settings.badgeStyle;
    if (bs == BadgeStyle::Windows || bs == BadgeStyle::Off) return HideMacBadge(*i);

    Plate* p = GetRowPlate(wuxm::VisualTreeHelper::GetParent(button));
    auto panel = p ? p->panel.get() : nullptr;
    auto row = p ? p->row.get() : nullptr;
    bool uwpActive = BadgeControlActive(*i);
    bool ovActive = g_settings.badgeStyleOverlays && OverlayIconActive(*i);
    if (!panel || !row || p->baseWidth <= 0 || button.Visibility() != Visibility::Visible ||
        button.ActualWidth() <= 0 || g_dragging || !(uwpActive || ovActive)) {
        return HideMacBadge(*i);
    }
    auto slot = wuxc::Primitives::LayoutInformation::GetLayoutSlot(button);
    auto margin = button.Margin();
    float y = slot.Y + (float)margin.Top;
    if (y < -button.ActualHeight() || y > button.ActualHeight()) return HideMacBadge(*i);

    if (i->macBadge && i->badgePanel.get() != panel) RemoveMacBadge(*i);
    if (!i->macBadge) {
        if (!g_measuringPlates) return MarkPlatesDirty();
        wuxc::Border badge;
        PlaceInPanel(panel, badge);
        badge.IsHitTestVisible(false);
        badge.UseLayoutRounding(false);
        wuxc::Canvas::SetZIndex(badge, 40);

        wuxc::TextBlock tb;
        tb.IsHitTestVisible(false);
        tb.HorizontalAlignment(wux::HorizontalAlignment::Center);
        tb.VerticalAlignment(wux::VerticalAlignment::Center);
        tb.TextAlignment(wux::TextAlignment::Center);
        tb.Foreground(wuxm::SolidColorBrush(Color{255, 255, 255, 255}));
        tb.FontWeight(winrt::Windows::UI::Text::FontWeight{600});
        badge.Child(tb);

        if (!InsertBesideRow(panel, row, badge, true)) return;
        i->macBadge = badge;
        i->macBadgeText = tb;
        i->badgePanel = winrt::make_weak(panel);
        i->lastBadgeMode = -1;
        i->lastBadgeText.clear();
        i->badgeLeft = i->badgeTop = i->badgeShiftX = i->badgeShiftY = i->badgeScale = NAN;
    }

    std::wstring label;
    if (bs == BadgeStyle::Pill && uwpActive) {
        if (auto bc = i->badgeCtrl.get()) label = ReadBadgeText(bc);
        if (label.size() > 4) label = label.substr(0, 3) + L"+";
    }
    bool showNumber = !label.empty();
    int modeTag = ((int)bs << 2) | (showNumber ? 2 : 0) | (p->isLight ? 1 : 0);

    float dotD = std::clamp(std::round(g_size.icon * 0.24f), 9.0f, 13.0f);
    float pillH = std::clamp(std::round(g_size.icon * 0.36f), 15.0f, 20.0f);
    float badgeH = showNumber ? pillH : dotD;
    float estW = showNumber ? std::max(pillH, std::round(pillH * 0.56f * (float)label.size() + 9.0f))
                            : dotD;

    if (modeTag != i->lastBadgeMode || label != i->lastBadgeText) {
        Color fillCol = (bs == BadgeStyle::AccentDot)
                            ? DockBadgeAccentColor(p->isLight)
                            : Color{255, 255, 59, 48};  // Apple macOS system red (#FF3B30)
        Color rimCol = p->isLight ? Color{210, 255, 255, 255} : Color{110, 255, 255, 255};
        i->macBadge.Background(wuxm::SolidColorBrush(fillCol));
        i->macBadge.BorderBrush(wuxm::SolidColorBrush(rimCol));
        float r = badgeH * 0.5f;
        i->macBadge.CornerRadius({r, r, r, r});
        if (showNumber) {
            i->macBadge.Width(NAN);
            i->macBadge.MinWidth(pillH);
            i->macBadge.Height(pillH);
            i->macBadge.Padding({4.5, 0, 4.5, 0.5});
            i->macBadge.BorderThickness({1.0, 1.0, 1.0, 1.0});
            i->macBadgeText.FontSize(std::clamp(pillH * 0.62f, 9.5f, 12.5f));
            i->macBadgeText.Text(label);
            i->macBadgeText.Visibility(Visibility::Visible);
        } else {
            i->macBadge.MinWidth(0);
            i->macBadge.Width(dotD);
            i->macBadge.Height(dotD);
            i->macBadge.Padding({0, 0, 0, 0});
            i->macBadge.BorderThickness({1.2, 1.2, 1.2, 1.2});
            i->macBadgeText.Text(L"");
            i->macBadgeText.Visibility(Visibility::Collapsed);
        }
        i->lastBadgeMode = modeTag;
        i->lastBadgeText = label;
    }

    float badgeW = showNumber && i->macBadge.ActualWidth() > pillH * 0.8
                       ? (float)i->macBadge.ActualWidth()
                       : estW;
    float iconCx = p->originX + slot.X + (float)margin.Left + (float)button.ActualWidth() * 0.5f;
    float iconBottomY = p->top + g_size.padY + g_size.icon;

    // Rest (unmagnified) anchor on the icon's top-right corner
    float baseCx = iconCx + (g_size.icon * 0.5f) * 0.88f;
    float baseCy = (iconBottomY - g_size.icon) + g_size.icon * 0.12f;
    float left = std::round(baseCx - badgeW * 0.5f);
    float top = std::round(baseCy - badgeH * 0.5f);
    if (left != i->badgeLeft || top != i->badgeTop) {
        i->macBadge.Margin({left, top, 0, 0});
        i->badgeLeft = left;
        i->badgeTop = top;
    }

    // Live magnified position & gentle scale (never clips past top of taskbar)
    float bScale = 1.0f + (s - 1.0f) * 0.72f;
    float curCx = iconCx + tx + (g_size.icon * s * 0.5f) * 0.88f;
    float curCy = (iconBottomY - g_size.icon * s) + g_size.icon * s * 0.12f;
    curCy = std::max(badgeH * 0.5f * bScale + 1.0f, curCy);
    float dx = curCx - baseCx;
    float dy = curCy - baseCy;

    if (std::fabs(bScale - i->badgeScale) > 0.002f || std::isnan(i->badgeScale)) {
        auto vis = wuxh::ElementCompositionPreview::GetElementVisual(i->macBadge);
        vis.CenterPoint({badgeW * 0.5f, badgeH * 0.5f, 0.0f});
        vis.Scale({bScale, bScale, 1.0f});
        i->badgeScale = bScale;
    }
    if (std::fabs(dx - i->badgeShiftX) > 0.05f || std::fabs(dy - i->badgeShiftY) > 0.05f ||
        std::isnan(i->badgeShiftX)) {
        SetTranslation(i->macBadge, dx, dy);
        i->badgeShiftX = dx;
        i->badgeShiftY = dy;
    }
    if (i->macBadge.Visibility() != Visibility::Visible) i->macBadge.Visibility(Visibility::Visible);
}

void ColorDots(Plate& p) {
    auto panel = p.panel.get();
    if (!panel || !g_indicators) return;
    for (auto& i : *g_indicators) {
        if (i.dot && i.dotPanel.get() == panel) i.dot.Background(wuxm::SolidColorBrush(p.dotColor));
        if (i.progHost && i.progPanel.get() == panel) {
            i.progTrackArgb = i.progFillArgb = i.progBorderArgb = 0;
            if (auto button = i.button.get()) RefreshButton(winrt::make_weak(button));
        }
        if (i.macBadge && i.badgePanel.get() == panel) {
            i.lastBadgeMode = -1;
            if (auto button = i.button.get()) RefreshButton(winrt::make_weak(button));
        }
        auto el = i.element.get();
        auto button = i.button.get();
        if (el && button && g_settings.indicators == Indicators::HybridDots) {
            Try([&] { ColorHybridDot(el, button); });
        }
    }
}

// Hides every dot, progress pill, and macOS badge, as while dragging.
void HideDots() {
    for (auto& i : *g_indicators) {
        i.progMorph = 0.0f;
        i.progTarget = false;
        HideDot(i);
        HideProgressPill(i);
        HideMacBadge(i);
    }
}

// The taskbar lifts a dragged app by growing it; it's kept at its size and
// dimmed instead.
constexpr double kDraggedOpacity = 0.7;

winrt::weak_ref<wux::FrameworkElement> g_draggedButton, g_draggedIcon;
double g_draggedIconOpacity = 1;

void EnforceActiveIcons() {
    for (auto& s : g_iconSwaps) {
        if (!s.shown) continue;
        if (auto img = s.image.get(); img && img.Source() != s.shown) ShowSwap(s, img);
    }
}

void FlattenDragged() {
    EnforceActiveIcons();
    auto button = g_draggedButton.get();
    if (!button) return;
    std::vector<wux::UIElement> parts{button};
    if (wuxm::VisualTreeHelper::GetChildrenCount(button) > 0) {
        if (auto root = wuxm::VisualTreeHelper::GetChild(button, 0).try_as<wux::UIElement>()) {
            parts.push_back(root);
        }
    }
    if (auto icon = g_draggedIcon.get()) parts.push_back(icon);
    for (auto& part : parts) {
        auto visual = wuxh::ElementCompositionPreview::GetElementVisual(part);
        for (PCWSTR property : {L"Scale", L"Scale.X", L"Scale.Y"}) visual.StopAnimation(property);
        if (visual.Scale() != wf::Numerics::float3{1, 1, 1}) visual.Scale({1, 1, 1});
    }
}

void DimDragged(wux::FrameworkElement const& button) {
    g_draggedButton = winrt::make_weak(button);
    g_draggedIcon = nullptr;
    ForEachDescendant(button, 6, [&](wux::FrameworkElement const& el) {
        if (g_draggedIcon.get() || el.Name() != L"Icon") return true;
        UpdateAppIcon(el, button);
        g_draggedIcon = winrt::make_weak(el);
        g_draggedIconOpacity = el.Opacity();
        el.Opacity(kDraggedOpacity);
        return false;
    });
    FlattenDragged();
}

void UndimDragged() {
    if (auto icon = g_draggedIcon.get()) icon.Opacity(g_draggedIconOpacity);
    g_draggedButton = g_draggedIcon = nullptr;
}

void EndDragging() {
    UndimDragged();
    if (!g_dragging) return;
    g_dragging = false;
    for (auto& b : *g_buttons) {
        if (auto el = b.element.get()) ReapplyButton(el);  // its dot back
    }
    MarkPlatesDirty();
}

// Ended without word from the taskbar, once the button's up.
void CheckDragging() {
    int primary = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    bool btnDown = (GetAsyncKeyState(primary) & 0x8000) != 0;
    if (g_dragging && !btnDown) EndDragging();
    if ((g_extraDrag.tracking || g_extraDrag.active) && !btnDown) StartFrames();
}

// Hides dots in `panel` whose buttons aren't among `icons`.
void HideStrayDots(wuxc::Panel const& panel, std::vector<Icon> const& icons) {
    for (auto& i : *g_indicators) {
        bool inPanel = (i.dot && i.dotPanel.get() == panel) ||
                       (i.progHost && i.progPanel.get() == panel) ||
                       (i.macBadge && i.badgePanel.get() == panel);
        if (!inPanel) continue;
        auto button = i.button.get();
        if (!button || std::none_of(icons.begin(), icons.end(),
                                    [&](Icon const& icon) { return icon.element == button; })) {
            i.progMorph = 0.0f;
            i.progTarget = false;
            HideDot(i);
            HideProgressPill(i);
            HideMacBadge(i);
        }
    }
}

// Hides Windows' indicator (unless it's the one shown) and follows its state.
// The taskbar can replace it.
void TrackIndicator(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    Indicator& i = IndicatorFor(button);
    auto shown = g_settings.indicators;
    if (!(ProgressReplacesIndicatorSlot() && (i.progTarget || i.progMorph > 0.001f))) {
        float opacity = shown == Indicators::Dots || shown == Indicators::None ? 0.0f : 1.0f;
        wuxh::ElementCompositionPreview::GetElementVisual(el).Opacity(opacity);
    }
    if (g_settings.indicators == Indicators::HybridDots) ShapeHybridDot(el);
    else UnshapeHybridDot(el);
    if (i.element.get() == el) return;
    i.element = winrt::make_weak(el);
    i.stateChanged.revoke();
    i.states = nullptr;
    if (auto group = FindRunningStates(el, button)) {
        i.states = winrt::make_weak(group);
        i.stateChanged = group.CurrentStateChanged(
            winrt::auto_revoke,
            [weak = i.button](wf::IInspectable const&, wux::VisualStateChangedEventArgs const&) {
                RefreshButton(weak);
            });
    }
    i.sizeChanged = el.SizeChanged(
        winrt::auto_revoke, [weak = i.button](wf::IInspectable const&,
                                              wux::SizeChangedEventArgs const&) {
            RefreshButton(weak);
        });
    MarkPlatesDirty();
}

// Followed as it appears, disappears, resizes, or updates value.
void TrackProgress(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    Indicator& i = IndicatorFor(button);
    if (i.progress.get() == el) {
        BindProgressParts(i, el);
        return;
    }
    if (auto old = i.progress.get()) {
        Try([&] {
            if (i.progressVisibilityToken) {
                old.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                      i.progressVisibilityToken);
            }
            if (i.progressOpacityToken) {
                old.UnregisterPropertyChangedCallback(wux::UIElement::OpacityProperty(),
                                                      i.progressOpacityToken);
            }
            if (i.progressValueToken) {
                old.UnregisterPropertyChangedCallback(wuxc::Primitives::RangeBase::ValueProperty(),
                                                      i.progressValueToken);
            }
            if (i.progressMaxToken) {
                old.UnregisterPropertyChangedCallback(wuxc::Primitives::RangeBase::MaximumProperty(),
                                                      i.progressMaxToken);
            }
        });
    }
    if (auto oldInd = i.progressIndet.get(); oldInd && i.progressIndetVisToken) {
        Try([&] {
            oldInd.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                     i.progressIndetVisToken);
        });
    }
    i.progressVisibilityToken = i.progressOpacityToken = i.progressValueToken = 0;
    i.progressMaxToken = i.progressIndetVisToken = 0;
    i.progressStateRevokers.clear();
    i.progressTrack = i.progressFill = i.progressIndet = nullptr;
    i.progressFillSizeChanged.revoke();
    i.progress = winrt::make_weak(el);
    auto hookProgStates = [&](wux::FrameworkElement const& fe) {
        for (auto group : wux::VisualStateManager::GetVisualStateGroups(fe)) {
            i.progressStateRevokers.push_back(group.CurrentStateChanged(
                winrt::auto_revoke,
                [weak = i.button](wf::IInspectable const&, wux::VisualStateChangedEventArgs const&) {
                    RefreshButton(weak);
                }));
        }
    };
    hookProgStates(el);
    ForEachDescendant(el, 2, [&](wux::FrameworkElement const& child) {
        hookProgStates(child);
        return true;
    });
    i.progressSizeChanged = el.SizeChanged(
        winrt::auto_revoke, [weak = i.button](wf::IInspectable const&,
                                              wux::SizeChangedEventArgs const&) {
            RefreshButton(weak);
        });
    i.progressVisibilityToken = el.RegisterPropertyChangedCallback(
        wux::UIElement::VisibilityProperty(),
        [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
            RefreshButton(weak);
        });
    i.progressOpacityToken = el.RegisterPropertyChangedCallback(
        wux::UIElement::OpacityProperty(),
        [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
            RefreshButton(weak);
        });
    if (el.try_as<wuxc::Primitives::RangeBase>()) {
        Try([&] {
            i.progressValueToken = el.RegisterPropertyChangedCallback(
                wuxc::Primitives::RangeBase::ValueProperty(),
                [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
                    RefreshButton(weak);
                });
            i.progressMaxToken = el.RegisterPropertyChangedCallback(
                wuxc::Primitives::RangeBase::MaximumProperty(),
                [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
                    RefreshButton(weak);
                });
        });
    }
    BindProgressParts(i, el);
    MarkPlatesDirty();
}

void TrackBadgeControl(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    TrackOverlayIcon(el);
    Indicator& i = IndicatorFor(button);
    if (i.badgeCtrl.get() == el) {
        SyncNativeBadgeOpacity(i);
        return;
    }
    if (auto old = i.badgeCtrl.get()) {
        Try([&] {
            if (i.badgeVisToken) {
                old.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                      i.badgeVisToken);
            }
            if (i.badgeOpToken) {
                old.UnregisterPropertyChangedCallback(wux::UIElement::OpacityProperty(),
                                                      i.badgeOpToken);
            }
        });
    }
    i.badgeVisToken = i.badgeOpToken = 0;
    i.badgeStateRevokers.clear();
    i.badgeCtrl = winrt::make_weak(el);
    auto hookBadgeStates = [&](wux::FrameworkElement const& fe) {
        for (auto group : wux::VisualStateManager::GetVisualStateGroups(fe)) {
            i.badgeStateRevokers.push_back(group.CurrentStateChanged(
                winrt::auto_revoke,
                [weak = i.button](wf::IInspectable const&, wux::VisualStateChangedEventArgs const&) {
                    RefreshButton(weak);
                }));
        }
    };
    hookBadgeStates(el);
    ForEachDescendant(el, 3, [&](wux::FrameworkElement const& child) {
        hookBadgeStates(child);
        return true;
    });
    i.badgeSizeChanged = el.SizeChanged(
        winrt::auto_revoke, [weak = i.button](wf::IInspectable const&,
                                              wux::SizeChangedEventArgs const&) {
            RefreshButton(weak);
        });
    i.badgeVisToken = el.RegisterPropertyChangedCallback(
        wux::UIElement::VisibilityProperty(),
        [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
            RefreshButton(weak);
        });
    i.badgeOpToken = el.RegisterPropertyChangedCallback(
        wux::UIElement::OpacityProperty(),
        [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
            RefreshButton(weak);
        });
    SyncNativeBadgeOpacity(i);
    MarkPlatesDirty();
}

void TrackOverlayBadge(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    TrackOverlayIcon(el);
    Indicator& i = IndicatorFor(button);
    if (i.overlayIcon.get() == el) {
        SyncNativeBadgeOpacity(i);
        return;
    }
    if (auto old = i.overlayIcon.get()) {
        Try([&] {
            if (i.overlayVisToken) {
                old.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                      i.overlayVisToken);
            }
            if (i.overlaySrcToken) {
                old.UnregisterPropertyChangedCallback(wuxc::Image::SourceProperty(),
                                                      i.overlaySrcToken);
            }
        });
    }
    i.overlayVisToken = i.overlaySrcToken = 0;
    i.overlayIcon = winrt::make_weak(el);
    i.overlaySizeChanged = el.SizeChanged(
        winrt::auto_revoke, [weak = i.button](wf::IInspectable const&,
                                              wux::SizeChangedEventArgs const&) {
            RefreshButton(weak);
        });
    i.overlayVisToken = el.RegisterPropertyChangedCallback(
        wux::UIElement::VisibilityProperty(),
        [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
            RefreshButton(weak);
        });
    if (el.try_as<wuxc::Image>()) {
        Try([&] {
            i.overlaySrcToken = el.RegisterPropertyChangedCallback(
                wuxc::Image::SourceProperty(),
                [weak = i.button](wux::DependencyObject const&, wux::DependencyProperty const&) {
                    RefreshButton(weak);
                });
        });
    }
    SyncNativeBadgeOpacity(i);
    MarkPlatesDirty();
}

void ForgetGoneIndicators() {
    g_indicators->remove_if([](Indicator& i) {
        if (i.button.get()) return false;
        RemoveDot(i);
        return true;
    });
}

void RestoreStockIndicator(wux::FrameworkElement const& el) {
    Try([&] {
        auto visual = wuxh::ElementCompositionPreview::GetElementVisual(el);
        visual.Opacity(1);
        visual.Scale({1, 1, 1});
        SetTranslation(el, 0, 0);
    });
}

void RestoreIndicators() {
    for (auto& i : *g_indicators) {
        i.stateChanged.revoke();
        i.sizeChanged.revoke();
        i.progressStateRevokers.clear();
        i.progressSizeChanged.revoke();
        i.progressFillSizeChanged.revoke();
        i.badgeStateRevokers.clear();
        i.badgeSizeChanged.revoke();
        i.overlaySizeChanged.revoke();
        RemoveDot(i);
        if (auto el = i.element.get()) RestoreStockIndicator(el);
        if (auto el = i.progress.get()) {
            Try([&] {
                if (i.progressVisibilityToken) {
                    el.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                         i.progressVisibilityToken);
                }
                if (i.progressOpacityToken) {
                    el.UnregisterPropertyChangedCallback(wux::UIElement::OpacityProperty(),
                                                         i.progressOpacityToken);
                }
                if (i.progressValueToken) {
                    el.UnregisterPropertyChangedCallback(
                        wuxc::Primitives::RangeBase::ValueProperty(), i.progressValueToken);
                }
                if (i.progressMaxToken) {
                    el.UnregisterPropertyChangedCallback(
                        wuxc::Primitives::RangeBase::MaximumProperty(), i.progressMaxToken);
                }
            });
            RestoreStockIndicator(el);
        }
        if (auto oldInd = i.progressIndet.get(); oldInd && i.progressIndetVisToken) {
            Try([&] {
                oldInd.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                         i.progressIndetVisToken);
            });
        }
        if (auto el = i.badgeCtrl.get()) {
            Try([&] {
                if (i.badgeVisToken) {
                    el.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                         i.badgeVisToken);
                }
                if (i.badgeOpToken) {
                    el.UnregisterPropertyChangedCallback(wux::UIElement::OpacityProperty(),
                                                         i.badgeOpToken);
                }
                wuxh::ElementCompositionPreview::GetElementVisual(el).Opacity(1);
            });
        }
        if (auto el = i.overlayIcon.get()) {
            Try([&] {
                if (i.overlayVisToken) {
                    el.UnregisterPropertyChangedCallback(wux::UIElement::VisibilityProperty(),
                                                         i.overlayVisToken);
                }
                if (i.overlaySrcToken) {
                    el.UnregisterPropertyChangedCallback(wuxc::Image::SourceProperty(),
                                                         i.overlaySrcToken);
                }
                wuxh::ElementCompositionPreview::GetElementVisual(el).Opacity(1);
            });
        }
    }
    g_indicators->clear();
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/06_layout_autohide_labels.hpp
// Purpose: Magnification row layout, MeasurePlate, closing-icon shrink animation, Hybrid/Maximized/Always Auto-Hide, Task View detection, and hover labels.
// <<< MODULE_HEADER_END
