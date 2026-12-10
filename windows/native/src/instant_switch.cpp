#include "instant_switch.h"

#include "brand_words.h"
#include "freq_dict.h"
#include "text_fixes.h"

#include <algorithm>
#include <cstdint>

namespace instant_switch {
namespace {

// Full EN <-> RU key map including Russian letters on punctuation keys (` [ ] ; ' , .).
constexpr std::wstring_view kEnAllKeys = L"qwertyuiopasdfghjklzxcvbnm[];',.`";
constexpr std::wstring_view kRuAllKeys =
    L"\u0439\u0446\u0443\u043a\u0435\u043d\u0433\u0448\u0449\u0437\u0444\u044b\u0432\u0430\u043f"
    L"\u0440\u043e\u043b\u0434\u044f\u0447\u0441\u043c\u0438\u0442\u044c"
    L"\u0445\u044a\u0436\u044d\u0431\u044e\u0451";

constexpr std::wstring_view kProtectedTerms[] = {
    // Non-dictionary / technical Latin tokens that must NEVER flip EN -> RU while typing.
    L"pdf", L"wtf", L"http", L"https", L"www", L"ftp", L"git", L"ssh", L"scp",
    L"svn", L"json", L"yaml", L"yml", L"toml", L"xml", L"html", L"css", L"sql",
    L"api", L"sdk", L"cli", L"gui", L"tcp", L"udp", L"dns", L"url", L"uri",
    L"utf", L"ascii", L"regex", L"npm", L"npx", L"pip", L"pypi", L"pytest",
    L"mypy", L"ruff", L"cmake", L"gcc", L"clang", L"llvm", L"msvc", L"qt",
    L"qmake", L"bash", L"zsh", L"pwsh", L"powershell", L"cmd", L"wsl",
    L"vim", L"nvim", L"emacs", L"tmux", L"vscode", L"gradle", L"maven",
    L"linux", L"ubuntu", L"unix", L"posix", L"ssl", L"tls", L"oauth", L"jwt",
    L"graphql", L"grpc", L"protobuf", L"websocket", L"ngrok", L"wget", L"curl",
    L"sudo", L"chmod", L"chown", L"rsync", L"grep", L"awk", L"sed", L"aws",
    L"azure", L"gcp", L"kilo", L"github", L"gitlab", L"localhost", L"docker",
    L"podman", L"kubectl", L"helm", L"psql", L"sqlite", L"redis", L"nginx",
    L"thx", L"omg", L"idk", L"imo", L"tbh", L"fyi", L"asap", L"brb", L"afk",
    L"qwerty", L"asdf", L"zxcv", L"fps", L"gpu", L"cpu", L"ssd", L"hdd",
    L"usb", L"vpn", L"sha", L"md5", L"png", L"jpg", L"jpeg", L"gif", L"svg",
    L"webp", L"mp3", L"mp4", L"mkv", L"pdb", L"cfg", L"ctx", L"ptr", L"idx"
};

constexpr wchar_t fold(wchar_t c) noexcept {
    if (c >= L'A' && c <= L'Z') return static_cast<wchar_t>(c + (L'a' - L'A'));
    if (c >= L'\u0410' && c <= L'\u042f') return static_cast<wchar_t>(c + 0x20);
    if (c == L'\u0401') return L'\u0451';
    if (c == L'{') return L'[';
    if (c == L'}') return L']';
    if (c == L':') return L';';
    if (c == L'"') return L'\'';
    if (c == L'<') return L',';
    if (c == L'>') return L'.';
    if (c == L'~') return L'`';
    return c;
}

bool is_en_letter_lower(wchar_t c) noexcept {
    return c >= L'a' && c <= L'z';
}

bool is_ru_letter_lower(wchar_t c) noexcept {
    return (c >= L'\u0430' && c <= L'\u044f') || c == L'\u0451';
}

bool is_upper_letter(wchar_t c) noexcept {
    return (c >= L'A' && c <= L'Z') || (c >= L'\u0410' && c <= L'\u042f') || c == L'\u0401';
}

bool is_all_caps_word(std::wstring_view word) noexcept {
    bool any = false;
    for (wchar_t c : word) {
        if ((c >= L'a' && c <= L'z') || (c >= L'\u0430' && c <= L'\u044f') || c == L'\u0451')
            return false;
        if (is_upper_letter(c)) any = true;
    }
    return any;
}

bool is_camel_or_mixed_case(std::wstring_view word) noexcept {
    if (word.size() < 2) return false;
    bool has_inner_upper = false;
    for (std::size_t i = 1; i < word.size(); ++i) {
        if (is_upper_letter(word[i])) {
            has_inner_upper = true;
            break;
        }
    }
    if (!has_inner_upper) return false;
    // Allow genuine two-caps typo at length >= 4 (e.g. "Ghbdt" -> wait, "GHbdt" -> "ПРиве").
    if (word.size() >= 4 && is_upper_letter(word[0]) && is_upper_letter(word[1])) {
        bool rest_lower = true;
        for (std::size_t i = 2; i < word.size(); ++i) {
            if (is_upper_letter(word[i])) {
                rest_lower = false;
                break;
            }
        }
        if (rest_lower) return false;
    }
    return true;
}

bool is_repeated_or_laughter(std::wstring_view w) noexcept {
    if (w.size() < 3) return false;
    // All identical chars: "ааа", "ооо", "ddd", "xxx"
    bool all_same = true;
    for (std::size_t i = 1; i < w.size(); ++i) {
        if (w[i] != w[0]) {
            all_same = false;
            break;
        }
    }
    if (all_same) return true;

    // Alternating 2-char patterns: "аха", "хах", "хех", "хих", "лол", "кек", "угу", "ага", "aha", "lol"
    if (w.size() >= 3 && w[0] == w[2]) {
        bool alt = true;
        for (std::size_t i = 0; i < w.size(); ++i) {
            if (w[i] != w[i % 2]) {
                alt = false;
                break;
            }
        }
        if (alt) return true;
    }
    return false;
}

bool protected_prefix(std::wstring_view en_side) noexcept {
    auto overlaps = [en_side](std::wstring_view term) noexcept {
        const auto n = (std::min)(en_side.size(), term.size());
        return n > 0 && en_side.substr(0, n) == term.substr(0, n);
    };
    for (auto term : kProtectedTerms) {
        if (overlaps(term)) return true;
    }
    for (auto term : ruswitcher::kBrandWords) {
        if (overlaps(term)) return true;
    }
    return false;
}

}  // namespace

bool should_instant_convert(std::wstring_view typed,
                            std::wstring_view converted,
                            bool source_is_russian,
                            bool caps_lock) noexcept {
    // Precision-first minimum length 3 (avoids noisy 2-letter false triggers).
    if (typed.size() < 3 || typed.size() > 64 || typed.size() != converted.size()) return false;

    // Acronyms and camelCase are never instant-converted unless Caps Lock is held.
    if (!caps_lock) {
        if (is_all_caps_word(typed)) return false;
        if (is_camel_or_mixed_case(typed)) return false;
    }

    const auto source_keys = source_is_russian ? kRuAllKeys : kEnAllKeys;
    const auto target_keys = source_is_russian ? kEnAllKeys : kRuAllKeys;

    wchar_t src_buf[6]{};
    wchar_t dst_buf[6]{};
    bool has_prose_punct = false;
    bool has_dot_or_comma_early = false;

    for (std::size_t i = 0; i < typed.size(); ++i) {
        const wchar_t a = fold(typed[i]);
        const wchar_t b = fold(converted[i]);
        const auto key = source_keys.find(a);
        if (key == std::wstring_view::npos || target_keys[key] != b) return false;

        // Target side MUST be strictly pure letters of the destination alphabet!
        if (source_is_russian) {
            if (!is_en_letter_lower(b)) return false;
        } else {
            if (!is_ru_letter_lower(b)) return false;
            if (!is_en_letter_lower(a)) {
                // EN punctuation key mapped to RU letter ([ ] ; ' , . `)
                if (a == L',' || a == L'.' || a == L'\'' || a == L';') {
                    has_prose_punct = true;
                    // Guard against English prose like "e.g", "i.e", "a.m", "a,b", "'ve"
                    // when comma/dot/apostrophe appears in positions 0 or 1 of a 3-letter prefix.
                    // Note: ';' at index 0 (e.g. ";bp" -> "жиз") never starts an English word.
                    if ((a == L',' || a == L'.' || a == L'\'') && i <= 1 && typed.size() < 4) {
                        has_dot_or_comma_early = true;
                    }
                    // Also guard apostrophe contractions ("don't", "can't", "won't") where ' is at pos >= 1
                    if (a == L'\'' && i > 0) {
                        return false;
                    }
                }
            }
        }

        if (i < 6) {
            src_buf[i] = a;
            dst_buf[i] = b;
        }
    }

    if (has_dot_or_comma_early) return false;

    const std::size_t n = (std::min)(typed.size(), std::size_t{6});
    const std::wstring_view a(src_buf, n);
    const std::wstring_view b(dst_buf, n);

    if (is_repeated_or_laughter(a) || is_repeated_or_laughter(b)) return false;
    if (ruswitcher::is_built_in_never_convert(a) || ruswitcher::is_built_in_never_convert(b)) return false;

    // Veto developer/brand prefixes when the user is typing in English (never hijack EN dev tokens into RU!),
    // while still allowing mistyped Cyrillic (e.g. "вщслук" -> "docker", "знерщт" -> "python") to fix to EN!
    if (!source_is_russian && !has_prose_punct && protected_prefix(a)) return false;

    const LANGID src_lang = source_is_russian ? LANG_RUSSIAN : LANG_ENGLISH;
    const LANGID dst_lang = source_is_russian ? LANG_ENGLISH : LANG_RUSSIAN;

    // Exact Dual Consensus (PR #52 architecture):
    // 1. Source side must NOT be a prefix of any known word AND must have impossible start trigrams.
    //    (If source contains EN punctuation keys like [ ] ` ; , . it is already impossible in EN.)
    const bool src_is_prefix = ruswitcher::FreqDict::has_prefix(a, src_lang);
    if (src_is_prefix) return false;
    const bool src_grams_ok = ruswitcher::FreqDict::grams_allow(a, src_lang);
    if (src_grams_ok) return false;

    // 2. Target side MUST be an exact prefix of real words in the destination pack
    //    AND have valid start-anchored trigrams!
    if (!ruswitcher::FreqDict::has_prefix(b, dst_lang)) return false;
    if (!ruswitcher::FreqDict::grams_allow(b, dst_lang)) return false;

    return true;
}

}  // namespace instant_switch
