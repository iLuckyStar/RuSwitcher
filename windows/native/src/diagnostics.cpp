#include "diagnostics.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>

namespace ruswitcher {
namespace {

#ifdef _DEBUG
std::atomic<bool> g_diag_enabled{true};
#else
std::atomic<bool> g_diag_enabled{false};
#endif

constexpr DWORD kMaxLogBytes = 512 * 1024;
std::mutex g_log_mutex;

}  // namespace

void set_diagnostics_enabled(bool enabled) noexcept {
    g_diag_enabled.store(enabled, std::memory_order_relaxed);
}

bool diagnostics_enabled() noexcept {
    return g_diag_enabled.load(std::memory_order_relaxed);
}

void log_event(const wchar_t* message) noexcept {
#ifdef RUSWITCHER_DESKTOP_TEST
    (void)message;
#else
    if (!g_diag_enabled.load(std::memory_order_relaxed) || !message) return;

    std::lock_guard<std::mutex> lock(g_log_mutex);

    wchar_t directory[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", directory, MAX_PATH);
    if (!length || length >= MAX_PATH - 32) return;
    lstrcatW(directory, L"\\RuSwitcher");
    CreateDirectoryW(directory, nullptr);

    wchar_t path[MAX_PATH]{};
    lstrcpyW(path, directory);
    lstrcatW(path, L"\\native.log");

    // Rotate if log exceeds 512 KB so we never bloat disk.
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &info) &&
        (info.nFileSizeHigh > 0 || info.nFileSizeLow >= kMaxLogBytes)) {
        wchar_t backup[MAX_PATH]{};
        lstrcpyW(backup, directory);
        lstrcatW(backup, L"\\native.log.old");
        MoveFileExW(path, backup, MOVEFILE_REPLACE_EXISTING);
    }

    const HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t wide_line[512]{};
    _snwprintf_s(wide_line, _TRUNCATE, L"%02u:%02u:%02u.%03u %ls\r\n",
                 time.wHour, time.wMinute, time.wSecond, time.wMilliseconds, message);

    char utf8[1024]{};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide_line, -1, utf8,
                                          static_cast<int>(sizeof(utf8)), nullptr, nullptr);
    if (bytes > 1) {
        DWORD written{};
        WriteFile(file, utf8, static_cast<DWORD>(bytes - 1), &written, nullptr);
    }
    CloseHandle(file);
#endif
}

}  // namespace ruswitcher
