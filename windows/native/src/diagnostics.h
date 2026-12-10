#pragma once

#include <string>

namespace ruswitcher {

// Rotates any oversized (>512 KB) legacy native.log at startup so stale logs never bloat disk.
void init_diagnostics() noexcept;
void set_diagnostics_enabled(bool enabled) noexcept;
bool diagnostics_enabled() noexcept;
std::wstring diagnostics_log_path() noexcept;
void log_event(const wchar_t* message) noexcept;
void log_eventf(const wchar_t* format, ...) noexcept;

}  // namespace ruswitcher
