#include "clipboard.h"
#include "input_safety.h"

#include <algorithm>
#include <new>
#include <utility>
#include <vector>

namespace ruswitcher {
namespace {

constexpr ULONG_PTR kInjectedMarker = 0x52555357;
constexpr SIZE_T kMaxSnapshotBytes = 32 * 1024 * 1024;
constexpr DWORD kPasteHoldMs = 95;
constexpr DWORD kCopyTimeoutMs = 180;

struct SavedClipboardFormat {
    UINT format{};
    HGLOBAL handle{};
    SavedClipboardFormat(UINT id, HGLOBAL data) noexcept : format(id), handle(data) {}
    SavedClipboardFormat(const SavedClipboardFormat&) = delete;
    SavedClipboardFormat& operator=(const SavedClipboardFormat&) = delete;
    SavedClipboardFormat(SavedClipboardFormat&& other) noexcept
        : format(other.format), handle(std::exchange(other.handle, nullptr)) {}
    ~SavedClipboardFormat() {
        if (handle) GlobalFree(handle);
    }
};

HGLOBAL clone_memory(const void* data, SIZE_T bytes) noexcept {
    HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!handle) return nullptr;
    void* destination = GlobalLock(handle);
    if (!destination) {
        GlobalFree(handle);
        return nullptr;
    }
    CopyMemory(destination, data, bytes);
    GlobalUnlock(handle);
    return handle;
}

struct TransientFormats {
    UINT exclude_monitor{};
    UINT can_include_history{};
    UINT can_upload_cloud{};
};

const TransientFormats& transient_formats() noexcept {
    static const TransientFormats tf{
        RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
        RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"),
        RegisterClipboardFormatW(L"CanUploadToCloudClipboard")
    };
    return tf;
}

bool is_transient_exclusion_format(UINT format) noexcept {
    const auto& tf = transient_formats();
    return format != 0 &&
           (format == tf.exclude_monitor ||
            format == tf.can_include_history ||
            format == tf.can_upload_cloud);
}

// Tag clipboard write as transient so Windows 10/11 Clipboard History (Win+V), Cloud Clipboard,
// and third-party managers (Ditto, CopyQ) never record our temporary conversion text (#44).
void tag_clipboard_transient() noexcept {
    const auto& tf = transient_formats();
    if (tf.exclude_monitor) {
        if (HGLOBAL h = clone_memory("", 1)) {
            if (!SetClipboardData(tf.exclude_monitor, h)) GlobalFree(h);
        }
    }
    const DWORD zero = 0;
    if (tf.can_include_history) {
        if (HGLOBAL h = clone_memory(&zero, sizeof(zero))) {
            if (!SetClipboardData(tf.can_include_history, h)) GlobalFree(h);
        }
    }
    if (tf.can_upload_cloud) {
        if (HGLOBAL h = clone_memory(&zero, sizeof(zero))) {
            if (!SetClipboardData(tf.can_upload_cloud, h)) GlobalFree(h);
        }
    }
}

// GDI handles and owner-drawn private formats cannot be copied as raw HGLOBAL memory;
// images survive via CF_DIB / CF_DIBV5 and rich text survives via registered formats (>= 0xC000).
bool is_cloneable_memory_format(UINT format) noexcept {
    if (is_transient_exclusion_format(format)) return false;
    switch (format) {
        case CF_TEXT:
        case CF_OEMTEXT:
        case CF_UNICODETEXT:
        case CF_LOCALE:
        case CF_DIB:
        case CF_DIBV5:
        case CF_HDROP:
        case CF_DIF:
        case CF_SYLK:
        case CF_TIFF:
        case CF_RIFF:
        case CF_WAVE:
            return true;
        default:
            return format >= 0xC000 && format <= 0xFFFF;
    }
}

bool valid_owner(HWND owner) noexcept {
    return owner && IsWindow(owner) &&
           GetWindowThreadProcessId(owner, nullptr) == GetCurrentThreadId();
}

struct ClipboardLock {
    bool opened = false;
    ~ClipboardLock() {
        if (opened) CloseClipboard();
    }
    bool open(HWND owner) noexcept {
        if (!valid_owner(owner)) return false;
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (OpenClipboard(owner)) {
                opened = true;
                return true;
            }
            sleep_precise_ms(4 + static_cast<DWORD>(attempt * 3));
        }
        return false;
    }
    bool close() noexcept {
        if (!opened) return true;
        if (!CloseClipboard()) return false;
        opened = false;
        return true;
    }
};

INPUT key_input(WORD vk, DWORD flags) noexcept {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.dwFlags = flags;
    input.ki.dwExtraInfo = kInjectedMarker;
    return input;
}

bool send_ctrl_chord(WORD key, UINT* inserted = nullptr) noexcept {
    if (inserted) *inserted = 0;
    INPUT inputs[] = {
        key_input(VK_LCONTROL, 0),
        key_input(key, 0),
        key_input(key, KEYEVENTF_KEYUP),
        key_input(VK_LCONTROL, KEYEVENTF_KEYUP),
    };
    const UINT sent = SendInput(4, inputs, sizeof(INPUT));
    if (inserted) *inserted = sent;
    if (sent == 4) return true;
    if (sent > 0) {
        INPUT releases[2]{};
        UINT count = 0;
        if (sent == 2) releases[count++] = key_input(key, KEYEVENTF_KEYUP);
        releases[count++] = key_input(VK_LCONTROL, KEYEVENTF_KEYUP);
        SendInput(count, releases, sizeof(INPUT));
    }
    return false;
}

}  // namespace

struct ClipboardSnapshot::Impl {
    HWND owner;
    std::vector<SavedClipboardFormat> formats;
    DWORD sequence = 0;
    bool captured = false;
    bool changed = false;
    bool paste_pending = false;
    ULONGLONG paste_sent_at = 0;

    explicit Impl(HWND window) noexcept : owner(window) {}

    bool sequence_matches() const noexcept {
        return captured && sequence != 0 && GetClipboardSequenceNumber() == sequence;
    }
};

ClipboardSnapshot::ClipboardSnapshot(HWND owner,
                                     const std::atomic<std::uint64_t>* frontier,
                                     std::uint64_t expected) noexcept
    : impl_(new (std::nothrow) Impl(owner)), frontier_(frontier), expected_(expected) {}

ClipboardSnapshot::~ClipboardSnapshot() { delete impl_; }

bool ClipboardSnapshot::current_input() const noexcept {
    return !frontier_ || frontier_->load(std::memory_order_acquire) == expected_;
}

bool ClipboardSnapshot::capture() noexcept {
    if (!impl_) return false;
    impl_->captured = false;
    impl_->changed = false;
    impl_->paste_pending = false;
    impl_->formats.clear();

    ClipboardLock lock;
    if (!lock.open(impl_->owner)) return false;

    try {
        std::vector<SavedClipboardFormat> formats;
        SIZE_T total = 0;
        UINT format = 0;
        for (;;) {
            SetLastError(ERROR_SUCCESS);
            format = EnumClipboardFormats(format);
            if (!format) {
                if (GetLastError() != ERROR_SUCCESS) return false;
                break;
            }
            // Skip non-memory GDI/owner-drawn formats (CF_BITMAP, CF_ENHMETAFILE, etc.)
            // instead of aborting: images survive via CF_DIB/CF_DIBV5.
            if (!is_cloneable_memory_format(format)) continue;

            HANDLE source = GetClipboardData(format);
            if (!source) continue;  // Delayed-render format that declined to render; skip safely.
            const SIZE_T bytes = GlobalSize(source);
            if (!bytes || bytes > kMaxSnapshotBytes - total) continue;

            const void* data = GlobalLock(source);
            if (!data) continue;
            HGLOBAL copy = clone_memory(data, bytes);
            GlobalUnlock(source);
            if (!copy) continue;

            formats.emplace_back(format, copy);
            total += bytes;
        }

        if (!lock.close()) return false;
        impl_->formats = std::move(formats);
        impl_->sequence = GetClipboardSequenceNumber();
        impl_->captured = true;
        return true;
    } catch (...) {
        return false;
    }
}

bool ClipboardSnapshot::restore() noexcept {
    if (!impl_ || !impl_->captured) return false;

    if (impl_->paste_pending) {
        const ULONGLONG elapsed = GetTickCount64() - impl_->paste_sent_at;
        if (elapsed < kPasteHoldMs) {
            sleep_precise_ms(static_cast<DWORD>(kPasteHoldMs - elapsed));
        }
        impl_->paste_pending = false;
    }

    if (!impl_->changed) {
        impl_->captured = false;
        return true;
    }

    // Do not overwrite if user or another app placed brand new clipboard content afterwards.
    if (!impl_->sequence_matches()) {
        impl_->captured = false;
        impl_->changed = false;
        return false;
    }

    ClipboardLock lock;
    if (!lock.open(impl_->owner)) return false;
    if (!impl_->sequence_matches()) return false;
    if (!EmptyClipboard()) return false;

    bool success = true;
    for (auto& saved : impl_->formats) {
        if (SetClipboardData(saved.format, saved.handle)) {
            saved.handle = nullptr;  // Ownership transferred to Windows.
        } else {
            success = false;
        }
    }
    if (!impl_->formats.empty()) {
        // Prevent Win+V / Ditto from creating a duplicate history entry when restoring user's snapshot.
        tag_clipboard_transient();
    }

    impl_->captured = false;
    impl_->changed = false;
    return lock.close() && success;
}

CopySelectionStatus copy_selection_checked(std::wstring& text, ClipboardSnapshot& snapshot,
                                           const InputTarget& target) noexcept {
    text.clear();
    auto* state = snapshot.impl_;
    if (!state || !state->captured || !valid_owner(state->owner)) {
        return CopySelectionStatus::NotSubmitted;
    }
    if (!safe_input_target(target) || !snapshot.current_input()) {
        return CopySelectionStatus::NotSubmitted;
    }
    // NEVER send Ctrl+C to a terminal (would send SIGINT and kill running process!).
    if (is_terminal_window(target.foreground)) {
        return CopySelectionStatus::NotSubmitted;
    }

    const DWORD seq_before = GetClipboardSequenceNumber();
    UINT inserted = 0;
    if (!send_ctrl_chord('C', &inserted)) {
        return inserted ? CopySelectionStatus::Indeterminate : CopySelectionStatus::NotSubmitted;
    }

    const ULONGLONG deadline = GetTickCount64() + kCopyTimeoutMs;
    while (GetTickCount64() < deadline) {
        if (!snapshot.current_input()) {
            return CopySelectionStatus::Indeterminate;
        }
        const DWORD seq_now = GetClipboardSequenceNumber();
        if (seq_now != seq_before) {
            ClipboardLock lock;
            if (!lock.open(state->owner)) return CopySelectionStatus::Indeterminate;

            state->sequence = GetClipboardSequenceNumber();
            state->changed = true;

            if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
                return CopySelectionStatus::NoSelection;
            }
            HANDLE handle = GetClipboardData(CF_UNICODETEXT);
            const SIZE_T bytes = handle ? GlobalSize(handle) : 0;
            if (bytes < sizeof(wchar_t) || bytes > kMaxSnapshotBytes) {
                return CopySelectionStatus::NoSelection;
            }
            const auto* data = static_cast<const wchar_t*>(GlobalLock(handle));
            if (!data) return CopySelectionStatus::Indeterminate;

            const SIZE_T max_chars = bytes / sizeof(wchar_t);
            const auto* end = std::find(data, data + max_chars, L'\0');
            try {
                text.assign(data, end);
            } catch (...) {
                text.clear();
            }
            GlobalUnlock(handle);
            lock.close();
            state->sequence = GetClipboardSequenceNumber();

            return !text.empty() ? CopySelectionStatus::Copied : CopySelectionStatus::NoSelection;
        }
        sleep_precise_ms(4);
    }

    return CopySelectionStatus::NoSelection;
}

bool copy_current_selection(std::wstring& text, ClipboardSnapshot& snapshot,
                            const InputTarget& target) noexcept {
    return copy_selection_checked(text, snapshot, target) == CopySelectionStatus::Copied;
}

bool paste_text(const std::wstring& text, ClipboardSnapshot& snapshot,
                const InputTarget& target) noexcept {
    auto* state = snapshot.impl_;
    if (!state || !state->captured || !safe_input_target(target) || !snapshot.current_input() ||
        text.find(L'\0') != std::wstring::npos ||
        text.size() >= kMaxSnapshotBytes / sizeof(wchar_t)) {
        return false;
    }

    const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
    SavedClipboardFormat data(CF_UNICODETEXT, clone_memory(text.c_str(), bytes));
    if (!data.handle) return false;

    ClipboardLock lock;
    if (!lock.open(state->owner)) return false;
    if (!EmptyClipboard()) return false;

    if (!SetClipboardData(CF_UNICODETEXT, data.handle)) {
        lock.close();
        state->changed = true;
        state->sequence = GetClipboardSequenceNumber();
        return false;
    }
    data.handle = nullptr;
    tag_clipboard_transient();
    state->changed = true;
    if (!lock.close()) return false;
    state->sequence = GetClipboardSequenceNumber();

    UINT inserted = 0;
    const bool sent = send_ctrl_chord('V', &inserted);
    if (inserted >= 2) {
        state->paste_sent_at = GetTickCount64();
        state->paste_pending = true;
    }
    return sent;
}

}  // namespace ruswitcher
