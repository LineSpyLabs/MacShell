// ---- The system tray, on the main taskbar and the others ----

using SystemTray_GetFrameSize_t = double(WINAPI*)(void* pThis, int enumTaskbarSize);
SystemTray_GetFrameSize_t SystemTrayController_GetFrameSize_Original;
SystemTray_GetFrameSize_t SystemTraySecondaryController_GetFrameSize_Original;

template <auto& Original>
double WINAPI SystemTray_GetFrameSize_Hook(void* pThis, int enumTaskbarSize) {
    return OverrideHeight(enumTaskbarSize) ? g_taskbarHeight : Original(pThis, enumTaskbarSize);
}

// While the tray resizes itself, its frame gets the taskbar's height.
VoidMethod_t SystemTrayController_UpdateFrameSize_Address;  // hooked by address, below
VoidMethod_t SystemTrayController_UpdateFrameSize_Original;
VoidMethod_t SystemTraySecondaryController_UpdateFrameSize_Original;

template <auto& Original>
void WINAPI SystemTray_UpdateFrameSize_Hook(void* pThis) {
    g_inTrayUpdateFrameSize = true;
    Original(pThis);
    g_inTrayUpdateFrameSize = false;
    g_trayResized = true;
}

// The main tray skips resizing when the height is the one it last set, and
// would keep the dock's when the mod unloads. That's forgotten first, so any new
// height applies. Found in the function's code (as in "Taskbar height and icon
// size"): on x64, ucomisd xmmN, [reg + offset], then jp, then je or jne; on
// ARM64, ldr dN, [xN, #offset], then fcmp, then b.eq.
LONG TrayLastHeightOffset() {
    static LONG offset = [] {
#if defined(_M_X64)
        auto start = (BYTE const*)SystemTrayController_UpdateFrameSize_Address;
        for (auto p = start; start && p != start + 0x400; p++) {
            if (p[0] == 0x66 && p[1] == 0x0F && p[2] == 0x2E && (p[3] & 0xC0) == 0x80 &&
                p[8] == 0x7A &&
                (p[10] == 0x74 || p[10] == 0x75 ||
                 (p[10] == 0x0F && (p[11] == 0x84 || p[11] == 0x85)))) {
                LONG found = *(LONG const*)(p + 4);
                Wh_Log(L"Tray height offset: 0x%X", found);
                return found > 0 && found <= 0xFFFF ? found : 0L;
            }
        }
#elif defined(_M_ARM64)
        std::regex load(R"(ldr\s+d\d+, \[x\d+, #0x([0-9a-f]+)\])");
        std::regex compare(R"(fcmp\s+d\d+, d\d+)");
        std::regex branch(R"(b\.eq\s+0x[0-9a-f]+)");
        auto start = (DWORD const*)SystemTrayController_UpdateFrameSize_Address;
        for (auto p = start; start && p != start + 0x100; p++) {
            WH_DISASM_RESULT r[3];
            if (!Wh_Disasm((void*)p, &r[0]) || !strcmp(r[0].text, "ret")) break;
            std::cmatch match;
            if (std::regex_match(r[0].text, match, load) && Wh_Disasm((void*)(p + 1), &r[1]) &&
                std::regex_match(r[1].text, compare) && Wh_Disasm((void*)(p + 2), &r[2]) &&
                std::regex_match(r[2].text, branch)) {
                LONG found = std::stol(match[1], nullptr, 16);
                Wh_Log(L"Tray height offset: 0x%X", found);
                return found > 0 && found <= 0xFFFF ? found : 0L;
            }
        }
#else
#error "Unsupported architecture"
#endif
        Wh_Log(L"Tray height offset not found");
        return 0L;
    }();
    return offset;
}

void WINAPI SystemTrayController_UpdateFrameSize_Hook(void* pThis) {
    if (LONG offset = TrayLastHeightOffset()) *(double*)((BYTE*)pThis + offset) = 0;
    SystemTray_UpdateFrameSize_Hook<SystemTrayController_UpdateFrameSize_Original>(pThis);
}

void HookTrayUpdateFrameSize() {
    if (!SystemTrayController_UpdateFrameSize_Address || SystemTrayController_UpdateFrameSize_Original) {
        return;
    }
    TrayLastHeightOffset();  // found up front
    WindhawkUtils::SetFunctionHook(SystemTrayController_UpdateFrameSize_Address,
                                   SystemTrayController_UpdateFrameSize_Hook,
                                   &SystemTrayController_UpdateFrameSize_Original);
}

SetDouble_t SystemTrayFrame_Height_Original;
void WINAPI SystemTrayFrame_Height_Hook(void* pThis, double value) {
    if (g_inTrayUpdateFrameSize && g_taskbarHeight > 0) value = g_taskbarHeight;
    SystemTrayFrame_Height_Original(pThis, value);
}

// From SystemTray.dll 2609.4001, newer C++/WinRT sets the frame's Height through
// consume_general, given the setter as a vcall thunk. Every double setter of its
// IFrameworkElement goes through there, so only Height, known by the thunk's
// vtable offset, is changed (as in m417z's "Taskbar height and icon size").
constexpr size_t kFrameworkElementPutHeightOffset = (6 + 12) * sizeof(void*);

// The thunk loads the method from the vtable: on x64, mov rax, [rcx] then
// mov rax, [rax+offset]; on ARM64, ldr x16, [x0] then ldr x16, [x16, #offset].
LONG VcallThunkVtableOffset(void* thunk) {
#if defined(_M_X64)
    static const std::regex regex(R"(mov \w+, \[\w+\+0x([0-9a-f]+)\])",
                                  std::regex_constants::icase);
#elif defined(_M_ARM64)
    static const std::regex regex(R"(ldr\s+x\d+, \[x\d+, #0x([0-9a-f]+)\])",
                                  std::regex_constants::icase);
#else
#error "Unsupported architecture"
#endif
    return OffsetFromDisasm(thunk, 2, regex);
}

using SystemTrayFrame_SetDouble_t = void(WINAPI*)(void* pThis, void* method, double* value);
SystemTrayFrame_SetDouble_t SystemTrayFrame_SetDouble_Original;
void WINAPI SystemTrayFrame_SetDouble_Hook(void* pThis, void* method, double* value) {
    if (g_inTrayUpdateFrameSize && g_taskbarHeight > 0 &&
        VcallThunkVtableOffset(method) == (LONG)kFrameworkElementPutHeightOffset) {
        double height = g_taskbarHeight;
        return SystemTrayFrame_SetDouble_Original(pThis, method, &height);
    }
    SystemTrayFrame_SetDouble_Original(pThis, method, value);
}

// ---- The XAML frame ----
// Without lifting MaxHeight, the frame stays at the stock height.

SetDouble_t TaskbarFrame_MaxHeight_Original;

// Windows 11 22H2/23H2.
SetDouble_t TaskbarFrame_Height_Original;
void WINAPI TaskbarFrame_Height_Hook(void* pThis, double value) {
    if (TaskbarFrame_MaxHeight_Original) {
        TaskbarFrame_MaxHeight_Original(pThis, std::numeric_limits<double>::infinity());
    }
    TaskbarFrame_Height_Original(pThis, value);
}

// Windows 11 24H2 and newer. The controller's TaskbarFrame offset is read from
// the start of OnGroupingModeChanged: on x64, sub rsp, 28h / mov rax|r8,
// [rcx+offset]; on ARM64, the first ldr xN, [xN, #offset].
void* TaskbarController_OnGroupingModeChanged_Address;

LONG GetTaskbarFrameOffset() {
    static LONG offset = []() -> LONG {
#if defined(_M_X64)
        const BYTE* p = (const BYTE*)TaskbarController_OnGroupingModeChanged_Address;
        if (p && p[0] == 0x48 && p[1] == 0x83 && p[2] == 0xEC &&
            (p[4] == 0x48 || p[4] == 0x4C) && p[5] == 0x8B && (p[6] & 0xC0) == 0x80) {
            LONG o = *(LONG*)(p + 7);
            if (o > 0 && o <= 0xFFFF) return o;
        }
#elif defined(_M_ARM64)
        LONG o = OffsetFromDisasm(TaskbarController_OnGroupingModeChanged_Address, 10,
                                  std::regex(R"(ldr\s+x\d+, \[x\d+, #0x([0-9a-f]+)\])"));
        if (o) return o;
#else
#error "Unsupported architecture"
#endif
        Wh_Log(L"Taskbar frame offset not found");
        return 0;
    }();
    return offset;
}

VoidMethod_t TaskbarController_UpdateFrameHeight_Original;
void WINAPI TaskbarController_UpdateFrameHeight_Hook(void* pThis) {
    wux::FrameworkElement frame{nullptr};
    Try([&] {
        LONG offset = GetTaskbarFrameOffset();
        void* taskbarFrame = offset ? *(void**)((BYTE*)pThis + offset) : nullptr;
        if (taskbarFrame) {
            ((::IUnknown**)taskbarFrame)[1]->QueryInterface(
                winrt::guid_of<wux::FrameworkElement>(), winrt::put_abi(frame));
        }
        if (frame) frame.MaxHeight(std::numeric_limits<double>::infinity());
    });

    TaskbarController_UpdateFrameHeight_Original(pThis);
    if (!frame) return;

    if (!g_unloading) Try([&] { NoteTaskbarFrame(frame); });  // found at startup too
    Try([&] {
        // The grid holding the frame has a height of its own.
        auto grid = wuxm::VisualTreeHelper::GetParent(frame).try_as<wux::FrameworkElement>();
        if (grid && grid.Height() > 0 && grid.Height() != frame.Height()) {
            grid.Height(frame.Height());
        }
    });
}

// ---- Applying a new height ----
// Explorer re-reads it on a settings change; this also resizes the window.

VoidMethod_t TrayUI__StuckTrayChange_Original;

using TrayUI__HandleSettingChange_t = void(WINAPI*)(void*, void*, void*, void*, void*);
TrayUI__HandleSettingChange_t TrayUI__HandleSettingChange_Original;
void WINAPI TrayUI__HandleSettingChange_Hook(void* pThis, void* p1, void* p2, void* p3,
                                             void* p4) {
    TrayUI__HandleSettingChange_Original(pThis, p1, p2, p3, p4);
    if (g_applyingHeight) TrayUI__StuckTrayChange_Original(pThis);
}

void ApplyTaskbarHeight() {
    HWND tb = FindTaskbar();
    if (!tb) return;
    g_applyingHeight = true;
    SendMessage(tb, WM_SETTINGCHANGE, SPI_SETLOGICALDPIOVERRIDE, 0);
    g_applyingHeight = false;

    // Reloads the icons, at the new resolution.
    HWND rebar = FindWindowEx(tb, nullptr, L"ReBarWindow32", nullptr);
    HWND taskSw = rebar ? FindWindowEx(rebar, nullptr, L"MSTaskSwWClass", nullptr) : nullptr;
    if (taskSw) SendMessage(taskSw, 0x452, 3, 0);
}

// =============================================================================
// HOOKS: ICON RESOLUTION
// =============================================================================
// Icons load at the fully magnified size, while layout code still sees the
// stock 24px. Adapted from m417z's "Taskbar height and icon size".

thread_local bool g_inTaskbarFrameGetMetrics = false;  // picks the button width

GetDouble_t TaskbarConfiguration_GetIconHeightInViewPixels_Original;
double WINAPI TaskbarConfiguration_GetIconHeightInViewPixels_Hook(void* pThis) {
    double height = TaskbarConfiguration_GetIconHeightInViewPixels_Original(pThis);
    // 16 = "small taskbar buttons", which isn't supported.
    if (g_size.iconLoadSize <= 0 || g_inTaskbarFrameGetMetrics || height <= 16) return height;
    return g_size.iconLoadSize;
}

using TaskbarFrame_GetMetrics_t = void*(WINAPI*)(void* pThis, void* metrics);
TaskbarFrame_GetMetrics_t TaskbarFrame_GetMetrics_Original;
void* WINAPI TaskbarFrame_GetMetrics_Hook(void* pThis, void* metrics) {
    g_inTaskbarFrameGetMetrics = true;
    void* ret = TaskbarFrame_GetMetrics_Original(pThis, metrics);
    g_inTaskbarFrameGetMetrics = false;
    return ret;
}

// ---- App buttons: layout keeps seeing 24px ----

// Read from the IconHeight setter: movsd xmmN, qword ptr [rcx+offset] on x64,
// ldr dN, [xN, #offset] on ARM64.
void* TaskListButton_IconHeight_Address;

size_t GetIconHeightOffset() {
    static size_t offset = []() -> size_t {
#if defined(_M_X64)
        std::regex regex(R"(movsd xmm\d+, qword ptr \[rcx\+0x([0-9a-f]+)\])",
                         std::regex_constants::icase);
#elif defined(_M_ARM64)
        std::regex regex(R"(ldr\s+d\d+, \[x\d+, #0x([0-9a-f]+)\])", std::regex_constants::icase);
#else
#error "Unsupported architecture"
#endif
        LONG o = OffsetFromDisasm(TaskListButton_IconHeight_Address, 30, regex);
        if (o) Wh_Log(L"Icon height offset: 0x%X", o);
        else Wh_Log(L"Icon height offset not found; icon resolution unchanged");
        return o;
    }();
    return offset;
}

// Runs `original` with the button's icon height at the stock 24px.
template <typename F>
void WithStockIconHeight(void* pThis, F original) {
    size_t offset = g_size.iconLoadSize > 0 ? GetIconHeightOffset() : 0;
    if (!offset) return original();
    double* iconHeight = (double*)((BYTE*)pThis + offset);
    double saved = *iconHeight;
    *iconHeight = kStockIconSize;
    original();
    *iconHeight = saved;
}

template <auto& Original>
void WINAPI StockIconHeight_Hook(void* pThis) {
    WithStockIconHeight(pThis, [=] { Original(pThis); });
}

// These also run whenever a button is set up or changes state.
template <auto& Original>
void WINAPI ButtonUpdate_Hook(void* pThis) {
    WithStockIconHeight(pThis, [=] { Original(pThis); });
    OnTaskListButtonUpdated(pThis);
}

VoidMethod_t TaskListButton_UpdateMultiWindowClip_Original;
VoidMethod_t TaskListButton_CreateMultiWindowClip_Original;
VoidMethod_t TaskListButton_UpdateBadge_Original;
VoidMethod_t TaskListButton_UpdateButtonPadding_Original;
VoidMethod_t TaskListButton_UpdateVisualStates_Original;

// Puts the icon column back to its stock width; it's widened again after.
VoidMethod_t TaskListButton_UpdateIconColumnDefinition_Original;
void WINAPI TaskListButton_UpdateIconColumnDefinition_Hook(void* pThis) {
    TaskListButton_UpdateIconColumnDefinition_Original(pThis);
    OnTaskListButtonUpdated(pThis);
}

void WINAPI TaskListButton_UpdateBadge_Hook(void* pThis) {
    WithStockIconHeight(pThis, [=] { TaskListButton_UpdateBadge_Original(pThis); });
    if (!g_unloading) Try([&] {
        if (auto button = ElementFromThis(pThis)) {
            ProcessButton(button);
            ReapplyButton(button);
        }
    });
}

using TaskListButton_OverlayIcon_t = void(WINAPI*)(void* pThis, void* stream);
TaskListButton_OverlayIcon_t TaskListButton_OverlayIcon_Original;
void WINAPI TaskListButton_OverlayIcon_Hook(void* pThis, void* stream) {
    WithStockIconHeight(pThis, [=] { TaskListButton_OverlayIcon_Original(pThis, stream); });
    if (!g_unloading) Try([&] {
        if (auto button = ElementFromThis(pThis)) {
            auto& ind = IndicatorFor(button);
            ind.overlayStreamSeen = true;
            ind.hasOverlayStream = (stream != nullptr && *(void* const*)stream != nullptr);
            ProcessButton(button);
            ReapplyButton(button);
        }
    });
}

// ---- Start, Task View, widgets and other system buttons ----
// Shown at the dock's icon size, whatever "Use High Resolution Icons" is set to.

template <auto& Original>
void WINAPI DockIconHeight_Hook(void* pThis, double height) {
    if (DockSizesIcons() && height > 16) height = g_size.icon;
    Original(pThis, height);
}

SetDouble_t ExperienceToggleButton_IconHeight_Original;
SetDouble_t TaskbarComponentHost_IconHeight_Original;
GetDouble_t ExperienceToggleButton_IconHeight_get;

// Padding is worked out for the stock 24px. Setting the height calls
// UpdateButtonPadding again, which the flag skips.
thread_local bool g_settingToggleIconHeight = false;

void SetToggleIconHeight(void* pThis, double height) {
    g_settingToggleIconHeight = true;
    ExperienceToggleButton_IconHeight_Original(pThis, height);
    g_settingToggleIconHeight = false;
}

VoidMethod_t ExperienceToggleButton_UpdateButtonPadding_Original;
void WINAPI ExperienceToggleButton_UpdateButtonPadding_Hook(void* pThis) {
    if (g_settingToggleIconHeight) return;
    double height = kStockIconSize;
    if (DockSizesIcons() && ExperienceToggleButton_IconHeight_get &&
        ExperienceToggleButton_IconHeight_Original) {
        height = ExperienceToggleButton_IconHeight_get(pThis);
    }
    bool swap = height > 16 && height != kStockIconSize;
    if (swap) SetToggleIconHeight(pThis, kStockIconSize);
    ExperienceToggleButton_UpdateButtonPadding_Original(pThis);
    if (swap) SetToggleIconHeight(pThis, height);
}

// =============================================================================
// HOOKS: WINDOW PREVIEWS
// =============================================================================
// With "See Window Previews" on, hovering opens Windows' preview, just above the
// dock's label. Off, previews only open on click, as in m417z's "Disable
// Taskbar Thumbnails".

// ---- Older builds ----

using CTaskListWnd__DisplayExtendedUI_t = HRESULT(WINAPI*)(void* pThis, void* taskBtnGroup,
                                                           int param2, DWORD flags, int param4);
CTaskListWnd__DisplayExtendedUI_t CTaskListWnd__DisplayExtendedUI_Original;
HRESULT WINAPI CTaskListWnd__DisplayExtendedUI_Hook(void* pThis, void* taskBtnGroup, int param2,
                                                    DWORD flags, int param4) {
    bool click = flags & 2;
    if (!click && !g_unloading && g_settings.dockEnabled && !g_settings.previews) return S_OK;
    return CTaskListWnd__DisplayExtendedUI_Original(pThis, taskBtnGroup, param2, flags, param4);
}

using CTaskListWnd__ShowToolTip_t = void(WINAPI*)(void* pThis, DWORD flags);
CTaskListWnd__ShowToolTip_t CTaskListWnd__ShowToolTip_Original;
void WINAPI CTaskListWnd__ShowToolTip_Hook(void* pThis, DWORD flags) {
    if (g_unloading || !g_settings.dockEnabled || (!g_settings.tooltips && !g_settings.hideStartTooltip)) {
        CTaskListWnd__ShowToolTip_Original(pThis, flags);
    }
}

// ---- Newer builds ----
// A XAML flyout. Without previews, while it opens on hover its window is kept
// hidden, and it's shown after all if it then turns into a click (sticky) flyout.

struct HoverFlyout {
    HWND hwnd = nullptr;
    int show = SW_HIDE;
    BOOL enable = FALSE;
};

std::atomic<DWORD> g_hoverFlyoutThread = 0;
bool g_inStickyFlyout = false;
HoverFlyout g_hoverFlyout;

bool InHoverFlyout() {
    return g_settings.dockEnabled && !g_settings.previews &&
           g_hoverFlyoutThread == GetCurrentThreadId() && !g_inStickyFlyout;
}

using ShowWindow_t = decltype(&ShowWindow);
ShowWindow_t ShowWindow_Original;
extern decltype(&SetWindowPos) SetWindowPos_Original;

BOOL WINAPI ShowWindow_Hook(HWND hWnd, int nCmdShow) {
    if (nCmdShow != SW_HIDE && g_silentOverflowWake.load(std::memory_order_acquire) > 0 &&
        !g_unloading && !g_isShellHost) {
        WCHAR ovCls[48]{};
        if (GetClassNameW(hWnd, ovCls, ARRAYSIZE(ovCls)) > 0 &&
            (!wcscmp(ovCls, L"TopLevelWindowForOverflowXamlIsland") ||
             !wcscmp(ovCls, L"NotifyIconOverflowWindow"))) {
            RECT curRc{};
            if (GetWindowRect(hWnd, &curRc) && curRc.left > -20000 && curRc.top > -20000) {
                g_silentOverflowSavedX.store(curRc.left, std::memory_order_relaxed);
                g_silentOverflowSavedY.store(curRc.top, std::memory_order_relaxed);
            }
            if (SetWindowPos_Original) {
                SetWindowPos_Original(hWnd, nullptr, -28000, -28000, 0, 0,
                                      SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (!wcscmp(ovCls, L"TopLevelWindowForOverflowXamlIsland")) {
                g_trayOverflowHwnd.store(hWnd);
            }
        }
    }
    if (InHoverFlyout()) {
        if (nCmdShow != SW_HIDE) {
            if (hWnd != g_hoverFlyout.hwnd) g_hoverFlyout = {hWnd};
            g_hoverFlyout.show = nCmdShow;
            return TRUE;
        }
        if (hWnd == g_hoverFlyout.hwnd) g_hoverFlyout.show = SW_HIDE;
    }
    if (nCmdShow != SW_HIDE && !g_unloading && !g_isShellHost &&
        g_settings.dockEnabled && g_settings.trayHideTooltips) {
        WCHAR tipCls[48]{};
        if (GetClassNameW(hWnd, tipCls, ARRAYSIZE(tipCls))) {
            if (!_wcsicmp(tipCls, L"tooltips_class32")) {
                POINT pt{};
                if (GetCursorPos(&pt) && PointInSystemTrayOrOverflow(pt)) return TRUE;
            } else if (!_wcsicmp(tipCls, L"Xaml_WindowedPopupClass") &&
                       GetCurrentThreadId() == g_taskbarThreadId.load()) {
                POINT pt{};
                if (GetCursorPos(&pt) && CloseOpenTrayTooltips(pt)) return TRUE;
            }
        }
    }
    if (nCmdShow != SW_HIDE && !g_unloading && !g_isShellHost && HudSuppressNativeOsd() &&
        MacHud::ShouldSuppressNativeOsd(hWnd, nullptr)) {
        return TRUE;
    }
    BOOL genieRes = FALSE;
    if (!GetPropW(hWnd, L"MacGenieGhost") &&
        MacGenie::HandleShowWindow(hWnd, nCmdShow, ShowWindow_Original, genieRes)) {
        return genieRes;
    }
    return ShowWindow_Original(hWnd, nCmdShow);
}

using EnableWindow_t = decltype(&EnableWindow);
EnableWindow_t EnableWindow_Original;
BOOL WINAPI EnableWindow_Hook(HWND hWnd, BOOL bEnable) {
    if (InHoverFlyout()) {
        if (bEnable) {
            if (hWnd != g_hoverFlyout.hwnd) g_hoverFlyout = {hWnd};
            g_hoverFlyout.enable = TRUE;
            return TRUE;
        }
        if (hWnd == g_hoverFlyout.hwnd) g_hoverFlyout.enable = FALSE;
    }
    return EnableWindow_Original(hWnd, bEnable);
}

using HoverFlyoutModel_TransitionToFlyoutVisibleStickyState_t = void(WINAPI*)(void* pThis,
                                                                               void* param1);
HoverFlyoutModel_TransitionToFlyoutVisibleStickyState_t
    HoverFlyoutModel_TransitionToFlyoutVisibleStickyState_Original;
void WINAPI HoverFlyoutModel_TransitionToFlyoutVisibleStickyState_Hook(void* pThis,
                                                                      void* param1) {
    g_inStickyFlyout = true;
    HoverFlyoutModel_TransitionToFlyoutVisibleStickyState_Original(pThis, param1);
    g_inStickyFlyout = false;
    if (HWND w = g_hoverFlyout.hwnd) {
        if (g_hoverFlyout.show != SW_HIDE) ShowWindow_Original(w, g_hoverFlyout.show);
        if (g_hoverFlyout.enable) EnableWindow_Original(w, TRUE);
    }
    g_hoverFlyout = {};
}

// The current signature, and the one before March 2025.
using HoverFlyoutController_ShowTaskListButtonHoverFlyout_t =
    void(WINAPI*)(void* pThis, void* param1, void* param2, int param3, int param4);
HoverFlyoutController_ShowTaskListButtonHoverFlyout_t
    HoverFlyoutController_ShowTaskListButtonHoverFlyout_Original;
void WINAPI HoverFlyoutController_ShowTaskListButtonHoverFlyout_Hook(void* pThis, void* param1,
                                                                    void* param2, int param3,
                                                                    int param4) {
    g_hoverFlyoutThread = g_unloading ? 0 : GetCurrentThreadId();
    HoverFlyoutController_ShowTaskListButtonHoverFlyout_Original(pThis, param1, param2, param3,
                                                                 param4);
    g_hoverFlyoutThread = 0;
}

using HoverFlyoutController_ShowTaskListButtonHoverFlyout_Old_t =
    void(WINAPI*)(void* pThis, void* param1, void* param2, int param3);
HoverFlyoutController_ShowTaskListButtonHoverFlyout_Old_t
    HoverFlyoutController_ShowTaskListButtonHoverFlyout_Old_Original;
void WINAPI HoverFlyoutController_ShowTaskListButtonHoverFlyout_Old_Hook(void* pThis, void* param1,
                                                                        void* param2,
                                                                        int param3) {
    g_hoverFlyoutThread = g_unloading ? 0 : GetCurrentThreadId();
    HoverFlyoutController_ShowTaskListButtonHoverFlyout_Old_Original(pThis, param1, param2, param3);
    g_hoverFlyoutThread = 0;
}

// ---- Placement ----
// Windows puts a preview above its app's button, which reaches well past the
// icons. It's moved to just above the label at its highest, and sideways onto
// the magnified icon under the pointer (as "Taskbar on top for Windows 11" moves them).

constexpr float kPreviewGap = 6;        // between it and the label
constexpr float kFlyoutStockGap = 12;   // under a flyout, above its app's button

// How far to move a preview: a window Windows put at `rect` on screen, or a
// flyout (null), which it puts kFlyoutStockGap above its app's button. Buttons
// reach above the taskbar window.
POINT PreviewOffset(RECT const* rect) {
    HWND tb = FindTaskbar();  // the dock is only read on its own thread
    if (!tb || GetWindowThreadProcessId(tb, nullptr) != GetCurrentThreadId()) return {};
    Plate* p = GetRowPlate(g_rowParent.get());
    if (!p) return {};

    float iconTop = p->top + g_size.padY + g_size.icon * (1 - g_settings.scale);
    float top = g_settings.tooltips
                    ? LabelTipY(*p, g_size.icon * g_settings.scale) - kLabelArrow - kLabelHeight
                    : std::min(iconTop, p->top);
    float shift = 0;
    wux::FrameworkElement button{nullptr};
    for (auto& item : g_row) {
        auto el = (item.trash || item.startTile) ? nullptr : item.element.get();
        if (!el) continue;
        if (!button) button = el;
        float d = std::fabs(g_pointerX - item.center - item.shift);
        if (g_pointerOver && d <= item.width * item.scale / 2) {
            shift = item.shift;
            button = el;
        }
    }
    auto panel = p->panel.get();
    if (!button || !panel) return {};
    float buttonTop = button.TransformToVisual(panel).TransformPoint({0, 0}).Y;

    POINT bottom, stock;
    RECT window;
    float scale = PanelToScreen(*p, {0, top - kPreviewGap}, bottom, window);
    if (scale <= 0 || !PanelToScreen(*p, {0, buttonTop - kFlyoutStockGap}, stock, window)) {
        return {};
    }
    LONG stockBottom = rect ? rect->bottom : stock.y;
    POINT offset{std::lround(shift * scale), bottom.y - stockBottom};

    // A window is kept on the screen.
    MONITORINFO info{sizeof(info)};
    if (rect && GetMonitorInfo(MonitorFromRect(&window, MONITOR_DEFAULTTONEAREST), &info)) {
        offset.x = std::max(info.rcMonitor.left - rect->left,
                            std::min(offset.x, info.rcMonitor.right - rect->right));
        offset.y = std::max(offset.y, info.rcMonitor.top - rect->top);
    }
    return offset;
}

// Newer builds: a XAML flyout. FlyoutFrame::UpdateFlyoutPosition maps where
// it goes to the screen, and every point it maps is moved.

thread_local void* g_placingFlyout = nullptr;

void StylePreviewFlyout(wux::FrameworkElement const& frame);

wux::FrameworkElement FlyoutFrameElement(void* flyoutFrame) {
    wux::FrameworkElement frame{nullptr};
    ((::IUnknown*)flyoutFrame)
        ->QueryInterface(winrt::guid_of<wux::FrameworkElement>(), winrt::put_abi(frame));
    if (!frame) {  // before build 26120.4733
        ((::IUnknown**)flyoutFrame)[1]->QueryInterface(winrt::guid_of<wux::FrameworkElement>(),
                                                       winrt::put_abi(frame));
    }
    return frame;
}

// Whether a flyout frame holds a preview, not another flyout.
bool IsPreviewFrame(wux::FrameworkElement const& frame) {
    bool found = false;
    if (frame) {
        ForEachDescendant(frame, 3, [&found](wux::FrameworkElement const& el) {
            found = found || el.Name() == L"HoverFlyoutGrid";
            return !found;
        });
    }
    return found;
}

bool IsPreview(void* flyoutFrame) {
    return IsPreviewFrame(FlyoutFrameElement(flyoutFrame));
}

VoidMethod_t FlyoutFrame_UpdateFlyoutPosition_Original;
void WINAPI FlyoutFrame_UpdateFlyoutPosition_Hook(void* pThis) {
    void* outer = std::exchange(g_placingFlyout, pThis);
    FlyoutFrame_UpdateFlyoutPosition_Original(pThis);
    g_placingFlyout = outer;
    if (!g_unloading && g_settings.previewStyleEnabled) {
        Try([&] {
            if (auto frame = FlyoutFrameElement(pThis); IsPreviewFrame(frame)) {
                StylePreviewFlyout(frame);
            }
        }, L"Preview style");
    }
}

using MapWindowPoints_t = decltype(&MapWindowPoints);
MapWindowPoints_t MapWindowPoints_Original;
int WINAPI MapWindowPoints_Hook(HWND hWndFrom, HWND hWndTo, LPPOINT lpPoints, UINT cPoints) {
    int result = MapWindowPoints_Original(hWndFrom, hWndTo, lpPoints, cPoints);
    if (!g_settings.dockEnabled || !g_placingFlyout || !lpPoints || !cPoints || g_unloading) return result;
    void* flyout = std::exchange(g_placingFlyout, nullptr);  // not again from in here
    Try([&] {
        if (!IsPreview(flyout)) return;
        POINT offset = PreviewOffset(nullptr);
        for (UINT i = 0; i < cPoints; i++) {
            lpPoints[i].x += offset.x;
            lpPoints[i].y += offset.y;
        }
    });
    g_placingFlyout = flyout;
    return result;
}

// Older builds: a window, placed while CTaskListThumbnailWnd shows it or lays
// out its thumbnails.

thread_local bool g_placingThumbnails = false;

using CTaskListThumbnailWnd_DisplayUI_t = int(WINAPI*)(void* pThis, void* taskBtnGroup,
                                                       void* item1, void* item2, DWORD flags);
CTaskListThumbnailWnd_DisplayUI_t CTaskListThumbnailWnd_DisplayUI_Original;
int WINAPI CTaskListThumbnailWnd_DisplayUI_Hook(void* pThis, void* taskBtnGroup, void* item1,
                                                void* item2, DWORD flags) {
    bool outer = std::exchange(g_placingThumbnails, true);
    int result = CTaskListThumbnailWnd_DisplayUI_Original(pThis, taskBtnGroup, item1, item2, flags);
    g_placingThumbnails = outer;
    return result;
}

VoidMethod_t CTaskListThumbnailWnd_LayoutThumbnails_Original;
void WINAPI CTaskListThumbnailWnd_LayoutThumbnails_Hook(void* pThis) {
    bool outer = std::exchange(g_placingThumbnails, true);
    CTaskListThumbnailWnd_LayoutThumbnails_Original(pThis);
    g_placingThumbnails = outer;
}

using SetWindowPos_t = decltype(&SetWindowPos);
SetWindowPos_t SetWindowPos_Original;
BOOL WINAPI SetWindowPos_Hook(HWND hWnd, HWND after, int X, int Y, int cx, int cy, UINT flags) {
    if (g_silentOverflowWake.load(std::memory_order_acquire) > 0 && !g_unloading && !g_isShellHost) {
        WCHAR ovCls[48]{};
        if (GetClassNameW(hWnd, ovCls, ARRAYSIZE(ovCls)) > 0 &&
            (!wcscmp(ovCls, L"TopLevelWindowForOverflowXamlIsland") ||
             !wcscmp(ovCls, L"NotifyIconOverflowWindow"))) {
            if (!(flags & SWP_HIDEWINDOW)) {
                if (!(flags & SWP_NOMOVE) && X > -20000 && Y > -20000) {
                    g_silentOverflowSavedX.store(X, std::memory_order_relaxed);
                    g_silentOverflowSavedY.store(Y, std::memory_order_relaxed);
                } else {
                    RECT curRc{};
                    if (GetWindowRect(hWnd, &curRc) && curRc.left > -20000 && curRc.top > -20000) {
                        g_silentOverflowSavedX.store(curRc.left, std::memory_order_relaxed);
                        g_silentOverflowSavedY.store(curRc.top, std::memory_order_relaxed);
                    }
                }
                X = -28000;
                Y = -28000;
                flags &= ~SWP_NOMOVE;
            }
            if (!wcscmp(ovCls, L"TopLevelWindowForOverflowXamlIsland")) {
                g_trayOverflowHwnd.store(hWnd);
            }
            return SetWindowPos_Original(hWnd, after, X, Y, cx, cy, flags);
        }
    }
    WCHAR cls[64];
    RECT rect;
    if (g_settings.dockEnabled && !g_unloading && !(flags & SWP_NOMOVE) &&
        GetClassName(hWnd, cls, ARRAYSIZE(cls))) {
        if (g_placingThumbnails && !_wcsicmp(cls, L"TaskListThumbnailWnd") &&
            GetWindowRect(hWnd, &rect)) {
            if (!(flags & SWP_NOSIZE)) rect = {X, Y, X + cx, Y + cy};
            else OffsetRect(&rect, X - rect.left, Y - rect.top);
            Try([&] {
                POINT offset = PreviewOffset(&rect);
                X += offset.x;
                Y += offset.y;
            });
        } else if ((!wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") ||
                    !wcscmp(cls, L"NotifyIconOverflowWindow")) &&
                   GetWindowRect(hWnd, &rect)) {
            int w = (!(flags & SWP_NOSIZE) && cx > 0) ? cx : (rect.right - rect.left);
            int h = (!(flags & SWP_NOSIZE) && cy > 0) ? cy : (rect.bottom - rect.top);
            if (w > 16 && h > 16) {
                HMONITOR mon = MonitorFromPoint({X + w / 2, Y + h / 2}, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{sizeof(mi)};
                if (GetMonitorInfoW(mon, &mi)) {
                    UINT dpi = GetDpiForWindow(hWnd);
                    if (dpi == 0) dpi = 96;
                    int margin = MulDiv(8, dpi, 96);
                    int minX = mi.rcMonitor.left + margin;
                    int maxX = std::max(minX, (int)mi.rcMonitor.right - w - margin);
                    int minY = mi.rcMonitor.top + margin;
                    int maxY = std::max(minY, (int)mi.rcMonitor.bottom - h - margin);
                    X = std::clamp(X, minX, maxX);
                    Y = std::clamp(Y, minY, maxY);
                }
            }
            if (!wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland")) {
                g_trayOverflowHwnd.store(hWnd);
                if (g_settings.trayStyleOverflow &&
                    ((flags & SWP_SHOWWINDOW) || IsWindowVisible(hWnd))) {
                    if (HWND mw = g_modWindow.load()) PostMessageW(mw, kRestyleOverflowMessage, 0, 0);
                }
            }
        }
    }
    if ((flags & SWP_SHOWWINDOW) && !g_unloading && !g_isShellHost &&
        g_settings.dockEnabled && g_settings.trayHideTooltips) {
        WCHAR tipCls[48]{};
        if (GetClassNameW(hWnd, tipCls, ARRAYSIZE(tipCls))) {
            if (!_wcsicmp(tipCls, L"tooltips_class32")) {
                POINT pt{};
                if (GetCursorPos(&pt) && PointInSystemTrayOrOverflow(pt)) {
                    flags = (flags & ~SWP_SHOWWINDOW) | SWP_HIDEWINDOW;
                }
            } else if (!_wcsicmp(tipCls, L"Xaml_WindowedPopupClass") &&
                       GetCurrentThreadId() == g_taskbarThreadId.load()) {
                POINT pt{};
                if (GetCursorPos(&pt) && CloseOpenTrayTooltips(pt)) {
                    flags = (flags & ~SWP_SHOWWINDOW) | SWP_HIDEWINDOW;
                }
            }
        }
    }
    bool osdSuppressed = false;
    if ((flags & SWP_SHOWWINDOW) && !g_unloading && !g_isShellHost && HudSuppressNativeOsd()) {
        RECT proposed{};
        RECT const* pRect = nullptr;
        if (!(flags & SWP_NOMOVE) && !(flags & SWP_NOSIZE) && cx > 0 && cy > 0) {
            proposed = {X, Y, X + cx, Y + cy};
            pRect = &proposed;
        }
        if (MacHud::ShouldSuppressNativeOsd(hWnd, pRect)) {
            flags = (flags & ~SWP_SHOWWINDOW) | SWP_HIDEWINDOW;
            osdSuppressed = true;
        }
    }
    BOOL genieRes = FALSE;
    if (!osdSuppressed && !GetPropW(hWnd, L"MacGenieGhost") &&
        MacGenie::HandleSetWindowPos(hWnd, after, X, Y, cx, cy, flags,
                                     SetWindowPos_Original, genieRes)) {
        return genieRes;
    }
    return SetWindowPos_Original(hWnd, after, X, Y, cx, cy, flags);
}

// =============================================================================
// TASK VIEW
// =============================================================================
// The dock's away while Task View's open (see AUTO-HIDE), so its row of
// desktops sits at the bottom of the screen, as far up as it's in from the
// sides, not above the taskbar (as in Asteski's "Task View Customizer"). Task View is
// found from its own Loaded handlers: adding one is hooked, then each such
// handler, which gets the element it's for. It's changed, and put back, on its
// own thread.

constexpr wchar_t kTaskViewRoot[] =
    L"WindowsInternal.ComposableShell.Experiences.Switcher.TaskViewTimeline";

using LoadedAdd_t = HRESULT(WINAPI*)(void* pThis, void* handler, winrt::event_token* token);
using HandlerInvoke_t = HRESULT(WINAPI*)(void* pThis, void* sender, void* args);

struct HandlerHook {
    void* target;
    HandlerInvoke_t original;
    bool isJumpView = false;
    bool isSystemTray = false;
};

wux::FrameworkElement FindBackdropElement(wux::FrameworkElement const& root, bool isAltTab, bool isOverflow = false);

struct TaskViewPropOverride {
    winrt::weak_ref<wux::FrameworkElement> element;
    wux::DependencyProperty dp{nullptr};
    wf::IInspectable original{nullptr};
};

// What Task View had, to put back.
struct TaskViewLayout {
    DWORD thread = 0;
    winrt::weak_ref<wuxc::Grid> grid;
    winrt::weak_ref<wux::FrameworkElement> desktops, windows;
    std::vector<wux::GridLength> rows;
    std::vector<double> rowMinHeights;
    wf::IInspectable gridMaxHeight{nullptr};
    std::array<wf::IInspectable, 4> desktopValues, windowValues;  // null where unset
    std::vector<TaskViewPropOverride> extraOverrides;
    int windowsRow = 0, desktopsRow = 1;
    bool applying = false;
    wux::FrameworkElement::SizeChanged_revoker gridSizeChanged, windowsSizeChanged, desktopsSizeChanged;
    int64_t desktopMarginToken = 0, windowsMarginToken = 0;
    int64_t windowsRowToken = 0, windowsRowSpanToken = 0;
    winrt::weak_ref<wuxc::RowDefinition> wRowRef, dRowRef;
    int64_t wRowHeightToken = 0, dRowHeightToken = 0;
    winrt::Windows::System::DispatcherQueueTimer settleTimer{nullptr};
};

LoadedAdd_t LoadedAdd_Original;
std::mutex g_taskViewMutex;
[[clang::no_destroy]] std::list<HandlerHook> g_handlerHooks;
[[clang::no_destroy]] std::list<TaskViewLayout> g_taskViews;  // left behind, not freed, at unload

// The properties set on the row of desktops and the windows.
std::array<wux::DependencyProperty, 4> TaskViewProperties() {
    return {wuxc::Grid::RowProperty(), wuxc::Grid::RowSpanProperty(),
            wux::FrameworkElement::VerticalAlignmentProperty(),
            wux::FrameworkElement::MarginProperty()};
}

std::array<wf::IInspectable, 4> ReadTaskViewValues(wux::FrameworkElement const& el) {
    std::array<wf::IInspectable, 4> values;
    auto properties = TaskViewProperties();
    for (size_t i = 0; i < properties.size(); i++) {
        auto value = el.ReadLocalValue(properties[i]);
        if (value != wux::DependencyProperty::UnsetValue()) values[i] = value;
    }
    return values;
}

void PutBackTaskViewValues(wux::FrameworkElement const& el,
                           std::array<wf::IInspectable, 4> const& values) {
    auto properties = TaskViewProperties();
    for (size_t i = 0; i < properties.size(); i++) {
        if (values[i]) el.SetValue(properties[i], values[i]);
        else el.ClearValue(properties[i]);
    }
}

void PlaceTaskViewPart(wux::FrameworkElement const& el, int row,
                       wux::VerticalAlignment alignment, wux::Thickness margin) {
    if (wuxc::Grid::GetRow(el) != row) wuxc::Grid::SetRow(el, row);
    if (wuxc::Grid::GetRowSpan(el) != 1) wuxc::Grid::SetRowSpan(el, 1);
    if (el.VerticalAlignment() != alignment) el.VerticalAlignment(alignment);
    auto m = el.Margin();
    if (m.Left != margin.Left || m.Top != margin.Top || m.Right != margin.Right ||
        m.Bottom != margin.Bottom) {
        el.Margin(margin);
    }
}

void SetTaskViewProp(TaskViewLayout& v, wux::FrameworkElement const& el,
                     wux::DependencyProperty const& dp, wf::IInspectable const& value) {
    if (!el || !dp) return;
    bool saved = false;
    for (auto const& o : v.extraOverrides) {
        if (o.dp == dp && o.element.get() == el) {
            saved = true;
            break;
        }
    }
    if (!saved) {
        auto orig = el.ReadLocalValue(dp);
        if (orig == wux::DependencyProperty::UnsetValue()) orig = nullptr;
        v.extraOverrides.push_back({winrt::make_weak(el), dp, orig});
    }
    if (!value) el.ClearValue(dp);
    else el.SetValue(dp, value);
}

bool IsTaskViewLeafSubtree(wux::FrameworkElement const& el) {
    auto cls = winrt::get_class_name(el);
    std::wstring_view view(cls);
    for (std::wstring_view stop : {L"ItemsPresenter", L"ItemsStackPanel", L"ItemsWrapGrid",
                                   L"ListViewItem", L"GridViewItem", L"TaskListThumbnail",
                                   L"Button", L"TextBlock", L"Image"}) {
        if (view.find(stop) != std::wstring_view::npos) return true;
    }
    return false;
}

// Keeps SwitchItemListControl unclipped all the way down to the visible
// VirtualDesktopBar so 2-row (5-8 window) grids never have their lower window
// thumbnails sliced off above the taskbar-sized gap Windows reserves in Row[1].
void ApplyTaskViewLayout(TaskViewLayout& v) {
    if (g_unloading || v.applying) return;
    auto grid = v.grid.get();
    auto desktops = v.desktops.get();
    auto windows = v.windows.get();
    if (!grid || !desktops || !windows) return;

    auto rows = grid.RowDefinitions();
    uint32_t rowCount = rows.Size();
    if (rowCount < 2 || v.windowsRow < 0 || v.desktopsRow < 0 ||
        (uint32_t)v.windowsRow >= rowCount || (uint32_t)v.desktopsRow >= rowCount ||
        v.windowsRow == v.desktopsRow) {
        return;
    }

    v.applying = true;
    Try([&] {
        double screenH = grid.ActualHeight();
        if (auto xr = grid.XamlRoot()) {
            if (xr.Size().Height > 200.0) {
                screenH = xr.Size().Height;
                if (std::fabs(grid.MaxHeight() - screenH) > 0.5) grid.MaxHeight(screenH);
            }
        }

        wux::GridLength star{1, wux::GridUnitType::Star}, fit{1, wux::GridUnitType::Auto};
        auto wRow = rows.GetAt(v.windowsRow);
        auto dRow = rows.GetAt(v.desktopsRow);
        if (wRow.Height() != star) wRow.Height(star);
        if (wRow.MinHeight() != 0.0) wRow.MinHeight(0.0);
        if (dRow.Height() != fit) dRow.Height(fit);
        if (dRow.MinHeight() != 0.0) dRow.MinHeight(0.0);

        auto d = desktops.Margin(), w = windows.Margin();
        double side = std::max(0.0, d.Left);
        PlaceTaskViewPart(desktops, v.desktopsRow, wux::VerticalAlignment::Bottom,
                          {d.Left, 0, d.Right, side});

        // Measure the visible VirtualDesktopBar height directly (never from stale
        // pre-layout Y coordinates that still include the dock's tall taskbar margin).
        double barH = 0.0;
        if (auto barVis = FindBackdropElement(desktops, false);
            barVis && barVis.ActualHeight() > 20.0) {
            barH = barVis.ActualHeight();
        } else if (desktops.ActualHeight() > 20.0) {
            barH = desktops.ActualHeight();
        } else if (!std::isnan(desktops.Height()) && desktops.Height() > 20.0) {
            barH = desktops.Height();
        }

        // Let SwitchItemListControl span all rows of RootGridElement and stop
        // cleanly 4 DIPs above VirtualDesktopBar. This guarantees the full height
        // above the desktop bar (e.g. 676 DIPs on 1536x864) even if Row[1] keeps
        // a taller taskbar-reserved height or Windows resets Row[1] after Loaded.
        bool spanBoth = (v.desktopsRow == (int)rowCount - 1) && barH > 20.0 &&
                        (screenH <= 200.0 || (barH + side + 4.0) < screenH * 0.45);
        double spanBottomMargin = barH + side + 4.0;
        bool layoutChanged = false;

        if (spanBoth) {
            if (wuxc::Grid::GetRow(windows) != 0) {
                wuxc::Grid::SetRow(windows, 0);
                layoutChanged = true;
            }
            if (wuxc::Grid::GetRowSpan(windows) != (int)rowCount) {
                wuxc::Grid::SetRowSpan(windows, (int)rowCount);
                layoutChanged = true;
            }
            if (windows.VerticalAlignment() != wux::VerticalAlignment::Stretch) {
                windows.VerticalAlignment(wux::VerticalAlignment::Stretch);
                layoutChanged = true;
            }
            wux::Thickness wm{w.Left, w.Top, w.Right, spanBottomMargin};
            if (w != wm) {
                windows.Margin(wm);
                layoutChanged = true;
            }
        } else {
            PlaceTaskViewPart(windows, v.windowsRow, wux::VerticalAlignment::Stretch,
                              {w.Left, w.Top, w.Right, 0});
        }

        // Remove any lingering taskbar-sized bottom padding, fixed height cap,
        // or premature XAML clip on SwitchItemListControl and its scroll wrapper.
        double refH = screenH > 200.0 ? screenH : grid.ActualHeight();
        double availH = spanBoth
                            ? std::max(200.0, refH - w.Top - spanBottomMargin)
                            : (wRow.ActualHeight() > 200.0 ? wRow.ActualHeight() - w.Top
                                                           : std::max(200.0, refH - 220.0));

        auto unclipContainer = [&](wux::FrameworkElement const& container, bool isRootWin) {
            if (!std::isnan(container.Height()) && container.Height() > 100.0 &&
                container.Height() < availH - 16.0) {
                SetTaskViewProp(v, container, wux::FrameworkElement::HeightProperty(), nullptr);
                layoutChanged = true;
            }
            if (!std::isinf(container.MaxHeight()) && container.MaxHeight() < availH - 16.0) {
                SetTaskViewProp(v, container, wux::FrameworkElement::MaxHeightProperty(),
                                winrt::box_value(std::numeric_limits<double>::infinity()));
                layoutChanged = true;
            }
            if (!isRootWin) {
                auto cm = container.Margin();
                if (cm.Bottom > 24.0) {
                    SetTaskViewProp(v, container, wux::FrameworkElement::MarginProperty(),
                                    winrt::box_value(wux::Thickness{cm.Left, cm.Top, cm.Right, 0}));
                    layoutChanged = true;
                }
            }
            if (auto ctrl = container.try_as<wuxc::Control>()) {
                auto cp = ctrl.Padding();
                if (cp.Bottom > 20.0) {
                    SetTaskViewProp(v, container, wuxc::Control::PaddingProperty(),
                                    winrt::box_value(wux::Thickness{cp.Left, cp.Top, cp.Right, 8}));
                    layoutChanged = true;
                }
            } else if (auto b = container.try_as<wuxc::Border>()) {
                auto bp = b.Padding();
                if (bp.Bottom > 20.0) {
                    SetTaskViewProp(v, container, wuxc::Border::PaddingProperty(),
                                    winrt::box_value(wux::Thickness{bp.Left, bp.Top, bp.Right, 8}));
                    layoutChanged = true;
                }
            } else if (auto g = container.try_as<wuxc::Grid>()) {
                auto gp = g.Padding();
                if (gp.Bottom > 20.0) {
                    SetTaskViewProp(v, container, wuxc::Grid::PaddingProperty(),
                                    winrt::box_value(wux::Thickness{gp.Left, gp.Top, gp.Right, 8}));
                    layoutChanged = true;
                }
            }
            if (auto clip = container.Clip()) {
                auto cr = clip.Rect();
                double ah = container.ActualHeight();
                if (ah > 100.0 && (cr.Y + cr.Height) < ah - 4.0) {
                    SetTaskViewProp(v, container, wux::UIElement::ClipProperty(), nullptr);
                    layoutChanged = true;
                }
            }
        };

        unclipContainer(windows, true);
        std::function<void(wux::DependencyObject const&, int)> walkContainers =
            [&](wux::DependencyObject const& parent, int depth) {
                if (depth > 7) return;
                int cnt = wuxm::VisualTreeHelper::GetChildrenCount(parent);
                for (int i = 0; i < cnt; i++) {
                    auto child = wuxm::VisualTreeHelper::GetChild(parent, i);
                    auto fe = child.try_as<wux::FrameworkElement>();
                    if (!fe || IsTaskViewLeafSubtree(fe)) continue;
                    unclipContainer(fe, false);
                    walkContainers(child, depth + 1);
                }
            };
        walkContainers(windows, 1);

        if (layoutChanged) {
            windows.InvalidateMeasure();
            grid.InvalidateMeasure();
        }
    });
    v.applying = false;
}

void ReapplyTaskViewForGrid(winrt::weak_ref<wuxc::Grid> const& weakGrid, DWORD thread) {
    if (g_unloading) return;
    auto grid = weakGrid.get();
    if (!grid) return;
    TaskViewLayout* found = nullptr;
    {
        std::lock_guard lock(g_taskViewMutex);
        for (auto& v : g_taskViews) {
            if (v.thread == thread && v.grid.get() == grid) {
                found = &v;
                break;
            }
        }
    }
    if (found) ApplyTaskViewLayout(*found);
}

// Under Task View's root, an ancestor of `el`: its grid holds the row of
// desktops and the windows, in a row each.
void LayOutTaskView(wux::FrameworkElement const& el) {
    wux::DependencyObject root = el;
    for (int i = 0; root && i < 16 && winrt::get_class_name(root) != kTaskViewRoot; i++) {
        root = wuxm::VisualTreeHelper::GetParent(root);
    }
    if (!root || winrt::get_class_name(root) != kTaskViewRoot) return;
    wuxc::Grid grid{nullptr};
    ForEachDescendant(root, 3, [&grid](wux::FrameworkElement const& child) {
        if (!grid && child.Name() == L"RootGridElement") {
            grid = child.try_as<wuxc::Grid>();
            return false;
        }
        return !grid;
    });
    if (!grid || grid.RowDefinitions().Size() < 2) return;
    wux::FrameworkElement desktops{nullptr}, windows{nullptr};
    for (auto const& child : grid.Children()) {
        auto part = child.try_as<wux::FrameworkElement>();
        if (part && part.Name() == L"VirtualDesktopBar") desktops = part;
        if (part && part.Name() == L"SwitchItemListControl") windows = part;
    }
    if (!desktops || !windows) return;

    DWORD thread = GetCurrentThreadId();
    TaskViewLayout* tracked = nullptr;
    bool newlyTracked = false;
    {
        std::lock_guard lock(g_taskViewMutex);
        g_taskViews.remove_if([thread](auto& v) { return v.thread == thread && !v.grid.get(); });
        for (auto& v : g_taskViews) {
            if (v.thread == thread && v.grid.get() == grid) {
                tracked = &v;
                break;
            }
        }
        if (!tracked) {
            auto& v = g_taskViews.emplace_back();
            v.thread = thread;
            v.grid = winrt::make_weak(grid);
            v.desktops = winrt::make_weak(desktops);
            v.windows = winrt::make_weak(windows);
            for (auto const& row : grid.RowDefinitions()) {
                v.rows.push_back(row.Height());
                v.rowMinHeights.push_back(row.MinHeight());
            }
            auto maxH = grid.ReadLocalValue(wux::FrameworkElement::MaxHeightProperty());
            if (maxH != wux::DependencyProperty::UnsetValue()) v.gridMaxHeight = maxH;
            v.desktopValues = ReadTaskViewValues(desktops);
            v.windowValues = ReadTaskViewValues(windows);
            if (grid.RowDefinitions().Size() == 2) {
                v.windowsRow = 0;
                v.desktopsRow = 1;
            } else {
                v.windowsRow = wuxc::Grid::GetRow(windows);
                v.desktopsRow = wuxc::Grid::GetRow(desktops);
                if (v.windowsRow == v.desktopsRow) {
                    v.windowsRow = 0;
                    v.desktopsRow = (int)grid.RowDefinitions().Size() - 1;
                }
            }
            tracked = &v;
            newlyTracked = true;
        }
    }

    if (newlyTracked && tracked) {
        auto weakGrid = winrt::make_weak(grid);
        auto onSize = [weakGrid, thread](wf::IInspectable const&,
                                         wux::SizeChangedEventArgs const&) {
            ReapplyTaskViewForGrid(weakGrid, thread);
        };
        tracked->gridSizeChanged = grid.SizeChanged(winrt::auto_revoke, onSize);
        tracked->windowsSizeChanged = windows.SizeChanged(winrt::auto_revoke, onSize);
        tracked->desktopsSizeChanged = desktops.SizeChanged(winrt::auto_revoke, onSize);
        auto onMargin = [weakGrid, thread](wux::DependencyObject const&,
                                           wux::DependencyProperty const&) {
            ReapplyTaskViewForGrid(weakGrid, thread);
        };
        tracked->desktopMarginToken =
            desktops.RegisterPropertyChangedCallback(wux::FrameworkElement::MarginProperty(),
                                                     onMargin);
        tracked->windowsMarginToken =
            windows.RegisterPropertyChangedCallback(wux::FrameworkElement::MarginProperty(),
                                                    onMargin);
        tracked->windowsRowToken =
            windows.RegisterPropertyChangedCallback(wuxc::Grid::RowProperty(), onMargin);
        tracked->windowsRowSpanToken =
            windows.RegisterPropertyChangedCallback(wuxc::Grid::RowSpanProperty(), onMargin);
        auto rows = grid.RowDefinitions();
        if (tracked->windowsRow >= 0 && (uint32_t)tracked->windowsRow < rows.Size()) {
            auto wRow = rows.GetAt(tracked->windowsRow);
            tracked->wRowRef = winrt::make_weak(wRow);
            tracked->wRowHeightToken =
                wRow.RegisterPropertyChangedCallback(wuxc::RowDefinition::HeightProperty(),
                                                     onMargin);
        }
        if (tracked->desktopsRow >= 0 && (uint32_t)tracked->desktopsRow < rows.Size()) {
            auto dRow = rows.GetAt(tracked->desktopsRow);
            tracked->dRowRef = winrt::make_weak(dRow);
            tracked->dRowHeightToken =
                dRow.RegisterPropertyChangedCallback(wuxc::RowDefinition::HeightProperty(),
                                                     onMargin);
        }
        if (auto dq = winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
            auto timer = dq.CreateTimer();
            timer.Interval(std::chrono::milliseconds(150));
            timer.IsRepeating(false);
            timer.Tick([weakGrid, thread](auto const&, auto const&) {
                if (g_unloading) return;
                auto g = weakGrid.get();
                if (!g) return;
                TaskViewLayout* found = nullptr;
                {
                    std::lock_guard lock(g_taskViewMutex);
                    for (auto& v : g_taskViews) {
                        if (v.thread == thread && v.grid.get() == g) {
                            found = &v;
                            break;
                        }
                    }
                }
                if (found) ApplyTaskViewLayout(*found);
            });
            tracked->settleTimer = timer;
            timer.Start();
        }
    }

    if (tracked) ApplyTaskViewLayout(*tracked);
}

