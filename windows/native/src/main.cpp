#include <objbase.h>
#include <ole2.h>
#include <shellapi.h>
#include <windows.h>
#include <wtsapi32.h>

#include <memory>
#include <string>

#include "diagnostics.h"
#include "dict.h"
#include "engine.h"
#include "settings.h"
#include "tray.h"
#include "updater.h"

namespace {
constexpr UINT kTriggerMessage = WM_APP + 1;
constexpr UINT kBoundaryMessage = WM_APP + 3;
constexpr UINT kSwitchMessage = WM_APP + 4;
constexpr UINT kCaseMessage = WM_APP + 5;
constexpr UINT kLineMessage = WM_APP + 6;
constexpr UINT kInstantMessage = WM_APP + 7;
constexpr UINT kInputMessage = WM_APP + 8;
constexpr UINT kShowSettingsMessage = WM_APP + 9;
constexpr UINT kEmptyCheckMessage = WM_APP + 10;
constexpr UINT kUpdateResultMessage = WM_APP + 21;
constexpr UINT_PTR kHookRecoveryTimerId = 2;
constexpr UINT_PTR kStartupUpdateTimerId = 3;
constexpr UINT_PTR kDailyUpdateTimerId = 4;
constexpr wchar_t kMessageWindowClass[] = L"RuSwitcher.Native.MessageWindow";

ruswitcher::Engine* g_engine{};
ruswitcher::Tray* g_tray{};
ruswitcher::Settings* g_settings{};

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (message == kShowSettingsMessage && g_tray) {
        g_tray->open_settings();
        return 0;
    }
    if (message == kInputMessage && g_engine) {
        g_engine->drain_input();
        return 0;
    }
    if (message == kTriggerMessage && g_engine) {
        if (g_engine->consume_action(message, static_cast<std::uint64_t>(wparam))) g_engine->convert_or_undo();
        if (g_tray) g_tray->update_indicator();
        return 0;
    }
    if (message == kBoundaryMessage && g_engine) {
        g_engine->on_boundary_triggered();
        return 0;
    }
    if (message == kSwitchMessage && g_engine) {
        if (g_engine->consume_action(message, static_cast<std::uint64_t>(wparam))) g_engine->switch_layout_direct();
        if (g_tray) g_tray->update_indicator();
        return 0;
    }
    if (message == kCaseMessage && g_engine) {
        if (g_engine->consume_action(message, static_cast<std::uint64_t>(wparam))) g_engine->change_case();
        return 0;
    }
    if (message == kLineMessage && g_engine) {
        g_engine->convert_line();
        return 0;
    }
    if (message == kInstantMessage && g_engine) {
        g_engine->on_instant_triggered(static_cast<std::uint64_t>(wparam));
        return 0;
    }
    if (message == kEmptyCheckMessage && g_engine) {
        g_engine->on_empty_check(static_cast<std::uint64_t>(wparam));
        return 0;
    }
    if (message == kUpdateResultMessage) {
        std::unique_ptr<ruswitcher::UpdateCheckResult> res(
            reinterpret_cast<ruswitcher::UpdateCheckResult*>(lparam));
        if (!res) return 0;
        if (res->has_update) {
            std::wstring text = L"Доступна новая версия RuSwitcher: v" + res->info.version +
                                L" (установлена v" + RUSWITCHER_VERSION_W + L").\n\n";
            if (!res->info.notes.empty()) {
                text += res->info.notes + L"\n\n";
            }
            text += L"Открыть страницу загрузки на GitHub?";
            if (MessageBoxW(nullptr, text.c_str(), L"RuSwitcher: доступно обновление",
                            MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                const std::wstring prefix = L"https://github.com/iLuckyStar/RuSwitcher/";
                const std::wstring url =
                    (res->info.url.rfind(prefix, 0) == 0)
                        ? res->info.url
                        : L"https://github.com/iLuckyStar/RuSwitcher/releases/latest";
                ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        } else if (res->manual) {
            if (res->network_ok) {
                const std::wstring text =
                    L"У вас установлена актуальная версия RuSwitcher v" +
                    std::wstring(RUSWITCHER_VERSION_W) + L".";
                MessageBoxW(nullptr, text.c_str(), L"RuSwitcher: обновления",
                            MB_OK | MB_ICONINFORMATION);
            } else {
                MessageBoxW(nullptr,
                            L"Не удалось проверить обновления на GitHub. Проверьте подключение к интернету.",
                            L"RuSwitcher: обновления", MB_OK | MB_ICONWARNING);
            }
        }
        return 0;
    }
    if (message == WM_POWERBROADCAST) {
        if (wparam == PBT_APMRESUMEAUTOMATIC || wparam == PBT_APMRESUMESUSPEND) {
            SetTimer(window, kHookRecoveryTimerId, 1500, nullptr);
        }
        return TRUE;
    }
    if (message == WM_WTSSESSION_CHANGE) {
        if (wparam == WTS_SESSION_UNLOCK) {
            SetTimer(window, kHookRecoveryTimerId, 1500, nullptr);
        }
        return 0;
    }
    if (message == WM_TIMER) {
        if (wparam == kHookRecoveryTimerId) {
            if (g_engine && g_engine->is_typing_idle(500)) {
                KillTimer(window, kHookRecoveryTimerId);
                g_engine->reinstall_hooks();
                if (g_tray) g_tray->update_indicator();
            }
            return 0;
        }
        if (wparam == kStartupUpdateTimerId) {
            KillTimer(window, kStartupUpdateTimerId);
            if (g_settings && g_settings->check_updates()) {
                ruswitcher::check_for_updates_async(window, kUpdateResultMessage, RUSWITCHER_VERSION_W, false);
            }
            return 0;
        }
        if (wparam == kDailyUpdateTimerId) {
            if (g_settings && g_settings->check_updates()) {
                ruswitcher::check_for_updates_async(window, kUpdateResultMessage, RUSWITCHER_VERSION_W, false);
            }
            return 0;
        }
        if (g_engine) {
            g_engine->refresh_hotkeys();
            g_engine->poll_deferred();
        }
        if (g_tray) {
            g_tray->update_indicator();
        }
        return 0;
    }
    LRESULT result{};
    if (g_tray && g_tray->handle(message, wparam, lparam, result)) {
        if (g_engine) g_engine->refresh_hotkeys();
        return result;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    HANDLE single_instance = CreateMutexW(nullptr, TRUE, L"Local\\RuSwitcher");
    if (!single_instance || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(kMessageWindowClass, nullptr)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(existing, &pid);
            if (pid != 0) AllowSetForegroundWindow(pid);
            PostMessageW(existing, kShowSettingsMessage, 0, 0);
        }
        if (single_instance) CloseHandle(single_instance);
        return 0;
    }

    const HRESULT com = OleInitialize(nullptr);

    WNDCLASSW window_class{};
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.lpszClassName = kMessageWindowClass;
    if (!RegisterClassW(&window_class)) {
        if (SUCCEEDED(com)) OleUninitialize();
        CloseHandle(single_instance);
        return 1;
    }

    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, kMessageWindowClass, L"RuSwitcher", WS_POPUP,
                                        0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) OleUninitialize();
        CloseHandle(single_instance);
        return 1;
    }

    ruswitcher::init_diagnostics();
    ruswitcher::Settings settings;
    g_settings = &settings;
    // Warm up offline 80k frequency dictionaries and Windows SpellChecker before first keystroke.
    ruswitcher::Dict::warm_up();
    ruswitcher::log_event(L"startup: RuSwitcher v1.2.2 initialized");

    const BOOL session_notif = WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION);

    ruswitcher::Engine engine(window, &settings);
    engine.set_enabled(settings.enabled());
    engine.set_layout_pair(settings.first_layout(), settings.second_layout());
    g_engine = &engine;
    if (!engine.install()) {
        MessageBoxW(nullptr, L"RuSwitcher не смог установить системные хуки ввода.", L"RuSwitcher",
                    MB_OK | MB_ICONERROR);
        g_engine = nullptr;
        if (session_notif) WTSUnRegisterSessionNotification(window);
        DestroyWindow(window);
        if (SUCCEEDED(com)) OleUninitialize();
        CloseHandle(single_instance);
        return 1;
    }

    ruswitcher::Tray tray(window, instance, engine, settings);
    g_tray = &tray;
    if (!tray.show()) {
        MessageBoxW(nullptr, L"RuSwitcher не смог создать иконку в системном трее.", L"RuSwitcher",
                    MB_OK | MB_ICONERROR);
        g_tray = nullptr;
        g_engine = nullptr;
        if (session_notif) WTSUnRegisterSessionNotification(window);
        DestroyWindow(window);
        if (SUCCEEDED(com)) OleUninitialize();
        CloseHandle(single_instance);
        return 1;
    }

    SetTimer(window, 1, 200, nullptr);
    SetTimer(window, kStartupUpdateTimerId, 10000, nullptr);
    SetTimer(window, kDailyUpdateTimerId, 86400000, nullptr);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    KillTimer(window, 1);
    KillTimer(window, kHookRecoveryTimerId);
    KillTimer(window, kStartupUpdateTimerId);
    KillTimer(window, kDailyUpdateTimerId);
    g_tray = nullptr;
    g_engine = nullptr;
    g_settings = nullptr;
    if (session_notif) WTSUnRegisterSessionNotification(window);
    DestroyWindow(window);
    if (SUCCEEDED(com)) OleUninitialize();
    ReleaseMutex(single_instance);
    CloseHandle(single_instance);
    return 0;
}
