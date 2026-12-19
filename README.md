MacShell

A complete macOS-inspired desktop shell for Windows 11, built as a single Windhawk mod.

An expanded fork of Zach Vaughn's MacOS Style Dock for Windows 11, MacShell transforms the native Windows 11 taskbar into a frosted or GPU Liquid Glass dock while adding unlimited Folder Stacks & Live Widgets, Tahoe Spotlight, Multi-Select Clipboard Drag-and-Drop, a Multi-AI Siri Orb, Region Snip & OCR, an animated Volume / Brightness / Virtual Desktop HUD, Win32 #32768 Menu Glass, custom Alt+Tab selection borders, macOS window animations, Dual Light/Dark Icon Packs, and a built-in searchable Settings window.

MacShell restyles the real Windows 11 taskbar rather than replacing it, so pinned apps, right-click menus, drag-and-drop, and app reordering continue working natively. You can also toggle Enable Dock off anytime to keep the standard Windows taskbar while still using Spotlight, Siri AI, Region Snip, the Volume/Brightness HUD, Win32 Menu Glass, and window animations.

Quick Installation (No Python Required)

Regular users only need the single macshell.wh.cpp file—you do not need Python or the src/ folder.

Install Windhawk (x86-64).

Open macshell.wh.cpp in this repository (or download it from Releases) and copy all of its code (Raw → Ctrl + A → Ctrl + C).

In Windhawk, click Create a new mod (bottom right), replace the starter template with the copied code, and click Compile mod.

Exit editing mode to activate MacShell.

Optional: Import the Recommended Dark Glass Preset (macshell-settings.ini)

MacShell generates clean default settings automatically on first launch. To try the author's Dark Glass / Rotary Dial / Hover Spotlight preset:

Download macshell-settings.ini from this repository.

Right-click empty padding on the dock (or the Recycle Bin) → Edit Dock Settings.

Go to Preferences → Backup & Presets → Import, select macshell-settings.ini, and enjoy—changes apply live immediately.

How to Open MacShell Settings

Right-click any empty space on the dock (left/right ends, top/bottom padding, or dividers) or right-click the Recycle Bin, then click Edit Dock Settings (works cleanly alongside Nilesoft Shell).

Alternatively, open MacShell in Windhawk → Settings tab → toggle Open Dock Settings Window on → click Save.

Settings save locally to %LOCALAPPDATA%\MacShell\settings.ini with live instant apply.

Core Feature Highlights

1. Unlimited Floating Frosted Dock Stacks & Live Widgets

Mixed Folder & App Stacks: Pin unlimited folders or custom mixed stacks of folders, apps, and files with native frosted-glass popups (Grid, List, Fan, and Automatic views).

Rich Stack Controls: Smooth scrolling with corner-safe scrollbars, animated subfolder/stack switching, fine X/Y offsets, Item Name Display (Always, On Hover, Hidden), Hide List Type Labels, keyboard navigation, drag-and-drop pinning, per-item custom icons & names, Dual Icon Pack sync, and an in-app Stack Builder.

Draggable Live Mini-Widgets (Up to 6): Place Analog Clock, Digital Clock, Calendar, CPU & RAM, Live Weather, Spotlight, AI Assistant, Region Snip, or Background Apps anywhere on the dock (left, center, right, or custom slot) and drag to reorder live.

Background Apps Tray Fan / Grid: Mirrors Windows' hidden tray apps (^) inside a macOS Fan, Grid, or List popup with Dual Icon Pack support, silent off-screen tray wake (zero ^ popup flash), frame-1 native context menu snapping beside the clicked icon, live refresh on app exit, and order-preserving updates.

2. Built-In macOS Tahoe Spotlight & Multi-Select Clipboard Drag

Instant Search & Browse (Alt + Space): Draggable frosted-glass launcher with Compact Search Bar, Hover Search Bar (pill-only until hovered), and Search + Menu modes, Everything IPC + cached local file search, open window switcher (including elevated Admin windows), live calculator, unit & currency converter, date/age calculator, color swatches, dictionary, live weather, background timers, alarms, and stopwatch with laps.

Clean Row & Layout Polish: Toggle Compact Rows vs. Balanced Rows, Show Scrollbar (auto-hiding overlay or symmetric zero-gutter hidden), Hide App Names, Hide Shortcut Hints, Hide Result Type Badges, and independent Upper Search Bar & Lower Panel background images.

Multi-Select Clipboard History & Floating Drag-and-Drop (Ctrl + 4):

Select multiple text clips and images with Ctrl + Click or Shift + Click (plus optional Hover Shift-Select).

Drag single or multiple clips straight out of Spotlight into browsers, chat apps, editors, or Explorer with 11 frosted glass preview styles and corner-aligned count badges.

Customize stack depth (Auto / 2 / 3 / 4), badge style & blur sync, dedicated glass tint/opacity/rim controls, and Keep Open on Paste (also automatically stays open if a drop target rejects a paste).

3. Multi-AI Assistant (Siri Orb) & Region Snip + OCR

On-the-Fly Multi-AI Switcher (Ctrl + Shift + Space): Switch seamlessly between Gemini, ChatGPT, Claude, Groq, Perplexity, DeepSeek, OpenRouter, Ollama, and custom OpenAI-compatible endpoints with optional web fallback, image attachments, clickable web citations, voice input (Windows Dictation, Groq Whisper, Gemini Audio, OpenAI Whisper, or local Whisper), and optional spoken replies.

Region Snip, OCR & Pinned Clips (Ctrl + Shift + A): Capture any screen region or full monitor to send directly to AI Assistant, extract text via offline Windows OCR, reverse-search on Google Lens or up to 2 custom web URLs (with optional auto-paste), or Pin screenshots as floating draggable glass reference overlays.

4. Global Appearance, Colored Glass Tint & Liquid Glass

Global Appearance with Auto Glass: Switch synced surfaces and the Settings window between Light Glass, Dark Glass, Auto Glass (follows Windows Light/Dark theme automatically while keeping glass active), Dark, and Light.

Global Colored Glass Tint & Wallpaper Chameleon: Apply a unified colored glass wash across every surface, or enable Wallpaper Chameleon Tint to track your desktop wallpaper's dominant accent automatically.

Consolidated Floating Overlays Glass: Control glass, tint, opacity, blur, and rim highlights for Capture Toolbars, Toasts, and Timer Alert Cards from one unified section.

All-in-One & Per-Surface Background Images: Assign a master wallpaper or per-surface images with focal crop (X / Y / Zoom), image blur, and See-Through vs. Solid modes.

Auto & On-Demand Power Saving Mode: Transitions Glass and Liquid Glass surfaces to crisp Solid Dark/Light on low battery or Windows Energy Saver, or toggle manually anytime via Spotlight (ps).

5. Win32 #32768 Menu Glass & System Tray Enhancements

Synced Classic Menu Acrylic Glass: Applies frosted Acrylic blur, glass rims, and accent hover pills to standard Win32 #32768 tray and desktop menus (AltSnap, Proton VPN, Windhawk, LocalSend, etc.) while automatically skipping Nilesoft Shell.

Zero Black Side Caps & Reliable Outside-Click Dismissal: Suppresses legacy SPI_SETSELECTIONFADE artifacts while menu blur is active (restored cleanly on unload) and applies the KB135788 foreground fix so Flutter, Electron, and Qt tray menus always dismiss cleanly on desktop clicks.

Unified 4-Corner Hot Corners & System Tray Glass: Assign actions to all four screen corners, customize tray anchor corner, hot-corner auto-hide, padding, offsets, corner roundness, and matching glass styling for the ^ hidden icons overflow popup.

6. Animated Volume, Brightness & Virtual Desktop HUD

6 Hardware-Accelerated Direct2D/DirectWrite Styles: iOS Vertical, iOS Horizontal, Rotary Dial, macOS Pill, macOS Square, and Windows 11 Glass (plus Windows Default and None).

6 GPU Panel Animations: Tactile Slide & Scale, Liquid Pop, Dynamic Island Morph, Elastic Stretch, Glass Unfold, and Smooth Fade (50–200% speed), bespoke radial/arc animations on the Rotary Dial, 3-slot dial background images, 9 screen positions + X/Y offsets, dock scroll / 2-finger swipe volume control, clickable mute, custom feedback sounds, mic-mute / Caps Lock / Virtual Desktop indicators, and surgical native OSD suppression.

7. Window Animations, Alt+Tab Borders, Built-In Icons & Custom Fonts

Window Animations: Hardware-accelerated minimize/restore (Genie, Classic, Scale, Suction, Lamp, Accordion, Tuck, Drop, Taper), maximize/unmaximize (Silk, Spring, Lift), and 25+ window open/close effects (or customizable Random pools) with duration sliders, intensity, and live previews.

Upgraded Alt+Tab & Task View Selection Borders: 7 highlight border styles (Liquid Glass, Aurora, Neon Glow, Focus Pill, Side Rails, Viewfinder, Titanium) tracking keyboard Alt+Tab and 3-finger trackpad swipes.

Built-In Tahoe Start & Frosted Trash Icons: Ships out of the box with a built-in Tahoe Cobalt Glass Start icon and matching Light & Dark Frosted Glass Trash icons (Empty & Full) that swap automatically with your dock theme—zero manual setup required, while still letting custom icon paths or Icon Packs override them.

Dual Light & Dark Icon Packs: Assign separate Light and Dark icon folders (.png, .icns, .ico, .webp) that swap automatically with your dock theme, plus custom aliases and automatic optical area scaling so circular or backgroundless icons (like Helium and Zen Browser) visually match squircle tiles.

Badges, Progress Bars, Hover Glow & Squircle Icons: Red Dot, Numbered Pill, and Accent Dot badges (including Discord/OBS/Teams overlays), macOS/Hybrid progress bars, cursor spotlight glow, shape-matched Icon Hover Halo, continuous icon roundness (0–100), and 4 magnification curves.

Custom Fonts: Import up to 3 private .ttf / .otf fonts assigned independently to Dial, HUD, Dock Labels, Spotlight/AI, Folder Stacks, and the Settings UI.

Shortcuts & Quick Controls

Control

Action

Alt + Space · Ctrl + Shift + Space

Open Spotlight · Open Siri AI

Ctrl + Shift + A

Start Region Snip (AI / OCR / Web Lens / Pin)

Ctrl + 1..5 (in Spotlight)

Switch Apps / Files / Actions / Clipboard / Siri AI

Ctrl / Shift + Click + Drag (in Clipboard)

Multi-select & drag clips out with frosted card stack

Space (in Spotlight Files)

Quick Look inline file preview

Alt + Space → ps

Toggle Power Saving Mode (Glass ↔ Solid)

Drag Folder Stack / Live Widget on Dock

Reorder anywhere on the dock (auto-saved)

Right-Click Dock (padding, dividers, or Recycle Bin)

Open MacShell Settings menu

Right-Click Background Apps Fan

Open app's native tray menu beside the clicked icon

Scroll / 2-Finger Swipe over Dock

Adjust system volume

Click HUD Speaker / Dial Number

Toggle mute

Right-Click HUD

Dismiss overlay immediately

Ctrl + F / Ctrl + Z (in Settings)

Focus search bar / Undo last change

Alt + ← / → · Alt + ↑ / ↓ (in Settings)

Section history · switch sidebar category

Ctrl + Shift + G

Freeze Settings window glass for screenshots

Win + Ctrl + Shift + G

Freeze Dock & Overlay Liquid Glass for screenshots

Win + Ctrl + Shift + K

Emergency stop Liquid Glass back to frosted glass

Spotlight Quick Syntax & Built-In Tools

Query Example

Result

timer 5m tea / timer 1h 30m

Background countdown timer with frosted alert card & ringtone

alarm 7:30 am gym / alarm in 20m

12h, 24h, or relative alarm with repeat sound controls

sw / stopwatch

Interactive live stopwatch with clickable laps & 2-finger swipe

100 usd to inr / 500 aed

Live exchange rate conversion with one-click swap (⇄)

(45 * 18) / 3 / 180 cm to ft

Instant math evaluation and unit conversion

days until dec 25 / today + 45d

Date arithmetic, countdowns, and birth-date age calculator

#FF9500 / rgb(255,149,0)

Live color swatch preview with click-to-copy hex/RGB

define serendipity

Instant dictionary lookup card inside Spotlight

weather Tokyo

Live Open-Meteo current conditions & forecast card

g windhawk / yt lofi / gh dock

Quick Keys web search (customizable in Spotlight settings)

ps

Toggle Power Saving Mode (Glass/Liquid Glass ↔ Solid)

Clipboard Drag Styles & Supported AI / Voice Engines

Category

Options

Image Stack Styles (6)

Top Cascade, Organic Fan, Corner Peek, Stepped Deck, Mini Grid, Peek Strip

Text Card Styles (5)

Top Cascade, Organic Fan, Corner Peek, Stepped Card, Unified Glass

Count Badge Styles (5)

Frosted Pill, Frosted Circle, Accent Circle, Minimal Circle, Off

Cloud & Web AI (7)

Google Gemini, OpenAI ChatGPT, Anthropic Claude, Groq, Perplexity, DeepSeek, OpenRouter

Local & Custom AI (2)

Ollama (127.0.0.1:11434), Custom OpenAI-Compatible Endpoint (LM Studio, vLLM, llama.cpp)

Voice Dictation & STT (7)

Windows Dictation, Groq Whisper Large v3, Groq Whisper Turbo, Gemini Audio, OpenAI Transcribe, OpenAI Whisper, Custom Whisper Server

Surface Glass & Sync Matrix

Surface

Frosted Blur

Liquid Glass

Global Tint Sync

Custom Image

Dock Plate

Yes

Yes

Yes

Yes (All-in-One or Custom)

System Tray & ^ Overflow

Yes

Yes

Yes

Yes (All-in-One or Custom)

Alt+Tab & Hover Previews

Yes

Yes

Yes

Yes (All-in-One or Custom)

Taskbar Jump Lists

Yes (DWM)

Frosted Only*

Yes

Yes (AppContainer staged)

Classic Win32 #32768 Menus

Yes (Acrylic)

Frosted Only

Yes

—

Volume & Brightness HUD

Yes

Yes

Yes (+ Custom)

Yes (+ 3 Rotary Dial slots)

Dock Folder Stacks & Tray Fan

Yes

Yes (Rim)

Yes (+ Custom)

Yes (All-in-One or Custom)

Spotlight & AI Assistant

Yes

Yes (Rim)

Yes (+ Custom)

Yes (Upper Bar + Lower Panel)

Floating Overlays & Drag Cards

Yes

Yes (Rim)

Yes (+ Custom)

— (Always crisp glass)

*Taskbar Jump Lists render inside Windows' sandboxed ShellExperienceHost.exe AppContainer and use native live DWM frosted blur.

Compatibility & Troubleshooting

Environment

Supported?

Windows 11, version 25H2 or 24H2 (x86-64)

Yes

Windows 11, version 23H2 or older

No

Windows 10

No

Windows Insider preview builds

Not supported

Multiple monitors

Yes — each taskbar becomes its own dock

ExplorerPatcher / StartAllBack / other taskbar mods

Disable them first to avoid conflicts

Auto-Hide: Use MacShell's built-in Auto-Hide rather than Windows' "Automatically hide the taskbar". MacShell manages Windows' setting internally and restores it cleanly when disabled.

High-Res Icons: Requires the October 2024 update (KB5044384) or later.

Liquid Glass in Screenshots: Liquid Glass surfaces exclude themselves from screen capture to prevent recursive refraction. Press Win + Ctrl + Shift + G to freeze glass for screenshots, or Win + Ctrl + Shift + K for an immediate fallback to frosted glass.

Everything File Search: Install Voidtools Everything (1.4 or 1.5a) for instant IPC file search; otherwise Spotlight falls back automatically to its built-in cached local indexer.

Privacy & Security

Local-First Configuration: All settings stay in %LOCALAPPDATA%\MacShell\settings.ini with zero telemetry or analytics.

DPAPI-Encrypted API Key Vault: AI and Whisper API keys are encrypted per-user in %LOCALAPPDATA%\MacShell\siri_keys.dat via Windows CryptProtectData (CRYPTPROTECT_UI_FORBIDDEN), never exported to .ini files, and wiped from memory with SecureZeroMemory on unload.

Hardened Networking & Launching: Outbound WinHTTP requests enforce TLS 1.2 / 1.3 with strict certificate validation and response caps. External URLs validate http:// / https:// before launching.

Safe System DLL Loading: Dynamic Windows DLLs load explicitly via LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32).

For Developers: Modular Source & Build Workflow

Windhawk compiles a single .wh.cpp file, so this repository keeps the ~100,000-line codebase split into numbered chapter files inside src/ and assembled with dock_tool.py:

src/ — Modular C++ chapters. Files tagged with _winupdate isolate Windows-update-sensitive hooks, symbol tables, shell DLL references, and XAML selectors for fast Patch Tuesday maintenance.

src/CHAPTER_INDEX.txt — Full table of contents mapping every chapter and line range.

dock_tool.py — All-in-one builder, Windows-update touchpoint auditor, and compiler error line locator.

# Rebuild the single Windhawk-ready file into dist/macshell.wh.cpp
python dock_tool.py build

# Scan all hooks, referenced Windows DLLs, and _winupdate chapters
python dock_tool.py audit

# Map a Windhawk compiler error line back to its exact src/ chapter and line
python dock_tool.py locate 64210


Icon Assets, Credits & License

Recommended macOS Icon Sources

MacOS-Icons Pack — File Explorer & Recycle Bin icons

macOSicons — Free community .icns and .png app icons

macOS Icon Gallery — macOS App Store icon designs

Credits

Created by LineSpy (LineSpyLabs) as an expanded fork of Zach Vaughn's MacOS Style Dock. Taskbar height, icon dragging, menu placement, auto-hide, thumbnail preview, hybrid dot, Task View, squircle geometry, and Liquid Glass inspirations come from m417z, notdominicc, Asteski, PaintCode, and DreY85 / ALTaleX. Window genie/open/close animations are adapted from Abdullah Masood, Potassiumuncher, MrCrustyToast, and ReDrag. The Tahoe Spotlight & Launchpad workflow and Everything IPC integration are inspired by Thiago Silva's Siri Plus Launchpad.

License

Licensed under the GNU General Public License v3.0 (GPL-3.0).
