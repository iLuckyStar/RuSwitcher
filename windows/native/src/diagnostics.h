#pragma once

namespace ruswitcher {

void set_diagnostics_enabled(bool enabled) noexcept;
bool diagnostics_enabled() noexcept;
void log_event(const wchar_t* message) noexcept;

}  // namespace ruswitcher
