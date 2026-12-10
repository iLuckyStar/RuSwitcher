#include "freq_dict.h"

#ifdef RUSWITCHER_EVAL_HOLDOUT
#include "freq_packs_holdout.h"
#else
#include "freq_packs_data.h"
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <vector>

namespace ruswitcher {
namespace {

constexpr wchar_t kRuAlphabet[33] = {
    L'\u0430', L'\u0431', L'\u0432', L'\u0433', L'\u0434', L'\u0435', L'\u0451', L'\u0436',
    L'\u0437', L'\u0438', L'\u0439', L'\u043a', L'\u043b', L'\u043c', L'\u043d', L'\u043e',
    L'\u043f', L'\u0440', L'\u0441', L'\u0442', L'\u0443', L'\u0444', L'\u0445', L'\u0446',
    L'\u0447', L'\u0448', L'\u0449', L'\u044a', L'\u044b', L'\u044c', L'\u044d', L'\u044e',
    L'\u044f'
};

// Map Cyrillic lower/upper to 0..32 matching kRuAlphabet (which has ё after е).
int ru_char_index(wchar_t c) noexcept {
    if (c >= L'\u0410' && c <= L'\u042f') c = static_cast<wchar_t>(c + 0x20);
    else if (c == L'\u0401') c = L'\u0451';

    if (c >= L'\u0430' && c <= L'\u0435') return static_cast<int>(c - L'\u0430');  // а..е -> 0..5
    if (c == L'\u0451') return 6;                                                  // ё -> 6
    if (c >= L'\u0436' && c <= L'\u044f') return static_cast<int>(c - L'\u0436') + 7;  // ж..я -> 7..32
    return -1;
}

int en_char_index(wchar_t c) noexcept {
    if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + (L'a' - L'A'));
    if (c >= L'a' && c <= L'z') return static_cast<int>(c - L'a');
    return -1;
}

bool encode_word(std::wstring_view word, bool russian, std::uint8_t* out,
                 std::size_t max_len, std::size_t& out_len) noexcept {
    if (word.empty() || word.size() > max_len) return false;
    for (std::size_t i = 0; i < word.size(); ++i) {
        const int idx = russian ? ru_char_index(word[i]) : en_char_index(word[i]);
        if (idx < 0) return false;
        out[i] = static_cast<std::uint8_t>(idx);
    }
    out_len = word.size();
    return true;
}

struct CompactWordList {
    std::vector<std::uint8_t> data;
    std::vector<std::uint32_t> offsets;

    void decode(const std::uint8_t* fc, std::size_t fc_size, std::size_t expected_words) {
        offsets.clear();
        data.clear();
        offsets.reserve(expected_words + 1);
        data.reserve(expected_words * 9);

        std::array<std::uint8_t, 256> current{};
        std::size_t current_len = 0;
        std::size_t pos = 0;

        while (pos + 2 <= fc_size) {
            const std::size_t shared = fc[pos++];
            const std::size_t suffix_len = fc[pos++];
            if (shared > current_len || pos + suffix_len > fc_size || shared + suffix_len > current.size()) {
                break;
            }
            std::memcpy(current.data() + shared, fc + pos, suffix_len);
            pos += suffix_len;
            current_len = shared + suffix_len;

            offsets.push_back(static_cast<std::uint32_t>(data.size()));
            data.insert(data.end(), current.data(), current.data() + current_len);
        }
        offsets.push_back(static_cast<std::uint32_t>(data.size()));
    }

    int compare_at(std::size_t index, const std::uint8_t* key, std::size_t key_len) const noexcept {
        const std::uint32_t start = offsets[index];
        const std::size_t len = offsets[index + 1] - start;
        const std::size_t common = (std::min)(len, key_len);
        const int cmp = common ? std::memcmp(data.data() + start, key, common) : 0;
        if (cmp != 0) return cmp;
        return len < key_len ? -1 : (len > key_len ? 1 : 0);
    }

    std::size_t lower_bound(const std::uint8_t* key, std::size_t key_len) const noexcept {
        const std::size_t count = offsets.size() > 1 ? offsets.size() - 1 : 0;
        std::size_t lo = 0;
        std::size_t hi = count;
        while (lo < hi) {
            const std::size_t mid = lo + (hi - lo) / 2;
            if (compare_at(mid, key, key_len) < 0) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        return lo;
    }

    bool contains(const std::uint8_t* key, std::size_t key_len) const noexcept {
        const std::size_t count = offsets.size() > 1 ? offsets.size() - 1 : 0;
        const std::size_t idx = lower_bound(key, key_len);
        return idx < count && compare_at(idx, key, key_len) == 0;
    }

    bool has_prefix(const std::uint8_t* key, std::size_t key_len) const noexcept {
        const std::size_t count = offsets.size() > 1 ? offsets.size() - 1 : 0;
        const std::size_t idx = lower_bound(key, key_len);
        if (idx >= count) return false;
        const std::uint32_t start = offsets[idx];
        const std::size_t len = offsets[idx + 1] - start;
        return len >= key_len && std::memcmp(data.data() + start, key, key_len) == 0;
    }
};

struct FreqState {
    CompactWordList en;
    CompactWordList ru;
    std::once_flag init_once;

    void ensure_loaded() noexcept {
        std::call_once(init_once, [this]() {
            try {
                en.decode(freq_data::en_words_fc, sizeof(freq_data::en_words_fc), freq_data::en_word_count);
                ru.decode(freq_data::ru_words_fc, sizeof(freq_data::ru_words_fc), freq_data::ru_word_count);
            } catch (...) {}
        });
    }
};

FreqState& state() noexcept {
    static FreqState instance;
    return instance;
}

}  // namespace

void FreqDict::warm_up() noexcept {
    state().ensure_loaded();
}

bool FreqDict::is_supported(LANGID primary_lang) noexcept {
    return primary_lang == LANG_ENGLISH || primary_lang == LANG_RUSSIAN;
}

bool FreqDict::contains(std::wstring_view word, LANGID primary_lang) noexcept {
    if (!is_supported(primary_lang) || word.size() < 3) return false;
    const bool russian = (primary_lang == LANG_RUSSIAN);
    std::uint8_t encoded[64]{};
    std::size_t len = 0;
    if (!encode_word(word, russian, encoded, std::size(encoded), len)) return false;

    auto& s = state();
    s.ensure_loaded();
    return russian ? s.ru.contains(encoded, len) : s.en.contains(encoded, len);
}

bool FreqDict::has_prefix(std::wstring_view prefix, LANGID primary_lang) noexcept {
    if (!is_supported(primary_lang) || prefix.empty()) return false;
    const bool russian = (primary_lang == LANG_RUSSIAN);
    std::uint8_t encoded[64]{};
    std::size_t len = 0;
    if (!encode_word(prefix, russian, encoded, std::size(encoded), len)) return false;

    auto& s = state();
    s.ensure_loaded();
    return russian ? s.ru.has_prefix(encoded, len) : s.en.has_prefix(encoded, len);
}

bool FreqDict::grams_allow(std::wstring_view word, LANGID primary_lang) noexcept {
    if (!is_supported(primary_lang) || word.size() < 2) return false;
    const bool russian = (primary_lang == LANG_RUSSIAN);
    const std::uint8_t* bits = russian ? freq_data::ru_grams : freq_data::en_grams;
    const unsigned alphabet_size = russian ? 33u : 26u;
    const unsigned base = alphabet_size + 1u;

    const std::size_t limit = (std::min)(word.size(), std::size_t{6});
    unsigned a = alphabet_size;  // Start-of-word sentinel '^'
    unsigned b = 0;
    for (std::size_t i = 0; i < limit; ++i) {
        const int idx = russian ? ru_char_index(word[i]) : en_char_index(word[i]);
        if (idx < 0) return false;
        const auto c = static_cast<unsigned>(idx);
        if (i != 0) {
            const unsigned p = (a * base + b) * base + c;
            if ((bits[p / 8] & (1u << (p % 8))) == 0) return false;
            a = b;
        }
        b = c;
    }
    return true;
}

const char* FreqDict::table_sha256() noexcept {
    return freq_data::table_sha256;
}

std::size_t FreqDict::table_bytes() noexcept {
    return freq_data::table_bytes;
}

}  // namespace ruswitcher
