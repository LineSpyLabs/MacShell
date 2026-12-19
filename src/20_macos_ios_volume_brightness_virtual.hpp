// =============================================================================
// MACOS & IOS VOLUME, BRIGHTNESS, VIRTUAL DESKTOP, MIC & LOCK OVERLAY
// (Hardware Direct2D + DirectWrite, Zero-Lag Bar, Global Dock Scroll, Screenshots)
// =============================================================================

namespace MacHud {

constexpr WCHAR kHudClassName[] = L"Windhawk_" WH_MOD_ID L"_MacHud";

constexpr UINT kMsgAudioChanged = WM_APP + 1;
constexpr UINT kMsgMicChanged = WM_APP + 2;
constexpr UINT kMsgDeviceChanged = WM_APP + 3;
constexpr UINT kMsgAdjustVolume = WM_APP + 4;
constexpr UINT kMsgSettingsUpdated = WM_APP + 5;
constexpr UINT kMsgShowPreview = WM_APP + 6;

constexpr UINT_PTR kAnimTimer = 1;
constexpr UINT_PTR kWatchTimer = 2;

// Local COM GUIDs so we never depend on -luuid or -ldwrite
constexpr GUID kIID_IUnknown = {
    0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID kIID_IDWriteFactory = {
    0xB859EE5A, 0xD838, 0x4B5B, {0xA2, 0xE8, 0x1A, 0xDC, 0x7D, 0x93, 0xDB, 0x48}};
constexpr GUID kCLSID_MMDeviceEnumerator = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
constexpr GUID kIID_IMMDeviceEnumerator = {
    0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
constexpr GUID kIID_IAudioEndpointVolume = {
    0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};
constexpr GUID kIID_IAudioEndpointVolumeCallback = {
    0x657804FA, 0xD6AD, 0x4496, {0x8A, 0x60, 0x35, 0x27, 0x52, 0xAF, 0x4F, 0x89}};
constexpr GUID kIID_IMMNotificationClient = {
    0x7991EEC9, 0x7E89, 0x4D85, {0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0}};

// Internal laptop backlight IOCTLs (no extra WDK headers required)
constexpr DWORD kIoctlQueryDisplayBrightness = 0x00230498;
constexpr DWORD kIoctlSetDisplayBrightness = 0x0023049C;
struct DisplayBrightnessInfo {
    UCHAR ucDisplayPolicy;
    UCHAR ucACBrightness;
    UCHAR ucDCBrightness;
};

// Dynamic dxva2.dll types for external DDC/CI monitor brightness fallback
#pragma pack(push, 1)
struct PhysicalMonitorItem {
    HANDLE hPhysicalMonitor;
    WCHAR szPhysicalMonitorDescription[128];
};
#pragma pack(pop)
using GetNumPhysMon_t = BOOL(WINAPI*)(HMONITOR, LPDWORD);
using GetPhysMons_t = BOOL(WINAPI*)(HMONITOR, DWORD, PhysicalMonitorItem*);
using DestroyPhysMons_t = BOOL(WINAPI*)(DWORD, PhysicalMonitorItem*);
using GetMonBright_t = BOOL(WINAPI*)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
using SetMonBright_t = BOOL(WINAPI*)(HANDLE, DWORD);

enum class HudKind { Volume, Brightness, Mic, CapsLock, NumLock, Desktop };

std::mutex g_hudLifecycleMutex;
HANDLE g_hudThread = nullptr;
DWORD g_hudThreadId = 0;
std::atomic<HWND> g_hudHwnd = nullptr;
std::atomic<int> g_hudPreviewKind = 0;

// Published physical screen rects of visible dock plates for instant WH_MOUSE_LL scroll-on-dock
std::mutex g_dockRectsMutex;
std::vector<RECT> g_dockScreenRects;
std::atomic<bool> g_dockWheelAllowed = false;

void PublishDockRects(std::vector<RECT> rects, bool wheelAllowed) {
    {
        std::lock_guard lock(g_dockRectsMutex);
        g_dockScreenRects = std::move(rects);
    }
    g_dockWheelAllowed.store(wheelAllowed);
}

bool PointInDockRects(POINT pt) {
    if (!g_dockWheelAllowed.load()) return false;
    std::lock_guard lock(g_dockRectsMutex);
    for (RECT const& rc : g_dockScreenRects) {
        if (PtInRect(&rc, pt)) return true;
    }
    return false;
}

bool SystemUsesLightThemeReg() {
    DWORD val = 0, sz = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
        return val != 0;
    }
    return false;
}

D2D1_COLOR_F D2DCol(BYTE a, BYTE r, BYTE g, BYTE b) {
    return {r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
}

// Reads Windows 11's genuine Fluent AccentPalette (Light2 for dark glass, Dark1 for light glass)
// so sliders match WinUI 3's vibrant luminous accent instead of the muted DWM titlebar slate.
struct FluentAccentPair {
    D2D1_COLOR_F primary;    // main bar fill (Light2 on dark, Dark1 on light)
    D2D1_COLOR_F secondary;  // deeper companion tone
};

FluentAccentPair WindowsFluentAccentD2D(bool lightSurface) {
    BYTE pal[32]{};
    DWORD sz = sizeof(pal);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, nullptr, pal, &sz) == ERROR_SUCCESS &&
        sz >= 24) {
        auto readIdx = [&](int idx) -> D2D1_COLOR_F {
            BYTE r = pal[idx * 4 + 0];
            BYTE g = pal[idx * 4 + 1];
            BYTE b = pal[idx * 4 + 2];
            return D2DCol(255, r, g, b);
        };
        // Palette layout: [0]=Light3, [1]=Light2, [2]=Light1, [3]=Base, [4]=Dark1, [5]=Dark2
        D2D1_COLOR_F p = lightSurface ? readIdx(4) : readIdx(1);
        D2D1_COLOR_F b = readIdx(3);
        if (p.r + p.g + p.b > 0.15f) return {p, b};
    }
    DWORD abgr = 0;
    DWORD dsz = sizeof(abgr);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                     RRF_RT_REG_DWORD, nullptr, &abgr, &dsz) == ERROR_SUCCESS) {
        BYTE r = (BYTE)(abgr & 0xFF);
        BYTE g = (BYTE)((abgr >> 8) & 0xFF);
        BYTE b = (BYTE)((abgr >> 16) & 0xFF);
        if (r + g + b > 24) {
            Color base{255, r, g, b};
            Color lifted = ShiftLightness(base, lightSurface ? -0.06f : 0.18f);
            return {D2DCol(255, lifted.R, lifted.G, lifted.B), D2DCol(255, r, g, b)};
        }
    }
    return lightSurface ? FluentAccentPair{D2DCol(255, 0, 103, 192), D2DCol(255, 0, 120, 212)}
                        : FluentAccentPair{D2DCol(255, 96, 205, 255), D2DCol(255, 0, 120, 212)};
}

std::wstring FormatGuidBraced(GUID const& g) {
    WCHAR buf[64]{};
    if (StringFromGUID2(g, buf, ARRAYSIZE(buf)) > 0) return buf;
    return {};
}

// ---- Core Audio COM callbacks (100% silent, event-driven) ----

class EndpointVolCb final : public IAudioEndpointVolumeCallback {
public:
    EndpointVolCb(UINT msg) : m_msg(msg) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, kIID_IUnknown) || IsEqualIID(riid, kIID_IAudioEndpointVolumeCallback)) {
            *ppv = static_cast<IAudioEndpointVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)--m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) override {
        if (!pNotify || g_unloading) return S_OK;
        HWND w = g_hudHwnd.load();
        if (w && IsWindow(w)) {
            int pct = std::clamp((int)std::lround(pNotify->fMasterVolume * 1000.0f), 0, 1000);
            PostMessageW(w, m_msg, (WPARAM)pct, (LPARAM)(pNotify->bMuted ? 1 : 0));
        }
        return S_OK;
    }

private:
    std::atomic<long> m_ref{1};
    UINT m_msg;
};

class DeviceNotifCb final : public IMMNotificationClient {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, kIID_IUnknown) || IsEqualIID(riid, kIID_IMMNotificationClient)) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)--m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role,
                                                     LPCWSTR) override {
        if ((flow == eRender || flow == eCapture) && role == eMultimedia && !g_unloading) {
            if (HWND w = g_hudHwnd.load(); w && IsWindow(w)) {
                PostMessageW(w, kMsgDeviceChanged, 0, 0);
            }
        }
        return S_OK;
    }

private:
    std::atomic<long> m_ref{1};
};

// ---- Pure Direct2D + DirectWrite GPU Engine ----

// Standards-compliant DirectWrite 1.0 custom font file loader (zero extra headers/libs)
constexpr GUID kGuidIUnknown = {
    0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID kGuidIDWriteFontFileEnumerator = {
    0x72755049, 0x5FF7, 0x435D, {0x83, 0x48, 0x4B, 0xE9, 0x7C, 0xFA, 0x6C, 0x7C}};
constexpr GUID kGuidIDWriteFontCollectionLoader = {
    0xCCA920E4, 0x52F0, 0x492B, {0xBF, 0xA8, 0x29, 0xC7, 0x2E, 0xE0, 0xA4, 0x68}};

class DockDWriteFontFileEnumerator final : public IDWriteFontFileEnumerator {
public:
    DockDWriteFontFileEnumerator(IDWriteFactory* factory, std::wstring path)
        : m_ref(1), m_factory(factory), m_path(std::move(path)), m_done(false) {
        if (m_factory) m_factory->AddRef();
    }
    ~DockDWriteFontFileEnumerator() {
        if (m_file) m_file->Release();
        if (m_factory) m_factory->Release();
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualGUID(riid, kGuidIUnknown) ||
            IsEqualGUID(riid, kGuidIDWriteFontFileEnumerator)) {
            *ppv = static_cast<IDWriteFontFileEnumerator*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE MoveNext(BOOL* hasCurrentFile) override {
        if (!hasCurrentFile) return E_POINTER;
        *hasCurrentFile = FALSE;
        if (m_done || !m_factory || m_path.empty()) return S_OK;
        m_done = true;
        if (m_file) {
            m_file->Release();
            m_file = nullptr;
        }
        HRESULT hr = m_factory->CreateFontFileReference(m_path.c_str(), nullptr, &m_file);
        if (SUCCEEDED(hr) && m_file) {
            *hasCurrentFile = TRUE;
            return S_OK;
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentFontFile(IDWriteFontFile** fontFile) override {
        if (!fontFile) return E_POINTER;
        if (!m_file) {
            *fontFile = nullptr;
            return E_FAIL;
        }
        m_file->AddRef();
        *fontFile = m_file;
        return S_OK;
    }

private:
    LONG m_ref;
    IDWriteFactory* m_factory;
    IDWriteFontFile* m_file = nullptr;
    std::wstring m_path;
    bool m_done;
};

class DockDWriteFontCollectionLoader final : public IDWriteFontCollectionLoader {
public:
    DockDWriteFontCollectionLoader() : m_ref(1) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualGUID(riid, kGuidIUnknown) ||
            IsEqualGUID(riid, kGuidIDWriteFontCollectionLoader)) {
            *ppv = static_cast<IDWriteFontCollectionLoader*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE CreateEnumeratorFromKey(
        IDWriteFactory* factory, void const* collectionKey, UINT32 collectionKeySize,
        IDWriteFontFileEnumerator** fontFileEnumerator) override {
        if (!fontFileEnumerator) return E_POINTER;
        *fontFileEnumerator = nullptr;
        if (!collectionKey || collectionKeySize < sizeof(wchar_t)) return E_INVALIDARG;
        std::wstring path((wchar_t const*)collectionKey, collectionKeySize / sizeof(wchar_t));
        *fontFileEnumerator = new (std::nothrow) DockDWriteFontFileEnumerator(factory, std::move(path));
        return *fontFileEnumerator ? S_OK : E_OUTOFMEMORY;
    }

private:
    LONG m_ref;
};

struct HudRenderer {
    HMONITOR monitor = nullptr;
    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<ID3D11DeviceContext> ctx3d;
    winrt::com_ptr<ID2D1Device> d2d;
    winrt::com_ptr<ID2D1DeviceContext> ctx2d;
    winrt::com_ptr<ID2D1Factory> d2dFactory;
    winrt::com_ptr<IDWriteFactory> dwrite;
    DockDWriteFontCollectionLoader* customFontLoader = nullptr;
    std::array<std::wstring, 3> dwCustomPath;
    std::array<std::wstring, 3> dwCustomName;
    std::array<winrt::com_ptr<IDWriteFontCollection>, 3> dwCustomColl;
    winrt::com_ptr<IDWriteFontCollection> sysFontColl;
    std::unordered_map<std::wstring, winrt::com_ptr<IDWriteTextFormat>> fontCache;
    std::unordered_map<uint32_t, winrt::com_ptr<ID2D1SolidColorBrush>> solidBrushCache;
    winrt::com_ptr<ID2D1Bitmap1> grainBmp;
    winrt::com_ptr<ID2D1BitmapBrush1> grainBrush;
    winrt::com_ptr<ID2D1StrokeStyle> roundStroke;

    HANDLE sharedOpenedHandle = nullptr;
    winrt::com_ptr<ID3D11Texture2D> sharedOpenedTex;
    winrt::com_ptr<IDXGIKeyedMutex> sharedOpenedLock;

    winrt::com_ptr<ID3D11Texture2D> behindTex;
    winrt::com_ptr<ID2D1Bitmap1> behindBmp;
    SIZE behindCap{};
    RECT lastCaptureAround{};
    RECT lastValidInBehind{};
    ULONGLONG lastBitBltTick = 0;
    bool hasBackdrop = false;

    winrt::com_ptr<ID2D1Bitmap1> mapBmp;
    SIZE mapCap{};
    std::vector<float> mapPixels;
    struct HudImgSlot {
        winrt::com_ptr<ID2D1Bitmap1> bmp;
        BgImageSpec spec;
        int w = 0, h = 0;
        float avgLum = 0.5f;
        void Reset() { bmp = nullptr; spec = {}; w = h = 0; avgLum = 0.5f; }
    };
    HudImgSlot bgImgSlots[3];  // 0 = panel bg / dial pipe, 1 = bar fill / dial arc, 2 = dial center disc
    ID2D1Bitmap1* EnsureBgSlot(int idx, BgImageSpec const& spec, int iw, int ih, float* outLum = nullptr) {
        if (idx < 0 || idx >= 3 || !spec.Active() || !ctx2d) return nullptr;
        auto& sl = bgImgSlots[idx];
        iw = std::max(8, iw);
        ih = std::max(8, ih);
        if (!sl.bmp || sl.spec != spec || std::abs(iw - sl.w) >= 2 || std::abs(ih - sl.h) >= 2) {
            sl.bmp = nullptr;
            std::vector<BYTE> bgPx;
            float lum = 0.5f;
            if (RenderFocalBgImage(spec, iw, ih, bgPx, true, &lum)) {
                D2D1_BITMAP_PROPERTIES1 bp{
                    {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED},
                    96, 96, D2D1_BITMAP_OPTIONS_NONE, nullptr};
                if (SUCCEEDED(ctx2d->CreateBitmap(D2D1_SIZE_U{(UINT32)iw, (UINT32)ih},
                                                  bgPx.data(), (UINT32)iw * 4, &bp,
                                                  sl.bmp.put()))) {
                    sl.spec = spec;
                    sl.w = iw;
                    sl.h = ih;
                    sl.avgLum = lum;
                }
            }
        }
        if (sl.bmp && outLum) *outLum = sl.avgLum;
        return sl.bmp.get();
    }
    float mapScale = 1.0f;
    std::array<float, 11> mapFor{};

    winrt::com_ptr<ID3D11Texture2D> shadowTex;
    winrt::com_ptr<ID2D1Bitmap1> shadowBmp;
    SIZE shadowSize{};

    winrt::com_ptr<ID3D11Texture2D> outTex;
    winrt::com_ptr<ID2D1Bitmap1> outBmp;
    winrt::com_ptr<ID3D11Texture2D> stagingTex;
    SIZE outSize{};

    // Cached layered-window present surface (avoids CreateCompatibleDC/CreateDIBSection every frame!)
    HDC presentDc = nullptr;
    HBITMAP presentBmp = nullptr;
    HGDIOBJ presentOldBmp = nullptr;
    void* presentBits = nullptr;
    SIZE presentSize{};

    ~HudRenderer() { ReleasePresentSurface(); }

    void ReleasePresentSurface() {
        if (presentDc) {
            if (presentOldBmp) SelectObject(presentDc, presentOldBmp);
            DeleteDC(presentDc);
        }
        if (presentBmp) DeleteObject(presentBmp);
        presentDc = nullptr;
        presentBmp = nullptr;
        presentOldBmp = nullptr;
        presentBits = nullptr;
        presentSize = {};
    }

    bool EnsurePresentSurface(HDC screenDc, int W, int H) {
        if (presentDc && presentBmp && presentBits && presentSize.cx == W && presentSize.cy == H) {
            return true;
        }
        ReleasePresentSurface();
        presentDc = CreateCompatibleDC(screenDc);
        if (!presentDc) return false;
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
        presentBmp = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &presentBits, nullptr, 0);
        if (!presentBmp || !presentBits) {
            ReleasePresentSurface();
            return false;
        }
        presentOldBmp = SelectObject(presentDc, presentBmp);
        presentSize = {W, H};
        return true;
    }

    bool HasTransientSurfaces() const {
        if (presentBmp || behindTex || outTex || stagingTex || shadowTex || mapBmp ||
            sharedOpenedTex || !mapPixels.empty()) {
            return true;
        }
        for (auto const& sl : bgImgSlots) {
            if (sl.bmp) return true;
        }
        return false;
    }

    // Frees GPU textures, displacement map & layered present DIB after the HUD sits hidden,
    // while keeping d3d/d2d/dwrite devices warm for zero cold-start stutter on the next tap.
    void ReleaseTransientSurfaces() {
        ReleasePresentSurface();
        sharedOpenedLock = nullptr;
        sharedOpenedTex = nullptr;
        sharedOpenedHandle = nullptr;
        behindBmp = nullptr;
        behindTex = nullptr;
        behindCap = {};
        hasBackdrop = false;
        mapBmp = nullptr;
        mapCap = {};
        mapFor = {};
        std::vector<float>().swap(mapPixels);
        for (auto& sl : bgImgSlots) sl.Reset();
        grainBrush = nullptr;
        grainBmp = nullptr;
        shadowBmp = nullptr;
        shadowTex = nullptr;
        shadowSize = {};
        outBmp = nullptr;
        outTex = nullptr;
        stagingTex = nullptr;
        outSize = {};
    }

    void Reset() {
        ReleaseTransientSurfaces();
        solidBrushCache.clear();
        fontCache.clear();
        sysFontColl = nullptr;
        for (int i = 0; i < 3; i++) {
            dwCustomColl[i] = nullptr;
            dwCustomPath[i].clear();
            dwCustomName[i].clear();
        }
        if (dwrite && customFontLoader) {
            dwrite->UnregisterFontCollectionLoader(customFontLoader);
            customFontLoader->Release();
            customFontLoader = nullptr;
        }
        roundStroke = nullptr;
        dwrite = nullptr;
        d2dFactory = nullptr;
        ctx2d = nullptr;
        d2d = nullptr;
        ctx3d = nullptr;
        d3d = nullptr;
        monitor = nullptr;
    }

    bool EnsureDevice(HMONITOR mon) {
        if (!mon) return false;
        if (d3d && ctx3d && d2d && ctx2d && d2dFactory && monitor == mon) return true;
        if (monitor != mon) Reset();
        try {
            auto adapter = AdapterFor(mon);
            HRESULT hr = D3D11CreateDevice(
                adapter.get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
                nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                d3d.put(), nullptr, ctx3d.put());
            if (FAILED(hr)) {
                winrt::check_hresult(D3D11CreateDevice(
                    nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                    nullptr, 0, D3D11_SDK_VERSION, d3d.put(), nullptr, ctx3d.put()));
            }
            using CreateD2D_t =
                HRESULT(WINAPI*)(IDXGIDevice*, const D2D1_CREATION_PROPERTIES*, ID2D1Device**);
            D2D1_CREATION_PROPERTIES props{D2D1_THREADING_MODE_SINGLE_THREADED,
                                           D2D1_DEBUG_LEVEL_NONE,
                                           D2D1_DEVICE_CONTEXT_OPTIONS_NONE};
            winrt::check_hresult(LoadSystemFunction<CreateD2D_t>(L"d2d1.dll", "D2D1CreateDevice")(
                d3d.as<IDXGIDevice>().get(), &props, d2d.put()));
            winrt::check_hresult(
                d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, ctx2d.put()));
            d2d->GetFactory(d2dFactory.put());

            D2D1_STROKE_STYLE_PROPERTIES ssp{};
            ssp.startCap = D2D1_CAP_STYLE_ROUND;
            ssp.endCap = D2D1_CAP_STYLE_ROUND;
            ssp.dashCap = D2D1_CAP_STYLE_ROUND;
            ssp.lineJoin = D2D1_LINE_JOIN_ROUND;
            ssp.miterLimit = 4.0f;
            ssp.dashStyle = D2D1_DASH_STYLE_SOLID;
            d2dFactory->CreateStrokeStyle(&ssp, nullptr, 0, roundStroke.put());

            using DWriteCreateFactory_t =
                HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
            try {
                auto fn =
                    LoadSystemFunction<DWriteCreateFactory_t>(L"dwrite.dll", "DWriteCreateFactory");
                winrt::com_ptr<IUnknown> unk;
                if (SUCCEEDED(fn(DWRITE_FACTORY_TYPE_SHARED, kIID_IDWriteFactory, unk.put()))) {
                    dwrite = unk.try_as<IDWriteFactory>();
                }
            } catch (...) {
            }

            monitor = mon;
            return true;
        } catch (...) {
            Reset();
            return false;
        }
    }

    bool EnsureBehindTex(LONG cx, LONG cy) {
        if (behindTex && behindBmp && behindCap.cx >= cx && behindCap.cy >= cy) return true;
        D3D11_TEXTURE2D_DESC bDesc{};
        bDesc.Width = RoundUp(cx, 128);
        bDesc.Height = RoundUp(cy, 64);
        bDesc.MipLevels = bDesc.ArraySize = 1;
        bDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bDesc.SampleDesc.Count = 1;
        bDesc.Usage = D3D11_USAGE_DEFAULT;
        bDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        behindTex = nullptr;
        behindBmp = nullptr;
        if (FAILED(d3d->CreateTexture2D(&bDesc, nullptr, behindTex.put()))) return false;
        D2D1_BITMAP_PROPERTIES1 props{{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE}, 96, 96,
                                      D2D1_BITMAP_OPTIONS_NONE, nullptr};
        if (FAILED(ctx2d->CreateBitmapFromDxgiSurface(behindTex.as<IDXGISurface>().get(), &props,
                                                      behindBmp.put()))) {
            behindTex = nullptr;
            return false;
        }
        behindCap = {(LONG)bDesc.Width, (LONG)bDesc.Height};
        hasBackdrop = false;
        return true;
    }

    // Dual-mode behind-overlay capture:
    // - When `screenshotSafeReuse` is true and `hasBackdrop` covers `around`, reuses the clean
    //   pre-show backdrop (zero BitBlt overhead during bar animation & lets the overlay stay
    //   at WDA_NONE so screenshots capture the volume bar!).
    // - Otherwise captures fresh pixels from explorer.exe's shared DXGI capture texture or fast
    //   sub-rect BitBlt.
    bool CaptureBehind(HMONITOR mon, RECT const& monRect, RECT const& around,
                       bool screenshotSafeReuse, RECT& outValid, POINT& outOffset,
                       int capPadX = 48, int capPadY = 48) {
        outOffset = {0, 0};
        if (screenshotSafeReuse && hasBackdrop &&
            ((around.left >= lastCaptureAround.left && around.top >= lastCaptureAround.top &&
              around.right <= lastCaptureAround.right && around.bottom <= lastCaptureAround.bottom) ||
             (capPadX == 0 && capPadY == 0))) {
            outValid = lastValidInBehind;
            outOffset = {around.left - lastCaptureAround.left, around.top - lastCaptureAround.top};
            return true;
        }

        // Pad capture around the HUD trajectory so slide/morph/elastic springs stay inside the cached box
        RECT capRect{around.left - capPadX, around.top - capPadY, around.right + capPadX, around.bottom + capPadY};
        if (!IntersectRect(&outValid, &capRect, &monRect)) return false;
        LONG areaW = capRect.right - capRect.left;
        LONG areaH = capRect.bottom - capRect.top;
        if (areaW <= 0 || areaH <= 0 || !EnsureBehindTex(areaW, areaH)) return false;

        // Path 1: Shared DXGI GPU capture when Liquid Glass is active
        SharedCaptureInfo sc;
        if (g_glassActive.load() && GetSharedCaptureForMonitor(mon, sc) && sc.copied > 0) {
            RECT sv{};
            if (IntersectRect(&sv, &capRect, &sc.stripRect)) {
                try {
                    if (sharedOpenedHandle != sc.sharedHandle || !sharedOpenedTex ||
                        !sharedOpenedLock) {
                        sharedOpenedLock = nullptr;
                        sharedOpenedTex = nullptr;
                        sharedOpenedHandle = nullptr;
                        winrt::com_ptr<ID3D11Texture2D> opened;
                        winrt::check_hresult(d3d->OpenSharedResource(
                            sc.sharedHandle, __uuidof(ID3D11Texture2D), opened.put_void()));
                        auto lock = opened.as<IDXGIKeyedMutex>();
                        sharedOpenedTex = std::move(opened);
                        sharedOpenedLock = std::move(lock);
                        sharedOpenedHandle = sc.sharedHandle;
                    }
                    if (sharedOpenedLock->AcquireSync(0, 8) == S_OK) {
                        struct KeyRel {
                            IDXGIKeyedMutex* m;
                            ~KeyRel() { m->ReleaseSync(0); }
                        } kr{sharedOpenedLock.get()};
                        D3D11_BOX box{(UINT)(sv.left - sc.stripRect.left),
                                      (UINT)(sv.top - sc.stripRect.top), 0,
                                      (UINT)(sv.right - sc.stripRect.left),
                                      (UINT)(sv.bottom - sc.stripRect.top), 1};
                        ctx3d->CopySubresourceRegion(behindTex.get(), 0, sv.left - capRect.left,
                                                     sv.top - capRect.top, 0, sharedOpenedTex.get(),
                                                     0, &box);
                        outValid = sv;
                        OffsetRect(&outValid, -capRect.left, -capRect.top);
                        lastCaptureAround = capRect;
                        lastValidInBehind = outValid;
                        outOffset = {around.left - capRect.left, around.top - capRect.top};
                        hasBackdrop = true;
                        return true;
                    }
                } catch (...) {
                    sharedOpenedLock = nullptr;
                    sharedOpenedTex = nullptr;
                    sharedOpenedHandle = nullptr;
                }
            }
        }

        // Path 2: Fast sub-rect desktop BitBlt (normal Frosted Glass or DXGI fallback)
        ULONGLONG now = GetTickCount64();
        if (hasBackdrop &&
            around.left >= lastCaptureAround.left && around.top >= lastCaptureAround.top &&
            around.right <= lastCaptureAround.right && around.bottom <= lastCaptureAround.bottom &&
            (g_glassFrozen.load() || now < lastBitBltTick + 240)) {
            outValid = lastValidInBehind;
            outOffset = {around.left - lastCaptureAround.left, around.top - lastCaptureAround.top};
            return true;
        }

        int vw = outValid.right - outValid.left;
        int vh = outValid.bottom - outValid.top;
        if (vw <= 0 || vh <= 0) return false;

        HDC screenDc = GetDC(nullptr);
        if (!screenDc) return false;
        HDC memDc = CreateCompatibleDC(screenDc);
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), vw, -vh, 1, 32, BI_RGB};
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        bool ok = false;
        if (memDc && dib && bits) {
            HGDIOBJ old = SelectObject(memDc, dib);
            if (BitBlt(memDc, 0, 0, vw, vh, screenDc, outValid.left, outValid.top, SRCCOPY)) {
                UINT dx = (UINT)(outValid.left - capRect.left);
                UINT dy = (UINT)(outValid.top - capRect.top);
                D3D11_BOX dstBox{dx, dy, 0, dx + (UINT)vw, dy + (UINT)vh, 1};
                ctx3d->UpdateSubresource(behindTex.get(), 0, &dstBox, bits, (UINT)(vw * 4), 0);
                ok = true;
            }
            SelectObject(memDc, old);
        }
        if (dib) DeleteObject(dib);
        if (memDc) DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);

        if (ok) {
            lastBitBltTick = now;
            lastCaptureAround = capRect;
            OffsetRect(&outValid, -capRect.left, -capRect.top);
            lastValidInBehind = outValid;
            outOffset = {around.left - capRect.left, around.top - capRect.top};
            hasBackdrop = true;
        }
        return ok;
    }

    bool EnsureTargets(int W, int H) {
        if (!outTex || outSize.cx != W || outSize.cy != H) {
            outBmp = nullptr;
            outTex = nullptr;
            stagingTex = nullptr;
            D3D11_TEXTURE2D_DESC oDesc{};
            oDesc.Width = W;
            oDesc.Height = H;
            oDesc.MipLevels = oDesc.ArraySize = 1;
            oDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            oDesc.SampleDesc.Count = 1;
            oDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
            if (FAILED(d3d->CreateTexture2D(&oDesc, nullptr, outTex.put()))) return false;
            D2D1_BITMAP_PROPERTIES1 tProps{
                {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96, 96,
                D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, nullptr};
            if (FAILED(ctx2d->CreateBitmapFromDxgiSurface(outTex.as<IDXGISurface>().get(), &tProps,
                                                          outBmp.put()))) {
                outTex = nullptr;
                return false;
            }
            oDesc.BindFlags = 0;
            oDesc.Usage = D3D11_USAGE_STAGING;
            oDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(d3d->CreateTexture2D(&oDesc, nullptr, stagingTex.put()))) {
                outBmp = nullptr;
                outTex = nullptr;
                return false;
            }
            outSize = {W, H};
        }
        if (!shadowTex || shadowSize.cx != W || shadowSize.cy != H) {
            shadowBmp = nullptr;
            shadowTex = nullptr;
            D3D11_TEXTURE2D_DESC sDesc{};
            sDesc.Width = W;
            sDesc.Height = H;
            sDesc.MipLevels = sDesc.ArraySize = 1;
            sDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sDesc.SampleDesc.Count = 1;
            sDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            if (SUCCEEDED(d3d->CreateTexture2D(&sDesc, nullptr, shadowTex.put()))) {
                D2D1_BITMAP_PROPERTIES1 sProps{
                    {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96, 96,
                    D2D1_BITMAP_OPTIONS_TARGET, nullptr};
                if (SUCCEEDED(ctx2d->CreateBitmapFromDxgiSurface(
                        shadowTex.as<IDXGISurface>().get(), &sProps, shadowBmp.put()))) {
                    shadowSize = {W, H};
                } else {
                    shadowTex = nullptr;
                }
            }
        }
        return true;
    }

    bool EnsureCustomDWriteFont(int slotIdx, IDWriteFontCollection*& outColl,
                                std::wstring& outFamily) {
        outColl = nullptr;
        outFamily.clear();
        if (!dwrite || slotIdx < 0 || slotIdx >= 3) return false;
        std::wstring path = CustomFontFilePath(slotIdx);
        if (path.empty()) {
            dwCustomColl[slotIdx] = nullptr;
            dwCustomPath[slotIdx].clear();
            dwCustomName[slotIdx].clear();
            return false;
        }
        if (dwCustomPath[slotIdx] != path || !dwCustomColl[slotIdx]) {
            dwCustomColl[slotIdx] = nullptr;
            dwCustomPath[slotIdx].clear();
            dwCustomName[slotIdx].clear();
            if (!customFontLoader) {
                customFontLoader = new (std::nothrow) DockDWriteFontCollectionLoader();
                if (!customFontLoader ||
                    FAILED(dwrite->RegisterFontCollectionLoader(customFontLoader))) {
                    if (customFontLoader) {
                        customFontLoader->Release();
                        customFontLoader = nullptr;
                    }
                    return false;
                }
            }
            winrt::com_ptr<IDWriteFontCollection> coll;
            if (FAILED(dwrite->CreateCustomFontCollection(
                    customFontLoader, path.data(), (UINT32)(path.size() * sizeof(wchar_t)),
                    coll.put())) ||
                !coll || coll->GetFontFamilyCount() == 0) {
                return false;
            }
            std::wstring famName = CustomFontFamilyName(slotIdx);
            winrt::com_ptr<IDWriteFontFamily> fam;
            if (SUCCEEDED(coll->GetFontFamily(0, fam.put())) && fam) {
                winrt::com_ptr<IDWriteLocalizedStrings> names;
                if (SUCCEEDED(fam->GetFamilyNames(names.put())) && names &&
                    names->GetCount() > 0) {
                    UINT32 idx = 0;
                    BOOL exists = FALSE;
                    names->FindLocaleName(L"en-us", &idx, &exists);
                    if (!exists) idx = 0;
                    UINT32 len = 0;
                    if (SUCCEEDED(names->GetStringLength(idx, &len)) && len > 0 && len < 256) {
                        std::wstring buf(len + 1, L'\0');
                        if (SUCCEEDED(names->GetString(idx, buf.data(), len + 1))) {
                            buf.resize(len);
                            famName = std::move(buf);
                        }
                    }
                }
            }
            if (famName.empty()) return false;
            dwCustomPath[slotIdx] = path;
            dwCustomName[slotIdx] = famName;
            dwCustomColl[slotIdx] = coll;
        }
        outColl = dwCustomColl[slotIdx].get();
        outFamily = dwCustomName[slotIdx];
        return outColl != nullptr && !outFamily.empty();
    }

    winrt::com_ptr<IDWriteTextFormat> MakeFont(float px, DWRITE_FONT_WEIGHT weight,
                                               DWRITE_TEXT_ALIGNMENT align,
                                               std::wstring_view fontChoice = {}) {
        if (!dwrite) return nullptr;
        std::wstring_view choice =
            fontChoice.empty() ? std::wstring_view(g_settings.fontHud) : fontChoice;
        int qPx = std::max(4, (int)std::lround(px * 4.0f));
        float normPx = (float)qPx * 0.25f;
        uint64_t fGen = g_fontStoreGen.load(std::memory_order_relaxed);
        std::wstring key;
        key.reserve(choice.size() + 36);
        key.append(choice);
        key.push_back(L'|');
        key.append(std::to_wstring(qPx));
        key.push_back(L'|');
        key.append(std::to_wstring((int)weight));
        key.push_back(L'|');
        key.append(std::to_wstring((int)align));
        key.push_back(L'|');
        key.append(std::to_wstring(fGen));
        if (auto it = fontCache.find(key); it != fontCache.end()) {
            return it->second;
        }
        winrt::com_ptr<IDWriteTextFormat> fmt;

        int slotIdx = CustomFontSlotIndex(choice);
        if (slotIdx >= 0) {
            IDWriteFontCollection* coll = nullptr;
            std::wstring famName;
            if (EnsureCustomDWriteFont(slotIdx, coll, famName)) {
                dwrite->CreateTextFormat(famName.c_str(), coll, weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, normPx, L"", fmt.put());
            }
        }
        if (!fmt) {
            if (!sysFontColl) dwrite->GetSystemFontCollection(sysFontColl.put(), FALSE);
            std::vector<PCWSTR> cands =
                (choice == L"system" || slotIdx >= 0)
                    ? std::vector<PCWSTR>{L"Segoe UI Variable Display", L"Segoe UI Variable Text",
                                          L"Segoe UI"}
                    : BuiltinFontCandidates(choice);
            PCWSTR picked = L"Segoe UI";
            for (PCWSTR cand : cands) {
                if (sysFontColl) {
                    UINT32 idx = 0;
                    BOOL exists = FALSE;
                    if (SUCCEEDED(sysFontColl->FindFamilyName(cand, &idx, &exists)) && exists) {
                        picked = cand;
                        break;
                    }
                } else {
                    picked = cand;
                    break;
                }
            }
            HRESULT hr = dwrite->CreateTextFormat(picked, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, normPx, L"", fmt.put());
            if (FAILED(hr) || !fmt) {
                dwrite->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, normPx, L"", fmt.put());
            }
        }
        if (fmt) {
            fmt->SetTextAlignment(align);
            fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            if (fontCache.size() >= 48) fontCache.clear();
            fontCache.emplace(std::move(key), fmt);
        }
        return fmt;
    }

    float MeasureTextWidth(std::wstring const& txt, float px, DWRITE_FONT_WEIGHT weight,
                           std::wstring_view fontChoice = {}) {
        if (!dwrite || txt.empty()) return 0.0f;
        auto fmt = MakeFont(px, weight, DWRITE_TEXT_ALIGNMENT_LEADING, fontChoice);
        if (!fmt) return (float)txt.size() * px * 0.56f;
        winrt::com_ptr<IDWriteTextLayout> layout;
        if (SUCCEEDED(dwrite->CreateTextLayout(txt.c_str(), (UINT32)txt.size(), fmt.get(),
                                               2048.0f, px * 2.0f, layout.put())) &&
            layout) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(layout->GetMetrics(&tm)) && tm.widthIncludingTrailingWhitespace > 0.5f) {
                return tm.widthIncludingTrailingWhitespace;
            }
        }
        return (float)txt.size() * px * 0.56f;
    }

    // Smooth corner radius in pixels for roundness 0..100 (used by both border and Liquid Glass)
    float EffectiveRadiusPx(float w, float h, int roundness) {
        roundness = std::clamp(roundness, 0, 100);
        float side = std::min(w, h);
        if (roundness <= 0) return 0.0f;
        if (roundness >= 98) return side * 0.5f;
        float maxSq = side / (2.0f * kCornerReach);
        if (roundness <= 65) {
            return std::min(maxSq, (roundness / 46.0f) * kTileCorner * side);
        }
        float t = (roundness - 65.0f) / 33.0f;
        return maxSq + (side * 0.5f - maxSq) * t;
    }

    // Exact outer/border geometry matching Width, Height, and Roundness (0=sharp, 1..65=Apple Squircle, 66..100=Capsule)
    winrt::com_ptr<ID2D1Geometry> MakeOverlayGeometry(float x, float y, float w, float h,
                                                      int roundness) {
        roundness = std::clamp(roundness, 0, 100);
        if (roundness <= 0) {
            winrt::com_ptr<ID2D1RectangleGeometry> g;
            D2D1_RECT_F rc{x, y, x + w, y + h};
            winrt::check_hresult(d2dFactory->CreateRectangleGeometry(&rc, g.put()));
            return g;
        }
        float r = EffectiveRadiusPx(w, h, roundness);
        if (roundness <= 65) {
            float sr = SquircleRadius(w, h, r);
            return SquircleD2D(d2dFactory.get(), Squircle(x, y, w, h, sr, sr));
        }
        r = std::min(r, std::min(w, h) * 0.5f);
        winrt::com_ptr<ID2D1RoundedRectangleGeometry> g;
        D2D1_ROUNDED_RECT rr{{x, y, x + w, y + h}, r, r};
        winrt::check_hresult(d2dFactory->CreateRoundedRectangleGeometry(&rr, g.put()));
        return g;
    }

    winrt::com_ptr<ID2D1Geometry> MakeCapsuleGeometry(float x, float y, float w, float h, float r) {
        r = std::min(r, std::min(w, h) * 0.5f);
        winrt::com_ptr<ID2D1RoundedRectangleGeometry> g;
        D2D1_ROUNDED_RECT rr{{x, y, x + w, y + h}, r, r};
        winrt::check_hresult(d2dFactory->CreateRoundedRectangleGeometry(&rr, g.put()));
        return g;
    }

    winrt::com_ptr<ID2D1SolidColorBrush> MakeBrush(D2D1_COLOR_F col) {
        if (!ctx2d) return nullptr;
        auto q = [](float v) -> uint32_t { return (uint32_t)std::clamp((int)std::lround(v * 255.0f), 0, 255); };
        uint32_t key = (q(col.a) << 24) | (q(col.r) << 16) | (q(col.g) << 8) | q(col.b);
        if (auto it = solidBrushCache.find(key); it != solidBrushCache.end()) {
            return it->second;
        }
        winrt::com_ptr<ID2D1SolidColorBrush> br;
        if (SUCCEEDED(ctx2d->CreateSolidColorBrush(&col, nullptr, br.put())) && br) {
            if (solidBrushCache.size() >= 64) solidBrushCache.clear();
            solidBrushCache.emplace(key, br);
        }
        return br;
    }
};

// ---- Direct2D SF Symbols–Style Vector Glyphs ----

void DrawD2DArc(ID2D1Factory* factory, ID2D1DeviceContext* ctx, ID2D1Brush* brush,
                ID2D1StrokeStyle* stroke, float cx, float cy, float rad, float startDeg,
                float sweepDeg, float strokeW) {
    float a0 = startDeg * 0.0174532925f;
    float a1 = (startDeg + sweepDeg) * 0.0174532925f;
    D2D1_POINT_2F p0{cx + rad * std::cos(a0), cy + rad * std::sin(a0)};
    D2D1_POINT_2F p1{cx + rad * std::cos(a1), cy + rad * std::sin(a1)};
    winrt::com_ptr<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(path.put()))) return;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(sink.put()))) return;
    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    D2D1_ARC_SEGMENT arc{p1, {rad, rad}, 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                         std::fabs(sweepDeg) > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL};
    sink->AddArc(&arc);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    ctx->DrawGeometry(path.get(), brush, strokeW, stroke);
}

void DrawSpeakerD2D(HudRenderer& r, float cx, float cy, float sz, float level, bool muted,
                    D2D1_COLOR_F ink, D2D1_COLOR_F dimInk) {
    auto brInk = r.MakeBrush(ink);
    auto brDim = r.MakeBrush(dimInk);
    if (!brInk || !brDim) return;

    float s = sz;
    // Fixed horizontal anchor so speaker NEVER twitches sideways when muting/unmuting!
    float ox = cx - s * 0.14f;

    winrt::com_ptr<ID2D1PathGeometry> body;
    if (SUCCEEDED(r.d2dFactory->CreatePathGeometry(body.put()))) {
        winrt::com_ptr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(body->Open(sink.put()))) {
            float xL = ox - s * 0.28f;
            float xM = ox - s * 0.11f;
            float xR = ox + s * 0.11f;
            float yBody = s * 0.140f;
            float yCone = s * 0.325f;
            sink->BeginFigure({xL, cy - yBody}, D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine({xM, cy - yBody});
            sink->AddLine({xR, cy - yCone});
            sink->AddLine({xR, cy + yCone});
            sink->AddLine({xM, cy + yBody});
            sink->AddLine({xL, cy + yBody});
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            r.ctx2d->FillGeometry(body.get(), brInk.get());
            r.ctx2d->DrawGeometry(body.get(), brInk.get(), std::max(1.3f, s * 0.070f),
                                  r.roundStroke.get());
        }
    }

    float strokeW = std::max(1.45f, s * 0.088f);
    if (muted) {
        // Sleek Apple SF-style monochrome 'x' with clean breathing gap from speaker cone
        float xCx = ox + s * 0.43f;
        float half = s * 0.125f;
        r.ctx2d->DrawLine({xCx - half, cy - half}, {xCx + half, cy + half}, brInk.get(),
                          strokeW, r.roundStroke.get());
        r.ctx2d->DrawLine({xCx + half, cy - half}, {xCx - half, cy + half}, brInk.get(),
                          strokeW, r.roundStroke.get());
        return;
    }
    if (level <= 0.001f) return;

    int waves = (level > 0.66f) ? 3 : (level > 0.30f) ? 2 : 1;
    float arcOx = ox + s * 0.09f;
    for (int i = 0; i < 3; i++) {
        float rad = s * (0.205f + i * 0.138f);
        DrawD2DArc(r.d2dFactory.get(), r.ctx2d.get(), (i < waves) ? brInk.get() : brDim.get(),
                   r.roundStroke.get(), arcOx, cy, rad, -42.0f, 84.0f, strokeW);
    }
}

void DrawSunD2D(HudRenderer& r, float cx, float cy, float sz, float level, D2D1_COLOR_F ink) {
    auto brInk = r.MakeBrush(ink);
    if (!brInk) return;
    float coreR = sz * 0.21f;
    D2D1_ELLIPSE core{{cx, cy}, coreR, coreR};
    r.ctx2d->FillEllipse(&core, brInk.get());

    float rIn = sz * 0.315f;
    float rOut = sz * (0.415f + 0.055f * level);
    float rot = level * 0.785398f;
    float rayW = std::max(1.5f, sz * 0.092f);
    for (int i = 0; i < 8; i++) {
        float a = rot + i * 0.78539816f;
        float ca = std::cos(a), sa = std::sin(a);
        r.ctx2d->DrawLine({cx + ca * rIn, cy + sa * rIn}, {cx + ca * rOut, cy + sa * rOut},
                          brInk.get(), rayW, r.roundStroke.get());
    }
}

void DrawMicD2D(HudRenderer& r, float cx, float cy, float sz, bool muted, D2D1_COLOR_F ink) {
    auto brInk = r.MakeBrush(ink);
    if (!brInk) return;
    float cw = sz * 0.26f, ch = sz * 0.44f;
    D2D1_ROUNDED_RECT cap{{cx - cw * 0.5f, cy - ch * 0.62f, cx + cw * 0.5f, cy + ch * 0.38f},
                          cw * 0.5f, cw * 0.5f};
    r.ctx2d->FillRoundedRectangle(&cap, brInk.get());

    float stW = std::max(1.45f, sz * 0.085f);
    float arcR = sz * 0.25f;
    DrawD2DArc(r.d2dFactory.get(), r.ctx2d.get(), brInk.get(), r.roundStroke.get(), cx,
               cy + sz * 0.02f, arcR, 0.0f, 180.0f, stW);
    r.ctx2d->DrawLine({cx, cy + sz * 0.02f + arcR}, {cx, cy + sz * 0.43f}, brInk.get(), stW,
                      r.roundStroke.get());
    r.ctx2d->DrawLine({cx - sz * 0.15f, cy + sz * 0.43f}, {cx + sz * 0.15f, cy + sz * 0.43f},
                      brInk.get(), stW, r.roundStroke.get());

    if (muted) {
        if (auto brSlash = r.MakeBrush(D2DCol(240, 255, 69, 58))) {
            r.ctx2d->DrawLine({cx - sz * 0.36f, cy - sz * 0.36f},
                              {cx + sz * 0.36f, cy + sz * 0.36f}, brSlash.get(),
                              std::max(1.8f, sz * 0.105f), r.roundStroke.get());
        }
    }
}

void DrawLockD2D(HudRenderer& r, float cx, float cy, float sz, bool caps, bool on,
                 D2D1_COLOR_F ink) {
    auto brInk = r.MakeBrush(ink);
    if (!brInk) return;
    float bw = sz * 0.78f, bh = sz * 0.78f;
    D2D1_ROUNDED_RECT box{{cx - bw * 0.5f, cy - bh * 0.5f, cx + bw * 0.5f, cy + bh * 0.5f},
                          sz * 0.18f, sz * 0.18f};
    if (on) {
        D2D1_COLOR_F tint = ink;
        tint.a *= 0.20f;
        if (auto brTint = r.MakeBrush(tint)) r.ctx2d->FillRoundedRectangle(&box, brTint.get());
    }
    r.ctx2d->DrawRoundedRectangle(&box, brInk.get(), std::max(1.3f, sz * 0.08f));

    float stW = std::max(1.4f, sz * 0.088f);
    if (caps) {
        r.ctx2d->DrawLine({cx - sz * 0.17f, cy + sz * 0.01f}, {cx, cy - sz * 0.21f}, brInk.get(),
                          stW, r.roundStroke.get());
        r.ctx2d->DrawLine({cx, cy - sz * 0.21f}, {cx + sz * 0.17f, cy + sz * 0.01f}, brInk.get(),
                          stW, r.roundStroke.get());
        r.ctx2d->DrawLine({cx, cy - sz * 0.17f}, {cx, cy + sz * 0.12f}, brInk.get(), stW,
                          r.roundStroke.get());
        r.ctx2d->DrawLine({cx - sz * 0.15f, cy + sz * 0.24f}, {cx + sz * 0.15f, cy + sz * 0.24f},
                          brInk.get(), stW, r.roundStroke.get());
    } else {
        float d = sz * 0.10f, l = sz * 0.19f;
        r.ctx2d->DrawLine({cx - d, cy - l}, {cx - d, cy + l}, brInk.get(), stW, r.roundStroke.get());
        r.ctx2d->DrawLine({cx + d, cy - l}, {cx + d, cy + l}, brInk.get(), stW, r.roundStroke.get());
        r.ctx2d->DrawLine({cx - l, cy - d}, {cx + l, cy - d}, brInk.get(), stW, r.roundStroke.get());
        r.ctx2d->DrawLine({cx - l, cy + d}, {cx + l, cy + d}, brInk.get(), stW, r.roundStroke.get());
    }
}

void DrawDesktopD2D(HudRenderer& r, float cx, float cy, float sz, D2D1_COLOR_F ink,
                    D2D1_COLOR_F dimInk) {
    auto brInk = r.MakeBrush(ink);
    auto brDim = r.MakeBrush(dimInk);
    if (!brInk || !brDim) return;
    float w = sz * 0.86f, h = sz * 0.60f;
    float x = cx - w * 0.5f, y = cy - h * 0.54f;
    float stW = std::max(1.4f, sz * 0.085f);
    D2D1_ROUNDED_RECT mon{{x, y, x + w, y + h}, sz * 0.12f, sz * 0.12f};
    r.ctx2d->DrawRoundedRectangle(&mon, brInk.get(), stW);
    D2D1_ROUNDED_RECT mini{{x + w * 0.17f, y + h * 0.21f, x + w * 0.60f, y + h * 0.68f},
                           sz * 0.06f, sz * 0.06f};
    r.ctx2d->FillRoundedRectangle(&mini, brDim.get());
    r.ctx2d->DrawLine({cx, y + h}, {cx, y + h + sz * 0.15f}, brInk.get(), stW, r.roundStroke.get());
    r.ctx2d->DrawLine({cx - sz * 0.19f, y + h + sz * 0.15f},
                      {cx + sz * 0.19f, y + h + sz * 0.15f}, brInk.get(), stW, r.roundStroke.get());
}

// ---- Runtime Overlay state (lives solely on MacHud's thread) ----

struct HudState {
    HWND hwnd = nullptr;
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    winrt::com_ptr<IAudioEndpointVolume> renderVol;
    winrt::com_ptr<IAudioEndpointVolume> captureVol;
    EndpointVolCb* renderCb = nullptr;
    EndpointVolCb* captureCb = nullptr;
    DeviceNotifCb* devCb = nullptr;

    HANDLE hLcd = INVALID_HANDLE_VALUE;
    bool lcdChecked = false;
    bool lcdAvailable = false;
    int lastBrightness = -1;

    HMODULE dxva2Mod = nullptr;
    GetNumPhysMon_t pGetNumPhysMon = nullptr;
    GetPhysMons_t pGetPhysMons = nullptr;
    DestroyPhysMons_t pDestroyPhysMons = nullptr;
    GetMonBright_t pGetMonBright = nullptr;
    SetMonBright_t pSetMonBright = nullptr;

    bool lastCaps = false;
    bool lastNum = false;
    bool keysInitialized = false;

    GUID lastDesktopGuid{};
    bool desktopInitialized = false;
    int desktopIndex = 1;
    int desktopCount = 1;
    std::wstring desktopName;

    HWINEVENTHOOK osdShowHook = nullptr;
    HWINEVENTHOOK osdUncloakHook = nullptr;
    HHOOK mouseWheelHook = nullptr;
    ULONGLONG suppressOsdUntil = 0;

    HudKind kind = HudKind::Volume;
    float targetVal = 0.5f;
    float displayVal = 0.5f;
    bool flagOn = false;
    bool visible = false;
    bool showing = false;
    float opacity = 0.0f;
    float popScale = 0.90f;
    float popVel = 0.0f;
    float popScaleX = 1.0f;
    float popScaleY = 1.0f;
    float popVelX = 0.0f;
    float popVelY = 0.0f;
    float slideT = 0.0f;
    float slideVel = 0.0f;
    float valuePulse = 0.0f;
    float valuePulseVel = 0.0f;
    float dialSpinDeg = 0.0f;
    float dialSpinVel = 0.0f;
    float dialArcReveal = 1.0f;
    float dialArcRevealVel = 0.0f;
    float edgeBounce = 0.0f;
    float edgeBounceVel = 0.0f;
    float curPillW = 0.0f;
    float curPillH = 0.0f;
    ULONGLONG hideAtTick = 0;
    ULONGLONG lastOsdSweepTick = 0;
    ULONGLONG lastBrightPollTick = 0;
    ULONGLONG lastRenderTick = 0;
    ULONGLONG hiddenSinceTick = 0;
    UINT watchIntervalMs = 80;
    bool fadeCacheValid = false;
    uint64_t fadeCacheKey = 0;
    int fadeCacheW = 0, fadeCacheH = 0;
    bool animTimerRunning = false;
    UINT animTimerMs = 0;
    bool needsRender = true;
    std::chrono::steady_clock::time_point lastAnimTick{};

    bool hovered = false;
    bool draggingSlider = false;
    bool sliderVertical = false;
    bool isDialSlider = false;
    float dialCx = 0.0f, dialCy = 0.0f;
    float dialHitR = 0.0f;
    float dialNumCx = 0.0f, dialNumCy = 0.0f, dialMuteR = 0.0f;
    float dialStartDeg = 78.0f, dialEndDeg = -78.0f;
    ULONGLONG lastExternalDragTick = 0;
    bool hoverIcon = false;
    bool hoverSlider = false;
    float hoverExpand = 0.0f;
    RECT iconRect{};
    RECT sliderRect{};
    RECT pillRect{};
    int winX = 0, winY = 0, winW = 0, winH = 0;
    float dpiScale = 1.0f;
    bool captureExcluded = false;

    HudRenderer gpu;
};

HudState* g_hudState = nullptr;

void UnbindAudio(HudState& st) {
    if (st.renderVol && st.renderCb) st.renderVol->UnregisterControlChangeNotify(st.renderCb);
    if (st.captureVol && st.captureCb) st.captureVol->UnregisterControlChangeNotify(st.captureCb);
    st.renderVol = nullptr;
    st.captureVol = nullptr;
    if (st.renderCb) {
        st.renderCb->Release();
        st.renderCb = nullptr;
    }
    if (st.captureCb) {
        st.captureCb->Release();
        st.captureCb = nullptr;
    }
}

void BindAudioEndpoints(HudState& st) {
    UnbindAudio(st);
    if (!st.enumerator) return;

    winrt::com_ptr<IMMDevice> dev;
    if (SUCCEEDED(st.enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, dev.put())) && dev) {
        if (SUCCEEDED(dev->Activate(kIID_IAudioEndpointVolume, CLSCTX_ALL, nullptr,
                                    st.renderVol.put_void())) &&
            st.renderVol) {
            st.renderCb = new EndpointVolCb(kMsgAudioChanged);
            st.renderVol->RegisterControlChangeNotify(st.renderCb);
        }
    }
    dev = nullptr;
    if (SUCCEEDED(st.enumerator->GetDefaultAudioEndpoint(eCapture, eMultimedia, dev.put())) &&
        dev) {
        if (SUCCEEDED(dev->Activate(kIID_IAudioEndpointVolume, CLSCTX_ALL, nullptr,
                                    st.captureVol.put_void())) &&
            st.captureVol) {
            st.captureCb = new EndpointVolCb(kMsgMicChanged);
            st.captureVol->RegisterControlChangeNotify(st.captureCb);
        }
    }
}

void InitAudio(HudState& st) {
    if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                   kIID_IMMDeviceEnumerator, st.enumerator.put_void())) &&
        st.enumerator) {
        st.devCb = new DeviceNotifCb();
        st.enumerator->RegisterEndpointNotificationCallback(st.devCb);
        BindAudioEndpoints(st);
    }
}

void ShutdownAudio(HudState& st) {
    UnbindAudio(st);
    if (st.enumerator && st.devCb) st.enumerator->UnregisterEndpointNotificationCallback(st.devCb);
    if (st.devCb) {
        st.devCb->Release();
        st.devCb = nullptr;
    }
    st.enumerator = nullptr;
}

bool ReadLcdBrightness(HudState& st, int& outPct) {
    if (!st.lcdChecked) {
        st.lcdChecked = true;
        st.hLcd = CreateFileW(L"\\\\.\\LCD", GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                              nullptr);
        if (st.hLcd == INVALID_HANDLE_VALUE) {
            st.hLcd = CreateFileW(L"\\\\.\\LCD", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, 0, nullptr);
        }
        st.lcdAvailable = (st.hLcd != INVALID_HANDLE_VALUE);
    }
    if (!st.lcdAvailable || st.hLcd == INVALID_HANDLE_VALUE) return false;
    DisplayBrightnessInfo info{};
    DWORD ret = 0;
    if (!DeviceIoControl(st.hLcd, kIoctlQueryDisplayBrightness, nullptr, 0, &info, sizeof(info),
                         &ret, nullptr)) {
        return false;
    }
    int val = 0;
    if (info.ucDisplayPolicy == 1) {
        val = (int)info.ucACBrightness;
    } else if (info.ucDisplayPolicy == 2) {
        val = (int)info.ucDCBrightness;
    } else {
        static ULONGLONG s_lastAcTick = 0;
        static bool s_cachedOnAc = true;
        ULONGLONG nowAc = GetTickCount64();
        if (s_lastAcTick == 0 || (nowAc - s_lastAcTick) >= 2000ULL) {
            SYSTEM_POWER_STATUS sps{};
            s_cachedOnAc = !GetSystemPowerStatus(&sps) || sps.ACLineStatus != 0;
            s_lastAcTick = nowAc;
        }
        val = s_cachedOnAc ? (int)info.ucACBrightness : (int)info.ucDCBrightness;
    }
    outPct = std::clamp(val, 0, 100);
    return true;
}

bool WriteBrightness(HudState& st, int pct) {
    pct = std::clamp(pct, 0, 100);
    if (st.lcdAvailable && st.hLcd != INVALID_HANDLE_VALUE) {
        DisplayBrightnessInfo info{3, (UCHAR)pct, (UCHAR)pct};
        DWORD ret = 0;
        if (DeviceIoControl(st.hLcd, kIoctlSetDisplayBrightness, &info, sizeof(info), nullptr, 0,
                            &ret, nullptr)) {
            st.lastBrightness = pct;
            return true;
        }
    }
    if (!st.dxva2Mod) {
        st.dxva2Mod = LoadLibraryExW(L"dxva2.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (st.dxva2Mod) {
            st.pGetNumPhysMon = (GetNumPhysMon_t)GetProcAddress(
                st.dxva2Mod, "GetNumberOfPhysicalMonitorsFromHMONITOR");
            st.pGetPhysMons = (GetPhysMons_t)GetProcAddress(
                st.dxva2Mod, "GetPhysicalMonitorsFromHMONITOR");
            st.pDestroyPhysMons =
                (DestroyPhysMons_t)GetProcAddress(st.dxva2Mod, "DestroyPhysicalMonitors");
            st.pGetMonBright =
                (GetMonBright_t)GetProcAddress(st.dxva2Mod, "GetMonitorBrightness");
            st.pSetMonBright =
                (SetMonBright_t)GetProcAddress(st.dxva2Mod, "SetMonitorBrightness");
        }
    }
    if (!st.pGetNumPhysMon || !st.pGetPhysMons || !st.pDestroyPhysMons || !st.pSetMonBright) {
        return false;
    }
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    DWORD count = 0;
    if (!st.pGetNumPhysMon(mon, &count) || count == 0) return false;
    std::vector<PhysicalMonitorItem> items(count);
    if (!st.pGetPhysMons(mon, count, items.data())) return false;
    bool ok = false;
    for (DWORD i = 0; i < count; i++) {
        DWORD minB = 0, curB = 0, maxB = 100;
        if (st.pGetMonBright && st.pGetMonBright(items[i].hPhysicalMonitor, &minB, &curB, &maxB) &&
            maxB > minB) {
            DWORD val = minB + (DWORD)std::lround((maxB - minB) * (pct / 100.0));
            if (st.pSetMonBright(items[i].hPhysicalMonitor, val)) ok = true;
        } else if (st.pSetMonBright(items[i].hPhysicalMonitor, (DWORD)pct)) {
            ok = true;
        }
    }
    st.pDestroyPhysMons(count, items.data());
    if (ok) st.lastBrightness = pct;
    return ok;
}

bool ReadCurrentVirtualDesktopGuid(GUID& outGuid) {
    constexpr PCWSTR kVdKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";
    GUID cur{};
    DWORD sz = sizeof(cur);
    if (RegGetValueW(HKEY_CURRENT_USER, kVdKey, L"CurrentVirtualDesktop", RRF_RT_REG_BINARY,
                     nullptr, &cur, &sz) != ERROR_SUCCESS ||
        sz != sizeof(GUID)) {
        return false;
    }
    outGuid = cur;
    return true;
}

bool ReadCurrentVirtualDesktop(GUID& outGuid, int& outIndex, int& outCount, std::wstring& outName) {
    constexpr PCWSTR kVdKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";
    GUID cur{};
    DWORD sz = sizeof(cur);
    if (RegGetValueW(HKEY_CURRENT_USER, kVdKey, L"CurrentVirtualDesktop", RRF_RT_REG_BINARY,
                     nullptr, &cur, &sz) != ERROR_SUCCESS ||
        sz != sizeof(GUID)) {
        return false;
    }
    outGuid = cur;
    outIndex = 1;
    outCount = 1;

    DWORD idsSz = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kVdKey, L"VirtualDesktopIDs", RRF_RT_REG_BINARY, nullptr,
                     nullptr, &idsSz) == ERROR_SUCCESS &&
        idsSz >= sizeof(GUID) && (idsSz % sizeof(GUID)) == 0 && idsSz <= 64 * sizeof(GUID)) {
        std::vector<GUID> ids(idsSz / sizeof(GUID));
        if (RegGetValueW(HKEY_CURRENT_USER, kVdKey, L"VirtualDesktopIDs", RRF_RT_REG_BINARY,
                         nullptr, ids.data(), &idsSz) == ERROR_SUCCESS) {
            outCount = (int)ids.size();
            for (size_t i = 0; i < ids.size(); i++) {
                if (memcmp(&ids[i], &cur, sizeof(GUID)) == 0) {
                    outIndex = (int)i + 1;
                    break;
                }
            }
        }
    }

    outName.clear();
    std::wstring gStr = FormatGuidBraced(cur);
    if (!gStr.empty()) {
        std::wstring sub = std::wstring(kVdKey) + L"\\Desktops\\" + gStr;
        WCHAR nameBuf[128]{};
        DWORD nameSz = sizeof(nameBuf);
        if (RegGetValueW(HKEY_CURRENT_USER, sub.c_str(), L"Name", RRF_RT_REG_SZ, nullptr, nameBuf,
                         &nameSz) == ERROR_SUCCESS &&
            nameBuf[0] != L'\0') {
            outName = nameBuf;
        }
    }
    if (outName.empty()) outName = L"Desktop " + std::to_wstring(outIndex);
    return true;
}

// ---- Precision Touchpad HID Raw Input + Mouse Wheel Accumulator + WH_MOUSE_LL Hook ----

std::mutex g_wheelAccumMutex;
int g_wheelAccum = 0;
ULONGLONG g_wheelLastTick = 0;
std::atomic<ULONGLONG> g_lastDirectWheelTick = 0;

void PostDockVolumeSteps(int steps) {
    if (steps == 0 || g_unloading || !g_settings.hudDockScrollVolume) return;
    float step = (g_settings.hudScrollStep / 100.0f) * (float)steps;
    if (HWND w = g_hudHwnd.load(); w && IsWindow(w)) {
        PostMessageW(w, kMsgAdjustVolume, (WPARAM)(intptr_t)std::lround(step * 1000.0f), 0);
    }
}

void AccumulateDockWheel(int delta, bool horizontal) {
    if (delta == 0 || g_unloading || !g_settings.hudDockScrollVolume) return;
    (void)horizontal;  // vertical up (>0) and horizontal right (>0) both raise volume
    ULONGLONG now = GetTickCount64();
    g_lastDirectWheelTick.store(now, std::memory_order_relaxed);
    int steps = 0;
    {
        std::lock_guard lock(g_wheelAccumMutex);
        if (now - g_wheelLastTick > 350 ||
            (g_wheelAccum != 0 && ((g_wheelAccum > 0) != (delta > 0)))) {
            g_wheelAccum = 0;
        }
        g_wheelLastTick = now;
        g_wheelAccum += delta;
        // 120 = 1 classic mouse notch; 32 = smooth Precision Touchpad 2-finger step
        int threshold = (std::abs(delta) >= 100) ? 120 : 32;
        while (std::abs(g_wheelAccum) >= threshold) {
            int sgn = (g_wheelAccum > 0) ? 1 : -1;
            steps += sgn;
            g_wheelAccum -= sgn * threshold;
        }
    }
    if (steps != 0) PostDockVolumeSteps(steps);
}

LRESULT CALLBACK DockWheelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && (wParam == WM_RBUTTONDOWN || wParam == WM_RBUTTONUP)) {
        g_lastRightClickTick.store(GetTickCount64(), std::memory_order_relaxed);
        if (!g_unloading && lParam) {
            auto* ms = (MSLLHOOKSTRUCT const*)lParam;
            if (PointInSystemTrayOrOverflow(ms->pt)) {
                // Allow tray apps (LocalSend/Flutter, Electron, Qt) right-clicked inside System Tray
                // or Windows ^ overflow to take foreground so their TrackPopupMenu dismisses on outside click!
                AllowSetForegroundWindow(ASFW_ANY);
            }
        }
    }
    if (nCode == HC_ACTION && (wParam == WM_MOUSEWHEEL || wParam == WM_MOUSEHWHEEL) && !g_unloading) {
        auto* ms = (MSLLHOOKSTRUCT const*)lParam;
        if (ms) {
            short delta = (short)HIWORD(ms->mouseData);
            if (delta != 0 && wParam == WM_MOUSEWHEEL) {
                if (DockStackPopup::ContainsScreenPoint(ms->pt)) {
                    g_lastDirectWheelTick.store(GetTickCount64(), std::memory_order_relaxed);
                    DockStackPopup::PostScrollDelta((int)std::lround(-(double)delta * 74.0 / 120.0));
                    return 1;
                }
                if (MacSpotlight::ContainsScreenPoint(ms->pt)) {
                    g_lastDirectWheelTick.store(GetTickCount64(), std::memory_order_relaxed);
                    MacSpotlight::PostScrollDelta((int)std::lround(-(double)delta * 76.0 / 120.0));
                    return 1;
                }
            } else if (delta != 0 && wParam == WM_MOUSEHWHEEL && MacSpotlight::ContainsScreenPoint(ms->pt)) {
                g_lastDirectWheelTick.store(GetTickCount64(), std::memory_order_relaxed);
                MacSpotlight::PostHScrollDelta((int)std::lround((double)delta * 76.0 / 120.0));
                return 1;
            }
            if (g_settings.hudDockScrollVolume && !MacSpotlight::ContainsScreenPoint(ms->pt) &&
                !DockStackPopup::ContainsScreenPoint(ms->pt) && PointInDockRects(ms->pt) && delta != 0) {
                AccumulateDockWheel(delta, wParam == WM_MOUSEHWHEEL);
                return 1;  // swallow wheel so background window behind dock doesn't scroll
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

// Minimal Windows HIDP structs matching hidpi.h on x86-64 (loaded dynamically from hid.dll
// so zero extra compiler/linker flags are required).
constexpr LONG kHidpStatusSuccess = 0x00110000L;

struct HidpCaps {
    USHORT Usage;
    USHORT UsagePage;
    USHORT InputReportByteLength;
    USHORT OutputReportByteLength;
    USHORT FeatureReportByteLength;
    USHORT Reserved[17];
    USHORT NumberLinkCollectionNodes;
    USHORT NumberInputButtonCaps;
    USHORT NumberInputValueCaps;
    USHORT NumberInputDataIndices;
    USHORT NumberOutputButtonCaps;
    USHORT NumberOutputValueCaps;
    USHORT NumberOutputDataIndices;
    USHORT NumberFeatureButtonCaps;
    USHORT NumberFeatureValueCaps;
    USHORT NumberFeatureDataIndices;
};

struct HidpValueCaps {
    USHORT UsagePage;
    UCHAR ReportID;
    BOOLEAN IsAlias;
    USHORT BitField;
    USHORT LinkCollection;
    USHORT LinkUsage;
    USHORT LinkUsagePage;
    BOOLEAN IsRange;
    BOOLEAN IsStringRange;
    BOOLEAN IsDesignatorRange;
    BOOLEAN IsAbsolute;
    BOOLEAN HasNull;
    UCHAR Reserved;
    USHORT BitSize;
    USHORT ReportCount;
    USHORT Reserved2[5];
    ULONG UnitsExp;
    ULONG Units;
    LONG LogicalMin, LogicalMax;
    LONG PhysicalMin, PhysicalMax;
    union {
        struct {
            USHORT UsageMin, UsageMax;
            USHORT StringMin, StringMax;
            USHORT DesignatorMin, DesignatorMax;
            USHORT DataIndexMin, DataIndexMax;
        } Range;
        struct {
            USHORT Usage, Reserved1;
            USHORT StringIndex, Reserved2;
            USHORT DesignatorIndex, Reserved3;
            USHORT DataIndex, Reserved4;
        } NotRange;
    };
};

using HidP_GetCaps_t = LONG(WINAPI*)(void*, HidpCaps*);
using HidP_GetValueCaps_t = LONG(WINAPI*)(int, HidpValueCaps*, USHORT*, void*);
using HidP_GetUsageValue_t = LONG(WINAPI*)(int, USHORT, USHORT, USHORT, ULONG*, void*, char*, ULONG);
using HidP_GetUsages_t = LONG(WINAPI*)(int, USHORT, USHORT, USHORT*, ULONG*, void*, char*, ULONG);

struct HidApi {
    HMODULE mod = nullptr;
    HidP_GetCaps_t GetCaps = nullptr;
    HidP_GetValueCaps_t GetValueCaps = nullptr;
    HidP_GetUsageValue_t GetUsageValue = nullptr;
    HidP_GetUsages_t GetUsages = nullptr;
    bool tried = false;

    bool Ensure() {
        if (tried) return GetCaps && GetValueCaps && GetUsageValue && GetUsages;
        tried = true;
        mod = LoadLibraryExW(L"hid.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!mod) return false;
        GetCaps = (HidP_GetCaps_t)GetProcAddress(mod, "HidP_GetCaps");
        GetValueCaps = (HidP_GetValueCaps_t)GetProcAddress(mod, "HidP_GetValueCaps");
        GetUsageValue = (HidP_GetUsageValue_t)GetProcAddress(mod, "HidP_GetUsageValue");
        GetUsages = (HidP_GetUsages_t)GetProcAddress(mod, "HidP_GetUsages");
        return GetCaps && GetValueCaps && GetUsageValue && GetUsages;
    }
};

struct TouchpadContactCap {
    USHORT link = 0;
    LONG xMin = 0, xMax = 1;
    LONG yMin = 0, yMax = 1;
};

struct TouchpadDeviceCache {
    HANDLE device = nullptr;
    std::vector<BYTE> preparsed;
    USHORT countLink = 0;
    bool hasCount = false;
    std::vector<TouchpadContactCap> contacts;
};

struct DockTouchpadTracker {
    HidApi hid;
    std::vector<TouchpadDeviceCache> devices;
    std::vector<BYTE> rawBuf;
    bool registered = false;
    bool inTwoFinger = false;
    float prevCx = 0.0f, prevCy = 0.0f;
    float accum = 0.0f;
    ULONGLONG lastPacketTick = 0;
};

[[clang::no_destroy]] DockTouchpadTracker g_tpTracker;

TouchpadDeviceCache const* GetTouchpadCache(HANDLE hDev) {
    for (auto const& d : g_tpTracker.devices) {
        if (d.device == hDev) return d.contacts.empty() ? nullptr : &d;
    }
    if (!g_tpTracker.hid.Ensure()) return nullptr;
    UINT ppSize = 0;
    if (GetRawInputDeviceInfoW(hDev, RIDI_PREPARSEDDATA, nullptr, &ppSize) != 0 || ppSize == 0 ||
        ppSize > 65536) {
        return nullptr;
    }
    TouchpadDeviceCache cache;
    cache.device = hDev;
    cache.preparsed.resize(ppSize);
    if (GetRawInputDeviceInfoW(hDev, RIDI_PREPARSEDDATA, cache.preparsed.data(), &ppSize) ==
        (UINT)-1) {
        return nullptr;
    }
    HidpCaps caps{};
    if (g_tpTracker.hid.GetCaps(cache.preparsed.data(), &caps) != kHidpStatusSuccess) return nullptr;
    if (caps.UsagePage != 0x0D || caps.Usage != 0x05) {
        // Not a Precision Touchpad; cache empty so we skip future lookups quickly.
        g_tpTracker.devices.push_back(std::move(cache));
        return nullptr;
    }
    USHORT numVal = caps.NumberInputValueCaps;
    std::vector<HidpValueCaps> vcaps(numVal);
    if (numVal > 0 &&
        g_tpTracker.hid.GetValueCaps(0 /* HidP_Input */, vcaps.data(), &numVal,
                                     cache.preparsed.data()) == kHidpStatusSuccess) {
        std::unordered_map<USHORT, TouchpadContactCap> byLink;
        for (USHORT i = 0; i < numVal; i++) {
            auto const& vc = vcaps[i];
            if (vc.IsRange) continue;
            USHORT u = vc.NotRange.Usage;
            if (vc.UsagePage == 0x0D && u == 0x54) {
                cache.countLink = vc.LinkCollection;
                cache.hasCount = true;
            } else if (vc.UsagePage == 0x01 && (u == 0x30 || u == 0x31) && vc.LinkCollection != 0) {
                auto& cc = byLink[vc.LinkCollection];
                cc.link = vc.LinkCollection;
                LONG lo = vc.LogicalMin;
                LONG hi = (vc.LogicalMax > vc.LogicalMin) ? vc.LogicalMax : (vc.LogicalMin + 1);
                if (u == 0x30) {
                    cc.xMin = lo;
                    cc.xMax = hi;
                } else {
                    cc.yMin = lo;
                    cc.yMax = hi;
                }
            }
        }
        for (auto& [lk, cc] : byLink) {
            if (cc.xMax > cc.xMin && cc.yMax > cc.yMin) cache.contacts.push_back(cc);
        }
        std::sort(cache.contacts.begin(), cache.contacts.end(),
                  [](auto const& a, auto const& b) { return a.link < b.link; });
    }
    g_tpTracker.devices.push_back(std::move(cache));
    auto const& stored = g_tpTracker.devices.back();
    return stored.contacts.empty() ? nullptr : &stored;
}

void HandleDockRawInput(LPARAM lParam) {
    if (g_unloading) return;
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    bool overStack = DockStackPopup::ContainsScreenPoint(pt);
    bool overSpot = !overStack && MacSpotlight::ContainsScreenPoint(pt);
    bool overDock = !overStack && !overSpot && g_settings.hudDockScrollVolume && PointInDockRects(pt);
    if (!overStack && !overSpot && !overDock) {
        g_tpTracker.inTwoFinger = false;
        g_tpTracker.accum = 0.0f;
        return;
    }
    UINT sz = 0;
    if (GetRawInputData((HRAWINPUT)lParam, RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER)) != 0 ||
        sz == 0 || sz > 65536) {
        return;
    }
    g_tpTracker.rawBuf.resize(sz);
    if (GetRawInputData((HRAWINPUT)lParam, RID_INPUT, g_tpTracker.rawBuf.data(), &sz,
                        sizeof(RAWINPUTHEADER)) != sz) {
        return;
    }
    auto const* raw = (RAWINPUT const*)g_tpTracker.rawBuf.data();

    if (raw->header.dwType == RIM_TYPEMOUSE) {
        USHORT flags = raw->data.mouse.usButtonFlags;
        bool isV = (flags & RI_MOUSE_WHEEL) != 0;
        bool isH = (flags & RI_MOUSE_HWHEEL) != 0;
        if (!isV && !isH) return;
        // Skip if WH_MOUSE_LL or WH_GETMESSAGE already handled this exact wheel packet.
        ULONGLONG now = GetTickCount64();
        if (now - g_lastDirectWheelTick.load(std::memory_order_relaxed) < 45) return;
        short delta = (short)raw->data.mouse.usButtonData;
        if (delta == 0) return;
        if (isV && overStack) {
            DockStackPopup::PostScrollDelta((int)std::lround(-(double)delta * 74.0 / 120.0));
        } else if (isV && overSpot) {
            MacSpotlight::PostScrollDelta((int)std::lround(-(double)delta * 76.0 / 120.0));
        } else if (isH && overSpot) {
            MacSpotlight::PostHScrollDelta((int)std::lround((double)delta * 76.0 / 120.0));
        } else if (overDock) {
            AccumulateDockWheel(delta, isH);
        }
        return;
    }

    if (raw->header.dwType != RIM_TYPEHID) return;

    auto const* dev = GetTouchpadCache(raw->header.hDevice);
    if (!dev || raw->data.hid.dwSizeHid == 0 || raw->data.hid.dwCount == 0) return;

    ULONGLONG now = GetTickCount64();
    if (now - g_tpTracker.lastPacketTick > 220) {
        g_tpTracker.inTwoFinger = false;
        g_tpTracker.accum = 0.0f;
    }
    g_tpTracker.lastPacketTick = now;

    // If Windows is already delivering WM_MOUSEWHEEL / WM_POINTERWHEEL for this touchpad,
    // stay quiet for 380ms so HID packets never wake up mid-pause and fight Precision Touchpad scroll!
    if (now - g_lastDirectWheelTick.load(std::memory_order_relaxed) < 380) {
        g_tpTracker.inTwoFinger = false;
        g_tpTracker.accum = 0.0f;
        return;
    }

    char* report = (char*)raw->data.hid.bRawData;
    ULONG repLen = raw->data.hid.dwSizeHid;
    void* pp = const_cast<BYTE*>(dev->preparsed.data());

    ULONG reportedCount = 0;
    bool haveReportedCount = false;
    if (dev->hasCount &&
        g_tpTracker.hid.GetUsageValue(0, 0x0D, dev->countLink, 0x54, &reportedCount, pp, report,
                                      repLen) == kHidpStatusSuccess) {
        haveReportedCount = true;
    }

    float sumX = 0.0f, sumY = 0.0f;
    int active = 0;
    for (auto const& cc : dev->contacts) {
        USHORT usages[16]{};
        ULONG uLen = 16;
        bool tipDown = false;
        if (g_tpTracker.hid.GetUsages(0, 0x0D, cc.link, usages, &uLen, pp, report, repLen) ==
            kHidpStatusSuccess) {
            for (ULONG j = 0; j < uLen; j++) {
                if (usages[j] == 0x42) {
                    tipDown = true;
                    break;
                }
            }
        }
        if (!tipDown) continue;
        ULONG ux = 0, uy = 0;
        if (g_tpTracker.hid.GetUsageValue(0, 0x01, cc.link, 0x30, &ux, pp, report, repLen) ==
                kHidpStatusSuccess &&
            g_tpTracker.hid.GetUsageValue(0, 0x01, cc.link, 0x31, &uy, pp, report, repLen) ==
                kHidpStatusSuccess) {
            float nx = (float)((LONG)ux - cc.xMin) / (float)(cc.xMax - cc.xMin);
            float ny = (float)((LONG)uy - cc.yMin) / (float)(cc.yMax - cc.yMin);
            sumX += std::clamp(nx, 0.0f, 1.0f);
            sumY += std::clamp(ny, 0.0f, 1.0f);
            active++;
        }
    }

    int effectiveCount = (haveReportedCount && reportedCount > 0) ? (int)reportedCount : active;
    if (active == 2 && effectiveCount == 2) {
        float cx = sumX * 0.5f;
        float cy = sumY * 0.5f;
        if (g_tpTracker.inTwoFinger) {
            float dx = cx - g_tpTracker.prevCx;
            float dy = g_tpTracker.prevCy - cy;  // finger moving UP = positive
            if (overStack || overSpot) {
                if (overSpot && std::fabs(dx) > std::fabs(dy) * 1.15f &&
                    std::fabs(dx) < 0.28f && std::fabs(dx) > 0.0005f) {
                    // 2-finger horizontal touchpad swipe over Spotlight (Ctrl+1 categories & Stopwatch Laps!)
                    int pxDelta = (int)std::lround(-dx * 900.0f);
                    if (pxDelta != 0) MacSpotlight::PostHScrollDelta(pxDelta);
                } else if (std::fabs(dy) < 0.28f && std::fabs(dy) > 0.0005f) {
                    int pxDelta = (int)std::lround(dy * 900.0f);
                    if (pxDelta != 0) {
                        if (overStack) DockStackPopup::PostScrollDelta(pxDelta);
                        else MacSpotlight::PostScrollDelta(pxDelta);
                    }
                }
            } else if (overDock) {
                float move = (std::fabs(dy) >= std::fabs(dx)) ? dy : dx;
                if (std::fabs(move) < 0.28f) {  // ignore single-frame finger-swap glitches
                    if (g_tpTracker.accum != 0.0f && ((g_tpTracker.accum > 0.0f) != (move > 0.0f))) {
                        g_tpTracker.accum = 0.0f;
                    }
                    g_tpTracker.accum += move;
                    constexpr float kStepNorm = 0.028f;
                    int steps = 0;
                    while (std::fabs(g_tpTracker.accum) >= kStepNorm) {
                        int sgn = (g_tpTracker.accum > 0.0f) ? 1 : -1;
                        steps += sgn;
                        g_tpTracker.accum -= (float)sgn * kStepNorm;
                    }
                    if (steps != 0) PostDockVolumeSteps(steps);
                }
            }
        }
        g_tpTracker.prevCx = cx;
        g_tpTracker.prevCy = cy;
        g_tpTracker.inTwoFinger = true;
    } else if (active != 2) {
        g_tpTracker.inTwoFinger = false;
        g_tpTracker.accum = 0.0f;
    }
}

void UpdateDockWheelHook(HudState& st) {
    bool want = !g_unloading && (g_settings.hudDockScrollVolume || g_settings.dockEnabled || g_settings.spotlightEnabled);
    if (want && !st.mouseWheelHook) {
        st.mouseWheelHook = SetWindowsHookExW(WH_MOUSE_LL, DockWheelMouseProc, ModuleInstance(), 0);
    } else if (!want && st.mouseWheelHook) {
        UnhookWindowsHookEx(st.mouseWheelHook);
        st.mouseWheelHook = nullptr;
    }
    if (st.hwnd) {
        if (want && !g_tpTracker.registered) {
            RAWINPUTDEVICE rids[2]{};
            rids[0].usUsagePage = 0x01;
            rids[0].usUsage = 0x02;  // Mouse (catches high-res wheel even if WH_MOUSE_LL skipped)
            rids[0].dwFlags = RIDEV_INPUTSINK;
            rids[0].hwndTarget = st.hwnd;
            rids[1].usUsagePage = 0x0D;
            rids[1].usUsage = 0x05;  // Precision Touchpad (direct 2-finger gesture packets!)
            rids[1].dwFlags = RIDEV_INPUTSINK;
            rids[1].hwndTarget = st.hwnd;
            if (RegisterRawInputDevices(rids, 2, sizeof(RAWINPUTDEVICE))) {
                g_tpTracker.registered = true;
            }
        } else if (!want && g_tpTracker.registered) {
            RAWINPUTDEVICE rids[2]{};
            rids[0].usUsagePage = 0x01;
            rids[0].usUsage = 0x02;
            rids[0].dwFlags = RIDEV_REMOVE;
            rids[1].usUsagePage = 0x0D;
            rids[1].usUsage = 0x05;
            rids[1].dwFlags = RIDEV_REMOVE;
            RegisterRawInputDevices(rids, 2, sizeof(RAWINPUTDEVICE));
            g_tpTracker.registered = false;
            g_tpTracker.inTwoFinger = false;
            g_tpTracker.accum = 0.0f;
        }
    }
}

// ---- Zero-Flicker Surgical Native Windows 11 Hardware OSD Suppression ----

bool IsNonOsdThread(DWORD tid) {
    HANDLE th = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    if (!th) return false;
    PWSTR desc = nullptr;
    bool excluded = false;
    if (SUCCEEDED(GetThreadDescription(th, &desc)) && desc && desc[0]) {
        std::wstring low = LowerTrim(desc);
        for (PCWSTR pat : {L"multitasking", L"jump", L"taskbar", L"start", L"search", L"flyout",
                           L"menu", L"context"}) {
            if (low.find(pat) != std::wstring::npos) {
                excluded = true;
                break;
            }
        }
    }
    if (desc) LocalFree(desc);
    CloseHandle(th);
    return excluded;
}

bool IsNativeHardwareOsdImpl(HWND w, bool requireVisible, RECT const* proposedRect) {
    if (!w) return false;
    if (requireVisible && !IsWindowVisible(w)) return false;
    if (w == g_hudHwnd.load() || w == g_settingsLiveHwnd.load()) return false;
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(w, &pid);
    if (!tid || pid != GetCurrentProcessId()) return false;
    if (tid == g_taskbarThreadId.load() || tid == g_hudThreadId) return false;

    WCHAR cls[64];
    if (!GetClassNameW(w, cls, ARRAYSIZE(cls))) return false;
    if (!wcscmp(cls, L"NativeHWNDHost")) {
        return FindWindowExW(w, nullptr, L"DirectUIHWND", nullptr) != nullptr;
    }
    if (wcscmp(cls, L"XamlExplorerHostIslandWindow") != 0) return false;

    // Never touch Jump Lists or right-click menus opening near the dock.
    if (g_placingJumpList || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) return false;
    ULONGLONG lastRc = g_lastRightClickTick.load(std::memory_order_relaxed);
    if (lastRc != 0 && (GetTickCount64() - lastRc) < 1200) return false;

    // Windows 11's native Hardware Confirmator pill is strictly topmost + non-activating;
    // interactive Jump Lists and taskbar menus never carry WS_EX_NOACTIVATE.
    LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (!(ex & WS_EX_NOACTIVATE) || !(ex & WS_EX_TOPMOST)) return false;

    if (requireVisible) {
        BOOL cloaked = FALSE;
        if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
            cloaked) {
            return false;
        }
    }
    RECT rc{};
    if (proposedRect) rc = *proposedRect;
    else if (!GetWindowRect(w, &rc)) return false;
    LONG rw = rc.right - rc.left, rh = rc.bottom - rc.top;
    HMONITOR mon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return false;
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    float k = dpiY / 96.0f;
    // Win11 Hardware Confirmator pill is ~200x52 DIPs (up to ~248x68 on newer builds);
    // even a 2-row closed-app Jump List is >=88 DIPs tall, so capping height at 74 DIPs
    // and width at 270 DIPs cleanly excludes every Jump List and hover preview.
    if (rw < (LONG)(140 * k) || rw > (LONG)(270 * k) || rh < (LONG)(32 * k) ||
        rh > (LONG)(74 * k)) {
        return false;
    }
    LONG monCx = (mi.rcMonitor.left + mi.rcMonitor.right) / 2;
    LONG winCx = (rc.left + rc.right) / 2;
    LONG monH = mi.rcMonitor.bottom - mi.rcMonitor.top;
    if (std::abs(winCx - monCx) > (LONG)(20 * k)) return false;
    if (rc.bottom < mi.rcMonitor.top + (monH * 70) / 100) return false;
    if (IsNonOsdThread(tid)) return false;
    return true;
}

bool ShouldSuppressNativeOsd(HWND w, RECT const* proposedRect) {
    return IsNativeHardwareOsdImpl(w, false, proposedRect);
}

void SuppressNativeOsdNow() {
    if (!HudSuppressNativeOsd()) return;
    EnumWindows(
        [](HWND w, LPARAM) -> BOOL {
            if (IsNativeHardwareOsdImpl(w, true, nullptr)) ShowWindowAsync(w, SW_HIDE);
            return TRUE;
        },
        0);
}

void CALLBACK OnExplorerShowEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject,
                                  LONG idChild, DWORD, DWORD) {
    if (g_unloading || !hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    if (!HudSuppressNativeOsd()) return;
    if (event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_UNCLOAKED) return;
    if (IsNativeHardwareOsdImpl(hwnd, true, nullptr)) ShowWindowAsync(hwnd, SW_HIDE);
}

void UpdateOsdHooks(HudState& st) {
    bool want = HudSuppressNativeOsd() && !g_unloading;
    if (want && !st.osdShowHook) {
        st.osdShowHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr,
                                         OnExplorerShowEvent, GetCurrentProcessId(), 0,
                                         WINEVENT_OUTOFCONTEXT);
        st.osdUncloakHook = SetWinEventHook(EVENT_OBJECT_UNCLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr,
                                            OnExplorerShowEvent, GetCurrentProcessId(), 0,
                                            WINEVENT_OUTOFCONTEXT);
    } else if (!want) {
        if (st.osdShowHook) {
            UnhookWinEvent(st.osdShowHook);
            st.osdShowHook = nullptr;
        }
        if (st.osdUncloakHook) {
            UnhookWinEvent(st.osdUncloakHook);
            st.osdUncloakHook = nullptr;
        }
    }
}

HMONITOR ChooseHudMonitor() {
    if (g_settings.hudMonitorMode == HudMonitorMode::Primary) {
        return MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    }
    if (g_settings.hudMonitorMode == HudMonitorMode::ActiveWindow) {
        HWND fg = GetForegroundWindow();
        if (fg && IsWindow(fg) && fg != g_hudHwnd.load()) {
            return MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        }
    }
    POINT pt{};
    GetCursorPos(&pt);
    return MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
}

bool IsFullscreenOnMonitor(HMONITOR mon) {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg) || fg == g_hudHwnd.load() || IsShellChromeWindow(fg)) {
        return false;
    }
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) != mon) return false;
    MONITORINFO mi{sizeof(mi)};
    RECT rc{};
    if (!GetMonitorInfoW(mon, &mi) || !GetWindowRect(fg, &rc)) return false;
    return rc.left <= mi.rcMonitor.left && rc.top <= mi.rcMonitor.top &&
           rc.right >= mi.rcMonitor.right && rc.bottom >= mi.rcMonitor.bottom;
}

bool IsKnownExternalPanelWindow(HWND w) {
    if (!w) return false;
    HWND root = GetAncestor(w, GA_ROOT);
    if (!root) root = w;
    DWORD pid = 0;
    GetWindowThreadProcessId(root, &pid);
    if (!pid || pid == GetCurrentProcessId()) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    WCHAR path[MAX_PATH * 2]{};
    DWORD len = ARRAYSIZE(path);
    bool ok = QueryFullProcessImageNameW(proc, 0, path, &len) != FALSE;
    CloseHandle(proc);
    if (!ok || len == 0) return false;
    PCWSTR base = path;
    for (PCWSTR p = path; *p; p++) {
        if (*p == L'\\' || *p == L'/') base = p + 1;
    }
    for (PCWSTR known : {L"ShellExperienceHost.exe", L"SndVol.exe", L"SystemSettings.exe",
                         L"EarTrumpet.exe", L"Twinkle Tray.exe", L"Monitorian.exe",
                         L"ModernFlyoutsHost.exe", L"FluentFlyout.exe", L"Volume2.exe",
                         L"ClickMonitorDDC.exe"}) {
        if (!_wcsicmp(base, known)) return true;
    }
    return false;
}

bool ShouldSuppressForOtherPanel(HudState& st) {
    if (!g_settings.hudHideWithOtherPanels) return false;
    ULONGLONG now = GetTickCount64();

    // If another window currently owns mouse capture (e.g. dragging another mod's slider)
    HWND cap = GetCapture();
    if (cap && cap != st.hwnd) {
        st.lastExternalDragTick = now;
        return true;
    }

    POINT cursor{};
    bool hasCursor = GetCursorPos(&cursor) != FALSE;
    bool inOurHud = false;
    if (hasCursor && st.hwnd && st.visible) {
        RECT hudRc{};
        if (GetWindowRect(st.hwnd, &hudRc) && PtInRect(&hudRc, cursor)) inOurHud = true;
    }
    bool inDock = hasCursor && PointInDockRects(cursor);

    // If the user is actively clicking/dragging with the mouse outside our HUD and dock
    // (covers Win+A sliders, third-party panels, and other Windhawk mods' slider panels)
    if (!inOurHud && !inDock && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)) {
        st.lastExternalDragTick = now;
        return true;
    }
    if (st.lastExternalDragTick != 0 && (now - st.lastExternalDragTick) < 350) {
        return true;
    }

    // Check foreground window or window under cursor for Win+A Quick Settings / known panels
    HWND fg = GetForegroundWindow();
    if (fg && fg != st.hwnd && IsKnownExternalPanelWindow(fg)) return true;
    if (hasCursor && !inOurHud && !inDock) {
        HWND under = WindowFromPoint(cursor);
        if (under && IsKnownExternalPanelWindow(under)) return true;
    }
    return false;
}

// ---- Layout & Pure Direct2D + DirectWrite Rendering ----

void DesiredPillSize(HudState const& st, float s, float& outW, float& outH) {
    bool isSliderKind = (st.kind == HudKind::Volume || st.kind == HudKind::Brightness);
    HudStyleConfig const& sc = ActiveHudStyleCfg();
    float exp = g_settings.hudInteractive ? st.hoverExpand : 0.0f;
    auto nonSliderSize = [&]() {
        if (st.kind == HudKind::Desktop) {
            std::wstring lbl = st.desktopName.empty()
                                   ? (L"Desktop " + std::to_wstring(st.desktopIndex))
                                   : st.desktopName;
            float baseW = std::clamp(88.0f + (float)lbl.size() * 7.8f, 146.0f, 240.0f);
            outW = baseW * s;
            outH = 48.0f * s;
        } else {
            outW = 198.0f * s;
            outH = 44.0f * s;
        }
    };
    switch (g_settings.hudStyle) {
        case HudStyle::Classic:
            outW = (float)sc.width * s;
            outH = (float)sc.height * s;
            break;
        case HudStyle::IosVertical:
            if (isSliderKind) {
                outW = ((float)sc.width + 4.0f * exp) * s;
                outH = ((float)sc.height + 5.0f * exp) * s;
            } else {
                nonSliderSize();
            }
            break;
        case HudStyle::IosHorizontal:
            if (isSliderKind) {
                outW = ((float)sc.width + 5.0f * exp) * s;
                outH = ((float)sc.height + 4.0f * exp) * s;
            } else {
                nonSliderSize();
            }
            break;
        case HudStyle::RotaryDial:
            if (isSliderKind) {
                // Full circular bounding box so the real circle sits partly off-screen
                // at edges and reveals smoothly when nudged inward via Fine Position X/Y.
                float d = (float)sc.width * s;
                outW = d * 1.12f;
                outH = d * 1.12f;
            } else {
                nonSliderSize();
            }
            break;
        case HudStyle::Win11Glass:
            if (isSliderKind) {
                float baseW = (float)sc.width;
                if (!g_settings.hudShowPercent && baseW > 176.0f) baseW -= 28.0f;
                outW = baseW * s;
                outH = (float)sc.height * s;
            } else {
                nonSliderSize();
            }
            break;
        case HudStyle::Tahoe:
        default:
            if (isSliderKind) {
                float baseW = (float)sc.width;
                if (!g_settings.hudShowPercent && baseW > 200.0f) baseW -= 34.0f;
                outW = baseW * s;
                outH = (float)sc.height * s;
            } else {
                nonSliderSize();
            }
            break;
    }
}

void ComputeHudLayout(HudState& st, HMONITOR& outMon, RECT& outMonRect, int& outX, int& outY,
                      int& outW, int& outH, int& outShadowPad,
                      float& outBx, float& outBy, float& outBw, float& outBh,
                      float& outRestCx, float& outRestCy) {
    outMon = ChooseHudMonitor();
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(outMon, &mi)) mi.rcMonitor = {0, 0, 1920, 1080};
    outMonRect = mi.rcMonitor;
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(outMon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    st.dpiScale = dpiY / 96.0f;
    float s = st.dpiScale * (g_settings.hudScale / 100.0f);

    float targetW = 0.0f, targetH = 0.0f;
    DesiredPillSize(st, s, targetW, targetH);
    if (st.curPillW <= 1.0f || st.curPillH <= 1.0f) {
        st.curPillW = targetW;
        st.curPillH = targetH;
    }

    bool isSlider = (st.kind == HudKind::Volume || st.kind == HudKind::Brightness);
    bool isVert = (g_settings.hudStyle == HudStyle::IosVertical) && isSlider;
    bool isDial = (g_settings.hudStyle == HudStyle::RotaryDial) && isSlider;

    // Lock the layered window & D3D11 canvas size to the resting max-overshoot bounding box so
    // textures & GDI DIBSections allocate ONCE and animated scaling draws with smooth sub-pixel floats!
    float maxScale = isDial ? 1.18f : 1.24f;
    float sx = 1.0f, sy = 1.0f;
    if (isDial) {
        float ds = std::clamp(st.popScaleX, 0.30f, maxScale);
        sx = sy = ds;
    } else {
        sx = std::clamp(st.popScaleX, 0.24f, maxScale);
        sy = std::clamp(st.popScaleY, 0.24f, maxScale);
    }

    float restW = std::max(24.0f, st.curPillW);
    float restH = std::max(24.0f, st.curPillH);
    outBw = std::max(24.0f, restW * sx);
    outBh = std::max(24.0f, restH * sy);

    outShadowPad = (int)std::ceil(22.0f * st.dpiScale);
    int canvasPillW = (int)std::ceil(restW * maxScale) + 2;
    int canvasPillH = (int)std::ceil(restH * maxScale) + 2;
    outW = canvasPillW + outShadowPad * 2;
    outH = canvasPillH + outShadowPad * 2;

    RECT const& m = mi.rcMonitor;
    float marginX = isDial ? 0.0f : (22.0f * st.dpiScale);
    float marginTop = (isDial && ActiveHudStyleCfg().position == HudPosition::TopCenter)
                          ? 0.0f
                          : (20.0f * st.dpiScale);
    float dockClear = std::max(72.0f * st.dpiScale,
                               (g_size.bottomGap + g_size.dockHeight + 18.0f) * st.dpiScale);

    HudPosition pos = (st.kind == HudKind::Desktop) ? g_settings.hudDesktopPosition
                                                    : ActiveHudStyleCfg().position;
    float px = 0.0f, py = 0.0f;
    if (isDial) {
        switch (pos) {
            case HudPosition::TopLeft:
                px = (float)m.left - restW * 0.5f;
                py = (float)m.top + marginTop;
                break;
            case HudPosition::LeftCenter:
                px = (float)m.left - restW * 0.5f;
                py = ((float)(m.top + m.bottom) - restH) * 0.5f;
                break;
            case HudPosition::BottomLeft:
                px = (float)m.left - restW * 0.5f;
                py = (float)m.bottom - dockClear - restH;
                break;
            case HudPosition::TopRight:
                px = (float)m.right - restW * 0.5f;
                py = (float)m.top + marginTop;
                break;
            case HudPosition::RightCenter:
                px = (float)m.right - restW * 0.5f;
                py = ((float)(m.top + m.bottom) - restH) * 0.5f;
                break;
            case HudPosition::BottomRight:
                px = (float)m.right - restW * 0.5f;
                py = (float)m.bottom - dockClear - restH;
                break;
            case HudPosition::TopCenter:
                px = ((float)(m.left + m.right) - restW) * 0.5f;
                py = (float)m.top - restH * 0.5f;
                break;
            case HudPosition::BottomCenter:
                px = ((float)(m.left + m.right) - restW) * 0.5f;
                py = (float)m.bottom - dockClear - restH;
                break;
            case HudPosition::Center:
                px = ((float)(m.left + m.right) - restW) * 0.5f;
                py = ((float)(m.top + m.bottom) - restH) * 0.5f;
                break;
        }
    } else {
        switch (pos) {
            case HudPosition::TopRight:
                px = (float)m.right - marginX - restW;
                py = (float)m.top + marginTop;
                break;
            case HudPosition::TopCenter:
                px = ((float)(m.left + m.right) - restW) * 0.5f;
                py = (float)m.top + marginTop;
                break;
            case HudPosition::TopLeft:
                px = (float)m.left + marginX;
                py = (float)m.top + marginTop;
                break;
            case HudPosition::LeftCenter:
                px = (float)m.left + marginX;
                py = ((float)(m.top + m.bottom) - restH) * 0.5f;
                break;
            case HudPosition::RightCenter:
                px = (float)m.right - marginX - restW;
                py = ((float)(m.top + m.bottom) - restH) * 0.5f;
                break;
            case HudPosition::BottomCenter:
                px = ((float)(m.left + m.right) - restW) * 0.5f;
                py = (float)m.bottom - dockClear - restH;
                break;
            case HudPosition::BottomRight:
                px = (float)m.right - marginX - restW;
                py = (float)m.bottom - dockClear - restH;
                break;
            case HudPosition::BottomLeft:
                px = (float)m.left + marginX;
                py = (float)m.bottom - dockClear - restH;
                break;
            case HudPosition::Center:
                px = ((float)(m.left + m.right) - restW) * 0.5f;
                py = ((float)(m.top + m.bottom) - restH) * 0.5f;
                break;
        }
    }

    // Apply Fine Positioning X/Y sliders
    if (st.kind != HudKind::Desktop) {
        px += g_settings.hudOffsetX * st.dpiScale;
        py += g_settings.hudOffsetY * st.dpiScale;
        if (isDial) {
            px = std::clamp(px, (float)m.left - restW * 0.75f, (float)m.right - restW * 0.25f);
            py = std::clamp(py, (float)m.top - restH * 0.75f, (float)m.bottom - restH * 0.25f);
        } else {
            px = std::clamp(px, (float)m.left, std::max((float)m.left, (float)m.right - restW));
            py = std::clamp(py, (float)m.top, std::max((float)m.top, (float)m.bottom - restH));
        }
    }

    float bounceShift = isDial ? 0.0f : (st.edgeBounce * 4.5f * st.dpiScale);
    if (isVert) py -= bounceShift;
    else px += bounceShift;

    outRestCx = px + restW * 0.5f;
    outRestCy = py + restH * 0.5f;
    outX = (int)std::lround(outRestCx - outW * 0.5f);
    outY = (int)std::lround(outRestCy - outH * 0.5f);
    outBx = (outRestCx - (float)outX) - outBw * 0.5f;
    outBy = (outRestCy - (float)outY) - outBh * 0.5f;
}

void RenderHud(HudState& st, bool isWindowAlreadyShown = true) {
    if (!st.hwnd) return;
    HMONITOR mon = nullptr;
    RECT monRect{};
    int wx = 0, wy = 0, W = 0, H = 0, sp = 0;
    float bx = 0.0f, by = 0.0f, bw = 0.0f, bh = 0.0f;
    float restCxScreen = 0.0f, restCyScreen = 0.0f;
    ComputeHudLayout(st, mon, monRect, wx, wy, W, H, sp, bx, by, bw, bh, restCxScreen, restCyScreen);

    HudStyleConfig const& sc = ActiveHudStyleCfg();
    HudPosition activePos = (st.kind == HudKind::Desktop) ? g_settings.hudDesktopPosition
                                                          : sc.position;
    bool isDialPre = (g_settings.hudStyle == HudStyle::RotaryDial) &&
                     (st.kind == HudKind::Volume || st.kind == HudKind::Brightness);
    // Keep Rotary Dial crisp through the first half of its closing choreography so every
    // style's distinct exit motion is clearly visible before fading smoothly to zero!
    float easeOp = st.opacity * st.opacity * (3.0f - 2.0f * st.opacity);
    if (!st.showing && isDialPre && g_settings.hudAnimStyle != HudAnimStyle::SmoothFade) {
        float inv = 1.0f - std::clamp(st.opacity, 0.0f, 1.0f);
        easeOp = 1.0f - inv * inv * inv;
    }
    float travelDist = 22.0f;
    switch (g_settings.hudAnimStyle) {
        case HudAnimStyle::TactileSlide:   travelDist = isDialPre ? 44.0f : 24.0f; break;
        case HudAnimStyle::LiquidPop:      travelDist = isDialPre ? 24.0f : 11.0f; break;
        case HudAnimStyle::DynamicIsland:  travelDist = isDialPre ? 32.0f : 14.0f; break;
        case HudAnimStyle::ElasticStretch: travelDist = isDialPre ? 44.0f : 26.0f; break;
        case HudAnimStyle::GlassUnfold:    travelDist = isDialPre ? 48.0f : 18.0f; break;
        case HudAnimStyle::SmoothFade:
        case HudAnimStyle::None:
        default:                           travelDist = 0.0f; break;
    }
    float slideDipPx = st.slideT * travelDist * st.dpiScale;
    float slideDx = 0.0f, slideDy = 0.0f;
    switch (activePos) {
        case HudPosition::LeftCenter:
        case HudPosition::TopLeft:
        case HudPosition::BottomLeft:
            slideDx = -slideDipPx;
            break;
        case HudPosition::RightCenter:
        case HudPosition::TopRight:
        case HudPosition::BottomRight:
            slideDx = slideDipPx;
            break;
        case HudPosition::BottomCenter:
            slideDy = slideDipPx;
            break;
        case HudPosition::Center:
            slideDy = slideDipPx * 0.55f;
            break;
        default:
            slideDy = -slideDipPx;
            break;
    }
    int slideIx = (int)std::lround(slideDx);
    int slideIy = (int)std::lround(slideDy);
    int drawX = wx + slideIx;
    int drawY = wy + slideIy;
    // Fold sub-pixel slide remainder into (bx, by) so slow slides never step by 1 pixel!
    bx += (slideDx - (float)slideIx);
    by += (slideDy - (float)slideIy);

    st.winX = drawX;
    st.winY = drawY;
    st.winW = W;
    st.winH = H;
    st.pillRect = {(LONG)std::floor(bx), (LONG)std::floor(by),
                   (LONG)std::ceil(bx + bw), (LONG)std::ceil(by + bh)};

    // Screenshot visibility:
    // - Show in Screenshots ON (default): stays WDA_NONE so Win+Shift+S / PrintScreen capture it!
    // - Show in Screenshots OFF: sets WDA_EXCLUDEFROMCAPTURE for continuous live behind-pill updates.
    bool wantExclude = !g_settings.hudShowInScreenshots && !g_glassFrozen.load();
    if (wantExclude != st.captureExcluded) {
        SetWindowDisplayAffinity(st.hwnd, wantExclude ? kExcludeFromCapture : WDA_NONE);
        st.captureExcluded = wantExclude;
    }

    LONG_PTR ex = GetWindowLongPtrW(st.hwnd, GWL_EXSTYLE);
    bool wantClickThrough = !g_settings.hudInteractive || !st.showing;
    bool hasClickThrough = (ex & WS_EX_TRANSPARENT) != 0;
    if (wantClickThrough != hasClickThrough) {
        SetWindowLongPtrW(st.hwnd, GWL_EXSTYLE,
                          wantClickThrough ? (ex | WS_EX_TRANSPARENT) : (ex & ~WS_EX_TRANSPARENT));
    }

    auto& r = st.gpu;
    // Zero-GPU-stall opacity-only fast path: when only master fade alpha changed (e.g. SmoothFade or
    // settled fade-out), re-present the cached DIB with updated BLENDFUNCTION alpha and skip Pass 1/2/3!
    uint64_t frameSig = 1469598103934665603ULL;
    auto mixF = [&](uint64_t v) { frameSig ^= v; frameSig *= 1099511628211ULL; };
    mixF((uint64_t)st.kind);
    mixF(st.flagOn ? 1ULL : 0ULL);
    mixF((uint64_t)(int)std::lround(bx * 16.0f));
    mixF((uint64_t)(int)std::lround(by * 16.0f));
    mixF((uint64_t)(int)std::lround(bw * 16.0f));
    mixF((uint64_t)(int)std::lround(bh * 16.0f));
    mixF((uint64_t)(int)std::lround(st.displayVal * 4000.0f));
    mixF((uint64_t)(int)std::lround(st.targetVal * 1000.0f));
    mixF((uint64_t)(int)std::lround(st.popScaleX * 1000.0f));
    mixF((uint64_t)(int)std::lround(st.popScaleY * 1000.0f));
    mixF((uint64_t)(int)std::lround(st.dialSpinDeg * 20.0f));
    mixF((uint64_t)(int)std::lround(st.dialArcReveal * 1000.0f));
    mixF((uint64_t)(int)std::lround(st.edgeBounce * 1000.0f));
    mixF((uint64_t)(int)std::lround(st.valuePulse * 1000.0f));
    mixF((uint64_t)(int)std::lround(st.hoverExpand * 1000.0f));
    mixF((uint64_t)st.desktopIndex);
    mixF((uint64_t)st.desktopCount);
    mixF((uint64_t)(int)std::lround(st.dpiScale * 100.0f));
    for (wchar_t ch : st.desktopName) mixF((uint64_t)ch);
    bool atRestFade = (std::fabs(st.slideT) < 0.001f);
    if (isWindowAlreadyShown && !st.needsRender && atRestFade &&
        st.fadeCacheValid && st.fadeCacheKey == frameSig &&
        st.fadeCacheW == W && st.fadeCacheH == H &&
        r.presentDc && r.presentBmp && r.presentSize.cx == W && r.presentSize.cy == H) {
        POINT dstPos{drawX, drawY}, srcZero{0, 0};
        SIZE winSz{W, H};
        BYTE masterAlpha = (BYTE)std::clamp((int)std::lround(easeOp * 255.0f), 0, 255);
        BLENDFUNCTION blend{AC_SRC_OVER, 0, masterAlpha, AC_SRC_ALPHA};
        UpdateLayeredWindow(st.hwnd, nullptr, &dstPos, &winSz, r.presentDc, &srcZero, 0, &blend, ULW_ALPHA);
        st.lastRenderTick = GetTickCount64();
        return;
    }

    if (!r.EnsureDevice(mon) || !r.EnsureTargets(W, H)) return;

    Look look = HudLook();
    GlassParams gp = EffectiveHudGlass();
    ToneLimit tone = ToneFor(EffectiveHudBrightnessLimit(), true);
    bool light = false;
    if (sc.theme == HudThemeMode::Light && look.background != Background::None &&
        look.background != Background::Custom) {
        look.background = Background::Light;
    } else if (sc.theme == HudThemeMode::Dark && look.background != Background::None &&
               look.background != Background::Custom) {
        look.background = Background::Dark;
    }
    Color fillCol = LookFill(look, SystemUsesLightThemeReg(), light);
    if (sc.theme == HudThemeMode::Light) light = true;
    else if (sc.theme == HudThemeMode::Dark) light = false;
    float sBase = st.dpiScale * (g_settings.hudScale / 100.0f);
    float s = sBase * st.popScale;
    int restPillW = std::max(8, (int)std::lround(st.curPillW));
    int restPillH = std::max(8, (int)std::lround(st.curPillH));
    float restDialD = std::min(st.curPillW, st.curPillH) / 1.12f;
    bool isSliderKind = (st.kind == HudKind::Volume || st.kind == HudKind::Brightness);
    bool isClassic = (g_settings.hudStyle == HudStyle::Classic);
    bool isWin11Glass = (g_settings.hudStyle == HudStyle::Win11Glass);
    bool isDial = (g_settings.hudStyle == HudStyle::RotaryDial) && isSliderKind;
    bool isFluentStyle = isWin11Glass;
    bool isIosVert = (g_settings.hudStyle == HudStyle::IosVertical) && isSliderKind;
    bool isIosHorz = (g_settings.hudStyle == HudStyle::IosHorizontal) && isSliderKind;
    st.sliderVertical = isIosVert;
    st.isDialSlider = isDial;

    int effRound =
        isSliderKind ? sc.roundness : ((isClassic || isWin11Glass) ? sc.roundness : 100);
    float radiusPx = r.EffectiveRadiusPx(bw, bh, effRound);

    float blurDip = (look.background == Background::None)
                        ? 0.0f
                        : (gp.style != GlassStyle::Off ? GlassBlurFor(gp)
                                                       : (look.blur * kMaxBlur / 100.0f));
    {
        float extraBlurPct = 0.0f;
        if (isDial) {
            auto const& pImg = EffectiveDialPipeBgImage();
            auto const& dImg = EffectiveDialDiscBgImage();
            if (pImg.Active() && pImg.WantBackdropBlur()) extraBlurPct = std::max(extraBlurPct, pImg.EffectiveBackdropBlur(look.blur));
            if (dImg.Active() && dImg.WantBackdropBlur()) extraBlurPct = std::max(extraBlurPct, dImg.EffectiveBackdropBlur(look.blur));
        } else {
            auto const& hImg = EffectiveHudBgImage();
            if (hImg.Active() && hImg.WantBackdropBlur()) extraBlurPct = std::max(extraBlurPct, hImg.EffectiveBackdropBlur(look.blur));
        }
        if (extraBlurPct > 0.0f) {
            blurDip = std::max(blurDip, extraBlurPct * kMaxBlur / 100.0f);
        }
    }
    float blurPx = blurDip * st.dpiScale;
    int pad = (int)std::ceil(3.0f * blurPx);
    int pillL = (int)std::floor((float)drawX + bx);
    int pillT = (int)std::floor((float)drawY + by);
    int pillR = (int)std::ceil((float)drawX + bx + bw);
    int pillB = (int)std::ceil((float)drawY + by + bh);
    RECT around{pillL - pad, pillT - pad, pillR + pad, pillB + pad};
    RECT restAround{
        (int)std::floor(restCxScreen - st.curPillW * 0.5f) - pad,
        (int)std::floor(restCyScreen - st.curPillH * 0.5f) - pad,
        (int)std::ceil(restCxScreen + st.curPillW * 0.5f) + pad,
        (int)std::ceil(restCyScreen + st.curPillH * 0.5f) + pad};

    // Only allow a hide-recapture when the HUD is settled at rest (e.g. changing Position/Offset in
    // Settings) — NEVER blink SW_HIDE mid-flight during open/close animations!
    bool atRest = st.showing && std::fabs(st.slideT) < 0.06f &&
                  std::fabs(st.popScaleX - 1.0f) < 0.04f && std::fabs(st.popScaleY - 1.0f) < 0.04f;
    bool screenshotSafeReuse = g_settings.hudShowInScreenshots && isWindowAlreadyShown;
    bool outsideCache = !r.hasBackdrop || around.left < r.lastCaptureAround.left ||
                        around.top < r.lastCaptureAround.top ||
                        around.right > r.lastCaptureAround.right ||
                        around.bottom > r.lastCaptureAround.bottom;
    bool needFreshRecapture = screenshotSafeReuse && (!r.hasBackdrop || (outsideCache && atRest));
    bool temporarilyHidden = false;
    if (needFreshRecapture && look.background != Background::None && IsWindowVisible(st.hwnd)) {
        ShowWindow(st.hwnd, SW_HIDE);
        temporarilyHidden = true;
        screenshotSafeReuse = false;
    }

    RECT valid{};
    POINT bgOff{0, 0};
    bool lockMidAnimCache = screenshotSafeReuse && r.hasBackdrop && !atRest;
    int capPadX = lockMidAnimCache ? 0 : std::max(96, (int)std::ceil(st.curPillW * 0.68f + 115.0f * st.dpiScale));
    int capPadY = lockMidAnimCache ? 0 : std::max(96, (int)std::ceil(st.curPillH * 0.68f + 115.0f * st.dpiScale));
    RECT const& capQuery = (!isWindowAlreadyShown || temporarilyHidden) ? restAround : around;
    bool hasBackdrop =
        (look.background != Background::None) &&
        r.CaptureBehind(mon, monRect, capQuery, screenshotSafeReuse, valid, bgOff, capPadX, capPadY);

    try {
        auto bodyGeom = r.MakeOverlayGeometry(bx, by, bw, bh, effRound);

        // Helper to build a D2D1 circular arc path between startDeg and endDeg
        auto makeArcPath = [&](float cx, float cy, float rad, float a0Deg,
                               float a1Deg) -> winrt::com_ptr<ID2D1PathGeometry> {
            winrt::com_ptr<ID2D1PathGeometry> path;
            if (FAILED(r.d2dFactory->CreatePathGeometry(path.put())) || !path) return nullptr;
            winrt::com_ptr<ID2D1GeometrySink> sink;
            if (FAILED(path->Open(sink.put())) || !sink) return nullptr;
            float r0 = a0Deg * 0.01745329252f;
            float r1 = a1Deg * 0.01745329252f;
            D2D1_POINT_2F p0{cx + std::cos(r0) * rad, cy + std::sin(r0) * rad};
            D2D1_POINT_2F p1{cx + std::cos(r1) * rad, cy + std::sin(r1) * rad};
            sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
            D2D1_ARC_SEGMENT arc{
                p1,
                {rad, rad},
                0.0f,
                (a1Deg >= a0Deg) ? D2D1_SWEEP_DIRECTION_CLOCKWISE
                                 : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                (std::fabs(a1Deg - a0Deg) > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL};
            sink->AddArc(&arc);
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            return path;
        };

        auto widenPath = [&](ID2D1Geometry* srcGeom, float strokeW,
                             ID2D1StrokeStyle* style) -> winrt::com_ptr<ID2D1PathGeometry> {
            winrt::com_ptr<ID2D1PathGeometry> wide;
            if (!srcGeom || FAILED(r.d2dFactory->CreatePathGeometry(wide.put())) || !wide) {
                return nullptr;
            }
            winrt::com_ptr<ID2D1GeometrySink> sink;
            if (FAILED(wide->Open(sink.put())) || !sink) return nullptr;
            if (FAILED(srcGeom->Widen(strokeW, style, nullptr, 0.25f, sink.get()))) {
                sink->Close();
                return nullptr;
            }
            sink->Close();
            return wide;
        };

        // Precompute Rotary Dial geometries when active so both shadow and live render share them
        enum class DialMode { LeftHalf, RightHalf, BottomHalf, TopHalf, FullCircle };
        DialMode dialMode = DialMode::LeftHalf;
        float dialD = 0.0f, dialCx = 0.0f, dialCy = 0.0f;
        float dialArcR = 0.0f, dialArcW = 0.0f, dialCircleR = 0.0f;
        float dialStartDeg = 78.0f, dialEndDeg = -78.0f, dialMidDeg = 0.0f, dialTickSign = 1.0f;
        float dialNumCx = 0.0f, dialNumCy = 0.0f;
        D2D1_RECT_F monClip{(float)(monRect.left - drawX), (float)(monRect.top - drawY),
                            (float)(monRect.right - drawX), (float)(monRect.bottom - drawY)};
        winrt::com_ptr<ID2D1PathGeometry> dialArcWide;
        winrt::com_ptr<ID2D1EllipseGeometry> dialCircleGeom;
        if (isDial) {
            HudPosition dp = sc.position;
            if (dp == HudPosition::RightCenter || dp == HudPosition::TopRight ||
                dp == HudPosition::BottomRight) {
                dialMode = DialMode::RightHalf;
            } else if (dp == HudPosition::BottomCenter) {
                dialMode = DialMode::BottomHalf;
            } else if (dp == HudPosition::TopCenter) {
                dialMode = DialMode::TopHalf;
            } else if (dp == HudPosition::Center) {
                dialMode = DialMode::FullCircle;
            } else {
                dialMode = DialMode::LeftHalf;
            }
            dialD = std::min(bw, bh) / 1.12f;
            dialArcW = std::max(5.5f * st.dpiScale, dialD * 0.038f);
            dialArcR = dialD * 0.495f;
            dialCircleR = dialD * 0.415f;
            dialCx = bx + bw * 0.5f;
            dialCy = by + bh * 0.5f;

            if (dialMode == DialMode::LeftHalf) {
                dialStartDeg = 78.0f;
                dialEndDeg = -78.0f;
                dialMidDeg = 0.0f;
                dialTickSign = 1.0f;
            } else if (dialMode == DialMode::RightHalf) {
                dialStartDeg = 102.0f;
                dialEndDeg = 258.0f;
                dialMidDeg = 180.0f;
                dialTickSign = -1.0f;
            } else if (dialMode == DialMode::BottomHalf) {
                dialStartDeg = 192.0f;
                dialEndDeg = 348.0f;
                dialMidDeg = 270.0f;
                dialTickSign = 1.0f;
            } else if (dialMode == DialMode::TopHalf) {
                dialStartDeg = 168.0f;
                dialEndDeg = 12.0f;
                dialMidDeg = 90.0f;
                dialTickSign = -1.0f;
            } else {
                dialStartDeg = 135.0f;
                dialEndDeg = 405.0f;
                dialMidDeg = 270.0f;
                dialTickSign = 1.0f;
            }

            // Compute edge-cut fraction from the RESTING target position (wx/wy + restDialCircleR)
            // so the big center number never jitters horizontally while sliding or scaling!
            float restCircleR = restDialD * 0.415f;
            float leftCut = std::clamp(
                ((float)monRect.left - (restCxScreen - restCircleR)) / std::max(1.0f, restCircleR),
                0.0f, 1.0f);
            float rightCut = std::clamp(
                ((restCxScreen + restCircleR) - (float)monRect.right) / std::max(1.0f, restCircleR),
                0.0f, 1.0f);
            float topCut = std::clamp(
                ((float)monRect.top - (restCyScreen - restCircleR)) / std::max(1.0f, restCircleR),
                0.0f, 1.0f);
            float botCut = std::clamp(
                ((restCyScreen + restCircleR) - (float)monRect.bottom) / std::max(1.0f, restCircleR),
                0.0f, 1.0f);
            dialNumCx = dialCx + (leftCut - rightCut) * dialCircleR * 0.30f;
            dialNumCy = dialCy + (topCut - botCut) * dialCircleR * 0.30f;

            float arcRev = std::clamp(st.dialArcReveal, 0.06f, 1.0f);
            float effStartDeg = dialMidDeg + (dialStartDeg - dialMidDeg) * arcRev;
            float effEndDeg = dialMidDeg + (dialEndDeg - dialMidDeg) * arcRev;
            if (auto arcCenter = makeArcPath(dialCx, dialCy, dialArcR, effStartDeg, effEndDeg)) {
                dialArcWide = widenPath(arcCenter.get(), dialArcW, r.roundStroke.get());
            }
            D2D1_ELLIPSE elDef{{dialCx, dialCy}, dialCircleR, dialCircleR};
            r.d2dFactory->CreateEllipseGeometry(&elDef, dialCircleGeom.put());

            st.dialCx = dialCx;
            st.dialCy = dialCy;
            st.dialHitR = dialArcR + dialArcW * 0.65f;
            st.dialNumCx = dialNumCx;
            st.dialNumCy = dialNumCy;
            st.dialMuteR = dialCircleR * 0.30f;
            st.dialStartDeg = dialStartDeg;
            st.dialEndDeg = dialEndDeg;
        }

        // Pass 1: Hardware Gaussian drop shadow
        bool hasShadow = false;
        if (r.shadowBmp) {
            r.ctx2d->SetTarget(r.shadowBmp.get());
            r.ctx2d->BeginDraw();
            r.ctx2d->SetDpi(96.0f, 96.0f);
            D2D1_MATRIX_3X2_F id = D2DTranslation(0.0f, 0.0f);
            r.ctx2d->SetTransform(&id);
            D2D1_COLOR_F clearC{0, 0, 0, 0};
            r.ctx2d->Clear(&clearC);
            r.ctx2d->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            if (auto shBr = r.MakeBrush(D2DCol(light ? 68 : 132, 0, 0, 0))) {
                if (isDial) {
                    r.ctx2d->PushAxisAlignedClip(&monClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    if (dialCircleGeom) r.ctx2d->FillGeometry(dialCircleGeom.get(), shBr.get());
                    if (dialArcWide) r.ctx2d->FillGeometry(dialArcWide.get(), shBr.get());
                    r.ctx2d->PopAxisAlignedClip();
                } else {
                    r.ctx2d->FillGeometry(bodyGeom.get(), shBr.get());
                }
            }
            if (SUCCEEDED(r.ctx2d->EndDraw())) hasShadow = true;
            r.ctx2d->SetTarget(nullptr);
        }

        // Pass 2: Full Per-Primitive AA Direct2D + DirectWrite Render
        r.ctx2d->SetTarget(r.outBmp.get());
        r.ctx2d->BeginDraw();
        try {
            r.ctx2d->SetDpi(96.0f, 96.0f);
            D2D1_MATRIX_3X2_F id = D2DTranslation(0.0f, 0.0f);
            r.ctx2d->SetTransform(&id);
            D2D1_COLOR_F clearC{0, 0, 0, 0};
            r.ctx2d->Clear(&clearC);
            r.ctx2d->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            r.ctx2d->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

            std::vector<winrt::com_ptr<ID2D1Effect>> keep;
            keep.reserve(64);

            if (hasShadow) {
                auto& shBlur =
                    keep.emplace_back(GlassEffect(r.ctx2d.get(), kGaussianBlurId, r.shadowBmp.get()));
                SetEffectValue(shBlur.get(), 0, 6.8f * st.dpiScale);
                SetEffectValue(shBlur.get(), 2, (UINT32)0);
                D2D1_POINT_2F shOff{0.0f, 3.5f * st.dpiScale};
                if (isDial) r.ctx2d->PushAxisAlignedClip(&monClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                r.ctx2d->DrawImage(EffectOutput(shBlur.get()).get(), &shOff, nullptr,
                                   D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_SOURCE_OVER);
                if (isDial) r.ctx2d->PopAxisAlignedClip();
            }

            // Reusable helper to draw live captured backdrop with Liquid Glass / blur / tone
            auto drawGlassBackdropIntoCurrentClip = [&](float overrideBlurPct = -1.0f) {
                if (!hasBackdrop) return false;
                auto& crop =
                    keep.emplace_back(GlassEffect(r.ctx2d.get(), kCropId, r.behindBmp.get()));
                struct {
                    float left, top, right, bottom;
                } cropRect{(float)valid.left, (float)valid.top, (float)valid.right,
                           (float)valid.bottom};
                SetEffectValue(crop.get(), 0, cropRect);
                SetEffectValue(crop.get(), 1, (UINT32)1);
                auto& border = keep.emplace_back(
                    GlassEffect(r.ctx2d.get(), kBorderId, EffectOutput(crop.get()).get()));
                auto baseImg = EffectOutput(border.get());

                float srcX = ((float)drawX + bx) - (float)r.lastCaptureAround.left;
                float srcY = ((float)drawY + by) - (float)r.lastCaptureAround.top;

                bool dialPipeBlocksLiquid = EffectiveDialPipeBgImage().Active();
                bool liquidActive = !dialPipeBlocksLiquid && gp.style != GlassStyle::Off;
                bool useDisp = liquidActive && gp.strength > 0.0f;
                if (liquidActive && g_settings.glassVibrancy > 100) {
                    baseImg = ApplyGlassVibrancy(r.ctx2d.get(), baseImg.get(),
                                                 g_settings.glassVibrancy, keep);
                }
                if (useDisp) {
                    LONG capW = r.lastCaptureAround.right - r.lastCaptureAround.left;
                    LONG capH = r.lastCaptureAround.bottom - r.lastCaptureAround.top;
                    std::array<float, 11> mKey{(float)capW,
                                               (float)capH,
                                               srcX,
                                               srcY,
                                               bw,
                                               bh,
                                               radiusPx,
                                               st.dpiScale,
                                               (float)gp.style,
                                               gp.depth,
                                               gp.strength};
                    if (!r.mapBmp || r.mapFor != mKey) {
                        r.mapScale = BuildGlassMap(r.mapPixels, capW, capH, srcX, srcY, bw, bh,
                                                   radiusPx, st.dpiScale, gp);
                        if (!r.mapBmp || r.mapCap.cx < capW || r.mapCap.cy < capH) {
                            r.mapBmp = nullptr;
                            r.mapCap = {RoundUp(capW, 128), RoundUp(capH, 64)};
                            D2D1_BITMAP_PROPERTIES1 mProps{
                                {DXGI_FORMAT_R32G32B32A32_FLOAT, D2D1_ALPHA_MODE_PREMULTIPLIED},
                                96, 96, D2D1_BITMAP_OPTIONS_NONE, nullptr};
                            winrt::check_hresult(r.ctx2d->CreateBitmap(
                                D2D1_SIZE_U{(UINT32)r.mapCap.cx, (UINT32)r.mapCap.cy}, nullptr, 0,
                                &mProps, r.mapBmp.put()));
                        }
                        D2D1_RECT_U mr{0, 0, (UINT32)capW, (UINT32)capH};
                        winrt::check_hresult(
                            r.mapBmp->CopyFromMemory(&mr, r.mapPixels.data(), (UINT32)capW * 16));
                        r.mapFor = mKey;
                    }
                }
                float effBlurPx = (overrideBlurPct >= 0.0f)
                                      ? ((overrideBlurPct * kMaxBlur / 100.0f) * st.dpiScale)
                                      : blurPx;
                if (effBlurPx > 0.0f) {
                    auto& blur = keep.emplace_back(
                        GlassEffect(r.ctx2d.get(), kGaussianBlurId, baseImg.get()));
                    SetEffectValue(blur.get(), 0, effBlurPx);
                    SetEffectValue(blur.get(), 2, (UINT32)1);
                    baseImg = EffectOutput(blur.get());
                }
                if (tone.ceiling < 1.0f) {
                    float c = std::max(tone.ceiling, 0.01f);
                    baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), 1.0f / c, 0.0f, true, keep);
                    baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), c, 0.0f, false, keep);
                }
                if (tone.floor > 0.0f) {
                    float room = std::max(1.0f - tone.floor, 0.01f);
                    baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), -1.0f / room, 1.0f / room, true,
                                         keep);
                    baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), -room, 1.0f, false, keep);
                }
                auto buildDialBranch = [&](float scaleMul) -> winrt::com_ptr<ID2D1Image> {
                    if (!useDisp) return baseImg;
                    auto& displace = keep.emplace_back(
                        GlassEffect(r.ctx2d.get(), kDisplacementMapId, baseImg.get()));
                    constexpr UINT32 kPrecision = 0x80000007, k32BitFloat = 5;
                    SetEffectValue(displace.get(), kPrecision, k32BitFloat);
                    displace->SetInput(1, r.mapBmp.get(), TRUE);
                    SetEffectValue(displace.get(), 0, r.mapScale * scaleMul);
                    SetEffectValue(displace.get(), 1, (UINT32)0);
                    SetEffectValue(displace.get(), 2, (UINT32)1);
                    return EffectOutput(displace.get());
                };
                D2D1_POINT_2F dstPt{bx, by};
                D2D1_RECT_F srcRc{srcX, srcY, srcX + bw, srcY + bh};
                float hudDispEff = (float)g_settings.glassDispersion *
                                   (float)g_settings.hudGlassDispersionScale / 100.0f;
                if (useDisp && hudDispEff > 0.05f) {
                    float dFrac = std::clamp(hudDispEff / 100.0f * 0.14f, 0.0f, 0.28f);
                    auto imgR = IsolateGlassChannel(r.ctx2d.get(), buildDialBranch(1.0f + dFrac).get(), 0, keep);
                    auto imgG = IsolateGlassChannel(r.ctx2d.get(), buildDialBranch(1.0f).get(), 1, keep);
                    auto imgB = IsolateGlassChannel(r.ctx2d.get(), buildDialBranch(1.0f - dFrac).get(), 2, keep);
                    r.ctx2d->DrawImage(imgR.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                       D2D1_COMPOSITE_MODE_SOURCE_OVER);
                    r.ctx2d->DrawImage(imgG.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                       D2D1_COMPOSITE_MODE_PLUS);
                    r.ctx2d->DrawImage(imgB.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                       D2D1_COMPOSITE_MODE_PLUS);
                } else {
                    auto img = buildDialBranch(1.0f);
                    r.ctx2d->DrawImage(img.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                       D2D1_COMPOSITE_MODE_SOURCE_OVER);
                }
                if (liquidActive && g_settings.glassGrain > 0) {
                    D2D1_RECT_F grainRc{bx, by, bx + bw, by + bh};
                    DrawGlassGrainOverlay(r.ctx2d.get(), grainRc, g_settings.glassGrain, &r.grainBmp, &r.grainBrush);
                }
                return true;
            };

            if (isDial) {
                r.ctx2d->PushAxisAlignedClip(&monClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                struct PopClipGuard {
                    ID2D1DeviceContext* c;
                    ~PopClipGuard() { c->PopAxisAlignedClip(); }
                } popMonClip{r.ctx2d.get()};

                bool isMutedVol = (st.kind == HudKind::Volume && st.flagOn);
                float val = isMutedVol ? 0.0f : std::clamp(st.displayVal, 0.0f, 1.0f);
                int pctInt =
                    isMutedVol ? 0 : std::clamp((int)std::lround(st.targetVal * 100.0f), 0, 100);

                // Bar Fill Color (crisp unblurred white by default, or Accent / Custom)
                FluentAccentPair fluentAcc = WindowsFluentAccentD2D(light);
                D2D1_COLOR_F activeArcCol = D2DCol(248, 248, 250, 255);
                if (g_settings.hudBarColorMode == HudBarColorMode::Accent) {
                    activeArcCol = fluentAcc.primary;
                    activeArcCol.a = 0.99f;
                } else if (g_settings.hudBarColorMode == HudBarColorMode::Custom) {
                    activeArcCol = D2DCol(248, g_settings.hudBarCustomColor[0],
                                          g_settings.hudBarCustomColor[1],
                                          g_settings.hudBarCustomColor[2]);
                }

                // Unified border helper shared by BOTH outer pipe arch & inner circle (zero clutter!)
                auto makeDialBorderBrush = [&](bool isLightSurface) -> winrt::com_ptr<ID2D1SolidColorBrush> {
                    float opScale = std::clamp(look.borderOpacity / 100.0f, 0.0f, 1.0f);
                    D2D1_COLOR_F col;
                    if (look.border == Border::Custom) {
                        col = D2DCol((BYTE)std::lround(255 * opScale), look.borderColor[0],
                                     look.borderColor[1], look.borderColor[2]);
                    } else if (look.border == Border::Standard) {
                        Color line = MarkColor(fillCol, isLightSurface);
                        col = D2DCol((BYTE)std::lround(line.A * opScale), line.R, line.G, line.B);
                    } else {
                        // macOS Glass adaptive border: crisp dark hairline on pearl-white light
                        // surfaces, luminous glass rim on dark surfaces
                        col = isLightSurface
                                  ? D2DCol((BYTE)std::lround(96 * opScale), 42, 46, 56)
                                  : D2DCol((BYTE)std::lround(145 * opScale), 255, 255, 255);
                    }
                    return r.MakeBrush(col);
                };
                float dialBorderW = (look.border == Border::Mac)
                                        ? std::max(0.85f, look.borderWidth * 0.95f * st.dpiScale)
                                        : std::max(0.95f, look.borderWidth * st.dpiScale);

                // 1. Outer Arc Unfilled Track (Slot 0: explicit Outer Pipe Background Image, never All-in-One)
                BgImageSpec pipeImg = EffectiveDialPipeBgImage();
                if (dialArcWide) {
                    D2D1_LAYER_PARAMETERS1 alp{};
                    alp.contentBounds = {0.0f, 0.0f, (float)W, (float)H};
                    alp.geometricMask = dialArcWide.get();
                    alp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                    alp.maskTransform = id;
                    alp.opacity = 1.0f;
                    alp.layerOptions = D2D1_LAYER_OPTIONS1_NONE;
                    r.ctx2d->PushLayer(&alp, nullptr);
                    {
                        float pipeBlurPct = pipeImg.Active() ? pipeImg.EffectiveBackdropBlur(look.blur) : -1.0f;
                        bool drewGlass = (!pipeImg.Active() || pipeImg.WantBackdropBlur()) &&
                                         drawGlassBackdropIntoCurrentClip(pipeBlurPct);
                        if (auto* pBmp = r.EnsureBgSlot(0, pipeImg, restPillW, restPillH)) {
                            D2D1_RECT_F dstRc{bx, by, bx + bw, by + bh};
                            r.ctx2d->DrawBitmap(pBmp, &dstRc, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR);
                        }
                        BYTE tintA = drewGlass
                                         ? (BYTE)std::clamp((int)fillCol.A + (light ? 72 : 52), 68, 198)
                                         : (BYTE)(light ? 176 : 148);
                        if (pipeImg.Active() && pipeImg.solid) tintA = 0;
                        else if (pipeImg.Active()) tintA = (BYTE)(tintA / 2);
                        if (tintA > 0) {
                            D2D1_COLOR_F trackTint =
                                (look.background == Background::Custom)
                                    ? D2DCol(tintA, fillCol.R, fillCol.G, fillCol.B)
                                    : (light ? D2DCol(tintA, 186, 192, 202)
                                             : D2DCol(tintA, 118, 122, 130));
                            if (auto tb = r.MakeBrush(trackTint)) {
                                D2D1_RECT_F rc{bx - 8.0f, by - 8.0f, bx + bw + 8.0f, by + bh + 8.0f};
                                r.ctx2d->FillRectangle(&rc, tb.get());
                            }
                        }
                    }
                    r.ctx2d->PopLayer();
                }

                // 2. Outer Arc Filled Bar (Slot 1: explicit Active Arc Image, or crisp Solid White / Accent / Custom)
                BgImageSpec arcImg = EffectiveDialArcBgImage();
                if (val > 0.002f) {
                    float arcRevF = std::clamp(st.dialArcReveal, 0.06f, 1.0f);
                    float effStartF = dialMidDeg + (dialStartDeg - dialMidDeg) * arcRevF;
                    float effEndF = dialMidDeg + (dialEndDeg - dialMidDeg) * arcRevF;
                    float fillEnd = effStartF + (effEndF - effStartF) * val;
                    if (auto fillArc = makeArcPath(dialCx, dialCy, dialArcR, effStartF, fillEnd)) {
                        if (arcImg.Active()) {
                            if (auto fillWide = widenPath(fillArc.get(), dialArcW, r.roundStroke.get())) {
                                D2D1_LAYER_PARAMETERS1 flp{};
                                flp.contentBounds = {0.0f, 0.0f, (float)W, (float)H};
                                flp.geometricMask = fillWide.get();
                                flp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                                flp.maskTransform = id;
                                flp.opacity = 1.0f;
                                flp.layerOptions = D2D1_LAYER_OPTIONS1_NONE;
                                r.ctx2d->PushLayer(&flp, nullptr);
                                if (!arcImg.solid) {
                                    if (auto ab = r.MakeBrush(activeArcCol)) {
                                        D2D1_RECT_F rc{bx, by, bx + bw, by + bh};
                                        r.ctx2d->FillRectangle(&rc, ab.get());
                                    }
                                }
                                if (auto* aBmp = r.EnsureBgSlot(1, arcImg, restPillW, restPillH)) {
                                    D2D1_RECT_F dstRc{bx, by, bx + bw, by + bh};
                                    r.ctx2d->DrawBitmap(aBmp, &dstRc, 1.0f,
                                                        D2D1_INTERPOLATION_MODE_LINEAR);
                                }
                                r.ctx2d->PopLayer();
                            }
                        } else if (auto ab = r.MakeBrush(activeArcCol)) {
                            r.ctx2d->DrawGeometry(fillArc.get(), ab.get(), dialArcW,
                                                  r.roundStroke.get());
                        }
                    }
                }

                // 2b. Outer Pipe / Arch Border (drawn AFTER filled bar so the white pipe gets the border!)
                if (dialArcWide && g_settings.hudShowBorder && look.border != Border::None &&
                    look.borderWidth > 0 && look.borderOpacity > 0) {
                    if (auto rb = makeDialBorderBrush(light)) {
                        r.ctx2d->DrawGeometry(dialArcWide.get(), rb.get(), dialBorderW);
                    }
                }

                // 3. Inner Dial Circle (Auto: Black in Dark Mode, Pearl White in Light Mode, or Custom!)
                uint8_t circR = g_settings.hudDialCircleCustom
                                    ? g_settings.hudDialCircleColor[0]
                                    : (light ? 0xF5 : 0x0A);
                uint8_t circG = g_settings.hudDialCircleCustom
                                    ? g_settings.hudDialCircleColor[1]
                                    : (light ? 0xF6 : 0x0A);
                uint8_t circB = g_settings.hudDialCircleCustom
                                    ? g_settings.hudDialCircleColor[2]
                                    : (light ? 0xF8 : 0x0D);
                bool circleIsLight = IsLightColor(circR, circG, circB);
                BgImageSpec discImg = EffectiveDialDiscBgImage();
                float discLum = circleIsLight ? 0.85f : 0.12f;
                int discPx = std::max(32, (int)std::lround(restDialD * 0.415f * 2.0f));
                ID2D1Bitmap1* discBmp =
                    discImg.Active() ? r.EnsureBgSlot(2, discImg, discPx, discPx, &discLum) : nullptr;
                if (discBmp && (discImg.solid || discImg.opacity >= 45)) {
                    circleIsLight = (discLum > 0.54f);
                }
                D2D1_COLOR_F accCol = D2DCol(250, g_settings.hudDialAccentColor[0],
                                             g_settings.hudDialAccentColor[1],
                                             g_settings.hudDialAccentColor[2]);
                auto brAcc = r.MakeBrush(accCol);

                if (dialCircleGeom) {
                    D2D1_LAYER_PARAMETERS1 clp{};
                    clp.contentBounds = {0.0f, 0.0f, (float)W, (float)H};
                    clp.geometricMask = dialCircleGeom.get();
                    clp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                    clp.maskTransform = id;
                    clp.opacity = 1.0f;
                    clp.layerOptions = D2D1_LAYER_OPTIONS1_NONE;
                    r.ctx2d->PushLayer(&clp, nullptr);
                    {
                        if (discBmp) {
                            if (!discImg.solid) {
                                if (discImg.WantBackdropBlur() || g_settings.hudDialCircleBlur) {
                                    float discBlurPct = discImg.WantBackdropBlur()
                                                            ? discImg.EffectiveBackdropBlur(look.blur)
                                                            : -1.0f;
                                    drawGlassBackdropIntoCurrentClip(discBlurPct);
                                }
                                else if (auto cb = r.MakeBrush(D2DCol(220, circR, circG, circB))) {
                                    D2D1_RECT_F rc{bx, by, bx + bw, by + bh};
                                    r.ctx2d->FillRectangle(&rc, cb.get());
                                }
                            }
                            D2D1_RECT_F discRc{dialCx - dialCircleR, dialCy - dialCircleR,
                                               dialCx + dialCircleR, dialCy + dialCircleR};
                            r.ctx2d->DrawBitmap(discBmp, &discRc, 1.0f,
                                                D2D1_INTERPOLATION_MODE_LINEAR);
                            if (!discImg.solid && g_settings.hudDialCircleBlur) {
                                BYTE cAlpha = (BYTE)std::clamp(
                                    g_settings.hudDialCircleOpacity * 110 / 100, 0, 128);
                                if (auto cb = r.MakeBrush(D2DCol(cAlpha, circR, circG, circB))) {
                                    r.ctx2d->FillRectangle(&discRc, cb.get());
                                }
                            }
                        } else if (g_settings.hudDialCircleBlur) {
                            drawGlassBackdropIntoCurrentClip();
                            BYTE cAlpha = (BYTE)std::clamp(
                                g_settings.hudDialCircleOpacity * 255 / 100, 0, 255);
                            if (auto cb = r.MakeBrush(D2DCol(cAlpha, circR, circG, circB))) {
                                D2D1_RECT_F rc{bx, by, bx + bw, by + bh};
                                r.ctx2d->FillRectangle(&rc, cb.get());
                            }
                        } else {
                            if (auto cb = r.MakeBrush(D2DCol(248, circR, circG, circB))) {
                                D2D1_RECT_F rc{bx, by, bx + bw, by + bh};
                                r.ctx2d->FillRectangle(&rc, cb.get());
                            }
                        }

                        // 4. Clock-Style Rotating Tick Wheel & Radial Numbers
                        D2D1_COLOR_F minorCol =
                            circleIsLight ? D2DCol(150, 126, 132, 144) : D2DCol(132, 178, 184, 196);
                        D2D1_COLOR_F scaleNumCol =
                            circleIsLight ? D2DCol(210, 82, 88, 100) : D2DCol(178, 188, 196, 208);

                        auto brScaleNum = r.MakeBrush(scaleNumCol);

                        float curVal100 = val * 100.0f;
                        constexpr float kDegPerUnit = 2.9f;
                        float visHalfDeg = 165.0f;
                        float dialAnimScale = (restDialD > 1.0f) ? std::clamp(dialD / restDialD, 0.25f, 1.35f) : 1.0f;
                        float tickFontPx = std::clamp(restDialD * 0.052f, 8.0f * st.dpiScale,
                                                      13.5f * st.dpiScale);
                        auto tickFmt = r.MakeFont(tickFontPx, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                  DWRITE_TEXT_ALIGNMENT_CENTER, g_settings.fontHud);

                        for (int tv = 0; tv <= 100; tv += 2) {
                            float dDeg = ((float)tv - curVal100) * kDegPerUnit + st.dialSpinDeg;
                            float absD = std::fabs(dDeg);
                            if (absD > visHalfDeg) continue;
                            float angDeg = dialMidDeg + dialTickSign * dDeg;
                            float angRad = angDeg * 0.01745329252f;
                            float ca = std::cos(angRad), sa = std::sin(angRad);
                            bool major = (tv % 10 == 0);

                            // Clean visual gap around the fixed red pointer line so small ticks
                            // never touch or collide with it.
                            if (absD > 5.2f) {
                                float gapFade = std::clamp((absD - 5.2f) / 2.2f, 0.0f, 1.0f);
                                D2D1_COLOR_F tCol = major ? accCol : minorCol;
                                tCol.a *= gapFade;
                                float rOut = dialCircleR * 0.962f;
                                float rIn = major ? (dialCircleR * 0.892f) : (dialCircleR * 0.928f);
                                if (auto penBr = r.MakeBrush(tCol)) {
                                    r.ctx2d->DrawLine({dialCx + ca * rIn, dialCy + sa * rIn},
                                                      {dialCx + ca * rOut, dialCy + sa * rOut},
                                                      penBr.get(),
                                                      major ? std::max(1.55f, dialD * 0.0095f)
                                                            : std::max(1.0f, dialD * 0.0052f),
                                                      r.roundStroke.get());
                                }
                            }
                            if (major && tickFmt && brScaleNum) {
                                float rNum = dialCircleR * 0.778f;
                                float tx = dialCx + ca * rNum;
                                float ty = dialCy + sa * rNum;
                                // Continuous upright orientation relative to the pointer axis
                                // (zero 180-degree flips at 50 or anywhere along the dial!)
                                float rot = angDeg - dialMidDeg;
                                while (rot > 180.0f) rot -= 360.0f;
                                while (rot <= -180.0f) rot += 360.0f;
                                D2D1_MATRIX_3X2_F rotM = D2DRotScale(rot, dialAnimScale, tx, ty);
                                r.ctx2d->SetTransform(&rotM);
                                std::wstring tStr = std::to_wstring(tv);
                                D2D1_RECT_F trc{tx - 20.0f * st.dpiScale, ty - 10.0f * st.dpiScale,
                                                tx + 20.0f * st.dpiScale, ty + 10.0f * st.dpiScale};
                                r.ctx2d->DrawTextW(tStr.c_str(), (UINT32)tStr.size(), tickFmt.get(),
                                                   &trc, brScaleNum.get(),
                                                   D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                                r.ctx2d->SetTransform(&id);
                            }
                        }

                        // 5. Big Center Readout (GPU-scaled at fixed resting font size -> zero glyph shake!)
                        D2D1_COLOR_F bigInk =
                            circleIsLight ? D2DCol(242, 27, 29, 36) : D2DCol(248, 250, 252, 255);
                        if (g_settings.hudInkColorMode == HudInkColorMode::Light) {
                            bigInk = D2DCol(248, 250, 252, 255);
                        } else if (g_settings.hudInkColorMode == HudInkColorMode::Dark) {
                            bigInk = D2DCol(238, 27, 29, 36);
                        } else if (g_settings.hudInkColorMode == HudInkColorMode::Custom) {
                            bigInk = D2DCol(245, g_settings.hudInkCustomColor[0],
                                            g_settings.hudInkCustomColor[1],
                                            g_settings.hudInkCustomColor[2]);
                        }
                        if (isMutedVol) bigInk.a *= 0.65f;

                        if (g_settings.hudShowPercent) {
                            std::wstring bigTxt = std::to_wstring(pctInt);
                            float sizeMult = (pctInt >= 100) ? 0.155f : 0.186f;
                            float baseBigPx = std::clamp(restDialD * sizeMult, 20.0f * st.dpiScale,
                                                         54.0f * st.dpiScale);
                            auto bigFmt = r.MakeFont(baseBigPx, DWRITE_FONT_WEIGHT_NORMAL,
                                                     DWRITE_TEXT_ALIGNMENT_CENTER,
                                                     g_settings.fontDial);
                            auto bigBr = r.MakeBrush(bigInk);
                            if (bigFmt && bigBr) {
                                float restBoxHalfW = (restDialD * 0.415f) * 0.48f;
                                float restBoxHalfH = baseBigPx * 0.72f;
                                D2D1_RECT_F nrc{dialNumCx - restBoxHalfW,
                                                dialNumCy - restBoxHalfH,
                                                dialNumCx + restBoxHalfW,
                                                dialNumCy + restBoxHalfH};
                                bool needScale = std::fabs(dialAnimScale - 1.0f) > 0.002f;
                                if (needScale) {
                                    D2D1_MATRIX_3X2_F scM = D2DScale(dialAnimScale, dialAnimScale,
                                                                     dialNumCx, dialNumCy);
                                    r.ctx2d->SetTransform(&scM);
                                }
                                r.ctx2d->DrawTextW(bigTxt.c_str(), (UINT32)bigTxt.size(),
                                                   bigFmt.get(), &nrc, bigBr.get(),
                                                   D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                                if (needScale) r.ctx2d->SetTransform(&id);
                            }
                        }
                    }
                    r.ctx2d->PopLayer();

                    // Optional Inner Dial Circle Border (shares unified Border Style/Color/Thickness/Opacity!)
                    if (g_settings.hudDialCircleBorder && look.border != Border::None &&
                        look.borderWidth > 0 && look.borderOpacity > 0) {
                        if (auto bBr = makeDialBorderBrush(circleIsLight)) {
                            r.ctx2d->DrawGeometry(dialCircleGeom.get(), bBr.get(), dialBorderW);
                        }
                    }
                }

                // 6. Fixed Center Accent Pointer Notch — drawn OUTSIDE the circle clip so
                // ~42% protrudes smoothly past the circle rim with rounded caps on BOTH ends!
                if (brAcc) {
                    float mRad = dialMidDeg * 0.01745329252f;
                    float mca = std::cos(mRad), msa = std::sin(mRad);
                    float nrIn = dialCircleR * 0.895f;
                    float nrOut = dialCircleR * 1.072f;
                    r.ctx2d->DrawLine({dialCx + mca * nrIn, dialCy + msa * nrIn},
                                      {dialCx + mca * nrOut, dialCy + msa * nrOut}, brAcc.get(),
                                      std::max(2.6f * st.dpiScale, dialD * 0.0165f),
                                      r.roundStroke.get());
                }

                // Hit regions (circular hit-testing is enforced in WM_NCHITTEST & WM_LBUTTONDOWN)
                float mutR = dialCircleR * 0.30f;
                st.iconRect = {(LONG)(dialNumCx - mutR), (LONG)(dialNumCy - mutR),
                               (LONG)(dialNumCx + mutR), (LONG)(dialNumCy + mutR)};
                st.sliderRect = {(LONG)bx, (LONG)by, (LONG)(bx + bw), (LONG)(by + bh)};
            } else {
            D2D1_LAYER_PARAMETERS1 lp{};
            lp.contentBounds = {0.0f, 0.0f, (float)W, (float)H};
            lp.geometricMask = bodyGeom.get();
            lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
            lp.maskTransform = id;
            lp.opacity = 1.0f;
            lp.opacityBrush = nullptr;
            lp.layerOptions = D2D1_LAYER_OPTIONS1_NONE;
            r.ctx2d->PushLayer(&lp, nullptr);
            {
                struct PopLayerGuard {
                    ID2D1DeviceContext* c;
                    ~PopLayerGuard() { c->PopLayer(); }
                } popOuter{r.ctx2d.get()};

                BgImageSpec hudImgPre = EffectiveHudBgImage();
                bool wantHudBackdrop =
                    hasBackdrop && (look.background != Background::None) &&
                    (!hudImgPre.Active() || hudImgPre.WantBackdropBlur());
                if (wantHudBackdrop) {
                    auto& crop =
                        keep.emplace_back(GlassEffect(r.ctx2d.get(), kCropId, r.behindBmp.get()));
                    struct {
                        float left, top, right, bottom;
                    } cropRect{(float)valid.left, (float)valid.top, (float)valid.right,
                               (float)valid.bottom};
                    SetEffectValue(crop.get(), 0, cropRect);
                    SetEffectValue(crop.get(), 1, (UINT32)1);
                    auto& border = keep.emplace_back(
                        GlassEffect(r.ctx2d.get(), kBorderId, EffectOutput(crop.get()).get()));
                    auto baseImg = EffectOutput(border.get());

                    float srcX = ((float)drawX + bx) - (float)r.lastCaptureAround.left;
                    float srcY = ((float)drawY + by) - (float)r.lastCaptureAround.top;

                    bool liquidActive = !hudImgPre.Active() && gp.style != GlassStyle::Off;
                    bool useDisp = liquidActive && gp.strength > 0.0f;
                    if (liquidActive && g_settings.glassVibrancy > 100) {
                        baseImg = ApplyGlassVibrancy(r.ctx2d.get(), baseImg.get(),
                                                     g_settings.glassVibrancy, keep);
                    }
                    if (useDisp) {
                        LONG capW = r.lastCaptureAround.right - r.lastCaptureAround.left;
                        LONG capH = r.lastCaptureAround.bottom - r.lastCaptureAround.top;
                        std::array<float, 11> mKey{(float)capW,
                                                   (float)capH,
                                                   srcX,
                                                   srcY,
                                                   bw,
                                                   bh,
                                                   radiusPx,
                                                   st.dpiScale,
                                                   (float)gp.style,
                                                   gp.depth,
                                                   gp.strength};
                        if (!r.mapBmp || r.mapFor != mKey) {
                            r.mapScale = BuildGlassMap(r.mapPixels, capW, capH, srcX, srcY, bw, bh,
                                                       radiusPx, st.dpiScale, gp);
                            if (!r.mapBmp || r.mapCap.cx < capW || r.mapCap.cy < capH) {
                                r.mapBmp = nullptr;
                                r.mapCap = {RoundUp(capW, 128), RoundUp(capH, 64)};
                                D2D1_BITMAP_PROPERTIES1 mProps{
                                    {DXGI_FORMAT_R32G32B32A32_FLOAT, D2D1_ALPHA_MODE_PREMULTIPLIED},
                                    96, 96, D2D1_BITMAP_OPTIONS_NONE, nullptr};
                                winrt::check_hresult(r.ctx2d->CreateBitmap(
                                    D2D1_SIZE_U{(UINT32)r.mapCap.cx, (UINT32)r.mapCap.cy}, nullptr,
                                    0, &mProps, r.mapBmp.put()));
                            }
                            D2D1_RECT_U mr{0, 0, (UINT32)capW, (UINT32)capH};
                            winrt::check_hresult(r.mapBmp->CopyFromMemory(
                                &mr, r.mapPixels.data(), (UINT32)capW * 16));
                            r.mapFor = mKey;
                        }
                    }

                    float stdBlurPx = hudImgPre.Active()
                                          ? ((hudImgPre.EffectiveBackdropBlur(look.blur) * kMaxBlur / 100.0f) * st.dpiScale)
                                          : blurPx;
                    if (stdBlurPx > 0.0f) {
                        auto& blur = keep.emplace_back(
                            GlassEffect(r.ctx2d.get(), kGaussianBlurId, baseImg.get()));
                        SetEffectValue(blur.get(), 0, stdBlurPx);
                        SetEffectValue(blur.get(), 2, (UINT32)1);
                        baseImg = EffectOutput(blur.get());
                    }
                    if (tone.ceiling < 1.0f) {
                        float c = std::max(tone.ceiling, 0.01f);
                        baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), 1.0f / c, 0.0f, true, keep);
                        baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), c, 0.0f, false, keep);
                    }
                    if (tone.floor > 0.0f) {
                        float room = std::max(1.0f - tone.floor, 0.01f);
                        baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), -1.0f / room, 1.0f / room,
                                             true, keep);
                        baseImg = ColorScale(r.ctx2d.get(), baseImg.get(), -room, 1.0f, false, keep);
                    }
                    auto buildStdHudBranch = [&](float scaleMul) -> winrt::com_ptr<ID2D1Image> {
                        if (!useDisp) return baseImg;
                        auto& displace = keep.emplace_back(
                            GlassEffect(r.ctx2d.get(), kDisplacementMapId, baseImg.get()));
                        constexpr UINT32 kPrecision = 0x80000007, k32BitFloat = 5;
                        SetEffectValue(displace.get(), kPrecision, k32BitFloat);
                        displace->SetInput(1, r.mapBmp.get(), TRUE);
                        SetEffectValue(displace.get(), 0, r.mapScale * scaleMul);
                        SetEffectValue(displace.get(), 1, (UINT32)0);
                        SetEffectValue(displace.get(), 2, (UINT32)1);
                        return EffectOutput(displace.get());
                    };

                    D2D1_POINT_2F dstPt{bx, by};
                    D2D1_RECT_F srcRc{srcX, srcY, srcX + bw, srcY + bh};
                    float hudDispEff = (float)g_settings.glassDispersion *
                                       (float)g_settings.hudGlassDispersionScale / 100.0f;
                    if (useDisp && hudDispEff > 0.05f) {
                        float dFrac = std::clamp(hudDispEff / 100.0f * 0.14f, 0.0f, 0.28f);
                        auto imgR = IsolateGlassChannel(r.ctx2d.get(), buildStdHudBranch(1.0f + dFrac).get(), 0, keep);
                        auto imgG = IsolateGlassChannel(r.ctx2d.get(), buildStdHudBranch(1.0f).get(), 1, keep);
                        auto imgB = IsolateGlassChannel(r.ctx2d.get(), buildStdHudBranch(1.0f - dFrac).get(), 2, keep);
                        r.ctx2d->DrawImage(imgR.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                           D2D1_COMPOSITE_MODE_SOURCE_OVER);
                        r.ctx2d->DrawImage(imgG.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                           D2D1_COMPOSITE_MODE_PLUS);
                        r.ctx2d->DrawImage(imgB.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                           D2D1_COMPOSITE_MODE_PLUS);
                    } else {
                        auto img = buildStdHudBranch(1.0f);
                        r.ctx2d->DrawImage(img.get(), &dstPt, &srcRc, D2D1_INTERPOLATION_MODE_LINEAR,
                                           D2D1_COMPOSITE_MODE_SOURCE_OVER);
                    }
                    if (liquidActive && g_settings.glassGrain > 0) {
                        D2D1_RECT_F grainRc{bx, by, bx + bw, by + bh};
                        DrawGlassGrainOverlay(r.ctx2d.get(), grainRc, g_settings.glassGrain, &r.grainBmp, &r.grainBrush);
                    }
                } else if (look.background != Background::None && !hudImgPre.Active()) {
                    BYTE baseA = (BYTE)std::clamp(std::max(look.opacity, 68) + 18, 72, 236);
                    D2D1_COLOR_F fallback =
                        light ? D2DCol(baseA, 236, 238, 244) : D2DCol(baseA, 28, 29, 34);
                    if (auto brFb = r.MakeBrush(fallback)) {
                        D2D1_RECT_F rc{bx, by, bx + bw, by + bh};
                        r.ctx2d->FillRectangle(&rc, brFb.get());
                    }
                }

                BgImageSpec hudImg = EffectiveHudBgImage();
                float hudBgLum = light ? 0.85f : 0.15f;
                ID2D1Bitmap1* hudBgBmp =
                    hudImg.Active() ? r.EnsureBgSlot(0, hudImg, restPillW, restPillH, &hudBgLum)
                                    : nullptr;
                if (hudBgBmp) {
                    D2D1_RECT_F dstRc{bx, by, bx + bw, by + bh};
                    r.ctx2d->DrawBitmap(hudBgBmp, &dstRc, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR);
                    if (hudImg.solid || hudImg.opacity >= 45) light = (hudBgLum > 0.54f);
                }
                if (look.background != Background::None &&
                    (!hudBgBmp || hudImg.KeepGlassOverlay())) {
                    if (auto tintBr = r.MakeBrush(D2DCol(fillCol.A, fillCol.R, fillCol.G, fillCol.B))) {
                        D2D1_RECT_F rc{bx, by, bx + bw, by + bh};
                        r.ctx2d->FillRectangle(&rc, tintBr.get());
                    }
                }

                if (g_settings.hudShowBorder && look.border == Border::Mac &&
                    g_settings.glowOpacity > 0.0f && g_settings.glowSize > 0.0f && !isWin11Glass) {
                    // Delicate tight iOS/macOS edge refraction sheen (never washes the glass milky)
                    BYTE sheenA = (BYTE)std::clamp(
                        (int)std::lround((light ? 28.0f : 20.0f) * g_settings.glowOpacity), 6, 36);
                    Color sheenRgb{sheenA, 255, 255, 255};
                    if (g_settings.glowCustom) {
                        sheenRgb = {sheenA, g_settings.glowColor[0], g_settings.glowColor[1],
                                    g_settings.glowColor[2]};
                    }
                    float glowPx = std::min(g_settings.glowSize * 0.55f, 5.5f) * st.dpiScale;
                    auto drawGlow = [&](bool horizontal) {
                        float reach = std::clamp(glowPx / (horizontal ? bw : bh), 0.03f, 0.22f);
                        D2D1_GRADIENT_STOP stops[kGlowSteps * 2];
                        int idx = 0;
                        for (auto [off, str] : GlowStops(reach)) {
                            stops[idx].position = off;
                            stops[idx].color = D2DCol((BYTE)std::lround(sheenRgb.A * str),
                                                      sheenRgb.R, sheenRgb.G, sheenRgb.B);
                            idx++;
                        }
                        winrt::com_ptr<ID2D1GradientStopCollection> coll;
                        if (SUCCEEDED(r.ctx2d->CreateGradientStopCollection(
                                stops, kGlowSteps * 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP,
                                coll.put()))) {
                            D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lgp{
                                {bx, by}, horizontal ? D2D1_POINT_2F{bx + bw, by}
                                                     : D2D1_POINT_2F{bx, by + bh}};
                            winrt::com_ptr<ID2D1LinearGradientBrush> gb;
                            if (SUCCEEDED(r.ctx2d->CreateLinearGradientBrush(&lgp, nullptr,
                                                                             coll.get(), gb.put()))) {
                                D2D1_RECT_F rc{bx, by, bx + bw, by + bh};
                                r.ctx2d->FillRectangle(&rc, gb.get());
                            }
                        }
                    };
                    if (g_settings.glowEdges != GlowEdges::Sides) drawGlow(false);
                    if (g_settings.glowEdges != GlowEdges::TopBottom) drawGlow(true);
                }

                // Refined Apple-inspired colors (never harsh pitch-black!)
                D2D1_COLOR_F ink =
                    light ? D2DCol(205, 44, 46, 54) : D2DCol(234, 246, 248, 255);
                if (g_settings.hudInkColorMode == HudInkColorMode::Light) {
                    ink = D2DCol(238, 248, 250, 255);
                } else if (g_settings.hudInkColorMode == HudInkColorMode::Dark) {
                    ink = D2DCol(198, 52, 54, 62);
                } else if (g_settings.hudInkColorMode == HudInkColorMode::Custom) {
                    ink = D2DCol(232, g_settings.hudInkCustomColor[0],
                                 g_settings.hudInkCustomColor[1], g_settings.hudInkCustomColor[2]);
                }
                D2D1_COLOR_F dimInk = ink;
                dimInk.a *= 0.42f;
                D2D1_COLOR_F trackBg =
                    light ? D2DCol(62, 74, 80, 92) : D2DCol(54, 255, 255, 255);

                // Authentic Apple Light & Dark Mode bar fill:
                // macOS & iOS bars keep a crisp white active fill in BOTH Light and Dark Mode
                // (while the frosted pill/track shifts to light silver-gray in Light Mode).
                // Windows 11 Glass uses Windows 11 AccentPalette Light2/Dark1.
                FluentAccentPair fluentAcc = WindowsFluentAccentD2D(light);
                D2D1_COLOR_F activeFill =
                    light ? D2DCol(246, 250, 251, 255) : D2DCol(238, 248, 250, 255);
                if (g_settings.hudBarColorMode == HudBarColorMode::Accent ||
                    (g_settings.hudBarColorMode == HudBarColorMode::Auto && isFluentStyle)) {
                    activeFill = fluentAcc.primary;
                    activeFill.a = 0.98f;
                } else if (g_settings.hudBarColorMode == HudBarColorMode::Custom) {
                    activeFill = D2DCol(242, g_settings.hudBarCustomColor[0],
                                        g_settings.hudBarCustomColor[1],
                                        g_settings.hudBarCustomColor[2]);
                }

                bool isMutedVol = (st.kind == HudKind::Volume && st.flagOn);
                D2D1_COLOR_F fillBarCol =
                    isMutedVol ? (light ? D2DCol(100, 80, 82, 90) : D2DCol(100, 190, 194, 204))
                               : activeFill;
                bool fillIsLight = IsLightColor((BYTE)(fillBarCol.r * 255.0f),
                                                (BYTE)(fillBarCol.g * 255.0f),
                                                (BYTE)(fillBarCol.b * 255.0f));
                // Soft Apple graphite slate over white fill (never harsh #000000!)
                D2D1_COLOR_F overFillInk =
                    fillIsLight ? D2DCol(186, 60, 62, 70) : D2DCol(242, 248, 250, 255);
                if (g_settings.hudInkColorMode == HudInkColorMode::Custom) {
                    bool customLight = IsLightColor(g_settings.hudInkCustomColor[0],
                                                    g_settings.hudInkCustomColor[1],
                                                    g_settings.hudInkCustomColor[2]);
                    if (customLight != fillIsLight) overFillInk = ink;
                }
                D2D1_COLOR_F overFillDim = overFillInk;
                overFillDim.a *= 0.42f;

                float val = std::clamp(st.displayVal, 0.0f, 1.0f);
                if (isMutedVol) val = 0.0f;
                int pctInt = std::clamp((int)std::lround(st.targetVal * 100.0f), 0, 100);
                bool useSegmented = (g_settings.hudBarStyle == HudBarStyle::Segmented) ||
                                    (g_settings.hudBarStyle == HudBarStyle::Auto && isClassic);

                st.iconRect = {};
                st.sliderRect = {};

                auto drawDWriteText = [&](std::wstring const& txt, D2D1_RECT_F rc, float fontPx,
                                          DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align,
                                          D2D1_COLOR_F col) {
                    // Lay out glyphs at steady resting font size & GPU-scale with NO_SNAP so
                    // percentage numbers never shake/jitter during entrance, exit, or spring pulse!
                    float animRatio = (sBase > 0.001f) ? std::clamp(s / sBase, 0.25f, 1.35f) : 1.0f;
                    float steadyFontPx = std::max(6.0f, std::round((fontPx / animRatio) * 4.0f) * 0.25f);
                    auto fmt = r.MakeFont(steadyFontPx, weight, align);
                    auto br = r.MakeBrush(col);
                    if (fmt && br) {
                        float ax = (align == DWRITE_TEXT_ALIGNMENT_LEADING) ? rc.left
                                   : (align == DWRITE_TEXT_ALIGNMENT_TRAILING) ? rc.right
                                                                               : (rc.left + rc.right) * 0.5f;
                        float ay = (rc.top + rc.bottom) * 0.5f;
                        bool needScale = std::fabs(animRatio - 1.0f) > 0.002f;
                        if (needScale) {
                            float inv = 1.0f / animRatio;
                            D2D1_RECT_F restRc{
                                ax + (rc.left - ax) * inv,
                                ay + (rc.top - ay) * inv,
                                ax + (rc.right - ax) * inv,
                                ay + (rc.bottom - ay) * inv};
                            D2D1_MATRIX_3X2_F scM = D2DScale(animRatio, animRatio, ax, ay);
                            r.ctx2d->SetTransform(&scM);
                            r.ctx2d->DrawTextW(txt.c_str(), (UINT32)txt.size(), fmt.get(), &restRc,
                                               br.get(), D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                            r.ctx2d->SetTransform(&id);
                        } else {
                            r.ctx2d->DrawTextW(txt.c_str(), (UINT32)txt.size(), fmt.get(), &rc,
                                               br.get(), D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                        }
                    }
                };

                // One single consistent color for the iOS Vertical / Horizontal speaker/sun
                // icon and percentage number across all bar positions (0%..100%), so it never
                // jumps between white, mid-gray, and dark gray as the fill bar moves past it.
                BgImageSpec hudBarImg = EffectiveHudBarBgImage();
                float hudBarLum = fillIsLight ? 0.90f : 0.15f;
                ID2D1Bitmap1* hudBarBmp =
                    hudBarImg.Active() ? r.EnsureBgSlot(1, hudBarImg, restPillW, restPillH, &hudBarLum)
                                       : nullptr;
                if (hudBarBmp && (hudBarImg.solid || hudBarImg.opacity >= 45)) {
                    fillIsLight = (hudBarLum > 0.54f);
                }
                D2D1_COLOR_F iosUniformInk =
                    (g_settings.hudInkColorMode == HudInkColorMode::Auto)
                        ? ((hudBgBmp || hudBarBmp)
                               ? (light ? D2DCol(228, 34, 36, 44) : D2DCol(242, 246, 248, 255))
                               : D2DCol(244, 134, 138, 148))
                        : ink;
                D2D1_COLOR_F iosUniformDim = iosUniformInk;
                iosUniformDim.a *= 0.44f;

                if (isIosVert) {
                    float fillH = bh * val;
                    float fillTop = by + bh - fillH;
                    st.sliderRect = {(LONG)bx, (LONG)by, (LONG)(bx + bw), (LONG)(by + bh)};
                    float iconCx = bx + bw * 0.5f;
                    float glyphSz = std::clamp(bw * 0.44f, 14.0f * s, 28.0f * s);
                    float iconCy = by + bh - std::max(22.0f * s, bw * 0.52f);
                    st.iconRect = {(LONG)bx, (LONG)(by + bh - std::max(40.0f * s, bw * 0.92f)),
                                   (LONG)(bx + bw), (LONG)(by + bh)};

                    if (fillH > 0.5f) {
                        D2D1_RECT_F fr{bx, fillTop, bx + bw, by + bh + 1.0f};
                        if (hudBarBmp) {
                            if (!hudBarImg.solid) {
                                if (auto fBr = r.MakeBrush(fillBarCol)) r.ctx2d->FillRectangle(&fr, fBr.get());
                            }
                            r.ctx2d->PushAxisAlignedClip(&fr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                            D2D1_RECT_F fullRc{bx, by, bx + bw, by + bh};
                            r.ctx2d->DrawBitmap(hudBarBmp, &fullRc, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR);
                            r.ctx2d->PopAxisAlignedClip();
                        } else if (auto fBr = r.MakeBrush(fillBarCol)) {
                            r.ctx2d->FillRectangle(&fr, fBr.get());
                        }
                        if (auto gl = r.MakeBrush(D2DCol(fillIsLight ? 52 : 82, 255, 255, 255))) {
                            D2D1_RECT_F gr{bx, fillTop, bx + bw,
                                           fillTop + std::max(1.2f, 1.5f * s)};
                            r.ctx2d->FillRectangle(&gr, gl.get());
                        }
                    }

                    if (st.kind == HudKind::Volume) {
                        DrawSpeakerD2D(r, iconCx, iconCy, glyphSz, val, st.flagOn, iosUniformInk,
                                       iosUniformDim);
                    } else {
                        DrawSunD2D(r, iconCx, iconCy, glyphSz, val, iosUniformInk);
                    }

                    if (g_settings.hudShowPercent) {
                        std::wstring txt = isMutedVol ? L"Off" : std::to_wstring(pctInt);
                        float fontPx = std::clamp(bw * 0.25f, 10.0f * s, 16.0f * s);
                        drawDWriteText(txt, {bx, by + 8.0f * s, bx + bw, by + 30.0f * s}, fontPx,
                                       DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER,
                                       iosUniformInk);
                    }
                } else if (isIosHorz) {
                    float fillW = bw * val;
                    float splitX = bx + fillW;
                    st.sliderRect = {(LONG)bx, (LONG)by, (LONG)(bx + bw), (LONG)(by + bh)};
                    float glyphSz = std::clamp(bh * 0.44f, 14.0f * s, 28.0f * s);
                    float iconCx = bx + std::max(22.0f * s, bh * 0.52f);
                    float iconCy = by + bh * 0.5f;
                    st.iconRect = {(LONG)bx, (LONG)by, (LONG)(bx + std::max(40.0f * s, bh * 0.92f)),
                                   (LONG)(by + bh)};

                    if (fillW > 0.5f) {
                        D2D1_RECT_F fr{bx, by, splitX, by + bh};
                        if (hudBarBmp) {
                            if (!hudBarImg.solid) {
                                if (auto fBr = r.MakeBrush(fillBarCol)) r.ctx2d->FillRectangle(&fr, fBr.get());
                            }
                            r.ctx2d->PushAxisAlignedClip(&fr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                            D2D1_RECT_F fullRc{bx, by, bx + bw, by + bh};
                            r.ctx2d->DrawBitmap(hudBarBmp, &fullRc, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR);
                            r.ctx2d->PopAxisAlignedClip();
                        } else if (auto fBr = r.MakeBrush(fillBarCol)) {
                            r.ctx2d->FillRectangle(&fr, fBr.get());
                        }
                        if (auto sh = r.MakeBrush(D2DCol(fillIsLight ? 32 : 48, 255, 255, 255))) {
                            D2D1_RECT_F sr{bx, by, splitX, by + bh * 0.42f};
                            r.ctx2d->FillRectangle(&sr, sh.get());
                        }
                    }

                    if (st.kind == HudKind::Volume) {
                        DrawSpeakerD2D(r, iconCx, iconCy, glyphSz, val, st.flagOn, iosUniformInk,
                                       iosUniformDim);
                    } else {
                        DrawSunD2D(r, iconCx, iconCy, glyphSz, val, iosUniformInk);
                    }

                    if (g_settings.hudShowPercent) {
                        std::wstring txt =
                            isMutedVol ? L"Off" : (std::to_wstring(pctInt) + L"%");
                        float fontPx = std::clamp(bh * 0.27f, 10.5f * s, 16.0f * s);
                        drawDWriteText(txt, {bx + bw - 58.0f * s, by, bx + bw - 14.0f * s, by + bh},
                                       fontPx, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_TRAILING, iosUniformInk);
                    }
                } else if (!isClassic) {
                    float iconAreaW = std::max(38.0f * s, bh * 0.88f);
                    float iconCx = bx + iconAreaW * 0.54f;
                    float iconCy = by + bh * 0.5f;
                    float glyphSz = std::clamp(bh * 0.42f, 14.0f * s, 26.0f * s);
                    st.iconRect = {(LONG)bx, (LONG)by, (LONG)(bx + iconAreaW), (LONG)(by + bh)};

                    if (st.hoverIcon && g_settings.hudInteractive &&
                        (st.kind == HudKind::Volume || st.kind == HudKind::Mic)) {
                        if (auto hb = r.MakeBrush(light ? D2DCol(22, 0, 0, 0)
                                                        : D2DCol(28, 255, 255, 255))) {
                            D2D1_ELLIPSE he{{iconCx, iconCy}, glyphSz * 0.72f, glyphSz * 0.72f};
                            r.ctx2d->FillEllipse(&he, hb.get());
                        }
                    }

                    if (st.kind == HudKind::Volume) {
                        DrawSpeakerD2D(r, iconCx, iconCy, glyphSz, val, st.flagOn, ink, dimInk);
                    } else if (st.kind == HudKind::Brightness) {
                        DrawSunD2D(r, iconCx, iconCy, glyphSz, val, ink);
                    } else if (st.kind == HudKind::Mic) {
                        DrawMicD2D(r, iconCx, iconCy, glyphSz, st.flagOn, ink);
                    } else if (st.kind == HudKind::Desktop) {
                        // Drawn centered together with the desktop name and dots below
                    } else {
                        DrawLockD2D(r, iconCx, iconCy, glyphSz, st.kind == HudKind::CapsLock,
                                    st.flagOn, ink);
                    }

                    if (isSliderKind) {
                        float rightPad = g_settings.hudShowPercent
                                             ? (isWin11Glass ? (40.0f * s) : (52.0f * s))
                                             : (isWin11Glass ? (18.0f * s) : (20.0f * s));
                        float trackX = bx + iconAreaW + (isWin11Glass ? 2.0f : 4.0f) * s;
                        float trackW = std::max(44.0f * s, (bx + bw - rightPad) - trackX);
                        float trackH = isWin11Glass
                                           ? (4.2f + 1.4f * st.hoverExpand) * s
                                           : (6.5f + 2.5f * st.hoverExpand) * s;
                        float trackY = iconCy - trackH * 0.5f;
                        st.sliderRect = {(LONG)(trackX - 6.0f * s), (LONG)(by + 4.0f * s),
                                         (LONG)(trackX + trackW + 6.0f * s),
                                         (LONG)(by + bh - 4.0f * s)};

                        if (useSegmented) {
                            constexpr int kSegs = 16;
                            float gap = 2.0f * s;
                            float segW = (trackW - gap * (kSegs - 1)) / kSegs;
                            float litSegs = val * kSegs;
                            auto bgBr = r.MakeBrush(trackBg);
                            for (int i = 0; i < kSegs; i++) {
                                float sx = trackX + i * (segW + gap);
                                float frac = std::clamp(litSegs - i, 0.0f, 1.0f);
                                D2D1_ROUNDED_RECT sr{{sx, trackY, sx + segW, trackY + trackH},
                                                     1.6f * s, 1.6f * s};
                                if (bgBr) r.ctx2d->FillRoundedRectangle(&sr, bgBr.get());
                                if (frac > 0.02f) {
                                    D2D1_COLOR_F sc = fillBarCol;
                                    sc.a *= frac;
                                    if (auto fgBr = r.MakeBrush(sc)) {
                                        r.ctx2d->FillRoundedRectangle(&sr, fgBr.get());
                                    }
                                }
                            }
                        } else {
                            auto trackGeom =
                                r.MakeCapsuleGeometry(trackX, trackY, trackW, trackH, trackH * 0.5f);
                            D2D1_COLOR_F tBg =
                                isWin11Glass
                                    ? (light ? D2DCol(46, 0, 0, 0) : D2DCol(64, 255, 255, 255))
                                    : trackBg;
                            if (auto trBr = r.MakeBrush(tBg)) {
                                r.ctx2d->FillGeometry(trackGeom.get(), trBr.get());
                            }
                            float fillW = trackW * val;
                            if (fillW > 0.5f) {
                                D2D1_LAYER_PARAMETERS1 tlp{};
                                tlp.contentBounds = {trackX, trackY, trackX + trackW,
                                                     trackY + trackH};
                                tlp.geometricMask = trackGeom.get();
                                tlp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                                tlp.maskTransform = id;
                                tlp.opacity = 1.0f;
                                r.ctx2d->PushLayer(&tlp, nullptr);
                                float drawW = std::max(fillW, trackH);
                                D2D1_ROUNDED_RECT fr{{trackX, trackY, trackX + drawW,
                                                      trackY + trackH},
                                                     trackH * 0.5f, trackH * 0.5f};
                                if (hudBarBmp) {
                                    D2D1_RECT_F clipF{trackX, trackY, trackX + drawW, trackY + trackH};
                                    if (!hudBarImg.solid) {
                                        if (auto flBr = r.MakeBrush(fillBarCol)) {
                                            r.ctx2d->FillRoundedRectangle(&fr, flBr.get());
                                        }
                                    }
                                    r.ctx2d->PushAxisAlignedClip(&clipF, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                                    D2D1_RECT_F trFull{trackX, trackY, trackX + trackW, trackY + trackH};
                                    r.ctx2d->DrawBitmap(hudBarBmp, &trFull, 1.0f,
                                                        D2D1_INTERPOLATION_MODE_LINEAR);
                                    r.ctx2d->PopAxisAlignedClip();
                                } else if (auto flBr = r.MakeBrush(fillBarCol)) {
                                    r.ctx2d->FillRoundedRectangle(&fr, flBr.get());
                                }
                                if (!light && !isMutedVol && !isWin11Glass) {
                                    if (auto sh = r.MakeBrush(D2DCol(50, 255, 255, 255))) {
                                        D2D1_RECT_F sr{trackX, trackY, trackX + fillW,
                                                       trackY + trackH * 0.42f};
                                        r.ctx2d->FillRectangle(&sr, sh.get());
                                    }
                                }
                                r.ctx2d->PopLayer();
                            }

                            // Authentic Windows 11 OSD stays clean at rest; sleek Fluent thumb
                            // fades in smoothly on hover/drag for interactive scrubbing.
                            if (g_settings.hudInteractive &&
                                (st.hoverExpand > 0.05f || st.draggingSlider)) {
                                float e = st.draggingSlider ? 1.0f : st.hoverExpand;
                                if (isWin11Glass) {
                                    float outerR = (6.8f * e) * s;
                                    float innerR = (3.8f * e) * s;
                                    float kx = std::clamp(trackX + fillW, trackX + outerR * 0.6f,
                                                          trackX + trackW - outerR * 0.6f);
                                    if (auto kOuter = r.MakeBrush(
                                            light ? D2DCol((BYTE)(250 * e), 255, 255, 255)
                                                  : D2DCol((BYTE)(248 * e), 68, 70, 78))) {
                                        D2D1_ELLIPSE ke{{kx, iconCy}, outerR, outerR};
                                        r.ctx2d->FillEllipse(&ke, kOuter.get());
                                    }
                                    D2D1_COLOR_F ic = fillBarCol;
                                    ic.a *= e;
                                    if (auto kInner = r.MakeBrush(ic)) {
                                        D2D1_ELLIPSE ke{{kx, iconCy}, innerR, innerR};
                                        r.ctx2d->FillEllipse(&ke, kInner.get());
                                    }
                                } else {
                                    float knobR = (6.6f * e) * s;
                                    float kx = std::clamp(trackX + fillW, trackX + knobR * 0.5f,
                                                          trackX + trackW - knobR * 0.5f);
                                    if (auto kSh = r.MakeBrush(D2DCol((BYTE)(64 * e), 0, 0, 0))) {
                                        D2D1_ELLIPSE ke{{kx, iconCy + 1.0f * s}, knobR, knobR};
                                        r.ctx2d->FillEllipse(&ke, kSh.get());
                                    }
                                    if (auto kFl = r.MakeBrush(
                                            D2DCol((BYTE)(255 * e), 255, 255, 255))) {
                                        D2D1_ELLIPSE ke{{kx, iconCy}, knobR, knobR};
                                        r.ctx2d->FillEllipse(&ke, kFl.get());
                                    }

                                }
                            }
                        }

                        if (g_settings.hudShowPercent) {
                            std::wstring txt =
                                isWin11Glass
                                    ? std::to_wstring(isMutedVol ? 0 : pctInt)
                                    : (isMutedVol ? L"Off" : (std::to_wstring(pctInt) + L"%"));
                            drawDWriteText(txt, {trackX + trackW + 4.0f * s, by,
                                                 bx + bw - (isWin11Glass ? 13.0f : 14.0f) * s,
                                                 by + bh},
                                           (isWin11Glass ? 13.0f : 12.5f) * s,
                                           DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                           DWRITE_TEXT_ALIGNMENT_TRAILING,
                                           isMutedVol ? dimInk : ink);
                        }
                    } else if (st.kind == HudKind::Desktop) {
                        std::wstring lbl = st.desktopName.empty()
                                               ? (L"Desktop " + std::to_wstring(st.desktopIndex))
                                               : st.desktopName;
                        bool showDots = st.desktopCount > 1 && st.desktopCount <= 8;
                        float fontPx = 13.5f * s;
                        float dGlyph = std::clamp(bh * 0.39f, 15.0f * s, 21.0f * s);
                        float dIconW = dGlyph * 0.88f;
                        float gap = 8.0f * s;
                        float maxTextW = std::max(32.0f * s, bw - dIconW - gap - 28.0f * s);
                        float textW = std::min(
                            maxTextW, r.MeasureTextWidth(lbl, fontPx, DWRITE_FONT_WEIGHT_SEMI_BOLD));
                        float rowW = dIconW + gap + textW;
                        float rowStartX = bx + (bw - rowW) * 0.5f;
                        float rowCy = showDots ? (by + bh * 0.38f) : (by + bh * 0.5f);

                        DrawDesktopD2D(r, rowStartX + dIconW * 0.5f, rowCy + 0.5f * s, dGlyph, ink,
                                       dimInk);
                        float textX = rowStartX + dIconW + gap;
                        drawDWriteText(lbl,
                                       {textX, rowCy - 12.0f * s, bx + bw - 12.0f * s,
                                        rowCy + 12.0f * s},
                                       fontPx, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_LEADING, ink);
                        if (showDots) {
                            float dotR = 2.4f * s, dotGap = 5.0f * s;
                            float totalW =
                                st.desktopCount * (dotR * 2.0f) + (st.desktopCount - 1) * dotGap;
                            float dx = bx + (bw - totalW) * 0.5f + dotR;
                            float dy = by + bh - 10.0f * s;
                            auto brOn = r.MakeBrush(activeFill);
                            auto brOff = r.MakeBrush(dimInk);
                            for (int i = 1; i <= st.desktopCount; i++) {
                                D2D1_ELLIPSE de{{dx + (i - 1) * (dotR * 2.0f + dotGap), dy}, dotR,
                                                dotR};
                                auto* bUse = (i == st.desktopIndex) ? brOn.get() : brOff.get();
                                if (bUse) r.ctx2d->FillEllipse(&de, bUse);
                            }
                        }
                    } else {
                        std::wstring lbl;
                        bool activeDot = false;
                        D2D1_COLOR_F dotCol = D2DCol(240, 52, 199, 89);
                        if (st.kind == HudKind::Mic) {
                            lbl = st.flagOn ? L"Mic Muted" : L"Mic Active";
                            activeDot = true;
                            if (st.flagOn) dotCol = D2DCol(240, 255, 69, 58);
                        } else if (st.kind == HudKind::CapsLock) {
                            lbl = st.flagOn ? L"Caps Lock On" : L"Caps Lock Off";
                            activeDot = st.flagOn;
                        } else {
                            lbl = st.flagOn ? L"Num Lock On" : L"Num Lock Off";
                            activeDot = st.flagOn;
                        }
                        drawDWriteText(lbl, {bx + iconAreaW + 2.0f * s, by, bx + bw - 24.0f * s,
                                             by + bh},
                                       13.0f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_LEADING, ink);
                        if (auto dBr = r.MakeBrush(activeDot ? dotCol : dimInk)) {
                            D2D1_ELLIPSE de{{bx + bw - 16.0f * s, iconCy}, 3.5f * s, 3.5f * s};
                            r.ctx2d->FillEllipse(&de, dBr.get());
                        }
                    }
                } else {
                    float minSide = std::min(bw, bh);
                    float iconCx = bx + bw * 0.5f;
                    float iconCy = by + bh * 0.41f;
                    float glyphSz = std::clamp(minSide * 0.35f, 30.0f * s, 88.0f * s);
                    st.iconRect = {(LONG)(iconCx - glyphSz * 0.6f), (LONG)(iconCy - glyphSz * 0.6f),
                                   (LONG)(iconCx + glyphSz * 0.6f),
                                   (LONG)(iconCy + glyphSz * 0.6f)};

                    if (st.kind == HudKind::Volume) {
                        DrawSpeakerD2D(r, iconCx, iconCy, glyphSz, val, st.flagOn, ink, dimInk);
                    } else if (st.kind == HudKind::Brightness) {
                        DrawSunD2D(r, iconCx, iconCy, glyphSz, val, ink);
                    } else if (st.kind == HudKind::Mic) {
                        DrawMicD2D(r, iconCx, iconCy, glyphSz, st.flagOn, ink);
                    } else if (st.kind == HudKind::Desktop) {
                        DrawDesktopD2D(r, iconCx, iconCy, glyphSz * 0.92f, ink, dimInk);
                    } else {
                        DrawLockD2D(r, iconCx, iconCy, glyphSz, st.kind == HudKind::CapsLock,
                                    st.flagOn, ink);
                    }

                    if (isSliderKind) {
                        float barPadX = std::max(14.0f * s, bw * 0.11f);
                        float barW = bw - barPadX * 2.0f;
                        float barH = 7.0f * s;
                        float barX = bx + barPadX;
                        float barY = by + bh - std::max(22.0f * s, bh * 0.15f);
                        st.sliderRect = {(LONG)(barX - 4.0f * s), (LONG)(barY - 8.0f * s),
                                         (LONG)(barX + barW + 4.0f * s),
                                         (LONG)(barY + barH + 8.0f * s)};

                        if (useSegmented) {
                            constexpr int kSegs = 16;
                            float gap = 2.0f * s;
                            float segW = (barW - gap * (kSegs - 1)) / kSegs;
                            float litSegs = val * kSegs;
                            auto bgBr = r.MakeBrush(trackBg);
                            for (int i = 0; i < kSegs; i++) {
                                float sx = barX + i * (segW + gap);
                                float frac = std::clamp(litSegs - i, 0.0f, 1.0f);
                                D2D1_ROUNDED_RECT sr{{sx, barY, sx + segW, barY + barH}, 1.6f * s,
                                                     1.6f * s};
                                if (bgBr) r.ctx2d->FillRoundedRectangle(&sr, bgBr.get());
                                if (frac > 0.02f) {
                                    D2D1_COLOR_F sc = fillBarCol;
                                    sc.a *= frac;
                                    if (auto fgBr = r.MakeBrush(sc)) {
                                        r.ctx2d->FillRoundedRectangle(&sr, fgBr.get());
                                    }
                                }
                            }
                        } else {
                            auto trGeom =
                                r.MakeCapsuleGeometry(barX, barY, barW, barH, barH * 0.5f);
                            if (auto bgBr = r.MakeBrush(trackBg)) {
                                r.ctx2d->FillGeometry(trGeom.get(), bgBr.get());
                            }
                            float fw = barW * val;
                            if (fw > 0.5f) {
                                D2D1_LAYER_PARAMETERS1 tlp{};
                                tlp.contentBounds = {barX, barY, barX + barW, barY + barH};
                                tlp.geometricMask = trGeom.get();
                                tlp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                                tlp.maskTransform = id;
                                tlp.opacity = 1.0f;
                                r.ctx2d->PushLayer(&tlp, nullptr);
                                D2D1_ROUNDED_RECT fr{{barX, barY, barX + std::max(fw, barH),
                                                      barY + barH},
                                                     barH * 0.5f, barH * 0.5f};
                                if (hudBarBmp) {
                                    if (!hudBarImg.solid) {
                                        if (auto fgBr = r.MakeBrush(fillBarCol)) {
                                            r.ctx2d->FillRoundedRectangle(&fr, fgBr.get());
                                        }
                                    }
                                    r.ctx2d->PushAxisAlignedClip(&fr.rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                                    D2D1_RECT_F brFull{barX, barY, barX + barW, barY + barH};
                                    r.ctx2d->DrawBitmap(hudBarBmp, &brFull, 1.0f,
                                                        D2D1_INTERPOLATION_MODE_LINEAR);
                                    r.ctx2d->PopAxisAlignedClip();
                                } else if (auto fgBr = r.MakeBrush(fillBarCol)) {
                                    r.ctx2d->FillRoundedRectangle(&fr, fgBr.get());
                                }
                                r.ctx2d->PopLayer();
                            }
                        }

                        if (g_settings.hudShowPercent) {
                            std::wstring txt =
                                isMutedVol ? L"Muted" : (std::to_wstring(pctInt) + L"%");
                            drawDWriteText(txt, {bx, barY - 22.0f * s, bx + bw, barY - 4.0f * s},
                                           12.0f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                           DWRITE_TEXT_ALIGNMENT_CENTER, dimInk);
                        }
                    } else {
                        std::wstring lbl;
                        if (st.kind == HudKind::Desktop) {
                            lbl = st.desktopName.empty()
                                      ? (L"Desktop " + std::to_wstring(st.desktopIndex))
                                      : st.desktopName;
                        } else if (st.kind == HudKind::Mic) {
                            lbl = st.flagOn ? L"Mic Muted" : L"Mic Active";
                        } else if (st.kind == HudKind::CapsLock) {
                            lbl = st.flagOn ? L"Caps Lock On" : L"Caps Lock Off";
                        } else {
                            lbl = st.flagOn ? L"Num Lock On" : L"Num Lock Off";
                        }
                        drawDWriteText(lbl, {bx + 10.0f * s, by + bh - 42.0f * s,
                                             bx + bw - 10.0f * s, by + bh - 20.0f * s},
                                       13.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_CENTER, ink);
                        if (st.kind == HudKind::Desktop && st.desktopCount > 1 &&
                            st.desktopCount <= 8) {
                            float dotR = 2.6f * s, dotGap = 4.8f * s;
                            float totalW =
                                st.desktopCount * (dotR * 2.0f) + (st.desktopCount - 1) * dotGap;
                            float dx = bx + (bw - totalW) * 0.5f + dotR;
                            float dy = by + bh - 14.0f * s;
                            auto brOn = r.MakeBrush(activeFill);
                            auto brOff = r.MakeBrush(dimInk);
                            for (int i = 1; i <= st.desktopCount; i++) {
                                D2D1_ELLIPSE de{{dx + (i - 1) * (dotR * 2.0f + dotGap), dy}, dotR,
                                                dotR};
                                auto* bUse = (i == st.desktopIndex) ? brOn.get() : brOff.get();
                                if (bUse) r.ctx2d->FillEllipse(&de, bUse);
                            }
                        }
                    }
                }
            }

            // 3. Auto-adjusting authentic iOS / macOS Liquid Glass border rim (respects Show Border, Width & Opacity!)
            if (g_settings.hudShowBorder && look.border != Border::None &&
                look.borderWidth > 0 && look.borderOpacity > 0) {
                float opScale = std::clamp(look.borderOpacity / 100.0f, 0.0f, 1.0f);
                float bwPx = (look.border == Border::Mac)
                                 ? std::max(0.85f, look.borderWidth * 0.90f * st.dpiScale)
                                 : std::max(1.0f, look.borderWidth * st.dpiScale);
                if (look.border == Border::Mac) {
                    auto outerGeom = r.MakeOverlayGeometry(bx + 0.4f, by + 0.4f, bw - 0.8f,
                                                           bh - 0.8f, effRound);
                    if (auto darkHair = r.MakeBrush(
                            light ? D2DCol((BYTE)std::lround(36 * opScale), 0, 0, 0)
                                  : D2DCol((BYTE)std::lround(64 * opScale), 0, 0, 0))) {
                        r.ctx2d->DrawGeometry(outerGeom.get(), darkHair.get(),
                                              std::max(0.8f, 0.85f * st.dpiScale));
                    }
                    float inset = std::max(0.85f, bwPx * 0.55f + 0.45f * st.dpiScale);
                    auto rimGeom = r.MakeOverlayGeometry(bx + inset, by + inset, bw - inset * 2.0f,
                                                         bh - inset * 2.0f, effRound);
                    if (isWin11Glass) {
                        if (auto fRim = r.MakeBrush(
                                light ? D2DCol((BYTE)std::lround(38 * opScale), 0, 0, 0)
                                      : D2DCol((BYTE)std::lround(52 * opScale), 255, 255, 255))) {
                            r.ctx2d->DrawGeometry(rimGeom.get(), fRim.get(), bwPx);
                        }
                    } else {
                        auto scA = [opScale](int a) -> BYTE {
                            return (BYTE)std::clamp((int)std::lround(a * opScale), 0, 255);
                        };
                        D2D1_GRADIENT_STOP stops[5] = {
                            {0.00f, light ? D2DCol(scA(175), 255, 255, 255) : D2DCol(scA(105), 255, 255, 255)},
                            {0.26f, light ? D2DCol(scA(70), 255, 255, 255) : D2DCol(scA(38), 255, 255, 255)},
                            {0.50f, light ? D2DCol(scA(18), 255, 255, 255) : D2DCol(scA(10), 255, 255, 255)},
                            {0.76f, light ? D2DCol(scA(46), 255, 255, 255) : D2DCol(scA(28), 255, 255, 255)},
                            {1.00f, light ? D2DCol(scA(108), 255, 255, 255) : D2DCol(scA(66), 255, 255, 255)},
                        };
                        winrt::com_ptr<ID2D1GradientStopCollection> coll;
                        if (SUCCEEDED(r.ctx2d->CreateGradientStopCollection(
                                stops, 5, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, coll.put()))) {
                            D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lgp{{bx, by}, {bx + bw, by + bh}};
                            winrt::com_ptr<ID2D1LinearGradientBrush> rimBr;
                            if (SUCCEEDED(r.ctx2d->CreateLinearGradientBrush(&lgp, nullptr,
                                                                             coll.get(),
                                                                             rimBr.put()))) {
                                r.ctx2d->DrawGeometry(rimGeom.get(), rimBr.get(), bwPx);
                            }
                        }
                    }
                } else {
                    auto rimGeom = r.MakeOverlayGeometry(bx + bwPx * 0.5f, by + bwPx * 0.5f,
                                                         bw - bwPx, bh - bwPx, effRound);
                    if (look.border == Border::Custom) {
                        BYTE a = (BYTE)std::lround(255 * look.borderOpacity / 100.0f);
                        if (auto rimBr = r.MakeBrush(D2DCol(a, look.borderColor[0],
                                                            look.borderColor[1],
                                                            look.borderColor[2]))) {
                            r.ctx2d->DrawGeometry(rimGeom.get(), rimBr.get(), bwPx);
                        }
                    } else {
                        Color line = MarkColor(fillCol, light);
                        BYTE a = (BYTE)std::lround(line.A * look.borderOpacity / 100.0f);
                        if (auto rimBr = r.MakeBrush(D2DCol(a, line.R, line.G, line.B))) {
                            r.ctx2d->DrawGeometry(rimGeom.get(), rimBr.get(), bwPx);
                        }
                    }
                }
            }
            }  // end non-dial pill render
        } catch (...) {
            r.ctx2d->EndDraw();
            r.ctx2d->SetTarget(nullptr);
            throw;
        }
        winrt::check_hresult(r.ctx2d->EndDraw());
        r.ctx2d->SetTarget(nullptr);

        // Pass 3: Present premultiplied BGRA onto layered window
        r.ctx3d->CopyResource(r.stagingTex.get(), r.outTex.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        winrt::check_hresult(r.ctx3d->Map(r.stagingTex.get(), 0, D3D11_MAP_READ, 0, &mapped));

        HDC screenDc = GetDC(nullptr);
        if (screenDc && r.EnsurePresentSurface(screenDc, W, H)) {
            if (mapped.RowPitch == (UINT)(W * 4)) {
                memcpy(r.presentBits, mapped.pData, (size_t)W * H * 4);
            } else {
                for (int y = 0; y < H; y++) {
                    memcpy((BYTE*)r.presentBits + (size_t)y * W * 4,
                           (BYTE*)mapped.pData + (size_t)y * mapped.RowPitch, (size_t)W * 4);
                }
            }
            POINT dstPos{drawX, drawY}, srcZero{0, 0};
            SIZE winSz{W, H};
            BYTE masterAlpha = (BYTE)std::clamp((int)std::lround(easeOp * 255.0f), 0, 255);
            BLENDFUNCTION blend{AC_SRC_OVER, 0, masterAlpha, AC_SRC_ALPHA};
            UpdateLayeredWindow(st.hwnd, screenDc, &dstPos, &winSz, r.presentDc, &srcZero, 0, &blend,
                                ULW_ALPHA);
        }
        r.ctx3d->Unmap(r.stagingTex.get(), 0);
        if (screenDc) ReleaseDC(nullptr, screenDc);
        st.fadeCacheKey = frameSig;
        st.fadeCacheW = W;
        st.fadeCacheH = H;
        st.fadeCacheValid = true;
        st.lastRenderTick = GetTickCount64();
        st.needsRender = false;
    } catch (...) {
        st.fadeCacheValid = false;
        r.Reset();
    }

    if (temporarilyHidden && st.visible) {
        SetWindowPos(st.hwnd, HWND_TOPMOST, st.winX, st.winY, st.winW, st.winH,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

void InitHudEnterAnim(HudState& st) {
    bool isSlider = (st.kind == HudKind::Volume || st.kind == HudKind::Brightness);
    bool isVert = (g_settings.hudStyle == HudStyle::IosVertical) && isSlider;
    bool isDial = (g_settings.hudStyle == HudStyle::RotaryDial) && isSlider;
    bool isSquare = (g_settings.hudStyle == HudStyle::Classic) && isSlider;
    HudPosition pos = (st.kind == HudKind::Desktop) ? g_settings.hudDesktopPosition
                                                    : ActiveHudStyleCfg().position;
    bool sideEdge = (pos == HudPosition::LeftCenter || pos == HudPosition::TopLeft ||
                     pos == HudPosition::BottomLeft || pos == HudPosition::RightCenter ||
                     pos == HudPosition::TopRight || pos == HudPosition::BottomRight);

    st.valuePulse = 0.0f;
    st.valuePulseVel = 0.0f;
    st.dialSpinDeg = 0.0f;
    st.dialSpinVel = 0.0f;
    st.dialArcReveal = 1.0f;
    st.dialArcRevealVel = 0.0f;
    st.edgeBounce = 0.0f;
    st.edgeBounceVel = 0.0f;

    switch (g_settings.hudAnimStyle) {
        case HudAnimStyle::TactileSlide:
            st.opacity = 0.04f;
            st.popScaleX = isDial ? 0.82f : 0.88f;
            st.popScaleY = isDial ? 0.82f : 0.88f;
            st.popVelX = isDial ? 2.4f : 1.9f;
            st.popVelY = isDial ? 2.4f : 1.9f;
            st.slideT = 1.0f;
            st.slideVel = -2.4f;
            if (isDial) {
                st.dialSpinDeg = -14.0f;
                st.dialSpinVel = 36.0f;
            }
            break;
        case HudAnimStyle::LiquidPop:
            st.opacity = 0.04f;
            st.popScaleX = isDial ? 0.48f : 0.60f;
            st.popScaleY = isDial ? 0.48f : 0.60f;
            st.popVelX = isDial ? 5.8f : 4.8f;
            st.popVelY = isDial ? 5.8f : 4.8f;
            st.slideT = isDial ? 0.55f : 0.45f;
            st.slideVel = -1.8f;
            if (isDial) {
                st.dialSpinDeg = 26.0f;
                st.dialSpinVel = -95.0f;
            }
            break;
        case HudAnimStyle::DynamicIsland:
            st.opacity = 0.06f;
            if (isDial) {
                st.popScaleX = 0.34f;
                st.popScaleY = 0.34f;
                st.popVelX = 4.4f;
                st.popVelY = 4.4f;
                st.dialArcReveal = 0.08f;
                st.dialArcRevealVel = 2.6f;
                st.dialSpinDeg = -18.0f;
                st.dialSpinVel = 48.0f;
            } else if (isSquare) {
                st.popScaleX = 0.44f;
                st.popScaleY = 0.44f;
                st.popVelX = 3.2f;
                st.popVelY = 3.2f;
            } else if (isVert) {
                st.popScaleX = 0.72f;
                st.popScaleY = 0.28f;
                st.popVelX = 2.0f;
                st.popVelY = 4.6f;
            } else {
                st.popScaleX = 0.26f;
                st.popScaleY = 0.72f;
                st.popVelX = 4.8f;
                st.popVelY = 2.0f;
            }
            st.slideT = 0.65f;
            st.slideVel = -2.0f;
            break;
        case HudAnimStyle::ElasticStretch:
            st.opacity = 0.04f;
            if (isDial) {
                // True radial rubber-band spring (no X/Y cancellation!) + elastic wheel kick
                st.popScaleX = 0.66f;
                st.popScaleY = 0.66f;
                st.popVelX = 6.2f;
                st.popVelY = 6.2f;
                st.dialSpinDeg = -32.0f;
                st.dialSpinVel = 140.0f;
            } else if (isSquare) {
                st.popScaleX = 1.15f;
                st.popScaleY = 0.84f;
                st.popVelX = -2.4f;
                st.popVelY = 2.8f;
            } else if (isVert) {
                st.popScaleX = 0.76f;
                st.popScaleY = 1.24f;
                st.popVelX = 2.8f;
                st.popVelY = -3.2f;
            } else {
                st.popScaleX = 1.24f;
                st.popScaleY = 0.76f;
                st.popVelX = -3.2f;
                st.popVelY = 2.8f;
            }
            st.slideT = 1.0f;
            st.slideVel = -3.8f;
            break;
        case HudAnimStyle::GlassUnfold:
            st.opacity = 0.04f;
            if (isDial) {
                st.popScaleX = 0.74f;
                st.popScaleY = 0.74f;
                st.popVelX = 0.0f;
                st.popVelY = 0.0f;
                st.dialSpinDeg = 34.0f;
                st.dialSpinVel = 0.0f;
                st.dialArcReveal = 0.22f;
                st.dialArcRevealVel = 0.0f;
            } else if (sideEdge) {
                st.popScaleX = 0.62f;
                st.popScaleY = 0.96f;
                st.popVelX = 0.0f;
                st.popVelY = 0.0f;
            } else if (pos == HudPosition::Center) {
                st.popScaleX = 0.86f;
                st.popScaleY = 0.86f;
                st.popVelX = 0.0f;
                st.popVelY = 0.0f;
            } else {
                st.popScaleX = 0.96f;
                st.popScaleY = 0.62f;
                st.popVelX = 0.0f;
                st.popVelY = 0.0f;
            }
            st.slideT = 1.0f;
            st.slideVel = -1.2f;
            break;
        case HudAnimStyle::SmoothFade:
            st.opacity = 0.02f;
            st.popScaleX = 1.0f;
            st.popScaleY = 1.0f;
            st.popVelX = 0.0f;
            st.popVelY = 0.0f;
            st.slideT = 0.0f;
            st.slideVel = 0.0f;
            break;
        case HudAnimStyle::None:
        default:
            st.opacity = 1.0f;
            st.popScaleX = 1.0f;
            st.popScaleY = 1.0f;
            st.popVelX = 0.0f;
            st.popVelY = 0.0f;
            st.slideT = 0.0f;
            st.slideVel = 0.0f;
            break;
    }
    st.popScale = std::clamp(std::min(st.popScaleX, st.popScaleY), 0.58f, 1.12f);
    st.popVel = 0.0f;
}

void InitHudExitAnim(HudState& st) {
    bool isSlider = (st.kind == HudKind::Volume || st.kind == HudKind::Brightness);
    bool isDial = (g_settings.hudStyle == HudStyle::RotaryDial) && isSlider;
    if (!isDial) return;

    switch (g_settings.hudAnimStyle) {
        case HudAnimStyle::TactileSlide:
            // Crisp edge glide-out with subtle tuck & counter-clockwise tick rewind
            st.slideVel = 3.2f;
            st.popVelX = -1.1f;
            st.popVelY = -1.1f;
            st.dialSpinVel = -78.0f;
            break;
        case HudAnimStyle::LiquidPop:
            // Brief outward elastic swell before snapping inward to a small droplet + clockwise wheel flick
            st.popVelX = 2.7f;
            st.popVelY = 2.7f;
            st.slideVel = 1.4f;
            st.dialSpinVel = 170.0f;
            break;
        case HudAnimStyle::DynamicIsland:
            // Outer arc zips rapidly shut toward the center while the inner disc collapses
            st.dialArcRevealVel = -5.4f;
            st.popVelX = -3.8f;
            st.popVelY = -3.8f;
            st.slideVel = 2.2f;
            st.dialSpinVel = -90.0f;
            break;
        case HudAnimStyle::ElasticStretch:
            // Cohesive radial breath (slight swell -> smooth shrink), continuous CCW spin & off-edge glide
            st.dialSpinVel = -92.0f;
            st.popVelX = 1.05f;
            st.popVelY = 1.05f;
            st.slideVel = 1.8f;
            break;
        case HudAnimStyle::GlassUnfold:
            // Critically damped silky fold: arc closes smoothly with graceful rotation & edge glide
            st.dialArcRevealVel = -2.4f;
            st.dialSpinVel = 115.0f;
            st.popVelX = -0.8f;
            st.popVelY = -0.8f;
            st.slideVel = 2.0f;
            break;
        case HudAnimStyle::SmoothFade:
        case HudAnimStyle::None:
        default:
            break;
    }
}

void ShowHud(HudState& st, HudKind kind, float value, bool flag, bool forceSnap = false,
             float bounceImpulse = 0.0f, bool userInitiated = false, bool forceReplay = false) {
    if (!st.hwnd || !g_settings.hudEnabled || g_unloading) return;
    HMONITOR mon = ChooseHudMonitor();
    if (g_settings.hudHideFullscreen && !forceSnap && IsFullscreenOnMonitor(mon)) return;
    if (!forceSnap && !userInitiated &&
        (kind == HudKind::Volume || kind == HudKind::Brightness || kind == HudKind::Mic) &&
        ShouldSuppressForOtherPanel(st)) {
        return;
    }

    bool wasVisible = st.visible;
    bool kindChanged = (st.kind != kind) || !wasVisible;
    bool valChanged = std::fabs(std::clamp(value, 0.0f, 1.0f) - st.targetVal) > 0.002f;
    st.kind = kind;
    float clamped = std::clamp(value, 0.0f, 1.0f);

    bool muteToggled = (kind == HudKind::Volume && flag != st.flagOn);
    if (!kindChanged && !forceSnap && !muteToggled && !flag &&
        (kind == HudKind::Volume || kind == HudKind::Brightness)) {
        float bounceGain = (g_settings.hudAnimStyle == HudAnimStyle::ElasticStretch) ? 1.35f :
                           (g_settings.hudAnimStyle == HudAnimStyle::SmoothFade ||
                            g_settings.hudAnimStyle == HudAnimStyle::None) ? 0.0f : 1.0f;
        if (bounceGain > 0.0f) {
            if (bounceImpulse != 0.0f) {
                st.edgeBounceVel += bounceImpulse * 9.0f * bounceGain;
            } else if (clamped >= 0.999f && st.targetVal >= 0.999f) {
                st.edgeBounceVel += 6.5f * bounceGain;
            } else if (clamped <= 0.001f && st.targetVal <= 0.001f) {
                st.edgeBounceVel -= 6.5f * bounceGain;
            }
        }
        (void)valChanged;
    }

    ULONGLONG nowTick = GetTickCount64();
    if (g_settings.hudSoundEnabled && !forceSnap && !forceReplay &&
        (kind == HudKind::Volume || kind == HudKind::Brightness)) {
        bool mutedNow = (kind == HudKind::Volume && flag);
        if (!mutedNow && (valChanged || bounceImpulse != 0.0f || (kind == HudKind::Volume && muteToggled))) {
            MacSpotlight::PlayHudFeedbackSoundAsync(false);
        }
    }
    st.targetVal = clamped;
    if (kindChanged || forceSnap || g_settings.hudGlideSpeed >= 100) {
        st.displayVal = st.targetVal;
    }
    st.flagOn = flag;
    st.showing = true;
    st.hiddenSinceTick = 0;
    st.needsRender = true;
    st.hideAtTick = nowTick + (ULONGLONG)g_settings.hudTimeoutMs;
    st.suppressOsdUntil = nowTick + 550;
    if (nowTick - st.lastOsdSweepTick >= 220) {
        st.lastOsdSweepTick = nowTick;
        SuppressNativeOsdNow();
    }

    if (!wasVisible || forceReplay) {
        if (forceReplay && wasVisible) {
            ShowWindow(st.hwnd, SW_HIDE);
        }
        st.visible = true;
        st.curPillW = 0.0f;
        st.curPillH = 0.0f;
        InitHudEnterAnim(st);
        st.gpu.hasBackdrop = false;
        st.gpu.lastBitBltTick = 0;
        st.lastAnimTick = std::chrono::steady_clock::now();
        RenderHud(st, false);  // captures clean desktop while window is still hidden!
        SetWindowPos(st.hwnd, HWND_TOPMOST, st.winX, st.winY, st.winW, st.winH,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        if (forceSnap) {
            st.curPillW = 0.0f;
            st.curPillH = 0.0f;
            RenderHud(st, true);
        } else if (nowTick - st.lastRenderTick >= 10) {
            // Only render immediately if we haven't already painted within the last 10ms
            // (eliminates duplicate synchronous renders from kMsgAdjustVolume + kMsgAudioChanged!)
            RenderHud(st, true);
        }
    }
    if (!st.animTimerRunning || st.animTimerMs != 8) {
        SetTimer(st.hwnd, kAnimTimer, 8, nullptr);
        st.animTimerRunning = true;
        st.animTimerMs = 8;
    }
}

void SetHudAnimTimer(HudState& st, UINT ms) {
    if (!st.hwnd) return;
    if (st.animTimerRunning && st.animTimerMs == ms) return;
    SetTimer(st.hwnd, kAnimTimer, ms, nullptr);
    st.animTimerRunning = true;
    st.animTimerMs = ms;
}

void StopHudAnimTimer(HudState& st) {
    if (st.hwnd && st.animTimerRunning) KillTimer(st.hwnd, kAnimTimer);
    st.animTimerRunning = false;
    st.animTimerMs = 0;
}

void ApplySliderFromPoint(HudState& st, int mx, int my) {
    float t = 0.0f;
    if (st.isDialSlider) {
        float dx = (float)mx - st.dialCx;
        float dy = (float)my - st.dialCy;
        float ang = std::atan2(dy, dx) * 57.2957795f;
        float sweep = st.dialEndDeg - st.dialStartDeg;
        if (std::fabs(sweep) < 1.0f) return;
        float mid = (st.dialStartDeg + st.dialEndDeg) * 0.5f;
        float fromMid = ang - mid;
        while (fromMid > 180.0f) fromMid -= 360.0f;
        while (fromMid < -180.0f) fromMid += 360.0f;
        t = std::clamp(0.5f + fromMid / sweep, 0.0f, 1.0f);
    } else if (st.sliderVertical) {
        if (st.sliderRect.bottom <= st.sliderRect.top) return;
        float top = (float)st.sliderRect.top;
        float height = std::max(1.0f, (float)(st.sliderRect.bottom - st.sliderRect.top));
        t = std::clamp(1.0f - (my - top) / height, 0.0f, 1.0f);
    } else {
        if (st.sliderRect.right <= st.sliderRect.left) return;
        bool fullPill = (g_settings.hudStyle == HudStyle::IosHorizontal);
        float pad = fullPill ? 0.0f : (6.0f * st.dpiScale * (g_settings.hudScale / 100.0f));
        float left = st.sliderRect.left + pad;
        float width = std::max(1.0f, (st.sliderRect.right - pad) - left);
        t = std::clamp((mx - left) / width, 0.0f, 1.0f);
    }
    st.hideAtTick = GetTickCount64() + (ULONGLONG)g_settings.hudTimeoutMs;
    if (st.kind == HudKind::Volume && st.renderVol) {
        bool moved = std::fabs(t - st.targetVal) > 0.008f;
        st.renderVol->SetMasterVolumeLevelScalar(t, nullptr);
        if (t > 0.005f) st.renderVol->SetMute(FALSE, nullptr);
        st.targetVal = st.displayVal = t;
        st.flagOn = (t <= 0.001f);
        if (moved && !st.flagOn && g_settings.hudSoundEnabled) MacSpotlight::PlayHudFeedbackSoundAsync(false);
        RenderHud(st, true);
    } else if (st.kind == HudKind::Brightness) {
        int pct = (int)std::lround(t * 100.0f);
        bool moved = std::fabs(pct / 100.0f - st.targetVal) > 0.008f;
        WriteBrightness(st, pct);
        st.targetVal = st.displayVal = pct / 100.0f;
        if (moved && g_settings.hudSoundEnabled) MacSpotlight::PlayHudFeedbackSoundAsync(false);
        RenderHud(st, true);
    }
}

void StepAnim(HudState& st) {
    auto now = std::chrono::steady_clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - st.lastAnimTick).count(), 0.001f, 0.05f);
    st.lastAnimTick = now;

    ULONGLONG tick = GetTickCount64();
    if (tick < st.suppressOsdUntil && (tick - st.lastOsdSweepTick) >= 250) {
        st.lastOsdSweepTick = tick;
        SuppressNativeOsdNow();
    }
    // Fast 24ms LCD brightness poll while brightness HUD is open so held keys glide seamlessly!
    if (st.visible && st.kind == HudKind::Brightness && g_settings.hudShowBrightness &&
        !st.draggingSlider && (tick - st.lastBrightPollTick) >= 24) {
        st.lastBrightPollTick = tick;
        int br = -1;
        if (ReadLcdBrightness(st, br)) {
            if (st.lastBrightness >= 0 && br != st.lastBrightness) {
                st.lastBrightness = br;
                st.targetVal = br / 100.0f;
                if (g_settings.hudSoundEnabled) MacSpotlight::PlayHudFeedbackSoundAsync(false);
                if (g_settings.hudGlideSpeed >= 100) st.displayVal = st.targetVal;
                st.showing = true;
                st.needsRender = true;
                st.hideAtTick = tick + (ULONGLONG)g_settings.hudTimeoutMs;
            } else {
                st.lastBrightness = br;
            }
        }
    }

    if (st.hovered || st.draggingSlider) {
        st.hideAtTick = tick + (ULONGLONG)g_settings.hudTimeoutMs;
    }
    if (st.showing && tick >= st.hideAtTick) {
        st.showing = false;
        InitHudExitAnim(st);
    }

    float speedMul = std::clamp(g_settings.hudAnimSpeed / 100.0f, 0.5f, 2.0f);
    float animDt = dt * speedMul;
    HudAnimStyle aStyle = g_settings.hudAnimStyle;

    bool isSlider = (st.kind == HudKind::Volume || st.kind == HudKind::Brightness);
    bool isVert = (g_settings.hudStyle == HudStyle::IosVertical) && isSlider;
    bool isDial = (g_settings.hudStyle == HudStyle::RotaryDial) && isSlider;
    bool isSquare = (g_settings.hudStyle == HudStyle::Classic) && isSlider;
    HudPosition pos = (st.kind == HudKind::Desktop) ? g_settings.hudDesktopPosition
                                                    : ActiveHudStyleCfg().position;
    bool sideEdge = (pos == HudPosition::LeftCenter || pos == HudPosition::TopLeft ||
                     pos == HudPosition::BottomLeft || pos == HudPosition::RightCenter ||
                     pos == HudPosition::TopRight || pos == HudPosition::BottomRight);

    if (aStyle == HudAnimStyle::None) {
        st.opacity = st.showing ? 1.0f : 0.0f;
        st.popScaleX = 1.0f;
        st.popScaleY = 1.0f;
        st.popVelX = 0.0f;
        st.popVelY = 0.0f;
        st.slideT = 0.0f;
        st.slideVel = 0.0f;
        st.valuePulse = 0.0f;
        st.valuePulseVel = 0.0f;
        st.dialSpinDeg = 0.0f;
        st.dialSpinVel = 0.0f;
        st.dialArcReveal = 1.0f;
        st.dialArcRevealVel = 0.0f;
        st.edgeBounce = 0.0f;
        st.edgeBounceVel = 0.0f;
        st.popScale = 1.0f;
    } else {
        float targetOp = st.showing ? 1.0f : 0.0f;
        float opIn = 0.12f, opOut = 0.19f;
        switch (aStyle) {
            case HudAnimStyle::TactileSlide:   opIn = 0.12f; opOut = isDial ? 0.25f : 0.18f; break;
            case HudAnimStyle::LiquidPop:      opIn = 0.10f; opOut = isDial ? 0.26f : 0.16f; break;
            case HudAnimStyle::DynamicIsland:  opIn = 0.13f; opOut = isDial ? 0.28f : 0.18f; break;
            case HudAnimStyle::ElasticStretch: opIn = 0.11f; opOut = isDial ? 0.28f : 0.18f; break;
            case HudAnimStyle::GlassUnfold:    opIn = 0.15f; opOut = isDial ? 0.28f : 0.22f; break;
            case HudAnimStyle::SmoothFade:     opIn = 0.16f; opOut = 0.24f; break;
            default: break;
        }
        float opRate = st.showing ? (1.0f / opIn) : (1.0f / opOut);
        if (st.opacity < targetOp) st.opacity = std::min(targetOp, st.opacity + animDt * opRate);
        else if (st.opacity > targetOp) st.opacity = std::max(targetOp, st.opacity - animDt * opRate);

        float tgtSX = 1.0f, tgtSY = 1.0f, tgtSlide = 0.0f;
        float tgtSpin = 0.0f, tgtArc = 1.0f;
        float kX = 300.0f, dX = 26.0f, kY = 300.0f, dY = 26.0f, kS = 290.0f, dS = 25.0f;
        float kSpin = 260.0f, dSpin = 22.0f, kArc = 260.0f, dArc = 24.0f;
        if (!st.showing) {
            switch (aStyle) {
                case HudAnimStyle::TactileSlide:
                    tgtSX = isDial ? 0.82f : 0.90f;
                    tgtSY = isDial ? 0.82f : 0.90f;
                    tgtSlide = isDial ? 1.05f : 0.95f;
                    if (isDial) { tgtSpin = -16.0f; kSpin = 260.0f; dSpin = 22.0f; }
                    kX = kY = isDial ? 270.0f : 240.0f; dX = dY = 25.0f;
                    kS = isDial ? 280.0f : 220.0f; dS = 23.0f;
                    break;
                case HudAnimStyle::LiquidPop:
                    tgtSX = isDial ? 0.42f : 0.68f;
                    tgtSY = isDial ? 0.42f : 0.68f;
                    tgtSlide = isDial ? 0.55f : 0.50f;
                    if (isDial) { tgtSpin = 34.0f; kSpin = 340.0f; dSpin = 20.0f; }
                    kX = kY = isDial ? 360.0f : 320.0f; dX = dY = isDial ? 22.0f : 28.0f;
                    kS = 270.0f; dS = 24.0f;
                    break;
                case HudAnimStyle::DynamicIsland:
                    if (isDial) {
                        tgtSX = 0.34f; tgtSY = 0.34f; tgtArc = 0.06f; tgtSpin = -22.0f;
                        kX = kY = 340.0f; dX = dY = 24.0f;
                        kArc = 380.0f; dArc = 23.0f;
                        kSpin = 300.0f; dSpin = 22.0f;
                        tgtSlide = 0.72f; kS = 270.0f; dS = 24.0f;
                    } else {
                        if (isSquare) { tgtSX = 0.48f; tgtSY = 0.48f; }
                        else if (isVert) { tgtSX = 0.76f; tgtSY = 0.34f; }
                        else { tgtSX = 0.32f; tgtSY = 0.76f; }
                        tgtSlide = 0.65f;
                        kX = kY = 280.0f; dX = dY = 28.0f; kS = 240.0f; dS = 26.0f;
                    }
                    break;
                case HudAnimStyle::ElasticStretch:
                    if (isDial) {
                        tgtSX = 0.62f; tgtSY = 0.62f; tgtSpin = -44.0f; tgtSlide = 1.0f;
                        kX = kY = 280.0f; dX = dY = 24.0f;
                        kS = 250.0f; dS = 30.0f;
                        kSpin = 260.0f; dSpin = 28.0f;
                    } else {
                        if (isVert) { tgtSX = 0.82f; tgtSY = 1.12f; }
                        else if (!isSquare) { tgtSX = 1.12f; tgtSY = 0.82f; }
                        else { tgtSX = 0.84f; tgtSY = 0.84f; }
                        tgtSlide = 1.0f;
                        kX = kY = 250.0f; dX = dY = 27.0f; kS = 240.0f; dS = 28.0f;
                    }
                    break;
                case HudAnimStyle::GlassUnfold:
                    if (isDial) {
                        tgtSX = 0.68f; tgtSY = 0.68f; tgtArc = 0.10f; tgtSpin = 44.0f; tgtSlide = 1.0f;
                        kX = kY = 240.0f; dX = dY = 31.0f;
                        kS = 220.0f; dS = 30.0f;
                        kArc = 260.0f; dArc = 32.0f;
                        kSpin = 240.0f; dSpin = 31.0f;
                    } else {
                        if (sideEdge) { tgtSX = 0.62f; tgtSY = 0.96f; }
                        else if (pos == HudPosition::Center) { tgtSX = 0.88f; tgtSY = 0.88f; }
                        else { tgtSX = 0.96f; tgtSY = 0.62f; }
                        tgtSlide = 1.0f;
                        kX = kY = 240.0f; dX = dY = 31.0f; kS = 220.0f; dS = 30.0f;
                    }
                    break;
                case HudAnimStyle::SmoothFade:
                default:
                    tgtSX = 1.0f; tgtSY = 1.0f; tgtSlide = 0.0f;
                    break;
            }
        } else {
            switch (aStyle) {
                case HudAnimStyle::TactileSlide:
                    kX = kY = 300.0f; dX = dY = 26.0f; kS = 290.0f; dS = 25.0f;
                    kSpin = 260.0f; dSpin = 25.0f;
                    break;
                case HudAnimStyle::LiquidPop:
                    kX = kY = 420.0f; dX = dY = 18.0f; kS = 320.0f; dS = 23.0f;
                    kSpin = 340.0f; dSpin = 19.0f;
                    break;
                case HudAnimStyle::DynamicIsland:
                    if (isVert) { kX = 280.0f; dX = 24.0f; kY = 350.0f; dY = 22.0f; }
                    else { kX = 350.0f; dX = 22.0f; kY = 280.0f; dY = 24.0f; }
                    kS = 300.0f; dS = 25.0f;
                    kArc = 260.0f; dArc = 22.0f;
                    kSpin = 280.0f; dSpin = 23.0f;
                    break;
                case HudAnimStyle::ElasticStretch:
                    kX = kY = 380.0f; dX = dY = 16.0f; kS = 340.0f; dS = 19.0f;
                    kSpin = 360.0f; dSpin = 16.0f;
                    break;
                case HudAnimStyle::GlassUnfold:
                    kX = kY = 240.0f; dX = dY = 31.0f; kS = 225.0f; dS = 30.0f;
                    kSpin = 220.0f; dSpin = 30.0f;
                    kArc = 235.0f; dArc = 31.0f;
                    break;
                case HudAnimStyle::SmoothFade:
                default:
                    kX = kY = 300.0f; dX = dY = 34.0f; kS = 300.0f; dS = 34.0f;
                    break;
            }
        }

        // Sub-step high-speed springs so 200% speed stays numerically rock-solid
        int steps = (animDt > 0.018f) ? 2 : 1;
        float subDt = std::min(animDt / (float)steps, 0.025f);
        auto stepSpring = [&](float& x, float& v, float tgt, float k, float d, float lo, float hi) {
            float f = (tgt - x) * k - v * d;
            v += f * subDt;
            x = std::clamp(x + v * subDt, lo, hi);
            if (std::fabs(tgt - x) < 0.001f && std::fabs(v) < 0.005f) {
                x = tgt;
                v = 0.0f;
            }
        };
        for (int si = 0; si < steps; si++) {
            if (aStyle == HudAnimStyle::SmoothFade) {
                st.popScaleX = 1.0f;
                st.popScaleY = 1.0f;
                st.popVelX = st.popVelY = 0.0f;
                st.slideT = 0.0f;
                st.slideVel = 0.0f;
                st.dialSpinDeg = 0.0f;
                st.dialSpinVel = 0.0f;
                st.dialArcReveal = 1.0f;
                st.dialArcRevealVel = 0.0f;
            } else {
                stepSpring(st.popScaleX, st.popVelX, tgtSX, kX, dX, 0.22f, 1.28f);
                stepSpring(st.popScaleY, st.popVelY, tgtSY, kY, dY, 0.22f, 1.28f);
                stepSpring(st.slideT, st.slideVel, tgtSlide, kS, dS, -0.35f, 1.35f);
                stepSpring(st.dialSpinDeg, st.dialSpinVel, tgtSpin, kSpin, dSpin, -75.0f, 75.0f);
                stepSpring(st.dialArcReveal, st.dialArcRevealVel, tgtArc, kArc, dArc, 0.06f, 1.04f);
            }
            stepSpring(st.valuePulse, st.valuePulseVel, 0.0f, 340.0f, 22.0f, -1.0f, 1.5f);
            stepSpring(st.edgeBounce, st.edgeBounceVel, 0.0f, 260.0f, 22.0f, -1.0f, 1.0f);
        }
        st.popScale = std::clamp(std::min(st.popScaleX, st.popScaleY), 0.58f, 1.12f);
    }

    float s = st.dpiScale * (g_settings.hudScale / 100.0f);
    float targetW = 0.0f, targetH = 0.0f;
    DesiredPillSize(st, s, targetW, targetH);
    float morphAlpha = 1.0f - std::exp(-dt * 26.0f);
    if (st.curPillW <= 1.0f || std::fabs(targetW - st.curPillW) < 0.5f) st.curPillW = targetW;
    else st.curPillW += (targetW - st.curPillW) * morphAlpha;
    if (st.curPillH <= 1.0f || std::fabs(targetH - st.curPillH) < 0.5f) st.curPillH = targetH;
    else st.curPillH += (targetH - st.curPillH) * morphAlpha;

    // Configurable HUD Glide Responsiveness (0 = liquid glide, 75 = snappy silky, 100 = instant)
    float prevDisplayVal = st.displayVal;
    if (g_settings.hudGlideSpeed >= 100) {
        st.displayVal = st.targetVal;
    } else {
        float gf = std::clamp(g_settings.hudGlideSpeed / 100.0f, 0.0f, 1.0f);
        float glideRate = 12.0f + gf * gf * 88.0f;
        float barAlpha = 1.0f - std::exp(-dt * glideRate);
        if (std::fabs(st.targetVal - st.displayVal) < 0.0008f) st.displayVal = st.targetVal;
        else st.displayVal += (st.targetVal - st.displayVal) * barAlpha;
    }

    float prevHoverExp = st.hoverExpand;
    float wantExp = (st.hovered || st.draggingSlider) ? 1.0f : 0.0f;
    float expAlpha = 1.0f - std::exp(-dt * 20.0f);
    if (std::fabs(wantExp - st.hoverExpand) < 0.005f) st.hoverExpand = wantExp;
    else st.hoverExpand += (wantExp - st.hoverExpand) * expAlpha;

    if (!st.showing && st.opacity <= 0.001f) {
        st.visible = false;
        st.hovered = false;
        st.draggingSlider = false;
        st.hoverExpand = 0.0f;
        st.curPillW = 0.0f;
        st.curPillH = 0.0f;
        st.gpu.hasBackdrop = false;
        st.needsRender = false;
        st.fadeCacheValid = false;
        st.hiddenSinceTick = tick;
        ShowWindow(st.hwnd, SW_HIDE);
        StopHudAnimTimer(st);
        return;
    }

    bool animMoving = st.needsRender || !st.showing || st.opacity < 0.999f ||
                      std::fabs(st.popScaleX - 1.0f) > 0.001f ||
                      std::fabs(st.popScaleY - 1.0f) > 0.001f ||
                      std::fabs(st.slideT) > 0.001f ||
                      std::fabs(st.dialSpinDeg) > 0.05f ||
                      std::fabs(st.dialArcReveal - 1.0f) > 0.001f ||
                      std::fabs(st.edgeBounce) > 0.002f ||
                      std::fabs(targetW - st.curPillW) > 0.5f ||
                      std::fabs(targetH - st.curPillH) > 0.5f ||
                      std::fabs(st.displayVal - prevDisplayVal) > 0.0001f ||
                      std::fabs(st.displayVal - st.targetVal) > 0.0008f ||
                      std::fabs(st.hoverExpand - prevHoverExp) > 0.001f;
    if (animMoving) {
        RenderHud(st, true);
        SetHudAnimTimer(st, 8);
    } else if (st.showing) {
        // Stationary hold: avoid 125 Hz wakeups! Keep 24ms fast-poll only for live LCD brightness keys.
        bool brightKeyPoll = (st.kind == HudKind::Brightness && g_settings.hudShowBrightness &&
                              !st.draggingSlider && st.lcdAvailable);
        if (brightKeyPoll) {
            SetHudAnimTimer(st, 24);
        } else if (st.hovered || st.draggingSlider) {
            StopHudAnimTimer(st);
        } else {
            ULONGLONG rem = (st.hideAtTick > tick) ? (st.hideAtTick - tick) : 16ULL;
            if (tick < st.suppressOsdUntil) rem = std::min<ULONGLONG>(rem, 250ULL);
            SetHudAnimTimer(st, std::clamp<UINT>((UINT)rem, 16u, 5000u));
        }
    }
}

LRESULT CALLBACK HudWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = g_hudState;
    switch (msg) {
        case kMsgAudioChanged:
            if (st && g_settings.hudEnabled && g_settings.hudShowVolume) {
                float vol = std::clamp((int)wParam / 1000.0f, 0.0f, 1.0f);
                bool muted = (lParam != 0);
                ShowHud(*st, HudKind::Volume, vol, muted);
            }
            return 0;
        case kMsgMicChanged:
            if (st && g_settings.hudEnabled && g_settings.hudShowMicMute) {
                float vol = std::clamp((int)wParam / 1000.0f, 0.0f, 1.0f);
                bool muted = (lParam != 0);
                ShowHud(*st, HudKind::Mic, vol, muted);
            }
            return 0;
        case kMsgDeviceChanged:
            if (st) BindAudioEndpoints(*st);
            return 0;
        case kMsgAdjustVolume:
            if (st && st->renderVol) {
                float delta = (int)(intptr_t)wParam / 1000.0f;
                float cur = 0.0f;
                BOOL muted = FALSE;
                if (SUCCEEDED(st->renderVol->GetMasterVolumeLevelScalar(&cur))) {
                    st->renderVol->GetMute(&muted);
                    float rawNext = cur + delta;
                    float next = std::clamp(rawNext, 0.0f, 1.0f);
                    float bounce = (rawNext > 1.001f) ? 1.0f : (rawNext < -0.001f ? -1.0f : 0.0f);
                    st->renderVol->SetMasterVolumeLevelScalar(next, nullptr);
                    if (delta > 0.0f && muted) {
                        st->renderVol->SetMute(FALSE, nullptr);
                        muted = FALSE;
                    }
                    if (g_settings.hudEnabled && g_settings.hudShowVolume) {
                        ShowHud(*st, HudKind::Volume, next, muted != FALSE, false, bounce, true);
                    }
                }
            }
            return 0;
        case kMsgSettingsUpdated:
            if (st) {
                UpdateOsdHooks(*st);
                UpdateDockWheelHook(*st);
                if (!g_settings.hudEnabled) {
                    if (st->visible) {
                        st->showing = false;
                        st->opacity = 0.0f;
                        st->visible = false;
                        ShowWindow(hwnd, SW_HIDE);
                        StopHudAnimTimer(*st);
                    }
                    st->gpu.ReleaseTransientSurfaces();
                    st->hiddenSinceTick = 0;
                } else if (st->visible) {
                    st->curPillW = 0.0f;
                    st->curPillH = 0.0f;
                    st->fadeCacheValid = false;
                    st->needsRender = true;
                    RenderHud(*st, true);
                }
            }
            return 0;
        case kMsgShowPreview:
            if (st && g_settings.hudEnabled) {
                auto pk = (HudPreviewKind)(int)wParam;
                if (pk == HudPreviewKind::Brightness) {
                    int br = -1;
                    float v = ReadLcdBrightness(*st, br) ? (br / 100.0f) : 0.72f;
                    ShowHud(*st, HudKind::Brightness, v, false, true, 0.0f, true, true);
                } else if (pk == HudPreviewKind::Mic) {
                    BOOL muted = FALSE;
                    if (st->captureVol) st->captureVol->GetMute(&muted);
                    ShowHud(*st, HudKind::Mic, muted ? 0.0f : 1.0f, muted != FALSE, true);
                } else if (pk == HudPreviewKind::Desktop) {
                    GUID cur{};
                    int idx = st->desktopIndex, cnt = std::max(1, st->desktopCount);
                    std::wstring name = st->desktopName;
                    if (ReadCurrentVirtualDesktop(cur, idx, cnt, name)) {
                        st->lastDesktopGuid = cur;
                        st->desktopIndex = idx;
                        st->desktopCount = cnt;
                        st->desktopName = name;
                        st->desktopInitialized = true;
                    }
                    ShowHud(*st, HudKind::Desktop, (float)idx / std::max(1, cnt), true, true);
                } else if (pk == HudPreviewKind::CapsLock) {
                    bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
                    ShowHud(*st, HudKind::CapsLock, caps ? 1.0f : 0.0f, caps, true);
                } else if (pk == HudPreviewKind::Volume) {
                    float cur = 0.64f;
                    BOOL muted = FALSE;
                    if (st->renderVol &&
                        SUCCEEDED(st->renderVol->GetMasterVolumeLevelScalar(&cur))) {
                        st->renderVol->GetMute(&muted);
                    }
                    ShowHud(*st, HudKind::Volume, cur, muted != FALSE, true, 0.0f, true, true);
                }
            }
            return 0;
        case WM_TIMER:
            if (st && wParam == kAnimTimer) {
                StepAnim(*st);
                return 0;
            }
            if (st && wParam == kWatchTimer) {
                ULONGLONG nowW = GetTickCount64();
                if (!st->visible && st->hiddenSinceTick > 0 && st->gpu.HasTransientSurfaces() &&
                    (nowW - st->hiddenSinceTick) >= 15000ULL) {
                    st->gpu.ReleaseTransientSurfaces();
                    st->fadeCacheValid = false;
                    st->hiddenSinceTick = 0;
                }
                // Back off idle watch timer to 160ms when HUD is hidden (>3s) to reduce battery wakeups
                UINT wantWatchMs = (st->visible || (st->lastRenderTick > 0 && (nowW - st->lastRenderTick) < 3000ULL))
                                       ? 80u : 160u;
                if (wantWatchMs != st->watchIntervalMs) {
                    st->watchIntervalMs = wantWatchMs;
                    SetTimer(hwnd, kWatchTimer, wantWatchMs, nullptr);
                }
                if (!g_settings.hudEnabled) return 0;
                if (g_settings.hudShowBrightness) {
                    int br = -1;
                    if (ReadLcdBrightness(*st, br)) {
                        if (st->lastBrightness >= 0 && br != st->lastBrightness) {
                            ShowHud(*st, HudKind::Brightness, br / 100.0f, false);
                        }
                        st->lastBrightness = br;
                    }
                }
                if (g_settings.hudShowDesktop) {
                    GUID fastGuid{};
                    bool needFullVd = !st->desktopInitialized;
                    if (!needFullVd && ReadCurrentVirtualDesktopGuid(fastGuid)) {
                        needFullVd = (memcmp(&fastGuid, &st->lastDesktopGuid, sizeof(GUID)) != 0);
                    }
                    if (needFullVd) {
                        GUID cur{};
                        int idx = 1, cnt = 1;
                        std::wstring name;
                        if (ReadCurrentVirtualDesktop(cur, idx, cnt, name)) {
                            if (!st->desktopInitialized) {
                                st->lastDesktopGuid = cur;
                                st->desktopIndex = idx;
                                st->desktopCount = cnt;
                                st->desktopName = name;
                                st->desktopInitialized = true;
                            } else if (memcmp(&cur, &st->lastDesktopGuid, sizeof(GUID)) != 0) {
                                st->lastDesktopGuid = cur;
                                st->desktopIndex = idx;
                                st->desktopCount = cnt;
                                st->desktopName = name;
                                ShowHud(*st, HudKind::Desktop, (float)idx / std::max(1, cnt), true);
                            }
                        }
                    }
                }
                bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
                bool num = (GetKeyState(VK_NUMLOCK) & 1) != 0;
                if (!st->keysInitialized) {
                    st->lastCaps = caps;
                    st->lastNum = num;
                    st->keysInitialized = true;
                } else {
                    if (g_settings.hudShowCapsLock && caps != st->lastCaps) {
                        ShowHud(*st, HudKind::CapsLock, caps ? 1.0f : 0.0f, caps);
                    } else if (g_settings.hudShowCapsLock && num != st->lastNum) {
                        ShowHud(*st, HudKind::NumLock, num ? 1.0f : 0.0f, num);
                    }
                    st->lastCaps = caps;
                    st->lastNum = num;
                }
                return 0;
            }
            break;
        case WM_NCHITTEST: {
            if (!st || !g_settings.hudInteractive || !st->visible || !st->showing) {
                return HTTRANSPARENT;
            }
            POINT pt{(short)LOWORD(lParam), (short)HIWORD(lParam)};
            ScreenToClient(hwnd, &pt);
            if (st->isDialSlider) {
                float dx = (float)pt.x - st->dialCx;
                float dy = (float)pt.y - st->dialCy;
                if (dx * dx + dy * dy > st->dialHitR * st->dialHitR) return HTTRANSPARENT;
                return HTCLIENT;
            }
            return PtInRect(&st->pillRect, pt) ? HTCLIENT : HTTRANSPARENT;
        }
        case WM_MOUSEMOVE:
            if (st && g_settings.hudInteractive && st->visible) {
                POINT p{(short)LOWORD(lParam), (short)HIWORD(lParam)};
                if (!st->hovered) {
                    st->hovered = true;
                    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                    TrackMouseEvent(&tme);
                }
                if (st->isDialSlider) {
                    float mdx = (float)p.x - st->dialNumCx, mdy = (float)p.y - st->dialNumCy;
                    float cdx = (float)p.x - st->dialCx, cdy = (float)p.y - st->dialCy;
                    st->hoverIcon = (mdx * mdx + mdy * mdy <= st->dialMuteR * st->dialMuteR);
                    st->hoverSlider = (cdx * cdx + cdy * cdy <= st->dialHitR * st->dialHitR);
                } else {
                    st->hoverIcon = PtInRect(&st->iconRect, p) != FALSE;
                    st->hoverSlider = PtInRect(&st->sliderRect, p) != FALSE;
                }
                if (st->draggingSlider) ApplySliderFromPoint(*st, p.x, p.y);
                st->hideAtTick = GetTickCount64() + (ULONGLONG)g_settings.hudTimeoutMs;
                if (st->draggingSlider || st->hoverExpand < 0.995f || st->needsRender) {
                    SetHudAnimTimer(*st, 8);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (st) {
                st->hovered = false;
                st->hoverIcon = false;
                st->hoverSlider = false;
                if (st->visible) {
                    st->hideAtTick = GetTickCount64() + (ULONGLONG)g_settings.hudTimeoutMs;
                    st->lastAnimTick = std::chrono::steady_clock::now();
                    SetHudAnimTimer(*st, 8);
                }
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (st && g_settings.hudInteractive && st->visible) {
                POINT p{(short)LOWORD(lParam), (short)HIWORD(lParam)};
                bool isIosFull = (g_settings.hudStyle == HudStyle::IosVertical ||
                                  g_settings.hudStyle == HudStyle::IosHorizontal ||
                                  g_settings.hudStyle == HudStyle::RotaryDial) &&
                                 (st->kind == HudKind::Volume || st->kind == HudKind::Brightness);
                bool hitIcon = false;
                bool hitSlider = false;
                if (st->isDialSlider) {
                    float mdx = (float)p.x - st->dialNumCx, mdy = (float)p.y - st->dialNumCy;
                    float cdx = (float)p.x - st->dialCx, cdy = (float)p.y - st->dialCy;
                    hitIcon = (mdx * mdx + mdy * mdy <= st->dialMuteR * st->dialMuteR);
                    hitSlider = (cdx * cdx + cdy * cdy <= st->dialHitR * st->dialHitR);
                } else {
                    hitIcon = PtInRect(&st->iconRect, p) != FALSE;
                    hitSlider = PtInRect(&st->sliderRect, p) != FALSE;
                }
                if (hitIcon &&
                    (!isIosFull || st->kind == HudKind::Volume || st->kind == HudKind::Mic)) {
                    if (st->kind == HudKind::Volume && st->renderVol) {
                        BOOL muted = FALSE;
                        st->renderVol->GetMute(&muted);
                        st->renderVol->SetMute(!muted, nullptr);
                    } else if (st->kind == HudKind::Mic && st->captureVol) {
                        BOOL muted = FALSE;
                        st->captureVol->GetMute(&muted);
                        st->captureVol->SetMute(!muted, nullptr);
                    }
                } else if (hitSlider) {
                    st->draggingSlider = true;
                    SetCapture(hwnd);
                    ApplySliderFromPoint(*st, p.x, p.y);
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (st && st->draggingSlider) {
                st->draggingSlider = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                if (st->visible) {
                    st->hideAtTick = GetTickCount64() + (ULONGLONG)g_settings.hudTimeoutMs;
                    st->lastAnimTick = std::chrono::steady_clock::now();
                    SetHudAnimTimer(*st, 8);
                }
            }
            return 0;
        case WM_RBUTTONUP:
            if (st && st->visible) {
                bool wasShowing = st->showing;
                st->showing = false;
                if (wasShowing) InitHudExitAnim(*st);
                st->hovered = false;
                st->draggingSlider = false;
                st->needsRender = true;
                st->lastAnimTick = std::chrono::steady_clock::now();
                SetHudAnimTimer(*st, 8);
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (st && st->draggingSlider) {
                st->draggingSlider = false;
                if (st->visible) {
                    st->hideAtTick = GetTickCount64() + (ULONGLONG)g_settings.hudTimeoutMs;
                    st->lastAnimTick = std::chrono::steady_clock::now();
                    SetHudAnimTimer(*st, 8);
                }
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (st && g_settings.hudInteractive && st->visible) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                float notches = delta / 120.0f;
                if (std::fabs(notches) < 0.25f) notches = delta > 0 ? 1.0f : -1.0f;
                float step = (g_settings.hudScrollStep / 100.0f) * notches;
                if (st->kind == HudKind::Volume && st->renderVol) {
                    float cur = 0.0f;
                    BOOL muted = FALSE;
                    if (SUCCEEDED(st->renderVol->GetMasterVolumeLevelScalar(&cur))) {
                        st->renderVol->GetMute(&muted);
                        float rawNext = cur + step;
                        float next = std::clamp(rawNext, 0.0f, 1.0f);
                        float bounce =
                            (rawNext > 1.001f) ? 1.0f : (rawNext < -0.001f ? -1.0f : 0.0f);
                        st->renderVol->SetMasterVolumeLevelScalar(next, nullptr);
                        if (step > 0.0f && muted) st->renderVol->SetMute(FALSE, nullptr);
                        if (bounce != 0.0f) {
                            ShowHud(*st, HudKind::Volume, next, muted != FALSE, false, bounce, true);
                        }
                    }
                } else if (st->kind == HudKind::Brightness) {
                    float rawNext = st->targetVal + step;
                    int nextPct = std::clamp((int)std::lround(rawNext * 100.0f), 0, 100);
                    float bounce = (rawNext > 1.001f) ? 1.0f : (rawNext < -0.001f ? -1.0f : 0.0f);
                    WriteBrightness(*st, nextPct);
                    ShowHud(*st, HudKind::Brightness, nextPct / 100.0f, false, false, bounce, true);
                }
            }
            return 0;
        case WM_INPUT:
            HandleDockRawInput(lParam);
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_DESTROY:
            if (st) st->animTimerRunning = false;
            KillTimer(hwnd, kAnimTimer);
            KillTimer(hwnd, kWatchTimer);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

DWORD WINAPI HudThreadProc(void* readyEvent) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW wc{};
    wc.lpfnWndProc = HudWndProc;
    wc.hInstance = ModuleInstance();
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kHudClassName;
    RegisterClassW(&wc);

    HudState st;
    g_hudState = &st;
    st.hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kHudClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, ModuleInstance(), nullptr);
    g_hudHwnd = st.hwnd;

    if (st.hwnd) {
        if (!g_settings.hudShowInScreenshots &&
            SetWindowDisplayAffinity(st.hwnd, kExcludeFromCapture)) {
            st.captureExcluded = true;
        }
        InitAudio(st);
        int initBr = -1;
        if (ReadLcdBrightness(st, initBr)) st.lastBrightness = initBr;
        if (ReadCurrentVirtualDesktop(st.lastDesktopGuid, st.desktopIndex, st.desktopCount,
                                      st.desktopName)) {
            st.desktopInitialized = true;
        }
        st.lastCaps = (GetKeyState(VK_CAPITAL) & 1) != 0;
        st.lastNum = (GetKeyState(VK_NUMLOCK) & 1) != 0;
        st.keysInitialized = true;
        UpdateOsdHooks(st);
        UpdateDockWheelHook(st);
        SetTimer(st.hwnd, kWatchTimer, 80, nullptr);
    }

    if (readyEvent) SetEvent((HANDLE)readyEvent);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_tpTracker.registered) {
        RAWINPUTDEVICE rids[2]{};
        rids[0].usUsagePage = 0x01;
        rids[0].usUsage = 0x02;
        rids[0].dwFlags = RIDEV_REMOVE;
        rids[1].usUsagePage = 0x0D;
        rids[1].usUsage = 0x05;
        rids[1].dwFlags = RIDEV_REMOVE;
        RegisterRawInputDevices(rids, 2, sizeof(RAWINPUTDEVICE));
        g_tpTracker.registered = false;
    }
    if (st.mouseWheelHook) UnhookWindowsHookEx(st.mouseWheelHook);
    if (st.osdShowHook) UnhookWinEvent(st.osdShowHook);
    if (st.osdUncloakHook) UnhookWinEvent(st.osdUncloakHook);
    ShutdownAudio(st);
    st.gpu.Reset();
    if (st.hLcd != INVALID_HANDLE_VALUE) {
        CloseHandle(st.hLcd);
        st.hLcd = INVALID_HANDLE_VALUE;
    }
    if (st.dxva2Mod) {
        FreeLibrary(st.dxva2Mod);
        st.dxva2Mod = nullptr;
    }
    g_hudHwnd = nullptr;
    g_hudState = nullptr;
    UnregisterClassW(kHudClassName, ModuleInstance());
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

void Start() {
    if (g_isShellHost || g_unloading) return;
    std::lock_guard lock(g_hudLifecycleMutex);
    if (g_hudThread || !HudThreadNeeded()) return;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_hudThread = CreateThread(nullptr, 0, HudThreadProc, ready, 0, &g_hudThreadId);
    if (g_hudThread && ready) WaitForSingleObject(ready, 2000);
    if (ready) CloseHandle(ready);
    MacSpotlight::PreCacheHudSoundAsync();
}

void Stop() {
    HANDLE th = nullptr;
    DWORD tid = 0;
    {
        std::lock_guard lock(g_hudLifecycleMutex);
        th = g_hudThread;
        tid = g_hudThreadId;
        g_hudThread = nullptr;
        g_hudThreadId = 0;
    }
    if (HWND w = g_hudHwnd.load(); w && IsWindow(w)) PostMessageW(w, WM_CLOSE, 0, 0);
    else if (tid) PostThreadMessageW(tid, WM_QUIT, 0, 0);
    if (th) {
        WaitForSingleObject(th, 3000);
        CloseHandle(th);
    }
}

void AdjustVolume(float delta) {
    if (!HudThreadNeeded() || g_unloading) return;
    if (!g_hudHwnd.load()) Start();
    if (HWND w = g_hudHwnd.load(); w && IsWindow(w)) {
        PostMessageW(w, kMsgAdjustVolume, (WPARAM)(intptr_t)std::lround(delta * 1000.0f), 0);
    }
}

void OnSettingsChanged(HudPreviewKind previewKind) {
    if (g_isShellHost || g_unloading) return;
    if (!HudThreadNeeded()) {
        Stop();
        return;
    }
    Start();
    MacSpotlight::PreCacheHudSoundAsync();
    if (HWND w = g_hudHwnd.load(); w && IsWindow(w)) {
        PostMessageW(w, kMsgSettingsUpdated, 0, 0);
        if (previewKind != HudPreviewKind::None && g_settings.hudEnabled) {
            PostMessageW(w, kMsgShowPreview, (WPARAM)(int)previewKind, 0);
        }
    }
}

}  // namespace MacHud


// >>> MODULE_HEADER_BEGIN
// Module:  src/10b_window_animations.hpp
// Purpose: namespace MacGenie — macOS Genie (Modern Direct2D mesh + Classic strip warp) and macOS Scale minimize, restore, launch, and close animations across all processes.
// <<< MODULE_HEADER_END
