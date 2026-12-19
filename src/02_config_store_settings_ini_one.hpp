// =============================================================================
// CONFIG STORE (settings.ini + one-time Windhawk auto-import)
// =============================================================================

std::mutex g_cfgMutex;
std::unordered_map<std::wstring, std::wstring> g_cfg;
bool g_cfgLoaded = false;
std::atomic<bool> g_rightClickMenu = true;
bool g_lastOpenSettingsFlag = false;
bool g_lastResetSettingsFlag = false;

std::wstring ConfigDirPath() {
    WCHAR buf[MAX_PATH * 2]{};
    DWORD n = ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", buf, ARRAYSIZE(buf));
    std::wstring base = (n > 1 && n < ARRAYSIZE(buf)) ? std::wstring(buf, n - 1) : L"C:\\Temp";
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    return base + L"\\MacShell";
}

std::wstring ConfigFilePath() {
    return ConfigDirPath() + L"\\settings.ini";
}

std::string WideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), len);
    return out;
}

void PopulateDefaultConfig(std::unordered_map<std::wstring, std::wstring>& m) {
    m.clear();
    m[L"ui.theme"] = L"lightGlass";
    m[L"ui.powerSaver"] = L"0";
    m[L"ui.powerSaverTheme"] = L"auto";
    m[L"ui.powerSaverThreshold"] = L"20";
    m[L"ui.accent"] = L"blue";
    m[L"ui.glassControlsBlur"] = L"1";
    m[L"ui.glassControlsOpacity"] = L"55";
    m[L"ui.glassEngine"] = L"live";
    m[L"ui.glassCardOpacity"] = L"45";
    m[L"ui.glassBackground"] = L"sync";
    m[L"ui.glassCustomColor"] = L"#333333";
    m[L"ui.glassOpacity"] = L"15";
    m[L"ui.glassBlur"] = L"10";
    m[L"ui.glassCapBrightness"] = L"1";
    m[L"ui.glassBrightnessLimit"] = L"80";
    m[L"ui.glassBorder"] = L"mac";
    m[L"ui.glassBorderColor"] = L"#FFFFFF";
    m[L"ui.glassBorderWidth"] = L"1";
    m[L"ui.glassBorderOpacity"] = L"100";
    m[L"ui.glassEdgeStyle"] = L"off";
    m[L"ui.glassEdgeDepth"] = L"17";
    m[L"ui.glassEdgeStrength"] = L"120";
    m[L"ui.glassLiquidBlur"] = L"3";
    m[L"ui.rememberScroll"] = L"1";
    m[L"ui.focusSearchOnOpen"] = L"0";
    m[L"ui.glassGlowDirection"] = L"vertical";
    m[L"ui.glassGlowSpread"] = L"8";
    m[L"ui.glassGlowOpacity"] = L"63";
    m[L"ui.glassGlowColor"] = L"";
    m[L"ui.showInScreenshots"] = L"1";
    // Global Master Surface Style (driven by Preferences -> Appearance)
    m[L"global.background"] = L"light";
    m[L"global.customColor"] = L"#333333";
    m[L"global.opacity"] = L"15";
    m[L"global.blur"] = L"10";
    m[L"global.capBrightness"] = L"1";
    m[L"global.brightnessLimit"] = L"80";
    m[L"global.border"] = L"mac";
    m[L"global.borderColor"] = L"#FFFFFF";
    m[L"global.borderWidth"] = L"1";
    m[L"global.borderOpacity"] = L"100";

    m[L"ui.bgImageSource"] = L"sync";
    m[L"ui.bgImage"] = L"";
    m[L"ui.bgImageMode"] = L"seeThrough";
    m[L"ui.bgImageOpacity"] = L"60";
    m[L"ui.bgImageBackdropBlur"] = L"1";
    m[L"ui.bgImageBackdropBlurAmount"] = L"16";
    m[L"ui.bgImageBlur"] = L"6";
    m[L"ui.bgImageCropX"] = L"500";
    m[L"ui.bgImageCropY"] = L"500";
    m[L"ui.bgImageCropZoom"] = L"100";
    m[L"ui.bgImageKeepTint"] = L"1";
    // All-in-One Master Background Image (applies to every surface set to Sync)
    m[L"all.bgImage"] = L"";
    m[L"all.bgImageMode"] = L"seeThrough";
    m[L"all.bgImageOpacity"] = L"65";
    m[L"all.bgImageBackdropBlur"] = L"1";
    m[L"all.bgImageBackdropBlurAmount"] = L"16";
    m[L"all.bgImageBlur"] = L"0";
    m[L"all.bgImageCropX"] = L"500";
    m[L"all.bgImageCropY"] = L"500";
    m[L"all.bgImageCropZoom"] = L"100";
    m[L"all.bgImageKeepTint"] = L"1";

    // dockSize
    m[L"dockSize.enabled"] = L"1";
    m[L"dockSize.size"] = L"70";
    m[L"dockSize.iconSpacing"] = L"12";
    m[L"dockSize.paddingHorizontal"] = L"13";
    m[L"dockSize.paddingVertical"] = L"12";
    m[L"dockSize.magnification"] = L"60";
    m[L"dockSize.magnificationRange"] = L"55";
    m[L"dockSize.animationSpeed"] = L"100";
    m[L"dockSize.autoHide"] = L"hybrid";
    m[L"dockSize.fullDockBehavior"] = L"hybrid";
    m[L"dockSize.magCurve"] = L"bell";
    m[L"dockSize.monitorMode"] = L"all";
    m[L"dockSize.showInScreenshots"] = L"1";
    m[L"dockSize.offsetX"] = L"0";
    m[L"dockSize.offsetY"] = L"0";

    // dockColor
    m[L"dockColor.background"] = L"sync";
    m[L"dockColor.customColor"] = L"#333333";
    m[L"dockColor.chameleon"] = L"0";
    m[L"dockColor.chameleonStrength"] = L"55";
    m[L"dockColor.glassTint"] = L"0";
    m[L"dockColor.glassTintColor"] = L"#4A90E2";
    m[L"dockColor.glassTintStrength"] = L"40";
    m[L"dockColor.opacity"] = L"15";
    m[L"dockColor.blur"] = L"10";
    m[L"dockColor.capBrightness"] = L"1";
    m[L"dockColor.brightnessLimit"] = L"80";
    m[L"dockColor.border"] = L"mac";
    m[L"dockColor.borderColor"] = L"#FFFFFF";
    m[L"dockColor.borderWidth"] = L"1";
    m[L"dockColor.borderOpacity"] = L"100";
    m[L"dockColor.bgImageSource"] = L"sync";
    m[L"dockColor.bgImage"] = L"";
    m[L"dockColor.bgImageMode"] = L"seeThrough";
    m[L"dockColor.bgImageBackdropBlur"] = L"1";
    m[L"dockColor.bgImageBackdropBlurAmount"] = L"16";
    m[L"dockColor.bgImageOpacity"] = L"70";
    m[L"dockColor.bgImageBlur"] = L"0";
    m[L"dockColor.bgImageCropX"] = L"500";
    m[L"dockColor.bgImageCropY"] = L"500";
    m[L"dockColor.bgImageCropZoom"] = L"100";
    m[L"dockColor.bgImageKeepTint"] = L"1";

    // dockItems
    m[L"dockItems.hideStart"] = L"1";
    m[L"dockItems.explorerFirst"] = L"1";
    m[L"dockItems.recycleBin"] = L"1";
    m[L"dockItems.allowMoveStartTrash"] = L"0";
    m[L"dockItems.startPos"] = L"left";
    m[L"dockItems.startSlot"] = L"1";
    m[L"dockItems.startOrder"] = L"-10";
    m[L"dockItems.trashPos"] = L"right";
    m[L"dockItems.trashSlot"] = L"1";
    m[L"dockItems.trashOrder"] = L"900";
    m[L"dockItems.tooltips"] = L"1";
    m[L"dockItems.hideStartTooltip"] = L"1";
    m[L"dockItems.hideJumpListHeaders"] = L"1";
    m[L"dockItems.previews"] = L"0";
    m[L"dockItems.indicators"] = L"mac";
    m[L"dockItems.badges"] = L"redDot";
    m[L"dockItems.badgeStyleOverlays"] = L"1";
    m[L"dockItems.progressStyle"] = L"mac";
    m[L"dockItems.keepIconsStill"] = L"0";
    m[L"dockItems.launchBounce"] = L"1";
    for (size_t fi = 0; fi < kDefaultFolderStackSlots; ++fi) {
        PopulateFolderSlotDefaults(m, fi);
    }
    m[L"dockItems.trayAppsView"] = L"fan";
    m[L"dockItems.trayAppsNamesMode"] = L"sync";
    m[L"dockItems.trayAppsCustomIcons"] = L"1";
    m[L"dockItems.folderStackAnim"] = L"spring";
    m[L"dockItems.folderStackAnimSpeed"] = L"100";
    m[L"dockItems.folderStackIconStyle"] = L"pack";
    m[L"dockItems.folderStackNamesMode"] = L"always";
    m[L"dockItems.folderStackHideNames"] = L"0";
    m[L"dockItems.folderStackHideListTags"] = L"0";
    m[L"dockItems.folderStackCloseOnDesktop"] = L"1";
    m[L"dockItems.folderStackCustomSize"] = L"0";
    m[L"dockItems.folderStackWidth"] = L"480";
    m[L"dockItems.folderStackHeight"] = L"400";
    m[L"dockItems.folderStackOffsetX"] = L"0";
    m[L"dockItems.folderStackOffsetY"] = L"0";
    m[L"dockItems.folderStackItemIcons"] = L"";
    m[L"dockItems.folderStackItemNames"] = L"";
    // Sort keys initialized via PopulateFolderSlotDefaults for all active slots
    m[L"dockItems.folderVariant"] = L"contrast";
    m[L"dockItems.widgetVariant"] = L"contrast";
    m[L"dockItems.widgetClock24h"] = L"0";
    m[L"dockItems.weatherCity"] = L"";
    m[L"dockItems.weatherUnit"] = L"c";
    for (size_t wi = 1; wi <= kMaxLiveWidgets; ++wi) {
        std::wstring pfx = L"dockItems.widget" + std::to_wstring(wi);
        m[pfx + L".type"] = L"off";
        m[pfx + L".pos"] = L"right";
        m[pfx + L".slot"] = L"3";
        m[pfx + L".order"] = std::to_wstring(10 + (int)wi - 1);
        m[pfx + L".app"] = L"";
    }
    m[L"dockItems.highResIcons"] = L"1";
    m[L"dockItems.dividerAfterExplorer"] = L"0";
    m[L"dockItems.dividerBeforeTrash"] = L"1";
    m[L"dockItems.dividers"] = L"";
    m[L"dockItems.squircleIcons"] = L"1";
    m[L"dockItems.tileBackground"] = L"1";
    m[L"dockItems.iconRoundness"] = L"46";
    m[L"dockItems.squircleColor"] = L"auto";
    m[L"dockItems.squircleCustomColor"] = L"#FFFFFF";
    m[L"dockItems.squircleBorder"] = L"mac";
    m[L"dockItems.squircleBorderStrength"] = L"28";
    m[L"dockItems.squircleGloss"] = L"15";
    m[L"dockItems.squircleGlow"] = L"35";
    m[L"dockItems.squircleBorderOnFull"] = L"1";

    // customIcons
    m[L"customIcons.iconPackFolder"] = L"";
    m[L"customIcons.iconPackFolderDark"] = L"";
    m[L"customIcons.iconPackAliases"] = L"";
    m[L"customIcons.autoLoadSystemIcons"] = L"1";
    m[L"customIcons.packRoundness"] = L"off";
    m[L"customIcons.iconPackBorder"] = L"0";
    m[L"customIcons.autoNormalizeSize"] = L"1";
    m[L"customIcons.manualResize"] = L"0";
    m[L"customIcons.iconPackMargins"] = L"0";
    m[L"customIcons.finderPath"] = L"";
    m[L"customIcons.finderDarkPath"] = L"";
    m[L"customIcons.finderBorder"] = L"0";
    m[L"customIcons.finderMargins"] = L"0";
    m[L"customIcons.startPath"] = L"";
    m[L"customIcons.startDarkPath"] = L"";
    m[L"customIcons.startBorder"] = L"0";
    m[L"customIcons.startMargins"] = L"0";
    m[L"customIcons.trashEmptyPath"] = L"";
    m[L"customIcons.trashEmptyDarkPath"] = L"";
    m[L"customIcons.trashEmptyMargins"] = L"0";
    m[L"customIcons.trashFullPath"] = L"";
    m[L"customIcons.trashFullDarkPath"] = L"";
    m[L"customIcons.trashFullMargins"] = L"0";
    m[L"customIcons.trashBorder"] = L"0";

    // trayColor
    m[L"trayColor.visibility"] = L"visible";
    m[L"trayColor.position"] = L"bottomRight";
    m[L"trayColor.styleOverflow"] = L"1";
    m[L"trayColor.hideTooltips"] = L"1";
    m[L"trayColor.paddingX"] = L"9";
    m[L"trayColor.paddingY"] = L"9";
    m[L"trayColor.offsetX"] = L"0";
    m[L"trayColor.offsetY"] = L"0";
    m[L"trayColor.roundness"] = L"84";
    m[L"trayColor.capBrightness"] = L"1";
    m[L"trayColor.brightnessLimit"] = L"80";
    m[L"trayColor.shadow"] = L"1";
    m[L"trayColor.shadowColor"] = L"";
    m[L"trayColor.shadowOpacity"] = L"60";
    m[L"trayColor.shadowBlur"] = L"6";
    m[L"trayColor.shadowOffsetX"] = L"0";
    m[L"trayColor.shadowOffsetY"] = L"1";
    m[L"trayColor.background"] = L"sync";
    m[L"trayColor.customColor"] = L"#333333";
    m[L"trayColor.opacity"] = L"15";
    m[L"trayColor.blur"] = L"10";
    m[L"trayColor.border"] = L"mac";
    m[L"trayColor.borderColor"] = L"#FFFFFF";
    m[L"trayColor.borderWidth"] = L"1";
    m[L"trayColor.borderOpacity"] = L"100";
    m[L"trayColor.glassEdgeStyle"] = L"off";
    m[L"trayColor.glassEdgeDepth"] = L"17";
    m[L"trayColor.glassEdgeStrength"] = L"120";
    m[L"trayColor.glassBlur"] = L"3";
    m[L"trayColor.bgImageSource"] = L"sync";
    m[L"trayColor.bgImage"] = L"";
    m[L"trayColor.bgImageMode"] = L"seeThrough";
    m[L"trayColor.bgImageBackdropBlur"] = L"1";
    m[L"trayColor.bgImageBackdropBlurAmount"] = L"16";
    m[L"trayColor.bgImageOpacity"] = L"70";
    m[L"trayColor.bgImageBlur"] = L"0";
    m[L"trayColor.bgImageCropX"] = L"500";
    m[L"trayColor.bgImageCropY"] = L"500";
    m[L"trayColor.bgImageCropZoom"] = L"100";
    m[L"trayColor.bgImageKeepTint"] = L"1";

    // switcherColor (Alt+Tab & Task View)
    m[L"switcherColor.enabled"] = L"1";
    m[L"switcherColor.previewEnabled"] = L"1";
    m[L"switcherColor.taskViewBgEnabled"] = L"1";
    m[L"switcherColor.cardStyle"] = L"sync";
    m[L"switcherColor.cardColor"] = L"#2A2C34";
    m[L"switcherColor.cardOpacity"] = L"82";
    m[L"switcherColor.cardRoundness"] = L"8";
    m[L"switcherColor.cardBorderMode"] = L"accent";
    m[L"switcherColor.cardBorderStyle"] = L"liquidGlass";
    m[L"switcherColor.cardBorderThickness"] = L"3";
    m[L"switcherColor.cardBorderColor"] = L"#0078D4";
    m[L"switcherColor.cardBorderColor2"] = L"";
    m[L"switcherColor.cardBgImageSource"] = L"none";
    m[L"switcherColor.cardBgImage"] = L"";
    m[L"switcherColor.cardBgImageMode"] = L"seeThrough";
    m[L"switcherColor.cardBgImageOpacity"] = L"82";
    m[L"switcherColor.cardBgImageBlur"] = L"0";
    m[L"switcherColor.cardBgImageCropX"] = L"500";
    m[L"switcherColor.cardBgImageCropY"] = L"500";
    m[L"switcherColor.cardBgImageCropZoom"] = L"100";
    m[L"switcherColor.cardBgImageKeepTint"] = L"1";
    m[L"switcherColor.capBrightness"] = L"1";
    m[L"switcherColor.brightnessLimit"] = L"80";
    m[L"switcherColor.background"] = L"sync";
    m[L"switcherColor.customColor"] = L"#333333";
    m[L"switcherColor.opacity"] = L"25";
    m[L"switcherColor.blur"] = L"15";
    m[L"switcherColor.border"] = L"mac";
    m[L"switcherColor.borderColor"] = L"#FFFFFF";
    m[L"switcherColor.borderWidth"] = L"1";
    m[L"switcherColor.borderOpacity"] = L"100";
    m[L"switcherColor.glassEdgeStyle"] = L"off";
    m[L"switcherColor.glassEdgeDepth"] = L"17";
    m[L"switcherColor.glassEdgeStrength"] = L"120";
    m[L"switcherColor.glassBlur"] = L"3";
    m[L"switcherColor.showInScreenshots"] = L"1";
    m[L"switcherColor.bgImageSource"] = L"sync";
    m[L"switcherColor.bgImage"] = L"";
    m[L"switcherColor.bgImageMode"] = L"seeThrough";
    m[L"switcherColor.bgImageBackdropBlur"] = L"1";
    m[L"switcherColor.bgImageBackdropBlurAmount"] = L"16";
    m[L"switcherColor.bgImageOpacity"] = L"70";
    m[L"switcherColor.bgImageBlur"] = L"0";
    m[L"switcherColor.bgImageCropX"] = L"500";
    m[L"switcherColor.bgImageCropY"] = L"500";
    m[L"switcherColor.bgImageCropZoom"] = L"100";
    m[L"switcherColor.bgImageKeepTint"] = L"1";

    // previewColor (Hover Window Previews)
    m[L"previewColor.capBrightness"] = L"1";
    m[L"previewColor.brightnessLimit"] = L"80";
    m[L"previewColor.background"] = L"sync";
    m[L"previewColor.customColor"] = L"#333333";
    m[L"previewColor.opacity"] = L"25";
    m[L"previewColor.blur"] = L"15";
    m[L"previewColor.border"] = L"mac";
    m[L"previewColor.borderColor"] = L"#FFFFFF";
    m[L"previewColor.borderWidth"] = L"1";
    m[L"previewColor.borderOpacity"] = L"100";
    m[L"previewColor.glassEdgeStyle"] = L"off";
    m[L"previewColor.glassEdgeDepth"] = L"17";
    m[L"previewColor.glassEdgeStrength"] = L"120";
    m[L"previewColor.glassBlur"] = L"3";
    m[L"previewColor.bgImageSource"] = L"sync";
    m[L"previewColor.bgImage"] = L"";
    m[L"previewColor.bgImageMode"] = L"seeThrough";
    m[L"previewColor.bgImageBackdropBlur"] = L"1";
    m[L"previewColor.bgImageBackdropBlurAmount"] = L"16";
    m[L"previewColor.bgImageOpacity"] = L"70";
    m[L"previewColor.bgImageBlur"] = L"0";
    m[L"previewColor.bgImageCropX"] = L"500";
    m[L"previewColor.bgImageCropY"] = L"500";
    m[L"previewColor.bgImageCropZoom"] = L"100";
    m[L"previewColor.bgImageKeepTint"] = L"1";

    // menuColor (Dock Menus, Recycle Bin Menu, Taskbar Flyouts & App Jump Lists)
    m[L"menuColor.enabled"] = L"1";
    m[L"menuColor.blurWin32Menus"] = L"1";
    m[L"menuColor.win32AccentHover"] = L"1";
    m[L"menuColor.capBrightness"] = L"1";
    m[L"menuColor.brightnessLimit"] = L"80";
    m[L"menuColor.background"] = L"sync";
    m[L"menuColor.customColor"] = L"#333333";
    m[L"menuColor.opacity"] = L"25";
    m[L"menuColor.blur"] = L"15";
    m[L"menuColor.border"] = L"mac";
    m[L"menuColor.borderColor"] = L"#FFFFFF";
    m[L"menuColor.borderWidth"] = L"1";
    m[L"menuColor.borderOpacity"] = L"100";
    m[L"menuColor.showInScreenshots"] = L"1";
    m[L"menuColor.bgImageSource"] = L"sync";
    m[L"menuColor.bgImage"] = L"";
    m[L"menuColor.bgImageMode"] = L"seeThrough";
    m[L"menuColor.bgImageBackdropBlur"] = L"1";
    m[L"menuColor.bgImageBackdropBlurAmount"] = L"16";
    m[L"menuColor.bgImageOpacity"] = L"70";
    m[L"menuColor.bgImageBlur"] = L"0";
    m[L"menuColor.bgImageCropX"] = L"500";
    m[L"menuColor.bgImageCropY"] = L"500";
    m[L"menuColor.bgImageCropZoom"] = L"100";
    m[L"menuColor.bgImageKeepTint"] = L"1";

    // stackColor (Dock Folder Stack Popups: Grid, List & Fan)
    m[L"stackColor.background"] = L"sync";
    m[L"stackColor.customColor"] = L"#333333";
    m[L"stackColor.glassEdge"] = L"sync";
    m[L"stackColor.topCapMode"] = L"off";
    m[L"stackColor.topCapColor"] = L"#101626";
    m[L"stackColor.blurTintMode"] = L"sync";
    m[L"stackColor.blurTintColor"] = L"#4A90E2";
    m[L"stackColor.blurTintStrength"] = L"35";
    m[L"stackColor.opacity"] = L"25";
    m[L"stackColor.blur"] = L"15";
    m[L"stackColor.capBrightness"] = L"1";
    m[L"stackColor.brightnessLimit"] = L"80";
    m[L"stackColor.border"] = L"mac";
    m[L"stackColor.borderColor"] = L"#FFFFFF";
    m[L"stackColor.borderWidth"] = L"1";
    m[L"stackColor.borderOpacity"] = L"100";
    m[L"stackColor.bgImageSource"] = L"sync";
    m[L"stackColor.bgImage"] = L"";
    m[L"stackColor.bgImageMode"] = L"seeThrough";
    m[L"stackColor.bgImageBackdropBlur"] = L"1";
    m[L"stackColor.bgImageBackdropBlurAmount"] = L"16";
    m[L"stackColor.bgImageOpacity"] = L"70";
    m[L"stackColor.bgImageBlur"] = L"0";
    m[L"stackColor.bgImageCropX"] = L"500";
    m[L"stackColor.bgImageCropY"] = L"500";
    m[L"stackColor.bgImageCropZoom"] = L"100";
    m[L"stackColor.bgImageKeepTint"] = L"1";

    // spotlightColor (Spotlight Search, Browse, Apps Grid & AI Card)
    m[L"spotlightColor.background"] = L"sync";
    m[L"spotlightColor.customColor"] = L"#22242C";
    m[L"spotlightColor.glassEdge"] = L"sync";
    m[L"spotlightColor.topCapMode"] = L"default";
    m[L"spotlightColor.topCapColor"] = L"#101626";
    m[L"spotlightColor.topCapOpacity"] = L"86";
    m[L"spotlightColor.gridTopCap"] = L"0";
    m[L"spotlightColor.blurTintMode"] = L"sync";
    m[L"spotlightColor.blurTintColor"] = L"#4A90E2";
    m[L"spotlightColor.blurTintStrength"] = L"35";
    m[L"spotlightColor.opacity"] = L"32";
    m[L"spotlightColor.blur"] = L"22";
    m[L"spotlightColor.capBrightness"] = L"1";
    m[L"spotlightColor.brightnessLimit"] = L"80";
    m[L"spotlightColor.border"] = L"mac";
    m[L"spotlightColor.borderColor"] = L"#FFFFFF";
    m[L"spotlightColor.borderWidth"] = L"1";
    m[L"spotlightColor.borderOpacity"] = L"100";
    m[L"spotlightColor.barBgImageSource"] = L"sync";
    m[L"spotlightColor.barBgImage"] = L"";
    m[L"spotlightColor.barBgImageMode"] = L"seeThrough";
    m[L"spotlightColor.barBgImageBackdropBlur"] = L"1";
    m[L"spotlightColor.barBgImageBackdropBlurAmount"] = L"16";
    m[L"spotlightColor.barBgImageOpacity"] = L"70";
    m[L"spotlightColor.barBgImageBlur"] = L"0";
    m[L"spotlightColor.barBgImageCropX"] = L"500";
    m[L"spotlightColor.barBgImageCropY"] = L"500";
    m[L"spotlightColor.barBgImageCropZoom"] = L"100";
    m[L"spotlightColor.barBgImageKeepTint"] = L"1";
    m[L"spotlightColor.bgImageSource"] = L"sync";
    m[L"spotlightColor.bgImage"] = L"";
    m[L"spotlightColor.bgImageMode"] = L"seeThrough";
    m[L"spotlightColor.bgImageBackdropBlur"] = L"1";
    m[L"spotlightColor.bgImageBackdropBlurAmount"] = L"16";
    m[L"spotlightColor.bgImageOpacity"] = L"70";
    m[L"spotlightColor.bgImageBlur"] = L"0";
    m[L"spotlightColor.bgImageCropX"] = L"500";
    m[L"spotlightColor.bgImageCropY"] = L"500";
    m[L"spotlightColor.bgImageCropZoom"] = L"100";
    m[L"spotlightColor.bgImageKeepTint"] = L"1";

    // hotCorners
    m[L"hotCorners.topLeft"] = L"off";
    m[L"hotCorners.topLeftCmd"] = L"";
    m[L"hotCorners.topRight"] = L"off";
    m[L"hotCorners.topRightCmd"] = L"";
    m[L"hotCorners.bottomLeft"] = L"taskView";
    m[L"hotCorners.bottomLeftCmd"] = L"";
    m[L"hotCorners.bottomRightAction"] = L"off";
    m[L"hotCorners.bottomRightCmd"] = L"";
    m[L"hotCorners.trayHideDelayMs"] = L"500";
    m[L"hotCorners.traySlideSpeedMs"] = L"280";
    m[L"hotCorners.delayMs"] = L"0";

    // liquidGlass
    m[L"liquidGlass.edgeStyle"] = L"off";
    m[L"liquidGlass.edgeDepth"] = L"17";
    m[L"liquidGlass.edgeStrength"] = L"120";
    m[L"liquidGlass.blur"] = L"3";
    m[L"liquidGlass.dispersion"] = L"20";
    m[L"liquidGlass.vibrancy"] = L"118";
    m[L"liquidGlass.grain"] = L"4";
    m[L"liquidGlass.caustic"] = L"1";
    m[L"liquidGlass.causticIntensity"] = L"100";
    m[L"liquidGlass.ripple"] = L"0";

    // additional
    m[L"additional.hoverGlowEnabled"] = L"1";
    m[L"additional.hoverGlowColorMode"] = L"auto";
    m[L"additional.hoverGlowColor"] = L"#FFFFFF";
    m[L"additional.hoverGlowIntensity"] = L"55";
    m[L"additional.hoverGlowSpread"] = L"120";
    m[L"additional.iconHaloEnabled"] = L"1";
    m[L"additional.iconHaloColorMode"] = L"sync";
    m[L"additional.iconHaloColor"] = L"#FFFFFF";
    m[L"additional.iconHaloIntensity"] = L"55";
    m[L"additional.iconHaloSpread"] = L"115";
    m[L"additional.iconHighlightEnabled"] = L"1";
    m[L"additional.iconHighlightIntensity"] = L"40";
    m[L"additional.dimUnhovered"] = L"0";
    m[L"additional.dimUnhoveredAmount"] = L"35";
    m[L"additional.glowDirection"] = L"vertical";
    m[L"additional.glowSpread"] = L"8";
    m[L"additional.glowOpacity"] = L"63";
    m[L"additional.glowColor"] = L"";
    m[L"additional.dividerColor"] = L"auto";
    m[L"additional.dividerCustomColor"] = L"#FFFFFF";
    m[L"additional.tooltipBackground"] = L"sync";
    m[L"additional.tooltipOpacity"] = L"82";
    m[L"additional.tooltipColor"] = L"";
    m[L"additional.tooltipShowInScreenshots"] = L"1";
    m[L"additional.tooltipBgImageSource"] = L"sync";
    m[L"additional.tooltipBgImage"] = L"";
    m[L"additional.tooltipBgImageMode"] = L"seeThrough";
    m[L"additional.tooltipBgImageOpacity"] = L"90";
    m[L"additional.tooltipBgImageKeepTint"] = L"1";
    m[L"additional.tooltipBgImageBlur"] = L"0";
    m[L"additional.tooltipBgImageCropX"] = L"500";
    m[L"additional.tooltipBgImageCropY"] = L"500";
    m[L"additional.tooltipBgImageCropZoom"] = L"100";

    // hud (Volume & Brightness Panel)
    m[L"hud.style"] = L"iosVertical";
    m[L"hud.animStyle"] = L"tactileSlide";
    m[L"hud.animSpeed"] = L"100";
    m[L"hud.glideSpeed"] = L"75";
    m[L"hud.hideNativeOsd"] = L"1";
    m[L"hud.showInScreenshots"] = L"1";
    m[L"hud.showVolume"] = L"1";
    m[L"hud.showBrightness"] = L"1";
    m[L"hud.showMicMute"] = L"1";
    m[L"hud.showCapsLock"] = L"0";
    m[L"hud.showDesktop"] = L"1";
    m[L"hud.desktop.position"] = L"bottomCenter";
    m[L"hud.dockScrollVolume"] = L"1";
    m[L"hud.scrollStep"] = L"2";
    m[L"hud.interactive"] = L"1";
    m[L"hud.hideFullscreen"] = L"0";
    m[L"hud.hideWithOtherPanels"] = L"1";
    m[L"hud.soundEnabled"] = L"0";
    m[L"hud.soundStyle"] = L"appleBubble";
    m[L"hud.soundCustom"] = L"";
    m[L"hud.soundVolume"] = L"75";
    m[L"hud.iosVert.theme"] = L"sync";
    m[L"hud.iosVert.position"] = L"leftCenter";
    m[L"hud.iosVert.width"] = L"48";
    m[L"hud.iosVert.height"] = L"186";
    m[L"hud.iosVert.roundness"] = L"100";
    m[L"hud.iosHorz.theme"] = L"sync";
    m[L"hud.iosHorz.position"] = L"bottomCenter";
    m[L"hud.iosHorz.width"] = L"254";
    m[L"hud.iosHorz.height"] = L"46";
    m[L"hud.iosHorz.roundness"] = L"100";
    m[L"hud.tahoe.theme"] = L"sync";
    m[L"hud.tahoe.position"] = L"bottomCenter";
    m[L"hud.tahoe.width"] = L"268";
    m[L"hud.tahoe.height"] = L"48";
    m[L"hud.tahoe.roundness"] = L"100";
    m[L"hud.classic.theme"] = L"sync";
    m[L"hud.classic.position"] = L"bottomCenter";
    m[L"hud.classic.width"] = L"168";
    m[L"hud.classic.height"] = L"168";
    m[L"hud.classic.roundness"] = L"46";
    m[L"hud.dial.theme"] = L"sync";
    m[L"hud.dial.position"] = L"leftCenter";
    m[L"hud.dial.size"] = L"220";
    m[L"hud.dial.accentColor"] = L"#FF3B30";
    m[L"hud.dial.circleColor"] = L"";
    m[L"hud.dial.circleBlur"] = L"0";
    m[L"hud.dial.circleOpacity"] = L"78";
    m[L"hud.dial.circleBorder"] = L"0";
    m[L"hud.offsetX"] = L"0";
    m[L"hud.offsetY"] = L"0";
    m[L"hud.win11.theme"] = L"sync";
    m[L"hud.win11.position"] = L"bottomCenter";
    m[L"hud.win11.width"] = L"216";
    m[L"hud.win11.height"] = L"48";
    m[L"hud.win11.roundness"] = L"28";
    m[L"hud.monitorMode"] = L"cursor";
    m[L"hud.scale"] = L"100";
    m[L"hud.timeoutMs"] = L"1500";
    m[L"hud.showPercent"] = L"1";
    m[L"hud.barStyle"] = L"auto";
    m[L"hud.barColorMode"] = L"auto";
    m[L"hud.barCustomColor"] = L"#007AFF";
    m[L"hud.inkColorMode"] = L"auto";
    m[L"hud.inkCustomColor"] = L"#4A4C54";
    m[L"hud.showBorder"] = L"1";
    m[L"hud.background"] = L"sync";
    m[L"hud.customColor"] = L"#333333";
    m[L"hud.tintMode"] = L"sync";
    m[L"hud.tintColor"] = L"#4A90E2";
    m[L"hud.tintStrength"] = L"40";
    m[L"hud.opacity"] = L"22";
    m[L"hud.blur"] = L"14";
    m[L"hud.capBrightness"] = L"1";
    m[L"hud.brightnessLimit"] = L"80";
    m[L"hud.border"] = L"mac";
    m[L"hud.borderColor"] = L"#FFFFFF";
    m[L"hud.borderWidth"] = L"1";
    m[L"hud.borderOpacity"] = L"100";
    m[L"hud.glassEdgeStyle"] = L"off";
    m[L"hud.glassEdgeDepth"] = L"17";
    m[L"hud.glassEdgeStrength"] = L"120";
    m[L"hud.glassBlur"] = L"3";
    m[L"hud.glassDispersionScale"] = L"100";
    m[L"hud.bgImageSource"] = L"sync";
    m[L"hud.bgImage"] = L"";
    m[L"hud.bgImageMode"] = L"seeThrough";
    m[L"hud.bgImageBackdropBlur"] = L"1";
    m[L"hud.bgImageBackdropBlurAmount"] = L"16";
    m[L"hud.bgImageOpacity"] = L"70";
    m[L"hud.bgImageBlur"] = L"0";
    m[L"hud.bgImageCropX"] = L"500";
    m[L"hud.bgImageCropY"] = L"500";
    m[L"hud.bgImageCropZoom"] = L"100";
    m[L"hud.bgImageKeepTint"] = L"1";
    // Standard Volume Panel filled bar image (defaults to None)
    m[L"hud.barBgImageSource"] = L"none";
    m[L"hud.barBgImage"] = L"";
    m[L"hud.barBgImageMode"] = L"solid";
    m[L"hud.barBgImageOpacity"] = L"95";
    m[L"hud.barBgImageBlur"] = L"0";
    m[L"hud.barBgImageCropX"] = L"500";
    m[L"hud.barBgImageCropY"] = L"500";
    m[L"hud.barBgImageCropZoom"] = L"100";
    // Rotary Dial 3-slot images (Outer Pipe & Center Disc default to Sync; Active Arc defaults to None)
    m[L"hud.dial.discBgImageSource"] = L"sync";
    m[L"hud.dial.discBgImage"] = L"";
    m[L"hud.dial.discBgImageMode"] = L"solid";
    m[L"hud.dial.discBgImageBackdropBlur"] = L"1";
    m[L"hud.dial.discBgImageBackdropBlurAmount"] = L"16";
    m[L"hud.dial.discBgImageOpacity"] = L"92";
    m[L"hud.dial.discBgImageBlur"] = L"0";
    m[L"hud.dial.discBgImageCropX"] = L"500";
    m[L"hud.dial.discBgImageCropY"] = L"500";
    m[L"hud.dial.discBgImageCropZoom"] = L"100";
    m[L"hud.dial.pipeBgImageSource"] = L"sync";
    m[L"hud.dial.pipeBgImage"] = L"";
    m[L"hud.dial.pipeBgImageMode"] = L"seeThrough";
    m[L"hud.dial.pipeBgImageBackdropBlur"] = L"1";
    m[L"hud.dial.pipeBgImageBackdropBlurAmount"] = L"16";
    m[L"hud.dial.pipeBgImageOpacity"] = L"70";
    m[L"hud.dial.pipeBgImageBlur"] = L"0";
    m[L"hud.dial.pipeBgImageCropX"] = L"500";
    m[L"hud.dial.pipeBgImageCropY"] = L"500";
    m[L"hud.dial.pipeBgImageCropZoom"] = L"100";
    m[L"hud.dial.arcBgImageSource"] = L"none";
    m[L"hud.dial.arcBgImage"] = L"";
    m[L"hud.dial.arcBgImageMode"] = L"solid";
    m[L"hud.dial.arcBgImageOpacity"] = L"96";
    m[L"hud.dial.arcBgImageBlur"] = L"0";
    m[L"hud.dial.arcBgImageCropX"] = L"500";
    m[L"hud.dial.arcBgImageCropY"] = L"500";
    m[L"hud.dial.arcBgImageCropZoom"] = L"100";

    // fonts
    m[L"fonts.custom1"] = L"";
    m[L"fonts.custom2"] = L"";
    m[L"fonts.custom3"] = L"";
    m[L"fonts.dial"] = L"modernSerif";
    m[L"fonts.hud"] = L"system";
    m[L"fonts.labels"] = L"system";
    m[L"fonts.ui"] = L"system";
    m[L"fonts.spotlight"] = L"sync";
    m[L"fonts.stacks"] = L"sync";

    // anim (Window Animations)
    m[L"anim.enabled"] = L"1";
    m[L"anim.style"] = L"modern";
    m[L"anim.restoreStyle"] = L"match";
    m[L"anim.minimizePool"] = L"";
    m[L"anim.restorePool"] = L"";
    m[L"anim.durationMs"] = L"450";
    m[L"anim.openAnimation"] = L"1";
    m[L"anim.maximizeAnimation"] = L"1";
    m[L"anim.maximizeStyle"] = L"silk";
    m[L"anim.unmaximizeStyle"] = L"match";
    m[L"anim.maximizePool"] = L"";
    m[L"anim.unmaximizePool"] = L"";
    m[L"anim.maximizeDurationMs"] = L"260";
    m[L"anim.launchAnimation"] = L"1";
    m[L"anim.launchStyle"] = L"match";
    m[L"anim.launchPool"] = L"";
    m[L"anim.launchDurationMs"] = L"320";
    m[L"anim.closeAnimation"] = L"1";
    m[L"anim.closeStyle"] = L"match";
    m[L"anim.closePool"] = L"";
    m[L"anim.closeDurationMs"] = L"380";
    m[L"anim.closeDirection"] = L"up";
    m[L"anim.effectIntensity"] = L"100";
    m[L"anim.hideAsClose"] = L"0";
    m[L"anim.multiMonitor"] = L"0";
    m[L"anim.unhideTaskbar"] = L"1";
    m[L"anim.unhideDurationMs"] = L"450";
    m[L"anim.punchyRestore"] = L"1";
    m[L"anim.dragWobble"] = L"0";
    m[L"anim.tileCount"] = L"35";
    m[L"anim.excludedPrograms"] = L"";
    // spotlight (Tahoe Spotlight & Launchpad)
    m[L"spotlight.enabled"] = L"1";
    m[L"spotlight.mode"] = L"tahoe";
    m[L"spotlight.hotkey"] = L"Alt+Space";
    m[L"spotlight.winKey"] = L"0";
    m[L"spotlight.startButton"] = L"0";
    m[L"spotlight.monitorMode"] = L"cursor";
    m[L"spotlight.barWidth"] = L"640";
    m[L"spotlight.barHeight"] = L"56";
    m[L"spotlight.cornerRadius"] = L"22";
    m[L"spotlight.anim"] = L"tahoe";
    m[L"spotlight.animSpeed"] = L"100";

    m[L"spotlight.searchFiles"] = L"1";
    m[L"spotlight.clipboard"] = L"1";
    m[L"spotlight.clipboardMax"] = L"30";
    m[L"spotlight.openWindows"] = L"1";
    m[L"spotlight.calcAndUnits"] = L"1";
    m[L"spotlight.currencyTarget"] = L"INR";
    m[L"spotlight.dateFormat"] = L"dmy";
    m[L"spotlight.cardStyle"] = L"glass";
    m[L"spotlight.clockRingMode"] = L"amber";
    m[L"spotlight.clockRingColor"] = L"#FF9500";
    m[L"spotlight.clockSound"] = L"1";
    m[L"spotlight.clockSoundVolume"] = L"85";
    m[L"spotlight.clockRepeatCount"] = L"2";
    m[L"spotlight.timerSoundStyle"] = L"reflection";
    m[L"spotlight.timerCustomSound"] = L"";
    m[L"spotlight.alarmSoundStyle"] = L"marimba";
    m[L"spotlight.alarmCustomSound"] = L"";
    m[L"spotlight.stopwatchSound"] = L"1";
    m[L"spotlight.stopwatchSoundVolume"] = L"75";
    m[L"spotlight.stopwatchPack"] = L"appleBamboo";
    m[L"spotlight.swStartSound"] = L"bamboo";
    m[L"spotlight.swPauseSound"] = L"thumbsDown";
    m[L"spotlight.swLapSound"] = L"heart";
    m[L"spotlight.swResetSound"] = L"mailSent";
    m[L"spotlight.quickKeys"] = L"g=https://www.google.com/search?q={q}|yt=https://www.youtube.com/results?search_query={q}|gh=https://github.com/search?q={q}|w=https://en.wikipedia.org/wiki/Special:Search?search={q}";
    m[L"spotlight.hotkeyApps"] = L"Ctrl+1";
    m[L"spotlight.hotkeyFiles"] = L"Ctrl+2";
    m[L"spotlight.hotkeyActions"] = L"Ctrl+3";
    m[L"spotlight.hotkeyClipboard"] = L"Ctrl+4";
    m[L"spotlight.globalTabHotkeys"] = L"0";
    m[L"spotlight.hotkeyDockHide"] = L"";
    m[L"spotlight.hideAppNames"] = L"0";
    m[L"spotlight.hideShortcuts"] = L"0";
    m[L"spotlight.hideBadges"] = L"0";
    m[L"spotlight.appsCols"] = L"0";
    m[L"spotlight.customGridSize"] = L"0";
    m[L"spotlight.appsWidth"] = L"760";
    m[L"spotlight.appsHeight"] = L"440";
    m[L"spotlight.orbSpeed"] = L"65";
    m[L"siri.orbSpeed"] = L"75";
    m[L"spotlight.appsSort"] = L"name";
    m[L"spotlight.pinnedApps"] = L"";
    m[L"spotlight.hiddenApps"] = L"";
    m[L"spotlight.renamedApps"] = L"";
    m[L"spotlight.customCategories"] = L"";
    m[L"spotlight.showInScreenshots"] = L"1";
    m[L"spotlight.allowDrag"] = L"1";
    m[L"spotlight.keepOpen"] = L"0";
    m[L"spotlight.keepOpenAi"] = L"1";
    m[L"spotlight.keepOpenSearch"] = L"1";
    m[L"spotlight.keepOpenTabs"] = L"1";
    m[L"spotlight.posX"] = L"0";
    m[L"spotlight.posY"] = L"0";
    m[L"spotlight.liveBlur"] = L"off";
    m[L"spotlight.hoverDelayMs"] = L"90";
    m[L"spotlight.homeShowApps"] = L"1";
    m[L"spotlight.homeShowFiles"] = L"1";
    m[L"spotlight.homeShowActions"] = L"1";
    m[L"spotlight.homeShowClipboard"] = L"1";
    m[L"spotlight.homeShowAi"] = L"0";
    m[L"spotlight.homeShowSnip"] = L"0";
    m[L"spotlight.homeShowWindows"] = L"0";
    m[L"spotlight.lastAppCategory"] = L"-1";
    // siri (Apple Intelligence Orb & Multi-AI)
    m[L"siri.enabled"] = L"1";
    m[L"siri.provider"] = L"gemini";
    m[L"siri.model"] = L"";
    m[L"siri.ollamaUrl"] = L"http://127.0.0.1:11434";
    m[L"siri.customUrl"] = L"http://127.0.0.1:1234/v1/chat/completions";
    m[L"siri.systemPrompt"] = L"";
    m[L"siri.hotkey"] = L"Ctrl+Shift+Space";
    m[L"siri.voiceHotkey"] = L"";
    m[L"siri.snipHotkey"] = L"Ctrl+Shift+A";
    m[L"siri.snipWebPreset"] = L"lens";
    m[L"siri.snipCustomUrl"] = L"";
    m[L"siri.snipCustomLabel"] = L"";
    m[L"siri.snipCustomUrl2"] = L"";
    m[L"siri.snipCustomLabel2"] = L"";
    m[L"siri.snipAutoPaste"] = L"0";
    m[L"siri.snipAutoPasteDelayMs"] = L"1600";
    m[L"siri.snipHotkeyRegionAi"] = L"";
    m[L"siri.snipHotkeyRegionWeb"] = L"";
    m[L"siri.snipHotkeyRegionWeb2"] = L"";
    m[L"siri.snipHotkeyRegionOcr"] = L"";
    m[L"siri.snipHotkeyFullAi"] = L"";
    m[L"siri.snipHotkeyFullWeb"] = L"";
    m[L"siri.voiceEngine"] = L"windows";
    m[L"siri.voiceUrl"] = L"http://127.0.0.1:8080/inference";
    m[L"siri.voiceModel"] = L"whisper-1";
    m[L"siri.voiceLang"] = L"auto";
    m[L"siri.voiceLangCustom"] = L"";
    m[L"siri.showVoiceCaption"] = L"1";
    m[L"siri.webFallback"] = L"1";
    m[L"siri.anonymous"] = L"0";
    m[L"siri.includeClipboard"] = L"0";
    m[L"siri.includeWindow"] = L"0";
    m[L"siri.edgeShimmer"] = L"1";
    m[L"siri.speakReplies"] = L"0";
    m[L"siri.orbTopCapMode"] = L"sync";
    m[L"siri.orbTopCapColor"] = L"#101626";
    m[L"siri.orbTintMode"] = L"sync";
    m[L"siri.orbTintColor"] = L"#4A90E2";
    m[L"siri.userBubbleMode"] = L"auto";
    m[L"siri.userBubbleColor"] = L"#3B82F6";
    m[L"siri.aiBubbleCard"] = L"0";
    // Consolidated Floating Overlays, Capture Toolbar, Toasts & Timer Alert Cards Glass (v67)
    m[L"overlayColor.mode"] = L"sync";
    m[L"overlayColor.tintMode"] = L"sync";
    m[L"overlayColor.tintColor"] = L"#4A90E2";
    m[L"overlayColor.tintStrength"] = L"35";
    m[L"overlayColor.opacity"] = L"26";
    m[L"overlayColor.blur"] = L"22";
    m[L"overlayColor.liquidRim"] = L"1";
    // Spotlight Row Spacing & Clipboard Drag Preview (v67)
    m[L"spotlight.compactRows"] = L"0";
    m[L"spotlight.showScrollbar"] = L"0";
    m[L"spotlight.clipImgStyle"] = L"topCascade";
    m[L"spotlight.clipTxtStyle"] = L"steppedCard";
    m[L"spotlight.clipDepth"] = L"auto";
    m[L"spotlight.clipBadge"] = L"frostedPill";
    m[L"spotlight.clipBadgeBlurSync"] = L"1";
    m[L"spotlight.clipBadgeBlur"] = L"28";
    m[L"spotlight.clipGlassMode"] = L"sync";
    m[L"spotlight.clipTintMode"] = L"sync";
    m[L"spotlight.clipTintColor"] = L"#4A90E2";
    m[L"spotlight.clipTintStrength"] = L"35";
    m[L"spotlight.clipOpacity"] = L"22";
    m[L"spotlight.clipBlur"] = L"24";
    m[L"spotlight.clipLiquidRim"] = L"1";
    m[L"spotlight.clipKeepOpenOnPaste"] = L"0";
    m[L"spotlight.clipHoverShiftSelect"] = L"1";
}

bool IsKnownConfigKey(std::wstring const& key) {
    static const std::unordered_map<std::wstring, std::wstring> kDefaults = [] {
        std::unordered_map<std::wstring, std::wstring> m;
        PopulateDefaultConfig(m);
        return m;
    }();
    if (kDefaults.find(key) != kDefaults.end()) return true;
    size_t dynSlot = 0;
    if (ParseFolderStackKey(key, dynSlot)) return true;
    return key == L"ui.winX" || key == L"ui.winY" || key == L"ui.winW" || key == L"ui.winH" ||
           key == L"ui.lastCat";
}

bool SaveConfigToFile(std::wstring const& path,
                      std::unordered_map<std::wstring, std::wstring> const& map) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring dir = path.substr(0, slash);
        CreateDirectoryW(dir.c_str(), nullptr);
    }
    std::vector<std::pair<std::wstring, std::wstring>> sorted;
    sorted.reserve(map.size());
    for (auto const& kv : map) {
        if (IsKnownConfigKey(kv.first)) sorted.push_back(kv);
    }
    std::sort(sorted.begin(), sorted.end(),
              [](auto const& a, auto const& b) { return a.first < b.first; });
    std::wstring content = L"# MacShell Settings\r\n";
    for (auto const& [k, v] : sorted) {
        std::wstring cleanV = v;
        for (wchar_t& ch : cleanV) {
            if (ch == L'\r' || ch == L'\n') ch = L' ';
        }
        content += k + L"=" + cleanV + L"\r\n";
    }
    std::string utf8 = WideToUtf8(content);
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, utf8.data(), (DWORD)utf8.size(), &written, nullptr) &&
              written == utf8.size();
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool LoadConfigFromFile(std::wstring const& path,
                        std::unordered_map<std::wstring, std::wstring>& map) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > (4 << 20)) {
        CloseHandle(h);
        return false;
    }
    std::string utf8((size_t)sz.QuadPart, '\0');
    DWORD read = 0;
    BOOL ok = ReadFile(h, utf8.data(), (DWORD)utf8.size(), &read, nullptr) && read == utf8.size();
    CloseHandle(h);
    if (!ok) return false;

    std::string_view sv(utf8);
    if (sv.size() >= 3 && (unsigned char)sv[0] == 0xEF && (unsigned char)sv[1] == 0xBB &&
        (unsigned char)sv[2] == 0xBF) {
        sv.remove_prefix(3);
    }
    std::wstring text = Utf8ToWide(sv);
    bool hasPadX = false, hasPadY = false, hasTrayVis = false;
    std::wstring legacyPad, legacyBottomRight;
    std::unordered_map<std::wstring, std::wstring> legacyMatch;
    std::unordered_set<std::wstring> presentKeys;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find(L'\n', pos);
        if (end == std::wstring::npos) end = text.size();
        std::wstring_view line = std::wstring_view(text).substr(pos, end - pos);
        if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);
        while (!line.empty() && iswspace(line.front())) line.remove_prefix(1);
        if (!line.empty() && line.front() != L'#' && line.front() != L';') {
            size_t eq = line.find(L'=');
            if (eq != std::wstring_view::npos && eq > 0) {
                std::wstring_view key = line.substr(0, eq);
                while (!key.empty() && iswspace(key.back())) key.remove_suffix(1);
                std::wstring_view val = line.substr(eq + 1);
                std::wstring keyStr(key);
                std::wstring valStr(val);
                if (keyStr == L"trayColor.padding") {
                    legacyPad = valStr;
                } else if (keyStr == L"dockItems.liveWidget" ||
                           keyStr == L"dockItems.widgetClock" ||
                           keyStr == L"dockItems.widgetCalendar" ||
                           keyStr == L"dockItems.widgetStats") {
                    auto pushLegacyWidget = [&](PCWSTR wt) {
                        for (size_t wi = 1; wi <= kMaxLiveWidgets; ++wi) {
                            std::wstring tk = L"dockItems.widget" + std::to_wstring(wi) + L".type";
                            if (map[tk] == wt) return;
                            if (map[tk].empty() || map[tk] == L"off") { map[tk] = wt; return; }
                        }
                    };
                    if (keyStr == L"dockItems.liveWidget") {
                        if (valStr == L"clock") pushLegacyWidget(L"analogClock");
                        else if (valStr == L"calendar") pushLegacyWidget(L"calendar");
                        else if (valStr == L"stats") pushLegacyWidget(L"stats");
                    } else if (valStr == L"1" || valStr == L"true") {
                        if (keyStr == L"dockItems.widgetClock") pushLegacyWidget(L"analogClock");
                        else if (keyStr == L"dockItems.widgetCalendar") pushLegacyWidget(L"calendar");
                        else if (keyStr == L"dockItems.widgetStats") pushLegacyWidget(L"stats");
                    }
                } else if (keyStr == L"hotCorners.bottomRight") {
                    legacyBottomRight = valStr;
                } else if (keyStr == L"dockColor.matchGlobal" || keyStr == L"trayColor.matchDock" ||
                           keyStr == L"switcherColor.matchDock" || keyStr == L"previewColor.matchDock" ||
                           keyStr == L"menuColor.matchDock" || keyStr == L"hud.matchDock" ||
                           keyStr == L"additional.tooltipMatchGlobal" || keyStr == L"ui.matchDock" ||
                           keyStr == L"trayColor.matchDockImage" || keyStr == L"hud.matchDockImage" ||
                           keyStr == L"ui.matchDockImage") {
                    legacyMatch[std::move(keyStr)] = std::move(valStr);
                } else if (IsKnownConfigKey(keyStr)) {
                    presentKeys.insert(keyStr);
                    if (keyStr == L"trayColor.paddingX") hasPadX = true;
                    if (keyStr == L"trayColor.paddingY") hasPadY = true;
                    if (keyStr == L"trayColor.visibility") hasTrayVis = true;
                    if (keyStr == L"dockItems.progressStyle" && valStr == L"pill") {
                        valStr = L"hybrid";
                    }
                    if ((keyStr == L"anim.launchStyle" || keyStr == L"anim.closeStyle") && valStr == L"hacker") {
                        valStr = L"matrix";
                    }
                    if (keyStr == L"anim.closeStyle" && valStr == L"terminalCollapse") {
                        valStr = L"terminal";
                    }
                    if (keyStr == L"spotlight.liveBlur") {
                        if (valStr == L"0" || valStr == L"false") valStr = L"off";
                        else if (valStr == L"1" || valStr == L"true") valStr = L"balanced";
                        else if (valStr == L"2" || valStr == L"gpu") valStr = L"seamless";
                    }
                    if (keyStr == L"siri.voiceLang") {
                        if (valStr == L"en-IN") valStr = L"en";
                        else if (valStr != L"auto" && valStr != L"system" && valStr != L"en" && valStr != L"custom") {
                            valStr = L"auto";
                        }
                    }
                    if (keyStr == L"switcherColor.cardBorderStyle") {
                        if (valStr == L"accentCrisp" || valStr == L"doubleHalo" || valStr == L"dualBevel") valStr = L"liquidGlass";
                        else if (valStr == L"innerRimGlow") valStr = L"neonGlow";
                        else if (valStr == L"topAccentBar") valStr = L"floatingPill";
                        else if (valStr == L"cornerBrackets") valStr = L"proViewfinder";
                        else if (valStr == L"whiteRing") valStr = L"titaniumChrome";
                    }
                    map[std::move(keyStr)] = std::move(valStr);
                }
            }
        }
        pos = end + 1;
    }
    // One-time migration from v1.7.0/v1.7.1: glass -> lightGlass/darkGlass, matchDock/matchGlobal -> background=sync
    if (map[L"ui.theme"] == L"glass") {
        map[L"ui.theme"] = (map[L"global.background"] == L"dark") ? L"darkGlass" : L"lightGlass";
    }
    bool dockLgOff = map[L"liquidGlass.edgeStyle"].empty() || map[L"liquidGlass.edgeStyle"] == L"off";
    auto migrateLegacySync = [&](PCWSTR legacyKey, PCWSTR bgKey, PCWSTR glassKey = nullptr) {
        auto it = legacyMatch.find(legacyKey);
        if (it != legacyMatch.end() && (it->second == L"1" || it->second == L"true")) {
            map[bgKey] = L"sync";
            if (glassKey && dockLgOff) map[glassKey] = L"off";
        }
    };
    migrateLegacySync(L"dockColor.matchGlobal", L"dockColor.background");
    migrateLegacySync(L"trayColor.matchDock", L"trayColor.background", L"trayColor.glassEdgeStyle");
    migrateLegacySync(L"switcherColor.matchDock", L"switcherColor.background", L"switcherColor.glassEdgeStyle");
    migrateLegacySync(L"previewColor.matchDock", L"previewColor.background", L"previewColor.glassEdgeStyle");
    migrateLegacySync(L"menuColor.matchDock", L"menuColor.background");
    migrateLegacySync(L"hud.matchDock", L"hud.background", L"hud.glassEdgeStyle");
    migrateLegacySync(L"additional.tooltipMatchGlobal", L"additional.tooltipBackground");
    migrateLegacySync(L"ui.matchDock", L"ui.glassBackground", L"ui.glassEdgeStyle");
    // Migrate legacy v1.7.0..v1.7.4 image slots into Sync / Custom / None bgImageSource
    auto migrateImgSrc = [&](PCWSTR imgKey, PCWSTR srcKey, PCWSTR legacyMirrorKey = nullptr) {
        if (presentKeys.count(srcKey)) return;
        if (!map[imgKey].empty()) {
            map[srcKey] = L"custom";
            return;
        }
        if (legacyMirrorKey) {
            auto it = legacyMatch.find(legacyMirrorKey);
            if (it != legacyMatch.end() && (it->second == L"0" || it->second == L"false")) {
                map[srcKey] = L"none";
            }
        }
    };
    migrateImgSrc(L"dockColor.bgImage", L"dockColor.bgImageSource");
    migrateImgSrc(L"trayColor.bgImage", L"trayColor.bgImageSource", L"trayColor.matchDockImage");
    migrateImgSrc(L"switcherColor.bgImage", L"switcherColor.bgImageSource");
    migrateImgSrc(L"previewColor.bgImage", L"previewColor.bgImageSource");
    migrateImgSrc(L"menuColor.bgImage", L"menuColor.bgImageSource");
    migrateImgSrc(L"additional.tooltipBgImage", L"additional.tooltipBgImageSource");
    migrateImgSrc(L"ui.bgImage", L"ui.bgImageSource", L"ui.matchDockImage");
    migrateImgSrc(L"hud.bgImage", L"hud.bgImageSource", L"hud.matchDockImage");
    migrateImgSrc(L"hud.barBgImage", L"hud.barBgImageSource");
    migrateImgSrc(L"hud.dial.discBgImage", L"hud.dial.discBgImageSource");
    migrateImgSrc(L"hud.dial.pipeBgImage", L"hud.dial.pipeBgImageSource");
    migrateImgSrc(L"hud.dial.arcBgImage", L"hud.dial.arcBgImageSource");
    if (!legacyPad.empty()) {
        if (!hasPadX) map[L"trayColor.paddingX"] = legacyPad;
        if (!hasPadY) map[L"trayColor.paddingY"] = legacyPad;
    }
    if (!legacyBottomRight.empty() && !hasTrayVis) {
        if (legacyBottomRight == L"tray") {
            map[L"trayColor.visibility"] = L"hover";
            hasTrayVis = true;
        } else if (legacyBottomRight == L"hidden") {
            map[L"trayColor.visibility"] = L"hidden";
            hasTrayVis = true;
        } else if (legacyBottomRight == L"visible") {
            map[L"trayColor.visibility"] = L"visible";
            hasTrayVis = true;
        }
    }
    if (map[L"hotCorners.bottomRightAction"] == L"systemTray") {
        if (!hasTrayVis) map[L"trayColor.visibility"] = L"hover";
        map[L"hotCorners.bottomRightAction"] = L"off";
    }
    size_t loadedFolderSlots = ComputeRequiredFolderSlots(map);
    for (size_t fi = 0; fi < loadedFolderSlots; ++fi) {
        std::unordered_map<std::wstring, std::wstring> defs;
        PopulateFolderSlotDefaults(defs, fi);
        for (auto const& kv : defs) {
            if (!presentKeys.count(kv.first) && map.find(kv.first) == map.end()) {
                map[kv.first] = kv.second;
            }
        }
    }
    if (presentKeys.count(L"dockItems.folderStackSort")) {
        std::wstring const& baseSort = map[L"dockItems.folderStackSort"];
        for (size_t fi = 1; fi < loadedFolderSlots; ++fi) {
            std::wstring sk = FolderSlotKey(L"dockItems.folderStackSort", fi);
            if (!presentKeys.count(sk)) map[sk] = baseSort;
        }
    }
    // Migrate legacy Hide Item Names toggle into the new 3-way choice setting
    if (!presentKeys.count(L"dockItems.folderStackNamesMode") &&
        presentKeys.count(L"dockItems.folderStackHideNames")) {
        bool legacyHide = (map[L"dockItems.folderStackHideNames"] == L"1" ||
                           map[L"dockItems.folderStackHideNames"] == L"true");
        map[L"dockItems.folderStackNamesMode"] = legacyHide ? L"hidden" : L"always";
    }
    return true;
}

// One-time auto-import of previously saved Windhawk settings when migrating
// from v31.1 or earlier into settings.ini.
void ImportLegacyWindhawkSettings(std::unordered_map<std::wstring, std::wstring>& m) {
    auto whStr = [](PCWSTR name) -> std::wstring {
        auto s = WindhawkUtils::StringSetting::make(name);
        return s ? std::wstring((PCWSTR)s) : std::wstring();
    };
    if (whStr(L"dockSize.autoHide").empty() && whStr(L"dockColor.background").empty()) return;

    auto impStr = [&](PCWSTR key) {
        std::wstring v = whStr(key);
        if (!v.empty()) m[key] = v;
    };
    auto impInt = [&](PCWSTR key) { m[key] = std::to_wstring(Wh_GetIntSetting(key)); };
    auto impBool = [&](PCWSTR key) { m[key] = Wh_GetIntSetting(key) ? L"1" : L"0"; };

    impInt(L"dockSize.size");
    impInt(L"dockSize.iconSpacing");
    impInt(L"dockSize.paddingHorizontal");
    impInt(L"dockSize.paddingVertical");
    impInt(L"dockSize.magnification");
    impInt(L"dockSize.magnificationRange");
    impInt(L"dockSize.animationSpeed");
    impStr(L"dockSize.autoHide");

    impStr(L"dockColor.background");
    impStr(L"dockColor.customColor");
    impInt(L"dockColor.opacity");
    impInt(L"dockColor.blur");
    impBool(L"dockColor.capBrightness");
    impInt(L"dockColor.brightnessLimit");
    impStr(L"dockColor.border");
    impStr(L"dockColor.borderColor");
    impInt(L"dockColor.borderWidth");
    impInt(L"dockColor.borderOpacity");

    impBool(L"dockItems.hideStart");
    impBool(L"dockItems.explorerFirst");
    impBool(L"dockItems.recycleBin");
    impBool(L"dockItems.tooltips");
    impBool(L"dockItems.hideStartTooltip");
    impBool(L"dockItems.previews");
    impStr(L"dockItems.indicators");
    impBool(L"dockItems.keepIconsStill");
    impBool(L"dockItems.highResIcons");
    impBool(L"dockItems.dividerAfterExplorer");
    impBool(L"dockItems.dividerBeforeTrash");
    {
        std::wstring divs;
        for (size_t i = 0; i < kMaxCustomDividers; i++) {
            int at = Wh_GetIntSetting(L"dockItems.dividers[%d]", (int)i);
            if (at > 0) {
                if (!divs.empty()) divs += L", ";
                divs += std::to_wstring(at);
            }
        }
        m[L"dockItems.dividers"] = divs;
    }
    impBool(L"dockItems.squircleIcons");
    bool hasV31 = !whStr(L"customIcons.packRoundness").empty();
    if (hasV31) {
        impBool(L"dockItems.tileBackground");
        impInt(L"dockItems.iconRoundness");
    }
    impStr(L"dockItems.squircleColor");
    impStr(L"dockItems.squircleCustomColor");
    impStr(L"dockItems.squircleBorder");
    impInt(L"dockItems.squircleBorderStrength");
    impInt(L"dockItems.squircleGloss");
    impInt(L"dockItems.squircleGlow");
    impBool(L"dockItems.squircleBorderOnFull");

    impStr(L"customIcons.iconPackFolder");
    {
        std::wstring aliases;
        for (int i = 0;; i++) {
            auto entry = WindhawkUtils::StringSetting::make(L"customIcons.iconPackAliases[%d]", i);
            PCWSTR raw = entry ? (PCWSTR)entry : L"";
            if (!*raw) break;
            if (!aliases.empty()) aliases += L"|";
            aliases += raw;
        }
        if (!aliases.empty()) m[L"customIcons.iconPackAliases"] = aliases;
    }
    impBool(L"customIcons.autoLoadSystemIcons");
    if (hasV31) impStr(L"customIcons.packRoundness");
    impBool(L"customIcons.iconPackBorder");
    impBool(L"customIcons.autoNormalizeSize");
    impBool(L"customIcons.manualResize");
    impInt(L"customIcons.iconPackMargins");
    impStr(L"customIcons.finderPath");
    impBool(L"customIcons.finderBorder");
    impInt(L"customIcons.finderMargins");
    impStr(L"customIcons.startPath");
    impBool(L"customIcons.startBorder");
    impInt(L"customIcons.startMargins");
    impStr(L"customIcons.trashEmptyPath");
    impInt(L"customIcons.trashEmptyMargins");
    impStr(L"customIcons.trashFullPath");
    impInt(L"customIcons.trashFullMargins");
    impBool(L"customIcons.trashBorder");

    impBool(L"trayColor.matchDock");
    impInt(L"trayColor.padding");
    impBool(L"trayColor.capBrightness");
    impInt(L"trayColor.brightnessLimit");
    impBool(L"trayColor.shadow");
    impStr(L"trayColor.shadowColor");
    impInt(L"trayColor.shadowOpacity");
    impInt(L"trayColor.shadowBlur");
    impInt(L"trayColor.shadowOffsetX");
    impInt(L"trayColor.shadowOffsetY");
    impStr(L"trayColor.background");
    impStr(L"trayColor.customColor");
    impInt(L"trayColor.opacity");
    impInt(L"trayColor.blur");
    impStr(L"trayColor.border");
    impStr(L"trayColor.borderColor");
    impInt(L"trayColor.borderWidth");
    impInt(L"trayColor.borderOpacity");

    if (!whStr(L"switcherColor.background").empty()) {
        impBool(L"switcherColor.enabled");
        impBool(L"switcherColor.previewEnabled");
        impBool(L"switcherColor.taskViewBgEnabled");
        impBool(L"switcherColor.matchDock");
        impBool(L"switcherColor.capBrightness");
        impInt(L"switcherColor.brightnessLimit");
        impStr(L"switcherColor.background");
        impStr(L"switcherColor.customColor");
        impInt(L"switcherColor.opacity");
        impInt(L"switcherColor.blur");
        impStr(L"switcherColor.border");
        impStr(L"switcherColor.borderColor");
        impInt(L"switcherColor.borderWidth");
        impInt(L"switcherColor.borderOpacity");
    }

    impStr(L"hotCorners.bottomLeft");
    impStr(L"hotCorners.bottomRight");

    impStr(L"liquidGlass.edgeStyle");
    impInt(L"liquidGlass.edgeDepth");
    impInt(L"liquidGlass.edgeStrength");
    impInt(L"liquidGlass.blur");

    impStr(L"additional.glowDirection");
    impInt(L"additional.glowSpread");
    impInt(L"additional.glowOpacity");
    impStr(L"additional.glowColor");
    impStr(L"additional.dividerColor");
    impStr(L"additional.dividerCustomColor");
    impStr(L"additional.tooltipColor");
    Wh_Log(L"Imported previous Windhawk settings into %s", ConfigFilePath().c_str());
}

void EnsureConfigLoaded() {
    std::lock_guard lock(g_cfgMutex);
    if (g_cfgLoaded) return;
    PopulateDefaultConfig(g_cfg);
    std::wstring path = ConfigFilePath();
    if (!LoadConfigFromFile(path, g_cfg)) {
        ImportLegacyWindhawkSettings(g_cfg);
        SaveConfigToFile(path, g_cfg);
    }
    g_cfgLoaded = true;
}

std::wstring CfgStr(std::wstring const& key) {
    std::lock_guard lock(g_cfgMutex);
    auto it = g_cfg.find(key);
    return it != g_cfg.end() ? it->second : std::wstring();
}

int CfgInt(std::wstring const& key, int fallback = 0) {
    std::wstring v = CfgStr(key);
    if (v.empty()) return fallback;
    wchar_t* end = nullptr;
    long val = std::wcstol(v.c_str(), &end, 10);
    return end != v.c_str() ? (int)val : fallback;
}

bool CfgBool(std::wstring const& key, bool fallback = false) {
    std::wstring v = CfgStr(key);
    if (v.empty()) return fallback;
    return v == L"1" || v == L"true" || v == L"True" || v == L"TRUE";
}

// The index of a config string value among `options`, or `fallback`.
int ChoiceSetting(PCWSTR name, std::initializer_list<PCWSTR> options, int fallback) {
    std::wstring value = CfgStr(name);
    int i = 0;
    for (PCWSTR option : options) {
        if (value == option) return i;
        i++;
    }
    return fallback;
}

// A file's path from a config string, as typed or copied: surrounding quotes
// and %VARIABLES% are fine. Empty if there's no file there.
std::wstring PathSetting(PCWSTR name) {
    std::wstring value = CfgStr(name);
    std::wstring_view text = value;
    auto trimmed = [](wchar_t c) { return iswspace(c) || c == L'"'; };
    while (!text.empty() && trimmed(text.front())) text.remove_prefix(1);
    while (!text.empty() && trimmed(text.back())) text.remove_suffix(1);
    if (text.empty()) return {};
    std::wstring raw(text);
    std::wstring path(ExpandEnvironmentStringsW(raw.c_str(), nullptr, 0), L'\0');
    DWORD length = ExpandEnvironmentStringsW(raw.c_str(), path.data(), (DWORD)path.size());
    path = length && length <= path.size() ? path.substr(0, length - 1) : raw;
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        Wh_Log(L"No file at %s", path.c_str());
        return {};
    }
    return path;
}

// A folder's path from a config string, as typed or copied: surrounding quotes
// and %VARIABLES% are fine. Empty if there's no directory there.
std::wstring FolderSetting(PCWSTR name) {
    std::wstring value = CfgStr(name);
    std::wstring_view text = value;
    auto trimmed = [](wchar_t c) { return iswspace(c) || c == L'"'; };
    while (!text.empty() && trimmed(text.front())) text.remove_prefix(1);
    while (!text.empty() && trimmed(text.back())) text.remove_suffix(1);
    if (text.empty()) return {};
    std::wstring raw(text);
    std::wstring path(ExpandEnvironmentStringsW(raw.c_str(), nullptr, 0), L'\0');
    DWORD length = ExpandEnvironmentStringsW(raw.c_str(), path.data(), (DWORD)path.size());
    path = length && length <= path.size() ? path.substr(0, length - 1) : raw;
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        Wh_Log(L"No folder at %s", path.c_str());
        return {};
    }
    return path;
}

void IndexIconPack();
extern std::atomic<bool> g_activePackDark;
bool ActiveIconPackIsDark();
std::wstring MatchSpecialPackIcon(std::initializer_list<PCWSTR> candidates, int themePref = -1);

// A hex color setting into `rgb`. False, leaving `rgb` alone, if it isn't one.
bool HexSetting(PCWSTR name, uint8_t rgb[3]) {
    std::wstring value = CfgStr(name);
    if (ParseHexColor(value, rgb)) return true;
    if (!value.empty()) Wh_Log(L"%s \"%s\" isn't 6 hex digits", name, value.c_str());
    return false;
}

// An icon's margin value, -50 to 50: how much smaller (or, below 0, bigger)
// than other icons its artwork is, in percent. At 0, a macOS icon's artwork
// (824 of 1024 pixels, the rest left for its shadow) matches app icons.
void ApplyMarginValue(int margin, float& size, float& scale) {
    size = (100 - std::clamp(margin, -50, 50)) / 100.0f;
    scale = size * kMacIconScale;
}

CustomIcon CustomIconSetting(PCWSTR path, PCWSTR darkPathKey, PCWSTR margin, bool allowPackFallback,
                             std::initializer_list<PCWSTR> packCandidates, bool manualResize,
                             int packMargin, PCWSTR fullPath = nullptr, PCWSTR darkFullPathKey = nullptr,
                             PCWSTR fullMargin = nullptr,
                             std::initializer_list<PCWSTR> fullPackCandidates = {}) {
    CustomIcon icon;
    icon.path = PathSetting(path);
    icon.darkPath = darkPathKey ? PathSetting(darkPathKey) : std::wstring();
    bool fromPack = false;
    if (icon.path.empty() && allowPackFallback) {
        icon.path = MatchSpecialPackIcon(packCandidates, 0);
        fromPack = !icon.path.empty();
    }
    if (icon.darkPath.empty() && allowPackFallback) {
        icon.darkPath = MatchSpecialPackIcon(packCandidates, 1);
        if (!icon.darkPath.empty()) fromPack = true;
    }
    if (icon.path.empty() && !icon.darkPath.empty()) icon.path = icon.darkPath;
    if (icon.darkPath.empty() && !icon.path.empty()) icon.darkPath = icon.path;

    int slotMargin = CfgInt(margin, 0);
    int effectiveMargin = manualResize ? (slotMargin != 0 ? slotMargin : (fromPack ? packMargin : 0)) : 0;
    ApplyMarginValue(effectiveMargin, icon.size, icon.scale);
    icon.fullSize = icon.size;
    icon.fullScale = icon.scale;

    if (fullPath) {
        icon.fullPath = PathSetting(fullPath);
        icon.darkFullPath = darkFullPathKey ? PathSetting(darkFullPathKey) : std::wstring();
        bool fullFromPack = false;
        if (icon.fullPath.empty() && allowPackFallback && (!icon.path.empty() || !icon.darkPath.empty())) {
            icon.fullPath = MatchSpecialPackIcon(fullPackCandidates, 0);
            fullFromPack = !icon.fullPath.empty();
        }
        if (icon.darkFullPath.empty() && allowPackFallback && (!icon.path.empty() || !icon.darkPath.empty())) {
            icon.darkFullPath = MatchSpecialPackIcon(fullPackCandidates, 1);
            if (!icon.darkFullPath.empty()) fullFromPack = true;
        }
        if (icon.fullPath.empty() && !icon.darkFullPath.empty()) icon.fullPath = icon.darkFullPath;
        if (icon.darkFullPath.empty() && !icon.fullPath.empty()) icon.darkFullPath = icon.fullPath;
        if (!icon.fullPath.empty() || !icon.darkFullPath.empty()) {
            int fMargin = CfgInt(fullMargin, 0);
            int effectiveFullMargin =
                manualResize ? (fMargin != 0 ? fMargin : (fullFromPack ? packMargin : 0)) : 0;
            ApplyMarginValue(effectiveFullMargin, icon.fullSize, icon.fullScale);
        }
    }
    return icon;
}

// A Look from the settings in `group`: dockColor, trayColor, or switcherColor.
Look LookSetting(std::wstring const& group) {
    auto name = [&](PCWSTR key) { return group + L"." + key; };
    auto percent = [&](PCWSTR key) {
        return std::clamp(CfgInt(name(key), 0), 0, 100);
    };
    Look look{};
    look.background = (Background)ChoiceSetting(
        name(L"background").c_str(), {L"light", L"dark", L"system", L"custom", L"none", L"sync"}, 0);
    if (look.background == Background::Custom &&
        !HexSetting(name(L"customColor").c_str(), look.color)) {
        look.background = Background::Light;
    }
    look.opacity = percent(L"opacity");
    look.blur = percent(L"blur");
    look.border = (Border)ChoiceSetting(name(L"border").c_str(),
                                        {L"mac", L"standard", L"custom", L"none"}, 0);
    look.borderOpacity = percent(L"borderOpacity");
    look.borderWidth = std::clamp(CfgInt(name(L"borderWidth"), 1), 0, 8);
    if (look.border == Border::Custom &&
        !HexSetting(name(L"borderColor").c_str(), look.borderColor)) {
        std::fill(std::begin(look.borderColor), std::end(look.borderColor), 0xFF);
    }
    return look;
}

void ComputeSizes();

struct AnimPoolItem {
    PCWSTR id;
    PCWSTR label;
};

static constexpr AnimPoolItem kAnimMinimizeItems[] = {
    {L"modern", L"Genie"}, {L"classic", L"Classic"}, {L"scale", L"Scale"},
    {L"suction", L"Suction"}, {L"magicLamp", L"Lamp"}, {L"accordion", L"Accordion"},
    {L"cardTuck", L"Tuck"}, {L"liquidDrop", L"Drop"}, {L"taper", L"Taper"},
};
static constexpr AnimPoolItem kAnimMaximizeItems[] = {
    {L"silk", L"Silk"}, {L"fluidSpring", L"Spring"}, {L"glassLift", L"Lift"},
};
static constexpr AnimPoolItem kAnimLaunchItems[] = {
    {L"pop", L"Pop"}, {L"glide", L"Float"}, {L"unfold", L"Expand"},
    {L"fadeZoom", L"Fade"}, {L"suction", L"Suction"}, {L"magicLamp", L"Lamp"},
    {L"accordion", L"Accordion"}, {L"cardTuck", L"Tuck"}, {L"liquidDrop", L"Drop"},
    {L"taper", L"Taper"}, {L"glitch", L"Glitch"}, {L"fire", L"Fire"},
    {L"melt", L"Melt"}, {L"origami", L"Origami"}, {L"ripple", L"Ripple"},
    {L"blinds", L"Blinds"}, {L"scanline", L"Scanline"}, {L"whirlpool", L"Whirlpool"},
    {L"matrix", L"Matrix"}, {L"terminal", L"Terminal"}, {L"anime", L"Slash"},
    {L"spiderverse", L"Multiverse"}, {L"rift", L"Rift"}, {L"pixelArt", L"Pixel"},
    {L"poltergeist", L"Poltergeist"}, {L"phantom", L"Phantom"},
    {L"malware", L"Malware"}, {L"crumple", L"Crumple"},
};
static constexpr AnimPoolItem kAnimCloseItems[] = {
    {L"snap", L"Snap"}, {L"pop", L"Shrink"}, {L"tv", L"Shutoff"},
    {L"shatter", L"Shatter"}, {L"vortex", L"Vortex"}, {L"suction", L"Suction"},
    {L"magicLamp", L"Lamp"}, {L"accordion", L"Accordion"}, {L"cardTuck", L"Tuck"},
    {L"liquidDrop", L"Drop"}, {L"taper", L"Taper"}, {L"fire", L"Fire"},
    {L"glitch", L"Glitch"}, {L"melt", L"Melt"}, {L"origami", L"Origami"},
    {L"ripple", L"Ripple"}, {L"blinds", L"Blinds"}, {L"scanline", L"Scanline"},
    {L"whirlpool", L"Whirlpool"}, {L"matrix", L"Matrix"}, {L"terminal", L"Terminal"},
    {L"anime", L"Slash"}, {L"spiderverse", L"Multiverse"}, {L"rift", L"Rift"},
    {L"pixelArt", L"Pixel"}, {L"shatteredGlass", L"Fracture"},
    {L"poltergeist", L"Poltergeist"}, {L"phantom", L"Phantom"},
    {L"malware", L"Malware"}, {L"crumple", L"Crumple"},
};

static int EncodeAnimPoolMask(std::wstring const& csv, AnimPoolItem const* items, int count) {
    const int allMask = (count >= 31) ? 0x7FFFFFFF : ((1 << count) - 1);
    if (csv.empty()) return allMask;
    int mask = 0;
    size_t pos = 0;
    while (pos < csv.size()) {
        size_t sep = csv.find_first_of(L",;|", pos);
        if (sep == std::wstring::npos) sep = csv.size();
        std::wstring_view tok = std::wstring_view(csv).substr(pos, sep - pos);
        while (!tok.empty() && iswspace(tok.front())) tok.remove_prefix(1);
        while (!tok.empty() && iswspace(tok.back())) tok.remove_suffix(1);
        if (!tok.empty()) {
            for (int i = 0; i < count; ++i) {
                if (tok == items[i].id) {
                    mask |= (1 << i);
                    break;
                }
            }
        }
        pos = sep + 1;
    }
    return mask ? mask : allMask;
}

static std::wstring FormatAnimPoolCsv(int mask, AnimPoolItem const* items, int count) {
    const int allMask = (count >= 31) ? 0x7FFFFFFF : ((1 << count) - 1);
    if ((mask & allMask) == allMask || (mask & allMask) == 0) return L"";
    std::wstring out;
    for (int i = 0; i < count; ++i) {
        if (mask & (1 << i)) {
            if (!out.empty()) out += L",";
            out += items[i].id;
        }
    }
    return out;
}

void SyncAnimSettingsFromConfig() {
    auto& s = g_settings;
    s.animEnabled = CfgBool(L"anim.enabled", true);
    s.animStyle = CfgStr(L"anim.style");
    if (s.animStyle != L"modern" && s.animStyle != L"classic" && s.animStyle != L"scale" &&
        s.animStyle != L"suction" && s.animStyle != L"magicLamp" && s.animStyle != L"accordion" &&
        s.animStyle != L"cardTuck" && s.animStyle != L"liquidDrop" && s.animStyle != L"taper" &&
        s.animStyle != L"random") {
        s.animStyle = L"modern";
    }
    s.animRestoreStyle = CfgStr(L"anim.restoreStyle");
    if (s.animRestoreStyle != L"match" && s.animRestoreStyle != L"modern" &&
        s.animRestoreStyle != L"classic" && s.animRestoreStyle != L"scale" &&
        s.animRestoreStyle != L"suction" && s.animRestoreStyle != L"magicLamp" &&
        s.animRestoreStyle != L"accordion" && s.animRestoreStyle != L"cardTuck" &&
        s.animRestoreStyle != L"liquidDrop" && s.animRestoreStyle != L"taper" &&
        s.animRestoreStyle != L"random") {
        s.animRestoreStyle = L"match";
    }
    s.animDurationMs = std::clamp(CfgInt(L"anim.durationMs", 450), 80, 1500);
    s.animOpen = CfgBool(L"anim.openAnimation", true);
    s.animMaximize = CfgBool(L"anim.maximizeAnimation", true);
    s.animMaximizeStyle = CfgStr(L"anim.maximizeStyle");
    if (s.animMaximizeStyle == L"morph") s.animMaximizeStyle = L"silk";
    else if (s.animMaximizeStyle == L"spring") s.animMaximizeStyle = L"fluidSpring";
    else if (s.animMaximizeStyle == L"zoom") s.animMaximizeStyle = L"glassLift";
    if (s.animMaximizeStyle != L"silk" && s.animMaximizeStyle != L"fluidSpring" &&
        s.animMaximizeStyle != L"glassLift" && s.animMaximizeStyle != L"random") {
        s.animMaximizeStyle = L"silk";
    }
    s.animUnmaximizeStyle = CfgStr(L"anim.unmaximizeStyle");
    if (s.animUnmaximizeStyle == L"morph") s.animUnmaximizeStyle = L"silk";
    else if (s.animUnmaximizeStyle == L"spring") s.animUnmaximizeStyle = L"fluidSpring";
    else if (s.animUnmaximizeStyle == L"zoom") s.animUnmaximizeStyle = L"glassLift";
    if (s.animUnmaximizeStyle != L"match" && s.animUnmaximizeStyle != L"silk" &&
        s.animUnmaximizeStyle != L"fluidSpring" && s.animUnmaximizeStyle != L"glassLift" &&
        s.animUnmaximizeStyle != L"random") {
        s.animUnmaximizeStyle = L"match";
    }
    s.animMaximizeDurationMs = std::clamp(CfgInt(L"anim.maximizeDurationMs", 260), 80, 1000);
    s.animLaunch = CfgBool(L"anim.launchAnimation", true);
    s.animLaunchStyle = CfgStr(L"anim.launchStyle");
    if (s.animLaunchStyle == L"hacker") s.animLaunchStyle = L"matrix";
    if (s.animLaunchStyle != L"match" && s.animLaunchStyle != L"pop" &&
        s.animLaunchStyle != L"glide" && s.animLaunchStyle != L"unfold" &&
        s.animLaunchStyle != L"fadeZoom" && s.animLaunchStyle != L"glitch" &&
        s.animLaunchStyle != L"fire" && s.animLaunchStyle != L"melt" &&
        s.animLaunchStyle != L"origami" && s.animLaunchStyle != L"ripple" &&
        s.animLaunchStyle != L"blinds" && s.animLaunchStyle != L"scanline" &&
        s.animLaunchStyle != L"whirlpool" && s.animLaunchStyle != L"suction" &&
        s.animLaunchStyle != L"magicLamp" && s.animLaunchStyle != L"accordion" &&
        s.animLaunchStyle != L"cardTuck" && s.animLaunchStyle != L"liquidDrop" &&
        s.animLaunchStyle != L"taper" && s.animLaunchStyle != L"matrix" &&
        s.animLaunchStyle != L"terminal" && s.animLaunchStyle != L"anime" &&
        s.animLaunchStyle != L"spiderverse" && s.animLaunchStyle != L"rift" &&
        s.animLaunchStyle != L"pixelArt" &&
        s.animLaunchStyle != L"poltergeist" && s.animLaunchStyle != L"phantom" &&
        s.animLaunchStyle != L"malware" && s.animLaunchStyle != L"crumple" &&
        s.animLaunchStyle != L"random") {
        s.animLaunchStyle = L"match";
    }
    s.animLaunchDurationMs = std::clamp(CfgInt(L"anim.launchDurationMs", 320), 80, 1200);
    s.animClose = CfgBool(L"anim.closeAnimation", true);
    s.animCloseStyle = CfgStr(L"anim.closeStyle");
    if (s.animCloseStyle == L"hacker") s.animCloseStyle = L"matrix";
    if (s.animCloseStyle == L"terminalCollapse") s.animCloseStyle = L"terminal";
    if (s.animCloseStyle != L"match" && s.animCloseStyle != L"snap" &&
        s.animCloseStyle != L"pop" && s.animCloseStyle != L"tv" &&
        s.animCloseStyle != L"shatter" && s.animCloseStyle != L"vortex" &&
        s.animCloseStyle != L"fire" && s.animCloseStyle != L"glitch" &&
        s.animCloseStyle != L"melt" && s.animCloseStyle != L"origami" &&
        s.animCloseStyle != L"ripple" && s.animCloseStyle != L"blinds" &&
        s.animCloseStyle != L"scanline" && s.animCloseStyle != L"whirlpool" &&
        s.animCloseStyle != L"suction" && s.animCloseStyle != L"magicLamp" &&
        s.animCloseStyle != L"accordion" && s.animCloseStyle != L"cardTuck" &&
        s.animCloseStyle != L"liquidDrop" && s.animCloseStyle != L"taper" &&
        s.animCloseStyle != L"matrix" && s.animCloseStyle != L"terminal" &&
        s.animCloseStyle != L"anime" && s.animCloseStyle != L"spiderverse" &&
        s.animCloseStyle != L"rift" &&
        s.animCloseStyle != L"pixelArt" && s.animCloseStyle != L"shatteredGlass" &&
        s.animCloseStyle != L"poltergeist" && s.animCloseStyle != L"phantom" &&
        s.animCloseStyle != L"malware" && s.animCloseStyle != L"crumple" &&
        s.animCloseStyle != L"random") {
        s.animCloseStyle = L"match";
    }
    s.animCloseDurationMs = std::clamp(CfgInt(L"anim.closeDurationMs", 380), 80, 1500);
    s.animCloseDirection = CfgStr(L"anim.closeDirection");
    if (s.animCloseDirection != L"up" && s.animCloseDirection != L"down" &&
        s.animCloseDirection != L"left" && s.animCloseDirection != L"right") {
        s.animCloseDirection = L"up";
    }
    s.animMinimizePool = CfgStr(L"anim.minimizePool");
    s.animRestorePool = CfgStr(L"anim.restorePool");
    s.animMaximizePool = CfgStr(L"anim.maximizePool");
    s.animUnmaximizePool = CfgStr(L"anim.unmaximizePool");
    s.animLaunchPool = CfgStr(L"anim.launchPool");
    s.animClosePool = CfgStr(L"anim.closePool");
    s.animEffectIntensity = std::clamp(CfgInt(L"anim.effectIntensity", 100), 30, 150);
    s.animHideAsClose = CfgBool(L"anim.hideAsClose", false);
    s.animMultiMonitor = CfgBool(L"anim.multiMonitor", false);
    s.animUnhideTaskbar = CfgBool(L"anim.unhideTaskbar", true);
    s.animUnhideDurationMs = std::clamp(CfgInt(L"anim.unhideDurationMs", 450), 0, 5000);
    s.animPunchyRestore = CfgBool(L"anim.punchyRestore", true);
    s.animDragWobble = CfgBool(L"anim.dragWobble", false);
    s.animTileCount = std::clamp(CfgInt(L"anim.tileCount", 35), 8, 96);
    s.animExcludedPrograms = CfgStr(L"anim.excludedPrograms");

    if (!g_isShellHost && !g_isAppProcess) {
        auto encodeMinEngine = [](std::wstring const& v, int fallback) {
            if (v == L"modern") return 0;
            if (v == L"classic") return 1;
            if (v == L"scale") return 2;
            if (v == L"suction") return 3;
            if (v == L"magicLamp") return 4;
            if (v == L"accordion") return 5;
            if (v == L"cardTuck") return 6;
            if (v == L"liquidDrop") return 7;
            if (v == L"taper") return 8;
            if (v == L"random") return 9;
            return fallback;
        };
        auto encodeMaxEngine = [](std::wstring const& v, int fallback) {
            if (v == L"silk") return 0;
            if (v == L"fluidSpring") return 1;
            if (v == L"glassLift") return 2;
            if (v == L"random") return 3;
            return fallback;
        };
        int styleCode = encodeMinEngine(s.animStyle, 0);
        int restoreStyleCode = (s.animRestoreStyle == L"match") ? -1 : encodeMinEngine(s.animRestoreStyle, -1);
        int maxStyleCode = encodeMaxEngine(s.animMaximizeStyle, 0);
        int unmaxStyleCode = (s.animUnmaximizeStyle == L"match") ? -1 : encodeMaxEngine(s.animUnmaximizeStyle, -1);
        int launchStyleCode = (s.animLaunchStyle == L"pop")          ? 1
                              : (s.animLaunchStyle == L"glide")      ? 2
                              : (s.animLaunchStyle == L"unfold")     ? 3
                              : (s.animLaunchStyle == L"fadeZoom")   ? 4
                              : (s.animLaunchStyle == L"glitch")     ? 5
                              : (s.animLaunchStyle == L"fire")       ? 6
                              : (s.animLaunchStyle == L"melt")       ? 7
                              : (s.animLaunchStyle == L"origami")    ? 8
                              : (s.animLaunchStyle == L"ripple")     ? 9
                              : (s.animLaunchStyle == L"blinds")     ? 10
                              : (s.animLaunchStyle == L"scanline")   ? 12
                              : (s.animLaunchStyle == L"whirlpool")  ? 14
                              : (s.animLaunchStyle == L"random")     ? 15
                              : (s.animLaunchStyle == L"suction")    ? 16
                              : (s.animLaunchStyle == L"magicLamp")  ? 17
                              : (s.animLaunchStyle == L"accordion")  ? 18
                              : (s.animLaunchStyle == L"cardTuck")   ? 19
                              : (s.animLaunchStyle == L"liquidDrop") ? 20
                              : (s.animLaunchStyle == L"taper")      ? 21
                              : (s.animLaunchStyle == L"matrix")      ? 22
                              : (s.animLaunchStyle == L"terminal")    ? 23
                              : (s.animLaunchStyle == L"anime")       ? 24
                              : (s.animLaunchStyle == L"spiderverse") ? 25
                              : (s.animLaunchStyle == L"pixelArt")    ? 26
                              : (s.animLaunchStyle == L"rift")        ? 27
                              : (s.animLaunchStyle == L"poltergeist") ? 28
                              : (s.animLaunchStyle == L"phantom")     ? 29
                              : (s.animLaunchStyle == L"malware")     ? 30
                              : (s.animLaunchStyle == L"crumple")     ? 31
                                                                      : 0;
        int closeStyleCode = (s.animCloseStyle == L"snap")          ? 1
                             : (s.animCloseStyle == L"pop")         ? 2
                             : (s.animCloseStyle == L"tv")          ? 3
                             : (s.animCloseStyle == L"shatter")     ? 4
                             : (s.animCloseStyle == L"vortex")      ? 5
                             : (s.animCloseStyle == L"fire")        ? 6
                             : (s.animCloseStyle == L"glitch")      ? 7
                             : (s.animCloseStyle == L"melt")        ? 8
                             : (s.animCloseStyle == L"origami")     ? 9
                             : (s.animCloseStyle == L"ripple")      ? 10
                             : (s.animCloseStyle == L"blinds")      ? 11
                             : (s.animCloseStyle == L"scanline")    ? 13
                             : (s.animCloseStyle == L"whirlpool")   ? 15
                             : (s.animCloseStyle == L"random")      ? 16
                             : (s.animCloseStyle == L"suction")     ? 17
                             : (s.animCloseStyle == L"magicLamp")   ? 18
                             : (s.animCloseStyle == L"accordion")   ? 19
                             : (s.animCloseStyle == L"cardTuck")    ? 20
                             : (s.animCloseStyle == L"liquidDrop")  ? 21
                             : (s.animCloseStyle == L"taper")       ? 22
                             : (s.animCloseStyle == L"matrix")      ? 23
                             : (s.animCloseStyle == L"terminal")    ? 24
                             : (s.animCloseStyle == L"anime")          ? 25
                             : (s.animCloseStyle == L"spiderverse")    ? 26
                             : (s.animCloseStyle == L"pixelArt")       ? 27
                             : (s.animCloseStyle == L"shatteredGlass") ? 28
                             : (s.animCloseStyle == L"rift")           ? 29
                             : (s.animCloseStyle == L"poltergeist")    ? 30
                             : (s.animCloseStyle == L"phantom")        ? 31
                             : (s.animCloseStyle == L"malware")        ? 32
                             : (s.animCloseStyle == L"crumple")        ? 33
                                                                       : 0;
        int dirCode = (s.animCloseDirection == L"left")  ? 0
                      : (s.animCloseDirection == L"right") ? 1
                      : (s.animCloseDirection == L"down")  ? 3
                                                           : 2;
        int minPoolMask = EncodeAnimPoolMask(s.animMinimizePool, kAnimMinimizeItems, (int)ARRAYSIZE(kAnimMinimizeItems));
        int resPoolMask = EncodeAnimPoolMask(s.animRestorePool, kAnimMinimizeItems, (int)ARRAYSIZE(kAnimMinimizeItems));
        int maxPoolMask = EncodeAnimPoolMask(s.animMaximizePool, kAnimMaximizeItems, (int)ARRAYSIZE(kAnimMaximizeItems));
        int unmaxPoolMask = EncodeAnimPoolMask(s.animUnmaximizePool, kAnimMaximizeItems, (int)ARRAYSIZE(kAnimMaximizeItems));
        int launchPoolMask = EncodeAnimPoolMask(s.animLaunchPool, kAnimLaunchItems, (int)ARRAYSIZE(kAnimLaunchItems));
        int closePoolMask = EncodeAnimPoolMask(s.animClosePool, kAnimCloseItems, (int)ARRAYSIZE(kAnimCloseItems));

        Wh_SetIntValue(L"mg_enabled", s.animEnabled ? 1 : 0);
        Wh_SetIntValue(L"mg_style", styleCode);
        Wh_SetIntValue(L"mg_restoreStyle", restoreStyleCode);
        Wh_SetIntValue(L"mg_duration", s.animDurationMs);
        Wh_SetIntValue(L"mg_open", s.animOpen ? 1 : 0);
        Wh_SetIntValue(L"mg_maxAnim", s.animMaximize ? 1 : 0);
        Wh_SetIntValue(L"mg_maxStyle", maxStyleCode);
        Wh_SetIntValue(L"mg_unmaxStyle", unmaxStyleCode);
        Wh_SetIntValue(L"mg_maxDur", s.animMaximizeDurationMs);
        Wh_SetIntValue(L"mg_launch", s.animLaunch ? 1 : 0);
        Wh_SetIntValue(L"mg_launchStyle", launchStyleCode);
        Wh_SetIntValue(L"mg_launchDur", s.animLaunchDurationMs);
        Wh_SetIntValue(L"mg_close", s.animClose ? 1 : 0);
        Wh_SetIntValue(L"mg_closeStyle", closeStyleCode);
        Wh_SetIntValue(L"mg_closeDur", s.animCloseDurationMs);
        Wh_SetIntValue(L"mg_closeDir", dirCode);
        Wh_SetIntValue(L"mg_minPoolMask", minPoolMask);
        Wh_SetIntValue(L"mg_resPoolMask", resPoolMask);
        Wh_SetIntValue(L"mg_maxPoolMask", maxPoolMask);
        Wh_SetIntValue(L"mg_unmaxPoolMask", unmaxPoolMask);
        Wh_SetIntValue(L"mg_launchPoolMask", launchPoolMask);
        Wh_SetIntValue(L"mg_closePoolMask", closePoolMask);
        Wh_SetIntValue(L"mg_intensity", s.animEffectIntensity);
        Wh_SetIntValue(L"mg_hideAsClose", s.animHideAsClose ? 1 : 0);
        Wh_SetIntValue(L"mg_multiMon", s.animMultiMonitor ? 1 : 0);
        Wh_SetIntValue(L"mg_unhide", s.animUnhideTaskbar ? 1 : 0);
        Wh_SetIntValue(L"mg_unhideMs", s.animUnhideDurationMs);
        Wh_SetIntValue(L"mg_punchy", s.animPunchyRestore ? 1 : 0);
        Wh_SetIntValue(L"mg_dragWobble", s.animDragWobble ? 1 : 0);
        Wh_SetIntValue(L"mg_tiles", s.animTileCount);
        Wh_SetIntValue(L"mg_dockEnabled", s.dockEnabled ? 1 : 0);
        Wh_SetStringValue(L"mg_excluded", s.animExcludedPrograms.c_str());

        uint32_t mh = 2166136261u;
        auto mixM = [&](int v) {
            mh ^= (uint32_t)v;
            mh *= 16777619u;
        };
        mixM(s.animEnabled ? 1 : 0);
        mixM(styleCode);
        mixM(restoreStyleCode);
        mixM(s.animDurationMs);
        mixM(s.animOpen ? 1 : 0);
        mixM(s.animMaximize ? 1 : 0);
        mixM(maxStyleCode);
        mixM(unmaxStyleCode);
        mixM(s.animMaximizeDurationMs);
        mixM(s.animLaunch ? 1 : 0);
        mixM(launchStyleCode);
        mixM(s.animLaunchDurationMs);
        mixM(s.animClose ? 1 : 0);
        mixM(closeStyleCode);
        mixM(s.animCloseDurationMs);
        mixM(dirCode);
        mixM(minPoolMask);
        mixM(resPoolMask);
        mixM(maxPoolMask);
        mixM(unmaxPoolMask);
        mixM(launchPoolMask);
        mixM(closePoolMask);
        mixM(s.animEffectIntensity);
        mixM(s.animHideAsClose ? 1 : 0);
        mixM(s.animMultiMonitor ? 1 : 0);
        mixM(s.animUnhideTaskbar ? 1 : 0);
        mixM(s.animUnhideDurationMs);
        mixM(s.animPunchyRestore ? 1 : 0);
        mixM(s.animDragWobble ? 1 : 0);
        mixM(s.animTileCount);
        mixM(s.dockEnabled ? 1 : 0);
        for (wchar_t ch : s.animExcludedPrograms) mixM((int)ch);
        int mSig = (int)(mh & 0x7FFFFFFFu);
        if (mSig == 0) mSig = 1;
        Wh_SetIntValue(L"mg_sig", mSig);
    }
}

Color DockBadgeAccentColor(bool lightDock);

void LoadSettings() {
    EnsureConfigLoaded();
    g_rightClickMenu = Wh_GetIntSetting(L"rightClickMenu") != 0;

    auto& s = g_settings;
    auto percent = [](PCWSTR name) { return std::clamp(CfgInt(name, 0), 0, 100); };
    auto padding = [](PCWSTR name) { return std::clamp(CfgInt(name, 0), 0, 20); };

    s.dockEnabled = CfgBool(L"dockSize.enabled", true);
    s.size = percent(L"dockSize.size");
    s.paddingH = padding(L"dockSize.paddingHorizontal");
    s.paddingV = padding(L"dockSize.paddingVertical");
    s.spacing = padding(L"dockSize.iconSpacing");
    s.scale = 1.0f + percent(L"dockSize.magnification") / 100.0f;
    s.range = percent(L"dockSize.magnificationRange");
    s.animationMs = std::clamp(CfgInt(L"dockSize.animationSpeed", 100), 0, 1000);
    s.autoHide = (AutoHide)ChoiceSetting(L"dockSize.autoHide",
                                         {L"hybrid", L"maximized", L"always", L"never"}, 0);
    s.fullDockBehavior = (FullDockBehavior)ChoiceSetting(
        L"dockSize.fullDockBehavior", {L"hybrid", L"overflow", L"shrink"}, 0);
    s.magCurve = (MagCurve)ChoiceSetting(
        L"dockSize.magCurve", {L"bell", L"sharp", L"wave", L"bounce"}, 0);
    s.dockMonitorMode = (DockMonitorMode)ChoiceSetting(
        L"dockSize.monitorMode", {L"all", L"primary", L"active"}, 0);
    s.dockShowInScreenshots = CfgBool(L"dockSize.showInScreenshots", true);
    s.dockOffsetX = std::clamp(CfgInt(L"dockSize.offsetX", 0), -400, 400);
    s.dockOffsetY = std::clamp(CfgInt(L"dockSize.offsetY", 0), -10, 60);

    {
        std::wstring th = CfgStr(L"ui.theme");
        s.globalLook = LookSetting(L"global");
        if (th == L"darkGlass" || (th == L"glass" && s.globalLook.background == Background::Dark)) {
            s.globalAppearance = GlobalAppearance::DarkGlass;
        } else if (th == L"auto") {
            s.globalAppearance = GlobalAppearance::Auto;
        } else if (th == L"dark") {
            s.globalAppearance = GlobalAppearance::Dark;
        } else if (th == L"light") {
            s.globalAppearance = GlobalAppearance::Light;
        } else {
            s.globalAppearance = GlobalAppearance::LightGlass;
        }
        s.powerSaverEnabled = CfgBool(L"ui.powerSaver", false);
        s.powerSaverTheme = CfgStr(L"ui.powerSaverTheme");
        if (s.powerSaverTheme != L"dark" && s.powerSaverTheme != L"light") s.powerSaverTheme = L"auto";
        s.powerSaverThreshold = std::clamp(CfgInt(L"ui.powerSaverThreshold", 20), 5, 50);
        g_powerSaverActive.store(ComputePowerSaverActive(s.powerSaverEnabled, s.powerSaverThreshold),
                                 std::memory_order_relaxed);
    }

    auto loadBgImage = [](std::wstring const& pfx, int defOp, bool hasKeepTint,
                          bool defSolid = false, bool hasBackdropBlur = false,
                          BgImageSource defSrc = BgImageSource::Sync, bool isMaster = false) {
        BgImageSpec b;
        if (isMaster) {
            b.source = BgImageSource::Custom;
        } else {
            b.source = (BgImageSource)ChoiceSetting((pfx + L"Source").c_str(),
                                                    {L"sync", L"custom", L"none"}, (int)defSrc);
        }
        b.path = PathSetting(pfx.c_str());
        std::wstring mode = CfgStr(pfx + L"Mode");
        b.solid = mode.empty() ? defSolid : (mode == L"solid");
        b.backdropBlur = hasBackdropBlur ? CfgBool(pfx + L"BackdropBlur", true) : false;
        b.backdropBlurAmount = hasBackdropBlur
                                   ? std::clamp(CfgInt(pfx + L"BackdropBlurAmount", 16), 0, 100)
                                   : 0;
        b.opacity = std::clamp(CfgInt(pfx + L"Opacity", defOp), 0, 100);
        b.blur = std::clamp(CfgInt(pfx + L"Blur", 0), 0, 100);
        b.cropX = std::clamp(CfgInt(pfx + L"CropX", 500), 0, 1000);
        b.cropY = std::clamp(CfgInt(pfx + L"CropY", 500), 0, 1000);
        b.cropZoom = std::clamp(CfgInt(pfx + L"CropZoom", 100), 100, 400);
        b.keepTint = hasKeepTint ? CfgBool(pfx + L"KeepTint", true) : true;
        return b;
    };
    s.allBgImage = loadBgImage(L"all.bgImage", 65, true, false, true, BgImageSource::Custom, true);
    s.dockLook = LookSetting(L"dockColor");
    s.dockChameleon = CfgBool(L"dockColor.chameleon", false);
    s.dockChameleonStrength = std::clamp(CfgInt(L"dockColor.chameleonStrength", 55), 10, 100);
    s.dockGlassTint = CfgBool(L"dockColor.glassTint", false);
    if (!HexSetting(L"dockColor.glassTintColor", s.dockGlassTintColor)) {
        s.dockGlassTintColor[0] = 0x4A; s.dockGlassTintColor[1] = 0x90; s.dockGlassTintColor[2] = 0xE2;
    }
    s.dockGlassTintStrength = std::clamp(CfgInt(L"dockColor.glassTintStrength", 40), 5, 100);

    auto loadTriEdge = [](PCWSTR key) -> int {
        int c = ChoiceSetting(key, {L"sync", L"on", L"off"}, 0);
        return (c == 1) ? 1 : (c == 2 ? -1 : 0);
    };
    s.spotlightGlassEdge = loadTriEdge(L"spotlightColor.glassEdge");
    s.spotlightTopCapMode = ChoiceSetting(L"spotlightColor.topCapMode", {L"default", L"custom", L"off"}, 0);
    if (!HexSetting(L"spotlightColor.topCapColor", s.spotlightTopCapColor)) {
        s.spotlightTopCapColor[0] = 0x10; s.spotlightTopCapColor[1] = 0x16; s.spotlightTopCapColor[2] = 0x26;
    }
    s.spotlightTopCapOpacity = std::clamp(CfgInt(L"spotlightColor.topCapOpacity", 86), 0, 100);
    s.spotlightGridTopCap = CfgBool(L"spotlightColor.gridTopCap", false);
    s.spotlightBlurTintMode = ChoiceSetting(L"spotlightColor.blurTintMode", {L"sync", L"custom", L"off"}, 0);
    if (!HexSetting(L"spotlightColor.blurTintColor", s.spotlightBlurTintColor)) {
        s.spotlightBlurTintColor[0] = 0x4A; s.spotlightBlurTintColor[1] = 0x90; s.spotlightBlurTintColor[2] = 0xE2;
    }
    s.spotlightBlurTintStrength = std::clamp(CfgInt(L"spotlightColor.blurTintStrength", 35), 5, 100);

    s.siriOrbTopCapMode = ChoiceSetting(L"siri.orbTopCapMode", {L"sync", L"custom", L"off"}, 0);
    if (!HexSetting(L"siri.orbTopCapColor", s.siriOrbTopCapColor)) {
        s.siriOrbTopCapColor[0] = 0x10; s.siriOrbTopCapColor[1] = 0x16; s.siriOrbTopCapColor[2] = 0x26;
    }
    s.siriOrbTintMode = ChoiceSetting(L"siri.orbTintMode", {L"sync", L"custom", L"off"}, 0);
    if (!HexSetting(L"siri.orbTintColor", s.siriOrbTintColor)) {
        s.siriOrbTintColor[0] = 0x4A; s.siriOrbTintColor[1] = 0x90; s.siriOrbTintColor[2] = 0xE2;
    }
    s.siriUserBubbleMode = ChoiceSetting(L"siri.userBubbleMode", {L"auto", L"accent", L"tint", L"custom"}, 0);
    if (!HexSetting(L"siri.userBubbleColor", s.siriUserBubbleColor)) {
        s.siriUserBubbleColor[0] = 0x3B; s.siriUserBubbleColor[1] = 0x82; s.siriUserBubbleColor[2] = 0xF6;
    }
    s.siriAiBubbleCard = CfgBool(L"siri.aiBubbleCard", false);

    s.stackGlassEdge = loadTriEdge(L"stackColor.glassEdge");
    s.stackTopCapMode = ChoiceSetting(L"stackColor.topCapMode", {L"off", L"sync", L"custom"}, 0);
    if (!HexSetting(L"stackColor.topCapColor", s.stackTopCapColor)) {
        s.stackTopCapColor[0] = 0x10; s.stackTopCapColor[1] = 0x16; s.stackTopCapColor[2] = 0x26;
    }
    s.stackBlurTintMode = ChoiceSetting(L"stackColor.blurTintMode", {L"sync", L"custom", L"off"}, 0);
    if (!HexSetting(L"stackColor.blurTintColor", s.stackBlurTintColor)) {
        s.stackBlurTintColor[0] = 0x4A; s.stackBlurTintColor[1] = 0x90; s.stackBlurTintColor[2] = 0xE2;
    }
    s.stackBlurTintStrength = std::clamp(CfgInt(L"stackColor.blurTintStrength", 35), 5, 100);

    s.hudTintMode = ChoiceSetting(L"hud.tintMode", {L"sync", L"custom", L"off"}, 0);
    if (!HexSetting(L"hud.tintColor", s.hudTintColor)) {
        s.hudTintColor[0] = 0x4A; s.hudTintColor[1] = 0x90; s.hudTintColor[2] = 0xE2;
    }
    s.hudTintStrength = std::clamp(CfgInt(L"hud.tintStrength", 40), 5, 100);
    s.dockBgImage = loadBgImage(L"dockColor.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.trayLook = LookSetting(L"trayColor");
    s.trayMatchDock = (s.trayLook.background == Background::Sync);
    s.trayBgImage = loadBgImage(L"trayColor.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.switcherBgImage = loadBgImage(L"switcherColor.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.switcherCardBgImage = loadBgImage(L"switcherColor.cardBgImage", 82, true, false, false, BgImageSource::None);
    s.previewBgImage = loadBgImage(L"previewColor.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.menuBgImage = loadBgImage(L"menuColor.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.stackBgImage = loadBgImage(L"stackColor.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.spotlightBarBgImage = loadBgImage(L"spotlightColor.barBgImage", 70, true, false, true, BgImageSource::Sync);
    s.spotlightBgImage = loadBgImage(L"spotlightColor.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.hudBgImage = loadBgImage(L"hud.bgImage", 70, true, false, true, BgImageSource::Sync);
    s.hudBarBgImage = loadBgImage(L"hud.barBgImage", 95, false, true, false, BgImageSource::None);
    s.dialDiscBgImage = loadBgImage(L"hud.dial.discBgImage", 92, false, true, true, BgImageSource::Sync);
    s.dialPipeBgImage = loadBgImage(L"hud.dial.pipeBgImage", 70, false, false, true, BgImageSource::Sync);
    s.dialArcBgImage = loadBgImage(L"hud.dial.arcBgImage", 96, false, true, false, BgImageSource::None);
    s.tooltipBgImage = loadBgImage(L"additional.tooltipBgImage", 90, true, false, false, BgImageSource::Sync);
    s.tooltipBackground = (Background)ChoiceSetting(
        L"additional.tooltipBackground",
        {L"light", L"dark", L"system", L"custom", L"none", L"sync"}, 5);
    s.tooltipOpacity = std::clamp(CfgInt(L"additional.tooltipOpacity", 82), 0, 100);
    s.tooltipShowInScreenshots = CfgBool(L"additional.tooltipShowInScreenshots", true);
    s.switcherShowInScreenshots = CfgBool(L"switcherColor.showInScreenshots", true);
    s.menuShowInScreenshots = CfgBool(L"menuColor.showInScreenshots", true);
    s.dockBrightnessLimit =
        CfgBool(L"dockColor.capBrightness", true) ? percent(L"dockColor.brightnessLimit") : 100;
    s.trayBrightnessLimit =
        CfgBool(L"trayColor.capBrightness", true) ? percent(L"trayColor.brightnessLimit") : 100;
    s.switcherLook = LookSetting(L"switcherColor");
    s.switcherEnabled = CfgBool(L"switcherColor.enabled", true);
    s.previewStyleEnabled = CfgBool(L"switcherColor.previewEnabled", true);
    s.taskViewBgEnabled = CfgBool(L"switcherColor.taskViewBgEnabled", true);
    s.switcherCardStyle = (SwitcherCardStyle)ChoiceSetting(
        L"switcherColor.cardStyle", {L"sync", L"light", L"dark", L"custom", L"default"}, 0);
    if (!HexSetting(L"switcherColor.cardColor", s.switcherCardColor)) {
        s.switcherCardColor[0] = 0x2A;
        s.switcherCardColor[1] = 0x2C;
        s.switcherCardColor[2] = 0x34;
    }
    s.switcherCardOpacity = std::clamp(CfgInt(L"switcherColor.cardOpacity", 82), 10, 100);
    s.switcherCardRoundness = std::clamp(CfgInt(L"switcherColor.cardRoundness", 8), 0, 20);
    s.switcherCardBorder = (SwitcherCardBorder)ChoiceSetting(
        L"switcherColor.cardBorderMode", {L"accent", L"sync", L"custom", L"default"}, 0);
    s.switcherCardBorderStyle = (SwitcherCardBorderStyle)ChoiceSetting(
        L"switcherColor.cardBorderStyle",
        {L"liquidGlass", L"auroraPrism", L"neonGlow", L"floatingPill", L"sideRails",
         L"proViewfinder", L"titaniumChrome"},
        0);
    s.switcherCardBorderThickness = std::clamp(CfgInt(L"switcherColor.cardBorderThickness", 3), 1, 6);
    if (!HexSetting(L"switcherColor.cardBorderColor", s.switcherCardBorderColor)) {
        s.switcherCardBorderColor[0] = 0x00;
        s.switcherCardBorderColor[1] = 0x78;
        s.switcherCardBorderColor[2] = 0xD4;
    }
    s.switcherCardBorderColor2Custom = HexSetting(L"switcherColor.cardBorderColor2", s.switcherCardBorderColor2);
    if (!s.switcherCardBorderColor2Custom) {
        s.switcherCardBorderColor2[0] = 0xBF;
        s.switcherCardBorderColor2[1] = 0x5A;
        s.switcherCardBorderColor2[2] = 0xF2;
    }
    s.switcherBrightnessLimit =
        CfgBool(L"switcherColor.capBrightness", true) ? percent(L"switcherColor.brightnessLimit") : 100;
    s.previewLook = LookSetting(L"previewColor");
    s.previewBrightnessLimit =
        CfgBool(L"previewColor.capBrightness", true) ? percent(L"previewColor.brightnessLimit") : 100;
    s.menuLook = LookSetting(L"menuColor");
    s.menuStyleEnabled = CfgBool(L"menuColor.enabled", true);
    s.menuBlurWin32 = CfgBool(L"menuColor.blurWin32Menus", true);
    s.menuWin32AccentHover = CfgBool(L"menuColor.win32AccentHover", true);
    s.menuBrightnessLimit =
        CfgBool(L"menuColor.capBrightness", true) ? percent(L"menuColor.brightnessLimit") : 100;
    s.stackLook = LookSetting(L"stackColor");
    s.stackBrightnessLimit =
        CfgBool(L"stackColor.capBrightness", true) ? percent(L"stackColor.brightnessLimit") : 100;
    s.spotlightLook = LookSetting(L"spotlightColor");
    s.spotlightBrightnessLimit =
        CfgBool(L"spotlightColor.capBrightness", true) ? percent(L"spotlightColor.brightnessLimit") : 100;
    auto loadGlassParams = [](std::wstring const& grp) {
        GlassParams gp;
        gp.style = (GlassStyle)ChoiceSetting(
            (grp + L".glassEdgeStyle").c_str(),
            {L"lens", L"reflection", L"stretch", L"bevel", L"dome", L"wave", L"off", L"sync"}, 6);
        gp.depth = (float)std::clamp(CfgInt(grp + L".glassEdgeDepth", 17), 2, 100);
        gp.strength = std::clamp(CfgInt(grp + L".glassEdgeStrength", 120), 0, 150) / 100.0f;
        gp.blur = std::clamp(CfgInt(grp + L".glassBlur", 3), 0, 100);
        return gp;
    };
    s.glassStyle = (GlassStyle)ChoiceSetting(
        L"liquidGlass.edgeStyle",
        {L"lens", L"reflection", L"stretch", L"bevel", L"dome", L"wave", L"off"}, 6);
    s.glassDepth = (float)std::clamp(CfgInt(L"liquidGlass.edgeDepth", 17), 2, 100);
    s.glassStrength = std::clamp(CfgInt(L"liquidGlass.edgeStrength", 120), 0, 150) / 100.0f;
    s.glassBlur = std::clamp(CfgInt(L"liquidGlass.blur", 3), 0, 100);
    s.glassDispersion = std::clamp(CfgInt(L"liquidGlass.dispersion", 20), 0, 100);
    s.glassVibrancy = std::clamp(CfgInt(L"liquidGlass.vibrancy", 118), 100, 160);
    s.glassGrain = std::clamp(CfgInt(L"liquidGlass.grain", 4), 0, 20);
    s.glassCaustic = CfgBool(L"liquidGlass.caustic", true);
    s.glassCausticIntensity = std::clamp(CfgInt(L"liquidGlass.causticIntensity", 100), 0, 200);
    s.glassRipple = CfgBool(L"liquidGlass.ripple", false);
    s.switcherGlass = loadGlassParams(L"switcherColor");
    s.previewGlass = loadGlassParams(L"previewColor");
    s.trayGlass = loadGlassParams(L"trayColor");

    {
        std::wstring hs = CfgStr(L"hud.style");
        if (hs == L"hybrid") hs = L"rotaryDial";
        int idx = 2;
        int i = 0;
        for (PCWSTR opt : {L"tahoe", L"classic", L"iosVertical", L"iosHorizontal", L"rotaryDial",
                           L"win11Glass", L"windowsDefault", L"none"}) {
            if (hs == opt) {
                idx = i;
                break;
            }
            i++;
        }
        s.hudStyle = (HudStyle)idx;
    }
    s.hudEnabled =
        (s.hudStyle != HudStyle::WindowsDefault && s.hudStyle != HudStyle::None);
    s.hudAnimStyle = (HudAnimStyle)ChoiceSetting(
        L"hud.animStyle",
        {L"tactileSlide", L"liquidPop", L"dynamicIsland", L"elasticStretch", L"glassUnfold",
         L"smoothFade", L"none"},
        0);
    s.hudAnimSpeed = std::clamp(CfgInt(L"hud.animSpeed", 100), 50, 200);
    s.hudGlideSpeed = std::clamp(CfgInt(L"hud.glideSpeed", 75), 0, 100);
    s.hudHideNativeOsd = CfgBool(L"hud.hideNativeOsd", true);
    s.hudShowInScreenshots = CfgBool(L"hud.showInScreenshots", true);
    s.hudShowVolume = CfgBool(L"hud.showVolume", true);
    s.hudShowBrightness = CfgBool(L"hud.showBrightness", true);
    s.hudShowMicMute = CfgBool(L"hud.showMicMute", true);
    s.hudShowCapsLock = CfgBool(L"hud.showCapsLock", false);
    s.hudShowDesktop = CfgBool(L"hud.showDesktop", true);
    s.hudDockScrollVolume = CfgBool(L"hud.dockScrollVolume", true);
    s.hudScrollStep = std::clamp(CfgInt(L"hud.scrollStep", 2), 1, 10);
    s.hudInteractive = CfgBool(L"hud.interactive", true);
    s.hudHideFullscreen = CfgBool(L"hud.hideFullscreen", false);
    s.hudHideWithOtherPanels = CfgBool(L"hud.hideWithOtherPanels", true);
    s.hudSoundEnabled = CfgBool(L"hud.soundEnabled", false);
    s.hudSoundStyle = CfgStr(L"hud.soundStyle");
    if (s.hudSoundStyle != L"appleBubble" && s.hudSoundStyle != L"soapBubble" &&
        s.hudSoundStyle != L"softPop" && s.hudSoundStyle != L"mechDial" &&
        s.hudSoundStyle != L"appleTink" && s.hudSoundStyle != L"appleTock" &&
        s.hudSoundStyle != L"custom") {
        s.hudSoundStyle = L"appleBubble";
    }
    s.hudSoundCustom = PathSetting(L"hud.soundCustom");
    s.hudSoundVolume = std::clamp(CfgInt(L"hud.soundVolume", 75), 10, 100);
    auto loadStyleCfg = [](std::wstring const& pfx, int defPos, int defW, int minW, int maxW,
                           int defH, int minH, int maxH, int defR) {
        HudStyleConfig sc;
        sc.position = (HudPosition)ChoiceSetting(
            (pfx + L".position").c_str(),
            {L"topRight", L"topCenter", L"topLeft", L"leftCenter", L"rightCenter",
             L"bottomCenter", L"bottomRight", L"bottomLeft", L"center"},
            defPos);
        sc.width = std::clamp(CfgInt(pfx + L".width", defW), minW, maxW);
        sc.height = std::clamp(CfgInt(pfx + L".height", defH), minH, maxH);
        sc.roundness = std::clamp(CfgInt(pfx + L".roundness", defR), 0, 100);
        sc.theme = (HudThemeMode)ChoiceSetting((pfx + L".theme").c_str(),
                                               {L"sync", L"dark", L"light"}, 0);
        return sc;
    };
    s.hudIosVert = loadStyleCfg(L"hud.iosVert", 3, 48, 32, 120, 186, 100, 320, 100);
    s.hudIosHorz = loadStyleCfg(L"hud.iosHorz", 5, 254, 140, 440, 46, 28, 100, 100);
    s.hudTahoe = loadStyleCfg(L"hud.tahoe", 5, 268, 160, 460, 48, 30, 96, 100);
    s.hudClassic = loadStyleCfg(L"hud.classic", 5, 168, 110, 280, 168, 110, 280, 46);
    {
        HudStyleConfig dc;
        dc.position = (HudPosition)ChoiceSetting(
            L"hud.dial.position",
            {L"topRight", L"topCenter", L"topLeft", L"leftCenter", L"rightCenter",
             L"bottomCenter", L"bottomRight", L"bottomLeft", L"center"},
            3);
        int dialSz = std::clamp(CfgInt(L"hud.dial.size", 220), 140, 320);
        dc.width = dialSz;
        dc.height = dialSz;
        dc.roundness = 100;
        dc.theme = (HudThemeMode)ChoiceSetting(L"hud.dial.theme", {L"sync", L"dark", L"light"}, 0);
        s.hudDial = dc;
    }
    s.hudWin11 = loadStyleCfg(L"hud.win11", 5, 216, 140, 420, 48, 30, 96, 28);
    s.hudDesktopPosition = (HudPosition)ChoiceSetting(
        L"hud.desktop.position",
        {L"topRight", L"topCenter", L"topLeft", L"leftCenter", L"rightCenter",
         L"bottomCenter", L"bottomRight", L"bottomLeft", L"center"},
        5);
    s.hudOffsetX = std::clamp(CfgInt(L"hud.offsetX", 0), -500, 500);
    s.hudOffsetY = std::clamp(CfgInt(L"hud.offsetY", 0), -500, 500);
    if (!HexSetting(L"hud.dial.accentColor", s.hudDialAccentColor)) {
        s.hudDialAccentColor[0] = 0xFF;
        s.hudDialAccentColor[1] = 0x3B;
        s.hudDialAccentColor[2] = 0x30;
    }
    {
        std::wstring rawCircle = CfgStr(L"hud.dial.circleColor");
        // Treat empty or legacy default (#0A0A0D) as Auto so Light Mode uses pearl white.
        if (rawCircle.empty() || rawCircle == L"#0A0A0D" || rawCircle == L"#0a0a0d") {
            s.hudDialCircleCustom = false;
            s.hudDialCircleColor[0] = 0x0A;
            s.hudDialCircleColor[1] = 0x0A;
            s.hudDialCircleColor[2] = 0x0D;
        } else {
            s.hudDialCircleCustom = ParseHexColor(rawCircle, s.hudDialCircleColor);
        }
    }
    s.hudDialCircleBlur = CfgBool(L"hud.dial.circleBlur", false);
    s.hudDialCircleOpacity = std::clamp(CfgInt(L"hud.dial.circleOpacity", 78), 0, 100);
    s.hudDialCircleBorder = CfgBool(L"hud.dial.circleBorder", false);
    s.hudMonitorMode = (HudMonitorMode)ChoiceSetting(
        L"hud.monitorMode", {L"cursor", L"primary", L"active"}, 0);
    s.hudScale = std::clamp(CfgInt(L"hud.scale", 100), 70, 150);
    s.hudTimeoutMs = std::clamp(CfgInt(L"hud.timeoutMs", 1500), 600, 4000);
    s.hudShowPercent = CfgBool(L"hud.showPercent", true);
    s.hudBarStyle = (HudBarStyle)ChoiceSetting(
        L"hud.barStyle", {L"auto", L"continuous", L"segmented"}, 0);
    s.hudBarColorMode = (HudBarColorMode)ChoiceSetting(
        L"hud.barColorMode", {L"auto", L"accent", L"custom"}, 0);
    if (!HexSetting(L"hud.barCustomColor", s.hudBarCustomColor)) {
        s.hudBarCustomColor[0] = 0x00;
        s.hudBarCustomColor[1] = 0x7A;
        s.hudBarCustomColor[2] = 0xFF;
    }
    s.hudInkColorMode = (HudInkColorMode)ChoiceSetting(
        L"hud.inkColorMode", {L"auto", L"light", L"dark", L"custom"}, 0);
    if (!HexSetting(L"hud.inkCustomColor", s.hudInkCustomColor)) {
        s.hudInkCustomColor[0] = 0x4A;
        s.hudInkCustomColor[1] = 0x4C;
        s.hudInkCustomColor[2] = 0x54;
    }
    s.hudShowBorder = CfgBool(L"hud.showBorder", true);
    s.hudLook = LookSetting(L"hud");
    s.hudBrightnessLimit =
        CfgBool(L"hud.capBrightness", true) ? percent(L"hud.brightnessLimit") : 100;
    s.hudGlass = loadGlassParams(L"hud");
    s.hudGlassDispersionScale = std::clamp(CfgInt(L"hud.glassDispersionScale", 100), 0, 200);
    s.trayPaddingX = std::clamp(CfgInt(L"trayColor.paddingX", 9), 0, 24);
    s.trayPaddingY = std::clamp(CfgInt(L"trayColor.paddingY", 9), 0, 20);
    s.trayOffsetX = std::clamp(CfgInt(L"trayColor.offsetX", 0), -120, 120);
    s.trayOffsetY = std::clamp(CfgInt(L"trayColor.offsetY", 0), -12, 40);
    s.trayRoundness = std::clamp(CfgInt(L"trayColor.roundness", 84), 0, 100);
    s.trayStyleOverflow = CfgBool(L"trayColor.styleOverflow", true);
    s.trayHideTooltips = CfgBool(L"trayColor.hideTooltips", true);
    s.trayShadow = CfgBool(L"trayColor.shadow", true);
    s.trayShadowAuto = !HexSetting(L"trayColor.shadowColor", s.trayShadowColor);
    s.trayShadowOpacity = percent(L"trayColor.shadowOpacity") / 100.0f;
    s.trayShadowBlur = (float)std::clamp(CfgInt(L"trayColor.shadowBlur", 6), 0, 20);
    s.trayShadowX = (float)std::clamp(CfgInt(L"trayColor.shadowOffsetX", 0), -10, 10);
    s.trayShadowY = (float)std::clamp(CfgInt(L"trayColor.shadowOffsetY", 1), -10, 10);

    s.hideStart = CfgBool(L"dockItems.hideStart", true);
    s.explorerFirst = CfgBool(L"dockItems.explorerFirst", true);
    s.recycleBin = CfgBool(L"dockItems.recycleBin", true);
    s.allowMoveStartTrash = CfgBool(L"dockItems.allowMoveStartTrash", false);
    s.startPos = (WidgetPlacement)ChoiceSetting(L"dockItems.startPos", {L"right", L"center", L"left", L"custom"}, 2);
    s.startSlot = std::clamp(CfgInt(L"dockItems.startSlot", 1), 1, 60);
    s.startOrder = std::clamp(CfgInt(L"dockItems.startOrder", -10), -100, 999);
    s.trashPos = (WidgetPlacement)ChoiceSetting(L"dockItems.trashPos", {L"right", L"center", L"left", L"custom"}, 0);
    s.trashSlot = std::clamp(CfgInt(L"dockItems.trashSlot", 1), 1, 60);
    s.trashOrder = std::clamp(CfgInt(L"dockItems.trashOrder", 900), -100, 999);
    s.highResIcons = CfgBool(L"dockItems.highResIcons", true);
    s.tooltips = CfgBool(L"dockItems.tooltips", true);
    s.hideStartTooltip = CfgBool(L"dockItems.hideStartTooltip", true);
    s.hideJumpListHeaders = CfgBool(L"dockItems.hideJumpListHeaders", true);
    if (!g_isShellHost) Wh_SetIntValue(L"hideJumpListHeaders", s.hideJumpListHeaders ? 1 : 0);
    s.indicators = (Indicators)ChoiceSetting(L"dockItems.indicators",
                                             {L"mac", L"hybrid", L"windows", L"none"}, 0);
    s.badgeStyle = (BadgeStyle)ChoiceSetting(
        L"dockItems.badges", {L"redDot", L"pill", L"accentDot", L"windows", L"off"}, 0);
    s.badgeStyleOverlays = CfgBool(L"dockItems.badgeStyleOverlays", true);
    {
        std::wstring ps = CfgStr(L"dockItems.progressStyle");
        if (ps == L"pill") ps = L"hybrid";
        int idx = 0, k = 0;
        for (PCWSTR opt : {L"mac", L"hybrid", L"windows", L"off"}) {
            if (ps == opt) {
                idx = k;
                break;
            }
            k++;
        }
        s.progressStyle = (ProgressStyle)idx;
    }
    s.uiAccentId = CfgStr(L"ui.accent");
    s.previews = CfgBool(L"dockItems.previews", false);
    s.dividerAfterLeft = CfgBool(L"dockItems.dividerAfterExplorer", false);
    s.dividerBeforeTrash = CfgBool(L"dockItems.dividerBeforeTrash", true);
    s.customDividers.clear();
    {
        std::wstring raw = CfgStr(L"dockItems.dividers");
        size_t i = 0;
        while (i < raw.size() && s.customDividers.size() < kMaxCustomDividers) {
            while (i < raw.size() && !iswdigit(raw[i])) i++;
            if (i >= raw.size()) break;
            int val = 0;
            while (i < raw.size() && iswdigit(raw[i])) {
                val = val * 10 + (raw[i] - L'0');
                i++;
            }
            if (val > 0) s.customDividers.push_back(val);
        }
    }
    std::sort(s.customDividers.begin(), s.customDividers.end());
    s.customDividers.erase(std::unique(s.customDividers.begin(), s.customDividers.end()),
                           s.customDividers.end());
    s.squircleIcons = CfgBool(L"dockItems.squircleIcons", true);
    s.tileBackground = CfgBool(L"dockItems.tileBackground", true);
    s.iconRoundness = percent(L"dockItems.iconRoundness");
    s.keepIconsStill = CfgBool(L"dockItems.keepIconsStill", false);
    s.launchBounce = CfgBool(L"dockItems.launchBounce", true);
    size_t folderSlotCount = kDefaultFolderStackSlots;
    {
        std::lock_guard lock(g_cfgMutex);
        folderSlotCount = ComputeRequiredFolderSlots(g_cfg);
    }
    s.folderStackPaths.clear();
    s.folderStackItems.clear();
    s.folderStackNames.clear();
    s.folderStackViews.clear();
    s.folderStackDisplays.clear();
    s.folderStackIcons.clear();
    s.folderStackDarkIcons.clear();
    s.folderStackPos.clear();
    s.folderStackSlot.clear();
    s.folderStackOrder.clear();
    s.folderStackSorts.clear();
    s.folderStackSortRev.clear();
    s.folderStackSortOverride.clear();
    s.EnsureFolderStackSlots(folderSlotCount);
    for (size_t fi = 0; fi < folderSlotCount; ++fi) {
        s.folderStackPaths[fi] = FolderSetting(FolderSlotKey(L"dockItems.folderStackPath", fi).c_str());
        s.folderStackItems[fi] = CfgStr(FolderSlotKey(L"dockItems.folderStackItems", fi));
        s.folderStackNames[fi] = CfgStr(FolderSlotKey(L"dockItems.folderStackName", fi));
        s.folderStackViews[fi] = (FolderStackView)ChoiceSetting(
            FolderSlotKey(L"dockItems.folderStackView", fi).c_str(), {L"auto", L"grid", L"list", L"fan"}, 0);
        s.folderStackDisplays[fi] = (FolderStackDisplay)ChoiceSetting(
            FolderSlotKey(L"dockItems.folderStackDisplay", fi).c_str(), {L"folder", L"stack", L"miniGrid"}, 0);
        std::wstring sv = LowerCaseStr(CfgStr(FolderSlotKey(L"dockItems.folderStackSort", fi)));
        if (sv == L"alpha" || sv == L"name") s.folderStackSorts[fi] = FolderStackSort::Name;
        else if (sv == L"type") s.folderStackSorts[fi] = FolderStackSort::Type;
        else s.folderStackSorts[fi] = FolderStackSort::Recent;
        s.folderStackSortRev[fi] = CfgBool(FolderSlotKey(L"dockItems.folderStackSortRev", fi), false);
        s.folderStackSortOverride[fi] = CfgBool(FolderSlotKey(L"dockItems.folderStackSortOverride", fi), false);
        s.folderStackIcons[fi] = PathSetting(FolderSlotKey(L"dockItems.folderStackIcon", fi).c_str());
        s.folderStackDarkIcons[fi] = PathSetting(FolderSlotKey(L"dockItems.folderStackDarkIcon", fi).c_str());
        s.folderStackPos[fi] = (WidgetPlacement)ChoiceSetting(
            FolderSlotKey(L"dockItems.folderStackPos", fi).c_str(), {L"right", L"center", L"left", L"custom"}, 0);
        s.folderStackSlot[fi] = std::clamp(CfgInt(FolderSlotKey(L"dockItems.folderStackSlot", fi), 3), 1, 60);
        s.folderStackOrder[fi] = std::clamp(CfgInt(FolderSlotKey(L"dockItems.folderStackOrder", fi), (int)fi), 0, 999);
    }
    s.trayAppsView = (FolderStackView)ChoiceSetting(L"dockItems.trayAppsView", {L"auto", L"grid", L"list", L"fan"}, 3);
    s.trayAppsNamesMode = (StackNameMode)ChoiceSetting(L"dockItems.trayAppsNamesMode", {L"always", L"hover", L"hidden", L"sync"}, 3);
    s.trayAppsCustomIcons = CfgBool(L"dockItems.trayAppsCustomIcons", true);
    s.folderStackAnim = (FolderStackAnim)ChoiceSetting(
        L"dockItems.folderStackAnim", {L"spring", L"unfold", L"slide", L"none"}, 0);
    s.folderStackAnimSpeed = std::clamp(CfgInt(L"dockItems.folderStackAnimSpeed", 100), 50, 200);
    s.folderStackIconStyle = (FolderStackIconStyle)ChoiceSetting(
        L"dockItems.folderStackIconStyle", {L"pack", L"windows"}, 0);
    s.folderStackNamesMode = (StackNameMode)ChoiceSetting(L"dockItems.folderStackNamesMode", {L"always", L"hover", L"hidden"}, 0);
    s.folderStackHideNames = (s.folderStackNamesMode == StackNameMode::Hidden);
    s.folderStackHideListTags = CfgBool(L"dockItems.folderStackHideListTags", false);
    s.folderStackCloseOnDesktop = CfgBool(L"dockItems.folderStackCloseOnDesktop", true);
    s.folderStackCustomSize = CfgBool(L"dockItems.folderStackCustomSize", false);
    s.folderStackWidth = std::clamp(CfgInt(L"dockItems.folderStackWidth", 480), 260, 860);
    s.folderStackHeight = std::clamp(CfgInt(L"dockItems.folderStackHeight", 400), 180, 680);
    s.folderStackOffsetX = std::clamp(CfgInt(L"dockItems.folderStackOffsetX", 0), -400, 400);
    s.folderStackOffsetY = std::clamp(CfgInt(L"dockItems.folderStackOffsetY", 0), -200, 300);
    s.folderStackItemIcons = ParseStackItemIcons(CfgStr(L"dockItems.folderStackItemIcons"));
    s.folderStackItemNames = ParseStackItemIcons(CfgStr(L"dockItems.folderStackItemNames"));
    auto parseIconVariant = [](PCWSTR key) {
        std::wstring v = CfgStr(key);
        if (v == L"sync" || v == L"match") return IconVariantMode::AutoMatch;
        if (v == L"light") return IconVariantMode::AlwaysLight;
        if (v == L"dark") return IconVariantMode::AlwaysDark;
        return IconVariantMode::AutoContrast;
    };
    s.folderVariant = parseIconVariant(L"dockItems.folderVariant");
    s.widgetVariant = parseIconVariant(L"dockItems.widgetVariant");
    s.widgetClock24h = CfgBool(L"dockItems.widgetClock24h", false);
    s.weatherCity = CfgStr(L"dockItems.weatherCity");
    s.weatherFahrenheit = (CfgStr(L"dockItems.weatherUnit") == L"f");
    for (size_t wi = 0; wi < kMaxLiveWidgets; ++wi) {
        std::wstring pfx = L"dockItems.widget" + std::to_wstring(wi + 1);
        auto& wc = s.liveWidgets[wi];
        wc.mode = (LiveWidgetMode)ChoiceSetting(
            (pfx + L".type").c_str(),
            {L"off", L"analogClock", L"digitalClock", L"calendar", L"stats", L"weather", L"spotlight", L"siri", L"trayApps", L"snipRegion"}, 0);
        wc.placement = (WidgetPlacement)ChoiceSetting(
            (pfx + L".pos").c_str(), {L"right", L"center", L"left", L"custom"}, 0);
        wc.customSlot = std::clamp(CfgInt(pfx + L".slot", 3), 1, 60);
        wc.order = std::clamp(CfgInt(pfx + L".order", 10 + (int)wi), 0, 999);
        wc.customApp = CfgStr(pfx + L".app");
    }
    s.tileColor = (TileColor)ChoiceSetting(
        L"dockItems.squircleColor",
        {L"alwaysLight", L"preferLight", L"auto", L"preferDark", L"alwaysDark", L"custom", L"sync", L"contrast"}, 2);
    if (s.tileColor == TileColor::Custom &&
        !HexSetting(L"dockItems.squircleCustomColor", s.tileCustomColor)) {
        s.tileColor = TileColor::Auto;
    }
    s.tileBorder = (TileBorder)ChoiceSetting(L"dockItems.squircleBorder",
                                             {L"off", L"mac", L"accent"}, 1);
    s.tileBorderStrength = percent(L"dockItems.squircleBorderStrength");
    s.tileGloss = percent(L"dockItems.squircleGloss");
    s.tileGlow = percent(L"dockItems.squircleGlow");
    s.tileBorderOnFull = CfgBool(L"dockItems.squircleBorderOnFull", true);

    s.autoLoadSystemIcons = CfgBool(L"customIcons.autoLoadSystemIcons", true);
    s.packRoundness = (PackRoundness)ChoiceSetting(
        L"customIcons.packRoundness", {L"off", L"square", L"all"}, 0);
    s.autoNormalizeSize = CfgBool(L"customIcons.autoNormalizeSize", true);
    s.manualResize = CfgBool(L"customIcons.manualResize", false);
    s.finderBorder = CfgBool(L"customIcons.finderBorder", false);
    s.startBorder = CfgBool(L"customIcons.startBorder", false);
    s.trashBorder = CfgBool(L"customIcons.trashBorder", false);
    s.iconPackBorder = CfgBool(L"customIcons.iconPackBorder", false);

    s.iconPackFolder = FolderSetting(L"customIcons.iconPackFolder");
    s.iconPackFolderDark = FolderSetting(L"customIcons.iconPackFolderDark");
    int packMargin = s.manualResize ? CfgInt(L"customIcons.iconPackMargins", 0) : 0;
    ApplyMarginValue(packMargin, s.iconPackSize, s.iconPackScale);
    s.iconPackAliases.clear();
    {
        std::wstring raw = CfgStr(L"customIcons.iconPackAliases");
        auto trimView = [](std::wstring_view v) {
            while (!v.empty() && iswspace(v.front())) v.remove_prefix(1);
            while (!v.empty() && iswspace(v.back())) v.remove_suffix(1);
            return v;
        };
        size_t pos = 0;
        while (pos < raw.size()) {
            size_t sep = raw.find_first_of(L"|;", pos);
            if (sep == std::wstring::npos) sep = raw.size();
            std::wstring_view part = trimView(std::wstring_view(raw).substr(pos, sep - pos));
            size_t eq = part.find(L'=');
            if (eq != std::wstring_view::npos) {
                auto key = trimView(part.substr(0, eq));
                auto val = trimView(part.substr(eq + 1));
                if (!key.empty() && !val.empty()) {
                    s.iconPackAliases.emplace_back(std::wstring(key), std::wstring(val));
                }
            }
            pos = sep + 1;
        }
    }
    IndexIconPack();

    s.customFinder = CustomIconSetting(
        L"customIcons.finderPath", L"customIcons.finderDarkPath", L"customIcons.finderMargins",
        s.autoLoadSystemIcons, {L"File Explorer", L"Finder", L"Explorer"}, s.manualResize, packMargin);
    s.customStart = CustomIconSetting(
        L"customIcons.startPath", L"customIcons.startDarkPath", L"customIcons.startMargins",
        s.autoLoadSystemIcons, {L"Start", L"Start Menu", L"Windows", L"Launchpad"}, s.manualResize, packMargin);
    s.customTrash = CustomIconSetting(
        L"customIcons.trashEmptyPath", L"customIcons.trashEmptyDarkPath", L"customIcons.trashEmptyMargins",
        s.autoLoadSystemIcons,
        {L"Recycle Bin (Empty)", L"Recycle Bin Empty", L"Empty Recycle Bin", L"Trash Empty",
         L"Empty Trash", L"Recycle Bin", L"Trash"},
        s.manualResize, packMargin, L"customIcons.trashFullPath", L"customIcons.trashFullDarkPath",
        L"customIcons.trashFullMargins",
        {L"Recycle Bin (Full)", L"Recycle Bin Full", L"Full Recycle Bin", L"Trash Full",
         L"Full Trash"});

    auto loadCorner = [&](PCWSTR key, HotCornerAction fallback) {
        return (HotCornerAction)ChoiceSetting(
            key,
            {L"off", L"taskView", L"start", L"showDesktop", L"quickSettings",
             L"notifications", L"lockScreen", L"displaySleep", L"muteAudio",
             L"dockSettings", L"spotlight", L"siri", L"snipRegion", L"custom", L"systemTray"},
            (int)fallback);
    };
    s.hotCorners[0] = loadCorner(L"hotCorners.topLeft", HotCornerAction::Off);
    if (s.hotCorners[0] == HotCornerAction::SystemTray) s.hotCorners[0] = HotCornerAction::Off;
    s.hotCorners[1] = loadCorner(L"hotCorners.topRight", HotCornerAction::Off);
    if (s.hotCorners[1] == HotCornerAction::SystemTray) s.hotCorners[1] = HotCornerAction::Off;
    s.hotCorners[2] = loadCorner(L"hotCorners.bottomLeft", HotCornerAction::TaskView);
    if (s.hotCorners[2] == HotCornerAction::SystemTray) s.hotCorners[2] = HotCornerAction::Off;
    s.hotCorners[3] = loadCorner(L"hotCorners.bottomRightAction", HotCornerAction::Off);
    bool legacyTrayCorner = (s.hotCorners[3] == HotCornerAction::SystemTray);
    if (legacyTrayCorner) s.hotCorners[3] = HotCornerAction::Off;
    s.hotCornerCmds[0] = CfgStr(L"hotCorners.topLeftCmd");
    s.hotCornerCmds[1] = CfgStr(L"hotCorners.topRightCmd");
    s.hotCornerCmds[2] = CfgStr(L"hotCorners.bottomLeftCmd");
    s.hotCornerCmds[3] = CfgStr(L"hotCorners.bottomRightCmd");
    s.hotCornerDelayMs = std::clamp(CfgInt(L"hotCorners.delayMs", 0), 0, 500);
    s.trayHideDelayMs = std::clamp(CfgInt(L"hotCorners.trayHideDelayMs", 500), 100, 2000);
    s.traySlideSpeedMs = std::clamp(CfgInt(L"hotCorners.traySlideSpeedMs", 280), 80, 600);
    {
        std::wstring tv = CfgStr(L"trayColor.visibility");
        if (tv == L"hidden") s.tray = Show::Hidden;
        else if (tv == L"hover" || legacyTrayCorner) s.tray = Show::HotCorner;
        else s.tray = Show::Visible;
    }
    s.trayAnchor = (TrayAnchor)ChoiceSetting(
        L"trayColor.position",
        {L"bottomRight", L"bottomLeft", L"topRight", L"topLeft", L"left", L"right"}, 0);

    s.hoverGlowEnabled = CfgBool(L"additional.hoverGlowEnabled", true);
    s.hoverGlowColorMode = (HoverGlowColorMode)ChoiceSetting(
        L"additional.hoverGlowColorMode", {L"auto", L"accent", L"custom"}, 0);
    if (!HexSetting(L"additional.hoverGlowColor", s.hoverGlowColor)) {
        std::fill(std::begin(s.hoverGlowColor), std::end(s.hoverGlowColor), 0xFF);
    }
    s.hoverGlowIntensity = std::clamp(CfgInt(L"additional.hoverGlowIntensity", 55), 0, 100);
    s.hoverGlowSpread = std::clamp(CfgInt(L"additional.hoverGlowSpread", 120), 40, 220);

    s.iconHaloEnabled = CfgBool(L"additional.iconHaloEnabled", true);
    s.iconHaloColorMode = ChoiceSetting(
        L"additional.iconHaloColorMode", {L"sync", L"auto", L"accent", L"custom"}, 0);
    if (!HexSetting(L"additional.iconHaloColor", s.iconHaloColor)) {
        std::fill(std::begin(s.iconHaloColor), std::end(s.iconHaloColor), 0xFF);
    }
    s.iconHaloIntensity = std::clamp(CfgInt(L"additional.iconHaloIntensity", 55), 0, 100);
    s.iconHaloSpread = std::clamp(CfgInt(L"additional.iconHaloSpread", 115), 50, 200);
    s.iconHighlightEnabled = CfgBool(L"additional.iconHighlightEnabled", true);
    s.iconHighlightIntensity = std::clamp(CfgInt(L"additional.iconHighlightIntensity", 40), 0, 100);
    s.dimUnhovered = CfgBool(L"additional.dimUnhovered", false);
    s.dimUnhoveredAmount = std::clamp(CfgInt(L"additional.dimUnhoveredAmount", 35), 10, 75);

    s.glowEdges = (GlowEdges)ChoiceSetting(L"additional.glowDirection",
                                           {L"vertical", L"horizontal", L"both"}, 0);
    s.glowSize = (float)std::clamp(CfgInt(L"additional.glowSpread", 8), 0, 20);
    s.glowOpacity = percent(L"additional.glowOpacity") / 100.0f;
    s.glowCustom = HexSetting(L"additional.glowColor", s.glowColor);
    if (!HexSetting(L"additional.tooltipColor", s.tooltipColor)) {
        std::fill(std::begin(s.tooltipColor), std::end(s.tooltipColor), 0xBF);
    }
    s.dividerColor = (DividerColor)ChoiceSetting(
        L"additional.dividerColor", {L"auto", L"light", L"dark", L"custom"}, 0);
    if (s.dividerColor == DividerColor::Custom &&
        !HexSetting(L"additional.dividerCustomColor", s.dividerCustomColor)) {
        s.dividerColor = DividerColor::Auto;
    }

    // Mirror Jump List frosted glass settings into Windhawk's cross-process value store
    // so ShellExperienceHost.exe (which runs inside an AppContainer sandbox and cannot read
    // %LOCALAPPDATA%\MacShell\settings.ini) always gets the exact active blur & theme.
    if (!g_isShellHost) {
        Look jl = MenuLook();
        int jlBright = EffectiveMenuBrightnessLimit();
        int jlRgb = ((int)jl.color[0] << 16) | ((int)jl.color[1] << 8) | (int)jl.color[2];
        int jlBorderRgb = ((int)jl.borderColor[0] << 16) | ((int)jl.borderColor[1] << 8) |
                          (int)jl.borderColor[2];
        int jlGlowRgb = ((int)s.glowColor[0] << 16) | ((int)s.glowColor[1] << 8) |
                        (int)s.glowColor[2];
        int jlGlowSize = (int)std::lround(s.glowSize * 100.0f);
        int jlGlowOp = (int)std::lround(s.glowOpacity * 100.0f);

        bool jlLight = (jl.background == Background::Light) ||
                       (jl.background == Background::System && SystemUsesLightThemeReg()) ||
                       (jl.background == Background::Custom &&
                        (0.299f * jl.color[0] + 0.587f * jl.color[1] + 0.114f * jl.color[2]) > 140.0f);
        Color jlAcc = DockBadgeAccentColor(jlLight);
        int jlAccRgb = ((int)jlAcc.R << 16) | ((int)jlAcc.G << 8) | (int)jlAcc.B;

        Wh_SetIntValue(L"jl_enabled", s.menuStyleEnabled ? 1 : 0);
        Wh_SetIntValue(L"jl_blurWin32", s.menuBlurWin32 ? 1 : 0);
        Wh_SetIntValue(L"jl_win32AccentHover", s.menuWin32AccentHover ? 1 : 0);
        Wh_SetIntValue(L"jl_accentRgb", jlAccRgb);
        Wh_SetIntValue(L"jl_sysLight", SystemUsesLightThemeReg() ? 1 : 0);
        Wh_SetIntValue(L"jl_bg", (int)jl.background);
        Wh_SetIntValue(L"jl_rgb", jlRgb);
        Wh_SetIntValue(L"jl_opacity", jl.opacity);
        Wh_SetIntValue(L"jl_blur", jl.blur);
        Wh_SetIntValue(L"jl_brightLimit", jlBright);
        Wh_SetIntValue(L"jl_border", (int)jl.border);
        Wh_SetIntValue(L"jl_borderRgb", jlBorderRgb);
        Wh_SetIntValue(L"jl_borderWidth", jl.borderWidth);
        Wh_SetIntValue(L"jl_borderOpacity", jl.borderOpacity);
        Wh_SetIntValue(L"jl_glowEdges", (int)s.glowEdges);
        Wh_SetIntValue(L"jl_glowSize", jlGlowSize);
        Wh_SetIntValue(L"jl_glowOpacity", jlGlowOp);
        Wh_SetIntValue(L"jl_glowCustom", s.glowCustom ? 1 : 0);
        Wh_SetIntValue(L"jl_glowRgb", jlGlowRgb);

        uint32_t h = 2166136261u;
        auto mix = [&](int v) {
            h ^= (uint32_t)v;
            h *= 16777619u;
        };
        mix(s.menuStyleEnabled ? 1 : 0);
        mix(s.menuBlurWin32 ? 1 : 0);
        mix(s.menuWin32AccentHover ? 1 : 0);
        mix(jlAccRgb);
        mix(SystemUsesLightThemeReg() ? 1 : 0);
        mix((int)jl.background);
        mix(jlRgb);
        mix(jl.opacity);
        mix(jl.blur);
        mix(jlBright);
        mix((int)jl.border);
        mix(jlBorderRgb);
        mix(jl.borderWidth);
        mix(jl.borderOpacity);
        mix((int)s.glowEdges);
        mix(jlGlowSize);
        mix(jlGlowOp);
        mix(s.glowCustom ? 1 : 0);
        mix(jlGlowRgb);
        // Stage effective menu background image directly inside ShellExperienceHost's own
        // AppContainer TempState directory using CreateFileW so it inherits TempState read ACLs.
        BgImageSpec jlImg = EffectiveMenuBgImage();
        if (jlImg.Active() && !jlImg.solid && s.menuBgImage.source == BgImageSource::Sync) {
            jlImg.backdropBlur = jl.blur > 0;
            jlImg.backdropBlurAmount = jl.blur;
        }
        std::wstring stagedPath;
        if (jlImg.Active()) {
            std::wstring cacheDir;
            WCHAR localBuf[MAX_PATH * 2]{};
            DWORD ln = ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", localBuf, ARRAYSIZE(localBuf));
            if (ln > 1 && ln < ARRAYSIZE(localBuf)) {
                std::wstring localDir(localBuf, ln - 1);
                while (!localDir.empty() && (localDir.back() == L'\\' || localDir.back() == L'/')) {
                    localDir.pop_back();
                }
                std::wstring pkgRoot = localDir + L"\\Packages";
                std::wstring pattern = pkgRoot + L"\\Microsoft.Windows.ShellExperienceHost_*";
                WIN32_FIND_DATAW fd{};
                HANDLE hf = FindFirstFileW(pattern.c_str(), &fd);
                if (hf != INVALID_HANDLE_VALUE) {
                    do {
                        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                            std::wstring ts = pkgRoot + L"\\" + fd.cFileName + L"\\TempState";
                            DWORD ta = GetFileAttributesW(ts.c_str());
                            if (ta != INVALID_FILE_ATTRIBUTES && (ta & FILE_ATTRIBUTE_DIRECTORY)) {
                                cacheDir = ts + L"\\MacShell";
                                CreateDirectoryW(cacheDir.c_str(), nullptr);
                                break;
                            }
                        }
                    } while (FindNextFileW(hf, &fd));
                    FindClose(hf);
                }
            }
            if (cacheDir.empty()) {
                WCHAR pubBuf[MAX_PATH]{};
                DWORD pn = ExpandEnvironmentStringsW(L"%PUBLIC%", pubBuf, ARRAYSIZE(pubBuf));
                std::wstring pubDir = (pn > 1 && pn < ARRAYSIZE(pubBuf))
                                          ? std::wstring(pubBuf, pn - 1)
                                          : L"C:\\Users\\Public";
                while (!pubDir.empty() && (pubDir.back() == L'\\' || pubDir.back() == L'/')) {
                    pubDir.pop_back();
                }
                std::wstring baseDir = pubDir + L"\\MacShell";
                cacheDir = baseDir + L"\\cache";
                CreateDirectoryW(baseDir.c_str(), nullptr);
                CreateDirectoryW(cacheDir.c_str(), nullptr);
            }
            size_t dot = jlImg.path.rfind(L'.');
            std::wstring ext = (dot != std::wstring::npos && jlImg.path.size() - dot <= 6)
                                   ? jlImg.path.substr(dot)
                                   : L".png";
            stagedPath = cacheDir + L"\\jumplist_bg" + ext;
            static std::wstring s_lastStagedSrc;
            static std::wstring s_lastStagedDst;
            static uint64_t s_lastStagedMtime = 0;
            WIN32_FILE_ATTRIBUTE_DATA srcFad{};
            uint64_t srcMtime = 0;
            if (GetFileAttributesExW(jlImg.path.c_str(), GetFileExInfoStandard, &srcFad)) {
                srcMtime = ((uint64_t)srcFad.ftLastWriteTime.dwHighDateTime << 32) |
                           srcFad.ftLastWriteTime.dwLowDateTime;
            }
            if (s_lastStagedSrc != jlImg.path || s_lastStagedDst != stagedPath ||
                s_lastStagedMtime != srcMtime ||
                GetFileAttributesW(stagedPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                bool stagedOk = false;
                HANDLE hIn = CreateFileW(jlImg.path.c_str(), GENERIC_READ,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hIn != INVALID_HANDLE_VALUE) {
                    LARGE_INTEGER fsz{};
                    if (GetFileSizeEx(hIn, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart <= (32 << 20)) {
                        std::vector<BYTE> buf((size_t)fsz.QuadPart);
                        DWORD rd = 0;
                        if (ReadFile(hIn, buf.data(), (DWORD)buf.size(), &rd, nullptr) &&
                            rd == buf.size()) {
                            HANDLE hOut = CreateFileW(stagedPath.c_str(), GENERIC_WRITE,
                                                      FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                                      FILE_ATTRIBUTE_NORMAL, nullptr);
                            if (hOut != INVALID_HANDLE_VALUE) {
                                DWORD wr = 0;
                                stagedOk = WriteFile(hOut, buf.data(), (DWORD)buf.size(), &wr, nullptr) &&
                                           wr == buf.size();
                                CloseHandle(hOut);
                            }
                        }
                    }
                    CloseHandle(hIn);
                }
                if (stagedOk) {
                    s_lastStagedSrc = jlImg.path;
                    s_lastStagedDst = stagedPath;
                    s_lastStagedMtime = srcMtime;
                } else {
                    stagedPath.clear();
                }
            }
        }
        Wh_SetStringValue(L"jl_bgImgPath", stagedPath.c_str());
        Wh_SetIntValue(L"jl_bgImgSolid", jlImg.solid ? 1 : 0);
        Wh_SetIntValue(L"jl_bgImgBackdropBlur", jlImg.backdropBlur ? 1 : 0);
        Wh_SetIntValue(L"jl_bgImgBackdropBlurAmt", jlImg.backdropBlurAmount);
        Wh_SetIntValue(L"jl_bgImgOp", jlImg.opacity);
        Wh_SetIntValue(L"jl_bgImgBlur", jlImg.blur);
        Wh_SetIntValue(L"jl_bgImgCropX", jlImg.cropX);
        Wh_SetIntValue(L"jl_bgImgCropY", jlImg.cropY);
        Wh_SetIntValue(L"jl_bgImgCropZoom", jlImg.cropZoom);
        Wh_SetIntValue(L"jl_bgImgKeepTint", jlImg.keepTint ? 1 : 0);
        Wh_SetIntValue(L"jl_showScreenshots", s.menuShowInScreenshots ? 1 : 0);

        mix(s.hideJumpListHeaders ? 1 : 0);
        mix(s.menuShowInScreenshots ? 1 : 0);
        mix(jlImg.solid ? 1 : 0);
        mix(jlImg.backdropBlur ? 1 : 0);
        mix(jlImg.backdropBlurAmount);
        mix(jlImg.opacity);
        mix(jlImg.blur);
        mix(jlImg.cropX);
        mix(jlImg.cropY);
        mix(jlImg.cropZoom);
        mix(jlImg.keepTint ? 1 : 0);
        for (wchar_t ch : stagedPath) mix((int)ch);
        int sig = (int)(h & 0x7FFFFFFFu);
        if (sig == 0) sig = 1;
        Wh_SetIntValue(L"jl_sig", sig);
    }

    // Store font settings purely as strings (loaded lazily after init, NEVER in Wh_ModInit).
    s.fontCustom[0] = PathSetting(L"fonts.custom1");
    s.fontCustom[1] = PathSetting(L"fonts.custom2");
    s.fontCustom[2] = PathSetting(L"fonts.custom3");
    s.fontDial = CfgStr(L"fonts.dial");
    if (s.fontDial.empty()) s.fontDial = L"modernSerif";
    s.fontHud = CfgStr(L"fonts.hud");
    if (s.fontHud.empty()) s.fontHud = L"system";
    s.fontLabels = CfgStr(L"fonts.labels");
    if (s.fontLabels.empty()) s.fontLabels = L"system";
    s.fontUi = CfgStr(L"fonts.ui");
    if (s.fontUi.empty()) s.fontUi = L"system";
    s.fontSpotlight = CfgStr(L"fonts.spotlight");
    if (s.fontSpotlight.empty()) s.fontSpotlight = L"sync";
    s.fontStacks = CfgStr(L"fonts.stacks");
    if (s.fontStacks.empty()) s.fontStacks = L"sync";

    SyncAnimSettingsFromConfig();

    s.spotlightEnabled = CfgBool(L"spotlight.enabled", true);
    s.spotlightMode = (SpotlightMode)ChoiceSetting(
        L"spotlight.mode", {L"compact", L"tahoe", L"launchpad", L"files", L"actions", L"clipboard", L"siri", L"hover"}, 1);
    s.spotlightHideAppNames = CfgBool(L"spotlight.hideAppNames", false);
    s.spotlightHideShortcuts = CfgBool(L"spotlight.hideShortcuts", false);
    s.spotlightHideBadges = CfgBool(L"spotlight.hideBadges", false);
    s.spotlightAppsCols = std::clamp(CfgInt(L"spotlight.appsCols", 0), 0, 8);
    if (s.spotlightAppsCols > 0 && s.spotlightAppsCols < 5) s.spotlightAppsCols = 0;
    s.spotlightCustomGridSize = CfgBool(L"spotlight.customGridSize", false);
    s.spotlightAppsWidth = std::clamp(CfgInt(L"spotlight.appsWidth", 760), 480, 1040);
    s.spotlightAppsHeight = std::clamp(CfgInt(L"spotlight.appsHeight", 440), 220, 720);
    s.spotlightOrbSpeed = std::clamp(CfgInt(L"spotlight.orbSpeed", 65), 25, 200);
    s.siriOrbSpeed = std::clamp(CfgInt(L"siri.orbSpeed", 75), 25, 200);
    s.spotlightAppsSort = (SpotlightAppsSort)ChoiceSetting(
        L"spotlight.appsSort", {L"name", L"recent", L"frequent", L"category"}, 0);
    s.spotlightPinnedApps = CfgStr(L"spotlight.pinnedApps");
    s.spotlightHiddenApps = CfgStr(L"spotlight.hiddenApps");
    s.spotlightRenamedApps = CfgStr(L"spotlight.renamedApps");
    s.spotlightCustomCategories = CfgStr(L"spotlight.customCategories");
    s.spotlightHotkey = CfgStr(L"spotlight.hotkey");
    s.spotlightWinKey = CfgBool(L"spotlight.winKey", false);
    s.spotlightStartButton = CfgBool(L"spotlight.startButton", false);
    s.spotlightMonitorMode = (HudMonitorMode)ChoiceSetting(L"spotlight.monitorMode", {L"cursor", L"primary", L"active"}, 0);
    s.spotlightBarWidth = std::clamp(CfgInt(L"spotlight.barWidth", 640), 480, 860);
    s.spotlightBarHeight = std::clamp(CfgInt(L"spotlight.barHeight", 56), 42, 72);
    s.spotlightCornerRadius = std::clamp(CfgInt(L"spotlight.cornerRadius", 22), 8, 32);
    s.spotlightAnim = (SpotlightAnim)ChoiceSetting(L"spotlight.anim", {L"tahoe", L"slide", L"rise", L"fade", L"none"}, 0);
    s.spotlightAnimSpeed = std::clamp(CfgInt(L"spotlight.animSpeed", 100), 50, 200);

    s.spotlightSearchFiles = CfgBool(L"spotlight.searchFiles", true);
    s.spotlightClipboard = CfgBool(L"spotlight.clipboard", true);
    s.spotlightClipboardMax = std::clamp(CfgInt(L"spotlight.clipboardMax", 30), 10, 100);
    s.spotlightOpenWindows = CfgBool(L"spotlight.openWindows", true);
    s.spotlightCalcAndUnits = CfgBool(L"spotlight.calcAndUnits", true);
    s.spotlightCurrencyTarget = CfgStr(L"spotlight.currencyTarget");
    if (s.spotlightCurrencyTarget.size() != 3) s.spotlightCurrencyTarget = L"INR";
    for (wchar_t& ch : s.spotlightCurrencyTarget) ch = (wchar_t)towupper(ch);
    s.spotlightDateFormat = LowerCaseStr(CfgStr(L"spotlight.dateFormat"));
    if (s.spotlightDateFormat != L"mdy") s.spotlightDateFormat = L"dmy";
    s.spotlightCardStyle = LowerCaseStr(CfgStr(L"spotlight.cardStyle"));
    if (s.spotlightCardStyle != L"obsidian") s.spotlightCardStyle = L"glass";
    s.spotlightClockRingMode = LowerCaseStr(CfgStr(L"spotlight.clockRingMode"));
    if (s.spotlightClockRingMode != L"accent" && s.spotlightClockRingMode != L"custom") s.spotlightClockRingMode = L"amber";
    if (!HexSetting(L"spotlight.clockRingColor", s.spotlightClockRingColor)) {
        s.spotlightClockRingColor[0] = 0xFF; s.spotlightClockRingColor[1] = 0x95; s.spotlightClockRingColor[2] = 0x00;
    }
    s.spotlightClockSound = CfgBool(L"spotlight.clockSound", true);
    s.spotlightClockSoundVolume = std::clamp(CfgInt(L"spotlight.clockSoundVolume", 85), 10, 100);
    s.spotlightClockRepeatCount = std::clamp(CfgInt(L"spotlight.clockRepeatCount", 2), 1, 10);
    auto normAlertStyle = [](std::wstring v, PCWSTR defVal) -> std::wstring {
        v = LowerCaseStr(v);
        static constexpr PCWSTR kValid[] = {
            L"reflection", L"marimba", L"ripples", L"silk", L"uplift",
            L"opening", L"aurora", L"chimes", L"waves", L"custom"
        };
        for (PCWSTR ok : kValid) if (v == ok) return v;
        return defVal;
    };
    s.spotlightTimerSoundStyle = normAlertStyle(CfgStr(L"spotlight.timerSoundStyle"), L"reflection");
    s.spotlightTimerCustomSound = PathSetting(L"spotlight.timerCustomSound");
    s.spotlightAlarmSoundStyle = normAlertStyle(CfgStr(L"spotlight.alarmSoundStyle"), L"marimba");
    s.spotlightAlarmCustomSound = PathSetting(L"spotlight.alarmCustomSound");
    s.spotlightStopwatchSound = CfgBool(L"spotlight.stopwatchSound", true);
    s.spotlightStopwatchSoundVolume = std::clamp(CfgInt(L"spotlight.stopwatchSoundVolume", 75), 10, 100);
    s.spotlightStopwatchPack = CfgStr(L"spotlight.stopwatchPack");
    if (s.spotlightStopwatchPack != L"appleBamboo" && s.spotlightStopwatchPack != L"appleTapback" &&
        s.spotlightStopwatchPack != L"appleMinimal" && s.spotlightStopwatchPack != L"appleCrisp" &&
        s.spotlightStopwatchPack != L"custom") {
        s.spotlightStopwatchPack = L"appleBamboo";
    }
    auto normSwSound = [](std::wstring v, PCWSTR defVal) -> std::wstring {
        static constexpr PCWSTR kValid[] = {
            L"bamboo", L"thumbsUp", L"thumbsDown", L"heart", L"exclamation",
            L"haha", L"question", L"mailSent", L"newMail", L"tweetSent",
            L"swish", L"tiptoes", L"note", L"sms1"
        };
        for (PCWSTR ok : kValid) if (v == ok) return v;
        return defVal;
    };
    s.spotlightSwStartSound = normSwSound(CfgStr(L"spotlight.swStartSound"), L"bamboo");
    s.spotlightSwPauseSound = normSwSound(CfgStr(L"spotlight.swPauseSound"), L"thumbsDown");
    s.spotlightSwLapSound   = normSwSound(CfgStr(L"spotlight.swLapSound"),   L"heart");
    s.spotlightSwResetSound = normSwSound(CfgStr(L"spotlight.swResetSound"), L"mailSent");
    s.spotlightQuickKeys = CfgStr(L"spotlight.quickKeys");
    s.spotlightHotkeyApps = CfgStr(L"spotlight.hotkeyApps");
    s.spotlightHotkeyFiles = CfgStr(L"spotlight.hotkeyFiles");
    s.spotlightHotkeyActions = CfgStr(L"spotlight.hotkeyActions");
    s.spotlightHotkeyClipboard = CfgStr(L"spotlight.hotkeyClipboard");
    s.spotlightGlobalTabHotkeys = CfgBool(L"spotlight.globalTabHotkeys", false);
    s.spotlightHotkeyDockHide = CfgStr(L"spotlight.hotkeyDockHide");
    s.spotlightShowInScreenshots = CfgBool(L"spotlight.showInScreenshots", true);
    s.spotlightAllowDrag = CfgBool(L"spotlight.allowDrag", true);
    s.spotlightKeepOpen = CfgBool(L"spotlight.keepOpen", false);
    s.spotlightKeepOpenAi = CfgBool(L"spotlight.keepOpenAi", true);
    s.spotlightKeepOpenSearch = CfgBool(L"spotlight.keepOpenSearch", true);
    s.spotlightKeepOpenTabs = CfgBool(L"spotlight.keepOpenTabs", true);
    s.spotlightPosX = std::clamp(CfgInt(L"spotlight.posX", 0), -4000, 4000);
    s.spotlightPosY = std::clamp(CfgInt(L"spotlight.posY", 0), -4000, 4000);
    {
        std::wstring lb = LowerCaseStr(CfgStr(L"spotlight.liveBlur"));
        if (lb == L"seamless" || lb == L"2" || lb == L"gpu") s.spotlightLiveBlur = 2;
        else if (lb == L"balanced" || lb == L"1" || lb == L"true") s.spotlightLiveBlur = 1;
        else s.spotlightLiveBlur = 0;
    }
    s.spotlightHoverDelayMs = std::clamp(CfgInt(L"spotlight.hoverDelayMs", 90), 0, 300);
    s.spotlightHomeShowApps = CfgBool(L"spotlight.homeShowApps", true);
    s.spotlightHomeShowFiles = CfgBool(L"spotlight.homeShowFiles", true);
    s.spotlightHomeShowActions = CfgBool(L"spotlight.homeShowActions", true);
    s.spotlightHomeShowClipboard = CfgBool(L"spotlight.homeShowClipboard", true);
    s.spotlightHomeShowAi = CfgBool(L"spotlight.homeShowAi", false);
    s.spotlightHomeShowSnip = CfgBool(L"spotlight.homeShowSnip", false);
    s.spotlightHomeShowWindows = CfgBool(L"spotlight.homeShowWindows", false);
    s.spotlightLastAppCat = std::clamp(CfgInt(L"spotlight.lastAppCategory", -1), -1, 6);
    s.siriEnabled = CfgBool(L"siri.enabled", true);
    s.siriProvider = (SiriProvider)ChoiceSetting(
        L"siri.provider",
        {L"gemini", L"openai", L"claude", L"groq", L"perplexity", L"deepseek", L"openrouter", L"ollama", L"custom"}, 0);
    s.siriCustomModel = CfgStr(L"siri.model");
    s.siriOllamaUrl = CfgStr(L"siri.ollamaUrl");
    if (s.siriOllamaUrl.empty()) s.siriOllamaUrl = L"http://127.0.0.1:11434";
    s.siriCustomUrl = CfgStr(L"siri.customUrl");
    if (s.siriCustomUrl.empty()) s.siriCustomUrl = L"http://127.0.0.1:1234/v1/chat/completions";
    s.siriSystemPrompt = CfgStr(L"siri.systemPrompt");
    s.siriHotkey = CfgStr(L"siri.hotkey");
    s.siriVoiceHotkey = CfgStr(L"siri.voiceHotkey");
    s.siriSnipHotkey = CfgStr(L"siri.snipHotkey");
    s.siriSnipWebPreset = CfgStr(L"siri.snipWebPreset");
    if (s.siriSnipWebPreset.empty()) s.siriSnipWebPreset = L"lens";
    s.siriSnipCustomUrl = CfgStr(L"siri.snipCustomUrl");
    s.siriSnipCustomLabel = CfgStr(L"siri.snipCustomLabel");
    s.siriSnipCustomUrl2 = CfgStr(L"siri.snipCustomUrl2");
    s.siriSnipCustomLabel2 = CfgStr(L"siri.snipCustomLabel2");
    s.siriSnipAutoPaste = CfgBool(L"siri.snipAutoPaste", false);
    s.siriSnipAutoPasteDelayMs = std::clamp(CfgInt(L"siri.snipAutoPasteDelayMs", 1600), 600, 4000);
    s.siriSnipHotkeyRegionAi = CfgStr(L"siri.snipHotkeyRegionAi");
    s.siriSnipHotkeyRegionWeb = CfgStr(L"siri.snipHotkeyRegionWeb");
    s.siriSnipHotkeyRegionWeb2 = CfgStr(L"siri.snipHotkeyRegionWeb2");
    s.siriSnipHotkeyRegionOcr = CfgStr(L"siri.snipHotkeyRegionOcr");
    s.siriSnipHotkeyFullAi = CfgStr(L"siri.snipHotkeyFullAi");
    s.siriSnipHotkeyFullWeb = CfgStr(L"siri.snipHotkeyFullWeb");
    s.siriVoiceEngine = (SiriVoiceEngine)ChoiceSetting(
        L"siri.voiceEngine",
        {L"windows", L"groqWhisperV3", L"groqWhisper", L"geminiAudio", L"openaiTranscribe", L"openaiWhisper", L"customWhisper"}, 0);
    s.siriVoiceUrl = CfgStr(L"siri.voiceUrl");
    if (s.siriVoiceUrl.empty()) s.siriVoiceUrl = L"http://127.0.0.1:8080/inference";
    s.siriVoiceModel = CfgStr(L"siri.voiceModel");
    if (s.siriVoiceModel.empty()) s.siriVoiceModel = L"whisper-1";
    s.siriVoiceLang = CfgStr(L"siri.voiceLang");
    if (s.siriVoiceLang == L"en-IN") s.siriVoiceLang = L"en";
    if (s.siriVoiceLang != L"auto" && s.siriVoiceLang != L"system" &&
        s.siriVoiceLang != L"en" && s.siriVoiceLang != L"custom") {
        s.siriVoiceLang = L"auto";
    }
    s.siriVoiceLangCustom = CfgStr(L"siri.voiceLangCustom");
    s.siriShowVoiceCaption = CfgBool(L"siri.showVoiceCaption", true);
    s.siriWebFallback = CfgBool(L"siri.webFallback", true);
    s.siriAnonymous = CfgBool(L"siri.anonymous", false);
    s.siriIncludeClipboard = CfgBool(L"siri.includeClipboard", false);
    s.siriIncludeWindow = CfgBool(L"siri.includeWindow", false);
    s.siriEdgeShimmer = CfgBool(L"siri.edgeShimmer", true);
    s.siriSpeakReplies = CfgBool(L"siri.speakReplies", false);

    s.spotlightCompactRows = CfgBool(L"spotlight.compactRows", false);
    s.spotlightShowScrollbar = CfgBool(L"spotlight.showScrollbar", false);
    s.overlayGlassMode = ChoiceSetting(L"overlayColor.mode", {L"sync", L"liquid", L"clear", L"custom"}, 0);
    s.overlayTintMode = ChoiceSetting(L"overlayColor.tintMode", {L"sync", L"custom", L"off"}, 0);
    if (!HexSetting(L"overlayColor.tintColor", s.overlayTintColor)) {
        s.overlayTintColor[0] = 0x4A; s.overlayTintColor[1] = 0x90; s.overlayTintColor[2] = 0xE2;
    }
    s.overlayTintStrength = std::clamp(CfgInt(L"overlayColor.tintStrength", 35), 5, 100);
    s.overlayOpacity = std::clamp(CfgInt(L"overlayColor.opacity", 26), 0, 100);
    s.overlayBlur = std::clamp(CfgInt(L"overlayColor.blur", 22), 0, 100);
    s.overlayLiquidRim = CfgBool(L"overlayColor.liquidRim", true);

    s.spotlightClipImgStyle = CfgStr(L"spotlight.clipImgStyle");
    if (s.spotlightClipImgStyle != L"topCascade" && s.spotlightClipImgStyle != L"organicFan" &&
        s.spotlightClipImgStyle != L"cornerPeek" && s.spotlightClipImgStyle != L"steppedDeck" &&
        s.spotlightClipImgStyle != L"miniGrid" && s.spotlightClipImgStyle != L"peekStrip") {
        s.spotlightClipImgStyle = L"topCascade";
    }
    s.spotlightClipTxtStyle = CfgStr(L"spotlight.clipTxtStyle");
    if (s.spotlightClipTxtStyle != L"topCascade" && s.spotlightClipTxtStyle != L"organicFan" &&
        s.spotlightClipTxtStyle != L"cornerPeek" && s.spotlightClipTxtStyle != L"steppedCard" &&
        s.spotlightClipTxtStyle != L"unifiedGlass") {
        s.spotlightClipTxtStyle = L"steppedCard";
    }
    {
        std::wstring dp = CfgStr(L"spotlight.clipDepth");
        if (dp == L"2") s.spotlightClipDepth = 2;
        else if (dp == L"3") s.spotlightClipDepth = 3;
        else if (dp == L"4") s.spotlightClipDepth = 4;
        else s.spotlightClipDepth = 0;
    }
    s.spotlightClipBadge = CfgStr(L"spotlight.clipBadge");
    if (s.spotlightClipBadge != L"off" && s.spotlightClipBadge != L"frostedPill" &&
        s.spotlightClipBadge != L"frostedCircle" && s.spotlightClipBadge != L"accentCircle" &&
        s.spotlightClipBadge != L"minimalCircle") {
        s.spotlightClipBadge = L"frostedPill";
    }
    s.spotlightClipBadgeBlurSync = CfgBool(L"spotlight.clipBadgeBlurSync", true);
    s.spotlightClipBadgeBlur = std::clamp(CfgInt(L"spotlight.clipBadgeBlur", 28), 0, 100);
    s.spotlightClipGlassMode = ChoiceSetting(L"spotlight.clipGlassMode", {L"sync", L"overlays", L"liquid", L"clear", L"custom"}, 0);
    s.spotlightClipTintMode = ChoiceSetting(L"spotlight.clipTintMode", {L"sync", L"custom", L"off"}, 0);
    if (!HexSetting(L"spotlight.clipTintColor", s.spotlightClipTintColor)) {
        s.spotlightClipTintColor[0] = 0x4A; s.spotlightClipTintColor[1] = 0x90; s.spotlightClipTintColor[2] = 0xE2;
    }
    s.spotlightClipTintStrength = std::clamp(CfgInt(L"spotlight.clipTintStrength", 35), 5, 100);
    s.spotlightClipOpacity = std::clamp(CfgInt(L"spotlight.clipOpacity", 22), 0, 100);
    s.spotlightClipBlur = std::clamp(CfgInt(L"spotlight.clipBlur", 24), 0, 100);
    s.spotlightClipLiquidRim = CfgBool(L"spotlight.clipLiquidRim", true);
    s.spotlightClipKeepOpenOnPaste = CfgBool(L"spotlight.clipKeepOpenOnPaste", false);
    s.spotlightClipHoverShiftSelect = CfgBool(L"spotlight.clipHoverShiftSelect", true);

    ComputeSizes();
}

std::atomic<uint64_t> g_lastConfigWriteTime = 0;

bool ReloadSettingsIfFileChanged() {
    if (g_isShellHost) {
        static int s_lastShellSig = -1;
        int sig = Wh_GetIntValue(L"jl_sig", 0);
        if (sig == s_lastShellSig && g_cfgLoaded) return false;
        s_lastShellSig = sig;
        {
            std::lock_guard lock(g_cfgMutex);
            PopulateDefaultConfig(g_cfg);
            g_cfgLoaded = true;
        }
        auto& s = g_settings;
        s.menuStyleEnabled = Wh_GetIntValue(L"jl_enabled", 1) != 0;
        s.menuLook.background = (Background)std::clamp(Wh_GetIntValue(L"jl_bg", 0), 0, 5);
        int rgb = Wh_GetIntValue(L"jl_rgb", 0x333333);
        s.menuLook.color[0] = (uint8_t)((rgb >> 16) & 0xFF);
        s.menuLook.color[1] = (uint8_t)((rgb >> 8) & 0xFF);
        s.menuLook.color[2] = (uint8_t)(rgb & 0xFF);
        s.menuLook.opacity = std::clamp(Wh_GetIntValue(L"jl_opacity", 15), 0, 100);
        s.menuLook.blur = std::clamp(Wh_GetIntValue(L"jl_blur", 10), 0, 100);
        s.menuBrightnessLimit = std::clamp(Wh_GetIntValue(L"jl_brightLimit", 80), 0, 100);
        s.menuLook.border = (Border)std::clamp(Wh_GetIntValue(L"jl_border", 0), 0, 3);
        int bRgb = Wh_GetIntValue(L"jl_borderRgb", 0xFFFFFF);
        s.menuLook.borderColor[0] = (uint8_t)((bRgb >> 16) & 0xFF);
        s.menuLook.borderColor[1] = (uint8_t)((bRgb >> 8) & 0xFF);
        s.menuLook.borderColor[2] = (uint8_t)(bRgb & 0xFF);
        s.menuLook.borderWidth = std::clamp(Wh_GetIntValue(L"jl_borderWidth", 1), 0, 8);
        s.menuLook.borderOpacity = std::clamp(Wh_GetIntValue(L"jl_borderOpacity", 100), 0, 100);
        s.glowEdges = (GlowEdges)std::clamp(Wh_GetIntValue(L"jl_glowEdges", 0), 0, 2);
        s.glowSize = std::clamp(Wh_GetIntValue(L"jl_glowSize", 800), 0, 2000) / 100.0f;
        s.glowOpacity = std::clamp(Wh_GetIntValue(L"jl_glowOpacity", 63), 0, 100) / 100.0f;
        s.glowCustom = Wh_GetIntValue(L"jl_glowCustom", 0) != 0;
        int gRgb = Wh_GetIntValue(L"jl_glowRgb", 0xFFFFFF);
        s.glowColor[0] = (uint8_t)((gRgb >> 16) & 0xFF);
        s.glowColor[1] = (uint8_t)((gRgb >> 8) & 0xFF);
        s.glowColor[2] = (uint8_t)(gRgb & 0xFF);
        s.hideJumpListHeaders = Wh_GetIntValue(L"hideJumpListHeaders", 1) != 0;
        s.menuShowInScreenshots = Wh_GetIntValue(L"jl_showScreenshots", 1) != 0;
        {
            WCHAR imgBuf[MAX_PATH * 2]{};
            Wh_GetStringValue(L"jl_bgImgPath", imgBuf, ARRAYSIZE(imgBuf));
            s.menuBgImage.source = imgBuf[0] ? BgImageSource::Custom : BgImageSource::None;
            s.menuBgImage.path = imgBuf;
            s.menuBgImage.solid = Wh_GetIntValue(L"jl_bgImgSolid", 0) != 0;
            s.menuBgImage.backdropBlur = Wh_GetIntValue(L"jl_bgImgBackdropBlur", 1) != 0;
            s.menuBgImage.backdropBlurAmount = std::clamp(Wh_GetIntValue(L"jl_bgImgBackdropBlurAmt", 16), 0, 100);
            s.menuBgImage.opacity = std::clamp(Wh_GetIntValue(L"jl_bgImgOp", 70), 0, 100);
            s.menuBgImage.blur = std::clamp(Wh_GetIntValue(L"jl_bgImgBlur", 0), 0, 100);
            s.menuBgImage.cropX = std::clamp(Wh_GetIntValue(L"jl_bgImgCropX", 500), 0, 1000);
            s.menuBgImage.cropY = std::clamp(Wh_GetIntValue(L"jl_bgImgCropY", 500), 0, 1000);
            s.menuBgImage.cropZoom = std::clamp(Wh_GetIntValue(L"jl_bgImgCropZoom", 100), 100, 400);
            s.menuBgImage.keepTint = Wh_GetIntValue(L"jl_bgImgKeepTint", 1) != 0;
        }
        return true;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    std::wstring path = ConfigFilePath();
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    uint64_t stamp = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                     fad.ftLastWriteTime.dwLowDateTime;
    uint64_t prev = g_lastConfigWriteTime.load();
    if (prev == stamp && g_cfgLoaded) return false;
    {
        std::lock_guard lock(g_cfgMutex);
        PopulateDefaultConfig(g_cfg);
        LoadConfigFromFile(path, g_cfg);
        g_cfgLoaded = true;
    }
    LoadSettings();
    g_lastConfigWriteTime.store(stamp);
    return true;
}


// >>> MODULE_HEADER_BEGIN
// Module:  src/02_core_utils_and_images.hpp
// Purpose: Dock sizing math, XAML/WinRT helpers, PressAnimation, shell jobs, mod message window, Property Overrides, and WIC/ICNS/ICO image decoding.
// <<< MODULE_HEADER_END
