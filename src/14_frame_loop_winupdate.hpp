// =============================================================================
// FRAME LOOP
// =============================================================================
// Runs once per screen refresh, only while something is moving.

winrt::event_token g_frameToken{};
bool g_frameRunning = false;
std::chrono::steady_clock::time_point g_lastFrame;
int g_platesDirtyFrames = 0;  // frames left in which to re-measure the plates

void ScanTaskbars();
bool FollowPointerUnderTrashMenu();

void StopFrames() {
    if (!g_frameRunning) return;
    wuxm::CompositionTarget::Rendering(g_frameToken);
    g_frameRunning = false;
}

void OnFrame();

void StartFrames() {
    if (g_frameRunning) return;
    g_lastFrame = std::chrono::steady_clock::now();
    g_frameToken = wuxm::CompositionTarget::Rendering(
        [](wf::IInspectable const&, wf::IInspectable const&) {
            try {
                OnFrame();
            } catch (...) {
                Wh_Log(L"OnFrame error: 0x%08X %s", winrt::to_hresult(),
                       winrt::to_message().c_str());
                StopFrames();
            }
        });
    g_frameRunning = true;
}

// Re-measured over a few frames, so the taskbar has laid buttons out first.
void MarkPlatesDirty() {
    if (!g_settings.dockEnabled) return;
    g_platesDirtyFrames = 3;
    StartFrames();
}

// Finds new buttons, adds missing plates and re-measures them. Not done in the
// hooks, as the taskbar doesn't like its tree changing while it updates.
void RefreshPlates() {
    if (!g_settings.dockEnabled) return;
    Try(ScanTaskbars, L"ScanTaskbars");
    for (auto& b : *g_buttons) {
        if (auto el = b.element.get()) Try([&] { EnsurePlate(el); }, L"EnsurePlate");
    }
    g_measuringPlates = true;
    for (auto& p : *g_plates) Try([&] { MeasurePlate(p); }, L"MeasurePlate");
    EnsureStartIcons();
    g_measuringPlates = false;
    ScheduleOverWindows(false);  // the taskbar may have changed size
}

void OnFrame() {
    if (!g_settings.dockEnabled) {
        StopFrames();
        return;
    }
    CheckDragging();
    StepExtraDrag();
    if (g_dragging) EnforceActiveIcons();
    auto now = std::chrono::steady_clock::now();
    float dt = std::min(std::chrono::duration<float>(now - g_lastFrame).count(), 0.1f);
    g_lastFrame = now;
    float alpha = 1.0f;  // how far toward the target this frame
    if (g_settings.animationMs > 0) alpha = 1.0f - std::exp(-dt / (g_settings.animationMs / 3000.0f));

    if (g_platesDirtyFrames > 0) {
        g_platesDirtyFrames--;
        RefreshPlates();
    }
    bool menuOpen = FollowPointerUnderTrashMenu();
    auto rowParent = g_rowParent.get();
    if (!rowParent && (g_extraDrag.active || g_extraDrag.holdingPostDrop)) {
        rowParent = g_extraDrag.row.get();
    }
    if (rowParent) BuildRow(rowParent);

    // ---- 1. Scale: full size under the pointer, falling off to the radius ----
    bool extraDragActive = g_extraDrag.active || g_extraDrag.holdingPostDrop;
    bool settled = g_platesDirtyFrames == 0 && !menuOpen && !extraDragActive && !g_extraDrag.tracking;
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0 && g_plates) {
        for (auto& pl : *g_plates) {
            for (auto& fs : pl.folderStacks) fs.press.Cancel();
            for (auto& lw : pl.liveWidgets) lw.press.Cancel();
            pl.trashPress.Cancel();
            pl.startPress.Cancel();
        }
    }
    bool over = g_pointerOver && !g_dragging && !extraDragActive;
    static std::vector<float> scales;
    static std::vector<float> liftYs;
    scales.assign(g_row.size(), 1.0f);
    liftYs.assign(g_row.size(), 0.0f);
    float closestDist = 1e9f;
    int closestIdx = -1;
    if (over) {
        for (size_t i = 0; i < g_row.size(); i++) {
            float d = std::fabs(g_pointerX - g_row[i].center);
            if (d < closestDist) { closestDist = d; closestIdx = (int)i; }
        }
    }
    float effMag = 1.0f + (g_settings.scale - 1.0f) * std::clamp(g_fullDockScale, 0.55f, 1.0f);
    float effRadius = g_size.radius;
    if (g_settings.magCurve == MagCurve::Sharp) effRadius = std::max(g_size.icon * 1.35f, g_size.radius * 0.68f);
    else if (g_settings.magCurve == MagCurve::Wave) effRadius = g_size.radius * 1.65f;
    else if (g_settings.magCurve == MagCurve::Bounce) effRadius = g_size.radius * 0.88f;

    float springDt = std::clamp(dt, 0.001f, 0.032f);
    for (size_t i = 0; i < g_row.size(); i++) {
        auto& item = g_row[i];
        float d = std::fabs(g_pointerX - item.center);
        float target = 1.0f;
        float k = 0.0f;
        if (over && d < effRadius) {
            k = (std::cos(d / effRadius * 3.14159265f) + 1.0f) / 2.0f;
            switch (g_settings.magCurve) {
                case MagCurve::Sharp:  k = std::pow(k, 2.2f); break;
                case MagCurve::Wave:   k = std::pow(k, 0.40f); break;
                case MagCurve::Bounce: k = std::pow(k, 1.35f); break;
                case MagCurve::Bell:
                default: break;
            }
            target = 1.0f + (effMag - 1.0f) * k;
        }

        float s = item.scale;
        if (g_settings.magCurve == MagCurve::Bounce && g_settings.animationMs > 0) {
            // True damped harmonic spring with lively overshoot & elastic settle!
            float speedMul = std::clamp(100.0f / std::max(30.0f, (float)g_settings.animationMs), 0.45f, 2.2f);
            float omega = 19.5f * speedMul;
            float zeta = 0.44f;  // underdamped -> crisp visible bounce overshoot
            float accel = omega * omega * (target - s) - 2.0f * zeta * omega * item.scaleVel;
            item.scaleVel += accel * springDt;
            s = std::max(0.92f, s + item.scaleVel * springDt);
            if (std::fabs(target - s) < 0.0015f && std::fabs(item.scaleVel) < 0.015f) {
                s = target;
                item.scaleVel = 0.0f;
            } else {
                settled = false;
            }
        } else {
            item.scaleVel = 0.0f;
            float curveAlpha = alpha;
            if (g_settings.magCurve == MagCurve::Sharp) curveAlpha = 1.0f - std::pow(1.0f - alpha, 1.6f);
            else if (g_settings.magCurve == MagCurve::Wave) curveAlpha = alpha * 0.82f;
            s = item.scale + (target - item.scale) * curveAlpha;
            if (std::fabs(target - s) < 0.001f) s = target;
            else settled = false;
        }
        scales[i] = s;

        // Curve-specific vertical lift so each curve has an unmistakable silhouette
        float magFrac = (effMag > 1.01f) ? std::clamp((s - 1.0f) / (effMag - 1.0f), 0.0f, 1.35f) : k;
        float targetLift = 0.0f;
        if (g_settings.magCurve == MagCurve::Sharp) {
            targetLift = -5.5f * std::pow(std::min(1.0f, magFrac), 1.6f);
        } else if (g_settings.magCurve == MagCurve::Wave) {
            targetLift = -9.0f * std::sin(std::min(1.0f, magFrac) * 1.5707963f);
        } else if (g_settings.magCurve == MagCurve::Bounce) {
            targetLift = -11.5f * magFrac;
        }
        float curLift = item.liftY + (targetLift - item.liftY) * std::min(1.0f, alpha * 1.25f);
        if (std::fabs(targetLift - curLift) < 0.08f) curLift = targetLift;
        else settled = false;
        liftYs[i] = curLift;
    }

    bool expanded = !DockFullyHidden() &&
                    (over ||
                     std::any_of(scales.begin(), scales.end(), [](float s) { return s > 1.0f; }));
    if (expanded != g_dockExpanded) {
        g_dockExpanded = expanded;
        ScheduleOverWindows(false);
    }

    // ---- 2. Spread ----
    // Icons are pushed right by the growth before them, then pulled left by
    // `growLeft`. As on a Mac, the end away from the pointer stays put.
    float total = 0;
    for (size_t i = 0; i < g_row.size(); i++) total += (scales[i] - 1.0f) * g_row[i].width;
    bool anchorWas = g_anchorLeftEnd;
    if (over) {
        if (!g_row.empty()) {
            auto& first = g_row.front();
            auto& last = g_row.back();
            float middle = (first.center - first.width / 2 + last.center + last.width / 2) / 2;
            g_anchorLeftEnd = g_pointerX > middle;
        }
        if (total >= g_maxGrowth) {
            g_maxGrowth = total;
        } else {
            // Relax latched peak growth smoothly near dock ends so narrow curves (Spotlight Peak) never shake!
            g_maxGrowth += (total - g_maxGrowth) * std::min(1.0f, alpha * 0.65f);
        }
    } else if (g_lastGrowth > 0) {
        g_maxGrowth *= total / g_lastGrowth;  // shrinks back keeping its shape
    } else {
        g_maxGrowth = total;
    }
    g_lastGrowth = total;
    auto growLeftFor = [&](bool leftEnd) {
        float halfPeak = std::clamp(g_maxGrowth * 0.5f, 0.0f, total);
        return leftEnd ? halfPeak : (total - halfPeak);
    };
    // Switching which end stays put would jump the dock by the difference, as
    // the pointer crosses its middle; the jump eases out instead.
    if (g_anchorLeftEnd != anchorWas) {
        g_growLeftEase += growLeftFor(anchorWas) - growLeftFor(g_anchorLeftEnd);
    }
    g_growLeftEase *= 1.0f - alpha;
    if (std::fabs(g_growLeftEase) < 0.05f) g_growLeftEase = 0;
    else settled = false;
    float growLeft = growLeftFor(g_anchorLeftEnd) + g_growLeftEase;

    Plate* plate = GetRowPlate(rowParent);
    static std::vector<wux::FrameworkElement> dividerAfter;  // the icons dividers follow
    static std::vector<float> dividerShifts;
    dividerAfter.clear();
    struct ClearDivAfter {
        std::vector<wux::FrameworkElement>& v;
        ~ClearDivAfter() { v.clear(); }
    } clearDivAfter{dividerAfter};
    if (plate) {
        dividerAfter.reserve(plate->dividers.size());
        for (auto& d : plate->dividers) dividerAfter.push_back(d.after.get());
    }
    dividerShifts.assign(dividerAfter.size(), 0.0f);
    float before = 0;
    // Ease each plate's base span first so the Recycle Bin and divider glide
    // smoothly with the dock edge while an unpinned app opens or closes.
    for (auto& p : *g_plates) {
        if (p.targetBaseWidth > 0) {
            if (p.baseWidth <= 0) {
                p.baseLeft = p.targetBaseLeft;
                p.baseWidth = p.targetBaseWidth;
            } else {
                float dL = p.targetBaseLeft - p.baseLeft;
                float dW = p.targetBaseWidth - p.baseWidth;
                if (std::fabs(dL) < 0.25f) p.baseLeft = p.targetBaseLeft;
                else {
                    p.baseLeft += dL * alpha;
                    settled = false;
                }
                if (std::fabs(dW) < 0.25f) p.baseWidth = p.targetBaseWidth;
                else {
                    p.baseWidth += dW * alpha;
                    settled = false;
                }
            }
        }
    }

    auto plateDeltaLeft = [](Plate const& p) -> float {
        if (p.targetBaseWidth <= 0) return 0;
        float d = p.baseLeft - p.targetBaseLeft;
        return std::fabs(d) < 0.1f ? 0.0f : d;
    };
    auto plateDeltaRight = [](Plate const& p) -> float {
        if (p.targetBaseWidth <= 0) return 0;
        float d = (p.baseLeft + p.baseWidth) - (p.targetBaseLeft + p.targetBaseWidth);
        return std::fabs(d) < 0.1f ? 0.0f : d;
    };

    float activeDeltaLeft = plate ? plateDeltaLeft(*plate) : 0.0f;
    float activeDeltaRight = plate ? plateDeltaRight(*plate) : 0.0f;
    bool dragOnActivePlate = extraDragActive && plate && g_extraDrag.row.get() == rowParent;
    float dragEaseAlpha = 1.0f - std::exp(-dt * 24.0f);
    if (dragOnActivePlate) {
        float tgtDivShift = ExtraDragTargetLeadDividerShift();
        g_extraDrag.leadDivPreviewShift += (tgtDivShift - g_extraDrag.leadDivPreviewShift) * dragEaseAlpha;
        if (std::fabs(tgtDivShift - g_extraDrag.leadDivPreviewShift) < 0.1f) {
            g_extraDrag.leadDivPreviewShift = tgtDivShift;
        }
    }
    auto findPreviewShift = [&](wux::FrameworkElement const& appEl, int fsIdx, int lwIdx,
                                bool isTrash = false, bool isStart = false) -> float {
        if (!dragOnActivePlate) return 0.0f;
        for (size_t si = 0; si < g_extraDrag.stationary.size(); ++si) {
            auto const& sItem = g_extraDrag.stationary[si];
            if (fsIdx >= 0 && !sItem.isApp && sItem.kind == ExtraDragKind::Folder && sItem.plateIdx == fsIdx) {
                return ExtraDragPreviewShiftForStationary(si);
            }
            if (lwIdx >= 0 && !sItem.isApp && sItem.kind == ExtraDragKind::Widget && sItem.plateIdx == lwIdx) {
                return ExtraDragPreviewShiftForStationary(si);
            }
            if (isTrash && !sItem.isApp && sItem.kind == ExtraDragKind::Trash) {
                return ExtraDragPreviewShiftForStationary(si);
            }
            if (isStart && !sItem.isApp && sItem.kind == ExtraDragKind::Start) {
                return ExtraDragPreviewShiftForStationary(si);
            }
            if (appEl && sItem.isApp && sItem.appEl.get() == appEl) {
                return ExtraDragPreviewShiftForStationary(si);
            }
        }
        return 0.0f;
    };

    for (size_t i = 0; i < g_row.size(); i++) {
        auto& item = g_row[i];
        float extra = (scales[i] - 1.0f) * item.width;
        float shift = before + extra / 2 - growLeft;
        float gapShift = before - growLeft;  // of the space just before it
        before += extra;
        auto icon = item.element.get();
        if (plate) {
            for (size_t d = 0; d < plate->dividers.size(); d++) {
                auto const& div = plate->dividers[d];
                if (!div.element || div.element.Visibility() != Visibility::Visible) continue;
                bool matched = (icon && dividerAfter[d] == icon) ||
                               (item.liveWidgetIdx >= 0 && div.afterWidgetIdx == item.liveWidgetIdx) ||
                               (item.folderStackIdx >= 0 && div.afterFolderIdx == item.folderStackIdx) ||
                               (item.trash && div.afterTrash) ||
                               (item.startTile && div.afterStart);
                if (matched) {
                    float edgeD = div.isRightSection ? activeDeltaRight
                                  : div.isLeftSection ? activeDeltaLeft
                                                      : 0.0f;
                    dividerShifts[d] = before - growLeft + edgeD;
                }
            }
        }

        // Dim non-hovered icons smoothly while cursor hovers the dock
        float targetOp = 1.0f;
        if (over && g_settings.dimUnhovered && closestIdx >= 0) {
            float minOp = 1.0f - std::clamp(g_settings.dimUnhoveredAmount, 10, 75) / 100.0f;
            if ((int)i == closestIdx) {
                targetOp = 1.0f;
            } else {
                float normD = std::clamp(std::fabs(g_pointerX - item.center) / std::max(1.0f, g_size.icon * 1.75f), 0.0f, 1.0f);
                targetOp = 1.0f - (1.0f - minOp) * normD;
            }
        }
        float curOp = item.opacity + (targetOp - item.opacity) * alpha;
        if (std::fabs(targetOp - curOp) < 0.004f) curOp = targetOp;
        else settled = false;
        bool opChanged = std::fabs(curOp - item.opacity) > 0.002f;
        item.opacity = curOp;

        if (item.folderStackIdx >= 0) {
            if (!plate) continue;
            auto* fs = FolderStackAt(*plate, item.folderStackIdx);
            if (!fs) continue;
            bool draggingThis = dragOnActivePlate && g_extraDrag.kind == ExtraDragKind::Folder &&
                                fs->slotIndex == g_extraDrag.cfgSlot;
            if (draggingThis) {
                // Match native app drag: flat on dock baseline (scale 1.0, lift 0.0), dimmed to 0.7 opacity!
                if (fs->root) {
                    wuxh::ElementCompositionPreview::GetElementVisual(fs->root)
                        .Opacity(g_extraDrag.active ? (float)kDraggedOpacity : 1.0f);
                }
                float dragTx = g_extraDrag.curPanelX - (plate->originX + fs->center);
                SetFolderStackScale(*plate, item.folderStackIdx, 1.0f, dragTx,
                                    activeDeltaRight + g_extraDrag.leadDivPreviewShift, 0.0f);
                item.scale = 1.0f;
                item.shift = dragTx;
                item.liftY = 0.0f;
                settled = false;
                continue;
            }
            if (opChanged && fs->root) {
                wuxh::ElementCompositionPreview::GetElementVisual(fs->root).Opacity(curOp);
            }
            float edgeDelta = fs->isRightPlaced ? activeDeltaRight
                              : fs->isLeftPlaced ? activeDeltaLeft
                                                 : 0.0f;
            float sShift = shift + edgeDelta;
            float sGap = gapShift + edgeDelta;
            if (dragOnActivePlate) {
                float targetPrev = findPreviewShift(nullptr, item.folderStackIdx, -1);
                sShift = item.shift + (targetPrev - item.shift) * dragEaseAlpha;
                if (std::fabs(targetPrev - sShift) < 0.1f) sShift = targetPrev;
                sGap = activeDeltaRight + g_extraDrag.leadDivPreviewShift;
            }
            bool changed = scales[i] != item.scale || std::fabs(sShift - item.shift) > 0.01f ||
                           std::fabs(liftYs[i] - item.liftY) > 0.02f || dragOnActivePlate;
            if (!changed) continue;
            SetFolderStackScale(*plate, item.folderStackIdx, scales[i], sShift, sGap, liftYs[i]);
            item.scale = scales[i];
            item.shift = sShift;
            item.liftY = liftYs[i];
            continue;
        }
        if (item.liveWidgetIdx >= 0) {
            if (!plate) continue;
            auto* lw = LiveWidgetAt(*plate, item.liveWidgetIdx);
            if (!lw) continue;
            bool draggingThis = dragOnActivePlate && g_extraDrag.kind == ExtraDragKind::Widget &&
                                lw->cfgSlot == g_extraDrag.cfgSlot;
            if (draggingThis) {
                // Match native app drag: flat on dock baseline (scale 1.0, lift 0.0), dimmed to 0.7 opacity!
                if (lw->root) {
                    wuxh::ElementCompositionPreview::GetElementVisual(lw->root)
                        .Opacity(g_extraDrag.active ? (float)kDraggedOpacity : 1.0f);
                }
                float dragTx = g_extraDrag.curPanelX - (plate->originX + lw->center);
                SetLiveWidgetScale(*plate, item.liveWidgetIdx, 1.0f, dragTx,
                                   activeDeltaRight + g_extraDrag.leadDivPreviewShift, 0.0f);
                item.scale = 1.0f;
                item.shift = dragTx;
                item.liftY = 0.0f;
                settled = false;
                continue;
            }
            if (opChanged && lw->root) {
                wuxh::ElementCompositionPreview::GetElementVisual(lw->root).Opacity(curOp);
            }
            float edgeDelta = lw->isRightPlaced ? activeDeltaRight
                              : lw->isLeftPlaced ? activeDeltaLeft
                                                 : 0.0f;
            float wShift = shift + edgeDelta;
            float wGap = gapShift + edgeDelta;
            if (dragOnActivePlate) {
                float targetPrev = findPreviewShift(nullptr, -1, item.liveWidgetIdx);
                wShift = item.shift + (targetPrev - item.shift) * dragEaseAlpha;
                if (std::fabs(targetPrev - wShift) < 0.1f) wShift = targetPrev;
                wGap = activeDeltaRight + g_extraDrag.leadDivPreviewShift;
            }
            bool changed = scales[i] != item.scale || std::fabs(wShift - item.shift) > 0.01f ||
                           std::fabs(liftYs[i] - item.liftY) > 0.02f || dragOnActivePlate;
            if (!changed) continue;
            SetLiveWidgetScale(*plate, item.liveWidgetIdx, scales[i], wShift, wGap, liftYs[i]);
            item.scale = scales[i];
            item.shift = wShift;
            item.liftY = liftYs[i];
            continue;
        }
        if (item.trash) {
            if (!plate) continue;
            bool draggingThis = dragOnActivePlate && g_extraDrag.kind == ExtraDragKind::Trash;
            if (draggingThis) {
                if (plate->trash) {
                    wuxh::ElementCompositionPreview::GetElementVisual(plate->trash)
                        .Opacity(g_extraDrag.active ? (float)kDraggedOpacity : 1.0f);
                }
                float dragTx = g_extraDrag.curPanelX - (plate->originX + plate->trashCenter);
                SetTrashScale(*plate, 1.0f, dragTx,
                              activeDeltaRight + g_extraDrag.leadDivPreviewShift, 0.0f);
                item.scale = 1.0f;
                item.shift = dragTx;
                item.liftY = 0.0f;
                settled = false;
                continue;
            }
            if (opChanged && plate->trash) {
                wuxh::ElementCompositionPreview::GetElementVisual(plate->trash).Opacity(curOp);
            }
            float edgeDelta = plate->trashIsRight ? activeDeltaRight
                              : plate->trashIsLeft ? activeDeltaLeft
                                                   : 0.0f;
            float tShift = shift + edgeDelta;
            float tGap = gapShift + edgeDelta;
            if (dragOnActivePlate) {
                float targetPrev = findPreviewShift(nullptr, -1, -1, true, false);
                tShift = item.shift + (targetPrev - item.shift) * dragEaseAlpha;
                if (std::fabs(targetPrev - tShift) < 0.1f) tShift = targetPrev;
                tGap = activeDeltaRight + g_extraDrag.leadDivPreviewShift;
            }
            bool changed = scales[i] != item.scale || std::fabs(tShift - item.shift) > 0.01f ||
                           std::fabs(liftYs[i] - item.liftY) > 0.02f || dragOnActivePlate;
            if (!changed) continue;
            SetTrashScale(*plate, scales[i], tShift, tGap, liftYs[i]);
            item.scale = scales[i];
            item.shift = tShift;
            item.liftY = liftYs[i];
            continue;
        }
        if (item.startTile) {
            if (!plate) continue;
            bool draggingThis = dragOnActivePlate && g_extraDrag.kind == ExtraDragKind::Start;
            if (draggingThis) {
                if (plate->startTile) {
                    wuxh::ElementCompositionPreview::GetElementVisual(plate->startTile)
                        .Opacity(g_extraDrag.active ? (float)kDraggedOpacity : 1.0f);
                }
                float dragTx = g_extraDrag.curPanelX - (plate->originX + plate->startCenter);
                SetStartTileScale(*plate, 1.0f, dragTx,
                                  activeDeltaRight + g_extraDrag.leadDivPreviewShift, 0.0f);
                item.scale = 1.0f;
                item.shift = dragTx;
                item.liftY = 0.0f;
                settled = false;
                continue;
            }
            if (opChanged && plate->startTile) {
                wuxh::ElementCompositionPreview::GetElementVisual(plate->startTile).Opacity(curOp);
            }
            float edgeDelta = plate->startIsRight ? activeDeltaRight
                              : plate->startIsLeft ? activeDeltaLeft
                                                   : 0.0f;
            float stShift = shift + edgeDelta;
            float stGap = gapShift + edgeDelta;
            if (dragOnActivePlate) {
                float targetPrev = findPreviewShift(nullptr, -1, -1, false, true);
                stShift = item.shift + (targetPrev - item.shift) * dragEaseAlpha;
                if (std::fabs(targetPrev - stShift) < 0.1f) stShift = targetPrev;
                stGap = activeDeltaRight + g_extraDrag.leadDivPreviewShift;
            }
            bool changed = scales[i] != item.scale || std::fabs(stShift - item.shift) > 0.01f ||
                           std::fabs(liftYs[i] - item.liftY) > 0.02f || dragOnActivePlate;
            if (!changed) continue;
            SetStartTileScale(*plate, scales[i], stShift, stGap, liftYs[i]);
            item.scale = scales[i];
            item.shift = stShift;
            item.liftY = liftYs[i];
            continue;
        }
        if (opChanged && icon) {
            wuxh::ElementCompositionPreview::GetElementVisual(icon).Opacity(curOp);
        }
        float appShift = shift;
        if (dragOnActivePlate && icon) {
            float targetPrev = findPreviewShift(icon, -1, -1);
            appShift = item.shift + (targetPrev - item.shift) * dragEaseAlpha;
            if (std::fabs(targetPrev - appShift) < 0.1f) appShift = targetPrev;
        }
        bool changed = scales[i] != item.scale || std::fabs(appShift - item.shift) > 0.01f ||
                       std::fabs(liftYs[i] - item.liftY) > 0.02f;
        if (!changed || !icon) continue;
        SetScale(icon, scales[i], appShift, liftYs[i]);
        item.scale = scales[i];
        item.shift = appShift;
        item.liftY = liftYs[i];
    }
    if (dragOnActivePlate && plate->divider && plate->divider.Visibility() == Visibility::Visible) {
        SetTranslation(plate->divider, activeDeltaRight + g_extraDrag.leadDivPreviewShift);
    }
    for (size_t d = 0; d < dividerShifts.size(); d++) {
        SetDividerShift(plate->dividers[d], dividerShifts[d]);
    }


    // ---- 2a. Active macOS Launch Bounce hops ----
    if (g_buttons && g_settings.launchBounce && !g_dragging) {
        ULONGLONG bNow = GetTickCount64();
        for (auto& b : *g_buttons) {
            if (!b.launchBounceStart) continue;
            auto btn = b.element.get();
            if (!btn) { b.launchBounceStart = 0; continue; }
            if (bNow - b.launchBounceStart < 920) settled = false;
            Try([&] { ReapplyButton(btn); });
        }
    }

    // ---- 2b. Smooth running-dot / bar <-> progress-bar morph ----
    if (g_indicators) {
        float morphStep = (g_settings.animationMs > 0) ? (dt * 1000.0f / kProgMorphMs) : 1.0f;
        float fillAlpha = (g_settings.animationMs > 0) ? (1.0f - std::exp(-dt / 0.065f)) : 1.0f;
        for (auto& ind : *g_indicators) {
            auto btn = ind.button.get();
            if (!btn) continue;
            bool active = !g_dragging && g_settings.progressStyle != ProgressStyle::Off &&
                          ProgressActive(ind);
            if (active) {
                float frac = 0.0f;
                bool indet = false;
                ProgState st = ProgState::Normal;
                ReadProgressState(ind, frac, indet, st);
                ind.lastProgFrac = frac;
                ind.lastProgIndet = indet;
                ind.lastProgState = st;
                if (!ind.progTarget) {
                    ind.progTarget = true;
                    ind.smoothProgFrac = frac;
                }
            } else {
                ind.progTarget = false;
            }
            bool needsHost = (g_settings.progressStyle == ProgressStyle::Hybrid ||
                              g_settings.progressStyle == ProgressStyle::Mac);
            if (needsHost && ind.progTarget && !ind.progHost) {
                if (g_platesDirtyFrames <= 0) MarkPlatesDirty();
                settled = false;
                continue;
            }
            float target = ind.progTarget ? 1.0f : 0.0f;
            float prevMorph = ind.progMorph;
            if (ind.progMorph != target) {
                if (morphStep >= 1.0f) ind.progMorph = target;
                else ind.progMorph = std::clamp(
                    ind.progMorph + (target > ind.progMorph ? morphStep : -morphStep), 0.0f, 1.0f);
                if (ind.progMorph != target) settled = false;
            }
            float prevFrac = ind.smoothProgFrac;
            if (ind.progTarget && !ind.lastProgIndet) {
                if (std::fabs(ind.lastProgFrac - ind.smoothProgFrac) < 0.002f || fillAlpha >= 1.0f) {
                    ind.smoothProgFrac = ind.lastProgFrac;
                } else {
                    ind.smoothProgFrac += (ind.lastProgFrac - ind.smoothProgFrac) * fillAlpha;
                    settled = false;
                }
            }
            if (ind.progMorph != prevMorph || ind.smoothProgFrac != prevFrac) {
                Try([&] { ReapplyButton(btn); });
            }
        }
    }

    // ---- 3. The plate widens the same way & closing unpinned icons shrink out ----
    void UpdateDockZones(Plate& p);
    float closeDurMs = std::clamp(g_settings.animationMs * 2.0f, 150.0f, 280.0f);
    for (auto& p : *g_plates) {
        bool current = rowParent && p.row.get() == rowParent;
        ApplyPlate(p, current ? growLeft : 0, current ? total : 0);
        if (!current && (PlateRightItemCount(p) > 0 || !p.liveWidgets.empty() || !p.folderStacks.empty() || p.startTile || p.trash) && p.targetBaseWidth > 0) {
            float dL = plateDeltaLeft(p);
            float dR = plateDeltaRight(p);
            int fsIdx = 0;
            for (auto& fs : p.folderStacks) {
                float dF = fs.isRightPlaced ? dR : (fs.isLeftPlaced ? dL : 0.0f);
                SetFolderStackScale(p, fsIdx++, 1.0f, dF, dF);
            }
            int lwIdx = 0;
            for (auto& lw : p.liveWidgets) {
                float dW = lw.isRightPlaced ? dR : (lw.isLeftPlaced ? dL : 0.0f);
                SetLiveWidgetScale(p, lwIdx++, 1.0f, dW, dW);
            }
            if (p.trash) {
                float dT = p.trashIsRight ? dR : (p.trashIsLeft ? dL : 0.0f);
                SetTrashScale(p, 1.0f, dT, dT);
            }
            if (p.startTile) {
                float dS = p.startIsRight ? dR : (p.startIsLeft ? dL : 0.0f);
                SetStartTileScale(p, 1.0f, dS, dS);
            }
            for (auto& dv : p.dividers) {
                if (dv.isRightSection) SetDividerShift(dv, dR);
                else if (dv.isLeftSection) SetDividerShift(dv, dL);
            }
        }
        Try([&] { UpdateDockZones(p); }, L"DockZones");

        // Cursor Hover Glow spotlight inside the dock plate (continuous across dividers)
        ULONGLONG frameNowMs = GetTickCount64();
        if (p.rippleStartMs > 0) {
            if (frameNowMs - p.rippleStartMs < 640) settled = false;
            else { p.rippleStartMs = 0; p.glass.dirty = true; }
        }
        // Independent Rim Specular Caustic cursor tracking (works even if Dock Cursor Spotlight is Off)
        {
            bool directOverC = current && over && !DockHidden();
            if (directOverC) p.hoverGlowLastOverMs = frameNowMs;
            bool inGraceC = current && !DockHidden() && !g_dragging &&
                            p.hoverGlowLastOverMs > 0 && (frameNowMs - p.hoverGlowLastOverMs) <= 110;
            bool causticOn = (directOverC || inGraceC) && g_settings.glassCaustic &&
                             g_settings.glassCausticIntensity > 0 && p.width > 0 && g_size.dockHeight > 0;
            float targetCA = causticOn ? 1.0f : 0.0f;
            if (causticOn) {
                float tx = std::clamp(g_pointerPanelX - p.left, 0.0f, p.width);
                float ty = std::clamp(g_pointerPanelY - p.top, 0.0f, g_size.dockHeight);
                if (!p.causticInit || p.causticAlpha <= 0.002f) {
                    p.causticX = tx; p.causticY = ty; p.causticInit = true;
                } else {
                    float ma = (g_settings.animationMs > 0) ? (1.0f - std::exp(-dt / 0.038f)) : 1.0f;
                    if (std::fabs(tx - p.causticX) < 0.25f) p.causticX = tx;
                    else { p.causticX += (tx - p.causticX) * ma; settled = false; }
                    if (std::fabs(ty - p.causticY) < 0.25f) p.causticY = ty;
                    else { p.causticY += (ty - p.causticY) * ma; settled = false; }
                }
            }
            float cFade = (g_settings.animationMs > 0) ? (1.0f - std::exp(-dt / (causticOn ? 0.055f : 0.095f))) : 1.0f;
            if (std::fabs(targetCA - p.causticAlpha) < 0.003f) p.causticAlpha = targetCA;
            else { p.causticAlpha += (targetCA - p.causticAlpha) * cFade; settled = false; }
            if (p.causticAlpha <= 0.001f) p.causticInit = false;
        }
        if (p.surface.hoverGlowImage) {
            bool directOver = current && over && !DockHidden();
            if (directOver) p.hoverGlowLastOverMs = frameNowMs;
            bool inGrace = current && !DockHidden() && !g_dragging &&
                           p.hoverGlowLastOverMs > 0 && (frameNowMs - p.hoverGlowLastOverMs) <= 110;
            bool glowOn = (directOver || inGrace) &&
                          g_settings.hoverGlowEnabled && g_settings.hoverGlowIntensity > 0 &&
                          p.width > 0 && g_size.dockHeight > 0;
            float targetAlpha = glowOn ? 1.0f : 0.0f;
            if (glowOn) {
                float targetX = std::clamp(g_pointerPanelX - p.left, 0.0f, p.width);
                float targetY = std::clamp(g_pointerPanelY - p.top,
                                           g_size.dockHeight * 0.22f, g_size.dockHeight * 0.78f);
                // Keep tracking cursor smoothly across divider zones even during brief hit-test drops.
                if (!directOver) {
                    POINT curPt{};
                    RECT tbRect{};
                    HWND tbHwnd = PlateWindow(p);
                    auto pnl = p.panel.get();
                    auto xr = pnl ? pnl.XamlRoot() : nullptr;
                    auto cnt = xr ? xr.Content() : nullptr;
                    if (tbHwnd && cnt && GetCursorPos(&curPt) && GetWindowRect(tbHwnd, &tbRect)) {
                        float k = (float)xr.RasterizationScale();
                        auto orig = pnl.TransformToVisual(cnt).TransformPoint({0, 0});
                        float px = (curPt.x - tbRect.left) / k - orig.X;
                        float py = (curPt.y - tbRect.top) / k - orig.Y;
                        if (px >= p.left - 8.0f && px <= p.left + p.width + 8.0f) {
                            targetX = std::clamp(px - p.left, 0.0f, p.width);
                            targetY = std::clamp(py - p.top,
                                                 g_size.dockHeight * 0.22f, g_size.dockHeight * 0.78f);
                        }
                    }
                    settled = false;
                }
                if (!p.hoverGlowInit || p.hoverGlowAlpha <= 0.002f) {
                    p.hoverGlowX = targetX;
                    p.hoverGlowY = targetY;
                    p.hoverGlowInit = true;
                } else {
                    float moveAlpha = (g_settings.animationMs > 0)
                                          ? (1.0f - std::exp(-dt / 0.038f))
                                          : 1.0f;
                    float dx = targetX - p.hoverGlowX;
                    float dy = targetY - p.hoverGlowY;
                    if (std::fabs(dx) < 0.25f) p.hoverGlowX = targetX;
                    else {
                        p.hoverGlowX += dx * moveAlpha;
                        settled = false;
                    }
                    if (std::fabs(dy) < 0.25f) p.hoverGlowY = targetY;
                    else {
                        p.hoverGlowY += dy * moveAlpha;
                        settled = false;
                    }
                }
            }
            float fadeTau = glowOn ? 0.055f : 0.095f;
            float fadeAlpha = (g_settings.animationMs > 0)
                                  ? (1.0f - std::exp(-dt / fadeTau))
                                  : 1.0f;
            if (std::fabs(targetAlpha - p.hoverGlowAlpha) < 0.003f) {
                p.hoverGlowAlpha = targetAlpha;
            } else {
                p.hoverGlowAlpha += (targetAlpha - p.hoverGlowAlpha) * fadeAlpha;
                settled = false;
            }
            if (p.hoverGlowAlpha > 0.001f) {
                Try([&] {
                    ApplyPlateHoverGlowBrush(p);
                    float spread = g_settings.hoverGlowSpread / 100.0f;
                    float gw = std::max(48.0f, g_size.dockHeight * 2.4f * spread);
                    float gh = std::max(48.0f, g_size.dockHeight * 2.0f * spread);
                    if (std::fabs(gw - p.hoverGlowAppliedW) > 0.25f ||
                        std::fabs(gh - p.hoverGlowAppliedH) > 0.25f) {
                        p.surface.hoverGlowImage.Width(gw);
                        p.surface.hoverGlowImage.Height(gh);
                        p.hoverGlowAppliedW = gw;
                        p.hoverGlowAppliedH = gh;
                    }
                    if (p.surface.hoverGlowImage.Visibility() != Visibility::Visible) {
                        p.surface.hoverGlowImage.Visibility(Visibility::Visible);
                    }
                    SetTranslation(p.surface.hoverGlowImage,
                                   p.hoverGlowX - gw * 0.5f, p.hoverGlowY - gh * 0.5f);
                    float maxOp = (g_settings.hoverGlowIntensity / 100.0f) *
                                  (p.isLight ? 0.68f : 0.56f);
                    wuxh::ElementCompositionPreview::GetElementVisual(p.surface.hoverGlowImage)
                        .Opacity(p.hoverGlowAlpha * maxOp);
                }, L"Hover glow");
            } else {
                p.hoverGlowInit = false;
                if (p.surface.hoverGlowImage.Visibility() != Visibility::Collapsed) {
                    p.surface.hoverGlowImage.Visibility(Visibility::Collapsed);
                }
            }
        }

        // Shape-matched Icon Hover Glow (CompositionVisualSurface + DropShadow behind hovered icon)
        if (p.iconGlowHost || p.iconHighlightImage) {
            bool wantHalo = g_settings.iconHaloEnabled && g_settings.iconHaloIntensity > 0;
            bool wantHi = g_settings.iconHighlightEnabled && g_settings.iconHighlightIntensity > 0;
            bool iconGlowActive = false;
            float targetX = 0.0f, targetY = 0.0f, targetScale = 1.0f;
            wux::FrameworkElement hoveredIconEl{nullptr};
            float hoveredExtraScale = 1.0f;
            if (current && over && !DockHidden() && (wantHalo || wantHi) && !g_row.empty()) {
                size_t bestIdx = SIZE_MAX;
                float bestDist = 1e9f;
                for (size_t idx = 0; idx < g_row.size(); idx++) {
                    float cx = g_row[idx].center + g_row[idx].shift;
                    float dist = std::fabs(cx - g_pointerX);
                    float maxHit = g_row[idx].width * scales[idx] * 0.65f + g_size.gap * 0.5f;
                    if (dist < bestDist && dist <= maxHit) {
                        bestDist = dist;
                        bestIdx = idx;
                    }
                }
                if (bestIdx != SIZE_MAX) {
                    iconGlowActive = true;
                    p.iconGlowLastOverMs = frameNowMs;
                    targetScale = scales[bestIdx];
                    targetX = p.originX + g_row[bestIdx].center + g_row[bestIdx].shift;
                    float iconBottomY = p.top + g_size.padY + g_size.icon;
                    targetY = iconBottomY - (g_size.icon * targetScale) * 0.5f;
                    if (g_row[bestIdx].folderStackIdx >= 0) {
                        if (auto* fs = FolderStackAt(p, g_row[bestIdx].folderStackIdx)) {
                            hoveredIconEl = fs->image;
                            hoveredExtraScale = fs->appliedIconScale;
                        }
                    } else if (g_row[bestIdx].liveWidgetIdx >= 0) {
                        if (auto* lw = LiveWidgetAt(p, g_row[bestIdx].liveWidgetIdx)) {
                            hoveredIconEl = lw->image;
                            hoveredExtraScale = lw->appliedIconScale;
                        }
                    } else if (g_row[bestIdx].trash) {
                        hoveredIconEl = p.trashImage;
                        hoveredExtraScale = 1.0f;
                    } else if (g_row[bestIdx].startTile) {
                        hoveredIconEl = p.startImage;
                        hoveredExtraScale = p.startAppliedScale;
                    } else if (auto btn = g_row[bestIdx].element.get()) {
                        // Prefer custom Start icon image if active, otherwise the app's Icon/DefaultIcon.
                        if (IsStartButton(btn) && g_startIcons) {
                            for (auto const& si : *g_startIcons) {
                                if (si.image) {
                                    hoveredIconEl = si.image;
                                    hoveredExtraScale = HasStartIcon() ? g_settings.customStart.scale : kMacIconScale;
                                    break;
                                }
                            }
                        }
                        if (!hoveredIconEl) {
                            if (p.iconGlowCacheBtn.get() == btn) {
                                if (auto cachedEl = p.iconGlowCacheEl.get();
                                    cachedEl && cachedEl.Visibility() == Visibility::Visible &&
                                    cachedEl.Opacity() > 0.05 && cachedEl.ActualWidth() > 2.0) {
                                    hoveredIconEl = cachedEl;
                                    hoveredExtraScale = p.iconGlowCacheScale;
                                }
                            }
                            if (!hoveredIconEl) {
                                ForEachDescendant(btn, 6, [&](wux::FrameworkElement const& el) {
                                    if (hoveredIconEl) return false;
                                    auto nm = el.Name();
                                    if ((nm == L"Icon" || nm == L"DefaultIcon") &&
                                        el.Visibility() == Visibility::Visible &&
                                        el.Opacity() > 0.05 && el.ActualWidth() > 2.0) {
                                        hoveredIconEl = el;
                                        if (auto st = el.RenderTransform().try_as<wuxm::ScaleTransform>()) {
                                            hoveredExtraScale = (float)st.ScaleX();
                                        } else if (auto ct = el.RenderTransform().try_as<wuxm::CompositeTransform>()) {
                                            hoveredExtraScale = (float)ct.ScaleX();
                                        }
                                        return false;
                                    }
                                    return true;
                                });
                                if (hoveredIconEl) {
                                    p.iconGlowCacheBtn = winrt::make_weak(btn);
                                    p.iconGlowCacheEl = winrt::make_weak(hoveredIconEl);
                                    p.iconGlowCacheScale = hoveredExtraScale;
                                }
                            }
                        }
                    }
                }
            }
            bool iconGrace = !iconGlowActive && current && over && !DockHidden() &&
                             p.iconGlowInit && p.iconGlowLastOverMs > 0 &&
                             (frameNowMs - p.iconGlowLastOverMs) <= 90;
            float targetAlpha = (iconGlowActive || iconGrace) ? 1.0f : 0.0f;
            if (iconGrace) settled = false;
            if (iconGlowActive) {
                if (!p.iconGlowInit || p.iconGlowAlpha <= 0.002f) {
                    p.iconGlowX = targetX;
                    p.iconGlowY = targetY;
                    p.iconGlowScale = targetScale;
                    p.iconGlowInit = true;
                } else {
                    float moveAlpha = (g_settings.animationMs > 0)
                                          ? (1.0f - std::exp(-dt / 0.036f))
                                          : 1.0f;
                    float dx = targetX - p.iconGlowX;
                    float dy = targetY - p.iconGlowY;
                    float ds = targetScale - p.iconGlowScale;
                    if (std::fabs(dx) < 0.2f) p.iconGlowX = targetX;
                    else { p.iconGlowX += dx * moveAlpha; settled = false; }
                    if (std::fabs(dy) < 0.2f) p.iconGlowY = targetY;
                    else { p.iconGlowY += dy * moveAlpha; settled = false; }
                    if (std::fabs(ds) < 0.002f) p.iconGlowScale = targetScale;
                    else { p.iconGlowScale += ds * moveAlpha; settled = false; }
                }
            }
            float fadeTau = iconGlowActive ? 0.048f : 0.085f;
            float fadeAlpha = (g_settings.animationMs > 0)
                                  ? (1.0f - std::exp(-dt / fadeTau))
                                  : 1.0f;
            if (std::fabs(targetAlpha - p.iconGlowAlpha) < 0.003f) {
                p.iconGlowAlpha = targetAlpha;
            } else {
                p.iconGlowAlpha += (targetAlpha - p.iconGlowAlpha) * fadeAlpha;
                settled = false;
            }
            if (p.iconGlowAlpha > 0.001f) {
                Try([&] {
                    ApplyPlateIconGlowBrushes(p);
                    if (p.iconGlowHost) {
                        if (wantHalo && (hoveredIconEl || p.iconGlowSourceEl.get())) {
                            auto srcEl = hoveredIconEl ? hoveredIconEl : p.iconGlowSourceEl.get();
                            if (!p.iconGlowSprite) {
                                auto comp = wuxh::ElementCompositionPreview::GetElementVisual(p.iconGlowHost).Compositor();
                                p.iconGlowSurface = comp.CreateVisualSurface();
                                p.iconGlowMask = comp.CreateSurfaceBrush(p.iconGlowSurface);
                                p.iconGlowMask.Stretch(wuc::CompositionStretch::Fill);
                                p.iconGlowShadow = comp.CreateDropShadow();
                                p.iconGlowShadow.Mask(p.iconGlowMask);
                                p.iconGlowShadow.Offset({0, 0, 0});
                                p.iconGlowShadow.Color(ResolveIconHaloColor(p));
                                p.iconGlowSprite = comp.CreateSpriteVisual();
                                p.iconGlowSprite.Shadow(p.iconGlowShadow);
                                wuxh::ElementCompositionPreview::SetElementChildVisual(p.iconGlowHost, p.iconGlowSprite);
                            }
                            if (srcEl && srcEl != p.iconGlowSourceEl.get()) {
                                p.iconGlowSourceEl = winrt::make_weak(srcEl);
                                p.iconGlowSurface.SourceVisual(
                                    wuxh::ElementCompositionPreview::GetElementVisual(srcEl));
                                p.iconGlowBaseW = std::max(1.0f, (float)srcEl.ActualWidth());
                                p.iconGlowBaseH = std::max(1.0f, (float)srcEl.ActualHeight());
                                p.iconGlowExtraScale = hoveredIconEl ? hoveredExtraScale : 1.0f;
                                p.iconGlowSurface.SourceSize({p.iconGlowBaseW, p.iconGlowBaseH});
                            }
                            if (p.iconGlowHost.Visibility() != Visibility::Visible) {
                                p.iconGlowHost.Visibility(Visibility::Visible);
                            }
                            float drawW = std::max(16.0f, p.iconGlowBaseW * p.iconGlowExtraScale * p.iconGlowScale);
                            float drawH = std::max(16.0f, p.iconGlowBaseH * p.iconGlowExtraScale * p.iconGlowScale);
                            float iconTopY = (p.top + g_size.padY + g_size.icon) - g_size.icon * p.iconGlowScale;
                            // Clamp blur radius to available headroom above the icon so it never hits a flat top clip.
                            float maxSafeBlur = std::clamp(iconTopY * 0.90f, 8.0f, 28.0f);
                            float spread = g_settings.iconHaloSpread / 100.0f;
                            float blurR = std::clamp(7.0f + 12.0f * spread, 6.0f, maxSafeBlur);
                            p.iconGlowShadow.Color(ResolveIconHaloColor(p));
                            p.iconGlowShadow.BlurRadius(blurR);
                            float maxOp = (g_settings.iconHaloIntensity / 100.0f) *
                                          (p.isLight ? 0.85f : 0.88f);
                            p.iconGlowShadow.Opacity(std::clamp(p.iconGlowAlpha * maxOp, 0.0f, 1.0f));
                            p.iconGlowSprite.Size({drawW, drawH});
                            p.iconGlowSprite.Offset({p.iconGlowX - drawW * 0.5f, p.iconGlowY - drawH * 0.5f, 0.0f});
                        } else if (p.iconGlowHost.Visibility() != Visibility::Collapsed) {
                            p.iconGlowHost.Visibility(Visibility::Collapsed);
                        }
                    }
                    if (p.iconHighlightImage) {
                        if (wantHi) {
                            float sz = std::max(16.0f, g_size.icon * p.iconGlowScale * 1.01f);
                            if (std::fabs(sz - p.iconHiAppliedSize) > 0.25f) {
                                p.iconHighlightImage.Width(sz);
                                p.iconHighlightImage.Height(sz);
                                p.iconHiAppliedSize = sz;
                            }
                            if (p.iconHighlightImage.Visibility() != Visibility::Visible) {
                                p.iconHighlightImage.Visibility(Visibility::Visible);
                            }
                            SetTranslation(p.iconHighlightImage, p.iconGlowX - sz * 0.5f,
                                           p.iconGlowY - sz * 0.5f);
                            float maxOp = (g_settings.iconHighlightIntensity / 100.0f) *
                                          (p.isLight ? 0.30f : 0.22f);
                            wuxh::ElementCompositionPreview::GetElementVisual(p.iconHighlightImage)
                                .Opacity(p.iconGlowAlpha * maxOp);
                        } else if (p.iconHighlightImage.Visibility() != Visibility::Collapsed) {
                            p.iconHighlightImage.Visibility(Visibility::Collapsed);
                        }
                    }
                }, L"Icon hover glow");
            } else {
                p.iconGlowInit = false;
                if (p.iconGlowHost && p.iconGlowHost.Visibility() != Visibility::Collapsed) {
                    p.iconGlowHost.Visibility(Visibility::Collapsed);
                }
                if (p.iconHighlightImage && p.iconHighlightImage.Visibility() != Visibility::Collapsed) {
                    p.iconHighlightImage.Visibility(Visibility::Collapsed);
                }
            }
        }

        if (!p.closingIcons.empty()) {
            auto panel = p.panel.get();
            for (auto it = p.closingIcons.begin(); it != p.closingIcons.end();) {
                float elapsedMs =
                    std::chrono::duration<float, std::milli>(now - it->startedAt).count();
                float t = std::clamp(elapsedMs / closeDurMs, 0.0f, 1.0f);
                if (t >= 1.0f || !panel) {
                    if (panel && it->host) {
                        uint32_t index;
                        if (panel.Children().IndexOf(it->host, index)) {
                            panel.Children().RemoveAt(index);
                        }
                    }
                    it = p.closingIcons.erase(it);
                } else {
                    float e = 1.0f - (1.0f - t) * (1.0f - t);  // smooth ease-out
                    float s = 1.0f - 0.85f * e;
                    auto visual = wuxh::ElementCompositionPreview::GetElementVisual(it->host);
                    visual.CenterPoint({g_size.icon / 2, g_size.icon, 0});
                    visual.Scale({s, s, 1.0f});
                    visual.Opacity(1.0f - e);
                    SetTranslation(it->host, 0, e * g_size.icon * 0.25f);
                    settled = false;
                    ++it;
                }
            }
        }
    }

    // ---- 4. Auto-hide: the whole panel slides down ----
    float shownTarget = DockHidden() ? 0.0f : 1.0f;
    if (g_dockShown != shownTarget) {
        bool wasHidden = DockFullyHidden();
        float step = dt * 1000 / kDockSlideMs;
        g_dockShown = std::clamp(g_dockShown + (shownTarget > g_dockShown ? step : -step), 0.0f, 1.0f);
        if (DockFullyHidden() != wasHidden) ScheduleOverWindows(false);
        if (g_dockShown != shownTarget) settled = false;
    }
    if (g_dockDismissing && (g_dockShown <= 0.0f || !DockHidden())) {
        g_dockDismissing = false;
        if (g_dockShown <= 0.0f) {
            g_dockHideUntil = std::max(g_dockHideUntil, GetTickCount64() + 180);
        }
    }
    bool checkMultiMonMode = (g_settings.dockMonitorMode != DockMonitorMode::All && g_plates->size() > 1);
    HMONITOR activeMon = nullptr;
    HWND primaryTb = nullptr;
    if (checkMultiMonMode) {
        if (g_settings.dockMonitorMode == DockMonitorMode::ActiveMonitor) {
            POINT curMonPt{};
            if (GetCursorPos(&curMonPt)) activeMon = MonitorFromPoint(curMonPt, MONITOR_DEFAULTTONEAREST);
        } else if (g_settings.dockMonitorMode == DockMonitorMode::PrimaryOnly) {
            primaryTb = FindTaskbar();
        }
    }
    float slideDist = g_size.bottomGap + g_size.dockHeight + 2;
    for (auto& p : *g_plates) {
        auto panel = p.panel.get();
        if (!panel) continue;
        bool monAllowed = true;
        if (g_settings.dockMonitorMode != DockMonitorMode::All && g_plates->size() > 1) {
            HWND pw = PlateWindow(p);
            if (pw) {
                if (g_settings.dockMonitorMode == DockMonitorMode::PrimaryOnly) {
                    monAllowed = (pw == primaryTb);
                } else if (g_settings.dockMonitorMode == DockMonitorMode::ActiveMonitor && activeMon) {
                    monAllowed = (MonitorFromWindow(pw, MONITOR_DEFAULTTONEAREST) == activeMon);
                }
            }
        }
        float monTarget = monAllowed ? 1.0f : 0.0f;
        if (p.monitorShown != monTarget) {
            float mStep = dt * 1000.0f / kDockSlideMs;
            p.monitorShown = std::clamp(p.monitorShown + (monTarget > p.monitorShown ? mStep : -mStep), 0.0f, 1.0f);
            if (p.monitorShown != monTarget) settled = false;
        }
        float combined = g_dockShown * p.monitorShown;
        float eased = combined * combined * (3.0f - 2.0f * combined);
        float hideY = std::round((1.0f - eased) * slideDist);
        if (p.hideY == hideY) continue;
        SetTranslation(panel, 0, hideY);
        p.hideY = hideY;
    }

    {
        static bool s_lastWheelHidden = false;
        bool curHidden = DockHidden() || g_dragging || g_dockShown <= 0.25f;
        if (curHidden != s_lastWheelHidden) {
            s_lastWheelHidden = curHidden;
            void PublishDockHitRects();
            Try(PublishDockHitRects);
        }
    }

    // ---- 5. Liquid Glass follows the plate ----
    FollowGlass();

    // ---- 6. Label ----
    UpdateLabel(plate);

    if (settled) StopFrames();
}

// =============================================================================
// SYSTEM TRAY
// =============================================================================
// Kept at Windows' usual height, at the bottom of the taller taskbar. The hot
// corner slides it in from past the screen's right edge.

int TraySlideInMs() { return std::clamp(g_settings.traySlideSpeedMs, 80, 600); }
int TraySlideOutMs() { return std::clamp((int)std::lround(TraySlideInMs() * 1.15f), 80, 700); }

// One per taskbar. Measured whenever its size changes, as the tray fills in
// after the mod's loaded, or grows with more icons: each taskbar window is cut
// to its tray's width (see TaskbarRegion), and a stale width cuts the tray off.
struct TrayFrame {
    winrt::weak_ref<wux::FrameworkElement> element;
    bool hidden = false;        // collapsed for Hidden
    bool corner = false;        // set up for its hot corner
    bool cornerHidden = false;  // slid out of view
    int width = 0;              // in pixels, as last measured
    SIZE island{};              // its taskbar's content, in pixels: to match it to its window
    wux::FrameworkElement::SizeChanged_revoker sizeChanged;
};

// no_destroy, like the other lists of XAML objects: its revokers would run XAML
// code after XAML has shut down when Explorer exits. ResetAll destroys it.
[[clang::no_destroy]] std::optional<std::list<TrayFrame>> g_trayFrames{std::in_place};
bool g_trayRevealed = false;

// Whether its width or its taskbar's size changed.
bool MeasureTrayFrame(wux::FrameworkElement const& el, TrayFrame& t) {
    if (g_settings.tray == Show::Hidden || el.ActualWidth() <= 0) return false;
    auto root = el.XamlRoot();
    double scale = root ? root.RasterizationScale() : 1;
    int width = (int)std::lround(el.ActualWidth() * scale);
    SIZE island{};
    if (root) {
        auto size = root.Size();
        island = {(LONG)std::lround(size.Width * scale), (LONG)std::lround(size.Height * scale)};
    }
    bool changed = width != t.width || island.cx != t.island.cx || island.cy != t.island.cy;
    t.width = width;
    t.island = island;
    return changed;
}

// The widest tray, in pixels: 0 if none's been measured.
int WidestTray() {
    int widest = 0;
    if (!g_trayFrames) return widest;
    for (auto& t : *g_trayFrames) widest = std::max(widest, t.width);
    return widest;
}

// The width of the tray on a `width` x `height` taskbar window, in pixels: the
// tray whose taskbar is that size. Taskbars the same size can't be told apart,
// so it's the widest of those, as too wide only leaves a little more of the
// window showing, while too narrow cuts the tray off; with none, the widest.
int TrayWidthFor(int width, int height) {
    int matched = 0;
    if (!g_trayFrames) return matched;
    for (auto& t : *g_trayFrames) {
        if (std::abs(t.island.cx - width) <= 2 && std::abs(t.island.cy - height) <= 2) {
            matched = std::max(matched, t.width);
        }
    }
    return matched ? matched : WidestTray();
}

bool TrayShown() {
    return TrayPreviewActive() || g_settings.tray == Show::Visible ||
           (g_settings.tray == Show::HotCorner && g_trayRevealed);
}

constexpr float kTrayPlateInsetX = 4;       // the background, in from the tray's items
constexpr float kTrayPlateInsetY = 4;       // and its row, less Tray Padding (see TrayOffset)
constexpr float kTrayLeftExtra = 4;         // more room on the left, where the first item
                                            // (often the ^ button) draws right to its edge
constexpr float kTrayEdgeGap = 6;           // clean default breathing room from the screen edge

bool TrayIsLeftSide() {
    auto a = g_settings.trayAnchor;
    return a == TrayAnchor::BottomLeft || a == TrayAnchor::Left || a == TrayAnchor::TopLeft;
}

wux::VerticalAlignment TrayVerticalAlignment() {
    auto a = g_settings.trayAnchor;
    if (a == TrayAnchor::TopLeft || a == TrayAnchor::TopRight) return wux::VerticalAlignment::Top;
    if (a == TrayAnchor::Left || a == TrayAnchor::Right) return wux::VerticalAlignment::Center;
    return wux::VerticalAlignment::Bottom;
}

// Separate Horizontal/Vertical padding + user position offsets clamped safely relative to anchor.
float TrayMarginLeft() {
    return TrayIsLeftSide()
               ? std::max(0.0f, (float)g_settings.trayPaddingX + kTrayEdgeGap + (float)g_settings.trayOffsetX)
               : 0.0f;
}
float TrayMarginRight() {
    return TrayIsLeftSide()
               ? 0.0f
               : std::max(0.0f, (float)g_settings.trayPaddingX + kTrayEdgeGap - (float)g_settings.trayOffsetX);
}
float TrayMarginTop() {
    auto va = TrayVerticalAlignment();
    if (va == wux::VerticalAlignment::Top) {
        return std::max(0.0f, (float)g_settings.trayPaddingY - (float)g_settings.trayOffsetY);
    }
    if (va == wux::VerticalAlignment::Center) {
        return std::max(0.0f, -(float)g_settings.trayOffsetY);
    }
    return 0.0f;
}
float TrayMarginBottom() {
    auto va = TrayVerticalAlignment();
    if (va == wux::VerticalAlignment::Bottom) {
        return std::max(0.0f, (float)g_settings.trayPaddingY + (float)g_settings.trayOffsetY);
    }
    if (va == wux::VerticalAlignment::Center) {
        return std::max(0.0f, (float)g_settings.trayOffsetY);
    }
    return 0.0f;
}

// How far the tray's background reaches past its row, above and to the left.
float TrayPlateAbove() { return std::max(0.0f, (float)g_settings.trayPaddingY - kTrayPlateInsetY); }
float TrayPlateLeft() {
    return std::max(0.0f, (float)g_settings.trayPaddingX + kTrayLeftExtra - kTrayPlateInsetX);
}

// How far vertically the tray occupies from its anchored edge.
double TrayRowSpan() {
    float padV = (TrayVerticalAlignment() == wux::VerticalAlignment::Top) ? TrayMarginTop()
                                                                          : TrayMarginBottom();
    return kStockTaskbarHeight + padV + TrayPlateAbove();
}

void FixTrayRow(wux::FrameworkElement const& row) {
    Track(row, wux::FrameworkElement::HeightProperty());
    Track(row, wux::FrameworkElement::HorizontalAlignmentProperty());
    Track(row, wux::FrameworkElement::VerticalAlignmentProperty());
    Track(row, wux::FrameworkElement::MarginProperty());
    if (row.Height() != kStockTaskbarHeight) row.Height(kStockTaskbarHeight);
    auto wantHA = TrayIsLeftSide() ? wux::HorizontalAlignment::Left : wux::HorizontalAlignment::Right;
    if (row.HorizontalAlignment() != wantHA) row.HorizontalAlignment(wantHA);
    auto wantVA = TrayVerticalAlignment();
    if (row.VerticalAlignment() != wantVA) row.VerticalAlignment(wantVA);

    double maxOffsetX = 400.0;
    if (auto xr = row.XamlRoot()) {
        double rootW = xr.Size().Width;
        double trayW = row.ActualWidth() > 0 ? row.ActualWidth() : 200.0;
        if (rootW > trayW + 16.0) maxOffsetX = rootW - trayW - 16.0;
    }
    double wantL = std::min((double)TrayMarginLeft(), maxOffsetX);
    double wantR = std::min((double)TrayMarginRight(), maxOffsetX);
    double wantT = TrayMarginTop();
    double wantB = TrayMarginBottom();
    auto margin = row.Margin();
    if (margin.Left != wantL || margin.Top != wantT || margin.Right != wantR || margin.Bottom != wantB) {
        row.Margin({wantL, wantT, wantR, wantB});
    }
}

// How far past the tray's own edge its background and shadows reach, so a
// hidden tray is slid wholly past the screen's edge.
constexpr float kTrayOffscreenMargin = 48;

// A plain slide over the anchored screen edge, with no fade. In: eases to a stop.
// Out: picks up speed.
void SlideTray(wux::FrameworkElement const& el, bool hidden, bool animate) {
    auto visual = wuxh::ElementCompositionPreview::GetElementVisual(el);
    wuxh::ElementCompositionPreview::SetIsTranslationEnabled(el, true);
    float dir = TrayIsLeftSide() ? -1.0f : 1.0f;
    float x = hidden ? dir * ((float)el.ActualWidth() + TrayPlateLeft() + kTrayOffscreenMargin) : 0.0f;
    visual.StopAnimation(L"Opacity");  // as faded by earlier versions
    if (visual.Opacity() != 1) visual.Opacity(1);
    if (!animate) {
        visual.StopAnimation(L"Translation.X");
        SetTranslation(el, x);
        return;
    }
    auto compositor = visual.Compositor();
    auto slide = compositor.CreateScalarKeyFrameAnimation();
    auto ease = hidden ? compositor.CreateCubicBezierEasingFunction({0.45f, 0.0f}, {0.6f, 1.0f})
                       : compositor.CreateCubicBezierEasingFunction({0.2f, 0.9f}, {0.3f, 1.0f});
    slide.InsertKeyFrame(1.0f, x, ease);
    slide.Duration(std::chrono::milliseconds(hidden ? TraySlideOutMs() : TraySlideInMs()));
    visual.StartAnimation(L"Translation.X", slide);
}

void ResetTraySlide(wux::FrameworkElement const& el) {
    SlideTray(el, false, false);
    wuxh::ElementCompositionPreview::SetIsTranslationEnabled(el, false);
}

void ApplyTrayVisibility(wux::FrameworkElement const& el, TrayFrame& t) {
    auto show = g_settings.tray;
    bool previewing = TrayPreviewActive();
    auto hitTest = wux::UIElement::IsHitTestVisibleProperty();

    if (show == Show::Hidden && !previewing) {
        t.hidden = true;
        if (el.Visibility() != Visibility::Collapsed) el.Visibility(Visibility::Collapsed);
    } else if (t.hidden) {
        t.hidden = false;
        PutBack(el, wux::UIElement::VisibilityProperty());
    }

    if (show == Show::HotCorner) {
        bool hide = !g_trayRevealed && !previewing;
        if (!t.corner || hide != t.cornerHidden) {
            SlideTray(el, hide, t.corner);  // starts out of view without sliding
            t.corner = true;
            t.cornerHidden = hide;
        }
        if (!hide) PutBack(el, hitTest);
        else if (el.IsHitTestVisible()) el.IsHitTestVisible(false);  // clicks go through
    } else if (t.corner) {
        t.corner = false;
        ResetTraySlide(el);
        PutBack(el, hitTest);
    }

    if (!g_unloading && MeasureTrayFrame(el, t)) ScheduleOverWindows(false);  // the clip
}

void ApplyTrayFrame(wux::FrameworkElement const& el) {
    if (!g_trayFrames) return;
    for (auto& t : *g_trayFrames) {
        if (t.element.get() == el) return ApplyTrayVisibility(el, t);
    }
}

void PublishTrayScreenRects();

void ApplyTrayFrames() {
    if (!g_trayFrames) return;
    for (auto& t : *g_trayFrames) {
        if (auto el = t.element.get()) Try([&] { ApplyTrayVisibility(el, t); });
    }
    PublishTrayScreenRects();
}

void FixTrayFrame(wux::FrameworkElement const& el) {
    if (!g_trayFrames) return;
    g_trayFrames->remove_if([](TrayFrame const& t) { return !t.element.get(); });
    if (std::none_of(g_trayFrames->begin(), g_trayFrames->end(),
                     [&](TrayFrame const& t) { return t.element.get() == el; })) {
        auto& t = g_trayFrames->emplace_back();
        t.element = winrt::make_weak(el);
        t.sizeChanged = el.SizeChanged(
            winrt::auto_revoke,
            [](wf::IInspectable const& sender, wux::SizeChangedEventArgs const&) {
                if (g_unloading || !g_trayFrames) return;
                Try([&] {
                    auto el = sender.try_as<wux::FrameworkElement>();
                    for (auto& t : *g_trayFrames) {
                        if (!el || t.element.get() != el) continue;
                        if (MeasureTrayFrame(el, t)) {
                            ScheduleOverWindows(false);  // the clip
                            // Tray width changes (e.g., Windows Mic privacy icon appearing) shift the centered icon row!
                            // Re-measure immediately in-place so Start/Folders/Calendar/Trash stay locked to apps with zero 1-frame shift!
                            auto snapEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(220);
                            if (g_plates) {
                                for (auto& pl : *g_plates) {
                                    pl.snapUntil = snapEnd;
                                    Try([&] { MeasurePlate(pl); });
                                }
                            }
                            MarkPlatesDirty();
                        }
                        return;
                    }
                }, L"Tray size");
            });
        Track(el, wux::UIElement::VisibilityProperty(), ApplyTrayFrame);
        Track(el, wux::UIElement::IsHitTestVisibleProperty());
    }
    // Align SystemTrayFrame across its parent Grid so Left/Bottom-Left/Top-Left anchors work cleanly.
    Try([&] {
        Track(el, wux::FrameworkElement::HorizontalAlignmentProperty());
        auto wantHA = TrayIsLeftSide() ? wux::HorizontalAlignment::Left : wux::HorizontalAlignment::Right;
        if (el.HorizontalAlignment() != wantHA) el.HorizontalAlignment(wantHA);
        if (auto parent = wuxm::VisualTreeHelper::GetParent(el).try_as<wuxc::Grid>()) {
            int cols = (int)parent.ColumnDefinitions().Size();
            if (cols > 1) {
                if (TrayIsLeftSide()) {
                    Track(el, wuxc::Grid::ColumnProperty());
                    Track(el, wuxc::Grid::ColumnSpanProperty());
                    if (wuxc::Grid::GetColumn(el) != 0) wuxc::Grid::SetColumn(el, 0);
                    if (wuxc::Grid::GetColumnSpan(el) != cols) wuxc::Grid::SetColumnSpan(el, cols);
                } else {
                    if (FindOverride(el, wuxc::Grid::ColumnProperty())) {
                        Release(el, wuxc::Grid::ColumnProperty());
                    }
                    if (FindOverride(el, wuxc::Grid::ColumnSpanProperty())) {
                        Release(el, wuxc::Grid::ColumnSpanProperty());
                    }
                }
            }
        }
    });
    ApplyTrayFrame(el);
}

