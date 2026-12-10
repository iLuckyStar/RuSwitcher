#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace ruswitcher {

struct InputTarget {
    HWND foreground{};
    HWND focused{};
    DWORD thread{};  // Focused input thread (may differ from foreground thread in Win11 Notepad / UWP).
    HKL layout{};
};

void sleep_precise_ms(DWORD ms) noexcept;

InputTarget capture_input_target() noexcept;
bool input_target_matches(const InputTarget& target) noexcept;
bool physical_modifiers_down() noexcept;
bool safe_input_target(const InputTarget& target) noexcept;
bool is_protected_foreground() noexcept;

void start_input_protection() noexcept;
void stop_input_protection() noexcept;
void request_input_protection(const InputTarget& target) noexcept;
bool protection_refresh_pending(const InputTarget& target) noexcept;
void invalidate_input_protection() noexcept;
std::uint64_t input_protection_generation() noexcept;
std::uint64_t confirmed_input_focus_generation() noexcept;

#ifdef RUSWITCHER_DESKTOP_TEST
void set_desktop_test_process(DWORD process, HWND foreground = nullptr, HWND focused = nullptr) noexcept;
#endif

bool is_password_manager(std::wstring_view process_name) noexcept;
bool is_terminal_process(std::wstring_view process_name) noexcept;
bool is_terminal_window(HWND window) noexcept;
bool is_code_editor(std::wstring_view process_name) noexcept;
bool is_remote_desktop_process(std::wstring_view process_name) noexcept;
bool is_browser_process(std::wstring_view process_name) noexcept;
bool is_winui_notepad(std::wstring_view process_name, HWND focused) noexcept;
bool is_fullscreen_game(HWND foreground) noexcept;

// Policy for automatic conversion (word-end & instant):
// Password managers, terminals, remote desktop, and (by default) code editors are denied.
// Manual conversion and direct layout switching remain enabled everywhere except password managers/fields.
bool is_auto_convert_denied(std::wstring_view process_name, bool allow_in_code_editors = false) noexcept;
bool is_denied_process(std::wstring_view process_name) noexcept;

// VS Code / VSCodium / JetBrains / Sublime copy the entire current line (ending in \n or \r\n)
// when Ctrl+C is pressed without a selection. Detect and reject single-line auto-copies.
bool is_copied_whole_line(std::wstring_view text) noexcept;

// Fast timeout-bounded UIA helpers (called on main thread only when an action/conversion fires):
enum class UiaSelectionState { Unknown, Empty, HasSelection };

bool is_focused_xterm_terminal(HWND foreground) noexcept;
UiaSelectionState probe_uia_selection_state() noexcept;
bool probe_focused_field_empty() noexcept;

struct BrowserAutocompleteHint {
    bool send_forward_delete{false};
};
BrowserAutocompleteHint probe_browser_autocomplete(HWND foreground,
                                                   std::wstring_view expected_before_caret) noexcept;

std::wstring get_window_process_name(HWND window) noexcept;

}  // namespace ruswitcher
