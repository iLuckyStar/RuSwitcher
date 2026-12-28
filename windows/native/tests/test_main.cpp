#include <objbase.h>
#include <iostream>
#undef NDEBUG
#include <cassert>
#include <string>

#include "brand_words.h"
#include "dict.h"
#include "freq_dict.h"
#include "input_safety.h"
#include "keystroke_buffer.h"
#include "settings.h"
#include "text_fixes.h"
#include "updater.h"

using namespace ruswitcher;

int skipped_tests = 0;

HKL installed_layout(LANGID language) {
    const int count = GetKeyboardLayoutList(0, nullptr);
    if (count <= 0) return nullptr;
    std::vector<HKL> layouts(static_cast<std::size_t>(count));
    const int actual = GetKeyboardLayoutList(count, layouts.data());
    for (int i = 0; i < actual; ++i) {
        const HKL layout = layouts[static_cast<std::size_t>(i)];
        if (LOWORD(reinterpret_cast<ULONG_PTR>(layout)) == language) return layout;
    }
    return nullptr;
}

void test_brand_words() {
    assert(std::is_sorted(std::begin(kBrandWords), std::end(kBrandWords)));
    assert(is_brand_word(L"chatgpt"));
    assert(is_brand_word(L"ChatGPT"));
    assert(is_brand_word(L"github"));
    assert(is_brand_word(L"GitHub"));
    assert(is_brand_word(L"claude"));
    assert(is_brand_word(L"Claude"));
    assert(is_brand_word(L"macos"));
    assert(is_brand_word(L"macOS"));
    assert(is_brand_word(L"youtube"));
    assert(is_brand_word(L"docker"));
    assert(is_brand_word(L"kubernetes"));
    assert(is_brand_word(L"deepseek"));
    assert(is_brand_word(L"antigravity"));
    assert(is_brand_word(L"kilocode"));
    assert(is_brand_word(L"vscodium"));
    assert(is_brand_word(L"omniroute"));
    assert(is_brand_word(L"ctrader"));
    assert(is_brand_word(L"tinkoff"));
    assert(!is_brand_word(L"notabrandword"));
    assert(!is_brand_word(L"ab"));
    assert(!is_brand_word(L""));
    std::cout << "[PASS] Brand words tests (strictly sorted binary search)\n";
}

void test_freq_dict() {
    FreqDict::warm_up();
    assert(FreqDict::is_supported(LANG_ENGLISH));
    assert(FreqDict::is_supported(LANG_RUSSIAN));
    assert(!FreqDict::is_supported(LANG_GERMAN));

    assert(FreqDict::contains(L"hello", LANG_ENGLISH));
    assert(FreqDict::contains(L"world", LANG_ENGLISH));
    assert(!FreqDict::contains(L"ghbdtn", LANG_ENGLISH));
    assert(FreqDict::contains(L"привет", LANG_RUSSIAN));
    assert(FreqDict::contains(L"хорошо", LANG_RUSSIAN));
    assert(FreqDict::contains(L"чтобы", LANG_RUSSIAN));
    assert(FreqDict::contains(L"приходит", LANG_RUSSIAN));
    assert(!FreqDict::contains(L"руддщ", LANG_RUSSIAN));

    assert(FreqDict::has_prefix(L"при", LANG_RUSSIAN));
    assert(FreqDict::has_prefix(L"hel", LANG_ENGLISH));
    assert(!FreqDict::has_prefix(L"ghbd", LANG_ENGLISH));
    assert(!FreqDict::has_prefix(L"рудд", LANG_RUSSIAN));

    assert(FreqDict::grams_allow(L"привет", LANG_RUSSIAN));
    assert(FreqDict::grams_allow(L"hello", LANG_ENGLISH));
    assert(!FreqDict::grams_allow(L"ghbd", LANG_ENGLISH));
    assert(!FreqDict::grams_allow(L"цщкд", LANG_RUSSIAN));
    std::cout << "[PASS] Offline 80k FreqDict exact membership, prefix & trigram tests\n";
}

void test_windows_spellchecker_guards() {
    const HKL en = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x0409));
    const HKL ru = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x0419));

    // Regression tests for real Windows 11 ISpellChecker quirks proved by live probe:
    // 1. ru-RU must NOT accept Latin tokens or punctuation junk!
    assert(Dict::word_status(L"ssh", ru) == WordStatus::Invalid);
    assert(Dict::word_status(L"git", ru) == WordStatus::Invalid);
    assert(Dict::word_status(L"f[[f[f", ru) == WordStatus::Invalid);
    assert(Dict::word_status(L"k.lb", ru) == WordStatus::Invalid);
    assert(Dict::word_status(L"GHz", ru) == WordStatus::Invalid);

    // 2. en-US must NOT accept punctuation-split Russian mistypes!
    assert(Dict::word_status(L"k.lb", en) == WordStatus::Invalid);
    assert(Dict::word_status(L"f[[f[f", en) == WordStatus::Invalid);
    assert(Dict::word_status(L"dc`", en) == WordStatus::Invalid);
    assert(Dict::word_status(L"Ub,,c", en) == WordStatus::Invalid);

    // 3. Valid words and proper nouns
    assert(Dict::is_valid_target(L"hello", en));
    assert(Dict::is_valid_target(L"привет", ru));
    assert(Dict::is_valid_target(L"яндекс", ru));
    assert(Dict::is_valid_target(L"github", en));
    assert(Dict::is_valid_target(L"chatgpt", en));

    // 4. Unmapped/empty handling
    assert(Dict::word_status(L"hello", static_cast<const wchar_t*>(nullptr)) == WordStatus::Unknown);
    assert(Dict::word_status(L"hello", reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0xFFFF))) == WordStatus::Unknown);
    assert(Dict::word_status(L"", en) == WordStatus::Invalid);
    std::cout << "[PASS] Windows ISpellChecker script guards & proper noun tests\n";
}

void test_two_caps() {
    auto r1 = fix_two_caps(L"ПРивет", nullptr, false);
    assert(r1.has_value() && *r1 == L"Привет");

    auto r2 = fix_two_caps(L"TWo", nullptr, false);
    assert(r2.has_value() && *r2 == L"Two");

    auto r3 = fix_two_caps(L"КОгда", nullptr, false);
    assert(r3.has_value() && *r3 == L"Когда");

    // Exclude plural acronyms
    assert(!fix_two_caps(L"IDs", nullptr, false).has_value());
    assert(!fix_two_caps(L"PCs", nullptr, false).has_value());
    assert(!fix_two_caps(L"HELLO", nullptr, false).has_value());
    assert(!fix_two_caps(L"hello", nullptr, false).has_value());
    assert(!fix_two_caps(L"Hi", nullptr, false).has_value());
    assert(!fix_two_caps(L"TWo", nullptr, true).has_value());
    assert(!fix_two_caps(L"КОгда", reinterpret_cast<HKL>(0xFFFF), true).has_value());
    std::cout << "[PASS] Two caps text fixes tests\n";
}

void test_next_case() {
    assert(next_case(L"hello") == L"HELLO");
    assert(next_case(L"HELLO") == L"Hello");
    assert(next_case(L"Hello") == L"hello");

    assert(next_case(L"привет") == L"ПРИВЕТ");
    assert(next_case(L"ПРИВЕТ") == L"Привет");
    assert(next_case(L"Привет") == L"привет");

    assert(next_case(L"hello world") == L"HELLO WORLD");
    assert(next_case(L"HELLO WORLD") == L"Hello World");
    assert(next_case(L"Hello World") == L"hello world");
    assert(next_case(L"123!@#") == L"123!@#");

    const std::wstring mixed = L"llllllllllllllllддддддддддддддддllllllllддддддддддддlllllllllllllдддддllll";
    assert(next_case(mixed) == L"LLLLLLLLLLLLLLLLДДДДДДДДДДДДДДДДLLLLLLLLДДДДДДДДДДДДLLLLLLLLLLLLLДДДДДLLLL");
    std::cout << "[PASS] NextCase cycling tests\n";
}

void test_fix_number() {
    HKL en_layout = installed_layout(0x0409);
    if (!en_layout) {
        ++skipped_tests;
        std::cout << "[SKIP] FixNumber: US English keyboard layout is not installed\n";
        return;
    }

    DWORD scan_period = MapVirtualKeyExW(VK_OEM_PERIOD, MAPVK_VK_TO_VSC, en_layout);
    std::vector<TypedKey> keys = {
        TypedKey{'1', 0, false, false},
        TypedKey{VK_OEM_PERIOD, scan_period, false, false},
        TypedKey{'8', 0, false, false}
    };
    auto r1 = fix_number(keys, L"1ю8", en_layout);
    assert(r1.has_value() && *r1 == L"1.8");

    const DWORD scan_comma = MapVirtualKeyExW(VK_OEM_COMMA, MAPVK_VK_TO_VSC, en_layout);
    const std::vector<TypedKey> comma_keys = {
        TypedKey{'5', 0, false, false},
        TypedKey{VK_OEM_COMMA, scan_comma, false, false},
        TypedKey{'2', 0, false, false}
    };
    auto comma = fix_number(comma_keys, L"5б2", en_layout);
    assert(comma.has_value() && *comma == L"5,2");

    keys[1].shift = true;
    assert(!fix_number(keys, L"1>8", en_layout).has_value());
    std::cout << "[PASS] FixNumber tests\n";
}

void test_convert_text_bidirectional() {
    const std::wstring mixed = L"llllllllllllllllддддддддддддддддllllllllддддддддддддlllllllllllllдддддllll";
    const std::wstring expected = L"ддддддддддддддддllllllllllllllllддддддддllllllllllllдддддддддддддlllllдддд";
    const std::wstring actual = convert_text_bidirectional(mixed);
    assert(actual == expected);
    assert(convert_text_bidirectional(actual) == mixed);

    assert(convert_text_bidirectional(L"ghbdtn") == L"привет");
    assert(convert_text_bidirectional(L"руддщ") == L"hello");
    assert(convert_text_bidirectional(L"Ghbdtn Vbh!") == L"Привет Мир!");
    assert(convert_text_bidirectional(L"ghtlkj d ьшчув") == L"предло в mixed");

    // Smart selection conversion: 2-pass SmartConvert + Issue #59 dual-valid & 1-2 char signalFlip!
    const HKL en = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x0409));
    const HKL ru = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x0419));
    assert(convert_selection_smart(L"Привет ghbdtn", en, ru) == L"Привет привет");
    assert(convert_selection_smart(L"ghbdtn vbh", en, ru) == L"привет мир");
    assert(convert_selection_smart(L"Hello world ghbdtn vbh", en, ru) == L"Hello world привет мир");
    assert(convert_selection_smart(L"z yt vjue", en, ru) == L"я не могу");
    assert(convert_selection_smart(L"сдщгвадфку сущ", en, ru) == L"cloudflare ceo");
    assert(convert_selection_smart(L"ghbdtn vs", en, ru) == L"привет мы");
    assert(convert_selection_smart(mixed, en, ru) == expected);
    std::cout << "[PASS] Bidirectional & 2-pass smart selection conversion tests (#59)\n";
}

void test_upstream_351_auto_convert_pipeline() {
    const HKL en = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x0409));
    const HKL ru = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x0419));

    // Upstream #54: "аххаха" -> "f[[f[f" MUST NOT convert!
    assert(!is_word_shape(L"f[[f[f"));
    assert(!is_word_shape(L"Ub,,c"));
    assert(is_word_shape(L"don't"));
    assert(is_word_shape(L"что-то"));
    assert(!plan_auto_convert(L"аххаха", L"f[[f[f", ru, en, false).should_convert);

    // Upstream #49: GHz -> ПРя must NOT convert (3-char camelCase), NT,z -> ТЕбя & RJulf -> КОгда MUST convert!
    assert(!plan_auto_convert(L"GHz", L"ПРя", en, ru, false).should_convert);
    assert(plan_auto_convert(L"NT,z", L"ТЕбя", en, ru, false).should_convert);
    assert(plan_auto_convert(L"RJulf", L"КОгда", en, ru, false).should_convert);
    assert(!plan_auto_convert(L"ДЖош", L"L:ji", ru, en, false).should_convert);

    // Upstream #35: words with х, ъ, ж, э, б, ю, ё!
    {
        auto p = plan_auto_convert(L"k.lb", L"люди", en, ru, false);
        assert(p.should_convert && p.replacement == L"люди");
    }
    {
        auto p = plan_auto_convert(L"dc`", L"всё", en, ru, false);
        assert(p.should_convert && p.replacement == L"всё");
    }
    {
        auto p = plan_auto_convert(L"pyf.", L"знаю", en, ru, false);
        assert(p.should_convert && p.replacement == L"знаю");
    }
    {
        auto p = plan_auto_convert(L"xnj,s", L"чтобы", en, ru, false);
        assert(p.should_convert && p.replacement == L"чтобы");
    }
    {
        auto p = plan_auto_convert(L"ghb[jlbn", L"приходит", en, ru, false);
        assert(p.should_convert && p.replacement == L"приходит");
    }
    // Ambiguous trailing punctuation: "levf." could be "дума." OR "думаю" -> MUST NOT convert!
    assert(!plan_auto_convert(L"levf.", L"думаю", en, ru, false).should_convert);

    // Upstream #15: literal trailing comma preserved ("ghbdtn," -> "привет,")
    {
        auto p = plan_auto_convert(L"ghbdtn,", L"приветб", en, ru, false);
        assert(p.should_convert && p.replacement == L"привет,");
    }

    // Upstream #41: Russian-PC punctuation habits ("ntcn/" -> "тест.", "ntcn?" -> "тест,", "ntcn^" -> "тест:")
    {
        auto p1 = plan_auto_convert(L"ntcn/", L"тест.", en, ru, false);
        assert(p1.should_convert && p1.replacement == L"тест.");
        auto p2 = plan_auto_convert(L"ntcn?", L"тест,", en, ru, false);
        assert(p2.should_convert && p2.replacement == L"тест,");
        auto p3 = plan_auto_convert(L"ntcn^", L"тест:", en, ru, false);
        assert(p3.should_convert && p3.replacement == L"тест:");
    }

    // Upstream #51: apostrophe & hyphen inside words
    {
        auto p1 = plan_auto_convert(L"вщтэе", L"don't", ru, en, false);
        assert(p1.should_convert && p1.replacement == L"don't");
        auto p2 = plan_auto_convert(L"xnj-nj", L"что-то", en, ru, false);
        assert(p2.should_convert && p2.replacement == L"что-то");
    }

    // Upstream #64 (v3.6.1c): hyphenated words auto-conversion & false-positive guards
    {
        // Should convert
        auto h1 = plan_auto_convert(L"xnj-nj", L"что-то", en, ru, false);
        assert(h1.should_convert && h1.replacement == L"что-то");
        auto h2 = plan_auto_convert(L"gj-heccrb", L"по-русски", en, ru, false);
        assert(h2.should_convert && h2.replacement == L"по-русски");
        auto h3 = plan_auto_convert(L"bp-pf", L"из-за", en, ru, false);
        assert(h3.should_convert && h3.replacement == L"из-за");
        auto h4 = plan_auto_convert(L"dc`-nfrb", L"всё-таки", en, ru, false);
        assert(h4.should_convert && h4.replacement == L"всё-таки");
        auto h5 = plan_auto_convert(L"rnj-yb,elm", L"кто-нибудь", en, ru, false);
        assert(h5.should_convert && h5.replacement == L"кто-нибудь");
        auto h6 = plan_auto_convert(L"dj-gthds[", L"во-первых", en, ru, false);
        assert(h6.should_convert && h6.replacement == L"во-первых");
        auto h7 = plan_auto_convert(L"dj-dnjhs[", L"во-вторых", en, ru, false);
        assert(h7.should_convert && h7.replacement == L"во-вторых");

        // Should NOT convert
        assert(!plan_auto_convert(L"hey-ey", L"руч-уч", en, ru, false).should_convert);
        assert(!plan_auto_convert(L"bu-but", L"иг-иге", en, ru, false).should_convert);
        assert(!plan_auto_convert(L"well-known", L"цудд-лтщцт", en, ru, false).should_convert);
        assert(!plan_auto_convert(L"д-е-н-ь-г-и", L"l-t-y-m-u-b", ru, en, false).should_convert);
        assert(!plan_auto_convert(L"шу-шу-шу", L"ie-ie-ie", ru, en, false).should_convert);
        assert(!plan_auto_convert(L"-v", L"-м", en, ru, false).should_convert);
        assert(!plan_auto_convert(L"--help", L"--рудз", en, ru, false).should_convert);
        assert(!plan_auto_convert(L"a--b", L"ф--и", en, ru, false).should_convert);
    }

    // Upstream e571e8d: proper nouns known only capitalized ("zyltrc" -> "яндекс")
    {
        auto p = plan_auto_convert(L"zyltrc", L"яндекс", en, ru, false);
        assert(p.should_convert && p.replacement == L"яндекс");
    }

    // Collision-closed ShortWords: "yt" -> "не", "lf" -> "да", while "vs", "dj", "bp", "im", "ns" stay untouched!
    assert(plan_auto_convert(L"yt", L"не", en, ru, false).should_convert);
    assert(plan_auto_convert(L"lf", L"да", en, ru, false).should_convert);
    assert(!plan_auto_convert(L"vs", L"мы", en, ru, false).should_convert);
    assert(!plan_auto_convert(L"dj", L"во", en, ru, false).should_convert);
    assert(!plan_auto_convert(L"bp", L"из", en, ru, false).should_convert);
    assert(!plan_auto_convert(L"ns", L"ты", en, ru, false).should_convert);
    assert(!plan_auto_convert(L"im.", L"шью", en, ru, false).should_convert);

    // Built-in dev/CLI/slang vetoes & user NeverConvert callback
    for (auto tok : {L"ssh", L"git", L"http", L"npm", L"kubectl", L"хз", L"ща", L"лол", L"спс"}) {
        assert(is_built_in_never_convert(tok));
    }
    auto never_house = [](std::wstring_view w, void*) noexcept -> bool { return w == L"рщгыу"; };
    assert(!plan_auto_convert(L"рщгыу", L"house", ru, en, false, never_house).should_convert);

    // Leading wrappers, paired RU-PC Shift+2 quotes (@...@), and slash commands (.сщьзфсе -> /compact)
    {
        auto p_paren = plan_auto_convert(L"(ghbdtn)", L"(привет)", en, ru, false);
        assert(p_paren.should_convert && p_paren.replacement == L"(привет)");
        auto p_quote = plan_auto_convert(L"@ghbdtn@", L"\"привет\"", en, ru, false);
        assert(p_quote.should_convert && p_quote.replacement == L"\"привет\"");
        auto p_slash = plan_auto_convert(L".сщьзфсе", L"/compact", ru, en, false);
        assert(p_slash.should_convert && p_slash.replacement == L"/compact");
        // Unpaired @mention and #hashtag MUST NEVER auto-convert!
        assert(!plan_auto_convert(L"@ghbdtn", L"\"привет", en, ru, false).should_convert);
        assert(!plan_auto_convert(L"#ghbdtn", L"№привет", en, ru, false).should_convert);
    }

    // Multi-word PhraseTail retroactive fix (PR #52 lineTail upgrade)
    {
        auto t1 = plan_phrase_tail(L"dj ", en, ru);
        assert(t1.replace_char_count == 3 && t1.replacement_prefix == L"во ");
        auto t2 = plan_phrase_tail(L"z yt ", en, ru);
        assert(t2.replace_char_count == 5 && t2.replacement_prefix == L"я не ");
        auto t3 = plan_phrase_tail(L"Привет, dj ", en, ru);
        assert(t3.replace_char_count == 3 && t3.replacement_prefix == L"во ");
        // Guard: "Spain vs " must NOT rewrite "vs" after valid English "Spain"!
        auto t4 = plan_phrase_tail(L"Spain vs ", en, ru);
        assert(t4.replace_char_count == 0);
    }

    // Cyrillic unnatural consonant cluster guard ("brachii" -> "икфсршш" rejected, "агентство" valid)
    assert(!Dict::is_valid_target(L"икфсршш", ru));
    assert(Dict::is_valid_target(L"агентство", ru));

    std::cout << "[PASS] Upstream 3.5.1/3.6.x + v1.2.0 auto-convert pipeline (#15, #22, #34, #35, #41, #49, #51, #54, #59, #64, lineTail)\n";
}

void test_blind_dictionary() {
    const HKL en = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04090409));
    const HKL ru = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04190419));
    const HKL he = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x040D040D));
    assert(!Dict::is_blind_dictionary(en));
    assert(!Dict::is_blind_dictionary(ru));
    assert(Dict::is_blind_dictionary(he));
    std::cout << "[PASS] Generalized blind-dictionary detection (#42)\n";
}

void test_keystroke_buffer() {
    KeystrokeBuffer b;
    assert(b.is_empty());
    assert(b.is_line_empty());

    TypedKey a{'A', 0x1E, false, false};
    TypedKey b_key{'B', 0x30, true, false};
    b.append(a);
    b.append(b_key);
    assert(b.current_word().size() == 2);
    assert(b.current_line().size() == 2);
    assert(b.current_word()[1].shift);

    b.reset();
    assert(b.is_empty() && b.is_line_empty());

    TypedKey space{VK_SPACE, 0x39, false, false};
    TypedKey c{'C', 0x2E, false, false};
    b.append(a);
    b.append_space(space);
    b.append(c);
    b.backspace();
    assert(b.is_empty() && b.current_line().size() == 2);
    b.backspace();
    assert(b.current_word().size() == 1 && b.current_word()[0].vk == 'A');
    b.backspace();
    assert(b.is_empty() && b.is_line_empty());
    std::cout << "[PASS] Keystroke buffer parity tests (rebuild on space/backspace)\n";
}

void test_trigger_routing() {
    assert(decide_trigger_action(ConversionScope::Word, false, 6, 6) == TriggerAction::BufferedWord);
    assert(decide_trigger_action(ConversionScope::Phrase, false, 6, 12) == TriggerAction::BufferedLine);
    assert(decide_trigger_action(ConversionScope::Word, false, 0, 0) == TriggerAction::SelectedText);
    assert(decide_trigger_action(ConversionScope::SystemLine, false, 0, 0) == TriggerAction::SystemLine);
    assert(decide_trigger_action(ConversionScope::Word, true, 0, 0) == TriggerAction::Reconvert);
    assert(decide_trigger_action(ConversionScope::Phrase, true, 0, 2) == TriggerAction::BufferedLine);
    std::cout << "[PASS] Trigger routing parity tests\n";
}

void test_input_safety() {
    assert(is_terminal_process(L"cmd.exe"));
    assert(is_terminal_process(L"powershell.exe"));
    assert(is_terminal_process(L"pwsh.exe"));
    assert(is_terminal_process(L"windowsterminal.exe"));
    assert(is_terminal_process(L"conhost.exe"));
    assert(is_terminal_process(L"openconsole.exe"));
    assert(is_terminal_process(L"bash.exe"));
    assert(is_terminal_process(L"wsl.exe"));
    assert(!is_terminal_process(L"notepad.exe"));

    assert(is_password_manager(L"1password.exe"));
    assert(is_password_manager(L"bitwarden.exe"));
    assert(is_password_manager(L"keepass.exe"));
    assert(is_password_manager(L"keepassxc.exe"));
    assert(!is_password_manager(L"cmd.exe"));

    assert(is_code_editor(L"code.exe"));
    assert(is_code_editor(L"devenv.exe"));
    assert(is_code_editor(L"cursor.exe"));
    assert(!is_code_editor(L"notepad.exe"));

    // Auto-convert MUST be denied in password managers, terminals, remote desktop, and (by default) code editors!
    assert(is_auto_convert_denied(L"1password.exe"));
    assert(is_auto_convert_denied(L"cmd.exe"));
    assert(is_auto_convert_denied(L"powershell.exe"));
    assert(is_auto_convert_denied(L"pwsh.exe"));
    assert(is_auto_convert_denied(L"windowsterminal.exe"));
    assert(is_auto_convert_denied(L"mstsc.exe"));
    assert(is_auto_convert_denied(L"code.exe", false));
    assert(!is_auto_convert_denied(L"code.exe", true));  // Opt-in allowed!
    assert(!is_auto_convert_denied(L"notepad.exe"));
    assert(!is_auto_convert_denied(L"telegram.exe"));
    assert(!is_auto_convert_denied(L"chrome.exe"));
    std::cout << "[PASS] Input safety and process policy tests\n";
}

void test_settings_validation() {
    for (uint32_t value = 0; value <= 4; ++value) {
        assert(Settings::valid_trigger(static_cast<TriggerKey>(value)));
        assert(Settings::valid_case_key(static_cast<CaseKey>(value)));
    }
    for (uint32_t value = 0; value <= 5; ++value)
        assert(Settings::valid_switch_key(static_cast<SwitchKey>(value)));
    for (uint32_t value = 0; value <= 2; ++value)
        assert(Settings::valid_scope(static_cast<ConversionScope>(value)));

    // Hotkey conflict detection
    assert(Settings::hotkeys_conflict(TriggerKey::CtrlDoubleTap, SwitchKey::CtrlDoubleTap, CaseKey::Off));
    assert(Settings::hotkeys_conflict(TriggerKey::CapsLock, SwitchKey::CapsLock, CaseKey::Off));
    assert(Settings::hotkeys_conflict(TriggerKey::CtrlDoubleTap, SwitchKey::CapsLock, CaseKey::CtrlDoubleTap));
    assert(!Settings::hotkeys_conflict(TriggerKey::CtrlDoubleTap, SwitchKey::CapsLock, CaseKey::PauseBreak));
    assert(!Settings::hotkeys_conflict(TriggerKey::CtrlDoubleTap, SwitchKey::Off, CaseKey::Off));

    const HKL en = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04090409));
    const HKL ru = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04190419));
    const HKL other = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04070407));
    const std::vector<LayoutChoice> layouts = {{en, L"English"}, {ru, L"Russian"}};
    assert(Settings::valid_layout_pair(en, ru, layouts));
    assert(!Settings::valid_layout_pair(en, en, layouts));
    assert(!Settings::valid_layout_pair(en, other, layouts));
    std::cout << "[PASS] Settings validation & hotkey conflict tests\n";
}

void test_updater_and_app_rules() {
    assert(compare_semver(L"1.2.2", L"1.2.1") > 0);
    assert(compare_semver(L"1.2.10", L"1.2.2") > 0);
    assert(compare_semver(L"win-v1.2.2", L"1.2.2") == 0);
    assert(compare_semver(L"v1.1.9", L"1.2.0") < 0);

    UpdateInfo info{};
    const char* valid_json =
        "{\n"
        "  \"version\": \"1.2.3\",\n"
        "  \"url\": \"https://github.com/iLuckyStar/RuSwitcher/releases/tag/win-v1.2.3\",\n"
        "  \"notes\": \"line1\\n\\\"quoted\\\" line2\",\n"
        "  \"sha256\": \"abcdef012345\"\n"
        "}";
    assert(parse_version_manifest(valid_json, info));
    assert(info.version == L"1.2.3");
    assert(info.url == L"https://github.com/iLuckyStar/RuSwitcher/releases/tag/win-v1.2.3");
    assert(info.notes == L"line1\n\"quoted\" line2");
    assert(info.sha256 == L"abcdef012345");
    assert(!parse_version_manifest("", info));
    assert(!parse_version_manifest("{\"url\":\"x\"}", info));

    Settings s;
    constexpr std::wstring_view sentinel = L"zz_unit_test_sentinel.exe";
    const auto prev = s.app_default_layout(sentinel);
    s.set_app_default_layout(sentinel, AppLayoutRule::First);
    assert(s.app_default_layout(sentinel) == AppLayoutRule::First);
    assert(s.resolve_app_default_layout(sentinel) == s.first_layout());
    s.set_app_default_layout(sentinel, AppLayoutRule::Second);
    assert(s.app_default_layout(sentinel) == AppLayoutRule::Second);
    assert(s.resolve_app_default_layout(sentinel) == s.second_layout());
    s.set_app_default_layout(sentinel, prev);
    assert(s.app_default_layout(sentinel) == prev);
    std::cout << "[PASS] Updater semver/JSON manifest & per-app default layout rule tests\n";
}

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::cout << "Running RuSwitcher Native v1.2.2 unit tests...\n";
    test_brand_words();
    test_freq_dict();
    test_windows_spellchecker_guards();
    test_blind_dictionary();
    test_two_caps();
    test_next_case();
    test_fix_number();
    test_convert_text_bidirectional();
    test_upstream_351_auto_convert_pipeline();
    test_keystroke_buffer();
    test_trigger_routing();
    test_input_safety();
    test_settings_validation();
    test_updater_and_app_rules();
    CoUninitialize();
    std::cout << "All executed tests passed; " << skipped_tests << " test groups skipped.\n";
    return 0;
}
