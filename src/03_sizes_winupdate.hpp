// =============================================================================
// SIZES
// =============================================================================

constexpr float kStockIconSize = 24;
constexpr float kStockButtonWidth = 44;
constexpr double kStockTaskbarHeight = 48;
constexpr int kMinTaskbarHeight = 40;           // keeps the clock from being squashed
constexpr float kDefaultIconSize = 44;          // at Size 60; spacing settings are pixels here
constexpr float kButtonIconPadding = 8;         // a button is at least its icon + this wide
constexpr float kTrashIconScale = 1.15f;        // Windows' bin icon has empty space around it
constexpr float kTrashShift = 3;                // the Recycle Bin past its divider, moved left
constexpr float kTrashMenuLift = 6;             // its menu's gap above the icon, at Size 60
constexpr float kBounceRoom = 0.25f;            // above a fully magnified icon, of its size
constexpr float kDividerWidth = 1;
constexpr float kDividerGapScale = 1.25f;       // space either side of a divider, in icon gaps
constexpr float kDividerInsetScale = 0.7f;      // divider ends, as a share of the vertical padding

struct Sizes {
    float icon = kDefaultIconSize;
    float gap;                // between icons
    float padX, padY;         // dock padding
    float buttonWidth;
    float buttonMargin;       // per side; negative pulls buttons together
    float dockHeight, dockRadius, bottomGap;
    float radius;             // how far from the pointer icons grow
    float iconLoadSize;       // 0 = Windows' own
    float dividerSpace, dividerLeft;
    float trashSlot, trashSpace;
    float stackSlot, rightExtrasSpace;
    float bounceRoom;         // how much taller the taskbar is for the bounce
} g_size;

int g_taskbarHeight = 0;      // 0 = the taskbar's normal height (while unloading)
float g_fullDockScale = 1.0f; // dynamic auto-shrink factor when dock reaches max width

bool DockSizesIcons() { return g_taskbarHeight > 0; }
float DividerInset() { return std::round(g_size.padY * kDividerInsetScale); }

void ComputeSizes() {
    auto& s = g_settings;
    auto& z = g_size;

    // Exponential: 0 -> 19px, 20 -> 25px, 60 -> 44px, 100 -> 77px.
    float baseIcon = std::round(kDefaultIconSize * std::exp2((s.size - 60) / 50.0f));
    float baseK = baseIcon / kDefaultIconSize;
    float shrink = (s.fullDockBehavior == FullDockBehavior::Overflow)
                       ? 1.0f
                       : std::clamp(g_fullDockScale, 0.45f, 1.0f);
    float icon = std::max(18.0f, std::round(baseIcon * shrink));
    float k = icon / kDefaultIconSize;

    z.icon = icon;
    z.gap = std::round(s.spacing * k);
    z.padX = std::round(s.paddingH * k);
    z.padY = std::round(s.paddingV * k);
    // Each button holds its icon and the gap, half on each side, so the taskbar
    // moves apps a whole spot when dragging.
    z.buttonWidth = std::max(kStockButtonWidth, icon + std::max(kButtonIconPadding, z.gap));
    z.buttonMargin = (icon + z.gap - z.buttonWidth) / 2;
    z.dockHeight = icon + 2 * z.padY;
    z.dockRadius = std::round(z.dockHeight * 0.3f);
    z.bottomGap = std::max(0.0f, std::round(icon / 7) + (float)s.dockOffsetY);
    z.radius = icon * (1 + s.range / 20.0f);
    // Keep icon load resolution & taskbar height anchored to baseIcon so auto-shrink
    // never triggers an Explorer taskbar height reload or icon bitmap churn.
    z.iconLoadSize = s.highResIcons ? std::ceil(baseIcon * s.scale) : 0;

    // Either side of a divider, past the half gap its neighbors hold.
    float room = kDividerGapScale * z.gap;
    z.dividerLeft = room + kDividerWidth / 2;
    z.dividerSpace = room + kDividerWidth + room;
    z.trashSlot = icon + z.gap;
    z.trashSpace = (s.dividerBeforeTrash ? z.dividerSpace : 0) + z.trashSlot;
    z.stackSlot = icon + z.gap;
    size_t stackCount = 0;
    for (size_t fi = 0; fi < s.FolderStackCount(); ++fi) {
        if (IsFolderStackSlotActive(fi) && s.folderStackPos[fi] == WidgetPlacement::Right) {
            stackCount++;
        }
    }
    size_t rightWidgetCount = 0;
    for (auto const& wc : s.liveWidgets) {
        if (wc.mode != LiveWidgetMode::Off && wc.placement == WidgetPlacement::Right) rightWidgetCount++;
    }
    bool trashOnRight = s.recycleBin && (!s.allowMoveStartTrash || s.trashPos == WidgetPlacement::Right);
    bool startOnRight = !s.hideStart && s.allowMoveStartTrash && s.startPos == WidgetPlacement::Right;
    bool hasRightExtras = trashOnRight || startOnRight || stackCount > 0 || rightWidgetCount > 0;
    z.rightExtrasSpace = hasRightExtras
                             ? ((s.dividerBeforeTrash ? z.dividerSpace : 0) +
                                (float)(stackCount + rightWidgetCount + (startOnRight ? 1 : 0)) * z.stackSlot +
                                (trashOnRight ? z.trashSlot : 0))
                             : 0;

    // Tall enough for the unshrunk dock and a fully magnified icon, plus 2px, with
    // room above the icon for Windows' launch bounce.
    float basePadY = std::round(s.paddingV * baseK);
    float baseDockHeight = baseIcon + 2 * basePadY;
    float baseBottomGap = std::max(0.0f, std::round(baseIcon / 7) + (float)s.dockOffsetY);
    float dockTop = baseBottomGap + baseDockHeight;
    float iconTop = baseBottomGap + basePadY + s.scale * baseIcon;
    float trayTop = (float)kStockTaskbarHeight +
                    std::max(0.0f, (float)s.trayPaddingY + std::fabs((float)s.trayOffsetY)) +
                    std::max(0.0f, (float)s.trayPaddingY - 4.0f);
    int height = std::max((int)std::ceil(std::max({dockTop, iconTop, trayTop}) + 2), kMinTaskbarHeight);
    g_taskbarHeight = std::max(height, (int)std::ceil(iconTop + s.scale * baseIcon * kBounceRoom));
    z.bounceRoom = (float)(g_taskbarHeight - height);

    if (!s.dockEnabled) {
        g_taskbarHeight = 0;
        z.iconLoadSize = 0;
    }

    Wh_Log(L"Dock %s: Icon %.0f (loaded at %.0f), dock %.0f, taskbar %d, gap %.0f, padding %.0f x %.0f",
           s.dockEnabled ? L"ON" : L"OFF", z.icon, z.iconLoadSize, z.dockHeight, g_taskbarHeight,
           z.gap, z.padX, z.padY);
}

// =============================================================================
// UTILITIES
// =============================================================================

std::atomic<bool> g_unloading = false;
std::atomic<int> g_detachedWorkers{0};

struct DetachedWorkerThunk {
    LPTHREAD_START_ROUTINE fn;
    LPVOID param;
};

inline bool SpawnDetachedWorker(LPTHREAD_START_ROUTINE fn, LPVOID param) {
    if (g_unloading.load(std::memory_order_acquire) || !fn) return false;
    auto* thunk = new DetachedWorkerThunk{fn, param};
    g_detachedWorkers.fetch_add(1, std::memory_order_acq_rel);
    HANDLE th = CreateThread(nullptr, 0, [](LPVOID raw) -> DWORD {
        std::unique_ptr<DetachedWorkerThunk> t((DetachedWorkerThunk*)raw);
        struct Guard {
            ~Guard() { g_detachedWorkers.fetch_sub(1, std::memory_order_acq_rel); }
        } guard;
        return t->fn(t->param);
    }, thunk, 0, nullptr);
    if (!th) {
        delete thunk;
        g_detachedWorkers.fetch_sub(1, std::memory_order_acq_rel);
        return false;
    }
    CloseHandle(th);
    return true;
}

inline void DrainDetachedWorkers(int maxWaitMs = 4000) {
    int waited = 0;
    while (waited < maxWaitMs && g_detachedWorkers.load(std::memory_order_acquire) > 0) {
        Sleep(20);
        waited += 20;
    }
}



HINSTANCE ModuleInstance() {
    HMODULE module = nullptr;
    GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                          GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                      (LPCWSTR)&ModuleInstance, &module);
    return module;
}

// Calls f(hwnd, primary) for each of Explorer's taskbar windows.
template <typename F>
void ForEachTaskbarWindow(F f) {
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            DWORD pid;
            WCHAR cls[32];
            if (GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId() &&
                GetClassName(w, cls, ARRAYSIZE(cls))) {
                bool primary = !_wcsicmp(cls, L"Shell_TrayWnd");
                if (primary || !_wcsicmp(cls, L"Shell_SecondaryTrayWnd")) (*(F*)l)(w, primary);
            }
            return TRUE;
        },
        (LPARAM)&f);
}

HWND FindTaskbar() {
    HWND result = nullptr;
    ForEachTaskbarWindow([&result](HWND w, bool primary) {
        if (primary && !result) result = w;
    });
    return result;
}

using RunProc_t = void (*)(void*);

bool RunFromWindowThread(HWND hWnd, RunProc_t proc, void* param) {
    static const UINT msg = RegisterWindowMessage(L"Windhawk_RunFromWindowThread_" WH_MOD_ID);
    struct Param { RunProc_t proc; void* param; };

    DWORD tid = GetWindowThreadProcessId(hWnd, nullptr);
    if (!tid) return false;
    if (tid == GetCurrentThreadId()) {
        proc(param);
        return true;
    }
    HHOOK hook = SetWindowsHookEx(
        WH_CALLWNDPROC,
        [](int code, WPARAM w, LPARAM l) -> LRESULT {
            auto* cwp = (const CWPSTRUCT*)l;
            if (code == HC_ACTION && cwp->message == msg) {
                auto* p = (Param*)cwp->lParam;
                p->proc(p->param);
            }
            return CallNextHookEx(nullptr, code, w, l);
        },
        nullptr, tid);
    if (!hook) return false;
    Param p{proc, param};
    SendMessage(hWnd, msg, 0, (LPARAM)&p);
    UnhookWindowsHookEx(hook);
    return true;
}

// Calls f(el) for elements under `parent`, `depth` levels down. False skips children.
template <typename F>
void ForEachDescendant(wux::DependencyObject const& parent, int depth, F&& f) {
    int count = wuxm::VisualTreeHelper::GetChildrenCount(parent);
    for (int i = 0; i < count; i++) {
        auto child = wuxm::VisualTreeHelper::GetChild(parent, i);
        auto el = child.try_as<wux::FrameworkElement>();
        if ((!el || f(el)) && depth > 1) ForEachDescendant(child, depth - 1, f);
    }
}

// The taskbar (Taskbar.TaskbarFrame) that `el` is in.
wux::FrameworkElement FindTaskbarFrame(wux::FrameworkElement const& el) {
    wux::DependencyObject current = el;
    for (int depth = 0; current && depth < 20; depth++) {
        if (winrt::get_class_name(current) == L"Taskbar.TaskbarFrame") {
            return current.try_as<wux::FrameworkElement>();
        }
        current = wuxm::VisualTreeHelper::GetParent(current);
    }
    return nullptr;
}

bool IsAppButton(wux::FrameworkElement const& el) {
    return winrt::get_class_name(el) == L"Taskbar.TaskListButton";
}

bool IsFileExplorer(wux::FrameworkElement const& button) {
    return wux::Automation::AutomationProperties::GetAutomationId(button) ==
           L"Appid: Microsoft.Windows.Explorer";
}

bool IsStartButton(wux::FrameworkElement const& button) {
    return winrt::get_class_name(button) == L"Taskbar.ExperienceToggleButton" &&
           wux::Automation::AutomationProperties::GetAutomationId(button) == L"StartButton";
}

// Moves an element by its composition visual, outside layout.
void SetTranslation(wux::UIElement const& el, float x, float y = 0) {
    wuxh::ElementCompositionPreview::SetIsTranslationEnabled(el, true);
    wuxh::ElementCompositionPreview::GetElementVisual(el).Properties().InsertVector3(
        L"Translation", {x, y, 0});
}

// Runs f, swallowing (and optionally logging) errors: the taskbar must keep running.
template <typename F>
void Try(F&& f, PCWSTR what = nullptr) {
    try {
        f();
    } catch (...) {
        if (what) Wh_Log(L"%s failed: 0x%08X", what, winrt::to_hresult());
    }
}

void TriggerDockGlassRippleAtCursor();

// Press zoom-in / zoom-out animation matching Windows 11's taskbar app buttons:
// shrinks inward smoothly on press, and springs back out on release (even on
// quick clicks). Uses AddHandler(..., true) so buttons that mark pointer events
// handled (like Start) still trigger it.
struct PressAnimation {
    winrt::weak_ref<wux::UIElement> trigger;
    winrt::weak_ref<wux::FrameworkElement> target;
    wf::IInspectable pressedHandler{nullptr}, releasedHandler{nullptr};
    wf::IInspectable exitedHandler{nullptr}, lostHandler{nullptr};
    wf::IInspectable canceledHandler{nullptr};
    std::shared_ptr<std::chrono::steady_clock::time_point> pressedAt;
    std::shared_ptr<bool> pressed;
    std::function<void()> cancelScaleFn;

    void Attach(wux::UIElement const& triggerEl, wux::FrameworkElement const& targetEl,
                float fallbackW, float fallbackH) {
        Detach();
        trigger = winrt::make_weak(triggerEl);
        target = winrt::make_weak(targetEl);
        pressedAt = std::make_shared<std::chrono::steady_clock::time_point>();
        pressed = std::make_shared<bool>(false);

        auto animateScale = [weakTarget = target, fallbackW, fallbackH](bool down, bool quickTap) {
            auto el = weakTarget.get();
            if (!el) return;
            Try([&] {
                auto visual = wuxh::ElementCompositionPreview::GetElementVisual(el);
                float cw = (float)el.ActualWidth();
                float ch = (float)el.ActualHeight();
                if (cw <= 0) cw = fallbackW;
                if (ch <= 0) ch = fallbackH;
                visual.CenterPoint({cw / 2.0f, ch / 2.0f, 0.0f});

                auto compositor = visual.Compositor();
                auto anim = compositor.CreateVector3KeyFrameAnimation();
                if (down) {
                    auto ease = compositor.CreateCubicBezierEasingFunction(
                        {0.0f, 0.0f}, {0.2f, 1.0f});
                    anim.InsertKeyFrame(1.0f, {0.80f, 0.80f, 1.0f}, ease);
                    anim.Duration(std::chrono::milliseconds(85));
                } else if (quickTap) {
                    // Finish dipping inward briefly before springing back out.
                    auto inEase = compositor.CreateCubicBezierEasingFunction(
                        {0.0f, 0.0f}, {0.2f, 1.0f});
                    auto outEase = compositor.CreateCubicBezierEasingFunction(
                        {0.18f, 0.89f}, {0.32f, 1.12f});
                    anim.InsertKeyFrame(0.30f, {0.82f, 0.82f, 1.0f}, inEase);
                    anim.InsertKeyFrame(1.0f, {1.0f, 1.0f, 1.0f}, outEase);
                    anim.Duration(std::chrono::milliseconds(220));
                } else {
                    auto ease = compositor.CreateCubicBezierEasingFunction(
                        {0.18f, 0.89f}, {0.32f, 1.12f});
                    anim.InsertKeyFrame(1.0f, {1.0f, 1.0f, 1.0f}, ease);
                    anim.Duration(std::chrono::milliseconds(175));
                }
                visual.StartAnimation(L"Scale", anim);
            });
        };

        auto onPressed = wuxi::PointerEventHandler(
            [animateScale, pressed = pressed, pressedAt = pressedAt](
                wf::IInspectable const&, wuxi::PointerRoutedEventArgs const& e) {
                if (g_unloading) return;
                Try([&] {
                    auto props = e.GetCurrentPoint(nullptr).Properties();
                    if (props.IsLeftButtonPressed() || props.IsRightButtonPressed()) {
                        TriggerDockGlassRippleAtCursor();
                    }
                    if (props.IsRightButtonPressed() || props.IsMiddleButtonPressed()) return;
                    *pressed = true;
                    *pressedAt = std::chrono::steady_clock::now();
                    animateScale(true, false);
                });
            });

        auto onReleased = wuxi::PointerEventHandler(
            [animateScale, pressed = pressed, pressedAt = pressedAt](
                wf::IInspectable const&, wuxi::PointerRoutedEventArgs const&) {
                if (!*pressed) return;
                *pressed = false;
                auto heldMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now() - *pressedAt)
                                  .count();
                animateScale(false, heldMs < 75);
            });

        auto onCancel = wuxi::PointerEventHandler(
            [animateScale, pressed = pressed](
                wf::IInspectable const&, wuxi::PointerRoutedEventArgs const&) {
                if (!*pressed) return;
                *pressed = false;
                animateScale(false, false);
            });

        pressedHandler = winrt::box_value(onPressed);
        releasedHandler = winrt::box_value(onReleased);
        lostHandler = releasedHandler;  // Start opening can steal capture mid-tap
        exitedHandler = winrt::box_value(onCancel);
        canceledHandler = exitedHandler;

        triggerEl.AddHandler(wux::UIElement::PointerPressedEvent(), pressedHandler, true);
        triggerEl.AddHandler(wux::UIElement::PointerReleasedEvent(), releasedHandler, true);
        triggerEl.AddHandler(wux::UIElement::PointerCaptureLostEvent(), lostHandler, true);
        triggerEl.AddHandler(wux::UIElement::PointerExitedEvent(), exitedHandler, true);
        triggerEl.AddHandler(wux::UIElement::PointerCanceledEvent(), canceledHandler, true);
        cancelScaleFn = [animateScale]() { animateScale(false, false); };
    }

    void Cancel() {
        if (pressed && *pressed) {
            *pressed = false;
            if (cancelScaleFn) cancelScaleFn();
        }
    }

    void Reset() {
        if (pressed) *pressed = false;
        if (cancelScaleFn) cancelScaleFn();
    }

    void Detach() {
        if (auto t = trigger.get()) {
            Try([&] {
                if (pressedHandler) {
                    t.RemoveHandler(wux::UIElement::PointerPressedEvent(), pressedHandler);
                }
                if (releasedHandler) {
                    t.RemoveHandler(wux::UIElement::PointerReleasedEvent(), releasedHandler);
                }
                if (lostHandler) {
                    t.RemoveHandler(wux::UIElement::PointerCaptureLostEvent(), lostHandler);
                }
                if (exitedHandler) {
                    t.RemoveHandler(wux::UIElement::PointerExitedEvent(), exitedHandler);
                }
                if (canceledHandler) {
                    t.RemoveHandler(wux::UIElement::PointerCanceledEvent(), canceledHandler);
                }
            });
        }
        pressedHandler = releasedHandler = exitedHandler = lostHandler = canceledHandler = nullptr;
        cancelScaleFn = nullptr;
        trigger = nullptr;
        target = nullptr;
    }
};

// =============================================================================
// SHELL JOBS
// =============================================================================
// Recycling and emptying the Recycle Bin run one at a time on a thread pool
// thread, as they can show Windows' own dialogs. The pool can run two callbacks
// at once, so a lock keeps them in order.

std::mutex g_shellJobsLock;
std::mutex g_shellJobRunning;
std::list<std::function<void()>> g_shellJobs;
PTP_WORK g_shellJobWork = nullptr;

void CALLBACK RunShellJob(PTP_CALLBACK_INSTANCE, PVOID, PTP_WORK) {
    std::lock_guard running(g_shellJobRunning);
    std::function<void()> job;
    {
        std::lock_guard lock(g_shellJobsLock);
        if (g_shellJobs.empty()) return;
        job = std::move(g_shellJobs.front());
        g_shellJobs.pop_front();
    }
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    job();
    if (SUCCEEDED(co)) CoUninitialize();
}

void QueueShellJob(std::function<void()> job) {
    if (!g_shellJobWork) return;
    {
        std::lock_guard lock(g_shellJobsLock);
        g_shellJobs.push_back(std::move(job));
    }
    SubmitThreadpoolWork(g_shellJobWork);
}

// =============================================================================
// MOD WINDOW
// =============================================================================
// A message-only window on the taskbar's thread; the app bars share its class.

constexpr WCHAR kWindowClass[] = L"Windhawk_" WH_MOD_ID;
constexpr UINT kAppBarMessage = WM_APP;
constexpr UINT kUpdateOverWindowsMessage = WM_APP + 1;
constexpr UINT kTrashChangedMessage = WM_APP + 2;
constexpr UINT kTrashCheckedMessage = WM_APP + 3;
constexpr UINT kMoveExplorerMessage = WM_APP + 4;
constexpr UINT kGlassStopMessage = WM_APP + 5;    // Liquid Glass's emergency stop
constexpr UINT kGlassFreezeMessage = WM_APP + 6;  // freezing or thawing it
constexpr UINT kGlassFrameMessage = WM_APP + 7;   // a new picture of the screen behind it
constexpr UINT kApplyConfigMessage = WM_APP + 8;      // live update from Dock Settings window
constexpr UINT kRestyleOverflowMessage = WM_APP + 9;  // restyle Hidden Icons Overflow on open
constexpr UINT kWeatherUpdatedMessage = WM_APP + 10;  // live weather fetch completed
constexpr UINT kCommitExtraDragMessage = WM_APP + 11; // async commit after dock extra drag
constexpr UINT kStackPopupClosedMessage = WM_APP + 12; // native floating stack popup closed
constexpr UINT kOpenStackBuilderMessage = WM_APP + 13; // open Settings -> Stack Builder modal
constexpr UINT kToggleDockAutoHideMessage = WM_APP + 14; // toggle Dock auto-hide from Spotlight/hotkey
constexpr UINT kOpenSettingsFromSpotMessage = WM_APP + 15; // open Dock Settings from Spotlight thread
constexpr UINT kInvokeTrayAppMessage = WM_APP + 16;       // forward left/right-click to hidden tray app
constexpr UINT kTogglePowerSaverMessage = WM_APP + 17;    // manual Power Saving Mode toggle from Spotlight
constexpr UINT kShowTrayFallbackMenuMessage = WM_APP + 18; // fallback context menu for Background Apps item
constexpr UINT kRefreshTrayAppsMessage = WM_APP + 19;      // re-snapshot hidden tray apps after menu closes
constexpr UINT_PTR kReapplyTimer = 1;
constexpr UINT_PTR kPollTimer = 3;
constexpr UINT_PTR kTrayClipTimer = 4;
constexpr UINT_PTR kSquircleRetryTimer = 5;
constexpr UINT_PTR kMaximizedCheckTimer = 6;
constexpr UINT_PTR kIconsMovingTimer = 7;
constexpr UINT_PTR kGlassTimer = 8;
constexpr UINT_PTR kPopupPolishTimer = 9;
constexpr UINT_PTR kLiveWidgetTimer = 10;
constexpr UINT kSquircleRetryMs = 20;

std::atomic<HWND>     g_modWindow = nullptr;
std::atomic<HWND>     g_trayOverflowHwnd = nullptr;
std::atomic<HWND>     g_activeTrayMenuHwnd = nullptr;
std::atomic<int>      g_silentOverflowWake = 0;
std::atomic<int>      g_silentOverflowSavedX = INT_MIN;
std::atomic<int>      g_silentOverflowSavedY = INT_MIN;
std::atomic<uint64_t> g_trayInvokeGen = 0;
std::mutex            g_trayOverflowInvokeMutex;

LRESULT CALLBACK ModWindowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

bool RegisterWindowClass() {
    static bool registered = [] {
        WNDCLASS wc{};
        wc.lpfnWndProc = ModWindowProc;
        wc.hInstance = ModuleInstance();
        wc.lpszClassName = kWindowClass;
        return RegisterClass(&wc) != 0;
    }();
    return registered;
}

// Not again once unloading, as it's destroyed then with anything posted to it.
HWND EnsureModWindow() {
    if (!g_modWindow && !g_unloading && RegisterWindowClass()) {
        g_modWindow = CreateWindowEx(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                     ModuleInstance(), nullptr);
    }
    return g_modWindow;
}

// =============================================================================
// PROPERTY OVERRIDES
// =============================================================================
// Local values the mod sets on the taskbar's elements, with the originals to
// put back. With `reapply`, the mod's value is set again whenever the taskbar
// changes it.
//
// Containers of XAML objects are no_destroy (XAML shuts down first when
// Explorer exits), and optional so ResetAll can destroy them.

using Reapply = std::function<void(wux::FrameworkElement const&)>;

struct Override {
    winrt::weak_ref<wux::FrameworkElement> element;
    wux::DependencyProperty dp{nullptr};
    wf::IInspectable original{nullptr};
    int64_t token = 0;
};

[[clang::no_destroy]] std::optional<std::list<Override>> g_overrides{std::in_place};

void RestoreLocalValue(wux::DependencyObject const& el, wux::DependencyProperty const& dp,
                       wf::IInspectable const& value) {
    if (!value || value == wux::DependencyProperty::UnsetValue()) el.ClearValue(dp);
    else el.SetValue(dp, value);
}

Override* FindOverride(wux::FrameworkElement const& el, wux::DependencyProperty const& dp) {
    if (!g_overrides) return nullptr;
    for (auto& o : *g_overrides) {
        if (o.dp == dp && o.element.get() == el) return &o;
    }
    return nullptr;
}

Override& Track(wux::FrameworkElement const& el, wux::DependencyProperty const& dp,
                Reapply reapply = nullptr) {
    if (Override* o = FindOverride(el, dp)) return *o;
    auto& o = g_overrides->emplace_back(Override{winrt::make_weak(el), dp, el.ReadLocalValue(dp)});
    if (reapply) {
        o.token = el.RegisterPropertyChangedCallback(
            dp, [reapply](wux::DependencyObject const& sender, wux::DependencyProperty const&) {
                Try([&] { reapply(sender.as<wux::FrameworkElement>()); });
            });
    }
    return o;
}

// The original value back, still tracked.
void PutBack(wux::FrameworkElement const& el, wux::DependencyProperty const& dp) {
    if (Override* o = FindOverride(el, dp)) RestoreLocalValue(el, dp, o->original);
}

void Restore(Override const& o) {
    auto el = o.element.get();
    if (!el) return;
    Try([&] {
        if (o.token) el.UnregisterPropertyChangedCallback(o.dp, o.token);
        RestoreLocalValue(el, o.dp, o.original);
    });
}

// The original value back, no longer tracked.
void Release(wux::FrameworkElement const& el, wux::DependencyProperty const& dp) {
    g_overrides->remove_if([&](Override const& o) {
        if (o.dp != dp || o.element.get() != el) return false;
        Restore(o);
        return true;
    });
}

void RestoreOverrides() {
    for (auto& o : *g_overrides) Restore(o);
    g_overrides->clear();
}

// =============================================================================
// IMAGES
// =============================================================================


MIDL_INTERFACE("905a0fef-bc53-11df-8c49-001e4fc686da")
IDockBufferByteAccess : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE Buffer(BYTE** value) = 0;
};
__CRT_UUID_DECL(IDockBufferByteAccess, 0x905a0fef, 0xbc53, 0x11df, 0x8c, 0x49, 0x00, 0x1e, 0x4f,
                0xc6, 0x86, 0xda)

constexpr GUID kWICImagingFactoryId = {
    0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
constexpr GUID kIWICImagingFactoryId = {
    0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
constexpr GUID kWICPixelFormat32bppPBGRA = {
    0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10}};
constexpr auto kWICHighQualityCubic = (WICBitmapInterpolationMode)4;

// A XAML bitmap from premultiplied BGRA pixels, top row first.
wuxm::ImageSource BitmapFromPixels(int width, int height, std::vector<BYTE> const& pixels) {
    wuxm::Imaging::WriteableBitmap bitmap(width, height);
    BYTE* data = nullptr;
    winrt::check_hresult(bitmap.PixelBuffer().as<IDockBufferByteAccess>()->Buffer(&data));
    memcpy(data, pixels.data(), pixels.size());
    bitmap.Invalidate();
    return bitmap;
}

// ---- Mac .icns files ----
// "icns" and the file's length, then entries: each a 4-letter type, its length
// (with this 8-byte header) and its data, lengths big-endian. In files made
// since Mac OS X 10.7 (2011), the sizes from 128px up are PNGs. Older files
// hold them as JPEG 2000, which Windows can't read, and the small sizes are in
// Apple's own formats, so only PNGs are used.

constexpr uint32_t kMaxIconSide = 1024;          // Mac icons go up to 1024px
constexpr int64_t kIcnsMaxFileSize = 64 << 20;  // past this, not read

// Of a file's sizes, the best has the highest rank: the largest up to 1024px,
// or without one, the smallest bigger one.
int64_t SideRank(uint32_t side) {
    return side <= kMaxIconSide ? (int64_t)side : -(int64_t)side;
}

uint32_t BigEndian32(BYTE const* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// The largest PNG in an .icns file's bytes, up to 1024px, or without one, the
// smallest bigger one. Empty if it has no PNG.
std::span<BYTE const> LargestIcnsPng(std::span<BYTE const> file) {
    static constexpr BYTE kPngSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::span<BYTE const> best;
    int64_t bestRank = 0;
    if (file.size() < 8 || memcmp(file.data(), "icns", 4)) return best;
    size_t end = std::min<size_t>(file.size(), BigEndian32(&file[4]));
    for (size_t at = 8; at + 8 <= end;) {
        size_t length = BigEndian32(&file[at + 4]);
        if (length < 8 || length > end - at) break;
        auto data = file.subspan(at + 8, length - 8);
        at += length;
        // A PNG's width and height follow its signature and its first chunk's
        // length and type.
        if (data.size() < 24 || memcmp(data.data(), kPngSignature, 8)) continue;
        uint32_t side = std::max(BigEndian32(&data[16]), BigEndian32(&data[20]));
        if (!side) continue;
        int64_t rank = SideRank(side);
        if (best.empty() || rank > bestRank) {
            best = data;
            bestRank = rank;
        }
    }
    return best;
}

// The file's bytes if it's an .icns file, known by its first 4 bytes whatever
// its name, else empty.
std::vector<BYTE> ReadIcnsFile(std::wstring const& path) {
    std::vector<BYTE> bytes;
    winrt::file_handle file{CreateFileW(path.c_str(), GENERIC_READ,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    LARGE_INTEGER size{};
    char magic[4];
    DWORD read = 0;
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart < 8 ||
        size.QuadPart > kIcnsMaxFileSize || !ReadFile(file.get(), magic, 4, &read, nullptr) ||
        read != 4 || memcmp(magic, "icns", 4)) {
        return bytes;
    }
    bytes.resize((size_t)size.QuadPart);
    memcpy(bytes.data(), magic, 4);
    DWORD rest = (DWORD)bytes.size() - 4;
    if (!ReadFile(file.get(), bytes.data() + 4, rest, &read, nullptr) || read != rest) {
        bytes.clear();
    }
    return bytes;
}

// Decodes an image file (PNG, .icns, .ico, etc.), scaled to `px` on its longer
// side, into premultiplied BGRA pixels.
bool LoadImagePixels(std::wstring const& path, int px, int& outW, int& outH,
                     std::vector<BYTE>& outPixels) {
    outW = outH = 0;
    outPixels.clear();
    if (path.empty() || px <= 0) return false;
    bool ok = false;
    Try([&] {
        using winrt::check_hresult;
        winrt::com_ptr<IWICImagingFactory> factory;
        winrt::com_ptr<IWICStream> stream;
        winrt::com_ptr<IWICBitmapDecoder> decoder;
        winrt::com_ptr<IWICBitmapFrameDecode> frame;
        winrt::com_ptr<IWICFormatConverter> converter;
        winrt::com_ptr<IWICBitmapScaler> scaler;
        check_hresult(CoCreateInstance(kWICImagingFactoryId, nullptr, CLSCTX_INPROC_SERVER,
                                       kIWICImagingFactoryId, factory.put_void()));
        // An .icns file is decoded from its largest PNG, read from `icns`, which
        // is kept until the pixels are copied out.
        std::vector<BYTE> icns = ReadIcnsFile(path);
        if (!icns.empty()) {
            auto png = LargestIcnsPng(icns);
            if (png.empty()) {
                Wh_Log(L"No PNG in %s: older .icns files hold their images in formats "
                       L"Windows can't read",
                       path.c_str());
                return;
            }
            check_hresult(factory->CreateStream(stream.put()));
            check_hresult(
                stream->InitializeFromMemory(const_cast<BYTE*>(png.data()), (DWORD)png.size()));
            check_hresult(factory->CreateDecoderFromStream(
                stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()));
        } else {
            check_hresult(factory->CreateDecoderFromFilename(
                path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put()));
        }
        // A file with several sizes, like an .ico file, gives its best one. In
        // others, frames are all one size (an animation's), so the first stays.
        UINT frames = 0, chosen = 0;
        if (SUCCEEDED(decoder->GetFrameCount(&frames)) && frames > 1) {
            int64_t bestRank = std::numeric_limits<int64_t>::min();
            for (UINT i = 0; i < std::min(frames, 32u); i++) {
                winrt::com_ptr<IWICBitmapFrameDecode> candidate;
                UINT w = 0, h = 0;
                if (FAILED(decoder->GetFrame(i, candidate.put())) ||
                    FAILED(candidate->GetSize(&w, &h)) || !w || !h) {
                    continue;
                }
                int64_t rank = SideRank(std::max(w, h));
                if (rank > bestRank) {
                    bestRank = rank;
                    chosen = i;
                }
            }
        }
        check_hresult(decoder->GetFrame(chosen, frame.put()));

        UINT width = 0, height = 0;
        check_hresult(frame->GetSize(&width, &height));
        if (!width || !height) winrt::throw_hresult(E_FAIL);
        double k = (double)px / std::max(width, height);
        UINT outWidth = std::max(1u, (UINT)std::lround(width * k));
        UINT outHeight = std::max(1u, (UINT)std::lround(height * k));

        // Premultiplied before scaling, so edges don't get dark fringes.
        check_hresult(factory->CreateFormatConverter(converter.put()));
        check_hresult(converter->Initialize(frame.get(), kWICPixelFormat32bppPBGRA,
                                            WICBitmapDitherTypeNone, nullptr, 0,
                                            WICBitmapPaletteTypeCustom));
        check_hresult(factory->CreateBitmapScaler(scaler.put()));
        if (FAILED(scaler->Initialize(converter.get(), outWidth, outHeight, kWICHighQualityCubic))) {
            check_hresult(scaler->Initialize(converter.get(), outWidth, outHeight,
                                             WICBitmapInterpolationModeFant));
        }
        std::vector<BYTE> pixels((size_t)outWidth * outHeight * 4);
        check_hresult(scaler->CopyPixels(nullptr, outWidth * 4, (UINT)pixels.size(), pixels.data()));
        outW = (int)outWidth;
        outH = (int)outHeight;
        outPixels = std::move(pixels);
        ok = true;
    }, L"Icon image");
    return ok;
}

std::vector<BYTE> DecodeBase64Chunks(std::span<std::string_view const> chunks) {
    size_t totalChars = 0;
    for (auto sv : chunks) totalChars += sv.size();
    std::vector<BYTE> out;
    out.reserve((totalChars * 3) / 4 + 4);
    int val = 0, valb = -8;
    for (auto sv : chunks) {
        for (unsigned char c : sv) {
            int d = -1;
            if (c >= 'A' && c <= 'Z') d = c - 'A';
            else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
            else if (c >= '0' && c <= '9') d = c - '0' + 52;
            else if (c == '+') d = 62;
            else if (c == '/') d = 63;
            else if (c == '=') break;
            else continue;
            val = (val << 6) | d;
            valb += 6;
            if (valb >= 0) {
                out.push_back((BYTE)((val >> valb) & 0xFF));
                valb -= 8;
            }
        }
    }
    return out;
}

bool LoadImagePixelsFromMemory(BYTE const* data, size_t len, int px, int& outW, int& outH,
                               std::vector<BYTE>& outPixels) {
    outW = outH = 0;
    outPixels.clear();
    if (!data || len < 8 || px <= 0) return false;
    bool ok = false;
    Try([&] {
        using winrt::check_hresult;
        winrt::com_ptr<IWICImagingFactory> factory;
        winrt::com_ptr<IWICStream> stream;
        winrt::com_ptr<IWICBitmapDecoder> decoder;
        winrt::com_ptr<IWICBitmapFrameDecode> frame;
        winrt::com_ptr<IWICFormatConverter> converter;
        winrt::com_ptr<IWICBitmapScaler> scaler;
        check_hresult(CoCreateInstance(kWICImagingFactoryId, nullptr, CLSCTX_INPROC_SERVER,
                                       kIWICImagingFactoryId, factory.put_void()));
        check_hresult(factory->CreateStream(stream.put()));
        check_hresult(stream->InitializeFromMemory(const_cast<BYTE*>(data), (DWORD)len));
        check_hresult(factory->CreateDecoderFromStream(
            stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()));
        check_hresult(decoder->GetFrame(0, frame.put()));

        UINT width = 0, height = 0;
        check_hresult(frame->GetSize(&width, &height));
        if (!width || !height) winrt::throw_hresult(E_FAIL);
        double k = (double)px / std::max(width, height);
        UINT outWidth = std::max(1u, (UINT)std::lround(width * k));
        UINT outHeight = std::max(1u, (UINT)std::lround(height * k));

        check_hresult(factory->CreateFormatConverter(converter.put()));
        check_hresult(converter->Initialize(frame.get(), kWICPixelFormat32bppPBGRA,
                                            WICBitmapDitherTypeNone, nullptr, 0,
                                            WICBitmapPaletteTypeCustom));
        check_hresult(factory->CreateBitmapScaler(scaler.put()));
        if (FAILED(scaler->Initialize(converter.get(), outWidth, outHeight, kWICHighQualityCubic))) {
            check_hresult(scaler->Initialize(converter.get(), outWidth, outHeight,
                                             WICBitmapInterpolationModeFant));
        }
        std::vector<BYTE> pixels((size_t)outWidth * outHeight * 4);
        check_hresult(scaler->CopyPixels(nullptr, outWidth * 4, (UINT)pixels.size(), pixels.data()));
        outW = (int)outWidth;
        outH = (int)outHeight;
        outPixels = std::move(pixels);
        ok = true;
    }, L"Builtin image");
    return ok;
}


// =============================================================================
// WALLPAPER CHAMELEON TINT (Cached Dominant Accent Extractor)
// =============================================================================

struct WallpaperChameleonCache {
    std::wstring path;
    uint64_t mtime = 0;
    bool valid = false;
    uint8_t rgb[3]{128, 128, 128};
};
std::mutex g_chameleonMutex;
WallpaperChameleonCache g_chameleonCache;

bool SystemUsesLightThemeReg() {
    DWORD val = 1, sz = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
        return val != 0;
    }
    return false;
}

std::wstring ResolveCurrentWallpaperPath() {
    WCHAR buf[MAX_PATH * 2]{};
    if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, ARRAYSIZE(buf), buf, 0) && buf[0]) {
        DWORD attrs = GetFileAttributesW(buf);
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            return buf;
        }
    }
    WCHAR appData[MAX_PATH * 2]{};
    DWORD n = ExpandEnvironmentStringsW(L"%APPDATA%", appData, ARRAYSIZE(appData));
    if (n > 1 && n < ARRAYSIZE(appData)) {
        std::wstring fallback(appData, n - 1);
        while (!fallback.empty() && (fallback.back() == L'\\' || fallback.back() == L'/')) {
            fallback.pop_back();
        }
        fallback += L"\\Microsoft\\Windows\\Themes\\TranscodedWallpaper";
        DWORD attrs = GetFileAttributesW(fallback.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            return fallback;
        }
    }
    return {};
}

bool ExtractVibrantRgbFromPbgra(std::vector<BYTE> const& px, int w, int h, uint8_t outRgb[3]) {
    if (w <= 0 || h <= 0 || px.size() < (size_t)w * h * 4) return false;
    struct Bucket {
        double weight = 0, r = 0, g = 0, b = 0;
    };
    std::array<Bucket, 24> buckets{};
    double avgR = 0, avgG = 0, avgB = 0;
    int total = 0, vivid = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            BYTE const* p = &px[((size_t)y * w + x) * 4];
            if (p[3] < 40) continue;
            float af = p[3] / 255.0f;
            float r = std::min(255.0f, p[2] / af);
            float g = std::min(255.0f, p[1] / af);
            float b = std::min(255.0f, p[0] / af);
            avgR += r; avgG += g; avgB += b;
            total++;
            float maxC = std::max({r, g, b});
            float minC = std::min({r, g, b});
            if (maxC < 38.0f) continue;
            float sat = (maxC - minC) / maxC;
            float val = maxC / 255.0f;
            if (sat < 0.18f || val < 0.14f) continue;
            vivid++;
            float d = maxC - minC;
            float hue = 0.0f;
            if (maxC == r) hue = (g - b) / d + (g < b ? 6.0f : 0.0f);
            else if (maxC == g) hue = (b - r) / d + 2.0f;
            else hue = (r - g) / d + 4.0f;
            int idx = ((int)std::floor(hue * 4.0f) % 24 + 24) % 24;
            double wgt = (0.35 + 0.65 * sat) * sat * (0.35 + 0.65 * val);
            buckets[idx].weight += wgt;
            buckets[idx].r += r * wgt;
            buckets[idx].g += g * wgt;
            buckets[idx].b += b * wgt;
        }
    }
    if (total == 0) return false;
    auto clampB = [](double v) { return (uint8_t)std::clamp((int)std::lround(v), 0, 255); };
    if (vivid >= std::max(12, total / 30)) {
        int best = 0;
        double bestScore = 0;
        for (int i = 0; i < 24; ++i) {
            double sc = buckets[i].weight + 0.5 * buckets[(i + 23) % 24].weight +
                        0.5 * buckets[(i + 1) % 24].weight;
            if (sc > bestScore) {
                bestScore = sc;
                best = i;
            }
        }
        double sumW = 0, sumR = 0, sumG = 0, sumB = 0;
        for (int off : {-1, 0, 1}) {
            auto const& bk = buckets[(best + off + 24) % 24];
            sumW += bk.weight;
            sumR += bk.r;
            sumG += bk.g;
            sumB += bk.b;
        }
        if (sumW > 0.0) {
            outRgb[0] = clampB(sumR / sumW);
            outRgb[1] = clampB(sumG / sumW);
            outRgb[2] = clampB(sumB / sumW);
            return true;
        }
    }
    outRgb[0] = clampB(avgR / total);
    outRgb[1] = clampB(avgG / total);
    outRgb[2] = clampB(avgB / total);
    return true;
}

bool GetWallpaperChameleonRgb(uint8_t outRgb[3]) {
    if (g_isShellHost || g_isAppProcess) return false;
    std::wstring path = ResolveCurrentWallpaperPath();
    if (path.empty()) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    uint64_t mtime = 0;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        mtime = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                fad.ftLastWriteTime.dwLowDateTime;
    }
    {
        std::lock_guard lock(g_chameleonMutex);
        if (g_chameleonCache.valid && g_chameleonCache.path == path &&
            g_chameleonCache.mtime == mtime) {
            for (int i = 0; i < 3; ++i) outRgb[i] = g_chameleonCache.rgb[i];
            return true;
        }
    }
    int w = 0, h = 0;
    std::vector<BYTE> px;
    if (!LoadImagePixels(path, 160, w, h, px)) return false;
    uint8_t rgb[3]{};
    if (!ExtractVibrantRgbFromPbgra(px, w, h, rgb)) return false;
    {
        std::lock_guard lock(g_chameleonMutex);
        g_chameleonCache.path = std::move(path);
        g_chameleonCache.mtime = mtime;
        for (int i = 0; i < 3; ++i) g_chameleonCache.rgb[i] = rgb[i];
        g_chameleonCache.valid = true;
    }
    for (int i = 0; i < 3; ++i) outRgb[i] = rgb[i];
    return true;
}

bool PollWallpaperChameleonChanged() {
    if (!g_settings.dockChameleon || g_isShellHost || g_isAppProcess) return false;
    std::wstring path = ResolveCurrentWallpaperPath();
    if (path.empty()) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    uint64_t mtime = 0;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        mtime = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                fad.ftLastWriteTime.dwLowDateTime;
    }
    bool same = false;
    {
        std::lock_guard lock(g_chameleonMutex);
        same = g_chameleonCache.valid && g_chameleonCache.path == path &&
               g_chameleonCache.mtime == mtime;
    }
    if (same) return false;
    uint8_t dummy[3]{};
    return GetWallpaperChameleonRgb(dummy);
}

void ApplyWallpaperChameleon(Look& look) {
    if (look.background == Background::None) return;
    uint8_t wall[3]{};
    if (!GetWallpaperChameleonRgb(wall)) return;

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
        base[0] = 36; base[1] = 38; base[2] = 44;
    }

    float t = std::clamp(g_settings.dockChameleonStrength / 100.0f, 0.1f, 1.0f) * 0.85f;
    for (int i = 0; i < 3; ++i) {
        // Keep light glass airy pastel and dark glass rich & moody so icons & dots stay legible.
        float target = isLight ? (wall[i] * 0.62f + 245.0f * 0.38f)
                               : (wall[i] * 0.64f + 22.0f * 0.36f);
        look.color[i] = (uint8_t)std::clamp((int)std::lround(base[i] * (1.0f - t) + target * t), 0, 255);
    }
    look.background = Background::Custom;
}

// An image file (PNG, .icns, or any format Windows reads), scaled to `px` on its
// longer side, decoded synchronously (XAML's own decoding is asynchronous).
wuxm::ImageSource LoadImageFile(std::wstring const& path, int px) {
    int w = 0, h = 0;
    std::vector<BYTE> pixels;
    if (!LoadImagePixels(path, px, w, h, pixels)) return nullptr;
    wuxm::ImageSource result{nullptr};
    Try([&] { result = BitmapFromPixels(w, h, pixels); }, L"Icon image");
    return result;
}

// Scales premultiplied BGRA pixels with the same WIC HighQualityCubic filter as
// LoadImagePixels so generated squircles match .ico pack icons in edge smoothness
// when XAML displays them at rest (avoiding >2x GPU bilinear downscale aliasing).
bool ScalePixelsWIC(std::vector<BYTE> const& src, int srcW, int srcH, int dstW, int dstH,
                    std::vector<BYTE>& dst) {
    dst.clear();
    if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0 ||
        src.size() < (size_t)srcW * srcH * 4) {
        return false;
    }
    bool ok = false;
    Try([&] {
        using winrt::check_hresult;
        winrt::com_ptr<IWICImagingFactory> factory;
        winrt::com_ptr<IWICBitmap> bitmap;
        winrt::com_ptr<IWICBitmapScaler> scaler;
        check_hresult(CoCreateInstance(kWICImagingFactoryId, nullptr, CLSCTX_INPROC_SERVER,
                                       kIWICImagingFactoryId, factory.put_void()));
        check_hresult(factory->CreateBitmapFromMemory(
            (UINT)srcW, (UINT)srcH, kWICPixelFormat32bppPBGRA, (UINT)srcW * 4, (UINT)src.size(),
            const_cast<BYTE*>(src.data()), bitmap.put()));
        check_hresult(factory->CreateBitmapScaler(scaler.put()));
        if (FAILED(scaler->Initialize(bitmap.get(), (UINT)dstW, (UINT)dstH,
                                      kWICHighQualityCubic))) {
            check_hresult(scaler->Initialize(bitmap.get(), (UINT)dstW, (UINT)dstH,
                                             WICBitmapInterpolationModeFant));
        }
        std::vector<BYTE> pixels((size_t)dstW * dstH * 4);
        check_hresult(
            scaler->CopyPixels(nullptr, (UINT)dstW * 4, (UINT)pixels.size(), pixels.data()));
        dst = std::move(pixels);
        ok = true;
    }, L"Icon scale");
    return ok;
}


// ---- Custom Background Image Engine (Focal-Anchored Aspect-Fill + Blur) ----
// Decodes images via WIC once per (path, mtime) and crops on demand around the
// normalized focal anchor (cropX, cropY, cropZoom) so resizing any surface
// reveals/crops naturally without stretching or distortion.

struct CachedBgSource {
    std::wstring path;
    uint64_t mtime = 0;
    int w = 0, h = 0;
    std::vector<BYTE> pixels;
};

std::mutex g_bgSourceMutex;
[[clang::no_destroy]] std::list<CachedBgSource> g_bgSourceCache;

bool LoadCachedBgSource(std::wstring const& path, int& outW, int& outH,
                        std::vector<BYTE>& outPixels) {
    outW = outH = 0;
    outPixels.clear();
    if (path.empty()) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) ||
        (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }
    uint64_t mtime = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                     fad.ftLastWriteTime.dwLowDateTime;
    {
        std::lock_guard lock(g_bgSourceMutex);
        for (auto it = g_bgSourceCache.begin(); it != g_bgSourceCache.end(); ++it) {
            if (it->path == path && it->mtime == mtime) {
                outW = it->w;
                outH = it->h;
                outPixels = it->pixels;
                g_bgSourceCache.splice(g_bgSourceCache.begin(), g_bgSourceCache, it);
                return outW > 0 && outH > 0;
            }
        }
    }
    int w = 0, h = 0;
    std::vector<BYTE> px;
    if (!LoadImagePixels(path, 1920, w, h, px) || w <= 0 || h <= 0) return false;
    {
        std::lock_guard lock(g_bgSourceMutex);
        g_bgSourceCache.remove_if([&](CachedBgSource const& c) { return c.path == path; });
        g_bgSourceCache.push_front({path, mtime, w, h, px});
        while (g_bgSourceCache.size() > 3) g_bgSourceCache.pop_back();
    }
    outW = w;
    outH = h;
    outPixels = std::move(px);
    return true;
}

void ComputeFocalCropRect(int srcW, int srcH, float dstAspect, int cropX1000, int cropY1000,
                          int cropZoom100, float& outX, float& outY, float& outW, float& outH) {
    float sw = (float)std::max(1, srcW);
    float sh = (float)std::max(1, srcH);
    float asp = std::clamp(dstAspect, 0.05f, 40.0f);
    float zoom = std::clamp(cropZoom100 / 100.0f, 1.0f, 4.0f);

    float maxW = sw, maxH = sh;
    if (sw / sh > asp) {
        maxH = sh;
        maxW = sh * asp;
    } else {
        maxW = sw;
        maxH = sw / asp;
    }
    float rw = std::clamp(maxW / zoom, std::min(2.0f, sw), sw);
    float rh = std::clamp(maxH / zoom, std::min(2.0f, sh), sh);

    float fx = std::clamp(cropX1000 / 1000.0f, 0.0f, 1.0f);
    float fy = std::clamp(cropY1000 / 1000.0f, 0.0f, 1.0f);
    float x = fx * sw - rw * 0.5f;
    float y = fy * sh - rh * 0.5f;
    x = std::clamp(x, 0.0f, std::max(0.0f, sw - rw));
    y = std::clamp(y, 0.0f, std::max(0.0f, sh - rh));
    outX = x;
    outY = y;
    outW = rw;
    outH = rh;
}

void FastBoxBlurPbgra(std::vector<BYTE>& px, int w, int h, int radius) {
    if (radius < 1 || w < 2 || h < 2 || px.size() < (size_t)w * h * 4) return;
    radius = std::min(radius, 48);
    std::vector<BYTE> tmp(px.size());
    int win = 2 * radius + 1;
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < h; y++) {
            BYTE const* src = &px[(size_t)y * w * 4];
            BYTE* dst = &tmp[(size_t)y * w * 4];
            int s0 = 0, s1 = 0, s2 = 0, s3 = 0;
            for (int k = -radius; k <= radius; k++) {
                int cx = std::clamp(k, 0, w - 1) * 4;
                s0 += src[cx + 0]; s1 += src[cx + 1]; s2 += src[cx + 2]; s3 += src[cx + 3];
            }
            for (int x = 0; x < w; x++) {
                int dx = x * 4;
                dst[dx + 0] = (BYTE)(s0 / win);
                dst[dx + 1] = (BYTE)(s1 / win);
                dst[dx + 2] = (BYTE)(s2 / win);
                dst[dx + 3] = (BYTE)(s3 / win);
                int addX = std::min(x + radius + 1, w - 1) * 4;
                int subX = std::max(x - radius, 0) * 4;
                s0 += src[addX + 0] - src[subX + 0];
                s1 += src[addX + 1] - src[subX + 1];
                s2 += src[addX + 2] - src[subX + 2];
                s3 += src[addX + 3] - src[subX + 3];
            }
        }
        for (int x = 0; x < w; x++) {
            int s0 = 0, s1 = 0, s2 = 0, s3 = 0;
            for (int k = -radius; k <= radius; k++) {
                int cy = (std::clamp(k, 0, h - 1) * w + x) * 4;
                s0 += tmp[cy + 0]; s1 += tmp[cy + 1]; s2 += tmp[cy + 2]; s3 += tmp[cy + 3];
            }
            for (int y = 0; y < h; y++) {
                int dy = (y * w + x) * 4;
                px[dy + 0] = (BYTE)(s0 / win);
                px[dy + 1] = (BYTE)(s1 / win);
                px[dy + 2] = (BYTE)(s2 / win);
                px[dy + 3] = (BYTE)(s3 / win);
                int addY = (std::min(y + radius + 1, h - 1) * w + x) * 4;
                int subY = (std::max(y - radius, 0) * w + x) * 4;
                s0 += tmp[addY + 0] - tmp[subY + 0];
                s1 += tmp[addY + 1] - tmp[subY + 1];
                s2 += tmp[addY + 2] - tmp[subY + 2];
                s3 += tmp[addY + 3] - tmp[subY + 3];
            }
        }
    }
}

bool EnsureGdiplus();

bool RenderFocalBgImage(BgImageSpec const& spec, int dstW, int dstH, std::vector<BYTE>& outPbgra,
                        bool applyOpacity = true, float* outAvgLum = nullptr) {
    outPbgra.clear();
    if (!spec.Active() || dstW <= 1 || dstH <= 1 || !EnsureGdiplus()) return false;
    int srcW = 0, srcH = 0;
    std::vector<BYTE> srcPx;
    if (!LoadCachedBgSource(spec.path, srcW, srcH, srcPx)) return false;

    float rx = 0, ry = 0, rw = 0, rh = 0;
    ComputeFocalCropRect(srcW, srcH, (float)dstW / (float)dstH, spec.cropX, spec.cropY,
                         spec.cropZoom, rx, ry, rw, rh);

    outPbgra.assign((size_t)dstW * dstH * 4, 0);
    {
        namespace gp = Gdiplus;
        gp::Bitmap srcBmp(srcW, srcH, srcW * 4, PixelFormat32bppPARGB, srcPx.data());
        gp::Bitmap dstBmp(dstW, dstH, dstW * 4, PixelFormat32bppPARGB, outPbgra.data());
        gp::Graphics g(&dstBmp);
        g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::ImageAttributes attrs;
        attrs.SetWrapMode(gp::WrapModeTileFlipXY);
        g.DrawImage(&srcBmp, gp::RectF(0.0f, 0.0f, (gp::REAL)dstW, (gp::REAL)dstH),
                    rx, ry, rw, rh, gp::UnitPixel, &attrs);
    }

    if (spec.blur > 0) {
        float maxR = std::clamp(std::min((float)dstW, (float)dstH) * 0.26f, 10.0f, 48.0f);
        float frac = std::pow(std::clamp(spec.blur / 100.0f, 0.0f, 1.0f), 0.85f);
        int blurR = std::max(1, (int)std::lround(maxR * frac));
        FastBoxBlurPbgra(outPbgra, dstW, dstH, blurR);
    }

    if (outAvgLum) {
        double lumSum = 0.0;
        int samples = 0;
        int stepX = std::max(1, dstW / 16);
        int stepY = std::max(1, dstH / 8);
        for (int y = 0; y < dstH; y += stepY) {
            for (int x = 0; x < dstW; x += stepX) {
                BYTE const* p = &outPbgra[((size_t)y * dstW + x) * 4];
                if (p[3] > 20) {
                    float a = p[3] / 255.0f;
                    lumSum += (0.299 * (p[2] / a) + 0.587 * (p[1] / a) + 0.114 * (p[0] / a)) / 255.0;
                    samples++;
                }
            }
        }
        *outAvgLum = samples > 0 ? (float)(lumSum / samples) : 0.5f;
    }

    int effOp = spec.EffectiveOpacity();
    if (applyOpacity && effOp < 100) {
        for (size_t i = 0; i < outPbgra.size(); i += 4) {
            outPbgra[i + 0] = (BYTE)(outPbgra[i + 0] * effOp / 100);
            outPbgra[i + 1] = (BYTE)(outPbgra[i + 1] * effOp / 100);
            outPbgra[i + 2] = (BYTE)(outPbgra[i + 2] * effOp / 100);
            outPbgra[i + 3] = (BYTE)(outPbgra[i + 3] * effOp / 100);
        }
    }
    return true;
}

// Fast cached perceptual luminance (0 = pitch black, 1 = pure white) for the
// cropped focal region of `spec` at `aspect`, used for auto light/dark ink contrast.
struct BgLumCacheEntry {
    std::wstring path;
    int aspectBucket = 10;
    int cropX = 500, cropY = 500, cropZoom = 100;
    float lum = 0.5f;
};
std::mutex g_bgLumMutex;
[[clang::no_destroy]] std::list<BgLumCacheEntry> g_bgLumCache;

bool SampleBgImageIsLight(BgImageSpec const& spec, float aspect, bool& outIsLight) {
    if (!spec.Active()) return false;
    int ab = std::clamp((int)std::lround(std::clamp(aspect, 0.2f, 20.0f) * 10.0f), 2, 200);
    {
        std::lock_guard lock(g_bgLumMutex);
        for (auto const& e : g_bgLumCache) {
            if (e.path == spec.path && e.aspectBucket == ab && e.cropX == spec.cropX &&
                e.cropY == spec.cropY && e.cropZoom == spec.cropZoom) {
                outIsLight = (e.lum > 0.54f);
                return true;
            }
        }
    }
    int srcW = 0, srcH = 0;
    std::vector<BYTE> srcPx;
    if (!LoadCachedBgSource(spec.path, srcW, srcH, srcPx)) return false;
    float rx = 0, ry = 0, rw = 0, rh = 0;
    ComputeFocalCropRect(srcW, srcH, aspect, spec.cropX, spec.cropY, spec.cropZoom, rx, ry, rw, rh);
    int x0 = std::clamp((int)std::floor(rx), 0, srcW - 1);
    int y0 = std::clamp((int)std::floor(ry), 0, srcH - 1);
    int x1 = std::clamp((int)std::ceil(rx + rw), x0 + 1, srcW);
    int y1 = std::clamp((int)std::ceil(ry + rh), y0 + 1, srcH);
    int stepX = std::max(1, (x1 - x0) / 24);
    int stepY = std::max(1, (y1 - y0) / 16);
    double sum = 0.0;
    int cnt = 0;
    for (int y = y0; y < y1; y += stepY) {
        for (int x = x0; x < x1; x += stepX) {
            BYTE const* p = &srcPx[((size_t)y * srcW + x) * 4];
            if (p[3] > 24) {
                float a = p[3] / 255.0f;
                sum += (0.299 * (p[2] / a) + 0.587 * (p[1] / a) + 0.114 * (p[0] / a)) / 255.0;
                cnt++;
            }
        }
    }
    float lum = cnt > 0 ? (float)(sum / cnt) : 0.5f;
    {
        std::lock_guard lock(g_bgLumMutex);
        g_bgLumCache.push_front({spec.path, ab, spec.cropX, spec.cropY, spec.cropZoom, lum});
        while (g_bgLumCache.size() > 32) g_bgLumCache.pop_back();
    }
    outIsLight = (lum > 0.54f);
    return true;
}

// Clamps normalized focal coordinates (0..1000) to the true movable range for the
// given source dimensions, target aspect, and zoom so readouts never drift when locked.
void ClampFocalCoords(int srcW, int srcH, float dstAspect, int cropZoom100, int& cropX, int& cropY) {
    float sw = (float)std::max(1, srcW);
    float sh = (float)std::max(1, srcH);
    float asp = std::clamp(dstAspect, 0.05f, 40.0f);
    float zoom = std::clamp(cropZoom100 / 100.0f, 1.0f, 4.0f);
    float maxW = (sw / sh > asp) ? (sh * asp) : sw;
    float maxH = (sw / sh > asp) ? sh : (sw / asp);
    float rw = std::clamp(maxW / zoom, std::min(2.0f, sw), sw);
    float rh = std::clamp(maxH / zoom, std::min(2.0f, sh), sh);
    float minFx = (rw * 0.5f) / sw;
    float maxFx = 1.0f - minFx;
    float minFy = (rh * 0.5f) / sh;
    float maxFy = 1.0f - minFy;
    int loX = std::clamp((int)std::lround(minFx * 1000.0f), 0, 500);
    int hiX = std::clamp((int)std::lround(maxFx * 1000.0f), 500, 1000);
    int loY = std::clamp((int)std::lround(minFy * 1000.0f), 0, 500);
    int hiY = std::clamp((int)std::lround(maxFy * 1000.0f), 500, 1000);
    cropX = (loX >= hiX) ? 500 : std::clamp(cropX, loX, hiX);
    cropY = (loY >= hiY) ? 500 : std::clamp(cropY, loY, hiY);
}

// Pixels to load an icon drawn `scale` times the icon size at, fully magnified.
int MagnifiedPixels(wux::UIElement const& el, float scale) {
    double dpiScale = 1;
    Try([&] {
        if (auto root = el.XamlRoot()) dpiScale = root.RasterizationScale();
    });
    return (int)std::ceil(std::ceil(g_size.icon * g_settings.scale) * scale * dpiScale);
}

