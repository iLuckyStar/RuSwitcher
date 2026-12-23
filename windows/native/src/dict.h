#pragma once

#include <windows.h>

#include <string_view>

namespace ruswitcher {

enum class WordStatus { Valid, Invalid, Unknown };

class Dict {
public:
    static void warm_up() noexcept;
    static bool is_available() noexcept;
    static bool is_available(HKL layout) noexcept;
    static const wchar_t* get_lang_tag(HKL layout) noexcept;

    // Strict source-side check: script-verified Windows ISpellChecker (falls back to FreqDict
    // only when Windows spellchecker pack is not installed or fails gibberish self-test).
    static WordStatus word_status(std::wstring_view word, HKL layout) noexcept;
    static WordStatus word_status(std::wstring_view word, const wchar_t* lang_tag) noexcept;

    static bool is_valid_word(std::wstring_view word, HKL layout) noexcept;
    static bool is_valid_word(std::wstring_view word, const wchar_t* lang_tag) noexcept;

    // Strict dictionary word OR capitalized proper noun (len >= 4, e.g. Яндекс, Москва, Авито).
    static bool is_valid_word_or_name(std::wstring_view lower_word, HKL layout) noexcept;

    // Target-side check (upstream 3.5.1 parity): BrandWords + FreqDict (30k EN / 50k RU)
    // + strict dictionary or proper noun.
    static bool is_valid_target(std::wstring_view lower_word, HKL layout) noexcept;

    // Upstream 3.6.0 (#42): true for Hebrew and any layout whose Windows ISpellChecker accepts
    // gibberish typed in that layout (e.g. Greek, Polish, Czech, Hungarian, Romanian packs).
    // Offline FreqDict-backed languages (EN/RU) and unlisted languages return false.
    static bool is_blind_dictionary(HKL layout) noexcept;
};

}  // namespace ruswitcher
