# RuSwitcher for Windows — Changelog & History

RuSwitcher is an open-source, lightweight, keyboard layout switcher and auto-correction utility created by **Rashid Sayfutdinov ([rashn](https://github.com/rashn))**.
- Official Website: [ruswitcher.app](https://ruswitcher.app)
- Upstream Repository: [github.com/rashn/RuSwitcher](https://github.com/rashn/RuSwitcher)
- Fork Repository: [github.com/iLuckyStar/RuSwitcher](https://github.com/iLuckyStar/RuSwitcher)

---

## [1.2.2] — 2026-12-29

### Early-Boot Resilience (#66), Per-App Default Layout Rules & Update Checker (Native x64 C++20)
- **Early-boot `ISpellChecker` & blind-dictionary resilience (`dict.cpp`, upstream `#66`):** Replaced permanent `g_factory_attempted` failure caching with a 15 s retry cooldown for both `SpellCheckerFactory` and unreliable `CheckerEntry` instances. In `Dict::is_blind_dictionary()`, re-probes the target dictionary once `en-US` answers so waking spellcheck services cannot poison `g_blind_cache` with `blind=true`.
- **Per-app default layout rules (`settings.h`, `settings.cpp`, `engine.cpp`, `tray.cpp`):** Added `AppLayoutRule` (`None`/`First`/`Second`) persisted in `HKCU\Software\RuSwitcher\AppDefaultLayouts` (`proc.exe=1|2`). Explicit per-app rules override transient `PerAppLayout` history on foreground switch and are configurable directly from the tray menu (`Раскладка по умолчанию для <app.exe>`).
- **Lightweight WinHTTP update checker (`updater.h`, `updater.cpp`, `main.cpp`, `tray.cpp`, `CMakeLists.txt`):** Fetches `windows/version.json` over HTTPS via WinHTTP (5 s timeout, 64 KB cap, zero external deps) 10 s after launch and daily; adds tray toggle `Автоматически проверять обновления` and manual trigger `Проверить обновления сейчас...`, opening validated `https://github.com/iLuckyStar/RuSwitcher/` release URLs on user consent.
- **Unit tests (`tests/test_main.cpp`):** Added `test_updater_and_app_rules()` covering `compare_semver()`, `parse_version_manifest()`, and `Settings::app_default_layout()` round-trip persistence.

---

## [1.2.1] — 2026-12-23

### Double-Ctrl Hotfix (Native x64 C++20)
- **Fixed `WH_KEYBOARD_LL` vs `GetAsyncKeyState` race (`engine.cpp`):** `keyboard_proc` published the 2nd `Ctrl` `WM_KEYUP` before `CallNextHookEx` returned, causing `physical_modifiers_down()` inside `convert_or_undo()`, `convert_line()`, and `change_case()` to silently abort double-Ctrl actions. Replaced with `wait_physical_modifiers_up(60)` polling every 2 ms.
- **Removed duplicate `convert_selection()` call (`engine.cpp`):** Tracked `selection_checked` in `convert_or_undo()` so empty-buffer invocations probe selection at most once.
- **Enabled `switch_layout()` Stage 3 fallback for all non-protected windows (`engine.cpp`):** Removed the terminal-only gate so configured OS layout toggle chords (`HKCU\Keyboard Layout\Toggle`) also rescue stubborn WinUI/UWP/Electron/Chromium windows after `wait_physical_modifiers_up(40)`.
- **UX & diagnostics (`engine.cpp`, `main.cpp`, `tray.cpp`):** Widened `kDoubleTapWindowMs` from `380` to `450` ms, added immediate `g_tray->update_indicator()` refresh on `kTriggerMessage`, added diagnostic logging for double-tap dispatch and `switch_layout_direct()`, and extended `EngineStateTests` to verify the 2nd quick `VK_LCONTROL` tap arms `kTriggerMessage`.

---

## [1.2.0] — 2026-12-23

### Upstream 3.6.0 / 3.6.1c / 3.6.1d Parity Release (Native x64 C++20)
*Ported Windows-applicable improvements directly from upstream `rashn/RuSwitcher` (`v3.6.0` `16cd3de`/`87fe46f`, `v3.6.1c` `3a48eda`, `v3.6.1d` `a04ae0b`) without merging legacy `.NET` commit `5336535`.*

#### Added & Improved
- **Hyphenated Words Auto-Conversion (`3.6.1c`, `#64`, `text_fixes.cpp`):**
  - Converts hyphenated compounds where hyphen positions match across layouts: `xnj-nj` → `что-то`, `gj-heccrb` → `по-русски`, `bp-pf` → `из-за`, ``dc`-nfrb`` → `всё-таки`, `rnj-yb,elm` → `кто-нибудь`, `dj-gthds[` → `во-первых`, `dj-dnjhs[` → `во-вторых`.
  - Preserves standalone 2-letter collision vetoes (`vs`, `dj`, `kb`, `jr`, `bp`, `ye`, `ds`, `jq`, `im`) via `is_ambiguous_en_collision()` without blocking valid hyphenated compounds.
  - Guards `ISpellChecker` whole-string check with `any_src_part_3plus` so Windows `en-US` spellchecker doesn't falsely accept all-2-letter strings like `bp-pf`, while keeping per-part vetoes for `to-do`, `in-out`, `hey-ey`, `bu-but`, `well-known`, `д-е-н-ь-г-и`, `шу-шу-шу`, `-v`, `--help`, and `a--b`.
- **Generalized Blind-Dictionary Detection (`3.6.0`, `#42`, `dict.h`, `dict.cpp`, `text_fixes.cpp`, `tray.cpp`):**
  - Probes target language packs with gibberish keystroke sequences (`zxjvzkxj` / `xxxxxxx`) and blocks auto-conversion / smart selection flips into packs that accept gibberish (Hebrew, Greek, Polish, Czech, Hungarian, Romanian).
  - Adds dead-spellchecker guard (`en-US` probe without caching on failure), caches unlisted languages as `false` (`87fe46f`), and adds tray labels/codes for `ΕΛ`, `PL`, `CS`, `HU`, `RO`.
- **Hook Recovery After Sleep/Wake & Session Unlock (`3.6.1d`, `a04ae0b`, `engine.h`, `engine.cpp`, `main.cpp`):**
  - Subscribes to `WM_POWERBROADCAST` (`PBT_APMRESUMEAUTOMATIC` / `PBT_APMRESUMESUSPEND`) and `WM_WTSSESSION_CHANGE` (`WTS_SESSION_UNLOCK`) via `wtsapi32`.
  - After a 1500 ms settle delay and ≥500 ms typing idle, cleanly unhitches and reinstalls keyboard/mouse/foreground hooks, resets held-key buffers, resyncs `CapsLock`, and refreshes the tray indicator.
- **Build & Test Hygiene (`CMakeLists.txt`, `tests/test_main.cpp`):**
  - Linked `src/diagnostics.cpp` into `RuSwitcherInstantTests` and `RuSwitcherInstantHoldoutEval`; bumped version to `1.2.0` (`1.2.0.0`); added unit tests for `#64` (7 convert + 8 reject cases) and `#42` (`is_blind_dictionary`).

---

## [1.1.0] — 2026-12-10

### Deep Reliability, Zero-False-Positive & App-Compatibility Upgrade (Native x64 C++20)
*Comprehensive post-audit release incorporating battle-tested mechanisms from upstream RuSwitcher **3.5.1 + PR #52** (`#44`, `#47`, `#59`, `#61`) and **AURA Switcher v0.11.7** (`handsOff`, IDE whole-line copy guard, `xterm.js` detection, 4× HiDPI tray rendering).*

#### Eliminated False Positives & Detection Bugs
- **Fixed One-Way Prefix Exception Matching (`settings.cpp`, `engine.cpp`, `instant_switch.cpp`):**
  - Eliminated symmetric `std::min` prefix bug where short words in `NeverConvert` or developer lists (e.g. `го`, `ок`, `qt`, `dto`) blocked longer words (`голова`, `около`, `вещество`). Prefix protection now strictly checks `term.size() >= typed_prefix.size()`, protecting 3-letter tokens (`dto`, `вуз`) while allowing 4th-letter mistypes (`dtot` → `веще`, `вузф` → `depa`) to convert immediately.
- **Prevented Instant-Conversion Stubs from Poisoning Session Learning (`engine.cpp`):**
  - Undoing or recording a 3–6 letter mid-word instant conversion no longer inserts incomplete word stubs (`ghb`) into `session_exceptions` or `last_auto_word_orig`; instead, it cleanly suppresses auto-conversion until the end of the current word.
- **Live 200k+ Windows `ISpellChecker` Source-Word Veto on Instant Candidates (`engine.cpp`):**
  - Positive candidates from the pure-memory `InstantSwitch` detector (~0.5% of keystrokes) are now cross-checked against the system `ISpellChecker` (`~40 µs`), preventing real words absent from the 80k movie-subtitle corpus (e.g. `вуз`, `сми`, `ндс`, `гост`) from ever flipping layouts mid-word.
- **Cyrillic Consonant-Cluster Gibberish Filter & Strict Trailing Cut Walk (`dict.cpp`, `text_fixes.cpp`):**
  - Rejected unnatural 6+ consecutive Cyrillic consonant clusters (e.g. `brachii` → `икфсршш`) while preserving legitimate `-ств-` words (`агентство`).
  - Removed `FreqDict` subtitle truncation fragments from trailing-punctuation disambiguation (`resolveTrailing`, upstream 3.5.1 parity).
- **Expanded Domain, Developer, Fintech & Slang Vocabulary (`brand_words.h`, `instant_switch.cpp`, `text_fixes.cpp`):**
  - Added 30+ modern tools/brands (`VSCodium`, `KiloCode`, `Antigravity`, `OmniRoute`, `MCPHub`, `cTrader`, `Bybit`, `Tinkoff`, `ClickHouse`, `DuckDB`, `Obsidian`, `Playwright`, `Tailscale`, `WireGuard`, `WezTerm`, `Alacritty`, `WinGet`, etc.) and common technical/Russian abbreviations (`ctrl`, `dto`, `nft`, `cex`, `tldr`, `jsonc`, `jsonl`, `ndjson`, `fcntl`, `hwnd`, `вуз`, `ндс`, `инн`, `огрн`, `снилс`, `гост`, `сми`, `кста`, `крч`, `щас`, `ваще`). **0/420 false positives** on the domain torture suite and **0.000% FP / 96.92% RU & 96.50% EN recall** on the 80k corpus.

#### Fixed Real-World App, Browser, IDE & Editing Edge Cases
- **Mid-Edit `hands_off` Protection (`engine.cpp`):**
  - Navigating into existing text via Arrow keys, `Home`/`End`, `Delete`, mid-word shortcuts, or Backspacing across a space now engages `hands_off_until_boundary` (auto-cleared via UIA if the field was completely emptied, e.g. `Ctrl+A` → `Backspace`). Manual conversion hotkeys remain active while automatic conversion never corrupts mid-word edits.
- **Triple Protection for IDEs & Integrated `xterm.js` Terminals (`input_safety.cpp`, `engine.cpp`):**
  - Pressing Double Ctrl with an empty buffer inside VS Code / VSCodium / Cursor / Antigravity / JetBrains IDEs no longer sends `Ctrl+C` (`SIGINT`) into integrated `xterm-helper-textarea` terminals and no longer copies/corrupts the entire current code line when nothing is selected (`probe_uia_selection_state` + `is_copied_whole_line`).
- **Browser Omnibox / Inline Autocomplete Support (`#47`, `input_safety.cpp`, `engine.cpp`):**
  - Detects highlighted inline autocomplete suggestions and end-of-omnibox carets in Chromium/Firefox browsers (`Chrome`, `Edge`, `Brave`, `Vivaldi`, `Yandex`, `Arc`, `Zen`, `Aside` `#61`) via UIA and dismisses the suggestion with forward `VK_DELETE` before `VK_BACK`, curing left-over leading letters (`пше` → `git`, never `пgit`).
- **Two-Pass `SmartConvert` Selection & Multi-Word Phrase-Tail Fix (`#59`, `PR #52`, `text_fixes.cpp`):**
  - Fixed single-script multi-word selections (`сдщгвадфку сущ` → `cloudflare ceo`, `ghbdtn vs` → `привет мы`) and 1–2 letter functional words (`z yt vjue` → `я не могу`).
  - Upgraded `NeighborWords` retroactive fix (`plan_phrase_tail`) to repair up to 3 preceding short/mistyped tokens (`z yt vj` → `я не мо`, `Привет, dj gfitn` → `Привет, во пашет`) while guarding valid preceding words (`Spain vs ...`).
- **Leading Wrappers, Paired Quotes & Slash Commands (`text_fixes.cpp`):**
  - Supports `(ghbdtn)` → `(привет)`, RU-PC `Shift+2` paired quotes `@ghbdtn@` → `"привет"`, and AI/chat slash commands `.сщьзфсе` → `/compact` while keeping `@mentions` and `#hashtags` untouched.
- **Invisible Clipboard History (`Win+V`, `#44`) & Sequence Race Fix (`clipboard.cpp`):**
  - Tags temporary clipboard writes/restores with `ExcludeClipboardContentFromMonitorProcessing`, `CanIncludeInClipboardHistory=0`, and `CanUploadToCloudClipboard=0`, and reads `GetClipboardSequenceNumber()` strictly after `CloseClipboard()`.
- **True Kernel `CapsLock` Sync, `AltGr` (`0x21D`) Filter & Multi-Tap Buffer Case Cycling (`engine.cpp`).**

#### UX & Diagnostics Polish
- **4× Supersampled Taskbar-DPI Tray Badge (`tray.cpp`):** Crisp anti-aliased `EN` / `РУ` badge rendered at 4× resolution for the taskbar monitor's exact DPI, plus 1-click session-exception reset and diagnostic log viewer.
- **Startup Log Hygiene (`diagnostics.cpp`):** Automatically purges/rotates oversized legacy `native.log` files at startup and records privacy-safe structured telemetry (lengths, apps, and verdicts only — never typed words).

---

## [1.0.1] — 2026-12-10

### Tray Icon & Settings UX Hotfix
- **Fixed Left-Click on Windows 11 Tray Icon (`NOTIFYICON_VERSION_4`):** Handled `NIN_SELECT` and `NIN_KEYSELECT` alongside `WM_CONTEXTMENU` / `WM_RBUTTONUP` / `WM_LBUTTONUP` so both left- and right-clicking the tray icon reliably opens the menu.
- **Hardened High-DPI Dynamic Tray Badge (`create_badge_icon`):** Added `GdiFlush()` before alpha-channel fixup, zero-initialized 1-bpp icon mask, and crisp 32×32 minimum rendering for high-DPI Windows 11 taskbars.
- **Re-Launch Opens Settings Window:** Launching `RuSwitcher.exe` while already running signals the active instance (`kShowSettingsMessage`) to open the Settings dialog directly instead of exiting silently.

---

## [1.0.0] — 2026-12-10

### Major Stability, Accuracy & Feature Release (Native x64 C++20)
*Complete overhaul resolving all critical regressions, eliminating false positives, syncing upstream RuSwitcher **3.5.1 + PR #52**, and incorporating proven Windows engineering patterns from AURA Switcher, Mahou, and dotSwitcher.*

#### Fixed (Core Viability & Windows Compatibility)
- **Universal App Support Restored (Chrome, Telegram, VS Code, Word, Win11 Notepad, Terminals, UWP):**
  - Removed the broken `Edit`/`RichEdit`-only wall and permanent `mutation_unresolved()` engine deadlock.
  - Restored selection conversion, Punto Switcher phrase/line conversion, change-case, `FixTwoCaps`, `FixNumbers`, `Backspace` buffer editing, and `Undo` across **all** Windows applications.
- **Keystroke Buffering During Replacement (`holdKeys` / `releaseKeys` + High-Res Timer):**
  - Physical keystrokes pressed during the 15–45 ms replacement window are safely queued in the `TIME_CRITICAL` hook thread (with a 450 ms safety fuse) and replayed in exact order, eliminating garbled fast typing.
  - Added `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` pacing for Windows 11 Notepad (WinUI + TSF) so `VK_PACKET` bursts never turn into spaces or reorder behind Backspaces.
- **Multi-Stage Universal Layout Switching (`switch_layout`):**
  - Resolves UWP `ApplicationFrameHost` → `CoreWindow` focus threads and falls back cleanly when `GUITHREADINFO::hwndFocus` is null (Windows Terminal, ConHost, Electron).
  - Escalates cleanly: `PostMessageW(WM_INPUTLANGCHANGEREQUEST)` → `AttachThreadInput + ActivateKeyboardLayout` → Windows configured layout toggle chord (`HKCU\Keyboard Layout\Toggle\Hotkey`) for stubborn console windows.
- **Non-Blocking Fail-Open UIA Protection (`input_safety.cpp`):**
  - Password managers (`1Password`, `Bitwarden`, `KeePass`, `KeePassXC`, `Enpass`, `Dashlane`, `LastPass`, `NordPass`) and `ES_PASSWORD` controls remain strictly blocked synchronously with zero latency.
  - Async UIA `IsPassword` worker no longer falsely blocks normal apps on timeout or cross-process focus.
  - Auto-convert & instant-convert are cleanly disabled by default in terminals, code editors (opt-in toggle added), remote desktop sessions, and fullscreen games, while manual triggers & layout switching work everywhere.
- **Clipboard Snapshot & Restore Fixed (`clipboard.cpp`):**
  - Skips non-memory GDI formats (`CF_BITMAP`, `CF_ENHMETAFILE`) instead of aborting snapshot capture, preserving `CF_DIB`/`CF_DIBV5` images, `CF_HDROP` files, HTML/RTF, and Unicode text.
  - Removed bogus `GetClipboardOwner() == target.thread` restriction that broke Chromium, Electron, and Office selection copy.
  - Enforced strict terminal `Ctrl+C` (`SIGINT`) guard.
- **Double-Tap Hold-Time Guard & Word-End Enter/Tab Hold-and-Replay:**
  - Holding Ctrl/Shift/Alt longer than 350 ms no longer registers as a tap (upstream `bf0f63f`).
  - `Enter` / `Tab` word-end auto-conversion uses safe hold-and-replay so chat apps and forms receive the corrected word before submission.

#### Upgraded (Accuracy & Zero-Annoyance Detection — Upstream 3.5.1 + PR #52)
- **Embedded Offline 80k Frequency Dictionaries (`freq_dict.cpp`):**
  - Compact front-coded 30,000 EN + 50,000 RU word packs + exact start-anchored trigram bitsets (~330 KB, total `RuSwitcher.exe` ~677 KB, 100% offline).
- **Fixed Windows `ISpellChecker` False-Positive Quirks (`dict.cpp`):**
  - Enforced script verification (`matches_tag_script`) and gibberish self-test before trusting Windows `ISpellChecker` (blocking `ru-RU` from accepting Latin tokens like `ssh`/`git`/`f[[f[f` and `en-US` from splitting `k.lb`/`dc\``).
  - Added proper noun support (`Яндекс`, `Авито`, `Москва`) and automatic offline fallback to `FreqDict`.
- **Full Upstream 3.5.1 Auto-Convert Pipeline (`text_fixes.cpp`):**
  - `is_word_shape` (#54: blocks `аххаха` → `f[[f[f`), trailing punctuation & ambiguity walk (#15/#35: converts `k.lb` → `люди`, `dc\`` → `всё`, `pyf.` → `знаю`, `ghbdtn,` → `привет,`, skips ambiguous `levf.`), Russian-PC punctuation habits (#41: `ntcn/` → `тест.`, `ntcn?` → `тест,`, `ntcn^` → `тест:`), two-caps judged by layout image (#49: `NT,z` → `Тебя`, keeps `GHz`), apostrophe/hyphen (#51: `вщтэе` → `don't`, `xnj-nj` → `что-то`), collision-closed `ShortWords`, smart selection conversion, and built-in dev/slang vetoes.
- **Exact Instant Conversion v2 (Upstream PR #52 Architecture):**
  - Replaced Bloom filters with exact sorted `FreqDict::has_prefix()` + trigram consensus.
  - Supports Russian punctuation-key letters (`х/ъ/ж/э/б/ю/ё`) while blocking prose abbreviations (`e.g`, `i.e`, `a,b`, `don't`), acronyms, camelCase, repeats/laughter, and developer prefixes.
  - **Verified Benchmarks:** **0.000% false switches** on all 80,000 corpus words (0.04–0.07% on held-out unseen test partition), **96.53% EN** and **96.80% RU** mistyped recall at ~3.25 letters, with phrase-tail retroactive fix (`dj gfitn` → `во пашет`) and full `Undo` support.

#### Added (UX, Control & Polish)
- **Live DPI-Aware Tray Layout Badge (`EN` / `РУ`)** with dynamic tooltip and optional toggle.
- **1-Click Contextual Exclusions in Tray Menu:** *"Не авто-конвертировать в `<app.exe>`"* and *"Добавить «`<word>`» в исключения"*.
- **Undo Session Auto-Learning:** Undoing an auto-conversion immediately suppresses re-conversion of that word for the session.
- **User Exceptions UI & Persistence:** Full `NeverConvert` and `ExcludedApps` (`REG_MULTI_SZ`) editing in Settings Dialog plus hotkey conflict detection.
- **Opt-In Rotating UTF-8 Diagnostic Log** (512 KB cap, off by default in Release).
- **Removed Legacy `.NET` Source Tree:** Purged obsolete `windows/src/RuSwitcher.Win` and `windows/tests/RuSwitcher.Win.Tests`.

---

## [0.10.0-beta.3] — 2026-10-07

### 🖥️ Console & Terminal Compatibility Fix (PowerShell, CMD, Windows Terminal)
*Dedicated update restoring seamless keyboard layout switching and text conversion in all Windows consoles and terminals.*

#### Fixed & Improved
- **🔀 Reliable Layout Switching in Console Windows (`conhost.exe` / `cmd.exe` / `powershell.exe`):**
  - Resolved classic Win32 console subsystem limitation where `conhost.exe` silently ignores foreign unattached `PostMessageW(..., WM_INPUTLANGCHANGEREQUEST)` messages.
  - Implemented dynamic, non-blocking `AttachThreadInput` scope around `ActivateKeyboardLayout(..., KLF_SETFORPROCESS)` and `WM_INPUTLANGCHANGEREQUEST(1, target_layout)` with immediate detachment.
  - Layout switching in PowerShell, CMD, Windows Terminal, and MSYS/Git Bash now occurs instantaneously without dropped events or UI freezes.
- **🛡️ Decoupled Process Safety Architecture (Factory-First with macOS Parity):**
  - Separated `is_protected_foreground()` (strictly for password fields and password managers: `1password.exe`, `bitwarden.exe`, `keepass.exe`, `keepassxc.exe`) from `is_auto_convert_denied()` (terminals and code editors).
  - Terminals (`windowsterminal.exe`, `cmd.exe`, `powershell.exe`, `pwsh.exe`, `conhost.exe`, `bash.exe`, `wsl.exe`, etc.) and code editors (`code.exe`, `devenv.exe`, `idea64.exe`, etc.) are now safely protected against *accidental automatic conversion* on Space/Enter/Tab, preventing command/code mangling.
  - Manual triggers (`convert_or_undo`, Double Ctrl, Shift+Pause, Pause/Break, CapsLock) and layout switching are now fully operational in terminals.
- **🛡️ Prompt Protection in Terminal Line & Case Conversion:**
  - Prevented sending unsupported GUI selection sequences (`Home` $\to$ `Shift+End`, `Ctrl+Shift+Left`) to console windows which previously caused cursor drift or stray escape characters.
  - Line conversion in console windows gracefully operates on typed buffer keystrokes (`VK_BACK` + Unicode typing) or performs direct layout switching.
- **🔄 Upstream Synchronization:**
  - Pulled and reconciled upstream daily snapshots (`4f16414`, `d66db17`).

## [0.10.0-beta.2] — 2026-10-05

### 🚀 macOS 3.5.0b Feature Parity & Windows Stability Update
*Fork maintained by [iLuckyStar](https://github.com/iLuckyStar) bringing the latest algorithmic breakthroughs from macOS v3.5.0b to Windows.*

#### Added & Improved
- **🔤 Cyrillic Punctuation Keys Auto-Conversion (macOS parity issue #22):**
  - Resolved regression where Russian words containing letters situated on punctuation keys (`х` on `[`, `ъ` on `]`, `ж` on `;`, `э` on `'`, `б` on `,`, `ю` on `.`, `ё` on `` ` ``) failed auto-conversion (e.g. `[jhjij` $\to$ `хорошо`, `rf;tncz` $\to$ `кажется`).
  - Generalized heuristic: allows auto-conversion whenever either the typed text or the converted target consists entirely of valid letters.
- **💾 Per-App Keyboard Layout Memory (Запоминание раскладки для каждого приложения):**
  - Full parity with macOS `PerAppLayoutManager.swift` and Windows `AppLayoutTracker`.
  - Remembers the active keyboard layout for each process and restores it automatically upon regaining focus.
  - Safely ignores remote desktop sessions (`mstsc.exe`, `anydesk.exe`, `teamviewer.exe`) so the remote session controls layout natively.
  - Fully configurable via Settings Dialog and Tray context menu.
- **🛡️ Process Safety Policy & Cached UI Automation (Безопасность процессов):**
  - Hardened foreground safety checks to protect terminals (`cmd.exe`, `powershell.exe`, `pwsh.exe`, `windowsterminal.exe`, `bash.exe`, `wsl.exe`, `alacritty.exe`, `wezterm-gui.exe`, `kitty.exe`, `putty.exe`) and password managers (`1password.exe`, `bitwarden.exe`, `keepass.exe`, `keepassxc.exe`).
  - Cached `IUIAutomation` COM singleton for zero-overhead password field detection.
- **⚡ Modal Settings Dialog Isolation Fix:**
  - Removed `PostQuitMessage(0)` from child `SettingsDialog` window destruction, ensuring closing settings never inadvertently terminates the application thread.
- **🎯 Empty Line Cursor Drift Fix:**
  - Fixed cursor jump on line conversion (`convert_line`) when invoked on an empty line: only drops selection with `VK_RIGHT` if text was actually selected.
- **🛡️ Bulletproof Clipboard Protection (Защита буфера обмена):**
  - Complete isolation and preservation of the user's clipboard during text conversion and case cycling.
  - Replaced unreliable OLE `IDataObject` / `OleFlushClipboard` with an exact Win32 multi-format snapshot (`EnumClipboardFormats`, `GlobalAlloc`, `GlobalLock`, `SetClipboardData`).
  - Prior copied data (plain text, formatted HTML/RTF, DIB bitmaps, files `CF_HDROP`) is 100% guaranteed to be preserved and restored.
- **⚡ Zero-Latency Layout Switching & Microfreeze Elimination:**
  - Eliminated inter-process thread queue synchronization (`AttachThreadInput`), switching layouts instantly ($<0.2$ ms) via asynchronous `PostMessageW(..., WM_INPUTLANGCHANGEREQUEST)`.
  - Replaced slow multi-keystroke synthetic typing (`replace_text`, 150+ `SendInput` events per line) with atomic `paste_text` (`Ctrl+V`) for instant line and selection conversions.
  - Reduced clipboard selection detection timeout from 410 ms down to an adaptive $\le 45$ ms.
  - Batched line selection (`Home` $\to$ `Shift+End`) into a single atomic `SendInput` packet.
- **🔤 Full Unicode Cyrillic Case Cycling (Смена регистра кириллицы):**
  - Migrated casing logic from default "C" CRT `<cwctype>` to native Win32 Unicode APIs (`IsCharAlphaW`, `CharUpperBuffW`, `CharLowerBuffW`).
  - Perfectly handles mixed Latin and Cyrillic text (e.g. `llllllllдддд` $\to$ `LLLLLLLLДДДД`).
- **Word-End Pipeline (Space, Enter, Tab):**
  - Auto-conversion and text fixes now trigger on `Enter` and `Tab` in addition to `Space`.
- **Text Fixes (Auto-correction of common typos):**
  - **Two initial capitals:** automatically corrects words like `ПРивет` $\to$ `Привет` or `TWo` $\to$ `Two` while preserving valid acronyms like `IDs`, `PCs`, `CDs`.
  - **Number separator correction:** automatically fixes misplaced dot/comma between digits caused by typing in the wrong layout (e.g. `1ю8` $\to$ `1.8`, `5б2` $\to$ `5,2`).
- **Brand & IT Term Recognition (Issue #34):**
  - Built-in curated dictionary of 154 tech, AI, and developer brand names (`chatgpt`, `docker`, `github`, `kubernetes`, `vscode`, `gemini`, `claude`, etc.).
  - Words typed in Russian layout (e.g. `срфепзе`, `вщслук`, `пуьштш`) now reliably auto-convert to English brands even if the Windows system spellchecker does not have them.
- **Change-Case Hotkey (Issue #29, macOS 3.3.0 parity):**
  - Cycles case: `lower` $\to$ `UPPER` $\to$ `Title Case` $\to$ `lower` for the last typed word or active text selection.
  - Dedicated configurable hotkey support in Settings.
- **UI & Settings:**
  - Added checkboxes for Two-Caps correction, Number punctuation correction, and Enter/Tab word-end pipeline.
  - Added Change-Case hotkey configuration in Settings.
  - Full localization in Russian and English.
- **Ultra-Lightweight Native x64 C++ Engine (`windows/native`, ~247 KB):**
  - Full unification of macOS 3.5.0b algorithmic capabilities and Windows usability:
    - **Full Hotkey & Trigger Configuration:**
      - Conversion trigger: Double-tap Ctrl, Double-tap Shift, Double-tap Alt, Caps Lock, or Pause/Break.
      - Instant layout switch hotkey: Caps Lock, Double Shift, Double Ctrl, Double Alt, Pause/Break, or Off.
      - **Caps Lock Interception:** Punto/Mac-style single-tap CapsLock switching without toggling upper case mode!
      - **Fallback Layout Switching:** Pressing trigger with empty buffer switches layout directly instead of doing nothing.
      - **Previous Word Memory:** Pressing trigger after Space still converts the typed word and deletes trailing spaces (macOS `prevWordKeys` parity).
      - **Robust Layout Switching (x64):** Multi-target dispatch (`AttachThreadInput` + `ActivateKeyboardLayout` + `WM_INPUTLANGCHANGEREQUEST` to focused control).
    - **Native x64 Settings Window (Win32 GUI `SettingsDialog`):** Full graphical settings dialog with comboboxes, checkboxes, and layout selectors.
    - **Rich System Tray Presence:** Active layout indicator (`⌨ Раскладка: Русский / English`), trigger and switch submenus.
    - Zero-allocation binary search lookup for all 154 brand words (`brand_words.h`).
    - Two-caps correction and number punctuation fix (`text_fixes.cpp`).
    - Case cycling (`next_case`: lower $\to$ UPPER $\to$ Title Case).
    - Asynchronous Word-End pipeline triggered on Space, Enter, and Tab.
    - Defensive integration with Windows Spell Checking API (`ISpellCheckerFactory` in `dict.cpp`).
    - Native pure-logic test suite (`RuSwitcherNativeTests.exe`).
    - Binary size: only **247 KB** (139 KB zipped), statically compiled for x64 with `/MT` and `/O1 /Os /GL /LTCG` — zero runtime dependencies!
- **⌨️ Punto Switcher Phrase & Continuous Line Conversion (Буферизация фразы/строки):**
  - Integrated canonical continuous keystroke buffer (`KeystrokeBuffer`) tracking multi-word typing (`ghbdtn vbh rfr ltkf`).
  - Hotkey conversion targets the exact typed phrase (`BufferedLine`) without destructive `Home` $\to$ `Shift+End` selection or wiping console history.
  - Dynamic backward word reconstruction on Backspace (`rebuild_current_word`).
  - 3-scope conversion: Word (`Word`), Phrase (`Phrase`), and System Line (`SystemLine`), configurable in Settings and Tray.
  - Added `Shift + Pause/Break` hotkey for instant phrase conversion.
- **Complete Retirement of .NET Builds & Migration to Pure Native x64:**
  - Fully decommissioned and removed legacy .NET 8/9/10 assemblies and standalone packages (~160+ MB bloat).
  - Windows distribution is now 100% native C++20 (`/MT`, x64), ultra-fast, zero-dependency, and only ~247 KB in size.

---

## [0.10.0-beta.1] — 2026-08-12

### Initial Native & Parity Release by [rashn](https://github.com/rashn)
- **SendInput ABI Fix:** Sized the Win32 `INPUT` union to 40 bytes on x64 (including `MOUSEINPUT`), fixing the critical bug where SendInput was silently rejected by Windows.
- **Native x64 C++ Core (`windows/native`):** Zero-dependency native 64-bit implementation under 2 MB.
- **Capability-Based Routing:** Conversion mechanism routed by field capabilities and state, not process name allowlists.
- **Smart Selection Conversion:** Retains valid words and only flips gibberish using `ISpellChecker`.
- **Whole-Line Conversion (Issue #24):** Convert the entire typed line or selection via Shift+Home.
- **Trailing Punctuation Preservation (Issue #15):** Keeps trailing punctuation literal (`ghbdtn,` $\to$ `привет,`).
- **Input Safety:** Password field detection via UI Automation to prevent leaking or corrupting credentials.
- **Mouse & Focus Invalidation:** Mouse clicks and window focus changes safely reset buffered typing.

---

## [0.9.0] — 2026-08-10

### Initial Windows Port Beta by [rashn](https://github.com/rashn)
- First public beta of RuSwitcher for Windows.
- Historical prototype implemented in C# (.NET 8 WinForms + P/Invoke); fully superseded by native x64 C++20 in 0.10.0.
- Manual trigger (double-tap Ctrl, double-tap Shift, Pause/Break).
- System tray icon with layout indicator and Settings window.
- Basic auto-conversion and exception lists.
- Per-application layout memory.
