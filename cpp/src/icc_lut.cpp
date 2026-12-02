// Chimera - ICC Abstract & DeviceLink profile loader for Color Lookup.
// Ported function by function from PhotoCraft
// (crates/cms/src/profile.rs, curve.rs, clut.rs, pipeline.rs, math.rs, builtin.rs).
#include "icc_lut.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace IccLut {

namespace {

static constexpr double D50[3] = {0.9642, 1.0, 0.8249};
static constexpr double LAB_EPS = 216.0 / 24389.0;
static constexpr double LAB_KAPPA = 24389.0 / 27.0;
static constexpr float XYZ_SCALE = 65535.0f / 32768.0f;
static constexpr float V2_L = 100.0f * 65535.0f / 65280.0f;
static constexpr float V2_AB = 255.0f * 65535.0f / 65280.0f;

// PhotoCraft profile.rs safety budgets (#4976)
static constexpr size_t MAX_CURVE_SAMPLES = 16u << 20;
static constexpr size_t MAX_CLUT_VALUES = 16u * 1024u * 1024u;
static constexpr size_t MAX_PROFILE_CLUT_VALUES = 32u << 20;

using Mat3 = std::array<std::array<double, 3>, 3>;

static Mat3 matMul(const Mat3& a, const Mat3& b) {
    Mat3 o{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            o[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
    return o;
}

static std::array<double, 3> matApply(const Mat3& m, const std::array<double, 3>& v) {
    return {
        m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2],
        m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2],
        m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2]
    };
}

static bool matInvert(const Mat3& m, Mat3& out) {
    const double d =
        m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
        m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
        m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (!std::isfinite(d) || std::fabs(d) < 1e-12) return false;
    const double inv = 1.0 / d;
    out[0] = {(m[1][1] * m[2][2] - m[1][2] * m[2][1]) * inv, (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * inv, (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * inv};
    out[1] = {(m[1][2] * m[2][0] - m[1][0] * m[2][2]) * inv, (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * inv, (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * inv};
    out[2] = {(m[1][0] * m[2][1] - m[1][1] * m[2][0]) * inv, (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * inv, (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * inv};
    return true;
}

static double s15f16Round(double v) { return std::round(v * 65536.0) / 65536.0; }

// after PhotoCraft (crates/cms/src/math.rs & builtin.rs colorants)
static void buildSrgbD50Matrices(Mat3& fwd, Mat3& inv) {
    static bool ready = false;
    static Mat3 sFwd{}, sInv{};
    if (!ready) {
        auto xyToXyz = [](double x, double y) -> std::array<double, 3> { return {x / y, 1.0, (1.0 - x - y) / y}; };
        const std::array<double, 3> d65 = xyToXyz(0.3127, 0.3290);
        const std::array<double, 3> xr = xyToXyz(0.64, 0.33);
        const std::array<double, 3> xg = xyToXyz(0.30, 0.60);
        const std::array<double, 3> xb = xyToXyz(0.15, 0.06);
        const Mat3 prim = {{
            {xr[0], xg[0], xb[0]},
            {xr[1], xg[1], xb[1]},
            {xr[2], xg[2], xb[2]}
        }};
        Mat3 primInv{};
        matInvert(prim, primInv);
        const auto s = matApply(primInv, d65);
        Mat3 m65{};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                m65[i][j] = prim[i][j] * s[j];
        // Bradford adaptation D65 -> D50 (Lam 1985)
        const Mat3 brad = {{
            { 0.8951,  0.2664, -0.1614},
            {-0.7502,  1.7135,  0.0367},
            { 0.0389, -0.0685,  1.0296}
        }};
        Mat3 bradInv{};
        matInvert(brad, bradInv);
        const auto cs = matApply(brad, d65);
        const auto cd = matApply(brad, {D50[0], D50[1], D50[2]});
        const Mat3 scale = {{
            {cd[0] / cs[0], 0.0, 0.0},
            {0.0, cd[1] / cs[1], 0.0},
            {0.0, 0.0, cd[2] / cs[2]}
        }};
        const Mat3 adapt = matMul(bradInv, matMul(scale, brad));
        const Mat3 m50 = matMul(adapt, m65);
        const std::array<double, 3> d50q = {s15f16Round(D50[0]), s15f16Round(D50[1]), s15f16Round(D50[2])};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) sFwd[i][j] = s15f16Round(m50[i][j]);
            const double err = d50q[i] - (sFwd[i][0] + sFwd[i][1] + sFwd[i][2]);
            int k = 0;
            for (int j = 1; j < 3; ++j) if (std::fabs(sFwd[i][j]) > std::fabs(sFwd[i][k])) k = j;
            sFwd[i][k] = s15f16Round(sFwd[i][k] + err);
        }
        matInvert(sFwd, sInv);
        ready = true;
    }
    fwd = sFwd;
    inv = sInv;
}

static Curve makeSrgbTrc() {
    Curve c;
    c.kind = Curve::PARAMETRIC;
    c.paraType = 3;
    c.params = {2.4, 1.0 / 1.055, 0.055 / 1.055, 1.0 / 12.92, 0.04045, 0.0, 0.0};
    return c;
}

static double pw(double base, double g) { return base <= 0.0 ? 0.0 : std::pow(base, g); }

static double evalPara(uint16_t type, const std::array<double, 7>& p, double x) {
    const double g = p[0], a = p[1], b = p[2], c = p[3], d = p[4], e = p[5], f = p[6];
    switch (type) {
    case 0: return x < 0.0 ? -std::pow(-x, g) : std::pow(x, g);
    case 1: return (a != 0.0 && x >= -b / a) ? pw(a * x + b, g) : 0.0;
    case 2: return (a != 0.0 && x >= -b / a) ? pw(a * x + b, g) + c : c;
    case 3:
        if (x < 0.0 && b == 0.0 && d == 0.0) return -evalPara(type, p, -x);
        return x >= d ? pw(a * x + b, g) : c * x;
    default:
        return x >= d ? pw(a * x + b, g) + e : c * x + f;
    }
}

static bool evalParaInverse(uint16_t type, const std::array<double, 7>& p, double y, double& out) {
    const double g = p[0], a = p[1], b = p[2], c = p[3], d = p[4], e = p[5], f = p[6];
    if (std::fabs(g) < 1e-12) return false;
    auto root = [&](double v) { return v <= 0.0 ? 0.0 : std::pow(v, 1.0 / g); };
    switch (type) {
    case 0: out = y < 0.0 ? -std::pow(-y, 1.0 / g) : std::pow(y, 1.0 / g); return true;
    case 1:
        if (a == 0.0) return false;
        out = y <= 0.0 ? (-b / a) : (root(y) - b) / a; return true;
    case 2:
        if (a == 0.0) return false;
        out = y <= c ? (-b / a) : (root(y - c) - b) / a; return true;
    case 3: {
        if (a == 0.0) return false;
        if (y < 0.0 && b == 0.0 && d == 0.0) { double r = 0; if (!evalParaInverse(type, p, -y, r)) return false; out = -r; return true; }
        const double yd = pw(a * d + b, g);
        if (y >= yd) out = (root(y) - b) / a;
        else out = c != 0.0 ? y / c : 0.0;
        return true;
    }
    default: {
        if (a == 0.0) return false;
        const double yd = pw(a * d + b, g) + e;
        if (y >= yd) out = (root(y - e) - b) / a;
        else out = c != 0.0 ? (y - f) / c : 0.0;
        return true;
    }
    }
}

static float evalTable(const std::vector<float>& t, float x) {
    if (t.empty()) return x;
    if (t.size() == 1) return t[0];
    const float u = std::clamp(x, 0.0f, 1.0f) * (float)(t.size() - 1);
    const size_t i = std::min((size_t)u, t.size() - 2);
    const float f = u - (float)i;
    return t[i] + (t[i + 1] - t[i]) * f;
}

static float evalTableInverse(const std::vector<float>& t, float y) {
    if (t.size() < 2) return y;
    const bool inc = t.back() >= t.front();
    if (inc) {
        if (y <= t.front()) return 0.0f;
        if (y >= t.back()) return 1.0f;
        size_t lo = 0, hi = t.size() - 1;
        while (lo + 1 < hi) {
            const size_t mid = (lo + hi) / 2;
            if (t[mid] <= y) lo = mid; else hi = mid;
        }
        const float span = t[hi] - t[lo];
        const float frac = span > 1e-9f ? (y - t[lo]) / span : 0.0f;
        return ((float)lo + frac) / (float)(t.size() - 1);
    } else {
        if (y >= t.front()) return 0.0f;
        if (y <= t.back()) return 1.0f;
        size_t lo = 0, hi = t.size() - 1;
        while (lo + 1 < hi) {
            const size_t mid = (lo + hi) / 2;
            if (t[mid] >= y) lo = mid; else hi = mid;
        }
        const float span = t[lo] - t[hi];
        const float frac = span > 1e-9f ? (t[lo] - y) / span : 0.0f;
        return ((float)lo + frac) / (float)(t.size() - 1);
    }
}

// Bounds-checked big-endian reader with overflow-safe extent (#4976)
struct Reader {
    const uint8_t* b = nullptr;
    size_t len = 0;

    bool slice(size_t off, size_t n, const uint8_t*& out) const {
        if (off > len || n > len - off) return false;
        out = b + off;
        return true;
    }
    bool u8(size_t off, uint8_t& v) const {
        if (off >= len) return false;
        v = b[off];
        return true;
    }
    bool u16(size_t off, uint16_t& v) const {
        const uint8_t* p = nullptr;
        if (!slice(off, 2, p)) return false;
        v = (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
        return true;
    }
    bool u32(size_t off, uint32_t& v) const {
        const uint8_t* p = nullptr;
        if (!slice(off, 4, p)) return false;
        v = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
        return true;
    }
    bool s15f16(size_t off, double& v) const {
        uint32_t raw = 0;
        if (!u32(off, raw)) return false;
        v = (double)(int32_t)raw / 65536.0;
        return true;
    }
    bool xyz(size_t off, std::array<double, 3>& out) const {
        const uint8_t* p = nullptr;
        if (!slice(off, 12, p)) return false;
        Reader r{p, 12};
        return r.s15f16(0, out[0]) && r.s15f16(4, out[1]) && r.s15f16(8, out[2]);
    }
};

static bool safeExtent(size_t base, size_t n, size_t sz, size_t& out) {
    if (sz > 0 && n > std::numeric_limits<size_t>::max() / sz) return false;
    const size_t prod = n * sz;
    if (base > std::numeric_limits<size_t>::max() - prod) return false;
    out = base + prod;
    return true;
}

static uint32_t fourcc(const char s[4]) {
    return ((uint32_t)(uint8_t)s[0] << 24) | ((uint32_t)(uint8_t)s[1] << 16) |
           ((uint32_t)(uint8_t)s[2] << 8) | (uint32_t)(uint8_t)s[3];
}

static ProfileClass classFromSig(uint32_t s) {
    if (s == fourcc("scnr")) return CLASS_INPUT;
    if (s == fourcc("mntr")) return CLASS_DISPLAY;
    if (s == fourcc("prtr")) return CLASS_OUTPUT;
    if (s == fourcc("link")) return CLASS_DEVICE_LINK;
    if (s == fourcc("spac")) return CLASS_COLOR_SPACE;
    if (s == fourcc("abst")) return CLASS_ABSTRACT;
    if (s == fourcc("nmcl")) return CLASS_NAMED_COLOR;
    return CLASS_UNKNOWN;
}

static ColorSpace csFromSig(uint32_t s) {
    if (s == fourcc("XYZ ")) return CS_XYZ;
    if (s == fourcc("Lab ")) return CS_LAB;
    if (s == fourcc("RGB ")) return CS_RGB;
    if (s == fourcc("GRAY")) return CS_GRAY;
    if (s == fourcc("CMYK")) return CS_CMYK;
    return CS_OTHER;
}

static size_t csChannels(ColorSpace cs) {
    switch (cs) {
    case CS_GRAY: return 1;
    case CS_CMYK: return 4;
    case CS_XYZ: case CS_LAB: case CS_RGB: return 3;
    default: return 0;
    }
}

struct ParseBudget {
    size_t curveLeft = MAX_CURVE_SAMPLES;
    size_t clutLeft = MAX_PROFILE_CLUT_VALUES;

    bool chargeCurve(size_t n, std::string& err) {
        if (n > curveLeft) { err = "the profile's curves hold too many samples"; return false; }
        curveLeft -= n;
        return true;
    }
    bool chargeClut(size_t n, std::string& err) {
        if (n > clutLeft) { err = "the profile's lookup tables hold too many values"; return false; }
        clutLeft -= n;
        return true;
    }
};

static size_t paraCount(uint16_t kind) {
    switch (kind) { case 0: return 1; case 1: return 3; case 2: return 4; case 3: return 5; default: return 7; }
}

// after PhotoCraft (crates/cms/src/profile.rs parse_curve)
static bool parseCurve(const uint8_t* d, size_t dlen, ParseBudget& budget, Curve& out, size_t& byteLen, std::string& err) {
    Reader r{d, dlen};
    uint32_t ty = 0;
    if (!r.u32(0, ty)) { err = "truncated ICC curve"; return false; }
    if (ty == fourcc("curv")) {
        uint32_t n = 0;
        if (!r.u32(8, n)) { err = "truncated curv tag"; return false; }
        if (n > (1u << 20)) { err = "curve too long"; return false; }
        byteLen = 12 + (size_t)n * 2;
        if (n == 0) {
            out = Curve{}; out.kind = Curve::IDENTITY;
            return true;
        }
        if (n == 1) {
            uint16_t g8 = 0;
            if (!r.u16(12, g8)) { err = "truncated gamma curve"; return false; }
            out = Curve{}; out.kind = Curve::GAMMA; out.gamma = (double)g8 / 256.0;
            return true;
        }
        const uint8_t* p = nullptr;
        if (!r.slice(12, (size_t)n * 2, p)) { err = "truncated curve table"; return false; }
        if (!budget.chargeCurve(n, err)) return false;
        out = Curve{}; out.kind = Curve::TABLE; out.table.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const uint16_t v = (uint16_t)(((uint16_t)p[i * 2] << 8) | p[i * 2 + 1]);
            out.table[i] = (float)v / 65535.0f;
        }
        return true;
    }
    if (ty == fourcc("para")) {
        uint16_t kind = 0;
        if (!r.u16(8, kind)) { err = "truncated para tag"; return false; }
        if (kind > 4) { err = "unsupported parametric curve type " + std::to_string(kind); return false; }
        const size_t n = paraCount(kind);
        out = Curve{};
        out.params = {};
        for (size_t i = 0; i < n; ++i) {
            if (!r.s15f16(12 + i * 4, out.params[i])) { err = "truncated para params"; return false; }
        }
        byteLen = 12 + n * 4;
        if (kind == 0) { out.kind = Curve::GAMMA; out.gamma = out.params[0]; }
        else { out.kind = Curve::PARAMETRIC; out.paraType = kind; }
        return true;
    }
    err = "unsupported ICC curve tag type";
    return false;
}

static bool parseCurvesAt(const uint8_t* d, size_t dlen, size_t off, size_t count, ParseBudget& budget, std::vector<Curve>& out, std::string& err) {
    out.clear();
    out.reserve(count);
    size_t o = off;
    for (size_t i = 0; i < count; ++i) {
        if (o >= dlen) { err = "truncated curve group"; return false; }
        Curve c; size_t len = 0;
        if (!parseCurve(d + o, dlen - o, budget, c, len, err)) return false;
        out.push_back(std::move(c));
        const size_t padded = (len + 3u) & ~size_t(3);
        if (padded > dlen - o) { o = dlen; } else o += padded;
    }
    return true;
}

static Clut makeClut(const std::vector<size_t>& grid, size_t outputs, std::vector<float> data) {
    Clut c;
    c.inputs = grid.size();
    c.outputs = outputs;
    c.grid = grid;
    c.strides.resize(c.inputs, 0);
    size_t s = outputs;
    for (int i = (int)c.inputs - 1; i >= 0; --i) {
        c.strides[i] = s;
        s *= std::max<size_t>(1, grid[i]);
    }
    c.data = std::move(data);
    return c;
}

// after PhotoCraft (crates/cms/src/profile.rs lut_ab_matrix)
static bool parseAbMatrix(const Reader& r, size_t off, Stage& out, std::string& err) {
    const uint8_t* p = nullptr;
    if (!r.slice(off, 48, p)) { err = "truncated mAB matrix"; return false; }
    Reader e{p, 48};
    out = Stage{};
    out.kind = Stage::MATRIX;
    out.rows = 3; out.cols = 3;
    out.m.resize(9, 0.0);
    out.offset.resize(3, 0.0);
    for (int k = 0; k < 9; ++k) if (!e.s15f16(k * 4, out.m[k])) { err = "truncated matrix entry"; return false; }
    for (int k = 0; k < 3; ++k) if (!e.s15f16(36 + k * 4, out.offset[k])) { err = "truncated matrix offset"; return false; }
    return true;
}

// after PhotoCraft (crates/cms/src/profile.rs lut_ab_clut)
static bool parseAbClut(const Reader& r, size_t off, size_t cin, size_t cout, ParseBudget& budget, Stage& out, std::string& err) {
    const uint8_t* hp = nullptr;
    if (!r.slice(off, 20, hp)) { err = "truncated mAB CLUT header"; return false; }
    Reader head{hp, 20};
    std::vector<size_t> grid;
    grid.reserve(cin);
    uint64_t nodes = 1;
    for (size_t k = 0; k < cin; ++k) {
        uint8_t g = 0;
        if (!head.u8(k, g) || g < 1) { err = "zero CLUT grid points"; return false; }
        grid.push_back(g);
        if (nodes > MAX_CLUT_VALUES / g) { err = "CLUT too large"; return false; }
        nodes *= g;
    }
    uint8_t prec = 0;
    if (!head.u8(16, prec)) { err = "truncated CLUT precision"; return false; }
    if (nodes > MAX_CLUT_VALUES / std::max<size_t>(1, cout)) { err = "CLUT too large"; return false; }
    const size_t total = (size_t)(nodes * cout);
    if (!budget.chargeClut(total, err)) return false;
    size_t sampleOff = 0;
    if (!safeExtent(off, 20, 1, sampleOff)) { err = "CLUT offset overflow"; return false; }
    std::vector<float> data(total);
    if (prec == 1) {
        const uint8_t* sp = nullptr;
        if (!r.slice(sampleOff, total, sp)) { err = "truncated 8-bit CLUT"; return false; }
        for (size_t i = 0; i < total; ++i) data[i] = sp[i] / 255.0f;
    } else if (prec == 2) {
        const uint8_t* sp = nullptr;
        if (!r.slice(sampleOff, total * 2, sp)) { err = "truncated 16-bit CLUT"; return false; }
        for (size_t i = 0; i < total; ++i)
            data[i] = (float)(((uint16_t)sp[i * 2] << 8) | sp[i * 2 + 1]) / 65535.0f;
    } else {
        err = "unsupported CLUT precision " + std::to_string(prec);
        return false;
    }
    out = Stage{};
    out.kind = Stage::CLUT;
    out.clut = makeClut(grid, cout, std::move(data));
    return true;
}

// after PhotoCraft (crates/cms/src/profile.rs parse_lut)
static bool parseProfileLut(const uint8_t* d, size_t dlen, bool a2b, ParseBudget& budget, ProfileLut& out, std::string& err) {
    Reader r{d, dlen};
    uint32_t ty = 0;
    if (!r.u32(0, ty)) { err = "truncated LUT tag"; return false; }
    if (ty == fourcc("mft1") || ty == fourcc("mft2")) {
        const bool wide = (ty == fourcc("mft2"));
        uint8_t i8 = 0, o8 = 0, g8 = 0;
        if (!r.u8(8, i8) || !r.u8(9, o8) || !r.u8(10, g8)) { err = "truncated mft header"; return false; }
        const size_t nin = i8, nout = o8, g = g8;
        if (nin < 1 || nin > 15 || nout < 1 || nout > 15 || g == 0) { err = "bad lut dimensions"; return false; }
        Mat3 m{};
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                if (!r.s15f16(12 + (a * 3 + b) * 4, m[a][b])) { err = "truncated mft matrix"; return false; }
        size_t nIn = 256, nOut = 256, off = 48;
        if (wide) {
            uint16_t a = 0, b = 0;
            if (!r.u16(48, a) || !r.u16(50, b)) { err = "truncated mft2 table lengths"; return false; }
            nIn = a; nOut = b; off = 52;
            if (nIn < 2 || nIn > 4096 || nOut < 2 || nOut > 4096) { err = "bad lut16 table size"; return false; }
        }
        const size_t bps = wide ? 2 : 1;
        auto readTables = [&](size_t count, size_t tlen, std::vector<Curve>& curves) -> bool {
            curves.clear(); curves.reserve(count);
            for (size_t c = 0; c < count; ++c) {
                const uint8_t* sp = nullptr;
                if (!r.slice(off, tlen * bps, sp)) { err = "truncated mft curve table"; return false; }
                if (!budget.chargeCurve(tlen, err)) return false;
                Curve cv; cv.kind = Curve::TABLE; cv.table.resize(tlen);
                if (wide) {
                    for (size_t k = 0; k < tlen; ++k) cv.table[k] = (float)(((uint16_t)sp[k * 2] << 8) | sp[k * 2 + 1]) / 65535.0f;
                } else {
                    for (size_t k = 0; k < tlen; ++k) cv.table[k] = sp[k] / 255.0f;
                }
                off += tlen * bps;
                curves.push_back(std::move(cv));
            }
            return true;
        };
        std::vector<Curve> inCurves, outCurves;
        if (!readTables(nin, nIn, inCurves)) return false;
        uint64_t nodes = 1;
        for (size_t k = 0; k < nin; ++k) {
            if (nodes > MAX_CLUT_VALUES / g) { err = "CLUT too large"; return false; }
            nodes *= g;
        }
        if (nodes > MAX_CLUT_VALUES / nout) { err = "CLUT too large"; return false; }
        const size_t total = (size_t)(nodes * nout);
        if (!budget.chargeClut(total, err)) return false;
        const uint8_t* sp = nullptr;
        if (!r.slice(off, total * bps, sp)) { err = "truncated mft CLUT data"; return false; }
        std::vector<float> data(total);
        if (wide) {
            for (size_t k = 0; k < total; ++k) data[k] = (float)(((uint16_t)sp[k * 2] << 8) | sp[k * 2 + 1]) / 65535.0f;
        } else {
            for (size_t k = 0; k < total; ++k) data[k] = sp[k] / 255.0f;
        }
        off += total * bps;
        if (!readTables(nout, nOut, outCurves)) return false;
        out = ProfileLut{};
        out.encoding = wide ? LUT_MFT2 : LUT_MFT1;
        out.inputs = nin; out.outputs = nout;
        bool ident = true;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                if (std::fabs(m[a][b] - (a == b ? 1.0 : 0.0)) > 1e-6) ident = false;
        if (!a2b && nin == 3 && !ident) {
            Stage ms; ms.kind = Stage::MATRIX; ms.rows = 3; ms.cols = 3;
            ms.m = {m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]};
            ms.offset = {0, 0, 0};
            out.stages.push_back(std::move(ms));
        }
        { Stage st; st.kind = Stage::CURVES; st.curves = std::move(inCurves); out.stages.push_back(std::move(st)); }
        { Stage st; st.kind = Stage::CLUT; st.clut = makeClut(std::vector<size_t>(nin, g), nout, std::move(data)); out.stages.push_back(std::move(st)); }
        { Stage st; st.kind = Stage::CURVES; st.curves = std::move(outCurves); out.stages.push_back(std::move(st)); }
        return true;
    }
    if (ty == fourcc("mAB ") || ty == fourcc("mBA ")) {
        uint8_t i8 = 0, o8 = 0;
        if (!r.u8(8, i8) || !r.u8(9, o8)) { err = "truncated mAB header"; return false; }
        const size_t nin = i8, nout = o8;
        if (nin < 1 || nin > 15 || nout < 1 || nout > 15) { err = "bad lutAB dimensions"; return false; }
        uint32_t ob = 0, om = 0, omc = 0, oc = 0, oa = 0;
        if (!r.u32(12, ob) || !r.u32(16, om) || !r.u32(20, omc) || !r.u32(24, oc) || !r.u32(28, oa)) {
            err = "truncated mAB offsets"; return false;
        }
        out = ProfileLut{};
        out.encoding = LUT_MAB;
        out.inputs = nin; out.outputs = nout;
        if (ty == fourcc("mAB ")) {
            // A curves -> CLUT -> M curves -> matrix -> B curves
            if (oc != 0) {
                if (oa == 0) { err = "lutAtoB with CLUT but no A curves"; return false; }
                Stage ac; ac.kind = Stage::CURVES;
                if (!parseCurvesAt(d, dlen, oa, nin, budget, ac.curves, err)) return false;
                out.stages.push_back(std::move(ac));
                Stage cl;
                if (!parseAbClut(r, oc, nin, nout, budget, cl, err)) return false;
                out.stages.push_back(std::move(cl));
            } else if (nin != nout) {
                err = "lutAtoB without CLUT changes channel count"; return false;
            }
            if (om != 0) {
                if (omc != 0) {
                    Stage mc; mc.kind = Stage::CURVES;
                    if (!parseCurvesAt(d, dlen, omc, nout, budget, mc.curves, err)) return false;
                    out.stages.push_back(std::move(mc));
                }
                Stage ms;
                if (!parseAbMatrix(r, om, ms, err)) return false;
                out.stages.push_back(std::move(ms));
            }
            if (ob == 0) { err = "lutAtoB without B curves"; return false; }
            Stage bc; bc.kind = Stage::CURVES;
            if (!parseCurvesAt(d, dlen, ob, nout, budget, bc.curves, err)) return false;
            out.stages.push_back(std::move(bc));
        } else {
            // B curves -> matrix -> M curves -> CLUT -> A curves
            if (ob == 0) { err = "lutBtoA without B curves"; return false; }
            Stage bc; bc.kind = Stage::CURVES;
            if (!parseCurvesAt(d, dlen, ob, nin, budget, bc.curves, err)) return false;
            out.stages.push_back(std::move(bc));
            if (om != 0) {
                Stage ms;
                if (!parseAbMatrix(r, om, ms, err)) return false;
                out.stages.push_back(std::move(ms));
                if (omc != 0) {
                    Stage mc; mc.kind = Stage::CURVES;
                    if (!parseCurvesAt(d, dlen, omc, nin, budget, mc.curves, err)) return false;
                    out.stages.push_back(std::move(mc));
                }
            }
            if (oc != 0) {
                if (oa == 0) { err = "lutBtoA with CLUT but no A curves"; return false; }
                Stage cl;
                if (!parseAbClut(r, oc, nin, nout, budget, cl, err)) return false;
                out.stages.push_back(std::move(cl));
                Stage ac; ac.kind = Stage::CURVES;
                if (!parseCurvesAt(d, dlen, oa, nout, budget, ac.curves, err)) return false;
                out.stages.push_back(std::move(ac));
            } else if (nin != nout) {
                err = "lutBtoA without CLUT changes channel count"; return false;
            }
        }
        return true;
    }
    err = "unsupported ICC LUT tag type";
    return false;
}

// after PhotoCraft (crates/cms/src/profile.rs parse_text)
static std::string parseTextTag(const uint8_t* d, size_t dlen) {
    Reader r{d, dlen};
    uint32_t ty = 0;
    if (!r.u32(0, ty)) return "";
    auto cleanAscii = [](const uint8_t* p, size_t n) {
        size_t len = 0;
        while (len < n && p[len] != 0) ++len;
        std::string s((const char*)p, len);
        while (!s.empty() && (unsigned char)s.back() <= 32) s.pop_back();
        size_t a = 0; while (a < s.size() && (unsigned char)s[a] <= 32) ++a;
        return s.substr(a);
    };
    if (ty == fourcc("desc")) {
        uint32_t n = 0;
        if (!r.u32(8, n)) return "";
        const uint8_t* p = nullptr;
        if (!r.slice(12, n, p)) return "";
        return cleanAscii(p, n);
    }
    if (ty == fourcc("text")) {
        if (dlen <= 8) return "";
        return cleanAscii(d + 8, dlen - 8);
    }
    if (ty == fourcc("mluc")) {
        uint32_t count = 0, recSz = 0;
        if (!r.u32(8, count) || !r.u32(12, recSz)) return "";
        bool have = false;
        size_t bestOff = 0, bestLen = 0;
        const size_t lim = std::min<size_t>(count, 256);
        for (size_t k = 0; k < lim; ++k) {
            size_t ro = 0;
            if (!safeExtent(16, k, recSz, ro)) break;
            const uint8_t* rp = nullptr;
            if (!r.slice(ro, 12, rp)) break;
            Reader rr{rp, 12};
            uint16_t lang = 0; uint32_t slen = 0, soff = 0;
            if (!rr.u16(0, lang) || !rr.u32(4, slen) || !rr.u32(8, soff)) break;
            const bool isEn = (lang == (uint16_t)(((uint16_t)'e' << 8) | 'n'));
            if (!have || isEn) {
                have = true; bestOff = soff; bestLen = slen;
                if (isEn) break;
            }
        }
        if (!have) return "";
        const uint8_t* sp = nullptr;
        if (!r.slice(bestOff, bestLen, sp)) return "";
        std::string out;
        for (size_t i = 0; i + 1 < bestLen; i += 2) {
            const uint16_t ch = (uint16_t)(((uint16_t)sp[i] << 8) | sp[i + 1]);
            if (ch == 0) break;
            if (ch < 0x80) out.push_back((char)ch);
            else if (ch < 0x800) {
                out.push_back((char)(0xC0 | (ch >> 6)));
                out.push_back((char)(0x80 | (ch & 0x3F)));
            } else {
                out.push_back((char)(0xE0 | (ch >> 12)));
                out.push_back((char)(0x80 | ((ch >> 6) & 0x3F)));
                out.push_back((char)(0x80 | (ch & 0x3F)));
            }
        }
        while (!out.empty() && (unsigned char)out.back() <= 32) out.pop_back();
        return out;
    }
    return "";
}

static Stage decodePcsStage(ColorSpace pcs, LutEncoding enc) {
    Stage s;
    if (pcs == CS_XYZ) s.kind = Stage::DECODE_XYZ;
    else s.kind = (enc == LUT_MFT2) ? Stage::DECODE_LAB_V2 : Stage::DECODE_LAB_V4;
    return s;
}

static Stage encodePcsStage(ColorSpace pcs, LutEncoding enc) {
    Stage s;
    if (pcs == CS_XYZ) s.kind = Stage::ENCODE_XYZ;
    else s.kind = (enc == LUT_MFT2) ? Stage::ENCODE_LAB_V2 : Stage::ENCODE_LAB_V4;
    return s;
}

static void runStages(const std::vector<Stage>& stages, const float in[3], float out[3]) {
    float v[16] = {};
    v[0] = in[0]; v[1] = in[1]; v[2] = in[2];
    size_t n = 3;
    for (const Stage& s : stages) {
        switch (s.kind) {
        case Stage::CURVES:
            for (size_t i = 0; i < std::min(n, s.curves.size()); ++i) v[i] = s.curves[i].eval(v[i]);
            break;
        case Stage::INV_CURVES:
            for (size_t i = 0; i < std::min(n, s.curves.size()); ++i) v[i] = s.curves[i].evalInverse(v[i]);
            break;
        case Stage::MATRIX: {
            float tmp[16] = {};
            for (size_t r = 0; r < s.rows && r < 16; ++r) {
                double acc = r < s.offset.size() ? s.offset[r] : 0.0;
                for (size_t c = 0; c < s.cols && c < 16; ++c) acc += s.m[r * s.cols + c] * (double)v[c];
                tmp[r] = (float)acc;
            }
            n = s.rows;
            for (size_t r = 0; r < n; ++r) v[r] = tmp[r];
            break;
        }
        case Stage::CLUT: {
            float tmp[16] = {};
            s.clut.eval(v, tmp);
            n = s.clut.outputs;
            for (size_t i = 0; i < n && i < 16; ++i) v[i] = tmp[i];
            break;
        }
        case Stage::LAB_TO_XYZ: {
            const auto xyz = labToXyzD50({v[0], v[1], v[2]});
            v[0] = (float)xyz[0]; v[1] = (float)xyz[1]; v[2] = (float)xyz[2];
            n = 3;
            break;
        }
        case Stage::XYZ_TO_LAB: {
            const auto lab = xyzToLabD50({std::max(0.0, (double)v[0]), std::max(0.0, (double)v[1]), std::max(0.0, (double)v[2])});
            v[0] = (float)lab[0]; v[1] = (float)lab[1]; v[2] = (float)lab[2];
            n = 3;
            break;
        }
        case Stage::DECODE_LAB_V4:
            v[0] *= 100.0f; v[1] = v[1] * 255.0f - 128.0f; v[2] = v[2] * 255.0f - 128.0f; n = 3;
            break;
        case Stage::ENCODE_LAB_V4:
            v[0] = std::clamp(v[0] / 100.0f, 0.0f, 1.0f);
            v[1] = std::clamp((v[1] + 128.0f) / 255.0f, 0.0f, 1.0f);
            v[2] = std::clamp((v[2] + 128.0f) / 255.0f, 0.0f, 1.0f);
            n = 3;
            break;
        case Stage::DECODE_LAB_V2:
            v[0] *= V2_L; v[1] = v[1] * V2_AB - 128.0f; v[2] = v[2] * V2_AB - 128.0f; n = 3;
            break;
        case Stage::ENCODE_LAB_V2:
            v[0] = std::clamp(v[0] / V2_L, 0.0f, 1.0f);
            v[1] = std::clamp((v[1] + 128.0f) / V2_AB, 0.0f, 1.0f);
            v[2] = std::clamp((v[2] + 128.0f) / V2_AB, 0.0f, 1.0f);
            n = 3;
            break;
        case Stage::DECODE_XYZ:
            for (int i = 0; i < 3; ++i) v[i] *= XYZ_SCALE;
            n = 3;
            break;
        case Stage::ENCODE_XYZ:
            for (int i = 0; i < 3; ++i) v[i] = std::clamp(v[i] / XYZ_SCALE, 0.0f, 1.0f);
            n = 3;
            break;
        case Stage::CLAMP01:
            for (size_t i = 0; i < n; ++i) v[i] = std::clamp(v[i], 0.0f, 1.0f);
            break;
        }
    }
    out[0] = std::clamp(v[0], 0.0f, 1.0f);
    out[1] = std::clamp(v[1], 0.0f, 1.0f);
    out[2] = std::clamp(v[2], 0.0f, 1.0f);
}

// Big-endian writers for synthetic ICC profile builders
static void putU8(std::string& o, uint8_t v) { o.push_back((char)v); }
static void putU16(std::string& o, uint16_t v) { putU8(o, (uint8_t)(v >> 8)); putU8(o, (uint8_t)(v & 0xFF)); }
static void putU32(std::string& o, uint32_t v) {
    putU8(o, (uint8_t)(v >> 24)); putU8(o, (uint8_t)((v >> 16) & 0xFF));
    putU8(o, (uint8_t)((v >> 8) & 0xFF)); putU8(o, (uint8_t)(v & 0xFF));
}
static void putS15F16(std::string& o, double v) { putU32(o, (uint32_t)(int32_t)std::llround(v * 65536.0)); }
static void putFour(std::string& o, const char s[4]) { o.append(s, 4); }
static void pad4(std::string& o) { while (o.size() & 3) o.push_back('\0'); }

static std::string makeDescTag(const std::string& text) {
    std::string t;
    putFour(t, "desc"); putU32(t, 0);
    putU32(t, (uint32_t)text.size() + 1);
    t.append(text); t.push_back('\0');
    putU32(t, 0); putU32(t, 0); putU16(t, 0); putU8(t, 0);
    t.append(67, '\0');
    pad4(t);
    return t;
}

static std::string assembleIcc(uint8_t verMajor, const char cls[4], const char cs[4], const char pcs[4],
                               const std::vector<std::pair<std::string, std::string>>& tags) {
    std::string hdr(128, '\0');
    hdr[8] = (char)verMajor;
    memcpy(&hdr[12], cls, 4);
    memcpy(&hdr[16], cs, 4);
    memcpy(&hdr[20], pcs, 4);
    memcpy(&hdr[36], "acsp", 4);
    // D50 illuminant at bytes 68..80
    std::string d50b;
    putS15F16(d50b, D50[0]); putS15F16(d50b, D50[1]); putS15F16(d50b, D50[2]);
    memcpy(&hdr[68], d50b.data(), 12);

    std::string out = hdr;
    putU32(out, (uint32_t)tags.size());
    size_t dataOff = 132 + tags.size() * 12;
    for (const auto& kv : tags) {
        putFour(out, kv.first.c_str());
        putU32(out, (uint32_t)dataOff);
        putU32(out, (uint32_t)kv.second.size());
        dataOff += (kv.second.size() + 3u) & ~size_t(3);
    }
    for (const auto& kv : tags) {
        out.append(kv.second);
        pad4(out);
    }
    const uint32_t total = (uint32_t)out.size();
    out[0] = (char)(total >> 24); out[1] = (char)((total >> 16) & 0xFF);
    out[2] = (char)((total >> 8) & 0xFF); out[3] = (char)(total & 0xFF);
    return out;
}

} // namespace

// ---- Curve evaluation (after PhotoCraft crates/cms/src/curve.rs) ----

double Curve::eval64(double x) const {
    switch (kind) {
    case IDENTITY: return x;
    case GAMMA: return x < 0.0 ? -std::pow(-x, gamma) : std::pow(x, gamma);
    case PARAMETRIC: return evalPara(paraType, params, x);
    case TABLE: return evalTable(table, (float)x);
    }
    return x;
}

float Curve::eval(float x) const {
    if (kind == IDENTITY) return x;
    if (kind == TABLE) return evalTable(table, x);
    return (float)eval64((double)x);
}

double Curve::evalInverse64(double y) const {
    switch (kind) {
    case IDENTITY: return y;
    case GAMMA:
        if (std::fabs(gamma) < 1e-12) return y;
        return y < 0.0 ? -std::pow(-y, 1.0 / gamma) : std::pow(y, 1.0 / gamma);
    case PARAMETRIC: {
        double r = 0;
        if (evalParaInverse(paraType, params, y, r)) return r;
        // Numeric bisection fallback (after curve.rs numeric_inverse)
        const double f0 = evalPara(paraType, params, 0.0), f1 = evalPara(paraType, params, 1.0);
        const bool inc = f1 >= f0;
        double lo = 0.0, hi = 1.0;
        for (int it = 0; it < 60; ++it) {
            const double mid = 0.5 * (lo + hi);
            if ((evalPara(paraType, params, mid) < y) == inc) lo = mid; else hi = mid;
        }
        return 0.5 * (lo + hi);
    }
    case TABLE: return evalTableInverse(table, (float)y);
    }
    return y;
}

float Curve::evalInverse(float y) const {
    if (kind == IDENTITY) return y;
    if (kind == TABLE) return evalTableInverse(table, y);
    return (float)evalInverse64((double)y);
}

// ---- CLUT evaluation: tetrahedral 3D (after PhotoCraft crates/cms/src/clut.rs) ----

void Clut::eval(const float* in, float* out) const {
    if (inputs == 0 || outputs == 0 || data.empty()) return;
    auto locate = [&](size_t d, float v, size_t& base, float& frac, size_t& stride) {
        const size_t n = grid[d];
        if (n < 2) { base = 0; frac = 0.0f; stride = 0; return; }
        const float p = std::clamp(v, 0.0f, 1.0f) * (float)(n - 1);
        const size_t idx = std::min((size_t)p, n - 2);
        base = idx * strides[d];
        frac = p - (float)idx;
        stride = strides[d];
    };
    if (inputs == 3) {
        size_t b0, b1, b2, s0, s1, s2;
        float r0, r1, r2;
        locate(0, in[0], b0, r0, s0);
        locate(1, in[1], b1, r1, s1);
        locate(2, in[2], b2, r2, s2);
        const size_t base = b0 + b1 + b2;
        // Sakamoto 1980 / Kasson 1995 tetrahedral interpolation (after clut.rs tetra)
        float w0, w1, w2, w3;
        size_t o1, o2;
        if (r0 >= r1) {
            if (r1 >= r2) {
                w0 = 1 - r0; w1 = r0 - r1; w2 = r1 - r2; w3 = r2;
                o1 = s0; o2 = s0 + s1;
            } else if (r0 >= r2) {
                w0 = 1 - r0; w1 = r0 - r2; w2 = r2 - r1; w3 = r1;
                o1 = s0; o2 = s0 + s2;
            } else {
                w0 = 1 - r2; w1 = r2 - r0; w2 = r0 - r1; w3 = r1;
                o1 = s2; o2 = s0 + s2;
            }
        } else {
            if (r2 >= r1) {
                w0 = 1 - r2; w1 = r2 - r1; w2 = r1 - r0; w3 = r0;
                o1 = s2; o2 = s1 + s2;
            } else if (r2 >= r0) {
                w0 = 1 - r1; w1 = r1 - r2; w2 = r2 - r0; w3 = r0;
                o1 = s1; o2 = s1 + s2;
            } else {
                w0 = 1 - r1; w1 = r1 - r0; w2 = r0 - r2; w3 = r2;
                o1 = s1; o2 = s0 + s1;
            }
        }
        const size_t o3 = s0 + s1 + s2;
        for (size_t k = 0; k < outputs; ++k) {
            out[k] = data[base + k] * w0 + data[base + o1 + k] * w1 +
                     data[base + o2 + k] * w2 + data[base + o3 + k] * w3;
        }
        return;
    }
    if (inputs == 1) {
        size_t b0, s0; float r0;
        locate(0, in[0], b0, r0, s0);
        for (size_t k = 0; k < outputs; ++k)
            out[k] = data[b0 + k] + (data[b0 + s0 + k] - data[b0 + k]) * r0;
        return;
    }
    // Multilinear fallback for other input counts
    size_t bases[16] = {}, st[16] = {};
    float fr[16] = {};
    const size_t dims = std::min<size_t>(inputs, 16);
    for (size_t d = 0; d < dims; ++d) locate(d, in[d], bases[d], fr[d], st[d]);
    for (size_t k = 0; k < outputs; ++k) out[k] = 0.0f;
    const size_t corners = size_t(1) << dims;
    for (size_t mask = 0; mask < corners; ++mask) {
        float w = 1.0f;
        size_t off = 0;
        for (size_t d = 0; d < dims; ++d) {
            if (mask & (size_t(1) << d)) { w *= fr[d]; off += bases[d] + st[d]; }
            else { w *= (1.0f - fr[d]); off += bases[d]; }
        }
        for (size_t k = 0; k < outputs; ++k) out[k] += data[off + k] * w;
    }
}

// ---- Colour math (after PhotoCraft crates/cms/src/math.rs) ----

std::array<double, 3> xyzToLabD50(const std::array<double, 3>& xyz) {
    auto f = [](double t) { return t > LAB_EPS ? std::cbrt(t) : (LAB_KAPPA * t + 16.0) / 116.0; };
    const double fx = f(xyz[0] / D50[0]);
    const double fy = f(xyz[1] / D50[1]);
    const double fz = f(xyz[2] / D50[2]);
    return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

std::array<double, 3> labToXyzD50(const std::array<double, 3>& lab) {
    auto finv = [](double f) { const double f3 = f * f * f; return f3 > LAB_EPS ? f3 : (116.0 * f - 16.0) / LAB_KAPPA; };
    const double fy = (lab[0] + 16.0) / 116.0;
    const double fx = fy + lab[1] / 500.0;
    const double fz = fy - lab[2] / 200.0;
    return {finv(fx) * D50[0], finv(fy) * D50[1], finv(fz) * D50[2]};
}

void srgbToXyzD50(const float srgb[3], float xyz[3]) {
    Mat3 fwd{}, inv{};
    buildSrgbD50Matrices(fwd, inv);
    static const Curve trc = makeSrgbTrc();
    const std::array<double, 3> lin = {trc.eval64(srgb[0]), trc.eval64(srgb[1]), trc.eval64(srgb[2])};
    const auto r = matApply(fwd, lin);
    xyz[0] = (float)r[0]; xyz[1] = (float)r[1]; xyz[2] = (float)r[2];
}

void xyzD50ToSrgb(const float xyz[3], float srgb[3]) {
    Mat3 fwd{}, inv{};
    buildSrgbD50Matrices(fwd, inv);
    static const Curve trc = makeSrgbTrc();
    const auto lin = matApply(inv, {xyz[0], xyz[1], xyz[2]});
    for (int i = 0; i < 3; ++i)
        srgb[i] = (float)std::clamp(trc.evalInverse64(std::clamp(lin[i], 0.0, 1.0)), 0.0, 1.0);
}

// ---- ICC parsing & baking to Color Lookup LutFile ----

bool isIccBytes(const uint8_t* bytes, size_t len) {
    return bytes && len >= 132 && memcmp(bytes + 36, "acsp", 4) == 0;
}

bool isIccBytes(const std::string& bytes) {
    return isIccBytes((const uint8_t*)bytes.data(), bytes.size());
}

// after PhotoCraft (crates/cms/src/profile.rs parse_profile)
bool parseProfile(const uint8_t* bytes, size_t len, Profile& out, std::string& err) {
    if (!bytes || len < 132) { err = "truncated ICC profile"; return false; }
    if (memcmp(bytes + 36, "acsp", 4) != 0) { err = "bad ICC profile signature (expected acsp)"; return false; }
    Reader raw{bytes, len};
    uint32_t declared = 0;
    if (!raw.u32(0, declared)) { err = "truncated ICC header"; return false; }
    const size_t end = (declared >= 132 && declared <= len) ? (size_t)declared : len;
    Reader r{bytes, end};

    Profile p;
    uint32_t clsSig = 0, csSig = 0, pcsSig = 0, intentRaw = 0, tagCount = 0;
    if (!r.u8(8, p.versionMajor) || !r.u8(9, p.versionMinor) ||
        !r.u32(12, clsSig) || !r.u32(16, csSig) || !r.u32(20, pcsSig) ||
        !r.u32(64, intentRaw) || !r.u32(128, tagCount)) {
        err = "truncated ICC header"; return false;
    }
    if (tagCount > 1024) { err = "too many ICC tags (" + std::to_string(tagCount) + ")"; return false; }
    p.cls = classFromSig(clsSig);
    p.colorSpace = csFromSig(csSig);
    p.pcsSpace = csFromSig(pcsSig);
    p.renderingIntent = (int)(intentRaw & 0xFFFF);

    struct TagEntry { uint32_t sig; size_t off; size_t sz; };
    std::vector<TagEntry> tags;
    tags.reserve(tagCount);
    for (uint32_t i = 0; i < tagCount; ++i) {
        const size_t o = 132 + (size_t)i * 12;
        uint32_t s = 0, off = 0, sz = 0;
        if (!r.u32(o, s) || !r.u32(o + 4, off) || !r.u32(o + 8, sz)) { err = "truncated ICC tag table"; return false; }
        tags.push_back({s, off, sz});
    }
    auto findTag = [&](const char name[4], const uint8_t*& ptr, size_t& sz) -> int {
        const uint32_t want = fourcc(name);
        for (const auto& t : tags) {
            if (t.sig == want) {
                if (!r.slice(t.off, t.sz, ptr)) return -1;
                sz = t.sz;
                return 1;
            }
        }
        return 0;
    };

    ParseBudget budget;
    auto parseXyzTag = [&](const char name[4], std::array<double, 3>& dst, bool& present) -> bool {
        const uint8_t* ptr = nullptr; size_t sz = 0;
        const int f = findTag(name, ptr, sz);
        if (f < 0) { err = "truncated XYZ tag"; return false; }
        if (f == 0) { present = false; return true; }
        if (sz < 20 || memcmp(ptr, "XYZ ", 4) != 0) { err = "bad XYZ tag"; return false; }
        Reader tr{ptr, sz};
        if (!tr.xyz(8, dst)) { err = "truncated XYZ data"; return false; }
        present = true;
        return true;
    };

    bool hasWtpt = false;
    if (!parseXyzTag("wtpt", p.whitePoint, hasWtpt)) return false;
    if (!hasWtpt) p.whitePoint = {D50[0], D50[1], D50[2]};

    std::array<double, 3> rX{}, gX{}, bX{};
    bool hr = false, hg = false, hb = false;
    if (!parseXyzTag("rXYZ", rX, hr) || !parseXyzTag("gXYZ", gX, hg) || !parseXyzTag("bXYZ", bX, hb)) return false;
    if (hr && hg && hb) {
        p.hasMatrix = true;
        p.matrix = {{
            {rX[0], gX[0], bX[0]},
            {rX[1], gX[1], bX[1]},
            {rX[2], gX[2], bX[2]}
        }};
    }

    auto parseCurveTag = [&](const char name[4], Curve& cv, bool& present) -> bool {
        const uint8_t* ptr = nullptr; size_t sz = 0;
        const int f = findTag(name, ptr, sz);
        if (f < 0) { err = "truncated TRC tag"; return false; }
        if (f == 0) { present = false; return true; }
        size_t bl = 0;
        if (!parseCurve(ptr, sz, budget, cv, bl, err)) return false;
        present = true;
        return true;
    };
    bool tr = false, tg = false, tb = false;
    if (!parseCurveTag("rTRC", p.trc[0], tr) || !parseCurveTag("gTRC", p.trc[1], tg) || !parseCurveTag("bTRC", p.trc[2], tb)) return false;
    p.hasTrc = (tr && tg && tb);

    static const char* kA2B[3] = {"A2B0", "A2B1", "A2B2"};
    static const char* kB2A[3] = {"B2A0", "B2A1", "B2A2"};
    for (int k = 0; k < 3; ++k) {
        const uint8_t* ptr = nullptr; size_t sz = 0;
        int f = findTag(kA2B[k], ptr, sz);
        if (f < 0) { err = "truncated A2B tag"; return false; }
        if (f > 0) {
            if (!parseProfileLut(ptr, sz, true, budget, p.a2b[k], err)) return false;
            p.hasA2B[k] = true;
        }
        f = findTag(kB2A[k], ptr, sz);
        if (f < 0) { err = "truncated B2A tag"; return false; }
        if (f > 0) {
            if (!parseProfileLut(ptr, sz, false, budget, p.b2a[k], err)) return false;
            p.hasB2A[k] = true;
        }
    }

    {
        const uint8_t* ptr = nullptr; size_t sz = 0;
        if (findTag("desc", ptr, sz) > 0) p.description = parseTextTag(ptr, sz);
    }

    // Validate channel counts against header (after PhotoCraft profile.rs lines 572-586)
    const size_t dev = csChannels(p.colorSpace);
    const size_t conn = (p.cls == CLASS_DEVICE_LINK) ? csChannels(p.pcsSpace) : 3;
    for (int k = 0; k < 3; ++k) {
        if (p.hasA2B[k]) {
            if ((dev != 0 && p.a2b[k].inputs != dev) || (conn != 0 && p.a2b[k].outputs != conn)) {
                err = "AToB tag channel count does not match profile header";
                return false;
            }
        }
        if (p.hasB2A[k]) {
            if ((conn != 0 && p.b2a[k].inputs != conn) || (dev != 0 && p.b2a[k].outputs != dev)) {
                err = "BToA tag channel count does not match profile header";
                return false;
            }
        }
    }
    out = std::move(p);
    return true;
}

bool parseProfile(const std::string& bytes, Profile& out, std::string& err) {
    return parseProfile((const uint8_t*)bytes.data(), bytes.size(), out, err);
}

// Bakes an ICC Abstract ('abst'), DeviceLink ('link'), or RGB profile into a 3D LutFile (33^3, red-fastest).
// after PhotoCraft (crates/cms/src/profile.rs & transform.rs)
bool profileToLutFile(const Profile& p, LookupMode mode, LutFile& out, std::string& err, int gridSize) {
    gridSize = std::clamp(gridSize, 2, LUT_MAX_SIZE);
    const bool isLabToLabLink = (p.cls == CLASS_DEVICE_LINK && p.colorSpace == CS_LAB && p.pcsSpace == CS_LAB);

    if (mode == LOOKUP_ABSTRACT) {
        if (p.cls != CLASS_ABSTRACT && !isLabToLabLink) {
            err = "selected ICC profile is not an Abstract profile";
            return false;
        }
    } else if (mode == LOOKUP_DEVICE_LINK) {
        if (p.cls != CLASS_DEVICE_LINK) {
            err = "selected ICC profile is not a DeviceLink profile";
            return false;
        }
    }

    std::vector<Stage> stages;
    Mat3 srgbFwd{}, srgbInv{};
    buildSrgbD50Matrices(srgbFwd, srgbInv);
    const Curve srgbTrc = makeSrgbTrc();

    auto appendSrgbToXyz = [&]() {
        Stage c; c.kind = Stage::CURVES; c.curves = {srgbTrc, srgbTrc, srgbTrc};
        stages.push_back(std::move(c));
        Stage m; m.kind = Stage::MATRIX; m.rows = 3; m.cols = 3;
        m.m = {srgbFwd[0][0], srgbFwd[0][1], srgbFwd[0][2], srgbFwd[1][0], srgbFwd[1][1], srgbFwd[1][2], srgbFwd[2][0], srgbFwd[2][1], srgbFwd[2][2]};
        m.offset = {0, 0, 0};
        stages.push_back(std::move(m));
    };
    auto appendXyzToSrgb = [&]() {
        Stage m; m.kind = Stage::MATRIX; m.rows = 3; m.cols = 3;
        m.m = {srgbInv[0][0], srgbInv[0][1], srgbInv[0][2], srgbInv[1][0], srgbInv[1][1], srgbInv[1][2], srgbInv[2][0], srgbInv[2][1], srgbInv[2][2]};
        m.offset = {0, 0, 0};
        stages.push_back(std::move(m));
        Stage cl; cl.kind = Stage::CLAMP01; stages.push_back(std::move(cl));
        Stage ic; ic.kind = Stage::INV_CURVES; ic.curves = {srgbTrc, srgbTrc, srgbTrc};
        stages.push_back(std::move(ic));
    };

    if (p.cls == CLASS_ABSTRACT || isLabToLabLink) {
        const ProfileLut* lut = p.hasA2B[0] ? &p.a2b[0] : (p.hasA2B[1] ? &p.a2b[1] : (p.hasA2B[2] ? &p.a2b[2] : nullptr));
        if (!lut || lut->inputs != 3 || lut->outputs != 3) {
            err = "Abstract profile has no 3->3 A2B0 table";
            return false;
        }
        if (p.colorSpace != CS_LAB && p.colorSpace != CS_XYZ) {
            err = "Abstract profile must operate in Lab or XYZ PCS";
            return false;
        }
        const ColorSpace outPcs = (p.pcsSpace == CS_LAB || p.pcsSpace == CS_XYZ) ? p.pcsSpace : p.colorSpace;
        appendSrgbToXyz();
        if (p.colorSpace == CS_LAB) {
            Stage st; st.kind = Stage::XYZ_TO_LAB; stages.push_back(std::move(st));
        }
        stages.push_back(encodePcsStage(p.colorSpace, lut->encoding));
        stages.insert(stages.end(), lut->stages.begin(), lut->stages.end());
        stages.push_back(decodePcsStage(outPcs, lut->encoding));
        if (outPcs == CS_LAB) {
            Stage st; st.kind = Stage::LAB_TO_XYZ; stages.push_back(std::move(st));
        }
        appendXyzToSrgb();
    } else if (p.cls == CLASS_DEVICE_LINK) {
        const ProfileLut* lut = p.hasA2B[0] ? &p.a2b[0] : (p.hasA2B[1] ? &p.a2b[1] : (p.hasA2B[2] ? &p.a2b[2] : nullptr));
        if (!lut) {
            err = "DeviceLink profile has no A2B0 lookup table";
            return false;
        }
        if (p.colorSpace != CS_RGB || p.pcsSpace != CS_RGB || lut->inputs != 3 || lut->outputs != 3) {
            err = "DeviceLink profile must map 3-channel RGB->RGB (or Lab->Lab)";
            return false;
        }
        stages.insert(stages.end(), lut->stages.begin(), lut->stages.end());
    } else if (p.colorSpace == CS_RGB) {
        // Display / ColorSpace / Input / Output RGB profile: map sRGB -> PCS -> profile RGB (or profile -> sRGB if A2B-only)
        if (p.hasB2A[1] || p.hasB2A[0]) {
            const ProfileLut& lut = p.hasB2A[1] ? p.b2a[1] : p.b2a[0];
            appendSrgbToXyz();
            if (p.pcsSpace == CS_LAB) { Stage st; st.kind = Stage::XYZ_TO_LAB; stages.push_back(std::move(st)); }
            stages.push_back(encodePcsStage(p.pcsSpace, lut.encoding));
            stages.insert(stages.end(), lut.stages.begin(), lut.stages.end());
        } else if (p.hasMatrix && p.hasTrc) {
            Mat3 invP{};
            if (!matInvert(p.matrix, invP)) { err = "singular ICC colorant matrix"; return false; }
            appendSrgbToXyz();
            Stage m; m.kind = Stage::MATRIX; m.rows = 3; m.cols = 3;
            m.m = {invP[0][0], invP[0][1], invP[0][2], invP[1][0], invP[1][1], invP[1][2], invP[2][0], invP[2][1], invP[2][2]};
            m.offset = {0, 0, 0};
            stages.push_back(std::move(m));
            Stage cl; cl.kind = Stage::CLAMP01; stages.push_back(std::move(cl));
            Stage ic; ic.kind = Stage::INV_CURVES; ic.curves = {p.trc[0], p.trc[1], p.trc[2]};
            stages.push_back(std::move(ic));
        } else if (p.hasA2B[1] || p.hasA2B[0]) {
            const ProfileLut& lut = p.hasA2B[1] ? p.a2b[1] : p.a2b[0];
            stages.insert(stages.end(), lut.stages.begin(), lut.stages.end());
            stages.push_back(decodePcsStage(p.pcsSpace, lut.encoding));
            if (p.pcsSpace == CS_LAB) { Stage st; st.kind = Stage::LAB_TO_XYZ; stages.push_back(std::move(st)); }
            appendXyzToSrgb();
        } else {
            err = "RGB profile has neither LUT nor matrix/TRC tags";
            return false;
        }
    } else {
        err = "unsupported ICC profile class or color space for Color Lookup";
        return false;
    }

    LutFile lut;
    lut.title = p.description.empty() ? "ICC Profile" : p.description;
    lut.size = gridSize;
    lut.data.resize((size_t)gridSize * gridSize * gridSize * 3);
    const float invN = 1.0f / (float)(gridSize - 1);
    for (int b = 0; b < gridSize; ++b) {
        for (int g = 0; g < gridSize; ++g) {
            for (int r = 0; r < gridSize; ++r) {
                const float inRgb[3] = {r * invN, g * invN, b * invN};
                float outRgb[3];
                runStages(stages, inRgb, outRgb);
                float* dst = &lut.data[((size_t)(b * gridSize + g) * gridSize + r) * 3];
                dst[0] = outRgb[0]; dst[1] = outRgb[1]; dst[2] = outRgb[2];
            }
        }
    }
    out = std::move(lut);
    return true;
}

bool loadIccAsLut(const std::string& bytes, LookupMode mode, LutFile& out, std::string& err, int gridSize) {
    Profile p;
    if (!parseProfile(bytes, p, err)) return false;
    return profileToLutFile(p, mode, out, err, gridSize);
}

// ---- Synthetic ICC profile builders (v2 mft1/mft2 and v4 mAB) ----

std::string buildAbstractLabIcc(const std::string& desc, int grid, bool use16Bit,
                                double lScale, double lShift, double aShift, double bShift) {
    grid = std::clamp(grid, 2, 33);
    std::string lut;
    putFour(lut, use16Bit ? "mft2" : "mft1");
    putU32(lut, 0);
    putU8(lut, 3); putU8(lut, 3); putU8(lut, (uint8_t)grid); putU8(lut, 0);
    // Identity 3x3 matrix
    for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) putS15F16(lut, a == b ? 1.0 : 0.0);
    if (use16Bit) {
        putU16(lut, 2); putU16(lut, 2);
        // 3 identity 2-entry input curves
        for (int c = 0; c < 3; ++c) { putU16(lut, 0); putU16(lut, 65535); }
    } else {
        for (int c = 0; c < 3; ++c) for (int i = 0; i < 256; ++i) putU8(lut, (uint8_t)i);
    }
    // CLUT: channel 0 (L) slowest, channel 2 (b) fastest
    for (int i0 = 0; i0 < grid; ++i0) {
        const double u0 = (double)i0 / (grid - 1);
        const double L = use16Bit ? (u0 * V2_L) : (u0 * 100.0);
        const double outL = std::clamp(L * lScale + lShift, 0.0, 100.0);
        const double eL = use16Bit ? std::clamp(outL / V2_L, 0.0, 1.0) : std::clamp(outL / 100.0, 0.0, 1.0);
        for (int i1 = 0; i1 < grid; ++i1) {
            const double u1 = (double)i1 / (grid - 1);
            const double a = use16Bit ? (u1 * V2_AB - 128.0) : (u1 * 255.0 - 128.0);
            const double outA = std::clamp(a + aShift, -128.0, 127.0);
            const double eA = use16Bit ? std::clamp((outA + 128.0) / V2_AB, 0.0, 1.0) : std::clamp((outA + 128.0) / 255.0, 0.0, 1.0);
            for (int i2 = 0; i2 < grid; ++i2) {
                const double u2 = (double)i2 / (grid - 1);
                const double b = use16Bit ? (u2 * V2_AB - 128.0) : (u2 * 255.0 - 128.0);
                const double outB = std::clamp(b + bShift, -128.0, 127.0);
                const double eB = use16Bit ? std::clamp((outB + 128.0) / V2_AB, 0.0, 1.0) : std::clamp((outB + 128.0) / 255.0, 0.0, 1.0);
                if (use16Bit) {
                    putU16(lut, (uint16_t)std::lround(eL * 65535.0));
                    putU16(lut, (uint16_t)std::lround(eA * 65535.0));
                    putU16(lut, (uint16_t)std::lround(eB * 65535.0));
                } else {
                    putU8(lut, (uint8_t)std::lround(eL * 255.0));
                    putU8(lut, (uint8_t)std::lround(eA * 255.0));
                    putU8(lut, (uint8_t)std::lround(eB * 255.0));
                }
            }
        }
    }
    if (use16Bit) {
        for (int c = 0; c < 3; ++c) { putU16(lut, 0); putU16(lut, 65535); }
    } else {
        for (int c = 0; c < 3; ++c) for (int i = 0; i < 256; ++i) putU8(lut, (uint8_t)i);
    }
    pad4(lut);
    return assembleIcc(2, "abst", "Lab ", "Lab ", {{"desc", makeDescTag(desc)}, {"A2B0", lut}});
}

std::string buildDeviceLinkRgbIcc(const std::string& desc, int grid, bool use16Bit,
                                  bool swapRB, double gammaR, double gammaG, double gammaB) {
    grid = std::clamp(grid, 2, 33);
    std::string lut;
    putFour(lut, use16Bit ? "mft2" : "mft1");
    putU32(lut, 0);
    putU8(lut, 3); putU8(lut, 3); putU8(lut, (uint8_t)grid); putU8(lut, 0);
    for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) putS15F16(lut, a == b ? 1.0 : 0.0);
    if (use16Bit) {
        putU16(lut, 2); putU16(lut, 2);
        for (int c = 0; c < 3; ++c) { putU16(lut, 0); putU16(lut, 65535); }
    } else {
        for (int c = 0; c < 3; ++c) for (int i = 0; i < 256; ++i) putU8(lut, (uint8_t)i);
    }
    for (int i0 = 0; i0 < grid; ++i0) {
        const double r = std::pow((double)i0 / (grid - 1), gammaR);
        for (int i1 = 0; i1 < grid; ++i1) {
            const double g = std::pow((double)i1 / (grid - 1), gammaG);
            for (int i2 = 0; i2 < grid; ++i2) {
                const double b = std::pow((double)i2 / (grid - 1), gammaB);
                const double o[3] = {swapRB ? b : r, g, swapRB ? r : b};
                for (int k = 0; k < 3; ++k) {
                    if (use16Bit) putU16(lut, (uint16_t)std::lround(std::clamp(o[k], 0.0, 1.0) * 65535.0));
                    else putU8(lut, (uint8_t)std::lround(std::clamp(o[k], 0.0, 1.0) * 255.0));
                }
            }
        }
    }
    if (use16Bit) {
        for (int c = 0; c < 3; ++c) { putU16(lut, 0); putU16(lut, 65535); }
    } else {
        for (int c = 0; c < 3; ++c) for (int i = 0; i < 256; ++i) putU8(lut, (uint8_t)i);
    }
    pad4(lut);
    return assembleIcc(2, "link", "RGB ", "RGB ", {{"desc", makeDescTag(desc)}, {"A2B0", lut}});
}

std::string buildMabAbstractLabIcc(const std::string& desc, int grid, double lGain, double aShift, double bShift) {
    grid = std::clamp(grid, 2, 17);
    // mAB header (32 bytes) + B curves (3x12=36) + A curves (3x12=36) + CLUT (20 + grid^3*3*2)
    std::string bCurves;
    for (int c = 0; c < 3; ++c) { putFour(bCurves, "curv"); putU32(bCurves, 0); putU32(bCurves, 0); }
    std::string aCurves = bCurves;
    std::string clut;
    putU8(clut, (uint8_t)grid); putU8(clut, (uint8_t)grid); putU8(clut, (uint8_t)grid);
    for (int i = 3; i < 16; ++i) putU8(clut, 0);
    putU8(clut, 2); putU8(clut, 0); putU8(clut, 0); putU8(clut, 0); // 16-bit CLUT
    for (int i0 = 0; i0 < grid; ++i0) {
        const double L = (double)i0 / (grid - 1) * 100.0;
        const double eL = std::clamp((L * lGain) / 100.0, 0.0, 1.0);
        for (int i1 = 0; i1 < grid; ++i1) {
            const double a = (double)i1 / (grid - 1) * 255.0 - 128.0;
            const double eA = std::clamp((a + aShift + 128.0) / 255.0, 0.0, 1.0);
            for (int i2 = 0; i2 < grid; ++i2) {
                const double b = (double)i2 / (grid - 1) * 255.0 - 128.0;
                const double eB = std::clamp((b + bShift + 128.0) / 255.0, 0.0, 1.0);
                putU16(clut, (uint16_t)std::lround(eL * 65535.0));
                putU16(clut, (uint16_t)std::lround(eA * 65535.0));
                putU16(clut, (uint16_t)std::lround(eB * 65535.0));
            }
        }
    }
    pad4(clut);
    const uint32_t offB = 32;
    const uint32_t offA = offB + (uint32_t)bCurves.size();
    const uint32_t offC = offA + (uint32_t)aCurves.size();
    std::string lut;
    putFour(lut, "mAB "); putU32(lut, 0);
    putU8(lut, 3); putU8(lut, 3); putU16(lut, 0);
    putU32(lut, offB); putU32(lut, 0); putU32(lut, 0); putU32(lut, offC); putU32(lut, offA);
    lut.append(bCurves);
    lut.append(aCurves);
    lut.append(clut);
    pad4(lut);
    return assembleIcc(4, "abst", "Lab ", "Lab ", {{"desc", makeDescTag(desc)}, {"A2B0", lut}});
}

// ---- Built-in RGB profiles & Profile-to-Profile transforms (after PhotoCraft crates/cms/src/builtin.rs, math.rs, transform.rs) ----

static std::array<double, 3> xyToXyz(const std::array<double, 2>& xy) {
    return {xy[0] / xy[1], 1.0, (1.0 - xy[0] - xy[1]) / xy[1]};
}

// Colorant matrix adapted to D50 and quantized to s15Fixed16 so RGB(1,1,1) maps exactly to D50 white.
// after PhotoCraft (crates/cms/src/builtin.rs colorants)
static Mat3 buildColorantsD50(const std::array<std::array<double, 2>, 3>& prim, const std::array<double, 3>& white) {
    const auto xr = xyToXyz(prim[0]);
    const auto xg = xyToXyz(prim[1]);
    const auto xb = xyToXyz(prim[2]);
    const Mat3 pm = {{
        {xr[0], xg[0], xb[0]},
        {xr[1], xg[1], xb[1]},
        {xr[2], xg[2], xb[2]}
    }};
    Mat3 pmInv{};
    if (!matInvert(pm, pmInv)) return {{{1,0,0},{0,1,0},{0,0,1}}};
    const auto s = matApply(pmInv, white);
    Mat3 m{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            m[i][j] = pm[i][j] * s[j];

    Mat3 m50{};
    if (std::fabs(white[0] - D50[0]) < 1e-3 && std::fabs(white[2] - D50[2]) < 1e-3) {
        const auto sw = matApply(m, {1.0, 1.0, 1.0});
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                m50[i][j] = m[i][j] * (D50[i] / sw[i]);
    } else {
        // Bradford cone response matrix (Lam 1985)
        const Mat3 brad = {{
            { 0.8951,  0.2664, -0.1614},
            {-0.7502,  1.7135,  0.0367},
            { 0.0389, -0.0685,  1.0296}
        }};
        Mat3 bradInv{};
        matInvert(brad, bradInv);
        const auto cs = matApply(brad, white);
        const auto cd = matApply(brad, {D50[0], D50[1], D50[2]});
        const Mat3 sc = {{
            {cd[0] / cs[0], 0.0, 0.0},
            {0.0, cd[1] / cs[1], 0.0},
            {0.0, 0.0, cd[2] / cs[2]}
        }};
        const Mat3 adapt = matMul(bradInv, matMul(sc, brad));
        m50 = matMul(adapt, m);
    }

    const std::array<double, 3> d50q = {s15f16Round(D50[0]), s15f16Round(D50[1]), s15f16Round(D50[2])};
    Mat3 q{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) q[i][j] = s15f16Round(m50[i][j]);
        const double err = d50q[i] - (q[i][0] + q[i][1] + q[i][2]);
        int k = 0;
        for (int j = 1; j < 3; ++j) if (std::fabs(q[i][j]) > std::fabs(q[i][k])) k = j;
        q[i][k] = s15f16Round(q[i][k] + err);
    }
    return q;
}

static Curve makeRec709Trc() {
    // after PhotoCraft (crates/cms/src/builtin.rs rec709_trc)
    const double a = 1.099;
    Curve c;
    c.kind = Curve::PARAMETRIC;
    c.paraType = 3;
    c.params = {1.0 / 0.45, 1.0 / a, (a - 1.0) / a, 1.0 / 4.5, 0.081, 0.0, 0.0};
    return c;
}

static Curve makeGammaCurve(double g) {
    Curve c;
    if (std::fabs(g - 1.0) < 1e-9) { c.kind = Curve::IDENTITY; c.gamma = 1.0; }
    else { c.kind = Curve::GAMMA; c.gamma = g; }
    return c;
}

std::string buildRgbMatrixIcc(const std::string& desc, const std::array<std::array<double, 2>, 3>& prim,
                              const std::array<double, 3>& whiteXyz, double gamma) {
    const Mat3 m = buildColorantsD50(prim, whiteXyz);
    auto makeXyzTag = [](double x, double y, double z) {
        std::string t;
        putFour(t, "XYZ ");
        putU32(t, 0);
        putU32(t, (uint32_t)(int32_t)std::llround(x * 65536.0));
        putU32(t, (uint32_t)(int32_t)std::llround(y * 65536.0));
        putU32(t, (uint32_t)(int32_t)std::llround(z * 65536.0));
        return t;
    };
    auto makeCurvTag = [](double g) {
        std::string t;
        putFour(t, "curv");
        putU32(t, 0);
        if (std::fabs(g - 1.0) < 1e-6) {
            putU32(t, 0);
        } else {
            putU32(t, 1);
            const uint16_t u88 = (uint16_t)std::clamp<long long>(std::llround(g * 256.0), 1, 65535);
            putU16(t, u88);
            putU16(t, 0);
        }
        return t;
    };
    const std::string trcTag = makeCurvTag(gamma);
    return assembleIcc(2, "mntr", "RGB ", "XYZ ", {
        {"desc", makeDescTag(desc)},
        {"wtpt", makeXyzTag(whiteXyz[0], whiteXyz[1], whiteXyz[2])},
        {"rXYZ", makeXyzTag(m[0][0], m[1][0], m[2][0])},
        {"gXYZ", makeXyzTag(m[0][1], m[1][1], m[2][1])},
        {"bXYZ", makeXyzTag(m[0][2], m[1][2], m[2][2])},
        {"rTRC", trcTag},
        {"gTRC", trcTag},
        {"bTRC", trcTag}
    });
}

const char* builtinProfileId(int builtin) {
    switch (builtin) {
    case BUILTIN_SRGB:        return "srgb";
    case BUILTIN_DISPLAY_P3:  return "display-p3";
    case BUILTIN_ADOBE_RGB:   return "adobe-rgb-compat";
    case BUILTIN_PROPHOTO:    return "prophoto-compat";
    case BUILTIN_LINEAR_SRGB: return "linear-srgb";
    case BUILTIN_ACES_CG:     return "aces-cg";
    case BUILTIN_REC2020:     return "rec2020";
    default:                  return "srgb";
    }
}

const char* builtinProfileName(int builtin) {
    switch (builtin) {
    case BUILTIN_SRGB:        return "sRGB IEC61966-2.1";
    case BUILTIN_DISPLAY_P3:  return "Display P3";
    case BUILTIN_ADOBE_RGB:   return "Adobe RGB (1998)";
    case BUILTIN_PROPHOTO:    return "ProPhoto RGB";
    case BUILTIN_LINEAR_SRGB: return "Linear sRGB";
    case BUILTIN_ACES_CG:     return "ACEScg (AP1, linear)";
    case BUILTIN_REC2020:     return "Rec. ITU-R BT.2020";
    default:                  return "sRGB IEC61966-2.1";
    }
}

// after PhotoCraft (crates/cms/src/builtin.rs Builtin::from_id)
int builtinProfileFromId(const std::string& spec) {
    std::string n;
    n.reserve(spec.size());
    for (unsigned char c : spec) if (std::isalnum(c)) n.push_back((char)std::tolower(c));
    if (n == "srgb" || n == "srgbiec6196621" || n == "srgbiec61966") return BUILTIN_SRGB;
    if (n == "p3" || n == "displayp3") return BUILTIN_DISPLAY_P3;
    if (n == "adobergb" || n == "adobergb1998" || n == "adobergbcompat" || n == "clayrgb") return BUILTIN_ADOBE_RGB;
    if (n == "prophoto" || n == "prophotorgb" || n == "prophotocompat" || n == "romm" || n == "rommrgb") return BUILTIN_PROPHOTO;
    if (n == "linearsrgb" || n == "srgblinear" || n == "linear") return BUILTIN_LINEAR_SRGB;
    if (n == "acescg" || n == "ap1") return BUILTIN_ACES_CG;
    if (n == "rec2020" || n == "bt2020" || n == "recitubt2020" || n == "reciturbt2020") return BUILTIN_REC2020;
    return -1;
}

// after PhotoCraft (crates/cms/src/builtin.rs build)
Profile makeBuiltinProfile(int builtin) {
    static const std::array<std::array<double, 2>, 3> kBt709  = {{{0.640, 0.330}, {0.300, 0.600}, {0.150, 0.060}}};
    static const std::array<std::array<double, 2>, 3> kP3     = {{{0.680, 0.320}, {0.265, 0.690}, {0.150, 0.060}}};
    static const std::array<std::array<double, 2>, 3> kAdobe  = {{{0.640, 0.330}, {0.210, 0.710}, {0.150, 0.060}}};
    static const std::array<std::array<double, 2>, 3> kRomm   = {{{0.7347, 0.2653}, {0.1596, 0.8404}, {0.0366, 0.0001}}};
    static const std::array<std::array<double, 2>, 3> kBt2020 = {{{0.708, 0.292}, {0.170, 0.797}, {0.131, 0.046}}};
    static const std::array<std::array<double, 2>, 3> kAp1    = {{{0.713, 0.293}, {0.165, 0.830}, {0.128, 0.044}}};
    const std::array<double, 3> d65 = xyToXyz({0.3127, 0.3290});
    const std::array<double, 3> d50 = {D50[0], D50[1], D50[2]};
    const std::array<double, 3> acesW = xyToXyz({0.32168, 0.33767});

    std::array<std::array<double, 2>, 3> prim = kBt709;
    std::array<double, 3> white = d65;
    Curve trc = makeSrgbTrc();
    switch (builtin) {
    case BUILTIN_SRGB:        prim = kBt709;  white = d65;   trc = makeSrgbTrc(); break;
    case BUILTIN_DISPLAY_P3:  prim = kP3;     white = d65;   trc = makeSrgbTrc(); break;
    case BUILTIN_ADOBE_RGB:   prim = kAdobe;  white = d65;   trc = makeGammaCurve(563.0 / 256.0); break;
    case BUILTIN_PROPHOTO:    prim = kRomm;   white = d50;   trc = makeGammaCurve(1.8); break;
    case BUILTIN_LINEAR_SRGB: prim = kBt709;  white = d65;   trc = makeGammaCurve(1.0); break;
    case BUILTIN_ACES_CG:     prim = kAp1;    white = acesW; trc = makeGammaCurve(1.0); break;
    case BUILTIN_REC2020:     prim = kBt2020; white = d65;   trc = makeRec709Trc(); break;
    default:                  prim = kBt709;  white = d65;   trc = makeSrgbTrc(); builtin = BUILTIN_SRGB; break;
    }

    Profile p;
    p.versionMajor = 4;
    p.versionMinor = 0x30;
    p.cls = CLASS_DISPLAY;
    p.colorSpace = CS_RGB;
    p.pcsSpace = CS_XYZ;
    p.renderingIntent = INTENT_PERCEPTUAL;
    p.description = builtinProfileName(builtin);
    p.whitePoint = {s15f16Round(D50[0]), s15f16Round(D50[1]), s15f16Round(D50[2])};
    p.hasMatrix = true;
    p.matrix = buildColorantsD50(prim, white);
    p.hasTrc = true;
    p.trc = {trc, trc, trc};
    return p;
}

static int lutSlotForIntent(int intent) {
    if (intent == INTENT_PERCEPTUAL) return 0;
    if (intent == INTENT_SATURATION) return 2;
    return 1; // Relative & Absolute Colorimetric
}

static bool profileDeviceToPcs(const Profile& p, int intent, std::vector<Stage>& stages, ColorSpace& pcsOut, std::string& err) {
    if (p.colorSpace != CS_RGB) {
        err = "only RGB profiles are supported for profile conversion";
        return false;
    }
    const int slot = lutSlotForIntent(intent);
    const ProfileLut* lut = p.hasA2B[slot] ? &p.a2b[slot] : (p.hasA2B[0] ? &p.a2b[0] : (p.hasA2B[1] ? &p.a2b[1] : nullptr));
    if (lut && lut->inputs == 3 && lut->outputs == 3) {
        stages.insert(stages.end(), lut->stages.begin(), lut->stages.end());
        stages.push_back(decodePcsStage(p.pcsSpace, lut->encoding));
        pcsOut = p.pcsSpace;
        return true;
    }
    if (p.hasMatrix && p.hasTrc) {
        Stage c; c.kind = Stage::CURVES; c.curves = {p.trc[0], p.trc[1], p.trc[2]};
        stages.push_back(std::move(c));
        Stage m; m.kind = Stage::MATRIX; m.rows = 3; m.cols = 3;
        m.m = {p.matrix[0][0], p.matrix[0][1], p.matrix[0][2],
               p.matrix[1][0], p.matrix[1][1], p.matrix[1][2],
               p.matrix[2][0], p.matrix[2][1], p.matrix[2][2]};
        m.offset = {0.0, 0.0, 0.0};
        stages.push_back(std::move(m));
        pcsOut = CS_XYZ;
        return true;
    }
    err = "source RGB profile has neither A2B LUT nor matrix/TRC tags";
    return false;
}

static bool profilePcsToDevice(const Profile& p, int intent, std::vector<Stage>& stages, ColorSpace& pcsIn, std::string& err) {
    if (p.colorSpace != CS_RGB) {
        err = "only RGB profiles are supported for profile conversion";
        return false;
    }
    const int slot = lutSlotForIntent(intent);
    const ProfileLut* lut = p.hasB2A[slot] ? &p.b2a[slot] : (p.hasB2A[0] ? &p.b2a[0] : (p.hasB2A[1] ? &p.b2a[1] : nullptr));
    if (lut && lut->inputs == 3 && lut->outputs == 3) {
        stages.push_back(encodePcsStage(p.pcsSpace, lut->encoding));
        stages.insert(stages.end(), lut->stages.begin(), lut->stages.end());
        pcsIn = p.pcsSpace;
        return true;
    }
    if (p.hasMatrix && p.hasTrc) {
        Mat3 inv{};
        if (!matInvert(p.matrix, inv)) { err = "singular destination ICC colorant matrix"; return false; }
        Stage m; m.kind = Stage::MATRIX; m.rows = 3; m.cols = 3;
        m.m = {inv[0][0], inv[0][1], inv[0][2],
               inv[1][0], inv[1][1], inv[1][2],
               inv[2][0], inv[2][1], inv[2][2]};
        m.offset = {0.0, 0.0, 0.0};
        stages.push_back(std::move(m));
        Stage cl; cl.kind = Stage::CLAMP01; stages.push_back(std::move(cl));
        Stage ic; ic.kind = Stage::INV_CURVES; ic.curves = {p.trc[0], p.trc[1], p.trc[2]};
        stages.push_back(std::move(ic));
        pcsIn = CS_XYZ;
        return true;
    }
    err = "destination RGB profile has neither B2A LUT nor matrix/TRC tags";
    return false;
}

// Luminance (Y, D50-relative) of profile's black point (after PhotoCraft crates/cms/src/transform.rs black_point).
static double profileBlackPointY(const Profile& p, int intent) {
    const bool lutBased = p.hasA2B[0] || p.hasA2B[1] || p.hasA2B[2];
    if (lutBased && p.versionMajor >= 4 && (intent == INTENT_PERCEPTUAL || intent == INTENT_SATURATION)) {
        return 0.0034731; // ICC.1:2010 §6.3.4.4 perceptual reference medium black Y
    }
    std::vector<Stage> st;
    ColorSpace pcs = CS_XYZ;
    std::string dummy;
    if (!profileDeviceToPcs(p, intent, st, pcs, dummy)) return 0.0;
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    float out[3] = {};
    runStages(st, zero, out);
    double y = (pcs == CS_LAB) ? labToXyzD50({(double)out[0], 0.0, 0.0})[1] : (double)out[1];
    return std::clamp(y, 0.0, 0.5);
}

// Per-component XYZ scale & offset in PCS (after PhotoCraft crates/cms/src/transform.rs connection).
static bool pcsConnection(const Profile& src, const Profile& dst, int intent, bool bpc,
                          bool& hasAdjust, std::array<double, 3>& scale, std::array<double, 3>& offset, std::string& err) {
    hasAdjust = false;
    scale = {1.0, 1.0, 1.0};
    offset = {0.0, 0.0, 0.0};
    if (intent == INTENT_ABSOLUTE) {
        for (int i = 0; i < 3; ++i) {
            if (!std::isfinite(src.whitePoint[i]) || src.whitePoint[i] <= 0.0 ||
                !std::isfinite(dst.whitePoint[i]) || dst.whitePoint[i] <= 0.0) {
                err = "absolute colorimetric needs a positive media white point";
                return false;
            }
            scale[i] = src.whitePoint[i] / dst.whitePoint[i];
        }
        hasAdjust = (std::fabs(scale[0] - 1.0) >= 1e-6 || std::fabs(scale[1] - 1.0) >= 1e-6 || std::fabs(scale[2] - 1.0) >= 1e-6);
        return true;
    }
    if (!bpc) return true;
    const double bs = profileBlackPointY(src, intent);
    const double bd = profileBlackPointY(dst, intent);
    if (std::fabs(bs - bd) < 1e-6) return true;
    for (int i = 0; i < 3; ++i) {
        const double s = bs * D50[i];
        const double d = bd * D50[i];
        const double a = (D50[i] - d) / (D50[i] - s);
        scale[i] = a;
        offset[i] = D50[i] * (1.0 - a);
    }
    hasAdjust = true;
    return true;
}

// after PhotoCraft (crates/cms/src/transform.rs Transform::with_options / link_stages)
bool buildTransform(const Profile& src, const Profile& dst, int intent, bool bpc, ColorTransform& out, std::string& err) {
    if (src.cls == CLASS_DEVICE_LINK || src.cls == CLASS_ABSTRACT || src.cls == CLASS_NAMED_COLOR ||
        dst.cls == CLASS_DEVICE_LINK || dst.cls == CLASS_ABSTRACT || dst.cls == CLASS_NAMED_COLOR) {
        err = "Abstract/DeviceLink/NamedColor profiles cannot be used as source or destination";
        return false;
    }
    std::vector<Stage> sStages, dStages;
    ColorSpace sPcs = CS_XYZ, dPcs = CS_XYZ;
    if (!profileDeviceToPcs(src, intent, sStages, sPcs, err)) return false;
    if (!profilePcsToDevice(dst, intent, dStages, dPcs, err)) return false;

    bool hasAdj = false;
    std::array<double, 3> adjScale{1.0, 1.0, 1.0}, adjOff{0.0, 0.0, 0.0};
    if (!pcsConnection(src, dst, intent, bpc, hasAdj, adjScale, adjOff, err)) return false;

    ColorTransform xf;
    xf.intent = intent;
    xf.bpc = bpc;

    // Fast shaper+matrix+post path when both profiles are pure matrix/TRC (exact PhotoCraft Core::Shaper + Post)
    const bool srcMatTrc = !src.hasA2B[0] && !src.hasA2B[1] && !src.hasA2B[2] && src.hasMatrix && src.hasTrc;
    const bool dstMatTrc = !dst.hasB2A[0] && !dst.hasB2A[1] && !dst.hasB2A[2] && dst.hasMatrix && dst.hasTrc;
    if (srcMatTrc && dstMatTrc) {
        Mat3 dstInv{};
        if (!matInvert(dst.matrix, dstInv)) { err = "singular destination colorant matrix"; return false; }
        Mat3 mid = src.matrix;
        std::array<double, 3> offLin = {0.0, 0.0, 0.0};
        if (hasAdj) {
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) mid[r][c] *= adjScale[r];
                offLin[r] = adjOff[r];
            }
        }
        const Mat3 fused = matMul(dstInv, mid);
        const std::array<double, 3> fusedOff = matApply(dstInv, offLin);
        xf.fastMatrixTrc = true;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) xf.mat[r * 3 + c] = fused[r][c];
            xf.off[r] = fusedOff[r];
        }
        for (int c = 0; c < 3; ++c) {
            for (int i = 0; i < 256; ++i) xf.inLut8[c][i] = (float)src.trc[c].eval64((double)i / 255.0);
        }
        // Output inverse-curve tables indexed by x^(1/4) (4096 entries, accurate near black)
        constexpr size_t OUT_N = 4096;
        for (int c = 0; c < 3; ++c) {
            xf.outInvLut[c].resize(OUT_N);
            for (size_t i = 0; i < OUT_N; ++i) {
                const double u = (double)i / (double)(OUT_N - 1);
                const double y = u * u * u * u;
                xf.outInvLut[c][i] = (float)std::clamp(dst.trc[c].evalInverse64(y), 0.0, 1.0);
            }
        }
        // Check if mathematically identity (same matrix & same TRC)
        bool sameMat = true;
        for (int r = 0; r < 3; ++r) {
            if (std::fabs(xf.off[r]) > 1e-6) sameMat = false;
            for (int c = 0; c < 3; ++c) {
                if (std::fabs(xf.mat[r * 3 + c] - (r == c ? 1.0 : 0.0)) > 1e-5) sameMat = false;
            }
        }
        if (sameMat) {
            bool sameCurve = true;
            for (int c = 0; c < 3 && sameCurve; ++c) {
                for (int i = 0; i <= 16; ++i) {
                    const double x = (double)i / 16.0;
                    if (std::fabs(src.trc[c].eval64(x) - dst.trc[c].eval64(x)) > 1e-5) { sameCurve = false; break; }
                }
            }
            xf.identity = sameCurve;
        }
    }

    // Also assemble the exact stage pipeline for float evaluation and LUT-based profiles
    xf.stages = std::move(sStages);
    if (hasAdj) {
        if (sPcs == CS_LAB) { Stage s; s.kind = Stage::LAB_TO_XYZ; xf.stages.push_back(std::move(s)); }
        Stage m; m.kind = Stage::MATRIX; m.rows = 3; m.cols = 3;
        m.m = {adjScale[0], 0.0, 0.0, 0.0, adjScale[1], 0.0, 0.0, 0.0, adjScale[2]};
        m.offset = {adjOff[0], adjOff[1], adjOff[2]};
        xf.stages.push_back(std::move(m));
        if (dPcs == CS_LAB) { Stage s; s.kind = Stage::XYZ_TO_LAB; xf.stages.push_back(std::move(s)); }
    } else if (sPcs != dPcs) {
        Stage s;
        s.kind = (sPcs == CS_LAB) ? Stage::LAB_TO_XYZ : Stage::XYZ_TO_LAB;
        xf.stages.push_back(std::move(s));
    }
    xf.stages.insert(xf.stages.end(), dStages.begin(), dStages.end());
    Stage finClamp; finClamp.kind = Stage::CLAMP01;
    xf.stages.push_back(std::move(finClamp));

    out = std::move(xf);
    return true;
}

void ColorTransform::evalRgb(const float inRgb[3], float outRgb[3]) const {
    if (identity) {
        outRgb[0] = std::clamp(inRgb[0], 0.0f, 1.0f);
        outRgb[1] = std::clamp(inRgb[1], 0.0f, 1.0f);
        outRgb[2] = std::clamp(inRgb[2], 0.0f, 1.0f);
        return;
    }
    runStages(stages, inRgb, outRgb);
    for (int c = 0; c < 3; ++c) outRgb[c] = std::clamp(outRgb[c], 0.0f, 1.0f);
}

void convertRgba8(const ColorTransform& xf, uint8_t* rgba, int w, int h, bool dither) {
    if (!rgba || w <= 0 || h <= 0 || xf.identity) return;
    // 4x4 Bayer ordered dither matrix centered around 0 in [-0.5, +0.5)
    static const float kBayer4[16] = {
         0.0f/16.0f - 0.5f,  8.0f/16.0f - 0.5f,  2.0f/16.0f - 0.5f, 10.0f/16.0f - 0.5f,
        12.0f/16.0f - 0.5f,  4.0f/16.0f - 0.5f, 14.0f/16.0f - 0.5f,  6.0f/16.0f - 0.5f,
         3.0f/16.0f - 0.5f, 11.0f/16.0f - 0.5f,  1.0f/16.0f - 0.5f,  9.0f/16.0f - 0.5f,
        15.0f/16.0f - 0.5f,  7.0f/16.0f - 0.5f, 13.0f/16.0f - 0.5f,  5.0f/16.0f - 0.5f
    };

    if (xf.fastMatrixTrc) {
        const size_t outN = xf.outInvLut[0].size();
        const float outScale = (float)(outN - 1);
        auto evalPost = [&](int ch, float x) -> float {
            const float u = std::sqrt(std::sqrt(std::clamp(x, 0.0f, 1.0f))) * outScale;
            const size_t idx = std::min<size_t>((size_t)u, outN - 2);
            const float frac = u - (float)idx;
            const auto& t = xf.outInvLut[ch];
            return t[idx] + (t[idx + 1] - t[idx]) * frac;
        };
        for (int y = 0; y < h; ++y) {
            uint8_t* row = rgba + (size_t)y * (size_t)w * 4;
            for (int x = 0; x < w; ++x) {
                uint8_t* p = row + (size_t)x * 4;
                if (p[3] == 0) continue;
                // White preservation for non-absolute intents (after PhotoCraft fix_white)
                if (xf.intent != INTENT_ABSOLUTE && p[0] == 255 && p[1] == 255 && p[2] == 255) continue;
                const double r0 = xf.inLut8[0][p[0]];
                const double g0 = xf.inLut8[1][p[1]];
                const double b0 = xf.inLut8[2][p[2]];
                const float dBias = dither ? kBayer4[((y & 3) << 2) | (x & 3)] : 0.0f;
                for (int ch = 0; ch < 3; ++ch) {
                    const float lin = (float)(xf.mat[ch * 3 + 0] * r0 + xf.mat[ch * 3 + 1] * g0 + xf.mat[ch * 3 + 2] * b0 + xf.off[ch]);
                    const float enc = evalPost(ch, lin);
                    const int v = (int)std::lround(enc * 255.0f + dBias);
                    p[ch] = (uint8_t)std::clamp(v, 0, 255);
                }
            }
        }
        return;
    }

    for (int y = 0; y < h; ++y) {
        uint8_t* row = rgba + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; ++x) {
            uint8_t* p = row + (size_t)x * 4;
            if (p[3] == 0) continue;
            if (xf.intent != INTENT_ABSOLUTE && p[0] == 255 && p[1] == 255 && p[2] == 255) continue;
            const float inRgb[3] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f};
            float outRgb[3];
            xf.evalRgb(inRgb, outRgb);
            const float dBias = dither ? kBayer4[((y & 3) << 2) | (x & 3)] : 0.0f;
            for (int ch = 0; ch < 3; ++ch) {
                const int v = (int)std::lround(outRgb[ch] * 255.0f + dBias);
                p[ch] = (uint8_t)std::clamp(v, 0, 255);
            }
        }
    }
}

bool resolveProfile(const std::string& id, const std::vector<uint8_t>& bytes, Profile& out, std::string& err) {
    if (!bytes.empty()) {
        return parseProfile(bytes.data(), bytes.size(), out, err);
    }
    if (id.empty() || id == "none") {
        out = makeBuiltinProfile(BUILTIN_SRGB);
        return true;
    }
    const int bi = builtinProfileFromId(id);
    if (bi >= 0) {
        out = makeBuiltinProfile(bi);
        return true;
    }
    err = "unknown ICC profile: " + id;
    return false;
}

} // namespace IccLut
