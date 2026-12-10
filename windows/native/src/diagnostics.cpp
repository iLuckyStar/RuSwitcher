#include "diagnostics.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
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

bool build_log_paths(wchar_t (&directory)[MAX_PATH], wchar_t (&path)[MAX_PATH],
                     wchar_t (&backup)[MAX_PATH]) noexcept {
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", directory, MAX_PATH);
    if (!length || length >= MAX_PATH - 40) return false;
    lstrcatW(directory, L"\\RuSwitcher");
    lstrcpyW(path, directory);
    lstrcatW(path, L"\\native.log");
    lstrcpyW(backup, directory);
    lstrcatW(backup, L"\\native.log.old");
    return true;
}

void rotate_if_oversized_locked(const wchar_t* path, const wchar_t* backup) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &info) &&
        (info.nFileSizeHigh > 0 || info.nFileSizeLow >= kMaxLogBytes)) {
        // If existing file is huge (> 4 MB legacy UTF-16 log), delete instead of keeping 70 MB .old!
        if (info.nFileSizeHigh > 0 || info.nFileSizeLow >= 4 * 1024 * 1024) {
            DeleteFileW(path);
        } else {
            MoveFileExW(path, backup, MOVEFILE_REPLACE_EXISTING);
        }
    }
}

}  // namespace

void init_diagnostics() noexcept {
#ifndef RUSWITCHER_DESKTOP_TEST
    std::lock_guard<std::mutex> lock(g_log_mutex);
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{}, backup[MAX_PATH]{};
    if (!build_log_paths(directory, path, backup)) return;
    rotate_if_oversized_locked(path, backup);
    rotate_if_oversized_locked(backup, backup);
#endif
}

void set_diagnostics_enabled(bool enabled) noexcept {
    g_diag_enabled.store(enabled, std::memory_order_relaxed);
}

bool diagnostics_enabled() noexcept {
    return g_diag_enabled.load(std::memory_order_relaxed);
}

std::wstring diagnostics_log_path() noexcept {
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{}, backup[MAX_PATH]{};
    if (!build_log_paths(directory, path, backup)) return {};
    CreateDirectoryW(directory, nullptr);
    return path;
}

void log_event(const wchar_t* message) noexcept {
#ifdef RUSWITCHER_DESKTOP_TEST
    (void)message;
#else
    if (!g_diag_enabled.load(std::memory_order_relaxed) || !message) return;

    std::lock_guard<std::mutex> lock(g_log_mutex);
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{}, backup[MAX_PATH]{};
    if (!build_log_paths(directory, path, backup)) return;
    CreateDirectoryW(directory, nullptr);
    rotate_if_oversized_locked(path, backup);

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

void log_eventf(const wchar_t* format, ...) noexcept {
#ifdef RUSWITCHER_DESKTOP_TEST
    (void)format;
#else
    if (!g_diag_enabled.load(std::memory_order_relaxed) || !format) return;
    wchar_t buffer[384]{};
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(buffer, _TRUNCATE, format, args);
    va_end(args);
    log_event(buffer);
#endif
}

}  // namespace ruswitcher
