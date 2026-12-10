# RuSwitcher Native Windows Engine (C++20, x64 / ARM64)

Official production Windows target built in pure modern C++20 against Win32 system libraries only (`/MT`, zero external runtime dependencies).

## Architecture Overview

| Module | Responsibility |
| :--- | :--- |
| `src/main.cpp` | Single-instance mutex (`Local\RuSwitcher`), COM/OLE init, startup dictionary warmup (`Dict::warm_up`), message loop & indicator timer. |
| `src/engine.h/.cpp` | `TIME_CRITICAL` low-level hook thread (`WH_KEYBOARD_LL`, `WH_MOUSE_LL`, `EVENT_SYSTEM_FOREGROUND`), `holdKeys`/`releaseKeys` input queue with 450 ms safety fuse, double-tap hold-time guard (`<= 350 ms`), multi-stage `switch_layout()` (Win32 / UWP / PowerShell / CMD / Windows Terminal), universal text replacement with Win11 Notepad TSF pacing, Word/Phrase/SystemLine conversion, Undo + session auto-learning. |
| `src/input_safety.h/.cpp` | Synchronous zero-latency protection for password managers and `ES_PASSWORD`, non-blocking async UIA `IsPassword` worker (fails open on unavailable/cross-process UIA so normal apps never lock up), UWP `ApplicationFrameHost` → `CoreWindow` resolution, fullscreen game detection, terminal/IDE/RDP policies, high-resolution waitable timer (`sleep_precise_ms`). |
| `src/clipboard.h/.cpp` | Multi-format Win32 clipboard snapshot & delayed restore (`CF_UNICODETEXT`, `CF_DIB`/`CF_DIBV5`, `CF_HDROP`, HTML/RTF), gracefully skipping non-memory GDI handle formats (`CF_BITMAP`, `CF_ENHMETAFILE`), with terminal `Ctrl+C` (`SIGINT`) safety guard. |
| `src/freq_dict.h/.cpp` | Compact front-coded offline 30k EN + 50k RU frequency dictionaries (`freq_packs_data.h`, ~330 KB) and start-anchored trigram bitsets (~7.3 KB) with $O(\log N)$ binary search `contains()` and `has_prefix()`. |
| `src/dict.h/.cpp` | Script-guarded Windows Spell Checking COM API (`ISpellCheckerFactory`) with gibberish self-test (`dictionary_works`), proper-noun lookup (`Яндекс`, `Авито`), brand targets (`brand_words.h`), and automatic offline fallback to `FreqDict`. |
| `src/text_fixes.h/.cpp` | Full upstream RuSwitcher 3.5.1 parity: `is_word_shape` (#54), trailing punctuation & ambiguity walk (#15/#35/#41), collision-closed `ShortWords`, two-caps judged by layout image (#49), apostrophe/hyphen (#51), number punctuation (`1ю8` → `1.8`), Unicode `next_case`, bidirectional & smart selection conversion. |
| `src/instant_switch.h/.cpp` | Upstream PR #52 dual-model instant classifier built on exact `FreqDict::has_prefix()` + `FreqDict::grams_allow()` (zero Bloom false positives), supporting Russian letters on punctuation keys (`х/ъ/ж/э/б/ю/ё`), with vetoes for acronyms, camelCase, repeats/laughter, and developer prefixes. |
| `src/settings.h/.cpp` & `src/settings_dialog.cpp` | Registry persistence (`HKCU\Software\RuSwitcher`), `NeverConvert` / `ExcludedApps` (`REG_MULTI_SZ`), hotkey conflict checking, pure Win32 GUI dialog. |
| `src/tray.h/.cpp` | Dynamic DPI-aware `EN` / `РУ` tray badge icon, contextual 1-click app/word exclusion menu actions, full quick-toggle menu. |

## Build & Verification

```powershell
cmake -S windows/native -B windows/native/build -A x64
cmake --build windows/native/build --config Release
ctest --test-dir windows/native/build -C Release --output-on-failure --no-tests=error
python windows/native/tools/generate_instant_tables.py --check
python windows/native/tools/evaluate_instant.py --executable windows/native/build/Release/RuSwitcherInstantHoldoutEval.exe --partition both --check
python windows/native/tools/evaluate_instant.py --executable windows/native/build/Release/RuSwitcherInstantTests.exe --partition all --check
pwsh -NoProfile -ExecutionPolicy Bypass -File scripts/check_windows_binary_size.ps1 windows/native/build/Release/RuSwitcher.exe -MaximumMiB 5
```

## Corpus License

Offline frequency dictionaries are derived from [FrequencyWords](https://github.com/hermitdave/FrequencyWords) (CC BY-SA 4.0); attribution is included in `src/instant_tables.LICENSE` and distributed alongside release builds. Source code is MIT-licensed.
