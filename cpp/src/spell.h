// Chimera - Spelling checker for Edit > Check Spelling...
// Ported from PhotoCraft (crates/text/src/spell.rs & crates/engine/src/cmd/type_spell_cmds.rs).
#pragma once
#include "doc.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Spell {

struct Misspelling {
    size_t start = 0; // byte offset in checked UTF-8 text
    size_t end = 0;
    std::string word;
};

struct DocMisspelling {
    int layerIndex = -1;
    size_t start = 0; // byte offset in layer.text.str
    size_t end = 0;
    std::string word;
    std::vector<std::string> suggestions;
};

struct Dictionary {
    struct Entry {
        std::string lower;
        std::vector<uint32_t> chars;
        uint8_t level = 50;
    };

    // Word (as listed) -> SCOWL frequency level (10 = most common .. 50).
    std::unordered_map<std::string, uint8_t> words;
    // Lowercase form -> listed forms (for case-insensitive lookups and suggestions).
    std::unordered_map<std::string, std::vector<std::string>> byLower;
    // Lowercase words grouped by Unicode char length, for fast edit-distance suggestions.
    std::vector<std::vector<Entry>> byLen;

    // The bundled SCOWL size 50 American English dictionary (decoded once from assets/dict/en_US-scowl-50.txt.gz).
    static const Dictionary& english();

    // Builds a dictionary from one word per line; `#NN` lines set the SCOWL level of words after.
    static Dictionary fromList(const std::string& list);

    size_t size() const { return words.size(); }
    bool empty() const { return words.empty(); }

    // Whether `word` is spelled correctly (also accepting `user` words, compared lowercased).
    bool check(const std::string& word, const std::unordered_set<std::string>& user) const;

    // Up to `max` suggestions for a misspelled word, nearest first (then anagrams, then SCOWL level),
    // with the input word's case pattern applied.
    std::vector<std::string> suggest(const std::string& word, size_t max = 5) const;

    // Misspelled words of `text` in order.
    std::vector<Misspelling> misspellings(const std::string& text, const std::unordered_set<std::string>& user) const;
};

// Optional: inform the dictionary loader of the resolved assets directory.
void setAssetsDir(const std::string& assetsDir);

// Byte ranges of words in UTF-8 `text`: letters/digits with inner apostrophes (hyphens split).
std::vector<std::pair<size_t, size_t>> wordSpans(const std::string& text);

// Damerau-Levenshtein (optimal string alignment) distance in Unicode chars, or -1 when above `maxDist`.
int editDistance(const std::string& a, const std::string& b, int maxDist);

// Maps ascending UTF-8 byte offsets to Unicode character offsets in a single forward pass.
std::vector<size_t> charOffsets(const std::string& text, const std::vector<size_t>& byteOffsets);

// Document-level spell-checking actions (after PhotoCraft crates/engine/src/cmd/type_spell_cmds.rs).
bool hasTextLayers(const Doc& d);
std::vector<DocMisspelling> listDocMisspellings(const Doc& d, bool allLayers,
                                                const std::unordered_set<std::string>& userAndIgnore,
                                                size_t maxSuggestions = 5);
bool changeDocMisspelling(Doc& d, int layerIndex, size_t start, size_t end,
                          const std::string& expectedWord, const std::string& replacement);
int changeAllDocMisspellings(Doc& d, bool allLayers, int singleLayerIndex,
                             const std::string& word, const std::string& replacement, int& layersTouched);

// Lowercase a UTF-8 word (ASCII + Latin-1) for user/ignore dictionary sets.
std::string toLowerUtf8(const std::string& s);

} // namespace Spell
