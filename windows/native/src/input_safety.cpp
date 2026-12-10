#include "input_safety.h"

#include <objbase.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace ruswitcher {
namespace {

constexpr LONG_PTR kPasswordStyle = ES_PASSWORD;

constexpr std::wstring_view kPasswordManagers[] = {
    L"1password.exe",
    L"bitwarden.exe",
    L"keepass.exe",
    L"keepassxc.exe",
    L"enpass.exe",
    L"dashlane.exe",
    L"lastpass.exe",
    L"nordpass.exe",
    L"roboform.exe",
    L"protonpass.exe"
};

constexpr std::wstring_view kTerminalProcesses[] = {
    L"windowsterminal.exe",
    L"wt.exe",
    L"cmd.exe",
    L"powershell.exe",
    L"pwsh.exe",
    L"conhost.exe",
    L"openconsole.exe",
    L"bash.exe",
    L"wsl.exe",
    L"mintty.exe",
    L"alacritty.exe",
    L"wezterm-gui.exe",
    L"kitty.exe",
    L"putty.exe",
    L"tabby.exe",
    L"hyper.exe",
    L"conemu64.exe",
    L"conemu.exe",
    L"cmder.exe"
};

constexpr std::wstring_view kCodeEditors[] = {
    L"code.exe",
    L"code - insiders.exe",
    L"vscodium.exe",
    L"codium.exe",
    L"devenv.exe",
    L"sublime_text.exe",
    L"notepad++.exe",
    L"cursor.exe",
    L"windsurf.exe",
    L"zed.exe",
    L"antigravity.exe",
    L"idea64.exe",
    L"pycharm64.exe",
    L"clion64.exe",
    L"webstorm64.exe",
    L"rider64.exe",
    L"goland64.exe",
    L"phpstorm64.exe",
    L"datagrip64.exe",
    L"studio64.exe"
};

constexpr std::wstring_view kRemoteDesktopProcesses[] = {
    L"mstsc.exe",
    L"teamviewer.exe",
    L"anydesk.exe",
    L"rustdesk.exe",
    L"parsec.exe",
    L"moonlight.exe",
    L"vncviewer.exe",
    L"radmin.exe"
};

constexpr std::wstring_view kBrowserProcesses[] = {
    L"chrome.exe",
    L"msedge.exe",
    L"firefox.exe",
    L"brave.exe",
    L"opera.exe",
    L"vivaldi.exe",
    L"yandex.exe",
    L"arc.exe",
    L"zen.exe",
    L"waterfox.exe",
    L"thorium.exe"
};

constexpr ULONGLONG kUiaCacheLifetimeMs = 1500;
constexpr DWORD kProviderTimeoutMs = 120;

std::atomic<ULONGLONG> g_focus_sequence{0};
std::atomic<ULONGLONG> g_confirmed_focus_sequence{0};

#ifdef RUSWITCHER_DESKTOP_TEST
std::atomic<DWORD> g_desktop_test_process{0};
std::atomic<HWND> g_desktop_test_foreground{nullptr};
std::atomic<HWND> g_desktop_test_focused{nullptr};
#endif

bool same_target_hwnds(const InputTarget& a, const InputTarget& b) noexcept {
    return a.foreground == b.foreground && a.focused == b.focused && a.thread == b.thread;
}

enum class NativePasswordCheck { Unknown, NotPassword, Password };

NativePasswordCheck check_native_password_style(HWND focused) noexcept {
    if (!focused || !IsWindow(focused)) return NativePasswordCheck::Unknown;
    wchar_t window_class[64]{};
    if (!GetClassNameW(focused, window_class, static_cast<int>(std::size(window_class)))) {
        return NativePasswordCheck::Unknown;
    }
    if (_wcsicmp(window_class, L"Edit") != 0 &&
        _wcsicmp(window_class, L"RichEdit") != 0 &&
        _wcsicmp(window_class, L"RichEdit20A") != 0 &&
        _wcsicmp(window_class, L"RichEdit20W") != 0 &&
        _wcsicmp(window_class, L"RICHEDIT50W") != 0 &&
        _wcsicmp(window_class, L"RichEditD2D") != 0 &&
        _wcsicmp(window_class, L"RichEditD2DPT") != 0) {
        return NativePasswordCheck::Unknown;
    }
    const LONG_PTR style = GetWindowLongPtrW(focused, GWL_STYLE);
    return (style & kPasswordStyle) != 0 ? NativePasswordCheck::Password
                                         : NativePasswordCheck::NotPassword;
}

struct UiaCache {
    InputTarget requested{};
    InputTarget cached{};
    ULONGLONG expires{};
    bool is_password{false};
    bool pending{false};
};

struct ProtectionState {
    std::mutex mutex;
    UiaCache cache;
    std::atomic<bool> stopped{false};
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~ProtectionState() {
        if (wake) CloseHandle(wake);
    }
};

std::mutex g_service_mutex;
std::shared_ptr<ProtectionState> g_protection;
std::weak_ptr<ProtectionState> g_retiring;

std::shared_ptr<ProtectionState> protection_state() noexcept {
    std::unique_lock lock(g_service_mutex, std::try_to_lock);
    return lock.owns_lock() ? g_protection : nullptr;
}

bool probe_uia_is_password(IUIAutomation2* automation,
                           IUIAutomationCacheRequest* cache_req) noexcept {
    if (!automation || !cache_req) return false;
    Microsoft::WRL::ComPtr<IUIAutomationElement> element;
    if (FAILED(automation->GetFocusedElementBuildCache(cache_req, &element)) || !element) {
        return false;
    }
    VARIANT value{};
    const HRESULT hr = element->GetCachedPropertyValueEx(UIA_IsPasswordPropertyId, TRUE, &value);
    const bool is_pwd = SUCCEEDED(hr) && value.vt == VT_BOOL && value.boolVal == VARIANT_TRUE;
    VariantClear(&value);
    return is_pwd;
}

void protection_worker(std::shared_ptr<ProtectionState> state) noexcept {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        Microsoft::WRL::ComPtr<IUIAutomation2> automation;
        Microsoft::WRL::ComPtr<IUIAutomationCacheRequest> cache_req;
        if (SUCCEEDED(com) &&
            SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&automation))) &&
            SUCCEEDED(automation->put_ConnectionTimeout(kProviderTimeoutMs)) &&
            SUCCEEDED(automation->put_TransactionTimeout(kProviderTimeoutMs)) &&
            SUCCEEDED(automation->CreateCacheRequest(&cache_req))) {
            cache_req->AddProperty(UIA_IsPasswordPropertyId);
        }

        while (!state->stopped.load(std::memory_order_acquire)) {
            InputTarget job{};
            bool has_job = false;
            {
                std::lock_guard lock(state->mutex);
                if (state->cache.pending) {
                    job = state->cache.requested;
                    state->cache.pending = false;
                    has_job = true;
                }
            }
            if (!has_job) {
                if (WaitForSingleObject(state->wake, INFINITE) != WAIT_OBJECT_0) break;
                continue;
            }

            bool is_pwd = false;
            if (job.foreground && job.focused) {
                const auto native = check_native_password_style(job.focused);
                if (native == NativePasswordCheck::Password) {
                    is_pwd = true;
                } else if (native == NativePasswordCheck::Unknown && automation && cache_req) {
                    try {
                        is_pwd = probe_uia_is_password(automation.Get(), cache_req.Get());
                    } catch (...) {
                        is_pwd = false;
                    }
                }
            }

            {
                std::lock_guard lock(state->mutex);
                if (same_target_hwnds(job, state->cache.requested)) {
                    state->cache.cached = job;
                    state->cache.is_password = is_pwd;
                    state->cache.expires = GetTickCount64() + kUiaCacheLifetimeMs;
                }
            }
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
}

struct UwpChildSearch {
    DWORD host_pid{};
    HWND found{};
};

BOOL CALLBACK find_uwp_core_window(HWND child, LPARAM lparam) noexcept {
    auto* search = reinterpret_cast<UwpChildSearch*>(lparam);
    DWORD pid = 0;
    GetWindowThreadProcessId(child, &pid);
    if (pid && pid != search->host_pid) {
        wchar_t cls[64]{};
        if (GetClassNameW(child, cls, static_cast<int>(std::size(cls))) &&
            _wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0) {
            search->found = child;
            return FALSE;
        }
    }
    return TRUE;
}

bool match_in_list(std::wstring_view name, const std::wstring_view* list, std::size_t count) noexcept {
    if (name.empty()) return false;
    for (std::size_t i = 0; i < count; ++i) {
        if (name == list[i]) return true;
    }
    return false;
}

}  // namespace

void sleep_precise_ms(DWORD ms) noexcept {
    if (ms == 0) return;
    thread_local HANDLE timer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) {
        Sleep(ms);
        return;
    }
    LARGE_INTEGER due{};
    due.QuadPart = -10000LL * static_cast<LONGLONG>(ms);
    if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
        WaitForSingleObject(timer, ms + 50);
    } else {
        Sleep(ms);
    }
}

std::wstring get_window_process_name(HWND window) noexcept {
    if (!window || !IsWindow(window)) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid) return {};

    // For UWP ApplicationFrameHost, resolve the real hosted CoreWindow's process name!
    wchar_t cls[64]{};
    if (GetClassNameW(window, cls, static_cast<int>(std::size(cls))) &&
        _wcsicmp(cls, L"ApplicationFrameWindow") == 0) {
        UwpChildSearch search{pid, nullptr};
        EnumChildWindows(window, find_uwp_core_window, reinterpret_cast<LPARAM>(&search));
        if (search.found) {
            DWORD child_pid = 0;
            GetWindowThreadProcessId(search.found, &child_pid);
            if (child_pid) pid = child_pid;
        }
    }

    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};

    wchar_t path[MAX_PATH]{};
    DWORD size = static_cast<DWORD>(std::size(path));
    if (!QueryFullProcessImageNameW(process, 0, path, &size)) {
        CloseHandle(process);
        return {};
    }
    CloseHandle(process);

    std::wstring_view full(path, size);
    const auto last_slash = full.find_last_of(L"\\/");
    std::wstring name(last_slash != std::wstring_view::npos ? full.substr(last_slash + 1) : full);
    if (!name.empty()) {
        CharLowerBuffW(name.data(), static_cast<DWORD>(name.size()));
    }
    return name;
}

bool is_password_manager(std::wstring_view process_name) noexcept {
    return match_in_list(process_name, kPasswordManagers, std::size(kPasswordManagers));
}

bool is_terminal_process(std::wstring_view process_name) noexcept {
    return match_in_list(process_name, kTerminalProcesses, std::size(kTerminalProcesses));
}

bool is_terminal_window(HWND window) noexcept {
    if (!window || !IsWindow(window)) return false;
    wchar_t cls[64]{};
    if (GetClassNameW(window, cls, static_cast<int>(std::size(cls)))) {
        if (_wcsicmp(cls, L"ConsoleWindowClass") == 0 ||
            _wcsicmp(cls, L"CASCADIA_HOSTING_WINDOW_CLASS") == 0 ||
            _wcsicmp(cls, L"mintty") == 0 ||
            _wcsicmp(cls, L"VirtualConsoleClass") == 0 ||
            _wcsicmp(cls, L"PuTTY") == 0) {
            return true;
        }
    }
    return is_terminal_process(get_window_process_name(window));
}

bool is_code_editor(std::wstring_view process_name) noexcept {
    return match_in_list(process_name, kCodeEditors, std::size(kCodeEditors));
}

bool is_remote_desktop_process(std::wstring_view process_name) noexcept {
    return match_in_list(process_name, kRemoteDesktopProcesses, std::size(kRemoteDesktopProcesses));
}

bool is_browser_process(std::wstring_view process_name) noexcept {
    return match_in_list(process_name, kBrowserProcesses, std::size(kBrowserProcesses));
}

bool is_winui_notepad(std::wstring_view process_name, HWND focused) noexcept {
    if (process_name == L"notepad.exe") return true;
    if (focused && IsWindow(focused)) {
        wchar_t cls[64]{};
        if (GetClassNameW(focused, cls, static_cast<int>(std::size(cls))) &&
            _wcsicmp(cls, L"RichEditD2DPT") == 0) {
            return true;
        }
    }
    return false;
}

bool is_fullscreen_game(HWND foreground) noexcept {
    if (!foreground || !IsWindow(foreground)) return false;
    wchar_t cls[64]{};
    if (GetClassNameW(foreground, cls, static_cast<int>(std::size(cls)))) {
        if (_wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0 ||
            _wcsicmp(cls, L"Shell_TrayWnd") == 0 || _wcsicmp(cls, L"ApplicationFrameWindow") == 0) {
            return false;
        }
    }
    // Never treat browsers, editors, or terminals in fullscreen/F11 mode as games.
    const auto proc = get_window_process_name(foreground);
    if (proc == L"explorer.exe" || is_browser_process(proc) || is_code_editor(proc) ||
        is_terminal_process(proc)) {
        return false;
    }

    const LONG style = GetWindowLongW(foreground, GWL_STYLE);
    // Real borderless/exclusive fullscreen games drop WS_CAPTION / WS_THICKFRAME.
    if ((style & WS_CAPTION) == WS_CAPTION) return false;

    RECT wr{};
    if (!GetWindowRect(foreground, &wr)) return false;
    HMONITOR mon = MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST);
    if (!mon) return false;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return false;

    return wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
           wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
}

bool is_auto_convert_denied(std::wstring_view process_name, bool allow_in_code_editors) noexcept {
    if (is_password_manager(process_name)) return true;
    if (is_terminal_process(process_name)) return true;
    if (is_remote_desktop_process(process_name)) return true;
    if (!allow_in_code_editors && is_code_editor(process_name)) return true;
    return false;
}

bool is_denied_process(std::wstring_view process_name) noexcept {
    return is_password_manager(process_name);
}

InputTarget capture_input_target() noexcept {
    InputTarget target;
    target.foreground = GetForegroundWindow();
    if (!target.foreground || !IsWindow(target.foreground)) return {};

    DWORD fg_pid = 0;
    const DWORD fg_tid = GetWindowThreadProcessId(target.foreground, &fg_pid);
    if (!fg_tid) return {};

    // UWP apps live inside ApplicationFrameWindow; the real input thread belongs to CoreWindow.
    wchar_t cls[64]{};
    if (GetClassNameW(target.foreground, cls, static_cast<int>(std::size(cls))) &&
        _wcsicmp(cls, L"ApplicationFrameWindow") == 0) {
        UwpChildSearch search{fg_pid, nullptr};
        EnumChildWindows(target.foreground, find_uwp_core_window, reinterpret_cast<LPARAM>(&search));
        if (search.found) {
            target.focused = search.found;
            target.thread = GetWindowThreadProcessId(search.found, nullptr);
            if (target.thread) target.layout = GetKeyboardLayout(target.thread);
            return target;
        }
    }

    GUITHREADINFO gui{sizeof(gui)};
    if (GetGUIThreadInfo(fg_tid, &gui) && gui.hwndFocus && IsWindow(gui.hwndFocus)) {
        target.focused = gui.hwndFocus;
        target.thread = GetWindowThreadProcessId(target.focused, nullptr);
    }

    // Fallback: consoles (Windows Terminal, ConHost), Electron canvases, DirectX apps
    // often report gui.hwndFocus == nullptr. Fall back cleanly to foreground window & thread!
    if (!target.focused || !target.thread) {
        target.focused = target.foreground;
        target.thread = fg_tid;
    }

    target.layout = GetKeyboardLayout(target.thread);
    if (!target.layout && target.thread != fg_tid) {
        target.layout = GetKeyboardLayout(fg_tid);
    }
    return target;
}

bool input_target_matches(const InputTarget& target) noexcept {
    if (!target.foreground || !target.focused || !target.thread) return false;
    const auto current = capture_input_target();
    return current.foreground == target.foreground && current.focused == target.focused &&
           current.thread == target.thread;
}

bool physical_modifiers_down() noexcept {
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_MENU) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
}

bool is_protected_foreground() noexcept {
    const auto target = capture_input_target();
    if (!target.foreground || !target.focused) return true;

#ifdef RUSWITCHER_DESKTOP_TEST
    DWORD process{};
    GetWindowThreadProcessId(target.foreground, &process);
    if (process != GetCurrentProcessId() && process != g_desktop_test_process.load()) return true;
#endif

    // 1. Synchronous zero-latency checks: password managers & Win32 ES_PASSWORD controls.
    const auto proc = get_window_process_name(target.foreground);
    if (is_password_manager(proc)) return true;

    const auto native = check_native_password_style(target.focused);
    if (native == NativePasswordCheck::Password) return true;
    if (native == NativePasswordCheck::NotPassword) return false;

    // 2. Cached async UIA IsPassword verdict (fails OPEN if UIA unavailable/timed out).
    auto state = protection_state();
    if (!state || state->stopped.load(std::memory_order_acquire)) return false;
    std::unique_lock lock(state->mutex, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    if (same_target_hwnds(target, state->cache.cached) && GetTickCount64() < state->cache.expires) {
        return state->cache.is_password;
    }
    return false;
}

bool safe_input_target(const InputTarget& target) noexcept {
    if (!input_target_matches(target)) return false;
    if (physical_modifiers_down()) return false;
    return !is_protected_foreground();
}

void start_input_protection() noexcept {
    try {
        std::lock_guard lock(g_service_mutex);
        if (g_protection || !g_retiring.expired()) return;
        auto state = std::make_shared<ProtectionState>();
        if (!state->wake) return;
        std::thread worker(protection_worker, state);
        worker.detach();
        g_protection = std::move(state);
    } catch (...) {}
}

void stop_input_protection() noexcept {
    std::shared_ptr<ProtectionState> state;
    {
        std::lock_guard lock(g_service_mutex);
        state = std::move(g_protection);
        if (state) g_retiring = state;
    }
    if (state) {
        state->stopped.store(true, std::memory_order_release);
        SetEvent(state->wake);
    }
}

void request_input_protection(const InputTarget& target) noexcept {
    if (!target.foreground || !target.focused) return;
    if (check_native_password_style(target.focused) != NativePasswordCheck::Unknown) return;
    auto state = protection_state();
    if (!state || state->stopped.load(std::memory_order_acquire)) return;
    std::unique_lock lock(state->mutex, std::try_to_lock);
    if (!lock.owns_lock()) return;
    const auto now = GetTickCount64();
    if (same_target_hwnds(target, state->cache.cached) && now + 300 < state->cache.expires) return;
    if (same_target_hwnds(target, state->cache.requested) && state->cache.pending) return;
    state->cache.requested = target;
    state->cache.pending = true;
    SetEvent(state->wake);
}

bool protection_refresh_pending(const InputTarget&) noexcept {
    // Never stall keystroke processing waiting on slow cross-process UIA providers.
    return false;
}

std::uint64_t input_protection_generation() noexcept {
    return g_focus_sequence.load(std::memory_order_relaxed);
}

std::uint64_t confirmed_input_focus_generation() noexcept {
    return g_confirmed_focus_sequence.load(std::memory_order_relaxed);
}

#ifdef RUSWITCHER_DESKTOP_TEST
void set_desktop_test_process(DWORD process, HWND foreground, HWND focused) noexcept {
    g_desktop_test_foreground.store(foreground);
    g_desktop_test_focused.store(focused);
    g_desktop_test_process.store(process);
}
#endif

void invalidate_input_protection() noexcept {
    g_focus_sequence.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace ruswitcher
