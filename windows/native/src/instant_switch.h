#pragma once

#include <string_view>

namespace instant_switch {

// Upstream PR #52 dual-model instant classifier built directly on exact sorted
// offline frequency packs (30k EN + 50k RU) and start-anchored trigram bitsets.
// Zero Bloom filter false positives. Supports Russian letters on punctuation keys
// ([ ] ; ' , . `) while rejecting prose punctuation false triggers (e.g. "a.b", "e.g", "don't").
bool should_instant_convert(std::wstring_view typed,
                            std::wstring_view converted,
                            bool source_is_russian,
                            bool caps_lock = false) noexcept;

}  // namespace instant_switch
