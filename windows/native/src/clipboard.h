#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace ruswitcher {

struct InputTarget;

enum class CopySelectionStatus { NotSubmitted, Copied, NoSelection, Indeterminate };

class ClipboardSnapshot {
public:
    explicit ClipboardSnapshot(HWND owner,
                               const std::atomic<std::uint64_t>* frontier = nullptr,
                               std::uint64_t expected = 0) noexcept;
    ~ClipboardSnapshot();

    ClipboardSnapshot(const ClipboardSnapshot&) = delete;
    ClipboardSnapshot& operator=(const ClipboardSnapshot&) = delete;

    bool capture() noexcept;
    bool current_input() const noexcept;
    bool restore() noexcept;

private:
    friend CopySelectionStatus copy_selection_checked(std::wstring&, ClipboardSnapshot&,
                                                      const InputTarget&) noexcept;
    friend bool paste_text(const std::wstring&, ClipboardSnapshot&,
                           const InputTarget&) noexcept;
    struct Impl;
    Impl* impl_;
    const std::atomic<std::uint64_t>* frontier_;
    std::uint64_t expected_;
};

CopySelectionStatus copy_selection_checked(std::wstring& text, ClipboardSnapshot& snapshot,
                                           const InputTarget& target) noexcept;
bool copy_current_selection(std::wstring& text, ClipboardSnapshot& snapshot,
                            const InputTarget& target) noexcept;
bool paste_text(const std::wstring& text, ClipboardSnapshot& snapshot,
                const InputTarget& target) noexcept;

}  // namespace ruswitcher
