// ---- Finder, Start and Trash ----
// The user's own icons, drawn bigger than the icon's spot so their artwork fills
// it and their margin (a shadow) spills past. Finder and Trash also take those
// names. Without them, Windows' own.

std::wstring const& ResolveCustomIconPath(CustomIcon const& ci, bool dark, bool full = false) {
    if (full) {
        auto const& pref = dark ? ci.darkFullPath : ci.fullPath;
        if (!pref.empty()) return pref;
        auto const& other = dark ? ci.fullPath : ci.darkFullPath;
        if (!other.empty()) return other;
    }
    auto const& pref = dark ? ci.darkPath : ci.path;
    return !pref.empty() ? pref : (dark ? ci.path : ci.darkPath);
}
bool HasFinderIcon() { return !g_settings.customFinder.path.empty() || !g_settings.customFinder.darkPath.empty(); }
bool HasStartIcon() { return !g_settings.customStart.path.empty() || !g_settings.customStart.darkPath.empty(); }
bool HasTrashIcon() { return !g_settings.customTrash.path.empty() || !g_settings.customTrash.darkPath.empty(); }

bool PathStemContains(std::wstring const& path, std::wstring_view needle) {
    if (path.empty()) return false;
    size_t slash = path.find_last_of(L"\\/");
    std::wstring_view file =
        slash == std::wstring::npos ? std::wstring_view(path) : std::wstring_view(path).substr(slash + 1);
    size_t dot = file.rfind(L'.');
    if (dot != std::wstring_view::npos && dot > 0) file = file.substr(0, dot);
    std::wstring lower;
    lower.reserve(file.size());
    for (wchar_t c : file) lower.push_back((wchar_t)towlower(c));
    return lower.find(needle) != std::wstring::npos;
}

bool UseFinderName() { return HasFinderIcon() && PathStemContains(g_settings.customFinder.path, L"finder"); }
bool UseTrashName() { return HasTrashIcon() && PathStemContains(g_settings.customTrash.path, L"trash"); }

// The bin's image, of the icon size: the empty one's, or the full one's.
float TrashImageScale(bool full) {
    if (!HasTrashIcon()) return kTrashIconScale;
    auto& custom = g_settings.customTrash;
    return full && !custom.fullPath.empty() ? custom.fullScale : custom.scale;
}

// The box the bin is drawn in, of the icon size: the empty image's size.
float TrashIconScale() { return TrashImageScale(false); }

// The Recycle Bin's artwork height, for its label. Windows' bin is drawn bigger
// than its artwork, so its label goes halfway up the difference.
float TrashArtHeight(bool full) {
    if (!HasTrashIcon()) return g_size.icon * (1 + kTrashIconScale) / 2;
    auto& custom = g_settings.customTrash;
    return g_size.icon * (full && !custom.fullPath.empty() ? custom.fullSize : custom.size);
}

// Empty for Windows' own icon. Without a full image, the empty one.
std::wstring TrashPath(bool full) {
    auto& custom = g_settings.customTrash;
    if (!HasTrashIcon()) return {};
    return ResolveCustomIconPath(custom, ActiveIconPackIsDark(), full);
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/03_buttons_and_plate.hpp
// Purpose: Taskbar button sizing/hit-clip/spacing, overlay placement, Start/tooltip hiding, D2D1 blur/color effects, squircle paths, Surface, and Plate.
// <<< MODULE_HEADER_END
// =============================================================================
// TASKBAR BUTTONS
// =============================================================================

void MarkPlatesDirty();
struct Plate;
Plate* GetRowPlate(wux::DependencyObject const& row);
void ReapplyButton(wux::FrameworkElement const& button);

void OnAppButtonPressedForBounce(wux::FrameworkElement const& button);

struct Button {
    winrt::weak_ref<wux::FrameworkElement> element;
    winrt::weak_ref<wux::FrameworkElement> root;  // template root, widened to fit the icon
    wux::FrameworkElement::SizeChanged_revoker sizeChanged;
    double originalIconColumn = 0, appliedIconColumn = 0;
    float extraLeft = 0, extraRight = 0;  // room for the apps divider
    void* impl = nullptr;                 // the taskbar's object for it, to move it
    ULONGLONG launchBounceStart = 0;
    wf::IInspectable launchBounceHandler{nullptr};
};

[[clang::no_destroy]] std::optional<std::list<Button>> g_buttons{std::in_place};

Button* FindButton(wux::FrameworkElement const& el) {
    if (!g_buttons) return nullptr;
    for (auto& b : *g_buttons) {
        if (b.element.get() == el) return &b;
    }
    return nullptr;
}

// Side margins: none, as buttons hold the gaps, unless they're too small to; plus
// the apps divider's room.
void ApplySpacing(wux::FrameworkElement const& el) {
    Button* b = FindButton(el);
    wux::Thickness want{g_size.buttonMargin + (b ? b->extraLeft : 0), 0,
                        g_size.buttonMargin + (b ? b->extraRight : 0), 0};
    if (el.Margin() != want) el.Margin(want);
}

Button& TrackButton(wux::FrameworkElement const& el) {
    if (Button* b = FindButton(el)) return *b;
    auto& b = g_buttons->emplace_back();
    b.element = winrt::make_weak(el);
    Track(el, wux::FrameworkElement::MarginProperty(), ApplySpacing);
    b.sizeChanged = el.SizeChanged(
        winrt::auto_revoke,
        [weak = winrt::make_weak(el)](wf::IInspectable const&, wux::SizeChangedEventArgs const&) {
            if (auto btn = weak.get()) {
                if (btn.ActualHeight() > 0 &&
                    GetRowPlate(wuxm::VisualTreeHelper::GetParent(btn))) {
                    Try([&] { ReapplyButton(btn); });
                }
            }
            MarkPlatesDirty();
        });
    if (IsAppButton(el)) {
        auto onPressed = wuxi::PointerEventHandler(
            [weak = winrt::make_weak(el)](wf::IInspectable const&,
                                          wuxi::PointerRoutedEventArgs const& e) {
                if (g_unloading) return;
                Try([&] {
                    auto props = e.GetCurrentPoint(nullptr).Properties();
                    if (props.IsLeftButtonPressed() || props.IsRightButtonPressed()) {
                        TriggerDockGlassRippleAtCursor();
                    }
                    if (props.IsRightButtonPressed() || props.IsMiddleButtonPressed()) return;
                    if (g_settings.launchBounce) {
                        if (auto btn = weak.get()) OnAppButtonPressedForBounce(btn);
                    }
                });
            });
        b.launchBounceHandler = winrt::box_value(onPressed);
        el.AddHandler(wux::UIElement::PointerPressedEvent(), b.launchBounceHandler, true);
    }
    MarkPlatesDirty();
    return b;
}

// The taskbar sizes buttons for a 24px icon; a minimum width makes room.
void ApplyButtonWidth(Button& b, wux::FrameworkElement const& button) {
    auto root = b.root.get();
    if (!root) {
        if (wuxm::VisualTreeHelper::GetChildrenCount(button) == 0) return;
        root = wuxm::VisualTreeHelper::GetChild(button, 0).try_as<wux::FrameworkElement>();
        if (!root) return;
        b.root = winrt::make_weak(root);
        Track(root, wux::FrameworkElement::MinWidthProperty());
    }
    if (root.MinWidth() != g_size.buttonWidth) root.MinWidth(g_size.buttonWidth);
}

// Below Size 41, buttons are wider than their spot (never narrower than the
// stock 44px) and overlap through negative margins, so whichever is on top
// would take clicks meant for its neighbor, under the neighbor's label. Each is
// clipped to its own spot, which also limits where it takes clicks.
void ApplyHitClip(wux::FrameworkElement const& button) {
    auto dp = wux::UIElement::ClipProperty();
    float overlap = -g_size.buttonMargin;
    if (overlap <= 0) {
        if (FindOverride(button, dp)) Release(button, dp);
        return;
    }
    Track(button, dp);
    wf::Rect want{overlap, -1000, g_size.buttonWidth - 2 * overlap, 3000};
    auto clip = button.Clip();
    if (clip && clip.Rect() == want) return;
    wuxm::RectangleGeometry geometry;
    geometry.Rect(want);
    button.Clip(geometry);
}

// App buttons' first grid column holds the icon, sized for 24px by the taskbar.
void ApplyIconColumn(Button& b) {
    auto root = b.root.get();
    auto grid = root ? root.try_as<wuxc::Grid>() : nullptr;
    if (!grid || grid.ColumnDefinitions().Size() == 0) return;
    auto column = grid.ColumnDefinitions().GetAt(0);
    auto width = column.Width();
    if (width.GridUnitType != wux::GridUnitType::Pixel) return;

    if (width.Value != b.appliedIconColumn) b.originalIconColumn = width.Value;
    auto padding = grid.Padding();
    double target = g_size.buttonWidth - padding.Left - padding.Right;
    if (width.Value != target) column.Width({target, wux::GridUnitType::Pixel});
    b.appliedIconColumn = target;
}

void ReleaseButton(Button& b) {
    b.sizeChanged.revoke();
    if (b.launchBounceHandler) {
        if (auto el = b.element.get()) {
            Try([&] {
                el.RemoveHandler(wux::UIElement::PointerPressedEvent(), b.launchBounceHandler);
            });
        }
        b.launchBounceHandler = nullptr;
    }
    b.launchBounceStart = 0;
    auto grid = b.root.get() ? b.root.get().try_as<wuxc::Grid>() : nullptr;
    if (!grid || b.originalIconColumn <= 0 || grid.ColumnDefinitions().Size() == 0) return;
    auto column = grid.ColumnDefinitions().GetAt(0);
    if (column.Width().Value == b.appliedIconColumn) {
        column.Width({b.originalIconColumn, wux::GridUnitType::Pixel});
    }
}

// Visible buttons in `parent`, where the taskbar laid them out.
struct Icon {
    wux::FrameworkElement element{nullptr};
    float left = 0, top = 0, width = 0, height = 0;
    float slotLeft = 0;  // margins included, for the taskbar's order
};

std::vector<Icon> GetIcons(wux::UIElement const& parent) {
    std::vector<Icon> icons;
    for (auto& b : *g_buttons) {
        auto el = b.element.get();
        if (!el || el.Visibility() != Visibility::Visible || el.ActualWidth() <= 0 ||
            wuxm::VisualTreeHelper::GetParent(el) != parent) {
            continue;
        }
        auto slot = wuxc::Primitives::LayoutInformation::GetLayoutSlot(el);
        auto margin = el.Margin();
        float x = slot.X + (float)margin.Left;
        float y = slot.Y + (float)margin.Top;
        // Recycled buttons are parked out of view.
        if (y < -el.ActualHeight() || y > el.ActualHeight()) continue;
        icons.push_back({el, x, y, (float)el.ActualWidth(), (float)el.ActualHeight(), slot.X});
    }
    return icons;
}

// ---- Icon size ----
// Resizing the image, not scaling it, lets Windows draw it from full resolution.

void ApplyIconSize(wux::FrameworkElement const& el) {
    float size = g_size.icon;
    if (el.Width() != size) el.Width(size);  // NaN when unset, so this covers it
    if (el.Height() != size) el.Height(size);
}

void TrackIconImage(wux::FrameworkElement const& el) {
    Track(el, wux::FrameworkElement::WidthProperty(), ApplyIconSize);
    Track(el, wux::FrameworkElement::HeightProperty(), ApplyIconSize);
    ApplyIconSize(el);
}

// ---- Overlay icons ----
// An app's status badge, like a recording dot. Windows puts it at the top of the
// button, far above the icon in the taller dock, so magnifying would carry it
// off the taskbar. It goes on the icon's top-right corner instead, centered in
// the same cell and pushed out by margins.

void ApplyOverlayPlace(wux::FrameworkElement const& el) {
    double size = std::isnan(el.Width()) ? el.ActualWidth() : el.Width();
    if (size <= 1.0) size = 16.0;
    double shift = std::max(0.0, (g_size.icon - size) / 2.0);
    if (el.HorizontalAlignment() != wux::HorizontalAlignment::Center) {
        el.HorizontalAlignment(wux::HorizontalAlignment::Center);
    }
    if (el.VerticalAlignment() != wux::VerticalAlignment::Center) {
        el.VerticalAlignment(wux::VerticalAlignment::Center);
    }
    wux::Thickness margin{2.0 * shift, 0, 0, 2.0 * shift};
    auto have = el.Margin();
    if (have.Left != margin.Left || have.Top != margin.Top || have.Right != margin.Right ||
        have.Bottom != margin.Bottom) {
        el.Margin(margin);
    }
    wuxc::Canvas::SetZIndex(el, 25);
}

void TrackOverlayIcon(wux::FrameworkElement const& el) {
    for (auto& dp : {wux::FrameworkElement::MarginProperty(),
                     wux::FrameworkElement::HorizontalAlignmentProperty(),
                     wux::FrameworkElement::VerticalAlignmentProperty()}) {
        Track(el, dp, ApplyOverlayPlace);
    }
    ApplyOverlayPlace(el);
}

// ---- Highlights, Start and the background ----
// Highlights are collapsed and also made transparent, as the taskbar animates
// their opacity.

void ApplyHighlightHidden(wux::FrameworkElement const& el) {
    if (el.Opacity() != 0) el.Opacity(0);
    if (el.Visibility() != Visibility::Collapsed) el.Visibility(Visibility::Collapsed);
}

void HideHighlight(wux::FrameworkElement const& el) {
    Track(el, wux::UIElement::OpacityProperty(), ApplyHighlightHidden);
    Track(el, wux::UIElement::VisibilityProperty(), ApplyHighlightHidden);
    ApplyHighlightHidden(el);
}

void ApplyStartHidden(wux::FrameworkElement const& el) {
    if (el.Visibility() != Visibility::Collapsed) {
        el.Visibility(Visibility::Collapsed);
        MarkPlatesDirty();
    }
}

// Hidden with "Hide Windows Start Button"; otherwise it's in the dock.
void UpdateStartHidden(wux::FrameworkElement const& button) {
    if (!IsStartButton(button)) return;
    auto dp = wux::UIElement::VisibilityProperty();
    if (!g_settings.hideStart && !g_settings.allowMoveStartTrash) {
        if (FindOverride(button, dp)) {
            Release(button, dp);
            MarkPlatesDirty();
        }
        return;
    }
    Track(button, dp, ApplyStartHidden);
    ApplyStartHidden(button);
}

void ApplyToolTipDisabled(wux::FrameworkElement const& el) {
    if (auto tip = el.try_as<wuxc::ToolTip>()) {
        if (tip.IsOpen()) tip.IsOpen(false);
        if (tip.Visibility() != Visibility::Collapsed) tip.Visibility(Visibility::Collapsed);
        if (tip.Opacity() != 0) tip.Opacity(0);
        if (tip.IsEnabled()) tip.IsEnabled(false);
    }
}

void ApplyNoToolTip(wux::FrameworkElement const& el) {
    if (wuxc::ToolTipService::GetToolTip(el)) {
        wuxc::ToolTipService::SetToolTip(el, nullptr);
    }
}

void HideToolTipOnElement(wux::FrameworkElement const& el, bool hide, bool clearNonObject) {
    auto tipDp = wuxc::ToolTipService::ToolTipProperty();
    auto value = wuxc::ToolTipService::GetToolTip(el);
    auto tip = value ? value.try_as<wuxc::ToolTip>() : nullptr;
    if (tip) {
        auto openDp = wuxc::ToolTip::IsOpenProperty();
        auto visDp = wux::UIElement::VisibilityProperty();
        auto opDp = wux::UIElement::OpacityProperty();
        auto enDp = wuxc::Control::IsEnabledProperty();
        if (!hide) {
            if (FindOverride(tip, openDp)) Release(tip, openDp);
            if (FindOverride(tip, visDp)) Release(tip, visDp);
            if (FindOverride(tip, opDp)) Release(tip, opDp);
            if (FindOverride(tip, enDp)) Release(tip, enDp);
            return;
        }
        Track(tip, openDp, ApplyToolTipDisabled);
        Track(tip, visDp, ApplyToolTipDisabled);
        Track(tip, opDp, ApplyToolTipDisabled);
        Track(tip, enDp, ApplyToolTipDisabled);
        ApplyToolTipDisabled(tip);
        return;
    }
    if (!clearNonObject) return;
    if (!hide) {
        if (FindOverride(el, tipDp)) Release(el, tipDp);
        return;
    }
    if (value) {
        Track(el, tipDp, ApplyNoToolTip);
        ApplyNoToolTip(el);
    }
}

// Windows' own tooltip, replaced by the dock's labels or hidden completely for
// Start and every app button when "Hide Windows Tooltips" is enabled (including
// plain-string tooltips attached to the button or its inner template elements).
void HideStockToolTip(wux::FrameworkElement const& button) {
    bool hide = g_settings.tooltips || g_settings.hideStartTooltip;
    bool clearNonObject = g_settings.hideStartTooltip || IsStartButton(button);
    HideToolTipOnElement(button, hide, clearNonObject);
    ForEachDescendant(button, 6, [&](wux::FrameworkElement const& child) {
        HideToolTipOnElement(child, hide, clearNonObject);
        return true;
    });
}

void UnhookDockContextMenus();
void OpenSettingsWindow();
void OpenSettingsForStackSlot(size_t slotIdx);
namespace DockStackPopup {
bool ContainsScreenPoint(POINT pt);
void PostScrollDelta(int deltaPx);
void NotifyTrayAppsChanged();
}
namespace MacSpotlight {
void Start();
void Stop();
void Toggle(int tabOverride = -1);
void StartSnip(bool preselectFull = false, int autoAction = -1, int delayMs = 45);
bool IsSnipActive();
void OnSettingsReloaded();
bool ContainsScreenPoint(POINT pt);
void PostScrollDelta(int deltaPx);
void PostHScrollDelta(int deltaPx);
void PreviewClockSound(std::wstring const& style, std::wstring const& customPath, int volPct = -1);
void PreviewStopwatchPack(std::wstring const& pack, std::wstring const& sStart,
                          std::wstring const& sPause, std::wstring const& sLap,
                          std::wstring const& sReset, int volPct = -1);
void StopClockAlertSound();
void PlayHudFeedbackSoundAsync(bool preview = false, std::wstring const& styleOverride = L"",
                               std::wstring const& customOverride = L"", int volOverride = -1);
void PreCacheHudSoundAsync();
}
void CloseSettingsWindow();

// Opacity rather than Collapsed, so it still catches clicks on empty space.
void HideBackground(wux::FrameworkElement const& el) {
    if (el.Name() != L"BackgroundControl") return;
    Track(el, wux::UIElement::OpacityProperty());
    if (el.Opacity() != 0) el.Opacity(0);
}

// =============================================================================
// DOCK PLATE
// =============================================================================
// Behind each taskbar's icons: blur, color and edge, layered in a grid.

constexpr float kMaxBlur = 60;                  // Blur 50 = 30, like Windows' acrylic
constexpr float kEdgeHighlight = 0.7f;          // top and bottom edge: this far to white
constexpr float kEdgeShadow = 0.7f;             // side edges: this far to black
constexpr float kDividerOpacity = 0.75f;        // of the dots' opacity
constexpr float kEdgeHighlightOpacity = 0.5f;   // top and bottom edge, of the edges' opacity
constexpr float kEdgeMinOpacity = 0.20f;        // edge opacity at dock Opacity 0...
constexpr float kEdgeMaxOpacity = 0.65f;        // ...rising to this at kEdgeMaxOpacityAt
constexpr int kEdgeMaxOpacityAt = 30;
constexpr int kGlowSteps = 10;                  // gradient stops per glowing edge
constexpr float kGlowFalloff = 4.5f;            // Gaussian: e^(-k t^2) over the reach
constexpr float kMarkDarkLightness = 0.05f;   // dividers and dots on a light dock
constexpr float kMarkLightLightness = 0.9f;   // dividers and dots on a dark dock
constexpr uint8_t kMarkAlphaOnLight = 200;
constexpr uint8_t kMarkAlphaOnDark = 125;
constexpr uint8_t kStandardEdgeAlphaOnLight = 135;

// ---- Colors ----

bool IsLightColor(uint8_t r, uint8_t g, uint8_t b) {
    return 0.299f * r + 0.587f * g + 0.114f * b > 140;
}

float Lightness(Color color) {
    int max = std::max({color.R, color.G, color.B});
    int min = std::min({color.R, color.G, color.B});
    return (max + min) / 510.0f;
}

// `color` with its HSL lightness moved by `delta`.
Color ShiftLightness(Color color, float delta);

// The Mac edge's inner glow, lighter than `fill`, at `strength` of its opacity.
Color GlowColor(Color fill, float strength) {
    Color glow = ShiftLightness(fill, (1 - Lightness(fill)) * kEdgeHighlight);
    glow.A = (uint8_t)std::min(255L, std::lround(fill.A * strength));
    return glow;
}

// Gradient stops for an inner glow from both ends, `reach` deep, as (offset,
// strength) in order. Strength falls off as a half Gaussian, reaching 0 at the
// reach, so the glow fades out with no visible edge.
std::array<std::pair<float, float>, kGlowSteps * 2> GlowStops(float reach) {
    std::array<std::pair<float, float>, kGlowSteps * 2> stops;
    float end = std::exp(-kGlowFalloff);
    for (int i = 0; i < kGlowSteps; i++) {
        float t = i / (kGlowSteps - 1.0f);
        float strength = (std::exp(-kGlowFalloff * t * t) - end) / (1 - end);
        stops[i] = {reach * t, strength};
        stops[kGlowSteps * 2 - 1 - i] = {1 - reach * t, strength};
    }
    return stops;
}

// `color` with its HSL lightness moved by `delta`.
Color ShiftLightness(Color color, float delta) {
    float r = color.R / 255.0f, g = color.G / 255.0f, b = color.B / 255.0f;
    float max = std::max({r, g, b}), min = std::min({r, g, b});
    float l = (max + min) / 2, h = 0, s = 0;
    if (max != min) {
        float d = max - min;
        s = l > 0.5f ? d / (2 - max - min) : d / (max + min);
        if (max == r) h = (g - b) / d + (g < b ? 6 : 0);
        else if (max == g) h = (b - r) / d + 2;
        else h = (r - g) / d + 4;
        h /= 6;
    }
    l = std::clamp(l + delta, 0.0f, 1.0f);
    auto channel = [](float p, float q, float t) {
        if (t < 0) t += 1;
        if (t > 1) t -= 1;
        if (t < 1.0f / 6) return p + (q - p) * 6 * t;
        if (t < 1.0f / 2) return q;
        if (t < 2.0f / 3) return p + (q - p) * (2.0f / 3 - t) * 6;
        return p;
    };
    if (s == 0) {
        r = g = b = l;
    } else {
        float q = l < 0.5f ? l * (1 + s) : l + s - l * s;
        float p = 2 * l - q;
        r = channel(p, q, h + 1.0f / 3);
        g = channel(p, q, h);
        b = channel(p, q, h - 1.0f / 3);
    }
    auto byte = [](float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255); };
    return {color.A, byte(r), byte(g), byte(b)};
}

// ---- Effects ----
// Described directly, as Explorer doesn't ship Win2D.

enum DOCK_EFFECT_PROPERTY_MAPPING : int {
    DOCK_EFFECT_PROPERTY_MAPPING_DIRECT = 1,
};

MIDL_INTERFACE("2FC57384-A068-44D7-A331-30982FCF7177")
IDockGraphicsEffectD2D1Interop : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE GetEffectId(GUID* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(
        LPCWSTR name, UINT* index, DOCK_EFFECT_PROPERTY_MAPPING* mapping) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(UINT index, void** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSource(UINT index, void** source) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* count) = 0;
};
__CRT_UUID_DECL(IDockGraphicsEffectD2D1Interop, 0x2fc57384, 0xa068, 0x44d7, 0xa3, 0x31, 0x30,
                0x98, 0x2f, 0xcf, 0x71, 0x77)

constexpr GUID kGaussianBlurId = {  // CLSID_D2D1GaussianBlur
    0x1feb6d69, 0x2fe6, 0x4ac9, {0x8c, 0x58, 0x1d, 0x7f, 0x93, 0xe7, 0xa6, 0xa5}};

class GaussianBlurEffect
    : public winrt::implements<GaussianBlurEffect, wge::IGraphicsEffect,
                               wge::IGraphicsEffectSource, IDockGraphicsEffectD2D1Interop> {
public:
    GaussianBlurEffect(float amount, wge::IGraphicsEffectSource const& source)
        : m_amount(amount), m_source(source) {}

    winrt::hstring Name() { return m_name; }
    void Name(winrt::hstring const& name) { m_name = name; }

    HRESULT STDMETHODCALLTYPE GetEffectId(GUID* id) override {
        *id = kGaussianBlurId;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(
        LPCWSTR name, UINT* index, DOCK_EFFECT_PROPERTY_MAPPING* mapping) override {
        if (_wcsicmp(name, L"BlurAmount") != 0) return E_INVALIDARG;
        *index = 0;
        *mapping = DOCK_EFFECT_PROPERTY_MAPPING_DIRECT;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* count) override {
        *count = 3;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(UINT index, void** value) override {
        try {
            wf::IInspectable v;
            switch (index) {
                case 0: v = wf::PropertyValue::CreateSingle(m_amount); break;  // std. deviation
                case 1: v = wf::PropertyValue::CreateUInt32(1); break;         // balanced
                case 2: v = wf::PropertyValue::CreateUInt32(1); break;         // hard border
                default: return E_INVALIDARG;
            }
            *value = winrt::detach_abi(v.as<wf::IPropertyValue>());
            return S_OK;
        } catch (...) {
            return winrt::to_hresult();
        }
    }
    HRESULT STDMETHODCALLTYPE GetSource(UINT index, void** source) override {
        if (index != 0) return E_INVALIDARG;
        winrt::copy_to_abi(m_source, *source);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* count) override {
        *count = 1;
        return S_OK;
    }

private:
    float m_amount;
    wge::IGraphicsEffectSource m_source;
    winrt::hstring m_name;
};

constexpr GUID kColorMatrixId = {  // CLSID_D2D1ColorMatrix
    0x921f03d6, 0x641c, 0x47df, {0x85, 0x2d, 0xb4, 0xbb, 0x61, 0x53, 0xae, 0x11}};

// Each color channel scaled by `scale` and moved by `offset`, then with
// `clamp` held between 0 and 1. Alpha is left alone.
class ColorMatrixEffect
    : public winrt::implements<ColorMatrixEffect, wge::IGraphicsEffect,
                               wge::IGraphicsEffectSource, IDockGraphicsEffectD2D1Interop> {
public:
    ColorMatrixEffect(float scale, float offset, bool clamp,
                      wge::IGraphicsEffectSource const& source)
        : m_clamp(clamp), m_source(source) {
        // 5x4, by input: R, G, B, A, then the offsets.
        m_matrix[0] = m_matrix[5] = m_matrix[10] = scale;
        m_matrix[15] = 1;
        m_matrix[16] = m_matrix[17] = m_matrix[18] = offset;
    }

    winrt::hstring Name() { return m_name; }
    void Name(winrt::hstring const& name) { m_name = name; }

    HRESULT STDMETHODCALLTYPE GetEffectId(GUID* id) override {
        *id = kColorMatrixId;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(LPCWSTR, UINT*,
                                                      DOCK_EFFECT_PROPERTY_MAPPING*) override {
        return E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* count) override {
        *count = 3;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(UINT index, void** value) override {
        try {
            wf::IInspectable v;
            switch (index) {
                case 0:
                    v = wf::PropertyValue::CreateSingleArray(
                        winrt::array_view<float const>(m_matrix, m_matrix + 20));
                    break;
                case 1: v = wf::PropertyValue::CreateUInt32(1); break;  // premultiplied
                case 2: v = wf::PropertyValue::CreateBoolean(m_clamp); break;
                default: return E_INVALIDARG;
            }
            *value = winrt::detach_abi(v.as<wf::IPropertyValue>());
            return S_OK;
        } catch (...) {
            return winrt::to_hresult();
        }
    }
    HRESULT STDMETHODCALLTYPE GetSource(UINT index, void** source) override {
        if (index != 0) return E_INVALIDARG;
        winrt::copy_to_abi(m_source, *source);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* count) override {
        *count = 1;
        return S_OK;
    }

private:
    float m_matrix[20] = {};
    bool m_clamp;
    wge::IGraphicsEffectSource m_source;
    winrt::hstring m_name;
};

// ---- Squircle ----

// Apple's continuous corner, as PaintCode measured it: a near-circular arc eased
// into the straight edges by Béziers. Points are (along the edge in, along the
// edge out) from the corner, in radii. After the first, each three are a cubic
// curve; a straight line repeats its end.
constexpr float kCornerReach = 1.52866f;
constexpr float kCorner[16][2] = {
    {kCornerReach, 0},
    {1.08849f, 0}, {0.86841f, 0}, {0.66993f, 0.06550f},
    {0.66993f, 0.06550f}, {0.63149f, 0.07491f}, {0.63149f, 0.07491f},
    {0.37282f, 0.16906f}, {0.16906f, 0.37282f}, {0.07491f, 0.63149f},
    {0.07491f, 0.63149f}, {0.06550f, 0.66993f}, {0.06550f, 0.66993f},
    {0, 0.86841f}, {0, 1.08849f}, {0, kCornerReach},
};

// The largest corner radius up to `r` that fits a `w` x `h` box.
float SquircleRadius(float w, float h, float r) {
    return std::clamp(std::min(w, h) / 2 / kCornerReach, 0.0f, r);
}

// A closed outline: a start point, then cubic curves as three points each.
std::vector<wf::Point> Squircle(float x, float y, float w, float h, float rx, float ry) {
    struct Corner { float x, y, inX, inY, outX, outY; };
    Corner corners[] = {{x + w, y, -1, 0, 0, 1}, {x + w, y + h, 0, -1, -1, 0},
                        {x, y + h, 1, 0, 0, -1}, {x, y, 0, 1, 1, 0}};
    std::vector<wf::Point> points;
    for (auto& c : corners) {
        for (int i = 0; i < 16; i++) {
            auto [in, out] = kCorner[i];
            wf::Point point{c.x + (in * c.inX + out * c.outX) * rx,
                            c.y + (in * c.inY + out * c.outY) * ry};
            if (i == 0 && !points.empty()) {
                points.insert(points.end(), {points.back(), point});  // the straight edge
            }
            points.push_back(point);
        }
    }
    return points;
}

wuxm::PathGeometry SquircleGeometry(std::initializer_list<std::vector<wf::Point>> outlines) {
    wuxm::PathGeometry geometry;
    geometry.FillRule(wuxm::FillRule::EvenOdd);
    for (auto& points : outlines) {
        wuxm::PolyBezierSegment curves;
        for (size_t i = 1; i < points.size(); i++) curves.Points().Append(points[i]);
        wuxm::PathFigure figure;
        figure.StartPoint(points[0]);
        figure.IsClosed(true);
        figure.Segments().Append(curves);
        geometry.Figures().Append(figure);
    }
    return geometry;
}

MIDL_INTERFACE("0657AF73-53FD-47CF-84FF-C8492D2A80A3")
IDockGeometrySource2DInterop : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE GetGeometry(ID2D1Geometry** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetGeometryUsingFactory(ID2D1Factory* factory,
                                                                 ID2D1Geometry** value) = 0;
};
__CRT_UUID_DECL(IDockGeometrySource2DInterop, 0x0657af73, 0x53fd, 0x47cf, 0x84, 0xff, 0xc8,
                0x49, 0x2d, 0x2a, 0x80, 0xa3)

winrt::com_ptr<ID2D1Factory> g_d2d;
std::mutex g_d2dMutex;

struct GeometrySource
    : winrt::implements<GeometrySource, wg::IGeometrySource2D, IDockGeometrySource2DInterop> {
    winrt::com_ptr<ID2D1Geometry> geometry;
    HRESULT STDMETHODCALLTYPE GetGeometry(ID2D1Geometry** value) override {
        geometry.copy_to(value);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE TryGetGeometryUsingFactory(ID2D1Factory*,
                                                         ID2D1Geometry** value) override {
        *value = nullptr;
        return E_NOTIMPL;
    }
};

// A Squircle outline as a Direct2D path, from `factory`.
winrt::com_ptr<ID2D1PathGeometry> SquircleD2D(ID2D1Factory* factory,
                                             std::vector<wf::Point> const& points) {
    winrt::com_ptr<ID2D1PathGeometry> path;
    winrt::check_hresult(factory->CreatePathGeometry(path.put()));
    winrt::com_ptr<ID2D1GeometrySink> sink;
    winrt::check_hresult(path->Open(sink.put()));
    auto at = [&](size_t i) { return D2D1_POINT_2F{points[i].X, points[i].Y}; };
    sink->BeginFigure(at(0), D2D1_FIGURE_BEGIN_FILLED);
    for (size_t i = 1; i + 2 < points.size(); i += 3) sink->AddBezier({at(i), at(i + 1), at(i + 2)});
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    winrt::check_hresult(sink->Close());
    return path;
}

// The same outline for composition, which takes it through Direct2D.
wuc::CompositionPath SquirclePath(std::vector<wf::Point> const& points) {
    winrt::com_ptr<ID2D1Factory> factory;
    {
        std::lock_guard lock(g_d2dMutex);
        if (!g_d2d) {
            winrt::check_hresult(D2D1CreateFactory(
                D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory), nullptr, g_d2d.put_void()));
        }
        factory = g_d2d;
    }
    auto source = winrt::make_self<GeometrySource>();
    source->geometry = SquircleD2D(factory.get(), points);
    return wuc::CompositionPath(source.as<wg::IGeometrySource2D>());
}

// ---- Blur ----

// How bright what's behind can show: no brighter than `ceiling`, no darker
// than `floor`, each color channel 0-1. Neither, at 1 and 0.
struct ToneLimit {
    float ceiling = 1, floor = 0;
    bool Limits() const { return ceiling < 1 || floor > 0; }
    bool operator==(ToneLimit const&) const = default;
};

// A brightness limit in percent (100 for none), for what's drawn over it: a
// ceiling under light marks or text; under dark ones, a floor as far from black
// as the ceiling is from white.
ToneLimit ToneFor(int limitPercent, bool lightInk) {
    ToneLimit tone;
    float limit = limitPercent / 100.0f;
    if (limit >= 1) return tone;
    if (lightInk) tone.ceiling = limit;
    else tone.floor = 1 - limit;
    return tone;
}

// What's behind `host`, blurred by `amount`, held within `tone`, and clipped to
// the dock's shape, which is returned for ShapeSurface. Nothing, if it does
// neither. Holding a channel under a ceiling c takes two steps: scaled by 1/c
// and clipped at 1, then scaled back by c. Above a floor, the same from the
// other end.
wuc::CompositionPathGeometry SetBlurVisual(wux::UIElement const& host, float amount,
                                           ToneLimit tone = {}, bool hostBackdrop = false,
                                           bool clipped = true) {
    if (amount <= 0 && !tone.Limits()) {
        wuxh::ElementCompositionPreview::SetElementChildVisual(host, nullptr);
        return nullptr;
    }
    auto hostVisual = wuxh::ElementCompositionPreview::GetElementVisual(host);
    auto compositor = hostVisual.Compositor();

    wge::IGraphicsEffectSource source = wuc::CompositionEffectSourceParameter(L"Backdrop");
    wge::IGraphicsEffect effect{nullptr};
    auto chain = [&](wge::IGraphicsEffect const& next) {
        effect = next;
        source = next.as<wge::IGraphicsEffectSource>();
    };
    if (amount > 0) chain(winrt::make<GaussianBlurEffect>(amount, source));
    if (tone.ceiling < 1) {
        float c = std::max(tone.ceiling, 0.01f);
        chain(winrt::make<ColorMatrixEffect>(1 / c, 0.0f, true, source));
        chain(winrt::make<ColorMatrixEffect>(c, 0.0f, false, source));
    }
    if (tone.floor > 0) {
        float room = std::max(1 - tone.floor, 0.01f);  // from the floor up to white
        chain(winrt::make<ColorMatrixEffect>(-1 / room, 1 / room, true, source));
        chain(winrt::make<ColorMatrixEffect>(-room, 1.0f, false, source));
    }
    auto brush = compositor.CreateEffectFactory(effect).CreateBrush();
    wuc::CompositionBrush backdrop{nullptr};
    if (hostBackdrop) {
        try {
            backdrop = compositor.CreateHostBackdropBrush();
        } catch (...) {
        }
    }
    if (!backdrop) backdrop = compositor.CreateBackdropBrush();
    brush.SetSourceParameter(L"Backdrop", backdrop);

    auto sprite = compositor.CreateSpriteVisual();
    sprite.Brush(brush);
    auto size = compositor.CreateExpressionAnimation(L"host.Size");
    size.SetReferenceParameter(L"host", hostVisual);
    sprite.StartAnimation(L"Size", size);
    wuc::CompositionPathGeometry shape{nullptr};
    if (clipped) {
        shape = compositor.CreatePathGeometry();
        sprite.Clip(compositor.CreateGeometricClip(shape));
    }

    wuxh::ElementCompositionPreview::SetElementChildVisual(host, sprite);
    return shape;
}

// ---- Surface ----
// A background like the dock's, as layers in a grid: blur, color, glow and
// edges. The dock's plate has one, and so does the tray.

struct Surface {
    wuxc::Grid root{nullptr};
    wuxc::Border blurHost{nullptr};
    wuxc::Image bgImage{nullptr};    // custom focal-cropped background image layer
    wuc::CompositionPathGeometry bgImageShape{nullptr};
    BgImageSpec bgImgSpec;
    BgImageSpec appliedBgImg;
    int bgImgW = 0, bgImgH = 0;
    wuxc::Border fullFill{nullptr};  // tint overlay for full-screen unclipped backdrops
    wuxs::Path fill{nullptr}, edgeInner{nullptr}, edgeOuter{nullptr};
    wuxs::Path topGlow{nullptr}, sideGlow{nullptr};  // in from the top and bottom, and the sides
    wuxm::LinearGradientBrush topGlowBrush{nullptr}, sideGlowBrush{nullptr};
    wuxc::Canvas hoverGlowHost{nullptr};             // pointer spotlight layer (dock only)
    wuxc::Image hoverGlowImage{nullptr};
    wuc::CompositionPathGeometry hoverGlowShape{nullptr};
    wuc::CompositionPathGeometry blurShape{nullptr};
    float appliedBlur = -1;
    ToneLimit appliedTone;
    // Liquid Glass, drawn in blurHost in place of the blur (the dock's only;
    // see LIQUID GLASS).
    bool glassShown = false;
    wuc::CompositionPathGeometry glassShape{nullptr};  // its clip
};

// Its layers in drawing order, in a new grid, unrounded so the right edge
// doesn't wobble. Not hit-testable. The caller places s.root.
void BuildSurface(Surface& s, bool fullScreen = false, bool enableHoverGlow = false) {
    s.root = wuxc::Grid();
    s.blurHost = wuxc::Border();
    s.root.IsHitTestVisible(false);
    s.root.UseLayoutRounding(false);
    s.blurHost.UseLayoutRounding(false);
    s.root.Children().Append(s.blurHost);
    if (fullScreen) {
        s.bgImage = wuxc::Image();
        s.bgImage.IsHitTestVisible(false);
        s.bgImage.Stretch(wuxm::Stretch::UniformToFill);
        s.bgImage.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
        s.bgImage.VerticalAlignment(wux::VerticalAlignment::Stretch);
        s.bgImage.Visibility(Visibility::Collapsed);
        s.root.Children().Append(s.bgImage);
        s.fullFill = wuxc::Border();
        s.fullFill.UseLayoutRounding(false);
        s.root.Children().Append(s.fullFill);
        return;
    }
    s.bgImage = wuxc::Image();
    s.bgImage.IsHitTestVisible(false);
    s.bgImage.Stretch(wuxm::Stretch::UniformToFill);
    s.bgImage.HorizontalAlignment(wux::HorizontalAlignment::Center);
    s.bgImage.VerticalAlignment(wux::VerticalAlignment::Center);
    s.bgImage.Visibility(Visibility::Collapsed);
    s.fill = wuxs::Path();
    s.topGlow = wuxs::Path();
    s.sideGlow = wuxs::Path();
    if (enableHoverGlow) {
        s.hoverGlowHost = wuxc::Canvas();
        s.hoverGlowHost.IsHitTestVisible(false);
        s.hoverGlowHost.UseLayoutRounding(false);
        s.hoverGlowImage = wuxc::Image();
        s.hoverGlowImage.IsHitTestVisible(false);
        s.hoverGlowImage.UseLayoutRounding(false);
        s.hoverGlowImage.Stretch(wuxm::Stretch::Fill);
        s.hoverGlowImage.Visibility(Visibility::Collapsed);
        s.hoverGlowHost.Children().Append(s.hoverGlowImage);
    }
    s.edgeInner = wuxs::Path();
    s.edgeOuter = wuxs::Path();
    for (wux::FrameworkElement layer : std::initializer_list<wux::FrameworkElement>{
             s.bgImage, s.fill, s.topGlow, s.sideGlow, s.hoverGlowHost, s.edgeInner, s.edgeOuter}) {
        if (!layer) continue;
        layer.UseLayoutRounding(false);
        s.root.Children().Append(layer);
    }
}

void RemoveSurfaceBlur(Surface& s) {
    if (s.blurHost) {
        Try([&] {
            wuxh::ElementCompositionPreview::SetElementChildVisual(s.blurHost, nullptr);
            s.blurHost.Background(nullptr);
        });
    }
    if (s.bgImage) {
        Try([&] { wuxh::ElementCompositionPreview::GetElementVisual(s.bgImage).Clip(nullptr); });
    }
    s.bgImageShape = nullptr;
    s.appliedBgImg = {};
    s.bgImgW = s.bgImgH = 0;
    if (s.hoverGlowHost) {
        Try([&] { wuxh::ElementCompositionPreview::GetElementVisual(s.hoverGlowHost).Clip(nullptr); });
    }
    s.hoverGlowShape = nullptr;
    s.blurShape = nullptr;
    s.appliedBlur = -1;
    s.appliedTone = {};
    s.glassShown = false;  // its visual went with the blur's
}

// The color behind `look`'s icons, and whether it's light. With System, or no
// background, light follows `systemLight`. With no background, the color it
// would have, which its edges and glow are drawn from.
Color LookFill(Look const& look, bool systemLight, bool& light) {
    uint8_t alpha = (uint8_t)(look.opacity * 255 / 100);
    light = look.background == Background::Light;
    if (look.background == Background::System || look.background == Background::None) {
        light = systemLight;
    }
    if (look.background == Background::Custom) {
        auto [r, g, b] = look.color;
        light = IsLightColor(r, g, b);
        return Color{alpha, r, g, b};
    }
    return light ? Color{alpha, 0xCC, 0xCC, 0xCC} : Color{alpha, 0x33, 0x33, 0x33};
}

// Dividers and dots: dark on a light background, light on a dark one.
Color MarkColor(Color fill, bool light) {
    Color mark = ShiftLightness(
        fill, (light ? kMarkDarkLightness : kMarkLightLightness) - Lightness(fill));
    mark.A = light ? kMarkAlphaOnLight : kMarkAlphaOnDark;
    return mark;
}

// A glow in `color` fading in from both ends along `end`: (0, 1) for the top
// and bottom, (1, 0) for the sides. ShapeSurface sets its depth.
wuxm::LinearGradientBrush GlowBrush(Color color, wf::Point end) {
    wuxm::LinearGradientBrush brush;
    brush.StartPoint({0, 0});
    brush.EndPoint(end);
    for (auto [offset, strength] : GlowStops(0)) {
        Color stopColor = color;
        stopColor.A = (uint8_t)std::lround(color.A * strength);
        wuxm::GradientStop stop;
        stop.Color(stopColor);
        brush.GradientStops().Append(stop);
    }
    return brush;
}

// Frosted glass, in `fill` (from LookFill), with `look`'s border; what's seen
// through it held within `tone`.
void ApplySurfaceLook(Surface& s, Look const& look, Color fill, bool light,
                      ToneLimit tone = {}, bool hostBackdrop = false, bool fullScreen = false,
                      BgImageSpec const* bgImg = nullptr) {
    bool none = look.background == Background::None;
    s.bgImgSpec = bgImg ? *bgImg : BgImageSpec{};
    bool imgActive = s.bgImgSpec.Active();
    bool solidImg = imgActive && s.bgImgSpec.solid;
    if (fullScreen) {
        if (s.fullFill) {
            bool hideFill = none || (imgActive && !s.bgImgSpec.KeepGlassOverlay());
            s.fullFill.Background(hideFill ? nullptr : wuxm::SolidColorBrush(fill));
        }
        if (s.bgImage) {
            if (imgActive) {
                Try([&] {
                    int pw = 1280, ph = 720;
                    if (s.root.ActualWidth() > 64 && s.root.ActualHeight() > 64) {
                        pw = std::clamp((int)std::lround(s.root.ActualWidth()), 320, 1920);
                        ph = std::clamp((int)std::lround(s.root.ActualHeight()), 180, 1080);
                    }
                    if (s.appliedBgImg != s.bgImgSpec || !s.bgImage.Source()) {
                        std::vector<BYTE> bgPx;
                        if (RenderFocalBgImage(s.bgImgSpec, pw, ph, bgPx, true)) {
                            s.bgImage.Source(BitmapFromPixels(pw, ph, bgPx));
                            s.bgImage.Visibility(Visibility::Visible);
                            s.appliedBgImg = s.bgImgSpec;
                            s.bgImgW = pw;
                            s.bgImgH = ph;
                        } else {
                            s.bgImage.Visibility(Visibility::Collapsed);
                        }
                    } else {
                        s.bgImage.Visibility(Visibility::Visible);
                    }
                }, L"Task View bgImage");
            } else {
                s.bgImage.Visibility(Visibility::Collapsed);
                s.bgImage.Source(nullptr);
                s.appliedBgImg = {};
            }
        }
        bool wantFsBlur = !none && (!imgActive || s.bgImgSpec.WantBackdropBlur());
        float fsBlurPct = wantFsBlur
                              ? (imgActive ? s.bgImgSpec.EffectiveBackdropBlur(look.blur) : (float)look.blur)
                              : 0.0f;
        float blur = fsBlurPct * kMaxBlur / 100.0f;
        ToneLimit effTone = wantFsBlur ? tone : ToneLimit{};
        if (blur != s.appliedBlur || !(effTone == s.appliedTone)) {
            s.appliedBlur = blur;
            s.appliedTone = effTone;
            s.blurShape = nullptr;
            Try([&] { SetBlurVisual(s.blurHost, blur, effTone, hostBackdrop, false); },
                L"Task View blur");
        }
        return;
    }
    bool hideFillForImg = imgActive && !s.bgImgSpec.KeepGlassOverlay();
    s.fill.Fill((none || hideFillForImg) ? nullptr : wuxm::SolidColorBrush(fill));
    if (s.bgImage && !imgActive) {
        s.bgImage.Visibility(Visibility::Collapsed);
        s.bgImage.Source(nullptr);
        s.appliedBgImg = {};
        s.bgImgW = s.bgImgH = 0;
    }
    s.edgeInner.Fill(nullptr);
    s.edgeOuter.Fill(nullptr);
    s.topGlowBrush = nullptr;
    s.sideGlowBrush = nullptr;
    auto scaled = [](uint8_t alpha, int percent) {
        return (uint8_t)std::lround(alpha * percent / 100.0f);
    };

    if (look.border == Border::Standard) {
        // A solid edge in the dividers' color, softer on a light background.
        Color line = MarkColor(fill, light);
        if (light) line.A = kStandardEdgeAlphaOnLight;
        line.A = scaled(line.A, look.borderOpacity);
        s.edgeInner.Fill(wuxm::SolidColorBrush(line));
    } else if (look.border == Border::Custom) {
        auto [r, g, b] = look.borderColor;
        s.edgeInner.Fill(wuxm::SolidColorBrush(Color{scaled(255, look.borderOpacity), r, g, b}));
    } else if (look.border == Border::Mac) {
        // Lighter top and bottom (or sides, or all four), glowing inward; any
        // other two darker. Each fades out around the corners.
        Color lighter = ShiftLightness(fill, (1 - Lightness(fill)) * kEdgeHighlight);
        Color darker = ShiftLightness(fill, -Lightness(fill) * kEdgeShadow);
        float t = std::clamp((float)look.opacity / kEdgeMaxOpacityAt, 0.0f, 1.0f);
        uint8_t edgeAlpha =
            (uint8_t)std::lround(255 * (kEdgeMinOpacity + (kEdgeMaxOpacity - kEdgeMinOpacity) * t));
        lighter.A = (uint8_t)std::lround(edgeAlpha * kEdgeHighlightOpacity);
        darker.A = edgeAlpha;
        s.edgeInner.Fill(wuxm::SolidColorBrush(lighter));
        s.edgeOuter.Fill(wuxm::SolidColorBrush(darker));

        auto& set = g_settings;
        Color glowStart = GlowColor(fill, set.glowOpacity);
        if (set.glowCustom) {
            auto [r, g, b] = set.glowColor;
            glowStart = Color{glowStart.A, r, g, b};
        }
        if (set.glowEdges != GlowEdges::Sides) s.topGlowBrush = GlowBrush(glowStart, {0, 1});
        if (set.glowEdges != GlowEdges::TopBottom) s.sideGlowBrush = GlowBrush(glowStart, {1, 0});
    }
    s.topGlow.Fill(s.topGlowBrush);
    s.sideGlow.Fill(s.sideGlowBrush);

    bool wantBackdropBlur = !none && (!imgActive || s.bgImgSpec.WantBackdropBlur());
    float blurPct = wantBackdropBlur
                        ? (imgActive ? s.bgImgSpec.EffectiveBackdropBlur(look.blur) : (float)look.blur)
                        : 0.0f;
    float blur = blurPct * kMaxBlur / 100.0f;
    ToneLimit effTone = wantBackdropBlur ? tone : ToneLimit{};
    if (s.glassShown) return;  // Liquid Glass is in its place
    if (blur != s.appliedBlur || !(effTone == s.appliedTone)) {
        s.appliedBlur = blur;
        s.appliedTone = effTone;
        s.blurShape = nullptr;
        Try([&] { s.blurShape = SetBlurVisual(s.blurHost, blur, effTone, hostBackdrop); }, L"Blur");
    }
}

// The squircle at `w` x `h` with corners up to `r`, its edges, and the glow
// `glow` pixels deep from its light edges.
void ShapeSurface(Surface& s, Look const& look, float w, float h, float r, float glow) {
    if (!s.root || w <= 0 || h <= 0) return;
    r = SquircleRadius(w, h, r);
    float in = std::max(0.0f, r - 1);
    auto outline = Squircle(0, 0, w, h, r, r);

    s.fill.Data(SquircleGeometry({outline}));
    s.topGlow.Data(SquircleGeometry({outline}));
    s.sideGlow.Data(SquircleGeometry({outline}));
    s.edgeInner.Data(nullptr);
    s.edgeOuter.Data(nullptr);
    bool mac = look.border == Border::Mac;
    auto edges = g_settings.glowEdges;
    if (look.border == Border::Standard || look.border == Border::Custom) {
        // A line inside all four sides, as wide as set.
        float width = std::min((float)look.borderWidth, std::min(w, h) / 2);
        float inner = std::max(0.0f, r - width);
        if (width > 0) {
            s.edgeInner.Data(SquircleGeometry(
                {outline, Squircle(width, width, w - 2 * width, h - 2 * width, inner, inner)}));
        }
    } else if (mac && edges == GlowEdges::All) {
        s.edgeInner.Data(SquircleGeometry({outline, Squircle(1, 1, w - 2, h - 2, in, in)}));
    } else if (mac && edges == GlowEdges::TopBottom) {
        // A light line inside the top and bottom; a dark one outside the sides,
        // laid out 1px wider each side.
        s.edgeInner.Data(SquircleGeometry({outline, Squircle(0, 1, w, h - 2, r, in)}));
        s.edgeOuter.Margin({-1, 0, -1, 0});
        s.edgeOuter.Data(SquircleGeometry({Squircle(0, 0, w + 2, h, r + 1, r),
                                           Squircle(1, 0, w, h, r, r)}));
    } else if (mac) {
        s.edgeInner.Data(SquircleGeometry({outline, Squircle(1, 0, w - 2, h, in, r)}));
        s.edgeOuter.Margin({0, -1, 0, -1});
        s.edgeOuter.Data(SquircleGeometry({Squircle(0, 0, w, h + 2, r, r + 1),
                                           Squircle(0, 1, w, h, r, r)}));
    }
    if (g_isShellHost && s.blurHost) {
        Try([&] {
            if (s.blurHost.Width() != w) s.blurHost.Width(w);
            if (s.blurHost.Height() != h) s.blurHost.Height(h);
            s.blurHost.CornerRadius({r, r, r, r});
        });
    }
    if (s.blurShape) Try([&] { s.blurShape.Path(SquirclePath(outline)); }, L"Blur shape");
    if (s.glassShape) Try([&] { s.glassShape.Path(SquirclePath(outline)); }, L"Glass shape");
    if (s.bgImage) {
        if (s.bgImgSpec.Active()) {
            Try([&] {
                if (!s.bgImageShape) {
                    auto vis = wuxh::ElementCompositionPreview::GetElementVisual(s.bgImage);
                    auto comp = vis.Compositor();
                    s.bgImageShape = comp.CreatePathGeometry();
                    vis.Clip(comp.CreateGeometricClip(s.bgImageShape));
                }
                if (s.bgImage.Width() != w) s.bgImage.Width(w);
                if (s.bgImage.Height() != h) s.bgImage.Height(h);
                if (s.bgImageShape) s.bgImageShape.Path(SquirclePath(outline));
                float dpiK = 1.0f;
                if (auto xr = s.root.XamlRoot()) dpiK = (float)xr.RasterizationScale();
                int pw = std::clamp((int)std::lround(w * dpiK), 8, 2560);
                int ph = std::clamp((int)std::lround(h * dpiK), 8, 1440);
                extern bool g_dockExpanded;
                bool specChanged = (s.appliedBgImg != s.bgImgSpec) || !s.bgImage.Source();
                bool heightChanged = std::abs(ph - s.bgImgH) >= 3;
                bool widthChangedAtRest = !g_dockExpanded && std::abs(pw - s.bgImgW) >= 4;
                bool exceededCachedW = pw > s.bgImgW + 64;
                if (specChanged || heightChanged || widthChangedAtRest || exceededCachedW) {
                    int renderW = std::clamp(pw, 8, 2560);
                    int renderH = std::clamp(ph, 8, 1440);
                    std::vector<BYTE> bgPx;
                    if (RenderFocalBgImage(s.bgImgSpec, renderW, renderH, bgPx, true)) {
                        s.bgImage.Source(BitmapFromPixels(renderW, renderH, bgPx));
                        s.bgImage.Visibility(Visibility::Visible);
                        s.appliedBgImg = s.bgImgSpec;
                        s.bgImgW = renderW;
                        s.bgImgH = renderH;
                    } else {
                        s.bgImage.Visibility(Visibility::Collapsed);
                    }
                } else if (s.bgImage.Visibility() != Visibility::Visible) {
                    s.bgImage.Visibility(Visibility::Visible);
                }
            }, L"Background image");
        } else if (s.bgImage.Visibility() != Visibility::Collapsed) {
            s.bgImage.Visibility(Visibility::Collapsed);
        }
    }
    if (s.hoverGlowHost) {
        Try([&] {
            if (!s.hoverGlowShape) {
                auto vis = wuxh::ElementCompositionPreview::GetElementVisual(s.hoverGlowHost);
                auto comp = vis.Compositor();
                s.hoverGlowShape = comp.CreatePathGeometry();
                vis.Clip(comp.CreateGeometricClip(s.hoverGlowShape));
            }
            if (s.hoverGlowShape) s.hoverGlowShape.Path(SquirclePath(outline));
        }, L"Hover glow shape");
    }

    // The same depth in pixels from every glowing edge.
    for (auto [brush, extent] : {std::pair{s.topGlowBrush, h}, std::pair{s.sideGlowBrush, w}}) {
        if (!brush) continue;
        auto stops = brush.GradientStops();
        uint32_t i = 0;
        for (auto [offset, strength] : GlowStops(std::clamp(glow / extent, 0.0f, 0.5f))) {
            stops.GetAt(i++).Offset(offset);
        }
    }
}

