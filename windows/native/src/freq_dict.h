#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ruswitcher {

class FreqDict {
public:
    static void warm_up() noexcept;
    static bool is_supported(LANGID primary_lang) noexcept;

    // Exact membership in 30k EN / 50k RU frequency pack (lowercase input expected).
    static bool contains(std::wstring_view word, LANGID primary_lang) noexcept;

    // Exact prefix check in sorted frequency pack (O(log N), zero Bloom false positives).
    static bool has_prefix(std::wstring_view prefix, LANGID primary_lang) noexcept;

    // Start-anchored trigram bitset check (^ + first up to 6 letters).
    static bool grams_allow(std::wstring_view word, LANGID primary_lang) noexcept;

    static const char* table_sha256() noexcept;
    static std::size_t table_bytes() noexcept;
};

}  // namespace ruswitcher
