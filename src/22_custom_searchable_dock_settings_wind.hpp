// =============================================================================
// CUSTOM SEARCHABLE DOCK SETTINGS WINDOW (Dedicated UI Thread)
// =============================================================================

// >>> MODULE_HEADER_BEGIN
// Module:  src/08b_dock_stack_popup.hpp
// Purpose: Native top-level frosted-glass floating Dock Stack popup (Grid / List / Fan / Auto views, smooth scrolling, subfolder drill-down, multi-folder & app mixed stacks, Dual Icon Pack & Squircle sync, per-item custom icons).
// <<< MODULE_HEADER_END

// Scoped 1ms multimedia timer fallback: on Windows 11 DWM, popup & Spotlight animations are paced directly
// by hardware DwmFlush() VSync, so we avoid raising the system-wide OS timer interrupt to 1ms unless DWM is disabled.
inline void SetPopupHighResTimer(bool enable, bool& stateFlag) {
    if (stateFlag == enable) return;
    if (enable) {
        BOOL dwmOn = FALSE;
        if (SUCCEEDED(DwmIsCompositionEnabled(&dwmOn)) && dwmOn) return;
    }
    using FnPeriod = UINT(WINAPI*)(UINT);
    static HMODULE hWinmm = []() -> HMODULE {
        HMODULE h = GetModuleHandleW(L"winmm.dll");
        return h ? h : LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }();
    static FnPeriod fnBegin = hWinmm ? (FnPeriod)GetProcAddress(hWinmm, "timeBeginPeriod") : nullptr;
    static FnPeriod fnEnd = hWinmm ? (FnPeriod)GetProcAddress(hWinmm, "timeEndPeriod") : nullptr;
    if (enable) {
        if (fnBegin) fnBegin(1);
        stateFlag = true;
    } else {
        if (fnEnd) fnEnd(1);
        stateFlag = false;
    }
}

// Thread-safe cached Gdiplus::FontFamily so 60fps morph/open frames never re-probe fonts every tick!
inline Gdiplus::FontFamily* GetCachedUiFontFamily(bool clearCache) {
    static std::mutex s_mu;
    static std::wstring s_choice;
    static uint64_t s_gen = 0;
    static std::unique_ptr<Gdiplus::FontFamily> s_fam;
    std::lock_guard lk(s_mu);
    if (clearCache) {
        s_fam.reset();
        s_choice.clear();
        s_gen = 0;
        return nullptr;
    }
    uint64_t g = g_fontStoreGen.load(std::memory_order_relaxed);
    if (!s_fam || s_choice != g_settings.fontUi || s_gen != g) {
        s_fam = MakeGdiplusFontFamily(g_settings.fontUi);
        s_choice = g_settings.fontUi;
        s_gen = g;
    }
    return s_fam.get();
}

inline Gdiplus::FontFamily* GetCachedUiSemiboldFamily(bool clearCache) {
    static std::mutex s_mu;
    static std::wstring s_choice;
    static uint64_t s_gen = 0;
    static std::unique_ptr<Gdiplus::FontFamily> s_fam;
    std::lock_guard lk(s_mu);
    if (clearCache) {
        s_fam.reset();
        s_choice.clear();
        s_gen = 0;
        return nullptr;
    }
    uint64_t g = g_fontStoreGen.load(std::memory_order_relaxed);
    if (!s_fam || s_choice != g_settings.fontUi || s_gen != g) {
        if (g_settings.fontUi.empty() || g_settings.fontUi == L"system") {
            auto sb = std::make_unique<Gdiplus::FontFamily>(L"Segoe UI Semibold");
            if (sb->IsAvailable()) s_fam = std::move(sb);
            else s_fam = MakeGdiplusFontFamily(g_settings.fontUi);
        } else {
            s_fam = MakeGdiplusFontFamily(g_settings.fontUi);
        }
        s_choice = g_settings.fontUi;
        s_gen = g;
    }
    return s_fam.get();
}

inline Gdiplus::FontFamily* GetCachedSpotlightFontFamily(bool clearCache) {
    static std::mutex s_mu;
    static std::wstring s_choice;
    static uint64_t s_gen = 0;
    static std::unique_ptr<Gdiplus::FontFamily> s_fam;
    std::lock_guard lk(s_mu);
    if (clearCache) {
        s_fam.reset(); s_choice.clear(); s_gen = 0;
        return nullptr;
    }
    std::wstring const& eff = (g_settings.fontSpotlight.empty() || g_settings.fontSpotlight == L"sync")
                                  ? g_settings.fontUi
                                  : g_settings.fontSpotlight;
    uint64_t g = g_fontStoreGen.load(std::memory_order_relaxed);
    if (!s_fam || s_choice != eff || s_gen != g) {
        s_fam = MakeGdiplusFontFamily(eff);
        s_choice = eff;
        s_gen = g;
    }
    return s_fam.get();
}

inline Gdiplus::FontFamily* GetCachedSpotlightSemiboldFamily(bool clearCache) {
    static std::mutex s_mu;
    static std::wstring s_choice;
    static uint64_t s_gen = 0;
    static std::unique_ptr<Gdiplus::FontFamily> s_fam;
    std::lock_guard lk(s_mu);
    if (clearCache) {
        s_fam.reset(); s_choice.clear(); s_gen = 0;
        return nullptr;
    }
    std::wstring const& eff = (g_settings.fontSpotlight.empty() || g_settings.fontSpotlight == L"sync")
                                  ? g_settings.fontUi
                                  : g_settings.fontSpotlight;
    uint64_t g = g_fontStoreGen.load(std::memory_order_relaxed);
    if (!s_fam || s_choice != eff || s_gen != g) {
        if (eff.empty() || eff == L"system") {
            auto sb = std::make_unique<Gdiplus::FontFamily>(L"Segoe UI Semibold");
            if (sb->IsAvailable()) s_fam = std::move(sb);
            else s_fam = MakeGdiplusFontFamily(eff);
        } else {
            s_fam = MakeGdiplusFontFamily(eff);
        }
        s_choice = eff;
        s_gen = g;
    }
    return s_fam.get();
}

inline Gdiplus::FontFamily* GetCachedStackFontFamily(bool clearCache) {
    static std::mutex s_mu;
    static std::wstring s_choice;
    static uint64_t s_gen = 0;
    static std::unique_ptr<Gdiplus::FontFamily> s_fam;
    std::lock_guard lk(s_mu);
    if (clearCache) {
        s_fam.reset(); s_choice.clear(); s_gen = 0;
        return nullptr;
    }
    std::wstring const& eff = (g_settings.fontStacks.empty() || g_settings.fontStacks == L"sync")
                                  ? g_settings.fontUi
                                  : g_settings.fontStacks;
    uint64_t g = g_fontStoreGen.load(std::memory_order_relaxed);
    if (!s_fam || s_choice != eff || s_gen != g) {
        s_fam = MakeGdiplusFontFamily(eff);
        s_choice = eff;
        s_gen = g;
    }
    return s_fam.get();
}

inline bool IsWindowScreenshotTool(HWND w) {
    if (!w || !IsWindow(w)) return false;
    WCHAR cls[96]{};
    if (GetClassNameW(w, cls, ARRAYSIZE(cls)) > 0) {
        if (wcsstr(cls, L"ScreenClipping") || wcsstr(cls, L"Snipping") || wcsstr(cls, L"ShareX")) {
            return true;
        }
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid && pid != GetCurrentProcessId()) {
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hp) {
            WCHAR exe[MAX_PATH]{};
            DWORD n = ARRAYSIZE(exe);
            bool match = false;
            if (QueryFullProcessImageNameW(hp, 0, exe, &n)) {
                std::wstring low = LowerCaseStr(exe);
                if (low.find(L"screenclippinghost") != std::wstring::npos ||
                    low.find(L"snippingtool") != std::wstring::npos ||
                    low.find(L"sharex") != std::wstring::npos ||
                    low.find(L"lightshot") != std::wstring::npos ||
                    low.find(L"greenshot") != std::wstring::npos) {
                    match = true;
                }
            }
            CloseHandle(hp);
            if (match) return true;
        }
    }
    return false;
}

std::atomic<ULONGLONG> g_screenshotGraceUntil = 0;

inline void ArmScreenshotGrace(ULONGLONG durationMs = 2800) {
    ULONGLONG until = GetTickCount64() + durationMs;
    ULONGLONG cur = g_screenshotGraceUntil.load(std::memory_order_relaxed);
    while (until > cur && !g_screenshotGraceUntil.compare_exchange_weak(cur, until, std::memory_order_relaxed)) {}
}

inline bool IsScreenshotOverlayVisibleNow() {
    bool found = false;
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            if (!IsWindowVisible(w)) return TRUE;
            WCHAR cls[96]{};
            if (!GetClassNameW(w, cls, ARRAYSIZE(cls))) return TRUE;
            if (!wcscmp(cls, L"Microsoft-Windows-SnipperToolbar") ||
                !wcscmp(cls, L"Microsoft-Windows-SnipperCaptureForm") ||
                !wcscmp(cls, L"ScreenClippingHost") ||
                wcsstr(cls, L"ScreenClipping") != nullptr ||
                wcsstr(cls, L"Snipping") != nullptr) {
                BOOL cloaked = FALSE;
                if (FAILED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) || !cloaked) {
                    *(bool*)l = true;
                    return FALSE;
                }
            }
            return TRUE;
        },
        (LPARAM)&found);
    return found;
}

// Returns true if user is actively invoking Windows Snipping Tool / Win+Shift+S / PrintScreen
inline bool IsScreenshotCaptureActiveNow(HWND activatingWnd = nullptr) {
    if (GetTickCount64() < g_screenshotGraceUntil.load(std::memory_order_relaxed)) return true;
    if ((GetAsyncKeyState(VK_SNAPSHOT) & 0x8000) != 0) return true;
    bool winHeld = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
    bool shiftHeld = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    if (winHeld && shiftHeld) return true;
    if (activatingWnd && IsWindowScreenshotTool(activatingWnd)) return true;
    HWND fg = GetForegroundWindow();
    if (fg && IsWindowScreenshotTool(fg)) return true;
    if (IsScreenshotOverlayVisibleNow()) return true;
    return false;
}

// Sub-microsecond monotonic QPC clock in milliseconds (eliminates GetTickCount64()'s 15.6ms Windows tick jitter!)
inline double NowMsPrecise() {
    static const double kMsPerTick = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return (f.QuadPart > 0) ? (1000.0 / (double)f.QuadPart) : 0.001;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * kMsPerTick;
}

enum class BlitOp { Copy, Over, Add };

// Zero-GDI+ packed-channel premultiplied BGRA blitter with TRUE subpixel 16.16 fixed-point bilinear filtering (~0.5ms/frame at 120fps).
inline void FastBlitScalePbgra(BYTE* dst, int dstW, int dstH,
                               BYTE const* src, int srcW, int srcH,
                               int sx0, int sy0, int sw, int sh,
                               float dx0f, float dy0f, float dwf, float dhf,
                               BYTE alpha, BlitOp op = BlitOp::Copy,
                               int clipY0 = 0, int clipY1 = 0x3FFFFFFF,
                               int clipX0 = 0, int clipX1 = 0x3FFFFFFF) {
    if (!dst || !src || dstW <= 0 || dstH <= 0 || srcW <= 0 || srcH <= 0 || alpha == 0) return;
    if (sw <= 0 || sh <= 0 || dwf < 1.0f || dhf < 1.0f) return;
    sx0 = std::clamp(sx0, 0, srcW - 1);
    sy0 = std::clamp(sy0, 0, srcH - 1);
    sw = std::min(sw, srcW - sx0);
    sh = std::min(sh, srcH - sy0);
    if (sw <= 0 || sh <= 0) return;

    int dx0 = (int)std::lround(dx0f);
    int dy0 = (int)std::lround(dy0f);
    bool exact1to1 = (std::fabs(dwf - (float)sw) < 0.015f) &&
                     (std::fabs(dhf - (float)sh) < 0.015f) &&
                     (std::fabs(dx0f - (float)dx0) < 0.02f) &&
                     (std::fabs(dy0f - (float)dy0) < 0.02f);

    int xStart = std::max({0, clipX0, exact1to1 ? dx0 : (int)std::floor(dx0f)});
    int yStart = std::max({0, clipY0, exact1to1 ? dy0 : (int)std::floor(dy0f)});
    int xEnd = std::min({dstW, clipX1, exact1to1 ? (dx0 + sw) : (int)std::ceil(dx0f + dwf)});
    int yEnd = std::min({dstH, clipY1, exact1to1 ? (dy0 + sh) : (int)std::ceil(dy0f + dhf)});
    if (xStart >= xEnd || yStart >= yEnd) return;

    // Fast path 1: exact pixel-aligned 1:1 unscaled copy/add/over
    if (exact1to1) {
        int copyW = xEnd - xStart;
        int srcOffX = sx0 + (xStart - dx0);
        if (op == BlitOp::Copy && alpha == 255) {
            for (int y = yStart; y < yEnd; ++y) {
                int sy = sy0 + (y - dy0);
                memcpy(dst + ((size_t)y * dstW + xStart) * 4,
                       src + ((size_t)sy * srcW + srcOffX) * 4,
                       (size_t)copyW * 4);
            }
            return;
        }
        uint32_t a256 = (uint32_t)alpha + ((uint32_t)alpha >> 7);
        for (int y = yStart; y < yEnd; ++y) {
            int sy = sy0 + (y - dy0);
            uint32_t* dRow = reinterpret_cast<uint32_t*>(dst + ((size_t)y * dstW + xStart) * 4);
            uint32_t const* sRow = reinterpret_cast<uint32_t const*>(src + ((size_t)sy * srcW + srcOffX) * 4);
            if (op == BlitOp::Copy) {
                for (int x = 0; x < copyW; ++x) {
                    uint32_t sp = sRow[x];
                    if (!sp) { dRow[x] = 0; continue; }
                    uint32_t rb = (((sp & 0x00FF00FFu) * a256) >> 8) & 0x00FF00FFu;
                    uint32_t ag = ((((sp >> 8) & 0x00FF00FFu) * a256)) & 0xFF00FF00u;
                    dRow[x] = rb | ag;
                }
            } else if (op == BlitOp::Add) {
                for (int x = 0; x < copyW; ++x) {
                    uint32_t sp = sRow[x];
                    if (!sp) continue;
                    uint32_t sb = (((sp & 0xFFu) * a256) >> 8);
                    uint32_t sg = ((((sp >> 8) & 0xFFu) * a256) >> 8);
                    uint32_t sr = ((((sp >> 16) & 0xFFu) * a256) >> 8);
                    uint32_t sa = ((((sp >> 24) & 0xFFu) * a256) >> 8);
                    uint32_t dp = dRow[x];
                    uint32_t ob = std::min(255u, (dp & 0xFFu) + sb);
                    uint32_t og = std::min(255u, ((dp >> 8) & 0xFFu) + sg);
                    uint32_t or_ = std::min(255u, ((dp >> 16) & 0xFFu) + sr);
                    uint32_t oa = std::min(255u, ((dp >> 24) & 0xFFu) + sa);
                    dRow[x] = ob | (og << 8) | (or_ << 16) | (oa << 24);
                }
            } else {
                for (int x = 0; x < copyW; ++x) {
                    uint32_t sp = sRow[x];
                    if (!sp) continue;
                    uint32_t rb = (((sp & 0x00FF00FFu) * a256) >> 8) & 0x00FF00FFu;
                    uint32_t ag = ((((sp >> 8) & 0x00FF00FFu) * a256)) & 0xFF00FF00u;
                    uint32_t sa = ag >> 24;
                    if (sa == 0) continue;
                    if (sa >= 255) { dRow[x] = rb | ag; continue; }
                    uint32_t invA = 256u - sa;
                    uint32_t dp = dRow[x];
                    uint32_t drb = (((dp & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu;
                    uint32_t dag = ((((dp >> 8) & 0x00FF00FFu) * invA)) & 0xFF00FF00u;
                    uint32_t ob = std::min(255u, (rb & 0xFFu) + (drb & 0xFFu));
                    uint32_t og = std::min(255u, ((ag >> 8) & 0xFFu) + ((dag >> 8) & 0xFFu));
                    uint32_t or_ = std::min(255u, ((rb >> 16) & 0xFFu) + ((drb >> 16) & 0xFFu));
                    uint32_t oa = std::min(255u, sa + (dag >> 24));
                    dRow[x] = ob | (og << 8) | (or_ << 16) | (oa << 24);
                }
            }
        }
        return;
    }

    // True subpixel floating-point -> 16.16 fixed-point bilinear filter (zero 1px stair-stepping on ease tails!)
    double scaleX = (double)sw / (double)dwf;
    double scaleY = (double)sh / (double)dhf;
    int64_t stepX = (int64_t)std::llround(scaleX * 65536.0);
    int64_t stepY = (int64_t)std::llround(scaleY * 65536.0);
    int64_t baseU = ((int64_t)sx0 << 16) + (int64_t)std::llround((((double)xStart + 0.5 - (double)dx0f) * scaleX - 0.5) * 65536.0);
    int64_t baseV = ((int64_t)sy0 << 16) + (int64_t)std::llround((((double)yStart + 0.5 - (double)dy0f) * scaleY - 0.5) * 65536.0);
    int maxSx = sx0 + sw - 1;
    int maxSy = sy0 + sh - 1;
    uint32_t a256 = (uint32_t)alpha + ((uint32_t)alpha >> 7);

    for (int y = yStart; y < yEnd; ++y) {
        int64_t vFp = baseV + (int64_t)(y - yStart) * stepY;
        int v0 = (int)(vFp >> 16);
        uint32_t fy = (uint32_t)((vFp >> 8) & 0xFF);
        if (v0 < sy0) { v0 = sy0; fy = 0; }
        else if (v0 >= maxSy) { v0 = maxSy; fy = 0; }
        int v1 = (v0 < maxSy) ? (v0 + 1) : maxSy;
        uint32_t invY = 256u - fy;

        uint32_t const* sRow0 = reinterpret_cast<uint32_t const*>(src + (size_t)v0 * srcW * 4);
        uint32_t const* sRow1 = reinterpret_cast<uint32_t const*>(src + (size_t)v1 * srcW * 4);
        uint32_t* dRow = reinterpret_cast<uint32_t*>(dst + (size_t)y * dstW * 4);

        int64_t uFp = baseU;
        if (op == BlitOp::Copy) {
            bool modA = (alpha < 255);
            for (int x = xStart; x < xEnd; ++x, uFp += stepX) {
                int u0 = (int)(uFp >> 16);
                uint32_t fx = (uint32_t)((uFp >> 8) & 0xFF);
                if (u0 < sx0) { u0 = sx0; fx = 0; }
                else if (u0 >= maxSx) { u0 = maxSx; fx = 0; }
                int u1 = (u0 < maxSx) ? (u0 + 1) : maxSx;
                uint32_t p00 = sRow0[u0], p10 = sRow0[u1];
                uint32_t p01 = sRow1[u0], p11 = sRow1[u1];
                if ((p00 | p10 | p01 | p11) == 0) { dRow[x] = 0; continue; }
                uint32_t invX = 256u - fx;
                uint32_t rb0 = (((p00 & 0x00FF00FFu) * invX + (p10 & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t ag0 = ((((p00 >> 8) & 0x00FF00FFu) * invX + ((p10 >> 8) & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t rb1 = (((p01 & 0x00FF00FFu) * invX + (p11 & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t ag1 = ((((p01 >> 8) & 0x00FF00FFu) * invX + ((p11 >> 8) & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t rb = ((rb0 * invY + rb1 * fy) >> 8) & 0x00FF00FFu;
                uint32_t ag = ((ag0 * invY + ag1 * fy) >> 8) & 0x00FF00FFu;
                if (modA) {
                    rb = ((rb * a256) >> 8) & 0x00FF00FFu;
                    ag = ((ag * a256) >> 8) & 0x00FF00FFu;
                }
                dRow[x] = rb | (ag << 8);
            }
        } else {
            for (int x = xStart; x < xEnd; ++x, uFp += stepX) {
                int u0 = (int)(uFp >> 16);
                uint32_t fx = (uint32_t)((uFp >> 8) & 0xFF);
                if (u0 < sx0) { u0 = sx0; fx = 0; }
                else if (u0 >= maxSx) { u0 = maxSx; fx = 0; }
                int u1 = (u0 < maxSx) ? (u0 + 1) : maxSx;
                uint32_t p00 = sRow0[u0], p10 = sRow0[u1];
                uint32_t p01 = sRow1[u0], p11 = sRow1[u1];
                if ((p00 | p10 | p01 | p11) == 0) continue;
                uint32_t invX = 256u - fx;
                uint32_t rb0 = (((p00 & 0x00FF00FFu) * invX + (p10 & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t ag0 = ((((p00 >> 8) & 0x00FF00FFu) * invX + ((p10 >> 8) & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t rb1 = (((p01 & 0x00FF00FFu) * invX + (p11 & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t ag1 = ((((p01 >> 8) & 0x00FF00FFu) * invX + ((p11 >> 8) & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
                uint32_t rb = ((rb0 * invY + rb1 * fy) >> 8) & 0x00FF00FFu;
                uint32_t ag = ((ag0 * invY + ag1 * fy) >> 8) & 0x00FF00FFu;
                if (alpha < 255) {
                    rb = ((rb * a256) >> 8) & 0x00FF00FFu;
                    ag = ((ag * a256) >> 8) & 0x00FF00FFu;
                }
                uint32_t sp = rb | (ag << 8);
                if (op == BlitOp::Add) {
                    if (!sp) continue;
                    uint32_t dp = dRow[x];
                    uint32_t ob = std::min(255u, (dp & 0xFFu) + (sp & 0xFFu));
                    uint32_t og = std::min(255u, ((dp >> 8) & 0xFFu) + ((sp >> 8) & 0xFFu));
                    uint32_t or_ = std::min(255u, ((dp >> 16) & 0xFFu) + ((sp >> 16) & 0xFFu));
                    uint32_t oa = std::min(255u, ((dp >> 24) & 0xFFu) + ((sp >> 24) & 0xFFu));
                    dRow[x] = ob | (og << 8) | (or_ << 16) | (oa << 24);
                } else {
                    uint32_t sa = sp >> 24;
                    if (sa == 0) continue;
                    if (sa >= 255) { dRow[x] = sp; continue; }
                    uint32_t invA = 256u - sa;
                    uint32_t dp = dRow[x];
                    uint32_t drb = (((dp & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu;
                    uint32_t dag = ((((dp >> 8) & 0x00FF00FFu) * invA)) & 0xFF00FF00u;
                    uint32_t ob = std::min(255u, (sp & 0xFFu) + (drb & 0xFFu));
                    uint32_t og = std::min(255u, ((sp >> 8) & 0xFFu) + ((dag >> 8) & 0xFFu));
                    uint32_t or_ = std::min(255u, ((sp >> 16) & 0xFFu) + ((drb >> 16) & 0xFFu));
                    uint32_t oa = std::min(255u, sa + (dag >> 24));
                    dRow[x] = ob | (og << 8) | (or_ << 16) | (oa << 24);
                }
            }
        }
    }
}

// Zero-GDI+ 9-slice blitter over FastBlitScalePbgra:
// Keeps all 4 rounded corners + outer drop shadow 1:1 un-stretched, stretches edges strictly along 1 axis,
// and tiles contiguous integer sub-rects so there are ZERO 1px seams or double-blended overlaps (~0.5ms/frame).
inline void FastBlit9SlicePbgra(BYTE* dst, int dstW, int dstH,
                                BYTE const* src, int srcW, int srcH,
                                int sx, int sy, int sw, int sh,
                                float dxf, float dyf, float dwf, float dhf,
                                int capL, int capR, int capT, int capB,
                                BYTE alpha, BlitOp op = BlitOp::Copy) {
    if (!dst || !src || alpha == 0 || sw <= 0 || sh <= 0 || dwf < 2.0f || dhf < 2.0f) return;
    int dx0 = (int)std::lround(dxf);
    int dy0 = (int)std::lround(dyf);
    int dx3 = (int)std::lround(dxf + dwf);
    int dy3 = (int)std::lround(dyf + dhf);
    int dstSpanW = dx3 - dx0;
    int dstSpanH = dy3 - dy0;
    if (dstSpanW <= 0 || dstSpanH <= 0) return;

    int maxCapX = std::min(sw, dstSpanW) / 2;
    int maxCapY = std::min(sh, dstSpanH) / 2;
    int cL = std::clamp(capL, 0, maxCapX);
    int cR = std::clamp(capR, 0, maxCapX);
    int cT = std::clamp(capT, 0, maxCapY);
    int cB = std::clamp(capB, 0, maxCapY);

    int sxPts[4] = {sx, sx + cL, sx + sw - cR, sx + sw};
    int syPts[4] = {sy, sy + cT, sy + sh - cB, sy + sh};
    int dxPts[4] = {dx0, dx0 + cL, dx3 - cR, dx3};
    int dyPts[4] = {dy0, dy0 + cT, dy3 - cB, dy3};

    for (int row = 0; row < 3; ++row) {
        int sH = syPts[row + 1] - syPts[row];
        int dH = dyPts[row + 1] - dyPts[row];
        if (sH <= 0 || dH <= 0) continue;
        for (int col = 0; col < 3; ++col) {
            int sW = sxPts[col + 1] - sxPts[col];
            int dW = dxPts[col + 1] - dxPts[col];
            if (sW <= 0 || dW <= 0) continue;
            FastBlitScalePbgra(dst, dstW, dstH, src, srcW, srcH,
                               sxPts[col], syPts[row], sW, sH,
                               (float)dxPts[col], (float)dyPts[row], (float)dW, (float)dH,
                               alpha, op,
                               dyPts[row], dyPts[row + 1], dxPts[col], dxPts[col + 1]);
        }
    }
}


// =============================================================================
// SEAMLESS 60 FPS GPU LIVE BLUR CAPTURE (Shared by Dock Folder Stacks & Spotlight)
// =============================================================================
namespace SeamlessGpuBlur {

inline UINT TimerIntervalMs() {
    return (g_settings.spotlightLiveBlur >= 2) ? 16u : 280u;
}

inline PCWSTR ModeConfigValue(int mode) {
    return (mode >= 2) ? L"seamless" : (mode == 1 ? L"balanced" : L"off");
}

struct GpuCapSession {
    std::mutex mtx;
    HMONITOR hMon = nullptr;
    RECT monRect{};
    winrt::com_ptr<ID3D11Device> dev;
    winrt::com_ptr<ID3D11DeviceContext> ctx;
    winrt::com_ptr<IDXGIOutputDuplication> dupl;
    winrt::com_ptr<ID3D11Texture2D> sharedTex;
    HANDLE openedSharedHandle = nullptr;
    winrt::com_ptr<ID3D11Texture2D> staging;
    int stageW = 0, stageH = 0;
    uint64_t lastSharedCopied = 0;
    int lastSx = 0, lastSy = 0, lastBw = 0, lastBh = 0;
    bool duplFailed = false;
    ULONGLONG retryDuplAt = 0;

    void ResetLocked() {
        dupl = nullptr;
        sharedTex = nullptr;
        openedSharedHandle = nullptr;
        staging = nullptr;
        ctx = nullptr;
        dev = nullptr;
        hMon = nullptr;
        stageW = stageH = 0;
        lastSharedCopied = 0;
        lastSx = lastSy = lastBw = lastBh = 0;
        duplFailed = false;
    }

    bool EnsureDeviceAndDuplLocked(HMONITOR mon, bool wantDupl) {
        if (!mon) return false;
        if (hMon != mon) {
            ResetLocked();
            hMon = mon;
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfoW(mon, &mi)) monRect = mi.rcMonitor;
        }
        if (!dev) {
            winrt::com_ptr<IDXGIFactory1> fac;
            if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), fac.put_void())) || !fac) return false;
            winrt::com_ptr<IDXGIAdapter1> bestAdapter;
            winrt::com_ptr<IDXGIOutput> bestOut;
            for (UINT ai = 0; ; ++ai) {
                winrt::com_ptr<IDXGIAdapter1> ad;
                if (fac->EnumAdapters1(ai, ad.put()) == DXGI_ERROR_NOT_FOUND) break;
                for (UINT oi = 0; ; ++oi) {
                    winrt::com_ptr<IDXGIOutput> out;
                    if (ad->EnumOutputs(oi, out.put()) == DXGI_ERROR_NOT_FOUND) break;
                    DXGI_OUTPUT_DESC od{};
                    if (SUCCEEDED(out->GetDesc(&od)) && od.Monitor == mon) {
                        bestAdapter = ad;
                        bestOut = out;
                        monRect = od.DesktopCoordinates;
                        break;
                    }
                }
                if (bestOut) break;
            }
            D3D_FEATURE_LEVEL fl{};
            UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
            HRESULT hr = D3D11CreateDevice(
                bestAdapter.get(),
                bestAdapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
                nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                dev.put(), &fl, ctx.put());
            if (FAILED(hr) || !dev || !ctx) {
                ResetLocked();
                return false;
            }
            if (wantDupl && bestOut && !duplFailed) {
                winrt::com_ptr<IDXGIOutput1> out1;
                if (SUCCEEDED(bestOut->QueryInterface(__uuidof(IDXGIOutput1), out1.put_void())) && out1) {
                    HRESULT dhr = out1->DuplicateOutput(dev.get(), dupl.put());
                    if (FAILED(dhr)) {
                        dupl = nullptr;
                        duplFailed = true;
                        retryDuplAt = GetTickCount64() + 4000;
                    }
                }
            }
        } else if (wantDupl && !dupl) {
            if (duplFailed && GetTickCount64() < retryDuplAt) return false;
            duplFailed = false;
            winrt::com_ptr<IDXGIDevice> dxgiDev;
            winrt::com_ptr<IDXGIAdapter> ad;
            if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), dxgiDev.put_void())) && dxgiDev &&
                SUCCEEDED(dxgiDev->GetAdapter(ad.put())) && ad) {
                for (UINT oi = 0; ; ++oi) {
                    winrt::com_ptr<IDXGIOutput> out;
                    if (ad->EnumOutputs(oi, out.put()) == DXGI_ERROR_NOT_FOUND) break;
                    DXGI_OUTPUT_DESC od{};
                    if (SUCCEEDED(out->GetDesc(&od)) && od.Monitor == mon) {
                        winrt::com_ptr<IDXGIOutput1> out1;
                        if (SUCCEEDED(out->QueryInterface(__uuidof(IDXGIOutput1), out1.put_void())) && out1) {
                            if (FAILED(out1->DuplicateOutput(dev.get(), dupl.put()))) {
                                dupl = nullptr;
                                duplFailed = true;
                                retryDuplAt = GetTickCount64() + 4000;
                            }
                        }
                        break;
                    }
                }
            }
        }
        return dev != nullptr && ctx != nullptr;
    }

    bool EnsureStagingLocked(int bw, int bh) {
        if (staging && stageW == bw && stageH == bh) return true;
        staging = nullptr;
        stageW = stageH = 0;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = (UINT)bw;
        td.Height = (UINT)bh;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, staging.put())) || !staging) return false;
        stageW = bw;
        stageH = bh;
        return true;
    }
};

[[clang::no_destroy]] GpuCapSession g_gpuCap;

inline void ReleaseIfIdle() {
    std::lock_guard lk(g_gpuCap.mtx);
    g_gpuCap.ResetLocked();
}

// Returns:
//   1 = fresh GPU frame captured into outRaw (bw x bh BGRA)
//   0 = desktop unchanged since last frame (0% blur work needed!)
//  -1 = GPU duplication unavailable on this monitor/session -> caller falls back to GDI BitBlt
inline int GrabRegion(int sx, int sy, int bw, int bh, std::vector<BYTE>& outRaw) {
    if (bw < 4 || bh < 4 || g_unloading.load(std::memory_order_relaxed)) return -1;
    POINT ctr{sx + bw / 2, sy + bh / 2};
    HMONITOR hMon = MonitorFromPoint(ctr, MONITOR_DEFAULTTONEAREST);
    if (!hMon) return -1;

    std::lock_guard lk(g_gpuCap.mtx);

    // Path A: Reuse explorer.exe's already-running Liquid Glass full-monitor DXGI capture!
    SharedCaptureInfo shared{};
    if (GetSharedCaptureForMonitor(hMon, shared) && shared.sharedHandle) {
        if (shared.copied == g_gpuCap.lastSharedCopied &&
            g_gpuCap.openedSharedHandle == shared.sharedHandle &&
            g_gpuCap.lastSx == sx && g_gpuCap.lastSy == sy &&
            g_gpuCap.lastBw == bw && g_gpuCap.lastBh == bh) {
            return 0; // Unchanged frame and identical region!
        }
        if (!g_gpuCap.EnsureDeviceAndDuplLocked(hMon, false)) return -1;
        if (g_gpuCap.dupl) g_gpuCap.dupl = nullptr;
        if (g_gpuCap.openedSharedHandle != shared.sharedHandle || !g_gpuCap.sharedTex) {
            g_gpuCap.sharedTex = nullptr;
            g_gpuCap.openedSharedHandle = nullptr;
            if (SUCCEEDED(g_gpuCap.dev->OpenSharedResource(
                    shared.sharedHandle, __uuidof(ID3D11Texture2D), g_gpuCap.sharedTex.put_void())) &&
                g_gpuCap.sharedTex) {
                g_gpuCap.openedSharedHandle = shared.sharedHandle;
            }
        }
        if (g_gpuCap.sharedTex) {
            D3D11_TEXTURE2D_DESC sd{};
            g_gpuCap.sharedTex->GetDesc(&sd);
            int relX = sx - shared.stripRect.left;
            int relY = sy - shared.stripRect.top;
            if (relX >= 0 && relY >= 0 && relX + bw <= (int)sd.Width && relY + bh <= (int)sd.Height &&
                g_gpuCap.EnsureStagingLocked(bw, bh)) {
                D3D11_BOX box{(UINT)relX, (UINT)relY, 0, (UINT)(relX + bw), (UINT)(relY + bh), 1};
                g_gpuCap.ctx->CopySubresourceRegion(g_gpuCap.staging.get(), 0, 0, 0, 0,
                                                    g_gpuCap.sharedTex.get(), 0, &box);
                D3D11_MAPPED_SUBRESOURCE map{};
                if (SUCCEEDED(g_gpuCap.ctx->Map(g_gpuCap.staging.get(), 0, D3D11_MAP_READ, 0, &map))) {
                    outRaw.resize((size_t)bw * bh * 4);
                    BYTE const* srcRow = (BYTE const*)map.pData;
                    for (int y = 0; y < bh; ++y) {
                        memcpy(outRaw.data() + (size_t)y * bw * 4, srcRow + (size_t)y * map.RowPitch, (size_t)bw * 4);
                    }
                    g_gpuCap.ctx->Unmap(g_gpuCap.staging.get(), 0);
                    g_gpuCap.lastSharedCopied = shared.copied;
                    g_gpuCap.lastSx = sx; g_gpuCap.lastSy = sy;
                    g_gpuCap.lastBw = bw; g_gpuCap.lastBh = bh;
                    return 1;
                }
            }
        }
        return -1;
    }

    // Path B: Dedicated lightweight on-demand DXGI Output Duplication (released immediately on close!)
    if (!g_gpuCap.EnsureDeviceAndDuplLocked(hMon, true) || !g_gpuCap.dupl) return -1;

    DXGI_OUTDUPL_FRAME_INFO info{};
    winrt::com_ptr<IDXGIResource> res;
    HRESULT hr = g_gpuCap.dupl->AcquireNextFrame(0, &info, res.put());
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return 0; // Still screen: zero work!
    if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
        g_gpuCap.dupl = nullptr;
        return -1;
    }
    if (FAILED(hr) || !res) return -1;

    int status = -1;
    winrt::com_ptr<ID3D11Texture2D> deskTex;
    if (SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), deskTex.put_void())) && deskTex) {
        D3D11_TEXTURE2D_DESC dd{};
        deskTex->GetDesc(&dd);
        int relX = std::clamp(sx - (int)g_gpuCap.monRect.left, 0, std::max(0, (int)dd.Width - 1));
        int relY = std::clamp(sy - (int)g_gpuCap.monRect.top, 0, std::max(0, (int)dd.Height - 1));
        int cw = std::min(bw, (int)dd.Width - relX);
        int ch = std::min(bh, (int)dd.Height - relY);
        if (cw > 0 && ch > 0 && g_gpuCap.EnsureStagingLocked(cw, ch)) {
            D3D11_BOX box{(UINT)relX, (UINT)relY, 0, (UINT)(relX + cw), (UINT)(relY + ch), 1};
            g_gpuCap.ctx->CopySubresourceRegion(g_gpuCap.staging.get(), 0, 0, 0, 0,
                                                deskTex.get(), 0, &box);
            D3D11_MAPPED_SUBRESOURCE map{};
            if (SUCCEEDED(g_gpuCap.ctx->Map(g_gpuCap.staging.get(), 0, D3D11_MAP_READ, 0, &map))) {
                outRaw.assign((size_t)bw * bh * 4, 0);
                BYTE const* srcRow = (BYTE const*)map.pData;
                for (int y = 0; y < ch; ++y) {
                    memcpy(outRaw.data() + (size_t)y * bw * 4, srcRow + (size_t)y * map.RowPitch, (size_t)cw * 4);
                }
                g_gpuCap.ctx->Unmap(g_gpuCap.staging.get(), 0);
                status = 1;
            }
        }
    }
    g_gpuCap.dupl->ReleaseFrame();
    return status;
}

} // namespace SeamlessGpuBlur

namespace DockStackPopup {

constexpr WCHAR kPopupClass[] = L"MacDockStackPopupWnd";
constexpr UINT kMsgOpen = WM_APP + 1;
constexpr UINT kMsgClose = WM_APP + 2;
constexpr UINT kMsgReload = WM_APP + 3;
constexpr UINT kMsgShutdown = WM_APP + 4;
constexpr UINT kMsgScroll = WM_APP + 5;
constexpr UINT kMsgLiveBlurReady = WM_APP + 6;
constexpr UINT kMsgPrepScreenshot = WM_APP + 7;
constexpr UINT kMsgIconLoaded = WM_APP + 8;
constexpr UINT kMsgTrayAppsChanged = WM_APP + 9;
constexpr UINT_PTR kAnimTimerId = 1;
constexpr UINT_PTR kCaretTimerId = 2;
constexpr UINT_PTR kLiveBlurTimerId = 3;
constexpr UINT_PTR kLiveBlurPulseTimerId = 4;
constexpr UINT_PTR kFocusGuardTimerId = 5;
constexpr UINT_PTR kTrayRefreshTimerId = 6;
constexpr int kAnimTickMs = 8;

struct StackBlurPacket {
    std::vector<BYTE> bgBlurred;
    int bgW = 0, bgH = 0, bgSrcW = 0, bgSrcH = 0;
    int sx = 0, sy = 0;
    uint64_t hash = 0;
};
std::atomic<bool> g_stackBlurBusy = false;

constexpr GUID kCLSID_ShellLinkLocal = {
    0x00021401, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID kIID_IShellLinkWLocal = {
    0x000214F9, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID kIID_IPersistFileLocal = {
    0x0000010B, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID kCLSID_FileOpenDlgLocal = {
    0xDC1C5A9C, 0xE88A, 0x4DDE, {0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7}};
constexpr GUID kIID_IFileOpenDlgLocal = {
    0xD57C7288, 0xD4AD, 0x4768, {0xBE, 0x02, 0x9D, 0x96, 0x95, 0x32, 0xD9, 0x60}};
constexpr GUID kIID_IShellItemLocal = {
    0x43826D1E, 0xE718, 0x42EE, {0xBC, 0x55, 0xA1, 0xE2, 0x61, 0xC3, 0x7B, 0xFE}};

struct OpenReq {
    size_t slotIdx = 0;
    int anchorCx = 0;
    int dockTopY = 0;
    RECT monRect{};
    float dpiScale = 1.0f;
    bool sysLight = false;
};

struct StackEntry {
    std::wstring name;
    std::wstring cleanName;
    std::wstring fullPath;
    std::wstring extLabel;
    uint64_t mtime = 0;
    bool isDir = false;
    bool isCustomRootItem = false;
    bool hasCustomIcon = false;
    int trayAppIdx = -1;
};

struct CachedIconBmp {
    int w = 0, h = 0;
    std::vector<BYTE> pixels;  // premultiplied BGRA (112x112 source)
    int mipSz = 0;
    std::vector<BYTE> mipPx;   // pre-filtered exact-size mipmap for zero-shimmer 1:1 subpixel scroll
    uint64_t lastUsedSeq = 0;
};

enum class HitArea {
    None, HeaderBack, HeaderCrumb, HeaderViewAuto, HeaderViewGrid, HeaderViewList, HeaderViewFan,
    HeaderExplorer, HeaderManage, HeaderSortName, HeaderSortRecent, HeaderSortType,
    SearchBox, SearchClear, RenameResetBtn, Item, FanShowAll, ScrollTrack, ScrollThumb
};

struct HitBox {
    RECT rc{};
    HitArea area = HitArea::None;
    int index = -1;
};

struct PopupState {
    HWND hwnd = nullptr;
    size_t slotIdx = 0;
    int anchorCx = 0;
    int dockTopY = 0;
    RECT monRect{};
    float dpiScale = 1.0f;
    bool sysLight = false;
    bool visible = false;
    bool closing = false;
    bool inSubModal = false;
    bool forceGridFromFan = false;
    std::vector<std::wstring> navStack;  // subfolder drill-down stack
    std::vector<StackEntry> allEntries;  // full sorted items for current stack/folder
    std::vector<StackEntry> entries;     // filtered visible items
    std::vector<HitBox> hits;

    // Live search filter & inline item rename state
    std::wstring filterQuery;
    bool filterFocused = false;
    size_t filterCaret = 0;
    bool caretOn = true;
    bool searchBarShown = false;
    bool sortReversed = false;
    bool sortOverrideOnCustom = false;
    bool renamingItem = false;
    std::wstring renameTargetPath;
    std::wstring renameOrigName;
    std::wstring renameBuf;
    size_t renameCaret = 0;
    bool highResTimer = false;
    bool animActive = false;
    bool liveBlurPulsing = false;
    uint64_t lastBgHash = 0;

    // Layout & window geometry (physical px)
    int winX = 0, winY = 0, winW = 0, winH = 0;
    int cardX = 0, cardY = 0, cardW = 0, cardH = 0;
    int shadowPad = 24;
    bool isFanMode = false;
    bool fanLabelsLeft = false;

    // Animation state (open/close + folder drill-down + true union-canvas morph for Grid<->List<->Fan & Folder 1<->2!)
    float animT = 0.0f;
    double animStartMs = 0.0;
    float navAnimT = 1.0f;
    int navDir = 0;  // +1 = enter subfolder, -1 = back/breadcrumb, 2 = view switch, 3 = folder switch morph
    double navAnimStartMs = 0.0;
    bool morphing = false;
    float morphT = 1.0f;
    double morphStartMs = 0.0;
    double lastTickMs = 0.0;
    float morphDurMs = 280.0f;
    RECT morphFromCard{};   // screen-space rect of previous card/fan
    RECT morphToCard{};     // screen-space rect of target card/fan
    bool morphFromFan = false;
    bool morphToFan = false;
    int targetWinX = 0, targetWinY = 0, targetWinW = 0, targetWinH = 0;
    int targetCardX = 0, targetCardY = 0, targetCardW = 0, targetCardH = 0;

    // Smooth momentum + elastic overscroll state
    float scrollYFloat = 0.0f;
    float targetScrollY = 0.0f;
    float scrollBounce = 0.0f;
    float targetBounce = 0.0f;
    float scrollBounceVel = 0.0f;
    ULONGLONG lastWheelMs = 0;
    double lastOverscrollMs = 0.0;
    double lastScrollPaintMs = 0.0;
    float wheelBoost = 1.0f;
    int maxScrollY = 0;
    float scrollAlpha = 0.0f;
    float scrollExpand = 0.0f;
    ULONGLONG scrollShowUntil = 0;
    bool draggingScroll = false;
    int dragScrollStartY = 0;
    float dragScrollStartOffset = 0.0f;
    bool gesturePanning = false;
    int gestureLastY = 0;
    RECT listRc{};
    RECT scrollTrackRc{};
    RECT scrollThumbRc{};

    // Hover & keyboard selection state
    HitArea hoverArea = HitArea::None;
    int hoverIdx = -1;
    int selectedIdx = -1;
    // Fan scroll-aware hover pill animation state
    bool fanScrollLocked = false;
    POINT fanScrollLockPt{-99999, -99999};
    int fanHoverPillIdx = -1;
    float fanHoverPillT = 0.0f;

    // Captured & 2x-downsampled blurred desktop backdrop (4x faster, generous pre-capture -> zero hide/blink!)
    int bgW = 0, bgH = 0;
    int bgSrcW = 0, bgSrcH = 0;
    int bgScreenX = 0, bgScreenY = 0;
    std::vector<BYTE> bgBlurred;
    bool bgValid = false;
    // Pre-rendered static glass card cache for 60fps zero-lag open/folder/scroll frames
    std::vector<BYTE> staticCardPx;
    int staticCardW = 0, staticCardH = 0;
    bool staticCardValid = false;

    // Reusable DIBSection (kept persistently selected in cacheMemDC for zero per-frame GetDC/SelectObject)
    HDC cacheMemDC = nullptr;
    HBITMAP cacheDib = nullptr;
    HGDIOBJ cacheOldBmp = nullptr;
    void* cacheBits = nullptr;
    int cacheDibW = 0, cacheDibH = 0;

    // Reusable capture DIB for Balanced Live Blur (eliminates CreateCompatibleDC/CreateDIBSection per tick)
    HDC blurCapDC = nullptr;
    HBITMAP blurCapDib = nullptr;
    HGDIOBJ blurCapOld = nullptr;
    void* blurCapBits = nullptr;
    int blurCapW = 0, blurCapH = 0;

    // Cached GDI+ fonts for Dock Stack popup rendering (torn down cleanly on WM_DESTROY)
    struct StackFontCache {
        float dpi = 0.0f;
        uint64_t gen = 0;
        std::wstring fontPref;
        std::wstring uiFontPref;
        std::unique_ptr<Gdiplus::Font> fTitle, fItem, fListTitle, fSub, fPill;
        void Reset() {
            fTitle.reset(); fItem.reset(); fListTitle.reset(); fSub.reset(); fPill.reset();
            dpi = 0.0f; gen = 0;
        }
        void Ensure(float dpiScale) {
            uint64_t g = g_fontStoreGen.load(std::memory_order_relaxed);
            if (fTitle && std::fabs(dpi - dpiScale) < 0.001f && gen == g &&
                fontPref == g_settings.fontStacks && uiFontPref == g_settings.fontUi) {
                return;
            }
            Reset();
            Gdiplus::FontFamily* fam = GetCachedStackFontFamily();
            fTitle     = std::make_unique<Gdiplus::Font>(fam, 13.0f * dpiScale, Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
            fItem      = std::make_unique<Gdiplus::Font>(fam, 11.5f * dpiScale, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            fListTitle = std::make_unique<Gdiplus::Font>(fam, 12.5f * dpiScale, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            fSub       = std::make_unique<Gdiplus::Font>(fam, 11.0f * dpiScale, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            fPill      = std::make_unique<Gdiplus::Font>(fam, 11.2f * dpiScale, Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
            dpi = dpiScale; gen = g;
            fontPref = g_settings.fontStacks; uiFontPref = g_settings.fontUi;
        }
    } fontCache;

    // Tactile click press zoom-in / zoom-out state (Grid, List & Fan)
    int pressedItemIdx = -1;
    bool pressDown = false;
    float pressScale = 1.0f;
    ULONGLONG deferredActionMs = 0;
    int deferredActionIdx = -1;

    // Two-stage close-then-open handoff for Grid/List <-> Fan
    bool reopenAfterClose = false;
    bool hasPendingNavStack = false;
    std::vector<std::wstring> pendingNavStack;
    bool hasPendingOpenReq = false;
    OpenReq pendingOpenReq{};
    ULONGLONG openedAtMs = 0;
    ULONGLONG lastMenuClosedAt = 0;
    ULONGLONG trayMenuGraceUntil = 0;
    bool trayMenuWasOpen = false;
    RECT trayMenuLastRc{};
    int trayRefreshPasses = 0;
    bool affinityExcluded = false;

    // Pre-rendered settled card snapshot for locked 120fps open/close & Grid<->List morphs
    std::vector<BYTE> animSnapPx;
    int animSnapW = 0, animSnapH = 0;
    bool animSnapValid = false;
    bool capturingSnap = false;
    std::vector<BYTE> morphFromPx;
    int morphFromW = 0, morphFromH = 0;
    int morphFromWinX = 0, morphFromWinY = 0;
    bool morphFromValid = false;
    std::vector<BYTE> morphToPx;
    int morphToW = 0, morphToH = 0;
    bool morphToValid = false;

    // Smooth sliding segmented sort pill [ Name | Recent | Type ] (stored relative to st.cardX)
    float sortPillX = -1.0f;
    float sortPillW = 0.0f;
    float sortAnimFromX = -1.0f, sortAnimFromW = 0.0f;
    float sortAnimToX = -1.0f, sortAnimToW = 0.0f;
    double sortAnimStartMs = 0.0;
    bool sortAnimActive = false;
    std::vector<BYTE> sortFadeFromPx;
    int sortFadeW = 0, sortFadeH = 0;
    double sortFadeStartMs = 0.0;
    float sortFadeT = 1.0f;
    bool prevLBtnDown = false;
};

std::mutex g_threadMutex;
HANDLE g_thread = nullptr;
std::atomic<HWND> g_hwnd = nullptr;
std::atomic<bool> g_isOpen = false;
std::atomic<size_t> g_openSlot = (size_t)-1;
std::atomic<size_t> g_lastClosedSlot = (size_t)-1;
std::atomic<ULONGLONG> g_lastClosedMs = 0;
RECT g_lastClosedCardScreen{};
bool g_lastClosedWasFan = false;
std::mutex g_openCardMu;
RECT g_openCardScreen{};

bool IsDesktopWindowHwnd(HWND h) {
    if (!h) return false;
    auto checkCls = [](HWND w) -> bool {
        if (!w) return false;
        WCHAR cls[64]{};
        if (!GetClassNameW(w, cls, ARRAYSIZE(cls))) return false;
        return !_wcsicmp(cls, L"Progman") || !_wcsicmp(cls, L"WorkerW") ||
               !_wcsicmp(cls, L"SHELLDLL_DefView");
    };
    if (checkCls(h)) return true;
    HWND root = GetAncestor(h, GA_ROOT);
    if (root && root != h && checkCls(root)) return true;
    return false;
}

bool ContainsScreenPoint(POINT pt) {
    if (!g_isOpen.load(std::memory_order_relaxed)) return false;
    HWND h = g_hwnd.load(std::memory_order_relaxed);
    if (!h || !IsWindowVisible(h)) return false;
    RECT rc{};
    {
        std::lock_guard lk(g_openCardMu);
        rc = g_openCardScreen;
    }
    if (rc.right <= rc.left || rc.bottom <= rc.top) {
        if (!GetWindowRect(h, &rc)) return false;
    }
    return PtInRect(&rc, pt) != 0;
}
std::mutex g_iconCacheMutex;
std::unordered_map<std::wstring, std::shared_ptr<CachedIconBmp>> g_iconCache;
uint64_t g_iconCacheSeq = 0;

inline int Sc(PopupState const& st, float dips) {
    return std::max(1, (int)std::lround(dips * st.dpiScale));
}

void ClearIconCache() {
    std::lock_guard lock(g_iconCacheMutex);
    g_iconCache.clear();
}

std::wstring CleanItemDisplayName(std::wstring const& rawName, bool isDir) {
    std::wstring s = rawName;
    if (!isDir && s.size() > 4) {
        std::wstring ext4 = LowerCaseStr(s.substr(s.size() - 4));
        if (ext4 == L".lnk" || ext4 == L".url" || ext4 == L".exe") {
            s.resize(s.size() - 4);
        }
    }
    return s;
}

std::wstring ExtTypeLabel(std::wstring const& name, bool isDir) {
    if (isDir) return L"Folder";
    size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) return L"File";
    std::wstring ext = LowerCaseStr(name.substr(dot));
    if (ext == L".lnk" || ext == L".exe" || ext == L".msc" || ext == L".bat" || ext == L".cmd") {
        return L"App";
    }
    if (ext == L".url") return L"Web Link";
    std::wstring up = name.substr(dot + 1);
    for (auto& ch : up) ch = (wchar_t)towupper(ch);
    return up;
}

bool IsExecutableItem(std::wstring const& path) {
    size_t dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = LowerCaseStr(path.substr(dot));
    return ext == L".exe" || ext == L".lnk" || ext == L".bat" || ext == L".cmd" || ext == L".msc";
}

std::wstring ResolveLnkTargetPath(std::wstring const& lnkPath) {
    std::wstring out;
    Try([&] {
        winrt::com_ptr<IShellLinkW> sl;
        if (FAILED(CoCreateInstance(kCLSID_ShellLinkLocal, nullptr, CLSCTX_INPROC_SERVER,
                                    kIID_IShellLinkWLocal, sl.put_void()))) {
            return;
        }
        winrt::com_ptr<IPersistFile> pf;
        if (FAILED(sl->QueryInterface(kIID_IPersistFileLocal, pf.put_void()))) return;
        if (FAILED(pf->Load(lnkPath.c_str(), STGM_READ))) return;
        WCHAR target[MAX_PATH * 2]{};
        if (SUCCEEDED(sl->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) && target[0]) {
            out = target;
        }
    });
    return out;
}

std::wstring StripTrailingVersionTokens(std::wstring_view name) {
    std::wstring s(name);
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    // Strip trailing "(64-bit)", "(32-bit)", "(x64)", "(x86)", "x64"
    for (PCWSTR suf : {L"(64-bit)", L"(32-bit)", L"(x64)", L"(x86)", L" 64-bit", L" 32-bit", L" x64", L" x86"}) {
        size_t sl = wcslen(suf);
        if (s.size() > sl + 1 && LowerCaseStr(s.substr(s.size() - sl)) == LowerCaseStr(suf)) {
            s.resize(s.size() - sl);
            while (!s.empty() && iswspace(s.back())) s.pop_back();
        }
    }
    // Strip trailing version tokens like "5.2", "v3.11", "2025", "2026"
    for (int pass = 0; pass < 2; ++pass) {
        size_t sp = s.rfind(L' ');
        if (sp == std::wstring::npos || sp < 2) break;
        std::wstring_view tok = std::wstring_view(s).substr(sp + 1);
        if (tok.empty()) break;
        size_t start = (tok.front() == L'v' || tok.front() == L'V') ? 1 : 0;
        bool hasDigit = false, allVer = true;
        for (size_t i = start; i < tok.size(); ++i) {
            wchar_t c = tok[i];
            if (iswdigit(c)) hasDigit = true;
            else if (c != L'.' && c != L'-' && c != L'_') { allVer = false; break; }
        }
        if (hasDigit && allVer) {
            s.resize(sp);
            while (!s.empty() && iswspace(s.back())) s.pop_back();
        } else {
            break;
        }
    }
    return s;
}

std::wstring MatchPackIconForStackItem(StackEntry const& item) {
    // 1. Check explicit custom system icons first (Finder / File Explorer, Start, Recycle Bin)
    {
        std::wstring normName = NormalizeIconKey(item.cleanName);
        if ((normName == L"fileexplorer" || normName == L"explorer" || normName == L"finder") && HasFinderIcon()) {
            return ResolveCustomIconPath(g_settings.customFinder, ActiveIconPackIsDark());
        }
        if ((normName == L"start" || normName == L"startmenu") && HasStartIcon()) {
            return ResolveCustomIconPath(g_settings.customStart, ActiveIconPackIsDark());
        }
        if ((normName == L"recyclebin" || normName == L"trash") && HasTrashIcon()) {
            return ResolveCustomIconPath(g_settings.customTrash, ActiveIconPackIsDark());
        }
    }

    std::lock_guard lock(g_iconPackMutex);
    if (g_iconPackExact.empty() && g_iconPackDarkExact.empty() && g_iconPackAliasMap.empty()) return {};

    auto tryKey = [&](std::wstring_view cand) -> std::wstring {
        if (cand.empty()) return {};
        std::wstring norm = NormalizeIconKey(cand);
        if (norm.empty()) return {};
        if (auto it = g_iconPackAliasMap.find(norm); it != g_iconPackAliasMap.end()) {
            if (auto p = ResolvePackTargetLocked(it->second, -1); !p.empty()) return p;
        }
        return ResolvePackTargetLocked(cand, -1);
    };

    auto tryWithVariants = [&](std::wstring const& baseName) -> std::wstring {
        if (baseName.empty()) return {};
        if (auto p = tryKey(baseName); !p.empty()) return p;
        std::wstring noVer = StripTrailingVersionTokens(baseName);
        if (noVer != baseName) {
            if (auto p = tryKey(noVer); !p.empty()) return p;
        }
        std::wstring trimmed = LowerTrim(noVer);
        for (std::wstring_view pfx : {L"microsoft ", L"google ", L"mozilla ", L"adobe ", L"windows ", L"apple "}) {
            if (trimmed.size() > pfx.size() + 2 && trimmed.compare(0, pfx.size(), pfx) == 0) {
                if (auto p = tryKey(std::wstring_view(trimmed).substr(pfx.size())); !p.empty()) return p;
            }
        }
        for (std::wstring_view suf : {L" browser", L" desktop", L" app", L" preview", L" canary", L" beta", L" lite", L" studio"}) {
            if (trimmed.size() > suf.size() + 2 &&
                trimmed.compare(trimmed.size() - suf.size(), suf.size(), suf) == 0) {
                if (auto p = tryKey(std::wstring_view(trimmed).substr(0, trimmed.size() - suf.size())); !p.empty()) return p;
            }
        }
        // Also try common expanded names when .lnk is short (e.g. "Brave" -> "Brave Browser")
        for (PCWSTR addSuf : {L" browser", L" desktop", L" app"}) {
            if (auto p = tryKey(trimmed + addSuf); !p.empty()) return p;
        }
        return {};
    };

    if (auto p = tryWithVariants(item.cleanName); !p.empty()) return p;
    if (!item.name.empty() && item.name != item.cleanName) {
        if (auto p = tryWithVariants(item.name); !p.empty()) return p;
    }

    if (!item.isDir && item.fullPath.size() > 4) {
        std::wstring ext4 = LowerCaseStr(item.fullPath.substr(item.fullPath.size() - 4));
        if (ext4 == L".lnk") {
            std::wstring tgt = ResolveLnkTargetPath(item.fullPath);
            if (!tgt.empty()) {
                size_t sl = tgt.find_last_of(L"\\/");
                std::wstring exe = (sl != std::wstring::npos) ? tgt.substr(sl + 1) : tgt;
                if (exe.size() > 4 && LowerCaseStr(exe.substr(exe.size() - 4)) == L".exe") {
                    exe.resize(exe.size() - 4);
                }
                if (auto p = tryWithVariants(exe); !p.empty()) return p;
                if (sl != std::wstring::npos && sl > 0) {
                    size_t sl2 = tgt.find_last_of(L"\\/", sl - 1);
                    if (sl2 != std::wstring::npos && sl > sl2 + 1) {
                        std::wstring parentDir = tgt.substr(sl2 + 1, sl - sl2 - 1);
                        if (auto p = tryWithVariants(parentDir); !p.empty()) return p;
                    }
                }
            }
        } else if (ext4 == L".exe") {
            size_t sl = item.fullPath.find_last_of(L"\\/");
            std::wstring exe = (sl != std::wstring::npos) ? item.fullPath.substr(sl + 1) : item.fullPath;
            if (exe.size() > 4) exe.resize(exe.size() - 4);
            if (auto p = tryWithVariants(exe); !p.empty()) return p;
            if (sl != std::wstring::npos && sl > 0) {
                size_t sl2 = item.fullPath.find_last_of(L"\\/", sl - 1);
                if (sl2 != std::wstring::npos && sl > sl2 + 1) {
                    std::wstring parentDir = item.fullPath.substr(sl2 + 1, sl - sl2 - 1);
                    if (auto p = tryWithVariants(parentDir); !p.empty()) return p;
                }
            }
        }
    }
    return {};
}

inline bool UsePackStyleForStackEntry(StackEntry const& item, bool forcePackLookup) {
    if (forcePackLookup) return true;
    if (item.trayAppIdx >= 0) return g_settings.trayAppsCustomIcons;
    return g_settings.folderStackIconStyle == FolderStackIconStyle::Pack;
}

std::wstring MakeIconCacheKey(StackEntry const& item, bool darkFolderVar, bool forcePackLookup,
                              std::wstring& outCustomIconPath) {
    bool usePackStyle = UsePackStyleForStackEntry(item, forcePackLookup);
    std::wstring lowPath = LowerCaseStr(item.fullPath);
    outCustomIconPath.clear();
    if (auto it = g_settings.folderStackItemIcons.find(lowPath);
        it != g_settings.folderStackItemIcons.end()) {
        outCustomIconPath = it->second;
    }
    std::wstring packSig = ActiveIconPackIsDark()
                               ? (g_settings.iconPackFolderDark.empty() ? g_settings.iconPackFolder : g_settings.iconPackFolderDark)
                               : (g_settings.iconPackFolder.empty() ? g_settings.iconPackFolderDark : g_settings.iconPackFolder);
    return lowPath + L"|" + outCustomIconPath + L"|" + packSig + L"|" +
           (usePackStyle ? L"P" : L"W") +
           (g_settings.squircleIcons ? L"S" : L"N") +
           (ActiveIconPackIsDark() ? L"D" : L"L") +
           (darkFolderVar ? L"d" : L"l");
}

std::shared_ptr<CachedIconBmp> PeekItemIconPixelsShared(StackEntry const& item, bool darkFolderVar,
                                                        bool forcePackLookup = false) {
    std::wstring customIconPath;
    std::wstring cacheKey = MakeIconCacheKey(item, darkFolderVar, forcePackLookup, customIconPath);
    std::lock_guard lock(g_iconCacheMutex);
    auto it = g_iconCache.find(cacheKey);
    if (it == g_iconCache.end()) return nullptr;
    if (it->second) it->second->lastUsedSeq = ++g_iconCacheSeq;
    return it->second;
}

std::shared_ptr<CachedIconBmp> GetItemIconPixelsShared(StackEntry const& item, bool darkFolderVar,
                                                       bool forcePackLookup = false) {
    bool usePackStyle = UsePackStyleForStackEntry(item, forcePackLookup);
    std::wstring customIconPath;
    std::wstring cacheKey = MakeIconCacheKey(item, darkFolderVar, forcePackLookup, customIconPath);
    {
        std::lock_guard lock(g_iconCacheMutex);
        if (auto it = g_iconCache.find(cacheKey); it != g_iconCache.end()) {
            if (it->second) it->second->lastUsedSeq = ++g_iconCacheSeq;
            return it->second;
        }
    }

    auto res = std::make_shared<CachedIconBmp>();
    constexpr int kOutPx = 112;

    auto decodeCustomFile = [&](std::wstring const& fpath) -> bool {
        if (fpath.empty()) return false;
        int w = 0, h = 0;
        std::vector<BYTE> px;
        if (!LoadImagePixels(fpath, 192, w, h, px) || w <= 0 || h <= 0) return false;
        bool wrappedMismatched = false;
        if (g_settings.squircleIcons && g_settings.tileBackground && IsMismatchedCustomTileIcon(px, w, h)) {
            IconPixels sq = MakeSquircleIcon(px, w, h, 192);
            if (!sq.keepStock && sq.size > 0 && !sq.pixels.empty()) {
                px = std::move(sq.pixels);
                w = h = sq.size;
                wrappedMismatched = true;
            }
        }
        if (!wrappedMismatched) {
            if (g_settings.autoNormalizeSize) NormalizeIconPixels(px, w, h, 192);
            bool doRound = g_settings.packRoundness != PackRoundness::Off;
            bool doBorder = g_settings.iconPackBorder && g_settings.tileBorder != TileBorder::Off &&
                            g_settings.tileBorderStrength > 0;
            if (doRound || doBorder) ApplyPackIconShapeAndBorder(px, w, h, doRound, doBorder);
        }
        std::vector<BYTE> scaled;
        if (ScalePixelsWIC(px, w, h, kOutPx, kOutPx, scaled)) {
            res->w = res->h = kOutPx;
            res->pixels = std::move(scaled);
        } else {
            res->w = w; res->h = h;
            res->pixels = std::move(px);
        }
        return true;
    };

    bool loaded = false;
    if (!customIconPath.empty()) loaded = decodeCustomFile(customIconPath);

    if (!loaded && item.isDir && usePackStyle) {
        auto raw = MakeRawFolderPixels(192, darkFolderVar);
        if (!raw.empty()) {
            if (g_settings.squircleIcons) {
                std::vector<BYTE> facePx((size_t)192 * 192 * 4, 0);
                {
                    namespace gp = Gdiplus;
                    gp::Bitmap faceBmp(192, 192, 192 * 4, PixelFormat32bppPARGB, facePx.data());
                    gp::Bitmap fldBmp(192, 192, 192 * 4, PixelFormat32bppPARGB, raw.data());
                    gp::Graphics fg(&faceBmp);
                    fg.SetSmoothingMode(gp::SmoothingModeAntiAlias);
                    fg.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
                    gp::LinearGradientBrush bgBr(
                        gp::PointF(0, 0), gp::PointF(0, 192),
                        darkFolderVar ? gp::Color(255, 58, 63, 76) : gp::Color(255, 246, 249, 255),
                        darkFolderVar ? gp::Color(255, 38, 42, 54) : gp::Color(255, 224, 232, 246));
                    fg.FillRectangle(&bgBr, 0, 0, 192, 192);
                    fg.DrawImage(&fldBmp, gp::RectF(22.0f, 22.0f, 148.0f, 148.0f));
                }
                IconPixels sq = MakeSquircleIcon(std::move(facePx), 192, 192, kOutPx);
                if (!sq.keepStock && sq.size > 0 && !sq.pixels.empty()) {
                    res->w = res->h = sq.size;
                    res->pixels = std::move(sq.pixels);
                    loaded = true;
                }
            }
            if (!loaded) {
                std::vector<BYTE> scaled;
                if (ScalePixelsWIC(raw, 192, 192, kOutPx, kOutPx, scaled)) {
                    res->w = res->h = kOutPx;
                    res->pixels = std::move(scaled);
                    loaded = true;
                }
            }
        }
    }

    if (!loaded && !item.isDir && usePackStyle) {
        std::wstring packPath = MatchPackIconForStackItem(item);
        if (!packPath.empty()) loaded = decodeCustomFile(packPath);
    }

    if (!loaded) {
        int sw = 0, sh = 0;
        auto px = ShellIconPixels(item.fullPath, 96, sw, sh);
        if (!px.empty() && sw > 0 && sh > 0) {
            if (usePackStyle && g_settings.squircleIcons && !item.isDir) {
                IconPixels sq = MakeSquircleIcon(px, sw, sh, kOutPx);
                if (!sq.keepStock && sq.size > 0 && !sq.pixels.empty()) {
                    res->w = res->h = sq.size;
                    res->pixels = std::move(sq.pixels);
                    loaded = true;
                }
            }
            if (!loaded) {
                res->w = sw;
                res->h = sh;
                res->pixels = std::move(px);
                loaded = true;
            }
        }
    }

    if (loaded) {
        std::lock_guard lock(g_iconCacheMutex);
        constexpr size_t kMaxIconCache = 240;
        if (g_iconCache.size() >= kMaxIconCache) {
            std::vector<std::pair<uint64_t, std::wstring>> order;
            order.reserve(g_iconCache.size());
            for (auto const& kv : g_iconCache) {
                order.emplace_back(kv.second ? kv.second->lastUsedSeq : 0ULL, kv.first);
            }
            size_t evictCount = std::max<size_t>(1, order.size() / 4);
            std::nth_element(order.begin(), order.begin() + evictCount, order.end(),
                             [](auto const& a, auto const& b) { return a.first < b.first; });
            for (size_t i = 0; i < evictCount; ++i) g_iconCache.erase(order[i].second);
        }
        res->lastUsedSeq = ++g_iconCacheSeq;
        g_iconCache[cacheKey] = res;
        return res;
    }
    return nullptr;
}

CachedIconBmp GetItemIconPixels(StackEntry const& item, bool darkFolderVar) {
    auto sp = GetItemIconPixelsShared(item, darkFolderVar, false);
    return sp ? *sp : CachedIconBmp{};
}

struct StackGridMetrics {
    int cols = 5;
    int gapX = 6;
    int gapY = 6;
    int cellW = 88;
    int cellH = 92;
    int icSz = 48;
    int rowPitch = 98;
};

inline int EffectiveStackGridCardW(PopupState const& st, int colsHint) {
    int monW = std::max(320, (int)(st.monRect.right - st.monRect.left));
    int wantW = g_settings.folderStackCustomSize
                    ? std::clamp(g_settings.folderStackWidth, 260, 860)
                    : (colsHint == 5 ? 520 : 436);
    return std::min(monW - Sc(st, 24), Sc(st, (float)wantW));
}

inline int GridColsFor(PopupState const& st) {
    if (g_settings.folderStackCustomSize) {
        int monW = std::max(320, (int)(st.monRect.right - st.monRect.left));
        int cardW = std::min(monW - Sc(st, 24), Sc(st, (float)std::clamp(g_settings.folderStackWidth, 260, 860)));
        int listW = std::max(Sc(st, 160), cardW - Sc(st, 20));
        return std::clamp(listW / std::max(1, Sc(st, 86)), 2, 8);
    }
    return (st.allEntries.size() > 16) ? 5 : 4;
}

inline StackNameMode ActiveNamesMode(PopupState const& st) {
    if (st.slotIdx == kTrayAppsSlot) {
        return (g_settings.trayAppsNamesMode == StackNameMode::Sync)
                   ? g_settings.folderStackNamesMode
                   : g_settings.trayAppsNamesMode;
    }
    return g_settings.folderStackNamesMode;
}

inline bool IsFanActivelyScrolling(PopupState const& st, ULONGLONG now) {
    if (st.maxScrollY <= 0) return false;
    if (st.draggingScroll || st.gesturePanning) return true;
    if (st.lastWheelMs > 0 && now >= st.lastWheelMs && (now - st.lastWheelMs) < 190ULL) return true;
    if (std::fabs(st.targetScrollY - st.scrollYFloat) >= 0.35f) return true;
    if (std::fabs(st.scrollBounce) >= 0.15f || std::fabs(st.targetBounce) >= 0.15f) return true;
    return false;
}

inline StackGridMetrics ComputeStackGridMetrics(PopupState const& st, int cardWOverride = 0) {
    StackGridMetrics m;
    int defaultCols = (st.allEntries.size() > 16) ? 5 : 4;
    int cardW = (cardWOverride > 0) ? cardWOverride : EffectiveStackGridCardW(st, defaultCols);
    int listW = std::max(Sc(st, 160), cardW - Sc(st, 20));
    m.cols = g_settings.folderStackCustomSize
                 ? std::clamp(listW / std::max(1, Sc(st, 86)), 2, 8)
                 : defaultCols;
    m.gapX = Sc(st, 6);
    m.gapY = Sc(st, 6);
    m.cellW = std::max(Sc(st, 52), (listW - (m.cols - 1) * m.gapX) / std::max(1, m.cols));
    m.icSz = std::clamp(m.cellW - Sc(st, 18), Sc(st, 28), Sc(st, 48));
    bool hideNames = (ActiveNamesMode(st) == StackNameMode::Hidden);
    m.cellH = hideNames ? (m.icSz + Sc(st, 18)) : (m.icSz + Sc(st, 44));
    m.rowPitch = m.cellH + m.gapY;
    return m;
}

FolderStackView EffectiveViewFor(PopupState const& st) {
    if (st.slotIdx == kTrayAppsSlot) {
        FolderStackView tv = g_settings.trayAppsView;
        if (tv == FolderStackView::Auto) return FolderStackView::Fan;
        if (tv == FolderStackView::Fan && (!st.filterQuery.empty() || st.filterFocused)) return FolderStackView::Grid;
        return tv;
    }
    FolderStackView v = (st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackViews[st.slotIdx]
                                                        : FolderStackView::Auto;
    if (v == FolderStackView::List) return FolderStackView::List;
    if (st.forceGridFromFan || !st.filterQuery.empty() || st.filterFocused) return FolderStackView::Grid;
    if (!st.navStack.empty() && v == FolderStackView::Fan) return FolderStackView::Grid;
    if (v == FolderStackView::Auto) {
        if (st.navStack.empty() && !st.allEntries.empty() && st.allEntries.size() <= 7) {
            return FolderStackView::Fan;
        }
        return FolderStackView::Grid;
    }
    return v;
}

inline bool ShouldShowSearchBar(PopupState const& st) {
    return !st.isFanMode;
}

inline int StackHeaderH(PopupState const& st) {
    return st.navStack.empty() ? Sc(st, 10) : Sc(st, 38);
}

void SyncPopupScrollInfo(PopupState const& st);

void UpdateScrollBoundsForEntries(PopupState& st) {
    if (st.isFanMode) {
        int itemStep = Sc(st, 60);
        int contentH = (int)st.entries.size() * itemStep;
        int availH = std::max(itemStep, st.cardH);
        st.maxScrollY = std::max(0, contentH - availH);
        st.targetScrollY = std::clamp(st.targetScrollY, 0.0f, (float)st.maxScrollY);
        st.scrollYFloat = std::clamp(st.scrollYFloat, 0.0f, (float)st.maxScrollY);
        return;
    }
    FolderStackView view = EffectiveViewFor(st);
    int hdrH = StackHeaderH(st);
    int searchH = st.searchBarShown ? Sc(st, 36) : 0;
    int padB = Sc(st, 12);
    int availH = std::max(Sc(st, 40), st.cardH - hdrH - searchH - padB);
    int contentH = 0;
    if (view == FolderStackView::List) {
        int rowH = Sc(st, 38);
        contentH = st.entries.empty() ? Sc(st, 68) : ((int)st.entries.size() * rowH + Sc(st, 8));
    } else {
        auto gm = ComputeStackGridMetrics(st, st.cardW);
        int rows = st.entries.empty() ? 0 : (((int)st.entries.size() + gm.cols - 1) / gm.cols);
        contentH = st.entries.empty() ? Sc(st, 72) : (rows * gm.cellH + std::max(0, rows - 1) * gm.gapY + Sc(st, 10));
    }
    st.maxScrollY = std::max(0, contentH - availH);
    st.targetScrollY = std::clamp(st.targetScrollY, 0.0f, (float)st.maxScrollY);
    st.scrollYFloat = std::clamp(st.scrollYFloat, 0.0f, (float)st.maxScrollY);
}

void ApplyStackFilter(PopupState& st, bool resetScrollAndSelection) {
    std::wstring q = LowerCaseStr(st.filterQuery);
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    while (!q.empty() && iswspace(q.back())) q.pop_back();

    st.entries.clear();
    if (q.empty()) {
        st.entries = st.allEntries;
    } else {
        // Split query into whitespace-separated tokens (all tokens must match)
        std::vector<std::wstring> tokens;
        size_t pos = 0;
        while (pos < q.size()) {
            while (pos < q.size() && iswspace(q[pos])) pos++;
            size_t end = pos;
            while (end < q.size() && !iswspace(q[end])) end++;
            if (end > pos) tokens.push_back(q.substr(pos, end - pos));
            pos = end;
        }
        struct ScoredIdx { int score; size_t idx; };
        std::vector<ScoredIdx> matches;
        matches.reserve(st.allEntries.size());
        for (size_t i = 0; i < st.allEntries.size(); ++i) {
            auto const& e = st.allEntries[i];
            std::wstring lowName = LowerCaseStr(e.cleanName);
            std::wstring lowExt = LowerCaseStr(e.extLabel);
            int totalScore = 0;
            bool ok = true;
            for (auto const& tok : tokens) {
                size_t p = lowName.find(tok);
                if (p != std::wstring::npos) {
                    if (p == 0) totalScore += 300;
                    else if (!iswalnum(lowName[p - 1])) totalScore += 200;
                    else totalScore += 100;
                } else if (lowExt.find(tok) != std::wstring::npos) {
                    totalScore += 40;
                } else {
                    ok = false;
                    break;
                }
            }
            if (ok) matches.push_back({totalScore, i});
        }
        std::stable_sort(matches.begin(), matches.end(), [](ScoredIdx const& a, ScoredIdx const& b) {
            return a.score > b.score;
        });
        st.entries.reserve(matches.size());
        for (auto const& m : matches) st.entries.push_back(st.allEntries[m.idx]);
    }

    if (resetScrollAndSelection) {
        st.scrollYFloat = st.targetScrollY = 0.0f;
        st.selectedIdx = (!q.empty() && !st.entries.empty()) ? 0 : -1;
        st.hoverArea = HitArea::None;
        st.hoverIdx = -1;
    } else if (st.selectedIdx >= (int)st.entries.size()) {
        st.selectedIdx = st.entries.empty() ? -1 : (int)st.entries.size() - 1;
    }
    UpdateScrollBoundsForEntries(st);
    SyncPopupScrollInfo(st);
}

void PopulateEntries(PopupState& st) {
    st.allEntries.clear();
    st.entries.clear();
    if (st.slotIdx == kTrayAppsSlot) {
        std::lock_guard lk(g_trayAppsSnapMutex);
        for (int i = 0; i < (int)g_trayAppsSnap.size(); ++i) {
            auto const& ta = g_trayAppsSnap[i];
            StackEntry se;
            se.name = ta.name;
            se.cleanName = ta.cleanName;
            se.fullPath = !ta.exePath.empty() ? ta.exePath : (L"trayapp://" + std::to_wstring(i) + L"/" + ta.cleanName);
            se.extLabel = L"Running";
            se.isDir = false;
            se.trayAppIdx = i;
            st.allEntries.push_back(std::move(se));
        }
        ApplyStackFilter(st, true);
        return;
    }
    if (st.slotIdx == kTrayAppsSlot || st.slotIdx >= g_settings.FolderStackCount()) return;

    auto addFolderContents = [&](std::wstring const& folderPath) {
        std::wstring pattern = folderPath + L"\\*";
        WIN32_FIND_DATAW fd{};
        HANDLE hf = FindFirstFileW(pattern.c_str(), &fd);
        if (hf == INVALID_HANDLE_VALUE) return;
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
            bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            uint64_t mt = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) |
                          fd.ftLastWriteTime.dwLowDateTime;
            std::wstring full = folderPath + L"\\" + fd.cFileName;
            std::wstring clean = CleanItemDisplayName(fd.cFileName, isDir);
            std::wstring lowFull = LowerCaseStr(full);
            if (auto nit = g_settings.folderStackItemNames.find(lowFull);
                nit != g_settings.folderStackItemNames.end() && !nit->second.empty()) {
                clean = nit->second;
            }
            bool hasCust = g_settings.folderStackItemIcons.count(lowFull) > 0;
            st.allEntries.push_back({fd.cFileName, clean, full, ExtTypeLabel(fd.cFileName, isDir),
                                     mt, isDir, false, hasCust});
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    };

    if (!st.navStack.empty()) {
        addFolderContents(st.navStack.back());
    } else {
        auto customList = SplitPipeList(g_settings.folderStackItems[st.slotIdx]);
        std::wstring const& primaryDir = g_settings.folderStackPaths[st.slotIdx];
        if (!customList.empty()) {
            auto pushPath = [&](std::wstring const& p, bool customFlag) {
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return;
                bool isDir = (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                uint64_t mt = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                              fad.ftLastWriteTime.dwLowDateTime;
                size_t sl = p.find_last_of(L"\\/");
                std::wstring leaf = (sl != std::wstring::npos && sl + 1 < p.size()) ? p.substr(sl + 1) : p;
                std::wstring clean = CleanItemDisplayName(leaf, isDir);
                std::wstring lowP2 = LowerCaseStr(p);
                if (auto nit = g_settings.folderStackItemNames.find(lowP2);
                    nit != g_settings.folderStackItemNames.end() && !nit->second.empty()) {
                    clean = nit->second;
                }
                bool hasCust = g_settings.folderStackItemIcons.count(lowP2) > 0;
                st.allEntries.push_back({leaf, clean, p, ExtTypeLabel(leaf, isDir), mt, isDir, customFlag, hasCust});
            };
            if (!primaryDir.empty()) {
                std::wstring lowP = LowerCaseStr(primaryDir);
                bool dup = false;
                for (auto const& ci : customList) {
                    if (LowerCaseStr(ci) == lowP) { dup = true; break; }
                }
                if (!dup) pushPath(primaryDir, false);
            }
            for (auto const& ci : customList) pushPath(ci, true);
        } else if (!primaryDir.empty()) {
            addFolderContents(primaryDir);
        }
    }

    auto isCustomMixedRoot = st.navStack.empty() && !g_settings.folderStackItems[st.slotIdx].empty();
    if (!isCustomMixedRoot || st.sortOverrideOnCustom) {
        bool rev = st.sortReversed;
        FolderStackSort mode = (st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSorts[st.slotIdx] : FolderStackSort::Recent;
        std::sort(st.allEntries.begin(), st.allEntries.end(), [mode, rev](StackEntry const& a, StackEntry const& b) {
            if (mode == FolderStackSort::Recent) {
                if (a.mtime != b.mtime) return rev ? (a.mtime < b.mtime) : (a.mtime > b.mtime);
                return _wcsicmp(a.cleanName.c_str(), b.cleanName.c_str()) < 0;
            }
            if (a.isDir != b.isDir) return a.isDir > b.isDir;
            if (mode == FolderStackSort::Type) {
                int tc = _wcsicmp(a.extLabel.c_str(), b.extLabel.c_str());
                if (tc != 0) return rev ? (tc > 0) : (tc < 0);
            }
            int nc = _wcsicmp(a.cleanName.c_str(), b.cleanName.c_str());
            return rev ? (nc > 0) : (nc < 0);
        });
    }
    ApplyStackFilter(st, false);
}

void ResortEntriesInPlace(PopupState& st) {
    bool rev = st.sortReversed;
    FolderStackSort mode = (st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSorts[st.slotIdx] : FolderStackSort::Recent;
    std::sort(st.allEntries.begin(), st.allEntries.end(), [mode, rev](StackEntry const& a, StackEntry const& b) {
        if (mode == FolderStackSort::Recent) {
            if (a.mtime != b.mtime) return rev ? (a.mtime < b.mtime) : (a.mtime > b.mtime);
            return _wcsicmp(a.cleanName.c_str(), b.cleanName.c_str()) < 0;
        }
        if (a.isDir != b.isDir) return a.isDir > b.isDir;
        if (mode == FolderStackSort::Type) {
            int tc = _wcsicmp(a.extLabel.c_str(), b.extLabel.c_str());
            if (tc != 0) return rev ? (tc > 0) : (tc < 0);
        }
        int nc = _wcsicmp(a.cleanName.c_str(), b.cleanName.c_str());
        return rev ? (nc > 0) : (nc < 0);
    });
    ApplyStackFilter(st, true);
}

void ComputeLayout(PopupState& st) {
    FolderStackView view = EffectiveViewFor(st);
    st.isFanMode = (view == FolderStackView::Fan && !st.allEntries.empty() &&
                    st.filterQuery.empty() && !st.filterFocused);
    st.searchBarShown = ShouldShowSearchBar(st);
    st.shadowPad = Sc(st, 22);
    int monW = std::max(320, (int)(st.monRect.right - st.monRect.left));
    int monH = std::max(240, (int)(st.monRect.bottom - st.monRect.top));
    int dockGap = Sc(st, 10);

    int userOffX = Sc(st, (float)std::clamp(g_settings.folderStackOffsetX, -400, 400));
    int userOffY = Sc(st, (float)std::clamp(g_settings.folderStackOffsetY, -200, 300));

    if (st.isFanMode) {
        int itemStep = Sc(st, 60);
        int maxSlotsFit = std::max(1, std::min(7, (int)(monH * 0.72f) / std::max(1, itemStep)));
        int visSlots = std::clamp((int)st.entries.size(), 1, maxSlotsFit);
        int fanH = visSlots * itemStep;
        int fanW = Sc(st, 316);

        st.cardW = fanW;
        st.cardH = fanH;
        st.winW = fanW + st.shadowPad * 2;
        st.winH = fanH + st.shadowPad * 2;
        st.cardX = st.shadowPad;
        st.cardY = st.shadowPad;

        st.fanLabelsLeft = (st.anchorCx > (st.monRect.left + st.monRect.right) / 2);
        int iconLocalX = st.fanLabelsLeft ? (st.cardX + st.cardW - Sc(st, 42))
                                          : (st.cardX + Sc(st, 42));
        st.winX = st.anchorCx - iconLocalX + userOffX;
        st.winY = st.dockTopY - dockGap - (st.cardY + st.cardH) - userOffY;
        st.winX = std::clamp(st.winX, (int)st.monRect.left - st.shadowPad + Sc(st, 8),
                             std::max((int)st.monRect.left - st.shadowPad + Sc(st, 8),
                                      (int)st.monRect.right - st.winW + st.shadowPad - Sc(st, 8)));
        st.winY = std::clamp(st.winY, (int)st.monRect.top - st.shadowPad + Sc(st, 8),
                             std::max((int)st.monRect.top - st.shadowPad + Sc(st, 8),
                                      (int)st.monRect.bottom - st.winH + st.shadowPad - Sc(st, 8)));
        st.listRc = {st.cardX, st.cardY, st.cardX + st.cardW, st.cardY + st.cardH};
        {
            std::lock_guard lk(g_openCardMu);
            g_openCardScreen = {st.winX + st.cardX, st.winY + st.cardY,
                                st.winX + st.cardX + st.cardW, st.winY + st.cardY + st.cardH};
        }
        UpdateScrollBoundsForEntries(st);
        return;
    }

    int hdrH = StackHeaderH(st);
    int searchH = st.searchBarShown ? Sc(st, 36) : 0;
    int padB = Sc(st, 12);
    int monCardCap = std::max(Sc(st, 180), (int)(monH * 0.74f));
    int maxCardH = g_settings.folderStackCustomSize
                       ? std::min(monCardCap, Sc(st, (float)std::clamp(g_settings.folderStackHeight, 180, 680)))
                       : std::clamp((int)(monH * 0.64f), Sc(st, 240), Sc(st, 540));
    int maxListH = std::max(Sc(st, 64), maxCardH - hdrH - searchH - padB);
    size_t layoutCount = st.allEntries.size();

    if (view == FolderStackView::List) {
        int wantListW = g_settings.folderStackCustomSize
                            ? std::clamp(g_settings.folderStackWidth, 260, 860)
                            : 376;
        int cardW = std::min(monW - Sc(st, 24), Sc(st, (float)wantListW));
        int rowH = Sc(st, 38);
        int topPad = Sc(st, 4);
        int minRows = g_settings.folderStackCustomSize ? 2 : 3;
        int maxVisRows = std::max(minRows, (maxListH - topPad) / std::max(1, rowH));
        int visRows = (layoutCount == 0) ? 2 : std::min((int)layoutCount, maxVisRows);
        int listH = (layoutCount == 0) ? Sc(st, 68) : (visRows * rowH + topPad);
        st.cardW = cardW;
        st.cardH = std::max(Sc(st, 128), hdrH + searchH + listH + padB);
    } else {
        int defaultCols = (st.allEntries.size() > 16) ? 5 : 4;
        int cardW = EffectiveStackGridCardW(st, defaultCols);
        auto gm = ComputeStackGridMetrics(st, cardW);
        int rows = (layoutCount == 0) ? 0 : (((int)layoutCount + gm.cols - 1) / gm.cols);
        int topPad = Sc(st, 4);
        int minRows = g_settings.folderStackCustomSize ? 1 : 2;
        int maxVisRows = std::max(minRows, (maxListH - topPad + gm.gapY) / std::max(1, gm.rowPitch));
        int visRows = (rows == 0) ? 1 : std::min(rows, maxVisRows);
        int listH = (rows == 0) ? Sc(st, 72) : (visRows * gm.cellH + std::max(0, visRows - 1) * gm.gapY + topPad * 2);
        st.cardW = cardW;
        st.cardH = std::max(Sc(st, 124), hdrH + searchH + listH + padB);
    }

    st.winW = st.cardW + st.shadowPad * 2;
    st.winH = st.cardH + st.shadowPad * 2;
    st.cardX = st.shadowPad;
    st.cardY = st.shadowPad;
    st.winX = st.anchorCx - st.winW / 2 + userOffX;
    st.winY = st.dockTopY - dockGap - (st.cardY + st.cardH) - userOffY;
    st.winX = std::clamp(st.winX, (int)st.monRect.left - st.shadowPad + Sc(st, 8),
                         std::max((int)st.monRect.left - st.shadowPad + Sc(st, 8),
                                  (int)st.monRect.right - st.winW + st.shadowPad - Sc(st, 8)));
    st.winY = std::clamp(st.winY, (int)st.monRect.top - st.shadowPad + Sc(st, 8),
                         std::max((int)st.monRect.top - st.shadowPad + Sc(st, 8),
                                  (int)st.monRect.bottom - st.winH + st.shadowPad - Sc(st, 8)));
    {
        std::lock_guard lk(g_openCardMu);
        g_openCardScreen = {st.winX + st.cardX, st.winY + st.cardY,
                            st.winX + st.cardX + st.cardW, st.winY + st.cardY + st.cardH};
    }
    UpdateScrollBoundsForEntries(st);
}

struct StackThemeInfo {
    Look lk{};
    Color fillCol{};
    bool isLight = false;
    bool dark = true;
    bool solidMode = false;
};

StackThemeInfo ResolveStackTheme(PopupState const& st, BgImageSpec const* bgImg = nullptr) {
    StackThemeInfo ti;
    ti.lk = StackLook();
    bool syncedGlobalSolid = g_powerSaverActive.load(std::memory_order_relaxed) ||
                             (g_settings.stackLook.background == Background::Sync && !IsGlobalGlass());
    if (syncedGlobalSolid) {
        ti.lk.blur = 0;
        ti.solidMode = true;
    } else {
        ti.solidMode = (ti.lk.background != Background::None && ti.lk.blur <= 0);
    }
    ti.fillCol = LookFill(ti.lk, st.sysLight, ti.isLight);
    if (bgImg && bgImg->Active() && (bgImg->solid || bgImg->opacity >= 45)) {
        bool imgLight = ti.isLight;
        if (SampleBgImageIsLight(*bgImg, (float)st.cardW / (float)std::max(1, st.cardH), imgLight)) {
            ti.isLight = imgLight;
        }
    }
    ti.dark = !ti.isLight;
    return ti;
}

void CaptureAndBlurBackdrop(PopupState& st, RECT const* customScreenRect = nullptr) {
    st.bgValid = false;
    st.bgBlurred.clear();
    auto th = ResolveStackTheme(st);
    Look const& lk = th.lk;
    if (th.solidMode || lk.background == Background::None) return;

    int sx = customScreenRect ? (int)customScreenRect->left : (st.winX + st.cardX);
    int sy = customScreenRect ? (int)customScreenRect->top  : (st.winY + st.cardY);
    int ex = customScreenRect ? (int)customScreenRect->right : (st.winX + st.cardX + st.cardW);
    int ey = customScreenRect ? (int)customScreenRect->bottom : (st.winY + st.cardY + st.cardH);
    sx = std::max((int)st.monRect.left, sx);
    sy = std::max((int)st.monRect.top, sy);
    ex = std::min((int)st.monRect.right, ex);
    ey = std::min((int)st.monRect.bottom, ey);
    int bw = ex - sx;
    int bh = ey - sy;
    if (bw <= 4 || bh <= 4) return;

    HDC scrDC = GetDC(nullptr);
    if (!scrDC) return;
    HDC memDC = CreateCompatibleDC(scrDC);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = bw;
    bi.bmiHeader.biHeight = -bh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib && bits) {
        HGDIOBJ oldBmp = SelectObject(memDC, dib);
        BitBlt(memDC, 0, 0, bw, bh, scrDC, sx, sy, SRCCOPY);
        SelectObject(memDC, oldBmp);

        uint32_t const* p32 = static_cast<uint32_t const*>(bits);
        size_t totPx = (size_t)bw * bh;
        uint64_t h = 1469598103934665603ULL;
        for (size_t i = 0; i < totPx; i += 43) {
            h ^= (p32[i] & 0x00F8F8F8u);
            h *= 1099511628211ULL;
        }
        st.lastBgHash = h;

        // Crisp 2x downsample + glassBlur when Liquid Glass is active so bent rims refract recognizable details!
        bool lgActive = (g_settings.glassStyle != GlassStyle::Off && !th.solidMode);
        int ds = lgActive ? 2 : 4;
        int hw = std::max(4, bw / ds);
        int hh = std::max(4, bh / ds);
        st.bgBlurred.resize((size_t)hw * hh * 4);
        BYTE const* src = (BYTE const*)bits;
        int satMul = lgActive ? std::clamp(g_settings.glassVibrancy, 100, 155) : 116;
        for (int y = 0; y < hh; ++y) {
            int y0 = std::min(bh - 1, y * ds);
            int y1 = std::min(bh - 1, y0 + (ds / 2));
            BYTE const* r0 = src + (size_t)y0 * bw * 4;
            BYTE const* r1 = src + (size_t)y1 * bw * 4;
            BYTE* dst = st.bgBlurred.data() + (size_t)y * hw * 4;
            for (int x = 0; x < hw; ++x) {
                int x0 = std::min(bw - 1, x * ds) * 4;
                int x1 = std::min(bw - 1, x * ds + (ds / 2)) * 4;
                int b = (r0[x0 + 0] + r0[x1 + 0] + r1[x0 + 0] + r1[x1 + 0]) >> 2;
                int g = (r0[x0 + 1] + r0[x1 + 1] + r1[x0 + 1] + r1[x1 + 1]) >> 2;
                int r = (r0[x0 + 2] + r0[x1 + 2] + r1[x0 + 2] + r1[x1 + 2]) >> 2;
                int luma = (r * 77 + g * 150 + b * 29) >> 8;
                b = std::clamp(luma + ((b - luma) * satMul) / 100, 0, 255);
                g = std::clamp(luma + ((g - luma) * satMul) / 100, 0, 255);
                r = std::clamp(luma + ((r - luma) * satMul) / 100, 0, 255);
                dst[x * 4 + 0] = (BYTE)b;
                dst[x * 4 + 1] = (BYTE)g;
                dst[x * 4 + 2] = (BYTE)r;
                dst[x * 4 + 3] = 255;
            }
        }

        BgImageSpec bgImg = EffectiveStackBgImage();
        bool wantBlur = !bgImg.Active() || bgImg.WantBackdropBlur();
        float blurPct = wantBlur
                            ? (bgImg.Active() ? bgImg.EffectiveBackdropBlur(lgActive ? g_settings.glassBlur : lk.blur)
                                              : (float)(lgActive ? g_settings.glassBlur : lk.blur))
                            : 0.0f;
        int blurR = 0;
        if (blurPct > 0.5f) {
            blurR = lgActive
                        ? std::clamp((int)std::lround((1.0f + blurPct * 0.08f) * st.dpiScale), 1, 10)
                        : std::clamp((int)std::lround((2.5f + blurPct * 0.09f) * st.dpiScale), 2, 14);
        }
        if (blurR > 0) FastBoxBlurPbgra(st.bgBlurred, hw, hh, blurR);

        int capPct = EffectiveStackBrightnessLimit();
        if (capPct < 100 && wantBlur) {
            BYTE maxV = (BYTE)std::clamp((int)std::lround(capPct * 255.0f / 100.0f), 10, 255);
            for (size_t i = 0; i < st.bgBlurred.size(); i += 4) {
                if (st.bgBlurred[i + 0] > maxV) st.bgBlurred[i + 0] = maxV;
                if (st.bgBlurred[i + 1] > maxV) st.bgBlurred[i + 1] = maxV;
                if (st.bgBlurred[i + 2] > maxV) st.bgBlurred[i + 2] = maxV;
            }
        }
        st.bgW = hw;
        st.bgH = hh;
        st.bgSrcW = bw;
        st.bgSrcH = bh;
        st.bgScreenX = sx;
        st.bgScreenY = sy;
        st.bgValid = true;
        st.staticCardValid = false;
    }
    if (dib) DeleteObject(dib);
    DeleteDC(memDC);
    ReleaseDC(nullptr, scrDC);
}

void AddRoundPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float maxR = std::max(0.5f, std::min(w, h) * 0.5f);
    float rr = std::clamp(r, 0.5f, maxR);
    float d = rr * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void DrawStackShadow(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, float sc, bool dark) {
    namespace gp = Gdiplus;
    int steps = 9;
    float maxSpread = 12.0f * sc;
    float maxDrop = 7.0f * sc;
    float baseA = dark ? 15.0f : 5.5f;
    for (int i = steps; i >= 1; --i) {
        float frac = (float)i / (float)steps;
        float sp = maxSpread * frac;
        float dy = maxDrop * frac;
        int a = std::clamp((int)std::lround(baseA * (1.0f - frac * 0.72f)), 1, 60);
        gp::GraphicsPath p;
        AddRoundPath(p, x - sp * 0.5f, y + dy - sp * 0.25f, w + sp, h + sp * 0.75f, r + sp * 0.35f);
        gp::SolidBrush br(gp::Color((BYTE)a, 0, 0, 0));
        g.FillPath(&br, &p);
    }
}

void CopyTextToClipboardPopup(HWND owner, std::wstring const& text) {
    if (text.empty() || !OpenClipboard(owner)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(hg)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(hg);
            if (!SetClipboardData(CF_UNICODETEXT, hg)) GlobalFree(hg);
        } else {
            GlobalFree(hg);
        }
    }
    CloseClipboard();
}

std::wstring PathLeafName(std::wstring const& p) {
    std::wstring s = p;
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t sl = s.find_last_of(L"\\/");
    return (sl != std::wstring::npos && sl + 1 < s.size()) ? s.substr(sl + 1) : s;
}

void PrewarmVisibleIcons(PopupState& st) {
    auto th = ResolveStackTheme(st);
    bool darkFolderVar = ResolveDarkVariant(g_settings.folderVariant, th.isLight);
    size_t lim = std::min<size_t>(st.entries.size(), st.isFanMode ? 7 : 25);
    for (size_t i = 0; i < lim; ++i) {
        GetItemIconPixelsShared(st.entries[i], darkFolderVar, false);
    }
}

std::mutex g_popupIconQMutex;
std::unordered_set<std::wstring> g_popupIconInFlight;
std::atomic<int> g_popupIconWorkers = 0;

void QueuePopupIconLoad(HWND hwnd, StackEntry const& item, bool darkFolderVar) {
    if (!hwnd || g_unloading) return;
    std::wstring dummyCustom;
    std::wstring key = MakeIconCacheKey(item, darkFolderVar, false, dummyCustom);
    {
        std::lock_guard lk(g_popupIconQMutex);
        if (!g_popupIconInFlight.insert(key).second) return;
    }
    if (g_popupIconWorkers.load() >= 4) {
        std::lock_guard lk(g_popupIconQMutex);
        g_popupIconInFlight.erase(key);
        return;
    }
    struct PopupIconJob { HWND hwnd; StackEntry item; bool darkVar; std::wstring key; };
    auto* job = new PopupIconJob{hwnd, item, darkFolderVar, std::move(key)};
    g_popupIconWorkers.fetch_add(1);
    if (!SpawnDetachedWorker([](LPVOID p) -> DWORD {
        std::unique_ptr<PopupIconJob> j((PopupIconJob*)p);
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        GetItemIconPixelsShared(j->item, j->darkVar, false);
        if (SUCCEEDED(hr)) CoUninitialize();
        {
            std::lock_guard lk(g_popupIconQMutex);
            g_popupIconInFlight.erase(j->key);
        }
        g_popupIconWorkers.fetch_sub(1);
        if (!g_unloading && IsWindow(j->hwnd)) PostMessageW(j->hwnd, kMsgIconLoaded, 0, 0);
        return 0;
    }, job)) {
        {
            std::lock_guard lk(g_popupIconQMutex);
            g_popupIconInFlight.erase(job->key);
        }
        g_popupIconWorkers.fetch_sub(1);
        delete job;
    }
}

// Shared CPU Liquid Glass Rim Refraction + Chromatic Prism Dispersion + Vibrancy (syncs Spotlight, AI Card, Folder Stack & Fan Pills!)
bool FillLiquidGlassRoundedSurface(Gdiplus::Graphics& g, Gdiplus::GraphicsPath const& clipPath,
                                   float x, float y, float w, float h, float r, float dpiScale,
                                   BYTE const* bgBlurred, int bgW, int bgH, int bgSrcW, int bgSrcH,
                                   int bgOffX, int bgOffY, bool dark, bool solidMode,
                                   int liquidOverride = 0) {
    namespace gp = Gdiplus;
    if (solidMode || liquidOverride < 0 ||
        (liquidOverride == 0 && g_settings.glassStyle == GlassStyle::Off) ||
        !bgBlurred || bgW <= 2 || bgH <= 2 || bgSrcW <= 2 || bgSrcH <= 2 || w < 12.0f || h < 12.0f) {
        return false;
    }
    int bw = std::clamp((int)std::ceil(w), 12, 1600);
    int bh = std::clamp((int)std::ceil(h), 12, 1200);
    // Compute at crisp 1/2 resolution for large cards (>320px) and 1:1 for pills/bars -> fast & silky!
    int ds = (bw > 320 || bh > 320) ? 2 : 1;
    int lw = std::max(8, (bw + ds - 1) / ds);
    int lh = std::max(8, (bh + ds - 1) / ds);
    thread_local std::vector<BYTE> s_lgPx;
    size_t needBytes = (size_t)lw * lh * 4;
    if (s_lgPx.size() < needBytes) s_lgPx.resize(needBytes);
    else if (s_lgPx.capacity() > (4u << 20) && needBytes < (1u << 20)) {
        std::vector<BYTE>(needBytes).swap(s_lgPx);
    }
    std::vector<BYTE>& px = s_lgPx;

    float halfW = w * 0.5f, halfH = h * 0.5f;
    float rad = std::min(r, std::min(halfW, halfH));
    float innerW = std::max(0.0f, halfW - rad);
    float innerH = std::max(0.0f, halfH - rad);
    float maxDepth = std::max(1.0f, std::min(halfW, halfH) * 0.92f);
    float depth = std::clamp(g_settings.glassDepth * dpiScale, std::min(6.0f, maxDepth), maxDepth);
    float invDepth = 1.0f / std::max(0.001f, depth);
    float strength = std::clamp(g_settings.glassStrength, 0.25f, 1.5f);
    float dispPx = std::clamp(g_settings.glassDispersion / 100.0f, 0.0f, 1.0f) * 5.2f * dpiScale * strength;
    float vib = std::clamp(g_settings.glassVibrancy / 100.0f, 1.0f, 1.55f);
    bool doVib = (vib > 1.01f);
    int vib256 = (int)std::lround(vib * 256.0f);
    GlassStyle gs = (g_settings.glassStyle != GlassStyle::Off && g_settings.glassStyle != GlassStyle::Sync)
                        ? g_settings.glassStyle : GlassStyle::Lens;

    float sxScale = (float)bgW / (float)bgSrcW;
    float syScale = (float)bgH / (float)bgSrcH;
    int32_t stepX16 = (int32_t)std::lround((double)ds * (double)sxScale * 65536.0);
    int32_t maxBx16 = (bgW - 2) * 65536 + 65535;
    int32_t maxBy16 = (bgH - 2) * 65536 + 65535;

    // Conservative interior box where distIn >= depth is guaranteed (zero SDF/sqrt/dispersion needed!)
    float safeRim = std::max(depth, rad) + 1.0f;
    float flatHalfW = halfW - safeRim;
    float flatHalfH = halfH - safeRim;
    int flatY0 = (flatHalfH > 2.0f) ? std::clamp((int)std::ceil((halfH - flatHalfH) / (float)ds), 0, lh) : lh;
    int flatY1 = (flatHalfH > 2.0f) ? std::clamp((int)std::floor((halfH + flatHalfH) / (float)ds), 0, lh) : 0;
    int flatX0 = (flatHalfW > 2.0f) ? std::clamp((int)std::ceil((halfW - flatHalfW) / (float)ds), 0, lw) : lw;
    int flatX1 = (flatHalfW > 2.0f) ? std::clamp((int)std::floor((halfW + flatHalfW) / (float)ds), 0, lw) : 0;

    auto sampleBg = [&](float sxScreen, float syScreen, float& outB, float& outG, float& outR) {
        float bx = std::clamp((sxScreen - (float)bgOffX) * sxScale, 0.0f, (float)(bgW - 1));
        float by = std::clamp((syScreen - (float)bgOffY) * syScale, 0.0f, (float)(bgH - 1));
        int x0 = (int)bx, y0 = (int)by;
        int x1 = std::min(bgW - 1, x0 + 1), y1 = std::min(bgH - 1, y0 + 1);
        float fx = bx - x0, fy = by - y0;
        float w00 = (1.0f - fx) * (1.0f - fy), w10 = fx * (1.0f - fy);
        float w01 = (1.0f - fx) * fy, w11 = fx * fy;
        BYTE const* p00 = bgBlurred + ((size_t)y0 * bgW + x0) * 4;
        BYTE const* p10 = bgBlurred + ((size_t)y0 * bgW + x1) * 4;
        BYTE const* p01 = bgBlurred + ((size_t)y1 * bgW + x0) * 4;
        BYTE const* p11 = bgBlurred + ((size_t)y1 * bgW + x1) * 4;
        outB = p00[0]*w00 + p10[0]*w10 + p01[0]*w01 + p11[0]*w11;
        outG = p00[1]*w00 + p10[1]*w10 + p01[1]*w01 + p11[1]*w11;
        outR = p00[2]*w00 + p10[2]*w10 + p01[2]*w01 + p11[2]*w11;
    };

    for (int py = 0; py < lh; ++py) {
        float ly = ((float)py + 0.5f) * (float)ds;
        float qy = ly - halfH;
        float ay = std::fabs(qy) - innerH;
        bool inFlatY = (py >= flatY0 && py < flatY1 && flatX0 < flatX1);

        int by0 = 0;
        unsigned int wy = 0, iwy = 256;
        BYTE const* bRow0 = nullptr;
        BYTE const* bRow1 = nullptr;
        if (inFlatY) {
            int64_t fy64 = (int64_t)std::llround(((double)(y + ly) - (double)bgOffY) * (double)syScale * 65536.0);
            int32_t fy = (fy64 < 0) ? 0 : ((fy64 > maxBy16) ? maxBy16 : (int32_t)fy64);
            by0 = fy >> 16;
            wy = (unsigned int)((fy >> 8) & 0xFF);
            iwy = 256u - wy;
            bRow0 = bgBlurred + (size_t)by0 * bgW * 4;
            bRow1 = bRow0 + (size_t)bgW * 4;
        }

        BYTE* rowDst = px.data() + (size_t)py * lw * 4;
        for (int pxI = 0; pxI < lw; ++pxI) {
            // Fast integer bilinear interior span (no SDF, no sqrt, no dispersion, no specular!)
            if (inFlatY && pxI == flatX0) {
                int64_t fx64 = (int64_t)std::llround(((double)(x + ((float)flatX0 + 0.5f) * (float)ds) - (double)bgOffX) * (double)sxScale * 65536.0);
                for (; pxI < flatX1; ++pxI, fx64 += stepX16) {
                    int32_t fx = (fx64 < 0) ? 0 : ((fx64 > maxBx16) ? maxBx16 : (int32_t)fx64);
                    int bx0 = (fx >> 16) * 4;
                    unsigned int wx = (unsigned int)((fx >> 8) & 0xFF);
                    unsigned int iwx = 256u - wx;
                    unsigned int w00 = (iwx * iwy) >> 8;
                    unsigned int w10 = (wx  * iwy) >> 8;
                    unsigned int w01 = (iwx * wy)  >> 8;
                    unsigned int w11 = 256u - w00 - w10 - w01;
                    int bI = (int)((bRow0[bx0 + 0] * w00 + bRow0[bx0 + 4] * w10 +
                                    bRow1[bx0 + 0] * w01 + bRow1[bx0 + 4] * w11) >> 8);
                    int gI = (int)((bRow0[bx0 + 1] * w00 + bRow0[bx0 + 5] * w10 +
                                    bRow1[bx0 + 1] * w01 + bRow1[bx0 + 5] * w11) >> 8);
                    int rI = (int)((bRow0[bx0 + 2] * w00 + bRow0[bx0 + 6] * w10 +
                                    bRow1[bx0 + 2] * w01 + bRow1[bx0 + 6] * w11) >> 8);
                    if (doVib) {
                        int lum = (77 * rI + 150 * gI + 29 * bI) >> 8;
                        rI = std::clamp(lum + (((rI - lum) * vib256) >> 8), 0, 255);
                        gI = std::clamp(lum + (((gI - lum) * vib256) >> 8), 0, 255);
                        bI = std::clamp(lum + (((bI - lum) * vib256) >> 8), 0, 255);
                    }
                    BYTE* d = rowDst + (size_t)pxI * 4;
                    d[0] = (BYTE)bI; d[1] = (BYTE)gI; d[2] = (BYTE)rI; d[3] = 255;
                }
                if (pxI >= lw) break;
            }

            float lx = ((float)pxI + 0.5f) * (float)ds;
            float qx = lx - halfW;
            float ax = std::fabs(qx) - innerW;
            float ox = std::max(ax, 0.0f), oy = std::max(ay, 0.0f);
            float outLen = (ox > 0.0f || oy > 0.0f) ? std::sqrt(ox * ox + oy * oy) : 0.0f;
            float sdf = outLen + std::min(std::max(ax, ay), 0.0f) - rad;
            float distIn = std::max(0.0f, -sdf);

            float rimBand = std::clamp(1.0f - distIn * invDepth, 0.0f, 1.0f);
            float nx = 0.0f, ny = 0.0f, shift = 0.0f;
            if (rimBand > 0.001f) {
                if (outLen > 0.001f) {
                    nx = (qx >= 0.0f ? ox : -ox) / outLen;
                    ny = (qy >= 0.0f ? oy : -oy) / outLen;
                } else if (ax > ay) {
                    nx = (qx >= 0.0f ? 1.0f : -1.0f);
                } else {
                    ny = (qy >= 0.0f ? 1.0f : -1.0f);
                }
                float u = rimBand;
                if (gs == GlassStyle::Reflection) {
                    shift = -depth * 0.78f * strength * u * u;
                } else if (gs == GlassStyle::Stretch) {
                    shift = depth * 0.88f * strength * u * (1.0f - 0.30f * u);
                } else if (gs == GlassStyle::Bevel) {
                    shift = depth * 0.64f * strength * (u > 0.5f ? 1.0f : u * 2.0f);
                } else if (gs == GlassStyle::Dome) {
                    shift = depth * 0.80f * strength * std::sqrt(u);
                } else if (gs == GlassStyle::Wave) {
                    shift = depth * 0.72f * strength * u * (0.72f + 0.28f * std::sin(u * 9.4247f));
                } else { // Lens
                    shift = depth * 0.82f * strength * (u * u * (2.2f - 1.2f * u));
                }
            }

            float baseX = x + lx - nx * shift;
            float baseY = y + ly - ny * shift;
            float rC, gC, bC;
            if (dispPx > 0.15f && rimBand > 0.05f) {
                float dp = dispPx * rimBand * rimBand;
                float tb1, tg1, tr1, tb2, tg2, tr2, tb3, tg3, tr3;
                sampleBg(baseX - nx * dp, baseY - ny * dp, tb1, tg1, tr1);
                sampleBg(baseX, baseY, tb2, tg2, tr2);
                sampleBg(baseX + nx * dp, baseY + ny * dp, tb3, tg3, tr3);
                rC = tr1; gC = tg2; bC = tb3;
            } else {
                sampleBg(baseX, baseY, bC, gC, rC);
            }

            if (doVib) {
                float lum = 0.299f * rC + 0.587f * gC + 0.114f * bC;
                rC = lum + (rC - lum) * vib;
                gC = lum + (gC - lum) * vib;
                bC = lum + (bC - lum) * vib;
            }
            if (rimBand > 0.12f) {
                float spec = rimBand * rimBand * (0.55f - 0.45f * (ny * 0.8f + nx * 0.2f));
                float boost = spec * (dark ? 38.0f : 44.0f) * strength;
                rC += boost; gC += boost; bC += boost;
            }
            BYTE* d = rowDst + (size_t)pxI * 4;
            d[0] = (BYTE)std::clamp((int)std::lround(bC), 0, 255);
            d[1] = (BYTE)std::clamp((int)std::lround(gC), 0, 255);
            d[2] = (BYTE)std::clamp((int)std::lround(rC), 0, 255);
            d[3] = 255;
        }
    }

    gp::Bitmap lgBmp(lw, lh, lw * 4, PixelFormat32bppPARGB, px.data());
    gp::TextureBrush lgTex(&lgBmp, gp::WrapModeClamp);
    lgTex.TranslateTransform(x, y);
    if (ds > 1) lgTex.ScaleTransform(w / (float)lw, h / (float)lh);
    g.FillPath(&lgTex, &clipPath);
    return true;
}

void EnsureStaticCardCache(PopupState& st, Look const& lk, Color fillCol, bool dark,
                           BgImageSpec const& bgImg, bool solidMode) {
    if (st.isFanMode) return;
    if (st.staticCardValid && st.staticCardW == st.winW && st.staticCardH == st.winH) return;
    namespace gp = Gdiplus;
    st.staticCardW = st.winW;
    st.staticCardH = st.winH;
    st.staticCardPx.assign((size_t)st.winW * st.winH * 4, 0);
    gp::Bitmap bmp(st.winW, st.winH, st.winW * 4, PixelFormat32bppPARGB, st.staticCardPx.data());
    gp::Graphics g(&bmp);
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    float cardR = (float)Sc(st, 18);
    DrawStackShadow(g, (float)st.cardX, (float)st.cardY, (float)st.cardW, (float)st.cardH, cardR, st.dpiScale, dark);
    gp::GraphicsPath cardPath;
    AddRoundPath(cardPath, (float)st.cardX, (float)st.cardY, (float)st.cardW, (float)st.cardH, cardR);

    auto drawStackRim = [&](bool isSolid) {
        if (lk.border == Border::None) return;
        float bw = (lk.border == Border::Standard || lk.border == Border::Custom)
                       ? std::max(1.0f, (float)lk.borderWidth * st.dpiScale)
                       : 1.0f;
        float hf = bw * 0.5f;
        gp::GraphicsPath rimPath;
        AddRoundPath(rimPath, (float)st.cardX + hf, (float)st.cardY + hf,
                     (float)st.cardW - bw, (float)st.cardH - bw, std::max(0.5f, cardR - hf));
        if (lk.border == Border::Custom) {
            BYTE a = (BYTE)std::clamp((int)std::lround(lk.borderOpacity * 2.55f), 0, 255);
            gp::Pen rimPen(gp::Color(a, lk.borderColor[0], lk.borderColor[1], lk.borderColor[2]), bw);
            g.DrawPath(&rimPen, &rimPath);
        } else if (lk.border == Border::Standard) {
            BYTE a = (BYTE)std::clamp((int)std::lround(lk.borderOpacity * (dark ? 1.15f : 0.95f)), 0, 255);
            gp::Pen rimPen(dark ? gp::Color(a, 255, 255, 255) : gp::Color(a, 24, 28, 40), bw);
            g.DrawPath(&rimPen, &rimPath);
        } else if (isSolid) {
            gp::Pen rimPen(dark ? gp::Color(44, 255, 255, 255) : gp::Color(48, 22, 26, 38), 1.0f);
            g.DrawPath(&rimPen, &rimPath);
        } else {
            gp::LinearGradientBrush rimGrad(
                gp::PointF((float)st.cardX, (float)st.cardY - 1.0f),
                gp::PointF((float)st.cardX, (float)(st.cardY + st.cardH) + 1.0f),
                dark ? gp::Color(92, 255, 255, 255) : gp::Color(225, 255, 255, 255),
                dark ? gp::Color(28, 255, 255, 255) : gp::Color(66, 20, 24, 34));
            if (!dark) {
                gp::Color lRim[4] = {
                    gp::Color(225, 255, 255, 255),
                    gp::Color( 42,  20,  24,  34),
                    gp::Color( 46,  20,  24,  34),
                    gp::Color( 66,  20,  24,  34)
                };
                gp::REAL lPos[4] = {0.0f, 0.35f, 0.80f, 1.0f};
                rimGrad.SetInterpolationColors(lRim, lPos, 4);
            }
            rimGrad.SetWrapMode(gp::WrapModeTileFlipXY);
            gp::Pen rimPen(&rimGrad, 1.0f);
            g.DrawPath(&rimPen, &rimPath);
        }
    };

    if (solidMode) {
        // Solid Dark / Solid Light: crisp 100% opaque satin card with ZERO backdrop blur (still supports custom image!)
        if (lk.background == Background::Custom) {
            gp::SolidBrush sb(gp::Color(255, fillCol.R, fillCol.G, fillCol.B));
            g.FillPath(&sb, &cardPath);
        } else {
            gp::Color cTop = dark ? gp::Color(255, 24, 26, 34) : gp::Color(255, 255, 255, 255);
            gp::Color cBot = dark ? gp::Color(255, 30, 33, 42) : gp::Color(255, 241, 244, 250);
            gp::LinearGradientBrush sGrad(
                gp::PointF((float)st.cardX, (float)st.cardY - 1.0f),
                gp::PointF((float)st.cardX, (float)(st.cardY + st.cardH) + 1.0f), cTop, cBot);
            sGrad.SetWrapMode(gp::WrapModeTileFlipXY);
            g.FillPath(&sGrad, &cardPath);
        }
        if (bgImg.Active()) {
            std::vector<BYTE> imgPx;
            if (RenderFocalBgImage(bgImg, st.cardW, st.cardH, imgPx, true)) {
                gp::Bitmap ib(st.cardW, st.cardH, st.cardW * 4, PixelFormat32bppPARGB, imgPx.data());
                gp::TextureBrush itex(&ib, gp::WrapModeClamp);
                itex.TranslateTransform((float)st.cardX, (float)st.cardY);
                g.FillPath(&itex, &cardPath);
            }
        }
        drawStackRim(true);
        st.staticCardValid = true;
        return;
    }

    if (st.bgValid && !st.bgBlurred.empty() && st.bgW > 0 && st.bgH > 0 && st.bgSrcW > 0 && st.bgSrcH > 0) {
        if (!FillLiquidGlassRoundedSurface(g, cardPath, (float)st.cardX, (float)st.cardY, (float)st.cardW, (float)st.cardH,
                                           cardR, st.dpiScale, st.bgBlurred.data(), st.bgW, st.bgH, st.bgSrcW, st.bgSrcH,
                                           st.bgScreenX - st.winX, st.bgScreenY - st.winY, dark, solidMode,
                                           g_settings.stackGlassEdge)) {
            gp::Bitmap bgBmp(st.bgW, st.bgH, st.bgW * 4, PixelFormat32bppPARGB, st.bgBlurred.data());
            gp::TextureBrush bgTex(&bgBmp, gp::WrapModeClamp);
            bgTex.TranslateTransform((float)(st.bgScreenX - st.winX), (float)(st.bgScreenY - st.winY));
            bgTex.ScaleTransform((float)st.bgSrcW / (float)st.bgW, (float)st.bgSrcH / (float)st.bgH);
            g.FillPath(&bgTex, &cardPath);
        }
    } else {
        gp::SolidBrush fallbackBg(dark ? gp::Color(232, 30, 32, 40) : gp::Color(238, 246, 248, 252));
        g.FillPath(&fallbackBg, &cardPath);
    }
    if (bgImg.Active()) {
        std::vector<BYTE> imgPx;
        if (RenderFocalBgImage(bgImg, st.cardW, st.cardH, imgPx, true)) {
            gp::Bitmap ib(st.cardW, st.cardH, st.cardW * 4, PixelFormat32bppPARGB, imgPx.data());
            gp::TextureBrush itex(&ib, gp::WrapModeClamp);
            itex.TranslateTransform((float)st.cardX, (float)st.cardY);
            g.FillPath(&itex, &cardPath);
        }
    }
    if (lk.background != Background::None && (!bgImg.Active() || bgImg.KeepGlassOverlay())) {
        BYTE baseA = (BYTE)std::clamp((int)std::lround(std::max(46, lk.opacity) * 2.15f), 88, 224);
        BYTE topA = (BYTE)std::clamp((int)baseA + (dark ? 12 : 16), 88, 232);
        BYTE botA = (BYTE)std::clamp((int)baseA - (dark ? 12 : 14), 76, 224);
        int rTop = (lk.background == Background::Custom) ? fillCol.R : (dark ? 38 : 252);
        int gTop = (lk.background == Background::Custom) ? fillCol.G : (dark ? 41 : 253);
        int bTop = (lk.background == Background::Custom) ? fillCol.B : (dark ? 52 : 255);
        int rBot = (lk.background == Background::Custom) ? fillCol.R : (dark ? 26 : 238);
        int gBot = (lk.background == Background::Custom) ? fillCol.G : (dark ? 28 : 242);
        int bBot = (lk.background == Background::Custom) ? fillCol.B : (dark ? 38 : 251);
        uint8_t stTint[3]{}; int stTintStr = 0;
        if (ResolveStackBlurTint(stTint, stTintStr)) {
            float tf = std::clamp(stTintStr / 100.0f, 0.05f, 1.0f) * 0.78f;
            auto mixC = [tf](int b, int t) { return std::clamp((int)std::lround(b * (1.0f - tf) + t * tf), 0, 255); };
            rTop = mixC(rTop, stTint[0]); gTop = mixC(gTop, stTint[1]); bTop = mixC(bTop, stTint[2]);
            rBot = mixC(rBot, stTint[0]); gBot = mixC(gBot, stTint[1]); bBot = mixC(bBot, stTint[2]);
        }
        gp::Color cTop(topA, (BYTE)rTop, (BYTE)gTop, (BYTE)bTop);
        gp::Color cBot(botA, (BYTE)rBot, (BYTE)gBot, (BYTE)bBot);
        gp::LinearGradientBrush glassGrad(
            gp::PointF((float)st.cardX, (float)st.cardY - 1.0f),
            gp::PointF((float)st.cardX, (float)(st.cardY + st.cardH) + 1.0f), cTop, cBot);
        glassGrad.SetWrapMode(gp::WrapModeTileFlipXY);
        g.FillPath(&glassGrad, &cardPath);

        // Optional Folder Stack Two-Zone Top Shade (Sync with Spotlight or Custom Color)
        bool wantStackCap = (g_settings.stackTopCapMode == 2) ||
                            (g_settings.stackTopCapMode == 1 && g_settings.spotlightTopCapMode != 2);
        if (wantStackCap) {
            uint8_t capRgb[3] = {dark ? (uint8_t)6 : (uint8_t)252, dark ? (uint8_t)8 : (uint8_t)253, dark ? (uint8_t)14 : (uint8_t)255};
            if (g_settings.stackTopCapMode == 2) {
                capRgb[0] = g_settings.stackTopCapColor[0]; capRgb[1] = g_settings.stackTopCapColor[1]; capRgb[2] = g_settings.stackTopCapColor[2];
            } else if (g_settings.spotlightTopCapMode == 1) {
                capRgb[0] = g_settings.spotlightTopCapColor[0]; capRgb[1] = g_settings.spotlightTopCapColor[1]; capRgb[2] = g_settings.spotlightTopCapColor[2];
            }
            BYTE capA = (BYTE)std::clamp((int)std::lround(g_settings.spotlightTopCapOpacity * 2.25f), 0, 232);
            if (capA > 4) {
                gp::Color cc[3] = {
                    gp::Color(capA, capRgb[0], capRgb[1], capRgb[2]),
                    gp::Color((BYTE)(capA / 3), capRgb[0], capRgb[1], capRgb[2]),
                    gp::Color(0, capRgb[0], capRgb[1], capRgb[2])
                };
                gp::REAL cp[3] = {0.0f, 0.28f, 0.62f};
                gp::LinearGradientBrush capBr(
                    gp::PointF((float)st.cardX, (float)st.cardY - 1.0f),
                    gp::PointF((float)st.cardX, (float)(st.cardY + st.cardH) + 1.0f), cc[0], cc[2]);
                capBr.SetInterpolationColors(cc, cp, 3);
                capBr.SetWrapMode(gp::WrapModeTileFlipXY);
                g.FillPath(&capBr, &cardPath);
            }
        }
    }
    {
        gp::LinearGradientBrush topSheen(
            gp::PointF((float)st.cardX, (float)st.cardY - 1.0f),
            gp::PointF((float)st.cardX, (float)(st.cardY + st.cardH) + 1.0f),
            gp::Color(dark ? 24 : 46, 255, 255, 255), gp::Color(0, 255, 255, 255));
        gp::Color sCols[3] = {gp::Color(dark ? 24 : 46, 255, 255, 255), gp::Color(0, 255, 255, 255), gp::Color(0, 255, 255, 255)};
        gp::REAL sPos[3] = {0.0f, 0.16f, 1.0f};
        topSheen.SetInterpolationColors(sCols, sPos, 3);
        topSheen.SetWrapMode(gp::WrapModeTileFlipXY);
        g.FillPath(&topSheen, &cardPath);
    }
    drawStackRim(false);
    st.staticCardValid = true;
}

// True premultiplied-alpha scroll viewport edge feathering (melts scrolling images/icons/text naturally into glass!)
struct ScrollEdgeFadeGuard {
    BYTE* dst = nullptr;
    int bufW = 0, bufH = 0;
    int rx = 0, ry = 0, rw = 0, rh = 0, fadeH = 0;
    std::vector<BYTE> topBg, botBg;

    void Capture(BYTE* bits, int w, int h, int x, int y, int width, int height, int fadePx) {
        dst = bits; bufW = w; bufH = h;
        rx = std::clamp(x, 0, std::max(0, w - 1));
        ry = std::clamp(y, 0, std::max(0, h - 1));
        int rx2 = std::clamp(x + width, rx, w);
        int ry2 = std::clamp(y + height, ry, h);
        rw = rx2 - rx; rh = ry2 - ry;
        fadeH = std::min(std::max(0, fadePx), rh / 3);
        if (!dst || rw <= 0 || rh <= 0 || fadeH <= 0) { fadeH = 0; return; }
        topBg.resize((size_t)rw * fadeH * 4);
        botBg.resize((size_t)rw * fadeH * 4);
        for (int row = 0; row < fadeH; ++row) {
            memcpy(topBg.data() + (size_t)row * rw * 4,
                   dst + ((size_t)(ry + row) * bufW + rx) * 4, (size_t)rw * 4);
            memcpy(botBg.data() + (size_t)row * rw * 4,
                   dst + ((size_t)(ry + rh - fadeH + row) * bufW + rx) * 4, (size_t)rw * 4);
        }
    }

    void Apply(float topStrength, float botStrength) const {
        if (!dst || fadeH <= 0 || rw <= 0) return;
        topStrength = std::clamp(topStrength, 0.0f, 1.0f);
        botStrength = std::clamp(botStrength, 0.0f, 1.0f);
        if (topStrength > 0.01f) {
            for (int row = 0; row < fadeH; ++row) {
                float u = ((float)row + 0.5f) / (float)fadeH;
                float k = u * u * (3.0f - 2.0f * u);
                int fgI = (int)std::lround((1.0f - topStrength * (1.0f - k)) * 256.0f);
                int bgI = 256 - fgI;
                BYTE* d = dst + ((size_t)(ry + row) * bufW + rx) * 4;
                BYTE const* b = topBg.data() + (size_t)row * rw * 4;
                for (int px = 0; px < rw * 4; ++px) {
                    d[px] = (BYTE)((b[px] * bgI + d[px] * fgI + 128) >> 8);
                }
            }
        }
        if (botStrength > 0.01f) {
            for (int row = 0; row < fadeH; ++row) {
                float u = ((float)(fadeH - 1 - row) + 0.5f) / (float)fadeH;
                float k = u * u * (3.0f - 2.0f * u);
                int fgI = (int)std::lround((1.0f - botStrength * (1.0f - k)) * 256.0f);
                int bgI = 256 - fgI;
                BYTE* d = dst + ((size_t)(ry + rh - fadeH + row) * bufW + rx) * 4;
                BYTE const* b = botBg.data() + (size_t)row * rw * 4;
                for (int px = 0; px < rw * 4; ++px) {
                    d[px] = (BYTE)((b[px] * bgI + d[px] * fgI + 128) >> 8);
                }
            }
        }
    }
};

void RenderPopup(PopupState& st) {
    if (!st.hwnd || st.winW <= 4 || st.winH <= 4 || !EnsureGdiplus()) return;
    namespace gp = Gdiplus;

    if (!st.cacheMemDC) {
        HDC tmpScr = GetDC(nullptr);
        st.cacheMemDC = CreateCompatibleDC(tmpScr);
        if (tmpScr) ReleaseDC(nullptr, tmpScr);
    }
    if (!st.cacheMemDC) return;
    if (!st.cacheDib || !st.cacheBits || st.cacheDibW != st.winW || st.cacheDibH != st.winH) {
        if (st.cacheOldBmp) { SelectObject(st.cacheMemDC, st.cacheOldBmp); st.cacheOldBmp = nullptr; }
        if (st.cacheDib) { DeleteObject(st.cacheDib); st.cacheDib = nullptr; st.cacheBits = nullptr; }
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = st.winW;
        bi.bmiHeader.biHeight = -st.winH;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        st.cacheDib = CreateDIBSection(st.cacheMemDC, &bi, DIB_RGB_COLORS, &st.cacheBits, nullptr, 0);
        if (st.cacheDib && st.cacheBits) {
            st.cacheOldBmp = SelectObject(st.cacheMemDC, st.cacheDib);
            st.cacheDibW = st.winW;
            st.cacheDibH = st.winH;
        } else {
            st.cacheDibW = st.cacheDibH = 0;
        }
    }
    if (!st.cacheDib || !st.cacheBits) return;
    void* bits = st.cacheBits;
    HDC memDC = st.cacheMemDC;
    memset(bits, 0, (size_t)st.winW * st.winH * 4);

    float p = std::clamp(st.animT, 0.0f, 1.0f);
    float ease = st.closing ? std::pow(p, 2.2f) : (1.0f - std::pow(1.0f - p, 3.5f));
    float scaleX = 1.0f, scaleY = 1.0f, shiftY = 0.0f;
    BYTE layerAlpha = (BYTE)std::clamp((int)std::lround(255.0f * std::min(1.0f, st.closing ? p : ease * 1.38f)), 1, 255);
    if (g_settings.folderStackAnim == FolderStackAnim::None) {
        layerAlpha = st.closing ? 0 : 255;
    } else if (!st.isFanMode) {
        if (g_settings.folderStackAnim == FolderStackAnim::Spring) {
            float sc = 0.88f + 0.12f * ease;
            scaleX = sc;
            scaleY = sc;
            shiftY = (1.0f - ease) * 16.0f * st.dpiScale;
        } else if (g_settings.folderStackAnim == FolderStackAnim::Unfold) {
            scaleX = 0.94f + 0.06f * ease;
            scaleY = 0.84f + 0.16f * ease;
            shiftY = (1.0f - ease) * 10.0f * st.dpiScale;
        } else {
            shiftY = (1.0f - ease) * 24.0f * st.dpiScale;
        }
    }

    BgImageSpec bgImg = EffectiveStackBgImage();
    auto stackTh = ResolveStackTheme(st, &bgImg);
    Look const& lk = stackTh.lk;
    Color fillCol = stackTh.fillCol;
    bool isLight = stackTh.isLight;
    bool dark = stackTh.dark;
    bool solidMode = stackTh.solidMode;
    Color acc = DockBadgeAccentColor(isLight);
    bool darkFolderVar = ResolveDarkVariant(g_settings.folderVariant, isLight);

    st.hits.clear();

    {
        gp::Bitmap canvas(st.winW, st.winH, st.winW * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        gp::Graphics g(&canvas);
        bool isScrolling = (st.maxScrollY > 0) &&
                           (std::fabs(st.targetScrollY - st.scrollYFloat) >= 0.35f ||
                            std::fabs(st.scrollBounce) >= 0.15f || std::fabs(st.targetBounce) >= 0.15f ||
                            st.draggingScroll || st.gesturePanning || (st.lastWheelMs > 0 && GetTickCount64() - st.lastWheelMs < 140ULL));
        bool fastRender = st.morphing || st.animT < 0.999f || st.navAnimT < 0.999f || isScrolling;
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.SetInterpolationMode(fastRender ? gp::InterpolationModeBilinear : gp::InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAlias);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);

        // True union-canvas continuous morph for Grid <-> List <-> Fan (zero-GDI+ dual-snapshot blitter for Grid<->List!)
        if (st.morphing && st.morphT < 1.0f) {
            float mtRaw = std::clamp(st.morphT, 0.0f, 1.0f);
            float mt = 1.0f - std::pow(1.0f - mtRaw, 3.5f);
            float fx = (float)(st.morphFromCard.left - st.winX);
            float fy = (float)(st.morphFromCard.top - st.winY);
            float fw = (float)std::max(24L, st.morphFromCard.right - st.morphFromCard.left);
            float fh = (float)std::max(24L, st.morphFromCard.bottom - st.morphFromCard.top);
            float tx = (float)(st.morphToCard.left - st.winX);
            float ty = (float)(st.morphToCard.top - st.winY);
            float tw = (float)std::max(24L, st.morphToCard.right - st.morphToCard.left);
            float th = (float)std::max(24L, st.morphToCard.bottom - st.morphToCard.top);
            float mx = fx + (tx - fx) * mt;
            float my = fy + (ty - fy) * mt;
            float mw = std::max(24.0f, fw + (tw - fw) * mt);
            float mh = std::max(24.0f, fh + (th - fh) * mt);
            float mr = (float)Sc(st, 18);

            if (!st.morphFromFan && !st.morphToFan && st.morphFromValid && st.morphToValid &&
                st.morphFromW > 0 && st.morphFromH > 0 && st.morphToW > 0 && st.morphToH > 0) {
                int pad = st.shadowPad;
                float dstX = mx - (float)pad, dstY = my - (float)pad;
                float dstW = mw + (float)(pad * 2), dstH = mh + (float)(pad * 2);
                BYTE aFrom = (BYTE)std::clamp((int)std::lround((1.0f - mt) * 255.0f), 0, 255);
                BYTE aTo = (BYTE)(255 - aFrom);
                if (aFrom > 0) {
                    FastBlitScalePbgra((BYTE*)bits, st.winW, st.winH,
                                       st.morphFromPx.data(), st.morphFromW, st.morphFromH,
                                       0, 0, st.morphFromW, st.morphFromH,
                                       dstX, dstY, dstW, dstH, aFrom, BlitOp::Copy);
                }
                if (aTo > 0) {
                    FastBlitScalePbgra((BYTE*)bits, st.winW, st.winH,
                                       st.morphToPx.data(), st.morphToW, st.morphToH,
                                       0, 0, st.morphToW, st.morphToH,
                                       dstX, dstY, dstW, dstH, aTo, aFrom > 0 ? BlitOp::Add : BlitOp::Copy);
                }
                POINT ptSrc{0, 0};
                POINT ptDst{st.winX, st.winY};
                SIZE szWnd{st.winW, st.winH};
                BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                UpdateLayeredWindow(st.hwnd, nullptr, &ptDst, &szWnd, memDC, &ptSrc, 0, &bf, ULW_ALPHA);
                return;
            }

            float cardOp = (st.morphFromFan && st.morphToFan) ? 0.0f
                         : st.morphToFan   ? std::max(0.0f, 1.0f - mt * 1.15f)
                         : st.morphFromFan ? std::min(1.0f, mt * 1.15f)
                                           : 1.0f;
            if (cardOp > 0.02f) {
                DrawStackShadow(g, mx, my, mw, mh, mr, st.dpiScale, dark);
                gp::GraphicsPath mp;
                AddRoundPath(mp, mx, my, mw, mh, mr);
                if (solidMode) {
                    BYTE sa = (BYTE)std::clamp((int)std::lround(255.0f * cardOp), 1, 255);
                    if (lk.background == Background::Custom) {
                        gp::SolidBrush sb(gp::Color(sa, fillCol.R, fillCol.G, fillCol.B));
                        g.FillPath(&sb, &mp);
                    } else {
                        gp::Color cTop = dark ? gp::Color(sa, 24, 26, 34) : gp::Color(sa, 255, 255, 255);
                        gp::Color cBot = dark ? gp::Color(sa, 30, 33, 42) : gp::Color(sa, 241, 244, 250);
                        gp::LinearGradientBrush gg(gp::PointF(mx, my - 1.0f), gp::PointF(mx, my + mh + 1.0f), cTop, cBot);
                        gg.SetWrapMode(gp::WrapModeTileFlipXY);
                        g.FillPath(&gg, &mp);
                    }
                    gp::Pen mRim(dark ? gp::Color((BYTE)std::lround(44 * cardOp), 255, 255, 255)
                                      : gp::Color((BYTE)std::lround(48 * cardOp), 22, 26, 38), 1.0f);
                    gp::GraphicsPath mpRim;
                    AddRoundPath(mpRim, mx + 0.5f, my + 0.5f, mw - 1.0f, mh - 1.0f, std::max(0.5f, mr - 0.5f));
                    g.DrawPath(&mRim, &mpRim);
                } else {
                    if (st.bgValid && !st.bgBlurred.empty() && st.bgW > 0 && st.bgH > 0 && st.bgSrcW > 0 && st.bgSrcH > 0) {
                        gp::Bitmap bgBmp(st.bgW, st.bgH, st.bgW * 4, PixelFormat32bppPARGB, st.bgBlurred.data());
                        gp::TextureBrush bgTex(&bgBmp, gp::WrapModeClamp);
                        bgTex.TranslateTransform((float)(st.bgScreenX - st.winX), (float)(st.bgScreenY - st.winY));
                        bgTex.ScaleTransform((float)st.bgSrcW / (float)st.bgW, (float)st.bgSrcH / (float)st.bgH);
                        g.FillPath(&bgTex, &mp);
                    }
                    if (lk.background != Background::None) {
                        BYTE baseA = (BYTE)std::clamp((int)std::lround(std::max(46, lk.opacity) * 2.15f * cardOp), 1, 224);
                        gp::Color cTop = (lk.background == Background::Custom)
                                             ? gp::Color(baseA, fillCol.R, fillCol.G, fillCol.B)
                                             : (dark ? gp::Color(baseA, 38, 41, 52) : gp::Color(baseA, 252, 253, 255));
                        gp::Color cBot = (lk.background == Background::Custom)
                                             ? gp::Color((BYTE)(baseA * 0.88f), fillCol.R, fillCol.G, fillCol.B)
                                             : (dark ? gp::Color((BYTE)(baseA * 0.88f), 26, 28, 38) : gp::Color((BYTE)(baseA * 0.90f), 238, 242, 251));
                        gp::LinearGradientBrush gg(gp::PointF(mx, my - 1.0f), gp::PointF(mx, my + mh + 1.0f), cTop, cBot);
                        gg.SetWrapMode(gp::WrapModeTileFlipXY);
                        g.FillPath(&gg, &mp);
                    }
                    gp::Pen mRim(dark ? gp::Color((BYTE)std::lround(92 * cardOp), 255, 255, 255)
                                      : gp::Color((BYTE)std::lround(56 * cardOp), 20, 24, 34), 1.0f);
                    gp::GraphicsPath mpRim;
                    AddRoundPath(mpRim, mx + 0.5f, my + 0.5f, mw - 1.0f, mh - 1.0f, std::max(0.5f, mr - 0.5f));
                    g.DrawPath(&mRim, &mpRim);
                }
            }

            // Smoothly fan BOTH icons AND frosted glass pills along the arc during Grid/List -> Fan or Folder -> Fan!
            if (st.morphToFan && !st.entries.empty()) {
                gp::FontFamily* famM = GetCachedStackFontFamily();
                gp::Font fPillM(famM, 11.2f * st.dpiScale, gp::FontStyleBold, gp::UnitPixel);
                gp::StringFormat fmtLM(gp::StringFormat::GenericTypographic());
                fmtLM.SetAlignment(gp::StringAlignmentNear);
                fmtLM.SetLineAlignment(gp::StringAlignmentCenter);
                fmtLM.SetTrimming(gp::StringTrimmingEllipsisCharacter);
                fmtLM.SetFormatFlags(gp::StringFormatFlagsNoWrap);

                int showCount = std::min((int)st.entries.size(), std::max(1, (int)th / std::max(1, Sc(st, 60))));
                int itemStep = Sc(st, 60);
                int iconSz = Sc(st, 48);
                float baseY = ty + th - itemStep * 0.5f;
                float baseIconX = st.fanLabelsLeft ? (tx + tw - Sc(st, 42)) : (tx + Sc(st, 42));
                float startIconX = fx + fw * 0.5f;
                float startBaseY = fy + fh - Sc(st, 34);
                float curveDir = st.fanLabelsLeft ? -1.0f : 1.0f;
                float pillAlpha = std::clamp((mt - 0.15f) / 0.85f, 0.0f, 1.0f);

                for (int i = 0; i < showCount; ++i) {
                    float frac = (showCount > 1) ? ((float)i / (float)(showCount - 1)) : 0.0f;
                    float curveX = frac * frac * 18.0f * st.dpiScale * curveDir * mt;
                    float icCx = startIconX + (baseIconX - startIconX) * mt + curveX;
                    float icCy = startBaseY + (baseY - startBaseY) * mt - (float)(i * itemStep) * mt;
                    auto ic = GetItemIconPixelsShared(st.entries[i], darkFolderVar, false);
                    if (ic && !ic->pixels.empty() && ic->w > 0 && ic->h > 0) {
                        gp::Bitmap bmp(ic->w, ic->h, ic->w * 4, PixelFormat32bppPARGB, ic->pixels.data());
                        g.DrawImage(&bmp, gp::RectF(icCx - iconSz * 0.5f, icCy - iconSz * 0.5f, (float)iconSz, (float)iconSz));
                    }
                    if (ActiveNamesMode(st) == StackNameMode::Always && pillAlpha > 0.04f) {
                        gp::RectF meas;
                        g.MeasureString(st.entries[i].cleanName.c_str(), -1, &fPillM, gp::PointF(0, 0), &fmtLM, &meas);
                        int pillW = std::clamp((int)std::ceil(meas.Width) + Sc(st, 20), Sc(st, 28), Sc(st, 210));
                        int pillH = Sc(st, 26);
                        int pillX = st.fanLabelsLeft
                                        ? (int)std::lround(icCx - iconSz * 0.5f - Sc(st, 8) - pillW)
                                        : (int)std::lround(icCx + iconSz * 0.5f + Sc(st, 8));
                        int pillY = (int)std::lround(icCy - pillH * 0.5f);
                        gp::GraphicsPath pp;
                        AddRoundPath(pp, (float)pillX, (float)pillY, (float)pillW, (float)pillH, pillH * 0.5f);
                        if (solidMode) {
                            BYTE ba = (BYTE)std::clamp((int)std::lround(255.0f * pillAlpha), 1, 255);
                            gp::SolidBrush pf(lk.background == Background::Custom
                                                  ? gp::Color(ba, fillCol.R, fillCol.G, fillCol.B)
                                                  : (dark ? gp::Color(ba, 26, 28, 36) : gp::Color(ba, 252, 253, 255)));
                            g.FillPath(&pf, &pp);
                            gp::Pen pr(dark ? gp::Color((BYTE)std::lround(46 * pillAlpha), 255, 255, 255)
                                            : gp::Color((BYTE)std::lround(50 * pillAlpha), 20, 24, 34), 1.0f);
                            g.DrawPath(&pr, &pp);
                        } else {
                            if (st.bgValid && !st.bgBlurred.empty() && st.bgW > 0 && st.bgH > 0 && st.bgSrcW > 0 && st.bgSrcH > 0) {
                                if (!FillLiquidGlassRoundedSurface(g, pp, (float)pillX, (float)pillY, (float)pillW, (float)pillH,
                                                                   pillH * 0.5f, st.dpiScale, st.bgBlurred.data(), st.bgW, st.bgH, st.bgSrcW, st.bgSrcH,
                                                                   st.bgScreenX - st.winX, st.bgScreenY - st.winY, dark, false, g_settings.stackGlassEdge)) {
                                    gp::Bitmap bgBmp(st.bgW, st.bgH, st.bgW * 4, PixelFormat32bppPARGB, st.bgBlurred.data());
                                    gp::TextureBrush bgTex(&bgBmp, gp::WrapModeClamp);
                                    bgTex.TranslateTransform((float)(st.bgScreenX - st.winX), (float)(st.bgScreenY - st.winY));
                                    bgTex.ScaleTransform((float)st.bgSrcW / (float)st.bgW, (float)st.bgSrcH / (float)st.bgH);
                                    g.FillPath(&bgTex, &pp);
                                }
                            }
                            BYTE ba = (BYTE)std::clamp((int)std::lround(std::max(32, lk.opacity) * (dark ? 1.65f : 2.10f) * pillAlpha), 1, dark ? 168 : 206);
                            int prR = (lk.background == Background::Custom) ? fillCol.R : (dark ? 30 : 250);
                            int prG = (lk.background == Background::Custom) ? fillCol.G : (dark ? 33 : 251);
                            int prB = (lk.background == Background::Custom) ? fillCol.B : (dark ? 44 : 255);
                            uint8_t fpTint[3]{}; int fpStr = 0;
                            if (ResolveStackBlurTint(fpTint, fpStr)) {
                                float tf = std::clamp(fpStr / 100.0f, 0.05f, 1.0f) * 0.78f;
                                prR = std::clamp((int)std::lround(prR * (1.0f - tf) + fpTint[0] * tf), 0, 255);
                                prG = std::clamp((int)std::lround(prG * (1.0f - tf) + fpTint[1] * tf), 0, 255);
                                prB = std::clamp((int)std::lround(prB * (1.0f - tf) + fpTint[2] * tf), 0, 255);
                            }
                            gp::SolidBrush pf(gp::Color(ba, (BYTE)prR, (BYTE)prG, (BYTE)prB));
                            g.FillPath(&pf, &pp);
                            gp::Pen pr(dark ? gp::Color((BYTE)std::lround(82 * pillAlpha), 255, 255, 255)
                                            : gp::Color((BYTE)std::lround(58 * pillAlpha), 20, 24, 34), 1.0f);
                            g.DrawPath(&pr, &pp);
                        }
                        BYTE ta = (BYTE)std::clamp((int)std::lround(248 * pillAlpha), 1, 255);
                        gp::SolidBrush pt(dark ? gp::Color(ta, 246, 248, 254) : gp::Color(ta, 16, 18, 26));
                        g.DrawString(st.entries[i].cleanName.c_str(), -1, &fPillM,
                                     gp::RectF((float)(pillX + Sc(st, 10)), (float)pillY, (float)(pillW - Sc(st, 20)), (float)pillH),
                                     &fmtLM, &pt);
                    }
                }
            }

            POINT ptSrc{0, 0};
            POINT ptDst{st.winX, st.winY};
            SIZE szWnd{st.winW, st.winH};
            BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            UpdateLayeredWindow(st.hwnd, nullptr, &ptDst, &szWnd, memDC, &ptSrc, 0, &bf, ULW_ALPHA);
            return;
        }

        float pivX = std::clamp((float)(st.anchorCx - st.winX),
                                (float)(st.cardX + Sc(st, 28)),
                                (float)(st.cardX + st.cardW - Sc(st, 28)));
        float pivY = (float)(st.cardY + st.cardH);

        // Fast-path: during Grid/List open or close, zero-GDI+ integer blit anchored to clicked folder icon (~0.5ms = locked 120fps!)
        if (!st.capturingSnap && !st.isFanMode && p < 0.999f && !st.morphing &&
            st.animSnapValid && st.animSnapW == st.winW && st.animSnapH == st.winH &&
            st.animSnapPx.size() == (size_t)st.winW * st.winH * 4) {
            float dw = (float)st.winW * scaleX;
            float dh = (float)st.winH * scaleY;
            float dx = pivX - pivX * scaleX;
            float dy = pivY + shiftY - pivY * scaleY;
            FastBlitScalePbgra((BYTE*)bits, st.winW, st.winH,
                               st.animSnapPx.data(), st.animSnapW, st.animSnapH,
                               0, 0, st.animSnapW, st.animSnapH,
                               dx, dy, dw, dh, 255, BlitOp::Copy);
            POINT ptSrc{0, 0};
            POINT ptDst{st.winX, st.winY};
            SIZE szWnd{st.winW, st.winH};
            BLENDFUNCTION bf{AC_SRC_OVER, 0, layerAlpha, AC_SRC_ALPHA};
            UpdateLayeredWindow(st.hwnd, nullptr, &ptDst, &szWnd, memDC, &ptSrc, 0, &bf, ULW_ALPHA);
            return;
        }
        if (std::fabs(scaleX - 1.0f) > 0.001f || std::fabs(scaleY - 1.0f) > 0.001f ||
            std::fabs(shiftY) > 0.1f) {
            g.TranslateTransform(pivX, pivY + shiftY);
            g.ScaleTransform(scaleX, scaleY);
            g.TranslateTransform(-pivX, -pivY);
        }

        st.fontCache.Ensure(st.dpiScale);
        gp::Font& fTitle     = *st.fontCache.fTitle;
        gp::Font& fItem      = *st.fontCache.fItem;
        gp::Font& fListTitle = *st.fontCache.fListTitle;
        gp::Font& fSub       = *st.fontCache.fSub;
        gp::Font& fPill      = *st.fontCache.fPill;

        gp::SolidBrush bInk(dark ? gp::Color(248, 246, 248, 254) : gp::Color(248, 16, 18, 26));
        gp::SolidBrush bSub(dark ? gp::Color(175, 196, 200, 214) : gp::Color(194, 48, 52, 66));

        gp::StringFormat fmtLeft(gp::StringFormat::GenericTypographic());
        fmtLeft.SetAlignment(gp::StringAlignmentNear);
        fmtLeft.SetLineAlignment(gp::StringAlignmentCenter);
        fmtLeft.SetTrimming(gp::StringTrimmingEllipsisCharacter);
        fmtLeft.SetFormatFlags(gp::StringFormatFlagsNoWrap | gp::StringFormatFlagsMeasureTrailingSpaces);

        gp::StringFormat fmtCenter(gp::StringFormat::GenericTypographic());
        fmtCenter.SetAlignment(gp::StringAlignmentCenter);
        fmtCenter.SetLineAlignment(gp::StringAlignmentCenter);
        fmtCenter.SetTrimming(gp::StringTrimmingEllipsisCharacter);
        fmtCenter.SetFormatFlags(gp::StringFormatFlagsNoWrap);

        gp::StringFormat fmtWrap;
        fmtWrap.SetAlignment(gp::StringAlignmentCenter);
        fmtWrap.SetLineAlignment(gp::StringAlignmentNear);
        fmtWrap.SetTrimming(gp::StringTrimmingWord);

        if (st.isFanMode) {
            int itemStep = Sc(st, 60);
            int iconSz = Sc(st, 48);
            int baseY = st.cardY + st.cardH - itemStep / 2;
            int baseIconX = st.fanLabelsLeft ? (st.cardX + st.cardW - Sc(st, 42))
                                             : (st.cardX + Sc(st, 42));
            float curveDir = st.fanLabelsLeft ? -1.0f : 1.0f;

            auto drawFrostedFanPill = [&](float px, float py, float pw, float ph, bool kbdSel, float alphaMul) {
                float aF = std::clamp(alphaMul, 0.0f, 1.0f);
                if (aF <= 0.01f) return;
                auto mulA = [aF](int a) -> BYTE { return (BYTE)std::clamp((int)std::lround((float)a * aF), 0, 255); };
                float r = ph * 0.5f;
                // Subtle soft shadow right under the pill (scaled cleanly with alphaMul during hover animation)
                for (int si = 3; si >= 1; --si) {
                    float ex = si * 1.4f * st.dpiScale;
                    gp::GraphicsPath sp;
                    AddRoundPath(sp, px - ex, py + si * 0.9f * st.dpiScale, pw + ex * 2.0f, ph + ex * 0.8f, r + ex * 0.5f);
                    gp::SolidBrush sb(gp::Color(mulA(dark ? (16 - si * 4) : (10 - si * 2)), 0, 0, 0));
                    g.FillPath(&sb, &sp);
                }
                gp::GraphicsPath pp;
                AddRoundPath(pp, px, py, pw, ph, r);
                if (solidMode) {
                    if (kbdSel) {
                        gp::SolidBrush sFill(gp::Color(mulA(255), acc.R, acc.G, acc.B));
                        g.FillPath(&sFill, &pp);
                    } else if (lk.background == Background::Custom) {
                        gp::SolidBrush sFill(gp::Color(mulA(255), fillCol.R, fillCol.G, fillCol.B));
                        g.FillPath(&sFill, &pp);
                    } else {
                        gp::Color cTop = dark ? gp::Color(mulA(255), 26, 28, 36) : gp::Color(mulA(255), 255, 255, 255);
                        gp::Color cBot = dark ? gp::Color(mulA(255), 32, 35, 44) : gp::Color(mulA(255), 241, 244, 250);
                        gp::LinearGradientBrush pGrad(gp::PointF(px, py - 1.0f),
                                                      gp::PointF(px, py + ph + 1.0f), cTop, cBot);
                        pGrad.SetWrapMode(gp::WrapModeTileFlipXY);
                        g.FillPath(&pGrad, &pp);
                    }
                    gp::Pen pRim(dark ? gp::Color(mulA(46), 255, 255, 255) : gp::Color(mulA(50), 20, 24, 34), 1.0f);
                    gp::GraphicsPath ppRim;
                    AddRoundPath(ppRim, px + 0.5f, py + 0.5f, std::max(1.0f, pw - 1.0f), std::max(1.0f, ph - 1.0f), std::max(0.5f, r - 0.5f));
                    g.DrawPath(&pRim, &ppRim);
                } else {
                    if (st.bgValid && !st.bgBlurred.empty() && st.bgW > 0 && st.bgH > 0 && st.bgSrcW > 0 && st.bgSrcH > 0) {
                        bool useFastPillBg = isScrolling || (aF < 0.99f);
                        if (useFastPillBg ||
                            !FillLiquidGlassRoundedSurface(g, pp, px, py, pw, ph,
                                                           r, st.dpiScale, st.bgBlurred.data(), st.bgW, st.bgH, st.bgSrcW, st.bgSrcH,
                                                           st.bgScreenX - st.winX, st.bgScreenY - st.winY, dark, false, g_settings.stackGlassEdge)) {
                            gp::Bitmap bgBmp(st.bgW, st.bgH, st.bgW * 4, PixelFormat32bppPARGB, st.bgBlurred.data());
                            if (aF >= 0.99f) {
                                gp::TextureBrush bgTex(&bgBmp, gp::WrapModeClamp);
                                bgTex.TranslateTransform((float)(st.bgScreenX - st.winX), (float)(st.bgScreenY - st.winY));
                                bgTex.ScaleTransform((float)st.bgSrcW / (float)st.bgW, (float)st.bgSrcH / (float)st.bgH);
                                g.FillPath(&bgTex, &pp);
                            } else {
                                gp::GraphicsState pClip = g.Save();
                                g.SetClip(&pp, gp::CombineModeIntersect);
                                gp::ImageAttributes ia;
                                gp::ColorMatrix cm = {{{1,0,0,0,0},{0,1,0,0,0},{0,0,1,0,0},{0,0,0,aF,0},{0,0,0,0,1}}};
                                ia.SetColorMatrix(&cm);
                                float sx0 = (px - (float)(st.bgScreenX - st.winX)) * ((float)st.bgW / (float)st.bgSrcW);
                                float sy0 = (py - (float)(st.bgScreenY - st.winY)) * ((float)st.bgH / (float)st.bgSrcH);
                                float sw0 = pw * ((float)st.bgW / (float)st.bgSrcW);
                                float sh0 = ph * ((float)st.bgH / (float)st.bgSrcH);
                                g.DrawImage(&bgBmp, gp::RectF(px, py, pw, ph), sx0, sy0, std::max(1.0f, sw0), std::max(1.0f, sh0), gp::UnitPixel, &ia);
                                g.Restore(pClip);
                            }
                        }
                    }
                    if (kbdSel) {
                        gp::SolidBrush sFill(gp::Color(mulA(215), acc.R, acc.G, acc.B));
                        g.FillPath(&sFill, &pp);
                    } else if (lk.background != Background::None) {
                        bool lgOn = (g_settings.stackGlassEdge > 0) ||
                                    (g_settings.stackGlassEdge == 0 && g_settings.glassStyle != GlassStyle::Off);
                        BYTE baseA = mulA(lgOn
                            ? std::clamp((int)std::lround(std::max(14, lk.opacity) * (dark ? 1.05f : 1.35f)), 24, dark ? 96 : 126)
                            : std::clamp((int)std::lround(std::max(32, lk.opacity) * (dark ? 1.65f : 2.10f)), 58, dark ? 168 : 206));
                        int rT = (lk.background == Background::Custom) ? fillCol.R : (dark ? 34 : 252);
                        int gT = (lk.background == Background::Custom) ? fillCol.G : (dark ? 37 : 253);
                        int bT = (lk.background == Background::Custom) ? fillCol.B : (dark ? 48 : 255);
                        int rB = (lk.background == Background::Custom) ? fillCol.R : (dark ? 22 : 236);
                        int gB = (lk.background == Background::Custom) ? fillCol.G : (dark ? 24 : 240);
                        int bB = (lk.background == Background::Custom) ? fillCol.B : (dark ? 34 : 250);
                        uint8_t fpTint[3]{}; int fpStr = 0;
                        if (ResolveStackBlurTint(fpTint, fpStr)) {
                            float tf = std::clamp(fpStr / 100.0f, 0.05f, 1.0f) * 0.78f;
                            auto mixC = [tf](int b, int t) { return std::clamp((int)std::lround(b * (1.0f - tf) + t * tf), 0, 255); };
                            rT = mixC(rT, fpTint[0]); gT = mixC(gT, fpTint[1]); bT = mixC(bT, fpTint[2]);
                            rB = mixC(rB, fpTint[0]); gB = mixC(gB, fpTint[1]); bB = mixC(bB, fpTint[2]);
                        }
                        gp::Color cTop(baseA, (BYTE)rT, (BYTE)gT, (BYTE)bT);
                        gp::Color cBot((BYTE)(baseA * (dark ? 0.82f : 0.86f)), (BYTE)rB, (BYTE)gB, (BYTE)bB);
                        gp::LinearGradientBrush pGrad(gp::PointF(px, py - 1.0f),
                                                      gp::PointF(px, py + ph + 1.0f), cTop, cBot);
                        pGrad.SetWrapMode(gp::WrapModeTileFlipXY);
                        g.FillPath(&pGrad, &pp);
                    }
                    gp::LinearGradientBrush pRimBr(gp::PointF(px, py), gp::PointF(px, py + ph),
                                                   dark ? gp::Color(mulA(92), 255, 255, 255) : gp::Color(mulA(220), 255, 255, 255),
                                                   dark ? gp::Color(mulA(48), 255, 255, 255) : gp::Color(mulA(68), 20, 24, 34));
                    gp::Pen pRim(&pRimBr, 1.0f);
                    gp::GraphicsPath ppRim;
                    AddRoundPath(ppRim, px + 0.5f, py + 0.5f, std::max(1.0f, pw - 1.0f), std::max(1.0f, ph - 1.0f), std::max(0.5f, r - 0.5f));
                    g.DrawPath(&pRim, &ppRim);
                }
            };

            StackNameMode fanNameMode = ActiveNamesMode(st);
            float fanOpenE = (g_settings.folderStackAnim == FolderStackAnim::None) ? 1.0f : ease;
            int totalEntries = (int)st.entries.size();
            float fanSy = st.scrollYFloat + st.scrollBounce;
            int viewTop = st.cardY;
            int viewBot = st.cardY + st.cardH;
            RECT fanViewRc{st.cardX, viewTop, st.cardX + st.cardW, viewBot};
            gp::GraphicsState fanClip = g.Save();
            g.SetClip(gp::Rect(0, viewTop, st.winW, st.cardH));

            // Determine if any item is actually crossing the top/bottom clip edge during active scrolling
            bool fanTopCrossed = false, fanBotCrossed = false;
            float fanSpanH = std::max(1.0f, (float)(st.cardH - itemStep));
            int pillPadX = Sc(st, 12);

            for (int i = 0; i < totalEntries; ++i) {
                // Filter strictly by SETTLED viewport position BEFORE open/close animation so off-screen
                // items never compress into a tight pile on first open or stream down on close!
                float settledCy = (float)baseY - ((float)(i * itemStep) - fanSy);
                if (settledCy + iconSz * 0.5f <= (float)viewTop + 0.5f ||
                    settledCy - iconSz * 0.5f >= (float)viewBot - 0.5f) {
                    continue;
                }
                if (settledCy - iconSz * 0.5f < (float)viewTop + 1.0f) fanTopCrossed = true;
                if (settledCy + iconSz * 0.5f > (float)viewBot - 1.0f) fanBotCrossed = true;

                // Animate only visible items cleanly from the dock edge (never squished on top of each other)
                float visDelta = (float)baseY - settledCy;
                float icCy = (float)baseY - visDelta * (0.28f + 0.72f * fanOpenE) + (1.0f - fanOpenE) * Sc(st, 26);
                float visFrac = std::clamp(visDelta / fanSpanH, 0.0f, 1.0f);
                float curveX = visFrac * visFrac * 18.0f * st.dpiScale * curveDir * fanOpenE;
                float icCx = (float)baseIconX + curveX;
                bool kbdSel = (st.selectedIdx == i);
                float pScale = ((st.pressedItemIdx == i) ? st.pressScale : 1.0f) * (0.86f + 0.14f * fanOpenE);
                float drawSz = (float)iconSz * pScale;

                auto ic = PeekItemIconPixelsShared(st.entries[i], darkFolderVar, false);
                if (!ic) {
                    if (totalEntries <= 10) ic = GetItemIconPixelsShared(st.entries[i], darkFolderVar, false);
                    else QueuePopupIconLoad(st.hwnd, st.entries[i], darkFolderVar);
                }
                if (ic && !ic->pixels.empty() && ic->w > 0 && ic->h > 0) {
                    if (bits && iconSz > 0) {
                        // Pre-filter once at exact Fan iconSz with WIC HighQualityCubic so 1:1 subpixel blitting
                        // eliminates >2x bilinear Nyquist shimmering & zero-snap transition when scroll stops!
                        if (ic->mipSz != iconSz || ic->mipPx.empty()) {
                            std::vector<BYTE> scaledMip;
                            if (ic->w == iconSz && ic->h == iconSz) {
                                ic->mipPx = ic->pixels;
                                ic->mipSz = iconSz;
                            } else if (ScalePixelsWIC(ic->pixels, ic->w, ic->h, iconSz, iconSz, scaledMip)) {
                                ic->mipPx = std::move(scaledMip);
                                ic->mipSz = iconSz;
                            }
                        }
                        BYTE const* srcPx = (ic->mipSz == iconSz && !ic->mipPx.empty()) ? ic->mipPx.data() : ic->pixels.data();
                        int srcW = (ic->mipSz == iconSz && !ic->mipPx.empty()) ? ic->mipSz : ic->w;
                        int srcH = (ic->mipSz == iconSz && !ic->mipPx.empty()) ? ic->mipSz : ic->h;
                        FastBlitScalePbgra((BYTE*)bits, st.winW, st.winH, srcPx, srcW, srcH,
                                           0, 0, srcW, srcH,
                                           icCx - drawSz * 0.5f, icCy - drawSz * 0.5f, drawSz, drawSz,
                                           255, BlitOp::Over, viewTop, viewBot);
                    } else {
                        gp::Bitmap bmp(ic->w, ic->h, ic->w * 4, PixelFormat32bppPARGB, ic->pixels.data());
                        g.DrawImage(&bmp, gp::RectF(icCx - drawSz * 0.5f, icCy - drawSz * 0.5f, drawSz, drawSz));
                    }
                }

                float pillVis = 0.0f;
                if (fanNameMode == StackNameMode::Always) {
                    pillVis = 1.0f;
                } else if (fanNameMode == StackNameMode::Hover) {
                    if (i == st.fanHoverPillIdx && st.fanHoverPillT > 0.01f) {
                        pillVis = st.fanHoverPillT;
                    } else if (kbdSel && st.fanHoverPillIdx < 0 && !st.fanScrollLocked && !isScrolling) {
                        pillVis = 1.0f;
                    }
                }

                if (pillVis > 0.01f) {
                    gp::RectF meas;
                    g.MeasureString(st.entries[i].cleanName.c_str(), -1, &fPill, gp::PointF(0, 0), &fmtLeft, &meas);
                    float fullPillW = (float)std::clamp((int)std::ceil(meas.Width) + pillPadX * 2, Sc(st, 34), Sc(st, 216));
                    float fullPillH = (float)Sc(st, 26);
                    float pe = (fanNameMode == StackNameMode::Hover)
                                   ? (1.0f - std::pow(1.0f - std::clamp(pillVis, 0.0f, 1.0f), 2.8f))
                                   : 1.0f;
                    float scP = (fanNameMode == StackNameMode::Hover) ? (0.90f + 0.10f * pe) : 1.0f;
                    float slideOff = (fanNameMode == StackNameMode::Hover)
                                         ? ((1.0f - pe) * (float)Sc(st, 11) * (st.fanLabelsLeft ? 1.0f : -1.0f))
                                         : 0.0f;
                    float pillW = fullPillW * scP;
                    float pillH = fullPillH * scP;
                    float basePillX = st.fanLabelsLeft
                                          ? (icCx - iconSz * 0.5f - (float)Sc(st, 8) - fullPillW)
                                          : (icCx + iconSz * 0.5f + (float)Sc(st, 8));
                    float pillMinX = (float)(st.cardX + Sc(st, 4));
                    float pillMaxX = std::max(pillMinX, (float)(st.cardX + st.cardW) - fullPillW - (float)Sc(st, 4));
                    basePillX = std::clamp(basePillX, pillMinX, pillMaxX);
                    // Anchor pill scale toward the icon side so it unfurls outward smoothly from the icon!
                    float pillX = (st.fanLabelsLeft ? (basePillX + (fullPillW - pillW)) : basePillX) + slideOff;
                    float pillY = icCy - pillH * 0.5f;

                    drawFrostedFanPill(pillX, pillY, pillW, pillH, kbdSel, pe);

                    BYTE txtA = (BYTE)std::clamp((int)std::lround(248.0f * pe), 0, 255);
                    if (txtA > 4) {
                        gp::SolidBrush pTxt(kbdSel ? gp::Color(txtA, 255, 255, 255)
                                                   : (dark ? gp::Color(txtA, 246, 248, 254) : gp::Color(txtA, 16, 18, 26)));
                        g.DrawString(st.entries[i].cleanName.c_str(), -1, &fPill,
                                     gp::RectF(pillX + (float)pillPadX * scP, pillY,
                                               std::max(8.0f, pillW - (float)(pillPadX * 2) * scP), pillH),
                                     &fmtCenter, &pTxt);
                    }

                    if (fanNameMode == StackNameMode::Always) {
                        RECT rawHit{
                            std::min((int)std::floor(basePillX), (int)std::floor(icCx - iconSz * 0.55f)),
                            (int)std::floor(icCy - itemStep * 0.48f),
                            std::max((int)std::ceil(basePillX + fullPillW), (int)std::ceil(icCx + iconSz * 0.55f)),
                            (int)std::ceil(icCy + itemStep * 0.48f)
                        };
                        RECT clipHit{};
                        if (IntersectRect(&clipHit, &rawHit, &fanViewRc)) st.hits.push_back({clipHit, HitArea::Item, i});
                    } else {
                        RECT rawHit{
                            (int)std::floor(icCx - iconSz * 0.58f),
                            (int)std::floor(icCy - itemStep * 0.48f),
                            (int)std::ceil(icCx + iconSz * 0.58f),
                            (int)std::ceil(icCy + itemStep * 0.48f)
                        };
                        RECT clipHit{};
                        if (IntersectRect(&clipHit, &rawHit, &fanViewRc)) st.hits.push_back({clipHit, HitArea::Item, i});
                    }
                } else {
                    RECT rawHit{
                        (int)std::floor(icCx - iconSz * 0.58f),
                        (int)std::floor(icCy - itemStep * 0.48f),
                        (int)std::ceil(icCx + iconSz * 0.58f),
                        (int)std::ceil(icCy + itemStep * 0.48f)
                    };
                    RECT clipHit{};
                    if (IntersectRect(&clipHit, &rawHit, &fanViewRc)) st.hits.push_back({clipHit, HitArea::Item, i});
                }
            }
            g.Restore(fanClip);

            // Soft feathered blur ONLY when an icon is actively crossing a clipped scroll edge
            // (at rest, all visible icons stay 100% full & razor-sharp!)
            if (st.maxScrollY > 0 && (fanTopCrossed || fanBotCrossed)) {
                float topFadeStr = fanTopCrossed ? std::clamp(((float)st.maxScrollY - fanSy) / (float)Sc(st, 22), 0.0f, 1.0f) : 0.0f;
                float botFadeStr = fanBotCrossed ? std::clamp(fanSy / (float)Sc(st, 22), 0.0f, 1.0f) : 0.0f;
                int fPx = std::min(Sc(st, 42), st.cardH / 3);
                auto featherFanBand = [&](int yStart, bool topEdge, float strength) {
                    if (strength <= 0.01f || fPx <= 2) return;
                    int y0 = std::clamp(yStart, 0, st.winH);
                    int y1 = std::clamp(yStart + fPx, y0, st.winH);
                    int bh = y1 - y0;
                    if (bh <= 1) return;
                    std::vector<BYTE> band((size_t)st.winW * bh * 4);
                    memcpy(band.data(), (BYTE*)bits + (size_t)y0 * st.winW * 4, band.size());
                    FastBoxBlurPbgra(band, st.winW, bh, std::max(2, Sc(st, 3)));
                    for (int row = 0; row < bh; ++row) {
                        float u = topEdge ? (((float)row + 0.5f) / (float)bh)
                                          : (((float)(bh - 1 - row) + 0.5f) / (float)bh);
                        float k = u * u * (3.0f - 2.0f * u);
                        float blurMix = (1.0f - k) * strength;
                        float alphaKeep = 1.0f - strength * (1.0f - k);
                        int aScale = (int)std::lround(std::clamp(alphaKeep, 0.0f, 1.0f) * 256.0f);
                        int bMix = (int)std::lround(std::clamp(blurMix, 0.0f, 1.0f) * 256.0f);
                        int sMix = 256 - bMix;
                        BYTE* dst = (BYTE*)bits + (size_t)(y0 + row) * st.winW * 4;
                        BYTE const* blr = band.data() + (size_t)row * st.winW * 4;
                        for (int c = 0; c < st.winW * 4; ++c) {
                            int v = (dst[c] * sMix + blr[c] * bMix + 128) >> 8;
                            dst[c] = (BYTE)((v * aScale + 128) >> 8);
                        }
                    }
                };
                featherFanBand(viewTop, true, topFadeStr);
                featherFanBand(viewBot - fPx, false, botFadeStr);
            }
        } else {
            EnsureStaticCardCache(st, lk, fillCol, dark, bgImg, solidMode);
            if (st.staticCardValid && st.staticCardPx.size() == (size_t)st.winW * st.winH * 4) {
                bool cardTransforming = (std::fabs(scaleX - 1.0f) > 0.001f || std::fabs(scaleY - 1.0f) > 0.001f || std::fabs(shiftY) > 0.1f);
                if (!cardTransforming) {
                    memcpy(bits, st.staticCardPx.data(), st.staticCardPx.size());
                } else {
                    gp::Bitmap scBmp(st.winW, st.winH, st.winW * 4, PixelFormat32bppPARGB, st.staticCardPx.data());
                    g.DrawImage(&scBmp, 0, 0);
                }
            }

            int hdrH = StackHeaderH(st);
            int padX = Sc(st, 14);
            int hx = st.cardX + padX;
            int hy = st.cardY;
            int rx = st.cardX + st.cardW - padX;

            FolderStackView effV = EffectiveViewFor(st);
            std::wstring titleStr = st.navStack.empty()
                                        ? FolderStackDisplayName(st.slotIdx)
                                        : PathLeafName(st.navStack.back());
            if (!st.navStack.empty()) {
                // Subfolder-only slim back button + breadcrumb trail (root level has ZERO top title/count/Explorer/+ clutter!)
                int btnH = Sc(st, 24);
                int btnY = hy + (hdrH - btnH) / 2;
                int bw = Sc(st, 26);
                RECT brc{hx, btnY, hx + bw, btnY + btnH};
                bool bhov = (st.hoverArea == HitArea::HeaderBack);
                gp::GraphicsPath bp;
                AddRoundPath(bp, (float)brc.left, (float)brc.top, (float)bw, (float)btnH, (float)Sc(st, 7));
                gp::SolidBrush bbg(bhov ? (dark ? gp::Color(62, 255, 255, 255) : gp::Color(38, 0, 0, 0))
                                        : (dark ? gp::Color(28, 255, 255, 255) : gp::Color(18, 0, 0, 0)));
                g.FillPath(&bbg, &bp);
                g.DrawString(L"‹", -1, &fTitle,
                             gp::RectF((float)brc.left, (float)(brc.top - Sc(st, 1)), (float)bw, (float)btnH),
                             &fmtCenter, &bInk);
                st.hits.push_back({brc, HitArea::HeaderBack, 0});
                hx += bw + Sc(st, 6);

                struct CrumbItem { std::wstring label; int depth; bool clickable; };
                std::vector<CrumbItem> crumbs;
                crumbs.push_back({FolderStackDisplayName(st.slotIdx), 0, true});
                for (size_t ci = 0; ci < st.navStack.size(); ++ci) {
                    crumbs.push_back({PathLeafName(st.navStack[ci]), (int)(ci + 1), ci + 1 < st.navStack.size()});
                }
                int availW = std::max(Sc(st, 70), rx - hx - Sc(st, 8));
                int sepW = Sc(st, 12);
                int padCrumb = Sc(st, 10);
                auto measureCrumb = [&](CrumbItem const& c, bool isCur) -> int {
                    gp::RectF mr;
                    g.MeasureString(c.label.c_str(), -1, isCur ? &fTitle : &fSub, gp::PointF(0, 0), &fmtLeft, &mr);
                    int maxW = isCur ? Sc(st, 150) : Sc(st, 96);
                    return std::min(maxW, (int)std::ceil(mr.Width) + (isCur ? Sc(st, 4) : padCrumb));
                };
                auto totalCrumbW = [&](std::vector<CrumbItem> const& list) -> int {
                    int tot = 0;
                    for (size_t i = 0; i < list.size(); ++i) {
                        if (i > 0) tot += sepW;
                        tot += measureCrumb(list[i], i + 1 == list.size());
                    }
                    return tot;
                };
                while (crumbs.size() > 3 && totalCrumbW(crumbs) > availW) {
                    crumbs.erase(crumbs.begin() + 1);
                    if (crumbs[1].label != L"…") {
                        crumbs.insert(crumbs.begin() + 1, {L"…", std::max(0, crumbs[1].depth - 1), true});
                    }
                }
                if (crumbs.size() == 3 && totalCrumbW(crumbs) > availW) crumbs[1].label = L"…";
                int cx = hx;
                for (size_t i = 0; i < crumbs.size(); ++i) {
                    bool isCur = (i + 1 == crumbs.size());
                    if (i > 0) {
                        g.DrawString(L"›", -1, &fSub,
                                     gp::RectF((float)cx, (float)btnY, (float)sepW, (float)btnH),
                                     &fmtCenter, &bSub);
                        cx += sepW;
                    }
                    int cw = measureCrumb(crumbs[i], isCur);
                    int remW = std::max(Sc(st, 28), rx - cx - Sc(st, 8));
                    if (cw > remW) cw = remW;
                    if (!isCur) {
                        RECT crc{cx, btnY, cx + cw, btnY + btnH};
                        bool chov = (st.hoverArea == HitArea::HeaderCrumb && st.hoverIdx == crumbs[i].depth);
                        if (chov) {
                            gp::GraphicsPath cp;
                            AddRoundPath(cp, (float)crc.left, (float)crc.top, (float)cw, (float)btnH, (float)Sc(st, 6));
                            gp::SolidBrush cbg(dark ? gp::Color(52, 255, 255, 255) : gp::Color(30, 0, 0, 0));
                            g.FillPath(&cbg, &cp);
                        }
                        g.DrawString(crumbs[i].label.c_str(), -1, &fSub,
                                     gp::RectF((float)(crc.left + Sc(st, 3)), (float)crc.top,
                                               (float)std::max(10, cw - Sc(st, 6)), (float)btnH),
                                     &fmtCenter, chov ? &bInk : &bSub);
                        st.hits.push_back({crc, HitArea::HeaderCrumb, crumbs[i].depth});
                    } else {
                        g.DrawString(crumbs[i].label.c_str(), -1, &fTitle,
                                     gp::RectF((float)cx, (float)hy, (float)cw, (float)hdrH),
                                     &fmtLeft, &bInk);
                    }
                    cx += cw;
                    if (cx + Sc(st, 12) >= rx) break;
                }
            }

            int searchH = st.searchBarShown ? Sc(st, 36) : 0;
            if (st.searchBarShown) {
                int sy = st.cardY + hdrH + Sc(st, 2);
                int sh = Sc(st, 28);

                // Right-docked macOS segmented sort-order capsule: [ Name | Recent | Type ]
                bool isCustomRoot = (st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) && st.navStack.empty() && !g_settings.folderStackItems[st.slotIdx].empty();
                bool showActiveSort = !isCustomRoot || st.sortOverrideOnCustom;
                bool compactHdr = (st.cardW < Sc(st, 390));
                int segPad = Sc(st, 2);
                int wName = compactHdr ? Sc(st, 38) : Sc(st, 48);
                int wRec  = compactHdr ? Sc(st, 45) : Sc(st, 56);
                int wType = compactHdr ? Sc(st, 35) : Sc(st, 44);
                int segGap = compactHdr ? Sc(st, 1) : Sc(st, 2);
                int segTotalW = segPad * 2 + wName + wRec + wType + segGap * 2;
                int segX = st.cardX + st.cardW - padX - segTotalW;
                float segR = sh * 0.5f;
                {
                    gp::GraphicsPath trkP;
                    AddRoundPath(trkP, (float)segX, (float)sy, (float)segTotalW, (float)sh, segR);
                    gp::SolidBrush trkBg(dark ? gp::Color(24, 255, 255, 255) : (solidMode ? gp::Color(255, 229, 233, 242) : gp::Color(24, 0, 0, 0)));
                    g.FillPath(&trkBg, &trkP);
                    gp::Pen trkRim(dark ? gp::Color(40, 255, 255, 255) : gp::Color(40, 20, 24, 34), 1.0f);
                    gp::GraphicsPath trkRimP;
                    AddRoundPath(trkRimP, (float)segX + 0.5f, (float)sy + 0.5f,
                                 (float)segTotalW - 1.0f, (float)sh - 1.0f, segR);
                    g.DrawPath(&trkRim, &trkRimP);
                }

                struct SortPillSpec { FolderStackSort mode; HitArea area; PCWSTR lbl; int w; };
                SortPillSpec sortSpecs[3] = {
                    {FolderStackSort::Name,   HitArea::HeaderSortName,   L"Name",   wName},
                    {FolderStackSort::Recent, HitArea::HeaderSortRecent, L"Recent", wRec},
                    {FolderStackSort::Type,   HitArea::HeaderSortType,   L"Type",   wType},
                };
                int spx = segX + segPad;
                int spy = sy + segPad;
                int sph = sh - segPad * 2;
                FolderStackSort curSlotSort = (st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSorts[st.slotIdx] : FolderStackSort::Recent;
                RECT sortRcs[3]{};
                int actSortIdx = -1;
                for (int si = 0; si < 3; ++si) {
                    sortRcs[si] = {spx, spy, spx + sortSpecs[si].w, spy + sph};
                    if (showActiveSort && curSlotSort == sortSpecs[si].mode) actSortIdx = si;
                    spx += sortSpecs[si].w + segGap;
                }
                for (int si = 0; si < 3; ++si) {
                    bool act = (si == actSortIdx);
                    bool hov = (st.hoverArea == sortSpecs[si].area);
                    if (!act && hov) {
                        float sr2 = sph * 0.5f;
                        gp::GraphicsPath pp;
                        AddRoundPath(pp, (float)sortRcs[si].left, (float)sortRcs[si].top, (float)sortSpecs[si].w, (float)sph, sr2);
                        gp::SolidBrush pbg(dark ? gp::Color(34, 255, 255, 255) : gp::Color(20, 0, 0, 0));
                        g.FillPath(&pbg, &pp);
                    }
                }
                if (actSortIdx >= 0) {
                    float targetRelX = (float)(sortRcs[actSortIdx].left - st.cardX);
                    float targetW = (float)sortSpecs[actSortIdx].w;
                    if (st.sortPillX < 0.0f) { st.sortPillX = targetRelX; st.sortPillW = targetW; }
                    float drawPx = (float)st.cardX + st.sortPillX;
                    float sr2 = sph * 0.5f;
                    gp::GraphicsPath pp;
                    AddRoundPath(pp, drawPx, (float)spy, st.sortPillW, (float)sph, sr2);
                    gp::LinearGradientBrush ag(
                        gp::PointF(drawPx, (float)spy - 1.0f),
                        gp::PointF(drawPx, (float)(spy + sph) + 1.0f),
                        dark ? gp::Color(84, 255, 255, 255) : (solidMode ? gp::Color(255, 255, 255, 255) : gp::Color(238, 255, 255, 255)),
                        dark ? gp::Color(46, 232, 240, 255) : (solidMode ? gp::Color(255, 248, 250, 255) : gp::Color(206, 244, 248, 255)));
                    ag.SetWrapMode(gp::WrapModeTileFlipXY);
                    g.FillPath(&ag, &pp);
                    gp::LinearGradientBrush rimG(
                        gp::PointF(drawPx, (float)spy),
                        gp::PointF(drawPx, (float)(spy + sph)),
                        dark ? gp::Color(115, 255, 255, 255) : gp::Color(235, 255, 255, 255),
                        dark ? gp::Color(44, 255, 255, 255) : gp::Color(58, 20, 24, 34));
                    gp::Pen rimP(&rimG, 1.0f);
                    gp::GraphicsPath rp;
                    AddRoundPath(rp, drawPx + 0.5f, (float)spy + 0.5f, st.sortPillW - 1.0f, (float)sph - 1.0f, std::max(1.0f, sr2 - 0.5f));
                    g.DrawPath(&rimP, &rp);
                }
                for (int si = 0; si < 3; ++si) {
                    auto const& spSpec = sortSpecs[si];
                    bool act = (si == actSortIdx);
                    std::wstring lblStr = spSpec.lbl;
                    if (act && st.sortReversed) {
                        lblStr += (spSpec.mode == FolderStackSort::Recent) ? L" ↑" : L" ↓";
                    }
                    gp::SolidBrush ptb(act ? (dark ? gp::Color(255, 255, 255, 255) : gp::Color(248, 16, 18, 26))
                                           : (dark ? gp::Color(214, 232, 238, 248) : gp::Color(210, 36, 40, 52)));
                    g.DrawString(lblStr.c_str(), -1, &fSub,
                                 gp::RectF((float)sortRcs[si].left, (float)sortRcs[si].top, (float)spSpec.w, (float)sph),
                                 &fmtCenter, &ptb);
                    st.hits.push_back({sortRcs[si], spSpec.area, 0});
                }

                // Left live search pill sharing the sub-header toolbar
                int sx = st.cardX + padX;
                int sw = std::max(Sc(st, 74), segX - sx - Sc(st, 6));
                RECT sRc{sx, sy, sx + sw, sy + sh};
                bool sHov = (st.hoverArea == HitArea::SearchBox);
                float sr = (float)Sc(st, 8);
                gp::GraphicsPath sp;
                AddRoundPath(sp, (float)sRc.left, (float)sRc.top, (float)sw, (float)sh, sr);
                gp::SolidBrush sBg(st.filterFocused
                                       ? (dark ? gp::Color(52, 255, 255, 255) : (solidMode ? gp::Color(255, 255, 255, 255) : gp::Color(228, 255, 255, 255)))
                                       : (sHov ? (dark ? gp::Color(40, 255, 255, 255) : (solidMode ? gp::Color(255, 242, 245, 252) : gp::Color(186, 255, 255, 255)))
                                               : (dark ? gp::Color(28, 255, 255, 255) : (solidMode ? gp::Color(255, 234, 238, 246) : gp::Color(152, 255, 255, 255)))));
                g.FillPath(&sBg, &sp);
                gp::Pen sRim(st.filterFocused
                                 ? gp::Color(215, acc.R, acc.G, acc.B)
                                 : (dark ? gp::Color(48, 255, 255, 255) : gp::Color(48, 20, 24, 34)),
                             st.filterFocused ? 1.35f : 1.0f);
                gp::GraphicsPath sRimP;
                AddRoundPath(sRimP, (float)sRc.left + 0.5f, (float)sRc.top + 0.5f,
                             (float)sw - 1.0f, (float)sh - 1.0f, sr);
                g.DrawPath(&sRim, &sRimP);

                // Crisp vector magnifying glass icon
                float mgR = 4.6f * st.dpiScale;
                float mgX = (float)(sRc.left + Sc(st, 10));
                float mgCy = (float)(sRc.top + sh * 0.5f);
                gp::Pen mgPen(dark ? gp::Color(186, 215, 222, 236) : gp::Color(205, 48, 52, 66),
                              1.45f * st.dpiScale);
                mgPen.SetStartCap(gp::LineCapRound);
                mgPen.SetEndCap(gp::LineCapRound);
                g.DrawEllipse(&mgPen, mgX, mgCy - mgR - 0.8f * st.dpiScale, mgR * 2.0f, mgR * 2.0f);
                g.DrawLine(&mgPen, mgX + mgR * 1.72f, mgCy + mgR * 0.62f,
                           mgX + mgR * 2.38f, mgCy + mgR * 1.28f);

                st.hits.push_back({sRc, HitArea::SearchBox, 0});

                int txtRight = sRc.right - Sc(st, 8);
                int txtX = sRc.left + Sc(st, 28);
                if (st.renamingItem) {
                    int tagW = Sc(st, 52);
                    gp::GraphicsPath rtp;
                    AddRoundPath(rtp, (float)(sRc.left + Sc(st, 3)), (float)(sRc.top + Sc(st, 3)),
                                 (float)tagW, (float)(sh - Sc(st, 6)), (float)Sc(st, 6));
                    gp::SolidBrush rtBg(gp::Color(225, acc.R, acc.G, acc.B));
                    g.FillPath(&rtBg, &rtp);
                    gp::SolidBrush bWt(gp::Color(255, 255, 255, 255));
                    g.DrawString(L"Rename", -1, &fSub,
                                 gp::RectF((float)(sRc.left + Sc(st, 3)), (float)sRc.top, (float)tagW, (float)sh),
                                 &fmtCenter, &bWt);
                    txtX = sRc.left + tagW + Sc(st, 9);

                    int rw = Sc(st, 44);
                    int rx2 = sRc.right - rw - Sc(st, 3);
                    RECT rRc{rx2, sRc.top + Sc(st, 3), rx2 + rw, sRc.bottom - Sc(st, 3)};
                    gp::GraphicsPath rrp;
                    AddRoundPath(rrp, (float)rRc.left, (float)rRc.top, (float)rw, (float)(rRc.bottom - rRc.top), (float)Sc(st, 6));
                    gp::SolidBrush rrBg(dark ? gp::Color(54, 255, 255, 255) : gp::Color(32, 0, 0, 0));
                    g.FillPath(&rrBg, &rrp);
                    g.DrawString(L"Reset", -1, &fSub,
                                 gp::RectF((float)rRc.left, (float)rRc.top, (float)rw, (float)(rRc.bottom - rRc.top)),
                                 &fmtCenter, &bInk);
                    st.hits.push_back({rRc, HitArea::RenameResetBtn, 0});
                    txtRight = rx2 - Sc(st, 5);
                } else if (!st.filterQuery.empty()) {
                    int cw = Sc(st, 20);
                    int cx = sRc.right - cw - Sc(st, 5);
                    int cy = sRc.top + (sh - cw) / 2;
                    RECT cRc{cx, cy, cx + cw, cy + cw};
                    bool cHov = (st.hoverArea == HitArea::SearchClear);
                    gp::SolidBrush cBg(cHov ? (dark ? gp::Color(76, 255, 255, 255) : gp::Color(46, 0, 0, 0))
                                            : (dark ? gp::Color(42, 255, 255, 255) : gp::Color(24, 0, 0, 0)));
                    float ccx = (float)cRc.left + cw * 0.5f;
                    float ccy = (float)cRc.top + cw * 0.5f;
                    float cr = std::max(4.0f, (cw - 2.0f) * 0.5f);
                    g.FillEllipse(&cBg, ccx - cr, ccy - cr, cr * 2.0f, cr * 2.0f);
                    float xr = 3.2f * st.dpiScale;
                    gp::Pen xPen(dark ? gp::Color(235, 246, 248, 254) : gp::Color(235, 16, 18, 26),
                                 std::max(1.25f, 1.45f * st.dpiScale));
                    xPen.SetStartCap(gp::LineCapRound);
                    xPen.SetEndCap(gp::LineCapRound);
                    g.DrawLine(&xPen, ccx - xr, ccy - xr, ccx + xr, ccy + xr);
                    g.DrawLine(&xPen, ccx + xr, ccy - xr, ccx - xr, ccy + xr);
                    st.hits.push_back({cRc, HitArea::SearchClear, 0});
                    txtRight = cx - Sc(st, 4);
                }

                int txtW = std::max(Sc(st, 40), txtRight - txtX);
                gp::RectF tRect((float)txtX, (float)sRc.top, (float)txtW, (float)sh);
                std::wstring const& editTxt = st.renamingItem ? st.renameBuf : st.filterQuery;
                size_t editCaret = st.renamingItem ? st.renameCaret : st.filterCaret;
                if (editTxt.empty()) {
                    std::wstring ph = st.renamingItem ? L"Enter name (Enter = Save)"
                                    : ((sw >= Sc(st, 220)) ? (L"Filter " + titleStr) : L"Filter");
                    g.DrawString(ph.c_str(), -1, &fSub, tRect, &fmtLeft, &bSub);
                } else {
                    g.DrawString(editTxt.c_str(), -1, &fListTitle, tRect, &fmtLeft, &bInk);
                }
                if ((st.filterFocused || st.renamingItem) && st.caretOn && st.visible && !st.closing) {
                    std::wstring before = editTxt.substr(0, std::min(editCaret, editTxt.size()));
                    float caretX = (float)txtX;
                    if (!before.empty()) {
                        gp::RectF bm;
                        g.MeasureString(before.c_str(), -1, &fListTitle, gp::PointF(0, 0), &fmtLeft, &bm);
                        caretX += bm.Width + 1.0f;
                    }
                    caretX = std::min(caretX, (float)(txtX + txtW - 1));
                    gp::Pen cPen(dark ? gp::Color(235, 255, 255, 255) : gp::Color(235, 20, 22, 30),
                                 1.4f * st.dpiScale);
                    g.DrawLine(&cPen, caretX, (float)(sRc.top + Sc(st, 6)),
                               caretX, (float)(sRc.bottom - Sc(st, 6)));
                }
            }

            // Soft scroll edge blur handles the header transition cleanly (no hard separator line needed)

            int listX = st.cardX + Sc(st, 10);
            int listY = st.cardY + hdrH + searchH + Sc(st, 6);
            int listW = st.cardW - Sc(st, 20);
            int listH = std::max(Sc(st, 40), st.cardH - hdrH - searchH - Sc(st, 14));
            st.listRc = {listX, listY, listX + listW, listY + listH};

            ScrollEdgeFadeGuard edgeFade;
            if (st.maxScrollY > 0) {
                edgeFade.Capture((BYTE*)bits, st.winW, st.winH, listX, listY, listW, listH, Sc(st, 24));
            }
            gp::GraphicsState clipState = g.Save();
            g.SetClip(gp::Rect(listX, listY, listW, listH));
            if (st.navAnimT < 1.0f && st.navDir != 0) {
                float nt = std::clamp(st.navAnimT, 0.0f, 1.0f);
                float ne = 1.0f - (1.0f - nt) * (1.0f - nt) * (1.0f - nt);
                if (st.navDir == 1 || st.navDir == -1) {
                    float dxNav = (1.0f - ne) * (float)Sc(st, 30) * (float)st.navDir;
                    g.TranslateTransform(dxNav, 0.0f);
                }
            }

            int syOff = (int)std::lround(st.scrollYFloat + st.scrollBounce);
            if (st.entries.empty()) {
                std::wstring emptyMsg = !st.filterQuery.empty()
                                            ? (L"No matches for \"" + st.filterQuery + L"\" — press Esc to clear")
                                            : (st.slotIdx == kTrayAppsSlot
                                                   ? L"No background apps in tray"
                                                   : L"Empty stack — right-click to manage items");
                g.DrawString(emptyMsg.c_str(), -1, &fSub,
                             gp::RectF((float)listX, (float)listY, (float)listW, (float)listH),
                             &fmtCenter, &bSub);
            } else if (effV == FolderStackView::List) {
                int rowH = Sc(st, 38);
                int icSz = Sc(st, 26);
                int rowRightInset = (st.maxScrollY > 0) ? Sc(st, 8) : Sc(st, 2);
                bool hideTags = g_settings.folderStackHideListTags;
                for (int i = 0; i < (int)st.entries.size(); ++i) {
                    int ry = listY + Sc(st, 2) + i * rowH - syOff;
                    if (ry + rowH < listY || ry > listY + listH) continue;
                    RECT rowRc{listX + Sc(st, 2), ry, listX + listW - rowRightInset, ry + rowH - Sc(st, 2)};
                    bool sel = (st.selectedIdx == i);
                    bool hov = (st.hoverArea == HitArea::Item && st.hoverIdx == i);
                    bool pressedRow = (st.pressedItemIdx == i && st.pressDown);
                    // Crisp macOS translucent press/selection/hover pill (no jarring whole-row zoom!)
                    if (pressedRow || sel || hov) {
                        gp::GraphicsPath rp;
                        AddRoundPath(rp, (float)rowRc.left, (float)rowRc.top,
                                     (float)(rowRc.right - rowRc.left), (float)(rowRc.bottom - rowRc.top),
                                     (float)Sc(st, 8));
                        gp::SolidBrush hbr(pressedRow ? (dark ? gp::Color(62, 255, 255, 255) : gp::Color(34, 0, 0, 0))
                                         : sel        ? gp::Color(dark ? 86 : 40, acc.R, acc.G, acc.B)
                                                      : (dark ? gp::Color(26, 255, 255, 255) : gp::Color(15, 0, 0, 0)));
                        g.FillPath(&hbr, &rp);
                    }
                    auto ic = PeekItemIconPixelsShared(st.entries[i], darkFolderVar, false);
                    int iy = rowRc.top + ((rowRc.bottom - rowRc.top) - icSz) / 2;
                    if (ic && !ic->pixels.empty() && ic->w > 0 && ic->h > 0) {
                        gp::Bitmap bmp(ic->w, ic->h, ic->w * 4, PixelFormat32bppPARGB, ic->pixels.data());
                        g.DrawImage(&bmp, gp::RectF((float)(rowRc.left + Sc(st, 8)), (float)iy,
                                                    (float)icSz, (float)icSz));
                    } else {
                        gp::GraphicsPath ph;
                        AddRoundPath(ph, (float)(rowRc.left + Sc(st, 8)), (float)iy, (float)icSz, (float)icSz, (float)Sc(st, 6));
                        gp::SolidBrush phBr(dark ? gp::Color(26, 255, 255, 255) : gp::Color(16, 0, 0, 0));
                        g.FillPath(&phBr, &ph);
                        QueuePopupIconLoad(st.hwnd, st.entries[i], darkFolderVar);
                    }
                    int tx = rowRc.left + Sc(st, 42);
                    int tagW = hideTags ? 0 : Sc(st, 58);
                    int chevW = (!hideTags && st.entries[i].isDir) ? Sc(st, 16) : 0;
                    int nameW = std::max(Sc(st, 60), (int)(rowRc.right - tx - tagW - chevW - Sc(st, 8)));
                    g.DrawString(st.entries[i].cleanName.c_str(), -1, &fListTitle,
                                 gp::RectF((float)tx, (float)rowRc.top, (float)nameW,
                                           (float)(rowRc.bottom - rowRc.top)),
                                 &fmtLeft, &bInk);
                    if (!hideTags) {
                        gp::StringFormat fmtRight(gp::StringFormat::GenericTypographic());
                        fmtRight.SetAlignment(gp::StringAlignmentFar);
                        fmtRight.SetLineAlignment(gp::StringAlignmentCenter);
                        fmtRight.SetFormatFlags(gp::StringFormatFlagsNoWrap);
                        g.DrawString(st.entries[i].extLabel.c_str(), -1, &fSub,
                                     gp::RectF((float)(rowRc.right - tagW - chevW - Sc(st, 8)), (float)rowRc.top,
                                               (float)tagW, (float)(rowRc.bottom - rowRc.top)),
                                     &fmtRight, &bSub);
                        if (st.entries[i].isDir) {
                            g.DrawString(L"›", -1, &fTitle,
                                         gp::RectF((float)(rowRc.right - chevW - Sc(st, 4)), (float)rowRc.top,
                                                   (float)chevW, (float)(rowRc.bottom - rowRc.top)),
                                         &fmtCenter, &bSub);
                        }
                    }
                    RECT clipHit{};
                    if (IntersectRect(&clipHit, &rowRc, &st.listRc)) {
                        st.hits.push_back({clipHit, HitArea::Item, i});
                    }
                }
            } else {
                int gridRightGutter = (st.maxScrollY > 0) ? Sc(st, 8) : 0;
                auto gm = ComputeStackGridMetrics(st, st.cardW - gridRightGutter);
                int cols = gm.cols;
                int gapX = gm.gapX;
                int gapY = gm.gapY;
                int cellW = gm.cellW;
                bool hideNames = (ActiveNamesMode(st) == StackNameMode::Hidden);
                int cellH = gm.cellH;
                int icSz = gm.icSz;
                int gridAvailW = std::max(Sc(st, 80), listW - gridRightGutter);
                int innerGridW = cols * cellW + std::max(0, cols - 1) * gapX;
                int gridStartX = listX + std::max(0, (gridAvailW - innerGridW) / 2);
                for (int i = 0; i < (int)st.entries.size(); ++i) {
                    int r = i / cols;
                    int c = i % cols;
                    int cx = gridStartX + c * (cellW + gapX);
                    int cy = listY + Sc(st, 4) + r * (cellH + gapY) - syOff;
                    if (cy + cellH < listY || cy > listY + listH) continue;
                    RECT cellRc{cx, cy, cx + cellW, cy + cellH};
                    // NO outline border on Grid items; tactile click zoom-in / zoom-out instead!
                    float pScale = (st.pressedItemIdx == i) ? st.pressScale : 1.0f;
                    auto ic = PeekItemIconPixelsShared(st.entries[i], darkFolderVar, false);
                    float drawSz = (float)icSz * pScale;
                    float ix = std::floor(cx + (cellW - drawSz) * 0.5f);
                    float iy = hideNames
                                   ? std::floor(cy + (cellH - drawSz) * 0.5f)
                                   : std::floor(cy + Sc(st, 6) + (icSz - drawSz) * 0.5f);
                    if (ic && !ic->pixels.empty() && ic->w > 0 && ic->h > 0) {
                        gp::Bitmap bmp(ic->w, ic->h, ic->w * 4, PixelFormat32bppPARGB, ic->pixels.data());
                        g.DrawImage(&bmp, gp::RectF(ix, iy, drawSz, drawSz));
                    } else {
                        gp::GraphicsPath ph;
                        AddRoundPath(ph, ix, iy, drawSz, drawSz, (float)Sc(st, 10));
                        gp::SolidBrush phBr(dark ? gp::Color(26, 255, 255, 255) : gp::Color(16, 0, 0, 0));
                        g.FillPath(&phBr, &ph);
                        QueuePopupIconLoad(st.hwnd, st.entries[i], darkFolderVar);
                    }
                    if (!hideNames) {
                        int lblTop = cy + Sc(st, 6) + icSz + Sc(st, 4);
                        int lblH = std::max(Sc(st, 20), cellH - (lblTop - cy) - Sc(st, 2));
                        g.DrawString(st.entries[i].cleanName.c_str(), -1, &fItem,
                                     gp::RectF((float)(cx + Sc(st, 2)), (float)lblTop,
                                               (float)(cellW - Sc(st, 4)), (float)lblH),
                                     &fmtWrap, &bInk);
                    }
                    RECT clipHit{};
                    if (IntersectRect(&clipHit, &cellRc, &st.listRc)) {
                        st.hits.push_back({clipHit, HitArea::Item, i});
                    }
                }
            }
            g.Restore(clipState);
            if (st.sortFadeT < 1.0f && st.sortFadeW == st.winW && st.sortFadeH == st.winH &&
                st.sortFadeFromPx.size() == (size_t)st.winW * st.winH * 4) {
                float sfT = std::clamp(st.sortFadeT, 0.0f, 1.0f);
                float sfE = 1.0f - std::pow(1.0f - sfT, 3.0f);
                int newWgt = (int)std::lround(sfE * 256.0f);
                int oldWgt = 256 - newWgt;
                int x0 = std::clamp(listX, 0, st.winW), x1 = std::clamp(listX + listW, x0, st.winW);
                int y0 = std::clamp(listY, 0, st.winH), y1 = std::clamp(listY + listH, y0, st.winH);
                for (int yy = y0; yy < y1; ++yy) {
                    BYTE* dRow = (BYTE*)bits + ((size_t)yy * st.winW + x0) * 4;
                    BYTE const* sRow = st.sortFadeFromPx.data() + ((size_t)yy * st.winW + x0) * 4;
                    int cnt = (x1 - x0) * 4;
                    for (int ci = 0; ci < cnt; ++ci) {
                        dRow[ci] = (BYTE)((sRow[ci] * oldWgt + dRow[ci] * newWgt + 128) >> 8);
                    }
                }
            }
            if (st.maxScrollY > 0) {
                float effSy = st.scrollYFloat + st.scrollBounce;
                float topFade = std::clamp(effSy / (float)Sc(st, 18), 0.0f, 1.0f);
                float botFade = std::clamp(((float)st.maxScrollY - effSy) / (float)Sc(st, 18), 0.0f, 1.0f);
                edgeFade.Apply(topFade, botFade);
            }

            st.scrollTrackRc = {};
            st.scrollThumbRc = {};
            if (st.maxScrollY > 0 && st.scrollAlpha > 0.02f) {
                float effAlpha = st.scrollAlpha;
                int trackW = Sc(st, 10);
                int gutterR = st.cardX + st.cardW - Sc(st, 5);
                int sbPadY = std::min(Sc(st, 12), std::max(Sc(st, 4), listH / 6));
                st.scrollTrackRc = {gutterR - trackW, listY + sbPadY,
                                    gutterR, listY + listH - sbPadY};
                int trackH = std::max(1, (int)(st.scrollTrackRc.bottom - st.scrollTrackRc.top));
                int totalContentH = listH + st.maxScrollY;
                int minThumb = std::min(Sc(st, 26), trackH);
                int thumbH = std::clamp((int)std::lround((double)listH * trackH / totalContentH),
                                        minThumb, trackH);
                float clampedSy = std::clamp(st.scrollYFloat + st.scrollBounce, 0.0f, (float)st.maxScrollY);
                int thumbY = st.scrollTrackRc.top +
                             (int)std::lround((double)clampedSy / st.maxScrollY * (trackH - thumbH));
                float barW = (4.0f + 2.0f * st.scrollExpand) * st.dpiScale;
                float barX = (float)gutterR - barW - 0.5f * st.dpiScale;
                st.scrollThumbRc = {(int)std::floor(barX - 4.0f), thumbY,
                                    gutterR + Sc(st, 2), thumbY + thumbH};
                BYTE sa = (BYTE)std::clamp((int)std::lround((dark ? 155.0f : 115.0f) * effAlpha), 0, 220);
                gp::GraphicsPath tp;
                AddRoundPath(tp, barX, (float)thumbY, barW, (float)thumbH, barW * 0.5f);
                gp::SolidBrush tbr(dark ? gp::Color(sa, 255, 255, 255) : gp::Color(sa, 20, 22, 30));
                g.FillPath(&tbr, &tp);
                st.hits.push_back({st.scrollTrackRc, HitArea::ScrollTrack, 0});
                st.hits.push_back({st.scrollThumbRc, HitArea::ScrollThumb, 0});
            }
        }
    }

    if (!st.isFanMode && !st.morphing && (st.capturingSnap || p >= 0.999f)) {
        size_t szBytes = (size_t)st.winW * st.winH * 4;
        st.animSnapPx.resize(szBytes);
        memcpy(st.animSnapPx.data(), bits, szBytes);
        st.animSnapW = st.winW;
        st.animSnapH = st.winH;
        st.animSnapValid = true;
    }
    if (!st.capturingSnap) {
        POINT ptSrc{0, 0};
        POINT ptDst{st.winX, st.winY};
        SIZE szWnd{st.winW, st.winH};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, layerAlpha, AC_SRC_ALPHA};
        UpdateLayeredWindow(st.hwnd, nullptr, &ptDst, &szWnd, memDC, &ptSrc, 0, &bf, ULW_ALPHA);
    }

}

HitBox const* HitTest(PopupState const& st, int mx, int my) {
    for (int i = (int)st.hits.size() - 1; i >= 0; --i) {
        if (PtInRect(&st.hits[i].rc, POINT{mx, my})) return &st.hits[i];
    }
    return nullptr;
}

void SyncPopupScrollInfo(PopupState const& st) {
    if (!st.hwnd) return;
    int viewH = std::max(1, (int)(st.listRc.bottom - st.listRc.top));
    SCROLLINFO si{sizeof(si)};
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = std::max(1, st.maxScrollY + viewH);
    si.nPage = (UINT)viewH;
    si.nPos = std::clamp((int)std::lround(st.scrollYFloat), 0, std::max(0, st.maxScrollY));
    SetScrollInfo(st.hwnd, SB_VERT, &si, FALSE);
}

void ApplyPopupScrollDelta(PopupState& st, float deltaPx, bool smooth) {
    if (st.maxScrollY <= 0) return;
    // Fan stacks grow upward from the dock (index 0 at bottom, hidden items above top edge),
    // so scrollY increases as the user scrolls UP toward higher items.
    if (st.isFanMode) {
        deltaPx = -deltaPx;
        st.fanScrollLocked = true;
        POINT ptCur{};
        if (GetCursorPos(&ptCur) && ScreenToClient(st.hwnd, &ptCur)) {
            st.fanScrollLockPt = ptCur;
        }
        if (st.hoverArea == HitArea::Item) {
            st.hoverArea = HitArea::None;
            st.hoverIdx = -1;
        }
    }
    ULONGLONG now = GetTickCount64();
    double nowQ = NowMsPrecise();
    if (smooth) {
        bool wasTrulyIdle = !st.animActive && (nowQ - st.lastScrollPaintMs > 36.0);
        ULONGLONG gap = (st.lastWheelMs > 0 && now >= st.lastWheelMs) ? (now - st.lastWheelMs) : 999ULL;
        st.lastWheelMs = now;
        if (gap < 110ULL) st.wheelBoost = std::min(1.25f, st.wheelBoost + 0.06f);
        else st.wheelBoost = 1.0f;
        float scaledDelta = deltaPx * st.wheelBoost;
        float maxBounce = (float)Sc(st, 46);
        // Smooth continuous rubber-band overscroll: holding 2 fingers pulls smoothly up to +-46px with ZERO fight-back shake!
        if (st.targetBounce < -0.1f && scaledDelta > 0.0f) {
            float absorb = std::min(-st.targetBounce, scaledDelta * 0.65f);
            st.targetBounce += absorb;
            scaledDelta -= absorb / 0.65f;
        } else if (st.targetBounce > 0.1f && scaledDelta < 0.0f) {
            float absorb = std::min(st.targetBounce, -scaledDelta * 0.65f);
            st.targetBounce -= absorb;
            scaledDelta += absorb / 0.65f;
        }
        float nextTarget = st.targetScrollY + scaledDelta;
        if (nextTarget < 0.0f) {
            float over = -nextTarget;
            float roomFrac = std::clamp((maxBounce + st.targetBounce) / std::max(1.0f, maxBounce), 0.05f, 1.0f);
            st.targetBounce = std::max(-maxBounce, st.targetBounce - over * 0.42f * roomFrac);
            st.targetScrollY = 0.0f;
            st.lastOverscrollMs = nowQ;
        } else if (nextTarget > (float)st.maxScrollY) {
            float over = nextTarget - (float)st.maxScrollY;
            float roomFrac = std::clamp((maxBounce - st.targetBounce) / std::max(1.0f, maxBounce), 0.05f, 1.0f);
            st.targetBounce = std::min(maxBounce, st.targetBounce + over * 0.42f * roomFrac);
            st.targetScrollY = (float)st.maxScrollY;
            st.lastOverscrollMs = nowQ;
        } else {
            st.targetScrollY = nextTarget;
            if (std::fabs(st.targetBounce) > 0.05f) st.targetBounce = 0.0f;
        }
        st.scrollBounceVel = 0.0f;
        st.animActive = true;
        st.scrollShowUntil = now + 950;
        st.scrollAlpha = std::max(st.scrollAlpha, 0.90f);
        if (wasTrulyIdle) {
            st.scrollYFloat += (st.targetScrollY - st.scrollYFloat) * 0.35f;
            st.scrollBounce += (st.targetBounce - st.scrollBounce) * 0.35f;
            st.lastScrollPaintMs = nowQ;
            st.lastTickMs = nowQ;
            SyncPopupScrollInfo(st);
            RenderPopup(st);
        }
    } else {
        st.targetScrollY = std::clamp(st.targetScrollY + deltaPx, 0.0f, (float)st.maxScrollY);
        st.scrollYFloat = st.targetScrollY;
        st.scrollBounce = 0.0f;
        st.targetBounce = 0.0f;
        st.scrollBounceVel = 0.0f;
        st.lastScrollPaintMs = nowQ;
        st.scrollShowUntil = now + 950;
        st.scrollAlpha = std::max(st.scrollAlpha, 0.90f);
        SyncPopupScrollInfo(st);
        RenderPopup(st);
    }
    SetPopupHighResTimer(true, st.highResTimer);
    SetTimer(st.hwnd, kAnimTimerId, kAnimTickMs, nullptr);
}

void ClearFilterState(PopupState& st) {
    st.filterQuery.clear();
    st.filterFocused = false;
    st.filterCaret = 0;
    st.caretOn = true;
    if (st.hwnd) KillTimer(st.hwnd, kCaretTimerId);
}

void BeginClose(PopupState& st, bool immediate = false) {
    if (!st.visible) return;
    st.filterFocused = false;
    if (st.hwnd) {
        KillTimer(st.hwnd, kCaretTimerId);
        if (!st.reopenAfterClose) {
            // Immediately drop TOPMOST so any newly launched or focused app always rises cleanly on top!
            SetWindowPos(st.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
    g_lastClosedSlot.store(st.slotIdx, std::memory_order_relaxed);
    g_lastClosedMs.store(GetTickCount64(), std::memory_order_relaxed);
    if (st.cardW > 4 && st.cardH > 4) {
        g_lastClosedCardScreen = {st.winX + st.cardX, st.winY + st.cardY,
                                  st.winX + st.cardX + st.cardW, st.winY + st.cardY + st.cardH};
        g_lastClosedWasFan = st.isFanMode;
    }
    st.renamingItem = false;
    if (immediate || g_settings.folderStackAnim == FolderStackAnim::None) {
        st.visible = false;
        st.closing = false;
        st.animT = 0.0f;
        g_isOpen = false;
        g_openSlot = (size_t)-1;
        KillTimer(st.hwnd, kAnimTimerId);
        KillTimer(st.hwnd, kLiveBlurTimerId);
        KillTimer(st.hwnd, kLiveBlurPulseTimerId);
        SeamlessGpuBlur::ReleaseIfIdle();
        KillTimer(st.hwnd, kFocusGuardTimerId);
        KillTimer(st.hwnd, kTrayRefreshTimerId);
        st.trayRefreshPasses = 0;
        st.liveBlurPulsing = false;
        st.pressedItemIdx = -1;
        st.pressDown = false;
        st.pressScale = 1.0f;
        st.deferredActionIdx = -1;
        if (st.reopenAfterClose) {
            st.reopenAfterClose = false;
            if (st.hasPendingOpenReq) {
                st.slotIdx = st.pendingOpenReq.slotIdx;
                st.anchorCx = st.pendingOpenReq.anchorCx;
                st.dockTopY = st.pendingOpenReq.dockTopY;
                st.monRect = st.pendingOpenReq.monRect;
                st.dpiScale = std::max(0.75f, st.pendingOpenReq.dpiScale);
                st.sysLight = st.pendingOpenReq.sysLight;
                st.hasPendingOpenReq = false;
                st.navStack.clear();
                st.pendingNavStack.clear();
                st.hasPendingNavStack = false;
                st.forceGridFromFan = false;
                st.renamingItem = false;
                st.sortReversed = (st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSortRev[st.slotIdx] : false;
                st.sortOverrideOnCustom = (st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSortOverride[st.slotIdx] : false;
                ClearFilterState(st);
                st.sortPillX = -1.0f;
            } else if (st.hasPendingNavStack) {
                st.navStack = std::move(st.pendingNavStack);
                st.pendingNavStack.clear();
                st.hasPendingNavStack = false;
            }
            st.staticCardValid = false;
            st.animSnapValid = false;
            st.scrollYFloat = st.targetScrollY = 0.0f;
            st.scrollBounce = st.targetBounce = 0.0f;
            st.selectedIdx = -1;
            st.hoverArea = HitArea::None;
            st.hoverIdx = -1;
            PopulateEntries(st);
            ComputeLayout(st);
            PrewarmVisibleIcons(st);
            st.openedAtMs = GetTickCount64();
            bool reopenLiveOn = g_settings.spotlightLiveBlur && !ResolveStackTheme(st).solidMode;
            bool reopenWantEx = reopenLiveOn || !g_settings.menuShowInScreenshots;
            st.affinityExcluded = reopenWantEx;
            SetWindowDisplayAffinity(st.hwnd, reopenWantEx ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
            st.inSubModal = true;
            ShowWindow(st.hwnd, SW_HIDE);
            int halfCapW = Sc(st, g_settings.folderStackCustomSize ? (float)(std::max(720, g_settings.folderStackWidth + 120) / 2) : 360.0f);
            int capH = Sc(st, g_settings.folderStackCustomSize ? (float)std::max(620, g_settings.folderStackHeight + 120) : 620.0f);
            int capOffX = Sc(st, (float)std::clamp(g_settings.folderStackOffsetX, -400, 400));
            int capOffY = Sc(st, (float)std::clamp(g_settings.folderStackOffsetY, -200, 300));
            RECT preCap{st.anchorCx + capOffX - halfCapW, st.dockTopY - capOffY - capH,
                        st.anchorCx + capOffX + halfCapW, st.dockTopY - capOffY + Sc(st, 40)};
            CaptureAndBlurBackdrop(st, &preCap);
            st.visible = true;
            st.closing = false;
            g_isOpen = true;
            g_openSlot = st.slotIdx;
            st.navAnimT = 1.0f;
            st.navDir = 0;
            if (!st.isFanMode && g_settings.folderStackAnim != FolderStackAnim::None) {
                st.animT = 1.0f;
                st.capturingSnap = true;
                RenderPopup(st);
                st.capturingSnap = false;
            }
            st.animT = (g_settings.folderStackAnim == FolderStackAnim::None) ? 1.0f : 0.02f;
            RenderPopup(st);
            SyncPopupScrollInfo(st);
            SetWindowPos(st.hwnd, HWND_TOPMOST, st.winX, st.winY, st.winW, st.winH, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            SetForegroundWindow(st.hwnd);
            st.inSubModal = false;
            st.animStartMs = NowMsPrecise();
            st.lastTickMs = st.animStartMs;
            if (st.animT < 1.0f) {
                SetPopupHighResTimer(true, st.highResTimer);
                SetTimer(st.hwnd, kAnimTimerId, kAnimTickMs, nullptr);
            } else {
                SetPopupHighResTimer(false, st.highResTimer);
            }
            if (g_settings.spotlightLiveBlur > 0 && !ResolveStackTheme(st).solidMode) SetTimer(st.hwnd, kLiveBlurTimerId, SeamlessGpuBlur::TimerIntervalMs(), nullptr);
            return;
        }
        SetPopupHighResTimer(false, st.highResTimer);
        ShowWindow(st.hwnd, SW_HIDE);
        // Release transient stack pixel caches & DIB while hidden (~10-25 MB saved)
        std::vector<BYTE>().swap(st.bgBlurred);
        st.bgValid = false; st.bgW = st.bgH = st.bgSrcW = st.bgSrcH = 0;
        std::vector<BYTE>().swap(st.staticCardPx);
        st.staticCardValid = false; st.staticCardW = st.staticCardH = 0;
        std::vector<BYTE>().swap(st.animSnapPx);
        st.animSnapValid = false; st.animSnapW = st.animSnapH = 0;
        std::vector<BYTE>().swap(st.morphFromPx);
        std::vector<BYTE>().swap(st.morphToPx);
        st.morphFromValid = st.morphToValid = false;
        st.morphFromW = st.morphFromH = st.morphToW = st.morphToH = 0;
        std::vector<BYTE>().swap(st.sortFadeFromPx);
        st.sortFadeW = st.sortFadeH = 0;
        if (st.cacheMemDC && st.cacheOldBmp) {
            SelectObject(st.cacheMemDC, st.cacheOldBmp);
            st.cacheOldBmp = nullptr;
        }
        if (st.cacheDib) {
            DeleteObject(st.cacheDib);
            st.cacheDib = nullptr;
            st.cacheBits = nullptr;
            st.cacheDibW = st.cacheDibH = 0;
        }
        if (st.blurCapDC && st.blurCapOld) {
            SelectObject(st.blurCapDC, st.blurCapOld);
            st.blurCapOld = nullptr;
        }
        if (st.blurCapDib) {
            DeleteObject(st.blurCapDib);
            st.blurCapDib = nullptr;
            st.blurCapBits = nullptr;
            st.blurCapW = st.blurCapH = 0;
        }
        if (HWND mw = g_modWindow.load()) PostMessageW(mw, kStackPopupClosedMessage, 0, 0);
        return;
    }
    if (st.closing) return;
    if (!st.isFanMode && !st.morphing &&
        (!st.animSnapValid || st.animSnapW != st.winW || st.animSnapH != st.winH)) {
        st.animT = 1.0f;
        st.capturingSnap = true;
        RenderPopup(st);
        st.capturingSnap = false;
    }
    st.closing = true;
    st.animStartMs = NowMsPrecise();
    st.lastTickMs = st.animStartMs;
    SetPopupHighResTimer(true, st.highResTimer);
    SetTimer(st.hwnd, kAnimTimerId, kAnimTickMs, nullptr);
}

void StartStackMorph(PopupState& st, RECT fromCardScreen, bool fromFan) {
    RECT toCardScreen{st.winX + st.cardX, st.winY + st.cardY,
                      st.winX + st.cardX + st.cardW, st.winY + st.cardY + st.cardH};
    st.targetWinX = st.winX; st.targetWinY = st.winY;
    st.targetWinW = st.winW; st.targetWinH = st.winH;
    st.targetCardX = st.cardX; st.targetCardY = st.cardY;
    st.targetCardW = st.cardW; st.targetCardH = st.cardH;

    int pad = st.shadowPad;
    int uL = std::min(fromCardScreen.left, toCardScreen.left) - pad;
    int uT = std::min(fromCardScreen.top, toCardScreen.top) - pad;
    int uR = std::max(fromCardScreen.right, toCardScreen.right) + pad;
    int uB = std::max(fromCardScreen.bottom, toCardScreen.bottom) + pad;
    RECT unionCard{uL + pad, uT + pad, uR - pad, uB - pad};
    st.morphFromCard = fromCardScreen;
    st.morphToCard = toCardScreen;
    st.morphFromFan = fromFan;
    st.morphToFan = st.isFanMode;
    st.morphToValid = false;
    float stackSpd = std::clamp(g_settings.folderStackAnimSpeed, 50, 200) / 100.0f;
    st.morphDurMs = std::clamp(210.0f / stackSpd, 90.0f, 520.0f);

    bool bgCovers = ResolveStackTheme(st).solidMode ||
                    (st.bgValid && !st.bgBlurred.empty() &&
                     st.bgScreenX <= unionCard.left &&
                     st.bgScreenY <= unionCard.top &&
                     st.bgScreenX + st.bgSrcW >= unionCard.right &&
                     st.bgScreenY + st.bgSrcH >= unionCard.bottom);
    bool hidForCap = false;
    bool prevModal = st.inSubModal;
    if (!bgCovers || !IsWindowVisible(st.hwnd)) {
        hidForCap = true;
        st.inSubModal = true;
        ShowWindow(st.hwnd, SW_HIDE);
        RECT genRc{unionCard.left - Sc(st, 140), unionCard.top - Sc(st, 100),
                   unionCard.right + Sc(st, 140), unionCard.bottom + Sc(st, 40)};
        CaptureAndBlurBackdrop(st, &genRc);
    }

    if (!fromFan && !st.isFanMode) {
        // Pre-render settled target card ONCE at target geometry -> warms staticCardPx + animSnapPx for zero-hitch landing!
        st.staticCardValid = false;
        st.morphing = false;
        st.animT = 1.0f;
        st.capturingSnap = true;
        RenderPopup(st);
        st.capturingSnap = false;
        if (st.animSnapValid && st.animSnapW == st.targetWinW && st.animSnapH == st.targetWinH && !st.animSnapPx.empty()) {
            st.morphToPx = st.animSnapPx;
            st.morphToW = st.animSnapW;
            st.morphToH = st.animSnapH;
            st.morphToValid = true;
        }
    } else {
        st.staticCardValid = false;
    }

    st.winX = uL; st.winY = uT;
    st.winW = std::max(32, uR - uL);
    st.winH = std::max(32, uB - uT);
    st.morphing = true;
    st.morphT = 0.02f;
    st.morphStartMs = NowMsPrecise();
    RenderPopup(st);
    if (hidForCap) {
        SetWindowPos(st.hwnd, HWND_TOPMOST, st.winX, st.winY, st.winW, st.winH, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(st.hwnd);
        st.inSubModal = prevModal;
    }
    st.morphStartMs = NowMsPrecise();
    st.lastTickMs = st.morphStartMs;
    SyncPopupScrollInfo(st);
    SetPopupHighResTimer(true, st.highResTimer);
    SetTimer(st.hwnd, kAnimTimerId, kAnimTickMs, nullptr);
}

void RebuildAndRefresh(PopupState& st, bool recaptureBg, int navDirection = 0);

void NavigateStackAnimated(PopupState& st, std::vector<std::wstring> nextNavStack) {
    st.pressedItemIdx = -1;
    st.pressDown = false;
    st.pressScale = 1.0f;
    st.selectedIdx = -1;
    st.hoverArea = HitArea::None;
    st.hoverIdx = -1;
    ClearFilterState(st);
    if (g_settings.folderStackAnim == FolderStackAnim::None || !st.visible) {
        st.navStack = std::move(nextNavStack);
        st.scrollYFloat = st.targetScrollY = 0.0f;
        st.scrollBounce = st.targetBounce = 0.0f;
        st.reopenAfterClose = false;
        st.hasPendingNavStack = false;
        st.pendingNavStack.clear();
        RebuildAndRefresh(st, true, 0);
        return;
    }
    if (!st.isFanMode) {
        // Refresh a clean un-pressed snapshot for the closing animation
        st.animSnapValid = false;
    }
    st.pendingNavStack = std::move(nextNavStack);
    st.hasPendingNavStack = true;
    st.reopenAfterClose = true;
    BeginClose(st, false);
}

void RebuildAndRefresh(PopupState& st, bool recaptureBg, int navDirection) {
    RECT prevCard{st.winX + st.cardX, st.winY + st.cardY,
                  st.winX + st.cardX + st.cardW, st.winY + st.cardY + st.cardH};
    int prevW = st.winW, prevH = st.winH, prevX = st.winX, prevY = st.winY;
    bool prevFan = st.isFanMode;
    st.morphFromValid = false;
    if ((navDirection == 2 || navDirection == 3) && st.visible && !prevFan &&
        st.cacheBits && st.cacheDibW == st.winW && st.cacheDibH == st.winH && st.winW > 0 && st.winH > 0) {
        size_t fSz = (size_t)st.winW * st.winH * 4;
        st.morphFromPx.resize(fSz);
        memcpy(st.morphFromPx.data(), st.cacheBits, fSz);
        st.morphFromW = st.winW;
        st.morphFromH = st.winH;
        st.morphFromWinX = st.winX;
        st.morphFromWinY = st.winY;
        st.morphFromValid = true;
    }
    st.morphing = false;
    st.morphT = 1.0f;
    PopulateEntries(st);
    ComputeLayout(st);
    st.hoverArea = HitArea::None;
    st.hoverIdx = -1;
    bool geomChanged = (st.winW != prevW || st.winH != prevH || st.winX != prevX || st.winY != prevY || st.isFanMode != prevFan);
    PrewarmVisibleIcons(st);

    if ((navDirection == 2 || navDirection == 3) && geomChanged && st.visible &&
        g_settings.folderStackAnim != FolderStackAnim::None &&
        (prevCard.right > prevCard.left) && (st.cardW > 4)) {
        st.navDir = navDirection;
        st.navAnimT = 1.0f;
        StartStackMorph(st, prevCard, prevFan);
        return;
    }

    if (navDirection != 0 && g_settings.folderStackAnim != FolderStackAnim::None) {
        st.navDir = navDirection;
        st.navAnimT = 0.02f;
        st.navAnimStartMs = NowMsPrecise();
    } else {
        st.navDir = 0;
        st.navAnimT = 1.0f;
    }
    if (recaptureBg && geomChanged && st.visible && !ResolveStackTheme(st).solidMode) {
        st.staticCardValid = false;
        bool prevModal = st.inSubModal;
        st.inSubModal = true;
        ShowWindow(st.hwnd, SW_HIDE);
        CaptureAndBlurBackdrop(st);
        if (navDirection != 0 && g_settings.folderStackAnim != FolderStackAnim::None) {
            st.navAnimStartMs = NowMsPrecise();
        }
        RenderPopup(st);
        SetWindowPos(st.hwnd, HWND_TOPMOST, st.winX, st.winY, st.winW, st.winH, SWP_SHOWWINDOW);
        SetForegroundWindow(st.hwnd);
        st.inSubModal = prevModal;
        SyncPopupScrollInfo(st);
        if (st.navAnimT < 1.0f) SetTimer(st.hwnd, kAnimTimerId, kAnimTickMs, nullptr);
        return;
    } else if (recaptureBg && (!st.bgValid || geomChanged)) {
        st.staticCardValid = false;
        CaptureAndBlurBackdrop(st);
    }
    RenderPopup(st);
    SyncPopupScrollInfo(st);
    if (st.navAnimT < 1.0f) SetTimer(st.hwnd, kAnimTimerId, kAnimTickMs, nullptr);
}

bool PickIconFileForItem(HWND owner, std::wstring& outPath) {
    winrt::com_ptr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(kCLSID_FileOpenDlgLocal, nullptr, CLSCTX_INPROC_SERVER,
                                kIID_IFileOpenDlgLocal, dlg.put_void()))) {
        return false;
    }
    dlg->SetTitle(L"Choose Custom Icon for Stack Item");
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    COMDLG_FILTERSPEC spec[] = {
        {L"Icon Images (*.png;*.ico;*.icns;*.webp)", L"*.png;*.ico;*.icns;*.webp"},
        {L"All Files (*.*)", L"*.*"}};
    dlg->SetFileTypes(ARRAYSIZE(spec), spec);
    if (FAILED(dlg->Show(owner))) return false;
    winrt::com_ptr<IShellItem> item;
    if (FAILED(dlg->GetResult(item.put()))) return false;
    PWSTR p = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) return false;
    outPath = p;
    CoTaskMemFree(p);
    return true;
}

void ShowItemContextMenu(PopupState& st, int itemIdx, int clientX, int clientY) {
    if (itemIdx < 0 || itemIdx >= (int)st.entries.size()) return;
    auto entry = st.entries[itemIdx];
    enum { kCmdOpen = 1, kCmdRunAdmin, kCmdOpenLoc, kCmdCopyPath, kCmdRename, kCmdResetName, kCmdChangeIcon, kCmdResetIcon, kCmdRemove, kCmdRecycle };
    bool hasCustName = g_settings.folderStackItemNames.count(LowerCaseStr(entry.fullPath)) > 0;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, kCmdOpen, entry.isDir ? L"Open Folder Here" : L"Open");
    if (!entry.isDir && IsExecutableItem(entry.fullPath)) {
        AppendMenuW(m, MF_STRING, kCmdRunAdmin, L"Run as Administrator");
    }
    AppendMenuW(m, MF_STRING, kCmdOpenLoc, L"Open File Location");
    AppendMenuW(m, MF_STRING, kCmdCopyPath, L"Copy Path");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdRename, L"Rename");
    if (hasCustName) AppendMenuW(m, MF_STRING, kCmdResetName, L"Revert to Default Name");
    AppendMenuW(m, MF_STRING, kCmdChangeIcon, L"Change Icon");
    if (entry.hasCustomIcon) AppendMenuW(m, MF_STRING, kCmdResetIcon, L"Reset Custom Icon");
    if (entry.isCustomRootItem && st.navStack.empty()) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, kCmdRemove, L"Remove from Stack");
    } else {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, kCmdRecycle, L"Move to Recycle Bin");
    }

    POINT pt{clientX, clientY};
    ClientToScreen(st.hwnd, &pt);
    st.inSubModal = true;
    int cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                               pt.x, pt.y, st.hwnd, nullptr);
    DestroyMenu(m);
    st.lastMenuClosedAt = GetTickCount64();

    if (cmd == kCmdOpen) {
        st.inSubModal = false;
        if (entry.isDir) {
            auto nextNav = st.navStack;
            nextNav.push_back(entry.fullPath);
            NavigateStackAnimated(st, std::move(nextNav));
        } else {
            BeginClose(st, true);
            AllowSetForegroundWindow(ASFW_ANY);
            ShellExecuteW(nullptr, L"open", entry.fullPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        return;
    }
    if (cmd == kCmdRunAdmin) {
        st.inSubModal = false;
        BeginClose(st, true);
        AllowSetForegroundWindow(ASFW_ANY);
        ShellExecuteW(nullptr, L"runas", entry.fullPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (cmd == kCmdOpenLoc) {
        st.inSubModal = false;
        BeginClose(st, true);
        AllowSetForegroundWindow(ASFW_ANY);
        std::wstring arg = L"/select,\"" + entry.fullPath + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
        return;
    }
    if (cmd == kCmdCopyPath) {
        CopyTextToClipboardPopup(st.hwnd, entry.fullPath);
        st.inSubModal = false;
        SetForegroundWindow(st.hwnd);
        return;
    }
    if (cmd == kCmdRecycle) {
        std::wstring dblNull = entry.fullPath;
        dblNull.push_back(L'\0');
        dblNull.push_back(L'\0');
        SHFILEOPSTRUCTW op{};
        op.hwnd = st.hwnd;
        op.wFunc = FO_DELETE;
        op.pFrom = dblNull.c_str();
        op.fFlags = FOF_ALLOWUNDO;
        if (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted) {
            RebuildAndRefresh(st, false);
        }
        st.inSubModal = false;
        SetForegroundWindow(st.hwnd);
        return;
    }
    if (cmd == kCmdRename) {
        st.inSubModal = false;
        st.renamingItem = true;
        st.renameTargetPath = entry.fullPath;
        st.renameOrigName = CleanItemDisplayName(entry.name, entry.isDir);
        st.renameBuf = entry.cleanName;
        st.renameCaret = st.renameBuf.size();
        st.filterFocused = true;
        st.caretOn = true;
        if (st.isFanMode) {
            st.forceGridFromFan = true;
            RebuildAndRefresh(st, false);
        }
        SetTimer(st.hwnd, kCaretTimerId, 530, nullptr);
        SetForegroundWindow(st.hwnd);
        RenderPopup(st);
        return;
    }
    if (cmd == kCmdResetName) {
        auto mapCopy = g_settings.folderStackItemNames;
        mapCopy.erase(LowerCaseStr(entry.fullPath));
        g_settings.folderStackItemNames = mapCopy;
        UpdateStackSettingQuiet(L"dockItems.folderStackItemNames", FormatStackItemIcons(mapCopy));
        PopulateEntries(st);
        RenderPopup(st);
        st.inSubModal = false;
        SetForegroundWindow(st.hwnd);
        return;
    }
    if (cmd == kCmdChangeIcon) {
        std::wstring picked;
        if (PickIconFileForItem(st.hwnd, picked) && !picked.empty()) {
            auto mapCopy = g_settings.folderStackItemIcons;
            mapCopy[LowerCaseStr(entry.fullPath)] = picked;
            g_settings.folderStackItemIcons = mapCopy;
            ClearIconCache();
            UpdateStackSettingQuiet(L"dockItems.folderStackItemIcons", FormatStackItemIcons(mapCopy));
            PopulateEntries(st);
            RenderPopup(st);
        }
        st.inSubModal = false;
        SetForegroundWindow(st.hwnd);
        return;
    }
    if (cmd == kCmdResetIcon) {
        auto mapCopy = g_settings.folderStackItemIcons;
        mapCopy.erase(LowerCaseStr(entry.fullPath));
        g_settings.folderStackItemIcons = mapCopy;
        ClearIconCache();
        UpdateStackSettingQuiet(L"dockItems.folderStackItemIcons", FormatStackItemIcons(mapCopy));
        PopulateEntries(st);
        RenderPopup(st);
        st.inSubModal = false;
        return;
    }
    if (cmd == kCmdRemove && st.slotIdx != kTrayAppsSlot && st.slotIdx < g_settings.FolderStackCount()) {
        std::wstring itemsKey = FolderSlotKey(L"dockItems.folderStackItems", st.slotIdx);
        auto list = SplitPipeList(g_settings.folderStackItems[st.slotIdx]);
        std::wstring lowRem = LowerCaseStr(entry.fullPath);
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](std::wstring const& x) { return LowerCaseStr(x) == lowRem; }),
                   list.end());
        std::wstring joined = JoinPipeList(list);
        g_settings.folderStackItems[st.slotIdx] = joined;
        UpdateStackSettingAndApply(itemsKey.c_str(), joined);
        RebuildAndRefresh(st, true);
        st.inSubModal = false;
        return;
    }
    st.inSubModal = false;
}

LRESULT CALLBACK PopupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = (PopupState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_CREATE: {
            auto* cs = (CREATESTRUCTW*)lParam;
            st = (PopupState*)cs->lpCreateParams;
            st->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            return 0;
        }
        case WM_NCCALCSIZE:
            return 0;
        case kMsgOpen: {
            auto* req = (OpenReq*)lParam;
            if (!req || !st) { delete req; return 0; }
            bool sameOpen = (st->visible || st->closing) && st->slotIdx == req->slotIdx;
            bool justClosedSame = (g_lastClosedSlot.load(std::memory_order_relaxed) == req->slotIdx) &&
                                  (GetTickCount64() - g_lastClosedMs.load(std::memory_order_relaxed) < 380);
            if (sameOpen || justClosedSame) {
                delete req;
                st->reopenAfterClose = false;
                st->hasPendingOpenReq = false;
                st->hasPendingNavStack = false;
                st->pendingNavStack.clear();
                if (st->visible && !st->closing) BeginClose(*st, false);
                return 0;
            }
            ULONGLONG nowOpen = GetTickCount64();
            bool wasOtherOpen = (st->visible || st->closing) && st->slotIdx != req->slotIdx;
            bool justClosedOther = (g_lastClosedSlot.load(std::memory_order_relaxed) != (size_t)-1) &&
                                   (g_lastClosedSlot.load(std::memory_order_relaxed) != req->slotIdx) &&
                                   (nowOpen - g_lastClosedMs.load(std::memory_order_relaxed) < 460) &&
                                   (g_lastClosedCardScreen.right > g_lastClosedCardScreen.left);
            bool switchingFolder = wasOtherOpen || justClosedOther;
            RECT prevCardScreen = wasOtherOpen
                ? RECT{st->winX + st->cardX, st->winY + st->cardY,
                       st->winX + st->cardX + st->cardW, st->winY + st->cardY + st->cardH}
                : g_lastClosedCardScreen;
            bool prevWasFan = wasOtherOpen ? st->isFanMode : g_lastClosedWasFan;

            if (wasOtherOpen && g_settings.folderStackAnim != FolderStackAnim::None) {
                st->pendingOpenReq = *req;
                st->hasPendingOpenReq = true;
                st->hasPendingNavStack = false;
                st->pendingNavStack.clear();
                st->reopenAfterClose = true;
                delete req;
                if (!st->closing) BeginClose(*st, false);
                return 0;
            }

            st->hasPendingOpenReq = false;
            st->slotIdx = req->slotIdx;
            st->anchorCx = req->anchorCx;
            st->dockTopY = req->dockTopY;
            st->monRect = req->monRect;
            st->dpiScale = std::max(0.75f, req->dpiScale);
            st->sysLight = req->sysLight;
            delete req;

            st->navStack.clear();
            st->reopenAfterClose = false;
            st->hasPendingNavStack = false;
            st->pendingNavStack.clear();
            st->forceGridFromFan = false;
            st->renamingItem = false;
            st->sortReversed = (st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSortRev[st->slotIdx] : false;
            st->sortOverrideOnCustom = (st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSortOverride[st->slotIdx] : false;
            ClearFilterState(*st);
            st->hoverArea = HitArea::None;
            st->hoverIdx = -1;
            st->fanScrollLocked = false;
            st->fanHoverPillIdx = -1;
            st->fanHoverPillT = 0.0f;
            st->selectedIdx = -1;
            st->scrollYFloat = st->targetScrollY = 0.0f;
            st->scrollAlpha = st->scrollExpand = 0.0f;
            st->sortPillX = -1.0f;
            st->draggingScroll = false;

            st->liveBlurPulsing = false;
            KillTimer(hwnd, kLiveBlurPulseTimerId);
            st->openedAtMs = GetTickCount64();
            st->trayMenuGraceUntil = 0;
            st->trayMenuWasOpen = false;
            st->trayMenuLastRc = {};
            st->trayRefreshPasses = 0;
            KillTimer(hwnd, kTrayRefreshTimerId);
            bool stackLiveOn = g_settings.spotlightLiveBlur && !ResolveStackTheme(*st).solidMode;
            bool wantExclude = stackLiveOn || !g_settings.menuShowInScreenshots;
            st->affinityExcluded = wantExclude;
            SetWindowDisplayAffinity(hwnd, wantExclude ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
            st->morphing = false;
            st->morphT = 1.0f;
            st->staticCardValid = false;
            PopulateEntries(*st);
            ComputeLayout(*st);
            PrewarmVisibleIcons(*st);

            st->visible = true;
            st->closing = false;
            g_isOpen = true;
            g_openSlot = st->slotIdx;
            (void)switchingFolder; (void)prevWasFan; (void)prevCardScreen;

            st->inSubModal = true;
            ShowWindow(hwnd, SW_HIDE);
            int halfCapW = Sc(*st, g_settings.folderStackCustomSize ? (float)(std::max(720, g_settings.folderStackWidth + 120) / 2) : 360.0f);
            int capH = Sc(*st, g_settings.folderStackCustomSize ? (float)std::max(620, g_settings.folderStackHeight + 120) : 620.0f);
            int capOffX = Sc(*st, (float)std::clamp(g_settings.folderStackOffsetX, -400, 400));
            int capOffY = Sc(*st, (float)std::clamp(g_settings.folderStackOffsetY, -200, 300));
            RECT preCap{st->anchorCx + capOffX - halfCapW, st->dockTopY - capOffY - capH,
                        st->anchorCx + capOffX + halfCapW, st->dockTopY - capOffY + Sc(*st, 40)};
            CaptureAndBlurBackdrop(*st, &preCap);
            st->navAnimT = 1.0f;
            st->navDir = 0;
            st->animSnapValid = false;
            if (!st->isFanMode && g_settings.folderStackAnim != FolderStackAnim::None) {
                st->animT = 1.0f;
                st->capturingSnap = true;
                RenderPopup(*st);
                st->capturingSnap = false;
            }
            st->animT = (g_settings.folderStackAnim == FolderStackAnim::None) ? 1.0f : 0.02f;
            RenderPopup(*st);
            SyncPopupScrollInfo(*st);
            SetWindowPos(hwnd, HWND_TOPMOST, st->winX, st->winY, st->winW, st->winH, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            {
                // Force clean foreground focus across threads so clicking any app window reliably dismisses the popup
                HWND curFg = GetForegroundWindow();
                DWORD fgTid = curFg ? GetWindowThreadProcessId(curFg, nullptr) : 0;
                DWORD myTid = GetCurrentThreadId();
                bool attached = (fgTid != 0 && fgTid != myTid && AttachThreadInput(fgTid, myTid, TRUE));
                BringWindowToTop(hwnd);
                SetForegroundWindow(hwnd);
                SetActiveWindow(hwnd);
                if (attached) AttachThreadInput(fgTid, myTid, FALSE);
            }
            st->inSubModal = false;
            st->animStartMs = NowMsPrecise();
            st->lastTickMs = st->animStartMs;
            if (st->animT < 1.0f) {
                SetPopupHighResTimer(true, st->highResTimer);
                SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
            }
            st->prevLBtnDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            SetTimer(hwnd, kFocusGuardTimerId, 50, nullptr);
            if (g_settings.spotlightLiveBlur > 0 && !ResolveStackTheme(*st).solidMode) SetTimer(hwnd, kLiveBlurTimerId, SeamlessGpuBlur::TimerIntervalMs(), nullptr);
            else KillTimer(hwnd, kLiveBlurTimerId);
            return 0;
        }
        case kMsgLiveBlurReady: {
            std::unique_ptr<StackBlurPacket> pkt((StackBlurPacket*)lParam);
            if (st && pkt && st->visible && !st->closing && !st->morphing && !st->inSubModal &&
                st->bgScreenX == pkt->sx && st->bgScreenY == pkt->sy &&
                st->bgSrcW == pkt->bgSrcW && st->bgSrcH == pkt->bgSrcH) {
                st->bgBlurred = std::move(pkt->bgBlurred);
                st->bgW = pkt->bgW; st->bgH = pkt->bgH;
                st->lastBgHash = pkt->hash;
                st->staticCardValid = false;
                RenderPopup(*st);
            }
            return 0;
        }
        case kMsgScroll:
            if (st && st->visible && !st->closing && st->maxScrollY > 0) {
                ApplyPopupScrollDelta(*st, (float)(intptr_t)wParam * st->dpiScale, true);
            }
            return 0;
        case kMsgClose:
            if (st) {
                st->reopenAfterClose = false;
                st->hasPendingOpenReq = false;
                st->hasPendingNavStack = false;
                st->pendingNavStack.clear();
                BeginClose(*st, wParam != 0);
            }
            return 0;
        case kMsgReload:
            ClearIconCache();
            if (st) {
                st->staticCardValid = false;
                st->animSnapValid = false;
            }
            if (st && st->visible && !st->closing) {
                st->sortReversed = (st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSortRev[st->slotIdx] : false;
                st->liveBlurPulsing = false;
                KillTimer(hwnd, kLiveBlurPulseTimerId);
                bool reloadStackLive = g_settings.spotlightLiveBlur && !ResolveStackTheme(*st).solidMode;
                bool reloadWantEx = reloadStackLive || !g_settings.menuShowInScreenshots;
                st->affinityExcluded = reloadWantEx;
                SetWindowDisplayAffinity(hwnd, reloadWantEx ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
                if (reloadStackLive) SetTimer(hwnd, kLiveBlurTimerId, SeamlessGpuBlur::TimerIntervalMs(), nullptr);
                else KillTimer(hwnd, kLiveBlurTimerId);
                bool wasFan = st->isFanMode;
                FolderStackView nextView = EffectiveViewFor(*st);
                bool willBeFan = (nextView == FolderStackView::Fan && !st->allEntries.empty() &&
                                  st->filterQuery.empty() && !st->filterFocused);
                if (wasFan != willBeFan && g_settings.folderStackAnim != FolderStackAnim::None) {
                    st->reopenAfterClose = true;
                    BeginClose(*st, false);
                } else {
                    RebuildAndRefresh(*st, false, 2);
                }
            }
            return 0;
        case kMsgIconLoaded:
            if (st && st->visible && !st->closing && !st->morphing) {
                RenderPopup(*st);
            }
            return 0;
        case kMsgTrayAppsChanged:
            if (st && st->visible && !st->closing && st->slotIdx == kTrayAppsSlot) {
                st->staticCardValid = false;
                st->animSnapValid = false;
                bool emptyNow = false;
                {
                    std::lock_guard lk(g_trayAppsSnapMutex);
                    emptyNow = g_trayAppsSnap.empty();
                }
                if (emptyNow) BeginClose(*st, false);
                else RebuildAndRefresh(*st, false, st->isFanMode ? 0 : 2);
            }
            return 0;
        case kMsgPrepScreenshot:
            if (st && st->visible && !st->closing && st->affinityExcluded && g_settings.menuShowInScreenshots) {
                st->affinityExcluded = false;
                SetWindowDisplayAffinity(hwnd, WDA_NONE);
                if (wParam != 0) DwmFlush();
            }
            return 0;
        case kMsgShutdown:
            if (st) BeginClose(*st, true);
            DestroyWindow(hwnd);
            PostQuitMessage(0);
            return 0;
        case WM_NCHITTEST:
            if (st && st->visible && !st->closing) {
                POINT pt{(short)LOWORD(lParam), (short)HIWORD(lParam)};
                ScreenToClient(hwnd, &pt);
                if (st->isFanMode) {
                    if (!HitTest(*st, pt.x, pt.y)) return HTTRANSPARENT;
                } else {
                    RECT cardRc{st->cardX, st->cardY, st->cardX + st->cardW, st->cardY + st->cardH};
                    if (!PtInRect(&cardRc, pt)) return HTTRANSPARENT;
                }
                return HTCLIENT;
            }
            return HTTRANSPARENT;
        case WM_ACTIVATE:
            if (st && LOWORD(wParam) == WA_INACTIVE && st->visible && !st->closing && !st->inSubModal) {
                HWND other = (HWND)lParam;
                if (!other) other = GetForegroundWindow();
                if (IsScreenshotCaptureActiveNow(other)) {
                    ArmScreenshotGrace(1800);
                    if (st->affinityExcluded && g_settings.menuShowInScreenshots) {
                        st->affinityExcluded = false;
                        SetWindowDisplayAffinity(hwnd, WDA_NONE);
                    }
                } else if (st->slotIdx == kTrayAppsSlot) {
                    auto findTrayMenuRc = [](RECT* outRc) -> bool {
                        auto isCloaked = [](HWND w) -> bool {
                            BOOL c = FALSE;
                            return SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &c, sizeof(c))) && c != 0;
                        };
                        if (HWND am = g_activeTrayMenuHwnd.load(std::memory_order_relaxed)) {
                            if (IsWindow(am) && IsWindowVisible(am) && !isCloaked(am)) {
                                if (outRc) GetWindowRect(am, outRc);
                                return true;
                            }
                            g_activeTrayMenuHwnd.store(nullptr, std::memory_order_relaxed);
                        }
                        HWND m = FindWindowW(L"#32768", nullptr);
                        if (m && IsWindowVisible(m) && !isCloaked(m)) {
                            if (outRc) GetWindowRect(m, outRc);
                            return true;
                        }
                        struct MFind { bool found = false; RECT rc{}; } mf;
                        EnumWindows([](HWND w, LPARAM lp) -> BOOL {
                            if (!IsWindowVisible(w)) return TRUE;
                            BOOL c = FALSE;
                            if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &c, sizeof(c))) && c) return TRUE;
                            WCHAR cls[64]{};
                            if (GetClassNameW(w, cls, ARRAYSIZE(cls)) > 0 &&
                                (wcscmp(cls, L"#32768") == 0 || wcsncmp(cls, L"MacDockTrayMenuHost_", 20) == 0)) {
                                auto* f = (MFind*)lp;
                                f->found = true;
                                GetWindowRect(w, &f->rc);
                                return FALSE;
                            }
                            return TRUE;
                        }, (LPARAM)&mf);
                        if (mf.found && outRc) *outRc = mf.rc;
                        return mf.found;
                    };
                    RECT mRc{};
                    if (findTrayMenuRc(&mRc)) {
                        st->trayMenuWasOpen = true;
                        st->trayMenuLastRc = mRc;
                        return 0;
                    }
                    if (GetTickCount64() < st->trayMenuGraceUntil) {
                        return 0;
                    }
                    if (other) {
                        WCHAR oCls[64]{};
                        GetClassNameW(other, oCls, ARRAYSIZE(oCls));
                        if (wcscmp(oCls, L"#32768") == 0 || wcsncmp(oCls, L"MacDockTrayMenuHost_", 20) == 0) {
                            return 0;
                        }
                        if (!IsDesktopWindowHwnd(other) || g_settings.folderStackCloseOnDesktop) {
                            BeginClose(*st, false);
                        }
                    }
                } else if (IsDesktopWindowHwnd(other)) {
                    if (g_settings.folderStackCloseOnDesktop) {
                        BeginClose(*st, false);
                    }
                } else {
                    BeginClose(*st, false);
                }
            }
            return 0;
        case WM_CHAR:
            if (st && st->visible && !st->closing) {
                wchar_t ch = (wchar_t)wParam;
                auto applyTypedEdit = [&]() {
                    bool needRelayout = st->isFanMode || !st->searchBarShown;
                    if (st->isFanMode) st->forceGridFromFan = true;
                    st->filterFocused = true;
                    st->caretOn = true;
                    SetTimer(hwnd, kCaretTimerId, 530, nullptr);
                    if (needRelayout) {
                        RebuildAndRefresh(*st, true);
                        ApplyStackFilter(*st, true);
                        RenderPopup(*st);
                    } else {
                        ApplyStackFilter(*st, true);
                        RenderPopup(*st);
                    }
                };
                if (st->renamingItem) {
                    if (ch == 8) {
                        if (!st->renameBuf.empty() && st->renameCaret > 0) {
                            st->renameBuf.erase(st->renameCaret - 1, 1);
                            st->renameCaret--;
                            st->caretOn = true;
                            RenderPopup(*st);
                        }
                        return 0;
                    }
                    if (ch >= 32 && ch != 127 && st->renameBuf.size() < 80) {
                        size_t pos = std::min(st->renameCaret, st->renameBuf.size());
                        st->renameBuf.insert(pos, 1, ch);
                        st->renameCaret = pos + 1;
                        st->caretOn = true;
                        RenderPopup(*st);
                    }
                    return 0;
                }
                if (ch == 8) {  // Backspace
                    if (!st->filterQuery.empty() && st->filterCaret > 0) {
                        st->filterQuery.erase(st->filterCaret - 1, 1);
                        st->filterCaret--;
                        st->filterFocused = true;
                        st->caretOn = true;
                        SetTimer(hwnd, kCaretTimerId, 530, nullptr);
                        ApplyStackFilter(*st, true);
                        RenderPopup(*st);
                    }
                    return 0;
                }
                if (ch == 22) {  // Ctrl+V paste into filter
                    if (OpenClipboard(hwnd)) {
                        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
                            if (WCHAR const* p = (WCHAR const*)GlobalLock(h)) {
                                std::wstring ins(p, wcsnlen(p, 80));
                                GlobalUnlock(h);
                                for (wchar_t& c : ins) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
                                if (!ins.empty()) {
                                    st->filterQuery.insert(std::min(st->filterCaret, st->filterQuery.size()), ins);
                                    st->filterCaret += ins.size();
                                    if (st->filterQuery.size() > 80) {
                                        st->filterQuery.resize(80);
                                        st->filterCaret = std::min(st->filterCaret, st->filterQuery.size());
                                    }
                                    applyTypedEdit();
                                }
                            }
                        }
                        CloseClipboard();
                    }
                    return 0;
                }
                if (ch >= 32 && ch != 127 && st->filterQuery.size() < 80) {
                    size_t pos = std::min(st->filterCaret, st->filterQuery.size());
                    st->filterQuery.insert(pos, 1, ch);
                    st->filterCaret = pos + 1;
                    applyTypedEdit();
                    return 0;
                }
            }
            return 0;
        case WM_SYSKEYDOWN:
            if (st && st->visible && !st->closing) {
                if (wParam == VK_LEFT && !st->navStack.empty()) {
                    ClearFilterState(*st);
                    st->navStack.pop_back();
                    st->selectedIdx = -1;
                    st->scrollYFloat = st->targetScrollY = 0.0f;
                    RebuildAndRefresh(*st, true, -1);
                    return 0;
                }
                if (wParam == VK_RETURN && st->selectedIdx >= 0 && st->selectedIdx < (int)st->entries.size()) {
                    std::wstring arg = L"/select,\"" + st->entries[st->selectedIdx].fullPath + L"\"";
                    BeginClose(*st, false);
                    ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                    return 0;
                }
            }
            break;
        case WM_XBUTTONUP:
            if (st && st->visible && !st->closing && HIWORD(wParam) == XBUTTON1) {
                if (!st->navStack.empty()) {
                    ClearFilterState(*st);
                    st->navStack.pop_back();
                    st->selectedIdx = -1;
                    st->scrollYFloat = st->targetScrollY = 0.0f;
                    RebuildAndRefresh(*st, true, -1);
                    return TRUE;
                }
            }
            break;
        case WM_DROPFILES:
            if (st && st->visible && !st->closing) {
                HDROP hDrop = (HDROP)wParam;
                UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
                std::vector<std::wstring> dropped;
                for (UINT di = 0; di < count; ++di) {
                    UINT len = DragQueryFileW(hDrop, di, nullptr, 0);
                    if (len == 0) continue;
                    std::wstring p(len, L'\0');
                    DragQueryFileW(hDrop, di, p.data(), len + 1);
                    if (!p.empty()) dropped.push_back(std::move(p));
                }
                DragFinish(hDrop);
                if (!dropped.empty() && st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) {
                    bool isCustRoot = st->navStack.empty() && !g_settings.folderStackItems[st->slotIdx].empty();
                    if (isCustRoot) {
                        std::wstring itemsKey = FolderSlotKey(L"dockItems.folderStackItems", st->slotIdx);
                        auto list = SplitPipeList(g_settings.folderStackItems[st->slotIdx]);
                        bool added = false;
                        for (auto const& dp : dropped) {
                            std::wstring low = LowerCaseStr(dp);
                            bool dup = false;
                            for (auto const& ex : list) if (LowerCaseStr(ex) == low) { dup = true; break; }
                            if (!dup) { list.push_back(dp); added = true; }
                        }
                        if (added) {
                            std::wstring joined = JoinPipeList(list);
                            g_settings.folderStackItems[st->slotIdx] = joined;
                            UpdateStackSettingQuiet(itemsKey.c_str(), joined);
                            RebuildAndRefresh(*st, true);
                        }
                    } else {
                        std::wstring destDir = !st->navStack.empty()
                                                   ? st->navStack.back()
                                                   : g_settings.folderStackPaths[st->slotIdx];
                        if (!destDir.empty()) {
                            std::wstring fromBuf;
                            for (auto const& dp : dropped) { fromBuf += dp; fromBuf.push_back(L'\0'); }
                            fromBuf.push_back(L'\0');
                            std::wstring toBuf = destDir;
                            toBuf.push_back(L'\0');
                            toBuf.push_back(L'\0');
                            bool ctrlHeld = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                            bool shiftHeld = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                            bool sameDrive = !dropped.empty() && dropped[0].size() >= 2 && destDir.size() >= 2 &&
                                             towlower(dropped[0][0]) == towlower(destDir[0]) && dropped[0][1] == L':';
                            UINT func = ctrlHeld ? FO_COPY : (shiftHeld || sameDrive ? FO_MOVE : FO_COPY);
                            SHFILEOPSTRUCTW op{};
                            op.hwnd = hwnd;
                            op.wFunc = func;
                            op.pFrom = fromBuf.c_str();
                            op.pTo = toBuf.c_str();
                            op.fFlags = FOF_ALLOWUNDO;
                            st->inSubModal = true;
                            if (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted) {
                                RebuildAndRefresh(*st, false);
                            }
                            st->inSubModal = false;
                            SetForegroundWindow(hwnd);
                        }
                    }
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (st && st->visible && !st->closing) {
                if (st->renamingItem) {
                    if (wParam == VK_ESCAPE) {
                        st->renamingItem = false;
                        st->filterFocused = false;
                        KillTimer(hwnd, kCaretTimerId);
                        RenderPopup(*st);
                        return 0;
                    }
                    if (wParam == VK_RETURN) {
                        std::wstring nb = st->renameBuf;
                        while (!nb.empty() && iswspace(nb.front())) nb.erase(nb.begin());
                        while (!nb.empty() && iswspace(nb.back())) nb.pop_back();
                        auto mapCopy = g_settings.folderStackItemNames;
                        std::wstring lowK = LowerCaseStr(st->renameTargetPath);
                        if (nb.empty() || _wcsicmp(nb.c_str(), st->renameOrigName.c_str()) == 0) {
                            mapCopy.erase(lowK);
                        } else {
                            mapCopy[lowK] = nb;
                        }
                        g_settings.folderStackItemNames = mapCopy;
                        UpdateStackSettingQuiet(L"dockItems.folderStackItemNames", FormatStackItemIcons(mapCopy));
                        st->renamingItem = false;
                        st->filterFocused = false;
                        KillTimer(hwnd, kCaretTimerId);
                        PopulateEntries(*st);
                        RenderPopup(*st);
                        return 0;
                    }
                    if (wParam == VK_LEFT && st->renameCaret > 0) { st->renameCaret--; RenderPopup(*st); return 0; }
                    if (wParam == VK_RIGHT && st->renameCaret < st->renameBuf.size()) { st->renameCaret++; RenderPopup(*st); return 0; }
                    if (wParam == VK_HOME) { st->renameCaret = 0; RenderPopup(*st); return 0; }
                    if (wParam == VK_END) { st->renameCaret = st->renameBuf.size(); RenderPopup(*st); return 0; }
                    if (wParam == VK_DELETE && st->renameCaret < st->renameBuf.size()) {
                        st->renameBuf.erase(st->renameCaret, 1);
                        RenderPopup(*st);
                        return 0;
                    }
                    return 0;
                }
                bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                if (wParam == VK_F5 || (ctrl && wParam == 'R')) {
                    RebuildAndRefresh(*st, false);
                    return 0;
                }
                if (ctrl && wParam == 'C' && st->selectedIdx >= 0 && st->selectedIdx < (int)st->entries.size()) {
                    CopyTextToClipboardPopup(hwnd, st->entries[st->selectedIdx].fullPath);
                    return 0;
                }
                if (ctrl && wParam == 'F') {
                    bool needRelayout = st->isFanMode || !st->searchBarShown;
                    if (st->isFanMode) st->forceGridFromFan = true;
                    st->filterFocused = true;
                    st->filterCaret = st->filterQuery.size();
                    st->caretOn = true;
                    SetTimer(hwnd, kCaretTimerId, 530, nullptr);
                    if (needRelayout) RebuildAndRefresh(*st, true);
                    else RenderPopup(*st);
                    return 0;
                }
                if (wParam == VK_ESCAPE) {
                    if (!st->filterQuery.empty()) {
                        st->filterQuery.clear();
                        st->filterCaret = 0;
                        st->caretOn = true;
                        ApplyStackFilter(*st, true);
                        RenderPopup(*st);
                    } else if (!st->navStack.empty()) {
                        auto nextNav = st->navStack;
                        nextNav.pop_back();
                        NavigateStackAnimated(*st, std::move(nextNav));
                    } else {
                        BeginClose(*st, false);
                    }
                    return 0;
                }
                if (wParam == VK_BACK) {
                    if (!st->filterQuery.empty()) return 0;  // handled by WM_CHAR
                    if (!st->navStack.empty()) {
                        auto nextNav = st->navStack;
                        nextNav.pop_back();
                        NavigateStackAnimated(*st, std::move(nextNav));
                    }
                    return 0;
                }
                if (st->filterFocused && !st->filterQuery.empty()) {
                    if (wParam == VK_HOME) { st->filterCaret = 0; st->caretOn = true; RenderPopup(*st); return 0; }
                    if (wParam == VK_END) { st->filterCaret = st->filterQuery.size(); st->caretOn = true; RenderPopup(*st); return 0; }
                    if (wParam == VK_DELETE && st->filterCaret < st->filterQuery.size()) {
                        st->filterQuery.erase(st->filterCaret, 1);
                        st->caretOn = true;
                        ApplyStackFilter(*st, true);
                        RenderPopup(*st);
                        return 0;
                    }
                }
                if (wParam == VK_PRIOR || wParam == VK_NEXT) {
                    if (st->maxScrollY > 0) {
                        float page = (float)std::max(100, (int)(st->listRc.bottom - st->listRc.top) - Sc(*st, 48));
                        ApplyPopupScrollDelta(*st, wParam == VK_NEXT ? page : -page, true);
                    }
                    return 0;
                }
                int n = (int)st->entries.size();
                if (n > 0 && (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_LEFT || wParam == VK_RIGHT)) {
                    if (st->filterFocused && !st->filterQuery.empty() && (wParam == VK_LEFT || wParam == VK_RIGHT)) {
                        if (wParam == VK_LEFT && st->filterCaret > 0) st->filterCaret--;
                        else if (wParam == VK_RIGHT && st->filterCaret < st->filterQuery.size()) st->filterCaret++;
                        st->caretOn = true;
                        RenderPopup(*st);
                        return 0;
                    }
                    FolderStackView effV = EffectiveViewFor(*st);
                    int maxVis = n;
                    int cols = (effV == FolderStackView::Grid) ? GridColsFor(*st) : 1;
                    int delta = 0;
                    if (effV == FolderStackView::Fan) {
                        delta = (wParam == VK_UP || wParam == VK_LEFT) ? 1 : -1;
                    } else if (effV == FolderStackView::List) {
                        delta = (wParam == VK_DOWN || wParam == VK_RIGHT) ? 1 : -1;
                    } else {
                        if (wParam == VK_RIGHT) delta = 1;
                        else if (wParam == VK_LEFT) delta = -1;
                        else if (wParam == VK_DOWN) delta = cols;
                        else if (wParam == VK_UP) delta = -cols;
                    }
                    int next = (st->selectedIdx < 0) ? 0 : std::clamp(st->selectedIdx + delta, 0, maxVis - 1);
                    st->selectedIdx = next;
                    if (st->maxScrollY > 0) {
                        if (effV == FolderStackView::Fan) {
                            int itemStep = Sc(*st, 60);
                            int itemOff = next * itemStep;
                            if (itemOff < (int)st->targetScrollY) st->targetScrollY = (float)itemOff;
                            else if (itemOff + itemStep > (int)st->targetScrollY + st->cardH) {
                                st->targetScrollY = (float)(itemOff + itemStep - st->cardH);
                            }
                            st->targetScrollY = std::clamp(st->targetScrollY, 0.0f, (float)st->maxScrollY);
                            st->scrollShowUntil = GetTickCount64() + 900;
                            SetPopupHighResTimer(true, st->highResTimer);
                            SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                        } else {
                            int listH = std::max(1, (int)(st->listRc.bottom - st->listRc.top));
                            int itemH = (effV == FolderStackView::List) ? Sc(*st, 38) : ComputeStackGridMetrics(*st, st->cardW).cellH;
                            int topY = (effV == FolderStackView::List) ? (next * itemH) : ((next / cols) * (itemH + Sc(*st, 6)));
                            if (topY < (int)st->targetScrollY) st->targetScrollY = (float)topY;
                            else if (topY + itemH > (int)st->targetScrollY + listH) st->targetScrollY = (float)(topY + itemH - listH);
                            st->targetScrollY = std::clamp(st->targetScrollY, 0.0f, (float)st->maxScrollY);
                            st->scrollShowUntil = GetTickCount64() + 900;
                            SetPopupHighResTimer(true, st->highResTimer);
                            SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                        }
                    }
                    RenderPopup(*st);
                    return 0;
                }
                if (wParam == VK_RETURN && st->selectedIdx >= 0 && st->selectedIdx < (int)st->entries.size()) {
                    auto item = st->entries[st->selectedIdx];
                    if (ctrl && shift && !item.isDir && IsExecutableItem(item.fullPath)) {
                        std::wstring target = item.fullPath;
                        BeginClose(*st, true);
                        AllowSetForegroundWindow(ASFW_ANY);
                        ShellExecuteW(nullptr, L"runas", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    } else if (ctrl && !shift) {
                        std::wstring arg = L"/select,\"" + item.fullPath + L"\"";
                        BeginClose(*st, true);
                        AllowSetForegroundWindow(ASFW_ANY);
                        ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                    } else if (item.isDir) {
                        auto nextNav = st->navStack;
                        nextNav.push_back(item.fullPath);
                        NavigateStackAnimated(*st, std::move(nextNav));
                    } else {
                        std::wstring target = item.fullPath;
                        BeginClose(*st, true);
                        AllowSetForegroundWindow(ASFW_ANY);
                        ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                    return 0;
                }
            }
            return 0;
        case WM_MOUSEWHEEL:
        case 0x024E:
            if (st && st->visible && !st->closing && st->maxScrollY > 0) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                if (delta != 0) {
                    float step = (float)(-(double)delta * Sc(*st, 74) / 120.0);
                    ApplyPopupScrollDelta(*st, step, true);
                }
            }
            return 0;
        case WM_VSCROLL:
            if (st && st->visible && !st->closing && st->maxScrollY > 0) {
                float page = (float)std::max(100, (int)(st->listRc.bottom - st->listRc.top) - Sc(*st, 48));
                switch (LOWORD(wParam)) {
                    case SB_LINEUP:   ApplyPopupScrollDelta(*st, -(float)Sc(*st, 56), true); break;
                    case SB_LINEDOWN: ApplyPopupScrollDelta(*st,  (float)Sc(*st, 56), true); break;
                    case SB_PAGEUP:   ApplyPopupScrollDelta(*st, -page, true); break;
                    case SB_PAGEDOWN: ApplyPopupScrollDelta(*st,  page, true); break;
                }
            }
            return 0;
        case WM_GESTURE:
            if (st && st->visible && !st->closing) {
                GESTUREINFO gi{sizeof(gi)};
                if (GetGestureInfo((HGESTUREINFO)lParam, &gi)) {
                    bool handled = false;
                    if (gi.dwID == GID_PAN && st->maxScrollY > 0) {
                        if (gi.dwFlags & GF_BEGIN) {
                            st->gesturePanning = true;
                            st->gestureLastY = gi.ptsLocation.y;
                        } else if (st->gesturePanning) {
                            int dy = gi.ptsLocation.y - st->gestureLastY;
                            st->gestureLastY = gi.ptsLocation.y;
                            if (dy != 0) ApplyPopupScrollDelta(*st, (float)(-dy), false);
                        }
                        if (gi.dwFlags & GF_END) st->gesturePanning = false;
                        handled = true;
                    }
                    CloseGestureInfoHandle((HGESTUREINFO)lParam);
                    if (handled) return 0;
                }
            }
            break;
        case WM_MOUSEMOVE:
            if (st && st->visible && !st->closing) {
                int mx = (short)LOWORD(lParam), my = (short)HIWORD(lParam);
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                if (st->draggingScroll && st->maxScrollY > 0) {
                    int trackH = std::max(1, (int)(st->scrollTrackRc.bottom - st->scrollTrackRc.top));
                    int thumbH = std::max(1, (int)(st->scrollThumbRc.bottom - st->scrollThumbRc.top));
                    int avail = std::max(1, trackH - thumbH);
                    float dpx = (float)(my - st->dragScrollStartY);
                    st->targetScrollY = std::clamp(st->dragScrollStartOffset + dpx * st->maxScrollY / avail,
                                                   0.0f, (float)st->maxScrollY);
                    st->scrollYFloat = st->targetScrollY;
                    st->scrollShowUntil = GetTickCount64() + 950;
                    RenderPopup(*st);
                    return 0;
                }
                HitBox const* h = HitTest(*st, mx, my);
                HitArea na = h ? h->area : HitArea::None;
                int ni = h ? h->index : -1;
                if (st->isFanMode) {
                    ULONGLONG nowMove = GetTickCount64();
                    if (IsFanActivelyScrolling(*st, nowMove)) {
                        st->fanScrollLocked = true;
                        st->fanScrollLockPt = {mx, my};
                        na = HitArea::None;
                        ni = -1;
                    } else if (st->fanScrollLocked) {
                        if (std::abs(mx - st->fanScrollLockPt.x) >= 3 ||
                            std::abs(my - st->fanScrollLockPt.y) >= 3) {
                            st->fanScrollLocked = false;
                        } else {
                            na = HitArea::None;
                            ni = -1;
                        }
                    }
                }
                if (st->maxScrollY > 0 && mx >= st->listRc.right - Sc(*st, 18) &&
                    my >= st->listRc.top && my <= st->listRc.bottom) {
                    st->scrollShowUntil = GetTickCount64() + 650;
                    SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                }
                if (na != st->hoverArea || ni != st->hoverIdx) {
                    st->hoverArea = na;
                    st->hoverIdx = ni;
                    if (st->isFanMode && ActiveNamesMode(*st) == StackNameMode::Hover) {
                        SetPopupHighResTimer(true, st->highResTimer);
                        SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                    } else if (!st->morphing && st->animT >= 0.999f) {
                        RenderPopup(*st);
                    }
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (st && st->visible && !st->closing && !st->draggingScroll) {
                if (st->hoverArea != HitArea::None || st->fanHoverPillIdx >= 0) {
                    st->hoverArea = HitArea::None;
                    st->hoverIdx = -1;
                    if (st->isFanMode && ActiveNamesMode(*st) == StackNameMode::Hover && st->fanHoverPillT > 0.01f) {
                        SetPopupHighResTimer(true, st->highResTimer);
                        SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                    } else {
                        RenderPopup(*st);
                    }
                }
            }
            return 0;
        case WM_SETCURSOR:
            if (st && LOWORD(lParam) == HTCLIENT) {
                static HCURSOR hArrow = LoadCursorW(nullptr, IDC_ARROW);
                static HCURSOR hHand  = LoadCursorW(nullptr, IDC_HAND);
                static HCURSOR hIBeam = LoadCursorW(nullptr, IDC_IBEAM);
                bool menuActive = st->inSubModal || st->trayMenuWasOpen || (GetTickCount64() < st->trayMenuGraceUntil);
                if (menuActive || st->hoverArea == HitArea::None) {
                    SetCursor(hArrow);
                } else {
                    SetCursor(st->hoverArea == HitArea::SearchBox ? hIBeam : hHand);
                }
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN:
            if (st && st->visible && !st->closing) {
                int mx = (short)LOWORD(lParam), my = (short)HIWORD(lParam);
                HitBox const* h = HitTest(*st, mx, my);
                if (!h) {
                    RECT cardRc{st->cardX, st->cardY, st->cardX + st->cardW, st->cardY + st->cardH};
                    if (st->isFanMode || !PtInRect(&cardRc, POINT{mx, my})) {
                        BeginClose(*st, false);
                    } else if (st->filterFocused) {
                        st->filterFocused = false;
                        KillTimer(hwnd, kCaretTimerId);
                        RenderPopup(*st);
                    }
                    return 0;
                }
                if (h->area != HitArea::SearchBox && h->area != HitArea::SearchClear && st->filterFocused) {
                    st->filterFocused = false;
                    KillTimer(hwnd, kCaretTimerId);
                }
                switch (h->area) {
                    case HitArea::SearchBox:
                        st->filterFocused = true;
                        st->filterCaret = st->filterQuery.size();
                        st->caretOn = true;
                        SetTimer(hwnd, kCaretTimerId, 530, nullptr);
                        RenderPopup(*st);
                        break;
                    case HitArea::RenameResetBtn:
                        if (st->renamingItem) {
                            auto mapCopy = g_settings.folderStackItemNames;
                            mapCopy.erase(LowerCaseStr(st->renameTargetPath));
                            g_settings.folderStackItemNames = mapCopy;
                            UpdateStackSettingQuiet(L"dockItems.folderStackItemNames", FormatStackItemIcons(mapCopy));
                            st->renamingItem = false;
                            st->filterFocused = false;
                            KillTimer(hwnd, kCaretTimerId);
                            PopulateEntries(*st);
                            RenderPopup(*st);
                        }
                        break;
                    case HitArea::SearchClear:
                        st->filterQuery.clear();
                        st->filterCaret = 0;
                        st->filterFocused = true;
                        st->caretOn = true;
                        SetTimer(hwnd, kCaretTimerId, 530, nullptr);
                        ApplyStackFilter(*st, true);
                        RenderPopup(*st);
                        break;
                    case HitArea::ScrollThumb:
                        if (st->maxScrollY > 0) {
                            st->draggingScroll = true;
                            st->dragScrollStartY = my;
                            st->dragScrollStartOffset = st->scrollYFloat;
                            SetCapture(hwnd);
                            SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                        }
                        break;
                    case HitArea::ScrollTrack:
                        if (st->maxScrollY > 0) {
                            int trackH = std::max(1, (int)(st->scrollTrackRc.bottom - st->scrollTrackRc.top));
                            float frac = std::clamp((float)(my - st->scrollTrackRc.top) / trackH, 0.0f, 1.0f);
                            st->targetScrollY = frac * st->maxScrollY;
                            st->scrollShowUntil = GetTickCount64() + 950;
                            SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                        }
                        break;
                    case HitArea::HeaderBack:
                        if (!st->navStack.empty()) {
                            auto nextNav = st->navStack;
                            nextNav.pop_back();
                            NavigateStackAnimated(*st, std::move(nextNav));
                        }
                        break;
                    case HitArea::HeaderCrumb: {
                        int targetDepth = std::max(0, h->index);
                        if (targetDepth < (int)st->navStack.size()) {
                            auto nextNav = st->navStack;
                            nextNav.resize((size_t)targetDepth);
                            NavigateStackAnimated(*st, std::move(nextNav));
                        }
                        break;
                    }
                    case HitArea::HeaderSortName:
                    case HitArea::HeaderSortRecent:
                    case HitArea::HeaderSortType: {
                        if (st->slotIdx == kTrayAppsSlot || st->slotIdx >= g_settings.FolderStackCount()) break;
                        if (st->cacheBits && st->cacheDibW == st->winW && st->cacheDibH == st->winH &&
                            st->winW > 0 && st->winH > 0) {
                            size_t sSz = (size_t)st->winW * st->winH * 4;
                            st->sortFadeFromPx.resize(sSz);
                            memcpy(st->sortFadeFromPx.data(), st->cacheBits, sSz);
                            st->sortFadeW = st->winW;
                            st->sortFadeH = st->winH;
                            st->sortFadeStartMs = NowMsPrecise();
                            st->sortFadeT = 0.02f;
                        }
                        FolderStackSort ns = (h->area == HitArea::HeaderSortName) ? FolderStackSort::Name
                                           : (h->area == HitArea::HeaderSortType) ? FolderStackSort::Type
                                                                                  : FolderStackSort::Recent;
                        PCWSTR nsStr = (ns == FolderStackSort::Name) ? L"alpha"
                                     : (ns == FolderStackSort::Type) ? L"type" : L"newest";
                        bool isCustRoot = st->navStack.empty() && !g_settings.folderStackItems[st->slotIdx].empty();
                        bool wasActive = (!isCustRoot || st->sortOverrideOnCustom) && (g_settings.folderStackSorts[st->slotIdx] == ns);
                        if (wasActive) {
                            st->sortReversed = !st->sortReversed;
                            g_settings.folderStackSortRev[st->slotIdx] = st->sortReversed;
                            UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackSortRev", st->slotIdx).c_str(), st->sortReversed ? L"1" : L"0");
                        } else {
                            st->sortReversed = false;
                            g_settings.folderStackSorts[st->slotIdx] = ns;
                            g_settings.folderStackSortRev[st->slotIdx] = false;
                            UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackSort", st->slotIdx).c_str(), nsStr);
                            UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackSortRev", st->slotIdx).c_str(), L"0");
                        }
                        if (isCustRoot) {
                            st->sortOverrideOnCustom = true;
                            g_settings.folderStackSortOverride[st->slotIdx] = true;
                            UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackSortOverride", st->slotIdx).c_str(), L"1");
                        }
                        ResortEntriesInPlace(*st);
                        st->animSnapValid = false;
                        st->animActive = true;
                        RenderPopup(*st);
                        SetPopupHighResTimer(true, st->highResTimer);
                        SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                        break;
                    }
                    case HitArea::HeaderViewGrid:
                    case HitArea::HeaderViewList:
                    case HitArea::HeaderViewFan: {
                        FolderStackView curEff = EffectiveViewFor(*st);
                        FolderStackView nv = (h->area == HitArea::HeaderViewList) ? FolderStackView::List
                                           : (h->area == HitArea::HeaderViewFan)  ? FolderStackView::Fan
                                                                                  : FolderStackView::Grid;
                        PCWSTR nvStr = (nv == FolderStackView::List) ? L"list"
                                     : (nv == FolderStackView::Fan)  ? L"fan" : L"grid";
                        st->forceGridFromFan = false;
                        if (st->slotIdx == kTrayAppsSlot) {
                            g_settings.trayAppsView = nv;
                            UpdateStackSettingQuiet(L"dockItems.trayAppsView", nvStr);
                        } else if (st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) {
                            g_settings.folderStackViews[st->slotIdx] = nv;
                            UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackView", st->slotIdx).c_str(), nvStr);
                        }
                        if (nv == curEff) {
                            // Already showing this exact view — persist silently with ZERO zoom or flash!
                            break;
                        }
                        if (nv == FolderStackView::Fan) ClearFilterState(*st);
                        st->scrollYFloat = st->targetScrollY = 0.0f;
                        RebuildAndRefresh(*st, false, 2);
                        break;
                    }
                    case HitArea::FanShowAll: {
                        st->forceGridFromFan = false;
                        if (st->slotIdx == kTrayAppsSlot) {
                            g_settings.trayAppsView = FolderStackView::Grid;
                            UpdateStackSettingQuiet(L"dockItems.trayAppsView", L"grid");
                        } else if (st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) {
                            g_settings.folderStackViews[st->slotIdx] = FolderStackView::Grid;
                            UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackView", st->slotIdx).c_str(), L"grid");
                        }
                        if (st->isFanMode && g_settings.folderStackAnim != FolderStackAnim::None) {
                            st->reopenAfterClose = true;
                            BeginClose(*st, false);
                        } else {
                            st->scrollYFloat = st->targetScrollY = 0.0f;
                            RebuildAndRefresh(*st, false, 2);
                        }
                        break;
                    }
                    case HitArea::HeaderExplorer: {
                        std::wstring dir = !st->navStack.empty()
                                               ? st->navStack.back()
                                               : ((st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackPaths[st->slotIdx] : std::wstring());
                        BeginClose(*st, false);
                        if (!dir.empty()) {
                            ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        }
                        break;
                    }
                    case HitArea::HeaderManage: {
                        size_t slot = st->slotIdx;
                        BeginClose(*st, true);
                        if (HWND mw = g_modWindow.load()) {
                            PostMessageW(mw, kOpenStackBuilderMessage, (WPARAM)slot, 0);
                        }
                        break;
                    }
                    case HitArea::Item:
                        if (h->index >= 0 && h->index < (int)st->entries.size()) {
                            st->pressedItemIdx = h->index;
                            st->pressDown = true;
                            SetCapture(hwnd);
                            SetPopupHighResTimer(true, st->highResTimer);
                            SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                        }
                        break;
                    default:
                        break;
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (st && st->pressedItemIdx >= 0) {
                int mx = (short)LOWORD(lParam), my = (short)HIWORD(lParam);
                int idx = st->pressedItemIdx;
                st->pressDown = false;
                ReleaseCapture();
                HitBox const* h = HitTest(*st, mx, my);
                if (h && h->area == HitArea::Item && h->index == idx &&
                    idx >= 0 && idx < (int)st->entries.size()) {
                    auto const& item = st->entries[idx];
                    if (item.isDir) {
                        auto nextNav = st->navStack;
                        nextNav.push_back(item.fullPath);
                        NavigateStackAnimated(*st, std::move(nextNav));
                        return 0;
                    } else {
                        st->deferredActionIdx = idx;
                        st->deferredActionMs = GetTickCount64() + 28;
                    }
                }
                SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
                return 0;
            }
            if (st && st->draggingScroll) {
                st->draggingScroll = false;
                st->scrollShowUntil = GetTickCount64() + 950;
                ReleaseCapture();
                SetTimer(hwnd, kAnimTimerId, kAnimTickMs, nullptr);
            }
            return 0;
        case WM_SETTINGCHANGE:
            if (st && st->visible && !st->closing) {
                st->sysLight = SystemUsesLightThemeReg();
                ClearIconCache();
                st->staticCardValid = false;
                st->animSnapValid = false;
                CaptureAndBlurBackdrop(*st);
                RenderPopup(*st);
            }
            return 0;
        case WM_RBUTTONUP:
            if (st && st->visible && !st->closing) {
                int mx = (short)LOWORD(lParam), my = (short)HIWORD(lParam);
                HitBox const* h = HitTest(*st, mx, my);
                if (h && h->area == HitArea::Item && h->index >= 0 && h->index < (int)st->entries.size()) {
                    if (st->slotIdx == kTrayAppsSlot && st->entries[h->index].trayAppIdx >= 0) {
                        int tidx = st->entries[h->index].trayAppIdx;
                        // Keep Background Apps Fan open during handoff & while the tray app's native menu is open!
                        g_activeTrayMenuHwnd.store(nullptr, std::memory_order_relaxed);
                        st->trayMenuGraceUntil = GetTickCount64() + 1800;
                        st->trayMenuWasOpen = false;
                        st->trayMenuLastRc = {};
                        st->hoverArea = HitArea::None;
                        st->hoverIdx = -1;
                        if (HWND mw = g_modWindow.load()) PostMessageW(mw, kInvokeTrayAppMessage, (WPARAM)tidx, 1);
                    } else {
                        ShowItemContextMenu(*st, h->index, mx, my);
                    }
                }
            }
            return 0;
        case WM_TIMER:
            if (wParam == kCaretTimerId && st) {
                if (st->visible && !st->closing && st->filterFocused) {
                    st->caretOn = !st->caretOn;
                    RenderPopup(*st);
                } else {
                    KillTimer(hwnd, kCaretTimerId);
                }
                return 0;
            }
            if (wParam == kAnimTimerId && st) {
                bool anyRunning = false;
                ULONGLONG now = GetTickCount64();
                double nowQ = NowMsPrecise();
                float dtSec = (st->lastTickMs > 0.0) ? std::clamp((float)((nowQ - st->lastTickMs) / 1000.0), 0.002f, 0.06f) : 0.008f;
                st->lastTickMs = nowQ;
                auto rateDt = [dtSec](float r60) { return 1.0f - std::pow(1.0f - r60, dtSec * 60.0f); };

                float stackSpd = std::clamp(g_settings.folderStackAnimSpeed, 50, 200) / 100.0f;
                float durMs = (st->closing ? 165.0f : 235.0f) / stackSpd;
                if (st->closing) {
                    float t = std::clamp((float)((nowQ - st->animStartMs) / (double)durMs), 0.0f, 1.0f);
                    st->animT = 1.0f - t;
                    if (t >= 1.0f) {
                        BeginClose(*st, true);
                        return 0;
                    }
                    anyRunning = true;
                } else if (st->animT < 1.0f) {
                    float t = std::clamp((float)((nowQ - st->animStartMs) / (double)durMs), 0.0f, 1.0f);
                    st->animT = t;
                    if (t < 1.0f) anyRunning = true;
                }
                if (st->morphing) {
                    float mt = std::clamp((float)((nowQ - st->morphStartMs) / std::max(90.0, (double)st->morphDurMs)), 0.0f, 1.0f);
                    st->morphT = mt;
                    if (mt >= 1.0f) {
                        // Clean single-pass landing (no second bounce, no conflicting SetWindowPos before UpdateLayeredWindow!)
                        st->morphing = false;
                        st->winX = st->targetWinX; st->winY = st->targetWinY;
                        st->winW = st->targetWinW; st->winH = st->targetWinH;
                        st->cardX = st->targetCardX; st->cardY = st->targetCardY;
                        st->cardW = st->targetCardW; st->cardH = st->targetCardH;
                        st->morphFromValid = false;
                        st->morphToValid = false;
                        std::vector<BYTE>().swap(st->morphFromPx);
                        std::vector<BYTE>().swap(st->morphToPx);
                        st->morphFromW = st->morphFromH = st->morphToW = st->morphToH = 0;
                        if (!(st->staticCardValid && st->staticCardW == st->winW && st->staticCardH == st->winH)) {
                            st->staticCardValid = false;
                        }
                        st->navDir = 0;
                        st->navAnimT = 1.0f;
                        SyncPopupScrollInfo(*st);
                    } else {
                        anyRunning = true;
                    }
                }
                if (st->navAnimT < 1.0f) {
                    float nt = std::clamp((float)((nowQ - st->navAnimStartMs) / (180.0 / (double)stackSpd)), 0.0f, 1.0f);
                    st->navAnimT = nt;
                    if (nt < 1.0f) anyRunning = true;
                    else st->navDir = 0;
                }
                if (st->sortFadeT < 1.0f) {
                    float sfU = std::clamp((float)((nowQ - st->sortFadeStartMs) / 215.0), 0.0f, 1.0f);
                    st->sortFadeT = sfU;
                    if (sfU >= 1.0f) {
                        std::vector<BYTE>().swap(st->sortFadeFromPx);
                        st->sortFadeW = st->sortFadeH = 0;
                    } else {
                        anyRunning = true;
                    }
                }
                if (st->sortPillX >= 0.0f && !st->isFanMode && !st->morphing) {
                    FolderStackSort cs = (st->slotIdx != kTrayAppsSlot && st->slotIdx < g_settings.FolderStackCount()) ? g_settings.folderStackSorts[st->slotIdx] : FolderStackSort::Recent;
                    HitArea wantA = (cs == FolderStackSort::Name) ? HitArea::HeaderSortName
                                  : (cs == FolderStackSort::Type) ? HitArea::HeaderSortType
                                                                  : HitArea::HeaderSortRecent;
                    for (auto const& hb : st->hits) {
                        if (hb.area == wantA) {
                            float tx = (float)(hb.rc.left - st->cardX);
                            float tw = (float)(hb.rc.right - hb.rc.left);
                            if (!st->sortAnimActive && (std::fabs(tx - st->sortPillX) > 0.35f || std::fabs(tw - st->sortPillW) > 0.35f)) {
                                st->sortAnimFromX = st->sortPillX;
                                st->sortAnimFromW = st->sortPillW;
                                st->sortAnimToX = tx;
                                st->sortAnimToW = tw;
                                st->sortAnimStartMs = nowQ;
                                st->sortAnimActive = true;
                            } else if (st->sortAnimActive && (std::fabs(tx - st->sortAnimToX) > 0.35f || std::fabs(tw - st->sortAnimToW) > 0.35f)) {
                                st->sortAnimFromX = st->sortPillX;
                                st->sortAnimFromW = st->sortPillW;
                                st->sortAnimToX = tx;
                                st->sortAnimToW = tw;
                                st->sortAnimStartMs = nowQ;
                            }
                            if (st->sortAnimActive) {
                                float u = std::clamp((float)((nowQ - st->sortAnimStartMs) / 195.0), 0.0f, 1.0f);
                                float e = 1.0f - std::pow(1.0f - u, 3.0f);
                                st->sortPillX = st->sortAnimFromX + (st->sortAnimToX - st->sortAnimFromX) * e;
                                st->sortPillW = st->sortAnimFromW + (st->sortAnimToW - st->sortAnimFromW) * e;
                                if (u >= 1.0f) {
                                    st->sortPillX = st->sortAnimToX;
                                    st->sortPillW = st->sortAnimToW;
                                    st->sortAnimActive = false;
                                } else {
                                    anyRunning = true;
                                }
                            }
                            break;
                        }
                    }
                }
                if (st->pressedItemIdx >= 0) {
                    float targetS = st->pressDown ? 0.88f : 1.0f;
                    float stepS = rateDt(st->pressDown ? 0.44f : 0.36f);
                    if (std::fabs(targetS - st->pressScale) > 0.005f) {
                        st->pressScale += (targetS - st->pressScale) * stepS;
                        anyRunning = true;
                    } else {
                        st->pressScale = targetS;
                        if (!st->pressDown) st->pressedItemIdx = -1;
                    }
                }
                if (st->deferredActionIdx >= 0 && now >= st->deferredActionMs) {
                    int actIdx = st->deferredActionIdx;
                    st->deferredActionIdx = -1;
                    if (actIdx >= 0 && actIdx < (int)st->entries.size()) {
                        if (st->slotIdx == kTrayAppsSlot && st->entries[actIdx].trayAppIdx >= 0) {
                            int tidx = st->entries[actIdx].trayAppIdx;
                            BeginClose(*st, false);
                            if (HWND mw = g_modWindow.load()) PostMessageW(mw, kInvokeTrayAppMessage, (WPARAM)tidx, 0);
                        } else {
                            std::wstring target = st->entries[actIdx].fullPath;
                            BeginClose(*st, true);
                            AllowSetForegroundWindow(ASFW_ANY);
                            QueueShellJob([target = std::move(target)] {
                                ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                            });
                        }
                    }
                }

                if (st->maxScrollY > 0) {
                    float diff = st->targetScrollY - st->scrollYFloat;
                    if (std::fabs(diff) >= 0.20f) {
                        st->scrollYFloat += diff * rateDt(0.38f);
                        anyRunning = true;
                    } else if (diff != 0.0f) {
                        st->scrollYFloat = st->targetScrollY;
                    }
                    bool holdingOverscroll = (std::fabs(st->targetBounce) > 0.05f) && ((nowQ - st->lastOverscrollMs) < 95.0);
                    if (!holdingOverscroll) {
                        st->targetBounce = 0.0f;
                    }
                    float bDiff = st->targetBounce - st->scrollBounce;
                    if (std::fabs(bDiff) >= 0.12f) {
                        st->scrollBounce += bDiff * rateDt(holdingOverscroll ? 0.44f : 0.24f);
                        anyRunning = true;
                    } else if (std::fabs(st->scrollBounce - st->targetBounce) > 0.0f) {
                        st->scrollBounce = st->targetBounce;
                    }
                    if (holdingOverscroll) anyRunning = true;
                    st->lastScrollPaintMs = nowQ;
                    bool sHov = (st->hoverArea == HitArea::ScrollThumb || st->hoverArea == HitArea::ScrollTrack);
                    bool wantVis = st->draggingScroll || sHov || now < st->scrollShowUntil ||
                                   std::fabs(st->targetScrollY - st->scrollYFloat) >= 0.25f ||
                                   std::fabs(st->scrollBounce) >= 0.15f;
                    float targetA = wantVis ? 1.0f : 0.0f;
                    float stepA = rateDt(wantVis ? 0.28f : 0.10f);
                    if (std::fabs(targetA - st->scrollAlpha) > 0.01f) {
                        st->scrollAlpha += (targetA - st->scrollAlpha) * stepA;
                        if (std::fabs(targetA - st->scrollAlpha) <= 0.015f) st->scrollAlpha = targetA;
                        anyRunning = true;
                    } else if (wantVis && !st->draggingScroll && !sHov && now < st->scrollShowUntil) {
                        anyRunning = true;
                    }
                    float targetE = (st->draggingScroll || sHov) ? 1.0f : 0.0f;
                    if (std::fabs(targetE - st->scrollExpand) > 0.01f) {
                        st->scrollExpand += (targetE - st->scrollExpand) * rateDt(0.25f);
                        if (std::fabs(targetE - st->scrollExpand) <= 0.015f) st->scrollExpand = targetE;
                        anyRunning = true;
                    }
                } else {
                    st->scrollAlpha = 0.0f;
                    st->scrollExpand = 0.0f;
                }

                if (st->isFanMode && ActiveNamesMode(*st) == StackNameMode::Hover) {
                    bool scrollingNow = IsFanActivelyScrolling(*st, now);
                    int wantPillIdx = (!scrollingNow && !st->fanScrollLocked &&
                                       st->hoverArea == HitArea::Item && st->hoverIdx >= 0)
                                          ? st->hoverIdx
                                          : -1;
                    if (wantPillIdx >= 0) {
                        if (wantPillIdx != st->fanHoverPillIdx) {
                            st->fanHoverPillIdx = wantPillIdx;
                            st->fanHoverPillT = 0.02f;
                        }
                        if (1.0f - st->fanHoverPillT > 0.008f) {
                            st->fanHoverPillT += (1.0f - st->fanHoverPillT) * rateDt(0.32f);
                            if (1.0f - st->fanHoverPillT <= 0.010f) st->fanHoverPillT = 1.0f;
                            else anyRunning = true;
                        }
                    } else if (st->fanHoverPillIdx >= 0) {
                        if (st->fanHoverPillT > 0.008f) {
                            st->fanHoverPillT *= (1.0f - rateDt(0.36f));
                            if (st->fanHoverPillT <= 0.010f) {
                                st->fanHoverPillT = 0.0f;
                                st->fanHoverPillIdx = -1;
                            } else {
                                anyRunning = true;
                            }
                        } else {
                            st->fanHoverPillT = 0.0f;
                            st->fanHoverPillIdx = -1;
                        }
                    }
                } else {
                    st->fanHoverPillIdx = -1;
                    st->fanHoverPillT = 0.0f;
                }

                RenderPopup(*st);
                st->animActive = anyRunning;
                // DwmFlush drives active frames directly in ThreadProc, so kill redundant WM_TIMER ticks once running or settled
                KillTimer(hwnd, kAnimTimerId);
                if (!anyRunning) {
                    SetPopupHighResTimer(false, st->highResTimer);
                }
            }
            if (wParam == kFocusGuardTimerId && st) {
                if (!st->visible || st->closing) {
                    KillTimer(hwnd, kFocusGuardTimerId);
                    return 0;
                }
                bool lDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
                bool lClicked = lDown && !st->prevLBtnDown;
                st->prevLBtnDown = lDown;
                if (!st->inSubModal && (GetTickCount64() - st->openedAtMs >= 220)) {
                    if (st->slotIdx == kTrayAppsSlot && (st->trayMenuGraceUntil > 0 || st->trayMenuWasOpen)) {
                        auto findTrayMenuRc = [](RECT* outRc) -> bool {
                            auto isCloaked = [](HWND w) -> bool {
                                BOOL c = FALSE;
                                return SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &c, sizeof(c))) && c != 0;
                            };
                            if (HWND am = g_activeTrayMenuHwnd.load(std::memory_order_relaxed)) {
                                if (IsWindow(am) && IsWindowVisible(am) && !isCloaked(am)) {
                                    if (outRc) GetWindowRect(am, outRc);
                                    return true;
                                }
                                g_activeTrayMenuHwnd.store(nullptr, std::memory_order_relaxed);
                            }
                            HWND m = FindWindowW(L"#32768", nullptr);
                            if (m && IsWindowVisible(m) && !isCloaked(m)) {
                                if (outRc) GetWindowRect(m, outRc);
                                return true;
                            }
                            struct MFind { bool found = false; RECT rc{}; } mf;
                            EnumWindows([](HWND w, LPARAM lp) -> BOOL {
                                if (!IsWindowVisible(w)) return TRUE;
                                BOOL c = FALSE;
                                if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &c, sizeof(c))) && c) return TRUE;
                                WCHAR cls[64]{};
                                if (GetClassNameW(w, cls, ARRAYSIZE(cls)) > 0 &&
                                    (wcscmp(cls, L"#32768") == 0 || wcsncmp(cls, L"MacDockTrayMenuHost_", 20) == 0)) {
                                    auto* f = (MFind*)lp;
                                    f->found = true;
                                    GetWindowRect(w, &f->rc);
                                    return FALSE;
                                }
                                return TRUE;
                            }, (LPARAM)&mf);
                            if (mf.found && outRc) *outRc = mf.rc;
                            return mf.found;
                        };
                        RECT mRc{};
                        if (findTrayMenuRc(&mRc)) {
                            st->trayMenuWasOpen = true;
                            st->trayMenuLastRc = mRc;
                            return 0;
                        }
                        if (!st->trayMenuWasOpen && GetTickCount64() < st->trayMenuGraceUntil) {
                            return 0;
                        }
                        bool wasOpen = st->trayMenuWasOpen;
                        RECT lastMenuRc = st->trayMenuLastRc;
                        st->trayMenuWasOpen = false;
                        st->trayMenuGraceUntil = 0;
                        st->trayMenuLastRc = {};
                        if (wasOpen) {
                            HWND fgNow = GetForegroundWindow();
                            bool realOtherWin = false;
                            if (fgNow && fgNow != hwnd && !IsDesktopWindowHwnd(fgNow) && IsWindowVisible(fgNow)) {
                                DWORD fPid = 0;
                                GetWindowThreadProcessId(fgNow, &fPid);
                                RECT fWr{};
                                if (fPid != GetCurrentProcessId() && !IsScreenshotCaptureActiveNow(fgNow) &&
                                    GetWindowRect(fgNow, &fWr) && (fWr.right - fWr.left > 16) && (fWr.bottom - fWr.top > 16)) {
                                    realOtherWin = true;
                                }
                            }
                            if (realOtherWin) {
                                BeginClose(*st, false);
                                return 0;
                            }
                            POINT ptNow{};
                            if (GetCursorPos(&ptNow) && (ContainsScreenPoint(ptNow) || PtInRect(&lastMenuRc, ptNow))) {
                                SetForegroundWindow(hwnd);
                                // Re-poll hidden tray apps shortly so an app closed via "Exit" vanishes live from the open Fan/Grid!
                                st->trayRefreshPasses = 3;
                                SetTimer(hwnd, kTrayRefreshTimerId, 200, nullptr);
                                return 0;
                            }
                            BeginClose(*st, false);
                            return 0;
                        }
                    }
                    if (lClicked && g_settings.folderStackCloseOnDesktop) {
                        POINT pt{};
                        if (GetCursorPos(&pt) && !ContainsScreenPoint(pt)) {
                            HWND under = WindowFromPoint(pt);
                            if (IsDesktopWindowHwnd(under)) {
                                BeginClose(*st, false);
                                return 0;
                            }
                        }
                    }
                    HWND fg = GetForegroundWindow();
                    if (fg && fg != hwnd) {
                        if (IsDesktopWindowHwnd(fg)) {
                            if (g_settings.folderStackCloseOnDesktop) {
                                BeginClose(*st, false);
                                return 0;
                            }
                        } else {
                            DWORD fgPid = 0;
                            GetWindowThreadProcessId(fg, &fgPid);
                            bool isOwnProc = (fgPid == GetCurrentProcessId());
                            if (!isOwnProc && !IsScreenshotCaptureActiveNow(fg)) {
                                BeginClose(*st, false);
                                return 0;
                            }
                        }
                    }
                }
                return 0;
            }
            if (wParam == kTrayRefreshTimerId && st) {
                KillTimer(hwnd, kTrayRefreshTimerId);
                if (st->visible && !st->closing && st->slotIdx == kTrayAppsSlot && st->trayRefreshPasses > 0) {
                    st->trayRefreshPasses--;
                    if (HWND mw = g_modWindow.load()) PostMessageW(mw, kRefreshTrayAppsMessage, 0, 0);
                    if (st->trayRefreshPasses > 0) {
                        SetTimer(hwnd, kTrayRefreshTimerId, (st->trayRefreshPasses == 2) ? 480u : 900u, nullptr);
                    }
                }
                return 0;
            }
            if (wParam == kLiveBlurTimerId && st) {
                bool stackLiveOn = g_settings.spotlightLiveBlur && !ResolveStackTheme(*st).solidMode;
                if (!stackLiveOn) {
                    if (st->affinityExcluded && g_settings.menuShowInScreenshots) {
                        st->affinityExcluded = false;
                        SetWindowDisplayAffinity(hwnd, WDA_NONE);
                    }
                    return 0;
                }
                if (g_settings.menuShowInScreenshots && IsScreenshotCaptureActiveNow()) {
                    if (st->affinityExcluded) {
                        st->affinityExcluded = false;
                        SetWindowDisplayAffinity(hwnd, WDA_NONE);
                    }
                    return 0;
                }
                if (!st->affinityExcluded) {
                    st->affinityExcluded = true;
                    SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
                    return 0; // Wait next tick so DWM commits affinity cleanly with zero flicker
                }
                ULONGLONG nowStackBlur = GetTickCount64();
                bool trayMenuBusy = st->trayMenuWasOpen || (nowStackBlur < st->trayMenuGraceUntil);
                ULONGLONG openGrace = (g_settings.spotlightLiveBlur >= 2) ? 60ULL : 420ULL;
                ULONGLONG menuGrace = (g_settings.spotlightLiveBlur >= 2) ? 120ULL : 420ULL;
                if (st->visible && !st->closing && !st->morphing && !st->inSubModal && !trayMenuBusy &&
                    st->animT >= 0.999f && (nowStackBlur - st->openedAtMs >= openGrace) &&
                    (nowStackBlur - st->lastMenuClosedAt >= menuGrace) &&
                    st->bgValid && st->bgSrcW > 8 && st->bgSrcH > 8 &&
                    !g_stackBlurBusy.load(std::memory_order_relaxed)) {
                    wParam = kLiveBlurPulseTimerId;
                } else {
                    return 0;
                }
            }
            if (wParam == kLiveBlurPulseTimerId && st) {
                KillTimer(hwnd, kLiveBlurPulseTimerId);
                st->liveBlurPulsing = false;
                bool trayMenuBusyP = st->trayMenuWasOpen || (GetTickCount64() < st->trayMenuGraceUntil);
                if (g_settings.spotlightLiveBlur > 0 && !ResolveStackTheme(*st).solidMode && st->visible && !st->closing && !st->morphing &&
                    !st->inSubModal && !trayMenuBusyP && st->affinityExcluded && st->animT >= 0.999f &&
                    st->bgValid && st->bgSrcW > 8 && st->bgSrcH > 8 && !g_stackBlurBusy.exchange(true)) {
                    int sx = st->bgScreenX, sy = st->bgScreenY, bw = st->bgSrcW, bh = st->bgSrcH;
                    bool seamlessGpu = (g_settings.spotlightLiveBlur >= 2);
                    std::vector<BYTE> grabbed;
                    if (!seamlessGpu) {
                        HDC scrDC = GetDC(nullptr);
                        if (scrDC) {
                            if (!st->blurCapDC) st->blurCapDC = CreateCompatibleDC(scrDC);
                            if (st->blurCapDC && (!st->blurCapDib || !st->blurCapBits || st->blurCapW != bw || st->blurCapH != bh)) {
                                if (st->blurCapOld) { SelectObject(st->blurCapDC, st->blurCapOld); st->blurCapOld = nullptr; }
                                if (st->blurCapDib) { DeleteObject(st->blurCapDib); st->blurCapDib = nullptr; st->blurCapBits = nullptr; }
                                BITMAPINFO bi{};
                                bi.bmiHeader = {sizeof(BITMAPINFOHEADER), bw, -bh, 1, 32, BI_RGB};
                                st->blurCapDib = CreateDIBSection(st->blurCapDC, &bi, DIB_RGB_COLORS, &st->blurCapBits, nullptr, 0);
                                if (st->blurCapDib && st->blurCapBits) {
                                    st->blurCapOld = SelectObject(st->blurCapDC, st->blurCapDib);
                                    st->blurCapW = bw; st->blurCapH = bh;
                                } else {
                                    st->blurCapW = st->blurCapH = 0;
                                }
                            }
                            if (st->blurCapDC && st->blurCapDib && st->blurCapBits) {
                                BitBlt(st->blurCapDC, 0, 0, bw, bh, scrDC, sx, sy, SRCCOPY);
                                grabbed.resize((size_t)bw * bh * 4);
                                memcpy(grabbed.data(), st->blurCapBits, grabbed.size());
                            }
                            ReleaseDC(nullptr, scrDC);
                        }
                    }
                    if (seamlessGpu || !grabbed.empty()) {
                        struct StackBlurJob {
                            HWND hwnd; int sx, sy, bw, bh; float dpiS; uint64_t prevHash; Look lk; BgImageSpec bgImg; int capPct;
                            bool useGpu;
                            std::vector<BYTE> raw;
                        };
                        auto* job = new StackBlurJob{hwnd, sx, sy, bw, bh, st->dpiScale, st->lastBgHash,
                                                     ResolveStackTheme(*st).lk, EffectiveStackBgImage(), EffectiveStackBrightnessLimit(),
                                                     seamlessGpu, std::move(grabbed)};
                        if (!SpawnDetachedWorker([](LPVOID p) -> DWORD {
                            std::unique_ptr<StackBlurJob> a((StackBlurJob*)p);
                            if (a->useGpu) {
                                int gr = SeamlessGpuBlur::GrabRegion(a->sx, a->sy, a->bw, a->bh, a->raw);
                                if (gr == 0) { g_stackBlurBusy.store(false); return 0; }
                                if (gr < 0) {
                                    HDC scrDC = GetDC(nullptr);
                                    if (scrDC) {
                                        HDC memDC = CreateCompatibleDC(scrDC);
                                        BITMAPINFO bi{};
                                        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), a->bw, -a->bh, 1, 32, BI_RGB};
                                        void* bits = nullptr;
                                        HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                                        if (dib && bits) {
                                            HGDIOBJ oldB = SelectObject(memDC, dib);
                                            BitBlt(memDC, 0, 0, a->bw, a->bh, scrDC, a->sx, a->sy, SRCCOPY);
                                            SelectObject(memDC, oldB);
                                            a->raw.resize((size_t)a->bw * a->bh * 4);
                                            memcpy(a->raw.data(), bits, a->raw.size());
                                            DeleteObject(dib);
                                        }
                                        DeleteDC(memDC);
                                        ReleaseDC(nullptr, scrDC);
                                    }
                                    if (a->raw.empty()) { g_stackBlurBusy.store(false); return 0; }
                                }
                            }
                            uint32_t const* p32 = reinterpret_cast<uint32_t const*>(a->raw.data());
                            size_t tot = (size_t)a->bw * a->bh;
                            uint64_t h = 1469598103934665603ULL;
                            for (size_t i = 0; i < tot; i += 43) { h ^= (p32[i] & 0x00F8F8F8u); h *= 1099511628211ULL; }
                            if (h != a->prevHash) {
                                int hw = std::max(4, a->bw / 4), hh = std::max(4, a->bh / 4);
                                auto* pkt = new StackBlurPacket();
                                pkt->bgBlurred.resize((size_t)hw * hh * 4);
                                BYTE const* src = a->raw.data();
                                for (int y = 0; y < hh; ++y) {
                                    int y0 = std::min(a->bh - 1, y * 4), y1 = std::min(a->bh - 1, y0 + 2);
                                    BYTE const* r0 = src + (size_t)y0 * a->bw * 4;
                                    BYTE const* r1 = src + (size_t)y1 * a->bw * 4;
                                    BYTE* dst = pkt->bgBlurred.data() + (size_t)y * hw * 4;
                                    for (int x = 0; x < hw; ++x) {
                                        int x0 = std::min(a->bw - 1, x * 4) * 4, x1 = std::min(a->bw - 1, x * 4 + 2) * 4;
                                        int b = (r0[x0] + r0[x1] + r1[x0] + r1[x1]) >> 2;
                                        int g = (r0[x0+1] + r0[x1+1] + r1[x0+1] + r1[x1+1]) >> 2;
                                        int r = (r0[x0+2] + r0[x1+2] + r1[x0+2] + r1[x1+2]) >> 2;
                                        int lu = (r * 77 + g * 150 + b * 29) >> 8;
                                        dst[x*4]   = (BYTE)std::clamp(lu + ((b - lu) * 116) / 100, 0, 255);
                                        dst[x*4+1] = (BYTE)std::clamp(lu + ((g - lu) * 116) / 100, 0, 255);
                                        dst[x*4+2] = (BYTE)std::clamp(lu + ((r - lu) * 116) / 100, 0, 255);
                                        dst[x*4+3] = 255;
                                    }
                                }
                                bool wantB = !a->bgImg.Active() || a->bgImg.WantBackdropBlur();
                                float bp = wantB ? (a->bgImg.Active() ? a->bgImg.EffectiveBackdropBlur(a->lk.blur) : (float)a->lk.blur) : 0.0f;
                                int br = (bp > 0.5f) ? std::clamp((int)std::lround((2.5f + bp * 0.09f) * a->dpiS), 2, 14) : 0;
                                if (br > 0) FastBoxBlurPbgra(pkt->bgBlurred, hw, hh, br);
                                if (a->capPct < 100 && wantB) {
                                    BYTE maxV = (BYTE)std::clamp((int)std::lround(a->capPct * 255.0f / 100.0f), 10, 255);
                                    for (size_t i = 0; i < pkt->bgBlurred.size(); i += 4) {
                                        if (pkt->bgBlurred[i] > maxV) pkt->bgBlurred[i] = maxV;
                                        if (pkt->bgBlurred[i+1] > maxV) pkt->bgBlurred[i+1] = maxV;
                                        if (pkt->bgBlurred[i+2] > maxV) pkt->bgBlurred[i+2] = maxV;
                                    }
                                }
                                pkt->bgW = hw; pkt->bgH = hh; pkt->bgSrcW = a->bw; pkt->bgSrcH = a->bh;
                                pkt->sx = a->sx; pkt->sy = a->sy; pkt->hash = h;
                                if (!PostMessageW(a->hwnd, kMsgLiveBlurReady, 0, (LPARAM)pkt)) delete pkt;
                            }
                            g_stackBlurBusy.store(false);
                            return 0;
                        }, job)) {
                            delete job;
                            g_stackBlurBusy.store(false);
                        }
                    } else {
                        g_stackBlurBusy.store(false);
                    }
                }
                return 0;
            }
            return 0;
        case WM_DESTROY:
            if (st) {
                KillTimer(hwnd, kAnimTimerId);
                KillTimer(hwnd, kCaretTimerId);
                KillTimer(hwnd, kLiveBlurTimerId);
                KillTimer(hwnd, kLiveBlurPulseTimerId);
                KillTimer(hwnd, kTrayRefreshTimerId);
                SetPopupHighResTimer(false, st->highResTimer);
                st->fontCache.Reset();
                if (st->cacheMemDC && st->cacheOldBmp) { SelectObject(st->cacheMemDC, st->cacheOldBmp); st->cacheOldBmp = nullptr; }
                if (st->cacheDib) { DeleteObject(st->cacheDib); st->cacheDib = nullptr; st->cacheBits = nullptr; }
                if (st->cacheMemDC) { DeleteDC(st->cacheMemDC); st->cacheMemDC = nullptr; }
                if (st->blurCapDC && st->blurCapOld) { SelectObject(st->blurCapDC, st->blurCapOld); st->blurCapOld = nullptr; }
                if (st->blurCapDib) { DeleteObject(st->blurCapDib); st->blurCapDib = nullptr; st->blurCapBits = nullptr; }
                if (st->blurCapDC) { DeleteDC(st->blurCapDC); st->blurCapDC = nullptr; }
                st->hwnd = nullptr;
            }
            g_hwnd = nullptr;
            g_isOpen = false;
            g_openSlot = (size_t)-1;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

DWORD WINAPI ThreadProc(LPVOID readyEvt) {
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    EnsureGdiplus();
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = PopupWndProc;
    wc.hInstance = ModuleInstance();
    wc.hCursor = nullptr; // Managed explicitly in WM_SETCURSOR to prevent IDC_ARROW/IDC_HAND flicker
    wc.lpszClassName = kPopupClass;
    RegisterClassExW(&wc);

    PopupState state;
    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_ACCEPTFILES,
        kPopupClass, L"", WS_POPUP | WS_VSCROLL,
        0, 0, 10, 10, nullptr, nullptr, ModuleInstance(), &state);
    g_hwnd = hwnd;
    if (readyEvt) SetEvent((HANDLE)readyEvt);

    if (hwnd) {
        MSG msg;
        bool running = true;
        while (running) {
            auto wantPopupVsync = [&]() {
                bool pressMoving = (state.pressedItemIdx >= 0 &&
                                    std::fabs(state.pressScale - (state.pressDown ? 0.88f : 1.0f)) > 0.005f);
                return state.visible && (state.animActive || state.closing || state.morphing ||
                                         state.animT < 1.0f || state.navAnimT < 1.0f || pressMoving ||
                                         (state.maxScrollY > 0 && (std::fabs(state.targetScrollY - state.scrollYFloat) >= 0.20f ||
                                                                   std::fabs(state.scrollBounce) >= 0.10f ||
                                                                   std::fabs(state.targetBounce) >= 0.10f)));
            };
            if (wantPopupVsync()) {
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT) { running = false; break; }
                    if (msg.message == WM_TIMER && msg.wParam == kAnimTimerId) continue; // driven cleanly by DwmFlush below
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                if (!running) break;
                if (FAILED(DwmFlush())) Sleep(4);
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT) { running = false; break; }
                    if (msg.message == WM_TIMER && msg.wParam == kAnimTimerId) continue;
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                if (!running) break;
                if (wantPopupVsync()) {
                    SendMessageW(hwnd, WM_TIMER, kAnimTimerId, 0);
                }
            } else {
                if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
    UnregisterClassW(kPopupClass, ModuleInstance());
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return 0;
}

bool EnsureThread() {
    if (g_unloading) return false;
    if (g_hwnd.load()) return true;
    std::lock_guard lock(g_threadMutex);
    if (g_hwnd.load()) return true;
    if (g_thread) {
        if (WaitForSingleObject(g_thread, 0) == WAIT_OBJECT_0) {
            CloseHandle(g_thread);
            g_thread = nullptr;
        } else {
            return g_hwnd.load() != nullptr;
        }
    }
    HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, ThreadProc, evt, 0, nullptr);
    if (evt) {
        WaitForSingleObject(evt, 3000);
        CloseHandle(evt);
    }
    return g_hwnd.load() != nullptr;
}

bool ToggleOrOpen(size_t slotIdx, int anchorCenterX, int dockTopY, RECT monRect,
                  float dpiScale, bool sysLight) {
    if (g_unloading || !EnsureThread()) return false;
    HWND h = g_hwnd.load();
    if (!h) return false;
    bool justClosedSame = (g_lastClosedSlot.load(std::memory_order_relaxed) == slotIdx) &&
                          (GetTickCount64() - g_lastClosedMs.load(std::memory_order_relaxed) < 380);
    bool willClose = (g_isOpen.load() && g_openSlot.load() == slotIdx) || justClosedSame;
    if (justClosedSame && !g_isOpen.load()) return false;
    AllowSetForegroundWindow(GetCurrentProcessId());
    auto* req = new OpenReq{slotIdx, anchorCenterX, dockTopY, monRect, dpiScale, sysLight};
    if (!PostMessageW(h, kMsgOpen, 0, (LPARAM)req)) {
        delete req;
        return false;
    }
    return !willClose;
}

void PostScrollDelta(int deltaPx) {
    if (deltaPx == 0) return;
    if (HWND h = g_hwnd.load()) PostMessageW(h, kMsgScroll, (WPARAM)(intptr_t)deltaPx, 0);
}

void Close() {
    if (HWND h = g_hwnd.load()) PostMessageW(h, kMsgClose, 1, 0);
}

void OnSettingsReloaded() {
    ClearIconCache();
    if (HWND h = g_hwnd.load()) PostMessageW(h, kMsgReload, 0, 0);
}

void NotifyTrayAppsChanged() {
    if (HWND h = g_hwnd.load()) PostMessageW(h, kMsgTrayAppsChanged, 0, 0);
}

void Shutdown() {
    ClearIconCache();
    HANDLE t = nullptr;
    {
        std::lock_guard lock(g_threadMutex);
        if (HWND h = g_hwnd.load()) PostMessageW(h, kMsgShutdown, 0, 0);
        t = std::exchange(g_thread, nullptr);
    }
    if (t) {
        WaitForSingleObject(t, 3000);
        CloseHandle(t);
    }
    for (int i = 0; i < 75 && g_stackBlurBusy.load(std::memory_order_acquire); ++i) Sleep(20);
}

}  // namespace DockStackPopup

// >>> MODULE_HEADER_BEGIN
// Module:  src/08d_siri_ai_engine.hpp
// Purpose: Apple Intelligence conic-gradient Siri Orb & rim shimmer, DPAPI-encrypted local API key vault, dynamically loaded winhttp.dll Multi-AI client (Gemini/ChatGPT/Claude/Groq/Perplexity/DeepSeek/OpenRouter/Ollama), and dynamic winmm.dll voice capture + Whisper STT.
// <<< MODULE_HEADER_END
