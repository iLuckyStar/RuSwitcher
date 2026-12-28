#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace ruswitcher {

struct UpdateInfo {
    std::wstring version;
    std::wstring url;
    std::wstring notes;
    std::wstring sha256;
};

struct UpdateCheckResult {
    bool manual{false};
    bool network_ok{false};
    bool has_update{false};
    UpdateInfo info;
};

int compare_semver(std::wstring_view a, std::wstring_view b) noexcept;
bool parse_version_manifest(std::string_view json_utf8, UpdateInfo& out) noexcept;
void check_for_updates_async(HWND notify_window, UINT notify_message,
                             std::wstring_view current_version, bool manual) noexcept;

}  // namespace ruswitcher
