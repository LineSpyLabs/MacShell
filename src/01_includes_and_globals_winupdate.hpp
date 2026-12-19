
#include <windhawk_utils.h>

#include <commdlg.h>
#include <ole2.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <sddl.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <gdiplus.h>
#include <shcore.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <uiautomation.h>
#include <sapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <deque>
#include <functional>
#include <iterator>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <regex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <tuple>
#include <utility>
#include <vector>

#undef GetCurrentTime

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.Effects.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Data.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>

namespace wadt = winrt::Windows::ApplicationModel::DataTransfer;
namespace wf = winrt::Windows::Foundation;
namespace wss = winrt::Windows::Storage::Streams;
namespace wg = winrt::Windows::Graphics;
namespace wge = winrt::Windows::Graphics::Effects;
namespace wuc = winrt::Windows::UI::Composition;
namespace wux = winrt::Windows::UI::Xaml;
namespace wuxc = winrt::Windows::UI::Xaml::Controls;
namespace wuxh = winrt::Windows::UI::Xaml::Hosting;
namespace wuxi = winrt::Windows::UI::Xaml::Input;
namespace wuxm = winrt::Windows::UI::Xaml::Media;
namespace wuxs = winrt::Windows::UI::Xaml::Shapes;
namespace wgdx = winrt::Windows::Graphics::DirectX;

using winrt::Windows::UI::Color;
using wux::Visibility;

// >>> MODULE_HEADER_BEGIN
// Module:  src/01_settings_and_ini.hpp
// Purpose: Settings structs, INI persistence (%LOCALAPPDATA%\MacShell\settings.ini), defaults, legacy import, and Jump List sync.
// <<< MODULE_HEADER_END
// =============================================================================
// SETTINGS
// =============================================================================

enum class GlobalAppearance { LightGlass, DarkGlass, Auto, Dark, Light };
enum class Background { Light, Dark, System, Custom, None, Sync };
enum class Border { Mac, Standard, Custom, None };
enum class HotCornerAction {
    Off,
    TaskView,
    Start,
    ShowDesktop,
    QuickSettings,
    Notifications,
    LockScreen,
    DisplaySleep,
    MuteAudio,
    DockSettings,
    Spotlight,
    SiriAI,
    RegionSnip,
    Custom,
    SystemTray
};
enum class HoverGlowColorMode { Auto, Accent, Custom };
enum class Show { HotCorner, Hidden, Visible };  // the system tray
enum class TrayAnchor { BottomRight, BottomLeft, TopRight, TopLeft, Left, Right };
enum class FullDockBehavior { Hybrid, Overflow, Shrink };
enum class MagCurve { Bell, Sharp, Wave, Bounce };
enum class DockMonitorMode { All, PrimaryOnly, ActiveMonitor };
enum class LiveWidgetMode { Off, Clock, DigitalClock, Calendar, Stats, Weather, Spotlight, Siri, TrayApps, RegionSnip };
enum class WidgetPlacement { Right, Center, Left, CustomSlot };
enum class IconVariantMode { AutoContrast, AutoMatch, AlwaysLight, AlwaysDark };
enum class FolderStackView { Auto, Grid, List, Fan };
enum class FolderStackSort { Recent, Name, Type };
enum class FolderStackAnim { Spring, Unfold, Slide, None };
enum class FolderStackIconStyle { Pack, Windows };
enum class FolderStackDisplay { Folder, Stack, MiniGrid };
enum class StackNameMode { Always, Hover, Hidden, Sync };
enum class SpotlightMode { Compact = 0, Tahoe = 1, Launchpad = 2, Files = 3, Actions = 4, Clipboard = 5, Siri = 6, HoverBar = 7 };
enum class SpotlightAppsSort { Name = 0, Recent = 1, Frequent = 2, Category = 3 };
enum class SpotlightAnim { Tahoe, Slide, Rise, Fade, None };
enum class SiriProvider { Gemini = 0, OpenAI = 1, Claude = 2, Groq = 3, Perplexity = 4, DeepSeek = 5, OpenRouter = 6, Ollama = 7, Custom = 8 };
enum class SiriVoiceEngine { WindowsDictation = 0, GroqWhisperV3 = 1, GroqWhisper = 2, GeminiAudio = 3, OpenAITranscribe = 4, OpenAIWhisper = 5, CustomWhisper = 6 };
enum class AutoHide { Hybrid, Maximized, On, Off };
enum class GlowEdges { TopBottom, Sides, All };
// Behind squircle icons' shapes.
enum class TileColor { AlwaysLight, PreferLight, Auto, PreferDark, AlwaysDark, Custom, Sync, AutoContrast };
enum class TileBorder { Off, Mac, Accent };
enum class PackRoundness { Off, Square, All };
enum class Indicators { Dots, HybridDots, Windows, None };  // running apps
enum class BadgeStyle { RedDot, Pill, AccentDot, Windows, Off };
enum class ProgressStyle { Mac, Hybrid, Windows, Off };
enum class GlassStyle { Lens, Reflection, Stretch, Bevel, Dome, Wave, Off, Sync };  // how Liquid Glass bends the rim
enum class SwitcherCardStyle { Sync, Light, Dark, Custom, WindowsDefault };
enum class SwitcherCardBorder { Accent, Sync, Custom, WindowsDefault };
enum class SwitcherCardBorderStyle {
    LiquidGlass,
    AuroraPrism,
    NeonGlow,
    FloatingPill,
    SideRails,
    ProViewfinder,
    TitaniumChrome
};
enum class DividerColor { Auto, Light, Dark, Custom };
enum class HudStyle { Tahoe, Classic, IosVertical, IosHorizontal, RotaryDial, Win11Glass, WindowsDefault, None };
enum class HudPosition {
    TopRight,
    TopCenter,
    TopLeft,
    LeftCenter,
    RightCenter,
    BottomCenter,
    BottomRight,
    BottomLeft,
    Center
};
enum class HudMonitorMode { Cursor, Primary, ActiveWindow };
enum class HudBarStyle { Auto, Continuous, Segmented };
enum class HudBarColorMode { Auto, Accent, Custom };
enum class HudInkColorMode { Auto, Light, Dark, Custom };
enum class HudThemeMode { Sync, Dark, Light };
enum class HudAnimStyle {
    TactileSlide,
    LiquidPop,
    DynamicIsland,
    ElasticStretch,
    GlassUnfold,
    SmoothFade,
    None
};

struct HudStyleConfig {
    HudPosition position = HudPosition::BottomCenter;
    int width = 256;
    int height = 48;
    int roundness = 100;  // 0 = sharp square, 46 = Apple squircle, 100 = full capsule pill
    HudThemeMode theme = HudThemeMode::Sync;
};

constexpr float kMacIconScale = 1024.0f / 824;  // macOS icons fill 824 of 1024px, for shadows
constexpr size_t kMaxCustomDividers = 10;
constexpr size_t kDefaultFolderStackSlots = 4;
constexpr size_t kTrayAppsSlot = (size_t)-2;

inline std::wstring FolderSlotKey(PCWSTR base, size_t idx) {
    return (idx == 0) ? std::wstring(base) : (std::wstring(base) + std::to_wstring(idx + 1));
}

inline bool ParseFolderStackKey(std::wstring_view key, size_t& outSlot, std::wstring_view* outBase = nullptr) {
    static constexpr std::wstring_view kBases[] = {
        L"dockItems.folderStackSortOverride",
        L"dockItems.folderStackDarkIcon",
        L"dockItems.folderStackDisplay",
        L"dockItems.folderStackSortRev",
        L"dockItems.folderStackOrder",
        L"dockItems.folderStackItems",
        L"dockItems.folderStackPath",
        L"dockItems.folderStackName",
        L"dockItems.folderStackIcon",
        L"dockItems.folderStackView",
        L"dockItems.folderStackSort",
        L"dockItems.folderStackSlot",
        L"dockItems.folderStackPos",
    };
    for (auto base : kBases) {
        if (key.size() >= base.size() && key.compare(0, base.size(), base) == 0) {
            std::wstring_view rest = key.substr(base.size());
            if (rest.empty()) {
                outSlot = 0;
                if (outBase) *outBase = base;
                return true;
            }
            if (rest.size() > 4) return false;
            size_t num = 0;
            for (wchar_t ch : rest) {
                if (ch < L'0' || ch > L'9') return false;
                num = num * 10 + (size_t)(ch - L'0');
            }
            if (num >= 2 && num <= 512) {
                outSlot = num - 1;
                if (outBase) *outBase = base;
                return true;
            }
            return false;
        }
    }
    return false;
}

inline void PopulateFolderSlotDefaults(std::unordered_map<std::wstring, std::wstring>& m, size_t fi) {
    m[FolderSlotKey(L"dockItems.folderStackPath", fi)] = L"";
    m[FolderSlotKey(L"dockItems.folderStackItems", fi)] = L"";
    m[FolderSlotKey(L"dockItems.folderStackName", fi)] = L"";
    m[FolderSlotKey(L"dockItems.folderStackIcon", fi)] = L"";
    m[FolderSlotKey(L"dockItems.folderStackDarkIcon", fi)] = L"";
    m[FolderSlotKey(L"dockItems.folderStackPos", fi)] = L"right";
    m[FolderSlotKey(L"dockItems.folderStackSlot", fi)] = L"3";
    m[FolderSlotKey(L"dockItems.folderStackOrder", fi)] = std::to_wstring((int)fi);
    m[FolderSlotKey(L"dockItems.folderStackView", fi)] = L"auto";
    m[FolderSlotKey(L"dockItems.folderStackDisplay", fi)] = L"folder";
    m[FolderSlotKey(L"dockItems.folderStackSort", fi)] = L"newest";
    m[FolderSlotKey(L"dockItems.folderStackSortRev", fi)] = L"0";
    m[FolderSlotKey(L"dockItems.folderStackSortOverride", fi)] = L"0";
}

inline size_t ComputeRequiredFolderSlots(std::unordered_map<std::wstring, std::wstring> const& m) {
    size_t maxActive = 0;
    bool anyActive = false;
    size_t maxPresent = 0;
    for (auto const& kv : m) {
        size_t slot = 0;
        std::wstring_view base;
        if (!ParseFolderStackKey(kv.first, slot, &base)) continue;
        if (slot > maxPresent) maxPresent = slot;
        if ((base == L"dockItems.folderStackPath" || base == L"dockItems.folderStackItems") &&
            !kv.second.empty()) {
            if (!anyActive || slot > maxActive) maxActive = slot;
            anyActive = true;
        }
    }
    size_t need = anyActive ? (maxActive + 2) : kDefaultFolderStackSlots;
    return std::max({kDefaultFolderStackSlots, need, maxPresent + 1});
}
constexpr size_t kMaxLiveWidgets = 6;
struct LiveWidgetSlotCfg {
    LiveWidgetMode mode = LiveWidgetMode::Off;
    WidgetPlacement placement = WidgetPlacement::Right;
    int customSlot = 3;
    int order = 10;
    std::wstring customApp;
    bool operator==(LiveWidgetSlotCfg const&) const = default;
};

// The user's own Finder, Start or Trash icon. None while `path` is empty.
struct CustomIcon {
    std::wstring path, fullPath;          // Light / default image files
    std::wstring darkPath, darkFullPath;  // Optional Dark Mode image files
    float size = 1;               // the artwork, of the icon size
    float scale = 1;              // the image, of the icon size, margin included
    float fullSize = 1, fullScale = 1;  // the same for fullPath's image
};

// A background like the dock's: the dock's own, or the tray's.
struct Look {
    Background background;
    uint8_t color[3];        // for Custom
    int opacity;             // 0-100
    int blur;                // 0-100
    Border border;
    int borderOpacity;       // 0-100, for Standard and Custom
    int borderWidth;         // pixels, for Standard and Custom
    uint8_t borderColor[3];  // for Custom
};

struct GlassParams {
    GlassStyle style = GlassStyle::Off;
    float depth = 17.0f;
    float strength = 1.2f;
    int blur = 3;
};

enum class BgImageSource { Sync, Custom, None };

struct BgImageSpec {
    BgImageSource source = BgImageSource::Sync;
    std::wstring path;
    int opacity = 85;             // 0..100 (used in See-Through mode)
    int blur = 0;                 // 0..100 (blurs the image pixels themselves)
    int cropX = 500;              // 0..1000 normalized focal X (500 = center)
    int cropY = 500;              // 0..1000 normalized focal Y (500 = center)
    int cropZoom = 100;           // 100..400 (1.0x..4.0x)
    bool solid = false;           // false = See-Through, true = Solid (opaque crisp image)
    bool backdropBlur = true;     // frosted backdrop blur behind See-Through image
    int backdropBlurAmount = 16;  // 0..100 desktop blur strength behind See-Through image
    bool keepTint = true;         // layer light/dark/custom tint veil over See-Through image
    bool operator==(BgImageSpec const&) const = default;
    bool Active() const { return source != BgImageSource::None && !path.empty() && (solid || opacity > 0); }
    int EffectiveOpacity() const { return solid ? 100 : std::clamp(opacity, 0, 100); }
    bool KeepGlassOverlay() const { return !solid && keepTint; }
    bool WantBackdropBlur() const { return !solid && backdropBlur && backdropBlurAmount > 0; }
    float EffectiveBackdropBlur(int fallbackBlur = 16) const {
        if (!WantBackdropBlur()) return 0.0f;
        return (float)std::clamp(backdropBlurAmount >= 0 ? backdropBlurAmount : fallbackBlur, 0, 100);
    }
};

struct Settings {
    bool dockEnabled = true;
    int size;
    int paddingH, paddingV, spacing;
    int dockOffsetX, dockOffsetY;  // fine positioning offsets in DIPs
    float scale;  // magnification, 1.0-2.0
    int range;
    int animationMs;
    AutoHide autoHide;
    FullDockBehavior fullDockBehavior = FullDockBehavior::Hybrid;
    MagCurve magCurve = MagCurve::Bell;
    DockMonitorMode dockMonitorMode = DockMonitorMode::All;
    bool dockShowInScreenshots = true;
    GlobalAppearance globalAppearance = GlobalAppearance::LightGlass;
    bool powerSaverEnabled = false;
    std::wstring powerSaverTheme = L"auto";  // auto (match light/dark), dark, light
    int powerSaverThreshold = 20;            // low battery % (5..50)
    Look globalLook, dockLook, trayLook, switcherLook, previewLook, menuLook, stackLook, spotlightLook;
    Background tooltipBackground = Background::Light;
    int tooltipOpacity = 82;
    BgImageSpec allBgImage;
    BgImageSpec dockBgImage, trayBgImage, switcherBgImage, switcherCardBgImage, previewBgImage, menuBgImage, stackBgImage, spotlightBgImage, spotlightBarBgImage;
    BgImageSpec hudBgImage, hudBarBgImage, dialDiscBgImage, dialPipeBgImage, dialArcBgImage;
    BgImageSpec tooltipBgImage;
    bool tooltipShowInScreenshots = true;
    bool switcherShowInScreenshots = true;
    bool menuShowInScreenshots = true;
    bool trayMatchDock;
    bool switcherEnabled, previewStyleEnabled, taskViewBgEnabled, menuStyleEnabled;
    bool menuBlurWin32 = true;
    bool menuWin32AccentHover = true;
    SwitcherCardStyle switcherCardStyle = SwitcherCardStyle::Sync;
    uint8_t switcherCardColor[3] = {0x2A, 0x2C, 0x34};
    int switcherCardOpacity = 82;
    int switcherCardRoundness = 8;
    SwitcherCardBorder switcherCardBorder = SwitcherCardBorder::Accent;
    uint8_t switcherCardBorderColor[3] = {0x00, 0x78, 0xD4};
    bool switcherCardBorderColor2Custom = false;
    uint8_t switcherCardBorderColor2[3] = {0xBF, 0x5A, 0xF2};
    SwitcherCardBorderStyle switcherCardBorderStyle = SwitcherCardBorderStyle::LiquidGlass;
    int switcherCardBorderThickness = 3;
    bool dockChameleon = false;   // Wallpaper Chameleon Tint
    int dockChameleonStrength = 55;
    // Global Colored Glass Tint (syncs across Dock, Tray, Alt+Tab, Previews, Menus/Jump Lists, Tooltips, HUD, Stacks & Spotlight)
    bool dockGlassTint = false;
    uint8_t dockGlassTintColor[3] = {0x4A, 0x90, 0xE2};
    int dockGlassTintStrength = 40;
    // Spotlight, Apps Grid, AI Card, Voice Orb, Bubbles & Snip Toolbar Glass Controls
    int spotlightGlassEdge = 0;         // 0 = Sync, 1 = On, -1 = Off
    int spotlightTopCapMode = 0;        // 0 = Default (obsidian/pearl), 1 = Custom Color, 2 = Off (uniform glass)
    uint8_t spotlightTopCapColor[3] = {0x10, 0x16, 0x26};
    int spotlightTopCapOpacity = 86;    // 0..100
    bool spotlightGridTopCap = false;   // apply two-zone top shade to lower Apps/Browse panel
    int spotlightBlurTintMode = 0;      // 0 = Sync with Dock, 1 = Custom, 2 = Off
    uint8_t spotlightBlurTintColor[3] = {0x4A, 0x90, 0xE2};
    int spotlightBlurTintStrength = 35; // 5..100
    int siriOrbTopCapMode = 0;          // 0 = Sync with Spotlight, 1 = Custom, 2 = Off
    uint8_t siriOrbTopCapColor[3] = {0x10, 0x16, 0x26};
    int siriOrbTintMode = 0;            // 0 = Sync with Spotlight, 1 = Custom, 2 = Off
    uint8_t siriOrbTintColor[3] = {0x4A, 0x90, 0xE2};
    int siriUserBubbleMode = 0;         // 0 = Auto, 1 = Accent, 2 = Match Glass Tint, 3 = Custom
    uint8_t siriUserBubbleColor[3] = {0x3B, 0x82, 0xF6};
    bool siriAiBubbleCard = false;
    // Folder Stack Glass Controls
    int stackGlassEdge = 0;             // 0 = Sync, 1 = On, -1 = Off
    int stackTopCapMode = 0;            // 0 = Off (uniform), 1 = Sync with Spotlight, 2 = Custom
    uint8_t stackTopCapColor[3] = {0x10, 0x16, 0x26};
    int stackBlurTintMode = 0;          // 0 = Sync with Dock, 1 = Custom, 2 = Off
    uint8_t stackBlurTintColor[3] = {0x4A, 0x90, 0xE2};
    int stackBlurTintStrength = 35;     // 5..100
    // Volume HUD Transparent Glass Tint
    int hudTintMode = 0;                // 0 = Sync with Dock, 1 = Custom, 2 = Off
    uint8_t hudTintColor[3] = {0x4A, 0x90, 0xE2};
    int hudTintStrength = 40;           // 5..100
    int dockBrightnessLimit;      // percent; 100 for none (Cap Per-Pixel Brightness off)
    int trayBrightnessLimit;      // the same, for the tray (when custom)
    int switcherBrightnessLimit;  // for Alt+Tab & Task View (when custom)
    int previewBrightnessLimit;   // for Hover Previews (when custom)
    int menuBrightnessLimit;      // for Menus & Jump Lists (when custom)
    int stackBrightnessLimit;     // for Dock Folder Stack popups
    int spotlightBrightnessLimit; // for Spotlight & AI Assistant
    GlassStyle glassStyle;    // Liquid Glass (dock)
    float glassDepth;         // the bent rim, in pixels at 100% scaling
    float glassStrength;      // 1 for full strength
    int glassBlur;            // 0-100, like Look::blur, in its place
    int glassDispersion = 20; // 0-100 chromatic prism split around bent rim
    int glassVibrancy = 118;  // 100-160 backdrop saturation boost
    int glassGrain = 4;       // 0-20 subtle frosted micro-grain texture
    bool glassCaustic = true;        // interactive cursor rim specular caustic
    int glassCausticIntensity = 100; // 0-200% brightness of rim specular caustic
    bool glassRipple = false;        // subtle dock click glass refraction wave
    GlassParams switcherGlass, previewGlass, trayGlass;
    int trayPaddingX, trayPaddingY;  // horizontal/vertical tray pill padding
    int trayOffsetX, trayOffsetY;    // fine tray positioning offsets in DIPs
    int trayRoundness;               // 0 = sharp square .. 100 = full pill
    bool trayStyleOverflow;          // apply tray glass/Liquid Glass to ^ overflow popup
    bool trayHideTooltips = true;    // hide hover tooltip popups on System Tray & ^ overflow
    int trayHideDelayMs;             // auto-hide delay when Bottom-Right = System Tray
    int traySlideSpeedMs;            // slide-in animation duration in ms
    bool trayShadow;          // under the tray's text and icons
    bool trayShadowAuto;      // its color follows the text's
    uint8_t trayShadowColor[3];
    float trayShadowOpacity;  // 0-1
    float trayShadowBlur;     // pixels
    float trayShadowX, trayShadowY;
    bool hideStart;
    bool explorerFirst;
    bool recycleBin;
    bool allowMoveStartTrash = false;
    WidgetPlacement startPos = WidgetPlacement::Left;
    int startSlot = 1;
    int startOrder = -10;
    WidgetPlacement trashPos = WidgetPlacement::Right;
    int trashSlot = 1;
    int trashOrder = 900;
    bool highResIcons;
    bool tooltips;
    bool hideStartTooltip;
    bool hideJumpListHeaders;
    Indicators indicators;
    BadgeStyle badgeStyle;
    bool badgeStyleOverlays;
    ProgressStyle progressStyle;
    std::wstring uiAccentId;
    bool previews;
    bool dividerAfterLeft;    // after Start, Task View and File Explorer
    bool dividerBeforeTrash;
    std::vector<int> customDividers;  // after these icons, counted from 1; sorted
    bool squircleIcons;
    bool tileBackground;
    int iconRoundness;    // 0 = sharp square, 46 = macOS squircle, 100 = circle
    bool keepIconsStill;  // no bounce as apps open, close, minimize or are restored
    bool launchBounce = true;  // macOS spring hop on unopened pinned app click
    std::vector<std::wstring> folderStackPaths;      // unlimited pinned quick folder stacks
    std::vector<std::wstring> folderStackItems;      // '|' separated mixed folders & apps per stack
    std::vector<std::wstring> folderStackNames;      // optional custom display name per stack
    std::vector<FolderStackView> folderStackViews;
    std::vector<FolderStackDisplay> folderStackDisplays;
    std::vector<std::wstring> folderStackIcons;      // optional light/default custom icon per stack
    std::vector<std::wstring> folderStackDarkIcons;  // optional dark custom icon per stack
    std::vector<WidgetPlacement> folderStackPos;
    std::vector<int> folderStackSlot;
    std::vector<int> folderStackOrder;
    std::vector<FolderStackSort> folderStackSorts;
    std::vector<bool> folderStackSortRev;
    std::vector<bool> folderStackSortOverride;

    size_t FolderStackCount() const { return folderStackPaths.size(); }
    void EnsureFolderStackSlots(size_t count) {
        size_t old = folderStackPaths.size();
        if (count <= old) return;
        folderStackPaths.resize(count);
        folderStackItems.resize(count);
        folderStackNames.resize(count);
        folderStackViews.resize(count, FolderStackView::Auto);
        folderStackDisplays.resize(count, FolderStackDisplay::Folder);
        folderStackIcons.resize(count);
        folderStackDarkIcons.resize(count);
        folderStackPos.resize(count, WidgetPlacement::Right);
        folderStackSlot.resize(count, 3);
        folderStackOrder.resize(count, 0);
        for (size_t i = old; i < count; ++i) folderStackOrder[i] = (int)i;
        folderStackSorts.resize(count, FolderStackSort::Recent);
        folderStackSortRev.resize(count, false);
        folderStackSortOverride.resize(count, false);
    }
    FolderStackView trayAppsView = FolderStackView::Fan;
    StackNameMode trayAppsNamesMode = StackNameMode::Sync;
    bool trayAppsCustomIcons = true;
    FolderStackAnim folderStackAnim = FolderStackAnim::Spring;
    int folderStackAnimSpeed = 100;
    FolderStackIconStyle folderStackIconStyle = FolderStackIconStyle::Pack;
    StackNameMode folderStackNamesMode = StackNameMode::Always;
    bool folderStackHideNames = false;
    bool folderStackHideListTags = false;
    bool folderStackCloseOnDesktop = true;
    bool folderStackCustomSize = false;
    int folderStackWidth = 480;   // 260..860
    int folderStackHeight = 400;  // 180..680
    int folderStackOffsetX = 0;   // -400..400
    int folderStackOffsetY = 0;   // -200..300 (positive moves up away from magnified dock icons)
    std::unordered_map<std::wstring, std::wstring> folderStackItemIcons;
    std::unordered_map<std::wstring, std::wstring> folderStackItemNames;
    IconVariantMode folderVariant = IconVariantMode::AutoContrast;
    IconVariantMode widgetVariant = IconVariantMode::AutoContrast;
    bool widgetClock24h = false;
    std::wstring weatherCity;
    bool weatherFahrenheit = false;
    std::array<LiveWidgetSlotCfg, kMaxLiveWidgets> liveWidgets;
    TileColor tileColor;
    uint8_t tileCustomColor[3];
    TileBorder tileBorder;
    int tileBorderStrength;
    int tileGloss;
    int tileGlow;
    bool tileBorderOnFull;
    bool autoLoadSystemIcons;
    PackRoundness packRoundness;
    bool autoNormalizeSize;
    bool manualResize;
    CustomIcon customFinder, customStart, customTrash;
    bool finderBorder, startBorder, trashBorder;
    std::wstring iconPackFolder;
    std::wstring iconPackFolderDark;
    float iconPackSize = 1;
    float iconPackScale = 1;
    std::vector<std::pair<std::wstring, std::wstring>> iconPackAliases;
    bool iconPackBorder;
    HotCornerAction hotCorners[4];  // 0: Top-Left, 1: Top-Right, 2: Bottom-Left, 3: Bottom-Right
    std::wstring hotCornerCmds[4];
    int hotCornerDelayMs;
    Show tray;
    TrayAnchor trayAnchor = TrayAnchor::BottomRight;
    GlowEdges glowEdges;
    float glowSize;
    float glowOpacity;
    bool glowCustom;
    uint8_t glowColor[3];
    bool hoverGlowEnabled;
    HoverGlowColorMode hoverGlowColorMode;
    uint8_t hoverGlowColor[3];
    int hoverGlowIntensity;
    int hoverGlowSpread;
    bool iconHaloEnabled;
    int iconHaloColorMode;  // 0 = sync with dock glow, 1 = auto, 2 = accent, 3 = custom
    uint8_t iconHaloColor[3];
    int iconHaloIntensity;
    int iconHaloSpread;
    bool iconHighlightEnabled;
    int iconHighlightIntensity;
    bool dimUnhovered = false;
    int dimUnhoveredAmount = 35;
    uint8_t tooltipColor[3];
    DividerColor dividerColor;
    uint8_t dividerCustomColor[3];
    // Volume & Brightness Overlay
    bool hudEnabled;
    bool hudHideNativeOsd;
    bool hudShowInScreenshots;
    bool hudShowVolume;
    bool hudShowBrightness;
    bool hudShowMicMute;
    bool hudShowCapsLock;
    bool hudShowDesktop;
    bool hudDockScrollVolume;
    int hudScrollStep;
    bool hudInteractive;
    bool hudHideFullscreen;
    bool hudHideWithOtherPanels;
    bool hudSoundEnabled = false;
    std::wstring hudSoundStyle = L"appleBubble";
    std::wstring hudSoundCustom;
    int hudSoundVolume = 75;
    HudStyle hudStyle;
    HudAnimStyle hudAnimStyle = HudAnimStyle::TactileSlide;
    int hudAnimSpeed = 100;
    int hudGlideSpeed = 75;
    HudStyleConfig hudIosVert, hudIosHorz, hudTahoe, hudClassic, hudDial, hudWin11;
    HudPosition hudDesktopPosition;
    int hudOffsetX, hudOffsetY;
    uint8_t hudDialAccentColor[3];
    bool hudDialCircleCustom;
    uint8_t hudDialCircleColor[3];
    bool hudDialCircleBlur;
    int hudDialCircleOpacity;
    bool hudDialCircleBorder;
    HudMonitorMode hudMonitorMode;
    int hudScale;
    int hudTimeoutMs;
    bool hudShowPercent;
    HudBarStyle hudBarStyle;
    HudBarColorMode hudBarColorMode;
    uint8_t hudBarCustomColor[3];
    HudInkColorMode hudInkColorMode;
    uint8_t hudInkCustomColor[3];
    bool hudShowBorder;
    Look hudLook;
    int hudBrightnessLimit;
    GlassParams hudGlass;
    int hudGlassDispersionScale = 100;  // 0-200% multiplier on liquidGlass.dispersion for HUD
    // Fonts (Custom .ttf/.otf imports + per-area assignments)
    std::wstring fontCustom[3];
    std::wstring fontDial;
    std::wstring fontHud;
    std::wstring fontLabels;
    std::wstring fontUi;
    std::wstring fontSpotlight;
    std::wstring fontStacks;
    // Window Animations (Minimize, Restore, Maximize, Open & Close)
    bool animEnabled = true;
    std::wstring animStyle = L"modern";
    std::wstring animRestoreStyle = L"match";
    int animDurationMs = 450;
    bool animOpen = true;
    bool animMaximize = true;
    std::wstring animMaximizeStyle = L"silk";
    std::wstring animUnmaximizeStyle = L"match";
    int animMaximizeDurationMs = 260;
    bool animLaunch = true;
    std::wstring animLaunchStyle = L"match";
    int animLaunchDurationMs = 320;
    bool animClose = true;
    std::wstring animCloseStyle = L"match";
    int animCloseDurationMs = 380;
    std::wstring animMinimizePool;
    std::wstring animRestorePool;
    std::wstring animMaximizePool;
    std::wstring animUnmaximizePool;
    std::wstring animLaunchPool;
    std::wstring animClosePool;
    std::wstring animCloseDirection = L"up";
    int animEffectIntensity = 100;
    bool animHideAsClose = false;
    bool animMultiMonitor = false;
    bool animUnhideTaskbar = true;
    int animUnhideDurationMs = 450;
    bool animPunchyRestore = true;
    bool animDragWobble = false;
    int animTileCount = 35;
    std::wstring animExcludedPrograms;
    // Built-in macOS 26 Tahoe Spotlight & Launchpad
    bool spotlightEnabled = true;
    SpotlightMode spotlightMode = SpotlightMode::Tahoe;
    std::wstring spotlightHotkey = L"Alt+Space";
    bool spotlightWinKey = false;
    bool spotlightStartButton = false;
    HudMonitorMode spotlightMonitorMode = HudMonitorMode::Cursor;
    int spotlightBarWidth = 640;
    int spotlightBarHeight = 56;
    int spotlightCornerRadius = 22;
    SpotlightAnim spotlightAnim = SpotlightAnim::Tahoe;
    int spotlightAnimSpeed = 100;

    bool spotlightSearchFiles = true;
    bool spotlightClipboard = true;
    int spotlightClipboardMax = 30;
    bool spotlightOpenWindows = true;
    bool spotlightCalcAndUnits = true;
    std::wstring spotlightCurrencyTarget = L"INR";
    std::wstring spotlightDateFormat = L"dmy";      // "dmy" (DD/MM/YYYY) or "mdy" (MM/DD/YYYY)
    std::wstring spotlightCardStyle = L"glass";     // "glass" (translucent) or "obsidian" (dark)
    std::wstring spotlightClockRingMode = L"amber"; // "amber", "accent", or "custom"
    uint8_t spotlightClockRingColor[3] = {0xFF, 0x95, 0x00};
    bool spotlightClockSound = true;
    int spotlightClockSoundVolume = 85;      // 10..100% alert volume strength
    int spotlightClockRepeatCount = 2;       // 1..10 repeats per finished timer/alarm
    std::wstring spotlightTimerSoundStyle = L"reflection";
    std::wstring spotlightTimerCustomSound;
    std::wstring spotlightAlarmSoundStyle = L"marimba";
    std::wstring spotlightAlarmCustomSound;
    bool spotlightStopwatchSound = true;
    int spotlightStopwatchSoundVolume = 75;  // 10..100% stopwatch click volume strength
    std::wstring spotlightStopwatchPack = L"appleBamboo";
    std::wstring spotlightSwStartSound = L"bamboo";
    std::wstring spotlightSwPauseSound = L"thumbsDown";
    std::wstring spotlightSwLapSound = L"heart";
    std::wstring spotlightSwResetSound = L"mailSent";
    std::wstring spotlightQuickKeys;
    std::wstring spotlightHotkeyApps = L"Ctrl+1";
    std::wstring spotlightHotkeyFiles = L"Ctrl+2";
    std::wstring spotlightHotkeyActions = L"Ctrl+3";
    std::wstring spotlightHotkeyClipboard = L"Ctrl+4";
    bool spotlightGlobalTabHotkeys = false;
    std::wstring spotlightHotkeyDockHide;
    bool spotlightHideAppNames = false;
    bool spotlightHideShortcuts = false;
    bool spotlightHideBadges = false;
    bool spotlightCompactRows = false;  // false = Balanced 52 DIP (fixes subtitle bottom clip), true = Compact 44 DIP
    bool spotlightShowScrollbar = false; // false = Hidden with symmetric zero right gutter; true = Auto-hiding overlay scrollbar
    // Consolidated Floating Overlays, Capture Toolbar, Toasts & Timer Alert Cards Glass (NO Custom Image)
    int overlayGlassMode = 0;           // 0 = Sync with Spotlight, 1 = Liquid Glass, 2 = Clear Glass, 3 = Custom
    int overlayTintMode = 0;            // 0 = Sync, 1 = Custom, 2 = Off
    uint8_t overlayTintColor[3] = {0x4A, 0x90, 0xE2};
    int overlayTintStrength = 35;       // 5..100
    int overlayOpacity = 26;            // 0..100 (Custom)
    int overlayBlur = 22;               // 0..100 (Custom)
    bool overlayLiquidRim = true;
    // Spotlight Clipboard Drag & Drop Floating Preview (All 11 Locked Styles, NO Custom Image)
    std::wstring spotlightClipImgStyle = L"topCascade";   // topCascade | organicFan | cornerPeek | steppedDeck | miniGrid | peekStrip
    std::wstring spotlightClipTxtStyle = L"steppedCard";  // topCascade | organicFan | cornerPeek | steppedCard | unifiedGlass
    int spotlightClipDepth = 0;                           // 0 = Auto (2 Img/Text, 3 Mixed), 2, 3, 4
    std::wstring spotlightClipBadge = L"frostedPill";     // off | frostedPill | frostedCircle | accentCircle | minimalCircle
    bool spotlightClipBadgeBlurSync = true;
    int spotlightClipBadgeBlur = 28;                      // 0..100
    int spotlightClipGlassMode = 0;                       // 0 = Sync Spotlight, 1 = Sync Overlays, 2 = Liquid, 3 = Clear, 4 = Custom
    int spotlightClipTintMode = 0;                        // 0 = Sync, 1 = Custom, 2 = Off
    uint8_t spotlightClipTintColor[3] = {0x4A, 0x90, 0xE2};
    int spotlightClipTintStrength = 35;                   // 5..100
    int spotlightClipOpacity = 22;                        // 0..100
    int spotlightClipBlur = 24;                           // 0..100
    bool spotlightClipLiquidRim = true;
    bool spotlightClipKeepOpenOnPaste = false;            // Keep Clipboard menu open after pasting / dropping
    bool spotlightClipHoverShiftSelect = true;            // Start Shift multi-selection from hovered item
    int spotlightAppsCols = 0; // 0 = Auto, 5..8 = fixed columns
    bool spotlightCustomGridSize = false;
    int spotlightAppsWidth = 760;  // 480..1040
    int spotlightAppsHeight = 440; // 220..720
    int spotlightOrbSpeed = 65; // 25..200% for search/mini AI orb
    int siriOrbSpeed = 75;      // 25..200% for main AI orb
    SpotlightAppsSort spotlightAppsSort = SpotlightAppsSort::Name;
    std::wstring spotlightPinnedApps;
    std::wstring spotlightHiddenApps;
    std::wstring spotlightRenamedApps;
    std::wstring spotlightCustomCategories;
    bool spotlightShowInScreenshots = true;
    bool spotlightAllowDrag = true;
    bool spotlightKeepOpen = false;
    bool spotlightKeepOpenAi = true;
    bool spotlightKeepOpenSearch = true;
    bool spotlightKeepOpenTabs = true;
    int spotlightPosX = 0;
    int spotlightPosY = 0;
    int spotlightLiveBlur = 0;  // 0 = Off (Static), 1 = Balanced (~3.5 FPS), 2 = Seamless (60 FPS GPU)
    int spotlightHoverDelayMs = 90;
    bool spotlightHomeShowApps = true;
    bool spotlightHomeShowFiles = true;
    bool spotlightHomeShowActions = true;
    bool spotlightHomeShowClipboard = true;
    bool spotlightHomeShowAi = false;
    bool spotlightHomeShowSnip = false;
    bool spotlightHomeShowWindows = false;
    int spotlightLastAppCat = -1;
    // Built-in Apple Intelligence Siri Orb & Multi-AI Assistant
    bool siriEnabled = true;
    SiriProvider siriProvider = SiriProvider::Gemini;
    std::wstring siriCustomModel;
    std::wstring siriOllamaUrl = L"http://127.0.0.1:11434";
    std::wstring siriCustomUrl = L"http://127.0.0.1:1234/v1/chat/completions";
    std::wstring siriSystemPrompt;
    std::wstring siriHotkey = L"Ctrl+Shift+Space";
    std::wstring siriVoiceHotkey;
    std::wstring siriSnipHotkey = L"Ctrl+Shift+A";
    std::wstring siriSnipWebPreset = L"lens";
    std::wstring siriSnipCustomUrl;
    std::wstring siriSnipCustomLabel;
    std::wstring siriSnipCustomUrl2;
    std::wstring siriSnipCustomLabel2;
    bool siriSnipAutoPaste = false;
    int siriSnipAutoPasteDelayMs = 1600;
    std::wstring siriSnipHotkeyRegionAi;
    std::wstring siriSnipHotkeyRegionWeb;
    std::wstring siriSnipHotkeyRegionWeb2;
    std::wstring siriSnipHotkeyRegionOcr;
    std::wstring siriSnipHotkeyFullAi;
    std::wstring siriSnipHotkeyFullWeb;
    SiriVoiceEngine siriVoiceEngine = SiriVoiceEngine::WindowsDictation;
    std::wstring siriVoiceUrl = L"http://127.0.0.1:8080/inference";
    std::wstring siriVoiceModel = L"whisper-1";
    std::wstring siriVoiceLang = L"auto";
    std::wstring siriVoiceLangCustom;
    bool siriShowVoiceCaption = true;
    bool siriWebFallback = true;
    bool siriAnonymous = false;
    bool siriIncludeClipboard = false;
    bool siriIncludeWindow = false;
    bool siriEdgeShimmer = true;
    bool siriSpeakReplies = false;
} g_settings;

inline bool IsFolderStackSlotActive(size_t fi) {
    return fi != kTrayAppsSlot && fi < g_settings.FolderStackCount() &&
           (!g_settings.folderStackPaths[fi].empty() || !g_settings.folderStackItems[fi].empty());
}

std::vector<std::wstring> SplitPipeList(std::wstring const& raw) {
    std::vector<std::wstring> out;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t sep = raw.find(L'|', pos);
        if (sep == std::wstring::npos) sep = raw.size();
        std::wstring_view tok = std::wstring_view(raw).substr(pos, sep - pos);
        while (!tok.empty() && (iswspace(tok.front()) || tok.front() == L'"')) tok.remove_prefix(1);
        while (!tok.empty() && (iswspace(tok.back()) || tok.back() == L'"')) tok.remove_suffix(1);
        if (!tok.empty()) out.emplace_back(tok);
        pos = sep + 1;
    }
    return out;
}

std::wstring JoinPipeList(std::vector<std::wstring> const& items) {
    std::wstring out;
    for (auto const& it : items) {
        if (it.empty()) continue;
        if (!out.empty()) out += L'|';
        out += it;
    }
    return out;
}

std::wstring LowerCaseStr(std::wstring_view sv) {
    std::wstring out;
    out.reserve(sv.size());
    for (wchar_t ch : sv) out.push_back((wchar_t)towlower(ch));
    return out;
}

std::unordered_map<std::wstring, std::wstring> ParseStackItemIcons(std::wstring const& raw) {
    std::unordered_map<std::wstring, std::wstring> out;
    for (auto const& entry : SplitPipeList(raw)) {
        size_t eq = entry.find(L'=');
        if (eq == std::wstring::npos || eq == 0 || eq + 1 >= entry.size()) continue;
        std::wstring k = LowerCaseStr(entry.substr(0, eq));
        std::wstring v = entry.substr(eq + 1);
        if (!k.empty() && !v.empty()) out[std::move(k)] = std::move(v);
    }
    return out;
}

std::wstring FormatStackItemIcons(std::unordered_map<std::wstring, std::wstring> const& m) {
    std::vector<std::pair<std::wstring, std::wstring>> pairs(m.begin(), m.end());
    std::sort(pairs.begin(), pairs.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
    std::wstring out;
    for (auto const& [k, v] : pairs) {
        if (k.empty() || v.empty()) continue;
        if (!out.empty()) out += L'|';
        out += k + L'=' + v;
    }
    return out;
}

bool g_isShellHost = false;
bool g_isExplorer = false;
bool g_isAppFrameHost = false;
bool g_isAppProcess = false;

std::atomic<bool> g_powerSaverActive{false};
std::atomic<int> g_powerSaverOverride{-1};  // -1 = Auto battery/Energy Saver, 0 = manual OFF, 1 = manual ON
bool SystemUsesLightThemeReg();

inline bool ComputePowerSaverActive(bool enabled, int threshold) {
    int ov = g_powerSaverOverride.load(std::memory_order_relaxed);
    if (ov == 1) return true;
    if (ov == 0) return false;
    if (!enabled) return false;
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return false;
    if (sps.SystemStatusFlag == 1) return true;  // Windows Battery / Energy Saver active
    if (sps.ACLineStatus == 0 && sps.BatteryLifePercent != 255 &&
        (int)sps.BatteryLifePercent <= std::clamp(threshold, 5, 50)) {
        return true;
    }
    return false;
}

inline bool PollPowerSaverState() {
    bool next = ComputePowerSaverActive(g_settings.powerSaverEnabled, g_settings.powerSaverThreshold);
    bool prev = g_powerSaverActive.exchange(next, std::memory_order_relaxed);
    return next != prev;
}

GlobalAppearance EffectiveGlobalAppearance() {
    if (!g_powerSaverActive.load(std::memory_order_relaxed)) return g_settings.globalAppearance;
    if (g_settings.powerSaverTheme == L"dark") return GlobalAppearance::Dark;
    if (g_settings.powerSaverTheme == L"light") return GlobalAppearance::Light;
    switch (g_settings.globalAppearance) {
        case GlobalAppearance::DarkGlass:
        case GlobalAppearance::Dark:
            return GlobalAppearance::Dark;
        case GlobalAppearance::LightGlass:
        case GlobalAppearance::Light:
            return GlobalAppearance::Light;
        case GlobalAppearance::Auto:
        default:
            return SystemUsesLightThemeReg() ? GlobalAppearance::Light : GlobalAppearance::Dark;
    }
}

bool IsGlobalGlass() {
    GlobalAppearance eff = EffectiveGlobalAppearance();
    return eff == GlobalAppearance::LightGlass ||
           eff == GlobalAppearance::DarkGlass ||
           eff == GlobalAppearance::Auto;
}

GlassParams DockGlassParams() {
    if (g_powerSaverActive.load(std::memory_order_relaxed)) return {};
    GlassStyle st = (g_settings.glassStyle == GlassStyle::Sync) ? GlassStyle::Off : g_settings.glassStyle;
    return {st, g_settings.glassDepth, g_settings.glassStrength, g_settings.glassBlur};
}

GlassParams ResolveSurfaceGlass(GlassParams const& own, Background surfaceBg) {
    if (g_powerSaverActive.load(std::memory_order_relaxed)) return {};
    if (surfaceBg == Background::Sync && !IsGlobalGlass()) return {};
    if (own.style == GlassStyle::Sync) return DockGlassParams();
    return own;
}

GlassParams EffectiveSwitcherGlass() {
    return ResolveSurfaceGlass(g_settings.switcherGlass, g_settings.switcherLook.background);
}

GlassParams EffectivePreviewGlass() {
    return ResolveSurfaceGlass(g_settings.previewGlass, g_settings.previewLook.background);
}

GlassParams EffectiveTrayGlass() {
    return ResolveSurfaceGlass(g_settings.trayGlass, g_settings.trayLook.background);
}

Look ApplyGlassBlurToLook(Look look, GlassParams const& gp) {
    if (gp.style != GlassStyle::Off && gp.style != GlassStyle::Sync &&
        look.background != Background::None) {
        look.blur = gp.blur;
    }
    return look;
}

// The dock's active look, substituting Liquid Glass Blur whenever Liquid Glass is enabled
// so all synced surfaces (tray, Alt+Tab, Task View, previews, menus, Jump Lists) match 1:1.
BgImageSpec const& ResolveBgImageSlot(BgImageSpec const& own) {
    static const BgImageSpec kEmpty{BgImageSource::None};
    if (own.source == BgImageSource::None) return kEmpty;
    if (own.source == BgImageSource::Custom) return own.Active() ? own : kEmpty;
    return g_settings.allBgImage.Active() ? g_settings.allBgImage : kEmpty;
}

BgImageSpec const& EffectiveDockBgImage() {
    return ResolveBgImageSlot(g_settings.dockBgImage);
}

BgImageSpec const& EffectiveTrayBgImage() {
    return ResolveBgImageSlot(g_settings.trayBgImage);
}

BgImageSpec const& EffectiveSwitcherBgImage() {
    return ResolveBgImageSlot(g_settings.switcherBgImage);
}

BgImageSpec const& EffectiveSwitcherCardBgImage() {
    return ResolveBgImageSlot(g_settings.switcherCardBgImage);
}

BgImageSpec const& EffectivePreviewBgImage() {
    return ResolveBgImageSlot(g_settings.previewBgImage);
}

BgImageSpec const& EffectiveMenuBgImage() {
    if (g_isShellHost) return g_settings.menuBgImage;
    return ResolveBgImageSlot(g_settings.menuBgImage);
}

BgImageSpec const& EffectiveStackBgImage() {
    return ResolveBgImageSlot(g_settings.stackBgImage);
}

BgImageSpec const& EffectiveSpotlightBgImage() {
    return ResolveBgImageSlot(g_settings.spotlightBgImage);
}

BgImageSpec const& EffectiveSpotlightBarBgImage() {
    return ResolveBgImageSlot(g_settings.spotlightBarBgImage);
}

BgImageSpec const& EffectiveTooltipBgImage() {
    return ResolveBgImageSlot(g_settings.tooltipBgImage);
}

BgImageSpec const& EffectiveHudBgImage() {
    return ResolveBgImageSlot(g_settings.hudBgImage);
}

BgImageSpec const& EffectiveHudBarBgImage() {
    return ResolveBgImageSlot(g_settings.hudBarBgImage);
}

// Rotary Dial: Outer semi-circular pipe defaults to Sync (All-in-One); center disc & active arc default to None.
BgImageSpec const& EffectiveDialDiscBgImage() {
    return ResolveBgImageSlot(g_settings.dialDiscBgImage);
}

BgImageSpec const& EffectiveDialPipeBgImage() {
    return ResolveBgImageSlot(g_settings.dialPipeBgImage);
}

BgImageSpec const& EffectiveDialArcBgImage() {
    return ResolveBgImageSlot(g_settings.dialArcBgImage);
}

// Master Global Surface Look driven by Preferences -> Appearance (Light Glass / Dark Glass / Auto / Dark / Light).
Look GlobalLook(bool forFrostedOnly = false) {
    GlobalAppearance effApp = EffectiveGlobalAppearance();
    Look look = g_settings.globalLook;
    if (look.background == Background::Sync) {
        look.background = (effApp == GlobalAppearance::DarkGlass)
                              ? Background::Dark
                              : Background::Light;
    }
    switch (effApp) {
        case GlobalAppearance::Dark:
            look.background = Background::Dark;
            look.opacity = 78;
            look.blur = 0;
            break;
        case GlobalAppearance::Light:
            look.background = Background::Light;
            look.opacity = 80;
            look.blur = 0;
            break;
        case GlobalAppearance::Auto:
            look.background = Background::System;
            if (!forFrostedOnly) look = ApplyGlassBlurToLook(look, DockGlassParams());
            break;
        case GlobalAppearance::DarkGlass:
            if (look.background == Background::Light) look.background = Background::Dark;
            if (!forFrostedOnly) look = ApplyGlassBlurToLook(look, DockGlassParams());
            break;
        case GlobalAppearance::LightGlass:
        default:
            if (look.background == Background::Dark) look.background = Background::Light;
            if (!forFrostedOnly) look = ApplyGlassBlurToLook(look, DockGlassParams());
            break;
    }
    return look;
}

// Resolves any surface Look: Background::Sync inherits the Global theme & glass/solid mode,
// while keeping each surface's own Opacity, Blur, Contrast, and Border directly controllable!
Look ResolveSurfaceLook(Look own, GlassParams const& gp, bool forFrostedOnly = false,
                        bool keepOwnBlur = false) {
    if (g_powerSaverActive.load(std::memory_order_relaxed)) {
        Look gl = GlobalLook(forFrostedOnly);
        own.background = gl.background;
        own.opacity = gl.opacity;
        own.blur = 0;
        return own;
    }
    if (own.background == Background::Sync) {
        Look gl = GlobalLook(forFrostedOnly);
        own.background = gl.background;
        if (gl.background == Background::Custom) {
            for (int i = 0; i < 3; i++) own.color[i] = gl.color[i];
        }
        if (!IsGlobalGlass() && !keepOwnBlur) {
            own.opacity = gl.opacity;
            own.blur = 0;
            return own;
        }
    }
    return forFrostedOnly ? own : ApplyGlassBlurToLook(own, gp);
}

int ResolveSurfaceBrightness(Background bg, int ownLimit) {
    if (g_powerSaverActive.load(std::memory_order_relaxed)) return 100;
    if (bg == Background::Sync && !IsGlobalGlass()) return 100;
    return ownLimit;
}

void ApplyWallpaperChameleon(Look& look);
bool PollWallpaperChameleonChanged();

inline void ApplyColorTintToLook(Look& look, uint8_t const tintRgb[3], int strengthPct) {
    if (look.background == Background::None || strengthPct <= 0) return;
    bool sysLight = SystemUsesLightThemeReg();
    bool isLight = (look.background == Background::Light) ||
                   (look.background == Background::System && sysLight);
    uint8_t base[3]{};
    if (look.background == Background::Custom) {
        for (int i = 0; i < 3; ++i) base[i] = look.color[i];
        isLight = (0.299f * base[0] + 0.587f * base[1] + 0.114f * base[2]) > 140.0f;
    } else if (isLight) {
        base[0] = 208; base[1] = 208; base[2] = 212;
    } else {
        base[0] = 34; base[1] = 36; base[2] = 44;
    }
    float t = std::clamp(strengthPct / 100.0f, 0.05f, 1.0f) * 0.85f;
    for (int i = 0; i < 3; ++i) {
        float target = isLight ? (tintRgb[i] * 0.66f + 245.0f * 0.34f)
                               : (tintRgb[i] * 0.72f + 18.0f * 0.28f);
        look.color[i] = (uint8_t)std::clamp((int)std::lround(base[i] * (1.0f - t) + target * t), 0, 255);
    }
    look.background = Background::Custom;
}

inline bool ResolveGlobalGlassTint(uint8_t outRgb[3], int& outStrength) {
    if (!g_settings.dockGlassTint || g_powerSaverActive.load(std::memory_order_relaxed)) return false;
    outRgb[0] = g_settings.dockGlassTintColor[0];
    outRgb[1] = g_settings.dockGlassTintColor[1];
    outRgb[2] = g_settings.dockGlassTintColor[2];
    outStrength = std::clamp(g_settings.dockGlassTintStrength, 5, 100);
    return true;
}

inline bool ResolveSpotlightBlurTint(uint8_t outRgb[3], int& outStrength) {
    if (g_settings.spotlightBlurTintMode == 2) return false;
    if (g_settings.spotlightBlurTintMode == 1) {
        outRgb[0] = g_settings.spotlightBlurTintColor[0];
        outRgb[1] = g_settings.spotlightBlurTintColor[1];
        outRgb[2] = g_settings.spotlightBlurTintColor[2];
        outStrength = std::clamp(g_settings.spotlightBlurTintStrength, 5, 100);
        return true;
    }
    return ResolveGlobalGlassTint(outRgb, outStrength);
}

inline bool ResolveStackBlurTint(uint8_t outRgb[3], int& outStrength) {
    if (g_settings.stackBlurTintMode == 2) return false;
    if (g_settings.stackBlurTintMode == 1) {
        outRgb[0] = g_settings.stackBlurTintColor[0];
        outRgb[1] = g_settings.stackBlurTintColor[1];
        outRgb[2] = g_settings.stackBlurTintColor[2];
        outStrength = std::clamp(g_settings.stackBlurTintStrength, 5, 100);
        return true;
    }
    return ResolveGlobalGlassTint(outRgb, outStrength);
}

Look EffectiveDockLook() {
    Look l = ResolveSurfaceLook(g_settings.dockLook, DockGlassParams(), false);
    if (g_settings.dockChameleon) ApplyWallpaperChameleon(l);
    uint8_t tRgb[3]{}; int tStr = 0;
    if (ResolveGlobalGlassTint(tRgb, tStr)) ApplyColorTintToLook(l, tRgb, tStr);
    return l;
}

int EffectiveDockBrightnessLimit() {
    return ResolveSurfaceBrightness(g_settings.dockLook.background, g_settings.dockBrightnessLimit);
}

Look TrayLook() {
    Look l = ResolveSurfaceLook(g_settings.trayLook, EffectiveTrayGlass(), false);
    if (g_settings.trayLook.background == Background::Sync) {
        if (g_settings.dockChameleon) ApplyWallpaperChameleon(l);
        uint8_t tRgb[3]{}; int tStr = 0;
        if (ResolveGlobalGlassTint(tRgb, tStr)) ApplyColorTintToLook(l, tRgb, tStr);
    }
    return l;
}

int EffectiveTrayBrightnessLimit() {
    return ResolveSurfaceBrightness(g_settings.trayLook.background, g_settings.trayBrightnessLimit);
}

Look SwitcherLook() {
    Look l = ResolveSurfaceLook(g_settings.switcherLook, EffectiveSwitcherGlass(), false, true);
    if (g_settings.switcherLook.background == Background::Sync) {
        if (g_settings.dockChameleon) ApplyWallpaperChameleon(l);
        uint8_t tRgb[3]{}; int tStr = 0;
        if (ResolveGlobalGlassTint(tRgb, tStr)) ApplyColorTintToLook(l, tRgb, tStr);
    }
    return l;
}

int EffectiveSwitcherBrightnessLimit() {
    if (g_powerSaverActive.load(std::memory_order_relaxed)) return 100;
    return g_settings.switcherBrightnessLimit;
}

Look PreviewLook() {
    Look l = ResolveSurfaceLook(g_settings.previewLook, EffectivePreviewGlass(), false, true);
    if (g_settings.previewLook.background == Background::Sync) {
        if (g_settings.dockChameleon) ApplyWallpaperChameleon(l);
        uint8_t tRgb[3]{}; int tStr = 0;
        if (ResolveGlobalGlassTint(tRgb, tStr)) ApplyColorTintToLook(l, tRgb, tStr);
    }
    return l;
}

int EffectivePreviewBrightnessLimit() {
    if (g_powerSaverActive.load(std::memory_order_relaxed)) return 100;
    return g_settings.previewBrightnessLimit;
}

Look MenuLook() {
    Look l = ResolveSurfaceLook(g_settings.menuLook, {}, true, true);
    if (g_settings.menuLook.background == Background::Sync) {
        if (g_settings.dockChameleon) ApplyWallpaperChameleon(l);
        uint8_t tRgb[3]{}; int tStr = 0;
        if (ResolveGlobalGlassTint(tRgb, tStr)) ApplyColorTintToLook(l, tRgb, tStr);
    }
    return l;
}

int EffectiveMenuBrightnessLimit() {
    if (g_powerSaverActive.load(std::memory_order_relaxed)) return 100;
    return g_settings.menuBrightnessLimit;
}

Look StackLook() {
    Look l = ResolveSurfaceLook(g_settings.stackLook, {}, true, false);
    if (g_settings.dockChameleon && g_settings.stackLook.background == Background::Sync) {
        ApplyWallpaperChameleon(l);
    }
    return l;
}

int EffectiveStackBrightnessLimit() {
    return ResolveSurfaceBrightness(g_settings.stackLook.background, g_settings.stackBrightnessLimit);
}

Look SpotlightLook() {
    Look l = ResolveSurfaceLook(g_settings.spotlightLook, {}, true, false);
    if (g_settings.dockChameleon && g_settings.spotlightLook.background == Background::Sync) {
        ApplyWallpaperChameleon(l);
    }
    return l;
}

int EffectiveSpotlightBrightnessLimit() {
    return ResolveSurfaceBrightness(g_settings.spotlightLook.background, g_settings.spotlightBrightnessLimit);
}

GlassParams EffectiveHudGlass() {
    return ResolveSurfaceGlass(g_settings.hudGlass, g_settings.hudLook.background);
}

Look HudLook() {
    Look l = ResolveSurfaceLook(g_settings.hudLook, EffectiveHudGlass(), false);
    if (g_settings.dockChameleon && g_settings.hudLook.background == Background::Sync) {
        ApplyWallpaperChameleon(l);
    }
    if (g_settings.hudTintMode == 1) {
        ApplyColorTintToLook(l, g_settings.hudTintColor, g_settings.hudTintStrength);
    } else if (g_settings.hudTintMode == 0 && g_settings.hudLook.background == Background::Sync) {
        uint8_t tRgb[3]{}; int tStr = 0;
        if (ResolveGlobalGlassTint(tRgb, tStr)) ApplyColorTintToLook(l, tRgb, tStr);
    }
    return l;
}

int EffectiveHudBrightnessLimit() {
    return ResolveSurfaceBrightness(g_settings.hudLook.background, g_settings.hudBrightnessLimit);
}

bool HudPanelActive() {
    return g_settings.hudStyle != HudStyle::WindowsDefault &&
           g_settings.hudStyle != HudStyle::None;
}

bool HudSuppressNativeOsd() {
    if (g_settings.hudStyle == HudStyle::None) return true;
    if (g_settings.hudStyle == HudStyle::WindowsDefault) return false;
    return g_settings.hudHideNativeOsd;
}

bool HudThreadNeeded() {
    return HudPanelActive() || HudSuppressNativeOsd() || g_settings.hudDockScrollVolume ||
           g_settings.dockEnabled || g_settings.spotlightEnabled;
}

HudStyleConfig const& ActiveHudStyleCfg() {
    switch (g_settings.hudStyle) {
        case HudStyle::IosVertical: return g_settings.hudIosVert;
        case HudStyle::IosHorizontal: return g_settings.hudIosHorz;
        case HudStyle::Classic: return g_settings.hudClassic;
        case HudStyle::RotaryDial: return g_settings.hudDial;
        case HudStyle::Win11Glass: return g_settings.hudWin11;
        case HudStyle::Tahoe:
        default: return g_settings.hudTahoe;
    }
}

// Reads 6 hex digits ("#333333"), ignoring '#' and spaces.
bool ParseHexColor(std::wstring_view text, uint8_t rgb[3]) {
    std::wstring digits;
    for (wchar_t c : text) {
        if (c == L'#' || iswspace(c)) continue;
        if (!iswxdigit(c)) return false;
        digits.push_back(c);
    }
    if (digits.size() != 6) return false;
    for (int i = 0; i < 3; i++) {
        rgb[i] = (uint8_t)std::wcstoul(digits.substr(i * 2, 2).c_str(), nullptr, 16);
    }
    return true;
}

