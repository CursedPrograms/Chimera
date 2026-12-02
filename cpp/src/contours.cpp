// Chimera - contour files, the user contour library and Scale Effects. See contours.h.
#include "contours.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>

namespace Contours {

// ---------- UTF-8 <-> UTF-16 for the names
static std::vector<uint16_t> utf16(const std::string& s, size_t cap) {
    std::vector<uint16_t> o;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        uint32_t cp; int n;
        if (c < 0x80) { cp = c; n = 1; } else if ((c >> 5) == 6) { cp = c & 31; n = 2; } else if ((c >> 4) == 14) { cp = c & 15; n = 3; } else { cp = c & 7; n = 4; }
        if (i + n > s.size()) break;
        for (int k = 1; k < n; ++k) cp = (cp << 6) | ((unsigned char)s[i + k] & 63);
        i += n;
        if (cp >= 0x10000) {
            if (o.size() + 2 > cap) break;   // never split a surrogate pair at the cap
            cp -= 0x10000; o.push_back((uint16_t)(0xD800 + (cp >> 10))); o.push_back((uint16_t)(0xDC00 + (cp & 0x3FF)));
        } else {
            if (o.size() + 1 > cap) break;
            o.push_back((uint16_t)cp);
        }
    }
    return o;
}
static std::string utf8(const std::vector<uint16_t>& u) {
    std::string o;
    for (size_t i = 0; i < u.size(); ++i) {
        uint32_t cp = u[i];
        if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < u.size() && u[i + 1] >= 0xDC00 && u[i + 1] < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (u[i + 1] - 0xDC00); ++i; }
        else if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 63)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
    }
    return o;
}

// ---------- .shc (shc.rs parse / write)
struct Reader {
    const std::vector<uint8_t>& d; size_t p = 0;
    bool need(size_t n) const { return d.size() - p >= n; }
    bool u8(uint8_t& v) { if (!need(1)) return false; v = d[p++]; return true; }
    bool u16(uint16_t& v) { if (!need(2)) return false; v = (uint16_t)(d[p] << 8 | d[p + 1]); p += 2; return true; }
    bool u32(uint32_t& v) { if (!need(4)) return false; v = (uint32_t)d[p] << 24 | (uint32_t)d[p + 1] << 16 | (uint32_t)d[p + 2] << 8 | d[p + 3]; p += 4; return true; }
    bool count(uint64_t n, uint64_t each) const { return n <= (d.size() - p) / std::max<uint64_t>(each, 1); }
};
static bool readName(Reader& r, std::string& name) {
    uint32_t n;
    if (!r.u32(n) || !r.count(n, 2)) return false;
    std::vector<uint16_t> units;
    int last = -1;
    for (uint32_t i = 0; i < n; ++i) {
        uint16_t u;
        if (!r.u16(u)) return false;
        last = u;
        if (units.size() < SHC_MAX_NAME_UNITS) units.push_back(u);
    }
    // a count that leaves the terminating null out: skip it
    if (last != 0 && r.need(2) && r.d[r.p] == 0 && r.d[r.p + 1] == 0) r.p += 2;
    while (!units.empty() && units.back() == 0) units.pop_back();
    name = utf8(units);
    return true;
}
bool parseShc(const std::vector<uint8_t>& data, std::vector<FxContour>& out, std::string& err) {
    Reader r{data};
    auto fail = [&](const char* why) { err = why; return false; };
    if (!r.need(4) || data[0] != '8' || data[1] != 'B' || data[2] != 'F' || data[3] != 'S') return fail("not a contour file (no 8BFS signature)");
    r.p = 4;
    uint16_t version; uint32_t count;
    if (!r.u16(version)) return fail("truncated contour file");
    if (version != 1) return fail("unsupported contour file version");
    if (!r.u32(count) || !r.count(count, 18)) return fail("truncated contour file");
    if (count > SHC_MAX_CONTOURS) return fail("too many contours in an .shc file");
    std::vector<FxContour> list;
    for (uint32_t c = 0; c < count; ++c) {
        uint32_t v;
        if (!r.u32(v)) return fail("truncated contour file");
        if (v != 1 && v != 2) return fail("unknown contour version");
        FxContour fc;
        if (!readName(r, fc.name)) return fail("truncated contour file");
        uint16_t n;
        if (!r.u16(n) || !r.count(n, v == 2 ? 5 : 4)) return fail("truncated contour file");
        if (n > SHC_MAX_POINTS) return fail("too many points in a contour");
        for (uint16_t i = 0; i < n; ++i) {
            uint16_t o, in;
            if (!r.u16(o) || !r.u16(in)) return fail("truncated contour file");
            fc.xy.push_back(std::min(255, (int)in) / 255.0f); fc.xy.push_back(std::min(255, (int)o) / 255.0f);
        }
        fc.corners.assign(n, 0);
        if (v == 2)
            for (uint16_t i = 0; i < n; ++i) { uint8_t b; if (!r.u8(b)) return fail("truncated contour file"); fc.corners[i] = b == 0; }
        if (!r.need(8)) return fail("truncated contour file");
        r.p += 8;
        list.push_back(std::move(fc));
    }
    out = std::move(list);
    return true;
}
bool writeShc(const std::vector<FxContour>& list, std::vector<uint8_t>& out, std::string& err) {
    if (list.size() > SHC_MAX_CONTOURS) { err = "too many contours for an .shc file"; return false; }
    std::vector<uint8_t> o = {'8', 'B', 'F', 'S'};
    auto u8 = [&](uint8_t v) { o.push_back(v); };
    auto u16 = [&](uint16_t v) { o.push_back((uint8_t)(v >> 8)); o.push_back((uint8_t)v); };
    auto u32 = [&](uint32_t v) { u16((uint16_t)(v >> 16)); u16((uint16_t)v); };
    u16(1); u32((uint32_t)list.size());
    for (const FxContour& c0 : list) {
        const FxContour c = editable(c0);
        const size_t n = c.xy.size() / 2;
        if (n > SHC_MAX_POINTS) { err = "too many points in a contour"; return false; }
        u32(2);
        const std::vector<uint16_t> units = utf16(c.name, SHC_MAX_NAME_UNITS);
        u32((uint32_t)units.size() + 1);
        for (uint16_t u : units) u16(u);
        u16(0);
        u16((uint16_t)n);
        auto level = [](float v) { return std::isfinite(v) ? (uint16_t)std::clamp(std::round(v * 255.0f), 0.0f, 255.0f) : (uint16_t)0; };
        for (size_t i = 0; i < n; ++i) { u16(level(c.xy[i * 2 + 1])); u16(level(c.xy[i * 2])); }
        for (size_t i = 0; i < n; ++i) u8(i < c.corners.size() && c.corners[i] ? 0 : 1);
        u32(0); u32(255);
    }
    out = std::move(o);
    return true;
}

// ---------- the user library (contour_lib_cmds.rs)
bool isStandardName(const std::string& name) {
    for (int i = 0; i < fxContourPresetCount(); ++i) if (fxContourPreset(i).name == name) return true;
    return false;
}
FxContour editable(const FxContour& c) {
    FxContour e = c;
    if (e.linear()) { e.xy = {0, 0, 1, 1}; e.corners.clear(); }
    e.corners.resize(e.xy.size() / 2, 0);
    return e;
}
std::string uniqueName(const std::vector<FxContour>& lib, const std::string& base) {
    std::set<std::string> used;
    for (const FxContour& c : lib) used.insert(c.name);
    auto taken = [&](const std::string& n) { return isStandardName(n) || used.count(n) > 0; };
    if (!taken(base)) return base;
    for (int i = 2;; ++i) { const std::string n = base + " " + std::to_string(i); if (!taken(n)) return n; }
}
static std::string clip(const std::string& s) {
    std::string o; size_t chars = 0;
    for (size_t i = 0; i < s.size() && chars < MAX_NAME; ++chars) {
        const unsigned char c = (unsigned char)s[i];
        const size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        o += s.substr(i, n); i += n;
    }
    return o;
}
std::string add(std::vector<FxContour>& lib, FxContour c, const std::string& name) {
    if (lib.size() >= MAX_USER_CONTOURS) return "";
    std::string base = clip(name);
    const size_t a = base.find_first_not_of(" \t"), b = base.find_last_not_of(" \t");
    base = a == std::string::npos ? "Contour " + std::to_string(lib.size() + 1) : base.substr(a, b - a + 1);
    c = editable(c);
    c.name = uniqueName(lib, base);
    lib.push_back(c);
    return c.name;
}
static std::string enc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c <= ' ' || c == '%') { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
        else o += (char)c;
    }
    return o.empty() ? "%00" : o;
}
static std::string dec(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) { const char c = (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); if (c) o += c; i += 2; }
        else o += s[i];
    }
    return o;
}
std::string saveLibrary(const std::vector<FxContour>& lib) {
    std::string o = "chimera-contours 1\n";
    char b[48];
    for (const FxContour& c : lib) {
        o += enc(c.name);
        for (size_t i = 0; i + 1 < c.xy.size(); i += 2) {
            snprintf(b, sizeof b, " %g,%g,%d", c.xy[i], c.xy[i + 1], i / 2 < c.corners.size() && c.corners[i / 2] ? 1 : 0);
            o += b;
        }
        o += "\n";
    }
    return o;
}
std::vector<FxContour> loadLibrary(const std::string& text) {
    std::vector<FxContour> lib;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind("chimera-contours ", 0) != 0) return lib;
    while (std::getline(in, line) && lib.size() < MAX_USER_CONTOURS) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string name, pt; ls >> name;
        FxContour c; c.name = dec(name);
        bool ok = true;
        while (ls >> pt) {
            float x, y; int k;
            if (sscanf(pt.c_str(), "%f,%f,%d", &x, &y, &k) != 3 || !std::isfinite(x) || !std::isfinite(y)) { ok = false; break; }
            c.xy.push_back(std::clamp(x, 0.0f, 1.0f)); c.xy.push_back(std::clamp(y, 0.0f, 1.0f)); c.corners.push_back(k ? 1 : 0);
        }
        // entries are curves: fewer than 2 or more than 64 points aren't usable contours
        if (!ok || c.xy.size() < 4 || c.xy.size() > 128 || c.name.empty()) continue;
        add(lib, c, c.name);
    }
    return lib;
}

// ---------- Scale Effects (image_cmds.rs scale_effects_with, clamped)
void scaleEffects(std::vector<LayerEffect>& fx, float k) {
    auto pattern = [&](float& s) { const float v = s * k; if (!std::isnan(v)) s = std::clamp(v, 0.01f, 10.0f); };
    for (LayerEffect& e : fx) {
        switch (e.kind) {
        case FX_DROP_SHADOW: case FX_INNER_SHADOW: case FX_SATIN: e.distance *= k; e.size *= k; break;
        case FX_OUTER_GLOW: case FX_INNER_GLOW: case FX_STROKE: e.size *= k; break;
        case FX_BEVEL: e.size *= k; e.soften *= k; if (e.hasTexture) pattern(e.patternScale); break;
        case FX_PATTERN_OVERLAY: pattern(e.patternScale); break;
        default: break;
        }
        if (e.kind == FX_STROKE && e.paint == FXP_PATTERN) pattern(e.patternScale);
    }
}

}  // namespace Contours
