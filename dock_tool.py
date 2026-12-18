#!/usr/bin/env python3
"""
All-in-One Windhawk Mod Splitter, Builder, Auditor & Line Locator.
Works by double-clicking (interactive menu) OR via Terminal commands:
  py dock_tool.py split
  py dock_tool.py build
  py dock_tool.py audit
  py dock_tool.py locate 64210
"""

from __future__ import annotations

import hashlib
import json
import re
import sys
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SRC_DIR = ROOT / "src"
DIST_DIR = ROOT / "dist"
META_FILE = SRC_DIR / "project_meta.json"
INDEX_FILE = SRC_DIR / "CHAPTER_INDEX.txt"
MAP_FILE = DIST_DIR / "line_map.json"

MIN_CHAPTER_LINES = 1200
MAX_CHAPTER_LINES = 9000

HOOK_RE = re.compile(
    r"\b(WindhawkUtils::HookSymbols|WindhawkUtils::SetFunctionHook|Wh_SetFunctionHook|SYMBOL_HOOK)\b"
)
XAML_RE = re.compile(
    r"(Windows\.UI\.Xaml|FrameworkElement|VisualTreeHelper|FindName|AutomationId)"
)
DLL_RE = re.compile(r'L?"([A-Za-z0-9_.-]+\.dll)"', re.IGNORECASE)
STR_GET_RE = re.compile(r"\bWh_GetStringSetting\b")
STR_FREE_RE = re.compile(r"\bWh_FreeStringSetting\b")

DECOR_ONLY_RE = re.compile(r"^\s*(?://|/\*|\*)\s*[=\-*#~_]{4,}\s*(?:\*/)?\s*$")
BANNER_INLINE_RE = re.compile(
    r"^\s*(?://|/\*)\s*[=\-*#~]{3,}\s*([A-Za-z0-9][A-Za-z0-9 _&/().,:+-]{2,70}?)\s*[=\-*#~]*\s*(?:\*/)?\s*$"
)
REGION_RE = re.compile(r"^\s*(?:#pragma\s+region|//\s*#?region)\s+(.+)$", re.IGNORECASE)
WH_META_END_RE = re.compile(
    r"^\s*//\s*==/(?:WindhawkMod|WindhawkModReadme|WindhawkModSettings)==\s*$"
)
WH_LIFECYCLE_RE = re.compile(
    r"^\s*(?:BOOL|void|int)\s+(?:WINAPI\s+)?Wh_Mod(?:Init|AfterInit|BeforeUninit|Uninit|SettingsChanged)\s*\([^;]*$"
)


def find_source_mod() -> Path:
    candidates = sorted(p for p in ROOT.glob("*.wh.cpp") if p.is_file())
    if not candidates:
        raise FileNotFoundError(
            f"No .wh.cpp file found in:\n  {ROOT}\n"
            "Copy your .wh.cpp mod file into this folder and try again."
        )
    if len(candidates) > 1:
        candidates.sort(key=lambda p: p.stat().st_mtime, reverse=True)
    return candidates[0]


def slugify(text: str, fallback: str) -> str:
    text = re.sub(r"[^A-Za-z0-9]+", "_", text.strip().lower()).strip("_")
    parts = [p for p in text.split("_") if p][:5]
    slug = "_".join(parts)[:36].strip("_")
    return slug if len(slug) >= 3 else fallback


def compute_safe_cut_lines(lines: list[str]) -> list[bool]:
    """
    Marks lines where brace depth == 0 and outside block comments & raw strings,
    so auto-splitting never slices through the middle of a function or struct.
    """
    safe = [False] * len(lines)
    brace_depth = 0
    in_block_comment = False
    in_raw_string = False
    raw_delim = ""
    raw_start_re = re.compile(r'R"([^\s()\\]{0,16})\(')

    for idx, line in enumerate(lines):
        safe[idx] = (brace_depth == 0 and not in_block_comment and not in_raw_string)

        i = 0
        n = len(line)
        while i < n:
            if in_raw_string:
                end_seq = f'){raw_delim}"'
                pos = line.find(end_seq, i)
                if pos == -1:
                    break
                i = pos + len(end_seq)
                in_raw_string = False
                raw_delim = ""
                continue

            if in_block_comment:
                pos = line.find("*/", i)
                if pos == -1:
                    break
                i = pos + 2
                in_block_comment = False
                continue

            ch = line[i]
            nxt = line[i + 1] if i + 1 < n else ""

            if ch == "/" and nxt == "/":
                break
            if ch == "/" and nxt == "*":
                in_block_comment = True
                i += 2
                continue

            if ch == "R" and nxt == '"':
                prev = line[i - 1] if i > 0 else " "
                if not (prev.isalnum() or prev == "_") or prev in ("L", "u", "U"):
                    m = raw_start_re.match(line, i)
                    if m:
                        in_raw_string = True
                        raw_delim = m.group(1)
                        i = m.end()
                        continue

            if ch in ('"', "'"):
                quote = ch
                i += 1
                while i < n:
                    if line[i] == "\\":
                        i += 2
                        continue
                    if line[i] == quote:
                        i += 1
                        break
                    i += 1
                continue

            if ch == "{":
                brace_depth += 1
            elif ch == "}" and brace_depth > 0:
                brace_depth -= 1
            i += 1

    return safe


def extract_banner_title(lines: list[str], idx: int) -> str | None:
    line = lines[idx]

    m_reg = REGION_RE.match(line)
    if m_reg:
        return m_reg.group(1).strip(" -*=/")

    m_inline = BANNER_INLINE_RE.match(line)
    if m_inline:
        title = m_inline.group(1).strip()
        if any(c.isalpha() for c in title):
            return title

    if DECOR_ONLY_RE.match(line) and idx + 1 < len(lines):
        nxt = lines[idx + 1].strip()
        if nxt.startswith(("//", "*")):
            cleaned = re.sub(r"^(?://|\*)\s*", "", nxt)
            cleaned = re.sub(r"\s*(?:\*/)?$", "", cleaned).strip(" =-*#~")
            if 3 <= len(cleaned) <= 75 and any(c.isalpha() for c in cleaned):
                return cleaned
    return None


def guess_chunk_topic(chunk_text: str, idx: int) -> str:
    topics = [
        ("taskbar_hooks", r"taskbar\.dll|TrayWnd|TaskbarFrame|HookSymbols"),
        ("glass_blur_engine", r"DwmSetWindowAttribute|Acrylic|Blur|DirectWrite|ID2D1|LiquidGlass"),
        ("spotlight_search", r"Spotlight|SearchBox|QuerySearch"),
        ("clipboard_manager", r"Clipboard|GetClipboardData|CF_UNICODETEXT"),
        ("volume_hud", r"VolumeHud|IAudioEndpointVolume|MasterVolume"),
        ("hover_bar", r"HoverBar|TopBar|MenuBar"),
        ("siri_ai", r"SiriAI|Gemini|OpenAI|WinHttp"),
        ("dock_ui", r"DockWindow|DockIcon|DrawDock|Magnify"),
    ]
    best_name = f"section_{idx:02d}"
    best_hits = 0
    for name, pat in topics:
        hits = len(re.findall(pat, chunk_text, re.IGNORECASE))
        if hits > best_hits:
            best_hits = hits
            best_name = name
    return best_name if best_hits >= 3 else f"section_{idx:02d}"


def auto_plan_chapters(lines: list[str]) -> list[tuple[int, str]]:
    total = len(lines)
    safe = compute_safe_cut_lines(lines)

    # 1. End of Windhawk metadata / readme / settings header
    meta_end = 0
    for i, line in enumerate(lines):
        if WH_META_END_RE.match(line):
            meta_end = i + 1

    # 2. Start of Windhawk lifecycle callbacks (Wh_ModInit, etc.)
    lifecycle_start = None
    for i in range(max(meta_end, total // 2), total):
        if safe[i] and WH_LIFECYCLE_RE.match(lines[i]):
            start = i
            back = i - 1
            while back > meta_end and (i - back) <= 6:
                s = lines[back].strip()
                if s == "" or s.startswith(("//", "/*", "*")):
                    if safe[back]:
                        start = back
                    back -= 1
                else:
                    break
            lifecycle_start = start
            break

    body_start = meta_end if (0 < meta_end < total - 10) else 0
    body_end = lifecycle_start if (lifecycle_start and lifecycle_start > body_start + 50) else total

    # 3. Collect major top-level section banners
    candidates: list[tuple[int, str]] = []
    i = body_start
    while i < body_end:
        if safe[i]:
            title = extract_banner_title(lines, i)
            if title:
                candidates.append((i, title))
                i += 3
                continue
        i += 1

    # 4. Pick well-spaced chapter cut points
    cuts: list[tuple[int, str]] = [(0, "metadata_settings")]
    if body_start > 0:
        first_title = "includes_and_globals"
        if candidates and candidates[0][0] - body_start < 40:
            first_title = candidates[0][1]
            candidates = candidates[1:]
        cuts.append((body_start, first_title))

    last_cut = cuts[-1][0]
    for pos, title in candidates:
        if pos - last_cut >= MIN_CHAPTER_LINES and (body_end - pos) >= 300:
            cuts.append((pos, title))
            last_cut = pos

    # 5. Subdivide any huge section (> MAX_CHAPTER_LINES) at clean depth-0 lines
    expanded: list[tuple[int, str]] = []
    for idx, (start, title) in enumerate(cuts):
        end = cuts[idx + 1][0] if idx + 1 < len(cuts) else body_end
        expanded.append((start, title))

        cur = start
        part = 2
        while (end - cur) > MAX_CHAPTER_LINES:
            target = cur + MAX_CHAPTER_LINES
            best = None
            for probe in range(min(target, end - 300), cur + MIN_CHAPTER_LINES, -1):
                if safe[probe]:
                    s = lines[probe].strip()
                    if s.startswith("//") or s == "":
                        best = probe
                        break
                    if best is None:
                        best = probe
            if best is None or best <= cur + 200:
                break
            expanded.append((best, f"{title}_part{part}"))
            cur = best
            part += 1

    if body_end < total:
        expanded.append((body_end, "mod_lifecycle"))

    return expanded


def is_update_sensitive(text: str) -> tuple[bool, list[str]]:
    reasons: list[str] = []
    if HOOK_RE.search(text):
        reasons.append("Hooks")
    if XAML_RE.search(text):
        reasons.append("XAML")
    dlls = sorted({m.lower() for m in DLL_RE.findall(text)})
    if any(
        d in ("taskbar.dll", "explorerframe.dll", "twinui.pcshell.dll", "uxtheme.dll", "dwmapi.dll")
        for d in dlls
    ):
        reasons.append("ShellDLL")
    return (len(reasons) > 0), reasons


def do_split(force: bool = False) -> None:
    source_file = find_source_mod()
    if SRC_DIR.exists() and any(SRC_DIR.glob("*.hpp")) and not force:
        ans = input(
            f"[!] '{SRC_DIR.name}/' already has chapter files.\n"
            "    Re-splitting will overwrite them from the original .wh.cpp.\n"
            "    Continue? (y/N): "
        ).strip().lower()
        if ans != "y":
            print("Cancelled. Your existing src/ files were not touched.")
            return

    raw_bytes = source_file.read_bytes()
    orig_sha = hashlib.sha256(raw_bytes).hexdigest()
    lines = raw_bytes.decode("utf-8", errors="surrogateescape").splitlines(keepends=True)

    print(f"\nScanning {source_file.name} ({len(lines):,} lines)...")
    planned = auto_plan_chapters(lines)

    SRC_DIR.mkdir(exist_ok=True)
    for old in SRC_DIR.iterdir():
        if old.is_file() and old.suffix in {".hpp", ".h", ".cpp"}:
            old.unlink()

    rebuilt_chunks: list[bytes] = []
    index_lines = [
        f"Source Mod : {source_file.name}",
        f"Total Lines: {len(lines):,}",
        f"Split Time : {datetime.now():%Y-%m-%d %H:%M:%S}",
        "=" * 78,
        "TIP: After a Windows Update breaks something, check _winupdate files first!",
        "=" * 78,
        "",
    ]

    for num, (start, raw_title) in enumerate(planned):
        end = planned[num + 1][0] if num + 1 < len(planned) else len(lines)
        chunk_lines = lines[start:end]
        chunk_text = "".join(chunk_lines)
        chunk_bytes = chunk_text.encode("utf-8", errors="surrogateescape")
        rebuilt_chunks.append(chunk_bytes)

        if num == 0:
            filename = "00_metadata_settings.hpp"
            sensitive, reasons = False, []
        elif raw_title == "mod_lifecycle":
            filename = f"{num:02d}_mod_lifecycle.cpp"
            sensitive, reasons = is_update_sensitive(chunk_text)
        else:
            slug = slugify(raw_title, guess_chunk_topic(chunk_text, num))
            sensitive, reasons = is_update_sensitive(chunk_text)
            suffix = "_winupdate" if sensitive else ""
            filename = f"{num:02d}_{slug}{suffix}.hpp"

        (SRC_DIR / filename).write_bytes(chunk_bytes)
        tag = f" [WIN-UPDATE: {','.join(reasons)}]" if sensitive else ""
        row = f"  {filename:<44} {len(chunk_lines):>6,} lines  (orig {start+1:>6}-{end:<6}){tag}"
        print(row)
        index_lines.append(row)

    if b"".join(rebuilt_chunks) != raw_bytes:
        raise RuntimeError("Byte-for-byte verification FAILED! Original file was not modified.")

    META_FILE.write_text(
        json.dumps(
            {
                "output_filename": source_file.name,
                "original_sha256": orig_sha,
                "split_at": datetime.now().isoformat(timespec="seconds"),
            },
            indent=2,
        ),
        encoding="utf-8",
    )
    INDEX_FILE.write_text("\n".join(index_lines) + "\n", encoding="utf-8")

    print(f"\n[PASS] 100% EXACT BYTE-FOR-BYTE MATCH ({len(planned)} chapters created in src/).")
    print(f"       Original '{source_file.name}' was NOT modified.")
    print(f"       Chapter map saved to src/{INDEX_FILE.name}\n")

    out_path = do_build(quiet_audit=True)
    built_sha = hashlib.sha256(out_path.read_bytes()).hexdigest()
    if built_sha == orig_sha:
        print(f"[PASS] Build verified: dist/{out_path.name} is 100% IDENTICAL to your original mod!")


def get_src_modules() -> list[Path]:
    if not SRC_DIR.exists():
        raise FileNotFoundError("Missing src/ folder. Run option 1 (Auto-Split) first!")
    files = sorted(
        p for p in SRC_DIR.iterdir()
        if p.is_file() and p.suffix in {".hpp", ".h", ".cpp"}
    )
    if not files:
        raise FileNotFoundError("No chapter files found inside src/. Run option 1 first!")
    return files


def do_build(quiet_audit: bool = False) -> Path:
    modules = get_src_modules()
    DIST_DIR.mkdir(exist_ok=True)

    out_name = "macos-dock-enhanced.wh.cpp"
    if META_FILE.exists():
        meta = json.loads(META_FILE.read_text(encoding="utf-8"))
        out_name = meta.get("output_filename", out_name)

    out_path = DIST_DIR / out_name
    chunks: list[bytes] = []
    line_map: list[dict] = []
    current_line = 1

    for idx, mod in enumerate(modules):
        raw = mod.read_bytes()
        if idx < len(modules) - 1 and raw and not raw.endswith(b"\n"):
            raw += b"\n"

        line_count = raw.count(b"\n")
        if raw and not raw.endswith(b"\n"):
            line_count += 1

        chunks.append(raw)
        line_map.append(
            {
                "file": mod.name,
                "start": current_line,
                "end": current_line + line_count - 1,
                "lines": line_count,
            }
        )
        current_line += line_count

    out_path.write_bytes(b"".join(chunks))
    MAP_FILE.write_text(json.dumps(line_map, indent=2), encoding="utf-8")

    total_lines = current_line - 1
    print(
        f"[OK] Built dist/{out_path.name} ({total_lines:,} lines from {len(modules)} chapters) "
        f"@ {datetime.now():%H:%M:%S}"
    )
    if not quiet_audit:
        do_audit()
    return out_path


def do_audit() -> None:
    modules = get_src_modules()
    total_hooks = 0
    total_get_str = 0
    total_free_str = 0
    dlls: set[str] = set()
    update_files: list[str] = []

    for mod in modules:
        text = mod.read_text(encoding="utf-8", errors="replace")
        hooks = len(HOOK_RE.findall(text))
        total_hooks += hooks
        total_get_str += len(STR_GET_RE.findall(text))
        total_free_str += len(STR_FREE_RE.findall(text))
        for d in DLL_RE.findall(text):
            dlls.add(d.lower())

        sensitive, reasons = is_update_sensitive(text)
        if sensitive and not mod.name.startswith("00_"):
            update_files.append(f"  - src/{mod.name}  ({', '.join(reasons)}, {hooks} hook calls)")

    print("\n=== WINDOWS-UPDATE TOUCHPOINT AUDIT ===")
    print(f"Total Hook Calls      : {total_hooks}")
    print(f"String Settings       : {total_get_str} Wh_GetStringSetting / {total_free_str} Wh_FreeStringSetting")
    print(f"Referenced DLLs ({len(dlls):>2})  : {', '.join(sorted(dlls)) or 'None'}")
    print(f"\nChapters to check first if a Windows Update breaks the mod ({len(update_files)}):")
    for line in update_files:
        print(line)
    if not update_files:
        print("  (None detected)")


def do_locate(target_line: int) -> None:
    if not MAP_FILE.exists():
        raise FileNotFoundError("Missing dist/line_map.json. Run Build first!")
    entries = json.loads(MAP_FILE.read_text(encoding="utf-8"))
    for e in entries:
        if e["start"] <= target_line <= e["end"]:
            local = target_line - e["start"] + 1
            print(f"\nWindhawk Line {target_line}  --->  src/{e['file']}  (Line {local})")
            return
    print(f"\n[WARN] Line {target_line} is outside the file range.")


def interactive_menu() -> None:
    while True:
        print("\n==========================================")
        print("   WINDHAWK MOD MANAGER (All-in-One)")
        print("==========================================")
        print("  1. Auto-Split .wh.cpp into src/ chapters")
        print("  2. Build src/ chapters into dist/ (for Windhawk)")
        print("  3. Run Windows-Update Audit")
        print("  4. Locate a Windhawk Compiler Error Line")
        print("  5. Exit")
        choice = input("\nChoose a number (1-5): ").strip()

        try:
            if choice == "1":
                do_split()
            elif choice == "2":
                do_build()
            elif choice == "3":
                do_audit()
            elif choice == "4":
                num_str = input("Enter the line number from Windhawk error: ").strip()
                do_locate(int(num_str))
            elif choice == "5":
                break
            else:
                print("Please type 1, 2, 3, 4, or 5.")
        except Exception as exc:
            print(f"\n[ERROR] {exc}")


def main() -> None:
    args = sys.argv[1:]
    if not args:
        interactive_menu()
        return

    cmd = args[0].lower()
    try:
        if cmd == "split":
            do_split(force=("--force" in args))
        elif cmd == "build":
            do_build()
        elif cmd == "audit":
            do_audit()
        elif cmd == "locate" and len(args) >= 2:
            do_locate(int(args[1]))
        else:
            print("Usage: py dock_tool.py [split | build | audit | locate <line>]")
    except Exception as exc:
        sys.exit(f"[ERROR] {exc}")


if __name__ == "__main__":
    main()