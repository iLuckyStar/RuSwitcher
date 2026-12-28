#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "keystroke_buffer.h"

namespace ruswitcher {

enum class TriggerKey : uint32_t {
    CtrlDoubleTap = 0,
    ShiftDoubleTap = 1,
    AltDoubleTap = 2,
    CapsLock = 3,
    PauseBreak = 4
};

enum class SwitchKey : uint32_t {
    Off = 0,
    CapsLock = 1,
    ShiftDoubleTap = 2,
    CtrlDoubleTap = 3,
    AltDoubleTap = 4,
    PauseBreak = 5
};

enum class CaseKey : uint32_t {
    Off = 0,
    PauseBreak = 1,
    ShiftDoubleTap = 2,
    CtrlDoubleTap = 3,
    AltDoubleTap = 4
};

enum class ShortWordMode : uint32_t {
    Off = 0,
    PreviousWords = 1,
    NeighborWords = 2
};

enum class AppLayoutRule : uint8_t {
    None = 0,
    First = 1,
    Second = 2
};

struct LayoutChoice {
    HKL handle{};
    std::wstring name;
};

class Settings {
public:
    Settings() noexcept;

    bool enabled() const noexcept { return enabled_; }
    void set_enabled(bool value) noexcept;

    bool allow_injected_input() const noexcept { return allow_injected_input_; }
    void set_allow_injected_input(bool value) noexcept;

    bool compatibility_input() const noexcept { return compatibility_input_; }
    void set_compatibility_input(bool value) noexcept;

    TriggerKey trigger() const noexcept { return trigger_; }
    void set_trigger(TriggerKey value) noexcept;

    SwitchKey switch_hotkey() const noexcept { return switch_hotkey_; }
    void set_switch_hotkey(SwitchKey value) noexcept;

    CaseKey case_hotkey() const noexcept { return case_hotkey_; }
    void set_case_hotkey(CaseKey value) noexcept;

    HKL first_layout() const noexcept { return first_layout_; }
    HKL second_layout() const noexcept { return second_layout_; }
    void set_first_layout(HKL value) noexcept;
    void set_second_layout(HKL value) noexcept;
    bool set_layout_pair(HKL first, HKL second) noexcept;

    static bool valid_layout_pair(HKL first, HKL second,
                                  const std::vector<LayoutChoice>& layouts) noexcept;
    static constexpr bool valid_trigger(TriggerKey value) noexcept {
        return static_cast<uint32_t>(value) <= static_cast<uint32_t>(TriggerKey::PauseBreak);
    }
    static constexpr bool valid_switch_key(SwitchKey value) noexcept {
        return static_cast<uint32_t>(value) <= static_cast<uint32_t>(SwitchKey::PauseBreak);
    }
    static constexpr bool valid_case_key(CaseKey value) noexcept {
        return static_cast<uint32_t>(value) <= static_cast<uint32_t>(CaseKey::AltDoubleTap);
    }
    static constexpr bool valid_scope(ConversionScope value) noexcept {
        return static_cast<uint32_t>(value) <= static_cast<uint32_t>(ConversionScope::SystemLine);
    }
    static constexpr bool valid_short_word_mode(ShortWordMode value) noexcept {
        return static_cast<uint32_t>(value) <= static_cast<uint32_t>(ShortWordMode::NeighborWords);
    }

    bool fix_two_caps() const noexcept { return fix_two_caps_; }
    void set_fix_two_caps(bool value) noexcept;

    bool fix_numbers() const noexcept { return fix_numbers_; }
    void set_fix_numbers(bool value) noexcept;

    bool auto_convert() const noexcept { return auto_convert_; }
    void set_auto_convert(bool value) noexcept;

    bool instant_convert() const noexcept { return instant_convert_; }
    void set_instant_convert(bool value) noexcept;

    ShortWordMode short_word_mode() const noexcept { return short_word_mode_; }
    void set_short_word_mode(ShortWordMode value) noexcept;

    ConversionScope conversion_scope() const noexcept { return conversion_scope_; }
    void set_conversion_scope(ConversionScope value) noexcept;

    bool convert_whole_line() const noexcept { return conversion_scope_ != ConversionScope::Word; }
    void set_convert_whole_line(bool value) noexcept;

    bool sound_on_switch() const noexcept { return sound_on_switch_; }
    void set_sound_on_switch(bool value) noexcept;

    bool word_end_enter_tab() const noexcept { return word_end_enter_tab_; }
    void set_word_end_enter_tab(bool value) noexcept;

    bool per_app_layout() const noexcept { return per_app_layout_; }
    void set_per_app_layout(bool value) noexcept;

    bool auto_in_code_editors() const noexcept { return auto_in_code_editors_; }
    void set_auto_in_code_editors(bool value) noexcept;

    bool tray_layout_badge() const noexcept { return tray_layout_badge_; }
    void set_tray_layout_badge(bool value) noexcept;

    bool diagnostic_log() const noexcept { return diagnostic_log_; }
    void set_diagnostic_log(bool value) noexcept;

    bool check_updates() const noexcept { return check_updates_; }
    void set_check_updates(bool value) noexcept;

    // Explicit per-app default layout rules (HKCU\Software\RuSwitcher\AppDefaultLayouts REG_MULTI_SZ: "proc.exe=1|2")
    AppLayoutRule app_default_layout(std::wstring_view process_name) const noexcept;
    void set_app_default_layout(std::wstring_view process_name, AppLayoutRule rule) noexcept;
    HKL resolve_app_default_layout(std::wstring_view process_name) const noexcept;
    const std::unordered_map<std::wstring, AppLayoutRule>& app_default_layouts() const noexcept {
        return app_default_layouts_;
    }

    // User word exceptions (HKCU\Software\RuSwitcher\NeverConvert REG_MULTI_SZ)
    const std::vector<std::wstring>& never_convert() const noexcept { return never_convert_; }
    void set_never_convert(std::vector<std::wstring> words) noexcept;
    bool add_never_convert(std::wstring_view word) noexcept;
    bool is_never_convert(std::wstring_view word) const noexcept;
    bool is_never_convert_prefix(std::wstring_view prefix) const noexcept;

    // User excluded applications for auto/instant conversion (lowercase exe names)
    const std::vector<std::wstring>& excluded_apps() const noexcept { return excluded_apps_; }
    void set_excluded_apps(std::vector<std::wstring> apps) noexcept;
    bool toggle_excluded_app(std::wstring_view process_name) noexcept;
    bool is_excluded_app(std::wstring_view process_name) const noexcept;

    const std::vector<LayoutChoice>& layouts() const noexcept { return layouts_; }

    bool autostart_enabled() const noexcept;
    bool set_autostart(bool enabled) noexcept;

    static const wchar_t* trigger_name(TriggerKey key) noexcept;
    static const wchar_t* switch_name(SwitchKey key) noexcept;
    static const wchar_t* case_name(CaseKey key) noexcept;

    // Helper: check if two hotkeys collide on the same physical key.
    static bool hotkeys_conflict(TriggerKey trigger, SwitchKey sw, CaseKey cs) noexcept;

private:
    std::vector<LayoutChoice> layouts_;
    bool enabled_{true};
    bool allow_injected_input_{false};
    bool compatibility_input_{true};
    TriggerKey trigger_{TriggerKey::CtrlDoubleTap};
    SwitchKey switch_hotkey_{SwitchKey::CapsLock};
    CaseKey case_hotkey_{CaseKey::Off};
    HKL first_layout_{};
    HKL second_layout_{};
    bool fix_two_caps_{true};
    bool fix_numbers_{true};
    bool auto_convert_{true};
    bool instant_convert_{false};
    ShortWordMode short_word_mode_{ShortWordMode::NeighborWords};
    ConversionScope conversion_scope_{ConversionScope::Word};
    bool sound_on_switch_{false};
    bool word_end_enter_tab_{true};
    bool per_app_layout_{true};
    bool auto_in_code_editors_{false};
    bool tray_layout_badge_{true};
    bool diagnostic_log_{false};
    bool check_updates_{true};
    std::vector<std::wstring> never_convert_;
    std::vector<std::wstring> excluded_apps_;
    std::unordered_map<std::wstring, AppLayoutRule> app_default_layouts_;

    void save_layout(const wchar_t* name, HKL value) noexcept;
    void save_bool(const wchar_t* name, bool value) noexcept;
    void save_dword(const wchar_t* name, DWORD value) noexcept;
    void save_multi_sz(const wchar_t* name, const std::vector<std::wstring>& items) noexcept;
};

}  // namespace ruswitcher
