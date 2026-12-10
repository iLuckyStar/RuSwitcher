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

constexpr std::wstring_view kProtectedEnTerms[] = {
    // Non-dictionary / technical Latin tokens that must NEVER flip EN -> RU while typing.
    // Checked strictly as one-way prefixes (`term.size() >= en_side.size()`), so 3-letter
    // acronyms protect themselves without blocking 4-letter mistyped Russian words!
    L"pdf", L"wtf", L"http", L"https", L"www", L"ftp", L"git", L"ssh", L"scp",
    L"svn", L"json", L"jsonc", L"jsonl", L"ndjson", L"yaml", L"yml", L"toml", L"xml",
    L"html", L"css", L"sql", L"sqli", L"api", L"sdk", L"cli", L"gui", L"tcp", L"udp",
    L"dns", L"url", L"uri", L"utf", L"ascii", L"regex", L"npm", L"npx", L"uvx",
    L"pip", L"pipx", L"pypi", L"pytest", L"pyright", L"mypy", L"ruff", L"cmake",
    L"gcc", L"clang", L"llvm", L"msvc", L"vcpkg", L"winget", L"vcxproj", L"csproj",
    L"qt", L"qmake", L"bash", L"zsh", L"pwsh", L"powershell", L"cmd", L"wsl",
    L"vim", L"nvim", L"emacs", L"tmux", L"vscode", L"vscodium", L"gradle", L"maven",
    L"linux", L"ubuntu", L"unix", L"posix", L"ssl", L"tls", L"oauth", L"oidc", L"jwt",
    L"graphql", L"grpc", L"trpc", L"protobuf", L"websocket", L"ngrok", L"wget", L"curl",
    L"sudo", L"chmod", L"chown", L"rsync", L"grep", L"awk", L"sed", L"aws",
    L"azure", L"gcp", L"kilo", L"kilocode", L"github", L"gitlab", L"localhost", L"docker",
    L"podman", L"kubectl", L"helm", L"psql", L"sqlite", L"redis", L"nginx",
    L"thx", L"pls", L"plz", L"omg", L"idk", L"imo", L"imho", L"tbh", L"fyi", L"btw",
    L"nvm", L"smh", L"irl", L"tldr", L"nsfw", L"asap", L"brb", L"afk", L"glhf", L"ggwp",
    L"qwerty", L"asdf", L"zxcv", L"fps", L"gpu", L"cpu", L"ssd", L"hdd",
    L"usb", L"vpn", L"sha", L"md5", L"png", L"jpg", L"jpeg", L"gif", L"svg",
    L"webp", L"mp3", L"mp4", L"mkv", L"flac", L"xlsx", L"docx", L"pptx", L"djvu",
    L"pdb", L"cfg", L"ctx", L"ptr", L"idx", L"dto", L"orm", L"ssr", L"csr", L"hmr",
    L"ast", L"lsp", L"mcp", L"rag", L"llm", L"gpt", L"ceo", L"cto", L"cfo", L"coo",
    L"cpo", L"vip", L"faq", L"diy", L"eta", L"tbd", L"tba", L"aka", L"roi", L"kpi",
    L"kyc", L"aml", L"pnl", L"nft", L"cex", L"dex", L"dao", L"defi", L"usdt", L"usdc",
    L"ohlc", L"ohlcv", L"vwap", L"twap", L"macd", L"ctrl", L"hwnd", L"hkl", L"wndproc",
    L"wparam", L"lparam", L"dword", L"qword", L"nullptr", L"constexpr", L"noexcept",
    L"fcntl", L"ioctl", L"epoll", L"kqueue", L"stdin", L"stdout", L"stderr", L"errno",
    L"strcmp", L"strncmp", L"strcpy", L"strlen", L"memcpy", L"memset", L"ajv", L"zod"
};

constexpr std::wstring_view kProtectedRuTerms[] = {
    // Common Russian abbreviations, acronyms & colloquial words absent from 50k subtitles
    // that must NEVER flip RU -> EN while typing (e.g. "вуз" -> "dep").
    L"\u0432\u0443\u0437",             // вуз
    L"\u043d\u0434\u0441",             // ндс
    L"\u0438\u043d\u043d",             // инн
    L"\u043e\u0433\u0440\u043d",       // огрн
    L"\u0441\u043d\u0438\u043b\u0441", // снилс
    L"\u0433\u043e\u0441\u0442",       // гост
    L"\u0441\u043d\u0438\u043f",       // снип
    L"\u0441\u043c\u0438",             // сми
    L"\u043c\u0441\u043a",             // мск
    L"\u0441\u043f\u0431",             // спб
    L"\u0435\u043a\u0431",             // екб
    L"\u043d\u0441\u043a",             // нск
    L"\u043a\u0440\u0434",             // крд
    L"\u0441\u043d\u0433",             // снг
    L"\u043e\u043e\u043d",             // оон
    L"\u0441\u0448\u0430",             // сша
    L"\u043f\u0430\u043e",             // пао
    L"\u0437\u0430\u043e",             // зао
    L"\u043d\u043a\u043e",             // нко
    L"\u043a\u043e\u0430\u043f",       // коап
    L"\u043a\u0441\u0442\u0430",       // кста
    L"\u043a\u0440\u0447",             // крч
    L"\u0449\u0430\u0441",             // щас
    L"\u0432\u0430\u0449\u0435",       // ваще
    L"\u043f\u043b\u0437",             // плз
    L"\u0441\u043f\u0441",             // спс
    L"\u043f\u0436\u043b",             // пжл
    L"\u0438\u043c\u0445\u043e",       // имхо
    L"\u043a\u0440\u0438\u043d\u0436", // кринж
    L"\u0432\u0430\u0439\u0431",       // вайб
    L"\u0440\u043e\u0444\u043b"        // рофл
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

bool protected_en_prefix(std::wstring_view en_side) noexcept {
    if (en_side.empty()) return false;
    auto is_prefix_of = [en_side](std::wstring_view term) noexcept {
        return term.size() >= en_side.size() && term.compare(0, en_side.size(), en_side) == 0;
    };
    for (auto term : kProtectedEnTerms) {
        if (is_prefix_of(term)) return true;
    }
    for (auto term : ruswitcher::kBrandWords) {
        if (is_prefix_of(term)) return true;
    }
    return false;
}

bool protected_ru_prefix(std::wstring_view ru_side) noexcept {
    if (ru_side.empty()) return false;
    for (auto term : kProtectedRuTerms) {
        if (term.size() >= ru_side.size() && term.compare(0, ru_side.size(), ru_side) == 0) {
            return true;
        }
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

    // Veto developer/brand prefixes when typing in English, and Russian abbreviations when typing in Russian,
    // using strict one-way prefix matching (`term.size() >= prefix.size()`) so 3-letter acronyms never block
    // 4-letter mistyped words (e.g. "dto" stays EN, while "dtot" -> "веще" and "вузф" -> "depa" convert!).
    if (!source_is_russian && !has_prose_punct && protected_en_prefix(a)) return false;
    if (source_is_russian && protected_ru_prefix(a)) return false;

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
