#include <windows.h>

#undef NDEBUG
#include <cassert>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "clipboard.h"
#include "input_safety.h"

// Pure in-memory Win32 clipboard & input mock so CTest never touches the user's live desktop clipboard.
namespace mock {
HWND owner_wnd = reinterpret_cast<HWND>(0x1001);
HWND target_fg = reinterpret_cast<HWND>(0x2001);
HWND target_focus = reinterpret_cast<HWND>(0x2002);
DWORD current_tid = 111;
DWORD target_tid = 222;
DWORD seq = 10;
bool opened = false;
bool is_terminal = false;
std::wstring copy_reply;
std::map<UINT, std::vector<BYTE>> clip;
std::vector<UINT> sent_vks;

void reset() {
    seq = 10;
    opened = false;
    is_terminal = false;
    copy_reply.clear();
    clip.clear();
    sent_vks.clear();
}

void put_unicode(const std::wstring& s) {
    std::vector<BYTE> raw((s.size() + 1) * sizeof(wchar_t));
    std::memcpy(raw.data(), s.c_str(), raw.size());
    clip[CF_UNICODETEXT] = std::move(raw);
    ++seq;
}

std::wstring get_unicode() {
    auto it = clip.find(CF_UNICODETEXT);
    if (it == clip.end() || it->second.size() < sizeof(wchar_t)) return {};
    return std::wstring(reinterpret_cast<const wchar_t*>(it->second.data()));
}

BOOL is_window(HWND h) { return h == owner_wnd || h == target_fg || h == target_focus; }
DWORD get_current_tid() { return current_tid; }
DWORD get_wnd_tid(HWND h, LPDWORD pid) {
    if (pid) *pid = (h == owner_wnd) ? 10 : 20;
    return (h == owner_wnd) ? current_tid : target_tid;
}
BOOL open_clip(HWND) { opened = true; return TRUE; }
BOOL close_clip() { opened = false; return TRUE; }
BOOL empty_clip() { clip.clear(); ++seq; return TRUE; }
DWORD get_seq() { return seq; }
UINT enum_fmt(UINT prev) {
    auto it = (prev == 0) ? clip.begin() : clip.upper_bound(prev);
    if (it == clip.end()) { SetLastError(ERROR_SUCCESS); return 0; }
    return it->first;
}
BOOL is_fmt_avail(UINT fmt) { return clip.find(fmt) != clip.end(); }

// Store temporary handles allocated for GetClipboardData in a mock table.
std::vector<HGLOBAL> owned_handles;
HANDLE get_data(UINT fmt) {
    auto it = clip.find(fmt);
    if (it == clip.end()) return nullptr;
    if (fmt == CF_BITMAP) return reinterpret_cast<HANDLE>(0xDEAD);  // Non-HGLOBAL GDI handle
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, it->second.size());
    void* p = GlobalLock(h);
    std::memcpy(p, it->second.data(), it->second.size());
    GlobalUnlock(h);
    owned_handles.push_back(h);
    return h;
}
HANDLE set_data(UINT fmt, HANDLE h) {
    if (!h) return nullptr;
    SIZE_T sz = GlobalSize(h);
    const void* p = GlobalLock(h);
    std::vector<BYTE> data(sz);
    std::memcpy(data.data(), p, sz);
    GlobalUnlock(h);
    GlobalFree(h);  // Windows takes ownership!
    clip[fmt] = std::move(data);
    ++seq;
    return reinterpret_cast<HANDLE>(1);
}
UINT send_input(UINT n, LPINPUT in, int) {
    for (UINT i = 0; i < n; ++i) {
        if ((in[i].ki.dwFlags & KEYEVENTF_KEYUP) == 0) sent_vks.push_back(in[i].ki.wVk);
    }
    if (n == 4 && in[1].ki.wVk == 'C' && !copy_reply.empty()) {
        put_unicode(copy_reply);
    }
    return n;
}
}  // namespace mock

namespace ruswitcher {
void sleep_precise_ms(DWORD) noexcept {}
bool safe_input_target(const InputTarget&) noexcept { return true; }
bool is_terminal_window(HWND) noexcept { return mock::is_terminal; }
}  // namespace ruswitcher

#define IsWindow mock::is_window
#define GetCurrentThreadId mock::get_current_tid
#define GetWindowThreadProcessId mock::get_wnd_tid
#define OpenClipboard mock::open_clip
#define CloseClipboard mock::close_clip
#define EmptyClipboard mock::empty_clip
#define GetClipboardSequenceNumber mock::get_seq
#define EnumClipboardFormats mock::enum_fmt
#define IsClipboardFormatAvailable mock::is_fmt_avail
#define GetClipboardData mock::get_data
#define SetClipboardData mock::set_data
#define SendInput mock::send_input
#include "../src/clipboard.cpp"
#undef IsWindow
#undef GetCurrentThreadId
#undef GetWindowThreadProcessId
#undef OpenClipboard
#undef CloseClipboard
#undef EmptyClipboard
#undef GetClipboardSequenceNumber
#undef EnumClipboardFormats
#undef IsClipboardFormatAvailable
#undef GetClipboardData
#undef SetClipboardData
#undef SendInput

int main() {
    using namespace ruswitcher;
    std::cout << "Running isolated ClipboardSnapshot mock tests...\n";

    // Test 1: Capture succeeds even when CF_BITMAP (GDI handle) is present alongside CF_UNICODETEXT + CF_DIB!
    mock::reset();
    mock::put_unicode(L"User Important Clipboard \u0422\u0435\u043a\u0441\u0442");
    mock::clip[CF_BITMAP] = {1, 2, 3, 4};       // GDI format — MUST be skipped without failing capture!
    mock::clip[CF_DIB] = {0x28, 0, 0, 0, 99};   // Memory DIB format — MUST be preserved!

    ClipboardSnapshot snap(mock::owner_wnd);
    assert(snap.capture());

    // Test 2: Copy selection + paste converted text + restore user's original text & CF_DIB!
    InputTarget target{mock::target_fg, mock::target_focus, mock::target_tid, nullptr};
    mock::copy_reply = L"ghbdtn";
    std::wstring copied;
    assert(copy_selection_checked(copied, snap, target) == CopySelectionStatus::Copied);
    assert(copied == L"ghbdtn");
    assert(paste_text(L"\u043f\u0440\u0438\u0432\u0435\u0442", snap, target));
    assert(mock::get_unicode() == L"\u043f\u0440\u0438\u0432\u0435\u0442");
    // Verify Win+V Clipboard History exclusion formats (#44) are tagged on paste!
    const UINT fmt_excl = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    const UINT fmt_hist = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    assert(fmt_excl != 0 && mock::clip.count(fmt_excl) == 1);
    assert(fmt_hist != 0 && mock::clip.count(fmt_hist) == 1);
    assert(snap.restore());
    assert(mock::get_unicode() == L"User Important Clipboard \u0422\u0435\u043a\u0441\u0442");
    assert(mock::clip.count(CF_DIB) == 1 && mock::clip[CF_DIB][4] == 99);

    // Test 3: Terminal safety guard — NEVER send Ctrl+C to a terminal!
    mock::reset();
    mock::is_terminal = true;
    mock::put_unicode(L"keep me");
    ClipboardSnapshot term_snap(mock::owner_wnd);
    assert(term_snap.capture());
    assert(copy_selection_checked(copied, term_snap, target) == CopySelectionStatus::NotSubmitted);
    assert(mock::sent_vks.empty());

    // Test 4: No selection returns NoSelection cleanly without corrupting clipboard!
    mock::reset();
    mock::put_unicode(L"still here");
    ClipboardSnapshot nosel_snap(mock::owner_wnd);
    assert(nosel_snap.capture());
    assert(copy_selection_checked(copied, nosel_snap, target) == CopySelectionStatus::NoSelection);
    assert(nosel_snap.restore());
    assert(mock::get_unicode() == L"still here");

    for (auto h : mock::owned_handles) GlobalFree(h);
    std::cout << "[PASS] All isolated ClipboardSnapshot tests passed\n";
    return 0;
}
