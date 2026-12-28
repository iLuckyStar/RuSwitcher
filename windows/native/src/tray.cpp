#include "tray.h"

#include "diagnostics.h"
#include "engine.h"
#include "input_safety.h"
#include "settings.h"
#include "settings_dialog.h"
#include "updater.h"

#include <shellapi.h>

#include <string>
#include <vector>

namespace ruswitcher {
namespace {

constexpr UINT kTrayMessage = WM_APP + 2;

constexpr UINT kCommandEnabled = 100;
constexpr UINT kCommandLine = 101;
constexpr UINT kCommandChangeCase = 102;
constexpr UINT kCommandFixTwoCaps = 103;
constexpr UINT kCommandFixNumbers = 104;
constexpr UINT kCommandAutoConvert = 105;
constexpr UINT kCommandSound = 107;
constexpr UINT kCommandAutostart = 108;
constexpr UINT kCommandSettings = 109;
constexpr UINT kCommandAbout = 110;
constexpr UINT kCommandExit = 111;
constexpr UINT kCommandScopeWord = 112;
constexpr UINT kCommandScopePhrase = 113;
constexpr UINT kCommandScopeLine = 116;
constexpr UINT kCommandWordEndEnterTab = 114;
constexpr UINT kCommandPerAppLayout = 115;
constexpr UINT kCommandInstantConvert = 117;
constexpr UINT kCommandAllowInjectedInput = 118;
constexpr UINT kCommandAutoInCodeEditors = 119;
constexpr UINT kCommandTrayBadge = 120;
constexpr UINT kCommandExcludeCurrentApp = 121;
constexpr UINT kCommandAddLastWordException = 122;
constexpr UINT kCommandDiagnosticLog = 123;
constexpr UINT kCommandClearSessionExceptions = 124;
constexpr UINT kCommandOpenDiagnosticLog = 125;
constexpr UINT kCommandAppLayoutNone = 126;
constexpr UINT kCommandAppLayoutFirst = 127;
constexpr UINT kCommandAppLayoutSecond = 128;
constexpr UINT kCommandCheckUpdates = 129;
constexpr UINT kCommandCheckUpdatesNow = 130;
constexpr UINT kUpdateResultMessage = WM_APP + 21;

constexpr UINT kTriggerBase = 200;       // 200..204
constexpr UINT kSwitchBase = 210;        // 210..215
constexpr UINT kCaseBase = 220;          // 220..224
constexpr UINT kFirstLayoutBase = 300;   // 300..389
constexpr UINT kSecondLayoutBase = 400;  // 400..489
constexpr UINT kIconId = 1;

UINT checked(bool value) noexcept { return MF_STRING | (value ? MF_CHECKED : MF_UNCHECKED); }

std::wstring layout_short_code(HKL hkl) {
    const LANGID lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(hkl)));
    if (lang == LANG_RUSSIAN) return L"РУ";
    if (lang == LANG_ENGLISH) return L"EN";
    if (lang == LANG_UKRAINIAN) return L"УК";
    if (lang == LANG_BELARUSIAN) return L"БЕ";
    if (lang == LANG_GERMAN) return L"DE";
    if (lang == LANG_FRENCH) return L"FR";
    if (lang == LANG_SPANISH) return L"ES";
    if (lang == LANG_HEBREW) return L"HE";
    if (lang == LANG_GREEK) return L"ΕΛ";
    if (lang == LANG_POLISH) return L"PL";
    if (lang == LANG_CZECH) return L"CS";
    if (lang == LANG_HUNGARIAN) return L"HU";
    if (lang == LANG_ROMANIAN) return L"RO";
    return L"RS";
}

std::wstring layout_display_name(HKL hkl) {
    const LANGID lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(hkl)));
    if (lang == LANG_RUSSIAN) return L"Русский (РУ)";
    if (lang == LANG_ENGLISH) return L"English (EN)";
    if (lang == LANG_UKRAINIAN) return L"Українська (УК)";
    if (lang == LANG_BELARUSIAN) return L"Беларуская (БЕ)";
    if (lang == LANG_HEBREW) return L"עברית";
    if (lang == LANG_GREEK) return L"Ελληνικά (ΕΛ)";
    if (lang == LANG_POLISH) return L"Polski (PL)";
    if (lang == LANG_CZECH) return L"Čeština (CS)";
    if (lang == LANG_HUNGARIAN) return L"Magyar (HU)";
    if (lang == LANG_ROMANIAN) return L"Română (RO)";
    return L"Активная";
}

int tray_icon_pixel_size() noexcept {
    UINT dpi = 0;
    if (HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr)) {
        dpi = GetDpiForWindow(taskbar);
    }
    if (!dpi) dpi = GetDpiForSystem();
    const int sys_size = dpi ? GetSystemMetricsForDpi(SM_CXSMICON, dpi) : GetSystemMetrics(SM_CXSMICON);
    return (sys_size >= 16 && sys_size <= 128) ? (sys_size < 24 ? 32 : sys_size) : 32;
}

// Create a crisp, 4x supersampled DPI-aware rounded language badge icon (EN = blue, РУ = crimson, Paused = grey).
HICON create_badge_icon(const std::wstring& code, bool enabled, bool is_russian) noexcept {
    const int size = tray_icon_pixel_size();
    constexpr int kScale = 4;
    const int big = size * kScale;

    HDC screen = GetDC(nullptr);
    if (!screen) return nullptr;

    // 1. Render text onto 4x supersampled canvas for ultra-smooth glyphs and rounded corners
    BITMAPINFO big_bi{};
    big_bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    big_bi.bmiHeader.biWidth = big;
    big_bi.bmiHeader.biHeight = -big;
    big_bi.bmiHeader.biPlanes = 1;
    big_bi.bmiHeader.biBitCount = 32;
    big_bi.bmiHeader.biCompression = BI_RGB;

    void* big_bits = nullptr;
    HDC big_dc = CreateCompatibleDC(screen);
    HBITMAP big_bmp = CreateDIBSection(big_dc, &big_bi, DIB_RGB_COLORS, &big_bits, nullptr, 0);
    if (!big_bmp || !big_bits) {
        if (big_bmp) DeleteObject(big_bmp);
        if (big_dc) DeleteDC(big_dc);
        ReleaseDC(nullptr, screen);
        return nullptr;
    }

    HGDIOBJ old_big = SelectObject(big_dc, big_bmp);
    const COLORREF bg = !enabled ? RGB(105, 105, 112)
                                 : (is_russian ? RGB(192, 42, 56) : RGB(24, 104, 212));
    RECT big_rc{0, 0, big, big};
    HBRUSH brush = CreateSolidBrush(bg);
    FillRect(big_dc, &big_rc, brush);
    DeleteObject(brush);

    HFONT font = CreateFontW(
        -MulDiv(big, 58, 100), 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ old_font = font ? SelectObject(big_dc, font) : nullptr;
    SetBkMode(big_dc, TRANSPARENT);
    SetTextColor(big_dc, RGB(255, 255, 255));
    DrawTextW(big_dc, code.c_str(), static_cast<int>(code.size()), &big_rc,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    GdiFlush();

    // 2. Downsample 4x -> 1x with analytical rounded-rectangle alpha anti-aliasing
    BITMAPV5HEADER out_bi{};
    out_bi.bV5Size = sizeof(out_bi);
    out_bi.bV5Width = size;
    out_bi.bV5Height = -size;
    out_bi.bV5Planes = 1;
    out_bi.bV5BitCount = 32;
    out_bi.bV5Compression = BI_BITFIELDS;
    out_bi.bV5RedMask = 0x00FF0000;
    out_bi.bV5GreenMask = 0x0000FF00;
    out_bi.bV5BlueMask = 0x000000FF;
    out_bi.bV5AlphaMask = 0xFF000000;

    void* out_bits = nullptr;
    HBITMAP color_bmp = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&out_bi),
                                         DIB_RGB_COLORS, &out_bits, nullptr, 0);
    HICON result = nullptr;
    if (color_bmp && out_bits) {
        const auto* src_px = static_cast<const DWORD*>(big_bits);
        auto* dst_px = static_cast<DWORD*>(out_bits);
        const double radius = big * 0.18;
        auto inside_rounded = [big, radius](double x, double y) noexcept -> unsigned {
            const double cx = (x < radius) ? radius : ((x > big - radius) ? (big - radius) : x);
            const double cy = (y < radius) ? radius : ((y > big - radius) ? (big - radius) : y);
            return ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius) ? 1u : 0u;
        };

        constexpr unsigned kSamples = kScale * kScale;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                unsigned rs = 0, gs = 0, bs = 0, cov = 0;
                for (int sy = 0; sy < kScale; ++sy) {
                    for (int sx = 0; sx < kScale; ++sx) {
                        const int X = x * kScale + sx;
                        const int Y = y * kScale + sy;
                        const DWORD p = src_px[Y * big + X];
                        rs += (p >> 16) & 0xFFu;
                        gs += (p >> 8) & 0xFFu;
                        bs += p & 0xFFu;
                        cov += inside_rounded(X + 0.5, Y + 0.5);
                    }
                }
                const unsigned alpha = (cov * 255u) / kSamples;
                dst_px[y * size + x] = (alpha << 24) | ((rs / kSamples) << 16) |
                                       ((gs / kSamples) << 8) | (bs / kSamples);
            }
        }

        const int mask_stride = ((size + 15) / 16) * 2;
        std::vector<BYTE> mask_zeros(static_cast<std::size_t>(mask_stride) * static_cast<std::size_t>(size), 0);
        HBITMAP mask_bmp = CreateBitmap(size, size, 1, 1, mask_zeros.data());
        ICONINFO ii{};
        ii.fIcon = TRUE;
        ii.hbmMask = mask_bmp;
        ii.hbmColor = color_bmp;
        result = CreateIconIndirect(&ii);
        if (mask_bmp) DeleteObject(mask_bmp);
    }

    if (color_bmp) DeleteObject(color_bmp);
    if (old_font) SelectObject(big_dc, old_font);
    if (font) DeleteObject(font);
    SelectObject(big_dc, old_big);
    DeleteObject(big_bmp);
    DeleteDC(big_dc);
    ReleaseDC(nullptr, screen);
    return result;
}

}  // namespace

struct Tray::Impl {
    HWND window{};
    HINSTANCE instance{};
    Engine& engine;
    Settings& settings;
    NOTIFYICONDATAW icon{};
    HICON app_icon{};
    HICON dynamic_icon{};
    UINT taskbar_created{};
    bool visible{};
    bool v4_active{};
    bool menu_open{};
    HKL last_shown_layout{};
    bool last_shown_enabled{true};
    bool last_shown_badge{true};
    std::wstring menu_target_proc;
    std::wstring menu_last_word;

    Impl(HWND owner, HINSTANCE module, Engine& input, Settings& preferences) noexcept
        : window(owner), instance(module), engine(input), settings(preferences) {
        app_icon = LoadIconW(instance, MAKEINTRESOURCEW(kIconId));
        if (!app_icon) app_icon = LoadIconW(nullptr, IDI_APPLICATION);
    }

    HICON pick_icon(HKL hkl, bool enabled, bool badge) noexcept {
        if (dynamic_icon) {
            DestroyIcon(dynamic_icon);
            dynamic_icon = nullptr;
        }
        if (badge) {
            const LANGID lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(hkl)));
            dynamic_icon = create_badge_icon(layout_short_code(hkl), enabled, lang == LANG_RUSSIAN);
            if (dynamic_icon) return dynamic_icon;
        }
        return app_icon;
    }

    void format_tip(HKL hkl, bool enabled) noexcept {
        const std::wstring tip = enabled
                                     ? (L"RuSwitcher — " + layout_short_code(hkl) + L" (активен)")
                                     : L"RuSwitcher — на паузе";
        lstrcpynW(icon.szTip, tip.c_str(), static_cast<int>(std::size(icon.szTip)));
    }

    bool add() noexcept {
        const HKL hkl = engine.active_layout();
        const bool en = engine.enabled();
        const bool badge = settings.tray_layout_badge();
        last_shown_layout = hkl;
        last_shown_enabled = en;
        last_shown_badge = badge;

        icon = {};
        icon.cbSize = sizeof(icon);
        icon.hWnd = window;
        icon.uID = 1;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        icon.uCallbackMessage = kTrayMessage;
        icon.hIcon = pick_icon(hkl, en, badge);
        format_tip(hkl, en);

        visible = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
        v4_active = false;
        if (visible) {
            icon.uVersion = NOTIFYICON_VERSION_4;
            v4_active = Shell_NotifyIconW(NIM_SETVERSION, &icon) != FALSE;
        }
        return visible;
    }

    void update_indicator(bool force = false) noexcept {
        if (!visible) return;
        const HKL hkl = engine.active_layout();
        const bool en = engine.enabled();
        const bool badge = settings.tray_layout_badge();
        if (!force && hkl == last_shown_layout && en == last_shown_enabled && badge == last_shown_badge) {
            return;
        }
        last_shown_layout = hkl;
        last_shown_enabled = en;
        last_shown_badge = badge;

        icon.uFlags = NIF_ICON | NIF_TIP;
        icon.hIcon = pick_icon(hkl, en, badge);
        format_tip(hkl, en);
        Shell_NotifyIconW(NIM_MODIFY, &icon);
    }

    void show_menu() noexcept {
        if (menu_open) return;
        menu_open = true;
        engine.remember_foreground();
        menu_target_proc = engine.last_foreground_process();
        menu_last_word = engine.last_auto_word();

        const HMENU menu = CreatePopupMenu();
        const HMENU scope_menu = CreatePopupMenu();
        const HMENU trigger_menu = CreatePopupMenu();
        const HMENU switch_menu = CreatePopupMenu();
        const HMENU case_menu = CreatePopupMenu();
        const HMENU app_layout_menu = CreatePopupMenu();
        const HMENU first_menu = CreatePopupMenu();
        const HMENU second_menu = CreatePopupMenu();
        if (!menu || !scope_menu || !trigger_menu || !switch_menu || !case_menu ||
            !app_layout_menu || !first_menu || !second_menu) {
            if (menu) DestroyMenu(menu);
            if (scope_menu) DestroyMenu(scope_menu);
            if (trigger_menu) DestroyMenu(trigger_menu);
            if (switch_menu) DestroyMenu(switch_menu);
            if (case_menu) DestroyMenu(case_menu);
            if (app_layout_menu) DestroyMenu(app_layout_menu);
            if (first_menu) DestroyMenu(first_menu);
            if (second_menu) DestroyMenu(second_menu);
            menu_open = false;
            return;
        }

        const HKL hkl = engine.active_layout();
        const std::wstring indicator = L"⌨  Раскладка: " + layout_display_name(hkl);
        AppendMenuW(menu, MF_STRING | MF_GRAYED | MF_DISABLED, 0, indicator.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        AppendMenuW(menu, checked(engine.enabled()), kCommandEnabled, L"Включено");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        // Quick contextual exclusions & per-app default layout rules (AURA / macOS RuSwitcher style!)
        if (!menu_target_proc.empty() && !is_password_manager(menu_target_proc)) {
            const bool excluded = settings.is_excluded_app(menu_target_proc);
            const std::wstring label = L"Не авто-конвертировать в " + menu_target_proc;
            AppendMenuW(menu, checked(excluded), kCommandExcludeCurrentApp, label.c_str());

            const auto rule = settings.app_default_layout(menu_target_proc);
            const std::wstring first_label = L"Всегда " + layout_short_code(settings.first_layout());
            const std::wstring second_label = L"Всегда " + layout_short_code(settings.second_layout());
            AppendMenuW(app_layout_menu, checked(rule == AppLayoutRule::None),
                        kCommandAppLayoutNone, L"Запоминать (по умолчанию)");
            AppendMenuW(app_layout_menu, checked(rule == AppLayoutRule::First),
                        kCommandAppLayoutFirst, first_label.c_str());
            AppendMenuW(app_layout_menu, checked(rule == AppLayoutRule::Second),
                        kCommandAppLayoutSecond, second_label.c_str());
            const std::wstring rule_title = L"Раскладка по умолчанию для " + menu_target_proc;
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(app_layout_menu), rule_title.c_str());
        } else {
            DestroyMenu(app_layout_menu);
        }
        if (!menu_last_word.empty() && !settings.is_never_convert(menu_last_word)) {
            const std::wstring label = L"Добавить «" + menu_last_word + L"» в исключения";
            AppendMenuW(menu, MF_STRING, kCommandAddLastWordException, label.c_str());
        }
        const std::size_t learned_count = engine.session_exceptions_count();
        if (learned_count > 0) {
            const std::wstring label = L"Сбросить выученные за сессию слова (" + std::to_wstring(learned_count) + L")";
            AppendMenuW(menu, MF_STRING, kCommandClearSessionExceptions, label.c_str());
        }
        if (!menu_target_proc.empty() || !menu_last_word.empty() || learned_count > 0) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }

        // Scope submenu
        AppendMenuW(scope_menu, checked(settings.conversion_scope() == ConversionScope::Word),
                    kCommandScopeWord, L"Последнее слово / выделенный текст");
        AppendMenuW(scope_menu, checked(settings.conversion_scope() == ConversionScope::Phrase),
                    kCommandScopePhrase, L"Набранная фраза / строка (как в Punto Switcher)");
        AppendMenuW(scope_menu, checked(settings.conversion_scope() == ConversionScope::SystemLine),
                    kCommandScopeLine, L"Вся строка целиком от начала (Home → End)");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(scope_menu), L"Область конвертации");

        // Trigger submenu
        for (int i = 0; i <= 4; ++i) {
            const auto k = static_cast<TriggerKey>(i);
            AppendMenuW(trigger_menu, checked(settings.trigger() == k),
                        kTriggerBase + static_cast<UINT>(i), Settings::trigger_name(k));
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(trigger_menu), L"Клавиша конвертации");

        // Switch hotkey submenu
        for (int i = 0; i <= 5; ++i) {
            const auto k = static_cast<SwitchKey>(i);
            AppendMenuW(switch_menu, checked(settings.switch_hotkey() == k),
                        kSwitchBase + static_cast<UINT>(i), Settings::switch_name(k));
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(switch_menu), L"Клавиша смены раскладки");

        // Case hotkey submenu
        for (int i = 0; i <= 4; ++i) {
            const auto k = static_cast<CaseKey>(i);
            AppendMenuW(case_menu, checked(settings.case_hotkey() == k),
                        kCaseBase + static_cast<UINT>(i), Settings::case_name(k));
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(case_menu), L"Смена регистра (a ↔ A)");

        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, checked(settings.auto_convert()), kCommandAutoConvert,
                    L"Авто-конвертация завершённых слов");
        AppendMenuW(menu, checked(settings.instant_convert()) | (settings.auto_convert() ? 0 : MF_GRAYED),
                    kCommandInstantConvert, L"Конвертация во время набора (на 3-й букве)");
        AppendMenuW(menu, checked(settings.word_end_enter_tab()), kCommandWordEndEnterTab,
                    L"Авто-конвертация по Enter и Tab");
        AppendMenuW(menu, checked(settings.per_app_layout()), kCommandPerAppLayout,
                    L"Запоминать раскладку для каждого приложения");
        AppendMenuW(menu, checked(settings.auto_in_code_editors()), kCommandAutoInCodeEditors,
                    L"Авто-конвертация в редакторах кода (VS Code, IDE)");
        AppendMenuW(menu, checked(settings.fix_two_caps()), kCommandFixTwoCaps,
                    L"Исправлять две заглавные (ПРивет → Привет)");
        AppendMenuW(menu, checked(settings.fix_numbers()), kCommandFixNumbers,
                    L"Исправлять опечатки в цифрах (1ю8 → 1.8)");
        AppendMenuW(menu, checked(settings.tray_layout_badge()), kCommandTrayBadge,
                    L"Показывать индикатор раскладки в трее (EN / РУ)");
        AppendMenuW(menu, checked(settings.sound_on_switch()), kCommandSound,
                    L"Звук при переключении раскладки");
        AppendMenuW(menu, checked(settings.allow_injected_input()), kCommandAllowInjectedInput,
                    L"Принимать ввод удалённого управления");
        AppendMenuW(menu, checked(settings.diagnostic_log()), kCommandDiagnosticLog,
                    L"Диагностический лог (native.log)");
        if (settings.diagnostic_log()) {
            AppendMenuW(menu, MF_STRING, kCommandOpenDiagnosticLog, L"Открыть файл лога (native.log)...");
        }

        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCommandLine, L"Конвертировать текущую строку сейчас");
        AppendMenuW(menu, MF_STRING, kCommandChangeCase, L"Сменить регистр слова / выделенного");

        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        const auto& layouts = settings.layouts();
        for (std::size_t index = 0; index < layouts.size() && index < 90; ++index) {
            AppendMenuW(first_menu, checked(layouts[index].handle == settings.first_layout()),
                        kFirstLayoutBase + static_cast<UINT>(index), layouts[index].name.c_str());
            AppendMenuW(second_menu, checked(layouts[index].handle == settings.second_layout()),
                        kSecondLayoutBase + static_cast<UINT>(index), layouts[index].name.c_str());
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(first_menu), L"Первая раскладка");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(second_menu), L"Вторая раскладка");
        AppendMenuW(menu, checked(settings.autostart_enabled()), kCommandAutostart,
                    L"Запуск при входе в систему");
        AppendMenuW(menu, MF_STRING, kCommandSettings, L"Настройки...");

        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, checked(settings.check_updates()), kCommandCheckUpdates,
                    L"Автоматически проверять обновления");
        AppendMenuW(menu, MF_STRING, kCommandCheckUpdatesNow, L"Проверить обновления сейчас...");
        AppendMenuW(menu, MF_STRING, kCommandAbout, L"О программе RuSwitcher...");
        AppendMenuW(menu, MF_STRING, kCommandExit, L"Выход");

        POINT point{};
        GetCursorPos(&point);
        engine.remember_foreground();
        SetForegroundWindow(window);
        const UINT cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_RETURNCMD,
                                        point.x, point.y, 0, window, nullptr);
        DestroyMenu(menu);
        PostMessageW(window, WM_NULL, 0, 0);
        menu_open = false;

        if (cmd != 0) {
            if (cmd == kCommandLine || cmd == kCommandChangeCase) {
                sleep_precise_ms(40);
            }
            command(cmd);
        }
    }

    void command(UINT id) noexcept {
        if (id == kCommandEnabled) {
            const bool value = !engine.enabled();
            engine.set_enabled(value);
            settings.set_enabled(value);
            update_indicator(true);
        } else if (id == kCommandExcludeCurrentApp) {
            if (!menu_target_proc.empty()) settings.toggle_excluded_app(menu_target_proc);
        } else if (id == kCommandAppLayoutNone) {
            if (!menu_target_proc.empty()) settings.set_app_default_layout(menu_target_proc, AppLayoutRule::None);
        } else if (id == kCommandAppLayoutFirst) {
            if (!menu_target_proc.empty()) settings.set_app_default_layout(menu_target_proc, AppLayoutRule::First);
        } else if (id == kCommandAppLayoutSecond) {
            if (!menu_target_proc.empty()) settings.set_app_default_layout(menu_target_proc, AppLayoutRule::Second);
        } else if (id == kCommandCheckUpdates) {
            settings.set_check_updates(!settings.check_updates());
        } else if (id == kCommandCheckUpdatesNow) {
            check_for_updates_async(window, kUpdateResultMessage, RUSWITCHER_VERSION_W, true);
        } else if (id == kCommandAddLastWordException) {
            if (!menu_last_word.empty()) settings.add_never_convert(menu_last_word);
        } else if (id == kCommandClearSessionExceptions) {
            engine.clear_session_exceptions();
        } else if (id == kCommandOpenDiagnosticLog) {
            const std::wstring log_path = diagnostics_log_path();
            if (!log_path.empty()) {
                ShellExecuteW(nullptr, L"open", log_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        } else if (id >= kTriggerBase && id <= kTriggerBase + 4) {
            settings.set_trigger(static_cast<TriggerKey>(id - kTriggerBase));
            engine.refresh_hotkeys();
        } else if (id >= kSwitchBase && id <= kSwitchBase + 5) {
            settings.set_switch_hotkey(static_cast<SwitchKey>(id - kSwitchBase));
            engine.refresh_hotkeys();
        } else if (id >= kCaseBase && id <= kCaseBase + 4) {
            settings.set_case_hotkey(static_cast<CaseKey>(id - kCaseBase));
            engine.refresh_hotkeys();
        } else if (id == kCommandAutoConvert) {
            settings.set_auto_convert(!settings.auto_convert());
            engine.refresh_hotkeys();
        } else if (id == kCommandInstantConvert) {
            if (settings.auto_convert()) settings.set_instant_convert(!settings.instant_convert());
        } else if (id == kCommandWordEndEnterTab) {
            settings.set_word_end_enter_tab(!settings.word_end_enter_tab());
            engine.refresh_hotkeys();
        } else if (id == kCommandPerAppLayout) {
            settings.set_per_app_layout(!settings.per_app_layout());
        } else if (id == kCommandAutoInCodeEditors) {
            settings.set_auto_in_code_editors(!settings.auto_in_code_editors());
        } else if (id == kCommandTrayBadge) {
            settings.set_tray_layout_badge(!settings.tray_layout_badge());
            update_indicator(true);
        } else if (id == kCommandDiagnosticLog) {
            settings.set_diagnostic_log(!settings.diagnostic_log());
        } else if (id == kCommandAllowInjectedInput) {
            const bool value = !settings.allow_injected_input();
            if (value && MessageBoxW(window,
                    L"Windows не отличает ввод удалённого управления от другого программного ввода.\n\n"
                    L"Эта настройка разрешает приём программного ввода от доверенных процессов.\n\n"
                    L"Включить приём программного ввода?",
                    L"RuSwitcher: программный ввод", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                return;
            }
            settings.set_allow_injected_input(value);
            engine.refresh_hotkeys();
        } else if (id == kCommandFixTwoCaps) {
            settings.set_fix_two_caps(!settings.fix_two_caps());
        } else if (id == kCommandFixNumbers) {
            settings.set_fix_numbers(!settings.fix_numbers());
        } else if (id == kCommandScopeWord) {
            settings.set_conversion_scope(ConversionScope::Word);
        } else if (id == kCommandScopePhrase) {
            settings.set_conversion_scope(ConversionScope::Phrase);
        } else if (id == kCommandScopeLine) {
            settings.set_conversion_scope(ConversionScope::SystemLine);
        } else if (id == kCommandSound) {
            settings.set_sound_on_switch(!settings.sound_on_switch());
        } else if (id == kCommandLine) {
            engine.convert_line();
        } else if (id == kCommandChangeCase) {
            engine.change_case();
        } else if (id == kCommandAutostart) {
            settings.set_autostart(!settings.autostart_enabled());
        } else if (id == kCommandSettings) {
            SettingsDialog::show(window, instance, engine, settings);
            update_indicator(true);
        } else if (id == kCommandAbout) {
            MessageBoxW(nullptr,
                        L"RuSwitcher для Windows v1.2.2 (Native x64 C++20)\n\n"
                        L"Паритет с RuSwitcher macOS 3.6.0 / 3.6.1d + PR #52 + защита AURA:\n"
                        L"• Офлайн-словари 30 000 EN + 50 000 RU + 200 000+ слов Windows SpellCheck.\n"
                        L"• Слова через дефис («xnj-nj» → «что-то», «gj-heccrb» → «по-русски», #64).\n"
                        L"• Детектор слепых словарей (греческий, польский, чешский, венгерский, иврит, #42).\n"
                        L"• Авто-восстановление хука клавиатуры после сна и разблокировки сессии (3.6.1d).\n"
                        L"• Конвертация на лету без ложных срабатываний («вуз», «dto», «ctrl», «nft», «tldr»).\n"
                        L"• Режим hands-off при правке текста, защита адресной строки Chrome/Edge (#47).\n"
                        L"• Защита IDE и терминалов xterm.js, невидимый буфер обмена (Win+V, #44).\n\n"
                        L"Автор macOS-версии: Rashid Sayfutdinov (@rashn | ruswitcher.app)\n"
                        L"Windows Native Edition: @iLuckyStar",
                        L"О программе RuSwitcher", MB_OK | MB_ICONINFORMATION);
        } else if (id == kCommandExit) {
            PostQuitMessage(0);
        } else if (id >= kFirstLayoutBase && id < kFirstLayoutBase + 90) {
            const std::size_t index = id - kFirstLayoutBase;
            if (index < settings.layouts().size()) {
                settings.set_first_layout(settings.layouts()[index].handle);
                engine.set_layout_pair(settings.first_layout(), settings.second_layout());
            }
        } else if (id >= kSecondLayoutBase && id < kSecondLayoutBase + 90) {
            const std::size_t index = id - kSecondLayoutBase;
            if (index < settings.layouts().size()) {
                settings.set_second_layout(settings.layouts()[index].handle);
                engine.set_layout_pair(settings.first_layout(), settings.second_layout());
            }
        }
    }

    ~Impl() {
        if (visible) Shell_NotifyIconW(NIM_DELETE, &icon);
        if (dynamic_icon) DestroyIcon(dynamic_icon);
    }
};

Tray::Tray(HWND window, HINSTANCE instance, Engine& engine, Settings& settings) noexcept
    : impl_(new Impl(window, instance, engine, settings)) {
    impl_->taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
}
Tray::~Tray() { delete impl_; }
bool Tray::show() noexcept { return impl_->add(); }
void Tray::update_indicator() noexcept { impl_->update_indicator(); }

void Tray::open_settings() noexcept {
    SettingsDialog::show(impl_->window, impl_->instance, impl_->engine, impl_->settings);
    impl_->update_indicator(true);
}

bool Tray::handle(UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) noexcept {
    if (message == impl_->taskbar_created) {
        impl_->visible = false;
        impl_->add();
        result = 0;
        return true;
    }
    if (message == kTrayMessage) {
        const UINT event = LOWORD(lparam);
        const bool open_menu = impl_->v4_active
                                   ? (event == WM_CONTEXTMENU || event == NIN_SELECT || event == NIN_KEYSELECT)
                                   : (event == WM_CONTEXTMENU || event == WM_RBUTTONUP || event == WM_LBUTTONUP);
        if (open_menu) {
            impl_->show_menu();
        }
        result = 0;
        return true;
    }
    if (message == WM_COMMAND) {
        impl_->command(LOWORD(wparam));
        result = 0;
        return true;
    }
    return false;
}

}  // namespace ruswitcher
