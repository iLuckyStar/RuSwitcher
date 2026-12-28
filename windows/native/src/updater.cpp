#include "updater.h"

#include <winhttp.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

namespace ruswitcher {
namespace {

constexpr wchar_t kUpdateHost[] = L"raw.githubusercontent.com";
constexpr wchar_t kUpdatePath[] = L"/iLuckyStar/RuSwitcher/main/windows/version.json";
constexpr std::size_t kMaxManifestBytes = 64 * 1024;
constexpr DWORD kHttpTimeoutMs = 5000;

std::wstring_view strip_version_prefix(std::wstring_view v) noexcept {
    while (!v.empty() && (v.front() == L' ' || v.front() == L'\t')) v.remove_prefix(1);
    if (v.size() >= 5 &&
        (v[0] == L'w' || v[0] == L'W') &&
        (v[1] == L'i' || v[1] == L'I') &&
        (v[2] == L'n' || v[2] == L'N') &&
        v[3] == L'-' &&
        (v[4] == L'v' || v[4] == L'V')) {
        v.remove_prefix(5);
    } else if (!v.empty() && (v.front() == L'v' || v.front() == L'V')) {
        v.remove_prefix(1);
    }
    return v;
}

std::array<unsigned, 3> parse_semver_parts(std::wstring_view v) noexcept {
    std::array<unsigned, 3> parts{0, 0, 0};
    v = strip_version_prefix(v);
    std::size_t part = 0;
    for (wchar_t c : v) {
        if (c >= L'0' && c <= L'9') {
            parts[part] = parts[part] * 10u + static_cast<unsigned>(c - L'0');
        } else if (c == L'.') {
            ++part;
            if (part >= parts.size()) break;
        } else {
            break;
        }
    }
    return parts;
}

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

bool extract_json_string(std::string_view json, std::string_view key, std::string& out) noexcept {
    try {
        const std::string needle = "\"" + std::string(key) + "\"";
        std::size_t pos = json.find(needle);
        if (pos == std::string_view::npos) return false;
        pos += needle.size();
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] != ':') return false;
        ++pos;
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] != '"') return false;
        ++pos;

        std::string val;
        while (pos < json.size()) {
            const char ch = json[pos++];
            if (ch == '"') {
                out = std::move(val);
                return true;
            }
            if (ch == '\\' && pos < json.size()) {
                const char esc = json[pos++];
                switch (esc) {
                    case '"': val.push_back('"'); break;
                    case '\\': val.push_back('\\'); break;
                    case '/': val.push_back('/'); break;
                    case 'n': val.push_back('\n'); break;
                    case 'r': val.push_back('\r'); break;
                    case 't': val.push_back('\t'); break;
                    default: val.push_back(esc); break;
                }
            } else {
                val.push_back(ch);
            }
        }
        return false;
    } catch (...) {
        return false;
    }
}

bool fetch_manifest(std::string& body_out) noexcept {
    body_out.clear();
    HINTERNET session = WinHttpOpen(L"RuSwitcher-Updater/1.2",
                                    WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, kHttpTimeoutMs, kHttpTimeoutMs, kHttpTimeoutMs, kHttpTimeoutMs);

    HINTERNET connect = WinHttpConnect(session, kUpdateHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request = connect
                            ? WinHttpOpenRequest(connect, L"GET", kUpdatePath, nullptr,
                                                 WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                 WINHTTP_FLAG_SECURE)
                            : nullptr;

    bool ok = false;
    if (request &&
        WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            std::string body;
            DWORD available = 0;
            ok = true;
            while (WinHttpQueryDataAvailable(request, &available) && available > 0) {
                if (body.size() + available > kMaxManifestBytes) {
                    ok = false;
                    break;
                }
                const std::size_t old_size = body.size();
                body.resize(old_size + available);
                DWORD read = 0;
                if (!WinHttpReadData(request, body.data() + old_size, available, &read)) {
                    ok = false;
                    break;
                }
                body.resize(old_size + read);
            }
            if (ok && !body.empty()) {
                body_out = std::move(body);
            } else {
                ok = false;
            }
        }
    }

    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ok;
}

}  // namespace

int compare_semver(std::wstring_view a, std::wstring_view b) noexcept {
    const auto pa = parse_semver_parts(a);
    const auto pb = parse_semver_parts(b);
    for (std::size_t i = 0; i < pa.size(); ++i) {
        if (pa[i] < pb[i]) return -1;
        if (pa[i] > pb[i]) return 1;
    }
    return 0;
}

bool parse_version_manifest(std::string_view json_utf8, UpdateInfo& out) noexcept {
    out = {};
    if (json_utf8.empty()) return false;
    try {
        std::string version, url, notes, sha256;
        if (!extract_json_string(json_utf8, "version", version) || version.empty()) return false;
        extract_json_string(json_utf8, "url", url);
        extract_json_string(json_utf8, "notes", notes);
        extract_json_string(json_utf8, "sha256", sha256);

        out.version = utf8_to_wide(version);
        out.url = utf8_to_wide(url);
        out.notes = utf8_to_wide(notes);
        out.sha256 = utf8_to_wide(sha256);
        return !out.version.empty();
    } catch (...) {
        return false;
    }
}

void check_for_updates_async(HWND notify_window, UINT notify_message,
                             std::wstring_view current_version, bool manual) noexcept {
    if (!notify_window || !IsWindow(notify_window)) return;
    try {
        std::wstring current(current_version);
        std::thread([notify_window, notify_message, current = std::move(current), manual]() noexcept {
            auto result = std::make_unique<UpdateCheckResult>();
            result->manual = manual;

            std::string body;
            if (fetch_manifest(body)) {
                UpdateInfo info{};
                if (parse_version_manifest(body, info)) {
                    result->network_ok = true;
                    result->has_update = (compare_semver(info.version, current) > 0);
                    result->info = std::move(info);
                }
            }

            if (!PostMessageW(notify_window, notify_message, 0,
                              reinterpret_cast<LPARAM>(result.get()))) {
                return;  // unique_ptr cleans up
            }
            result.release();
        }).detach();
    } catch (...) {}
}

}  // namespace ruswitcher
