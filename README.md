# RuSwitcher for Windows v1.0.0 (Native x64 / ARM64)

<p align="center">
  <img src="windows/native/assets/RuSwitcher.ico" width="128" alt="RuSwitcher Windows Icon">
</p>

<p align="center">
  <b>Быстрый, точный и полностью автономный переключатель раскладки клавиатуры для Windows 10 / 11</b><br>
  Современная открытая альтернатива Punto Switcher и Caramba Switcher — чистый C++20 Win32, без .NET, без рекламы и без телеметрии.
</p>

<p align="center">
  <a href="https://github.com/iLuckyStar/RuSwitcher/releases/latest"><img src="https://img.shields.io/github/v/release/iLuckyStar/RuSwitcher?style=flat-square&label=Windows%20Release" alt="Windows Release"></a>
  <img src="https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20(x64%20%7C%20ARM64)-0078D6?style=flat-square&logo=windows" alt="Windows 10 / 11">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20%20(Native)-00599C?style=flat-square&logo=c%2B%2B" alt="C++20 Native">
  <img src="https://img.shields.io/badge/Binary%20Size-~677%20KB%20(80k%20dicts)-success?style=flat-square" alt="Size ~677 KB">
  <img src="https://img.shields.io/badge/Dependencies-Zero%20(%2FMT)-brightgreen?style=flat-square" alt="Zero Dependencies">
  <a href="LICENSE"><img src="https://img.shields.io/github/license/iLuckyStar/RuSwitcher?style=flat-square" alt="MIT License"></a>
</p>

<p align="center">
  <a href="#русский">Русский</a> · <a href="#english">English</a> · <a href="macos/README.md">macOS Version</a>
</p>

<p align="center">
  <a href="https://github.com/iLuckyStar/RuSwitcher/releases/download/win-v1.0.0/RuSwitcher-1.0.0-native-x64.exe"><b>⬇️ Скачать RuSwitcher.exe (v1.0.0 x64, 677 КБ)</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/iLuckyStar/RuSwitcher/releases/download/win-v1.0.0/RuSwitcher-1.0.0-native-x64.zip"><b>📦 Скачать ZIP-архив (338 КБ)</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/iLuckyStar/RuSwitcher/releases">Все релизы</a>
</p>

---

> **О проекте:**  
> Оригинальная концепция и версия для macOS созданы **Рашидом Сайфутдиновым ([@rashn](https://github.com/rashn))** ([ruswitcher.app](https://ruswitcher.app) · [github.com/rashn/RuSwitcher](https://github.com/rashn/RuSwitcher)).  
> Нативное издание для Windows (чистый C++20 Win32, паритет с **macOS 3.5.1 + PR #52**, буферизация клавиш `holdKeys`, встроенные 80k-словари и режимы Punto/Caramba) развивается в этом репозитории.

---

## Русский

Набрали `ghbdtn` вместо `привет` или целую фразу `ghbdtn vbh rfr ltkf`?  
RuSwitcher исправляет раскладку **автоматически** (по пробелу/Enter/Tab или прямо **на лету на 3-й букве слова**) либо по горячей клавише (**двойной Ctrl**, **Caps Lock**, **Pause/Break**, **двойной Shift/Alt**).

### Ключевые возможности v1.0.0

- **Встроенные офлайн-словари (80 000 слов) + защищённый Windows SpellCheck:**
  - В бинарник вшиты компактные словари **30 000 английских** и **50 000 русских** слов (FrequencyWords, CC BY-SA 4.0) + точные триграммы.
  - Работает мгновенно, полностью офлайн, даже на системах без установленных языковых пакетов проверки орфографии Windows.
  - Встроены жёсткие скрипт-фильтры и самотест `ISpellChecker`, устраняющие ложные срабатывания Windows SpellCheck на словах со знаками и смехе (`аххаха` больше не превращается в `f[[f[f`, `GHz` не становится `ПРя`, а `k.lb` → `люди`, `dc\`` → `всё`, `zyltrc` → `яндекс`, `вщтэе` → `don't`, `xnj-nj` → `что-то`).
- **Конвертация на лету (стиль Caramba Switcher / PR #52):**
  - Исправляет слово прямо во время набора (в среднем на **3.25-й букве**), включая русские слова с буквами `х, ъ, ж, э, б, ю, ё`.
  - **0.000% ложных срабатываний** на всех 80 000 словах встроенных корпусов (и **0.04–0.07%** на невидимой отложенной выборке) при отлове **96.5% EN** и **96.8% RU**.
  - Ретроактивное исправление коротких слов перед словом (`dj gfitn` → `во пашет`, `b ghb` → `и при`).
  - Полная поддержка отката **Undo** и автоматического сессионного обучения.
- **Универсальная работа во всех приложениях Windows:**
  - Chrome, Edge, Firefox, Telegram, Discord, Word, Excel, Win11 Notepad (WinUI + TSF), Notepad++, VS Code, PowerShell, CMD, Windows Terminal, UWP-приложения (`ApplicationFrameHost`).
  - **Буферизация клавиш (`holdKeys` / `releaseKeys`):** нажатия пользователя во время замены (15–45 мс) аккуратно ставятся в очередь и воспроизводятся строго по порядку — быстрая печать больше никогда не перемешивает буквы.
  - Многоступенчатое переключение раскладки (`WM_INPUTLANGCHANGEREQUEST` → `AttachThreadInput + ActivateKeyboardLayout` → системный хоткей из `HKCU\Keyboard Layout\Toggle` для консолей).
- **Режимы ручной конвертации (Punto Switcher):**
  - **Последнее слово / выделение (`Word`)**, **Набранная фраза (`Phrase`)** и **Вся строка (`SystemLine`)**.
  - Умная конвертация выделенного текста: сохраняет уже правильные слова в смешанных фразах (`Привет ghbdtn` → `Привет привет`) и корректно переворачивает смешанные токены.
  - Смена регистра (`строчные` → `ПРОПИСНЫЕ` → `С Заглавной`) для слова или выделения.
- **Авто-исправления и база брендов:**
  - Две заглавные буквы (`ПРивет` → `Привет`, `NT,z` → `Тебя`), опечатки в цифрах (`1ю8` → `1.8`, `5б2` → `5,2`), 154 IT/AI-бренда (`ChatGPT`, `Docker`, `GitHub`, `Claude`, `Gemini`, `Kubernetes` и др.), русские привычки пунктуации (`ntcn/` → `тест.`, `ntcn?` → `тест,`, `ntcn^` → `тест:`).
- **Безопасность и 0 раздражающих срабатываний:**
  - Авто-конвертация и конвертация на лету **отключены по умолчанию** в терминалах (`cmd`, `powershell`, `pwsh`, `Windows Terminal`, `wsl`), редакторах кода (`VS Code`, `Visual Studio`, `JetBrains`, `Cursor` — можно включить опцией), удалённом рабочем столе и полноэкранных играх — при этом ручное переключение и конвертация работают везде!
  - Абсолютная защита менеджеров паролей (`1Password`, `Bitwarden`, `KeePass`, `KeePassXC`, `Enpass`, `Dashlane`) и полей паролей (`ES_PASSWORD` + асинхронный UIA `IsPassword`).
  - **Защита буфера обмена:** сохраняет текст, HTML, RTF, `CF_DIB`/`CF_DIBV5` картинки и файлы `CF_HDROP` на время работы с выделением, не ломаясь на GDI-форматах (`CF_BITMAP`).
- **Живой индикатор и удобный контроль в трее:**
  - Чёткая DPI-иконка активной раскладки в трее (**`EN`** / **`РУ`**).
  - В один клик в меню трея: *«Не авто-конвертировать в `<app.exe>`»* и *«Добавить «`<слово>`» в исключения»*.
  - Управление списками исключений слов (`NeverConvert`) и приложений (`ExcludedApps`) прямо в окне настроек + проверка конфликтов горячих клавиш.
- **Один компактный `.exe` (~677 КБ):**
  - Статическая линковка `/MT`, ноль сторонних зависимостей, RAM ~6–9 МБ, 0% CPU в простое.

### Сборка из исходников

```powershell
# Конфигурация и сборка Release x64 (Visual Studio 2022 / Build Tools + CMake)
cmake -S windows/native -B windows/native/build -A x64
cmake --build windows/native/build --config Release

# Запуск всех юнит-тестов
ctest --test-dir windows/native/build -C Release --output-on-failure --no-tests=error

# Проверка офлайн-таблиц и бенчмарков точности
python windows/native/tools/generate_instant_tables.py --check
python windows/native/tools/evaluate_instant.py --executable windows/native/build/Release/RuSwitcherInstantHoldoutEval.exe --partition both --check
python windows/native/tools/evaluate_instant.py --executable windows/native/build/Release/RuSwitcherInstantTests.exe --partition all --check
```

---

## English

Native C++20 Win32 keyboard layout switcher and auto-corrector for Windows 10 / 11 (~677 KB standalone `.exe`, zero dependencies, zero telemetry).

- **Offline 80k EN/RU Frequency Dictionaries + Script-Guarded Windows SpellCheck:** Works offline everywhere and fixes Windows `ISpellChecker` false-positive tokenization quirks.
- **Upstream RuSwitcher 3.5.1 + PR #52 Parity:** Instant conversion while typing (0.000% FP across all 80k corpus words, 96.5%+ mistyped recall), trailing punctuation resolution (#15/#35/#41), two-caps fixes (#49), apostrophe/hyphen support (#51), word-shape guard (#54), proper nouns, and 154 tech/AI brand words (#34).
- **Universal Windows Compatibility:** Works across browsers, Telegram, Word, Win11 Notepad (TSF pacing + `holdKeys` input queue), PowerShell, CMD, Windows Terminal, and UWP apps with full clipboard preservation and strict password/terminal/IDE safety.
