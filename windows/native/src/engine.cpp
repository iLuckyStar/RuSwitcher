#include "engine.h"

#include "brand_words.h"
#include "clipboard.h"
#include "diagnostics.h"
#include "dict.h"
#include "freq_dict.h"
#include "input_safety.h"
#include "instant_switch.h"
#include "keystroke_buffer.h"
#include "settings.h"
#include "text_fixes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cwctype>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ruswitcher {
namespace {

constexpr ULONG_PTR kInjectedMarker = 0x52555357;
constexpr ULONG_PTR kReplayMarker = 0x52555358;

constexpr UINT kTriggerMessage = WM_APP + 1;
constexpr UINT kBoundaryMessage = WM_APP + 3;
constexpr UINT kSwitchMessage = WM_APP + 4;
constexpr UINT kCaseMessage = WM_APP + 5;
constexpr UINT kLineMessage = WM_APP + 6;
constexpr UINT kInstantMessage = WM_APP + 7;
constexpr UINT kInputMessage = WM_APP + 8;
constexpr UINT kEmptyCheckMessage = WM_APP + 10;
constexpr UINT kReinstallHooksMessage = WM_APP + 20;

constexpr ULONGLONG kDoubleTapWindowMs = 450;
constexpr ULONGLONG kMaxTapHoldMs = 350;
constexpr ULONGLONG kMaxHoldKeysMs = 450;
constexpr ULONGLONG kEnterHoldFreshMs = 4000;
constexpr std::size_t kMaxBufferedLineKeys = 256;
constexpr std::size_t kPasteThresholdChars = 64;

bool is_control(DWORD vk) noexcept {
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL;
}

bool is_shift(DWORD vk) noexcept {
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT;
}

bool is_alt(DWORD vk) noexcept {
    return vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU;
}

bool is_boundary(DWORD vk) noexcept {
    return is_word_boundary(vk);
}

bool is_shell_window(HWND window) noexcept {
    if (!window || !IsWindow(window)) return true;
    wchar_t class_name[64]{};
    GetClassNameW(window, class_name, static_cast<int>(std::size(class_name)));
    if (lstrcmpW(class_name, L"Shell_TrayWnd") == 0 ||
        lstrcmpW(class_name, L"Shell_SecondaryTrayWnd") == 0 ||
        lstrcmpW(class_name, L"Progman") == 0 ||
        lstrcmpW(class_name, L"WorkerW") == 0 ||
        lstrcmpW(class_name, L"TrayNotifyWnd") == 0 ||
        lstrcmpW(class_name, L"NotifyIconOverflowWindow") == 0 ||
        lstrcmpW(class_name, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
        lstrcmpW(class_name, L"XamlExplorerHostIslandWindow") == 0 ||
        lstrcmpW(class_name, L"#32768") == 0) {
        return true;
    }
    const LONG ex_style = GetWindowLongW(window, GWL_EXSTYLE);
    if ((ex_style & WS_EX_TOOLWINDOW) != 0 && (ex_style & WS_EX_APPWINDOW) == 0) {
        return true;
    }
    return false;
}

bool useful_foreground(HWND window, HWND own_window) noexcept {
    if (!window || window == own_window || !IsWindow(window)) return false;
    DWORD process{};
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId()) return false;
    return !is_shell_window(window);
}

HWND get_previous_active_window(HWND own_window) noexcept {
    HWND hwnd = GetTopWindow(GetDesktopWindow());
    const DWORD own_pid = GetCurrentProcessId();
    while (hwnd) {
        if (hwnd != own_window && IsWindow(hwnd) && IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
            DWORD pid{};
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid != own_pid && !is_shell_window(hwnd)) {
                const int title_len = GetWindowTextLengthW(hwnd);
                const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
                if (title_len > 0 && (style & WS_VISIBLE) != 0) {
                    return hwnd;
                }
            }
        }
        hwnd = GetWindow(hwnd, GW_HWNDNEXT);
    }
    return nullptr;
}

bool restore_target_focus(HWND target, HWND own_window = nullptr) noexcept {
    if (!target || !IsWindow(target) || is_shell_window(target)) {
        target = get_previous_active_window(own_window);
        if (!target || !IsWindow(target)) return false;
    }

    HWND root = GetAncestor(target, GA_ROOT);
    if (!root) root = target;

    const HWND current_fore = GetForegroundWindow();
    if (current_fore == root || current_fore == target) return true;

    LockSetForegroundWindow(LSFW_UNLOCK);
    AllowSetForegroundWindow(ASFW_ANY);

    const DWORD current_tid = GetCurrentThreadId();
    const DWORD target_tid = GetWindowThreadProcessId(root, nullptr);
    const DWORD fore_tid = current_fore ? GetWindowThreadProcessId(current_fore, nullptr) : 0;

    if (fore_tid && fore_tid != current_tid) {
        AttachThreadInput(current_tid, fore_tid, TRUE);
    }
    if (target_tid && target_tid != current_tid) {
        AttachThreadInput(current_tid, target_tid, TRUE);
    }

    if (IsIconic(root)) {
        ShowWindow(root, SW_RESTORE);
    } else {
        ShowWindow(root, SW_SHOW);
    }

    BringWindowToTop(root);
    SetForegroundWindow(root);
    SetFocus(target);

    if (fore_tid && fore_tid != current_tid) {
        AttachThreadInput(current_tid, fore_tid, FALSE);
    }
    if (target_tid && target_tid != current_tid) {
        AttachThreadInput(current_tid, target_tid, FALSE);
    }

    for (int i = 0; i < 15; ++i) {
        const HWND active = GetForegroundWindow();
        if (active == root || active == target) return true;
        sleep_precise_ms(4);
    }
    return false;
}

HKL current_layout() noexcept {
    return capture_input_target().layout;
}

HKL first_other_layout(HKL current) noexcept {
    const int count = GetKeyboardLayoutList(0, nullptr);
    if (count <= 1) return nullptr;

    std::vector<HKL> layouts(static_cast<std::size_t>(count));
    const int copied = GetKeyboardLayoutList(count, layouts.data());
    for (int index = 0; index < copied; ++index) {
        if (layouts[static_cast<std::size_t>(index)] != current)
            return layouts[static_cast<std::size_t>(index)];
    }
    return nullptr;
}

bool translate_key(const TypedKey& key, HKL layout, wchar_t& character) noexcept {
    if (key.vk == VK_SPACE) {
        character = L' ';
        return true;
    }
    std::array<BYTE, 256> state{};
    if (key.shift) state[VK_SHIFT] = 0x80;
    if (key.caps) state[VK_CAPITAL] = 0x01;

    wchar_t output[8]{};
    const int length = ToUnicodeEx(key.vk, key.scan, state.data(), output,
                                   static_cast<int>(std::size(output)), 0x4, layout);
    if (length != 1 || (output[0] >= 0xD800 && output[0] <= 0xDFFF)) return false;
    character = output[0];
    return true;
}

bool translate_keys(const std::vector<TypedKey>& keys, std::size_t count, HKL layout,
                    std::wstring& text) {
    text.clear();
    text.reserve(count);
    for (std::size_t index = 0; index < count && index < keys.size(); ++index) {
        wchar_t character{};
        if (!translate_key(keys[index], layout, character)) return false;
        text.push_back(character);
    }
    return true;
}

std::wstring lower_copy(std::wstring_view text) {
    std::wstring out(text);
    if (!out.empty()) {
        CharLowerBuffW(out.data(), static_cast<DWORD>(out.size()));
    }
    return out;
}

INPUT key_input(WORD vk, WORD scan, DWORD flags, ULONG_PTR marker = kInjectedMarker) noexcept {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.wScan = scan;
    input.ki.dwFlags = flags;
    input.ki.dwExtraInfo = marker;
    return input;
}

bool is_classic_edit_class(HWND window) noexcept {
    if (!window || !IsWindow(window)) return false;
    wchar_t name[64]{};
    if (!GetClassNameW(window, name, static_cast<int>(std::size(name)))) return false;
    return _wcsicmp(name, L"Edit") == 0 ||
           _wcsicmp(name, L"RichEdit") == 0 ||
           _wcsicmp(name, L"RichEdit20W") == 0 ||
           _wcsicmp(name, L"RichEdit20A") == 0 ||
           _wcsicmp(name, L"RICHEDIT50W") == 0 ||
           _wcsicmp(name, L"RICHEDIT50A") == 0;
}

// Read Windows configured layout toggle hotkey ("1" = Left Alt+Shift, "2" = Left Ctrl+Shift).
int read_windows_layout_toggle_hotkey() noexcept {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Keyboard Layout\\Toggle", 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return 1;
    }
    wchar_t buf[16]{};
    DWORD size = sizeof(buf);
    DWORD type{};
    int result = 1;
    if (RegQueryValueExW(key, L"Hotkey", nullptr, &type, reinterpret_cast<BYTE*>(buf), &size) == ERROR_SUCCESS &&
        type == REG_SZ) {
        if (buf[0] == L'1') result = 1;       // Alt+Shift
        else if (buf[0] == L'2') result = 2;  // Ctrl+Shift
        else result = 0;                      // Disabled
    }
    RegCloseKey(key);
    return result;
}

bool wait_physical_modifiers_up(DWORD max_wait_ms = 60) noexcept {
    if (!physical_modifiers_down()) return true;
    const ULONGLONG deadline = GetTickCount64() + max_wait_ms;
    while (GetTickCount64() < deadline) {
        sleep_precise_ms(2);
        if (!physical_modifiers_down()) return true;
    }
    return !physical_modifiers_down();
}

// Multi-stage universal layout switcher (Win32, Win11 Notepad, UWP, Chromium, Electron, PowerShell, CMD, Windows Terminal).
bool switch_layout(HKL layout) noexcept {
    if (!layout) return false;
    const auto target = capture_input_target();
    if (!target.foreground || !target.focused || !target.thread) return false;

    const auto matches_desired = [&]() noexcept -> bool {
        const HKL now = GetKeyboardLayout(target.thread);
        return now == layout ||
               PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(now))) ==
                   PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout)));
    };

    if (matches_desired()) return true;

    // Stage 1: Non-blocking WM_INPUTLANGCHANGEREQUEST to focused control and foreground host.
    PostMessageW(target.focused, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(layout));
    if (target.focused != target.foreground) {
        PostMessageW(target.foreground, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(layout));
    }

    for (int i = 0; i < 8; ++i) {
        sleep_precise_ms(3);
        if (matches_desired()) return true;
    }

    // Stage 2: AttachThreadInput + ActivateKeyboardLayout + INPUTLANGCHANGE_SYSCHARSET
    // (required by ConHost / PowerShell / CMD / stubborn Win32 windows).
    const DWORD current_tid = GetCurrentThreadId();
    const bool attached = (current_tid != target.thread)
                              ? (AttachThreadInput(current_tid, target.thread, TRUE) != FALSE)
                              : false;

    ActivateKeyboardLayout(layout, 0);
    PostMessageW(target.focused, WM_INPUTLANGCHANGEREQUEST, INPUTLANGCHANGE_SYSCHARSET,
                 reinterpret_cast<LPARAM>(layout));
    if (target.focused != target.foreground) {
        PostMessageW(target.foreground, WM_INPUTLANGCHANGEREQUEST, INPUTLANGCHANGE_SYSCHARSET,
                     reinterpret_cast<LPARAM>(layout));
    }

    if (attached) {
        AttachThreadInput(current_tid, target.thread, FALSE);
    }

    for (int i = 0; i < 8; ++i) {
        sleep_precise_ms(3);
        if (matches_desired()) return true;
    }

    // Stage 3: Configured OS layout toggle chord fallback when WM_INPUTLANGCHANGEREQUEST
    // and ActivateKeyboardLayout did not flip the target window's layout.
    if (wait_physical_modifiers_up(40)) {
        const int toggle = read_windows_layout_toggle_hotkey();
        if (toggle == 1 || toggle == 2) {
            const WORD mod = (toggle == 1) ? VK_LMENU : VK_LCONTROL;
            INPUT chord[] = {
                key_input(mod, 0, 0),
                key_input(VK_LSHIFT, 0, 0),
                key_input(VK_LSHIFT, 0, KEYEVENTF_KEYUP),
                key_input(mod, 0, KEYEVENTF_KEYUP),
            };
            SendInput(static_cast<UINT>(std::size(chord)), chord, sizeof(INPUT));
            for (int i = 0; i < 10; ++i) {
                sleep_precise_ms(3);
                if (matches_desired()) return true;
            }
        }
    }

    return matches_desired();
}

bool is_trailing_punctuation(wchar_t character) noexcept {
    switch (character) {
        case L',':
        case L'.':
        case L'!':
        case L'?':
        case L';':
        case L':':
        case L')':
            return true;
        default:
            return false;
    }
}

bool is_single_letter_ru_word(wchar_t c) noexcept {
    // Common Russian 1-letter words (я, в, и, к, о, с, у, а) for phrase-tail retroactive fix.
    switch (c) {
        case L'\u044f': case L'\u042f':  // я
        case L'\u0432': case L'\u0412':  // в
        case L'\u0438': case L'\u0418':  // и
        case L'\u043a': case L'\u041a':  // к
        case L'\u043e': case L'\u041e':  // о
        case L'\u0441': case L'\u0421':  // с
        case L'\u0443': case L'\u0423':  // у
        case L'\u0430': case L'\u0410':  // а
            return true;
        default:
            return false;
    }
}

bool is_single_letter_en_word(wchar_t c) noexcept {
    return c == L'a' || c == L'A' || c == L'i' || c == L'I';
}

struct ModTracker {
    bool down{};
    bool other_pressed{};
    ULONGLONG down_time{};
    ULONGLONG last_tap{};
};

struct HeldKey {
    WORD vk{};
    WORD scan{};
    DWORD flags{};
    bool up{};
};

}  // namespace

struct Engine::Impl {
    struct InputEvent {
        DWORD vk{}, scan{}, flags{};
        bool down{}, shift{}, caps{}, shortcut{}, reset{}, focus_only{}, held_boundary{};
        UINT action{};
        InputTarget target{};
        std::uint64_t sequence{};
        std::uint64_t epoch{}, timestamp{};
    };

    std::array<InputEvent, 512> events{};
    std::atomic<std::size_t> write_index{}, read_index{};
    bool draining_input{};
    std::atomic<std::uint64_t> received_sequence{};
    std::atomic<std::uint64_t> enable_epoch{};
    std::uint64_t processed_sequence{};

    std::atomic<bool> hook_enabled{true};
    std::atomic<bool> overflow{false};
    std::atomic<bool> hook_allow_injected_input{false};
    std::atomic<UINT> caps_action{}, pause_action{};
    std::atomic<bool> hook_word_end_enter_tab{false};
    std::atomic<bool> hook_can_hold_boundary{false};
    std::atomic<ULONGLONG> hook_last_typing_time{0};

    // AURA-style keystroke hold buffer during text replacement so fast typing never interleaves!
    std::atomic<bool> holding_keys{false};
    std::atomic<ULONGLONG> hold_started_at{0};
    std::mutex held_mutex;
    std::deque<HeldKey> held_keys;

    HANDLE hook_thread{}, hook_ready{};
    DWORD hook_thread_id{};
    std::array<bool, 256> hook_keys{};
    std::uint64_t hook_epoch{};
    bool hook_caps{};
    std::size_t hook_word_len{};

    bool event_shift{}, event_caps{}, event_shortcut{};
    InputTarget event_target{};
    InputTarget last_hook_target{};
    ULONGLONG event_time{};

    InputTarget action_target{};
    std::uint64_t action_sequence{}, action_epoch{};
    bool action_pending{};
    UINT action_kind{};
    std::uint64_t action_id{};
    ULONGLONG action_deadline{};

    HWND message_window{};
    Settings* settings{};
    HHOOK keyboard_hook{};
    HHOOK mouse_hook{};
    HWINEVENTHOOK foreground_hook{};

    KeystrokeBuffer buffer;
    std::vector<TypedKey> prev_word;
    int boundary_count{};
    HWND word_owner{};
    InputTarget word_target{};
    std::uint64_t input_generation{};

    HWND last_foreground{};
    std::wstring last_foreground_proc;
    bool enabled{true};
    HKL first_layout{};
    HKL second_layout{};

    ModTracker ctrl_tracker{};
    ModTracker shift_tracker{};
    ModTracker alt_tracker{};

    // Undo / Reconvert state + session learning
    bool undo_available{};
    bool last_conversion_was_auto{};
    bool last_conversion_was_instant{};
    std::wstring screen_text;
    std::wstring alternate_text;
    std::wstring last_auto_word_orig;
    HKL screen_layout{};
    HKL alternate_layout{};
    HWND undo_owner{};
    std::unordered_set<std::wstring> session_exceptions;

    // Short-word context tracking
    HKL context_language{};
    struct ShortContext {
        std::wstring typed;
        std::wstring converted;
        HKL source{};
        HKL target{};
        HKL left{};
        InputTarget owner{};
        std::uint64_t boundary_generation{};
        ShortWordMode mode{ShortWordMode::Off};
        bool caps{};
    } short_context;

    // Pending word-end boundary state
    std::vector<TypedKey> pending_boundary_word;
    DWORD pending_boundary_vk{};
    DWORD pending_boundary_scan{};
    DWORD pending_boundary_flags{};
    bool pending_boundary_held{};
    HWND pending_boundary_owner{};
    InputTarget pending_boundary_target{};
    std::uint64_t pending_boundary_generation{};

    bool word_handled{};
    bool suppress_auto_until_boundary{};
    bool hands_off_until_boundary{};
    std::size_t fresh_typed_chars{};
    bool typed_unknown_history{};

    // Multi-tap buffered case cycling state
    std::wstring case_screen_word;
    HWND case_owner{};

    // Per-app layout tracking
    std::wstring last_app_process;
    DWORD last_app_tid{0};
    std::unordered_map<std::wstring, HKL> app_layouts;

    // Kept for ABI/test compatibility
    struct MutationReceipt {
        MutationOutcome outcome{MutationOutcome::NotSubmitted};
        std::wstring source;
    } mutation;

    static Impl* instance;

    explicit Impl(HWND window, Settings* prefs) noexcept
        : message_window(window), settings(prefs) {}

    bool mutation_unresolved() const noexcept {
        return mutation.outcome == MutationOutcome::SubmittedPending ||
               mutation.outcome == MutationOutcome::Indeterminate;
    }

    void hold_keys() noexcept {
        hold_started_at.store(GetTickCount64(), std::memory_order_release);
        holding_keys.store(true, std::memory_order_release);
    }

    void release_keys() noexcept {
        if (!holding_keys.load(std::memory_order_acquire)) return;
        for (;;) {
            HeldKey hk{};
            {
                std::lock_guard<std::mutex> lock(held_mutex);
                if (held_keys.empty()) {
                    holding_keys.store(false, std::memory_order_release);
                    return;
                }
                hk = held_keys.front();
                held_keys.pop_front();
            }
            const DWORD flags = (hk.up ? KEYEVENTF_KEYUP : 0) |
                                ((hk.flags & LLKHF_EXTENDED) ? KEYEVENTF_EXTENDEDKEY : 0);
            INPUT in = key_input(hk.vk, hk.scan, flags, kReplayMarker);
            SendInput(1, &in, sizeof(INPUT));
            sleep_precise_ms(hk.up ? 2 : 5);
        }
    }

    void handle_foreground_switch(HWND new_window) noexcept {
        if (useful_foreground(new_window, message_window)) {
            last_foreground = new_window;
            last_foreground_proc = get_window_process_name(new_window);
        }

        if (!settings) return;

        const bool track_history = settings->per_app_layout();
        if (track_history && !last_app_process.empty() && last_app_tid != 0) {
            const HKL prev_layout = GetKeyboardLayout(last_app_tid);
            if (prev_layout) {
                app_layouts[last_app_process] = prev_layout;
            }
        }

        if (!new_window || !IsWindow(new_window)) {
            last_app_process.clear();
            last_app_tid = 0;
            return;
        }

        const auto target = capture_input_target();
        if (!target.foreground || !target.thread || !target.layout) {
            last_app_process.clear();
            last_app_tid = 0;
            return;
        }

        const std::wstring new_process = get_window_process_name(new_window);
        last_app_process = new_process;
        last_app_tid = target.thread;

        if (new_process.empty() || is_remote_desktop_process(new_process)) return;

        // Explicit per-app default layout rules take priority over transient layout history.
        if (const HKL forced = settings->resolve_app_default_layout(new_process)) {
            if (forced != target.layout) {
                switch_layout(forced);
            }
            return;
        }

        if (!track_history) return;

        auto it = app_layouts.find(new_process);
        if (it != app_layouts.end() && it->second && it->second != target.layout) {
            switch_layout(it->second);
        }
    }

    HKL target_layout(HKL current) const noexcept {
        if (first_layout && second_layout) {
            const LANGID cur_lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(current)));
            const LANGID first_lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(first_layout)));
            const LANGID second_lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(second_layout)));
            if (current == first_layout || cur_lang == first_lang) return second_layout;
            if (current == second_layout || cur_lang == second_lang) return first_layout;
        }
        return first_other_layout(current);
    }

    bool is_word_excepted(std::wstring_view word) const noexcept {
        if (word.empty()) return false;
        const std::wstring low = lower_copy(word);
        if (session_exceptions.find(low) != session_exceptions.end()) return true;
        if (settings && settings->is_never_convert(low)) return true;
        return false;
    }

    bool is_prefix_excepted(std::wstring_view prefix) const noexcept {
        if (prefix.empty()) return false;
        const std::wstring low = lower_copy(prefix);
        for (const auto& s : session_exceptions) {
            if (s.size() >= low.size() && s.compare(0, low.size(), low) == 0) return true;
        }
        if (settings && settings->is_never_convert_prefix(low)) return true;
        return false;
    }

    bool auto_allowed_for_window(HWND foreground) const noexcept {
        if (!foreground || !IsWindow(foreground)) return false;
        if (is_protected_foreground()) return false;
        if (is_fullscreen_game(foreground)) return false;
        const std::wstring proc = get_window_process_name(foreground);
        if (proc.empty()) return true;
        if (settings && settings->is_excluded_app(proc)) return false;
        const bool allow_editors = settings && settings->auto_in_code_editors();
        return !is_auto_convert_denied(proc, allow_editors);
    }

    void clear_all() noexcept {
        ++input_generation;
        buffer.clear_all();
        word_owner = nullptr;
        word_target = {};
        prev_word.clear();
        boundary_count = 0;
        undo_available = false;
        last_conversion_was_auto = false;
        last_conversion_was_instant = false;
        screen_text.clear();
        alternate_text.clear();
        undo_owner = nullptr;
        context_language = nullptr;
        short_context = {};
        pending_boundary_word.clear();
        pending_boundary_vk = 0;
        pending_boundary_held = false;
        pending_boundary_owner = nullptr;
        word_handled = false;
        case_screen_word.clear();
        case_owner = nullptr;
        hook_can_hold_boundary.store(false, std::memory_order_relaxed);
    }

    void record_conversion(std::wstring converted, std::wstring original,
                           HKL converted_layout, HKL original_layout,
                           HWND owner, bool was_auto, bool was_instant) noexcept {
        clear_all();
        screen_text = std::move(converted);
        alternate_text = std::move(original);
        screen_layout = converted_layout;
        alternate_layout = original_layout;
        undo_owner = owner;
        undo_available = true;
        last_conversion_was_auto = was_auto;
        last_conversion_was_instant = was_instant;
        // PR #52 invariant: never store incomplete 3..6-char instant stubs into last_auto_word_orig
        // (offering "ghb" for permanent NeverConvert would disable all words starting with "при-"!).
        if (was_auto && !was_instant) {
            std::wstring_view trimmed = alternate_text;
            while (!trimmed.empty() && trimmed.back() == L' ') trimmed.remove_suffix(1);
            const auto sp = trimmed.find_last_of(L' ');
            if (sp != std::wstring_view::npos) trimmed.remove_prefix(sp + 1);
            if (!trimmed.empty()) last_auto_word_orig.assign(trimmed);
        }
    }

    // Universal text replacement working across EVERY Windows app (Win32, Win11 Notepad/TSF,
    // Chromium, Electron, Telegram, Word, PowerShell, CMD, Windows Terminal).
    bool replace_typed_universal(std::size_t delete_count, const std::wstring& replacement,
                                 const InputTarget& target, HKL new_layout = nullptr,
                                 std::wstring_view expected_before_caret = {}) noexcept {
        if (delete_count == 0 && replacement.empty()) return false;
        const std::wstring proc = get_window_process_name(target.foreground);
        const bool winui_notepad = is_winui_notepad(proc, target.focused);
        const bool terminal = is_terminal_window(target.foreground);

        hold_keys();
        struct HoldGuard {
            Impl* self;
            ~HoldGuard() { self->release_keys(); }
        } guard{this};

        // Kick off non-blocking layout change early so the target thread processes it in parallel
        // with Backspaces + insertion, ensuring any queued held_keys replay into the new layout!
        if (new_layout && target.focused) {
            PostMessageW(target.focused, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(new_layout));
            if (target.foreground && target.foreground != target.focused) {
                PostMessageW(target.foreground, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(new_layout));
            }
        }

        // Upstream #47: Browser omnibox / inline autocomplete eats the first Backspace ("пше" -> "пgit").
        // Probe UIA when in a browser; if inline suggestion or end-of-omnibox caret is active, send Delete forward first!
        bool clear_ahead_delete = false;
        if (delete_count > 0 && !expected_before_caret.empty() && is_browser_process(proc)) {
            clear_ahead_delete = probe_browser_autocomplete(target.foreground, expected_before_caret).send_forward_delete;
        }

        if (winui_notepad) {
            // Let Win11 Notepad finish applying the user's trailing key before Backspaces.
            sleep_precise_ms(14);
        } else {
            sleep_precise_ms(2);
        }

        // 1. Dismiss inline autocomplete (if any) + delete `delete_count` characters via VK_BACK.
        if (delete_count > 0) {
            std::vector<INPUT> backs;
            backs.reserve(delete_count * 2 + (clear_ahead_delete ? 2 : 0));
            if (clear_ahead_delete) {
                backs.push_back(key_input(VK_DELETE, 0, KEYEVENTF_EXTENDEDKEY));
                backs.push_back(key_input(VK_DELETE, 0, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP));
            }
            for (std::size_t i = 0; i < delete_count; ++i) {
                backs.push_back(key_input(VK_BACK, 0, 0));
                backs.push_back(key_input(VK_BACK, 0, KEYEVENTF_KEYUP));
            }
            if (SendInput(static_cast<UINT>(backs.size()), backs.data(), sizeof(INPUT)) != backs.size()) {
                return false;
            }
            // Win11 Notepad / TSF needs a short settle after Backspaces so it doesn't reorder new chars.
            sleep_precise_ms(winui_notepad ? 38 : (terminal ? 10 : 6));
        }

        // 2. Insert replacement text.
        if (!replacement.empty()) {
            // Long text in GUI apps -> instant protected Clipboard paste!
            if (replacement.size() > kPasteThresholdChars && !terminal && message_window) {
                ClipboardSnapshot snap(message_window);
                if (snap.capture()) {
                    const bool pasted = paste_text(replacement, snap, target);
                    snap.restore();
                    if (pasted) {
                        if (new_layout) switch_layout(new_layout);
                        return true;
                    }
                }
            }

            if (winui_notepad) {
                // One character per SendInput with 2ms precision pause avoids Win11 Notepad
                // turning a solid VK_PACKET burst into spaces (proven by AURA Switcher).
                for (std::size_t i = 0; i < replacement.size(); ++i) {
                    const wchar_t c = replacement[i];
                    if (c == L'\r' || c == L'\n') {
                        if (c == L'\r' && i + 1 < replacement.size() && replacement[i + 1] == L'\n') ++i;
                        INPUT pair[] = {key_input(VK_RETURN, 0, 0), key_input(VK_RETURN, 0, KEYEVENTF_KEYUP)};
                        SendInput(2, pair, sizeof(INPUT));
                        sleep_precise_ms(6);
                    } else if (c == L'\t') {
                        INPUT pair[] = {key_input(VK_TAB, 0, 0), key_input(VK_TAB, 0, KEYEVENTF_KEYUP)};
                        SendInput(2, pair, sizeof(INPUT));
                        sleep_precise_ms(4);
                    } else {
                        INPUT pair[] = {
                            key_input(0, static_cast<WORD>(c), KEYEVENTF_UNICODE),
                            key_input(0, static_cast<WORD>(c), KEYEVENTF_UNICODE | KEYEVENTF_KEYUP)
                        };
                        SendInput(2, pair, sizeof(INPUT));
                        sleep_precise_ms(c == L' ' && i + 1 < replacement.size() ? 18 : 2);
                    }
                }
            } else {
                // Chunked SendInput (up to 16 chars per batch) — fast & avoids input queue saturation.
                std::vector<INPUT> chunk;
                chunk.reserve(32);
                auto flush_chunk = [&]() noexcept -> bool {
                    if (chunk.empty()) return true;
                    const UINT sent = SendInput(static_cast<UINT>(chunk.size()), chunk.data(), sizeof(INPUT));
                    const bool ok = (sent == chunk.size());
                    chunk.clear();
                    return ok;
                };

                for (std::size_t i = 0; i < replacement.size(); ++i) {
                    const wchar_t c = replacement[i];
                    if (c == L'\r' || c == L'\n') {
                        if (c == L'\r' && i + 1 < replacement.size() && replacement[i + 1] == L'\n') ++i;
                        chunk.push_back(key_input(VK_RETURN, 0, 0));
                        chunk.push_back(key_input(VK_RETURN, 0, KEYEVENTF_KEYUP));
                    } else if (c == L'\t') {
                        chunk.push_back(key_input(VK_TAB, 0, 0));
                        chunk.push_back(key_input(VK_TAB, 0, KEYEVENTF_KEYUP));
                    } else {
                        chunk.push_back(key_input(0, static_cast<WORD>(c), KEYEVENTF_UNICODE));
                        chunk.push_back(key_input(0, static_cast<WORD>(c), KEYEVENTF_UNICODE | KEYEVENTF_KEYUP));
                    }
                    if (chunk.size() >= 32) {
                        if (!flush_chunk()) return false;
                        sleep_precise_ms(2);
                    }
                }
                if (!flush_chunk()) return false;
            }
        }

        // 3. Switch keyboard layout to destination.
        if (new_layout) {
            switch_layout(new_layout);
        }
        return true;
    }

    // Classic Win32 Edit/RichEdit zero-clipboard fast path for selection conversion.
    bool try_classic_edit_selection(const InputTarget& target, bool case_only, bool& had_selection) noexcept {
        had_selection = false;
        if (!is_classic_edit_class(target.focused)) return false;
        const LONG style = GetWindowLongW(target.focused, GWL_STYLE);
        if ((style & (ES_PASSWORD | ES_READONLY)) != 0) return false;

        DWORD start = 0, end = 0;
        DWORD_PTR ignored = 0;
        if (!SendMessageTimeoutW(target.focused, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                                 reinterpret_cast<LPARAM>(&end), SMTO_ABORTIFHUNG | SMTO_BLOCK, 40, &ignored)) {
            return false;
        }
        if (start >= end) return false;
        had_selection = true;

        DWORD_PTR len = 0;
        if (!SendMessageTimeoutW(target.focused, WM_GETTEXTLENGTH, 0, 0,
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, 40, &len) ||
            len == 0 || len > 100000 || end > len) {
            return false;
        }

        std::wstring doc(static_cast<std::size_t>(len) + 1, L'\0');
        DWORD_PTR copied = 0;
        if (!SendMessageTimeoutW(target.focused, WM_GETTEXT, doc.size(),
                                 reinterpret_cast<LPARAM>(doc.data()),
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, 60, &copied) ||
            copied < end) {
            return false;
        }
        doc.resize(static_cast<std::size_t>(copied));
        const std::wstring selected = doc.substr(start, end - start);
        if (selected.empty()) return false;

        const HKL dest = target_layout(target.layout);
        const std::wstring converted = case_only ? next_case(selected)
                                                 : convert_selection_smart(selected, target.layout, dest);
        if (converted.empty() || converted == selected) return false;

        if (!SendMessageTimeoutW(target.focused, EM_REPLACESEL, TRUE,
                                 reinterpret_cast<LPARAM>(converted.c_str()),
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, 60, &ignored)) {
            return false;
        }
        if (!case_only && dest) switch_layout(dest);
        record_conversion(converted, selected, (!case_only && dest) ? dest : target.layout,
                          target.layout, target.foreground, false, false);
        return true;
    }

    // Universal selection conversion: Classic Edit fast-path -> Protected Clipboard Ctrl+C / Ctrl+V!
    bool convert_selection(bool permit_undo, bool* had_selection_out = nullptr,
                           const InputTarget* required_target = nullptr,
                           bool case_only = false) noexcept {
        if (had_selection_out) *had_selection_out = false;
        const auto target = required_target ? *required_target : capture_input_target();
        if (!target.foreground || !target.focused || is_protected_foreground()) return false;

        // 1. Classic Win32 Edit/RichEdit fast path (0 clipboard touch)
        bool edit_sel = false;
        if (try_classic_edit_selection(target, case_only, edit_sel)) {
            if (had_selection_out) *had_selection_out = true;
            if (!permit_undo) {
                undo_available = false;
                alternate_text.clear();
            }
            return true;
        }
        if (edit_sel) {
            if (had_selection_out) *had_selection_out = true;
            return false;
        }

        // 2. Universal Protected Clipboard path (Chrome, Edge, Telegram, VS Code, Word, Notepad++, etc.)
        //    Guard 1: NEVER send Ctrl+C to standalone terminals OR VS Code / VSCodium integrated xterm.js terminals!
        if (!message_window || is_terminal_window(target.foreground) || is_focused_xterm_terminal(target.foreground)) {
            return false;
        }
        //    Guard 2: Fast UIA selection check — if the focused control explicitly confirms 0-char selection (caret only),
        //    skip the 180ms Ctrl+C wait AND avoid triggering IDE whole-line copy!
        const auto uia_sel = probe_uia_selection_state();
        if (uia_sel == UiaSelectionState::Empty) {
            return false;
        }

        ClipboardSnapshot snapshot(message_window, &received_sequence, received_sequence.load());
        if (!snapshot.capture()) return false;

        std::wstring selected;
        const auto status = copy_selection_checked(selected, snapshot, target);
        if (status != CopySelectionStatus::Copied || selected.empty()) {
            snapshot.restore();
            return false;
        }
        //    Guard 3: VS Code / VSCodium / Cursor / Antigravity / JetBrains / Sublime copy the entire current code line
        //    (ending in \n or \r\n) when Ctrl+C is sent with NO selection! Never corrupt a code line!
        const std::wstring proc = get_window_process_name(target.foreground);
        if (uia_sel != UiaSelectionState::HasSelection && is_copied_whole_line(selected) && is_code_editor(proc)) {
            log_eventf(L"selection: rejected IDE whole-line auto-copy in %ls (len=%zu)", proc.c_str(), selected.size());
            snapshot.restore();
            return false;
        }
        if (had_selection_out) *had_selection_out = true;

        const HKL dest = target_layout(target.layout);
        const std::wstring converted = case_only ? next_case(selected)
                                                 : convert_selection_smart(selected, target.layout, dest);
        if (converted.empty() || converted == selected) {
            snapshot.restore();
            return false;
        }

        hold_keys();
        const bool pasted = paste_text(converted, snapshot, target);
        snapshot.restore();
        if (pasted && !case_only && dest) {
            switch_layout(dest);
        }
        release_keys();

        if (pasted) {
            record_conversion(converted, selected, (!case_only && dest) ? dest : target.layout,
                              target.layout, target.foreground, false, false);
            if (!permit_undo) {
                undo_available = false;
                alternate_text.clear();
            }
            return true;
        }
        return false;
    }

    void dispatch_double_tap(TriggerKey t_match, SwitchKey s_match, CaseKey c_match) noexcept {
        const UINT kind = settings ? (settings->switch_hotkey() == s_match ? kSwitchMessage
                                      : settings->trigger() == t_match     ? kTriggerMessage
                                      : settings->case_hotkey() == c_match ? kCaseMessage
                                                                           : 0)
                                   : (t_match == TriggerKey::CtrlDoubleTap ? kTriggerMessage : 0);
        if (!kind) return;
        log_eventf(L"hotkey: double_tap kind=%u", kind);
        action_target = event_target;
        action_sequence = processed_sequence;
        action_epoch = enable_epoch.load();
        action_pending = true;
        action_kind = kind;
        action_deadline = GetTickCount64() + 1000;
        PostMessageW(message_window, kind, static_cast<WPARAM>(++action_id), 0);
    }

    void reinject_boundary_key(DWORD vk, DWORD scan, DWORD flags) noexcept {
        const DWORD ext = (flags & LLKHF_EXTENDED) ? KEYEVENTF_EXTENDEDKEY : 0;
        const WORD sc = scan ? static_cast<WORD>(scan) : static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        INPUT pair[] = {
            key_input(static_cast<WORD>(vk), sc, ext, kInjectedMarker),
            key_input(static_cast<WORD>(vk), sc, ext | KEYEVENTF_KEYUP, kInjectedMarker),
        };
        SendInput(2, pair, sizeof(INPUT));
    }

    void on_key_down(DWORD vk, DWORD scan, DWORD flags, bool held_boundary) {
        if (!enabled) return;

        if (is_control(vk)) {
            if (!ctrl_tracker.down) {
                ctrl_tracker.down = true;
                ctrl_tracker.other_pressed = false;
                ctrl_tracker.down_time = event_time;
            }
            return;
        }
        if (is_shift(vk)) {
            if (!shift_tracker.down) {
                shift_tracker.down = true;
                shift_tracker.other_pressed = false;
                shift_tracker.down_time = event_time;
            }
            return;
        }
        if (is_alt(vk)) {
            if (!alt_tracker.down) {
                alt_tracker.down = true;
                alt_tracker.other_pressed = false;
                alt_tracker.down_time = event_time;
            }
            return;
        }

        ++input_generation;

        if (ctrl_tracker.down) ctrl_tracker.other_pressed = true;
        if (shift_tracker.down) shift_tracker.other_pressed = true;
        if (alt_tracker.down) alt_tracker.other_pressed = true;
        ctrl_tracker.last_tap = 0;
        shift_tracker.last_tap = 0;
        alt_tracker.last_tap = 0;

        if (vk == VK_BACK) {
            context_language = nullptr;
            short_context = {};
            undo_available = false;
            case_screen_word.clear();
            const bool nothing_before = buffer.is_empty() && boundary_count == 0 &&
                                        fresh_typed_chars == 0 && !typed_unknown_history;
            if (fresh_typed_chars > 0) --fresh_typed_chars;

            if (event_shortcut || word_handled) {
                clear_all();
                hands_off_until_boundary = true;
                typed_unknown_history = true;
                if (message_window) {
                    PostMessageW(message_window, kEmptyCheckMessage, static_cast<WPARAM>(input_generation), 0);
                }
            } else if (!buffer.is_empty()) {
                // Simple typo fix while typing current word: keep watching it!
                buffer.backspace();
                if (buffer.is_line_empty()) word_owner = nullptr;
                hook_can_hold_boundary.store(!buffer.is_empty() && !hands_off_until_boundary,
                                             std::memory_order_relaxed);
            } else if (nothing_before) {
                clear_all();
                hands_off_until_boundary = false;
            } else {
                // User backspaced across a space into an older finished word: hands-off for auto until boundary!
                clear_all();
                hands_off_until_boundary = true;
                if (message_window) {
                    PostMessageW(message_window, kEmptyCheckMessage, static_cast<WPARAM>(input_generation), 0);
                }
            }
            return;
        }

        if (is_boundary(vk)) {
            if (event_shortcut) {
                if (held_boundary) reinject_boundary_key(vk, scan, flags);
                clear_all();
                hands_off_until_boundary = false;
                return;
            }

            if (vk == VK_SPACE) {
                ++fresh_typed_chars;
            } else {
                fresh_typed_chars = 0;
                typed_unknown_history = false;
            }

            const bool was_handled = word_handled || suppress_auto_until_boundary || hands_off_until_boundary;
            if ((buffer.is_empty() && !was_handled) || suppress_auto_until_boundary || hands_off_until_boundary) {
                short_context = {};
                context_language = nullptr;
            }
            word_handled = false;
            suppress_auto_until_boundary = false;
            hands_off_until_boundary = false;

            const bool allow_boundary =
                (vk == VK_SPACE) ||
                ((vk == VK_RETURN || vk == VK_TAB) && (!settings || settings->word_end_enter_tab()));

            if (allow_boundary && !was_handled && !buffer.is_empty() && word_owner &&
                word_owner == event_target.foreground) {
                prev_word = buffer.current_word();
                boundary_count = (vk == VK_SPACE) ? 1 : 0;
                pending_boundary_word = buffer.current_word();
                pending_boundary_vk = vk;
                pending_boundary_scan = scan;
                pending_boundary_flags = flags;
                pending_boundary_held = held_boundary;
                pending_boundary_owner = word_owner;
                pending_boundary_target = word_target;
                pending_boundary_generation = input_generation;
                PostMessageW(message_window, kBoundaryMessage, 0, 0);
            } else {
                if (held_boundary) reinject_boundary_key(vk, scan, flags);
                if (vk == VK_SPACE && !prev_word.empty()) {
                    ++boundary_count;
                } else if (vk != VK_SPACE) {
                    prev_word.clear();
                    boundary_count = 0;
                }
            }

            if (vk == VK_SPACE) {
                if (buffer.is_line_empty()) {
                    word_target = event_target;
                    word_owner = word_target.foreground;
                }
                buffer.append_space(TypedKey{VK_SPACE, scan, event_shift, event_caps});
                if (buffer.current_line().size() > kMaxBufferedLineKeys) {
                    clear_all();
                }
            } else {
                // Enter / Tab / Escape end the current line (keep pending_boundary_word intact!).
                buffer.clear_all();
                word_owner = nullptr;
                prev_word.clear();
                boundary_count = 0;
            }
            hook_can_hold_boundary.store(false, std::memory_order_relaxed);
            undo_available = false;
            return;
        }

        if (is_typing_key(vk)) {
            if (event_shortcut) {
                const bool mid_word = !buffer.is_empty();
                clear_all();
                hands_off_until_boundary = mid_word;
                typed_unknown_history = true;
                return;
            }
            ++fresh_typed_chars;
            const HWND foreground = event_target.foreground;
            if (useful_foreground(foreground, message_window)) {
                last_foreground = foreground;
            }

            if (word_owner && (event_target.foreground != word_target.foreground ||
                               event_target.focused != word_target.focused ||
                               event_target.layout != word_target.layout)) {
                const bool layout_changed_mid_word =
                    !buffer.is_empty() &&
                    event_target.foreground == word_target.foreground &&
                    event_target.focused == word_target.focused &&
                    event_target.layout != word_target.layout;
                const HKL preserved_ctx =
                    (buffer.is_empty() && short_context.typed.empty() &&
                     event_target.foreground == word_target.foreground &&
                     event_target.focused == word_target.focused)
                        ? context_language
                        : nullptr;
                clear_all();
                context_language = preserved_ctx;
                // If an async layout switch landed mid-word, avoid auto-converting a partial tail with off-by-1 count!
                if (layout_changed_mid_word) {
                    hands_off_until_boundary = true;
                }
            }

            if (buffer.is_line_empty()) {
                word_owner = foreground;
                word_target = event_target;
                prev_word.clear();
                boundary_count = 0;
            }

            const TypedKey key{vk, scan, event_shift, event_caps};
            wchar_t character{};
            if (!translate_key(key, word_target.layout, character)) {
                clear_all();
                return;
            }

            buffer.append(key);
            if (buffer.current_line().size() > kMaxBufferedLineKeys) {
                clear_all();
                return;
            }
            undo_available = false;

            const bool can_hold_enter =
                settings && settings->auto_convert() && settings->word_end_enter_tab() &&
                buffer.current_word().size() >= 2 && !word_handled &&
                !suppress_auto_until_boundary && !hands_off_until_boundary &&
                auto_allowed_for_window(foreground);
            hook_can_hold_boundary.store(can_hold_enter, std::memory_order_relaxed);

            // Schedule PR #52 Instant Conversion check on letters 3..6!
            if (settings && settings->auto_convert() && settings->instant_convert() &&
                !word_handled && !suppress_auto_until_boundary && !hands_off_until_boundary &&
                buffer.current_word().size() >= 3 && buffer.current_word().size() <= 6) {
                PostMessageW(message_window, kInstantMessage, static_cast<WPARAM>(input_generation), 0);
            }
        } else {
            const bool nav_or_del = invalidates_buffer(vk);
            clear_all();
            if (nav_or_del) {
                hands_off_until_boundary = true;
                typed_unknown_history = true;
                if (vk == VK_DELETE && message_window) {
                    PostMessageW(message_window, kEmptyCheckMessage, static_cast<WPARAM>(input_generation), 0);
                }
            }
        }
    }

    void on_key_up(DWORD vk) noexcept {
        if (!enabled) return;

        auto check_mod = [&](ModTracker& tr, TriggerKey tk, SwitchKey sk, CaseKey ck) noexcept {
            const bool held_too_long = tr.down_time && (event_time > tr.down_time) &&
                                       (event_time - tr.down_time > kMaxTapHoldMs);
            const bool tap = tr.down && !tr.other_pressed && !held_too_long;
            tr.down = false;
            tr.other_pressed = false;
            tr.down_time = 0;
            if (!tap) {
                tr.last_tap = 0;
                return;
            }
            const ULONGLONG now = event_time;
            if (tr.last_tap && now >= tr.last_tap && now - tr.last_tap <= kDoubleTapWindowMs) {
                tr.last_tap = 0;
                dispatch_double_tap(tk, sk, ck);
            } else {
                tr.last_tap = now;
            }
        };

        if (is_control(vk)) {
            check_mod(ctrl_tracker, TriggerKey::CtrlDoubleTap, SwitchKey::CtrlDoubleTap, CaseKey::CtrlDoubleTap);
        } else if (is_shift(vk)) {
            check_mod(shift_tracker, TriggerKey::ShiftDoubleTap, SwitchKey::ShiftDoubleTap, CaseKey::ShiftDoubleTap);
        } else if (is_alt(vk)) {
            check_mod(alt_tracker, TriggerKey::AltDoubleTap, SwitchKey::AltDoubleTap, CaseKey::AltDoubleTap);
        }
    }

    void publish_input(InputEvent event, std::uint64_t epoch) noexcept {
        event.epoch = epoch;
        event.timestamp = GetTickCount64();
        event.sequence = received_sequence.fetch_add(1, std::memory_order_relaxed) + 1;
        const auto write = write_index.load(std::memory_order_relaxed);
        if (write - read_index.load(std::memory_order_acquire) >= events.size()) {
            overflow.store(true, std::memory_order_release);
        } else {
            events[write % events.size()] = event;
            write_index.store(write + 1, std::memory_order_release);
        }
        PostMessageW(message_window, kInputMessage, 0, 0);
    }

    void publish_input(InputEvent event) noexcept {
        publish_input(event, enable_epoch.load(std::memory_order_relaxed));
    }

    void drain_input() noexcept {
        if (draining_input) return;
        draining_input = true;
        struct DrainGuard {
            bool& active;
            ~DrainGuard() { active = false; }
        } guard{draining_input};

        if (overflow.exchange(false, std::memory_order_acq_rel)) {
            read_index.store(write_index.load(std::memory_order_acquire), std::memory_order_release);
            processed_sequence = received_sequence.load(std::memory_order_relaxed);
            clear_all();
        }

        auto read = read_index.load(std::memory_order_relaxed);
        while (read != write_index.load(std::memory_order_acquire)) {
            const auto event = events[read % events.size()];
            read_index.store(++read, std::memory_order_release);
            processed_sequence = event.sequence;

            if (event.epoch != enable_epoch.load(std::memory_order_relaxed)) {
                if (event.held_boundary) reinject_boundary_key(event.vk, event.scan, event.flags);
                clear_all();
                continue;
            }
            if (event.reset) {
                if (event.focus_only && event.target.foreground == last_foreground) continue;
                if (event.target.foreground != last_foreground) {
                    handle_foreground_switch(event.target.foreground);
                }
                clear_all();
                suppress_auto_until_boundary = false;
                hands_off_until_boundary = false;
                fresh_typed_chars = 0;
                typed_unknown_history = false;
                action_pending = false;
                ctrl_tracker.last_tap = shift_tracker.last_tap = alt_tracker.last_tap = 0;
                continue;
            }

            event_shift = event.shift;
            event_caps = event.caps;
            event_shortcut = event.shortcut;
            event_target = event.target;
            event_time = event.timestamp;

            request_input_protection(event.target);

            if (event.action) {
                action_target = event.target;
                action_sequence = event.sequence;
                action_epoch = event.epoch;
                action_pending = true;
                action_kind = event.action;
                action_deadline = GetTickCount64() + 1000;
                PostMessageW(message_window, event.action, static_cast<WPARAM>(++action_id), 0);
            } else if (event.down) {
                on_key_down(event.vk, event.scan, event.flags, event.held_boundary);
            } else {
                on_key_up(event.vk);
            }
        }
    }

    void refresh_hotkeys() noexcept {
        hook_allow_injected_input.store(settings && settings->allow_injected_input(), std::memory_order_relaxed);
        hook_word_end_enter_tab.store(settings && settings->auto_convert() && settings->word_end_enter_tab(),
                                      std::memory_order_relaxed);
        caps_action.store(settings && settings->switch_hotkey() == SwitchKey::CapsLock ? kSwitchMessage
                          : settings && settings->trigger() == TriggerKey::CapsLock    ? kTriggerMessage
                                                                                       : 0,
                          std::memory_order_relaxed);
        pause_action.store(settings && settings->switch_hotkey() == SwitchKey::PauseBreak ? kSwitchMessage
                           : settings && settings->trigger() == TriggerKey::PauseBreak    ? kTriggerMessage
                           : settings && settings->case_hotkey() == CaseKey::PauseBreak   ? kCaseMessage
                                                                                          : 0,
                           std::memory_order_relaxed);
    }

    bool consume_action(UINT message, std::uint64_t id) noexcept {
        if (!action_pending || message != action_kind || id != action_id) return false;
        action_pending = false;
        if (GetTickCount64() >= action_deadline) return false;
        return enabled && action_epoch == enable_epoch.load(std::memory_order_relaxed);
    }

    void poll_deferred() noexcept {
        if (draining_input) return;
        const auto target = capture_input_target();
        if (target.foreground && target.focused) {
            request_input_protection(target);
        }
        if (action_pending && GetTickCount64() >= action_deadline) {
            action_pending = false;
        }
    }

    static LRESULT CALLBACK keyboard_proc(int code, WPARAM message, LPARAM data) noexcept {
        if (code == HC_ACTION && instance) {
            const auto* key = reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
            const auto epoch = instance->enable_epoch.load(std::memory_order_relaxed);

            // Our own injected events pass right through untouched.
            if (key->dwExtraInfo == kInjectedMarker) {
                return CallNextHookEx(instance->keyboard_hook, code, message, data);
            }

            const bool is_replay = (key->dwExtraInfo == kReplayMarker);
            const bool down = (message == WM_KEYDOWN || message == WM_SYSKEYDOWN);

            // If we are in the middle of replacing text, queue incoming physical keys cleanly!
            if (!is_replay && instance->holding_keys.load(std::memory_order_acquire)) {
                const ULONGLONG now = GetTickCount64();
                const ULONGLONG started = instance->hold_started_at.load(std::memory_order_relaxed);
                if (now - started > kMaxHoldKeysMs) {
                    // Safety fuse: never freeze the keyboard!
                    instance->holding_keys.store(false, std::memory_order_release);
                } else if (!is_control(key->vkCode) && !is_shift(key->vkCode) && !is_alt(key->vkCode) &&
                           key->vkCode != VK_LWIN && key->vkCode != VK_RWIN) {
                    std::lock_guard<std::mutex> lock(instance->held_mutex);
                    if (instance->held_keys.size() < 64) {
                        instance->held_keys.push_back(HeldKey{
                            static_cast<WORD>(key->vkCode),
                            static_cast<WORD>(key->scanCode),
                            key->flags,
                            !down
                        });
                        return 1;
                    }
                }
            }

            // Reject untrusted lower-IL injected input (and optionally external injected input).
            if (!is_replay) {
                if ((key->flags & LLKHF_LOWER_IL_INJECTED) != 0 ||
                    ((key->flags & LLKHF_INJECTED) != 0 &&
                     !instance->hook_allow_injected_input.load(std::memory_order_relaxed)
#ifdef RUSWITCHER_DESKTOP_TEST
                     && key->dwExtraInfo != 0x54535452
#endif
                     )) {
                    InputEvent event;
                    event.reset = true;
                    event.target = capture_input_target();
                    instance->publish_input(event, epoch);
                    return CallNextHookEx(instance->keyboard_hook, code, message, data);
                }
            }

            if (instance->hook_epoch != epoch) {
                instance->hook_keys = {};
                instance->hook_epoch = epoch;
            }

            // Filter synthetic LCtrl (scanCode 0x21D) added by Windows AltGr on International/European layouts!
            if (is_control(key->vkCode) && key->scanCode == 0x21D) {
                return CallNextHookEx(instance->keyboard_hook, code, message, data);
            }

            const bool repeated = key->vkCode < 256 && instance->hook_keys[key->vkCode];
            if (key->vkCode < 256) instance->hook_keys[key->vkCode] = down;
            if (is_control(key->vkCode)) instance->hook_keys[VK_CONTROL] = false;
            if (is_shift(key->vkCode)) instance->hook_keys[VK_SHIFT] = false;
            if (is_alt(key->vkCode)) instance->hook_keys[VK_MENU] = false;

            if (!instance->hook_enabled.load(std::memory_order_relaxed)) {
                instance->hook_caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
                return CallNextHookEx(instance->keyboard_hook, code, message, data);
            }

            const auto& keys = instance->hook_keys;
            const bool shift = keys[VK_SHIFT] || keys[VK_LSHIFT] || keys[VK_RSHIFT];
            const bool shortcut = keys[VK_CONTROL] || keys[VK_LCONTROL] || keys[VK_RCONTROL] ||
                                  keys[VK_MENU] || keys[VK_LMENU] || keys[VK_RMENU] ||
                                  keys[VK_LWIN] || keys[VK_RWIN];

            // CapsLock / PauseBreak hotkey interception (Shift+CapsLock passes through to toggle real CapsLock!).
            const UINT action = (!shift && !shortcut && key->vkCode == VK_CAPITAL)
                                    ? instance->caps_action.load(std::memory_order_relaxed)
                                    : (!shift && !shortcut && key->vkCode == VK_PAUSE)
                                          ? instance->pause_action.load(std::memory_order_relaxed)
                                          : 0;

            if (key->vkCode == VK_CAPITAL && down && !repeated && !action) {
                instance->hook_caps = !instance->hook_caps;
            } else if (key->vkCode != VK_CAPITAL) {
                // Sync directly with kernel CapsLock toggle state so Win+L / RDP / OS toggles never desync!
                instance->hook_caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
            }

            InputEvent event;
            event.vk = key->vkCode;
            event.scan = key->scanCode;
            event.flags = key->flags;
            event.down = down;
            event.shift = shift;
            event.caps = instance->hook_caps;
            event.shortcut = shortcut;
            event.target = capture_input_target();
            instance->last_hook_target = event.target;

            if (action) {
                if (down && !repeated) {
                    event.action = action;
                    instance->publish_input(event, epoch);
                }
                return 1;
            }

            if (down && is_typing_key(key->vkCode) && !shortcut) {
                instance->hook_last_typing_time.store(GetTickCount64(), std::memory_order_relaxed);
            }

            // Hold-and-replay Enter / Tab ONLY when a fresh word was just typed and auto-convert is active,
            // so chat apps/forms don't submit an unfixed word before conversion runs!
            if (down && !repeated && !shift && !shortcut &&
                (key->vkCode == VK_RETURN || key->vkCode == VK_TAB) &&
                instance->hook_word_end_enter_tab.load(std::memory_order_relaxed) &&
                instance->hook_can_hold_boundary.load(std::memory_order_relaxed)) {
                const ULONGLONG last_t = instance->hook_last_typing_time.load(std::memory_order_relaxed);
                if (last_t && (GetTickCount64() - last_t <= kEnterHoldFreshMs)) {
                    instance->hook_can_hold_boundary.store(false, std::memory_order_relaxed);
                    event.held_boundary = true;
                    instance->publish_input(event, epoch);
                    return 1;
                }
            }

            instance->publish_input(event, epoch);
        }
        return CallNextHookEx(instance ? instance->keyboard_hook : nullptr, code, message, data);
    }

    static LRESULT CALLBACK mouse_proc(int code, WPARAM message, LPARAM data) noexcept {
        if (code == HC_ACTION && instance &&
            (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN)) {
            instance->hook_can_hold_boundary.store(false, std::memory_order_relaxed);
            InputEvent event;
            event.reset = true;
            event.target = capture_input_target();
            instance->publish_input(event);
        }
        return CallNextHookEx(instance ? instance->mouse_hook : nullptr, code, message, data);
    }

    static void CALLBACK window_event_proc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) noexcept {
        if (!instance) return;
        const auto current = capture_input_target();
        if (current.foreground == instance->last_hook_target.foreground) return;
        instance->last_hook_target = current;
        instance->hook_can_hold_boundary.store(false, std::memory_order_relaxed);
        invalidate_input_protection();
        InputEvent input;
        input.reset = true;
        input.focus_only = true;
        input.target = current;
        instance->publish_input(input);
    }

    bool install_hooks() noexcept {
        instance = this;
        const HWND foreground = GetForegroundWindow();
        if (useful_foreground(foreground, message_window)) {
            last_foreground = foreground;
            last_foreground_proc = get_window_process_name(foreground);
        }
        const HINSTANCE module = GetModuleHandleW(nullptr);
        keyboard_hook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard_proc, module, 0);
        if (!keyboard_hook) return false;
        mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, mouse_proc, module, 0);
        if (!mouse_hook) {
            UnhookWindowsHookEx(keyboard_hook);
            keyboard_hook = nullptr;
            return false;
        }
        foreground_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                          nullptr, window_event_proc, 0, 0,
                                          WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        return true;
    }

    static DWORD WINAPI hook_main(void* context) noexcept {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        auto* self = static_cast<Impl*>(context);
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        for (int vk = 0; vk < 256; ++vk) self->hook_keys[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
        self->hook_keys[VK_CONTROL] = self->hook_keys[VK_SHIFT] = self->hook_keys[VK_MENU] = false;
        self->hook_caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
        const bool installed = self->install_hooks();
        SetEvent(self->hook_ready);
        if (installed) {
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                if (message.message == kReinstallHooksMessage) {
                    if (self->keyboard_hook) {
                        UnhookWindowsHookEx(self->keyboard_hook);
                        self->keyboard_hook = nullptr;
                    }
                    if (self->mouse_hook) {
                        UnhookWindowsHookEx(self->mouse_hook);
                        self->mouse_hook = nullptr;
                    }
                    if (self->foreground_hook) {
                        UnhookWinEvent(self->foreground_hook);
                        self->foreground_hook = nullptr;
                    }
                    self->hook_keys = {};
                    self->holding_keys.store(false, std::memory_order_release);
                    {
                        std::lock_guard<std::mutex> lock(self->held_mutex);
                        self->held_keys.clear();
                    }
                    self->hook_caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
                    self->hook_can_hold_boundary.store(false, std::memory_order_relaxed);
                    if (self->install_hooks()) {
                        log_event(L"hook: reinstalled after system resume/unlock");
                    } else {
                        log_event(L"hook: reinstall failed after system resume/unlock");
                    }
                    continue;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (self->keyboard_hook) UnhookWindowsHookEx(self->keyboard_hook);
        if (self->mouse_hook) UnhookWindowsHookEx(self->mouse_hook);
        if (self->foreground_hook) UnhookWinEvent(self->foreground_hook);
        return 0;
    }

    bool install() noexcept {
        start_input_protection();
        request_input_protection(capture_input_target());
        refresh_hotkeys();
        hook_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!hook_ready) return false;
        hook_thread = CreateThread(nullptr, 0, hook_main, this, 0, &hook_thread_id);
        if (!hook_thread) return false;
        WaitForSingleObject(hook_ready, INFINITE);
        return keyboard_hook != nullptr && mouse_hook != nullptr;
    }

    // Word-End Pipeline: Two-Caps, Numbers, Short-Word Context, and Upstream 3.5.1 Auto-Convert!
    void on_boundary_triggered() noexcept {
        if (pending_boundary_word.empty()) return;

        const std::vector<TypedKey> keys = std::move(pending_boundary_word);
        const auto input_target = pending_boundary_target;
        const DWORD b_vk = pending_boundary_vk;
        const DWORD b_scan = pending_boundary_scan;
        const DWORD b_flags = pending_boundary_flags;
        const bool held = pending_boundary_held;
        const HWND owner = pending_boundary_owner;
        const auto scheduled_gen = pending_boundary_generation;

        pending_boundary_word.clear();
        pending_boundary_vk = 0;
        pending_boundary_held = false;
        pending_boundary_owner = nullptr;

        struct HeldReinjectGuard {
            Impl* self;
            bool should_reinject;
            DWORD vk, scan, flags;
            ~HeldReinjectGuard() {
                if (should_reinject) self->reinject_boundary_key(vk, scan, flags);
            }
        } reinject{this, held, b_vk, b_scan, b_flags};

        if (!enabled) return;
        const HWND foreground = GetForegroundWindow();
        if (!foreground || foreground != owner || scheduled_gen != input_generation) return;
        if (!auto_allowed_for_window(foreground)) return;

        const HKL source = input_target.layout ? input_target.layout : current_layout();
        const HKL target = target_layout(source);
        if (!source || !target) return;

        std::wstring typed;
        if (!translate_keys(keys, keys.size(), source, typed) || typed.empty()) return;

        // If key was already delivered (Space), it sits in the field after the word (delete_extra = 1).
        // If key was held (Enter/Tab), it is NOT in the field yet (delete_extra = 0), and reinject delivers it after!
        const std::size_t delete_extra = held ? 0 : (b_vk == VK_SPACE ? 1 : 0);
        const std::wstring suffix_boundary = held ? L"" : (b_vk == VK_SPACE ? L" " : L"");

        // 1. Two initial capitals fix ("ПРивет" -> "Привет")
        if (settings && settings->fix_two_caps()) {
            if (auto two_caps = fix_two_caps(typed, source, true); two_caps && *two_caps != typed) {
                const std::wstring on_screen = typed + suffix_boundary;
                if (replace_typed_universal(typed.size() + delete_extra, *two_caps + suffix_boundary,
                                            input_target, nullptr, on_screen)) {
                    log_eventf(L"auto: fix_two_caps len=%zu app=%ls", typed.size(),
                               get_window_process_name(foreground).c_str());
                    record_conversion(*two_caps + suffix_boundary, on_screen,
                                      source, source, foreground, true, false);
                    return;
                }
            }
        }

        // 2. Number separator fix ("1ю8" -> "1.8", "5б2" -> "5,2")
        if (settings && settings->fix_numbers()) {
            if (auto num = fix_number(keys, typed, target); num && *num != typed) {
                const std::wstring on_screen = typed + suffix_boundary;
                if (replace_typed_universal(typed.size() + delete_extra, *num + suffix_boundary,
                                            input_target, nullptr, on_screen)) {
                    log_eventf(L"auto: fix_number len=%zu app=%ls", typed.size(),
                               get_window_process_name(foreground).c_str());
                    record_conversion(*num + suffix_boundary, on_screen,
                                      source, source, foreground, true, false);
                    return;
                }
            }
        }

        // 3. Auto-Conversion (Upstream 3.5.1 full pipeline)
        if (!settings || !settings->auto_convert()) return;

        std::wstring converted;
        if (!translate_keys(keys, keys.size(), target, converted) || converted.empty() || converted == typed) {
            return;
        }

        bool caps = true;
        for (const auto& k : keys) {
            if (!k.caps) {
                caps = false;
                break;
            }
        }

        const auto short_mode = settings->short_word_mode();
        if (typed.size() == 2 && short_mode == ShortWordMode::Off) {
            return;
        }

        auto never_fn = [](std::wstring_view w, void* ctx) noexcept -> bool {
            return static_cast<const Impl*>(ctx)->is_word_excepted(w);
        };

        const auto plan = plan_auto_convert(typed, converted, source, target, caps, never_fn, this);
        if (plan.should_convert) {
            std::wstring final_text = plan.replacement;
            if (settings->fix_two_caps() && plan.core_length >= 3) {
                const std::wstring_view core(final_text.data(), (std::min)(plan.core_length, final_text.size()));
                if (auto fixed_caps = fix_two_caps(core, target, true)) {
                    final_text = *fixed_caps + final_text.substr(core.size());
                }
            }

            // NeighborWords multi-token phrase-tail retroactive fix (PR #52 lineTail upgrade):
            // e.g. "dj gfitn " -> "во пашет ", "z yt vjue " -> "я не могу ", "Привет, dj gfitn " -> "Привет, во пашет ".
            std::wstring full_orig = typed;
            std::wstring full_repl = final_text;
            if (short_mode == ShortWordMode::NeighborWords) {
                const auto& line = buffer.current_line();
                const std::size_t cur_tail = keys.size() + (b_vk == VK_SPACE ? 1 : 0);
                if (line.size() > cur_tail) {
                    const std::size_t head_len = line.size() - cur_tail;
                    std::wstring head_typed;
                    if (translate_keys(line, head_len, source, head_typed) && head_typed.size() == head_len) {
                        const auto tail_plan = plan_phrase_tail(head_typed, source, target);
                        if (tail_plan.replace_char_count > 0 && tail_plan.replace_char_count <= head_typed.size()) {
                            const std::wstring_view pulled_orig =
                                std::wstring_view(head_typed).substr(head_typed.size() - tail_plan.replace_char_count);
                            full_orig = std::wstring(pulled_orig) + typed;
                            full_repl = tail_plan.replacement_prefix + final_text;
                        }
                    }
                }
            }

            const std::wstring on_screen = full_orig + suffix_boundary;
            if (replace_typed_universal(full_orig.size() + delete_extra, full_repl + suffix_boundary,
                                        input_target, target, on_screen)) {
                log_eventf(L"auto: convert len=%zu->%zu app=%ls", full_orig.size(), full_repl.size(),
                           get_window_process_name(foreground).c_str());
                record_conversion(full_repl + suffix_boundary, on_screen,
                                  target, source, foreground, true, false);
                if (settings->sound_on_switch()) MessageBeep(MB_OK);
                return;
            }
        }
    }

    // Upstream PR #52 Instant Conversion (on 3rd-6th keystroke, zero Bloom FP, with phrase-tail & Undo!).
    void on_instant_triggered(std::uint64_t generation) noexcept {
        if (!enabled || !settings || !settings->auto_convert() || !settings->instant_convert()) return;
        if (word_handled || suppress_auto_until_boundary || hands_off_until_boundary ||
            generation != input_generation) {
            return;
        }

        const auto keys = buffer.current_word();
        if (keys.size() < 3 || keys.size() > 6) return;

        const auto input_target = word_target;
        const HKL source = input_target.layout;
        const HKL target = target_layout(source);
        if (!source || !target) return;

        const LANGID src_lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(source)));
        const LANGID dst_lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(target)));
        if (!((src_lang == LANG_ENGLISH && dst_lang == LANG_RUSSIAN) ||
              (src_lang == LANG_RUSSIAN && dst_lang == LANG_ENGLISH))) {
            return;
        }

        std::wstring typed, converted;
        if (!translate_keys(keys, keys.size(), source, typed) ||
            !translate_keys(keys, keys.size(), target, converted)) {
            return;
        }

        bool caps = true;
        for (const auto& k : keys) {
            if (!k.caps) {
                caps = false;
                break;
            }
        }

        // Fast pure-memory check FIRST (~200 ns); pay for OS/policy checks ONLY on positive hit!
        if (!instant_switch::should_instant_convert(typed, converted, src_lang == LANG_RUSSIAN, caps)) {
            return;
        }

        // Complete-word system dictionary veto (~40 us, runs ONLY on <0.5% positive candidates):
        // If the 3..6 letters typed so far already form a valid complete word in the source language's
        // 200k+ Windows ISpellChecker dictionary (e.g. "вуз", "сми", "гост"), hold off!
        // (If the user continues typing a mistyped word like "вузф" -> "depa", letter 4 converts cleanly!)
        const std::wstring typed_low = lower_copy(typed);
        if (Dict::word_status(typed_low, source) == WordStatus::Valid) {
            log_eventf(L"instant: veto source-dict len=%zu", typed.size());
            return;
        }

        // Check exceptions (one-way prefix check because word is still being typed!) & window policy.
        if (is_prefix_excepted(typed) || is_prefix_excepted(converted)) return;
        if (!auto_allowed_for_window(input_target.foreground)) return;
        if (GetForegroundWindow() != input_target.foreground || generation != input_generation) return;

        // PR #52 Multi-word phrase-tail retroactive fix ("dj gfitn" -> "во пашет", "z yt vj" -> "я не мо")!
        std::wstring full_orig = typed;
        std::wstring full_conv = converted;
        if (settings->short_word_mode() == ShortWordMode::NeighborWords) {
            const auto& line = buffer.current_line();
            if (line.size() > keys.size()) {
                const std::size_t head_len = line.size() - keys.size();
                std::wstring head_typed;
                if (translate_keys(line, head_len, source, head_typed) && head_typed.size() == head_len) {
                    const auto tail_plan = plan_phrase_tail(head_typed, source, target);
                    if (tail_plan.replace_char_count > 0 && tail_plan.replace_char_count <= head_typed.size()) {
                        const std::wstring_view pulled_orig =
                            std::wstring_view(head_typed).substr(head_typed.size() - tail_plan.replace_char_count);
                        full_orig = std::wstring(pulled_orig) + typed;
                        full_conv = tail_plan.replacement_prefix + converted;
                    }
                }
            }
        }

        if (replace_typed_universal(full_orig.size(), full_conv, input_target, target, full_orig)) {
            log_eventf(L"instant: convert len=%zu->%zu app=%ls", full_orig.size(), full_conv.size(),
                       get_window_process_name(input_target.foreground).c_str());
            record_conversion(full_conv, full_orig, target, source, input_target.foreground, true, true);
            word_handled = true;
            suppress_auto_until_boundary = true;
            if (settings->sound_on_switch()) MessageBeep(MB_OK);
        }
    }

    void on_empty_check(std::uint64_t generation) noexcept {
        if (!enabled || !hands_off_until_boundary || generation != input_generation) return;
        if (probe_focused_field_empty()) {
            hands_off_until_boundary = false;
            fresh_typed_chars = 0;
            typed_unknown_history = false;
            log_event(L"hands_off: cleared (focused field confirmed empty via UIA)");
        }
    }

    void switch_layout_direct() noexcept {
        if (!enabled) return;
        if (is_protected_foreground()) return;
        const HKL source = current_layout();
        const HKL target = target_layout(source);
        if (!source || !target) return;

        const bool switched = switch_layout(target);
        log_eventf(L"switch: direct ok=%d", switched ? 1 : 0);
        clear_all();

        if (settings && settings->sound_on_switch()) {
            MessageBeep(MB_OK);
        }
    }

    bool convert_buffered_line() noexcept {
        const auto line_keys = buffer.current_line();
        if (line_keys.empty()) return false;
        const auto target = capture_input_target();
        if (!word_owner || target.foreground != word_owner) {
            clear_all();
            return false;
        }

        const HKL source = word_target.layout ? word_target.layout : target.layout;
        const HKL dest = target_layout(source);
        if (!source || !dest) return false;

        std::wstring original, converted;
        if (!translate_keys(line_keys, line_keys.size(), source, original) || original.empty()) return false;
        if (!translate_keys(line_keys, line_keys.size(), dest, converted) || converted.empty() ||
            converted == original) {
            converted = convert_text_bidirectional(original, source, dest);
        }
        if (converted.empty() || converted == original) return false;

        if (!replace_typed_universal(original.size(), converted, target, dest, original)) return false;

        record_conversion(std::move(converted), std::move(original), dest, source, target.foreground, false, false);
        if (settings && settings->sound_on_switch()) MessageBeep(MB_OK);
        return true;
    }

    bool convert_buffered_word() noexcept {
        const auto word = buffer.current_word();
        if (word.empty()) return false;
        const auto target = capture_input_target();
        if (!word_owner || target.foreground != word_owner) return false;

        const HKL source = word_target.layout ? word_target.layout : target.layout;
        const HKL dest = target_layout(source);
        if (!source || !dest) return false;

        std::size_t core_count = word.size();
        std::wstring suffix;
        while (core_count > 0) {
            wchar_t ch{};
            if (!translate_key(word[core_count - 1], source, ch) || !is_trailing_punctuation(ch)) break;
            suffix.insert(suffix.begin(), ch);
            --core_count;
        }
        if (core_count == 0) core_count = word.size(), suffix.clear();

        std::wstring original, converted;
        if (!translate_keys(word, core_count, source, original) ||
            !translate_keys(word, core_count, dest, converted) || converted.empty()) {
            return false;
        }
        original += suffix;
        converted += suffix;
        if (original == converted) return false;

        if (!replace_typed_universal(original.size(), converted, target, dest, original)) return false;

        record_conversion(std::move(converted), std::move(original), dest, source, target.foreground, false, false);
        if (settings && settings->sound_on_switch()) MessageBeep(MB_OK);
        return true;
    }

    bool convert_prev_word_boundary() noexcept {
        if (prev_word.empty() || boundary_count <= 0) return false;
        const auto target = capture_input_target();
        if (!word_owner || word_owner != target.foreground) return false;

        const HKL source = word_target.layout ? word_target.layout : target.layout;
        const HKL dest = target_layout(source);
        if (!source || !dest) return false;

        std::size_t core_count = prev_word.size();
        std::wstring suffix;
        while (core_count > 0) {
            wchar_t ch{};
            if (!translate_key(prev_word[core_count - 1], source, ch) || !is_trailing_punctuation(ch)) break;
            suffix.insert(suffix.begin(), ch);
            --core_count;
        }
        if (core_count == 0) core_count = prev_word.size(), suffix.clear();

        std::wstring original, converted;
        if (!translate_keys(prev_word, core_count, source, original) ||
            !translate_keys(prev_word, core_count, dest, converted) || converted.empty()) {
            return false;
        }
        original += suffix;
        converted += suffix;
        const std::wstring spaces(static_cast<std::size_t>(boundary_count), L' ');

        if (!replace_typed_universal(original.size() + spaces.size(), converted + spaces, target, dest,
                                     original + spaces)) {
            return false;
        }
        record_conversion(converted + spaces, original + spaces, dest, source, target.foreground, false, false);
        if (settings && settings->sound_on_switch()) MessageBeep(MB_OK);
        return true;
    }

    bool perform_undo() noexcept {
        if (!undo_available || screen_text.empty() || alternate_text.empty()) return false;
        const auto target = capture_input_target();
        if (!target.foreground || (undo_owner && target.foreground != undo_owner)) {
            clear_all();
            return false;
        }

        const std::wstring cur = screen_text;
        const std::wstring prev = alternate_text;
        const HKL cur_layout = screen_layout;
        const HKL prev_layout = alternate_layout;
        const bool was_auto = last_conversion_was_auto;
        const bool was_instant = last_conversion_was_instant;

        if (!replace_typed_universal(cur.size(), prev, target, prev_layout, cur)) {
            clear_all();
            return false;
        }

        // Session Auto-Learning: ONLY learn complete words (never 3..6-char instant prefixes,
        // which would poison prefix matching for an entire word family like "ghb" -> all "при-"!).
        if (was_auto && !was_instant) {
            std::wstring_view raw = prev;
            while (!raw.empty() && raw.back() == L' ') raw.remove_suffix(1);
            const auto sp = raw.find_last_of(L' ');
            if (sp != std::wstring_view::npos) raw.remove_prefix(sp + 1);
            if (raw.size() >= 2) {
                session_exceptions.insert(lower_copy(raw));
                last_auto_word_orig.assign(raw);
            }
        }

        log_eventf(L"undo: len=%zu->%zu was_auto=%d was_instant=%d", cur.size(), prev.size(),
                   was_auto ? 1 : 0, was_instant ? 1 : 0);
        record_conversion(prev, cur, prev_layout, cur_layout, target.foreground, false, false);
        if (was_instant) {
            suppress_auto_until_boundary = true;
            hands_off_until_boundary = true;
            word_handled = true;
        }
        if (settings && settings->sound_on_switch()) MessageBeep(MB_OK);
        return true;
    }

    void convert_or_undo() noexcept {
        if (!enabled) return;
        if (!wait_physical_modifiers_up(60)) {
            log_event(L"trigger: aborted (physical modifiers held)");
            return;
        }
        if (is_protected_foreground()) return;

        // 1. Undo / Reconvert immediately after a conversion (works in ALL apps!)
        if (undo_available && buffer.is_line_empty()) {
            if (perform_undo()) return;
        }

        // 2. If buffer is empty, check for active text selection first (e.g. highlighted with mouse / Shift+Arrows).
        bool selection_checked = false;
        if (buffer.is_line_empty()) {
            selection_checked = true;
            bool had_sel = false;
            if (convert_selection(true, &had_sel)) {
                if (settings && settings->sound_on_switch()) MessageBeep(MB_OK);
                return;
            }
            if (had_sel) return;
        }

        const ConversionScope scope = settings ? settings->conversion_scope() : ConversionScope::Word;
        const TriggerAction action = decide_trigger_action(
            scope, undo_available, buffer.current_word().size(), buffer.current_line().size());

        switch (action) {
            case TriggerAction::Reconvert:
                if (perform_undo()) return;
                break;
            case TriggerAction::BufferedLine:
                if (convert_buffered_line()) return;
                break;
            case TriggerAction::BufferedWord:
                if (convert_buffered_word()) return;
                break;
            case TriggerAction::SystemLine:
                convert_line();
                return;
            case TriggerAction::SelectedText:
            default:
                break;
        }

        // Word mode right after Space: convert the word before the space(s).
        if (scope == ConversionScope::Word && buffer.is_empty() && !prev_word.empty() && boundary_count > 0) {
            if (convert_prev_word_boundary()) return;
        }

        // Fallback: check selection once (if not already probed), otherwise switch layout directly.
        if (!selection_checked) {
            bool had_sel = false;
            if (convert_selection(true, &had_sel)) {
                if (settings && settings->sound_on_switch()) MessageBeep(MB_OK);
                return;
            }
            if (had_sel) return;
        }
        switch_layout_direct();
    }

    void convert_line() noexcept {
        if (!enabled || !wait_physical_modifiers_up(60)) return;
        restore_target_focus(last_foreground, message_window);
        if (is_protected_foreground()) return;
        const auto target = capture_input_target();
        if (!target.foreground) return;

        bool had_sel = false;
        if (convert_selection(true, &had_sel, &target)) return;
        if (had_sel) return;

        if (!buffer.is_line_empty() && convert_buffered_line()) return;

        // Never send Home -> Shift+End + Ctrl+C to standalone or integrated xterm.js terminals!
        if (is_terminal_window(target.foreground) || is_focused_xterm_terminal(target.foreground)) {
            switch_layout_direct();
            return;
        }

        // Select current line via Home -> Shift+End and convert through protected clipboard.
        INPUT sel[] = {
            key_input(VK_HOME, 0, 0),
            key_input(VK_HOME, 0, KEYEVENTF_KEYUP),
            key_input(VK_LSHIFT, 0, 0),
            key_input(VK_END, 0, 0),
            key_input(VK_END, 0, KEYEVENTF_KEYUP),
            key_input(VK_LSHIFT, 0, KEYEVENTF_KEYUP),
        };
        SendInput(static_cast<UINT>(std::size(sel)), sel, sizeof(INPUT));
        sleep_precise_ms(20);
        convert_selection(true, nullptr, &target);
    }

    void change_case() noexcept {
        if (!enabled || !wait_physical_modifiers_up(60)) return;
        restore_target_focus(last_foreground, message_window);
        if (is_protected_foreground()) return;
        const auto target = capture_input_target();
        if (!target.foreground) return;

        bool had_sel = false;
        if (convert_selection(false, &had_sel, &target, true)) return;
        if (had_sel) return;

        // Multi-tap buffered case cycling: repeated presses cycle lower -> UPPER -> Title -> lower!
        if (!case_screen_word.empty() && case_owner == target.foreground && buffer.is_empty()) {
            const std::wstring cur = case_screen_word;
            const std::wstring next = next_case(cur);
            if (next != cur && replace_typed_universal(cur.size(), next, target, nullptr, cur)) {
                case_screen_word = next;
                case_owner = target.foreground;
                return;
            }
        }

        if (!buffer.is_empty() && word_owner == target.foreground) {
            const HKL layout = word_target.layout ? word_target.layout : target.layout;
            std::wstring original;
            if (translate_keys(buffer.current_word(), buffer.current_word().size(), layout, original) &&
                !original.empty()) {
                const std::wstring next = next_case(original);
                if (next != original && replace_typed_universal(original.size(), next, target, nullptr, original)) {
                    clear_all();
                    case_screen_word = next;
                    case_owner = target.foreground;
                }
            }
        }
    }

    ~Impl() {
        holding_keys.store(false, std::memory_order_release);
        if (hook_thread) {
            PostThreadMessageW(hook_thread_id, WM_QUIT, 0, 0);
            WaitForSingleObject(hook_thread, 2000);
            CloseHandle(hook_thread);
        }
        if (hook_ready) CloseHandle(hook_ready);
        if (hook_thread) stop_input_protection();
        if (instance == this) instance = nullptr;
    }
};

Engine::Impl* Engine::Impl::instance = nullptr;

#ifdef RUSWITCHER_TESTING
bool run_engine_state_tests() {
    // 1. Record conversion & clear_all
    Engine::Impl state(nullptr, nullptr);
    state.record_conversion(L"привет", L"ghbdtn", nullptr, nullptr, nullptr, true, false);
    if (!state.undo_available || state.screen_text != L"привет" || state.alternate_text != L"ghbdtn") {
        return false;
    }
    if (state.last_auto_word_orig != L"ghbdtn") return false;
    state.clear_all();
    if (state.undo_available || !state.screen_text.empty() || !state.alternate_text.empty()) return false;

    // 2. Numpad / navigation keys invalidate buffer
    for (DWORD vk = VK_NUMPAD0; vk <= VK_DIVIDE; ++vk) {
        if (!invalidates_buffer(vk)) return false;
    }

    // 3. Disabled engine ignores keystrokes
    state.enabled = false;
    state.on_key_down('A', 0, 0, false);
    if (!state.buffer.is_empty()) return false;

    // 4. Double-tap hold-time guard (upstream bf0f63f):
    //    Holding Ctrl for 500ms must NOT count as a tap!
    state.enabled = true;
    state.event_time = 1000;
    state.on_key_down(VK_LCONTROL, 0, 0, false);
    state.event_time = 1500;  // Held 500ms (> kMaxTapHoldMs)
    state.on_key_up(VK_LCONTROL);
    if (state.ctrl_tracker.last_tap != 0) return false;

    // Quick tap (80ms) DOES arm last_tap, and second quick tap within window triggers kTriggerMessage!
    state.event_time = 2000;
    state.on_key_down(VK_LCONTROL, 0, 0, false);
    state.event_time = 2080;
    state.on_key_up(VK_LCONTROL);
    if (state.ctrl_tracker.last_tap != 2080) return false;
    state.event_time = 2200;
    state.on_key_down(VK_LCONTROL, 0, 0, false);
    state.event_time = 2260;
    state.on_key_up(VK_LCONTROL);
    if (!state.action_pending || state.action_kind != kTriggerMessage) return false;
    state.action_pending = false;

    // 5. Backspace updates word & line buffer instead of wiping everything!
    const HKL en = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04090409));
    state.event_target = {reinterpret_cast<HWND>(1), reinterpret_cast<HWND>(1), 1, en};
    state.word_owner = state.event_target.foreground;
    state.word_target = state.event_target;
    state.buffer.append(TypedKey{'A', 0x1E, false, false});
    state.buffer.append(TypedKey{'B', 0x30, false, false});
    state.buffer.append(TypedKey{'C', 0x2E, false, false});
    state.event_shortcut = false;
    state.on_key_down(VK_BACK, 0x0E, 0, false);
    if (state.buffer.current_word().size() != 2 || state.buffer.current_line().size() != 2) {
        return false;
    }

    // 6. Session exception learning & strict one-way prefix exception matching:
    //    Short exception "го" MUST NOT block longer prefix "гол" ("голова")!
    state.session_exceptions.insert(L"рщгыу");
    state.session_exceptions.insert(L"го");
    if (!state.is_word_excepted(L"РЩГЫУ")) return false;
    if (!state.is_prefix_excepted(L"рщг")) return false;
    if (!state.is_word_excepted(L"го")) return false;
    if (state.is_prefix_excepted(L"гол")) return false;  // Regression guard for symmetric std::min bug!
    if (state.is_word_excepted(L"ghbdtn")) return false;

    // 7. Instant conversion record_conversion MUST NOT poison last_auto_word_orig with 3-char stub!
    state.last_auto_word_orig.clear();
    state.record_conversion(L"при", L"ghb", nullptr, nullptr, nullptr, true, true /* was_instant */);
    if (!state.last_auto_word_orig.empty()) return false;

    // 8. Mid-edit hands_off_until_boundary engages on arrow navigation and clears on Space while preserving buffer!
    state.clear_all();
    state.hands_off_until_boundary = false;
    state.on_key_down(VK_LEFT, 0x4B, LLKHF_EXTENDED, false);
    if (!state.hands_off_until_boundary) return false;
    state.on_key_down('G', 0x22, 0, false);
    state.on_key_down('H', 0x23, 0, false);
    if (state.buffer.current_word().size() != 2 || !state.hands_off_until_boundary) return false;
    state.on_key_down(VK_SPACE, 0x39, 0, false);
    if (state.hands_off_until_boundary) return false;

    return true;
}
#endif

Engine::Engine(HWND message_window, Settings* settings) noexcept
    : impl_(new Impl(message_window, settings)) {}
Engine::~Engine() { delete impl_; }
bool Engine::install() noexcept { return impl_->install(); }
void Engine::convert_or_undo() noexcept { impl_->convert_or_undo(); }
void Engine::switch_layout_direct() noexcept { impl_->switch_layout_direct(); }
void Engine::convert_line() noexcept { impl_->convert_line(); }
void Engine::change_case() noexcept { impl_->change_case(); }
void Engine::on_boundary_triggered() noexcept { impl_->on_boundary_triggered(); }
void Engine::on_instant_triggered(std::uint64_t generation) noexcept { impl_->on_instant_triggered(generation); }
void Engine::on_empty_check(std::uint64_t generation) noexcept { impl_->on_empty_check(generation); }
void Engine::drain_input() noexcept { impl_->drain_input(); }
void Engine::refresh_hotkeys() noexcept { impl_->refresh_hotkeys(); }
void Engine::poll_deferred() noexcept { impl_->poll_deferred(); }
bool Engine::consume_action(UINT message, std::uint64_t id) noexcept { return impl_->consume_action(message, id); }
void Engine::clear_session_exceptions() noexcept { impl_->session_exceptions.clear(); }
std::size_t Engine::session_exceptions_count() const noexcept { return impl_->session_exceptions.size(); }

void Engine::reinstall_hooks() noexcept {
    if (!impl_->hook_thread_id) return;
    impl_->clear_all();
    impl_->ctrl_tracker = {};
    impl_->shift_tracker = {};
    impl_->alt_tracker = {};
    PostThreadMessageW(impl_->hook_thread_id, kReinstallHooksMessage, 0, 0);
}

bool Engine::is_typing_idle(ULONGLONG min_idle_ms) const noexcept {
    const ULONGLONG last = impl_->hook_last_typing_time.load(std::memory_order_relaxed);
    if (!last) return true;
    return (GetTickCount64() - last) >= min_idle_ms;
}

void Engine::set_enabled(bool enabled) noexcept {
    impl_->hook_enabled.store(false, std::memory_order_release);
    impl_->refresh_hotkeys();
    impl_->enable_epoch.fetch_add(1, std::memory_order_acq_rel);
    impl_->action_pending = false;
    impl_->suppress_auto_until_boundary = false;
    impl_->enabled = enabled;
    impl_->clear_all();
    impl_->ctrl_tracker = {};
    impl_->shift_tracker = {};
    impl_->alt_tracker = {};
    impl_->hook_enabled.store(enabled, std::memory_order_release);
}

bool Engine::enabled() const noexcept { return impl_->enabled; }

void Engine::set_layout_pair(HKL first, HKL second) noexcept {
    impl_->first_layout = first;
    impl_->second_layout = second;
    impl_->clear_all();
}

void Engine::remember_foreground() noexcept {
    const HWND current = GetForegroundWindow();
    if (useful_foreground(current, impl_->message_window)) {
        impl_->last_foreground = current;
        impl_->last_foreground_proc = get_window_process_name(current);
    }
}

std::wstring Engine::last_foreground_process() const {
    return impl_->last_foreground_proc;
}

std::wstring Engine::last_auto_word() const {
    return impl_->last_auto_word_orig;
}

HKL Engine::active_layout() const noexcept {
    return current_layout();
}

}  // namespace ruswitcher
