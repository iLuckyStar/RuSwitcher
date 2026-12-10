#include "freq_dict.h"
#include "instant_switch.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {
constexpr std::wstring_view kEnKeys = L"qwertyuiopasdfghjklzxcvbnm[];',.`";
constexpr std::wstring_view kRuKeys =
    L"\u0439\u0446\u0443\u043a\u0435\u043d\u0433\u0448\u0449\u0437\u0444\u044b\u0432\u0430\u043f"
    L"\u0440\u043e\u043b\u0434\u044f\u0447\u0441\u043c\u0438\u0442\u044c"
    L"\u0445\u044a\u0436\u044d\u0431\u044e\u0451";

wchar_t fold_ch(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return static_cast<wchar_t>(c + (L'a' - L'A'));
    if (c >= L'\u0410' && c <= L'\u042f') return static_cast<wchar_t>(c + 0x20);
    if (c == L'\u0401') return L'\u0451';
    return c;
}

std::wstring mapped(std::wstring_view word, bool russian) {
    std::wstring result;
    for (wchar_t raw : word) {
        const wchar_t c = fold_ch(raw);
        const auto index = (russian ? kRuKeys : kEnKeys).find(c);
        result += index == std::wstring_view::npos ? L'?' : (russian ? kEnKeys : kRuKeys)[index];
    }
    return result;
}

bool check(std::wstring_view word, bool russian, bool caps = false) {
    return instant_switch::should_instant_convert(word, mapped(word, russian), russian, caps);
}

int failures = 0;
void expect(bool condition, const char* name) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << name << '\n';
    }
}
}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--metadata") {
        std::cout << ruswitcher::FreqDict::table_sha256() << ' '
                  << ruswitcher::FreqDict::table_bytes() << '\n';
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--stream") {
        std::string direction, a, b;
        while (std::cin >> direction >> a >> b) {
            auto decode = [](const std::string& text) {
                std::wstring value;
                if (text.size() % 4 != 0) return value;
                for (std::size_t i = 0; i < text.size(); i += 4)
                    value += static_cast<wchar_t>(std::stoul(text.substr(i, 4), nullptr, 16));
                return value;
            };
            std::cout << instant_switch::should_instant_convert(decode(a), decode(b), direction == "ru") << '\n';
        }
        return 0;
    }

    // Core trigger & minimum length
    expect(!check(L"", false), "empty");
    expect(!check(L"p", false), "one letter");
    expect(!check(L"wt", false), "two-letter blocked");
    expect(!check(L"gj", false), "two-letter minimum");
    expect(check(L"ghbd", false), "EN mistyped Russian priv");
    expect(check(L"ghbdt", false), "EN mistyped Russian prive");
    expect(check(L"Ghbd", false), "Title-case mistyped Russian Priv");
    expect(check(L"\u0446\u0449\u043a\u0434\u0432", true), "RU mistyped English world");
    expect(check(L"\u0426\u0449\u043a\u0434\u0432", true), "Title-case RU mistyped World");

    // Russian punctuation-key letters ([ ] ; , . `) now supported cleanly!
    expect(check(L"[jh", false), "EN mistyped Russian хор ([jh)");
    expect(check(L";bp", false), "EN mistyped Russian жиз (;bp)");
    expect(check(L"xnj,", false), "EN mistyped Russian чтоб (xnj,)");
    expect(check(L"ghb[", false), "EN mistyped Russian прих (ghb[)");
    expect(check(L"rf;t", false), "EN mistyped Russian каже (rf;t)");

    // Prose punctuation & contractions MUST NOT false-trigger!
    expect(!check(L"e.g", false), "English abbreviation e.g");
    expect(!check(L"i.e", false), "English abbreviation i.e");
    expect(!check(L"a,b", false), "Missing space after comma a,b");
    expect(!check(L"don't", false), "English contraction don't");
    expect(!check(L"can't", false), "English contraction can't");

    // Acronyms, camelCase, repeats & laughter MUST NOT false-trigger!
    expect(!check(L"RGB", false), "ALL CAPS acronym RGB");
    expect(!check(L"CPU", false), "ALL CAPS acronym CPU");
    expect(!check(L"SQL", false), "ALL CAPS acronym SQL");
    expect(!check(L"GHBD", false), "ALL CAPS without CapsLock");
    expect(check(L"GHBD", false, true), "ALL CAPS with CapsLock ON");
    expect(!check(L"myVar", false), "camelCase myVar");
    expect(!check(L"aaa", false), "repeated aaa");
    expect(!check(L"ddd", false), "repeated ddd");
    expect(!check(L"\u0430\u0430\u0430", true), "repeated Cyrillic ааа");
    expect(!check(L"\u0430\u0445\u0430", true), "laughter аха");
    expect(!check(L"\u0445\u0430\u0445", true), "laughter хах");

    // Developer, fintech & brand prefixes strictly protected when typed in English (never hijacked into Russian)!
    for (auto word : {L"pdf", L"wtf", L"http", L"https", L"git", L"ssh", L"json", L"jsonc", L"ndjson",
                      L"yaml", L"docker", L"github", L"chatgpt", L"qt", L"npm", L"localhost", L"python",
                      L"kubectl", L"pwsh", L"cmake", L"pytest", L"ruff", L"claude", L"gemini",
                      L"ctrl", L"dto", L"nft", L"cex", L"tldr", L"fcntl", L"ajv", L"vscodium",
                      L"kilocode", L"omniroute", L"mcphub", L"antigravity", L"ctrader", L"bybit"}) {
        for (std::size_t n = 1; n <= (std::min)(std::wstring_view(word).size(), std::size_t{6}); ++n) {
            expect(!check(std::wstring_view(word).substr(0, n), false), "protected developer prefix");
        }
    }
    // Russian abbreviations absent from 50k subtitles MUST NEVER flip RU -> EN ("вуз" != "dep")!
    for (auto ru_abbr : {L"\u0432\u0443\u0437", L"\u043d\u0434\u0441", L"\u0433\u043e\u0441\u0442",
                         L"\u0441\u043c\u0438", L"\u043c\u0441\u043a", L"\u0441\u043f\u0431",
                         L"\u043a\u0441\u0442\u0430", L"\u043a\u0440\u0447"}) {
        expect(!check(ru_abbr, true), "protected Russian abbreviation");
    }
    // One-way prefix invariant: 3-letter acronyms "dto" and "вуз" stay protected at len 3,
    // while 4-letter mistyped "dtot" ("веще") and "вузф" ("depa") STILL convert on letter 4!
    expect(check(L"dtot", false), "4th-letter mistyped веще unblocked after 3-letter dto");
    expect(check(L"\u0432\u0443\u0437\u0444", true), "4th-letter mistyped depa unblocked after 3-letter вуз");

    // And mistyped Russian "знерщт" (python) DOES get rescued to English!
    expect(check(mapped(L"python", false), true), "RU mistyped python rescued to EN");

    // Valid real words MUST NEVER false-trigger!
    expect(!check(L"hello", false), "valid English hello");
    expect(!check(L"world", false), "valid English world");
    expect(!check(L"\u043f\u0440\u0438\u0432\u0435\u0442", true), "valid Russian привет");
    expect(!check(L"\u0441\u0433\u0443\u0441\u0442\u043e\u043a", true), "valid Russian сгусток");
    expect(!check(L"\u043f\u0443\u0444", true), "valid Russian пуф");
    expect(!check(L"yeh", false), "valid English yeh");

    // Malformed / boundary inputs rejected
    expect(!check(L"hello ghb", false), "space inside");
    expect(!check(L"ghb1", false), "digit");
    expect(!check(L"ghb_", false), "underscore");
    expect(!check(L"ghb\u0430", false), "mixed scripts");
    expect(!instant_switch::should_instant_convert(L"ghb", L"abc", false), "wrong mapping");
    expect(!check(std::wstring(65, L'g'), false), "bounded input");

    std::cout << "instant detector: " << failures << " failures\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
