#include "settings.h"

#include "diagnostics.h"

#include <algorithm>
#include <vector>

namespace ruswitcher {
namespace {

constexpr wchar_t kSettingsKey[] = L"Software\\RuSwitcher";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"RuSwitcher";

HKEY open_settings(REGSAM access) noexcept {
    HKEY key{};
    if (access == KEY_QUERY_VALUE) {
        return RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, access, &key) == ERROR_SUCCESS
                   ? key
                   : nullptr;
    }
    return RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, access, nullptr,
                           &key, nullptr) == ERROR_SUCCESS
               ? key
               : nullptr;
}

ULONG_PTR read_layout(HKEY key, const wchar_t* name) noexcept {
    ULONGLONG value{};
    DWORD type{};
    DWORD size = sizeof(value);
    return RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) ==
                   ERROR_SUCCESS &&
               type == REG_QWORD && size == sizeof(value)
               ? static_cast<ULONG_PTR>(value)
               : 0;
}

bool read_bool(HKEY key, const wchar_t* name, bool default_val) noexcept {
    DWORD value = default_val ? 1 : 0;
    DWORD type{};
    DWORD size = sizeof(value);
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) ==
            ERROR_SUCCESS &&
        type == REG_DWORD && size == sizeof(value) && value <= 1) {
        return value != 0;
    }
    return default_val;
}

DWORD read_dword(HKEY key, const wchar_t* name, DWORD default_val, bool* found = nullptr) noexcept {
    DWORD value = default_val;
    DWORD type{};
    DWORD size = sizeof(value);
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) ==
            ERROR_SUCCESS &&
        type == REG_DWORD && size == sizeof(value)) {
        if (found) *found = true;
        return value;
    }
    return default_val;
}

std::wstring normalize_token(std::wstring_view raw) {
    while (!raw.empty() && (raw.front() == L' ' || raw.front() == L'\t' || raw.front() == L'\r' || raw.front() == L'\n'))
        raw.remove_prefix(1);
    while (!raw.empty() && (raw.back() == L' ' || raw.back() == L'\t' || raw.back() == L'\r' || raw.back() == L'\n'))
        raw.remove_suffix(1);
    std::wstring result(raw);
    if (!result.empty()) {
        CharLowerBuffW(result.data(), static_cast<DWORD>(result.size()));
    }
    return result;
}

std::vector<std::wstring> read_multi_sz(HKEY key, const wchar_t* name) noexcept {
    std::vector<std::wstring> result;
    DWORD type{};
    DWORD bytes{};
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes < sizeof(wchar_t)) {
        return result;
    }
    if (type != REG_MULTI_SZ && type != REG_SZ) return result;
    try {
        std::vector<wchar_t> buffer(bytes / sizeof(wchar_t) + 2, L'\0');
        if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buffer.data()), &bytes) != ERROR_SUCCESS) {
            return result;
        }
        const wchar_t* p = buffer.data();
        const wchar_t* end = buffer.data() + bytes / sizeof(wchar_t);
        if (type == REG_SZ) {
            std::wstring_view full(p, wcsnlen(p, static_cast<std::size_t>(end - p)));
            std::size_t pos = 0;
            while (pos < full.size()) {
                std::size_t sep = full.find_first_of(L";,\n", pos);
                if (sep == std::wstring_view::npos) sep = full.size();
                auto item = normalize_token(full.substr(pos, sep - pos));
                if (!item.empty() && std::find(result.begin(), result.end(), item) == result.end())
                    result.push_back(std::move(item));
                pos = sep + 1;
            }
            return result;
        }
        while (p < end && *p != L'\0') {
            const std::size_t len = wcsnlen(p, static_cast<std::size_t>(end - p));
            auto item = normalize_token(std::wstring_view(p, len));
            if (!item.empty() && std::find(result.begin(), result.end(), item) == result.end())
                result.push_back(std::move(item));
            p += len + 1;
        }
    } catch (...) {}
    return result;
}

HKL match_layout(ULONG_PTR saved, const std::vector<LayoutChoice>& layouts) noexcept {
    if (!saved) return nullptr;
    for (const auto& layout : layouts) {
        const ULONG_PTR raw = reinterpret_cast<ULONG_PTR>(layout.handle);
        if (raw == saved || static_cast<DWORD>(raw) == static_cast<DWORD>(saved))
            return layout.handle;
    }
    return nullptr;
}

std::wstring layout_name(HKL layout) {
    const LANGID language = LOWORD(reinterpret_cast<ULONG_PTR>(layout));
    wchar_t locale_name[LOCALE_NAME_MAX_LENGTH]{};
    wchar_t display_name[128]{};
    if (LCIDToLocaleName(MAKELCID(language, SORT_DEFAULT), locale_name,
                         LOCALE_NAME_MAX_LENGTH, 0) &&
        GetLocaleInfoEx(locale_name, LOCALE_SLOCALIZEDDISPLAYNAME, display_name,
                        static_cast<int>(std::size(display_name))))
        return display_name;
    return L"Keyboard layout";
}

int key_slot(TriggerKey k) noexcept {
    switch (k) {
        case TriggerKey::CtrlDoubleTap: return 1;
        case TriggerKey::ShiftDoubleTap: return 2;
        case TriggerKey::AltDoubleTap: return 3;
        case TriggerKey::CapsLock: return 4;
        case TriggerKey::PauseBreak: return 5;
        default: return 0;
    }
}

int key_slot(SwitchKey k) noexcept {
    switch (k) {
        case SwitchKey::CtrlDoubleTap: return 1;
        case SwitchKey::ShiftDoubleTap: return 2;
        case SwitchKey::AltDoubleTap: return 3;
        case SwitchKey::CapsLock: return 4;
        case SwitchKey::PauseBreak: return 5;
        default: return 0;
    }
}

int key_slot(CaseKey k) noexcept {
    switch (k) {
        case CaseKey::CtrlDoubleTap: return 1;
        case CaseKey::ShiftDoubleTap: return 2;
        case CaseKey::AltDoubleTap: return 3;
        case CaseKey::PauseBreak: return 5;
        default: return 0;
    }
}

}  // namespace

const wchar_t* Settings::trigger_name(TriggerKey key) noexcept {
    switch (key) {
        case TriggerKey::CtrlDoubleTap: return L"Двойной Ctrl";
        case TriggerKey::ShiftDoubleTap: return L"Двойной Shift";
        case TriggerKey::AltDoubleTap: return L"Двойной Alt";
        case TriggerKey::CapsLock: return L"Caps Lock";
        case TriggerKey::PauseBreak: return L"Pause / Break";
        default: return L"Неизвестно";
    }
}

const wchar_t* Settings::switch_name(SwitchKey key) noexcept {
    switch (key) {
        case SwitchKey::Off: return L"Выключено";
        case SwitchKey::CapsLock: return L"Caps Lock (RU ↔ EN)";
        case SwitchKey::ShiftDoubleTap: return L"Двойной Shift";
        case SwitchKey::CtrlDoubleTap: return L"Двойной Ctrl";
        case SwitchKey::AltDoubleTap: return L"Двойной Alt";
        case SwitchKey::PauseBreak: return L"Pause / Break";
        default: return L"Выключено";
    }
}

const wchar_t* Settings::case_name(CaseKey key) noexcept {
    switch (key) {
        case CaseKey::Off: return L"Выключено";
        case CaseKey::PauseBreak: return L"Pause / Break";
        case CaseKey::ShiftDoubleTap: return L"Двойной Shift";
        case CaseKey::CtrlDoubleTap: return L"Двойной Ctrl";
        case CaseKey::AltDoubleTap: return L"Двойной Alt";
        default: return L"Выключено";
    }
}

bool Settings::hotkeys_conflict(TriggerKey trigger, SwitchKey sw, CaseKey cs) noexcept {
    const int t = key_slot(trigger);
    const int s = key_slot(sw);
    const int c = key_slot(cs);
    if (s != 0 && s == t) return true;
    if (c != 0 && (c == t || c == s)) return true;
    return false;
}

Settings::Settings() noexcept {
    const int count = GetKeyboardLayoutList(0, nullptr);
    if (count > 0) {
        std::vector<HKL> handles(static_cast<std::size_t>(count));
        const int actual = GetKeyboardLayoutList(count, handles.data());
        for (int index = 0; index < actual; ++index)
            layouts_.push_back({handles[static_cast<std::size_t>(index)],
                                layout_name(handles[static_cast<std::size_t>(index)])});
    }

#ifdef RUSWITCHER_DESKTOP_TEST
    HKEY key = nullptr;
#else
    HKEY key = open_settings(KEY_QUERY_VALUE);
#endif
    ULONG_PTR saved_first{};
    ULONG_PTR saved_second{};
    if (key) {
        enabled_ = read_bool(key, L"Enabled", enabled_);
        allow_injected_input_ = read_bool(key, L"AllowInjectedInput", allow_injected_input_);
        compatibility_input_ = read_bool(key, L"CompatibilityInput", compatibility_input_);
        const auto trigger = static_cast<TriggerKey>(read_dword(key, L"Trigger", static_cast<DWORD>(trigger_)));
        const auto switch_key = static_cast<SwitchKey>(read_dword(key, L"SwitchHotkey", static_cast<DWORD>(switch_hotkey_)));
        const auto case_key = static_cast<CaseKey>(read_dword(key, L"CaseHotkey", static_cast<DWORD>(case_hotkey_)));
        if (valid_trigger(trigger)) trigger_ = trigger;
        if (valid_switch_key(switch_key)) switch_hotkey_ = switch_key;
        if (valid_case_key(case_key)) case_hotkey_ = case_key;
        fix_two_caps_ = read_bool(key, L"FixTwoCaps", fix_two_caps_);
        fix_numbers_ = read_bool(key, L"FixNumbers", fix_numbers_);
        auto_convert_ = read_bool(key, L"AutoConvert", auto_convert_);
        instant_convert_ = read_bool(key, L"InstantConvert", instant_convert_);
        const auto short_word_mode = static_cast<ShortWordMode>(
            read_dword(key, L"ShortWordMode", static_cast<DWORD>(ShortWordMode::NeighborWords)));
        if (valid_short_word_mode(short_word_mode)) short_word_mode_ = short_word_mode;
        bool scope_found = false;
        const auto scope = static_cast<ConversionScope>(read_dword(key, L"ConversionScope", 0, &scope_found));
        if (scope_found) {
            if (valid_scope(scope)) conversion_scope_ = scope;
        } else {
            const bool whole_line = read_bool(key, L"ConvertWholeLine", false);
            conversion_scope_ = whole_line ? ConversionScope::Phrase : ConversionScope::Word;
        }
        sound_on_switch_ = read_bool(key, L"SoundOnSwitch", sound_on_switch_);
        word_end_enter_tab_ = read_bool(key, L"WordEndEnterTab", word_end_enter_tab_);
        per_app_layout_ = read_bool(key, L"PerAppLayout", per_app_layout_);
        auto_in_code_editors_ = read_bool(key, L"AutoInCodeEditors", auto_in_code_editors_);
        tray_layout_badge_ = read_bool(key, L"TrayLayoutBadge", tray_layout_badge_);
        diagnostic_log_ = read_bool(key, L"DiagnosticLog", diagnostic_log_);
        check_updates_ = read_bool(key, L"CheckUpdates", check_updates_);
        never_convert_ = read_multi_sz(key, L"NeverConvert");
        excluded_apps_ = read_multi_sz(key, L"ExcludedApps");
        for (const auto& entry : read_multi_sz(key, L"AppDefaultLayouts")) {
            const auto eq = entry.find(L'=');
            if (eq == std::wstring::npos || eq == 0 || eq + 1 >= entry.size()) continue;
            const std::wstring proc = normalize_token(std::wstring_view(entry).substr(0, eq));
            const std::wstring val = normalize_token(std::wstring_view(entry).substr(eq + 1));
            if (proc.empty()) continue;
            if (val == L"1" || val == L"first") {
                app_default_layouts_[proc] = AppLayoutRule::First;
            } else if (val == L"2" || val == L"second") {
                app_default_layouts_[proc] = AppLayoutRule::Second;
            }
        }
        saved_first = read_layout(key, L"FirstLayout");
        saved_second = read_layout(key, L"SecondLayout");
        RegCloseKey(key);
    }

#ifndef _DEBUG
    set_diagnostics_enabled(diagnostic_log_);
#endif

    first_layout_ = match_layout(saved_first, layouts_);
    second_layout_ = match_layout(saved_second, layouts_);
    if (!first_layout_) {
        for (const auto& layout : layouts_)
            if (PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout.handle))) == LANG_ENGLISH) {
                first_layout_ = layout.handle;
                break;
            }
    }
    if (!first_layout_ && !layouts_.empty()) first_layout_ = layouts_[0].handle;
    if (!valid_layout_pair(first_layout_, second_layout_, layouts_)) second_layout_ = nullptr;
    if (!second_layout_) {
        for (const auto& layout : layouts_)
            if (layout.handle != first_layout_ &&
                PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout.handle))) == LANG_RUSSIAN) {
                second_layout_ = layout.handle;
                break;
            }
    }
    if (!second_layout_)
        for (const auto& layout : layouts_)
            if (layout.handle != first_layout_) {
                second_layout_ = layout.handle;
                break;
            }
}

void Settings::save_bool(const wchar_t* name, bool value) noexcept {
    save_dword(name, value ? 1 : 0);
}

void Settings::save_dword(const wchar_t* name, DWORD value) noexcept {
    HKEY key = open_settings(KEY_SET_VALUE);
    if (!key) return;
    RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

void Settings::save_multi_sz(const wchar_t* name, const std::vector<std::wstring>& items) noexcept {
    HKEY key = open_settings(KEY_SET_VALUE);
    if (!key) return;
    try {
        std::vector<wchar_t> blob;
        for (const auto& item : items) {
            if (item.empty()) continue;
            blob.insert(blob.end(), item.begin(), item.end());
            blob.push_back(L'\0');
        }
        blob.push_back(L'\0');
        if (blob.size() == 1) blob.push_back(L'\0');
        RegSetValueExW(key, name, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(blob.data()),
                       static_cast<DWORD>(blob.size() * sizeof(wchar_t)));
    } catch (...) {}
    RegCloseKey(key);
}

void Settings::set_enabled(bool value) noexcept {
    enabled_ = value;
    save_bool(L"Enabled", value);
}

void Settings::set_allow_injected_input(bool value) noexcept {
    allow_injected_input_ = value;
    save_bool(L"AllowInjectedInput", value);
}

void Settings::set_compatibility_input(bool value) noexcept {
    compatibility_input_ = value;
    save_bool(L"CompatibilityInput", value);
}

void Settings::set_trigger(TriggerKey value) noexcept {
    if (!valid_trigger(value)) return;
    trigger_ = value;
    save_dword(L"Trigger", static_cast<DWORD>(value));
}

void Settings::set_switch_hotkey(SwitchKey value) noexcept {
    if (!valid_switch_key(value)) return;
    switch_hotkey_ = value;
    save_dword(L"SwitchHotkey", static_cast<DWORD>(value));
}

void Settings::set_case_hotkey(CaseKey value) noexcept {
    if (!valid_case_key(value)) return;
    case_hotkey_ = value;
    save_dword(L"CaseHotkey", static_cast<DWORD>(value));
}

void Settings::set_fix_two_caps(bool value) noexcept {
    fix_two_caps_ = value;
    save_bool(L"FixTwoCaps", value);
}

void Settings::set_fix_numbers(bool value) noexcept {
    fix_numbers_ = value;
    save_bool(L"FixNumbers", value);
}

void Settings::set_auto_convert(bool value) noexcept {
    auto_convert_ = value;
    save_bool(L"AutoConvert", value);
}

void Settings::set_instant_convert(bool value) noexcept {
    instant_convert_ = value;
    save_bool(L"InstantConvert", value);
}

void Settings::set_short_word_mode(ShortWordMode value) noexcept {
    if (!valid_short_word_mode(value)) return;
    short_word_mode_ = value;
    save_dword(L"ShortWordMode", static_cast<DWORD>(value));
}

void Settings::set_conversion_scope(ConversionScope value) noexcept {
    if (!valid_scope(value)) return;
    conversion_scope_ = value;
    save_dword(L"ConversionScope", static_cast<DWORD>(value));
    save_bool(L"ConvertWholeLine", value != ConversionScope::Word);
}

void Settings::set_convert_whole_line(bool value) noexcept {
    set_conversion_scope(value ? ConversionScope::Phrase : ConversionScope::Word);
}

void Settings::set_sound_on_switch(bool value) noexcept {
    sound_on_switch_ = value;
    save_bool(L"SoundOnSwitch", value);
}

void Settings::set_word_end_enter_tab(bool value) noexcept {
    word_end_enter_tab_ = value;
    save_bool(L"WordEndEnterTab", value);
}

void Settings::set_per_app_layout(bool value) noexcept {
    per_app_layout_ = value;
    save_bool(L"PerAppLayout", value);
}

void Settings::set_auto_in_code_editors(bool value) noexcept {
    auto_in_code_editors_ = value;
    save_bool(L"AutoInCodeEditors", value);
}

void Settings::set_tray_layout_badge(bool value) noexcept {
    tray_layout_badge_ = value;
    save_bool(L"TrayLayoutBadge", value);
}

void Settings::set_diagnostic_log(bool value) noexcept {
    diagnostic_log_ = value;
    save_bool(L"DiagnosticLog", value);
    set_diagnostics_enabled(value);
}

void Settings::set_never_convert(std::vector<std::wstring> words) noexcept {
    try {
        std::vector<std::wstring> cleaned;
        for (const auto& w : words) {
            auto norm = normalize_token(w);
            if (!norm.empty() && std::find(cleaned.begin(), cleaned.end(), norm) == cleaned.end())
                cleaned.push_back(std::move(norm));
        }
        never_convert_ = std::move(cleaned);
        save_multi_sz(L"NeverConvert", never_convert_);
    } catch (...) {}
}

bool Settings::add_never_convert(std::wstring_view word) noexcept {
    try {
        auto norm = normalize_token(word);
        if (norm.empty()) return false;
        if (std::find(never_convert_.begin(), never_convert_.end(), norm) != never_convert_.end())
            return false;
        never_convert_.push_back(std::move(norm));
        save_multi_sz(L"NeverConvert", never_convert_);
        return true;
    } catch (...) {
        return false;
    }
}

bool Settings::is_never_convert(std::wstring_view word) const noexcept {
    if (word.empty() || never_convert_.empty()) return false;
    try {
        auto norm = normalize_token(word);
        return std::find(never_convert_.begin(), never_convert_.end(), norm) != never_convert_.end();
    } catch (...) {
        return false;
    }
}

bool Settings::is_never_convert_prefix(std::wstring_view prefix) const noexcept {
    if (prefix.empty() || never_convert_.empty()) return false;
    try {
        auto norm = normalize_token(prefix);
        if (norm.empty()) return false;
        for (const auto& item : never_convert_) {
            if (item.size() >= norm.size() && item.compare(0, norm.size(), norm) == 0) return true;
        }
    } catch (...) {}
    return false;
}

void Settings::set_excluded_apps(std::vector<std::wstring> apps) noexcept {
    try {
        std::vector<std::wstring> cleaned;
        for (const auto& a : apps) {
            auto norm = normalize_token(a);
            if (!norm.empty() && std::find(cleaned.begin(), cleaned.end(), norm) == cleaned.end())
                cleaned.push_back(std::move(norm));
        }
        excluded_apps_ = std::move(cleaned);
        save_multi_sz(L"ExcludedApps", excluded_apps_);
    } catch (...) {}
}

bool Settings::toggle_excluded_app(std::wstring_view process_name) noexcept {
    try {
        auto norm = normalize_token(process_name);
        if (norm.empty()) return false;
        auto it = std::find(excluded_apps_.begin(), excluded_apps_.end(), norm);
        bool added = false;
        if (it != excluded_apps_.end()) {
            excluded_apps_.erase(it);
        } else {
            excluded_apps_.push_back(std::move(norm));
            added = true;
        }
        save_multi_sz(L"ExcludedApps", excluded_apps_);
        return added;
    } catch (...) {
        return false;
    }
}

bool Settings::is_excluded_app(std::wstring_view process_name) const noexcept {
    if (process_name.empty() || excluded_apps_.empty()) return false;
    try {
        auto norm = normalize_token(process_name);
        return std::find(excluded_apps_.begin(), excluded_apps_.end(), norm) != excluded_apps_.end();
    } catch (...) {
        return false;
    }
}

void Settings::set_check_updates(bool value) noexcept {
    check_updates_ = value;
    save_bool(L"CheckUpdates", value);
}

AppLayoutRule Settings::app_default_layout(std::wstring_view process_name) const noexcept {
    if (process_name.empty() || app_default_layouts_.empty()) return AppLayoutRule::None;
    try {
        const auto norm = normalize_token(process_name);
        auto it = app_default_layouts_.find(norm);
        return it != app_default_layouts_.end() ? it->second : AppLayoutRule::None;
    } catch (...) {
        return AppLayoutRule::None;
    }
}

void Settings::set_app_default_layout(std::wstring_view process_name, AppLayoutRule rule) noexcept {
    if (process_name.empty()) return;
    try {
        const auto norm = normalize_token(process_name);
        if (norm.empty()) return;
        if (rule == AppLayoutRule::None) {
            app_default_layouts_.erase(norm);
        } else {
            app_default_layouts_[norm] = rule;
        }
        std::vector<std::wstring> items;
        items.reserve(app_default_layouts_.size());
        for (const auto& [proc, r] : app_default_layouts_) {
            if (r == AppLayoutRule::First) items.push_back(proc + L"=1");
            else if (r == AppLayoutRule::Second) items.push_back(proc + L"=2");
        }
        std::sort(items.begin(), items.end());
        save_multi_sz(L"AppDefaultLayouts", items);
    } catch (...) {}
}

HKL Settings::resolve_app_default_layout(std::wstring_view process_name) const noexcept {
    switch (app_default_layout(process_name)) {
        case AppLayoutRule::First:
            return first_layout_;
        case AppLayoutRule::Second:
            return second_layout_;
        default:
            return nullptr;
    }
}

void Settings::save_layout(const wchar_t* name, HKL value) noexcept {
    HKEY key = open_settings(KEY_SET_VALUE);
    if (!key) return;
    const ULONGLONG stored = reinterpret_cast<ULONG_PTR>(value);
    RegSetValueExW(key, name, 0, REG_QWORD, reinterpret_cast<const BYTE*>(&stored),
                   sizeof(stored));
    RegCloseKey(key);
}

bool Settings::valid_layout_pair(HKL first, HKL second,
                                 const std::vector<LayoutChoice>& layouts) noexcept {
    if (!first || !second || first == second) return false;
    bool found_first = false;
    bool found_second = false;
    for (const auto& layout : layouts) {
        found_first = found_first || layout.handle == first;
        found_second = found_second || layout.handle == second;
    }
    return found_first && found_second;
}

bool Settings::set_layout_pair(HKL first, HKL second) noexcept {
    if (!valid_layout_pair(first, second, layouts_)) return false;
    first_layout_ = first;
    second_layout_ = second;
    save_layout(L"FirstLayout", first);
    save_layout(L"SecondLayout", second);
    return true;
}

void Settings::set_first_layout(HKL value) noexcept {
    if (!valid_layout_pair(value, second_layout_, layouts_)) return;
    first_layout_ = value;
    save_layout(L"FirstLayout", value);
}

void Settings::set_second_layout(HKL value) noexcept {
    if (!valid_layout_pair(first_layout_, value, layouts_)) return;
    second_layout_ = value;
    save_layout(L"SecondLayout", value);
}

bool Settings::autostart_enabled() const noexcept {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD size{};
    const bool exists = RegQueryValueExW(key, kRunValue, nullptr, nullptr, nullptr, &size) ==
                        ERROR_SUCCESS;
    RegCloseKey(key);
    return exists;
}

bool Settings::set_autostart(bool enabled) noexcept {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return false;
    LONG result{};
    if (enabled) {
        wchar_t path[MAX_PATH]{};
        if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) {
            RegCloseKey(key);
            return false;
        }
        std::wstring command = L"\"" + std::wstring(path) + L"\"";
        result = RegSetValueExW(key, kRunValue, 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(command.c_str()),
                                static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        result = RegDeleteValueW(key, kRunValue);
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

}  // namespace ruswitcher
