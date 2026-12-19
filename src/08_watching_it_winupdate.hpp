// ---- Watching it ----

void CALLBACK CheckRecycleBin(PTP_CALLBACK_INSTANCE, PVOID, PTP_WORK) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SHQUERYRBINFO info{sizeof(info)};
    if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &info))) g_trashFull = info.i64NumItems > 0;
    if (SUCCEEDED(co)) CoUninitialize();
    g_trashChecking = false;
    if (HWND w = g_modWindow) PostMessage(w, kTrashCheckedMessage, 0, 0);
}

void CheckRecycleBinSoon() {
    if (g_trashWork && !g_trashChecking.exchange(true)) SubmitThreadpoolWork(g_trashWork);
}

void StartTrash() {
    if (!g_trashWork) g_trashWork = CreateThreadpoolWork(CheckRecycleBin, nullptr, nullptr);
    HWND w = EnsureModWindow();
    CheckRecycleBinSoon();
    if (g_trashNotify) return;
    PIDLIST_ABSOLUTE bin;
    if (!w || FAILED(SHGetFolderLocation(nullptr, CSIDL_BITBUCKET, nullptr, 0, &bin))) return;
    SHChangeNotifyEntry entry{bin, TRUE};
    g_trashNotify = SHChangeNotifyRegister(w, SHCNRF_ShellLevel, SHCNE_ALLEVENTS,
                                           kTrashChangedMessage, 1, &entry);
    CoTaskMemFree(bin);
    if (!g_trashNotify) Wh_Log(L"Can't watch the Recycle Bin for changes");
}

// A check still running is waited for in Wh_ModBeforeUninit.
void StopTrash() {
    if (g_trashNotify) {
        SHChangeNotifyDeregister(g_trashNotify);
        g_trashNotify = 0;
    }
    g_trashIcons[0] = g_trashIcons[1] = nullptr;
}

// ---- Using it ----

void OpenRecycleBin() {
    ShellExecuteW(nullptr, L"open", L"shell:RecycleBinFolder", nullptr, nullptr, SW_SHOWNORMAL);
}

// `paths` are null-terminated, one after another. Run as a shell job.
void RecycleFiles(std::wstring const& paths) {
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = paths.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
    if (int error = SHFileOperationW(&op)) Wh_Log(L"Recycling failed: %d", error);
    CheckRecycleBinSoon();
}

void EmptyRecycleBin() {
    SHEmptyRecycleBinW(nullptr, nullptr, 0);
    CheckRecycleBinSoon();
}

void SuppressLabel();
void StartFrames();
void StyleTaskbarFlyoutPopups();

// The Recycle Bin whose menu is open. The menu takes the pointer from the
// taskbar, so the frame loop follows it instead.
winrt::weak_ref<wux::UIElement> g_trashMenuFor;

wux::ElementTheme ResolveMenuFlyoutTheme(wux::FrameworkElement const& anchor) {
    if (!g_settings.menuStyleEnabled) return wux::ElementTheme::Default;
    Look lk = MenuLook();
    bool light = false;
    LookFill(lk, SystemIsLight(anchor), light);
    BgImageSpec const& img = EffectiveMenuBgImage();
    if (img.Active() && (img.solid || img.opacity >= 45)) {
        bool imgLight = light;
        if (SampleBgImageIsLight(img, 0.85f, imgLight)) light = imgLight;
    }
    return light ? wux::ElementTheme::Light : wux::ElementTheme::Dark;
}

void ApplyMenuFlyoutTheme(wuxc::MenuFlyout const& menu, wux::FrameworkElement const& anchor) {
    if (!g_settings.menuStyleEnabled) return;
    wux::ElementTheme th = ResolveMenuFlyoutTheme(anchor);
    Try([&] {
        wux::Style st(wux::Interop::TypeName{L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter", wux::Interop::TypeKind::Metadata});
        st.Setters().Append(wux::Setter(wux::FrameworkElement::RequestedThemeProperty(), winrt::box_value(th)));
        menu.MenuFlyoutPresenterStyle(st);
    });
}

ULONGLONG g_trashMenuClosedAt = 0;

void ShowTrashMenu(wux::FrameworkElement const& anchor) {
    SuppressLabel();
    wuxc::MenuFlyout menu;
    ApplyMenuFlyoutTheme(menu, anchor);
    auto add = [&](PCWSTR text, bool enabled, void (*action)()) {
        wuxc::MenuFlyoutItem item;
        item.Text(text);
        item.IsEnabled(enabled);
        item.Click([action](wf::IInspectable const&, wux::RoutedEventArgs const&) { action(); });
        menu.Items().Append(item);
    };
    add(L"Open", true, OpenRecycleBin);
    add(UseTrashName() ? L"Empty Trash" : L"Empty Recycle Bin", g_trashFull != 0,
        [] { QueueShellJob(EmptyRecycleBin); });
    menu.Items().Append(wuxc::MenuFlyoutSeparator());
    add(L"Edit Dock Settings", true, OpenSettingsWindow);
    menu.Placement(wuxc::Primitives::FlyoutPlacementMode::Top);
    menu.Opened([trash = winrt::make_weak(wuxm::VisualTreeHelper::GetParent(anchor)
                                              .as<wux::UIElement>())](auto&&, auto&&) {
        g_trashMenuFor = trash;
        StyleTaskbarFlyoutPopups();
        StartFrames();
    });
    menu.Closed([](auto&&, auto&&) {
        g_trashMenuFor = nullptr;
        g_trashMenuClosedAt = GetTickCount64();
    });
    menu.ShowAt(anchor);
}

void AcceptTrashDrag(wux::DragEventArgs const& e) {
    if (!e.DataView().Contains(wadt::StandardDataFormats::StorageItems())) return;
    e.AcceptedOperation(wadt::DataPackageOperation::Move);
    if (auto ui = e.DragUIOverride()) {
        ui.Caption(UseTrashName() ? L"Move to Trash" : L"Move to Recycle Bin");
    }
    e.Handled(true);
}

// Finishes right away: the source window waits for the drop, and the paths are
// read from it, so waiting would freeze both. Reporting no operation keeps the
// source from deleting the files itself.
void OnTrashDrop(wux::DragEventArgs const& e) {
    e.Handled(true);
    e.AcceptedOperation(wadt::DataPackageOperation::None);
    if (!e.DataView().Contains(wadt::StandardDataFormats::StorageItems())) return;
    QueueShellJob([items = winrt::make_agile(e.DataView().GetStorageItemsAsync())] {
        std::wstring paths;
        try {
            for (auto const& item : items.get().get()) {
                auto path = item.Path();
                if (path.empty()) continue;
                paths.append(path.c_str(), path.size());
                paths.push_back(L'\0');
            }
        } catch (...) {
            Wh_Log(L"Reading the dropped files failed: 0x%08X", winrt::to_hresult());
            return;
        }
        if (!paths.empty()) RecycleFiles(paths);
    });
}

enum class ExtraDragKind { Folder, Widget, Trash, Start };
bool ExtraDragSuppressingTap();
void BeginExtraPointerPress(wux::FrameworkElement const& tileRoot, wuxc::Panel const& panel,
                            wux::UIElement const& row, ExtraDragKind kind, size_t cfgSlot,
                            wuxi::PointerRoutedEventArgs const& e);
void OpenStart();
bool PressKeys(std::initializer_list<WORD> keys);

void HookUpTrash(Plate& p, wuxc::Panel const& panel, wux::UIElement const& row) {
    p.trash.AllowDrop(true);
    auto trashWeak = winrt::make_weak(p.trash.as<wux::FrameworkElement>());
    auto panelWeak = winrt::make_weak(panel);
    auto rowWeak = winrt::make_weak(row);
    p.trashDragPressed = p.trash.PointerPressed(
        winrt::auto_revoke,
        [trashWeak, panelWeak, rowWeak](wf::IInspectable const&,
                                        wuxi::PointerRoutedEventArgs const& e) {
            if (!g_settings.allowMoveStartTrash) return;
            if (auto trEl = trashWeak.get()) {
                if (auto pnEl = panelWeak.get()) {
                    if (auto rwEl = rowWeak.get()) {
                        Try([&] { BeginExtraPointerPress(trEl, pnEl, rwEl, ExtraDragKind::Trash, 0, e); });
                    }
                }
            }
        });
    p.trashTapped = p.trash.Tapped(
        winrt::auto_revoke, [](wf::IInspectable const&, wuxi::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            if (ExtraDragSuppressingTap()) return;
            OpenRecycleBin();
        });
    auto openMenu = [anchor = winrt::make_weak(p.trashMenuAnchor)] {
        static ULONGLONG lastOpened = 0;
        ULONGLONG now = GetTickCount64();
        if (g_trashMenuFor.get() || (now - lastOpened) < 250 || (now - g_trashMenuClosedAt) < 400) return;
        lastOpened = now;
        if (auto el = anchor.get()) Try([&] { ShowTrashMenu(el); });
    };
    p.trashRightTapped = p.trash.RightTapped(
        winrt::auto_revoke,
        [openMenu](wf::IInspectable const&, wuxi::RightTappedRoutedEventArgs const& e) {
            e.Handled(true);
            openMenu();
        });
    p.trashContextRequested = p.trash.ContextRequested(
        winrt::auto_revoke,
        [openMenu](wux::UIElement const&, wuxi::ContextRequestedEventArgs const& e) {
            e.Handled(true);
            openMenu();
        });
    auto accept = [](wf::IInspectable const&, wux::DragEventArgs const& e) {
        Try([&] { AcceptTrashDrag(e); });
    };
    p.trashDragEnter = p.trash.DragEnter(winrt::auto_revoke, accept);
    p.trashDragOver = p.trash.DragOver(winrt::auto_revoke, accept);
    p.trashDrop = p.trash.Drop(
        winrt::auto_revoke, [](wf::IInspectable const&, wux::DragEventArgs const& e) {
            Try([&] { OnTrashDrop(e); }, L"Recycle Bin drop");
        });
}

// As wide as its spot in the dock, which its label covers too, so clicks and
// drops reach it wherever the label shows.
float TrashWidth() {
    return std::max(g_size.icon * TrashIconScale(), g_size.trashSlot);
}

void AddTrash(Plate& p, wuxc::Panel const& panel, wux::UIElement const& row) {
    float size = g_size.icon * TrashIconScale();
    float width = TrashWidth();
    wuxc::Grid trash;
    PlaceInPanel(panel, trash);
    trash.Width(width);
    trash.Height(size);
    trash.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));  // clickable everywhere
    wux::Automation::AutomationProperties::SetName(
        trash, UseTrashName() ? L"Trash" : L"Recycle Bin");
    wux::Automation::AutomationProperties::SetAutomationId(trash, L"RecycleBinButton");

    wuxc::Grid pressHost;
    pressHost.Width(width);
    pressHost.Height(size);
    pressHost.IsHitTestVisible(false);
    wuxc::Image image;
    image.Stretch(wuxm::Stretch::Uniform);
    pressHost.Children().Append(image);
    trash.Children().Append(pressHost);

    // Its menu opens above this, the width of the icon.
    wuxc::Border anchor;
    anchor.VerticalAlignment(wux::VerticalAlignment::Top);
    anchor.Height(0);
    anchor.Margin({0, -kTrashMenuLift * g_size.icon / kDefaultIconSize, 0, 0});
    anchor.IsHitTestVisible(false);
    trash.Children().Append(anchor);
    if (!InsertBesideRow(panel, row, trash)) return;

    p.trash = trash;
    p.trashPressHost = pressHost;
    p.trashImage = image;
    p.trashMenuAnchor = anchor;
    p.trashPress.Attach(trash, pressHost, width, size);
    p.trashPlacement = g_settings.allowMoveStartTrash ? g_settings.trashPos : WidgetPlacement::Right;
    p.trashCustomSlot = g_settings.trashSlot;
    p.trashOrder = g_settings.allowMoveStartTrash ? g_settings.trashOrder : 900;
    p.trashIsLeft = (p.trashPlacement == WidgetPlacement::Left);
    p.trashIsRight = (p.trashPlacement == WidgetPlacement::Right);
    if (p.trashIsRight && g_settings.dividerBeforeTrash && !p.divider) p.divider = AddDivider(panel, row);
    HookUpTrash(p, panel, row);
    StartTrash();
}

// Grows from its bottom edge like a button, and shifts with its divider. A
// XAML transform rather than its composition visual (as for buttons), so the
// area that takes clicks and drops grows and moves with it: XAML hit-tests by
// layout and render transforms, not by what composition does to the visual.
void SetTrashScale(Plate& p, float s, float tx, float dividerTx, float liftY = 0.0f) {
    if (!p.trash) return;
    if (!p.trashTransform) {
        p.trashTransform = wuxm::CompositeTransform();
        p.trash.RenderTransform(p.trashTransform);
    }
    float size = g_size.icon * TrashIconScale();
    auto& t = p.trashTransform;
    t.CenterX(TrashWidth() / 2);
    t.CenterY(size / 2 + g_size.icon / 2);
    t.ScaleX(s);
    t.ScaleY(s);
    t.TranslateX(tx);
    t.TranslateY(liftY);
    if (p.divider && p.trashIsFirstRight) SetTranslation(p.divider, dividerTx);
}

// ---- Movable Windows Start Button Tile ----

// Built-in MacShell Start Icon: Tahoe Cobalt Glass continuous squircle with
// liquid cobalt refraction, specular inner glass rim, and luminous 4-pane glyph.
wuxm::ImageSource MakeDefaultStartLogoBitmap(int px) {
    if (!EnsureGdiplus()) return nullptr;
    namespace gp = Gdiplus;
    bool darkDock = ActiveIconPackIsDark();
    int size = std::max(256, px);
    int t = (int)std::lround(size / kMacIconScale);
    float o = (size - t) * 0.5f;
    float tf = (float)t;

    gp::Bitmap face(t, t, PixelFormat32bppPARGB);
    {
        gp::Graphics g(&face);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);

        // 1. Deep Tahoe Cobalt Glass diagonal base gradient
        gp::LinearGradientBrush baseBr(gp::PointF(0.0f, 0.0f), gp::PointF(tf, tf),
                                       darkDock ? gp::Color(255, 52, 162, 255) : gp::Color(255, 71, 181, 255),
                                       darkDock ? gp::Color(255, 4, 27, 82) : gp::Color(255, 5, 37, 110));
        gp::Color bgCols[4] = {
            darkDock ? gp::Color(255, 52, 162, 255) : gp::Color(255, 71, 181, 255),
            darkDock ? gp::Color(255, 19, 100, 214) : gp::Color(255, 27, 123, 240),
            darkDock ? gp::Color(255, 7, 56, 154)   : gp::Color(255, 8, 72, 194),
            darkDock ? gp::Color(255, 4, 27, 82)    : gp::Color(255, 5, 37, 110),
        };
        gp::REAL bgPos[4] = {0.0f, 0.34f, 0.72f, 1.0f};
        baseBr.SetInterpolationColors(bgCols, bgPos, 4);
        g.FillRectangle(&baseBr, 0.0f, 0.0f, tf, tf);

        // 2. Top-left luminous liquid cyan caustic bloom
        {
            gp::GraphicsPath glow1;
            glow1.AddEllipse(-tf * 0.20f, -tf * 0.24f, tf * 1.15f, tf * 1.15f);
            gp::PathGradientBrush gb1(&glow1);
            gb1.SetCenterPoint(gp::PointF(tf * 0.24f, tf * 0.18f));
            gp::Color c1[3] = {
                gp::Color(0, 110, 220, 255),
                gp::Color(darkDock ? 68 : 88, 120, 224, 255),
                gp::Color(darkDock ? 148 : 172, 170, 238, 255),
            };
            gp::REAL p1[3] = {0.0f, 0.45f, 1.0f};
            gb1.SetInterpolationColors(c1, p1, 3);
            g.FillRectangle(&gb1, 0.0f, 0.0f, tf, tf);
        }

        // 3. Bottom-right deep sapphire refraction bounce
        {
            gp::GraphicsPath glow2;
            glow2.AddEllipse(tf * 0.16f, tf * 0.26f, tf * 1.05f, tf * 1.05f);
            gp::PathGradientBrush gb2(&glow2);
            gb2.SetCenterPoint(gp::PointF(tf * 0.80f, tf * 0.84f));
            gp::Color c2[3] = {
                gp::Color(0, 56, 180, 255),
                gp::Color(46, 76, 196, 255),
                gp::Color(92, 112, 222, 255),
            };
            gp::REAL p2[3] = {0.0f, 0.50f, 1.0f};
            gb2.SetInterpolationColors(c2, p2, 3);
            g.FillRectangle(&gb2, 0.0f, 0.0f, tf, tf);
        }

        // 4. Crisp upper Tahoe glass dome sheen
        {
            gp::LinearGradientBrush sheen(gp::PointF(0.0f, 0.0f), gp::PointF(0.0f, tf * 0.52f),
                                          gp::Color(86, 255, 255, 255), gp::Color(0, 255, 255, 255));
            gp::Color sCols[3] = {
                gp::Color(86, 255, 255, 255),
                gp::Color(24, 255, 255, 255),
                gp::Color(0, 255, 255, 255),
            };
            gp::REAL sPos[3] = {0.0f, 0.44f, 1.0f};
            sheen.SetInterpolationColors(sCols, sPos, 3);
            g.FillRectangle(&sheen, 0.0f, 0.0f, tf, tf * 0.52f);
        }

        // 5. Floating luminous 4-pane Windows 11 glyph
        auto addRR = [](gp::GraphicsPath& path, float rx, float ry, float rw, float rh, float rad) {
            float d = std::min(rad * 2.0f, std::min(rw, rh));
            path.AddArc(rx, ry, d, d, 180.0f, 90.0f);
            path.AddArc(rx + rw - d, ry, d, d, 270.0f, 90.0f);
            path.AddArc(rx + rw - d, ry + rh - d, d, d, 0.0f, 90.0f);
            path.AddArc(rx, ry + rh - d, d, d, 90.0f, 90.0f);
            path.CloseFigure();
        };

        const float glyphSpan = tf * 0.495f;
        const float gap = tf * 0.038f;
        const float cell = (glyphSpan - gap) * 0.5f;
        const float gx0 = (tf - glyphSpan) * 0.5f;
        const float gy0 = (tf - glyphSpan) * 0.5f;
        const float paneR = tf * 0.036f;

        // Soft recessed cobalt shadow under the 4 panes
        gp::SolidBrush shBr(gp::Color(72, 2, 16, 54));
        const float shOffY = tf * 0.022f;
        const float shOffX = tf * 0.008f;
        for (int gy = 0; gy < 2; ++gy) {
            for (int gx = 0; gx < 2; ++gx) {
                gp::GraphicsPath sp;
                addRR(sp, gx0 + gx * (cell + gap) + shOffX, gy0 + gy * (cell + gap) + shOffY,
                      cell, cell, paneR);
                g.FillPath(&shBr, &sp);
            }
        }

        // Pearl-white glass panes with subtle vertical luminance shift
        gp::LinearGradientBrush paneBr(gp::PointF(0.0f, gy0), gp::PointF(0.0f, gy0 + glyphSpan),
                                       gp::Color(252, 255, 255, 255), gp::Color(232, 214, 240, 255));
        gp::Pen paneRim(gp::Color(92, 255, 255, 255), std::max(1.0f, tf * 0.007f));
        for (int gy = 0; gy < 2; ++gy) {
            for (int gx = 0; gx < 2; ++gx) {
                gp::GraphicsPath pane;
                float px0 = gx0 + gx * (cell + gap);
                float py0 = gy0 + gy * (cell + gap);
                addRR(pane, px0, py0, cell, cell, paneR);
                g.FillPath(&paneBr, &pane);
                g.DrawPath(&paneRim, &pane);
            }
        }

        // 6. Signature Tahoe 45-degree specular glass inner rim clipped inside facePath
        gp::GraphicsPath facePath;
        BuildIconShapePath(0.0f, 0.0f, tf, tf, g_settings.iconRoundness, facePath);
        g.SetClip(&facePath);
        gp::LinearGradientBrush rimBr(gp::PointF(0.0f, 0.0f), gp::PointF(tf, tf),
                                      gp::Color(215, 224, 248, 255), gp::Color(150, 130, 222, 255));
        gp::Color rCols[5] = {
            gp::Color(215, 224, 248, 255),
            gp::Color(125, 192, 240, 255),
            gp::Color(24,  150, 220, 255),
            gp::Color(95,  140, 228, 255),
            gp::Color(168, 170, 236, 255),
        };
        gp::REAL rPos[5] = {0.0f, 0.25f, 0.50f, 0.75f, 1.0f};
        rimBr.SetInterpolationColors(rCols, rPos, 5);
        gp::Pen rimPen(&rimBr, std::max(2.0f, tf * 0.034f));
        rimPen.SetLineJoin(gp::LineJoinRound);
        g.DrawPath(&rimPen, &facePath);
        g.ResetClip();
    }

    // Composite clipped continuous squircle over matching macOS ambient drop shadow
    gp::GraphicsPath path;
    BuildIconShapePath(o, o, tf, tf, g_settings.iconRoundness, path);
    std::vector<BYTE> out((size_t)size * size * 4, 0);
    {
        gp::Bitmap mask(size, size, size * 4, PixelFormat32bppPARGB, out.data());
        gp::Graphics g(&mask);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::SolidBrush black(gp::Color(255, 0, 0, 0));
        g.FillPath(&black, &path);
    }
    std::vector<float> shadow((size_t)size * size);
    for (size_t i = 0; i < shadow.size(); ++i) shadow[i] = out[i * 4 + 3] / 255.0f;
    Blur(shadow, size, size, kTileShadowBlur * tf);
    int drop = (int)std::lround(kTileShadowDrop * tf);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float a = y >= drop ? shadow[(size_t)(y - drop) * size + x] : 0.0f;
            BYTE* p = &out[((size_t)y * size + x) * 4];
            p[0] = p[1] = p[2] = 0;
            p[3] = (BYTE)std::lround(a * kTileShadowOpacity * 255.0f);
        }
    }
    {
        gp::Bitmap canvas(size, size, size * 4, PixelFormat32bppPARGB, out.data());
        gp::Graphics g(&canvas);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::TextureBrush brush(&face);
        brush.TranslateTransform(o, o);
        g.FillPath(&brush, &path);
    }
    int outSize = size;
    if (px > 0 && px < size) {
        std::vector<BYTE> scaled;
        if (ScalePixelsWIC(out, size, size, px, px, scaled)) {
            out = std::move(scaled);
            outSize = px;
        }
    }
    return BitmapFromPixels(outSize, outSize, out);
}

void ApplyStartTileIconImage(Plate& p) {
    if (!p.startImage) return;
    float iconScale = 1.0f;
    wuxm::ImageSource src{nullptr};
    if (HasStartIcon()) {
        auto& custom = g_settings.customStart;
        if (!g_startIconSource) {
            auto const& path = ResolveCustomIconPath(custom, ActiveIconPackIsDark());
            g_startIconSource = LoadCustomIconSource(
                path, MagnifiedPixels(p.startImage, custom.scale), g_settings.startBorder);
        }
        src = *g_startIconSource;
        iconScale = custom.scale;
    }
    if (!src) {
        if (!g_movableStartIcon) {
            g_movableStartIcon = MakeDefaultStartLogoBitmap(MagnifiedPixels(p.startImage, kMacIconScale));
        }
        src = *g_movableStartIcon;
        iconScale = kMacIconScale;
    }
    if (src) p.startImage.Source(src);
    p.startAppliedScale = iconScale;
    if (!p.startImageScale) {
        p.startImageScale = wuxm::ScaleTransform();
        p.startImage.RenderTransformOrigin({0.5, 0.5});
        p.startImage.RenderTransform(p.startImageScale);
    }
    p.startImageScale.ScaleX(iconScale);
    p.startImageScale.ScaleY(iconScale);
}

float StartTileWidth() {
    return std::max(g_size.icon, g_size.stackSlot);
}

void AddStartTile(Plate& p, wuxc::Panel const& panel, wux::UIElement const& row) {
    float size = g_size.icon;
    float width = StartTileWidth();
    wuxc::Grid tile;
    PlaceInPanel(panel, tile);
    tile.Width(width);
    tile.Height(size);
    tile.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
    wux::Automation::AutomationProperties::SetName(tile, L"Start");
    wux::Automation::AutomationProperties::SetAutomationId(tile, L"MovableStartButton");

    wuxc::Grid pressHost;
    pressHost.Width(width);
    pressHost.Height(size);
    pressHost.IsHitTestVisible(false);
    wuxc::Image image;
    image.Stretch(wuxm::Stretch::Uniform);
    image.Width(size);
    image.Height(size);
    image.HorizontalAlignment(wux::HorizontalAlignment::Center);
    image.VerticalAlignment(wux::VerticalAlignment::Center);
    pressHost.Children().Append(image);
    tile.Children().Append(pressHost);
    if (!InsertBesideRow(panel, row, tile)) return;

    p.startTile = tile;
    p.startPressHost = pressHost;
    p.startImage = image;
    p.startLoaded = false;
    p.startPlacement = g_settings.startPos;
    p.startCustomSlot = g_settings.startSlot;
    p.startOrder = g_settings.startOrder;
    p.startIsLeft = (p.startPlacement == WidgetPlacement::Left);
    p.startIsRight = (p.startPlacement == WidgetPlacement::Right);
    p.startPress.Attach(tile, pressHost, width, size);
    if (p.startIsRight && g_settings.dividerBeforeTrash && !p.divider) p.divider = AddDivider(panel, row);

    auto tileWeak = winrt::make_weak(tile.as<wux::FrameworkElement>());
    auto panelWeak = winrt::make_weak(panel);
    auto rowWeak = winrt::make_weak(row);
    p.startDragPressed = tile.PointerPressed(
        winrt::auto_revoke,
        [tileWeak, panelWeak, rowWeak](wf::IInspectable const&,
                                       wuxi::PointerRoutedEventArgs const& e) {
            if (!g_settings.allowMoveStartTrash) return;
            if (auto tlEl = tileWeak.get()) {
                if (auto pnEl = panelWeak.get()) {
                    if (auto rwEl = rowWeak.get()) {
                        Try([&] { BeginExtraPointerPress(tlEl, pnEl, rwEl, ExtraDragKind::Start, 0, e); });
                    }
                }
            }
        });
    p.startTapped = tile.Tapped(
        winrt::auto_revoke, [](wf::IInspectable const&, wuxi::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            if (ExtraDragSuppressingTap()) return;
            if (g_settings.spotlightEnabled && g_settings.spotlightStartButton) {
                MacSpotlight::Toggle(-1);
            } else {
                OpenStart();
            }
        });
    auto openPowerMenu = [] {
        static ULONGLONG lastOpened = 0;
        ULONGLONG now = GetTickCount64();
        if (now - lastOpened < 250) return;
        lastOpened = now;
        PressKeys({VK_LWIN, 'X'});
    };
    p.startRightTapped = tile.RightTapped(
        winrt::auto_revoke,
        [openPowerMenu](wf::IInspectable const&, wuxi::RightTappedRoutedEventArgs const& e) {
            e.Handled(true);
            openPowerMenu();
        });
    p.startContextRequested = tile.ContextRequested(
        winrt::auto_revoke,
        [openPowerMenu](wux::UIElement const&, wuxi::ContextRequestedEventArgs const& e) {
            e.Handled(true);
            openPowerMenu();
        });
}

void SetStartTileScale(Plate& p, float s, float tx, float dividerTx, float liftY = 0.0f) {
    if (!p.startTile) return;
    if (!p.startTransform) {
        p.startTransform = wuxm::CompositeTransform();
        p.startTile.RenderTransform(p.startTransform);
    }
    float size = g_size.icon;
    auto& t = p.startTransform;
    t.CenterX(StartTileWidth() / 2);
    t.CenterY(size);
    t.ScaleX(s);
    t.ScaleY(s);
    t.TranslateX(tx);
    t.TranslateY(liftY);
    if (p.divider && p.startIsFirstRight) SetTranslation(p.divider, dividerTx);
}

// =============================================================================
// QUICK FOLDER STACKS (Up to 4 Pinned Folders + Squircle/Glow/Border + Custom Icons)
// =============================================================================

bool ResolveDarkVariant(IconVariantMode mode, bool dockIsLight) {
    switch (mode) {
        case IconVariantMode::AutoContrast: return dockIsLight;   // Light dock -> Dark variant, Dark dock -> Light variant
        case IconVariantMode::AutoMatch:    return !dockIsLight;  // Light dock -> Light variant, Dark dock -> Dark variant
        case IconVariantMode::AlwaysLight:  return false;
        case IconVariantMode::AlwaysDark:   return true;
    }
    return dockIsLight;
}

struct FolderStackIconCache {
    wuxm::ImageSource source{nullptr};
    float scale = 1.0f;
    int darkVariant = -1;
};
[[clang::no_destroy]] std::vector<FolderStackIconCache> g_folderStackIcons;
extern bool g_pointerOver;
std::atomic<bool> g_folderStackFlyoutOpen = false;
winrt::weak_ref<wux::UIElement> g_folderStackMenuFor;

void ClearFolderStackIconCache() {
    for (auto& c : g_folderStackIcons) {
        c.source = nullptr;
        c.scale = 1.0f;
        c.darkVariant = -1;
    }
}

size_t ActiveFolderStackCount() {
    size_t n = 0;
    for (size_t fi = 0; fi < g_settings.FolderStackCount(); ++fi) {
        if (IsFolderStackSlotActive(fi)) n++;
    }
    return n;
}

bool HasFolderStack() { return ActiveFolderStackCount() > 0; }

std::wstring FolderStackDisplayName(size_t slotIdx) {
    if (slotIdx == kTrayAppsSlot) return L"Background Apps";
    if (slotIdx >= g_settings.FolderStackCount()) return L"Stack " + std::to_wstring(slotIdx + 1);
    if (!g_settings.folderStackNames[slotIdx].empty()) return g_settings.folderStackNames[slotIdx];
    std::wstring const& p = g_settings.folderStackPaths[slotIdx];
    if (!p.empty()) {
        size_t slash = p.find_last_of(L"\\/");
        if (slash == std::wstring::npos || slash + 1 >= p.size()) return p;
        return p.substr(slash + 1);
    }
    return L"Stack " + std::to_wstring(slotIdx + 1);
}

// Renders raw procedural macOS folder artwork into premultiplied BGRA pixels
// so MakeSquircleIcon can wrap it in the exact same rounded tile, ambient glow,
// glass gloss, shadow, and adaptive inner glass border as every other dock icon.
// Style A — macOS Sequoia Classic sculpted folder (clean layered geometry, no boxy paper tabs)
std::vector<BYTE> MakeRawFolderPixels(int s, bool darkVariant) {
    std::vector<BYTE> pixels((size_t)s * s * 4, 0);
    if (!EnsureGdiplus()) return {};
    namespace gp = Gdiplus;
    gp::Bitmap bmp(s, s, s * 4, PixelFormat32bppPARGB, pixels.data());
    gp::Graphics g(&bmp);
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);

    auto addRR = [](gp::GraphicsPath& path, float rx, float ry, float rw, float rh, float r) {
        float d = std::min(r * 2.0f, std::min(rw, rh));
        path.AddArc(rx, ry, d, d, 180.0f, 90.0f);
        path.AddArc(rx + rw - d, ry, d, d, 270.0f, 90.0f);
        path.AddArc(rx + rw - d, ry + rh - d, d, d, 0.0f, 90.0f);
        path.AddArc(rx, ry + rh - d, d, d, 90.0f, 90.0f);
        path.CloseFigure();
    };

    const float S = (float)s;
    const float pad = S * 0.065f;
    const float fw = S - pad * 2.0f;

    // Back sculpted Sequoia folder shell & tab
    gp::GraphicsPath backP;
    float tabW = fw * 0.42f;
    float rTab = S * 0.075f;
    float topY = S * 0.145f;
    float shoulderY = S * 0.255f;
    backP.AddArc(pad, topY, rTab * 2.0f, rTab * 2.0f, 180.0f, 90.0f);
    backP.AddLine(pad + rTab, topY, pad + tabW - rTab * 0.55f, topY);
    backP.AddBezier(pad + tabW - rTab * 0.55f, topY,
                    pad + tabW + S * 0.025f, topY,
                    pad + tabW + S * 0.048f, shoulderY,
                    pad + tabW + S * 0.105f, shoulderY);
    backP.AddLine(pad + tabW + S * 0.105f, shoulderY, pad + fw - rTab, shoulderY);
    backP.AddArc(pad + fw - rTab * 2.0f, shoulderY, rTab * 2.0f, rTab * 2.0f, 270.0f, 90.0f);
    backP.AddLine(pad + fw, shoulderY + rTab, pad + fw, S * 0.80f);
    backP.AddLine(pad + fw, S * 0.80f, pad, S * 0.80f);
    backP.CloseFigure();
    gp::LinearGradientBrush backBr(
        gp::PointF(0, topY), gp::PointF(0, S * 0.80f),
        darkVariant ? gp::Color(255, 68, 128, 214)  : gp::Color(255, 86, 184, 255),
        darkVariant ? gp::Color(255, 36, 76, 148)   : gp::Color(255, 32, 132, 236));
    g.FillPath(&backBr, &backP);

    // Subtle soft ambient shadow cast under the front folder flap
    gp::GraphicsPath shP;
    addRR(shP, pad + S * 0.015f, S * 0.32f, fw - S * 0.03f, S * 0.56f, S * 0.095f);
    gp::SolidBrush shBr(darkVariant ? gp::Color(92, 6, 12, 28) : gp::Color(62, 12, 56, 128));
    g.FillPath(&shBr, &shP);

    // Front sculpted macOS Sequoia folder body
    gp::GraphicsPath frontP;
    float frontY = S * 0.305f;
    float frontH = S * 0.555f;
    addRR(frontP, pad, frontY, fw, frontH, S * 0.095f);
    gp::LinearGradientBrush frontBr(
        gp::PointF(0, frontY), gp::PointF(0, frontY + frontH),
        darkVariant ? gp::Color(255, 96, 162, 246)  : gp::Color(255, 132, 214, 255),
        darkVariant ? gp::Color(255, 36, 84, 178)   : gp::Color(255, 34, 138, 244));
    g.FillPath(&frontBr, &frontP);

    // Top inner glass highlight strip + subtle embossed crease lines (signature Sequoia look)
    g.SetClip(&frontP);
    gp::LinearGradientBrush lipBr(
        gp::PointF(0, frontY), gp::PointF(0, frontY + S * 0.085f),
        darkVariant ? gp::Color(115, 220, 240, 255) : gp::Color(155, 255, 255, 255),
        gp::Color(0, 255, 255, 255));
    g.FillRectangle(&lipBr, pad, frontY, fw, S * 0.085f);

    gp::Pen hiLine(darkVariant ? gp::Color(90, 200, 230, 255) : gp::Color(125, 255, 255, 255),
                   std::max(1.2f, S * 0.013f));
    gp::Pen loLine(darkVariant ? gp::Color(70, 12, 28, 72) : gp::Color(55, 14, 72, 162),
                   std::max(1.2f, S * 0.013f));
    float cy1 = frontY + S * 0.068f;
    g.DrawLine(&hiLine, pad + S * 0.03f, cy1, pad + fw - S * 0.03f, cy1);
    g.DrawLine(&loLine, pad + S * 0.03f, cy1 + S * 0.014f, pad + fw - S * 0.03f, cy1 + S * 0.014f);
    g.ResetClip();

    gp::Pen rimPen(darkVariant ? gp::Color(110, 185, 224, 255) : gp::Color(160, 255, 255, 255),
                   std::max(1.3f, S * 0.015f));
    g.DrawPath(&rimPen, &frontP);

    return pixels;
}

// Loads a Folder Stack's icon matching exact dock sizing & Light/Dark variant:
FolderStackIconCache const& FolderStackIconFor(size_t slotIdx, wux::UIElement const& el, bool darkVariant) {
    static const FolderStackIconCache kEmpty{};
    if (slotIdx == kTrayAppsSlot || slotIdx >= g_settings.FolderStackCount()) return kEmpty;
    if (g_folderStackIcons.size() <= slotIdx) g_folderStackIcons.resize(slotIdx + 1);
    auto& cache = g_folderStackIcons[slotIdx];
    int dv = darkVariant ? 1 : 0;
    if (cache.source && cache.darkVariant == dv) return cache;

    // Pick custom Light/Dark icon override with automatic single-icon fallback
    bool useDarkCustom = ActiveIconPackIsDark();
    std::wstring const& prefCustom = useDarkCustom ? g_settings.folderStackDarkIcons[slotIdx]
                                                   : g_settings.folderStackIcons[slotIdx];
    std::wstring const& fallCustom = useDarkCustom ? g_settings.folderStackIcons[slotIdx]
                                                   : g_settings.folderStackDarkIcons[slotIdx];
    std::wstring const& customPath = !prefCustom.empty() ? prefCustom : fallCustom;
    if (!customPath.empty()) {
        int px = MagnifiedPixels(el, g_settings.iconPackScale);
        if (auto src = LoadCustomIconSource(customPath, px, g_settings.iconPackBorder)) {
            cache.source = src;
            cache.scale = g_settings.iconPackScale;
            cache.darkVariant = dv;
            return cache;
        }
    }

    // Optional macOS "Display as Stack" (cascading top 3 items) or iOS/Mac "2x2 Mini-Grid" folder icon preview
    auto collectPreviewPaths = [&](size_t slot, int maxN) -> std::vector<std::wstring> {
        std::vector<std::wstring> out;
        auto customList = SplitPipeList(g_settings.folderStackItems[slot]);
        for (auto const& it : customList) {
            if (!it.empty() && GetFileAttributesW(it.c_str()) != INVALID_FILE_ATTRIBUTES) {
                out.push_back(it);
                if ((int)out.size() >= maxN) return out;
            }
        }
        std::wstring dir = g_settings.folderStackPaths[slot];
        if (!dir.empty()) {
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                    if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
                    if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0) continue;
                    out.push_back(dir + L"\\" + fd.cFileName);
                    if ((int)out.size() >= maxN) break;
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
        }
        return out;
    };
    auto extractThumbPbgra = [&](std::wstring const& itemPath, int sz) -> std::vector<BYTE> {
        std::vector<BYTE> px;
        winrt::com_ptr<IShellItem> si;
        winrt::com_ptr<IShellItemImageFactory> fac;
        HBITMAP hb = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(itemPath.c_str(), nullptr, __uuidof(IShellItem), si.put_void())) &&
            SUCCEEDED(si->QueryInterface(__uuidof(IShellItemImageFactory), fac.put_void())) &&
            SUCCEEDED(fac->GetImage(SIZE{sz, sz}, SIIGBF_BIGGERSIZEOK, &hb)) && hb) {
            BITMAP bm{};
            if (GetObjectW(hb, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight != 0) {
                int iw = bm.bmWidth, ih = std::abs(bm.bmHeight);
                BITMAPINFO bi{};
                bi.bmiHeader = {sizeof(BITMAPINFOHEADER), iw, -ih, 1, 32, BI_RGB};
                std::vector<BYTE> raw((size_t)iw * ih * 4);
                HDC scr = GetDC(nullptr);
                if (GetDIBits(scr, hb, 0, (UINT)ih, raw.data(), &bi, DIB_RGB_COLORS) > 0) {
                    bool anyA = false, straight = false;
                    for (size_t i = 0; i < raw.size(); i += 4) {
                        BYTE a = raw[i + 3];
                        if (a) anyA = true;
                        if (raw[i] > a || raw[i + 1] > a || raw[i + 2] > a) straight = true;
                    }
                    if (!anyA) {
                        for (size_t i = 3; i < raw.size(); i += 4) raw[i] = 255;
                    } else if (straight) {
                        for (size_t i = 0; i < raw.size(); i += 4) {
                            UINT a = raw[i + 3];
                            raw[i + 0] = (BYTE)((raw[i + 0] * a + 127) / 255);
                            raw[i + 1] = (BYTE)((raw[i + 1] * a + 127) / 255);
                            raw[i + 2] = (BYTE)((raw[i + 2] * a + 127) / 255);
                        }
                    }
                    if (iw == sz && ih == sz) px = std::move(raw);
                    else ScalePixelsWIC(raw, iw, ih, sz, sz, px);
                }
                ReleaseDC(nullptr, scr);
            }
            DeleteObject(hb);
        }
        return px;
    };

    FolderStackDisplay dispMode = g_settings.folderStackDisplays[slotIdx];
    if (dispMode == FolderStackDisplay::Stack || dispMode == FolderStackDisplay::MiniGrid) {
        auto previewItems = collectPreviewPaths(slotIdx, dispMode == FolderStackDisplay::MiniGrid ? 4 : 3);
        if (!previewItems.empty() && EnsureGdiplus()) {
            namespace gp = Gdiplus;
            std::vector<BYTE> compPx((size_t)256 * 256 * 4, 0);
            {
                gp::Bitmap canvas(256, 256, 256 * 4, PixelFormat32bppPARGB, compPx.data());
                gp::Graphics fg(&canvas);
                fg.SetSmoothingMode(gp::SmoothingModeAntiAlias);
                fg.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
                if (dispMode == FolderStackDisplay::MiniGrid) {
                    // Upgraded macOS/iOS frosted glass 2x2 App Library folder squircle:
                    // layered glass gradient, top specular sheen, recessed mini-squircle cells, and matching Sequoia mini-folders!
                    gp::LinearGradientBrush bgBr(
                        gp::PointF(0, 0), gp::PointF(0, 256),
                        darkVariant ? gp::Color(236, 48, 52, 66) : gp::Color(236, 246, 249, 255),
                        darkVariant ? gp::Color(244, 22, 24, 34) : gp::Color(242, 216, 224, 240));
                    fg.FillRectangle(&bgBr, 0, 0, 256, 256);

                    gp::LinearGradientBrush sheenBr(
                        gp::PointF(0, 0), gp::PointF(0, 118),
                        gp::Color(darkVariant ? 34 : 96, 255, 255, 255),
                        gp::Color(0, 255, 255, 255));
                    fg.FillRectangle(&sheenBr, 0, 0, 256, 118);

                    auto addMiniR = [&](gp::GraphicsPath& p, float x, float y, float w, float h, float r) {
                        float d = r * 2.0f;
                        p.AddArc(x, y, d, d, 180.0f, 90.0f);
                        p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
                        p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
                        p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
                        p.CloseFigure();
                    };

                    int cellSz = 82;
                    float offs[4][2] = {{34.0f, 34.0f}, {140.0f, 34.0f}, {34.0f, 140.0f}, {140.0f, 140.0f}};
                    for (size_t k = 0; k < std::min<size_t>(4, previewItems.size()); ++k) {
                        float cx0 = offs[k][0], cy0 = offs[k][1];
                        gp::GraphicsPath shP;
                        addMiniR(shP, cx0, cy0 + 4.0f, (float)cellSz, (float)cellSz, 20.0f);
                        gp::SolidBrush shB(gp::Color(darkVariant ? 78 : 34, 0, 0, 0));
                        fg.FillPath(&shB, &shP);

                        gp::GraphicsPath tileP;
                        addMiniR(tileP, cx0, cy0, (float)cellSz, (float)cellSz, 20.0f);
                        gp::LinearGradientBrush tileBg(
                            gp::PointF(cx0, cy0), gp::PointF(cx0, cy0 + cellSz),
                            darkVariant ? gp::Color(246, 62, 66, 80) : gp::Color(250, 255, 255, 255),
                            darkVariant ? gp::Color(246, 40, 44, 56) : gp::Color(246, 236, 240, 248));
                        fg.FillPath(&tileBg, &tileP);

                        DWORD attr = GetFileAttributesW(previewItems[k].c_str());
                        bool isFolderItem = (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
                        std::vector<BYTE> tpx = isFolderItem
                                                    ? MakeRawFolderPixels(cellSz, darkVariant)
                                                    : extractThumbPbgra(previewItems[k], cellSz);
                        if (!tpx.empty()) {
                            gp::GraphicsState sv = fg.Save();
                            fg.SetClip(&tileP);
                            gp::Bitmap tb(cellSz, cellSz, cellSz * 4, PixelFormat32bppPARGB, tpx.data());
                            float padI = isFolderItem ? 7.0f : 9.0f;
                            fg.DrawImage(&tb, gp::RectF(cx0 + padI, cy0 + padI, cellSz - padI * 2.0f, cellSz - padI * 2.0f));
                            fg.Restore(sv);
                        }
                        gp::Pen tileRim(darkVariant ? gp::Color(68, 255, 255, 255) : gp::Color(155, 255, 255, 255), 1.8f);
                        fg.DrawPath(&tileRim, &tileP);
                    }
                } else {
                    // Polished macOS Stack squircle: frosted glass base + 3 softly cascaded rounded cards (matches exact Dock icon size & border!)
                    gp::LinearGradientBrush bgBr(
                        gp::PointF(0, 0), gp::PointF(0, 256),
                        darkVariant ? gp::Color(232, 42, 46, 58) : gp::Color(232, 240, 244, 252),
                        darkVariant ? gp::Color(240, 24, 26, 34) : gp::Color(238, 212, 220, 236));
                    fg.FillRectangle(&bgBr, 0, 0, 256, 256);

                    auto addR = [&](gp::GraphicsPath& p, float x, float y, float w, float h, float r) {
                        float d = r * 2.0f;
                        p.AddArc(x, y, d, d, 180.0f, 90.0f);
                        p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
                        p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
                        p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
                        p.CloseFigure();
                    };
                    int n = (int)std::min<size_t>(3, previewItems.size());
                    for (int idx = n - 1; idx >= 0; --idx) {
                        int sz = 166 - idx * 20;
                        float dx = (256.0f - sz) * 0.5f;
                        float dy = 68.0f - idx * 24.0f;
                        float cr = 26.0f - idx * 3.0f;
                        gp::GraphicsPath sp;
                        addR(sp, dx, dy + 6.0f, (float)sz, (float)sz, cr);
                        gp::SolidBrush sh(gp::Color(darkVariant ? 68 : 44, 0, 0, 0));
                        fg.FillPath(&sh, &sp);

                        gp::GraphicsPath cp;
                        addR(cp, dx, dy, (float)sz, (float)sz, cr);
                        gp::SolidBrush cardBg(darkVariant ? gp::Color(242, 54, 58, 70) : gp::Color(246, 250, 252, 255));
                        fg.FillPath(&cardBg, &cp);

                        auto tpx = extractThumbPbgra(previewItems[(size_t)idx], sz);
                        if (!tpx.empty()) {
                            gp::GraphicsState stSave = fg.Save();
                            fg.SetClip(&cp);
                            gp::Bitmap tb(sz, sz, sz * 4, PixelFormat32bppPARGB, tpx.data());
                            float padI = sz * 0.08f;
                            fg.DrawImage(&tb, gp::RectF(dx + padI, dy + padI, sz - padI * 2.0f, sz - padI * 2.0f));
                            fg.Restore(stSave);
                        }
                        gp::Pen rim(darkVariant ? gp::Color(92, 255, 255, 255) : gp::Color(175, 255, 255, 255), 2.0f);
                        fg.DrawPath(&rim, &cp);
                    }
                }
            }
            int targetPx = MagnifiedPixels(el, kMacIconScale);
            IconPixels tile = MakeSquircleIcon(std::move(compPx), 256, 256, targetPx);
            if (!tile.keepStock && tile.size > 0 && !tile.pixels.empty()) {
                Try([&] { cache.source = BitmapFromPixels(tile.size, tile.size, tile.pixels); },
                    dispMode == FolderStackDisplay::MiniGrid ? L"MiniGrid icon" : L"Stack icon");
                cache.scale = kMacIconScale;
                cache.darkVariant = dv;
                if (cache.source) return cache;
            }
        }
    }

    auto rawPx = MakeRawFolderPixels(256, darkVariant);
    if (rawPx.empty()) return cache;
    if (g_settings.squircleIcons) {
        int targetPx = MagnifiedPixels(el, kMacIconScale);
        // Lifted satin dark-slate / satin pearl Sequoia tile backdrop
        std::vector<BYTE> facePx((size_t)256 * 256 * 4, 0);
        {
            namespace gp = Gdiplus;
            gp::Bitmap faceBmp(256, 256, 256 * 4, PixelFormat32bppPARGB, facePx.data());
            gp::Bitmap fldBmp(256, 256, 256 * 4, PixelFormat32bppPARGB, rawPx.data());
            gp::Graphics fg(&faceBmp);
            fg.SetSmoothingMode(gp::SmoothingModeAntiAlias);
            fg.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
            gp::LinearGradientBrush bgBr(
                gp::PointF(0, 0), gp::PointF(0, 256),
                darkVariant ? gp::Color(255, 58, 63, 76)   : gp::Color(255, 246, 249, 255),
                darkVariant ? gp::Color(255, 38, 42, 54)   : gp::Color(255, 224, 232, 246));
            fg.FillRectangle(&bgBr, 0, 0, 256, 256);
            fg.DrawImage(&fldBmp, gp::RectF(30.0f, 30.0f, 196.0f, 196.0f));
        }
        IconPixels tile = MakeSquircleIcon(std::move(facePx), 256, 256, targetPx);
        if (!tile.keepStock && tile.size > 0 && !tile.pixels.empty()) {
            Try([&] { cache.source = BitmapFromPixels(tile.size, tile.size, tile.pixels); },
                L"Folder Stack squircle");
            cache.scale = kMacIconScale;
            cache.darkVariant = dv;
            if (cache.source) return cache;
        }
    }
    int px = std::clamp(MagnifiedPixels(el, 1.0f), 64, 256);
    std::vector<BYTE> scaled;
    if (px < 256 && ScalePixelsWIC(rawPx, 256, 256, px, px, scaled)) {
        Try([&] { cache.source = BitmapFromPixels(px, px, scaled); }, L"Folder Stack icon");
    } else {
        Try([&] { cache.source = BitmapFromPixels(256, 256, rawPx); }, L"Folder Stack icon");
    }
    cache.scale = 1.0f;
    cache.darkVariant = dv;
    return cache;
}

void ApplyFolderStackIconImage(Plate const& p, Plate::FolderStackEl& fs) {
    if (!fs.image) return;
    bool darkVar = ResolveDarkVariant(g_settings.folderVariant, p.isLight);
    auto const& ic = FolderStackIconFor(fs.slotIndex, fs.image, darkVar);
    if (!ic.source) return;
    fs.image.Source(ic.source);
    fs.appliedIconScale = ic.scale;
    if (!fs.imageScale) {
        fs.imageScale = wuxm::ScaleTransform();
        fs.image.RenderTransformOrigin({0.5, 0.5});
        fs.image.RenderTransform(fs.imageScale);
    }
    fs.imageScale.ScaleX(ic.scale);
    fs.imageScale.ScaleY(ic.scale);
}

struct TrayAppSnapshotItem {
    std::wstring name;
    std::wstring cleanName;
    int iconW = 0, iconH = 0;
    std::vector<BYTE> iconPx;
    HWND targetHwnd = nullptr;
    UINT callbackMsg = 0;
    UINT uid = 0;
    UINT uVersion = 0;
    DWORD pid = 0;
    std::wstring exePath;
    int xamlIdx = -1;
};

struct SniffedTrayIcon {
    HWND hwnd = nullptr;
    UINT uid = 0;
    UINT callbackMsg = 0;
    UINT uVersion = 0;
    DWORD pid = 0;
    std::wstring exePath;
    std::wstring exeLeafLow;
    std::wstring tip;
};
std::mutex g_sniffedTrayMutex;
std::vector<SniffedTrayIcon> g_sniffedTrayIcons;
std::mutex g_trayAppsSnapMutex;
std::vector<TrayAppSnapshotItem> g_trayAppsSnap;
[[clang::no_destroy]] std::vector<winrt::weak_ref<wux::FrameworkElement>> g_trayAppXamlRefs;
void RefreshTrayAppsSnapshotOnUiThread(bool preserveOrder = false);
void InvokeTrayAppOnUiThread(int idx, bool rightClick);
void PrewarmTrayOverflowOnceAsync();

namespace DockStackPopup {
bool ToggleOrOpen(size_t slotIdx, int anchorCenterX, int dockTopY, RECT monRect,
                  float dpiScale, bool sysLight);
void Close();
void OnSettingsReloaded();
void Shutdown();
}  // namespace DockStackPopup

HWND PlateWindow(Plate& p);

void OpenFolderStackInExplorer(size_t slotIdx) {
    if (slotIdx == kTrayAppsSlot || slotIdx >= g_settings.FolderStackCount()) return;
    if (!g_settings.folderStackPaths[slotIdx].empty()) {
        ShellExecuteW(nullptr, L"open", g_settings.folderStackPaths[slotIdx].c_str(),
                      nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    for (auto const& it : SplitPipeList(g_settings.folderStackItems[slotIdx])) {
        DWORD attrs = GetFileAttributesW(it.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            ShellExecuteW(nullptr, L"open", it.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
    }
}

std::mutex g_pendingSettingsSyncMu;
std::unordered_map<std::wstring, std::wstring> g_pendingSettingsSync;
inline void SyncSettingsLocalCfgKey(PCWSTR key, std::wstring const& val) {
    std::lock_guard lk(g_pendingSettingsSyncMu);
    g_pendingSettingsSync[key] = val;
}

void UpdateStackSettingQuiet(PCWSTR key, std::wstring const& val) {
    EnsureConfigLoaded();
    std::wstring path = ConfigFilePath();
    {
        std::lock_guard lock(g_cfgMutex);
        g_cfg[key] = val;
    }
    SyncSettingsLocalCfgKey(key, val);
    QueueShellJob([path = std::move(path)] {
        std::lock_guard lock(g_cfgMutex);
        if (SaveConfigToFile(path, g_cfg)) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
                uint64_t stamp = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                                 fad.ftLastWriteTime.dwLowDateTime;
                g_lastConfigWriteTime.store(stamp);
            }
        }
    });
}

void UpdateStackSettingAndApply(PCWSTR key, std::wstring const& val) {
    EnsureConfigLoaded();
    {
        std::lock_guard lock(g_cfgMutex);
        g_cfg[key] = val;
        SaveConfigToFile(ConfigFilePath(), g_cfg);
    }
    if (HWND mw = g_modWindow.load()) PostMessageW(mw, kApplyConfigMessage, 0, 0);
}

ULONGLONG g_folderStackMenuClosedAt = 0;

void ShowFolderStackContextMenu(wux::FrameworkElement const& anchor, size_t slotIdx) {
    if (slotIdx == kTrayAppsSlot || slotIdx >= g_settings.FolderStackCount()) return;
    SuppressLabel();
    DockStackPopup::Close();
    wuxc::MenuFlyout menu;
    ApplyMenuFlyoutTheme(menu, anchor);
    auto add = [&](std::wstring const& text, std::function<void()> action) {
        wuxc::MenuFlyoutItem item;
        item.Text(text);
        item.Click([action](wf::IInspectable const&, wux::RoutedEventArgs const&) { action(); });
        menu.Items().Append(item);
    };
    auto setSlotView = [slotIdx](FolderStackView nv, PCWSTR nvStr) {
        if (slotIdx < g_settings.FolderStackCount()) g_settings.folderStackViews[slotIdx] = nv;
        UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackView", slotIdx).c_str(), nvStr);
        DockStackPopup::OnSettingsReloaded();
    };
    auto setSlotSort = [slotIdx](FolderStackSort ns, PCWSTR nsStr) {
        if (slotIdx < g_settings.FolderStackCount()) {
            g_settings.folderStackSorts[slotIdx] = ns;
            g_settings.folderStackSortRev[slotIdx] = false;
        }
        UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackSort", slotIdx).c_str(), nsStr);
        UpdateStackSettingQuiet(FolderSlotKey(L"dockItems.folderStackSortRev", slotIdx).c_str(), L"0");
        DockStackPopup::OnSettingsReloaded();
    };
    FolderStackView curV = g_settings.folderStackViews[slotIdx];
    add(std::wstring(curV == FolderStackView::Auto ? L"✓  " : L"    ") + L"View: Automatic",
        [setSlotView] { setSlotView(FolderStackView::Auto, L"auto"); });
    add(std::wstring(curV == FolderStackView::Grid ? L"✓  " : L"    ") + L"View: Grid",
        [setSlotView] { setSlotView(FolderStackView::Grid, L"grid"); });
    add(std::wstring(curV == FolderStackView::List ? L"✓  " : L"    ") + L"View: List",
        [setSlotView] { setSlotView(FolderStackView::List, L"list"); });
    add(std::wstring(curV == FolderStackView::Fan ? L"✓  " : L"    ") + L"View: Fan",
        [setSlotView] { setSlotView(FolderStackView::Fan, L"fan"); });
    auto setStackNames = [](StackNameMode nm, PCWSTR nmStr) {
        g_settings.folderStackNamesMode = nm;
        g_settings.folderStackHideNames = (nm == StackNameMode::Hidden);
        UpdateStackSettingQuiet(L"dockItems.folderStackNamesMode", nmStr);
        UpdateStackSettingQuiet(L"dockItems.folderStackHideNames", g_settings.folderStackHideNames ? L"1" : L"0");
        DockStackPopup::OnSettingsReloaded();
    };
    StackNameMode curSN = g_settings.folderStackNamesMode;
    add(std::wstring(curSN == StackNameMode::Always ? L"✓  " : L"    ") + L"Names: Always",
        [setStackNames] { setStackNames(StackNameMode::Always, L"always"); });
    add(std::wstring(curSN == StackNameMode::Hover  ? L"✓  " : L"    ") + L"Names: On Hover",
        [setStackNames] { setStackNames(StackNameMode::Hover, L"hover"); });
    add(std::wstring(curSN == StackNameMode::Hidden ? L"✓  " : L"    ") + L"Names: Hidden",
        [setStackNames] { setStackNames(StackNameMode::Hidden, L"hidden"); });
    add(std::wstring(g_settings.folderStackHideListTags ? L"✓  " : L"    ") + L"Hide List Type Labels",
        [] {
            g_settings.folderStackHideListTags = !g_settings.folderStackHideListTags;
            UpdateStackSettingQuiet(L"dockItems.folderStackHideListTags", g_settings.folderStackHideListTags ? L"1" : L"0");
            DockStackPopup::OnSettingsReloaded();
        });
    add(std::wstring(g_settings.folderStackCloseOnDesktop ? L"✓  " : L"    ") + L"Close on Desktop Click",
        [] {
            g_settings.folderStackCloseOnDesktop = !g_settings.folderStackCloseOnDesktop;
            UpdateStackSettingQuiet(L"dockItems.folderStackCloseOnDesktop", g_settings.folderStackCloseOnDesktop ? L"1" : L"0");
        });
    menu.Items().Append(wuxc::MenuFlyoutSeparator());
    auto setSlotDisp = [slotIdx](FolderStackDisplay nd, PCWSTR ndStr) {
        if (slotIdx < g_settings.FolderStackCount()) g_settings.folderStackDisplays[slotIdx] = nd;
        if (slotIdx < g_folderStackIcons.size()) g_folderStackIcons[slotIdx] = {};
        UpdateStackSettingAndApply(FolderSlotKey(L"dockItems.folderStackDisplay", slotIdx).c_str(), ndStr);
    };
    FolderStackDisplay curD = g_settings.folderStackDisplays[slotIdx];
    add(std::wstring(curD == FolderStackDisplay::Folder ? L"✓  " : L"    ") + L"Display as: Folder",
        [setSlotDisp] { setSlotDisp(FolderStackDisplay::Folder, L"folder"); });
    add(std::wstring(curD == FolderStackDisplay::Stack ? L"✓  " : L"    ") + L"Display as: Stack",
        [setSlotDisp] { setSlotDisp(FolderStackDisplay::Stack, L"stack"); });
    add(std::wstring(curD == FolderStackDisplay::MiniGrid ? L"✓  " : L"    ") + L"Display as: 2\u00D72 Mini-Grid",
        [setSlotDisp] { setSlotDisp(FolderStackDisplay::MiniGrid, L"miniGrid"); });
    menu.Items().Append(wuxc::MenuFlyoutSeparator());
    FolderStackSort curS = g_settings.folderStackSorts[slotIdx];
    add(std::wstring(curS == FolderStackSort::Name ? L"✓  " : L"    ") + L"Sort: Name",
        [setSlotSort] { setSlotSort(FolderStackSort::Name, L"alpha"); });
    add(std::wstring(curS == FolderStackSort::Recent ? L"✓  " : L"    ") + L"Sort: Recent",
        [setSlotSort] { setSlotSort(FolderStackSort::Recent, L"newest"); });
    add(std::wstring(curS == FolderStackSort::Type ? L"✓  " : L"    ") + L"Sort: Type",
        [setSlotSort] { setSlotSort(FolderStackSort::Type, L"type"); });
    menu.Items().Append(wuxc::MenuFlyoutSeparator());
    add(L"Manage Stack Items", [slotIdx] { OpenSettingsForStackSlot(slotIdx); });
    if (!g_settings.folderStackPaths[slotIdx].empty()) {
        add(L"Open in File Explorer", [slotIdx] { OpenFolderStackInExplorer(slotIdx); });
    }
    add(L"Edit Dock Settings", [] { OpenSettingsWindow(); });

    menu.Placement(wuxc::Primitives::FlyoutPlacementMode::Top);
    menu.Opened([stack = winrt::make_weak(wuxm::VisualTreeHelper::GetParent(anchor).as<wux::UIElement>())](auto&&, auto&&) {
        g_folderStackMenuFor = stack;
        g_folderStackFlyoutOpen = true;
        StyleTaskbarFlyoutPopups();
        StartFrames();
    });
    menu.Closed([](auto&&, auto&&) {
        g_folderStackMenuFor = nullptr;
        g_folderStackFlyoutOpen = false;
        g_folderStackMenuClosedAt = GetTickCount64();
    });
    menu.ShowAt(anchor);
}

void ShowFolderStackFlyout(wux::FrameworkElement const& anchor, size_t slotIdx) {
    if (!IsFolderStackSlotActive(slotIdx)) return;
    SuppressLabel();

    auto stackEl = wuxm::VisualTreeHelper::GetParent(anchor).try_as<wux::FrameworkElement>();
    POINT curPt{};
    GetCursorPos(&curPt);
    int anchorCx = curPt.x;
    int dockTopY = curPt.y - 24;
    float dpiScale = 1.0f;
    bool sysLight = SystemIsLight(anchor);
    HMONITOR mon = MonitorFromPoint(curPt, MONITOR_DEFAULTTONEAREST);

    if (stackEl && g_plates) {
        for (auto& p : *g_plates) {
            bool found = false;
            for (auto const& fs : p.folderStacks) {
                if (fs.slotIndex == slotIdx && fs.root == stackEl) {
                    found = true;
                    break;
                }
            }
            if (!found) continue;
            auto panel = p.panel.get();
            auto root = panel ? panel.XamlRoot() : nullptr;
            auto content = root ? root.Content() : nullptr;
            HWND tbHwnd = PlateWindow(p);
            RECT tbRect{};
            if (content && tbHwnd && GetWindowRect(tbHwnd, &tbRect)) {
                dpiScale = (float)root.RasterizationScale();
                auto ptStack = stackEl.TransformToVisual(content).TransformPoint(
                    {(float)stackEl.ActualWidth() * 0.5f, 0.0f});
                auto ptPanel = panel.TransformToVisual(content).TransformPoint({0.0f, 0.0f});
                anchorCx = tbRect.left + (int)std::lround(ptStack.X * dpiScale);
                dockTopY = tbRect.top + (int)std::lround((ptPanel.Y + p.top + p.hideY) * dpiScale);
                mon = MonitorFromWindow(tbHwnd, MONITOR_DEFAULTTONEAREST);
            }
            break;
        }
    }

    MONITORINFO mi{sizeof(mi)};
    RECT monRect{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (mon && GetMonitorInfoW(mon, &mi)) monRect = mi.rcMonitor;

    if (g_plates) {
        for (auto& p : *g_plates) {
            for (auto& fs : p.folderStacks) {
                if (fs.slotIndex == slotIdx) fs.press.Reset();
            }
        }
    }
    bool opened = DockStackPopup::ToggleOrOpen(slotIdx, anchorCx, dockTopY, monRect, dpiScale, sysLight);
    if (opened) {
        g_folderStackMenuFor = stackEl ? winrt::make_weak(stackEl.as<wux::UIElement>()) : nullptr;
        g_folderStackFlyoutOpen = true;
        StartFrames();
    } else {
        g_folderStackMenuFor = nullptr;
        g_folderStackFlyoutOpen = false;
    }
}

float FolderStackWidth() {
    return std::max(g_size.icon, g_size.stackSlot);
}

struct DragSnapItem {
    float origCenterX = 0.0f;
    bool isApp = false;
    ExtraDragKind kind = ExtraDragKind::Folder;
    bool isRight = false;
    int plateIdx = -1;
    size_t cfgSlot = 0;
    winrt::weak_ref<wux::FrameworkElement> appEl;
};

struct DragBucketEntry {
    ExtraDragKind kind = ExtraDragKind::Folder;
    size_t cfgSlot = 0;
};

struct PendingExtraDragCommit {
    bool pending = false;
    ExtraDragKind kind = ExtraDragKind::Folder;
    size_t cfgSlot = 0;
    WidgetPlacement placement = WidgetPlacement::Right;
    int customSlot = 1;
    std::vector<DragBucketEntry> bucket;
    float releasePanelX = 0.0f;
    winrt::weak_ref<wux::UIElement> row;
};

struct ExtraDragState {
    bool tracking = false;
    bool active = false;
    bool holdingPostDrop = false;
    ExtraDragKind kind = ExtraDragKind::Folder;
    size_t cfgSlot = 0;
    winrt::weak_ref<wux::UIElement> row;
    winrt::weak_ref<wuxc::Panel> panel;
    winrt::weak_ref<wux::FrameworkElement> tileRoot;
    POINT pressScreenPt{};
    float pressPanelX = 0.0f;
    float pressPanelY = 0.0f;
    float grabOffsetX = 0.0f;
    float curPanelX = 0.0f;
    float minDragX = 0.0f;
    float maxDragX = 0.0f;
    float slotW = 56.0f;
    // Immutable snapshot taken once at drag start -> ZERO XAML CapturePointer or tree mutations!
    std::vector<DragSnapItem> stationary;
    size_t origInsertPos = 0;
    size_t curInsertPos = 0;
    bool origWasRight = false;
    bool hasRightDivider = false;
    float origRightDivX = 0.0f;
    WidgetPlacement targetPlc = WidgetPlacement::Right;
    int targetSlot = 1;
    bool targetIsRight = false;
    std::vector<DragBucketEntry> targetBucket;
    bool hasValidTarget = false;
    float leadDivPreviewShift = 0.0f;
    float lastSwitchPanelX = 0.0f;
    bool hasSwitchedOnce = false;
    ULONGLONG lastSwitchTick = 0;
    ULONGLONG holdUntilTick = 0;
    ULONGLONG suppressTapUntil = 0;
};
[[clang::no_destroy]] ExtraDragState g_extraDrag;
[[clang::no_destroy]] PendingExtraDragCommit g_pendingExtraCommit;

bool ExtraDragSuppressingTap() {
    return g_extraDrag.active || g_extraDrag.holdingPostDrop || GetTickCount64() < g_extraDrag.suppressTapUntil;
}

void CommitPendingExtraDrag();
void StepExtraDrag();
void FinishExtraDragHold(Plate& plate);
void CancelExtraDragIfActive(bool commit = false);

void AddFolderStacks(Plate& p, wuxc::Panel const& panel, wux::UIElement const& row) {
    float size = g_size.icon;
    float width = FolderStackWidth();
    for (size_t slotIdx = 0; slotIdx < g_settings.FolderStackCount(); ++slotIdx) {
        if (!IsFolderStackSlotActive(slotIdx)) continue;

        wuxc::Grid stack;
        PlaceInPanel(panel, stack);
        stack.Width(width);
        stack.Height(size);
        stack.Background(wuxm::SolidColorBrush(Color{0, 0, 0, 0}));
        wux::Automation::AutomationProperties::SetName(stack, FolderStackDisplayName(slotIdx));
        wux::Automation::AutomationProperties::SetAutomationId(
            stack, L"FolderStackButton_" + std::to_wstring(slotIdx + 1));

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
        stack.Children().Append(pressHost);

        wuxc::Border anchor;
        anchor.VerticalAlignment(wux::VerticalAlignment::Top);
        anchor.Height(0);
        anchor.Margin({0, -kTrashMenuLift * g_size.icon / kDefaultIconSize, 0, 0});
        anchor.IsHitTestVisible(false);
        stack.Children().Append(anchor);
        if (!InsertBesideRow(panel, row, stack)) continue;

        auto& fs = p.folderStacks.emplace_back();
        fs.slotIndex = slotIdx;
        fs.placement = g_settings.folderStackPos[slotIdx];
        fs.customSlot = g_settings.folderStackSlot[slotIdx];
        fs.order = g_settings.folderStackOrder[slotIdx];
        fs.isLeftPlaced = (fs.placement == WidgetPlacement::Left);
        fs.isRightPlaced = (fs.placement == WidgetPlacement::Right);
        fs.root = stack;
        fs.pressHost = pressHost;
        fs.image = image;
        fs.anchor = anchor;
        fs.loaded = false;
        fs.press.Attach(stack, pressHost, width, size);
        if (fs.isRightPlaced && g_settings.dividerBeforeTrash && !p.divider) p.divider = AddDivider(panel, row);

        auto stackWeak = winrt::make_weak(stack.as<wux::FrameworkElement>());
        auto panelWeak = winrt::make_weak(panel);
        auto rowWeak = winrt::make_weak(row);
        fs.dragPressed = stack.PointerPressed(
            winrt::auto_revoke,
            [stackWeak, panelWeak, rowWeak, slotIdx](wf::IInspectable const&,
                                                     wuxi::PointerRoutedEventArgs const& e) {
                if (auto stEl = stackWeak.get()) {
                    if (auto pnEl = panelWeak.get()) {
                        if (auto rwEl = rowWeak.get()) {
                            Try([&] { BeginExtraPointerPress(stEl, pnEl, rwEl, ExtraDragKind::Folder, slotIdx, e); });
                        }
                    }
                }
            });
        // Drag movement & drop tracked cleanly in StepExtraDrag() via Win32 cursor polling.

        stack.AllowDrop(true);
        auto acceptStackDrop = [slotIdx](wf::IInspectable const&, wux::DragEventArgs const& e) {
            if (!e.DataView().Contains(wadt::StandardDataFormats::StorageItems())) return;
            e.AcceptedOperation(wadt::DataPackageOperation::Link);
            if (auto ui = e.DragUIOverride()) {
                ui.Caption(L"Add to " + FolderStackDisplayName(slotIdx));
            }
            e.Handled(true);
        };
        fs.fileDragEnter = stack.DragEnter(winrt::auto_revoke, acceptStackDrop);
        fs.fileDragOver = stack.DragOver(winrt::auto_revoke, acceptStackDrop);
        fs.fileDrop = stack.Drop(
            winrt::auto_revoke,
            [slotIdx](wf::IInspectable const&, wux::DragEventArgs const& e) {
                e.Handled(true);
                e.AcceptedOperation(wadt::DataPackageOperation::None);
                if (!e.DataView().Contains(wadt::StandardDataFormats::StorageItems())) return;
                QueueShellJob([items = winrt::make_agile(e.DataView().GetStorageItemsAsync()), slotIdx] {
                    std::vector<std::wstring> dropped;
                    try {
                        for (auto const& it : items.get().get()) {
                            auto p = it.Path();
                            if (!p.empty()) dropped.emplace_back(p.c_str(), p.size());
                        }
                    } catch (...) { return; }
                    if (dropped.empty() || slotIdx == kTrayAppsSlot || slotIdx >= g_settings.FolderStackCount()) return;
                    auto cur = SplitPipeList(g_settings.folderStackItems[slotIdx]);
                    bool changed = false;
                    for (auto const& dp : dropped) {
                        std::wstring low = LowerCaseStr(dp);
                        bool dup = false;
                        for (auto const& ex : cur) if (LowerCaseStr(ex) == low) { dup = true; break; }
                        if (!dup) { cur.push_back(dp); changed = true; }
                    }
                    if (changed) {
                        std::wstring joined = JoinPipeList(cur);
                        g_settings.folderStackItems[slotIdx] = joined;
                        UpdateStackSettingAndApply(FolderSlotKey(L"dockItems.folderStackItems", slotIdx).c_str(), joined);
                    }
                });
            });

        fs.tapped = stack.Tapped(
            winrt::auto_revoke,
            [anchorWeak = winrt::make_weak(anchor), slotIdx](wf::IInspectable const&,
                                                             wuxi::TappedRoutedEventArgs const& e) {
                e.Handled(true);
                if (g_extraDrag.active || GetTickCount64() < g_extraDrag.suppressTapUntil) return;
                if (auto el = anchorWeak.get()) {
                    Try([&] { ShowFolderStackFlyout(el, slotIdx); }, L"Folder Stack");
                }
            });
        auto openCtx = [anchorWeak = winrt::make_weak(anchor), slotIdx] {
            static ULONGLONG lastOpened = 0;
            ULONGLONG now = GetTickCount64();
            if (g_folderStackFlyoutOpen || (now - lastOpened) < 250 || (now - g_folderStackMenuClosedAt) < 400) return;
            lastOpened = now;
            if (auto el = anchorWeak.get()) Try([&] { ShowFolderStackContextMenu(el, slotIdx); });
        };
        fs.rightTapped = stack.RightTapped(
            winrt::auto_revoke,
            [openCtx](wf::IInspectable const&, wuxi::RightTappedRoutedEventArgs const& e) {
                e.Handled(true);
                openCtx();
            });
        fs.contextRequested = stack.ContextRequested(
            winrt::auto_revoke,
            [openCtx](wux::UIElement const&, wuxi::ContextRequestedEventArgs const& e) {
                e.Handled(true);
                openCtx();
            });
    }
}

Plate::FolderStackEl* FolderStackAt(Plate& p, int idx) {
    if (idx < 0) return nullptr;
    int cur = 0;
    for (auto& fs : p.folderStacks) {
        if (cur == idx) return &fs;
        cur++;
    }
    return nullptr;
}

void SetFolderStackScale(Plate& p, int idx, float s, float tx, float dividerTx, float liftY = 0.0f) {
    auto* fs = FolderStackAt(p, idx);
    if (!fs || !fs->root) return;
    if (!fs->transform) {
        fs->transform = wuxm::CompositeTransform();
        fs->root.RenderTransform(fs->transform);
    }
    float size = g_size.icon;
    auto& t = fs->transform;
    t.CenterX(FolderStackWidth() / 2);
    t.CenterY(size);
    t.ScaleX(s);
    t.ScaleY(s);
    t.TranslateX(tx);
    t.TranslateY(liftY);
    if (fs->isFirstRightItem && p.divider) SetTranslation(p.divider, dividerTx);
}

