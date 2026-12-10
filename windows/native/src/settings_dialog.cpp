#include "settings_dialog.h"

#include "engine.h"
#include "settings.h"

#include <commctrl.h>

#include <string>
#include <vector>

namespace ruswitcher {
namespace {

constexpr int IDC_COMBO_TRIGGER = 1001;
constexpr int IDC_COMBO_SWITCH = 1002;
constexpr int IDC_COMBO_CASE = 1003;
constexpr int IDC_COMBO_SCOPE = 1004;
constexpr int IDC_COMBO_FIRST = 1005;
constexpr int IDC_COMBO_SECOND = 1006;
constexpr int IDC_COMBO_SHORT_WORDS = 1007;

constexpr int IDC_CHK_AUTOCONVERT = 1010;
constexpr int IDC_CHK_WORDEND = 1011;
constexpr int IDC_CHK_PERAPP = 1012;
constexpr int IDC_CHK_TWOCAPS = 1013;
constexpr int IDC_CHK_NUMBERS = 1014;
constexpr int IDC_CHK_SOUND = 1015;
constexpr int IDC_CHK_AUTOSTART = 1016;
constexpr int IDC_CHK_INSTANT = 1017;
constexpr int IDC_CHK_CODE_EDITORS = 1018;
constexpr int IDC_CHK_TRAY_BADGE = 1019;

constexpr int IDC_EDIT_NEVER_WORDS = 1025;
constexpr int IDC_EDIT_EXCLUDED_APPS = 1026;

constexpr int IDC_BTN_OK = 1020;
constexpr int IDC_BTN_CANCEL = 1021;

struct DialogContext {
    Engine& engine;
    Settings& settings;
    HWND hwnd{};
    HWND cb_trigger{};
    HWND cb_switch{};
    HWND cb_case{};
    HWND cb_scope{};
    HWND cb_short_words{};
    HWND cb_first{};
    HWND cb_second{};
    HWND chk_autoconvert{};
    HWND chk_instant{};
    HWND chk_wordend{};
    HWND chk_perapp{};
    HWND chk_code_editors{};
    HWND chk_twocaps{};
    HWND chk_numbers{};
    HWND chk_tray_badge{};
    HWND chk_sound{};
    HWND chk_autostart{};
    HWND edit_never_words{};
    HWND edit_excluded_apps{};
    HFONT font{};
    bool closed{false};
};

DialogContext* g_dlg_ctx = nullptr;

std::wstring join_csv(const std::vector<std::wstring>& items) {
    std::wstring out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out += L", ";
        out += items[i];
    }
    return out;
}

std::vector<std::wstring> split_csv(const std::wstring& text) {
    std::vector<std::wstring> out;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t sep = text.find_first_of(L",;\r\n", pos);
        if (sep == std::wstring::npos) sep = text.size();
        auto piece = text.substr(pos, sep - pos);
        while (!piece.empty() && (piece.front() == L' ' || piece.front() == L'\t')) piece.erase(piece.begin());
        while (!piece.empty() && (piece.back() == L' ' || piece.back() == L'\t')) piece.pop_back();
        if (!piece.empty()) out.push_back(std::move(piece));
        pos = sep + 1;
    }
    return out;
}

std::wstring get_edit_text(HWND edit) {
    const int len = GetWindowTextLengthW(edit);
    if (len <= 0) return {};
    std::wstring out(static_cast<std::size_t>(len) + 1, L'\0');
    GetWindowTextW(edit, out.data(), len + 1);
    out.resize(static_cast<std::size_t>(len));
    return out;
}

HWND create_label(HWND parent, HINSTANCE inst, const wchar_t* text, int x, int y, int w, int h, HFONT font) {
    HWND hnd = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE, x, y, w, h, parent, nullptr, inst, nullptr);
    if (font) SendMessageW(hnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return hnd;
}

HWND create_combo(HWND parent, HINSTANCE inst, int id, int x, int y, int w, int h, HFONT font) {
    HWND hnd = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                               x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
    if (font) SendMessageW(hnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return hnd;
}

HWND create_checkbox(HWND parent, HINSTANCE inst, int id, const wchar_t* text, int x, int y, int w, int h, HFONT font) {
    HWND hnd = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                               x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
    if (font) SendMessageW(hnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return hnd;
}

HWND create_edit(HWND parent, HINSTANCE inst, int id, const std::wstring& value, int x, int y, int w, int h, HFONT font) {
    HWND hnd = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", value.c_str(),
                               WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
                               x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
    if (font) SendMessageW(hnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return hnd;
}

HWND create_button(HWND parent, HINSTANCE inst, int id, const wchar_t* text, int x, int y, int w, int h, HFONT font, bool is_default = false) {
    const DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (is_default ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON);
    HWND hnd = CreateWindowExW(0, L"BUTTON", text, style, x, y, w, h, parent,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
    if (font) SendMessageW(hnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return hnd;
}

LRESULT CALLBACK dialog_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_CREATE: {
            NONCLIENTMETRICSW ncm{sizeof(ncm)};
            SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
            HFONT font = CreateFontIndirectW(&ncm.lfMessageFont);
            if (!font) font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

            auto* ctx = g_dlg_ctx;
            ctx->hwnd = hwnd;
            ctx->font = font;
            HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));

            int y = 14;
            create_label(hwnd, inst, L"Клавиша конвертации:", 16, y + 4, 210, 20, font);
            ctx->cb_trigger = create_combo(hwnd, inst, IDC_COMBO_TRIGGER, 230, y, 224, 200, font);
            for (int index = 0; index <= static_cast<int>(TriggerKey::PauseBreak); ++index)
                SendMessageW(ctx->cb_trigger, CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(Settings::trigger_name(static_cast<TriggerKey>(index))));
            SendMessageW(ctx->cb_trigger, CB_SETCURSEL, static_cast<WPARAM>(ctx->settings.trigger()), 0);

            y += 32;
            create_label(hwnd, inst, L"Клавиша смены раскладки:", 16, y + 4, 210, 20, font);
            ctx->cb_switch = create_combo(hwnd, inst, IDC_COMBO_SWITCH, 230, y, 224, 200, font);
            for (int index = 0; index <= static_cast<int>(SwitchKey::PauseBreak); ++index)
                SendMessageW(ctx->cb_switch, CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(Settings::switch_name(static_cast<SwitchKey>(index))));
            SendMessageW(ctx->cb_switch, CB_SETCURSEL, static_cast<WPARAM>(ctx->settings.switch_hotkey()), 0);

            y += 32;
            create_label(hwnd, inst, L"Клавиша смены регистра:", 16, y + 4, 210, 20, font);
            ctx->cb_case = create_combo(hwnd, inst, IDC_COMBO_CASE, 230, y, 224, 200, font);
            for (int index = 0; index <= static_cast<int>(CaseKey::AltDoubleTap); ++index)
                SendMessageW(ctx->cb_case, CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(Settings::case_name(static_cast<CaseKey>(index))));
            SendMessageW(ctx->cb_case, CB_SETCURSEL, static_cast<WPARAM>(ctx->settings.case_hotkey()), 0);

            y += 32;
            create_label(hwnd, inst, L"Область конвертации:", 16, y + 4, 210, 20, font);
            ctx->cb_scope = create_combo(hwnd, inst, IDC_COMBO_SCOPE, 230, y, 224, 200, font);
            SendMessageW(ctx->cb_scope, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Последнее слово / выделение"));
            SendMessageW(ctx->cb_scope, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Набранная фраза (как в Punto)"));
            SendMessageW(ctx->cb_scope, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Вся строка целиком (Home → End)"));
            SendMessageW(ctx->cb_scope, CB_SETCURSEL, static_cast<WPARAM>(ctx->settings.conversion_scope()), 0);

            y += 32;
            create_label(hwnd, inst, L"Короткие слова (2 буквы):", 16, y + 4, 210, 20, font);
            ctx->cb_short_words = create_combo(hwnd, inst, IDC_COMBO_SHORT_WORDS, 230, y, 224, 200, font);
            SendMessageW(ctx->cb_short_words, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Выключено"));
            SendMessageW(ctx->cb_short_words, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Частые 2-буквенные слова"));
            SendMessageW(ctx->cb_short_words, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Соседние слова (dj gfitn → во пашет)"));
            SendMessageW(ctx->cb_short_words, CB_SETCURSEL, static_cast<WPARAM>(ctx->settings.short_word_mode()), 0);

            y += 36;
            ctx->chk_autoconvert = create_checkbox(hwnd, inst, IDC_CHK_AUTOCONVERT,
                L"Авто-конвертация завершённых слов (по словарям 80k + SpellCheck)", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_autoconvert, BM_SETCHECK, ctx->settings.auto_convert() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_instant = create_checkbox(hwnd, inst, IDC_CHK_INSTANT,
                L"Конвертация во время набора (на 3-й букве, с откатом Undo)", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_instant, BM_SETCHECK, ctx->settings.instant_convert() ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(ctx->chk_instant, ctx->settings.auto_convert());

            y += 24;
            ctx->chk_wordend = create_checkbox(hwnd, inst, IDC_CHK_WORDEND,
                L"Авто-конвертация по Enter и Tab (с сохранением нажатия)", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_wordend, BM_SETCHECK, ctx->settings.word_end_enter_tab() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_perapp = create_checkbox(hwnd, inst, IDC_CHK_PERAPP,
                L"Запоминать раскладку для каждого приложения", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_perapp, BM_SETCHECK, ctx->settings.per_app_layout() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_code_editors = create_checkbox(hwnd, inst, IDC_CHK_CODE_EDITORS,
                L"Авто-конвертация в редакторах кода (VS Code, IDE)", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_code_editors, BM_SETCHECK, ctx->settings.auto_in_code_editors() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_twocaps = create_checkbox(hwnd, inst, IDC_CHK_TWOCAPS,
                L"Исправлять две заглавные буквы (ПРивет → Привет)", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_twocaps, BM_SETCHECK, ctx->settings.fix_two_caps() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_numbers = create_checkbox(hwnd, inst, IDC_CHK_NUMBERS,
                L"Исправлять опечатки в цифрах (1ю8 → 1.8, 5б2 → 5,2)", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_numbers, BM_SETCHECK, ctx->settings.fix_numbers() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_tray_badge = create_checkbox(hwnd, inst, IDC_CHK_TRAY_BADGE,
                L"Показывать живой индикатор раскладки в трее (EN / РУ)", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_tray_badge, BM_SETCHECK, ctx->settings.tray_layout_badge() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_sound = create_checkbox(hwnd, inst, IDC_CHK_SOUND,
                L"Звуковой сигнал при переключении раскладки", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_sound, BM_SETCHECK, ctx->settings.sound_on_switch() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 24;
            ctx->chk_autostart = create_checkbox(hwnd, inst, IDC_CHK_AUTOSTART,
                L"Запускать RuSwitcher при входе в систему", 16, y, 440, 22, font);
            SendMessageW(ctx->chk_autostart, BM_SETCHECK, ctx->settings.autostart_enabled() ? BST_CHECKED : BST_UNCHECKED, 0);

            y += 30;
            create_label(hwnd, inst, L"Слова-исключения (через запятую):", 16, y + 3, 210, 20, font);
            ctx->edit_never_words = create_edit(hwnd, inst, IDC_EDIT_NEVER_WORDS,
                join_csv(ctx->settings.never_convert()), 230, y, 224, 22, font);

            y += 30;
            create_label(hwnd, inst, L"Исключённые приложения (.exe):", 16, y + 3, 210, 20, font);
            ctx->edit_excluded_apps = create_edit(hwnd, inst, IDC_EDIT_EXCLUDED_APPS,
                join_csv(ctx->settings.excluded_apps()), 230, y, 224, 22, font);

            y += 34;
            create_label(hwnd, inst, L"Первая раскладка:", 16, y + 4, 150, 20, font);
            ctx->cb_first = create_combo(hwnd, inst, IDC_COMBO_FIRST, 170, y, 284, 200, font);

            y += 32;
            create_label(hwnd, inst, L"Вторая раскладка:", 16, y + 4, 150, 20, font);
            ctx->cb_second = create_combo(hwnd, inst, IDC_COMBO_SECOND, 170, y, 284, 200, font);

            const auto& layouts = ctx->settings.layouts();
            int sel_first = 0;
            int sel_second = (layouts.size() > 1) ? 1 : 0;
            for (std::size_t i = 0; i < layouts.size(); ++i) {
                SendMessageW(ctx->cb_first, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(layouts[i].name.c_str()));
                SendMessageW(ctx->cb_second, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(layouts[i].name.c_str()));
                if (layouts[i].handle == ctx->settings.first_layout()) sel_first = static_cast<int>(i);
                if (layouts[i].handle == ctx->settings.second_layout()) sel_second = static_cast<int>(i);
            }
            SendMessageW(ctx->cb_first, CB_SETCURSEL, sel_first, 0);
            SendMessageW(ctx->cb_second, CB_SETCURSEL, sel_second, 0);

            y += 40;
            create_button(hwnd, inst, IDC_BTN_OK, L"Сохранить", 254, y, 100, 28, font, true);
            create_button(hwnd, inst, IDC_BTN_CANCEL, L"Отмена", 364, y, 90, 28, font, false);
            return 0;
        }

        case WM_COMMAND: {
            const int id = LOWORD(wparam);
            if (id == IDC_CHK_AUTOCONVERT && HIWORD(wparam) == BN_CLICKED) {
                auto* ctx = g_dlg_ctx;
                if (ctx) {
                    EnableWindow(ctx->chk_instant,
                                 SendMessageW(ctx->chk_autoconvert, BM_GETCHECK, 0, 0) == BST_CHECKED);
                }
                return 0;
            }
            if (id == IDC_BTN_OK) {
                auto* ctx = g_dlg_ctx;
                if (ctx) {
                    const auto& layouts = ctx->settings.layouts();
                    const int first_idx = static_cast<int>(SendMessageW(ctx->cb_first, CB_GETCURSEL, 0, 0));
                    const int second_idx = static_cast<int>(SendMessageW(ctx->cb_second, CB_GETCURSEL, 0, 0));
                    if (first_idx < 0 || second_idx < 0 ||
                        static_cast<std::size_t>(first_idx) >= layouts.size() ||
                        static_cast<std::size_t>(second_idx) >= layouts.size() ||
                        !Settings::valid_layout_pair(layouts[static_cast<std::size_t>(first_idx)].handle,
                                                     layouts[static_cast<std::size_t>(second_idx)].handle,
                                                     layouts)) {
                        MessageBoxW(hwnd, L"Выберите две различные установленные раскладки.",
                                    L"RuSwitcher", MB_ICONWARNING);
                        return 0;
                    }

                    const auto trig = static_cast<TriggerKey>(SendMessageW(ctx->cb_trigger, CB_GETCURSEL, 0, 0));
                    const auto sw = static_cast<SwitchKey>(SendMessageW(ctx->cb_switch, CB_GETCURSEL, 0, 0));
                    const auto cs = static_cast<CaseKey>(SendMessageW(ctx->cb_case, CB_GETCURSEL, 0, 0));
                    if (Settings::hotkeys_conflict(trig, sw, cs)) {
                        MessageBoxW(hwnd,
                                    L"Выбрана одинаковая горячая клавиша для разных действий.\n"
                                    L"Назначьте разные клавиши или отключите лишнюю.",
                                    L"RuSwitcher: конфликт клавиш", MB_ICONWARNING);
                        return 0;
                    }

                    const bool was_enabled = ctx->engine.enabled();
                    ctx->engine.set_enabled(false);

                    ctx->settings.set_trigger(trig);
                    ctx->settings.set_switch_hotkey(sw);
                    ctx->settings.set_case_hotkey(cs);

                    ctx->settings.set_auto_convert(SendMessageW(ctx->chk_autoconvert, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_instant_convert(SendMessageW(ctx->chk_instant, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    const int short_sel = static_cast<int>(SendMessageW(ctx->cb_short_words, CB_GETCURSEL, 0, 0));
                    if (short_sel >= 0) ctx->settings.set_short_word_mode(static_cast<ShortWordMode>(short_sel));

                    ctx->settings.set_word_end_enter_tab(SendMessageW(ctx->chk_wordend, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_per_app_layout(SendMessageW(ctx->chk_perapp, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_auto_in_code_editors(SendMessageW(ctx->chk_code_editors, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_fix_two_caps(SendMessageW(ctx->chk_twocaps, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_fix_numbers(SendMessageW(ctx->chk_numbers, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_tray_layout_badge(SendMessageW(ctx->chk_tray_badge, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_sound_on_switch(SendMessageW(ctx->chk_sound, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ctx->settings.set_autostart(SendMessageW(ctx->chk_autostart, BM_GETCHECK, 0, 0) == BST_CHECKED);

                    const int sc_sel = static_cast<int>(SendMessageW(ctx->cb_scope, CB_GETCURSEL, 0, 0));
                    if (sc_sel >= 0 && sc_sel <= 2) ctx->settings.set_conversion_scope(static_cast<ConversionScope>(sc_sel));

                    ctx->settings.set_never_convert(split_csv(get_edit_text(ctx->edit_never_words)));
                    ctx->settings.set_excluded_apps(split_csv(get_edit_text(ctx->edit_excluded_apps)));

                    ctx->settings.set_layout_pair(layouts[static_cast<std::size_t>(first_idx)].handle,
                                                  layouts[static_cast<std::size_t>(second_idx)].handle);

                    ctx->engine.set_layout_pair(ctx->settings.first_layout(), ctx->settings.second_layout());
                    ctx->engine.set_enabled(was_enabled);
                }
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDC_BTN_CANCEL || id == IDCANCEL) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (g_dlg_ctx) {
                if (g_dlg_ctx->font) {
                    DeleteObject(g_dlg_ctx->font);
                    g_dlg_ctx->font = nullptr;
                }
                g_dlg_ctx->closed = true;
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

void SettingsDialog::show(HWND parent, HINSTANCE instance, Engine& engine, Settings& settings) noexcept {
    if (g_dlg_ctx && g_dlg_ctx->hwnd && IsWindow(g_dlg_ctx->hwnd)) {
        ShowWindow(g_dlg_ctx->hwnd, SW_RESTORE);
        SetForegroundWindow(g_dlg_ctx->hwnd);
        return;
    }

    DialogContext ctx{engine, settings};
    g_dlg_ctx = &ctx;

    const wchar_t class_name[] = L"RuSwitcher.SettingsDialog";
    WNDCLASSW wc{};
    wc.lpfnWndProc = dialog_proc;
    wc.hInstance = instance;
    wc.lpszClassName = class_name;
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    const int width = 486;
    const int height = 674;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;

    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, class_name,
                                L"Настройки RuSwitcher",
                                WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                x, y, width, height, parent, nullptr, instance, nullptr);
    if (!hwnd) return;

    EnableWindow(parent, FALSE);
    SetForegroundWindow(hwnd);

    MSG msg{};
    while (!ctx.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (msg.message == WM_QUIT) {
        PostQuitMessage(static_cast<int>(msg.wParam));
    }

    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    g_dlg_ctx = nullptr;
    UnregisterClassW(class_name, instance);
}

}  // namespace ruswitcher
