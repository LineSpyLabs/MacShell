// ---- Device and captures ----

struct GlassDevice {
    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::com_ptr<ID2D1Device> d2d;
    winrt::com_ptr<ID2D1Multithread> lock;
    std::vector<std::pair<wuc::Compositor, wuc::CompositionGraphicsDevice>> graphics;
};

// One screen captured on a thread of its own (CaptureThread), which waits for
// each new picture and copies the bottom out of it into `strip`. It has its own
// Direct3D device, as waiting for pictures mustn't hold up the glass's drawing;
// `strip` is shared with the drawing's device, the two taking turns with it by
// its keyed mutex (key 0).
struct CaptureWorker {
    HMONITOR monitor = nullptr;
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::com_ptr<IDXGIOutputDuplication> duplication;
    winrt::com_ptr<ID3D11Texture2D> strip;
    winrt::com_ptr<IDXGIKeyedMutex> stripLock;
    HANDLE sharedHandle = nullptr;
    RECT screen{};     // the screen on the desktop
    RECT stripRect{};  // where the strip is on the desktop
    enum State { Running, Lost, Failed };
    std::atomic<State> state = Running;  // Lost: started again shortly
    HRESULT error = S_OK;                // when Failed
    std::atomic<bool> stop = false;
    std::atomic<uint64_t> copied = 0;          // pictures copied into the strip
    std::atomic<ULONGLONG> lastCopiedTick = 0; // GetTickCount64() of newest copy
};

// Every capture thread not yet ended and closed, with its worker, which it has
// a pointer to until then.
std::mutex g_workersLock;
[[clang::no_destroy]] std::list<std::pair<std::shared_ptr<CaptureWorker>, HANDLE>> g_workers;

// A capture's thread, while it runs: its strip opened on the drawing's device,
// and how many of its pictures were taken from there.
struct WorkerThread {
    std::shared_ptr<CaptureWorker> worker;
    winrt::com_ptr<ID3D11Texture2D> strip;
    winrt::com_ptr<IDXGIKeyedMutex> stripLock;
    uint64_t taken = 0;

    WorkerThread() = default;
    WorkerThread(WorkerThread const&) = delete;
    WorkerThread& operator=(WorkerThread const&) = delete;
    ~WorkerThread() { Stop(); }
    explicit operator bool() const { return worker != nullptr; }

    // Told to stop, not waited for: it ends within kCaptureWaitMs or so, and is
    // closed then (ReapWorkers), or waited for when unloading (JoinWorkers).
    void Stop() {
        if (worker) worker->stop = true;
        worker = nullptr;
        strip = nullptr;
        stripLock = nullptr;
        taken = 0;
    }
};

// The bottom of one screen, where its dock is, as last captured.
struct GlassCapture {
    HMONITOR monitor = nullptr;
    WorkerThread worker;                    // capturing it, while it runs
    RECT screen{};                          // the screen on the desktop
    winrt::com_ptr<ID3D11Texture2D> strip;  // its bottom, taken from the worker
    RECT stripRect{};                       // where that is on the desktop
    LONG stripWant = 0;                     // how tall it should be, in pixels
    uint64_t frame = 0;                     // which picture the strip is (g_glassFrames)
    bool used = false;                      // by a dock, on this tick
    bool unsupported = false;               // never captured: the dock keeps the blur
    bool loggedFailure = false;
    HRESULT lastDupHr = S_OK;
    ULONGLONG retryAt = 0;
};

std::mutex g_glassSharedMutex;
[[clang::no_destroy]] GlassDevice g_glassDevice;
[[clang::no_destroy]] std::list<GlassCapture> g_captures;

// Closes the capture threads that have ended.
void ReapWorkers() {
    std::lock_guard guard(g_workersLock);
    g_workers.remove_if([](auto const& entry) {
        if (WaitForSingleObject(entry.second, 0) != WAIT_OBJECT_0) return false;
        CloseHandle(entry.second);
        return true;
    });
}

// True while a CaptureThread for `monitor` is still alive (holding IDXGIOutputDuplication).
// Safe to call while holding g_glassSharedMutex (same lock order as StartCapture).
bool HasLiveWorkerForMonitor(HMONITOR monitor) {
    ReapWorkers();
    std::lock_guard guard(g_workersLock);
    for (auto const& [w, th] : g_workers) {
        if (w->monitor == monitor) return true;
    }
    return false;
}

// Stops every capture thread and waits for it: before unloading, as they run
// the mod's code. From any thread.
void JoinWorkers() {
    decltype(g_workers) workers;
    {
        std::lock_guard guard(g_workersLock);
        workers.swap(g_workers);
    }
    for (auto& [worker, thread] : workers) worker->stop = true;
    for (auto& [worker, thread] : workers) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
}

// The graphics card `monitor` is on: the screen can only be captured from there.
winrt::com_ptr<IDXGIAdapter1> AdapterFor(HMONITOR monitor) {
    winrt::com_ptr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.put_void()))) return nullptr;
    winrt::com_ptr<IDXGIAdapter1> adapter;
    for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, adapter.put())); i++, adapter = nullptr) {
        winrt::com_ptr<IDXGIOutput> output;
        for (UINT j = 0; SUCCEEDED(adapter->EnumOutputs(j, output.put())); j++, output = nullptr) {
            DXGI_OUTPUT_DESC desc;
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor) return adapter;
        }
    }
    return nullptr;
}

// Direct2D on the graphics card of the first dock's screen.
void EnsureGlassDeviceLocked(HMONITOR monitor) {
    auto& d = g_glassDevice;
    if (d.d2d) return;
    auto adapter = AdapterFor(monitor);
    winrt::check_hresult(D3D11CreateDevice(
        adapter.get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, d.d3d.put(), nullptr,
        d.context.put()));
    using CreateD2D_t =
        HRESULT(WINAPI*)(IDXGIDevice*, const D2D1_CREATION_PROPERTIES*, ID2D1Device**);
    D2D1_CREATION_PROPERTIES props{D2D1_THREADING_MODE_MULTI_THREADED, D2D1_DEBUG_LEVEL_NONE,
                                   D2D1_DEVICE_CONTEXT_OPTIONS_NONE};
    winrt::check_hresult(LoadSystemFunction<CreateD2D_t>(L"d2d1.dll", "D2D1CreateDevice")(
        d.d3d.as<IDXGIDevice>().get(), &props, d.d2d.put()));
    winrt::com_ptr<ID2D1Factory> factory;
    d.d2d->GetFactory(factory.put());
    d.lock = factory.try_as<ID2D1Multithread>();
}

// Composition's way to draw with it, for the compositor `compositor` (thread-safe across
// taskbar and MultitaskingView UI threads).
wuc::CompositionGraphicsDevice GraphicsDeviceFor(wuc::Compositor const& compositor) {
    std::lock_guard guard(g_glassSharedMutex);
    auto& d = g_glassDevice;
    if (!d.d2d) return nullptr;
    for (auto& [c, device] : d.graphics) {
        if (c == compositor) return device;
    }
    wuc::CompositionGraphicsDevice device{nullptr};
    winrt::check_hresult(compositor.as<IDockCompositorInterop>()->CreateGraphicsDevice(
        d.d2d.get(), winrt::put_abi(device)));
    d.graphics.emplace_back(compositor, device);
    return device;
}

// The glass's blur, as a standard deviation in DIPs: from "Liquid Glass Blur",
// on the frosted glass's scale (see ApplySurfaceLook), whose blur it replaces.
float GlassBlurFor(GlassParams const& gp) {
    return gp.blur * kMaxBlur / 100.0f;
}

// How far the glass's blur reaches, at `k` pixels per DIP: three standard
// deviations, so it has the real screen to draw on at the dock's edges.
int GlassPadFor(GlassParams const& gp, float k) {
    return (int)std::ceil(3 * GlassBlurFor(gp) * k);
}

int GlassPad(float k) {
    return GlassPadFor(DockGlassParams(), k);
}

// How tall a picture of the screen's bottom holds the dock, at `k` pixels per DIP.
LONG StripNeed(float k) {
    return (LONG)std::ceil((g_size.bottomGap + g_size.dockHeight + kGlassStripMargin) * k) +
           GlassPad(k);
}

RECT StripRect(GlassCapture const& c) {
    RECT r = c.screen;
    r.top = std::max(r.top, r.bottom - c.stripWant);
    return r;
}

// Whether the picture just acquired from `duplication` changed anything in
// `area` (on the desktop), `screen` being where its screen is. True if it can't
// tell. `buffer` is reused between pictures.
bool ChangedNear(IDXGIOutputDuplication* duplication, RECT const& screen,
                 DXGI_OUTDUPL_FRAME_INFO const& info, RECT area, std::vector<BYTE>& buffer) {
    if (!info.TotalMetadataBufferSize) return true;
    OffsetRect(&area, -screen.left, -screen.top);
    buffer.resize(info.TotalMetadataBufferSize);
    UINT size = 0;
    RECT hit;
    auto* moves = (DXGI_OUTDUPL_MOVE_RECT*)buffer.data();
    if (FAILED(duplication->GetFrameMoveRects((UINT)buffer.size(), moves, &size))) return true;
    for (UINT i = 0; i < size / sizeof(*moves); i++) {
        if (IntersectRect(&hit, &moves[i].DestinationRect, &area)) return true;
    }
    auto* dirty = (RECT*)buffer.data();
    if (FAILED(duplication->GetFrameDirtyRects((UINT)buffer.size(), dirty, &size))) return true;
    for (UINT i = 0; i < size / sizeof(*dirty); i++) {
        if (IntersectRect(&hit, &dirty[i], &area)) return true;
    }
    return false;
}

// GlassTick soon, ahead of its timer, unless that's already been asked for.
// From any thread.
void RequestGlassTick() {
    HWND window = g_modWindow;
    if (window && !g_glassFramePosted.exchange(true) &&
        !PostMessage(window, kGlassFrameMessage, 0, 0)) {
        g_glassFramePosted = false;
    }
}

// A capture's thread. It sleeps until Windows has a new picture of the screen,
// copies the bottom out of it if that changed (and the first picture always,
// as it can be marked as the pointer's alone on a quiet screen), and has the
// taskbar's thread draw the glass from it at once (kGlassFrameMessage), rather
// than when a timer next comes round. Lets go of the screen when it ends.
DWORD WINAPI CaptureThread(void* param) {
    auto& w = *(CaptureWorker*)param;
    bool first = true;
    bool missed = false;  // a change not copied, the strip being busy
    std::vector<BYTE> buffer;
    try {
        while (!w.stop) {
            DXGI_OUTDUPL_FRAME_INFO info{};
            winrt::com_ptr<IDXGIResource> resource;
            HRESULT hr = w.duplication->AcquireNextFrame(kCaptureWaitMs, &info, resource.put());
            if (hr == DXGI_ERROR_WAIT_TIMEOUT) continue;
            if (FAILED(hr)) {  // lost, as when a UAC prompt shows
                w.state = CaptureWorker::Lost;
                break;
            }
            struct Release {
                IDXGIOutputDuplication* duplication;
                ~Release() { duplication->ReleaseFrame(); }
            } release{w.duplication.get()};

            bool keep = std::exchange(first, false) || std::exchange(missed, false) ||
                        (info.LastPresentTime.QuadPart != 0 &&
                         ChangedNear(w.duplication.get(), w.screen, info, w.stripRect, buffer));
            if (!keep || w.stop) continue;
            auto texture = resource.as<ID3D11Texture2D>();
            D3D11_TEXTURE2D_DESC desc, stripDesc;
            texture->GetDesc(&desc);
            w.strip->GetDesc(&stripDesc);
            if (desc.Format != stripDesc.Format) winrt::throw_hresult(DXGI_ERROR_UNSUPPORTED);

            HRESULT sync = w.stripLock->AcquireSync(0, kCaptureWaitMs);
            if (sync == (HRESULT)WAIT_TIMEOUT) {
                missed = true;
                continue;
            }
            if (sync != S_OK) {
                w.state = CaptureWorker::Lost;
                break;
            }
            RECT const& s = w.stripRect;
            D3D11_BOX box{(UINT)(s.left - w.screen.left), (UINT)(s.top - w.screen.top), 0,
                          (UINT)(s.right - w.screen.left), (UINT)(s.bottom - w.screen.top), 1};
            w.context->CopySubresourceRegion(w.strip.get(), 0, 0, 0, 0, texture.get(), 0, &box);
            w.stripLock->ReleaseSync(0);
            w.copied++;
            w.lastCopiedTick = GetTickCount64();
            if (g_glassWatching) RequestGlassTick();
        }
    } catch (...) {
        w.error = winrt::to_hresult();
        w.state = CaptureWorker::Failed;
    }
    w.stripLock = nullptr;
    w.strip = nullptr;
    w.duplication = nullptr;
    w.context = nullptr;
    w.device = nullptr;
    return 0;
}

// Desktop Duplication of `c`'s screen, if it's on the device's graphics card,
// on a thread of its own.
bool StartCapture(GlassCapture& c) {
    auto& d = g_glassDevice;
    winrt::com_ptr<IDXGIAdapter> adapter;
    winrt::check_hresult(d.d3d.as<IDXGIDevice>()->GetAdapter(adapter.put()));
    winrt::com_ptr<IDXGIOutput> output;
    for (UINT i = 0; SUCCEEDED(adapter->EnumOutputs(i, output.put())); i++, output = nullptr) {
        DXGI_OUTPUT_DESC desc;
        if (FAILED(output->GetDesc(&desc)) || desc.Monitor != c.monitor) continue;
        auto w = std::make_shared<CaptureWorker>();
        w->monitor = c.monitor;
        winrt::check_hresult(D3D11CreateDevice(adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                                               nullptr, 0, D3D11_SDK_VERSION, w->device.put(),
                                               nullptr, w->context.put()));
        HRESULT hr = output.as<IDXGIOutput1>()->DuplicateOutput(w->device.get(),
                                                                w->duplication.put());
        c.lastDupHr = hr;
        if (FAILED(hr)) {
            if (hr == E_INVALIDARG) {
                if (HWND sh = g_settingsLiveHwnd.load(); sh && IsWindow(sh)) {
                    PostMessageW(sh, kSettingsReleaseDuplMsg, 0, 0);
                }
            }
            if (!std::exchange(c.loggedFailure, true)) {
                Wh_Log(L"Liquid Glass: can't capture the screen (0x%08X): frosted glass until it "
                       L"can, tried every few seconds",
                       hr);
            }
            return false;
        }
        c.loggedFailure = false;
        // A turned screen's frames come unturned; not handled.
        DXGI_OUTDUPL_DESC duplicated;
        w->duplication->GetDesc(&duplicated);
        if (duplicated.Rotation != DXGI_MODE_ROTATION_IDENTITY &&
            duplicated.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED) {
            Wh_Log(L"Liquid Glass: a dock's screen is turned, which isn't supported: frosted glass");
            c.unsupported = true;
            return false;
        }
        c.screen = w->screen = desc.DesktopCoordinates;
        RECT strip = w->stripRect = StripRect(c);

        // The strip, shared with the drawing's device. Desktop Duplication's
        // pictures always come in this format.
        D3D11_TEXTURE2D_DESC stripDesc{};
        stripDesc.Width = strip.right - strip.left;
        stripDesc.Height = strip.bottom - strip.top;
        stripDesc.MipLevels = stripDesc.ArraySize = 1;
        stripDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        stripDesc.SampleDesc = {1, 0};
        stripDesc.Usage = D3D11_USAGE_DEFAULT;
        stripDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        stripDesc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        winrt::check_hresult(w->device->CreateTexture2D(&stripDesc, nullptr, w->strip.put()));
        w->stripLock = w->strip.as<IDXGIKeyedMutex>();
        HANDLE shared = nullptr;
        winrt::check_hresult(w->strip.as<IDXGIResource>()->GetSharedHandle(&shared));
        w->sharedHandle = shared;
        winrt::com_ptr<ID3D11Texture2D> opened;
        winrt::check_hresult(
            d.d3d->OpenSharedResource(shared, __uuidof(ID3D11Texture2D), opened.put_void()));
        auto openedLock = opened.as<IDXGIKeyedMutex>();

        {
            std::lock_guard guard(g_workersLock);
            if (g_unloading) return false;  // JoinWorkers may have run already
            HANDLE thread = CreateThread(nullptr, 0, CaptureThread, w.get(), 0, nullptr);
            if (!thread) winrt::throw_last_error();
            g_workers.emplace_back(w, thread);
        }
        c.worker.Stop();
        c.worker.worker = w;
        c.worker.strip = opened;
        c.worker.stripLock = openedLock;
        Wh_Log(L"Liquid Glass: screen capture active (%dx%d)", (int)stripDesc.Width,
               (int)stripDesc.Height);
        return true;
    }
    Wh_Log(L"Liquid Glass: a dock's screen is on another graphics card: frosted glass");
    c.unsupported = true;
    return false;
}

// The capture thread's newest picture of the screen's bottom copied into `c`,
// if there's one not yet taken: whether there was. Starts over shortly if the
// thread lost the screen; throws if it failed.
bool TakeStrip(GlassCapture& c) {
    auto& t = c.worker;
    if (!t) return false;
    auto& w = *t.worker;
    switch (w.state.load()) {
        case CaptureWorker::Lost:
            t.Stop();
            c.retryAt = GetTickCount64() + 500;
            return false;
        case CaptureWorker::Failed: {
            HRESULT error = w.error;
            t.Stop();
            winrt::throw_hresult(FAILED(error) ? error : E_FAIL);
        }
        default:
            break;
    }
    uint64_t copied = w.copied;
    if (copied == t.taken) return false;

    auto& d = g_glassDevice;
    D3D11_TEXTURE2D_DESC desc, have{};
    t.strip->GetDesc(&desc);
    if (c.strip) c.strip->GetDesc(&have);
    winrt::com_ptr<ID3D11Texture2D> target = c.strip;
    if (!target || have.Width != desc.Width || have.Height != desc.Height ||
        have.Format != desc.Format) {
        desc.BindFlags = desc.CPUAccessFlags = desc.MiscFlags = 0;
        target = nullptr;
        winrt::check_hresult(d.d3d->CreateTexture2D(&desc, nullptr, target.put()));
    }
    {
        GlassLock lock(d.lock.get());
        // Being copied into: the thread asks again when it's done.
        if (t.stripLock->AcquireSync(0, 0) != S_OK) return false;
        d.context->CopyResource(target.get(), t.strip.get());
        t.stripLock->ReleaseSync(0);
    }
    c.strip = target;
    c.stripRect = w.stripRect;
    c.frame = ++g_glassFrames;
    t.taken = copied;
    return true;
}

// ---- Which screen it's on ----

bool IsTaskbarWindow(HWND w) {
    DWORD pid = 0;
    WCHAR cls[32];
    return w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId() &&
           GetClassName(w, cls, ARRAYSIZE(cls)) &&
           (!_wcsicmp(cls, L"Shell_TrayWnd") || !_wcsicmp(cls, L"Shell_SecondaryTrayWnd"));
}

// The taskbar window a dock is in: the only one, the only one as big as the
// dock's XAML, or the one the pointer was last over it in (NoteGlassWindow).
// Looked for at most once a second.
HWND PlateWindow(Plate& p) {
    auto& g = p.glass;
    if (IsTaskbarWindow(g.window)) return g.window;
    g.window = nullptr;
    ULONGLONG now = GetTickCount64();
    if (g.lookedAt && now - g.lookedAt < 1000) return nullptr;
    g.lookedAt = now;
    auto panel = p.panel.get();
    auto root = panel ? panel.XamlRoot() : nullptr;
    if (!root) return nullptr;
    double scale = root.RasterizationScale();
    auto size = root.Size();
    LONG w = std::lround(size.Width * scale), h = std::lround(size.Height * scale);
    int count = 0, matches = 0;
    HWND any = nullptr, match = nullptr;
    ForEachTaskbarWindow([&](HWND tb, bool) {
        count++;
        any = tb;
        RECT r;
        if (GetWindowRect(tb, &r) && std::abs(r.right - r.left - w) <= 2 &&
            std::abs(r.bottom - r.top - h) <= 2) {
            matches++;
            match = tb;
        }
    });
    g.window = count == 1 ? any : matches == 1 ? match : nullptr;
    static bool logged = false;
    if (!g.window && count > 1 && !std::exchange(logged, true)) {
        Wh_Log(L"Liquid Glass: can't tell a dock's screen yet: frosted glass until the pointer "
               L"passes over it");
    }
    return g.window;
}

// The pointer's over `p`: it's in the taskbar on the pointer's screen.
void NoteGlassWindow(Plate& p) {
    POINT cursor;
    if (!g_glassActive || !GetCursorPos(&cursor)) return;
    if (HWND tb = TaskbarOnMonitor(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST))) {
        p.glass.window = tb;
    }
}

// The capture for `monitor` (optionally requiring `excludeWindowOpt` to be excluded
// from screen capture first). Works for both dock/tray and full-screen overlays.
GlassCapture* CaptureForMonitor(HMONITOR monitor, HWND excludeWindowOpt, ULONGLONG now) {
    if (!monitor) return nullptr;
    std::lock_guard guard(g_glassSharedMutex);
    GlassCapture* c = nullptr;
    for (auto& capture : g_captures) {
        if (capture.monitor == monitor) c = &capture;
    }
    LONG desiredStrip = 0;
    if (AnyOverlayUsesLiquidGlass() || g_settingsNeedFullCapture.load()) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(monitor, &mi)) desiredStrip = mi.rcMonitor.bottom - mi.rcMonitor.top;
    }
    if (!c) {
        c = &g_captures.emplace_back();
        c->monitor = monitor;
        UINT dpiX = 96, dpiY = 96;
        GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
        c->stripWant = std::max(StripNeed(dpiY / 96.0f), desiredStrip);
    } else if (desiredStrip > c->stripWant && !g_glassFrozen) {
        c->stripWant = desiredStrip;
        c->worker.Stop();
        c->retryAt = 0;
    }
    c->used = true;
    if (c->unsupported) return nullptr;
    if (g_glassFrozen) return c;  // the last picture, kept
    // Never capture while an excluded window (e.g. taskbar or Jump List) might be in the picture.
    if (excludeWindowOpt) {
        DWORD affinity = 0;
        if (!GetWindowDisplayAffinity(excludeWindowOpt, &affinity) ||
            affinity != kExcludeFromCapture) {
            if (!SetWindowDisplayAffinity(excludeWindowOpt, kExcludeFromCapture)) {
                static bool logged = false;
                if (!std::exchange(logged, true)) {
                    Wh_Log(L"Liquid Glass: Windows won't leave window out of the picture (%u): "
                           L"frosted glass",
                           GetLastError());
                }
            }
            c->worker.Stop();
            c->strip = nullptr;
            c->retryAt = now + kCaptureSettleMs;
            return c;
        }
    }
    if (!c->worker && now >= c->retryAt && now >= g_glassExcludedAt + kCaptureSettleMs &&
        now >= g_glassRetryAt) {
        if (HasLiveWorkerForMonitor(monitor)) {
            c->retryAt = now + 50;  // wait for dying worker thread to release IDXGIOutputDuplication
            return c;
        }
        EnsureGlassDeviceLocked(monitor);
        if (!StartCapture(*c)) {
            c->retryAt = now + (c->lastDupHr == E_INVALIDARG ? 300 : kCaptureRetryMs);
        }
    }
    return c;
}

// The capture of the screen the taskbar `window` is on, for `g`, started if
// it's due. Null if there can't be one.
GlassCapture* CaptureFor(HWND window, GlassPlate& g, ULONGLONG now) {
    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    g.monitor = monitor;
    return CaptureForMonitor(monitor, window, now);
}

// ---- The bent rim ----

// How much further in than itself a rim pixel takes its color from, in rim
// depths, at full strength. `u` is 1 at the outline and 0 at the rim's inner
// edge. Each is 0 and level at u = 0, so the rim meets the clear middle
// without a line; none is over 2, the map's limit.
float RimShift(float u, GlassStyle style) {
    switch (style) {
        case GlassStyle::Reflection: {
            constexpr float kTurn = 0.25f;
            return u < kTurn ? u * u / kTurn : 2.0f * u - kTurn;
        }
        case GlassStyle::Stretch:
            return 0.5f * u * u;
        case GlassStyle::Bevel: {
            // Sharp chamfered machined-crystal shelf along the outer rim
            constexpr float kShelf = 0.28f;
            if (u < kShelf) return 0.35f * (u / kShelf) * (u / kShelf);
            float t = (u - kShelf) / (1.0f - kShelf);
            return 0.35f + 1.55f * std::pow(t, 0.55f);
        }
        case GlassStyle::Wave:
            // Organic liquid ripple curvature along the glass rim
            return std::clamp(1.45f * u * u + 0.34f * std::sin(u * 9.42477796f) * u, 0.0f, 1.95f);
        case GlassStyle::Dome:
            // Smooth convex lens edge blending into full-body dome magnification
            return 1.35f * u * u;
        default:
            return 2.0f * u * u;
    }
}

// For each pixel of a `w` x `h` map, where it takes its color from, as 0.5 +
// offset / scale in red (across) and green (down); the scale is returned.
// Supports Lens, Reflection, Stretch, Bevel, full-body Dome, Wave, and optional click Ripple.
float BuildGlassMap(std::vector<float>& pixels, int w, int h, float sx, float sy, float sw,
                    float sh, float radius, float k, GlassParams const& gp,
                    float rippleX = -1.0f, float rippleY = -1.0f, float ripplePhase = 0.0f) {
    float rippleAmp = (ripplePhase > 0.001f && ripplePhase < 1.0f)
                          ? (28.0f * k * std::sin(ripplePhase * 3.14159265f) * (1.0f - ripplePhase * 0.30f))
                          : 0.0f;
    float scale = std::max({4.0f * gp.depth * k * gp.strength, 2.5f * rippleAmp, 1.0f});
    pixels.assign((size_t)w * h * 4, 0.5f);
    for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 1.0f;

    float halfW = sw * 0.5f, halfH = sh * 0.5f;
    float cx = sx + halfW, cy = sy + halfH;
    radius = std::min({radius, halfW, halfH});
    float rim = std::min(gp.depth * k, std::min(halfW, halfH) * 0.5f);
    if (rim <= 0.0f && rippleAmp <= 0.01f) return scale;
    float round = std::max(radius, rim);
    bool isDome = (gp.style == GlassStyle::Dome);
    bool hasRipple = (rippleAmp > 0.01f && rippleX >= 0.0f && rippleY >= 0.0f);
    float ripCenterX = sx + rippleX, ripCenterY = sy + rippleY;
    float ripEase = 1.0f - (1.0f - ripplePhase) * (1.0f - ripplePhase);
    float ripRingR = (12.0f * k) + ripEase * std::max(sh * 2.85f, 210.0f * k);
    float ripBandW = std::max(20.0f * k, sh * 0.34f);

    auto bend = [&](int x, int y) {
        float px = x + 0.5f - cx, py = y + 0.5f - cy;
        float ax = std::fabs(px), ay = std::fabs(py);
        float qx = ax - (halfW - radius), qy = ay - (halfH - radius);
        float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
        float depth = radius - std::min(std::max(qx, qy), 0.0f) - std::sqrt(ox * ox + oy * oy);
        if (depth < 0.0f) return;

        float offX = 0.0f, offY = 0.0f;
        if (rim > 0.0f && depth < rim) {
            float nx = std::max(ax - (halfW - round), 0.0f);
            float ny = std::max(ay - (halfH - round), 0.0f);
            float length = std::sqrt(nx * nx + ny * ny);
            if (length > 0.0f) {
                float u = 1.0f - depth / rim;
                float mag = rim * RimShift(u, gp.style) * gp.strength / length;
                offX -= std::copysign(nx, px) * mag;
                offY -= std::copysign(ny, py) * mag;
            }
        }
        if (isDome) {
            // Subtle convex magnification across the whole interior body
            float ux = px / std::max(1.0f, halfW);
            float uy = py / std::max(1.0f, halfH);
            float r2 = std::min(1.0f, ux * ux * 0.45f + uy * uy * 0.55f);
            float domeMag = (0.065f * gp.strength) * (1.0f - 0.35f * r2);
            offX -= px * domeMag * 0.35f;
            offY -= py * domeMag;
        }
        if (hasRipple) {
            float rx = (x + 0.5f) - ripCenterX;
            float ry = (y + 0.5f) - ripCenterY;
            float dist = std::sqrt(rx * rx + ry * ry);
            float dd = dist - ripRingR;
            if (dist > 0.5f && std::fabs(dd) < ripBandW * 1.8f) {
                float env = std::exp(-(dd * dd) / (2.0f * ripBandW * ripBandW * 0.32f));
                float wave = std::sin((dd / ripBandW) * 4.2f) * env * rippleAmp;
                offX += (rx / dist) * wave;
                offY += (ry / dist) * wave;
            }
        }
        if (offX != 0.0f || offY != 0.0f) {
            float* p = &pixels[((size_t)y * w + x) * 4];
            p[0] = std::clamp(0.5f + offX / scale, 0.0f, 1.0f);
            p[1] = std::clamp(0.5f + offY / scale, 0.0f, 1.0f);
        }
    };

    int x0 = std::max(0, (int)sx), x1 = std::min(w, (int)std::ceil(sx + sw));
    int y0 = std::max(0, (int)sy), y1 = std::min(h, (int)std::ceil(sy + sh));
    bool fullScan = isDome || hasRipple;
    float ends = halfW - radius - rim;
    int innerLeft = std::clamp((int)std::floor(cx - ends - 0.5f) + 1, x0, x1);
    int innerRight = std::clamp((int)std::ceil(cx + ends - 0.5f), innerLeft, x1);
    for (int y = y0; y < y1; y++) {
        bool edge = fullScan || (std::fabs(y + 0.5f - cy) >= halfH - rim);
        for (int x = x0; x < x1; x++) {
            if (!edge && x == innerLeft) x = innerRight;
            if (x >= x1) break;
            bend(x, y);
        }
    }
    return scale;
}

// ---- Drawing ----

LONG RoundUp(LONG value, LONG step) {
    return (value + step - 1) / step * step;
}

// Where a background's glass goes at the moment: a dock's, or a tray's while it
// matches the dock.
struct GlassSpot {
    HWND window = nullptr;             // the host window it's in
    float x = 0, y = 0, w = 0, h = 0;  // on screen, in pixels
    float k = 1;                       // pixels per DIP
    float radius = 0;                  // its corners, in pixels
    ToneLimit tone;                    // its brightness limit
    GlassParams params;                // refraction style, depth, strength, blur
    float causticX = -1.0f, causticY = -1.0f, causticAlpha = 0.0f;
    float rippleX = -1.0f, rippleY = -1.0f, ripplePhase = 0.0f;
};

// `g`'s surface, `size` pixels, in a visual in `s`'s blurHost as big at
// `spot.k` pixels per DIP, and clipped to `spot`'s outline (which ShapeSurface
// then keeps up to date). Made the first time.
void EnsureGlassSurface(Surface& s, GlassPlate& g, SIZE size, GlassSpot const& spot) {
    if (!g.surface) {
        auto compositor = wuxh::ElementCompositionPreview::GetElementVisual(s.blurHost).Compositor();
        auto device = GraphicsDeviceFor(compositor);
        if (!device) winrt::throw_hresult(E_PENDING);
        g.surface = device.CreateDrawingSurface({(float)size.cx, (float)size.cy},
                                                wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                                                wgdx::DirectXAlphaMode::Premultiplied);
        g.surfaceSize = size;
        auto brush = compositor.CreateSurfaceBrush(g.surface);
        brush.Stretch(wuc::CompositionStretch::Fill);
        g.sprite = compositor.CreateSpriteVisual();
        g.sprite.Brush(brush);
        s.glassShape = compositor.CreatePathGeometry();
        float k = spot.k, r = spot.radius / k;
        s.glassShape.Path(SquirclePath(Squircle(0, 0, spot.w / k, spot.h / k, r, r)));
        g.sprite.Clip(compositor.CreateGeometricClip(s.glassShape));
    } else if (size.cx != g.surfaceSize.cx || size.cy != g.surfaceSize.cy) {
        winrt::check_hresult(g.surface.as<IDockDrawingSurfaceInterop>()->Resize(size));
        g.surfaceSize = size;
        if (s.glassShape) {
            float k = spot.k, r = spot.radius / k;
            Try([&] { s.glassShape.Path(SquirclePath(Squircle(0, 0, spot.w / k, spot.h / k, r, r))); });
        }
    }
    // One pixel of the surface to one on screen.
    g.sprite.Size({size.cx / spot.k, size.cy / spot.k});
}

// The glass in place of the blur.
void ShowGlass(Surface& s, GlassPlate& g) {
    wuxh::ElementCompositionPreview::SetElementChildVisual(s.blurHost, g.sprite);
    s.blurShape = nullptr;
    s.appliedBlur = -1;  // made again when it's back
    s.glassShown = true;
}

// `g` let go, its taskbar still known. Whether its glass was shown, so the
// blur can be put back.
bool ForgetGlass(Surface& s, GlassPlate& g) {
    bool shown = s.glassShown;
    s.glassShown = false;
    s.glassShape = nullptr;
    HWND window = g.window;
    g = GlassPlate{};
    g.window = window;
    return shown;
}

// Snapshot of a captured screen texture safe to use outside g_glassSharedMutex.
struct SharedStripSnap {
    winrt::com_ptr<ID3D11Texture2D> strip;
    RECT stripRect{};
    RECT screen{};
    uint64_t frame = 0;
};

bool CopySharedGlassStrip(HMONITOR monitor, SharedStripSnap& out) {
    std::lock_guard guard(g_glassSharedMutex);
    if (!g_glassDevice.d2d || !g_glassDevice.d3d) return false;
    for (auto& c : g_captures) {
        if (c.monitor != monitor) continue;
        if (!g_glassFrozen) {
            try { TakeStrip(c); } catch (...) {}
        }
        if (!c.strip) return false;
        out.strip = c.strip;
        out.stripRect = c.stripRect;
        out.screen = c.screen;
        out.frame = c.frame;
        return true;
    }
    return false;
}

// Thread-safe access to explorer.exe's shared full-monitor DXGI capture texture
// so SettingsUI Live Glass can copy frames without opening a second DuplicateOutput.
struct SharedCaptureInfo {
    std::shared_ptr<CaptureWorker> worker;
    winrt::com_ptr<ID3D11Texture2D> keepAlive;
    HANDLE sharedHandle = nullptr;
    RECT screen{};
    RECT stripRect{};
    uint64_t copied = 0;
    ULONGLONG lastCopiedTick = 0;
};

bool GetSharedCaptureForMonitor(HMONITOR monitor, SharedCaptureInfo& out) {
    std::lock_guard guard(g_glassSharedMutex);
    for (auto& c : g_captures) {
        if (c.monitor != monitor) continue;
        if (!c.worker || !c.worker.worker || !c.worker.strip) return false;
        auto& w = c.worker.worker;
        if (w->stop || w->state != CaptureWorker::Running || !w->sharedHandle) return false;
        if (w->stripRect.top > w->screen.top || w->stripRect.bottom < w->screen.bottom) {
            return false;
        }
        out.worker = w;
        out.keepAlive = c.worker.strip;
        out.sharedHandle = w->sharedHandle;
        out.screen = w->screen;
        out.stripRect = w->stripRect;
        out.copied = w->copied.load();
        out.lastCopiedTick = w->lastCopiedTick.load();
        return true;
    }
    return false;
}

// Draws `g`'s glass into `s` from a captured screen texture, at `spot`, if
// either changed since it was last drawn. Optional `captureOpt` expands strip height on demand.
bool DrawGlassFromStrip(Surface& s, GlassPlate& g, GlassSpot const& spot,
                        ID3D11Texture2D* stripTex, RECT const& stripRect, RECT const& screen,
                        uint64_t frame, GlassCapture* captureOpt = nullptr,
                        PCWSTR* failReason = nullptr) {
    auto fail = [&](PCWSTR r) {
        if (failReason) *failReason = r;
        return false;
    };
    if (!s.blurHost) return fail(L"no-blurHost");
    if (!stripTex) return fail(L"no-stripTex");
    if (spot.w <= 0 || spot.h <= 0) return fail(L"zero-spot");
    if (spot.params.style == GlassStyle::Off) return fail(L"style-off");
    float x = spot.x, y = spot.y, w = spot.w, h = spot.h, k = spot.k;
    std::array<float, 4> where{x, y, w, h};
    uint64_t opticsSig = (uint64_t)(g_settings.glassDispersion & 0xFF) |
                         ((uint64_t)(g_settings.glassVibrancy & 0xFF) << 8) |
                         ((uint64_t)(g_settings.glassGrain & 0x3F) << 16) |
                         ((uint64_t)(g_settings.glassCaustic ? 1 : 0) << 22) |
                         ((uint64_t)(g_settings.glassRipple ? 1 : 0) << 23) |
                         ((uint64_t)(g_settings.glassCausticIntensity & 0x1FF) << 24);
    float effCausticX = g_settings.glassCaustic ? spot.causticX : -1.0f;
    float effCausticY = g_settings.glassCaustic ? spot.causticY : -1.0f;
    float effCausticA = g_settings.glassCaustic ? spot.causticAlpha : 0.0f;
    bool causticChanged = (std::fabs(effCausticA - g.drawnCausticAlpha) >= 0.004f) ||
                          (effCausticA > 0.01f &&
                           (std::fabs(effCausticX - g.drawnCausticX) >= 0.35f ||
                            std::fabs(effCausticY - g.drawnCausticY) >= 0.35f));
    bool rippleActive = (g_settings.glassRipple && spot.ripplePhase > 0.001f && spot.ripplePhase < 1.0f);
    if (!g.dirty && !causticChanged && !rippleActive && s.glassShown && where == g.drawnAt && g.drawnFrame == frame &&
        g.drawnBlur == spot.params.blur && g.drawnTone == spot.tone &&
        g.drawnOpticsSig == opticsSig &&
        g.mapFor[8] == (float)spot.params.style && g.mapFor[9] == spot.params.depth &&
        g.mapFor[10] == spot.params.strength && g.mapFor[13] == 0.0f) {
        return true;
    }

    // What's behind it and a margin, from (left - pad, top - pad); its corner
    // is (fx, fy) into the pixel at (left, top).
    int pad = GlassPadFor(spot.params, k);
    LONG left = (LONG)std::floor(x), top = (LONG)std::floor(y);
    float fx = x - left, fy = y - top;
    SIZE size{std::max(1L, (LONG)std::ceil(w)), std::max(1L, (LONG)std::ceil(h))};
    SIZE area{size.cx + 1 + 2 * pad, size.cy + 1 + 2 * pad};
    RECT around{left - pad, top - pad, left - pad + area.cx, top - pad + area.cy};

    // The picture must reach up to it: if not, it's taken again, taller.
    if (captureOpt && around.top < stripRect.top && stripRect.top > screen.top && !g_glassFrozen) {
        LONG want = std::min(screen.bottom - around.top + (LONG)kGlassStripMargin,
                             screen.bottom - screen.top);
        if (want > captureOpt->stripWant) {
            captureOpt->stripWant = want;
            captureOpt->worker.Stop();
            captureOpt->retryAt = 0;
            return false;
        }
    }
    RECT valid;
    if (!IntersectRect(&valid, &around, &stripRect)) return fail(L"no-intersect-strip");

    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<ID3D11DeviceContext> d3dCtx;
    winrt::com_ptr<ID2D1Multithread> d2dLock;
    {
        std::lock_guard guard(g_glassSharedMutex);
        d3d = g_glassDevice.d3d;
        d3dCtx = g_glassDevice.context;
        d2dLock = g_glassDevice.lock;
    }
    if (!d3d || !d3dCtx) return fail(L"no-d3d-device");
    D3D11_TEXTURE2D_DESC stripDesc, have{};
    stripTex->GetDesc(&stripDesc);
    if (g.behind) g.behind->GetDesc(&have);
    if (!g.behind || have.Format != stripDesc.Format || (LONG)have.Width < area.cx ||
        (LONG)have.Height < area.cy) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = RoundUp(area.cx, 256);
        desc.Height = RoundUp(area.cy, 64);
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = stripDesc.Format;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        g.behind = nullptr;
        g.behindBitmap = nullptr;
        winrt::check_hresult(d3d->CreateTexture2D(&desc, nullptr, g.behind.put()));
    }
    {
        GlassLock lock(d2dLock.get());
        D3D11_BOX box{(UINT)(valid.left - stripRect.left), (UINT)(valid.top - stripRect.top), 0,
                      (UINT)(valid.right - stripRect.left), (UINT)(valid.bottom - stripRect.top),
                      1};
        d3dCtx->CopySubresourceRegion(g.behind.get(), 0, valid.left - around.left,
                                      valid.top - around.top, 0, stripTex, 0, &box);
    }
    OffsetRect(&valid, -around.left, -around.top);

    EnsureGlassSurface(s, g, size, spot);
    auto interop = g.surface.as<IDockDrawingSurfaceInterop>();
    winrt::com_ptr<ID2D1DeviceContext> ctx;
    POINT offset{};
    winrt::check_hresult(
        interop->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext), ctx.put_void(), &offset));
    try {
        ctx->SetDpi(96, 96);
        if (!g.behindBitmap) {
            D2D1_BITMAP_PROPERTIES1 props{{stripDesc.Format, D2D1_ALPHA_MODE_IGNORE}, 96, 96,
                                          D2D1_BITMAP_OPTIONS_NONE, nullptr};
            winrt::check_hresult(ctx->CreateBitmapFromDxgiSurface(
                g.behind.as<IDXGISurface>().get(), &props, g.behindBitmap.put()));
        }

        // The map of the rim, made again when the glass has moved, resized, or changed params/ripple.
        float radius = spot.radius;
        float ripP = (g_settings.glassRipple && spot.ripplePhase > 0.001f && spot.ripplePhase < 1.0f)
                         ? spot.ripplePhase : 0.0f;
        std::array<float, 14> mapFor{(float)area.cx,
                                     (float)area.cy,
                                     pad + fx,
                                     pad + fy,
                                     w,
                                     h,
                                     radius,
                                     k,
                                     (float)spot.params.style,
                                     spot.params.depth,
                                     spot.params.strength,
                                     ripP > 0.0f ? spot.rippleX : -1.0f,
                                     ripP > 0.0f ? spot.rippleY : -1.0f,
                                     ripP};
        if (!g.map || mapFor != g.mapFor) {
            g.mapScale = BuildGlassMap(g.mapPixels, area.cx, area.cy, pad + fx, pad + fy, w, h,
                                       radius, k, spot.params,
                                       ripP > 0.0f ? spot.rippleX : -1.0f,
                                       ripP > 0.0f ? spot.rippleY : -1.0f, ripP);
            if (!g.map || g.mapCapacity.cx < area.cx || g.mapCapacity.cy < area.cy) {
                g.map = nullptr;
                g.mapCapacity = {RoundUp(area.cx, 256), RoundUp(area.cy, 64)};
                D2D1_BITMAP_PROPERTIES1 props{
                    {DXGI_FORMAT_R32G32B32A32_FLOAT, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96, 96,
                    D2D1_BITMAP_OPTIONS_NONE, nullptr};
                winrt::check_hresult(ctx->CreateBitmap(
                    D2D1_SIZE_U{(UINT32)g.mapCapacity.cx, (UINT32)g.mapCapacity.cy}, nullptr, 0,
                    &props, g.map.put()));
            }
            D2D1_RECT_U rect{0, 0, (UINT32)area.cx, (UINT32)area.cy};
            winrt::check_hresult(
                g.map->CopyFromMemory(&rect, g.mapPixels.data(), (UINT32)area.cx * 16));
            g.mapFor = mapFor;
        }

        std::vector<winrt::com_ptr<ID2D1Effect>> keep;
        keep.reserve(24);  // so the references below stay valid

        // Only the part that's really on the screen; past it, its edge pixels.
        auto& crop = keep.emplace_back(GlassEffect(ctx.get(), kCropId, g.behindBitmap.get()));
        struct {
            float left, top, right, bottom;
        } cropRect{(float)valid.left, (float)valid.top, (float)valid.right, (float)valid.bottom};
        SetEffectValue(crop.get(), 0, cropRect);
        SetEffectValue(crop.get(), 1, (UINT32)1);  // hard edges
        auto& border = keep.emplace_back(
            GlassEffect(ctx.get(), kBorderId, EffectOutput(crop.get()).get()));  // clamps
        auto baseImg = EffectOutput(border.get());

        // Backdrop Vibrancy + single shared GaussianBlur + ToneLimit BEFORE RGB dispersion
        // (eliminates 2x redundant GaussianBlur & 4x ColorMatrix passes when chromatic dispersion is ON!)
        if (g_settings.glassVibrancy > 100) {
            baseImg = ApplyGlassVibrancy(ctx.get(), baseImg.get(), g_settings.glassVibrancy, keep);
        }
        if (float deviation = GlassBlurFor(spot.params) * k; deviation > 0.0f) {
            auto& blur = keep.emplace_back(GlassEffect(ctx.get(), kGaussianBlurId, baseImg.get()));
            SetEffectValue(blur.get(), 0, deviation);
            SetEffectValue(blur.get(), 2, (UINT32)1);
            baseImg = EffectOutput(blur.get());
        }
        if (spot.tone.ceiling < 1.0f) {
            float ceiling = std::max(spot.tone.ceiling, 0.01f);
            baseImg = ColorScale(ctx.get(), baseImg.get(), 1.0f / ceiling, 0.0f, true, keep);
            baseImg = ColorScale(ctx.get(), baseImg.get(), ceiling, 0.0f, false, keep);
        }
        if (spot.tone.floor > 0.0f) {
            float room = std::max(1.0f - spot.tone.floor, 0.01f);
            baseImg = ColorScale(ctx.get(), baseImg.get(), -1.0f / room, 1.0f / room, true, keep);
            baseImg = ColorScale(ctx.get(), baseImg.get(), -room, 1.0f, false, keep);
        }

        auto buildDisplacedBranch = [&](float scaleMul) -> winrt::com_ptr<ID2D1Image> {
            auto& displace = keep.emplace_back(
                GlassEffect(ctx.get(), kDisplacementMapId, baseImg.get()));
            constexpr UINT32 kPrecision = 0x80000007, k32BitFloat = 5;
            SetEffectValue(displace.get(), kPrecision, k32BitFloat);
            displace->SetInput(1, g.map.get(), TRUE);
            SetEffectValue(displace.get(), 0, g.mapScale * scaleMul);
            SetEffectValue(displace.get(), 1, (UINT32)0);
            SetEffectValue(displace.get(), 2, (UINT32)1);
            return EffectOutput(displace.get());
        };

        // The surface is a part of a texture composition shares, at `offset`.
        // Clipped to it, as drawing with SOURCE_COPY clears all the way to the clip.
        D2D1_MATRIX_3X2_F atSurface = D2DTranslation((float)offset.x, (float)offset.y);
        ctx->SetTransform(&atSurface);
        D2D1_RECT_F bounds{0, 0, (float)size.cx, (float)size.cy};
        ctx->PushAxisAlignedClip(&bounds, D2D1_ANTIALIAS_MODE_ALIASED);
        struct PopClip {
            ID2D1DeviceContext* ctx;
            ~PopClip() { ctx->PopAxisAlignedClip(); }
        } popClip{ctx.get()};
        D2D1_RECT_F source{pad + fx, pad + fy, pad + fx + size.cx, pad + fy + size.cy};

        if (g_settings.glassDispersion > 0) {
            float dFrac = (float)g_settings.glassDispersion / 100.0f * 0.14f;
            auto imgR = IsolateGlassChannel(ctx.get(), buildDisplacedBranch(1.0f + dFrac).get(), 0, keep);
            auto imgG = IsolateGlassChannel(ctx.get(), buildDisplacedBranch(1.0f).get(), 1, keep);
            auto imgB = IsolateGlassChannel(ctx.get(), buildDisplacedBranch(1.0f - dFrac).get(), 2, keep);
            ctx->DrawImage(imgR.get(), nullptr, &source, D2D1_INTERPOLATION_MODE_LINEAR,
                           D2D1_COMPOSITE_MODE_SOURCE_COPY);
            ctx->DrawImage(imgG.get(), nullptr, &source, D2D1_INTERPOLATION_MODE_LINEAR,
                           D2D1_COMPOSITE_MODE_PLUS);
            ctx->DrawImage(imgB.get(), nullptr, &source, D2D1_INTERPOLATION_MODE_LINEAR,
                           D2D1_COMPOSITE_MODE_PLUS);
        } else {
            auto glass = buildDisplacedBranch(1.0f);
            ctx->DrawImage(glass.get(), nullptr, &source, D2D1_INTERPOLATION_MODE_LINEAR,
                           D2D1_COMPOSITE_MODE_SOURCE_COPY);
        }

        // Frosted Micro-Grain (cached bitmap/brush) + Interactive Rim Specular Caustic + Click Ripple
        if (g_settings.glassGrain > 0) {
            DrawGlassGrainOverlay(ctx.get(), bounds, g_settings.glassGrain, &g.grainBmp, &g.grainBrush);
        }
        DrawGlassCausticAndRipple(
            ctx.get(), (float)size.cx, (float)size.cy, k,
            effCausticX, effCausticY, effCausticA,
            ripP > 0.0f ? spot.rippleX : -1.0f,
            ripP > 0.0f ? spot.rippleY : -1.0f,
            ripP);
    } catch (...) {
        interop->EndDraw();
        throw;
    }
    winrt::check_hresult(interop->EndDraw());

    if (!s.glassShown) {
        ShowGlass(s, g);
        static bool logged = false;
        if (!std::exchange(logged, true)) Wh_Log(L"Liquid Glass: bending what's behind the dock");
    }
    g.drawnAt = where;
    g.drawnBlur = spot.params.blur;
    g.drawnOpticsSig = opticsSig;
    g.drawnTone = spot.tone;
    g.drawnFrame = frame;
    g.drawnCausticX = effCausticX;
    g.drawnCausticY = effCausticY;
    g.drawnCausticAlpha = effCausticA;
    g.dirty = false;
    return true;
}

bool DrawGlass(Surface& s, GlassPlate& g, GlassSpot const& spot, GlassCapture& c) {
    return DrawGlassFromStrip(s, g, spot, c.strip.get(), c.stripRect, c.screen, c.frame, &c);
}

// Whether it was drawn without an error (drawn at all or not).
bool DrawGlassSafely(Surface& s, GlassPlate& g, GlassSpot const& spot, GlassCapture& c) {
    try {
        DrawGlass(s, g, spot, c);
        return true;
    } catch (...) {
        Wh_Log(L"Liquid Glass: drawing failed (0x%08X): frosted glass for now", winrt::to_hresult());
        return false;
    }
}

// ---- The dock ----

// Where `p`'s plate is on screen: from what the frame loop set (layout catches
// up later), and the slide of auto-hide. False while it isn't shown.
bool PlateSpot(Plate& p, GlassSpot& spot) {
    auto panel = p.panel.get();
    auto root = panel ? panel.XamlRoot() : nullptr;
    auto content = root ? root.Content() : nullptr;
    auto& plate = p.surface.root;
    if (!content || !plate || p.width <= 0 || plate.Visibility() != Visibility::Visible) {
        return false;
    }
    HWND window = PlateWindow(p);
    RECT screen;
    if (!window || !GetWindowRect(window, &screen)) return false;
    float k = (float)root.RasterizationScale();
    auto at = panel.TransformToVisual(content).TransformPoint({0, 0});
    spot.window = window;
    spot.x = screen.left + (at.X + p.left) * k;
    spot.y = screen.top + (at.Y + p.top + p.hideY) * k;
    spot.w = p.width * k;
    spot.h = g_size.dockHeight * k;
    spot.k = k;
    spot.radius = SquircleRadius(spot.w, spot.h, g_size.dockRadius * k);
    spot.tone = ToneFor(g_settings.dockBrightnessLimit, true);  // as ApplyPlateLook
    spot.params = DockGlassParams();
    if (g_settings.glassCaustic && p.causticInit && p.causticAlpha > 0.01f) {
        spot.causticX = p.causticX * k;
        spot.causticY = p.causticY * k;
        spot.causticAlpha = p.causticAlpha;
    }
    if (g_settings.glassRipple && p.rippleStartMs > 0) {
        constexpr float kRippleDurMs = 620.0f;
        float elapsed = (float)(GetTickCount64() - p.rippleStartMs);
        if (elapsed >= 0.0f && elapsed < kRippleDurMs) {
            spot.rippleX = p.rippleX * k;
            spot.rippleY = p.rippleY * k;
            spot.ripplePhase = elapsed / kRippleDurMs;
        } else {
            p.rippleStartMs = 0;
        }
    }
    return true;
}

void TriggerDockGlassRippleAtCursor() {
    if (g_unloading || !g_settings.glassRipple || !g_plates || !DockGlassWanted()) return;
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    for (auto& p : *g_plates) {
        auto panel = p.panel.get();
        auto root = panel ? panel.XamlRoot() : nullptr;
        auto content = root ? root.Content() : nullptr;
        HWND w = PlateWindow(p);
        RECT tbRect{};
        if (!content || !w || p.width <= 0 || !GetWindowRect(w, &tbRect)) continue;
        float k = (float)root.RasterizationScale();
        auto at = panel.TransformToVisual(content).TransformPoint({0, 0});
        float plateLeftPx = tbRect.left + (at.X + p.left) * k;
        float plateTopPx = tbRect.top + (at.Y + p.top + p.hideY) * k;
        float plateWPx = p.width * k;
        float plateHPx = g_size.dockHeight * k;
        if (pt.x >= plateLeftPx - 24.0f * k && pt.x <= plateLeftPx + plateWPx + 24.0f * k &&
            pt.y >= plateTopPx - 48.0f * k && pt.y <= plateTopPx + plateHPx + 24.0f * k) {
            p.rippleX = std::clamp((pt.x - plateLeftPx) / k, 0.0f, p.width);
            p.rippleY = std::clamp((pt.y - plateTopPx) / k, 0.0f, g_size.dockHeight);
            p.rippleStartMs = GetTickCount64();
            p.glass.dirty = true;
            StartFrames();
            break;
        }
    }
}

// `p`'s glass let go, and with `blur`, the frosted blur back if it was shown.
void ReleaseGlass(Plate& p, bool blur) {
    if (ForgetGlass(p.surface, p.glass) && blur && !g_unloading) {
        Try([&] { ApplyPlateLook(p); }, L"Frosted glass");
    }
}

void SetGlassTimer(UINT ms) {
    HWND w = g_modWindow;
    if (!w || ms == g_glassTickInterval) return;
    if (SetTimer(w, kGlassTimer, ms, nullptr)) g_glassTickInterval = ms;
}

// In LIQUID GLASS: DOCKS AND TRAYS, after the tray's background, which it
// draws into too.
void UpdateGlass();
void FollowGlass();
void GlassTrayRevealed();

// ---- Hotkeys ----
// Win+Ctrl+Shift, as Windows' own Win+Ctrl+Shift+B: Ctrl+Shift+K alone is used
// by apps (VS Code, Firefox), and a hotkey takes it from all of them.

constexpr int kStopHotkey = 1, kFreezeHotkey = 2;
HANDLE g_hotkeyThread = nullptr;
DWORD g_hotkeyThreadId = 0;

// Win+Ctrl+Shift+K, on the hotkeys' thread. The taskbar's back in screenshots
// right away, and the glass is off until the settings are next saved, even if
// the taskbar's thread is stuck (it's put away there once it's free).
void StopGlassNow() {
    bool already = g_glassStopped.exchange(true);
    Wh_SetIntValue(UserValueName(L"glassStopped").c_str(), 1);
    SetCaptureExcluded(false);
    if (HWND w = g_modWindow) PostMessage(w, kGlassStopMessage, 0, 0);
    MessageBeep(MB_ICONEXCLAMATION);
    if (!already) {
        Wh_Log(L"Emergency stop (Win+Ctrl+Shift+K): Liquid Glass is off until this mod's "
               L"settings are next saved");
    }
}

DWORD WINAPI HotkeyThread(void* ready) {
    MSG msg;
    PeekMessage(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // its queue, for WM_QUIT
    SetEvent((HANDLE)ready);
    constexpr UINT kModifiers = MOD_WIN | MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT;
    bool stop = RegisterHotKey(nullptr, kStopHotkey, kModifiers, 'K');
    bool freeze = RegisterHotKey(nullptr, kFreezeHotkey, kModifiers, 'G');
    if (!stop) Wh_Log(L"Win+Ctrl+Shift+K is taken by another program: no emergency stop");
    if (!freeze) Wh_Log(L"Win+Ctrl+Shift+G is taken by another program: no freezing the glass");
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        if (msg.message != WM_HOTKEY) continue;
        if (msg.wParam == kStopHotkey) {
            StopGlassNow();
        } else if (msg.wParam == kFreezeHotkey) {
            if (HWND w = g_modWindow) PostMessage(w, kGlassFreezeMessage, 0, 0);
        }
    }
    if (stop) UnregisterHotKey(nullptr, kStopHotkey);
    if (freeze) UnregisterHotKey(nullptr, kFreezeHotkey);
    return 0;
}

// Once the taskbar's found: only the Explorer process that runs it listens.
void StartHotkeys() {
    if (g_hotkeyThread || g_unloading) return;
    HANDLE ready = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    g_hotkeyThread = CreateThread(nullptr, 0, HotkeyThread, ready, 0, &g_hotkeyThreadId);
    if (g_hotkeyThread) WaitForSingleObject(ready, INFINITE);
    CloseHandle(ready);
}

// When Liquid Glass is turned off, and before unloading, as the thread runs the
// mod's code.
void StopHotkeys() {
    if (!g_hotkeyThread) return;
    PostThreadMessage(g_hotkeyThreadId, WM_QUIT, 0, 0);
    WaitForSingleObject(g_hotkeyThread, INFINITE);
    CloseHandle(g_hotkeyThread);
    g_hotkeyThread = nullptr;
}

