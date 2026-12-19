// ---- Squircle tiles ----
// The icon's pixels, read straight from its bitmap, or else from the icon as
// drawn. If it's mostly opaque and square, it's a tile already: cropped to fill
// the squircle, but only if each side is flat between its corners, right up to
// its edge. Otherwise it's a shape, shrunk onto a tile of the Squircle color:
// for Auto, light, or dark if its outline is light (see TileColors).

constexpr int kAlphaShown = 64;              // counts as part of the icon
constexpr int kAlphaSolid = 224;             // counts as solid
constexpr float kTileMinCoverage = 0.84f;    // solid share of its bounds, to be a tile
constexpr float kTileMinAspect = 0.9f;
constexpr float kTileFlatFrom = 0.25f;       // a side's flat middle starts this far along it
constexpr float kTileFlatShare = 0.9f;       // of that middle, solid
constexpr float kTileEdgeDepth = 0.03f;      // how far in from its edge, of the icon's size
constexpr float kTileTrim = 0.015f;          // of a tile's own edge, cut off
constexpr float kShapeSize = 0.72f;          // a shape on its tile, of the tile's size
constexpr float kLongShapeSize = 0.8f;       // a long one, by its longer side
constexpr float kDarkTileFrom = 0.55f;       // a shape's edge lightness that gets a dark tile
constexpr float kPreferLightDarkFrom = 0.75f;  // the same, for Prefer Light
constexpr float kPreferDarkLightUpTo = 0.35f;  // and the lightest that's light, for Prefer Dark
constexpr float kTileCorner = 0.232f;        // corner radius, of the tile's size
constexpr float kTileShadowBlur = 0.012f;    // of the tile's size
constexpr float kTileShadowDrop = 0.01f;
constexpr float kTileShadowOpacity = 0.3f;
constexpr std::array<Color, 2> kLightTile{{{255, 0xF2, 0xF3, 0xF5}, {255, 0xDC, 0xDD, 0xE2}}};
constexpr std::array<Color, 2> kDarkTile{{{255, 0x3D, 0x3D, 0x41}, {255, 0x1E, 0x1E, 0x21}}};
constexpr float kCustomTileShade = 0.08f;    // a custom tile's bottom, darker than its top
constexpr int kSquircleRetries = 50;         // while the icon isn't laid out or drawn yet,
constexpr int kSquircleSlowRetries = 30;     // then these, as with a button that arrives late
constexpr auto kSquircleSlowRetryDelay = std::chrono::milliseconds(1000);
constexpr size_t kSquircleCacheSize = 64;

ULONG_PTR g_gdiplus = 0;
std::mutex g_gdiplusMutex;

bool EnsureGdiplus() {
    std::lock_guard lock(g_gdiplusMutex);
    Gdiplus::GdiplusStartupInput input;
    if (!g_gdiplus && Gdiplus::GdiplusStartup(&g_gdiplus, &input, nullptr) != Gdiplus::Ok) {
        g_gdiplus = 0;
    }
    return g_gdiplus != 0;
}

inline Gdiplus::FontFamily* GetCachedUiFontFamily(bool clearCache = false);
inline Gdiplus::FontFamily* GetCachedUiSemiboldFamily(bool clearCache = false);
inline Gdiplus::FontFamily* GetCachedSpotlightFontFamily(bool clearCache = false);
inline Gdiplus::FontFamily* GetCachedSpotlightSemiboldFamily(bool clearCache = false);
inline Gdiplus::FontFamily* GetCachedStackFontFamily(bool clearCache = false);

void ShutdownGdiplus() {
    GetCachedUiFontFamily(true);
    GetCachedUiSemiboldFamily(true);
    GetCachedSpotlightFontFamily(true);
    GetCachedSpotlightSemiboldFamily(true);
    GetCachedStackFontFamily(true);
    std::lock_guard lock(g_gdiplusMutex);
    if (g_gdiplus) Gdiplus::GdiplusShutdown(g_gdiplus);
    g_gdiplus = 0;
}

// =============================================================================
// CUSTOM FONT LIBRARY (.ttf / .otf lazy private loader + built-in presets)
// =============================================================================

struct CustomFontSlot {
    std::wstring path;
    std::wstring familyName;
    std::unique_ptr<Gdiplus::PrivateFontCollection> gdiColl;
    bool gdiResAdded = false;
};

std::mutex g_fontStoreMutex;
[[clang::no_destroy]] std::array<CustomFontSlot, 3> g_customFonts;
std::atomic<uint64_t> g_fontStoreGen = 1;

void ReleaseCustomFontSlotLocked(CustomFontSlot& slot) {
    if (slot.gdiResAdded && !slot.path.empty()) {
        RemoveFontResourceExW(slot.path.c_str(), FR_PRIVATE, nullptr);
    }
    slot.gdiResAdded = false;
    slot.gdiColl.reset();
    slot.path.clear();
    slot.familyName.clear();
}

void SyncCustomFontPaths(std::array<std::wstring, 3> const& paths) {
    // Fast path: check if anything actually needs loading or unloading before touching GDI+.
    bool anyNonEmpty = false;
    {
        std::lock_guard lock(g_fontStoreMutex);
        bool differs = false;
        for (int i = 0; i < 3; i++) {
            if (!paths[i].empty()) anyNonEmpty = true;
            if (paths[i] != g_customFonts[i].path) differs = true;
        }
        if (!differs) return;
        if (!anyNonEmpty) {
            bool anyLoaded = false;
            for (auto& slot : g_customFonts) {
                if (!slot.path.empty() || slot.gdiColl || slot.gdiResAdded) {
                    ReleaseCustomFontSlotLocked(slot);
                    anyLoaded = true;
                }
            }
            if (anyLoaded) g_fontStoreGen.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
    if (!EnsureGdiplus()) return;
    std::lock_guard lock(g_fontStoreMutex);
    bool anyChanged = false;
    for (int i = 0; i < 3; i++) {
        auto& slot = g_customFonts[i];
        std::wstring clean = paths[i];
        if (!clean.empty()) {
            DWORD attrs = GetFileAttributesW(clean.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                clean.clear();
            }
        }
        if (clean == slot.path) continue;
        anyChanged = true;
        ReleaseCustomFontSlotLocked(slot);
        if (clean.empty()) continue;

        auto coll = std::make_unique<Gdiplus::PrivateFontCollection>();
        if (coll->AddFontFile(clean.c_str()) == Gdiplus::Ok) {
            INT count = coll->GetFamilyCount();
            if (count > 0) {
                std::vector<Gdiplus::FontFamily> fams((size_t)count);
                INT found = 0;
                if (coll->GetFamilies(count, fams.data(), &found) == Gdiplus::Ok && found > 0) {
                    WCHAR nameBuf[LF_FACESIZE]{};
                    if (fams[0].GetFamilyName(nameBuf) == Gdiplus::Ok && nameBuf[0]) {
                        slot.path = clean;
                        slot.familyName = nameBuf;
                        slot.gdiColl = std::move(coll);
                        slot.gdiResAdded =
                            (AddFontResourceExW(clean.c_str(), FR_PRIVATE, nullptr) > 0);
                    }
                }
            }
        }
    }
    if (anyChanged) g_fontStoreGen.fetch_add(1, std::memory_order_relaxed);
}

void EnsureCustomFontsSynced() {
    if (g_isShellHost || g_unloading) return;
    SyncCustomFontPaths({g_settings.fontCustom[0], g_settings.fontCustom[1],
                         g_settings.fontCustom[2]});
}

void ShutdownCustomFonts() {
    std::lock_guard lock(g_fontStoreMutex);
    for (auto& slot : g_customFonts) ReleaseCustomFontSlotLocked(slot);
}

int CustomFontSlotIndex(std::wstring_view choice) {
    if (choice == L"custom1") return 0;
    if (choice == L"custom2") return 1;
    if (choice == L"custom3") return 2;
    return -1;
}

std::wstring CustomFontFamilyName(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= 3) return {};
    EnsureCustomFontsSynced();
    std::lock_guard lock(g_fontStoreMutex);
    return g_customFonts[slotIdx].familyName;
}

std::wstring CustomFontFilePath(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= 3) return {};
    EnsureCustomFontsSynced();
    std::lock_guard lock(g_fontStoreMutex);
    return g_customFonts[slotIdx].path;
}

std::vector<PCWSTR> BuiltinFontCandidates(std::wstring_view choice) {
    if (choice == L"modernSerif") {
        return {L"Bodoni MT", L"Playfair Display", L"Didot", L"Baskerville Old Face", L"Georgia",
                L"Times New Roman"};
    }
    if (choice == L"editorialSerif") {
        return {L"Georgia", L"Cambria", L"Times New Roman"};
    }
    if (choice == L"geometric") {
        return {L"Bahnschrift", L"Century Gothic", L"Segoe UI Variable Text", L"Segoe UI"};
    }
    if (choice == L"mono") {
        return {L"Cascadia Mono", L"Consolas", L"Courier New"};
    }
    return {L"Segoe UI Variable Text", L"Segoe UI Variable", L"Segoe UI"};
}

// Creates a Gdiplus::FontFamily matching `choice` (built-in preset or imported custom slot).
// Caller receives a valid owned FontFamily (fallback Segoe UI).
std::unique_ptr<Gdiplus::FontFamily> MakeGdiplusFontFamily(std::wstring_view choice,
                                                           std::wstring* outName = nullptr) {
    EnsureGdiplus();
    int slotIdx = CustomFontSlotIndex(choice);
    if (slotIdx >= 0) {
        EnsureCustomFontsSynced();
        std::lock_guard lock(g_fontStoreMutex);
        auto const& slot = g_customFonts[slotIdx];
        if (slot.gdiColl && !slot.familyName.empty()) {
            auto fam = std::make_unique<Gdiplus::FontFamily>(slot.familyName.c_str(),
                                                             slot.gdiColl.get());
            if (fam->IsAvailable()) {
                if (outName) *outName = slot.familyName;
                return fam;
            }
        }
    }
    for (PCWSTR cand : BuiltinFontCandidates(choice)) {
        // GDI+ cannot interpret OpenType variable font axes/HVAR properly (causes uneven glyph weights & typing shift);
        // skip variable fonts here so GDI+ uses crisp static Segoe UI while DirectWrite keeps variable fonts.
        if (wcscmp(cand, L"Segoe UI Variable Text") == 0 || wcscmp(cand, L"Segoe UI Variable") == 0) continue;
        auto fam = std::make_unique<Gdiplus::FontFamily>(cand);
        if (fam->IsAvailable()) {
            if (outName) *outName = cand;
            return fam;
        }
    }
    if (outName) *outName = L"Segoe UI";
    return std::make_unique<Gdiplus::FontFamily>(L"Segoe UI");
}

Gdiplus::Color GdiColor(Color c) { return Gdiplus::Color(c.A, c.R, c.G, c.B); }

// Three box blurs, close to a Gaussian blur with standard deviation `sigma`.
void Blur(std::vector<float>& v, int w, int h, float sigma) {
    int r = (int)std::lround((std::sqrt(4 * sigma * sigma + 1) - 1) / 2);
    if (r < 1) return;
    std::vector<float> tmp(v.size());
    auto pass = [r](float const* src, float* dst, int lines, int length, int step, int lineStep) {
        for (int line = 0; line < lines; line++) {
            float const* s = src + (size_t)line * lineStep;
            float* d = dst + (size_t)line * lineStep;
            float sum = 0;
            for (int k = -r; k <= r; k++) sum += s[std::clamp(k, 0, length - 1) * step];
            for (int i = 0; i < length; i++) {
                d[i * step] = sum / (2 * r + 1);
                sum += s[std::min(i + r + 1, length - 1) * step] - s[std::max(i - r, 0) * step];
            }
        }
    };
    for (int i = 0; i < 3; i++) {
        pass(v.data(), tmp.data(), h, w, 1, w);  // rows
        pass(tmp.data(), v.data(), w, h, w, 1);  // columns
    }
}

// Builds a smooth icon outline for `roundness` in 0..100:
//   0      = sharp square
//   1..65  = Apple PaintCode squircle (46 = classic macOS 0.232 corner)
//   66..99 = C1-smooth 16-control-point interpolation from max squircle to circle
//   100    = full circle / ellipse
void BuildIconShapePath(float x, float y, float sw, float sh, int roundness,
                        Gdiplus::GraphicsPath& outPath) {
    namespace gp = Gdiplus;
    roundness = std::clamp(roundness, 0, 100);
    if (roundness <= 0) {
        outPath.AddRectangle(gp::RectF(x, y, sw, sh));
        return;
    }
    if (roundness >= 100) {
        outPath.AddEllipse(gp::RectF(x, y, sw, sh));
        return;
    }
    float side = std::min(sw, sh);
    float maxR = side / (2.0f * kCornerReach);
    if (roundness <= 65) {
        float r = std::min(maxR, (roundness / 46.0f) * kTileCorner * side);
        std::vector<gp::PointF> pts;
        for (auto& pt : Squircle(x, y, sw, sh, r, r)) pts.push_back({pt.X, pt.Y});
        outPath.AddBeziers(pts.data(), (INT)pts.size());
        outPath.CloseFigure();
        return;
    }
    // 5 symmetric cubic Bezier segments matching kCorner[16] for a quarter circle of radius 0.5.
    constexpr float kAngles[6] = {0.0f, 0.25f, 0.30f, 1.27079633f, 1.32079633f, 1.57079633f};
    std::array<std::pair<float, float>, 16> circ;
    int idx = 0;
    for (int seg = 0; seg < 5; seg++) {
        float a0 = kAngles[seg], a1 = kAngles[seg + 1];
        float da = a1 - a0;
        float k = (4.0f / 3.0f) * std::tan(da * 0.25f);
        float p0x = 0.5f * (1.0f - std::sin(a0)), p0y = 0.5f * (1.0f - std::cos(a0));
        float p3x = 0.5f * (1.0f - std::sin(a1)), p3y = 0.5f * (1.0f - std::cos(a1));
        float p1x = p0x - k * 0.5f * std::cos(a0), p1y = p0y + k * 0.5f * std::sin(a0);
        float p2x = p3x + k * 0.5f * std::cos(a1), p2y = p3y - k * 0.5f * std::sin(a1);
        if (seg == 0) circ[idx++] = {p0x, p0y};
        circ[idx++] = {p1x, p1y};
        circ[idx++] = {p2x, p2y};
        circ[idx++] = {p3x, p3y};
    }

    float t = (roundness - 65.0f) / 35.0f;
    float rMaxUnit = 0.5f / kCornerReach;
    struct Corner { float cx, cy, inX, inY, outX, outY; };
    Corner corners[] = {{x + sw, y, -1, 0, 0, 1}, {x + sw, y + sh, 0, -1, -1, 0},
                        {x, y + sh, 1, 0, 0, -1}, {x, y, 0, 1, 1, 0}};
    std::vector<gp::PointF> pts;
    pts.reserve(72);
    for (auto& c : corners) {
        for (int i = 0; i < 16; i++) {
            float inU = kCorner[i][0] * rMaxUnit * (1.0f - t) + circ[i].first * t;
            float outU = kCorner[i][1] * rMaxUnit * (1.0f - t) + circ[i].second * t;
            gp::PointF pt{c.cx + (inU * c.inX + outU * c.outX) * sw,
                          c.cy + (inU * c.inY + outU * c.outY) * sh};
            if (i == 0 && !pts.empty()) {
                pts.push_back(pts.back());
                pts.push_back(pt);
            }
            pts.push_back(pt);
        }
    }
    outPath.AddBeziers(pts.data(), (INT)pts.size());
    outPath.CloseFigure();
}

// Translucent macOS glass inner border clipped strictly inside `borderPath` so
// icon size never grows. Light/white icons get a clearly visible dark glass rim;
// dark/colorful icons keep the crisp bright white/accent glass highlight.
void DrawTileBorder(Gdiplus::Graphics& g, Gdiplus::GraphicsPath const& borderPath, float bx,
                    float by, float sw, float sh, bool lightEdge, bool hasAccent, Color accent) {
    namespace gp = Gdiplus;
    if (g_settings.tileBorder == TileBorder::Off || g_settings.tileBorderStrength <= 0) return;
    float strength = g_settings.tileBorderStrength / 100.0f;
    float side = std::min(sw, sh);

    auto blendColor = [](Color base, Color over, float f) -> Color {
        f = std::clamp(f, 0.0f, 1.0f);
        auto ch = [f](uint8_t a, uint8_t b) {
            return (uint8_t)std::clamp((int)std::lround(a * (1.0f - f) + b * f), 0, 255);
        };
        return {base.A, ch(base.R, over.R), ch(base.G, over.G), ch(base.B, over.B)};
    };

    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g.SetClip(&borderPath);

    if (lightEdge) {
        // Exact same single-stroke width and 45-degree diagonal rhythm as dark icons,
        // rendered in clean neutral platinum-silver so it separates cleanly from both
        // the white tile (~240) and a dark dock (~30) without looking dark or muddy.
        Color rimRgb{255, 108, 112, 120};
        if (g_settings.tileBorder == TileBorder::Accent && hasAccent) {
            Color cleanAccent = ShiftLightness(accent, 0.48f - Lightness(accent));
            rimRgb = blendColor(rimRgb, cleanAccent, 0.45f);
        }
        uint8_t aPeak = (uint8_t)std::clamp((int)std::lround(strength * 255.0f * 1.50f), 0, 225);
        uint8_t aMid = (uint8_t)std::clamp((int)std::lround(strength * 255.0f * 0.88f), 0, 185);
        uint8_t aMin = (uint8_t)std::clamp((int)std::lround(strength * 255.0f * 0.14f), 0, 38);
        gp::LinearGradientBrush rimBrush(gp::PointF(bx, by), gp::PointF(bx + sw, by + sh),
                                         gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B),
                                         gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B));
        gp::Color cols[5] = {
            gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aMid, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aMin, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aMid, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B),
        };
        gp::REAL pos[5] = {0.0f, 0.25f, 0.50f, 0.75f, 1.0f};
        rimBrush.SetInterpolationColors(cols, pos, 5);
        gp::Pen rimPen(&rimBrush, std::max(2.0f, side * 0.037f));
        rimPen.SetLineJoin(gp::LineJoinRound);
        g.DrawPath(&rimPen, &borderPath);
    } else {
        // 45-degree diagonal glass specular rim for dark/colorful icons:
        // bright at top-left (0.0) and bottom-right (1.0), fading smoothly toward 0.5.
        Color rimRgb{255, 255, 255, 255};
        if (g_settings.tileBorder == TileBorder::Accent && hasAccent) {
            Color bright = ShiftLightness(accent, (1.0f - Lightness(accent)) * 0.45f);
            rimRgb = blendColor(rimRgb, bright, 0.55f);
        }
        uint8_t aPeak = (uint8_t)std::clamp((int)std::lround(strength * 255.0f * 1.50f), 0, 240);
        uint8_t aMid = (uint8_t)std::clamp((int)std::lround(strength * 255.0f * 0.88f), 0, 200);
        uint8_t aMin = (uint8_t)std::clamp((int)std::lround(strength * 255.0f * 0.08f), 0, 28);
        gp::LinearGradientBrush rimBrush(gp::PointF(bx, by), gp::PointF(bx + sw, by + sh),
                                         gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B),
                                         gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B));
        gp::Color cols[5] = {
            gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aMid, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aMin, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aMid, rimRgb.R, rimRgb.G, rimRgb.B),
            gp::Color(aPeak, rimRgb.R, rimRgb.G, rimRgb.B),
        };
        gp::REAL pos[5] = {0.0f, 0.25f, 0.50f, 0.75f, 1.0f};
        rimBrush.SetInterpolationColors(cols, pos, 5);
        gp::Pen rimPen(&rimBrush, std::max(2.0f, side * 0.037f));
        rimPen.SetLineJoin(gp::LineJoinRound);
        g.DrawPath(&rimPen, &borderPath);
    }

    g.ResetClip();
}

// A shape's tile colors, top to bottom, by how light its outline and solid
// interior are (0-1). Checking interior white/luminance share ensures white
// icons with a thin colored border or anti-aliased rim (like Windhawk) get a
// dark tile instead of vanishing white-on-white.
std::array<Color, 2> TileColors(float outline, float whiteShare = 0.0f, float avgSolidLum = 0.0f) {
    switch (g_settings.tileColor) {
        case TileColor::AlwaysLight: return kLightTile;
        case TileColor::AlwaysDark: return kDarkTile;
        case TileColor::PreferLight:
            return (outline >= kPreferLightDarkFrom || whiteShare >= 0.62f || avgSolidLum >= 0.84f)
                       ? kDarkTile
                       : kLightTile;
        case TileColor::PreferDark:
            return (outline > kPreferDarkLightUpTo || whiteShare >= 0.25f || avgSolidLum >= 0.62f)
                       ? kDarkTile
                       : kLightTile;
        case TileColor::Custom: {
            auto [r, g, b] = g_settings.tileCustomColor;
            Color top{255, r, g, b};
            return {top, ShiftLightness(top, -kCustomTileShade)};
        }
        case TileColor::Sync:
            return ActiveIconPackIsDark() ? kDarkTile : kLightTile;
        case TileColor::AutoContrast:
            return ActiveIconPackIsDark() ? kLightTile : kDarkTile;
        case TileColor::Auto: break;
    }
    return (outline >= kDarkTileFrom || whiteShare >= 0.45f || avgSolidLum >= 0.76f)
               ? kDarkTile
               : kLightTile;
}

// Returns true only when an icon's 4 corners actually fill the interior of the
// dock's target squircle shape (catching extra-rounded / mismatched-dimension icons
// that would otherwise expose ghost shadow/border gaps around their corners).
bool IconCornersFillSquircle(std::vector<BYTE> const& px, int w, int h,
                             int x0, int y0, int bw, int bh, float trim, int roundness) {
    if (bw < 8 || bh < 8 || px.size() < (size_t)w * h * 4) return true;
    int rClamped = std::clamp(roundness, 0, 100);
    // Exact diagonal inset of BuildIconShapePath on [0..1]x[0..1]
    float targetInset = 0.0f;
    if (rClamped <= 0) {
        targetInset = 0.0f;
    } else if (rClamped <= 65) {
        targetInset = ((float)rClamped / 46.0f) * 0.0676f;
    } else {
        float t = ((float)rClamped - 65.0f) / 35.0f;
        targetInset = 0.0955f * (1.0f - t) + 0.1464f * t;
    }
    // Check slightly inside the target squircle corner arc so genuine macOS squircles
    // pass cleanly while noticeably rounder/smaller-dimension icons fall back to a tile.
    float u = trim + targetInset * (1.0f - 2.0f * trim) + 0.011f;
    float uNear = u * 0.78f;
    float uFar  = u * 1.42f;
    auto isSolidAt = [&](float nx, float ny) -> bool {
        int ix = std::clamp(x0 + (int)std::lround(nx * (float)(bw - 1)), 0, w - 1);
        int iy = std::clamp(y0 + (int)std::lround(ny * (float)(bh - 1)), 0, h - 1);
        return px[((size_t)iy * w + ix) * 4 + 3] >= kAlphaSolid;
    };
    static constexpr float kSign[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
    for (auto const& s : kSign) {
        auto mapX = [&](float d) { return s[0] == 0.0f ? d : (1.0f - d); };
        auto mapY = [&](float d) { return s[1] == 0.0f ? d : (1.0f - d); };
        int hits = 0;
        if (isSolidAt(mapX(u), mapY(u))) hits++;
        if (isSolidAt(mapX(uNear), mapY(uFar))) hits++;
        if (isSolidAt(mapX(uFar), mapY(uNear))) hits++;
        if (hits < 2) return false;
    }
    return true;
}

// Returns true if a custom/pack icon looks like a rounded-tile whose shape/corners
// do NOT match the dock's squircle silhouette (while leaving classic cutout icons
// like Mac Folders & Trash cans untouched).
bool IsMismatchedCustomTileIcon(std::vector<BYTE> const& px, int w, int h) {
    if (w < 8 || h < 8 || px.size() < (size_t)w * h * 4) return false;
    int sx0 = w, sy0 = h, sx1 = -1, sy1 = -1, solid = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (px[((size_t)y * w + x) * 4 + 3] < kAlphaSolid) continue;
            sx0 = std::min(sx0, x); sx1 = std::max(sx1, x);
            sy0 = std::min(sy0, y); sy1 = std::max(sy1, y);
            solid++;
        }
    }
    if (sx1 <= sx0 || sy1 <= sy0) return false;
    int sw = sx1 - sx0 + 1, sh = sy1 - sy0 + 1;
    float aspect = (float)std::min(sw, sh) / (float)std::max(sw, sh);
    // Must have tile-like solid fill so freeform Mac Folder/Trash silhouettes are never boxed
    if (aspect < 0.78f || solid < (int)(0.70f * sw * sh)) return false;
    if (aspect < 0.90f) return true;
    return !IconCornersFillSquircle(px, w, h, sx0, sy0, sw, sh, 0.0f, g_settings.iconRoundness);
}

// A `w` x `h` icon as a squircle tile, on a canvas kMacIconScale times bigger.
IconPixels MakeSquircleIcon(std::vector<BYTE> source, int w, int h, int targetSize) {
    namespace gp = Gdiplus;
    int x0 = w, y0 = h, x1 = -1, y1 = -1;  // what's shown
    int sx0 = w, sy0 = h, sx1 = -1, sy1 = -1;  // what's solid
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            BYTE alpha = source[((size_t)y * w + x) * 4 + 3];
            if (alpha < kAlphaShown) continue;
            x0 = std::min(x0, x), x1 = std::max(x1, x);
            y0 = std::min(y0, y), y1 = std::max(y1, y);
            if (alpha < kAlphaSolid) continue;
            sx0 = std::min(sx0, x), sx1 = std::max(sx1, x);
            sy0 = std::min(sy0, y), sy1 = std::max(sy1, y);
        }
    }
    if (x1 < 0 || !EnsureGdiplus()) return {};

    // How much of its bounds is solid, and how light its outline is: its pixels
    // next to a transparent one, which are what meet the tile.
    auto shown = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < w && y < h &&
               source[((size_t)y * w + x) * 4 + 3] >= kAlphaShown;
    };
    int bw = x1 - x0 + 1, bh = y1 - y0 + 1, solid = 0, whiteSolid = 0;
    double weight = 0, lightness = 0, solidLumSum = 0;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            BYTE const* p = &source[((size_t)y * w + x) * 4];
            if (p[3] >= kAlphaSolid) {
                solid++;
                float af = p[3] / 255.0f;
                float ur = p[2] / af, ug = p[1] / af, ub = p[0] / af;
                solidLumSum += (0.299 * ur + 0.587 * ug + 0.114 * ub) / 255.0;
                if (std::min({ur, ug, ub}) >= 200.0f) whiteSolid++;
            }
            if (!shown(x, y) ||
                (shown(x - 1, y) && shown(x + 1, y) && shown(x, y - 1) && shown(x, y + 1))) {
                continue;
            }
            lightness += (0.299 * p[2] + 0.587 * p[1] + 0.114 * p[0]) / 255;  // premultiplied
            weight += p[3] / 255.0;
        }
    }
    float whiteShare = solid > 0 ? (float)whiteSolid / (float)solid : 0.0f;
    float avgSolidLum = solid > 0 ? (float)(solidLumSum / solid) : 0.0f;
    float aspect = (float)std::min(bw, bh) / std::max(bw, bh);

    // A side is flat if the middle of it, past any rounded corners, is solid
    // within a few pixels of the solid part's edge (soft edges and a baked-in
    // shadow aside).
    int depth = std::max(1, (int)std::round(std::max(bw, bh) * kTileEdgeDepth));
    auto flat = [&](bool vertical, bool end) {
        int length = vertical ? sy1 - sy0 + 1 : sx1 - sx0 + 1;
        int from = (int)(length * kTileFlatFrom), to = length - from, found = 0;
        for (int i = from; i < to; i++) {
            for (int d = 0; d < depth; d++) {
                int x = vertical ? (end ? sx1 - d : sx0 + d) : sx0 + i;
                int y = vertical ? sy0 + i : (end ? sy1 - d : sy0 + d);
                if (source[((size_t)y * w + x) * 4 + 3] >= kAlphaSolid) {
                    found++;
                    break;
                }
            }
        }
        return found >= kTileFlatShare * (to - from);
    };
    bool tile = aspect >= kTileMinAspect && solid >= kTileMinCoverage * bw * bh && sx1 >= 0 &&
                flat(false, false) && flat(false, true) && flat(true, false) && flat(true, true) &&
                IconCornersFillSquircle(source, w, h, x0, y0, bw, bh, kTileTrim, g_settings.iconRoundness);
    if (!tile && !g_settings.tileBackground) {
        return IconPixels{0, {}, true};
    }
    float outline = weight > 0 ? (float)(lightness / weight) : 0;

    // Finds the dominant vivid color in [x0..x1, y0..y1] using 24 hue buckets so
    // colorful logos (Brave orange, LibreWolf blue) win cleanly without washing
    // into gray, while monochrome logos (Helium white) report no accent.
    auto extractAccent = [&](std::vector<BYTE> const& px, int pw, int bx0, int by0, int bx1,
                             int by1, Color& outAccent) -> bool {
        struct Bucket {
            double weight = 0, r = 0, g = 0, b = 0;
        };
        std::array<Bucket, 24> buckets{};
        int visible = 0, vivid = 0;
        for (int y = by0; y <= by1; y++) {
            for (int x = bx0; x <= bx1; x++) {
                BYTE const* p = &px[((size_t)y * pw + x) * 4];
                BYTE a = p[3];
                if (a < kAlphaShown) continue;
                visible++;
                float af = a / 255.0f;
                float r = std::min(255.0f, p[2] / af);
                float g = std::min(255.0f, p[1] / af);
                float b = std::min(255.0f, p[0] / af);
                float maxC = std::max({r, g, b});
                float minC = std::min({r, g, b});
                if (maxC < 52.0f) continue;
                float sat = (maxC - minC) / maxC;
                float val = maxC / 255.0f;
                if (sat < 0.25f || val < 0.20f) continue;
                vivid++;
                float d = maxC - minC;
                float h = 0;
                if (maxC == r) h = (g - b) / d + (g < b ? 6.0f : 0.0f);
                else if (maxC == g) h = (b - r) / d + 2.0f;
                else h = (r - g) / d + 4.0f;
                int idx = ((int)std::floor(h * 4.0f) % 24 + 24) % 24;
                double wgt = af * sat * sat * (0.4 + 0.6 * val);
                buckets[idx].weight += wgt;
                buckets[idx].r += r * wgt;
                buckets[idx].g += g * wgt;
                buckets[idx].b += b * wgt;
            }
        }
        if (visible == 0 || vivid < std::max(8, visible / 25)) return false;
        int best = 0;
        double bestScore = 0;
        for (int i = 0; i < 24; i++) {
            double score = buckets[i].weight + 0.5 * buckets[(i + 23) % 24].weight +
                           0.5 * buckets[(i + 1) % 24].weight;
            if (score > bestScore) {
                bestScore = score;
                best = i;
            }
        }
        if (bestScore <= 0) return false;
        double sumW = 0, sumR = 0, sumG = 0, sumB = 0;
        for (int off : {-1, 0, 1}) {
            auto const& bk = buckets[(best + off + 24) % 24];
            sumW += bk.weight;
            sumR += bk.r;
            sumG += bk.g;
            sumB += bk.b;
        }
        if (sumW <= 0) return false;
        auto clampB = [](double v) { return (uint8_t)std::clamp((int)std::lround(v), 0, 255); };
        outAccent = {255, clampB(sumR / sumW), clampB(sumG / sumW), clampB(sumB / sumW)};
        return true;
    };

    auto blendColor = [](Color base, Color over, float f) -> Color {
        f = std::clamp(f, 0.0f, 1.0f);
        auto ch = [f](uint8_t a, uint8_t b) {
            return (uint8_t)std::clamp((int)std::lround(a * (1.0f - f) + b * f), 0, 255);
        };
        return {base.A, ch(base.R, over.R), ch(base.G, over.G), ch(base.B, over.B)};
    };



    Color accent{255, 255, 255, 255};
    bool hasAccent = extractAccent(source, w, x0, y0, x1, y1, accent);

    // Supersample at least at 256x256 (matching standard .ico tiles: 206px
    // artwork in 256px) for exact curvature, bevel thickness and ratio, then
    // WIC-downscale to targetSize below so XAML displays smooth corners at rest.
    int size = std::max({256, targetSize, (int)std::lround(std::max(w, h) * kMacIconScale)});
    int t = (int)std::lround(size / kMacIconScale);
    float o = (size - t) / 2.0f;
    gp::Bitmap icon(w, h, w * 4, PixelFormat32bppPARGB, source.data());
    gp::Bitmap face(t, t, PixelFormat32bppPARGB);
    bool faceEdgeLight = false;
    {
        gp::Graphics g(&face);
        g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::ImageAttributes edges;
        edges.SetWrapMode(gp::WrapModeTileFlipXY);
        if (tile) {
            float trim = std::max(bw, bh) * kTileTrim;
            g.DrawImage(&icon, gp::RectF(0, 0, (gp::REAL)t, (gp::REAL)t), x0 + trim, y0 + trim,
                        bw - 2 * trim, bh - 2 * trim, gp::UnitPixel, &edges);
            // Measure average edge luminance of the full-background icon so bright
            // white square icons get the light-edge hairline instead of white-on-white.
            double edgeLum = 0;
            int edgeCount = 0;
            int step = std::max(1, std::min(bw, bh) / 16);
            int inX0 = std::min(x1, x0 + std::max(1, (int)(bw * 0.06f)));
            int inX1 = std::max(x0, x1 - std::max(1, (int)(bw * 0.06f)));
            int inY0 = std::min(y1, y0 + std::max(1, (int)(bh * 0.06f)));
            int inY1 = std::max(y0, y1 - std::max(1, (int)(bh * 0.06f)));
            auto samplePx = [&](int px, int py) {
                BYTE const* p = &source[((size_t)py * w + px) * 4];
                if (p[3] < kAlphaSolid) return;
                edgeLum += (0.299 * p[2] + 0.587 * p[1] + 0.114 * p[0]) / p[3];
                edgeCount++;
            };
            for (int x = inX0; x <= inX1; x += step) {
                samplePx(x, inY0);
                samplePx(x, inY1);
            }
            for (int y = inY0; y <= inY1; y += step) {
                samplePx(inX0, y);
                samplePx(inX1, y);
            }
            faceEdgeLight = edgeCount > 0 && (edgeLum / edgeCount) > 0.68;
        } else {
            auto colors = TileColors(outline, whiteShare, avgSolidLum);
            bool darkTile = !IsLightColor(colors[0].R, colors[0].G, colors[0].B);
            faceEdgeLight = !darkTile && Lightness(colors[0]) > 0.68f;
            float glowFrac = g_settings.tileGlow / 100.0f;
            if (glowFrac > 0.0f && hasAccent) {
                if (darkTile) {
                    // Subtle accent-tinted dark charcoal (like Spotify.ico's dark green
                    // tint), scaled gently so dark mode stays deep and cohesive.
                    Color accTop{255, (uint8_t)std::lround(accent.R * 0.42f),
                                 (uint8_t)std::lround(accent.G * 0.42f),
                                 (uint8_t)std::lround(accent.B * 0.42f)};
                    Color accBot{255, (uint8_t)std::lround(accent.R * 0.22f),
                                 (uint8_t)std::lround(accent.G * 0.22f),
                                 (uint8_t)std::lround(accent.B * 0.22f)};
                    float tintMix = std::min(0.85f, 0.75f * glowFrac);
                    colors[0] = blendColor(colors[0], accTop, tintMix);
                    colors[1] = blendColor(colors[1], accBot, tintMix);
                } else {
                    // Clean pastel accent wash on light pearl tiles so colorful logos
                    // warm or cool the base subtly without muddying the bright corners.
                    Color softTop = blendColor(colors[0], accent, std::min(0.28f, 0.14f * glowFrac));
                    Color softBot = blendColor(colors[1], accent, std::min(0.38f, 0.24f * glowFrac));
                    colors[0] = softTop;
                    colors[1] = softBot;
                }
            }
            gp::LinearGradientBrush back(gp::PointF(0, -1), gp::PointF(0, (gp::REAL)t + 1),
                                         GdiColor(colors[0]), GdiColor(colors[1]));
            g.FillRectangle(&back, 0, 0, t, t);

            // Soft radial ambient glow behind the logo in its dominant color.
            if (glowFrac > 0.0f && hasAccent) {
                gp::GraphicsPath glowOval;
                float pad = t * (darkTile ? 0.08f : 0.12f);
                glowOval.AddEllipse(-pad, -pad, t + 2 * pad, t + 2 * pad);
                gp::PathGradientBrush glowBrush(&glowOval);
                glowBrush.SetCenterPoint(gp::PointF(t * 0.5f, t * 0.48f));
                uint8_t centerA =
                    darkTile
                        ? (uint8_t)std::clamp((int)std::lround(glowFrac * 105.0f), 0, 140)
                        : (uint8_t)std::clamp((int)std::lround(glowFrac * 185.0f), 0, 175);
                uint8_t midA = (uint8_t)std::lround(centerA * (darkTile ? 0.38f : 0.44f));
                // PathGradientBrush positions run 0.0 (outer boundary) -> 1.0 (center).
                gp::Color gCols[3] = {
                    gp::Color(0, accent.R, accent.G, accent.B),
                    gp::Color(midA, accent.R, accent.G, accent.B),
                    gp::Color(centerA, accent.R, accent.G, accent.B),
                };
                gp::REAL gPos[3] = {0.0f, 0.45f, 1.0f};
                glowBrush.SetInterpolationColors(gCols, gPos, 3);
                g.FillRectangle(&glowBrush, 0, 0, t, t);
            }

            // Soft upper-edge glass sheen across the top half of the generated tile.
            if (g_settings.tileGloss > 0) {
                float glossFrac = g_settings.tileGloss / 100.0f;
                uint8_t topA =
                    darkTile
                        ? (uint8_t)std::clamp((int)std::lround(glossFrac * 56.0f), 0, 100)
                        : (uint8_t)std::clamp((int)std::lround(glossFrac * 92.0f), 0, 130);
                uint8_t midA = (uint8_t)std::lround(topA * 0.25f);
                gp::LinearGradientBrush gloss(gp::PointF(0, 0), gp::PointF(0, t * 0.55f),
                                              gp::Color(topA, 255, 255, 255),
                                              gp::Color(0, 255, 255, 255));
                gp::Color sCols[3] = {
                    gp::Color(topA, 255, 255, 255),
                    gp::Color(midA, 255, 255, 255),
                    gp::Color(0, 255, 255, 255),
                };
                gp::REAL sPos[3] = {0.0f, 0.42f, 1.0f};
                gloss.SetInterpolationColors(sCols, sPos, 3);
                g.FillRectangle(&gloss, 0.0f, 0.0f, (gp::REAL)t, (gp::REAL)(t * 0.55f));
            }

            float shapeFill = (float)solid / (float)std::max(1, bw * bh);
            float shapeFrac = aspect >= 0.85f
                                  ? std::clamp(kShapeSize + std::max(0.0f, 0.72f - shapeFill) * 0.22f,
                                               kShapeSize, 0.78f)
                                  : kLongShapeSize;
            if (g_settings.iconRoundness > 65) {
                float circleT = (g_settings.iconRoundness - 65.0f) / 35.0f;
                shapeFrac *= (1.0f - 0.11f * circleT);
            }
            float k = t * shapeFrac / std::max(bw, bh);
            gp::RectF at((t - bw * k) / 2, (t - bh * k) / 2, bw * k, bh * k);

            // Subtle logo-tinted drop shadow on light tiles so transparent logos
            // look gently elevated off the pearl glass (dark tiles left untouched).
            if (!darkTile) {
                std::vector<BYTE> maskBytes((size_t)t * t * 4, 0);
                {
                    gp::Bitmap logoMask(t, t, t * 4, PixelFormat32bppPARGB, maskBytes.data());
                    gp::Graphics mg(&logoMask);
                    mg.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
                    mg.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
                    mg.DrawImage(&icon, at, (gp::REAL)x0, (gp::REAL)y0, (gp::REAL)bw, (gp::REAL)bh,
                                 gp::UnitPixel, &edges);
                }
                std::vector<float> logoAlpha((size_t)t * t);
                for (size_t i = 0; i < logoAlpha.size(); i++) {
                    logoAlpha[i] = maskBytes[i * 4 + 3] / 255.0f;
                }
                Blur(logoAlpha, t, t, t * 0.028f);
                int dropY = std::max(2, (int)std::lround(t * 0.022f));
                Color shColor =
                    hasAccent
                        ? blendColor(Color{255, 22, 24, 30},
                                     Color{255, (uint8_t)(accent.R / 2), (uint8_t)(accent.G / 2),
                                           (uint8_t)(accent.B / 2)},
                                     0.45f)
                        : Color{255, 22, 24, 30};
                constexpr float kLogoShadowOpacity = 0.24f;
                for (int y = 0; y < t; y++) {
                    for (int x = 0; x < t; x++) {
                        float a = y >= dropY ? logoAlpha[(size_t)(y - dropY) * t + x] : 0.0f;
                        float pa = a * kLogoShadowOpacity;
                        BYTE* p = &maskBytes[((size_t)y * t + x) * 4];
                        p[0] = (BYTE)std::lround(shColor.B * pa);
                        p[1] = (BYTE)std::lround(shColor.G * pa);
                        p[2] = (BYTE)std::lround(shColor.R * pa);
                        p[3] = (BYTE)std::lround(pa * 255.0f);
                    }
                }
                gp::Bitmap logoShadow(t, t, t * 4, PixelFormat32bppPARGB, maskBytes.data());
                g.DrawImage(&logoShadow, 0, 0);
            }

            g.DrawImage(&icon, at, (gp::REAL)x0, (gp::REAL)y0, (gp::REAL)bw, (gp::REAL)bh,
                        gp::UnitPixel, &edges);
        }

        // Draw the adaptive inner glass border directly on `face` before canvas
        // masks it to `path`, guaranteeing zero outer spillover or size growth.
        if (!tile || g_settings.tileBorderOnFull) {
            gp::GraphicsPath facePath;
            BuildIconShapePath(0.0f, 0.0f, (float)t, (float)t, g_settings.iconRoundness, facePath);
            DrawTileBorder(g, facePath, 0.0f, 0.0f, (float)t, (float)t, faceEdgeLight, hasAccent,
                           accent);
        }
    }

    gp::GraphicsPath path;
    BuildIconShapePath(o, o, (float)t, (float)t, g_settings.iconRoundness, path);

    // The shadow, from the squircle blurred, then the face cut to it.
    IconPixels out{size, std::vector<BYTE>((size_t)size * size * 4)};
    {
        gp::Bitmap mask(size, size, size * 4, PixelFormat32bppPARGB, out.pixels.data());
        gp::Graphics g(&mask);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::SolidBrush black(gp::Color(255, 0, 0, 0));
        g.FillPath(&black, &path);
    }
    std::vector<float> shadow((size_t)size * size);
    for (size_t i = 0; i < shadow.size(); i++) shadow[i] = out.pixels[i * 4 + 3] / 255.0f;
    Blur(shadow, size, size, kTileShadowBlur * t);
    int drop = (int)std::lround(kTileShadowDrop * t);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float a = y >= drop ? shadow[(size_t)(y - drop) * size + x] : 0;
            BYTE* p = &out.pixels[((size_t)y * size + x) * 4];
            p[0] = p[1] = p[2] = 0;
            p[3] = (BYTE)std::lround(a * kTileShadowOpacity * 255);
        }
    }
    {
        gp::Bitmap canvas(size, size, size * 4, PixelFormat32bppPARGB, out.pixels.data());
        gp::Graphics g(&canvas);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::TextureBrush brush(&face);
        brush.TranslateTransform(o, o);
        g.FillPath(&brush, &path);
    }
    if (targetSize > 0 && targetSize < size) {
        std::vector<BYTE> scaled;
        if (ScalePixelsWIC(out.pixels, size, size, targetSize, targetSize, scaled)) {
            out.size = targetSize;
            out.pixels = std::move(scaled);
        }
    }
    return out;
}

// Measures the opaque artwork bounds (ignoring transparent padding and faint
// drop shadows) and rescales proportionally onto a kMacIconScale-padded square
// canvas so every custom/pack icon matches the dock's default squircle face
// height and width, while keeping non-square wide or tall logos proportional.
bool NormalizeIconPixels(std::vector<BYTE>& pixels, int& w, int& h, int targetSize) {
    namespace gp = Gdiplus;
    if (pixels.size() < (size_t)w * h * 4 || w < 4 || h < 4 || !EnsureGdiplus()) return false;

    auto findBounds = [&](int minAlpha, int& x0, int& y0, int& x1, int& y1) -> int {
        x0 = w;
        y0 = h;
        x1 = -1;
        y1 = -1;
        int count = 0;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                if (pixels[((size_t)y * w + x) * 4 + 3] < minAlpha) continue;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
                count++;
            }
        }
        return count;
    };

    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    // Threshold 180 captures crisp anti-aliased tile edges while ignoring soft
    // baked-in macOS drop shadows (which typically peak below alpha ~120).
    int boundCount = findBounds(180, x0, y0, x1, y1);
    if (boundCount < 8) {
        boundCount = findBounds(kAlphaShown, x0, y0, x1, y1);
        if (boundCount < 1) {
            boundCount = findBounds(1, x0, y0, x1, y1);
            if (boundCount < 1) return false;
        }
    }
    if (x1 < x0 || y1 < y0) return false;

    int artW = x1 - x0 + 1;
    int artH = y1 - y0 + 1;
    int size = std::max(256, targetSize);
    int faceSide = (int)std::lround(size / kMacIconScale);
    // Optical area compensation for circular / borderless icons without a square
    // background (e.g. Helium, Zen Browser): full squircles fill ~91% of their
    // bounding box, while circles/rings fill ~45-78% and look noticeably smaller
    // if matched by bounding box alone. Gently boost up to 1.14x with safe margin.
    float fillRatio = (float)boundCount / (float)std::max(1, artW * artH);
    float opticalBoost = 1.0f;
    if (fillRatio < 0.80f) {
        opticalBoost = std::clamp(std::sqrt(0.84f / std::max(fillRatio, 0.44f)), 1.0f, 1.14f);
    }
    int targetArtSide = std::min((int)std::lround(faceSide * opticalBoost),
                                 (int)std::lround(size * 0.94f));
    float k = (float)targetArtSide / (float)std::max(artW, artH);
    float artCx = (x0 + x1 + 1) * 0.5f;
    float artCy = (y0 + y1 + 1) * 0.5f;
    float dstX = size * 0.5f - artCx * k;
    float dstY = size * 0.5f - artCy * k;
    float dstW = w * k;
    float dstH = h * k;

    std::vector<BYTE> out((size_t)size * size * 4, 0);
    gp::Bitmap srcBmp(w, h, w * 4, PixelFormat32bppPARGB, pixels.data());
    gp::Bitmap dstBmp(size, size, size * 4, PixelFormat32bppPARGB, out.data());
    {
        gp::Graphics g(&dstBmp);
        g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::ImageAttributes attrs;
        attrs.SetWrapMode(gp::WrapModeTileFlipXY);
        g.DrawImage(&srcBmp, gp::RectF(dstX, dstY, dstW, dstH), 0.0f, 0.0f, (gp::REAL)w,
                    (gp::REAL)h, gp::UnitPixel, &attrs);
    }
    pixels = std::move(out);
    w = size;
    h = size;
    return true;
}

// Applies optional corner rounding (matching Icon Corner Roundness) and/or the
// adaptive inner glass border to icons loaded from an Icon Pack or custom path.
void ApplyPackIconShapeAndBorder(std::vector<BYTE>& pixels, int w, int h, bool applyRoundness,
                                 bool applyBorder) {
    namespace gp = Gdiplus;
    if (pixels.size() < (size_t)w * h * 4 || w < 8 || h < 8 || !EnsureGdiplus()) return;

    int sx0 = w, sy0 = h, sx1 = -1, sy1 = -1, solid = 0;
    int vx0 = w, vy0 = h, vx1 = -1, vy1 = -1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            BYTE a = pixels[((size_t)y * w + x) * 4 + 3];
            if (a < kAlphaShown) continue;
            vx0 = std::min(vx0, x), vx1 = std::max(vx1, x);
            vy0 = std::min(vy0, y), vy1 = std::max(vy1, y);
            if (a < kAlphaSolid) continue;
            sx0 = std::min(sx0, x), sx1 = std::max(sx1, x);
            sy0 = std::min(sy0, y), sy1 = std::max(sy1, y);
            solid++;
        }
    }
    if (vx1 <= vx0 || vy1 <= vy0) return;

    bool isTile = false;
    int sw = 0, sh = 0;
    if (sx1 > sx0 && sy1 > sy0) {
        sw = sx1 - sx0 + 1;
        sh = sy1 - sy0 + 1;
        float aspect = (float)std::min(sw, sh) / std::max(sw, sh);
        isTile = (aspect >= 0.88f && solid >= 0.76f * sw * sh &&
                  IconCornersFillSquircle(pixels, w, h, sx0, sy0, sw, sh, 0.0f, g_settings.iconRoundness));
    }

    bool doClip = applyRoundness &&
                  (g_settings.packRoundness == PackRoundness::All ||
                   (g_settings.packRoundness == PackRoundness::Square && isTile));
    bool doBorder = applyBorder && g_settings.tileBorder != TileBorder::Off &&
                    g_settings.tileBorderStrength > 0 && (isTile || doClip);
    if (!doClip && !doBorder) return;

    // Determine the target shape box: tight solid tile bounds for square/tile
    // icons, or a centered square around visible artwork when forcing roundness
    // on all icons.
    float bx = 0, by = 0, bwF = 0, bhF = 0;
    int rx0 = vx0, ry0 = vy0, rx1 = vx1, ry1 = vy1;
    if (isTile) {
        bx = sx0 + 0.5f;
        by = sy0 + 0.5f;
        bwF = std::max(1.0f, sw - 1.0f);
        bhF = std::max(1.0f, sh - 1.0f);
        rx0 = sx0; ry0 = sy0; rx1 = sx1; ry1 = sy1;
    } else {
        float vw = (float)(vx1 - vx0 + 1), vh = (float)(vy1 - vy0 + 1);
        float side = std::min((float)std::min(w, h), std::max(vw, vh));
        float cx = (vx0 + vx1 + 1) * 0.5f, cy = (vy0 + vy1 + 1) * 0.5f;
        bx = std::clamp(cx - side * 0.5f, 0.5f, std::max(0.5f, w - side - 0.5f));
        by = std::clamp(cy - side * 0.5f, 0.5f, std::max(0.5f, h - side - 0.5f));
        bwF = std::max(1.0f, side);
        bhF = std::max(1.0f, side);
    }

    // Measure outer edge luminance and dominant vivid accent for adaptive border.
    bool lightEdge = false;
    bool hasAccent = false;
    Color accent{255, 255, 255, 255};
    if (doBorder) {
        int rW = rx1 - rx0 + 1, rH = ry1 - ry0 + 1;
        double edgeLum = 0;
        int edgeCount = 0;
        int step = std::max(1, std::min(rW, rH) / 16);
        int inX0 = std::min(rx1, rx0 + std::max(1, (int)(rW * 0.06f)));
        int inX1 = std::max(rx0, rx1 - std::max(1, (int)(rW * 0.06f)));
        int inY0 = std::min(ry1, ry0 + std::max(1, (int)(rH * 0.06f)));
        int inY1 = std::max(ry0, ry1 - std::max(1, (int)(rH * 0.06f)));
        auto sampleEdge = [&](int px, int py) {
            BYTE const* p = &pixels[((size_t)py * w + px) * 4];
            if (p[3] < kAlphaSolid) return;
            edgeLum += (0.299 * p[2] + 0.587 * p[1] + 0.114 * p[0]) / p[3];
            edgeCount++;
        };
        for (int x = inX0; x <= inX1; x += step) {
            sampleEdge(x, inY0);
            sampleEdge(x, inY1);
        }
        for (int y = inY0; y <= inY1; y += step) {
            sampleEdge(inX0, y);
            sampleEdge(inX1, y);
        }
        lightEdge = edgeCount > 0 && (edgeLum / edgeCount) > 0.68;

        if (g_settings.tileBorder == TileBorder::Accent) {
            double sumW = 0, sumR = 0, sumG = 0, sumB = 0;
            for (int y = ry0; y <= ry1; y++) {
                for (int x = rx0; x <= rx1; x++) {
                    BYTE const* p = &pixels[((size_t)y * w + x) * 4];
                    if (p[3] < kAlphaSolid) continue;
                    float af = p[3] / 255.0f;
                    float r = std::min(255.0f, p[2] / af);
                    float gC = std::min(255.0f, p[1] / af);
                    float bC = std::min(255.0f, p[0] / af);
                    float maxC = std::max({r, gC, bC}), minC = std::min({r, gC, bC});
                    if (maxC < 52.0f) continue;
                    float sat = (maxC - minC) / maxC;
                    if (sat < 0.25f) continue;
                    double wgt = sat * sat;
                    sumW += wgt;
                    sumR += r * wgt;
                    sumG += gC * wgt;
                    sumB += bC * wgt;
                }
            }
            if (sumW > 12.0) {
                auto clampB = [](double v) {
                    return (uint8_t)std::clamp((int)std::lround(v), 0, 255);
                };
                accent = {255, clampB(sumR / sumW), clampB(sumG / sumW), clampB(sumB / sumW)};
                hasAccent = true;
            }
        }
    }

    gp::GraphicsPath shapePath;
    BuildIconShapePath(bx, by, bwF, bhF, g_settings.iconRoundness, shapePath);

    if (doClip) {
        // Render clipped face + optional border, then composite over a matching soft shadow.
        std::vector<BYTE> faceBytes((size_t)w * h * 4, 0);
        {
            gp::Bitmap srcBmp(w, h, w * 4, PixelFormat32bppPARGB, pixels.data());
            gp::Bitmap faceBmp(w, h, w * 4, PixelFormat32bppPARGB, faceBytes.data());
            gp::Graphics fg(&faceBmp);
            fg.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
            fg.SetSmoothingMode(gp::SmoothingModeAntiAlias);
            gp::TextureBrush tex(&srcBmp);
            fg.FillPath(&tex, &shapePath);
            if (doBorder) {
                DrawTileBorder(fg, shapePath, bx, by, bwF, bhF, lightEdge, hasAccent, accent);
            }
        }

        // Build matching soft drop shadow from the clipped face's alpha so
        // non-square icons keep natural shadows and clipped tiles don't leak old corners.
        std::vector<float> shadow((size_t)w * h);
        for (size_t i = 0; i < shadow.size(); i++) shadow[i] = faceBytes[i * 4 + 3] / 255.0f;
        float side = std::min(bwF, bhF);
        Blur(shadow, w, h, kTileShadowBlur * side);
        int drop = (int)std::lround(kTileShadowDrop * side);

        std::vector<BYTE> outBytes((size_t)w * h * 4, 0);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                float a = y >= drop ? shadow[(size_t)(y - drop) * w + x] : 0.0f;
                BYTE* p = &outBytes[((size_t)y * w + x) * 4];
                p[0] = p[1] = p[2] = 0;
                p[3] = (BYTE)std::lround(a * kTileShadowOpacity * 255.0f);
            }
        }
        {
            gp::Bitmap outBmp(w, h, w * 4, PixelFormat32bppPARGB, outBytes.data());
            gp::Bitmap faceBmp(w, h, w * 4, PixelFormat32bppPARGB, faceBytes.data());
            gp::Graphics og(&outBmp);
            og.SetCompositingMode(gp::CompositingModeSourceOver);
            og.DrawImage(&faceBmp, 0, 0);
        }
        pixels = std::move(outBytes);
    } else if (doBorder) {
        gp::Bitmap canvas(w, h, w * 4, PixelFormat32bppPARGB, pixels.data());
        gp::Graphics g(&canvas);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        DrawTileBorder(g, shapePath, bx, by, bwF, bhF, lightEdge, hasAccent, accent);
    }
}

// Tiles by the taskbar's icon they were made from. The taskbar can load another
// icon into one it has, so each is also by what it loaded from, and forgotten
// when it loads anew (see StockWatch).
struct CachedTile {
    wuxm::ImageSource icon{nullptr};
    std::wstring uri;
    std::wstring appId;
    wuxm::ImageSource tile{nullptr};
    bool stale = false;
    StockWatch watch;
};

[[clang::no_destroy]] std::list<CachedTile> g_squircleCache;

// `icon` loaded anew, from `uri`: its tiles are out of date, unless it's the
// same file again.
void ForgetCachedSquircle(wf::IInspectable const& icon, std::wstring const& uri) {
    if (g_dragging || g_dragStarting) return;
    if (uri.empty()) {
        for (auto& s : g_iconSwaps) {
            if (s.stock == icon && s.shown && !s.tileAppId.empty()) return;
        }
    }
    for (auto& c : g_squircleCache) {
        if (c.icon == icon && (uri.empty() || uri != c.uri)) c.stale = true;
    }
}

wuxm::ImageSource CachedSquircle(wuxm::ImageSource const& stock, std::wstring const& appId,
                                 bool allowAppId) {
    auto uri = UriText(stock);
    if (stock) {
        for (auto& c : g_squircleCache) {
            if (!c.stale && c.icon == stock && c.uri == uri) return c.tile;
        }
    }
    if (!uri.empty()) {
        for (auto& c : g_squircleCache) {
            if (!c.stale && c.uri == uri) return c.tile;
        }
    }
    if (allowAppId && !appId.empty()) {
        for (auto& c : g_squircleCache) {
            if (!c.stale && c.appId == appId) return c.tile;
        }
    }
    return nullptr;
}

void CacheSquircle(wuxm::ImageSource const& stock, wuxm::ImageSource const& tile,
                   std::wstring const& appId = {}) {
    g_squircleCache.remove_if([&](CachedTile const& c) {
        return c.stale || (stock && c.icon == stock) ||
               (!appId.empty() && c.appId == appId);
    });
    auto& c = g_squircleCache.emplace_front();
    c.icon = stock;
    c.uri = UriText(stock);
    c.appId = appId;
    c.tile = tile;
    if (stock) {
        c.watch.Watch(stock, [](wf::IInspectable const& sender) {
            ForgetCachedSquircle(sender, UriText(sender.try_as<wuxm::ImageSource>()));
        });
    }
    while (g_squircleCache.size() > kSquircleCacheSize) g_squircleCache.pop_back();
}

// Tiles are forgotten when their color or the size they're drawn at changes
// since `old`, and drawn again as the buttons are next processed.
bool RecolorSquircles(Settings const& old) {
    auto& s = g_settings;
    bool same = old.size == s.size && old.scale == s.scale && old.tileColor == s.tileColor &&
                old.tileBackground == s.tileBackground &&
                old.iconRoundness == s.iconRoundness &&
                old.tileBorder == s.tileBorder &&
                old.tileBorderStrength == s.tileBorderStrength &&
                old.tileGloss == s.tileGloss && old.tileGlow == s.tileGlow &&
                old.tileBorderOnFull == s.tileBorderOnFull &&
                (s.tileColor != TileColor::Custom ||
                 std::equal(std::begin(s.tileCustomColor), std::end(s.tileCustomColor),
                            std::begin(old.tileCustomColor)));
    if (same) return false;
    g_squircleCache.clear();
    for (auto& swap : g_iconSwaps) {
        if (swap.look != IconLook::Squircle) continue;
        swap.shown = nullptr;
        swap.tileAppId.clear();
        swap.retries = 0;
    }
    return true;
}

