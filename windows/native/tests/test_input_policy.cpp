#include <windows.h>

#undef NDEBUG
#include <cassert>
#include <iostream>

#include "input_safety.h"

using namespace ruswitcher;

int main() {
    std::cout << "Running InputPolicy functional tests...\n";

    // 1. Password managers always denied everywhere
    for (auto pm : {L"1password.exe", L"bitwarden.exe", L"keepass.exe", L"keepassxc.exe",
                    L"enpass.exe", L"dashlane.exe", L"lastpass.exe", L"nordpass.exe"}) {
        assert(is_password_manager(pm));
        assert(is_denied_process(pm));
        assert(is_auto_convert_denied(pm, false));
        assert(is_auto_convert_denied(pm, true));
    }

    // 2. Terminals: auto-convert denied, manual switching allowed (NOT password manager!)
    for (auto term : {L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"windowsterminal.exe",
                      L"wt.exe", L"conhost.exe", L"openconsole.exe", L"wsl.exe", L"mintty.exe"}) {
        assert(is_terminal_process(term));
        assert(!is_password_manager(term));
        assert(!is_denied_process(term));
        assert(is_auto_convert_denied(term, false));
        assert(is_auto_convert_denied(term, true));
    }

    // 3. Code editors: auto-convert denied by default, opt-in via allow_in_code_editors=true
    for (auto ide : {L"code.exe", L"devenv.exe", L"cursor.exe", L"idea64.exe", L"pycharm64.exe", L"notepad++.exe"}) {
        assert(is_code_editor(ide));
        assert(!is_password_manager(ide));
        assert(is_auto_convert_denied(ide, false));
        assert(!is_auto_convert_denied(ide, true));
    }

    // 4. Normal apps & browsers: auto-convert allowed
    for (auto app : {L"chrome.exe", L"msedge.exe", L"firefox.exe", L"telegram.exe", L"notepad.exe", L"winword.exe"}) {
        assert(!is_password_manager(app));
        assert(!is_terminal_process(app));
        assert(!is_auto_convert_denied(app, false));
    }

    // 5. Win11 Notepad & expanded browser/editor detection
    assert(is_winui_notepad(L"notepad.exe", nullptr));
    assert(!is_winui_notepad(L"chrome.exe", nullptr));
    assert(is_browser_process(L"aside.exe"));
    assert(is_code_editor(L"vscodium.exe"));
    assert(is_code_editor(L"kilo.exe"));
    assert(is_code_editor(L"antigravity.exe"));

    // 6. IDE empty-selection single-line auto-copy filter
    assert(is_copied_whole_line(L"    const int x = 42;\r\n"));
    assert(is_copied_whole_line(L"foo()\n"));
    assert(!is_copied_whole_line(L"foo()"));
    assert(!is_copied_whole_line(L"line1\r\nline2"));
    assert(!is_copied_whole_line(L"line1\r\nline2\r\n"));
    assert(!is_copied_whole_line(L""));

    // 6. Protection service lifecycle never blocks or crashes
    start_input_protection();
    request_input_protection(capture_input_target());
    assert(!protection_refresh_pending(capture_input_target()));
    stop_input_protection();

    std::cout << "[PASS] All InputPolicy tests passed\n";
    return 0;
}
