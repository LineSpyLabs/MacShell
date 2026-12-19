// =============================================================================
// MAGNIFICATION
// =============================================================================

// The row under the pointer, re-read every frame.
void OnAppButtonPressedForBounce(wux::FrameworkElement const& button) {
    if (!g_settings.launchBounce || g_dragging) return;
    Indicator* ind = FindIndicator(button);
    if (ind && IsRunning(*ind)) return;  // only hop when launching an unopened pinned app
    if (Button* b = FindButton(button)) {
        b->launchBounceStart = GetTickCount64();
        StartFrames();
    }
}

float LaunchBounceOffsetY(wux::FrameworkElement const& el) {
    if (!g_settings.launchBounce || g_dragging) return 0.0f;
    Button* b = FindButton(el);
    if (!b || !b->launchBounceStart) return 0.0f;
    constexpr float kBounceDurMs = 920.0f;
    float elapsed = (float)(GetTickCount64() - b->launchBounceStart);
    if (elapsed < 0.0f || elapsed >= kBounceDurMs) {
        b->launchBounceStart = 0;
        return 0.0f;
    }
    float t = elapsed / kBounceDurMs;
    float maxHop = std::min(g_size.icon * 0.34f, std::max(10.0f, g_size.bounceRoom + g_size.icon * 0.14f));
    constexpr float kPi = 3.14159265f;
    float hop = 0.0f;
    if (t < 0.52f) {
        float u = t / 0.52f;
        hop = maxHop * std::pow(std::max(0.0f, std::sin(u * kPi)), 1.35f);
    } else {
        float u = (t - 0.52f) / 0.48f;
        hop = (maxHop * 0.56f) * std::pow(std::max(0.0f, std::sin(u * kPi)), 1.35f);
    }
    return -hop;
}

struct RowItem {
    winrt::weak_ref<wux::FrameworkElement> element;
    float center = 0;  // in the row
    float width = 0;
    float scale = 1.0f;
    float scaleVel = 0.0f;
    float liftY = 0.0f;
    float shift = 0;
    bool trash = false;
    bool startTile = false;
    int liveWidgetIdx = -1;
    int folderStackIdx = -1;
    float opacity = 1.0f;
};

std::vector<RowItem> g_row;
winrt::weak_ref<wux::UIElement> g_rowParent;

bool g_pointerOver = false;
float g_pointerX = 0;
float g_pointerPanelX = 0;
float g_pointerPanelY = 0;
bool g_dockExpanded = false;  // magnified, or about to be
bool g_anchorLeftEnd = true;  // which end stays put as the dock grows
float g_maxGrowth = 0, g_lastGrowth = 0;
float g_growLeftEase = 0;     // what's left of a jump when the end that stays put switches

// Scales the icon from its bottom edge, shifts it by `tx`, and moves it down
// onto the dock.
void SetScale(wux::FrameworkElement const& el, float s, float tx = 0, float liftY = 0.0f) {
    auto visual = wuxh::ElementCompositionPreview::GetElementVisual(el);
    float pivotY = (float)el.ActualHeight() / 2 + g_size.icon / 2;
    visual.CenterPoint({(float)el.ActualWidth() / 2, pivotY, 0});
    visual.Scale({s, s, 1});
    SetTranslation(el, tx, GetRowOffsetY(wuxm::VisualTreeHelper::GetParent(el)) + LaunchBounceOffsetY(el) + liftY);
    if (Indicator* ind = FindIndicator(el)) SyncProgressTarget(*ind);
    PlaceDot(el, tx);
    PlaceProgress(el, s, tx);
    PlaceBadge(el, s, tx);
    PlaceStockIndicators(el, s);
}

void ReapplyButton(wux::FrameworkElement const& button) {
    for (auto& item : g_row) {
        if (item.element.get() == button) return SetScale(button, item.scale, item.shift, item.liftY);
    }
    SetScale(button, 1.0f);
}

void SetDividerShift(Divider& d, float tx) {
    if (!d.element || std::fabs(tx - d.shift) < 0.01f) return;
    d.shift = tx;
    SetTranslation(d.element, tx);
}

// (Re)builds the row in `parent`, keeping sizes in progress. Icons that left
// it go back to normal size.
void BuildRow(wux::UIElement const& parent) {
    std::vector<RowItem> old = std::move(g_row);
    Plate* oldPlate = GetRowPlate(g_rowParent.get());
    if (g_rowParent.get() != parent) g_maxGrowth = g_lastGrowth = g_growLeftEase = 0;
    g_row.clear();
    g_rowParent = nullptr;

    // Carries over an item's size in progress, if it was in the row.
    auto carryOver = [&old](RowItem& item, auto matches) {
        for (auto& o : old) {
            if (!matches(o)) continue;
            item.scale = o.scale;
            item.scaleVel = o.scaleVel;
            item.liftY = o.liftY;
            item.shift = o.shift;
            item.opacity = o.opacity;
            o = RowItem{};  // still in the row; don't reset it below
            return;
        }
    };

    if (parent) {
        for (auto& icon : GetIcons(parent)) {
            float pitch = std::max(1.0f, icon.width + 2 * g_size.buttonMargin);
            RowItem item{winrt::make_weak(icon.element), icon.left + icon.width / 2, pitch};
            carryOver(item, [&](RowItem const& o) { return o.element.get() == icon.element; });
            g_row.push_back(item);
        }
        std::sort(g_row.begin(), g_row.end(),
                  [](RowItem const& a, RowItem const& b) { return a.center < b.center; });
        g_rowParent = winrt::make_weak(parent);

        Plate* p = GetRowPlate(parent);
        if (p && !g_row.empty()) {
            int fsIdx = 0;
            for (auto& fs : p->folderStacks) {
                if (fs.root && fs.root.Visibility() == Visibility::Visible) {
                    RowItem item{nullptr, fs.center, g_size.stackSlot};
                    item.folderStackIdx = fsIdx;
                    if (oldPlate == p) {
                        carryOver(item, [fsIdx](RowItem const& o) { return o.folderStackIdx == fsIdx; });
                    }
                    g_row.push_back(item);
                }
                fsIdx++;
            }
        }
        if (p && !g_row.empty()) {
            int lwIdx = 0;
            for (auto& lw : p->liveWidgets) {
                if (lw.root && lw.root.Visibility() == Visibility::Visible) {
                    RowItem item{nullptr, lw.center, g_size.stackSlot};
                    item.liveWidgetIdx = lwIdx;
                    if (oldPlate == p) {
                        carryOver(item, [lwIdx](RowItem const& o) { return o.liveWidgetIdx == lwIdx; });
                    }
                    g_row.push_back(item);
                }
                lwIdx++;
            }
        }
        if (p && p->trash && !g_row.empty() && p->trash.Visibility() == Visibility::Visible) {
            RowItem item{nullptr, p->trashCenter, g_size.trashSlot};
            item.trash = true;
            if (oldPlate == p) carryOver(item, [](RowItem const& o) { return o.trash; });
            g_row.push_back(item);
        }
        if (p && p->startTile && !g_row.empty() && p->startTile.Visibility() == Visibility::Visible) {
            RowItem item{nullptr, p->startCenter, g_size.stackSlot};
            item.startTile = true;
            if (oldPlate == p) carryOver(item, [](RowItem const& o) { return o.startTile; });
            g_row.push_back(item);
        }
        // Keep g_row strictly sorted left-to-right so Left, Center, and Custom-Slot widgets
        // magnify, spread, glow, and show hover labels in seamless visual order!
        std::sort(g_row.begin(), g_row.end(),
                  [](RowItem const& a, RowItem const& b) { return a.center < b.center; });
    }

    for (auto& o : old) {
        if (auto icon = o.element.get()) {
            SetScale(icon, 1.0f);
            wuxh::ElementCompositionPreview::GetElementVisual(icon).Opacity(1.0f);
        }
        if (o.folderStackIdx >= 0 && oldPlate) {
            SetFolderStackScale(*oldPlate, o.folderStackIdx, 1.0f, 0, 0);
            if (auto* fs = FolderStackAt(*oldPlate, o.folderStackIdx); fs && fs->root) {
                wuxh::ElementCompositionPreview::GetElementVisual(fs->root).Opacity(1.0f);
            }
        }
        if (o.liveWidgetIdx >= 0 && oldPlate) {
            SetLiveWidgetScale(*oldPlate, o.liveWidgetIdx, 1.0f, 0, 0);
            if (auto* lw = LiveWidgetAt(*oldPlate, o.liveWidgetIdx); lw && lw->root) {
                wuxh::ElementCompositionPreview::GetElementVisual(lw->root).Opacity(1.0f);
            }
        }
        if (o.trash && oldPlate) {
            SetTrashScale(*oldPlate, 1.0f, 0, 0);
            if (oldPlate->trash) {
                wuxh::ElementCompositionPreview::GetElementVisual(oldPlate->trash).Opacity(1.0f);
            }
        }
        if (o.startTile && oldPlate) {
            SetStartTileScale(*oldPlate, 1.0f, 0, 0);
            if (oldPlate->startTile) {
                wuxh::ElementCompositionPreview::GetElementVisual(oldPlate->startTile).Opacity(1.0f);
            }
        }
    }
    if (oldPlate && oldPlate != GetRowPlate(parent)) {
        for (auto& d : oldPlate->dividers) SetDividerShift(d, 0);
        for (auto& d : oldPlate->rightDividers) SetDividerShift(d, 0);
    }
}

// =============================================================================
// LAYOUT
// =============================================================================

void MoveExplorerFirst(wux::FrameworkElement const& explorer);
void NoteExplorerFirst();

// The bin's room past the last app, as the row's margin, not the last button's,
// so the taskbar sees each app at its real size when dragging. Kept on top of
// any margin the taskbar sets.
bool g_applyingRowMargin = false;

struct ScopedRowMarginGuard {
    bool prev;
    ScopedRowMarginGuard() : prev(g_applyingRowMargin) { g_applyingRowMargin = true; }
    ~ScopedRowMarginGuard() { g_applyingRowMargin = prev; }
};

wux::Thickness RowMarginWithDockOffset(wux::Thickness base, float leftRoom, float rightRoom) {
    base.Left += leftRoom;
    base.Right += rightRoom;
    return base;
}

bool MarginApproxEqual(wux::Thickness const& a, wux::Thickness const& b) {
    return std::fabs(a.Left - b.Left) < 0.5 && std::fabs(a.Top - b.Top) < 0.5 &&
           std::fabs(a.Right - b.Right) < 0.5 && std::fabs(a.Bottom - b.Bottom) < 0.5;
}

void ApplyRowMargin(wux::FrameworkElement const& row) {
    if (g_applyingRowMargin) return;
    Plate* p = GetRowPlate(row);
    if (!p || !p->rowMarginKnown) return;
    auto current = row.Margin();
    auto want = RowMarginWithDockOffset(p->rowMargin, p->rowRoomLeft, p->rowRoom);
    if (MarginApproxEqual(current, want)) return;
    // Never compound our own current or previous applied margins back into p->rowMargin!
    if ((p->hasAppliedRowMargin && MarginApproxEqual(current, p->lastAppliedRowMargin)) ||
        (p->hasPrevAppliedRowMargin && MarginApproxEqual(current, p->prevAppliedRowMargin))) {
        ScopedRowMarginGuard guard;
        p->prevAppliedRowMargin = p->lastAppliedRowMargin;
        p->hasPrevAppliedRowMargin = p->hasAppliedRowMargin;
        p->lastAppliedRowMargin = want;
        p->hasAppliedRowMargin = true;
        row.Margin(want);
        return;
    }
    // Only accept top/bottom updates from Windows while we own horizontal room, preventing
    // any stale taskbar margin callback from snowballing Left/Right into a XAML LayoutCycle!
    if (p->rowRoomLeft > 0.5f || p->rowRoom > 0.5f) {
        p->rowMargin.Top = current.Top;
        p->rowMargin.Bottom = current.Bottom;
    } else if (!MarginApproxEqual(current, p->rowMargin)) {
        p->rowMargin = current;
    }
    want = RowMarginWithDockOffset(p->rowMargin, p->rowRoomLeft, p->rowRoom);
    if (MarginApproxEqual(current, want)) return;
    ScopedRowMarginGuard guard;
    p->prevAppliedRowMargin = p->lastAppliedRowMargin;
    p->hasPrevAppliedRowMargin = p->hasAppliedRowMargin;
    p->lastAppliedRowMargin = want;
    p->hasAppliedRowMargin = true;
    row.Margin(want);
}

bool ApplyRowRoom(Plate& p, float leftRoom, float rightRoom) {
    auto row = p.row.get().try_as<wux::FrameworkElement>();
    if (!row) return false;
    auto dp = wux::FrameworkElement::MarginProperty();
    if (!FindOverride(row, dp)) {
        p.rowMargin = row.Margin();
        p.rowMarginKnown = true;
        Track(row, dp, ApplyRowMargin);
    } else if (!p.rowMarginKnown) {
        for (auto& saved : g_savedRowMargins) {
            if (saved.row.get() == row) {
                p.rowMargin = saved.margin;
                p.rowMarginKnown = true;
                break;
            }
        }
        p.rowMarginKnown = true;
    }
    p.rowRoomLeft = leftRoom;
    p.rowRoom = rightRoom;
    auto want = RowMarginWithDockOffset(p.rowMargin, leftRoom, rightRoom);
    auto cur = row.Margin();
    if (!MarginApproxEqual(cur, want)) {
        p.prevAppliedRowMargin = p.hasAppliedRowMargin ? p.lastAppliedRowMargin : cur;
        p.hasPrevAppliedRowMargin = true;
        p.lastAppliedRowMargin = want;
        p.hasAppliedRowMargin = true;
        ScopedRowMarginGuard guard;
        row.Margin(want);
        return true;
    }
    p.lastAppliedRowMargin = want;
    p.hasAppliedRowMargin = true;
    return false;
}

// Space for the Recycle Bin's divider, if it has one.
bool HasCustomDividerAtSlot(size_t slot1Based) {
    for (int at : g_settings.customDividers) {
        if (at > 0 && (size_t)at == slot1Based) return true;
    }
    return false;
}

struct DockExtraRef {
    ExtraDragKind kind = ExtraDragKind::Folder;
    int idx = -1;
    int order = 0;
};

struct PlannedInlineItem {
    ExtraDragKind kind = ExtraDragKind::Folder;
    int idx = -1;
    bool divAfter = false;
};

struct DockSlotPlan {
    std::vector<DockExtraRef> leftItems;
    std::vector<bool> leftDivAfter;
    float leftRoom = 0.0f;

    std::vector<std::vector<PlannedInlineItem>> inlineAfterApp;  // indexed by app order index [0..N-1]
    std::vector<bool> appDivAfter;                               // divider immediately after app order index [0..N-1]
    float lastInlineRoom = 0.0f;                                 // width of inlineAfterApp[N-1] (right of last app, left of right divider)

    std::vector<DockExtraRef> rightItems;  // folders, widgets, start/trash placed in right section
    bool leadRightDiv = false;
    std::vector<bool> rightDivAfter;       // indexed across rightItems
    float rightRoom = 0.0f;                // includes lastInlineRoom + leadRightDiv + rightItems
    size_t totalDivCount = 0;
};

DockSlotPlan ComputeDockSlotPlan(Plate const& p, std::vector<Icon> const& icons,
                                 std::vector<size_t> const& order) {
    DockSlotPlan plan;
    const size_t N = order.size();
    plan.inlineAfterApp.resize(N);
    plan.appDivAfter.assign(N, false);

    std::vector<std::vector<DockExtraRef>> inlineRaw(N);
    auto placeExtra = [&](ExtraDragKind kind, int idx, WidgetPlacement plc, int cSlot, int ord) {
        DockExtraRef ref{kind, idx, ord};
        if (plc == WidgetPlacement::Left) {
            plan.leftItems.push_back(ref);
        } else if (plc == WidgetPlacement::Center && N >= 2) {
            size_t afterIdx = (N / 2) - 1;
            inlineRaw[afterIdx].push_back(ref);
        } else if (plc == WidgetPlacement::CustomSlot && N >= 1) {
            size_t afterIdx = (size_t)std::clamp(cSlot, 1, (int)N) - 1;
            inlineRaw[afterIdx].push_back(ref);
        } else {
            plan.rightItems.push_back(ref);
        }
    };

    // Partition Folder Stacks, Live Widgets, Movable Start Tile & Recycle Bin into Left / Inline / Right
    int fi = 0;
    for (auto const& fs : p.folderStacks) {
        placeExtra(ExtraDragKind::Folder, fi++, fs.placement, fs.customSlot, fs.order);
    }
    int wi = 0;
    for (auto const& lw : p.liveWidgets) {
        placeExtra(ExtraDragKind::Widget, wi++, lw.placement, lw.customSlot, lw.order);
    }
    if (p.startTile) {
        placeExtra(ExtraDragKind::Start, 0, p.startPlacement, p.startCustomSlot, p.startOrder);
    }
    if (p.trash) {
        if (g_settings.allowMoveStartTrash) {
            placeExtra(ExtraDragKind::Trash, 0, p.trashPlacement, p.trashCustomSlot, p.trashOrder);
        } else {
            placeExtra(ExtraDragKind::Trash, 0, WidgetPlacement::Right, 1, 9999);
        }
    }
    auto byOrder = [](DockExtraRef const& a, DockExtraRef const& b) {
        if (a.order != b.order) return a.order < b.order;
        if (a.kind != b.kind) return (int)a.kind < (int)b.kind;
        return a.idx < b.idx;
    };
    std::sort(plan.leftItems.begin(), plan.leftItems.end(), byOrder);
    for (auto& v : inlineRaw) std::sort(v.begin(), v.end(), byOrder);
    std::sort(plan.rightItems.begin(), plan.rightItems.end(), byOrder);

    size_t totalInline = 0;
    for (auto const& v : inlineRaw) totalInline += v.size();
    size_t totalRight = plan.rightItems.size();
    size_t totalVis = plan.leftItems.size() + N + totalInline + totalRight;

    // Leading Explorer divider position among apps
    size_t explorerAfterApp = SIZE_MAX;
    if (g_settings.dividerAfterLeft && N > 0) {
        size_t k = 0;
        while (k < N && !IsAppButton(icons[order[k]].element)) k++;
        if (k < N && IsFileExplorer(icons[order[k]].element)) k++;
        if (k > 0) explorerAfterApp = k - 1;
    }

    size_t visSlot = 1;

    // 1. Left items
    plan.leftDivAfter.assign(plan.leftItems.size(), false);
    for (size_t i = 0; i < plan.leftItems.size(); ++i) {
        size_t s = visSlot++;
        plan.leftRoom += g_size.stackSlot;
        if (s < totalVis && HasCustomDividerAtSlot(s)) {
            plan.leftDivAfter[i] = true;
            plan.leftRoom += g_size.dividerSpace;
            plan.totalDivCount++;
        }
    }

    // 2. Apps + inline items
    for (size_t a = 0; a < N; ++a) {
        size_t appSlot = visSlot++;
        bool isLastApp = (a + 1 == N);
        bool hasInlineHere = !inlineRaw[a].empty();
        bool wantAfterApp = (a == explorerAfterApp) || HasCustomDividerAtSlot(appSlot);

        if (!isLastApp) {
            if (wantAfterApp && appSlot < totalVis) {
                plan.appDivAfter[a] = true;
                plan.totalDivCount++;
            }
            for (size_t k = 0; k < inlineRaw[a].size(); ++k) {
                size_t slot = visSlot++;
                PlannedInlineItem pi{};
                pi.kind = inlineRaw[a][k].kind;
                pi.idx = inlineRaw[a][k].idx;
                if (slot < totalVis && HasCustomDividerAtSlot(slot)) {
                    pi.divAfter = true;
                    plan.totalDivCount++;
                }
                plan.inlineAfterApp[a].push_back(pi);
            }
        } else if (hasInlineHere) {
            if (wantAfterApp && appSlot < totalVis) {
                plan.appDivAfter[a] = true;
                plan.lastInlineRoom += g_size.dividerSpace;
                plan.totalDivCount++;
            }
            for (size_t k = 0; k < inlineRaw[a].size(); ++k) {
                size_t slot = visSlot++;
                bool isLastInline = (k + 1 == inlineRaw[a].size());
                PlannedInlineItem pi{};
                pi.kind = inlineRaw[a][k].kind;
                pi.idx = inlineRaw[a][k].idx;
                plan.lastInlineRoom += g_size.stackSlot;
                if (!isLastInline) {
                    if (slot < totalVis && HasCustomDividerAtSlot(slot)) {
                        pi.divAfter = true;
                        plan.lastInlineRoom += g_size.dividerSpace;
                        plan.totalDivCount++;
                    }
                } else if (totalRight > 0 && (g_settings.dividerBeforeTrash || HasCustomDividerAtSlot(slot))) {
                    plan.leadRightDiv = true;
                    plan.totalDivCount++;
                }
                plan.inlineAfterApp[a].push_back(pi);
            }
        } else {
            if (totalRight > 0 && (g_settings.dividerBeforeTrash || wantAfterApp)) {
                plan.leadRightDiv = true;
                plan.totalDivCount++;
            }
        }
    }

    // 3. Right section (lastInlineRoom + Lead Divider + Right items)
    plan.rightRoom = plan.lastInlineRoom;
    plan.rightDivAfter.assign(totalRight, false);
    if (totalRight > 0) {
        if (plan.leadRightDiv) plan.rightRoom += g_size.dividerSpace;
        plan.rightRoom += (float)plan.rightItems.size() * g_size.stackSlot;
        for (size_t r = 0; r < totalRight; ++r) {
            size_t s = visSlot++;
            if (r + 1 < totalRight && HasCustomDividerAtSlot(s)) {
                plan.rightDivAfter[r] = true;
                plan.rightRoom += g_size.dividerSpace;
                plan.totalDivCount++;
            }
        }
    }
    return plan;
}

size_t PlateRightItemCount(Plate const& p) {
    size_t cnt = 0;
    if (p.trash && p.trashIsRight) cnt++;
    if (p.startTile && p.startIsRight) cnt++;
    for (auto const& fs : p.folderStacks) { if (fs.isRightPlaced) cnt++; }
    for (auto const& lw : p.liveWidgets) { if (lw.isRightPlaced) cnt++; }
    return cnt;
}

struct ButtonLayout {
    wux::FrameworkElement first{nullptr};
    wux::FrameworkElement last{nullptr};
    std::vector<size_t> order;
    DockSlotPlan plan;
    bool marginsChanged = false;
};

// Room for dividers & inline/left/right widgets, as extra margin. File Explorer is moved first if needed.
ButtonLayout LayOutButtons(Plate& p, std::vector<Icon> const& icons) {
    std::vector<size_t> order(icons.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return icons[a].slotLeft < icons[b].slotLeft; });

    constexpr size_t kNone = SIZE_MAX;
    size_t firstApp = kNone, explorer = kNone;
    for (size_t i : order) {
        if (!IsAppButton(icons[i].element)) continue;
        if (firstApp == kNone) firstApp = i;
        if (explorer == kNone && IsFileExplorer(icons[i].element)) explorer = i;
    }
    if (g_settings.explorerFirst && explorer != kNone) {
        if (explorer != firstApp) {
            if (!g_dragging && !g_extraDrag.active) MoveExplorerFirst(icons[explorer].element);
        } else {
            NoteExplorerFirst();
        }
    }

    DockSlotPlan plan = ComputeDockSlotPlan(p, icons, order);
    bool rowChanged = ApplyRowRoom(p, plan.leftRoom, plan.rightRoom);

    std::vector<float> left(icons.size()), right(icons.size());
    for (size_t a = 0; a + 1 < order.size(); ++a) {
        float extraR = 0.0f;
        if (plan.appDivAfter[a]) extraR += g_size.dividerSpace;
        for (auto const& pi : plan.inlineAfterApp[a]) {
            extraR += g_size.stackSlot;
            if (pi.divAfter) extraR += g_size.dividerSpace;
        }
        right[order[a]] = extraR;
    }

    bool changed = rowChanged;
    for (size_t i = 0; i < icons.size(); i++) {
        Button* b = FindButton(icons[i].element);
        if (!b || (std::fabs(b->extraLeft - left[i]) < 0.5f &&
                   std::fabs(b->extraRight - right[i]) < 0.5f)) {
            continue;
        }
        b->extraLeft = left[i];
        b->extraRight = right[i];
        ApplySpacing(icons[i].element);
        changed = true;
    }
    if (changed) MarkPlatesDirty();

    ButtonLayout layout;
    layout.first = icons[order.front()].element;
    layout.last = icons[order.back()].element;
    layout.order = std::move(order);
    layout.plan = std::move(plan);
    layout.marginsChanged = changed;
    return layout;
}

// ---- Direct Dock Drag-and-Drop Reordering for Folder Stacks & Live Widgets ----
PCWSTR WidgetPlacementToStr(WidgetPlacement p) {
    switch (p) {
        case WidgetPlacement::Left: return L"left";
        case WidgetPlacement::Center: return L"center";
        case WidgetPlacement::CustomSlot: return L"custom";
        case WidgetPlacement::Right:
        default: return L"right";
    }
}

void PersistExtraPositionsToConfig() {
    {
        std::lock_guard lock(g_cfgMutex);
        for (size_t fi = 0; fi < g_settings.FolderStackCount(); ++fi) {
            if (fi >= kDefaultFolderStackSlots && !IsFolderStackSlotActive(fi)) continue;
            g_cfg[FolderSlotKey(L"dockItems.folderStackPos", fi)] = WidgetPlacementToStr(g_settings.folderStackPos[fi]);
            g_cfg[FolderSlotKey(L"dockItems.folderStackSlot", fi)] = std::to_wstring(g_settings.folderStackSlot[fi]);
            g_cfg[FolderSlotKey(L"dockItems.folderStackOrder", fi)] = std::to_wstring(g_settings.folderStackOrder[fi]);
        }
        for (size_t wi = 0; wi < kMaxLiveWidgets; ++wi) {
            std::wstring pfx = L"dockItems.widget" + std::to_wstring(wi + 1);
            auto const& wc = g_settings.liveWidgets[wi];
            g_cfg[pfx + L".pos"] = WidgetPlacementToStr(wc.placement);
            g_cfg[pfx + L".slot"] = std::to_wstring(wc.customSlot);
            g_cfg[pfx + L".order"] = std::to_wstring(wc.order);
        }
        g_cfg[L"dockItems.startPos"] = WidgetPlacementToStr(g_settings.startPos);
        g_cfg[L"dockItems.startSlot"] = std::to_wstring(g_settings.startSlot);
        g_cfg[L"dockItems.startOrder"] = std::to_wstring(g_settings.startOrder);
        g_cfg[L"dockItems.trashPos"] = WidgetPlacementToStr(g_settings.trashPos);
        g_cfg[L"dockItems.trashSlot"] = std::to_wstring(g_settings.trashSlot);
        g_cfg[L"dockItems.trashOrder"] = std::to_wstring(g_settings.trashOrder);
        SaveConfigToFile(ConfigFilePath(), g_cfg);
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(ConfigFilePath().c_str(), GetFileExInfoStandard, &fad)) {
        uint64_t stamp = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                         fad.ftLastWriteTime.dwLowDateTime;
        g_lastConfigWriteTime.store(stamp);
    }
}

void SyncExtraPositionsToAllPlates() {
    if (!g_plates) return;
    for (auto& pl : *g_plates) {
        for (auto& fs : pl.folderStacks) {
            if (fs.slotIndex < g_settings.FolderStackCount()) {
                fs.placement = g_settings.folderStackPos[fs.slotIndex];
                fs.customSlot = g_settings.folderStackSlot[fs.slotIndex];
                fs.order = g_settings.folderStackOrder[fs.slotIndex];
                fs.isLeftPlaced = (fs.placement == WidgetPlacement::Left);
                fs.isRightPlaced = (fs.placement == WidgetPlacement::Right);
            }
        }
        for (auto& lw : pl.liveWidgets) {
            if (lw.cfgSlot < kMaxLiveWidgets) {
                auto const& wc = g_settings.liveWidgets[lw.cfgSlot];
                lw.placement = wc.placement;
                lw.customSlot = wc.customSlot;
                lw.order = wc.order;
                lw.isLeftPlaced = (wc.placement == WidgetPlacement::Left);
                lw.isRightPlaced = (wc.placement == WidgetPlacement::Right);
            }
        }
        if (pl.startTile) {
            pl.startPlacement = g_settings.startPos;
            pl.startCustomSlot = g_settings.startSlot;
            pl.startOrder = g_settings.startOrder;
            pl.startIsLeft = (pl.startPlacement == WidgetPlacement::Left);
            pl.startIsRight = (pl.startPlacement == WidgetPlacement::Right);
        }
        if (pl.trash) {
            pl.trashPlacement = g_settings.allowMoveStartTrash ? g_settings.trashPos : WidgetPlacement::Right;
            pl.trashCustomSlot = g_settings.trashSlot;
            pl.trashOrder = g_settings.allowMoveStartTrash ? g_settings.trashOrder : 900;
            pl.trashIsLeft = (pl.trashPlacement == WidgetPlacement::Left);
            pl.trashIsRight = (pl.trashPlacement == WidgetPlacement::Right);
        }
    }
}

void SnapshotExtraDragLayout(Plate& plate) {
    g_extraDrag.stationary.clear();
    g_extraDrag.targetBucket.clear();
    g_extraDrag.hasValidTarget = false;
    g_extraDrag.slotW = g_size.stackSlot;
    g_extraDrag.origWasRight = false;
    g_extraDrag.hasRightDivider = false;
    g_extraDrag.origRightDivX = 0.0f;
    g_extraDrag.leadDivPreviewShift = 0.0f;

    auto row = plate.row.get();
    if (!row) return;
    auto icons = GetIcons(row);
    if (icons.empty()) return;

    std::vector<size_t> appOrder(icons.size());
    std::iota(appOrder.begin(), appOrder.end(), 0);
    std::sort(appOrder.begin(), appOrder.end(),
              [&](size_t a, size_t b) { return icons[a].slotLeft < icons[b].slotLeft; });

    float draggedCenterX = g_extraDrag.curPanelX;
    for (size_t idx : appOrder) {
        DragSnapItem si{};
        si.origCenterX = plate.originX + icons[idx].left + icons[idx].width * 0.5f;
        si.isApp = true;
        si.appEl = winrt::make_weak(icons[idx].element);
        g_extraDrag.stationary.push_back(std::move(si));
    }
    int fIdx = 0;
    for (auto const& fs : plate.folderStacks) {
        bool isSelf = g_extraDrag.kind == ExtraDragKind::Folder && fs.slotIndex == g_extraDrag.cfgSlot;
        if (isSelf) {
            draggedCenterX = plate.originX + fs.center;
            g_extraDrag.origWasRight = fs.isRightPlaced;
        } else if (fs.slotIndex < g_settings.FolderStackCount() && fs.root &&
                   fs.root.Visibility() == Visibility::Visible) {
            DragSnapItem si{};
            si.origCenterX = plate.originX + fs.center;
            si.kind = ExtraDragKind::Folder;
            si.isRight = fs.isRightPlaced;
            si.plateIdx = fIdx;
            si.cfgSlot = fs.slotIndex;
            g_extraDrag.stationary.push_back(std::move(si));
        }
        fIdx++;
    }
    int wIdx = 0;
    for (auto const& lw : plate.liveWidgets) {
        bool isSelf = g_extraDrag.kind == ExtraDragKind::Widget && lw.cfgSlot == g_extraDrag.cfgSlot;
        if (isSelf) {
            draggedCenterX = plate.originX + lw.center;
            g_extraDrag.origWasRight = lw.isRightPlaced;
        } else if (lw.cfgSlot < kMaxLiveWidgets && lw.root &&
                   lw.root.Visibility() == Visibility::Visible) {
            DragSnapItem si{};
            si.origCenterX = plate.originX + lw.center;
            si.kind = ExtraDragKind::Widget;
            si.isRight = lw.isRightPlaced;
            si.plateIdx = wIdx;
            si.cfgSlot = lw.cfgSlot;
            g_extraDrag.stationary.push_back(std::move(si));
        }
        wIdx++;
    }
    if (plate.startTile && plate.startTile.Visibility() == Visibility::Visible) {
        bool isSelf = g_extraDrag.kind == ExtraDragKind::Start;
        if (isSelf) {
            draggedCenterX = plate.originX + plate.startCenter;
            g_extraDrag.origWasRight = plate.startIsRight;
        } else {
            DragSnapItem si{};
            si.origCenterX = plate.originX + plate.startCenter;
            si.kind = ExtraDragKind::Start;
            si.isRight = plate.startIsRight;
            si.plateIdx = 0;
            si.cfgSlot = 0;
            g_extraDrag.stationary.push_back(std::move(si));
        }
    }
    if (plate.trash && plate.trash.Visibility() == Visibility::Visible) {
        bool isSelf = g_extraDrag.kind == ExtraDragKind::Trash;
        if (isSelf) {
            draggedCenterX = plate.originX + plate.trashCenter;
            g_extraDrag.origWasRight = plate.trashIsRight;
        } else if (g_settings.allowMoveStartTrash) {
            DragSnapItem si{};
            si.origCenterX = plate.originX + plate.trashCenter;
            si.kind = ExtraDragKind::Trash;
            si.isRight = plate.trashIsRight;
            si.plateIdx = 0;
            si.cfgSlot = 0;
            g_extraDrag.stationary.push_back(std::move(si));
        }
    }
    std::sort(g_extraDrag.stationary.begin(), g_extraDrag.stationary.end(),
              [](DragSnapItem const& a, DragSnapItem const& b) {
                  return a.origCenterX < b.origCenterX;
              });

    size_t origPos = 0;
    for (auto const& st : g_extraDrag.stationary) {
        if (draggedCenterX > st.origCenterX) origPos++;
        else break;
    }
    g_extraDrag.origInsertPos = origPos;
    g_extraDrag.curInsertPos = origPos;

    g_extraDrag.hasRightDivider =
        g_settings.dividerBeforeTrash &&
        ((plate.divider && plate.divider.Visibility() == Visibility::Visible) ||
         (plate.trash && plate.trash.Visibility() == Visibility::Visible));
    if (g_extraDrag.hasRightDivider) {
        if (plate.divider && plate.divider.Visibility() == Visibility::Visible) {
            g_extraDrag.origRightDivX = (float)plate.divider.Margin().Left + kDividerWidth * 0.5f;
        } else {
            auto const& lastIc = icons[appOrder.back()];
            float lastRight = plate.originX + lastIc.left + lastIc.width + g_size.buttonMargin;
            float trashLeft = plate.originX + plate.trashCenter - g_size.trashSlot * 0.5f;
            g_extraDrag.origRightDivX = (lastRight + trashLeft) * 0.5f;
        }
    }

    // Clamp bounds: allow dragging smoothly from the far left all the way past the right divider
    // up to Recycle Bin's center so Left -> Right cross-divider drops ALWAYS succeed!
    float minX = plate.baseLeft + g_size.padX + g_size.icon * 0.45f;
    float maxX = plate.baseLeft + plate.baseWidth - g_size.padX - g_size.icon * 0.45f;
    if (!g_settings.allowMoveStartTrash && plate.trash && plate.trash.Visibility() == Visibility::Visible) {
        float trashCenterPanel = plate.originX + plate.trashCenter;
        float rightSafeMax = trashCenterPanel - g_size.icon * 0.15f;
        if (g_extraDrag.hasRightDivider) {
            rightSafeMax = std::max(rightSafeMax, g_extraDrag.origRightDivX + g_size.icon * 0.55f);
        }
        maxX = std::min(maxX, std::min(trashCenterPanel, rightSafeMax));
    }
    if (maxX < minX) maxX = minX;
    g_extraDrag.minDragX = minX;
    g_extraDrag.maxDragX = maxX;
}

void EvaluateExtraDragPreview(float dragX, bool forceEval = false) {
    auto const& st = g_extraDrag.stationary;
    if (st.empty()) return;

    ULONGLONG nowTick = GetTickCount64();
    if (!forceEval && g_extraDrag.hasSwitchedOnce && (nowTick - g_extraDrag.lastSwitchTick) < 55) {
        return;
    }

    size_t insertPos = 0;
    for (auto const& item : st) {
        if (dragX > item.origCenterX) insertPos++;
        else break;
    }

    int totalApps = 0, appsBefore = 0;
    for (size_t i = 0; i < st.size(); ++i) {
        if (st[i].isApp) {
            totalApps++;
            if (i < insertPos) appsBefore++;
        }
    }

    WidgetPlacement wantPlc = WidgetPlacement::Right;
    int wantSlot = std::max(1, totalApps);
    bool wantRight = false;

    if (appsBefore == 0) {
        wantPlc = WidgetPlacement::Left;
        wantSlot = 1;
        wantRight = false;
    } else if (appsBefore < totalApps) {
        wantPlc = WidgetPlacement::CustomSlot;
        wantSlot = appsBefore;
        wantRight = false;
    } else {
        if (g_extraDrag.hasRightDivider) {
            // Left of origRightDivX -> CustomSlot(N) (directly left of divider)
            // Right of origRightDivX -> Right (directly right of divider, left of Recycle Bin)
            if (dragX < g_extraDrag.origRightDivX) {
                wantPlc = WidgetPlacement::CustomSlot;
                wantSlot = std::max(1, totalApps);
                wantRight = false;
            } else {
                wantPlc = WidgetPlacement::Right;
                wantSlot = std::max(1, totalApps);
                wantRight = true;
            }
        } else {
            wantPlc = WidgetPlacement::Right;
            wantSlot = std::max(1, totalApps);
            wantRight = true;
        }
    }

    bool changed = !g_extraDrag.hasValidTarget ||
                   insertPos != g_extraDrag.curInsertPos ||
                   wantPlc != g_extraDrag.targetPlc ||
                   wantSlot != g_extraDrag.targetSlot ||
                   wantRight != g_extraDrag.targetIsRight;
    if (!changed) return;

    if (!forceEval && g_extraDrag.hasSwitchedOnce &&
        std::fabs(dragX - g_extraDrag.lastSwitchPanelX) < 10.0f) {
        return;
    }

    std::vector<DragBucketEntry> bucket;
    auto sameBucket = [&](DragSnapItem const& it) -> bool {
        if (it.isApp) return false;
        if (appsBefore >= totalApps) return it.isRight == wantRight;
        return true;
    };
    size_t bStart = insertPos;
    while (bStart > 0 && sameBucket(st[bStart - 1])) bStart--;
    size_t bEnd = insertPos;
    while (bEnd < st.size() && sameBucket(st[bEnd])) bEnd++;
    for (size_t i = bStart; i < insertPos; ++i) {
        bucket.push_back({st[i].kind, st[i].cfgSlot});
    }
    bucket.push_back({g_extraDrag.kind, g_extraDrag.cfgSlot});
    for (size_t i = insertPos; i < bEnd; ++i) {
        bucket.push_back({st[i].kind, st[i].cfgSlot});
    }

    g_extraDrag.curInsertPos = insertPos;
    g_extraDrag.targetPlc = wantPlc;
    g_extraDrag.targetSlot = wantSlot;
    g_extraDrag.targetIsRight = wantRight;
    g_extraDrag.targetBucket = std::move(bucket);
    g_extraDrag.hasValidTarget = true;
    g_extraDrag.lastSwitchPanelX = dragX;
    g_extraDrag.lastSwitchTick = nowTick;
    if (!forceEval) g_extraDrag.hasSwitchedOnce = true;
}

float ExtraDragPreviewShiftForStationary(size_t snapIdx) {
    if ((!g_extraDrag.active && !g_extraDrag.holdingPostDrop) || !g_extraDrag.hasValidTarget) return 0.0f;
    size_t origPos = g_extraDrag.origInsertPos;
    size_t curPos = g_extraDrag.curInsertPos;
    if (origPos < curPos) {
        if (snapIdx >= origPos && snapIdx < curPos) return -g_extraDrag.slotW;
    } else if (curPos < origPos) {
        if (snapIdx >= curPos && snapIdx < origPos) return +g_extraDrag.slotW;
    }
    return 0.0f;
}

float ExtraDragTargetLeadDividerShift() {
    if ((!g_extraDrag.active && !g_extraDrag.holdingPostDrop) || !g_extraDrag.hasValidTarget ||
        !g_extraDrag.hasRightDivider) {
        return 0.0f;
    }
    if (!g_extraDrag.origWasRight && g_extraDrag.targetIsRight) return -g_extraDrag.slotW;
    if (g_extraDrag.origWasRight && !g_extraDrag.targetIsRight) return +g_extraDrag.slotW;
    return 0.0f;
}

void CommitPendingExtraDrag() {
    if (!g_pendingExtraCommit.pending || g_unloading) return;
    auto c = std::move(g_pendingExtraCommit);
    g_pendingExtraCommit = {};

    Wh_Log(L"ExtraDrag commit start: kind=%d slot=%zu plc=%d customSlot=%d bucket=%zu",
           (int)c.kind, c.cfgSlot, (int)c.placement, c.customSlot, c.bucket.size());

    auto applyKindPos = [&](ExtraDragKind k, size_t slot, int ord) {
        if (k == ExtraDragKind::Folder) {
            if (slot == kTrayAppsSlot || slot >= g_settings.FolderStackCount()) return;
            g_settings.folderStackPos[slot] = c.placement;
            g_settings.folderStackSlot[slot] = c.customSlot;
            if (ord >= 0) g_settings.folderStackOrder[slot] = ord;
        } else if (k == ExtraDragKind::Widget) {
            if (slot >= kMaxLiveWidgets) return;
            g_settings.liveWidgets[slot].placement = c.placement;
            g_settings.liveWidgets[slot].customSlot = c.customSlot;
            if (ord >= 0) g_settings.liveWidgets[slot].order = ord;
        } else if (k == ExtraDragKind::Start) {
            g_settings.startPos = c.placement;
            g_settings.startSlot = c.customSlot;
            if (ord >= 0) g_settings.startOrder = ord;
        } else if (k == ExtraDragKind::Trash) {
            g_settings.trashPos = c.placement;
            g_settings.trashSlot = c.customSlot;
            if (ord >= 0) g_settings.trashOrder = ord;
        }
    };
    applyKindPos(c.kind, c.cfgSlot, -1);
    for (size_t i = 0; i < c.bucket.size(); ++i) {
        applyKindPos(c.bucket[i].kind, c.bucket[i].cfgSlot, (int)i);
    }

    auto settleUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    if (g_plates) {
        for (auto& pl : *g_plates) {
            pl.snapUntil = settleUntil;
            pl.postDropUntil = settleUntil;
            pl.marginDeferCount = 0;
            if (pl.divider) Try([&] { SetTranslation(pl.divider, 0.0f); });
        }
    }
    SyncExtraPositionsToAllPlates();
    Wh_Log(L"ExtraDrag commit synced; persisting config");
    Try(PersistExtraPositionsToConfig, L"PersistExtraPositionsToConfig");
    Wh_Log(L"ExtraDrag commit persisted; marking plates dirty");
    MarkPlatesDirty();
    StartFrames();
}

HWND PlateWindow(Plate& p);
HWND TaskbarOnMonitor(HMONITOR monitor);

bool CursorToPlatePanel(Plate& plate, POINT curPt, float& outPanelX, float& outPanelY, float& outDpiScale) {
    outPanelX = 0.0f;
    outPanelY = 0.0f;
    outDpiScale = 1.0f;
    auto panel = plate.panel.get();
    auto root = panel ? panel.XamlRoot() : nullptr;
    auto content = root ? root.Content() : nullptr;
    if (!panel || !root || !content) return false;
    HWND tb = PlateWindow(plate);
    if (!tb) tb = TaskbarOnMonitor(MonitorFromPoint(curPt, MONITOR_DEFAULTTONEAREST));
    RECT tbRect{};
    if (!tb || !GetWindowRect(tb, &tbRect)) return false;
    float k = (float)root.RasterizationScale();
    if (k <= 0.1f) k = 1.0f;
    outDpiScale = k;
    wf::Point orig{0.0f, 0.0f};
    Try([&] { orig = panel.TransformToVisual(content).TransformPoint({0.0f, 0.0f}); });
    outPanelX = (curPt.x - tbRect.left) / k - orig.X;
    outPanelY = (curPt.y - tbRect.top) / k - orig.Y;
    return true;
}

void RestoreAfterExtraDrag(Plate* plate, bool syncCursor) {
    if (plate) {
        if (plate->divider) Try([&] { SetTranslation(plate->divider, 0.0f); });
        for (auto& fs : plate->folderStacks) {
            if (fs.root) Try([&] { wuxh::ElementCompositionPreview::GetElementVisual(fs.root).Opacity(1.0f); });
        }
        for (auto& lw : plate->liveWidgets) {
            if (lw.root) Try([&] { wuxh::ElementCompositionPreview::GetElementVisual(lw.root).Opacity(1.0f); });
        }
        if (plate->trash) Try([&] { wuxh::ElementCompositionPreview::GetElementVisual(plate->trash).Opacity(1.0f); });
        if (plate->startTile) Try([&] { wuxh::ElementCompositionPreview::GetElementVisual(plate->startTile).Opacity(1.0f); });
    }
    if (g_buttons) {
        for (auto& b : *g_buttons) {
            if (auto el = b.element.get()) Try([&] { ReapplyButton(el); });
        }
    }
    if (syncCursor && plate) {
        POINT curPt{};
        float px = 0.0f, py = 0.0f, dpi = 1.0f;
        if (GetCursorPos(&curPt) && CursorToPlatePanel(*plate, curPt, px, py, dpi)) {
            g_pointerPanelX = px;
            g_pointerPanelY = py;
            g_pointerX = px - plate->originX;
            float minX = std::min(plate->left, plate->baseLeft);
            float maxX = std::max(plate->left + plate->width, plate->baseLeft + plate->baseWidth);
            bool inSpan = plate->baseWidth > 0 && px >= minX && px <= maxX && py >= plate->top;
            g_pointerOver = inSpan;
        }
    }
}

void FinishExtraDragHold(Plate& plate) {
    if (!g_extraDrag.holdingPostDrop) return;
    auto heldRow = g_extraDrag.row.get();
    if (heldRow && plate.row.get() != heldRow) return;
    g_extraDrag.holdingPostDrop = false;
    g_extraDrag.hasValidTarget = false;
    g_extraDrag.stationary.clear();
    g_extraDrag.targetBucket.clear();
    g_extraDrag.leadDivPreviewShift = 0.0f;
    g_extraDrag.row = nullptr;
    g_extraDrag.panel = nullptr;
    g_extraDrag.tileRoot = nullptr;
    if (auto rw = plate.row.get()) {
        // Reset residual preview shifts on every item cleanly after MeasurePlate placed final margins
        for (auto& item : g_row) {
            item.shift = 0.0f;
            item.liftY = 0.0f;
        }
        int fsIdx = 0;
        for (auto& fs : plate.folderStacks) {
            if (fs.root) SetFolderStackScale(plate, fsIdx, 1.0f, 0.0f, 0.0f, 0.0f);
            fsIdx++;
        }
        int lwIdx = 0;
        for (auto& lw : plate.liveWidgets) {
            if (lw.root) SetLiveWidgetScale(plate, lwIdx, 1.0f, 0.0f, 0.0f, 0.0f);
            lwIdx++;
        }
        if (plate.trash) SetTrashScale(plate, 1.0f, 0.0f, 0.0f, 0.0f);
        if (plate.startTile) SetStartTileScale(plate, 1.0f, 0.0f, 0.0f, 0.0f);
        BuildRow(rw);
    }
    RestoreAfterExtraDrag(&plate, true);
    StartFrames();
}

void CompleteExtraDrag(bool commit) {
    bool wasActive = g_extraDrag.active;
    bool hasValid = g_extraDrag.hasValidTarget;
    ExtraDragKind dragKind = g_extraDrag.kind;
    size_t cfgSlot = g_extraDrag.cfgSlot;
    WidgetPlacement finalPlc = g_extraDrag.targetPlc;
    int finalSlot = g_extraDrag.targetSlot;
    auto finalBucket = g_extraDrag.targetBucket;
    float releaseX = g_extraDrag.curPanelX;
    auto rowWeak = g_extraDrag.row;

    g_extraDrag.tracking = false;
    g_extraDrag.active = false;

    if (!wasActive) {
        g_extraDrag.holdingPostDrop = false;
        g_extraDrag.hasValidTarget = false;
        g_extraDrag.stationary.clear();
        g_extraDrag.targetBucket.clear();
        g_extraDrag.leadDivPreviewShift = 0.0f;
        g_extraDrag.row = nullptr;
        g_extraDrag.panel = nullptr;
        g_extraDrag.tileRoot = nullptr;
        return;
    }

    g_extraDrag.suppressTapUntil = GetTickCount64() + 340;
    if (commit && hasValid) {
        // Hold preview transforms smoothly in place until MeasurePlate places the committed slot!
        g_extraDrag.holdingPostDrop = true;
        g_extraDrag.holdUntilTick = GetTickCount64() + 380;
        g_pendingExtraCommit.pending = true;
        g_pendingExtraCommit.kind = dragKind;
        g_pendingExtraCommit.cfgSlot = cfgSlot;
        g_pendingExtraCommit.placement = finalPlc;
        g_pendingExtraCommit.customSlot = finalSlot;
        g_pendingExtraCommit.bucket = std::move(finalBucket);
        g_pendingExtraCommit.releasePanelX = releaseX;
        g_pendingExtraCommit.row = rowWeak;
        Wh_Log(L"ExtraDrag finish enqueue: kind=%d slot=%zu plc=%d customSlot=%d",
               (int)dragKind, cfgSlot, (int)finalPlc, finalSlot);
        bool queued = false;
        Try([&] {
            if (auto dq = winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
                queued = dq.TryEnqueue([pending = TrackPendingCallback()] {
                    if (!g_unloading) Try(CommitPendingExtraDrag, L"Commit dock drag");
                });
            }
        });
        if (!queued) {
            if (HWND mw = EnsureModWindow()) {
                PostMessageW(mw, kCommitExtraDragMessage, 0, 0);
            } else {
                CommitPendingExtraDrag();
            }
        }
    } else {
        g_extraDrag.holdingPostDrop = false;
        g_extraDrag.hasValidTarget = false;
        g_extraDrag.stationary.clear();
        g_extraDrag.targetBucket.clear();
        g_extraDrag.leadDivPreviewShift = 0.0f;
        g_extraDrag.row = nullptr;
        g_extraDrag.panel = nullptr;
        g_extraDrag.tileRoot = nullptr;
        if (auto rw = rowWeak.get()) {
            if (Plate* pl = GetRowPlate(rw)) RestoreAfterExtraDrag(pl, true);
        }
    }
    StartFrames();
}

void BeginExtraPointerPress(wux::FrameworkElement const& tileRoot, wuxc::Panel const& panel,
                            wux::UIElement const& row, ExtraDragKind kind, size_t cfgSlot,
                            wuxi::PointerRoutedEventArgs const& e) {
    if (g_unloading || g_dragging) return;
    if (kind == ExtraDragKind::Folder && (cfgSlot == kTrayAppsSlot || cfgSlot >= g_settings.FolderStackCount())) return;
    if (kind == ExtraDragKind::Widget && cfgSlot >= kMaxLiveWidgets) return;
    auto pt = e.GetCurrentPoint(panel);
    auto props = pt.Properties();
    if (props.IsRightButtonPressed() || props.IsMiddleButtonPressed()) return;
    if (g_extraDrag.tracking || g_extraDrag.active || g_extraDrag.holdingPostDrop) {
        CancelExtraDragIfActive(false);
    }

    // Grab offset in tile's OWN unscaled local coordinates (unaffected by dock magnification!)
    float localGrabOffset = 0.0f;
    Try([&] {
        float w = (float)tileRoot.ActualWidth();
        if (w <= 0.0f) w = FolderStackWidth();
        float localX = e.GetCurrentPoint(tileRoot).Position().X;
        float maxOff = g_size.icon * 0.42f;
        localGrabOffset = std::clamp(w * 0.5f - localX, -maxOff, maxOff);
    });

    POINT screenPt{};
    GetCursorPos(&screenPt);
    g_extraDrag.tracking = true;
    g_extraDrag.active = false;
    g_extraDrag.holdingPostDrop = false;
    g_extraDrag.kind = kind;
    g_extraDrag.cfgSlot = cfgSlot;
    g_extraDrag.row = winrt::make_weak(row);
    g_extraDrag.panel = winrt::make_weak(panel);
    g_extraDrag.tileRoot = winrt::make_weak(tileRoot);
    g_extraDrag.pressScreenPt = screenPt;
    g_extraDrag.pressPanelX = pt.Position().X;
    g_extraDrag.pressPanelY = pt.Position().Y;
    g_extraDrag.grabOffsetX = localGrabOffset;
    g_extraDrag.curPanelX = pt.Position().X + localGrabOffset;
    g_extraDrag.lastSwitchPanelX = g_extraDrag.curPanelX;
    g_extraDrag.hasSwitchedOnce = false;
    g_extraDrag.hasValidTarget = false;
    g_extraDrag.lastSwitchTick = 0;

    // ZERO XAML CapturePointer! Win32 GetCursorPos + GetAsyncKeyState drives drag smoothly inside OnFrame.
    StartFrames();
}

void StepExtraDrag() {
    if (g_extraDrag.holdingPostDrop) {
        if (GetTickCount64() >= g_extraDrag.holdUntilTick) {
            if (auto rw = g_extraDrag.row.get()) {
                if (Plate* pl = GetRowPlate(rw)) FinishExtraDragHold(*pl);
                else g_extraDrag.holdingPostDrop = false;
            } else {
                g_extraDrag.holdingPostDrop = false;
            }
        }
        return;
    }
    if (!g_extraDrag.tracking && !g_extraDrag.active) return;

    auto row = g_extraDrag.row.get();
    Plate* plate = row ? GetRowPlate(row) : nullptr;
    if (!plate || g_unloading) {
        CancelExtraDragIfActive(false);
        return;
    }

    int primary = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    bool btnDown = (GetAsyncKeyState(primary) & 0x8000) != 0;
    bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;

    POINT curPt{};
    if (!GetCursorPos(&curPt)) {
        CompleteExtraDrag(false);
        return;
    }
    float panelX = g_extraDrag.pressPanelX, panelY = g_extraDrag.pressPanelY, dpi = 1.0f;
    bool havePanelPt = CursorToPlatePanel(*plate, curPt, panelX, panelY, dpi);

    if (!g_extraDrag.active) {
        if (!btnDown || escDown) {
            // Simple click without crossing drag threshold: release tracking cleanly so Tapped runs.
            CompleteExtraDrag(false);
            return;
        }
        float movePx = std::hypot((float)(curPt.x - g_extraDrag.pressScreenPt.x),
                                  (float)(curPt.y - g_extraDrag.pressScreenPt.y));
        if (movePx < 7.0f * dpi) return;

        // Crossed drag threshold: enter native flat dimmed drag mode!
        g_extraDrag.active = true;
        if (g_rowParent.get() != row) BuildRow(row);
        SuppressLabel();
        HideDots();
        if (g_extraDrag.kind == ExtraDragKind::Folder) {
            for (auto& fs : plate->folderStacks) {
                if (fs.slotIndex == g_extraDrag.cfgSlot) { fs.press.Cancel(); break; }
            }
        } else if (g_extraDrag.kind == ExtraDragKind::Widget) {
            for (auto& lw : plate->liveWidgets) {
                if (lw.cfgSlot == g_extraDrag.cfgSlot) { lw.press.Cancel(); break; }
            }
        } else if (g_extraDrag.kind == ExtraDragKind::Trash) {
            plate->trashPress.Cancel();
        } else if (g_extraDrag.kind == ExtraDragKind::Start) {
            plate->startPress.Cancel();
        }
        SnapshotExtraDragLayout(*plate);
        if (havePanelPt) {
            float initX = std::clamp(panelX + g_extraDrag.grabOffsetX,
                                     g_extraDrag.minDragX, g_extraDrag.maxDragX);
            g_extraDrag.curPanelX = initX;
            EvaluateExtraDragPreview(initX, true);
        }
    }

    if (havePanelPt) {
        // Keep dock pointer synced to the live cursor so magnification never jumps to the old grab spot!
        g_pointerPanelX = panelX;
        g_pointerPanelY = panelY;
        g_pointerX = panelX - plate->originX;
        float targetX = std::clamp(panelX + g_extraDrag.grabOffsetX,
                                   g_extraDrag.minDragX, g_extraDrag.maxDragX);
        g_extraDrag.curPanelX = targetX;
        if (btnDown && !escDown) EvaluateExtraDragPreview(targetX, false);
    }

    if (escDown) {
        CompleteExtraDrag(false);
    } else if (!btnDown) {
        CompleteExtraDrag(true);
    }
}

void CancelExtraDragIfActive(bool commit) {
    if (!g_extraDrag.tracking && !g_extraDrag.active && !g_extraDrag.holdingPostDrop) return;
    if (g_extraDrag.holdingPostDrop) {
        if (auto rw = g_extraDrag.row.get()) {
            if (Plate* pl = GetRowPlate(rw)) FinishExtraDragHold(*pl);
        }
        g_extraDrag.holdingPostDrop = false;
    }
    if (g_extraDrag.tracking || g_extraDrag.active) {
        CompleteExtraDrag(commit);
    }
}

void NoteIconsMoving();
void ApplyTrayLooks();

// Pool dividers in `vec` so MeasurePlate never removes XAML children from panel.Children()
// mid-layout (avoids XAML LayoutCycle FailFast when dragging across sections). Unused entries
// are collapsed and cleared in place; RemovePlates cleans up the entire pool on teardown.
void MatchDividerVector(std::vector<Divider>& vec, Plate& p, wuxc::Panel const& panel,
                        wux::UIElement const& row, size_t count) {
    while (vec.size() < count) {
        auto element = AddDivider(panel, row);
        if (!element) return;
        element.Background(wuxm::SolidColorBrush(p.dividerColor));
        vec.push_back({element});
    }
    for (size_t i = count; i < vec.size(); ++i) {
        auto& d = vec[i];
        d.after = nullptr;
        d.afterWidgetIdx = -1;
        d.afterFolderIdx = -1;
        d.isLeftSection = false;
        d.isRightSection = false;
        if (d.element) {
            if (d.element.Visibility() != Visibility::Collapsed) {
                d.element.Visibility(Visibility::Collapsed);
            }
            if (d.shift != 0.0f) {
                d.shift = 0.0f;
                SetTranslation(d.element, 0.0f);
            }
        }
    }
}

void MatchDividerCount(Plate& p, wuxc::Panel const& panel, wux::UIElement const& row,
                       size_t count) {
    MatchDividerVector(p.dividers, p, panel, row, count);
}

bool DockFullyHidden();
extern bool g_movingExplorer;

bool FindButtonIconSource(wux::FrameworkElement const& button, wuxm::ImageSource& outSource,
                          float& outScale) {
    for (auto& s : g_iconSwaps) {
        if (s.button.get() != button) continue;
        if (s.shown) {
            outSource = s.shown;
            outScale = (s.shown == s.stock) ? 1.0f
                       : s.look == IconLook::Finder ? g_settings.customFinder.scale
                       : s.look == IconLook::Pack ? g_settings.iconPackScale
                                                  : kMacIconScale;
            return true;
        }
        if (s.stock) {
            outSource = s.stock;
            outScale = 1.0f;
            return true;
        }
    }
    wuxm::ImageSource found{nullptr};
    ForEachDescendant(button, 6, [&](wux::FrameworkElement const& el) {
        if (found) return false;
        auto name = el.Name();
        if (name == L"Icon" || name == L"DefaultIcon") {
            if (auto img = el.try_as<wuxc::Image>(); img && img.Source()) {
                found = img.Source();
                return false;
            }
        }
        return true;
    });
    if (found) {
        outSource = found;
        outScale = 1.0f;
        return true;
    }
    return false;
}

void SpawnClosingIcon(Plate& p, wuxc::Panel const& panel, wux::UIElement const& row,
                      LastIcon const& last) {
    if (!last.source || p.closingIcons.size() >= 6) return;
    wuxc::Grid host;
    PlaceInPanel(panel, host);
    host.Width(g_size.icon);
    host.Height(g_size.icon);
    host.IsHitTestVisible(false);
    host.UseLayoutRounding(false);
    host.Margin({last.centerX - g_size.icon / 2, last.centerY - g_size.icon / 2, 0, 0});

    wuxc::Image image;
    image.Source(last.source);
    image.Stretch(wuxm::Stretch::Uniform);
    image.Width(g_size.icon);
    image.Height(g_size.icon);
    image.IsHitTestVisible(false);
    if (std::fabs(last.imageScale - 1.0f) > 0.001f) {
        wuxm::ScaleTransform st;
        st.ScaleX(last.imageScale);
        st.ScaleY(last.imageScale);
        image.RenderTransformOrigin({0.5, 0.5});
        image.RenderTransform(st);
    }
    host.Children().Append(image);

    // Insert behind the live icons row (above the glass plate) so neighboring
    // icons gliding inward never collide visually with the shrinking icon.
    if (!InsertBesideRow(panel, row, host, false)) return;
    host.Visibility(Visibility::Visible);
    p.closingIcons.push_back({host, std::chrono::steady_clock::now()});
    StartFrames();
}

// Re-measures the plate around the icons, as if nothing were magnified.
void MeasurePlate(Plate& p) {
    auto row = p.row.get();
    auto panel = p.panel.get();
    if (!row || !panel || !p.surface.root) return;
    if (g_extraDrag.active && g_extraDrag.row.get() == row) return;
    if (!p.frame.get()) {
        if (auto frame = FindTaskbarFrame(row.as<wux::FrameworkElement>())) {
            p.frame = winrt::make_weak(frame);
        }
    }

    auto icons = GetIcons(row);
    size_t prevCount = p.iconCount;
    bool countChanged = icons.size() != prevCount;
    if (countChanged) {
        if (prevCount) {
            NoteIconsMoving();  // an app opened or closed
            p.snapUntil = {};   // allow smooth open/close glide immediately
        }
        p.iconCount = icons.size();
    }
    if (icons.empty()) {
        for (auto& el : PlateParts(p)) {
            if (el) el.Visibility(Visibility::Collapsed);
        }
        HideStrayDots(panel, icons);
        p.lastIcons.clear();
        return;
    }

    // Detect unpinned app icons that just left the dock and spawn a smooth
    // shrink-and-fade ghost in their spot (skipped during drag/reorder/rebuild).
    if (!g_dragging && !g_extraDrag.active && !g_extraDrag.holdingPostDrop && !g_movingExplorer && !g_unloading && !DockFullyHidden() &&
        !p.lastIcons.empty()) {
        std::vector<LastIcon const*> departed;
        for (auto const& prev : p.lastIcons) {
            auto prevBtn = prev.button.get();
            bool stillPresent =
                prevBtn && std::any_of(icons.begin(), icons.end(), [&](Icon const& cur) {
                    return cur.element == prevBtn;
                });
            if (!stillPresent) departed.push_back(&prev);
        }
        if (!departed.empty() && departed.size() <= 3) {
            for (auto const* gone : departed) {
                Try([&] { SpawnClosingIcon(p, panel, row, *gone); }, L"Closing icon");
            }
        }
    }

    constexpr float kMax = std::numeric_limits<float>::max();
    float minLeft = kMax, maxRight = -kMax, minTop = kMax, maxBottom = -kMax, widths = 0;
    for (auto& icon : icons) {
        minLeft = std::min(minLeft, icon.left);
        maxRight = std::max(maxRight, icon.left + icon.width);
        minTop = std::min(minTop, icon.top);
        maxBottom = std::max(maxBottom, icon.top + icon.height);
        widths += icon.width;
    }

    // Hybrid / Auto-Shrink full-dock handling: compute deterministic unshrunk width
    // from icon count + base size so there is zero oscillation or stale-rect drift.
    extern bool TrayShown();
    extern int WidestTray();
    extern float TrayPlateLeft();
    float screenW = (float)panel.ActualWidth();
    if (auto xr = panel.XamlRoot(); xr && xr.Size().Width > 0) {
        screenW = (float)xr.Size().Width;
    }
    float trayReserveL = 0.0f, trayReserveR = 0.0f;
    if (TrayShown() && screenW > 300.0f) {
        float dpiScale = 1.0f;
        if (auto xr = panel.XamlRoot()) dpiScale = (float)xr.RasterizationScale();
        float trayDips = (WidestTray() > 0 ? (float)WidestTray() / std::max(0.5f, dpiScale) : 180.0f) +
                         TrayPlateLeft() + 24.0f;
        if (g_settings.trayAnchor == TrayAnchor::BottomLeft) trayReserveL = trayDips;
        else if (g_settings.trayAnchor == TrayAnchor::BottomRight) trayReserveR = trayDips;
    }
    bool inPostDrop = (p.postDropUntil != std::chrono::steady_clock::time_point{} &&
                       std::chrono::steady_clock::now() <= p.postDropUntil);
    if (!g_dragging && !g_extraDrag.active && !inPostDrop && !g_pendingExtraCommit.pending &&
        !g_unloading && screenW > 300.0f) {
        static bool s_adjustingFullDock = false;
        if (!s_adjustingFullDock) {
            float edgeMargin = 14.0f;
            float maxDockW = std::max(240.0f, screenW - edgeMargin * 2.0f - trayReserveL - trayReserveR);
            float baseIcon = std::round(kDefaultIconSize * std::exp2((g_settings.size - 60) / 50.0f));
            float baseK = baseIcon / kDefaultIconSize;
            float baseGap = std::round(g_settings.spacing * baseK);
            float basePadX = std::round(g_settings.paddingH * baseK);
            float baseDivSpace = 2.0f * kDividerGapScale * baseGap + kDividerWidth;
            size_t divCount = (p.divider && p.divider.Visibility() == Visibility::Visible) ? 1 : 0;
            for (auto const& dv : p.dividers) {
                if (dv.element && dv.element.Visibility() == Visibility::Visible) divCount++;
            }
            float unshrunkW = (float)(icons.size() + p.folderStacks.size() + p.liveWidgets.size() +
                                      (p.startTile ? 1 : 0) + (p.trash ? 1 : 0)) * (baseIcon + baseGap) - baseGap +
                              2.0f * basePadX + (float)divCount * baseDivSpace;
            float wantScale = 1.0f;
            if (g_settings.fullDockBehavior != FullDockBehavior::Overflow && unshrunkW > maxDockW) {
                float minScale = (g_settings.fullDockBehavior == FullDockBehavior::Shrink)
                                     ? std::min(1.0f, std::max(0.45f, 24.0f / std::max(1.0f, baseIcon)))
                                     : std::min(1.0f, std::max(0.70f, 32.0f / std::max(1.0f, baseIcon)));
                wantScale = std::clamp(maxDockW / std::max(1.0f, unshrunkW), minScale, 1.0f);
            }
            float shrinkHyst = (g_fullDockScale >= 0.995f && wantScale >= 0.94f) ? 0.048f : 0.032f;
            if (std::fabs(wantScale - g_fullDockScale) > shrinkHyst) {
                s_adjustingFullDock = true;
                g_fullDockScale = wantScale;
                ComputeSizes();
                void ProcessButton(wux::FrameworkElement const& button);
                for (auto& b : *g_buttons) {
                    if (auto btn = b.element.get()) Try([&] { ProcessButton(btn); });
                }
                p.snapUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(160);
                MarkPlatesDirty();
                s_adjustingFullDock = false;
                return;
            }
        }
    }

    auto layout = LayOutButtons(p, icons);
    if (layout.marginsChanged && p.baseWidth > 0 && p.marginDeferCount < 2) {
        // Wait one XAML layout tick so row.Margin & button margins take effect before placing
        // Trash, Dividers, Folders & Widgets — prevents any 1-frame left/right flash!
        p.marginDeferCount++;
        if (inPostDrop) {
            Wh_Log(L"MeasurePlate post-drop defer #%d (icons=%zu leftRoom=%.1f rightRoom=%.1f)",
                   p.marginDeferCount, icons.size(), layout.plan.leftRoom, layout.plan.rightRoom);
        }
        p.snapUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(160);
        return;
    }
    p.marginDeferCount = 0;
    auto const& plan = layout.plan;

    // Buttons are wider than their icons; the padding is from the icons.
    float empty = std::max(0.0f, (widths / icons.size() - g_size.icon) / 2);
    float pad = g_size.padX - empty;
    auto origin = row.TransformToVisual(panel).TransformPoint({0, 0});
    float measuredLeft = origin.X + minLeft - pad - plan.leftRoom;
    float measuredWidth = maxRight - minLeft + 2 * pad + plan.leftRoom + plan.rightRoom;
    float fullMeasuredWidth = measuredWidth;

    // Clamp horizontal offset strictly inside monitor safe bounds and apply it atomically
    // to `panel` via RenderTransform so all dock elements stay in one locked coordinate space!
    // Read `panel`'s unshifted origin from its PARENT + layout slot (NEVER subtracting p.appliedOffsetX from
    // panel.TransformToVisual, which can feedback-loop and shove the dock right when the mic tray icon appears!)
    float desiredOffsetX = 0.0f;
    if (screenW > 0.0f && fullMeasuredWidth > 0.0f) {
        float panelOriginInScreen = 0.0f;
        bool gotOrigin = false;
        if (auto xr = panel.XamlRoot(); xr && xr.Content()) {
            Try([&] {
                if (auto parObj = wuxm::VisualTreeHelper::GetParent(panel)) {
                    if (auto parEl = parObj.try_as<wux::UIElement>()) {
                        auto slot = wuxc::Primitives::LayoutInformation::GetLayoutSlot(panel);
                        auto pm = panel.Margin();
                        panelOriginInScreen =
                            parEl.TransformToVisual(xr.Content())
                                .TransformPoint({slot.X + (float)pm.Left, 0.0f})
                                .X;
                        gotOrigin = true;
                    }
                }
                if (!gotOrigin) {
                    float curTx = 0.0f;
                    if (auto tt = panel.RenderTransform().try_as<wuxm::TranslateTransform>()) {
                        curTx = (float)tt.X();
                    }
                    panelOriginInScreen =
                        panel.TransformToVisual(xr.Content()).TransformPoint({0, 0}).X - curTx;
                    gotOrigin = true;
                }
            });
        }
        if (gotOrigin) {
            float unshiftedScreenLeft = panelOriginInScreen + measuredLeft;
            float unshiftedCenter = unshiftedScreenLeft + fullMeasuredWidth * 0.5f;
            float safeLeft = 8.0f + trayReserveL;
            float safeRight = screenW - 8.0f - trayReserveR;
            float minOff = safeLeft - unshiftedScreenLeft;
            float maxOff = safeRight - (unshiftedScreenLeft + fullMeasuredWidth);
            float trueCenterOffset = (screenW * 0.5f + (float)g_settings.dockOffsetX) - unshiftedCenter;
            if (minOff <= maxOff) {
                desiredOffsetX = std::clamp(trueCenterOffset, minOff, maxOff);
            } else {
                desiredOffsetX = ((safeLeft + safeRight) * 0.5f) - unshiftedCenter;
            }
            float maxAbsShift = std::max(120.0f, screenW * 0.38f);
            desiredOffsetX = std::clamp(desiredOffsetX, -maxAbsShift, maxAbsShift);
        }
    }
    if (!inPostDrop &&
        (std::fabs(desiredOffsetX - p.appliedOffsetX) > 0.25f ||
         (desiredOffsetX != 0.0f && panel.RenderTransform() != p.panelOffsetTransform))) {
        Try([&] {
            Track(panel, wux::UIElement::RenderTransformProperty());
            if (!p.panelOffsetTransform) p.panelOffsetTransform = wuxm::TranslateTransform();
            p.panelOffsetTransform.X(desiredOffsetX);
            p.panelOffsetTransform.Y(0);
            panel.RenderTransform(p.panelOffsetTransform);
            p.appliedOffsetX = desiredOffsetX;
        });
    }

    // The taskbar centers icons in its full height; they move down onto the dock.
    float height = g_size.dockHeight;
    p.top = (float)panel.ActualHeight() - g_size.bottomGap - height;
    float centerY = p.top + g_size.padY + g_size.icon / 2;
    float offsetY = centerY - (origin.Y + (minTop + maxBottom) / 2);

    auto& root = p.surface.root;
    double current = root.Height();  // NaN when new
    bool heightChanged = std::isnan(current) || std::fabs(current - height) > 0.5;
    if (heightChanged) root.Height(height);
    if (heightChanged || root.Visibility() != Visibility::Visible) {
        p.left = p.width = -1;
    }
    root.Visibility(Visibility::Visible);

    auto iconOf = [&](wux::FrameworkElement const& el) -> Icon const& {
        for (auto& icon : icons) {
            if (icon.element == el) return icon;
        }
        return icons.back();
    };

    auto placeDividerAtX = [&](wuxc::Border const& divider, float rowX) {
        float divH = std::max(1.0f, g_size.dockHeight - 2 * DividerInset());
        if (divider.Height() != divH) divider.Height(divH);
        if (divider.MaxHeight() != divH) divider.MaxHeight(divH);
        divider.Margin({origin.X + rowX - kDividerWidth / 2, p.top + DividerInset(), 0, 0});
        divider.Visibility(Visibility::Visible);
    };

    bool anyWidgetNeedsLoad = false;
    auto placeLiveWidget = [&](int widgetIdx, float centerX, bool isLeft, bool isRight, bool firstRight) {
        auto* lw = LiveWidgetAt(p, widgetIdx);
        if (!lw || !lw->root) return;
        lw->isLeftPlaced = isLeft;
        lw->isRightPlaced = isRight;
        lw->isFirstRightItem = firstRight;
        float fSize = g_size.icon;
        float fW = FolderStackWidth();
        if (lw->root.Width() != fW) lw->root.Width(fW);
        if (lw->root.Height() != fSize) lw->root.Height(fSize);
        if (lw->pressHost) {
            if (lw->pressHost.Width() != fW) lw->pressHost.Width(fW);
            if (lw->pressHost.Height() != fSize) lw->pressHost.Height(fSize);
        }
        if (lw->image) {
            if (lw->image.Width() != fSize) lw->image.Width(fSize);
            if (lw->image.Height() != fSize) lw->image.Height(fSize);
        }
        lw->center = centerX;
        lw->root.Margin({origin.X + lw->center - fW / 2, centerY - fSize / 2, 0, 0});
        lw->root.Visibility(Visibility::Visible);
        if (!lw->loaded) anyWidgetNeedsLoad = true;
    };

    struct PlacedDiv {
        wux::FrameworkElement afterApp{nullptr};
        int afterWidgetIdx = -1;
        int afterFolderIdx = -1;
        bool afterTrash = false;
        bool afterStart = false;
        bool isLeft = false;
        bool isRight = false;
        float rowX = 0.0f;
    };
    std::vector<PlacedDiv> placedDivs;

    auto placeFolderStack = [&](int folderIdx, float centerX, bool isLeft, bool isRight, bool firstRight) {
        auto* fs = FolderStackAt(p, folderIdx);
        if (!fs || !fs->root) return;
        fs->isLeftPlaced = isLeft;
        fs->isRightPlaced = isRight;
        fs->isFirstRightItem = firstRight;
        float fSize = g_size.icon;
        float fW = FolderStackWidth();
        if (fs->root.Width() != fW) fs->root.Width(fW);
        if (fs->root.Height() != fSize) fs->root.Height(fSize);
        if (fs->pressHost) {
            if (fs->pressHost.Width() != fW) fs->pressHost.Width(fW);
            if (fs->pressHost.Height() != fSize) fs->pressHost.Height(fSize);
        }
        if (fs->image) {
            if (fs->image.Width() != fSize) fs->image.Width(fSize);
            if (fs->image.Height() != fSize) fs->image.Height(fSize);
        }
        fs->center = centerX;
        fs->root.Margin({origin.X + fs->center - fW / 2, centerY - fSize / 2, 0, 0});
        fs->root.Visibility(Visibility::Visible);
        if (!fs->loaded && fs->image) {
            fs->loaded = true;
            Try([&] { ApplyFolderStackIconImage(p, *fs); }, L"Folder Stack icon");
        }
    };

    auto placeStartTile = [&](float centerX, bool isLeft, bool isRight, bool firstRight) {
        if (!p.startTile) return;
        p.startIsLeft = isLeft;
        p.startIsRight = isRight;
        p.startIsFirstRight = firstRight;
        float sSize = g_size.icon;
        float sW = StartTileWidth();
        if (p.startTile.Width() != sW) p.startTile.Width(sW);
        if (p.startTile.Height() != sSize) p.startTile.Height(sSize);
        if (p.startPressHost) {
            if (p.startPressHost.Width() != sW) p.startPressHost.Width(sW);
            if (p.startPressHost.Height() != sSize) p.startPressHost.Height(sSize);
        }
        if (p.startImage) {
            if (p.startImage.Width() != sSize) p.startImage.Width(sSize);
            if (p.startImage.Height() != sSize) p.startImage.Height(sSize);
        }
        p.startCenter = centerX;
        p.startTile.Margin({origin.X + p.startCenter - sW / 2, centerY - sSize / 2, 0, 0});
        p.startTile.Visibility(Visibility::Visible);
        if (!p.startLoaded && p.startImage) {
            p.startLoaded = true;
            Try([&] { ApplyStartTileIconImage(p); }, L"Movable Start icon");
        }
    };

    auto placeTrashTile = [&](float centerX, bool isLeft, bool isRight, bool firstRight, bool soloAfterLeadDiv) {
        if (!p.trash) return;
        p.trashIsLeft = isLeft;
        p.trashIsRight = isRight;
        p.trashIsFirstRight = firstRight;
        float size = g_size.icon * TrashIconScale();
        float tW = TrashWidth();
        if (p.trash.Width() != tW) p.trash.Width(tW);
        if (p.trash.Height() != size) p.trash.Height(size);
        if (p.trashPressHost) {
            if (p.trashPressHost.Width() != tW) p.trashPressHost.Width(tW);
            if (p.trashPressHost.Height() != size) p.trashPressHost.Height(size);
        }
        p.trashCenter = centerX;
        if (soloAfterLeadDiv) {
            p.trashCenter -= kTrashShift * g_size.icon / kDefaultIconSize;
        }
        p.trash.Margin({origin.X + p.trashCenter - tW / 2, centerY - size / 2, 0, 0});
        p.trash.Visibility(Visibility::Visible);
        UpdateTrashIcons();
    };

    auto placeExtraRef = [&](ExtraDragKind kind, int idx, float centerX, bool isLeft, bool isRight,
                             bool firstRight, bool soloTrash) {
        if (kind == ExtraDragKind::Folder) placeFolderStack(idx, centerX, isLeft, isRight, firstRight);
        else if (kind == ExtraDragKind::Widget) placeLiveWidget(idx, centerX, isLeft, isRight, firstRight);
        else if (kind == ExtraDragKind::Start) placeStartTile(centerX, isLeft, isRight, firstRight);
        else if (kind == ExtraDragKind::Trash) placeTrashTile(centerX, isLeft, isRight, firstRight, soloTrash);
    };

    auto pushExtraDiv = [&](ExtraDragKind kind, int idx, bool isLeft, bool isRight, float rowX) {
        placedDivs.push_back({nullptr,
                              kind == ExtraDragKind::Widget ? idx : -1,
                              kind == ExtraDragKind::Folder ? idx : -1,
                              kind == ExtraDragKind::Trash,
                              kind == ExtraDragKind::Start,
                              isLeft, isRight, rowX});
    };

    // 1. Place Left items & any custom dividers among/after them
    if (!plan.leftItems.empty()) {
        auto& first = iconOf(layout.first);
        float leftCursor = first.left - g_size.buttonMargin - plan.leftRoom;
        for (size_t i = 0; i < plan.leftItems.size(); ++i) {
            auto const& ref = plan.leftItems[i];
            placeExtraRef(ref.kind, ref.idx, leftCursor + g_size.stackSlot / 2, true, false, false, false);
            leftCursor += g_size.stackSlot;
            if (plan.leftDivAfter[i]) {
                pushExtraDiv(ref.kind, ref.idx, true, false, leftCursor + g_size.dividerLeft);
                leftCursor += g_size.dividerSpace;
            }
        }
    }

    // 2. Place Inline (Center / App Slot) items + App/Inline Dividers
    for (size_t a = 0; a < layout.order.size(); ++a) {
        auto const& appIc = icons[layout.order[a]];
        float gapX = appIc.left + appIc.width + g_size.buttonMargin;
        if (plan.appDivAfter[a]) {
            placedDivs.push_back({appIc.element, -1, -1, false, false, false, false, gapX + g_size.dividerLeft});
            gapX += g_size.dividerSpace;
        }
        for (auto const& pi : plan.inlineAfterApp[a]) {
            placeExtraRef(pi.kind, pi.idx, gapX + g_size.stackSlot / 2, false, false, false, false);
            gapX += g_size.stackSlot;
            if (pi.divAfter) {
                pushExtraDiv(pi.kind, pi.idx, false, false, gapX + g_size.dividerLeft);
                gapX += g_size.dividerSpace;
            }
        }
    }

    // 3. Place Right Section (Lead Divider + Right items & Right Custom Dividers)
    size_t totalRight = plan.rightItems.size();
    if (totalRight > 0) {
        auto& last = iconOf(layout.last);
        if (plan.leadRightDiv && !p.divider) {
            p.divider = AddDivider(panel, row);
            if (p.divider) p.divider.Background(wuxm::SolidColorBrush(p.dividerColor));
        }
        float cursorX = last.left + last.width + g_size.buttonMargin + plan.lastInlineRoom;
        if (p.divider) {
            if (plan.leadRightDiv) {
                placeDividerAtX(p.divider, cursorX + g_size.dividerLeft);
                cursorX += g_size.dividerSpace;
            } else {
                p.divider.Visibility(Visibility::Collapsed);
            }
        }

        for (size_t ri = 0; ri < plan.rightItems.size(); ++ri) {
            auto const& ref = plan.rightItems[ri];
            bool firstRight = (ri == 0);
            bool soloTrash = (ref.kind == ExtraDragKind::Trash && plan.rightItems.size() == 1 && plan.leadRightDiv);
            placeExtraRef(ref.kind, ref.idx, cursorX + g_size.stackSlot / 2, false, true, firstRight, soloTrash);
            cursorX += g_size.stackSlot;
            if (ri < plan.rightDivAfter.size() && plan.rightDivAfter[ri]) {
                pushExtraDiv(ref.kind, ref.idx, false, true, cursorX + g_size.dividerLeft);
                cursorX += g_size.dividerSpace;
            }
        }
    } else if (p.divider) {
        p.divider.Visibility(Visibility::Collapsed);
    }

    if (anyWidgetNeedsLoad) {
        Try(UpdateLiveWidgetIcons, L"Live widgets");
    }

    MatchDividerVector(p.dividers, p, panel, row, placedDivs.size());
    size_t activeDivCount = std::min(p.dividers.size(), placedDivs.size());
    for (size_t i = 0; i < activeDivCount; ++i) {
        auto& d = p.dividers[i];
        auto const& pd = placedDivs[i];
        d.after = pd.afterApp ? winrt::make_weak(pd.afterApp) : winrt::weak_ref<wux::FrameworkElement>{};
        d.afterWidgetIdx = pd.afterWidgetIdx;
        d.afterFolderIdx = pd.afterFolderIdx;
        d.afterTrash = pd.afterTrash;
        d.afterStart = pd.afterStart;
        d.isLeftSection = pd.isLeft;
        d.isRightSection = pd.isRight;
        placeDividerAtX(d.element, pd.rowX);
    }
    MatchDividerVector(p.rightDividers, p, panel, row, 0);
    if (inPostDrop) {
        Wh_Log(L"MeasurePlate post-drop placed: icons=%zu divs=%zu rightItems=%zu",
               icons.size(), activeDivCount, plan.rightItems.size());
    }

    p.targetBaseLeft = measuredLeft;
    p.targetBaseWidth = measuredWidth;
    bool snapSpan = p.baseWidth <= 0 ||
                    (p.snapUntil != std::chrono::steady_clock::time_point{} &&
                     std::chrono::steady_clock::now() <= p.snapUntil);
    if (snapSpan) {
        p.baseLeft = measuredLeft;
        p.baseWidth = measuredWidth;
    }
    if (countChanged && p.iconCount > 1) {
        extern int g_platesDirtyFrames;
        if (g_platesDirtyFrames < 8) g_platesDirtyFrames = 8;
    }

    p.offsetY = offsetY;
    p.originX = origin.X;
    p.originY = origin.Y;
    for (auto& icon : icons) ReapplyButton(icon.element);
    HideStrayDots(panel, icons);

    // Remember current app icons for next frame's close-animation detection.
    std::vector<LastIcon> snapshot;
    snapshot.reserve(icons.size());
    for (auto& icon : icons) {
        if (!IsAppButton(icon.element)) continue;
        float shiftX = 0;
        for (auto const& item : g_row) {
            if (item.element.get() == icon.element) {
                shiftX = item.shift;
                break;
            }
        }
        wuxm::ImageSource src{nullptr};
        float imgScale = 1.0f;
        FindButtonIconSource(icon.element, src, imgScale);
        snapshot.push_back({winrt::make_weak(icon.element),
                            origin.X + icon.left + icon.width / 2 + shiftX, centerY, src,
                            imgScale});
    }
    p.lastIcons = std::move(snapshot);
    void UpdateDockZones(Plate& p);
    Try([&] { UpdateDockZones(p); }, L"DockZones");
    if (g_extraDrag.holdingPostDrop) {
        FinishExtraDragHold(p);
    }
    void PublishDockHitRects();
    Try(PublishDockHitRects);
}

// Positions the plate, widened by `extra` in all, `extraLeft` of it leftward.
void ApplyPlate(Plate& p, float extraLeft, float extra) {
    auto& root = p.surface.root;
    if (!root) return;
    float left = p.baseLeft - extraLeft;
    float width = p.baseWidth + extra;
    if (std::fabs(left - p.left) > 0.25f || std::fabs(width - p.width) > 0.25f) {
        root.Margin({left, p.top, 0, 0});
        root.Width(width);
        p.left = left;
        p.width = width;
        ShapePlate(p);
    }
}

void EnsurePlate(wux::FrameworkElement const& button) {
    auto row = wuxm::VisualTreeHelper::GetParent(button).try_as<wux::FrameworkElement>();
    if (!row || GetRowPlate(row) || !FindTaskbarFrame(button)) return;
    auto panel = wuxm::VisualTreeHelper::GetParent(row).try_as<wuxc::Panel>();
    if (!panel) return;

    auto& p = g_plates->emplace_back();
    BuildSurface(p.surface, false, true);
    PlaceInPanel(panel, p.surface.root);
    // Just before the icon row: above the taskbar's background, below the icons.
    uint32_t index = 0;
    if (!panel.Children().IndexOf(row, index)) index = 0;
    panel.Children().InsertAt(index, p.surface.root);

    // Shape-matched Icon Hover Glow host (above plate, strictly beneath icons).
    p.iconGlowHost = wuxc::Canvas();
    PlaceInPanel(panel, p.iconGlowHost);
    p.iconGlowHost.IsHitTestVisible(false);
    p.iconGlowHost.UseLayoutRounding(false);
    InsertBesideRow(panel, row, p.iconGlowHost, false);

    p.iconHighlightImage = wuxc::Image();
    PlaceInPanel(panel, p.iconHighlightImage);
    p.iconHighlightImage.IsHitTestVisible(false);
    p.iconHighlightImage.UseLayoutRounding(false);
    p.iconHighlightImage.Stretch(wuxm::Stretch::Fill);
    wuxc::Canvas::SetZIndex(p.iconHighlightImage, 15);
    InsertBesideRow(panel, row, p.iconHighlightImage, true);

    p.row = winrt::make_weak(row.as<wux::UIElement>());
    p.panel = winrt::make_weak(panel);
    p.snapUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    if (auto tt = panel.RenderTransform().try_as<wuxm::TranslateTransform>()) {
        p.panelOffsetTransform = tt;
        p.appliedOffsetX = (float)tt.X();
    }
    for (auto& saved : g_savedRowMargins) {
        if (saved.row.get() == row) {
            p.rowMargin = saved.margin;
            p.rowMarginKnown = true;
            break;
        }
    }

    auto onSize = [](wf::IInspectable const&, wux::SizeChangedEventArgs const&) {
        MarkPlatesDirty();
    };
    p.rowSizeChanged = row.SizeChanged(winrt::auto_revoke, onSize);
    p.panelSizeChanged = panel.SizeChanged(winrt::auto_revoke, onSize);
    p.panelThemeChanged = panel.ActualThemeChanged(
        winrt::auto_revoke, [](wux::FrameworkElement const&, wf::IInspectable const&) {
            for (auto& plate : *g_plates) Try([&] { ApplyPlateLook(plate); });
            ApplyTrayLooks();
        });
    if (HasFolderStack()) AddFolderStacks(p, panel, row);
    if (HasLiveWidget()) AddLiveWidgets(p, panel, row);
    if (!g_settings.hideStart && g_settings.allowMoveStartTrash) AddStartTile(p, panel, row);
    if (g_settings.recycleBin) AddTrash(p, panel, row);
    ApplyPlateLook(p);
}

// Clearing the list also revokes the plates' event handlers. Dots go too, and
// come back over the new plates when they're measured.
void RemovePlates(bool keepRowMargin = false) {
    CancelExtraDragIfActive(false);
    for (auto& i : *g_indicators) RemoveDot(i);
    for (auto& p : *g_plates) {
        for (auto& fs : p.folderStacks) fs.press.Detach();
        for (auto& lw : p.liveWidgets) lw.press.Detach();
        p.startPress.Detach();
        p.trashPress.Detach();
        ReleaseIconGlowVisual(p);
        RemoveSurfaceBlur(p.surface);
        if (auto row = p.row.get().try_as<wux::FrameworkElement>()) {
            auto dp = wux::FrameworkElement::MarginProperty();
            if (keepRowMargin && FindOverride(row, dp)) {
                // Keep the row's right margin override during live settings updates so
                // Windows' centered icon row never shifts right and snaps back on the next frame.
                wux::Thickness baseMargin = p.rowMargin;
                bool haveBase = p.rowMarginKnown;
                if (!haveBase) {
                    for (auto& saved : g_savedRowMargins) {
                        if (saved.row.get() == row) {
                            baseMargin = saved.margin;
                            haveBase = true;
                            break;
                        }
                    }
                }
                if (haveBase) {
                    g_savedRowMargins.remove_if([&](SavedRowMargin const& s) {
                        auto r = s.row.get();
                        return !r || r == row;
                    });
                    g_savedRowMargins.push_back({winrt::make_weak(row), baseMargin});
                    size_t leftCount = 0, rightCount = 0;
                    for (size_t fi = 0; fi < g_settings.FolderStackCount(); ++fi) {
                        if (!IsFolderStackSlotActive(fi)) continue;
                        if (g_settings.folderStackPos[fi] == WidgetPlacement::Left) leftCount++;
                        else if (g_settings.folderStackPos[fi] == WidgetPlacement::Right) rightCount++;
                    }
                    for (auto const& wc : g_settings.liveWidgets) {
                        if (wc.mode == LiveWidgetMode::Off) continue;
                        if (wc.placement == WidgetPlacement::Left) leftCount++;
                        else if (wc.placement == WidgetPlacement::Right) rightCount++;
                    }
                    if (!g_settings.hideStart && g_settings.allowMoveStartTrash) {
                        if (g_settings.startPos == WidgetPlacement::Left) leftCount++;
                        else if (g_settings.startPos == WidgetPlacement::Right) rightCount++;
                    }
                    if (g_settings.recycleBin && g_settings.allowMoveStartTrash) {
                        if (g_settings.trashPos == WidgetPlacement::Left) leftCount++;
                        else if (g_settings.trashPos == WidgetPlacement::Right) rightCount++;
                    } else if (g_settings.recycleBin) {
                        rightCount++;
                    }
                    float nextLeftRoom = (float)leftCount * g_size.stackSlot;
                    float nextRightRoom = (rightCount > 0) ? g_size.rightExtrasSpace : 0.0f;
                    auto want = RowMarginWithDockOffset(baseMargin, nextLeftRoom, nextRightRoom);
                    p.rowMargin = baseMargin;
                    p.rowMarginKnown = true;
                    p.rowRoomLeft = nextLeftRoom;
                    p.rowRoom = nextRightRoom;
                    p.lastAppliedRowMargin = want;
                    p.hasAppliedRowMargin = true;
                    Try([&] {
                        if (row.Margin() != want) {
                            ScopedRowMarginGuard guard;
                            row.Margin(want);
                        }
                    });
                }
            } else {
                Try([&] { Release(row, dp); });
            }
        }
        auto panel = p.panel.get();
        if (!panel) continue;
        if (!keepRowMargin) {
            Try([&] { Release(panel, wux::UIElement::RenderTransformProperty()); });
            if (p.hideY != 0) Try([&] { SetTranslation(panel, 0, 0); });
        }
        for (auto& c : p.closingIcons) {
            uint32_t index;
            if (c.host && panel.Children().IndexOf(c.host, index)) {
                panel.Children().RemoveAt(index);
            }
        }
        p.closingIcons.clear();
        p.lastIcons.clear();
        for (auto& el : PlateParts(p)) {
            uint32_t index;
            if (el && panel.Children().IndexOf(el, index)) panel.Children().RemoveAt(index);
        }
    }
    if (!keepRowMargin) g_savedRowMargins.clear();
    g_plates->clear();
}

