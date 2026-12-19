// =============================================================================
// CLASSIC WIN32 #32768 POPUP MENU ACRYLIC BLUR & TINT ENGINE
// (Syncs AltSnap & classic Win32 tray/app menus with Menus & Jump Lists; skips Nilesoft Shell)
// =============================================================================
namespace Win32MenuGlass {

using HThemeHandle = HANDLE;
struct DockDttOpts {
    DWORD dwSize;
    DWORD dwFlags;
    COLORREF crText;
    COLORREF crBorder;
    COLORREF crShadow;
    int iTextShadowType;
    POINT ptShadowOffset;
    int iBorderSize;
    int iFontPropId;
    int iColorPropId;
    int iStateId;
    BOOL fApplyOverlay;
    int iGlowSize;
    void* pfnDrawTextCallback;
    LPARAM lParam;
};
struct DockDtbOpts {
    DWORD dwSize;
    DWORD dwFlags;
    RECT rcClip;
};

using OpenThemeData_t        = HThemeHandle(WINAPI*)(HWND, LPCWSTR);
using OpenThemeDataEx_t      = HThemeHandle(WINAPI*)(HWND, LPCWSTR, DWORD);
using OpenThemeDataForDpi_t  = HThemeHandle(WINAPI*)(HWND, LPCWSTR, UINT);
using CloseThemeData_t       = HRESULT(WINAPI*)(HThemeHandle);
using DrawThemeBg_t          = HRESULT(WINAPI*)(HThemeHandle, HDC, int, int, LPCRECT, LPCRECT);
using DrawThemeBgEx_t        = HRESULT(WINAPI*)(HThemeHandle, HDC, int, int, LPCRECT, DockDtbOpts const*);
using DrawThemeText_t        = HRESULT(WINAPI*)(HThemeHandle, HDC, int, int, LPCWSTR, int, DWORD, DWORD, LPCRECT);
using DrawThemeTextEx_t      = HRESULT(WINAPI*)(HThemeHandle, HDC, int, int, LPCWSTR, int, DWORD, LPRECT, DockDttOpts const*);
using GdiAlphaBlend_t        = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);
using TrackPopupMenu_t       = BOOL(WINAPI*)(HMENU, UINT, int, int, int, HWND, const RECT*);
using TrackPopupMenuEx_t     = BOOL(WINAPI*)(HMENU, UINT, int, int, HWND, LPTPMPARAMS);

OpenThemeData_t       g_origOpenTheme = nullptr;
OpenThemeDataEx_t     g_origOpenThemeEx = nullptr;
OpenThemeDataForDpi_t g_origOpenThemeDpi = nullptr;
CloseThemeData_t      g_origCloseTheme = nullptr;
DrawThemeBg_t         g_origDrawThemeBg = nullptr;
DrawThemeBgEx_t       g_origDrawThemeBgEx = nullptr;
DrawThemeText_t       g_origDrawThemeText = nullptr;
DrawThemeTextEx_t     g_origDrawThemeTextEx = nullptr;
TrackPopupMenu_t      g_origTrackPopupMenu = nullptr;
TrackPopupMenuEx_t    g_origTrackPopupMenuEx = nullptr;

std::mutex g_mu;
std::unordered_set<HThemeHandle> g_menuThemes;
std::unordered_set<HWND> g_subclassedMenus;
std::atomic<int> g_inMenuProc{0};
std::atomic<bool> g_hooked{false};

static constexpr UINT_PTR kFadeCheckTimer = 0x5E77;
static constexpr PCWSTR kPropSig         = L"MacDockWin32MenuSig";
static constexpr PCWSTR kPropOrigProc    = L"MacDockMenuOrigProc";
static constexpr PCWSTR kPropTicks       = L"MacDockMenuFadeTicks";
static constexpr PCWSTR kPropSnapChecked = L"MacDockMenuSnapChk";
static constexpr PCWSTR kPropSnapX       = L"MacDockMenuSnapX";
static constexpr PCWSTR kPropSnapY       = L"MacDockMenuSnapY";
static constexpr PCWSTR kPropSnapUntil   = L"MacDockMenuSnapUntil";
static std::atomic<int> g_lastSnappedTrayGen{0};

static GdiAlphaBlend_t GetAlphaBlendFn() {
    static GdiAlphaBlend_t fn = []() -> GdiAlphaBlend_t {
        HMODULE g32 = GetModuleHandleW(L"gdi32.dll");
        return g32 ? (GdiAlphaBlend_t)GetProcAddress(g32, "GdiAlphaBlend") : nullptr;
    }();
    return fn;
}

struct MenuGlassCfg {
    int sig = 0;
    bool active = false;
    bool isLight = false;
    bool accentHover = true;
    BYTE accR = 10, accG = 132, accB = 255;
    DWORD gradColor = 0;
    int borderMode = 0;       // 0=Mac, 1=Standard, 2=Custom, 3=None
    int borderOpacity = 100;  // 0..100
    int borderWidth = 1;      // 0..8
    bool customBorder = false;
    COLORREF borderColor = RGB(255, 255, 255);
};

static MenuGlassCfg ReadMenuGlassCfg() {
    static std::mutex s_cfgMu;
    static int s_lastSig = -1;
    static MenuGlassCfg s_cached{};
    int sig = Wh_GetIntValue(L"jl_sig", 0);
    std::lock_guard lk(s_cfgMu);
    if (sig == s_lastSig && s_lastSig != -1) return s_cached;
    s_lastSig = sig;
    MenuGlassCfg c{};
    c.sig = sig;
    bool enabled = Wh_GetIntValue(L"jl_enabled", 1) != 0;
    bool blurWin32 = Wh_GetIntValue(L"jl_blurWin32", 1) != 0;
    bool accHover = Wh_GetIntValue(L"jl_win32AccentHover", 1) != 0;
    int accRgb = Wh_GetIntValue(L"jl_accentRgb", 0x0A84FF);
    int bg = Wh_GetIntValue(L"jl_bg", 0);
    int blur = Wh_GetIntValue(L"jl_blur", 15);
    int opacity = std::clamp(Wh_GetIntValue(L"jl_opacity", 25), 0, 100);
    int rgb = Wh_GetIntValue(L"jl_rgb", 0x333333);
    bool sysLight = Wh_GetIntValue(L"jl_sysLight", 0) != 0;
    int border = Wh_GetIntValue(L"jl_border", 0);
    int borderRgb = Wh_GetIntValue(L"jl_borderRgb", 0xFFFFFF);
    int borderOp = std::clamp(Wh_GetIntValue(L"jl_borderOpacity", 100), 0, 100);
    int borderW = std::clamp(Wh_GetIntValue(L"jl_borderWidth", 1), 0, 8);

    if (enabled && blurWin32 && blur > 0 && bg != (int)Background::None) {
        c.active = true;
        c.accentHover = accHover;
        c.accR = (BYTE)((accRgb >> 16) & 0xFF);
        c.accG = (BYTE)((accRgb >> 8) & 0xFF);
        c.accB = (BYTE)(accRgb & 0xFF);
        BYTE r = 26, g = 28, b = 36;
        if (bg == (int)Background::Custom) {
            r = (BYTE)((rgb >> 16) & 0xFF);
            g = (BYTE)((rgb >> 8) & 0xFF);
            b = (BYTE)(rgb & 0xFF);
            c.isLight = (0.299f * r + 0.587f * g + 0.114f * b) > 140.0f;
        } else if (bg == (int)Background::Light || (bg == (int)Background::System && sysLight)) {
            r = 238; g = 240; b = 246;
            c.isLight = true;
        }
        BYTE a = (BYTE)std::clamp((int)std::lround(opacity * 2.10f), 36, 205);
        c.gradColor = ((DWORD)a << 24) | ((DWORD)b << 16) | ((DWORD)g << 8) | (DWORD)r;
        c.borderMode = border;
        c.borderOpacity = borderOp;
        c.borderWidth = borderW;
        if (border == (int)Border::Custom) {
            c.customBorder = true;
            c.borderColor = RGB((borderRgb >> 16) & 0xFF, (borderRgb >> 8) & 0xFF, borderRgb & 0xFF);
        }
    }
    s_cached = c;
    return c;
}

// Pure-C++ anti-aliased rounded highlight pill written with exact premultiplied BGRA alpha for DWM Acrylic!
static void DrawMenuHoverPill(HDC hdc, LPCRECT pRect, MenuGlassCfg const& cfg, bool disabledHot) {
    int rw = pRect->right - pRect->left;
    int rh = pRect->bottom - pRect->top;
    if (rw < 8 || rh < 6 || rw > 2048 || rh > 256) return;

    HDC memDC = CreateCompatibleDC(hdc);
    if (!memDC) return;
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), rw, -rh, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(memDC);
        return;
    }

    float padX = std::clamp(rw * 0.025f, 3.0f, 6.0f);
    float padY = std::clamp(rh * 0.06f, 1.0f, 2.5f);
    float pw = std::max(2.0f, (float)rw - padX * 2.0f);
    float ph = std::max(2.0f, (float)rh - padY * 2.0f);
    float cx = rw * 0.5f;
    float cy = rh * 0.5f;
    float hx = pw * 0.5f;
    float hy = ph * 0.5f;
    float rad = std::min(std::min(hx, hy), std::max(4.5f, ph * 0.24f));

    float fillR = cfg.accentHover ? (float)cfg.accR : (cfg.isLight ? 16.0f : 255.0f);
    float fillG = cfg.accentHover ? (float)cfg.accG : (cfg.isLight ? 20.0f : 255.0f);
    float fillB = cfg.accentHover ? (float)cfg.accB : (cfg.isLight ? 30.0f : 255.0f);
    float baseA = cfg.accentHover
                      ? (disabledHot ? 0.20f : (cfg.isLight ? 0.44f : 0.52f))
                      : (disabledHot ? 0.08f : (cfg.isLight ? 0.13f : 0.18f));
    float rimR = cfg.accentHover ? std::min(255.0f, fillR * 0.55f + 255.0f * 0.45f) : (cfg.isLight ? 30.0f : 255.0f);
    float rimG = cfg.accentHover ? std::min(255.0f, fillG * 0.55f + 255.0f * 0.45f) : (cfg.isLight ? 34.0f : 255.0f);
    float rimB = cfg.accentHover ? std::min(255.0f, fillB * 0.55f + 255.0f * 0.45f) : (cfg.isLight ? 44.0f : 255.0f);
    float rimMaxA = cfg.accentHover ? (disabledHot ? 0.14f : 0.36f) : (disabledHot ? 0.06f : 0.20f);

    BYTE* dst = reinterpret_cast<BYTE*>(bits);
    memset(dst, 0, (size_t)rw * rh * 4);
    for (int y = 0; y < rh; ++y) {
        float py = (float)y + 0.5f;
        float vFrac = std::clamp((py - padY) / std::max(1.0f, ph), 0.0f, 1.0f);
        float gradMul = 1.08f - 0.16f * vFrac;
        float qy = std::fabs(py - cy) - (hy - rad);
        BYTE* row = dst + (size_t)y * rw * 4;
        for (int x = 0; x < rw; ++x) {
            float px = (float)x + 0.5f;
            float qx = std::fabs(px - cx) - (hx - rad);
            float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
            float d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - rad;
            if (d >= 0.5f) continue;
            float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
            float aF = std::clamp(baseA * gradMul, 0.0f, 0.88f) * cov;
            float rimCov = std::clamp(1.0f - std::fabs(d + 0.55f) / 0.72f, 0.0f, 1.0f) * cov;
            float aR = rimMaxA * rimCov;
            float outA = aR + aF * (1.0f - aR);
            if (outA <= 0.001f) continue;
            float pR = rimR * aR + fillR * aF * (1.0f - aR);
            float pG = rimG * aR + fillG * aF * (1.0f - aR);
            float pB = rimB * aR + fillB * aF * (1.0f - aR);
            BYTE* pxOut = row + x * 4;
            pxOut[0] = (BYTE)std::clamp((int)std::lround(pB), 0, 255);
            pxOut[1] = (BYTE)std::clamp((int)std::lround(pG), 0, 255);
            pxOut[2] = (BYTE)std::clamp((int)std::lround(pR), 0, 255);
            pxOut[3] = (BYTE)std::clamp((int)std::lround(outA * 255.0f), 0, 255);
        }
    }

    HGDIOBJ old = SelectObject(memDC, dib);
    BitBlt(hdc, pRect->left, pRect->top, rw, rh, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, old);
    DeleteObject(dib);
    DeleteDC(memDC);
}

static void DrawMenuSeparator(HDC hdc, LPCRECT pRect, MenuGlassCfg const& cfg) {
    int rw = pRect->right - pRect->left;
    int rh = pRect->bottom - pRect->top;
    if (rw < 4 || rh < 1 || rw > 2048 || rh > 64) return;

    HDC memDC = CreateCompatibleDC(hdc);
    if (!memDC) return;
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), rw, -rh, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(memDC);
        return;
    }

    BYTE* dst = reinterpret_cast<BYTE*>(bits);
    memset(dst, 0, (size_t)rw * rh * 4);
    int yMid = rh / 2;
    int inset = (rw > 28) ? 8 : 0;
    BYTE a = cfg.isLight ? 44 : 50;
    BYTE cr = cfg.isLight ? (BYTE)((20 * a) / 255) : a;
    BYTE cg = cfg.isLight ? (BYTE)((24 * a) / 255) : a;
    BYTE cb = cfg.isLight ? (BYTE)((34 * a) / 255) : a;
    BYTE* row = dst + (size_t)yMid * rw * 4;
    for (int x = inset; x < rw - inset; ++x) {
        BYTE* px = row + x * 4;
        px[0] = cb; px[1] = cg; px[2] = cr; px[3] = a;
    }

    HGDIOBJ old = SelectObject(memDC, dib);
    BitBlt(hdc, pRect->left, pRect->top, rw, rh, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, old);
    DeleteObject(dib);
    DeleteDC(memDC);
}

// Renders checkmarks / bullets / submenu arrows with guaranteed premultiplied alpha & contrast!
static bool DrawMenuGlyphComposited(HThemeHandle hTheme, HDC hdc, int iPartId, int iStateId,
                                    LPCRECT pRect, MenuGlassCfg const& cfg) {
    auto pAlpha = GetAlphaBlendFn();
    if (!pAlpha || !g_origDrawThemeBg) return false;
    int rw = pRect->right - pRect->left;
    int rh = pRect->bottom - pRect->top;
    if (rw < 2 || rh < 2 || rw > 256 || rh > 256) return false;

    HDC memDC = CreateCompatibleDC(hdc);
    if (!memDC) return false;
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), rw, -rh, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(memDC);
        return false;
    }

    memset(bits, 0, (size_t)rw * rh * 4);
    HGDIOBJ oldBmp = SelectObject(memDC, dib);
    RECT localRc{0, 0, rw, rh};
    HRESULT hr = g_origDrawThemeBg(hTheme, memDC, iPartId, iStateId, &localRc, nullptr);
    if (SUCCEEDED(hr)) {
        BYTE* px = reinterpret_cast<BYTE*>(bits);
        size_t total = (size_t)rw * rh;
        BYTE maxA = 0;
        for (size_t i = 0; i < total; ++i) {
            if (px[i * 4 + 3] > maxA) maxA = px[i * 4 + 3];
        }
        bool disabled = (iPartId == 11 && (iStateId == 2 || iStateId == 4)) ||
                        (iPartId == 16 && iStateId == 2);
        BYTE inkR = cfg.isLight ? (disabled ? 118 : 22) : (disabled ? 148 : 246);
        BYTE inkG = cfg.isLight ? (disabled ? 122 : 24) : (disabled ? 154 : 248);
        BYTE inkB = cfg.isLight ? (disabled ? 132 : 30) : (disabled ? 166 : 252);
        for (size_t i = 0; i < total; ++i) {
            BYTE* p = px + i * 4;
            BYTE cov = (maxA > 0) ? p[3] : std::max({p[0], p[1], p[2]});
            if (cov == 0) {
                p[0] = p[1] = p[2] = p[3] = 0;
            } else {
                p[0] = (BYTE)((inkB * cov) / 255);
                p[1] = (BYTE)((inkG * cov) / 255);
                p[2] = (BYTE)((inkR * cov) / 255);
                p[3] = cov;
            }
        }
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        pAlpha(hdc, pRect->left, pRect->top, rw, rh, memDC, 0, 0, rw, rh, bf);
    }
    SelectObject(memDC, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDC);
    return SUCCEEDED(hr);
}

static bool IsMenuClassString(LPCWSTR clsList) {
    if (!clsList || !*clsList) return false;
    std::wstring s = LowerCaseStr(clsList);
    if (s == L"menu") return true;
    size_t pos = s.rfind(L"::menu");
    if (pos != std::wstring::npos && pos + 6 == s.size()) return true;
    return false;
}

static bool IsClassicWin32MenuHwnd(HWND w) {
    if (!w || !IsWindow(w)) return false;
    WCHAR cls[32]{};
    if (!GetClassNameW(w, cls, ARRAYSIZE(cls)) || wcscmp(cls, L"#32768") != 0) return false;
    if (GetPropW(w, L"Nilesoft.Shell") != nullptr) return false;
    // Never fight Nilesoft Shell inside explorer.exe (shell.dll)
    if (g_isExplorer && GetModuleHandleW(L"shell.dll") != nullptr) return false;
    return true;
}

static HWND FindThreadClassicMenuHwnd(HDC hdc) {
    if (hdc) {
        HWND w = WindowFromDC(hdc);
        if (IsClassicWin32MenuHwnd(w)) return w;
    }
    HWND found = nullptr;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM lp) -> BOOL {
        if (IsClassicWin32MenuHwnd(w)) {
            *(HWND*)lp = w;
            return FALSE;
        }
        return TRUE;
    }, (LPARAM)&found);
    return found;
}

static void PaintMenuNonClientGlass(HWND hwnd, HDC dc, MenuGlassCfg const& cfg) {
    RECT wr{}, cr{};
    if (!GetWindowRect(hwnd, &wr) || !GetClientRect(hwnd, &cr)) return;
    int ww = wr.right - wr.left;
    int wh = wr.bottom - wr.top;
    if (ww <= 0 || wh <= 0 || ww > 2048 || wh > 2048) return;
    POINT tl{0, 0};
    ClientToScreen(hwnd, &tl);
    int cl = std::clamp((int)(tl.x - wr.left), 0, ww);
    int ct = std::clamp((int)(tl.y - wr.top), 0, wh);
    int crx = std::clamp(cl + (int)(cr.right - cr.left), cl, ww);
    int cry = std::clamp(ct + (int)(cr.bottom - cr.top), ct, wh);

    bool drawRim = (cfg.borderMode != (int)Border::None) &&
                   (cfg.borderMode == (int)Border::Mac || (cfg.borderWidth > 0 && cfg.borderOpacity > 0));
    if (!drawRim) {
        if (ct > 0) PatBlt(dc, 0, 0, ww, ct, BLACKNESS);
        if (wh > cry) PatBlt(dc, 0, cry, ww, wh - cry, BLACKNESS);
        if (cl > 0) PatBlt(dc, 0, ct, cl, cry - ct, BLACKNESS);
        if (ww > crx) PatBlt(dc, crx, ct, ww - crx, cry - ct, BLACKNESS);
        return;
    }

    HDC memDC = CreateCompatibleDC(dc);
    if (!memDC) {
        if (ct > 0) PatBlt(dc, 0, 0, ww, ct, BLACKNESS);
        if (wh > cry) PatBlt(dc, 0, cry, ww, wh - cry, BLACKNESS);
        if (cl > 0) PatBlt(dc, 0, ct, cl, cry - ct, BLACKNESS);
        if (ww > crx) PatBlt(dc, crx, ct, ww - crx, cry - ct, BLACKNESS);
        return;
    }
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), ww, -wh, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(memDC);
        if (ct > 0) PatBlt(dc, 0, 0, ww, ct, BLACKNESS);
        if (wh > cry) PatBlt(dc, 0, cry, ww, wh - cry, BLACKNESS);
        if (cl > 0) PatBlt(dc, 0, ct, cl, cry - ct, BLACKNESS);
        if (ww > crx) PatBlt(dc, crx, ct, ww - crx, cry - ct, BLACKNESS);
        return;
    }

    memset(bits, 0, (size_t)ww * wh * 4);
    UINT dpi = GetDpiForWindow(hwnd);
    float dpiScale = (dpi >= 72 && dpi <= 480) ? (dpi / 96.0f) : 1.0f;
    float rad = std::min(std::min((float)ww, (float)wh) * 0.5f, 8.0f * dpiScale);
    float cx = ww * 0.5f, cy = wh * 0.5f;
    float hx = cx, hy = cy;
    int maxNc = std::max(1, std::min({cl > 0 ? cl : 1, ct > 0 ? ct : 1,
                                      (ww - crx) > 0 ? (ww - crx) : 1,
                                      (wh - cry) > 0 ? (wh - cry) : 1}));
    float strokeW = (cfg.borderMode == (int)Border::Mac)
                        ? std::max(1.0f, 1.1f * dpiScale)
                        : std::clamp((float)cfg.borderWidth * dpiScale, 1.0f, (float)maxNc);

    float rimR = 255.0f, rimG = 255.0f, rimB = 255.0f;
    float topA = 0.24f, botA = 0.14f;
    if (cfg.borderMode == (int)Border::Custom) {
        rimR = (float)GetRValue(cfg.borderColor);
        rimG = (float)GetGValue(cfg.borderColor);
        rimB = (float)GetBValue(cfg.borderColor);
        topA = botA = std::clamp(cfg.borderOpacity / 100.0f, 0.0f, 1.0f);
    } else if (cfg.borderMode == (int)Border::Standard) {
        if (cfg.isLight) { rimR = 24.0f; rimG = 28.0f; rimB = 38.0f; }
        float baseOp = (cfg.isLight ? 0.22f : 0.26f) * std::clamp(cfg.borderOpacity / 100.0f, 0.0f, 1.0f);
        topA = botA = baseOp;
    } else {
        // Mac glass rim: crisp bright specular catchlight on top fading gently toward bottom
        if (cfg.isLight) {
            rimR = 255.0f; rimG = 255.0f; rimB = 255.0f;
            topA = 0.48f; botA = 0.24f;
        } else {
            rimR = 255.0f; rimG = 255.0f; rimB = 255.0f;
            topA = 0.26f; botA = 0.14f;
        }
    }

    BYTE* dst = reinterpret_cast<BYTE*>(bits);
    for (int y = 0; y < wh; ++y) {
        bool yInNc = (y < ct || y >= cry);
        float py = (float)y + 0.5f;
        float vFrac = std::clamp(py / std::max(1.0f, (float)wh), 0.0f, 1.0f);
        float baseA = topA + (botA - topA) * vFrac;
        float qy = std::fabs(py - cy) - (hy - rad);
        BYTE* row = dst + (size_t)y * ww * 4;
        for (int x = 0; x < ww; ++x) {
            if (!yInNc && x >= cl && x < crx) {
                x = crx - 1;
                continue;
            }
            float px = (float)x + 0.5f;
            float qx = std::fabs(px - cx) - (hx - rad);
            float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
            float d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - rad;
            // Smooth anti-aliased inner rim hugging the DWMWCP_ROUND boundary (d in [-strokeW, 0])
            if (d > 0.45f || d < -(strokeW + 0.75f)) continue;
            float outerCov = std::clamp((0.45f - d) / 0.85f, 0.0f, 1.0f);
            float innerCov = std::clamp((d + strokeW + 0.75f) / 0.85f, 0.0f, 1.0f);
            float a = baseA * outerCov * innerCov;
            if (a <= 0.002f) continue;
            BYTE* p = row + x * 4;
            p[0] = (BYTE)std::clamp((int)std::lround(rimB * a), 0, 255);
            p[1] = (BYTE)std::clamp((int)std::lround(rimG * a), 0, 255);
            p[2] = (BYTE)std::clamp((int)std::lround(rimR * a), 0, 255);
            p[3] = (BYTE)std::clamp((int)std::lround(a * 255.0f), 0, 255);
        }
    }

    int saved = SaveDC(dc);
    ExcludeClipRect(dc, cl, ct, crx, cry);
    HGDIOBJ old = SelectObject(memDC, dib);
    BitBlt(dc, 0, 0, ww, wh, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, old);
    if (saved) RestoreDC(dc, saved);
    DeleteObject(dib);
    DeleteDC(memDC);
}

static bool ApplyAcrylicToMenuHwnd(HWND w, MenuGlassCfg const& cfg, bool force = false, bool armFadeTimer = true);
static void EnsureMenuSubclassed(HWND w);

// Instantly snaps a misplaced #32768 tray context menu (e.g. Proton VPN or any NOTIFYICON_VERSION_4
// app spawned from Background Apps Fan) directly beside clickPt BEFORE first paint so there is zero jump!
static void MaybeSnapTrayPopupMenu(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || g_unloading) return;

    int gen = Wh_GetIntValue(L"tray_click_gen", 0);
    if (gen == 0 || gen == g_lastSnappedTrayGen.load(std::memory_order_acquire)) return;
    if ((int)(intptr_t)GetPropW(hwnd, kPropSnapChecked) == gen) return;

    int tickStored = Wh_GetIntValue(L"tray_click_tick", 0);
    if (tickStored == 0) return;
    uint32_t tickNow = (uint32_t)(GetTickCount64() & 0xFFFFFFFFu);
    uint32_t ageMs = (uint32_t)(tickNow - (uint32_t)tickStored);
    if (ageMs > 1200u) return;

    RECT mr{};
    if (!GetWindowRect(hwnd, &mr)) return;
    int mw = mr.right - mr.left;
    int mhPx = mr.bottom - mr.top;
    if (mw < 48 || mhPx < 28 || mw > 680 || mhPx > 820) return;

    SetPropW(hwnd, kPropSnapChecked, (HANDLE)(intptr_t)gen);

    POINT clickPt{Wh_GetIntValue(L"tray_click_x", 0), Wh_GetIntValue(L"tray_click_y", 0)};
    HMONITOR hMon = MonitorFromPoint(clickPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    RECT wrkRc{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (hMon && GetMonitorInfoW(hMon, &mi)) wrkRc = mi.rcWork;
    UINT dx = 96, dy = 96;
    float mDpi = (hMon && SUCCEEDED(GetDpiForMonitor(hMon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dy > 0)
                     ? (dy / 96.0f) : 1.0f;

    int dxRect = 0;
    if (clickPt.x < mr.left) dxRect = mr.left - clickPt.x;
    else if (clickPt.x > mr.right) dxRect = clickPt.x - mr.right;
    int dyRect = 0;
    if (clickPt.y < mr.top) dyRect = mr.top - clickPt.y;
    else if (clickPt.y > mr.bottom) dyRect = clickPt.y - mr.bottom;
    float distToMenu = std::hypot((float)dxRect, (float)dyRect);

    // Consume this tray-click generation so cascading submenus opened afterward are never repositioned!
    g_lastSnappedTrayGen.store(gen, std::memory_order_release);
    if (distToMenu <= 96.0f * mDpi) return;

    int offX = (int)std::lround(34.0f * mDpi);
    int pad = (int)std::lround(10.0f * mDpi);
    int nx = (clickPt.x + offX + mw <= wrkRc.right - pad)
                 ? (clickPt.x + offX)
                 : (clickPt.x - offX - mw);
    nx = std::clamp(nx, (int)wrkRc.left + pad, std::max((int)wrkRc.left + pad, (int)wrkRc.right - mw - pad));
    int ny = clickPt.y - mhPx + (int)std::lround(18.0f * mDpi);
    ny = std::clamp(ny, (int)wrkRc.top + pad, std::max((int)wrkRc.top + pad, (int)wrkRc.bottom - mhPx - pad));

    EnsureMenuSubclassed(hwnd);
    uint32_t lockUntil = (uint32_t)((GetTickCount64() + 260ULL) & 0xFFFFFFFFu);
    if (lockUntil == 0) lockUntil = 1;
    SetPropW(hwnd, kPropSnapX, (HANDLE)(intptr_t)(nx + 0x40000));
    SetPropW(hwnd, kPropSnapY, (HANDLE)(intptr_t)(ny + 0x40000));
    SetPropW(hwnd, kPropSnapUntil, (HANDLE)(uintptr_t)lockUntil);
    SetWindowPos(hwnd, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK MenuSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    struct InProcGuard {
        InProcGuard() { g_inMenuProc.fetch_add(1, std::memory_order_acq_rel); }
        ~InProcGuard() { g_inMenuProc.fetch_sub(1, std::memory_order_acq_rel); }
    } inGuard;

    WNDPROC origProc = (WNDPROC)GetPropW(hwnd, kPropOrigProc);
    if (!origProc) return DefWindowProcW(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY || g_unloading) {
        KillTimer(hwnd, kFadeCheckTimer);
        if ((WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == MenuSubclassProc) {
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)origProc);
        }
        RemovePropW(hwnd, kPropOrigProc);
        RemovePropW(hwnd, kPropSig);
        RemovePropW(hwnd, kPropTicks);
        RemovePropW(hwnd, kPropSnapChecked);
        RemovePropW(hwnd, kPropSnapX);
        RemovePropW(hwnd, kPropSnapY);
        RemovePropW(hwnd, kPropSnapUntil);
        {
            std::lock_guard lk(g_mu);
            g_subclassedMenus.erase(hwnd);
        }
        return CallWindowProcW(origProc, hwnd, msg, wParam, lParam);
    }

    if (msg == WM_WINDOWPOSCHANGING && lParam) {
        if (HANDLE untilH = GetPropW(hwnd, kPropSnapUntil)) {
            uint32_t untilT = (uint32_t)(uintptr_t)untilH;
            uint32_t nowT = (uint32_t)(GetTickCount64() & 0xFFFFFFFFu);
            if ((int32_t)(untilT - nowT) > 0) {
                auto* wp = reinterpret_cast<WINDOWPOS*>(lParam);
                if (!(wp->flags & SWP_NOMOVE)) {
                    int sx = (int)(intptr_t)GetPropW(hwnd, kPropSnapX) - 0x40000;
                    int sy = (int)(intptr_t)GetPropW(hwnd, kPropSnapY) - 0x40000;
                    if (std::abs(wp->x - sx) > 96 || std::abs(wp->y - sy) > 96) {
                        wp->x = sx;
                        wp->y = sy;
                    }
                }
            } else {
                RemovePropW(hwnd, kPropSnapX);
                RemovePropW(hwnd, kPropSnapY);
                RemovePropW(hwnd, kPropSnapUntil);
            }
        }
    } else if (msg == WM_SHOWWINDOW && !wParam) {
        RemovePropW(hwnd, kPropSnapChecked);
        RemovePropW(hwnd, kPropSnapX);
        RemovePropW(hwnd, kPropSnapY);
        RemovePropW(hwnd, kPropSnapUntil);
    }

    if (msg == WM_ERASEBKGND) {
        MenuGlassCfg cfg = ReadMenuGlassCfg();
        if (cfg.active && wParam) {
            RECT cr{};
            GetClientRect(hwnd, &cr);
            PatBlt((HDC)wParam, 0, 0, cr.right - cr.left, cr.bottom - cr.top, BLACKNESS);
            return 1;
        }
    } else if (msg == WM_NCPAINT) {
        MenuGlassCfg cfg = ReadMenuGlassCfg();
        if (cfg.active) {
            HDC ndc = GetWindowDC(hwnd);
            if (ndc) {
                PaintMenuNonClientGlass(hwnd, ndc, cfg);
                ReleaseDC(hwnd, ndc);
                return 0;
            }
        }
    } else if (msg == WM_PRINT) {
        LRESULT res = CallWindowProcW(origProc, hwnd, msg, wParam, lParam);
        MenuGlassCfg cfg = ReadMenuGlassCfg();
        if (cfg.active && wParam && (lParam & PRF_NONCLIENT)) {
            PaintMenuNonClientGlass(hwnd, (HDC)wParam, cfg);
        }
        return res;
    } else if (msg == WM_STYLECHANGED && wParam == (WPARAM)GWL_EXSTYLE) {
        LRESULT res = CallWindowProcW(origProc, hwnd, msg, wParam, lParam);
        if (!(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED)) {
            KillTimer(hwnd, kFadeCheckTimer);
            MenuGlassCfg cfg = ReadMenuGlassCfg();
            if (cfg.active) {
                ApplyAcrylicToMenuHwnd(hwnd, cfg, true, false);
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
            }
        }
        return res;
    } else if (msg == WM_TIMER && wParam == kFadeCheckTimer) {
        int ticks = (int)(intptr_t)GetPropW(hwnd, kPropTicks) + 1;
        SetPropW(hwnd, kPropTicks, (HANDLE)(intptr_t)ticks);
        bool layered = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
        if (!layered || ticks >= 20) {
            KillTimer(hwnd, kFadeCheckTimer);
            MenuGlassCfg cfg = ReadMenuGlassCfg();
            if (cfg.active) {
                ApplyAcrylicToMenuHwnd(hwnd, cfg, true, false);
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
            }
        }
        return 0;
    }

    return CallWindowProcW(origProc, hwnd, msg, wParam, lParam);
}

static void EnsureMenuSubclassed(HWND w) {
    if (!w || !IsWindow(w) || g_unloading) return;
    if (GetPropW(w, kPropOrigProc) != nullptr) return;
    WNDPROC cur = (WNDPROC)GetWindowLongPtrW(w, GWLP_WNDPROC);
    if (!cur || cur == MenuSubclassProc) return;
    SetPropW(w, kPropOrigProc, (HANDLE)cur);
    SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)MenuSubclassProc);
    std::lock_guard lk(g_mu);
    if (g_subclassedMenus.size() > 64) {
        for (auto it = g_subclassedMenus.begin(); it != g_subclassedMenus.end(); ) {
            if (!IsWindow(*it)) it = g_subclassedMenus.erase(it);
            else ++it;
        }
    }
    g_subclassedMenus.insert(w);
}

static bool ApplyAcrylicToMenuHwnd(HWND w, MenuGlassCfg const& cfg, bool force, bool armFadeTimer) {
    if (!w || !cfg.active) return false;
    EnsureMenuSubclassed(w);
    int wantSig = cfg.sig ? cfg.sig : 1;
    HANDLE curProp = GetPropW(w, kPropSig);
    if (!force && curProp && (int)(intptr_t)curProp == wantSig) return false;
    SetPropW(w, kPropSig, (HANDLE)(intptr_t)wantSig);

    MARGINS m{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(w, &m);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(w, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    // Suppress Windows 11 DWM's hard opaque 1px dark hardware border (DWMWA_COLOR_NONE);
    // PaintMenuNonClientGlass renders the matching translucent rounded Mac/Standard/Custom glass rim!
    COLORREF noDwmBorder = 0xFFFFFFFEu; /* DWMWA_COLOR_NONE */
    DwmSetWindowAttribute(w, 34 /* DWMWA_BORDER_COLOR */, &noDwmBorder, sizeof(noDwmBorder));

    struct AccPol { int AccentState; int AccentFlags; DWORD GradientColor; int AnimationId; };
    struct WcaData { DWORD Attribute; PVOID Data; ULONG SizeOfData; };
    using SetWcaFn = BOOL(WINAPI*)(HWND, WcaData*);
    static SetWcaFn pSetWca = []() -> SetWcaFn {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        return u32 ? (SetWcaFn)GetProcAddress(u32, "SetWindowCompositionAttribute") : nullptr;
    }();
    if (pSetWca) {
        AccPol pol{4 /* ACCENT_ENABLE_ACRYLICBLURBEHIND */, 0, cfg.gradColor, 0};
        WcaData d{19 /* WCA_ACCENT_POLICY */, &pol, sizeof(pol)};
        pSetWca(w, &d);
    }

    if (armFadeTimer && (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_LAYERED)) {
        SetPropW(w, kPropTicks, (HANDLE)0);
        SetTimer(w, kFadeCheckTimer, 16, nullptr);
    }
    return true;
}

static HWND ResolveMenuHwndForTheme(HThemeHandle hTheme, HDC hdc) {
    bool isMenuTheme = false;
    {
        std::lock_guard lk(g_mu);
        isMenuTheme = (g_menuThemes.find(hTheme) != g_menuThemes.end());
    }
    if (!isMenuTheme) {
        HWND dcWnd = WindowFromDC(hdc);
        if (IsClassicWin32MenuHwnd(dcWnd)) {
            std::lock_guard lk(g_mu);
            if (g_menuThemes.size() > 64) g_menuThemes.clear();
            g_menuThemes.insert(hTheme);
            return dcWnd;
        }
        // Handle initial WM_PRINT offscreen fade-in DC when hTheme was cached before mod injection!
        if (!dcWnd && hdc && GetObjectType(hdc) == OBJ_MEMDC) {
            HWND threadMenu = FindThreadClassicMenuHwnd(nullptr);
            if (threadMenu) {
                std::lock_guard lk(g_mu);
                if (g_menuThemes.size() > 64) g_menuThemes.clear();
                g_menuThemes.insert(hTheme);
                return threadMenu;
            }
        }
        return nullptr;
    }
    return FindThreadClassicMenuHwnd(hdc);
}

static bool IsMenuItemPart(int iPartId) {
    // 14 = MENU_POPUPITEM, 26 = MENU_POPUPITEMKBFOCUS, 27 = MENU_POPUPITEM_FOCUSABLE (Win11 Dark Mode)
    return iPartId == 14 || iPartId == 26 || iPartId == 27;
}

static bool TryHandleMenuPart(HThemeHandle hTheme, HDC hdc, int iPartId, int iStateId,
                              LPCRECT pRect, LPCRECT pClipRect) {
    if (g_unloading || !hdc || !pRect) return false;
    // 9=BG, 10=BORDERS, 11=CHECK, 12=CHECKBG, 13=GUTTER, 14/26/27=ITEM, 15=SEPARATOR, 16=SUBMENU
    if (iPartId != 9 && iPartId != 10 && iPartId != 11 && iPartId != 12 &&
        iPartId != 13 && iPartId != 15 && iPartId != 16 && !IsMenuItemPart(iPartId)) {
        return false;
    }

    HWND menuHwnd = ResolveMenuHwndForTheme(hTheme, hdc);
    if (!menuHwnd) return false;

    MaybeSnapTrayPopupMenu(menuHwnd);

    MenuGlassCfg cfg = ReadMenuGlassCfg();
    if (!cfg.active) return false;

    bool newlyStyled = ApplyAcrylicToMenuHwnd(menuHwnd, cfg, false);
    if (newlyStyled && iPartId != 9 && iPartId != 10) {
        RedrawWindow(menuHwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
    }

    int rw = pRect->right - pRect->left;
    int rh = pRect->bottom - pRect->top;
    if (rw <= 0 || rh <= 0) return true;

    int savedDc = 0;
    if (pClipRect) {
        savedDc = SaveDC(hdc);
        IntersectClipRect(hdc, pClipRect->left, pClipRect->top, pClipRect->right, pClipRect->bottom);
    }

    bool handled = true;
    if (IsMenuItemPart(iPartId)) {
        // 1 = MPI_NORMAL, 2 = MPI_HOT, 3 = MPI_DISABLED, 4 = MPI_DISABLEDHOT
        if (iStateId == 2 || iStateId == 4) {
            DrawMenuHoverPill(hdc, pRect, cfg, iStateId == 4);
        } else {
            PatBlt(hdc, pRect->left, pRect->top, rw, rh, BLACKNESS);
        }
    } else if (iPartId == 15) {
        DrawMenuSeparator(hdc, pRect, cfg);
    } else if (iPartId == 11 || iPartId == 16) {
        handled = DrawMenuGlyphComposited(hTheme, hdc, iPartId, iStateId, pRect, cfg);
    } else {
        // 9=BG, 10=BORDERS, 12=CHECKBG, 13=GUTTER -> clear to transparent alpha=0 for crisp DWM Acrylic
        PatBlt(hdc, pRect->left, pRect->top, rw, rh, BLACKNESS);
    }

    if (savedDc) RestoreDC(hdc, savedDc);
    return handled;
}

static bool TryHandleMenuText(HThemeHandle hTheme, HDC hdc, int iPartId, int iStateId,
                              LPCWSTR pszText, int cchText, DWORD dwTextFlags,
                              LPCRECT pRect, DockDttOpts const* pOrigOpts) {
    if (g_unloading || !hdc || !pRect || !pszText) return false;
    if (dwTextFlags & DT_CALCRECT) return false;
    if (pOrigOpts && (pOrigOpts->dwFlags & 0x00000200 /* DTT_CALCRECT */)) return false;
    if (!IsMenuItemPart(iPartId)) return false;

    auto pAlpha = GetAlphaBlendFn();
    if (!pAlpha || !g_origDrawThemeTextEx) return false;

    HWND menuHwnd = ResolveMenuHwndForTheme(hTheme, hdc);
    if (!menuHwnd) return false;

    MaybeSnapTrayPopupMenu(menuHwnd);

    MenuGlassCfg cfg = ReadMenuGlassCfg();
    if (!cfg.active) return false;

    ApplyAcrylicToMenuHwnd(menuHwnd, cfg, false);

    int rw = pRect->right - pRect->left;
    int rh = pRect->bottom - pRect->top;
    if (rw <= 0 || rh <= 0 || rw > 2048 || rh > 256) return false;

    bool disabled = (iStateId == 3 || iStateId == 4);
    bool hot = (iStateId == 2 || iStateId == 4);
    COLORREF crText = RGB(246, 248, 252);
    if (hot && cfg.accentHover) {
        bool brightAcc = (0.299f * cfg.accR + 0.587f * cfg.accG + 0.114f * cfg.accB) > 195.0f;
        crText = brightAcc ? (disabled ? RGB(72, 76, 86) : RGB(16, 18, 24))
                           : (disabled ? RGB(205, 210, 222) : RGB(255, 255, 255));
    } else if (cfg.isLight) {
        crText = disabled ? RGB(115, 120, 132) : RGB(18, 20, 28);
    } else {
        crText = disabled ? RGB(148, 154, 166) : RGB(246, 248, 252);
    }

    HDC memDC = CreateCompatibleDC(hdc);
    if (!memDC) return false;
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), rw, -rh, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(memDC);
        return false;
    }

    memset(bits, 0, (size_t)rw * rh * 4);
    HGDIOBJ oldBmp = SelectObject(memDC, dib);
    HFONT curFont = (HFONT)GetCurrentObject(hdc, OBJ_FONT);
    HGDIOBJ oldFont = curFont ? SelectObject(memDC, curFont) : nullptr;
    DWORD lay = GetLayout(hdc);
    if (lay != GDI_ERROR && lay != 0) SetLayout(memDC, lay);

    DockDttOpts opts{};
    if (pOrigOpts && pOrigOpts->dwSize >= sizeof(DWORD) * 2) {
        memcpy(&opts, pOrigOpts, std::min<size_t>(sizeof(opts), pOrigOpts->dwSize));
    }
    opts.dwSize = sizeof(opts);
    opts.dwFlags = (opts.dwFlags & ~0x00000200u) | 0x00002000u /* DTT_COMPOSITED */ | 0x00000001u /* DTT_TEXTCOLOR */;
    opts.crText = crText;

    RECT localRc{0, 0, rw, rh};
    HRESULT hr = g_origDrawThemeTextEx(hTheme, memDC, iPartId, iStateId, pszText, cchText,
                                       dwTextFlags, &localRc, &opts);
    if (SUCCEEDED(hr)) {
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        pAlpha(hdc, pRect->left, pRect->top, rw, rh, memDC, 0, 0, rw, rh, bf);
    }

    if (oldFont) SelectObject(memDC, oldFont);
    SelectObject(memDC, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDC);
    return SUCCEEDED(hr);
}

static void RegisterMenuThemeIfMatch(HThemeHandle h, LPCWSTR pszClassList) {
    if (h && !g_unloading && IsMenuClassString(pszClassList)) {
        std::lock_guard lk(g_mu);
        if (g_menuThemes.size() > 64) g_menuThemes.clear();
        g_menuThemes.insert(h);
    }
}

HThemeHandle WINAPI OpenThemeData_Hook(HWND hwnd, LPCWSTR pszClassList) {
    HThemeHandle h = g_origOpenTheme ? g_origOpenTheme(hwnd, pszClassList) : nullptr;
    RegisterMenuThemeIfMatch(h, pszClassList);
    return h;
}

HThemeHandle WINAPI OpenThemeDataEx_Hook(HWND hwnd, LPCWSTR pszClassList, DWORD dwFlags) {
    HThemeHandle h = g_origOpenThemeEx ? g_origOpenThemeEx(hwnd, pszClassList, dwFlags) : nullptr;
    RegisterMenuThemeIfMatch(h, pszClassList);
    return h;
}

HThemeHandle WINAPI OpenThemeDataForDpi_Hook(HWND hwnd, LPCWSTR pszClassList, UINT dpi) {
    HThemeHandle h = g_origOpenThemeDpi ? g_origOpenThemeDpi(hwnd, pszClassList, dpi) : nullptr;
    RegisterMenuThemeIfMatch(h, pszClassList);
    return h;
}

HRESULT WINAPI CloseThemeData_Hook(HThemeHandle hTheme) {
    if (hTheme) {
        std::lock_guard lk(g_mu);
        g_menuThemes.erase(hTheme);
    }
    return g_origCloseTheme ? g_origCloseTheme(hTheme) : S_OK;
}

HRESULT WINAPI DrawThemeBackground_Hook(HThemeHandle hTheme, HDC hdc, int iPartId, int iStateId,
                                        LPCRECT pRect, LPCRECT pClipRect) {
    if (TryHandleMenuPart(hTheme, hdc, iPartId, iStateId, pRect, pClipRect)) return S_OK;
    return g_origDrawThemeBg ? g_origDrawThemeBg(hTheme, hdc, iPartId, iStateId, pRect, pClipRect) : E_FAIL;
}

HRESULT WINAPI DrawThemeBackgroundEx_Hook(HThemeHandle hTheme, HDC hdc, int iPartId, int iStateId,
                                          LPCRECT pRect, DockDtbOpts const* pOptions) {
    LPCRECT clipRc = (pOptions && (pOptions->dwFlags & 0x00000001 /* DTBG_CLIPRECT */)) ? &pOptions->rcClip : nullptr;
    if (TryHandleMenuPart(hTheme, hdc, iPartId, iStateId, pRect, clipRc)) return S_OK;
    return g_origDrawThemeBgEx ? g_origDrawThemeBgEx(hTheme, hdc, iPartId, iStateId, pRect, pOptions) : E_FAIL;
}

HRESULT WINAPI DrawThemeText_Hook(HThemeHandle hTheme, HDC hdc, int iPartId, int iStateId,
                                  LPCWSTR pszText, int cchText, DWORD dwTextFlags,
                                  DWORD dwTextFlags2, LPCRECT pRect) {
    if (TryHandleMenuText(hTheme, hdc, iPartId, iStateId, pszText, cchText, dwTextFlags, pRect, nullptr)) {
        return S_OK;
    }
    return g_origDrawThemeText
               ? g_origDrawThemeText(hTheme, hdc, iPartId, iStateId, pszText, cchText, dwTextFlags, dwTextFlags2, pRect)
               : E_FAIL;
}

HRESULT WINAPI DrawThemeTextEx_Hook(HThemeHandle hTheme, HDC hdc, int iPartId, int iStateId,
                                    LPCWSTR pszText, int cchText, DWORD dwTextFlags,
                                    LPRECT pRect, DockDttOpts const* pOptions) {
    if (TryHandleMenuText(hTheme, hdc, iPartId, iStateId, pszText, cchText, dwTextFlags, pRect, pOptions)) {
        return S_OK;
    }
    return g_origDrawThemeTextEx
               ? g_origDrawThemeTextEx(hTheme, hdc, iPartId, iStateId, pszText, cchText, dwTextFlags, pRect, pOptions)
               : E_FAIL;
}

static thread_local int t_inTrackMenu = 0;

// KB135788 universal tray menu foreground fix: ensures hidden/background tray owners (e.g. LocalSend/Flutter,
// Electron, Qt) hold foreground before TrackPopupMenu/TrackPopupMenuEx so clicking outside on the desktop
// always dismisses the context menu cleanly even when opened from Windows' System Tray ^ overflow.
static bool EnsureTrayMenuOwnerForeground(HWND hWnd) {
    if (!g_isAppProcess || g_unloading || !hWnd || !IsWindow(hWnd)) return false;
    HWND fg = GetForegroundWindow();
    DWORD myPid = GetCurrentProcessId();
    DWORD fgPid = 0;
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, &fgPid) : 0;
    if (fgPid == myPid) return false;

    bool ownerIsTrayLike = !IsWindowVisible(hWnd) || IsIconic(hWnd) ||
                           ((GetWindowLongPtrW(hWnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0);
    bool fgIsShellOrNone = (fg == nullptr);
    if (fg && !fgIsShellOrNone) {
        WCHAR cls[64]{};
        if (GetClassNameW(fg, cls, ARRAYSIZE(cls)) > 0) {
            fgIsShellOrNone =
                (_wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
                 _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
                 _wcsicmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
                 _wcsicmp(cls, L"NotifyIconOverflowWindow") == 0 ||
                 _wcsicmp(cls, L"Progman") == 0 ||
                 _wcsicmp(cls, L"WorkerW") == 0 ||
                 _wcsicmp(cls, L"MacDockStackPopupWnd") == 0);
        }
    }
    if (!ownerIsTrayLike && !fgIsShellOrNone) return false;

    if (!SetForegroundWindow(hWnd)) {
        DWORD curTid = GetCurrentThreadId();
        if (fgTid && fgTid != curTid) {
            if (AttachThreadInput(curTid, fgTid, TRUE)) {
                SetForegroundWindow(hWnd);
                BringWindowToTop(hWnd);
                AttachThreadInput(curTid, fgTid, FALSE);
            }
        }
    }
    return true;
}

static BOOL WINAPI TrackPopupMenu_Hook(HMENU hMenu, UINT uFlags, int x, int y, int nReserved,
                                       HWND hWnd, const RECT* prcRect) {
    bool forcedFg = false;
    if (t_inTrackMenu == 0) forcedFg = EnsureTrayMenuOwnerForeground(hWnd);
    ++t_inTrackMenu;
    BOOL res = g_origTrackPopupMenu
                   ? g_origTrackPopupMenu(hMenu, uFlags, x, y, nReserved, hWnd, prcRect)
                   : FALSE;
    --t_inTrackMenu;
    if (forcedFg && !g_unloading && hWnd && IsWindow(hWnd)) {
        PostMessageW(hWnd, WM_NULL, 0, 0);
    }
    return res;
}

static BOOL WINAPI TrackPopupMenuEx_Hook(HMENU hMenu, UINT uFlags, int x, int y,
                                         HWND hWnd, LPTPMPARAMS lptpm) {
    bool forcedFg = false;
    if (t_inTrackMenu == 0) forcedFg = EnsureTrayMenuOwnerForeground(hWnd);
    ++t_inTrackMenu;
    BOOL res = g_origTrackPopupMenuEx
                   ? g_origTrackPopupMenuEx(hMenu, uFlags, x, y, hWnd, lptpm)
                   : FALSE;
    --t_inTrackMenu;
    if (forcedFg && !g_unloading && hWnd && IsWindow(hWnd)) {
        PostMessageW(hWnd, WM_NULL, 0, 0);
    }
    return res;
}

void Init() {
    if (g_hooked.exchange(true)) return;
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (!hUser32) return;
    if (g_isAppProcess) {
        if (auto p = (TrackPopupMenu_t)GetProcAddress(hUser32, "TrackPopupMenu")) {
            WindhawkUtils::SetFunctionHook(p, TrackPopupMenu_Hook, &g_origTrackPopupMenu);
        }
        if (auto p = (TrackPopupMenuEx_t)GetProcAddress(hUser32, "TrackPopupMenuEx")) {
            WindhawkUtils::SetFunctionHook(p, TrackPopupMenuEx_Hook, &g_origTrackPopupMenuEx);
        }
    }
    HMODULE hUx = GetModuleHandleW(L"uxtheme.dll");
    if (!hUx) hUx = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hUx) return;
    if (auto p = (OpenThemeData_t)GetProcAddress(hUx, "OpenThemeData")) {
        WindhawkUtils::SetFunctionHook(p, OpenThemeData_Hook, &g_origOpenTheme);
    }
    if (auto p = (OpenThemeDataEx_t)GetProcAddress(hUx, "OpenThemeDataEx")) {
        WindhawkUtils::SetFunctionHook(p, OpenThemeDataEx_Hook, &g_origOpenThemeEx);
    }
    if (auto p = (OpenThemeDataForDpi_t)GetProcAddress(hUx, "OpenThemeDataForDpi")) {
        WindhawkUtils::SetFunctionHook(p, OpenThemeDataForDpi_Hook, &g_origOpenThemeDpi);
    }
    if (auto p = (CloseThemeData_t)GetProcAddress(hUx, "CloseThemeData")) {
        WindhawkUtils::SetFunctionHook(p, CloseThemeData_Hook, &g_origCloseTheme);
    }
    if (auto p = (DrawThemeBg_t)GetProcAddress(hUx, "DrawThemeBackground")) {
        WindhawkUtils::SetFunctionHook(p, DrawThemeBackground_Hook, &g_origDrawThemeBg);
    }
    if (auto p = (DrawThemeBgEx_t)GetProcAddress(hUx, "DrawThemeBackgroundEx")) {
        WindhawkUtils::SetFunctionHook(p, DrawThemeBackgroundEx_Hook, &g_origDrawThemeBgEx);
    }
    if (auto p = (DrawThemeText_t)GetProcAddress(hUx, "DrawThemeText")) {
        WindhawkUtils::SetFunctionHook(p, DrawThemeText_Hook, &g_origDrawThemeText);
    }
    if (auto p = (DrawThemeTextEx_t)GetProcAddress(hUx, "DrawThemeTextEx")) {
        WindhawkUtils::SetFunctionHook(p, DrawThemeTextEx_Hook, &g_origDrawThemeTextEx);
    }
}

void Uninit() {
    std::vector<HWND> menus;
    {
        std::lock_guard lk(g_mu);
        menus.assign(g_subclassedMenus.begin(), g_subclassedMenus.end());
        g_subclassedMenus.clear();
        g_menuThemes.clear();
    }
    for (HWND w : menus) {
        if (!w || !IsWindow(w)) continue;
        KillTimer(w, kFadeCheckTimer);
        WNDPROC origProc = (WNDPROC)GetPropW(w, kPropOrigProc);
        if (origProc && (WNDPROC)GetWindowLongPtrW(w, GWLP_WNDPROC) == MenuSubclassProc) {
            SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)origProc);
        }
        RemovePropW(w, kPropOrigProc);
        RemovePropW(w, kPropSig);
        RemovePropW(w, kPropTicks);
        RemovePropW(w, kPropSnapChecked);
        RemovePropW(w, kPropSnapX);
        RemovePropW(w, kPropSnapY);
        RemovePropW(w, kPropSnapUntil);
    }
    for (int i = 0; i < 50 && g_inMenuProc.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(10);
    }
}

}  // namespace Win32MenuGlass

// =============================================================================
// WINDHAWK ENTRY POINTS
// =============================================================================

bool IsCurrentProcessName(PCWSTR targetExe) {
    WCHAR path[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!n || n >= ARRAYSIZE(path)) return false;
    PCWSTR file = wcsrchr(path, L'\\');
    file = file ? file + 1 : path;
    return _wcsicmp(file, targetExe) == 0;
}
