#include "dict.h"

#include "brand_words.h"
#include "diagnostics.h"
#include "freq_dict.h"

#include <spellcheck.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>

using Microsoft::WRL::ComPtr;

namespace ruswitcher {
namespace {

constexpr ULONGLONG kSpellRetryCooldownMs = 15000;
ComPtr<ISpellCheckerFactory> g_factory;
ULONGLONG g_factory_last_attempt = 0;

struct CheckerEntry {
    ComPtr<ISpellChecker> checker;
    bool reliable{false};
    ULONGLONG retry_after{0};
};

std::unordered_map<std::wstring, CheckerEntry> g_checkers;
std::unordered_map<ULONG_PTR, bool> g_blind_cache;

LANGID lang_from_tag(const wchar_t* tag) noexcept {
    if (!tag) return 0;
    if (wcsncmp(tag, L"ru", 2) == 0) return LANG_RUSSIAN;
    if (wcsncmp(tag, L"en", 2) == 0) return LANG_ENGLISH;
    if (wcsncmp(tag, L"uk", 2) == 0) return LANG_UKRAINIAN;
    if (wcsncmp(tag, L"be", 2) == 0) return LANG_BELARUSIAN;
    if (wcsncmp(tag, L"he", 2) == 0) return LANG_HEBREW;
    if (wcsncmp(tag, L"el", 2) == 0) return LANG_GREEK;
    if (wcsncmp(tag, L"pl", 2) == 0) return LANG_POLISH;
    if (wcsncmp(tag, L"cs", 2) == 0) return LANG_CZECH;
    if (wcsncmp(tag, L"hu", 2) == 0) return LANG_HUNGARIAN;
    if (wcsncmp(tag, L"ro", 2) == 0) return LANG_ROMANIAN;
    if (wcsncmp(tag, L"de", 2) == 0) return LANG_GERMAN;
    if (wcsncmp(tag, L"fr", 2) == 0) return LANG_FRENCH;
    if (wcsncmp(tag, L"es", 2) == 0) return LANG_SPANISH;
    return 0;
}

bool is_latin_letter(wchar_t c) noexcept {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
           (c >= 0x00C0 && c <= 0x024F);
}

bool is_cyrillic_letter(wchar_t c) noexcept {
    return (c >= 0x0400 && c <= 0x04FF);
}

bool is_hebrew_letter(wchar_t c) noexcept {
    return (c >= 0x0590 && c <= 0x05FF);
}

bool is_greek_letter(wchar_t c) noexcept {
    return (c >= 0x0370 && c <= 0x03FF) || (c >= 0x1F00 && c <= 0x1FFF);
}

// AURA-inspired Cyrillic consonant cluster guard: rejects gibberish like "икфсршш" ("brachii")
// that Windows ISpellChecker occasionally lets slip, while preserving legitimate "-ств-" / "-нтр-" clusters.
bool has_unnatural_cyrillic_consonant_run(std::wstring_view word) noexcept {
    int run = 0;
    for (wchar_t raw : word) {
        wchar_t c = raw;
        if (c >= L'\u0410' && c <= L'\u042f') c = static_cast<wchar_t>(c + 0x20);
        else if (c == L'\u0401') c = L'\u0451';
        const bool cons = wcschr(L"\u0431\u0432\u0433\u0434\u0436\u0437\u0439\u043a\u043b\u043c\u043d"
                                 L"\u043f\u0440\u0441\u0442\u0444\u0445\u0446\u0447\u0448\u0449", c) != nullptr &&
                          c != L'\0';
        run = cons ? (run + 1) : 0;
        if (run >= 6) return true;
    }
    return false;
}

// Critical Windows ISpellChecker guard:
// Windows ru-RU ISpellChecker accepts Latin tokens ("ssh", "git", "qwerty") and
// both en-US & ru-RU split on punctuation ("k.lb", "f[[f[f", "dc`") as VALID!
// We MUST enforce clean word shape + matching script before trusting ISpellChecker.
bool matches_tag_script(std::wstring_view word, const wchar_t* lang_tag) noexcept {
    if (word.empty() || !lang_tag) return false;
    const LANGID lang = lang_from_tag(lang_tag);
    if (!lang) return true;

    const auto is_script_letter = [lang](wchar_t c) noexcept -> bool {
        if (lang == LANG_RUSSIAN || lang == LANG_UKRAINIAN || lang == LANG_BELARUSIAN)
            return is_cyrillic_letter(c);
        if (lang == LANG_HEBREW)
            return is_hebrew_letter(c);
        if (lang == LANG_GREEK)
            return is_greek_letter(c);
        return is_latin_letter(c);
    };

    if (!is_script_letter(word.front()) || !is_script_letter(word.back())) return false;
    bool prev_joiner = false;
    for (wchar_t c : word) {
        if (is_script_letter(c)) {
            prev_joiner = false;
            continue;
        }
        // Single internal apostrophe or hyphen only ("don't", "что-то").
        if ((c == L'\'' || c == L'\u2019' || c == L'-') && !prev_joiner) {
            prev_joiner = true;
            continue;
        }
        return false;
    }
    return true;
}

WordStatus raw_spell_check(ISpellChecker* checker, std::wstring_view word) noexcept {
    if (!checker || word.empty()) return WordStatus::Unknown;
    std::wstring null_term(word);
    ComPtr<IEnumSpellingError> errors;
    HRESULT hr = checker->Check(null_term.c_str(), &errors);
    if (FAILED(hr) || !errors) return WordStatus::Unknown;

    ComPtr<ISpellingError> error;
    hr = errors->Next(&error);
    if (hr == S_FALSE && !error) return WordStatus::Valid;
    if (hr == S_OK && error) return WordStatus::Invalid;
    return WordStatus::Unknown;
}

bool self_test_checker(ISpellChecker* checker, const wchar_t* lang_tag) noexcept {
    const LANGID lang = lang_from_tag(lang_tag);
    if (lang == LANG_RUSSIAN || lang == LANG_UKRAINIAN || lang == LANG_BELARUSIAN) {
        // Must reject obvious Cyrillic gibberish (lowercase, since Windows skips ALL-CAPS).
        return raw_spell_check(checker, L"\u0430\u0430\u0430\u0430\u0430\u0430\u0430") == WordStatus::Invalid &&
               raw_spell_check(checker, L"\u0430\u0431\u0430\u0431\u0430\u0431\u0430") == WordStatus::Invalid;
    }
    if (lang == LANG_ENGLISH || lang == LANG_GERMAN || lang == LANG_FRENCH || lang == LANG_SPANISH ||
        lang == LANG_POLISH || lang == LANG_CZECH || lang == LANG_HUNGARIAN || lang == LANG_ROMANIAN) {
        return raw_spell_check(checker, L"zxjvzkxj") == WordStatus::Invalid &&
               raw_spell_check(checker, L"xxxxxxx") == WordStatus::Invalid;
    }
    return true;
}

std::wstring build_gibberish_probe(HKL layout) noexcept {
    constexpr DWORD kProbeVks[] = {'Z', 'X', 'J', 'V', 'Z', 'K', 'X', 'J'};
    std::array<BYTE, 256> state{};
    std::wstring probe;
    probe.reserve(std::size(kProbeVks));
    for (DWORD vk : kProbeVks) {
        const UINT scan = MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, layout);
        wchar_t buf[8]{};
        const int len = ToUnicodeEx(vk, scan, state.data(), buf, static_cast<int>(std::size(buf)), 0x4, layout);
        if (len == 1 && IsCharAlphaW(buf[0])) {
            probe.push_back(buf[0]);
        }
    }
    if (probe.size() < 4) return {};
    CharLowerBuffW(probe.data(), static_cast<DWORD>(probe.size()));
    return probe;
}

void init_factory() noexcept {
    if (g_factory) return;
    const ULONGLONG now = GetTickCount64();
    if (g_factory_last_attempt && now >= g_factory_last_attempt &&
        (now - g_factory_last_attempt) < kSpellRetryCooldownMs) {
        return;
    }
    g_factory_last_attempt = now;
    HRESULT hr = CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&g_factory));
    if (FAILED(hr)) {
        g_factory = nullptr;
    }
}

CheckerEntry get_checker_entry(const wchar_t* lang_tag) noexcept {
    if (!lang_tag) return {};
    init_factory();
    if (!g_factory) return {};

    const std::wstring key(lang_tag);
    const ULONGLONG now = GetTickCount64();
    auto it = g_checkers.find(key);
    if (it != g_checkers.end()) {
        if (it->second.reliable || now < it->second.retry_after) {
            return it->second;
        }
    }

    CheckerEntry entry{};
    BOOL supported = FALSE;
    HRESULT hr = g_factory->IsSupported(lang_tag, &supported);
    if (SUCCEEDED(hr) && supported) {
        ComPtr<ISpellChecker> checker;
        hr = g_factory->CreateSpellChecker(lang_tag, &checker);
        if (SUCCEEDED(hr) && checker && self_test_checker(checker.Get(), lang_tag)) {
            entry.checker = checker;
            entry.reliable = true;
        }
    }
    if (!entry.reliable) {
        entry.retry_after = now + kSpellRetryCooldownMs;
    }

    g_checkers[key] = entry;
    return entry;
}

}  // namespace

void Dict::warm_up() noexcept {
    FreqDict::warm_up();
    get_checker_entry(L"en-US");
    get_checker_entry(L"ru-RU");
}

bool Dict::is_available() noexcept {
    init_factory();
    return g_factory != nullptr || FreqDict::is_supported(LANG_ENGLISH);
}

bool Dict::is_available(HKL layout) noexcept {
    const wchar_t* tag = get_lang_tag(layout);
    if (!tag) return false;
    if (get_checker_entry(tag).reliable) return true;
    return FreqDict::is_supported(lang_from_tag(tag));
}

const wchar_t* Dict::get_lang_tag(HKL layout) noexcept {
    const LANGID lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout)));
    if (lang == LANG_RUSSIAN) return L"ru-RU";
    if (lang == LANG_ENGLISH) return L"en-US";
    if (lang == LANG_HEBREW) return L"he-IL";
    if (lang == LANG_GREEK) return L"el-GR";
    if (lang == LANG_POLISH) return L"pl-PL";
    if (lang == LANG_CZECH) return L"cs-CZ";
    if (lang == LANG_HUNGARIAN) return L"hu-HU";
    if (lang == LANG_ROMANIAN) return L"ro-RO";
    if (lang == LANG_UKRAINIAN) return L"uk-UA";
    if (lang == LANG_BELARUSIAN) return L"be-BY";
    if (lang == LANG_GERMAN) return L"de-DE";
    if (lang == LANG_FRENCH) return L"fr-FR";
    if (lang == LANG_SPANISH) return L"es-ES";
    return nullptr;
}

bool Dict::is_valid_word(std::wstring_view word, HKL layout) noexcept {
    return word_status(word, layout) == WordStatus::Valid;
}

bool Dict::is_valid_word(std::wstring_view word, const wchar_t* lang_tag) noexcept {
    return word_status(word, lang_tag) == WordStatus::Valid;
}

WordStatus Dict::word_status(std::wstring_view word, HKL layout) noexcept {
    return word_status(word, get_lang_tag(layout));
}

WordStatus Dict::word_status(std::wstring_view word, const wchar_t* lang_tag) noexcept {
    if (word.empty()) return WordStatus::Invalid;
    if (!lang_tag) return WordStatus::Unknown;
    // Reject wrong-script or punctuation-corrupted words immediately!
    if (!matches_tag_script(word, lang_tag)) return WordStatus::Invalid;

    const auto entry = get_checker_entry(lang_tag);
    if (entry.reliable && entry.checker) {
        return raw_spell_check(entry.checker.Get(), word);
    }

    // Offline fallback when Windows Spell Checking pack isn't installed for this language.
    const LANGID lang = lang_from_tag(lang_tag);
    if (FreqDict::is_supported(lang)) {
        if (word.size() < 3) return WordStatus::Unknown;
        return FreqDict::contains(word, lang) ? WordStatus::Valid : WordStatus::Invalid;
    }
    return WordStatus::Unknown;
}

bool Dict::is_valid_word_or_name(std::wstring_view lower_word, HKL layout) noexcept {
    if (word_status(lower_word, layout) == WordStatus::Valid) return true;
    // Proper nouns known only capitalized by the system dictionary (Яндекс, Авито, Петербург).
    // Strictly pure letters and >= 4 chars (upstream 3.5.0b e571e8d).
    if (lower_word.size() < 4) return false;
    for (wchar_t c : lower_word) {
        if (!IsCharAlphaW(c)) return false;
    }
    std::wstring capitalized(lower_word);
    CharUpperBuffW(capitalized.data(), 1);
    return word_status(capitalized, layout) == WordStatus::Valid;
}

bool Dict::is_valid_target(std::wstring_view lower_word, HKL layout) noexcept {
    if (lower_word.empty()) return false;
    const wchar_t* tag = get_lang_tag(layout);
    if (!tag || !matches_tag_script(lower_word, tag)) return false;

    const LANGID lang = lang_from_tag(tag);
    if (lang == LANG_ENGLISH && lower_word.size() >= 4 && is_brand_word(lower_word)) {
        return true;
    }
    if (lower_word.size() >= 3 && FreqDict::is_supported(lang) &&
        FreqDict::contains(lower_word, lang)) {
        return true;
    }
    if ((lang == LANG_RUSSIAN || lang == LANG_UKRAINIAN || lang == LANG_BELARUSIAN) &&
        has_unnatural_cyrillic_consonant_run(lower_word)) {
        return false;
    }
    return is_valid_word_or_name(lower_word, layout);
}

bool Dict::is_blind_dictionary(HKL layout) noexcept {
    const LANGID lang = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout)));
    if (lang == LANG_HEBREW) return true;
    if (FreqDict::is_supported(lang)) return false;

    const wchar_t* tag = get_lang_tag(layout);
    if (!tag) return false;

    const auto key = reinterpret_cast<ULONG_PTR>(layout);
    auto cached = g_blind_cache.find(key);
    if (cached != g_blind_cache.end()) return cached->second;

    init_factory();
    if (!g_factory) return false;

    BOOL supported = FALSE;
    if (FAILED(g_factory->IsSupported(tag, &supported)) || !supported) {
        // Upstream 87fe46f: unlisted language != blind dictionary.
        g_blind_cache[key] = false;
        return false;
    }

    ComPtr<ISpellChecker> checker;
    if (FAILED(g_factory->CreateSpellChecker(tag, &checker)) || !checker) {
        return false;
    }

    const std::wstring probe = build_gibberish_probe(layout);
    if (probe.empty()) return false;

    bool blind = (raw_spell_check(checker.Get(), probe) == WordStatus::Valid);
    if (blind) {
        // Dead-spellchecker guard (upstream 87fe46f + #66): if en-US also accepts gibberish, the spellcheck
        // service is temporarily dead — postpone without caching so real dictionaries aren't poisoned.
        ComPtr<ISpellChecker> en_checker;
        BOOL en_supported = FALSE;
        if (SUCCEEDED(g_factory->IsSupported(L"en-US", &en_supported)) && en_supported &&
            SUCCEEDED(g_factory->CreateSpellChecker(L"en-US", &en_checker)) && en_checker &&
            raw_spell_check(en_checker.Get(), L"zxjvzkxj") == WordStatus::Valid) {
            log_event(L"dict: spell checker dead, postponing blind check");
            return false;
        }
        // Re-probe target once en-US answered (upstream #66): avoids caching blind=true if the OS
        // spellcheck service woke up right between the first and second requests.
        blind = (raw_spell_check(checker.Get(), probe) == WordStatus::Valid);
    }

    g_blind_cache[key] = blind;
    log_eventf(L"dict: %ls blind=%d", tag, blind ? 1 : 0);
    return blind;
}

}  // namespace ruswitcher
