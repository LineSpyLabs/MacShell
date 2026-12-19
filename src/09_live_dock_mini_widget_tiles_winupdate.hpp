// =============================================================================
// LIVE DOCK MINI-WIDGET TILES
// Analog Clock · Digital Clock · Live Calendar · CPU & RAM · Live Weather
// Up to 6 simultaneous widgets placed anywhere (Left, Center, Slot #, Right)
// with Auto-Contrast Light/Dark variants and per-widget Custom Click App
// =============================================================================

struct LiveCpuTracker {
    uint64_t prevIdle = 0, prevKernel = 0, prevUser = 0;
    int cpuPct = 0;
    int ramPct = 0;
    bool inited = false;
};
LiveCpuTracker g_liveCpu;

enum class WeatherKind { Sunny, PartlyCloudy, Cloudy, Rain, Storm, Snow, Fog, Windy };
struct LiveWeatherState {
    std::mutex mu;
    bool hasData = false;
    int tempVal = 0;
    bool isFahrenheit = false;
    std::wstring tempLabel = L"--°";
    std::wstring condText = L"Weather";
    std::wstring locName;
    std::wstring fetchedCityKey;
    WeatherKind kind = WeatherKind::PartlyCloudy;
    ULONGLONG lastFetchMs = 0;
    std::atomic<bool> fetching{false};
};
LiveWeatherState g_liveWeather;
PTP_WORK g_weatherWork = nullptr;

// Dynamic WinHTTP fetch (no extra linker libs required, runs on background threadpool).
void CALLBACK FetchLiveWeatherWork(PTP_CALLBACK_INSTANCE, PVOID, PTP_WORK) {
    struct Guard {
        ~Guard() { g_liveWeather.fetching.store(false, std::memory_order_release); }
    } doneGuard;
    if (g_unloading) return;

    std::wstring city = g_settings.weatherCity;
    bool useF = g_settings.weatherFahrenheit;
    while (!city.empty() && iswspace(city.front())) city.erase(city.begin());
    while (!city.empty() && iswspace(city.back())) city.pop_back();

    std::wstring cityEnc;
    for (wchar_t ch : city) {
        if (ch == L' ') cityEnc += L"%20";
        else if (iswalnum(ch) || ch == L',' || ch == L'-' || ch == L'_') cityEnc.push_back(ch);
    }
    std::wstring path = L"/";
    path += cityEnc;
    path += L"?format=%t|%C|%l&";
    path += (useF ? L"u" : L"m");

    HMODULE hWinHttp = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hWinHttp) return;
    using FnOpen = LPVOID(WINAPI*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
    using FnConnect = LPVOID(WINAPI*)(LPVOID, LPCWSTR, WORD, DWORD);
    using FnOpenReq = LPVOID(WINAPI*)(LPVOID, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR*, DWORD);
    using FnSetTimeouts = BOOL(WINAPI*)(LPVOID, int, int, int, int);
    using FnSendReq = BOOL(WINAPI*)(LPVOID, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
    using FnRecvResp = BOOL(WINAPI*)(LPVOID, LPVOID);
    using FnQueryAvail = BOOL(WINAPI*)(LPVOID, LPDWORD);
    using FnReadData = BOOL(WINAPI*)(LPVOID, LPVOID, DWORD, LPDWORD);
    using FnClose = BOOL(WINAPI*)(LPVOID);

    auto pOpen = (FnOpen)GetProcAddress(hWinHttp, "WinHttpOpen");
    auto pConnect = (FnConnect)GetProcAddress(hWinHttp, "WinHttpConnect");
    auto pOpenReq = (FnOpenReq)GetProcAddress(hWinHttp, "WinHttpOpenRequest");
    auto pTimeouts = (FnSetTimeouts)GetProcAddress(hWinHttp, "WinHttpSetTimeouts");
    auto pSend = (FnSendReq)GetProcAddress(hWinHttp, "WinHttpSendRequest");
    auto pRecv = (FnRecvResp)GetProcAddress(hWinHttp, "WinHttpReceiveResponse");
    auto pAvail = (FnQueryAvail)GetProcAddress(hWinHttp, "WinHttpQueryDataAvailable");
    auto pRead = (FnReadData)GetProcAddress(hWinHttp, "WinHttpReadData");
    auto pClose = (FnClose)GetProcAddress(hWinHttp, "WinHttpCloseHandle");

    std::string body;
    if (pOpen && pConnect && pOpenReq && pSend && pRecv && pAvail && pRead && pClose) {
        LPVOID hSess = pOpen(L"MacShell/1.8", 0, nullptr, nullptr, 0);
        if (hSess) {
            if (pTimeouts) pTimeouts(hSess, 4000, 4000, 4000, 4000);
            LPVOID hConn = pConnect(hSess, L"wttr.in", 443, 0);
            if (hConn) {
                LPVOID hReq = pOpenReq(hConn, L"GET", path.c_str(), nullptr, nullptr, nullptr, 0x00800000);
                if (hReq) {
                    if (pSend(hReq, nullptr, 0, nullptr, 0, 0, 0) && pRecv(hReq, nullptr)) {
                        DWORD avail = 0;
                        while (pAvail(hReq, &avail) && avail > 0 && body.size() < 2048) {
                            DWORD toRead = std::min<DWORD>(avail, 1024);
                            std::string chunk(toRead, '\0');
                            DWORD got = 0;
                            if (!pRead(hReq, chunk.data(), toRead, &got) || got == 0) break;
                            body.append(chunk.data(), got);
                        }
                    }
                    pClose(hReq);
                }
                pClose(hConn);
            }
            pClose(hSess);
        }
    }
    FreeLibrary(hWinHttp);
    if (g_unloading || body.empty()) return;

    std::wstring wBody = Utf8ToWide(body);
    while (!wBody.empty() && (wBody.back() == L'\r' || wBody.back() == L'\n' || iswspace(wBody.back()))) {
        wBody.pop_back();
    }
    size_t p1 = wBody.find(L'|');
    if (p1 == std::wstring::npos) return;
    size_t p2 = wBody.find(L'|', p1 + 1);
    std::wstring rawTemp = wBody.substr(0, p1);
    std::wstring rawCond = (p2 != std::wstring::npos) ? wBody.substr(p1 + 1, p2 - p1 - 1) : wBody.substr(p1 + 1);
    std::wstring rawLoc  = (p2 != std::wstring::npos) ? wBody.substr(p2 + 1) : city;

    // Extract integer temperature cleanly (handles "+12°C", "-3°F", etc.)
    bool neg = false;
    bool gotDigit = false;
    int val = 0;
    for (wchar_t ch : rawTemp) {
        if (!gotDigit && ch == L'-') neg = true;
        else if (iswdigit(ch)) { gotDigit = true; val = val * 10 + (ch - L'0'); }
        else if (gotDigit) break;
    }
    if (!gotDigit) return;
    if (neg) val = -val;

    std::wstring lc = LowerTrim(rawCond);
    WeatherKind kind = WeatherKind::PartlyCloudy;
    if (lc.find(L"thunder") != std::wstring::npos || lc.find(L"storm") != std::wstring::npos) {
        kind = WeatherKind::Storm;
    } else if (lc.find(L"snow") != std::wstring::npos || lc.find(L"sleet") != std::wstring::npos ||
               lc.find(L"blizzard") != std::wstring::npos || lc.find(L"ice") != std::wstring::npos) {
        kind = WeatherKind::Snow;
    } else if (lc.find(L"rain") != std::wstring::npos || lc.find(L"drizzle") != std::wstring::npos ||
               lc.find(L"shower") != std::wstring::npos) {
        kind = WeatherKind::Rain;
    } else if (lc.find(L"wind") != std::wstring::npos || lc.find(L"breez") != std::wstring::npos ||
               lc.find(L"gale") != std::wstring::npos || lc.find(L"squall") != std::wstring::npos ||
               lc.find(L"gust") != std::wstring::npos) {
        kind = WeatherKind::Windy;
    } else if (lc.find(L"fog") != std::wstring::npos || lc.find(L"mist") != std::wstring::npos ||
               lc.find(L"haze") != std::wstring::npos) {
        kind = WeatherKind::Fog;
    } else if (lc.find(L"clear") != std::wstring::npos || lc.find(L"sun") != std::wstring::npos) {
        kind = WeatherKind::Sunny;
    } else if (lc.find(L"overcast") != std::wstring::npos || lc.find(L"cloudy") != std::wstring::npos) {
        kind = (lc.find(L"partly") != std::wstring::npos) ? WeatherKind::PartlyCloudy : WeatherKind::Cloudy;
    }

    {
        std::lock_guard lk(g_liveWeather.mu);
        g_liveWeather.hasData = true;
        g_liveWeather.tempVal = val;
        g_liveWeather.isFahrenheit = useF;
        g_liveWeather.tempLabel = std::to_wstring(val) + L"°";
        g_liveWeather.condText = rawCond.empty() ? L"Weather" : rawCond;
        g_liveWeather.locName = rawLoc;
        g_liveWeather.fetchedCityKey = city + (useF ? L"|F" : L"|C");
        g_liveWeather.kind = kind;
        g_liveWeather.lastFetchMs = GetTickCount64();
    }
    if (HWND w = g_modWindow.load()) PostMessage(w, kWeatherUpdatedMessage, 0, 0);
}

void RequestLiveWeatherIfNeeded(bool force = false) {
    if (g_unloading || g_isShellHost || g_isAppProcess) return;
    bool hasWeather = false;
    for (auto const& wc : g_settings.liveWidgets) {
        if (wc.mode == LiveWidgetMode::Weather) { hasWeather = true; break; }
    }
    if (!hasWeather) return;

    std::wstring curKey = g_settings.weatherCity + (g_settings.weatherFahrenheit ? L"|F" : L"|C");
    {
        std::lock_guard lk(g_liveWeather.mu);
        ULONGLONG age = GetTickCount64() - g_liveWeather.lastFetchMs;
        if (!force && g_liveWeather.fetchedCityKey == curKey &&
            g_liveWeather.lastFetchMs != 0 && age < 15ULL * 60ULL * 1000ULL) {
            return;
        }
    }
    if (!g_weatherWork) g_weatherWork = CreateThreadpoolWork(FetchLiveWeatherWork, nullptr, nullptr);
    if (g_weatherWork && !g_liveWeather.fetching.exchange(true, std::memory_order_acq_rel)) {
        SubmitThreadpoolWork(g_weatherWork);
    }
}

[[clang::no_destroy]] std::array<wuxm::ImageSource, 18> g_liveWidgetSources{
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
bool g_liveWidgetMenuOpen = false;
winrt::weak_ref<wux::UIElement> g_liveWidgetMenuFor;

void ClearLiveWidgetSources() {
    for (auto& s : g_liveWidgetSources) s = nullptr;
}

size_t ActiveLiveWidgetCount() {
    size_t n = 0;
    for (auto const& wc : g_settings.liveWidgets) {
        if (wc.mode != LiveWidgetMode::Off) n++;
    }
    return n;
}

bool HasLiveWidget() { return ActiveLiveWidgetCount() > 0; }

int LiveWidgetModeIndex(LiveWidgetMode mode) {
    switch (mode) {
        case LiveWidgetMode::Clock:        return 0;
        case LiveWidgetMode::DigitalClock: return 1;
        case LiveWidgetMode::Calendar:     return 2;
        case LiveWidgetMode::Stats:        return 3;
        case LiveWidgetMode::Weather:      return 4;
        case LiveWidgetMode::Spotlight:    return 5;
        case LiveWidgetMode::Siri:         return 6;
        case LiveWidgetMode::TrayApps:     return 7;
        case LiveWidgetMode::RegionSnip:   return 8;
        default:                           return 0;
    }
}

void SampleLiveSystemStats() {
    FILETIME ftIdle{}, ftKernel{}, ftUser{};
    if (GetSystemTimes(&ftIdle, &ftKernel, &ftUser)) {
        auto toU64 = [](FILETIME ft) {
            return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
        };
        uint64_t idle = toU64(ftIdle), kern = toU64(ftKernel), user = toU64(ftUser);
        if (g_liveCpu.inited) {
            uint64_t dIdle = idle - g_liveCpu.prevIdle;
            uint64_t dTotal = (kern - g_liveCpu.prevKernel) + (user - g_liveCpu.prevUser);
            if (dTotal > 0) {
                double busy = 1.0 - (double)dIdle / (double)dTotal;
                g_liveCpu.cpuPct = std::clamp((int)std::lround(busy * 100.0), 0, 100);
            }
        }
        g_liveCpu.prevIdle = idle;
        g_liveCpu.prevKernel = kern;
        g_liveCpu.prevUser = user;
        g_liveCpu.inited = true;
    }
    MEMORYSTATUSEX ms{sizeof(ms)};
    if (GlobalMemoryStatusEx(&ms)) {
        g_liveCpu.ramPct = std::clamp((int)ms.dwMemoryLoad, 0, 100);
    }
}

std::wstring LiveWidgetTooltipText(LiveWidgetMode mode) {
    SYSTEMTIME lt{};
    GetLocalTime(&lt);
    static constexpr PCWSTR kDays[7] = {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
    static constexpr PCWSTR kMonths[12] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
                                           L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    WCHAR buf[128]{};
    if (mode == LiveWidgetMode::Clock || mode == LiveWidgetMode::DigitalClock) {
        if (g_settings.widgetClock24h) {
            swprintf_s(buf, L"%02d:%02d:%02d · %s, %s %d", lt.wHour, lt.wMinute, lt.wSecond,
                       kDays[lt.wDayOfWeek % 7], kMonths[(lt.wMonth - 1) % 12], lt.wDay);
        } else {
            int h12 = lt.wHour % 12;
            if (h12 == 0) h12 = 12;
            swprintf_s(buf, L"%d:%02d %s · %s, %s %d", h12, lt.wMinute, lt.wHour >= 12 ? L"PM" : L"AM",
                       kDays[lt.wDayOfWeek % 7], kMonths[(lt.wMonth - 1) % 12], lt.wDay);
        }
        return buf;
    }
    if (mode == LiveWidgetMode::Calendar) {
        swprintf_s(buf, L"%s, %s %d, %d", kDays[lt.wDayOfWeek % 7],
                   kMonths[(lt.wMonth - 1) % 12], lt.wDay, lt.wYear);
        return buf;
    }
    if (mode == LiveWidgetMode::Spotlight) return L"Spotlight";
    if (mode == LiveWidgetMode::Siri) return L"AI Assistant";
    if (mode == LiveWidgetMode::TrayApps) return L"Background Apps";
    if (mode == LiveWidgetMode::RegionSnip) return L"Region Snip";
    if (mode == LiveWidgetMode::Weather) {
        std::lock_guard lk(g_liveWeather.mu);
        if (!g_liveWeather.hasData) return L"Weather · Loading...";
        std::wstring tip = g_liveWeather.tempLabel + (g_liveWeather.isFahrenheit ? L"F" : L"C");
        if (!g_liveWeather.condText.empty()) tip += L" · " + g_liveWeather.condText;
        if (!g_liveWeather.locName.empty()) tip += L" · " + g_liveWeather.locName;
        return tip;
    }
    swprintf_s(buf, L"CPU %d%% · RAM %d%%", g_liveCpu.cpuPct, g_liveCpu.ramPct);
    return buf;
}

void OpenLiveWidgetAction(size_t cfgSlot, LiveWidgetMode mode) {
    if (cfgSlot < kMaxLiveWidgets) {
        std::wstring custom = g_settings.liveWidgets[cfgSlot].customApp;
        while (!custom.empty() && (iswspace(custom.front()) || custom.front() == L'"')) custom.erase(custom.begin());
        while (!custom.empty() && (iswspace(custom.back()) || custom.back() == L'"')) custom.pop_back();
        if (!custom.empty()) {
            WCHAR expBuf[MAX_PATH * 2]{};
            DWORD n = ExpandEnvironmentStringsW(custom.c_str(), expBuf, ARRAYSIZE(expBuf));
            std::wstring target = (n > 1 && n < ARRAYSIZE(expBuf)) ? std::wstring(expBuf, n - 1) : custom;
            ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
    }
    if (mode == LiveWidgetMode::Stats) {
        ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    } else if (mode == LiveWidgetMode::Clock || mode == LiveWidgetMode::DigitalClock) {
        if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"ms-clock:", nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
            ShellExecuteW(nullptr, L"open", L"ms-settings:dateandtime", nullptr, nullptr, SW_SHOWNORMAL);
        }
    } else if (mode == LiveWidgetMode::Calendar) {
        if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"outlookcal:", nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
            ShellExecuteW(nullptr, L"open", L"ms-settings:dateandtime", nullptr, nullptr, SW_SHOWNORMAL);
        }
    } else if (mode == LiveWidgetMode::Weather) {
        if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"bingweather:", nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
            ShellExecuteW(nullptr, L"open", L"https://weather.com", nullptr, nullptr, SW_SHOWNORMAL);
        }
    } else if (mode == LiveWidgetMode::Spotlight) {
        MacSpotlight::Toggle(-1);
    } else if (mode == LiveWidgetMode::Siri) {
        MacSpotlight::Toggle(5);
    } else if (mode == LiveWidgetMode::RegionSnip) {
        MacSpotlight::StartSnip(false);
    } else if (mode == LiveWidgetMode::TrayApps) {
        POINT curPt{};
        GetCursorPos(&curPt);
        int anchorCx = curPt.x;
        int dockTopY = curPt.y - 24;
        float dpiScale = 1.0f;
        bool sysLight = SystemUsesLightThemeReg();
        HMONITOR mon = MonitorFromPoint(curPt, MONITOR_DEFAULTTONEAREST);
        wux::FrameworkElement widEl{nullptr};
        if (g_plates) {
            for (auto& p : *g_plates) {
                for (auto const& lw : p.liveWidgets) {
                    if (lw.cfgSlot == cfgSlot && lw.mode == LiveWidgetMode::TrayApps && lw.root) {
                        widEl = lw.root;
                        auto panel = p.panel.get();
                        auto root = panel ? panel.XamlRoot() : nullptr;
                        auto content = root ? root.Content() : nullptr;
                        HWND tbHwnd = PlateWindow(p);
                        RECT tbRect{};
                        if (content && tbHwnd && GetWindowRect(tbHwnd, &tbRect)) {
                            dpiScale = (float)root.RasterizationScale();
                            auto ptW = widEl.TransformToVisual(content).TransformPoint(
                                {(float)widEl.ActualWidth() * 0.5f, 0.0f});
                            auto ptP = panel.TransformToVisual(content).TransformPoint({0.0f, 0.0f});
                            anchorCx = tbRect.left + (int)std::lround(ptW.X * dpiScale);
                            dockTopY = tbRect.top + (int)std::lround((ptP.Y + p.top + p.hideY) * dpiScale);
                            mon = MonitorFromWindow(tbHwnd, MONITOR_DEFAULTTONEAREST);
                            sysLight = SystemIsLight(widEl);
                        }
                        break;
                    }
                }
                if (widEl) break;
            }
        }
        RefreshTrayAppsSnapshotOnUiThread();
        MONITORINFO mi{sizeof(mi)};
        RECT monRect{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (mon && GetMonitorInfoW(mon, &mi)) monRect = mi.rcMonitor;
        if (g_plates) {
            for (auto& p : *g_plates) {
                for (auto& lw : p.liveWidgets) {
                    if (lw.cfgSlot == cfgSlot) lw.press.Reset();
                }
            }
        }
        bool opened = DockStackPopup::ToggleOrOpen(kTrayAppsSlot, anchorCx, dockTopY, monRect, dpiScale, sysLight);
        if (opened) {
            g_folderStackMenuFor = widEl ? winrt::make_weak(widEl.as<wux::UIElement>()) : nullptr;
            g_folderStackFlyoutOpen = true;
            StartFrames();
        } else {
            g_folderStackMenuFor = nullptr;
            g_folderStackFlyoutOpen = false;
        }
    }
}

std::vector<BYTE> RenderLiveWidgetFacePixels(LiveWidgetMode mode, int size, bool darkVariant) {
    std::vector<BYTE> px((size_t)size * size * 4, 0);
    if (!EnsureGdiplus()) return {};
    namespace gp = Gdiplus;
    gp::Bitmap bmp(size, size, size * 4, PixelFormat32bppPARGB, px.data());
    gp::Graphics g(&bmp);
    g.SetSmoothingMode(gp::SmoothingModeHighQuality);
    g.SetCompositingQuality(gp::CompositingQualityHighQuality);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);

    const float S = (float)size;
    SYSTEMTIME lt{};
    GetLocalTime(&lt);

    // Lifted satin dark charcoal-slate (not crushed black) vs crisp satin pearl light tile
    gp::Color darkBgTop(255, 62, 67, 80);
    gp::Color darkBgBot(255, 42, 46, 58);
    gp::Color lightBgTop(255, 252, 253, 255);
    gp::Color lightBgBot(255, 228, 233, 242);

    if (mode == LiveWidgetMode::Calendar) {
        gp::LinearGradientBrush paper(
            gp::PointF(0, 0), gp::PointF(0, S),
            darkVariant ? darkBgTop : lightBgTop,
            darkVariant ? darkBgBot : lightBgBot);
        g.FillRectangle(&paper, 0.0f, 0.0f, S, S);

        float hdrH = S * 0.305f;
        gp::LinearGradientBrush redHdr(
            gp::PointF(0, 0), gp::PointF(0, hdrH),
            darkVariant ? gp::Color(255, 242, 76, 66)  : gp::Color(255, 255, 76, 66),
            darkVariant ? gp::Color(255, 206, 46, 42)  : gp::Color(255, 224, 42, 38));
        g.FillRectangle(&redHdr, 0.0f, 0.0f, S, hdrH);

        // Subtle separator shadow below calendar header
        gp::Pen hdrSep(darkVariant ? gp::Color(70, 12, 14, 22) : gp::Color(38, 120, 24, 24),
                       std::max(1.2f, S * 0.010f));
        g.DrawLine(&hdrSep, 0.0f, hdrH, S, hdrH);

        static constexpr PCWSTR kDow[7] = {L"SUN", L"MON", L"TUE", L"WED", L"THU", L"FRI", L"SAT"};
        auto fam = MakeGdiplusFontFamily(g_settings.fontUi);
        gp::Font fDow(fam.get(), S * 0.158f, gp::FontStyleBold, gp::UnitPixel);
        gp::Font fNum(fam.get(), S * 0.475f, gp::FontStyleBold, gp::UnitPixel);
        gp::StringFormat sf;
        sf.SetAlignment(gp::StringAlignmentCenter);
        sf.SetLineAlignment(gp::StringAlignmentCenter);
        gp::SolidBrush whiteBr(gp::Color(252, 255, 255, 255));
        gp::SolidBrush inkBr(darkVariant ? gp::Color(248, 248, 250, 255) : gp::Color(244, 24, 27, 36));
        g.DrawString(kDow[lt.wDayOfWeek % 7], -1, &fDow, gp::RectF(0, S * 0.015f, S, hdrH), &sf, &whiteBr);
        std::wstring dayStr = std::to_wstring(lt.wDay);
        g.DrawString(dayStr.c_str(), -1, &fNum, gp::RectF(0, hdrH, S, S - hdrH - S * 0.02f), &sf, &inkBr);
    } else if (mode == LiveWidgetMode::Clock) {
        // Authentic macOS Clock (Light & Dark): full-bleed squircle-conforming dial,
        // 60 ray-cast perimeter-hugging ticks, cardinal 12/3/6/9 numerals, Apple paddle hands,
        // and vibrant orange second hand with counterweight.
        gp::LinearGradientBrush bg(
            gp::PointF(0, 0), gp::PointF(0, S),
            darkVariant ? gp::Color(255, 48, 50, 58)   : gp::Color(255, 252, 252, 254),
            darkVariant ? gp::Color(255, 28, 29, 35)   : gp::Color(255, 232, 235, 241));
        g.FillRectangle(&bg, 0.0f, 0.0f, S, S);

        float cx = S * 0.5f, cy = S * 0.5f;

        // Subtle radial center sheen for tactile depth
        {
            gp::GraphicsPath sheenP;
            sheenP.AddEllipse(0.0f, 0.0f, S, S);
            gp::PathGradientBrush sheenBr(&sheenP);
            sheenBr.SetCenterPoint(gp::PointF(cx, cy * 0.82f));
            sheenBr.SetCenterColor(darkVariant ? gp::Color(26, 255, 255, 255) : gp::Color(30, 255, 255, 255));
            int c1 = 1;
            gp::Color edgeC(0, darkVariant ? 10 : 180, darkVariant ? 12 : 186, darkVariant ? 18 : 200);
            sheenBr.SetSurroundColors(&edgeC, &c1);
            g.FillRectangle(&sheenBr, 0.0f, 0.0f, S, S);
        }

        // Compute superellipse exponent matching user's Icon Corner Roundness so all 60 ticks
        // hug the squircle (or circle/square) perimeter evenly without clipping!
        int ir = std::clamp(g_settings.iconRoundness, 0, 100);
        float pExp = (ir <= 46) ? (4.75f + (46 - ir) / 46.0f * 7.0f)
                                : (4.75f - (ir - 46) / 54.0f * 2.75f);
        float aOuter = S * 0.440f;

        gp::Color hourTickCol = darkVariant ? gp::Color(246, 244, 246, 250) : gp::Color(238, 34, 37, 45);
        gp::Color minTickCol  = darkVariant ? gp::Color(135, 168, 174, 186) : gp::Color(150, 148, 154, 166);

        for (int i = 0; i < 60; ++i) {
            float ang = (i * 6.0f - 90.0f) * 0.0174532925f;
            float ca = std::cos(ang), sa = std::sin(ang);
            float denom = std::pow(std::pow(std::fabs(ca), pExp) + std::pow(std::fabs(sa), pExp),
                                   1.0f / pExp);
            float rOuter = aOuter / std::max(0.001f, denom);
            bool isHour = (i % 5 == 0);
            bool isCard = (i % 15 == 0);
            float tickLen = isHour ? (isCard ? S * 0.095f : S * 0.088f) : S * 0.048f;
            float rInner = std::max(S * 0.24f, rOuter - tickLen);
            float tickW = isHour ? (isCard ? S * 0.023f : S * 0.020f) : S * 0.0105f;
            gp::Pen tPen(isHour ? hourTickCol : minTickCol, tickW);
            tPen.SetStartCap(gp::LineCapRound);
            tPen.SetEndCap(gp::LineCapRound);
            g.DrawLine(&tPen, cx + ca * rInner, cy + sa * rInner,
                       cx + ca * rOuter, cy + sa * rOuter);
        }

        // Bold cardinal numerals (12, 3, 6, 9) cleanly nestled inside the cardinal ticks
        {
            auto fam = MakeGdiplusFontFamily(g_settings.fontUi);
            gp::Font fNum(fam.get(), S * 0.145f, gp::FontStyleBold, gp::UnitPixel);
            gp::StringFormat sf;
            sf.SetAlignment(gp::StringAlignmentCenter);
            sf.SetLineAlignment(gp::StringAlignmentCenter);
            gp::SolidBrush numBr(darkVariant ? gp::Color(246, 245, 247, 252) : gp::Color(242, 30, 33, 42));
            float boxW = S * 0.30f, boxH = S * 0.20f;
            float numOff = S * 0.262f;
            g.DrawString(L"12", -1, &fNum, gp::RectF(cx - boxW * 0.5f, cy - numOff - boxH * 0.5f, boxW, boxH), &sf, &numBr);
            g.DrawString(L"3",  -1, &fNum, gp::RectF(cx + numOff - boxW * 0.5f, cy - boxH * 0.5f, boxW, boxH), &sf, &numBr);
            g.DrawString(L"6",  -1, &fNum, gp::RectF(cx - boxW * 0.5f, cy + numOff - boxH * 0.5f, boxW, boxH), &sf, &numBr);
            g.DrawString(L"9",  -1, &fNum, gp::RectF(cx - numOff - boxW * 0.5f, cy - boxH * 0.5f, boxW, boxH), &sf, &numBr);
        }

        float secAng = ((lt.wSecond) * 6.0f - 90.0f) * 0.0174532925f;
        float minAng = ((lt.wMinute + lt.wSecond / 60.0f) * 6.0f - 90.0f) * 0.0174532925f;
        float hrAng  = (((lt.wHour % 12) + lt.wMinute / 60.0f) * 30.0f - 90.0f) * 0.0174532925f;

        // Authentic Apple paddle hands: narrow neck from center + thicker rounded capsule blade
        auto drawPaddleHand = [&](float ang, float neckLen, float totalLen, float bladeW) {
            float ca = std::cos(ang), sa = std::sin(ang);
            float shY = S * 0.010f;
            // Subtle shadow
            gp::Pen shStem(gp::Color(darkVariant ? 95 : 42, 0, 0, 0), bladeW * 0.42f);
            shStem.SetStartCap(gp::LineCapRound);
            shStem.SetEndCap(gp::LineCapRound);
            g.DrawLine(&shStem, cx, cy + shY, cx + ca * neckLen, cy + sa * neckLen + shY);
            gp::Pen shBlade(gp::Color(darkVariant ? 95 : 42, 0, 0, 0), bladeW);
            shBlade.SetStartCap(gp::LineCapRound);
            shBlade.SetEndCap(gp::LineCapRound);
            g.DrawLine(&shBlade, cx + ca * neckLen, cy + sa * neckLen + shY,
                       cx + ca * totalLen, cy + sa * totalLen + shY);

            gp::Color handCol = darkVariant ? gp::Color(255, 248, 250, 255) : gp::Color(252, 18, 20, 26);
            gp::Pen stemPen(handCol, bladeW * 0.42f);
            stemPen.SetStartCap(gp::LineCapRound);
            stemPen.SetEndCap(gp::LineCapRound);
            g.DrawLine(&stemPen, cx, cy, cx + ca * neckLen, cy + sa * neckLen);
            gp::Pen bladePen(handCol, bladeW);
            bladePen.SetStartCap(gp::LineCapRound);
            bladePen.SetEndCap(gp::LineCapRound);
            g.DrawLine(&bladePen, cx + ca * neckLen, cy + sa * neckLen,
                       cx + ca * totalLen, cy + sa * totalLen);
        };

        // Hour & minute center collar
        {
            float cr = S * 0.044f;
            gp::SolidBrush collarBr(darkVariant ? gp::Color(255, 248, 250, 255) : gp::Color(252, 18, 20, 26));
            g.FillEllipse(&collarBr, cx - cr, cy - cr, cr * 2.0f, cr * 2.0f);
        }
        drawPaddleHand(hrAng,  S * 0.082f, S * 0.245f, S * 0.044f);
        drawPaddleHand(minAng, S * 0.088f, S * 0.365f, S * 0.038f);

        // Vibrant macOS orange second hand with counterweight tail
        {
            float ca = std::cos(secAng), sa = std::sin(secAng);
            gp::Pen secSh(gp::Color(darkVariant ? 80 : 38, 0, 0, 0), S * 0.016f);
            secSh.SetStartCap(gp::LineCapRound);
            secSh.SetEndCap(gp::LineCapRound);
            g.DrawLine(&secSh, cx - ca * S * 0.075f, cy - sa * S * 0.075f + S * 0.008f,
                       cx + ca * S * 0.390f, cy + sa * S * 0.390f + S * 0.008f);

            gp::Pen secPen(gp::Color(255, 255, 149, 0), S * 0.016f);
            secPen.SetStartCap(gp::LineCapRound);
            secPen.SetEndCap(gp::LineCapRound);
            g.DrawLine(&secPen, cx - ca * S * 0.075f, cy - sa * S * 0.075f,
                       cx + ca * S * 0.390f, cy + sa * S * 0.390f);

            float pr = S * 0.028f;
            gp::SolidBrush pinOuter(gp::Color(255, 255, 149, 0));
            gp::SolidBrush pinHole(darkVariant ? gp::Color(255, 36, 38, 46) : gp::Color(255, 246, 248, 252));
            g.FillEllipse(&pinOuter, cx - pr, cy - pr, pr * 2.0f, pr * 2.0f);
            g.FillEllipse(&pinHole, cx - pr * 0.44f, cy - pr * 0.44f, pr * 0.88f, pr * 0.88f);
        }
    } else if (mode == LiveWidgetMode::DigitalClock) {
        // Ultra-clean Digital Clock: large centered HH:MM / H:MM only (no AM/PM, no :SS, no progress bar)
        gp::LinearGradientBrush bg(
            gp::PointF(0, 0), gp::PointF(0, S),
            darkVariant ? darkBgTop : lightBgTop,
            darkVariant ? darkBgBot : lightBgBot);
        g.FillRectangle(&bg, 0.0f, 0.0f, S, S);

        auto fam = MakeGdiplusFontFamily(g_settings.fontUi);
        WCHAR timeBuf[16]{};
        bool is24 = g_settings.widgetClock24h;
        int hr = is24 ? lt.wHour : (lt.wHour % 12 == 0 ? 12 : lt.wHour % 12);
        swprintf_s(timeBuf, is24 ? L"%02d:%02d" : L"%d:%02d", hr, lt.wMinute);

        gp::StringFormat sf;
        sf.SetAlignment(gp::StringAlignmentCenter);
        sf.SetLineAlignment(gp::StringAlignmentCenter);

        float fontPx = S * (wcslen(timeBuf) >= 5 ? 0.305f : 0.340f);
        gp::Font fTime(fam.get(), fontPx, gp::FontStyleBold, gp::UnitPixel);
        gp::SolidBrush shBr(darkVariant ? gp::Color(70, 8, 10, 18) : gp::Color(24, 24, 30, 44));
        gp::SolidBrush inkBr(darkVariant ? gp::Color(252, 248, 250, 255) : gp::Color(246, 22, 25, 36));
        g.DrawString(timeBuf, -1, &fTime, gp::RectF(0, S * 0.015f, S, S), &sf, &shBr);
        g.DrawString(timeBuf, -1, &fTime, gp::RectF(0, 0, S, S), &sf, &inkBr);
    } else if (mode == LiveWidgetMode::Weather) {
        WeatherKind wKind = WeatherKind::PartlyCloudy;
        std::wstring tempStr = L"--°";
        {
            std::lock_guard lk(g_liveWeather.mu);
            if (g_liveWeather.hasData) {
                wKind = g_liveWeather.kind;
                tempStr = g_liveWeather.tempLabel;
            }
        }
        bool isNight = (lt.wHour < 6 || lt.wHour >= 19);

        // Weather + Day/Night + Light/Dark matched Apple sky gradients
        gp::Color skyTop(255, 76, 174, 252), skyBot(255, 34, 118, 232);
        auto setSky = [&](BYTE r1, BYTE g1, BYTE b1, BYTE r2, BYTE g2, BYTE b2) {
            skyTop = gp::Color(255, r1, g1, b1);
            skyBot = gp::Color(255, r2, g2, b2);
        };
        if (isNight) {
            switch (wKind) {
                case WeatherKind::Sunny:
                    if (darkVariant) setSky(20, 30, 62, 10, 15, 34);
                    else             setSky(34, 54, 106, 18, 30, 66);
                    break;
                case WeatherKind::PartlyCloudy:
                    if (darkVariant) setSky(26, 38, 72, 14, 21, 44);
                    else             setSky(44, 64, 114, 24, 38, 76);
                    break;
                case WeatherKind::Cloudy:
                    if (darkVariant) setSky(36, 46, 66, 20, 27, 42);
                    else             setSky(54, 68, 96, 32, 43, 66);
                    break;
                case WeatherKind::Rain:
                    if (darkVariant) setSky(26, 39, 58, 14, 22, 36);
                    else             setSky(42, 60, 88, 24, 36, 56);
                    break;
                case WeatherKind::Storm:
                    if (darkVariant) setSky(28, 30, 50, 13, 15, 28);
                    else             setSky(46, 48, 76, 22, 24, 44);
                    break;
                case WeatherKind::Snow:
                    if (darkVariant) setSky(34, 52, 82, 18, 30, 52);
                    else             setSky(54, 78, 116, 32, 48, 78);
                    break;
                case WeatherKind::Fog:
                    if (darkVariant) setSky(44, 52, 66, 26, 32, 44);
                    else             setSky(66, 78, 96, 42, 52, 68);
                    break;
                case WeatherKind::Windy:
                    if (darkVariant) setSky(24, 52, 78, 13, 30, 48);
                    else             setSky(38, 76, 110, 22, 46, 74);
                    break;
            }
        } else {
            switch (wKind) {
                case WeatherKind::Sunny:
                    if (darkVariant) setSky(34, 96, 182, 18, 52, 118);
                    else             setSky(68, 174, 255, 26, 110, 238);
                    break;
                case WeatherKind::PartlyCloudy:
                    if (darkVariant) setSky(42, 96, 168, 22, 54, 108);
                    else             setSky(88, 184, 255, 42, 126, 236);
                    break;
                case WeatherKind::Cloudy:
                    if (darkVariant) setSky(62, 82, 108, 36, 48, 68);
                    else             setSky(130, 168, 204, 82, 120, 162);
                    break;
                case WeatherKind::Rain:
                    if (darkVariant) setSky(44, 64, 88, 24, 38, 56);
                    else             setSky(86, 124, 160, 50, 82, 116);
                    break;
                case WeatherKind::Storm:
                    if (darkVariant) setSky(46, 52, 74, 22, 26, 42);
                    else             setSky(78, 90, 122, 42, 50, 74);
                    break;
                case WeatherKind::Snow:
                    if (darkVariant) setSky(58, 86, 122, 34, 54, 84);
                    else             setSky(138, 192, 234, 90, 148, 204);
                    break;
                case WeatherKind::Fog:
                    if (darkVariant) setSky(72, 86, 104, 44, 54, 68);
                    else             setSky(152, 176, 198, 106, 132, 156);
                    break;
                case WeatherKind::Windy:
                    if (darkVariant) setSky(36, 94, 132, 20, 56, 86);
                    else             setSky(76, 182, 234, 36, 126, 196);
                    break;
            }
        }
        gp::LinearGradientBrush bg(gp::PointF(0, 0), gp::PointF(0, S), skyTop, skyBot);
        g.FillRectangle(&bg, 0.0f, 0.0f, S, S);

        // Soft upper atmospheric glow
        {
            gp::GraphicsPath atmP;
            atmP.AddEllipse(-S * 0.15f, -S * 0.35f, S * 1.30f, S * 0.90f);
            gp::PathGradientBrush atmBr(&atmP);
            atmBr.SetCenterPoint(gp::PointF(S * 0.50f, S * 0.05f));
            atmBr.SetCenterColor(isNight ? gp::Color(36, 130, 172, 255) : gp::Color(48, 255, 255, 255));
            int c1 = 1;
            gp::Color edgeC(0, 255, 255, 255);
            atmBr.SetSurroundColors(&edgeC, &c1);
            g.FillRectangle(&atmBr, 0.0f, 0.0f, S, S * 0.55f);
        }

        // Twinkling stars in clear / partly-cloudy / windy night skies
        if (isNight && (wKind == WeatherKind::Sunny || wKind == WeatherKind::PartlyCloudy ||
                        wKind == WeatherKind::Windy)) {
            static constexpr float kStars[7][3] = {
                {0.18f, 0.17f, 0.011f}, {0.82f, 0.16f, 0.012f}, {0.26f, 0.38f, 0.008f},
                {0.78f, 0.34f, 0.009f}, {0.14f, 0.48f, 0.007f}, {0.87f, 0.44f, 0.008f},
                {0.42f, 0.14f, 0.008f},
            };
            for (int si = 0; si < 7; ++si) {
                float sx = S * kStars[si][0], sy = S * kStars[si][1], sr = S * kStars[si][2];
                gp::SolidBrush stBr(gp::Color((BYTE)(si % 2 == 0 ? 205 : 140), 236, 244, 255));
                g.FillEllipse(&stBr, sx - sr, sy - sr, sr * 2.0f, sr * 2.0f);
            }
        }

        float gx = S * 0.50f, gy = S * 0.34f;

        auto drawSun = [&](float sx, float sy, float r) {
            gp::GraphicsPath glowP;
            float gr = r * 1.65f;
            glowP.AddEllipse(sx - gr, sy - gr, gr * 2.0f, gr * 2.0f);
            gp::PathGradientBrush glowBr(&glowP);
            glowBr.SetCenterColor(gp::Color(130, 255, 232, 112));
            int c1 = 1;
            gp::Color sur(0, 255, 192, 54);
            glowBr.SetSurroundColors(&sur, &c1);
            g.FillPath(&glowBr, &glowP);

            gp::LinearGradientBrush sunBr(gp::PointF(sx - r * 0.3f, sy - r),
                                          gp::PointF(sx + r * 0.3f, sy + r),
                                          gp::Color(255, 255, 234, 96),
                                          gp::Color(255, 255, 158, 24));
            g.FillEllipse(&sunBr, sx - r, sy - r, r * 2.0f, r * 2.0f);
        };

        // True vector crescent moon (zero mismatched circle cutout!)
        auto drawMoon = [&](float mx, float my, float r) {
            gp::GraphicsPath mGlowP;
            float gr = r * 1.65f;
            mGlowP.AddEllipse(mx - gr, my - gr, gr * 2.0f, gr * 2.0f);
            gp::PathGradientBrush mGlowBr(&mGlowP);
            mGlowBr.SetCenterColor(gp::Color(92, 236, 244, 255));
            int c1 = 1;
            gp::Color sur(0, 160, 198, 255);
            mGlowBr.SetSurroundColors(&sur, &c1);
            g.FillPath(&mGlowBr, &mGlowP);

            gp::GraphicsPath moonP(gp::FillModeWinding);
            // Outer arc (265 deg sweep) + inner concave arc forming a crisp Apple crescent
            moonP.AddArc(mx - r, my - r, r * 2.0f, r * 2.0f, -52.0f, 264.0f);
            float pStartX = mx + r * std::cos((-52.0f + 264.0f) * 0.0174532925f);
            float pStartY = my + r * std::sin((-52.0f + 264.0f) * 0.0174532925f);
            float pEndX   = mx + r * std::cos(-52.0f * 0.0174532925f);
            float pEndY   = my + r * std::sin(-52.0f * 0.0174532925f);
            moonP.AddBezier(pStartX, pStartY,
                            mx + r * 0.16f, my + r * 0.42f,
                            mx + r * 0.22f, my - r * 0.44f,
                            pEndX, pEndY);
            moonP.CloseFigure();

            gp::LinearGradientBrush moonBr(gp::PointF(mx - r, my - r), gp::PointF(mx + r, my + r),
                                           gp::Color(255, 255, 248, 214),
                                           gp::Color(255, 240, 212, 128));
            g.FillPath(&moonBr, &moonP);
        };

        // Silky C1-continuous cubic Bezier volumetric cloud (zero V-notches, zero even-odd cutouts!)
        auto buildSmoothCloudPath = [](gp::GraphicsPath& path, float cx, float cy, float cw) {
            static constexpr float kCloudSegs[9][8] = {
                {-0.2900f, +0.2450f, -0.4350f, +0.2450f, -0.4950f, +0.2000f, -0.4950f, +0.0850f},
                {-0.4950f, +0.0850f, -0.4950f, -0.0200f, -0.4400f, -0.0680f, -0.3350f, -0.0680f},
                {-0.3350f, -0.0680f, -0.2800f, -0.0680f, -0.2494f, -0.0401f, -0.2320f, -0.0620f},
                {-0.2320f, -0.0620f, -0.2009f, -0.1011f, -0.1800f, -0.2820f, -0.0200f, -0.2820f},
                {-0.0200f, -0.2820f, +0.1400f, -0.2820f, +0.1785f, -0.1158f, +0.2180f, -0.0820f},
                {+0.2180f, -0.0820f, +0.2393f, -0.0638f, +0.2680f, -0.0880f, +0.3180f, -0.0880f},
                {+0.3180f, -0.0880f, +0.4260f, -0.0880f, +0.4950f, -0.0300f, +0.4950f, +0.0780f},
                {+0.4950f, +0.0780f, +0.4950f, +0.1930f, +0.4350f, +0.2450f, +0.2900f, +0.2450f},
                {+0.2900f, +0.2450f, +0.1900f, +0.2450f, -0.1900f, +0.2450f, -0.2900f, +0.2450f},
            };
            for (int i = 0; i < 9; ++i) {
                path.AddBezier(cx + cw * kCloudSegs[i][0], cy + cw * kCloudSegs[i][1],
                               cx + cw * kCloudSegs[i][2], cy + cw * kCloudSegs[i][3],
                               cx + cw * kCloudSegs[i][4], cy + cw * kCloudSegs[i][5],
                               cx + cw * kCloudSegs[i][6], cy + cw * kCloudSegs[i][7]);
            }
            path.CloseFigure();
        };

        auto drawCloud = [&](float cx, float cy, float cw, bool darkCloud, float alphaScale = 1.0f) {
            BYTE aTop = (BYTE)std::clamp((int)std::lround(252.0f * alphaScale), 0, 255);
            BYTE aBot = (BYTE)std::clamp((int)std::lround(244.0f * alphaScale), 0, 255);

            // Soft ambient shadow beneath cloud
            if (alphaScale > 0.85f) {
                gp::GraphicsPath shP(gp::FillModeWinding);
                buildSmoothCloudPath(shP, cx, cy + cw * 0.055f, cw * 0.98f);
                gp::SolidBrush shBr(gp::Color(isNight ? 58 : 42, 10, 24, 48));
                g.FillPath(&shBr, &shP);
            }

            gp::GraphicsPath clP(gp::FillModeWinding);
            buildSmoothCloudPath(clP, cx, cy, cw);

            gp::Color cTop, cBot;
            if (darkCloud) {
                cTop = isNight ? gp::Color(aTop, 174, 186, 206) : gp::Color(aTop, 210, 220, 234);
                cBot = isNight ? gp::Color(aBot, 104, 116, 138) : gp::Color(aBot, 138, 152, 172);
            } else if (isNight) {
                cTop = gp::Color(aTop, 234, 240, 250);
                cBot = gp::Color(aBot, 164, 178, 202);
            } else {
                cTop = gp::Color(aTop, 255, 255, 255);
                cBot = darkVariant ? gp::Color(aBot, 206, 220, 238) : gp::Color(aBot, 216, 229, 245);
            }
            gp::LinearGradientBrush clBr(gp::PointF(0, cy - cw * 0.30f), gp::PointF(0, cy + cw * 0.27f), cTop, cBot);
            g.FillPath(&clBr, &clP);

            // Volumetric inner dome glow & soft top highlight clipped cleanly inside the cloud
            g.SetClip(&clP);
            gp::GraphicsPath hiP;
            hiP.AddEllipse(cx - cw * 0.32f, cy - cw * 0.34f, cw * 0.62f, cw * 0.44f);
            gp::PathGradientBrush hiBr(&hiP);
            hiBr.SetCenterPoint(gp::PointF(cx - cw * 0.04f, cy - cw * 0.19f));
            hiBr.SetCenterColor(gp::Color((BYTE)std::lround((darkCloud ? 56.0f : 115.0f) * alphaScale), 255, 255, 255));
            int c1 = 1;
            gp::Color hiSur(0, 255, 255, 255);
            hiBr.SetSurroundColors(&hiSur, &c1);
            g.FillPath(&hiBr, &hiP);
            g.ResetClip();
        };

        if (wKind == WeatherKind::Sunny) {
            if (isNight) drawMoon(gx, gy, S * 0.175f);
            else         drawSun(gx, gy, S * 0.175f);
        } else if (wKind == WeatherKind::PartlyCloudy) {
            if (isNight) drawMoon(gx + S * 0.12f, gy - S * 0.08f, S * 0.130f);
            else         drawSun(gx + S * 0.13f, gy - S * 0.08f, S * 0.132f);
            drawCloud(gx - S * 0.045f, gy + S * 0.045f, S * 0.49f, false);
        } else if (wKind == WeatherKind::Cloudy) {
            drawCloud(gx + S * 0.09f, gy - S * 0.075f, S * 0.37f, isNight, 0.72f);
            drawCloud(gx - S * 0.03f, gy + S * 0.035f, S * 0.52f, false);
        } else if (wKind == WeatherKind::Rain) {
            drawCloud(gx, gy - S * 0.045f, S * 0.50f, true);
            gp::Pen dropPen(gp::Color(248, 122, 214, 255), S * 0.025f);
            dropPen.SetStartCap(gp::LineCapRound);
            dropPen.SetEndCap(gp::LineCapRound);
            for (int di = -1; di <= 1; ++di) {
                float dx = gx + di * S * 0.115f;
                float yOff = (di == 0) ? S * 0.022f : 0.0f;
                g.DrawLine(&dropPen, dx + S * 0.018f, gy + S * 0.125f + yOff,
                           dx - S * 0.018f, gy + S * 0.215f + yOff);
            }
        } else if (wKind == WeatherKind::Storm) {
            drawCloud(gx, gy - S * 0.055f, S * 0.51f, true);
            // Crisp golden lightning bolt
            gp::PointF bolt[6] = {
                {gx + S * 0.025f, gy + S * 0.065f},
                {gx - S * 0.055f, gy + S * 0.165f},
                {gx + S * 0.005f, gy + S * 0.165f},
                {gx - S * 0.035f, gy + S * 0.255f},
                {gx + S * 0.068f, gy + S * 0.135f},
                {gx + S * 0.008f, gy + S * 0.135f},
            };
            gp::LinearGradientBrush boltBr(gp::PointF(gx, gy + S * 0.06f), gp::PointF(gx, gy + S * 0.26f),
                                           gp::Color(255, 255, 232, 92), gp::Color(255, 255, 152, 12));
            g.FillPolygon(&boltBr, bolt, 6);
            gp::Pen rainPen(gp::Color(225, 120, 206, 255), S * 0.020f);
            rainPen.SetStartCap(gp::LineCapRound);
            rainPen.SetEndCap(gp::LineCapRound);
            g.DrawLine(&rainPen, gx - S * 0.13f, gy + S * 0.13f, gx - S * 0.16f, gy + S * 0.20f);
            g.DrawLine(&rainPen, gx + S * 0.14f, gy + S * 0.13f, gx + S * 0.11f, gy + S * 0.20f);
        } else if (wKind == WeatherKind::Snow) {
            drawCloud(gx, gy - S * 0.045f, S * 0.50f, false);
            gp::SolidBrush snBr(gp::Color(250, 240, 250, 255));
            for (int di = -1; di <= 1; ++di) {
                float sx = gx + di * S * 0.115f;
                float sy = gy + S * 0.165f + (di == 0 ? S * 0.032f : 0.0f);
                float sr = S * 0.025f;
                g.FillEllipse(&snBr, sx - sr, sy - sr, sr * 2.0f, sr * 2.0f);
            }
        } else if (wKind == WeatherKind::Fog) {
            drawCloud(gx, gy - S * 0.060f, S * 0.48f, false, 0.90f);
            gp::Pen mist1(gp::Color(215, 236, 244, 255), S * 0.028f);
            gp::Pen mist2(gp::Color(168, 226, 238, 252), S * 0.025f);
            mist1.SetStartCap(gp::LineCapRound); mist1.SetEndCap(gp::LineCapRound);
            mist2.SetStartCap(gp::LineCapRound); mist2.SetEndCap(gp::LineCapRound);
            g.DrawLine(&mist1, gx - S * 0.22f, gy + S * 0.135f, gx + S * 0.22f, gy + S * 0.135f);
            g.DrawLine(&mist2, gx - S * 0.16f, gy + S * 0.200f, gx + S * 0.20f, gy + S * 0.200f);
        } else {
            // Windy: smooth cloud + flowing curled wind streamlines
            drawCloud(gx - S * 0.04f, gy - S * 0.055f, S * 0.44f, false, 0.95f);
            gp::Pen windPen(gp::Color(238, 234, 248, 255), S * 0.026f);
            windPen.SetStartCap(gp::LineCapRound);
            windPen.SetEndCap(gp::LineCapRound);
            gp::GraphicsPath w1;
            w1.AddLine(gx - S * 0.22f, gy + S * 0.125f, gx + S * 0.15f, gy + S * 0.125f);
            w1.AddArc(gx + S * 0.105f, gy + S * 0.035f, S * 0.090f, S * 0.090f, 90.0f, -255.0f);
            g.DrawPath(&windPen, &w1);
            gp::GraphicsPath w2;
            w2.AddLine(gx - S * 0.14f, gy + S * 0.195f, gx + S * 0.19f, gy + S * 0.195f);
            w2.AddArc(gx + S * 0.150f, gy + S * 0.195f, S * 0.075f, S * 0.075f, -90.0f, 235.0f);
            g.DrawPath(&windPen, &w2);
        }

        auto fam = MakeGdiplusFontFamily(g_settings.fontUi);
        gp::Font fTemp(fam.get(), S * 0.285f, gp::FontStyleBold, gp::UnitPixel);
        gp::StringFormat sf;
        sf.SetAlignment(gp::StringAlignmentCenter);
        sf.SetLineAlignment(gp::StringAlignmentCenter);
        gp::SolidBrush txtSh(gp::Color(78, 8, 18, 40));
        gp::SolidBrush txtBr(gp::Color(254, 255, 255, 255));
        g.DrawString(tempStr.c_str(), -1, &fTemp, gp::RectF(0, S * 0.590f, S, S * 0.34f), &sf, &txtSh);
        g.DrawString(tempStr.c_str(), -1, &fTemp, gp::RectF(0, S * 0.575f, S, S * 0.34f), &sf, &txtBr);
    } else if (mode == LiveWidgetMode::Stats) {
        // Style A CPU & RAM balanced Activity Rings on lifted satin slate / pearl backdrop
        gp::LinearGradientBrush bg(
            gp::PointF(0, 0), gp::PointF(0, S),
            darkVariant ? darkBgTop : lightBgTop,
            darkVariant ? darkBgBot : lightBgBot);
        g.FillRectangle(&bg, 0.0f, 0.0f, S, S);

        float cx = S * 0.5f, cy = S * 0.5f;
        float stroke = S * 0.082f;
        float rOuter = S * 0.352f;
        float rInner = S * 0.236f;

        gp::Color cpuCol = darkVariant ? gp::Color(255, 64, 196, 255) : gp::Color(255, 0, 122, 255);
        gp::Color ramCol = darkVariant ? gp::Color(255, 56, 218, 158) : gp::Color(255, 28, 174, 86);
        gp::Pen trkCpu(gp::Color(darkVariant ? 62 : 42, cpuCol.GetR(), cpuCol.GetG(), cpuCol.GetB()), stroke);
        gp::Pen trkRam(gp::Color(darkVariant ? 62 : 42, ramCol.GetR(), ramCol.GetG(), ramCol.GetB()), stroke);
        g.DrawEllipse(&trkCpu, cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f);
        g.DrawEllipse(&trkRam, cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);

        float cpuSweep = std::max(8.0f, 360.0f * (g_liveCpu.cpuPct / 100.0f));
        float ramSweep = std::max(8.0f, 360.0f * (g_liveCpu.ramPct / 100.0f));
        gp::Pen arcCpu(cpuCol, stroke);
        arcCpu.SetStartCap(gp::LineCapRound);
        arcCpu.SetEndCap(gp::LineCapRound);
        g.DrawArc(&arcCpu, cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f, -90.0f, cpuSweep);

        gp::Pen arcRam(ramCol, stroke);
        arcRam.SetStartCap(gp::LineCapRound);
        arcRam.SetEndCap(gp::LineCapRound);
        g.DrawArc(&arcRam, cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f, -90.0f, ramSweep);

        auto fam = MakeGdiplusFontFamily(g_settings.fontUi);
        gp::Font fPct(fam.get(), S * 0.185f, gp::FontStyleBold, gp::UnitPixel);
        gp::StringFormat sf;
        sf.SetAlignment(gp::StringAlignmentCenter);
        sf.SetLineAlignment(gp::StringAlignmentCenter);
        gp::SolidBrush txtBr(darkVariant ? gp::Color(250, 248, 250, 255) : gp::Color(244, 22, 26, 36));
        std::wstring num = std::to_wstring(g_liveCpu.cpuPct);
        g.DrawString(num.c_str(), -1, &fPct, gp::RectF(0, 0, S, S), &sf, &txtBr);
    } else if (mode == LiveWidgetMode::Spotlight) {
        gp::LinearGradientBrush bgBr(
            gp::PointF(0, 0), gp::PointF(S, S),
            darkVariant ? gp::Color(255, 34, 42, 68) : gp::Color(255, 72, 162, 255),
            darkVariant ? gp::Color(255, 22, 24, 40) : gp::Color(255, 38, 102, 236));
        g.FillRectangle(&bgBr, 0.0f, 0.0f, S, S);
        gp::GraphicsPath glowP;
        glowP.AddEllipse(S * 0.10f, S * 0.06f, S * 0.80f, S * 0.80f);
        gp::PathGradientBrush gbr(&glowP);
        gp::Color edgeC(0, 120, 190, 255);
        INT cnt = 1;
        gbr.SetCenterColor(gp::Color(darkVariant ? 95 : 110, 180, 225, 255));
        gbr.SetSurroundColors(&edgeC, &cnt);
        g.FillPath(&gbr, &glowP);
        float r = S * 0.21f;
        float lx = S * 0.24f, ly = S * 0.23f;
        gp::Pen shPen(gp::Color(70, 0, 0, 0), S * 0.088f);
        shPen.SetStartCap(gp::LineCapRound); shPen.SetEndCap(gp::LineCapRound);
        g.DrawEllipse(&shPen, lx, ly + S * 0.025f, r * 2.0f, r * 2.0f);
        g.DrawLine(&shPen, lx + r * 1.72f, ly + r * 1.72f + S * 0.025f, S * 0.77f, S * 0.785f);
        gp::Pen fgPen(gp::Color(252, 255, 255, 255), S * 0.082f);
        fgPen.SetStartCap(gp::LineCapRound); fgPen.SetEndCap(gp::LineCapRound);
        g.DrawEllipse(&fgPen, lx, ly, r * 2.0f, r * 2.0f);
        g.DrawLine(&fgPen, lx + r * 1.72f, ly + r * 1.72f, S * 0.77f, S * 0.76f);
    } else if (mode == LiveWidgetMode::Siri) {
        gp::LinearGradientBrush bgBr(
            gp::PointF(0, 0), gp::PointF(0, S),
            darkVariant ? gp::Color(255, 16, 18, 26) : gp::Color(255, 236, 240, 248),
            darkVariant ? gp::Color(255, 8, 10, 16) : gp::Color(255, 214, 222, 238));
        g.FillRectangle(&bgBr, 0.0f, 0.0f, S, S);
        float cx = S * 0.5f, cy = S * 0.5f, r = S * 0.40f;
        gp::GraphicsPath sphere;
        sphere.AddEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
        gp::GraphicsState sv = g.Save();
        g.SetClip(&sphere);
        gp::LinearGradientBrush dome(
            gp::PointF(cx, cy - r), gp::PointF(cx, cy + r),
            gp::Color(255, 3, 4, 7), gp::Color(255, 62, 134, 198));
        gp::Color dCols[6] = {
            gp::Color(255, 3, 4, 7), gp::Color(255, 6, 8, 13),
            gp::Color(255, 14, 22, 36), gp::Color(255, 28, 68, 114),
            gp::Color(255, 58, 136, 204), gp::Color(255, 140, 198, 244)};
        gp::REAL dPos[6] = {0.0f, 0.34f, 0.50f, 0.68f, 0.86f, 1.0f};
        dome.SetInterpolationColors(dCols, dPos, 6);
        g.FillEllipse(&dome, cx - r, cy - r, r * 2.0f, r * 2.0f);
        // Volumetric macOS 27 cyan-white-gold-orange plasma-aurora ribbon
        constexpr int kSteps = 48;
        constexpr float kPiW = 3.14159265f;
        float eqY = cy + r * 0.04f;
        float halfW = r * 0.96f;
        gp::PointF poly[kSteps * 2 + 2];
        gp::PointF midPts[kSteps + 1];
        for (int i = 0; i <= kSteps; ++i) {
            float u = (float)i / kSteps;
            float x = (cx - halfW) + halfW * 2.0f * u;
            float env = std::pow(std::max(0.0f, std::sin(u * kPiW)), 1.55f);
            float wv = (std::sin(u * kPiW * 2.2f - 1.1f) + 0.45f * std::sin(u * kPiW * 3.8f + 0.7f)) * r * 0.14f * env;
            float tk = r * 0.22f * env;
            poly[i] = {x, eqY + wv * 0.85f - tk * 0.82f};
            midPts[i] = {x, eqY + wv};
            poly[kSteps * 2 + 1 - i] = {x, eqY + wv * 1.05f + tk * 0.96f};
        }
        gp::LinearGradientBrush rBr(gp::PointF(cx, eqY - r * 0.28f), gp::PointF(cx, eqY + r * 0.30f),
                                    gp::Color(0, 56, 212, 255), gp::Color(0, 242, 54, 54));
        gp::Color rCols[8] = {
            gp::Color(0, 56, 212, 255), gp::Color(228, 56, 212, 255),
            gp::Color(242, 76, 166, 255), gp::Color(252, 255, 255, 255),
            gp::Color(246, 255, 228, 122), gp::Color(238, 255, 122, 40),
            gp::Color(216, 242, 54, 54), gp::Color(0, 242, 54, 54)};
        gp::REAL rPos[8] = {0.0f, 0.18f, 0.36f, 0.50f, 0.62f, 0.78f, 0.92f, 1.0f};
        rBr.SetInterpolationColors(rCols, rPos, 8);
        g.FillPolygon(&rBr, poly, kSteps * 2 + 2);
        gp::LinearGradientBrush cBr(gp::PointF(cx - halfW, eqY), gp::PointF(cx + halfW, eqY),
                                    gp::Color(0, 255, 255, 255), gp::Color(0, 255, 255, 255));
        gp::Color cCols[5] = {gp::Color(0,255,255,255), gp::Color(220,255,245,198), gp::Color(252,255,255,255),
                              gp::Color(220,255,228,122), gp::Color(0,255,255,255)};
        gp::REAL cPos[5] = {0.0f, 0.20f, 0.50f, 0.80f, 1.0f};
        cBr.SetInterpolationColors(cCols, cPos, 5);
        gp::Pen cPen(&cBr, std::max(2.0f, r * 0.085f));
        cPen.SetStartCap(gp::LineCapRound); cPen.SetEndCap(gp::LineCapRound);
        g.DrawCurve(&cPen, midPts, kSteps + 1, 0.45f);
        // Smooth 9-stop edge-faded cyan-white-amber bottom caustic rim
        gp::LinearGradientBrush botArcBr(gp::PointF(cx - r, cy), gp::PointF(cx + r, cy),
                                         gp::Color(0, 72, 196, 255), gp::Color(0, 255, 130, 72));
        gp::Color baCols[9] = {
            gp::Color(0, 72, 196, 255), gp::Color(72, 72, 196, 255), gp::Color(158, 114, 214, 255),
            gp::Color(220, 230, 242, 255), gp::Color(245, 255, 255, 255), gp::Color(220, 255, 232, 194),
            gp::Color(154, 255, 174, 108), gp::Color(68, 255, 130, 72), gp::Color(0, 255, 130, 72)};
        gp::REAL baPos[9] = {0.0f, 0.08f, 0.18f, 0.34f, 0.50f, 0.66f, 0.82f, 0.92f, 1.0f};
        botArcBr.SetInterpolationColors(baCols, baPos, 9);
        gp::Pen botArcP(&botArcBr, std::max(2.0f, r * 0.055f));
        botArcP.SetStartCap(gp::LineCapRound); botArcP.SetEndCap(gp::LineCapRound);
        g.DrawArc(&botArcP, cx - r + r * 0.04f, cy - r + r * 0.04f, (r - r * 0.04f) * 2.0f, (r - r * 0.04f) * 2.0f, 16.0f, 148.0f);
        g.Restore(sv);
        gp::LinearGradientBrush rimBr(
            gp::PointF(cx, cy - r), gp::PointF(cx, cy + r),
            gp::Color(48, 255, 255, 255), gp::Color(195, 255, 238, 210));
        gp::Pen rim(&rimBr, std::max(1.5f, S * 0.020f));
        g.DrawEllipse(&rim, cx - r, cy - r, r * 2.0f, r * 2.0f);
    } else if (mode == LiveWidgetMode::TrayApps) {
        // Refined Sculpted Chevron Background Apps icon:
        // Cool silver-gray / slate-blue glass surface, bold rounded ^ chevron with soft bevel depth,
        // and a smooth curved blue-gray light arc glowing cleanly underneath the arch of the ^.
        gp::LinearGradientBrush bgBr(
            gp::PointF(0, 0), gp::PointF(0, S),
            darkVariant ? gp::Color(255, 50, 59, 78) : gp::Color(255, 240, 244, 250),
            darkVariant ? gp::Color(255, 20, 25, 36) : gp::Color(255, 198, 210, 228));
        bgBr.SetWrapMode(gp::WrapModeTileFlipXY);
        g.FillRectangle(&bgBr, 0.0f, 0.0f, S, S);

        // Soft upper atmospheric highlight sheen
        {
            gp::GraphicsPath topSheen;
            topSheen.AddEllipse(-S * 0.06f, -S * 0.34f, S * 1.12f, S * 0.70f);
            gp::PathGradientBrush sheenBr(&topSheen);
            sheenBr.SetCenterColor(darkVariant ? gp::Color(52, 162, 196, 255) : gp::Color(150, 255, 255, 255));
            gp::Color edgeC(0, darkVariant ? 80 : 255, darkVariant ? 120 : 255, 255);
            INT cnt = 1;
            sheenBr.SetSurroundColors(&edgeC, &cnt);
            g.FillPath(&sheenBr, &topSheen);
        }

        float cx = S * 0.5f;
        float cy = S * 0.485f;

        // 1. Soft radial blue-gray ambient light pool tucked directly beneath the ^ arch
        {
            gp::GraphicsPath underPool;
            underPool.AddEllipse(cx - S * 0.32f, cy - S * 0.02f, S * 0.64f, S * 0.42f);
            gp::PathGradientBrush poolBr(&underPool);
            poolBr.SetCenterPoint(gp::PointF(cx, cy + S * 0.145f));
            poolBr.SetCenterColor(darkVariant ? gp::Color(125, 108, 178, 255) : gp::Color(125, 104, 158, 242));
            gp::Color edgeC(0, 96, 152, 240);
            INT cnt = 1;
            poolBr.SetSurroundColors(&edgeC, &cnt);
            g.FillPath(&poolBr, &underPool);
        }

        // 2. Curved blue-gray light arc nested beneath the chevron (soft outer halo + luminous core curve)
        {
            float arcW = S * 0.255f;
            float arcY = cy + S * 0.175f;
            float arcDip = S * 0.068f;
            gp::GraphicsPath arcPath;
            arcPath.AddBezier(
                gp::PointF(cx - arcW, arcY),
                gp::PointF(cx - arcW * 0.38f, arcY - arcDip),
                gp::PointF(cx + arcW * 0.38f, arcY - arcDip),
                gp::PointF(cx + arcW, arcY));

            gp::Pen haloPen(darkVariant ? gp::Color(72, 120, 188, 255) : gp::Color(74, 96, 152, 238), S * 0.082f);
            haloPen.SetStartCap(gp::LineCapRound); haloPen.SetEndCap(gp::LineCapRound);
            g.DrawPath(&haloPen, &arcPath);

            gp::LinearGradientBrush arcBr(
                gp::PointF(cx - arcW, arcY), gp::PointF(cx + arcW, arcY),
                darkVariant ? gp::Color(35, 130, 195, 255) : gp::Color(40, 108, 160, 238),
                darkVariant ? gp::Color(35, 130, 195, 255) : gp::Color(40, 108, 160, 238));
            gp::Color arcCols[3] = {
                darkVariant ? gp::Color(24, 128, 192, 255) : gp::Color(28, 104, 156, 234),
                darkVariant ? gp::Color(225, 182, 224, 255) : gp::Color(215, 118, 174, 252),
                darkVariant ? gp::Color(24, 128, 192, 255) : gp::Color(28, 104, 156, 234),
            };
            gp::REAL arcPos[3] = {0.0f, 0.5f, 1.0f};
            arcBr.SetInterpolationColors(arcCols, arcPos, 3);
            gp::Pen corePen(&arcBr, S * 0.036f);
            corePen.SetStartCap(gp::LineCapRound); corePen.SetEndCap(gp::LineCapRound);
            g.DrawPath(&corePen, &arcPath);
        }

        // 3. Sculpted bold upward ^ chevron with clean depth shadow & top specular edge
        {
            float cw = S * 0.235f;
            float ch = S * 0.138f;
            float topY = cy - ch * 0.56f;
            float botY = cy + ch * 0.62f;

            gp::PointF shPts[3] = {
                {cx - cw, botY + S * 0.022f},
                {cx,      topY + S * 0.022f},
                {cx + cw, botY + S * 0.022f}
            };
            gp::Pen shPen(gp::Color(darkVariant ? 128 : 48, 8, 16, 32), S * 0.106f);
            shPen.SetStartCap(gp::LineCapRound); shPen.SetEndCap(gp::LineCapRound); shPen.SetLineJoin(gp::LineJoinRound);
            g.DrawLines(&shPen, shPts, 3);

            gp::PointF chPts[3] = {
                {cx - cw, botY},
                {cx,      topY},
                {cx + cw, botY}
            };
            gp::LinearGradientBrush chBr(
                gp::PointF(cx, topY - S * 0.04f), gp::PointF(cx, botY + S * 0.04f),
                darkVariant ? gp::Color(255, 246, 250, 255) : gp::Color(255, 76, 90, 116),
                darkVariant ? gp::Color(255, 174, 194, 224) : gp::Color(255, 36, 46, 66));
            gp::Pen chPen(&chBr, S * 0.098f);
            chPen.SetStartCap(gp::LineCapRound); chPen.SetEndCap(gp::LineCapRound); chPen.SetLineJoin(gp::LineJoinRound);
            g.DrawLines(&chPen, chPts, 3);

            // Keep light-mode chevron completely solid/clean (no inner white line); keep subtle specular edge on dark mode only
            if (darkVariant) {
                gp::PointF hiPts[3] = {
                    {cx - cw * 0.94f, botY - S * 0.012f},
                    {cx,              topY - S * 0.012f},
                    {cx + cw * 0.94f, botY - S * 0.012f}
                };
                gp::Pen hiPen(gp::Color(96, 255, 255, 255), S * 0.018f);
                hiPen.SetStartCap(gp::LineCapRound); hiPen.SetEndCap(gp::LineCapRound); hiPen.SetLineJoin(gp::LineJoinRound);
                g.DrawLines(&hiPen, hiPts, 3);
            }
        }
    } else if (mode == LiveWidgetMode::RegionSnip) {
        // Sculpted macOS Region Snip / Visual Intelligence Viewfinder Tile
        gp::LinearGradientBrush bgBr(
            gp::PointF(0, 0), gp::PointF(0, S),
            darkVariant ? gp::Color(255, 42, 52, 74) : gp::Color(255, 242, 246, 254),
            darkVariant ? gp::Color(255, 18, 22, 34) : gp::Color(255, 204, 218, 238));
        bgBr.SetWrapMode(gp::WrapModeTileFlipXY);
        g.FillRectangle(&bgBr, 0.0f, 0.0f, S, S);

        Color acc = DockBadgeAccentColor(!darkVariant);
        float cx = S * 0.5f, cy = S * 0.5f;

        // Ambient accent glow inside viewfinder center
        {
            gp::GraphicsPath glowP;
            glowP.AddEllipse(cx - S * 0.34f, cy - S * 0.34f, S * 0.68f, S * 0.68f);
            gp::PathGradientBrush gBr(&glowP);
            gBr.SetCenterColor(gp::Color(darkVariant ? 105 : 82, acc.R, acc.G, acc.B));
            gp::Color edgeC(0, acc.R, acc.G, acc.B);
            INT cnt = 1;
            gBr.SetSurroundColors(&edgeC, &cnt);
            g.FillPath(&gBr, &glowP);
        }

        // Inner dashed selection rectangle
        float rx = S * 0.24f, ry = S * 0.24f, rw = S * 0.52f, rh = S * 0.52f;
        gp::Pen dashPen(darkVariant ? gp::Color(120, 215, 230, 255) : gp::Color(115, 42, 56, 84), S * 0.022f);
        gp::REAL dashPat[2] = {2.4f, 2.2f};
        dashPen.SetDashPattern(dashPat, 2);
        g.DrawRectangle(&dashPen, rx, ry, rw, rh);

        // Bold sculpted 4 viewfinder corner brackets
        float bk = S * 0.145f;
        gp::Pen bkPen(darkVariant ? gp::Color(250, 244, 248, 255) : gp::Color(245, 34, 44, 66), S * 0.064f);
        bkPen.SetStartCap(gp::LineCapRound); bkPen.SetEndCap(gp::LineCapRound); bkPen.SetLineJoin(gp::LineJoinRound);
        gp::PointF tl[3] = {{rx, ry + bk}, {rx, ry}, {rx + bk, ry}};
        gp::PointF tr[3] = {{rx + rw - bk, ry}, {rx + rw, ry}, {rx + rw, ry + bk}};
        gp::PointF bl[3] = {{rx, ry + rh - bk}, {rx, ry + rh}, {rx + bk, ry + rh}};
        gp::PointF br[3] = {{rx + rw - bk, ry + rh}, {rx + rw, ry + rh}, {rx + rw, ry + rh - bk}};
        g.DrawLines(&bkPen, tl, 3);
        g.DrawLines(&bkPen, tr, 3);
        g.DrawLines(&bkPen, bl, 3);
        g.DrawLines(&bkPen, br, 3);

        // Luminous accent crosshair / AI sparkle center
        float cr = S * 0.095f;
        gp::Pen crossP(gp::Color(240, acc.R, acc.G, acc.B), S * 0.046f);
        crossP.SetStartCap(gp::LineCapRound); crossP.SetEndCap(gp::LineCapRound);
        g.DrawLine(&crossP, cx - cr, cy, cx + cr, cy);
        g.DrawLine(&crossP, cx, cy - cr, cx, cy + cr);
        gp::SolidBrush dotB(gp::Color(255, 255, 255, 255));
        float dr = S * 0.032f;
        g.FillEllipse(&dotB, cx - dr, cy - dr, dr * 2.0f, dr * 2.0f);
    }
    return px;
}

wuxm::ImageSource BuildLiveWidgetBitmap(LiveWidgetMode mode, bool darkVariant,
                                        wux::UIElement const& el, float& outScale) {
    constexpr int kFacePx = 320;
    auto rawPx = RenderLiveWidgetFacePixels(mode, kFacePx, darkVariant);
    if (rawPx.empty()) return nullptr;
    int targetPx = std::clamp(MagnifiedPixels(el, kMacIconScale), 96, 256);
    IconPixels tile = MakeSquircleIcon(rawPx, kFacePx, kFacePx, targetPx);
    if (!tile.keepStock && tile.size > 0 && !tile.pixels.empty()) {
        wuxm::ImageSource src{nullptr};
        Try([&] { src = BitmapFromPixels(tile.size, tile.size, tile.pixels); }, L"Live widget");
        if (src) {
            outScale = kMacIconScale;
            return src;
        }
    }
    outScale = 1.0f;
    wuxm::ImageSource src{nullptr};
    Try([&] { src = BitmapFromPixels(kFacePx, kFacePx, rawPx); }, L"Live widget");
    return src;
}

void UpdateLiveWidgetIcons() {
    if (!HasLiveWidget() || !g_plates) return;
    if (g_extraDrag.active || g_extraDrag.holdingPostDrop || g_pendingExtraCommit.pending) return;
    bool anyStats = false, anyWeather = false;
    for (auto const& wc : g_settings.liveWidgets) {
        if (wc.mode == LiveWidgetMode::Stats) anyStats = true;
        if (wc.mode == LiveWidgetMode::Weather) anyWeather = true;
    }
    if (anyStats) SampleLiveSystemStats();
    if (anyWeather) RequestLiveWeatherIfNeeded(false);

    std::array<wuxm::ImageSource, 18> built{
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    std::array<float, 18> scales;
    scales.fill(kMacIconScale);
    for (auto& p : *g_plates) {
        bool darkVar = ResolveDarkVariant(g_settings.widgetVariant, p.isLight);
        for (auto& lw : p.liveWidgets) {
            if (!lw.image) continue;
            int ki = LiveWidgetModeIndex(lw.mode) * 2 + (darkVar ? 1 : 0);
            if (!built[ki]) built[ki] = BuildLiveWidgetBitmap(lw.mode, darkVar, lw.image, scales[ki]);
            if (!built[ki]) continue;
            lw.image.Source(built[ki]);
            lw.appliedIconScale = scales[ki];
            if (!lw.imageScale) {
                lw.imageScale = wuxm::ScaleTransform();
                lw.image.RenderTransformOrigin({0.5, 0.5});
                lw.image.RenderTransform(lw.imageScale);
            }
            lw.imageScale.ScaleX(scales[ki]);
            lw.imageScale.ScaleY(scales[ki]);
            lw.loaded = true;
        }
    }
    g_liveWidgetSources = built;
}

void UpdateLiveWidgetTimer() {
    HWND w = EnsureModWindow();
    if (!w) return;
    if (g_settings.dockEnabled && HasLiveWidget() && !g_unloading) {
        bool fastTick = false;
        for (auto const& wc : g_settings.liveWidgets) {
            if (wc.mode == LiveWidgetMode::Clock || wc.mode == LiveWidgetMode::DigitalClock ||
                wc.mode == LiveWidgetMode::Stats) {
                fastTick = true;
                break;
            }
        }
        SetTimer(w, kLiveWidgetTimer, fastTick ? 1000 : 15000, nullptr);
    } else {
        KillTimer(w, kLiveWidgetTimer);
    }
}

ULONGLONG g_liveWidgetMenuClosedAt = 0;

void ShowLiveWidgetMenu(wux::FrameworkElement const& anchor, size_t cfgSlot, LiveWidgetMode mode) {
    SuppressLabel();
    wuxc::MenuFlyout menu;
    ApplyMenuFlyoutTheme(menu, anchor);
    auto add = [&](PCWSTR text, std::function<void()> action) {
        wuxc::MenuFlyoutItem item;
        item.Text(text);
        item.Click([action](wf::IInspectable const&, wux::RoutedEventArgs const&) { action(); });
        menu.Items().Append(item);
    };
    bool hasCustom = cfgSlot < kMaxLiveWidgets && !g_settings.liveWidgets[cfgSlot].customApp.empty();
    PCWSTR openLbl = hasCustom ? L"Open Custom App"
                     : (mode == LiveWidgetMode::Stats) ? L"Open Task Manager"
                     : (mode == LiveWidgetMode::Weather) ? L"Open Weather"
                     : (mode == LiveWidgetMode::Spotlight) ? L"Open Spotlight"
                     : (mode == LiveWidgetMode::Siri) ? L"Ask AI"
                     : (mode == LiveWidgetMode::TrayApps) ? L"Show Background Apps"
                     : (mode == LiveWidgetMode::RegionSnip) ? L"Snip Screen Region"
                     : (mode == LiveWidgetMode::Clock || mode == LiveWidgetMode::DigitalClock)
                           ? L"Open Clock"
                           : L"Open Calendar";
    if (mode == LiveWidgetMode::RegionSnip && !hasCustom) {
        add(openLbl, [] { MacSpotlight::StartSnip(false, -1, 200); });
    } else {
        add(openLbl, [cfgSlot, mode] { OpenLiveWidgetAction(cfgSlot, mode); });
    }
    if (mode == LiveWidgetMode::Weather) {
        add(L"Refresh Weather", [] { RequestLiveWeatherIfNeeded(true); });
    }
    if (mode == LiveWidgetMode::RegionSnip) {
        auto addW = [&](std::wstring const& text, std::function<void()> action) {
            wuxc::MenuFlyoutItem item;
            item.Text(text);
            item.Click([action](wf::IInspectable const&, wux::RoutedEventArgs const&) { action(); });
            menu.Items().Append(item);
        };
        auto resolveWeb1Lbl = [&]() -> std::wstring {
            std::wstring const& pre = g_settings.siriSnipWebPreset;
            if (!g_settings.siriSnipCustomLabel.empty()) return g_settings.siriSnipCustomLabel;
            if (pre == L"custom" && !g_settings.siriSnipCustomUrl.empty()) return L"Web";
            if (pre == L"gemini") return L"Gemini";
            if (pre == L"chatgpt") return L"ChatGPT";
            if (pre == L"claude") return L"Claude";
            if (pre == L"bing") return L"Bing";
            if (pre == L"yandex") return L"Yandex";
            return L"Lens";
        };
        std::wstring web1Lbl = resolveWeb1Lbl();
        bool hasWeb2 = !g_settings.siriSnipCustomUrl2.empty();
        std::wstring web2Lbl = g_settings.siriSnipCustomLabel2.empty() ? L"Custom" : g_settings.siriSnipCustomLabel2;

        menu.Items().Append(wuxc::MenuFlyoutSeparator());
        addW(L"Region \u2192 Built-in AI", [] { MacSpotlight::StartSnip(false, 0, 200); });
        addW(L"Region \u2192 " + web1Lbl, [] { MacSpotlight::StartSnip(false, 2, 200); });
        if (hasWeb2) {
            addW(L"Region \u2192 " + web2Lbl, [] { MacSpotlight::StartSnip(false, 7, 200); });
        }
        addW(L"Region \u2192 Copy Text (OCR)", [] { MacSpotlight::StartSnip(false, 1, 200); });

        menu.Items().Append(wuxc::MenuFlyoutSeparator());
        addW(L"Full Screen \u2192 Built-in AI", [] { MacSpotlight::StartSnip(true, 0, 220); });
        addW(L"Full Screen \u2192 " + web1Lbl, [] { MacSpotlight::StartSnip(true, 2, 220); });
        if (hasWeb2) {
            addW(L"Full Screen \u2192 " + web2Lbl, [] { MacSpotlight::StartSnip(true, 7, 220); });
        }
        addW(L"Full Screen \u2192 Copy Text (OCR)", [] { MacSpotlight::StartSnip(true, 1, 220); });
        addW(L"Snip Full Screen (Toolbar)", [] { MacSpotlight::StartSnip(true, -1, 220); });
    }
    if (mode == LiveWidgetMode::TrayApps) {
        auto setTrayView = [](FolderStackView nv, PCWSTR nvStr) {
            g_settings.trayAppsView = nv;
            UpdateStackSettingQuiet(L"dockItems.trayAppsView", nvStr);
            DockStackPopup::OnSettingsReloaded();
        };
        FolderStackView curTV = g_settings.trayAppsView;
        menu.Items().Append(wuxc::MenuFlyoutSeparator());
        auto addW = [&](std::wstring const& text, std::function<void()> action) {
            wuxc::MenuFlyoutItem item;
            item.Text(text);
            item.Click([action](wf::IInspectable const&, wux::RoutedEventArgs const&) { action(); });
            menu.Items().Append(item);
        };
        addW(std::wstring(curTV == FolderStackView::Fan  ? L"✓  " : L"    ") + L"View: Fan",  [setTrayView] { setTrayView(FolderStackView::Fan,  L"fan");  });
        addW(std::wstring(curTV == FolderStackView::Grid ? L"✓  " : L"    ") + L"View: Grid", [setTrayView] { setTrayView(FolderStackView::Grid, L"grid"); });
        addW(std::wstring(curTV == FolderStackView::List ? L"✓  " : L"    ") + L"View: List", [setTrayView] { setTrayView(FolderStackView::List, L"list"); });
        auto setTrayNames = [](StackNameMode nm, PCWSTR nmStr) {
            g_settings.trayAppsNamesMode = nm;
            UpdateStackSettingQuiet(L"dockItems.trayAppsNamesMode", nmStr);
            DockStackPopup::OnSettingsReloaded();
        };
        StackNameMode curTN = g_settings.trayAppsNamesMode;
        menu.Items().Append(wuxc::MenuFlyoutSeparator());
        addW(std::wstring(curTN == StackNameMode::Sync   ? L"✓  " : L"    ") + L"Names: Sync",
             [setTrayNames] { setTrayNames(StackNameMode::Sync, L"sync"); });
        addW(std::wstring(curTN == StackNameMode::Always ? L"✓  " : L"    ") + L"Names: Always",
             [setTrayNames] { setTrayNames(StackNameMode::Always, L"always"); });
        addW(std::wstring(curTN == StackNameMode::Hover  ? L"✓  " : L"    ") + L"Names: On Hover",
             [setTrayNames] { setTrayNames(StackNameMode::Hover, L"hover"); });
        addW(std::wstring(curTN == StackNameMode::Hidden ? L"✓  " : L"    ") + L"Names: Hidden",
             [setTrayNames] { setTrayNames(StackNameMode::Hidden, L"hidden"); });
        addW(std::wstring(g_settings.trayAppsCustomIcons ? L"✓  " : L"    ") + L"Sync Custom Icons", [] {
            g_settings.trayAppsCustomIcons = !g_settings.trayAppsCustomIcons;
            UpdateStackSettingQuiet(L"dockItems.trayAppsCustomIcons", g_settings.trayAppsCustomIcons ? L"1" : L"0");
            DockStackPopup::OnSettingsReloaded();
        });
    }
    menu.Items().Append(wuxc::MenuFlyoutSeparator());
    add(L"Edit Dock Settings", [] { OpenSettingsWindow(); });
    menu.Placement(wuxc::Primitives::FlyoutPlacementMode::Top);
    menu.Opened([host = winrt::make_weak(wuxm::VisualTreeHelper::GetParent(anchor).as<wux::UIElement>())](auto&&, auto&&) {
        g_liveWidgetMenuFor = host;
        g_liveWidgetMenuOpen = true;
        StyleTaskbarFlyoutPopups();
        StartFrames();
    });
    menu.Closed([](auto&&, auto&&) {
        g_liveWidgetMenuFor = nullptr;
        g_liveWidgetMenuOpen = false;
        g_liveWidgetMenuClosedAt = GetTickCount64();
    });
    menu.ShowAt(anchor);
}

void AddLiveWidgets(Plate& p, wuxc::Panel const& panel, wux::UIElement const& row) {
    float size = g_size.icon;
    float width = FolderStackWidth();
    for (size_t cfgSlot = 0; cfgSlot < kMaxLiveWidgets; ++cfgSlot) {
        auto const& wc = g_settings.liveWidgets[cfgSlot];
        if (wc.mode == LiveWidgetMode::Off) continue;

        wuxc::Grid tile;
        PlaceInPanel(panel, tile);
        tile.Width(width);
        tile.Height(size);
        tile.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
        PCWSTR wName = (wc.mode == LiveWidgetMode::Clock) ? L"Analog Clock"
                       : (wc.mode == LiveWidgetMode::DigitalClock) ? L"Digital Clock"
                       : (wc.mode == LiveWidgetMode::Calendar) ? L"Live Calendar"
                       : (wc.mode == LiveWidgetMode::Weather) ? L"Weather"
                       : (wc.mode == LiveWidgetMode::Spotlight) ? L"Spotlight"
                       : (wc.mode == LiveWidgetMode::Siri) ? L"AI Assistant"
                       : (wc.mode == LiveWidgetMode::TrayApps) ? L"Background Apps"
                       : (wc.mode == LiveWidgetMode::RegionSnip) ? L"Region Snip"
                                                              : L"CPU & RAM";
        wux::Automation::AutomationProperties::SetName(tile, wName);
        wux::Automation::AutomationProperties::SetAutomationId(
            tile, L"LiveDockWidget_" + std::to_wstring(cfgSlot + 1));

        wuxc::Grid pressHost;
        pressHost.Width(width);
        pressHost.Height(size);
        pressHost.IsHitTestVisible(false);
        wuxc::Image image;
        image.Width(size);
        image.Height(size);
        image.HorizontalAlignment(wux::HorizontalAlignment::Center);
        image.VerticalAlignment(wux::VerticalAlignment::Center);
        image.Stretch(wuxm::Stretch::Uniform);
        pressHost.Children().Append(image);
        tile.Children().Append(pressHost);

        wuxc::Border anchor;
        anchor.VerticalAlignment(wux::VerticalAlignment::Top);
        anchor.Height(0);
        anchor.Margin({0, -kTrashMenuLift * g_size.icon / kDefaultIconSize, 0, 0});
        anchor.IsHitTestVisible(false);
        tile.Children().Append(anchor);
        if (!InsertBesideRow(panel, row, tile)) continue;

        auto& lw = p.liveWidgets.emplace_back();
        lw.cfgSlot = cfgSlot;
        lw.mode = wc.mode;
        lw.placement = wc.placement;
        lw.customSlot = wc.customSlot;
        lw.order = wc.order;
        lw.isLeftPlaced = (wc.placement == WidgetPlacement::Left);
        lw.isRightPlaced = (wc.placement == WidgetPlacement::Right);
        lw.root = tile;
        lw.pressHost = pressHost;
        lw.image = image;
        lw.anchor = anchor;
        lw.loaded = false;
        lw.press.Attach(tile, pressHost, width, size);
        if (wc.placement == WidgetPlacement::Right && g_settings.dividerBeforeTrash && !p.divider) {
            p.divider = AddDivider(panel, row);
        }

        auto tileWeak = winrt::make_weak(tile.as<wux::FrameworkElement>());
        auto panelWeak = winrt::make_weak(panel);
        auto rowWeak = winrt::make_weak(row);
        lw.dragPressed = tile.PointerPressed(
            winrt::auto_revoke,
            [tileWeak, panelWeak, rowWeak, cfgSlot](wf::IInspectable const&,
                                                    wuxi::PointerRoutedEventArgs const& e) {
                if (auto tlEl = tileWeak.get()) {
                    if (auto pnEl = panelWeak.get()) {
                        if (auto rwEl = rowWeak.get()) {
                            Try([&] { BeginExtraPointerPress(tlEl, pnEl, rwEl, ExtraDragKind::Widget, cfgSlot, e); });
                        }
                    }
                }
            });
        // Drag movement & drop tracked cleanly in StepExtraDrag() via Win32 cursor polling.

        LiveWidgetMode modeCopy = wc.mode;
        lw.tapped = tile.Tapped(
            winrt::auto_revoke,
            [cfgSlot, modeCopy](wf::IInspectable const&, wuxi::TappedRoutedEventArgs const& e) {
                e.Handled(true);
                if (g_extraDrag.active || GetTickCount64() < g_extraDrag.suppressTapUntil) return;
                OpenLiveWidgetAction(cfgSlot, modeCopy);
            });
        auto openCtx = [anchorWeak = winrt::make_weak(anchor), cfgSlot, modeCopy] {
            static ULONGLONG lastOpened = 0;
            ULONGLONG now = GetTickCount64();
            if (g_liveWidgetMenuOpen || (now - lastOpened) < 250 || (now - g_liveWidgetMenuClosedAt) < 400) return;
            lastOpened = now;
            if (auto el = anchorWeak.get()) Try([&] { ShowLiveWidgetMenu(el, cfgSlot, modeCopy); });
        };
        lw.rightTapped = tile.RightTapped(
            winrt::auto_revoke,
            [openCtx](wf::IInspectable const&, wuxi::RightTappedRoutedEventArgs const& e) {
                e.Handled(true);
                openCtx();
            });
        lw.contextRequested = tile.ContextRequested(
            winrt::auto_revoke,
            [openCtx](wux::UIElement const&, wuxi::ContextRequestedEventArgs const& e) {
                e.Handled(true);
                openCtx();
            });
    }
    UpdateLiveWidgetTimer();
    RequestLiveWeatherIfNeeded(false);
}

Plate::LiveWidgetEl* LiveWidgetAt(Plate& p, int idx) {
    if (idx < 0) return nullptr;
    int cur = 0;
    for (auto& lw : p.liveWidgets) {
        if (cur == idx) return &lw;
        cur++;
    }
    return nullptr;
}

void SetLiveWidgetScale(Plate& p, int idx, float s, float tx, float dividerTx, float liftY = 0.0f) {
    auto* lw = LiveWidgetAt(p, idx);
    if (!lw || !lw->root) return;
    if (!lw->transform) {
        lw->transform = wuxm::CompositeTransform();
        lw->root.RenderTransform(lw->transform);
    }
    float size = g_size.icon;
    auto& t = lw->transform;
    t.CenterX(FolderStackWidth() / 2);
    t.CenterY(size);
    t.ScaleX(s);
    t.ScaleY(s);
    t.TranslateX(tx);
    t.TranslateY(liftY);
    if (lw->isFirstRightItem && p.divider) {
        SetTranslation(p.divider, dividerTx);
    }
}

// >>> MODULE_HEADER_BEGIN
// Module:  src/05_indicators_badges_progress.hpp
// Purpose: Running dots, Hybrid dots, macOS notification badges, smooth morphing progress bars (Mac/Hybrid/Windows), and drag-dimming.
// <<< MODULE_HEADER_END
