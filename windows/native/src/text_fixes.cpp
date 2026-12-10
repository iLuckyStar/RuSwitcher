#include "text_fixes.h"

#include "brand_words.h"
#include "dict.h"
#include "freq_dict.h"

#include <algorithm>
#include <array>
#include <cwctype>
#include <unordered_map>

namespace ruswitcher {
namespace {

bool is_alpha(wchar_t c) noexcept {
    return IsCharAlphaW(c) != FALSE;
}

bool is_lower(wchar_t c) noexcept {
    return IsCharLowerW(c) != FALSE;
}

bool is_upper(wchar_t c) noexcept {
    return IsCharUpperW(c) != FALSE;
}

wchar_t to_upper(wchar_t c) noexcept {
    wchar_t buf[2] = {c, 0};
    CharUpperBuffW(buf, 1);
    return buf[0];
}

wchar_t to_lower(wchar_t c) noexcept {
    wchar_t buf[2] = {c, 0};
    CharLowerBuffW(buf, 1);
    return buf[0];
}

std::wstring lower_copy(std::wstring_view text) {
    std::wstring out(text);
    if (!out.empty()) {
        CharLowerBuffW(out.data(), static_cast<DWORD>(out.size()));
    }
    return out;
}

struct CharPair {
    wchar_t en;
    wchar_t ru;
};

constexpr CharPair kEnRuPairs[] = {
    // Lowercase
    {L'q', L'\u0439'}, {L'w', L'\u0446'}, {L'e', L'\u0443'}, {L'r', L'\u043a'}, {L't', L'\u0435'}, {L'y', L'\u043d'},
    {L'u', L'\u0433'}, {L'i', L'\u0448'}, {L'o', L'\u0449'}, {L'p', L'\u0437'}, {L'[', L'\u0445'}, {L']', L'\u044a'},
    {L'a', L'\u0444'}, {L's', L'\u044b'}, {L'd', L'\u0432'}, {L'f', L'\u0430'}, {L'g', L'\u043f'}, {L'h', L'\u0440'},
    {L'j', L'\u043e'}, {L'k', L'\u043b'}, {L'l', L'\u0434'}, {L';', L'\u0436'}, {L'\'', L'\u044d'},
    {L'z', L'\u044f'}, {L'x', L'\u0447'}, {L'c', L'\u0441'}, {L'v', L'\u043c'}, {L'b', L'\u0438'}, {L'n', L'\u0442'},
    {L'm', L'\u044c'}, {L',', L'\u0431'}, {L'.', L'\u044e'}, {L'/', L'.'},
    {L'\\', L'\u0451'}, {L'`', L'\u0451'},
    // Uppercase
    {L'Q', L'\u0419'}, {L'W', L'\u0426'}, {L'E', L'\u0423'}, {L'R', L'\u041a'}, {L'T', L'\u0415'}, {L'Y', L'\u041d'},
    {L'U', L'\u0413'}, {L'I', L'\u0428'}, {L'O', L'\u0429'}, {L'P', L'\u0417'}, {L'{', L'\u0425'}, {L'}', L'\u042a'},
    {L'A', L'\u0424'}, {L'S', L'\u042b'}, {L'D', L'\u0412'}, {L'F', L'\u0410'}, {L'G', L'\u041f'}, {L'H', L'\u0420'},
    {L'J', L'\u041e'}, {L'K', L'\u041b'}, {L'L', L'\u0414'}, {L':', L'\u0416'}, {L'\"', L'\u042d'},
    {L'Z', L'\u042f'}, {L'X', L'\u0427'}, {L'C', L'\u0421'}, {L'V', L'\u041c'}, {L'B', L'\u0418'}, {L'N', L'\u0422'},
    {L'M', L'\u042c'}, {L'<', L'\u0411'}, {L'>', L'\u042e'}, {L'?', L','},
    {L'|', L'\u0401'}, {L'~', L'\u0401'},
    // Shift-row punctuation (Russian PC layout)
    {L'@', L'\"'}, {L'#', L'\u2116'}, {L'$', L';'}, {L'^', L':'}, {L'&', L'?'}
};

bool translate_single_key(DWORD vk, DWORD scan, bool shift, HKL layout, wchar_t& out) noexcept {
    std::array<BYTE, 256> state{};
    if (shift) state[VK_SHIFT] = 0x80;
    wchar_t buf[8]{};
    const int len = ToUnicodeEx(vk, scan, state.data(), buf, static_cast<int>(std::size(buf)), 0x4, layout);
    if (len == 1) {
        out = buf[0];
        return true;
    }
    return false;
}

bool is_all_caps(std::wstring_view text) noexcept {
    bool has_char = false;
    for (wchar_t c : text) {
        if (is_alpha(c)) {
            has_char = true;
            if (!is_upper(c)) return false;
        }
    }
    return has_char;
}

bool has_mixed_script(std::wstring_view text) noexcept {
    bool latin = false;
    bool cyrillic = false;
    for (wchar_t c : text) {
        if (is_latin_char(c)) latin = true;
        else if (is_cyrillic_char(c)) cyrillic = true;
    }
    return latin && cyrillic;
}

// Upstream #49 / 3ccbb5d: two-caps shape (length >= 3, first 2 uppercase letters, rest lowercase letters).
bool is_two_caps_shape(std::wstring_view word) noexcept {
    if (word.size() < 3) return false;
    for (wchar_t c : word) {
        if (!is_alpha(c)) return false;
    }
    if (!is_upper(word[0]) || !is_upper(word[1])) return false;
    for (std::size_t i = 2; i < word.size(); ++i) {
        if (!is_lower(word[i])) return false;
    }
    if (word.size() == 3 && word[2] == L's') return false;
    return true;
}

// Upstream #49: mixed scripts ALWAYS stay code; camelCase stays code UNLESS
// the converted layout image is a valid >=4-char two-caps typo (e.g. "NT,z" -> "ТЕбя", "RJulf" -> "КОгда").
bool looks_like_code(std::wstring_view typed, std::wstring_view converted = {}) noexcept {
    if (has_mixed_script(typed)) return true;
    bool inner_upper = false;
    for (std::size_t i = 1; i < typed.size(); ++i) {
        if (is_upper(typed[i])) {
            inner_upper = true;
            break;
        }
    }
    if (!inner_upper) return false;
    // Allow two-caps typo exemption ONLY for length >= 4 when the target image is also two-caps
    // ("GHz" -> "ПРя" stays code; "ДЖош" -> "L:ji" stays code; "NT,z" -> "ТЕбя" allowed!).
    if (!converted.empty() && converted.size() >= 4 && is_two_caps_shape(converted)) {
        return false;
    }
    return true;
}

bool is_en_ru_pair(HKL first, HKL second) noexcept {
    const LANGID a = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(first)));
    const LANGID b = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(second)));
    return (a == LANG_ENGLISH && b == LANG_RUSSIAN) ||
           (a == LANG_RUSSIAN && b == LANG_ENGLISH);
}

bool matches_language_script(std::wstring_view word, HKL layout) noexcept {
    const LANGID language = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout)));
    if (word.empty()) return false;
    for (wchar_t c : word) {
        if (c == L'\'' || c == L'\u2019' || c == L'-') continue;
        if (language == LANG_ENGLISH) {
            if (!is_latin_char(c)) return false;
        } else if (language == LANG_RUSSIAN) {
            if (!((c >= L'\u0410' && c <= L'\u044f') || c == L'\u0401' || c == L'\u0451')) return false;
        } else {
            return false;
        }
    }
    return true;
}

bool is_short_command(std::wstring_view word) noexcept {
    constexpr std::wstring_view commands[]{
        L"nc", L"ns", L"ip", L"ls", L"cd", L"rm", L"mv", L"cp", L"ln", L"sh",
        L"su", L"dd", L"ps", L"df", L"du", L"ss", L"vi", L"ed", L"fg", L"bg",
        L"id", L"od", L"wc", L"tr", L"qt", L"js", L"ts", L"py", L"rs", L"rb",
        L"cs", L"cc", L"hh", L"db", L"ui", L"ux", L"ai", L"ml", L"ci", L"pr",
        L"mr", L"qa", L"hr", L"pm", L"os", L"io", L"go", L"jq"
    };
    for (auto command : commands) if (word == command) return true;
    return false;
}

bool is_static_trailing_punct(wchar_t c) noexcept {
    switch (c) {
        case L',':
        case L'.':
        case L'!':
        case L'?':
        case L';':
        case L':':
        case L')':
        case L'`':
        case L'[':
        case L']':
            return true;
        default:
            return false;
    }
}

bool is_sentence_punct(wchar_t c) noexcept {
    switch (c) {
        case L',':
        case L'.':
        case L'!':
        case L'?':
        case L';':
        case L':':
            return true;
        default:
            return false;
    }
}

// Upstream #35: characters that never end a word in prose (` [ ] are ё х ъ in RU).
bool is_never_word_end(wchar_t c) noexcept {
    return c == L'`' || c == L'[' || c == L']';
}

// Upstream #35: typed word body stripped of trailing punctuation, if the core looks like a word.
std::optional<std::wstring_view> extract_word_body(std::wstring_view s) noexcept {
    while (!s.empty()) {
        const wchar_t last = s.back();
        if (last == L',' || last == L'.' || last == L'!' || last == L'?' ||
            last == L';' || last == L':' || last == L')') {
            s.remove_suffix(1);
        } else {
            break;
        }
    }
    if (s.empty() || !is_word_shape(s)) return std::nullopt;
    return s;
}

bool target_valid_with_checker(std::wstring_view lower_converted, HKL target,
                               WordStatus (*checker)(std::wstring_view, HKL) noexcept) noexcept {
    if (checker == &Dict::word_status) {
        return Dict::is_valid_target(lower_converted, target);
    }
    // Custom injected checker (used in unit tests): preserve exact behavior + brands + proper nouns.
    const LANGID lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(target)));
    if (lang == LANG_ENGLISH && lower_converted.size() >= 4 && is_brand_word(lower_converted)) {
        return true;
    }
    if (checker(lower_converted, target) == WordStatus::Valid) return true;
    if (lower_converted.size() >= 4) {
        bool all_letters = true;
        for (wchar_t c : lower_converted) {
            if (!is_alpha(c)) {
                all_letters = false;
                break;
            }
        }
        if (all_letters) {
            std::wstring cap(lower_converted);
            CharUpperBuffW(cap.data(), 1);
            if (checker(cap, target) == WordStatus::Valid) return true;
        }
    }
    return false;
}

}  // namespace

bool is_cyrillic_char(wchar_t c) noexcept {
    return (c >= 0x0400 && c <= 0x04FF) || c == 0x0500;
}

bool is_latin_char(wchar_t c) noexcept {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}

bool is_word_text(std::wstring_view text) noexcept {
    if (text.empty()) return false;
    for (wchar_t c : text) {
        if (!is_alpha(c) && c != L'\'' && c != L'\u2019' && c != L'-') return false;
    }
    return true;
}

bool is_word_shape(std::wstring_view text) noexcept {
    if (text.empty() || !is_alpha(text.front()) || !is_alpha(text.back())) return false;
    bool prev_joiner = false;
    for (wchar_t c : text) {
        if (is_alpha(c)) {
            prev_joiner = false;
            continue;
        }
        if ((c == L'\'' || c == L'\u2019' || c == L'-') && !prev_joiner) {
            prev_joiner = true;
            continue;
        }
        return false;
    }
    return true;
}

bool is_built_in_never_convert(std::wstring_view word) noexcept {
    if (word.empty()) return false;
    const std::wstring low = lower_copy(word);
    constexpr std::wstring_view kNever[]{
        // Russian slang / abbreviations / laughter
        L"\u0445\u0437", L"\u0449\u0430", L"\u043e\u043a", L"\u043f\u043b\u0437",
        L"\u043b\u043e\u043b", L"\u043a\u0435\u043a", L"\u0438\u043c\u0445\u043e",
        L"\u0441\u043f\u0441", L"\u043a\u0441\u0442", L"\u043c\u0431",
        L"\u0442\u0433", L"\u0432\u043a", L"\u0440\u0444", L"\u0442\u0434", L"\u0442\u043f",
        L"\u043f\u0436", L"\u043f\u0436\u043b", L"\u043d\u043e\u0440\u043c",
        L"\u043f\u043e\u043d", L"\u0433\u043e", L"\u0430\u0433\u0430", L"\u0443\u0433\u0443",
        L"\u0430\u0445\u0430\u0445", L"\u0430\u0445\u0430\u0445\u0430",
        L"\u0430\u0445\u0445\u0430", L"\u0430\u0445\u0445\u0430\u0445\u0430",
        L"\u0445\u0430\u0445\u0430", L"\u0445\u0430\u0445\u0430\u0445\u0430",
        L"\u0445\u0435\u0445", L"\u0445\u043c\u043c", L"\u043c\u043c\u043c",
        // English dev / CLI / tech / internet abbreviations
        L"http", L"https", L"www", L"ftp", L"ssh", L"scp", L"git", L"svn",
        L"npm", L"npx", L"pip", L"pypi", L"wsl", L"cmd", L"pwsh", L"cli", L"gui",
        L"api", L"sdk", L"url", L"uri", L"sql", L"css", L"html", L"xml",
        L"json", L"yaml", L"yml", L"toml", L"ini", L"csv", L"pdf", L"png",
        L"jpg", L"jpeg", L"gif", L"svg", L"webp", L"mp3", L"mp4", L"mkv",
        L"zip", L"tar", L"gz", L"rar", L"exe", L"dll", L"sys", L"pdb",
        L"obj", L"lib", L"bin", L"src", L"dst", L"tmp", L"var", L"usr",
        L"etc", L"opt", L"dev", L"env", L"cfg", L"ctx", L"buf", L"ptr",
        L"idx", L"len", L"str", L"int", L"bool", L"void", L"char", L"auto",
        L"const", L"enum", L"impl", L"init", L"sync", L"async", L"await",
        L"def", L"pub", L"mut", L"ref", L"val", L"err", L"msg", L"req", L"res",
        L"fps", L"gpu", L"cpu", L"ram", L"ssd", L"hdd", L"usb", L"vpn",
        L"dns", L"tcp", L"udp", L"tls", L"ssl", L"jwt", L"sha", L"md5",
        L"utf", L"ascii", L"regex", L"grep", L"sudo", L"chmod", L"chown",
        L"rsync", L"curl", L"wget", L"awk", L"sed", L"vim", L"nvim", L"tmux",
        L"zsh", L"bash", L"gcc", L"clang", L"llvm", L"msvc", L"cmake",
        L"make", L"cargo", L"rust", L"pytest", L"mypy", L"ruff", L"psql",
        L"sqlite", L"redis", L"nginx", L"docker", L"podman", L"kubectl",
        L"helm", L"aws", L"gcp", L"azure", L"thx", L"wtf", L"omg", L"idk",
        L"imo", L"tbh", L"fyi", L"asap", L"brb", L"afk", L"gg", L"ez",
        L"qwerty", L"asdf", L"zxcv", L"localhost", L"kilo"
    };
    for (auto term : kNever) {
        if (low == term) return true;
    }
    return false;
}

bool is_common_short_word_for_layout(std::wstring_view word, HKL layout) noexcept {
    const LANGID language = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout)));
    // Exact upstream 3.5.1 ShortWords.swift (collision-closed audited sets!)
    constexpr std::wstring_view english[]{
        L"to", L"it", L"of", L"is", L"in", L"we", L"me", L"he", L"my", L"on",
        L"do", L"no", L"be", L"so", L"go", L"if", L"up", L"at", L"as", L"an",
        L"us", L"or", L"by", L"am", L"ok", L"hi", L"oh", L"ah", L"um", L"mr",
        L"ya",
        // Ambiguous EN tokens whose RU key-images are common RU words (vetoes both directions):
        L"vs", L"dj", L"kb", L"jr", L"bp", L"ye", L"ds", L"jq", L"im"
    };
    constexpr std::wstring_view russian[]{
        L"\u043d\u0435", L"\u0442\u044b", L"\u043d\u0430", L"\u043e\u043d", L"\u043c\u044b",
        L"\u0432\u044b", L"\u0434\u0430", L"\u043d\u043e", L"\u0437\u0430", L"\u0431\u044b",
        L"\u0436\u0435", L"\u0438\u0437", L"\u043d\u0443", L"\u043f\u043e", L"\u0442\u043e",
        L"\u043e\u0442", L"\u0438\u0445", L"\u0435\u0435", L"\u0435\u0451", L"\u0441\u043e",
        L"\u043b\u0438", L"\u043d\u0438", L"\u043e\u0431", L"\u0435\u0439", L"\u0432\u043e",
        L"\u0438\u043c", L"\u043a\u043e", L"\u0442\u0435", L"\u0442\u0430", L"\u0443\u0436",
        L"\u043e\u043a", L"\u044d\u0439", L"\u0434\u043e", L"\u043e\u0439", L"\u0430\u0445",
        L"\u043e\u0445", L"\u0443\u0445", L"\u044d\u0445", L"\u0445\u043c", L"\u0445\u0430",
        L"\u0449\u0430"
    };
    if (language == LANG_ENGLISH) {
        for (auto candidate : english) if (word == candidate) return true;
    } else if (language == LANG_RUSSIAN) {
        for (auto candidate : russian) if (word == candidate) return true;
    }
    return false;
}

std::optional<std::wstring> fix_two_caps(std::wstring_view word, HKL layout, bool check_dict) {
    if (!is_two_caps_shape(word)) return std::nullopt;

    std::wstring fixed;
    fixed.reserve(word.size());
    fixed.push_back(to_upper(word[0]));
    for (std::size_t i = 1; i < word.size(); ++i) {
        fixed.push_back(to_lower(word[i]));
    }

    if (check_dict) {
        const std::wstring lower = lower_copy(word);
        const bool valid = Dict::is_valid_target(lower, layout);
        if (!valid) return std::nullopt;
    }

    return fixed;
}

std::optional<std::wstring> fix_number(const std::vector<TypedKey>& keys, std::wstring_view typed,
                                       HKL other_layout) {
    if (keys.size() < 3 || keys.size() != typed.size()) return std::nullopt;

    for (const auto& k : keys) {
        if (k.shift) return std::nullopt;
    }

    std::wstring result;
    result.reserve(typed.size());
    bool saw_separator = false;

    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].vk >= '0' && keys[i].vk <= '9') {
            result.push_back(typed[i]);
            continue;
        }

        if (i > 0 && i + 1 < keys.size() &&
            (keys[i - 1].vk >= '0' && keys[i - 1].vk <= '9') &&
            (keys[i + 1].vk >= '0' && keys[i + 1].vk <= '9') &&
            is_alpha(typed[i])) {
            std::array<BYTE, 256> state{};
            wchar_t output[8]{};
            const int len = ToUnicodeEx(keys[i].vk, keys[i].scan, state.data(), output,
                                        static_cast<int>(std::size(output)), 0x4, other_layout);
            if (len >= 1 && (output[0] == L'.' || output[0] == L',')) {
                result.push_back(output[0]);
                saw_separator = true;
                continue;
            }
        }

        return std::nullopt;
    }

    return saw_separator ? std::optional<std::wstring>(result) : std::nullopt;
}

std::wstring next_case(std::wstring_view text) {
    std::size_t letter_count = 0;
    bool all_lower = true;
    bool all_upper = true;

    for (wchar_t c : text) {
        if (is_alpha(c)) {
            ++letter_count;
            if (!is_lower(c)) all_lower = false;
            if (!is_upper(c)) all_upper = false;
        }
    }

    if (letter_count == 0) return std::wstring(text);

    std::wstring result;
    result.reserve(text.size());

    if (all_lower) {
        for (wchar_t c : text) {
            result.push_back(to_upper(c));
        }
    } else if (all_upper) {
        bool new_word = true;
        for (wchar_t c : text) {
            if (is_alpha(c)) {
                if (new_word) {
                    result.push_back(to_upper(c));
                    new_word = false;
                } else {
                    result.push_back(to_lower(c));
                }
            } else {
                result.push_back(c);
                if (iswspace(c) || iswpunct(c)) {
                    new_word = true;
                }
            }
        }
    } else {
        for (wchar_t c : text) {
            result.push_back(to_lower(c));
        }
    }

    return result;
}

std::wstring convert_text_bidirectional(std::wstring_view text, HKL layout1, HKL layout2) {
    if (text.empty()) return {};

    std::unordered_map<wchar_t, wchar_t> map;
    map.reserve(128);

    if (layout1 && layout2 && layout1 != layout2) {
        std::unordered_map<wchar_t, wchar_t> forward;
        std::unordered_map<wchar_t, wchar_t> backward;
        forward.reserve(96);
        backward.reserve(96);

        constexpr DWORD oem_keys[]{
            VK_OEM_1, VK_OEM_PLUS, VK_OEM_COMMA, VK_OEM_MINUS,
            VK_OEM_PERIOD, VK_OEM_2, VK_OEM_3, VK_OEM_4,
            VK_OEM_5, VK_OEM_6, VK_OEM_7, VK_OEM_8, VK_OEM_102
        };

        auto query_pairs = [&](HKL src, HKL tgt, std::unordered_map<wchar_t, wchar_t>& out_map) {
            auto process_vk = [&](DWORD vk, bool shift) {
                const DWORD scan = MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, src);
                wchar_t ch_src = 0, ch_tgt = 0;
                if (translate_single_key(vk, scan, shift, src, ch_src) &&
                    translate_single_key(vk, scan, shift, tgt, ch_tgt) &&
                    ch_src != ch_tgt && ch_src != 0 && ch_tgt != 0) {
                    out_map.emplace(ch_src, ch_tgt);
                }
            };

            for (DWORD vk = '0'; vk <= '9'; ++vk) {
                process_vk(vk, false);
                process_vk(vk, true);
            }
            for (DWORD vk = 'A'; vk <= 'Z'; ++vk) {
                process_vk(vk, false);
                process_vk(vk, true);
            }
            for (DWORD vk : oem_keys) {
                process_vk(vk, false);
                process_vk(vk, true);
            }
        };

        query_pairs(layout1, layout2, forward);
        query_pairs(layout2, layout1, backward);

        map = forward;
        for (const auto& [k, v] : backward) {
            auto it = map.find(k);
            if (it != map.end()) {
                if (!is_alpha(it->second) && is_alpha(v)) {
                    it->second = v;
                }
            } else {
                map[k] = v;
            }
        }
    }

    // Static canonical fallback for standard EN <-> RU pairs
    for (const auto& p : kEnRuPairs) {
        if (map.find(p.en) == map.end()) {
            map[p.en] = p.ru;
        }
        if (p.ru == L'\u0451') {
            if (map.find(L'\u0451') == map.end()) map[L'\u0451'] = L'`';
        } else if (p.ru == L'\u0401') {
            if (map.find(L'\u0401') == map.end()) map[L'\u0401'] = L'~';
        } else {
            auto it = map.find(p.ru);
            if (it == map.end() || (!is_alpha(it->second) && is_alpha(p.en))) {
                map[p.ru] = p.en;
            }
        }
    }

    std::wstring result;
    result.reserve(text.size());
    for (wchar_t ch : text) {
        auto it = map.find(ch);
        result.push_back(it != map.end() ? it->second : ch);
    }
    return result;
}

std::wstring convert_selection_smart(std::wstring_view text, HKL layout1, HKL layout2) {
    if (text.empty()) return {};

    // Tokenize into alternating whitespace and non-whitespace runs.
    struct Token {
        bool is_space;
        std::wstring_view view;
    };
    std::vector<Token> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        const bool sp = iswspace(text[i]) != 0;
        const std::size_t start = i;
        while (i < text.size() && ((iswspace(text[i]) != 0) == sp)) ++i;
        tokens.push_back({sp, text.substr(start, i - start)});
    }

    // Count word tokens: for single token (including user's mixed-script test case),
    // flip bidirectionally directly!
    std::size_t word_tokens = 0;
    for (const auto& t : tokens) {
        if (!t.is_space) ++word_tokens;
    }
    if (word_tokens <= 1 || !is_en_ru_pair(layout1, layout2)) {
        return convert_text_bidirectional(text, layout1, layout2);
    }

    const HKL en_hkl = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout1))) == LANG_ENGLISH ? layout1 : layout2;
    const HKL ru_hkl = (en_hkl == layout1) ? layout2 : layout1;

    // Inspect each word: determine whether it is already valid in its own script,
    // or mistyped (invalid in source, valid after flip).
    struct WordDecision {
        bool valid_as_is{false};
        bool converts_to_valid{false};
        std::wstring flipped;
    };
    std::vector<WordDecision> decisions(tokens.size());
    std::size_t valid_count = 0;
    std::size_t convertible_count = 0;

    for (std::size_t idx = 0; idx < tokens.size(); ++idx) {
        if (tokens[idx].is_space) continue;
        const auto token = tokens[idx].view;
        auto& d = decisions[idx];
        d.flipped = convert_text_bidirectional(token, layout1, layout2);

        if (has_mixed_script(token)) continue;
        const bool has_cyr = std::any_of(token.begin(), token.end(), is_cyrillic_char);
        const bool has_lat = std::any_of(token.begin(), token.end(), is_latin_char);
        if (!has_cyr && !has_lat) continue;

        const HKL src = has_cyr ? ru_hkl : en_hkl;
        const HKL dst = has_cyr ? en_hkl : ru_hkl;

        auto body = extract_word_body(token);
        if (body) {
            const std::wstring low = lower_copy(*body);
            if (body->size() == 2) {
                d.valid_as_is = is_common_short_word_for_layout(low, src);
            } else if (body->size() >= 3) {
                d.valid_as_is = Dict::is_valid_target(low, src) || is_built_in_never_convert(low);
            }
        }
        if (d.valid_as_is) {
            ++valid_count;
            continue;
        }

        // Check if converting this word yields a valid word in dst.
        const auto plan = plan_auto_convert(token, d.flipped, src, dst, false);
        if (plan.should_convert) {
            d.converts_to_valid = true;
            d.flipped = plan.replacement;
            ++convertible_count;
        }
    }

    // If the selection mixes already-valid words AND mistyped words (e.g. "Привет, ghbdtn!"),
    // preserve the valid words and fix only the mistyped ones!
    // Otherwise (user explicitly selected a whole valid phrase or gibberish to flip), flip all.
    const bool selective_fix = (valid_count > 0 && convertible_count > 0);
    std::wstring result;
    result.reserve(text.size());
    for (std::size_t idx = 0; idx < tokens.size(); ++idx) {
        if (tokens[idx].is_space) {
            result.append(tokens[idx].view);
        } else if (selective_fix) {
            if (decisions[idx].converts_to_valid) {
                result.append(decisions[idx].flipped);
            } else {
                result.append(tokens[idx].view);
            }
        } else {
            result.append(decisions[idx].flipped);
        }
    }
    return result;
}

bool should_auto_convert(std::wstring_view typed, std::wstring_view converted,
                         HKL source, HKL target, bool caps,
                         WordStatus (*checker)(std::wstring_view, HKL) noexcept) noexcept {
    if (typed.size() < 2 || !checker) return false;

    // Upstream #54: the converted target MUST look like a real word (letters + optional single
    // internal apostrophe/hyphen). Prevents "аххаха" -> "f[[f[f" where ISpellChecker splits on '['!
    if (!is_word_shape(converted)) return false;

    // Parity with macOS issue #22: either typed is a word OR converted is a word
    // (allows Russian letters residing on ` [ ] ; ' , . keys when typed in EN).
    if (!is_word_text(typed) && !is_word_shape(converted)) return false;

    if (!caps) {
        if (is_all_caps(typed)) return false;
        if (looks_like_code(typed, converted)) return false;
    }

    const std::wstring lower_typed = lower_copy(typed);
    const std::wstring lower_converted = lower_copy(converted);

    // Built-in developer/CLI/slang never-convert guard on BOTH typed and converted.
    if (is_built_in_never_convert(lower_typed)) return false;

    // 2-letter words: collision-closed ShortWords list ONLY (never trust ISpellChecker on 2 letters).
    if (typed.size() == 2) {
        if (!is_en_ru_pair(source, target)) return false;
        if (is_short_command(lower_typed)) return false;
        if (is_common_short_word_for_layout(lower_typed, source)) return false;
        return is_common_short_word_for_layout(lower_converted, target);
    }

    // Check target validity first (fast: BrandWords + FreqDict + ISpellChecker/proper nouns).
    if (!target_valid_with_checker(lower_converted, target, checker)) return false;

    // Source-side veto (upstream #35): only ask source dictionary if typed actually has a word body
    // (prevents Windows ISpellChecker from tokenizing "k.lb" or "dc`" into valid EN fragments!).
    if (auto body = extract_word_body(typed)) {
        const std::wstring lower_body = lower_copy(*body);
        if (lower_body.size() == 2 && is_common_short_word_for_layout(lower_body, source)) {
            return false;
        }
        const auto src_status = checker(lower_body, source);
        if (src_status == WordStatus::Valid || src_status == WordStatus::Unknown) {
            return false;
        }
    }

    return true;
}

AutoConvertPlan plan_auto_convert(
    std::wstring_view typed, std::wstring_view converted,
    HKL source, HKL target, bool caps,
    bool (*never_convert_fn)(std::wstring_view, void*) noexcept,
    void* never_convert_ctx,
    WordStatus (*checker)(std::wstring_view, HKL) noexcept) {
    AutoConvertPlan plan{};
    if (typed.size() < 2 || typed.size() != converted.size() || !checker) return plan;

    // 1. Strip trailing punctuation (upstream #15 + #35 + #41):
    // Static set (, . ! ? ; : ) ` [ ]) PLUS target-layout sentence punctuation (e.g. RU-PC / -> ., ? -> ,, ^ -> :)
    // while explicitly keeping @ and # intact (email/tags).
    std::size_t core = typed.size();
    while (core > 0) {
        const wchar_t tc = typed[core - 1];
        const wchar_t cc = converted[core - 1];
        if (tc == L'@' || tc == L'#') break;
        const bool is_static = is_static_trailing_punct(tc);
        const bool is_target_punct = !is_alpha(tc) && !iswdigit(tc) && is_sentence_punct(cc);
        if (!is_static && !is_target_punct) break;
        --core;
    }

    std::size_t core_length = typed.size();
    if (core > 0 && core < typed.size()) {
        core_length = core;
        // Count how many stripped suffix chars became letters in `converted` (e.g. , . ; ` [ ] -> б ю ж ё х ъ).
        std::size_t letter_tail = 0;
        while (core + letter_tail < converted.size() && is_alpha(converted[core + letter_tail])) {
            ++letter_tail;
        }

        if (letter_tail > 0) {
            // Upstream #35 ambiguity walk: find all plausible word cuts 0..letter_tail.
            std::vector<std::size_t> plausible;
            for (std::size_t k = 0; k <= letter_tail; ++k) {
                const std::size_t end = core + k;
                if (k < letter_tail && is_never_word_end(typed[end])) continue;
                if (end < 2) continue;
                const std::wstring_view cand = converted.substr(0, end);
                if (!is_word_shape(cand)) continue;
                const std::wstring low = lower_copy(cand);
                bool valid = false;
                if (end == 2) {
                    valid = is_common_short_word_for_layout(low, target);
                } else {
                    valid = (checker(low, target) == WordStatus::Valid) ||
                            (checker == &Dict::word_status &&
                             FreqDict::contains(low, PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(target)))));
                }
                if (valid) {
                    plausible.push_back(k);
                    if (plausible.size() > 1) {
                        // Ambiguous (e.g. "levf." -> "дума." vs "думаю"): abort for precision!
                        return plan;
                    }
                }
            }

            if (plausible.size() == 1) {
                core_length = core + plausible[0];
            } else {
                // Proper noun rescue (upstream e571e8d: "lilhl;" -> "Джордж", "dbrnjhb." -> "Викторию").
                const std::size_t full_end = core + letter_tail;
                const std::wstring core_low = lower_copy(converted.substr(0, core));
                const std::wstring full_low = lower_copy(converted.substr(0, full_end));
                if (full_end >= 4 && is_word_shape(converted.substr(0, full_end)) &&
                    checker(core_low, target) != WordStatus::Valid &&
                    target_valid_with_checker(full_low, target, checker)) {
                    core_length = full_end;
                }
            }
        }
    }

    const std::wstring_view core_typed = typed.substr(0, core_length);
    const std::wstring_view core_converted = converted.substr(0, core_length);

    // Never-convert user exceptions checked on both typed and converted cores.
    if (never_convert_fn &&
        (never_convert_fn(core_typed, never_convert_ctx) ||
         never_convert_fn(core_converted, never_convert_ctx) ||
         never_convert_fn(typed, never_convert_ctx))) {
        return plan;
    }

    if (!should_auto_convert(core_typed, core_converted, source, target, caps, checker)) {
        return plan;
    }

    // Re-attach trailing suffix:
    // - If suffix char maps to punctuation in `target` (e.g. RU-PC / -> ., ? -> ,, ^ -> :), translate it (#41).
    // - If suffix char maps to a letter in `target` (e.g. ',' -> 'б'), keep it LITERAL (#15)!
    std::wstring replacement(core_converted);
    for (std::size_t idx = core_length; idx < typed.size(); ++idx) {
        const wchar_t tc = typed[idx];
        const wchar_t cc = converted[idx];
        if (!is_alpha(cc) && is_sentence_punct(cc)) {
            replacement.push_back(cc);
        } else {
            replacement.push_back(tc);
        }
    }

    plan.should_convert = true;
    plan.core_length = core_length;
    plan.replacement = std::move(replacement);
    return plan;
}

HKL context_word_language(std::wstring_view word, HKL first, HKL second,
                          WordStatus (*checker)(std::wstring_view, HKL) noexcept) noexcept {
    if (word.size() < 3 || !checker || !is_en_ru_pair(first, second)) return nullptr;

    HKL source = matches_language_script(word, first) ? first
                 : matches_language_script(word, second) ? second
                 : nullptr;
    const std::wstring lower = lower_copy(word);
    std::wstring converted;
    if (!source) {
        converted = convert_text_bidirectional(lower);
        if (matches_language_script(converted, first)) source = second;
        else if (matches_language_script(converted, second)) source = first;
        else return nullptr;
    }
    const HKL target = source == first ? second : first;
    const auto status = checker(lower, source);
    if (status == WordStatus::Valid) return matches_language_script(word, source) ? source : nullptr;
    if (status == WordStatus::Unknown) return nullptr;

    if (converted.empty()) converted = convert_text_bidirectional(lower);
    if (!matches_language_script(converted, target) ||
        !target_valid_with_checker(converted, target, checker) ||
        !should_auto_convert(word, converted, source, target, false, checker)) {
        return nullptr;
    }
    return target;
}

bool should_convert_short_word(std::wstring_view typed, std::wstring_view converted,
                               HKL source, HKL target, HKL left_context, HKL right_context,
                               bool require_right, bool caps_lock,
                               WordStatus (*checker)(std::wstring_view, HKL) noexcept) noexcept {
    if (typed.size() != 2 || converted.size() != 2 || !checker || !is_en_ru_pair(source, target)) return false;
    if (require_right) {
        if (right_context != target || (left_context && left_context != target)) return false;
    } else if (left_context != target || right_context) {
        return false;
    }
    if (!matches_language_script(converted, target)) return false;
    if (!matches_language_script(typed, source) && convert_text_bidirectional(typed) != converted) return false;
    if (!caps_lock && (is_all_caps(typed) || looks_like_code(typed))) return false;

    const std::wstring lower_typed = lower_copy(typed);
    const std::wstring lower_converted = lower_copy(converted);
    if (is_short_command(lower_typed) || is_short_command(lower_converted) ||
        is_common_short_word_for_layout(lower_typed, source)) {
        return false;
    }

    const auto source_status = checker(lower_typed, source);
    if (source_status == WordStatus::Unknown) return false;
    if (source_status == WordStatus::Valid && !is_common_short_word_for_layout(lower_converted, target)) {
        return false;
    }
    return is_common_short_word_for_layout(lower_converted, target) ||
           checker(lower_converted, target) == WordStatus::Valid;
}

}  // namespace ruswitcher
