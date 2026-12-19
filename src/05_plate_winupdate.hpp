// ---- Plate ----

// A divider between icons, after `after` (or, before the Recycle Bin, the last).
struct Divider {
    wuxc::Border element{nullptr};
    winrt::weak_ref<wux::FrameworkElement> after;
    int afterWidgetIdx = -1;  // >= 0 when placed after a Live Widget (left, inline, or right)
    int afterFolderIdx = -1;  // >= 0 when placed after a Folder Stack
    bool afterTrash = false;
    bool afterStart = false;
    bool isLeftSection = false;
    bool isRightSection = false;
    float shift = 0;  // magnification's, as applied
};

// Transparent XAML hit-test zone placed at the very top of `p.panel` (above
// both `row` and `p.trash`):
// - `isMenu == true`  -> ends, top/bottom padding, and dividers: left-click
//                        swallowed, right-click opens Edit Dock Settings menu.
// - `isMenu == false` -> gaps between non-divider icons: both left-click and
//                        right-click swallowed (100% neutral).
struct DockZoneEl {
    wuxc::Grid box{nullptr};
    wuxc::Border anchor{nullptr};
    bool isMenu = false;
    float x = -1, y = -1, w = -1, h = -1;
    bool visible = false;
    bool hitTest = false;
    wux::UIElement::PointerPressed_revoker pointerPressed;
    wux::UIElement::Tapped_revoker tapped;
    wux::UIElement::RightTapped_revoker rightTapped;
    wux::UIElement::ContextRequested_revoker contextRequested;
};

// A dock's Liquid Glass (see LIQUID GLASS): where it's drawn, and from what.
struct GlassPlate {
    HWND window = nullptr;          // the taskbar it's in, once known
    ULONGLONG lookedAt = 0;         // when that was last looked for
    HMONITOR monitor = nullptr;     // the screen under it
    wuc::CompositionDrawingSurface surface{nullptr};  // in blurHost, in place of the blur
    wuc::SpriteVisual sprite{nullptr};
    SIZE surfaceSize{};
    winrt::com_ptr<ID3D11Texture2D> behind;  // the screen behind it and a margin, at least
    winrt::com_ptr<ID2D1Bitmap1> behindBitmap;
    winrt::com_ptr<ID2D1Bitmap1> map;        // where each pixel takes its color from
    SIZE mapCapacity{};
    std::vector<float> mapPixels;
    float mapScale = 0;
    std::array<float, 14> mapFor{};          // shape + GlassParams + ripple it was built for
    std::array<float, 4> drawnAt{};          // on screen, as last drawn: x, y, width, height
    int drawnBlur = -1;
    uint64_t drawnOpticsSig = UINT64_MAX;
    ToneLimit drawnTone{};
    uint64_t drawnFrame = 0;                 // the picture it was last drawn from
    float drawnCausticX = -1000.0f, drawnCausticY = -1000.0f, drawnCausticAlpha = 0.0f;
    winrt::com_ptr<ID2D1Bitmap1> grainBmp;
    winrt::com_ptr<ID2D1BitmapBrush1> grainBrush;
    bool dirty = true;                       // to be drawn again, even where it is
};

// Snapshot of a visible app icon in the dock, used to animate its exit smoothly
// when an unpinned app closes.
struct LastIcon {
    winrt::weak_ref<wux::FrameworkElement> button;
    float centerX = 0, centerY = 0;  // in p.panel coordinates
    wuxm::ImageSource source{nullptr};
    float imageScale = 1.0f;
};

// Lightweight ghost of a closed unpinned app icon that shrinks, drops gently,
// and fades out while the dock narrows smoothly around it.
struct ClosingIcon {
    wuxc::Grid host{nullptr};
    std::chrono::steady_clock::time_point startedAt;
};

struct Plate {
    winrt::weak_ref<wux::UIElement> row;           // the icons' parent
    winrt::weak_ref<wuxc::Panel> panel;            // the row's parent, which holds the plate
    winrt::weak_ref<wux::FrameworkElement> frame;  // the taskbar
    Surface surface;
    std::vector<DockZoneEl> menuZones;
    std::vector<DockZoneEl> gapShields;
    float baseLeft = 0, baseWidth = 0;              // animated unmagnified span
    float targetBaseLeft = 0, targetBaseWidth = 0;  // latest measured span
    float left = -1, width = -1;        // last applied
    float top = 0;
    float offsetY = 0;                  // how far the icons are moved down
    float originX = 0, originY = 0;     // the row's top-left corner in the panel
    size_t iconCount = 0;               // last measured
    Color dotColor{};
    bool isLight = false;
    wux::FrameworkElement::SizeChanged_revoker rowSizeChanged, panelSizeChanged;
    wux::FrameworkElement::ActualThemeChanged_revoker panelThemeChanged;

    // Quick Folder Stacks (up to 4 pinned folders) + Recycle Bin & shared divider past last button.
    struct FolderStackEl {
        size_t slotIndex = 0;
        WidgetPlacement placement = WidgetPlacement::Right;
        int customSlot = 3;
        int order = 0;
        bool isLeftPlaced = false;
        bool isRightPlaced = true;
        bool isFirstRightItem = false;
        wuxc::Grid root{nullptr};
        wuxc::Grid pressHost{nullptr};
        PressAnimation press;
        wuxm::CompositeTransform transform{nullptr};
        wuxc::Image image{nullptr};
        wuxm::ScaleTransform imageScale{nullptr};
        wuxc::Border anchor{nullptr};
        wux::UIElement::Tapped_revoker tapped;
        wux::UIElement::RightTapped_revoker rightTapped;
        wux::UIElement::ContextRequested_revoker contextRequested;
        wux::UIElement::DragEnter_revoker fileDragEnter;
        wux::UIElement::DragOver_revoker fileDragOver;
        wux::UIElement::Drop_revoker fileDrop;
        wux::UIElement::PointerPressed_revoker dragPressed;
        wux::UIElement::PointerMoved_revoker dragMoved;
        wux::UIElement::PointerReleased_revoker dragReleased;
        wux::UIElement::PointerCaptureLost_revoker dragCaptureLost;
        wux::UIElement::PointerCanceled_revoker dragCanceled;
        float center = 0;
        float settleTx = 0;
        float appliedIconScale = 1.0f;
        bool loaded = false;
    };
    std::list<FolderStackEl> folderStacks;

    // Optional Live Mini-Widget Tiles (Analog/Digital Clock, Calendar, CPU & RAM, Weather — up to 6 anywhere)
    struct LiveWidgetEl {
        size_t cfgSlot = 0;
        LiveWidgetMode mode = LiveWidgetMode::Clock;
        WidgetPlacement placement = WidgetPlacement::Right;
        int customSlot = 3;
        int order = 10;
        bool isLeftPlaced = false;
        bool isRightPlaced = true;
        bool isFirstRightItem = false;
        wuxc::Grid root{nullptr};
        wuxc::Grid pressHost{nullptr};
        PressAnimation press;
        wuxm::CompositeTransform transform{nullptr};
        wuxc::Image image{nullptr};
        wuxm::ScaleTransform imageScale{nullptr};
        wuxc::Border anchor{nullptr};
        wux::UIElement::Tapped_revoker tapped;
        wux::UIElement::RightTapped_revoker rightTapped;
        wux::UIElement::ContextRequested_revoker contextRequested;
        wux::UIElement::PointerPressed_revoker dragPressed;
        wux::UIElement::PointerMoved_revoker dragMoved;
        wux::UIElement::PointerReleased_revoker dragReleased;
        wux::UIElement::PointerCaptureLost_revoker dragCaptureLost;
        wux::UIElement::PointerCanceled_revoker dragCanceled;
        float center = 0;
        float settleTx = 0;
        float appliedIconScale = 1.0f;
        bool loaded = false;
    };
    std::list<LiveWidgetEl> liveWidgets;
    float monitorShown = 1.0f;

    // The Recycle Bin and its divider, in the panel past the last button.
    wuxc::Grid trash{nullptr};
    wuxc::Grid trashPressHost{nullptr};                // press zoom-in/out animation layer
    PressAnimation trashPress;
    wuxm::CompositeTransform trashTransform{nullptr};  // its magnification, see SetTrashScale
    wuxc::Image trashImage{nullptr};
    wuxm::ScaleTransform trashImageScale{nullptr};  // a full bin's image, if bigger or smaller
    wuxc::Border trashMenuAnchor{nullptr};  // at the taskbar's top edge, where jump lists open
    wuxc::Border divider{nullptr};          // none without "Divider Before the Recycle Bin"
    wux::UIElement::Tapped_revoker trashTapped;
    wux::UIElement::RightTapped_revoker trashRightTapped;
    wux::UIElement::ContextRequested_revoker trashContextRequested;
    wux::UIElement::DragEnter_revoker trashDragEnter;
    wux::UIElement::DragOver_revoker trashDragOver;
    wux::UIElement::Drop_revoker trashDrop;
    wux::UIElement::PointerPressed_revoker trashDragPressed;
    WidgetPlacement trashPlacement = WidgetPlacement::Right;
    int trashCustomSlot = 1;
    int trashOrder = 900;
    bool trashIsLeft = false;
    bool trashIsRight = true;
    bool trashIsFirstRight = false;
    float trashCenter = 0;  // in the row

    // Optional Movable Windows Start Button tile (when Allow Moving Start & Recycle Bin is ON)
    wuxc::Grid startTile{nullptr};
    wuxc::Grid startPressHost{nullptr};
    PressAnimation startPress;
    wuxm::CompositeTransform startTransform{nullptr};
    wuxc::Image startImage{nullptr};
    wuxm::ScaleTransform startImageScale{nullptr};
    wux::UIElement::Tapped_revoker startTapped;
    wux::UIElement::RightTapped_revoker startRightTapped;
    wux::UIElement::ContextRequested_revoker startContextRequested;
    wux::UIElement::PointerPressed_revoker startDragPressed;
    WidgetPlacement startPlacement = WidgetPlacement::Left;
    int startCustomSlot = 1;
    int startOrder = -10;
    bool startIsLeft = true;
    bool startIsRight = false;
    bool startIsFirstRight = false;
    float startCenter = 0;
    float startAppliedScale = 1.0f;
    bool startLoaded = false;
    wux::Thickness rowMargin{};  // the taskbar's own, before the bin's room
    bool rowMarginKnown = false;
    float rowRoomLeft = 0;
    float rowRoom = 0;
    wux::Thickness lastAppliedRowMargin{};
    wux::Thickness prevAppliedRowMargin{};
    bool hasAppliedRowMargin = false;
    bool hasPrevAppliedRowMargin = false;
    int trashState = -2;    // icon shown: -1 unknown, 0 empty, 1 full
    int marginDeferCount = 0;
    std::chrono::steady_clock::time_point snapUntil{};      // snap plate span during rebuilds
    std::chrono::steady_clock::time_point postDropUntil{};  // quiet window after drag drop

    // Between icons: after Start, Task View and File Explorer, and the custom ones.
    std::vector<Divider> dividers;
    std::vector<Divider> rightDividers;  // custom dividers placed between Folders, Widgets & Recycle Bin
    Color dividerColor{};

    float hideY = 0;     // auto-hide's slide, applied to the panel

    std::vector<LastIcon> lastIcons;
    std::vector<ClosingIcon> closingIcons;

    // Safe clamped horizontal dock offset applied to `panel` so icons, plate, dots,
    // dividers, Recycle Bin, glow, and hit zones always stay 100% locked together.
    float appliedOffsetX = 0;
    wuxm::TranslateTransform panelOffsetTransform{nullptr};

    // Cursor Hover Glow state (eased per frame inside OnFrame, in panel space).
    float hoverGlowX = 0, hoverGlowY = 0;
    float hoverGlowAlpha = 0;
    bool hoverGlowInit = false;
    bool hoverGlowBrushReady = false;
    uint8_t hoverGlowRgb[3]{};
    float hoverGlowAppliedW = -1, hoverGlowAppliedH = -1;
    ULONGLONG hoverGlowLastOverMs = 0;

    // Shape-matched Icon Hover Glow (CompositionVisualSurface + DropShadow behind hovered icon)
    // plus optional subtle edge highlight.
    wuxc::Canvas iconGlowHost{nullptr};
    wuc::SpriteVisual iconGlowSprite{nullptr};
    wuc::CompositionVisualSurface iconGlowSurface{nullptr};
    wuc::CompositionSurfaceBrush iconGlowMask{nullptr};
    wuc::DropShadow iconGlowShadow{nullptr};
    winrt::weak_ref<wux::FrameworkElement> iconGlowSourceEl;
    winrt::weak_ref<wux::FrameworkElement> iconGlowCacheBtn;
    winrt::weak_ref<wux::FrameworkElement> iconGlowCacheEl;
    float iconGlowCacheScale = 1.0f;
    wuxc::Image iconHighlightImage{nullptr};
    float iconGlowX = 0, iconGlowY = 0, iconGlowAlpha = 0, iconGlowScale = 1.0f;
    float iconGlowBaseW = 0, iconGlowBaseH = 0, iconGlowExtraScale = 1.0f;
    bool iconGlowInit = false;
    ULONGLONG iconGlowLastOverMs = 0;
    bool iconHighlightBrushReady = false;
    float iconHiAppliedSize = -1;

    float causticX = 0.0f, causticY = 0.0f;
    float causticAlpha = 0.0f;
    bool causticInit = false;
    float rippleX = 0.0f, rippleY = 0.0f;    // click liquid ripple origin (plate-local DIPs)
    ULONGLONG rippleStartMs = 0;

    GlassPlate glass;
};

[[clang::no_destroy]] std::optional<std::list<Plate>> g_plates{std::in_place};

struct SavedRowMargin {
    winrt::weak_ref<wux::FrameworkElement> row;
    wux::Thickness margin{};
};
[[clang::no_destroy]] std::list<SavedRowMargin> g_savedRowMargins;

std::vector<wux::UIElement> PlateParts(Plate const& p) {
    std::vector<wux::UIElement> parts{p.surface.root, p.iconGlowHost, p.iconHighlightImage, p.startTile, p.trash, p.divider};
    for (auto const& fs : p.folderStacks) parts.push_back(fs.root);
    for (auto const& lw : p.liveWidgets) parts.push_back(lw.root);
    for (auto& d : p.dividers) parts.push_back(d.element);
    for (auto& d : p.rightDividers) parts.push_back(d.element);
    for (auto& z : p.menuZones) parts.push_back(z.box);
    for (auto& z : p.gapShields) parts.push_back(z.box);
    return parts;
}

Plate* GetRowPlate(wux::DependencyObject const& row) {
    if (!row || !g_plates) return nullptr;
    for (auto& p : *g_plates) {
        if (p.row.get() == row) return &p;
    }
    return nullptr;
}

float GetRowOffsetY(wux::DependencyObject const& row) {
    Plate* p = GetRowPlate(row);
    return p ? p->offsetY : 0;
}

void ColorDots(Plate& p);
Color DockBadgeAccentColor(bool lightDock);

wuxm::ImageSource MakeHoverGlowBitmap(Color col) {
    constexpr int kTex = 128;
    std::vector<BYTE> px((size_t)kTex * kTex * 4, 0);
    float half = (kTex - 1) * 0.5f;
    for (int y = 0; y < kTex; y++) {
        float dy = (y - half) / half;
        for (int x = 0; x < kTex; x++) {
            float dx = (x - half) / half;
            float r = std::sqrt(dx * dx + dy * dy);
            if (r >= 1.0f) continue;
            float t = 1.0f - r;
            // Smooth C2 radial falloff with a luminous specular center and zero edge seam.
            float a = t * t * (0.42f * t * t + 0.58f);
            size_t idx = ((size_t)y * kTex + (size_t)x) * 4;
            px[idx + 0] = (BYTE)std::lround(col.B * a);
            px[idx + 1] = (BYTE)std::lround(col.G * a);
            px[idx + 2] = (BYTE)std::lround(col.R * a);
            px[idx + 3] = (BYTE)std::lround(255.0f * a);
        }
    }
    return BitmapFromPixels(kTex, kTex, px);
}

Color ResolveHoverGlowColor(Plate const& p) {
    auto& s = g_settings;
    if (s.hoverGlowColorMode == HoverGlowColorMode::Custom) {
        return Color{255, s.hoverGlowColor[0], s.hoverGlowColor[1], s.hoverGlowColor[2]};
    }
    if (s.hoverGlowColorMode == HoverGlowColorMode::Accent) {
        return DockBadgeAccentColor(p.isLight);
    }
    return p.isLight ? Color{255, 255, 255, 255} : Color{255, 240, 246, 255};
}

void ApplyPlateHoverGlowBrush(Plate& p) {
    if (!p.surface.hoverGlowImage) return;
    Color col = ResolveHoverGlowColor(p);
    if (!p.hoverGlowBrushReady || p.hoverGlowRgb[0] != col.R ||
        p.hoverGlowRgb[1] != col.G || p.hoverGlowRgb[2] != col.B) {
        p.surface.hoverGlowImage.Source(MakeHoverGlowBitmap(col));
        p.hoverGlowRgb[0] = col.R;
        p.hoverGlowRgb[1] = col.G;
        p.hoverGlowRgb[2] = col.B;
        p.hoverGlowBrushReady = true;
    }
}

wuxm::ImageSource MakeIconHighlightBitmap() {
    constexpr int kTex = 128;
    std::vector<BYTE> px((size_t)kTex * kTex * 4, 0);
    float half = (kTex - 1) * 0.5f;
    for (int y = 0; y < kTex; y++) {
        float ny = (y - half) / half;  // -1..+1
        for (int x = 0; x < kTex; x++) {
            float nx = (x - half) / half;
            // Subtle edge-only squircle rim catchlight (zero wash over the icon center).
            float sq = std::pow(std::pow(std::fabs(nx), 4.4f) + std::pow(std::fabs(ny), 4.4f),
                                1.0f / 4.4f);
            if (sq <= 0.78f || sq >= 0.985f) continue;
            float inner = std::clamp((sq - 0.78f) / 0.12f, 0.0f, 1.0f);
            float outer = std::clamp((0.985f - sq) / 0.055f, 0.0f, 1.0f);
            float ring = inner * inner * outer * outer * (3.0f - 2.0f * outer);
            float topLight = std::clamp(0.68f - (nx * 0.28f + ny * 0.72f) * 0.42f, 0.22f, 1.0f);
            float a = ring * topLight * 0.85f;
            size_t idx = ((size_t)y * kTex + (size_t)x) * 4;
            BYTE v = (BYTE)std::lround(255.0f * std::clamp(a, 0.0f, 1.0f));
            px[idx + 0] = v;
            px[idx + 1] = v;
            px[idx + 2] = v;
            px[idx + 3] = v;
        }
    }
    return BitmapFromPixels(kTex, kTex, px);
}

Color ResolveIconHaloColor(Plate const& p) {
    auto& s = g_settings;
    if (s.iconHaloColorMode == 0) return ResolveHoverGlowColor(p);  // Sync with Dock Glow
    if (s.iconHaloColorMode == 3) {
        return Color{255, s.iconHaloColor[0], s.iconHaloColor[1], s.iconHaloColor[2]};
    }
    if (s.iconHaloColorMode == 2) return DockBadgeAccentColor(p.isLight);
    return p.isLight ? Color{255, 255, 255, 255} : Color{255, 236, 244, 255};
}

void ReleaseIconGlowVisual(Plate& p) {
    Try([&] {
        if (p.iconGlowSurface) p.iconGlowSurface.SourceVisual(nullptr);
        if (p.iconGlowHost) wuxh::ElementCompositionPreview::SetElementChildVisual(p.iconGlowHost, nullptr);
    });
    p.iconGlowSprite = nullptr;
    p.iconGlowSurface = nullptr;
    p.iconGlowMask = nullptr;
    p.iconGlowShadow = nullptr;
    p.iconGlowSourceEl = nullptr;
    p.iconGlowCacheBtn = nullptr;
    p.iconGlowCacheEl = nullptr;
    p.iconGlowCacheScale = 1.0f;
}

void ApplyPlateIconGlowBrushes(Plate& p) {
    if (p.iconGlowShadow) {
        Try([&] { p.iconGlowShadow.Color(ResolveIconHaloColor(p)); });
    }
    if (p.iconHighlightImage && !p.iconHighlightBrushReady) {
        p.iconHighlightImage.Source(MakeIconHighlightBitmap());
        p.iconHighlightBrushReady = true;
    }
}

// The squircle at the dock's current width.
void ShapePlate(Plate& p) {
    float w = p.width > 0 ? p.width : p.baseWidth;
    ShapeSurface(p.surface, EffectiveDockLook(), w, g_size.dockHeight, g_size.dockRadius,
                 g_settings.glowSize * g_size.icon / kDefaultIconSize);
}

bool SystemIsLight(wux::FrameworkElement const& el) {
    return el && el.ActualTheme() == wux::ElementTheme::Light;
}

// Frosted glass. Dividers and dots are dark on a light dock, light on a dark one.
// With Cap Per-Pixel Brightness on, what shows through is held no brighter than
// the limit, whatever the dock's color.
void ApplyPlateLook(Plate& p) {
    Look look = EffectiveDockLook();
    bool light;
    Color fill = LookFill(look, SystemIsLight(p.panel.get()), light);
    BgImageSpec dockImg = EffectiveDockBgImage();
    if (dockImg.Active() && (dockImg.solid || dockImg.opacity >= 45)) {
        float asp = (p.baseWidth > 32.0f && g_size.dockHeight > 16.0f)
                        ? (p.baseWidth / g_size.dockHeight)
                        : 8.5f;
        bool imgLight = light;
        if (SampleBgImageIsLight(dockImg, asp, imgLight)) light = imgLight;
    }
    Color mark = MarkColor(fill, light);
    Color divider = mark;
    divider.A = (uint8_t)std::lround(mark.A * kDividerOpacity);
    if (g_settings.dividerColor == DividerColor::Light) {
        divider = MarkColor(fill, false);
        divider.A = (uint8_t)std::lround(kMarkAlphaOnLight * kDividerOpacity);
    } else if (g_settings.dividerColor == DividerColor::Dark) {
        divider = MarkColor(fill, true);
        divider.A = (uint8_t)std::lround(kMarkAlphaOnLight * kDividerOpacity);
    } else if (g_settings.dividerColor == DividerColor::Custom) {
        auto [r, g, b] = g_settings.dividerCustomColor;
        divider = Color{255, r, g, b};
    }
    p.dividerColor = divider;
    if (p.divider) p.divider.Background(wuxm::SolidColorBrush(p.dividerColor));
    for (auto& d : p.dividers) {
        if (d.element) d.element.Background(wuxm::SolidColorBrush(p.dividerColor));
    }
    for (auto& d : p.rightDividers) {
        if (d.element) d.element.Background(wuxm::SolidColorBrush(p.dividerColor));
    }
    bool lightChanged = (p.isLight != light);
    p.isLight = light;
    p.dotColor = mark;
    bool wantDarkPack = !light;
    bool packThemeChanged = (g_activePackDark.exchange(wantDarkPack, std::memory_order_relaxed) != wantDarkPack);
    if (lightChanged || packThemeChanged) {
        for (auto& fs : p.folderStacks) fs.loaded = false;
        for (auto& lw : p.liveWidgets) lw.loaded = false;
    }
    if (packThemeChanged) {
        void RefreshThemedPackIcons();
        Try(RefreshThemedPackIcons, L"Themed icon pack swap");
    }
    ColorDots(p);
    ApplySurfaceLook(p.surface, look, fill, light,
                     ToneFor(EffectiveDockBrightnessLimit(), true), false, false,
                     &dockImg);  // always a ceiling
    Try([&] { ApplyPlateHoverGlowBrush(p); }, L"Hover glow");
    Try([&] { ApplyPlateIconGlowBrushes(p); }, L"Icon glow");
    ShapePlate(p);
}

// Lays `el` out from the panel's top-left corner, positioned by its margin.
void PlaceInPanel(wuxc::Panel const& panel, wux::FrameworkElement const& el) {
    el.HorizontalAlignment(wux::HorizontalAlignment::Left);
    el.VerticalAlignment(wux::VerticalAlignment::Top);
    el.Visibility(Visibility::Collapsed);
    if (panel.try_as<wuxc::Grid>()) {
        wuxc::Grid::SetRowSpan(el, 100);
        wuxc::Grid::SetColumnSpan(el, 100);
    }
}

// Adds `el` right after the icon row, so it's drawn above it, or right before
// it, so it's drawn beneath it (still above the plate).
bool InsertBesideRow(wuxc::Panel const& panel, wux::UIElement const& row,
                     wux::UIElement const& el, bool above = true) {
    uint32_t index = 0;
    if (!panel.Children().IndexOf(row, index)) return false;
    panel.Children().InsertAt(above ? index + 1 : index, el);
    return true;
}

wuxc::Border AddDivider(wuxc::Panel const& panel, wux::UIElement const& row) {
    wuxc::Border divider;
    PlaceInPanel(panel, divider);
    divider.IsHitTestVisible(false);
    divider.UseLayoutRounding(false);  // allows a fraction of a pixel
    divider.Width(kDividerWidth);
    float h = std::max(1.0f, g_size.dockHeight - 2 * DividerInset());
    divider.Height(h);
    divider.MaxHeight(h);
    return InsertBesideRow(panel, row, divider) ? divider : nullptr;
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/04_icons_fonts_trash.hpp
// Purpose: IconSwap, Icon Pack folder indexer & aliases, Start custom icon, MakeSquircleIcon & adaptive glass border, Custom Font Library, and Recycle Bin.
// <<< MODULE_HEADER_END
// =============================================================================
// APP ICONS
// =============================================================================
// File Explorer can show the user's own icon, and every app a squircle tile,
// as on a Mac. The taskbar reuses buttons and sets new icons, so
// a replacement follows along, keeping the taskbar's own icon to put back. Both
// are drawn bigger than their box, so their artwork matches other icons and
// their shadows spill past.

enum class IconLook { Stock, Finder, Pack, Squircle };

// What a bitmap loaded from, if it's a file or an address; empty otherwise.
std::wstring UriText(wuxm::ImageSource const& source) {
    auto bitmap = source ? source.try_as<wuxm::Imaging::BitmapImage>() : nullptr;
    auto uri = bitmap ? bitmap.UriSource() : nullptr;
    return uri ? std::wstring(uri.AbsoluteUri()) : std::wstring();
}

// Calls `changed` when the taskbar loads another icon into a bitmap it already
// has, as it can when an app's windows open or close, without setting it on
// the Image again: as it opens (decoded), or as its file or address changes.
class StockWatch {
public:
    StockWatch() = default;
    StockWatch(StockWatch const&) = delete;
    StockWatch& operator=(StockWatch const&) = delete;
    ~StockWatch() { Stop(); }

    void Watch(wuxm::ImageSource const& source, std::function<void(wf::IInspectable const&)> changed) {
        Stop();
        auto bitmap = source ? source.try_as<wuxm::Imaging::BitmapImage>() : nullptr;
        if (!bitmap) return;
        bitmap_ = winrt::make_weak(bitmap);
        opened_ = bitmap.ImageOpened(
            winrt::auto_revoke,
            [changed](wf::IInspectable const& sender, wux::RoutedEventArgs const&) {
                if (!g_unloading) changed(sender);
            });
        uriToken_ = bitmap.RegisterPropertyChangedCallback(
            wuxm::Imaging::BitmapImage::UriSourceProperty(),
            [changed](wux::DependencyObject const& sender, wux::DependencyProperty const&) {
                if (!g_unloading) changed(sender);
            });
    }

    void Stop() {
        opened_.revoke();
        if (uriToken_) {
            if (auto bitmap = bitmap_.get()) {
                try {
                    bitmap.UnregisterPropertyChangedCallback(
                        wuxm::Imaging::BitmapImage::UriSourceProperty(), uriToken_);
                } catch (...) {
                }
            }
        }
        uriToken_ = 0;
        bitmap_ = nullptr;
    }

private:
    winrt::weak_ref<wuxm::Imaging::BitmapImage> bitmap_;
    wuxm::Imaging::BitmapImage::ImageOpened_revoker opened_;
    int64_t uriToken_ = 0;
};

struct IconSwap {
    winrt::weak_ref<wuxc::Image> image;
    winrt::weak_ref<wux::FrameworkElement> button;
    IconLook look = IconLook::Stock;
    std::wstring packPath;             // matched file when look == IconLook::Pack
    wuxm::ImageSource stock{nullptr};  // the taskbar's latest
    wuxm::ImageSource shown{nullptr};  // what replaces it, once ready
    wuxm::ScaleTransform transform{nullptr};  // the mod's, while a replacement shows
    wf::IAsyncInfo render{nullptr};           // drawing the icon to make a tile from
    bool rendering = false;
    int generation = 0;  // up when a drawing in progress is of an icon since replaced
    bool retry = false;  // drawn again on the retry timer, at `retryAt`
    std::chrono::steady_clock::time_point retryAt{};
    int retries = 0;
    bool renderParent = false;  // drawing the icon alone was refused: what holds it is drawn
    std::wstring tileUri;       // what the taskbar's icon loaded from, as its tile was made
    std::wstring tileAppId;     // app identity the current tile was built for (stream-backed icons)
    StockWatch watch;           // the taskbar's icon, loading anew
};

[[clang::no_destroy]] std::list<IconSwap> g_iconSwaps;
[[clang::no_destroy]] std::optional<wuxm::ImageSource> g_finderIconSource;  // none if unreadable

// ---- Icon Pack Folder ----
// Indexes .png, .icns, .ico and .webp files in iconPackFolder once on settings
// load, then resolves dock apps in memory by alias, app name, exe name, or
// trimmed vendor/browser name without hitting disk on hover/update.

struct PackFileEntry {
    std::wstring path;
    int priority = 0;
};

std::mutex g_iconPackMutex;
std::unordered_map<std::wstring, PackFileEntry> g_iconPackExact;      // Light / primary pack
std::unordered_map<std::wstring, PackFileEntry> g_iconPackNorm;
std::unordered_map<std::wstring, PackFileEntry> g_iconPackDarkExact;  // Dark pack
std::unordered_map<std::wstring, PackFileEntry> g_iconPackDarkNorm;
std::unordered_map<std::wstring, std::wstring> g_iconPackAliasMap;
[[clang::no_destroy]] std::unordered_map<std::wstring, wuxm::ImageSource> g_iconPackSources;
std::atomic<bool> g_activePackDark = false;

bool ActiveIconPackIsDark() { return g_activePackDark.load(std::memory_order_relaxed); }

std::wstring AppName(wux::FrameworkElement const& button);
std::wstring ButtonAppId(wux::FrameworkElement const& button);

std::wstring LowerTrim(std::wstring_view text) {
    while (!text.empty() && iswspace(text.front())) text.remove_prefix(1);
    while (!text.empty() && iswspace(text.back())) text.remove_suffix(1);
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) out.push_back((wchar_t)towlower(c));
    return out;
}

std::wstring NormalizeIconKey(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) {
        if (iswalnum(c)) out.push_back((wchar_t)towlower(c));
    }
    return out;
}

int IconExtensionPriority(std::wstring_view ext) {
    if (ext == L".png") return 4;
    if (ext == L".icns") return 3;
    if (ext == L".ico") return 2;
    if (ext == L".webp") return 1;
    return 0;
}

std::wstring StripIconExtension(std::wstring_view text) {
    std::wstring lower = LowerTrim(text);
    for (std::wstring_view ext : {L".png", L".icns", L".ico", L".webp"}) {
        if (lower.size() > ext.size() &&
            lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
            return lower.substr(0, lower.size() - ext.size());
        }
    }
    return lower;
}

void IndexIconPack() {
    auto scanFolder = [](std::wstring const& folder,
                         std::unordered_map<std::wstring, PackFileEntry>& exact,
                         std::unordered_map<std::wstring, PackFileEntry>& norm) {
        if (folder.empty()) return;
        std::wstring pattern = folder + L"\\*";
        WIN32_FIND_DATAW fd{};
        HANDLE find = FindFirstFileW(pattern.c_str(), &fd);
        if (find == INVALID_HANDLE_VALUE) return;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring_view file(fd.cFileName);
            size_t dot = file.rfind(L'.');
            if (dot == std::wstring_view::npos || dot == 0) continue;
            std::wstring ext = LowerTrim(file.substr(dot));
            int prio = IconExtensionPriority(ext);
            if (prio == 0) continue;

            std::wstring fullPath = folder + L"\\" + std::wstring(file);
            std::wstring_view stem = file.substr(0, dot);
            std::wstring exactKey = LowerTrim(stem);
            std::wstring normKey = NormalizeIconKey(stem);

            auto insertBest = [&](auto& map, std::wstring const& key) {
                if (key.empty()) return;
                auto it = map.find(key);
                if (it == map.end() || prio > it->second.priority) {
                    map[key] = {fullPath, prio};
                }
            };
            insertBest(exact, exactKey);
            insertBest(norm, normKey);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
        Wh_Log(L"Icon pack indexed: %zu icons from %s", exact.size(), folder.c_str());
    };

    std::unordered_map<std::wstring, PackFileEntry> exact, norm, darkExact, darkNorm;
    std::unordered_map<std::wstring, std::wstring> aliases;
    scanFolder(g_settings.iconPackFolder, exact, norm);
    scanFolder(g_settings.iconPackFolderDark, darkExact, darkNorm);

    for (auto const& [k, v] : g_settings.iconPackAliases) {
        std::wstring nk = NormalizeIconKey(k);
        if (!nk.empty()) aliases[nk] = v;
    }

    std::lock_guard lock(g_iconPackMutex);
    g_iconPackExact.swap(exact);
    g_iconPackNorm.swap(norm);
    g_iconPackDarkExact.swap(darkExact);
    g_iconPackDarkNorm.swap(darkNorm);
    g_iconPackAliasMap.swap(aliases);
}

// Resolves `target` (direct file path or icon stem) preferring the requested theme's pack
// and automatically falling back to the other pack when only one pack is configured or an app is missing.
// Caller must hold g_iconPackMutex. themePref: -1 = active dock theme, 0 = light, 1 = dark.
std::wstring ResolvePackTargetLocked(std::wstring_view target, int themePref = -1) {
    while (!target.empty() && (iswspace(target.front()) || target.front() == L'"')) {
        target.remove_prefix(1);
    }
    while (!target.empty() && (iswspace(target.back()) || target.back() == L'"')) {
        target.remove_suffix(1);
    }
    if (target.empty()) return {};

    // Direct file path (e.g. AppName=D:\Icons\custom.ico in aliases).
    if (target.find(L'\\') != std::wstring_view::npos ||
        target.find(L'/') != std::wstring_view::npos ||
        target.find(L':') != std::wstring_view::npos) {
        std::wstring raw(target);
        std::wstring path(ExpandEnvironmentStringsW(raw.c_str(), nullptr, 0), L'\0');
        DWORD len = ExpandEnvironmentStringsW(raw.c_str(), path.data(), (DWORD)path.size());
        path = len && len <= path.size() ? path.substr(0, len - 1) : raw;
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) return path;
    }

    bool preferDark = (themePref == 1) ? true : (themePref == 0 ? false : ActiveIconPackIsDark());
    auto lookup = [](auto const& ex, auto const& nm, std::wstring const& stem,
                     std::wstring const& norm) -> std::wstring {
        if (auto it = ex.find(stem); it != ex.end()) return it->second.path;
        if (!norm.empty()) {
            if (auto it = nm.find(norm); it != nm.end()) return it->second.path;
        }
        return {};
    };

    std::wstring stem = StripIconExtension(target);
    std::wstring norm = NormalizeIconKey(stem);
    auto const& primaryEx = preferDark ? g_iconPackDarkExact : g_iconPackExact;
    auto const& primaryNm = preferDark ? g_iconPackDarkNorm  : g_iconPackNorm;
    auto const& fallbackEx = preferDark ? g_iconPackExact    : g_iconPackDarkExact;
    auto const& fallbackNm = preferDark ? g_iconPackNorm     : g_iconPackDarkNorm;

    if (auto p = lookup(primaryEx, primaryNm, stem, norm); !p.empty()) return p;
    return lookup(fallbackEx, fallbackNm, stem, norm);
}

std::wstring MatchSpecialPackIcon(std::initializer_list<PCWSTR> candidates, int themePref) {
    std::lock_guard lock(g_iconPackMutex);
    if (g_iconPackExact.empty() && g_iconPackDarkExact.empty() && g_iconPackAliasMap.empty()) return {};
    for (PCWSTR candidate : candidates) {
        if (!candidate || !*candidate) continue;
        std::wstring norm = NormalizeIconKey(candidate);
        if (!norm.empty()) {
            if (auto it = g_iconPackAliasMap.find(norm); it != g_iconPackAliasMap.end()) {
                if (auto resolved = ResolvePackTargetLocked(it->second, themePref); !resolved.empty()) {
                    return resolved;
                }
            }
        }
        if (auto resolved = ResolvePackTargetLocked(candidate, themePref); !resolved.empty()) {
            return resolved;
        }
    }
    return {};
}

std::wstring MatchIconPackPath(wux::FrameworkElement const& button) {
    std::lock_guard lock(g_iconPackMutex);
    if (g_iconPackExact.empty() && g_iconPackDarkExact.empty() && g_iconPackAliasMap.empty()) return {};

    auto tryCandidate = [&](std::wstring_view candidate) -> std::wstring {
        std::wstring norm = NormalizeIconKey(candidate);
        if (norm.empty()) return {};
        if (auto it = g_iconPackAliasMap.find(norm); it != g_iconPackAliasMap.end()) {
            if (auto resolved = ResolvePackTargetLocked(it->second, -1); !resolved.empty()) {
                return resolved;
            }
        }
        return ResolvePackTargetLocked(candidate, -1);
    };

    // 1. Display name (covers pinned, running, UWP, and browser PWA apps).
    std::wstring appName = AppName(button);
    if (!appName.empty()) {
        if (auto p = tryCandidate(appName); !p.empty()) return p;
    }

    // 2. Executable stem / AppUserModelID from AutomationId ("Appid: ...").
    std::wstring appId = ButtonAppId(button);
    if (!appId.empty()) {
        size_t slash = appId.find_last_of(L"\\/");
        if (slash != std::wstring::npos && slash + 1 < appId.size()) {
            std::wstring exe = appId.substr(slash + 1);
            std::wstring lowerExe = LowerTrim(exe);
            if (lowerExe.size() > 4 &&
                (lowerExe.compare(lowerExe.size() - 4, 4, L".exe") == 0 ||
                 lowerExe.compare(lowerExe.size() - 4, 4, L".lnk") == 0)) {
                exe.resize(exe.size() - 4);
            }
            if (auto p = tryCandidate(exe); !p.empty()) return p;
        }

        if (auto p = tryCandidate(appId); !p.empty()) return p;

        size_t bang = appId.rfind(L'!');
        if (bang != std::wstring::npos) {
            std::wstring afterBang = appId.substr(bang + 1);
            std::wstring normAfter = NormalizeIconKey(afterBang);
            if (!normAfter.empty() && normAfter != L"app" && normAfter != L"application" &&
                normAfter != L"main" && normAfter != L"desktop") {
                if (auto p = tryCandidate(afterBang); !p.empty()) return p;
            }
            std::wstring pkg = appId.substr(0, bang);
            size_t under = pkg.rfind(L'_');
            if (under != std::wstring::npos) pkg.resize(under);
            if (auto p = tryCandidate(pkg); !p.empty()) return p;
            size_t dot = pkg.rfind(L'.');
            if (dot != std::wstring::npos && dot + 1 < pkg.size()) {
                if (auto p = tryCandidate(pkg.substr(dot + 1)); !p.empty()) return p;
            }
        } else if (slash == std::wstring::npos) {
            size_t dot = appId.rfind(L'.');
            if (dot != std::wstring::npos && dot + 1 < appId.size()) {
                if (auto p = tryCandidate(appId.substr(dot + 1)); !p.empty()) return p;
            }
        }
    }

    // 3. Vendor/suffix-trimmed display name (e.g. "Google Chrome" -> "Chrome",
    // "Brave Browser" -> "Brave", "Windows Terminal" -> "Terminal").
    if (!appName.empty()) {
        std::wstring trimmed = LowerTrim(appName);
        std::wstring orig = trimmed;
        for (std::wstring_view prefix :
             {L"microsoft ", L"google ", L"mozilla ", L"adobe ", L"windows "}) {
            if (trimmed.size() > prefix.size() + 2 &&
                trimmed.compare(0, prefix.size(), prefix) == 0) {
                trimmed = LowerTrim(std::wstring_view(trimmed).substr(prefix.size()));
                break;
            }
        }
        if (trimmed != orig && trimmed.size() >= 3) {
            if (auto p = tryCandidate(trimmed); !p.empty()) return p;
        }
        std::wstring afterPrefix = trimmed;
        for (std::wstring_view suffix :
             {L" browser", L" desktop", L" app", L" preview", L" canary", L" beta"}) {
            if (trimmed.size() > suffix.size() + 2 &&
                trimmed.compare(trimmed.size() - suffix.size(), suffix.size(), suffix) == 0) {
                trimmed = LowerTrim(
                    std::wstring_view(trimmed).substr(0, trimmed.size() - suffix.size()));
                break;
            }
        }
        if (trimmed != afterPrefix && trimmed.size() >= 3) {
            if (auto p = tryCandidate(trimmed); !p.empty()) return p;
        }
    }

    return {};
}

struct IconPixels {
    int size = 0;
    std::vector<BYTE> pixels;  // premultiplied BGRA
    bool keepStock = false;    // transparent icon kept un-tiled when Tile Background is off
};

bool NormalizeIconPixels(std::vector<BYTE>& pixels, int& w, int& h, int targetSize);
void ApplyPackIconShapeAndBorder(std::vector<BYTE>& pixels, int w, int h, bool applyRoundness,
                                 bool applyBorder);
bool IsMismatchedCustomTileIcon(std::vector<BYTE> const& px, int w, int h);
IconPixels MakeSquircleIcon(std::vector<BYTE> source, int w, int h, int targetSize = 0);

// Shared loader for custom and Icon Pack images (File Explorer, Start, Recycle
// Bin, and app pack icons): optionally normalizes opaque artwork bounds
// proportionally to the dock's default face size, applies custom corner
// roundness, and draws the adaptive inner glass border before downscaling via WIC.
wuxm::ImageSource LoadCustomIconSource(std::wstring const& path, int px, bool applyBorder) {
    if (path.empty() || px <= 0) return nullptr;
    bool doNormalize = g_settings.autoNormalizeSize;
    bool doRound = g_settings.packRoundness != PackRoundness::Off;
    bool doBorder = applyBorder && g_settings.tileBorder != TileBorder::Off &&
                    g_settings.tileBorderStrength > 0;
    bool doMismatchWrap = g_settings.squircleIcons && g_settings.tileBackground;
    if (!doNormalize && !doRound && !doBorder && !doMismatchWrap) return LoadImageFile(path, px);

    int decodePx = std::max(256, px);
    int w = 0, h = 0;
    std::vector<BYTE> pixels;
    if (!LoadImagePixels(path, decodePx, w, h, pixels)) return nullptr;

    bool wrappedMismatched = false;
    if (g_settings.squircleIcons && g_settings.tileBackground && IsMismatchedCustomTileIcon(pixels, w, h)) {
        IconPixels sq = MakeSquircleIcon(pixels, w, h, std::max(px, 256));
        if (!sq.keepStock && sq.size > 0 && !sq.pixels.empty()) {
            pixels = std::move(sq.pixels);
            w = h = sq.size;
            wrappedMismatched = true;
        }
    }
    if (!wrappedMismatched) {
        if (doNormalize) NormalizeIconPixels(pixels, w, h, decodePx);
        if (doRound || doBorder) ApplyPackIconShapeAndBorder(pixels, w, h, doRound, doBorder);
    }

    if (std::max(w, h) > px) {
        double k = (double)px / std::max(w, h);
        int dstW = std::max(1, (int)std::lround(w * k));
        int dstH = std::max(1, (int)std::lround(h * k));
        std::vector<BYTE> scaled;
        if (ScalePixelsWIC(pixels, w, h, dstW, dstH, scaled)) {
            pixels = std::move(scaled);
            w = dstW;
            h = dstH;
        }
    }

    wuxm::ImageSource source{nullptr};
    Try([&] { source = BitmapFromPixels(w, h, pixels); }, L"Custom icon");
    return source;
}

wuxm::ImageSource PackIconSource(std::wstring const& path, wux::UIElement const& el) {
    if (path.empty()) return nullptr;
    auto it = g_iconPackSources.find(path);
    if (it != g_iconPackSources.end()) return it->second;
    int px = MagnifiedPixels(el, g_settings.iconPackScale);
    wuxm::ImageSource source = LoadCustomIconSource(path, px, g_settings.iconPackBorder);
    g_iconPackSources.emplace(path, source);
    return source;
}

IconLook LookFor(wux::FrameworkElement const& button, std::wstring* packPathOut = nullptr) {
    if (HasFinderIcon() && IsFileExplorer(button)) return IconLook::Finder;
    if (IsAppButton(button)) {
        if (auto path = MatchIconPackPath(button); !path.empty()) {
            if (packPathOut) *packPathOut = std::move(path);
            return IconLook::Pack;
        }
        if (g_settings.squircleIcons) return IconLook::Squircle;
    }
    return IconLook::Stock;
}

IconSwap* FindSwap(wux::FrameworkElement const& image) {
    for (auto& s : g_iconSwaps) {
        if (s.image.get() == image) return &s;
    }
    return nullptr;
}

// Loaded once. An unreadable custom image leaves Windows' own icon.
wuxm::ImageSource FinderIconSource(wux::UIElement const& el) {
    if (!g_finderIconSource) {
        auto& custom = g_settings.customFinder;
        auto const& p = ResolveCustomIconPath(custom, ActiveIconPackIsDark());
        g_finderIconSource = LoadCustomIconSource(
            p, MagnifiedPixels(el, custom.scale), g_settings.finderBorder);
    }
    return *g_finderIconSource;
}

// Bigger while a replacement shows; the taskbar's own icon keeps its size.
void ApplyIconScale(wux::FrameworkElement const& el) {
    IconSwap* s = FindSwap(el);
    if (!s) return;
    auto dp = wux::UIElement::RenderTransformProperty();
    bool replaced = s->shown && s->shown != s->stock && el.as<wuxc::Image>().Source() == s->shown;
    bool ours = s->transform && el.RenderTransform() == s->transform;
    if (!replaced) {
        if (ours) PutBack(el, dp);
        return;
    }
    float k = s->look == IconLook::Finder ? g_settings.customFinder.scale
              : s->look == IconLook::Pack ? g_settings.iconPackScale
                                          : kMacIconScale;
    float center = g_size.icon / 2;
    if (ours && s->transform.ScaleX() == k && s->transform.CenterX() == center) return;
    s->transform = wuxm::ScaleTransform();
    s->transform.ScaleX(k);
    s->transform.ScaleY(k);
    s->transform.CenterX(center);
    s->transform.CenterY(center);
    el.RenderTransform(s->transform);
}

extern bool g_dragging;
extern bool g_dragStarting;

void RequestSquircle(IconSwap& s, wuxc::Image const& image);
wuxm::ImageSource CachedSquircle(wuxm::ImageSource const& stock, std::wstring const& appId = {},
                                 bool allowAppId = false);
void NoteIconChange();
void OnStockChanged(wf::IInspectable const& sender);

// Only tiles are made from the taskbar's icon, so only they need to know when
// it changes in place.
void WatchStock(IconSwap& s) {
    if (s.look != IconLook::Squircle) return s.watch.Stop();
    s.watch.Watch(s.stock, [](wf::IInspectable const& sender) {
        Try([&] { OnStockChanged(sender); }, L"Squircle icon");
    });
}

void ShowSwap(IconSwap& s, wuxc::Image const& image) {
    auto source = s.shown ? s.shown : s.stock;
    if (source && image.Source() != source) image.Source(source);
    ApplyIconSize(image);
    ApplyIconScale(image);
}

std::wstring SwapIdentityKey(wux::FrameworkElement const& button) {
    if (!button) return {};
    std::wstring id = ButtonAppId(button);
    if (!id.empty()) return id;
    return AppName(button);
}

void UpdateSwap(IconSwap& s, wuxc::Image const& image) {
    if (s.look == IconLook::Finder) s.shown = FinderIconSource(image);
    if (s.look == IconLook::Pack && !s.shown) s.shown = PackIconSource(s.packPath, image);
    if (s.look == IconLook::Squircle && !s.shown) {
        auto button = s.button.get();
        std::wstring appId = SwapIdentityKey(button);
        std::wstring stockUri = UriText(s.stock);
        s.shown = CachedSquircle(s.stock, appId, g_dragging || g_dragStarting || stockUri.empty());
        if (s.shown) {
            s.tileUri = std::move(stockUri);
            s.tileAppId = std::move(appId);
        }
    }
    ShowSwap(s, image);
    if (s.look == IconLook::Squircle && !s.shown) RequestSquircle(s, image);
}

// The taskbar set an icon: kept to put back, and replaced again.
void OnIconSourceChanged(wux::FrameworkElement const& el) {
    if (g_unloading) return;
    IconSwap* s = FindSwap(el);
    if (!s) return;
    auto image = el.as<wuxc::Image>();
    auto source = image.Source();
    if (source == s->shown) return;
    auto dp = wuxc::Image::SourceProperty();
    auto button = s->button.get();
    std::wstring appId = SwapIdentityKey(button);
    if (!source && s->shown) {
        // Explorer can briefly clear Image.Source when progress/visual states finish;
        // keep the current icon visible instead of flashing blank.
        if (s->look == IconLook::Finder || s->look == IconLook::Pack ||
            (s->look == IconLook::Squircle && (appId.empty() || appId == s->tileAppId))) {
            ShowSwap(*s, image);
            return;
        }
    }
    if ((g_dragging || g_dragStarting) && s->shown) {
        if (source) {
            s->stock = source;
            if (Override* o = FindOverride(el, dp)) o->original = image.ReadLocalValue(dp);
        }
        ShowSwap(*s, image);
        return;
    }
    if (source == s->stock) {
        if (s->shown) ShowSwap(*s, image);
        return;
    }
    NoteIconChange();
    if (Override* o = FindOverride(el, dp)) o->original = image.ReadLocalValue(dp);
    s->stock = source;
    std::wstring packPath;
    IconLook newLook = button ? LookFor(button, &packPath) : IconLook::Stock;
    // Keep the already-loaded icon when the taskbar refreshes stock on a Finder/Pack
    // button, a Squircle with the same URI, or a stream-backed Win32 icon (empty URI)
    // for the exact same app (e.g. PowerShell when a progress bar finishes).
    bool sameCustom = s->shown && s->look == newLook &&
                      ((newLook == IconLook::Finder) ||
                       (newLook == IconLook::Pack && s->packPath == packPath));
    std::wstring newUri = UriText(source);
    bool sameSquircleUri = s->shown && s->look == IconLook::Squircle &&
                           newLook == IconLook::Squircle && !newUri.empty() &&
                           newUri == s->tileUri;
    bool sameStreamApp = s->shown && s->look == IconLook::Squircle &&
                         newLook == IconLook::Squircle && newUri.empty() &&
                         !appId.empty() && appId == s->tileAppId;
    s->look = newLook;
    s->packPath = std::move(packPath);
    if (!sameCustom && !sameSquircleUri && !sameStreamApp) {
        s->shown = nullptr;
        s->tileAppId.clear();
        s->retries = 0;
        s->renderParent = false;
    }
    WatchStock(*s);
    UpdateSwap(*s, image);
}

void UpdateAppIcon(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    auto image = el.try_as<wuxc::Image>();
    if (!image) return;
    auto dp = wuxc::Image::SourceProperty();
    IconSwap* s = FindSwap(el);
    if ((g_dragging || g_dragStarting) && s && s->shown) {
        ShowSwap(*s, image);
        return;
    }
    std::wstring packPath;
    IconLook look = LookFor(button, &packPath);

    if (look == IconLook::Stock) {
        if (!s) return;
        g_iconSwaps.remove_if([&](IconSwap const& swap) { return &swap == s; });
        Release(el, dp);
        Release(el, wux::UIElement::RenderTransformProperty());
        ApplyIconSize(el);
        return;
    }
    if (!s) {
        // A binding couldn't be put back once replaced.
        auto original = image.ReadLocalValue(dp);
        if (original && original.try_as<wux::Data::BindingExpression>()) return;
        s = &g_iconSwaps.emplace_back();
        s->image = winrt::make_weak(image);
        s->stock = image.Source();
        NoteIconChange();
        Track(el, dp, OnIconSourceChanged);
        Track(el, wux::UIElement::RenderTransformProperty(), ApplyIconScale);
    }
    s->button = winrt::make_weak(button);
    if (s->look != look || (look == IconLook::Pack && s->packPath != packPath)) {
        s->look = look;
        s->packPath = std::move(packPath);
        s->shown = nullptr;
        s->tileAppId.clear();
        s->retries = 0;
        s->renderParent = false;
        WatchStock(*s);
    }
    UpdateSwap(*s, image);
}

// ---- Start ----
// In the dock without "Hide Windows Start Button", it can show the user's own
// icon. Windows' is an animation, not an image: it's made transparent, and the
// user's image goes over it in an Image of the mod's own. That's added as the
// plates are measured, as the taskbar doesn't like its tree changing while it
// updates a button.

struct StartIcon {
    winrt::weak_ref<wux::FrameworkElement> stock;  // AnimatedVisualPlayer#Icon
    winrt::weak_ref<wuxc::Panel> panel;            // where the image is
    wuxc::Grid host{nullptr};                      // press zoom-in/out animation wrapper
    wuxc::Image image{nullptr};
    PressAnimation press;
};

[[clang::no_destroy]] std::optional<std::list<StartIcon>> g_startIcons{std::in_place};
[[clang::no_destroy]] std::optional<wuxm::ImageSource> g_startIconSource;  // none if unreadable
[[clang::no_destroy]] std::optional<wuxm::ImageSource> g_movableStartIcon;

void ApplyTransparent(wux::FrameworkElement const& el) {
    if (el.Opacity() != 0) el.Opacity(0);
}

// Windows' Start icon in `button`. Nothing on a layout it doesn't know: hiding
// the wrong element could leave Start unusable.
wux::FrameworkElement FindStockStartIcon(wux::FrameworkElement const& button) {
    wux::FrameworkElement found{nullptr};
    ForEachDescendant(button, 8, [&](wux::FrameworkElement const& el) {
        if (found) return false;
        if (el.Name() == L"Icon" &&
            std::wstring_view(winrt::get_class_name(el)).find(L"AnimatedVisualPlayer") !=
                std::wstring_view::npos) {
            found = el;
            return false;
        }
        return true;
    });
    return found;
}

wuxm::ImageSource MakeDefaultStartLogoBitmap(int px);

void AddStartIcon(wux::FrameworkElement const& button) {
    auto stock = FindStockStartIcon(button);
    if (!stock) return;
    for (auto& s : *g_startIcons) {
        if (s.stock.get() == stock) return;
    }
    // The first panel above it, and its child that holds it.
    wux::DependencyObject child = stock;
    wuxc::Panel panel{nullptr};
    while (child && child != button) {
        auto parent = wuxm::VisualTreeHelper::GetParent(child);
        if (!parent || parent == button) return;
        panel = parent.try_as<wuxc::Panel>();
        if (panel) break;
        child = parent;
    }
    // Only over it in a grid; in another panel, the image would sit beside it.
    uint32_t index;
    auto holder = child.try_as<wux::FrameworkElement>();
    auto grid = panel ? panel.try_as<wuxc::Grid>() : nullptr;
    if (!grid || !holder || !panel.Children().IndexOf(holder, index)) return;

    auto& custom = g_settings.customStart;
    bool useCustomStart = HasStartIcon();
    float startScale = useCustomStart ? custom.scale : kMacIconScale;
    if (!g_startIconSource) {
        if (useCustomStart) {
            auto const& p = ResolveCustomIconPath(custom, ActiveIconPackIsDark());
            g_startIconSource = LoadCustomIconSource(
                p, MagnifiedPixels(button, custom.scale), g_settings.startBorder);
        }
        if (!g_startIconSource || !*g_startIconSource) {
            g_startIconSource = MakeDefaultStartLogoBitmap(MagnifiedPixels(button, kMacIconScale));
            startScale = kMacIconScale;
        }
    } else if (!useCustomStart) {
        startScale = kMacIconScale;
    }
    if (!*g_startIconSource) return;  // unreadable: Windows' own stays

    wuxc::Grid host;
    host.Width(g_size.icon);
    host.Height(g_size.icon);
    host.HorizontalAlignment(wux::HorizontalAlignment::Center);
    host.VerticalAlignment(wux::VerticalAlignment::Center);
    host.IsHitTestVisible(false);

    wuxc::Image image;
    image.Source(*g_startIconSource);
    image.Stretch(wuxm::Stretch::Uniform);
    image.Width(g_size.icon);
    image.Height(g_size.icon);
    image.HorizontalAlignment(wux::HorizontalAlignment::Center);
    image.VerticalAlignment(wux::VerticalAlignment::Center);
    image.IsHitTestVisible(false);
    wuxm::ScaleTransform scale;
    scale.ScaleX(startScale);
    scale.ScaleY(startScale);
    image.RenderTransformOrigin({0.5, 0.5});
    image.RenderTransform(scale);
    host.Children().Append(image);

    wuxc::Grid::SetRow(host, wuxc::Grid::GetRow(holder));
    wuxc::Grid::SetColumn(host, wuxc::Grid::GetColumn(holder));
    wuxc::Grid::SetRowSpan(host, wuxc::Grid::GetRowSpan(holder));
    wuxc::Grid::SetColumnSpan(host, wuxc::Grid::GetColumnSpan(holder));
    panel.Children().InsertAt(index + 1, host);
    Track(stock, wux::UIElement::OpacityProperty(), ApplyTransparent);
    ApplyTransparent(stock);

    auto& added = g_startIcons->emplace_back();
    added.stock = winrt::make_weak(stock);
    added.panel = winrt::make_weak(panel);
    added.host = host;
    added.image = image;
    added.press.Attach(button, host, g_size.icon, g_size.icon);
}

// Windows' own logo fills its box and sits a little low and left in it, so
// beside macOS-style icons it looks too big and off center: it's shrunk and
// moved up and right.
constexpr float kStartLogoScale = 0.85f;
constexpr float kStartLogoRaise = 0.02f;  // of the icon size: 1px at Size 70
constexpr float kStartLogoShift = 0.02f;  // rightward, the same

void ApplyStartLogoFit(wux::FrameworkElement const& el) {
    float half = g_size.icon / 2, raise = -std::round(kStartLogoRaise * g_size.icon);
    float shift = std::round(kStartLogoShift * g_size.icon);
    auto have = el.RenderTransform().try_as<wuxm::CompositeTransform>();
    if (have && have.ScaleX() == kStartLogoScale && have.ScaleY() == kStartLogoScale &&
        have.CenterX() == half && have.CenterY() == half && have.TranslateX() == shift &&
        have.TranslateY() == raise) {
        return;
    }
    wuxm::CompositeTransform fit;
    fit.CenterX(half);
    fit.CenterY(half);
    fit.ScaleX(kStartLogoScale);
    fit.ScaleY(kStartLogoScale);
    fit.TranslateX(shift);
    fit.TranslateY(raise);
    el.RenderTransform(fit);
}

// `el` is an icon in `button`: fitted if it's Start's own logo, showing.
void UpdateStartLogo(wux::FrameworkElement const& el, wux::FrameworkElement const& button) {
    if (!IsStartButton(button) ||
        std::wstring_view(winrt::get_class_name(el)).find(L"AnimatedVisualPlayer") ==
            std::wstring_view::npos) {
        return;
    }
    auto dp = wux::UIElement::RenderTransformProperty();
    if (g_settings.hideStart || g_settings.allowMoveStartTrash || HasStartIcon()) {
        if (FindOverride(el, dp)) Release(el, dp);
        return;
    }
    Track(el, dp, ApplyStartLogoFit);
    ApplyStartLogoFit(el);
}

void RemoveStartIcons() {
    if (!g_startIcons) return;
    for (auto& s : *g_startIcons) {
        s.press.Detach();
        if (auto stock = s.stock.get()) {
            Try([&] { Release(stock, wux::UIElement::OpacityProperty()); });
        }
        auto panel = s.panel.get();
        uint32_t index;
        if (panel && s.host) Try([&] {
            if (panel.Children().IndexOf(s.host, index)) panel.Children().RemoveAt(index);
        });
    }
    g_startIcons->clear();
    g_startIconSource.reset();
    g_movableStartIcon.reset();
}

// While the plates are measured.
void EnsureStartIcons() {
    g_startIcons->remove_if([](StartIcon& s) {
        if (s.stock.get()) return false;
        s.press.Detach();
        return true;
    });
    if (g_settings.hideStart || g_settings.allowMoveStartTrash) return;
    for (auto& b : *g_buttons) {
        auto button = b.element.get();
        if (button && IsStartButton(button)) Try([&] { AddStartIcon(button); }, L"Start icon");
    }
}

