// ---- Settling ----
// Tiles are made from the icons as drawn, which are in flux while the dock
// starts up and the taskbar reloads its icons. So they wait till no icon has
// changed for a second, or 5 seconds at most. Again after a settings change.

constexpr auto kIconsQuietFor = std::chrono::milliseconds(1000);
constexpr auto kIconsSettleWithin = std::chrono::milliseconds(5000);

bool g_iconsSettling = true;
bool g_iconsSettleStarted = false;
std::chrono::steady_clock::time_point g_iconsSettleStart, g_iconsLastChange;
[[clang::no_destroy]] winrt::Windows::System::DispatcherQueueTimer g_iconsSettleTimer{nullptr};

void NoteIconChange() {
    g_iconsLastChange = std::chrono::steady_clock::now();
}

void SettleIconsAgain() {
    g_iconsSettling = true;
    g_iconsSettleStarted = false;
}

void StopSettlingIcons() {
    if (g_iconsSettleTimer) g_iconsSettleTimer.Stop();
    g_iconsSettleTimer = nullptr;
}

// Checked a few times a second; once settled, the waiting icons are drawn.
void WaitForIconsToSettle() {
    auto now = std::chrono::steady_clock::now();
    if (!g_iconsSettleStarted) {
        g_iconsSettleStarted = true;
        g_iconsSettleStart = g_iconsLastChange = now;
    }
    if (g_iconsSettleTimer) return;
    auto queue = winrt::Windows::System::DispatcherQueue::GetForCurrentThread();
    if (!queue) {
        g_iconsSettling = false;
        return;
    }
    g_iconsSettleTimer = queue.CreateTimer();
    g_iconsSettleTimer.Interval(std::chrono::milliseconds(200));
    g_iconsSettleTimer.IsRepeating(true);
    g_iconsSettleTimer.Tick([](auto&&, auto&&) {
        if (g_unloading) return;
        auto now = std::chrono::steady_clock::now();
        if (now - g_iconsLastChange < kIconsQuietFor &&
            now - g_iconsSettleStart < kIconsSettleWithin) {
            return;
        }
        StopSettlingIcons();
        g_iconsSettling = false;
        for (auto& s : g_iconSwaps) {
            auto image = s.image.get();
            if (image && s.look == IconLook::Squircle && !s.shown) {
                Try([&] { UpdateSwap(s, image); }, L"Squircle icon");
            }
        }
    });
    g_iconsSettleTimer.Start();
}

// Async work's callbacks run code from the mod. Each holds a count, which
// unloading waits on after cancelling the work (see Wh_ModBeforeUninit).
std::atomic<int> g_pendingCallbacks = 0;

std::shared_ptr<void> TrackPendingCallback() {
    g_pendingCallbacks++;
    return std::shared_ptr<void>(nullptr, [](void*) { g_pendingCallbacks--; });
}

void CancelSquircleRenders() {
    for (auto& s : g_iconSwaps) {
        if (s.render) Try([&] { s.render.Cancel(); });
        s.render = nullptr;
    }
}

// The taskbar loaded another icon into a bitmap it already had, without setting
// it on the Image again: a tile made from what it held is out of date, unless
// it's loaded from the same file again. Any drawing in progress is of the old
// icon, so it's dropped.
void OnStockChanged(wf::IInspectable const& sender) {
    if (g_dragging || g_dragStarting) return;
    auto uri = UriText(sender.try_as<wuxm::ImageSource>());
    bool anyInvalidated = false;
    for (auto& s : g_iconSwaps) {
        if (s.look != IconLook::Squircle || !s.stock || s.stock != sender) continue;
        if (s.shown && !uri.empty() && uri == s.tileUri) continue;  // the same icon again
        auto btn = s.button.get();
        std::wstring appId = SwapIdentityKey(btn);
        if (s.shown && uri.empty() && !appId.empty() && appId == s.tileAppId) {
            if (auto image = s.image.get()) ShowSwap(s, image);
            continue;
        }
        anyInvalidated = true;
        NoteIconChange();
        if (s.render) Try([&] { s.render.Cancel(); });
        s.render = nullptr;
        s.rendering = false;
        s.generation++;
        s.shown = nullptr;
        s.tileUri.clear();
        s.tileAppId.clear();
        s.retry = false;
        s.retries = 0;
        s.renderParent = false;
        if (auto image = s.image.get()) UpdateSwap(s, image);
    }
    if (anyInvalidated || !uri.empty()) ForgetCachedSquircle(sender, uri);
}

// The retry timer, set for the soonest retry due, if any.
void ArmSquircleRetry() {
    HWND window = EnsureModWindow();
    if (!window) return;
    auto next = std::chrono::steady_clock::time_point::max();
    for (auto& s : g_iconSwaps) {
        if (s.retry) next = std::min(next, s.retryAt);
    }
    if (next == std::chrono::steady_clock::time_point::max()) {
        KillTimer(window, kSquircleRetryTimer);
        return;
    }
    auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(
        next - std::chrono::steady_clock::now());
    SetTimer(window, kSquircleRetryTimer, (UINT)std::max<long long>(10, wait.count()), nullptr);
}

// Icons not drawn yet, tried again when due.
void RetrySquircles() {
    auto now = std::chrono::steady_clock::now();
    for (auto& s : g_iconSwaps) {
        if (!s.retry || s.retryAt > now) continue;
        s.retry = false;
        if (auto image = s.image.get()) Try([&] { UpdateSwap(s, image); }, L"Squircle icon");
    }
    ArmSquircleRetry();
}

// The app id of a taskbar button, from its automation id ("Appid: ...").
std::wstring ButtonAppId(wux::FrameworkElement const& button) {
    std::wstring id{wux::Automation::AutomationProperties::GetAutomationId(button)};
    constexpr std::wstring_view prefix = L"Appid: ";
    if (id.size() <= prefix.size() || id.compare(0, prefix.size(), prefix) != 0) return {};
    return id.substr(prefix.size());
}

// IShellItemImageFactory, without linking uuid.lib.
constexpr GUID kIShellItemImageFactoryId = {
    0xbcc18b79, 0xba16, 0x442f, {0x80, 0xc4, 0x8a, 0x59, 0xc3, 0x0c, 0x46, 0x3b}};

// An `px` pixel icon of `name` (a shell path) from the shell, as premultiplied
// BGRA, top row first; empty if there's none.
std::vector<BYTE> ShellIconPixels(std::wstring const& name, int px, int& w, int& h) {
    winrt::com_ptr<IShellItemImageFactory> factory;
    if (FAILED(SHCreateItemFromParsingName(name.c_str(), nullptr, kIShellItemImageFactoryId,
                                           factory.put_void()))) {
        return {};
    }
    HBITMAP bitmap = nullptr;
    if (FAILED(factory->GetImage({px, px}, (SIIGBF)(SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK), &bitmap)) ||
        !bitmap) {
        return {};
    }
    std::vector<BYTE> pixels;
    BITMAP bm{};
    if (GetObject(bitmap, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight > 0) {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), bm.bmWidth, -bm.bmHeight, 1, 32, BI_RGB};
        pixels.resize((size_t)bm.bmWidth * bm.bmHeight * 4);
        HDC dc = GetDC(nullptr);
        if (GetDIBits(dc, bitmap, 0, bm.bmHeight, pixels.data(), &bi, DIB_RGB_COLORS) !=
            bm.bmHeight) {
            pixels.clear();
        }
        ReleaseDC(nullptr, dc);
    }
    DeleteObject(bitmap);
    if (pixels.empty()) return {};

    // Usually premultiplied already; with no alpha at all, it's opaque.
    bool anyAlpha = false, straight = false;
    for (size_t i = 0; i < pixels.size(); i += 4) {
        BYTE a = pixels[i + 3];
        anyAlpha |= a != 0;
        straight |= pixels[i] > a || pixels[i + 1] > a || pixels[i + 2] > a;
    }
    for (size_t i = 0; i < pixels.size(); i += 4) {
        if (!anyAlpha) {
            pixels[i + 3] = 255;
        } else if (straight) {
            BYTE a = pixels[i + 3];
            for (int c = 0; c < 3; c++) pixels[i + c] = (BYTE)(pixels[i + c] * a / 255);
        }
    }
    w = bm.bmWidth;
    h = bm.bmHeight;
    return pixels;
}

// Whether `path` is on a local drive (fixed, removable or a RAM disk), so its
// icon can be read without waiting on the network: not a UNC share, a mapped
// network drive, or anything else.
bool IsLocalPath(std::wstring const& path) {
    if (path.size() < 3 || !iswalpha(path[0]) || path[1] != L':' || path[2] != L'\\') {
        return false;
    }
    WCHAR root[] = {path[0], L':', L'\\', L'\0'};
    UINT type = GetDriveTypeW(root);
    return type == DRIVE_FIXED || type == DRIVE_REMOVABLE || type == DRIVE_RAMDISK;
}

// An app's icon as Start shows it, by its app id; or, for an app without an id
// of its own, from its program file: its id is then the file's path, or a known
// folder's id and the path within it. This runs on the taskbar's thread, and
// the shell blocks while it reads an icon, so a program that isn't on a local
// drive is skipped: a slow or offline share would freeze the taskbar.
std::vector<BYTE> AppIconPixels(std::wstring const& appId, int px, int& w, int& h) {
    std::wstring path;
    if (appId.size() > 38 && appId[0] == L'{' && appId[37] == L'}') {
        GUID folder;
        PWSTR folderPath = nullptr;
        // Not verified: that would check a redirected folder on its server.
        if (SUCCEEDED(CLSIDFromString(appId.substr(0, 38).c_str(), &folder)) &&
            SUCCEEDED(SHGetKnownFolderPath(folder, KF_FLAG_DONT_VERIFY, nullptr, &folderPath))) {
            path = folderPath + appId.substr(38);
        }
        CoTaskMemFree(folderPath);
    } else if (appId.find(L":\\") != std::wstring::npos || appId.rfind(L"\\\\", 0) == 0) {
        path = appId;
    }
    if (!path.empty() && !IsLocalPath(path)) {
        Wh_Log(L"Not reading Start's icon for %s: not on a local drive", appId.c_str());
        return {};
    }
    auto pixels = ShellIconPixels(L"shell:AppsFolder\\" + appId, px, w, h);
    if (!pixels.empty() || path.empty()) return pixels;
    return ShellIconPixels(path, px, w, h);
}

// A tile from the app's icon as Start shows it, for an icon the taskbar's never
// let the mod draw. Not cached: it isn't the taskbar's icon.
bool SquircleFromShell(IconSwap& s, wuxc::Image const& image) {
    auto button = s.button.get();
    std::wstring appId = button ? ButtonAppId(button) : std::wstring();
    if (appId.empty()) return false;
    int w = 0, h = 0;
    auto pixels = AppIconPixels(appId, MagnifiedPixels(image, 1), w, h);
    if (pixels.empty()) return false;
    IconPixels tile = MakeSquircleIcon(std::move(pixels), w, h, MagnifiedPixels(image, kMacIconScale));
    if (tile.keepStock) {
        s.shown = s.stock;
        s.tileUri = UriText(s.stock);
        s.tileAppId = appId;
        CacheSquircle(s.stock, s.shown, appId);
        ShowSwap(s, image);
        return true;
    }
    if (!tile.size) return false;
    s.shown = BitmapFromPixels(tile.size, tile.size, tile.pixels);
    s.tileUri = UriText(s.stock);
    s.tileAppId = appId;
    CacheSquircle(s.stock, s.shown, appId);
    ShowSwap(s, image);
    Wh_Log(L"Squircle icon for %s made from Start's icon", appId.c_str());
    return true;
}

// Not laid out or drawn yet, as with a button still sliding in: tried again
// shortly, a limited number of times, then each second for a while. Once the
// quick tries are used up, the tile's made from Start's icon for the app if it
// can be.
void RetrySquircleSoon(IconSwap& s) {
    ++s.retries;
    if (s.retries == kSquircleRetries + 1) {
        auto image = s.image.get();
        if (image && SquircleFromShell(s, image)) return;
    }
    if (s.retries > kSquircleRetries + kSquircleSlowRetries) return;
    auto delay = s.retries > kSquircleRetries
                     ? std::chrono::steady_clock::duration(kSquircleSlowRetryDelay)
                     : std::chrono::steady_clock::duration(
                           std::chrono::milliseconds(kSquircleRetryMs));
    s.retryAt = std::chrono::steady_clock::now() + delay;
    s.retry = true;
    ArmSquircleRetry();
}

// `refused` if drawing it failed outright, as it can for an icon on its own:
// next time, what holds it is drawn instead.
void OnStockPixels(winrt::weak_ref<wuxc::Image> const& weak, wuxm::ImageSource const& stock,
                   int generation, bool refused, std::vector<BYTE> pixels, int w, int h) {
    auto image = weak.get();
    IconSwap* s = image ? FindSwap(image) : nullptr;
    if (!s || s->generation != generation) return;  // gone, or its icon changed since
    s->rendering = false;
    s->render = nullptr;
    if (s->stock != stock || s->look != IconLook::Squircle) return UpdateSwap(*s, image);
    if (refused && !s->renderParent) {
        s->renderParent = true;
        return RetrySquircleSoon(*s);
    }

    IconPixels tile;
    if (!pixels.empty() && w > 0 && h > 0) {
        tile = MakeSquircleIcon(std::move(pixels), w, h, MagnifiedPixels(image, kMacIconScale));
    }
    if (tile.keepStock) {
        s->shown = stock;
        s->tileUri = UriText(stock);
        auto button = s->button.get();
        std::wstring appId = SwapIdentityKey(button);
        s->tileAppId = appId;
        CacheSquircle(stock, s->shown, appId);
        ShowSwap(*s, image);
        return;
    }
    if (!tile.size) return RetrySquircleSoon(*s);
    s->shown = BitmapFromPixels(tile.size, tile.size, tile.pixels);
    s->tileUri = UriText(stock);
    auto button = s->button.get();
    std::wstring appId = SwapIdentityKey(button);
    s->tileAppId = appId;
    CacheSquircle(stock, s->shown, appId);
    ShowSwap(*s, image);
}

std::vector<BYTE> BufferBytes(wss::IBuffer const& buffer) {
    BYTE* data = nullptr;
    winrt::check_hresult(buffer.as<IDockBufferByteAccess>()->Buffer(&data));
    return std::vector<BYTE>(data, data + buffer.Length());
}

// Of `w` x `h` pixels drawn from something `whole` big, the part `rect` covers
// (both in its own units). `w` and `h` become the part's size.
std::vector<BYTE> CropPixels(std::vector<BYTE> const& pixels, int& w, int& h, wf::Rect rect,
                             wf::Size whole) {
    if (whole.Width <= 0 || whole.Height <= 0 || pixels.size() < (size_t)w * h * 4) {
        w = h = 0;
        return {};
    }
    float fx = w / whole.Width, fy = h / whole.Height;
    int x0 = std::clamp((int)std::floor(rect.X * fx), 0, w);
    int y0 = std::clamp((int)std::floor(rect.Y * fy), 0, h);
    int x1 = std::clamp((int)std::ceil((rect.X + rect.Width) * fx), 0, w);
    int y1 = std::clamp((int)std::ceil((rect.Y + rect.Height) * fy), 0, h);
    if (x1 <= x0 || y1 <= y0) {
        w = h = 0;
        return {};
    }
    int cw = x1 - x0, ch = y1 - y0;
    std::vector<BYTE> out((size_t)cw * ch * 4);
    for (int y = 0; y < ch; y++) {
        memcpy(&out[(size_t)y * cw * 4], &pixels[((size_t)(y0 + y) * w + x0) * 4], (size_t)cw * 4);
    }
    w = cw;
    h = ch;
    return out;
}

// Its own pixels if it's a bitmap the mod can read, or else the icon as drawn,
// at its fully magnified size: on its own, or if that's been refused, what
// holds it, cut down to the icon.
void RequestSquircle(IconSwap& s, wuxc::Image const& image) {
    if (s.rendering || !s.stock || s.retries > kSquircleRetries + kSquircleSlowRetries) return;
    if (g_iconsSettling) return WaitForIconsToSettle();
    if (image.Source() != s.stock) return;
    if (image.ActualWidth() <= 0 || image.ActualHeight() <= 0) return RetrySquircleSoon(s);
    auto weak = winrt::make_weak(image);
    auto stock = s.stock;
    int generation = s.generation;
    if (auto bitmap = stock.try_as<wuxm::Imaging::WriteableBitmap>()) {
        s.rendering = true;
        return OnStockPixels(weak, stock, generation, false, BufferBytes(bitmap.PixelBuffer()),
                             bitmap.PixelWidth(), bitmap.PixelHeight());
    }
    auto queue = winrt::Windows::System::DispatcherQueue::GetForCurrentThread();
    if (!queue) return;

    int px = MagnifiedPixels(image, 1.0f);
    wux::UIElement drawn = image;
    int drawnW = px, drawnH = px;
    wf::Rect crop{0, 0, 0, 0};  // the icon in what's drawn; empty for the icon alone
    wf::Size whole{0, 0};       // what's drawn, in the same units
    if (s.renderParent) {
        auto parent = wuxm::VisualTreeHelper::GetParent(image).try_as<wux::FrameworkElement>();
        if (parent && parent.ActualWidth() > 0 && parent.ActualHeight() > 0) {
            crop = image.TransformToVisual(parent).TransformBounds(
                {0, 0, (float)image.ActualWidth(), (float)image.ActualHeight()});
            whole = {(float)parent.ActualWidth(), (float)parent.ActualHeight()};
            float k = px / std::max(1.0f, std::max(crop.Width, crop.Height));
            drawnW = std::max(1, (int)std::ceil(whole.Width * k));
            drawnH = std::max(1, (int)std::ceil(whole.Height * k));
            drawn = parent;
        }
    }

    s.rendering = true;
    wuxm::Imaging::RenderTargetBitmap target;
    auto render = target.RenderAsync(drawn, drawnW, drawnH);
    s.render = render;
    // Each callback holds the count till it's done, the next one included.
    render.Completed([=, pending = TrackPendingCallback()](wf::IAsyncAction const&,
                                                           wf::AsyncStatus status) {
        queue.TryEnqueue([=, pending = pending] {
            if (g_unloading) return;
            Try([&] {
                if (status != wf::AsyncStatus::Completed) {
                    return OnStockPixels(weak, stock, generation,
                                         status == wf::AsyncStatus::Error, {}, 0, 0);
                }
                auto read = target.GetPixelsAsync();
                if (auto image = weak.get()) {
                    IconSwap* swap = FindSwap(image);
                    if (swap && swap->generation == generation) swap->render = read;
                }
                read.Completed([=, pending = pending](auto const& op, wf::AsyncStatus status) {
                    queue.TryEnqueue([=, pending = pending] {
                        if (g_unloading) return;
                        Try([&] {
                            std::vector<BYTE> pixels;
                            if (status == wf::AsyncStatus::Completed) {
                                pixels = BufferBytes(op.GetResults());
                            }
                            int w = target.PixelWidth(), h = target.PixelHeight();
                            if (crop.Width > 0 && !pixels.empty()) {
                                pixels = CropPixels(pixels, w, h, crop, whole);
                            }
                            OnStockPixels(weak, stock, generation, false, std::move(pixels), w,
                                          h);
                        }, L"Squircle icon");
                    });
                });
            }, L"Squircle icon");
        });
    });
}

// =============================================================================
// RECYCLE BIN
// =============================================================================

std::atomic<int> g_trashFull = -1;  // -1 unknown, 0 empty, 1 full
std::atomic<bool> g_trashChecking = false;
PTP_WORK g_trashWork = nullptr;
ULONG g_trashNotify = 0;
[[clang::no_destroy]] wuxm::ImageSource g_trashIcons[2] = {nullptr, nullptr};

wuxm::ImageSource LoadStockTrashIcon(bool full, int px) {
    SHSTOCKICONINFO info{sizeof(info)};
    HICON icon = nullptr;
    if (FAILED(SHGetStockIconInfo(full ? SIID_RECYCLERFULL : SIID_RECYCLER, SHGSI_ICONLOCATION,
                                  &info)) ||
        SHDefExtractIconW(info.szPath, info.iIcon, 0, &icon, nullptr, px) != S_OK || !icon) {
        Wh_Log(L"Couldn't load Windows' Recycle Bin icon");
        return nullptr;
    }

    ICONINFO ii{};
    BITMAP bm{};
    std::vector<BYTE> pixels;
    if (GetIconInfo(icon, &ii)) {
        if (ii.hbmColor && GetObject(ii.hbmColor, sizeof(bm), &bm)) {
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), bm.bmWidth, -bm.bmHeight, 1, 32, BI_RGB};
            pixels.resize((size_t)bm.bmWidth * bm.bmHeight * 4);
            HDC dc = GetDC(nullptr);
            if (GetDIBits(dc, ii.hbmColor, 0, bm.bmHeight, pixels.data(), &bi, DIB_RGB_COLORS) !=
                bm.bmHeight) {
                pixels.clear();
            }
            ReleaseDC(nullptr, dc);
        }
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
    }
    DestroyIcon(icon);
    if (pixels.empty()) return nullptr;

    for (size_t i = 0; i < pixels.size(); i += 4) {  // premultiply
        BYTE a = pixels[i + 3];
        for (int c = 0; c < 3; c++) pixels[i + c] = (BYTE)(pixels[i + c] * a / 255);
    }
    return BitmapFromPixels(bm.bmWidth, bm.bmHeight, pixels);
}

// Built-in MacShell Frosted Glass Trash Icons (Light & Dark, Empty & Full)
// Losslessly embedded 128x128 RGBA PNGs — automatically swap with dock Light/Dark theme.
static constexpr std::string_view kBuiltinTrashLightEmptyB64[] = {
    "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",
};

static constexpr std::string_view kBuiltinTrashLightFullB64[] = {
    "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",
};

static constexpr std::string_view kBuiltinTrashDarkEmptyB64[] = {
    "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",
    "ow6K1AAAAABJRU5ErkJggg==",
};

static constexpr std::string_view kBuiltinTrashDarkFullB64[] = {
    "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",
    "OPHPMdV8hAAAAABJRU5ErkJggg==",
};

wuxm::ImageSource LoadBuiltinTrashIcon(bool full, bool dark, int px) {
    std::span<std::string_view const> chunks =
        dark ? (full ? std::span<std::string_view const>(kBuiltinTrashDarkFullB64)
                     : std::span<std::string_view const>(kBuiltinTrashDarkEmptyB64))
             : (full ? std::span<std::string_view const>(kBuiltinTrashLightFullB64)
                     : std::span<std::string_view const>(kBuiltinTrashLightEmptyB64));
    std::vector<BYTE> pngBytes = DecodeBase64Chunks(chunks);
    int w = 0, h = 0;
    std::vector<BYTE> pixels;
    if (!LoadImagePixelsFromMemory(pngBytes.data(), pngBytes.size(), std::max(64, px), w, h, pixels)) {
        return nullptr;
    }
    wuxm::ImageSource src{nullptr};
    Try([&] { src = BitmapFromPixels(w, h, pixels); }, L"Builtin Trash icon");
    return src;
}

// Loaded once, at the size shown fully magnified, whatever "Use High Resolution
// Icons" is set to. Custom / Icon Pack image takes priority, otherwise uses
// MacShell's built-in Light/Dark frosted glass Trash icon (falling back to Windows' own).
wuxm::ImageSource TrashIcon(bool full, wux::UIElement const& el) {
    auto& icon = g_trashIcons[full];
    if (icon) return icon;
    int px = MagnifiedPixels(el, TrashImageScale(full));
    icon = LoadCustomIconSource(TrashPath(full), px, g_settings.trashBorder);
    if (!icon) icon = LoadBuiltinTrashIcon(full, ActiveIconPackIsDark(), px);
    if (!icon) icon = LoadStockTrashIcon(full, px);
    return icon;
}

// A full bin's image can be bigger or smaller than the empty one's, whose size
// the bin is laid out at; it's scaled from its center.
void ApplyTrashImageScale(Plate& p, bool full) {
    float k = TrashImageScale(full) / TrashIconScale();
    if (k == 1 && !p.trashImageScale) return;
    if (!p.trashImageScale) {
        p.trashImageScale = wuxm::ScaleTransform();
        p.trashImage.RenderTransformOrigin({0.5, 0.5});
        p.trashImage.RenderTransform(p.trashImageScale);
    }
    p.trashImageScale.ScaleX(k);
    p.trashImageScale.ScaleY(k);
}

void UpdateTrashIcons() {
    int full = g_trashFull;
    for (auto& p : *g_plates) {
        if (!p.trashImage || p.trashState == full) continue;
        p.trashState = full;
        Try([&] {
            p.trashImage.Source(TrashIcon(full == 1, p.trashImage));
            ApplyTrashImageScale(p, full == 1);
        }, L"Recycle Bin icon");
    }
}

