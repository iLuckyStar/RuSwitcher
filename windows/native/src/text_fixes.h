#pragma once

#include <windows.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dict.h"

namespace ruswitcher {

struct TypedKey {
    DWORD vk{};
    DWORD scan{};
    bool shift{};
    bool caps{};
};

struct AutoConvertPlan {
    bool should_convert{false};
    std::size_t core_length{0};
    std::wstring replacement;
};

// Fixes two initial capitals typed by holding Shift too long (e.g. "ПРивет" -> "Привет").
std::optional<std::wstring> fix_two_caps(std::wstring_view word, HKL layout, bool check_dict = true);

// Fixes dot/comma typed in the wrong layout between digits (e.g. "1ю8" -> "1.8", "5б2" -> "5,2").
std::optional<std::wstring> fix_number(const std::vector<TypedKey>& keys, std::wstring_view typed,
                                       HKL other_layout);

// Cycles case: lowercase -> UPPERCASE -> Title Case -> lowercase.
std::wstring next_case(std::wstring_view text);

// Bidirectional EN <-> RU character conversion (maps each character by script/layout).
std::wstring convert_text_bidirectional(std::wstring_view text, HKL layout1 = nullptr, HKL layout2 = nullptr);

// Smart selection conversion (upstream 3.5.1 SmartConvert parity):
// keeps valid words when mixing valid + mistyped tokens, flips all when uniform,
// preserves mixed-script tokens bidirectionally.
std::wstring convert_selection_smart(std::wstring_view text, HKL layout1, HKL layout2);

bool is_cyrillic_char(wchar_t c) noexcept;
bool is_latin_char(wchar_t c) noexcept;
bool is_word_text(std::wstring_view text) noexcept;

// Upstream #54 / #51: pure word shape (letters, optional single internal apostrophe or hyphen).
bool is_word_shape(std::wstring_view text) noexcept;

// Curated built-in developer/CLI/internet-slang tokens never auto-converted.
bool is_built_in_never_convert(std::wstring_view word) noexcept;

// Audited collision-closed 2-letter ShortWords (upstream 3.5.1 parity).
bool is_common_short_word_for_layout(std::wstring_view lower_word, HKL layout) noexcept;

// Core auto-convert decision (upstream 3.5.1 LayoutDetector.decide parity).
bool should_auto_convert(std::wstring_view typed, std::wstring_view converted,
                         HKL source, HKL target, bool caps,
                         WordStatus (*checker)(std::wstring_view, HKL) noexcept = &Dict::word_status) noexcept;

// Full word-end auto-convert plan: leading/trailing punctuation split (#15), ambiguity walk (#35),
// Russian-habit punctuation translation (#41), proper nouns (e571e8d), slash commands (.сщьзфсе -> /compact),
// and never-convert check.
AutoConvertPlan plan_auto_convert(
    std::wstring_view typed, std::wstring_view converted,
    HKL source, HKL target, bool caps,
    bool (*never_convert_fn)(std::wstring_view, void*) noexcept = nullptr,
    void* never_convert_ctx = nullptr,
    WordStatus (*checker)(std::wstring_view, HKL) noexcept = &Dict::word_status);

struct PhraseTailPlan {
    std::size_t replace_char_count{0};  // Total chars from end of `line_before_current` to replace (including trailing space)
    std::wstring replacement_prefix;    // Converted head prefix (ending with space) to prepend before current converted word
};

// PR #52 / SmartConvert.lineTail upgrade: given the typed line prefix BEFORE the current word
// (ending with a single space), determines whether 1..3 preceding short/mistyped tokens should be
// retroactively converted along with the current word toward `target`.
PhraseTailPlan plan_phrase_tail(std::wstring_view line_before_current, HKL source, HKL target) noexcept;

// Determines confirmed language of a completed word for short-word context tracking.
HKL context_word_language(std::wstring_view word, HKL first, HKL second,
                          WordStatus (*checker)(std::wstring_view, HKL) noexcept = &Dict::word_status) noexcept;

// Decides 2-letter context-sensitive conversion (ShortWordMode).
bool should_convert_short_word(std::wstring_view typed, std::wstring_view converted,
                               HKL source, HKL target, HKL left_context, HKL right_context,
                               bool require_right, bool caps_lock,
                               WordStatus (*checker)(std::wstring_view, HKL) noexcept = &Dict::word_status) noexcept;

}  // namespace ruswitcher
