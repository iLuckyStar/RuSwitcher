#pragma once

#include <windows.h>

namespace ruswitcher {

class Engine;
class Settings;

class Tray {
public:
    Tray(HWND window, HINSTANCE instance, Engine& engine, Settings& settings) noexcept;
    ~Tray();

    Tray(const Tray&) = delete;
    Tray& operator=(const Tray&) = delete;

    bool show() noexcept;
    void update_indicator() noexcept;
    void open_settings() noexcept;
    bool handle(UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) noexcept;

private:
    struct Impl;
    Impl* impl_;
};

}  // namespace ruswitcher
