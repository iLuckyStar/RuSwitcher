#pragma once

#include <windows.h>
#include <cstdint>
#include <string>

namespace ruswitcher {

class Settings;

enum class MutationOutcome { NotSubmitted, SubmittedPending, Confirmed, Indeterminate, DeliveredUnverified };

class Engine {
public:
    explicit Engine(HWND message_window, Settings* settings = nullptr) noexcept;
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool install() noexcept;
    void convert_or_undo() noexcept;
    void switch_layout_direct() noexcept;
    void convert_line() noexcept;
    void change_case() noexcept;
    void on_boundary_triggered() noexcept;
    void on_instant_triggered(std::uint64_t generation) noexcept;
    void on_empty_check(std::uint64_t generation) noexcept;
    void drain_input() noexcept;
    void refresh_hotkeys() noexcept;
    void poll_deferred() noexcept;
    bool consume_action(UINT message, std::uint64_t id) noexcept;
    void set_enabled(bool enabled) noexcept;
    bool enabled() const noexcept;
    void set_layout_pair(HKL first, HKL second) noexcept;
    void remember_foreground() noexcept;
    void clear_session_exceptions() noexcept;
    std::size_t session_exceptions_count() const noexcept;
    void reinstall_hooks() noexcept;
    bool is_typing_idle(ULONGLONG min_idle_ms) const noexcept;

    std::wstring last_foreground_process() const;
    std::wstring last_auto_word() const;
    HKL active_layout() const noexcept;

private:
#ifdef RUSWITCHER_TESTING
    friend bool run_engine_state_tests();
#endif
    struct Impl;
    Impl* impl_;
};

}  // namespace ruswitcher
