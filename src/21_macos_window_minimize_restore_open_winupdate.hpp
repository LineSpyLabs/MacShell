// =============================================================================
// MACOS WINDOW MINIMIZE, RESTORE, OPEN & CLOSE ANIMATIONS
// =============================================================================

#ifndef DWMWA_EXTENDED_FRAME_BOUNDS
#define DWMWA_EXTENDED_FRAME_BOUNDS 9
#endif

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 2
#endif

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace MacGenie {

constexpr GUID kCLSID_CUIAutomation8 = {
    0xe22ad333, 0xb25f, 0x460c, {0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9}};
constexpr GUID kCLSID_CUIAutomation = {
    0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
constexpr GUID kIID_IUIAutomation = {
    0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};

constexpr float kPi = 3.14159265f;
// Mesh tile-count bounds for the modern engine (Potassiumuncher's v1.5 update:
// resolution is now a user setting instead of a fixed 20x20 grid).
constexpr int TILE_COUNT_MIN = 8;
constexpr int TILE_COUNT_MAX = 96;
constexpr int TILE_COUNT_DEFAULT = 35;
constexpr int COMPAT_TASKBAR_HEIGHT = 70;
constexpr int COMPAT_ICON_SIZE = 33;
// Close-animation completion marker for a held ShowWindowAsync(SW_HIDE).
constexpr UINT MACGENIE_ASYNC_HIDE = (WM_APP + 0x4A1);

// Ported from Potassiumuncher's genie engine (github.com/Potassiumuncher).
struct Geometry { float x, y, width, height; };

typedef LRESULT (WINAPI *DefWindowProcW_t)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
DefWindowProcW_t DefWindowProcW_Original;

typedef LRESULT (WINAPI *DefFrameProcW_t)(HWND hWnd, HWND hWndMDIClient, UINT uMsg,
                                          WPARAM wParam, LPARAM lParam);
DefFrameProcW_t DefFrameProcW_Original;

typedef LRESULT (WINAPI *DispatchMessageW_t)(const MSG* lpMsg);
DispatchMessageW_t DispatchMessageW_Original;

typedef HRESULT (WINAPI *DwmSetWindowAttribute_t)(HWND hwnd, DWORD dwAttribute,
                                                  LPCVOID pvAttribute, DWORD cbAttribute);
DwmSetWindowAttribute_t DwmSetWindowAttribute_Original;

typedef BOOL (WINAPI *DestroyWindow_t)(HWND hWnd);
DestroyWindow_t DestroyWindow_Original;

typedef BOOL (WINAPI *ShowWindow_t)(HWND hWnd, int nCmdShow);
ShowWindow_t ShowWindow_Original;

typedef BOOL (WINAPI *ShowWindowAsync_t)(HWND hWnd, int nCmdShow);
ShowWindowAsync_t ShowWindowAsync_Original;

typedef BOOL (WINAPI *SetWindowPlacement_t)(HWND hWnd, const WINDOWPLACEMENT* lpwndpl);
SetWindowPlacement_t SetWindowPlacement_Original;

typedef BOOL (WINAPI *CloseWindow_t)(HWND hWnd);
CloseWindow_t CloseWindow_Original;

typedef BOOL (WINAPI *SetWindowPos_t)(HWND hWnd, HWND hWndInsertAfter, int X, int Y,
                                      int cx, int cy, UINT uFlags);
SetWindowPos_t SetWindowPos_Original;

// Standard user32.dll restore entry points (hooked only inside explorer.exe).
typedef VOID (WINAPI *SwitchToThisWindow_t)(HWND hWnd, BOOL fUnknown);
SwitchToThisWindow_t SwitchToThisWindow_Original;

typedef BOOL (WINAPI *OpenIcon_t)(HWND hWnd);
OpenIcon_t OpenIcon_Original;

// Shared Direct2D factory (multi-threaded: several worker threads may render at
// once). Ported from Potassiumuncher's genie engine.
ID2D1Factory* g_d2dFactory = nullptr;

struct MacGenieAnimData {
    HWND hRealWnd;
    HBITMAP hBitmap;      // 32-bit top-down premultiplied DIB snapshot (w x h)
    void* pBits;          // its bits (fed straight to D2D CreateBitmap)
    RECT targetRect;      // the window's DWM extended-frame rect when anim started
    HMONITOR hMon;        // monitor the genie targets (window's when multi-monitor
                          // support is on, else the primary)
    int width;
    int height;
    int targetDockX;      // taskbar button X located via UI Automation
    int targetDockY;      // taskbar button center Y (for tall dock landing fix)
    BOOL hasTargetDockY;
    BOOL isRising;        // FALSE = minimize (flow in), TRUE = restore (flow out)
    LONG_PTR originalExStyle;
    BOOL hiddenByCloak;   // rising only: TRUE = hidden via DWM cloak (restore and
                          // launch paths), FALSE = via WS_EX_LAYERED + alpha 0
                          // (launch of a Firefox-family first window)
    HANDLE hFirstFrameShown; // falling only: event signaled once the ghost's first
                             // frame is composed; NULL when unused
    int durationMs;
    // Auto-hide "unhide" (deferred minimize) - Potassiumuncher's engine. Only used
    // on the DefWindowProcW SC_MINIMIZE path when the taskbar is set to auto-hide.
    BOOL requestedUnhide;
    HWND hNextApp;
    int  unhideDurationMs;
    BOOL deferredMinimize;
    // Close animation (MrCrustyToast). Falling only: the window flows to the
    // close-direction edge instead of the taskbar, and the teardown finishes the
    // close the hook held back (see closeMsg).
    BOOL isClosing;
    // How the teardown completes the close: WM_DESTROY = nothing (the hook lets
    // the held DestroyWindow / hide through once we're done), WM_CLOSE /
    // WM_SYSCOMMAND = repost that close, MACGENIE_ASYNC_HIDE = ShowWindowAsync(SW_HIDE).
    UINT closeMsg;
    // Z-order preservation: if a real overlapping app window is above hRealWnd
    // (hBlocker != NULL), start non-topmost below hBlocker so background windows
    // never jump over foreground ones; once hBlocker minimizes/hides, promote to
    // TOPMOST below any higher falling ghost so Show Desktop (WorkerW) can never
    // bury the animation behind the wallpaper.
    HWND hBlocker;
    BOOL isTopmost;
    BOOL isLaunch;
    int  effectStyle;
    int  resolvedEngine;
    float cornerRadius;   // physical-px Windows 11 corner radius baked into snapshot (0 = maximized/square)
};

struct MacGenieRestoreData {
    HWND     hWnd;
    LONG_PTR originalExStyle;
    BOOL     hiddenByCloak;
    BOOL     isAsync;
};

// Handed to MacGenieLaunchThread: the window, its TRUE pre-hide extended style
// (captured at the hook site, before any WS_EX_LAYERED was added) and how the hook
// hid it, so the worker can undo exactly that hide.
struct MacGenieLaunchData {
    HWND     hWnd;
    LONG_PTR originalExStyle;
    BOOL     hiddenByCloak;   // TRUE = DWM cloak, FALSE = WS_EX_LAYERED + alpha 0
};

// Cached snapshot for the restore animation. The DIB section owns pBits, so
// DeleteObject(hBmp) frees both. Snapshot model from Potassiumuncher's engine.
struct SnapCache { HBITMAP hBmp; void* pBits; int w; int h; uint64_t lastUsed; RECT rect; float cornerRadius; };

// Short-lived per-monitor cache of UI Automation taskbar buttons so a burst of
// simultaneous minimizes/restores (e.g. 3-finger swipe with 4-5 apps open) scans
// the taskbar tree once instead of once per window.
struct UiaTaskbarButton {
    std::wstring nameLower;
    RECT rect;
};
struct UiaButtonCacheEntry {
    ULONGLONG tickMs = 0;
    std::vector<UiaTaskbarButton> buttons;
};
static constexpr ULONGLONG MACGENIE_UIA_CACHE_TTL_MS = 350;
static constexpr size_t MACGENIE_MAX_SNAPSHOT_CACHE = 8;

// --- THE VAULTS ---
std::unordered_map<HWND, SnapCache> g_SnapshotCache;
uint64_t g_SnapshotSeq = 0;
std::unordered_map<HWND, int> g_IconPositions;            // per-window learned icon X
std::unordered_map<std::wstring, int> g_ProcessIconPositions; // per-process fallback
std::unordered_map<HMONITOR, UiaButtonCacheEntry> g_UiaButtonCache;
std::unordered_set<HWND> g_LaunchSeen;   // windows we've already shown/animated once
std::unordered_set<HWND> g_AnimActive;   // windows with a genie currently in flight
std::mutex g_CacheMutex;

// --- SETTINGS ---
std::atomic<int> g_durationMs{450};
std::atomic<bool> g_openAnimation{true};
std::atomic<bool> g_launchAnimation{true};
std::atomic<bool> g_multiMonitor{false};
std::atomic<int>  g_unhideDurationMs{450};
std::atomic<bool> g_unhideEnabled{true};
enum MacGenieEngine : int {
    MACGENIE_ENGINE_MODERN      = 0,
    MACGENIE_ENGINE_CLASSIC     = 1,
    MACGENIE_ENGINE_SCALE       = 2,
    MACGENIE_ENGINE_SUCTION     = 3,
    MACGENIE_ENGINE_MAGIC_LAMP  = 4,
    MACGENIE_ENGINE_ACCORDION   = 5,
    MACGENIE_ENGINE_CARD_TUCK   = 6,
    MACGENIE_ENGINE_LIQUID_DROP = 7,
    MACGENIE_ENGINE_TAPER       = 8,
    MACGENIE_ENGINE_RANDOM      = 9,
};
enum MacGenieMaxStyle : int {
    MACGENIE_MAX_MORPH       = 0,  // Silk Reveal
    MACGENIE_MAX_SPRING      = 1,  // Fluid Spring
    MACGENIE_MAX_ZOOM        = 2,  // Glass Lift
    MACGENIE_MAX_RANDOM      = 3,
};
enum MacGenieLaunchStyle : int {
    MACGENIE_LAUNCH_MATCH       = 0,
    MACGENIE_LAUNCH_POP         = 1,
    MACGENIE_LAUNCH_GLIDE       = 2,
    MACGENIE_LAUNCH_UNFOLD      = 3,
    MACGENIE_LAUNCH_FADE_ZOOM   = 4,
    MACGENIE_LAUNCH_GLITCH      = 5,
    MACGENIE_LAUNCH_FIRE        = 6,
    MACGENIE_LAUNCH_MELT        = 7,
    MACGENIE_LAUNCH_ORIGAMI     = 8,
    MACGENIE_LAUNCH_RIPPLE      = 9,
    MACGENIE_LAUNCH_BLINDS      = 10,
    MACGENIE_LAUNCH_SCANLINE    = 12,
    MACGENIE_LAUNCH_WHIRLPOOL   = 14,
    MACGENIE_LAUNCH_RANDOM      = 15,
    MACGENIE_LAUNCH_SUCTION     = 16,
    MACGENIE_LAUNCH_MAGIC_LAMP  = 17,
    MACGENIE_LAUNCH_ACCORDION   = 18,
    MACGENIE_LAUNCH_CARD_TUCK   = 19,
    MACGENIE_LAUNCH_LIQUID_DROP = 20,
    MACGENIE_LAUNCH_TAPER       = 21,
    MACGENIE_LAUNCH_MATRIX      = 22,
    MACGENIE_LAUNCH_TERMINAL    = 23,
    MACGENIE_LAUNCH_ANIME       = 24,
    MACGENIE_LAUNCH_SPIDERVERSE = 25,
    MACGENIE_LAUNCH_PIXEL_ART   = 26,
    MACGENIE_LAUNCH_RIFT        = 27,
    MACGENIE_LAUNCH_POLTERGEIST = 28,
    MACGENIE_LAUNCH_PHANTOM     = 29,
    MACGENIE_LAUNCH_MALWARE     = 30,
    MACGENIE_LAUNCH_CRUMPLE     = 31,
};
enum MacGenieCloseStyle : int {
    MACGENIE_CLOSE_MATCH       = 0,
    MACGENIE_CLOSE_SNAP        = 1,
    MACGENIE_CLOSE_POP         = 2,
    MACGENIE_CLOSE_TV          = 3,
    MACGENIE_CLOSE_SHATTER     = 4,
    MACGENIE_CLOSE_VORTEX      = 5,
    MACGENIE_CLOSE_FIRE        = 6,
    MACGENIE_CLOSE_GLITCH      = 7,
    MACGENIE_CLOSE_MELT        = 8,
    MACGENIE_CLOSE_ORIGAMI     = 9,
    MACGENIE_CLOSE_RIPPLE      = 10,
    MACGENIE_CLOSE_BLINDS      = 11,
    MACGENIE_CLOSE_SCANLINE    = 13,
    MACGENIE_CLOSE_WHIRLPOOL   = 15,
    MACGENIE_CLOSE_RANDOM      = 16,
    MACGENIE_CLOSE_SUCTION     = 17,
    MACGENIE_CLOSE_MAGIC_LAMP  = 18,
    MACGENIE_CLOSE_ACCORDION   = 19,
    MACGENIE_CLOSE_CARD_TUCK   = 20,
    MACGENIE_CLOSE_LIQUID_DROP = 21,
    MACGENIE_CLOSE_TAPER       = 22,
    MACGENIE_CLOSE_MATRIX      = 23,
    MACGENIE_CLOSE_TERMINAL    = 24,
    MACGENIE_CLOSE_ANIME           = 25,
    MACGENIE_CLOSE_SPIDERVERSE     = 26,
    MACGENIE_CLOSE_PIXEL_ART       = 27,
    MACGENIE_CLOSE_SHATTERED_GLASS = 28,
    MACGENIE_CLOSE_RIFT            = 29,
    MACGENIE_CLOSE_POLTERGEIST     = 30,
    MACGENIE_CLOSE_PHANTOM         = 31,
    MACGENIE_CLOSE_MALWARE         = 32,
    MACGENIE_CLOSE_CRUMPLE         = 33,
};
static std::atomic<int> g_lastRandomMinimize{-1};
static std::atomic<int> g_lastRandomRestore{-1};
static std::atomic<int> g_lastRandomMaximize{-1};
static std::atomic<int> g_lastRandomUnmaximize{-1};
static std::atomic<int> g_lastRandomLaunch{-1};
static std::atomic<int> g_lastRandomClose{-1};

std::atomic<int>  g_restoreStyle{-1};   // -1 = Match Minimize, 0..8 = specific, 9 = Random
std::atomic<int>  g_unmaxStyle{-1};     // -1 = Match Maximize, 0..2 = specific, 3 = Random
std::atomic<int>  g_minPoolMask{0x1FF};
std::atomic<int>  g_resPoolMask{0x1FF};
std::atomic<int>  g_maxPoolMask{0x7};
std::atomic<int>  g_unmaxPoolMask{0x7};
std::atomic<int>  g_launchPoolMask{0x0FFFFFFF};
std::atomic<int>  g_closePoolMask{0x3FFFFFFF};

static int MacGeniePickFromMask(const int* pool, int count, int mask,
                                std::atomic<int>& lastAtom, uint32_t salt) {
    int active[32];
    int activeN = 0;
    for (int i = 0; i < count && i < 32; ++i) {
        if (mask & (1 << i)) active[activeN++] = pool[i];
    }
    if (activeN == 0) {
        for (int i = 0; i < count && i < 32; ++i) active[activeN++] = pool[i];
    }
    if (activeN <= 1) {
        int picked = activeN == 1 ? active[0] : pool[0];
        lastAtom.store(picked, std::memory_order_relaxed);
        return picked;
    }
    uint32_t h = (uint32_t)(GetTickCount64() ^ (uint64_t)GetCurrentThreadId() ^ salt);
    h = (h ^ (h >> 16)) * 0x85EBCA6Bu;
    int idx = (int)(h % (uint32_t)activeN);
    int prev = lastAtom.load(std::memory_order_relaxed);
    if (active[idx] == prev) idx = (idx + 1) % activeN;
    lastAtom.store(active[idx], std::memory_order_relaxed);
    return active[idx];
}

static int MacGenieResolveMinimizeEngine(bool isRestore, int minEng, int resEng) {
    static constexpr int kPool[] = {
        MACGENIE_ENGINE_MODERN, MACGENIE_ENGINE_CLASSIC, MACGENIE_ENGINE_SCALE,
        MACGENIE_ENGINE_SUCTION, MACGENIE_ENGINE_MAGIC_LAMP, MACGENIE_ENGINE_ACCORDION,
        MACGENIE_ENGINE_CARD_TUCK, MACGENIE_ENGINE_LIQUID_DROP, MACGENIE_ENGINE_TAPER
    };
    constexpr int kN = (int)(sizeof(kPool) / sizeof(kPool[0]));
    if (isRestore && resEng >= 0) {
        if (resEng == MACGENIE_ENGINE_RANDOM) {
            return MacGeniePickFromMask(kPool, kN, g_resPoolMask.load(std::memory_order_relaxed),
                                        g_lastRandomRestore, 0x517CC1B7u);
        }
        return std::clamp(resEng, 0, (int)MACGENIE_ENGINE_TAPER);
    }
    if (minEng == MACGENIE_ENGINE_RANDOM) {
        return MacGeniePickFromMask(kPool, kN, g_minPoolMask.load(std::memory_order_relaxed),
                                    g_lastRandomMinimize, 0x27D4EB2Fu);
    }
    return std::clamp(minEng, 0, (int)MACGENIE_ENGINE_TAPER);
}

static int MacGenieResolveMaximizeStyle(bool isUnmax, int maxSt, int unmaxSt) {
    static constexpr int kPool[] = {
        MACGENIE_MAX_MORPH, MACGENIE_MAX_SPRING, MACGENIE_MAX_ZOOM
    };
    constexpr int kN = (int)(sizeof(kPool) / sizeof(kPool[0]));
    if (isUnmax && unmaxSt >= 0) {
        if (unmaxSt == MACGENIE_MAX_RANDOM) {
            return MacGeniePickFromMask(kPool, kN, g_unmaxPoolMask.load(std::memory_order_relaxed),
                                        g_lastRandomUnmaximize, 0x165667B1u);
        }
        return std::clamp(unmaxSt, 0, (int)MACGENIE_MAX_ZOOM);
    }
    if (maxSt == MACGENIE_MAX_RANDOM) {
        return MacGeniePickFromMask(kPool, kN, g_maxPoolMask.load(std::memory_order_relaxed),
                                    g_lastRandomMaximize, 0x94D049BBu);
    }
    return std::clamp(maxSt, 0, (int)MACGENIE_MAX_ZOOM);
}

static int MacGenieResolveLaunchStyle(int style) {
    if (style != MACGENIE_LAUNCH_RANDOM) return style;
    // Exact index order matching kAnimLaunchItems[]
    static constexpr int kPool[] = {
        MACGENIE_LAUNCH_POP, MACGENIE_LAUNCH_GLIDE, MACGENIE_LAUNCH_UNFOLD,
        MACGENIE_LAUNCH_FADE_ZOOM, MACGENIE_LAUNCH_SUCTION, MACGENIE_LAUNCH_MAGIC_LAMP,
        MACGENIE_LAUNCH_ACCORDION, MACGENIE_LAUNCH_CARD_TUCK, MACGENIE_LAUNCH_LIQUID_DROP,
        MACGENIE_LAUNCH_TAPER, MACGENIE_LAUNCH_GLITCH, MACGENIE_LAUNCH_FIRE,
        MACGENIE_LAUNCH_MELT, MACGENIE_LAUNCH_ORIGAMI, MACGENIE_LAUNCH_RIPPLE,
        MACGENIE_LAUNCH_BLINDS, MACGENIE_LAUNCH_SCANLINE, MACGENIE_LAUNCH_WHIRLPOOL,
        MACGENIE_LAUNCH_MATRIX, MACGENIE_LAUNCH_TERMINAL, MACGENIE_LAUNCH_ANIME,
        MACGENIE_LAUNCH_SPIDERVERSE, MACGENIE_LAUNCH_RIFT, MACGENIE_LAUNCH_PIXEL_ART,
        MACGENIE_LAUNCH_POLTERGEIST, MACGENIE_LAUNCH_PHANTOM,
        MACGENIE_LAUNCH_MALWARE, MACGENIE_LAUNCH_CRUMPLE
    };
    constexpr int kN = (int)(sizeof(kPool) / sizeof(kPool[0]));
    return MacGeniePickFromMask(kPool, kN, g_launchPoolMask.load(std::memory_order_relaxed),
                                g_lastRandomLaunch, 0x9E3779B9u);
}

static int MacGenieResolveCloseStyle(int style) {
    if (style != MACGENIE_CLOSE_RANDOM) return style;
    // Exact index order matching kAnimCloseItems[]
    static constexpr int kPool[] = {
        MACGENIE_CLOSE_SNAP, MACGENIE_CLOSE_POP, MACGENIE_CLOSE_TV,
        MACGENIE_CLOSE_SHATTER, MACGENIE_CLOSE_VORTEX, MACGENIE_CLOSE_SUCTION,
        MACGENIE_CLOSE_MAGIC_LAMP, MACGENIE_CLOSE_ACCORDION, MACGENIE_CLOSE_CARD_TUCK,
        MACGENIE_CLOSE_LIQUID_DROP, MACGENIE_CLOSE_TAPER, MACGENIE_CLOSE_FIRE,
        MACGENIE_CLOSE_GLITCH, MACGENIE_CLOSE_MELT, MACGENIE_CLOSE_ORIGAMI,
        MACGENIE_CLOSE_RIPPLE, MACGENIE_CLOSE_BLINDS, MACGENIE_CLOSE_SCANLINE,
        MACGENIE_CLOSE_WHIRLPOOL, MACGENIE_CLOSE_MATRIX, MACGENIE_CLOSE_TERMINAL,
        MACGENIE_CLOSE_ANIME, MACGENIE_CLOSE_SPIDERVERSE, MACGENIE_CLOSE_RIFT,
        MACGENIE_CLOSE_PIXEL_ART, MACGENIE_CLOSE_SHATTERED_GLASS,
        MACGENIE_CLOSE_POLTERGEIST, MACGENIE_CLOSE_PHANTOM,
        MACGENIE_CLOSE_MALWARE, MACGENIE_CLOSE_CRUMPLE
    };
    constexpr int kN = (int)(sizeof(kPool) / sizeof(kPool[0]));
    return MacGeniePickFromMask(kPool, kN, g_closePoolMask.load(std::memory_order_relaxed),
                                g_lastRandomClose, 0xA5B35705u);
}

static void MacGenieHoldPreviewFrame(int holdMs) {
    int remaining = holdMs;
    while (remaining > 0 && !g_unloading.load(std::memory_order_relaxed)) {
        int chunk = remaining < 20 ? remaining : 20;
        Sleep(chunk);
        remaining -= chunk;
    }
}
// Animation style: Modern Direct2D genie, Classic strip genie, or macOS Scale.
std::atomic<int>  g_engine{MACGENIE_ENGINE_MODERN};
std::atomic<bool> g_maxAnimation{true};
std::atomic<int>  g_maxStyle{MACGENIE_MAX_MORPH};
std::atomic<int>  g_maxDurationMs{260};
std::atomic<int>  g_launchStyle{MACGENIE_LAUNCH_MATCH};
std::atomic<int>  g_launchDurationMs{320};
std::atomic<int>  g_closeStyle{MACGENIE_CLOSE_MATCH};
std::atomic<int>  g_closeDurationMs{380};
std::atomic<int>  g_effectIntensity{100};
// Fast ease-out curve on restore/launch for snappier responsiveness.
std::atomic<bool> g_punchyRestore{true};
std::atomic<bool> g_dragWobble{false};
// Mesh resolution of the modern engine (Potassiumuncher's tile-count setting).
std::atomic<int> g_tileCount{TILE_COUNT_DEFAULT};
// Close animation (MrCrustyToast): on by default; hide-as-close off by default.
std::atomic<bool> g_closeAnimation{true};
std::atomic<bool> g_hideAsClose{false};
std::atomic<int>  g_closeDirection{2};   // 0 = left, 1 = right, 2 = up, 3 = down
// Lowercased entries of the "Excluded programs" setting. Guarded by g_CacheMutex
// (written only from LoadSettings, read once per animation start).
std::vector<std::wstring> g_ExcludedPrograms;

// --- UNLOAD COORDINATION ---
// Windhawk unmaps the mod DLL right after Wh_ModUninit returns, so a worker thread
// still running mod code at that point (even just its function epilogue) would
// crash its host process. Every worker is started through MacGenieSpawnWorker,
// which keeps its handle and refuses new workers once g_unloading is set (checked
// under the same lock). Wh_ModBeforeUninit sets the flag, the workers notice it
// and wind down, and Wh_ModUninit - which runs after the hooks are disabled, so no
// new worker can appear - joins every handle before the DLL goes away. The join
// doesn't pump messages (that could re-enter hooks), and no worker sends a message
// to the unloading thread once g_unloading is set.
std::atomic<bool> g_unloading{false};
std::mutex g_WorkerThreadsMutex;
std::vector<HANDLE> g_WorkerThreads;

// Returns false (nothing started) when unloading or CreateThread fails; callers
// then undo their hide exactly as on any other failed start.
static bool MacGenieSpawnWorker(LPTHREAD_START_ROUTINE proc, void* param) {
    std::lock_guard<std::mutex> lock(g_WorkerThreadsMutex);
    if (g_unloading.load(std::memory_order_relaxed)) return false;
    // Drop handles of workers that already finished.
    for (size_t i = g_WorkerThreads.size(); i-- > 0;) {
        if (WaitForSingleObject(g_WorkerThreads[i], 0) == WAIT_OBJECT_0) {
            CloseHandle(g_WorkerThreads[i]);
            g_WorkerThreads.erase(g_WorkerThreads.begin() + i);
        }
    }
    HANDLE hThread = CreateThread(NULL, 0, proc, param, 0, NULL);
    if (!hThread) return false;
    g_WorkerThreads.push_back(hThread);
    return true;
}

std::atomic<bool> g_enabled{true};
std::atomic<int> g_lastSettingsSig{-1};

void EnsureSettingsFresh() {
    int sig = Wh_GetIntValue(L"mg_sig", 0);
    if (sig == g_lastSettingsSig.load(std::memory_order_relaxed)) return;
    g_lastSettingsSig.store(sig, std::memory_order_relaxed);

    g_enabled.store(Wh_GetIntValue(L"mg_enabled", 1) != 0, std::memory_order_relaxed);
    int eng = Wh_GetIntValue(L"mg_style", 0);
    if (eng < 0 || eng > MACGENIE_ENGINE_RANDOM) eng = 0;
    g_engine.store(eng, std::memory_order_relaxed);
    int rEng = Wh_GetIntValue(L"mg_restoreStyle", -1);
    if (rEng < -1 || rEng > MACGENIE_ENGINE_RANDOM) rEng = -1;
    g_restoreStyle.store(rEng, std::memory_order_relaxed);

    int ms = Wh_GetIntValue(L"mg_duration", 450);
    if (ms < 50) ms = 50;
    if (ms > 2000) ms = 2000;
    g_durationMs.store(ms, std::memory_order_relaxed);

    g_openAnimation.store(Wh_GetIntValue(L"mg_open", 1) != 0, std::memory_order_relaxed);
    g_maxAnimation.store(Wh_GetIntValue(L"mg_maxAnim", 1) != 0, std::memory_order_relaxed);
    int mStyle = Wh_GetIntValue(L"mg_maxStyle", 0);
    if (mStyle < 0 || mStyle > MACGENIE_MAX_RANDOM) mStyle = 0;
    g_maxStyle.store(mStyle, std::memory_order_relaxed);
    int umStyle = Wh_GetIntValue(L"mg_unmaxStyle", -1);
    if (umStyle < -1 || umStyle > MACGENIE_MAX_RANDOM) umStyle = -1;
    g_unmaxStyle.store(umStyle, std::memory_order_relaxed);
    int maxDur = Wh_GetIntValue(L"mg_maxDur", 260);
    g_maxDurationMs.store(std::clamp(maxDur, 80, 1000), std::memory_order_relaxed);

    g_launchAnimation.store(Wh_GetIntValue(L"mg_launch", 1) != 0, std::memory_order_relaxed);
    int lStyle = Wh_GetIntValue(L"mg_launchStyle", 0);
    if (lStyle < 0 || lStyle > MACGENIE_LAUNCH_CRUMPLE || lStyle == 11 || lStyle == 13) lStyle = 0;
    g_launchStyle.store(lStyle, std::memory_order_relaxed);
    int lDur = Wh_GetIntValue(L"mg_launchDur", 320);
    g_launchDurationMs.store(std::clamp(lDur, 80, 1200), std::memory_order_relaxed);

    g_closeAnimation.store(Wh_GetIntValue(L"mg_close", 1) != 0, std::memory_order_relaxed);
    int cStyle = Wh_GetIntValue(L"mg_closeStyle", 0);
    if (cStyle < 0 || cStyle > MACGENIE_CLOSE_CRUMPLE || cStyle == 12 || cStyle == 14) cStyle = 0;
    g_closeStyle.store(cStyle, std::memory_order_relaxed);
    int cDur = Wh_GetIntValue(L"mg_closeDur", 380);
    g_closeDurationMs.store(std::clamp(cDur, 80, 1500), std::memory_order_relaxed);

    int inten = Wh_GetIntValue(L"mg_intensity", 100);
    g_effectIntensity.store(std::clamp(inten, 30, 150), std::memory_order_relaxed);

    int dir = Wh_GetIntValue(L"mg_closeDir", 2);
    if (dir < 0 || dir > 3) dir = 2;
    g_closeDirection.store(dir, std::memory_order_relaxed);
    g_minPoolMask.store(Wh_GetIntValue(L"mg_minPoolMask", 0x1FF), std::memory_order_relaxed);
    g_resPoolMask.store(Wh_GetIntValue(L"mg_resPoolMask", 0x1FF), std::memory_order_relaxed);
    g_maxPoolMask.store(Wh_GetIntValue(L"mg_maxPoolMask", 0x7), std::memory_order_relaxed);
    g_unmaxPoolMask.store(Wh_GetIntValue(L"mg_unmaxPoolMask", 0x7), std::memory_order_relaxed);
    g_launchPoolMask.store(Wh_GetIntValue(L"mg_launchPoolMask", 0x0FFFFFFF), std::memory_order_relaxed);
    g_closePoolMask.store(Wh_GetIntValue(L"mg_closePoolMask", 0x3FFFFFFF), std::memory_order_relaxed);

    g_hideAsClose.store(Wh_GetIntValue(L"mg_hideAsClose", 0) != 0, std::memory_order_relaxed);
    g_multiMonitor.store(Wh_GetIntValue(L"mg_multiMon", 0) != 0, std::memory_order_relaxed);
    g_unhideEnabled.store(Wh_GetIntValue(L"mg_unhide", 1) != 0, std::memory_order_relaxed);

    int unhideMs = Wh_GetIntValue(L"mg_unhideMs", 450);
    if (unhideMs < 0) unhideMs = 0;
    if (unhideMs > 5000) unhideMs = 5000;
    g_unhideDurationMs.store(unhideMs, std::memory_order_relaxed);

    g_punchyRestore.store(Wh_GetIntValue(L"mg_punchy", 1) != 0, std::memory_order_relaxed);
    g_dragWobble.store(Wh_GetIntValue(L"mg_dragWobble", 0) != 0, std::memory_order_relaxed);

    int tiles = Wh_GetIntValue(L"mg_tiles", TILE_COUNT_DEFAULT);
    if (tiles < TILE_COUNT_MIN) tiles = TILE_COUNT_MIN;
    if (tiles > TILE_COUNT_MAX) tiles = TILE_COUNT_MAX;
    g_tileCount.store(tiles, std::memory_order_relaxed);

    WCHAR exBuf[2048]{};
    Wh_GetStringValue(L"mg_excluded", exBuf, ARRAYSIZE(exBuf));
    std::wstring rawStr(exBuf);
    std::vector<std::wstring> excluded;
    size_t pos = 0;
    while (pos < rawStr.size()) {
        size_t sep = rawStr.find_first_of(L";,|\r\n", pos);
        if (sep == std::wstring::npos) sep = rawStr.size();
        std::wstring_view part = std::wstring_view(rawStr).substr(pos, sep - pos);
        while (!part.empty() && iswspace(part.front())) part.remove_prefix(1);
        while (!part.empty() && iswspace(part.back())) part.remove_suffix(1);
        if (!part.empty()) {
            std::wstring s(part);
            std::transform(s.begin(), s.end(), s.begin(), ::towlower);
            excluded.push_back(std::move(s));
        }
        pos = sep + 1;
    }
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_ExcludedPrograms.swap(excluded);
    }
}

// TRUE if the process that OWNS hWnd is on the "Excluded programs" list. This is
// checked at the single animation choke point (StartMacGenieAnim), NOT via
// Windhawk's own exclusion list: that list only prevents the mod from being
// LOADED into a process, but this mod's hooks animate a window from whichever
// process manipulates it (Explorer's taskbar click, the shell, the app itself),
// so an app excluded there would still animate. Matching the window's owning
// process here respects the exclusion no matter where the trigger came from.
bool MacGenieIsExcluded(HWND hWnd) {
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        if (g_ExcludedPrograms.empty()) return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (!pid) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    WCHAR path[MAX_PATH];
    DWORD len = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(hProc, 0, path, &len) != 0;
    CloseHandle(hProc);
    if (!ok) return false;

    std::wstring full = path;
    std::transform(full.begin(), full.end(), full.begin(), ::towlower);
    size_t slash = full.find_last_of(L"\\/");
    std::wstring base = (slash == std::wstring::npos) ? full : full.substr(slash + 1);
    std::wstring baseNoExt = base;
    if (baseNoExt.size() > 4 && baseNoExt.compare(baseNoExt.size() - 4, 4, L".exe") == 0) {
        baseNoExt.resize(baseNoExt.size() - 4);
    }

    std::lock_guard<std::mutex> lock(g_CacheMutex);
    for (const std::wstring& e : g_ExcludedPrograms) {
        if (e == full || e == base || e == baseNoExt) return true;
    }
    return false;
}

static HRESULT MacGenieCallDwmSetWindowAttribute(HWND hWnd, DWORD attr,
                                                 LPCVOID pvAttr, DWORD cbAttr) {
    if (DwmSetWindowAttribute_Original) {
        return DwmSetWindowAttribute_Original(hWnd, attr, pvAttr, cbAttr);
    }
    return DwmSetWindowAttribute(hWnd, attr, pvAttr, cbAttr);
}

void MacGenieSetDwmTransitions(HWND hWnd, BOOL enable) {
    if (!hWnd || !IsWindow(hWnd)) return;
    BOOL disable = !enable;
    MacGenieCallDwmSetWindowAttribute(hWnd, DWMWA_TRANSITIONS_FORCEDISABLED,
                                      &disable, sizeof(disable));
}

// Hide / show a window at the DWM level. A cloaked window is simply not rendered
// (frame included) while staying "visible" to Win32 and painting normally
// underneath, so a restore can happen invisibly under the genie with no
// layered-surface rebuild flash. Kept from MINE in preference to HIS's
// WS_EX_LAYERED + alpha 0 restore hide, which flashes the bare frame.
void MacGenieSetCloak(HWND hWnd, BOOL cloak) {
    if (!hWnd || !IsWindow(hWnd)) return;
    MacGenieCallDwmSetWindowAttribute(hWnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
}

// Temporarily switch the current thread to Per-Monitor DPI Aware v2 so
// GetWindowRect, GetMonitorInfoW, GetCursorPos, BitBlt, and CreateWindowExW
// (the layered ghost) all operate in true physical pixels matching DWM's
// DWMWA_EXTENDED_FRAME_BOUNDS — eliminating coordinate mismatch, clipping, and
// DWM ghost stretching inside DPI-unaware legacy apps like mmc.exe (Device Manager).
struct MacGenieScopedDpiAwareness {
    typedef HANDLE (WINAPI *SetThreadDpiAwarenessContext_t)(HANDLE);
    SetThreadDpiAwarenessContext_t pSet = nullptr;
    HANDLE prevCtx = nullptr;
    HANDLE activeCtx = nullptr;
    bool paused = false;

    MacGenieScopedDpiAwareness() {
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        if (!hUser32) return;
        pSet = (SetThreadDpiAwarenessContext_t)GetProcAddress(
            hUser32, "SetThreadDpiAwarenessContext");
        if (!pSet) return;
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)(intptr_t)-4
        // Fallback: DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE = (HANDLE)(intptr_t)-3
        activeCtx = (HANDLE)(intptr_t)-4;
        prevCtx = pSet(activeCtx);
        if (!prevCtx) {
            activeCtx = (HANDLE)(intptr_t)-3;
            prevCtx = pSet(activeCtx);
        }
    }

    void Pause() {
        if (!paused && pSet && prevCtx) {
            pSet(prevCtx);
            paused = true;
        }
    }

    void Resume() {
        if (paused && pSet && activeCtx) {
            pSet(activeCtx);
            paused = false;
        }
    }

    ~MacGenieScopedDpiAwareness() {
        if (!paused && pSet && prevCtx) pSet(prevCtx);
    }
};

static UINT MacGenieGetWindowDpi(HWND hWnd) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (!hUser32) return 0;
    typedef UINT (WINAPI *GetDpiForWindow_t)(HWND);
    auto pGetDpiForWindow = (GetDpiForWindow_t)GetProcAddress(hUser32, "GetDpiForWindow");
    return pGetDpiForWindow ? pGetDpiForWindow(hWnd) : 0;
}

static UINT MacGenieGetMonitorDpi(HMONITOR hMon) {
    using GetDpiForMonitor_t = HRESULT (WINAPI *)(HMONITOR, int, UINT*, UINT*);
    static GetDpiForMonitor_t pGetDpiForMonitor = []() -> GetDpiForMonitor_t {
        HMODULE hShcore = GetModuleHandleW(L"Shcore.dll");
        if (!hShcore) hShcore = LoadLibraryExW(L"Shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return hShcore ? (GetDpiForMonitor_t)GetProcAddress(hShcore, "GetDpiForMonitor") : nullptr;
    }();
    UINT dpiX = 96, dpiY = 96;
    if (pGetDpiForMonitor && hMon) pGetDpiForMonitor(hMon, 0, &dpiX, &dpiY);
    return dpiY ? dpiY : 96;
}

// Undo a rising caller's pre-animation hide (used whenever the animation can't run
// or is refused): uncloak or un-hide depending on how the window was hidden, and
// re-enable its DWM transitions.
static void MacGenieUndoRisingHide(HWND hWnd, LONG_PTR originalExStyle, BOOL cloakHidden) {
    if (cloakHidden) {
        MacGenieSetCloak(hWnd, FALSE);
    } else {
        SetLayeredWindowAttributes(hWnd, 0, 255, LWA_ALPHA);
        if (!(originalExStyle & WS_EX_LAYERED)) {
            LONG_PTR curEx = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
            if (curEx & WS_EX_LAYERED) {
                SetWindowLongPtrW(hWnd, GWL_EXSTYLE, curEx & ~WS_EX_LAYERED);
            }
        }
    }
    MacGenieSetDwmTransitions(hWnd, TRUE);
}

// Should we animate this window at all? Skip child / tiny windows so the effect
// only fires on real top-level windows. The size check stays on the placement /
// window rect; the animation geometry (below) uses the DWM extended frame bounds.
static bool MacGenieIsSettingsUiWindow(HWND hWnd) {
    if (!hWnd) return false;
    WCHAR cls[96];
    return GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) &&
           !wcscmp(cls, L"Windhawk_" WH_MOD_ID L"_SettingsUI");
}

static bool MacGenieIsOwnModWindow(HWND hWnd) {
    if (!hWnd) return false;
    WCHAR cls[96];
    if (!GetClassNameW(hWnd, cls, ARRAYSIZE(cls))) return false;
    return !wcscmp(cls, L"Windhawk_" WH_MOD_ID) ||
           !wcscmp(cls, L"Windhawk_" WH_MOD_ID L"_MacHud");
}

static bool MacGenieShouldAnimate(HWND hWnd) {
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed)) return false;
    if (!hWnd || MacGenieIsOwnModWindow(hWnd)) return false;
    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    if (style & WS_CHILD) return false;

    RECT r;
    if (IsIconic(hWnd)) {
        WINDOWPLACEMENT wp;
        wp.length = sizeof(wp);
        if (!GetWindowPlacement(hWnd, &wp)) return false;
        r = wp.rcNormalPosition;
    } else if (!GetWindowRect(hWnd, &r)) {
        return false;
    }
    if ((r.right - r.left) < 40 || (r.bottom - r.top) < 40) return false;
    return true;
}

// A real, top-level window with a title bar (skips child windows, tool windows,
// and borderless popups / menus / tooltips / splash screens).
static bool MacGenieIsLaunchWindow(HWND hWnd) {
    if (!hWnd) return false;
    if (GetAncestor(hWnd, GA_ROOT) != hWnd) return false;
    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    if (!(style & WS_CAPTION)) return false;
    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) return false;
    return MacGenieShouldAnimate(hWnd);
}

// -------------------------------------------------------------------------
// Direct2D genie renderer helpers - ported verbatim from Potassiumuncher's
// genie engine (github.com/Potassiumuncher).
// -------------------------------------------------------------------------

// Ported from Potassiumuncher's genie engine (github.com/Potassiumuncher).
static ID2D1PathGeometry* CreateQuadGeo(
    ID2D1Factory* factory,
    D2D1_POINT_2F p0, D2D1_POINT_2F p1,
    D2D1_POINT_2F p2, D2D1_POINT_2F p3)
{
    ID2D1PathGeometry* geo = nullptr;
    factory->CreatePathGeometry(&geo);
    if (!geo) return nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        if (sink) sink->Release();
        geo->Release();
        return nullptr;
    }
    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(p1);
    sink->AddLine(p2);
    sink->AddLine(p3);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    sink->Release();
    return geo;
}

// Ported from Potassiumuncher's genie engine (github.com/Potassiumuncher).
static D2D1_POINT_2F BloatPoint(D2D1_POINT_2F p, D2D1_POINT_2F c, float amount = 0.5f) {
    float dx = p.x - c.x; float dy = p.y - c.y;
    float len = sqrtf(dx*dx + dy*dy);
    if (len < 0.001f) return p;
    return D2D1::Point2F(p.x + (dx/len)*amount, p.y + (dy/len)*amount);
}

// Ported from Potassiumuncher's genie engine (github.com/Potassiumuncher).
HWND FindTaskbarForMonitor(HMONITOR hMon) {
    HWND hMainTray = FindWindowW(L"Shell_TrayWnd", NULL);
    HMONITOR mainMon = MonitorFromWindow(hMainTray, MONITOR_DEFAULTTOPRIMARY);
    if (hMon == mainMon || !hMon) return hMainTray;

    HWND hSecTray = NULL;
    while ((hSecTray = FindWindowExW(NULL, hSecTray, L"Shell_SecondaryTrayWnd", NULL)) != NULL) {
        if (MonitorFromWindow(hSecTray, MONITOR_DEFAULTTONULL) == hMon) {
            return hSecTray;
        }
    }
    return hMainTray;
}

// Ported from Potassiumuncher's genie engine (github.com/Potassiumuncher).
// Locates the app's taskbar button via UI Automation and returns its center X
// (falls back to fallbackX, then to the per-window / per-process learned cache).
// Runs on the hook (app UI) thread: CoInitializeEx(APARTMENTTHREADED) matches the
// typical GUI-thread apartment (S_FALSE) or reports RPC_E_CHANGED_MODE on an MTA
// thread; either way CoUninitialize is balanced only when we actually initialized.
int GetTaskbarButtonX(HWND hWndApp, int fallbackX, HMONITOR hMon,
                      int* outDockY = nullptr, BOOL* outHasDockY = nullptr) {
    int targetX = fallbackX;
    int targetY = 0;
    bool uiaFound = false;
    if (outHasDockY) *outHasDockY = FALSE;

    std::wstring procNameLower = L"";
    DWORD ownerPid = 0;
    GetWindowThreadProcessId(hWndApp, &ownerPid);
    if (ownerPid) {
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ownerPid);
        if (hProc) {
            WCHAR exePath[MAX_PATH] = {0};
            DWORD exePathLen = MAX_PATH;
            if (QueryFullProcessImageNameW(hProc, 0, exePath, &exePathLen)) {
                WCHAR* name = wcsrchr(exePath, L'\\');
                if (name) {
                    procNameLower = (name + 1);
                    size_t dotPos = procNameLower.find(L'.');
                    if (dotPos != std::wstring::npos) procNameLower = procNameLower.substr(0, dotPos);
                    std::transform(procNameLower.begin(), procNameLower.end(), procNameLower.begin(), ::towlower);
                }
            }
            CloseHandle(hProc);
        }
    }

    std::wstring processKey = procNameLower;
    if (!processKey.empty() && hMon) {
        processKey += L"_" + std::to_wstring(reinterpret_cast<size_t>(hMon));
    }

    // Reuse a fresh per-monitor UIA snapshot during multi-window bursts
    // (3-finger swipe down/up) to avoid repeating full COM tree walks back-to-back.
    std::vector<UiaTaskbarButton> buttons;
    bool cacheHit = false;
    const ULONGLONG nowTick = GetTickCount64();
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        auto it = g_UiaButtonCache.find(hMon);
        if (it != g_UiaButtonCache.end() &&
            (nowTick - it->second.tickMs) <= MACGENIE_UIA_CACHE_TTL_MS &&
            !it->second.buttons.empty()) {
            buttons = it->second.buttons;
            cacheHit = true;
        }
    }

    if (!cacheHit) {
        HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        bool coInit = (hr == S_OK || hr == S_FALSE);

        if (hr == S_OK || hr == S_FALSE || hr == RPC_E_CHANGED_MODE) {
            IUIAutomation* pAutomation = nullptr;
            HRESULT hrUia = CoCreateInstance(kCLSID_CUIAutomation8, NULL, CLSCTX_INPROC_SERVER, kIID_IUIAutomation, (void**)&pAutomation);
            if (FAILED(hrUia)) {
                hrUia = CoCreateInstance(kCLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER, kIID_IUIAutomation, (void**)&pAutomation);
            }

            if (SUCCEEDED(hrUia) && pAutomation) {
                HWND hTray = FindTaskbarForMonitor(hMon);
                if (hTray) {
                    IUIAutomationElement* pTrayElement = nullptr;
                    if (SUCCEEDED(pAutomation->ElementFromHandle(hTray, &pTrayElement)) && pTrayElement) {
                        IUIAutomationCondition* pButtonCond = nullptr;
                        IUIAutomationCondition* pListItemCond = nullptr;
                        IUIAutomationCondition* pOrCond = nullptr;

                        VARIANT varBtn; varBtn.vt = VT_I4; varBtn.lVal = UIA_ButtonControlTypeId;
                        pAutomation->CreatePropertyCondition(UIA_ControlTypePropertyId, varBtn, &pButtonCond);

                        VARIANT varList; varList.vt = VT_I4; varList.lVal = UIA_ListItemControlTypeId;
                        pAutomation->CreatePropertyCondition(UIA_ControlTypePropertyId, varList, &pListItemCond);

                        if (pButtonCond && pListItemCond) {
                            pAutomation->CreateOrCondition(pButtonCond, pListItemCond, &pOrCond);
                        }

                        IUIAutomationElementArray* pArray = nullptr;
                        if (pOrCond && SUCCEEDED(pTrayElement->FindAll(TreeScope_Descendants, pOrCond, &pArray)) && pArray) {
                            int length = 0;
                            pArray->get_Length(&length);

                            MONITORINFO mi = {0};
                            mi.cbSize = sizeof(MONITORINFO);
                            GetMonitorInfoW(hMon, &mi);
                            int monRight = mi.rcMonitor.right;

                            buttons.reserve(length > 0 ? (size_t)length : 0);
                            for (int i = 0; i < length; i++) {
                                IUIAutomationElement* pItem = nullptr;
                                if (SUCCEEDED(pArray->GetElement(i, &pItem)) && pItem) {
                                    BSTR name;
                                    if (SUCCEEDED(pItem->get_CurrentName(&name)) && name) {
                                        std::wstring uiaNameLower = name;
                                        SysFreeString(name);
                                        std::transform(uiaNameLower.begin(), uiaNameLower.end(), uiaNameLower.begin(), ::towlower);
                                        if (!uiaNameLower.empty()) {
                                            RECT bRect;
                                            if (SUCCEEDED(pItem->get_CurrentBoundingRectangle(&bRect)) &&
                                                bRect.right > bRect.left && bRect.left < monRight - 50) {
                                                buttons.push_back({ std::move(uiaNameLower), bRect });
                                            }
                                        }
                                    }
                                    pItem->Release();
                                }
                            }
                            pArray->Release();
                        }
                        if (pButtonCond) pButtonCond->Release();
                        if (pListItemCond) pListItemCond->Release();
                        if (pOrCond) pOrCond->Release();
                        pTrayElement->Release();
                    }
                }
                pAutomation->Release();
            }
            if (coInit) CoUninitialize();
        }

        if (!buttons.empty() && !g_unloading.load(std::memory_order_relaxed)) {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            g_UiaButtonCache[hMon] = { GetTickCount64(), buttons };
        }
    }

    if (!buttons.empty()) {
        WCHAR titleW[512] = {0};
        GetWindowTextW(hWndApp, titleW, 512);
        std::wstring titleLower = titleW;
        std::transform(titleLower.begin(), titleLower.end(), titleLower.begin(), ::towlower);

        std::wstring procHintLower = procNameLower;
        if (procNameLower == L"chrome") procHintLower = L"google chrome";
        else if (procNameLower == L"msedge") procHintLower = L"microsoft edge";
        else if (procNameLower == L"firefox") procHintLower = L"firefox";
        else if (procNameLower == L"brave") procHintLower = L"brave";
        else if (procNameLower == L"opera") procHintLower = L"opera";
        else if (procNameLower == L"vivaldi") procHintLower = L"vivaldi";

        // Pre-split title words (>= 4 chars) once instead of per taskbar button.
        std::vector<std::wstring> titleWords;
        std::wstring currentWord;
        for (wchar_t c : titleLower) {
            if (iswalnum(c)) {
                currentWord += c;
            } else {
                if (currentWord.length() >= 4) titleWords.push_back(currentWord);
                currentWord.clear();
            }
        }
        if (currentWord.length() >= 4) titleWords.push_back(currentWord);

        int bestScore = 0;
        for (const auto& btn : buttons) {
            const std::wstring& uiaNameLower = btn.nameLower;
            int score = 0;

            if (titleLower == uiaNameLower) score += 1000;
            if (!titleLower.empty() && titleLower.find(uiaNameLower) != std::wstring::npos) score += 500;
            if (!uiaNameLower.empty() && uiaNameLower.find(titleLower) != std::wstring::npos) score += 500;

            if (!procNameLower.empty() && uiaNameLower.find(procNameLower) != std::wstring::npos) score += 400;
            if (!procHintLower.empty() && procHintLower != procNameLower &&
                uiaNameLower.find(procHintLower) != std::wstring::npos) score += 900;

            for (const auto& w : titleWords) {
                if (uiaNameLower.find(w) != std::wstring::npos) score += 50;
            }

            if (uiaNameLower.find(L"start") != std::wstring::npos) score -= 500;
            if (uiaNameLower.find(L"search") != std::wstring::npos) score -= 500;
            if (uiaNameLower.find(L"task view") != std::wstring::npos) score -= 500;
            if (uiaNameLower.find(L"widgets") != std::wstring::npos) score -= 500;

            if (score > bestScore) {
                bestScore = score;
                targetX = btn.rect.left + (btn.rect.right - btn.rect.left) / 2;
                targetY = btn.rect.top + (btn.rect.bottom - btn.rect.top) / 2;
                uiaFound = true;
            }
        }
    }

    std::lock_guard<std::mutex> lock(g_CacheMutex);
    if (uiaFound) {
        g_IconPositions[hWndApp] = targetX;
        if (!processKey.empty()) {
            if (g_ProcessIconPositions.size() >= 128 && !g_ProcessIconPositions.count(processKey)) {
                g_ProcessIconPositions.erase(g_ProcessIconPositions.begin());
            }
            g_ProcessIconPositions[processKey] = targetX;
        }
        if (outDockY && outHasDockY) {
            *outDockY = targetY;
            *outHasDockY = TRUE;
        }
    } else if (g_IconPositions.count(hWndApp)) {
        targetX = g_IconPositions[hWndApp];
    } else if (!processKey.empty() && g_ProcessIconPositions.count(processKey)) {
        targetX = g_ProcessIconPositions[processKey];
    }

    return targetX;
}

// Close animation teardown, run by both render threads once the genie is done
// (MrCrustyToast). The hook that started a close keeps the real window cloaked;
// how the close is completed depends on what the hook held back:
//  - WM_DESTROY: nothing here - the DestroyWindow / hide hook is waiting for this
//    thread to finish and then lets the app's call through itself;
//  - MACGENIE_ASYNC_HIDE: perform the app's ShowWindowAsync(SW_HIDE) now;
//  - WM_CLOSE / WM_SYSCOMMAND: repost the swallowed close with a bypass marker.
// The window is uncloaked once it is gone or hidden (or after a bounded wait, e.g.
// when the app showed a "save changes?" prompt and the close was cancelled).
// While unloading, the held close is still completed - posted plainly, since the
// hooks are going away and will no longer intercept it - and the cloak undone.
static void MacGenieFinishClose(MacGenieAnimData* data) {
    HWND hWnd = data->hRealWnd;
    if (!IsWindow(hWnd)) return;
    if (g_unloading.load(std::memory_order_relaxed)) {
        MacGenieSetCloak(hWnd, FALSE);
        MacGenieSetDwmTransitions(hWnd, TRUE);
        RemovePropW(hWnd, L"GenieCloseAnimating");
        RemovePropW(hWnd, L"GenieCloseBypass");
        if (data->closeMsg == MACGENIE_ASYNC_HIDE) {
            if (ShowWindowAsync_Original) ShowWindowAsync_Original(hWnd, SW_HIDE);
            else ::ShowWindowAsync(hWnd, SW_HIDE);
        } else if (data->closeMsg == WM_SYSCOMMAND) {
            PostMessageW(hWnd, WM_SYSCOMMAND, SC_CLOSE, 0);
        } else if (data->closeMsg == WM_CLOSE) {
            PostMessageW(hWnd, WM_CLOSE, 0, 0);
        }
        return;
    }
    if (data->closeMsg == WM_DESTROY) return;

    SetPropW(hWnd, L"GenieCloseHandled", (HANDLE)1);
    int waitSteps;
    if (data->closeMsg == MACGENIE_ASYNC_HIDE) {
        if (ShowWindowAsync_Original) ShowWindowAsync_Original(hWnd, SW_HIDE);
        else ::ShowWindowAsync(hWnd, SW_HIDE);
        waitSteps = 50;
    } else {
        SetPropW(hWnd, L"GenieCloseBypass", (HANDLE)1);
        if (data->closeMsg == WM_SYSCOMMAND) {
            PostMessageW(hWnd, WM_SYSCOMMAND, SC_CLOSE, 0);
        } else {
            PostMessageW(hWnd, WM_CLOSE, 0, 0);
        }
        waitSteps = 200;
    }
    auto isStillVisibleOnScreen = [](HWND w) -> bool {
        if (!IsWindow(w) || !IsWindowVisible(w)) return false;
        UINT c = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &c, sizeof(c))) &&
            (c & ~(UINT)DWM_CLOAKED_APP)) {
            return false;
        }
        return true;
    };
    for (int i = 0; i < waitSteps && isStillVisibleOnScreen(hWnd) &&
                    !g_unloading.load(std::memory_order_relaxed); ++i) {
        Sleep(10);
    }
    if (IsWindow(hWnd)) {
        MacGenieSetCloak(hWnd, FALSE);
        RemovePropW(hWnd, L"GenieCloseAnimating");
        MacGenieSetDwmTransitions(hWnd, TRUE);
        // Still visible on screen: the app cancelled the close (e.g. "close all tabs?"
        // -> No). Re-arm so the next close of this window animates again.
        if (isStillVisibleOnScreen(hWnd)) {
            RemovePropW(hWnd, L"GenieCloseHandled");
            RemovePropW(hWnd, L"GenieCloseBypass");
        } else {
            // Hidden or shell-cloaked (e.g. ApplicationFrameWindow / Settings):
            // allow the launch genie to run again if the host reuses this HWND.
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            g_LaunchSeen.erase(hWnd);
        }
    }
}

// Run by both render threads when they couldn't set up rendering (out of memory /
// GDI objects, or nothing of the canvas on screen): no frame is drawn and the
// common teardown completes the operation. A minimize hook waiting on the
// first-frame event is released by the teardown itself, after DWM transitions
// are back on, so the system animation plays instead. A close hook only cloaks
// the window once that event fires, so release it here and hold the close for
// the animation's length - the same order as a played genie, so
// MacGenieFinishClose never uncloaks before the hook has cloaked.
static void MacGenieSkipRender(MacGenieAnimData* data) {
    if (!data->isClosing || !data->hFirstFrameShown) return;
    SetEvent(data->hFirstFrameShown);
    // Chunked so an unload (which joins this thread) never waits it out.
    int remaining = data->durationMs;
    while (remaining > 0 && !g_unloading.load(std::memory_order_relaxed)) {
        int chunk = remaining < 20 ? remaining : 20;
        Sleep(chunk);
        remaining -= chunk;
    }
}

// Ported from Potassiumuncher's genie engine (github.com/Potassiumuncher).
// The macOS "lamp" curve: maps a mesh vertex (tx,ty in 0..1) at progress p to its
// warped screen position, given the window rect w and the taskbar icon rect i.
static void CalculateLampVertexMacOS(float tx, float ty, float p, const Geometry& w, const Geometry& i, float *outX, float *outY) {
    float split = 0.3f;
    float k = (p <= split) ? (p / split) : 1.0f;
    float j = (p > split) ? ((p - split) / (1.0f - split)) : 0.0f;

    float expandHeight = (i.y - w.y - w.height);
    float fullHeight = (i.y - w.y) - (expandHeight * (1.0f - k));
    float height = fullHeight - (j * fullHeight);

    float y = ty * height;
    float x = tx * (i.width) + tx * (w.width - i.width) * (1.0f - j) * (1.0f - ty) + tx * (w.width - i.width) * (1.0f - k) * ty;

    float offsetX = (i.x - w.x) * (y / (fullHeight + 0.1f)) * k + (i.x - w.x) * j;
    float offsetY = i.y - w.y - height - (expandHeight * (1.0f - k));

    float effectX = sinf(((height - y) / fullHeight) * 2.0f * kPi + kPi) * (w.x + w.width * tx - (i.x + i.width * tx)) / 7.0f * k;

    *outX = w.x + x + offsetX + effectX;
    *outY = w.y + y + offsetY;
}

// The lamp curve assumes the target is BELOW the window. For a target above it (a
// close toward the top edge, a top taskbar, a side edge with the window in the
// lower half) evaluate it in vertically mirrored space and mirror the result back;
// otherwise the window sweeps past itself and the snapshot plays upside down.
static void CalculateLampVertex(float tx, float ty, float p, const Geometry& w,
                                const Geometry& i, float* outX, float* outY) {
    if (i.y + i.height * 0.5f >= w.y + w.height * 0.5f) {
        CalculateLampVertexMacOS(tx, ty, p, w, i, outX, outY);
        return;
    }
    Geometry wm = { w.x, -(w.y + w.height), w.width, w.height };
    Geometry im = { i.x, -(i.y + i.height), i.width, i.height };
    float yM;
    CalculateLampVertexMacOS(tx, 1.0f - ty, p, wm, im, outX, &yM);
    *outY = -yM;
}

// Shared by both engines: union of the monitors involved (the window's own
// monitor and the monitor the genie funnels to). With Multi-monitor support off
// (the default) data->hMon is the primary monitor, so a window sitting on a
// secondary display still needs its own monitor in the union or the canvas would
// collapse onto the primary and clip the first half of the animation.
static RECT GetGenieMonitorUnion(const RECT& winRect, HMONITOR hDockMon) {
    RECT winMon;
    HMONITOR hWinMon = MonitorFromRect(&winRect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO wmi = {0};
    wmi.cbSize = sizeof(wmi);
    if (hWinMon && GetMonitorInfoW(hWinMon, &wmi)) {
        winMon = wmi.rcMonitor;
    } else {
        winMon = winRect;
    }

    RECT dockMon;
    MONITORINFO dmi = {0};
    dmi.cbSize = sizeof(dmi);
    if (hDockMon && GetMonitorInfoW(hDockMon, &dmi)) {
        dockMon = dmi.rcMonitor;
    } else {
        dockMon = winMon;
    }

    RECT u;
    u.left   = (winMon.left   < dockMon.left)   ? winMon.left   : dockMon.left;
    u.top    = (winMon.top    < dockMon.top)    ? winMon.top    : dockMon.top;
    u.right  = (winMon.right  > dockMon.right)  ? winMon.right  : dockMon.right;
    u.bottom = (winMon.bottom > dockMon.bottom) ? winMon.bottom : dockMon.bottom;
    return u;
}

// Shared by both engines: clamp a proposed canvas rect to the union of the
// monitors involved, then re-expand it so it can never clip the window rect or
// the dock target column away. The monitor clamp only trims the box to the
// screens actually used; it must never cut geometry the animation draws.
static void ClampGenieCanvas(int& left, int& top, int& right, int& bottom,
                             const RECT& winRect, int dockX, const RECT& monUnion) {
    if (left   < monUnion.left)   left   = monUnion.left;
    if (right  > monUnion.right)  right  = monUnion.right;
    if (top    < monUnion.top)    top    = monUnion.top;
    if (bottom > monUnion.bottom) bottom = monUnion.bottom;

    if (left  > winRect.left)  left  = winRect.left;
    if (right < winRect.right) right = winRect.right;
    if (top   > winRect.top)   top   = winRect.top;
    if (bottom < winRect.bottom) bottom = winRect.bottom;
    if (left  > dockX - 16)    left  = dockX - 16;   // iGeom is dockX ± 11
    if (right < dockX + 16)    right = dockX + 16;
}

// Largest snapshot or canvas the genie will allocate: 64 MPixels (256 MB at 32
// bits). Far above any real monitor setup (two 8K screens side by side fit), so
// it only stops pathological sizes - e.g. a huge window, which the hook then
// handles with the system animation instead.
static const long long MACGENIE_MAX_CANVAS_PIXELS = 64LL * 1024 * 1024;

// Shared by both engines, after ClampGenieCanvas: drop the parts of the canvas
// that lie outside the virtual screen. No monitor can show them, and both
// renderers already clip whatever falls outside the canvas, so on-screen output
// is unchanged - but a window parked far off-screen no longer asks for a canvas
// spanning tens of thousands of pixels (gigabytes of DIB). Returns false when
// nothing visible is left or the canvas is still over the cap; the caller then
// skips rendering.
static bool ClipGenieCanvasToDesktop(int& left, int& top, int& right, int& bottom) {
    const int vsLeft = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vsTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vsWidth = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vsHeight = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vsWidth > 0 && vsHeight > 0) {
        if (left   < vsLeft)            left   = vsLeft;
        if (top    < vsTop)             top    = vsTop;
        if (right  > vsLeft + vsWidth)  right  = vsLeft + vsWidth;
        if (bottom > vsTop + vsHeight)  bottom = vsTop + vsHeight;
    }
    if (right <= left || bottom <= top) return false;
    return (long long)(right - left) * (bottom - top) <= MACGENIE_MAX_CANVAS_PIXELS;
}

static bool MacGenieIsDesktopOrShellClass(const WCHAR* cls) {
    static const WCHAR* const kShellClasses[] = {
        L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
        L"XamlExplorerHostIslandWindow", L"Windows.UI.Core.CoreWindow",
        L"NotifyIconOverflowWindow", L"TopLevelWindowForOverflowXamlIsland",
        L"TaskListThumbnailWnd", L"MultitaskingViewFrame", L"ForegroundStaging",
        L"EdgeUiInputTopWndClass", L"Shell_InputSwitchTopLevelWindow",
        L"DummyDWMListenerWindow", L"IME", L"MSCTFIME UI",
        L"Xaml_WindowedPopupClass", L"ToolTip",
        L"Windows.Internal.Shell.TabProxyWindow",
    };
    for (const WCHAR* c : kShellClasses) {
        if (_wcsicmp(cls, c) == 0) return true;
    }
    return false;
}

static bool MacGenieIsRealBlockingAppWindow(HWND w, const RECT& refRect) {
    if (!w || !IsWindow(w) || !IsWindowVisible(w) || IsIconic(w)) return false;
    if (GetPropW(w, L"MacGenieGhost") != nullptr) return false;

    UINT cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return false;
    }

    LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)) return false;

    if (ex & WS_EX_LAYERED) {
        BYTE alpha = 255;
        DWORD flags = 0;
        if (GetLayeredWindowAttributes(w, nullptr, &alpha, &flags) &&
            (flags & LWA_ALPHA) && alpha == 0) {
            return false;
        }
    }

    WCHAR cls[128];
    if (!GetClassNameW(w, cls, ARRAYSIZE(cls)) || MacGenieIsDesktopOrShellClass(cls)) {
        return false;
    }

    RECT wr;
    if (!GetWindowRect(w, &wr)) return false;
    if ((wr.right - wr.left) < 100 || (wr.bottom - wr.top) < 100) return false;

    RECT inter;
    return IntersectRect(&inter, &refRect, &wr) != FALSE;
}

// Find the nearest real, visible, overlapping app window sitting directly above
// hRef in Z-order (ignoring desktop WorkerW/Progman, taskbars, overlays, cloaked
// windows, and our own ghosts).
static HWND MacGenieFindAppBlockerAbove(HWND hRef, const RECT& refRect) {
    HWND prev = GetWindow(hRef, GW_HWNDPREV);
    while (prev) {
        if (prev != hRef && MacGenieIsRealBlockingAppWindow(prev, refRect)) {
            return prev;
        }
        prev = GetWindow(prev, GW_HWNDPREV);
    }
    return NULL;
}

// Cross-process check: returns true if ANY process currently has a live genie
// ghost window animating hRealWnd (stamped with MacGenieTargetHwnd). GetPropW
// works across UIPI in both directions, preventing double animations on elevated
// apps like Windhawk or multi-process hosts like ApplicationFrameHost / Explorer.
static bool MacGenieIsRisingCancelled(HWND hRealWnd) {
    return hRealWnd && GetPropW(hRealWnd, L"GenieCancelRising") != nullptr;
}

// Rising animations ONLY abort if the window is destroyed, explicitly hidden (SW_HIDE),
// or actually Closing (WM_CLOSE/DestroyWindow). Minimizing (IsIconic / GenieQueueMinimize
// from 3-finger swipe down, Win+D, Win+M, Win+Down, or minimize button) NEVER aborts a
// rising animation midway — it lets the opening animation complete 100% smoothly and then
// chains seamlessly into the full minimize animation at teardown!
static bool MacGenieShouldAbortRisingFrame(HWND hRealWnd) {
    if (!hRealWnd) return false;
    if (MacGenieIsRisingCancelled(hRealWnd)) return true;
    if (!IsWindow(hRealWnd)) return true;
    if (!IsWindowVisible(hRealWnd) && !IsIconic(hRealWnd)) return true;
    return false;
}

struct MacGenieGhostTargetSearch { HWND target; bool ignoreRising; bool onlyRising; HWND foundHwnd; };

static BOOL CALLBACK MacGenieCheckGhostTarget(HWND w, LPARAM lp) {
    MacGenieGhostTargetSearch* s = (MacGenieGhostTargetSearch*)lp;
    if (GetPropW(w, L"MacGenieTargetHwnd") == (HANDLE)s->target) {
        bool isRis = (GetPropW(w, L"MacGenieGhostRising") != nullptr);
        if (s->ignoreRising && isRis) return TRUE;
        if (s->onlyRising && !isRis) return TRUE;
        s->foundHwnd = w;
        return FALSE;
    }
    return TRUE;
}

static bool MacGenieHasActiveGhostFor(HWND hRealWnd, bool ignoreRising = false) {
    if (!hRealWnd) return false;
    MacGenieGhostTargetSearch search = { hRealWnd, ignoreRising, false, NULL };
    EnumWindows(MacGenieCheckGhostTarget, (LPARAM)&search);
    return search.foundHwnd != NULL;
}

static HWND MacGenieFindRisingGhostFor(HWND hRealWnd) {
    if (!hRealWnd) return NULL;
    MacGenieGhostTargetSearch search = { hRealWnd, false, true, NULL };
    EnumWindows(MacGenieCheckGhostTarget, (LPARAM)&search);
    return search.foundHwnd;
}

// Called by ALL minimize hooks (ShowWindow, ShowWindowAsync, SetWindowPlacement,
// CloseWindow, DefWindowProcW SC_MINIMIZE, DefFrameProcW SC_MINIMIZE): if an
// opening/restore animation is currently playing or pending for hWnd, DO NOT abort it
// or start a competing minimize animation. Instead stamp GenieQueueMinimize and let
// Windows minimize silently behind the hidden window; once the rising animation reaches
// 100%, MacGenieHandleRisingTeardown chains directly into the full minimize animation!
static bool MacGenieTryQueueMinimizeDuringRise(HWND hRealWnd) {
    if (!hRealWnd || !IsWindow(hRealWnd)) return false;
    bool risingInFlight = (GetPropW(hRealWnd, L"GenieRisingAnim") != nullptr) ||
                          (GetPropW(hRealWnd, L"GenieRestoreActive") != nullptr) ||
                          (MacGenieFindRisingGhostFor(hRealWnd) != NULL);
    if (!risingInFlight) return false;
    MacGenieSetDwmTransitions(hRealWnd, FALSE);
    SetPropW(hRealWnd, L"GenieQueueMinimize", (HANDLE)1);
    return true;
}

// Interrupts an in-flight rising animation ONLY when a real Window Close (WM_CLOSE /
// DestroyWindow) arrives mid-open so the close animation plays immediately without
// racing a destroyed HWND.
static bool MacGenieInterruptRisingForClose(HWND hRealWnd) {
    if (!hRealWnd || !IsWindow(hRealWnd)) return false;
    HWND hRisGhost = MacGenieFindRisingGhostFor(hRealWnd);
    bool hasRisingProp = (GetPropW(hRealWnd, L"GenieRisingAnim") != nullptr) ||
                         (GetPropW(hRealWnd, L"GenieRestoreActive") != nullptr);
    bool ownActive = false;
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        ownActive = g_AnimActive.count(hRealWnd) != 0;
    }
    if (!hRisGhost && !hasRisingProp && !ownActive) return false;

    SetPropW(hRealWnd, L"GenieCancelRising", (HANDLE)1);
    if (hRisGhost && IsWindow(hRisGhost)) {
        if (ShowWindowAsync_Original) ShowWindowAsync_Original(hRisGhost, SW_HIDE);
        else ShowWindowAsync(hRisGhost, SW_HIDE);
    }
    for (int i = 0; i < 40; ++i) {
        bool stillOwn = false;
        {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            stillOwn = g_AnimActive.count(hRealWnd) != 0;
        }
        HWND g2 = MacGenieFindRisingGhostFor(hRealWnd);
        if (!stillOwn && !g2) break;
        Sleep(1);
    }
    return true;
}

// Forward declarations of the 4 minimize render threads for seamless sequential chaining
DWORD WINAPI MacGenieAnimThread(LPVOID lpParam);
DWORD WINAPI MacGenieAnimThreadClassic(LPVOID lpParam);
DWORD WINAPI MacGenieAnimThreadScale(LPVOID lpParam);
DWORD WINAPI MacGenieAnimThreadMotionPack(LPVOID lpParam);

// Unified rising teardown shared by all 10 rising animation threads:
//  - Normal completion: reveals the real window cleanly underneath hGhost, DwmFlush,
//    re-enables DWM transitions.
//  - Queued Minimize (3-finger swipe down, Win+D, Win+M, Win+Down, or minimize click
//    arrived while the opening animation was playing): finishes at 100% full window,
//    cleanly undoes our rising hide on the already-minimized window (zero flash), and
//    chains seamlessly into a full Falling Minimize animation with 0-frame gap!
static void MacGenieHandleRisingTeardown(MacGenieAnimData* data, HWND hGhost) {
    HWND hWnd = data->hRealWnd;
    if (!hWnd || !IsWindow(hWnd)) return;

    const bool unloading = g_unloading.load(std::memory_order_relaxed);
    const bool cancelledByClose = MacGenieIsRisingCancelled(hWnd);

    auto UndoHide = [&]() {
        if (data->hiddenByCloak) {
            MacGenieSetCloak(hWnd, FALSE);
        } else {
            SetLayeredWindowAttributes(hWnd, 0, 255, LWA_ALPHA);
            if (!(data->originalExStyle & WS_EX_LAYERED)) {
                LONG_PTR curEx = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
                if (curEx & WS_EX_LAYERED) {
                    SetWindowLongPtrW(hWnd, GWL_EXSTYLE, curEx & ~WS_EX_LAYERED);
                }
            }
        }
        RemovePropW(hWnd, L"GenieRisingLayered");
    };

    if (unloading || cancelledByClose) {
        if (unloading || IsIconic(hWnd)) UndoHide();
        RemovePropW(hWnd, L"GenieRestoreActive");
        RemovePropW(hWnd, L"GenieRisingAnim");
        RemovePropW(hWnd, L"GenieQueueMinimize");
        if (unloading) MacGenieSetDwmTransitions(hWnd, TRUE);
        return;
    }

    // Check if a minimize was queued mid-rise (either via our minimize hook stamping
    // GenieQueueMinimize, OR via a shell/kernel Win+D minimize that set IsIconic).
    bool queuedFlag = (GetPropW(hWnd, L"GenieQueueMinimize") != nullptr);
    if (queuedFlag && !IsIconic(hWnd)) {
        // Give async ShowWindowAsync(SW_MINIMIZE) up to 60ms to complete while our
        // rising ghost holds seamlessly at 100% full screen.
        for (int i = 0; i < 12 && !IsIconic(hWnd) && IsWindow(hWnd) &&
                        !g_unloading.load(std::memory_order_relaxed); ++i) {
            if (!GetPropW(hWnd, L"GenieQueueMinimize")) break;  // cancelled by another swipe up!
            Sleep(5);
        }
    }

    const bool shouldChainMinimize = IsWindow(hWnd) && IsIconic(hWnd);

    RemovePropW(hWnd, L"GenieRestoreActive");
    RemovePropW(hWnd, L"GenieRisingAnim");
    RemovePropW(hWnd, L"GenieQueueMinimize");

    if (!shouldChainMinimize) {
        // Normal reveal: unhide the real window, wait one DWM vsync so it is composited
        // underneath the ghost, then caller destroys hGhost cleanly.
        UndoHide();
        if (hGhost && !g_unloading.load(std::memory_order_relaxed)) DwmFlush();
        MacGenieSetDwmTransitions(hWnd, TRUE);
        return;
    }

    // Sequential queued minimize! The real window is already minimized (IsIconic == TRUE),
    // so undoing our rising hide causes ZERO visual flash and restores clean window styles
    // for future restores. Keep DWM transitions disabled until the falling genie finishes.
    UndoHide();

    // Clone the snapshot into a fresh Falling Minimize animation starting at 100% full screen.
    HDC hScreenDC = GetDC(NULL);
    BITMAPINFO bmi = {{0}};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = data->width;
    bmi.bmiHeader.biHeight = -data->height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* pFallBits = nullptr;
    HBITMAP hFallBmp = (hScreenDC && data->pBits && data->width > 0 && data->height > 0)
        ? CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pFallBits, NULL, 0)
        : NULL;
    if (hFallBmp && pFallBits) {
        memcpy(pFallBits, data->pBits, (size_t)data->width * data->height * 4);
        // Refresh snapshot cache (including extended-frame rect) so the next swipe up is instant.
        void* pCacheBits = nullptr;
        HBITMAP hCacheBmp = g_unloading.load(std::memory_order_relaxed) ? NULL :
            CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pCacheBits, NULL, 0);
        if (hCacheBmp && pCacheBits) {
            memcpy(pCacheBits, data->pBits, (size_t)data->width * data->height * 4);
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            auto it = g_SnapshotCache.find(hWnd);
            if (it != g_SnapshotCache.end()) {
                DeleteObject(it->second.hBmp);
                g_SnapshotCache.erase(it);
            }
            while (g_SnapshotCache.size() >= MACGENIE_MAX_SNAPSHOT_CACHE) {
                auto oldest = g_SnapshotCache.begin();
                for (auto iter = g_SnapshotCache.begin(); iter != g_SnapshotCache.end(); ++iter) {
                    if (iter->second.lastUsed < oldest->second.lastUsed) oldest = iter;
                }
                DeleteObject(oldest->second.hBmp);
                g_SnapshotCache.erase(oldest);
            }
            g_SnapshotCache[hWnd] = { hCacheBmp, pCacheBits, data->width, data->height,
                                      ++g_SnapshotSeq, data->targetRect, data->cornerRadius };
        } else if (hCacheBmp) {
            DeleteObject(hCacheBmp);
        }
    }
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);

    if (!hFallBmp || !pFallBits) {
        if (hFallBmp) DeleteObject(hFallBmp);
        MacGenieSetDwmTransitions(hWnd, TRUE);
        return;
    }

    MacGenieAnimData* fall = new MacGenieAnimData();
    *fall = *data;
    fall->hBitmap = hFallBmp;
    fall->pBits = pFallBits;
    fall->isRising = FALSE;
    fall->isClosing = FALSE;
    fall->isLaunch = FALSE;
    fall->deferredMinimize = FALSE;
    fall->requestedUnhide = FALSE;
    fall->hNextApp = NULL;
    fall->hBlocker = NULL;
    fall->isTopmost = TRUE;
    fall->durationMs = g_durationMs.load(std::memory_order_relaxed);
    fall->effectStyle = MACGENIE_LAUNCH_MATCH;
    fall->resolvedEngine = MacGenieResolveMinimizeEngine(
        false, g_engine.load(std::memory_order_relaxed),
        g_restoreStyle.load(std::memory_order_relaxed));
    fall->hFirstFrameShown = NULL;

    // If this was a non-dock launch effect (e.g. Pop), resolve the dock icon X now so
    // the chained minimize flows straight into the app's dock icon.
    if (data->isLaunch && data->effectStyle != MACGENIE_LAUNCH_MATCH) {
        fall->targetDockX = GetTaskbarButtonX(hWnd, data->targetDockX, data->hMon,
                                              &fall->targetDockY, &fall->hasTargetDockY);
    }

    HANDLE hFirstShown = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (hFirstShown &&
        !DuplicateHandle(GetCurrentProcess(), hFirstShown, GetCurrentProcess(),
                         &fall->hFirstFrameShown, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        fall->hFirstFrameShown = NULL;
    }
    const bool waitForFallFrame0 = (fall->hFirstFrameShown != NULL);

    // Detach ghost identity props from the dying rising ghost before spawning the falling
    // ghost so cross-process ghost checks immediately see only the new falling ghost.
    if (hGhost && IsWindow(hGhost)) {
        RemovePropW(hGhost, L"MacGenieGhostRising");
        RemovePropW(hGhost, L"MacGenieTargetHwnd");
    }

    LPTHREAD_START_ROUTINE fallProc =
        (fall->resolvedEngine == MACGENIE_ENGINE_CLASSIC) ? MacGenieAnimThreadClassic :
        (fall->resolvedEngine == MACGENIE_ENGINE_SCALE)   ? MacGenieAnimThreadScale :
        (fall->resolvedEngine >= MACGENIE_ENGINE_SUCTION) ? MacGenieAnimThreadMotionPack :
                                                            MacGenieAnimThread;

    if (MacGenieSpawnWorker(fallProc, fall)) {
        // Hold our 100%-open rising ghost on screen until Frame 0 of the falling ghost is
        // composited via DwmFlush(), producing a 0-frame-gap seamless handoff!
        if (hFirstShown) {
            if (waitForFallFrame0) WaitForSingleObject(hFirstShown, 200);
            CloseHandle(hFirstShown);
        }
        // Transfer g_AnimActive ownership atomically to the falling worker: clearing
        // data->hRealWnd tells our caller NOT to erase hWnd from g_AnimActive and NOT
        // to re-enable DWM transitions yet (the falling worker will do both at its end).
        data->hRealWnd = NULL;
        return;
    }

    if (hFirstShown) CloseHandle(hFirstShown);
    if (fall->hFirstFrameShown) CloseHandle(fall->hFirstFrameShown);
    DeleteObject(fall->hBitmap);
    delete fall;
    MacGenieSetDwmTransitions(hWnd, TRUE);
}

// Find the lowest currently-visible TOPMOST falling genie ghost, so newly
// promoted / lower-Z falling ghosts stack beneath higher-Z falling ghosts
// instead of jumping in front of them.
static HWND MacGenieFindLowestFallingTopmostGhost(HWND hSelfGhost) {
    HWND lowest = NULL;
    HWND cur = GetTopWindow(NULL);
    while (cur) {
        LONG_PTR ex = GetWindowLongPtrW(cur, GWL_EXSTYLE);
        if (!(ex & WS_EX_TOPMOST)) break;  // exited the topmost Z-band
        if (cur != hSelfGhost && IsWindowVisible(cur) &&
            GetPropW(cur, L"MacGenieGhostFalling") != nullptr) {
            lowest = cur;
        }
        cur = GetWindow(cur, GW_HWNDNEXT);
    }
    return lowest;
}

// Promote a ghost into the TOPMOST band (safely above WorkerW/Show Desktop)
// while keeping it strictly below any higher-Z falling genie ghost.
static BOOL MacGenieCallSetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y,
                                     int cx, int cy, UINT uFlags) {
    if (SetWindowPos_Original) {
        return SetWindowPos_Original(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
    }
    return ::SetWindowPos(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
}

static void MacGeniePlaceGhostTopmost(HWND hGhost, MacGenieAnimData* data, BOOL showNow) {
    HWND lowestGhost = (!data->isRising) ? MacGenieFindLowestFallingTopmostGhost(hGhost) : NULL;
    UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (showNow ? SWP_SHOWWINDOW : 0);
    if (lowestGhost && IsWindow(lowestGhost)) {
        // Ensure WS_EX_TOPMOST is set before positioning beneath lowestGhost.
        if (!(GetWindowLongPtrW(hGhost, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
            MacGenieCallSetWindowPos(hGhost, HWND_TOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        MacGenieCallSetWindowPos(hGhost, lowestGhost, 0, 0, 0, 0, flags);
    } else {
        MacGenieCallSetWindowPos(hGhost, HWND_TOPMOST, 0, 0, 0, 0, flags);
    }
    data->isTopmost = TRUE;
    data->hBlocker = NULL;
}

// Show the ghost window at its initial Z-order without activating it.
static void MacGenieShowGhostAtZOrder(HWND hGhost, MacGenieAnimData* data) {
    if (data->isTopmost || !data->hBlocker ||
        !MacGenieIsRealBlockingAppWindow(data->hBlocker, data->targetRect)) {
        MacGeniePlaceGhostTopmost(hGhost, data, TRUE);
        return;
    }
    MacGenieCallSetWindowPos(hGhost, data->hBlocker, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// Called each frame for a ghost that started behind a foreground app window:
// as soon as that foreground app also minimizes (e.g. during 3-finger swipe down
// / Show Desktop), promote this ghost to TOPMOST below the foreground's ghost so
// the raised desktop wallpaper (WorkerW) can never cover it.
static void MacGenieMaintainGhostZOrder(HWND hGhost, MacGenieAnimData* data) {
    if (data->isTopmost || !data->hBlocker) return;
    if (MacGenieIsRealBlockingAppWindow(data->hBlocker, data->targetRect)) return;

    HWND nextBlocker = MacGenieFindAppBlockerAbove(hGhost, data->targetRect);
    if (nextBlocker) {
        data->hBlocker = nextBlocker;
        MacGenieCallSetWindowPos(hGhost, nextBlocker, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    MacGeniePlaceGhostTopmost(hGhost, data, FALSE);
}

// Easing helper shared by Modern and Scale engines: symmetric smoothstep for
// minimizing (and restoring when punchy_restore is off), or a snappy cubic
// ease-out (1 - (1 - p)^3) when restoring with punchy_restore enabled.
static inline float MacGenieEaseProgress(float p, BOOL isRising, bool punchyRestore) {
    if (isRising && punchyRestore) {
        float inv = 1.0f - p;
        return 1.0f - inv * inv * inv;
    }
    return p * p * (3.0f - 2.0f * p);
}

// -------------------------------------------------------------------------
// Genie Animation Thread
//
// MINE's loop and lifecycle - joined worker, g_unloading early-out, the
// first-frame sync event, g_AnimActive teardown - with HIS's Direct2D mesh
// renderer as the per-frame draw call. Frames are paced by a high-resolution
// waitable timer at 2x the display's refresh rate (never a busy loop), so DWM
// always has a fresh frame to composite at each vsync.
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThread(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;

    // Matches the in-repo standalone genie mod (genie-minimize-animation.wh.cpp):
    // HIGHEST, not TIME_CRITICAL. A TIME_CRITICAL thread that never yields would
    // preempt the host app's UI thread for the whole animation on slow or 2-core
    // machines; the pacer below keeps the frame rate up without that.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    // --- Target geometry (Potassiumuncher's engine), using the monitor picked by
    // the multi-monitor setting (data->hMon), so "off" keeps the primary-monitor
    // behavior and "on" targets the window's monitor taskbar edge. ---
    Geometry wGeom = { (float)data->targetRect.left, (float)data->targetRect.top, (float)data->width, (float)data->height };

    MONITORINFO mi = {0};
    mi.cbSize = sizeof(MONITORINFO);
    HMONITOR hMon = data->hMon;
    GetMonitorInfoW(hMon, &mi);

    float dpiScale = MacGenieGetMonitorDpi(hMon) / 96.0f;
    float scaledTaskbarHeight = COMPAT_TASKBAR_HEIGHT * dpiScale;
    float scaledIconSize = COMPAT_ICON_SIZE * dpiScale;

    float iGeomTaskbarTop = (float)mi.rcMonitor.bottom - scaledTaskbarHeight;

    HWND hTrayGeom = FindTaskbarForMonitor(hMon);
    if (hTrayGeom) {
        RECT tr;
        if (GetWindowRect(hTrayGeom, &tr)) {
            int th = tr.bottom - tr.top;
            if (th > 0) {
                bool taskbarOnTop = (tr.top + tr.bottom) < (mi.rcMonitor.top + mi.rcMonitor.bottom);
                // Tall bottom taskbar (e.g. MacOS Style Dock reserving magnification
                // & bounce room above the pill): tr.top sits high in transparent
                // space above the visible dock, so anchor landing Y inside the
                // actual dock icon band instead of vanishing in mid-air.
                if (!taskbarOnTop && th > (int)(56.0f * dpiScale) &&
                    tr.bottom >= mi.rcMonitor.bottom - 4) {
                    int minIconY = mi.rcMonitor.bottom - (int)(160.0f * dpiScale);
                    int maxIconY = mi.rcMonitor.bottom - (int)(12.0f * dpiScale);
                    int pubCenterY = Wh_GetIntValue(L"mg_dockCenterY", 0);
                    if (data->hasTargetDockY &&
                        data->targetDockY >= minIconY && data->targetDockY <= maxIconY) {
                        iGeomTaskbarTop = (float)data->targetDockY;
                    } else if (pubCenterY >= minIconY && pubCenterY <= maxIconY) {
                        iGeomTaskbarTop = (float)pubCenterY;
                    } else {
                        iGeomTaskbarTop = (float)mi.rcMonitor.bottom - 44.0f * dpiScale;
                    }
                } else {
                    iGeomTaskbarTop = (float)tr.top;
                }
            }
        }
    }

    Geometry iGeom = {
        (float)data->targetDockX - 11.0f,
        iGeomTaskbarTop,
        22.0f,
        scaledIconSize
    };
    // Close animation: flow to the middle of the chosen screen edge instead of
    // the taskbar button (MrCrustyToast's close targets).
    if (data->isClosing) {
        const int direction = g_closeDirection.load(std::memory_order_relaxed);
        iGeom.height = 22.0f;
        if (direction == 0) {
            iGeom.x = (float)mi.rcMonitor.left;
            iGeom.y = (float)(mi.rcMonitor.top + mi.rcMonitor.bottom) * 0.5f;
        } else if (direction == 1) {
            iGeom.x = (float)(mi.rcMonitor.right - 22);
            iGeom.y = (float)(mi.rcMonitor.top + mi.rcMonitor.bottom) * 0.5f;
        } else if (direction == 3) {
            iGeom.x = (float)(mi.rcMonitor.left + mi.rcMonitor.right) * 0.5f - 11.0f;
            iGeom.y = (float)mi.rcMonitor.bottom - iGeom.height;
        } else {
            iGeom.x = (float)(mi.rcMonitor.left + mi.rcMonitor.right) * 0.5f - 11.0f;
            iGeom.y = (float)mi.rcMonitor.top;
        }
    }

    // Mesh resolution from the tile-count setting (Potassiumuncher's v1.5).
    // During multi-window bursts (3+ simultaneous genies), step down gently to
    // 22x22 (~60% fewer per-frame D2D geometries) to keep frame pacing smooth.
    int xTiles = g_tileCount.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        if (g_AnimActive.size() >= 3 && xTiles > 22) xTiles = 22;
    }
    int yTiles = xTiles;

    // Tight bounding-box canvas: the genie mesh is written in screen-space
    // coordinates and only ever occupies the region between the window rect and
    // the dock target. Rendering over the full virtual desktop wasted CPU on
    // every frame - UpdateLayeredWindow of a whole-screen layered window is slow,
    // most visibly on AMD drivers. A ~W/2 pad alone can't bound the mesh's sway
    // term in CalculateLampVertexMacOS (its amplitude scales with the
    // window-to-dock distance, not the window width), so the horizontal pad is
    // the exact sway bound: max(|w.x-i.x|, |w.right-i.right|)/7.
    const int origLeftB = data->targetRect.left;
    const int wB = data->width;
    const int dockXB = data->isClosing ? (int)(iGeom.x + iGeom.width * 0.5f)
                                       : data->targetDockX;

    const float iLeftF = iGeom.x;
    const float iWidthF = iGeom.width;
    const float sway = fmaxf(fabsf((float)origLeftB - iLeftF),
                             fabsf((float)origLeftB + wB - iLeftF - iWidthF)) / 7.0f;
    const float halfWB = (float)wB * 0.5f;
    int padX = (int)((halfWB > sway ? halfWB : sway) + 1.0f);

    // iGeom is known here, so a top/side taskbar (iGeom.y above/beside the
    // window) is covered: the box spans min..max of the window and the icon rect,
    // with no band below the taskbar top ever wasted.
    int boundLeft   = ((origLeftB < dockXB) ? origLeftB : dockXB) - padX;
    int boundRight  = (((origLeftB + wB) > dockXB) ? (origLeftB + wB) : dockXB) + padX;
    int boundTop    = (int)fminf(wGeom.y, iGeom.y);
    int boundBottom = (int)fmaxf(wGeom.y + wGeom.height, iGeom.y + iGeom.height);

    // Trim the box to the union of the monitors actually involved, but never
    // clip the window rect or the dock target column away.
    RECT monUnion = GetGenieMonitorUnion(data->targetRect, data->hMon);
    ClampGenieCanvas(boundLeft, boundTop, boundRight, boundBottom,
                     data->targetRect, dockXB, monUnion);
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft = boundLeft;
    int vTop = boundTop;
    int vWidth = boundRight - boundLeft;
    int vHeight = (boundBottom - boundTop) - 1;
    if (vWidth < 1) vWidth = 1;
    if (vHeight < 1) vHeight = 1;

    // GDI side of the render target. Any allocation failing (out of memory or GDI
    // objects) skips the D2D setup and the frame loop below; the common teardown
    // still completes the operation.
    HDC hScreenDC = NULL;
    HDC hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL;
    HBITMAP hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);

        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        // Layered ghost: TOPMOST when no real app covers it (so Show Desktop /
        // WorkerW never buries it), or non-topmost behind its blocker until that
        // blocker minimizes too.
        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(
            ghostExStyle,
            L"STATIC", NULL, WS_POPUP,
            vLeft, vTop, vWidth, vHeight,
            NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (data->isRising) SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }

        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    // --- Direct2D setup (Potassiumuncher's engine) ---
    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;

    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT
        );
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            // Potassiumuncher's v1.5: text AA fixed once at creation (the geometry
            // AA mode is set per frame in the draw loop below).
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
            );
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            if (snapshotBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
                );
                rt->CreateBitmapBrush(snapshotBmp, &brushProps, nullptr, &bmpBrush);
            }
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush);

    const double animDur = (double)data->durationMs;
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const int gridStride = xTiles + 1;
    std::vector<D2D1_POINT_2F> grid((size_t)(yTiles + 1) * gridStride);

    // Per-frame warped mesh perimeter geometry for crisp AA along all curved genie edges

    BOOL firstFrame = TRUE;

    // Frame pacing, 2x the display's refresh rate (or 240 fps if we can't read
    // it): the pacer is a rate LIMITER, not a vsync gate. Dropping the old
    // per-frame DwmFlush removed the render_time + vsync serialization that cut
    // delivered frames in half on fast displays; this timer caps the loop below
    // a busy spin while still handing DWM a fresh frame at every compose tick.
    double frameIntervalMs = 1000.0 / 240.0;   // fallback
    DWM_TIMING_INFO ti = { sizeof(ti) };
    if (SUCCEEDED(DwmGetCompositionTimingInfo(NULL, &ti)) && ti.rateRefresh.uiDenominator) {
        double hz = (double)ti.rateRefresh.uiNumerator / ti.rateRefresh.uiDenominator;
        frameIntervalMs = 1000.0 / (hz * 2.0);
    }
    HANDLE hFrameTimer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!hFrameTimer) {
        // Pre-1803: the high-resolution flag isn't recognized. A plain waitable
        // timer paces coarser, but it still isn't a spin.
        hFrameTimer = CreateWaitableTimerExW(nullptr, nullptr, 0,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    }

    const bool punchyRestore = g_punchyRestore.load(std::memory_order_relaxed);
    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;
        const float invXTiles = 1.0f / (float)xTiles;
        const float invYTiles = 1.0f / (float)yTiles;
        const float sw = wGeom.width * invXTiles;
        const float sh = wGeom.height * invYTiles;
        const float invSw = (sw > 0.0f) ? (1.0f / sw) : 0.0f;
        const float invSh = (sh > 0.0f) ? (1.0f / sh) : 0.0f;

        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);

            float raw_p = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);
            float eased_p = MacGenieEaseProgress(raw_p, data->isRising, punchyRestore);
            // Minimize runs 0->1, restore runs 1->0 so the same warp plays in reverse.
            float t = data->isRising ? (1.0f - eased_p) : eased_p;

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);

            for (int y = 0; y <= yTiles; y++) {
                const float ty = (float)y * invYTiles;
                D2D1_POINT_2F* rowPtr = grid.data() + (size_t)y * gridStride;
                for (int x = 0; x <= xTiles; x++) {
                    const float tx = (float)x * invXTiles;
                    float px, py;
                    // Warp this mesh vertex. CalculateLampVertexMacOS returns SCREEN
                    // (virtual-desktop) coordinates - wGeom / iGeom are both
                    // screen-space (targetRect, targetDockX, taskbar-top Y are all
                    // virtual-screen). The ONLY conversion to the ghost's
                    // bounding-box canvas is the (px - vLeft, py - vTop)
                    // subtraction below - vLeft/vTop are negative on monitors left of
                    // / above the primary. Every mesh coordinate passes through here
                    // exactly once; nothing downstream re-offsets.
                    CalculateLampVertex(tx, ty, t, wGeom, iGeom, &px, &py);
                    rowPtr[x] = D2D1::Point2F(px - vLeft, py - vTop);
                }
            }

            bool degenerate = false;
            ID2D1PathGeometry* outlineGeo = nullptr;
            {
                float left   = grid[0].x, right  = grid[0].x;
                float top    = grid[0].y, bottom = grid[0].y;
                for (const auto& pt : grid) {
                    if (pt.x < left)   left   = pt.x;
                    if (pt.x > right)  right  = pt.x;
                    if (pt.y < top)    top    = pt.y;
                    if (pt.y > bottom) bottom = pt.y;
                }

                // Belt-and-suspenders guard: if the warped mesh has collapsed to a
                // near-zero-width/height box, don't present it - that is what would
                // flash as a single horizontal line for one frame (seen at the tail
                // of the collapse, and at the very start of a restore where the mesh
                // emerges from the dock). Skipping these frames removes the flash
                // regardless of monitor / arrangement.
                degenerate = (right - left) < 2.0f || (bottom - top) < 2.0f;

                // Trace the true warped outer perimeter of the mesh so curved genie sides
                // get hardware per-primitive AA while baked rounded corners in snapshotBmp
                // stay smoothly rounded through the entire warp.
                if (!degenerate && g_d2dFactory &&
                    SUCCEEDED(g_d2dFactory->CreatePathGeometry(&outlineGeo)) && outlineGeo) {
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED(outlineGeo->Open(&sink)) && sink) {
                        sink->BeginFigure(grid[0], D2D1_FIGURE_BEGIN_FILLED);
                        for (int x = 1; x <= xTiles; ++x) sink->AddLine(grid[x]);
                        for (int y = 1; y <= yTiles; ++y) sink->AddLine(grid[(size_t)y * gridStride + xTiles]);
                        for (int x = xTiles - 1; x >= 0; --x) sink->AddLine(grid[(size_t)yTiles * gridStride + x]);
                        for (int y = yTiles - 1; y >= 1; --y) sink->AddLine(grid[(size_t)y * gridStride]);
                        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                        sink->Close();
                        sink->Release();
                    } else {
                        if (sink) sink->Release();
                        outlineGeo->Release();
                        outlineGeo = nullptr;
                    }
                }
            }

            if (outlineGeo) {
                D2D1_LAYER_PARAMETERS layerParams = D2D1::LayerParameters();
                layerParams.geometricMask = outlineGeo;
                // Per-primitive AA on the outline mask (Potassiumuncher's v1.5):
                // smooth silhouette edges without per-tile seam artifacts.
                layerParams.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                // nullptr layer: D2D manages its own layer pool, avoiding a fresh
                // ID2D1Layer create/release on every frame.
                rt->PushLayer(&layerParams, nullptr);

                for (int y = 0; y < yTiles; y++) {
                    const D2D1_POINT_2F* row0 = grid.data() + (size_t)y * gridStride;
                    const D2D1_POINT_2F* row1 = row0 + gridStride;
                    const float sy = (float)y * sh;
                    for (int x = 0; x < xTiles; x++) {
                        const D2D1_POINT_2F p1 = row0[x];
                        const D2D1_POINT_2F p2 = row0[x + 1];
                        const D2D1_POINT_2F p3 = row1[x];
                        const D2D1_POINT_2F p4 = row1[x + 1];

                        float quadW = fmaxf(fabsf(p2.x - p1.x), fabsf(p4.x - p3.x));
                        float quadH = fmaxf(fabsf(p3.y - p1.y), fabsf(p4.y - p2.y));
                        if (quadW < 0.05f || quadH < 0.05f) continue;

                        D2D1_POINT_2F c = D2D1::Point2F((p1.x+p2.x+p3.x+p4.x)*0.25f, (p1.y+p2.y+p3.y+p4.y)*0.25f);
                        // Potassiumuncher's v1.5 bloat: slightly larger overlap so
                        // tile seams stay closed at higher tile counts.
                        float bloatAmt = fminf(quadW, quadH) * 0.05f;
                        bloatAmt = fmaxf(0.20f, fminf(0.40f, bloatAmt));

                        ID2D1PathGeometry* quadGeo = CreateQuadGeo(g_d2dFactory,
                            BloatPoint(p1, c, bloatAmt), BloatPoint(p2, c, bloatAmt),
                            BloatPoint(p4, c, bloatAmt), BloatPoint(p3, c, bloatAmt));

                        if (quadGeo) {
                            const float sx = (float)x * sw;
                            const float m11 = (p2.x - p1.x) * invSw;
                            const float m12 = (p2.y - p1.y) * invSw;
                            const float m21 = (p3.x - p1.x) * invSh;
                            const float m22 = (p3.y - p1.y) * invSh;
                            const float m31 = p1.x - sx * m11 - sy * m21;
                            const float m32 = p1.y - sx * m12 - sy * m22;

                            bmpBrush->SetTransform(D2D1::Matrix3x2F(m11, m12, m21, m22, m31, m32));
                            rt->FillGeometry(quadGeo, bmpBrush);
                            quadGeo->Release();
                        }
                    }
                }
                rt->PopLayer();
            }
            if (FAILED(rt->EndDraw())) needBind = true;
            if (outlineGeo) { outlineGeo->Release(); outlineGeo = nullptr; }

            // Only present / reveal the ghost on a non-degenerate frame, so a
            // collapsed mesh never flashes as a line. The ghost stays hidden until
            // the first real frame (restore) and simply holds its last good frame if
            // the tail collapses (minimize) - both invisible to the eye.
            if (!degenerate) {
                POINT ptDst = { vLeft, vTop };
                SIZE sz = { vWidth, vHeight };
                POINT ptSrc = { 0, 0 };
                BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
                UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

                if (firstFrame) {
                    MacGenieShowGhostAtZOrder(hGhost, data);
                } else {
                    MacGenieMaintainGhostZOrder(hGhost, data);
                }
            }

            if (lastFrame) break;

            // Mod is being unloaded: cut the animation short. The teardown below
            // still reveals the real window (rising) and re-enables its DWM
            // transitions.
            if (g_unloading.load(std::memory_order_relaxed)) break;

            // The first real frame has been presented on the ghost. For a
            // minimize the hook is holding the REAL minimize (or, on the
            // auto-hide path, the cloak-hide) back until this moment - otherwise
            // the window would vanish a few frames before the genie appears.
            // One DwmFlush here guarantees it is composed on screen before the
            // handoff; every subsequent frame is capped only by the pacer below.
            if (firstFrame && !degenerate) {
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            }

            // Rate-limit to ~2x refresh so we never busy-spin. The deadline is
            // measured from the START of the frame, so the period is
            // max(render, interval), not render + interval (a render faster than
            // the interval just sleeps the difference; a slower one runs as-is).
            // Capped wait keeps the g_unloading check responsive. When a frame
            // overruns its budget, SwitchToThread still yields the quantum.
            if (hFrameTimer) {
                LARGE_INTEGER qpcAfter;
                QueryPerformanceCounter(&qpcAfter);
                double spentMs = (qpcAfter.QuadPart - qpcFrameStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
                double waitMs = frameIntervalMs - spentMs;
                if (waitMs > 0.1) {
                    LARGE_INTEGER due;
                    due.QuadPart = -(LONGLONG)(waitMs * 10000.0);   // 100ns units
                    SetWaitableTimer(hFrameTimer, &due, 0, nullptr, nullptr, FALSE);
                    WaitForSingleObject(hFrameTimer, 100);
                } else {
                    SwitchToThread();   // overran the budget - yield the quantum anyway
                }
            } else {
                Sleep(1);   // last resort: never spin
            }
        }
    }

    if (hFrameTimer) { CloseHandle(hFrameTimer); hFrameTimer = nullptr; }
    if (!d2dOk) MacGenieSkipRender(data);

    // -------------------- COMMON TEARDOWN --------------------
    if (data->isRising && data->hRealWnd && IsWindow(data->hRealWnd)) {
        // Reveal the real window the same way it was hidden.
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (data->isRising && !data->hRealWnd && hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    // For the auto-hide deferred path we keep DWM transitions disabled through the
    // real (deferred) minimize just below, so the system's own minimize animation
    // never plays; a close finishes its own window below; every other path
    // re-enables them now.
    if (!data->deferredMinimize && !data->isClosing) {
        MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
    }
    if (data->isClosing) MacGenieFinishClose(data);

    if (bmpBrush) { bmpBrush->Release(); bmpBrush = nullptr; }
    if (snapshotBmp) { snapshotBmp->Release(); snapshotBmp = nullptr; }
    if (rt) { rt->Release(); rt = nullptr; }

    // Only what was actually created is freed (render setup can stop part-way).
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);   // frees data->pBits (DIB section)
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);

    // Unblock the waiting minimize hook (in case we bailed before the first frame
    // was ever composed), then release the event (this thread owns it).
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    // Auto-hide "unhide" completion - Potassiumuncher's engine, reconciled with
    // MINE's cloak hide. The caller cloaked the real window after our first frame
    // (flash-free, unlike HIS's WS_EX_LAYERED+alpha hide) and deferred the real
    // minimize to us so the revealed taskbar didn't slide away mid-animation.
    if (data->deferredMinimize) {
        int unhideMs = data->unhideDurationMs;
        int animMs = data->durationMs;
        if (data->requestedUnhide && unhideMs > animMs) {
            // Chunked sleep so an unload (which joins this thread) never waits out
            // the up-to-~5 s unhide delay.
            int remaining = unhideMs - animMs;
            while (remaining > 0 && !g_unloading.load(std::memory_order_relaxed)) {
                int chunk = remaining < 20 ? remaining : 20;
                Sleep(chunk);
                remaining -= chunk;
            }
        }

        // Perform the delayed minimize with transitions still disabled (instant, no
        // system animation). GenieBypass stops our own DefWindowProcW hook from
        // re-triggering the genie. Hardened with IsWindow guards (HIS's unhide path
        // could race a closed window / silent SetForegroundWindow failure).
        if (!g_unloading.load(std::memory_order_relaxed) && IsWindow(data->hRealWnd)) {
            SetPropW(data->hRealWnd, L"GenieBypass", (HANDLE)1);
            SendMessageTimeoutW(data->hRealWnd, WM_SYSCOMMAND, SC_MINIMIZE, 0, SMTO_NORMAL, 1000, NULL);
            RemovePropW(data->hRealWnd, L"GenieBypass");
        }
        // Always uncloak so we never leave an invisible, non-minimized window, then
        // re-enable transitions for future system animations.
        if (IsWindow(data->hRealWnd)) {
            MacGenieSetCloak(data->hRealWnd, FALSE);
            MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
        }
        // Shift focus so the taskbar slides back down natively.
        if (data->requestedUnhide && !g_unloading.load(std::memory_order_relaxed)) {
            UINT nextCloaked = 0;
            bool nextReady = data->hNextApp && IsWindow(data->hNextApp) &&
                             IsWindowVisible(data->hNextApp) && !IsIconic(data->hNextApp) &&
                             (FAILED(DwmGetWindowAttribute(data->hNextApp, DWMWA_CLOAKED,
                                                           &nextCloaked, sizeof(nextCloaked))) ||
                              !nextCloaked);
            if (nextReady) {
                SetForegroundWindow(data->hNextApp);
            } else {
                SetForegroundWindow(FindWindowW(L"Progman", NULL));
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// CLASSIC engine: the mod's original (v2.2.0) per-output-scanline GDI strip warp,
// kept as an opt-in alternative to Potassiumuncher's Direct2D engine (some users
// preferred it). It consumes the SAME MacGenieAnimData contract the modern engine
// does - snapshot bitmap, extended-frame rect, dock target, first-frame event - and
// runs the SAME teardown (reveal, DWM transitions, auto-hide deferred minimize,
// unload join), so it drops in behind the identical setup/capture path; only the
// per-frame rendering differs. Selected by the "Animation style" setting.
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadClassic(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const int W = data->width;
    const int H = data->height;
    // The monitor the genie plays on, in virtual-screen coords (from the shared
    // setup: the primary when multi-monitor support is off, else the window's).
    RECT mon;
    MONITORINFO mmi; mmi.cbSize = sizeof(mmi);
    if (data->hMon && GetMonitorInfoW(data->hMon, &mmi)) {
        mon = mmi.rcMonitor;
    } else {
        mon.left = 0; mon.top = 0;
        mon.right = GetSystemMetrics(SM_CXSCREEN);
        mon.bottom = GetSystemMetrics(SM_CYSCREEN);
    }

    const int origLeft = data->targetRect.left;
    const int origTop  = data->targetRect.top;
    const float origCenterX = (float)origLeft + W * 0.5f;

    // Where the genie funnels to: the learned taskbar icon X. The dock Y is taken
    // from the real per-monitor taskbar window (the same signal the modern engine
    // uses), so a taskbar pinned to the top of the screen is honored too -
    // previously the classic style always assumed the taskbar was at the bottom of
    // the monitor. A single global shell query would get the wrong edge on setups
    // where each monitor's taskbar can be on a different edge.
    int dockX = data->targetDockX;
    if (dockX < mon.left) dockX = mon.left;
    if (dockX > mon.right) dockX = mon.right;
    float dockY = (float)mon.bottom;
    if (HWND hTray = FindTaskbarForMonitor(data->hMon)) {
        RECT tr;
        if (GetWindowRect(hTray, &tr) && tr.bottom > tr.top) {
            bool taskbarOnTop = (tr.top + tr.bottom) < (mon.top + mon.bottom);
            if (taskbarOnTop) {
                dockY = (float)mon.top;
            } else {
                float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
                int th = tr.bottom - tr.top;
                if (th > (int)(56.0f * dpiScale) && tr.bottom >= mon.bottom - 4) {
                    int minIconY = mon.bottom - (int)(160.0f * dpiScale);
                    int maxIconY = mon.bottom - (int)(12.0f * dpiScale);
                    int pubCenterY = Wh_GetIntValue(L"mg_dockCenterY", 0);
                    if (data->hasTargetDockY &&
                        data->targetDockY >= minIconY && data->targetDockY <= maxIconY) {
                        dockY = (float)data->targetDockY;
                    } else if (pubCenterY >= minIconY && pubCenterY <= maxIconY) {
                        dockY = (float)pubCenterY;
                    }
                }
            }
        }
    }
    // Close animation: the middle of the chosen screen edge (MrCrustyToast).
    if (data->isClosing) {
        const int direction = g_closeDirection.load(std::memory_order_relaxed);
        if (direction == 0) {
            dockX = mon.left;
            dockY = (float)(mon.top + mon.bottom) * 0.5f;
        } else if (direction == 1) {
            dockX = mon.right;
            dockY = (float)(mon.top + mon.bottom) * 0.5f;
        } else if (direction == 3) {
            dockX = (mon.left + mon.right) / 2;
            dockY = (float)mon.bottom;
        } else {
            dockX = (mon.left + mon.right) / 2;
            dockY = (float)mon.top;
        }
    }
    const float dockXf = (float)dockX;
    // Which end leads the morph. Taken from the window's mid-line so a dock that
    // lands exactly on the window edge still picks a sane direction, and kept
    // outside the window's own vertical span so the yb[] map below stays
    // monotonic (a hard requirement of the scanline walk).
    const float origBottomF = (float)(origTop + H);
    const bool dockAbove = dockY < ((float)origTop + origBottomF) * 0.5f;
    if (dockAbove) { if (dockY > (float)origTop) dockY = (float)origTop; }
    else           { if (dockY < origBottomF)    dockY = origBottomF; }
    float neckW = W * 0.03f;
    if (neckW < 12.0f) neckW = 12.0f;
    if (neckW > 60.0f) neckW = 60.0f;

    // Bounding box the funnel can occupy. Both the window's own monitor and the
    // monitor it funnels to are unioned; the box is trimmed to them but never
    // allowed to clip the window rect or the dock column away (shared helper -
    // the same clipping bug the modern engine had, when multi-monitor support is
    // off and the window sits on a secondary display).
    int boundLeft   = (origLeft < dockX ? origLeft : dockX) - W / 2;
    int boundRight  = ((origLeft + W) > dockX ? (origLeft + W) : dockX) + W / 2;
    // Span from the dock edge up/down to the window so a top taskbar (dock above
    // the window) is inside the canvas instead of below the box.
    int boundTop    = std::min<int>(origTop, (int)dockY);
    int boundBottom = std::max<int>(origTop + H, (int)dockY);
    RECT monUnion = GetGenieMonitorUnion(data->targetRect, data->hMon);
    ClampGenieCanvas(boundLeft, boundTop, boundRight, boundBottom,
                     data->targetRect, dockX, monUnion);
    bool renderOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);
    int boundW = boundRight - boundLeft;
    int boundH = boundBottom - boundTop;
    if (boundW < 1) boundW = 1;
    if (boundH < 1) boundH = 1;

    // Source pixels: the snapshot itself. It is already a 32-bit top-down W x H
    // DIB (stride W * 4) and StartMacGenieAnim guarantees it exists, so it is read
    // in place - no second window-sized copy to allocate.
    const BYTE* srcBits = (const BYTE*)data->pBits;
    const int srcStride = W * 4;

    // Everything the frame loop draws with. Any allocation failing (out of memory
    // or GDI objects, e.g. a process closing several big windows at once) skips
    // the loop below; the common teardown still completes the operation.
    HWND hGhost = NULL;
    HDC hScreenDC = NULL;
    BYTE* pBits = NULL;
    HBITMAP hCanvas = NULL;
    HDC hCanvasDC = NULL;
    HBITMAP hOldCanvas = NULL;
    float* yb = nullptr;
    if (renderOk) {
        // Layered ghost: TOPMOST when no real app covers it (so Show Desktop /
        // WorkerW never buries it), or non-topmost behind its blocker until that
        // blocker minimizes too.
        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(
            ghostExStyle,
            L"STATIC", NULL, WS_POPUP,
            boundLeft, boundTop, boundW, boundH,
            NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (data->isRising) SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }

        hScreenDC = GetDC(NULL);

        // Canvas: 32-bit top-down DIB for genuine per-pixel alpha.
        BITMAPINFO bmi;
        ZeroMemory(&bmi, sizeof(bmi));
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = boundW;
        bmi.bmiHeader.biHeight = -boundH;   // negative height = top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hScreenDC) {
            hCanvas = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, (void**)&pBits, NULL, 0);
            hCanvasDC = CreateCompatibleDC(hScreenDC);
        }
        if (hCanvas && hCanvasDC) hOldCanvas = (HBITMAP)SelectObject(hCanvasDC, hCanvas);

        yb = new (std::nothrow) float[H + 1];

        renderOk = hGhost && hScreenDC && hCanvas && pBits && hCanvasDC && hOldCanvas && yb;
    }
    const int canvasStride = boundW * 4;

    const float SPREAD = 0.65f;   // rows nearest the dock lead the morph (the
                                  // spread v is flipped when the dock is above)
    const size_t canvasBytes = (size_t)boundW * 4 * boundH;

    const double totalMs = (double)data->durationMs;

    auto morphAt = [&](float v, float tt) -> float {
        float m = tt * (1.0f + SPREAD) - (1.0f - v) * SPREAD;
        if (m < 0.0f) m = 0.0f;
        if (m > 1.0f) m = 1.0f;
        return m * m * (3.0f - 2.0f * m);
    };

    // Time-based progress; frames paced at 2x refresh below (no per-frame
    // DwmFlush, same as the modern engine, so the classic warp hits the same
    // half-rate cliff only if its per-frame work ever exceeds the interval).
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    // Frame pacing, 2x the display's refresh rate (fallback 240 fps).
    double frameIntervalMs = 1000.0 / 240.0;
    DWM_TIMING_INFO ti = { sizeof(ti) };
    if (SUCCEEDED(DwmGetCompositionTimingInfo(NULL, &ti)) && ti.rateRefresh.uiDenominator) {
        double hz = (double)ti.rateRefresh.uiNumerator / ti.rateRefresh.uiDenominator;
        frameIntervalMs = 1000.0 / (hz * 2.0);
    }
    HANDLE hFrameTimer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!hFrameTimer) {
        // Pre-1803: the high-resolution flag isn't recognized. A plain waitable
        // timer paces coarser, but it still isn't a spin.
        hFrameTimer = CreateWaitableTimerExW(nullptr, nullptr, 0,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    }

    BOOL firstFrame = TRUE;
    int prevMinY = boundH;
    int prevMaxY = -1;
    const float invH = 1.0f / (float)H;
    const uint64_t fxMaxX = ((uint64_t)(W - 1) << 32) | 0xFFFFFFFFULL;
    const bool punchyRestore = g_punchyRestore.load(std::memory_order_relaxed);

    if (renderOk) {
        (void)canvasBytes;
        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= totalMs);
            float progress = lastFrame ? 1.0f : (float)(elapsedMs / totalMs);

            // 0 = full window at its place, 1 = collapsed at the dock; restore reverses.
            // With punchier restore easing on, remap restore progress through a fast
            // ease-out curve so the window springs immediately out of the dock.
            float riseP = progress;
            if (data->isRising && punchyRestore) {
                float inv = 1.0f - progress;
                riseP = 1.0f - inv * inv * inv;
            }
            float tt = data->isRising ? (1.0f - riseP) : progress;

            float fade = 1.0f;
            if (tt > 0.8f) fade = (1.0f - tt) / 0.2f;
            if (fade < 0.0f) fade = 0.0f;
            if (fade > 1.0f) fade = 1.0f;

            // Clear only the rows drawn on the previous frame (DIB is zero-initialized
            // by the OS on frame 0), saving most of the per-frame memset as the genie
            // shrinks down toward the dock.
            if (prevMinY <= prevMaxY) {
                memset(pBits + (size_t)prevMinY * canvasStride, 0,
                       (size_t)(prevMaxY - prevMinY + 1) * canvasStride);
            }

            // Vertical map: where each source row lands on screen this frame. The rows
            // nearest the dock lead the morph (bottom-first neck when the dock is
            // below the window, top-first when it's above), so the spread v is
            // flipped accordingly.
            for (int k = 0; k <= H; ++k) {
                float v = (float)k * invH;
                float e = morphAt(dockAbove ? (1.0f - v) : v, tt);
                float idY = (float)origTop + (float)k;
                yb[k] = idY + (dockY - idY) * e;
            }

            int yMin = (int)floorf(yb[0] - (float)boundTop - 0.5f);
            int yMax = (int)ceilf(yb[H] - (float)boundTop - 0.5f);
            if (yMin < 0) yMin = 0;
            if (yMax > boundH) yMax = boundH;

            int curMinY = boundH;
            int curMaxY = -1;
            int kSeg = 0;
            for (int yC = yMin; yC < yMax; ++yC) {
                float screenY = (float)(yC + boundTop) + 0.5f;
                if (screenY < yb[0] || screenY >= yb[H]) continue;
                if (yC < curMinY) curMinY = yC;
                curMaxY = yC;

                while (kSeg < H - 1 && yb[kSeg + 1] <= screenY) kSeg++;
                float segH = yb[kSeg + 1] - yb[kSeg];
                float frac = segH > 1e-4f ? (screenY - yb[kSeg]) / segH : 0.0f;
                float v = ((float)kSeg + frac) * invH;

                float em = morphAt(dockAbove ? (1.0f - v) : v, tt);
                float width = (float)W + (neckW - (float)W) * em;
                if (width < 1.0f) width = 1.0f;
                float cx = origCenterX + (dockXf - origCenterX) * em;
                float leftCanvas = (cx - width * 0.5f) - (float)boundLeft;

                int srcRow = (int)(v * (float)H);
                if (srcRow < 0) srcRow = 0;
                if (srcRow > H - 1) srcRow = H - 1;
                const DWORD* srcRow32 = (const DWORD*)(srcBits + (size_t)srcRow * srcStride);
                DWORD* dstRow32 = (DWORD*)(pBits + (size_t)yC * canvasStride);

                // Exact integer range where u = (xC + 0.5 - leftCanvas) / width is in [0, 1).
                int xStart = (int)ceilf(leftCanvas - 0.5f);
                int xEnd   = (int)ceilf(leftCanvas + width - 0.5f);
                if (xStart < 0) xStart = 0;
                if (xEnd > boundW) xEnd = boundW;
                if (xStart >= xEnd) continue;

                // 32.32 fixed-point stepping with 32-bit DWORD copies (preserves
                // premultiplied per-pixel alpha identically while cutting per-pixel
                // CPU work cleanly).
                double stepD = (double)W / (double)width;
                double startD = ((double)xStart + 0.5 - (double)leftCanvas) * stepD;
                if (startD < 0.0) startD = 0.0;
                uint64_t fxPos = (uint64_t)(startD * 4294967296.0);
                const uint64_t fxStep = (uint64_t)(stepD * 4294967296.0);
                for (int xC = xStart; xC < xEnd; ++xC) {
                    uint64_t clamped = (fxPos <= fxMaxX) ? fxPos : fxMaxX;
                    dstRow32[xC] = srcRow32[clamped >> 32];
                    fxPos += fxStep;
                }
            }
            prevMinY = curMinY;
            prevMaxY = curMaxY;

            POINT ptDst = { boundLeft, boundTop };
            SIZE  sz    = { boundW, boundH };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf;
            bf.BlendOp = AC_SRC_OVER;
            bf.BlendFlags = 0;
            bf.SourceConstantAlpha = (BYTE)(255.0f * fade);
            bf.AlphaFormat = AC_SRC_ALPHA;
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hCanvasDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame) break;
            if (g_unloading.load(std::memory_order_relaxed)) break;

            // First frame is on screen; release the minimize hook it was holding.
            // One DwmFlush here matches the modern engine's handoff sync; subsequent
            // frames are paced by the timer below instead of a per-frame DwmFlush.
            if (firstFrame) {
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            }

            // Rate-limit to ~2x refresh so we never busy-spin. The deadline is
            // measured from the START of the frame, so the period is
            // max(render, interval), not render + interval (a render faster than
            // the interval just sleeps the difference; a slower one runs as-is).
            // Capped wait keeps the g_unloading check responsive. When a frame
            // overruns its budget, SwitchToThread still yields the quantum.
            if (hFrameTimer) {
                LARGE_INTEGER qpcAfter;
                QueryPerformanceCounter(&qpcAfter);
                double spentMs = (qpcAfter.QuadPart - qpcFrameStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
                double waitMs = frameIntervalMs - spentMs;
                if (waitMs > 0.1) {
                    LARGE_INTEGER due;
                    due.QuadPart = -(LONGLONG)(waitMs * 10000.0);   // 100ns units
                    SetWaitableTimer(hFrameTimer, &due, 0, nullptr, nullptr, FALSE);
                    WaitForSingleObject(hFrameTimer, 100);
                } else {
                    SwitchToThread();   // overran the budget - yield the quantum anyway
                }
            } else {
                Sleep(1);   // last resort: never spin
            }
        }
    }

    if (hFrameTimer) { CloseHandle(hFrameTimer); hFrameTimer = nullptr; }
    if (!renderOk) MacGenieSkipRender(data);

    // -------------------- COMMON TEARDOWN (identical to the modern engine) -----
    if (data->isRising && data->hRealWnd && IsWindow(data->hRealWnd)) {
        // Reveal the real window the same way it was hidden.
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (data->isRising && !data->hRealWnd && hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    // The auto-hide deferred path keeps transitions disabled through the real
    // (deferred) minimize below; a close finishes its own window below; every
    // other path re-enables them now.
    if (!data->deferredMinimize && !data->isClosing) {
        MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
    }
    if (data->isClosing) MacGenieFinishClose(data);

    // Only what was actually created is freed (render setup can stop part-way).
    delete[] yb;
    if (hCanvasDC) {
        if (hOldCanvas) SelectObject(hCanvasDC, hOldCanvas);
        DeleteDC(hCanvasDC);
    }
    if (hCanvas) DeleteObject(hCanvas);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);

    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    // Auto-hide "unhide" completion (Potassiumuncher's engine) - same as the modern
    // thread, so the auto-hide feature behaves identically under the classic style.
    if (data->deferredMinimize) {
        int unhideMs = data->unhideDurationMs;
        int animMs = data->durationMs;
        if (data->requestedUnhide && unhideMs > animMs) {
            // Chunked sleep so an unload (which joins this thread) never waits out
            // the up-to-~5 s unhide delay.
            int remaining = unhideMs - animMs;
            while (remaining > 0 && !g_unloading.load(std::memory_order_relaxed)) {
                int chunk = remaining < 20 ? remaining : 20;
                Sleep(chunk);
                remaining -= chunk;
            }
        }
        if (!g_unloading.load(std::memory_order_relaxed) && IsWindow(data->hRealWnd)) {
            SetPropW(data->hRealWnd, L"GenieBypass", (HANDLE)1);
            SendMessageTimeoutW(data->hRealWnd, WM_SYSCOMMAND, SC_MINIMIZE, 0, SMTO_NORMAL, 1000, NULL);
            RemovePropW(data->hRealWnd, L"GenieBypass");
        }
        if (IsWindow(data->hRealWnd)) {
            MacGenieSetCloak(data->hRealWnd, FALSE);
            MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
        }
        if (data->requestedUnhide && !g_unloading.load(std::memory_order_relaxed)) {
            UINT nextCloaked = 0;
            bool nextReady = data->hNextApp && IsWindow(data->hNextApp) &&
                             IsWindowVisible(data->hNextApp) && !IsIconic(data->hNextApp) &&
                             (FAILED(DwmGetWindowAttribute(data->hNextApp, DWMWA_CLOAKED,
                                                           &nextCloaked, sizeof(nextCloaked))) ||
                              !nextCloaked);
            if (nextReady) {
                SetForegroundWindow(data->hNextApp);
            } else {
                SetForegroundWindow(FindWindowW(L"Progman", NULL));
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// SCALE engine: macOS-style Scale minimize/restore/close effect.
// Keeps the window as a crisp rounded rectangle and smoothly scales and glides
// it straight into the dock icon (or close edge) while preserving aspect ratio.
// Uses a single Direct2D FillRoundedRectangle per frame (zero per-frame path
// allocations) for minimal CPU/GPU cost, with full Z-order preservation and
// identical teardown to Modern and Classic.
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadScale(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float origLeft = (float)data->targetRect.left;
    const float origTop  = (float)data->targetRect.top;
    const float origW    = (float)data->width;
    const float origH    = (float)data->height;
    const float origCx   = origLeft + origW * 0.5f;
    const float origCy   = origTop  + origH * 0.5f;

    MONITORINFO mi = {0};
    mi.cbSize = sizeof(MONITORINFO);
    HMONITOR hMon = data->hMon;
    if (!hMon || !GetMonitorInfoW(hMon, &mi)) {
        mi.rcMonitor.left = 0; mi.rcMonitor.top = 0;
        mi.rcMonitor.right = GetSystemMetrics(SM_CXSCREEN);
        mi.rcMonitor.bottom = GetSystemMetrics(SM_CYSCREEN);
    }

    const float dpiScale = MacGenieGetMonitorDpi(hMon) / 96.0f;

    // Target center point (dock icon center, or screen edge center on close).
    float targetCx = (float)data->targetDockX;
    if (targetCx < (float)mi.rcMonitor.left) targetCx = (float)mi.rcMonitor.left;
    if (targetCx > (float)mi.rcMonitor.right) targetCx = (float)mi.rcMonitor.right;

    float targetCy = (float)mi.rcMonitor.bottom - 28.0f * dpiScale;
    HWND hTrayGeom = FindTaskbarForMonitor(hMon);
    if (hTrayGeom) {
        RECT tr;
        if (GetWindowRect(hTrayGeom, &tr)) {
            int th = tr.bottom - tr.top;
            if (th > 0) {
                bool taskbarOnTop = (tr.top + tr.bottom) < (mi.rcMonitor.top + mi.rcMonitor.bottom);
                if (taskbarOnTop) {
                    targetCy = (float)tr.top + (float)th * 0.5f;
                } else if (th > (int)(56.0f * dpiScale) && tr.bottom >= mi.rcMonitor.bottom - 4) {
                    // Tall dock (e.g. MacOS Style Dock): land dead-center on the dock icon band.
                    int minIconY = mi.rcMonitor.bottom - (int)(160.0f * dpiScale);
                    int maxIconY = mi.rcMonitor.bottom - (int)(12.0f * dpiScale);
                    int pubCenterY = Wh_GetIntValue(L"mg_dockCenterY", 0);
                    if (data->hasTargetDockY &&
                        data->targetDockY >= minIconY && data->targetDockY <= maxIconY) {
                        targetCy = (float)data->targetDockY;
                    } else if (pubCenterY >= minIconY && pubCenterY <= maxIconY) {
                        targetCy = (float)pubCenterY;
                    } else {
                        targetCy = (float)mi.rcMonitor.bottom - 34.0f * dpiScale;
                    }
                } else {
                    targetCy = (float)tr.top + (float)th * 0.5f;
                }
            }
        }
    }

    if (data->isClosing) {
        const int direction = g_closeDirection.load(std::memory_order_relaxed);
        if (direction == 0) {
            targetCx = (float)mi.rcMonitor.left + 12.0f * dpiScale;
            targetCy = (float)(mi.rcMonitor.top + mi.rcMonitor.bottom) * 0.5f;
        } else if (direction == 1) {
            targetCx = (float)mi.rcMonitor.right - 12.0f * dpiScale;
            targetCy = (float)(mi.rcMonitor.top + mi.rcMonitor.bottom) * 0.5f;
        } else if (direction == 3) {
            targetCx = (float)(mi.rcMonitor.left + mi.rcMonitor.right) * 0.5f;
            targetCy = (float)mi.rcMonitor.bottom - 12.0f * dpiScale;
        } else {
            targetCx = (float)(mi.rcMonitor.left + mi.rcMonitor.right) * 0.5f;
            targetCy = (float)mi.rcMonitor.top + 12.0f * dpiScale;
        }
    }

    // Preserve aspect ratio as the window shrinks smoothly to dock-icon scale.
    const float maxSide = fmaxf(origW, origH);
    float endScale = (maxSide > 1.0f) ? ((44.0f * dpiScale) / maxSide) : 0.08f;
    if (endScale < 0.05f) endScale = 0.05f;
    if (endScale > 0.22f) endScale = 0.22f;
    const float endW = origW * endScale;
    const float endH = origH * endScale;

    // Tight canvas spanning the convex hull of the start and end rectangles.
    const int pad = 4;
    int boundLeft   = (int)floorf(fminf(origLeft, targetCx - endW * 0.5f)) - pad;
    int boundRight  = (int)ceilf(fmaxf(origLeft + origW, targetCx + endW * 0.5f)) + pad;
    int boundTop    = (int)floorf(fminf(origTop, targetCy - endH * 0.5f)) - pad;
    int boundBottom = (int)ceilf(fmaxf(origTop + origH, targetCy + endH * 0.5f)) + pad;

    RECT monUnion = GetGenieMonitorUnion(data->targetRect, data->hMon);
    ClampGenieCanvas(boundLeft, boundTop, boundRight, boundBottom,
                     data->targetRect, (int)targetCx, monUnion);
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft   = boundLeft;
    int vTop    = boundTop;
    int vWidth  = boundRight - boundLeft;
    int vHeight = boundBottom - boundTop;
    if (vWidth < 1) vWidth = 1;
    if (vHeight < 1) vHeight = 1;

    HDC hScreenDC = NULL;
    HDC hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL;
    HBITMAP hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);

        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(
            ghostExStyle,
            L"STATIC", NULL, WS_POPUP,
            vLeft, vTop, vWidth, vHeight,
            NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (data->isRising) SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }

        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;

    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT
        );
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
            );
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            if (snapshotBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
                );
                rt->CreateBitmapBrush(snapshotBmp, &brushProps, nullptr, &bmpBrush);
            }
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush);

    const double animDur = (double)data->durationMs;
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    double frameIntervalMs = 1000.0 / 240.0;
    DWM_TIMING_INFO ti = { sizeof(ti) };
    if (SUCCEEDED(DwmGetCompositionTimingInfo(NULL, &ti)) && ti.rateRefresh.uiDenominator) {
        double hz = (double)ti.rateRefresh.uiNumerator / ti.rateRefresh.uiDenominator;
        frameIntervalMs = 1000.0 / (hz * 2.0);
    }
    HANDLE hFrameTimer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!hFrameTimer) {
        hFrameTimer = CreateWaitableTimerExW(nullptr, nullptr, 0,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    }

    const bool punchyRestore = g_punchyRestore.load(std::memory_order_relaxed);
    BOOL firstFrame = TRUE;
    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;
        const float baseCorner = (data->cornerRadius >= 0.0f) ? data->cornerRadius : (8.0f * dpiScale);

        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);

            float raw_p = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);
            float eased_p = MacGenieEaseProgress(raw_p, data->isRising, punchyRestore);
            // 0 = full window in place, 1 = scaled down at dock icon; restore reverses.
            float t = data->isRising ? (1.0f - eased_p) : eased_p;

            // Smooth fade near the dock icon so the scaled rectangle melts cleanly in/out.
            float fade = 1.0f;
            if (t > 0.65f) {
                float u = (1.0f - t) / 0.35f;
                if (u < 0.0f) u = 0.0f;
                if (u > 1.0f) u = 1.0f;
                fade = u * u * (3.0f - 2.0f * u);
            }

            float curScale = 1.0f + (endScale - 1.0f) * t;
            float curW = origW * curScale;
            float curH = origH * curScale;
            float curCx = origCx + (targetCx - origCx) * t;
            float curCy = origCy + (targetCy - origCy) * t;
            float curX = (curCx - curW * 0.5f) - (float)vLeft;
            float curY = (curCy - curH * 0.5f) - (float)vTop;

            float r = (baseCorner > 0.0f) ? fminf(baseCorner * curScale, fminf(curW, curH) * 0.25f) : 0.0f;

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            bmpBrush->SetTransform(D2D1::Matrix3x2F(
                curScale, 0.0f,
                0.0f, curScale,
                curX, curY
            ));
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                D2D1::RectF(curX, curY, curX + curW, curY + curH),
                r, r
            );
            rt->FillRoundedRectangle(rr, bmpBrush);
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)(255.0f * fade), AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame) break;
            if (g_unloading.load(std::memory_order_relaxed)) break;

            if (firstFrame) {
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            }

            if (hFrameTimer) {
                LARGE_INTEGER qpcAfter;
                QueryPerformanceCounter(&qpcAfter);
                double spentMs = (qpcAfter.QuadPart - qpcFrameStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
                double waitMs = frameIntervalMs - spentMs;
                if (waitMs > 0.1) {
                    LARGE_INTEGER due;
                    due.QuadPart = -(LONGLONG)(waitMs * 10000.0);
                    SetWaitableTimer(hFrameTimer, &due, 0, nullptr, nullptr, FALSE);
                    WaitForSingleObject(hFrameTimer, 100);
                } else {
                    SwitchToThread();
                }
            } else {
                Sleep(1);
            }
        }
    }

    if (hFrameTimer) { CloseHandle(hFrameTimer); hFrameTimer = nullptr; }
    if (!d2dOk) MacGenieSkipRender(data);

    // -------------------- COMMON TEARDOWN --------------------
    if (data->isRising && data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (data->isRising && !data->hRealWnd && hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    if (!data->deferredMinimize && !data->isClosing) {
        MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
    }
    if (data->isClosing) MacGenieFinishClose(data);

    if (bmpBrush) { bmpBrush->Release(); bmpBrush = nullptr; }
    if (snapshotBmp) { snapshotBmp->Release(); snapshotBmp = nullptr; }
    if (rt) { rt->Release(); rt = nullptr; }

    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);

    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    if (data->deferredMinimize) {
        int unhideMs = data->unhideDurationMs;
        int animMs = data->durationMs;
        if (data->requestedUnhide && unhideMs > animMs) {
            int remaining = unhideMs - animMs;
            while (remaining > 0 && !g_unloading.load(std::memory_order_relaxed)) {
                int chunk = remaining < 20 ? remaining : 20;
                Sleep(chunk);
                remaining -= chunk;
            }
        }
        if (!g_unloading.load(std::memory_order_relaxed) && IsWindow(data->hRealWnd)) {
            SetPropW(data->hRealWnd, L"GenieBypass", (HANDLE)1);
            SendMessageTimeoutW(data->hRealWnd, WM_SYSCOMMAND, SC_MINIMIZE, 0, SMTO_NORMAL, 1000, NULL);
            RemovePropW(data->hRealWnd, L"GenieBypass");
        }
        if (IsWindow(data->hRealWnd)) {
            MacGenieSetCloak(data->hRealWnd, FALSE);
            MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
        }
        if (data->requestedUnhide && !g_unloading.load(std::memory_order_relaxed)) {
            UINT nextCloaked = 0;
            bool nextReady = data->hNextApp && IsWindow(data->hNextApp) &&
                             IsWindowVisible(data->hNextApp) && !IsIconic(data->hNextApp) &&
                             (FAILED(DwmGetWindowAttribute(data->hNextApp, DWMWA_CLOAKED,
                                                           &nextCloaked, sizeof(nextCloaked))) ||
                              !nextCloaked);
            if (nextReady) {
                SetForegroundWindow(data->hNextApp);
            } else {
                SetForegroundWindow(FindWindowW(L"Progman", NULL));
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}


// -------------------------------------------------------------------------
// Shared high-resolution frame pacer helper for Open / Close FX threads
// -------------------------------------------------------------------------
static double MacGenieGetFrameIntervalMs() {
    double frameIntervalMs = 1000.0 / 240.0;
    DWM_TIMING_INFO ti = { sizeof(ti) };
    if (SUCCEEDED(DwmGetCompositionTimingInfo(NULL, &ti)) && ti.rateRefresh.uiDenominator) {
        double hz = (double)ti.rateRefresh.uiNumerator / ti.rateRefresh.uiDenominator;
        frameIntervalMs = 1000.0 / (hz * 2.0);
    }
    return frameIntervalMs;
}

static HANDLE MacGenieCreateFrameTimer() {
    HANDLE hTimer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!hTimer) {
        hTimer = CreateWaitableTimerExW(nullptr, nullptr, 0,
                                        TIMER_MODIFY_STATE | SYNCHRONIZE);
    }
    return hTimer;
}

static void MacGeniePaceFrame(HANDLE hFrameTimer, const LARGE_INTEGER& qpcFrameStart,
                              const LARGE_INTEGER& qpcFreq, double frameIntervalMs) {
    if (hFrameTimer) {
        LARGE_INTEGER qpcAfter;
        QueryPerformanceCounter(&qpcAfter);
        double spentMs = (qpcAfter.QuadPart - qpcFrameStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
        double waitMs = frameIntervalMs - spentMs;
        if (waitMs > 0.1) {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)(waitMs * 10000.0);
            SetWaitableTimer(hFrameTimer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(hFrameTimer, 100);
        } else {
            SwitchToThread();
        }
    } else {
        Sleep(1);
    }
}

// Fast deterministic integer hash -> [0.0, 1.0)
static inline float MacGenieHash01(uint32_t x, uint32_t y, uint32_t salt) {
    uint32_t h = x * 374761393u + y * 668265263u + salt * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return (float)(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

// -------------------------------------------------------------------------
// APP OPEN FX engine: macOS Spring Pop, Glide Up, Center Expand (Direct2D)
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadLaunchFx(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float origLeft = (float)data->targetRect.left;
    const float origTop  = (float)data->targetRect.top;
    const float origW    = (float)data->width;
    const float origH    = (float)data->height;
    const float origCx   = origLeft + origW * 0.5f;
    const float origCy   = origTop  + origH * 0.5f;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;

    const int pad = (int)ceilf(36.0f * dpiScale);
    int boundLeft   = data->targetRect.left - pad;
    int boundRight  = data->targetRect.right + pad;
    int boundTop    = data->targetRect.top - pad;
    int boundBottom = data->targetRect.bottom + pad;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft   = boundLeft;
    int vTop    = boundTop;
    int vWidth  = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;
    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            if (snapshotBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->CreateBitmapBrush(snapshotBmp, &brushProps, nullptr, &bmpBrush);
            }
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush);

    const double animDur = (double)std::clamp(data->durationMs, 80, 1400);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const bool punchyRestore = g_punchyRestore.load(std::memory_order_relaxed);
    const float inten = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;
    const int style = data->effectStyle;
    const float baseCorner = (data->cornerRadius >= 0.0f) ? data->cornerRadius : (8.0f * dpiScale);
    BOOL firstFrame = TRUE;

    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;

        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float p = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);

            float scaleX = 1.0f, scaleY = 1.0f, dy = 0.0f, fade = 1.0f;
            if (style == MACGENIE_LAUNCH_POP) {
                float amp = 0.14f * inten;
                float rawSpring = 1.0f - expf(-4.3f * p) * cosf((4.15f + 0.50f * inten) * p);
                if (p > 0.84f) {
                    float b = (p - 0.84f) / 0.16f;
                    b = b * b * (3.0f - 2.0f * b);
                    rawSpring = rawSpring + (1.0f - rawSpring) * b;
                }
                if (lastFrame) rawSpring = 1.0f;
                scaleX = scaleY = (1.0f - amp) + amp * rawSpring;
                dy = (1.0f - fminf(1.0f, rawSpring)) * 8.0f * inten * dpiScale;
                float ft = fminf(1.0f, p / 0.48f);
                fade = ft * ft * (3.0f - 2.0f * ft);
            } else if (style == MACGENIE_LAUNCH_GLIDE) {
                float e = MacGenieEaseProgress(p, TRUE, punchyRestore);
                float amp = 0.04f * inten;
                scaleX = scaleY = (1.0f - amp) + amp * e;
                dy = (1.0f - e) * 28.0f * inten * dpiScale;
                fade = fminf(1.0f, e * 1.35f);
            } else if (style == MACGENIE_LAUNCH_FADE_ZOOM) {
                float e = MacGenieEaseProgress(p, TRUE, punchyRestore);
                float amp = 0.07f * inten;
                scaleX = scaleY = (1.0f - amp) + amp * e;
                dy = (1.0f - e) * 4.0f * inten * dpiScale;
                fade = e;
            } else {  // MACGENIE_LAUNCH_UNFOLD
                float e = MacGenieEaseProgress(p, TRUE, punchyRestore);
                float ax = fminf(0.32f, 0.18f * inten);
                float ay = fminf(0.55f, 0.36f * inten);
                scaleX = (1.0f - ax) + ax * e;
                scaleY = (1.0f - ay) + ay * e;
                fade = fminf(1.0f, e * 1.40f);
            }

            float curW = origW * scaleX;
            float curH = origH * scaleY;
            float curX = (origCx - curW * 0.5f) - (float)vLeft;
            float curY = (origCy + dy - curH * 0.5f) - (float)vTop;
            float r = fminf(baseCorner, fminf(curW, curH) * 0.25f);

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));
            bmpBrush->SetTransform(D2D1::Matrix3x2F(scaleX, 0.0f, 0.0f, scaleY, curX, curY));
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                D2D1::RectF(curX, curY, curX + curW, curY + curH), r, r);
            rt->FillRoundedRectangle(rr, bmpBrush);
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)std::clamp((int)(fade * 255.0f), 0, 255), AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);

    // Reveal the real window cleanly (or briefly hold finished synthetic preview frame)
    if (data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    if (bmpBrush) bmpBrush->Release();
    if (snapshotBmp) snapshotBmp->Release();
    if (rt) rt->Release();
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// CLOSE FX engine: macOS Pop Out & TV Shutoff (CRT Collapse) (Direct2D)
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadClosePopTv(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float origLeft = (float)data->targetRect.left;
    const float origTop  = (float)data->targetRect.top;
    const float origW    = (float)data->width;
    const float origH    = (float)data->height;
    const float origCx   = origLeft + origW * 0.5f;
    const float origCy   = origTop  + origH * 0.5f;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;

    const int padX = (int)ceilf(origW * 0.05f + 24.0f * dpiScale);
    const int padY = (int)ceilf(24.0f * dpiScale);
    int boundLeft   = data->targetRect.left - padX;
    int boundRight  = data->targetRect.right + padX;
    int boundTop    = data->targetRect.top - padY;
    int boundBottom = data->targetRect.bottom + padY;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft   = boundLeft;
    int vTop    = boundTop;
    int vWidth  = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;
    ID2D1SolidColorBrush* flashBrush = nullptr;
    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            if (snapshotBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->CreateBitmapBrush(snapshotBmp, &brushProps, nullptr, &bmpBrush);
            }
            rt->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.96f, 1.0f, 1.0f), &flashBrush);
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush);

    const double animDur = (double)data->durationMs;
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const int style = data->effectStyle;
    const float baseCorner = (data->cornerRadius >= 0.0f) ? data->cornerRadius : (8.0f * dpiScale);
    BOOL firstFrame = TRUE;

    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;

        for (;;) {
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float p = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            const float inten = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;
            float fade = 1.0f;
            if (style == MACGENIE_CLOSE_POP) {
                float e = p * p * (3.0f - 2.0f * p);
                float curScale = fmaxf(0.55f, 1.0f - 0.14f * inten * e);
                float dy = e * 8.0f * inten * dpiScale;
                float curW = origW * curScale;
                float curH = origH * curScale;
                float curX = (origCx - curW * 0.5f) - (float)vLeft;
                float curY = (origCy + dy - curH * 0.5f) - (float)vTop;
                float r = fminf(baseCorner, fminf(curW, curH) * 0.25f);
                fade = 1.0f - e;

                bmpBrush->SetTransform(D2D1::Matrix3x2F(curScale, 0.0f, 0.0f, curScale, curX, curY));
                D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    D2D1::RectF(curX, curY, curX + curW, curY + curH), r, r);
                rt->FillRoundedRectangle(rr, bmpBrush);
            } else if (style == MACGENIE_CLOSE_VORTEX) {
                float e = p * p * (2.4f - 1.4f * p);
                float curScale = fmaxf(0.06f, 1.0f - 0.94f * e);
                float angleDeg = 28.0f * inten * e;
                float cxLocal = origCx - (float)vLeft;
                float cyLocal = origCy - (float)vTop;
                fade = 1.0f - powf(p, 1.45f);
                D2D1::Matrix3x2F mat =
                    D2D1::Matrix3x2F::Translation(-origW * 0.5f, -origH * 0.5f) *
                    D2D1::Matrix3x2F::Scale(curScale, curScale) *
                    D2D1::Matrix3x2F::Rotation(angleDeg) *
                    D2D1::Matrix3x2F::Translation(cxLocal, cyLocal);
                rt->SetTransform(mat);
                bmpBrush->SetTransform(D2D1::Matrix3x2F::Identity());
                float r = fminf(baseCorner, fminf(origW, origH) * 0.25f);
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(0.0f, 0.0f, origW, origH), r, r), bmpBrush);
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
            } else {  // MACGENIE_CLOSE_TV
                const float lineH = fmaxf(2.5f * dpiScale, 2.0f);
                if (p < 0.56f) {
                    float u = p / 0.56f;
                    float eu = u * u * (3.0f - 2.0f * u);
                    float curH = origH + (lineH - origH) * eu;
                    float scaleY = curH / origH;
                    float scaleX = 1.0f + 0.035f * inten * sinf(eu * kPi);
                    float curW = origW * scaleX;
                    float curX = (origCx - curW * 0.5f) - (float)vLeft;
                    float curY = (origCy - curH * 0.5f) - (float)vTop;
                    float r = fminf(baseCorner, fminf(curW, curH) * 0.5f);

                    bmpBrush->SetTransform(D2D1::Matrix3x2F(scaleX, 0.0f, 0.0f, scaleY, curX, curY));
                    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                        D2D1::RectF(curX, curY, curX + curW, curY + curH), r, r);
                    rt->FillRoundedRectangle(rr, bmpBrush);
                    if (flashBrush && eu > 0.35f) {
                        float glow = (eu - 0.35f) / 0.65f;
                        flashBrush->SetOpacity(fminf(1.0f, glow * 0.85f * inten));
                        rt->FillRoundedRectangle(rr, flashBrush);
                    }
                } else {
                    float u = (p - 0.56f) / 0.44f;
                    float eu = u * u;
                    float curW = fmaxf(lineH * 1.6f, origW * (1.0f - eu));
                    float curH = lineH * (1.0f + 0.6f * sinf(u * kPi));
                    float curX = (origCx - curW * 0.5f) - (float)vLeft;
                    float curY = (origCy - curH * 0.5f) - (float)vTop;
                    float alphaLine = 1.0f - fmaxf(0.0f, (u - 0.45f) / 0.55f);
                    if (flashBrush && alphaLine > 0.01f) {
                        // Soft outer CRT phosphor halo
                        flashBrush->SetOpacity(alphaLine * 0.30f);
                        float haloPad = 5.0f * dpiScale;
                        rt->FillRoundedRectangle(
                            D2D1::RoundedRect(
                                D2D1::RectF(curX - haloPad, curY - haloPad,
                                            curX + curW + haloPad, curY + curH + haloPad),
                                curH + haloPad, curH + haloPad),
                            flashBrush);
                        // Bright core scanline / flash dot
                        flashBrush->SetOpacity(alphaLine);
                        rt->FillRoundedRectangle(
                            D2D1::RoundedRect(
                                D2D1::RectF(curX, curY, curX + curW, curY + curH),
                                curH * 0.5f, curH * 0.5f),
                            flashBrush);
                    }
                }
            }
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)std::clamp((int)(fade * 255.0f), 0, 255), AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (!d2dOk) MacGenieSkipRender(data);
    MacGenieFinishClose(data);

    if (flashBrush) flashBrush->Release();
    if (bmpBrush) bmpBrush->Release();
    if (snapshotBmp) snapshotBmp->Release();
    if (rt) rt->Release();
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// CLOSE FX engine: Glass Shatter (tumbling Direct2D shards under gravity)
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadCloseShatter(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float origLeft = (float)data->targetRect.left;
    const float origTop  = (float)data->targetRect.top;
    const float origW    = (float)data->width;
    const float origH    = (float)data->height;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;

    const int padX   = std::min((int)(140.0f * dpiScale), data->width / 5 + (int)(32.0f * dpiScale));
    const int padTop = std::min((int)(64.0f * dpiScale), data->height / 8 + (int)(20.0f * dpiScale));
    const int padBot = std::min((int)(280.0f * dpiScale), data->height / 2 + (int)(80.0f * dpiScale));
    int boundLeft   = data->targetRect.left - padX;
    int boundRight  = data->targetRect.right + padX;
    int boundTop    = data->targetRect.top - padTop;
    int boundBottom = data->targetRect.bottom + padBot;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft   = boundLeft;
    int vTop    = boundTop;
    int vWidth  = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;
    ID2D1SolidColorBrush* glintBrush = nullptr;
    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            if (snapshotBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->CreateBitmapBrush(snapshotBmp, &brushProps, nullptr, &bmpBrush);
            }
            rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &glintBrush);
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush);

    struct Shard {
        float x0, y0, x1, y1, cx, cy;
        float vx, vy, grav, rotDeg, delay;
    };
    std::vector<Shard> shards;
    if (d2dOk) {
        const float aspect = origW / fmaxf(1.0f, origH);
        const int cols = std::clamp((int)roundf(sqrtf(84.0f * aspect)), 6, 13);
        const int rows = std::clamp((int)roundf(84.0f / (float)cols), 5, 11);
        const float tw = origW / (float)cols;
        const float th = origH / (float)rows;
        shards.reserve((size_t)cols * rows);
        const float midX = origW * 0.5f, midY = origH * 0.5f;
        const float maxDist = sqrtf(midX * midX + midY * midY) + 1.0f;
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                Shard s{};
                s.x0 = c * tw;
                s.y0 = r * th;
                s.x1 = (c + 1 == cols) ? origW : (c + 1) * tw;
                s.y1 = (r + 1 == rows) ? origH : (r + 1) * th;
                s.cx = (s.x0 + s.x1) * 0.5f;
                s.cy = (s.y0 + s.y1) * 0.5f;
                float rx = (s.cx - midX) / maxDist;
                float ry = (s.cy - midY) / maxDist;
                float h1 = MacGenieHash01((uint32_t)c, (uint32_t)r, 11) - 0.5f;
                float h2 = MacGenieHash01((uint32_t)c, (uint32_t)r, 29) - 0.5f;
                float h3 = MacGenieHash01((uint32_t)c, (uint32_t)r, 53);
                float h4 = MacGenieHash01((uint32_t)c, (uint32_t)r, 97) - 0.5f;
                s.vx = (rx * 180.0f + h1 * 140.0f) * dpiScale;
                float intenS = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;
                s.vx *= intenS;
                s.vy = (ry * 90.0f - 55.0f + h2 * 110.0f) * dpiScale * intenS;
                s.grav = (520.0f + h3 * 360.0f) * dpiScale * (0.65f + 0.35f * intenS);
                s.rotDeg = h4 * 150.0f * intenS;
                float dist01 = sqrtf(rx * rx + ry * ry);
                s.delay = fminf(0.14f, dist01 * 0.10f + h3 * 0.04f);
                shards.push_back(s);
            }
        }
    }

    const double animDur = (double)data->durationMs;
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    BOOL firstFrame = TRUE;
    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;
        const float offX = origLeft - (float)vLeft;
        const float offY = origTop  - (float)vTop;
        bmpBrush->SetTransform(D2D1::Matrix3x2F::Identity());

        for (;;) {
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float p = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            for (const auto& s : shards) {
                float u = (p - s.delay) / fmaxf(0.1f, 1.0f - s.delay);
                if (u < 0.0f) u = 0.0f;
                if (u >= 1.0f) continue;

                float dx = s.vx * u;
                float dy = s.vy * u + 0.5f * s.grav * u * u;
                float ang = s.rotDeg * u;
                float sc = 1.0f - 0.14f * u;
                float alpha = 1.0f - u * u;

                D2D1::Matrix3x2F mat =
                    D2D1::Matrix3x2F::Translation(-s.cx, -s.cy) *
                    D2D1::Matrix3x2F::Scale(sc, sc) *
                    D2D1::Matrix3x2F::Rotation(ang) *
                    D2D1::Matrix3x2F::Translation(offX + s.cx + dx, offY + s.cy + dy);
                rt->SetTransform(mat);
                bmpBrush->SetOpacity(alpha);
                D2D1_RECT_F rc = D2D1::RectF(s.x0, s.y0, s.x1, s.y1);
                rt->FillRectangle(rc, bmpBrush);
                if (glintBrush && u > 0.01f && u < 0.65f) {
                    float glint = sinf((u / 0.65f) * kPi) * 0.32f * alpha;
                    glintBrush->SetOpacity(glint);
                    rt->DrawRectangle(rc, glintBrush, 1.0f * dpiScale);
                }
            }
            rt->SetTransform(D2D1::Matrix3x2F::Identity());
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (!d2dOk) MacGenieSkipRender(data);
    MacGenieFinishClose(data);

    if (glintBrush) glintBrush->Release();
    if (bmpBrush) bmpBrush->Release();
    if (snapshotBmp) snapshotBmp->Release();
    if (rt) rt->Release();
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// CLOSE FX engine: Thanos Snap (Dust Disintegration)
// Sweeps an organic wispy wave from top-right to bottom-left, keeping intact
// pixels razor-sharp while crumbling the trailing edge into drifting ash specks.
// -------------------------------------------------------------------------
static inline DWORD MacGenieAshTintPBGRA(DWORD p, float ashMix) {
    uint32_t a = (p >> 24) & 0xFFu;
    if (a == 0) return 0;
    uint32_t r = (p >> 16) & 0xFFu;
    uint32_t g = (p >> 8) & 0xFFu;
    uint32_t b = p & 0xFFu;
    // Warm cinematic ash gray (#C0B4A4) premultiplied by pixel alpha
    uint32_t ashR = (192u * a) >> 8;
    uint32_t ashG = (180u * a) >> 8;
    uint32_t ashB = (164u * a) >> 8;
    uint32_t k = (uint32_t)(ashMix * 256.0f);
    uint32_t invK = 256u - k;
    r = (r * invK + ashR * k) >> 8;
    g = (g * invK + ashG * k) >> 8;
    b = (b * invK + ashB * k) >> 8;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static inline DWORD MacGenieScalePBGRA(DWORD p, uint32_t a256) {
    uint32_t a = (((p >> 24) & 0xFFu) * a256) >> 8;
    if (a == 0) return 0;
    uint32_t r = (((p >> 16) & 0xFFu) * a256) >> 8;
    uint32_t g = (((p >> 8) & 0xFFu) * a256) >> 8;
    uint32_t b = ((p & 0xFFu) * a256) >> 8;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static inline DWORD MacGenieOverPBGRA(DWORD dst, DWORD src) {
    uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 0) return dst;
    if (sa == 255u || dst == 0) return src;
    uint32_t invA = 255u - sa;
    uint32_t da = (dst >> 24) & 0xFFu;
    uint32_t dr = (dst >> 16) & 0xFFu;
    uint32_t dg = (dst >> 8) & 0xFFu;
    uint32_t db = dst & 0xFFu;
    uint32_t oa = sa + ((da * invA + 127u) / 255u);
    uint32_t or_ = ((src >> 16) & 0xFFu) + ((dr * invA + 127u) / 255u);
    uint32_t og = ((src >> 8) & 0xFFu) + ((dg * invA + 127u) / 255u);
    uint32_t ob = (src & 0xFFu) + ((db * invA + 127u) / 255u);
    if (oa > 255u) oa = 255u;
    if (or_ > 255u) or_ = 255u;
    if (og > 255u) og = 255u;
    if (ob > 255u) ob = 255u;
    return (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

DWORD WINAPI MacGenieAnimThreadCloseSnap(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const int W = data->width;
    const int H = data->height;
    const int origLeft = data->targetRect.left;
    const int origTop  = data->targetRect.top;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;

    const int padLeft  = (int)(24.0f * dpiScale);
    const int padRight = std::min((int)(250.0f * dpiScale), W / 3 + (int)(72.0f * dpiScale));
    const int padTop   = std::min((int)(190.0f * dpiScale), H / 3 + (int)(56.0f * dpiScale));
    const int padBot   = (int)(44.0f * dpiScale);

    int boundLeft   = origLeft - padLeft;
    int boundRight  = origLeft + W + padRight;
    int boundTop    = origTop - padTop;
    int boundBottom = origTop + H + padBot;
    bool renderOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int boundW = std::max(1, boundRight - boundLeft);
    int boundH = std::max(1, boundBottom - boundTop);

    HWND hGhost = NULL;
    HDC hScreenDC = NULL, hCanvasDC = NULL;
    BYTE* pBits = NULL;
    HBITMAP hCanvas = NULL, hOldCanvas = NULL;
    if (renderOk) {
        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 boundLeft, boundTop, boundW, boundH, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }
        hScreenDC = GetDC(NULL);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = boundW;
        bmi.bmiHeader.biHeight = -boundH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hScreenDC) {
            hCanvas = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, (void**)&pBits, NULL, 0);
            hCanvasDC = CreateCompatibleDC(hScreenDC);
        }
        if (hCanvas && hCanvasDC) hOldCanvas = (HBITMAP)SelectObject(hCanvasDC, hCanvas);
        renderOk = hGhost && hScreenDC && hCanvas && pBits && hCanvasDC && hOldCanvas;
    }

    struct SnapCell {
        uint16_t sx, sy;
        uint8_t sw, sh;
        float t0, invLife;
        float vx, vy, ax, ay, curlAmp, curlPhase;
        DWORD colA, colB;
        int8_t offBx, offBy;
    };

    const DWORD* src32 = (const DWORD*)data->pBits;
    std::vector<SnapCell> cells;
    int cell = 5;
    if (renderOk) {
        cell = std::clamp((int)roundf(sqrtf((float)W * (float)H / 16000.0f)), 4, 9);
        const int cols = (W + cell - 1) / cell;
        const int rows = (H + cell - 1) / cell;
        const int cCols = cols / 4 + 2;
        const int cRows = rows / 4 + 2;
        std::vector<float> coarse((size_t)cCols * cRows);
        for (int cy = 0; cy < cRows; ++cy) {
            for (int cx = 0; cx < cCols; ++cx) {
                coarse[(size_t)cy * cCols + cx] = MacGenieHash01((uint32_t)cx, (uint32_t)cy, 7);
            }
        }
        auto sampleCoarse = [&](int gx, int gy) -> float {
            float fx = (float)gx * 0.25f;
            float fy = (float)gy * 0.25f;
            int x0 = (int)fx, y0 = (int)fy;
            float tx = fx - (float)x0, ty = fy - (float)y0;
            float v00 = coarse[(size_t)y0 * cCols + x0];
            float v10 = coarse[(size_t)y0 * cCols + x0 + 1];
            float v01 = coarse[(size_t)(y0 + 1) * cCols + x0];
            float v11 = coarse[(size_t)(y0 + 1) * cCols + x0 + 1];
            float a = v00 + (v10 - v00) * tx;
            float b = v01 + (v11 - v01) * tx;
            return a + (b - a) * ty;
        };

        cells.reserve((size_t)cols * rows);
        const float driftScale = fminf(1.0f, fmaxf(0.55f, sqrtf((float)W * (float)H) / 900.0f)) * dpiScale;
        for (int gy = 0; gy < rows; ++gy) {
            const int sy = gy * cell;
            const int sh = std::min(cell, H - sy);
            const float v = (float)gy / (float)std::max(1, rows - 1);
            for (int gx = 0; gx < cols; ++gx) {
                const int sx = gx * cell;
                const int sw = std::min(cell, W - sx);
                const float u = (float)gx / (float)std::max(1, cols - 1);

                DWORD pxA = src32[(size_t)(sy + sh / 2) * W + (sx + sw / 2)];
                DWORD pxB = src32[(size_t)(sy + (sh > 2 ? sh - 1 : 0)) * W + (sx + (sw > 2 ? sw - 1 : 0))];
                if (((pxA | pxB) & 0xFF000000u) == 0) continue;
                if ((pxA & 0xFF000000u) == 0) pxA = pxB;
                if ((pxB & 0xFF000000u) == 0) pxB = pxA;

                float macroN = sampleCoarse(gx, gy);
                float microN = MacGenieHash01((uint32_t)gx, (uint32_t)gy, 19);
                float r1 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, 37);
                float r2 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, 61);
                float r3 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, 83);
                float r4 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, 107);

                // Sweeps organically from top-right corner down to bottom-left
                float wave = 0.62f * (1.0f - u) + 0.38f * v;
                float t0 = std::clamp(wave * 0.48f + macroN * 0.15f + microN * 0.08f - 0.07f, 0.0f, 0.56f);
                float life = 0.36f + r1 * 0.08f;
                if (t0 + life > 0.995f) life = fmaxf(0.18f, 0.995f - t0);

                SnapCell sc{};
                sc.sx = (uint16_t)sx;
                sc.sy = (uint16_t)sy;
                sc.sw = (uint8_t)sw;
                sc.sh = (uint8_t)sh;
                sc.t0 = t0;
                sc.invLife = 1.0f / life;
                float intenD = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;
                sc.vx = (48.0f + r2 * 95.0f) * driftScale * intenD;
                sc.vy = -(36.0f + r3 * 88.0f) * driftScale * intenD;
                sc.ax = (55.0f + r1 * 110.0f) * driftScale * intenD;
                sc.ay = -(30.0f + r4 * 75.0f) * driftScale * intenD;
                sc.curlAmp = (10.0f + r3 * 22.0f) * driftScale;
                sc.curlPhase = r4 * 6.283185f;
                sc.colA = MacGenieAshTintPBGRA(pxA, 0.16f + r1 * 0.14f);
                sc.colB = MacGenieAshTintPBGRA(pxB, 0.24f + r2 * 0.18f);
                sc.offBx = (int8_t)((int)(r1 * (float)sw) - sw / 2);
                sc.offBy = (int8_t)((int)(r2 * (float)sh) - sh / 2);
                cells.push_back(sc);
            }
        }
    }

    const double totalMs = (double)data->durationMs;
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const int canvasStride = boundW * 4;
    const int baseOffX = origLeft - boundLeft;
    const int baseOffY = origTop  - boundTop;
    int prevMinY = boundH;
    int prevMaxY = -1;
    BOOL firstFrame = TRUE;

    if (renderOk) {
        DWORD* dst32 = (DWORD*)pBits;
        for (;;) {
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= totalMs);
            float p = lastFrame ? 1.0f : (float)(elapsedMs / totalMs);

            if (prevMinY <= prevMaxY) {
                memset(pBits + (size_t)prevMinY * canvasStride, 0,
                       (size_t)(prevMaxY - prevMinY + 1) * canvasStride);
            }

            int curMinY = boundH;
            int curMaxY = -1;

            auto drawGrain = [&](int gx, int gy, int gs, DWORD col) {
                if (col == 0) return;
                int y0 = gx < boundW ? std::max(0, gy) : boundH;
                int y1 = std::min(boundH, gy + gs);
                int x0 = std::max(0, gx);
                int x1 = std::min(boundW, gx + gs);
                if (x0 >= x1 || y0 >= y1) return;
                if (y0 < curMinY) curMinY = y0;
                if (y1 - 1 > curMaxY) curMaxY = y1 - 1;
                for (int y = y0; y < y1; ++y) {
                    DWORD* row = dst32 + (size_t)y * boundW;
                    for (int x = x0; x < x1; ++x) {
                        row[x] = MacGenieOverPBGRA(row[x], col);
                    }
                }
            };

            for (const auto& sc : cells) {
                if (p <= sc.t0) {
                    // Intact cell: copy crisp original snapshot pixels directly
                    int dstX0 = baseOffX + (int)sc.sx;
                    int dstY0 = baseOffY + (int)sc.sy;
                    int copyX0 = std::max(0, dstX0);
                    int copyX1 = std::min(boundW, dstX0 + (int)sc.sw);
                    int copyY0 = std::max(0, dstY0);
                    int copyY1 = std::min(boundH, dstY0 + (int)sc.sh);
                    if (copyX0 < copyX1 && copyY0 < copyY1) {
                        if (copyY0 < curMinY) curMinY = copyY0;
                        if (copyY1 - 1 > curMaxY) curMaxY = copyY1 - 1;
                        const int srcXOff = (int)sc.sx + (copyX0 - dstX0);
                        const size_t rowBytes = (size_t)(copyX1 - copyX0) * 4;
                        for (int y = copyY0; y < copyY1; ++y) {
                            const int srcY = (int)sc.sy + (y - dstY0);
                            memcpy(dst32 + (size_t)y * boundW + copyX0,
                                   src32 + (size_t)srcY * W + srcXOff, rowBytes);
                        }
                    }
                } else {
                    float age = (p - sc.t0) * sc.invLife;
                    if (age >= 1.0f) continue;
                    float fade = 1.0f - age;
                    fade = fade * fade;
                    uint32_t a256 = (uint32_t)(fade * 256.0f);
                    if (a256 < 3u) continue;

                    float age2 = age * age;
                    float dx = sc.vx * age + sc.ax * age2 +
                               sinf(age * 7.2f + sc.curlPhase) * sc.curlAmp * age;
                    float dy = sc.vy * age + sc.ay * age2 +
                               cosf(age * 5.8f + sc.curlPhase) * (sc.curlAmp * 0.55f) * age;

                    int px0 = baseOffX + (int)sc.sx + (int)dx;
                    int py0 = baseOffY + (int)sc.sy + (int)dy;
                    int gsA = (age < 0.30f) ? std::min(3, cell) : (age < 0.70f ? 2 : 1);
                    drawGrain(px0, py0, gsA, MacGenieScalePBGRA(sc.colA, a256));

                    if (age < 0.88f) {
                        int px1 = baseOffX + (int)sc.sx + sc.offBx + (int)(dx * 1.18f);
                        int py1 = baseOffY + (int)sc.sy + sc.offBy + (int)(dy * 1.12f);
                        int gsB = (age < 0.45f) ? 2 : 1;
                        drawGrain(px1, py1, gsB, MacGenieScalePBGRA(sc.colB, (a256 * 210u) >> 8));
                    }
                }
            }
            prevMinY = curMinY;
            prevMaxY = curMaxY;

            POINT ptDst = { boundLeft, boundTop };
            SIZE  sz    = { boundW, boundH };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hCanvasDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (!renderOk) MacGenieSkipRender(data);
    MacGenieFinishClose(data);

    if (hCanvasDC) {
        if (hOldCanvas) SelectObject(hCanvasDC, hOldCanvas);
        DeleteDC(hCanvasDC);
    }
    if (hCanvas) DeleteObject(hCanvas);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// CLOSE FX engine: Fire (Burn Up with Glowing Char Edge, Flames & Sparks)
// Ignites organically from the bottom edge upward with charred pre-heat rim,
// buoyant additive flame tongues, drifting smoke wisps, and flying embers.
// -------------------------------------------------------------------------
static inline DWORD MacGenieFirePalettePBGRA(float heat, uint32_t alpha255) {
    if (alpha255 == 0) return 0;
    heat = std::clamp(heat, 0.0f, 1.0f);
    float rf = 0.0f, gf = 0.0f, bf = 0.0f;
    if (heat >= 0.78f) {
        float t = (heat - 0.78f) / 0.22f;
        rf = 255.0f;
        gf = 212.0f + 40.0f * t;
        bf = 64.0f + 150.0f * t;
    } else if (heat >= 0.48f) {
        float t = (heat - 0.48f) / 0.30f;
        rf = 255.0f;
        gf = 98.0f + 114.0f * t;
        bf = 12.0f + 52.0f * t;
    } else if (heat >= 0.20f) {
        float t = (heat - 0.20f) / 0.28f;
        rf = 185.0f + 70.0f * t;
        gf = 26.0f + 72.0f * t;
        bf = 6.0f + 6.0f * t;
    } else {
        float t = heat / 0.20f;
        rf = 38.0f + 147.0f * t;
        gf = 30.0f - 4.0f * t;
        bf = 28.0f - 22.0f * t;
    }
    uint32_t r = ((uint32_t)rf * alpha255 + 127u) / 255u;
    uint32_t g = ((uint32_t)gf * alpha255 + 127u) / 255u;
    uint32_t b = ((uint32_t)bf * alpha255 + 127u) / 255u;
    if (r > alpha255) r = alpha255;
    if (g > alpha255) g = alpha255;
    if (b > alpha255) b = alpha255;
    return (alpha255 << 24) | (r << 16) | (g << 8) | b;
}

static inline DWORD MacGenieCharTintPBGRA(DWORD p, float uChar) {
    uint32_t a = (p >> 24) & 0xFFu;
    if (a == 0) return 0;
    uint32_t r = (p >> 16) & 0xFFu;
    uint32_t g = (p >> 8) & 0xFFu;
    uint32_t b = p & 0xFFu;
    if (uChar < 0.52f) {
        // Scorch & darken just ahead of the flame front
        float t = uChar / 0.52f;
        uint32_t k = (uint32_t)(t * 210.0f);
        uint32_t invK = 256u - k;
        uint32_t cr = (26u * a) >> 8;
        uint32_t cg = (10u * a) >> 8;
        uint32_t cb = (6u * a) >> 8;
        r = (r * invK + cr * k) >> 8;
        g = (g * invK + cg * k) >> 8;
        b = (b * invK + cb * k) >> 8;
    } else {
        // Incandescent burning rim right on ignition
        float t = (uChar - 0.52f) / 0.48f;
        DWORD rim = MacGenieFirePalettePBGRA(0.45f + 0.50f * t, a);
        uint32_t k = (uint32_t)((0.45f + 0.55f * t) * 256.0f);
        uint32_t invK = 256u - k;
        r = (r * invK + ((rim >> 16) & 0xFFu) * k) >> 8;
        g = (g * invK + ((rim >> 8) & 0xFFu) * k) >> 8;
        b = (b * invK + (rim & 0xFFu) * k) >> 8;
    }
    if (r > a) r = a;
    if (g > a) g = a;
    if (b > a) b = a;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static inline DWORD MacGenieFireBlendPBGRA(DWORD dst, DWORD src) {
    uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 0) return dst;
    if (dst == 0) return src;
    uint32_t da = (dst >> 24) & 0xFFu;
    uint32_t invA = 255u - sa;
    uint32_t oa = sa + ((da * invA + 127u) / 255u);
    if (oa > 255u) oa = 255u;
    // Luminous additive-boosted RGB clamped strictly to oa for valid premultiplied ULW_ALPHA
    uint32_t dstKeep = 256u - (sa >> 1);
    uint32_t or_ = ((src >> 16) & 0xFFu) + ((((dst >> 16) & 0xFFu) * dstKeep) >> 8);
    uint32_t og  = ((src >> 8)  & 0xFFu) + ((((dst >> 8)  & 0xFFu) * dstKeep) >> 8);
    uint32_t ob  = (src         & 0xFFu) + (((dst         & 0xFFu) * dstKeep) >> 8);
    if (or_ > oa) or_ = oa;
    if (og  > oa) og  = oa;
    if (ob  > oa) ob  = oa;
    return (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

DWORD WINAPI MacGenieAnimThreadCloseFire(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const int W = data->width;
    const int H = data->height;
    const int origLeft = data->targetRect.left;
    const int origTop  = data->targetRect.top;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float intenD = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    const int padSide = (int)ceilf(48.0f * dpiScale * intenD);
    const int padTop  = std::min((int)ceilf(240.0f * dpiScale * intenD), H / 2 + (int)ceilf(84.0f * dpiScale));
    const int padBot  = (int)ceilf(28.0f * dpiScale);

    int boundLeft   = origLeft - padSide;
    int boundRight  = origLeft + W + padSide;
    int boundTop    = origTop - padTop;
    int boundBottom = origTop + H + padBot;
    bool renderOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int boundW = std::max(1, boundRight - boundLeft);
    int boundH = std::max(1, boundBottom - boundTop);

    HWND hGhost = NULL;
    HDC hScreenDC = NULL, hCanvasDC = NULL;
    BYTE* pBits = NULL;
    HBITMAP hCanvas = NULL, hOldCanvas = NULL;
    if (renderOk) {
        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 boundLeft, boundTop, boundW, boundH, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }
        hScreenDC = GetDC(NULL);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = boundW;
        bmi.bmiHeader.biHeight = -boundH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hScreenDC) {
            hCanvas = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, (void**)&pBits, NULL, 0);
            hCanvasDC = CreateCompatibleDC(hScreenDC);
        }
        if (hCanvas && hCanvasDC) hOldCanvas = (HBITMAP)SelectObject(hCanvasDC, hCanvas);
        renderOk = hGhost && hScreenDC && hCanvas && pBits && hCanvasDC && hOldCanvas;
    }

    struct FireCell {
        uint16_t sx, sy;
        uint8_t sw, sh;
        uint8_t flags;  // bit 0 = hasSpark
        float t0, invLife;
        float vx, vy, ay, swayAmp, swayPhase;
        float heatBias;
    };

    const DWORD* src32 = (const DWORD*)data->pBits;
    std::vector<FireCell> cells;
    int cell = 5;
    const uint32_t seed = (uint32_t)(GetTickCount64() & 0xFFFFu) + 17u;
    if (renderOk) {
        cell = std::clamp((int)roundf(sqrtf((float)W * (float)H / 17000.0f)), 4, 8);
        const int cols = (W + cell - 1) / cell;
        const int rows = (H + cell - 1) / cell;

        // 2-octave smooth noise for organic licking flame fronts
        const int c1Cols = cols / 8 + 3;
        const int c1Rows = rows / 8 + 3;
        std::vector<float> n1((size_t)c1Cols * c1Rows);
        for (int cy = 0; cy < c1Rows; ++cy) {
            for (int cx = 0; cx < c1Cols; ++cx) {
                n1[(size_t)cy * c1Cols + cx] = MacGenieHash01((uint32_t)cx, (uint32_t)cy, seed + 11u);
            }
        }
        const int c2Cols = cols / 3 + 3;
        const int c2Rows = rows / 3 + 3;
        std::vector<float> n2((size_t)c2Cols * c2Rows);
        for (int cy = 0; cy < c2Rows; ++cy) {
            for (int cx = 0; cx < c2Cols; ++cx) {
                n2[(size_t)cy * c2Cols + cx] = MacGenieHash01((uint32_t)cx, (uint32_t)cy, seed + 29u);
            }
        }
        auto sampleGrid = [](std::vector<float> const& grid, int gw, float fx, float fy) -> float {
            int x0 = (int)fx, y0 = (int)fy;
            float tx = fx - (float)x0, ty = fy - (float)y0;
            tx = tx * tx * (3.0f - 2.0f * tx);
            ty = ty * ty * (3.0f - 2.0f * ty);
            float v00 = grid[(size_t)y0 * gw + x0];
            float v10 = grid[(size_t)y0 * gw + x0 + 1];
            float v01 = grid[(size_t)(y0 + 1) * gw + x0];
            float v11 = grid[(size_t)(y0 + 1) * gw + x0 + 1];
            float a = v00 + (v10 - v00) * tx;
            float b = v01 + (v11 - v01) * tx;
            return a + (b - a) * ty;
        };

        cells.reserve((size_t)cols * rows);
        const float riseScale = fminf(1.15f, fmaxf(0.58f, sqrtf((float)W * (float)H) / 860.0f)) * dpiScale * intenD;
        for (int gy = 0; gy < rows; ++gy) {
            const int sy = gy * cell;
            const int sh = std::min(cell, H - sy);
            const float v = (float)gy / (float)std::max(1, rows - 1);  // 0 top .. 1 bottom
            for (int gx = 0; gx < cols; ++gx) {
                const int sx = gx * cell;
                const int sw = std::min(cell, W - sx);
                const float u = (float)gx / (float)std::max(1, cols - 1);

                DWORD pxMid = src32[(size_t)(sy + sh / 2) * W + (sx + sw / 2)];
                if ((pxMid & 0xFF000000u) == 0) {
                    DWORD pxAlt = src32[(size_t)sy * W + sx];
                    if ((pxAlt & 0xFF000000u) == 0) continue;
                }

                float macro = sampleGrid(n1, c1Cols, (float)gx * 0.125f, (float)gy * 0.125f);
                float med   = sampleGrid(n2, c2Cols, (float)gx * 0.333f, (float)gy * 0.333f);
                float r1    = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 43u);
                float r2    = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 67u);
                float r3    = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 97u);
                float r4    = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 131u);

                // Ignite from bottom upward with organic curved tongues (center/edges catch slightly faster)
                float edgeDip = 0.08f * sinf(u * 3.1415926f * 2.0f + macro * 2.0f);
                float burnWave = (1.0f - v) * 0.50f + macro * 0.17f + med * 0.09f + edgeDip;
                float t0 = std::clamp(burnWave - 0.06f, 0.01f, 0.62f);
                float life = 0.30f + r1 * 0.11f;
                if (t0 + life > 0.995f) life = fmaxf(0.18f, 0.995f - t0);

                FireCell fc{};
                fc.sx = (uint16_t)sx;
                fc.sy = (uint16_t)sy;
                fc.sw = (uint8_t)sw;
                fc.sh = (uint8_t)sh;
                fc.flags = (r4 < 0.38f) ? 1u : 0u;
                fc.t0 = t0;
                fc.invLife = 1.0f / life;
                fc.vx = (r2 - 0.5f) * 34.0f * riseScale;
                fc.vy = -(72.0f + r3 * 95.0f) * riseScale;
                fc.ay = -(68.0f + r1 * 105.0f) * riseScale;
                fc.swayAmp = (8.0f + r2 * 18.0f) * riseScale;
                fc.swayPhase = r4 * 6.283185f;
                fc.heatBias = (r3 - 0.5f) * 0.16f;
                cells.push_back(fc);
            }
        }
    }

    const double totalMs = (double)data->durationMs;
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const int canvasStride = boundW * 4;
    const int baseOffX = origLeft - boundLeft;
    const int baseOffY = origTop  - boundTop;
    int prevMinY = boundH;
    int prevMaxY = -1;
    BOOL firstFrame = TRUE;
    constexpr float kPreChar = 0.085f;

    if (renderOk) {
        DWORD* dst32 = (DWORD*)pBits;
        for (;;) {
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= totalMs);
            float p = lastFrame ? 1.0f : (float)(elapsedMs / totalMs);

            if (prevMinY <= prevMaxY) {
                memset(pBits + (size_t)prevMinY * canvasStride, 0,
                       (size_t)(prevMaxY - prevMinY + 1) * canvasStride);
            }

            int curMinY = boundH;
            int curMaxY = -1;

            auto drawFireBox = [&](int gx, int gy, int gw, int gh, DWORD col, bool flameBlend) {
                if (col == 0) return;
                int x0 = std::max(0, gx);
                int x1 = std::min(boundW, gx + gw);
                int y0 = std::max(0, gy);
                int y1 = std::min(boundH, gy + gh);
                if (x0 >= x1 || y0 >= y1) return;
                if (y0 < curMinY) curMinY = y0;
                if (y1 - 1 > curMaxY) curMaxY = y1 - 1;
                for (int y = y0; y < y1; ++y) {
                    DWORD* row = dst32 + (size_t)y * boundW;
                    if (flameBlend) {
                        for (int x = x0; x < x1; ++x) row[x] = MacGenieFireBlendPBGRA(row[x], col);
                    } else {
                        for (int x = x0; x < x1; ++x) row[x] = MacGenieOverPBGRA(row[x], col);
                    }
                }
            };

            if (!lastFrame) {
                // Pass 1: Intact and charring/glowing pre-ignition window cells
                for (const auto& fc : cells) {
                    if (p <= fc.t0) {
                        int dstX0 = baseOffX + (int)fc.sx;
                        int dstY0 = baseOffY + (int)fc.sy;
                        int copyX0 = std::max(0, dstX0);
                        int copyX1 = std::min(boundW, dstX0 + (int)fc.sw);
                        int copyY0 = std::max(0, dstY0);
                        int copyY1 = std::min(boundH, dstY0 + (int)fc.sh);
                        if (copyX0 >= copyX1 || copyY0 >= copyY1) continue;
                        if (copyY0 < curMinY) curMinY = copyY0;
                        if (copyY1 - 1 > curMaxY) curMaxY = copyY1 - 1;
                        const int srcXOff = (int)fc.sx + (copyX0 - dstX0);

                        if (p <= fc.t0 - kPreChar) {
                            const size_t rowBytes = (size_t)(copyX1 - copyX0) * 4;
                            for (int y = copyY0; y < copyY1; ++y) {
                                const int srcY = (int)fc.sy + (y - dstY0);
                                memcpy(dst32 + (size_t)y * boundW + copyX0,
                                       src32 + (size_t)srcY * W + srcXOff, rowBytes);
                            }
                        } else {
                            float uChar = std::clamp((p - (fc.t0 - kPreChar)) / kPreChar, 0.0f, 1.0f);
                            for (int y = copyY0; y < copyY1; ++y) {
                                const int srcY = (int)fc.sy + (y - dstY0);
                                const DWORD* sRow = src32 + (size_t)srcY * W + srcXOff;
                                DWORD* dRow = dst32 + (size_t)y * boundW + copyX0;
                                const int cnt = copyX1 - copyX0;
                                for (int k = 0; k < cnt; ++k) {
                                    dRow[k] = MacGenieCharTintPBGRA(sRow[k], uChar);
                                }
                            }
                        }
                    }
                }

                // Pass 2: Rising flames, smoke wisps, and glowing sparks composited on top
                for (const auto& fc : cells) {
                    if (p <= fc.t0) continue;
                    float age = (p - fc.t0) * fc.invLife;
                    if (age >= 1.0f) continue;

                    float age2 = age * age;
                    float sway = sinf(age * 10.5f + fc.swayPhase) * fc.swayAmp * (0.35f + age);
                    float dx = fc.vx * age + sway;
                    float dy = fc.vy * age + fc.ay * age2;

                    int px0 = baseOffX + (int)fc.sx + (int)dx;
                    int py0 = baseOffY + (int)fc.sy + (int)dy;

                    // Main buoyant flame tongue
                    if (age < 0.66f) {
                        float fa = age / 0.66f;
                        float heat = std::clamp(0.98f - fa * 0.78f + fc.heatBias, 0.14f, 1.0f);
                        float fade = (fa < 0.12f) ? (0.72f + 0.28f * (fa / 0.12f)) : ((1.0f - fa) * (1.0f - fa * 0.35f));
                        uint32_t a255 = (uint32_t)std::clamp((int)(fade * 235.0f), 0, 235);
                        int fw = std::max(2, (int)roundf((float)cell * (1.15f - fa * 0.72f)));
                        int fh = std::max(2, (int)roundf((float)cell * (1.45f - fa * 0.65f)));
                        drawFireBox(px0, py0 - fh / 3, fw, fh, MacGenieFirePalettePBGRA(heat, a255), true);
                    }

                    // Trailing cooler ember-smoke wisp
                    if (age > 0.18f && age < 0.86f) {
                        float sa = (age - 0.18f) / 0.68f;
                        float sFade = (1.0f - sa) * (1.0f - sa);
                        uint32_t sa255 = (uint32_t)std::clamp((int)(sFade * 95.0f), 0, 110);
                        float sHeat = std::clamp(0.26f - sa * 0.24f, 0.0f, 0.35f);
                        int sxP = px0 + (int)(sway * 0.45f);
                        int syP = py0 + (int)(dy * 0.22f);
                        int ss = (sa < 0.5f) ? std::max(2, cell - 1) : 2;
                        drawFireBox(sxP, syP, ss, ss, MacGenieFirePalettePBGRA(sHeat, sa255), false);
                    }

                    // Crisp high-flying incandescent sparks/embers
                    if (fc.flags & 1u) {
                        float spFade = 1.0f - age;
                        spFade = spFade * spFade;
                        float twinkle = 0.72f + 0.28f * sinf(age * 28.0f + fc.swayPhase);
                        uint32_t ea255 = (uint32_t)std::clamp((int)(spFade * twinkle * 255.0f), 0, 255);
                        if (ea255 > 8u) {
                            int ex = baseOffX + (int)fc.sx + (int)(dx * 1.45f + cosf(age * 13.0f + fc.swayPhase) * (fc.swayAmp * 0.55f));
                            int ey = baseOffY + (int)fc.sy + (int)(dy * 1.52f);
                            int es = (age < 0.45f) ? 2 : 1;
                            float eHeat = std::clamp(0.96f - age * 0.42f, 0.48f, 1.0f);
                            drawFireBox(ex, ey, es, es, MacGenieFirePalettePBGRA(eHeat, ea255), true);
                        }
                    }
                }
            }
            prevMinY = curMinY;
            prevMaxY = curMaxY;

            POINT ptDst = { boundLeft, boundTop };
            SIZE  sz    = { boundW, boundH };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hCanvasDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (!renderOk) MacGenieSkipRender(data);
    MacGenieFinishClose(data);

    if (hCanvasDC) {
        if (hOldCanvas) SelectObject(hCanvasDC, hOldCanvas);
        DeleteDC(hCanvasDC);
    }
    if (hCanvas) DeleteObject(hCanvas);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// OPEN & CLOSE FX engine: Glitch (RGB Chromatic Split, Slice Tearing & Scanlines)
// Shared high-FPS pixel engine for both MACGENIE_LAUNCH_GLITCH (materialize &
// snap cleanly into focus) and MACGENIE_CLOSE_GLITCH (corrupt, tear & drop out).
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadGlitch(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const bool isClosing = (data->isClosing != FALSE);
    const int W = data->width;
    const int H = data->height;
    const int origLeft = data->targetRect.left;
    const int origTop  = data->targetRect.top;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float inten = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    const int padX = (int)ceilf(88.0f * dpiScale * inten);
    const int padY = (int)ceilf(24.0f * dpiScale);
    int boundLeft   = origLeft - padX;
    int boundRight  = origLeft + W + padX;
    int boundTop    = origTop - padY;
    int boundBottom = origTop + H + padY;
    bool renderOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int boundW = std::max(1, boundRight - boundLeft);
    int boundH = std::max(1, boundBottom - boundTop);

    HWND hGhost = NULL;
    HDC hScreenDC = NULL, hCanvasDC = NULL;
    BYTE* pBits = NULL;
    HBITMAP hCanvas = NULL, hOldCanvas = NULL;
    if (renderOk) {
        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 boundLeft, boundTop, boundW, boundH, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (isClosing) SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
        }
        hScreenDC = GetDC(NULL);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = boundW;
        bmi.bmiHeader.biHeight = -boundH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hScreenDC) {
            hCanvas = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, (void**)&pBits, NULL, 0);
            hCanvasDC = CreateCompatibleDC(hScreenDC);
        }
        if (hCanvas && hCanvasDC) hOldCanvas = (HBITMAP)SelectObject(hCanvasDC, hCanvas);
        renderOk = hGhost && hScreenDC && hCanvas && pBits && hCanvasDC && hOldCanvas;
    }

    const double totalMs = (double)std::clamp(data->durationMs, 80, 1500);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const DWORD* src32 = (const DWORD*)data->pBits;
    const int canvasStride = boundW * 4;
    const int baseOffX = origLeft - boundLeft;
    const int baseOffY = origTop  - boundTop;
    const uint32_t seed = (uint32_t)(GetTickCount64() & 0xFFFFu) + (isClosing ? 53u : 137u);
    int prevMinY = boundH;
    int prevMaxY = -1;
    BOOL firstFrame = TRUE;

    if (renderOk) {
        DWORD* dst32 = (DWORD*)pBits;
        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= totalMs);
            float p = lastFrame ? 1.0f : (float)fmin(elapsedMs / totalMs, 1.0);

            if (prevMinY <= prevMaxY) {
                memset(pBits + (size_t)prevMinY * canvasStride, 0,
                       (size_t)(prevMaxY - prevMinY + 1) * canvasStride);
            }
            int curMinY = boundH;
            int curMaxY = -1;

            // Compute glitch intensity envelope & overall opacity
            float glitchAmp = 0.0f;
            float dropoutChance = 0.0f;
            float overallAlpha = 1.0f;
            if (isClosing) {
                if (lastFrame) {
                    overallAlpha = 0.0f;
                    glitchAmp = 0.0f;
                } else if (p < 0.16f) {
                    float t = p / 0.16f;
                    glitchAmp = 0.18f + 0.42f * t;
                    dropoutChance = 0.03f * t;
                } else if (p < 0.72f) {
                    float t = (p - 0.16f) / 0.56f;
                    glitchAmp = 0.60f + 0.40f * t;
                    dropoutChance = 0.05f + 0.30f * t * t;
                } else {
                    float t = (p - 0.72f) / 0.28f;
                    glitchAmp = 1.0f + 0.35f * t;
                    dropoutChance = 0.35f + 0.60f * t;
                    overallAlpha = 1.0f - t * t;
                }
            } else {
                // Opening: materialize from digital glitch bursts and lock cleanly to crisp original
                if (lastFrame || p >= 0.90f) {
                    glitchAmp = 0.0f;
                    dropoutChance = 0.0f;
                    overallAlpha = 1.0f;
                } else if (p < 0.24f) {
                    float t = p / 0.24f;
                    glitchAmp = 1.05f - 0.25f * t;
                    dropoutChance = 0.46f * (1.0f - t);
                    overallAlpha = 0.32f + 0.68f * t;
                } else if (p < 0.70f) {
                    float t = (p - 0.24f) / 0.46f;
                    float decay = (1.0f - t) * (1.0f - t);
                    glitchAmp = 0.80f * decay + 0.06f;
                    dropoutChance = 0.08f * decay;
                    overallAlpha = 1.0f;
                } else {
                    // Brief micro-twitch lock-in (0.70..0.90)
                    float t = (p - 0.70f) / 0.20f;
                    glitchAmp = (t < 0.45f) ? 0.22f : 0.06f * (1.0f - t);
                    dropoutChance = 0.0f;
                    overallAlpha = 1.0f;
                }
            }

            const uint32_t tick = (uint32_t)(p * (18.0f + 8.0f * inten));
            const uint32_t a256All = (uint32_t)std::clamp((int)(overallAlpha * 256.0f), 0, 256);

            if (a256All > 2u) {
                if (glitchAmp <= 0.005f) {
                    // Pixel-exact crisp copy (clean handoff on launch finish)
                    int copyX0 = std::max(0, baseOffX);
                    int copyX1 = std::min(boundW, baseOffX + W);
                    int copyY0 = std::max(0, baseOffY);
                    int copyY1 = std::min(boundH, baseOffY + H);
                    if (copyX0 < copyX1 && copyY0 < copyY1) {
                        curMinY = copyY0;
                        curMaxY = copyY1 - 1;
                        const int srcX0 = copyX0 - baseOffX;
                        const size_t rowBytes = (size_t)(copyX1 - copyX0) * 4;
                        for (int y = copyY0; y < copyY1; ++y) {
                            memcpy(dst32 + (size_t)y * boundW + copyX0,
                                   src32 + (size_t)(y - baseOffY) * W + srcX0, rowBytes);
                        }
                    }
                } else {
                    // Subtle whole-window vertical micro-jitter on peak glitch frames
                    int jitterY = 0;
                    if (glitchAmp > 0.55f && MacGenieHash01(tick, 3u, seed) < 0.35f) {
                        jitterY = (int)roundf((MacGenieHash01(tick, 5u, seed) - 0.5f) * 14.0f * dpiScale * inten);
                    }

                    // Slice window vertically into variable-height horizontal glitch bands
                    const int maxSlices = 26;
                    int sy = 0;
                    for (int si = 0; sy < H && si < maxSlices; ++si) {
                        float rH = MacGenieHash01(tick, (uint32_t)si, seed + 19u);
                        int sliceH = (si == maxSlices - 1)
                                         ? (H - sy)
                                         : std::max(4, (int)roundf((float)H * (0.018f + rH * rH * 0.095f)));
                        if (sy + sliceH > H) sliceH = H - sy;

                        float rDrop  = MacGenieHash01(tick, (uint32_t)si, seed + 41u);
                        float rTear  = MacGenieHash01(tick, (uint32_t)si, seed + 73u);
                        float rDir   = MacGenieHash01(tick, (uint32_t)si, seed + 97u);
                        float rRgb   = MacGenieHash01(tick, (uint32_t)si, seed + 127u);
                        float rSrcY  = MacGenieHash01(tick, (uint32_t)si, seed + 157u);

                        if (rDrop < dropoutChance) {
                            sy += sliceH;
                            continue;
                        }

                        // Horizontal slice tear
                        int dx = 0;
                        float tearProb = fminf(0.92f, 0.22f + 0.65f * glitchAmp);
                        if (rTear < tearProb) {
                            float mag = (10.0f + 58.0f * (rTear / fmaxf(0.01f, tearProb))) * glitchAmp * inten * dpiScale;
                            dx = (int)roundf((rDir < 0.5f ? -1.0f : 1.0f) * mag);
                        }

                        // RGB chromatic split (Red shifted -rgbShift, Cyan G+B shifted +rgbShift)
                        int rgbShift = 0;
                        if (rRgb < fminf(0.95f, 0.35f + 0.60f * glitchAmp)) {
                            float rawRgb = (3.0f + 18.0f * rRgb) * glitchAmp * inten * dpiScale;
                            rgbShift = std::clamp((int)roundf(rawRgb), 1, std::max(2, padX / 2));
                            if (rDir >= 0.5f) rgbShift = -rgbShift;
                        }

                        // Occasional vertical slice source jump on strong glitches
                        int srcYOff = 0;
                        if (glitchAmp > 0.50f && rSrcY < 0.16f) {
                            srcYOff = (int)roundf((rSrcY * 6.25f - 0.5f) * 28.0f * dpiScale);
                        }

                        bool scanDark = (glitchAmp > 0.32f && (dx != 0 || rgbShift != 0));
                        int absRgb = std::abs(rgbShift);

                        for (int dy = 0; dy < sliceH; ++dy) {
                            int srcY = std::clamp(sy + dy + srcYOff, 0, H - 1);
                            int dstY = baseOffY + sy + dy + jitterY;
                            if (dstY < 0 || dstY >= boundH) continue;

                            const DWORD* sRow = src32 + (size_t)srcY * W;
                            DWORD* dRow = dst32 + (size_t)dstY * boundW;
                            const bool dimLine = scanDark && ((dstY & 1) != 0);

                            if (rgbShift == 0 && !dimLine && a256All == 256u) {
                                int dstX0 = baseOffX + dx;
                                int cx0 = std::max(0, dstX0);
                                int cx1 = std::min(boundW, dstX0 + W);
                                if (cx0 < cx1) {
                                    if (dstY < curMinY) curMinY = dstY;
                                    if (dstY > curMaxY) curMaxY = dstY;
                                    memcpy(dRow + cx0, sRow + (cx0 - dstX0), (size_t)(cx1 - cx0) * 4);
                                }
                            } else {
                                int spanX0 = baseOffX + dx - absRgb;
                                int spanX1 = baseOffX + dx + W + absRgb;
                                int cx0 = std::max(0, spanX0);
                                int cx1 = std::min(boundW, spanX1);
                                if (cx0 >= cx1) continue;
                                if (dstY < curMinY) curMinY = dstY;
                                if (dstY > curMaxY) curMaxY = dstY;

                                const int relBase = baseOffX + dx;
                                for (int x = cx0; x < cx1; ++x) {
                                    int sxR = (x - relBase) + rgbShift;
                                    int sxC = (x - relBase) - rgbShift;
                                    DWORD pR = (sxR >= 0 && sxR < W) ? sRow[sxR] : 0u;
                                    DWORD pC = (sxC >= 0 && sxC < W) ? sRow[sxC] : 0u;
                                    uint32_t aR = (pR >> 24) & 0xFFu;
                                    uint32_t aC = (pC >> 24) & 0xFFu;
                                    uint32_t oa = (aR > aC) ? aR : aC;
                                    if (oa == 0) continue;
                                    uint32_t or_ = (pR >> 16) & 0xFFu;
                                    uint32_t og  = (pC >> 8)  & 0xFFu;
                                    uint32_t ob  = pC & 0xFFu;
                                    if (dimLine) {
                                        or_ = (or_ * 218u) >> 8;
                                        og  = (og  * 218u) >> 8;
                                        ob  = (ob  * 218u) >> 8;
                                    }
                                    DWORD outPx = (oa << 24) | (or_ << 16) | (og << 8) | ob;
                                    if (a256All < 256u) outPx = MacGenieScalePBGRA(outPx, a256All);
                                    dRow[x] = outPx;
                                }
                            }
                        }
                        sy += sliceH;
                    }

                    // Crisp electric cyan / cyberpunk magenta / white digital tear accent bars
                    if (glitchAmp > 0.24f) {
                        const int barCount = std::min(6, 2 + (int)(glitchAmp * 3.5f));
                        for (int bi = 0; bi < barCount; ++bi) {
                            float rb0 = MacGenieHash01(tick, (uint32_t)bi, seed + 211u);
                            if (rb0 > 0.72f) continue;
                            float rbY = MacGenieHash01(tick, (uint32_t)bi, seed + 229u);
                            float rbX = MacGenieHash01(tick, (uint32_t)bi, seed + 251u);
                            float rbW = MacGenieHash01(tick, (uint32_t)bi, seed + 277u);
                            float rbC = MacGenieHash01(tick, (uint32_t)bi, seed + 307u);

                            int barH = std::max(2, (int)roundf((2.0f + rb0 * 4.5f) * dpiScale));
                            int barW = std::max(24, (int)roundf((float)W * (0.14f + rbW * 0.55f)));
                            int barX = baseOffX + (int)roundf((rbX - 0.15f) * (float)W);
                            int barY = baseOffY + (int)roundf(rbY * (float)std::max(1, H - barH));

                            uint32_t ba = (uint32_t)std::clamp((int)((135.0f + 95.0f * fminf(1.0f, glitchAmp)) * overallAlpha), 0, 230);
                            if (ba < 10u) continue;
                            uint32_t cr = 255u, cg = 255u, cb = 255u;
                            if (rbC < 0.44f) { cr = 0u; cg = 242u; cb = 255u; }        // Electric Cyan
                            else if (rbC < 0.84f) { cr = 255u; cg = 32u; cb = 128u; }  // Cyber Magenta
                            DWORD barCol = (ba << 24) | (((cr * ba) / 255u) << 16) |
                                           (((cg * ba) / 255u) << 8) | ((cb * ba) / 255u);

                            int x0 = std::max(0, barX);
                            int x1 = std::min(boundW, barX + barW);
                            int y0 = std::max(0, barY);
                            int y1 = std::min(boundH, barY + barH);
                            if (x0 >= x1 || y0 >= y1) continue;
                            if (y0 < curMinY) curMinY = y0;
                            if (y1 - 1 > curMaxY) curMaxY = y1 - 1;
                            for (int y = y0; y < y1; ++y) {
                                DWORD* row = dst32 + (size_t)y * boundW;
                                for (int x = x0; x < x1; ++x) row[x] = MacGenieOverPBGRA(row[x], barCol);
                            }
                        }
                    }
                }
            }
            prevMinY = curMinY;
            prevMaxY = curMaxY;

            POINT ptDst = { boundLeft, boundTop };
            SIZE  sz    = { boundW, boundH };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hCanvasDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (isClosing && data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else if (isClosing) {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);

    if (isClosing) {
        if (!renderOk) MacGenieSkipRender(data);
        MacGenieFinishClose(data);
    } else if (data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    if (hCanvasDC) {
        if (hOldCanvas) SelectObject(hCanvasDC, hOldCanvas);
        DeleteDC(hCanvasDC);
    }
    if (hCanvas) DeleteObject(hCanvas);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// OPEN FX engine: Fire Open (Ember Materialize)
// Swirling embers converge into a glowing flame front sweeping upward from the
// bottom edge, igniting the window out of fire and locking into crisp focus.
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadOpenFire(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const int W = data->width;
    const int H = data->height;
    const int origLeft = data->targetRect.left;
    const int origTop  = data->targetRect.top;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float intenD = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    const int padSide = (int)ceilf(52.0f * dpiScale * intenD);
    const int padTop  = std::min((int)ceilf(140.0f * dpiScale * intenD), H / 3 + (int)ceilf(54.0f * dpiScale));
    const int padBot  = (int)ceilf(52.0f * dpiScale * intenD);

    int boundLeft   = origLeft - padSide;
    int boundRight  = origLeft + W + padSide;
    int boundTop    = origTop - padTop;
    int boundBottom = origTop + H + padBot;
    bool renderOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int boundW = std::max(1, boundRight - boundLeft);
    int boundH = std::max(1, boundBottom - boundTop);

    HWND hGhost = NULL;
    HDC hScreenDC = NULL, hCanvasDC = NULL;
    BYTE* pBits = NULL;
    HBITMAP hCanvas = NULL, hOldCanvas = NULL;
    if (renderOk) {
        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 boundLeft, boundTop, boundW, boundH, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
        }
        hScreenDC = GetDC(NULL);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = boundW;
        bmi.bmiHeader.biHeight = -boundH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hScreenDC) {
            hCanvas = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, (void**)&pBits, NULL, 0);
            hCanvasDC = CreateCompatibleDC(hScreenDC);
        }
        if (hCanvas && hCanvasDC) hOldCanvas = (HBITMAP)SelectObject(hCanvasDC, hCanvas);
        renderOk = hGhost && hScreenDC && hCanvas && pBits && hCanvasDC && hOldCanvas;
    }

    struct EmberCell {
        uint16_t sx, sy;
        uint8_t sw, sh;
        uint8_t flags;
        float tReveal;  // when this cell materializes from the rising flame front
        float dx0, dy0; // starting ember scatter offset
        float swirlPhase, heatBias;
    };

    const DWORD* src32 = (const DWORD*)data->pBits;
    std::vector<EmberCell> cells;
    int cell = 5;
    const uint32_t seed = (uint32_t)(GetTickCount64() & 0xFFFFu) + 79u;
    if (renderOk) {
        cell = std::clamp((int)roundf(sqrtf((float)W * (float)H / 16500.0f)), 4, 8);
        const int cols = (W + cell - 1) / cell;
        const int rows = (H + cell - 1) / cell;

        const int c1Cols = cols / 8 + 3;
        const int c1Rows = rows / 8 + 3;
        std::vector<float> n1((size_t)c1Cols * c1Rows);
        for (int cy = 0; cy < c1Rows; ++cy) {
            for (int cx = 0; cx < c1Cols; ++cx) {
                n1[(size_t)cy * c1Cols + cx] = MacGenieHash01((uint32_t)cx, (uint32_t)cy, seed + 13u);
            }
        }
        auto sampleGrid = [](std::vector<float> const& grid, int gw, float fx, float fy) -> float {
            int x0 = (int)fx, y0 = (int)fy;
            float tx = fx - (float)x0, ty = fy - (float)y0;
            tx = tx * tx * (3.0f - 2.0f * tx);
            ty = ty * ty * (3.0f - 2.0f * ty);
            float v00 = grid[(size_t)y0 * gw + x0];
            float v10 = grid[(size_t)y0 * gw + x0 + 1];
            float v01 = grid[(size_t)(y0 + 1) * gw + x0];
            float v11 = grid[(size_t)(y0 + 1) * gw + x0 + 1];
            float a = v00 + (v10 - v00) * tx;
            float b = v01 + (v11 - v01) * tx;
            return a + (b - a) * ty;
        };

        cells.reserve((size_t)cols * rows);
        const float scatterScale = fminf(1.1f, fmaxf(0.55f, sqrtf((float)W * (float)H) / 900.0f)) * dpiScale * intenD;
        for (int gy = 0; gy < rows; ++gy) {
            const int sy = gy * cell;
            const int sh = std::min(cell, H - sy);
            const float v = (float)gy / (float)std::max(1, rows - 1);  // 0 top .. 1 bottom
            for (int gx = 0; gx < cols; ++gx) {
                const int sx = gx * cell;
                const int sw = std::min(cell, W - sx);
                const float u = (float)gx / (float)std::max(1, cols - 1);

                DWORD pxMid = src32[(size_t)(sy + sh / 2) * W + (sx + sw / 2)];
                if ((pxMid & 0xFF000000u) == 0) {
                    DWORD pxAlt = src32[(size_t)sy * W + sx];
                    if ((pxAlt & 0xFF000000u) == 0) continue;
                }

                float macro = sampleGrid(n1, c1Cols, (float)gx * 0.125f, (float)gy * 0.125f);
                float r1 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 31u);
                float r2 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 59u);
                float r3 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 89u);
                float r4 = MacGenieHash01((uint32_t)gx, (uint32_t)gy, seed + 113u);

                float centerPull = fabsf(u - 0.5f) * 0.08f;
                float wave = (1.0f - v) * 0.48f + macro * 0.15f + centerPull + r1 * 0.05f;
                float tReveal = std::clamp(0.10f + wave, 0.10f, 0.76f);

                EmberCell ec{};
                ec.sx = (uint16_t)sx;
                ec.sy = (uint16_t)sy;
                ec.sw = (uint8_t)sw;
                ec.sh = (uint8_t)sh;
                ec.flags = (r4 < 0.34f) ? 1u : 0u;
                ec.tReveal = tReveal;
                ec.dx0 = (r2 - 0.5f) * 86.0f * scatterScale;
                ec.dy0 = (28.0f + r3 * 88.0f) * scatterScale;
                ec.swirlPhase = r4 * 6.283185f;
                ec.heatBias = (r3 - 0.5f) * 0.18f;
                cells.push_back(ec);
            }
        }
    }

    const double totalMs = (double)std::clamp(data->durationMs, 80, 1400);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const int canvasStride = boundW * 4;
    const int baseOffX = origLeft - boundLeft;
    const int baseOffY = origTop  - boundTop;
    int prevMinY = boundH;
    int prevMaxY = -1;
    BOOL firstFrame = TRUE;
    constexpr float kCoolSpan = 0.13f;
    constexpr float kGatherSpan = 0.24f;

    if (renderOk) {
        DWORD* dst32 = (DWORD*)pBits;
        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= totalMs);
            float p = lastFrame ? 1.0f : (float)fmin(elapsedMs / totalMs, 1.0);

            if (prevMinY <= prevMaxY) {
                memset(pBits + (size_t)prevMinY * canvasStride, 0,
                       (size_t)(prevMaxY - prevMinY + 1) * canvasStride);
            }
            int curMinY = boundH;
            int curMaxY = -1;

            auto drawEmberBox = [&](int gx, int gy, int gw, int gh, DWORD col) {
                if (col == 0) return;
                int x0 = std::max(0, gx);
                int x1 = std::min(boundW, gx + gw);
                int y0 = std::max(0, gy);
                int y1 = std::min(boundH, gy + gh);
                if (x0 >= x1 || y0 >= y1) return;
                if (y0 < curMinY) curMinY = y0;
                if (y1 - 1 > curMaxY) curMaxY = y1 - 1;
                for (int y = y0; y < y1; ++y) {
                    DWORD* row = dst32 + (size_t)y * boundW;
                    for (int x = x0; x < x1; ++x) row[x] = MacGenieFireBlendPBGRA(row[x], col);
                }
            };

            if (lastFrame || p >= 0.92f) {
                int copyX0 = std::max(0, baseOffX);
                int copyX1 = std::min(boundW, baseOffX + W);
                int copyY0 = std::max(0, baseOffY);
                int copyY1 = std::min(boundH, baseOffY + H);
                if (copyX0 < copyX1 && copyY0 < copyY1) {
                    curMinY = copyY0;
                    curMaxY = copyY1 - 1;
                    const int srcX0 = copyX0 - baseOffX;
                    const size_t rowBytes = (size_t)(copyX1 - copyX0) * 4;
                    for (int y = copyY0; y < copyY1; ++y) {
                        memcpy(dst32 + (size_t)y * boundW + copyX0,
                               src32 + (size_t)(y - baseOffY) * W + srcX0, rowBytes);
                    }
                }
            } else {
                // Pass 1: Materialized & cooling cells
                for (const auto& ec : cells) {
                    if (p < ec.tReveal) continue;
                    int dstX0 = baseOffX + (int)ec.sx;
                    int dstY0 = baseOffY + (int)ec.sy;
                    int copyX0 = std::max(0, dstX0);
                    int copyX1 = std::min(boundW, dstX0 + (int)ec.sw);
                    int copyY0 = std::max(0, dstY0);
                    int copyY1 = std::min(boundH, dstY0 + (int)ec.sh);
                    if (copyX0 >= copyX1 || copyY0 >= copyY1) continue;
                    if (copyY0 < curMinY) curMinY = copyY0;
                    if (copyY1 - 1 > curMaxY) curMaxY = copyY1 - 1;
                    const int srcXOff = (int)ec.sx + (copyX0 - dstX0);

                    float since = p - ec.tReveal;
                    if (since >= kCoolSpan) {
                        const size_t rowBytes = (size_t)(copyX1 - copyX0) * 4;
                        for (int y = copyY0; y < copyY1; ++y) {
                            const int srcY = (int)ec.sy + (y - dstY0);
                            memcpy(dst32 + (size_t)y * boundW + copyX0,
                                   src32 + (size_t)srcY * W + srcXOff, rowBytes);
                        }
                    } else {
                        float cool = 1.0f - (since / kCoolSpan);
                        float glowMix = cool * cool;
                        uint32_t kGlow = (uint32_t)(glowMix * 215.0f);
                        uint32_t invK = 256u - kGlow;
                        DWORD rimBase = MacGenieFirePalettePBGRA(0.55f + 0.42f * glowMix, 255u);
                        uint32_t rr = (rimBase >> 16) & 0xFFu;
                        uint32_t rg = (rimBase >> 8) & 0xFFu;
                        uint32_t rb = rimBase & 0xFFu;
                        for (int y = copyY0; y < copyY1; ++y) {
                            const int srcY = (int)ec.sy + (y - dstY0);
                            const DWORD* sRow = src32 + (size_t)srcY * W + srcXOff;
                            DWORD* dRow = dst32 + (size_t)y * boundW + copyX0;
                            const int cnt = copyX1 - copyX0;
                            for (int k = 0; k < cnt; ++k) {
                                DWORD sp = sRow[k];
                                uint32_t a = (sp >> 24) & 0xFFu;
                                if (a == 0) continue;
                                uint32_t r = ((((sp >> 16) & 0xFFu) * invK) + (((rr * a) >> 8) * kGlow)) >> 8;
                                uint32_t g = ((((sp >> 8)  & 0xFFu) * invK) + (((rg * a) >> 8) * kGlow)) >> 8;
                                uint32_t b = (((sp         & 0xFFu) * invK) + (((rb * a) >> 8) * kGlow)) >> 8;
                                if (r > a) r = a;
                                if (g > a) g = a;
                                if (b > a) b = a;
                                dRow[k] = (a << 24) | (r << 16) | (g << 8) | b;
                            }
                        }
                    }
                }

                // Pass 2: Converging embers and glowing ignition ribbon
                for (const auto& ec : cells) {
                    float dtRev = ec.tReveal - p;
                    if (dtRev > 0.0f && dtRev <= kGatherSpan) {
                        float u = dtRev / kGatherSpan;
                        float ease = u * u;
                        float swirl = sinf(u * 9.0f + ec.swirlPhase) * 14.0f * dpiScale * u;
                        int ex = baseOffX + (int)ec.sx + (int)(ec.dx0 * ease + swirl);
                        int ey = baseOffY + (int)ec.sy + (int)(ec.dy0 * ease);
                        float fade = (1.0f - u) * (ec.flags & 1u ? 1.0f : 0.72f);
                        uint32_t a255 = (uint32_t)std::clamp((int)(fade * 240.0f), 0, 240);
                        float heat = std::clamp(0.45f + (1.0f - u) * 0.55f + ec.heatBias, 0.25f, 1.0f);
                        int es = (u < 0.25f) ? std::max(2, cell) : ((ec.flags & 1u) ? 3 : 2);
                        drawEmberBox(ex, ey, es, es, MacGenieFirePalettePBGRA(heat, a255));
                    } else if (dtRev <= 0.0f && dtRev > -0.075f) {
                        float u = (-dtRev) / 0.075f;
                        float fade = (1.0f - u);
                        uint32_t a255 = (uint32_t)std::clamp((int)(fade * 195.0f), 0, 200);
                        int fx = baseOffX + (int)ec.sx;
                        int fy = baseOffY + (int)ec.sy - (int)(u * 14.0f * dpiScale);
                        int fw = std::max(2, (int)ec.sw);
                        int fh = std::max(2, (int)roundf((float)cell * (1.2f - 0.5f * u)));
                        drawEmberBox(fx, fy, fw, fh, MacGenieFirePalettePBGRA(0.95f - 0.35f * u, a255));
                    }
                }
            }
            prevMinY = curMinY;
            prevMaxY = curMaxY;

            POINT ptDst = { boundLeft, boundTop };
            SIZE  sz    = { boundW, boundH };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hCanvasDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);

    if (data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    if (hCanvasDC) {
        if (hOldCanvas) SelectObject(hCanvasDC, hOldCanvas);
        DeleteDC(hCanvasDC);
    }
    if (hCanvas) DeleteObject(hCanvas);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);

    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// CLOSE FX engine: Pixel Melt / Drip
// Vertical columns detach in organic waves and melt downward like liquid paint
// with stretched drip tips and trailing droplets before fading away.
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadCloseMelt(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const int W = data->width;
    const int H = data->height;
    const int origLeft = data->targetRect.left;
    const int origTop  = data->targetRect.top;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float inten = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    const int padBot = std::min((int)ceilf(320.0f * dpiScale * inten), H / 2 + (int)ceilf(120.0f * dpiScale));
    int boundLeft   = origLeft;
    int boundRight  = origLeft + W;
    int boundTop    = origTop;
    int boundBottom = origTop + H + padBot;
    bool renderOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int boundW = std::max(1, boundRight - boundLeft);
    int boundH = std::max(1, boundBottom - boundTop);

    HWND hGhost = NULL;
    HDC hScreenDC = NULL, hCanvasDC = NULL;
    BYTE* pBits = NULL;
    HBITMAP hCanvas = NULL, hOldCanvas = NULL;
    if (renderOk) {
        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 boundLeft, boundTop, boundW, boundH, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (data->isClosing) SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
        }
        hScreenDC = GetDC(NULL);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = boundW;
        bmi.bmiHeader.biHeight = -boundH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hScreenDC) {
            hCanvas = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, (void**)&pBits, NULL, 0);
            hCanvasDC = CreateCompatibleDC(hScreenDC);
        }
        if (hCanvas && hCanvasDC) hOldCanvas = (HBITMAP)SelectObject(hCanvasDC, hCanvas);
        renderOk = hGhost && hScreenDC && hCanvas && pBits && hCanvasDC && hOldCanvas;
    }

    const bool isClosing = (data->isClosing != FALSE);
    struct MeltCol {
        int sx, sw;
        float t0, speed, stretch;
        DWORD tipCol;
    };

    const DWORD* src32 = (const DWORD*)data->pBits;
    std::vector<MeltCol> cols;
    const uint32_t seed = (uint32_t)(GetTickCount64() & 0xFFFFu) + 313u;
    if (renderOk) {
        const int colW = std::clamp((int)roundf((float)W / 145.0f), 3, 7);
        const int nCols = (W + colW - 1) / colW;
        const int nCoarse = nCols / 6 + 3;
        std::vector<float> coarse((size_t)nCoarse);
        for (int i = 0; i < nCoarse; ++i) coarse[i] = MacGenieHash01((uint32_t)i, 7u, seed);

        cols.reserve((size_t)nCols);
        for (int ci = 0; ci < nCols; ++ci) {
            int sx = ci * colW;
            int sw = std::min(colW, W - sx);
            float fx = (float)ci / 6.0f;
            int i0 = (int)fx;
            float ft = fx - (float)i0;
            ft = ft * ft * (3.0f - 2.0f * ft);
            float wave = coarse[i0] + (coarse[i0 + 1] - coarse[i0]) * ft;
            float r1 = MacGenieHash01((uint32_t)ci, 19u, seed);
            float r2 = MacGenieHash01((uint32_t)ci, 43u, seed);

            DWORD tipCol = 0;
            for (int sy = H - 1; sy >= std::max(0, H - 16); --sy) {
                DWORD c = src32[(size_t)sy * W + (sx + sw / 2)];
                if ((c & 0xFF000000u) > 0x40000000u) { tipCol = c; break; }
            }

            MeltCol mc{};
            mc.sx = sx;
            mc.sw = sw;
            mc.t0 = std::clamp(wave * 0.30f + r1 * 0.14f, 0.0f, 0.42f);
            mc.speed = (0.85f + 0.55f * r2 + 0.35f * wave) * (0.70f + 0.30f * inten);
            mc.stretch = 1.0f + (0.14f + 0.28f * r1) * inten;
            mc.tipCol = tipCol;
            cols.push_back(mc);
        }
    }

    const double totalMs = (double)std::clamp(data->durationMs, 80, 1500);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const int canvasStride = boundW * 4;
    const int baseOffX = origLeft - boundLeft;
    const int baseOffY = origTop  - boundTop;
    const float maxDrop = (float)(H + padBot) * (0.95f + 0.18f * inten);
    BOOL firstFrame = TRUE;

    if (renderOk) {
        DWORD* dst32 = (DWORD*)pBits;
        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= totalMs);
            float rawP = lastFrame ? 1.0f : (float)fmin(elapsedMs / totalMs, 1.0);
            float p = isClosing ? rawP : (1.0f - rawP);

            memset(pBits, 0, (size_t)boundH * canvasStride);

            if (!isClosing && lastFrame) {
                int copyX0 = std::max(0, baseOffX);
                int copyX1 = std::min(boundW, baseOffX + W);
                int copyY0 = std::max(0, baseOffY);
                int copyY1 = std::min(boundH, baseOffY + H);
                if (copyX0 < copyX1 && copyY0 < copyY1) {
                    const int srcX0 = copyX0 - baseOffX;
                    const size_t rowBytes = (size_t)(copyX1 - copyX0) * 4;
                    for (int y = copyY0; y < copyY1; ++y) {
                        memcpy(dst32 + (size_t)y * boundW + copyX0,
                               src32 + (size_t)(y - baseOffY) * W + srcX0, rowBytes);
                    }
                }
            } else if (!(isClosing && lastFrame)) {
                for (const auto& mc : cols) {
                    float age = (p <= mc.t0) ? 0.0f : std::clamp((p - mc.t0) / fmaxf(0.18f, 1.0f - mc.t0), 0.0f, 1.0f);
                    float dropY = maxDrop * (0.18f * age + 0.82f * age * age) * mc.speed;
                    float curStretch = 1.0f + (mc.stretch - 1.0f) * fminf(1.0f, age * 1.6f);
                    float fade = (age < 0.42f) ? 1.0f : (1.0f - (age - 0.42f) / 0.58f);
                    fade = fade * fade;
                    uint32_t a256 = (uint32_t)std::clamp((int)(fade * 256.0f), 0, 256);
                    if (a256 < 3u) continue;

                    int dstX0 = baseOffX + mc.sx;
                    int copyX0 = std::max(0, dstX0);
                    int copyX1 = std::min(boundW, dstX0 + mc.sw);
                    if (copyX0 >= copyX1) continue;
                    const int srcXOff = mc.sx + (copyX0 - dstX0);
                    const int cnt = copyX1 - copyX0;

                    int drawnH = (int)roundf((float)H * curStretch);
                    int dstYStart = baseOffY + (int)dropY;
                    int y0 = std::max(0, dstYStart);
                    int y1 = std::min(boundH, dstYStart + drawnH);
                    if (y0 < y1) {
                        const float invStretch = 1.0f / curStretch;
                        if (a256 == 256u && age == 0.0f) {
                            const size_t rowBytes = (size_t)cnt * 4;
                            for (int y = y0; y < y1; ++y) {
                                int srcY = std::clamp(y - dstYStart, 0, H - 1);
                                memcpy(dst32 + (size_t)y * boundW + copyX0,
                                       src32 + (size_t)srcY * W + srcXOff, rowBytes);
                            }
                        } else if (a256 == 256u) {
                            const size_t rowBytes = (size_t)cnt * 4;
                            for (int y = y0; y < y1; ++y) {
                                int srcY = std::clamp((int)((float)(y - dstYStart) * invStretch), 0, H - 1);
                                memcpy(dst32 + (size_t)y * boundW + copyX0,
                                       src32 + (size_t)srcY * W + srcXOff, rowBytes);
                            }
                        } else {
                            for (int y = y0; y < y1; ++y) {
                                int srcY = std::clamp((int)((float)(y - dstYStart) * invStretch), 0, H - 1);
                                const DWORD* sRow = src32 + (size_t)srcY * W + srcXOff;
                                DWORD* dRow = dst32 + (size_t)y * boundW + copyX0;
                                for (int k = 0; k < cnt; ++k) dRow[k] = MacGenieScalePBGRA(sRow[k], a256);
                            }
                        }
                    }

                    // Detached leading liquid droplet ahead of fast-melting columns
                    if (age > 0.08f && age < 0.85f && mc.tipCol != 0) {
                        int beadY = dstYStart + drawnH + (int)(12.0f * dpiScale * age * mc.speed);
                        int beadH = std::max(2, (int)roundf((float)mc.sw * 1.4f));
                        int by0 = std::max(0, beadY);
                        int by1 = std::min(boundH, beadY + beadH);
                        DWORD bCol = MacGenieScalePBGRA(mc.tipCol, (a256 * 220u) >> 8);
                        for (int y = by0; y < by1; ++y) {
                            DWORD* dRow = dst32 + (size_t)y * boundW + copyX0;
                            for (int k = 0; k < cnt; ++k) dRow[k] = MacGenieOverPBGRA(dRow[k], bCol);
                        }
                    }
                }
            }

            POINT ptDst = { boundLeft, boundTop };
            SIZE  sz    = { boundW, boundH };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hCanvasDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (isClosing) {
        if (!renderOk) MacGenieSkipRender(data);
        MacGenieFinishClose(data);
    } else if (data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    if (hCanvasDC) {
        if (hOldCanvas) SelectObject(hCanvasDC, hOldCanvas);
        DeleteDC(hCanvasDC);
    }
    if (hCanvas) DeleteObject(hCanvas);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// OPEN / CLOSE FX engine: Origami Fold (Direct2D 4-Quadrant Creased Paper Fold)
// Folds left/right halves along the center spine, creases top/bottom halves
// into a compact folded packet with realistic fold shading, then spins away.
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieAnimThreadCloseOrigami(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float origLeft = (float)data->targetRect.left;
    const float origTop  = (float)data->targetRect.top;
    const float origW    = (float)data->width;
    const float origH    = (float)data->height;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float inten    = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    const int padX = (int)ceilf(origW * 0.12f + 28.0f * dpiScale);
    const int padY = (int)ceilf(origH * 0.14f + 28.0f * dpiScale);
    int boundLeft   = data->targetRect.left - padX;
    int boundRight  = data->targetRect.right + padX;
    int boundTop    = data->targetRect.top - padY;
    int boundBottom = data->targetRect.bottom + padY;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft   = boundLeft;
    int vTop    = boundTop;
    int vWidth  = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (data->isClosing) SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }
    const bool isClosing = (data->isClosing != FALSE);

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;
    ID2D1SolidColorBrush* shadeBrush = nullptr;
    ID2D1SolidColorBrush* creaseBrush = nullptr;
    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            if (snapshotBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->CreateBitmapBrush(snapshotBmp, &brushProps, nullptr, &bmpBrush);
            }
            rt->CreateSolidColorBrush(D2D1::ColorF(0.04f, 0.05f, 0.08f, 1.0f), &shadeBrush);
            rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &creaseBrush);
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush);

    const double animDur = (double)std::clamp(data->durationMs, 80, 1500);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    BOOL firstFrame = TRUE;
    constexpr float kPiHalf = 1.5707963f;

    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;
        const float cx = origLeft - (float)vLeft + origW * 0.5f;
        const float cy = origTop  - (float)vTop  + origH * 0.5f;
        const float hw = origW * 0.5f;
        const float hh = origH * 0.5f;
        bmpBrush->SetTransform(D2D1::Matrix3x2F::Identity());

        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float rawP = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);
            float p = isClosing ? rawP : (1.0f - rawP);

            float p1 = std::clamp(p / 0.44f, 0.0f, 1.0f);
            float e1 = p1 * p1 * (3.0f - 2.0f * p1);
            float p2 = std::clamp((p - 0.36f) / 0.44f, 0.0f, 1.0f);
            float e2 = p2 * p2 * (3.0f - 2.0f * p2);
            float p3 = std::clamp((p - 0.72f) / 0.28f, 0.0f, 1.0f);
            float e3 = p3 * p3;

            float foldX = fmaxf(0.18f, cosf(e1 * kPiHalf * 0.80f));
            float foldY = fmaxf(0.18f, cosf(e2 * kPiHalf * 0.80f));
            float skewY = sinf(e1 * 3.1415926f) * 13.0f * inten;
            float skewX = sinf(e2 * 3.1415926f) * 13.0f * inten;
            float packScale = (1.0f - 0.12f * e2) * (1.0f - 0.88f * e3);
            float packRot = (isClosing ? 1.0f : -1.0f) * e3 * 42.0f * inten;
            float alpha = isClosing ? (lastFrame ? 0.0f : (1.0f - e3 * e3))
                                    : (lastFrame ? 1.0f : (1.0f - e3 * e3));

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            if (alpha > 0.01f) {
                D2D1::Matrix3x2F globalMat =
                    D2D1::Matrix3x2F::Scale(packScale, packScale) *
                    D2D1::Matrix3x2F::Rotation(packRot) *
                    D2D1::Matrix3x2F::Translation(cx, cy);

                for (int qi = 0; qi < 4; ++qi) {
                    const int qx = (qi & 1) ? 1 : -1;
                    const int qy = (qi & 2) ? 1 : -1;
                    const float rx0 = (qx < 0) ? 0.0f : hw;
                    const float rx1 = (qx < 0) ? hw : origW;
                    const float ry0 = (qy < 0) ? 0.0f : hh;
                    const float ry1 = (qy < 0) ? hh : origH;

                    float localSkewY = (qx < 0 ? skewY : -skewY) * (qy < 0 ? 1.0f : -1.0f);
                    float localSkewX = (qy < 0 ? skewX : -skewX) * (qx < 0 ? 1.0f : -1.0f);

                    D2D1::Matrix3x2F quadMat =
                        D2D1::Matrix3x2F::Translation(-hw, -hh) *
                        D2D1::Matrix3x2F::Scale(foldX, foldY) *
                        D2D1::Matrix3x2F::Skew(localSkewX, localSkewY) *
                        globalMat;

                    rt->SetTransform(quadMat);
                    bmpBrush->SetOpacity(alpha);
                    D2D1_RECT_F rc = D2D1::RectF(rx0, ry0, rx1, ry1);
                    rt->FillRectangle(rc, bmpBrush);

                    if (shadeBrush) {
                        float flapShadow = ((qx > 0 ? 0.28f : 0.12f) * e1 + (qy > 0 ? 0.24f : 0.10f) * e2) * alpha;
                        shadeBrush->SetOpacity(fminf(0.52f, flapShadow));
                        rt->FillRectangle(rc, shadeBrush);
                    }
                    if (creaseBrush && (e1 > 0.02f || e2 > 0.02f)) {
                        float hl = fminf(0.45f, (e1 + e2) * 0.25f) * alpha;
                        creaseBrush->SetOpacity(hl);
                        rt->DrawRectangle(rc, creaseBrush, 1.1f * dpiScale);
                    }
                }
            }

            rt->SetTransform(D2D1::Matrix3x2F::Identity());
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (isClosing) {
        if (!d2dOk) MacGenieSkipRender(data);
        MacGenieFinishClose(data);
    } else if (data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    if (creaseBrush) creaseBrush->Release();
    if (shadeBrush) shadeBrush->Release();
    if (bmpBrush) bmpBrush->Release();
    if (snapshotBmp) snapshotBmp->Release();
    if (rt) rt->Release();
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }

    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

static bool MacGenieCaptureExtendedDIB(HWND hWnd, RECT& outExtRect, HBITMAP& outBmp,
                                       void*& outBits, int& outW, int& outH);


// -------------------------------------------------------------------------
// 2D PER-PIXEL SHADER + GPU VECTOR FX PACK
// Water Ripple · Venetian Blinds · Hologram · Whirlpool
// -------------------------------------------------------------------------
static inline void MacGenieSamplePbgra(const DWORD* src, int w, int h, float fx, float fy,
                                       float& ob, float& og, float& or_, float& oa) {
    if (fx < -0.5f || fy < -0.5f || fx > (float)w - 0.5f || fy > (float)h - 0.5f) {
        ob = og = or_ = oa = 0.0f;
        return;
    }
    float edgeFade = 1.0f;
    if (fx < 0.5f) edgeFade *= std::clamp(fx + 0.5f, 0.0f, 1.0f);
    else if (fx > (float)w - 1.5f) edgeFade *= std::clamp((float)w - 0.5f - fx, 0.0f, 1.0f);
    if (fy < 0.5f) edgeFade *= std::clamp(fy + 0.5f, 0.0f, 1.0f);
    else if (fy > (float)h - 1.5f) edgeFade *= std::clamp((float)h - 0.5f - fy, 0.0f, 1.0f);

    float cx = std::clamp(fx, 0.0f, (float)(w - 1));
    float cy = std::clamp(fy, 0.0f, (float)(h - 1));
    int x0 = (int)cx;
    int y0 = (int)cy;
    int x1 = (x0 + 1 < w) ? (x0 + 1) : x0;
    int y1 = (y0 + 1 < h) ? (y0 + 1) : y0;
    float tx = cx - (float)x0;
    float ty = cy - (float)y0;
    float itx = 1.0f - tx, ity = 1.0f - ty;

    const DWORD c00 = src[(size_t)y0 * w + x0];
    const DWORD c10 = src[(size_t)y0 * w + x1];
    const DWORD c01 = src[(size_t)y1 * w + x0];
    const DWORD c11 = src[(size_t)y1 * w + x1];

    float w00 = itx * ity, w10 = tx * ity, w01 = itx * ty, w11 = tx * ty;
    ob  = ((float)(c00 & 0xFFu) * w00 + (float)(c10 & 0xFFu) * w10 +
           (float)(c01 & 0xFFu) * w01 + (float)(c11 & 0xFFu) * w11) * edgeFade;
    og  = ((float)((c00 >> 8) & 0xFFu) * w00 + (float)((c10 >> 8) & 0xFFu) * w10 +
           (float)((c01 >> 8) & 0xFFu) * w01 + (float)((c11 >> 8) & 0xFFu) * w11) * edgeFade;
    or_ = ((float)((c00 >> 16) & 0xFFu) * w00 + (float)((c10 >> 16) & 0xFFu) * w10 +
           (float)((c01 >> 16) & 0xFFu) * w01 + (float)((c11 >> 16) & 0xFFu) * w11) * edgeFade;
    oa  = ((float)((c00 >> 24) & 0xFFu) * w00 + (float)((c10 >> 24) & 0xFFu) * w10 +
           (float)((c01 >> 24) & 0xFFu) * w01 + (float)((c11 >> 24) & 0xFFu) * w11) * edgeFade;
}

static inline DWORD MacGeniePackPbgra(float b, float g, float r, float a) {
    int ia = (int)(a + 0.5f);
    if (ia <= 0) return 0u;
    if (ia > 255) ia = 255;
    int ib = std::clamp((int)(b + 0.5f), 0, ia);
    int ig = std::clamp((int)(g + 0.5f), 0, ia);
    int ir = std::clamp((int)(r + 0.5f), 0, ia);
    return ((DWORD)ia << 24) | ((DWORD)ir << 16) | ((DWORD)ig << 8) | (DWORD)ib;
}

static void MacGenieBuildLightningPath(std::vector<D2D1_POINT_2F>& pts,
                                       D2D1_POINT_2F a, D2D1_POINT_2F b,
                                       float disp, int depth, uint32_t seed) {
    pts.clear();
    pts.push_back(a);
    pts.push_back(b);
    for (int d = 0; d < depth; ++d) {
        std::vector<D2D1_POINT_2F> next;
        next.reserve(pts.size() * 2);
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            D2D1_POINT_2F p0 = pts[i], p1 = pts[i + 1];
            next.push_back(p0);
            float dx = p1.x - p0.x, dy = p1.y - p0.y;
            float len = sqrtf(dx * dx + dy * dy);
            float nx = (len > 0.001f) ? (-dy / len) : 0.0f;
            float ny = (len > 0.001f) ? ( dx / len) : 0.0f;
            float rnd = MacGenieHash01((uint32_t)(i * 31 + d * 97), (uint32_t)d, seed) * 2.0f - 1.0f;
            next.push_back(D2D1::Point2F((p0.x + p1.x) * 0.5f + nx * rnd * disp,
                                         (p0.y + p1.y) * 0.5f + ny * rnd * disp));
        }
        next.push_back(pts.back());
        pts.swap(next);
        disp *= 0.54f;
    }
}


// Native DirectWrite factory & monospace font selector for razor-sharp Matrix & Terminal FX
static constexpr GUID kMacGenieIID_IDWriteFactory = {
    0xb859ee5a, 0xd838, 0x4b5b, {0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48}};

static IDWriteFactory* MacGenieCreateDWriteFactory() {
    using DWriteCreateFactoryFn = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
    static DWriteCreateFactoryFn fn = []() -> DWriteCreateFactoryFn {
        HMODULE hMod = GetModuleHandleW(L"dwrite.dll");
        if (!hMod) hMod = LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return hMod ? (DWriteCreateFactoryFn)GetProcAddress(hMod, "DWriteCreateFactory") : nullptr;
    }();
    if (!fn) return nullptr;
    IUnknown* unk = nullptr;
    if (SUCCEEDED(fn(DWRITE_FACTORY_TYPE_SHARED, kMacGenieIID_IDWriteFactory, &unk)) && unk) {
        IDWriteFactory* dw = nullptr;
        if (SUCCEEDED(unk->QueryInterface(kMacGenieIID_IDWriteFactory, (void**)&dw)) && dw) {
            unk->Release();
            return dw;
        }
        unk->Release();
    }
    return nullptr;
}

static const wchar_t* MacGeniePickMonoFont(IDWriteFactory* dw) {
    if (!dw) return L"Consolas";
    IDWriteFontCollection* coll = nullptr;
    if (SUCCEEDED(dw->GetSystemFontCollection(&coll, FALSE)) && coll) {
        UINT32 idx = 0;
        BOOL exists = FALSE;
        bool hasCascadia = SUCCEEDED(coll->FindFamilyName(L"Cascadia Mono", &idx, &exists)) && exists;
        coll->Release();
        if (hasCascadia) return L"Cascadia Mono";
    }
    return L"Consolas";
}

static IDWriteTextFormat* MacGenieMakeMonoFmt(IDWriteFactory* dw, const wchar_t* family, float size,
                                              DWRITE_FONT_WEIGHT weight,
                                              DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                                              DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER) {
    if (!dw) return nullptr;
    IDWriteTextFormat* fmt = nullptr;
    if (FAILED(dw->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, fmaxf(6.0f, size), L"en-us", &fmt)) || !fmt) {
        return nullptr;
    }
    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return fmt;
}

static inline void MacGeniePushClip(ID2D1RenderTarget* rt, D2D1_RECT_F rc, D2D1_ANTIALIAS_MODE mode) {
    rt->PushAxisAlignedClip(&rc, mode);
}

static inline void MacGenieDrawText(ID2D1RenderTarget* rt, const wchar_t* txt, UINT32 len,
                                    IDWriteTextFormat* fmt, D2D1_RECT_F rc, ID2D1Brush* br,
                                    D2D1_DRAW_TEXT_OPTIONS opts = D2D1_DRAW_TEXT_OPTIONS_NONE) {
    if (!rt || !txt || len == 0 || !fmt || !br) return;
    rt->DrawTextW(txt, len, fmt, &rc, br, opts);
}

DWORD WINAPI MacGenieAnimThreadFxPack(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float origLeft = (float)data->targetRect.left;
    const float origTop  = (float)data->targetRect.top;
    const float origW    = (float)data->width;
    const float origH    = (float)data->height;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float inten    = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;
    const bool isClosing = (data->isClosing != FALSE);

    // 0 = Ripple, 1 = Blinds, 3 = Hologram, 5 = Whirlpool, 6 = Matrix, 7 = Terminal,
    // 8 = Slash (Katana Iaido), 9 = Multiverse (Slice Tears + Sobel Ghosts), 10 = Pixel Art, 11 = Shattered Glass (SG1), 12 = Rift (2D Block Tears & Ink Wireframe Flash)
    int mode = 0;
    if (isClosing) {
        if (data->effectStyle == MACGENIE_CLOSE_BLINDS) mode = 1;
        else if (data->effectStyle == MACGENIE_CLOSE_SCANLINE) mode = 3;
        else if (data->effectStyle == MACGENIE_CLOSE_WHIRLPOOL) mode = 5;
        else if (data->effectStyle == MACGENIE_CLOSE_MATRIX) mode = 6;
        else if (data->effectStyle == MACGENIE_CLOSE_TERMINAL) mode = 7;
        else if (data->effectStyle == MACGENIE_CLOSE_ANIME) mode = 8;
        else if (data->effectStyle == MACGENIE_CLOSE_SPIDERVERSE) mode = 9;
        else if (data->effectStyle == MACGENIE_CLOSE_PIXEL_ART) mode = 10;
        else if (data->effectStyle == MACGENIE_CLOSE_SHATTERED_GLASS) mode = 11;
        else if (data->effectStyle == MACGENIE_CLOSE_RIFT) mode = 12;
        else if (data->effectStyle == MACGENIE_CLOSE_POLTERGEIST) mode = 13;
        else if (data->effectStyle == MACGENIE_CLOSE_PHANTOM) mode = 14;
        else if (data->effectStyle == MACGENIE_CLOSE_MALWARE) mode = 15;
        else if (data->effectStyle == MACGENIE_CLOSE_CRUMPLE) mode = 16;
    } else {
        if (data->effectStyle == MACGENIE_LAUNCH_BLINDS) mode = 1;
        else if (data->effectStyle == MACGENIE_LAUNCH_SCANLINE) mode = 3;
        else if (data->effectStyle == MACGENIE_LAUNCH_WHIRLPOOL) mode = 5;
        else if (data->effectStyle == MACGENIE_LAUNCH_MATRIX) mode = 6;
        else if (data->effectStyle == MACGENIE_LAUNCH_TERMINAL) mode = 7;
        else if (data->effectStyle == MACGENIE_LAUNCH_ANIME) mode = 8;
        else if (data->effectStyle == MACGENIE_LAUNCH_SPIDERVERSE) mode = 9;
        else if (data->effectStyle == MACGENIE_LAUNCH_PIXEL_ART) mode = 10;
        else if (data->effectStyle == MACGENIE_LAUNCH_RIFT) mode = 12;
        else if (data->effectStyle == MACGENIE_LAUNCH_POLTERGEIST) mode = 13;
        else if (data->effectStyle == MACGENIE_LAUNCH_PHANTOM) mode = 14;
        else if (data->effectStyle == MACGENIE_LAUNCH_MALWARE) mode = 15;
        else if (data->effectStyle == MACGENIE_LAUNCH_CRUMPLE) mode = 16;
    }

    const float padFrac = (mode == 2 || mode == 4 || mode == 5 || mode == 8 || mode == 9 || mode == 11 || mode == 12 || mode == 13 || mode == 14 || mode == 15 || mode == 16) ? 0.16f : 0.10f;
    const int padXBase = (int)ceilf(origW * padFrac + 42.0f * dpiScale);
    const int padX = (mode == 16)
        ? std::max(padXBase, (int)(180.0f * dpiScale))
        : (mode == 15 ? std::max(padXBase, (int)(92.0f * dpiScale)) : padXBase);
    const int padY = (int)ceilf(origH * padFrac + 42.0f * dpiScale);
    const int padTop = (mode == 14 || mode == 16)
        ? std::max(padY, (int)(140.0f * dpiScale))
        : padY;
    const int padBot = (mode == 11 || mode == 16)
        ? std::min((int)(350.0f * dpiScale), std::max(padY, data->height / 2 + (int)(120.0f * dpiScale)))
        : padY;
    int boundLeft   = data->targetRect.left - padX;
    int boundRight  = data->targetRect.right + padX;
    int boundTop    = data->targetRect.top - padTop;
    int boundBottom = data->targetRect.bottom + padBot;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft = boundLeft, vTop = boundTop;
    int vWidth = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (isClosing) SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    // Prepare compact L2-cache-friendly working source & output buffers for 2D per-pixel shaders
    // Modes 6, 7, 8 render natively at full DPI via GPU Direct2D + DirectWrite!
    const bool usePixelShader = (mode != 1 && mode < 6) || (mode == 13);
    int fxW = 1, fxH = 1;
    std::vector<DWORD> srcSmall;
    std::vector<DWORD> fxOut;
    if (gdiOk && usePixelShader && data->pBits && data->width > 0 && data->height > 0) {
        float scaleDown = fminf(1.0f, fminf(430.0f / fmaxf(origW, 1.0f), 300.0f / fmaxf(origH, 1.0f)));
        fxW = std::max(16, (int)roundf(origW * scaleDown));
        fxH = std::max(16, (int)roundf(origH * scaleDown));
        srcSmall.resize((size_t)fxW * fxH);
        fxOut.resize((size_t)fxW * fxH);
        const DWORD* fullSrc = (const DWORD*)data->pBits;
        const float sxStep = origW / (float)fxW;
        const float syStep = origH / (float)fxH;
        for (int y = 0; y < fxH; ++y) {
            int sy = std::clamp((int)(((float)y + 0.5f) * syStep), 0, data->height - 1);
            const DWORD* sRow = fullSrc + (size_t)sy * data->width;
            DWORD* dRow = srcSmall.data() + (size_t)y * fxW;
            for (int x = 0; x < fxW; ++x) {
                int sx = std::clamp((int)(((float)x + 0.5f) * sxStep), 0, data->width - 1);
                dRow[x] = sRow[sx];
            }
        }
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1Bitmap* fxBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;
    ID2D1SolidColorBrush* accentBrush = nullptr;
    ID2D1SolidColorBrush* glowBrush = nullptr;
    ID2D1SolidColorBrush* warmBrush = nullptr;
    ID2D1SolidColorBrush* shadeBrush = nullptr;
    ID2D1SolidColorBrush* whiteBrush = nullptr;
    ID2D1SolidColorBrush* dynBrush   = nullptr;
    IDWriteFactory* dwFactory        = nullptr;
    IDWriteTextFormat* tfMono        = nullptr;
    IDWriteTextFormat* tfMonoBold    = nullptr;
    IDWriteTextFormat* tfTitle       = nullptr;
    IDWriteTextFormat* tfRain        = nullptr;
    IDWriteTextFormat* tfRainBack    = nullptr;
    IDWriteTextFormat* tfAscii       = nullptr;
    ID2D1Bitmap* asciiBmp            = nullptr;
    ID2D1Bitmap* sakugaBmp           = nullptr;
    ID2D1PathGeometry* slashHalfA    = nullptr;
    ID2D1PathGeometry* slashHalfB    = nullptr;
    ID2D1Bitmap* cyanBmp             = nullptr;
    ID2D1Bitmap* magBmp              = nullptr;
    ID2D1Bitmap* inkWireBmp          = nullptr;
    ID2D1Bitmap* phantomGhostBmp     = nullptr;
    ID2D1Bitmap* phantomSpectralBmp  = nullptr;
    ID2D1Bitmap* pixBmp[4]           = { nullptr, nullptr, nullptr, nullptr };
    struct GlassShard {
        ID2D1PathGeometry* geo = nullptr;
        float cx = 0.0f, cy = 0.0f;
        float dist01 = 0.0f;
        float refractDx = 0.0f, refractDy = 0.0f;
        float vx = 0.0f, vy = 0.0f, grav = 0.0f;
        float rotDeg = 0.0f, tumbleSpeed = 0.0f, tumblePhase = 0.0f;
        float delay = 0.0f;
        int ring = 0;
    };
    struct GlassCrackSeg {
        D2D1_POINT_2F a, b;
        float dist01 = 0.0f;
    };
    std::vector<GlassShard> glassShards;
    std::vector<GlassCrackSeg> glassMicroCracks;
    float glassImpX = origW * 0.48f, glassImpY = origH * 0.46f;
    int asciiCols = 1, asciiRows = 1;
    float asciiCellW = 10.0f, asciiCellH = 14.0f;

    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            if (snapshotBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->CreateBitmapBrush(snapshotBmp, &brushProps, nullptr, &bmpBrush);
            }
            if (usePixelShader && !fxOut.empty()) {
                rt->CreateBitmap(D2D1::SizeU((UINT32)fxW, (UINT32)fxH), nullptr, 0, bmpProps, &fxBmp);
            }
            rt->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.82f, 1.0f, 1.0f), &accentBrush);
            rt->CreateSolidColorBrush(D2D1::ColorF(0.46f, 0.30f, 1.0f, 1.0f), &glowBrush);
            rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.56f, 0.14f, 1.0f), &warmBrush);
            rt->CreateSolidColorBrush(D2D1::ColorF(0.02f, 0.03f, 0.06f, 1.0f), &shadeBrush);
            rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &whiteBrush);
            rt->CreateSolidColorBrush(D2D1::ColorF(0.15f, 1.0f, 0.55f, 1.0f), &dynBrush);
            if (mode == 6 || mode == 7 || mode == 15) {
                dwFactory = MacGenieCreateDWriteFactory();
                const wchar_t* monoFam = MacGeniePickMonoFont(dwFactory);
                const float uiScale = std::clamp(fminf(origW / 540.0f, origH / 340.0f), 0.72f, 1.35f) * dpiScale;
                tfMono     = MacGenieMakeMonoFmt(dwFactory, monoFam, 13.5f * uiScale, DWRITE_FONT_WEIGHT_SEMI_BOLD);
                tfMonoBold = MacGenieMakeMonoFmt(dwFactory, monoFam, 14.5f * uiScale, DWRITE_FONT_WEIGHT_BOLD);
                tfTitle    = MacGenieMakeMonoFmt(dwFactory, monoFam, 11.5f * uiScale, DWRITE_FONT_WEIGHT_MEDIUM,
                                                 DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                tfRain     = MacGenieMakeMonoFmt(dwFactory, monoFam, 14.5f * dpiScale, DWRITE_FONT_WEIGHT_BOLD,
                                                 DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                tfRainBack = MacGenieMakeMonoFmt(dwFactory, monoFam, 10.5f * dpiScale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                 DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

                // Terminal (T1 ASCII Print-In on Open & ASCII Buffer Clear on Close): pre-render crisp color ASCII matrix ONCE!
                if (mode == 7 && data->pBits && data->width > 0 && data->height > 0 && dwFactory) {
                    RECT initBind = { 0, 0, vWidth, vHeight };
                    rt->BindDC(hMemDC, &initBind);
                    asciiCols = std::clamp((int)roundf(origW / (10.5f * dpiScale)), 28, 72);
                    asciiRows = std::clamp((int)roundf(origH / (15.0f * dpiScale)), 14, 42);
                    asciiCellW = origW / (float)asciiCols;
                    asciiCellH = origH / (float)asciiRows;
                    tfAscii = MacGenieMakeMonoFmt(dwFactory, monoFam, fmaxf(8.5f, asciiCellH * 0.90f),
                                                  DWRITE_FONT_WEIGHT_BOLD,
                                                  DWRITE_TEXT_ALIGNMENT_CENTER,
                                                  DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    ID2D1BitmapRenderTarget* compRt = nullptr;
                    D2D1_SIZE_F compSizeF = D2D1::SizeF(origW, origH);
                    D2D1_SIZE_U compSizeU = D2D1::SizeU((UINT32)data->width, (UINT32)data->height);
                    D2D1_PIXEL_FORMAT compFmt = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
                    if (tfAscii && SUCCEEDED(rt->CreateCompatibleRenderTarget(
                            &compSizeF, &compSizeU, &compFmt,
                            D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, &compRt)) && compRt) {
                        compRt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        compRt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                        ID2D1SolidColorBrush* cBrush = nullptr;
                        if (SUCCEEDED(compRt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &cBrush)) && cBrush) {
                            compRt->BeginDraw();
                            compRt->Clear(D2D1::ColorF(0, 0, 0, 0));
                            const float cornerR = 10.0f * dpiScale;
                            D2D1_ROUNDED_RECT bgRR = D2D1::RoundedRect(
                                D2D1::RectF(0.0f, 0.0f, origW, origH), cornerR, cornerR);
                            cBrush->SetColor(D2D1::ColorF(0.035f, 0.052f, 0.078f, 0.97f));
                            compRt->FillRoundedRectangle(bgRR, cBrush);
                            // Subtle terminal scanlines
                            cBrush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.14f));
                            for (float sy = 2.0f; sy < origH; sy += 4.0f * dpiScale) {
                                compRt->FillRectangle(D2D1::RectF(0, sy, origW, sy + 1.0f * dpiScale), cBrush);
                            }
                            static constexpr wchar_t kAsciiRamp[] = L" .:-=+*#%@";
                            constexpr int kRampLen = 10;
                            const DWORD* fullSrc = (const DWORD*)data->pBits;
                            const int sw = data->width, sh = data->height;
                            for (int r = 0; r < asciiRows; ++r) {
                                float cy = ((float)r + 0.5f) * asciiCellH;
                                int py0 = std::clamp((int)cy, 0, sh - 1);
                                for (int c = 0; c < asciiCols; ++c) {
                                    float cx = ((float)c + 0.5f) * asciiCellW;
                                    int px0 = std::clamp((int)cx, 0, sw - 1);
                                    // 5-tap cross sample for smooth noise-free cell colors
                                    float sr = 0, sg = 0, sb = 0, saSum = 0;
                                    int dxArr[5] = { 0, -2, 2, 0, 0 };
                                    int dyArr[5] = { 0, 0, 0, -2, 2 };
                                    for (int k = 0; k < 5; ++k) {
                                        int sx = std::clamp(px0 + dxArr[k], 0, sw - 1);
                                        int sy = std::clamp(py0 + dyArr[k], 0, sh - 1);
                                        DWORD sp = fullSrc[(size_t)sy * sw + sx];
                                        float a = (float)((sp >> 24) & 0xFFu);
                                        if (a < 8.0f) continue;
                                        float invA = 1.0f / a;
                                        sb += (float)(sp & 0xFFu) * invA;
                                        sg += (float)((sp >> 8) & 0xFFu) * invA;
                                        sr += (float)((sp >> 16) & 0xFFu) * invA;
                                        saSum += 1.0f;
                                    }
                                    if (saSum < 0.5f) continue;
                                    sr /= saSum; sg /= saSum; sb /= saSum;
                                    float lum = 0.299f * sr + 0.587f * sg + 0.114f * sb;
                                    // Lift very dark pixels slightly so dark apps still show vivid emerald-tinted ASCII
                                    float boost = 1.0f + 0.28f * inten;
                                    float gr = std::clamp(sr * boost + 0.06f, 0.0f, 1.0f);
                                    float gg = std::clamp(sg * boost + 0.11f, 0.0f, 1.0f);
                                    float gb = std::clamp(sb * boost + 0.09f, 0.0f, 1.0f);
                                    int idx = std::clamp((int)roundf(lum * (float)(kRampLen - 1)), 1, kRampLen - 1);
                                    wchar_t ch = kAsciiRamp[idx];
                                    cBrush->SetColor(D2D1::ColorF(gr, gg, gb, 0.96f));
                                    D2D1_RECT_F cellR = D2D1::RectF(
                                        (float)c * asciiCellW - 1.5f, (float)r * asciiCellH - 1.5f,
                                        (float)(c + 1) * asciiCellW + 1.5f, (float)(r + 1) * asciiCellH + 1.5f);
                                    MacGenieDrawText(compRt, &ch, 1, tfAscii, cellR, cBrush);
                                }
                            }
                            // Crisp terminal frame rim
                            cBrush->SetColor(D2D1::ColorF(0.18f, 0.88f, 0.54f, 0.36f));
                            compRt->DrawRoundedRectangle(bgRR, cBrush, 1.25f * dpiScale);
                            if (SUCCEEDED(compRt->EndDraw())) {
                                compRt->GetBitmap(&asciiBmp);
                            }
                            cBrush->Release();
                        }
                        compRt->Release();
                    }
                }
            } else if (mode == 8 && data->pBits && data->width > 0 && data->height > 0) {
                // Anime (A1 Katana Slash / Iaido): pre-bake high-contrast B&W Sakuga impact frame + diagonal clip polygons
                float scSak = fminf(1.0f, 960.0f / fmaxf((float)data->width, (float)data->height));
                int skW = std::max(32, (int)roundf((float)data->width * scSak));
                int skH = std::max(32, (int)roundf((float)data->height * scSak));
                std::vector<DWORD> skBuf((size_t)skW * skH, 0);
                const DWORD* fullSrc = (const DWORD*)data->pBits;
                const float xStep = (float)data->width / (float)skW;
                const float yStep = (float)data->height / (float)skH;
                for (int y = 0; y < skH; ++y) {
                    int sy = std::clamp((int)(((float)y + 0.5f) * yStep), 0, data->height - 1);
                    const DWORD* sRow = fullSrc + (size_t)sy * data->width;
                    DWORD* dRow = skBuf.data() + (size_t)y * skW;
                    for (int x = 0; x < skW; ++x) {
                        int sx = std::clamp((int)(((float)x + 0.5f) * xStep), 0, data->width - 1);
                        DWORD sp = sRow[sx];
                        uint32_t a = (sp >> 24) & 0xFFu;
                        if (a < 16u) { dRow[x] = 0; continue; }
                        float invA = 255.0f / (float)a;
                        float r = fminf(255.0f, (float)((sp >> 16) & 0xFFu) * invA);
                        float g = fminf(255.0f, (float)((sp >> 8) & 0xFFu) * invA);
                        float b = fminf(255.0f, (float)(sp & 0xFFu) * invA);
                        float lum = 0.299f * r + 0.587f * g + 0.114f * b;
                        // Stark anime B&W Sakuga impact threshold with subtle ink midtone hatch
                        bool isLight = (lum > 112.0f) || (lum > 76.0f && (((x + y) & 3) == 0));
                        uint32_t rv = isLight ? 250u : 10u;
                        uint32_t gv = isLight ? 252u : 12u;
                        uint32_t bv = isLight ? 255u : 18u;
                        uint32_t pr = (rv * a) / 255u;
                        uint32_t pg = (gv * a) / 255u;
                        uint32_t pb = (bv * a) / 255u;
                        dRow[x] = (a << 24) | (pr << 16) | (pg << 8) | pb;
                    }
                }
                rt->CreateBitmap(D2D1::SizeU((UINT32)skW, (UINT32)skH), skBuf.data(), (UINT32)skW * 4, bmpProps, &sakugaBmp);

                // Build exact diagonal slash half-plane clip polygons in render target coordinates
                const float ox0 = origLeft - (float)vLeft;
                const float oy0 = origTop  - (float)vTop;
                const float ext = fmaxf(origW, origH) * 0.35f;
                // Diagonal cut from bottom-left (76% height) to top-right (22% height)
                const float cutYLeft  = oy0 + origH * 0.76f;
                const float cutYRight = oy0 + origH * 0.22f;
                auto buildHalfPoly = [&](ID2D1PathGeometry** outGeo, bool upperHalf) {
                    if (!g_d2dFactory || FAILED(g_d2dFactory->CreatePathGeometry(outGeo)) || !*outGeo) return;
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED((*outGeo)->Open(&sink)) && sink) {
                        if (upperHalf) {
                            sink->BeginFigure(D2D1::Point2F(ox0 - ext, oy0 - ext), D2D1_FIGURE_BEGIN_FILLED);
                            sink->AddLine(D2D1::Point2F(ox0 + origW + ext, oy0 - ext));
                            sink->AddLine(D2D1::Point2F(ox0 + origW + ext, cutYRight));
                            sink->AddLine(D2D1::Point2F(ox0 - ext, cutYLeft));
                        } else {
                            sink->BeginFigure(D2D1::Point2F(ox0 - ext, cutYLeft), D2D1_FIGURE_BEGIN_FILLED);
                            sink->AddLine(D2D1::Point2F(ox0 + origW + ext, cutYRight));
                            sink->AddLine(D2D1::Point2F(ox0 + origW + ext, oy0 + origH + ext));
                            sink->AddLine(D2D1::Point2F(ox0 - ext, oy0 + origH + ext));
                        }
                        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                        sink->Close();
                        sink->Release();
                    }
                };
                buildHalfPoly(&slashHalfA, true);
                buildHalfPoly(&slashHalfB, false);
            } else if ((mode == 9 || mode == 12) && data->pBits && data->width > 0 && data->height > 0) {
                // Mode 9 (Multiverse) & Mode 12 (Rift): pre-bake clean 3x3 Sobel Cyan (#00F0FF) & Hot-Magenta (#FF1A6B)
                // edge ghost plates ONCE, plus a razor-sharp Comic Ink Wireframe Flash bitmap when mode == 12.
                const bool buildWireframe = (mode == 12);
                float scSp = fminf(1.0f, 760.0f / fmaxf((float)data->width, (float)data->height));
                int spW = std::max(32, (int)roundf((float)data->width * scSp));
                int spH = std::max(32, (int)roundf((float)data->height * scSp));
                const size_t nPix = (size_t)spW * spH;
                std::vector<float> rGrid(nPix, 0.0f), gGrid(nPix, 0.0f), bGrid(nPix, 0.0f), lumGrid(nPix, 0.0f);
                std::vector<uint8_t> alphaGrid(nPix, 0);
                std::vector<DWORD> cyanBuf(nPix, 0);
                std::vector<DWORD> magBuf(nPix, 0);
                std::vector<DWORD> wireBuf(buildWireframe ? nPix : 0, 0);
                const DWORD* fullSrc = (const DWORD*)data->pBits;
                const float xStep = (float)data->width / (float)spW;
                const float yStep = (float)data->height / (float)spH;

                for (int y = 0; y < spH; ++y) {
                    int sy = std::clamp((int)(((float)y + 0.5f) * yStep), 0, data->height - 1);
                    const DWORD* sRow = fullSrc + (size_t)sy * data->width;
                    size_t rowOff = (size_t)y * spW;
                    for (int x = 0; x < spW; ++x) {
                        int sx = std::clamp((int)(((float)x + 0.5f) * xStep), 0, data->width - 1);
                        DWORD sp = sRow[sx];
                        uint32_t a = (sp >> 24) & 0xFFu;
                        alphaGrid[rowOff + x] = (uint8_t)a;
                        if (a < 16u) continue;
                        float invA = 1.0f / (float)a;
                        float r = fminf(1.0f, (float)((sp >> 16) & 0xFFu) * invA);
                        float g = fminf(1.0f, (float)((sp >> 8) & 0xFFu) * invA);
                        float b = fminf(1.0f, (float)(sp & 0xFFu) * invA);
                        rGrid[rowOff + x] = r;
                        gGrid[rowOff + x] = g;
                        bGrid[rowOff + x] = b;
                        lumGrid[rowOff + x] = 0.299f * r + 0.587f * g + 0.114f * b;
                    }
                }

                auto sobelAt = [&](const std::vector<float>& grd, int xm, int x, int xp,
                                   size_t rT, size_t rM, size_t rB) -> float {
                    float gx = -grd[rT + xm] + grd[rT + xp] - 2.0f * grd[rM + xm] + 2.0f * grd[rM + xp] - grd[rB + xm] + grd[rB + xp];
                    float gy = -grd[rT + xm] - 2.0f * grd[rT + x] - grd[rT + xp] + grd[rB + xm] + 2.0f * grd[rB + x] + grd[rB + xp];
                    return sqrtf(gx * gx + gy * gy);
                };

                // 3x3 RGB+Luminance Sobel -> razor-clean transparent Cyan/Magenta ghosts + high-contrast Ink Wireframe
                for (int y = 0; y < spH; ++y) {
                    size_t rT = (size_t)std::max(0, y - 1) * spW;
                    size_t rM = (size_t)y * spW;
                    size_t rB = (size_t)std::min(spH - 1, y + 1) * spW;
                    DWORD* cyRow = cyanBuf.data() + rM;
                    DWORD* mgRow = magBuf.data() + rM;
                    DWORD* wrRow = buildWireframe ? (wireBuf.data() + rM) : nullptr;
                    bool onYBorder = (y < 2 || y >= spH - 2);
                    for (int x = 0; x < spW; ++x) {
                        uint32_t a = alphaGrid[rM + x];
                        if (a < 16u) continue;
                        int xm = std::max(0, x - 1);
                        int xp = std::min(spW - 1, x + 1);
                        float mLum = sobelAt(lumGrid, xm, x, xp, rT, rM, rB);
                        float mRgb = fmaxf(sobelAt(rGrid, xm, x, xp, rT, rM, rB),
                                           fmaxf(sobelAt(gGrid, xm, x, xp, rT, rM, rB),
                                                 sobelAt(bGrid, xm, x, xp, rT, rM, rB)));
                        float edgeMag = fmaxf(mLum, 0.80f * mRgb);
                        float lum = lumGrid[rM + x];
                        bool onBorder = (onYBorder || x < 2 || x >= spW - 2);

                        // 1. Ink Wireframe Flash bitmap (Mode 12 Rift): comic paper (#F5F4EF) + jet-black Sobel ink (#0A0C12)
                        if (wrRow) {
                            float ink = onBorder ? 1.0f : std::clamp((edgeMag - 0.11f) * 2.85f, 0.0f, 1.0f);
                            ink = ink * ink * (3.0f - 2.0f * ink);
                            uint32_t wa = (uint32_t)std::clamp((int)roundf((float)a * (0.92f + 0.08f * ink)), 0, 255);
                            float wr = 245.0f * (1.0f - ink) + 10.0f * ink;
                            float wg = 244.0f * (1.0f - ink) + 12.0f * ink;
                            float wb = 239.0f * (1.0f - ink) + 18.0f * ink;
                            uint32_t wR = (uint32_t)std::clamp((int)roundf(wr * (float)wa / 255.0f), 0, 255);
                            uint32_t wG = (uint32_t)std::clamp((int)roundf(wg * (float)wa / 255.0f), 0, 255);
                            uint32_t wB = (uint32_t)std::clamp((int)roundf(wb * (float)wa / 255.0f), 0, 255);
                            wrRow[x] = (wa << 24) | (wR << 16) | (wG << 8) | wB;
                        }

                        // 2. Clean Cyan & Hot-Magenta Sobel edge ghost plates (transparent over flat dark areas!)
                        float edgeMask = std::clamp((edgeMag - 0.13f) * 2.15f, 0.0f, 1.0f);
                        float hiMask   = std::clamp((lum - 0.66f) * 1.25f, 0.0f, 1.0f);
                        float rimMask  = onBorder ? 0.90f : 0.0f;
                        float ghost    = fmaxf(rimMask, fmaxf(edgeMask, hiMask * 0.36f));
                        if (ghost < 0.04f) continue;

                        uint32_t ga = (uint32_t)std::clamp((int)roundf((float)a * ghost * 0.92f), 0, 255);
                        uint32_t cyG = (ga * 240u) / 255u;
                        cyRow[x] = (ga << 24) | (cyG << 8) | ga;

                        uint32_t mgG = (ga * 26u) / 255u;
                        uint32_t mgB = (ga * 107u) / 255u;
                        mgRow[x] = (ga << 24) | (ga << 16) | (mgG << 8) | mgB;
                    }
                }
                rt->CreateBitmap(D2D1::SizeU((UINT32)spW, (UINT32)spH), cyanBuf.data(), (UINT32)spW * 4, bmpProps, &cyanBmp);
                rt->CreateBitmap(D2D1::SizeU((UINT32)spW, (UINT32)spH), magBuf.data(),  (UINT32)spW * 4, bmpProps, &magBmp);
                if (buildWireframe) {
                    rt->CreateBitmap(D2D1::SizeU((UINT32)spW, (UINT32)spH), wireBuf.data(), (UINT32)spW * 4, bmpProps, &inkWireBmp);
                }
            } else if (mode == 10 && data->pBits && data->width > 0 && data->height > 0) {
                // Pixel (Mode 10 — PA1 Retro Mosaic): pre-bake 4 Bayer 4x4 ordered-dithered arcade tiers ONCE!
                static constexpr float kBlockSizes[4] = { 22.0f, 12.0f, 6.0f, 3.5f };
                static constexpr float kQuantSteps[4] = { 4.0f, 6.0f, 8.0f, 12.0f };
                static constexpr float kBayer4[4][4] = {
                    { -0.46875f,  0.03125f, -0.34375f,  0.15625f },
                    {  0.28125f, -0.21875f,  0.40625f, -0.09375f },
                    { -0.28125f,  0.21875f, -0.40625f,  0.09375f },
                    {  0.46875f, -0.03125f,  0.34375f, -0.15625f }
                };
                const DWORD* fullSrc = (const DWORD*)data->pBits;
                const int sw = data->width, sh = data->height;
                for (int t = 0; t < 4; ++t) {
                    float blk = fmaxf(2.0f, kBlockSizes[t] * dpiScale);
                    int pw = std::clamp((int)roundf((float)sw / blk), std::min(12, sw), std::max(1, sw));
                    int ph = std::clamp((int)roundf((float)sh / blk), std::min(8, sh), std::max(1, sh));
                    std::vector<DWORD> buf((size_t)pw * ph, 0);
                    const float xStep = (float)sw / (float)pw;
                    const float yStep = (float)sh / (float)ph;
                    const float qSteps = kQuantSteps[t];
                    const float invQ = 1.0f / qSteps;
                    const float ditherAmp = (0.78f - 0.14f * (float)t) * invQ;
                    for (int y = 0; y < ph; ++y) {
                        int y0 = std::clamp((int)floorf((float)y * yStep), 0, sh - 1);
                        int y1 = std::clamp((int)ceilf((float)(y + 1) * yStep), y0 + 1, sh);
                        int ym = (y0 + y1) / 2;
                        DWORD* dRow = buf.data() + (size_t)y * pw;
                        for (int x = 0; x < pw; ++x) {
                            int x0 = std::clamp((int)floorf((float)x * xStep), 0, sw - 1);
                            int x1 = std::clamp((int)ceilf((float)(x + 1) * xStep), x0 + 1, sw);
                            int xm = (x0 + x1) / 2;
                            int sxs[4] = { (x0 + xm) / 2, (xm + x1) / 2, (x0 + xm) / 2, (xm + x1) / 2 };
                            int sys[4] = { (y0 + ym) / 2, (y0 + ym) / 2, (ym + y1) / 2, (ym + y1) / 2 };
                            float sr = 0, sg = 0, sb = 0, sa = 0;
                            for (int k = 0; k < 4; ++k) {
                                int sx = std::clamp(sxs[k], 0, sw - 1);
                                int sy = std::clamp(sys[k], 0, sh - 1);
                                DWORD sp = fullSrc[(size_t)sy * sw + sx];
                                float a = (float)((sp >> 24) & 0xFFu);
                                sa += a;
                                if (a > 4.0f) {
                                    float invA = 1.0f / a;
                                    sb += (float)(sp & 0xFFu) * invA;
                                    sg += (float)((sp >> 8) & 0xFFu) * invA;
                                    sr += (float)((sp >> 16) & 0xFFu) * invA;
                                }
                            }
                            sa *= 0.25f;
                            if (sa < 12.0f) { dRow[x] = 0; continue; }
                            sr *= 0.25f; sg *= 0.25f; sb *= 0.25f;
                            float lum = 0.299f * sr + 0.587f * sg + 0.114f * sb;
                            float satBoost = 1.32f - 0.05f * (float)t;
                            float bayer = kBayer4[y & 3][x & 3] * ditherAmp;
                            sr = std::clamp(lum + (sr - lum) * satBoost + bayer, 0.0f, 1.0f);
                            sg = std::clamp(lum + (sg - lum) * satBoost + bayer, 0.0f, 1.0f);
                            sb = std::clamp(lum + (sb - lum) * satBoost + bayer, 0.0f, 1.0f);
                            sr = std::clamp(floorf(sr * qSteps + 0.5f) * invQ, 0.0f, 1.0f);
                            sg = std::clamp(floorf(sg * qSteps + 0.5f) * invQ, 0.0f, 1.0f);
                            sb = std::clamp(floorf(sb * qSteps + 0.5f) * invQ, 0.0f, 1.0f);
                            uint32_t aU = (uint32_t)std::clamp((int)roundf(sa), 0, 255);
                            uint32_t rU = (uint32_t)std::clamp((int)roundf(sr * (float)aU), 0, 255);
                            uint32_t gU = (uint32_t)std::clamp((int)roundf(sg * (float)aU), 0, 255);
                            uint32_t bU = (uint32_t)std::clamp((int)roundf(sb * (float)aU), 0, 255);
                            dRow[x] = (aU << 24) | (rU << 16) | (gU << 8) | bU;
                        }
                    }
                    rt->CreateBitmap(D2D1::SizeU((UINT32)pw, (UINT32)ph), buf.data(), (UINT32)pw * 4, bmpProps, &pixBmp[t]);
                }
            } else if (mode == 11 && isClosing && g_d2dFactory && data->width > 0 && data->height > 0) {
                // Shattered Glass — SG1: Spiderweb Tempered Glass (Seamless Radial Spokes + Concentric Stress Rings)
                const uint32_t gSeed = (uint32_t)(GetTickCount64() & 0xFFFFu) + 2741u;
                glassImpX = origW * (0.38f + 0.24f * MacGenieHash01(1u, 11u, gSeed));
                glassImpY = origH * (0.36f + 0.24f * MacGenieHash01(2u, 17u, gSeed));
                const float diag = fmaxf(1.0f, sqrtf(origW * origW + origH * origH));
                const float intenG = std::clamp(inten, 0.45f, 1.50f);

                constexpr int kSpokes = 13;
                constexpr int kRings  = 4;  // ring 0 = inner core wedges, 1..2 = mid stress bands, 3 = outer panes
                static constexpr float kRingFracs[kRings] = { 0.092f, 0.225f, 0.420f, 1.480f };

                float baseAng[kSpokes];
                const float angStep = 6.2831853f / (float)kSpokes;
                const float baseRot = MacGenieHash01(3u, 19u, gSeed) * angStep;
                for (int s = 0; s < kSpokes; ++s) {
                    float jitter = (MacGenieHash01((uint32_t)s, 23u, gSeed) - 0.5f) * angStep * 0.42f;
                    baseAng[s] = baseRot + (float)s * angStep + jitter;
                }

                // Build exact spiderweb mesh vertices: nodes[r][s] for r = 0..kRings-1
                D2D1_POINT_2F nodes[kRings][kSpokes];
                for (int r = 0; r < kRings; ++r) {
                    for (int s = 0; s < kSpokes; ++s) {
                        float rJit = (r < kRings - 1)
                            ? (1.0f + (MacGenieHash01((uint32_t)s, (uint32_t)(31 + r * 17), gSeed) - 0.5f) * 0.30f)
                            : 1.0f;
                        float aBend = (r < kRings - 1)
                            ? ((MacGenieHash01((uint32_t)s, (uint32_t)(71 + r * 13), gSeed) - 0.5f) * 0.11f)
                            : ((MacGenieHash01((uint32_t)s, 127u, gSeed) - 0.5f) * 0.07f);
                        float rad = diag * kRingFracs[r] * rJit;
                        float ang = baseAng[s] + aBend;
                        nodes[r][s] = D2D1::Point2F(glassImpX + cosf(ang) * rad,
                                                    glassImpY + sinf(ang) * rad);
                    }
                }

                // Exact Sutherland-Hodgman clip of any convex shard against window rect [0..origW, 0..origH]
                auto clipToWindowRect = [&](std::vector<D2D1_POINT_2F>& poly) {
                    std::vector<D2D1_POINT_2F> out;
                    out.reserve(12);
                    // 4 planes: left (x>=0), right (x<=origW), top (y>=0), bottom (y<=origH)
                    for (int edge = 0; edge < 4 && poly.size() >= 3; ++edge) {
                        out.clear();
                        const size_t n = poly.size();
                        D2D1_POINT_2F prev = poly[n - 1];
                        auto evalEdge = [&](const D2D1_POINT_2F& pt) -> float {
                            if (edge == 0) return pt.x;
                            if (edge == 1) return origW - pt.x;
                            if (edge == 2) return pt.y;
                            return origH - pt.y;
                        };
                        float prevD = evalEdge(prev);
                        for (size_t k = 0; k < n; ++k) {
                            D2D1_POINT_2F cur = poly[k];
                            float curD = evalEdge(cur);
                            bool prevIn = (prevD >= 0.0f);
                            bool curIn  = (curD >= 0.0f);
                            if (curIn) {
                                if (!prevIn) {
                                    float denom = prevD - curD;
                                    float t = (fabsf(denom) > 1e-5f) ? (prevD / denom) : 0.5f;
                                    out.push_back(D2D1::Point2F(prev.x + (cur.x - prev.x) * t,
                                                                prev.y + (cur.y - prev.y) * t));
                                }
                                out.push_back(cur);
                            } else if (prevIn) {
                                float denom = prevD - curD;
                                float t = (fabsf(denom) > 1e-5f) ? (prevD / denom) : 0.5f;
                                out.push_back(D2D1::Point2F(prev.x + (cur.x - prev.x) * t,
                                                            prev.y + (cur.y - prev.y) * t));
                            }
                            prev = cur;
                            prevD = curD;
                        }
                        poly.swap(out);
                    }
                };

                auto pushGlassPolygon = [&](std::vector<D2D1_POINT_2F> poly, int ringIdx, uint32_t shardId) {
                    clipToWindowRect(poly);
                    if (poly.size() < 3) return;
                    // Skip degenerate sliver polygons (< 8 sq px)
                    float area2 = 0.0f;
                    for (size_t k = 0; k < poly.size(); ++k) {
                        const auto& p0 = poly[k];
                        const auto& p1 = poly[(k + 1) % poly.size()];
                        area2 += (p0.x * p1.y - p1.x * p0.y);
                    }
                    if (fabsf(area2) < 16.0f) return;

                    ID2D1PathGeometry* geo = nullptr;
                    if (FAILED(g_d2dFactory->CreatePathGeometry(&geo)) || !geo) return;
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED(geo->Open(&sink)) && sink) {
                        sink->BeginFigure(poly[0], D2D1_FIGURE_BEGIN_FILLED);
                        for (size_t k = 1; k < poly.size(); ++k) sink->AddLine(poly[k]);
                        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                        sink->Close();
                        sink->Release();
                    } else {
                        geo->Release();
                        return;
                    }

                    float scx = 0.0f, scy = 0.0f;
                    for (const auto& pt : poly) { scx += pt.x; scy += pt.y; }
                    scx /= (float)poly.size();
                    scy /= (float)poly.size();

                    float rx = scx - glassImpX;
                    float ry = scy - glassImpY;
                    float rDist = sqrtf(rx * rx + ry * ry);
                    float dist01 = std::clamp(rDist / (diag * 0.58f), 0.0f, 1.0f);
                    float ux = (rDist > 1.0f) ? (rx / rDist) : (MacGenieHash01(shardId, 71u, gSeed) - 0.5f);
                    float uy = (rDist > 1.0f) ? (ry / rDist) : (MacGenieHash01(shardId, 73u, gSeed) - 0.5f);

                    float h1 = MacGenieHash01(shardId, 83u, gSeed) - 0.5f;
                    float h2 = MacGenieHash01(shardId, 89u, gSeed);
                    float h3 = MacGenieHash01(shardId, 97u, gSeed) - 0.5f;

                    GlassShard sh{};
                    sh.geo = geo;
                    sh.cx = scx;
                    sh.cy = scy;
                    sh.dist01 = dist01;
                    sh.ring = ringIdx;
                    // Micro-refractive optical shift across cracked glass seams (stronger near impact)
                    float refMag = (2.0f + 3.4f * (1.0f - dist01 * 0.55f)) * dpiScale * intenG;
                    sh.refractDx = (ux * 0.65f + h1 * 1.1f) * refMag;
                    sh.refractDy = (uy * 0.65f + h3 * 1.1f) * refMag;

                    // Tempered glass physics: core shards punch out sharply, mid-ring bursts, outer panes peel & drop
                    float coreBoost = (ringIdx == 0) ? 1.45f : ((ringIdx == 1) ? 1.08f : ((ringIdx == 2) ? 0.78f : 0.52f));
                    float radialSpd = (210.0f * coreBoost + h2 * 75.0f) * dpiScale * intenG;
                    sh.vx = ux * radialSpd + h1 * 62.0f * dpiScale;
                    sh.vy = uy * radialSpd - (52.0f + 68.0f * (1.0f - dist01)) * dpiScale * intenG;
                    sh.grav = (880.0f + h2 * 480.0f + (float)ringIdx * 65.0f) * dpiScale * (0.72f + 0.28f * intenG);
                    sh.rotDeg = (h3 * 240.0f + (ux >= 0.0f ? 48.0f : -48.0f)) * (0.75f + 0.45f * (1.0f - dist01)) * intenG;
                    sh.tumbleSpeed = (3.2f + 4.0f * h2) * intenG;
                    sh.tumblePhase = h2 * 6.2831853f;
                    // Spiderweb crack forms first (~0..0.22), then core punches out -> rings cascade cleanly
                    sh.delay = 0.20f + (float)ringIdx * 0.055f + dist01 * 0.06f + h2 * 0.03f;
                    glassShards.push_back(sh);
                };

                glassShards.reserve(kSpokes * (kRings + 1));
                uint32_t nextShardId = 1u;
                D2D1_POINT_2F impPt = D2D1::Point2F(glassImpX, glassImpY);

                for (int s = 0; s < kSpokes; ++s) {
                    int sn = (s + 1) % kSpokes;
                    // Ring 0: sharp triangular core wedges radiating straight from impact bullseye
                    pushGlassPolygon({ impPt, nodes[0][s], nodes[0][sn] }, 0, nextShardId++);
                    // Rings 1 & 2: jagged concentric tempered-glass stress bands
                    for (int r = 1; r <= 2; ++r) {
                        pushGlassPolygon({ nodes[r - 1][s], nodes[r][s], nodes[r][sn], nodes[r - 1][sn] },
                                         r, nextShardId++);
                    }
                    // Ring 3 (outer panes): split every other spoke into 2 sharper forked shards for natural glass silhouette
                    D2D1_POINT_2F midInner = D2D1::Point2F(
                        (nodes[2][s].x + nodes[2][sn].x) * 0.5f,
                        (nodes[2][s].y + nodes[2][sn].y) * 0.5f);
                    D2D1_POINT_2F midOuter = D2D1::Point2F(
                        (nodes[3][s].x + nodes[3][sn].x) * 0.5f,
                        (nodes[3][s].y + nodes[3][sn].y) * 0.5f);
                    if ((s & 1) == 0) {
                        pushGlassPolygon({ nodes[2][s], nodes[3][s], midOuter, midInner }, 3, nextShardId++);
                        pushGlassPolygon({ midInner, midOuter, nodes[3][sn], nodes[2][sn] }, 3, nextShardId++);
                    } else {
                        pushGlassPolygon({ nodes[2][s], nodes[3][s], nodes[3][sn], nodes[2][sn] }, 3, nextShardId++);
                    }
                }

                // Secondary internal hairline stress cracks radiating around the impact bullseye
                glassMicroCracks.reserve(24);
                for (int m = 0; m < 18; ++m) {
                    float a0 = MacGenieHash01((uint32_t)m, 149u, gSeed) * 6.2831853f;
                    float r0 = diag * (0.015f + 0.08f * MacGenieHash01((uint32_t)m, 157u, gSeed));
                    float r1 = r0 + diag * (0.035f + 0.095f * MacGenieHash01((uint32_t)m, 163u, gSeed));
                    float bend = (MacGenieHash01((uint32_t)m, 173u, gSeed) - 0.5f) * 0.35f;
                    D2D1_POINT_2F pA = D2D1::Point2F(
                        std::clamp(glassImpX + cosf(a0) * r0, 0.0f, origW),
                        std::clamp(glassImpY + sinf(a0) * r0, 0.0f, origH));
                    D2D1_POINT_2F pB = D2D1::Point2F(
                        std::clamp(glassImpX + cosf(a0 + bend) * r1, 0.0f, origW),
                        std::clamp(glassImpY + sinf(a0 + bend) * r1, 0.0f, origH));
                    glassMicroCracks.push_back({ pA, pB, std::clamp(r1 / (diag * 0.55f), 0.0f, 1.0f) });
                }
            } else if (mode == 14 && data->pBits && data->width > 0 && data->height > 0) {
                // Mode 14 (Phantom): pre-bake cold spectral fluorescent body + luminous cyan-mint
                // ectoplasmic ghost bitmap extracted from bright UI elements & edges ONCE.
                float scPh = fminf(1.0f, 760.0f / fmaxf((float)data->width, (float)data->height));
                int phW = std::max(32, (int)roundf((float)data->width * scPh));
                int phH = std::max(32, (int)roundf((float)data->height * scPh));
                const size_t nPix = (size_t)phW * phH;
                std::vector<float> lumGrid(nPix, 0.0f);
                std::vector<uint8_t> alphaGrid(nPix, 0);
                std::vector<DWORD> specBuf(nPix, 0);
                std::vector<DWORD> ghostBuf(nPix, 0);
                const DWORD* fullSrc = (const DWORD*)data->pBits;
                const float xStep = (float)data->width / (float)phW;
                const float yStep = (float)data->height / (float)phH;

                for (int y = 0; y < phH; ++y) {
                    int sy = std::clamp((int)(((float)y + 0.5f) * yStep), 0, data->height - 1);
                    const DWORD* sRow = fullSrc + (size_t)sy * data->width;
                    size_t rowOff = (size_t)y * phW;
                    for (int x = 0; x < phW; ++x) {
                        int sx = std::clamp((int)(((float)x + 0.5f) * xStep), 0, data->width - 1);
                        DWORD sp = sRow[sx];
                        uint32_t a = (sp >> 24) & 0xFFu;
                        alphaGrid[rowOff + x] = (uint8_t)a;
                        if (a < 16u) continue;
                        float invA = 1.0f / (float)a;
                        float r = fminf(1.0f, (float)((sp >> 16) & 0xFFu) * invA);
                        float g = fminf(1.0f, (float)((sp >> 8) & 0xFFu) * invA);
                        float b = fminf(1.0f, (float)(sp & 0xFFu) * invA);
                        float lum = 0.299f * r + 0.587f * g + 0.114f * b;
                        lumGrid[rowOff + x] = lum;

                        // Cold haunted fluorescent cyan-mint shift on the main body
                        float sr = (r * 0.28f + lum * 0.42f) * 255.0f;
                        float sg = fminf(1.0f, g * 0.44f + lum * 0.68f + 0.04f) * 255.0f;
                        float sb = fminf(1.0f, b * 0.42f + lum * 0.66f + 0.05f) * 255.0f;
                        float af = (float)a / 255.0f;
                        specBuf[rowOff + x] = MacGeniePackPbgra(sb * af, sg * af, sr * af, (float)a);
                    }
                }
                for (int y = 0; y < phH; ++y) {
                    int ym = (y > 0) ? (y - 1) : 0;
                    int yp = (y + 1 < phH) ? (y + 1) : (phH - 1);
                    size_t rowOff = (size_t)y * phW;
                    for (int x = 0; x < phW; ++x) {
                        uint8_t a = alphaGrid[rowOff + x];
                        if (a < 24u) continue;
                        int xm = (x > 0) ? (x - 1) : 0;
                        int xp = (x + 1 < phW) ? (x + 1) : (phW - 1);
                        float gx = lumGrid[rowOff + xp] - lumGrid[rowOff + xm];
                        float gy = lumGrid[(size_t)yp * phW + x] - lumGrid[(size_t)ym * phW + x];
                        float edge = fminf(1.0f, sqrtf(gx * gx + gy * gy) * 2.4f);
                        float lum = lumGrid[rowOff + x];
                        // Extract bright UI elements (text, sliders, icons) + crisp luminous seams
                        float bright = std::clamp((lum - 0.24f) / 0.58f, 0.0f, 1.0f);
                        float glow = fminf(1.0f, bright * 0.88f + edge * 0.65f);
                        if (glow < 0.06f) continue;
                        float ga = glow * ((float)a / 255.0f) * 235.0f;
                        float gAf = ga / 255.0f;
                        // Ethereal cyan-mint ectoplasm (#6CFCEB -> bright white-mint peaks)
                        float gr = (108.0f + 125.0f * bright) * gAf;
                        float gg = (242.0f + 13.0f * bright) * gAf;
                        float gb = (232.0f + 23.0f * bright) * gAf;
                        ghostBuf[rowOff + x] = MacGeniePackPbgra(gb, gg, gr, ga);
                    }
                }
                rt->CreateBitmap(D2D1::SizeU((UINT32)phW, (UINT32)phH), specBuf.data(),
                                 (UINT32)(phW * 4), bmpProps, &phantomSpectralBmp);
                rt->CreateBitmap(D2D1::SizeU((UINT32)phW, (UINT32)phH), ghostBuf.data(),
                                 (UINT32)(phW * 4), bmpProps, &phantomGhostBmp);
            }
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush && (!usePixelShader || fxBmp));

    const double animDur = (double)std::clamp(data->durationMs, 80, 1500);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);
    BOOL firstFrame = TRUE;
    const uint32_t baseSeed = (uint32_t)(GetTickCount64() & 0xFFFFu) + 733u;

    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;
        const float ox = origLeft - (float)vLeft;
        const float oy = origTop  - (float)vTop;
        const float cx = ox + origW * 0.5f;
        const float cy = oy + origH * 0.5f;
        const float diagR = sqrtf(origW * origW + origH * origH) * 0.52f;
        const float fcx = (float)fxW * 0.5f;
        const float fcy = (float)fxH * 0.5f;
        const float fxDiag = sqrtf(fcx * fcx + fcy * fcy);
        constexpr float kPi = 3.14159265f;
        constexpr float kTwoPi = 6.28318530f;

        std::vector<D2D1_POINT_2F> boltPts;
        boltPts.reserve(64);

        // Mode 16 (Paper Crumple & Toss): precomputed 8x6 triangulated 3D paper mesh
        constexpr int kCrCols = 8;
        constexpr int kCrRows = 6;
        constexpr int kCrVerts = (kCrCols + 1) * (kCrRows + 1);
        constexpr int kCrTris = kCrCols * kCrRows * 2;
        struct CrumpleVert {
            float u, v;       // bitmap pixel coordinates (0..origW, 0..origH)
            float x0, y0;     // flat centered coordinates (-origW/2..+origW/2)
            float tx, ty, tz; // target 3D crinkled paper-ball coordinates
            float midZ;       // intermediate crease ridge popup during mid-crumple
            float foldDelay;  // corner-first inward fold stagger
        };
        struct CrumpleTri {
            int i0, i1, i2;
            float avgZ;
        };
        struct CrumpleProj {
            float sx, sy;     // projected screen coords
            float rx, ry, rz; // rotated 3D coords for normal & depth sort
        };
        std::vector<CrumpleVert> crVerts;
        std::vector<CrumpleTri> crTris;
        std::vector<CrumpleProj> crProj;
        if (mode == 16) {
            crVerts.resize(kCrVerts);
            crTris.reserve(kCrTris);
            crProj.resize(kCrVerts);
            const float ballR = fminf(origW, origH) * 0.205f;
            for (int r = 0; r <= kCrRows; ++r) {
                float fv = (float)r / (float)kCrRows;
                float ny = fv * 2.0f - 1.0f;
                for (int c = 0; c <= kCrCols; ++c) {
                    float fu = (float)c / (float)kCrCols;
                    float nx = fu * 2.0f - 1.0f;
                    int idx = r * (kCrCols + 1) + c;
                    CrumpleVert& cv = crVerts[idx];
                    cv.u = fu * origW;
                    cv.v = fv * origH;
                    cv.x0 = (fu - 0.5f) * origW;
                    cv.y0 = (fv - 0.5f) * origH;

                    float rad = fminf(1.0f, sqrtf(nx * nx + ny * ny) / 1.41421356f);
                    float theta = atan2f(ny, nx);
                    float h1 = MacGenieHash01((uint32_t)c, (uint32_t)r, baseSeed + 31u);
                    float h2 = MacGenieHash01((uint32_t)c, (uint32_t)r, baseSeed + 79u);
                    float h3 = MacGenieHash01((uint32_t)c, (uint32_t)r, baseSeed + 149u);

                    // Wrap sheet smoothly onto a jagged, faceted polyhedral paper ball
                    float phi = rad * 2.52f + (h1 - 0.5f) * 0.28f;
                    float sp = sinf(phi);
                    float cp = cosf(phi);
                    float rFac = ballR * (0.76f + 0.44f * h2);
                    cv.tx = sp * cosf(theta + (h3 - 0.5f) * 0.34f) * rFac + (h1 - 0.5f) * ballR * 0.26f;
                    cv.ty = sp * sinf(theta + (h3 - 0.5f) * 0.34f) * rFac + (h2 - 0.5f) * ballR * 0.26f;
                    cv.tz = cp * rFac + (h3 - 0.5f) * ballR * 0.34f;
                    // Alternating sharp ridge/valley crease popup midway through folding
                    float creaseSign = (((c + r) & 1) == 0) ? 1.0f : -1.0f;
                    cv.midZ = creaseSign * (0.35f + 0.65f * h1) * ballR * 0.88f;
                    cv.foldDelay = (1.0f - rad) * 0.16f;
                }
            }
            for (int r = 0; r < kCrRows; ++r) {
                for (int c = 0; c < kCrCols; ++c) {
                    int a = r * (kCrCols + 1) + c;
                    int b = a + 1;
                    int d = a + (kCrCols + 1);
                    int e = d + 1;
                    // Alternate diagonal split per cell for authentic organic paper creases!
                    if (((c + r) & 1) == 0) {
                        crTris.push_back({ a, b, e, 0.0f });
                        crTris.push_back({ a, e, d, 0.0f });
                    } else {
                        crTris.push_back({ a, b, d, 0.0f });
                        crTris.push_back({ b, e, d, 0.0f });
                    }
                }
            }
        }

        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float rawP = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);
            // p goes 0 (solid resting window) -> 1 (vanished) on close; 1 -> 0 on open
            float p = isClosing ? rawP : (1.0f - rawP);
            float sm = p * p * (3.0f - 2.0f * p);

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            // Razor-sharp native resting frame at the exact start of close or end of open
            if (!isClosing && lastFrame) {
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else if (mode == 0) {
                // =============================================================
                // MODE 0: TRUE 2D WATER RIPPLE (Refraction + Chromatic + Caustics)
                // =============================================================
                const float waveTime = (isClosing ? p : rawP) * 15.5f;
                const float env = isClosing ? (sinf(p * kPi) * 0.85f + p * 0.45f)
                                            : ((1.0f - rawP) * (1.0f - rawP) * 1.15f);
                const float amp = env * 0.055f * fxDiag * inten;
                const float globalAlpha = isClosing ? (lastFrame ? 0.0f : powf(1.0f - p, 1.25f))
                                                    : (lastFrame ? 1.0f : powf(rawP, 0.55f));
                const float drop1X = (float)fxW * 0.30f, drop1Y = (float)fxH * 0.36f;
                const float drop2X = (float)fxW * 0.72f, drop2Y = (float)fxH * 0.64f;
                const float invDiag = 1.0f / fmaxf(fxDiag, 1.0f);

                if (globalAlpha > 0.01f) {
                    const DWORD* sPtr = srcSmall.data();
                    DWORD* dPtr = fxOut.data();
                    const float zoom = 1.0f + sm * (isClosing ? 0.09f : 0.05f);
                    for (int y = 0; y < fxH; ++y) {
                        const float dy0 = (float)y - fcy;
                        const float dy1 = (float)y - drop1Y;
                        const float dy2 = (float)y - drop2Y;
                        DWORD* rowOut = dPtr + (size_t)y * fxW;
                        for (int x = 0; x < fxW; ++x) {
                            const float dx0 = (float)x - fcx;
                            const float r0 = sqrtf(dx0 * dx0 + dy0 * dy0) + 0.001f;
                            const float nr0 = r0 * invDiag;
                            const float front0 = (isClosing ? p : rawP) * 1.35f;
                            const float mask0 = expf(-fabsf(nr0 - front0 * 0.72f) * 2.4f);
                            const float ph0 = nr0 * 24.0f - waveTime;
                            const float slope0 = cosf(ph0) * mask0;

                            // Subtle secondary droplet intersections for organic water texture
                            const float dx1 = (float)x - drop1X;
                            const float r1 = sqrtf(dx1 * dx1 + dy1 * dy1) + 0.001f;
                            const float slope1 = cosf(r1 * invDiag * 29.0f - waveTime * 1.15f + 1.4f) *
                                                 expf(-r1 * invDiag * 2.8f) * 0.32f;

                            const float dx2 = (float)x - drop2X;
                            const float r2 = sqrtf(dx2 * dx2 + dy2 * dy2) + 0.001f;
                            const float slope2 = cosf(r2 * invDiag * 26.0f - waveTime * 1.05f + 2.7f) *
                                                 expf(-r2 * invDiag * 2.8f) * 0.28f;

                            const float nx = (dx0 / r0) * slope0 + (dx1 / r1) * slope1 + (dx2 / r2) * slope2;
                            const float ny = (dy0 / r0) * slope0 + (dy1 / r1) * slope1 + (dy2 / r2) * slope2;

                            const float bx = fcx + dx0 * zoom;
                            const float by = fcy + dy0 * zoom;
                            const float offX = nx * amp;
                            const float offY = ny * amp;

                            // Chromatic dispersion: R refracts slightly wider than B
                            float b, g, r, a;
                            float bR, gR, rR, aR, bB, gB, rB, aB;
                            MacGenieSamplePbgra(sPtr, fxW, fxH, bx + offX, by + offY, b, g, r, a);
                            if (amp > 1.2f) {
                                MacGenieSamplePbgra(sPtr, fxW, fxH, bx + offX * 1.16f, by + offY * 1.16f, bR, gR, rR, aR);
                                MacGenieSamplePbgra(sPtr, fxW, fxH, bx + offX * 0.84f, by + offY * 0.84f, bB, gB, rB, aB);
                                r = rR;
                                b = bB;
                                a = fmaxf(a, fmaxf(aR, aB));
                            }

                            // Soft radial edge melt on close
                            float edgeAlpha = globalAlpha;
                            if (isClosing && p > 0.45f) {
                                float dissolve = std::clamp((p - 0.45f) / 0.55f, 0.0f, 1.0f);
                                float rim = std::clamp(1.25f - nr0 * dissolve * 1.35f, 0.0f, 1.0f);
                                edgeAlpha *= rim;
                            }

                            // Luminous caustic glint on wave crests
                            float crest = fmaxf(0.0f, slope0 + slope1 * 0.6f + slope2 * 0.6f);
                            float glint = (crest > 0.35f) ? ((crest - 0.35f) * (crest - 0.35f) * 95.0f * env * (a / 255.0f)) : 0.0f;

                            float fa = a * edgeAlpha;
                            float fb = (b + glint * 1.05f) * edgeAlpha;
                            float fg = (g + glint * 0.96f) * edgeAlpha;
                            float fr = (r + glint * 0.78f) * edgeAlpha;
                            rowOut[x] = MacGeniePackPbgra(fb, fg, fr, fa);
                        }
                    }

                    fxBmp->CopyFromMemory(nullptr, fxOut.data(), (UINT32)(fxW * 4));
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    rt->DrawBitmap(fxBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            } else if (mode == 1) {
                // =============================================================
                // MODE 1: VENETIAN BLINDS / 3D SLAT FLIP
                // =============================================================
                const int slats = 10;
                const float sh = origH / (float)slats;
                for (int i = 0; i < slats; ++i) {
                    float delay = (float)i / (float)slats * 0.30f;
                    float lp = std::clamp((p - delay) / 0.70f, 0.0f, 1.0f);
                    float le = lp * lp * (3.0f - 2.0f * lp);
                    float sy = cosf(le * kPi * 0.5f);
                    if (sy <= 0.015f) continue;
                    float y0 = (float)i * sh;
                    float y1 = (i == slats - 1) ? origH : ((float)(i + 1) * sh + 0.4f);
                    float midY = (y0 + y1) * 0.5f;
                    float skewX = sinf(le * kPi * 0.5f) * 14.0f * inten * (isClosing ? 1.0f : -1.0f);
                    float slatAlpha = isClosing ? (lastFrame ? 0.0f : fminf(1.0f, sy * 1.45f))
                                                : (lastFrame ? 1.0f : fminf(1.0f, sy * 1.45f));
                    D2D1::Matrix3x2F mat =
                        D2D1::Matrix3x2F::Translation(-origW * 0.5f, -midY) *
                        D2D1::Matrix3x2F::Scale(1.0f - 0.04f * le, sy) *
                        D2D1::Matrix3x2F::Skew(skewX, 0.0f) *
                        D2D1::Matrix3x2F::Translation(cx, oy + midY);
                    rt->SetTransform(mat);
                    bmpBrush->SetOpacity(slatAlpha);
                    D2D1_RECT_F rc = D2D1::RectF(0.0f, y0, origW, y1);
                    rt->FillRectangle(rc, bmpBrush);
                    if (shadeBrush && le > 0.03f) {
                        shadeBrush->SetOpacity(fminf(0.55f, le * 0.52f) * slatAlpha);
                        rt->FillRectangle(rc, shadeBrush);
                    }
                    if (whiteBrush && le > 0.04f) {
                        whiteBrush->SetOpacity(sinf(le * kPi) * 0.34f * slatAlpha);
                        rt->DrawLine(D2D1::Point2F(0.0f, y0), D2D1::Point2F(origW, y0),
                                     whiteBrush, 1.4f * dpiScale);
                    }
                }
            } else if (mode == 2) {
                // =============================================================
                // MODE 2: PORTAL WARP (2D Gravitational Rift + Spark Accretion Ring)
                // =============================================================
                // aperture: 1 = fully open window, 0 = collapsed singularity
                const float aperture = 1.0f - sm;
                const float fxPortalR = fxDiag * (0.04f + 1.08f * aperture);
                const float scrPortalR = diagR * (0.04f + 1.08f * aperture);
                const float spinDir = isClosing ? 1.0f : -1.0f;
                const float swirlAmt = spinDir * (1.0f - aperture) * (2.4f + 2.2f * sm) * inten;
                const float pinchExp = 0.52f + 0.48f * aperture;
                const float radialPull = 1.0f / fmaxf(0.22f, powf(fmaxf(aperture, 0.001f), 0.72f));
                const float ringPulse = sinf(p * kPi);
                const float winAlpha = isClosing ? (lastFrame ? 0.0f : fminf(1.0f, aperture * 2.2f))
                                                 : (lastFrame ? 1.0f : fminf(1.0f, rawP * 2.4f));

                if (winAlpha > 0.01f && fxPortalR > 1.5f) {
                    const DWORD* sPtr = srcSmall.data();
                    DWORD* dPtr = fxOut.data();
                    const float invPortalR = 1.0f / fxPortalR;
                    for (int y = 0; y < fxH; ++y) {
                        const float dy = (float)y - fcy;
                        DWORD* rowOut = dPtr + (size_t)y * fxW;
                        for (int x = 0; x < fxW; ++x) {
                            const float dx = (float)x - fcx;
                            const float r = sqrtf(dx * dx + dy * dy);
                            const float u = r * invPortalR;
                            if (u >= 1.04f) {
                                rowOut[x] = 0u;
                                continue;
                            }
                            float rimMask = 1.0f;
                            if (u > 0.90f) {
                                float k = std::clamp((1.04f - u) / 0.14f, 0.0f, 1.0f);
                                rimMask = k * k * (3.0f - 2.0f * k);
                            }

                            // Non-linear gravitational pinch + event-horizon angular shear
                            float ang = atan2f(dy, dx);
                            float localSwirl = swirlAmt * (0.28f + 1.25f * u * u);
                            float srcAng = ang - localSwirl;
                            float srcR = powf(fmaxf(u, 0.0001f), pinchExp) * fxPortalR * radialPull;
                            float sx = fcx + cosf(srcAng) * srcR;
                            float sy = fcy + sinf(srcAng) * srcR;

                            float b, g, rC, a;
                            MacGenieSamplePbgra(sPtr, fxW, fxH, sx, sy, b, g, rC, a);

                            // Deep cosmic void backdrop inside the open portal rim
                            float voidOp = ringPulse * 0.65f * rimMask * (1.0f - a / 255.0f);
                            float vb = 42.0f * voidOp;
                            float vg = 14.0f * voidOp;
                            float vr = 26.0f * voidOp;
                            float va = 255.0f * voidOp;

                            float wa = a * rimMask * winAlpha;
                            float wb = b * rimMask * winAlpha;
                            float wg = g * rimMask * winAlpha;
                            float wr = rC * rimMask * winAlpha;

                            // Hot golden-amber plasma edge bleed along the event horizon
                            float rimHeat = (u > 0.72f) ? powf((u - 0.72f) / 0.32f, 2.0f) * ringPulse : 0.0f;
                            float heatA = rimHeat * 210.0f * rimMask;
                            float outA = fminf(255.0f, wa + va * (1.0f - wa / 255.0f) + heatA * 0.55f);
                            float outR = wr + vr * (1.0f - wa / 255.0f) + heatA * 1.15f;
                            float outG = wg + vg * (1.0f - wa / 255.0f) + heatA * 0.62f;
                            float outB = wb + vb * (1.0f - wa / 255.0f) + heatA * 0.18f;
                            rowOut[x] = MacGeniePackPbgra(outB, outG, outR, outA);
                        }
                    }

                    fxBmp->CopyFromMemory(nullptr, fxOut.data(), (UINT32)(fxW * 4));
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    rt->DrawBitmap(fxBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }

                // Multi-layered Doctor Strange / cosmic glowing ring + tangential sparks
                if (ringPulse > 0.02f && !lastFrame && scrPortalR > 2.0f) {
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    const float aspectY = origH / fmaxf(origW, 1.0f);
                    const float rx = scrPortalR;
                    const float ry = scrPortalR * (0.72f + 0.28f * aspectY);

                    D2D1_ELLIPSE ring = D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry);
                    if (glowBrush) {
                        glowBrush->SetOpacity(ringPulse * 0.42f);
                        rt->DrawEllipse(ring, glowBrush, 16.0f * dpiScale * inten);
                    }
                    if (warmBrush) {
                        warmBrush->SetOpacity(ringPulse * 0.72f);
                        rt->DrawEllipse(ring, warmBrush, 7.2f * dpiScale * inten);
                    }
                    if (whiteBrush) {
                        whiteBrush->SetOpacity(ringPulse * 0.94f);
                        rt->DrawEllipse(ring, whiteBrush, 2.0f * dpiScale);
                    }

                    // 40 tangential fiery sparks orbiting & spraying off the spinning rift
                    const int kSparks = 40;
                    for (int si = 0; si < kSparks; ++si) {
                        float a0 = MacGenieHash01((uint32_t)si, 11u, baseSeed) * kTwoPi;
                        float spd = 1.6f + MacGenieHash01((uint32_t)si, 23u, baseSeed) * 2.4f;
                        float radialDrift = MacGenieHash01((uint32_t)si, 37u, baseSeed);
                        float ang = a0 + spinDir * p * spd * kTwoPi * 0.55f;
                        float rPush = 1.0f + radialDrift * (0.14f + 0.16f * ringPulse) * inten;
                        float px0 = cx + cosf(ang) * rx * rPush;
                        float py0 = cy + sinf(ang) * ry * rPush;
                        // Tangent velocity vector
                        float tx = -sinf(ang) * spinDir;
                        float ty =  cosf(ang) * spinDir;
                        float tail = (9.0f + 16.0f * radialDrift) * dpiScale * ringPulse * inten;
                        float px1 = px0 - tx * tail + cosf(ang) * tail * 0.28f;
                        float py1 = py0 - ty * tail + sinf(ang) * tail * 0.28f;
                        float spOp = ringPulse * (0.45f + 0.55f * (1.0f - radialDrift));
                        if (warmBrush) {
                            warmBrush->SetOpacity(spOp);
                            rt->DrawLine(D2D1::Point2F(px0, py0), D2D1::Point2F(px1, py1),
                                         warmBrush, (2.2f - radialDrift * 1.0f) * dpiScale);
                        }
                        if (whiteBrush && si % 2 == 0) {
                            whiteBrush->SetOpacity(spOp * 0.9f);
                            rt->DrawLine(D2D1::Point2F(px0, py0),
                                         D2D1::Point2F((px0 + px1) * 0.5f, (py0 + py1) * 0.5f),
                                         whiteBrush, 1.1f * dpiScale);
                        }
                    }

                    // Pinpoint ignition/collapse flash at extreme aperture
                    if (aperture < 0.22f && whiteBrush && warmBrush) {
                        float flash = (1.0f - aperture / 0.22f) * (1.0f - (lastFrame ? 1.0f : 0.0f));
                        float fr = (10.0f + 28.0f * flash) * dpiScale;
                        warmBrush->SetOpacity(flash * 0.72f);
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), fr * 1.4f, fr * 1.4f), warmBrush);
                        whiteBrush->SetOpacity(flash * 0.95f);
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), fr * 0.65f, fr * 0.65f), whiteBrush);
                    }
                }
            } else if (mode == 3) {
                // =============================================================
                // MODE 3: HOLOGRAM SCANLINE (Volumetric Projection + Scanlines + Chromatic Glitch)
                // =============================================================
                const float sweep = isClosing ? (1.0f - sm) : (1.0f - sm);
                const float fxBeamY = (float)fxH * sweep;
                const float scrBeamY = oy + origH * sweep;
                const float holoBand = (float)fxH * 0.56f;
                const float transBand = fmaxf(8.0f, (float)fxH * 0.09f);
                const uint32_t frameTick = (uint32_t)(rawP * 28.0f);
                const float flicker = 0.84f + 0.16f * sinf(rawP * 54.0f);
                const DWORD* sPtr = srcSmall.data();
                DWORD* dPtr = fxOut.data();

                for (int y = 0; y < fxH; ++y) {
                    const float dy = (float)y - fxBeamY;  // < 0: solid real side; > 0: hologram side
                    DWORD* rowOut = dPtr + (size_t)y * fxW;
                    if (dy > holoBand) {
                        memset(rowOut, 0, (size_t)fxW * sizeof(DWORD));
                        continue;
                    }
                    // Per-band deterministic micro-glitch offset in hologram zone
                    const uint32_t slice = (uint32_t)(y / 5);
                    float gRnd = MacGenieHash01(slice, frameTick, baseSeed);
                    float glitchDx = (dy > -transBand * 0.5f && gRnd > 0.83f)
                                         ? ((MacGenieHash01(slice, frameTick + 17u, baseSeed) * 2.0f - 1.0f) *
                                            11.0f * inten)
                                         : 0.0f;
                    const float scanMod = ((y & 1) == 0) ? 1.0f : 0.48f;

                    for (int x = 0; x < fxW; ++x) {
                        if (dy < -transBand) {
                            // Crisp solid real window behind the scan laser
                            rowOut[x] = sPtr[(size_t)y * fxW + x];
                            continue;
                        }
                        float sx = (float)x + glitchDx;
                        float b, g, r, a;
                        MacGenieSamplePbgra(sPtr, fxW, fxH, sx, (float)y, b, g, r, a);
                        if (a < 2.0f) {
                            rowOut[x] = 0u;
                            continue;
                        }

                        // Compute hologram wireframe / edge boost using neighbor luminance delta
                        float lum = (0.114f * b + 0.587f * g + 0.299f * r) / fmaxf(a, 1.0f);
                        int xN = std::clamp((int)sx + 2, 0, fxW - 1);
                        DWORD cN = sPtr[(size_t)y * fxW + xN];
                        float lumN = (0.114f * (float)(cN & 0xFFu) +
                                      0.587f * (float)((cN >> 8) & 0xFFu) +
                                      0.299f * (float)((cN >> 16) & 0xFFu)) / 255.0f;
                        float edgeBoost = fminf(1.0f, fabsf(lum - lumN) * 3.8f);

                        // RGB chromatic ghosting right near the laser
                        float b2, g2, r2, a2;
                        MacGenieSamplePbgra(sPtr, fxW, fxH, sx + 3.2f * inten, (float)y, b2, g2, r2, a2);
                        float holoEnergy = (0.28f + 0.62f * lum + 0.85f * edgeBoost) * scanMod * flicker;
                        float hR = (r2 * 0.22f + holoEnergy * 42.0f);
                        float hG = (holoEnergy * 218.0f);
                        float hB = (holoEnergy * 255.0f);
                        float hA = a * std::clamp(0.46f + 0.42f * edgeBoost, 0.0f, 0.92f) * scanMod;

                        if (dy <= 0.0f) {
                            // Feathered transition right above the beam: solid -> bright cyan flash -> hologram
                            float t = std::clamp((dy + transBand) / transBand, 0.0f, 1.0f);
                            float flash = sinf(t * kPi) * 0.65f;
                            float ob = b * (1.0f - t) + hB * t + flash * 220.0f * (a / 255.0f);
                            float og = g * (1.0f - t) + hG * t + flash * 205.0f * (a / 255.0f);
                            float or_ = r * (1.0f - t) + hR * t + flash * 165.0f * (a / 255.0f);
                            float oa = a * (1.0f - t) + hA * t;
                            rowOut[x] = MacGeniePackPbgra(ob, og, or_, oa);
                        } else {
                            // Pure volumetric hologram dissolving smoothly ahead of the beam
                            float distFrac = std::clamp(dy / holoBand, 0.0f, 1.0f);
                            float fade = (1.0f - distFrac) * (1.0f - distFrac);
                            float beamHot = expf(-dy / fmaxf(4.0f, transBand * 0.45f)) * 120.0f * (a / 255.0f);
                            rowOut[x] = MacGeniePackPbgra((hB + beamHot) * fade,
                                                          (hG + beamHot * 0.95f) * fade,
                                                          (hR + beamHot * 0.78f) * fade,
                                                          hA * fade);
                        }
                    }
                }

                fxBmp->CopyFromMemory(nullptr, fxOut.data(), (UINT32)(fxW * 4));
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                rt->DrawBitmap(fxBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

                // Glowing laser scan bar + soft bloom + end-cap flares
                float beamVis = sinf(rawP * kPi);
                if (beamVis > 0.02f && !lastFrame) {
                    if (accentBrush) {
                        accentBrush->SetOpacity(beamVis * 0.24f * inten);
                        rt->FillRectangle(D2D1::RectF(ox - 10.0f * dpiScale, scrBeamY - 18.0f * dpiScale,
                                                      ox + origW + 10.0f * dpiScale, scrBeamY + 18.0f * dpiScale),
                                          accentBrush);
                        accentBrush->SetOpacity(beamVis * 0.72f * inten);
                        rt->FillRectangle(D2D1::RectF(ox - 6.0f * dpiScale, scrBeamY - 4.0f * dpiScale,
                                                      ox + origW + 6.0f * dpiScale, scrBeamY + 4.0f * dpiScale),
                                          accentBrush);
                    }
                    if (whiteBrush) {
                        whiteBrush->SetOpacity(beamVis * 0.96f);
                        rt->FillRectangle(D2D1::RectF(ox - 4.0f * dpiScale, scrBeamY - 1.3f * dpiScale,
                                                      ox + origW + 4.0f * dpiScale, scrBeamY + 1.3f * dpiScale),
                                          whiteBrush);
                        // Bright laser emitter flare dots on left & right window rails
                        float fr = 5.5f * dpiScale * beamVis;
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ox, scrBeamY), fr, fr), whiteBrush);
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ox + origW, scrBeamY), fr, fr), whiteBrush);
                    }
                }
            } else if (mode == 4) {
                // =============================================================
                // MODE 4: THUNDER STRIKE (Fractal Branching Lightning + Shock Jitter)
                // =============================================================
                // Flash intensity peaks dramatically during the strike window
                const float strikeWave = isClosing
                    ? (expf(-powf((p - 0.24f) / 0.16f, 2.0f)) + 0.65f * expf(-powf((p - 0.52f) / 0.14f, 2.0f)))
                    : (expf(-powf((rawP - 0.28f) / 0.16f, 2.0f)) + 0.65f * expf(-powf((rawP - 0.58f) / 0.15f, 2.0f)));
                const float flash = std::clamp(strikeWave * inten, 0.0f, 1.35f);
                const float winAlpha = isClosing
                    ? (lastFrame ? 0.0f : std::clamp(1.0f - powf(fmaxf(0.0f, (p - 0.28f) / 0.72f), 1.45f), 0.0f, 1.0f))
                    : (lastFrame ? 1.0f : std::clamp(powf(fmaxf(0.0f, (rawP - 0.12f) / 0.58f), 0.75f), 0.0f, 1.0f));
                const uint32_t boltTick = (uint32_t)(rawP * 18.0f);

                if (winAlpha > 0.01f) {
                    const DWORD* sPtr = srcSmall.data();
                    DWORD* dPtr = fxOut.data();
                    const float joltX = sinf(rawP * 85.0f) * flash * 6.5f;
                    const float joltY = cosf(rawP * 73.0f) * flash * 3.5f;
                    const float ionizeCut = isClosing ? std::clamp((p - 0.30f) / 0.70f, 0.0f, 1.0f)
                                                      : std::clamp(1.0f - rawP / 0.68f, 0.0f, 1.0f);

                    for (int y = 0; y < fxH; ++y) {
                        const uint32_t rowBand = (uint32_t)(y / 4);
                        float rowJitter = (MacGenieHash01(rowBand, boltTick, baseSeed) - 0.5f) * flash * 14.0f;
                        DWORD* rowOut = dPtr + (size_t)y * fxW;
                        for (int x = 0; x < fxW; ++x) {
                            float b, g, r, a;
                            MacGenieSamplePbgra(sPtr, fxW, fxH, (float)x + joltX + rowJitter,
                                                (float)y + joltY, b, g, r, a);
                            if (a < 2.0f) {
                                rowOut[x] = 0u;
                                continue;
                            }
                            // Electrical ionization cells dissolve/assemble pixel clusters
                            float cellNoise = MacGenieHash01((uint32_t)(x / 3), (uint32_t)(y / 3), baseSeed + 51u);
                            float distCenter = sqrtf(((float)x - fcx) * ((float)x - fcx) +
                                                     ((float)y - fcy) * ((float)y - fcy)) / fmaxf(fxDiag, 1.0f);
                            float threshold = ionizeCut * 1.15f - (1.0f - distCenter) * 0.25f;
                            float cellVis = 1.0f;
                            float arcEdge = 0.0f;
                            if (ionizeCut > 0.02f) {
                                float dCell = cellNoise - threshold;
                                if (dCell < 0.0f) {
                                    rowOut[x] = 0u;
                                    continue;
                                }
                                if (dCell < 0.18f) {
                                    arcEdge = 1.0f - dCell / 0.18f;
                                    cellVis = std::clamp(dCell / 0.08f, 0.35f, 1.0f);
                                }
                            }
                            float surge = flash * 0.42f + arcEdge * 0.95f;
                            float oa = a * winAlpha * cellVis;
                            float af = oa / 255.0f;
                            float ob = b * winAlpha * cellVis + surge * 255.0f * af;
                            float og = g * winAlpha * cellVis + surge * 215.0f * af;
                            float or_ = r * winAlpha * cellVis + surge * 155.0f * af;
                            rowOut[x] = MacGeniePackPbgra(ob, og, or_, oa);
                        }
                    }
                    fxBmp->CopyFromMemory(nullptr, fxOut.data(), (UINT32)(fxW * 4));
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    rt->DrawBitmap(fxBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }

                // Fractal branching lightning bolts + electric spark shower (native DPI)
                float boltVis = sinf(rawP * kPi);
                if (boltVis > 0.04f && !lastFrame) {
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    const float boltOp = fminf(1.0f, (0.35f + flash * 0.85f) * boltVis);
                    const int kMainBolts = 4;
                    for (int bi = 0; bi < kMainBolts; ++bi) {
                        uint32_t bSeed = baseSeed + boltTick * 131u + (uint32_t)bi * 57u;
                        float sx = ox + origW * (0.14f + 0.72f * MacGenieHash01((uint32_t)bi, 3u, baseSeed + boltTick));
                        float sy = oy - 16.0f * dpiScale;
                        float ex = ox + origW * (0.16f + 0.68f * MacGenieHash01((uint32_t)bi, 9u, baseSeed + boltTick));
                        float ey = oy + origH + 12.0f * dpiScale;
                        if (bi >= 2) {
                            // Diagonal cross-strike bolt across the window center
                            sx = ox + (bi == 2 ? 0.0f : origW);
                            sy = oy + origH * (0.18f + 0.30f * MacGenieHash01((uint32_t)bi, 15u, bSeed));
                            ex = ox + (bi == 2 ? origW : 0.0f);
                            ey = oy + origH * (0.52f + 0.34f * MacGenieHash01((uint32_t)bi, 21u, bSeed));
                        }
                        MacGenieBuildLightningPath(boltPts, D2D1::Point2F(sx, sy), D2D1::Point2F(ex, ey),
                                                   34.0f * dpiScale * inten, 4, bSeed);

                        auto drawPolyline = [&](ID2D1SolidColorBrush* br, float wLine, float op) {
                            if (!br || boltPts.size() < 2) return;
                            br->SetOpacity(op);
                            for (size_t k = 0; k + 1 < boltPts.size(); ++k) {
                                rt->DrawLine(boltPts[k], boltPts[k + 1], br, wLine);
                            }
                        };
                        drawPolyline(glowBrush,   12.0f * dpiScale * inten, boltOp * 0.36f);
                        drawPolyline(accentBrush,  4.8f * dpiScale * inten, boltOp * 0.78f);
                        drawPolyline(whiteBrush,   1.6f * dpiScale,         boltOp * 0.96f);

                        // 2 forked sub-branches off midpoints of each main bolt
                        for (int fi = 0; fi < 2; ++fi) {
                            size_t idx = (size_t)(boltPts.size() * (fi == 0 ? 0.35f : 0.66f));
                            if (idx >= boltPts.size()) continue;
                            D2D1_POINT_2F rootPt = boltPts[idx];
                            float fAng = (MacGenieHash01((uint32_t)bi, (uint32_t)fi + 41u, bSeed) * 2.0f - 1.0f) * 1.4f;
                            float fLen = (48.0f + 74.0f * MacGenieHash01((uint32_t)bi, (uint32_t)fi + 61u, bSeed)) * dpiScale;
                            D2D1_POINT_2F tipPt = D2D1::Point2F(rootPt.x + sinf(fAng) * fLen,
                                                                rootPt.y + cosf(fAng) * fLen * 0.85f);
                            std::vector<D2D1_POINT_2F> forkPts;
                            MacGenieBuildLightningPath(forkPts, rootPt, tipPt, 14.0f * dpiScale * inten, 3, bSeed + (uint32_t)fi * 19u);
                            if (accentBrush && forkPts.size() >= 2) {
                                accentBrush->SetOpacity(boltOp * 0.62f);
                                for (size_t k = 0; k + 1 < forkPts.size(); ++k) {
                                    rt->DrawLine(forkPts[k], forkPts[k + 1], accentBrush, 2.8f * dpiScale);
                                }
                            }
                            if (whiteBrush && forkPts.size() >= 2) {
                                whiteBrush->SetOpacity(boltOp * 0.85f);
                                for (size_t k = 0; k + 1 < forkPts.size(); ++k) {
                                    rt->DrawLine(forkPts[k], forkPts[k + 1], whiteBrush, 1.0f * dpiScale);
                                }
                            }
                        }
                    }

                    // 28 high-voltage crackling sparks flying outward
                    for (int si = 0; si < 28; ++si) {
                        float rx0 = ox + origW * MacGenieHash01((uint32_t)si, 71u, baseSeed);
                        float ry0 = oy + origH * MacGenieHash01((uint32_t)si, 83u, baseSeed);
                        float ang = MacGenieHash01((uint32_t)si, 97u, baseSeed) * kTwoPi;
                        float dist = (14.0f + 62.0f * rawP) * dpiScale * inten;
                        float px0 = rx0 + cosf(ang) * dist;
                        float py0 = ry0 + sinf(ang) * dist;
                        float px1 = px0 - cosf(ang) * 9.0f * dpiScale;
                        float py1 = py0 - sinf(ang) * 9.0f * dpiScale;
                        if (accentBrush) {
                            accentBrush->SetOpacity(boltOp * 0.72f);
                            rt->DrawLine(D2D1::Point2F(px0, py0), D2D1::Point2F(px1, py1),
                                         accentBrush, 2.0f * dpiScale);
                        }
                        if (whiteBrush) {
                            whiteBrush->SetOpacity(boltOp * 0.90f);
                            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px0, py0), 1.4f * dpiScale, 1.4f * dpiScale), whiteBrush);
                        }
                    }
                }
            } else if (mode == 5) {
                // =============================================================
                // MODE 5: WHIRLPOOL (True 2D Liquid Logarithmic Spiral Drain)
                // =============================================================
                const float spinDir = isClosing ? 1.0f : -1.0f;
                const float swirlPower = p * (2.6f + 6.4f * sm) * inten;
                const float pullScale = 1.0f + sm * sm * 4.4f;
                const float winAlpha = isClosing ? (lastFrame ? 0.0f : powf(1.0f - p, 1.15f))
                                                 : (lastFrame ? 1.0f : powf(rawP, 0.55f));
                const float foamEnv = sinf(p * kPi);

                if (winAlpha > 0.01f) {
                    const DWORD* sPtr = srcSmall.data();
                    DWORD* dPtr = fxOut.data();
                    const float invDiag = 1.0f / fmaxf(fxDiag, 1.0f);

                    for (int y = 0; y < fxH; ++y) {
                        const float dy = (float)y - fcy;
                        DWORD* rowOut = dPtr + (size_t)y * fxW;
                        for (int x = 0; x < fxW; ++x) {
                            const float dx = (float)x - fcx;
                            const float r = sqrtf(dx * dx + dy * dy);
                            const float nr = r * invDiag;

                            // Non-linear fluid spiral: center spins much faster than outer corners
                            float twistFalloff = powf(fmaxf(0.0f, 1.0f - nr * 0.72f), 1.65f);
                            float theta = atan2f(dy, dx);
                            float srcTheta = theta - spinDir * swirlPower * (0.20f + twistFalloff);

                            // Funnel suction: pixels stretch smoothly inward toward the drain
                            float funnelR = r * pullScale * (1.0f + 0.28f * sm * (1.0f - nr));
                            // Subtle liquid wave perturbation along the spiral flow
                            float waveMod = sinf(3.0f * theta - nr * 14.0f + p * 16.0f * spinDir);
                            funnelR += waveMod * 3.5f * foamEnv * inten;

                            float sx = fcx + cosf(srcTheta) * funnelR;
                            float sy = fcy + sinf(srcTheta) * funnelR;

                            float b, g, rC, a;
                            MacGenieSamplePbgra(sPtr, fxW, fxH, sx, sy, b, g, rC, a);

                            // Subtle water drain depth at center core (zero white foam blobs)
                            float drainShade = 1.0f - 0.34f * sm * expf(-nr * 5.2f);
                            // Soft drain dissolve near final collapse
                            float coreFade = (isClosing && p > 0.65f)
                                                 ? std::clamp(1.0f - ((p - 0.65f) / 0.35f) * expf(-nr * 3.0f), 0.0f, 1.0f)
                                                 : 1.0f;

                            float oa = a * winAlpha * coreFade;
                            float ob = b * drainShade * winAlpha * coreFade;
                            float og = g * drainShade * winAlpha * coreFade;
                            float or_ = rC * drainShade * winAlpha * coreFade;
                            rowOut[x] = MacGeniePackPbgra(ob, og, or_, oa);
                        }
                    }

                    fxBmp->CopyFromMemory(nullptr, fxOut.data(), (UINT32)(fxW * 4));
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    rt->DrawBitmap(fxBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            } else if (mode == 6) {
                // =============================================================
                // MODE 6: MATRIX (M1: Dual-Depth Cascade — Parallax Back + Foreground Rain)
                // =============================================================
                static constexpr wchar_t kMatrixGlyphs[] =
                    L"0123456789ABCDEF$#@*+-<>[]/{}|"
                    L"\xFF71\xFF72\xFF73\xFF74\xFF75\xFF76\xFF77\xFF78\xFF79\xFF7A"
                    L"\xFF7B\xFF7C\xFF7D\xFF7E\xFF7F\xFF80\xFF81\xFF82\xFF83\xFF84"
                    L"\xFF85\xFF86\xFF87\xFF88\xFF89\xFF8A\xFF8B\xFF8C\xFF8D\xFF8E";
                constexpr int kMatrixN = (int)(sizeof(kMatrixGlyphs) / sizeof(wchar_t) - 1);
                const float colW = fmaxf(13.5f * dpiScale, origW / 60.0f);
                const float rowH = 15.5f * dpiScale;
                const int cols = std::clamp((int)ceilf(origW / colW), 18, 68);
                const int rows = std::clamp((int)ceilf(origH / rowH) + 3, 10, 60);
                const float backColW = fmaxf(10.5f * dpiScale, origW / 76.0f);
                const float backRowH = 11.8f * dpiScale;
                const int backCols = std::clamp((int)ceilf(origW / backColW), 22, 82);
                const int backRows = std::clamp((int)ceilf(origH / backRowH) + 3, 12, 74);
                const uint32_t tick = (uint32_t)(rawP * 28.0f);
                const int closeDir = g_closeDirection.load(std::memory_order_relaxed);  // 0=L,1=R,2=U,3=D
                const float intenGain = std::clamp(inten, 0.55f, 1.40f);

                // Background parallax depth stream (smaller, slower, softer emerald glyphs)
                auto drawBackStream = [&](int c, float xLeft, float yClipTop, float yClipBot,
                                          float headRowF, int trailLen, float colAlpha) {
                    if (!tfRainBack || !dynBrush || colAlpha <= 0.01f || yClipBot <= yClipTop + 1.0f) return;
                    int rEnd = std::min(backRows + 1, (int)floorf(headRowF));
                    int rStart = std::max(-1, rEnd - trailLen);
                    for (int r = rStart; r <= rEnd; ++r) {
                        float gy = oy + (float)r * backRowH;
                        if (gy + backRowH < yClipTop || gy > yClipBot) continue;
                        float dHead = headRowF - (float)r;
                        if (dHead < -0.2f || dHead > (float)trailLen) continue;
                        float frac = std::clamp(1.0f - fmaxf(0.0f, dHead) / (float)std::max(1, trailLen), 0.0f, 1.0f);
                        bool isHead = (dHead < 1.0f);
                        uint32_t h = (uint32_t)(c * 97u + (uint32_t)(r + 29) * 53u + (tick / 3u) * 13u + baseSeed + 511u);
                        wchar_t ch = kMatrixGlyphs[h % (uint32_t)kMatrixN];
                        float a = (isHead ? 0.54f : (frac * frac * 0.42f)) * colAlpha;
                        if (isHead) {
                            dynBrush->SetColor(D2D1::ColorF(0.32f, 0.94f, 0.58f, a));
                        } else {
                            dynBrush->SetColor(D2D1::ColorF(0.02f, 0.72f * (0.35f + 0.65f * frac), 0.26f * frac, a));
                        }
                        MacGenieDrawText(rt, &ch, 1, tfRainBack,
                                         D2D1::RectF(xLeft, gy, xLeft + backColW, gy + backRowH + 1.5f), dynBrush);
                    }
                };

                // Foreground crisp neon Matrix rain stream with glowing phosphor head halo
                auto drawMatrixStream = [&](int c, uint32_t salt, float xLeft,
                                            float yClipTop, float yClipBot,
                                            float headRowF, int trailLen, float colAlpha,
                                            bool drawHeadGlow) {
                    if (!tfRain || !dynBrush || colAlpha <= 0.01f || yClipBot <= yClipTop + 1.0f) return;
                    int rEnd = std::min(rows + 2, (int)floorf(headRowF));
                    int rStart = std::max(-1, rEnd - trailLen);
                    for (int r = rStart; r <= rEnd; ++r) {
                        float gy = oy + (float)r * rowH;
                        if (gy + rowH < yClipTop || gy > yClipBot) continue;
                        float dHead = headRowF - (float)r;
                        if (dHead < -0.25f || dHead > (float)trailLen) continue;
                        float frac = std::clamp(1.0f - fmaxf(0.0f, dHead) / (float)std::max(1, trailLen), 0.0f, 1.0f);
                        bool isHead = (dHead < 1.05f);
                        bool isNearHead = (!isHead && dHead < 2.35f);
                        uint32_t h = (uint32_t)(c * 83u + (uint32_t)(r + 17) * 41u +
                                                (tick / (isHead ? 1u : 2u)) * 19u + salt + baseSeed);
                        wchar_t ch = kMatrixGlyphs[h % (uint32_t)kMatrixN];
                        float a = (isHead ? 0.99f : (isNearHead ? (0.88f * frac) : (frac * frac * 0.84f))) * colAlpha;
                        if (isHead && drawHeadGlow) {
                            dynBrush->SetColor(D2D1::ColorF(0.08f, 1.0f, 0.48f, 0.26f * colAlpha * intenGain));
                            rt->FillRoundedRectangle(D2D1::RoundedRect(
                                D2D1::RectF(xLeft - 2.2f * dpiScale, gy - 1.5f * dpiScale,
                                            xLeft + colW + 2.2f * dpiScale, gy + rowH + 1.5f * dpiScale),
                                4.0f * dpiScale, 4.0f * dpiScale), dynBrush);
                        }
                        if (isHead) {
                            dynBrush->SetColor(D2D1::ColorF(0.92f, 1.0f, 0.95f, a));
                        } else if (isNearHead) {
                            dynBrush->SetColor(D2D1::ColorF(0.26f, 1.0f, 0.56f, a));
                        } else {
                            dynBrush->SetColor(D2D1::ColorF(0.03f, 0.92f * (0.38f + 0.62f * frac), 0.34f * frac, a));
                        }
                        MacGenieDrawText(rt, &ch, 1, tfRain,
                                         D2D1::RectF(xLeft, gy, xLeft + colW, gy + rowH + 2.0f), dynBrush);
                    }
                };

                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                if (!isClosing) {
                    // M1 MATRIX OPEN: Dual-Depth Parallax Rain -> Direct Full-Res Window Materialization
                    if (lastFrame) {
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else {
                        const float endRainFade = std::clamp(1.0f - (rawP - 0.80f) / 0.20f, 0.0f, 1.0f);
                        const float backFade = std::clamp(rawP * 5.0f, 0.0f, 1.0f) * endRainFade;

                        // Pass 1: Deep parallax background rain behind the forming frontier
                        if (backFade > 0.01f) {
                            for (int bc = 0; bc < backCols; ++bc) {
                                float bx0 = ox + (float)bc * backColW;
                                float bSeed = MacGenieHash01((uint32_t)bc, 61u, baseSeed);
                                float bSpd  = 0.55f + 0.55f * MacGenieHash01((uint32_t)bc, 79u, baseSeed);
                                float normX = ((float)bc + 0.5f) / (float)backCols;
                                float centerBias = fabsf(normX * 2.0f - 1.0f);
                                float estCutP = std::clamp((rawP - 0.08f * centerBias) / 0.70f, 0.0f, 1.0f);
                                float estCutY = oy + origH * (estCutP * estCutP * (3.0f - 2.0f * estCutP));
                                if (estCutY >= oy + origH - 2.0f) continue;
                                float bHeadRow = (bSeed * 0.45f + rawP * bSpd * 1.15f) * (float)backRows;
                                int bLen = 7 + (int)(bSeed * 7.0f * intenGain);
                                drawBackStream(bc, bx0, fmaxf(oy, estCutY - backRowH), oy + origH + 22.0f * dpiScale,
                                               bHeadRow, bLen, backFade * 0.85f);
                            }
                        }

                        // Pass 2: Materialized full-res window strips + bright foreground cipher cascade
                        for (int c = 0; c < cols; ++c) {
                            float x0 = ox + (float)c * colW;
                            float x1 = fminf(ox + origW, x0 + colW + 0.5f);
                            float normX = ((float)c + 0.5f) / (float)cols;
                            float centerBias = fabsf(normX * 2.0f - 1.0f);
                            float hStag = MacGenieHash01((uint32_t)c, 19u, baseSeed);
                            float hSpd  = MacGenieHash01((uint32_t)c, 37u, baseSeed);
                            float wave  = 0.5f + 0.5f * sinf(normX * 8.0f + (float)(baseSeed & 7u));

                            float colDelay = 0.06f * centerBias + 0.14f * hStag + 0.04f * wave;
                            float colSpan  = 0.64f + 0.12f * (1.0f - hSpd);
                            float colP     = std::clamp((rawP - colDelay) / colSpan, 0.0f, 1.0f);
                            float colSm    = colP * colP * (3.0f - 2.0f * colP);
                            float cutY     = oy + origH * colSm;

                            if (colSm > 0.004f) {
                                float wy1 = fminf(oy + origH, cutY);
                                MacGeniePushClip(rt, D2D1::RectF(x0, oy, x1, wy1), D2D1_ANTIALIAS_MODE_ALIASED);
                                rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

                                if (dynBrush && colSm < 0.992f) {
                                    float edgeVis = sinf(std::clamp(colSm, 0.0f, 1.0f) * kPi);
                                    float softH = 26.0f * dpiScale * intenGain;
                                    float coreH = 8.0f * dpiScale * intenGain;
                                    dynBrush->SetColor(D2D1::ColorF(0.04f, 1.0f, 0.46f, 0.16f * edgeVis * intenGain));
                                    rt->FillRectangle(D2D1::RectF(x0, cutY - softH, x1, cutY), dynBrush);
                                    dynBrush->SetColor(D2D1::ColorF(0.18f, 1.0f, 0.60f, 0.36f * edgeVis * intenGain));
                                    rt->FillRectangle(D2D1::RectF(x0, cutY - coreH, x1, cutY), dynBrush);
                                    dynBrush->SetColor(D2D1::ColorF(0.86f, 1.0f, 0.92f, 0.85f * edgeVis));
                                    rt->FillRectangle(D2D1::RectF(x0, cutY - 1.6f * dpiScale, x1, cutY), dynBrush);

                                    float decodeHeadRow = (cutY - oy) / rowH;
                                    drawMatrixStream(c, 101u, x0, fmaxf(oy, cutY - rowH * 2.4f), cutY,
                                                     decodeHeadRow, 3, 0.42f * edgeVis, false);
                                }
                                rt->PopAxisAlignedClip();
                            }

                            if (rawP > colDelay * 0.45f && endRainFade > 0.01f) {
                                float leadOffset = (1.0f - colSm * 0.55f) * (3.2f + 3.8f * hSpd);
                                float headRowF = ((cutY - oy) / rowH) + leadOffset;
                                float colRainFade = (colSm < 0.92f)
                                    ? std::clamp(rawP * 5.0f, 0.0f, 1.0f)
                                    : std::clamp(1.0f - (colSm - 0.92f) / 0.08f, 0.0f, 1.0f);
                                float rainAlpha = colRainFade * endRainFade;
                                if (rainAlpha > 0.01f) {
                                    int tLen = 5 + (int)(MacGenieHash01((uint32_t)c, 53u, baseSeed) * 7.0f * intenGain);
                                    float clipTop = fmaxf(oy - rowH * 0.5f, cutY - rowH * 0.25f);
                                    float clipBot = oy + origH + 34.0f * dpiScale;
                                    drawMatrixStream(c, 0u, x0, clipTop, clipBot, headRowF, tLen, rainAlpha, true);
                                }
                            }
                        }
                    }
                } else if (!lastFrame) {
                    // M1 MATRIX CLOSE: Dual-Depth Parallax Rain + Staggered Full-Res Window Dissolve
                    const float dissolve = std::clamp(rawP * 1.14f, 0.0f, 1.0f);
                    const bool horiz = (closeDir == 0 || closeDir == 1);
                    const float backFade = std::clamp(1.0f - (rawP - 0.52f) / 0.48f, 0.0f, 1.0f);

                    if (!horiz) {
                        const bool fromBottom = (closeDir == 2);
                        // Pass 1: Deep parallax background rain streaming through dissolved area
                        if (backFade > 0.01f && rawP > 0.03f) {
                            for (int bc = 0; bc < backCols; ++bc) {
                                float bx0 = ox + (float)bc * backColW;
                                float bSeed = MacGenieHash01((uint32_t)bc, 67u, baseSeed);
                                float bSpd  = 0.52f + 0.50f * MacGenieHash01((uint32_t)bc, 89u, baseSeed);
                                float estFrac = std::clamp(dissolve * 1.08f + (bSeed - 0.5f) * 0.14f, 0.0f, 1.0f);
                                float estCutY = fromBottom ? (oy + origH * (1.0f - estFrac)) : (oy + origH * estFrac);
                                float cy0 = fromBottom ? estCutY : oy;
                                float cy1 = oy + origH + 30.0f * dpiScale;
                                float bHeadRow = ((estCutY - oy) + estFrac * origH * (0.35f + 0.35f * bSpd)) / backRowH;
                                drawBackStream(bc, bx0, cy0 - backRowH * 0.5f, cy1, bHeadRow, 9, backFade * 0.80f);
                            }
                        }

                        // Pass 2: Crisp native window strips + bright foreground cipher trails
                        for (int c = 0; c < cols; ++c) {
                            float x0 = ox + (float)c * colW;
                            float x1 = fminf(ox + origW, x0 + colW + 0.5f);
                            float normX = ((float)c + 0.5f) / (float)cols;
                            float hStag = MacGenieHash01((uint32_t)c, 19u, baseSeed);
                            float hSpd  = MacGenieHash01((uint32_t)c, 41u, baseSeed);
                            float wave  = sinf(normX * 7.5f + (float)(baseSeed & 7u)) * 0.055f;
                            float stagger = (hStag - 0.5f) * 0.17f + wave;

                            float colLin = std::clamp((dissolve * 1.18f - 0.09f) + stagger, 0.0f, 1.0f);
                            float frac = colLin * colLin * (3.0f - 2.0f * colLin);
                            float cutY = fromBottom ? (oy + origH * (1.0f - frac)) : (oy + origH * frac);

                            float wy0 = fromBottom ? oy : cutY;
                            float wy1 = fromBottom ? cutY : (oy + origH);
                            if (wy1 > wy0 + 0.5f) {
                                MacGeniePushClip(rt, D2D1::RectF(x0, wy0, x1, wy1), D2D1_ANTIALIAS_MODE_ALIASED);
                                rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                if (dynBrush && frac > 0.008f && frac < 0.992f) {
                                    float edgeVis = sinf(frac * kPi);
                                    float softH = 22.0f * dpiScale * intenGain;
                                    float coreH = 7.0f * dpiScale * intenGain;
                                    if (fromBottom) {
                                        dynBrush->SetColor(D2D1::ColorF(0.04f, 1.0f, 0.46f, 0.18f * edgeVis * intenGain));
                                        rt->FillRectangle(D2D1::RectF(x0, cutY - softH, x1, cutY), dynBrush);
                                        dynBrush->SetColor(D2D1::ColorF(0.16f, 1.0f, 0.58f, 0.42f * edgeVis * intenGain));
                                        rt->FillRectangle(D2D1::RectF(x0, cutY - coreH, x1, cutY), dynBrush);
                                        dynBrush->SetColor(D2D1::ColorF(0.86f, 1.0f, 0.92f, 0.86f * edgeVis));
                                        rt->FillRectangle(D2D1::RectF(x0, cutY - 1.5f * dpiScale, x1, cutY), dynBrush);
                                        drawMatrixStream(c, 211u, x0, fmaxf(wy0, cutY - rowH * 2.2f), cutY,
                                                         (cutY - oy) / rowH, 3, 0.44f * edgeVis, false);
                                    } else {
                                        dynBrush->SetColor(D2D1::ColorF(0.04f, 1.0f, 0.46f, 0.18f * edgeVis * intenGain));
                                        rt->FillRectangle(D2D1::RectF(x0, cutY, x1, cutY + softH), dynBrush);
                                        dynBrush->SetColor(D2D1::ColorF(0.16f, 1.0f, 0.58f, 0.42f * edgeVis * intenGain));
                                        rt->FillRectangle(D2D1::RectF(x0, cutY, x1, cutY + coreH), dynBrush);
                                        dynBrush->SetColor(D2D1::ColorF(0.86f, 1.0f, 0.92f, 0.86f * edgeVis));
                                        rt->FillRectangle(D2D1::RectF(x0, cutY, x1, cutY + 1.5f * dpiScale), dynBrush);
                                        drawMatrixStream(c, 211u, x0, cutY, fminf(wy1, cutY + rowH * 2.2f),
                                                         (cutY - oy) / rowH + 1.4f, 3, 0.44f * edgeVis, false);
                                    }
                                }
                                rt->PopAxisAlignedClip();
                            }

                            float colFadeStart = 0.50f + 0.16f * hStag;
                            float colTailFade = std::clamp(1.0f - (rawP - colFadeStart) / fmaxf(0.18f, 1.0f - colFadeStart), 0.0f, 1.0f);
                            if (frac > 0.015f && colTailFade > 0.01f) {
                                float dropPx = frac * origH * (0.48f + 0.46f * hSpd) + rawP * 28.0f * dpiScale;
                                float headRowF = ((cutY - oy) + dropPx * 0.58f) / rowH;
                                int tLen = 6 + (int)(MacGenieHash01((uint32_t)c, 53u, baseSeed) * 9.0f * intenGain);
                                float cy0 = fromBottom ? (cutY - rowH * 0.35f) : (oy - rowH * 0.35f);
                                float cy1 = oy + origH + 38.0f * dpiScale;
                                drawMatrixStream(c, 0u, x0, cy0, cy1, headRowF, tLen, colTailFade, true);

                                if ((c & 1) == 0 && frac > 0.10f) {
                                    float echoHeadRowF = headRowF - (3.5f + 3.5f * hStag);
                                    drawMatrixStream(c, 73u, x0, cy0, cy1, echoHeadRowF, std::max(4, tLen - 2),
                                                     colTailFade * 0.52f, false);
                                }
                            }
                        }
                    } else {
                        const bool fromRight = (closeDir == 0);
                        // Pass 1: Deep parallax background rain
                        if (backFade > 0.01f) {
                            for (int bc = 0; bc < backCols; ++bc) {
                                float bx0 = ox + (float)bc * backColW;
                                float colNorm = ((float)bc + 0.5f) / (float)backCols;
                                float sweepPos = fromRight ? (1.0f - colNorm) : colNorm;
                                float colStart = sweepPos * 0.62f;
                                if (rawP <= colStart) continue;
                                float bSpd = 0.55f + 0.45f * MacGenieHash01((uint32_t)bc, 71u, baseSeed);
                                float bHeadRow = (rawP - colStart) * (1.25f + bSpd) * (float)backRows;
                                drawBackStream(bc, bx0, oy, oy + origH + 26.0f * dpiScale, bHeadRow, 8, backFade * 0.78f);
                            }
                        }
                        // Pass 2: Staggered horizontal-sweep window dissolve + bright foreground streams
                        for (int c = 0; c < cols; ++c) {
                            float x0 = ox + (float)c * colW;
                            float x1 = fminf(ox + origW, x0 + colW + 0.5f);
                            float colNorm = ((float)c + 0.5f) / (float)cols;
                            float sweepPos = fromRight ? (1.0f - colNorm) : colNorm;
                            float hStag = MacGenieHash01((uint32_t)c, 23u, baseSeed);
                            float hSpd  = MacGenieHash01((uint32_t)c, 47u, baseSeed);

                            float colStart = sweepPos * 0.62f + (hStag - 0.5f) * 0.08f;
                            float colP = std::clamp((rawP - colStart) / 0.36f, 0.0f, 1.0f);
                            float colSm = colP * colP * (3.0f - 2.0f * colP);

                            if (colSm < 0.992f) {
                                float cutY = oy + origH * colSm;
                                MacGeniePushClip(rt, D2D1::RectF(x0, cutY, x1, oy + origH), D2D1_ANTIALIAS_MODE_ALIASED);
                                rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                if (dynBrush && colSm > 0.01f) {
                                    float edgeVis = sinf(colSm * kPi);
                                    dynBrush->SetColor(D2D1::ColorF(0.14f, 1.0f, 0.56f, 0.42f * edgeVis * intenGain));
                                    rt->FillRectangle(D2D1::RectF(x0, cutY, x1, cutY + 10.0f * dpiScale), dynBrush);
                                    dynBrush->SetColor(D2D1::ColorF(0.86f, 1.0f, 0.92f, 0.85f * edgeVis));
                                    rt->FillRectangle(D2D1::RectF(x0, cutY, x1, cutY + 1.5f * dpiScale), dynBrush);
                                }
                                rt->PopAxisAlignedClip();
                            }

                            if (colP > 0.02f) {
                                float colTailFade = std::clamp(1.0f - (rawP - (colStart + 0.24f)) / 0.42f, 0.0f, 1.0f);
                                if (colTailFade > 0.01f) {
                                    float headRowF = (colSm * 1.15f + (rawP - colStart) * (0.45f + 0.45f * hSpd)) * (float)rows;
                                    int tLen = 6 + (int)(hSpd * 8.0f * intenGain);
                                    drawMatrixStream(c, 0u, x0, oy, oy + origH + 34.0f * dpiScale,
                                                     headRowF, tLen, colTailFade, true);
                                }
                            }
                        }
                    }
                }
            } else if (mode == 7) {
                // =============================================================
                // MODE 7: TERMINAL (T1: ASCII Print-In Open + ASCII Buffer Clear Close)
                // =============================================================
                rt->SetTransform(D2D1::Matrix3x2F::Identity());

                if (!isClosing) {
                    // T1 OPEN: `$ open █` pill -> glowing emerald cursor prints color ASCII matrix
                    // left-to-right, top-to-bottom -> smooth crossfade into crisp native full-res window!
                    if (lastFrame) {
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else {
                        const int totalCells   = std::max(1, asciiCols * asciiRows);
                        const float printT     = std::clamp((rawP - 0.07f) / 0.56f, 0.0f, 1.0f);
                        const float printSm    = printT * printT * (3.0f - 2.0f * printT);
                        const int printedCells = std::clamp((int)roundf(printSm * (float)totalCells), 0, totalCells);
                        const int curRow       = printedCells / asciiCols;
                        const int curCol       = printedCells % asciiCols;
                        const float morphT     = std::clamp((rawP - 0.58f) / 0.39f, 0.0f, 1.0f);
                        const float morphSm    = morphT * morphT * (3.0f - 2.0f * morphT);

                        if (asciiBmp && printedCells > 0) {
                            const float cutYFull = oy + (float)curRow * asciiCellH;
                            const float cutXPart = ox + (float)curCol * asciiCellW;
                            const float rowY1    = fminf(oy + origH, cutYFull + asciiCellH);

                            auto drawPrintedRegion = [&]() {
                                if (morphSm < 0.995f) {
                                    rt->DrawBitmap(asciiBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH),
                                                   1.0f - morphSm,
                                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                }
                                if (morphSm > 0.005f) {
                                    rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH),
                                                   morphSm,
                                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                }
                            };

                            if (curRow > 0) {
                                MacGeniePushClip(rt, D2D1::RectF(ox, oy, ox + origW, cutYFull),
                                                 D2D1_ANTIALIAS_MODE_ALIASED);
                                drawPrintedRegion();
                                rt->PopAxisAlignedClip();
                            }
                            if (curCol > 0 && curRow < asciiRows) {
                                MacGeniePushClip(rt, D2D1::RectF(ox, cutYFull, cutXPart, rowY1),
                                                 D2D1_ANTIALIAS_MODE_ALIASED);
                                drawPrintedRegion();
                                rt->PopAxisAlignedClip();
                            }

                            // Glowing emerald print cursor & trailing phosphor wake racing forward
                            if (printT > 0.005f && printT < 0.995f && curRow < asciiRows && dynBrush) {
                                float wakeW = fminf(asciiCellW * 5.0f, cutXPart - ox);
                                if (wakeW > 1.0f) {
                                    dynBrush->SetColor(D2D1::ColorF(0.12f, 1.0f, 0.56f, 0.16f * inten));
                                    rt->FillRectangle(D2D1::RectF(cutXPart - wakeW, cutYFull, cutXPart, rowY1), dynBrush);
                                }
                                dynBrush->SetColor(D2D1::ColorF(0.12f, 1.0f, 0.56f, 0.36f * inten));
                                rt->FillRoundedRectangle(D2D1::RoundedRect(
                                    D2D1::RectF(cutXPart - 5.0f * dpiScale, cutYFull - 4.0f * dpiScale,
                                                cutXPart + asciiCellW + 5.0f * dpiScale, rowY1 + 4.0f * dpiScale),
                                    4.0f * dpiScale, 4.0f * dpiScale), dynBrush);
                                dynBrush->SetColor(D2D1::ColorF(0.55f, 1.0f, 0.76f, 0.98f));
                                rt->FillRoundedRectangle(D2D1::RoundedRect(
                                    D2D1::RectF(cutXPart, cutYFull + 1.0f, cutXPart + asciiCellW, rowY1 - 1.0f),
                                    2.0f * dpiScale, 2.0f * dpiScale), dynBrush);
                            }
                        }

                        // Sleek `$ open █` prompt pill at top-left as buffer begins printing
                        if (rawP < 0.36f && dynBrush) {
                            float pillIn  = std::clamp(rawP / 0.07f, 0.0f, 1.0f);
                            float pillOut = std::clamp(1.0f - (rawP - 0.22f) / 0.14f, 0.0f, 1.0f);
                            float pAlpha  = pillIn * pillOut;
                            if (pAlpha > 0.01f) {
                                float pillW = 128.0f * dpiScale;
                                float pillH = 34.0f * dpiScale;
                                float px = ox + 8.0f * dpiScale;
                                float py = oy + 8.0f * dpiScale;
                                float scPill = 0.92f + 0.08f * pillIn;
                                rt->SetTransform(D2D1::Matrix3x2F::Scale(scPill, scPill,
                                                                         D2D1::Point2F(px + pillW * 0.5f, py + pillH * 0.5f)));
                                dynBrush->SetColor(D2D1::ColorF(0.12f, 1.0f, 0.56f, 0.22f * pAlpha * inten));
                                rt->FillRoundedRectangle(D2D1::RoundedRect(
                                    D2D1::RectF(px - 6.0f * dpiScale, py - 6.0f * dpiScale,
                                                px + pillW + 6.0f * dpiScale, py + pillH + 6.0f * dpiScale),
                                    13.0f * dpiScale, 13.0f * dpiScale), dynBrush);
                                D2D1_ROUNDED_RECT pillRR = D2D1::RoundedRect(
                                    D2D1::RectF(px, py, px + pillW, py + pillH), 9.0f * dpiScale, 9.0f * dpiScale);
                                dynBrush->SetColor(D2D1::ColorF(0.035f, 0.062f, 0.088f, 0.95f * pAlpha));
                                rt->FillRoundedRectangle(pillRR, dynBrush);
                                dynBrush->SetColor(D2D1::ColorF(0.16f, 0.96f, 0.58f, 0.72f * pAlpha));
                                rt->DrawRoundedRectangle(pillRR, dynBrush, 1.25f * dpiScale);

                                if (tfMonoBold) {
                                    static constexpr wchar_t kOpn[] = L"open";
                                    int typed = std::clamp((int)roundf(std::clamp(rawP / 0.14f, 0.0f, 1.0f) * 4.0f), 0, 4);
                                    dynBrush->SetColor(D2D1::ColorF(0.16f, 0.98f, 0.58f, pAlpha));
                                    MacGenieDrawText(rt, L"$", 1, tfMonoBold,
                                                     D2D1::RectF(px + 13.0f * dpiScale, py, px + 32.0f * dpiScale, py + pillH), dynBrush);
                                    if (typed > 0) {
                                        dynBrush->SetColor(D2D1::ColorF(0.94f, 0.98f, 1.0f, pAlpha));
                                        MacGenieDrawText(rt, kOpn, (UINT32)typed, tfMonoBold,
                                                         D2D1::RectF(px + 29.0f * dpiScale, py, px + pillW - 10.0f * dpiScale, py + pillH), dynBrush);
                                    }
                                    if ((((int)(rawP * 18.0f)) & 1) == 0 || rawP > 0.14f) {
                                        float curX = px + 31.0f * dpiScale + (float)typed * 9.0f * dpiScale;
                                        dynBrush->SetColor(D2D1::ColorF(0.45f, 1.0f, 0.72f, pAlpha));
                                        rt->FillRoundedRectangle(D2D1::RoundedRect(
                                            D2D1::RectF(curX, py + 8.5f * dpiScale, curX + 8.5f * dpiScale, py + pillH - 8.5f * dpiScale),
                                            2.0f * dpiScale, 2.0f * dpiScale), dynBrush);
                                    }
                                }
                                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                            }
                        }
                    }
                } else if (!lastFrame) {
                    // CLOSE: ASCII BUFFER CLEAR (Native Full-Res DirectWrite!)
                    const int totalCells = std::max(1, asciiCols * asciiRows);
                    const float morphT   = std::clamp(rawP / 0.26f, 0.0f, 1.0f);
                    const float morphSm  = morphT * morphT * (3.0f - 2.0f * morphT);
                    const float clearT   = std::clamp((rawP - 0.24f) / 0.56f, 0.0f, 1.0f);
                    const float clearSm  = clearT * clearT * (3.0f - 2.0f * clearT);
                    const int remainCells = std::clamp((int)roundf((1.0f - clearSm) * (float)totalCells), 0, totalCells);
                    const int curRow = remainCells / asciiCols;
                    const int curCol = remainCells % asciiCols;
                    const float endFade = std::clamp(1.0f - (rawP - 0.84f) / 0.16f, 0.0f, 1.0f);

                    if (asciiBmp && remainCells > 0) {
                        const float cutYFull = oy + (float)curRow * asciiCellH;
                        const float cutXPart = ox + (float)curCol * asciiCellW;
                        const float rowY1    = fminf(oy + origH, cutYFull + asciiCellH);

                        auto drawAsciiRegion = [&]() {
                            if (morphSm < 0.995f) {
                                rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH),
                                               (1.0f - morphSm) * endFade,
                                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                            }
                            if (morphSm > 0.01f) {
                                rt->DrawBitmap(asciiBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH),
                                               morphSm * endFade,
                                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                            }
                        };

                        if (curRow > 0) {
                            MacGeniePushClip(rt, D2D1::RectF(ox, oy, ox + origW, cutYFull),
                                             D2D1_ANTIALIAS_MODE_ALIASED);
                            drawAsciiRegion();
                            rt->PopAxisAlignedClip();
                        }
                        if (curCol > 0 && curRow < asciiRows) {
                            MacGeniePushClip(rt, D2D1::RectF(ox, cutYFull, cutXPart, rowY1),
                                             D2D1_ANTIALIAS_MODE_ALIASED);
                            drawAsciiRegion();
                            rt->PopAxisAlignedClip();
                        }

                        if (clearT > 0.005f && clearT < 0.995f && curRow < asciiRows && dynBrush) {
                            float wakeW = fminf(asciiCellW * 5.0f, (ox + origW) - cutXPart);
                            if (wakeW > 1.0f) {
                                dynBrush->SetColor(D2D1::ColorF(0.12f, 1.0f, 0.56f, 0.16f * inten * endFade));
                                rt->FillRectangle(D2D1::RectF(cutXPart, cutYFull, cutXPart + wakeW, rowY1), dynBrush);
                            }
                            dynBrush->SetColor(D2D1::ColorF(0.12f, 1.0f, 0.56f, 0.36f * inten * endFade));
                            rt->FillRoundedRectangle(D2D1::RoundedRect(
                                D2D1::RectF(cutXPart - 5.0f * dpiScale, cutYFull - 4.0f * dpiScale,
                                            cutXPart + asciiCellW + 5.0f * dpiScale, rowY1 + 4.0f * dpiScale),
                                4.0f * dpiScale, 4.0f * dpiScale), dynBrush);
                            dynBrush->SetColor(D2D1::ColorF(0.55f, 1.0f, 0.76f, 0.98f * endFade));
                            rt->FillRoundedRectangle(D2D1::RoundedRect(
                                D2D1::RectF(cutXPart, cutYFull + 1.0f, cutXPart + asciiCellW, rowY1 - 1.0f),
                                2.0f * dpiScale, 2.0f * dpiScale), dynBrush);
                        }
                    }

                    if (rawP > 0.60f && endFade > 0.01f && dynBrush) {
                        float promptIn = std::clamp((rawP - 0.60f) / 0.14f, 0.0f, 1.0f);
                        float pAlpha = promptIn * endFade;
                        float pillW = 136.0f * dpiScale;
                        float pillH = 34.0f * dpiScale;
                        float px = ox + 8.0f * dpiScale;
                        float py = oy + 8.0f * dpiScale;
                        float scaleEnd = (rawP > 0.84f) ? (1.0f - (1.0f - endFade) * 0.14f) : 1.0f;
                        rt->SetTransform(D2D1::Matrix3x2F::Scale(scaleEnd, scaleEnd,
                                                                 D2D1::Point2F(px + pillW * 0.5f, py + pillH * 0.5f)));
                        dynBrush->SetColor(D2D1::ColorF(0.12f, 1.0f, 0.56f, 0.22f * pAlpha * inten));
                        rt->FillRoundedRectangle(D2D1::RoundedRect(
                            D2D1::RectF(px - 6.0f * dpiScale, py - 6.0f * dpiScale,
                                        px + pillW + 6.0f * dpiScale, py + pillH + 6.0f * dpiScale),
                            13.0f * dpiScale, 13.0f * dpiScale), dynBrush);
                        D2D1_ROUNDED_RECT pillRR = D2D1::RoundedRect(
                            D2D1::RectF(px, py, px + pillW, py + pillH), 9.0f * dpiScale, 9.0f * dpiScale);
                        dynBrush->SetColor(D2D1::ColorF(0.035f, 0.062f, 0.088f, 0.95f * pAlpha));
                        rt->FillRoundedRectangle(pillRR, dynBrush);
                        dynBrush->SetColor(D2D1::ColorF(0.16f, 0.96f, 0.58f, 0.72f * pAlpha));
                        rt->DrawRoundedRectangle(pillRR, dynBrush, 1.25f * dpiScale);

                        if (tfMonoBold) {
                            static constexpr wchar_t kClr[] = L"clear";
                            int typed = std::clamp((int)roundf(std::clamp((rawP - 0.60f) / 0.18f, 0.0f, 1.0f) * 5.0f), 0, 5);
                            dynBrush->SetColor(D2D1::ColorF(0.16f, 0.98f, 0.58f, pAlpha));
                            MacGenieDrawText(rt, L"$", 1, tfMonoBold,
                                             D2D1::RectF(px + 13.0f * dpiScale, py, px + 32.0f * dpiScale, py + pillH), dynBrush);
                            if (typed > 0) {
                                dynBrush->SetColor(D2D1::ColorF(0.94f, 0.98f, 1.0f, pAlpha));
                                MacGenieDrawText(rt, kClr, (UINT32)typed, tfMonoBold,
                                                 D2D1::RectF(px + 29.0f * dpiScale, py, px + pillW - 10.0f * dpiScale, py + pillH), dynBrush);
                            }
                            if ((((int)(rawP * 18.0f)) & 1) == 0 || rawP > 0.78f) {
                                float curX = px + 31.0f * dpiScale + (float)typed * 9.0f * dpiScale;
                                dynBrush->SetColor(D2D1::ColorF(0.45f, 1.0f, 0.72f, pAlpha));
                                rt->FillRoundedRectangle(D2D1::RoundedRect(
                                    D2D1::RectF(curX, py + 8.5f * dpiScale, curX + 8.5f * dpiScale, py + pillH - 8.5f * dpiScale),
                                    2.0f * dpiScale, 2.0f * dpiScale), dynBrush);
                            }
                        }
                        rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    }
                }
            } else if (mode == 8) {
                // =============================================================
                // MODE 8: ANIME — KATANA SLASH (IAIDO) (A1)
                // Diagonal GPU polygon split + 2-frame Sakuga B&W impact + blade flash + speedlines!
                // =============================================================
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                const float cutYLeft  = oy + origH * 0.76f;
                const float cutYRight = oy + origH * 0.22f;
                const float sdx = origW;
                const float sdy = cutYRight - cutYLeft;
                const float sLen = fmaxf(1.0f, sqrtf(sdx * sdx + sdy * sdy));
                const float ux = sdx / sLen;
                const float uy = sdy / sLen;
                const float nx = -uy;  // normal pointing down-right
                const float ny = ux;

                auto drawSlashHalf = [&](ID2D1PathGeometry* mask, ID2D1Bitmap* bmp,
                                         float tx, float ty, float rotDeg, float sc, float alpha) {
                    if (!mask || !bmp || alpha <= 0.005f) return;
                    D2D1::Matrix3x2F mat =
                        D2D1::Matrix3x2F::Translation(-cx, -cy) *
                        D2D1::Matrix3x2F::Scale(sc, sc) *
                        D2D1::Matrix3x2F::Rotation(rotDeg) *
                        D2D1::Matrix3x2F::Translation(cx + tx, cy + ty);
                    rt->SetTransform(mat);
                    D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters();
                    lp.geometricMask = mask;
                    lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                    lp.opacity = alpha;
                    rt->PushLayer(&lp, nullptr);
                    rt->DrawBitmap(bmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    rt->PopLayer();
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                };

                auto drawKatanaFlash = [&](float bladeP, float flashAlpha, bool flipSparks) {
                    if (flashAlpha <= 0.01f || !dynBrush || !whiteBrush) return;
                    const float p0x = ox - 28.0f * dpiScale;
                    const float p0y = cutYLeft - uy * 28.0f * dpiScale;
                    const float p1x = ox + origW + 28.0f * dpiScale;
                    const float p1y = cutYRight + uy * 28.0f * dpiScale;
                    float headT = std::clamp(bladeP * 1.25f, 0.0f, 1.0f);
                    float tailT = std::clamp((bladeP - 0.16f) * 1.18f, 0.0f, 1.0f);
                    D2D1_POINT_2F a = D2D1::Point2F(p0x + (p1x - p0x) * tailT, p0y + (p1y - p0y) * tailT);
                    D2D1_POINT_2F b = D2D1::Point2F(p0x + (p1x - p0x) * headT, p0y + (p1y - p0y) * headT);

                    // Outer electric cyan/steel aura
                    dynBrush->SetColor(D2D1::ColorF(0.28f, 0.90f, 1.0f, 0.34f * flashAlpha * intenGain));
                    rt->DrawLine(a, b, dynBrush, 18.0f * dpiScale * flashAlpha);
                    // Crimson anime energy edge
                    dynBrush->SetColor(D2D1::ColorF(1.0f, 0.22f, 0.38f, 0.42f * flashAlpha * intenGain));
                    rt->DrawLine(D2D1::Point2F(a.x + nx * 2.5f * dpiScale, a.y + ny * 2.5f * dpiScale),
                                 D2D1::Point2F(b.x + nx * 2.5f * dpiScale, b.y + ny * 2.5f * dpiScale),
                                 dynBrush, 6.5f * dpiScale * flashAlpha);
                    // Blinding pure-white katana core
                    whiteBrush->SetOpacity(0.98f * flashAlpha);
                    rt->DrawLine(a, b, whiteBrush, 3.6f * dpiScale * flashAlpha);

                    // Sharp anime ink/spark bursts flying off the cut line
                    for (int k = 0; k < 14; ++k) {
                        float u = MacGenieHash01((uint32_t)k, 17u, baseSeed);
                        float side = (k & 1) ? 1.0f : -1.0f;
                        if (flipSparks) side = -side;
                        float px = p0x + (p1x - p0x) * (0.12f + 0.76f * u);
                        float py = p0y + (p1y - p0y) * (0.12f + 0.76f * u);
                        float dist = (10.0f + 54.0f * MacGenieHash01((uint32_t)k, 31u, baseSeed)) * dpiScale * bladeP * intenGain;
                        float len = (12.0f + 26.0f * MacGenieHash01((uint32_t)k, 43u, baseSeed)) * dpiScale;
                        float sx0 = px + (ux * 0.45f + nx * side * 0.85f) * dist;
                        float sy0 = py + (uy * 0.45f + ny * side * 0.85f) * dist;
                        float sx1 = sx0 + (ux * 0.65f + nx * side * 0.75f) * len;
                        float sy1 = sy0 + (uy * 0.65f + ny * side * 0.75f) * len;
                        dynBrush->SetColor((k % 3 == 0)
                            ? D2D1::ColorF(1.0f, 0.28f, 0.42f, 0.88f * flashAlpha)
                            : D2D1::ColorF(0.95f, 0.99f, 1.0f, 0.92f * flashAlpha));
                        rt->DrawLine(D2D1::Point2F(sx0, sy0), D2D1::Point2F(sx1, sy1), dynBrush, 2.0f * dpiScale);
                    }
                };

                auto drawSpeedlines = [&](float lineAlpha) {
                    if (lineAlpha <= 0.01f || !dynBrush) return;
                    for (int i = 0; i < 18; ++i) {
                        float h1 = MacGenieHash01((uint32_t)i, 73u, baseSeed);
                        float h2 = MacGenieHash01((uint32_t)i, 91u, baseSeed);
                        float spread = (h1 - 0.5f) * fmaxf(origW, origH) * 0.92f;
                        float baseX = cx + nx * spread;
                        float baseY = cy + ny * spread;
                        float halfL = (origW * (0.28f + 0.34f * h2));
                        D2D1_POINT_2F pA = D2D1::Point2F(baseX - ux * halfL, baseY - uy * halfL);
                        D2D1_POINT_2F pB = D2D1::Point2F(baseX + ux * halfL, baseY + uy * halfL);
                        dynBrush->SetColor((i & 1)
                            ? D2D1::ColorF(0.96f, 0.99f, 1.0f, 0.38f * lineAlpha * intenGain)
                            : D2D1::ColorF(0.18f, 0.84f, 1.0f, 0.28f * lineAlpha * intenGain));
                        rt->DrawLine(pA, pB, dynBrush, (1.2f + 1.4f * h2) * dpiScale);
                    }
                };

                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                if (!isClosing) {
                    // A1 OPEN: Two diagonal halves streak together -> 2-frame Sakuga B&W impact flash -> locks crisp!
                    if (lastFrame) {
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else if (rawP < 0.54f) {
                        float joinT = std::clamp(rawP / 0.54f, 0.0f, 1.0f);
                        // Fast ease-in-out snap together
                        float rem = 1.0f - (1.0f - powf(1.0f - joinT, 2.8f));
                        float slideDist = rem * fminf(origW, origH) * 0.28f * intenGain;
                        float gapDist   = rem * 22.0f * dpiScale * intenGain;
                        float rot       = rem * 5.2f * intenGain;
                        float sc        = 0.93f + 0.07f * (1.0f - rem);
                        float alpha     = std::clamp(joinT * 2.6f, 0.0f, 1.0f);

                        drawSpeedlines(sinf(joinT * kPi) * 0.85f);
                        drawSlashHalf(slashHalfA, snapshotBmp,
                                      -ux * slideDist - nx * gapDist, -uy * slideDist - ny * gapDist,
                                      -rot, sc, alpha);
                        drawSlashHalf(slashHalfB, snapshotBmp,
                                      +ux * slideDist + nx * gapDist, +uy * slideDist + ny * gapDist,
                                      +rot, sc, alpha);
                        if (joinT > 0.65f) {
                            float preFlash = (joinT - 0.65f) / 0.35f;
                            drawKatanaFlash(preFlash, preFlash * 0.75f, false);
                        }
                    } else if (rawP < 0.68f) {
                        // Crisp 2-frame Sakuga B&W impact lock!
                        float impT = (rawP - 0.54f) / 0.14f;
                        float punch = 1.0f + 0.024f * sinf(impT * kPi) * intenGain;
                        rt->SetTransform(D2D1::Matrix3x2F::Scale(punch, punch, D2D1::Point2F(cx, cy)));
                        ID2D1Bitmap* impBmp = (sakugaBmp && impT < 0.62f) ? sakugaBmp : snapshotBmp;
                        rt->DrawBitmap(impBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        rt->SetTransform(D2D1::Matrix3x2F::Identity());
                        drawSpeedlines((1.0f - impT) * 1.15f);
                        drawKatanaFlash(0.45f + impT * 0.55f, 1.0f - impT * 0.35f, false);
                    } else {
                        // Crisp settle with subtle micro-recoil and fading katana glint
                        float setT = std::clamp((rawP - 0.68f) / 0.32f, 0.0f, 1.0f);
                        float setSm = 1.0f - powf(1.0f - setT, 3.0f);
                        float sc = 1.0f + 0.014f * (1.0f - setSm) * intenGain;
                        rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(cx, cy)));
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        rt->SetTransform(D2D1::Matrix3x2F::Identity());
                        if (setT < 0.55f) {
                            drawKatanaFlash(1.0f, (1.0f - setT / 0.55f) * 0.55f, false);
                        }
                    }
                } else if (!lastFrame) {
                    // A1 CLOSE: Blinding Iaido slash -> 2-frame Sakuga B&W impact -> diagonal halves shear apart!
                    if (rawP < 0.24f) {
                        float cutT = rawP / 0.24f;
                        bool sakugaBeat = (cutT >= 0.38f && cutT <= 0.86f);
                        float shake = sakugaBeat ? ((sinf(rawP * 180.0f) * 3.5f) * dpiScale * intenGain) : 0.0f;
                        rt->SetTransform(D2D1::Matrix3x2F::Translation(shake, -shake * 0.6f));
                        ID2D1Bitmap* drawB = (sakugaBeat && sakugaBmp) ? sakugaBmp : snapshotBmp;
                        rt->DrawBitmap(drawB, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        rt->SetTransform(D2D1::Matrix3x2F::Identity());
                        if (sakugaBeat) drawSpeedlines(1.0f);
                        drawKatanaFlash(std::clamp(cutT * 1.15f, 0.0f, 1.0f), 1.0f, true);
                    } else {
                        float sepT = std::clamp((rawP - 0.24f) / 0.76f, 0.0f, 1.0f);
                        float sepEase = sepT * sepT * (2.2f - 1.2f * sepT);
                        float slideDist = sepEase * fminf(origW, origH) * 0.34f * intenGain;
                        float gapDist   = sepEase * 28.0f * dpiScale * intenGain;
                        float rot       = sepEase * 6.5f * intenGain;
                        float sc        = 1.0f - sepEase * 0.08f;
                        float alpha     = std::clamp(1.0f - powf(sepT, 1.65f), 0.0f, 1.0f);

                        drawSpeedlines((1.0f - sepT) * 0.72f);
                        drawSlashHalf(slashHalfA, snapshotBmp,
                                      +ux * slideDist - nx * gapDist, +uy * slideDist - ny * gapDist,
                                      -rot, sc, alpha);
                        drawSlashHalf(slashHalfB, snapshotBmp,
                                      -ux * slideDist + nx * gapDist, -uy * slideDist + ny * gapDist,
                                      +rot, sc, alpha);

                        if (sepT < 0.38f) {
                            float fOut = 1.0f - sepT / 0.38f;
                            drawKatanaFlash(1.0f, fOut * 0.78f, true);
                        }
                    }
                }
            } else if (mode == 9) {
                // =============================================================
                // MODE 9: MULTIVERSE — DIMENSIONAL SLICE TEAR
                // Razor-crisp native window + stepped "on-twos" horizontal slice tears +
                // clean Sobel-edge Cyan/Magenta ghosts + exterior comic glitch accents!
                // =============================================================
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                constexpr float kBeats = 12.0f;
                const int beatIdx = (int)floorf(rawP * kBeats);
                const float stepP = std::clamp((float)beatIdx / kBeats, 0.0f, 1.0f);
                const uint32_t beatSeed = baseSeed + (uint32_t)beatIdx * 137u;

                auto drawExteriorAccents = [&](float accAlpha, float spreadAmt) {
                    if (accAlpha <= 0.01f || !dynBrush) return;
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    for (int k = 0; k < 6; ++k) {
                        float yNorm = MacGenieHash01((uint32_t)k, 17u, beatSeed);
                        float barY  = oy + yNorm * origH;
                        float barH  = (2.0f + 4.5f * MacGenieHash01((uint32_t)k, 29u, beatSeed)) * dpiScale;
                        float barW  = (24.0f + 78.0f * MacGenieHash01((uint32_t)k, 41u, beatSeed)) * dpiScale * intenGain;
                        bool onLeft = (MacGenieHash01((uint32_t)k, 53u, beatSeed) > 0.5f);
                        float barX  = onLeft ? (ox - barW * 0.65f - spreadAmt * 0.4f)
                                             : (ox + origW - barW * 0.35f + spreadAmt * 0.4f);
                        if (k % 3 == 0) dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.88f * accAlpha));
                        else if (k % 3 == 1) dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.88f * accAlpha));
                        else dynBrush->SetColor(D2D1::ColorF(1.0f, 0.92f, 0.16f, 0.86f * accAlpha));
                        rt->FillRectangle(D2D1::RectF(barX, barY, barX + barW, barY + barH), dynBrush);
                    }
                    for (int k = 0; k < 8; ++k) {
                        float ang = ((float)k / 8.0f) * kTwoPi + 0.35f + (MacGenieHash01((uint32_t)k, 71u, beatSeed) - 0.5f) * 0.35f;
                        float ca = cosf(ang), sa = sinf(ang);
                        float ex = cx + ca * (origW * 0.52f + 6.0f * dpiScale);
                        float ey = cy + sa * (origH * 0.52f + 6.0f * dpiScale);
                        float len = (14.0f + 24.0f * MacGenieHash01((uint32_t)k, 83u, beatSeed)) * dpiScale * intenGain;
                        D2D1_POINT_2F p0 = D2D1::Point2F(ex, ey);
                        D2D1_POINT_2F p1 = D2D1::Point2F(ex + ca * len, ey + sa * len);
                        if (k & 1) dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.86f * accAlpha));
                        else dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.86f * accAlpha));
                        rt->DrawLine(p0, p1, dynBrush, 2.6f * dpiScale);
                    }
                };

                auto drawGlitchTearWindow = [&](float baseAlpha, float tearPx, float ghostOff, float baseScale, float tiltDeg) {
                    if (baseAlpha <= 0.01f) return;

                    if (cyanBmp && ghostOff > 1.0f) {
                        rt->SetTransform(D2D1::Matrix3x2F::Translation(-cx, -cy) *
                                         D2D1::Matrix3x2F::Scale(baseScale, baseScale) *
                                         D2D1::Matrix3x2F::Rotation(-tiltDeg * 0.55f) *
                                         D2D1::Matrix3x2F::Translation(cx - ghostOff, cy - ghostOff * 0.24f));
                        rt->DrawBitmap(cyanBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 0.78f * baseAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }
                    if (magBmp && ghostOff > 1.0f) {
                        rt->SetTransform(D2D1::Matrix3x2F::Translation(-cx, -cy) *
                                         D2D1::Matrix3x2F::Scale(baseScale, baseScale) *
                                         D2D1::Matrix3x2F::Rotation(+tiltDeg * 0.55f) *
                                         D2D1::Matrix3x2F::Translation(cx + ghostOff, cy + ghostOff * 0.24f));
                        rt->DrawBitmap(magBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 0.78f * baseAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }

                    constexpr int kSlices = 8;
                    static constexpr float kBandCuts[kSlices + 1] = {
                        0.0f, 0.11f, 0.26f, 0.37f, 0.52f, 0.63f, 0.78f, 0.90f, 1.0f
                    };
                    for (int s = 0; s < kSlices; ++s) {
                        float sy0 = oy + origH * kBandCuts[s];
                        float sy1 = (s == kSlices - 1) ? (oy + origH) : (oy + origH * kBandCuts[s + 1] + 0.5f);
                        float hR  = MacGenieHash01((uint32_t)s, 47u, beatSeed);
                        float hOn = MacGenieHash01((uint32_t)s, 61u, beatSeed);
                        float dir = (hR > 0.5f) ? 1.0f : -1.0f;
                        float kick = (hOn > 0.42f)
                            ? (dir * tearPx * (0.45f + 0.95f * hR))
                            : (dir * tearPx * 0.08f);

                        D2D1::Matrix3x2F mat =
                            D2D1::Matrix3x2F::Translation(-cx, -cy) *
                            D2D1::Matrix3x2F::Scale(baseScale, baseScale) *
                            D2D1::Matrix3x2F::Rotation(tiltDeg) *
                            D2D1::Matrix3x2F::Translation(cx + kick, cy);
                        rt->SetTransform(mat);
                        MacGeniePushClip(rt, D2D1::RectF(ox - 4.0f, sy0, ox + origW + 4.0f, sy1),
                                         D2D1_ANTIALIAS_MODE_ALIASED);
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), baseAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        if (dynBrush && hOn > 0.62f && fabsf(kick) > 5.0f * dpiScale) {
                            dynBrush->SetColor((s & 1)
                                ? D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.72f * baseAlpha)
                                : D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.72f * baseAlpha));
                            rt->FillRectangle(D2D1::RectF(ox, sy0, ox + origW, sy0 + 1.6f * dpiScale), dynBrush);
                        }
                        rt->PopAxisAlignedClip();
                    }
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                };

                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                if (!isClosing) {
                    if (lastFrame) {
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else if (rawP >= 0.84f) {
                        float endT = (rawP - 0.84f) / 0.16f;
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        if (endT < 0.48f && dynBrush) {
                            float rimA = 1.0f - endT / 0.48f;
                            float offR = (2.5f * rimA) * dpiScale;
                            dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.62f * rimA));
                            rt->DrawRectangle(D2D1::RectF(ox - offR, oy, ox + origW - offR, oy + origH),
                                              dynBrush, 1.8f * dpiScale);
                            dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.62f * rimA));
                            rt->DrawRectangle(D2D1::RectF(ox + offR, oy, ox + origW + offR, oy + origH),
                                              dynBrush, 1.8f * dpiScale);
                        }
                    } else {
                        float openStep  = std::clamp(stepP / 0.84f, 0.0f, 1.0f);
                        float rem       = 1.0f - openStep;
                        float ghostOff  = (4.0f + 34.0f * rem * rem) * dpiScale * intenGain;
                        float tearPx    = (3.0f + 38.0f * rem) * dpiScale * intenGain;
                        float sc        = 0.90f + 0.10f * openStep + ((beatIdx % 3 == 1) ? 0.018f * rem : 0.0f);
                        float tilt      = (MacGenieHash01(3u, 37u, beatSeed) - 0.5f) * 3.6f * rem * intenGain;
                        float baseAlpha = std::clamp(openStep * 2.4f + 0.28f, 0.0f, 1.0f);

                        drawGlitchTearWindow(baseAlpha, tearPx, ghostOff, sc, tilt);
                        if (beatIdx == 1 || beatIdx == 3 || beatIdx == 6 || beatIdx == 8) {
                            drawExteriorAccents(0.92f * rem + 0.18f, ghostOff);
                        }
                    }
                } else if (!lastFrame) {
                    float closeStep = stepP;
                    float ghostOff  = (4.0f + 44.0f * closeStep * closeStep) * dpiScale * intenGain;
                    float tearPx    = (3.0f + 46.0f * closeStep) * dpiScale * intenGain;
                    float sc        = 1.0f - closeStep * 0.10f + ((beatIdx % 3 == 0) ? 0.015f : 0.0f);
                    float tilt      = (MacGenieHash01(5u, 41u, beatSeed) - 0.5f) * 4.2f * closeStep * intenGain;
                    float fade      = std::clamp(1.0f - powf(rawP, 2.15f), 0.0f, 1.0f);

                    drawGlitchTearWindow(fade, tearPx, ghostOff, sc, tilt);
                    if (beatIdx == 1 || beatIdx == 4 || beatIdx == 6 || beatIdx == 9) {
                        drawExteriorAccents(fade, ghostOff);
                    }
                }
            } else if (mode == 12) {
                // =============================================================
                // MODE 12: RIFT — BLOCK TEARS & INK WIREFRAME FLASH (SV3)
                // Block Tears & Ink Wireframe Flash:
                // Stepped "on-twos" comic cadence + 2D rectangular block tears leaving
                // hollow chromatic voids + high-contrast Ink Wireframe Flash beats +
                // clean Sobel Cyan/Magenta edge ghosts!
                // =============================================================
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                constexpr float kBeats = 12.0f;
                const int beatIdx = (int)floorf(rawP * kBeats);
                const float stepP = std::clamp((float)beatIdx / kBeats, 0.0f, 1.0f);
                const uint32_t beatSeed = baseSeed + (uint32_t)beatIdx * 137u;

                // Exterior-only comic glitch bars & sharp corner ticks (never overlapping interior UI)
                auto drawExteriorAccents = [&](float accAlpha, float spreadAmt) {
                    if (accAlpha <= 0.01f || !dynBrush) return;
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    for (int k = 0; k < 6; ++k) {
                        float yNorm = MacGenieHash01((uint32_t)k, 17u, beatSeed);
                        float barY  = oy + yNorm * origH;
                        float barH  = (2.2f + 5.0f * MacGenieHash01((uint32_t)k, 29u, beatSeed)) * dpiScale;
                        float barW  = (22.0f + 72.0f * MacGenieHash01((uint32_t)k, 41u, beatSeed)) * dpiScale * intenGain;
                        bool onLeft = (MacGenieHash01((uint32_t)k, 53u, beatSeed) > 0.5f);
                        float barX  = onLeft ? (ox - barW * 0.72f - spreadAmt * 0.35f)
                                             : (ox + origW - barW * 0.28f + spreadAmt * 0.35f);
                        if (k % 3 == 0) dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.90f * accAlpha));
                        else if (k % 3 == 1) dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.90f * accAlpha));
                        else dynBrush->SetColor(D2D1::ColorF(1.0f, 0.92f, 0.16f, 0.88f * accAlpha));
                        rt->FillRectangle(D2D1::RectF(barX, barY, barX + barW, barY + barH), dynBrush);
                    }
                    for (int k = 0; k < 8; ++k) {
                        float ang = ((float)k / 8.0f) * kTwoPi + 0.32f + (MacGenieHash01((uint32_t)k, 71u, beatSeed) - 0.5f) * 0.32f;
                        float ca = cosf(ang), sa = sinf(ang);
                        float ex = cx + ca * (origW * 0.525f + 6.0f * dpiScale);
                        float ey = cy + sa * (origH * 0.525f + 6.0f * dpiScale);
                        float len = (14.0f + 26.0f * MacGenieHash01((uint32_t)k, 83u, beatSeed)) * dpiScale * intenGain;
                        D2D1_POINT_2F p0 = D2D1::Point2F(ex, ey);
                        D2D1_POINT_2F p1 = D2D1::Point2F(ex + ca * len, ey + sa * len);
                        if (k & 1) dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.88f * accAlpha));
                        else dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.88f * accAlpha));
                        rt->DrawLine(p0, p1, dynBrush, 2.6f * dpiScale);
                    }
                };

                // SV3 Core Renderer: Sobel Cyan/Magenta Ghosts + Ink Wireframe Flash + 2D Rectangular Block Tears
                auto drawMultiverseBlockTear = [&](float baseAlpha, float tearPx, float ghostOff,
                                                   float baseScale, float tiltDeg, bool wireframeBeat,
                                                   float voidStrength) {
                    if (baseAlpha <= 0.01f) return;

                    ID2D1Bitmap* mainBmp = (wireframeBeat && inkWireBmp) ? inkWireBmp : snapshotBmp;
                    ID2D1Bitmap* altBmp  = (wireframeBeat || !inkWireBmp) ? snapshotBmp : inkWireBmp;

                    // 1. Clean Sobel-edge Cyan (#00F0FF) & Hot-Magenta (#FF1A6B) chromatic ghost plates
                    if (cyanBmp && ghostOff > 1.0f) {
                        rt->SetTransform(D2D1::Matrix3x2F::Translation(-cx, -cy) *
                                         D2D1::Matrix3x2F::Scale(baseScale, baseScale) *
                                         D2D1::Matrix3x2F::Rotation(-tiltDeg * 0.65f) *
                                         D2D1::Matrix3x2F::Translation(cx - ghostOff, cy - ghostOff * 0.28f));
                        rt->DrawBitmap(cyanBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 0.82f * baseAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }
                    if (magBmp && ghostOff > 1.0f) {
                        rt->SetTransform(D2D1::Matrix3x2F::Translation(-cx, -cy) *
                                         D2D1::Matrix3x2F::Scale(baseScale, baseScale) *
                                         D2D1::Matrix3x2F::Rotation(+tiltDeg * 0.65f) *
                                         D2D1::Matrix3x2F::Translation(cx + ghostOff, cy + ghostOff * 0.28f));
                        rt->DrawBitmap(magBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 0.82f * baseAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }

                    // 2. Main window base (with subtle 3-band fault shift so the silhouette feels fractured)
                    D2D1::Matrix3x2F baseMat =
                        D2D1::Matrix3x2F::Translation(-cx, -cy) *
                        D2D1::Matrix3x2F::Scale(baseScale, baseScale) *
                        D2D1::Matrix3x2F::Rotation(tiltDeg) *
                        D2D1::Matrix3x2F::Translation(cx, cy);
                    static constexpr float kFaultY[4] = { 0.0f, 0.31f, 0.67f, 1.0f };
                    for (int f = 0; f < 3; ++f) {
                        float fy0 = oy + origH * kFaultY[f];
                        float fy1 = (f == 2) ? (oy + origH) : (oy + origH * kFaultY[f + 1] + 0.5f);
                        float fShift = (MacGenieHash01((uint32_t)f, 31u, beatSeed) - 0.5f) * tearPx * 0.42f;
                        rt->SetTransform(baseMat * D2D1::Matrix3x2F::Translation(fShift, 0.0f));
                        MacGeniePushClip(rt, D2D1::RectF(ox - 4.0f, fy0, ox + origW + 4.0f, fy1),
                                         D2D1_ANTIALIAS_MODE_ALIASED);
                        rt->DrawBitmap(mainBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), baseAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        rt->PopAxisAlignedClip();
                    }

                    // Bold comic ink frame + chromatic border flash on Ink Wireframe beats!
                    if (wireframeBeat && dynBrush) {
                        rt->SetTransform(baseMat);
                        dynBrush->SetColor(D2D1::ColorF(0.04f, 0.05f, 0.08f, 0.94f * baseAlpha));
                        rt->DrawRectangle(D2D1::RectF(ox, oy, ox + origW, oy + origH), dynBrush, 3.0f * dpiScale);
                        float rimOff = 3.5f * dpiScale;
                        dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.72f * baseAlpha));
                        rt->DrawRectangle(D2D1::RectF(ox - rimOff, oy - rimOff * 0.5f, ox + origW - rimOff, oy + origH - rimOff * 0.5f),
                                          dynBrush, 1.5f * dpiScale);
                        dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.72f * baseAlpha));
                        rt->DrawRectangle(D2D1::RectF(ox + rimOff, oy + rimOff * 0.5f, ox + origW + rimOff, oy + origH + rimOff * 0.5f),
                                          dynBrush, 1.5f * dpiScale);
                    }

                    // 3. 2D Rectangular Block Tears (9 blocks ripped out with hollow wireframe voids + displaced chunks!)
                    constexpr int kBlocks = 9;
                    struct TearBlock {
                        float x0, y0, x1, y1;
                        float dx, dy;
                        bool swapToAlt;
                        int accentType;
                    };
                    TearBlock blocks[kBlocks];
                    for (int b = 0; b < kBlocks; ++b) {
                        float hX  = MacGenieHash01((uint32_t)b, 101u, beatSeed);
                        float hY  = MacGenieHash01((uint32_t)b, 113u, beatSeed);
                        float hW  = MacGenieHash01((uint32_t)b, 127u, beatSeed);
                        float hH  = MacGenieHash01((uint32_t)b, 139u, beatSeed);
                        float hDx = MacGenieHash01((uint32_t)b, 149u, beatSeed);
                        float hDy = MacGenieHash01((uint32_t)b, 163u, beatSeed);
                        float hSw = MacGenieHash01((uint32_t)b, 179u, beatSeed);

                        bool wideStrip = (b % 3 == 0);
                        float bw = origW * (wideStrip ? (0.24f + 0.34f * hW) : (0.12f + 0.19f * hW));
                        float bh = origH * (wideStrip ? (0.06f + 0.09f * hH) : (0.11f + 0.16f * hH));
                        float bx0 = ox + hX * fmaxf(4.0f, origW - bw);
                        float by0 = oy + hY * fmaxf(4.0f, origH - bh);
                        float dirX = (hDx >= 0.5f) ? 1.0f : -1.0f;
                        float kickX = dirX * tearPx * (0.48f + 1.05f * fabsf(hDx * 2.0f - 1.0f));
                        float kickY = (hDy - 0.5f) * tearPx * 0.58f;

                        blocks[b] = { bx0, by0, bx0 + bw, by0 + bh, kickX, kickY, (hSw > 0.56f), (b % 3) };
                    }

                    // Pass 3a: Punch hollow chromatic glitch voids at each torn block's original position
                    if (dynBrush && voidStrength > 0.04f) {
                        rt->SetTransform(baseMat);
                        for (int b = 0; b < kBlocks; ++b) {
                            const auto& tb = blocks[b];
                            D2D1_RECT_F srcRc = D2D1::RectF(tb.x0, tb.y0, tb.x1, tb.y1);
                            dynBrush->SetColor(wireframeBeat
                                ? D2D1::ColorF(0.05f, 0.06f, 0.10f, 0.78f * voidStrength * baseAlpha)
                                : D2D1::ColorF(0.03f, 0.04f, 0.07f, 0.64f * voidStrength * baseAlpha));
                            rt->FillRectangle(srcRc, dynBrush);
                            if (tb.accentType == 0) dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.65f * voidStrength * baseAlpha));
                            else if (tb.accentType == 1) dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.65f * voidStrength * baseAlpha));
                            else dynBrush->SetColor(D2D1::ColorF(1.0f, 0.92f, 0.16f, 0.55f * voidStrength * baseAlpha));
                            rt->DrawRectangle(srcRc, dynBrush, 1.2f * dpiScale);
                        }
                    }

                    // Pass 3b: Draw each ripped 2D block displaced outward (mixing crisp native & Ink Wireframe chunks!)
                    for (int b = 0; b < kBlocks; ++b) {
                        const auto& tb = blocks[b];
                        ID2D1Bitmap* chunkBmp = tb.swapToAlt ? altBmp : mainBmp;
                        D2D1::Matrix3x2F chunkMat = baseMat * D2D1::Matrix3x2F::Translation(tb.dx, tb.dy);
                        D2D1_RECT_F clipRc = D2D1::RectF(tb.x0, tb.y0, tb.x1, tb.y1);

                        // Subtle chromatic ghost echo under strongly kicked blocks
                        if (dynBrush && fabsf(tb.dx) > 6.0f * dpiScale) {
                            float echoSign = (tb.dx >= 0.0f) ? -1.0f : 1.0f;
                            rt->SetTransform(chunkMat * D2D1::Matrix3x2F::Translation(echoSign * 4.0f * dpiScale, 2.0f * dpiScale));
                            dynBrush->SetColor((tb.accentType == 0)
                                ? D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.36f * baseAlpha)
                                : D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.36f * baseAlpha));
                            rt->FillRectangle(clipRc, dynBrush);
                        }

                        rt->SetTransform(chunkMat);
                        MacGeniePushClip(rt, clipRc, D2D1_ANTIALIAS_MODE_ALIASED);
                        rt->DrawBitmap(chunkBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), baseAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        rt->PopAxisAlignedClip();

                        // Razor-crisp comic glitch border around displaced block
                        if (dynBrush) {
                            if (tb.swapToAlt && !wireframeBeat) {
                                // Wireframe chunk on native window gets crisp ink + neon outline
                                dynBrush->SetColor(D2D1::ColorF(0.04f, 0.05f, 0.08f, 0.92f * baseAlpha));
                                rt->DrawRectangle(clipRc, dynBrush, 2.0f * dpiScale);
                            }
                            if (tb.accentType == 0) dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.88f * baseAlpha));
                            else if (tb.accentType == 1) dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.88f * baseAlpha));
                            else dynBrush->SetColor(D2D1::ColorF(1.0f, 0.92f, 0.16f, 0.85f * baseAlpha));
                            rt->DrawRectangle(clipRc, dynBrush, 1.35f * dpiScale);
                        }
                    }
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                };

                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                if (!isClosing) {
                    // SV3 OPEN: Block tears + Ink Wireframe Flash beats converge -> snap crisp into native window!
                    if (lastFrame) {
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else if (rawP >= 0.85f) {
                        float endT = (rawP - 0.85f) / 0.15f;
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        if (endT < 0.50f && dynBrush) {
                            float rimA = 1.0f - endT / 0.50f;
                            float offR = (3.0f * rimA) * dpiScale;
                            dynBrush->SetColor(D2D1::ColorF(0.0f, 0.94f, 1.0f, 0.68f * rimA));
                            rt->DrawRectangle(D2D1::RectF(ox - offR, oy, ox + origW - offR, oy + origH),
                                              dynBrush, 1.8f * dpiScale);
                            dynBrush->SetColor(D2D1::ColorF(1.0f, 0.10f, 0.42f, 0.68f * rimA));
                            rt->DrawRectangle(D2D1::RectF(ox + offR, oy, ox + origW + offR, oy + origH),
                                              dynBrush, 1.8f * dpiScale);
                        }
                    } else {
                        float openStep  = std::clamp(stepP / 0.85f, 0.0f, 1.0f);
                        float rem       = 1.0f - openStep;
                        float ghostOff  = (4.0f + 34.0f * rem * rem) * dpiScale * intenGain;
                        float tearPx    = (4.0f + 42.0f * rem) * dpiScale * intenGain;
                        float sc        = 0.90f + 0.10f * openStep + ((beatIdx % 3 == 1) ? 0.020f * rem : 0.0f);
                        float tilt      = (MacGenieHash01(3u, 37u, beatSeed) - 0.5f) * 3.8f * rem * intenGain;
                        float baseAlpha = std::clamp(openStep * 2.5f + 0.30f, 0.0f, 1.0f);
                        bool wireFlash  = (beatIdx == 1 || beatIdx == 4 || beatIdx == 7);

                        drawMultiverseBlockTear(baseAlpha, tearPx, ghostOff, sc, tilt, wireFlash, 0.90f * rem + 0.15f);
                        if (wireFlash || beatIdx == 2 || beatIdx == 8) {
                            drawExteriorAccents(0.92f * rem + 0.22f, ghostOff);
                        }
                    }
                } else if (!lastFrame) {
                    // SV3 CLOSE: Instant Ink Wireframe Flash -> stepped 2D block tears rip apart -> vanishes!
                    float closeStep = stepP;
                    float ghostOff  = (5.0f + 46.0f * closeStep * closeStep) * dpiScale * intenGain;
                    float tearPx    = (6.0f + 50.0f * closeStep) * dpiScale * intenGain;
                    float sc        = 1.0f - closeStep * 0.11f + ((beatIdx % 3 == 0) ? 0.018f : 0.0f);
                    float tilt      = (MacGenieHash01(5u, 41u, beatSeed) - 0.5f) * 4.4f * closeStep * intenGain;
                    float fade      = std::clamp(1.0f - powf(rawP, 2.10f), 0.0f, 1.0f);
                    bool wireFlash  = (beatIdx == 0 || beatIdx == 3 || beatIdx == 6 || beatIdx == 9);

                    drawMultiverseBlockTear(fade, tearPx, ghostOff, sc, tilt, wireFlash, 0.35f + 0.65f * closeStep);
                    if (wireFlash || beatIdx == 2 || beatIdx == 5 || beatIdx == 8) {
                        drawExteriorAccents(fade, ghostOff);
                    }
                }
            } else if (mode == 10) {
                // =============================================================
                // MODE 10: PIXEL (PA1: RETRO MOSAIC)
                // Bayer 4x4 dithered radial mosaic pockets (14fps stepped arcade cadence)
                // + crisp 4px pixel-snapped highlights & twinkling arcade + sparkles!
                // =============================================================
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                const float pxUnit = fmaxf(3.0f, roundf(4.0f * dpiScale));
                const float cellTarget = fmaxf(24.0f * dpiScale, fminf(origW, origH) / 10.0f);
                const int pCols = std::clamp((int)roundf(origW / cellTarget), 9, 22);
                const int pRows = std::clamp((int)roundf(origH / cellTarget), 6, 16);
                const float cellW = origW / (float)pCols;
                const float cellH = origH / (float)pRows;
                const int closeDir = g_closeDirection.load(std::memory_order_relaxed);  // 0=L,1=R,2=U,3=D

                // Authentic 14fps arcade cadence across the animation
                const float arcadeBeats = fmaxf(7.0f, roundf((float)animDur * 0.014f));
                const int beatIdx = (int)floorf(rawP * arcadeBeats);
                const float stepP = std::clamp((float)beatIdx / arcadeBeats, 0.0f, 1.0f);

                auto pickPixBmp = [&](int tier) -> ID2D1Bitmap* {
                    int idx = std::clamp(tier, 0, 3);
                    return pixBmp[idx] ? pixBmp[idx] : snapshotBmp;
                };

                // Crisp 4px pixel-snapped arcade `+` sparkle star
                auto drawArcadeSparkle = [&](float sx, float sy, float alpha, uint32_t sKey) {
                    if (!dynBrush || alpha <= 0.05f) return;
                    float qx = floorf(sx / pxUnit) * pxUnit;
                    float qy = floorf(sy / pxUnit) * pxUnit;
                    bool big = ((sKey & 1u) == 0u);
                    float arm = big ? (pxUnit * 2.0f) : pxUnit;
                    int colPick = (int)(sKey % 3u);
                    if (colPick == 0) dynBrush->SetColor(D2D1::ColorF(1.0f, 0.96f, 0.55f, alpha));
                    else if (colPick == 1) dynBrush->SetColor(D2D1::ColorF(0.45f, 0.96f, 1.0f, alpha));
                    else dynBrush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, alpha));
                    rt->FillRectangle(D2D1::RectF(qx - arm, qy, qx + arm + pxUnit, qy + pxUnit), dynBrush);
                    rt->FillRectangle(D2D1::RectF(qx, qy - arm, qx + pxUnit, qy + arm + pxUnit), dynBrush);
                };

                if (!isClosing) {
                    // PA1 RETRO MOSAIC OPEN: radial Bayer mosaic pockets pop in at 14fps -> step crisp -> native lock!
                    if (lastFrame) {
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else if (rawP < 0.64f) {
                        float phaseP = std::clamp(stepP / 0.64f, 0.0f, 1.0f);
                        for (int r = 0; r < pRows; ++r) {
                            float ny = ((float)r + 0.5f) / (float)pRows;
                            for (int c = 0; c < pCols; ++c) {
                                float nx = ((float)c + 0.5f) / (float)pCols;
                                float distC = sqrtf((nx - 0.5f) * (nx - 0.5f) + (ny - 0.5f) * (ny - 0.5f)) * 1.414f;
                                float h = MacGenieHash01((uint32_t)c, (uint32_t)r, baseSeed);
                                float delay = distC * 0.34f + h * 0.28f;
                                float lp = std::clamp((phaseP - delay) / 0.38f, 0.0f, 1.0f);
                                if (lp <= 0.01f) continue;

                                int tier = (lp < 0.38f) ? 0 : (lp < 0.72f ? 1 : 2);
                                float sc = (lp < 0.24f) ? 0.62f : (lp < 0.48f ? 0.84f : 1.0f);

                                float bx0 = ox + (float)c * cellW;
                                float by0 = oy + (float)r * cellH;
                                float bx1 = (c == pCols - 1) ? (ox + origW) : (bx0 + cellW + 0.5f);
                                float by1 = (r == pRows - 1) ? (oy + origH) : (by0 + cellH + 0.5f);
                                float bcx = (bx0 + bx1) * 0.5f;
                                float bcy = (by0 + by1) * 0.5f;

                                if (sc < 0.999f) {
                                    rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(bcx, bcy)));
                                }
                                MacGeniePushClip(rt, D2D1::RectF(bx0, by0, bx1, by1), D2D1_ANTIALIAS_MODE_ALIASED);
                                rt->DrawBitmap(pickPixBmp(tier), D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                               D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                                // Crisp 4px arcade pop highlight along newly formed mosaic pocket
                                if (dynBrush && lp < 0.34f) {
                                    dynBrush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.26f * (1.0f - lp / 0.34f)));
                                    rt->FillRectangle(D2D1::RectF(bx0, by0, bx1, by0 + pxUnit), dynBrush);
                                    rt->FillRectangle(D2D1::RectF(bx0, by0, bx0 + pxUnit, by1), dynBrush);
                                }
                                rt->PopAxisAlignedClip();
                                if (sc < 0.999f) rt->SetTransform(D2D1::Matrix3x2F::Identity());

                                if (lp > 0.04f && lp < 0.36f && (((uint32_t)c * 7u + (uint32_t)r * 13u + (uint32_t)beatIdx) % 5u == 0u)) {
                                    drawArcadeSparkle(bcx, bcy, 0.92f, (uint32_t)(c * 31 + r * 17 + beatIdx));
                                }
                            }
                        }
                    } else if (rawP < 0.86f) {
                        float midP = (rawP - 0.64f) / 0.22f;
                        int tier = (midP < 0.45f) ? 2 : 3;
                        rt->DrawBitmap(pickPixBmp(tier), D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                        if (midP < 0.65f) {
                            for (int k = 0; k < 7; ++k) {
                                float sx = ox + origW * MacGenieHash01((uint32_t)k, 19u, baseSeed + (uint32_t)beatIdx);
                                float sy = oy + origH * MacGenieHash01((uint32_t)k, 37u, baseSeed + (uint32_t)beatIdx);
                                drawArcadeSparkle(sx, sy, (1.0f - midP / 0.65f) * 0.85f, (uint32_t)(k + beatIdx));
                            }
                        }
                    } else {
                        float endT = std::clamp((rawP - 0.86f) / 0.14f, 0.0f, 1.0f);
                        rt->DrawBitmap(pickPixBmp(3), D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f - endT,
                                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), endT,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }
                } else if (!lastFrame) {
                    // PA1 RETRO MOSAIC CLOSE: 14fps Bayer step-down -> radial/directional mosaic scatter + pixel sparkles!
                    if (rawP < 0.34f) {
                        float stepT = rawP / 0.34f;
                        int tier = (stepT < 0.24f) ? 3 : (stepT < 0.52f ? 2 : (stepT < 0.78f ? 1 : 0));
                        rt->DrawBitmap(pickPixBmp(tier), D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                    } else {
                        float dissP = std::clamp((stepP - 0.30f) / 0.70f, 0.0f, 1.0f);
                        for (int r = 0; r < pRows; ++r) {
                            float ny = ((float)r + 0.5f) / (float)pRows;
                            for (int c = 0; c < pCols; ++c) {
                                float nx = ((float)c + 0.5f) / (float)pCols;
                                float h1 = MacGenieHash01((uint32_t)c, (uint32_t)r, baseSeed);
                                float h2 = MacGenieHash01((uint32_t)c, (uint32_t)r, baseSeed + 59u) - 0.5f;
                                float distC = sqrtf((nx - 0.5f) * (nx - 0.5f) + (ny - 0.5f) * (ny - 0.5f)) * 1.414f;
                                float dirBias = (closeDir == 0) ? (1.0f - nx)
                                              : (closeDir == 1) ? nx
                                              : (closeDir == 3) ? ny
                                                                : (1.0f - ny);
                                float delay = (1.0f - distC) * 0.24f + dirBias * 0.16f + h1 * 0.24f;
                                float lp = std::clamp((dissP - delay) / 0.38f, 0.0f, 1.0f);
                                if (lp >= 0.99f) continue;

                                float bx0 = ox + (float)c * cellW;
                                float by0 = oy + (float)r * cellH;
                                float bx1 = (c == pCols - 1) ? (ox + origW) : (bx0 + cellW + 0.5f);
                                float by1 = (r == pRows - 1) ? (oy + origH) : (by0 + cellH + 0.5f);
                                float bcx = (bx0 + bx1) * 0.5f;
                                float bcy = (by0 + by1) * 0.5f;

                                // 4px pixel-snapped outward/directional arcade scatter
                                float drift = lp * lp * 30.0f * dpiScale * intenGain;
                                float radX = (nx - 0.5f) * drift * 1.15f;
                                float radY = (ny - 0.5f) * drift * 1.15f;
                                float ddx = radX + (closeDir == 0 ? -drift * 0.6f : (closeDir == 1 ? drift * 0.6f : h2 * drift * 0.5f));
                                float ddy = radY + (closeDir == 2 ? -drift * 0.6f : (closeDir == 3 ? drift * 0.6f : h2 * drift * 0.5f));
                                ddx = floorf(ddx / pxUnit + 0.5f) * pxUnit;
                                ddy = floorf(ddy / pxUnit + 0.5f) * pxUnit;

                                float sc = (lp < 0.25f) ? 1.0f : (lp < 0.52f ? 0.76f : (lp < 0.78f ? 0.50f : 0.26f));
                                float alpha = (lp < 0.68f) ? 1.0f : (1.0f - (lp - 0.68f) / 0.32f);

                                rt->SetTransform(
                                    D2D1::Matrix3x2F::Translation(-bcx, -bcy) *
                                    D2D1::Matrix3x2F::Scale(sc, sc) *
                                    D2D1::Matrix3x2F::Translation(bcx + ddx, bcy + ddy));
                                MacGeniePushClip(rt, D2D1::RectF(bx0, by0, bx1, by1), D2D1_ANTIALIAS_MODE_ALIASED);
                                rt->DrawBitmap(pickPixBmp(0), D2D1::RectF(ox, oy, ox + origW, oy + origH), alpha,
                                               D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                                rt->PopAxisAlignedClip();
                                rt->SetTransform(D2D1::Matrix3x2F::Identity());

                                if (lp > 0.35f && lp < 0.82f && (((uint32_t)c * 11u + (uint32_t)r * 19u + (uint32_t)beatIdx) % 6u == 0u)) {
                                    drawArcadeSparkle(bcx + ddx, bcy + ddy, alpha * 0.90f, (uint32_t)(c * 29 + r * 23 + beatIdx));
                                }
                            }
                        }
                    }
                }
            } else if (mode == 11 && isClosing && !lastFrame) {
                // =============================================================
                // MODE 11: SHATTERED GLASS — SG1: SPIDERWEB TEMPERED GLASS (Close Only)
                // Stage 1: Bullseye impact + radial spiderweb & concentric stress cracks + micro-refraction
                // Stage 2: Cascading core-to-perimeter detachment, 3D glass tumble, beveled rims & specular glints!
                // =============================================================
                const float intenGain = std::clamp(inten, 0.45f, 1.50f);
                const float impScreenX = ox + glassImpX;
                const float impScreenY = oy + glassImpY;
                const float shockT = std::clamp(rawP / 0.24f, 0.0f, 1.0f);
                const float shockEase = 1.0f - powf(1.0f - shockT, 2.6f);

                // Draw each spiderweb glass shard (intact + refracted during crack stage, then tumbling out!)
                for (size_t i = 0; i < glassShards.size(); ++i) {
                    const auto& sh = glassShards[i];
                    if (!sh.geo) continue;

                    float u = (rawP - sh.delay) / fmaxf(0.14f, 1.0f - sh.delay);
                    if (u >= 1.0f) continue;

                    if (u <= 0.0f) {
                        // Intact pre-detachment tempered glass shard with optical micro-refraction across crack seams
                        float crackVis = std::clamp((shockEase * 1.18f - sh.dist01 * 0.85f) / 0.18f, 0.0f, 1.0f);
                        float rec = (rawP < 0.12f)
                            ? (sinf((rawP / 0.12f) * kPi) * 1.6f * dpiScale * intenGain * (1.0f - sh.dist01))
                            : 0.0f;
                        float dx = (sh.cx - glassImpX) * (rec / fmaxf(origW, 1.0f)) * 3.8f;
                        float dy = (sh.cy - glassImpY) * (rec / fmaxf(origH, 1.0f)) * 3.8f;

                        rt->SetTransform(D2D1::Matrix3x2F::Translation(ox + dx, oy + dy));
                        // Shift sampled texture inside the cracked shard by a few pixels -> real optical refraction!
                        bmpBrush->SetTransform(D2D1::Matrix3x2F::Translation(sh.refractDx * crackVis,
                                                                             sh.refractDy * crackVis));
                        bmpBrush->SetOpacity(1.0f);
                        rt->FillGeometry(sh.geo, bmpBrush);

                        // Dual-layer spiderweb fracture seam: dark refractive shadow + razor-thin icy specular edge
                        if (crackVis > 0.01f && dynBrush && whiteBrush) {
                            dynBrush->SetColor(D2D1::ColorF(0.03f, 0.06f, 0.10f, 0.58f * crackVis));
                            rt->DrawGeometry(sh.geo, dynBrush, 1.85f * dpiScale);
                            whiteBrush->SetOpacity(0.86f * crackVis);
                            rt->DrawGeometry(sh.geo, whiteBrush, 0.85f * dpiScale);
                        }
                    } else {
                        // Detached tempered glass shard tumbling in 3D under realistic gravity
                        float dx = sh.vx * u;
                        float dy = sh.vy * u + 0.5f * sh.grav * u * u;
                        float ang = sh.rotDeg * u;
                        float tumbleCos = cosf(sh.tumblePhase + u * sh.tumbleSpeed);
                        float scBase = 1.0f - 0.10f * u;
                        float scX = scBase * (0.34f + 0.66f * fabsf(tumbleCos));
                        float scY = scBase;
                        float alpha = std::clamp(1.0f - powf(u, 1.95f), 0.0f, 1.0f);

                        D2D1::Matrix3x2F mat =
                            D2D1::Matrix3x2F::Translation(-sh.cx, -sh.cy) *
                            D2D1::Matrix3x2F::Scale(scX, scY) *
                            D2D1::Matrix3x2F::Rotation(ang) *
                            D2D1::Matrix3x2F::Translation(ox + sh.cx + dx, oy + sh.cy + dy);
                        rt->SetTransform(mat);
                        bmpBrush->SetTransform(D2D1::Matrix3x2F::Identity());
                        bmpBrush->SetOpacity(alpha);
                        rt->FillGeometry(sh.geo, bmpBrush);

                        // Subtle directional specular glass flash only when shard angle catches overhead light
                        if (dynBrush && alpha > 0.05f) {
                            float glintPeak = powf(fmaxf(0.0f, 1.0f - fabsf(tumbleCos - 0.30f) * 3.8f), 2.4f);
                            float sheenA = (0.04f + 0.34f * glintPeak) * alpha * intenGain;
                            if (sheenA > 0.015f) {
                                dynBrush->SetColor(D2D1::ColorF(0.86f, 0.96f, 1.0f, fminf(0.48f, sheenA)));
                                rt->FillGeometry(sh.geo, dynBrush);
                            }
                            // Subtle dark bevel thickness edge
                            dynBrush->SetColor(D2D1::ColorF(0.04f, 0.08f, 0.14f, 0.42f * alpha));
                            rt->DrawGeometry(sh.geo, dynBrush, 1.9f * dpiScale);
                        }
                        // Razor-crisp icy glass highlight edge
                        if (whiteBrush && alpha > 0.04f) {
                            whiteBrush->SetOpacity(0.82f * alpha);
                            rt->DrawGeometry(sh.geo, whiteBrush, 1.05f * dpiScale);
                        }
                    }
                }

                bmpBrush->SetTransform(D2D1::Matrix3x2F::Identity());
                rt->SetTransform(D2D1::Matrix3x2F::Identity());

                // Secondary internal bullseye stress micro-cracks (visible while center is still cracking)
                if (rawP < 0.29f && dynBrush && whiteBrush) {
                    float microFade = std::clamp(1.0f - (rawP - 0.19f) / 0.10f, 0.0f, 1.0f);
                    for (const auto& mc : glassMicroCracks) {
                        float mcVis = std::clamp((shockEase * 1.25f - mc.dist01 * 0.8f) / 0.18f, 0.0f, 1.0f) * microFade;
                        if (mcVis <= 0.02f) continue;
                        D2D1_POINT_2F pA = D2D1::Point2F(ox + mc.a.x, oy + mc.a.y);
                        D2D1_POINT_2F pB = D2D1::Point2F(ox + mc.b.x, oy + mc.b.y);
                        dynBrush->SetColor(D2D1::ColorF(0.04f, 0.08f, 0.14f, 0.45f * mcVis));
                        rt->DrawLine(pA, pB, dynBrush, 1.4f * dpiScale);
                        whiteBrush->SetOpacity(0.84f * mcVis);
                        rt->DrawLine(pA, pB, whiteBrush, 0.7f * dpiScale);
                    }
                }

                // Tight realistic impact bullseye flash (sharp frost star, no giant soft blob)
                if (rawP < 0.22f && dynBrush && whiteBrush) {
                    float flashA = sinf((rawP / 0.22f) * kPi);
                    float impR = (5.0f + 22.0f * shockEase) * dpiScale * intenGain;
                    dynBrush->SetColor(D2D1::ColorF(0.82f, 0.96f, 1.0f, 0.38f * flashA));
                    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(impScreenX, impScreenY), impR, impR),
                                    dynBrush, 1.6f * dpiScale);
                    whiteBrush->SetOpacity(0.90f * flashA);
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(impScreenX, impScreenY),
                                                  impR * 0.22f, impR * 0.22f), whiteBrush);
                }

                // 32 fine glittering diamond glass micro-splinters spraying from the impact point
                if (rawP > 0.05f && dynBrush) {
                    float spU = std::clamp((rawP - 0.05f) / 0.78f, 0.0f, 1.0f);
                    float spAlpha = 1.0f - spU * spU;
                    if (spAlpha > 0.02f) {
                        for (int k = 0; k < 32; ++k) {
                            float ang = MacGenieHash01((uint32_t)k, 107u, baseSeed) * kTwoPi;
                            float spd = (115.0f + 290.0f * MacGenieHash01((uint32_t)k, 113u, baseSeed)) * dpiScale * intenGain;
                            float sx = impScreenX + cosf(ang) * spd * spU;
                            float sy = impScreenY + sinf(ang) * spd * spU + 0.5f * 780.0f * dpiScale * spU * spU;
                            float sz = (1.6f + 3.0f * MacGenieHash01((uint32_t)k, 127u, baseSeed)) * dpiScale * (1.0f - 0.35f * spU);
                            float glint = 0.45f + 0.55f * sinf(rawP * 44.0f + (float)k * 2.1f);
                            dynBrush->SetColor(D2D1::ColorF(0.90f, 0.98f, 1.0f, (0.40f + 0.60f * glint) * spAlpha));
                            rt->SetTransform(D2D1::Matrix3x2F::Rotation(spU * 380.0f + (float)k * 31.0f, D2D1::Point2F(sx, sy)));
                            rt->FillRectangle(D2D1::RectF(sx - sz, sy - sz * 0.38f, sx + sz, sy + sz * 0.38f), dynBrush);
                        }
                        rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    }
                }
            } else if (mode == 13) {
                // =============================================================
                // MODE 13: POLTERGEIST (VHS Curse — Tracking Tears, CRT Phosphor Split & Dead-Signal Collapse)
                // =============================================================
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                const float tearEnv = sinf(p * kPi) * (0.72f + 0.58f * p) * intenGain;
                const uint32_t fieldTick = (uint32_t)(rawP * 26.0f);
                const float scanVis = std::clamp(p * 3.0f, 0.0f, 1.0f);

                // Dead-signal CRT vertical & horizontal collapse during final 38% (reversed on Open!)
                const float vColU = std::clamp((p - 0.62f) / 0.30f, 0.0f, 1.0f);
                const float vColE = vColU * vColU * vColU;
                const float hColU = std::clamp((p - 0.82f) / 0.18f, 0.0f, 1.0f);
                const float hColE = hColU * hColU;
                const float scaleY = 1.0f - vColE * 0.985f;
                const float scaleX = 1.0f - hColE * 0.995f;
                const float winAlpha = isClosing
                    ? (lastFrame ? 0.0f : std::clamp(1.0f - hColE, 0.0f, 1.0f))
                    : (lastFrame ? 1.0f : std::clamp(rawP * 3.5f, 0.0f, 1.0f));

                if (winAlpha > 0.01f && scaleX > 0.005f) {
                    const DWORD* sPtr = srcSmall.data();
                    DWORD* dPtr = fxOut.data();
                    const float rgbShift = (1.5f + 13.0f * tearEnv) * (0.68f + 0.32f * intenGain);
                    const float vRoll = (p > 0.16f && p < 0.88f)
                        ? (sinf(p * 19.0f) * (float)fxH * 0.036f * tearEnv)
                        : 0.0f;
                    const float bar1Y = fmodf(p * 1.85f + 0.20f, 1.0f) * (float)fxH;
                    const float bar2Y = fmodf(1.0f - p * 1.35f + 0.62f, 1.0f) * (float)fxH;
                    const float snowLevel = std::clamp((p - 0.10f) * 0.68f * intenGain, 0.0f, 0.58f);
                    const float bandH = fmaxf(4.0f, (float)fxH / 26.0f);

                    for (int y = 0; y < fxH; ++y) {
                        const uint32_t band = (uint32_t)((float)y / bandH);
                        const float bH1 = MacGenieHash01(band, fieldTick, baseSeed + 17u);
                        const float bH2 = MacGenieHash01(band, fieldTick, baseSeed + 53u);
                        const float lineJit = (MacGenieHash01((uint32_t)(y / 2), fieldTick, baseSeed + 97u) - 0.5f) *
                                              (2.2f + 7.5f * tearEnv);
                        float tearDx = lineJit;
                        if (bH1 < (0.12f + 0.44f * fminf(1.2f, tearEnv))) {
                            tearDx += (bH2 - 0.5f) * (float)fxW * 0.25f * fminf(1.35f, tearEnv);
                        }

                        // Drifting horizontal VHS tracking static bars
                        float dBar1 = fabsf((float)y - bar1Y);
                        float dBar2 = fabsf((float)y - bar2Y);
                        float inBar1 = std::clamp(1.0f - dBar1 / (6.5f + 5.5f * tearEnv), 0.0f, 1.0f);
                        float inBar2 = std::clamp(1.0f - dBar2 / (4.5f + 3.5f * tearEnv), 0.0f, 1.0f);
                        float trackNoise = fmaxf(inBar1, inBar2 * 0.72f) * std::clamp(p * 2.4f, 0.0f, 1.0f);
                        if (trackNoise > 0.08f) {
                            tearDx += (MacGenieHash01((uint32_t)y, fieldTick, baseSeed + 131u) - 0.5f) *
                                      (float)fxW * 0.16f * trackNoise;
                        }

                        const float scanMul = ((y & 1) == 0) ? 1.0f : (1.0f - 0.20f * scanVis);
                        float srcY = (float)y + vRoll;
                        if (srcY < 0.0f) srcY += (float)fxH;
                        else if (srcY >= (float)fxH) srcY -= (float)fxH;

                        DWORD* rowOut = dPtr + (size_t)y * fxW;
                        for (int x = 0; x < fxW; ++x) {
                            float sx = (float)x + tearDx;
                            float bC, gC, rC, aC;
                            MacGenieSamplePbgra(sPtr, fxW, fxH, sx, srcY, bC, gC, rC, aC);
                            if (aC < 2.0f) {
                                rowOut[x] = 0u;
                                continue;
                            }
                            float bR, gR, rR, aR;
                            float bB, gB, rB, aB;
                            MacGenieSamplePbgra(sPtr, fxW, fxH, sx - rgbShift, srcY, bR, gR, rR, aR);
                            MacGenieSamplePbgra(sPtr, fxW, fxH, sx + rgbShift, srcY, bB, gB, rB, aB);

                            // Red/Cyan CRT phosphor separation + eerie desaturated VHS contrast
                            float outR = rR * 0.88f + rC * 0.12f;
                            float outG = gC * 0.78f + gB * 0.22f;
                            float outB = bB * 0.86f + bC * 0.14f;
                            float outA = fmaxf(aC, fmaxf(aR, aB) * 0.72f);

                            // Static snow & horizontal tracking streaks strictly inside window silhouette
                            float pxNoise = MacGenieHash01((uint32_t)(x / 2), (uint32_t)y, fieldTick * 37u + baseSeed);
                            float streak = (trackNoise > 0.22f && pxNoise > 0.52f)
                                ? ((pxNoise - 0.52f) * 2.1f * trackNoise * 235.0f)
                                : 0.0f;
                            float snowAmt = (snowLevel > 0.02f && pxNoise > (1.0f - snowLevel * 0.55f))
                                ? ((pxNoise - 0.35f) * 210.0f * snowLevel)
                                : 0.0f;
                            float staticAdd = fminf(240.0f, streak + snowAmt) * (outA / 255.0f);

                            // Phosphor bloom brightening right as vertical collapse compresses scanlines
                            float crtBoost = 1.0f + vColE * 0.85f;
                            float ob = (outB * scanMul + staticAdd * 1.04f) * crtBoost * winAlpha;
                            float og = (outG * scanMul + staticAdd * 1.02f) * crtBoost * winAlpha;
                            float or_ = (outR * scanMul + staticAdd * 0.94f) * crtBoost * winAlpha;
                            float oa = outA * winAlpha;
                            rowOut[x] = MacGeniePackPbgra(ob, og, or_, oa);
                        }
                    }

                    fxBmp->CopyFromMemory(nullptr, fxOut.data(), (UINT32)(fxW * 4));
                    rt->SetTransform(
                        D2D1::Matrix3x2F::Translation(-cx, -cy) *
                        D2D1::Matrix3x2F::Scale(scaleX, scaleY) *
                        D2D1::Matrix3x2F::Translation(cx, cy));
                    rt->DrawBitmap(fxBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                }

            } else if (mode == 14) {
                // =============================================================
                // MODE 14: PHANTOM (Haunted Fluorescent Ballast Strobe + 3 Rising Ghost Layers)
                // =============================================================
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                const float envMain = isClosing
                    ? (lastFrame ? 0.0f : std::clamp(1.0f - powf(fmaxf(0.0f, (p - 0.12f) / 0.78f), 1.35f), 0.0f, 1.0f))
                    : (lastFrame ? 1.0f : std::clamp(powf(rawP / 0.88f, 0.72f), 0.0f, 1.0f));

                // Irregular dying fluorescent ballast strobe (multi-frequency sputter + 3 dropout pockets)
                float strobe = 1.0f;
                float buzz = 0.0f;
                if (p > 0.05f && p < 0.96f) {
                    const uint32_t sTick = (uint32_t)(rawP * 38.0f);
                    float rFlick = MacGenieHash01(sTick, 19u, baseSeed);
                    float w1 = sinf(rawP * 54.0f) * 0.5f + 0.5f;
                    float w2 = cosf(rawP * 118.0f + 1.1f) * 0.5f + 0.5f;
                    strobe = 0.28f + 0.72f * (w1 * 0.55f + w2 * 0.45f);
                    // Three sharp fluorescent tube dropout sputters
                    if ((p > 0.16f && p < 0.23f) || (p > 0.39f && p < 0.47f) || (p > 0.63f && p < 0.72f)) {
                        strobe = (rFlick > 0.68f) ? (0.88f * rFlick) : (0.08f + 0.18f * rFlick);
                        buzz = 1.0f;
                    } else if (rFlick < 0.22f) {
                        strobe *= 0.25f;
                        buzz = 0.65f;
                    } else if (rFlick > 0.84f) {
                        strobe = 1.18f;
                        buzz = 0.85f;
                    }
                }

                const float spectralMix = std::clamp(sinf(p * kPi) * 1.15f + p * 0.35f, 0.0f, 1.0f);
                const float bodyAlpha = std::clamp(envMain * strobe, 0.0f, 1.0f);
                const float tremorX = buzz * (MacGenieHash01((uint32_t)(rawP * 60.0f), 41u, baseSeed) - 0.5f) *
                                      5.0f * dpiScale * intenGain;
                const float tremorY = buzz * (MacGenieHash01((uint32_t)(rawP * 60.0f), 67u, baseSeed) - 0.5f) *
                                      3.5f * dpiScale * intenGain;
                const float driftY = -10.0f * dpiScale * p * intenGain;

                // 1. Flickering window body shifting into cold haunted fluorescent cyan-mint
                if (bodyAlpha > 0.01f) {
                    rt->SetTransform(D2D1::Matrix3x2F::Translation(tremorX, tremorY + driftY));
                    if (phantomSpectralBmp && spectralMix > 0.02f) {
                        float basePart = bodyAlpha * (1.0f - spectralMix * 0.78f);
                        float specPart = bodyAlpha * (spectralMix * 0.92f);
                        if (basePart > 0.01f) {
                            rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), basePart,
                                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        }
                        rt->DrawBitmap(phantomSpectralBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), specPart,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else {
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), bodyAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }

                    // Faint scrolling fluorescent ballast hum band + strobe overexposure rim flash
                    if (dynBrush && spectralMix > 0.05f) {
                        float humY = oy + fmodf(rawP * 2.1f, 1.0f) * origH;
                        float humH = 18.0f * dpiScale;
                        dynBrush->SetColor(D2D1::ColorF(0.45f, 1.0f, 0.92f, 0.11f * bodyAlpha * spectralMix));
                        MacGeniePushClip(rt, D2D1::RectF(ox, oy, ox + origW, oy + origH), D2D1_ANTIALIAS_MODE_ALIASED);
                        rt->FillRectangle(D2D1::RectF(ox, humY - humH, ox + origW, humY + humH), dynBrush);
                        rt->PopAxisAlignedClip();

                        if (strobe > 1.02f) {
                            float flashA = std::clamp((strobe - 1.0f) * 2.2f, 0.0f, 0.55f) * envMain;
                            dynBrush->SetColor(D2D1::ColorF(0.65f, 1.0f, 0.95f, flashA));
                            rt->DrawRoundedRectangle(
                                D2D1::RoundedRect(D2D1::RectF(ox + 1.0f, oy + 1.0f, ox + origW - 1.0f, oy + origH - 1.0f),
                                                  10.0f * dpiScale, 10.0f * dpiScale),
                                dynBrush, 2.2f * dpiScale);
                        }
                    }
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                }

                // 2. Three rising luminous ectoplasmic ghost layers lifted from the window's bright UI
                if (phantomGhostBmp && p > 0.02f && p < 0.99f) {
                    static constexpr float kGhostDelays[3] = { 0.04f, 0.16f, 0.28f };
                    static constexpr float kGhostAlphaMax[3] = { 0.68f, 0.52f, 0.38f };
                    for (int g = 0; g < 3; ++g) {
                        float u = std::clamp((p - kGhostDelays[g]) / (1.0f - kGhostDelays[g]), 0.0f, 1.0f);
                        if (u <= 0.005f || u >= 0.995f) continue;
                        float riseY = -(26.0f + (float)g * 34.0f) * powf(u, 1.22f) * dpiScale * intenGain;
                        float swayX = sinf(u * 4.8f + (float)g * 2.15f) * (9.0f + (float)g * 5.5f) * dpiScale * intenGain;
                        float scX = 1.0f + u * (0.022f + (float)g * 0.012f);
                        float scY = 1.0f + u * (0.042f + (float)g * 0.018f);
                        float gAlpha = sinf(u * kPi) * (1.0f - 0.32f * u) * kGhostAlphaMax[g];
                        // Subtle sympathetic flicker in the first ectoplasmic ghost
                        if (g == 0) gAlpha *= (0.76f + 0.24f * std::clamp(strobe, 0.2f, 1.1f));

                        rt->SetTransform(
                            D2D1::Matrix3x2F::Translation(-cx, -cy) *
                            D2D1::Matrix3x2F::Scale(scX, scY) *
                            D2D1::Matrix3x2F::Translation(cx + swayX, cy + riseY));
                        rt->DrawBitmap(phantomGhostBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH),
                                       std::clamp(gAlpha, 0.0f, 0.85f),
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                }

                // 3. Ethereal rising spectral cyan-mint motes drifting off the haunted frame
                if (dynBrush && p > 0.04f && p < 0.97f) {
                    float mEnv = sinf(p * kPi);
                    for (int k = 0; k < 20; ++k) {
                        float h1 = MacGenieHash01((uint32_t)k, 211u, baseSeed);
                        float h2 = MacGenieHash01((uint32_t)k, 223u, baseSeed);
                        float h3 = MacGenieHash01((uint32_t)k, 229u, baseSeed);
                        float mx = ox + origW * (0.06f + 0.88f * h1) + sinf(p * 6.0f + h2 * kTwoPi) * 14.0f * dpiScale;
                        float my = oy + origH * (0.12f + 0.82f * h2) - p * (55.0f + 95.0f * h3) * dpiScale * intenGain;
                        float rad = (1.6f + 3.2f * h3) * dpiScale * (1.0f - 0.35f * p);
                        float mAlpha = mEnv * (0.28f + 0.52f * h1);
                        dynBrush->SetColor(D2D1::ColorF(0.48f, 1.0f, 0.92f, mAlpha));
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), rad, rad * 1.35f), dynBrush);
                    }
                }
            } else if (mode == 15) {
                // =============================================================
                // MODE 15: MALWARE CRASH (Virus Glitch Slices + Cascading Error Popup Storm + Kernel Collapse)
                // =============================================================
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                const uint32_t beat = (uint32_t)(p * 24.0f);
                const uint32_t beatSeed = baseSeed + beat * 97u;

                // Final fatal collapse during last 26% (reversed on Open)
                const float colU = std::clamp((p - 0.74f) / 0.26f, 0.0f, 1.0f);
                const float colE = colU * colU;
                const float scX = 1.0f - colE * 0.14f;
                const float scY = 1.0f - colE * 0.96f;
                const float winAlpha = isClosing
                    ? (lastFrame ? 0.0f : std::clamp(1.0f - colE * 1.05f, 0.0f, 1.0f))
                    : (lastFrame ? 1.0f : std::clamp(rawP * 3.8f, 0.0f, 1.0f));

                const float jitterEnv = sinf(std::clamp(p * 1.25f, 0.0f, 1.0f) * kPi) * (0.55f + 0.65f * p) * intenGain;
                const float shakeX = (MacGenieHash01(1u, beat, baseSeed + 13u) - 0.5f) * 16.0f * dpiScale * jitterEnv;
                const float shakeY = (MacGenieHash01(2u, beat, baseSeed + 29u) - 0.5f) * 10.0f * dpiScale * jitterEnv;

                if (winAlpha > 0.01f && scY > 0.01f) {
                    const D2D1::Matrix3x2F bodyMat =
                        D2D1::Matrix3x2F::Translation(-cx, -cy) *
                        D2D1::Matrix3x2F::Scale(scX, scY) *
                        D2D1::Matrix3x2F::Translation(cx + shakeX, cy + shakeY);

                    // 1. Sliced screen-tearing window bands + RGB chromatic split flashes
                    const int nSlices = 14;
                    const float sliceH = origH / (float)nSlices;
                    const float tearAmt = std::clamp((p - 0.04f) / 0.62f, 0.0f, 1.0f) * intenGain;

                    for (int sIdx = 0; sIdx < nSlices; ++sIdx) {
                        float sy0 = oy + (float)sIdx * sliceH;
                        float sy1 = (sIdx == nSlices - 1) ? (oy + origH) : (sy0 + sliceH + 0.6f);
                        float hRoll = MacGenieHash01((uint32_t)sIdx, beat, baseSeed + 41u);
                        float hDir  = MacGenieHash01((uint32_t)sIdx, beat, baseSeed + 83u) - 0.5f;
                        float tearDx = 0.0f;
                        if (hRoll < (0.14f + 0.42f * tearAmt)) {
                            tearDx = hDir * (28.0f + 62.0f * tearAmt) * dpiScale;
                        }
                        rt->SetTransform(bodyMat * D2D1::Matrix3x2F::Translation(tearDx, 0.0f));
                        MacGeniePushClip(rt, D2D1::RectF(ox - 120.0f * dpiScale, sy0, ox + origW + 120.0f * dpiScale, sy1),
                                         D2D1_ANTIALIAS_MODE_ALIASED);
                        rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), winAlpha,
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

                        // Chromatic red/cyan virus glitch tint on torn slices
                        if (dynBrush && fabsf(tearDx) > 3.5f * dpiScale) {
                            bool redBand = ((sIdx + (int)beat) & 1) == 0;
                            dynBrush->SetColor(redBand
                                ? D2D1::ColorF(1.0f, 0.12f, 0.24f, 0.24f * winAlpha)
                                : D2D1::ColorF(0.05f, 0.96f, 0.72f, 0.20f * winAlpha));
                            rt->FillRectangle(D2D1::RectF(ox, sy0, ox + origW, sy1), dynBrush);
                        }
                        rt->PopAxisAlignedClip();
                    }

                    // 2. Corrupted VRAM neon blocks & red/green malware noise bars inside window
                    if (dynBrush && p > 0.08f) {
                        rt->SetTransform(bodyMat);
                        const int nBlocks = 6 + (int)(tearAmt * 14.0f);
                        for (int k = 0; k < nBlocks; ++k) {
                            float bx = ox + MacGenieHash01((uint32_t)k, 11u, beatSeed) * origW * 0.84f;
                            float by = oy + MacGenieHash01((uint32_t)k, 23u, beatSeed) * origH * 0.88f;
                            float bw = (18.0f + MacGenieHash01((uint32_t)k, 37u, beatSeed) * 92.0f) * dpiScale;
                            float bh = (3.5f + MacGenieHash01((uint32_t)k, 53u, beatSeed) * 14.0f) * dpiScale;
                            uint32_t palIdx = (uint32_t)(k + beat) % 4u;
                            D2D1_COLOR_F blkCol =
                                (palIdx == 0u) ? D2D1::ColorF(0.98f, 0.12f, 0.26f, 0.68f * winAlpha) :
                                (palIdx == 1u) ? D2D1::ColorF(0.10f, 0.98f, 0.42f, 0.56f * winAlpha) :
                                (palIdx == 2u) ? D2D1::ColorF(0.05f, 0.88f, 1.00f, 0.54f * winAlpha) :
                                                 D2D1::ColorF(0.05f, 0.04f, 0.07f, 0.82f * winAlpha);
                            dynBrush->SetColor(blkCol);
                            rt->FillRectangle(D2D1::RectF(bx, by, fminf(ox + origW, bx + bw), fminf(oy + origH, by + bh)), dynBrush);
                        }

                        // Crimson kernel panic wash right as the crash hits
                        if (p > 0.58f) {
                            float panicA = std::clamp((p - 0.58f) / 0.22f, 0.0f, 1.0f) * 0.36f * winAlpha;
                            dynBrush->SetColor(D2D1::ColorF(0.88f, 0.05f, 0.14f, panicA));
                            rt->FillRectangle(D2D1::RectF(ox, oy, ox + origW, oy + origH), dynBrush);
                        }
                    }

                    // 3. Cascading Retro Malware / Critical Error Popup Storm!
                    if (dynBrush && whiteBrush && p > 0.12f) {
                        static constexpr const wchar_t* kErrTitles[8] = {
                            L"CRITICAL ERROR", L"VIRUS DETECTED", L"0xDEAD_BEEF", L"SYSTEM HALTED",
                            L"KERNEL PANIC", L"TROJAN.WIN32", L"MEM CORRUPT", L"FATAL FAULT"
                        };
                        static constexpr const wchar_t* kErrBodies[8] = {
                            L"Access violation at 0x00F4", L"Malware payload active!",
                            L"Stack frame overwritten", L"Process terminated (0xC5)",
                            L"Illegal opcode in ring 0", L"Registry lock compromised",
                            L"Heap corruption detected", L"Unrecoverable crash dump"
                        };
                        const float dlgW = std::clamp(origW * 0.44f, 172.0f * dpiScale, 250.0f * dpiScale);
                        const float dlgH = std::clamp(origH * 0.28f, 76.0f * dpiScale, 108.0f * dpiScale);
                        const float barH = dlgH * 0.27f;
                        const float dlgR = 5.0f * dpiScale;

                        for (int d = 0; d < 8; ++d) {
                            const float appearAt = 0.12f + (float)d * 0.068f;
                            if (p < appearAt) continue;
                            float popT = std::clamp((p - appearAt) / 0.07f, 0.0f, 1.0f);
                            float popSc = 0.78f + 0.22f * (1.0f - (1.0f - popT) * (1.0f - popT));
                            float dAlpha = winAlpha * popT;
                            if (dAlpha < 0.02f) continue;

                            // Diagonal cascade + slight deterministic scatter around the window
                            float frac = (float)d / 7.0f;
                            float hx = (MacGenieHash01((uint32_t)d, 131u, baseSeed) - 0.5f) * origW * 0.28f;
                            float hy = (MacGenieHash01((uint32_t)d, 157u, baseSeed) - 0.5f) * origH * 0.16f;
                            float dx = ox + origW * (0.04f + frac * 0.52f) + hx;
                            float dy = oy + origH * (0.04f + frac * 0.58f) + hy;
                            float dcx = dx + dlgW * 0.5f;
                            float dcy = dy + dlgH * 0.5f;

                            rt->SetTransform(
                                D2D1::Matrix3x2F::Translation(-dcx, -dcy) *
                                D2D1::Matrix3x2F::Scale(popSc, popSc) *
                                D2D1::Matrix3x2F::Translation(dcx, dcy) *
                                bodyMat);

                            // Soft drop shadow
                            dynBrush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.42f * dAlpha));
                            rt->FillRoundedRectangle(
                                D2D1::RoundedRect(D2D1::RectF(dx + 4.0f * dpiScale, dy + 5.0f * dpiScale,
                                                              dx + dlgW + 4.0f * dpiScale, dy + dlgH + 5.0f * dpiScale),
                                                  dlgR, dlgR), dynBrush);

                            // Dark cyber-alert window body
                            dynBrush->SetColor(D2D1::ColorF(0.10f, 0.11f, 0.14f, 0.96f * dAlpha));
                            rt->FillRoundedRectangle(
                                D2D1::RoundedRect(D2D1::RectF(dx, dy, dx + dlgW, dy + dlgH), dlgR, dlgR), dynBrush);

                            // Red/Crimson alert titlebar
                            bool warnAmber = (d % 3 == 2);
                            dynBrush->SetColor(warnAmber
                                ? D2D1::ColorF(0.86f, 0.42f, 0.06f, 0.98f * dAlpha)
                                : D2D1::ColorF(0.84f, 0.11f, 0.20f, 0.98f * dAlpha));
                            rt->FillRectangle(D2D1::RectF(dx + 1.0f, dy + 1.0f, dx + dlgW - 1.0f, dy + barH), dynBrush);

                            // Crisp frame border
                            dynBrush->SetColor(warnAmber
                                ? D2D1::ColorF(1.0f, 0.68f, 0.22f, 0.85f * dAlpha)
                                : D2D1::ColorF(1.0f, 0.28f, 0.36f, 0.85f * dAlpha));
                            rt->DrawRoundedRectangle(
                                D2D1::RoundedRect(D2D1::RectF(dx + 0.5f, dy + 0.5f, dx + dlgW - 0.5f, dy + dlgH - 0.5f),
                                                  dlgR, dlgR), dynBrush, 1.3f * dpiScale);

                            // Titlebar close [X] box
                            float xbS = barH * 0.62f;
                            float xbX = dx + dlgW - xbS - 5.0f * dpiScale;
                            float xbY = dy + (barH - xbS) * 0.5f;
                            dynBrush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.30f * dAlpha));
                            rt->FillRectangle(D2D1::RectF(xbX, xbY, xbX + xbS, xbY + xbS), dynBrush);
                            whiteBrush->SetOpacity(0.92f * dAlpha);
                            rt->DrawLine(D2D1::Point2F(xbX + 3.0f * dpiScale, xbY + 3.0f * dpiScale),
                                         D2D1::Point2F(xbX + xbS - 3.0f * dpiScale, xbY + xbS - 3.0f * dpiScale),
                                         whiteBrush, 1.3f * dpiScale);
                            rt->DrawLine(D2D1::Point2F(xbX + xbS - 3.0f * dpiScale, xbY + 3.0f * dpiScale),
                                         D2D1::Point2F(xbX + 3.0f * dpiScale, xbY + xbS - 3.0f * dpiScale),
                                         whiteBrush, 1.3f * dpiScale);

                            // Circular Red X / Amber ! Alert Badge
                            float iconR = dlgH * 0.145f;
                            float icx = dx + 14.0f * dpiScale + iconR;
                            float icy = dy + barH + (dlgH - barH) * 0.42f;
                            dynBrush->SetColor(warnAmber
                                ? D2D1::ColorF(0.96f, 0.72f, 0.12f, 0.96f * dAlpha)
                                : D2D1::ColorF(0.92f, 0.14f, 0.22f, 0.96f * dAlpha));
                            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icx, icy), iconR, iconR), dynBrush);
                            if (warnAmber) {
                                dynBrush->SetColor(D2D1::ColorF(0.08f, 0.06f, 0.02f, dAlpha));
                                rt->DrawLine(D2D1::Point2F(icx, icy - iconR * 0.52f),
                                             D2D1::Point2F(icx, icy + iconR * 0.16f), dynBrush, 2.0f * dpiScale);
                                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icx, icy + iconR * 0.44f),
                                                              1.3f * dpiScale, 1.3f * dpiScale), dynBrush);
                            } else {
                                float xr = iconR * 0.44f;
                                rt->DrawLine(D2D1::Point2F(icx - xr, icy - xr), D2D1::Point2F(icx + xr, icy + xr),
                                             whiteBrush, 1.8f * dpiScale);
                                rt->DrawLine(D2D1::Point2F(icx + xr, icy - xr), D2D1::Point2F(icx - xr, icy + xr),
                                             whiteBrush, 1.8f * dpiScale);
                            }

                            // Dialog title & error message text via DirectWrite
                            if (tfTitle && tfMono) {
                                const wchar_t* tStr = kErrTitles[d];
                                const wchar_t* bStr = kErrBodies[d];
                                MacGenieDrawText(rt, tStr, (UINT32)wcslen(tStr), tfTitle,
                                                 D2D1::RectF(dx + 6.0f * dpiScale, dy + 1.0f, xbX - 4.0f * dpiScale, dy + barH),
                                                 whiteBrush);
                                dynBrush->SetColor(D2D1::ColorF(0.88f, 0.92f, 0.96f, 0.94f * dAlpha));
                                MacGenieDrawText(rt, bStr, (UINT32)wcslen(bStr), tfMono,
                                                 D2D1::RectF(icx + iconR + 9.0f * dpiScale, dy + barH + 7.0f * dpiScale,
                                                             dx + dlgW - 8.0f * dpiScale, dy + dlgH - 22.0f * dpiScale),
                                                 dynBrush);
                            }

                            // Classic [ OK ] button pill
                            float btnW = 46.0f * dpiScale, btnH = 17.0f * dpiScale;
                            float btnX = dx + dlgW - btnW - 9.0f * dpiScale;
                            float btnY = dy + dlgH - btnH - 7.0f * dpiScale;
                            dynBrush->SetColor(D2D1::ColorF(0.22f, 0.24f, 0.30f, 0.95f * dAlpha));
                            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(btnX, btnY, btnX + btnW, btnY + btnH),
                                                                       3.0f * dpiScale, 3.0f * dpiScale), dynBrush);
                            dynBrush->SetColor(D2D1::ColorF(0.75f, 0.78f, 0.84f, 0.65f * dAlpha));
                            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(btnX, btnY, btnX + btnW, btnY + btnH),
                                                                       3.0f * dpiScale, 3.0f * dpiScale), dynBrush, 0.9f * dpiScale);
                            if (tfTitle) {
                                MacGenieDrawText(rt, L"OK", 2, tfTitle, D2D1::RectF(btnX, btnY, btnX + btnW, btnY + btnH), whiteBrush);
                            }
                            whiteBrush->SetOpacity(1.0f);
                        }
                    }
                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                }
            } else if (mode == 16 && !crVerts.empty() && !crTris.empty()) {
                // =============================================================
                // MODE 16: PAPER CRUMPLE & TOSS (3D Faceted Paper Ball Crumple + Parabolic Gravity Toss)
                // =============================================================
                const float intenGain = std::clamp(inten, 0.55f, 1.45f);
                const float crumpleU = std::clamp(p / 0.56f, 0.0f, 1.0f);
                const float crumpleE = crumpleU * crumpleU * (3.0f - 2.0f * crumpleU);
                const float tossU = std::clamp((p - 0.50f) / 0.50f, 0.0f, 1.0f);
                const float tossE = tossU * tossU;
                const float ballAlpha = isClosing
                    ? (lastFrame ? 0.0f : std::clamp(1.0f - std::clamp((p - 0.84f) / 0.16f, 0.0f, 1.0f), 0.0f, 1.0f))
                    : (lastFrame ? 1.0f : std::clamp(rawP * 4.2f, 0.0f, 1.0f));

                if (ballAlpha > 0.01f) {
                    // Stage 2: playful upward pop -> parabolic gravity toss arc + 3D tumble
                    const float arcUp = -sinf(tossU * kPi) * (88.0f * dpiScale * intenGain);
                    const float tossX = tossU * (118.0f * dpiScale * intenGain);
                    const float tossY = arcUp + tossE * (255.0f * dpiScale * intenGain);
                    const float tossScale = 1.0f - 0.48f * tossE;

                    // Hand-squeeze recoil pulse right as the ball finishes crumpling
                    const float squeezePulse = 1.0f - 0.075f * sinf(crumpleU * kPi) * intenGain;
                    const float totalScale = squeezePulse * tossScale;

                    const float rotX = crumpleE * 0.42f + tossU * 4.35f * intenGain;
                    const float rotY = crumpleE * 0.56f + tossU * 5.20f * intenGain;
                    const float rotZ = crumpleE * 0.24f + tossU * 3.15f * intenGain;
                    const float cxX = cosf(rotX), sxX = sinf(rotX);
                    const float cyY = cosf(rotY), syY = sinf(rotY);
                    const float czZ = cosf(rotZ), szZ = sinf(rotZ);
                    const float fov = fmaxf(origW, origH) * 1.48f;

                    // Soft floating drop shadow beneath the crumpling & tossing paper ball
                    if (dynBrush && crumpleE > 0.05f) {
                        float shRad = fminf(origW, origH) * (0.28f - 0.09f * crumpleE) * totalScale;
                        float shY = cy + tossY + shRad * 1.15f + 16.0f * dpiScale;
                        float shA = 0.26f * crumpleE * (1.0f - 0.55f * tossU) * ballAlpha;
                        dynBrush->SetColor(D2D1::ColorF(0.02f, 0.03f, 0.05f, shA));
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + tossX, shY), shRad * 1.05f, shRad * 0.34f), dynBrush);
                    }

                    // Transform and perspective-project all 63 vertices
                    for (int i = 0; i < kCrVerts; ++i) {
                        const CrumpleVert& cv = crVerts[i];
                        float lt = std::clamp((crumpleU - cv.foldDelay) / fmaxf(0.25f, 1.0f - cv.foldDelay), 0.0f, 1.0f);
                        float le = lt * lt * (3.0f - 2.0f * lt);
                        float midCrease = sinf(le * kPi);

                        float x = (cv.x0 + (cv.tx - cv.x0) * le) * totalScale;
                        float y = (cv.y0 + (cv.ty - cv.y0) * le) * totalScale;
                        float z = (cv.tz * le + cv.midZ * midCrease * 0.65f) * totalScale;

                        // 3D rotation: X -> Y -> Z
                        float y1 = y * cxX - z * sxX;
                        float z1 = y * sxX + z * cxX;
                        float x2 = x * cyY + z1 * syY;
                        float z2 = -x * syY + z1 * cyY;
                        float x3 = x2 * czZ - y1 * szZ;
                        float y3 = x2 * szZ + y1 * czZ;

                        float persp = fov / fmaxf(120.0f, fov - z2);
                        crProj[i].sx = cx + tossX + x3 * persp;
                        crProj[i].sy = cy + tossY + y3 * persp;
                        crProj[i].rx = x3;
                        crProj[i].ry = y3;
                        crProj[i].rz = z2;
                    }

                    // Painter's algorithm: sort triangles back-to-front by average rotated Z
                    for (auto& tri : crTris) {
                        tri.avgZ = (crProj[tri.i0].rz + crProj[tri.i1].rz + crProj[tri.i2].rz) * 0.3333333f;
                    }
                    std::sort(crTris.begin(), crTris.end(),
                              [](const CrumpleTri& a, const CrumpleTri& b) { return a.avgZ < b.avgZ; });

                    rt->SetTransform(D2D1::Matrix3x2F::Identity());
                    for (const auto& tri : crTris) {
                        const CrumpleProj& p0 = crProj[tri.i0];
                        const CrumpleProj& p1 = crProj[tri.i1];
                        const CrumpleProj& p2 = crProj[tri.i2];

                        // Skip degenerate slivers
                        float cross2D = (p1.sx - p0.sx) * (p2.sy - p0.sy) - (p1.sy - p0.sy) * (p2.sx - p0.sx);
                        if (fabsf(cross2D) < 0.25f) continue;

                        // Expand triangle 0.45px outward from centroid to prevent subpixel cracks
                        float mcx = (p0.sx + p1.sx + p2.sx) * 0.3333333f;
                        float mcy = (p0.sy + p1.sy + p2.sy) * 0.3333333f;
                        auto expandPt = [&](float px, float py) -> D2D1_POINT_2F {
                            float vx = px - mcx, vy = py - mcy;
                            float vl = sqrtf(vx * vx + vy * vy);
                            if (vl > 0.001f) {
                                float padPx = 0.48f;
                                return D2D1::Point2F(px + vx / vl * padPx, py + vy / vl * padPx);
                            }
                            return D2D1::Point2F(px, py);
                        };
                        D2D1_POINT_2F d0 = expandPt(p0.sx, p0.sy);
                        D2D1_POINT_2F d1 = expandPt(p1.sx, p1.sy);
                        D2D1_POINT_2F d2 = expandPt(p2.sx, p2.sy);

                        // 3D normal for crisp directional paper crease shading
                        float ex1 = p1.rx - p0.rx, ey1 = p1.ry - p0.ry, ez1 = p1.rz - p0.rz;
                        float ex2 = p2.rx - p0.rx, ey2 = p2.ry - p0.ry, ez2 = p2.rz - p0.rz;
                        float nx = ey1 * ez2 - ez1 * ey2;
                        float ny = ez1 * ex2 - ex1 * ez2;
                        float nz = ex1 * ey2 - ey1 * ex2;
                        float nLen = sqrtf(nx * nx + ny * ny + nz * nz);
                        if (nLen > 1e-4f) { nx /= nLen; ny /= nLen; nz /= nLen; }
                        else { nx = 0.0f; ny = 0.0f; nz = 1.0f; }
                        if (cross2D < 0.0f) { nx = -nx; ny = -ny; nz = -nz; }
                        float ndotl = std::clamp(nx * (-0.38f) + ny * (-0.54f) + fabsf(nz) * 0.75f, 0.0f, 1.0f);

                        ID2D1PathGeometry* triGeo = nullptr;
                        if (SUCCEEDED(g_d2dFactory->CreatePathGeometry(&triGeo)) && triGeo) {
                            ID2D1GeometrySink* sink = nullptr;
                            if (SUCCEEDED(triGeo->Open(&sink)) && sink) {
                                sink->BeginFigure(d0, D2D1_FIGURE_BEGIN_FILLED);
                                sink->AddLine(d1);
                                sink->AddLine(d2);
                                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                                sink->Close();
                                sink->Release();

                                if (cross2D >= 0.0f) {
                                    // Front-facing window surface: exact 2D affine texture warp
                                    const CrumpleVert& v0 = crVerts[tri.i0];
                                    const CrumpleVert& v1 = crVerts[tri.i1];
                                    const CrumpleVert& v2 = crVerts[tri.i2];
                                    float du1 = v1.u - v0.u, dv1 = v1.v - v0.v;
                                    float du2 = v2.u - v0.u, dv2 = v2.v - v0.v;
                                    float det = du1 * dv2 - du2 * dv1;
                                    if (fabsf(det) > 1e-4f) {
                                        float invDet = 1.0f / det;
                                        float dx1 = p1.sx - p0.sx, dy1 = p1.sy - p0.sy;
                                        float dx2 = p2.sx - p0.sx, dy2 = p2.sy - p0.sy;
                                        D2D1_MATRIX_3X2_F aff;
                                        aff._11 = (dx1 * dv2 - dx2 * dv1) * invDet;
                                        aff._12 = (dy1 * dv2 - dy2 * dv1) * invDet;
                                        aff._21 = (dx2 * du1 - dx1 * du2) * invDet;
                                        aff._22 = (dy2 * du1 - dy1 * du2) * invDet;
                                        aff._31 = p0.sx - (aff._11 * v0.u + aff._21 * v0.v);
                                        aff._32 = p0.sy - (aff._12 * v0.u + aff._22 * v0.v);
                                        bmpBrush->SetTransform(aff);
                                        bmpBrush->SetOpacity(ballAlpha);
                                        rt->FillGeometry(triGeo, bmpBrush);
                                    }

                                    // Directional paper crease shadow / highlight overlay
                                    if (dynBrush && crumpleE > 0.01f) {
                                        if (ndotl < 0.62f) {
                                            float shA = (0.62f - ndotl) * 0.92f * crumpleE * ballAlpha;
                                            dynBrush->SetColor(D2D1::ColorF(0.05f, 0.06f, 0.09f, fminf(0.62f, shA)));
                                            rt->FillGeometry(triGeo, dynBrush);
                                        } else {
                                            float hiA = (ndotl - 0.62f) * 0.62f * crumpleE * ballAlpha;
                                            dynBrush->SetColor(D2D1::ColorF(1.0f, 0.99f, 0.96f, fminf(0.32f, hiA)));
                                            rt->FillGeometry(triGeo, dynBrush);
                                        }
                                    }
                                } else if (dynBrush) {
                                    // Back-facing folded paper underside: matte cream/off-white paper stock
                                    float shade = 0.56f + 0.44f * ndotl;
                                    dynBrush->SetColor(D2D1::ColorF(0.92f * shade, 0.90f * shade, 0.86f * shade, ballAlpha));
                                    rt->FillGeometry(triGeo, dynBrush);
                                }

                                // Subtle crisp paper crease ridge lines as the sheet folds
                                if (dynBrush && crumpleE > 0.06f) {
                                    float lineA = 0.22f * crumpleE * ballAlpha;
                                    dynBrush->SetColor(ndotl > 0.65f
                                        ? D2D1::ColorF(1.0f, 0.99f, 0.96f, lineA * 1.15f)
                                        : D2D1::ColorF(0.10f, 0.11f, 0.14f, lineA));
                                    rt->DrawGeometry(triGeo, dynBrush, 0.75f * dpiScale);
                                }
                            }
                            triGeo->Release();
                        }
                    }
                    bmpBrush->SetTransform(D2D1::Matrix3x2F::Identity());
                    bmpBrush->SetOpacity(1.0f);
                }
            }

            rt->SetTransform(D2D1::Matrix3x2F::Identity());
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (isClosing) {
        if (!d2dOk) MacGenieSkipRender(data);
        MacGenieFinishClose(data);
    } else if (data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    for (auto& sh : glassShards) {
        if (sh.geo) sh.geo->Release();
    }
    glassShards.clear();
    glassMicroCracks.clear();
    for (int t = 0; t < 4; ++t) {
        if (pixBmp[t]) pixBmp[t]->Release();
    }
    if (phantomSpectralBmp) phantomSpectralBmp->Release();
    if (phantomGhostBmp) phantomGhostBmp->Release();
    if (inkWireBmp) inkWireBmp->Release();
    if (magBmp) magBmp->Release();
    if (cyanBmp) cyanBmp->Release();
    if (slashHalfB) slashHalfB->Release();
    if (slashHalfA) slashHalfA->Release();
    if (sakugaBmp) sakugaBmp->Release();
    if (asciiBmp) asciiBmp->Release();
    if (tfAscii) tfAscii->Release();
    if (tfRainBack) tfRainBack->Release();
    if (tfRain) tfRain->Release();
    if (tfTitle) tfTitle->Release();
    if (tfMonoBold) tfMonoBold->Release();
    if (tfMono) tfMono->Release();
    if (dwFactory) dwFactory->Release();
    if (dynBrush) dynBrush->Release();
    if (whiteBrush) whiteBrush->Release();
    if (shadeBrush) shadeBrush->Release();
    if (warmBrush) warmBrush->Release();
    if (glowBrush) glowBrush->Release();
    if (accentBrush) accentBrush->Release();
    if (bmpBrush) bmpBrush->Release();
    if (fxBmp) fxBmp->Release();
    if (snapshotBmp) snapshotBmp->Release();
    if (rt) rt->Release();
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }
    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}


// -------------------------------------------------------------------------
// MOTION PACK ENGINE (Minimize, Restore, Open & Close — GPU Direct2D)
// 0 = Suction · 1 = Magic Lamp · 2 = Accordion Fold · 3 = 3D Card Tuck
// 4 = Liquid Drop · 5 = Perspective Taper
// -------------------------------------------------------------------------
static int MacGenieResolveMotionKind(MacGenieAnimData const* data) {
    if (data->isClosing) {
        if (data->effectStyle == MACGENIE_CLOSE_SUCTION) return 0;
        if (data->effectStyle == MACGENIE_CLOSE_MAGIC_LAMP) return 1;
        if (data->effectStyle == MACGENIE_CLOSE_ACCORDION) return 2;
        if (data->effectStyle == MACGENIE_CLOSE_CARD_TUCK) return 3;
        if (data->effectStyle == MACGENIE_CLOSE_LIQUID_DROP) return 4;
        if (data->effectStyle == MACGENIE_CLOSE_TAPER) return 5;
    } else if (data->isLaunch && data->effectStyle != MACGENIE_LAUNCH_MATCH) {
        if (data->effectStyle == MACGENIE_LAUNCH_SUCTION) return 0;
        if (data->effectStyle == MACGENIE_LAUNCH_MAGIC_LAMP) return 1;
        if (data->effectStyle == MACGENIE_LAUNCH_ACCORDION) return 2;
        if (data->effectStyle == MACGENIE_LAUNCH_CARD_TUCK) return 3;
        if (data->effectStyle == MACGENIE_LAUNCH_LIQUID_DROP) return 4;
        if (data->effectStyle == MACGENIE_LAUNCH_TAPER) return 5;
    }
    const int eng = data->resolvedEngine;
    if (eng == MACGENIE_ENGINE_MAGIC_LAMP) return 1;
    if (eng == MACGENIE_ENGINE_ACCORDION) return 2;
    if (eng == MACGENIE_ENGINE_CARD_TUCK) return 3;
    if (eng == MACGENIE_ENGINE_LIQUID_DROP) return 4;
    if (eng == MACGENIE_ENGINE_TAPER) return 5;
    return 0;
}

DWORD WINAPI MacGenieAnimThreadMotionPack(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieAnimData* data = (MacGenieAnimData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const int kind = MacGenieResolveMotionKind(data);
    const float origLeft = (float)data->targetRect.left;
    const float origTop  = (float)data->targetRect.top;
    const float origW    = (float)data->width;
    const float origH    = (float)data->height;
    const float origCx   = origLeft + origW * 0.5f;
    const float origCy   = origTop  + origH * 0.5f;
    const float inten    = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    MONITORINFO mi = { sizeof(MONITORINFO) };
    HMONITOR hMon = data->hMon;
    if (!hMon || !GetMonitorInfoW(hMon, &mi)) {
        mi.rcMonitor = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    const float dpiScale = MacGenieGetMonitorDpi(hMon) / 96.0f;

    float targetCx = std::clamp((float)data->targetDockX, (float)mi.rcMonitor.left, (float)mi.rcMonitor.right);
    float targetCy = data->hasTargetDockY ? (float)data->targetDockY
                                          : ((float)mi.rcMonitor.bottom - 30.0f * dpiScale);
    if (data->isClosing && data->effectStyle == MACGENIE_CLOSE_MATCH) {
        const int cDir = g_closeDirection.load(std::memory_order_relaxed);
        if (cDir == 0) { targetCx = (float)mi.rcMonitor.left + 20.0f * dpiScale; targetCy = origCy; }
        else if (cDir == 1) { targetCx = (float)mi.rcMonitor.right - 20.0f * dpiScale; targetCy = origCy; }
        else if (cDir == 2) { targetCx = origCx; targetCy = (float)mi.rcMonitor.top + 16.0f * dpiScale; }
        else { targetCx = origCx; targetCy = (float)mi.rcMonitor.bottom - 24.0f * dpiScale; }
    }

    const int pad = (int)ceilf(fmaxf(origW, origH) * 0.14f + 44.0f * dpiScale);
    int boundLeft   = std::min((int)origLeft, (int)targetCx) - pad;
    int boundRight  = std::max((int)(origLeft + origW), (int)targetCx) + pad;
    int boundTop    = std::min((int)origTop, (int)targetCy) - pad;
    int boundBottom = std::max((int)(origTop + origH), (int)targetCy) + pad;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft = boundLeft, vTop = boundTop;
    int vWidth = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostExStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostExStyle |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostExStyle, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
            if (data->isRising) SetPropW(hGhost, L"MacGenieGhostRising", (HANDLE)1);
            else SetPropW(hGhost, L"MacGenieGhostFalling", (HANDLE)1);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapshotBmp = nullptr;
    ID2D1SolidColorBrush* shadeBrush = nullptr;
    ID2D1SolidColorBrush* hiBrush = nullptr;
    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapshotBmp);
            rt->CreateSolidColorBrush(D2D1::ColorF(0.02f, 0.03f, 0.06f, 1.0f), &shadeBrush);
            rt->CreateSolidColorBrush(D2D1::ColorF(0.75f, 0.88f, 1.0f, 1.0f), &hiBrush);
        }
    }
    bool d2dOk = (gdiOk && rt && snapshotBmp);

    const double animDur = (double)std::clamp(data->durationMs, 80, 1500);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);
    BOOL firstFrame = TRUE;
    constexpr float kPi = 3.14159265f;

    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;
        const float ox = origLeft - (float)vLeft;
        const float oy = origTop  - (float)vTop;
        const float tx = targetCx - (float)vLeft;
        const float ty = targetCy - (float)vTop;
        const float targetW = fmaxf(28.0f * dpiScale, origW * 0.065f);

        for (;;) {
            if (data->isRising && MacGenieShouldAbortRisingFrame(data->hRealWnd)) break;
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float rawP = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);
            // p: 0 = full resting window, 1 = tucked into target dock/edge
            float p = data->isRising ? (1.0f - rawP) : rawP;
            float e = p * p * (3.0f - 2.0f * p);
            if (data->isRising && g_punchyRestore.load(std::memory_order_relaxed)) {
                float u = 1.0f - powf(1.0f - rawP, 2.7f);
                p = 1.0f - u;
                e = p;
            }

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            if (data->isRising && lastFrame) {
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                rt->DrawBitmap(snapshotBmp, D2D1::RectF(ox, oy, ox + origW, oy + origH), 1.0f,
                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else if (!data->isRising && lastFrame) {
                // Final vanished frame on minimize/close
            } else if (kind == 0) {
                // MODE 0: SUCTION (Clean single-sweep funnel pull into dock)
                const int strips = 44;
                const float sh = origH / (float)strips;
                float pull = powf(e, 1.15f);
                float alpha = std::clamp(1.0f - powf(e, 2.8f), 0.0f, 1.0f);
                for (int i = 0; i < strips; ++i) {
                    float v0 = (float)i / (float)strips;
                    float v1 = (float)(i + 1) / (float)strips;
                    float vm = (v0 + v1) * 0.5f;
                    float lead = powf(vm, 0.72f);
                    float localT = std::clamp(pull * (1.28f - 0.42f * (1.0f - lead)), 0.0f, 1.0f);
                    float s0 = std::clamp(1.0f - powf(localT, 1.30f) * (0.92f + 0.06f * lead), 0.035f, 1.0f);
                    float cxCur = (ox + origW * 0.5f) + (tx - (ox + origW * 0.5f)) * powf(localT, 1.22f);
                    float wCur = fmaxf(targetW * 0.35f, origW * s0);
                    float yTop = oy + v0 * origH;
                    float yBot = oy + v1 * origH;
                    float dy0 = yTop + (ty - yTop) * powf(std::clamp(pull * (1.0f + 0.30f * v0), 0.0f, 1.0f), 1.35f);
                    float dy1 = yBot + (ty - yBot) * powf(std::clamp(pull * (1.0f + 0.30f * v1), 0.0f, 1.0f), 1.35f);
                    if (dy1 <= dy0 + 0.2f) dy1 = dy0 + 0.5f;
                    rt->DrawBitmap(snapshotBmp,
                                   D2D1::RectF(cxCur - wCur * 0.5f, dy0, cxCur + wCur * 0.5f, dy1 + 0.5f),
                                   alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                   D2D1::RectF(0.0f, v0 * origH, origW, v1 * origH));
                }
            } else if (kind == 1) {
                // MODE 1: MAGIC LAMP (Playful S-wave ribbon snaking into dock)
                const int strips = 48;
                float alpha = std::clamp(1.0f - powf(e, 3.0f), 0.0f, 1.0f);
                float waveAmp = origW * 0.14f * sinf(e * kPi) * inten;
                for (int i = 0; i < strips; ++i) {
                    float v0 = (float)i / (float)strips;
                    float v1 = (float)(i + 1) / (float)strips;
                    float vm = (v0 + v1) * 0.5f;
                    float delay = (1.0f - vm) * 0.24f;
                    float lp = std::clamp((e - delay) / 0.76f, 0.0f, 1.0f);
                    float le = lp * lp * (3.0f - 2.0f * lp);
                    float pinch = 1.0f - 0.91f * powf(le, 1.15f);
                    float wCur = fmaxf(targetW * 0.32f, origW * pinch);
                    float sway = sinf(vm * 6.8f - e * 10.5f) * waveAmp * (1.0f - le * 0.75f);
                    float cxCur = (ox + origW * 0.5f) + (tx - (ox + origW * 0.5f)) * powf(le, 1.1f) + sway;
                    float dy0 = (oy + v0 * origH) + (ty - (oy + v0 * origH)) * powf(std::clamp((e - (1.0f - v0) * 0.22f) / 0.78f, 0.0f, 1.0f), 1.35f);
                    float dy1 = (oy + v1 * origH) + (ty - (oy + v1 * origH)) * powf(std::clamp((e - (1.0f - v1) * 0.22f) / 0.78f, 0.0f, 1.0f), 1.35f);
                    if (dy1 <= dy0 + 0.2f) dy1 = dy0 + 0.5f;
                    rt->DrawBitmap(snapshotBmp,
                                   D2D1::RectF(cxCur - wCur * 0.5f, dy0, cxCur + wCur * 0.5f, dy1 + 0.5f),
                                   alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                   D2D1::RectF(0.0f, v0 * origH, origW, v1 * origH));
                }
            } else if (kind == 2) {
                // MODE 2: ACCORDION FOLD (Pleated horizontal folds collapsing cleanly toward dock)
                const int folds = 8;
                float foldP = std::clamp(e * 1.12f, 0.0f, 1.0f);
                float cosF = fmaxf(0.04f, cosf(foldP * kPi * 0.485f));
                float alpha = std::clamp(1.0f - powf(e, 2.6f), 0.0f, 1.0f);
                float totalH = origH * cosF;
                float baseW = origW * (1.0f - 0.84f * powf(e, 1.35f));
                float curCx = (ox + origW * 0.5f) + (tx - (ox + origW * 0.5f)) * powf(e, 1.15f);
                float curTop = oy + (ty - totalH * 0.5f - oy) * powf(e, 1.15f);
                float panelH = totalH / (float)folds;
                for (int i = 0; i < folds; ++i) {
                    float v0 = (float)i / (float)folds;
                    float v1 = (float)(i + 1) / (float)folds;
                    bool odd = (i % 2 == 1);
                    float dir = odd ? -1.0f : 1.0f;
                    float y0 = curTop + (float)i * panelH;
                    float skewX = dir * 16.0f * dpiScale * sinf(foldP * kPi * 0.5f) * inten * (1.0f - e * 0.5f);
                    D2D1::Matrix3x2F mat =
                        D2D1::Matrix3x2F::Translation(-(curCx), -(y0 + panelH * 0.5f)) *
                        D2D1::Matrix3x2F::Skew(atan2f(skewX, fmaxf(8.0f, panelH)) * 18.0f, 0.0f) *
                        D2D1::Matrix3x2F::Translation(curCx, y0 + panelH * 0.5f);
                    rt->SetTransform(mat);
                    D2D1_RECT_F dst = D2D1::RectF(curCx - baseW * 0.5f, y0, curCx + baseW * 0.5f, y0 + panelH + 0.6f);
                    rt->DrawBitmap(snapshotBmp, dst, alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                   D2D1::RectF(0.0f, v0 * origH, origW, v1 * origH));
                    if (shadeBrush && odd) {
                        shadeBrush->SetOpacity(0.32f * sinf(foldP * kPi * 0.5f) * alpha);
                        rt->FillRectangle(dst, shadeBrush);
                    }
                }
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
            } else if (kind == 3) {
                // MODE 3: 3D CARD TUCK (Crisp perspective tilt & slide tuck into dock)
                const int slices = 28;
                float tilt = sinf(e * kPi * 0.5f) * inten;
                float sc = fmaxf(0.06f, 1.0f - 0.90f * powf(e, 1.18f));
                float alpha = std::clamp(1.0f - powf(e, 2.5f), 0.0f, 1.0f);
                float curCx = (ox + origW * 0.5f) + (tx - (ox + origW * 0.5f)) * powf(e, 1.08f);
                float curCy = (oy + origH * 0.5f) + (ty - (oy + origH * 0.5f)) * powf(e, 1.12f)
                              - sinf(e * kPi) * 28.0f * dpiScale * inten;
                float hCur = origH * sc * (1.0f - 0.42f * tilt);
                for (int i = 0; i < slices; ++i) {
                    float v0 = (float)i / (float)slices;
                    float v1 = (float)(i + 1) / (float)slices;
                    float vm = (v0 + v1) * 0.5f;
                    // Bottom narrows/widens for genuine 3D pitched card foreshortening
                    float persp = 1.0f + (vm - 0.5f) * 0.42f * tilt;
                    float wCur = origW * sc * persp;
                    float y0 = curCy - hCur * 0.5f + v0 * hCur;
                    float y1 = curCy - hCur * 0.5f + v1 * hCur;
                    D2D1_RECT_F dst = D2D1::RectF(curCx - wCur * 0.5f, y0, curCx + wCur * 0.5f, y1 + 0.5f);
                    rt->DrawBitmap(snapshotBmp, dst, alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                   D2D1::RectF(0.0f, v0 * origH, origW, v1 * origH));
                }
                if (hiBrush && tilt > 0.05f) {
                    hiBrush->SetOpacity(0.18f * sinf(e * kPi) * alpha);
                    float wTop = origW * sc * (1.0f - 0.21f * tilt);
                    rt->DrawLine(D2D1::Point2F(curCx - wTop * 0.5f, curCy - hCur * 0.5f),
                                 D2D1::Point2F(curCx + wTop * 0.5f, curCy - hCur * 0.5f),
                                 hiBrush, 1.6f * dpiScale);
                }
            } else if (kind == 4) {
                // MODE 4: LIQUID DROP (Elastic squash/stretch droplet plunging into dock)
                float squash = sinf(e * kPi);
                float scX = fmaxf(0.05f, (1.0f - 0.90f * powf(e, 1.15f)) * (1.0f - 0.34f * squash * inten));
                float scY = fmaxf(0.05f, (1.0f - 0.88f * powf(e, 1.30f)) * (1.0f + 0.28f * squash * inten));
                float curCx = (ox + origW * 0.5f) + (tx - (ox + origW * 0.5f)) * powf(e, 1.15f);
                float curCy = (oy + origH * 0.5f) + (ty - (oy + origH * 0.5f)) * powf(e, 1.38f);
                float alpha = std::clamp(1.0f - powf(e, 2.7f), 0.0f, 1.0f);
                const int strips = 36;
                float hCur = origH * scY;
                for (int i = 0; i < strips; ++i) {
                    float v0 = (float)i / (float)strips;
                    float v1 = (float)(i + 1) / (float)strips;
                    float vm = (v0 + v1) * 0.5f;
                    // Teardrop bulge at bottom, slender tail at top
                    float bulb = 1.0f + sinf(vm * kPi) * 0.24f * squash * inten - (1.0f - vm) * 0.26f * squash * inten;
                    float wCur = fmaxf(6.0f, origW * scX * bulb);
                    float y0 = curCy - hCur * 0.5f + v0 * hCur;
                    float y1 = curCy - hCur * 0.5f + v1 * hCur;
                    rt->DrawBitmap(snapshotBmp,
                                   D2D1::RectF(curCx - wCur * 0.5f, y0, curCx + wCur * 0.5f, y1 + 0.5f),
                                   alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                   D2D1::RectF(0.0f, v0 * origH, origW, v1 * origH));
                }
            } else {
                // MODE 5: PERSPECTIVE TAPER (Trapezoid runway taper gliding smoothly into dock)
                const int slices = 36;
                float taper = powf(e, 0.92f) * inten;
                float sc = fmaxf(0.05f, 1.0f - 0.92f * powf(e, 1.18f));
                float alpha = std::clamp(1.0f - powf(e, 2.6f), 0.0f, 1.0f);
                float curCx = (ox + origW * 0.5f) + (tx - (ox + origW * 0.5f)) * powf(e, 1.10f);
                float curTop = oy + (ty - oy) * powf(e, 1.25f);
                float hCur = origH * sc;
                for (int i = 0; i < slices; ++i) {
                    float v0 = (float)i / (float)slices;
                    float v1 = (float)(i + 1) / (float)slices;
                    float vm = (v0 + v1) * 0.5f;
                    // Bottom edge tapers narrowly toward the dock slot while top sweeps cleanly after
                    float rowScale = (1.0f - vm * 0.62f * fminf(1.2f, taper)) * sc;
                    float wCur = fmaxf(targetW * 0.30f, origW * rowScale);
                    float rowCx = curCx + (tx - curCx) * vm * 0.35f * e;
                    float y0 = curTop + v0 * hCur;
                    float y1 = curTop + v1 * hCur;
                    rt->DrawBitmap(snapshotBmp,
                                   D2D1::RectF(rowCx - wCur * 0.5f, y0, rowCx + wCur * 0.5f, y1 + 0.5f),
                                   alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                   D2D1::RectF(0.0f, v0 * origH, origW, v1 * origH));
                }
            }

            rt->SetTransform(D2D1::Matrix3x2F::Identity());
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                MacGenieShowGhostAtZOrder(hGhost, data);
                DwmFlush();
                firstFrame = FALSE;
                if (data->hFirstFrameShown) SetEvent(data->hFirstFrameShown);
            } else {
                MacGenieMaintainGhostZOrder(hGhost, data);
            }

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (data->isClosing) {
        if (!d2dOk) MacGenieSkipRender(data);
        MacGenieFinishClose(data);
    } else if (data->isRising && data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieHandleRisingTeardown(data, hGhost);
    } else if (!data->isRising && data->hRealWnd && IsWindow(data->hRealWnd)) {
        if (data->deferredMinimize) {
            SetPropW(data->hRealWnd, L"GenieBypass", (HANDLE)1);
            SendMessageTimeoutW(data->hRealWnd, WM_SYSCOMMAND, SC_MINIMIZE, 0,
                                SMTO_ABORTIFHUNG | SMTO_NORMAL, 500, NULL);
            RemovePropW(data->hRealWnd, L"GenieBypass");
            MacGenieSetCloak(data->hRealWnd, FALSE);
        }
        MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }

    if (hiBrush) hiBrush->Release();
    if (shadeBrush) shadeBrush->Release();
    if (snapshotBmp) snapshotBmp->Release();
    if (rt) rt->Release();
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    DeleteObject(data->hBitmap);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hFirstFrameShown) {
        SetEvent(data->hFirstFrameShown);
        CloseHandle(data->hFirstFrameShown);
    }
    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

// -------------------------------------------------------------------------
// WINDOW DRAG JELLY WOBBLE (Soft Compiz-Style Spring Settle After Drag)
// -------------------------------------------------------------------------
struct MacGenieWobbleData {
    HWND hRealWnd = NULL;
    RECT winRect{};
    HMONITOR hMon = NULL;
    HBITMAP hBmp = NULL;
    void* pBits = nullptr;
    int width = 0, height = 0;
    float velX = 0.0f, velY = 0.0f;
    BOOL isTopmost = FALSE;
};

static DWORD WINAPI MacGenieAnimThreadDragWobble(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieWobbleData* data = (MacGenieWobbleData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float origW = (float)data->width;
    const float origH = (float)data->height;
    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float inten = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    const int pad = (int)ceilf(36.0f * dpiScale * inten);
    int boundLeft   = data->winRect.left - pad;
    int boundTop    = data->winRect.top - pad;
    int boundRight  = data->winRect.right + pad;
    int boundBottom = data->winRect.bottom + pad;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft = boundLeft, vTop = boundTop;
    int vWidth = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostEx = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostEx |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostEx, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* snapBmp = nullptr;
    ID2D1BitmapBrush* bmpBrush = nullptr;
    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt->CreateBitmap(D2D1::SizeU(data->width, data->height), data->pBits, data->width * 4, bmpProps, &snapBmp);
            if (snapBmp) {
                D2D1_BITMAP_BRUSH_PROPERTIES bProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->CreateBitmapBrush(snapBmp, &bProps, nullptr, &bmpBrush);
            }
        }
    }
    bool d2dOk = (gdiOk && rt && bmpBrush);

    if (d2dOk) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;
        const float ox = (float)data->winRect.left - (float)vLeft;
        const float oy = (float)data->winRect.top  - (float)vTop;
        const float cx = ox + origW * 0.5f;
        const float cy = oy + origH * 0.5f;
        const int strips = 28;
        const float sh = origH / (float)strips;
        const double animDur = 300.0;
        const double frameIntervalMs = MacGenieGetFrameIntervalMs();
        HANDLE hFrameTimer = MacGenieCreateFrameTimer();
        LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
        QueryPerformanceFrequency(&qpcFreq);
        QueryPerformanceCounter(&qpcStart);
        BOOL firstFrame = TRUE;

        for (;;) {
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float p = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);

            // Smooth underdamped spring oscillation that decays to exact 0 at p == 1
            float spring = lastFrame ? 0.0f : (expf(-5.2f * p) * sinf(p * 3.14159265f * 3.2f) * (1.0f - p));
            float ampX = data->velX * spring * inten;
            float ampY = data->velY * spring * inten;
            float stretchY = 1.0f + std::clamp(ampY / fmaxf(origH, 220.0f) * 0.85f, -0.055f, 0.055f);
            float stretchX = 1.0f / sqrtf(fmaxf(0.85f, stretchY));

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            for (int i = 0; i < strips; ++i) {
                float y0 = (float)i * sh;
                float y1 = (i == strips - 1) ? origH : ((float)(i + 1) * sh + 0.5f);
                // Top titlebar stays anchored where the mouse released; bottom trails with jelly lag
                float tY = ((y0 + y1) * 0.5f) / fmaxf(origH, 1.0f);
                float bend = tY * tY;
                float dx = ampX * bend;
                float dy = ampY * bend * 0.45f;
                D2D1::Matrix3x2F mat =
                    D2D1::Matrix3x2F::Translation(-origW * 0.5f, -origH * 0.5f) *
                    D2D1::Matrix3x2F::Scale(stretchX, stretchY) *
                    D2D1::Matrix3x2F::Translation(cx + dx, cy + dy);
                rt->SetTransform(mat);
                rt->FillRectangle(D2D1::RectF(0.0f, y0, origW, y1), bmpBrush);
            }
            rt->SetTransform(D2D1::Matrix3x2F::Identity());
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (firstFrame) {
                SetWindowPos(hGhost, data->isTopmost ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                DwmFlush();
                if (data->hRealWnd && IsWindow(data->hRealWnd)) MacGenieSetCloak(data->hRealWnd, TRUE);
                firstFrame = FALSE;
            }
            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
        if (hFrameTimer) CloseHandle(hFrameTimer);
    }

    if (data->hRealWnd && IsWindow(data->hRealWnd)) {
        MacGenieSetCloak(data->hRealWnd, FALSE);
        if (hGhost && !g_unloading.load(std::memory_order_relaxed)) DwmFlush();
    }
    if (bmpBrush) bmpBrush->Release();
    if (snapBmp) snapBmp->Release();
    if (rt) rt->Release();
    if (hMemDC) {
        if (hOldBmp) SelectObject(hMemDC, hOldBmp);
        DeleteDC(hMemDC);
    }
    if (hTargetBmp) DeleteObject(hTargetBmp);
    if (data->hBmp) DeleteObject(data->hBmp);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (hGhost) DestroyWindow(hGhost);
    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

static std::mutex g_DragStartMutex;
static std::unordered_map<HWND, RECT> g_DragStartRects;

static void MacGenieOnEnterSizeMove(HWND hWnd) {
    if (!g_enabled.load(std::memory_order_relaxed) || !g_dragWobble.load(std::memory_order_relaxed)) return;
    if (!IsWindowVisible(hWnd) || IsIconic(hWnd) || IsZoomed(hWnd)) return;
    if (GetAncestor(hWnd, GA_ROOT) != hWnd) return;
    RECT rc{};
    if (GetWindowRect(hWnd, &rc)) {
        std::lock_guard<std::mutex> lock(g_DragStartMutex);
        g_DragStartRects[hWnd] = rc;
    }
}

static void MacGenieOnExitSizeMove(HWND hWnd) {
    RECT startRc{};
    {
        std::lock_guard<std::mutex> lock(g_DragStartMutex);
        auto it = g_DragStartRects.find(hWnd);
        if (it == g_DragStartRects.end()) return;
        startRc = it->second;
        g_DragStartRects.erase(it);
    }
    if (g_unloading.load(std::memory_order_relaxed)) return;
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed) || !g_dragWobble.load(std::memory_order_relaxed)) return;
    if (!IsWindowVisible(hWnd) || IsIconic(hWnd) || IsZoomed(hWnd)) return;
    if (!MacGenieShouldAnimate(hWnd)) return;

    RECT endRc{};
    if (!GetWindowRect(hWnd, &endRc)) return;
    int startW = startRc.right - startRc.left, startH = startRc.bottom - startRc.top;
    int endW = endRc.right - endRc.left, endH = endRc.bottom - endRc.top;
    // Trigger only on drag moves (not border resizes) with noticeable movement
    if (std::abs(endW - startW) > 6 || std::abs(endH - startH) > 6) return;
    float dx = (float)(endRc.left - startRc.left);
    float dy = (float)(endRc.top - startRc.top);
    if (dx * dx + dy * dy < 324.0f) return;

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        if (g_AnimActive.count(hWnd)) return;
        g_AnimActive.insert(hWnd);
    }

    RECT extRc{};
    HBITMAP bmp = NULL;
    void* bits = nullptr;
    int bw = 0, bh = 0;
    bool captured = MacGenieCaptureExtendedDIB(hWnd, extRc, bmp, bits, bw, bh);
    if (!captured || !bmp || !bits || bw < 32 || bh < 32) {
        if (bmp) DeleteObject(bmp);
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(hWnd);
        return;
    }

    HMONITOR hMon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
    float dpiScale = MacGenieGetMonitorDpi(hMon) / 96.0f;
    float maxPush = 24.0f * dpiScale;
    MacGenieWobbleData* wd = new MacGenieWobbleData();
    wd->hRealWnd = hWnd;
    wd->winRect = extRc;
    wd->hMon = hMon;
    wd->hBmp = bmp;
    wd->pBits = bits;
    wd->width = bw;
    wd->height = bh;
    wd->velX = std::clamp(dx * 0.14f, -maxPush, maxPush);
    wd->velY = std::clamp(dy * 0.12f, -maxPush * 0.7f, maxPush * 0.7f);
    wd->isTopmost = (GetWindowLongPtrW(hWnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;

    if (!MacGenieSpawnWorker(MacGenieAnimThreadDragWobble, wd)) {
        DeleteObject(bmp);
        delete wd;
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(hWnd);
    }
}

// -------------------------------------------------------------------------
// Core Setup Engine & Smart Tracking Logic
// -------------------------------------------------------------------------
// Returns TRUE if the worker thread was spawned (the animation is now in flight).
// `originalExStyle` is the window's TRUE extended style, captured by the caller
// BEFORE any WS_EX_LAYERED was added for the hide (rising callers hide first).
// `cloakHidden` says how a rising caller hid the window: TRUE = DWM cloak (restore
// and launch), FALSE = WS_EX_LAYERED + alpha 0 (launch of a Firefox-family first
// window). The deferred* args drive the auto-hide
// "unhide" path (falling only): the caller cloaks the window after our first frame
// and we perform the real minimize at teardown. `isClosing` / `closeMsg` drive the
// close animation (falling only; see MacGenieFinishClose).
// Fast sparse check: returns true if the interior of a captured snapshot is
// completely transparent, pure black, or a single flat unpainted color (common
// on the very first millisecond after restoring a third-party GPU/Chromium app).
static bool MacGenieIsSnapshotBlank(const DWORD* bits, int w, int h) {
    if (!bits || w < 16 || h < 16) return false;
    int x0 = w / 6, x1 = w - w / 6;
    int y0 = h / 5, y1 = h - h / 6;
    if (x1 <= x0 || y1 <= y0) { x0 = 0; x1 = w; y0 = 0; y1 = h; }

    DWORD firstPixel = 0;
    bool haveFirst = false;
    bool allSame = true;
    int nonEmpty = 0;
    const int steps = 12;
    for (int iy = 0; iy < steps; ++iy) {
        int y = y0 + (y1 - y0 - 1) * iy / (steps - 1);
        for (int ix = 0; ix < steps; ++ix) {
            int x = x0 + (x1 - x0 - 1) * ix / (steps - 1);
            DWORD p = bits[y * w + x];
            BYTE a = (BYTE)((p >> 24) & 0xFF);
            if (a != 0) nonEmpty++;
            if (!haveFirst) {
                firstPixel = p;
                haveFirst = true;
            } else if (p != firstPixel) {
                allSame = false;
            }
        }
    }
    if (nonEmpty == 0) return true;
    if (allSame && (firstPixel & 0x00FFFFFFu) == 0) return true;
    return allSame;
}

// Resolves the exact physical-pixel corner radius Windows 11 DWM draws for hWnd:
//  - Maximized (IsZoomed) or borderless fullscreen covering its monitor -> 0px (square)
//  - DWMWA_WINDOW_CORNER_PREFERENCE == DWMWCP_DONOTROUND (1) -> 0px
//  - DWMWA_WINDOW_CORNER_PREFERENCE == DWMWCP_ROUNDSMALL (3) -> 4 DIPs
//  - DWMWA_WINDOW_CORNER_PREFERENCE == DWMWCP_ROUND (2), or DWMWCP_DEFAULT (0) on standard
//    top-level Windows 11 windows (WS_CAPTION / WS_THICKFRAME / ApplicationFrameWindow / SettingsUI) -> 8 DIPs
static float MacGenieGetWindowCornerRadiusPx(HWND hWnd, const RECT& extRect) {
    if (!hWnd || !IsWindow(hWnd) || IsZoomed(hWnd)) return 0.0f;

    HMONITOR hWinMon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (hWinMon && GetMonitorInfoW(hWinMon, &mi)) {
        if (extRect.left <= mi.rcMonitor.left && extRect.top <= mi.rcMonitor.top &&
            extRect.right >= mi.rcMonitor.right && extRect.bottom >= mi.rcMonitor.bottom) {
            return 0.0f;
        }
    }

    // DWMWA_WINDOW_CORNER_PREFERENCE = 33 (0=DEFAULT, 1=DONOTROUND, 2=ROUND, 3=ROUNDSMALL)
    DWORD cornerPref = 0;
    HRESULT hrPref = DwmGetWindowAttribute(hWnd, 33, &cornerPref, sizeof(cornerPref));
    if (SUCCEEDED(hrPref) && cornerPref == 1) return 0.0f;

    // Physical monitor DPI matches what DWM uses to round the window frame (including for DPI-unaware apps)
    UINT dpi = MacGenieGetMonitorDpi(hWinMon);
    if (dpi == 0) dpi = MacGenieGetWindowDpi(hWnd);
    if (dpi == 0) dpi = 96;
    const float dpiScale = (float)dpi / 96.0f;

    if (SUCCEEDED(hrPref) && cornerPref == 3) return 4.0f * dpiScale;
    if (SUCCEEDED(hrPref) && cornerPref == 2) return 8.0f * dpiScale;

    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    if (style & (WS_CAPTION | WS_THICKFRAME)) return 8.0f * dpiScale;

    WCHAR cls[96]{};
    if (GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) &&
        (_wcsicmp(cls, L"ApplicationFrameWindow") == 0 ||
         wcscmp(cls, L"Windhawk_" WH_MOD_ID L"_SettingsUI") == 0)) {
        return 8.0f * dpiScale;
    }
    return 0.0f;
}

// Masks the 4 outer corners of any captured snapshot to `radius` physical pixels with
// 1-pixel SDF anti-aliasing so ALL animation engines (Genie, Classic, Scale, MotionPack,
// Open/Close FX) keep crisp rounded corners instead of turning square mid-animation.
static void MacGenieMaskWindowCorners(DWORD* bits, int w, int h, float radius) {
    if (!bits || w <= 4 || h <= 4 || radius <= 0.5f) return;
    float r = radius;
    float maxR = 0.5f * (float)(w < h ? w : h);
    if (r > maxR) r = maxR;
    int band = (int)ceilf(r) + 1;
    if (band > w / 2) band = w / 2;
    if (band > h / 2) band = h / 2;

    auto maskCorner = [&](int xStart, int xEnd, int yStart, int yEnd,
                          bool fromLeft, bool fromTop) {
        for (int y = yStart; y < yEnd; ++y) {
            float py = (float)y + 0.5f;
            float dy = fromTop ? (r - py) : (py - ((float)h - r));
            if (dy <= 0.0f) continue;
            DWORD* row = bits + (size_t)y * w;
            for (int x = xStart; x < xEnd; ++x) {
                float px = (float)x + 0.5f;
                float dx = fromLeft ? (r - px) : (px - ((float)w - r));
                if (dx <= 0.0f) continue;
                float dist = sqrtf(dx * dx + dy * dy);
                float cov = r + 0.5f - dist;
                if (cov >= 1.0f) continue;
                if (cov <= 0.0f) {
                    row[x] = 0;
                    continue;
                }
                DWORD p = row[x];
                DWORD b = (DWORD)((float)(p & 0xFFu) * cov + 0.5f);
                DWORD g = (DWORD)((float)((p >> 8) & 0xFFu) * cov + 0.5f);
                DWORD rr = (DWORD)((float)((p >> 16) & 0xFFu) * cov + 0.5f);
                DWORD a = (DWORD)((float)((p >> 24) & 0xFFu) * cov + 0.5f);
                if (b > a) b = a;
                if (g > a) g = a;
                if (rr > a) rr = a;
                row[x] = b | (g << 8) | (rr << 16) | (a << 24);
            }
        }
    };

    maskCorner(0, band, 0, band, true, true);
    maskCorner(w - band, w, 0, band, false, true);
    maskCorner(0, band, h - band, h, true, false);
    maskCorner(w - band, w, h - band, h, false, false);
}

bool StartMacGenieAnim(HWND hWnd, BOOL rising, LONG_PTR originalExStyle,
                       BOOL cloakHidden = FALSE, BOOL deferredMinimize = FALSE,
                       BOOL requestedUnhide = FALSE, HWND hNextApp = NULL,
                       BOOL isClosing = FALSE, UINT closeMsg = WM_DESTROY,
                       BOOL retryBlankCapture = FALSE, BOOL isLaunch = FALSE) {
    MacGenieScopedDpiAwareness dpiScope;
    // Bound the snapshot cache: windows closed while minimized (the common
    // WM_DESTROY + PostQuitMessage path never reaches DefWindowProcW, where the
    // usual cleanup lives) would otherwise leave their full DIB behind until
    // unload. Cheap sweep at the single animation entry point.
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        for (auto it = g_SnapshotCache.begin(); it != g_SnapshotCache.end();) {
            if (!IsWindow(it->first)) {
                DeleteObject(it->second.hBmp);
                it = g_SnapshotCache.erase(it);
            } else {
                ++it;
            }
        }
    }

    // "Excluded programs" gate - single choke point for every animation path
    // (all six minimize/restore hooks AND the launch thread funnel through here).
    // Bail exactly like the other early-outs so hook-side state is restored: a
    // rising caller gets its hide undone, a falling caller gets DWM transitions
    // back so the DEFAULT system animation plays for the excluded app.
    if (MacGenieIsExcluded(hWnd)) {
        if (rising) MacGenieUndoRisingHide(hWnd, originalExStyle, cloakHidden);
        else MacGenieSetDwmTransitions(hWnd, TRUE);
        return false;
    }

    // Animation geometry via DWM extended frame bounds (Goal D / bug #4670):
    // GetWindowRect returns the legacy frame (invisible resize borders / shadow),
    // which is offset a few px from where the pixels actually are on composited
    // windows. Snapshot AND warp both use the extended-frame rect, so keyboard /
    // AutoHotkey minimizes are pixel-aligned. Scheme from Potassiumuncher's engine.
    RECT winRect{};
    RECT rect{};
    bool useCachedRectForIconicRise = false;
    float cachedCornerRadius = -1.0f;
    if (rising && IsIconic(hWnd)) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        auto it = g_SnapshotCache.find(hWnd);
        if (it != g_SnapshotCache.end() &&
            (it->second.rect.right - it->second.rect.left) == it->second.w &&
            (it->second.rect.bottom - it->second.rect.top) == it->second.h &&
            it->second.rect.left > -20000 && it->second.rect.top > -20000) {
            rect = it->second.rect;
            winRect = rect;
            cachedCornerRadius = it->second.cornerRadius;
            useCachedRectForIconicRise = true;
        }
    }
    if (!useCachedRectForIconicRise) {
        if (!GetWindowRect(hWnd, &winRect)) {
            if (rising) MacGenieUndoRisingHide(hWnd, originalExStyle, cloakHidden);
            else MacGenieSetDwmTransitions(hWnd, TRUE);
            return false;
        }
        rect = winRect;
        RECT extRect;
        if (SUCCEEDED(DwmGetWindowAttribute(hWnd, DWMWA_EXTENDED_FRAME_BOUNDS, &extRect, sizeof(extRect)))) {
            rect = extRect;
        }
    }
    int w = rect.right - rect.left;
    int h = rect.bottom - rect.top;
    int offsetX = rect.left - winRect.left;
    int offsetY = rect.top - winRect.top;
    int rawW = winRect.right - winRect.left;
    int rawH = winRect.bottom - winRect.top;

    // A window too large to snapshot safely (see MACGENIE_MAX_CANVAS_PIXELS) gets
    // the system animation instead of a multi-hundred-MB allocation.
    if (w <= 0 || h <= 0 || rawW <= 0 || rawH <= 0 ||
        (long long)w * h > MACGENIE_MAX_CANVAS_PIXELS ||
        (long long)rawW * rawH > MACGENIE_MAX_CANVAS_PIXELS) {
        if (rising) MacGenieUndoRisingHide(hWnd, originalExStyle, cloakHidden);
        else MacGenieSetDwmTransitions(hWnd, TRUE);
        return false;
    }

    // If a real Window Close arrives mid-open, interrupt the rising animation so the close
    // plays cleanly. For Minimize, NEVER interrupt a rising animation — queue it instead so
    // the opening animation finishes 100% smoothly and chains into the full minimize!
    bool interruptedRising = false;
    if (!rising && isClosing) {
        interruptedRising = MacGenieInterruptRisingForClose(hWnd);
    } else if (!rising && !isClosing) {
        if (MacGenieTryQueueMinimizeDuringRise(hWnd)) {
            return false;
        }
    } else if (rising && MacGenieIsRisingCancelled(hWnd)) {
        RemovePropW(hWnd, L"GenieRisingAnim");
        RemovePropW(hWnd, L"GenieRestoreActive");
        return false;
    }

    // One genie per window at a time across ALL processes. Any window we animate
    // also counts as "seen", so the launch path won't fire on it later.
    bool blocked = g_unloading.load(std::memory_order_relaxed) ||
                   MacGenieHasActiveGhostFor(hWnd, isClosing);
    if (!blocked) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        blocked = !g_AnimActive.insert(hWnd).second;
        if (!blocked) g_LaunchSeen.insert(hWnd);
    }
    if (!blocked && rising) {
        SetPropW(hWnd, L"GenieRisingAnim", (HANDLE)1);
    }
    if (blocked) {
        if (rising) {
            MacGenieUndoRisingHide(hWnd, originalExStyle, cloakHidden);
        } else {
            bool owned;
            {
                std::lock_guard<std::mutex> lock(g_CacheMutex);
                owned = g_AnimActive.count(hWnd) != 0;
            }
            if (!owned) MacGenieSetDwmTransitions(hWnd, TRUE);
        }
        return false;
    }

    // Monitor the genie targets. Multi-monitor support (experimental) targets the
    // window's monitor; otherwise the primary, which reproduces the old behavior.
    // A close always flows to an edge of the window's own monitor.
    bool multiMon = isClosing || g_multiMonitor.load(std::memory_order_relaxed);
    HMONITOR hMon = multiMon
        ? (useCachedRectForIconicRise
               ? MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST)
               : MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST))
        : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        mi.rcMonitor.left = 0; mi.rcMonitor.top = 0;
        mi.rcMonitor.right = GetSystemMetrics(SM_CXSCREEN);
        mi.rcMonitor.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    int monWidth = mi.rcMonitor.right - mi.rcMonitor.left;

    // Default dock target before UIA (Potassiumuncher's engine): left-aligned
    // taskbars start near the monitor's left, centered ones at its middle.
    // A close doesn't target the taskbar (the render thread picks the edge from the
    // close-direction setting), so it skips the registry, cursor and UIA lookups.
    int learnedTargetX = mi.rcMonitor.left + monWidth / 2;
    int learnedTargetY = 0;
    BOOL hasLearnedTargetY = FALSE;
    const int activeLaunchStyle = (rising && isLaunch)
        ? MacGenieResolveLaunchStyle(g_launchStyle.load(std::memory_order_relaxed))
        : MACGENIE_LAUNCH_MATCH;
    const int activeCloseStyle = isClosing
        ? MacGenieResolveCloseStyle(g_closeStyle.load(std::memory_order_relaxed))
        : MACGENIE_CLOSE_MATCH;
    const bool needsDockTarget = !isClosing && !(rising && isLaunch && activeLaunchStyle != MACGENIE_LAUNCH_MATCH);
    if (needsDockTarget) {
        DWORD alignVal = 1, dataSize = sizeof(alignVal);
        RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                     L"TaskbarAl", RRF_RT_REG_DWORD, NULL, &alignVal, &dataSize);
        learnedTargetX = (alignVal == 0) ? (mi.rcMonitor.left + 160)
                                         : (mi.rcMonitor.left + monWidth / 2);

        // --- Per-window targeting ---
        // UI Automation (GetTaskbarButtonX) matches taskbar buttons by title / process
        // name, which can't reliably tell apart several windows of the SAME process
        // (e.g. multiple Brave profiles): they tie on the process-name score and it
        // resolves them all to the first-opened window's button. So MINE's cursor +
        // per-window signal takes priority; UIA is only a fallback for a window we've
        // never seen minimized from the taskbar (frame 0 of the warp is the identity,
        // so targetDockX is only needed for later frames).
        //
        // 1. Cursor over the taskbar = the user clicked THIS window's own taskbar
        //    button, so its X is exactly the icon - the only fully reliable per-window
        //    signal when windows share a process. Learn it, keyed by HWND (never shared
        //    across sibling windows).
        POINT pt;
        GetCursorPos(&pt);
        RECT workArea;
        MONITORINFO cursorMi;
        cursorMi.cbSize = sizeof(cursorMi);
        if (GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &cursorMi)) {
            workArea = cursorMi.rcWork;
        } else {
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        }

        if (!PtInRect(&workArea, pt)) {
            learnedTargetX = pt.x;                        // steal the click X
            learnedTargetY = pt.y;
            hasLearnedTargetY = TRUE;
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            g_IconPositions[hWnd] = learnedTargetX;       // remember it for this window
        } else {
            // 2. Title-bar / keyboard minimize: locate the taskbar button via UI
            //    Automation (with a short per-monitor burst cache for multi-window
            //    swipes). GetTaskbarButtonX still falls back to the per-window /
            //    per-process cache internally if UIA can't match.
            learnedTargetX = GetTaskbarButtonX(hWnd, learnedTargetX, hMon,
                                               &learnedTargetY, &hasLearnedTargetY);
        }
    }

    MacGenieAnimData* data = new MacGenieAnimData();
    data->hRealWnd = hWnd;
    data->targetRect = rect;
    data->hMon = hMon;
    data->width = w;
    data->height = h;
    data->isRising = rising;
    data->targetDockX = learnedTargetX;
    data->targetDockY = learnedTargetY;
    data->hasTargetDockY = hasLearnedTargetY;
    data->originalExStyle = originalExStyle;
    data->hiddenByCloak = cloakHidden;
    data->hFirstFrameShown = NULL;
    data->durationMs = isClosing ? g_closeDurationMs.load(std::memory_order_relaxed)
                       : (rising && isLaunch) ? g_launchDurationMs.load(std::memory_order_relaxed)
                                              : g_durationMs.load(std::memory_order_relaxed);
    data->requestedUnhide = requestedUnhide;
    data->hNextApp = hNextApp;
    data->unhideDurationMs = g_unhideDurationMs.load(std::memory_order_relaxed);
    data->deferredMinimize = deferredMinimize;
    data->isClosing = isClosing;
    data->closeMsg = closeMsg;
    data->hBlocker = (!rising && !isClosing) ? MacGenieFindAppBlockerAbove(hWnd, rect) : NULL;
    data->isTopmost = (data->hBlocker == NULL) ? TRUE : FALSE;
    data->isLaunch = isLaunch;
    data->effectStyle = isClosing ? activeCloseStyle : activeLaunchStyle;
    data->resolvedEngine = MacGenieResolveMinimizeEngine(
        rising && !isLaunch && !isClosing,
        g_engine.load(std::memory_order_relaxed),
        g_restoreStyle.load(std::memory_order_relaxed));
    data->cornerRadius = (useCachedRectForIconicRise && cachedCornerRadius >= 0.0f)
                             ? cachedCornerRadius
                             : MacGenieGetWindowCornerRadiusPx(hWnd, rect);
    data->pBits = nullptr;
    data->hBitmap = NULL;

    HDC hScreenDC = GetDC(NULL);

    // Premultiplied 32-bit top-down DIB - D2D's CreateBitmap reads pBits directly.
    BITMAPINFO bmi = {{0}};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    data->hBitmap = hScreenDC
        ? CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &data->pBits, NULL, 0)
        : NULL;

    // Undo everything set up so far (snapshot allocation or capture failed, e.g.
    // the process is out of memory or GDI objects): the hook then performs the
    // operation itself with the system animation.
    auto BailOut = [&]() {
        if (hScreenDC) ReleaseDC(NULL, hScreenDC);
        if (rising) MacGenieUndoRisingHide(hWnd, originalExStyle, cloakHidden);
        else MacGenieSetDwmTransitions(hWnd, TRUE);
        if (data->hBitmap) DeleteObject(data->hBitmap);
        delete data;
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(hWnd);
    };

    if (!data->hBitmap || !data->pBits) {
        BailOut();
        return false;
    }

    // Copy a rawW x rawH PrintWindow capture into the w x h snapshot at the
    // extended-frame offset. Potassiumuncher's v1.5 grey-screen fix: PrintWindow
    // (PW_RENDERFULLCONTENT) returns pixels that are ALREADY premultiplied, so pass
    // them through untouched and keep a==0 pixels fully TRANSPARENT. The old code
    // forced every pixel opaque, which flattened acrylic / Mica backdrop regions
    // (alpha 0 or partial) into a solid grey - the "grey top" on translucent
    // windows. With alpha preserved, those regions stay see-through during the
    // genie and the desktop shows through them, matching the window's real look.
    auto CopySnapshot = [&](void* srcBits) -> bool {
        const DWORD* src = (const DWORD*)srcBits;
        DWORD* dst = (DWORD*)data->pBits;

        // Clamp destination bounds once so the inner per-pixel loop has zero
        // coordinate bounds checks.
        const int dx0 = (offsetX < 0) ? -offsetX : 0;
        const int dx1 = (w < rawW - offsetX) ? w : (rawW - offsetX);
        const int dy0 = (offsetY < 0) ? -offsetY : 0;
        const int dy1 = (h < rawH - offsetY) ? h : (rawH - offsetY);

        if (dx0 >= dx1 || dy0 >= dy1) {
            memset(dst, 0, (size_t)w * h * 4);
            return false;
        }
        if (dx0 > 0 || dx1 < w || dy0 > 0 || dy1 < h) {
            memset(dst, 0, (size_t)w * h * 4);
        }

        const int inBounds = (dx1 - dx0) * (dy1 - dy0);
        int zeroAlpha = 0;
        bool anyNonZero = false;
        for (int y = dy0; y < dy1; y++) {
            const DWORD* srcRow = src + (size_t)(y + offsetY) * rawW + offsetX;
            DWORD* dstRow = dst + (size_t)y * w;
            for (int x = dx0; x < dx1; x++) {
                DWORD p = srcRow[x];
                if (p != 0) anyNonZero = true;
                if ((p & 0xFF000000u) == 0) {
                    zeroAlpha++;
                    dstRow[x] = 0;
                } else {
                    dstRow[x] = p;
                }
            }
        }

        // Reject 100% empty captures (all 0x00000000 — zero alpha and zero RGB),
        // such as invisible Electron/Chromium companion windows, before the
        // opaque fallback can turn them into solid black rectangles.
        if (!anyNonZero) {
            return false;
        }

        // Fallback: on NON-PRIMARY monitors DWM often returns the entire Mica /
        // acrylic backdrop region as a==0. Force those pixels opaque when real
        // window pixels are present so the background doesn't vanish.
        if (inBounds > 0 && zeroAlpha * 2 > inBounds) {
            for (int y = dy0; y < dy1; y++) {
                const DWORD* srcRow = src + (size_t)(y + offsetY) * rawW + offsetX;
                DWORD* dstRow = dst + (size_t)y * w;
                for (int x = dx0; x < dx1; x++) {
                    DWORD p = srcRow[x];
                    if ((p & 0xFF000000u) == 0) {
                        dstRow[x] = 0xFF000000u | p;
                    }
                }
            }
        }
        MacGenieMaskWindowCorners(dst, w, h, data->cornerRadius);
        return true;
    };

    // Window-only capture: returns false only on GDI allocation failure; sets
    // *outHasContent to false if the captured pixels are 100% empty (0x00000000).
    auto CaptureNow = [&](bool* outHasContent) -> bool {
        HDC hTempDC = CreateCompatibleDC(hScreenDC);
        if (!hTempDC) return false;
        BITMAPINFO bmiTemp = bmi;
        bmiTemp.bmiHeader.biWidth = rawW;
        bmiTemp.bmiHeader.biHeight = -rawH;
        void* pTempBits = nullptr;
        HBITMAP hTempBmp = CreateDIBSection(hScreenDC, &bmiTemp, DIB_RGB_COLORS, &pTempBits, NULL, 0);
        if (!hTempBmp || !pTempBits) {
            if (hTempBmp) DeleteObject(hTempBmp);
            DeleteDC(hTempDC);
            return false;
        }
        HBITMAP hOldTempBmp = (HBITMAP)SelectObject(hTempDC, hTempBmp);
        if (!hOldTempBmp) {
            DeleteObject(hTempBmp);
            DeleteDC(hTempDC);
            return false;
        }
        auto DoPrintWindow = [&](UINT flags) -> BOOL {
            bool sameThread = (GetWindowThreadProcessId(hWnd, nullptr) == GetCurrentThreadId());
            if (sameThread) dpiScope.Pause();
            BOOL ok = PrintWindow(hWnd, hTempDC, flags);
            GdiFlush();
            if (sameThread) dpiScope.Resume();
            return ok;
        };

        auto UpscaleLogicalCaptureIfNeeded = [&]() {
            UINT winDpi = MacGenieGetWindowDpi(hWnd);
            HMONITOR hWinMon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
            UINT monDpi = MacGenieGetMonitorDpi(hWinMon ? hWinMon : hMon);
            if (winDpi == 0 || monDpi <= winDpi) return;
            int logW = MulDiv(rawW, (int)winDpi, (int)monDpi);
            int logH = MulDiv(rawH, (int)winDpi, (int)monDpi);
            if (logW < 32 || logH < 32 || logW >= rawW - 8 || logH >= rawH - 8) return;

            const DWORD* px = (const DWORD*)pTempBits;
            bool outsideHasPixels = false;
            for (int sy = 0; sy < 10 && !outsideHasPixels; ++sy) {
                int y = (rawH - 1) * sy / 9;
                for (int sx = 0; sx < 10 && !outsideHasPixels; ++sx) {
                    int x = (rawW - 1) * sx / 9;
                    if (x >= logW + 4 || y >= logH + 4) {
                        if (px[(size_t)y * rawW + x] != 0) outsideHasPixels = true;
                    }
                }
            }
            bool insideHasPixels = false;
            if (!outsideHasPixels) {
                for (int sy = 1; sy < 9 && !insideHasPixels; ++sy) {
                    int y = logH * sy / 9;
                    for (int sx = 1; sx < 9 && !insideHasPixels; ++sx) {
                        int x = logW * sx / 9;
                        if (px[(size_t)y * rawW + x] != 0) insideHasPixels = true;
                    }
                }
            }
            if (outsideHasPixels || !insideHasPixels) return;

            std::vector<DWORD> logicalCopy((size_t)logW * logH);
            for (int y = 0; y < logH; ++y) {
                memcpy(&logicalCopy[(size_t)y * logW],
                       px + (size_t)y * rawW, (size_t)logW * 4);
            }
            DWORD* dstPx = (DWORD*)pTempBits;
            const float scaleX = (float)logW / (float)rawW;
            const float scaleY = (float)logH / (float)rawH;
            for (int y = 0; y < rawH; ++y) {
                float fy = ((float)y + 0.5f) * scaleY - 0.5f;
                if (fy < 0.0f) fy = 0.0f;
                int y0 = (int)fy;
                int y1 = (y0 + 1 < logH) ? (y0 + 1) : (logH - 1);
                float wy = fy - (float)y0;
                const DWORD* r0 = logicalCopy.data() + (size_t)y0 * logW;
                const DWORD* r1 = logicalCopy.data() + (size_t)y1 * logW;
                DWORD* outRow = dstPx + (size_t)y * rawW;
                for (int x = 0; x < rawW; ++x) {
                    float fx = ((float)x + 0.5f) * scaleX - 0.5f;
                    if (fx < 0.0f) fx = 0.0f;
                    int x0 = (int)fx;
                    int x1 = (x0 + 1 < logW) ? (x0 + 1) : (logW - 1);
                    float wx = fx - (float)x0;
                    DWORD c00 = r0[x0], c10 = r0[x1], c01 = r1[x0], c11 = r1[x1];
                    float w00 = (1.0f - wx) * (1.0f - wy);
                    float w10 = wx * (1.0f - wy);
                    float w01 = (1.0f - wx) * wy;
                    float w11 = wx * wy;
                    auto interp = [&](int shift) -> DWORD {
                        float v = ((c00 >> shift) & 0xFFu) * w00 +
                                  ((c10 >> shift) & 0xFFu) * w10 +
                                  ((c01 >> shift) & 0xFFu) * w01 +
                                  ((c11 >> shift) & 0xFFu) * w11 + 0.5f;
                        int iv = (int)v;
                        if (iv < 0) iv = 0;
                        if (iv > 255) iv = 255;
                        return (DWORD)iv << shift;
                    };
                    outRow[x] = interp(0) | interp(8) | interp(16) | interp(24);
                }
            }
        };

        HWND fg = GetForegroundWindow();
        BOOL isFg = (fg == hWnd) || (fg && GetAncestor(fg, GA_ROOT) == hWnd);
        BOOL screenGrab = isClosing && isFg &&
                          BitBlt(hTempDC, 0, 0, rawW, rawH, hScreenDC,
                                 winRect.left, winRect.top, SRCCOPY);
        if (screenGrab) {
            GdiFlush();
        } else {
            DoPrintWindow(PW_RENDERFULLCONTENT);
            UpscaleLogicalCaptureIfNeeded();
        }

        bool hasContent = CopySnapshot(pTempBits);
        if (!hasContent && !screenGrab) {
            // Classic GDI fallback for MDI/legacy windows (e.g. mmc.exe / Device Manager)
            // where PW_RENDERFULLCONTENT can return empty on minimize.
            memset(pTempBits, 0, (size_t)rawW * rawH * 4);
            DoPrintWindow(0);
            UpscaleLogicalCaptureIfNeeded();
            hasContent = CopySnapshot(pTempBits);
        }
        if (!hasContent && !screenGrab && !rising && IsWindowVisible(hWnd) && !IsIconic(hWnd)) {
            DWORD ownerPid = 0;
            GetWindowThreadProcessId(hWnd, &ownerPid);
            if (ownerPid == GetCurrentProcessId()) {
                UINT cloaked = 0;
                bool uncloaked = FAILED(DwmGetWindowAttribute(hWnd, DWMWA_CLOAKED,
                                                              &cloaked, sizeof(cloaked))) || !cloaked;
                if (uncloaked && BitBlt(hTempDC, 0, 0, rawW, rawH, hScreenDC,
                                        winRect.left, winRect.top, SRCCOPY)) {
                    GdiFlush();
                    hasContent = CopySnapshot(pTempBits);
                }
            }
        }
        if (outHasContent) *outHasContent = hasContent;
        SelectObject(hTempDC, hOldTempBmp);
        DeleteObject(hTempBmp);
        DeleteDC(hTempDC);
        return true;
    };

    auto SaveSnapshotToCache = [&]() {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        auto it = g_SnapshotCache.find(hWnd);
        if (it != g_SnapshotCache.end()) {
            DeleteObject(it->second.hBmp);
            g_SnapshotCache.erase(it);
        }
        void* pCacheBits = nullptr;
        HBITMAP hCacheBmp = (isClosing || g_unloading.load(std::memory_order_relaxed)) ? NULL :
            CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pCacheBits, NULL, 0);
        if (hCacheBmp && pCacheBits) {
            while (g_SnapshotCache.size() >= MACGENIE_MAX_SNAPSHOT_CACHE) {
                auto oldest = g_SnapshotCache.begin();
                for (auto iter = g_SnapshotCache.begin(); iter != g_SnapshotCache.end(); ++iter) {
                    if (iter->second.lastUsed < oldest->second.lastUsed) oldest = iter;
                }
                DeleteObject(oldest->second.hBmp);
                g_SnapshotCache.erase(oldest);
            }
            memcpy(pCacheBits, data->pBits, (size_t)w * h * 4);
            g_SnapshotCache[hWnd] = { hCacheBmp, pCacheBits, w, h, ++g_SnapshotSeq, rect, data->cornerRadius };
        } else if (hCacheBmp) {
            DeleteObject(hCacheBmp);
        }
    };

    if (rising) {
        BOOL fromCache = FALSE;
        {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            auto it = g_SnapshotCache.find(hWnd);
            if (it != g_SnapshotCache.end()) {
                SnapCache& c = it->second;
                if (c.w == w && c.h == h) {
                    memcpy(data->pBits, c.pBits, (size_t)w * h * 4);
                    if (c.cornerRadius >= 0.0f) data->cornerRadius = c.cornerRadius;
                    c.lastUsed = ++g_SnapshotSeq;
                    fromCache = TRUE;
                } else {
                    DeleteObject(c.hBmp);
                    g_SnapshotCache.erase(it);
                }
            }
        }
        if (!fromCache) {
            bool captureHasContent = false;
            if (!CaptureNow(&captureHasContent)) {
                BailOut();
                return false;
            }
            if (retryBlankCapture) {
                for (int attempt = 0; attempt < 5 && !g_unloading.load(std::memory_order_relaxed); ++attempt) {
                    if (captureHasContent && !MacGenieIsSnapshotBlank((const DWORD*)data->pBits, w, h)) break;
                    Sleep(35);
                    if (!IsWindow(hWnd) || IsIconic(hWnd) || MacGenieIsRisingCancelled(hWnd) ||
                        !CaptureNow(&captureHasContent)) break;
                }
            }
            if (!captureHasContent) {
                BailOut();
                return false;
            }
            // Keep rising snapshot cached so an immediate swipe-down mid-open reverses in <1ms!
            SaveSnapshotToCache();
        }
    } else {
        BOOL reusedRisingCache = FALSE;
        if (interruptedRising) {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            auto it = g_SnapshotCache.find(hWnd);
            if (it != g_SnapshotCache.end() && it->second.w == w && it->second.h == h) {
                memcpy(data->pBits, it->second.pBits, (size_t)w * h * 4);
                it->second.lastUsed = ++g_SnapshotSeq;
                reusedRisingCache = TRUE;
            }
        }
        if (!reusedRisingCache) {
            bool captureHasContent = false;
            if (!CaptureNow(&captureHasContent) || !captureHasContent) {
                BailOut();
                return false;
            }
        }
        // Cache a copy keyed by HWND for the later restore animation (not for a
        // closing window - there's no restore after a close).
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        auto it = g_SnapshotCache.find(hWnd);
        if (it != g_SnapshotCache.end()) {
            DeleteObject(it->second.hBmp);
            g_SnapshotCache.erase(it);
        }
        void* pCacheBits = nullptr;
        // Not while unloading: Wh_ModUninit may already have cleared the cache, and
        // nothing would ever free a bitmap added after that.
        HBITMAP hCacheBmp = (isClosing || g_unloading.load(std::memory_order_relaxed)) ? NULL :
            CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pCacheBits, NULL, 0);
        if (hCacheBmp && pCacheBits) {
            // Keep per-process snapshot RAM bounded: evict the oldest cached
            // minimized window when over MACGENIE_MAX_SNAPSHOT_CACHE (older
            // windows fall back cleanly to live capture on restore).
            while (g_SnapshotCache.size() >= MACGENIE_MAX_SNAPSHOT_CACHE) {
                auto oldest = g_SnapshotCache.begin();
                for (auto iter = g_SnapshotCache.begin(); iter != g_SnapshotCache.end(); ++iter) {
                    if (iter->second.lastUsed < oldest->second.lastUsed) oldest = iter;
                }
                DeleteObject(oldest->second.hBmp);
                g_SnapshotCache.erase(oldest);
            }
            memcpy(pCacheBits, data->pBits, (size_t)w * h * 4);
            g_SnapshotCache[hWnd] = { hCacheBmp, pCacheBits, w, h, ++g_SnapshotSeq, rect, data->cornerRadius };
        } else if (hCacheBmp) {
            DeleteObject(hCacheBmp);
        }
    }

    ReleaseDC(NULL, hScreenDC);

    // For a minimize (normal OR deferred) hold the caller back until the ghost's
    // first frame is composed - otherwise the window (or, on the deferred path, the
    // cloak-hide) would happen a few frames before the genie appears (a visible
    // gap, especially on power-throttled CPUs). Two handles to one event: the
    // thread owns its duplicate, we own and wait on the original.
    HANDLE hFirstShown = NULL;
    if (!rising) {
        hFirstShown = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (hFirstShown &&
            !DuplicateHandle(GetCurrentProcess(), hFirstShown, GetCurrentProcess(),
                             &data->hFirstFrameShown, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            data->hFirstFrameShown = NULL;
        }
    }
    bool waitForFirstFrame = (data->hFirstFrameShown != NULL);

    // Pick the render thread for this action (Minimize/Restore, Window Open, or Window Close).
    LPTHREAD_START_ROUTINE renderProc = nullptr;
    if (isClosing) {
        if (activeCloseStyle == MACGENIE_CLOSE_SNAP) renderProc = MacGenieAnimThreadCloseSnap;
        else if (activeCloseStyle == MACGENIE_CLOSE_FIRE) renderProc = MacGenieAnimThreadCloseFire;
        else if (activeCloseStyle == MACGENIE_CLOSE_GLITCH) renderProc = MacGenieAnimThreadGlitch;
        else if (activeCloseStyle == MACGENIE_CLOSE_MELT) renderProc = MacGenieAnimThreadCloseMelt;
        else if (activeCloseStyle == MACGENIE_CLOSE_ORIGAMI) renderProc = MacGenieAnimThreadCloseOrigami;
        else if (activeCloseStyle == MACGENIE_CLOSE_RIPPLE || activeCloseStyle == MACGENIE_CLOSE_BLINDS ||
                 activeCloseStyle == MACGENIE_CLOSE_SCANLINE || activeCloseStyle == MACGENIE_CLOSE_WHIRLPOOL ||
                 activeCloseStyle == MACGENIE_CLOSE_MATRIX || activeCloseStyle == MACGENIE_CLOSE_TERMINAL ||
                 activeCloseStyle == MACGENIE_CLOSE_ANIME || activeCloseStyle == MACGENIE_CLOSE_SPIDERVERSE ||
                 activeCloseStyle == MACGENIE_CLOSE_RIFT || activeCloseStyle == MACGENIE_CLOSE_PIXEL_ART ||
                 activeCloseStyle == MACGENIE_CLOSE_SHATTERED_GLASS ||
                 activeCloseStyle == MACGENIE_CLOSE_POLTERGEIST || activeCloseStyle == MACGENIE_CLOSE_PHANTOM ||
                 activeCloseStyle == MACGENIE_CLOSE_MALWARE || activeCloseStyle == MACGENIE_CLOSE_CRUMPLE) {
            renderProc = MacGenieAnimThreadFxPack;
        } else if (activeCloseStyle == MACGENIE_CLOSE_SUCTION || activeCloseStyle == MACGENIE_CLOSE_MAGIC_LAMP ||
                   activeCloseStyle == MACGENIE_CLOSE_ACCORDION || activeCloseStyle == MACGENIE_CLOSE_CARD_TUCK ||
                   activeCloseStyle == MACGENIE_CLOSE_LIQUID_DROP || activeCloseStyle == MACGENIE_CLOSE_TAPER) {
            renderProc = MacGenieAnimThreadMotionPack;
        } else if (activeCloseStyle == MACGENIE_CLOSE_POP || activeCloseStyle == MACGENIE_CLOSE_TV ||
                   activeCloseStyle == MACGENIE_CLOSE_VORTEX) {
            renderProc = MacGenieAnimThreadClosePopTv;
        } else if (activeCloseStyle == MACGENIE_CLOSE_SHATTER) {
            renderProc = MacGenieAnimThreadCloseShatter;
        }
    } else if (rising && isLaunch && activeLaunchStyle != MACGENIE_LAUNCH_MATCH) {
        if (activeLaunchStyle == MACGENIE_LAUNCH_GLITCH) renderProc = MacGenieAnimThreadGlitch;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_FIRE) renderProc = MacGenieAnimThreadOpenFire;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_MELT) renderProc = MacGenieAnimThreadCloseMelt;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_ORIGAMI) renderProc = MacGenieAnimThreadCloseOrigami;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_RIPPLE || activeLaunchStyle == MACGENIE_LAUNCH_BLINDS ||
                 activeLaunchStyle == MACGENIE_LAUNCH_SCANLINE || activeLaunchStyle == MACGENIE_LAUNCH_WHIRLPOOL ||
                 activeLaunchStyle == MACGENIE_LAUNCH_MATRIX || activeLaunchStyle == MACGENIE_LAUNCH_TERMINAL ||
                 activeLaunchStyle == MACGENIE_LAUNCH_ANIME || activeLaunchStyle == MACGENIE_LAUNCH_SPIDERVERSE ||
                 activeLaunchStyle == MACGENIE_LAUNCH_RIFT || activeLaunchStyle == MACGENIE_LAUNCH_PIXEL_ART ||
                 activeLaunchStyle == MACGENIE_LAUNCH_POLTERGEIST || activeLaunchStyle == MACGENIE_LAUNCH_PHANTOM ||
                 activeLaunchStyle == MACGENIE_LAUNCH_MALWARE || activeLaunchStyle == MACGENIE_LAUNCH_CRUMPLE) {
            renderProc = MacGenieAnimThreadFxPack;
        } else if (activeLaunchStyle == MACGENIE_LAUNCH_SUCTION || activeLaunchStyle == MACGENIE_LAUNCH_MAGIC_LAMP ||
                   activeLaunchStyle == MACGENIE_LAUNCH_ACCORDION || activeLaunchStyle == MACGENIE_LAUNCH_CARD_TUCK ||
                   activeLaunchStyle == MACGENIE_LAUNCH_LIQUID_DROP || activeLaunchStyle == MACGENIE_LAUNCH_TAPER) {
            renderProc = MacGenieAnimThreadMotionPack;
        } else renderProc = MacGenieAnimThreadLaunchFx;
    }
    if (!renderProc) {
        const int engine = data->resolvedEngine;
        renderProc =
            (engine == MACGENIE_ENGINE_CLASSIC)  ? MacGenieAnimThreadClassic :
            (engine == MACGENIE_ENGINE_SCALE)    ? MacGenieAnimThreadScale :
            (engine >= MACGENIE_ENGINE_SUCTION)  ? MacGenieAnimThreadMotionPack :
                                                   MacGenieAnimThread;
    }
    if (rising && MacGenieIsRisingCancelled(hWnd)) {
        if (hFirstShown) CloseHandle(hFirstShown);
        if (data->hFirstFrameShown) CloseHandle(data->hFirstFrameShown);
        DeleteObject(data->hBitmap);
        delete data;
        RemovePropW(hWnd, L"GenieRisingAnim");
        RemovePropW(hWnd, L"GenieRestoreActive");
        {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            g_AnimActive.erase(hWnd);
        }
        return false;
    }
    if (MacGenieSpawnWorker(renderProc, data)) {
        if (hFirstShown) {
            if (waitForFirstFrame) {
                WaitForSingleObject(hFirstShown, 200);   // capped: worst case = old behavior
            }
            CloseHandle(hFirstShown);
        }
        return true;
    }

    // Thread couldn't start (or the mod is unloading) - undo our state so the window
    // isn't left invisible or with transitions permanently disabled.
    if (rising) {
        MacGenieUndoRisingHide(hWnd, data->originalExStyle, data->hiddenByCloak);
    } else {
        MacGenieSetDwmTransitions(hWnd, TRUE);
    }
    if (hFirstShown) CloseHandle(hFirstShown);
    if (data->hFirstFrameShown) CloseHandle(data->hFirstFrameShown);
    DeleteObject(data->hBitmap);
    delete data;
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(hWnd);
    }
    return false;
}


// -------------------------------------------------------------------------
// MAXIMIZE & UNMAXIMIZE MORPH ENGINE (Smooth Morph / Spring Snap / macOS Zoom)
// -------------------------------------------------------------------------
struct MacGenieMaxPrep {
    bool active = false;
    HWND hWnd = NULL;
    RECT fromRect{};
    HBITMAP fromBmp = NULL;
    void* fromBits = nullptr;
    int fromW = 0, fromH = 0;
    BOOL isTopmost = FALSE;
    bool isUnmaximize = false;
};

struct MacGenieMaxData {
    HWND hRealWnd = NULL;
    RECT fromRect{};
    RECT toRect{};
    HMONITOR hMon = NULL;
    HBITMAP fromBmp = NULL;
    void* fromBits = nullptr;
    int fromW = 0, fromH = 0;
    HBITMAP preToBmp = NULL;
    void* preToBits = nullptr;
    int preToW = 0, preToH = 0;
    int durationMs = 260;
    int style = MACGENIE_MAX_MORPH;
    BOOL isTopmost = FALSE;
};

static bool MacGenieCaptureExtendedDIB(HWND hWnd, RECT& outExtRect, HBITMAP& outBmp,
                                       void*& outBits, int& outW, int& outH) {
    outBmp = NULL;
    outBits = nullptr;
    outW = outH = 0;
    RECT winRect{};
    if (!GetWindowRect(hWnd, &winRect)) return false;
    RECT extRect = winRect;
    DwmGetWindowAttribute(hWnd, DWMWA_EXTENDED_FRAME_BOUNDS, &extRect, sizeof(extRect));
    int w = extRect.right - extRect.left;
    int h = extRect.bottom - extRect.top;
    int rawW = winRect.right - winRect.left;
    int rawH = winRect.bottom - winRect.top;
    if (w <= 0 || h <= 0 || rawW <= 0 || rawH <= 0 ||
        (long long)w * h > MACGENIE_MAX_CANVAS_PIXELS ||
        (long long)rawW * rawH > MACGENIE_MAX_CANVAS_PIXELS) {
        return false;
    }

    HDC hScreenDC = GetDC(NULL);
    if (!hScreenDC) return false;

    BITMAPINFO bmi = {{0}};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HBITMAP hDst = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &outBits, NULL, 0);

    HDC hTmpDC = CreateCompatibleDC(hScreenDC);
    BITMAPINFO bmiTmp = bmi;
    bmiTmp.bmiHeader.biWidth = rawW;
    bmiTmp.bmiHeader.biHeight = -rawH;
    void* pTmpBits = nullptr;
    HBITMAP hTmpBmp = hTmpDC ? CreateDIBSection(hScreenDC, &bmiTmp, DIB_RGB_COLORS, &pTmpBits, NULL, 0) : NULL;

    bool ok = false;
    if (hDst && outBits && hTmpDC && hTmpBmp && pTmpBits) {
        HBITMAP hOld = (HBITMAP)SelectObject(hTmpDC, hTmpBmp);
        PrintWindow(hWnd, hTmpDC, PW_RENDERFULLCONTENT);
        GdiFlush();

        int offX = extRect.left - winRect.left;
        int offY = extRect.top - winRect.top;
        int dx0 = (offX < 0) ? -offX : 0;
        int dx1 = (w < rawW - offX) ? w : (rawW - offX);
        int dy0 = (offY < 0) ? -offY : 0;
        int dy1 = (h < rawH - offY) ? h : (rawH - offY);
        memset(outBits, 0, (size_t)w * h * 4);
        if (dx0 < dx1 && dy0 < dy1) {
            const DWORD* src = (const DWORD*)pTmpBits;
            DWORD* dst = (DWORD*)outBits;
            int inBounds = (dx1 - dx0) * (dy1 - dy0);
            int zeroAlpha = 0;
            bool anyNonZero = false;
            for (int y = dy0; y < dy1; y++) {
                const DWORD* sr = src + (size_t)(y + offY) * rawW + offX;
                DWORD* dr = dst + (size_t)y * w;
                for (int x = dx0; x < dx1; x++) {
                    DWORD px = sr[x];
                    if (px != 0) anyNonZero = true;
                    if ((px & 0xFF000000u) == 0) { zeroAlpha++; dr[x] = 0; }
                    else dr[x] = px;
                }
            }
            if (!anyNonZero) {
                memset(pTmpBits, 0, (size_t)rawW * rawH * 4);
                PrintWindow(hWnd, hTmpDC, 0);
                GdiFlush();
                zeroAlpha = 0;
                for (int y = dy0; y < dy1; y++) {
                    const DWORD* sr = src + (size_t)(y + offY) * rawW + offX;
                    DWORD* dr = dst + (size_t)y * w;
                    for (int x = dx0; x < dx1; x++) {
                        DWORD px = sr[x];
                        if (px != 0) anyNonZero = true;
                        if ((px & 0xFF000000u) == 0) { zeroAlpha++; dr[x] = 0; }
                        else dr[x] = px;
                    }
                }
            }
            if (anyNonZero) {
                if (inBounds > 0 && zeroAlpha * 2 > inBounds) {
                    for (int y = dy0; y < dy1; y++) {
                        const DWORD* sr = src + (size_t)(y + offY) * rawW + offX;
                        DWORD* dr = dst + (size_t)y * w;
                        for (int x = dx0; x < dx1; x++) {
                            DWORD px = sr[x];
                            if ((px & 0xFF000000u) == 0) dr[x] = 0xFF000000u | px;
                        }
                    }
                }
                // Dynamic corner radius in MacGenieAnimThreadMaximize handles FillRoundedRectangle;
                // no static pre-clipping needed so 0 <-> 8 DIP corner morph stays seamless.
                ok = true;
            }
        }
        SelectObject(hTmpDC, hOld);
    }
    if (hTmpBmp) DeleteObject(hTmpBmp);
    if (hTmpDC) DeleteDC(hTmpDC);
    ReleaseDC(NULL, hScreenDC);

    if (!ok) {
        if (hDst) DeleteObject(hDst);
        outBmp = NULL;
        outBits = nullptr;
        return false;
    }
    outExtRect = extRect;
    outBmp = hDst;
    outW = w;
    outH = h;
    return true;
}

static DWORD WINAPI MacGenieAnimThreadMaximize(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieMaxData* data = (MacGenieMaxData*)lpParam;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    const float dpiScale = MacGenieGetMonitorDpi(data->hMon) / 96.0f;
    const float inten = (float)std::clamp(g_effectIntensity.load(std::memory_order_relaxed), 30, 150) / 100.0f;

    const int pad = (int)ceilf(44.0f * dpiScale);
    int boundLeft   = std::min(data->fromRect.left,   data->toRect.left)   - pad;
    int boundTop    = std::min(data->fromRect.top,    data->toRect.top)    - pad;
    int boundRight  = std::max(data->fromRect.right,  data->toRect.right)  + pad;
    int boundBottom = std::max(data->fromRect.bottom, data->toRect.bottom) + pad;
    bool gdiOk = ClipGenieCanvasToDesktop(boundLeft, boundTop, boundRight, boundBottom);

    int vLeft = boundLeft, vTop = boundTop;
    int vWidth = std::max(1, boundRight - boundLeft);
    int vHeight = std::max(1, boundBottom - boundTop);

    HDC hScreenDC = NULL, hMemDC = NULL;
    void* pTargetBits = nullptr;
    HBITMAP hTargetBmp = NULL, hOldBmp = NULL;
    HWND hGhost = NULL;
    if (gdiOk) {
        hScreenDC = GetDC(NULL);
        if (hScreenDC) hMemDC = CreateCompatibleDC(hScreenDC);
        BITMAPINFO bmi = {{0}};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vWidth;
        bmi.bmiHeader.biHeight = -vHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (hMemDC) hTargetBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &pTargetBits, NULL, 0);
        if (hTargetBmp) hOldBmp = (HBITMAP)SelectObject(hMemDC, hTargetBmp);

        DWORD ghostEx = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
        if (data->isTopmost) ghostEx |= WS_EX_TOPMOST;
        hGhost = CreateWindowExW(ghostEx, L"STATIC", NULL, WS_POPUP,
                                 vLeft, vTop, vWidth, vHeight, NULL, NULL, NULL, NULL);
        if (hGhost) {
            SetPropW(hGhost, L"MacGenieGhost", (HANDLE)1);
            SetPropW(hGhost, L"MacGenieTargetHwnd", (HANDLE)data->hRealWnd);
        }
        gdiOk = hScreenDC && hMemDC && hTargetBmp && pTargetBits && hOldBmp && hGhost;
    }

    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1Bitmap* fromD2D = nullptr;
    ID2D1Bitmap* toD2D = nullptr;
    ID2D1BitmapBrush* fromBrush = nullptr;
    ID2D1BitmapBrush* toBrush = nullptr;
    if (g_d2dFactory && gdiOk) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0, 0, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE, D2D1_FEATURE_LEVEL_DEFAULT);
        g_d2dFactory->CreateDCRenderTarget(&rtProps, &rt);
        if (rt) {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            D2D1_BITMAP_BRUSH_PROPERTIES bProps = D2D1::BitmapBrushProperties(
                D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            if (data->fromBits && data->fromW > 0 && data->fromH > 0) {
                rt->CreateBitmap(D2D1::SizeU(data->fromW, data->fromH), data->fromBits,
                                 data->fromW * 4, bmpProps, &fromD2D);
                if (fromD2D) rt->CreateBitmapBrush(fromD2D, &bProps, nullptr, &fromBrush);
            }
        }
    }

    HBITMAP toBmp = NULL;
    void* toBits = nullptr;
    int toW = 0, toH = 0;

    const double animDur = (double)std::clamp(data->durationMs, 80, 1000);
    const double frameIntervalMs = MacGenieGetFrameIntervalMs();
    HANDLE hFrameTimer = MacGenieCreateFrameTimer();
    LARGE_INTEGER qpcFreq, qpcStart, qpcNow;
    QueryPerformanceFrequency(&qpcFreq);

    const float fL = (float)data->fromRect.left,   fT = (float)data->fromRect.top;
    const float fW = (float)(data->fromRect.right - data->fromRect.left);
    const float fH = (float)(data->fromRect.bottom - data->fromRect.top);
    const float tL = (float)data->toRect.left,     tT = (float)data->toRect.top;
    const float tW = (float)(data->toRect.right - data->toRect.left);
    const float tH = (float)(data->toRect.bottom - data->toRect.top);
    const float baseCorner = 8.0f * dpiScale;
    const bool toMaximized = (tW * tH > fW * fH);

    if (gdiOk && rt && fromBrush) {
        const RECT bindRect = { 0, 0, vWidth, vHeight };
        bool needBind = true;

        // Paint and reveal Frame 0 (fromRect) IMMEDIATELY before capturing toBmp so the
        // cloaked real window never causes a blank blink or jitter on click!
        rt->BindDC(hMemDC, &bindRect);
        needBind = false;
        rt->BeginDraw();
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));
        {
            float lx0 = fL - (float)vLeft, ly0 = fT - (float)vTop;
            float r0 = toMaximized ? baseCorner : 0.0f;
            D2D1_ROUNDED_RECT rr0 = D2D1::RoundedRect(D2D1::RectF(lx0, ly0, lx0 + fW, ly0 + fH), r0, r0);
            fromBrush->SetTransform(D2D1::Matrix3x2F(fW / fmaxf(1.0f, (float)data->fromW), 0.0f,
                                                     0.0f, fH / fmaxf(1.0f, (float)data->fromH), lx0, ly0));
            fromBrush->SetOpacity(1.0f);
            rt->FillRoundedRectangle(rr0, fromBrush);
        }
        if (FAILED(rt->EndDraw())) needBind = true;
        {
            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);
            SetWindowPos(hGhost, data->isTopmost ? HWND_TOPMOST : HWND_TOP,
                         0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }

        // Capture post-resize window (or use pre-rendered synthetic preview target) while Frame 0 stays visible.
        if (!g_unloading.load(std::memory_order_relaxed)) {
            if (IsWindow(data->hRealWnd)) {
                RECT liveToRect = data->toRect;
                MacGenieCaptureExtendedDIB(data->hRealWnd, liveToRect, toBmp, toBits, toW, toH);
            } else if (data->preToBmp && data->preToBits && data->preToW > 0 && data->preToH > 0) {
                toBmp = data->preToBmp;
                data->preToBmp = NULL;
                toBits = data->preToBits;
                toW = data->preToW;
                toH = data->preToH;
            }
            if (toBits && toW > 0 && toH > 0) {
                D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                D2D1_BITMAP_BRUSH_PROPERTIES bProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->CreateBitmap(D2D1::SizeU(toW, toH), toBits, toW * 4, bmpProps, &toD2D);
                if (toD2D) rt->CreateBitmapBrush(toD2D, &bProps, nullptr, &toBrush);
            }
        }

        QueryPerformanceCounter(&qpcStart);
        for (;;) {
            QueryPerformanceCounter(&qpcNow);
            const LARGE_INTEGER qpcFrameStart = qpcNow;
            double elapsedMs = (qpcNow.QuadPart - qpcStart.QuadPart) * 1000.0 / qpcFreq.QuadPart;
            BOOL lastFrame = (elapsedMs >= animDur);
            float p = lastFrame ? 1.0f : (float)fmin(elapsedMs / animDur, 1.0);

            if (needBind) {
                rt->BindDC(hMemDC, &bindRect);
                needBind = false;
            }
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0, 0, 0, 0));

            // All 3 Maximize styles use uniform aspect-locked mapping inside the animating
            // rounded clip frame so text & titlebars NEVER stretch or squash!
            float e = 1.0f - powf(1.0f - p, 3.6f);
            float liftY = 0.0f;
            float liftScale = 1.0f;
            float rimGlow = 0.0f;
            float shadowAlpha = 0.0f;

            if (data->style == MACGENIE_MAX_SPRING) {
                // Style 2: Fluid Spring — tactile underdamped macOS spring settle + glass rim sweep
                float freq = 5.6f + 1.0f * inten;
                float raw = 1.0f - expf(-5.0f * p) * cosf(freq * p);
                if (p > 0.85f) {
                    float b = (p - 0.85f) / 0.15f;
                    b = b * b * (3.0f - 2.0f * b);
                    raw = raw + (1.0f - raw) * b;
                }
                e = lastFrame ? 1.0f : raw;
                rimGlow = sinf(std::clamp(p, 0.0f, 1.0f) * 3.14159265f) * 0.55f * inten;
            } else if (data->style == MACGENIE_MAX_ZOOM) {
                // Style 3: Glass Lift — subtle elevation lift & soft floating shadow while gliding
                e = p < 0.5f ? (4.0f * p * p * p) : (1.0f - powf(-2.0f * p + 2.0f, 3.0f) * 0.5f);
                float arc = sinf(std::clamp(p, 0.0f, 1.0f) * 3.14159265f);
                liftY = -14.0f * dpiScale * arc * inten;
                liftScale = 1.0f + 0.022f * arc * inten;
                shadowAlpha = 0.34f * arc * inten;
                rimGlow = 0.28f * arc * inten;
            } else {
                // Style 1: Silk Reveal — ultra-smooth quintic ease-out clip reveal with zero bounce
                e = 1.0f - powf(1.0f - p, 4.2f);
            }

            float curL = fL + (tL - fL) * e;
            float curT = fT + (tT - fT) * e + liftY;
            float curW = fmaxf(16.0f, (fW + (tW - fW) * e) * liftScale);
            float curH = fmaxf(16.0f, (fH + (tH - fH) * e) * liftScale);
            curL -= (curW - (fW + (tW - fW) * e)) * 0.5f;
            curT -= (curH - (fH + (tH - fH) * e)) * 0.5f;

            float lx = curL - (float)vLeft;
            float ly = curT - (float)vTop;
            float cornerT = toMaximized ? (1.0f - std::clamp(p, 0.0f, 1.0f)) : std::clamp(p, 0.0f, 1.0f);
            float r = fminf(baseCorner * cornerT, fminf(curW, curH) * 0.25f);
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(lx, ly, lx + curW, ly + curH), r, r);

            // Soft layered elevation shadow for Glass Lift
            if (shadowAlpha > 0.01f) {
                ID2D1SolidColorBrush* shBr = nullptr;
                if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0.01f, 0.02f, 0.05f, shadowAlpha * 0.36f), &shBr)) && shBr) {
                    for (int si = 3; si >= 1; --si) {
                        float sp = (float)si * 5.0f * dpiScale;
                        float dy = (float)si * 3.5f * dpiScale;
                        D2D1_ROUNDED_RECT shR = D2D1::RoundedRect(
                            D2D1::RectF(lx - sp, ly + dy - sp * 0.5f, lx + curW + sp, ly + curH + dy + sp),
                            r + sp * 0.5f, r + sp * 0.5f);
                        rt->FillRoundedRectangle(shR, shBr);
                    }
                    shBr->Release();
                }
            }

            // Crisp aspect-locked cover mapping: scales uniformly by max(wRatio, hRatio), anchored to top-left
            // so the titlebar stays sharp and text never distorts horizontally or vertically!
            float cross = std::clamp((p - 0.06f) / 0.72f, 0.0f, 1.0f);
            cross = cross * cross * (3.0f - 2.0f * cross);

            if (fromBrush && (!toBrush || cross < 0.999f)) {
                float sx = curW / fmaxf(1.0f, (float)data->fromW);
                float sy = curH / fmaxf(1.0f, (float)data->fromH);
                float uScale = fmaxf(sx, sy);
                fromBrush->SetTransform(D2D1::Matrix3x2F(uScale, 0.0f, 0.0f, uScale, lx, ly));
                fromBrush->SetOpacity(toBrush ? (1.0f - cross) : 1.0f);
                rt->FillRoundedRectangle(rr, fromBrush);
            }
            if (toBrush && cross > 0.001f) {
                float sx = curW / fmaxf(1.0f, (float)toW);
                float sy = curH / fmaxf(1.0f, (float)toH);
                float uScale = fmaxf(sx, sy);
                toBrush->SetTransform(D2D1::Matrix3x2F(uScale, 0.0f, 0.0f, uScale, lx, ly));
                toBrush->SetOpacity(cross);
                rt->FillRoundedRectangle(rr, toBrush);
            }

            // Subtle glass specular rim highlight on Fluid Spring & Glass Lift
            if (rimGlow > 0.01f) {
                ID2D1SolidColorBrush* rimBr = nullptr;
                if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0.82f, 0.91f, 1.0f, rimGlow), &rimBr)) && rimBr) {
                    rt->DrawRoundedRectangle(rr, rimBr, 1.5f * dpiScale);
                    rimBr->Release();
                }
            }
            if (FAILED(rt->EndDraw())) needBind = true;

            POINT ptDst = { vLeft, vTop };
            SIZE  sz    = { vWidth, vHeight };
            POINT ptSrc = { 0, 0 };
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hGhost, hScreenDC, &ptDst, &sz, hMemDC, &ptSrc, 0, &bf, ULW_ALPHA);

            if (lastFrame || g_unloading.load(std::memory_order_relaxed)) break;
            MacGeniePaceFrame(hFrameTimer, qpcFrameStart, qpcFreq, frameIntervalMs);
        }
    }

    if (hFrameTimer) CloseHandle(hFrameTimer);
    if (IsWindow(data->hRealWnd)) {
        MacGenieSetCloak(data->hRealWnd, FALSE);
        DwmFlush();
        MacGenieSetDwmTransitions(data->hRealWnd, TRUE);
    } else if (hGhost) {
        MacGenieHoldPreviewFrame(240);
    }
    if (toBrush) toBrush->Release();
    if (fromBrush) fromBrush->Release();
    if (toD2D) toD2D->Release();
    if (fromD2D) fromD2D->Release();
    if (rt) rt->Release();
    if (hGhost) DestroyWindow(hGhost);
    if (hOldBmp && hMemDC) SelectObject(hMemDC, hOldBmp);
    if (hTargetBmp) DeleteObject(hTargetBmp);
    if (hMemDC) DeleteDC(hMemDC);
    if (hScreenDC) ReleaseDC(NULL, hScreenDC);
    if (toBmp) DeleteObject(toBmp);
    if (data->preToBmp) DeleteObject(data->preToBmp);
    if (data->fromBmp) DeleteObject(data->fromBmp);
    if (data->hRealWnd) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(data->hRealWnd);
    }
    delete data;
    return 0;
}

static bool MacGeniePrepareMaximize(HWND hWnd, MacGenieMaxPrep& prep) {
    prep = {};
    EnsureSettingsFresh();
    if (g_unloading.load(std::memory_order_relaxed) ||
        !g_enabled.load(std::memory_order_relaxed) ||
        !g_maxAnimation.load(std::memory_order_relaxed)) {
        return false;
    }
    if (!IsWindowVisible(hWnd) || IsIconic(hWnd) || !MacGenieShouldAnimate(hWnd) ||
        MacGenieIsExcluded(hWnd)) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        if (!g_AnimActive.insert(hWnd).second) return false;
    }
    if (!MacGenieCaptureExtendedDIB(hWnd, prep.fromRect, prep.fromBmp, prep.fromBits,
                                    prep.fromW, prep.fromH)) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(hWnd);
        return false;
    }
    prep.active = true;
    prep.hWnd = hWnd;
    prep.isTopmost = (GetWindowLongPtrW(hWnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    prep.isUnmaximize = IsZoomed(hWnd) != FALSE;
    MacGenieSetDwmTransitions(hWnd, FALSE);
    MacGenieSetCloak(hWnd, TRUE);
    return true;
}

static void MacGenieCommitMaximize(MacGenieMaxPrep& prep) {
    if (!prep.active) return;
    prep.active = false;
    HWND hWnd = prep.hWnd;

    auto abortPrep = [&]() {
        if (IsWindow(hWnd)) {
            MacGenieSetCloak(hWnd, FALSE);
            MacGenieSetDwmTransitions(hWnd, TRUE);
        }
        if (prep.fromBmp) DeleteObject(prep.fromBmp);
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_AnimActive.erase(hWnd);
    };

    if (g_unloading.load(std::memory_order_relaxed) || !IsWindow(hWnd) || IsIconic(hWnd)) {
        abortPrep();
        return;
    }

    RECT toRect{};
    if (!GetWindowRect(hWnd, &toRect)) {
        abortPrep();
        return;
    }
    RECT extTo = toRect;
    if (SUCCEEDED(DwmGetWindowAttribute(hWnd, DWMWA_EXTENDED_FRAME_BOUNDS, &extTo, sizeof(extTo)))) {
        toRect = extTo;
    }
    int toW = toRect.right - toRect.left;
    int toH = toRect.bottom - toRect.top;
    if (toW <= 0 || toH <= 0 ||
        (abs(toW - prep.fromW) < 16 && abs(toH - prep.fromH) < 16 &&
         abs(toRect.left - prep.fromRect.left) < 16 && abs(toRect.top - prep.fromRect.top) < 16)) {
        abortPrep();
        return;
    }

    MacGenieMaxData* data = new MacGenieMaxData();
    data->hRealWnd = hWnd;
    data->fromRect = prep.fromRect;
    data->toRect = toRect;
    data->hMon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
    data->fromBmp = prep.fromBmp;
    data->fromBits = prep.fromBits;
    data->fromW = prep.fromW;
    data->fromH = prep.fromH;
    data->durationMs = g_maxDurationMs.load(std::memory_order_relaxed);
    data->style = MacGenieResolveMaximizeStyle(
        prep.isUnmaximize,
        g_maxStyle.load(std::memory_order_relaxed),
        g_unmaxStyle.load(std::memory_order_relaxed));
    data->isTopmost = prep.isTopmost;

    if (!MacGenieSpawnWorker(MacGenieAnimThreadMaximize, data)) {
        delete data;
        abortPrep();
    }
}

// -------------------------------------------------------------------------
// Hooks
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieLaunchThread(LPVOID lpParam);   // defined below
DWORD WINAPI MacGenieRestoreThread(LPVOID lpParam);  // defined below

static bool MacGenieIsMinimizeCmd(int nCmdShow) {
    return nCmdShow == SW_MINIMIZE || nCmdShow == SW_SHOWMINIMIZED ||
           nCmdShow == SW_SHOWMINNOACTIVE || nCmdShow == SW_FORCEMINIMIZE;
}

static bool MacGenieIsRestoreCmd(int nCmdShow) {
    return nCmdShow == SW_RESTORE || nCmdShow == SW_SHOWNORMAL ||
           nCmdShow == SW_SHOWMAXIMIZED || nCmdShow == SW_SHOW ||
           nCmdShow == SW_SHOWNOACTIVATE || nCmdShow == SW_SHOWNA ||
           nCmdShow == SW_SHOWDEFAULT;
}

static bool MacGenieHasCachedSnapshot(HWND hWnd) {
    std::lock_guard<std::mutex> lock(g_CacheMutex);
    return g_SnapshotCache.count(hWnd) != 0;
}

// Arm a restore animation before calling the original restore API. Prefers DWM
// cloak (same-process, flash-free) and falls back to WS_EX_LAYERED + alpha 0
// when DWM rejects DWMWA_CLOAK on cross-process restores (e.g. explorer.exe
// restoring app windows on Win+Shift+M, Win+D undo, or 3-finger swipe up).
static bool MacGenieRestorePrepare(HWND hWnd, LONG_PTR* origExOut,
                                   BOOL* cloakedOut) {
    EnsureSettingsFresh();
    if (g_unloading.load(std::memory_order_relaxed)) return false;
    if (!g_openAnimation.load(std::memory_order_relaxed)) return false;
    if (!IsIconic(hWnd) || !MacGenieShouldAnimate(hWnd)) return false;
    if (GetPropW(hWnd, L"GenieRestoreActive")) {
        // Rising restore already in flight: if user did Up -> Down -> Up mid-rise,
        // cancel the queued minimize and let Windows un-minimize silently behind our ghost!
        if (GetPropW(hWnd, L"GenieQueueMinimize")) {
            RemovePropW(hWnd, L"GenieQueueMinimize");
        }
        return false;
    }
    if (MacGenieIsExcluded(hWnd)) return false;

    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
    *origExOut = exStyle;

    // 1. Prefer DWM cloak when allowed (owning process: flash-free).
    BOOL cloak = TRUE;
    RemovePropW(hWnd, L"GenieCancelRising");
    RemovePropW(hWnd, L"GenieQueueMinimize");
    if (SUCCEEDED(MacGenieCallDwmSetWindowAttribute(hWnd, DWMWA_CLOAK, &cloak, sizeof(cloak)))) {
        *cloakedOut = TRUE;
        MacGenieSetDwmTransitions(hWnd, FALSE);
        SetPropW(hWnd, L"GenieRestoreActive", (HANDLE)1);
        SetPropW(hWnd, L"GenieRisingAnim", (HANDLE)1);
        return true;
    }

    // 2. Cross-process fallback: DWM rejects DWMWA_CLOAK from non-owning
    // processes (E_ACCESSDENIED), so hide via WS_EX_LAYERED + alpha 0 instead.
    // Skip windows already using WS_EX_LAYERED to preserve custom opacity /
    // UpdateLayeredWindow state.
    if (exStyle & WS_EX_LAYERED) {
        return false;
    }

    SetLastError(0);
    LONG_PTR prev = SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle | WS_EX_LAYERED);
    if (prev == 0 && GetLastError() != 0) {
        return false;  // e.g. elevated target blocked by UIPI; leave native restore alone
    }
    if (!SetLayeredWindowAttributes(hWnd, 0, 0, LWA_ALPHA)) {
        SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle);
        return false;
    }

    *cloakedOut = FALSE;
    MacGenieSetDwmTransitions(hWnd, FALSE);
    SetPropW(hWnd, L"GenieRestoreActive", (HANDLE)1);
    SetPropW(hWnd, L"GenieRisingAnim", (HANDLE)1);
    SetPropW(hWnd, L"GenieRisingLayered", (HANDLE)1);
    return true;
}

// Finish a restore armed by MacGenieRestorePrepare. Uses the synchronous path
// when the restore was synchronous AND the snapshot is already cached in this
// process; otherwise hands off to MacGenieRestoreThread so async cross-process
// restores (Win+Shift+M, Win+D undo, 3-finger swipe up) wait cleanly for the
// target app to un-minimize before the rising genie plays.
static void MacGenieRestoreCommit(HWND hWnd, LONG_PTR originalExStyle,
                                  BOOL hiddenByCloak, BOOL isAsync) {
    bool fallingBusy = MacGenieHasActiveGhostFor(hWnd, false);
    if (!fallingBusy) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        fallingBusy = (g_AnimActive.count(hWnd) != 0);
    }
    if (!isAsync && !fallingBusy && MacGenieHasCachedSnapshot(hWnd)) {
        if (!StartMacGenieAnim(hWnd, TRUE, originalExStyle, hiddenByCloak)) {
            RemovePropW(hWnd, L"GenieRestoreActive");
            RemovePropW(hWnd, L"GenieRisingAnim");
            RemovePropW(hWnd, L"GenieRisingLayered");
        }
        return;
    }
    MacGenieRestoreData* rd = new MacGenieRestoreData();
    rd->hWnd = hWnd;
    rd->originalExStyle = originalExStyle;
    rd->hiddenByCloak = hiddenByCloak;
    rd->isAsync = isAsync;
    if (!MacGenieSpawnWorker(MacGenieRestoreThread, rd)) {
        delete rd;
        RemovePropW(hWnd, L"GenieRestoreActive");
        RemovePropW(hWnd, L"GenieRisingAnim");
        RemovePropW(hWnd, L"GenieRisingLayered");
        MacGenieUndoRisingHide(hWnd, originalExStyle, hiddenByCloak);
    }
}

// Firefox-family browsers (Firefox, Zen, Floorp... all MozillaWindowClass): is
// hWnd the process's first browser window? See MacGenieLaunchPrepare.
struct MacGenieGeckoSearch { HWND self; DWORD pid; bool found; };

static BOOL CALLBACK MacGenieFindOtherGeckoWindow(HWND w, LPARAM lp) {
    MacGenieGeckoSearch* s = (MacGenieGeckoSearch*)lp;
    if (w == s->self || (!IsWindowVisible(w) && !IsIconic(w)) ||
        GetAncestor(w, GA_ROOT) != w) {
        return TRUE;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    WCHAR cls[64];
    if (pid == s->pid && GetClassNameW(w, cls, ARRAYSIZE(cls)) &&
        _wcsicmp(cls, L"MozillaWindowClass") == 0) {
        s->found = true;
        return FALSE;
    }
    return TRUE;
}

static bool MacGenieIsFirstGeckoWindow(HWND hWnd) {
    WCHAR cls[64];
    if (!GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) ||
        _wcsicmp(cls, L"MozillaWindowClass") != 0) {
        return false;
    }
    // The hooks run in whichever process makes the call, so match the window's
    // owner, not the calling process.
    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    MacGenieGeckoSearch search = { hWnd, pid, false };
    EnumWindows(MacGenieFindOtherGeckoWindow, (LPARAM)&search);
    return !search.found;
}

// Arm the launch animation: check eligibility, kill DWM transition and hide the
// window *before* the real show call, so neither the window nor the system's open
// animation appears before the genie. Writes the TRUE pre-hide extended style to
// *origExOut and which hide was used to *cloakedOut.
//
// The hide is a DWM cloak, not WS_EX_LAYERED + alpha 0. The layered hide failed on
// winit / tao windows (Slint, Tauri): those frameworks rewrite GWL_EXSTYLE from
// their own flags right after the show (winit's WindowFlags::apply_diff) and on
// every later flag change (tao), which silently drops WS_EX_LAYERED, so the window
// appeared and the genie played over it. Windows also strips WS_EX_LAYERED from
// flip-model swap-chain and DirectComposition windows (WebView2, Skia/wgpu). A
// cloak is a DWM-level hide that no style rewrite touches, and PrintWindow still
// captures the cloaked window's content for the snapshot.
//
// The old layered hide is kept (exactly the v3.1.6 behavior) where a cloak isn't
// appropriate:
//  - the first browser window of a Firefox-family process: a cloak installed
//    before its first show can cross Gecko's first-window / session-restore
//    boundary and make it open a second real window (found and worked around the
//    same way by ReDrag's Windows Animations mod);
//  - a window the app already cloaked itself (WPF / WinUI white-flash workarounds
//    cloak until their first frame): our uncloak would reveal it early;
//  - a window DWM won't let us cloak.
static bool MacGenieIsAppFrameHostProcess() {
    static const bool isHost = [] {
        WCHAR path[MAX_PATH];
        DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (!len || len >= MAX_PATH) return false;
        const WCHAR* name = wcsrchr(path, L'\\');
        return _wcsicmp(name ? name + 1 : path, L"ApplicationFrameHost.exe") == 0;
    }();
    return isHost;
}

static bool MacGenieLaunchPrepare(HWND hWnd, int nCmdShow, LONG_PTR* origExOut,
                                  BOOL* cloakedOut) {
    EnsureSettingsFresh();
    if (g_unloading.load(std::memory_order_relaxed)) return false;
    if (!g_launchAnimation.load(std::memory_order_relaxed)) return false;
    bool allowNoActivate = MacGenieIsAppFrameHostProcess();
    if (nCmdShow != SW_SHOW && nCmdShow != SW_SHOWNORMAL &&
        nCmdShow != SW_SHOWDEFAULT && nCmdShow != SW_SHOWMAXIMIZED &&
        !(allowNoActivate && (nCmdShow == SW_SHOWNOACTIVATE || nCmdShow == SW_RESTORE))) {
        return false;
    }
    if (IsWindowVisible(hWnd) || IsIconic(hWnd)) return false;
    if (!MacGenieIsLaunchWindow(hWnd)) return false;

    UINT cloaked = 0;
    bool appCloaked =
        SUCCEEDED(DwmGetWindowAttribute(hWnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
        (cloaked & DWM_CLOAKED_APP);
    if (allowNoActivate && appCloaked) {
        // ApplicationFrameHost.exe pre-cloaks UWP frames (Settings, Store, etc.)
        // before showing them and uncloaks via DwmSetWindowAttribute(DWMWA_CLOAK, FALSE)
        // once CoreWindow is ready. Let DwmSetWindowAttribute_Hook intercept that uncloak
        // cleanly instead of falling back to WS_EX_LAYERED on a DirectComposition frame.
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        if (!g_LaunchSeen.insert(hWnd).second) return false;
    }
    // Excluded programs show untouched (StartMacGenieAnim would refuse them anyway,
    // but only after the hide had already delayed the window). Checked after the
    // seen-set so re-shows of a seen window skip the process lookup.
    if (MacGenieIsExcluded(hWnd)) return false;
    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
    *origExOut = exStyle;
    MacGenieSetDwmTransitions(hWnd, FALSE);

    RemovePropW(hWnd, L"GenieCancelRising");
    RemovePropW(hWnd, L"GenieQueueMinimize");
    BOOL cloak = TRUE;
    if (!appCloaked && !MacGenieIsFirstGeckoWindow(hWnd) &&
        SUCCEEDED(MacGenieCallDwmSetWindowAttribute(hWnd, DWMWA_CLOAK, &cloak, sizeof(cloak)))) {
        SetPropW(hWnd, L"GenieRisingAnim", (HANDLE)1);
        *cloakedOut = TRUE;
        return true;
    }
    SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle | WS_EX_LAYERED);
    SetLayeredWindowAttributes(hWnd, 0, 0, LWA_ALPHA);
    SetPropW(hWnd, L"GenieRisingAnim", (HANDLE)1);
    if (!(exStyle & WS_EX_LAYERED)) SetPropW(hWnd, L"GenieRisingLayered", (HANDLE)1);
    *cloakedOut = FALSE;
    return true;
}

// Second half of the launch sequence: spawn the reveal worker (or roll back).
static void MacGenieLaunchCommit(HWND hWnd, LONG_PTR originalExStyle, BOOL cloaked) {
    MacGenieLaunchData* ld = new MacGenieLaunchData();
    ld->hWnd = hWnd;
    ld->originalExStyle = originalExStyle;
    ld->hiddenByCloak = cloaked;
    if (!MacGenieSpawnWorker(MacGenieLaunchThread, ld)) {
        delete ld;
        MacGenieUndoRisingHide(hWnd, originalExStyle, cloaked);
    }
}

// -------------------------------------------------------------------------
// Close animation (experimental) - contributed by MrCrustyToast, from his MacOS
// Genie Closing Animation mod; its triggers are based on ReDrag's Windows
// Animations. Every path: start a falling genie (StartMacGenieAnim waits for its
// first frame), cloak the real window behind the ghost, then finish the close the
// hook held back (MacGenieFinishClose / the hook itself). Window props:
//  - GenieCloseAnimating: a close genie is in flight for this window;
//  - GenieCloseHandled: this close already played - a later hide / destroy of the
//    same close must not replay it (cleared on the next real show);
//  - GenieCloseBypass: our own reposted close, let it through untouched.
// -------------------------------------------------------------------------
static bool MacGenieIsCloaked(HWND hWnd) {
    UINT cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hWnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
           cloaked;
}

// Treats our own rising-animation cloak as non-cloaked so a Close mid-launch animates cleanly!
static bool MacGenieIsCloakedForClose(HWND hWnd) {
    if (hWnd && GetPropW(hWnd, L"GenieRisingAnim") != nullptr) return false;
    return MacGenieIsCloaked(hWnd);
}

static void MacGenieClearCloseHandled(HWND hWnd) {
    if (GetPropW(hWnd, L"GenieCloseHandled")) RemovePropW(hWnd, L"GenieCloseHandled");
}

// Cloak the real window behind the close ghost. Under the worker lock so an unload
// can't slip between the check and the cloak (the unload path uncloaks).
static bool MacGenieMarkCloseAndCloak(HWND hWnd) {
    std::lock_guard<std::mutex> lock(g_WorkerThreadsMutex);
    if (g_unloading.load(std::memory_order_relaxed)) return false;
    SetPropW(hWnd, L"GenieCloseHandled", (HANDLE)1);
    MacGenieSetCloak(hWnd, TRUE);
    return true;
}

// Wait (bounded) for the close genie of hWnd to finish. Runs on the app's UI
// thread, which is holding the app's DestroyWindow / hide call back meanwhile. The
// render thread never sends this thread a message, so this can't deadlock; and
// while waiting, nonqueued SENT messages are still handled (other threads that
// SendMessage to this thread's windows - the app's workers, the taskbar,
// accessibility tools, broadcasts - aren't stuck behind the genie), while posted
// input stays queued. Same wait as ReDrag's Windows Animations. A sent message
// may destroy the window meanwhile; the callers check IsWindow afterwards.
static void MacGenieWaitCloseAnim(HWND hWnd, DWORD timeoutMs, bool stopIfDestroyed = true) {
    const ULONGLONG start = GetTickCount64();
    while ((!stopIfDestroyed || IsWindow(hWnd)) && !g_unloading.load(std::memory_order_relaxed)) {
        {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            if (!g_AnimActive.count(hWnd)) break;
        }
        const ULONGLONG elapsed = GetTickCount64() - start;
        if (elapsed >= (ULONGLONG)timeoutMs) break;
        DWORD slice = (DWORD)((ULONGLONG)timeoutMs - elapsed);
        if (slice > 10) slice = 10;
        if (MsgWaitForMultipleObjectsEx(0, nullptr, slice, QS_SENDMESSAGE,
                                        MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0) {
            MSG msg;
            PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        }
    }
}

// Does the process have another visible app window besides hWnd? Then closing
// hWnd doesn't end the process, so DestroyWindow needn't be held for the whole
// genie (the ghost is a snapshot on its own thread) - and holding it would freeze
// the app's other windows on the same UI thread (Chromium, Edge...).
struct MacGenieOtherWindowSearch { HWND self; DWORD pid; bool found; };

static BOOL CALLBACK MacGenieFindOtherAppWindow(HWND w, LPARAM lp) {
    MacGenieOtherWindowSearch* s = (MacGenieOtherWindowSearch*)lp;
    if (w == s->self || !IsWindowVisible(w) || GetAncestor(w, GA_ROOT) != w ||
        GetWindow(w, GW_OWNER) ||
        (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        return TRUE;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == s->pid && !MacGenieIsCloaked(w)) {
        s->found = true;
        return FALSE;
    }
    return TRUE;
}

static bool MacGenieHasOtherAppWindow(HWND hWnd) {
    MacGenieOtherWindowSearch search = { hWnd, GetCurrentProcessId(), false };
    EnumWindows(MacGenieFindOtherAppWindow, (LPARAM)&search);
    return search.found;
}

// Start a close genie for hWnd. On failure everything is undone and false returned.
static bool MacGenieStartClose(HWND hWnd, UINT closeMsg) {
    MacGenieSetDwmTransitions(hWnd, FALSE);
    SetPropW(hWnd, L"GenieCloseAnimating", (HANDLE)1);
    if (StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE),
                          FALSE, FALSE, FALSE, NULL, TRUE, closeMsg)) {
        if (MacGenieMarkCloseAndCloak(hWnd)) return true;
        // Unloading: the genie still plays, the window just isn't hidden behind it.
        RemovePropW(hWnd, L"GenieCloseAnimating");
        return false;
    }
    RemovePropW(hWnd, L"GenieCloseAnimating");
    MacGenieSetDwmTransitions(hWnd, TRUE);
    return false;
}

// Live hosted UWP / WinUI frame window (Windows 11 Settings, Calculator,
// Microsoft Store, etc.). Suspended / empty shell frames are DWM-cloaked or
// untitled and are rejected so only real open UWP windows animate on close.
static bool MacGenieIsLiveAppFrameWindow(HWND hWnd) {
    if (!hWnd || !IsWindowVisible(hWnd) || IsIconic(hWnd) ||
        GetAncestor(hWnd, GA_ROOT) != hWnd || MacGenieIsCloakedForClose(hWnd)) {
        return false;
    }
    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
    if ((style & WS_CHILD) || (exStyle & WS_EX_TOOLWINDOW) || GetWindow(hWnd, GW_OWNER)) {
        return false;
    }
    WCHAR cls[128];
    if (!GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) ||
        _wcsicmp(cls, L"ApplicationFrameWindow") != 0) {
        return false;
    }
    if (GetWindowTextLengthW(hWnd) <= 0) return false;
    RECT r;
    return GetWindowRect(hWnd, &r) && (r.right - r.left) >= 300 && (r.bottom - r.top) >= 300;
}

// Popup / overlay / shell-surface classes that are never an app's main window.
static bool MacGenieIsPopupClass(const WCHAR* cls) {
    static const WCHAR* const kClasses[] = {
        L"Xaml_WindowedPopupClass", L"Popup", L"Overlay", L"ToolTip",
        L"CoreWindow", L"ApplicationFrameWindow", L"XamlExplorerHostIslandWindow",
        L"Windows.Internal.Shell.TabProxyWindow",
    };
    for (const WCHAR* c : kClasses) {
        if (_wcsicmp(cls, c) == 0) return true;
    }
    return false;
}

// Inside explorer.exe only File Explorer windows count as app windows: the shell's
// own full-monitor surfaces (around lock / power transitions, the desktop, flyouts)
// look like large unowned windows and would otherwise play a whole-screen genie and
// hold a shell thread for it. Same rule as ReDrag's Windows Animations.
static bool MacGenieIsExplorerProcess() {
    static const bool isExplorer = [] {
        WCHAR path[MAX_PATH];
        DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (!len || len >= MAX_PATH) return false;
        const WCHAR* name = wcsrchr(path, L'\\');
        return _wcsicmp(name ? name + 1 : path, L"explorer.exe") == 0;
    }();
    return isExplorer;
}

static bool MacGenieIsBlockedShellWindow(const WCHAR* cls) {
    return MacGenieIsExplorerProcess() &&
           _wcsicmp(cls, L"CabinetWClass") != 0 &&
           _wcsicmp(cls, L"ExploreWClass") != 0 &&
           _wcsicmp(cls, L"Windhawk_" WH_MOD_ID L"_SettingsUI") != 0;
}

// A window being destroyed by DestroyWindow on its own thread that is an app's main
// window: visible, on this desktop, a root window with no owner, not a tool window
// or popup / shell surface, at least 300x300 (the Windows Animations rule - smaller
// unowned windows are mostly splash screens, toasts and overlays).
static bool MacGenieIsCloseTarget(HWND hWnd) {
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed) || !g_closeAnimation.load(std::memory_order_relaxed) || MacGenieIsOwnModWindow(hWnd)) return false;
    if (!hWnd || !IsWindowVisible(hWnd) || IsIconic(hWnd) ||
        GetAncestor(hWnd, GA_ROOT) != hWnd ||
        GetWindowThreadProcessId(hWnd, nullptr) != GetCurrentThreadId()) {
        return false;
    }
    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
    if ((style & WS_CHILD) || (exStyle & WS_EX_TOOLWINDOW) || GetWindow(hWnd, GW_OWNER)) {
        return false;
    }
    // (The popup list includes Explorer's small taskbar tab proxy for browser
    // windows, which would otherwise play a second, thin genie.)
    WCHAR cls[128];
    if (!GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) || MacGenieIsBlockedShellWindow(cls)) {
        return false;
    }
    if (_wcsicmp(cls, L"ApplicationFrameWindow") == 0) {
        return MacGenieIsLiveAppFrameWindow(hWnd);
    }
    if (MacGenieIsPopupClass(cls)) return false;
    // Cloaked = not on screen here (another virtual desktop, or already hidden).
    if (MacGenieIsCloakedForClose(hWnd)) return false;
    RECT r;
    return GetWindowRect(hWnd, &r) && r.right - r.left >= 300 && r.bottom - r.top >= 300;
}

// Classes whose close is caught at WM_CLOSE / SC_CLOSE in DefWindowProcW (they
// don't reach DestroyWindow on their own thread with their content intact).
static bool MacGenieIsCloseMessageClass(HWND hWnd) {
    WCHAR cls[128];
    if (!hWnd || !GetClassNameW(hWnd, cls, ARRAYSIZE(cls))) return false;
    if (_wcsicmp(cls, L"ApplicationFrameWindow") == 0) {
        return MacGenieIsLiveAppFrameWindow(hWnd);
    }
    return _wcsicmp(cls, L"ConsoleWindowClass") == 0 ||
           _wcsicmp(cls, L"CASCADIA_HOSTING_WINDOW_CLASS") == 0 ||
           _wcsicmp(cls, L"TaskManagerWindow") == 0 ||
           _wcsicmp(cls, L"WinUIDesktopWin32WindowClass") == 0;
}

// "Hide to the tray" treated as a close: a visible, real app main window of this
// process (>= 300x300), not a popup / shell / close-message class. Live
// ApplicationFrameWindow frames (Windows 11 Settings, etc.) also hide on close
// when ApplicationFrameHost suspends/recycles the frame, so allow them whenever
// close_animation is enabled.
// Returns the parent ApplicationFrameWindow if hWnd is a hosted UWP CoreWindow
// (e.g. Windows 11 Settings inside SystemSettings.exe) that fills its live frame.
static HWND MacGenieGetHostedAppFrame(HWND hWnd) {
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed) || !g_closeAnimation.load(std::memory_order_relaxed) || !hWnd) return NULL;
    WCHAR cls[128];
    if (!GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) ||
        _wcsicmp(cls, L"Windows.UI.Core.CoreWindow") != 0) {
        return NULL;
    }
    HWND hRoot = GetAncestor(hWnd, GA_ROOT);
    if (!hRoot || hRoot == hWnd || !MacGenieIsLiveAppFrameWindow(hRoot)) return NULL;
    RECT rcCore, rcRoot;
    if (!GetWindowRect(hWnd, &rcCore) || !GetWindowRect(hRoot, &rcRoot)) return NULL;
    int coreW = rcCore.right - rcCore.left;
    int coreH = rcCore.bottom - rcCore.top;
    int rootW = rcRoot.right - rcRoot.left;
    int rootH = rcRoot.bottom - rcRoot.top;
    if (rootW < 300 || rootH < 300 || coreW * 2 < rootW || coreH * 2 < rootH) return NULL;
    return hRoot;
}

static bool MacGenieShouldTreatHideAsClose(HWND hWnd) {
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed) || !g_closeAnimation.load(std::memory_order_relaxed) || MacGenieIsOwnModWindow(hWnd)) {
        return false;
    }
    if (!IsWindow(hWnd) || !IsWindowVisible(hWnd) || IsIconic(hWnd) ||
        GetAncestor(hWnd, GA_ROOT) != hWnd) {
        return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    bool sameProcess = (pid == GetCurrentProcessId());
    if (MacGenieIsLiveAppFrameWindow(hWnd)) {
        return sameProcess || MacGenieIsExplorerProcess();
    }
    if (!sameProcess || !g_hideAsClose.load(std::memory_order_relaxed)) {
        return false;
    }
    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
    if ((style & WS_CHILD) || (exStyle & WS_EX_TOOLWINDOW) ||
        GetWindow(hWnd, GW_OWNER) || MacGenieIsCloseMessageClass(hWnd)) {
        return false;
    }
    WCHAR cls[128];
    if (!GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) || MacGenieIsPopupClass(cls) ||
        MacGenieIsBlockedShellWindow(cls)) {
        return false;
    }
    if (MacGenieIsCloakedForClose(hWnd)) return false;
    RECT r;
    return GetWindowRect(hWnd, &r) && r.right - r.left >= 300 && r.bottom - r.top >= 300;
}

static bool MacGenieCloseBlocked(HWND hWnd) {
    return GetPropW(hWnd, L"GenieCloseBypass") || GetPropW(hWnd, L"GenieCloseHandled") ||
           GetPropW(hWnd, L"GenieCloseAnimating") || MacGenieHasActiveGhostFor(hWnd, true) ||
           g_unloading.load(std::memory_order_relaxed);
}

// Synchronous hide (ShowWindow / SetWindowPlacement / SetWindowPos): play the
// genie first, then the caller performs the hide and MacGenieFinishNativeHide
// uncloaks the (now hidden) window. For cross-process ApplicationFrameWindow hides
// from explorer.exe, we start the ghost (waiting for frame 0) and let the hide
// proceed immediately behind it without blocking explorer.exe's UI thread.
static bool MacGenieAnimateBeforeNativeHide(HWND hWnd) {
    if (!MacGenieShouldTreatHideAsClose(hWnd) || MacGenieCloseBlocked(hWnd)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (pid != GetCurrentProcessId()) {
        // Cross-process hide (explorer.exe hiding ApplicationFrameWindow):
        // show frame 0 of the close genie, then let the real window hide immediately.
        MacGenieSetDwmTransitions(hWnd, FALSE);
        if (StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE),
                              FALSE, FALSE, FALSE, NULL, TRUE, WM_DESTROY)) {
            SetPropW(hWnd, L"GenieCloseHandled", (HANDLE)1);
            return true;
        }
        MacGenieSetDwmTransitions(hWnd, TRUE);
        return false;
    }
    if (!MacGenieStartClose(hWnd, WM_DESTROY)) return false;
    MacGenieWaitCloseAnim(hWnd, 3500);
    return true;
}

static void MacGenieFinishNativeHide(HWND hWnd, bool animated) {
    if (!animated || !IsWindow(hWnd)) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (pid == GetCurrentProcessId()) {
        MacGenieSetCloak(hWnd, FALSE);
        RemovePropW(hWnd, L"GenieCloseAnimating");
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_LaunchSeen.erase(hWnd);
    }
    // GenieCloseHandled stays until the next real show: some apps hide first and
    // destroy later, and that destroy must not replay the close.
    MacGenieSetDwmTransitions(hWnd, TRUE);
    if (!IsWindowVisible(hWnd)) {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_LaunchSeen.erase(hWnd);
    }
}

BOOL WINAPI DestroyWindow_Hook(HWND hWnd) {
    // Hosted UWP CoreWindow (e.g. Windows 11 Settings inside SystemSettings.exe):
    // if the app destroys its CoreWindow directly before ApplicationFrameHost hides
    // the frame, capture the live ApplicationFrameWindow into a close genie first,
    // immediately destroy the CoreWindow so the frame closes behind the ghost, and
    // keep this process alive until the close genie finishes.
    if (HWND hAppFrame = MacGenieGetHostedAppFrame(hWnd)) {
        if (!MacGenieCloseBlocked(hAppFrame)) {
            MacGenieSetDwmTransitions(hAppFrame, FALSE);
            bool started = StartMacGenieAnim(hAppFrame, FALSE,
                                             GetWindowLongPtrW(hAppFrame, GWL_EXSTYLE),
                                             FALSE, FALSE, FALSE, NULL, TRUE, WM_DESTROY);
            if (started) SetPropW(hAppFrame, L"GenieCloseHandled", (HANDLE)1);
            else MacGenieSetDwmTransitions(hAppFrame, TRUE);
            BOOL res = DestroyWindow_Original(hWnd);
            if (started) {
                MacGenieWaitCloseAnim(hAppFrame, 4000, false);
                if (IsWindow(hAppFrame)) MacGenieSetDwmTransitions(hAppFrame, TRUE);
            }
            return res;
        }
    }

    // Chromium, Firefox and Electron windows destroy themselves directly after
    // their own close handling, without WM_CLOSE reaching DefWindowProcW. Animate
    // at this confirmed-destruction point, then let the destroy through. The
    // destroy is held for the whole genie only for the process's last window (so
    // the process doesn't exit under the ghost); otherwise only for its first frame.
    bool animated = false;
    if (MacGenieIsCloseTarget(hWnd) && !MacGenieCloseBlocked(hWnd)) {
        animated = MacGenieStartClose(hWnd, WM_DESTROY);
        if (animated && !MacGenieIsSettingsUiWindow(hWnd) && !MacGenieHasOtherAppWindow(hWnd)) {
            MacGenieWaitCloseAnim(hWnd, 4000);
        }
    }
    BOOL result = DestroyWindow_Original(hWnd);
    if (!result && animated && IsWindow(hWnd)) {
        RemovePropW(hWnd, L"GenieCloseHandled");
        RemovePropW(hWnd, L"GenieCloseAnimating");
        MacGenieSetCloak(hWnd, FALSE);
        MacGenieSetDwmTransitions(hWnd, TRUE);
    }
    return result;
}

BOOL WINAPI ShowWindow_Hook(HWND hWnd, int nCmdShow) {
    if (nCmdShow == SW_HIDE) {
        if (HWND hAppFrame = MacGenieGetHostedAppFrame(hWnd)) {
            if (!MacGenieCloseBlocked(hAppFrame)) {
                MacGenieSetDwmTransitions(hAppFrame, FALSE);
                bool started = StartMacGenieAnim(hAppFrame, FALSE,
                                                 GetWindowLongPtrW(hAppFrame, GWL_EXSTYLE),
                                                 FALSE, FALSE, FALSE, NULL, TRUE, WM_DESTROY);
                if (started) SetPropW(hAppFrame, L"GenieCloseHandled", (HANDLE)1);
                else MacGenieSetDwmTransitions(hAppFrame, TRUE);
                BOOL res = ShowWindow_Original(hWnd, nCmdShow);
                if (started) {
                    MacGenieWaitCloseAnim(hAppFrame, 4000, false);
                    if (IsWindow(hAppFrame)) MacGenieSetDwmTransitions(hAppFrame, TRUE);
                }
                return res;
            }
        }
        bool animated = MacGenieAnimateBeforeNativeHide(hWnd);
        BOOL res = ShowWindow_Original(hWnd, nCmdShow);
        MacGenieFinishNativeHide(hWnd, animated);
        return res;
    }
    MacGenieClearCloseHandled(hWnd);

    if (MacGenieIsMinimizeCmd(nCmdShow)) {
        if (!MacGenieTryQueueMinimizeDuringRise(hWnd)) {
            if (IsWindowVisible(hWnd) && !IsIconic(hWnd) && MacGenieShouldAnimate(hWnd)) {
                MacGenieSetDwmTransitions(hWnd, FALSE);
                StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE));
            }
        }
        return ShowWindow_Original(hWnd, nCmdShow);
    }

    if (MacGenieIsRestoreCmd(nCmdShow) && IsIconic(hWnd)) {
        LONG_PTR restoreOrigEx = 0;
        BOOL restoreCloaked = TRUE;
        if (MacGenieRestorePrepare(hWnd, &restoreOrigEx, &restoreCloaked)) {
            BOOL isCrossThread = (GetWindowThreadProcessId(hWnd, nullptr) != GetCurrentThreadId());
            BOOL res = ShowWindow_Original(hWnd, nCmdShow);
            MacGenieRestoreCommit(hWnd, restoreOrigEx, restoreCloaked, isCrossThread);
            return res;
        }
        return ShowWindow_Original(hWnd, nCmdShow);
    }

    if (IsWindowVisible(hWnd) && !IsIconic(hWnd) &&
        ((nCmdShow == SW_MAXIMIZE && !IsZoomed(hWnd)) ||
         ((nCmdShow == SW_SHOWNORMAL || nCmdShow == SW_RESTORE) && IsZoomed(hWnd)))) {
        MacGenieMaxPrep maxPrep;
        if (MacGeniePrepareMaximize(hWnd, maxPrep)) {
            BOOL res = ShowWindow_Original(hWnd, nCmdShow);
            MacGenieCommitMaximize(maxPrep);
            return res;
        }
    }

    LONG_PTR launchOrigEx;
    BOOL launchCloaked;
    if (MacGenieLaunchPrepare(hWnd, nCmdShow, &launchOrigEx, &launchCloaked)) {
        BOOL res = ShowWindow_Original(hWnd, nCmdShow);
        MacGenieLaunchCommit(hWnd, launchOrigEx, launchCloaked);
        return res;
    }

    return ShowWindow_Original(hWnd, nCmdShow);
}

LRESULT WINAPI DefWindowProcW_Hook(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
    if (Msg == WM_SHOWWINDOW && wParam && !IsIconic(hWnd)) {
        MacGenieClearCloseHandled(hWnd);   // shown again: a later close animates
    }
    if (Msg == WM_ENTERSIZEMOVE) {
        MacGenieOnEnterSizeMove(hWnd);
    } else if (Msg == WM_EXITSIZEMOVE) {
        LRESULT res = DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
        MacGenieOnExitSizeMove(hWnd);
        return res;
    }

    // Close animation: WM_CLOSE / SC_CLOSE for the close-message classes. The close
    // is swallowed while the genie plays and reposted (with a bypass marker) by the
    // render thread's teardown.
    bool closeMessage = Msg == WM_CLOSE ||
                        (Msg == WM_SYSCOMMAND && (wParam & 0xFFF0) == SC_CLOSE);
    if (closeMessage && GetPropW(hWnd, L"GenieCloseBypass")) {
        // SC_CLOSE's default processing generates WM_CLOSE synchronously: carry the
        // bypass through that handoff and consume it at WM_CLOSE.
        if (Msg == WM_CLOSE) RemovePropW(hWnd, L"GenieCloseBypass");
        return DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
    }
    if (closeMessage && IsWindowVisible(hWnd) && GetPropW(hWnd, L"GenieCloseAnimating")) {
        return 0;   // a second close click while the close genie is playing
    }
    if (closeMessage && g_closeAnimation.load(std::memory_order_relaxed) &&
        MacGenieIsCloseMessageClass(hWnd) &&
        IsWindowVisible(hWnd) && !IsIconic(hWnd) && GetAncestor(hWnd, GA_ROOT) == hWnd &&
        !MacGenieIsCloakedForClose(hWnd) && !MacGenieCloseBlocked(hWnd)) {
        if (MacGenieStartClose(hWnd, Msg)) return 0;
    }

    if (Msg == WM_DESTROY) {
        RemovePropW(hWnd, L"GenieCloseHandled");
        RemovePropW(hWnd, L"GenieCloseAnimating");
        RemovePropW(hWnd, L"GenieCloseBypass");
        RemovePropW(hWnd, L"GenieNcCloseDown");
        RemovePropW(hWnd, L"GenieRisingAnim");
        RemovePropW(hWnd, L"GenieRisingLayered");
        RemovePropW(hWnd, L"GenieQueueMinimize");
        RemovePropW(hWnd, L"GenieCancelRising");
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        auto it = g_SnapshotCache.find(hWnd);
        if (it != g_SnapshotCache.end()) {
            DeleteObject(it->second.hBmp);
            g_SnapshotCache.erase(it);
        }
        g_IconPositions.erase(hWnd);
        g_LaunchSeen.erase(hWnd);
        { std::lock_guard<std::mutex> dl(g_DragStartMutex); g_DragStartRects.erase(hWnd); }
    }

    if (Msg == WM_SYSCOMMAND) {
        UINT cmd = wParam & 0xFFF0;
        if (cmd == SC_MINIMIZE) {
            // Our own deferred minimize (auto-hide path) re-enters here via
            // SendMessageTimeoutW - let it pass straight through, no recursion.
            if (GetPropW(hWnd, L"GenieBypass")) {
                return DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
            }
            if (MacGenieTryQueueMinimizeDuringRise(hWnd)) {
                return DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
            }
            if (IsWindowVisible(hWnd) && !IsIconic(hWnd) && MacGenieShouldAnimate(hWnd)) {
                // Auto-hide taskbar? Reveal it, defer the real minimize until the
                // animation finishes so it doesn't slide away mid-genie.
                // (Potassiumuncher's engine, reconciled with MINE's cloak hide.)
                BOOL requestedUnhide = FALSE;
                HWND hNext = NULL;
                if (g_unhideEnabled.load(std::memory_order_relaxed) && Wh_GetIntValue(L"mg_dockEnabled", 0) == 0) {
                    HWND hTray = FindTaskbarForMonitor(MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST));
                    if (hTray) {
                        APPBARDATA abd = { sizeof(APPBARDATA) };
                        abd.hWnd = hTray;
                        UINT uState = (UINT)SHAppBarMessage(ABM_GETSTATE, &abd);
                        if (uState & ABS_AUTOHIDE) {
                            requestedUnhide = TRUE;
                            HWND hwndIter = GetWindow(hWnd, GW_HWNDNEXT);
                            while (hwndIter) {
                                if (IsWindowVisible(hwndIter) && !IsIconic(hwndIter) &&
                                    GetAncestor(hwndIter, GA_ROOT) == hwndIter &&
                                    GetWindowTextLengthW(hwndIter) > 0 &&
                                    hwndIter != hWnd && hwndIter != hTray) {
                                    DWORD exStyle = GetWindowLongPtrW(hwndIter, GWL_EXSTYLE);
                                    if (!(exStyle & WS_EX_TOOLWINDOW)) { hNext = hwndIter; break; }
                                }
                                hwndIter = GetWindow(hwndIter, GW_HWNDNEXT);
                            }
                            SetForegroundWindow(hTray);
                        }
                    }
                }

                MacGenieSetDwmTransitions(hWnd, FALSE);
                if (requestedUnhide) {
                    // Deferred path: animate, then (in the worker) cloak-hide is
                    // applied by us here after the first frame, and the worker does
                    // the real minimize + focus juggle at the end.
                    bool ok = StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE),
                                                FALSE, TRUE, TRUE, hNext);
                    if (ok) {
                        // First frame is up (StartMacGenieAnim waited): hide the real
                        // window with a flash-free cloak; worker minimizes it later.
                        MacGenieSetCloak(hWnd, TRUE);
                        return 0;
                    }
                    // Spawn failed: fall back to a normal immediate minimize.
                    return DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
                }
                // Normal minimize (MINE): first-frame gate, then real minimize.
                StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE));
            }
            return DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
        }
        else if (cmd == SC_RESTORE && IsIconic(hWnd)) {
            LONG_PTR restoreOrigEx = 0;
            BOOL restoreCloaked = TRUE;
            if (MacGenieRestorePrepare(hWnd, &restoreOrigEx, &restoreCloaked)) {
                LRESULT res = DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
                MacGenieRestoreCommit(hWnd, restoreOrigEx, restoreCloaked, FALSE);
                return res;
            }
        }
        else if ((cmd == SC_MAXIMIZE && !IsZoomed(hWnd)) ||
                 (cmd == SC_RESTORE && IsZoomed(hWnd))) {
            MacGenieMaxPrep maxPrep;
            if (MacGeniePrepareMaximize(hWnd, maxPrep)) {
                LRESULT res = DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
                MacGenieCommitMaximize(maxPrep);
                return res;
            }
        }
    }
    return DefWindowProcW_Original(hWnd, Msg, wParam, lParam);
}

// MDI frame windows (mmc.exe / Device Manager, Event Viewer, Disk Management, Services)
// route title-bar SC_MINIMIZE / SC_RESTORE through DefFrameProcW. Intercept here too
// so clicking the minimize button on Device Manager always animates cleanly; if
// DefFrameProcW chains into DefWindowProcW, g_AnimActive / GenieRestoreActive prevent
// any duplicate animation.
LRESULT WINAPI DefFrameProcW_Hook(HWND hWnd, HWND hWndMDIClient, UINT Msg,
                                  WPARAM wParam, LPARAM lParam) {
    if (Msg == WM_SHOWWINDOW && wParam && !IsIconic(hWnd)) {
        MacGenieClearCloseHandled(hWnd);
    }
    if (Msg == WM_ENTERSIZEMOVE) {
        MacGenieOnEnterSizeMove(hWnd);
    } else if (Msg == WM_EXITSIZEMOVE) {
        LRESULT res = DefFrameProcW_Original(hWnd, hWndMDIClient, Msg, wParam, lParam);
        MacGenieOnExitSizeMove(hWnd);
        return res;
    }

    if (Msg == WM_DESTROY) {
        RemovePropW(hWnd, L"GenieCloseHandled");
        RemovePropW(hWnd, L"GenieCloseAnimating");
        RemovePropW(hWnd, L"GenieCloseBypass");
        RemovePropW(hWnd, L"GenieNcCloseDown");
        RemovePropW(hWnd, L"GenieRisingAnim");
        RemovePropW(hWnd, L"GenieRisingLayered");
        RemovePropW(hWnd, L"GenieQueueMinimize");
        RemovePropW(hWnd, L"GenieCancelRising");
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        auto it = g_SnapshotCache.find(hWnd);
        if (it != g_SnapshotCache.end()) {
            DeleteObject(it->second.hBmp);
            g_SnapshotCache.erase(it);
        }
        g_IconPositions.erase(hWnd);
        g_LaunchSeen.erase(hWnd);
        { std::lock_guard<std::mutex> dl(g_DragStartMutex); g_DragStartRects.erase(hWnd); }
    }

    if (Msg == WM_SYSCOMMAND) {
        UINT cmd = wParam & 0xFFF0;
        if (cmd == SC_MINIMIZE && !GetPropW(hWnd, L"GenieBypass")) {
            if (MacGenieTryQueueMinimizeDuringRise(hWnd)) {
                return DefFrameProcW_Original(hWnd, hWndMDIClient, Msg, wParam, lParam);
            }
            if (IsWindowVisible(hWnd) && !IsIconic(hWnd) && MacGenieShouldAnimate(hWnd)) {
                BOOL requestedUnhide = FALSE;
                HWND hNext = NULL;
                if (g_unhideEnabled.load(std::memory_order_relaxed) && Wh_GetIntValue(L"mg_dockEnabled", 0) == 0) {
                    HWND hTray = FindTaskbarForMonitor(MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST));
                    if (hTray) {
                        APPBARDATA abd = { sizeof(APPBARDATA) };
                        abd.hWnd = hTray;
                        UINT uState = (UINT)SHAppBarMessage(ABM_GETSTATE, &abd);
                        if (uState & ABS_AUTOHIDE) {
                            requestedUnhide = TRUE;
                            HWND hwndIter = GetWindow(hWnd, GW_HWNDNEXT);
                            while (hwndIter) {
                                if (IsWindowVisible(hwndIter) && !IsIconic(hwndIter) &&
                                    GetAncestor(hwndIter, GA_ROOT) == hwndIter &&
                                    GetWindowTextLengthW(hwndIter) > 0 &&
                                    hwndIter != hWnd && hwndIter != hTray) {
                                    DWORD exStyle = GetWindowLongPtrW(hwndIter, GWL_EXSTYLE);
                                    if (!(exStyle & WS_EX_TOOLWINDOW)) { hNext = hwndIter; break; }
                                }
                                hwndIter = GetWindow(hwndIter, GW_HWNDNEXT);
                            }
                            SetForegroundWindow(hTray);
                        }
                    }
                }
                MacGenieSetDwmTransitions(hWnd, FALSE);
                if (requestedUnhide) {
                    bool ok = StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE),
                                                FALSE, TRUE, TRUE, hNext);
                    if (ok) {
                        MacGenieSetCloak(hWnd, TRUE);
                        return 0;
                    }
                    return DefFrameProcW_Original(hWnd, hWndMDIClient, Msg, wParam, lParam);
                }
                StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE));
            }
            return DefFrameProcW_Original(hWnd, hWndMDIClient, Msg, wParam, lParam);
        } else if (cmd == SC_RESTORE && IsIconic(hWnd)) {
            LONG_PTR restoreOrigEx = 0;
            BOOL restoreCloaked = TRUE;
            if (MacGenieRestorePrepare(hWnd, &restoreOrigEx, &restoreCloaked)) {
                LRESULT res = DefFrameProcW_Original(hWnd, hWndMDIClient, Msg, wParam, lParam);
                MacGenieRestoreCommit(hWnd, restoreOrigEx, restoreCloaked, FALSE);
                return res;
            }
        } else if ((cmd == SC_MAXIMIZE && !IsZoomed(hWnd)) ||
                   (cmd == SC_RESTORE && IsZoomed(hWnd))) {
            MacGenieMaxPrep maxPrep;
            if (MacGeniePrepareMaximize(hWnd, maxPrep)) {
                LRESULT res = DefFrameProcW_Original(hWnd, hWndMDIClient, Msg, wParam, lParam);
                MacGenieCommitMaximize(maxPrep);
                return res;
            }
        }
    }
    return DefFrameProcW_Original(hWnd, hWndMDIClient, Msg, wParam, lParam);
}

// Per-thread WH_CALLWNDPROC hooks installed ONLY inside ApplicationFrameHost.exe.
// Clicking the X button or pressing Alt+F4 on Windows 11 Settings delivers
// WM_SYSCOMMAND(SC_CLOSE) / WM_CLOSE directly via win32k/SendMessage (bypassing
// DispatchMessageW) and ApplicationFrameWindow's WndProc handles it without
// forwarding to DefWindowProcW. WH_CALLWNDPROC intercepts it while Settings is
// still live on screen, plays the close genie while cloaked, then lets the real
// close proceed invisibly behind the cloak.
std::mutex g_AppFrameHookMutex;
std::unordered_map<DWORD, HHOOK> g_AppFrameCallWndHooks;

static DWORD WINAPI MacGenieAppFramePostCloseThread(LPVOID lpParam) {
    HWND hWnd = (HWND)lpParam;
    auto isStillVisibleOnScreen = [](HWND w) -> bool {
        if (!IsWindow(w) || !IsWindowVisible(w)) return false;
        UINT c = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &c, sizeof(c))) &&
            (c & ~(UINT)DWM_CLOAKED_APP)) {
            return false;
        }
        return true;
    };
    // Wait for our close genie to finish first (so the real window stays cloaked
    // for the full animation even if an app delays closing or shows a prompt).
    for (int i = 0; i < 350 && IsWindow(hWnd) && !g_unloading.load(std::memory_order_relaxed); ++i) {
        {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            if (!g_AnimActive.count(hWnd)) break;
        }
        Sleep(10);
    }
    // Brief grace window for the shell to finish cloaking/destroying the frame.
    for (int i = 0; i < 25 && isStillVisibleOnScreen(hWnd) &&
                    !g_unloading.load(std::memory_order_relaxed); ++i) {
        Sleep(10);
    }
    if (IsWindow(hWnd)) {
        MacGenieSetCloak(hWnd, FALSE);
        RemovePropW(hWnd, L"GenieCloseAnimating");
        MacGenieSetDwmTransitions(hWnd, TRUE);
        if (isStillVisibleOnScreen(hWnd)) {
            RemovePropW(hWnd, L"GenieCloseHandled");
            RemovePropW(hWnd, L"GenieCloseBypass");
        } else {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            g_LaunchSeen.erase(hWnd);
        }
    }
    return 0;
}

static LRESULT CALLBACK MacGenieAppFrameCallWndProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && lParam && !g_unloading.load(std::memory_order_relaxed)) {
        EnsureSettingsFresh();
        if (!g_enabled.load(std::memory_order_relaxed)) return CallNextHookEx(NULL, nCode, wParam, lParam);
        const CWPSTRUCT* cwp = (const CWPSTRUCT*)lParam;
        if (cwp->hwnd) {
            UINT msg = cwp->message;
            bool isClose = (msg == WM_CLOSE) ||
                           (msg == WM_SYSCOMMAND && (cwp->wParam & 0xFFF0) == SC_CLOSE);
            if (isClose && g_closeAnimation.load(std::memory_order_relaxed)) {
                HWND hRoot = GetAncestor(cwp->hwnd, GA_ROOT);
                if (hRoot && MacGenieIsLiveAppFrameWindow(hRoot) &&
                    !MacGenieCloseBlocked(hRoot)) {
                    if (MacGenieStartClose(hRoot, WM_DESTROY)) {
                        MacGenieWaitCloseAnim(hRoot, 3500);
                        if (!MacGenieSpawnWorker(MacGenieAppFramePostCloseThread, hRoot) &&
                            IsWindow(hRoot)) {
                            MacGenieSetCloak(hRoot, FALSE);
                            RemovePropW(hRoot, L"GenieCloseAnimating");
                            MacGenieSetDwmTransitions(hRoot, TRUE);
                        }
                    }
                }
            }
        }
    }
    return CallNextHookEx(NULL, nCode, wParam, lParam);
}

static void MacGenieEnsureAppFrameThreadHook() {
    if (!MacGenieIsAppFrameHostProcess() || g_unloading.load(std::memory_order_relaxed)) return;
    DWORD tid = GetCurrentThreadId();
    {
        std::lock_guard<std::mutex> lock(g_AppFrameHookMutex);
        if (g_AppFrameCallWndHooks.count(tid)) return;
    }
    HHOOK hHook = SetWindowsHookExW(WH_CALLWNDPROC, MacGenieAppFrameCallWndProc, NULL, tid);
    if (!hHook) return;
    std::lock_guard<std::mutex> lock(g_AppFrameHookMutex);
    if (g_unloading.load(std::memory_order_relaxed) ||
        !g_AppFrameCallWndHooks.emplace(tid, hHook).second) {
        UnhookWindowsHookEx(hHook);
    }
}

// Installed ONLY inside ApplicationFrameHost.exe:
//  - Clicking the X button on Windows 11 Settings (and other UWP frames) delivers
//    WM_NCLBUTTONDOWN(HTCLOSE) -> WM_NCLBUTTONUP(HTCLOSE) to ApplicationFrameTitleBarWindow,
//    which asks the shell to cloak and close the frame directly without ever sending
//    WM_CLOSE or SC_CLOSE. Capturing the close genie on WM_NCLBUTTONUP(HTCLOSE) while
//    the frame is still live and uncloaked plays the close genie cleanly behind the
//    ghost and lets the real close proceed immediately.
//  - Also catches queued WM_CLOSE / SC_CLOSE (e.g. taskbar Close window / Alt+F4).
LRESULT WINAPI DispatchMessageW_Hook(const MSG* lpMsg) {
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed)) return DispatchMessageW_Original(lpMsg);
    MacGenieEnsureAppFrameThreadHook();
    if (lpMsg && lpMsg->hwnd) {
        UINT msg = lpMsg->message;
        if (msg == WM_NCLBUTTONDOWN) {
            HWND hRoot = GetAncestor(lpMsg->hwnd, GA_ROOT);
            if (hRoot) {
                if (lpMsg->wParam == HTCLOSE) {
                    SetPropW(hRoot, L"GenieNcCloseDown", (HANDLE)1);
                } else if (GetPropW(hRoot, L"GenieNcCloseDown")) {
                    RemovePropW(hRoot, L"GenieNcCloseDown");
                }
            }
        } else if (msg == WM_NCLBUTTONUP) {
            HWND hRoot = GetAncestor(lpMsg->hwnd, GA_ROOT);
            if (hRoot) {
                bool hadDown = RemovePropW(hRoot, L"GenieNcCloseDown") != nullptr;
                if (lpMsg->wParam == HTCLOSE && hadDown &&
                    g_closeAnimation.load(std::memory_order_relaxed) &&
                    MacGenieIsLiveAppFrameWindow(hRoot) && !MacGenieCloseBlocked(hRoot)) {
                    if (MacGenieStartClose(hRoot, WM_DESTROY)) {
                        if (!MacGenieSpawnWorker(MacGenieAppFramePostCloseThread, hRoot) &&
                            IsWindow(hRoot)) {
                            MacGenieSetCloak(hRoot, FALSE);
                            RemovePropW(hRoot, L"GenieCloseAnimating");
                            MacGenieSetDwmTransitions(hRoot, TRUE);
                        }
                    }
                }
            }
        } else if (msg == WM_LBUTTONUP || msg == WM_CAPTURECHANGED) {
            HWND hRoot = GetAncestor(lpMsg->hwnd, GA_ROOT);
            if (hRoot && GetPropW(hRoot, L"GenieNcCloseDown")) {
                RemovePropW(hRoot, L"GenieNcCloseDown");
            }
        }

        bool isClose = (msg == WM_CLOSE) ||
                       (msg == WM_SYSCOMMAND && (lpMsg->wParam & 0xFFF0) == SC_CLOSE);
        if (isClose) {
            HWND hRoot = GetAncestor(lpMsg->hwnd, GA_ROOT);
            if (hRoot) {
                if (GetPropW(hRoot, L"GenieCloseBypass")) {
                    LRESULT res = DispatchMessageW_Original(lpMsg);
                    if (IsWindow(hRoot)) RemovePropW(hRoot, L"GenieCloseBypass");
                    return res;
                }
                if (IsWindowVisible(hRoot) && GetPropW(hRoot, L"GenieCloseAnimating")) {
                    return 0;
                }
                if (g_closeAnimation.load(std::memory_order_relaxed) &&
                    MacGenieIsLiveAppFrameWindow(hRoot) && !MacGenieCloseBlocked(hRoot)) {
                    if (MacGenieStartClose(hRoot, msg)) return 0;
                }
            }
        }
    }
    return DispatchMessageW_Original(lpMsg);
}

// Installed ONLY inside ApplicationFrameHost.exe:
//  - On DWMWA_CLOAK -> FALSE: catches first-time UWP launch (Settings, Store, etc.)
//    at the exact moment the host finishes painting behind its startup cloak and
//    tries to reveal the frame, playing the rising open genie before uncloaking.
//  - On DWMWA_CLOAK -> TRUE: catches UWP closes that cloak the frame directly
//    without dispatching WM_CLOSE through DispatchMessageW, playing the close genie
//    while the window is still visible on screen before letting the cloak apply.
HRESULT WINAPI DwmSetWindowAttribute_Hook(HWND hWnd, DWORD dwAttribute,
                                          LPCVOID pvAttribute, DWORD cbAttribute) {
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed)) {
        return DwmSetWindowAttribute_Original(hWnd, dwAttribute, pvAttribute, cbAttribute);
    }
    MacGenieEnsureAppFrameThreadHook();
    if (dwAttribute == DWMWA_CLOAK && pvAttribute && cbAttribute >= sizeof(BOOL) &&
        hWnd && !g_unloading.load(std::memory_order_relaxed) &&
        GetAncestor(hWnd, GA_ROOT) == hWnd) {
        WCHAR cls[64];
        if (GetClassNameW(hWnd, cls, ARRAYSIZE(cls)) &&
            _wcsicmp(cls, L"ApplicationFrameWindow") == 0) {
            BOOL cloakVal = *(const BOOL*)pvAttribute;
            if (!cloakVal) {
                // Host is uncloaking an ApplicationFrameWindow -> launch open genie.
                if (g_launchAnimation.load(std::memory_order_relaxed) &&
                    IsWindowVisible(hWnd) && !IsIconic(hWnd) &&
                    !GetPropW(hWnd, L"GenieRestoreActive") &&
                    !GetPropW(hWnd, L"GenieCloseAnimating") &&
                    MacGenieShouldAnimate(hWnd)) {
                    bool shouldAnimate = false;
                    {
                        std::lock_guard<std::mutex> lock(g_CacheMutex);
                        if (!g_AnimActive.count(hWnd) && g_LaunchSeen.insert(hWnd).second) {
                            shouldAnimate = true;
                        }
                    }
                    if (shouldAnimate) {
                        if (MacGenieIsExcluded(hWnd)) {
                            return DwmSetWindowAttribute_Original(hWnd, dwAttribute,
                                                                  pvAttribute, cbAttribute);
                        }
                        MacGenieClearCloseHandled(hWnd);
                        MacGenieSetDwmTransitions(hWnd, FALSE);
                        LONG_PTR origEx = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
                        MacGenieLaunchCommit(hWnd, origEx, TRUE);
                        return S_OK;  // stay cloaked until the rising genie completes
                    }
                }
            } else {
                // Host is cloaking a live, visible ApplicationFrameWindow -> close genie.
                bool inFlight = false;
                {
                    std::lock_guard<std::mutex> lock(g_CacheMutex);
                    inFlight = g_AnimActive.count(hWnd) != 0;
                }
                if (!inFlight && g_closeAnimation.load(std::memory_order_relaxed) &&
                    !GetPropW(hWnd, L"GenieRestoreActive") &&
                    MacGenieIsLiveAppFrameWindow(hWnd) && !MacGenieCloseBlocked(hWnd)) {
                    if (MacGenieStartClose(hWnd, WM_DESTROY)) {
                        MacGenieWaitCloseAnim(hWnd, 3500);
                        HRESULT hr = DwmSetWindowAttribute_Original(hWnd, dwAttribute,
                                                                    pvAttribute, cbAttribute);
                        if (IsWindow(hWnd)) {
                            RemovePropW(hWnd, L"GenieCloseAnimating");
                            MacGenieSetDwmTransitions(hWnd, TRUE);
                            std::lock_guard<std::mutex> lock(g_CacheMutex);
                            g_LaunchSeen.erase(hWnd);
                        }
                        return hr;
                    }
                }
            }
        }
    }
    return DwmSetWindowAttribute_Original(hWnd, dwAttribute, pvAttribute, cbAttribute);
}

// Custom-title-bar apps (Zed/GPUI, some Electron) minimize via ShowWindowAsync,
// SetWindowPlacement, or CloseWindow. Shared minimize kick-off for those paths (no
// unhide handling - that lives on the SC_MINIMIZE path only).
static void MacGenieTryMinimizeAnim(HWND hWnd) {
    if (MacGenieTryQueueMinimizeDuringRise(hWnd)) return;
    if (!IsWindowVisible(hWnd) || IsIconic(hWnd)) return;
    if (!MacGenieShouldAnimate(hWnd)) return;
    MacGenieSetDwmTransitions(hWnd, FALSE);
    StartMacGenieAnim(hWnd, FALSE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE));
}

BOOL WINAPI ShowWindowAsync_Hook(HWND hWnd, int nCmdShow) {
    if (nCmdShow == SW_HIDE) {
        // Async hide treated as a close: the hook can't hold the caller for the
        // whole genie, so the hide is performed by the render thread's teardown.
        if (MacGenieShouldTreatHideAsClose(hWnd) && !MacGenieCloseBlocked(hWnd) &&
            MacGenieStartClose(hWnd, MACGENIE_ASYNC_HIDE)) {
            return TRUE;
        }
        return ShowWindowAsync_Original(hWnd, nCmdShow);
    }
    MacGenieClearCloseHandled(hWnd);

    if (MacGenieIsMinimizeCmd(nCmdShow)) {
        MacGenieTryMinimizeAnim(hWnd);
        return ShowWindowAsync_Original(hWnd, nCmdShow);
    } else if (MacGenieIsRestoreCmd(nCmdShow) && IsIconic(hWnd)) {
        LONG_PTR restoreOrigEx = 0;
        BOOL restoreCloaked = TRUE;
        if (MacGenieRestorePrepare(hWnd, &restoreOrigEx, &restoreCloaked)) {
            BOOL res = ShowWindowAsync_Original(hWnd, nCmdShow);
            MacGenieRestoreCommit(hWnd, restoreOrigEx, restoreCloaked, TRUE);
            return res;
        }
    } else if (IsWindowVisible(hWnd) && !IsIconic(hWnd) &&
               ((nCmdShow == SW_MAXIMIZE && !IsZoomed(hWnd)) ||
                ((nCmdShow == SW_SHOWNORMAL || nCmdShow == SW_RESTORE) && IsZoomed(hWnd)))) {
        MacGenieMaxPrep maxPrep;
        if (MacGeniePrepareMaximize(hWnd, maxPrep)) {
            BOOL res = ShowWindowAsync_Original(hWnd, nCmdShow);
            MacGenieCommitMaximize(maxPrep);
            return res;
        }
    } else {
        LONG_PTR launchOrigEx;
        BOOL launchCloaked;
        if (MacGenieLaunchPrepare(hWnd, nCmdShow, &launchOrigEx, &launchCloaked)) {
            BOOL res = ShowWindowAsync_Original(hWnd, nCmdShow);
            MacGenieLaunchCommit(hWnd, launchOrigEx, launchCloaked);
            return res;
        }
    }
    return ShowWindowAsync_Original(hWnd, nCmdShow);
}

BOOL WINAPI SetWindowPlacement_Hook(HWND hWnd, const WINDOWPLACEMENT* lpwndpl) {
    if (lpwndpl && lpwndpl->showCmd == SW_HIDE &&
        !(lpwndpl->flags & WPF_ASYNCWINDOWPLACEMENT)) {
        bool animated = MacGenieAnimateBeforeNativeHide(hWnd);
        BOOL res = SetWindowPlacement_Original(hWnd, lpwndpl);
        MacGenieFinishNativeHide(hWnd, animated);
        return res;
    }
    if (lpwndpl && lpwndpl->showCmd != SW_HIDE && !MacGenieIsMinimizeCmd(lpwndpl->showCmd)) {
        MacGenieClearCloseHandled(hWnd);
    }
    if (lpwndpl && MacGenieIsMinimizeCmd(lpwndpl->showCmd)) {
        MacGenieTryMinimizeAnim(hWnd);
        return SetWindowPlacement_Original(hWnd, lpwndpl);
    } else if (lpwndpl && MacGenieIsRestoreCmd(lpwndpl->showCmd) && IsIconic(hWnd)) {
        LONG_PTR restoreOrigEx = 0;
        BOOL restoreCloaked = TRUE;
        if (MacGenieRestorePrepare(hWnd, &restoreOrigEx, &restoreCloaked)) {
            BOOL isAsync = (lpwndpl->flags & WPF_ASYNCWINDOWPLACEMENT) != 0 ||
                           (GetWindowThreadProcessId(hWnd, nullptr) != GetCurrentThreadId());
            BOOL res = SetWindowPlacement_Original(hWnd, lpwndpl);
            MacGenieRestoreCommit(hWnd, restoreOrigEx, restoreCloaked, isAsync);
            return res;
        }
    } else if (lpwndpl && IsWindowVisible(hWnd) && !IsIconic(hWnd) &&
               ((lpwndpl->showCmd == SW_MAXIMIZE && !IsZoomed(hWnd)) ||
                ((lpwndpl->showCmd == SW_SHOWNORMAL || lpwndpl->showCmd == SW_RESTORE) &&
                 IsZoomed(hWnd)))) {
        MacGenieMaxPrep maxPrep;
        if (MacGeniePrepareMaximize(hWnd, maxPrep)) {
            BOOL res = SetWindowPlacement_Original(hWnd, lpwndpl);
            MacGenieCommitMaximize(maxPrep);
            return res;
        }
    }
    if (MacGenieIsAppFrameHostProcess() && lpwndpl && !IsWindowVisible(hWnd) && !IsIconic(hWnd)) {
        LONG_PTR launchOrigEx;
        BOOL launchCloaked;
        if (MacGenieLaunchPrepare(hWnd, (int)lpwndpl->showCmd, &launchOrigEx, &launchCloaked)) {
            BOOL res = SetWindowPlacement_Original(hWnd, lpwndpl);
            MacGenieLaunchCommit(hWnd, launchOrigEx, launchCloaked);
            return res;
        }
    }
    return SetWindowPlacement_Original(hWnd, lpwndpl);
}

BOOL WINAPI CloseWindow_Hook(HWND hWnd) {
    MacGenieTryMinimizeAnim(hWnd);
    return CloseWindow_Original(hWnd);
}

// Store / UWP apps show their first window via SetWindowPos + SWP_SHOWWINDOW.
BOOL WINAPI SetWindowPos_Hook(HWND hWnd, HWND hWndInsertAfter, int X, int Y,
                              int cx, int cy, UINT uFlags) {
    if (uFlags & SWP_HIDEWINDOW) {
        if (!(uFlags & SWP_ASYNCWINDOWPOS)) {
            bool animated = MacGenieAnimateBeforeNativeHide(hWnd);
            BOOL res = SetWindowPos_Original(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
            MacGenieFinishNativeHide(hWnd, animated);
            return res;
        }
        if (MacGenieShouldTreatHideAsClose(hWnd) && !MacGenieCloseBlocked(hWnd) &&
            MacGenieStartClose(hWnd, MACGENIE_ASYNC_HIDE)) {
            return TRUE;
        }
    }
    if (uFlags & SWP_SHOWWINDOW) {
        MacGenieClearCloseHandled(hWnd);
        LONG_PTR launchOrigEx;
        BOOL launchCloaked;
        if (MacGenieLaunchPrepare(hWnd, SW_SHOW, &launchOrigEx, &launchCloaked)) {
            BOOL res = SetWindowPos_Original(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
            MacGenieLaunchCommit(hWnd, launchOrigEx, launchCloaked);
            return res;
        }
    }
    return SetWindowPos_Original(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
}

// Standard user32.dll restore entry points hooked only inside explorer.exe.
VOID WINAPI SwitchToThisWindow_Hook(HWND hWnd, BOOL fUnknown) {
    if (hWnd && IsIconic(hWnd)) {
        MacGenieClearCloseHandled(hWnd);
        LONG_PTR restoreOrigEx = 0;
        BOOL restoreCloaked = TRUE;
        if (MacGenieRestorePrepare(hWnd, &restoreOrigEx, &restoreCloaked)) {
            SwitchToThisWindow_Original(hWnd, fUnknown);
            MacGenieRestoreCommit(hWnd, restoreOrigEx, restoreCloaked, TRUE);
            return;
        }
    }
    SwitchToThisWindow_Original(hWnd, fUnknown);
}

BOOL WINAPI OpenIcon_Hook(HWND hWnd) {
    if (hWnd && IsIconic(hWnd)) {
        MacGenieClearCloseHandled(hWnd);
        LONG_PTR restoreOrigEx = 0;
        BOOL restoreCloaked = TRUE;
        if (MacGenieRestorePrepare(hWnd, &restoreOrigEx, &restoreCloaked)) {
            BOOL isCrossThread = (GetWindowThreadProcessId(hWnd, nullptr) != GetCurrentThreadId());
            BOOL res = OpenIcon_Original(hWnd);
            if (!res || (!isCrossThread && IsIconic(hWnd))) {
                RemovePropW(hWnd, L"GenieRestoreActive");
                MacGenieUndoRisingHide(hWnd, restoreOrigEx, restoreCloaked);
            } else {
                MacGenieRestoreCommit(hWnd, restoreOrigEx, restoreCloaked, isCrossThread);
            }
            return res;
        }
    }
    return OpenIcon_Original(hWnd);
}

// -------------------------------------------------------------------------
// App-launch animation (experimental)
// -------------------------------------------------------------------------
DWORD WINAPI MacGenieLaunchThread(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieLaunchData* ld = (MacGenieLaunchData*)lpParam;
    HWND hWnd = ld->hWnd;
    LONG_PTR originalExStyle = ld->originalExStyle;
    BOOL hiddenByCloak = ld->hiddenByCloak;
    delete ld;

    // Let the freshly-shown (still hidden) window paint; UWP apps stay DWM-cloaked
    // by the shell behind their splash for a while - wait (bounded) for that cloak
    // to lift. When we cloaked the window ourselves, our cloak reports as
    // DWM_CLOAKED_APP, so that bit is masked out here.
    UINT ownCloak = hiddenByCloak ? (UINT)DWM_CLOAKED_APP : 0;
    Sleep(MacGenieIsAppFrameHostProcess() ? 25 : 60);
    for (int i = 0; i < 40; ++i) {
        if (!IsWindow(hWnd) || g_unloading.load(std::memory_order_relaxed) ||
            MacGenieIsRisingCancelled(hWnd) || IsIconic(hWnd) || !IsWindowVisible(hWnd)) break;
        UINT cloaked = 0;
        if (FAILED(DwmGetWindowAttribute(hWnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) ||
            !(cloaked & ~ownCloak)) {
            break;
        }
        Sleep(50);
    }

    if (g_unloading.load(std::memory_order_relaxed) ||
        !IsWindow(hWnd) || IsIconic(hWnd) || !IsWindowVisible(hWnd) ||
        MacGenieIsRisingCancelled(hWnd)) {
        if (IsWindow(hWnd)) {
            RemovePropW(hWnd, L"GenieRisingAnim");
            RemovePropW(hWnd, L"GenieQueueMinimize");
            if (!MacGenieIsRisingCancelled(hWnd) || IsIconic(hWnd)) {
                RemovePropW(hWnd, L"GenieRisingLayered");
                MacGenieUndoRisingHide(hWnd, originalExStyle, hiddenByCloak);
            }
        }
        return 0;
    }

    // Rising genie; reveals the real window at teardown the same way it was hidden.
    // retryBlankCapture=TRUE lets slow-painting Win32/MMC windows finish their initial
    // paint instead of animating an unpainted blank surface.
    StartMacGenieAnim(hWnd, TRUE, originalExStyle, hiddenByCloak,
                      FALSE, FALSE, NULL, FALSE, WM_DESTROY, TRUE, TRUE);
    return 0;
}

// Async / cross-process restore worker (handles 3-finger swipe up and taskbar
// restores for third-party apps that restore via ShowWindowAsync /
// SetWindowPlacement or whose snapshot wasn't cached in the calling process).
DWORD WINAPI MacGenieRestoreThread(LPVOID lpParam) {
    MacGenieScopedDpiAwareness dpiScope;
    MacGenieRestoreData* rd = (MacGenieRestoreData*)lpParam;
    HWND hWnd = rd->hWnd;
    LONG_PTR originalExStyle = rd->originalExStyle;
    BOOL hiddenByCloak = rd->hiddenByCloak;
    BOOL isAsync = rd->isAsync;
    delete rd;

    auto AbortRestore = [&]() {
        if (IsWindow(hWnd)) {
            RemovePropW(hWnd, L"GenieRestoreActive");
            RemovePropW(hWnd, L"GenieRisingAnim");
            RemovePropW(hWnd, L"GenieQueueMinimize");
            if (!MacGenieIsRisingCancelled(hWnd) || IsIconic(hWnd)) {
                RemovePropW(hWnd, L"GenieRisingLayered");
                MacGenieUndoRisingHide(hWnd, originalExStyle, hiddenByCloak);
            }
        }
    };

    // 1. Sequential Down -> Up: if a Falling minimize animation is still in flight for
    //    this window, let it complete 100% smoothly while hWnd stays invisibly hidden,
    //    then immediately play the Rising restore animation right after!
    for (int i = 0; i < 200 && !g_unloading.load(std::memory_order_relaxed); ++i) {
        if (!IsWindow(hWnd) || MacGenieIsRisingCancelled(hWnd)) break;
        bool fallingBusy = MacGenieHasActiveGhostFor(hWnd, false);
        if (!fallingBusy) {
            std::lock_guard<std::mutex> lock(g_CacheMutex);
            fallingBusy = (g_AnimActive.count(hWnd) != 0);
        }
        if (!fallingBusy) break;
        Sleep(10);
    }

    // 2. Wait for an async restore to leave the minimized state and acquire a valid
    //    on-screen rectangle (not parked at -32000, -32000). Stop waiting early if
    //    a minimize was already queued while we waited.
    if (isAsync) {
        for (int i = 0; i < 50 && !g_unloading.load(std::memory_order_relaxed); ++i) {
            if (!IsWindow(hWnd) || MacGenieIsRisingCancelled(hWnd)) break;
            if (GetPropW(hWnd, L"GenieQueueMinimize") != nullptr && IsIconic(hWnd)) break;
            if (!IsIconic(hWnd)) {
                RECT r;
                if (GetWindowRect(hWnd, &r) &&
                    r.left > -20000 && r.top > -20000 &&
                    (r.right - r.left) >= 40 && (r.bottom - r.top) >= 40) {
                    break;
                }
            }
            Sleep(10);
        }
    }

    if (g_unloading.load(std::memory_order_relaxed) || MacGenieIsRisingCancelled(hWnd) ||
        !IsWindow(hWnd) || (!IsWindowVisible(hWnd) && !IsIconic(hWnd))) {
        AbortRestore();
        return 0;
    }

    bool cached = MacGenieHasCachedSnapshot(hWnd);
    // If user swiped down super fast before we even captured a frame, we can still play
    // the full Rising -> chained Falling sequence as long as a cached snapshot exists!
    if (IsIconic(hWnd) && !cached) {
        AbortRestore();
        return 0;
    }

    // If this process didn't cache the minimize snapshot (cross-process restore
    // of a third-party app), give the app's GPU compositor a brief moment to
    // paint its restored frame before PrintWindow captures it.
    if (!cached && !IsIconic(hWnd) && !g_unloading.load(std::memory_order_relaxed)) {
        for (int w = 0; w < 9; ++w) {
            if (MacGenieIsRisingCancelled(hWnd) || !IsWindow(hWnd) || IsIconic(hWnd)) break;
            Sleep(5);
        }
    }

    if (g_unloading.load(std::memory_order_relaxed) || MacGenieIsRisingCancelled(hWnd) ||
        !IsWindow(hWnd) || (!IsWindowVisible(hWnd) && !IsIconic(hWnd)) ||
        (IsIconic(hWnd) && !MacGenieHasCachedSnapshot(hWnd))) {
        AbortRestore();
        return 0;
    }

    if (!StartMacGenieAnim(hWnd, TRUE, originalExStyle, hiddenByCloak,
                           FALSE, FALSE, NULL, FALSE, WM_DESTROY, !cached)) {
        if (IsWindow(hWnd)) {
            RemovePropW(hWnd, L"GenieRestoreActive");
            RemovePropW(hWnd, L"GenieRisingAnim");
            RemovePropW(hWnd, L"GenieQueueMinimize");
            RemovePropW(hWnd, L"GenieRisingLayered");
        }
    }
    return 0;
}


// Delegation helpers used by explorer.exe (which shares NtUserShowWindow and SetWindowPos hooks)
bool HandleShowWindow(HWND hWnd, int nCmdShow, BOOL(WINAPI* orig)(HWND, int), BOOL& outRes) {
    if (!orig || !hWnd || GetPropW(hWnd, L"MacGenieGhost")) return false;
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed) || g_unloading.load(std::memory_order_relaxed)) {
        return false;
    }
    if (!ShowWindow_Original) ShowWindow_Original = orig;
    outRes = MacGenie::ShowWindow_Hook(hWnd, nCmdShow);
    return true;
}

bool HandleSetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy,
                        UINT uFlags, BOOL(WINAPI* orig)(HWND, HWND, int, int, int, int, UINT),
                        BOOL& outRes) {
    if (!orig || !hWnd || GetPropW(hWnd, L"MacGenieGhost")) return false;
    EnsureSettingsFresh();
    if (!g_enabled.load(std::memory_order_relaxed) || g_unloading.load(std::memory_order_relaxed)) {
        return false;
    }
    if (!SetWindowPos_Original) SetWindowPos_Original = orig;
    outRes = MacGenie::SetWindowPos_Hook(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
    return true;
}

void Init(bool isExplorer, bool isAppFrameHost) {
    EnsureSettingsFresh();
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
                                   __uuidof(ID2D1Factory),
                                   reinterpret_cast<void**>(&g_d2dFactory));
    if (FAILED(hr)) g_d2dFactory = nullptr;

    WindhawkUtils::SetFunctionHook(DefWindowProcW, DefWindowProcW_Hook,
                                   &DefWindowProcW_Original);
    WindhawkUtils::SetFunctionHook(DefFrameProcW, DefFrameProcW_Hook,
                                   &DefFrameProcW_Original);
    WindhawkUtils::SetFunctionHook(DestroyWindow, DestroyWindow_Hook,
                                   &DestroyWindow_Original);
    WindhawkUtils::SetFunctionHook(ShowWindowAsync, ShowWindowAsync_Hook,
                                   &ShowWindowAsync_Original);
    WindhawkUtils::SetFunctionHook(SetWindowPlacement, SetWindowPlacement_Hook,
                                   &SetWindowPlacement_Original);
    WindhawkUtils::SetFunctionHook(CloseWindow, CloseWindow_Hook,
                                   &CloseWindow_Original);

    if (!isExplorer) {
        // explorer.exe already hooks NtUserShowWindow and SetWindowPos in 08_explorer_hooks_and_overlays.hpp
        // and forwards to HandleShowWindow / HandleSetWindowPos.
        WindhawkUtils::SetFunctionHook(ShowWindow, ShowWindow_Hook,
                                       &ShowWindow_Original);
        WindhawkUtils::SetFunctionHook(SetWindowPos, SetWindowPos_Hook,
                                       &SetWindowPos_Original);
    }

    if (isAppFrameHost) {
        WindhawkUtils::SetFunctionHook(DispatchMessageW, DispatchMessageW_Hook,
                                       &DispatchMessageW_Original);
        WindhawkUtils::SetFunctionHook(DwmSetWindowAttribute, DwmSetWindowAttribute_Hook,
                                       &DwmSetWindowAttribute_Original);
    }
    if (isExplorer) {
        WindhawkUtils::SetFunctionHook(OpenIcon, OpenIcon_Hook,
                                       &OpenIcon_Original);
        if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
            if (auto pSwitch = (SwitchToThisWindow_t)GetProcAddress(hUser32, "SwitchToThisWindow")) {
                WindhawkUtils::SetFunctionHook(pSwitch, SwitchToThisWindow_Hook,
                                               &SwitchToThisWindow_Original);
            }
        }
    }
}


enum class PreviewKind { Open, Close, Minimize, Restore, Maximize, Unmaximize };

static bool MacGenieRenderPreviewCard(int w, int h, float dpiScale, PCWSTR heading,
                                      Gdiplus::Color heroA, Gdiplus::Color heroB,
                                      HBITMAP& outBmp, void*& outBits) {
    outBmp = NULL;
    outBits = nullptr;
    HDC hScreenDC = GetDC(NULL);
    if (!hScreenDC) return false;
    BITMAPINFO bmi = {{0}};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HBITMAP hBmp = CreateDIBSection(hScreenDC, &bmi, DIB_RGB_COLORS, &outBits, NULL, 0);
    ReleaseDC(NULL, hScreenDC);
    if (!hBmp || !outBits) {
        if (hBmp) DeleteObject(hBmp);
        outBits = nullptr;
        return false;
    }
    memset(outBits, 0, (size_t)w * h * 4);

    if (EnsureGdiplus()) {
        namespace gp = Gdiplus;
        gp::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)outBits);
        gp::Graphics g(&bmp);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);

        auto addRR = [](gp::GraphicsPath& path, float rx, float ry, float rw, float rh, float rad) {
            float d = std::min(rad * 2.0f, std::min(rw, rh));
            path.AddArc(rx, ry, d, d, 180.0f, 90.0f);
            path.AddArc(rx + rw - d, ry, d, d, 270.0f, 90.0f);
            path.AddArc(rx + rw - d, ry + rh - d, d, d, 0.0f, 90.0f);
            path.AddArc(rx, ry + rh - d, d, d, 90.0f, 90.0f);
            path.CloseFigure();
        };

        const float rad = 14.0f * dpiScale;
        gp::GraphicsPath winPath;
        addRR(winPath, 1.0f, 1.0f, (float)w - 2.0f, (float)h - 2.0f, rad);

        gp::LinearGradientBrush bodyBr(gp::PointF(0.0f, 0.0f), gp::PointF((gp::REAL)w, (gp::REAL)h),
                                       gp::Color(246, 30, 34, 48), gp::Color(246, 17, 20, 30));
        g.FillPath(&bodyBr, &winPath);

        g.SetClip(&winPath);
        gp::GraphicsPath auroraP;
        auroraP.AddEllipse((float)w * 0.35f, -(float)h * 0.25f, (float)w * 0.90f, (float)h * 0.90f);
        gp::PathGradientBrush auroraBr(&auroraP);
        auroraBr.SetCenterColor(gp::Color(115, heroA.GetR(), heroA.GetG(), heroA.GetB()));
        int cnt1 = 1;
        gp::Color sur1(0, heroA.GetR(), heroA.GetG(), heroA.GetB());
        auroraBr.SetSurroundColors(&sur1, &cnt1);
        g.FillPath(&auroraBr, &auroraP);

        float tbH = 38.0f * dpiScale;
        gp::SolidBrush tbBr(gp::Color(150, 42, 46, 62));
        g.FillRectangle(&tbBr, 0.0f, 0.0f, (gp::REAL)w, tbH);
        gp::Pen sepPen(gp::Color(48, 255, 255, 255), 1.0f);
        g.DrawLine(&sepPen, 0.0f, tbH, (gp::REAL)w, tbH);

        float dotD = 11.5f * dpiScale;
        float dotY = (tbH - dotD) * 0.5f;
        gp::Color dots[3] = { gp::Color(255, 255, 95, 87), gp::Color(255, 254, 188, 46), gp::Color(255, 40, 200, 64) };
        for (int i = 0; i < 3; ++i) {
            gp::SolidBrush db(dots[i]);
            g.FillEllipse(&db, 16.0f * dpiScale + i * 20.0f * dpiScale, dotY, dotD, dotD);
        }

        float sideW = std::clamp((float)w * 0.24f, 108.0f * dpiScale, 196.0f * dpiScale);
        gp::SolidBrush sideBr(gp::Color(92, 14, 16, 24));
        g.FillRectangle(&sideBr, 0.0f, tbH, sideW, (gp::REAL)h - tbH);
        g.DrawLine(&sepPen, sideW, tbH, sideW, (gp::REAL)h);

        for (int i = 0; i < 4; ++i) {
            gp::GraphicsPath sp;
            float sy = tbH + (18.0f + i * 32.0f) * dpiScale;
            if (sy + 20.0f * dpiScale > (float)h - 14.0f * dpiScale) break;
            addRR(sp, 14.0f * dpiScale, sy, sideW - 28.0f * dpiScale, 20.0f * dpiScale, 6.0f * dpiScale);
            gp::SolidBrush sb(i == 0 ? gp::Color(195, 10, 132, 255) : gp::Color(36, 255, 255, 255));
            g.FillPath(&sb, &sp);
        }

        float mainX = sideW + 18.0f * dpiScale;
        float mainW = (float)w - mainX - 18.0f * dpiScale;
        float heroY = tbH + 18.0f * dpiScale;
        float heroH = std::clamp((float)h * 0.30f, 82.0f * dpiScale, 148.0f * dpiScale);
        gp::GraphicsPath heroP;
        addRR(heroP, mainX, heroY, mainW, heroH, 11.0f * dpiScale);
        gp::LinearGradientBrush heroBr(gp::PointF(mainX, heroY), gp::PointF(mainX + mainW, heroY + heroH),
                                       heroA, heroB);
        g.FillPath(&heroBr, &heroP);

        gp::FontFamily fam(L"Segoe UI");
        gp::Font fTitle(&fam, 15.0f * dpiScale, gp::FontStyleBold, gp::UnitPixel);
        gp::Font fSub(&fam, 11.0f * dpiScale, gp::FontStyleRegular, gp::UnitPixel);
        gp::Font fBar(&fam, 11.5f * dpiScale, gp::FontStyleBold, gp::UnitPixel);
        gp::SolidBrush whiteBr(gp::Color(250, 255, 255, 255));
        gp::SolidBrush subBr(gp::Color(210, 238, 242, 255));
        gp::StringFormat sfCenter;
        sfCenter.SetAlignment(gp::StringAlignmentCenter);
        sfCenter.SetLineAlignment(gp::StringAlignmentCenter);
        g.DrawString(L"Animation Preview", -1, &fBar, gp::RectF(0, 0, (gp::REAL)w, tbH), &sfCenter, &subBr);

        gp::StringFormat sfLeft;
        sfLeft.SetAlignment(gp::StringAlignmentNear);
        sfLeft.SetLineAlignment(gp::StringAlignmentNear);
        g.DrawString(heading, -1, &fTitle,
                     gp::PointF(mainX + 16.0f * dpiScale, heroY + 20.0f * dpiScale), &sfLeft, &whiteBr);
        g.DrawString(L"Live GPU preview — tweak speed & intensity anytime", -1, &fSub,
                     gp::PointF(mainX + 16.0f * dpiScale, heroY + 46.0f * dpiScale), &sfLeft, &subBr);

        float cardY = heroY + heroH + 14.0f * dpiScale;
        float cardH = (float)h - cardY - 18.0f * dpiScale;
        if (cardH > 32.0f * dpiScale) {
            float cardGap = 12.0f * dpiScale;
            float cardW = (mainW - cardGap) * 0.5f;
            gp::SolidBrush cardBr(gp::Color(52, 255, 255, 255));
            for (int ci = 0; ci < 2; ++ci) {
                gp::GraphicsPath cp;
                float cx0 = mainX + ci * (cardW + cardGap);
                addRR(cp, cx0, cardY, cardW, cardH, 10.0f * dpiScale);
                g.FillPath(&cardBr, &cp);
                gp::SolidBrush lineBr(gp::Color(120, 255, 255, 255));
                gp::SolidBrush lineDim(gp::Color(58, 255, 255, 255));
                gp::GraphicsPath l1, l2;
                addRR(l1, cx0 + 12.0f * dpiScale, cardY + 18.0f * dpiScale, cardW * 0.62f, 8.0f * dpiScale, 4.0f * dpiScale);
                addRR(l2, cx0 + 12.0f * dpiScale, cardY + 36.0f * dpiScale, cardW * 0.78f, 7.0f * dpiScale, 3.5f * dpiScale);
                g.FillPath(&lineBr, &l1);
                g.FillPath(&lineDim, &l2);
            }
        }

        g.ResetClip();
        gp::Pen rimPen(gp::Color(115, 255, 255, 255), 1.4f * dpiScale);
        g.DrawPath(&rimPen, &winPath);
    }

    outBmp = hBmp;
    return true;
}

// Spawns a synthetic macOS glass preview card and runs the active Open, Close,
// Minimize, or Maximize animation immediately (used by Dock Settings Play buttons).
bool PlayPreview(PreviewKind kind, HWND ownerHwnd) {
    if (g_unloading.load(std::memory_order_relaxed)) return false;
    EnsureSettingsFresh();
    if (!g_d2dFactory) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
                          __uuidof(ID2D1Factory),
                          reinterpret_cast<void**>(&g_d2dFactory));
    }

    HMONITOR hMon = ownerHwnd ? MonitorFromWindow(ownerHwnd, MONITOR_DEFAULTTONEAREST)
                              : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof(mi) };
    if (!GetMonitorInfoW(hMon, &mi)) return false;
    const float dpiScale = MacGenieGetMonitorDpi(hMon) / 96.0f;

    const int w = std::max(280, (int)roundf(440.0f * dpiScale));
    const int h = std::max(180, (int)roundf(286.0f * dpiScale));

    RECT ownerRc{};
    int cx = (mi.rcWork.left + mi.rcWork.right) / 2;
    int cy = (mi.rcWork.top + mi.rcWork.bottom) / 2;
    if (ownerHwnd && IsWindow(ownerHwnd) && GetWindowRect(ownerHwnd, &ownerRc)) {
        cx = (ownerRc.left + ownerRc.right) / 2;
        cy = (ownerRc.top + ownerRc.bottom) / 2;
    }
    int left = std::clamp(cx - w / 2, (int)mi.rcWork.left + 16, std::max((int)mi.rcWork.left + 16, (int)mi.rcWork.right - w - 16));
    int top  = std::clamp(cy - h / 2, (int)mi.rcWork.top + 16, std::max((int)mi.rcWork.top + 16, (int)mi.rcWork.bottom - h - 16));

    if (kind == PreviewKind::Maximize || kind == PreviewKind::Unmaximize) {
        const bool isUnmaxPrev = (kind == PreviewKind::Unmaximize);
        HBITMAP smallBmp = NULL, bigBmp = NULL;
        void* smallBits = nullptr;
        void* bigBits = nullptr;
        int workW = std::max(320, (int)(mi.rcWork.right - mi.rcWork.left));
        int workH = std::max(240, (int)(mi.rcWork.bottom - mi.rcWork.top));
        int maxW = std::max(w + 80, (int)roundf((float)workW * 0.84f));
        int maxH = std::max(h + 60, (int)roundf((float)workH * 0.82f));
        int maxL = (int)mi.rcWork.left + (workW - maxW) / 2;
        int maxT = (int)mi.rcWork.top + (workH - maxH) / 2;

        PCWSTR maxTitle = isUnmaxPrev ? L"Unmaximize Effect" : L"Maximize Effect";
        Gdiplus::Color cA = isUnmaxPrev ? Gdiplus::Color(235, 118, 88, 255) : Gdiplus::Color(235, 72, 118, 255);
        Gdiplus::Color cB = isUnmaxPrev ? Gdiplus::Color(235, 42, 186, 224) : Gdiplus::Color(235, 32, 198, 218);
        if (!MacGenieRenderPreviewCard(w, h, dpiScale, maxTitle, cA, cB, smallBmp, smallBits)) {
            return false;
        }
        if (!MacGenieRenderPreviewCard(maxW, maxH, dpiScale, maxTitle, cA, cB, bigBmp, bigBits)) {
            DeleteObject(smallBmp);
            return false;
        }

        HBITMAP fromBmp = isUnmaxPrev ? bigBmp : smallBmp;
        void* fromBits  = isUnmaxPrev ? bigBits : smallBits;
        HBITMAP toBmp   = isUnmaxPrev ? smallBmp : bigBmp;
        void* toBits    = isUnmaxPrev ? smallBits : bigBits;
        MacGenieMaxData* md = new MacGenieMaxData();
        md->hRealWnd = NULL;
        md->fromRect = isUnmaxPrev ? RECT{ maxL, maxT, maxL + maxW, maxT + maxH } : RECT{ left, top, left + w, top + h };
        md->toRect   = isUnmaxPrev ? RECT{ left, top, left + w, top + h } : RECT{ maxL, maxT, maxL + maxW, maxT + maxH };
        md->hMon = hMon;
        md->fromBmp = fromBmp;
        md->fromBits = fromBits;
        md->fromW = isUnmaxPrev ? maxW : w;
        md->fromH = isUnmaxPrev ? maxH : h;
        md->preToBmp = toBmp;
        md->preToBits = toBits;
        md->preToW = isUnmaxPrev ? w : maxW;
        md->preToH = isUnmaxPrev ? h : maxH;
        md->durationMs = g_maxDurationMs.load(std::memory_order_relaxed);
        md->style = MacGenieResolveMaximizeStyle(
            isUnmaxPrev,
            g_maxStyle.load(std::memory_order_relaxed),
            g_unmaxStyle.load(std::memory_order_relaxed));
        md->isTopmost = TRUE;

        if (!MacGenieSpawnWorker(MacGenieAnimThreadMaximize, md)) {
            DeleteObject(fromBmp);
            DeleteObject(toBmp);
            delete md;
            return false;
        }
        return true;
    }

    const bool isClose = (kind == PreviewKind::Close);
    const bool isMinimize = (kind == PreviewKind::Minimize);
    const bool isRestore = (kind == PreviewKind::Restore);
    PCWSTR titleText = isMinimize  ? L"Minimize Effect"
                       : isRestore ? L"Reopen Effect"
                       : isClose   ? L"Window Close Effect"
                                   : L"Window Open Effect";
    Gdiplus::Color cA = isMinimize  ? Gdiplus::Color(235, 34, 196, 148)
                        : isRestore ? Gdiplus::Color(235, 36, 184, 220)
                        : isClose   ? Gdiplus::Color(235, 242, 86, 62)
                                    : Gdiplus::Color(235, 48, 138, 255);
    Gdiplus::Color cB = isMinimize  ? Gdiplus::Color(235, 26, 132, 224)
                        : isRestore ? Gdiplus::Color(235, 86, 112, 244)
                        : isClose   ? Gdiplus::Color(235, 168, 42, 138)
                                    : Gdiplus::Color(235, 116, 78, 242);

    HBITMAP hBmp = NULL;
    void* pBits = nullptr;
    if (!MacGenieRenderPreviewCard(w, h, dpiScale, titleText, cA, cB, hBmp, pBits)) return false;

    const int activeLaunchStyle = (kind == PreviewKind::Open)
        ? MacGenieResolveLaunchStyle(g_launchStyle.load(std::memory_order_relaxed))
        : MACGENIE_LAUNCH_MATCH;
    const int activeCloseStyle = isClose
        ? MacGenieResolveCloseStyle(g_closeStyle.load(std::memory_order_relaxed))
        : MACGENIE_CLOSE_MATCH;

    MacGenieAnimData* data = new MacGenieAnimData();
    data->hRealWnd = NULL;
    data->hBitmap = hBmp;
    data->pBits = pBits;
    data->targetRect = { left, top, left + w, top + h };
    data->hMon = hMon;
    data->width = w;
    data->height = h;
    data->targetDockX = (mi.rcMonitor.left + mi.rcMonitor.right) / 2;
    data->targetDockY = mi.rcMonitor.bottom - (int)roundf(34.0f * dpiScale);
    data->hasTargetDockY = TRUE;
    data->isRising = (kind == PreviewKind::Open || isRestore) ? TRUE : FALSE;
    data->originalExStyle = 0;
    data->hiddenByCloak = FALSE;
    data->hFirstFrameShown = NULL;
    data->durationMs = (isMinimize || isRestore) ? g_durationMs.load(std::memory_order_relaxed)
                       : isClose                 ? g_closeDurationMs.load(std::memory_order_relaxed)
                                                 : g_launchDurationMs.load(std::memory_order_relaxed);
    data->requestedUnhide = FALSE;
    data->hNextApp = NULL;
    data->unhideDurationMs = 0;
    data->deferredMinimize = FALSE;
    data->isClosing = isClose ? TRUE : FALSE;
    data->closeMsg = WM_DESTROY;
    data->hBlocker = NULL;
    data->isTopmost = TRUE;
    data->isLaunch = (kind == PreviewKind::Open) ? TRUE : FALSE;
    data->effectStyle = isClose ? activeCloseStyle : activeLaunchStyle;
    data->resolvedEngine = MacGenieResolveMinimizeEngine(
        isRestore,
        g_engine.load(std::memory_order_relaxed),
        g_restoreStyle.load(std::memory_order_relaxed));
    data->cornerRadius = 10.0f * dpiScale;

    LPTHREAD_START_ROUTINE renderProc = nullptr;
    if (isClose) {
        if (activeCloseStyle == MACGENIE_CLOSE_SNAP) renderProc = MacGenieAnimThreadCloseSnap;
        else if (activeCloseStyle == MACGENIE_CLOSE_FIRE) renderProc = MacGenieAnimThreadCloseFire;
        else if (activeCloseStyle == MACGENIE_CLOSE_GLITCH) renderProc = MacGenieAnimThreadGlitch;
        else if (activeCloseStyle == MACGENIE_CLOSE_MELT) renderProc = MacGenieAnimThreadCloseMelt;
        else if (activeCloseStyle == MACGENIE_CLOSE_ORIGAMI) renderProc = MacGenieAnimThreadCloseOrigami;
        else if (activeCloseStyle == MACGENIE_CLOSE_RIPPLE || activeCloseStyle == MACGENIE_CLOSE_BLINDS ||
                 activeCloseStyle == MACGENIE_CLOSE_SCANLINE || activeCloseStyle == MACGENIE_CLOSE_WHIRLPOOL ||
                 activeCloseStyle == MACGENIE_CLOSE_MATRIX || activeCloseStyle == MACGENIE_CLOSE_TERMINAL ||
                 activeCloseStyle == MACGENIE_CLOSE_ANIME || activeCloseStyle == MACGENIE_CLOSE_SPIDERVERSE ||
                 activeCloseStyle == MACGENIE_CLOSE_RIFT || activeCloseStyle == MACGENIE_CLOSE_PIXEL_ART ||
                 activeCloseStyle == MACGENIE_CLOSE_SHATTERED_GLASS ||
                 activeCloseStyle == MACGENIE_CLOSE_POLTERGEIST || activeCloseStyle == MACGENIE_CLOSE_PHANTOM ||
                 activeCloseStyle == MACGENIE_CLOSE_MALWARE || activeCloseStyle == MACGENIE_CLOSE_CRUMPLE) {
            renderProc = MacGenieAnimThreadFxPack;
        } else if (activeCloseStyle == MACGENIE_CLOSE_SUCTION || activeCloseStyle == MACGENIE_CLOSE_MAGIC_LAMP ||
                   activeCloseStyle == MACGENIE_CLOSE_ACCORDION || activeCloseStyle == MACGENIE_CLOSE_CARD_TUCK ||
                   activeCloseStyle == MACGENIE_CLOSE_LIQUID_DROP || activeCloseStyle == MACGENIE_CLOSE_TAPER) {
            renderProc = MacGenieAnimThreadMotionPack;
        } else if (activeCloseStyle == MACGENIE_CLOSE_POP || activeCloseStyle == MACGENIE_CLOSE_TV ||
                   activeCloseStyle == MACGENIE_CLOSE_VORTEX) {
            renderProc = MacGenieAnimThreadClosePopTv;
        } else if (activeCloseStyle == MACGENIE_CLOSE_SHATTER) {
            renderProc = MacGenieAnimThreadCloseShatter;
        }
    } else if (kind == PreviewKind::Open && activeLaunchStyle != MACGENIE_LAUNCH_MATCH) {
        if (activeLaunchStyle == MACGENIE_LAUNCH_GLITCH) renderProc = MacGenieAnimThreadGlitch;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_FIRE) renderProc = MacGenieAnimThreadOpenFire;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_MELT) renderProc = MacGenieAnimThreadCloseMelt;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_ORIGAMI) renderProc = MacGenieAnimThreadCloseOrigami;
        else if (activeLaunchStyle == MACGENIE_LAUNCH_RIPPLE || activeLaunchStyle == MACGENIE_LAUNCH_BLINDS ||
                 activeLaunchStyle == MACGENIE_LAUNCH_SCANLINE || activeLaunchStyle == MACGENIE_LAUNCH_WHIRLPOOL ||
                 activeLaunchStyle == MACGENIE_LAUNCH_MATRIX || activeLaunchStyle == MACGENIE_LAUNCH_TERMINAL ||
                 activeLaunchStyle == MACGENIE_LAUNCH_ANIME || activeLaunchStyle == MACGENIE_LAUNCH_SPIDERVERSE ||
                 activeLaunchStyle == MACGENIE_LAUNCH_RIFT || activeLaunchStyle == MACGENIE_LAUNCH_PIXEL_ART ||
                 activeLaunchStyle == MACGENIE_LAUNCH_POLTERGEIST || activeLaunchStyle == MACGENIE_LAUNCH_PHANTOM ||
                 activeLaunchStyle == MACGENIE_LAUNCH_MALWARE || activeLaunchStyle == MACGENIE_LAUNCH_CRUMPLE) {
            renderProc = MacGenieAnimThreadFxPack;
        } else if (activeLaunchStyle == MACGENIE_LAUNCH_SUCTION || activeLaunchStyle == MACGENIE_LAUNCH_MAGIC_LAMP ||
                   activeLaunchStyle == MACGENIE_LAUNCH_ACCORDION || activeLaunchStyle == MACGENIE_LAUNCH_CARD_TUCK ||
                   activeLaunchStyle == MACGENIE_LAUNCH_LIQUID_DROP || activeLaunchStyle == MACGENIE_LAUNCH_TAPER) {
            renderProc = MacGenieAnimThreadMotionPack;
        } else renderProc = MacGenieAnimThreadLaunchFx;
    }
    if (!renderProc) {
        const int engine = data->resolvedEngine;
        renderProc =
            (engine == MACGENIE_ENGINE_CLASSIC)  ? MacGenieAnimThreadClassic :
            (engine == MACGENIE_ENGINE_SCALE)    ? MacGenieAnimThreadScale :
            (engine >= MACGENIE_ENGINE_SUCTION)  ? MacGenieAnimThreadMotionPack :
                                                   MacGenieAnimThread;
    }
    if (!MacGenieSpawnWorker(renderProc, data)) {
        DeleteObject(hBmp);
        delete data;
        return false;
    }
    return true;
}

void BeforeUninit() {
    std::lock_guard<std::mutex> lock(g_WorkerThreadsMutex);
    g_unloading.store(true, std::memory_order_relaxed);
}

void Uninit() {
    {
        std::lock_guard<std::mutex> lock(g_WorkerThreadsMutex);
        g_unloading.store(true, std::memory_order_relaxed);
    }
    {
        std::unordered_map<DWORD, HHOOK> hooks;
        {
            std::lock_guard<std::mutex> lock(g_AppFrameHookMutex);
            hooks.swap(g_AppFrameCallWndHooks);
        }
        for (auto& pair : hooks) {
            if (pair.second) UnhookWindowsHookEx(pair.second);
        }
    }
    std::vector<HANDLE> threads;
    {
        std::lock_guard<std::mutex> lock(g_WorkerThreadsMutex);
        threads.swap(g_WorkerThreads);
    }
    for (HANDLE h : threads) {
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    }
    if (g_d2dFactory) {
        g_d2dFactory->Release();
        g_d2dFactory = nullptr;
    }
    std::lock_guard<std::mutex> lock(g_CacheMutex);
    for (auto& pair : g_SnapshotCache) {
        DeleteObject(pair.second.hBmp);
    }
    g_SnapshotCache.clear();
    g_IconPositions.clear();
    g_ProcessIconPositions.clear();
    g_UiaButtonCache.clear();
    g_LaunchSeen.clear();
}

}  // namespace MacGenie
// >>> MODULE_HEADER_BEGIN
// Module:  src/11_settings_ui_core.hpp
// Purpose: namespace SettingsUI — Theme/accent palettes, category & control schema, presets, search, Undo, and widget state.
// <<< MODULE_HEADER_END
