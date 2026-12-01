// Chimera - Auto-Align Layers, feature matching, direct intensity registration and panorama alignment.
// Ported from PhotoCraft (crates/algo/src/photo_util.rs, transform.rs, features.rs, direct.rs,
// panorama.rs; crates/engine/src/cmd/photo_cmds.rs, align_cmds.rs).
#include "merge.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace Merge {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 6.28318530717958647692;
constexpr double kSqrt2 = 1.41421356237309504880;
constexpr double kDegToRad = kPi / 180.0;

inline size_t divCeil(size_t a, size_t b) { return b == 0 ? 0 : (a + b - 1) / b; }

inline uint32_t popcount64(uint64_t x) {
    x = x - ((x >> 1) & 0x5555555555555555ULL);
    x = (x & 0x3333333333333333ULL) + ((x >> 2) & 0x3333333333333333ULL);
    return uint32_t((((x + (x >> 4)) & 0x0F0F0F0F0F0F0F0FULL) * 0x0101010101010101ULL) >> 56);
}

inline int64_t clampI64(int64_t v, int64_t lo, int64_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline double clampD(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float clampF(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// Total-order comparison for finite/NaN floats matching Rust's f64::total_cmp for sorting.
inline bool totalLessD(double a, double b) {
    if (std::isnan(a)) return false;
    if (std::isnan(b)) return true;
    return a < b;
}

inline bool totalLessF(float a, float b) {
    if (std::isnan(a)) return false;
    if (std::isnan(b)) return true;
    return a < b;
}

} // namespace

// ---------- numeric helpers (after PhotoCraft crates/algo/src/photo_util.rs) ----------

// after PhotoCraft (crates/algo/src/photo_util.rs splitmix64)
uint64_t splitmix64(uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// after PhotoCraft (crates/algo/src/photo_util.rs solve_dense)
std::optional<std::vector<double>> solveDense(size_t n, std::vector<double> a, std::vector<double> b) {
    if (n == 0) return std::vector<double>{};
    if (a.size() < n * n || b.size() < n) return std::nullopt;
    for (size_t col = 0; col < n; ++col) {
        size_t piv = col;
        double bestAbs = std::fabs(a[col * n + col]);
        for (size_t r = col + 1; r < n; ++r) {
            const double v = std::fabs(a[r * n + col]);
            if (v > bestAbs) {
                bestAbs = v;
                piv = r;
            }
        }
        if (!(bestAbs >= 1e-14)) return std::nullopt;
        if (piv != col) {
            for (size_t k = 0; k < n; ++k) std::swap(a[col * n + k], a[piv * n + k]);
            std::swap(b[col], b[piv]);
        }
        const double d = a[col * n + col];
        for (size_t r = col + 1; r < n; ++r) {
            const double f = a[r * n + col] / d;
            if (f == 0.0) continue;
            for (size_t k = col; k < n; ++k) a[r * n + k] -= f * a[col * n + k];
            b[r] -= f * b[col];
        }
    }
    std::vector<double> x(n, 0.0);
    for (size_t ri = n; ri-- > 0;) {
        double s = 0.0;
        for (size_t k = ri + 1; k < n; ++k) s += a[ri * n + k] * x[k];
        x[ri] = (b[ri] - s) / a[ri * n + ri];
        if (!std::isfinite(x[ri])) return std::nullopt;
    }
    return x;
}

// after PhotoCraft (crates/algo/src/photo_util.rs Normal)
Normal::Normal(size_t n_) : n(n_), ata(n_ * n_, 0.0), atb(n_, 0.0) {}

void Normal::add(const std::vector<std::pair<size_t, double>>& row, double rhs, double w) {
    const double w2 = w * w;
    for (const auto& [i, a] : row) {
        atb[i] += w2 * a * rhs;
        for (const auto& [j, b] : row) {
            ata[i * n + j] += w2 * a * b;
        }
    }
}

std::optional<std::vector<double>> Normal::solve() const {
    return solveDense(n, ata, atb);
}

// after PhotoCraft (crates/algo/src/photo_util.rs bilinear)
float bilinear(const float* buf, size_t w, size_t h, size_t ch, size_t c, float x, float y) {
    if (w == 0 || h == 0) return 0.0f;
    x = clampF(x, 0.0f, float(w - 1));
    y = clampF(y, 0.0f, float(h - 1));
    const size_t x0 = size_t(std::floor(x));
    const size_t y0 = size_t(std::floor(y));
    const size_t x1 = (std::min)(x0 + 1, w - 1);
    const size_t y1 = (std::min)(y0 + 1, h - 1);
    const float tx = x - float(x0);
    const float ty = y - float(y0);
    auto p = [&](size_t xx, size_t yy) { return buf[(yy * w + xx) * ch + c]; };
    const float top = p(x0, y0) + (p(x1, y0) - p(x0, y0)) * tx;
    const float bot = p(x0, y1) + (p(x1, y1) - p(x0, y1)) * tx;
    return top + (bot - top) * ty;
}

// after PhotoCraft (crates/algo/src/photo_util.rs catmull_rom)
std::array<float, 4> catmullRom(float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return {
        -0.5f * t3 + t2 - 0.5f * t,
        1.5f * t3 - 2.5f * t2 + 1.0f,
        -1.5f * t3 + 2.0f * t2 + 0.5f * t,
        0.5f * t3 - 0.5f * t2,
    };
}

// ---------- Homography & resampling (after PhotoCraft crates/algo/src/transform.rs) ----------

// after PhotoCraft (crates/algo/src/transform.rs Homography::is_identity)
bool Homography::isIdentity() const {
    if (std::fabs(m[8]) < 1e-12) return false;
    const double invW = 1.0 / m[8];
    return std::fabs(m[0] * invW - 1.0) < 1e-9 &&
           std::fabs(m[4] * invW - 1.0) < 1e-9 &&
           std::fabs(m[1] * invW) < 1e-9 &&
           std::fabs(m[2] * invW) < 1e-9 &&
           std::fabs(m[3] * invW) < 1e-9 &&
           std::fabs(m[5] * invW) < 1e-9 &&
           std::fabs(m[6] * invW) < 1e-9 &&
           std::fabs(m[7] * invW) < 1e-9;
}

// after PhotoCraft (crates/algo/src/transform.rs Homography::apply)
std::pair<double, double> Homography::apply(double x, double y) const {
    const double ww = m[6] * x + m[7] * y + m[8];
    return {(m[0] * x + m[1] * y + m[2]) / ww, (m[3] * x + m[4] * y + m[5]) / ww};
}

// after PhotoCraft (crates/algo/src/transform.rs Homography::front_side)
double Homography::frontSide(const std::array<double, 4>& r) const {
    const std::pair<double, double> pts[4] = {{r[0], r[1]}, {r[2], r[1]}, {r[2], r[3]}, {r[0], r[3]}};
    int ahead = 0;
    for (const auto& [x, y] : pts) {
        if (w(x, y) > 0.0) ++ahead;
    }
    if (ahead >= 3) return 1.0;
    if (ahead <= 1) return -1.0;
    return w((r[0] + r[2]) * 0.5, (r[1] + r[3]) * 0.5) >= 0.0 ? 1.0 : -1.0;
}

// after PhotoCraft (crates/algo/src/transform.rs Homography::mul)
Homography Homography::mul(const Homography& o) const {
    Homography r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            r.m[i * 3 + j] = m[i * 3 + 0] * o.m[0 * 3 + j] +
                             m[i * 3 + 1] * o.m[1 * 3 + j] +
                             m[i * 3 + 2] * o.m[2 * 3 + j];
        }
    }
    return r;
}

// after PhotoCraft (crates/algo/src/transform.rs Homography::inverse)
std::optional<Homography> Homography::inverse() const {
    const double c[9] = {
        m[4] * m[8] - m[5] * m[7],
        m[2] * m[7] - m[1] * m[8],
        m[1] * m[5] - m[2] * m[4],
        m[5] * m[6] - m[3] * m[8],
        m[0] * m[8] - m[2] * m[6],
        m[2] * m[3] - m[0] * m[5],
        m[3] * m[7] - m[4] * m[6],
        m[1] * m[6] - m[0] * m[7],
        m[0] * m[4] - m[1] * m[3],
    };
    const double det = m[0] * c[0] + m[1] * c[3] + m[2] * c[6];
    if (std::fabs(det) < 1e-12) return std::nullopt;
    Homography inv;
    for (int i = 0; i < 9; ++i) inv.m[i] = c[i] / det;
    return inv;
}

// after PhotoCraft (crates/algo/src/transform.rs Homography::square_to_quad & rect_to_quad)
std::optional<Homography> Homography::rectToQuad(const std::array<double, 4>& r, const std::array<std::array<double, 2>, 4>& quad) {
    const double rw = r[2] - r[0];
    const double rh = r[3] - r[1];
    if (rw <= 0.0 || rh <= 0.0) return std::nullopt;
    const double x0 = quad[0][0], y0 = quad[0][1];
    const double x1 = quad[1][0], y1 = quad[1][1];
    const double x2 = quad[2][0], y2 = quad[2][1];
    const double x3 = quad[3][0], y3 = quad[3][1];
    const double sx = x0 - x1 + x2 - x3;
    const double sy = y0 - y1 + y2 - y3;
    Homography sq;
    if (std::fabs(sx) < 1e-12 && std::fabs(sy) < 1e-12) {
        sq.m = {x1 - x0, x3 - x0, x0, y1 - y0, y3 - y0, y0, 0.0, 0.0, 1.0};
    } else {
        const double dx1 = x1 - x2, dx2 = x3 - x2;
        const double dy1 = y1 - y2, dy2 = y3 - y2;
        const double den = dx1 * dy2 - dx2 * dy1;
        if (std::fabs(den) < 1e-12) return std::nullopt;
        const double g = (sx * dy2 - dx2 * sy) / den;
        const double h = (dx1 * sy - sx * dy1) / den;
        sq.m = {x1 - x0 + g * x1, x3 - x0 + h * x3, x0, y1 - y0 + g * y1, y3 - y0 + h * y3, y0, g, h, 1.0};
    }
    const Homography toUnit{{1.0 / rw, 0.0, -r[0] / rw, 0.0, 1.0 / rh, -r[1] / rh, 0.0, 0.0, 1.0}};
    return sq.mul(toUnit);
}

// after PhotoCraft (crates/algo/src/transform.rs Homography::local_scale)
double Homography::localScale(double x, double y) const {
    const double e = 0.5;
    const auto a = apply(x - e, y);
    const auto b = apply(x + e, y);
    const auto c = apply(x, y - e);
    const auto d = apply(x, y + e);
    const double jx0 = b.first - a.first, jx1 = b.second - a.second;
    const double jy0 = d.first - c.first, jy1 = d.second - c.second;
    return std::sqrt(std::fabs(jx0 * jy1 - jx1 * jy0));
}

// after PhotoCraft (crates/algo/src/transform.rs Interp::parse)
Interp parseInterp(const std::string& s) {
    if (s == "nearest" || s == "nearestNeighbor") return Interp::Nearest;
    if (s == "bilinear") return Interp::Bilinear;
    return Interp::Bicubic;
}

// after PhotoCraft (crates/algo/src/transform.rs bicubic)
// Photoshop's Keys cubic at a = -0.75.
std::array<double, 4> bicubicWeights(double t) {
    static constexpr double A = -0.75;
    auto nearW = [](double x) { return (A + 2.0) * x * x * x - (A + 3.0) * x * x + 1.0; };
    auto farW = [](double x) { return A * (x * x * x - 5.0 * x * x + 8.0 * x - 4.0); };
    return {farW(1.0 + t), nearW(t), nearW(1.0 - t), farW(2.0 - t)};
}

// ---------- feature detection, descriptors and RANSAC (after PhotoCraft crates/algo/src/features.rs) ----------

// after PhotoCraft (crates/algo/src/features.rs blur)
std::vector<float> boxBlur(size_t w, size_t h, const float* v, size_t r) {
    if (w == 0 || h == 0) return {};
    const float den = float(2 * r + 1);
    std::vector<float> tmp(w * h, 0.0f);
    const int64_t ri = int64_t(r);
    const int64_t wi = int64_t(w);
    const int64_t hi = int64_t(h);
    for (size_t line = 0; line < h; ++line) {
        const float* src = v + line * w;
        float* dst = tmp.data() + line * w;
        auto at = [&](int64_t k) { return src[size_t(clampI64(k, 0, wi - 1))]; };
        float acc = 0.0f;
        for (int64_t k = -ri; k <= ri; ++k) acc += at(k);
        for (size_t k = 0; k < w; ++k) {
            dst[k] = acc / den;
            acc += at(int64_t(k) + ri + 1) - at(int64_t(k) - ri);
        }
    }
    std::vector<float> dst(w * h, 0.0f);
    constexpr size_t kBand = 64;
    std::vector<float> acc(kBand, 0.0f);
    for (size_t x0 = 0; x0 < w; x0 += kBand) {
        const size_t bw = (std::min)(kBand, w - x0);
        acc.assign(bw, 0.0f);
        auto rowPtr = [&](int64_t k) -> const float* {
            return tmp.data() + size_t(clampI64(k, 0, hi - 1)) * w + x0;
        };
        for (int64_t k = -ri; k <= ri; ++k) {
            const float* rp = rowPtr(k);
            for (size_t i = 0; i < bw; ++i) acc[i] += rp[i];
        }
        for (size_t k = 0; k < h; ++k) {
            const float* add = rowPtr(int64_t(k) + ri + 1);
            const float* sub = rowPtr(int64_t(k) - ri);
            float* outRow = dst.data() + k * w + x0;
            for (size_t i = 0; i < bw; ++i) {
                outRow[i] = acc[i] / den;
                acc[i] += add[i] - sub[i];
            }
        }
    }
    return dst;
}

// after PhotoCraft (crates/algo/src/features.rs harris)
std::vector<Corner> harris(size_t w, size_t h, const float* img, size_t maxCorners, float minDist, const uint8_t* valid) {
    if (w < 2 * PATCH_RADIUS + 3 || h < 2 * PATCH_RADIUS + 3) return {};
    std::vector<float> xx(w * h, 0.0f), yy(w * h, 0.0f), xy(w * h, 0.0f);
    for (size_t y = 1; y + 1 < h; ++y) {
        for (size_t x = 1; x + 1 < w; ++x) {
            auto p = [&](int dx, int dy) { return img[size_t(int64_t(y) + dy) * w + size_t(int64_t(x) + dx)]; };
            const float gx = (p(1, -1) + 2.0f * p(1, 0) + p(1, 1)) - (p(-1, -1) + 2.0f * p(-1, 0) + p(-1, 1));
            const float gy = (p(-1, 1) + 2.0f * p(0, 1) + p(1, 1)) - (p(-1, -1) + 2.0f * p(0, -1) + p(1, -1));
            const size_t i = y * w + x;
            xx[i] = gx * gx;
            yy[i] = gy * gy;
            xy[i] = gx * gy;
        }
    }
    xx = boxBlur(w, h, boxBlur(w, h, xx.data(), 1).data(), 1);
    yy = boxBlur(w, h, boxBlur(w, h, yy.data(), 1).data(), 1);
    xy = boxBlur(w, h, boxBlur(w, h, xy.data(), 1).data(), 1);

    std::vector<float> resp(w * h, 0.0f);
    float peak = 0.0f;
    for (size_t i = 0; i < w * h; ++i) {
        const float tr = xx[i] + yy[i];
        const float v = xx[i] * yy[i] - xy[i] * xy[i] - 0.04f * tr * tr;
        resp[i] = v;
        if (v > peak) peak = v;
    }
    if (peak <= 0.0f) return {};

    const size_t margin = PATCH_RADIUS + 1;
    std::vector<Corner> cand;
    for (size_t y = margin; y < h - margin; ++y) {
        for (size_t x = margin; x < w - margin; ++x) {
            const float v = resp[y * w + x];
            if (v < peak * 0.01f) continue;
            bool isMax = true;
            for (int dy = -1; dy <= 1 && isMax; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    if (resp[size_t(int64_t(y) + dy) * w + size_t(int64_t(x) + dx)] > v) {
                        isMax = false;
                        break;
                    }
                }
            }
            if (!isMax) continue;
            if (valid) {
                bool ok = true;
                for (size_t py = y - PATCH_RADIUS; py <= y + PATCH_RADIUS && ok; py += 5) {
                    for (size_t px = x - PATCH_RADIUS; px <= x + PATCH_RADIUS; px += 5) {
                        if (!valid[py * w + px]) {
                            ok = false;
                            break;
                        }
                    }
                }
                if (!ok) continue;
            }
            cand.push_back(Corner{float(x), float(y), v});
        }
    }
    std::sort(cand.begin(), cand.end(), [](const Corner& a, const Corner& b) {
        if (a.score != b.score) return totalLessF(b.score, a.score);
        if (a.y != b.y) return totalLessF(a.y, b.y);
        return totalLessF(a.x, b.x);
    });

    const float cell = (std::max)(minDist, 1.0f);
    const size_t gw = size_t(std::ceil(float(w) / cell)) + 1;
    const size_t gh = size_t(std::ceil(float(h) / cell)) + 1;
    std::vector<std::vector<std::pair<float, float>>> grid(gw * gh);
    std::vector<Corner> out;
    out.reserve((std::min)(maxCorners, cand.size()));
    for (const Corner& c : cand) {
        const size_t gx = size_t(c.x / cell);
        const size_t gy = size_t(c.y / cell);
        bool tooClose = false;
        const size_t y0 = gy > 0 ? gy - 1 : 0;
        const size_t y1 = (std::min)(gy + 1, gh - 1);
        const size_t x0 = gx > 0 ? gx - 1 : 0;
        const size_t x1 = (std::min)(gx + 1, gw - 1);
        for (size_t yyCell = y0; yyCell <= y1 && !tooClose; ++yyCell) {
            for (size_t xxCell = x0; xxCell <= x1 && !tooClose; ++xxCell) {
                for (const auto& [px, py] : grid[yyCell * gw + xxCell]) {
                    if (std::hypot(px - c.x, py - c.y) < minDist) {
                        tooClose = true;
                        break;
                    }
                }
            }
        }
        if (tooClose) continue;
        grid[gy * gw + gx].push_back({c.x, c.y});
        out.push_back(c);
        if (out.size() >= maxCorners) break;
    }
    return out;
}

// after PhotoCraft (crates/algo/src/features.rs pairs)
static const std::array<std::array<float, 4>, 256>& briefPairs() {
    static const auto table = [] {
        Rng rng(0x0B21EF00ULL);
        auto gauss = [&]() -> float {
            const double u = (std::max)(rng.unit(), 1e-12);
            const double v = rng.unit();
            const double g = std::sqrt(-2.0 * std::log(u)) * std::cos(kTau * v) * 31.0 / 5.0;
            return float(clampD(g, -13.0, 13.0));
        };
        std::array<std::array<float, 4>, 256> p{};
        for (auto& q : p) {
            const float a = gauss();
            const float b = gauss();
            const float c = gauss();
            const float d = gauss();
            q = {a, b, c, d};
        }
        return p;
    }();
    return table;
}

// after PhotoCraft (crates/algo/src/features.rs describe)
std::vector<Descriptor> describe(size_t w, size_t h, const float* img, const std::vector<Corner>& corners, bool upright) {
    if (w == 0 || h == 0) return {};
    const std::vector<float> smooth = boxBlur(w, h, img, 2);
    const int64_t wi = int64_t(w), hi = int64_t(h);
    auto at = [&](float x, float y) -> float {
        const size_t xi = size_t(clampI64(int64_t(std::llround(double(x))), 0, wi - 1));
        const size_t yi = size_t(clampI64(int64_t(std::llround(double(y))), 0, hi - 1));
        return smooth[yi * w + xi];
    };
    const auto& pairs = briefPairs();
    std::vector<Descriptor> out(corners.size(), Descriptor{0, 0, 0, 0});
    const int64_t rad = int64_t(PATCH_RADIUS);
    for (size_t ci = 0; ci < corners.size(); ++ci) {
        const Corner& c = corners[ci];
        float s = 0.0f, co = 1.0f;
        if (!upright) {
            float m10 = 0.0f, m01 = 0.0f;
            for (int64_t dy = -rad; dy <= rad; ++dy) {
                for (int64_t dx = -rad; dx <= rad; ++dx) {
                    if (dx * dx + dy * dy <= rad * rad) {
                        const float v = at(c.x + float(dx), c.y + float(dy));
                        m10 += float(dx) * v;
                        m01 += float(dy) * v;
                    }
                }
            }
            const float ang = std::atan2(m01, m10);
            s = std::sin(ang);
            co = std::cos(ang);
        }
        Descriptor d = {0, 0, 0, 0};
        for (size_t i = 0; i < 256; ++i) {
            const auto& p = pairs[i];
            const float ax = c.x + p[0] * co - p[1] * s;
            const float ay = c.y + p[0] * s + p[1] * co;
            const float bx = c.x + p[2] * co - p[3] * s;
            const float by = c.y + p[2] * s + p[3] * co;
            if (at(ax, ay) < at(bx, by)) {
                d[i / 64] |= (1ULL << (i % 64));
            }
        }
        out[ci] = d;
    }
    return out;
}

// after PhotoCraft (crates/algo/src/features.rs hamming)
uint32_t hamming(const Descriptor& a, const Descriptor& b) {
    return popcount64(a[0] ^ b[0]) + popcount64(a[1] ^ b[1]) + popcount64(a[2] ^ b[2]) + popcount64(a[3] ^ b[3]);
}

// after PhotoCraft (crates/algo/src/features.rs match_descriptors)
std::vector<std::pair<size_t, size_t>> matchDescriptors(const std::vector<Descriptor>& a, const std::vector<Descriptor>& b, float ratio) {
    auto bestOf = [](const Descriptor& d, const std::vector<Descriptor>& set, size_t& outIdx, uint32_t& outD1, uint32_t& outD2) -> bool {
        if (set.empty()) return false;
        size_t firstIdx = 0;
        uint32_t firstD = (std::numeric_limits<uint32_t>::max)();
        uint32_t secondD = (std::numeric_limits<uint32_t>::max)();
        for (size_t j = 0; j < set.size(); ++j) {
            const uint32_t h = hamming(d, set[j]);
            if (h < firstD) {
                secondD = firstD;
                firstD = h;
                firstIdx = j;
            } else if (h < secondD) {
                secondD = h;
            }
        }
        outIdx = firstIdx;
        outD1 = firstD;
        outD2 = secondD;
        return true;
    };
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t i = 0; i < a.size(); ++i) {
        size_t j = 0;
        uint32_t d1 = 0, d2 = 0;
        if (!bestOf(a[i], b, j, d1, d2)) continue;
        if (d1 > 80 || (d2 != (std::numeric_limits<uint32_t>::max)() && float(d1) > ratio * float(d2))) continue;
        size_t back = 0;
        uint32_t bd1 = 0, bd2 = 0;
        if (bestOf(b[j], a, back, bd1, bd2) && back == i) {
            out.push_back({i, j});
        }
    }
    return out;
}

// after PhotoCraft (crates/algo/src/features.rs least_squares & normaliser)
static std::optional<std::vector<double>> leastSquares(const std::vector<std::pair<std::vector<double>, double>>& rows, size_t n) {
    std::vector<double> ata(n * n, 0.0);
    std::vector<double> atb(n, 0.0);
    for (const auto& [r, b] : rows) {
        for (size_t i = 0; i < n; ++i) {
            atb[i] += r[i] * b;
            for (size_t j = 0; j < n; ++j) ata[i * n + j] += r[i] * r[j];
        }
    }
    return solveDense(n, std::move(ata), std::move(atb));
}

static Homography normaliser(const std::vector<std::array<double, 2>>& pts) {
    const double n = double((std::max)(pts.size(), size_t(1)));
    double cx = 0.0, cy = 0.0;
    for (const auto& p : pts) { cx += p[0]; cy += p[1]; }
    cx /= n; cy /= n;
    double d = 0.0;
    for (const auto& p : pts) d += std::hypot(p[0] - cx, p[1] - cy);
    d /= n;
    const double s = d > 1e-12 ? kSqrt2 / d : 1.0;
    return Homography{{s, 0.0, -s * cx, 0.0, s, -s * cy, 0.0, 0.0, 1.0}};
}

// after PhotoCraft (crates/algo/src/features.rs fit)
std::optional<Homography> fitModel(FeatureModel model, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst) {
    const size_t n = (std::min)(src.size(), dst.size());
    if (model == FeatureModel::Translation) {
        if (n == 0) return std::nullopt;
        double tx = 0.0, ty = 0.0;
        for (size_t i = 0; i < n; ++i) {
            tx += dst[i][0] - src[i][0];
            ty += dst[i][1] - src[i][1];
        }
        return Homography{{1.0, 0.0, tx / double(n), 0.0, 1.0, ty / double(n), 0.0, 0.0, 1.0}};
    }
    if (model == FeatureModel::Similarity) {
        if (n < 2) return std::nullopt;
        std::vector<std::pair<std::vector<double>, double>> rows;
        rows.reserve(2 * n);
        for (size_t i = 0; i < n; ++i) {
            rows.push_back({{src[i][0], -src[i][1], 1.0, 0.0}, dst[i][0]});
            rows.push_back({{src[i][1], src[i][0], 0.0, 1.0}, dst[i][1]});
        }
        auto v = leastSquares(rows, 4);
        if (!v) return std::nullopt;
        return Homography{{(*v)[0], -(*v)[1], (*v)[2], (*v)[1], (*v)[0], (*v)[3], 0.0, 0.0, 1.0}};
    }
    if (n < 4) return std::nullopt;
    const Homography ts = normaliser(src);
    const Homography td = normaliser(dst);
    std::vector<std::pair<std::vector<double>, double>> rows;
    rows.reserve(2 * n);
    for (size_t i = 0; i < n; ++i) {
        const auto [x, y] = ts.apply(src[i][0], src[i][1]);
        const auto [u, v] = td.apply(dst[i][0], dst[i][1]);
        rows.push_back({{x, y, 1.0, 0.0, 0.0, 0.0, -u * x, -u * y}, u});
        rows.push_back({{0.0, 0.0, 0.0, x, y, 1.0, -v * x, -v * y}, v});
    }
    auto h = leastSquares(rows, 8);
    if (!h) return std::nullopt;
    const Homography hn{{(*h)[0], (*h)[1], (*h)[2], (*h)[3], (*h)[4], (*h)[5], (*h)[6], (*h)[7], 1.0}};
    auto tdInv = td.inverse();
    if (!tdInv) return std::nullopt;
    const Homography m = tdInv->mul(hn).mul(ts);
    const double k = m.m[8];
    if (std::fabs(k) <= 1e-12) return std::nullopt;
    Homography out;
    for (int i = 0; i < 9; ++i) out.m[i] = m.m[i] / k;
    return out;
}

static size_t minPointsModel(FeatureModel m) {
    switch (m) {
    case FeatureModel::Translation: return 1;
    case FeatureModel::Similarity: return 2;
    case FeatureModel::Homography: return 4;
    }
    return 4;
}

// after PhotoCraft (crates/algo/src/features.rs ransac)
std::optional<std::pair<Homography, std::vector<size_t>>> ransac(
    FeatureModel model, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst,
    size_t iters, double threshold, uint64_t seed) {
    const size_t k = minPointsModel(model);
    const size_t n = (std::min)(src.size(), dst.size());
    if (n < k) return std::nullopt;
    Rng rng(seed ^ 0xA11C0DE5ULL);
    auto inliersOf = [&](const Homography& h) {
        std::vector<size_t> inl;
        for (size_t i = 0; i < n; ++i) {
            const auto [x, y] = h.apply(src[i][0], src[i][1]);
            if (std::isfinite(x) && std::isfinite(y) && std::hypot(x - dst[i][0], y - dst[i][1]) <= threshold) {
                inl.push_back(i);
            }
        }
        return inl;
    };
    bool hasBest = false;
    Homography bestH;
    std::vector<size_t> bestInl;
    std::vector<size_t> idx;
    idx.reserve(k);
    std::vector<std::array<double, 2>> s(k), d(k);
    for (size_t it = 0; it < (std::max)(iters, size_t(1)); ++it) {
        idx.clear();
        if (n == k) {
            for (size_t i = 0; i < k; ++i) idx.push_back(i);
        } else {
            while (idx.size() < k) {
                const size_t pick = rng.below(n);
                if (std::find(idx.begin(), idx.end(), pick) == idx.end()) idx.push_back(pick);
            }
        }
        for (size_t i = 0; i < k; ++i) { s[i] = src[idx[i]]; d[i] = dst[idx[i]]; }
        auto h = fitModel(model, s, d);
        if (!h) continue;
        auto inl = inliersOf(*h);
        if (!hasBest || inl.size() > bestInl.size()) {
            hasBest = true;
            bestH = *h;
            bestInl = std::move(inl);
        }
    }
    if (!hasBest || bestInl.size() < k) return std::nullopt;
    std::vector<std::array<double, 2>> rs, rd;
    rs.reserve(bestInl.size());
    rd.reserve(bestInl.size());
    for (size_t i : bestInl) { rs.push_back(src[i]); rd.push_back(dst[i]); }
    const Homography h2 = fitModel(model, rs, rd).value_or(bestH);
    auto inl2 = inliersOf(h2);
    if (inl2.size() >= bestInl.size()) return std::make_pair(h2, std::move(inl2));
    return std::make_pair(bestH, std::move(bestInl));
}

// after PhotoCraft (crates/algo/src/features.rs register)
std::optional<std::pair<Homography, size_t>> registerPair(
    size_t w, size_t h, const float* reference, const float* moving,
    const uint8_t* validRef, const uint8_t* validMov, FeatureModel model) {
    const bool upright = (model == FeatureModel::Translation);
    const float minDist = clampF(float((std::max)(w, h)) / 60.0f, 4.0f, 24.0f);
    const auto ca = harris(w, h, reference, 600, minDist, validRef);
    const auto cb = harris(w, h, moving, 600, minDist, validMov);
    if (ca.size() < 4 || cb.size() < 4) return std::nullopt;
    const auto da = describe(w, h, reference, ca, upright);
    const auto db = describe(w, h, moving, cb, upright);
    const auto matches = matchDescriptors(db, da, 0.85f);
    std::vector<std::array<double, 2>> src, dst;
    src.reserve(matches.size());
    dst.reserve(matches.size());
    for (const auto& [i, j] : matches) {
        src.push_back({double(cb[i].x), double(cb[i].y)});
        dst.push_back({double(ca[j].x), double(ca[j].y)});
    }
    const double threshold = clampD(double((std::max)(w, h)) / 400.0, 1.5, 4.0);
    auto res = ransac(model, src, dst, 1000, threshold, 7);
    if (!res) return std::nullopt;
    const size_t minInl = (std::max)(minPointsModel(model), size_t(6));
    if (res->second.size() < minInl) return std::nullopt;
    return std::make_pair(res->first, res->second.size());
}

// ---------- panorama alignment (after PhotoCraft crates/algo/src/panorama.rs) ----------

// after PhotoCraft (crates/algo/src/panorama.rs Layout)
std::optional<Layout> parseLayout(const std::string& s) {
    if (s == "auto") return Layout::Auto;
    if (s == "perspective") return Layout::Perspective;
    if (s == "cylindrical") return Layout::Cylindrical;
    if (s == "spherical") return Layout::Spherical;
    if (s == "collage") return Layout::Collage;
    if (s == "reposition") return Layout::Reposition;
    return std::nullopt;
}

const char* layoutName(Layout l) {
    switch (l) {
    case Layout::Auto: return "auto";
    case Layout::Perspective: return "perspective";
    case Layout::Cylindrical: return "cylindrical";
    case Layout::Spherical: return "spherical";
    case Layout::Collage: return "collage";
    case Layout::Reposition: return "reposition";
    }
    return "auto";
}

const char* layoutLabel(Layout l) {
    switch (l) {
    case Layout::Auto: return "Auto";
    case Layout::Perspective: return "Perspective";
    case Layout::Cylindrical: return "Cylindrical";
    case Layout::Spherical: return "Spherical";
    case Layout::Collage: return "Collage";
    case Layout::Reposition: return "Reposition";
    }
    return "Auto";
}

static Projection layoutProjection(Layout l) {
    if (l == Layout::Cylindrical) return Projection::Cylinder;
    if (l == Layout::Spherical) return Projection::Sphere;
    return Projection::Plane;
}

static Motion layoutMotion(Layout l) {
    switch (l) {
    case Layout::Auto:
    case Layout::Perspective: return Motion::Homography;
    case Layout::Cylindrical:
    case Layout::Spherical: return Motion::Euclidean;
    case Layout::Collage: return Motion::Similarity;
    case Layout::Reposition: return Motion::Translation;
    }
    return Motion::Homography;
}

static size_t motionMinPoints(Motion m) {
    switch (m) {
    case Motion::Translation: return 1;
    case Motion::Euclidean:
    case Motion::Similarity: return 2;
    case Motion::Homography: return 4;
    }
    return 4;
}

static size_t motionParamCount(Motion m) {
    switch (m) {
    case Motion::Translation: return 2;
    case Motion::Euclidean: return 3;
    case Motion::Similarity: return 4;
    case Motion::Homography: return 8;
    }
    return 8;
}

static std::vector<double> motionToParams(Motion motion, const Homography& h) {
    std::array<double, 9> m{};
    for (int i = 0; i < 9; ++i) m[i] = h.m[i] / h.m[8];
    switch (motion) {
    case Motion::Translation: return {m[2], m[5]};
    case Motion::Euclidean: return {std::atan2(m[3], m[0]), m[2], m[5]};
    case Motion::Similarity: return {m[0], m[3], m[2], m[5]};
    case Motion::Homography: return {m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7]};
    }
    return {};
}

static Homography motionToHomography(Motion motion, const double* p) {
    switch (motion) {
    case Motion::Translation:
        return Homography{{1.0, 0.0, p[0], 0.0, 1.0, p[1], 0.0, 0.0, 1.0}};
    case Motion::Euclidean: {
        const double s = std::sin(p[0]), c = std::cos(p[0]);
        return Homography{{c, -s, p[1], s, c, p[2], 0.0, 0.0, 1.0}};
    }
    case Motion::Similarity:
        return Homography{{p[0], -p[1], p[2], p[1], p[0], p[3], 0.0, 0.0, 1.0}};
    case Motion::Homography:
        return Homography{{p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], 1.0}};
    }
    return Homography::identity();
}

// after PhotoCraft (crates/algo/src/panorama.rs fit_motion)
std::optional<Homography> fitMotion(Motion motion, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst) {
    switch (motion) {
    case Motion::Translation: return fitModel(FeatureModel::Translation, src, dst);
    case Motion::Similarity: return fitModel(FeatureModel::Similarity, src, dst);
    case Motion::Homography: return fitModel(FeatureModel::Homography, src, dst);
    case Motion::Euclidean: {
        const size_t n = (std::min)(src.size(), dst.size());
        if (n < 2) return std::nullopt;
        const double nf = double(n);
        double cs0 = 0.0, cs1 = 0.0, cd0 = 0.0, cd1 = 0.0;
        for (size_t i = 0; i < n; ++i) {
            cs0 += src[i][0] / nf; cs1 += src[i][1] / nf;
            cd0 += dst[i][0] / nf; cd1 += dst[i][1] / nf;
        }
        double sxx = 0.0, sxy = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double a0 = src[i][0] - cs0, a1 = src[i][1] - cs1;
            const double b0 = dst[i][0] - cd0, b1 = dst[i][1] - cd1;
            sxx += a0 * b0 + a1 * b1;
            sxy += a0 * b1 - a1 * b0;
        }
        const double th = std::atan2(sxy, sxx);
        const double s = std::sin(th), c = std::cos(th);
        return Homography{{c, -s, cd0 - (c * cs0 - s * cs1), s, c, cd1 - (s * cs0 + c * cs1), 0.0, 0.0, 1.0}};
    }
    }
    return std::nullopt;
}

// after PhotoCraft (crates/algo/src/panorama.rs ransac_motion)
std::optional<std::pair<Homography, std::vector<size_t>>> ransacMotion(
    Motion motion, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst,
    size_t iters, double threshold, uint64_t seed) {
    const size_t k = motionMinPoints(motion);
    const size_t n = (std::min)(src.size(), dst.size());
    if (n < k) return std::nullopt;
    Rng rng(seed ^ 0x5EED0FA1ULL);
    auto inliersOf = [&](const Homography& h) {
        std::vector<size_t> inl;
        for (size_t i = 0; i < n; ++i) {
            const auto [x, y] = h.apply(src[i][0], src[i][1]);
            if (std::isfinite(x) && std::isfinite(y) && std::hypot(x - dst[i][0], y - dst[i][1]) <= threshold) {
                inl.push_back(i);
            }
        }
        return inl;
    };
    bool hasBest = false;
    Homography bestH;
    std::vector<size_t> bestInl;
    std::vector<size_t> idx;
    idx.reserve(k);
    std::vector<std::array<double, 2>> s(k), d(k);
    for (size_t it = 0; it < (std::max)(iters, size_t(1)); ++it) {
        idx.clear();
        if (n == k) {
            for (size_t i = 0; i < k; ++i) idx.push_back(i);
        } else {
            while (idx.size() < k) {
                const size_t pick = rng.below(n);
                if (std::find(idx.begin(), idx.end(), pick) == idx.end()) idx.push_back(pick);
            }
        }
        for (size_t i = 0; i < k; ++i) { s[i] = src[idx[i]]; d[i] = dst[idx[i]]; }
        auto h = fitMotion(motion, s, d);
        if (!h) continue;
        auto inl = inliersOf(*h);
        if (!hasBest || inl.size() > bestInl.size()) {
            hasBest = true;
            bestH = *h;
            bestInl = std::move(inl);
        }
    }
    if (!hasBest || bestInl.size() < k) return std::nullopt;
    std::vector<std::array<double, 2>> rs, rd;
    rs.reserve(bestInl.size());
    rd.reserve(bestInl.size());
    for (size_t i : bestInl) { rs.push_back(src[i]); rd.push_back(dst[i]); }
    const Homography h2 = fitMotion(motion, rs, rd).value_or(bestH);
    auto inl2 = inliersOf(h2);
    if (inl2.size() >= bestInl.size()) return std::make_pair(h2, std::move(inl2));
    return std::make_pair(bestH, std::move(bestInl));
}

// after PhotoCraft (crates/algo/src/panorama.rs Placement::project)
std::array<double, 2> Placement::project(double x, double y) const {
    double dx = x - center[0];
    double dy = y - center[1];
    if (k1 != 0.0) {
        const double s = 1.0 + k1 * (dx * dx + dy * dy) / (focal * focal);
        dx *= s;
        dy *= s;
    }
    const double f = focal;
    switch (projection) {
    case Projection::Plane: return {dx, dy};
    case Projection::Cylinder: return {f * std::atan2(dx, f), f * dy / std::hypot(dx, f)};
    case Projection::Sphere: return {f * std::atan2(dx, f), f * std::atan2(dy, std::hypot(dx, f))};
    }
    return {dx, dy};
}

// after PhotoCraft (crates/algo/src/panorama.rs Placement::unproject)
std::optional<std::pair<double, double>> Placement::unproject(double a, double b) const {
    const double f = focal;
    double dx = a, dy = b;
    if (projection == Projection::Cylinder) {
        const double th = a / f;
        if (std::fabs(th) >= 1.55) return std::nullopt;
        dx = f * std::tan(th);
        dy = b / std::cos(th);
    } else if (projection == Projection::Sphere) {
        const double th = a / f;
        const double ph = b / f;
        if (std::fabs(th) >= 1.55 || std::fabs(ph) >= 1.55) return std::nullopt;
        dx = f * std::tan(th);
        dy = f * std::tan(ph) / std::cos(th);
    }
    if (k1 != 0.0) {
        const double ru = std::hypot(dx, dy);
        if (ru > 1e-9) {
            double rd = ru;
            for (int it = 0; it < 8; ++it) {
                const double g = rd * (1.0 + k1 * rd * rd / (f * f)) - ru;
                const double dg = 1.0 + 3.0 * k1 * rd * rd / (f * f);
                if (std::fabs(dg) < 1e-9) break;
                rd -= g / dg;
            }
            if (!(std::isfinite(rd) && rd > 0.0)) return std::nullopt;
            dx *= rd / ru;
            dy *= rd / ru;
        }
    }
    return std::make_pair(dx + center[0], dy + center[1]);
}

// after PhotoCraft (crates/algo/src/panorama.rs Placement::forward)
std::pair<double, double> Placement::forward(double x, double y) const {
    const auto p = project(x, y);
    return h.apply(p[0], p[1]);
}

// after PhotoCraft (crates/algo/src/panorama.rs Placement::inverse)
std::optional<std::pair<double, double>> Placement::inverse(double u, double v) const {
    auto inv = h.inverse();
    if (!inv) return std::nullopt;
    const double ww = inv->m[6] * u + inv->m[7] * v + inv->m[8];
    if (ww <= 1e-12) return std::nullopt;
    const auto [a, b] = inv->apply(u, v);
    return unproject(a, b);
}

// after PhotoCraft (crates/algo/src/panorama.rs Placement::scaled)
Placement Placement::scaled(double k) const {
    const Homography s{{k, 0.0, 0.0, 0.0, k, 0.0, 0.0, 0.0, 1.0}};
    const Homography si{{1.0 / k, 0.0, 0.0, 0.0, 1.0 / k, 0.0, 0.0, 0.0, 1.0}};
    Placement out = *this;
    out.focal = focal * k;
    out.center = {center[0] * k, center[1] * k};
    out.h = s.mul(h).mul(si);
    return out;
}

// after PhotoCraft (crates/algo/src/panorama.rs Placement::translated)
Placement Placement::translated(double dx, double dy) const {
    const Homography t{{1.0, 0.0, dx, 0.0, 1.0, dy, 0.0, 0.0, 1.0}};
    Placement out = *this;
    out.h = t.mul(h);
    return out;
}

// after PhotoCraft (crates/algo/src/panorama.rs Placement::bounds)
std::array<double, 4> Placement::bounds(double w, double h_) const {
    std::array<double, 4> b = {
        (std::numeric_limits<double>::max)(),
        (std::numeric_limits<double>::max)(),
        (std::numeric_limits<double>::lowest)(),
        (std::numeric_limits<double>::lowest)()
    };
    constexpr int kSamples = 32;
    for (int i = 0; i <= kSamples; ++i) {
        const double t = double(i) / double(kSamples);
        const std::pair<double, double> pts[4] = {{t * w, 0.0}, {t * w, h_}, {0.0, t * h_}, {w, t * h_}};
        for (const auto& [x, y] : pts) {
            const auto [u, v] = forward(x, y);
            if (std::isfinite(u) && std::isfinite(v)) {
                b[0] = (std::min)(b[0], u);
                b[1] = (std::min)(b[1], v);
                b[2] = (std::max)(b[2], u);
                b[3] = (std::max)(b[3], v);
            }
        }
    }
    return b;
}

// after PhotoCraft (crates/algo/src/panorama.rs detect)
ImageFeatures detectFeatures(size_t w, size_t h, const float* luma, const uint8_t* valid, size_t maxCorners) {
    const float minDist = clampF(float((std::max)(w, h)) / 70.0f, 3.0f, 20.0f);
    const auto corners = harris(w, h, luma, maxCorners, minDist, valid);
    const auto desc = describe(w, h, luma, corners, false);
    ImageFeatures out;
    out.w = w;
    out.h = h;
    out.points.reserve(corners.size());
    for (const Corner& c : corners) out.points.push_back({double(c.x), double(c.y)});
    out.desc = desc;
    return out;
}

// after PhotoCraft (crates/algo/src/panorama.rs match_pairs)
std::vector<PairMatch> matchPairs(const std::vector<ImageFeatures>& feats) {
    const size_t n = feats.size();
    std::vector<PairMatch> out;
    for (size_t a = 0; a < n; ++a) {
        for (size_t b = a + 1; b < n; ++b) {
            const auto& fa = feats[a];
            const auto& fb = feats[b];
            if (fa.points.size() < 6 || fb.points.size() < 6) continue;
            const auto m = matchDescriptors(fb.desc, fa.desc, 0.8f);
            if (m.size() < 8) continue;
            std::vector<std::array<double, 2>> src, dst;
            src.reserve(m.size());
            dst.reserve(m.size());
            for (const auto& [i, j] : m) {
                src.push_back(fb.points[i]);
                dst.push_back(fa.points[j]);
            }
            const double thr = clampD(double((std::max)(fa.w, fa.h)) / 300.0, 1.5, 4.0);
            auto r = ransacMotion(Motion::Homography, src, dst, 1200, thr, uint64_t(a * 131 + b));
            if (!r) continue;
            const auto& [hm, inl] = *r;
            if (double(inl.size()) < 8.0 + 0.3 * double(m.size()) || inl.size() < 10) continue;
            PairMatch pm;
            pm.a = a;
            pm.b = b;
            pm.homography = hm;
            pm.ptsA.reserve(inl.size());
            pm.ptsB.reserve(inl.size());
            for (size_t idx : inl) {
                pm.ptsA.push_back(dst[idx]);
                pm.ptsB.push_back(src[idx]);
            }
            out.push_back(std::move(pm));
        }
    }
    return out;
}

// after PhotoCraft (crates/algo/src/panorama.rs focal_from_homography)
std::optional<double> focalFromHomography(const Homography& h, std::array<double, 2> ca, std::array<double, 2> cb) {
    const Homography ta{{1.0, 0.0, -ca[0], 0.0, 1.0, -ca[1], 0.0, 0.0, 1.0}};
    const Homography tb{{1.0, 0.0, cb[0], 0.0, 1.0, cb[1], 0.0, 0.0, 1.0}};
    const auto m = ta.mul(h).mul(tb).m;
    auto pick = [](std::pair<double, double> c1, std::pair<double, double> c2) -> std::optional<double> {
        auto ok = [](std::pair<double, double> c) -> std::optional<std::pair<double, double>> {
            if (std::fabs(c.second) > 1e-12 && c.first / c.second > 0.0) {
                return std::make_pair(c.first / c.second, std::fabs(c.second));
            }
            return std::nullopt;
        };
        auto a = ok(c1);
        auto b = ok(c2);
        if (a && b) return a->second >= b->second ? a->first : b->first;
        if (a) return a->first;
        if (b) return b->first;
        return std::nullopt;
    };
    const auto f1 = pick(
        {-(m[0] * m[1] + m[3] * m[4]), m[6] * m[7]},
        {m[1] * m[1] + m[4] * m[4] - m[0] * m[0] - m[3] * m[3], m[6] * m[6] - m[7] * m[7]});
    const auto f0 = pick(
        {-(m[2] * m[5]), m[0] * m[3] + m[1] * m[4]},
        {m[5] * m[5] - m[2] * m[2], m[0] * m[0] + m[1] * m[1] - m[3] * m[3] - m[4] * m[4]});
    if (f0 && f1) return std::sqrt(std::sqrt((*f0) * (*f1)));
    if (f0) return std::sqrt(*f0);
    if (f1) return std::sqrt(*f1);
    return std::nullopt;
}

static Placement basePlacement(const ImageFeatures& f, Projection projection, double focal, double k1) {
    Placement p;
    p.projection = projection;
    p.focal = focal;
    p.center = {double(f.w) * 0.5, double(f.h) * 0.5};
    p.k1 = k1;
    p.h = Homography::identity();
    return p;
}

// after PhotoCraft (crates/algo/src/panorama.rs too_stretched)
static bool tooStretched(const std::vector<ImageFeatures>& feats, const Alignment& a) {
    double x0 = (std::numeric_limits<double>::max)();
    double x1 = (std::numeric_limits<double>::lowest)();
    for (size_t i = 0; i < feats.size(); ++i) {
        if (!a.placements[i]) continue;
        const Placement& p = *a.placements[i];
        const double w = double(feats[i].w);
        const double h = double(feats[i].h);
        const std::pair<double, double> corners[4] = {{0.0, 0.0}, {w, 0.0}, {w, h}, {0.0, h}};
        std::pair<double, double> c[4];
        for (int k = 0; k < 4; ++k) c[k] = p.forward(corners[k].first, corners[k].second);
        double area = 0.0;
        for (int k = 0; k < 4; ++k) {
            const int nxt = (k + 1) % 4;
            area += c[k].first * c[nxt].second - c[nxt].first * c[k].second;
        }
        area *= 0.5;
        const double ratio = area / (w * h);
        if (!std::isfinite(ratio) || ratio < 0.3 || ratio > 3.0) return true;
        for (const auto& [cx, cy] : corners) {
            const auto q = p.project(cx, cy);
            if (p.h.m[6] * q[0] + p.h.m[7] * q[1] + p.h.m[8] <= 0.0) return true;
        }
        for (int k = 0; k < 4; ++k) {
            x0 = (std::min)(x0, c[k].first);
            x1 = (std::max)(x1, c[k].first);
        }
    }
    const double fov = 2.0 * std::atan(((x1 - x0) * 0.5) / a.focal);
    return fov > 110.0 * kDegToRad;
}

// after PhotoCraft (crates/algo/src/panorama.rs align_layout)
static std::optional<Alignment> alignLayout(
    const std::vector<ImageFeatures>& feats, const std::vector<PairMatch>& matches,
    const AlignOptions& opts, Layout layout, double focal) {
    const size_t n = feats.size();
    const Projection projection = layoutProjection(layout);
    const Motion motion = layoutMotion(layout);

    struct PairData {
        size_t a, b;
        std::vector<std::array<double, 2>> pa, pb;
    };
    struct Edge {
        size_t a, b, inliers;
        Homography hm;
    };

    std::vector<PairData> pairs;
    std::vector<Edge> edges;
    for (const auto& m : matches) {
        const Placement pa = basePlacement(feats[m.a], projection, focal, 0.0);
        const Placement pb = basePlacement(feats[m.b], projection, focal, 0.0);
        std::vector<std::array<double, 2>> qa, qb;
        qa.reserve(m.ptsA.size());
        qb.reserve(m.ptsB.size());
        for (const auto& pt : m.ptsA) qa.push_back(pa.project(pt[0], pt[1]));
        for (const auto& pt : m.ptsB) qb.push_back(pb.project(pt[0], pt[1]));
        const double thr = clampD(double((std::max)(feats[m.a].w, feats[m.a].h)) / 250.0, 2.0, 5.0);
        auto r = ransacMotion(motion, qb, qa, 600, thr, uint64_t(m.a * 977 + m.b));
        if (!r) continue;
        const auto& [hm, inl] = *r;
        if (inl.size() < 8 || double(inl.size()) < 0.5 * double(m.ptsA.size())) continue;
        edges.push_back(Edge{m.a, m.b, inl.size(), hm});
        const size_t step = (std::max)(divCeil(inl.size(), 80), size_t(1));
        PairData pd;
        pd.a = m.a;
        pd.b = m.b;
        for (size_t idx = 0; idx < inl.size(); idx += step) {
            pd.pa.push_back(m.ptsA[inl[idx]]);
            pd.pb.push_back(m.ptsB[inl[idx]]);
        }
        pairs.push_back(std::move(pd));
    }
    if (edges.empty()) return std::nullopt;

    std::vector<size_t> degree(n, 0);
    for (const auto& e : edges) {
        degree[e.a] += e.inliers;
        degree[e.b] += e.inliers;
    }
    size_t reference = 0;
    if (opts.reference && *opts.reference < n) {
        reference = *opts.reference;
    } else {
        for (size_t i = 1; i < n; ++i) {
            const int64_t distI = std::llabs(int64_t(i) - int64_t(n / 2));
            const int64_t distRef = std::llabs(int64_t(reference) - int64_t(n / 2));
            if (degree[i] > degree[reference] || (degree[i] == degree[reference] && distI < distRef)) {
                reference = i;
            }
        }
    }

    // Maximum spanning tree (Prim) from reference.
    std::vector<std::optional<Homography>> tf(n);
    const double rc0 = double(feats[reference].w) * 0.5;
    const double rc1 = double(feats[reference].h) * 0.5;
    tf[reference] = Homography{{1.0, 0.0, rc0, 0.0, 1.0, rc1, 0.0, 0.0, 1.0}};
    for (;;) {
        bool found = false;
        size_t bestNode = 0, bestWeight = 0;
        Homography bestT;
        for (const auto& e : edges) {
            std::optional<std::pair<size_t, Homography>> cand;
            if (tf[e.a] && !tf[e.b]) {
                cand = std::make_pair(e.b, tf[e.a]->mul(e.hm));
            } else if (!tf[e.a] && tf[e.b]) {
                if (auto inv = e.hm.inverse()) cand = std::make_pair(e.a, tf[e.b]->mul(*inv));
            }
            if (cand && (!found || e.inliers > bestWeight)) {
                found = true;
                bestNode = cand->first;
                bestWeight = e.inliers;
                bestT = cand->second;
            }
        }
        if (!found) break;
        tf[bestNode] = bestT;
    }

    std::vector<size_t> placed;
    for (size_t i = 0; i < n; ++i) {
        if (tf[i]) placed.push_back(i);
    }
    if (placed.size() < 2) return std::nullopt;

    // Bundle adjustment (Levenberg-Marquardt, numeric Jacobian).
    std::vector<size_t> movable;
    for (size_t i : placed) {
        if (i != reference) movable.push_back(i);
    }
    const size_t mp = motionParamCount(motion);
    const bool refineFocal = (projection != Projection::Plane);
    const size_t nGlob = size_t(opts.geometric ? 1 : 0) + size_t(refineFocal ? 1 : 0);
    std::vector<double> params;
    for (size_t i : movable) {
        auto tp = motionToParams(motion, *tf[i]);
        params.insert(params.end(), tp.begin(), tp.end());
    }
    if (opts.geometric) params.push_back(0.0);
    if (refineFocal) params.push_back(std::log(focal));
    const size_t nPar = params.size();

    auto decode = [&](const std::vector<double>& p) -> std::vector<std::optional<Placement>> {
        const double k1 = opts.geometric ? p[movable.size() * mp] : 0.0;
        const double f = refineFocal ? std::exp(p[nPar - 1]) : focal;
        std::vector<std::optional<Placement>> out(n);
        for (size_t i = 0; i < n; ++i) {
            Homography h;
            if (i == reference) {
                if (!tf[reference]) continue;
                h = *tf[reference];
            } else {
                auto it = std::find(movable.begin(), movable.end(), i);
                if (it == movable.end()) continue;
                const size_t k = size_t(it - movable.begin());
                h = motionToHomography(motion, &p[k * mp]);
            }
            Placement pl = basePlacement(feats[i], projection, f, k1);
            pl.h = h;
            out[i] = pl;
        }
        return out;
    };

    auto residuals = [&](const std::vector<double>& p) -> std::vector<double> {
        const auto pl = decode(p);
        std::vector<double> r;
        for (const auto& pd : pairs) {
            if (!pl[pd.a] || !pl[pd.b]) continue;
            for (size_t k = 0; k < pd.pa.size(); ++k) {
                const auto [ua, va] = pl[pd.a]->forward(pd.pa[k][0], pd.pa[k][1]);
                const auto [ub, vb] = pl[pd.b]->forward(pd.pb[k][0], pd.pb[k][1]);
                r.push_back(ua - ub);
                r.push_back(va - vb);
            }
        }
        if (opts.geometric) r.push_back(p[movable.size() * mp] * 20.0);
        if (refineFocal) r.push_back((p[nPar - 1] - std::log(focal)) * 2.0);
        return r;
    };

    auto costOf = [](const std::vector<double>& r, size_t len) -> double {
        double s = 0.0;
        for (size_t i = 0; i < len; ++i) s += r[i] * r[i];
        return s;
    };

    std::vector<double> cur = residuals(params);
    double lambda = 1e-3;
    if (nPar > 0 && !movable.empty()) {
        for (int iter = 0; iter < 40; ++iter) {
            const size_t mRes = cur.size();
            std::vector<std::vector<double>> cols(nPar, std::vector<double>(mRes, 0.0));
            for (size_t j = 0; j < nPar; ++j) {
                const double step = 1e-6 * (1.0 + std::fabs(params[j]));
                std::vector<double> pp = params;
                pp[j] += step;
                const auto rp = residuals(pp);
                pp[j] -= 2.0 * step;
                const auto rm = residuals(pp);
                for (size_t i = 0; i < mRes; ++i) cols[j][i] = (rp[i] - rm[i]) / (2.0 * step);
            }
            std::vector<double> jtj(nPar * nPar, 0.0);
            std::vector<double> jtr(nPar, 0.0);
            for (size_t a = 0; a < nPar; ++a) {
                double s = 0.0;
                for (size_t i = 0; i < mRes; ++i) s += cols[a][i] * cur[i];
                jtr[a] = -s;
                for (size_t b = a; b < nPar; ++b) {
                    double v = 0.0;
                    for (size_t i = 0; i < mRes; ++i) v += cols[a][i] * cols[b][i];
                    jtj[a * nPar + b] = v;
                    jtj[b * nPar + a] = v;
                }
            }
            const double curCost = costOf(cur, cur.size());
            bool improved = false;
            for (int damp = 0; damp < 8; ++damp) {
                std::vector<double> aMat = jtj;
                for (size_t d = 0; d < nPar; ++d) aMat[d * nPar + d] += lambda * (jtj[d * nPar + d] + 1e-9);
                auto delta = solveDense(nPar, std::move(aMat), jtr);
                if (!delta) {
                    lambda *= 10.0;
                    continue;
                }
                std::vector<double> trial(nPar);
                for (size_t k = 0; k < nPar; ++k) trial[k] = params[k] + (*delta)[k];
                auto rt = residuals(trial);
                const double trialCost = costOf(rt, rt.size());
                if (trialCost < curCost) {
                    const double gain = curCost - trialCost;
                    params = std::move(trial);
                    cur = std::move(rt);
                    lambda = (std::max)(lambda * 0.3, 1e-9);
                    improved = gain > 1e-10 * (std::max)(trialCost, 1e-12);
                    break;
                }
                lambda *= 10.0;
            }
            if (!improved) break;
        }
    }

    Alignment out;
    out.layout = layout;
    out.reference = reference;
    out.placements = decode(params);
    size_t nResPts = 0;
    for (const auto& pd : pairs) nResPts += pd.pa.size();
    nResPts = (std::max)(nResPts, size_t(1));
    const size_t dataLen = cur.size() > nGlob ? cur.size() - nGlob : 0;
    out.rms = std::sqrt(costOf(cur, dataLen) / double(nResPts));
    out.k1 = opts.geometric ? params[movable.size() * mp] : 0.0;
    out.focal = refineFocal ? std::exp(params[nPar - 1]) : focal;
    for (const auto& e : edges) out.pairs.emplace_back(e.a, e.b, e.inliers);
    return out;
}

// after PhotoCraft (crates/algo/src/panorama.rs align)
std::optional<Alignment> alignFeatures(const std::vector<ImageFeatures>& feats, const std::vector<PairMatch>& matches, const AlignOptions& opts) {
    const size_t n = feats.size();
    if (n < 2 || matches.empty()) return std::nullopt;
    double focal = 0.0;
    if (opts.focal && *opts.focal > 1.0) {
        focal = *opts.focal;
    } else {
        double side = 1.0;
        for (const auto& f : feats) side = (std::max)(side, double((std::max)(f.w, f.h)));
        std::vector<double> fs;
        for (const auto& m : matches) {
            const auto& fa = feats[m.a];
            const auto& fb = feats[m.b];
            auto est = focalFromHomography(m.homography, {double(fa.w) * 0.5, double(fa.h) * 0.5}, {double(fb.w) * 0.5, double(fb.h) * 0.5});
            if (est && std::isfinite(*est) && *est > side * 0.2 && *est < side * 20.0) fs.push_back(*est);
        }
        std::sort(fs.begin(), fs.end(), totalLessD);
        focal = fs.empty() ? side : fs[fs.size() / 2];
    }
    if (opts.layout != Layout::Auto) {
        return alignLayout(feats, matches, opts, opts.layout, focal);
    }
    if (auto a = alignLayout(feats, matches, opts, Layout::Perspective, focal)) {
        if (!tooStretched(feats, *a)) {
            a->layout = Layout::Perspective;
            return a;
        }
    }
    auto cyl = alignLayout(feats, matches, opts, Layout::Cylindrical, focal);
    if (!cyl) return std::nullopt;
    double y0 = (std::numeric_limits<double>::max)();
    double y1 = (std::numeric_limits<double>::lowest)();
    for (size_t i = 0; i < feats.size(); ++i) {
        if (!cyl->placements[i]) continue;
        const auto b = cyl->placements[i]->bounds(double(feats[i].w), double(feats[i].h));
        y0 = (std::min)(y0, b[1]);
        y1 = (std::max)(y1, b[3]);
    }
    if ((y1 - y0) / cyl->focal > 1.4) {
        return alignLayout(feats, matches, opts, Layout::Spherical, cyl->focal);
    }
    return cyl;
}

// ---------- direct (intensity-based) registration (after PhotoCraft crates/algo/src/direct.rs) ----------

static constexpr std::array<double, Pose::N> kPoseSpan = {
    0.10, 0.10, 0.10, 0.08726646259971647, 0.05, 0.05, 0.05, 0.05
};

// after PhotoCraft (crates/algo/src/direct.rs Pose::free)
std::array<bool, Pose::N> Pose::freeParams(Motion motion) {
    switch (motion) {
    case Motion::Translation: return {true, true, false, false, false, false, false, false};
    case Motion::Euclidean:   return {true, true, false, true, false, false, false, false};
    case Motion::Similarity:  return {true, true, true, true, false, false, false, false};
    case Motion::Homography:  return {true, true, true, true, true, true, true, true};
    }
    return {true, true, false, false, false, false, false, false};
}

// after PhotoCraft (crates/algo/src/direct.rs Pose::matrix)
Homography Pose::matrix(size_t w, size_t h) const {
    const double wf = double(w), hf = double(h);
    const double cx = wf * 0.5, cy = hf * 0.5;
    const double c = std::cos(rot), s = std::sin(rot);
    const double sc = scale;
    const double a = sc * c;
    const double b = sc * (c * shear - s * aspect);
    const double d = sc * s;
    const double e = sc * (s * shear + c * aspect);
    const double gx = px / wf, gy = py / hf;
    const double a2 = a + cx * gx, b2 = b + cx * gy;
    const double d2 = d + cy * gx, e2 = e + cy * gy;
    const double tx = cx + dx * wf - (a2 * cx + b2 * cy);
    const double ty = cy + dy * hf - (d2 * cx + e2 * cy);
    return Homography{{a2, b2, tx, d2, e2, ty, gx, gy, 1.0 - gx * cx - gy * cy}};
}

namespace {

struct DirectLvl {
    std::vector<float> luma;
    std::vector<uint8_t> valid;
    bool hasValid = false;
    size_t w = 0, h = 0;
};

constexpr float kBinomial5[5] = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f, 4.0f / 16.0f, 1.0f / 16.0f};

// after PhotoCraft (crates/algo/src/direct.rs reduce)
DirectLvl directReduce(const DirectLvl& l) {
    const size_t w = divCeil(l.w, 2);
    const size_t h = divCeil(l.h, 2);
    auto pass = [&](const std::vector<float>& src) -> std::vector<float> {
        std::vector<float> tmp(w * l.h, 0.0f);
        for (size_t y = 0; y < l.h; ++y) {
            const float* s = src.data() + y * l.w;
            float* o = tmp.data() + y * w;
            for (size_t x = 0; x < w; ++x) {
                float acc = 0.0f;
                for (size_t k = 0; k < 5; ++k) {
                    const size_t sx = (std::min)(2 * x + k >= 2 ? 2 * x + k - 2 : size_t(0), l.w - 1);
                    acc += kBinomial5[k] * s[sx];
                }
                o[x] = acc;
            }
        }
        std::vector<float> out(w * h, 0.0f);
        for (size_t y = 0; y < h; ++y) {
            float* o = out.data() + y * w;
            for (size_t k = 0; k < 5; ++k) {
                const size_t sy = (std::min)(2 * y + k >= 2 ? 2 * y + k - 2 : size_t(0), l.h - 1);
                const float* row = tmp.data() + sy * w;
                const float wt = kBinomial5[k];
                for (size_t x = 0; x < w; ++x) o[x] += wt * row[x];
            }
        }
        return out;
    };
    DirectLvl out;
    out.w = w;
    out.h = h;
    out.luma = pass(l.luma);
    if (l.hasValid) {
        std::vector<float> cov(l.valid.size());
        for (size_t i = 0; i < l.valid.size(); ++i) cov[i] = l.valid[i] ? 1.0f : 0.0f;
        const auto rc = pass(cov);
        out.hasValid = true;
        out.valid.resize(rc.size());
        for (size_t i = 0; i < rc.size(); ++i) out.valid[i] = rc[i] > 0.5f ? 1 : 0;
    }
    return out;
}

// after PhotoCraft (crates/algo/src/direct.rs levels)
std::vector<DirectLvl> directLevels(const Plane& p) {
    DirectLvl base;
    base.w = p.w;
    base.h = p.h;
    base.luma.assign(p.luma, p.luma + p.w * p.h);
    if (p.valid) {
        base.hasValid = true;
        base.valid.assign(p.valid, p.valid + p.w * p.h);
    }
    std::vector<DirectLvl> out;
    out.push_back(std::move(base));
    while (!out.empty()) {
        const auto& last = out.back();
        if (last.h <= 64 || last.w <= 8) break;
        out.push_back(directReduce(last));
    }
    return out;
}

// after PhotoCraft (crates/algo/src/direct.rs spline4)
inline std::array<double, 4> spline4(double t) {
    return {
        ((-1.0 / 3.0 * t + 0.8) * t - 0.46666667) * t,
        ((t - 1.8) * t - 0.2) * t + 1.0,
        ((1.2 - t) * t + 0.8) * t,
        ((1.0 / 3.0 * t - 0.2) * t - 0.13333334) * t,
    };
}

// after PhotoCraft (crates/algo/src/direct.rs sample)
inline float splineSample(const float* src, size_t w, size_t h, double sx, double sy) {
    const double fx0 = std::floor(sx);
    const double fy0 = std::floor(sy);
    const auto wx = spline4(sx - fx0);
    const auto wy = spline4(sy - fy0);
    const int64_t x0 = int64_t(fx0);
    const int64_t y0 = int64_t(fy0);
    const int64_t wi = int64_t(w) - 1;
    const int64_t hi = int64_t(h) - 1;
    double acc = 0.0;
    for (int j = 0; j < 4; ++j) {
        const size_t yy = size_t(clampI64(y0 + j - 1, 0, hi));
        const float* row = src + yy * w;
        double r = 0.0;
        for (int i = 0; i < 4; ++i) {
            const size_t xx = size_t(clampI64(x0 + i - 1, 0, wi));
            r += wx[i] * double(row[xx]);
        }
        acc += wy[j] * r;
    }
    return float(acc);
}

inline bool directCovered(const uint8_t* valid, size_t w, double sx, double sy) {
    if (!valid) return true;
    const size_t x = size_t(sx + 0.5);
    const size_t y = size_t(sy + 0.5);
    return valid[y * w + x] != 0;
}

// after PhotoCraft (crates/algo/src/direct.rs cost)
DirectCost directCostLvl(const DirectLvl& reference, const DirectLvl& target, const Pose& pose) {
    auto invOpt = pose.matrix(target.w, target.h).inverse();
    if (!invOpt) return DirectCost{1e9, 0, 0.0};
    const Homography inv = *invOpt;
    const double xmax = double(target.w - 1);
    const double ymax = double(target.h - 1);
    const bool affine = (inv.m[6] == 0.0 && inv.m[7] == 0.0 && inv.m[8] == 1.0);
    double sr = 0.0, st = 0.0, sr2 = 0.0, st2 = 0.0, srt = 0.0;
    size_t cnt = 0;
    const uint8_t* refVal = reference.hasValid ? reference.valid.data() : nullptr;
    const uint8_t* tgtVal = target.hasValid ? target.valid.data() : nullptr;
    for (size_t y = 0; y < reference.h; ++y) {
        const double yf = double(y);
        const double ax0 = inv.m[1] * yf + inv.m[2];
        const double ay0 = inv.m[4] * yf + inv.m[5];
        const double adx = inv.m[0], ady = inv.m[3];
        const float* row = reference.luma.data() + y * reference.w;
        for (size_t x = 0; x < reference.w; ++x) {
            if (refVal && !refVal[y * reference.w + x]) continue;
            double sx, sy;
            if (affine) {
                sx = ax0 + adx * double(x);
                sy = ay0 + ady * double(x);
            } else {
                const auto pt = inv.apply(double(x), yf);
                sx = pt.first;
                sy = pt.second;
            }
            if (!(sx >= 0.0 && sx <= xmax && sy >= 0.0 && sy <= ymax)) continue;
            if (!directCovered(tgtVal, target.w, sx, sy)) continue;
            const double r = double(row[x]);
            const double t = double(splineSample(target.luma.data(), target.w, target.h, sx, sy));
            sr += r;
            st += t;
            sr2 += r * r;
            st2 += t * t;
            srt += r * t;
            ++cnt;
        }
    }
    if (cnt < 16) return DirectCost{1e9, cnt, 0.0};
    const double n = double(cnt);
    const double vr = (std::max)(sr2 - sr * sr / n, 0.0);
    const double vt = (std::max)(st2 - st * st / n, 0.0);
    const double cov = srt - sr * st / n;
    const double rms = std::sqrt((std::max)((vr + vt - 2.0 * cov) / n, 0.0));
    const double corr = (vr > 0.0 && vt > 0.0) ? clampD(cov / std::sqrt(vr * vt), -1.0, 1.0) : 0.0;
    return DirectCost{rms, cnt, corr};
}

// after PhotoCraft (crates/algo/src/direct.rs param_gain & level_steps)
std::array<double, Pose::N> paramGain(size_t w, size_t h) {
    const double wf = double(w), hf = double(h);
    const double r = (std::max)(wf, hf) * 0.5;
    return {wf, hf, r, r, hf * 0.5, hf * 0.5, wf * 0.25, hf * 0.25};
}

std::pair<std::vector<double>, std::vector<double>> levelSteps(const std::vector<size_t>& freeIdx, size_t lvl, size_t w, size_t h) {
    const auto gain = paramGain(w, h);
    const double px = double(1ULL << (std::min)(lvl, size_t(60)));
    std::vector<double> step, tol;
    step.reserve(freeIdx.size());
    tol.reserve(freeIdx.size());
    for (size_t k : freeIdx) {
        step.push_back(1.0 * px / gain[k]);
        tol.push_back(0.1 * px / gain[k]);
    }
    return {std::move(step), std::move(tol)};
}

// after PhotoCraft (crates/algo/src/direct.rs converged)
bool nmConverged(const std::vector<std::vector<double>>& simplex, const std::vector<double>& fv, const std::vector<double>& tol) {
    const size_t n = tol.size();
    if (fv.size() <= n || simplex.empty()) return true;
    if (std::fabs(fv[n] - fv[0]) > 1e-4 * (1.0 + std::fabs(fv[0]))) return false;
    for (size_t i = 1; i < simplex.size(); ++i) {
        for (size_t k = 0; k < n; ++k) {
            if (std::fabs(simplex[i][k] - simplex[0][k]) > tol[k]) return false;
        }
    }
    return true;
}

} // namespace

// after PhotoCraft (crates/algo/src/direct.rs nelder_mead)
std::vector<double> nelderMead(
    const std::function<double(const std::vector<double>&)>& f,
    const std::vector<double>& x0, const std::vector<double>& lo, const std::vector<double>& hi,
    const std::vector<double>& step, const std::vector<double>& tol) {
    const size_t n = x0.size();
    if (n == 0) return {};
    auto clampV = [&](std::vector<double>& v) {
        for (size_t k = 0; k < n; ++k) v[k] = clampD(v[k], lo[k], hi[k]);
    };
    std::vector<std::vector<double>> simplex;
    simplex.reserve(n + 1);
    simplex.push_back(x0);
    for (size_t k = 0; k < n; ++k) {
        auto v = x0;
        v[k] += step[k];
        clampV(v);
        simplex.push_back(std::move(v));
    }
    std::vector<double> fv(n + 1);
    for (size_t i = 0; i <= n; ++i) fv[i] = f(simplex[i]);
    constexpr double alpha = 1.0, gamma = 2.0, rho = 0.5, sigma = 0.5;
    std::vector<size_t> order(n + 1);
    for (int it = 0; it < 200; ++it) {
        std::iota(order.begin(), order.end(), size_t(0));
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return totalLessD(fv[a], fv[b]); });
        std::vector<std::vector<double>> ns(n + 1);
        std::vector<double> nfv(n + 1);
        for (size_t i = 0; i <= n; ++i) {
            ns[i] = std::move(simplex[order[i]]);
            nfv[i] = fv[order[i]];
        }
        simplex = std::move(ns);
        fv = std::move(nfv);
        if (nmConverged(simplex, fv, tol)) break;
        std::vector<double> c(n, 0.0);
        for (size_t i = 0; i < n; ++i) {
            for (size_t k = 0; k < n; ++k) c[k] += simplex[i][k] / double(n);
        }
        std::vector<double> xr(n);
        for (size_t k = 0; k < n; ++k) xr[k] = c[k] + alpha * (c[k] - simplex[n][k]);
        clampV(xr);
        const double fr = f(xr);
        if (fr < fv[0]) {
            std::vector<double> xe(n);
            for (size_t k = 0; k < n; ++k) xe[k] = c[k] + gamma * (xr[k] - c[k]);
            clampV(xe);
            const double fe = f(xe);
            if (fe < fr) { simplex[n] = std::move(xe); fv[n] = fe; }
            else         { simplex[n] = std::move(xr); fv[n] = fr; }
        } else if (fr < fv[n - 1]) {
            simplex[n] = std::move(xr);
            fv[n] = fr;
        } else {
            std::vector<double> xc(n);
            for (size_t k = 0; k < n; ++k) xc[k] = c[k] + rho * (simplex[n][k] - c[k]);
            clampV(xc);
            const double fc = f(xc);
            if (fc < fv[n]) {
                simplex[n] = std::move(xc);
                fv[n] = fc;
            } else {
                const auto best = simplex[0];
                for (size_t i = 1; i <= n; ++i) {
                    for (size_t k = 0; k < n; ++k) simplex[i][k] = best[k] + sigma * (simplex[i][k] - best[k]);
                    clampV(simplex[i]);
                    fv[i] = f(simplex[i]);
                }
            }
        }
    }
    size_t bestIdx = 0;
    for (size_t i = 1; i <= n; ++i) {
        if (totalLessD(fv[i], fv[bestIdx])) bestIdx = i;
    }
    return simplex[bestIdx];
}

// after PhotoCraft (crates/algo/src/direct.rs register)
Registration directRegister(const Plane& reference, const Plane& target, Motion motion, Pose init, size_t coarsen) {
    const size_t w = target.w, h = target.h;
    const auto pref = directLevels(reference);
    const auto ptgt = directLevels(target);
    const size_t n = (std::min)(pref.size(), ptgt.size());
    const auto freeMask = Pose::freeParams(motion);
    std::vector<size_t> freeIdx;
    for (size_t k = 0; k < Pose::N; ++k) {
        if (freeMask[k]) freeIdx.push_back(k);
    }
    const auto iv = init.toVec();
    auto cur = iv;
    std::vector<double> lo, hi;
    lo.reserve(freeIdx.size());
    hi.reserve(freeIdx.size());
    for (size_t k : freeIdx) {
        lo.push_back(iv[k] - kPoseSpan[k]);
        hi.push_back(iv[k] + kPoseSpan[k]);
    }
    const size_t finest = (std::min)(coarsen, n > 0 ? n - 1 : size_t(0));
    DirectCost lastCost{1e9, 0, 0.0};
    for (size_t lvl = n; lvl-- > finest;) {
        const auto& rl = pref[lvl];
        const auto& tl = ptgt[lvl];
        const auto snap = cur;
        auto f = [&](const std::vector<double>& xf) -> double {
            auto v = snap;
            for (size_t k = 0; k < freeIdx.size(); ++k) v[freeIdx[k]] = xf[k];
            return directCostLvl(rl, tl, Pose::fromVec(v)).rms;
        };
        std::vector<double> x0;
        x0.reserve(freeIdx.size());
        for (size_t k : freeIdx) x0.push_back(cur[k]);
        const auto [step, tol] = levelSteps(freeIdx, lvl, w, h);
        const auto best = nelderMead(f, x0, lo, hi, step, tol);
        for (size_t k = 0; k < freeIdx.size(); ++k) cur[freeIdx[k]] = best[k];
        lastCost = directCostLvl(rl, tl, Pose::fromVec(cur));
    }
    const Pose pose = Pose::fromVec(cur);
    return Registration{pose, pose.matrix(w, h), lastCost.rms, lastCost.overlap, lastCost.correlation};
}

// after PhotoCraft (crates/algo/src/direct.rs warp)
std::pair<std::vector<float>, std::vector<uint8_t>> directWarp(const Plane& src, const Pose& pose) {
    const size_t w = src.w, h = src.h;
    std::vector<float> out(w * h, 0.0f);
    std::vector<uint8_t> valid(w * h, 0);
    auto invOpt = pose.matrix(w, h).inverse();
    if (!invOpt) return {std::move(out), std::move(valid)};
    const Homography inv = *invOpt;
    const double xmax = double(w - 1), ymax = double(h - 1);
    const bool affine = (inv.m[6] == 0.0 && inv.m[7] == 0.0 && inv.m[8] == 1.0);
    for (size_t y = 0; y < h; ++y) {
        const double yf = double(y);
        const double ax0 = inv.m[1] * yf + inv.m[2];
        const double ay0 = inv.m[4] * yf + inv.m[5];
        const double adx = inv.m[0], ady = inv.m[3];
        for (size_t x = 0; x < w; ++x) {
            double sx, sy;
            if (affine) {
                sx = ax0 + adx * double(x);
                sy = ay0 + ady * double(x);
            } else {
                const auto pt = inv.apply(double(x), yf);
                sx = pt.first;
                sy = pt.second;
            }
            const bool inside = (sx >= 0.0 && sx <= xmax && sy >= 0.0 && sy <= ymax);
            valid[y * w + x] = (inside && directCovered(src.valid, w, sx, sy)) ? 1 : 0;
            if (inside) out[y * w + x] = splineSample(src.luma, w, h, sx, sy);
        }
    }
    return {std::move(out), std::move(valid)};
}

DirectCost directCost(const Plane& reference, const Plane& target, const Pose& pose) {
    DirectLvl r, t;
    r.w = reference.w; r.h = reference.h;
    r.luma.assign(reference.luma, reference.luma + reference.w * reference.h);
    if (reference.valid) { r.hasValid = true; r.valid.assign(reference.valid, reference.valid + reference.w * reference.h); }
    t.w = target.w; t.h = target.h;
    t.luma.assign(target.luma, target.luma + target.w * target.h);
    if (target.valid) { t.hasValid = true; t.valid.assign(target.valid, target.valid + target.w * target.h); }
    return directCostLvl(r, t, pose);
}

std::vector<std::pair<size_t, size_t>> directPyramidSizes(size_t w, size_t h) {
    std::vector<float> dummy(w * h, 0.0f);
    Plane p{w, h, dummy.data(), nullptr};
    const auto lvls = directLevels(p);
    std::vector<std::pair<size_t, size_t>> out;
    out.reserve(lvls.size());
    for (const auto& l : lvls) out.push_back({l.w, l.h});
    return out;
}

// ---------- layer warping & Auto-Align Layers (after PhotoCraft photo_cmds.rs & align_cmds.rs) ----------

constexpr size_t kRegisterSide = 1200;
constexpr size_t kDirectSide = 2048;
constexpr double kDirectMinOverlap = 0.25;
constexpr double kDirectMinCorrelation = 0.5;

// Tightest bounding rect in document coordinates of pixels with alpha > 0.
Rect layerContentBounds(const Layer& l) {
    int x0 = (std::numeric_limits<int>::max)();
    int y0 = (std::numeric_limits<int>::max)();
    int x1 = (std::numeric_limits<int>::min)();
    int y1 = (std::numeric_limits<int>::min)();
    for (int y = 0; y < l.img.h; ++y) {
        const uint8_t* row = l.img.at(0, y);
        for (int x = 0; x < l.img.w; ++x) {
            if (row[x * 4 + 3] > 0) {
                x0 = (std::min)(x0, l.x + x);
                y0 = (std::min)(y0, l.y + y);
                x1 = (std::max)(x1, l.x + x + 1);
                y1 = (std::max)(y1, l.y + y + 1);
            }
        }
    }
    if (x0 >= x1 || y0 >= y1) return Rect{0, 0, 0, 0};
    return Rect{x0, y0, x1, y1};
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs luma_alpha)
void lumaAlpha(const Layer& l, Rect area, size_t k, size_t& sw, size_t& sh, std::vector<float>& luma, std::vector<float>& alpha) {
    const size_t w = area.empty() ? 0 : size_t(area.x1 - area.x0);
    const size_t h = area.empty() ? 0 : size_t(area.y1 - area.y0);
    sw = (std::max)(divCeil(w, k), size_t(1));
    sh = (std::max)(divCeil(h, k), size_t(1));
    luma.assign(sw * sh, 0.0f);
    alpha.assign(sw * sh, 0.0f);
    std::vector<float> cnt(sw * sh, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        const int dy = area.y0 + int(y);
        const int ly = dy - l.y;
        const bool rowIn = (ly >= 0 && ly < l.img.h);
        for (size_t x = 0; x < w; ++x) {
            const int dx = area.x0 + int(x);
            const int lx = dx - l.x;
            float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
            if (rowIn && lx >= 0 && lx < l.img.w) {
                const uint8_t* p = l.img.at(lx, ly);
                r = p[0] / 255.0f;
                g = p[1] / 255.0f;
                b = p[2] / 255.0f;
                a = p[3] / 255.0f;
            }
            const size_t i = (y / k) * sw + (x / k);
            luma[i] += (0.2126f * r + 0.7152f * g + 0.0722f * b) * a;
            alpha[i] += a;
            cnt[i] += 1.0f;
        }
    }
    for (size_t i = 0; i < sw * sh; ++i) {
        const float c = (std::max)(cnt[i], 1.0f);
        luma[i] = alpha[i] > 0.0f ? (luma[i] / alpha[i]) : 0.0f;
        alpha[i] /= c;
    }
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs plane_matrix)
std::optional<Homography> planeMatrix(const Placement& pl, std::pair<double, double> origin) {
    if (pl.projection != Projection::Plane || pl.k1 != 0.0) return std::nullopt;
    const Homography t{{1.0, 0.0, -pl.center[0] - origin.first, 0.0, 1.0, -pl.center[1] - origin.second, 0.0, 0.0, 1.0}};
    return pl.h.mul(t);
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs register)
std::optional<Alignment> registerLayers(
    const std::vector<LayerSlice>& images, Layout layout, std::optional<size_t> reference,
    bool geometric, std::optional<double> focal35) {
    if (images.size() < 2) return std::nullopt;
    size_t side = 1;
    for (const auto& im : images) {
        if (!im.area.empty()) {
            side = (std::max)(side, size_t((std::max)(im.area.x1 - im.area.x0, im.area.y1 - im.area.y0)));
        }
    }
    const size_t k = (std::max)(divCeil(side, kRegisterSide), size_t(1));
    std::vector<ImageFeatures> feats;
    feats.reserve(images.size());
    for (const auto& im : images) {
        size_t sw = 0, sh = 0;
        std::vector<float> luma, alpha;
        lumaAlpha(*im.layer, im.area, k, sw, sh, luma, alpha);
        bool hasTrans = false;
        for (float a : alpha) { if (a < 0.5f) { hasTrans = true; break; } }
        std::vector<uint8_t> valid;
        if (hasTrans) {
            valid.resize(alpha.size());
            for (size_t i = 0; i < alpha.size(); ++i) valid[i] = alpha[i] > 0.5f ? 1 : 0;
        }
        feats.push_back(detectFeatures(sw, sh, luma.data(), valid.empty() ? nullptr : valid.data(), 800));
    }
    const auto matches = matchPairs(feats);
    AlignOptions opts;
    opts.layout = layout;
    opts.reference = reference;
    opts.geometric = geometric;
    if (focal35) opts.focal = (*focal35) / 36.0 * double(side) / double(k);
    auto al = alignFeatures(feats, matches, opts);
    if (!al) return std::nullopt;
    const double kf = double(k);
    for (auto& pl : al->placements) {
        if (pl) pl = pl->scaled(kf);
    }
    al->focal *= kf;
    al->rms *= kf;
    return al;
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs register_direct)
bool registerLayersDirect(
    const std::vector<LayerSlice>& images, Layout layout, size_t reference,
    Alignment& out, std::string& err) {
    Motion motion = Motion::Similarity;
    Layout resolvedLayout = Layout::Collage;
    switch (layout) {
    case Layout::Reposition: motion = Motion::Translation; resolvedLayout = Layout::Reposition; break;
    case Layout::Auto:
    case Layout::Collage:    motion = Motion::Similarity; resolvedLayout = Layout::Collage; break;
    case Layout::Perspective: motion = Motion::Homography; resolvedLayout = Layout::Perspective; break;
    case Layout::Cylindrical:
    case Layout::Spherical:
        err = "the intensity registration supports the auto, perspective, collage and reposition projections";
        return false;
    }
    const size_t n = images.size();
    if (reference >= n) { err = "no layers to align"; return false; }
    const Rect area = images[reference].area;
    const int aw = (std::max)(area.x1 - area.x0, 1);
    const int ah = (std::max)(area.y1 - area.y0, 1);
    for (const auto& im : images) {
        if ((im.area.x1 - im.area.x0) != (area.x1 - area.x0) || (im.area.y1 - im.area.y0) != (area.y1 - area.y0)) {
            err = "the layers to align have different sizes";
            return false;
        }
    }
    const size_t fw = size_t(aw), fh = size_t(ah);
    const size_t k = (std::max)(divCeil((std::max)(fw, fh), kDirectSide), size_t(1));
    const size_t w = (std::max)(divCeil(fw, k), size_t(1));
    const size_t h = (std::max)(divCeil(fh, k), size_t(1));

    struct PlaneBuf {
        std::vector<float> luma;
        std::vector<uint8_t> valid;
        bool hasValid = false;
    };
    std::vector<PlaneBuf> planes(n);
    for (size_t i = 0; i < n; ++i) {
        size_t sw = 0, sh = 0;
        std::vector<float> alpha;
        lumaAlpha(*images[i].layer, images[i].area, k, sw, sh, planes[i].luma, alpha);
        bool hasTrans = false;
        for (float a : alpha) { if (a < 0.5f) { hasTrans = true; break; } }
        if (hasTrans) {
            planes[i].hasValid = true;
            planes[i].valid.resize(alpha.size());
            for (size_t p = 0; p < alpha.size(); ++p) planes[i].valid[p] = alpha[p] > 0.5f ? 1 : 0;
        }
    }

    const size_t minOverlap = size_t(kDirectMinOverlap * double(w * h));
    std::vector<std::optional<Pose>> poses(n);
    std::vector<double> rmss;
    std::vector<std::tuple<size_t, size_t, size_t>> pairs;

    for (int dir : {1, -1}) {
        std::vector<float> prevLuma = planes[reference].luma;
        std::vector<uint8_t> prevValid = planes[reference].valid;
        bool prevHasValid = planes[reference].hasValid;
        Pose init = Pose::identity();
        int64_t idx = int64_t(reference) + dir;
        while (idx >= 0 && size_t(idx) < n) {
            const size_t u = size_t(idx);
            const Plane refP{w, h, prevLuma.data(), prevHasValid ? prevValid.data() : nullptr};
            const Plane tgtP{w, h, planes[u].luma.data(), planes[u].hasValid ? planes[u].valid.data() : nullptr};
            const Registration reg = directRegister(refP, tgtP, motion, init, 0);
            if (reg.overlap < minOverlap || reg.correlation < kDirectMinCorrelation) {
                err = NO_DETAIL_ERR;
                return false;
            }
            init = reg.pose;
            auto warped = directWarp(tgtP, reg.pose);
            prevLuma = std::move(warped.first);
            prevValid = std::move(warped.second);
            prevHasValid = true;
            pairs.emplace_back(size_t(idx - dir), u, reg.overlap * k * k);
            rmss.push_back(reg.rms);
            poses[u] = reg.pose;
            idx += dir;
        }
    }

    const std::array<double, 2> center = {double(fw) * 0.5, double(fh) * 0.5};
    const Homography toCenter{{1.0, 0.0, center[0], 0.0, 1.0, center[1], 0.0, 0.0, 1.0}};
    auto makePl = [&](const Homography& hm) -> Placement {
        Placement pl;
        pl.projection = Projection::Plane;
        pl.focal = double((std::max)(fw, fh));
        pl.center = center;
        pl.k1 = 0.0;
        pl.h = hm.mul(toCenter);
        return pl;
    };

    out = Alignment{};
    out.layout = resolvedLayout;
    out.reference = reference;
    out.placements.resize(n);
    for (size_t i = 0; i < n; ++i) {
        if (i == reference) out.placements[i] = makePl(Homography::identity());
        else if (poses[i])  out.placements[i] = makePl(poses[i]->matrix(fw, fh));
    }
    out.focal = 0.0;
    out.k1 = 0.0;
    out.pairs = std::move(pairs);
    double sumRms = 0.0;
    for (double r : rmss) sumRms += r;
    out.rms = rmss.empty() ? 0.0 : sumRms / double(rmss.size());
    return true;
}

namespace {

// Infer the outside default (0 or 255) of a layer mask from its four corners.
uint8_t inferMaskOutsideDefault(const Layer& src) {
    if (!src.hasMask || src.mask.size() != size_t(src.img.w) * size_t(src.img.h) || src.img.w == 0 || src.img.h == 0) {
        return 255;
    }
    const int w = src.img.w, h = src.img.h;
    const uint8_t corners[4] = {
        src.mask[0],
        src.mask[size_t(w - 1)],
        src.mask[size_t(h - 1) * size_t(w)],
        src.mask[size_t(h - 1) * size_t(w) + size_t(w - 1)],
    };
    int hi = 0;
    for (uint8_t c : corners) { if (c >= 128) ++hi; }
    return hi >= 2 ? 255 : 0;
}

// Sample a premultiplied RGBA layer at source document coords (u, v) using Nearest, Bilinear or Keys Bicubic.
// after PhotoCraft (crates/algo/src/transform.rs warp inner loop)
void samplePremulLayer(
    const Layer& src, const std::vector<float>& premul, Rect srcRect,
    double u, double v, Interp interp, double footU, double footV, uint8_t out[4]) {
    if (u < double(srcRect.x0) - 1.0 || v < double(srcRect.y0) - 1.0 ||
        u > double(srcRect.x1) || v > double(srcRect.y1)) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    auto at = [&](int dx, int dy, int c) -> double {
        const int lx = dx - src.x;
        const int ly = dy - src.y;
        if (lx < 0 || ly < 0 || lx >= src.img.w || ly >= src.img.h) return 0.0;
        return double(premul[(size_t(ly) * size_t(src.img.w) + size_t(lx)) * 4 + size_t(c)]);
    };
    auto clamped = [&](int dx, int dy, int c) -> double {
        const int cx = (std::max)(srcRect.x0, (std::min)(dx, srcRect.x1 - 1));
        const int cy = (std::max)(srcRect.y0, (std::min)(dy, srcRect.y1 - 1));
        return at(cx, cy, c);
    };

    double acc[4] = {0.0, 0.0, 0.0, 0.0};
    if (interp == Interp::Nearest) {
        const int ix = int(std::floor(u + 0.5));
        const int iy = int(std::floor(v + 0.5));
        for (int c = 0; c < 4; ++c) acc[c] = at(ix, iy, c);
    } else if (interp == Interp::Bilinear) {
        const int ix = int(std::floor(u));
        const int iy = int(std::floor(v));
        const double fx = u - double(ix);
        const double fy = v - double(iy);
        const double w00 = (1.0 - fx) * (1.0 - fy);
        const double w10 = fx * (1.0 - fy);
        const double w01 = (1.0 - fx) * fy;
        const double w11 = fx * fy;
        for (int c = 0; c < 4; ++c) {
            acc[c] = clamped(ix, iy, c) * w00 + clamped(ix + 1, iy, c) * w10 +
                     clamped(ix, iy + 1, c) * w01 + clamped(ix + 1, iy + 1, c) * w11;
        }
    } else {
        const int ix = int(std::floor(u));
        const int iy = int(std::floor(v));
        const auto wx = bicubicWeights(u - double(ix));
        const auto wy = bicubicWeights(v - double(iy));
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i) {
                const double k = wx[i] * wy[j];
                for (int c = 0; c < 4; ++c) acc[c] += clamped(ix - 1 + i, iy - 1 + j, c) * k;
            }
        }
    }
    if (interp != Interp::Nearest) {
        const double uc = u + 0.5, vc = v + 0.5;
        const double cu = clampD((std::min)(uc - double(srcRect.x0), double(srcRect.x1) - uc) / footU + 0.5, 0.0, 1.0);
        const double cv = clampD((std::min)(vc - double(srcRect.y0), double(srcRect.y1) - vc) / footV + 0.5, 0.0, 1.0);
        const double cov = cu * cv;
        for (int c = 0; c < 4; ++c) acc[c] *= cov;
    }
    const double al = clampD(acc[3], 0.0, 1.0);
    if (al <= 0.0 || acc[3] <= 0.0) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    // Un-premultiply by unclamped acc[3] so bicubic overshoot doesn't brighten semi-transparent edges (#6203).
    out[0] = to8(float(acc[0] / acc[3]));
    out[1] = to8(float(acc[1] / acc[3]));
    out[2] = to8(float(acc[2] / acc[3]));
    out[3] = to8(float(al));
}

// Sample a 1-channel layer mask bilinearly with its border default outside the mask rect.
uint8_t sampleMaskBilinear(const Layer& src, double u, double v, uint8_t outside) {
    if (u < double(src.x) - 0.5 || v < double(src.y) - 0.5 ||
        u >= double(src.x + src.img.w) - 0.5 || v >= double(src.y + src.img.h) - 0.5) {
        return outside;
    }
    const int ix = int(std::floor(u));
    const int iy = int(std::floor(v));
    const double fx = u - double(ix);
    const double fy = v - double(iy);
    auto at = [&](int dx, int dy) -> double {
        const int lx = dx - src.x;
        const int ly = dy - src.y;
        if (lx < 0 || ly < 0 || lx >= src.img.w || ly >= src.img.h) return double(outside);
        return double(src.mask[size_t(ly) * size_t(src.img.w) + size_t(lx)]);
    };
    const double top = at(ix, iy) * (1.0 - fx) + at(ix + 1, iy) * fx;
    const double bot = at(ix, iy + 1) * (1.0 - fx) + at(ix + 1, iy + 1) * fx;
    const double val = top * (1.0 - fy) + bot * fy;
    return uint8_t(clampD(std::floor(val + 0.5), 0.0, 255.0));
}

} // namespace

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs warp_placed)
bool warpPlacedLayer(
    const Layer& src, Rect srcRect, std::pair<double, double> origin,
    const Placement& plIn, std::pair<double, double> offset, Interp interp,
    const Rect* keepMaskBounds, Layer& dst, std::string& err) {
    dst = src;
    if (srcRect.empty()) return true;
    const Placement pl = plIn.translated(offset.first, offset.second);

    // Compute warped destination bounds by sampling the edges of srcRect.
    double bx0 = (std::numeric_limits<double>::max)();
    double by0 = (std::numeric_limits<double>::max)();
    double bx1 = (std::numeric_limits<double>::lowest)();
    double by1 = (std::numeric_limits<double>::lowest)();
    constexpr int kEdgeSteps = 32;
    const double rx0 = double(srcRect.x0), ry0 = double(srcRect.y0);
    const double rw = double(srcRect.x1 - srcRect.x0), rh = double(srcRect.y1 - srcRect.y0);
    for (int i = 0; i <= kEdgeSteps; ++i) {
        const double t = double(i) / double(kEdgeSteps);
        const std::pair<double, double> pts[4] = {
            {rx0 + t * rw, ry0}, {rx0 + t * rw, ry0 + rh},
            {rx0, ry0 + t * rh}, {rx0 + rw, ry0 + t * rh}
        };
        for (const auto& [sx, sy] : pts) {
            const auto [ux, uy] = pl.forward(sx - origin.first, sy - origin.second);
            if (std::isfinite(ux) && std::isfinite(uy)) {
                bx0 = (std::min)(bx0, ux);
                by0 = (std::min)(by0, uy);
                bx1 = (std::max)(bx1, ux);
                by1 = (std::max)(by1, uy);
            }
        }
    }
    if (!std::isfinite(bx0) || !std::isfinite(by0) || bx0 >= bx1 || by0 >= by1) {
        err = "warp produced empty bounds";
        return false;
    }
    Rect dstRect{int(std::floor(bx0)) - 1, int(std::floor(by0)) - 1, int(std::ceil(bx1)) + 1, int(std::ceil(by1)) + 1};
    if (src.hasMask && keepMaskBounds && !keepMaskBounds->empty()) {
        dstRect = dstRect.unite(*keepMaskBounds);
    }
    const int outW = dstRect.x1 - dstRect.x0;
    const int outH = dstRect.y1 - dstRect.y0;
    if (outW <= 0 || outH <= 0 || outW > 30000 || outH > 30000 || int64_t(outW) * int64_t(outH) > 250000000LL) {
        err = "warped layer exceeds maximum dimensions";
        return false;
    }

    // Build premultiplied float source buffer.
    std::vector<float> premul(size_t(src.img.w) * size_t(src.img.h) * 4, 0.0f);
    for (size_t i = 0; i < size_t(src.img.w) * size_t(src.img.h); ++i) {
        const float a = src.img.px[i * 4 + 3] / 255.0f;
        premul[i * 4 + 0] = (src.img.px[i * 4 + 0] / 255.0f) * a;
        premul[i * 4 + 1] = (src.img.px[i * 4 + 1] / 255.0f) * a;
        premul[i * 4 + 2] = (src.img.px[i * 4 + 2] / 255.0f) * a;
        premul[i * 4 + 3] = a;
    }

    const auto planeH = planeMatrix(pl, origin);
    const std::optional<Homography> planeInv = planeH ? planeH->inverse() : std::nullopt;
    const bool usePlane = planeH.has_value() && planeInv.has_value();

    // Estimate source footprint at destination centre for antialiased rect-edge coverage.
    const double mx = 0.5 * double(dstRect.x0 + dstRect.x1);
    const double my = 0.5 * double(dstRect.y0 + dstRect.y1);
    auto invMap = [&](double x, double y) -> std::optional<std::pair<double, double>> {
        if (usePlane) {
            const double ww = planeInv->w(x, y);
            if (ww <= 1e-12) return std::nullopt;
            return planeInv->apply(x, y);
        }
        auto p = pl.inverse(x, y);
        if (!p) return std::nullopt;
        return std::make_pair(p->first + origin.first, p->second + origin.second);
    };
    double footU = 1.0, footV = 1.0;
    if (auto o = invMap(mx, my)) {
        auto dx = invMap(mx + 1.0, my);
        auto dy = invMap(mx, my + 1.0);
        if (dx && dy) {
            const double eu = std::fabs(dx->first - o->first) + std::fabs(dy->first - o->first);
            const double ev = std::fabs(dx->second - o->second) + std::fabs(dy->second - o->second);
            if (std::isfinite(eu) && eu > 1e-12) footU = eu;
            if (std::isfinite(ev) && ev > 1e-12) footV = ev;
        }
    }

    Image outImg(outW, outH);
    const bool doMask = src.hasMask && src.mask.size() == size_t(src.img.w) * size_t(src.img.h);
    const uint8_t maskDefault = doMask ? inferMaskOutsideDefault(src) : 255;
    std::vector<uint8_t> outMask;
    if (doMask) outMask.assign(size_t(outW) * size_t(outH), maskDefault);

    for (int y = dstRect.y0; y < dstRect.y1; ++y) {
        const int oy = y - dstRect.y0;
        for (int x = dstRect.x0; x < dstRect.x1; ++x) {
            const int ox = x - dstRect.x0;
            auto pt = invMap(double(x) + 0.5, double(y) + 0.5);
            if (!pt) continue;
            const double u = pt->first - 0.5;
            const double v = pt->second - 0.5;
            samplePremulLayer(src, premul, srcRect, u, v, interp, footU, footV, outImg.at(ox, oy));
            if (doMask) {
                outMask[size_t(oy) * size_t(outW) + size_t(ox)] = sampleMaskBilinear(src, u, v, maskDefault);
            }
        }
    }

    dst.x = dstRect.x0;
    dst.y = dstRect.y0;
    dst.img = std::move(outImg);
    if (doMask) {
        dst.hasMask = true;
        dst.mask = std::move(outMask);
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds.rs selected_pixel_layers)
std::vector<int> selectedPixelLayers(const Doc& d, const std::vector<int>& selected) {
    std::vector<int> ids;
    for (int idx : selected) {
        if (idx < 0 || idx >= int(d.layers.size())) continue;
        const Layer& l = d.layers[idx];
        if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) continue;
        ids.push_back(idx);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds.rs pinned)
bool isLayerPinned(const Doc& d, int layerIndex) {
    if (layerIndex < 0 || layerIndex >= int(d.layers.size())) return false;
    const Layer& l = d.layers[layerIndex];
    if (l.groupId != 0 && groupLocked(d, l.groupId)) return true;
    return false;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds.rs auto_align)
bool autoAlignLayers(Doc& d, const std::vector<int>& selected, const AutoAlignOpts& opts, AutoAlignResult& out, std::string& err) {
    const std::vector<int> ids = selectedPixelLayers(d, selected);
    if (ids.size() < 2) {
        err = "select two or more pixel layers";
        return false;
    }

    int reference = -1;
    if (opts.referenceLayer >= 0) {
        if (std::find(ids.begin(), ids.end(), opts.referenceLayer) == ids.end()) {
            err = "reference layer is not a selected pixel layer";
            return false;
        }
        reference = opts.referenceLayer;
    } else {
        // As in Photoshop, a locked layer stays put: it becomes the reference (#7080).
        for (int id : ids) {
            if (isLayerPinned(d, id)) { reference = id; break; }
        }
        if (reference < 0) reference = ids[0];
    }
    const size_t refIdx = size_t(std::find(ids.begin(), ids.end(), reference) - ids.begin());
    const Rect area{0, 0, d.w, d.h};
    std::vector<LayerSlice> images;
    images.reserve(ids.size());
    for (int id : ids) images.push_back(LayerSlice{&d.layers[id], area});

    std::optional<Alignment> byFeatures;
    if (opts.registration != RegistrationMode::Intensity) {
        byFeatures = registerLayers(images, opts.projection, refIdx, opts.geometricCorrection, std::nullopt);
    }
    Alignment al;
    std::string used;
    if (byFeatures) {
        al = std::move(*byFeatures);
        used = "features";
    } else if (opts.registration == RegistrationMode::Features) {
        err = NO_DETAIL_ERR;
        return false;
    } else {
        std::string derr;
        if (!registerLayersDirect(images, opts.projection, refIdx, al, derr)) {
            err = (opts.registration == RegistrationMode::Intensity && derr != NO_DETAIL_ERR) ? derr : NO_DETAIL_ERR;
            return false;
        }
        used = "intensity";
    }

    const bool planar = (al.layout == Layout::Perspective || al.layout == Layout::Collage || al.layout == Layout::Reposition);
    std::vector<size_t> inliers(ids.size(), 0);
    for (const auto& [a, b, nInl] : al.pairs) {
        if (a < inliers.size()) inliers[a] += nInl;
        if (b < inliers.size()) inliers[b] += nInl;
    }
    std::vector<size_t> moves;
    std::vector<int> failed;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (al.placements[i]) {
            if (i != refIdx || !planar) moves.push_back(i);
        } else {
            failed.push_back(ids[i]);
        }
    }
    if (moves.empty()) {
        err = NO_DETAIL_ERR;
        return false;
    }
    for (size_t i : moves) {
        if (isLayerPinned(d, ids[i])) {
            err = "Auto-Align can't move the locked layer \"" + d.layers[ids[i]].name + "\"";
            return false;
        }
    }

    std::vector<std::pair<int, Layer>> warped;
    warped.reserve(moves.size());
    for (size_t i : moves) {
        const Placement& pl = *al.placements[i];
        const Layer& srcLayer = d.layers[ids[i]];
        const Rect b = layerContentBounds(srcLayer);
        Layer dstLayer = srcLayer;
        if (!b.empty()) {
            if (!warpPlacedLayer(srcLayer, b, {0.0, 0.0}, pl, {0.0, 0.0}, opts.interpolation, &area, dstLayer, err)) {
                return false;
            }
        }
        warped.emplace_back(ids[i], std::move(dstLayer));
    }

    for (auto& [idx, layer] : warped) {
        // Photoshop turns the Background into a normal layer ("Layer 0") before moving it.
        if (idx == 0 && layer.name == "Background") layer.name = "Layer 0";
        d.layers[idx] = std::move(layer);
    }
    d.dirty = true;

    const char* modelStr = "perspective";
    switch (al.layout) {
    case Layout::Reposition: modelStr = "reposition"; break;
    case Layout::Collage: modelStr = "collage"; break;
    case Layout::Perspective:
    case Layout::Auto: modelStr = "perspective"; break;
    case Layout::Cylindrical: modelStr = "cylindrical"; break;
    case Layout::Spherical: modelStr = "spherical"; break;
    }

    out = AutoAlignResult{};
    out.referenceLayer = reference;
    out.layout = al.layout;
    out.registrationUsed = used;
    out.focal = al.focal;
    out.k1 = al.k1;
    out.rms = al.rms;
    out.failed = std::move(failed);
    for (size_t i : moves) {
        if (!al.placements[i]) continue;
        AlignedLayerInfo info;
        info.layerIndex = ids[i];
        info.model = modelStr;
        info.matches = inliers[i];
        info.matrix = planeMatrix(*al.placements[i], {0.0, 0.0});
        out.aligned.push_back(std::move(info));
    }
    return true;
}

} // namespace Merge
