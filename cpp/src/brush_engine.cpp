// Chimera - Photoshop-grade brush engine ported from PhotoCraft (MIT OR Apache-2.0).
// Every algorithm and constant mirrors PhotoCraft's crates/paint/src/* and crates/psd/src/abr.rs.
#include "brush_engine.h"
#include "psd.h"
#include "tools_parity.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <numeric>

namespace BrushEngine {

namespace {

static constexpr float PI_F = 3.14159265358979323846f;
static constexpr float TAU_F = 6.28318530717958647692f;
static constexpr double PI_D = 3.14159265358979323846;
static constexpr double TAU_D = 6.28318530717958647692;
static constexpr float SQRT2_F = 1.41421356237309504880f;

static inline float remEuclidF(float a, float b) {
    float r = std::fmod(a, b);
    if (r < 0.0f) r += b;
    return r;
}

static inline double remEuclidD(double a, double b) {
    double r = std::fmod(a, b);
    if (r < 0.0) r += b;
    return r;
}

static inline int32_t divEuclidI32(int32_t a, int32_t b) {
    int32_t q = a / b;
    int32_t r = a % b;
    if (r < 0) q -= 1;
    return q;
}

static inline int64_t remEuclidI64(int64_t a, int64_t b) {
    int64_t r = a % b;
    if (r < 0) r += b;
    return r;
}

static inline int32_t remEuclidI32(int32_t a, int32_t b) {
    int32_t r = a % b;
    if (r < 0) r += b;
    return r;
}

static inline float clamp01(float v) {
    return std::isnan(v) ? 0.0f : std::clamp(v, 0.0f, 1.0f);
}

static inline float smoothstepF(float e0, float e1, float x) {
    if (e1 == e0) return x >= e1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline float smoothF(float t) {
    return t * t * (3.0f - 2.0f * t);
}

static inline uint64_t tileKey(int32_t tx, int32_t ty) {
    return (uint64_t(uint32_t(tx)) << 32) | uint64_t(uint32_t(ty));
}

static inline std::pair<int32_t, int32_t> tileCoords(uint64_t key) {
    return {int32_t(key >> 32), int32_t(key & 0xFFFFFFFFu)};
}

// after PhotoCraft (crates/paint/src/dynamics.rs grid_cell)
static inline double gridCell(double v, double offset) {
    double w = v - offset + 0.5;
    if (std::fabs(w - std::round(w)) < 1e-7) w = std::round(w);
    return std::floor(w) + offset;
}

static inline StrokePoint lerpPt(const StrokePoint& a, const StrokePoint& b, double f) {
    const float ff = (float)f;
    StrokePoint o;
    o.x = a.x + (b.x - a.x) * f;
    o.y = a.y + (b.y - a.y) * f;
    o.pressure = a.pressure + (b.pressure - a.pressure) * ff;
    o.tiltX = a.tiltX + (b.tiltX - a.tiltX) * ff;
    o.tiltY = a.tiltY + (b.tiltY - a.tiltY) * ff;
    o.rotation = a.rotation + (b.rotation - a.rotation) * ff;
    o.wheel = a.wheel + (b.wheel - a.wheel) * ff;
    o.time = a.time + (b.time - a.time) * f;
    return o;
}

// after PhotoCraft (crates/paint/src/dynamics.rs pull)
static inline StrokePoint pullPt(const StrokePoint& brush, const StrokePoint& p, double f) {
    const float ff = (float)f;
    const float dr = remEuclidF(p.rotation - brush.rotation + 540.0f, 360.0f) - 180.0f;
    StrokePoint o;
    o.x = brush.x + (p.x - brush.x) * f;
    o.y = brush.y + (p.y - brush.y) * f;
    o.pressure = brush.pressure + (p.pressure - brush.pressure) * ff;
    o.tiltX = brush.tiltX + (p.tiltX - brush.tiltX) * ff;
    o.tiltY = brush.tiltY + (p.tiltY - brush.tiltY) * ff;
    o.rotation = remEuclidF(brush.rotation + dr * ff, 360.0f);
    o.wheel = brush.wheel + (p.wheel - brush.wheel) * ff;
    o.time = p.time;
    return o;
}

static inline bool poseDiffers(const StrokePoint& brush, const StrokePoint& p, float eps) {
    const float dr = remEuclidF(p.rotation - brush.rotation + 540.0f, 360.0f) - 180.0f;
    return std::fabs(p.pressure - brush.pressure) > eps ||
           std::fabs(p.tiltX - brush.tiltX) > eps ||
           std::fabs(p.tiltY - brush.tiltY) > eps ||
           std::fabs(dr) > eps ||
           std::fabs(p.wheel - brush.wheel) > eps;
}

static inline std::array<float, 3> rgbToHsv(const std::array<float, 3>& c) {
    const float mx = std::max({c[0], c[1], c[2]});
    const float mn = std::min({c[0], c[1], c[2]});
    const float d = mx - mn;
    float h = 0.0f;
    if (d > 0.0f) {
        if (mx == c[0]) h = remEuclidF((c[1] - c[2]) / d, 6.0f) / 6.0f;
        else if (mx == c[1]) h = ((c[2] - c[0]) / d + 2.0f) / 6.0f;
        else h = ((c[0] - c[1]) / d + 4.0f) / 6.0f;
    }
    return {h, mx > 0.0f ? d / mx : 0.0f, mx};
}

static inline std::array<float, 3> hsvToRgb(float h, float s, float v) {
    const float h6 = remEuclidF(h, 1.0f) * 6.0f;
    const float i = std::floor(h6);
    const float f = h6 - i;
    const float p = v * (1.0f - s);
    const float q = v * (1.0f - s * f);
    const float t = v * (1.0f - s * (1.0f - f));
    switch ((int)i) {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
    }
}

static inline float scalarDyn(const Dynamic& d, const StepInput& s, float r) {
    if (!d.isActive()) return 1.0f;
    const float mn = std::clamp(d.minimum, 0.0f, 1.0f);
    const float cv = dynamicValue(d, s);
    const float v = (mn + (1.0f - mn) * cv) * (1.0f - std::clamp(d.jitter, 0.0f, 1.0f) * r);
    return std::max(v, mn);
}

static inline double stepLenFor(const BrushSettings& brush, const StrokePoint& p) {
    StepInput s;
    s.point = p;
    const float d = std::max(1.0f, baseDiameter(brush, s));
    return std::max(0.5, (double)(d * std::max(0.01f, brush.spacing)));
}

static inline float wetFactor(float rn) {
    return 0.5f + 0.5f * smoothstepF(0.5f, 1.0f, rn);
}

static constexpr uint64_t DITHER_SALT = 0x0000646974686572ULL;
static constexpr uint64_t NOISE_SALT = 0x006E6F697365ULL;
static constexpr float SMALL_TIP_RADIUS = 3.0f;
static constexpr float SUBPIXEL[4] = {-0.375f, -0.125f, 0.125f, 0.375f};

static inline void dither8(float px[4], int32_t x, int32_t y) {
    const float d = (hash2(x, y, DITHER_SALT) - 0.5f) / 255.0f;
    for (int i = 0; i < 4; ++i) px[i] += d;
}

static inline void hashCombine(uint64_t& h, uint64_t v) {
    h ^= mix64(v + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2));
}
static inline void hashFloat(uint64_t& h, float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    hashCombine(h, bits);
}
static inline void hashDyn(uint64_t& h, const Dynamic& d) {
    hashFloat(h, d.jitter);
    hashCombine(h, (uint64_t)d.control);
    hashCombine(h, d.fadeSteps);
    hashFloat(h, d.minimum);
    hashCombine(h, d.curve.n);
    for (uint8_t i = 0; i < d.curve.n && i < ResponseCurve::MAX_POINTS; ++i) {
        hashFloat(h, d.curve.xs[i]);
        hashFloat(h, d.curve.ys[i]);
    }
}
static inline void hashTile(uint64_t& h, const GrayTile& t) {
    hashCombine(h, t.width);
    hashCombine(h, t.height);
    if (!t.isValid()) return;
    const size_t len = t.data->size();
    hashCombine(h, len);
    const size_t step = std::max<size_t>(1, len / 1024);
    for (size_t i = 0; i < len; i += step) hashCombine(h, (*t.data)[i]);
}

} // namespace

// ===========================================================================
// Deterministic RNG (after PhotoCraft crates/paint/src/rng.rs)
// ===========================================================================

// after PhotoCraft (crates/paint/src/rng.rs mix64)
uint64_t mix64(uint64_t z) {
    z += 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// after PhotoCraft (crates/paint/src/rng.rs rand01)
float rand01(uint64_t seed, uint64_t index, uint64_t stream) {
    const uint64_t h = mix64(seed ^ mix64(index * 0xD1B54A32D192ED03ULL ^ stream * 0x8CB92BA72F3D8DD7ULL));
    return float(h >> 40) / float(1ULL << 24);
}

// after PhotoCraft (crates/paint/src/rng.rs rand_signed)
float randSigned(uint64_t seed, uint64_t index, uint64_t stream) {
    return rand01(seed, index, stream) * 2.0f - 1.0f;
}

// after PhotoCraft (crates/paint/src/rng.rs hash2)
float hash2(int32_t x, int32_t y, uint64_t salt) {
    const uint64_t k = (uint64_t(uint32_t(x)) << 32) | uint64_t(uint32_t(y));
    return float(mix64(k ^ (salt * 0xA24BAED4963EE407ULL)) >> 40) / float(1ULL << 24);
}

// after PhotoCraft (crates/paint/src/rng.rs seed_from_bytes)
uint64_t seedFromBytes(const uint8_t* data, size_t len) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= uint64_t(data[i]);
        h *= 0x00000100000001B3ULL;
    }
    return mix64(h);
}

// ===========================================================================
// ResponseCurve (after PhotoCraft crates/paint/src/curve.rs)
// ===========================================================================

ResponseCurve::ResponseCurve() {
    n = 2;
    xs.fill(0.0f); ys.fill(0.0f); ms.fill(0.0f);
    xs[0] = 0.0f; xs[1] = 1.0f;
    ys[0] = 0.0f; ys[1] = 1.0f;
    ms[0] = 1.0f; ms[1] = 1.0f;
}

ResponseCurve ResponseCurve::linear() { return ResponseCurve(); }

// after PhotoCraft (crates/paint/src/curve.rs ResponseCurve::new)
ResponseCurve ResponseCurve::fromPoints(const std::vector<std::array<float, 2>>& points) {
    std::vector<std::array<float, 2>> pts;
    pts.reserve(points.size());
    for (const auto& p : points) {
        if (std::isfinite(p[0]) && std::isfinite(p[1])) {
            pts.push_back({std::clamp(p[0], 0.0f, 1.0f), std::clamp(p[1], 0.0f, 1.0f)});
        }
    }
    std::sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a[0] < b[0]; });
    std::vector<std::array<float, 2>> dedup;
    for (const auto& p : pts) {
        if (!dedup.empty() && std::fabs(dedup.back()[0] - p[0]) < 1e-6f) {
            dedup.back()[1] = p[1];
        } else {
            dedup.push_back(p);
        }
    }
    if (dedup.size() > MAX_POINTS) dedup.resize(MAX_POINTS);
    const size_t cnt = dedup.size();
    if (cnt < 2) return linear();

    ResponseCurve c;
    c.n = (uint8_t)cnt;
    c.xs.fill(0.0f); c.ys.fill(0.0f); c.ms.fill(0.0f);
    float prev = 0.0f;
    for (size_t k = 0; k < cnt; ++k) {
        c.xs[k] = dedup[k][0];
        prev = (k == 0) ? dedup[k][1] : std::max(dedup[k][1], prev);
        c.ys[k] = prev;
    }
    std::array<float, MAX_POINTS> d = {};
    for (size_t k = 0; k + 1 < cnt; ++k) {
        d[k] = (c.ys[k + 1] - c.ys[k]) / (c.xs[k + 1] - c.xs[k]);
    }
    c.ms[0] = d[0];
    c.ms[cnt - 1] = d[cnt - 2];
    for (size_t k = 1; k + 1 < cnt; ++k) {
        c.ms[k] = (d[k - 1] * d[k] <= 0.0f) ? 0.0f : (d[k - 1] + d[k]) * 0.5f;
    }
    for (size_t k = 0; k + 1 < cnt; ++k) {
        if (d[k] == 0.0f) {
            c.ms[k] = 0.0f;
            c.ms[k + 1] = 0.0f;
            continue;
        }
        const float a = c.ms[k] / d[k], b = c.ms[k + 1] / d[k];
        const float s = a * a + b * b;
        if (s > 9.0f) {
            const float t = 3.0f / std::sqrt(s);
            c.ms[k] = t * a * d[k];
            c.ms[k + 1] = t * b * d[k];
        }
    }
    return c;
}

std::vector<std::array<float, 2>> ResponseCurve::points() const {
    const size_t cnt = std::min<size_t>(n, MAX_POINTS);
    std::vector<std::array<float, 2>> out;
    out.reserve(cnt);
    for (size_t i = 0; i < cnt; ++i) out.push_back({xs[i], ys[i]});
    return out;
}

bool ResponseCurve::isLinear() const {
    return n == 2 && xs[0] == 0.0f && xs[1] == 1.0f && ys[0] == 0.0f && ys[1] == 1.0f;
}

// after PhotoCraft (crates/paint/src/curve.rs ResponseCurve::eval)
float ResponseCurve::eval(float x) const {
    x = clamp01(x);
    if (isLinear()) return x;
    const size_t cnt = std::min<size_t>(n, MAX_POINTS);
    if (cnt < 2) return x;
    if (x <= xs[0]) return ys[0];
    if (x >= xs[cnt - 1]) return ys[cnt - 1];
    size_t k = 0;
    while (k + 2 < cnt && xs[k + 1] <= x) ++k;
    const float xa = xs[k], xb = xs[k + 1];
    const float ya = ys[k], yb = ys[k + 1];
    const float ma = ms[k], mb = ms[k + 1];
    const float h = xb - xa;
    const float t = (x - xa) / h;
    const float t2 = t * t, t3 = t2 * t;
    const float y = (2.0f * t3 - 3.0f * t2 + 1.0f) * ya + (t3 - 2.0f * t2 + t) * h * ma +
                    (-2.0f * t3 + 3.0f * t2) * yb + (t3 - t2) * h * mb;
    return std::clamp(y, std::min(ya, yb), std::max(ya, yb));
}

bool ResponseCurve::operator==(const ResponseCurve& o) const {
    if (n != o.n) return false;
    for (size_t i = 0; i < std::min<size_t>(n, MAX_POINTS); ++i) {
        if (xs[i] != o.xs[i] || ys[i] != o.ys[i]) return false;
    }
    return true;
}

// ===========================================================================
// GrayTile, Mips & PatternImage (after PhotoCraft crates/paint/src/tile.rs)
// ===========================================================================

float GrayTile::get(uint32_t x, uint32_t y) const {
    if (!isValid() || x >= width || y >= height) return 0.0f;
    return float((*data)[(size_t)y * width + x]) / 65535.0f;
}

std::vector<float> GrayTile::toF32() const {
    if (!isValid()) return {};
    std::vector<float> out(data->size());
    for (size_t i = 0; i < data->size(); ++i) out[i] = float((*data)[i]) / 65535.0f;
    return out;
}

GrayTile GrayTile::fromF32(uint32_t w, uint32_t h, const std::vector<float>& vals) {
    auto v = std::make_shared<std::vector<uint16_t>>((size_t)w * (size_t)h, 0);
    const size_t n = std::min(v->size(), vals.size());
    for (size_t i = 0; i < n; ++i) {
        (*v)[i] = (uint16_t)(clamp01(vals[i]) * 65535.0f + 0.5f);
    }
    return GrayTile{w, h, std::move(v)};
}

// after PhotoCraft (crates/paint/src/tile.rs GrayTile::preview)
GrayTile GrayTile::preview(uint32_t maxSide) const {
    if (!isValid()) {
        auto v = std::make_shared<std::vector<uint16_t>>(1, 0);
        return GrayTile{1, 1, std::move(v)};
    }
    const size_t w = width, h = height;
    const size_t mx = std::max<uint32_t>(1, maxSide);
    const size_t f = std::max<size_t>(1, (std::max(w, h) + mx - 1) / mx);
    const size_t nw = (w + f - 1) / f, nh = (h + f - 1) / f;
    std::vector<uint64_t> sum(nw * nh, 0);
    std::vector<uint32_t> cnt(nw * nh, 0);
    for (size_t y = 0; y < h; ++y) {
        const size_t base = (y / f) * nw;
        for (size_t x = 0; x < w; ++x) {
            sum[base + x / f] += (*data)[y * w + x];
            cnt[base + x / f] += 1;
        }
    }
    auto out = std::make_shared<std::vector<uint16_t>>(nw * nh, 0);
    for (size_t i = 0; i < nw * nh; ++i) {
        const uint32_t avg = cnt[i] > 0 ? (uint32_t)(sum[i] / cnt[i]) : 0;
        (*out)[i] = (uint16_t)(((avg + 128) / 257) * 257);
    }
    return GrayTile{(uint32_t)nw, (uint32_t)nh, std::move(out)};
}

bool GrayTile::operator==(const GrayTile& o) const {
    if (width != o.width || height != o.height) return false;
    if (data == o.data) return true;
    if (!data || !o.data) return false;
    return *data == *o.data;
}

// after PhotoCraft (crates/paint/src/tile.rs Mips::build)
Mips Mips::build(const GrayTile& t) {
    Mips m;
    if (!t.isValid()) {
        m.levels.push_back({1, 1, {0.0f}});
        return m;
    }
    m.levels.push_back({(size_t)t.width, (size_t)t.height, t.toF32()});
    while (m.levels.back().w > 1 || m.levels.back().h > 1) {
        const auto& prev = m.levels.back();
        const size_t nw = (prev.w + 1) / 2, nh = (prev.h + 1) / 2;
        std::vector<float> nv(nw * nh, 0.0f);
        for (size_t y = 0; y < nh; ++y) {
            for (size_t x = 0; x < nw; ++x) {
                float s = 0.0f, c = 0.0f;
                for (size_t dy = 0; dy < 2; ++dy) {
                    for (size_t dx = 0; dx < 2; ++dx) {
                        const size_t sx = x * 2 + dx, sy = y * 2 + dy;
                        if (sx < prev.w && sy < prev.h) {
                            s += prev.data[sy * prev.w + sx];
                            c += 1.0f;
                        }
                    }
                }
                nv[y * nw + x] = c > 0.0f ? s / c : 0.0f;
            }
        }
        m.levels.push_back({nw, nh, std::move(nv)});
    }
    return m;
}

size_t Mips::levelFor(float px) const {
    if (levels.empty()) return 0;
    const size_t big = std::max(levels[0].w, levels[0].h);
    const float ratio = std::max(1.0f, (float)big / std::max(1.0f, px));
    const size_t lv = (size_t)std::floor(std::log2(ratio));
    return std::min(lv, levels.size() - 1);
}

// after PhotoCraft (crates/paint/src/tile.rs Mips::sample_clamped)
float Mips::sampleClamped(size_t level, float u, float v) const {
    if (levels.empty()) return 0.0f;
    const auto& lv = levels[std::min(level, levels.size() - 1)];
    const int64_t w = (int64_t)lv.w, h = (int64_t)lv.h;
    const float fx = u * (float)w - 0.5f;
    const float fy = v * (float)h - 0.5f;
    const float x0f = std::floor(fx), y0f = std::floor(fy);
    const float tx = fx - x0f, ty = fy - y0f;
    const int64_t x0 = (int64_t)x0f, y0 = (int64_t)y0f;
    if (x0 >= 0 && y0 >= 0 && x0 + 1 < w && y0 + 1 < h) {
        const size_t i = (size_t)y0 * lv.w + (size_t)x0;
        const float p00 = lv.data[i], p10 = lv.data[i + 1];
        const float p01 = lv.data[i + lv.w], p11 = lv.data[i + lv.w + 1];
        const float a = p00 + (p10 - p00) * tx;
        const float b = p01 + (p11 - p01) * tx;
        return a + (b - a) * ty;
    }
    auto get = [&](int64_t x, int64_t y) -> float {
        if (x < 0 || y < 0 || x >= w || y >= h) return 0.0f;
        return lv.data[(size_t)y * lv.w + (size_t)x];
    };
    const float a = get(x0, y0) + (get(x0 + 1, y0) - get(x0, y0)) * tx;
    const float b = get(x0, y0 + 1) + (get(x0 + 1, y0 + 1) - get(x0, y0 + 1)) * tx;
    return a + (b - a) * ty;
}

float PatternImage::sampleWrap(float x, float y) const {
    if (width == 0 || height == 0 || data.empty()) return 1.0f;
    const size_t xi = (size_t)remEuclidI64((int64_t)std::floor(x), (int64_t)width);
    const size_t yi = (size_t)remEuclidI64((int64_t)std::floor(y), (int64_t)height);
    return data[yi * width + xi];
}

// after PhotoCraft (crates/paint/src/tile.rs PatternImage::sample_bilinear_wrap)
float PatternImage::sampleBilinearWrap(float x0, float y0, float tx, float ty) const {
    if (width == 0 || height == 0 || data.empty()) return 1.0f;
    const size_t xa = (size_t)remEuclidI64((int64_t)x0, (int64_t)width);
    const size_t ya = (size_t)remEuclidI64((int64_t)y0, (int64_t)height);
    const size_t xb = (xa + 1 == width) ? 0 : xa + 1;
    const size_t yb = (ya + 1 == height) ? 0 : ya + 1;
    const size_t ra = ya * width, rb = yb * width;
    const float a = data[ra + xa] + (data[ra + xb] - data[ra + xa]) * tx;
    const float b = data[rb + xa] + (data[rb + xb] - data[rb + xa]) * tx;
    return a + (b - a) * ty;
}

// ===========================================================================
// BrushSettings helpers (after PhotoCraft crates/paint/src/brush.rs)
// ===========================================================================

const char* controlLabel(Control c) {
    static const char* NAMES[] = {
        "Off", "Fade", "Pen Pressure", "Pen Tilt", "Stylus Wheel", "Rotation", "Initial Direction", "Direction"
    };
    const int i = (int)c;
    return (i >= 0 && i < (int)Control::Count) ? NAMES[i] : "Off";
}

const char* maskModeLabel(MaskMode m) {
    static const char* NAMES[] = {
        "Multiply", "Subtract", "Darken", "Overlay", "Color Dodge",
        "Color Burn", "Linear Burn", "Hard Mix", "Linear Height", "Height"
    };
    const int i = (int)m;
    return (i >= 0 && i < (int)MaskMode::Count) ? NAMES[i] : "Multiply";
}

const char* patternStyleLabel(PatternStyle s) {
    static const char* NAMES[] = {"Noise", "Canvas", "Paper", "Dots"};
    const int i = (int)s;
    return (i >= 0 && i < (int)PatternStyle::Count) ? NAMES[i] : "Paper";
}

// after PhotoCraft (crates/paint/src/brush.rs Texture::level)
float Texture::level(float v) const {
    const float b = std::isfinite(brightness) ? std::clamp(brightness, -1.0f, 1.0f) * (150.0f / 255.0f) : 0.0f;
    const float c = std::isfinite(contrast) ? std::clamp(contrast, -1.0f, 1.0f) : 0.0f;
    float x = (c >= 0.0f) ? ((v + b - 0.5f) / std::max(1e-4f, 1.0f - c) + 0.5f)
                          : ((v - 0.5f) * (1.0f + c * 0.5f) + 0.5f + b);
    x = std::isfinite(x) ? std::clamp(x, 0.0f, 1.0f) : 0.5f;
    return invert ? (1.0f - x) : x;
}

// after PhotoCraft (crates/paint/src/brush.rs BrushSettings::resize_with_dual_brush)
void BrushSettings::resizeWithDualBrush(float newSize) {
    if (dualBrush.enabled && std::isfinite(size) && size > 0.0f && std::isfinite(newSize) && newSize > 0.0f) {
        const float scaled = dualBrush.size * (newSize / size);
        if (scaled > 0.0f) dualBrush.size = std::min(scaled, MAX_BRUSH_SIZE);
    }
    size = newSize;
}

// after PhotoCraft (crates/paint/src/brush.rs BrushSettings::bounded_for_render)
BrushSettings BrushSettings::boundedForRender() const {
    auto safeSize = [](float s) { return std::isfinite(s) ? std::clamp(s, 0.5f, MAX_BRUSH_SIZE) : 0.5f; };
    auto safeScatter = [](float a) { return std::isnan(a) ? 0.0f : std::clamp(a, 0.0f, MAX_SCATTER); };
    auto nanOr = [](float v, float d) { return std::isnan(v) ? d : v; };
    BrushSettings b = *this;
    b.size = safeSize(b.size);
    b.dualBrush.size = safeSize(b.dualBrush.size);
    b.scattering.scatter.jitter = safeScatter(b.scattering.scatter.jitter);
    b.dualBrush.scatter = safeScatter(b.dualBrush.scatter);
    b.opacity = nanOr(b.opacity, 1.0f);
    b.flow = nanOr(b.flow, 1.0f);
    b.hardness = nanOr(b.hardness, 1.0f);
    b.spacing = nanOr(b.spacing, 0.1f);
    b.dualBrush.hardness = nanOr(b.dualBrush.hardness, 1.0f);
    b.dualBrush.spacing = nanOr(b.dualBrush.spacing, 0.25f);
    return b;
}

// after PhotoCraft (crates/paint/src/brush.rs BrushSettings::with_protected_texture)
BrushSettings BrushSettings::withProtectedTexture(const BrushSettings& current) const {
    BrushSettings b = *this;
    if (current.protectTexture && current.texture.enabled && b.texture.enabled) {
        b.texture.pattern = current.texture.pattern;
        b.texture.scale = current.texture.scale;
        b.protectTexture = true;
    }
    return b;
}

// after PhotoCraft (crates/paint/src/brush.rs BrushSettings::picked_over)
BrushSettings BrushSettings::pickedOver(const BrushSettings& current) const {
    BrushSettings b = withProtectedTexture(current);
    b.smoothing = current.smoothing;
    const SectionLocks& l = current.locks;
    if (l.shapeDynamics) b.shapeDynamics = current.shapeDynamics;
    if (l.scattering) b.scattering = current.scattering;
    if (l.texture) b.texture = current.texture;
    if (l.dualBrush) b.dualBrush = current.dualBrush;
    if (l.colorDynamics) b.colorDynamics = current.colorDynamics;
    if (l.transfer) b.transfer = current.transfer;
    if (l.pose) b.pose = current.pose;
    if (l.noise) b.noise = current.noise;
    if (l.wetEdges) b.wetEdges = current.wetEdges;
    if (l.buildUp) {
        b.buildUp = current.buildUp;
        b.buildUpRate = current.buildUpRate;
    }
    if (l.protectTexture) b.protectTexture = current.protectTexture;
    b.locks = current.locks;
    return b;
}

// after PhotoCraft (crates/paint/src/brush.rs BrushPreset::picked_over)
BrushSettings BrushPreset::pickedOver(const BrushSettings& current) const {
    BrushSettings b = brush.pickedOver(current);
    if (!captures.size) b.resizeWithDualBrush(current.size);
    if (!captures.toolSettings) {
        b.blendMode = current.blendMode;
        b.opacity = current.opacity;
        b.flow = current.flow;
        b.pressureSize = current.pressureSize;
        b.pressureOpacity = current.pressureOpacity;
    }
    return b;
}

// ===========================================================================
// Procedural Textures & Sampled Tips (after PhotoCraft crates/paint/src/procedural.rs)
// ===========================================================================

namespace {

static float valueNoise(float x, float y, int32_t period, uint64_t salt) {
    const float x0 = std::floor(x), y0 = std::floor(y);
    const float tx = smoothF(x - x0), ty = smoothF(y - y0);
    const int32_t xi = (int32_t)x0, yi = (int32_t)y0;
    auto h = [&](int32_t i, int32_t j) { return hash2(remEuclidI32(i, period), remEuclidI32(j, period), salt); };
    const float a = h(xi, yi) + (h(xi + 1, yi) - h(xi, yi)) * tx;
    const float b = h(xi, yi + 1) + (h(xi + 1, yi + 1) - h(xi, yi + 1)) * tx;
    return a + (b - a) * ty;
}

static float fbmNoise(float x, float y, float size, int32_t cells, uint32_t octaves, uint64_t salt) {
    float sum = 0.0f, amp = 1.0f, norm = 0.0f;
    int32_t c = cells;
    for (uint32_t o = 0; o < octaves; ++o) {
        sum += valueNoise(x / size * (float)c, y / size * (float)c, c, salt + (uint64_t)o * 7919ULL) * amp;
        norm += amp;
        amp *= 0.5f;
        c *= 2;
    }
    return sum / norm;
}

static constexpr uint32_t MAX_PRIMITIVES = 4096;
static constexpr uint64_t MAX_TIP_WORK = 1ULL << 27;

static uint32_t clampPrimitives(uint32_t n, uint32_t count) {
    const uint64_t perPrim = std::max<uint64_t>(1, (uint64_t)n * (uint64_t)n);
    const uint64_t cap = std::min<uint64_t>(MAX_PRIMITIVES, MAX_TIP_WORK / perPrim);
    return (uint32_t)std::min<uint64_t>(count, cap);
}

} // namespace

// after PhotoCraft (crates/paint/src/procedural.rs pattern)
PatternImage proceduralPattern(PatternStyle style, uint32_t size, uint32_t seed) {
    const size_t n = std::clamp<uint32_t>(size, 8, 1024);
    const float s = (float)n;
    const uint64_t salt = (uint64_t)seed * 0x0100000001B3ULL + 17ULL;
    std::vector<float> data(n * n, 0.0f);
    for (size_t y = 0; y < n; ++y) {
        for (size_t x = 0; x < n; ++x) {
            const float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            float v = 0.5f;
            switch (style) {
            case PatternStyle::Noise:
                v = fbmNoise(fx, fy, s, 8, 4, salt);
                break;
            case PatternStyle::Paper: {
                const float base = fbmNoise(fx, fy, s, 16, 4, salt);
                const float grain = hash2((int32_t)x, (int32_t)y, salt ^ 0x55ULL);
                v = std::clamp((base - 0.5f) * 2.2f + 0.5f + (grain - 0.5f) * 0.35f, 0.0f, 1.0f);
                break;
            }
            case PatternStyle::Canvas: {
                const float period = 8.0f;
                const int32_t cx = (int32_t)std::floor(fx / period);
                const int32_t cy = (int32_t)std::floor(fy / period);
                const float u = fx / period - std::floor(fx / period);
                const float vv = fy / period - std::floor(fy / period);
                const float warp = std::sin(PI_F * u);
                const float weft = std::sin(PI_F * vv);
                const float top = ((cx + cy) % 2 == 0) ? warp : weft;
                v = std::clamp(0.25f + 0.65f * top + (hash2((int32_t)x, (int32_t)y, salt) - 0.5f) * 0.15f, 0.0f, 1.0f);
                break;
            }
            case PatternStyle::Dots: {
                const float period = 8.0f;
                const float u = (fx / period - std::floor(fx / period)) - 0.5f;
                const float vv = (fy / period - std::floor(fy / period)) - 0.5f;
                const float d = std::sqrt(u * u + vv * vv);
                v = 1.0f - smoothF(std::clamp((0.35f - d) / 0.1f + 0.5f, 0.0f, 1.0f));
                break;
            }
            default: break;
            }
            data[y * n + x] = v;
        }
    }
    return PatternImage{n, n, std::move(data)};
}

// after PhotoCraft (crates/paint/src/procedural.rs chalk_tip)
GrayTile chalkTip(uint32_t n, uint32_t seed) {
    const uint64_t salt = (uint64_t)seed + 101ULL;
    const float c = (float)n * 0.5f;
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
        const float r = std::sqrt(dx * dx + dy * dy) / c;
        const float ang = std::atan2(dy, dx);
        const float edge = 0.8f + 0.15f * valueNoise((ang + PI_F) * 3.0f, 0.5f, 19, salt);
        const float inside = std::clamp((edge - r) * 8.0f, 0.0f, 1.0f);
        const float grain = hash2((int32_t)x, (int32_t)y, salt);
        return inside * (grain < 0.2f ? 0.2f : (0.7f + 0.3f * grain));
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs spatter_tip)
GrayTile spatterTip(uint32_t n, uint32_t seed, uint32_t drops) {
    drops = clampPrimitives(n, drops);
    const uint64_t salt = (uint64_t)seed + 202ULL;
    const float s = (float)n;
    std::vector<std::array<float, 3>> blobs;
    blobs.reserve(drops);
    for (uint32_t i = 0; i < drops; ++i) {
        const float a = hash2((int32_t)i, 0, salt) * TAU_F;
        const float d = std::sqrt(hash2((int32_t)i, 1, salt)) * 0.38f * s;
        const float h2 = hash2((int32_t)i, 2, salt);
        const float r = (0.03f + 0.09f * h2 * h2) * s;
        blobs.push_back({s * 0.5f + std::cos(a) * d, s * 0.5f + std::sin(a) * d, r});
    }
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float px = (float)x + 0.5f, py = (float)y + 0.5f;
        float acc = 0.0f;
        for (const auto& b : blobs) {
            const float d = std::hypot(px - b[0], py - b[1]);
            acc = std::max(acc, std::clamp(b[2] + 0.5f - d, 0.0f, 1.0f));
        }
        return acc;
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs bristle_tip)
GrayTile bristleTip(uint32_t n, uint32_t seed) {
    const uint64_t salt = (uint64_t)seed + 303ULL;
    const float c = (float)n * 0.5f;
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float dx = ((float)x + 0.5f - c) / c, dy = ((float)y + 0.5f - c) / c;
        const float r = std::sqrt(dx * dx + (dy * 1.8f) * (dy * 1.8f));
        if (r > 1.0f) return 0.0f;
        const float hair = hash2(0, (int32_t)((float)y / 1.5f), salt);
        const float density = hair < 0.25f ? 0.0f : (0.5f + 0.5f * hair);
        const float r2 = r * r;
        return density * (1.0f - r2 * r2);
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs charcoal_tip)
GrayTile charcoalTip(uint32_t n, uint32_t seed) {
    const uint64_t salt = (uint64_t)seed + 404ULL;
    const float c = (float)n * 0.5f;
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float dx = ((float)x + 0.5f - c) / c, dy = ((float)y + 0.5f - c) / c;
        const float r = std::sqrt(dx * dx + (dy * 1.6f) * (dy * 1.6f));
        const float edge = 0.85f + 0.15f * valueNoise(dx * 6.0f + 9.0f, dy * 6.0f + 9.0f, 64, salt);
        if (r > edge) return 0.0f;
        const float row = hash2(0, (int32_t)y, salt);
        const float along = valueNoise((float)x / 6.0f, (float)y / 1.5f, 1 << 12, salt ^ 0x77ULL);
        const float grit = hash2((int32_t)x, (int32_t)y, salt ^ 0x13ULL);
        const float v = (0.35f + 0.65f * row) * (0.4f + 0.6f * along) * (grit < 0.15f ? 0.2f : 1.0f);
        return v * std::clamp((edge - r) * 6.0f, 0.0f, 1.0f);
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs leaf_tip)
GrayTile leafTip(uint32_t n) {
    const float c = (float)n * 0.5f;
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float u = ((float)x + 0.5f - c) / c, v = ((float)y + 0.5f - c) / c;
        const float t = std::clamp((u + 1.0f) * 0.5f, 0.0f, 1.0f);
        const float half = 0.42f * std::sin(PI_F * t) * (1.0f - 0.25f * t);
        const float inside = std::clamp((half - std::fabs(v)) * c, 0.0f, 1.0f);
        const float rib = 1.0f - 0.45f * (1.0f - std::clamp(std::fabs(v) * c / 1.2f, 0.0f, 1.0f));
        const float fv = u * 7.0f - std::fabs(v) * 5.0f;
        const float frac = fv - std::floor(fv);
        const float veins = 1.0f - 0.2f * (1.0f - std::clamp(std::fabs(frac - 0.5f) * 8.0f, 0.0f, 1.0f));
        const float stem = (u < -0.75f && std::fabs(v) * c < 0.9f) ? 1.0f : 0.0f;
        return std::max(inside * rib * veins, stem);
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs grass_tip)
GrayTile grassTip(uint32_t n, uint32_t seed, uint32_t blades) {
    blades = clampPrimitives(n, blades);
    const uint64_t salt = (uint64_t)seed + 505ULL;
    const float s = (float)n;
    std::vector<std::array<float, 4>> bl;
    bl.reserve(blades);
    for (uint32_t i = 0; i < blades; ++i) {
        const float base = (0.3f + 0.4f * hash2((int32_t)i, 0, salt)) * s;
        const float height = (0.55f + 0.42f * hash2((int32_t)i, 1, salt)) * s;
        const float lean = (hash2((int32_t)i, 2, salt) - 0.5f) * 0.9f;
        const float width = (0.025f + 0.025f * hash2((int32_t)i, 3, salt)) * s;
        bl.push_back({base, height, lean, width});
    }
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float px = (float)x + 0.5f, py = (float)y + 0.5f;
        const float up = s - py;
        float acc = 0.0f;
        for (const auto& b : bl) {
            if (up < 0.0f || up > b[1]) continue;
            const float t = up / b[1];
            const float cx = b[0] + b[2] * b[1] * t * t;
            const float w = b[3] * (1.0f - t) + 0.3f;
            acc = std::max(acc, std::clamp(w - std::fabs(px - cx), 0.0f, 1.0f));
        }
        return acc;
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs sponge_tip)
GrayTile spongeTip(uint32_t n, uint32_t seed) {
    const uint64_t salt = (uint64_t)seed + 606ULL;
    const float c = (float)n * 0.5f;
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
        const float r = std::sqrt(dx * dx + dy * dy) / c;
        const float edge = 0.78f + 0.2f * valueNoise((std::atan2(dy, dx) + PI_F) * 2.5f, 0.5f, 16, salt);
        const float disc = std::clamp((edge - r) * 6.0f, 0.0f, 1.0f);
        const float pores = fbmNoise((float)x, (float)y, (float)n, 6, 3, salt);
        return disc * std::clamp((pores - 0.42f) * 6.0f, 0.0f, 1.0f);
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs star_tip)
GrayTile starTip(uint32_t n) {
    const float c = (float)n * 0.5f;
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float u = std::fabs(((float)x + 0.5f - c) / c);
        const float v = std::fabs(((float)y + 0.5f - c) / c);
        auto ray = [](float a, float b) {
            return std::max(0.0f, (1.0f - a) * (1.0f - std::min(1.0f, b / (0.08f * (1.0f - a) + 0.005f))));
        };
        const float gl = std::max(0.0f, 1.0f - std::sqrt(u * u + v * v) * 2.5f);
        return std::min(1.0f, std::max({ray(u, v), ray(v, u), gl * gl}));
    });
}

// after PhotoCraft (crates/paint/src/procedural.rs rake_tip)
GrayTile rakeTip(uint32_t n, uint32_t seed, uint32_t bristles) {
    const uint64_t salt = (uint64_t)seed + 707ULL;
    const float s = (float)n;
    const uint32_t k = std::max<uint32_t>(1, clampPrimitives(n, bristles));
    std::vector<std::array<float, 3>> dots;
    dots.reserve(k);
    for (uint32_t i = 0; i < k; ++i) {
        const float x = s * ((float)i + 0.5f) / (float)k;
        const float y = s * 0.5f + (hash2((int32_t)i, 0, salt) - 0.5f) * s * 0.08f;
        const float r = s / (float)k * (0.22f + 0.18f * hash2((int32_t)i, 1, salt));
        dots.push_back({x, y, r});
    }
    return GrayTile::fromFn(n, n, [&](uint32_t x, uint32_t y) {
        const float px = (float)x + 0.5f, py = (float)y + 0.5f;
        float acc = 0.0f;
        for (const auto& d : dots) {
            const float dist = std::hypot(px - d[0], py - d[1]);
            acc = std::max(acc, std::clamp(d[2] + 0.5f - dist, 0.0f, 1.0f) * 0.9f);
        }
        return acc;
    });
}

// ===========================================================================
// Built-in Presets (after PhotoCraft crates/paint/src/presets.rs)
// ===========================================================================

const char* const BUILTIN_GROUPS[4] = {"General", "Dry Media", "Wet Media", "Special Effects"};

// after PhotoCraft (crates/paint/src/presets.rs builtin)
std::vector<BrushPreset> builtinPresets() {
    BrushSettings base;
    base.pressureSize = false;
    base.spacing = 0.25f;

    auto mk = [](const char* group, const char* name, BrushSettings b) {
        BrushPreset p;
        p.name = name;
        p.brush = std::move(b);
        p.builtin = true;
        p.group = group;
        return p;
    };
    auto pressure = []() { return Dynamic::controlled(Control::PenPressure); };
    auto pressureMin = [&](float mn) { Dynamic d = pressure(); d.minimum = mn; return d; };
    auto sizeDyn = [](Dynamic d) { ShapeDynamics sd; sd.enabled = true; sd.size = d; return sd; };
    auto transfer = [](Dynamic op, Dynamic fl) { Transfer tr; tr.enabled = true; tr.opacity = op; tr.flow = fl; return tr; };
    auto paper = [](uint32_t seed, float depth, uint32_t sz = 128) {
        Texture t; t.enabled = true; t.pattern = BrushPattern::procedural(PatternStyle::Paper, sz, seed); t.depth = depth; return t;
    };

    std::vector<BrushPreset> v;
    v.reserve(36);

    // ---- General (12) ----
    BrushSettings hardRound = base; hardRound.spacing = 0.05f;
    { BrushSettings b = hardRound; b.size = 30.0f; b.hardness = 1.0f; v.push_back(mk("General", "Hard Round", b)); }
    { BrushSettings b = base; b.size = 45.0f; b.hardness = 0.0f; v.push_back(mk("General", "Soft Round", b)); }
    { BrushSettings b = hardRound; b.size = 5.0f; b.hardness = 1.0f; v.push_back(mk("General", "Hard Round Fine", b)); }
    { BrushSettings b = base; b.size = 300.0f; b.hardness = 0.0f; b.spacing = 0.15f; v.push_back(mk("General", "Soft Round Large", b)); }
    { BrushSettings b = hardRound; b.size = 30.0f; b.hardness = 1.0f; b.shapeDynamics = sizeDyn(pressure()); v.push_back(mk("General", "Hard Round Pressure Size", b)); }
    { BrushSettings b = base; b.size = 45.0f; b.hardness = 0.0f; b.shapeDynamics = sizeDyn(pressure()); v.push_back(mk("General", "Soft Round Pressure Size", b)); }
    { BrushSettings b = hardRound; b.size = 30.0f; b.hardness = 1.0f; b.transfer = transfer(pressure(), Dynamic{}); v.push_back(mk("General", "Hard Round Pressure Opacity", b)); }
    { BrushSettings b = base; b.size = 45.0f; b.hardness = 0.0f; b.transfer = transfer(pressure(), Dynamic{}); v.push_back(mk("General", "Soft Round Pressure Opacity", b)); }
    { BrushSettings b = hardRound; b.size = 30.0f; b.hardness = 0.9f; b.transfer = transfer(pressure(), pressureMin(0.2f)); v.push_back(mk("General", "Hard Round Pressure Opacity and Flow", b)); }
    { BrushSettings b = base; b.size = 80.0f; b.hardness = 0.0f; b.flow = 0.1f; b.spacing = 0.1f; b.buildUp = true; b.buildUpRate = 25.0f; v.push_back(mk("General", "Airbrush Soft", b)); }
    { BrushSettings b = base; b.size = 120.0f; b.hardness = 0.0f; b.flow = 0.15f; b.spacing = 0.1f; b.buildUp = true; b.buildUpRate = 30.0f; b.transfer = transfer(Dynamic{}, pressure()); v.push_back(mk("General", "Airbrush Pressure Flow", b)); }
    { BrushSettings b = base; b.size = 28.0f; b.hardness = 1.0f; b.roundness = 0.2f; b.angle = 45.0f; b.spacing = 0.05f; v.push_back(mk("General", "Calligraphy Flat", b)); }

    // ---- Dry Media (8) ----
    { BrushSettings b = base; b.size = 3.0f; b.hardness = 1.0f; b.aliased = true; b.spacing = 0.1f; v.push_back(mk("Dry Media", "Hard Pencil", b)); }
    {
        BrushSettings b = base; b.size = 6.0f; b.hardness = 0.6f; b.spacing = 0.08f;
        b.shapeDynamics = sizeDyn(pressureMin(0.4f));
        b.transfer = transfer(pressureMin(0.15f), Dynamic{});
        b.texture = paper(21, 0.8f); b.texture.scale = 0.5f;
        v.push_back(mk("Dry Media", "Soft Pencil", b));
    }
    {
        BrushSettings b = base; b.size = 40.0f; b.tip = TipShape::fromTile(chalkTip(64, 7)); b.spacing = 0.2f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::withJitter(1.0f); b.shapeDynamics.size = Dynamic::withJitter(0.15f);
        b.texture = paper(3, 0.6f);
        v.push_back(mk("Dry Media", "Chalk", b));
    }
    {
        BrushSettings b = base; b.size = 45.0f; b.tip = TipShape::fromTile(charcoalTip(64, 4)); b.spacing = 0.12f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.size = pressureMin(0.5f); b.shapeDynamics.angle = Dynamic::controlled(Control::Direction);
        b.transfer = transfer(pressureMin(0.3f), Dynamic{});
        b.texture = paper(5, 0.7f); b.texture.mode = MaskMode::Subtract; b.texture.invert = true;
        v.push_back(mk("Dry Media", "Charcoal", b));
    }
    {
        BrushSettings b = base; b.size = 50.0f; b.tip = TipShape::fromTile(chalkTip(64, 31)); b.spacing = 0.15f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::withJitter(1.0f);
        b.shapeDynamics.roundness.jitter = 0.3f; b.shapeDynamics.roundness.minimum = 0.5f;
        b.scattering.enabled = true; b.scattering.scatter = Dynamic::withJitter(0.25f);
        b.texture.enabled = true; b.texture.pattern = BrushPattern::procedural(PatternStyle::Canvas, 64, 2);
        b.texture.depth = 0.55f; b.texture.mode = MaskMode::Subtract; b.texture.invert = true;
        v.push_back(mk("Dry Media", "Pastel", b));
    }
    {
        BrushSettings b = base; b.size = 22.0f; b.hardness = 0.85f; b.roundness = 0.7f; b.spacing = 0.08f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::controlled(Control::Direction);
        b.texture = paper(17, 0.9f); b.texture.eachTip = true; b.texture.mode = MaskMode::HardMix;
        b.texture.depthJitter = Dynamic::withJitter(0.3f);
        v.push_back(mk("Dry Media", "Wax Crayon", b));
    }
    {
        BrushSettings b = base; b.size = 50.0f; b.tip = TipShape::fromTile(bristleTip(64, 5)); b.spacing = 0.04f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::controlled(Control::Direction);
        b.transfer.enabled = true; b.transfer.flow.control = Control::Fade; b.transfer.flow.fadeSteps = 400; b.transfer.flow.minimum = 0.1f;
        v.push_back(mk("Dry Media", "Dry Bristle", b));
    }
    {
        BrushSettings b = base; b.size = 60.0f; b.tip = TipShape::fromTile(rakeTip(64, 3, 7)); b.spacing = 0.03f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::controlled(Control::Direction);
        b.transfer = transfer(pressureMin(0.25f), Dynamic{});
        v.push_back(mk("Dry Media", "Rake", b));
    }

    // ---- Wet Media (6) ----
    {
        BrushSettings b = base; b.size = 60.0f; b.hardness = 0.3f; b.wetEdges = true;
        b.texture = paper(9, 0.35f, 256); b.texture.scale = 1.5f;
        v.push_back(mk("Wet Media", "Watercolor Wet Edges", b));
    }
    {
        BrushSettings b = base; b.size = 140.0f; b.hardness = 0.0f; b.flow = 0.35f; b.spacing = 0.12f; b.wetEdges = true;
        b.shapeDynamics = sizeDyn(pressureMin(0.35f));
        Dynamic fl = pressure(); fl.jitter = 0.2f;
        b.transfer = transfer(Dynamic{}, fl);
        b.texture = paper(13, 0.25f, 256); b.texture.scale = 2.0f;
        v.push_back(mk("Wet Media", "Watercolor Wash", b));
    }
    {
        BrushSettings b = base; b.size = 8.0f; b.hardness = 1.0f; b.spacing = 0.05f;
        b.shapeDynamics = sizeDyn(pressureMin(0.15f));
        b.smoothing.amount = 0.35f;
        v.push_back(mk("Wet Media", "Ink Pen", b));
    }
    {
        BrushSettings b = base; b.size = 70.0f; b.tip = TipShape::fromTile(bristleTip(64, 41)); b.spacing = 0.03f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::controlled(Control::Direction); b.shapeDynamics.size = pressureMin(0.6f);
        b.colorDynamics.enabled = true; b.colorDynamics.perTip = false; b.colorDynamics.fgBg = Dynamic::withJitter(0.15f); b.colorDynamics.brightnessJitter = 0.05f;
        b.texture.enabled = true; b.texture.pattern = BrushPattern::procedural(PatternStyle::Canvas, 64, 4); b.texture.depth = 0.3f;
        v.push_back(mk("Wet Media", "Oil Bristle", b));
    }
    {
        BrushSettings b = base; b.size = 40.0f; b.hardness = 0.9f; b.roundness = 0.35f; b.spacing = 0.05f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::controlled(Control::Direction);
        Dynamic fl; fl.control = Control::Fade; fl.fadeSteps = 600; fl.minimum = 0.35f;
        b.transfer = transfer(Dynamic{}, fl);
        v.push_back(mk("Wet Media", "Gouache Flat", b));
    }
    {
        BrushSettings b = base; b.size = 70.0f; b.tip = TipShape::fromTile(spongeTip(96, 8)); b.spacing = 0.3f; b.flow = 0.6f; b.wetEdges = true;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::withJitter(1.0f); b.shapeDynamics.size = Dynamic::withJitter(0.2f);
        v.push_back(mk("Wet Media", "Ink Wash Sponge", b));
    }

    // ---- Special Effects (10) ----
    {
        BrushSettings b = base; b.size = 60.0f; b.tip = TipShape::fromTile(spatterTip(64, 11, 14)); b.spacing = 0.6f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.size.jitter = 0.6f; b.shapeDynamics.size.minimum = 0.2f;
        b.shapeDynamics.angle = Dynamic::withJitter(1.0f); b.shapeDynamics.flipXJitter = true; b.shapeDynamics.flipYJitter = true;
        b.scattering.enabled = true; b.scattering.scatter = Dynamic::withJitter(1.5f); b.scattering.bothAxes = true; b.scattering.count = 2; b.scattering.countJitter = Dynamic::withJitter(0.5f);
        v.push_back(mk("Special Effects", "Spatter", b));
    }
    {
        BrushSettings b = base; b.size = 40.0f; b.tip = TipShape::fromTile(spatterTip(64, 77, 40)); b.spacing = 0.5f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::withJitter(1.0f); b.shapeDynamics.flipXJitter = true;
        b.scattering.enabled = true; b.scattering.scatter = Dynamic::withJitter(0.6f); b.scattering.bothAxes = true;
        b.transfer = transfer(pressure(), Dynamic{});
        v.push_back(mk("Special Effects", "Stipple", b));
    }
    {
        BrushSettings b = base; b.size = 24.0f; b.hardness = 1.0f; b.roundness = 0.5f; b.spacing = 1.2f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::withJitter(1.0f); b.shapeDynamics.size = Dynamic::withJitter(0.5f);
        b.scattering.enabled = true; b.scattering.scatter = Dynamic::withJitter(3.0f); b.scattering.bothAxes = true; b.scattering.count = 3;
        b.colorDynamics.enabled = true; b.colorDynamics.perTip = true; b.colorDynamics.hueJitter = 1.0f; b.colorDynamics.saturationJitter = 0.2f; b.colorDynamics.purity = 0.5f;
        v.push_back(mk("Special Effects", "Confetti", b));
    }
    {
        BrushSettings b = base; b.size = 50.0f; b.tip = TipShape::fromTile(leafTip(64)); b.spacing = 0.35f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.size.jitter = 0.5f; b.shapeDynamics.size.minimum = 0.3f;
        b.shapeDynamics.angle = Dynamic::withJitter(1.0f); b.shapeDynamics.roundness.jitter = 0.4f; b.shapeDynamics.roundness.minimum = 0.4f;
        b.shapeDynamics.flipYJitter = true;
        b.scattering.enabled = true; b.scattering.scatter = Dynamic::withJitter(1.2f); b.scattering.bothAxes = true; b.scattering.count = 2; b.scattering.countJitter = Dynamic::withJitter(0.5f);
        b.colorDynamics.enabled = true; b.colorDynamics.perTip = true; b.colorDynamics.fgBg = Dynamic::withJitter(0.6f); b.colorDynamics.hueJitter = 0.04f; b.colorDynamics.brightnessJitter = 0.12f;
        v.push_back(mk("Special Effects", "Foliage", b));
    }
    {
        BrushSettings b = base; b.size = 70.0f; b.tip = TipShape::fromTile(grassTip(96, 6, 11)); b.spacing = 0.25f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.size = pressureMin(0.4f); b.shapeDynamics.size.jitter = 0.4f;
        b.shapeDynamics.angle = Dynamic::withJitter(0.06f); b.shapeDynamics.flipXJitter = true;
        b.scattering.enabled = true; b.scattering.scatter = Dynamic::withJitter(0.3f);
        b.colorDynamics.enabled = true; b.colorDynamics.perTip = true; b.colorDynamics.fgBg = Dynamic::withJitter(0.7f); b.colorDynamics.hueJitter = 0.03f;
        v.push_back(mk("Special Effects", "Grass", b));
    }
    {
        BrushSettings b = base; b.size = 40.0f; b.tip = TipShape::fromTile(starTip(64)); b.spacing = 1.5f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.size.jitter = 0.8f; b.shapeDynamics.size.minimum = 0.15f;
        b.scattering.enabled = true; b.scattering.scatter = Dynamic::withJitter(2.5f); b.scattering.bothAxes = true;
        b.transfer = transfer(Dynamic::withJitter(0.5f), Dynamic{});
        v.push_back(mk("Special Effects", "Sparkle", b));
    }
    {
        BrushSettings b = base; b.size = 60.0f; b.tip = TipShape::fromTile(spongeTip(64, 19)); b.spacing = 0.45f;
        b.shapeDynamics.enabled = true; b.shapeDynamics.angle = Dynamic::withJitter(1.0f);
        b.transfer = transfer(Dynamic::withJitter(0.3f), Dynamic{});
        v.push_back(mk("Special Effects", "Sponge Texture", b));
    }
    {
        BrushSettings b = base; b.size = 50.0f; b.hardness = 0.8f;
        b.texture.enabled = true; b.texture.pattern = BrushPattern::procedural(PatternStyle::Canvas, 64, 1);
        b.texture.mode = MaskMode::Subtract; b.texture.invert = true; b.texture.depth = 0.7f;
        v.push_back(mk("Special Effects", "Canvas Texture", b));
    }
    {
        BrushSettings b = base; b.size = 80.0f; b.hardness = 0.5f;
        b.texture.enabled = true; b.texture.pattern = BrushPattern::procedural(PatternStyle::Dots, 64, 1);
        b.texture.mode = MaskMode::HardMix; b.texture.depth = 1.0f;
        v.push_back(mk("Special Effects", "Halftone Dots", b));
    }
    {
        BrushSettings b = base; b.size = 50.0f; b.hardness = 0.6f; b.noise = true;
        b.dualBrush.enabled = true; b.dualBrush.tip = TipShape::fromTile(spatterTip(48, 23, 20));
        b.dualBrush.size = 30.0f; b.dualBrush.spacing = 0.3f; b.dualBrush.scatter = 1.0f;
        b.dualBrush.bothAxes = true; b.dualBrush.count = 2; b.dualBrush.flip = true;
        v.push_back(mk("Special Effects", "Dual Grain", b));
    }

    return v;
}

const BrushPreset* findPreset(const std::vector<BrushPreset>& presets, const std::string& name) {
    auto eqI = [](const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
        return true;
    };
    for (const auto& p : presets) if (eqI(p.name, name)) return &p;
    return nullptr;
}

// ===========================================================================
// Photoshop Round Tip Profile (after PhotoCraft crates/paint/src/lib.rs)
// ===========================================================================

static constexpr float TIP_SHAPE_TBL[11][2] = {
    {0.00f, 0.664f}, {0.14f, 0.58f}, {0.28f, 0.50f}, {0.40f, 0.44f}, {0.52f, 0.36f},
    {0.63f, 0.29f},  {0.70f, 0.24f}, {0.78f, 0.19f}, {0.84f, 0.15f}, {0.89f, 0.11f}, {1.00f, 0.0f}
};
static constexpr float TIP_EDGE_PX = 1.2f;

// after PhotoCraft (crates/paint/src/lib.rs tip_shape)
std::pair<float, float> tipShape(float radius, float hardness) {
    const float h = (std::isnan(hardness) ? 0.0f : std::clamp(hardness, 0.0f, 1.0f)) * 10.0f;
    const int i = std::min(9, (int)std::floor(h));
    const float t = h - (float)i;
    const float r0 = TIP_SHAPE_TBL[i][0] + (TIP_SHAPE_TBL[i + 1][0] - TIP_SHAPE_TBL[i][0]) * t;
    const float s = TIP_SHAPE_TBL[i][1] + (TIP_SHAPE_TBL[i + 1][1] - TIP_SHAPE_TBL[i][1]) * t;
    const float rad = std::isfinite(radius) ? std::max(0.0f, radius) : 0.0f;
    const float edge = std::max(0.25f, std::min(TIP_EDGE_PX, 0.3f * rad));
    return {std::max(0.0f, std::min(r0 * rad, rad - edge)), std::max(1e-3f, std::max(s * rad, edge))};
}

static inline float softExp(float u) {
    float g = std::clamp(1.0f - u / 64.0f, 0.0f, 1.0f);
    for (int i = 0; i < 6; ++i) g *= g;
    return g;
}

TipProfile TipProfile::make(float radius, float hardness) {
    const auto [core, sh] = tipShape(radius, hardness);
    return TipProfile{core, sh, core + 2.6f * sh};
}

float TipProfile::falloff(float d) const {
    if (d <= core) return 1.0f;
    const float x = (d - core) / shoulder;
    return softExp(x * x);
}

float TipProfile::coverage(float d) const {
    if (std::isnan(d) || d >= reach + 0.5f) return 0.0f;
    return falloff(d);
}

float tipFalloff(float d, float radius, float hardness) { return TipProfile::make(radius, hardness).falloff(d); }
float tipReach(float radius, float hardness) {
    const auto [r0, s] = tipShape(radius, hardness);
    return r0 + 2.6f * s;
}
float halfCoverageRadius(float radius, float hardness) {
    const auto [r0, s] = tipShape(radius, hardness);
    const float u = 64.0f * (1.0f - std::pow(0.5f, 1.0f / 64.0f));
    return r0 + s * std::sqrt(u);
}

// after PhotoCraft (crates/paint/src/render.rs grid_center, grid_square)
std::pair<float, float> gridCenter(double x, double y, float diameter) {
    const int64_t n = std::isfinite(diameter) ? (int64_t)std::max(1.0f, std::round(diameter)) : 1;
    auto snap = [&](double v) { return (n % 2 == 1) ? gridCell(v, 0.5) : std::round(v); };
    return {(float)snap(x), (float)snap(y)};
}

std::array<double, 4> gridSquare(double x, double y, float diameter) {
    const double n = std::isfinite(diameter) ? (double)std::clamp(std::round(diameter), 1.0f, 100000.0f) : 1.0;
    const auto [cx, cy] = gridCenter(x, y, (float)n);
    const double h = n * 0.5;
    return {(double)cx - h, (double)cy - h, (double)cx + h, (double)cy + h};
}

// ===========================================================================
// Dynamics: Smoother, PathWalker, DabBuilder, DualBuilder, DabGenerator
// (after PhotoCraft crates/paint/src/dynamics.rs)
// ===========================================================================

Dab Dab::round(double x, double y, float radius, float alpha) {
    Dab d;
    d.cx = x; d.cy = y; d.radius = radius; d.alpha = alpha;
    return d;
}

Smoother::Smoother(const Smoothing& cfg, float zoom)
    : cfg_(cfg), zoom_(std::max(0.01, (double)zoom)) {}

// after PhotoCraft (crates/paint/src/dynamics.rs Smoother::push)
void Smoother::push(const StrokePoint& p, std::vector<StrokePoint>& out) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
    const bool hadPrev = hasLast_;
    const StrokePoint prev = lastInput_;
    lastInput_ = p;
    hasLast_ = true;
    if (!active()) {
        out.push_back(p);
        return;
    }
    if (!hasPos_) {
        pos_ = p;
        hasPos_ = true;
        out.push_back(p);
        return;
    }
    const double amount = std::clamp((double)cfg_.amount, 0.0, 1.0);
    if (cfg_.pulledString) {
        double len = amount * MAX_STRING_PX;
        if (cfg_.adjustForZoom) len /= zoom_;
        const double dx = p.x - pos_.x, dy = p.y - pos_.y;
        const double d = std::hypot(dx, dy);
        if (d > len && d > 0.0) {
            const double k = (d - len) / d;
            pos_ = pullPt(pos_, p, k);
            out.push_back(pos_);
        }
        return;
    }
    const double a = 1.0 - std::min(amount, 0.95);
    const double dt = hadPrev ? (p.time - prev.time) : 0.0;
    const bool still = hadPrev && prev.x == p.x && prev.y == p.y;
    if (still && !cfg_.catchUp) return;
    size_t iters = 1;
    double step = a;
    if (dt > 0.0 && std::isfinite(dt)) {
        const double steps = dt / SMOOTHING_STEP_MS;
        const double it = std::clamp(std::ceil(steps), 1.0, 64.0);
        iters = (size_t)it;
        step = 1.0 - std::pow(1.0 - a, std::min(steps, 64.0) / it);
    }
    StrokePoint cur = pos_;
    for (size_t i = 0; i < iters; ++i) {
        cur = pullPt(cur, p, step);
        out.push_back(cur);
    }
    pos_ = cur;
}

bool Smoother::lagging() const {
    if (!active() || !cfg_.catchUp || cfg_.pulledString || !hasPos_ || !hasLast_) return false;
    return std::fabs(pos_.x - lastInput_.x) + std::fabs(pos_.y - lastInput_.y) > 0.01 ||
           poseDiffers(pos_, lastInput_, 1e-3f);
}

bool Smoother::stringPos(std::array<double, 2>& brushPos, std::array<double, 2>& pointerPos) const {
    if (!active() || !hasPos_ || !hasLast_) return false;
    if (pos_.x == lastInput_.x && pos_.y == lastInput_.y) return false;
    brushPos = {pos_.x, pos_.y};
    pointerPos = {lastInput_.x, lastInput_.y};
    return true;
}

void Smoother::finish(std::vector<StrokePoint>& out) {
    if (!active() || !cfg_.catchUpOnEnd || !hasPos_ || !hasLast_) return;
    if (pos_.x != lastInput_.x || pos_.y != lastInput_.y || poseDiffers(pos_, lastInput_, 0.0f)) {
        pos_ = lastInput_;
        out.push_back(lastInput_);
    }
}

std::vector<StrokePoint> smoothPoints(const Smoothing& cfg, float zoom, const std::vector<StrokePoint>& pts) {
    Smoother s(cfg, zoom);
    std::vector<StrokePoint> out;
    out.reserve(pts.size());
    for (const auto& p : pts) s.push(p, out);
    s.finish(out);
    return out;
}

static constexpr double MAX_GRID_STEPS = 1e7;
static constexpr double MAX_BRIDGE = 4.0;
static constexpr double MIN_SPEED_STEP = 0.5;
static constexpr size_t MAX_AIRBRUSH_DABS_PER_SEGMENT = 512;
static constexpr size_t MAX_DISTANCE_STEPS_PER_SEGMENT = 1u << 20;
static constexpr uint64_t MAX_STEPS_PER_STROKE = 1ULL << 21;

PathWalker::PathWalker(double buildUpIntervalMs) {
    if (buildUpIntervalMs > 0.0 && std::isfinite(buildUpIntervalMs)) {
        hasInterval_ = true;
        intervalMs_ = buildUpIntervalMs;
    }
}

void PathWalker::emit(const StrokePoint& pt, const std::function<void(const StepInput&)>& emitFn) {
    if (step_ >= MAX_STEPS_PER_STROKE) return;
    if (hasGrid_) {
        cellX_ = gridCell(pt.x, gridOffset_);
        cellY_ = gridCell(pt.y, gridOffset_);
        hasCell_ = true;
    }
    StepInput s;
    s.point = pt;
    s.direction = dir_;
    s.initialDirection = hasInitialDir_ ? initialDir_ : dir_;
    s.step = step_++;
    emitFn(s);
}

void PathWalker::emitFirst(const StrokePoint& pt, const std::function<void(const StepInput&)>& emitFn) {
    emit(pt, emitFn);
    if (hasInterval_) emit(pt, emitFn);
}

void PathWalker::bridge(const StrokePoint& q, const std::function<void(const StepInput&)>& emitFn) {
    if (!hasCell_) return;
    double x = cellX_, y = cellY_;
    if (std::max(std::fabs(q.x - x), std::fabs(q.y - y)) > MAX_BRIDGE) return;
    while (std::fabs(q.x - x) > 1.5 || std::fabs(q.y - y) > 1.5) {
        if (std::fabs(q.x - x) > 0.5) x += (q.x > x ? 1.0 : -1.0);
        if (std::fabs(q.y - y) > 0.5) y += (q.y > y ? 1.0 : -1.0);
        StrokePoint bp = q;
        bp.x = x; bp.y = y;
        emit(bp, emitFn);
    }
}

bool PathWalker::gridSteps(const StrokePoint& a, const StrokePoint& p, double offset,
                           const std::function<void(const StepInput&)>& emitFn) {
    const bool steep = std::fabs(p.y - a.y) > std::fabs(p.x - a.x) * (1.0 + 1e-9);
    const double am = steep ? a.y : a.x, an = steep ? a.x : a.y;
    const double pm = steep ? p.y : p.x, pn = steep ? p.x : p.y;
    const double m0 = gridCell(am, offset), m1 = gridCell(pm, offset);
    const double dm = pm - am, dn = pn - an;
    const double n = std::fabs(m1 - m0);
    if (!std::isfinite(n) || !std::isfinite(dn) || n > MAX_GRID_STEPS || dm == 0.0) return false;
    const double sgn = (m1 >= m0) ? 1.0 : -1.0;
    for (uint64_t i = 1; i <= (uint64_t)n; ++i) {
        const double c = m0 + sgn * (double)i;
        const double t = (c - am) / dm;
        StrokePoint q = lerpPt(a, p, std::clamp(t, 0.0, 1.0));
        const double cn = gridCell(an + dn * t, offset);
        if (steep) { q.x = cn; q.y = c; } else { q.x = c; q.y = cn; }
        bridge(q, emitFn);
        emit(q, emitFn);
    }
    return true;
}

// after PhotoCraft (crates/paint/src/dynamics.rs PathWalker::push)
void PathWalker::push(const StrokePoint& p, const std::function<double(const StrokePoint&)>& stepLen,
                      const std::function<void(const StepInput&)>& emitFn) {
    if (!hasLast_) {
        last_ = p; hasLast_ = true;
        pendingFirst_ = p; hasPendingFirst_ = true;
        nextAt_ = stepLen(p);
        return;
    }
    const StrokePoint a = last_;
    const double dx = p.x - a.x, dy = p.y - a.y;
    const double len = std::hypot(dx, dy);
    if (len > 1e-9) {
        dir_ = (float)std::atan2(-dy, dx);
        if (!hasInitialDir_) { initialDir_ = dir_; hasInitialDir_ = true; }
    }
    if (hasPendingFirst_) {
        hasPendingFirst_ = false;
        emitFirst(pendingFirst_, emitFn);
    }
    if (len > 1e-9) {
        const double dt = p.time - a.time;
        if (!hasSpeed_ || !(dt > 0.0 && std::isfinite(dt))) {
            if (!hasGrid_ || !gridSteps(a, p, gridOffset_, emitFn)) {
                size_t emitted = 0;
                while (nextAt_ <= len + 1e-9 && emitted < MAX_DISTANCE_STEPS_PER_SEGMENT && step_ < MAX_STEPS_PER_STROKE) {
                    const StrokePoint q = lerpPt(a, p, std::min(1.0, nextAt_ / len));
                    emit(q, emitFn);
                    nextAt_ += std::max(0.25, stepLen(q));
                    ++emitted;
                }
                const bool cutShort = (emitted == MAX_DISTANCE_STEPS_PER_SEGMENT && nextAt_ <= len + 1e-9);
                nextAt_ = cutShort ? std::max(0.25, stepLen(p)) : (nextAt_ - len);
            }
        } else {
            speedAcc_ += dt;
            const size_t maxN = (size_t)std::max(1.0, std::ceil(len / MIN_SPEED_STEP));
            size_t n = 0;
            while (speedAcc_ >= speedInterval_ && n < maxN && step_ < MAX_STEPS_PER_STROKE) {
                speedAcc_ -= speedInterval_;
                const double f = std::clamp((dt - speedAcc_) / dt, 0.0, 1.0);
                emit(lerpPt(a, p, f), emitFn);
                ++n;
            }
            if (n == maxN) speedAcc_ = remEuclidD(speedAcc_, speedInterval_);
        }
    }
    if (hasInterval_) {
        const double dt = p.time - a.time;
        if (dt > 0.0 && std::isfinite(dt)) {
            if (dt > intervalMs_ * (double)MAX_AIRBRUSH_DABS_PER_SEGMENT) {
                timeAcc_ = 0.0;
                emit(p, emitFn);
                last_ = p;
                return;
            }
            timeAcc_ += dt;
            size_t n = 0;
            while (timeAcc_ >= intervalMs_ && n < MAX_AIRBRUSH_DABS_PER_SEGMENT) {
                timeAcc_ -= intervalMs_;
                const double f = std::clamp((dt - timeAcc_) / dt, 0.0, 1.0);
                emit(lerpPt(a, p, f), emitFn);
                ++n;
            }
        }
    }
    last_ = p;
}

void PathWalker::finish(const std::function<void(const StepInput&)>& emitFn) {
    if (hasPendingFirst_) {
        hasPendingFirst_ = false;
        emitFirst(pendingFirst_, emitFn);
    }
}

// after PhotoCraft (crates/paint/src/dynamics.rs control_value, dynamic_value, control_angle)
float controlValue(Control c, uint32_t fadeSteps, const StepInput& s) {
    const StrokePoint& p = s.point;
    switch (c) {
    case Control::Off:
    case Control::InitialDirection:
    case Control::Direction: return 1.0f;
    case Control::Fade: return 1.0f - std::min(1.0f, (float)s.step / (float)std::max<uint32_t>(1, fadeSteps));
    case Control::PenPressure: return std::clamp(p.pressure, 0.0f, 1.0f);
    case Control::PenTilt: return 1.0f - std::clamp(std::hypot(p.tiltX, p.tiltY) / 90.0f, 0.0f, 1.0f);
    case Control::StylusWheel: return std::clamp(p.wheel, 0.0f, 1.0f);
    case Control::Rotation: return remEuclidF(p.rotation, 360.0f) / 360.0f;
    default: return 1.0f;
    }
}

float dynamicValue(const Dynamic& d, const StepInput& s) {
    const float v = controlValue(d.control, d.fadeSteps, s);
    if (d.control == Control::Off || d.control == Control::InitialDirection || d.control == Control::Direction) return v;
    return d.curve.eval(v);
}

float controlAngle(Control c, uint32_t fadeSteps, const StepInput& s) {
    const StrokePoint& p = s.point;
    switch (c) {
    case Control::Off: return 0.0f;
    case Control::Fade: return 360.0f * std::min(1.0f, (float)s.step / (float)std::max<uint32_t>(1, fadeSteps));
    case Control::PenPressure: return 360.0f * std::clamp(p.pressure, 0.0f, 1.0f);
    case Control::PenTilt: return (p.tiltX == 0.0f && p.tiltY == 0.0f) ? 0.0f : (std::atan2(-p.tiltY, p.tiltX) * 180.0f / PI_F);
    case Control::StylusWheel: return 360.0f * std::clamp(p.wheel, 0.0f, 1.0f);
    case Control::Rotation: return p.rotation;
    case Control::InitialDirection: return s.initialDirection * 180.0f / PI_F;
    case Control::Direction: return s.direction * 180.0f / PI_F;
    default: return 0.0f;
    }
}

// after PhotoCraft (crates/paint/src/dynamics.rs dynamic_color)
std::array<float, 4> dynamicColor(const BrushSettings& b, const StepInput& s, uint64_t seed, uint64_t index) {
    const ColorDynamics& cd = b.colorDynamics;
    const auto& fg = b.color;
    const auto& bg = b.background;
    const float base = (cd.fgBg.control != Control::Off) ? (1.0f - dynamicValue(cd.fgBg, s)) : 0.0f;
    const float t = std::clamp(base + (1.0f - base) * std::clamp(cd.fgBg.jitter, 0.0f, 1.0f) * rand01(seed, index, Stream::FG_BG), 0.0f, 1.0f);
    const std::array<float, 3> rgb = {
        fg[0] + (bg[0] - fg[0]) * t,
        fg[1] + (bg[1] - fg[1]) * t,
        fg[2] + (bg[2] - fg[2]) * t
    };
    auto hsv = rgbToHsv(rgb);
    hsv[0] += randSigned(seed, index, Stream::HUE) * std::clamp(cd.hueJitter, 0.0f, 1.0f) * 0.5f;
    hsv[1] = std::clamp(hsv[1] + randSigned(seed, index, Stream::SAT) * std::clamp(cd.saturationJitter, 0.0f, 1.0f), 0.0f, 1.0f);
    const float pu = std::clamp(cd.purity, -1.0f, 1.0f);
    hsv[1] = (pu >= 0.0f) ? (hsv[1] + (1.0f - hsv[1]) * pu) : (hsv[1] * (1.0f + pu));
    hsv[2] = std::clamp(hsv[2] + randSigned(seed, index, Stream::BRIGHT) * std::clamp(cd.brightnessJitter, 0.0f, 1.0f), 0.0f, 1.0f);
    const auto o = hsvToRgb(hsv[0], hsv[1], hsv[2]);
    return {o[0], o[1], o[2], fg[3] + (bg[3] - fg[3]) * t};
}

// after PhotoCraft (crates/paint/src/dynamics.rs base_diameter)
float baseDiameter(const BrushSettings& b, const StepInput& s) {
    float f = 1.0f;
    if (b.shapeDynamics.enabled && b.shapeDynamics.size.control != Control::Off) {
        const float mn = std::clamp(b.shapeDynamics.size.minimum, 0.0f, 1.0f);
        f = mn + (1.0f - mn) * dynamicValue(b.shapeDynamics.size, s);
    } else if (b.pressureSize) {
        f = std::clamp(s.point.pressure, 0.0f, 1.0f);
    }
    return b.size * f;
}

StrokePoint applyPose(const BrushSettings& b, StrokePoint p) {
    if (b.pose.enabled) {
        if (b.pose.overrideTiltX) p.tiltX = b.pose.tiltX;
        if (b.pose.overrideTiltY) p.tiltY = b.pose.tiltY;
        if (b.pose.overrideRotation) p.rotation = b.pose.rotation;
        if (b.pose.overridePressure) p.pressure = b.pose.pressure;
    }
    return p;
}

// after PhotoCraft (crates/paint/src/dynamics.rs DabGenerator)
DabGenerator::DabGenerator(const BrushSettings& brush, float zoom)
    : brush_(brush.boundedForRender()),
      smoother_(brush_.smoothing, zoom),
      walker_(brush_.buildUp ? (1000.0 / (double)std::clamp(brush_.buildUpRate, 0.1f, 1000.0f)) : 0.0),
      hasDual_(brush_.dualBrush.enabled),
      dualWalker_(0.0) {
    if (!brush_.spacingEnabled) walker_.setSpeedSpacing(SPEED_SPACING_MS);
    if (brush_.aliased && brush_.size * std::max(0.01f, brush_.spacing) <= 1.0f) {
        walker_.setPixelGrid((double)gridCenter(0.0, 0.0, brush_.size).first);
    }
}

bool DabGenerator::wantsTime() const { return walker_.hasAirbrush() || smoother_.lagging(); }
bool DabGenerator::smoothingString(std::array<double, 2>& bPos, std::array<double, 2>& pPos) const {
    return smoother_.stringPos(bPos, pPos);
}

void DabGenerator::buildPrimary(const StepInput& s, std::vector<Dab>& out) {
    const BrushSettings& b = brush_;
    const uint64_t seed = b.seed;
    const ShapeDynamics& sd = b.shapeDynamics;
    const Scattering& sc = b.scattering;
    uint32_t count = 1;
    if (sc.enabled) {
        const float n = (float)std::clamp<uint32_t>(sc.count, 1, 16);
        const float k = scalarDyn(sc.countJitter, s, rand01(seed, s.step, Stream::COUNT));
        count = std::clamp<uint32_t>((uint32_t)std::lround(n * k), 1, 16);
    }
    const float baseD = baseDiameter(b, s);
    for (uint32_t cIdx = 0; cIdx < count; ++cIdx) {
        const uint64_t i = nextIndex_++;
        auto r = [&](uint64_t st) { return rand01(seed, i, st); };
        float diameter = baseD;
        float angle = b.angle;
        float roundness = std::clamp(b.roundness, 0.01f, 1.0f);
        bool fx = b.flipX, fy = b.flipY;
        float projAngle = 0.0f, projScale = 1.0f;
        if (sd.enabled) {
            if (sd.size.jitter > 0.0f) {
                const float mn = std::clamp(sd.size.minimum, 0.0f, 1.0f);
                const float f = std::max(mn, 1.0f - std::clamp(sd.size.jitter, 0.0f, 1.0f) * r(Stream::SIZE));
                diameter *= f;
            }
            angle += controlAngle(sd.angle.control, sd.angle.fadeSteps, s) +
                     randSigned(seed, i, Stream::ANGLE) * std::clamp(sd.angle.jitter, 0.0f, 1.0f) * 180.0f;
            roundness = std::clamp(roundness * scalarDyn(sd.roundness, s, r(Stream::ROUNDNESS)), 0.01f, 1.0f);
            if (sd.flipXJitter && r(Stream::FLIP_X) < 0.5f) fx = !fx;
            if (sd.flipYJitter && r(Stream::FLIP_Y) < 0.5f) fy = !fy;
            const float tilt = std::clamp(std::hypot(s.point.tiltX, s.point.tiltY), 0.0f, 90.0f);
            if (sd.size.control == Control::PenTilt && sd.tiltScale > 0.0f) {
                const float k = 1.0f - std::clamp(sd.tiltScale, 0.0f, 2.0f) * 0.5f * tilt / 90.0f;
                roundness = std::clamp(roundness * k, 0.01f, 1.0f);
            }
            if (sd.brushProjection) {
                angle += s.point.rotation;
                if (tilt > 0.0f) {
                    projAngle = std::atan2(-s.point.tiltY, s.point.tiltX);
                    projScale = std::max(0.05f, std::cos(tilt * PI_F / 180.0f));
                }
            }
        }
        const float radius = std::max(0.5f, diameter * 0.5f);
        double cx = s.point.x, cy = s.point.y;
        if (sc.enabled && sc.scatter.jitter > 0.0f) {
            const float cv = dynamicValue(sc.scatter, s);
            const double amt = (double)(sc.scatter.jitter * cv * radius);
            const double ox = (double)randSigned(seed, i, Stream::SCATTER_X) * amt;
            const double oy = (double)randSigned(seed, i, Stream::SCATTER_Y) * amt;
            if (sc.bothAxes) {
                cx += ox; cy += oy;
            } else {
                const double dx = (double)std::cos(s.direction), dy = -(double)std::sin(s.direction);
                cx += -dy * ox;
                cy += dx * ox;
            }
        }
        float opacity = 1.0f, flow = b.flow, wet = 1.0f, mix = 1.0f;
        if (b.transfer.enabled) {
            opacity = scalarDyn(b.transfer.opacity, s, r(Stream::OPACITY));
            flow *= scalarDyn(b.transfer.flow, s, r(Stream::FLOW));
            wet = scalarDyn(b.transfer.wetness, s, r(Stream::WET));
            mix = scalarDyn(b.transfer.mix, s, r(Stream::MIX));
        }
        if (b.pressureOpacity && !(b.transfer.enabled && b.transfer.opacity.control != Control::Off)) {
            opacity *= std::clamp(s.point.pressure, 0.0f, 1.0f);
        }
        std::array<float, 4> col = b.color;
        if (b.colorDynamics.enabled) {
            if (b.colorDynamics.perTip) {
                col = dynamicColor(b, s, seed, i);
            } else {
                if (!hasStrokeColor_) {
                    strokeColor_ = dynamicColor(b, s, seed, 0);
                    hasStrokeColor_ = true;
                }
                col = strokeColor_;
            }
        }
        float depth = std::clamp(b.texture.depth, 0.0f, 1.0f);
        if (b.texture.enabled && b.texture.eachTip) {
            depth *= scalarDyn(b.texture.depthJitter, s, r(Stream::DEPTH));
        }
        Dab dab;
        dab.cx = cx; dab.cy = cy; dab.radius = radius;
        dab.alpha = std::clamp(flow, 0.0f, 1.0f);
        dab.angle = angle * PI_F / 180.0f;
        dab.roundness = roundness;
        dab.flipX = fx; dab.flipY = fy;
        dab.opacity = std::clamp(opacity, 0.0f, 1.0f);
        dab.color = col;
        dab.depth = depth;
        dab.index = i;
        dab.projAngle = projAngle;
        dab.projScale = projScale;
        dab.wet = wet; dab.mix = mix;
        out.push_back(dab);
    }
}

void DabGenerator::buildDual(const StepInput& s, std::vector<Dab>& out) {
    const DualBrush& d = brush_.dualBrush;
    const uint64_t seed = brush_.seed ^ 0xD0A1ULL;
    const uint32_t cnt = std::clamp<uint32_t>(d.count, 1, 16);
    for (uint32_t cIdx = 0; cIdx < cnt; ++cIdx) {
        const uint64_t i = nextDualIndex_++;
        const float radius = std::max(0.5f, d.size * 0.5f);
        const double amt = (double)(d.scatter * radius);
        const double ox = (double)randSigned(seed, i, Stream::DUAL_X) * amt;
        const double oy = (double)randSigned(seed, i, Stream::DUAL_Y) * amt;
        double cx = s.point.x, cy = s.point.y;
        if (d.bothAxes) {
            cx += ox; cy += oy;
        } else {
            const double dx = (double)std::cos(s.direction), dy = -(double)std::sin(s.direction);
            cx += -dy * ox;
            cy += dx * ox;
        }
        Dab dab;
        dab.cx = cx; dab.cy = cy; dab.radius = radius;
        dab.alpha = 1.0f;
        dab.angle = d.angle * PI_F / 180.0f;
        dab.roundness = std::clamp(d.roundness, 0.01f, 1.0f);
        dab.flipX = d.flip && rand01(seed, i, Stream::DUAL_FLIP) < 0.5f;
        dab.opacity = 1.0f;
        dab.index = i;
        out.push_back(dab);
    }
}

void DabGenerator::walk(const std::vector<StrokePoint>& pts, std::vector<Dab>& dabs, std::vector<Dab>& dualDabs) {
    auto slFn = [&](const StrokePoint& q) { return stepLenFor(brush_, q); };
    auto primFn = [&](const StepInput& s) { buildPrimary(s, dabs); };
    const double dualStep = std::max(0.5, (double)(std::max(1.0f, brush_.dualBrush.size) * std::max(0.01f, brush_.dualBrush.spacing)));
    auto dualSlFn = [&](const StrokePoint&) { return dualStep; };
    auto dualFn = [&](const StepInput& s) { buildDual(s, dualDabs); };
    for (const auto& pt : pts) {
        const StrokePoint p = applyPose(brush_, pt);
        walker_.push(p, slFn, primFn);
        if (hasDual_) dualWalker_.push(p, dualSlFn, dualFn);
    }
}

void DabGenerator::push(const std::vector<StrokePoint>& pts, std::vector<Dab>& dabs, std::vector<Dab>& dualDabs) {
    scratch_.clear();
    for (const auto& p : pts) smoother_.push(p, scratch_);
    walk(scratch_, dabs, dualDabs);
}

void DabGenerator::finish(std::vector<Dab>& dabs, std::vector<Dab>& dualDabs) {
    scratch_.clear();
    smoother_.finish(scratch_);
    walk(scratch_, dabs, dualDabs);
    walker_.finish([&](const StepInput& s) { buildPrimary(s, dabs); });
    if (hasDual_) dualWalker_.finish([&](const StepInput& s) { buildDual(s, dualDabs); });
}

std::vector<Dab> generateDabs(const BrushSettings& brush, const std::vector<StrokePoint>& pts, float zoom) {
    DabGenerator g(brush, zoom);
    std::vector<Dab> dabs, dual;
    g.push(pts, dabs, dual);
    g.finish(dabs, dual);
    return dabs;
}

// ===========================================================================
// Mask Combination & Rasterization (after PhotoCraft crates/paint/src/render.rs)
// ===========================================================================

// after PhotoCraft (crates/paint/src/render.rs mask_combine)
float maskCombine(MaskMode mode, float v, float t, float d) {
    if (v <= 0.0f) return 0.0f;
    auto lerp = [&](float a, float b) { return a + (b - a) * d; };
    float r = v;
    switch (mode) {
    case MaskMode::Multiply: r = v * (1.0f - d + d * t); break;
    case MaskMode::Subtract: r = std::max(0.0f, v - d * (1.0f - t)); break;
    case MaskMode::Darken: r = std::min(v, 1.0f - d + d * t); break;
    case MaskMode::Overlay: {
        const float o = (v < 0.5f) ? (2.0f * v * t) : (1.0f - 2.0f * (1.0f - v) * (1.0f - t));
        r = lerp(v, o);
        break;
    }
    case MaskMode::ColorDodge: r = lerp(v, std::min(1.0f, v / std::max(1e-3f, 1.0f - t))); break;
    case MaskMode::ColorBurn: r = lerp(v, 1.0f - std::min(1.0f, (1.0f - v) / std::max(1e-3f, t))); break;
    case MaskMode::LinearBurn: r = lerp(v, std::max(0.0f, v + t - 1.0f)); break;
    case MaskMode::HardMix: r = lerp(v, (v + t > 1.0f) ? 1.0f : 0.0f); break;
    case MaskMode::LinearHeight: r = v * std::clamp((t - (1.0f - d * v)) * 4.0f + 0.5f, 0.0f, 1.0f); break;
    case MaskMode::Height: r = (t >= 1.0f - d * v) ? v : 0.0f; break;
    default: break;
    }
    return clamp01(r);
}

static constexpr float HEIGHT_REACH = 12.0f;

// after PhotoCraft (crates/paint/src/render.rs texture_combine)
float textureCombine(MaskMode mode, float v, float t, float d) {
    if (v <= 0.0f) return 0.0f;
    float r = v;
    switch (mode) {
    case MaskMode::Subtract: r = v - d * t; break;
    case MaskMode::ColorDodge: r = v / std::max(1e-3f, 1.0f - d * t); break;
    case MaskMode::ColorBurn: r = 1.0f - (1.0f - v) / std::max(1e-3f, 1.0f - d + d * t); break;
    case MaskMode::Height: r = HEIGHT_REACH * std::round(d * 255.0f) / 255.0f * v - t; break;
    case MaskMode::LinearHeight: {
        const float reach = HEIGHT_REACH * std::round(d * 255.0f) / 255.0f * v;
        r = (reach < 1.0f) ? (reach * (1.0f - t)) : (reach - t);
        break;
    }
    default: return maskCombine(mode, v, t, d);
    }
    return std::isfinite(r) ? std::clamp(r, 0.0f, 1.0f) : 0.0f;
}

static std::shared_ptr<PatternImage> preparePattern(const BrushSettings& b) {
    const Texture& t = b.texture;
    if (!t.enabled) return nullptr;
    PatternImage img;
    if (!t.pattern.isTile) {
        img = proceduralPattern(t.pattern.style, t.pattern.size, t.pattern.seed);
    } else if (t.pattern.tile.isValid()) {
        img.width = t.pattern.tile.width;
        img.height = t.pattern.tile.height;
        img.data = t.pattern.tile.toF32();
    } else {
        return nullptr;
    }
    for (float& v : img.data) v = t.level(v);
    return std::make_shared<PatternImage>(std::move(img));
}

BrushContext::BrushContext(const BrushSettings& b) : brush(b.boundedForRender()) {
    if (brush.tip.isSampled()) tip = std::make_shared<Mips>(Mips::build(brush.tip.sampled));
    if (brush.dualBrush.enabled && brush.dualBrush.tip.isSampled()) {
        dualTip = std::make_shared<Mips>(Mips::build(brush.dualBrush.tip.sampled));
    }
    texture = preparePattern(brush);
}

float BrushContext::textureAt(int32_t x, int32_t y) const {
    if (!texture || texture->width == 0 || texture->height == 0) return 1.0f;
    const float s = std::max(0.01f, brush.texture.scale);
    if (s == 1.0f) {
        const size_t xi = (size_t)remEuclidI32(x, (int32_t)texture->width);
        const size_t yi = (size_t)remEuclidI32(y, (int32_t)texture->height);
        return texture->data[yi * texture->width + xi];
    }
    const float fx = ((float)x + 0.5f) / s - 0.5f;
    const float fy = ((float)y + 0.5f) / s - 0.5f;
    const float x0 = std::floor(fx), y0 = std::floor(fy);
    return texture->sampleBilinearWrap(x0, y0, fx - x0, fy - y0);
}

// after PhotoCraft (crates/paint/src/render.rs BrushContext::dab_rect)
Rect BrushContext::dabRect(const Dab& d, bool dual) const {
    const Mips* m = dual ? dualTip.get() : tip.get();
    const float hardness = dual ? brush.dualBrush.hardness : brush.hardness;
    const bool aliased = brush.aliased && !dual;
    float reach = d.radius;
    if (m) reach = d.radius * SQRT2_F;
    else if (!aliased) reach = std::max(d.radius, tipReach(d.radius, hardness));
    const int32_t rr = (int32_t)std::ceil(reach) + 1;
    const int32_t cx = (int32_t)std::floor(d.cx), cy = (int32_t)std::floor(d.cy);
    return Rect{cx - rr, cy - rr, cx + rr + 1, cy + rr + 1};
}

static inline Rect intersectRect(const Rect& a, const Rect& b) {
    return Rect{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

// after PhotoCraft (crates/paint/src/render.rs BrushContext::rasterize_into)
void BrushContext::rasterize(const Dab& d, bool dual, Rect rect, std::vector<float>& out, std::vector<float>* depthOut) const {
    const int w = std::max(0, rect.x1 - rect.x0), h = std::max(0, rect.y1 - rect.y0);
    out.assign((size_t)w * (size_t)h, 0.0f);
    if (depthOut) depthOut->assign((size_t)w * (size_t)h, 0.0f);
    if (w <= 0 || h <= 0) return;

    const float hardness = dual ? brush.dualBrush.hardness : brush.hardness;
    const Mips* m = dual ? dualTip.get() : tip.get();
    const bool aliased = brush.aliased && !dual;
    const bool wet = brush.wetEdges && !dual && !depthOut;
    const bool noise = brush.noise && !dual;
    const bool texTip = !dual && brush.texture.enabled && brush.texture.eachTip && texture != nullptr;
    const auto [cx, cy] = aliased ? gridCenter(d.cx, d.cy, 2.0f * d.radius) : std::make_pair((float)d.cx, (float)d.cy);
    const float sn = std::sin(d.angle), cs = std::cos(d.angle);
    const float fx = d.flipX ? -1.0f : 1.0f, fy = d.flipY ? -1.0f : 1.0f;
    const bool hasProj = !dual && d.projScale < 0.999f;
    const float ps = hasProj ? std::sin(d.projAngle) : 0.0f;
    const float pc = hasProj ? std::cos(d.projAngle) : 1.0f;
    const float pk = hasProj ? (1.0f / std::max(0.05f, d.projScale) - 1.0f) : 0.0f;

    const float r = d.radius;
    const float ro = std::min(1.0f, std::max(0.5f / r, d.roundness));
    const float rm = std::max(0.5f, r * ro);
    const TipProfile profile = TipProfile::make(rm, hardness);
    const float reach = (aliased || m) ? rm : std::max(rm, profile.reach);
    const float reach2 = (reach + 0.5f) * (reach + 0.5f);
    const bool isSmall = (!m && !aliased && rm < SMALL_TIP_RADIUS);
    const float smallReach2 = (reach + 0.75f) * (reach + 0.75f);

    size_t mipLevel = 0;
    float invScale = 1.0f, tw = 1.0f, th = 1.0f;
    if (m && !m->levels.empty()) {
        tw = (float)m->levels[0].w;
        th = (float)m->levels[0].h;
        mipLevel = m->levelFor(2.0f * r * std::max(0.25f, ro));
        invScale = std::max(tw, th) / (2.0f * r);
    }

    auto toTip = [&](float dx, float dy) -> std::pair<float, float> {
        float ux = dx, uy = -dy;
        if (hasProj) {
            const float t = (ux * pc + uy * ps) * pk;
            ux += t * pc;
            uy += t * ps;
        }
        return {(ux * cs + uy * sn) * fx, (-ux * sn + uy * cs) * fy};
    };

    for (int yy = 0; yy < h; ++yy) {
        const int32_t y = rect.x0 == rect.x1 ? 0 : (rect.y0 + yy);
        const float dy = (float)y + 0.5f - cy;
        float* row = &out[(size_t)yy * (size_t)w];
        float* drow = depthOut ? &(*depthOut)[(size_t)yy * (size_t)w] : nullptr;
        for (int xx = 0; xx < w; ++xx) {
            const int32_t x = rect.x0 + xx;
            const float dx = (float)x + 0.5f - cx;
            float val = 0.0f, rn = 0.0f;
            if (aliased && brush.square) {
                if (std::fabs(dx) >= r || std::fabs(dy) >= r) continue;
                val = 1.0f; rn = 0.0f;
            } else if (!m) {
                const auto [u, v] = toTip(dx, dy);
                const float ur = u * ro;
                const float d2 = ur * ur + v * v;
                if (isSmall) {
                    if (d2 >= smallReach2) continue;
                    float sum = 0.0f;
                    for (float sy : SUBPIXEL) {
                        for (float sx : SUBPIXEL) {
                            const auto [su, sv] = toTip(dx + sx, dy + sy);
                            const float sd = std::hypot(su * ro, sv);
                            sum += profile.falloff(sd);
                        }
                    }
                    val = sum / 16.0f;
                    rn = std::sqrt(d2) / rm;
                } else {
                    if (d2 >= reach2) continue;
                    const float dd = std::sqrt(d2);
                    val = aliased ? (dd <= rm ? 1.0f : 0.0f) : profile.coverage(dd);
                    rn = dd / rm;
                }
            } else {
                const auto [u, v] = toTip(dx, dy);
                const float px = u * invScale + tw * 0.5f;
                const float py = -(v / ro) * invScale + th * 0.5f;
                if (px < -1.0f || py < -1.0f || px > tw + 1.0f || py > th + 1.0f) continue;
                const float s = m->sampleClamped(mipLevel, px / tw, py / th);
                val = aliased ? (s >= 0.5f ? 1.0f : 0.0f) : s;
                rn = 1.0f - s;
            }
            if (val <= 0.0f) continue;
            if (noise && val < 1.0f) {
                const float n = hash2(x, y, NOISE_SALT);
                const float hard = (n < val) ? 1.0f : 0.0f;
                val += (hard - val) * 0.7f;
            }
            if (texTip) {
                val = textureCombine(brush.texture.mode, val, textureAt(x, y), d.depth);
            }
            if (wet) val *= wetFactor(rn);
            if (drow) drow[xx] = std::clamp(1.0f - rn, 0.0f, 1.0f);
            row[xx] = val * d.alpha;
        }
    }
}

float BrushContext::strokeMaskWet(float c, bool hasDepth, float depth, bool hasDual, float dualVal, int32_t x, int32_t y) const {
    float m = hasDepth ? (c * wetFactor(1.0f - depth)) : c;
    if (hasDual) m = maskCombine(brush.dualBrush.mode, m, dualVal, 1.0f);
    if (texture && !brush.texture.eachTip) {
        m = textureCombine(brush.texture.mode, m, textureAt(x, y), std::clamp(brush.texture.depth, 0.0f, 1.0f));
    }
    return m;
}

// ===========================================================================
// CoverageMap & StrokeRenderer (after PhotoCraft crates/paint/src/render.rs)
// ===========================================================================

float CoverageMap::get(int32_t x, int32_t y) const {
    const int32_t tx = divEuclidI32(x, COV_TILE), ty = divEuclidI32(y, COV_TILE);
    auto it = tiles.find(tileKey(tx, ty));
    if (it == tiles.end()) return 0.0f;
    return it->second.cov[(size_t)((y - ty * COV_TILE) * COV_TILE + (x - tx * COV_TILE))];
}

bool CoverageMap::getDepth(int32_t x, int32_t y, float& out) const {
    const int32_t tx = divEuclidI32(x, COV_TILE), ty = divEuclidI32(y, COV_TILE);
    auto it = tiles.find(tileKey(tx, ty));
    if (it == tiles.end() || it->second.depth.empty()) return false;
    out = it->second.depth[(size_t)((y - ty * COV_TILE) * COV_TILE + (x - tx * COV_TILE))];
    return true;
}

void CoverageMap::accumulate(Rect rect, const std::vector<float>& vals, float ceilOp, const float* colorRgb, const std::vector<float>* depthVals) {
    if (rect.empty()) return;
    bounds = bounds.empty() ? rect : bounds.unite(rect);
    const int w = rect.x1 - rect.x0;
    const int32_t t0x = divEuclidI32(rect.x0, COV_TILE), t0y = divEuclidI32(rect.y0, COV_TILE);
    const int32_t t1x = divEuclidI32(rect.x1 - 1, COV_TILE), t1y = divEuclidI32(rect.y1 - 1, COV_TILE);
    for (int32_t ty = t0y; ty <= t1y; ++ty) {
        for (int32_t tx = t0x; tx <= t1x; ++tx) {
            Rect tr = intersectRect(Rect{tx * COV_TILE, ty * COV_TILE, (tx + 1) * COV_TILE, (ty + 1) * COV_TILE}, rect);
            if (tr.empty()) continue;
            bool touched = false;
            for (int y = tr.y0; y < tr.y1 && !touched; ++y) {
                const size_t row = (size_t)(y - rect.y0) * (size_t)w;
                for (int x = tr.x0; x < tr.x1; ++x) {
                    if (vals[row + (size_t)(x - rect.x0)] > 0.0f) { touched = true; break; }
                }
            }
            if (!touched) continue;
            const uint64_t key = tileKey(tx, ty);
            CovTile& tile = tiles[key];
            if (colorRgb && tile.col.empty()) tile.col.assign((size_t)(COV_TILE * COV_TILE) * 3, 0.0f);
            if (depthVals && tile.depth.empty()) tile.depth.assign((size_t)(COV_TILE * COV_TILE), 0.0f);
            for (int y = tr.y0; y < tr.y1; ++y) {
                const size_t row = (size_t)(y - rect.y0) * (size_t)w;
                const size_t trow = (size_t)(y - ty * COV_TILE) * (size_t)COV_TILE;
                for (int x = tr.x0; x < tr.x1; ++x) {
                    const size_t vi = row + (size_t)(x - rect.x0);
                    const float v = vals[vi];
                    if (v <= 0.0f) continue;
                    const size_t ti = trow + (size_t)(x - tx * COV_TILE);
                    if (depthVals && !tile.depth.empty()) {
                        tile.depth[ti] = std::max(tile.depth[ti], (*depthVals)[vi]);
                    }
                    const float c = tile.cov[ti];
                    const float nv = (ceilOp > c) ? (c + v * (ceilOp - c)) : c;
                    if (nv <= c) continue;
                    if (colorRgb && !tile.col.empty()) {
                        const float k = (c < 1.0f) ? ((nv - c) / (1.0f - c)) : 0.0f;
                        float* p = &tile.col[ti * 3];
                        for (int ch = 0; ch < 3; ++ch) p[ch] = colorRgb[ch] * k + p[ch] * (1.0f - k);
                    }
                    tile.cov[ti] = nv;
                }
            }
            dirty.insert(key);
        }
    }
}

void CoverageMap::unionMax(const CoverageMap& other) {
    if (!other.bounds.empty()) bounds = bounds.empty() ? other.bounds : bounds.unite(other.bounds);
    for (const auto& kv : other.tiles) {
        const uint64_t key = kv.first;
        const CovTile& src = kv.second;
        auto it = tiles.find(key);
        if (it == tiles.end()) {
            tiles.emplace(key, src);
            dirty.insert(key);
            continue;
        }
        CovTile& dst = it->second;
        if (!src.depth.empty()) {
            if (dst.depth.empty()) dst.depth = src.depth;
            else for (size_t i = 0; i < dst.depth.size(); ++i) dst.depth[i] = std::max(dst.depth[i], src.depth[i]);
        }
        for (size_t i = 0; i < dst.cov.size(); ++i) {
            if (src.cov[i] > dst.cov[i]) {
                dst.cov[i] = src.cov[i];
                if (!src.col.empty()) {
                    if (dst.col.empty()) dst.col.assign(dst.cov.size() * 3, 0.0f);
                    dst.col[i * 3 + 0] = src.col[i * 3 + 0];
                    dst.col[i * 3 + 1] = src.col[i * 3 + 1];
                    dst.col[i * 3 + 2] = src.col[i * 3 + 2];
                }
            }
        }
        dirty.insert(key);
    }
}

StrokeRenderer::StrokeRenderer(const BrushSettings& brush, float zoom)
    : ctx(brush), gen(brush, zoom), hasDual(ctx.brush.dualBrush.enabled),
      perDabColor(ctx.brush.colorDynamics.enabled && !ctx.brush.erase) {}

void StrokeRenderer::rasterPending() {
    const bool wet = ctx.brush.wetEdges;
    for (const auto& d : dabBuf_) {
        const Rect rect = ctx.dabRect(d, false);
        ctx.rasterize(d, false, rect, scratch_, wet ? &depthScratch_ : nullptr);
        cov.accumulate(rect, scratch_, d.opacity, perDabColor ? d.color.data() : nullptr, wet ? &depthScratch_ : nullptr);
        if (!rect.empty()) cov.bounds = cov.bounds.empty() ? rect : cov.bounds.unite(rect);
    }
    if (hasDual) {
        for (const auto& d : dualBuf_) {
            const Rect rect = ctx.dabRect(d, true);
            ctx.rasterize(d, true, rect, scratch_, nullptr);
            dual.accumulate(rect, scratch_, 1.0f, nullptr, nullptr);
        }
    }
    dabsDone += dabBuf_.size();
    dabBuf_.clear();
    dualBuf_.clear();
}

void StrokeRenderer::push(const std::vector<StrokePoint>& pts) {
    gen.push(pts, dabBuf_, dualBuf_);
    rasterPending();
}

void StrokeRenderer::pushPoint(const StrokePoint& pt) {
    std::vector<StrokePoint> one = {pt};
    push(one);
}

void StrokeRenderer::finish() {
    gen.finish(dabBuf_, dualBuf_);
    rasterPending();
}

float StrokeRenderer::coverageAt(int32_t x, int32_t y) const {
    const float c = cov.get(x, y);
    if (c <= 0.0f) return 0.0f;
    float dp = 0.0f;
    const bool hasD = cov.getDepth(x, y, dp);
    return ctx.strokeMaskWet(c, hasD, dp, hasDual, hasDual ? dual.get(x, y) : 0.0f, x, y);
}

// after PhotoCraft (crates/paint/src/render.rs StrokeRenderer::composite)
static Rect compositeCoverageToWork(const BrushContext& ctx, bool perDabColor, bool hasDual,
                                    const CoverageMap& covMap, const CoverageMap* dualMap,
                                    const std::vector<uint64_t>& keys,
                                    const Work& orig, Work& target, const std::vector<uint8_t>* sel,
                                    int docW, int docH, bool lockAlpha) {
    const BrushSettings& b = ctx.brush;
    const float opacity = std::clamp(b.opacity, 0.0f, 1.0f);
    const bool dither = !b.aliased;
    const Rect workDocRect{orig.ox, orig.oy, orig.ox + orig.w, orig.oy + orig.h};
    Rect dmg;

    for (uint64_t key : keys) {
        auto it = covMap.tiles.find(key);
        if (it == covMap.tiles.end()) continue;
        const CovTile& tile = it->second;
        const auto [tx, ty] = tileCoords(key);
        Rect tr = intersectRect(
            intersectRect(Rect{tx * COV_TILE, ty * COV_TILE, (tx + 1) * COV_TILE, (ty + 1) * COV_TILE}, covMap.bounds),
            workDocRect);
        if (tr.empty()) continue;

        const CovTile* dtile = nullptr;
        if (hasDual && dualMap) {
            auto dit = dualMap->tiles.find(key);
            if (dit != dualMap->tiles.end()) dtile = &dit->second;
        }

        for (int y = tr.y0; y < tr.y1; ++y) {
            const int ly = y - orig.oy;
            const size_t trow = (size_t)(y - ty * COV_TILE) * (size_t)COV_TILE;
            for (int x = tr.x0; x < tr.x1; ++x) {
                const int lx = x - orig.ox;
                const size_t ti = trow + (size_t)(x - tx * COV_TILE);
                const float c = tile.cov[ti];
                const float* op = &orig.px[((size_t)ly * orig.w + lx) * 4];
                float* dp = target.at(lx, ly);
                dp[0] = op[0]; dp[1] = op[1]; dp[2] = op[2]; dp[3] = op[3];
                if (c <= 0.0f) continue;

                const bool hasD = !tile.depth.empty();
                const float dv = dtile ? dtile->cov[ti] : 0.0f;
                const float m = ctx.strokeMaskWet(c, hasD, hasD ? tile.depth[ti] : 0.0f, hasDual, dv, x, y);
                float s = 1.0f;
                if (sel && !sel->empty()) {
                    if (x < 0 || y < 0 || x >= docW || y >= docH) s = 0.0f;
                    else s = (*sel)[(size_t)y * docW + x] / 255.0f;
                }
                float k = std::min(1.0f, m * opacity * s);
                if (k <= 0.0f) continue;
                if (b.blendMode == BM_Dissolve) {
                    k = (hash2(x, y, b.seed) < k) ? 1.0f : 0.0f;
                    if (k == 0.0f) continue;
                }

                if (b.erase) {
                    if (!lockAlpha) dp[3] *= (1.0f - k);
                    if (dither) dither8(dp, x, y);
                    for (int ch = 0; ch < 4; ++ch) dp[ch] = std::clamp(dp[ch], 0.0f, 1.0f);
                    continue;
                }
                if (lockAlpha && dp[3] <= 0.0f) continue;

                float src[4] = {b.color[0], b.color[1], b.color[2], b.color[3]};
                if (perDabColor && !tile.col.empty()) {
                    const float* p = &tile.col[ti * 3];
                    src[0] = std::clamp(p[0] / c, 0.0f, 1.0f);
                    src[1] = std::clamp(p[1] / c, 0.0f, 1.0f);
                    src[2] = std::clamp(p[2] / c, 0.0f, 1.0f);
                }

                if (b.behind) {
                    const float da = dp[3];
                    if (lockAlpha || da >= 1.0f) continue;
                    const float under = src[3] * k * (1.0f - da);
                    const float alpha = da + under;
                    if (alpha > 0.0f) {
                        for (int ch = 0; ch < 3; ++ch) dp[ch] = (dp[ch] * da + src[ch] * under) / alpha;
                        dp[3] = alpha;
                    }
                } else {
                    const float savedA = dp[3];
                    const float sa[4] = {src[0], src[1], src[2], src[3] * k};
                    if (b.blendMode == BM_Normal || b.blendMode == BM_Dissolve) {
                        if (lockAlpha) {
                            const float f = sa[3];
                            for (int ch = 0; ch < 3; ++ch) dp[ch] = dp[ch] * (1.0f - f) + sa[ch] * f;
                            dp[3] = savedA;
                        } else {
                            compositePixel(BM_Normal, dp, sa, x, y);
                        }
                    } else {
                        compositePixel(b.blendMode, dp, sa, x, y);
                        if (lockAlpha) dp[3] = savedA;
                    }
                }
                if (dither) dither8(dp, x, y);
                for (int ch = 0; ch < 4; ++ch) dp[ch] = std::clamp(dp[ch], 0.0f, 1.0f);
            }
        }
        dmg = dmg.empty() ? tr : dmg.unite(tr);
    }
    return dmg;
}

Rect StrokeRenderer::compositeToWork(const Work& orig, Work& target, const Doc& doc, bool lockAlpha,
                                     const std::vector<StrokeRenderer>* symSiblings, bool allTiles) {
    const std::vector<uint8_t>* sel = doc.hasSel() ? &doc.sel : nullptr;
    if (!symSiblings || symSiblings->empty()) {
        std::vector<uint64_t> keys;
        if (allTiles) {
            cov.dirty.clear();
            keys.reserve(cov.tiles.size());
            for (const auto& kv : cov.tiles) keys.push_back(kv.first);
        } else {
            keys.assign(cov.dirty.begin(), cov.dirty.end());
            cov.dirty.clear();
        }
        if (hasDual) dual.dirty.clear();
        return compositeCoverageToWork(ctx, perDabColor, hasDual, cov, hasDual ? &dual : nullptr,
                                       keys, orig, target, sel, doc.w, doc.h, lockAlpha);
    }
    CoverageMap mergedCov = cov;
    CoverageMap mergedDual = dual;
    for (const auto& sib : *symSiblings) {
        mergedCov.unionMax(sib.cov);
        if (hasDual && sib.hasDual) mergedDual.unionMax(sib.dual);
    }
    std::vector<uint64_t> keys;
    keys.reserve(mergedCov.tiles.size());
    for (const auto& kv : mergedCov.tiles) keys.push_back(kv.first);
    cov.dirty.clear();
    if (hasDual) dual.dirty.clear();
    return compositeCoverageToWork(ctx, perDabColor, hasDual, mergedCov, hasDual ? &mergedDual : nullptr,
                                   keys, orig, target, sel, doc.w, doc.h, lockAlpha);
}

// ===========================================================================
// StrokeSession (interactive canvas integration)
// ===========================================================================

void StrokeSession::begin(Doc& doc, const BrushSettings& brush, float zoom, int symModeVal, int symRadial, bool lockTransparency) {
    active = true;
    activeBrush = brush;
    if (activeBrush.seed == 0) {
        static uint64_t sCounter = 1;
        activeBrush.seed = mix64(++sCounter * 0x9E3779B97F4A7C15ULL);
    }
    orig = getWork(doc);
    live = orig;
    symMode = symModeVal;
    symRadialCount = symRadial;
    symCX = doc.w * 0.5f;
    symCY = doc.h * 0.5f;
    lockAlpha = lockTransparency && !orig.mask;
    const auto pts0 = ToolsParity::symmetryPoints(symCX, symCY, symCX, symCY, symMode, symRadialCount);
    const size_t nPass = std::max<size_t>(1, pts0.size());
    passes.clear();
    passes.reserve(nPass);
    for (size_t i = 0; i < nPass; ++i) {
        BrushSettings pb = activeBrush;
        if (i > 0) pb.seed = mix64(activeBrush.seed ^ (uint64_t)i * 0x517CC1B727220A95ULL);
        passes.emplace_back(pb, zoom);
    }
}

Rect StrokeSession::push(Doc& doc, const StrokePoint& docPt) {
    if (!active || passes.empty()) return {};
    const auto pts = ToolsParity::symmetryPoints((float)docPt.x, (float)docPt.y, symCX, symCY, symMode, symRadialCount);
    const size_t n = std::min(pts.size(), passes.size());
    for (size_t i = 0; i < n; ++i) {
        StrokePoint sp = docPt;
        sp.x = pts[i].first;
        sp.y = pts[i].second;
        passes[i].pushPoint(sp);
    }
    Rect dmg;
    if (passes.size() == 1) {
        dmg = passes[0].compositeToWork(orig, live, doc, lockAlpha, nullptr, false);
    } else {
        std::vector<StrokeRenderer> sibs(passes.begin() + 1, passes.end());
        dmg = passes[0].compositeToWork(orig, live, doc, lockAlpha, &sibs, true);
    }
    if (!dmg.empty()) putWork(doc, orig, live);
    return dmg;
}

Rect StrokeSession::finish(Doc& doc) {
    if (!active || passes.empty()) return {};
    for (auto& p : passes) p.finish();
    Rect dmg;
    if (passes.size() == 1) {
        dmg = passes[0].compositeToWork(orig, live, doc, lockAlpha, nullptr, true);
    } else {
        std::vector<StrokeRenderer> sibs(passes.begin() + 1, passes.end());
        dmg = passes[0].compositeToWork(orig, live, doc, lockAlpha, &sibs, true);
    }
    if (!dmg.empty()) putWork(doc, orig, live);
    active = false;
    passes.clear();
    return dmg;
}

void StrokeSession::cancel() {
    active = false;
    passes.clear();
}

bool StrokeSession::wantsTime() const {
    return active && !passes.empty() && passes[0].wantsTime();
}

bool StrokeSession::smoothingString(std::array<double, 2>& bPos, std::array<double, 2>& pPos) const {
    return active && !passes.empty() && passes[0].smoothingString(bPos, pPos);
}

// ===========================================================================
// One-shot Image rendering & Preview Strip
// ===========================================================================

Rect renderStrokeToImage(Image& img, const BrushSettings& brush, const std::vector<StrokePoint>& pts,
                         const std::vector<uint8_t>* sel, bool lockTransparency, float zoom) {
    if (img.w <= 0 || img.h <= 0 || pts.empty()) return {};
    Work orig;
    orig.w = img.w; orig.h = img.h; orig.ox = 0; orig.oy = 0;
    orig.px.resize((size_t)img.w * (size_t)img.h * 4);
    for (size_t i = 0; i < orig.px.size(); ++i) orig.px[i] = img.px[i] / 255.0f;
    Work live = orig;
    StrokeRenderer r(brush, zoom);
    r.push(pts);
    r.finish();
    std::vector<uint64_t> keys;
    keys.reserve(r.cov.tiles.size());
    for (const auto& kv : r.cov.tiles) keys.push_back(kv.first);
    const Rect dmg = compositeCoverageToWork(r.ctx, r.perDabColor, r.hasDual, r.cov, r.hasDual ? &r.dual : nullptr,
                                             keys, orig, live, sel, img.w, img.h, lockTransparency);
    for (size_t i = 0; i < live.px.size(); ++i) {
        img.px[i] = (uint8_t)std::clamp(std::lround(live.px[i] * 255.0f), 0L, 255L);
    }
    return dmg;
}

// after PhotoCraft (crates/ui-egui/src/panels/brush_preview.rs preview_sig)
uint64_t previewSignature(const BrushSettings& b) {
    uint64_t h = 0x123456789ABCDEF0ULL;
    hashFloat(h, b.size); hashFloat(h, b.hardness); hashFloat(h, b.spacing);
    hashCombine(h, b.spacingEnabled); hashFloat(h, b.opacity); hashFloat(h, b.flow);
    hashCombine(h, b.pressureSize); hashCombine(h, b.pressureOpacity);
    hashCombine(h, b.erase); hashCombine(h, b.behind); hashCombine(h, (uint64_t)b.blendMode);
    hashFloat(h, b.angle); hashFloat(h, b.roundness);
    hashCombine(h, b.flipX); hashCombine(h, b.flipY); hashCombine(h, b.aliased); hashCombine(h, b.square);
    hashCombine(h, b.noise); hashCombine(h, b.wetEdges); hashCombine(h, b.buildUp);
    hashFloat(h, b.buildUpRate); hashCombine(h, b.protectTexture); hashCombine(h, b.seed);
    hashCombine(h, (uint64_t)b.tip.kind);
    if (b.tip.isSampled()) hashTile(h, b.tip.sampled);
    hashCombine(h, b.shapeDynamics.enabled); hashDyn(h, b.shapeDynamics.size);
    hashFloat(h, b.shapeDynamics.tiltScale); hashDyn(h, b.shapeDynamics.angle); hashDyn(h, b.shapeDynamics.roundness);
    hashCombine(h, b.shapeDynamics.flipXJitter); hashCombine(h, b.shapeDynamics.flipYJitter); hashCombine(h, b.shapeDynamics.brushProjection);
    hashCombine(h, b.scattering.enabled); hashDyn(h, b.scattering.scatter);
    hashCombine(h, b.scattering.bothAxes); hashCombine(h, b.scattering.count); hashDyn(h, b.scattering.countJitter);
    hashCombine(h, b.texture.enabled); hashCombine(h, b.texture.pattern.isTile);
    hashCombine(h, (uint64_t)b.texture.pattern.style); hashCombine(h, b.texture.pattern.size); hashCombine(h, b.texture.pattern.seed);
    if (b.texture.pattern.isTile) hashTile(h, b.texture.pattern.tile);
    hashCombine(h, b.texture.invert); hashFloat(h, b.texture.scale); hashFloat(h, b.texture.brightness);
    hashFloat(h, b.texture.contrast); hashCombine(h, b.texture.eachTip);
    hashCombine(h, (uint64_t)b.texture.mode); hashFloat(h, b.texture.depth); hashDyn(h, b.texture.depthJitter);
    hashCombine(h, b.dualBrush.enabled); hashCombine(h, (uint64_t)b.dualBrush.mode);
    hashCombine(h, (uint64_t)b.dualBrush.tip.kind);
    if (b.dualBrush.tip.isSampled()) hashTile(h, b.dualBrush.tip.sampled);
    hashFloat(h, b.dualBrush.size); hashFloat(h, b.dualBrush.hardness); hashFloat(h, b.dualBrush.roundness);
    hashFloat(h, b.dualBrush.angle); hashFloat(h, b.dualBrush.spacing); hashFloat(h, b.dualBrush.scatter);
    hashCombine(h, b.dualBrush.bothAxes); hashCombine(h, b.dualBrush.count); hashCombine(h, b.dualBrush.flip);
    hashCombine(h, b.colorDynamics.enabled); hashCombine(h, b.colorDynamics.perTip);
    hashDyn(h, b.colorDynamics.fgBg); hashFloat(h, b.colorDynamics.hueJitter);
    hashFloat(h, b.colorDynamics.saturationJitter); hashFloat(h, b.colorDynamics.brightnessJitter); hashFloat(h, b.colorDynamics.purity);
    hashCombine(h, b.transfer.enabled); hashDyn(h, b.transfer.opacity); hashDyn(h, b.transfer.flow);
    hashCombine(h, b.pose.enabled); hashFloat(h, b.pose.tiltX); hashFloat(h, b.pose.tiltY);
    hashFloat(h, b.pose.rotation); hashFloat(h, b.pose.pressure);
    hashCombine(h, b.smoothing.enabled); hashFloat(h, b.smoothing.amount); hashCombine(h, b.smoothing.pulledString);
    return h;
}

// after PhotoCraft (crates/ui-egui/src/panels/brush_preview.rs preview_pixels)
Image renderPreviewStrip(const BrushSettings& b, int w, int h, const float color[4]) {
    Image img(std::max(8, w), std::max(8, h));
    BrushSettings brush = b;
    const float k = std::min(1.0f, ((float)h * 0.55f) / std::max(1.0f, brush.size));
    brush.size = std::max(1.0f, brush.size * k);
    brush.dualBrush.size = std::max(1.0f, brush.dualBrush.size * k);
    brush.color = {color[0], color[1], color[2], color[3]};
    brush.erase = false;
    brush.behind = false;
    brush.blendMode = BM_Normal;
    brush.seed = 7;
    brush.buildUp = false;
    const int n = 64;
    std::vector<StrokePoint> pts;
    pts.reserve(n + 1);
    for (int i = 0; i <= n; ++i) {
        const double s = (double)i / (double)n;
        const double x = 10.0 + s * ((double)w - 20.0);
        const double y = (double)h * 0.5 - std::sin(s * TAU_D) * (double)h * 0.22;
        const float p = std::max(0.05f, (float)std::sin(s * PI_D));
        pts.push_back(StrokePoint::make(x, y, p, s * 100.0));
    }
    renderStrokeToImage(img, brush, pts);
    return img;
}

Image renderTipThumbnail(const BrushSettings& b, int n) {
    n = std::clamp(n, 8, 256);
    Image img(n, n);
    BrushSettings tmp = b;
    tmp.size = (float)(n - 4);
    tmp.color = {1.0f, 1.0f, 1.0f, 1.0f};
    tmp.opacity = 1.0f; tmp.flow = 1.0f;
    tmp.erase = false; tmp.behind = false; tmp.blendMode = BM_Normal;
    tmp.shapeDynamics.enabled = false;
    tmp.scattering.enabled = false;
    tmp.texture.enabled = false;
    tmp.dualBrush.enabled = false;
    tmp.colorDynamics.enabled = false;
    tmp.transfer.enabled = false;
    tmp.wetEdges = false; tmp.noise = false;
    BrushContext ctx(tmp);
    Dab dab = Dab::round(n * 0.5, n * 0.5, tmp.size * 0.5f, 1.0f);
    dab.angle = tmp.angle * PI_F / 180.0f;
    dab.roundness = std::clamp(tmp.roundness, 0.05f, 1.0f);
    dab.flipX = tmp.flipX; dab.flipY = tmp.flipY;
    std::vector<float> cov;
    ctx.rasterize(dab, false, Rect{0, 0, n, n}, cov, nullptr);
    for (int i = 0; i < n * n; ++i) {
        const uint8_t a = (uint8_t)std::clamp(std::lround(cov[i] * 255.0f), 0L, 255L);
        img.px[i * 4 + 0] = 235; img.px[i * 4 + 1] = 235; img.px[i * 4 + 2] = 235; img.px[i * 4 + 3] = a;
    }
    return img;
}

// ===========================================================================
// PresetSymmetry (after PhotoCraft crates/paint/src/symmetry.rs)
// ===========================================================================

bool PresetSymmetry::make(PresetSymMode m, std::array<double, 2> c, double rot, PresetSymmetry& out) {
    if (!std::isfinite(rot) || !std::isfinite(c[0]) || !std::isfinite(c[1]) ||
        std::fabs(c[0]) > 1e6 || std::fabs(c[1]) > 1e6) return false;
    out.mode = m;
    out.center = c;
    out.rotation = remEuclidD(rot, 360.0);
    return true;
}

std::vector<std::array<double, 2>> PresetSymmetry::directions() const {
    const double initial = (mode == PresetSymMode::Horizontal) ? 0.0 :
                           (mode == PresetSymMode::Diagonal ? 45.0 : 90.0);
    const double a = (initial + rotation) * PI_D / 180.0;
    const std::array<double, 2> first = {std::cos(a), std::sin(a)};
    if (mode == PresetSymMode::Dual) return {first, {-first[1], first[0]}};
    return {first};
}

size_t PresetSymmetry::mirrorCount() const { return mode == PresetSymMode::Dual ? 3 : 1; }

std::vector<std::vector<StrokePoint>> PresetSymmetry::reflectedPasses(const std::vector<StrokePoint>& pts) const {
    auto reflect = [&](const StrokePoint& p, std::array<double, 2> d) {
        const double dx = p.x - center[0], dy = p.y - center[1];
        const double along = dx * d[0] + dy * d[1];
        StrokePoint o = p;
        o.x = center[0] + 2.0 * along * d[0] - dx;
        o.y = center[1] + 2.0 * along * d[1] - dy;
        return o;
    };
    std::vector<std::vector<StrokePoint>> copies;
    for (const auto& d : directions()) {
        std::vector<StrokePoint> pass;
        pass.reserve(pts.size());
        for (const auto& p : pts) pass.push_back(reflect(p, d));
        copies.push_back(std::move(pass));
    }
    if (mode == PresetSymMode::Dual) {
        std::vector<StrokePoint> pass;
        pass.reserve(pts.size());
        for (const auto& p : pts) {
            StrokePoint o = p;
            o.x = 2.0 * center[0] - p.x;
            o.y = 2.0 * center[1] - p.y;
            pass.push_back(o);
        }
        copies.push_back(std::move(pass));
    }
    return copies;
}

std::vector<std::array<std::array<double, 2>, 2>> PresetSymmetry::segments(std::array<double, 2> size) const {
    std::vector<std::array<std::array<double, 2>, 2>> out;
    for (const auto& d : directions()) {
        double lo = -std::numeric_limits<double>::infinity();
        double hi = std::numeric_limits<double>::infinity();
        bool ok = true;
        for (int k = 0; k < 2; ++k) {
            if (std::fabs(d[k]) < 1e-12) {
                if (center[k] < 0.0 || center[k] > size[k]) { ok = false; break; }
            } else {
                const double a = -center[k] / d[k], b = (size[k] - center[k]) / d[k];
                lo = std::max(lo, std::min(a, b));
                hi = std::min(hi, std::max(a, b));
            }
        }
        if (ok && std::isfinite(lo) && std::isfinite(hi) && hi >= lo) {
            out.push_back({{{center[0] + lo * d[0], center[1] + lo * d[1]},
                            {center[0] + hi * d[0], center[1] + hi * d[1]}}});
        }
    }
    return out;
}

// ===========================================================================
// Photoshop .abr Importer (after PhotoCraft crates/psd/src/abr.rs & crates/io/src/abr_map.rs)
// ===========================================================================

namespace {

struct AbrRd {
    const uint8_t* b = nullptr;
    size_t len = 0;
    size_t p = 0;
    size_t left() const { return p <= len ? (len - p) : 0; }
    bool take(size_t n, const uint8_t*& out) {
        if (n > left()) return false;
        out = b + p;
        p += n;
        return true;
    }
    bool u8(uint8_t& v) { const uint8_t* s; if (!take(1, s)) return false; v = s[0]; return true; }
    bool u16(uint16_t& v) { const uint8_t* s; if (!take(2, s)) return false; v = (uint16_t)((s[0] << 8) | s[1]); return true; }
    bool u32(uint32_t& v) { const uint8_t* s; if (!take(4, s)) return false; v = ((uint32_t)s[0] << 24) | ((uint32_t)s[1] << 16) | ((uint32_t)s[2] << 8) | s[3]; return true; }
    bool i32(int32_t& v) { uint32_t u = 0; if (!u32(u)) return false; v = (int32_t)u; return true; }
    bool skip(size_t n) { const uint8_t* s; return take(n, s); }
};

static bool decodePackBitsRow(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen) {
    size_t si = 0, di = 0;
    while (di < dstLen && si < srcLen) {
        const int8_t hdr = (int8_t)src[si++];
        if (hdr >= 0) {
            const size_t cnt = (size_t)hdr + 1;
            if (si + cnt > srcLen || di + cnt > dstLen) return false;
            std::memcpy(dst + di, src + si, cnt);
            si += cnt; di += cnt;
        } else if (hdr != -128) {
            const size_t cnt = (size_t)(1 - (int)hdr);
            if (si >= srcLen || di + cnt > dstLen) return false;
            std::memset(dst + di, src[si++], cnt);
            di += cnt;
        }
    }
    return di == dstLen;
}

static bool readAbrSampleBody(AbrRd& r, GrayTile& outTile, std::string& warn) {
    int32_t top = 0, left = 0, bottom = 0, right = 0;
    if (!r.i32(top) || !r.i32(left) || !r.i32(bottom) || !r.i32(right)) { warn = "truncated sample bounds"; return false; }
    const int64_t w = (int64_t)right - (int64_t)left;
    const int64_t h = (int64_t)bottom - (int64_t)top;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) { warn = "invalid sample bounds"; return false; }
    uint16_t depth = 0; uint8_t comp = 0;
    if (!r.u16(depth) || !r.u8(comp)) { warn = "truncated sample header"; return false; }
    if (depth != 8 && depth != 16) { warn = "unsupported sample depth"; return false; }
    const size_t rowBytes = (size_t)w * (depth == 16 ? 2 : 1);
    const size_t totalBytes = rowBytes * (size_t)h;
    if (totalBytes > (64u << 20)) { warn = "sample exceeds size cap"; return false; }
    std::vector<uint8_t> raw(totalBytes, 0);
    if (comp == 0) {
        const uint8_t* ptr = nullptr;
        if (!r.take(totalBytes, ptr)) { warn = "truncated raw sample"; return false; }
        std::memcpy(raw.data(), ptr, totalBytes);
    } else if (comp == 1) {
        std::vector<uint16_t> rowLens((size_t)h, 0);
        for (size_t y = 0; y < (size_t)h; ++y) {
            if (!r.u16(rowLens[y])) { warn = "truncated RLE row table"; return false; }
        }
        for (size_t y = 0; y < (size_t)h; ++y) {
            const uint8_t* rptr = nullptr;
            if (!r.take(rowLens[y], rptr)) { warn = "truncated RLE row data"; return false; }
            if (!decodePackBitsRow(rptr, rowLens[y], raw.data() + y * rowBytes, rowBytes)) {
                warn = "bad PackBits row"; return false;
            }
        }
    } else {
        warn = "unsupported compression";
        return false;
    }
    auto data = std::make_shared<std::vector<uint16_t>>((size_t)w * (size_t)h, 0);
    if (depth == 8) {
        for (size_t i = 0; i < data->size(); ++i) (*data)[i] = (uint16_t)raw[i] * 257u;
    } else {
        for (size_t i = 0; i < data->size(); ++i) (*data)[i] = (uint16_t)((raw[i * 2] << 8) | raw[i * 2 + 1]);
    }
    outTile = GrayTile{(uint32_t)w, (uint32_t)h, std::move(data)};
    return true;
}

static double descNum(const Psd::Descriptor* d, const char* key, double def) {
    if (!d) return def;
    const Psd::Value* v = d->get(key);
    if (!v) return def;
    if (v->kind == Psd::Value::Double || v->kind == Psd::Value::UnitFloat) return v->dbl;
    if (v->kind == Psd::Value::Integer) return (double)v->i32;
    if (v->kind == Psd::Value::LargeInteger) return (double)v->i64;
    return def;
}

static bool descBool(const Psd::Descriptor* d, const char* key, bool def) {
    if (!d) return def;
    const Psd::Value* v = d->get(key);
    return (v && v->kind == Psd::Value::Boolean) ? v->boolean : def;
}

static std::string descStr(const Psd::Descriptor* d, const char* key) {
    if (!d) return {};
    const Psd::Value* v = d->get(key);
    if (!v) return {};
    if (v->kind == Psd::Value::Text) return v->text.toStringLossy();
    return {};
}

} // namespace

// after PhotoCraft (crates/psd/src/abr.rs parse & crates/io/src/abr_map.rs)
bool loadAbrBytes(const uint8_t* data, size_t len, const std::string& groupName,
                  std::vector<BrushPreset>& outPresets, std::vector<std::string>& warnings, std::string& err) {
    AbrRd r{data, len, 0};
    uint16_t version = 0;
    if (!r.u16(version)) { err = "ABR file too short"; return false; }
    const std::string grp = groupName.empty() ? "Imported" : groupName;

    if (version == 1 || version == 2) {
        uint16_t count = 0;
        if (!r.u16(count)) { err = "ABR v1/v2 missing brush count"; return false; }
        for (uint16_t i = 0; i < count; ++i) {
            if (r.left() < 6) { warnings.push_back("ABR ended early"); break; }
            uint16_t ty = 0; uint32_t blen = 0;
            if (!r.u16(ty) || !r.u32(blen)) break;
            const uint8_t* body = nullptr;
            if (!r.take(blen, body)) { warnings.push_back("truncated ABR brush"); break; }
            AbrRd b{body, blen, 0};
            if (ty == 1) {
                uint32_t misc = 0; uint16_t spacing = 0, diam = 0, round = 0, hard = 0, angU = 0;
                if (!b.u32(misc) || !b.u16(spacing) || !b.u16(diam) || !b.u16(round) || !b.u16(angU) || !b.u16(hard)) continue;
                BrushPreset p;
                p.name = "ABR Computed " + std::to_string(i + 1);
                p.group = grp;
                p.brush.size = std::clamp((float)diam, 1.0f, MAX_BRUSH_SIZE);
                p.brush.hardness = std::clamp((float)hard / 100.0f, 0.0f, 1.0f);
                p.brush.roundness = std::clamp((float)round / 100.0f, 0.01f, 1.0f);
                p.brush.angle = (float)(int16_t)angU;
                p.brush.spacingEnabled = spacing > 0;
                p.brush.spacing = spacing > 0 ? std::clamp((float)spacing / 100.0f, 0.01f, 10.0f) : 0.25f;
                outPresets.push_back(std::move(p));
            } else if (ty == 2) {
                uint32_t misc = 0; uint16_t spacing = 0;
                if (!b.u32(misc) || !b.u16(spacing)) continue;
                std::string name;
                if (version == 2) {
                    uint32_t nChars = 0;
                    if (!b.u32(nChars) || nChars > 4096) continue;
                    std::vector<uint16_t> units(nChars);
                    bool ok = true;
                    for (uint32_t k = 0; k < nChars; ++k) if (!b.u16(units[k])) { ok = false; break; }
                    if (!ok) continue;
                    Psd::UnicodeString us; us.units = std::move(units);
                    name = us.toStringLossy();
                }
                uint8_t aa = 1;
                if (!b.u8(aa) || !b.skip(8)) continue;
                GrayTile tile; std::string w;
                if (!readAbrSampleBody(b, tile, w)) { warnings.push_back(w); continue; }
                BrushPreset p;
                p.name = name.empty() ? ("ABR Sampled " + std::to_string(i + 1)) : name;
                p.group = grp;
                p.brush.size = std::clamp((float)std::max(tile.width, tile.height), 1.0f, MAX_BRUSH_SIZE);
                p.brush.tip = TipShape::fromTile(std::move(tile));
                p.brush.aliased = (aa == 0);
                p.brush.spacingEnabled = spacing > 0;
                p.brush.spacing = spacing > 0 ? std::clamp((float)spacing / 100.0f, 0.01f, 10.0f) : 0.25f;
                outPresets.push_back(std::move(p));
            }
        }
        return true;
    }

    if (version >= 6 && version <= 10) {
        uint16_t sub = 0;
        if (!r.u16(sub)) { err = "ABR v6+ missing subversion"; return false; }
        std::unordered_map<std::string, GrayTile> samplesById;
        std::vector<std::pair<std::string, GrayTile>> samplesOrder;
        std::vector<std::shared_ptr<Psd::Descriptor>> descPresets;
        std::vector<std::vector<std::string>> folders;

        while (r.left() >= 12) {
            const uint8_t* sig = nullptr;
            if (!r.take(4, sig)) break;
            if (std::memcmp(sig, "8BIM", 4) != 0) break;
            const uint8_t* key = nullptr;
            uint32_t slen = 0;
            if (!r.take(4, key) || !r.u32(slen)) break;
            const uint8_t* sdata = nullptr;
            if (!r.take(slen, sdata)) { warnings.push_back("truncated ABR section"); break; }
            const size_t pad = (4 - (slen & 3)) & 3;
            if (pad && r.left() >= pad) r.skip(pad);

            if (std::memcmp(key, "samp", 4) == 0) {
                AbrRd sr{sdata, slen, 0};
                while (sr.left() >= 4) {
                    uint32_t elen = 0;
                    if (!sr.u32(elen) || elen == 0) break;
                    const size_t padded = (elen + 3u) & ~3u;
                    const uint8_t* ebody = nullptr;
                    const size_t toRead = std::min(padded, sr.left());
                    if (!sr.take(toRead, ebody) || toRead < elen) break;
                    AbrRd eb{ebody, elen, 0};
                    uint8_t idLen = 0;
                    const uint8_t* idBytes = nullptr;
                    if (!eb.u8(idLen) || !eb.take(idLen, idBytes)) continue;
                    std::string id((const char*)idBytes, idLen);
                    if (!eb.skip(sub == 1 ? 10 : 264)) continue;
                    GrayTile tile; std::string w;
                    if (readAbrSampleBody(eb, tile, w)) {
                        samplesById[id] = tile;
                        samplesOrder.emplace_back(id, std::move(tile));
                    } else {
                        warnings.push_back(w);
                    }
                }
            } else if (std::memcmp(key, "desc", 4) == 0) {
                Psd::VersionedDescriptor vd; size_t consumed = 0;
                if (Psd::VersionedDescriptor::parsePrefix(sdata, slen, vd, consumed).ok()) {
                    const Psd::Value* brsh = vd.descriptor.get("Brsh");
                    if (brsh && brsh->kind == Psd::Value::List) {
                        for (const auto& item : brsh->list) {
                            if (item.kind == Psd::Value::DescriptorObj && item.desc) {
                                descPresets.push_back(item.desc);
                            }
                        }
                    }
                }
            } else if (std::memcmp(key, "phry", 4) == 0) {
                Psd::VersionedDescriptor vd; size_t consumed = 0;
                if (Psd::VersionedDescriptor::parsePrefix(sdata, slen, vd, consumed).ok()) {
                    const Psd::Value* hier = vd.descriptor.get("hierarchy");
                    if (hier && hier->kind == Psd::Value::List) {
                        std::vector<std::string> stack;
                        for (const auto& item : hier->list) {
                            if (item.kind != Psd::Value::DescriptorObj || !item.desc) continue;
                            if (item.desc->classId.is("Grup")) {
                                std::string nm = descStr(item.desc.get(), "Nm  ");
                                stack.push_back(nm.empty() ? "Group" : nm);
                            } else if (item.desc->classId.is("groupEnd")) {
                                if (!stack.empty()) stack.pop_back();
                            } else if (item.desc->classId.is("preset")) {
                                folders.push_back(stack);
                            }
                        }
                    }
                }
            }
        }

        if (!descPresets.empty()) {
            for (size_t i = 0; i < descPresets.size(); ++i) {
                const Psd::Descriptor* pd = descPresets[i].get();
                BrushPreset p;
                p.group = grp;
                p.name = descStr(pd, "Nm  ");
                if (p.name.empty()) p.name = "ABR Brush " + std::to_string(i + 1);
                if (i < folders.size()) p.folder = folders[i];

                const Psd::Value* brV = pd->get("Brsh");
                const Psd::Descriptor* br = (brV && brV->kind == Psd::Value::DescriptorObj) ? brV->desc.get() : nullptr;
                if (br) {
                    p.brush.size = std::clamp((float)descNum(br, "Dmtr", 30.0), 1.0f, MAX_BRUSH_SIZE);
                    p.brush.hardness = std::clamp((float)descNum(br, "Hrdn", 100.0) / 100.0f, 0.0f, 1.0f);
                    p.brush.angle = (float)descNum(br, "Angl", 0.0);
                    p.brush.roundness = std::clamp((float)descNum(br, "Rndn", 100.0) / 100.0f, 0.01f, 1.0f);
                    p.brush.spacing = std::clamp((float)descNum(br, "Spcn", 25.0) / 100.0f, 0.01f, 10.0f);
                    p.brush.flipX = descBool(br, "flipX", false);
                    p.brush.flipY = descBool(br, "flipY", false);
                    const std::string sampId = descStr(br, "sampledData");
                    if (!sampId.empty()) {
                        auto it = samplesById.find(sampId);
                        if (it != samplesById.end()) p.brush.tip = TipShape::fromTile(it->second);
                    }
                }
                p.brush.shapeDynamics.enabled = descBool(pd, "useTipDynamics", false);
                p.brush.scattering.enabled = descBool(pd, "useScatter", false);
                if (p.brush.scattering.enabled) {
                    p.brush.scattering.scatter.jitter = std::clamp((float)descNum(pd, "Sct ", 0.0) / 100.0f, 0.0f, MAX_SCATTER);
                    p.brush.scattering.bothAxes = descBool(pd, "BthA", false);
                    p.brush.scattering.count = std::clamp<uint32_t>((uint32_t)descNum(pd, "Cnt ", 1.0), 1, 16);
                }
                p.brush.texture.enabled = descBool(pd, "useTexture", false);
                p.brush.colorDynamics.enabled = descBool(pd, "useColorDynamics", false);
                p.brush.transfer.enabled = descBool(pd, "usePaintDynamics", false);
                p.brush.noise = descBool(pd, "Nose", false);
                p.brush.wetEdges = descBool(pd, "Wtdg", false);
                p.brush.buildUp = descBool(pd, "Rpt ", false);
                p.brush.smoothing.enabled = descBool(pd, "Smoo", true);
                outPresets.push_back(std::move(p));
            }
        } else {
            // Fallback: import sampled tips directly when no desc section exists
            for (size_t i = 0; i < samplesOrder.size(); ++i) {
                BrushPreset p;
                p.group = grp;
                p.name = "ABR Tip " + std::to_string(i + 1);
                const auto& tile = samplesOrder[i].second;
                p.brush.size = std::clamp((float)std::max(tile.width, tile.height), 1.0f, MAX_BRUSH_SIZE);
                p.brush.tip = TipShape::fromTile(tile);
                outPresets.push_back(std::move(p));
            }
        }
        return true;
    }

    err = "Unsupported ABR version " + std::to_string(version);
    return false;
}

bool loadAbrFile(const std::string& path, std::vector<BrushPreset>& outPresets,
                 std::vector<std::string>& warnings, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { err = "Cannot open ABR file: " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string stem = path;
    const size_t slash = stem.find_last_of("/\\");
    if (slash != std::string::npos) stem = stem.substr(slash + 1);
    const size_t dot = stem.find_last_of('.');
    if (dot != std::string::npos) stem = stem.substr(0, dot);
    return loadAbrBytes(bytes.data(), bytes.size(), stem, outPresets, warnings, err);
}

// Capture a grayscale sampled tip from the document's selection or active composite.
bool captureSampledTipFromDoc(const Doc& doc, GrayTile& outTip, float& outSize) {
    if (doc.w <= 0 || doc.h <= 0) return false;
    Image comp(doc.w, doc.h);
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);
    if (comp.w <= 0 || comp.h <= 0) return false;
    int x0 = 0, y0 = 0, x1 = comp.w, y1 = comp.h;
    if (doc.hasSel()) {
        x0 = comp.w; y0 = comp.h; x1 = 0; y1 = 0;
        for (int y = 0; y < comp.h; ++y) {
            for (int x = 0; x < comp.w; ++x) {
                if (doc.sel[(size_t)y * comp.w + x] > 0) {
                    x0 = std::min(x0, x); y0 = std::min(y0, y);
                    x1 = std::max(x1, x + 1); y1 = std::max(y1, y + 1);
                }
            }
        }
        if (x1 <= x0 || y1 <= y0) return false;
    }
    const int w = std::min(512, x1 - x0);
    const int h = std::min(512, y1 - y0);
    if (w <= 0 || h <= 0) return false;
    const float sx = (float)(x1 - x0) / (float)w;
    const float sy = (float)(y1 - y0) / (float)h;
    outTip = GrayTile::fromFn((uint32_t)w, (uint32_t)h, [&](uint32_t x, uint32_t y) {
        const int px = std::clamp(x0 + (int)((x + 0.5f) * sx), 0, comp.w - 1);
        const int py = std::clamp(y0 + (int)((y + 0.5f) * sy), 0, comp.h - 1);
        const uint8_t* p = &comp.px[((size_t)py * comp.w + px) * 4];
        const float lum = (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / 255.0f;
        const float a = p[3] / 255.0f;
        const float selW = doc.hasSel() ? (doc.sel[(size_t)py * comp.w + px] / 255.0f) : 1.0f;
        // Dark pixels on opaque background = full paint (Photoshop's Define Brush Preset convention)
        return std::clamp((1.0f - lum) * a * selW, 0.0f, 1.0f);
    });
    outSize = std::clamp((float)std::max(x1 - x0, y1 - y0), 4.0f, MAX_BRUSH_SIZE);
    return true;
}

} // namespace BrushEngine
