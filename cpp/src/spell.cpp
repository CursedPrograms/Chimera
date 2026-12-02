// Chimera - Spelling checker for Edit > Check Spelling...
// Ported from PhotoCraft (crates/text/src/spell.rs & crates/engine/src/cmd/type_spell_cmds.rs).
#include "spell.h"
#include "util.h"
#include <stb_image.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace Spell {
namespace {

static std::string gAssetsDir;

// ---- Minimal UTF-8 helpers (ASCII + Latin-1/extended letters & typographic apostrophes) ----

struct Utf8Char {
    size_t byteOff;
    size_t byteLen;
    uint32_t cp;
};

static std::vector<Utf8Char> decodeUtf8(const std::string& s) {
    std::vector<Utf8Char> out;
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const unsigned char c0 = (unsigned char)s[i];
        uint32_t cp = c0;
        size_t len = 1;
        if (c0 < 0x80) {
            cp = c0; len = 1;
        } else if ((c0 & 0xE0) == 0xC0 && i + 1 < n) {
            cp = ((uint32_t)(c0 & 0x1F) << 6) | (uint32_t)((unsigned char)s[i + 1] & 0x3F);
            len = 2;
        } else if ((c0 & 0xF0) == 0xE0 && i + 2 < n) {
            cp = ((uint32_t)(c0 & 0x0F) << 12) |
                 ((uint32_t)((unsigned char)s[i + 1] & 0x3F) << 6) |
                 (uint32_t)((unsigned char)s[i + 2] & 0x3F);
            len = 3;
        } else if ((c0 & 0xF8) == 0xF0 && i + 3 < n) {
            cp = ((uint32_t)(c0 & 0x07) << 18) |
                 ((uint32_t)((unsigned char)s[i + 1] & 0x3F) << 12) |
                 ((uint32_t)((unsigned char)s[i + 2] & 0x3F) << 6) |
                 (uint32_t)((unsigned char)s[i + 3] & 0x3F);
            len = 4;
        }
        out.push_back({i, len, cp});
        i += len;
    }
    return out;
}

static void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

static bool isUpperCp(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return true;
    if ((cp >= 0xC0 && cp <= 0xD6) || (cp >= 0xD8 && cp <= 0xDE)) return true;
    return false;
}

static bool isLowerCp(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return true;
    if ((cp >= 0xDF && cp <= 0xF6) || (cp >= 0xF8 && cp <= 0xFF)) return true;
    return false;
}

static bool isAlphaCp(uint32_t cp) {
    if (isUpperCp(cp) || isLowerCp(cp)) return true;
    if (cp >= 0x0100 && cp <= 0x024F) return true; // Latin Extended-A/B
    return false;
}

static bool isNumericCp(uint32_t cp) {
    return cp >= '0' && cp <= '9';
}

static bool isAlnumCp(uint32_t cp) {
    return isAlphaCp(cp) || isNumericCp(cp);
}

static uint32_t toLowerCp(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + ('a' - 'A');
    if ((cp >= 0xC0 && cp <= 0xD6) || (cp >= 0xD8 && cp <= 0xDE)) return cp + 32;
    return cp;
}

static uint32_t toUpperCp(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return cp - ('a' - 'A');
    if ((cp >= 0xE0 && cp <= 0xF6) || (cp >= 0xF8 && cp <= 0xFE)) return cp - 32;
    return cp;
}

static std::string toUpperUtf8(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (const auto& ch : decodeUtf8(s)) appendUtf8(out, toUpperCp(ch.cp));
    return out;
}

// Typographic apostrophes -> ASCII '\'' (after PhotoCraft crates/text/src/spell.rs normalize).
static std::string normalizeApostrophes(const std::string& w) {
    std::string out;
    out.reserve(w.size());
    for (const auto& ch : decodeUtf8(w)) {
        if (ch.cp == 0x2019 || ch.cp == 0x2018 || ch.cp == 0x02BC) out.push_back('\'');
        else appendUtf8(out, ch.cp);
    }
    return out;
}

static std::string capitalizeUtf8(const std::string& w) {
    const auto chars = decodeUtf8(w);
    if (chars.empty()) return "";
    std::string out;
    out.reserve(w.size());
    appendUtf8(out, toUpperCp(chars[0].cp));
    for (size_t i = 1; i < chars.size(); ++i) appendUtf8(out, chars[i].cp);
    return out;
}

static bool isAposCp(uint32_t cp) {
    return cp == '\'' || cp == 0x2019 || cp == 0x02BC;
}

// Scratch rows for Damerau-Levenshtein (after PhotoCraft crates/text/src/spell.rs Rows & distance).
struct Rows {
    std::vector<size_t> prev2;
    std::vector<size_t> prev;
    std::vector<size_t> cur;
};

static int osaDistance(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, size_t maxD, Rows& rows) {
    const size_t n = a.size(), m = b.size();
    const size_t diff = n > m ? (n - m) : (m - n);
    if (diff > maxD) return -1;
    rows.prev2.assign(m + 1, 0);
    rows.prev.resize(m + 1);
    for (size_t j = 0; j <= m; ++j) rows.prev[j] = j;
    rows.cur.assign(m + 1, 0);
    for (size_t i = 1; i <= n; ++i) {
        rows.cur[0] = i;
        size_t rowMin = rows.cur[0];
        for (size_t j = 1; j <= m; ++j) {
            const size_t cost = (a[i - 1] != b[j - 1]) ? 1u : 0u;
            size_t v = std::min({rows.prev[j] + 1, rows.cur[j - 1] + 1, rows.prev[j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                v = std::min(v, rows.prev2[j - 2] + 1);
            }
            rows.cur[j] = v;
            if (v < rowMin) rowMin = v;
        }
        if (rowMin > maxD) return -1;
        rows.prev2.swap(rows.prev);
        rows.prev.swap(rows.cur);
    }
    return rows.prev[m] <= maxD ? (int)rows.prev[m] : -1;
}

// Decompress an RFC 1952 gzip byte buffer using stb_image's RFC 1951 raw deflate decoder.
static bool gunzipBytes(const std::vector<uint8_t>& gz, std::string& out) {
    if (gz.size() < 18) return false;
    if (gz[0] != 0x1F || gz[1] != 0x8B || gz[2] != 8) return false;
    const uint8_t flg = gz[3];
    size_t pos = 10;
    if (flg & 0x04) { // FEXTRA
        if (pos + 2 > gz.size()) return false;
        const size_t xlen = (size_t)gz[pos] | ((size_t)gz[pos + 1] << 8);
        pos += 2 + xlen;
    }
    if (flg & 0x08) { // FNAME
        while (pos < gz.size() && gz[pos] != 0) ++pos;
        ++pos;
    }
    if (flg & 0x10) { // FCOMMENT
        while (pos < gz.size() && gz[pos] != 0) ++pos;
        ++pos;
    }
    if (flg & 0x02) { // FHCRC
        pos += 2;
    }
    if (pos + 8 > gz.size()) return false;
    const size_t payloadLen = gz.size() - 8 - pos;
    int outLen = 0;
    char* decoded = stbi_zlib_decode_noheader_malloc(reinterpret_cast<const char*>(gz.data() + pos), (int)payloadLen, &outLen);
    if (!decoded || outLen <= 0) {
        if (decoded) std::free(decoded);
        return false;
    }
    out.assign(decoded, (size_t)outLen);
    std::free(decoded);
    return true;
}

static std::string findDictFile() {
    std::vector<fs::path> candidates;
    if (!gAssetsDir.empty()) candidates.push_back(u8path(gAssetsDir) / "dict" / "en_US-scowl-50.txt.gz");
#ifdef _WIN32
    wchar_t exeBuf[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exeBuf, MAX_PATH) > 0) {
        const fs::path exeDir = fs::path(exeBuf).parent_path();
        candidates.push_back(exeDir / "assets" / "dict" / "en_US-scowl-50.txt.gz");
        candidates.push_back(exeDir.parent_path().parent_path() / "assets" / "dict" / "en_US-scowl-50.txt.gz");
    }
#endif
    candidates.push_back(fs::path("assets") / "dict" / "en_US-scowl-50.txt.gz");
    candidates.push_back(fs::path("cpp") / "assets" / "dict" / "en_US-scowl-50.txt.gz");
    candidates.push_back(fs::path("..") / "assets" / "dict" / "en_US-scowl-50.txt.gz");
    std::error_code ec;
    for (const auto& p : candidates) {
        if (fs::exists(p, ec) && fs::is_regular_file(p, ec)) return p.u8string();
    }
    return "";
}

} // namespace

void setAssetsDir(const std::string& assetsDir) {
    gAssetsDir = assetsDir;
}

std::string toLowerUtf8(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (const auto& ch : decodeUtf8(s)) appendUtf8(out, toLowerCp(ch.cp));
    return out;
}

// after PhotoCraft (crates/text/src/spell.rs Dictionary::english)
const Dictionary& Dictionary::english() {
    static std::once_flag once;
    static Dictionary dict;
    std::call_once(once, []() {
        const std::string path = findDictFile();
        if (!path.empty()) {
            std::ifstream rf(u8path(path), std::ios::binary);
            std::vector<uint8_t> gz((std::istreambuf_iterator<char>(rf)), {});
            std::string list;
            if (gunzipBytes(gz, list)) {
                dict = Dictionary::fromList(list);
            }
        }
    });
    return dict;
}

// after PhotoCraft (crates/text/src/spell.rs Dictionary::from_list)
Dictionary Dictionary::fromList(const std::string& list) {
    Dictionary d;
    uint8_t level = 50;
    size_t pos = 0;
    const size_t n = list.size();
    while (pos < n) {
        size_t end = list.find('\n', pos);
        if (end == std::string::npos) end = n;
        size_t a = pos, b = end;
        while (a < b && (unsigned char)list[a] <= 32) ++a;
        while (b > a && (unsigned char)list[b - 1] <= 32) --b;
        pos = (end < n) ? (end + 1) : n;
        if (a >= b) continue;
        if (list[a] == '#') {
            int lv = std::atoi(list.substr(a + 1, b - a - 1).c_str());
            if (lv > 0 && lv <= 255) level = (uint8_t)lv;
            continue;
        }
        std::string w = list.substr(a, b - a);
        if (d.words.find(w) != d.words.end()) continue;
        d.words.emplace(w, level);
        d.byLower[toLowerUtf8(w)].push_back(std::move(w));
    }

    for (const auto& kv : d.byLower) {
        const std::string& lw = kv.first;
        const auto decoded = decodeUtf8(lw);
        std::vector<uint32_t> cps;
        cps.reserve(decoded.size());
        for (const auto& c : decoded) cps.push_back(c.cp);
        const size_t clen = cps.size();
        if (d.byLen.size() <= clen) d.byLen.resize(clen + 1);
        uint8_t minLvl = 50;
        for (const auto& f : kv.second) {
            auto it = d.words.find(f);
            if (it != d.words.end() && it->second < minLvl) minLvl = it->second;
        }
        d.byLen[clen].push_back({lw, std::move(cps), minLvl});
    }
    for (auto& bucket : d.byLen) {
        std::sort(bucket.begin(), bucket.end(), [](const Entry& x, const Entry& y) {
            return x.lower < y.lower;
        });
    }
    return d;
}

// after PhotoCraft (crates/text/src/spell.rs Dictionary::check)
bool Dictionary::check(const std::string& word, const std::unordered_set<std::string>& user) const {
    std::string w = normalizeApostrophes(word);
    if (w.size() > 2 && (w.compare(w.size() - 2, 2, "'s") == 0 || w.compare(w.size() - 2, 2, "'S") == 0)) {
        w.resize(w.size() - 2);
    }
    size_t a = 0, b = w.size();
    while (a < b && w[a] == '\'') ++a;
    while (b > a && w[b - 1] == '\'') --b;
    w = w.substr(a, b - a);
    if (w.empty()) return true;

    const auto chars = decodeUtf8(w);
    bool hasAlpha = false;
    for (const auto& ch : chars) {
        if (isNumericCp(ch.cp)) return true;
        if (isAlphaCp(ch.cp)) hasAlpha = true;
    }
    if (!hasAlpha) return true;

    const std::string lower = toLowerUtf8(w);
    if (user.find(lower) != user.end() || words.find(w) != words.end()) return true;
    const auto it = byLower.find(lower);
    if (it == byLower.end()) return false;

    bool allCaps = true;
    for (const auto& ch : chars) {
        if (isAlphaCp(ch.cp) && !isUpperCp(ch.cp)) { allCaps = false; break; }
    }
    bool firstCap = !chars.empty() && isUpperCp(chars[0].cp);
    if (firstCap) {
        for (size_t i = 1; i < chars.size(); ++i) {
            if (isUpperCp(chars[i].cp)) { firstCap = false; break; }
        }
    }
    for (const auto& f : it->second) {
        bool fLower = true;
        for (const auto& ch : decodeUtf8(f)) {
            if (isUpperCp(ch.cp)) { fLower = false; break; }
        }
        if (allCaps || (fLower && firstCap) || (firstCap && capitalizeUtf8(f) == w)) return true;
    }
    return false;
}

// after PhotoCraft (crates/text/src/spell.rs Dictionary::suggest)
std::vector<std::string> Dictionary::suggest(const std::string& word, size_t max) const {
    if (max == 0) return {};
    const std::string w = normalizeApostrophes(word);
    const std::string lower = toLowerUtf8(w);
    const auto ldec = decodeUtf8(lower);
    std::vector<uint32_t> lc;
    lc.reserve(ldec.size());
    for (const auto& c : ldec) lc.push_back(c.cp);
    const size_t n = lc.size();
    const size_t maxD = (n <= 4) ? 1u : 2u;

    std::vector<uint32_t> sorted = lc;
    std::sort(sorted.begin(), sorted.end());
    auto isAnagram = [&](const std::vector<uint32_t>& cc) {
        if (cc.size() != sorted.size()) return false;
        std::vector<uint32_t> tmp = cc;
        std::sort(tmp.begin(), tmp.end());
        return tmp == sorted;
    };

    struct Cand {
        int dist;
        bool notAnagram;
        uint8_t level;
        const std::string* lower;
    };
    std::vector<Cand> found;
    Rows rows;
    const size_t lo = (n > maxD) ? (n - maxD) : 0;
    const size_t hi = std::min(n + maxD, byLen.empty() ? 0 : (byLen.size() - 1));
    for (size_t len = lo; len <= hi; ++len) {
        for (const auto& e : byLen[len]) {
            const int d = osaDistance(lc, e.chars, maxD, rows);
            if (d >= 0) {
                found.push_back({d, !isAnagram(e.chars), e.level, &e.lower});
            }
        }
    }
    std::sort(found.begin(), found.end(), [](const Cand& x, const Cand& y) {
        if (x.dist != y.dist) return x.dist < y.dist;
        if (x.notAnagram != y.notAnagram) return x.notAnagram < y.notAnagram;
        if (x.level != y.level) return x.level < y.level;
        return *x.lower < *y.lower;
    });

    const auto wchars = decodeUtf8(w);
    size_t alphaCount = 0;
    bool allAlphaUpper = true;
    for (const auto& ch : wchars) {
        if (isAlphaCp(ch.cp)) {
            ++alphaCount;
            if (!isUpperCp(ch.cp)) allAlphaUpper = false;
        }
    }
    const bool allCaps = allAlphaUpper && alphaCount > 1;
    const bool firstCap = !wchars.empty() && isUpperCp(wchars[0].cp);

    std::vector<std::string> out;
    for (const auto& c : found) {
        const auto it = byLower.find(*c.lower);
        if (it == byLower.end()) continue;
        std::vector<std::string> forms = it->second;
        std::stable_sort(forms.begin(), forms.end(), [](const std::string& a, const std::string& b) {
            auto hasUp = [](const std::string& s) {
                for (const auto& ch : decodeUtf8(s)) if (isUpperCp(ch.cp)) return true;
                return false;
            };
            return hasUp(a) < hasUp(b);
        });
        for (const auto& form : forms) {
            std::string s = allCaps ? toUpperUtf8(form) : (firstCap ? capitalizeUtf8(form) : form);
            if (s != w && std::find(out.begin(), out.end(), s) == out.end()) {
                out.push_back(std::move(s));
                if (out.size() >= max) return out;
            }
        }
    }
    return out;
}

std::vector<Misspelling> Dictionary::misspellings(const std::string& text, const std::unordered_set<std::string>& user) const {
    std::vector<Misspelling> out;
    for (const auto& sp : wordSpans(text)) {
        const std::string w = text.substr(sp.first, sp.second - sp.first);
        if (!check(w, user)) out.push_back({sp.first, sp.second, w});
    }
    return out;
}

// after PhotoCraft (crates/text/src/spell.rs words)
std::vector<std::pair<size_t, size_t>> wordSpans(const std::string& text) {
    const auto chars = decodeUtf8(text);
    std::vector<std::pair<size_t, size_t>> out;
    bool inWord = false;
    size_t start = 0;
    for (size_t i = 0; i < chars.size(); ++i) {
        const uint32_t cp = chars[i].cp;
        const bool innerApos = isAposCp(cp) && inWord && (i + 1 < chars.size()) && isAlphaCp(chars[i + 1].cp);
        if (isAlnumCp(cp) || innerApos) {
            if (!inWord) { inWord = true; start = chars[i].byteOff; }
        } else if (inWord) {
            out.push_back({start, chars[i].byteOff});
            inWord = false;
        }
    }
    if (inWord) out.push_back({start, text.size()});
    return out;
}

// after PhotoCraft (crates/text/src/spell.rs edit_distance)
int editDistance(const std::string& a, const std::string& b, int maxDist) {
    if (maxDist < 0) return -1;
    std::vector<uint32_t> ac, bc;
    for (const auto& ch : decodeUtf8(a)) ac.push_back(ch.cp);
    for (const auto& ch : decodeUtf8(b)) bc.push_back(ch.cp);
    Rows rows;
    return osaDistance(ac, bc, (size_t)maxDist, rows);
}

// after PhotoCraft (crates/engine/src/cmd/type_spell_cmds.rs char_offsets)
std::vector<size_t> charOffsets(const std::string& text, const std::vector<size_t>& byteOffsets) {
    const auto chars = decodeUtf8(text);
    std::vector<size_t> result;
    result.reserve(byteOffsets.size());
    size_t idx = 0;
    for (size_t target : byteOffsets) {
        const size_t clamped = std::min(target, text.size());
        while (idx < chars.size() && chars[idx].byteOff < clamped) ++idx;
        result.push_back(idx);
    }
    return result;
}

// ---- Document-level Check Spelling (after PhotoCraft crates/engine/src/cmd/type_spell_cmds.rs) ----

bool hasTextLayers(const Doc& d) {
    for (const Layer& l : d.layers) {
        if (l.isText() && !l.locked) return true;
    }
    return false;
}

std::vector<DocMisspelling> listDocMisspellings(const Doc& d, bool allLayers,
                                                const std::unordered_set<std::string>& userAndIgnore,
                                                size_t maxSuggestions) {
    std::vector<DocMisspelling> out;
    const Dictionary& dict = Dictionary::english();
    auto scanLayer = [&](int idx) {
        if (idx < 0 || idx >= (int)d.layers.size()) return;
        const Layer& l = d.layers[idx];
        if (!l.isText() || l.locked) return;
        const auto misses = dict.misspellings(l.text.str, userAndIgnore);
        for (const auto& m : misses) {
            out.push_back({idx, m.start, m.end, m.word, dict.suggest(m.word, maxSuggestions)});
        }
    };
    if (allLayers) {
        // Top to bottom (Layers panel order, matching PhotoCraft type_layers)
        for (int i = (int)d.layers.size() - 1; i >= 0; --i) scanLayer(i);
    } else {
        scanLayer(d.active);
    }
    return out;
}

bool changeDocMisspelling(Doc& d, int layerIndex, size_t start, size_t end,
                          const std::string& expectedWord, const std::string& replacement) {
    if (layerIndex < 0 || layerIndex >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIndex];
    if (!l.isText() || l.locked) return false;
    if (start > end || end > l.text.str.size()) return false;
    if (!expectedWord.empty() && l.text.str.compare(start, end - start, expectedWord) != 0) return false;
    l.text.str.replace(start, end - start, replacement);
    renderFill(d, l);
    d.dirty = true;
    return true;
}

int changeAllDocMisspellings(Doc& d, bool allLayers, int singleLayerIndex,
                             const std::string& word, const std::string& replacement, int& layersTouched) {
    layersTouched = 0;
    if (word.empty()) return 0;
    int total = 0;
    auto processLayer = [&](int idx) {
        if (idx < 0 || idx >= (int)d.layers.size()) return;
        Layer& l = d.layers[idx];
        if (!l.isText() || l.locked) return;
        std::vector<std::pair<size_t, size_t>> hits;
        for (const auto& sp : wordSpans(l.text.str)) {
            if (l.text.str.compare(sp.first, sp.second - sp.first, word) == 0) hits.push_back(sp);
        }
        if (hits.empty()) return;
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
            l.text.str.replace(it->first, it->second - it->first, replacement);
            ++total;
        }
        renderFill(d, l);
        ++layersTouched;
    };
    if (allLayers) {
        for (int i = (int)d.layers.size() - 1; i >= 0; --i) processLayer(i);
    } else {
        processLayer(singleLayerIndex);
    }
    if (total > 0) d.dirty = true;
    return total;
}

} // namespace Spell
