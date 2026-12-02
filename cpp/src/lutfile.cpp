// Chimera - 3D LUT files (see lutfile.h). Ported function by function from PhotoCraft (crates/cms/src/lutfile.rs and
// crates/compose/src/adjust/color.rs lut3d_sample, MIT OR Apache-2.0).
#include "lutfile.h"
#include "icc_lut.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <sstream>

bool LutFile::domainIsDefault() const {
    return domainMin[0] == 0 && domainMin[1] == 0 && domainMin[2] == 0 && domainMax[0] == 1 && domainMax[1] == 1 && domainMax[2] == 1;
}

static bool fail(std::string& err, const std::string& msg) { err = msg; return false; }

// a whole token as a number (Rust's str::parse: nothing left over)
static bool parseF(const std::string& s, double& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::strtod(s.c_str(), &end);
    return end && *end == 0 && end != s.c_str();
}
static std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> w;
    std::istringstream ss(line);
    std::string t;
    while (ss >> t) w.push_back(t);
    return w;
}
static std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    size_t a = 0;
    while (a <= text.size()) {
        size_t b = text.find('\n', a);
        if (b == std::string::npos) b = text.size();
        std::string l = text.substr(a, b - a);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(l);
        a = b + 1;
    }
    return out;
}
static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

static bool checkedLen(int size, size_t& entries, std::string& err) {
    if (size < 2 || size > LUT_MAX_SIZE) return fail(err, "unsupported LUT size " + std::to_string(size));
    entries = (size_t)size * size * size;
    return true;
}
static bool check(LutFile& l, std::string& err) {
    size_t entries;
    if (!checkedLen(l.size, entries, err)) return false;
    if (l.data.size() != entries * 3) return fail(err, "expected " + std::to_string(entries) + " entries, found " + std::to_string(l.data.size() / 3));
    for (float v : l.data) if (!std::isfinite(v)) return fail(err, "non-finite LUT value");
    return true;
}

static LutFile fromFn(const std::string& title, int size, const std::function<void(const float in[3], float out[3])>& f) {
    LutFile l;
    l.title = title; l.size = size;
    const float m = (float)(std::max(size, 2) - 1);
    l.data.reserve((size_t)size * size * size * 3);
    for (int b = 0; b < size; ++b)
        for (int g = 0; g < size; ++g)
            for (int r = 0; r < size; ++r) {
                const float in[3] = {r / m, g / m, b / m};
                float o[3];
                f(in, o);
                for (float v : o) l.data.push_back(std::clamp(v, 0.0f, 1.0f));
            }
    return l;
}
LutFile lutIdentity(int size) { return fromFn("Identity", size, [](const float c[3], float o[3]) { memcpy(o, c, 12); }); }

// UTF-16 with a byte-order mark (Photoshop loads such .look files), else UTF-8 as it is
static std::string decodeText(const std::string& b) {
    if (b.size() >= 2 && ((unsigned char)b[0] == 0xFF && (unsigned char)b[1] == 0xFE || (unsigned char)b[0] == 0xFE && (unsigned char)b[1] == 0xFF)) {
        const bool le = (unsigned char)b[0] == 0xFF;
        std::string out;
        for (size_t i = 2; i + 1 < b.size(); i += 2) {
            const unsigned u = le ? (unsigned char)b[i] | (unsigned char)b[i + 1] << 8 : (unsigned char)b[i] << 8 | (unsigned char)b[i + 1];
            out += u < 128 ? (char)u : '?';
        }
        return out;
    }
    return b;
}

bool parseLut(const std::string& fileName, const std::string& bytes, LutFile& out, std::string& err) {
    std::string lower = fileName;
    for (char& c : lower) c = (char)std::tolower((unsigned char)c);
    auto ends = [&](const char* e) { const size_t n = strlen(e); return lower.size() >= n && lower.compare(lower.size() - n, n, e) == 0; };
    if (ends(".icc") || ends(".icm") || IccLut::isIccBytes(bytes))
        return IccLut::loadIccAsLut(bytes, IccLut::LOOKUP_ANY, out, err);
    const std::string text = decodeText(bytes);
    if (ends(".3dl")) return parse3dl(text, out, err);
    const std::string t = trim(text);
    if (ends(".look") || (!t.empty() && t[0] == '<')) return parseLook(text, out, err);
    return parseCube(text, out, err);
}

// Adobe / Resolve .cube; 1D LUTs (LUT_1D_SIZE) are expanded to a 33^3 table
bool parseCube(const std::string& text, LutFile& out, std::string& err) {
    std::string title;
    long size3 = 0, size1 = 0;
    float dmin[3] = {0, 0, 0}, dmax[3] = {1, 1, 1};
    std::vector<float> rows;
    for (const std::string& rawLine : lines(text)) {
        // a '#' inside a quoted TITLE is part of the title, not a comment
        size_t s0 = 0;
        while (s0 < rawLine.size() && std::isspace((unsigned char)rawLine[s0])) ++s0;
        const std::string raw = rawLine.substr(s0);
        size_t skip = 0;
        if (raw.rfind("TITLE", 0) == 0) {
            const size_t q = raw.find('"');
            if (q != std::string::npos) { const size_t e = raw.find('"', q + 1); if (e != std::string::npos) skip = e + 1; }
        }
        const size_t hash = raw.find('#', skip);
        const std::string line = trim(hash == std::string::npos ? raw : raw.substr(0, hash));
        if (line.empty()) continue;
        const std::vector<std::string> w = words(line);
        const std::string& key = w[0];
        auto nums = [&](float dst[3]) {
            std::vector<double> v;
            for (size_t i = 1; i < w.size(); ++i) { double d; if (parseF(w[i], d)) v.push_back(d); }
            if (v.size() != 3) return fail(err, "bad line `" + line + "`");
            for (int k = 0; k < 3; ++k) dst[k] = (float)v[k];
            return true;
        };
        if (key == "TITLE") { title = trim(line.substr(5)); while (!title.empty() && title.front() == '"') title.erase(0, 1); while (!title.empty() && title.back() == '"') title.pop_back(); }
        else if (key == "LUT_3D_SIZE") { double d; if (w.size() < 2 || !parseF(w[1], d) || d < 0 || d != std::floor(d)) return fail(err, "bad LUT_3D_SIZE"); size3 = (long)d; }
        else if (key == "LUT_1D_SIZE") { double d; if (w.size() < 2 || !parseF(w[1], d) || d < 0 || d != std::floor(d)) return fail(err, "bad LUT_1D_SIZE"); size1 = (long)d; }
        else if (key == "DOMAIN_MIN") { if (!nums(dmin)) return false; }
        else if (key == "DOMAIN_MAX") { if (!nums(dmax)) return false; }
        else if (key == "LUT_3D_INPUT_RANGE" || key == "LUT_1D_INPUT_RANGE") {
            std::vector<double> v;
            for (size_t i = 1; i < w.size(); ++i) { double d; if (parseF(w[i], d)) v.push_back(d); }
            if (v.size() == 2) for (int k = 0; k < 3; ++k) { dmin[k] = (float)v[0]; dmax[k] = (float)v[1]; }
        } else if (std::isdigit((unsigned char)key[0]) || key[0] == '-' || key[0] == '+' || key[0] == '.') {
            double first;
            if (!parseF(key, first)) return fail(err, "bad number in `" + line + "`");
            std::vector<double> v = {first};
            for (size_t i = 1; i < w.size(); ++i) { double d; if (parseF(w[i], d)) v.push_back(d); }
            if (v.size() != 3) return fail(err, "bad data line `" + line + "`");
            for (double d : v) rows.push_back((float)d);
        }
        // unknown keywords (e.g. Resolve's LUT_IN_VIDEO_RANGE) are ignored, as the spec allows
    }
    bool domainOk = true;
    for (int k = 0; k < 3; ++k) domainOk &= dmin[k] < dmax[k] && std::isfinite(dmin[k]) && std::isfinite(dmax[k]);
    if ((size3 > 0 || size1 >= 2) && !domainOk) return fail(err, "DOMAIN_MIN must lie below DOMAIN_MAX");
    if (size3 > 0) {
        if (size3 > LUT_MAX_SIZE) return fail(err, "unsupported LUT size " + std::to_string(size3));
        LutFile l; l.title = title; l.size = (int)size3; l.data = std::move(rows);
        memcpy(l.domainMin, dmin, 12); memcpy(l.domainMax, dmax, 12);
        if (!check(l, err)) return false;
        out = std::move(l);
        return true;
    }
    if (size1 >= 2) {
        if (rows.size() != (size_t)size1 * 3) return fail(err, "no LUT_3D_SIZE in .cube file");
        // the 1D table is resampled onto a 0..1 cube, its input domain baked into the resample
        auto curve = [&](int ch, float v) {
            const float t = (v - dmin[ch]) / (dmax[ch] - dmin[ch]);
            const float x = (std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f) * (float)(size1 - 1);
            const long i = std::min((long)std::floor(x), size1 - 2);
            const float f = x - (float)i;
            return rows[i * 3 + ch] * (1 - f) + rows[(i + 1) * 3 + ch] * f;
        };
        LutFile l = fromFn(title, 33, [&](const float c[3], float o[3]) { for (int k = 0; k < 3; ++k) o[k] = curve(k, c[k]); });
        if (!check(l, err)) return false;
        out = std::move(l);
        return true;
    }
    return fail(err, "no LUT_3D_SIZE in .cube file");
}

void lutSample(const LutFile& l, const float rgb[3], float o[3]) {
    const int n = l.size;
    auto loc = [&](float v, int& i, float& f) {
        const float p = std::clamp(v, 0.0f, 1.0f) * (n - 1);
        i = std::min((int)p, std::max(n - 2, 0));
        f = p - (float)i;
    };
    int r0, g0, b0; float fr, fg, fb;
    loc(rgb[0], r0, fr); loc(rgb[1], g0, fg); loc(rgb[2], b0, fb);
    auto at = [&](int r, int g, int b, int k) { const size_t i = ((size_t)(b * n + g) * n + r) * 3 + k; return i < l.data.size() ? l.data[i] : 0.0f; };
    for (int k = 0; k < 3; ++k) {
        auto c = [&](int r, int g, int b) { return at(r, g, b, k); };
        const float x00 = c(r0, g0, b0) + (c(r0 + 1, g0, b0) - c(r0, g0, b0)) * fr;
        const float x10 = c(r0, g0 + 1, b0) + (c(r0 + 1, g0 + 1, b0) - c(r0, g0 + 1, b0)) * fr;
        const float x01 = c(r0, g0, b0 + 1) + (c(r0 + 1, g0, b0 + 1) - c(r0, g0, b0 + 1)) * fr;
        const float x11 = c(r0, g0 + 1, b0 + 1) + (c(r0 + 1, g0 + 1, b0 + 1) - c(r0, g0 + 1, b0 + 1)) * fr;
        const float y0 = x00 + (x10 - x00) * fg, y1 = x01 + (x11 - x01) * fg;
        o[k] = y0 + (y1 - y0) * fb;
    }
}

// the code range a .3dl node table without a declared output depth was written with
static double inferred3dlScale(double max, bool header) {
    if (max <= 1.0) return 1.0;
    static const double withHeader[4] = {1023, 4095, 16383, 65535}, without[3] = {4095, 16383, 65535};
    const double* d = header ? withHeader : without;
    const int n = header ? 4 : 3;
    for (int i = 0; i < n; ++i) if (max <= d[i]) return d[i];
    return max;
}

// bakes a .3dl shaper into the table: Photoshop applies the shaper row as a 1-D curve on each input channel ahead of
// the 3-D table. An even ramp changes nothing; the bake grid holds both the table's nodes and the shaper's knots.
static bool applyShaper(LutFile& lut, const std::vector<double>& shaper, std::string& err) {
    const size_t m = shaper.size();
    if (m < 2) return true;
    for (double v : shaper) if (!std::isfinite(v)) return fail(err, "the .3dl shaper holds a value that isn't finite");
    double mx = 0;
    for (double v : shaper) mx = std::max(mx, v);
    const double scale = inferred3dlScale(mx, true);
    const double code = scale > 1.0 ? 1.0 : 1.0 / 1023.0;
    bool even = true;
    for (size_t k = 0; k < m && even; ++k) even = std::fabs(shaper[k] - scale * (double)k / (double)(m - 1)) <= code;
    if (even) return true;
    std::vector<double> shaped(m);
    for (size_t k = 0; k < m; ++k) shaped[k] = shaper[k] / scale;
    auto curve = [&](double x) {
        const double p = std::clamp(x, 0.0, 1.0) * (double)(m - 1);
        const size_t i = std::min((size_t)std::floor(p), m - 2);
        const double f = p - (double)i;
        return (float)std::clamp(shaped[i] + (shaped[i + 1] - shaped[i]) * f, 0.0, 1.0);
    };
    auto gcd = [](size_t a, size_t b) { while (b) { const size_t t = a % b; a = b; b = t; } return a; };
    const size_t a = (size_t)lut.size - 1, k = m - 1;
    const size_t n = a / gcd(a, k) * k + 1;
    if (n > (size_t)LUT_MAX_SIZE)
        return fail(err, "the .3dl shaper's " + std::to_string(m) + " points can't be kept on a table of at most " + std::to_string(LUT_MAX_SIZE) + " nodes");
    const double step = (double)(n - 1);
    LutFile out = lut;
    out.size = (int)n;
    out.data.assign(n * n * n * 3, 0.0f);
    for (size_t b = 0; b < n; ++b)
        for (size_t g = 0; g < n; ++g)
            for (size_t r = 0; r < n; ++r) {
                const float in[3] = {curve(r / step), curve(g / step), curve(b / step)};
                lutSample(lut, in, &out.data[((b * n + g) * n + r) * 3]);
            }
    if (!check(out, err)) return false;
    lut = std::move(out);
    return true;
}

// Lustre .3dl: an optional 3DMESH magic and "Mesh <inBits> <outBits>" line, an optional shaper line, then integer RGB
// rows with blue varying fastest
bool parse3dl(const std::string& text, LutFile& out, std::string& err) {
    bool hasMesh = false;
    unsigned meshIn = 0, meshOut = 0;
    std::vector<std::array<double, 3>> rows;
    long firstLen = -1;
    bool header = false, hasShaper = false;
    std::vector<double> shaper;
    for (const std::string& raw : lines(text)) {
        const std::string line = trim(raw.substr(0, raw.find('#')));
        const std::vector<std::string> w = words(line);
        if (w.empty()) continue;
        const std::string& first = w[0];
        double dummy;
        std::string upper = first;
        for (char& c : upper) c = (char)std::toupper((unsigned char)c);
        if (upper == "3DMESH" || (std::isalpha((unsigned char)first[0]) && !parseF(first, dummy))) {
            header = true;
            if (upper == "MESH" && w.size() == 3) {
                double a, b;
                if (parseF(w[1], a) && parseF(w[2], b) && a == std::floor(a) && b == std::floor(b) && a >= 1 && a <= 7 && b >= 1 && b <= 16) {
                    hasMesh = true; meshIn = (unsigned)a; meshOut = (unsigned)b;
                }
            }
            continue;
        }
        std::vector<double> v;
        for (const std::string& t : w) { double d; if (!parseF(t, d)) return fail(err, "bad line `" + line + "`"); v.push_back(d); }
        if (firstLen < 0) firstLen = (long)v.size();
        if (v.size() == 3) rows.push_back({v[0], v[1], v[2]});
        else if (v.size() >= 2) {
            if (hasShaper || !rows.empty()) return fail(err, "a second shaper row `" + line + "`");
            shaper = v; hasShaper = true;
        }
    }
    size_t n = 0, start = 0, count = rows.size();
    double scale = 1;
    if (hasMesh) {
        n = ((size_t)1 << meshIn) + 1;
        const size_t expected = n * n * n;
        // one row more than the declared cube, the first with exactly n values: that row is the shaper
        if (!hasShaper && rows.size() == expected + 1 && firstLen == (long)n) {
            shaper.assign(rows[0].begin(), rows[0].end()); hasShaper = true; start = 1; count = expected;
        }
        if (count != expected) return fail(err, "expected " + std::to_string(expected) + " rows for the declared cube, found " + std::to_string(count));
        double mx = 0;
        for (size_t i = start; i < start + count; ++i) for (double v : rows[i]) mx = std::max(mx, v);
        const double declared = std::pow(2.0, (double)meshOut) - 1;
        scale = mx > declared ? inferred3dlScale(mx, header) : declared;
    } else {
        n = (size_t)std::llround(std::cbrt((double)rows.size()));
        if (n < 2 || n * n * n != rows.size()) return fail(err, std::to_string(rows.size()) + " rows is not a cube");
        double mx = 0;
        for (const auto& r : rows) for (double v : r) mx = std::max(mx, v);
        scale = inferred3dlScale(mx, header);
    }
    if (n > (size_t)LUT_MAX_SIZE) return fail(err, "unsupported LUT size " + std::to_string(n));
    LutFile lut;
    lut.size = (int)n;
    lut.data.assign(n * n * n * 3, 0.0f);
    for (size_t i = 0; i < count; ++i) {
        const size_t r = i / (n * n), g = (i / n) % n, b = i % n, at = ((b * n + g) * n + r) * 3;
        for (int k = 0; k < 3; ++k) lut.data[at + k] = (float)(rows[start + i][k] / scale);
    }
    if (!check(lut, err)) return false;
    if (hasShaper && !applyShaper(lut, shaper, err)) return false;
    out = std::move(lut);
    return true;
}

// SpeedGrade .look: <size> and a hex <data> string of little-endian float32 RGB (or RGBA) triplets, red fastest
bool parseLook(const std::string& raw, LutFile& out, std::string& err) {
    // comments may hold tag-like text, so they go first
    std::string text;
    size_t at = 0;
    for (;;) {
        const size_t i = raw.find("<!--", at);
        if (i == std::string::npos) { text += raw.substr(at); break; }
        text += raw.substr(at, i - at);
        const size_t e = raw.find("-->", i + 4);
        if (e == std::string::npos) break;
        at = e + 3;
    }
    auto tag = [&](const std::string& name, std::string& v) {
        const std::string open = "<" + name + ">", close = "</" + name + ">";
        const size_t s = text.find(open);
        if (s == std::string::npos) return false;
        const size_t e = text.find(close, s + open.size());
        if (e == std::string::npos) return false;
        v = trim(text.substr(s + open.size(), e - s - open.size()));
        while (!v.empty() && v.front() == '"') v.erase(0, 1);
        while (!v.empty() && v.back() == '"') v.pop_back();
        v = trim(v);
        return true;
    };
    std::string sizeText, hexText, title;
    double sz;
    if (!tag("size", sizeText) || !parseF(sizeText, sz) || sz != std::floor(sz)) return fail(err, "no <size> in .look");
    size_t entries;
    if (!checkedLen((int)sz, entries, err)) return false;
    if (!tag("data", hexText)) return fail(err, "no <data> in .look");
    std::string hex;
    for (char c : hexText) if (!std::isspace((unsigned char)c)) hex += c;
    for (char c : hex) if (!std::isxdigit((unsigned char)c)) return fail(err, "invalid hexadecimal <data> in .look");
    if (hex.size() % 8) return fail(err, "incomplete float in .look <data>");
    std::vector<float> floats;
    for (size_t i = 0; i < hex.size(); i += 8) {
        uint8_t b[4];
        for (int k = 0; k < 4; ++k) b[k] = (uint8_t)std::strtoul(hex.substr(i + k * 2, 2).c_str(), nullptr, 16);
        float f; memcpy(&f, b, 4);   // little-endian, as x86 is
        floats.push_back(f);
    }
    LutFile l;
    tag("title", title);
    l.title = title; l.size = (int)sz;
    if (floats.size() == entries * 4) { for (size_t i = 0; i < entries; ++i) for (int k = 0; k < 3; ++k) l.data.push_back(floats[i * 4 + k]); }
    else l.data = std::move(floats);
    if (!check(l, err)) return false;
    out = std::move(l);
    return true;
}

std::string writeCube(const LutFile& l) {
    std::string s;
    char b[96];
    if (!l.title.empty()) { std::string t = l.title; std::replace(t.begin(), t.end(), '"', '\''); s += "TITLE \"" + t + "\"\n"; }
    s += "LUT_3D_SIZE " + std::to_string(l.size) + "\n";
    if (!l.domainIsDefault()) {
        snprintf(b, sizeof b, "DOMAIN_MIN %g %g %g\nDOMAIN_MAX %g %g %g\n", l.domainMin[0], l.domainMin[1], l.domainMin[2], l.domainMax[0], l.domainMax[1], l.domainMax[2]);
        s += b;
    }
    for (size_t i = 0; i + 2 < l.data.size(); i += 3) { snprintf(b, sizeof b, "%.6f %.6f %.6f\n", l.data[i], l.data[i + 1], l.data[i + 2]); s += b; }
    return s;
}

// after PhotoCraft adjust/color.rs lut3d_sample: trilinear, or tetrahedral (the cube split into six tetrahedra)
void lut3dSample(const std::vector<float>& lut, int n, const float c[3], bool tetrahedral, float o[3]) {
    if (n < 2 || lut.size() < (size_t)n * n * n * 3) { memcpy(o, c, 12); return; }   // a short table leaves the colour alone
    const float m = (float)(n - 1);
    float pos[3], f[3]; int i0[3];
    for (int k = 0; k < 3; ++k) { pos[k] = std::clamp(c[k], 0.0f, 1.0f) * m; i0[k] = std::min((int)std::floor(pos[k]), n - 2); f[k] = pos[k] - (float)i0[k]; }
    auto at = [&](int dr, int dg, int db, float v[3]) {
        const size_t idx = ((size_t)((i0[2] + db) * n + i0[1] + dg) * n + i0[0] + dr) * 3;
        v[0] = lut[idx]; v[1] = lut[idx + 1]; v[2] = lut[idx + 2];
    };
    const float fr = f[0], fg = f[1], fb = f[2];
    if (tetrahedral) {
        float c000[3], c111[3], a[3], b[3];
        at(0, 0, 0, c000); at(1, 1, 1, c111);
        float w0, w1, w2, w3;
        if (fr > fg) {
            if (fg > fb) { at(1, 0, 0, a); at(1, 1, 0, b); w0 = 1 - fr; w1 = fr - fg; w2 = fg - fb; w3 = fb; }
            else if (fr > fb) { at(1, 0, 0, a); at(1, 0, 1, b); w0 = 1 - fr; w1 = fr - fb; w2 = fb - fg; w3 = fg; }
            else { at(0, 0, 1, a); at(1, 0, 1, b); w0 = 1 - fb; w1 = fb - fr; w2 = fr - fg; w3 = fg; }
        } else if (fb > fg) { at(0, 0, 1, a); at(0, 1, 1, b); w0 = 1 - fb; w1 = fb - fg; w2 = fg - fr; w3 = fr; }
        else if (fb > fr) { at(0, 1, 0, a); at(0, 1, 1, b); w0 = 1 - fg; w1 = fg - fb; w2 = fb - fr; w3 = fr; }
        else { at(0, 1, 0, a); at(1, 1, 0, b); w0 = 1 - fg; w1 = fg - fr; w2 = fr - fb; w3 = fb; }
        for (int k = 0; k < 3; ++k) o[k] = w0 * c000[k] + w1 * a[k] + w2 * b[k] + w3 * c111[k];
        return;
    }
    float v[8][3];
    for (int i = 0; i < 8; ++i) at(i & 1, (i >> 1) & 1, (i >> 2) & 1, v[i]);
    for (int k = 0; k < 3; ++k) {
        const float c00 = v[0][k] + (v[1][k] - v[0][k]) * fr, c10 = v[2][k] + (v[3][k] - v[2][k]) * fr;
        const float c01 = v[4][k] + (v[5][k] - v[4][k]) * fr, c11 = v[6][k] + (v[7][k] - v[6][k]) * fr;
        const float y0 = c00 + (c10 - c00) * fg, y1 = c01 + (c11 - c01) * fg;
        o[k] = y0 + (y1 - y0) * fb;
    }
}

// ---- the generated looks (PhotoCraft lutfile.rs BUILTIN, procedural, CC0)
static const char* BUILTIN[8][2] = {{"warm", "Warm Filter"}, {"cool", "Cool Filter"}, {"tealOrange", "Teal & Orange"},
                                    {"bleachBypass", "Bleach Bypass"}, {"fadedFilm", "Faded Film"}, {"dayForNight", "Day for Night"},
                                    {"monoContrast", "Mono High Contrast"}, {"crossProcess", "Cross Process"}};
int builtinLutCount() { return 8; }
const char* builtinLutId(int i) { return i >= 0 && i < 8 ? BUILTIN[i][0] : ""; }
const char* builtinLutLabel(int i) { return i >= 0 && i < 8 ? BUILTIN[i][1] : ""; }
static float luma(const float c[3]) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }
static float smooth(float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3 - 2 * x); }
bool builtinLut(const std::string& id, LutFile& out) {
    int idx = -1;
    for (int i = 0; i < 8; ++i) if (id == BUILTIN[i][0]) idx = i;
    if (idx < 0) return false;
    std::function<void(const float*, float*)> f;
    if (id == "warm") f = [](const float* c, float* o) { o[0] = c[0] * 0.92f + 0.08f; o[1] = c[1] * 0.97f + 0.02f; o[2] = c[2] * 0.85f; };
    else if (id == "cool") f = [](const float* c, float* o) { o[0] = c[0] * 0.86f; o[1] = c[1] * 0.97f + 0.01f; o[2] = c[2] * 0.9f + 0.1f; };
    else if (id == "tealOrange") f = [](const float* c, float* o) {
        // shadows toward teal, highlights toward orange, skin-ish midtones kept
        const float l = luma(c), t = smooth(l);
        const float teal[3] = {0, 0.5f, 0.55f}, orange[3] = {1, 0.62f, 0.3f};
        for (int k = 0; k < 3; ++k) { const float tint = teal[k] * (1 - t) + orange[k] * t; o[k] = c[k] * 0.75f + std::min(tint * l * 1.1f, 1.0f) * 0.25f + (smooth(c[k]) - c[k]) * 0.3f; }
    };
    else if (id == "bleachBypass") f = [](const float* c, float* o) { const float l = luma(c), s = smooth(l); for (int k = 0; k < 3; ++k) o[k] = (c[k] * 0.45f + l * 0.55f) * 0.5f + s * 0.5f; };
    else if (id == "fadedFilm") f = [](const float* c, float* o) { const float l = luma(c), tint[3] = {1, 0.96f, 0.88f}; for (int k = 0; k < 3; ++k) o[k] = (0.08f + (c[k] * 0.8f + l * 0.2f) * 0.84f) * tint[k] + 0.02f; };
    else if (id == "dayForNight") f = [](const float* c, float* o) { const float l = luma(c); o[0] = l * 0.35f; o[1] = l * 0.45f + c[1] * 0.05f; o[2] = l * 0.65f + c[2] * 0.15f; };
    else if (id == "monoContrast") f = [](const float* c, float* o) { o[0] = o[1] = o[2] = smooth(smooth(luma(c))); };
    else f = [](const float* c, float* o) { o[0] = smooth(c[0]) * 1.05f; o[1] = c[1] * 1.1f - 0.03f; o[2] = c[2] * 0.7f + 0.15f; };
    out = fromFn(BUILTIN[idx][1], 33, f);
    return true;
}
