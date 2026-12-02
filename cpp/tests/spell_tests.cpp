// Chimera - Check Spelling self-tests ported from PhotoCraft.
// Ported from PhotoCraft (crates/text/src/spell.rs & crates/engine/src/cmd/type_spell_cmds.rs).
#include "spell.h"
#include "doc.h"
#include "text.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

// 1. after PhotoCraft (crates/text/src/spell.rs all_caps_possessive_is_accepted)
static bool testAllCapsPossessiveAccepted() {
    const Spell::Dictionary& d = Spell::Dictionary::english();
    const std::unordered_set<std::string> none;
    const char* ok[] = {"MOTHER'S", "MONDAY'S", "Mother's", "mother's", "MOTHER\xe2\x80\x99S"};
    for (const char* w : ok) {
        if (!d.check(w, none)) return false;
    }
    if (d.check("MOTHER'SX", none)) return false;
    return true;
}

// 2. after PhotoCraft (crates/text/src/spell.rs bundled_dictionary_loads)
static bool testBundledDictionaryLoads() {
    const Spell::Dictionary& d = Spell::Dictionary::english();
    if (d.size() <= 70000) return false;
    const std::unordered_set<std::string> none;
    const char* good[] = {
        "the", "The", "THE", "color", "colors", "running", "don't",
        "don\xe2\x80\x99t", "Paris", "PARIS", "photographer's", "NASA",
        "2026", "B2B"
    };
    for (const char* w : good) {
        if (!d.check(w, none)) return false;
    }
    const char* bad[] = {"teh", "recieve", "paris", "Photograpy", "zxqv"};
    for (const char* w : bad) {
        if (d.check(w, none)) return false;
    }
    return true;
}

// 3. after PhotoCraft (crates/text/src/spell.rs suggestions_rank_by_distance_then_frequency)
static bool testSuggestionsRanking() {
    const Spell::Dictionary& d = Spell::Dictionary::english();
    const auto sTeh = d.suggest("teh", 3);
    if (sTeh.empty() || sTeh[0] != "the") return false;
    const auto sRec = d.suggest("recieve", 5);
    if (std::find(sRec.begin(), sRec.end(), "receive") == sRec.end()) return false;
    const auto sWrold = d.suggest("Wrold", 1);
    if (sWrold.size() != 1 || sWrold[0] != "World") return false;
    const auto sBrwon = d.suggest("brwon", 1);
    if (sBrwon.size() != 1 || sBrwon[0] != "brown") return false;
    const auto sHelo = d.suggest("HELO", 5);
    if (sHelo.empty()) return false;
    for (unsigned char c : sHelo[0]) {
        if (c >= 'a' && c <= 'z') return false;
    }
    return true;
}

// 4. after PhotoCraft (crates/text/src/spell.rs misspellings_and_user_words)
static bool testMisspellingsAndUserWords() {
    const Spell::Dictionary d = Spell::Dictionary::fromList("#10\nhello\nworld\nParis\n");
    const std::string text = "Hello wrld, Paris paris photocraft 42x";
    const std::unordered_set<std::string> none;
    const auto m = d.misspellings(text, none);
    if (m.size() != 3 || m[0].word != "wrld" || m[1].word != "paris" || m[2].word != "photocraft") return false;
    if (text.substr(m[0].start, m[0].end - m[0].start) != "wrld") return false;
    const std::unordered_set<std::string> user = {"photocraft"};
    if (d.misspellings(text, user).size() != 2) return false;
    return true;
}

// 5. after PhotoCraft (crates/text/src/spell.rs tokenizer_and_distance & type_spell_cmds.rs char_offsets)
static bool testTokenizerDistanceAndCharOffsets() {
    const std::string t = "it's well-known 'quoted' caf\xc3\xa9";
    const auto spans = Spell::wordSpans(t);
    const std::vector<std::string> want = {"it's", "well", "known", "quoted", "caf\xc3\xa9"};
    if (spans.size() != want.size()) return false;
    for (size_t i = 0; i < spans.size(); ++i) {
        if (t.substr(spans[i].first, spans[i].second - spans[i].first) != want[i]) return false;
    }
    if (Spell::editDistance("teh", "the", 2) != 1) return false;
    if (Spell::editDistance("teh", "toe", 2) != 2) return false;
    if (Spell::editDistance("teh", "banana", 2) != -1) return false;
    if (Spell::editDistance("edit.undoo", "edit.undo", 2) != 1) return false;

    const std::string mb = "caf\xc3\xa9 na\xc3\xafve \xe2\x98\x83 r\xc3\xa9sum\xc3\xa9";
    // Byte offsets: 0('c'), 5(' '), 6('n'), 12(' '), 13(snowman 3B), 16(' '), 17('r'), end
    const std::vector<size_t> bOffs = {0, 5, 6, 12, 13, 16, 17, mb.size()};
    const auto cOffs = Spell::charOffsets(mb, bOffs);
    const std::vector<size_t> expected = {0, 4, 5, 10, 11, 12, 13, 19};
    if (cOffs != expected) return false;
    return true;
}

// 6. after PhotoCraft (crates/engine/src/cmd/type_spell_cmds.rs list, change, change_all)
static bool testDocSpellCheckAndChangeAll() {
    Doc d = newDoc(240, 120, true);
    if (Spell::hasTextLayers(d)) return false;

    Fill f; f.kind = FILL_SOLID; f.colour[0] = f.colour[1] = f.colour[2] = 0.0f;
    Text t1; t1.str = "Teh quik brwon fox"; t1.font = defaultFont(); t1.size = 18.0f; t1.x = 10; t1.y = 20;
    addTextLayer(d, t1, f);
    const int idx1 = d.active;

    Text t2; t2.str = "Teh recieve teh"; t2.font = defaultFont(); t2.size = 18.0f; t2.x = 10; t2.y = 60;
    addTextLayer(d, t2, f);
    const int idx2 = d.active;

    if (!Spell::hasTextLayers(d)) return false;

    std::unordered_set<std::string> user;
    const auto allM = Spell::listDocMisspellings(d, true, user, 5);
    if (allM.size() != 6) return false; // idx2: Teh, recieve, teh (3); idx1: Teh, quik, brwon (3)

    // Single-layer list checks active layer (idx2) only
    const auto oneM = Spell::listDocMisspellings(d, false, user, 5);
    if (oneM.size() != 3 || oneM[0].layerIndex != idx2) return false;

    // ChangeAll "Teh" -> "The" across all layers touches both layers (2 occurrences)
    int touched = 0;
    const int changed = Spell::changeAllDocMisspellings(d, true, idx2, "Teh", "The", touched);
    if (changed != 2 || touched != 2) return false;
    if (d.layers[idx1].text.str.rfind("The ", 0) != 0) return false;
    if (d.layers[idx2].text.str.rfind("The ", 0) != 0) return false;

    // Single Change replaces "recieve" -> "receive"
    const auto rem = Spell::listDocMisspellings(d, false, user, 5);
    if (rem.size() != 2 || rem[0].word != "recieve") return false;
    if (!Spell::changeDocMisspelling(d, rem[0].layerIndex, rem[0].start, rem[0].end, "recieve", "receive")) return false;
    if (d.layers[idx2].text.str != "The receive teh") return false;

    // Adding custom word hides it from misspellings
    user.insert("quik");
    user.insert("brwon");
    const auto afterUser = Spell::listDocMisspellings(d, true, user, 5);
    if (afterUser.size() != 1 || afterUser[0].word != "teh") return false;
    return true;
}

} // namespace

int runSpellSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"Spell: all-caps & typographic possessives accepted (SCOWL)", testAllCapsPossessiveAccepted},
        {"Spell: bundled SCOWL-50 English dictionary (>70k words) checks & rejects", testBundledDictionaryLoads},
        {"Spell: Damerau-Levenshtein suggestions rank by distance, anagram, frequency & case", testSuggestionsRanking},
        {"Spell: custom dictionary fromList, misspellings byte ranges & user words", testMisspellingsAndUserWords},
        {"Spell: UTF-8 word tokenizer, editDistance & single-pass charOffsets", testTokenizerDistanceAndCharOffsets},
        {"Edit: Check Spelling multi-layer list, Change, Change All & user dictionary", testDocSpellCheckAndChangeAll},
    };
    int failed = 0;
    for (const Test& t : tests) {
        const bool ok = t.run();
        fprintf(stderr, "selftest: %s: %s\n", ok ? "PASS" : "FAIL", t.name);
        if (!ok) ++failed;
        ++totalOut;
    }
    return failed;
}
