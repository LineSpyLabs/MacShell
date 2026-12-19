// ==WindhawkMod==
// @id              macshell
// @name            MacShell
// @description     Enhanced fork of Zach Vaughn's MacOS Style Dock with floating frosted Dock Stacks, Tahoe Spotlight, Multi-Select Clipboard Drag-and-Drop, Siri AI, Region Snip & OCR, draggable Live Dock Widgets & Background Apps Fan, animated Volume/Brightness HUD, Win32 #32768 Menu Glass, custom Alt+Tab borders, macOS window animations, dual Light/Dark Icon Packs, Global Colored Glass Tint, Auto Glass & Liquid Glass, and a searchable Dock Settings window
// @version         1.9.9
// @author          LineSpy
// @github          https://github.com/LineSpyLabs
// @homepage        https://github.com/LineSpyLabs/MacShell
// @include         *
// @architecture    x86-64
// @compilerOptions -lole32 -loleaut32 -luuid -lruntimeobject -lversion -lgdi32 -lshell32 -lshcore -ladvapi32 -ldwmapi -lgdiplus -ld2d1 -ld3d11 -ldxgi
// @license         GPL-3.0
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# MacShell

An expanded fork of Zach Vaughn's **MacOS Style Dock** for Windows 11. It turns
the native Windows 11 taskbar into a macOS-style dock with frosted glass (or
real GPU Liquid Glass), **Auto Glass** theme syncing, **Global Colored Glass
Tint**, smooth magnification curves, **unlimited draggable Folder Stacks & Live
Dock Widgets**, **Background Apps** tray fan/grid, running dots, hover labels,
File Explorer first, Recycle Bin last, 4-corner hot corners, a cursor hover glow
spotlight, an animated hardware-accelerated **Volume, Brightness & Virtual
Desktop HUD**, **Win32 `#32768` Menu Acrylic Glass**, customizable **Alt+Tab
selection borders**, dual **Light & Dark Icon Packs**, custom fonts, macOS
window animations, built-in **Tahoe Spotlight** with **Multi-Select Clipboard
Drag-and-Drop**, **Multi-AI Assistant**, **Region Snip & OCR**, and a built-in
searchable **Dock Settings** window.

It restyles the real taskbar instead of replacing it, so pinned apps,
right-click menus, drag-and-drop, and app reordering all keep working natively.
You can also toggle **Enable Dock** off at any time to keep the default
Windows 11 taskbar while continuing to use Spotlight, Siri AI, Region Snip, the
Volume & Brightness HUD, Win32 Menu Glass, and window animations.

## How to Open Dock Settings

- **Right-click any empty space on the dock** (left/right ends, top/bottom
  padding, or divider areas) or right-click the **Recycle Bin**, and click
  **Edit Dock Settings** (works cleanly alongside Nilesoft Shell).
- You can also flip **Open Dock Settings Window** in Windhawk's Settings tab
  and click **Save** to open it at any time.

Settings are stored in `%LOCALAPPDATA%\MacShell\settings.ini` (with
automatic one-time import from legacy Windhawk settings). Every change in the
Dock Settings window saves and applies live immediately.

---

## Core Feature Highlights

### 1. Unlimited Floating Frosted Dock Stacks & Live Widgets
- **Mixed Folder & App Stacks:** Pin unlimited folders or custom mixed stacks of
  folders, apps, and files with native frosted-glass popups (**Grid**, **List**,
  **Fan**, and **Automatic** views).
- **Rich Stack Controls:** Smooth scrolling with corner-safe scrollbars,
  animated close-and-reopen subfolder & stack switching, fine X/Y offset
  controls, **Item Name Display** (*Always*, *On Hover*, *Hidden*), **Hide List
  Type Labels**, keyboard navigation, drag-and-drop pinning, per-item custom
  icons & names, Dual Icon Pack sync, and an in-app **Stack Builder**.
- **Draggable Live Mini-Widgets (Up to 6):** Place **Analog Clock**, **Digital
  Clock**, **Calendar**, **CPU & RAM**, **Live Weather**, **Spotlight**, **AI
  Assistant**, **Region Snip**, or **Background Apps** anywhere on the dock
  (left, center, right, or custom slot) and drag to reorder live.
- **Background Apps Tray Fan / Grid:** Mirror Windows' hidden tray apps (`^`)
  directly inside a macOS Fan, Grid, or List popup with Dual Icon Pack support,
  silent off-screen tray wake (zero `^` popup flash), frame-1 native context
  menu snapping directly beside the clicked icon, live refresh when an app
  exits, and order-preserving updates.

### 2. Built-In macOS Tahoe Spotlight & Multi-Select Clipboard Drag
- **Instant Search & Browse (`Alt + Space`):** Draggable frosted-glass launcher
  with **Compact Search Bar**, **Hover Search Bar** (pill-only until hovered),
  and **Search + Menu** modes, **Everything IPC** + cached local file search,
  open window switcher (including elevated Administrator windows), live
  calculator, unit & currency converter, date/age calculator, color swatches,
  dictionary (`define <word>`), weather (`weather <city>`), background timers,
  alarms, and stopwatch with laps.
- **Clean Row & Layout Polish:** Toggle **Compact Rows** vs. **Balanced Rows**,
  **Show Scrollbar** (auto-hiding overlay or symmetric zero-gutter hidden),
  **Hide App Names**, **Hide Shortcut Hints** (`Ctrl+1`–`4`), **Hide Result
  Type Badges**, and independent **Upper Search Bar** & **Lower Panel** custom
  background images.
- **Multi-Select Clipboard History & Floating Drag-and-Drop (`Ctrl + 4`):**
  - Select multiple text clips and images with **`Ctrl + Click`** or
    **`Shift + Click`** (plus optional **Hover Shift-Select** to start a range
    right from the hovered item).
  - Drag single or multiple clips directly out of Spotlight into browsers, chat
    apps, editors, or Explorer with **11 frosted glass preview styles** and
    corner-aligned count badges.
  - Customize stack depth (`Auto / 2 / 3 / 4`), badge style & blur sync,
    dedicated glass tint/opacity/rim controls, and **Keep Open on Paste** (and
    automatically keeps the popup open if an external paste target rejects a
    drop).

### 3. Multi-AI Assistant (Siri Orb) & Region Snip + OCR
- **On-the-Fly Multi-AI Switcher (`Ctrl + Shift + Space`):** Switch seamlessly
  between **Gemini**, **ChatGPT**, **Claude**, **Groq**, **Perplexity**,
  **DeepSeek**, **OpenRouter**, **Ollama**, and custom OpenAI-compatible
  endpoints with optional web fallback, streaming/card UI, image attachments,
  clickable web citations, voice input (Windows Dictation, Groq Whisper, Gemini
  Audio, OpenAI Whisper, or local Whisper), and optional spoken replies.
- **Region Snip, OCR & Pinned Clips (`Ctrl + Shift + A`):** Capture any screen
  region or full monitor to send directly to **AI Assistant**, run instant
  offline **Windows OCR** text extraction, reverse-search on **Google Lens** or
  up to 2 custom web URLs (with optional auto-paste), or **Pin** the screenshot
  as a floating draggable glass reference overlay on your desktop.

### 4. Global Appearance, Colored Glass Tint & Liquid Glass
- **Global Appearance with Auto Glass:** Switch synced surfaces and the Dock
  Settings window between **Light Glass**, **Dark Glass**, **Auto Glass** (keeps
  frosted blur and Liquid Glass active while following Windows Light/Dark theme
  changes automatically), **Dark**, and **Light**.
- **Global Colored Glass Tint & Wallpaper Chameleon:** Apply a unified colored
  glass wash across Dock, System Tray, Alt+Tab, Hover Previews, Menus/Jump
  Lists, Tooltips, Volume HUD, Folder Stacks, Spotlight, and Floating Overlays—
  or enable **Wallpaper Chameleon Tint** to extract and track your desktop
  wallpaper's dominant accent automatically.
- **Consolidated Floating Overlays Glass:** Control frosted/liquid glass, tint,
  opacity, blur, and rim highlights for Capture Toolbars, Toasts, and Timer
  Alert Cards from a single unified section.
- **All-in-One & Per-Surface Background Images:** Assign a master wallpaper or
  per-surface images with interactive focal crop (`X / Y / Zoom`), image blur,
  and *See-Through* (with backdrop blur & tint veil) vs. *Solid* modes.
- **Auto & On-Demand Power Saving Mode:** Automatically transitions Glass and
  Liquid Glass surfaces to crisp Solid Dark or Solid Light on low battery or
  Windows Energy Saver, or toggle manually anytime via Spotlight (`ps`).

### 5. Win32 `#32768` Menu Glass & System Tray Enhancements
- **Synced Classic Menu Acrylic Glass:** Applies your Dock/Menu frosted Acrylic
  blur, translucent glass rim, and accent hover pills to standard Win32 `#32768`
  tray and app menus (AltSnap, Proton VPN, Windhawk, LocalSend, and classic
  desktop apps) while automatically skipping Nilesoft Shell.
- **Zero Black Side Caps & Reliable Outside-Click Dismissal:** Automatically
  suppresses Windows' legacy `SPI_SETSELECTIONFADE` fade-out artifact while Win32
  menu blur is active (restored cleanly on unload/toggle) and applies the
  KB135788 foreground fix to `TrackPopupMenu`/`TrackPopupMenuEx` so Flutter,
  Electron, and Qt tray menus opened from Windows' `^` overflow always dismiss
  cleanly when clicking the desktop.
- **Unified 4-Corner Hot Corners & System Tray Glass:** Assign actions to all
  four screen corners (*Top-Left*, *Top-Right*, *Bottom-Left*, *Bottom-Right*),
  customize System Tray anchor position, hot-corner auto-hide (stays anchored
  while `^` overflow is open), padding, offsets, corner roundness, and matching
  frosted or Liquid Glass styling for the **`^` hidden icons overflow** popup.

### 6. Animated Volume, Brightness & Virtual Desktop HUD
- **6 Custom Hardware-Accelerated Direct2D/DirectWrite Styles:** **iOS
  Vertical**, **iOS Horizontal**, **Rotary Dial**, **macOS Pill**, **macOS
  Square**, and **Windows 11 Glass** (plus **Windows Default** and **None**).
- **6 GPU Panel Animations:** *Tactile Slide & Scale*, *Liquid Pop*, *Dynamic
  Island Morph*, *Elastic Stretch*, *Glass Unfold*, and *Smooth Fade* with speed
  control (`50–200%`), bespoke radial/wheel/arc animations on the Rotary Dial,
  zero-shake GPU-scaled readouts, 3-slot Rotary Dial background images, 9 screen
  positions with fine X/Y offsets, dock scroll / 2-finger swipe volume control,
  clickable mute, custom volume feedback sounds, mic-mute / Caps Lock / Virtual
  Desktop indicators, and surgical native Windows OSD suppression.

### 7. Window Animations, Alt+Tab Borders, Icons & Fonts
- **Window Animations (Minimize, Maximize, Open & Close):** Hardware-accelerated
  minimize/restore (**Genie**, **Classic**, **Scale**, **Suction**, **Lamp**,
  **Accordion**, **Tuck**, **Drop**, **Taper**), maximize/unmaximize (**Silk**,
  **Spring**, **Lift**), and window open/close effects (**Pop**, **Snap**,
  **Shutoff**, **Shatter**, **Vortex**, **Ripple**, **Whirlpool**, **Fire**,
  **Glitch**, **Melt**, **Origami**, **Blinds**, **Scanline**, **Matrix**,
  **Terminal**, **Slash**, **Multiverse**, **Rift**, **Pixel**, **Fracture**,
  **Poltergeist**, **Phantom**, **Malware**, **Crumple**, or customizable
  **Random** pools) with duration sliders, physics intensity, and live previews.
- **Upgraded Alt+Tab & Task View Selection Borders:** 7 highlight border styles
  (*Liquid Glass*, *Aurora*, *Neon Glow*, *Focus Pill*, *Side Rails*,
  *Viewfinder*, *Titanium*) with thickness (`1–6 px`) and Accent / Sync / Custom
  colors tracking both keyboard Alt+Tab and 3-finger trackpad swipes instantly.
- **Dual Light & Dark Icon Packs:** Assign dedicated **Light** and **Dark**
  Icon Pack folders (`.png`, `.icns`, `.ico`, `.webp`) that swap automatically
  with your dock theme, plus automatic File Explorer / Start / Empty & Full
  Recycle Bin loading, custom app aliases, and proportional size normalization.
- **Dock & Icon Hover Glow + Magnification Curves:** Smooth radial spotlight
  inside the dock plate, shape-matched **Icon Hover Halo**, **Icon Hover
  Highlight**, optional **Dim Unhovered Icons**, **macOS Launch Bounce**, and 4
  magnification curves (**Bell**, **Spotlight Peak**, **Wave**, **Spring
  Bounce**).
- **macOS Notification Badges, Progress Bars & Adaptive Squircle Icons:**
  **Red Dot**, **Numbered Pill**, **Accent Dot**, **Windows Default**, or
  **Off** badges (including Discord/OBS/Teams Win32 overlays), **macOS** /
  **Hybrid** progress bars, continuous icon corner roundness (`0–100`), and
  adaptive diagonal inner glass borders.
- **Custom Fonts:** Built-in presets plus up to 3 private `.ttf` / `.otf` font
  imports assigned independently to the **Rotary Dial**, **Volume & Brightness
  HUD**, **Dock Hover Labels**, **Spotlight & AI**, **Folder Stacks**, and
  **Settings Window**.
- **Searchable Built-In Dock Settings Window:** 15 categories with instant live
  search (`Ctrl+F`), built-in & custom **Presets**, GPU **Live Dock Glass**,
  custom accent colors, precision sliders, Undo (`Ctrl+Z`), section history
  (`Alt+←/→`), and **Import / Export / Reset** backups.

---

## Shortcuts & Quick Controls

| Control | Action |
| --- | --- |
| **Alt + Space** · **Ctrl + Shift + Space** | Open Spotlight · Open Siri AI |
| **Ctrl + Shift + A** | Start Region Snip (AI / OCR / Web Lens / Pin) |
| **Ctrl + 1..5** (in Spotlight) | Switch Apps / Files / Actions / Clipboard / Siri AI |
| **Ctrl / Shift + Click + Drag** (in Clipboard) | Multi-select & drag clips out with frosted card stack |
| **Space** (in Spotlight Files) | Quick Look inline file preview |
| **Alt + Space → `ps`** | Toggle Power Saving Mode (Glass ↔ Solid) |
| **Drag Folder Stack / Live Widget on Dock** | Reorder anywhere on the dock (auto-saved) |
| **Right-Click Dock** (padding, dividers, or Recycle Bin) | Open Dock Settings menu |
| **Right-Click Background Apps Fan** | Open app's native tray menu beside the clicked icon |
| **Scroll / 2-Finger Swipe over Dock** | Adjust system volume |
| **Click HUD Speaker / Dial Number** | Toggle mute |
| **Right-Click HUD** | Dismiss overlay immediately |
| **Ctrl + F** (in Dock Settings) | Focus search bar |
| **Ctrl + Z** (in Dock Settings) | Undo last setting change or preset |
| **Alt + ← / →** · **Alt + ↑ / ↓** | Navigate section history · switch sidebar category |
| **Shift + Drag** · **Click Slider Value** | Bypass default snap tick · type exact number |
| **Ctrl + Shift + G** | Freeze Settings window glass for screenshots |
| **Win + Ctrl + Shift + G** | Freeze Dock & Overlay Liquid Glass for screenshots |
| **Win + Ctrl + Shift + K** | Emergency stop Liquid Glass back to frosted glass |

---

## Spotlight Quick Syntax & Built-In Tools

| Query Example | Result |
| --- | --- |
| `timer 5m tea` / `timer 1h 30m` | Starts a background countdown timer with frosted alert card & ringtone |
| `alarm 7:30 am gym` / `alarm in 20m` | Schedules a 12h, 24h, or relative alarm with repeat sound controls |
| `sw` / `stopwatch` | Interactive live stopwatch with clickable laps & 2-finger horizontal swipe |
| `100 usd to inr` / `500 aed` | Live exchange rate conversion with one-click swap (`⇄`) |
| `(45 * 18) / 3` / `180 cm to ft` | Instant math evaluation and length/weight/temperature unit conversion |
| `days until dec 25` / `today + 45d` | Date arithmetic, countdowns, and birth-date age calculator |
| `#FF9500` / `rgb(255,149,0)` | Live color swatch preview with hex/RGB click-to-copy |
| `define serendipity` | Instant dictionary lookup card inside Spotlight |
| `weather Tokyo` | Live Open-Meteo current conditions & forecast card |
| `g windhawk` / `yt lofi` / `gh dock` | Quick Keys web search (customizable in Spotlight settings) |
| `ps` | Toggle Power Saving Mode (switches Glass/Liquid Glass ↔ Solid on demand) |

---

## Clipboard Drag-and-Drop Preview Styles (All 11 Styles)

| Group | Available Styles |
| --- | --- |
| **Image Stack Styles (6)** | **Top Cascade**, **Organic Fan**, **Corner Peek**, **Stepped Deck**, **Mini Grid**, **Peek Strip** |
| **Text Card Styles (5)** | **Top Cascade**, **Organic Fan**, **Corner Peek**, **Stepped Card**, **Unified Glass** |
| **Count Badge Styles (5)** | **Frosted Pill**, **Frosted Circle**, **Accent Circle**, **Minimal Circle**, **Off** (synced or custom blur) |
| **Stack Depth & Behavior** | **Auto** (2 for Image/Text, 3 for Mixed), **2**, **3**, or **4** visible layers; **Hover Shift-Select**; **Keep Open on Paste** |

---

## Built-In AI Providers & Voice Engines

| Type | Supported Providers / Engines |
| --- | --- |
| **Cloud & Web AI (7)** | **Google Gemini**, **OpenAI ChatGPT**, **Anthropic Claude**, **Groq Fast AI**, **Perplexity**, **DeepSeek**, **OpenRouter** |
| **Local & Custom AI (2)** | **Ollama** (`http://127.0.0.1:11434`), **Custom OpenAI-Compatible Endpoint** (LM Studio, vLLM, llama.cpp) |
| **Voice Dictation & STT (7)** | **Windows Dictation**, **Groq Whisper Large v3**, **Groq Whisper Turbo**, **Gemini Audio**, **OpenAI Transcribe**, **OpenAI Whisper**, **Custom Whisper Server** |
| **Region Snip Targets** | **Ask AI Assistant**, **Windows Offline OCR**, **Google Lens**, **Bing Visual Search**, **Yandex Images**, up to **2 Custom Web URLs**, or **Pin Floating Snip** |

---

## Dock Settings Categories (15 Sections)

| # | Category | What You Can Customize |
| --- | --- | --- |
| 1 | **Layout & Behavior** | Enable Dock, size, padding, spacing, magnification curve, auto-hide, multi-monitor, offsets |
| 2 | **Dock Appearance** | Global sync / custom theme, Colored Glass Tint, Wallpaper Chameleon, blur, border, background image |
| 3 | **Items & Icons** | Start/Explorer/Recycle Bin, Folder Stacks, Live Widgets, Background Apps, badges, dots, progress, squircles |
| 4 | **Icon Pack & Custom** | Dual Light & Dark Icon Packs, aliases, system icon auto-load, roundness, normalization, margins |
| 5 | **System Tray** | Visibility (Visible / Hover / Hidden), anchor corner, `^` overflow glass, tooltip hiding, shadow, padding |
| 6 | **Menus & Previews** | Alt+Tab & Task View glass, 7 selection border styles, Hover Previews, Jump Lists, Win32 `#32768` Menu Glass |
| 7 | **Hot Corners** | Independent actions & custom commands for all 4 screen corners plus trigger delay & tray slide speed |
| 8 | **Liquid Glass** | Refraction edge style, depth, strength, blur, chromatic dispersion, vibrancy, grain, cursor caustic & click ripple |
| 9 | **Glow & Labels** | Dock cursor spotlight, shape-matched Icon Hover Halo, edge highlight, dim unhovered icons, dividers, tooltips |
| 10 | **Volume & Brightness** | 6 HUD styles, 6 GPU animations, Rotary Dial accents & 3 image slots, scroll volume, feedback sounds, OSD hide |
| 11 | **Fonts** | Up to 3 private `.ttf`/`.otf` font imports assigned independently to Dial, HUD, Labels, Spotlight, Stacks & UI |
| 12 | **Window Animations** | Minimize, Restore, Maximize, Unmaximize, Launch & Close GPU animations, random pools & program exclusions |
| 13 | **Spotlight** | Modes, layout, rows/scrollbar, Multi-Select Clipboard Drag (11 styles), Floating Overlays, Timers, AI & Region Snip |
| 14 | **Preferences** | Master Appearance (Auto Glass), Power Saving, Accent, Presets, Live Window Glass, All-in-One Wallpaper, Backups |
| 15 | **About** | Version badge, modified count, settings folder shortcut, system info copy, full shortcuts & tips reference |

---

## Surface Glass & Sync Matrix

| Surface | Frosted Blur | Liquid Glass | Global Tint Sync | Custom Image |
| --- | --- | --- | --- | --- |
| **Dock Plate** | Yes | Yes | Yes | Yes (All-in-One or Custom) |
| **System Tray & `^` Overflow** | Yes | Yes | Yes | Yes (All-in-One or Custom) |
| **Alt+Tab & Hover Previews** | Yes | Yes | Yes | Yes (All-in-One or Custom) |
| **Taskbar Jump Lists** | Yes (DWM) | Frosted Only* | Yes | Yes (AppContainer staged) |
| **Classic Win32 `#32768` Menus** | Yes (Acrylic) | Frosted Only | Yes | — |
| **Volume & Brightness HUD** | Yes | Yes | Yes (+ Custom) | Yes (+ 3 Rotary Dial slots) |
| **Dock Folder Stacks & Tray Fan** | Yes | Yes (Rim) | Yes (+ Custom) | Yes (All-in-One or Custom) |
| **Spotlight & AI Assistant** | Yes | Yes (Rim) | Yes (+ Custom) | Yes (Upper Bar + Lower Panel) |
| **Floating Overlays & Drag Cards** | Yes | Yes (Rim) | Yes (+ Custom) | — (Always crisp glass) |

*\*Taskbar app Jump Lists render inside Windows' sandboxed `ShellExperienceHost.exe` AppContainer and use native live DWM frosted blur.*

---

## Architecture & Process Routing

MacShell is organized into **17 internal modules** compiled into a
single Windhawk mod binary, routing behavior strictly by host process:

| Process | Active Subsystems |
| --- | --- |
| **`explorer.exe`** | Dock layout & magnification, Liquid Glass D3D11/D2D1 renderer, Auto-Hide, Folder Stacks, Live Widgets, Background Apps tray bridge, System Tray & `^` overflow glass, Alt+Tab / Task View / Preview surfaces, Volume/Brightness HUD, Spotlight, Siri AI, Region Snip, Dock Settings UI, and MacGenie coordinator |
| **`ShellExperienceHost.exe`** | Lightweight AppContainer Jump List frosted glass & staged background image helper (synced via Windhawk cross-process store) |
| **64-bit App Processes** | Hardware-accelerated **MacGenie** window animations + **Win32MenuGlass** (`#32768` Acrylic blur, hover pills, frame-1 tray menu snapping & KB135788 foreground dismissal) |

---

## Backup, Presets & Clean Unload

- **Configuration Path:** `%LOCALAPPDATA%\MacShell\settings.ini`
  (atomic temp-file swap on every save so settings never corrupt).
- **Encrypted Key Vault:** `%LOCALAPPDATA%\MacShell\siri_keys.dat`
  (per-user DPAPI encrypted; never included in INI exports so sharing presets is
  always safe).
- **Built-In Presets & Backups:** Switch themes in one click from **Preferences
  → Presets**, save unlimited custom presets, or **Export / Import / Reset**
  your complete `.ini` configuration anytime.
- **Clean Unload:** Disabling or unloading the mod cleanly restores Windows'
  taskbar height, auto-hide state, `SPI_SETSELECTIONFADE` setting, private font
  handles, window hooks, and GDI/Direct2D/Direct3D resources while zeroing
  in-memory API keys.

---

## Release Highlights (v1.9.9)

- **Multi-Select Clipboard Drag-and-Drop:** Full `Ctrl+Click` / `Shift+Click` /
  Hover Shift-Select support with 11 frosted floating drag preview styles,
  corner-aligned count badges, and **Keep Open on Paste**.
- **Background Apps Native Tray Menus & Zero-Flash Wake:** Silent off-screen
  overflow pre-warming & wake, frame-1 in-process `#32768` menu snapping beside
  the clicked Fan/Grid icon, order-preserving live refresh on exit, and KB135788
  outside-click dismissal for LocalSend (Flutter) and async tray menus.
- **Win32 `#32768` Menu Acrylic Glass:** Synced frosted Acrylic blur, custom
  rounded glass rim, accent hover pills, automatic session-only Selection Fade
  suppression (zero black side caps), and automatic Nilesoft Shell exclusion.
- **Global Colored Glass Tint & Consolidated Floating Overlays:** Unified glass
  tinting across every surface plus dedicated controls for Capture Toolbars,
  Toasts, and Timer Alert Cards.
- **Spotlight Ergonomics & Region Snip:** Hover Search Bar mode, Balanced vs.
  Compact rows, symmetric zero-gutter optional scrollbar, Hide Shortcut Hints /
  Result Type Badges, Region Snip OCR / Web Lens / Pinned Snips, and full
  security hardening (DPAPI memory wipe on unload + `http(s)://` URL validation).

---

## Privacy & Security

- **Local-First Configuration:** All settings stay in `%LOCALAPPDATA%\MacShell\settings.ini`; no telemetry or analytics are collected.
- **DPAPI-Encrypted API Key Vault:** AI and Whisper STT API keys are encrypted per-user with Windows `CryptProtectData` (`CRYPTPROTECT_UI_FORBIDDEN`), never written to `settings.ini` or logged, and zeroed in memory with `SecureZeroMemory` on unload.
- **Hardened Networking & Launching:** Outbound WinHTTP requests enforce **TLS 1.2 / TLS 1.3** with full certificate validation (zero certificate bypass flags) and strict response size caps. AI citations, lightbox links, Quick Keys, and snip targets validate `http://` / `https://` schemes before launching via `ShellExecuteW`.
- **Safe System DLL Loading:** All dynamic Windows DLLs load explicitly with `LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)`.

---

## Icon Assets & Compatibility

**Want icon assets to style your dock?**

- [MacOS-Icons folder](https://drive.google.com/drive/folders/17wYDZKV8ZcducFInEchPXuOWrufcAbnx?usp=sharing):
  macOS-style icons for File Explorer and the Recycle Bin.
- [macOSicons](https://macosicons.com/): a large free collection of macOS app
  icons, as `.icns` or PNG files.
- [macOS Icon Gallery](https://www.macosicongallery.com/search/): icon designs
  from the macOS App Store.

| Your PC | Works? |
| --- | --- |
| Windows 11, version 25H2 or 24H2 | Yes |
| Windows 11, version 23H2 or older | Not supported |
| Windows 10 | No |
| Windows Insider builds | Not supported |
| Taskbar at the bottom, normal size | Yes |
| Several monitors | Yes, each taskbar becomes its own dock |
| ExplorerPatcher / StartAllBack / other taskbar mods | Turn them off first |

- **Use the dock's own Auto-Hide**, not Windows' "Automatically hide the
  taskbar". The mod manages Windows' setting behind the scenes and restores it
  when turned off.
- **High-Res Icons** requires the October 2024 update (KB5044384) or later.

## Liquid Glass & Troubleshooting

Off by default under **Liquid Glass** in Dock Settings. When enabled, supported
surfaces refract what is behind them like real glass.

1. **Slight delay:** Screen content behind the surface is captured and refracted,
   so fast scrolling or video trails by 1–2 frames (dock magnification itself is
   not delayed).
2. **Hidden from screen captures:** To avoid refracting themselves, Liquid Glass
   surfaces are excluded from screenshots and screen sharing. Press
   **Win+Ctrl+Shift+G** to freeze the glass so the dock appears in screenshots;
   press **Win+Ctrl+Shift+K** for an immediate emergency stop back to frosted
   glass.
3. **Nilesoft Shell Compatibility:** Win32 `#32768` Menu Glass automatically
   detects and skips Nilesoft Shell menus, and right-clicking dock padding opens
   Dock Settings cleanly without conflict.
4. **Everything File Search:** Install Voidtools *Everything* (1.4 or 1.5a) to
   accelerate Spotlight file search via instant Everything IPC; without it,
   Spotlight automatically falls back to its built-in cached local file indexer.

## Credits & License

Created by **LineSpy** ([LineSpyLabs](https://github.com/LineSpyLabs)) as an
expanded fork of **Zach Vaughn**'s
[MacOS Style Dock](https://github.com/zachvdev). Original taskbar height, icon
dragging, menu placement, auto-hide, thumbnail preview, hybrid dot, Task View,
squircle curve, and Liquid Glass inspirations come from m417z, notdominicc,
Asteski, PaintCode, and DreY85 / ALTaleX. Window minimize, restore, open, and
close genie animations are adapted from **Abdullah Masood**, **Potassiumuncher**,
**MrCrustyToast**, and **ReDrag**. The built-in Tahoe Spotlight & Launchpad
workflow and Everything IPC search are inspired by **Thiago Silva**'s
[Siri Plus Launchpad](https://github.com/brideinflame-rgb/Siri-Plus-Launchpad).

Licensed under the **GNU General Public License v3.0 (GPL-3.0)**.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- rightClickMenu: true
  $name: Right-Click Dock Menu
  $description: Right-click empty dock padding, dividers, or Recycle Bin to show Edit Dock Settings, Task Manager, and Windows Taskbar Settings. (Default = Enabled)
- openSettingsNow: false
  $name: Open Dock Settings Window
  $description: Flip this switch and click Save to open the searchable Dock Settings window immediately.
- resetSettings: false
  $name: Reset All Dock Settings
  $description: Turn this on and click Save to reset all saved Dock Settings back to factory defaults.
*/
// ==/WindhawkModSettings==
