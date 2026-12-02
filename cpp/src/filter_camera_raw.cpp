// Chimera - RAW Develop / Camera Raw Filter ported from PhotoCraft:
//   - crates/algo/src/camera_raw.rs (9-stage float develop pipeline, Calibration, Auto Tone)
//   - crates/algo/src/camera_raw/local_tone.rs (Fast Local Laplacian Filter for Shadows & Highlights)
//   - crates/algo/src/camera_raw/whites_blacks.rs (adaptive measured Whites & Blacks tables)
//   - crates/algo/src/camera_raw/spatial.rs (Dehaze, Clarity, Texture)
//   - crates/algo/src/camera_raw/per_pixel.rs (Grade, Vignette, Grain, WB gains)
#include "filters.h"
#include "doc.h"
#include "imgui.h"
#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numeric>
#include <thread>
#include <vector>

namespace {

static const float CR_TAU = 6.28318530717958647692f;
static const float CR_HSL_BANDS[8] = {0.0f, 30.0f, 60.0f, 120.0f, 180.0f, 240.0f, 270.0f, 300.0f};
static const float CR_CALIBRATION_TURN = 30.0f;

static inline float crRemEuclid(float a, float b) {
    float r = std::fmod(a, b);
    if (r < 0.0f) r += b;
    return r;
}

static inline float crLuma(const float c[3]) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}
static inline float crLuma3(std::array<float, 3> c) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

// after PhotoCraft (crates/algo/src/photo_util.rs srgb_to_linear / linear_to_srgb)
static inline float crSrgbToLinear(float v) {
    return v <= 0.04045f ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}
static inline float crLinearToSrgb(float v) {
    return v <= 0.0031308f ? (v * 12.92f) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
}

// after PhotoCraft (crates/algo/src/camera_raw.rs Encoding)
struct CrEncoding {
    float gamma = 0.0f;
    static CrEncoding of(float g) {
        return {(std::isfinite(g) && g > 0.0f) ? std::clamp(g, 0.5f, 4.0f) : 0.0f};
    }
    float decode(float v) const {
        return gamma > 0.0f ? std::pow(std::max(0.0f, v), gamma) : crSrgbToLinear(v);
    }
    float encode(float v) const {
        return gamma > 0.0f ? std::pow(std::max(0.0f, v), 1.0f / gamma) : crLinearToSrgb(v);
    }
};

// after PhotoCraft (crates/algo/src/photo_util.rs hash01)
static inline float crHash01(int64_t x, int64_t y, uint64_t seed) {
    uint64_t z = ((uint64_t)x * 0x9E3779B97F4A7C15ULL) ^ ((uint64_t)y * 0xC2B2AE3D27D4EB4FULL) ^ (seed * 0x165667B19E3779F9ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return (float)(z >> 40) / (float)(1ULL << 24);
}

static inline float crSmoothstep(float e0, float e1, float x) {
    if (e1 <= e0) return x >= e1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline float crBilinear(const std::vector<float>& buf, int w, int h, float x, float y) {
    const float cx = std::clamp(x, 0.0f, (float)(w - 1));
    const float cy = std::clamp(y, 0.0f, (float)(h - 1));
    const int x0 = (int)std::floor(cx), y0 = (int)std::floor(cy);
    const int x1 = std::min(w - 1, x0 + 1), y1 = std::min(h - 1, y0 + 1);
    const float tx = cx - (float)x0, ty = cy - (float)y0;
    const float p00 = buf[(size_t)y0 * w + x0], p10 = buf[(size_t)y0 * w + x1];
    const float p01 = buf[(size_t)y1 * w + x0], p11 = buf[(size_t)y1 * w + x1];
    const float top = p00 + (p10 - p00) * tx;
    const float bot = p01 + (p11 - p01) * tx;
    return top + (bot - top) * ty;
}

template <class F> static void crParRows(int h, const F& fn) {
    if (h <= 0) return;
    const int n = h < 32 ? 1 : (int)std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    if (n <= 1) {
        for (int y = 0; y < h; ++y) fn(y);
        return;
    }
    std::vector<std::thread> threads;
    threads.reserve((size_t)n);
    for (int k = 0; k < n; ++k) {
        threads.emplace_back([k, n, h, &fn] {
            for (int y = k; y < h; y += n) fn(y);
        });
    }
    for (auto& t : threads) t.join();
}

static inline size_t crDivCeil(size_t a, size_t b) { return (a + b - 1) / b; }

static inline size_t crQuantileRank(size_t len, float q) {
    if (len == 0) return 0;
    return std::min(len - 1, (size_t)std::lround((float)(len - 1) * std::clamp(q, 0.0f, 1.0f)));
}

static inline bool crTotalLt(float a, float b) {
    const bool na = std::isnan(a), nb = std::isnan(b);
    if (na != nb) return nb;
    if (a != b) return a < b;
    uint32_t ua = 0, ub = 0;
    std::memcpy(&ua, &a, 4); std::memcpy(&ub, &b, 4);
    auto ord = [](uint32_t u) { return (u & 0x80000000u) ? ~u : (u ^ 0x80000000u); };
    return ord(ua) < ord(ub);
}

static float crQuantile(const std::vector<float>& v, float q) {
    if (v.empty()) return 0.0f;
    std::vector<float> s = v;
    const size_t idx = crQuantileRank(s.size(), q);
    std::nth_element(s.begin(), s.begin() + idx, s.end(), crTotalLt);
    return s[idx];
}

// after PhotoCraft (crates/algo/src/camera_raw.rs rgb_to_hsv / hsv_to_rgb)
static std::array<float, 3> crRgbToHsv(std::array<float, 3> c) {
    const float mx = std::max({c[0], c[1], c[2]});
    const float mn = std::min({c[0], c[1], c[2]});
    const float d = mx - mn;
    float h = 0.0f;
    if (d > 1e-9f) {
        if (mx == c[0]) h = 60.0f * crRemEuclid((c[1] - c[2]) / d, 6.0f);
        else if (mx == c[1]) h = 60.0f * ((c[2] - c[0]) / d + 2.0f);
        else h = 60.0f * ((c[0] - c[1]) / d + 4.0f);
    }
    return {h, mx > 1e-9f ? d / mx : 0.0f, mx};
}

static std::array<float, 3> crHsvToRgb(float h, float s, float v) {
    const float hh = crRemEuclid(h, 360.0f) / 60.0f;
    const float c = v * s;
    const float x = c * (1.0f - std::fabs(std::fmod(hh, 2.0f) - 1.0f));
    float r = 0, g = 0, b = 0;
    switch ((int)hh) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    const float m = v - c;
    return {r + m, g + m, b + m};
}

// after PhotoCraft (crates/algo/src/fxutil.rs gauss_box_radii)
static std::vector<int> crGaussRadii(float sigma) {
    if (!(sigma >= 0.3f)) return {};
    const float n = 3.0f;
    const float wIdeal = std::sqrt(12.0f * sigma * sigma / n + 1.0f);
    int wl = (int)std::floor(wIdeal);
    if (wl % 2 == 0) --wl;
    wl = std::max(1, wl);
    const int wu = wl + 2;
    const int m = (int)std::clamp(
        std::round((12.0f * sigma * sigma - n * (float)(wl * wl) - 4.0f * n * (float)wl - 3.0f * n) / (-4.0f * (float)wl - 4.0f)),
        0.0f, n);
    std::vector<int> radii(3);
    for (int i = 0; i < 3; ++i) radii[i] = i < m ? (wl - 1) / 2 : (wu - 1) / 2;
    if (radii[0] == 0 && radii[1] == 0 && radii[2] == 0) radii[0] = 1;
    return radii;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs box_mean)
static std::vector<float> crBoxMean(const std::vector<float>& v, int w, int h, int r) {
    if (r <= 0 || w <= 0 || h <= 0) return v;
    const double norm = 1.0 / (double)(2 * r + 1);
    std::vector<float> tmp((size_t)w * h, 0.0f);
    crParRows(h, [&](int y) {
        const float* src = &v[(size_t)y * w];
        float* row = &tmp[(size_t)y * w];
        auto at = [&](int k) { return (double)src[std::clamp(k, 0, w - 1)]; };
        double acc = 0.0;
        for (int k = -r; k <= r; ++k) acc += at(k);
        for (int x = 0; x < w; ++x) {
            row[x] = (float)(acc * norm);
            acc += at(x + r + 1) - at(x - r);
        }
    });
    std::vector<float> out((size_t)w * h, 0.0f);
    const int BAND = 256;
    const int nBands = (w + BAND - 1) / BAND;
    auto doBand = [&](int b) {
        const int x0 = b * BAND, x1 = std::min(w, x0 + BAND), bw = x1 - x0;
        std::vector<double> acc((size_t)bw, 0.0);
        for (int y = -r; y <= r; ++y) {
            const float* src = &tmp[(size_t)std::clamp(y, 0, h - 1) * w + x0];
            for (int x = 0; x < bw; ++x) acc[x] += (double)src[x];
        }
        for (int y = 0; y < h; ++y) {
            float* dst = &out[(size_t)y * w + x0];
            for (int x = 0; x < bw; ++x) dst[x] = (float)(acc[x] * norm);
            const float* addR = &tmp[(size_t)std::clamp(y + r + 1, 0, h - 1) * w + x0];
            const float* subR = &tmp[(size_t)std::clamp(y - r, 0, h - 1) * w + x0];
            for (int x = 0; x < bw; ++x) acc[x] += (double)addR[x] - (double)subR[x];
        }
    };
    if (nBands <= 1 || h < 64) {
        for (int b = 0; b < nBands; ++b) doBand(b);
    } else {
        const int nt = std::min(nBands, (int)std::max(1u, std::min(16u, std::thread::hardware_concurrency())));
        std::vector<std::thread> ts;
        for (int t = 0; t < nt; ++t) {
            ts.emplace_back([t, nt, nBands, &doBand] {
                for (int b = t; b < nBands; b += nt) doBand(b);
            });
        }
        for (auto& th : ts) th.join();
    }
    return out;
}

static std::vector<float> crBoxMeans(const std::vector<float>& v, int w, int h, const std::vector<int>& radii) {
    std::vector<float> out = v;
    for (int r : radii) out = crBoxMean(out, w, h, r);
    return out;
}

static std::vector<float> crGauss(const std::vector<float>& v, int w, int h, float sigma) {
    return crBoxMeans(v, w, h, crGaussRadii(sigma));
}

// after PhotoCraft (crates/algo/src/camera_raw.rs guided & guided_fast)
static std::vector<float> crGuided(const std::vector<float>& I, const std::vector<float>& P, int w, int h, int r, float eps) {
    const size_t n = (size_t)w * h;
    const auto mi = crBoxMean(I, w, h, r);
    const auto mp = crBoxMean(P, w, h, r);
    std::vector<float> ip(n), ii(n);
    for (size_t k = 0; k < n; ++k) { ip[k] = I[k] * P[k]; ii[k] = I[k] * I[k]; }
    const auto mip = crBoxMean(ip, w, h, r);
    const auto mii = crBoxMean(ii, w, h, r);
    std::vector<float> a(n), b(n);
    for (size_t k = 0; k < n; ++k) {
        a[k] = (mip[k] - mi[k] * mp[k]) / (mii[k] - mi[k] * mi[k] + eps);
        b[k] = mp[k] - a[k] * mi[k];
    }
    const auto ma = crBoxMean(a, w, h, r);
    const auto mb = crBoxMean(b, w, h, r);
    std::vector<float> out(n);
    for (size_t k = 0; k < n; ++k) out[k] = ma[k] * I[k] + mb[k];
    return out;
}

static std::pair<int, int> crFastGuidedSteps(int r) {
    const int s = std::clamp(r / 8, 1, 8);
    return {s, s == 1 ? r : std::max(1, r / s)};
}

static std::vector<float> crGuidedFast(const std::vector<float>& I, const std::vector<float>& P, int w, int h, int r, float eps) {
    const auto [s, rs] = crFastGuidedSteps(r);
    if (s == 1) return crGuided(I, P, w, h, r, eps);
    const int sw = (w + s - 1) / s, sh = (h + s - 1) / s;
    auto down = [&](const std::vector<float>& v) {
        std::vector<float> o((size_t)sw * sh, 0.0f), cnt((size_t)sw * sh, 0.0f);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t k = (size_t)(y / s) * sw + (x / s);
                o[k] += v[(size_t)y * w + x]; cnt[k] += 1.0f;
            }
        for (size_t k = 0; k < o.size(); ++k) o[k] /= std::max(1.0f, cnt[k]);
        return o;
    };
    const auto si = down(I), sp = down(P);
    const size_t sn = (size_t)sw * sh;
    const auto mi = crBoxMean(si, sw, sh, rs);
    const auto mp = crBoxMean(sp, sw, sh, rs);
    std::vector<float> ip(sn), ii(sn);
    for (size_t k = 0; k < sn; ++k) { ip[k] = si[k] * sp[k]; ii[k] = si[k] * si[k]; }
    const auto mip = crBoxMean(ip, sw, sh, rs);
    const auto mii = crBoxMean(ii, sw, sh, rs);
    std::vector<float> a(sn), b(sn);
    for (size_t k = 0; k < sn; ++k) {
        a[k] = (mip[k] - mi[k] * mp[k]) / (mii[k] - mi[k] * mi[k] + eps);
        b[k] = mp[k] - a[k] * mi[k];
    }
    const auto ma = crBoxMean(a, sw, sh, rs);
    const auto mb = crBoxMean(b, sw, sh, rs);
    std::vector<float> out((size_t)w * h);
    const float sf = (float)s;
    crParRows(h, [&](int y) {
        const float fy = ((float)y + 0.5f) / sf - 0.5f;
        for (int x = 0; x < w; ++x) {
            const float fx = ((float)x + 0.5f) / sf - 0.5f;
            const float av = crBilinear(ma, sw, sh, fx, fy);
            const float bv = crBilinear(mb, sw, sh, fx, fy);
            out[(size_t)y * w + x] = av * I[(size_t)y * w + x] + bv;
        }
    });
    return out;
}

// ===========================================================================
// Local Tone: Fast Local Laplacian Filter (crates/algo/src/camera_raw/local_tone.rs)
// ===========================================================================
struct CrPlane { int w = 0, h = 0; std::vector<float> v; };

static const float LT_TAPS[5] = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f, 4.0f / 16.0f, 1.0f / 16.0f};
static const float LT_REF_STEP = 0.125f;
static const int LT_MAX_REFS = 96;
static const float LT_LOG_FLOOR = 1.0f / 65536.0f;
static const int LT_WORK_SIDE = 1600;
static const int LT_RANGE_SIDE = 256;
static const float LT_SHADOWS_OWN[5] = {-0.017f, 0.466f, 0.886f, 1.221f, -0.081f};
static const float LT_SHADOWS_AROUND[5] = {4.566f, 4.067f, 1.088f, 0.149f, 0.878f};
static const float LT_SHADOWS_SIGMA = 0.571f;
static const float LT_SHADOWS_DOWN = 0.808f;
static const float LT_HI_PULL[5] = {0.179f, 0.141f, 0.196f, 0.629f, 2.07f};
static const float LT_HI_PUSH[5] = {0.156f, 0.08f, 0.175f, 0.049f, 1.261f};
static const float LT_HI_SIGMA = 0.05f;

static inline int ltMirror(int i, int n) {
    if (n <= 1) return 0;
    const int p = 2 * (n - 1);
    int m = i % p;
    if (m < 0) m += p;
    return m >= n ? (p - m) : m;
}

static inline float ltKnot(float t, const float k[5]) {
    const float x = std::clamp(t, 0.0f, 1.0f) * 4.0f;
    const int i = std::min(3, (int)x);
    return k[i] + (k[i + 1] - k[i]) * (x - (float)i);
}

static inline float ltExcess(float d, float sigma) {
    return d - sigma * std::tanh(d / sigma);
}

template <class F> static void ltRows(int w, int h, const F& fn) {
    if (w * h < (1 << 15)) {
        for (int y = 0; y < h; ++y) fn(y);
    } else {
        crParRows(h, fn);
    }
}

static CrPlane ltBlurStep(const CrPlane& p, int step) {
    const int w2 = (p.w + step - 1) / step, h2 = (p.h + step - 1) / step;
    std::vector<float> tmp((size_t)p.w * h2, 0.0f);
    ltRows(p.w, h2, [&](int y2) {
        const int y = y2 * step;
        const float* sr[5];
        for (int k = 0; k < 5; ++k) sr[k] = &p.v[(size_t)ltMirror(y + k - 2, p.h) * p.w];
        float* row = &tmp[(size_t)y2 * p.w];
        for (int x = 0; x < p.w; ++x) {
            float s = 0.0f;
            for (int k = 0; k < 5; ++k) s += LT_TAPS[k] * sr[k][x];
            row[x] = s;
        }
    });
    CrPlane out{w2, h2, std::vector<float>((size_t)w2 * h2, 0.0f)};
    ltRows(w2, h2, [&](int y2) {
        const float* src = &tmp[(size_t)y2 * p.w];
        float* row = &out.v[(size_t)y2 * w2];
        for (int x2 = 0; x2 < w2; ++x2) {
            const int x = x2 * step;
            float s = 0.0f;
            if (x >= 2 && x + 2 < p.w) {
                for (int k = 0; k < 5; ++k) s += LT_TAPS[k] * src[x + k - 2];
            } else {
                for (int k = 0; k < 5; ++k) s += LT_TAPS[k] * src[ltMirror(x + k - 2, p.w)];
            }
            row[x2] = s;
        }
    });
    return out;
}

static CrPlane ltUp(const CrPlane& p, int w, int h) {
    const int lh = std::min(p.h, (h + 1) / 2);
    const int lw = std::min(p.w, (w + 1) / 2);
    auto srcIdx = [](int i, int n, int lim) -> int {
        const int m = ltMirror(i, n);
        return ((m & 1) == 0 && m / 2 < lim) ? (m / 2) : -1;
    };
    std::vector<float> tmp((size_t)lw * h, 0.0f);
    if (lw > 0) {
        ltRows(lw, h, [&](int y) {
            const float* sr[5];
            for (int k = 0; k < 5; ++k) {
                const int r = srcIdx(y + k - 2, h, lh);
                sr[k] = r >= 0 ? &p.v[(size_t)r * p.w] : nullptr;
            }
            float* row = &tmp[(size_t)y * lw];
            for (int j = 0; j < lw; ++j) {
                float s = 0.0f;
                for (int k = 0; k < 5; ++k) if (sr[k]) s += LT_TAPS[k] * (sr[k][j] * 4.0f);
                row[j] = s;
            }
        });
    }
    CrPlane out{w, h, std::vector<float>((size_t)w * h, 0.0f)};
    ltRows(w, h, [&](int y) {
        const float* t = &tmp[(size_t)y * lw];
        float* row = &out.v[(size_t)y * w];
        for (int x = 0; x < w; ++x) {
            float s = 0.0f;
            if (x >= 2 && x + 2 < w) {
                for (int k = 0; k < 5; ++k) {
                    const int i = x + k - 2;
                    if ((i & 1) == 0 && i / 2 < lw) s += LT_TAPS[k] * t[i / 2];
                }
            } else {
                for (int k = 0; k < 5; ++k) {
                    const int j = srcIdx(x + k - 2, w, lw);
                    if (j >= 0) s += LT_TAPS[k] * t[j];
                }
            }
            row[x] = s;
        }
    });
    return out;
}

static inline void ltUpRows(const CrPlane& p, int h, int y, int rowsOut[5]) {
    const int lh = std::min(p.h, (h + 1) / 2);
    for (int k = 0; k < 5; ++k) {
        const int m = ltMirror(y + k - 2, h);
        rowsOut[k] = ((m & 1) == 0 && m / 2 < lh) ? (m / 2) : -1;
    }
}

static inline float ltUpAt(const CrPlane& p, int w, const int rIdx[5], int x) {
    const int lw = std::min(p.w, (w + 1) / 2);
    auto col = [&](int j) {
        float s = 0.0f;
        for (int k = 0; k < 5; ++k)
            if (rIdx[k] >= 0) s += LT_TAPS[k] * (p.v[(size_t)rIdx[k] * p.w + j] * 4.0f);
        return s;
    };
    float s = 0.0f;
    if (x >= 2 && x + 2 < w) {
        for (int k = 0; k < 5; ++k) {
            const int i = x + k - 2;
            if ((i & 1) == 0 && i / 2 < lw) s += LT_TAPS[k] * col(i / 2);
        }
    } else {
        for (int k = 0; k < 5; ++k) {
            const int m = ltMirror(x + k - 2, w);
            if ((m & 1) == 0 && m / 2 < lw) s += LT_TAPS[k] * col(m / 2);
        }
    }
    return s;
}

static int ltDepth(int w, int h) {
    int s = std::min(w, h), n = 1;
    while (s > 2) { s = (s + 1) / 2; ++n; }
    return n;
}

static std::vector<CrPlane> ltGaussian(CrPlane p, int n) {
    std::vector<CrPlane> g;
    g.reserve((size_t)n);
    g.push_back(std::move(p));
    for (int l = 1; l < n; ++l) g.push_back(ltBlurStep(g.back(), 2));
    return g;
}

static std::pair<float, float> ltRange(const CrPlane& u) {
    const int f = std::max(1, (std::max(u.w, u.h) + LT_RANGE_SIDE - 1) / LT_RANGE_SIDE);
    const int sw = (u.w + f - 1) / f, sh = (u.h + f - 1) / f;
    std::vector<double> sum((size_t)sw * sh, 0.0);
    std::vector<uint32_t> cnt((size_t)sw * sh, 0);
    for (int y = 0; y < u.h; ++y)
        for (int x = 0; x < u.w; ++x) {
            const size_t idx = (size_t)(y / f) * sw + (x / f);
            sum[idx] += (double)u.v[(size_t)y * u.w + x];
            ++cnt[idx];
        }
    std::vector<float> cells;
    cells.reserve(sum.size());
    for (size_t i = 0; i < sum.size(); ++i)
        if (cnt[i] > 0) cells.push_back((float)(sum[i] / (double)cnt[i]));
    return {crQuantile(cells, 0.01f), crQuantile(cells, 0.99f)};
}

template <class F> static CrPlane ltLlf(const CrPlane& u, const F& remap) {
    const int n = ltDepth(u.w, u.h);
    const auto g = ltGaussian(u, n);
    float hi = -std::numeric_limits<float>::infinity();
    for (float v : u.v) hi = std::max(hi, v);
    const float lo = std::min(crQuantile(u.v, 0.001f), hi);
    if (!(hi - lo > 1e-6f)) return u;
    const int refs = std::clamp((int)std::ceil((hi - lo) / LT_REF_STEP) + 1, 2, LT_MAX_REFS);
    const float step = (hi - lo) / (float)(refs - 1);
    std::vector<std::vector<float>> lap((size_t)(n - 1));
    for (int l = 0; l < n - 1; ++l) lap[l].assign(g[l].v.size(), 0.0f);

    for (int k = 0; k < refs; ++k) {
        const float r = lo + step * (float)k;
        CrPlane m = u;
        ltRows(u.w, u.h, [&](int y) {
            float* row = &m.v[(size_t)y * u.w];
            for (int x = 0; x < u.w; ++x) row[x] = remap(row[x], r);
        });
        const auto gr = ltGaussian(std::move(m), n);
        for (int l = 0; l < n - 1; ++l) {
            const int lw = g[l].w, lh = g[l].h;
            const auto& gl = g[l].v;
            const auto& fine = gr[l].v;
            const auto& coarse = gr[l + 1];
            ltRows(lw, lh, [&](int y) {
                int rIdx[5];
                ltUpRows(coarse, lh, y, rIdx);
                float* row = &lap[l][(size_t)y * lw];
                for (int x = 0; x < lw; ++x) {
                    const size_t i = (size_t)y * lw + x;
                    const float wgt = std::max(0.0f, 1.0f - std::fabs(std::clamp(gl[i], lo, hi) - r) / step);
                    if (wgt > 0.0f) row[x] += wgt * (fine[i] - ltUpAt(coarse, lw, rIdx, x));
                }
            });
        }
    }
    CrPlane o = g[n - 1];
    for (int l = n - 2; l >= 0; --l) {
        CrPlane next = ltUp(o, g[l].w, g[l].h);
        for (size_t i = 0; i < next.v.size(); ++i) next.v[i] += lap[l][i];
        o = std::move(next);
    }
    return o;
}

static CrPlane ltShrink(const CrPlane& u, int f) {
    const int sw = (u.w + f - 1) / f, sh = (u.h + f - 1) / f;
    CrPlane out{sw, sh, std::vector<float>((size_t)sw * sh, 0.0f)};
    crParRows(sh, [&](int y) {
        for (int x = 0; x < sw; ++x) {
            const int x0 = x * f, y0 = y * f;
            const int x1 = std::min(u.w, x0 + f), y1 = std::min(u.h, y0 + f);
            double s = 0.0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx) s += (double)u.v[(size_t)yy * u.w + xx];
            out.v[(size_t)y * sw + x] = (float)(s / (double)((x1 - x0) * (y1 - y0)));
        }
    });
    return out;
}

static std::vector<float> ltGuidedUpsample(const CrPlane& sm, const std::vector<float>& d, const CrPlane& full) {
    const int sw = sm.w, sh = sm.h;
    const size_t sn = (size_t)sw * sh;
    std::vector<float> ud(sn), uu(sn);
    for (size_t i = 0; i < sn; ++i) { ud[i] = sm.v[i] * d[i]; uu[i] = sm.v[i] * sm.v[i]; }
    const auto mu = crBoxMean(sm.v, sw, sh, 2);
    const auto md = crBoxMean(d, sw, sh, 2);
    const auto mud = crBoxMean(ud, sw, sh, 2);
    const auto muu = crBoxMean(uu, sw, sh, 2);
    std::vector<float> a(sn), b(sn);
    for (size_t i = 0; i < sn; ++i) {
        a[i] = (mud[i] - mu[i] * md[i]) / (muu[i] - mu[i] * mu[i] + 0.01f);
        b[i] = md[i] - a[i] * mu[i];
    }
    const auto ma = crBoxMean(a, sw, sh, 2);
    const auto mb = crBoxMean(b, sw, sh, 2);
    const float fx = (float)sw / (float)full.w, fy = (float)sh / (float)full.h;
    std::vector<float> out((size_t)full.w * full.h);
    crParRows(full.h, [&](int y) {
        const float sy = ((float)y + 0.5f) * fy - 0.5f;
        for (int x = 0; x < full.w; ++x) {
            const float sx = ((float)x + 0.5f) * fx - 0.5f;
            const float av = crBilinear(ma, sw, sh, sx, sy);
            const float bv = crBilinear(mb, sw, sh, sx, sy);
            out[(size_t)y * full.w + x] = av * full.v[(size_t)y * full.w + x] + bv;
        }
    });
    return out;
}

// after PhotoCraft (crates/algo/src/camera_raw/local_tone.rs apply)
static void crLocalToneApply(Work& w, float shadows, float highlights, CrEncoding enc) {
    if ((shadows == 0.0f && highlights == 0.0f) || w.w < 2 || w.h < 2) return;
    const int W = w.w, H = w.h;
    CrPlane u{W, H, std::vector<float>((size_t)W * H)};
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        const float lin[3] = {enc.decode(w.px[i * 4 + 0]), enc.decode(w.px[i * 4 + 1]), enc.decode(w.px[i * 4 + 2])};
        u.v[i] = std::log2(std::max(0.0f, crLuma(lin)) + LT_LOG_FLOOR);
    }
    const int f = std::max(1, (std::max(W, H) + LT_WORK_SIDE - 1) / LT_WORK_SIDE);
    const CrPlane sm = (f == 1) ? u : ltShrink(u, f);
    CrPlane o = sm;

    if (highlights != 0.0f) {
        const float amt = std::clamp(highlights, -100.0f, 100.0f) / 100.0f;
        const float* knots = amt < 0.0f ? LT_HI_PULL : LT_HI_PUSH;
        const auto [lo, hi] = ltRange(o);
        const float span = std::max(1.0f, hi - lo);
        CrPlane next = ltLlf(o, [&](float x, float g) {
            return x + ltKnot((g - lo) / span, knots) * amt * ltExcess(std::max(0.0f, x - g), LT_HI_SIGMA);
        });
        const float shift = crQuantile(o.v, 0.01f) - crQuantile(next.v, 0.01f);
        for (float& v : next.v) v += shift;
        o = std::move(next);
    }
    if (shadows != 0.0f) {
        const float rawAmt = std::clamp(shadows, -100.0f, 100.0f) / 100.0f;
        const float amt = rawAmt > 0.0f ? rawAmt : rawAmt * LT_SHADOWS_DOWN;
        const auto [lo, hi] = ltRange(o);
        const float span = std::max(1.0f, hi - lo);
        CrPlane next = ltLlf(o, [&](float x, float g) {
            const float below = std::clamp((g - x) / LT_SHADOWS_SIGMA, 0.0f, 1.0f);
            if (below == 0.0f) return x;
            const float ww = below * below * (3.0f - 2.0f * below);
            return x + amt * ltKnot((x - lo) / span, LT_SHADOWS_OWN) * ltKnot((g - lo) / span, LT_SHADOWS_AROUND) * ww;
        });
        const float shift = crQuantile(o.v, 0.99f) - crQuantile(next.v, 0.99f);
        for (float& v : next.v) v += shift;
        o = std::move(next);
    }

    std::vector<float> change;
    if (f == 1) {
        change.resize(u.v.size());
        for (size_t i = 0; i < u.v.size(); ++i) change[i] = o.v[i] - u.v[i];
    } else {
        std::vector<float> d(sm.v.size());
        for (size_t i = 0; i < sm.v.size(); ++i) d[i] = o.v[i] - sm.v[i];
        change = ltGuidedUpsample(sm, d, u);
    }
    crParRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float gain = std::exp2(change[(size_t)y * W + x]);
            float* q = w.at(x, y);
            for (int c = 0; c < 3; ++c) q[c] = enc.encode(enc.decode(q[c]) * gain);
        }
    });
}

// ===========================================================================
// Whites & Blacks (crates/algo/src/camera_raw/whites_blacks.rs)
// ===========================================================================
static const int WB_STEPS = 33;
static const float WB_WHITES[38][33] = {
    {0.0000f,0.0298f,0.0621f,0.0926f,0.1226f,0.1523f,0.1817f,0.2107f,0.2391f,0.2671f,0.2946f,0.3215f,0.3480f,0.3738f,0.3995f,0.4256f,0.4517f,0.4774f,0.5028f,0.5278f,0.5524f,0.5768f,0.6008f,0.6245f,0.6482f,0.6717f,0.6957f,0.7207f,0.7483f,0.7814f,0.8263f,0.8949f,0.9999f},
    {0.0000f,0.0298f,0.0621f,0.0926f,0.1226f,0.1523f,0.1817f,0.2107f,0.2392f,0.2672f,0.2947f,0.3217f,0.3482f,0.3742f,0.4000f,0.4263f,0.4526f,0.4785f,0.5042f,0.5296f,0.5548f,0.5797f,0.6044f,0.6291f,0.6539f,0.6789f,0.7046f,0.7317f,0.7617f,0.7969f,0.8425f,0.9074f,0.9999f},
    {0.0000f,0.0298f,0.0621f,0.0926f,0.1226f,0.1524f,0.1818f,0.2108f,0.2393f,0.2673f,0.2950f,0.3221f,0.3487f,0.3748f,0.4008f,0.4274f,0.4540f,0.4803f,0.5064f,0.5323f,0.5580f,0.5837f,0.6093f,0.6350f,0.6610f,0.6875f,0.7149f,0.7438f,0.7756f,0.8122f,0.8576f,0.9184f,0.9999f},
    {0.0000f,0.0298f,0.0621f,0.0926f,0.1226f,0.1524f,0.1818f,0.2109f,0.2395f,0.2677f,0.2954f,0.3227f,0.3495f,0.3759f,0.4022f,0.4291f,0.4561f,0.4828f,0.5094f,0.5360f,0.5624f,0.5888f,0.6154f,0.6423f,0.6695f,0.6973f,0.7261f,0.7566f,0.7897f,0.8271f,0.8716f,0.9280f,0.9999f},
    {0.0000f,0.0298f,0.0621f,0.0926f,0.1226f,0.1525f,0.1820f,0.2111f,0.2398f,0.2682f,0.2961f,0.3237f,0.3508f,0.3775f,0.4042f,0.4317f,0.4591f,0.4864f,0.5136f,0.5408f,0.5680f,0.5953f,0.6229f,0.6508f,0.6791f,0.7082f,0.7382f,0.7698f,0.8037f,0.8412f,0.8843f,0.9365f,0.9999f},
    {0.0000f,0.0298f,0.0621f,0.0927f,0.1227f,0.1527f,0.1822f,0.2116f,0.2404f,0.2690f,0.2972f,0.3251f,0.3527f,0.3799f,0.4071f,0.4351f,0.4630f,0.4910f,0.5189f,0.5469f,0.5749f,0.6031f,0.6316f,0.6605f,0.6899f,0.7199f,0.7509f,0.7832f,0.8174f,0.8544f,0.8958f,0.9439f,0.9999f},
    {0.0000f,0.0298f,0.0621f,0.0927f,0.1229f,0.1529f,0.1827f,0.2122f,0.2414f,0.2702f,0.2989f,0.3272f,0.3553f,0.3831f,0.4110f,0.4396f,0.4682f,0.4968f,0.5254f,0.5542f,0.5830f,0.6121f,0.6414f,0.6712f,0.7014f,0.7322f,0.7637f,0.7964f,0.8305f,0.8668f,0.9062f,0.9503f,0.9999f},
    {0.0000f,0.0298f,0.0622f,0.0928f,0.1231f,0.1534f,0.1834f,0.2132f,0.2427f,0.2720f,0.3011f,0.3300f,0.3587f,0.3872f,0.4160f,0.4452f,0.4745f,0.5038f,0.5332f,0.5627f,0.5923f,0.6221f,0.6522f,0.6826f,0.7134f,0.7447f,0.7765f,0.8092f,0.8429f,0.8781f,0.9155f,0.9559f,1.0000f},
    {0.0000f,0.0298f,0.0623f,0.0930f,0.1236f,0.1541f,0.1844f,0.2145f,0.2445f,0.2744f,0.3041f,0.3337f,0.3632f,0.3925f,0.4221f,0.4520f,0.4820f,0.5120f,0.5421f,0.5723f,0.6026f,0.6330f,0.6636f,0.6946f,0.7257f,0.7572f,0.7890f,0.8214f,0.8545f,0.8885f,0.9237f,0.9608f,1.0000f},
    {0.0000f,0.0298f,0.0624f,0.0934f,0.1242f,0.1551f,0.1858f,0.2164f,0.2470f,0.2775f,0.3080f,0.3383f,0.3687f,0.3989f,0.4293f,0.4600f,0.4906f,0.5213f,0.5520f,0.5827f,0.6136f,0.6445f,0.6755f,0.7067f,0.7380f,0.7694f,0.8011f,0.8330f,0.8652f,0.8978f,0.9310f,0.9651f,1.0000f},
    {0.0000f,0.0312f,0.0625f,0.0938f,0.1250f,0.1562f,0.1875f,0.2188f,0.2500f,0.2812f,0.3125f,0.3438f,0.3750f,0.4062f,0.4375f,0.4688f,0.5000f,0.5312f,0.5625f,0.5938f,0.6250f,0.6562f,0.6875f,0.7188f,0.7500f,0.7812f,0.8125f,0.8438f,0.8750f,0.9062f,0.9375f,0.9688f,1.0000f},
    {0.0000f,0.0299f,0.0626f,0.0940f,0.1253f,0.1567f,0.1881f,0.2195f,0.2510f,0.2825f,0.3140f,0.3456f,0.3772f,0.4089f,0.4405f,0.4720f,0.5036f,0.5351f,0.5667f,0.5983f,0.6298f,0.6613f,0.6929f,0.7244f,0.7559f,0.7874f,0.8189f,0.8503f,0.8816f,0.9128f,0.9438f,0.9742f,1.0000f},
    {0.0000f,0.0299f,0.0627f,0.0941f,0.1257f,0.1573f,0.1890f,0.2208f,0.2526f,0.2846f,0.3167f,0.3488f,0.3811f,0.4134f,0.4456f,0.4777f,0.5098f,0.5419f,0.5741f,0.6062f,0.6383f,0.6704f,0.7025f,0.7345f,0.7664f,0.7983f,0.8301f,0.8617f,0.8931f,0.9241f,0.9543f,0.9829f,1.0000f},
    {0.0000f,0.0299f,0.0628f,0.0944f,0.1262f,0.1582f,0.1903f,0.2225f,0.2550f,0.2876f,0.3204f,0.3534f,0.3867f,0.4200f,0.4529f,0.4858f,0.5186f,0.5516f,0.5845f,0.6174f,0.6502f,0.6830f,0.7157f,0.7482f,0.7807f,0.8131f,0.8451f,0.8769f,0.9082f,0.9385f,0.9673f,0.9928f,1.0000f},
    {0.0000f,0.0299f,0.0629f,0.0948f,0.1269f,0.1594f,0.1920f,0.2249f,0.2582f,0.2917f,0.3256f,0.3597f,0.3942f,0.4289f,0.4628f,0.4966f,0.5305f,0.5644f,0.5983f,0.6321f,0.6658f,0.6994f,0.7327f,0.7660f,0.7989f,0.8316f,0.8639f,0.8956f,0.9263f,0.9553f,0.9815f,1.0000f,1.0000f},
    {0.0000f,0.0299f,0.0631f,0.0953f,0.1280f,0.1610f,0.1944f,0.2282f,0.2625f,0.2973f,0.3325f,0.3683f,0.4045f,0.4407f,0.4758f,0.5109f,0.5460f,0.5811f,0.6161f,0.6510f,0.6857f,0.7201f,0.7541f,0.7879f,0.8213f,0.8543f,0.8864f,0.9175f,0.9468f,0.9733f,0.9950f,1.0000f,1.0000f},
    {0.0000f,0.0299f,0.0633f,0.0961f,0.1293f,0.1632f,0.1976f,0.2327f,0.2684f,0.3048f,0.3419f,0.3798f,0.4183f,0.4562f,0.4928f,0.5294f,0.5660f,0.6024f,0.6387f,0.6748f,0.7104f,0.7456f,0.7803f,0.8145f,0.8480f,0.8807f,0.9121f,0.9417f,0.9684f,0.9907f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0300f,0.0637f,0.0971f,0.1313f,0.1663f,0.2020f,0.2387f,0.2763f,0.3149f,0.3546f,0.3952f,0.4365f,0.4763f,0.5149f,0.5532f,0.5914f,0.6294f,0.6670f,0.7041f,0.7406f,0.7763f,0.8113f,0.8456f,0.8788f,0.9104f,0.9401f,0.9667f,0.9888f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0300f,0.0641f,0.0984f,0.1338f,0.1703f,0.2079f,0.2468f,0.2870f,0.3286f,0.3717f,0.4161f,0.4602f,0.5024f,0.5430f,0.5833f,0.6232f,0.6627f,0.7015f,0.7394f,0.7764f,0.8123f,0.8472f,0.8808f,0.9126f,0.9420f,0.9681f,0.9896f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0302f,0.0647f,0.1003f,0.1374f,0.1760f,0.2160f,0.2579f,0.3016f,0.3472f,0.3949f,0.4436f,0.4908f,0.5355f,0.5784f,0.6207f,0.6622f,0.7029f,0.7424f,0.7806f,0.8176f,0.8530f,0.8868f,0.9185f,0.9474f,0.9726f,0.9926f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0304f,0.0656f,0.1029f,0.1423f,0.1837f,0.2271f,0.2731f,0.3215f,0.3726f,0.4262f,0.4791f,0.5294f,0.5769f,0.6220f,0.6660f,0.7086f,0.7498f,0.7893f,0.8272f,0.8631f,0.8969f,0.9281f,0.9560f,0.9795f,0.9967f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0305f,0.0679f,0.1094f,0.1509f,0.1968f,0.2459f,0.2956f,0.3510f,0.4094f,0.4680f,0.5248f,0.5781f,0.6278f,0.6742f,0.7195f,0.7624f,0.8031f,0.8417f,0.8779f,0.9113f,0.9414f,0.9675f,0.9886f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0306f,0.0702f,0.1160f,0.1623f,0.2144f,0.2709f,0.3243f,0.3885f,0.4556f,0.5199f,0.5807f,0.6369f,0.6884f,0.7355f,0.7799f,0.8217f,0.8606f,0.8964f,0.9288f,0.9570f,0.9803f,0.9958f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0308f,0.0725f,0.1225f,0.1737f,0.2320f,0.2960f,0.3641f,0.4393f,0.5133f,0.5825f,0.6460f,0.7032f,0.7544f,0.8003f,0.8426f,0.8817f,0.9168f,0.9475f,0.9733f,0.9924f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0322f,0.0751f,0.1303f,0.1918f,0.2594f,0.3348f,0.4189f,0.5044f,0.5841f,0.6565f,0.7208f,0.7771f,0.8262f,0.8692f,0.9074f,0.9408f,0.9686f,0.9900f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0331f,0.0818f,0.1482f,0.2171f,0.2977f,0.3892f,0.4865f,0.5779f,0.6602f,0.7322f,0.7943f,0.8470f,0.8915f,0.9286f,0.9600f,0.9844f,0.9996f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0340f,0.0884f,0.1661f,0.2544f,0.3540f,0.4658f,0.5729f,0.6681f,0.7496f,0.8183f,0.8748f,0.9208f,0.9568f,0.9832f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.3356f,0.5799f,0.6166f,0.6166f,0.6166f,0.6166f,0.6624f,0.7556f,0.8321f,0.8935f,0.9411f,0.9755f,0.9970f,0.9998f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.5007f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.1655f,0.1655f,0.2972f,0.4728f,0.6327f,0.7616f,0.8598f,0.9317f,0.9790f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0457f,0.1830f,0.3836f,0.5790f,0.7379f,0.8549f,0.9360f,0.9869f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0520f,0.2329f,0.4864f,0.6989f,0.8449f,0.9403f,0.9884f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0773f,0.3027f,0.6040f,0.8058f,0.9302f,0.9930f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.1454f,0.4738f,0.7615f,0.9074f,0.9908f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.0000f,0.0964f,0.5416f,0.8589f,0.9897f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.1538f,0.1538f,0.7080f,0.9596f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.8439f,0.8439f,0.8439f,0.9993f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
    {0.9228f,0.9228f,0.9228f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f,1.0000f},
};
static const float WB_BLACKS[21][33] = {
    {0.0000f,0.0000f,0.0000f,0.0000f,0.0000f,0.0000f,0.0290f,0.0572f,0.0879f,0.1222f,0.1580f,0.1935f,0.2287f,0.2636f,0.2988f,0.3355f,0.3741f,0.4151f,0.4571f,0.4990f,0.5406f,0.5818f,0.6226f,0.6631f,0.7031f,0.7424f,0.7811f,0.8192f,0.8568f,0.8937f,0.9300f,0.9655f,1.0000f},
    {0.0000f,0.0000f,0.0000f,0.0000f,0.0015f,0.0363f,0.0640f,0.0956f,0.1300f,0.1651f,0.2000f,0.2345f,0.2686f,0.3026f,0.3369f,0.3727f,0.4105f,0.4495f,0.4885f,0.5272f,0.5657f,0.6039f,0.6419f,0.6796f,0.7169f,0.7538f,0.7903f,0.8264f,0.8621f,0.8974f,0.9322f,0.9664f,1.0000f},
    {0.0000f,0.0000f,0.0000f,0.0000f,0.0346f,0.0625f,0.0934f,0.1271f,0.1616f,0.1959f,0.2298f,0.2635f,0.2969f,0.3301f,0.3638f,0.3990f,0.4357f,0.4727f,0.5094f,0.5460f,0.5824f,0.6187f,0.6547f,0.6906f,0.7262f,0.7615f,0.7965f,0.8313f,0.8657f,0.8998f,0.9336f,0.9671f,1.0000f},
    {0.0000f,0.0000f,0.0000f,0.0235f,0.0554f,0.0850f,0.1175f,0.1514f,0.1852f,0.2187f,0.2519f,0.2849f,0.3178f,0.3505f,0.3837f,0.4183f,0.4537f,0.4891f,0.5243f,0.5594f,0.5944f,0.6292f,0.6639f,0.6985f,0.7329f,0.7671f,0.8010f,0.8347f,0.8683f,0.9016f,0.9347f,0.9676f,1.0000f},
    {0.0000f,0.0000f,0.0020f,0.0438f,0.0724f,0.1035f,0.1365f,0.1699f,0.2030f,0.2359f,0.2686f,0.3011f,0.3336f,0.3659f,0.3986f,0.4327f,0.4669f,0.5011f,0.5352f,0.5692f,0.6031f,0.6369f,0.6706f,0.7043f,0.7378f,0.7711f,0.8043f,0.8373f,0.8702f,0.9029f,0.9355f,0.9679f,1.0000f},
    {0.0000f,0.0000f,0.0230f,0.0567f,0.0865f,0.1182f,0.1510f,0.1839f,0.2164f,0.2489f,0.2812f,0.3133f,0.3455f,0.3775f,0.4100f,0.4433f,0.4767f,0.5100f,0.5433f,0.5765f,0.6096f,0.6426f,0.6756f,0.7086f,0.7414f,0.7741f,0.8067f,0.8392f,0.8716f,0.9039f,0.9361f,0.9682f,1.0000f},
    {0.0000f,0.0000f,0.0368f,0.0670f,0.0976f,0.1294f,0.1619f,0.1943f,0.2265f,0.2586f,0.2906f,0.3225f,0.3544f,0.3862f,0.4184f,0.4512f,0.4839f,0.5166f,0.5492f,0.5818f,0.6144f,0.6469f,0.6793f,0.7117f,0.7441f,0.7763f,0.8085f,0.8406f,0.8727f,0.9046f,0.9365f,0.9683f,1.0000f},
    {0.0000f,0.0000f,0.0444f,0.0749f,0.1058f,0.1377f,0.1699f,0.2020f,0.2339f,0.2657f,0.2975f,0.3292f,0.3609f,0.3926f,0.4245f,0.4568f,0.4891f,0.5213f,0.5535f,0.5857f,0.6179f,0.6499f,0.6820f,0.7140f,0.7460f,0.7779f,0.8098f,0.8416f,0.8734f,0.9052f,0.9368f,0.9685f,1.0000f},
    {0.0000f,0.0086f,0.0511f,0.0817f,0.1128f,0.1445f,0.1763f,0.2080f,0.2397f,0.2713f,0.3029f,0.3344f,0.3660f,0.3975f,0.4292f,0.4611f,0.4930f,0.5249f,0.5567f,0.5886f,0.6204f,0.6522f,0.6839f,0.7157f,0.7475f,0.7791f,0.8108f,0.8424f,0.8740f,0.9056f,0.9371f,0.9686f,1.0000f},
    {0.0000f,0.0198f,0.0564f,0.0874f,0.1186f,0.1501f,0.1817f,0.2133f,0.2447f,0.2762f,0.3076f,0.3390f,0.3705f,0.4018f,0.4333f,0.4649f,0.4965f,0.5281f,0.5597f,0.5912f,0.6227f,0.6543f,0.6858f,0.7173f,0.7488f,0.7802f,0.8117f,0.8431f,0.8745f,0.9059f,0.9373f,0.9686f,1.0000f},
    {0.0000f,0.0312f,0.0625f,0.0938f,0.1250f,0.1562f,0.1875f,0.2188f,0.2500f,0.2812f,0.3125f,0.3438f,0.3750f,0.4062f,0.4375f,0.4688f,0.5000f,0.5312f,0.5625f,0.5938f,0.6250f,0.6562f,0.6875f,0.7188f,0.7500f,0.7812f,0.8125f,0.8438f,0.8750f,0.9062f,0.9375f,0.9688f,1.0000f},
    {0.0000f,0.0313f,0.0650f,0.0979f,0.1303f,0.1624f,0.1942f,0.2260f,0.2576f,0.2891f,0.3206f,0.3520f,0.3833f,0.4146f,0.4455f,0.4763f,0.5070f,0.5378f,0.5684f,0.5991f,0.6298f,0.6605f,0.6912f,0.7219f,0.7526f,0.7833f,0.8141f,0.8450f,0.8758f,0.9067f,0.9377f,0.9688f,1.0000f},
    {0.0000f,0.0326f,0.0677f,0.1022f,0.1357f,0.1686f,0.2010f,0.2332f,0.2652f,0.2969f,0.3286f,0.3601f,0.3915f,0.4227f,0.4532f,0.4835f,0.5138f,0.5440f,0.5741f,0.6042f,0.6344f,0.6645f,0.6946f,0.7248f,0.7550f,0.7853f,0.8156f,0.8461f,0.8766f,0.9072f,0.9380f,0.9689f,1.0000f},
    {0.0000f,0.0341f,0.0706f,0.1066f,0.1413f,0.1749f,0.2079f,0.2405f,0.2728f,0.3048f,0.3366f,0.3682f,0.3996f,0.4307f,0.4608f,0.4906f,0.5203f,0.5500f,0.5796f,0.6092f,0.6387f,0.6683f,0.6979f,0.7276f,0.7573f,0.7871f,0.8170f,0.8472f,0.8773f,0.9077f,0.9382f,0.9690f,1.0000f},
    {0.0000f,0.0354f,0.0736f,0.1113f,0.1472f,0.1814f,0.2149f,0.2479f,0.2805f,0.3127f,0.3446f,0.3763f,0.4077f,0.4385f,0.4681f,0.4974f,0.5267f,0.5558f,0.5849f,0.6139f,0.6429f,0.6720f,0.7011f,0.7303f,0.7595f,0.7889f,0.8184f,0.8481f,0.8780f,0.9081f,0.9384f,0.9690f,1.0000f},
    {0.0000f,0.0368f,0.0768f,0.1162f,0.1531f,0.1881f,0.2221f,0.2554f,0.2882f,0.3206f,0.3527f,0.3843f,0.4158f,0.4461f,0.4753f,0.5041f,0.5328f,0.5615f,0.5900f,0.6185f,0.6470f,0.6755f,0.7041f,0.7328f,0.7616f,0.7906f,0.8197f,0.8491f,0.8787f,0.9085f,0.9386f,0.9691f,1.0000f},
    {0.0000f,0.0381f,0.0802f,0.1214f,0.1593f,0.1949f,0.2293f,0.2630f,0.2961f,0.3286f,0.3607f,0.3924f,0.4236f,0.4536f,0.4823f,0.5106f,0.5388f,0.5669f,0.5949f,0.6229f,0.6509f,0.6789f,0.7070f,0.7352f,0.7636f,0.7922f,0.8209f,0.8500f,0.8793f,0.9089f,0.9388f,0.9691f,1.0000f},
    {0.0000f,0.0394f,0.0837f,0.1267f,0.1656f,0.2018f,0.2367f,0.2707f,0.3039f,0.3365f,0.3686f,0.4003f,0.4314f,0.4608f,0.4890f,0.5168f,0.5445f,0.5721f,0.5996f,0.6271f,0.6546f,0.6822f,0.7098f,0.7375f,0.7655f,0.7937f,0.8221f,0.8509f,0.8799f,0.9092f,0.9390f,0.9692f,1.0000f},
    {0.0000f,0.0407f,0.0875f,0.1322f,0.1720f,0.2088f,0.2441f,0.2784f,0.3118f,0.3444f,0.3765f,0.4082f,0.4389f,0.4679f,0.4955f,0.5229f,0.5501f,0.5771f,0.6042f,0.6312f,0.6582f,0.6853f,0.7124f,0.7398f,0.7673f,0.7952f,0.8233f,0.8517f,0.8804f,0.9096f,0.9391f,0.9692f,1.0000f},
    {0.0000f,0.0421f,0.0915f,0.1379f,0.1786f,0.2160f,0.2516f,0.2861f,0.3196f,0.3523f,0.3844f,0.4159f,0.4462f,0.4747f,0.5019f,0.5287f,0.5554f,0.5820f,0.6085f,0.6351f,0.6616f,0.6882f,0.7149f,0.7419f,0.7690f,0.7965f,0.8243f,0.8524f,0.8810f,0.9099f,0.9393f,0.9693f,1.0000f},
    {0.0000f,0.0436f,0.0957f,0.1438f,0.1853f,0.2232f,0.2592f,0.2938f,0.3274f,0.3601f,0.3922f,0.4235f,0.4533f,0.4813f,0.5080f,0.5343f,0.5605f,0.5866f,0.6127f,0.6387f,0.6648f,0.6910f,0.7173f,0.7439f,0.7707f,0.7978f,0.8253f,0.8532f,0.8815f,0.9102f,0.9394f,0.9693f,1.0000f},
};
static const float WB_BPS[9] = {0.00f, 0.02f, 0.05f, 0.10f, 0.20f, 0.30f, 0.45f, 0.60f, 0.80f};
static const float WB_WPS[8] = {0.10f, 0.20f, 0.30f, 0.45f, 0.60f, 0.80f, 0.90f, 1.00f};
static const float WB_AW[9][8] = {
    {1.7750f,2.3875f,2.4000f,2.1625f,1.9438f,1.6125f,1.3875f,1.0000f},
    {1.8125f,2.5250f,2.3937f,2.1688f,1.9375f,1.6062f,1.3938f,0.9875f},
    {2.7000f,2.4688f,2.2750f,2.0688f,1.8875f,1.6000f,1.3875f,0.9938f},
    {2.3250f,2.3250f,2.1875f,1.9750f,1.7937f,1.5188f,1.3250f,1.0437f},
    {2.0187f,2.0187f,2.0187f,1.8625f,1.7063f,1.4062f,1.2250f,0.9250f},
    {1.7500f,1.7500f,1.7500f,1.7500f,1.6438f,1.3562f,1.1687f,0.8625f},
    {1.4937f,1.4937f,1.4937f,1.4937f,1.4937f,1.2875f,1.1000f,0.7875f},
    {1.1687f,1.1687f,1.1687f,1.1687f,1.1687f,1.1687f,1.0375f,0.7562f},
    {0.8250f,0.8250f,0.8250f,0.8250f,0.8250f,0.8250f,0.8250f,0.7562f},
};
static const float WB_AB[9][8] = {
    {0.9938f,0.9812f,1.0000f,1.0125f,0.9563f,0.9688f,1.0437f,1.0000f},
    {1.0437f,1.0250f,1.0125f,1.0000f,1.0000f,1.0375f,1.0000f,0.9938f},
    {1.2312f,1.2063f,1.1875f,1.1625f,1.1438f,1.1438f,1.1375f,1.1250f},
    {1.2500f,1.2500f,1.2312f,1.2125f,1.2125f,1.2375f,1.2375f,1.2375f},
    {1.1750f,1.1750f,1.1750f,1.1750f,1.2063f,1.2688f,1.3125f,1.3375f},
    {1.1812f,1.1812f,1.1812f,1.1812f,1.2125f,1.2812f,1.3313f,1.4125f},
    {1.2375f,1.2375f,1.2375f,1.2375f,1.2375f,1.3062f,1.3562f,1.4375f},
    {1.3250f,1.3250f,1.3250f,1.3250f,1.3250f,1.3250f,1.3687f,1.4500f},
    {1.3938f,1.3938f,1.3938f,1.3938f,1.3938f,1.3938f,1.3938f,1.4312f},
};

static float wbCurve(const float (*rows)[33], int nRows, float from, float x, float v) {
    if (v >= 1.0f) return 1.0f;
    const float r = std::clamp((x - from) / 10.0f, 0.0f, (float)(nRows - 1));
    const int i = std::min(nRows - 2, (int)r);
    const float t = r - (float)i;
    auto at = [&](const float row[33]) {
        const float p = std::max(0.0f, v) * (float)(WB_STEPS - 1);
        const int j = std::min(WB_STEPS - 2, (int)p);
        const float s = p - (float)j;
        return row[j] + (row[j + 1] - row[j]) * s;
    };
    return at(rows[i]) * (1.0f - t) + at(rows[i + 1]) * t;
}

static float wbAdapt(const float table[9][8], float bp, float wp) {
    auto findIdx = [](const float* grid, int n, float v) -> std::pair<int, float> {
        v = std::clamp(v, grid[0], grid[n - 1]);
        int i = n - 2;
        for (int k = 0; k < n - 1; ++k) if (v <= grid[k + 1]) { i = k; break; }
        return {i, (v - grid[i]) / (grid[i + 1] - grid[i])};
    };
    const auto [i, s] = findIdx(WB_BPS, 9, bp);
    const auto [j, t] = findIdx(WB_WPS, 8, wp);
    auto row = [&](int ii) { return table[ii][j] * (1.0f - t) + table[ii][j + 1] * t; };
    return row(i) * (1.0f - s) + row(i + 1) * s;
}

static std::pair<float, float> wbLuminancePoints(const Work& w, CrEncoding enc) {
    const int f = std::max(1, (std::max(w.w, w.h) + 255) / 256);
    const int sw = (w.w + f - 1) / f, sh = (w.h + f - 1) / f;
    std::vector<std::array<double, 4>> sum((size_t)sw * sh, {0, 0, 0, 0});
    for (int y = 0; y < w.h; ++y) {
        for (int x = 0; x < w.w; ++x) {
            const float* q = &w.px[((size_t)y * w.w + x) * 4];
            auto& s = sum[(size_t)(y / f) * sw + (x / f)];
            for (int c = 0; c < 3; ++c) s[c] += (double)std::clamp(enc.decode(q[c]), 0.0f, 1.0f);
            s[3] += 1.0;
        }
    }
    std::vector<float> lums, maxs;
    lums.reserve(sum.size()); maxs.reserve(sum.size());
    for (const auto& s : sum) {
        if (s[3] > 0.0) {
            const float c[3] = {(float)(s[0] / s[3]), (float)(s[1] / s[3]), (float)(s[2] / s[3])};
            lums.push_back(crLuma(c));
            maxs.push_back(std::max({c[0], c[1], c[2]}));
        }
    }
    if (lums.empty()) return {0.0f, 1.0f};
    return {crLinearToSrgb(crQuantile(lums, 0.03f)), crLinearToSrgb(crQuantile(maxs, 0.995f))};
}

// after PhotoCraft (crates/algo/src/camera_raw/whites_blacks.rs apply)
static void crWhitesBlacksApply(Work& w, float whites, float blacks, CrEncoding enc) {
    const auto [bp, wp] = wbLuminancePoints(w, enc);
    const float wc = std::clamp(whites, -100.0f, 100.0f);
    const float bc = std::clamp(blacks, -100.0f, 100.0f);
    const float xw = std::clamp(wc > 0.0f ? wc * wbAdapt(WB_AW, bp, wp) : wc, -100.0f, 270.0f);
    const float xb = std::clamp(bc < 0.0f ? bc * std::max(1.2f, wbAdapt(WB_AB, bp, wp)) : bc, -100.0f, 100.0f);
    if (xw == 0.0f && xb == 0.0f) return;

    auto grey = [&](float v) {
        if (xw != 0.0f) v = wbCurve(WB_WHITES, 38, -100.0f, xw, v);
        if (xb != 0.0f) v = wbCurve(WB_BLACKS, 21, -100.0f, xb, v);
        return v;
    };
    const bool perChannel = (xw > 0.0f || xb < 0.0f);
    crParRows(w.h, [&](int y) {
        for (int x = 0; x < w.w; ++x) {
            float* q = w.at(x, y);
            const float lin[3] = {enc.decode(q[0]), enc.decode(q[1]), enc.decode(q[2])};
            if (perChannel) {
                for (int c = 0; c < 3; ++c) {
                    const float over = std::max(0.0f, lin[c] - 1.0f);
                    q[c] = enc.encode(crSrgbToLinear(grey(crLinearToSrgb(std::min(1.0f, lin[c])))) + over);
                }
            } else {
                const float lum = std::max(0.0f, crLuma(lin));
                if (lum <= 1e-7f) continue;
                const float lum2 = crSrgbToLinear(grey(crLinearToSrgb(std::min(1.0f, lum)))) + std::max(0.0f, lum - 1.0f);
                const float k = lum2 / lum;
                for (int c = 0; c < 3; ++c) q[c] = enc.encode(lin[c] * k);
            }
        }
    });
}

// ===========================================================================
// Calibration, Dehaze, Parametric Curve, Detail, Vignette, Grain
// ===========================================================================

// after PhotoCraft (crates/algo/src/camera_raw.rs calibrate & shadow_tint)
static std::array<float, 3> crCalibrate(std::array<float, 3> c, const float hue[3], const float sat[3]) {
    const auto hsv = crRgbToHsv({std::max(0.0f, c[0]), std::max(0.0f, c[1]), std::max(0.0f, c[2])});
    if (hsv[1] <= 1e-5f || hsv[2] <= 1e-6f) return c;
    const auto w = fxCameraRawCalibrationWeights(hsv[0]);
    float dh = 0.0f, ds = 0.0f;
    for (int i = 0; i < 3; ++i) {
        dh += w[i] * std::clamp(hue[i], -100.0f, 100.0f);
        ds += w[i] * std::clamp(sat[i], -100.0f, 100.0f);
    }
    const float nh = hsv[0] + dh / 100.0f * CR_CALIBRATION_TURN;
    const float ns = std::clamp(hsv[1] * (1.0f + ds / 100.0f), 0.0f, 1.0f);
    auto out = crHsvToRgb(nh, ns, hsv[2]);
    const float l0 = crLuma3(c), l1 = crLuma3(out);
    if (l1 > 1e-6f) { const float s = l0 / l1; for (float& v : out) v *= s; }
    return out;
}

static std::array<float, 3> crShadowTint(std::array<float, 3> c, float tint) {
    const float l = std::max(0.0f, crLuma3(c));
    const float t1 = 1.0f - std::min(1.0f, std::sqrt(l / 0.18f));
    const float t2 = 1.0f - std::min(1.0f, l);
    const float wt = t1 * t1 * 0.5f + t2 * t2 * t2 * t2 * 0.5f;
    const float k = tint * 0.12f * wt * (l + 0.02f);
    std::array<float, 3> o = {std::max(0.0f, c[0] + k), std::max(0.0f, c[1] - k), std::max(0.0f, c[2] + k)};
    const float l2 = crLuma3(o);
    if (l2 > 1e-6f) { const float s = l / l2; for (float& v : o) v *= s; }
    return o;
}

static bool crIsLinear(const std::vector<std::array<float, 2>>& c) {
    if (c.size() < 2) return true;
    for (const auto& pt : c) if (std::fabs(pt[0] - pt[1]) >= 1e-3f) return false;
    return true;
}

static float crLutEval(const std::vector<float>& lut, float v) {
    if (v < 0.0f) return v + lut.front();
    if (v > 1.0f) return lut.back() + (v - 1.0f);
    const float x = v * (float)(lut.size() - 1);
    const size_t i = std::min(lut.size() - 2, (size_t)x);
    const float t = x - (float)i;
    return lut[i] + (lut[i + 1] - lut[i]) * t;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs parametric_lut)
static std::vector<float> crParametricLut(const FxCameraRaw& p, size_t n) {
    const float s[3] = {
        std::clamp(p.curveSplits[0], 5.0f, 95.0f) / 100.0f,
        std::clamp(p.curveSplits[1], 5.0f, 95.0f) / 100.0f,
        std::clamp(p.curveSplits[2], 5.0f, 95.0f) / 100.0f
    };
    const float centres[4] = {s[0] * 0.5f, (s[0] + s[1]) * 0.5f, (s[1] + s[2]) * 0.5f, (s[2] + 1.0f) * 0.5f};
    const float amounts[4] = {p.curveShadows, p.curveDarks, p.curveLights, p.curveHighlights};
    const float widths[4] = {std::max(0.1f, s[0]), std::max(0.1f, s[1] - s[0]), std::max(0.1f, s[2] - s[1]), std::max(0.1f, 1.0f - s[2])};
    std::vector<float> lut(n);
    for (size_t i = 0; i < n; ++i) {
        const float x = (float)i / (float)(n - 1);
        float y = x;
        for (int k = 0; k < 4; ++k) {
            const float d = (x - centres[k]) / (widths[k] * 1.2f);
            const float bump = std::exp(-d * d * 2.0f) * x * (1.0f - x) * 4.0f;
            y += amounts[k] / 100.0f * 0.25f * bump;
        }
        lut[i] = std::clamp(y, 0.0f, 1.0f);
    }
    for (size_t i = 1; i < n; ++i) lut[i] = std::max(lut[i], lut[i - 1]);
    return lut;
}

static inline float crValueNoise(float x, float y, uint64_t seed) {
    const float xi = std::floor(x), yi = std::floor(y);
    const float tx = x - xi, ty = y - yi;
    const float sx = tx * tx * (3.0f - 2.0f * tx), sy = ty * ty * (3.0f - 2.0f * ty);
    const int64_t ix = (int64_t)xi, iy = (int64_t)yi;
    const float top = crHash01(ix, iy, seed) + (crHash01(ix + 1, iy, seed) - crHash01(ix, iy, seed)) * sx;
    const float bot = crHash01(ix, iy + 1, seed) + (crHash01(ix + 1, iy + 1, seed) - crHash01(ix, iy + 1, seed)) * sx;
    return top + (bot - top) * sy;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs dehaze)
static void crDehaze(Work& w, float dehazeSlider) {
    if (dehazeSlider == 0.0f || w.w <= 0 || w.h <= 0) return;
    const int W = w.w, H = w.h;
    const int factor = std::max(1, (std::max(W, H) + 767) / 768);
    const int sw = (W + factor - 1) / factor, sh = (H + factor - 1) / factor;
    const int r = std::max(2, std::max(sw, sh) / 60);
    const int guideR = r * 2;
    const int top = std::max(1, (sw * sh) / 1000);
    const float amount = dehazeSlider / 100.0f;

    std::vector<std::array<float, 3>> cells((size_t)sw * sh, {0, 0, 0});
    std::vector<float> cnt((size_t)sw * sh, 0.0f);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float* q = &w.px[((size_t)y * W + x) * 4];
            const size_t i = (size_t)(y / factor) * sw + (x / factor);
            for (int c = 0; c < 3; ++c) cells[i][c] += std::clamp(q[c], 0.0f, 1.0f);
            cnt[i] += 1.0f;
        }
    }
    for (size_t i = 0; i < cells.size(); ++i) {
        const float d = std::max(1.0f, cnt[i]);
        for (int c = 0; c < 3; ++c) cells[i][c] /= d;
    }

    auto rankFilter = [&](const std::vector<float>& v, bool isMax) {
        std::vector<float> a((size_t)sw * sh), b((size_t)sw * sh);
        for (int y = 0; y < sh; ++y) {
            for (int x = 0; x < sw; ++x) {
                const int x0 = std::max(0, x - r), x1 = std::min(sw - 1, x + r);
                float best = v[(size_t)y * sw + x0];
                for (int xx = x0 + 1; xx <= x1; ++xx) {
                    const float val = v[(size_t)y * sw + xx];
                    best = isMax ? std::max(best, val) : std::min(best, val);
                }
                a[(size_t)y * sw + x] = best;
            }
        }
        for (int y = 0; y < sh; ++y) {
            for (int x = 0; x < sw; ++x) {
                const int y0 = std::max(0, y - r), y1 = std::min(sh - 1, y + r);
                float best = a[(size_t)y0 * sw + x];
                for (int yy = y0 + 1; yy <= y1; ++yy) {
                    const float val = a[(size_t)yy * sw + x];
                    best = isMax ? std::max(best, val) : std::min(best, val);
                }
                b[(size_t)y * sw + x] = best;
            }
        }
        return b;
    };

    std::vector<float> minChan(cells.size());
    for (size_t i = 0; i < cells.size(); ++i) minChan[i] = std::min({cells[i][0], cells[i][1], cells[i][2]});
    const auto dark = rankFilter(minChan, false);

    std::vector<size_t> idx(cells.size());
    std::iota(idx.begin(), idx.end(), 0);
    std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return dark[a] > dark[b]; });
    float air[3] = {0, 0, 0};
    for (int k = 0; k < top; ++k)
        for (int c = 0; c < 3; ++c) air[c] += cells[idx[k]][c] / (float)top;
    for (int c = 0; c < 3; ++c) air[c] = std::max(0.2f, air[c]);

    std::vector<float> normMin(cells.size());
    for (size_t i = 0; i < cells.size(); ++i)
        normMin[i] = std::min({cells[i][0] / air[0], cells[i][1] / air[1], cells[i][2] / air[2]});
    const auto normDark = rankFilter(normMin, false);
    const auto opened = rankFilter(normDark, true);
    auto mean64 = [](const std::vector<float>& v) {
        double s = 0.0;
        for (float x : v) s += (double)x;
        return (float)(s / (double)std::max<size_t>(1, v.size()));
    };
    const float weight = 0.95f * mean64(normDark) / std::max(1e-6f, mean64(opened));
    std::vector<float> tRaw(cells.size()), guide(cells.size());
    for (size_t i = 0; i < cells.size(); ++i) {
        tRaw[i] = 1.0f - weight * opened[i];
        guide[i] = crLuma3(cells[i]);
    }
    const auto t = crGuided(guide, tRaw, sw, sh, guideR, 1e-3f);
    const float ks = (float)factor;
    crParRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float tv = std::clamp(crBilinear(t, sw, sh, ((float)x + 0.5f) / ks - 0.5f, ((float)y + 0.5f) / ks - 0.5f), 0.1f, 1.0f);
            float* q = w.at(x, y);
            for (int c = 0; c < 3; ++c) {
                const float i = q[c];
                const float j = (i - air[c]) / tv + air[c];
                q[c] = amount >= 0.0f ? (i + (j - i) * amount) : (i + (air[c] - i) * (-amount) * 0.5f * (1.0f - tv * 0.5f));
            }
        }
    });
}

// after PhotoCraft (crates/algo/src/camera_raw.rs detail)
static void crDetail(Work& w, const FxCameraRaw& p, float ps) {
    const int W = w.w, H = w.h;
    const size_t N = (size_t)W * H;
    const float nl = std::clamp(p.noiseLuminance, 0.0f, 100.0f);
    const float nld = std::clamp(p.noiseLuminanceDetail, 0.0f, 100.0f);
    const float nc = std::clamp(p.noiseColor, 0.0f, 100.0f);
    const float ncd = std::clamp(p.noiseColorDetail, 0.0f, 100.0f);

    std::vector<float> Y(N), Cb(N), Cr(N);
    for (size_t i = 0; i < N; ++i) {
        const float* q = &w.px[i * 4];
        const float l = crLuma(q);
        Y[i] = l; Cb[i] = q[2] - l; Cr[i] = q[0] - l;
    }
    if (nl > 0.0f) {
        const float n = nl / 100.0f;
        const int r = std::max(1, (int)std::lround((1.0f + 3.0f * n) * ps));
        const auto smooth = crGuided(Y, Y, W, H, r, (n * 0.06f) * (n * 0.06f) + 1e-6f);
        const float keep = nld / 100.0f * 0.5f;
        for (size_t i = 0; i < N; ++i) Y[i] = smooth[i] + (Y[i] - smooth[i]) * keep;
    }
    if (nc > 0.0f) {
        const float sigma = std::max(0.3f, nc / 100.0f * 6.0f * ps);
        const auto bcb = crGauss(Cb, W, H, sigma);
        const auto bcr = crGauss(Cr, W, H, sigma);
        const float keep = ncd / 100.0f * 0.3f;
        for (size_t i = 0; i < N; ++i) {
            Cb[i] = bcb[i] + (Cb[i] - bcb[i]) * keep;
            Cr[i] = bcr[i] + (Cr[i] - bcr[i]) * keep;
        }
    }
    if (p.sharpenAmount > 0.0f) {
        const float sigma = std::max(0.3f, std::clamp(p.sharpenRadius, 0.5f, 3.0f) * ps);
        const auto blur = crGauss(Y, W, H, sigma);
        std::vector<float> mask;
        if (p.sharpenMasking > 0.0f) {
            const auto s = crGauss(Y, W, H, 1.0f * std::max(0.5f, ps));
            const float thr = p.sharpenMasking / 100.0f * 0.08f;
            mask.resize(N);
            crParRows(H, [&](int y) {
                for (int x = 0; x < W; ++x) {
                    const float gx = s[(size_t)y * W + std::min(W - 1, x + 1)] - s[(size_t)y * W + std::max(0, x - 1)];
                    const float gy = s[(size_t)std::min(H - 1, y + 1) * W + x] - s[(size_t)std::max(0, y - 1) * W + x];
                    mask[(size_t)y * W + x] = crSmoothstep(thr * 0.5f, thr + 1e-4f, std::hypot(gx, gy));
                }
            });
        }
        const float amt = p.sharpenAmount / 100.0f * 1.2f;
        const float det = p.sharpenDetail / 100.0f;
        const float limit = 0.03f + det * 0.3f;
        for (size_t i = 0; i < N; ++i) {
            const float hp = std::clamp(Y[i] - blur[i], -limit, limit) * (0.5f + 0.5f * det);
            const float m = mask.empty() ? 1.0f : mask[i];
            Y[i] += amt * hp * m;
        }
    }
    for (size_t i = 0; i < N; ++i) {
        const float l = Y[i], b = Cb[i], r = Cr[i];
        const float rr = r + l, bb = b + l;
        const float g = (l - 0.2126f * rr - 0.0722f * bb) / 0.7152f;
        w.px[i * 4 + 0] = rr;
        w.px[i * 4 + 1] = g;
        w.px[i * 4 + 2] = bb;
    }
}

// after PhotoCraft (crates/algo/src/camera_raw.rs vignette)
static void crVignette(Work& w, const FxCameraRaw& p) {
    const float mid = std::clamp(p.vignetteMidpoint, 0.0f, 100.0f) / 100.0f;
    const float feather = std::clamp(p.vignetteFeather, 0.0f, 100.0f) / 100.0f;
    const float round = std::clamp(p.vignetteRoundness, -100.0f, 100.0f) / 100.0f;
    const float cx = (float)w.w * 0.5f, cy = (float)w.h * 0.5f;
    float ax = cx, ay = cy;
    if (round >= 0.0f) {
        const float r = std::min(cx, cy) + (std::max(cx, cy) - std::min(cx, cy)) * (1.0f - round);
        ax = cx >= cy ? r : cx;
        ay = cy > cx ? r : cy;
    }
    const float inner = 1.0f - mid * 0.8f;
    const float edge0 = inner - feather * 0.5f * inner;
    const float edge1 = inner + feather * 0.5f * (1.4f - inner) + 0.02f;
    const float pw = 2.0f + std::max(0.0f, -round) * 6.0f;
    const float amt = p.vignetteAmount / 100.0f;
    const float hl = std::clamp(p.vignetteHighlights, 0.0f, 100.0f) / 100.0f;

    crParRows(w.h, [&](int y) {
        for (int x = 0; x < w.w; ++x) {
            const float dx = std::fabs(((float)x + 0.5f - cx) / std::max(1e-6f, ax));
            const float dy = std::fabs(((float)y + 0.5f - cy) / std::max(1e-6f, ay));
            const float r = std::pow(std::pow(dx, pw) + std::pow(dy, pw), 1.0f / pw);
            const float m = crSmoothstep(edge0, edge1, r);
            if (m <= 0.0f) continue;
            float* q = w.at(x, y);
            const float l = std::clamp(crLuma(q), 0.0f, 1.0f);
            if (p.vignetteStyle == FX_VIG_PAINT_OVERLAY) {
                const float target = amt < 0.0f ? 0.0f : 1.0f;
                const float k = m * std::fabs(amt);
                for (int c = 0; c < 3; ++c) q[c] += (target - q[c]) * k;
            } else {
                float k = std::exp2(amt * 2.0f * m);
                if (amt < 0.0f && hl > 0.0f) {
                    const float protect = crSmoothstep(0.6f, 1.0f, l) * hl;
                    k += (1.0f - k) * protect;
                }
                if (p.vignetteStyle == FX_VIG_COLOR_PRIORITY) {
                    const float nl = l * k;
                    for (int c = 0; c < 3; ++c) q[c] += nl - l;
                } else {
                    for (int c = 0; c < 3; ++c) q[c] *= k;
                }
            }
        }
    });
}

} // namespace

// ===========================================================================
// Public API (after PhotoCraft crates/algo/src/camera_raw.rs)
// ===========================================================================

bool FxCameraRaw::isIdentity() const {
    if (temperature != 0.0f || tint != 0.0f || exposure != 0.0f || contrast != 0.0f ||
        highlights != 0.0f || shadows != 0.0f || whites != 0.0f || blacks != 0.0f ||
        texture != 0.0f || clarity != 0.0f || dehaze != 0.0f || vibrance != 0.0f || saturation != 0.0f)
        return false;
    if (curveHighlights != 0.0f || curveLights != 0.0f || curveDarks != 0.0f || curveShadows != 0.0f) return false;
    if (!crIsLinear(pointCurve) || !crIsLinear(pointCurveRed) || !crIsLinear(pointCurveGreen) || !crIsLinear(pointCurveBlue))
        return false;
    for (int i = 0; i < 8; ++i)
        if (hslHue[i] != 0.0f || hslSat[i] != 0.0f || hslLum[i] != 0.0f) return false;
    if (!gradeShadows.neutral() || !gradeMidtones.neutral() || !gradeHighlights.neutral() || !gradeGlobal.neutral()) return false;
    if (sharpenAmount != 0.0f || noiseLuminance != 0.0f || noiseColor != 0.0f) return false;
    if (grainAmount != 0.0f || vignetteAmount != 0.0f) return false;
    if (shadowTint != 0.0f) return false;
    for (int i = 0; i < 3; ++i)
        if (calibrationHue[i] != 0.0f || calibrationSat[i] != 0.0f) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs validate_curve)
bool fxCameraRawValidateCurve(const std::vector<std::array<float, 2>>& pts) {
    if (pts.size() == 1 || pts.size() > 16) return false;
    for (const auto& pt : pts)
        if (!std::isfinite(pt[0]) || !std::isfinite(pt[1]) || pt[0] < 0.0f || pt[0] > 255.0f || pt[1] < 0.0f || pt[1] > 255.0f)
            return false;
    for (size_t i = 1; i < pts.size(); ++i)
        if (pts[i][0] - pts[i - 1][0] < 1.0f) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs curve_lut — Fritsch-Carlson monotone cubic)
std::vector<float> fxCameraRawCurveLut(const std::vector<std::array<float, 2>>& pts, size_t n) {
    std::vector<std::array<float, 2>> p;
    p.reserve(pts.size());
    for (const auto& q : pts) {
        if (std::isfinite(q[0]) && std::isfinite(q[1])) p.push_back({q[0] / 255.0f, q[1] / 255.0f});
    }
    std::sort(p.begin(), p.end(), [](const auto& a, const auto& b) { return a[0] < b[0]; });
    std::vector<std::array<float, 2>> u;
    for (const auto& pt : p) {
        if (u.empty() || std::fabs(pt[0] - u.back()[0]) >= 1e-6f) u.push_back(pt);
    }
    if (u.size() < 2) {
        std::vector<float> id(n);
        for (size_t i = 0; i < n; ++i) id[i] = (float)i / (float)(n - 1);
        return id;
    }
    const size_t m = u.size();
    std::vector<float> d(m - 1), t(m, 0.0f);
    for (size_t k = 0; k + 1 < m; ++k) d[k] = (u[k + 1][1] - u[k][1]) / std::max(1e-6f, u[k + 1][0] - u[k][0]);
    t[0] = d[0]; t[m - 1] = d[m - 2];
    for (size_t k = 1; k + 1 < m; ++k) t[k] = (d[k - 1] * d[k] <= 0.0f) ? 0.0f : (d[k - 1] + d[k]) * 0.5f;
    for (size_t k = 0; k + 1 < m; ++k) {
        if (d[k] == 0.0f) { t[k] = t[k + 1] = 0.0f; continue; }
        const float a = t[k] / d[k], b = t[k + 1] / d[k];
        const float s = a * a + b * b;
        if (s > 9.0f) {
            const float tau = 3.0f / std::sqrt(s);
            t[k] = tau * a * d[k]; t[k + 1] = tau * b * d[k];
        }
    }
    std::vector<float> lut(n);
    for (size_t i = 0; i < n; ++i) {
        const float x = (float)i / (float)(n - 1);
        if (x <= u[0][0]) { lut[i] = std::clamp(u[0][1], 0.0f, 1.0f); continue; }
        if (x >= u[m - 1][0]) { lut[i] = std::clamp(u[m - 1][1], 0.0f, 1.0f); continue; }
        size_t k = m - 2;
        for (size_t j = 0; j + 1 < m; ++j) if (x <= u[j + 1][0]) { k = j; break; }
        const float hh = u[k + 1][0] - u[k][0];
        const float s = (x - u[k][0]) / hh;
        const float s2 = s * s, s3 = s2 * s;
        const float h00 = 2.0f * s3 - 3.0f * s2 + 1.0f;
        const float h10 = s3 - 2.0f * s2 + s;
        const float h01 = -2.0f * s3 + 3.0f * s2;
        const float h11 = s3 - s2;
        lut[i] = std::clamp(h00 * u[k][1] + h10 * hh * t[k] + h01 * u[k + 1][1] + h11 * hh * t[k + 1], 0.0f, 1.0f);
    }
    return lut;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs band_weights)
std::array<float, 8> fxCameraRawBandWeights(float h) {
    std::array<float, 8> w{};
    for (int k = 0; k < 8; ++k) {
        const float c = CR_HSL_BANDS[k], prev = CR_HSL_BANDS[(k + 7) % 8], next = CR_HSL_BANDS[(k + 1) % 8];
        const float diff = crRemEuclid(h - c + 540.0f, 360.0f) - 180.0f;
        const float span = diff >= 0.0f ? crRemEuclid(next - c, 360.0f) : crRemEuclid(c - prev, 360.0f);
        w[k] = std::max(0.0f, 1.0f - std::fabs(diff) / std::max(1e-3f, span));
    }
    return w;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs calibration_weights)
std::array<float, 3> fxCameraRawCalibrationWeights(float hue) {
    const float h = crRemEuclid(hue, 360.0f);
    static const float CENTRES[3] = {0.0f, 120.0f, 240.0f};
    std::array<float, 3> w{};
    float sum = 0.0f;
    for (int i = 0; i < 3; ++i) {
        const float ad = std::fabs(h - CENTRES[i]);
        const float d = std::min(ad, 360.0f - ad);
        w[i] = std::max(0.0f, 1.0f - d / 120.0f);
        sum += w[i];
    }
    if (sum > 1e-6f) { for (float& v : w) v /= sum; return w; }
    return {1.0f, 0.0f, 0.0f};
}

// after PhotoCraft (crates/algo/src/camera_raw.rs auto_tone)
void fxCameraRawAutoTone(const Work& w, FxCameraRaw& p) {
    const size_t n = (size_t)w.w * w.h;
    if (n == 0) return;
    std::vector<float> lum(n);
    for (size_t i = 0; i < n; ++i) lum[i] = std::clamp(crLuma(&w.px[i * 4]), 0.0f, 1.0f);
    std::sort(lum.begin(), lum.end(), crTotalLt);
    auto at = [&](float f) { return lum[crQuantileRank(n, f)]; };
    const float black = at(0.001f), shadow = at(0.1f), median = at(0.5f), light = at(0.9f), white = at(0.999f);
    const float medLin = std::max(1e-4f, crSrgbToLinear(median));
    p.exposure = std::round(std::clamp(0.6f * std::log2(0.18f / medLin), -2.0f, 2.0f) * 100.0f) / 100.0f;
    p.blacks = std::round(std::clamp((0.04f - black) * 400.0f, -40.0f, 40.0f));
    p.whites = std::round(std::clamp((0.96f - white) * 300.0f, -40.0f, 40.0f));
    p.shadows = std::round(std::clamp((0.25f - shadow) * 200.0f, 0.0f, 50.0f));
    p.highlights = std::round(std::clamp((light - 0.85f) * -300.0f, -50.0f, 0.0f));
    p.contrast = std::round(std::clamp((0.6f - std::max(0.0f, light - shadow)) * 60.0f, 0.0f, 25.0f));
}

// after PhotoCraft (crates/algo/src/camera_raw.rs develop)
void fxCameraRawDevelop(Work& w, const FxCameraRaw& p, bool keepFloat) {
    if (w.w <= 0 || w.h <= 0 || p.isIdentity()) return;
    const int W = w.w, H = w.h;
    const size_t N = (size_t)W * H;
    const float ps = std::clamp(p.pixelScale, 0.01f, 1.0f);

    // 1. White balance + exposure in linear light
    if (p.temperature != 0.0f || p.tint != 0.0f || p.exposure != 0.0f) {
        const float t = p.temperature / 100.0f, tn = p.tint / 100.0f;
        float g[3] = {1.0f + 0.35f * t, 1.0f - 0.25f * tn, 1.0f - 0.35f * t};
        const float norm = crLuma(g);
        const float expGain = std::exp2(p.exposure);
        for (int c = 0; c < 3; ++c) g[c] = g[c] / norm * expGain;
        crParRows(H, [&](int y) {
            for (int x = 0; x < W; ++x) {
                float* q = w.at(x, y);
                for (int c = 0; c < 3; ++c) q[c] = crLinearToSrgb(std::max(0.0f, crSrgbToLinear(q[c]) * g[c]));
            }
        });
    }

    // 1b. Calibration
    const bool calPrim = p.calibrationHue[0] != 0.0f || p.calibrationHue[1] != 0.0f || p.calibrationHue[2] != 0.0f ||
                         p.calibrationSat[0] != 0.0f || p.calibrationSat[1] != 0.0f || p.calibrationSat[2] != 0.0f;
    if (calPrim || p.shadowTint != 0.0f) {
        const float shTint = std::clamp(p.shadowTint, -100.0f, 100.0f) / 100.0f;
        crParRows(H, [&](int y) {
            for (int x = 0; x < W; ++x) {
                float* q = w.at(x, y);
                std::array<float, 3> c = {crSrgbToLinear(q[0]), crSrgbToLinear(q[1]), crSrgbToLinear(q[2])};
                if (calPrim) c = crCalibrate(c, p.calibrationHue, p.calibrationSat);
                if (shTint != 0.0f) c = crShadowTint(c, shTint);
                for (int k = 0; k < 3; ++k) q[k] = crLinearToSrgb(std::max(0.0f, c[k]));
            }
        });
    }

    // 2. Dehaze
    if (p.dehaze != 0.0f) crDehaze(w, p.dehaze);

    // 3. Tone: Shadows/Highlights local Laplacian, then Contrast/Clarity/Texture
    const CrEncoding enc = CrEncoding::of(p.encodingGamma);
    if (p.highlights != 0.0f || p.shadows != 0.0f) crLocalToneApply(w, p.shadows, p.highlights, enc);

    if (p.contrast != 0.0f || p.clarity != 0.0f || p.texture != 0.0f) {
        std::vector<float> l(N), lc(N);
        for (size_t i = 0; i < N; ++i) {
            l[i] = std::max(0.0f, crLuma(&w.px[i * 4]));
            lc[i] = std::min(1.0f, l[i]);
        }
        std::vector<float> clar, tex;
        float clarAmt = 0.0f, texAmt = 0.0f;
        if (p.clarity != 0.0f) {
            const int r = std::max(3, (int)((float)std::max(W, H) * 0.02f));
            clar = crGuidedFast(lc, lc, W, H, r, 0.005f);
            clarAmt = p.clarity / 100.0f * 0.8f;
        }
        if (p.texture != 0.0f) {
            const float sigma = std::max(1.5f * ps, (float)std::max(W, H) * 0.002f);
            const auto radii = crGaussRadii(sigma);
            if (!radii.empty()) {
                tex = crBoxMeans(lc, W, H, radii);
                texAmt = p.texture / 100.0f * 0.9f;
            }
        }
        const float kCon = p.contrast / 100.0f * 0.6f;
        crParRows(H, [&](int y) {
            for (int x = 0; x < W; ++x) {
                const size_t i = (size_t)y * W + x;
                const float l0 = l[i];
                float lv = lc[i];
                if (!clar.empty()) {
                    const float t = 2.0f * std::clamp(lv, 0.0f, 1.0f) - 1.0f;
                    const float mw = 1.0f - t * t;
                    lv += clarAmt * (lc[i] - clar[i]) * mw;
                }
                if (!tex.empty()) {
                    lv += texAmt * std::clamp(lc[i] - tex[i], -0.1f, 0.1f);
                }
                if (kCon != 0.0f) {
                    const float xx = std::clamp(lv, 0.0f, 1.0f);
                    lv += -kCon * std::sin(CR_TAU * xx) / CR_TAU;
                }
                lv = std::max(0.0f, lv) + (l0 - lc[i]);
                float* q = w.at(x, y);
                if (l0 > 1e-5f) {
                    const float ratio = lv / l0;
                    for (int c = 0; c < 3; ++c) q[c] *= ratio;
                } else {
                    for (int c = 0; c < 3; ++c) q[c] += (lv - l0);
                }
            }
        });
    }

    // 3b. Whites & Blacks
    if (p.whites != 0.0f || p.blacks != 0.0f) crWhitesBlacksApply(w, p.whites, p.blacks, enc);

    // 4-7. Per-pixel color stages: Presence, Tone Curve, HSL Color Mixer, Color Grading
    const bool hasPar = p.curveHighlights != 0.0f || p.curveLights != 0.0f || p.curveDarks != 0.0f || p.curveShadows != 0.0f;
    const bool hasMaster = !crIsLinear(p.pointCurve), hasR = !crIsLinear(p.pointCurveRed),
               hasG = !crIsLinear(p.pointCurveGreen), hasB = !crIsLinear(p.pointCurveBlue);
    bool hasHsl = false;
    for (int i = 0; i < 8; ++i)
        if (p.hslHue[i] != 0.0f || p.hslSat[i] != 0.0f || p.hslLum[i] != 0.0f) { hasHsl = true; break; }
    const bool hasGrade = !p.gradeShadows.neutral() || !p.gradeMidtones.neutral() || !p.gradeHighlights.neutral() || !p.gradeGlobal.neutral();
    const bool needColor = p.vibrance != 0.0f || p.saturation != 0.0f || hasPar || hasMaster || hasR || hasG || hasB || hasHsl || hasGrade;

    if (needColor) {
        const auto parLut = hasPar ? crParametricLut(p, 1024) : std::vector<float>{};
        const auto mLut = hasMaster ? fxCameraRawCurveLut(p.pointCurve, 1024) : std::vector<float>{};
        const auto rLut = hasR ? fxCameraRawCurveLut(p.pointCurveRed, 1024) : std::vector<float>{};
        const auto gLut = hasG ? fxCameraRawCurveLut(p.pointCurveGreen, 1024) : std::vector<float>{};
        const auto bLut = hasB ? fxCameraRawCurveLut(p.pointCurveBlue, 1024) : std::vector<float>{};
        const std::vector<float>* chanLuts[3] = {&rLut, &gLut, &bLut};

        std::array<std::array<float, 3>, 4> gTints{};
        const FxCameraRawWheel wheels[4] = {p.gradeShadows, p.gradeMidtones, p.gradeHighlights, p.gradeGlobal};
        const float gLums[4] = {p.gradeShadows.lum, p.gradeMidtones.lum, p.gradeHighlights.lum, p.gradeGlobal.lum};
        for (int k = 0; k < 4; ++k) {
            const auto rgb = crHsvToRgb(wheels[k].hue, 1.0f, 1.0f);
            const float l = crLuma3(rgb);
            const float s = wheels[k].sat / 100.0f * 0.3f;
            gTints[k] = {(rgb[0] - l) * s, (rgb[1] - l) * s, (rgb[2] - l) * s};
        }
        const float gBlend = 0.15f + std::clamp(p.gradeBlending, 0.0f, 100.0f) / 100.0f * 0.35f;
        const float gBal = std::clamp(p.gradeBalance, -100.0f, 100.0f) / 100.0f * 0.25f;

        crParRows(H, [&](int y) {
            for (int x = 0; x < W; ++x) {
                float* q = w.at(x, y);
                std::array<float, 3> c = {q[0], q[1], q[2]};
                if (p.vibrance != 0.0f || p.saturation != 0.0f) {
                    const float l = crLuma3(c);
                    const float mx = std::max({c[0], c[1], c[2]}), mn = std::min({c[0], c[1], c[2]});
                    const float sat = mx > 1e-6f ? (mx - mn) / mx : 0.0f;
                    const float hue = crRgbToHsv(c)[0];
                    const float skin = std::clamp(1.0f - std::fabs(hue - 25.0f) / 25.0f, 0.0f, 1.0f) * 0.5f;
                    const float k = std::max(0.0f, 1.0f + p.saturation / 100.0f + p.vibrance / 100.0f * (1.0f - sat) * (1.0f - skin));
                    for (int ch = 0; ch < 3; ++ch) c[ch] = l + (c[ch] - l) * k;
                }
                if (!parLut.empty()) for (int ch = 0; ch < 3; ++ch) c[ch] = crLutEval(parLut, c[ch]);
                if (!mLut.empty()) for (int ch = 0; ch < 3; ++ch) c[ch] = crLutEval(mLut, c[ch]);
                for (int ch = 0; ch < 3; ++ch) if (!chanLuts[ch]->empty()) c[ch] = crLutEval(*chanLuts[ch], c[ch]);
                if (hasHsl) {
                    const auto hsv = crRgbToHsv({std::max(0.0f, c[0]), std::max(0.0f, c[1]), std::max(0.0f, c[2])});
                    if (hsv[1] > 1e-4f) {
                        const auto wts = fxCameraRawBandWeights(hsv[0]);
                        float dh = 0.0f, ds = 0.0f, dl = 0.0f;
                        for (int k = 0; k < 8; ++k) { dh += wts[k] * p.hslHue[k]; ds += wts[k] * p.hslSat[k]; dl += wts[k] * p.hslLum[k]; }
                        const float nh = hsv[0] + dh / 100.0f * 30.0f;
                        const float ns = std::clamp(hsv[1] * (1.0f + ds / 100.0f), 0.0f, 1.0f);
                        auto out = crHsvToRgb(nh, ns, hsv[2]);
                        const float l0 = crLuma3(c), l1 = crLuma3(out);
                        if (l1 > 1e-6f) { const float s = l0 / l1; for (float& v : out) v *= s; }
                        const float lk = std::exp2(dl / 100.0f * hsv[1]);
                        for (int ch = 0; ch < 3; ++ch) c[ch] = out[ch] * lk;
                    }
                }
                if (hasGrade) {
                    const float l = std::clamp(crLuma3(c), 0.0f, 1.0f);
                    const float sh = 1.0f - crSmoothstep(0.0f, 0.5f + gBal + gBlend, l);
                    const float hi = crSmoothstep(0.5f + gBal - gBlend, 1.0f, l);
                    const float mid = std::max(0.0f, 1.0f - sh - hi);
                    const float masks[4] = {sh, mid, hi, 1.0f};
                    for (int k = 0; k < 4; ++k) {
                        for (int ch = 0; ch < 3; ++ch) c[ch] += masks[k] * gTints[k][ch];
                        if (gLums[k] != 0.0f) {
                            const float f = std::exp2(masks[k] * gLums[k] / 100.0f * 0.6f);
                            for (int ch = 0; ch < 3; ++ch) c[ch] *= f;
                        }
                    }
                }
                q[0] = c[0]; q[1] = c[1]; q[2] = c[2];
            }
        });
    }

    // 8. Detail
    if (p.noiseLuminance > 0.0f || p.noiseColor > 0.0f || p.sharpenAmount > 0.0f) crDetail(w, p, ps);

    // 9. Effects: Post-crop Vignette & Grain
    if (p.vignetteAmount != 0.0f) crVignette(w, p);
    if (p.grainAmount > 0.0f) {
        const float cell = 1.0f + p.grainSize / 25.0f;
        const float rough = p.grainRoughness / 100.0f;
        const float amt = p.grainAmount / 100.0f * 0.12f;
        const float pscale = 1.0f / ps;
        const uint64_t seed = p.seed;
        crParRows(H, [&](int y) {
            for (int x = 0; x < W; ++x) {
                const float fx = (float)x * pscale / cell, fy = (float)y * pscale / cell;
                const float n = crValueNoise(fx, fy, seed) * (1.0f - rough) + crValueNoise(fx * 2.3f, fy * 2.3f, seed + 7) * rough;
                float* q = w.at(x, y);
                const float l = std::clamp(crLuma(q), 0.0f, 1.0f);
                const float g = (n - 0.5f) * 2.0f * amt * (0.4f + 2.4f * l * (1.0f - l));
                for (int c = 0; c < 3; ++c) q[c] += g;
            }
        });
    }

    if (!keepFloat) {
        for (size_t i = 0; i < N; ++i) {
            for (int c = 0; c < 3; ++c) w.px[i * 4 + c] = std::clamp(w.px[i * 4 + c], 0.0f, 1.0f);
        }
    }
}

// ===========================================================================
// Packing into FilterRecord & Tabbed ImGui Dialog UI
// ===========================================================================

// Fixed layout in extraF: 82 floats for all scalar/array params, followed by 4 point-curve tables
// whose counts are in extraI[0..3], vignetteStyle in extraI[4], seed in extraI[5], uiTab in extraI[6], curveChan in extraI[7].
static const size_t CR_PACK_SCALARS = 82;

void packCameraRaw(FilterRecord& r, const FxCameraRaw& p) {
    r.extraF.clear();
    r.extraF.reserve(CR_PACK_SCALARS + (p.pointCurve.size() + p.pointCurveRed.size() + p.pointCurveGreen.size() + p.pointCurveBlue.size()) * 2);
    auto push = [&](float v) { r.extraF.push_back(v); };
    // Basic (13)
    push(p.temperature); push(p.tint); push(p.exposure); push(p.contrast);
    push(p.highlights); push(p.shadows); push(p.whites); push(p.blacks);
    push(p.texture); push(p.clarity); push(p.dehaze); push(p.vibrance); push(p.saturation);
    // Curve parametric (7)
    push(p.curveHighlights); push(p.curveLights); push(p.curveDarks); push(p.curveShadows);
    push(p.curveSplits[0]); push(p.curveSplits[1]); push(p.curveSplits[2]);
    // HSL (24)
    for (int i = 0; i < 8; ++i) push(p.hslHue[i]);
    for (int i = 0; i < 8; ++i) push(p.hslSat[i]);
    for (int i = 0; i < 8; ++i) push(p.hslLum[i]);
    // Grading (14)
    push(p.gradeShadows.hue); push(p.gradeShadows.sat); push(p.gradeShadows.lum);
    push(p.gradeMidtones.hue); push(p.gradeMidtones.sat); push(p.gradeMidtones.lum);
    push(p.gradeHighlights.hue); push(p.gradeHighlights.sat); push(p.gradeHighlights.lum);
    push(p.gradeGlobal.hue); push(p.gradeGlobal.sat); push(p.gradeGlobal.lum);
    push(p.gradeBlending); push(p.gradeBalance);
    // Detail (8)
    push(p.sharpenAmount); push(p.sharpenRadius); push(p.sharpenDetail); push(p.sharpenMasking);
    push(p.noiseLuminance); push(p.noiseLuminanceDetail); push(p.noiseColor); push(p.noiseColorDetail);
    // Effects (8)
    push(p.grainAmount); push(p.grainSize); push(p.grainRoughness);
    push(p.vignetteAmount); push(p.vignetteMidpoint); push(p.vignetteRoundness); push(p.vignetteFeather); push(p.vignetteHighlights);
    // Calibration (7) + meta (1) = 82
    push(p.shadowTint);
    for (int i = 0; i < 3; ++i) push(p.calibrationHue[i]);
    for (int i = 0; i < 3; ++i) push(p.calibrationSat[i]);
    push(p.encodingGamma);

    auto pushCurve = [&](const std::vector<std::array<float, 2>>& c) {
        for (const auto& pt : c) { r.extraF.push_back(pt[0]); r.extraF.push_back(pt[1]); }
    };
    pushCurve(p.pointCurve); pushCurve(p.pointCurveRed); pushCurve(p.pointCurveGreen); pushCurve(p.pointCurveBlue);

    const int prevTab = r.extraI.size() > 6 ? r.extraI[6] : 0;
    const int prevCh = r.extraI.size() > 7 ? r.extraI[7] : 0;
    r.extraI = {
        (int)p.pointCurve.size(), (int)p.pointCurveRed.size(), (int)p.pointCurveGreen.size(), (int)p.pointCurveBlue.size(),
        p.vignetteStyle, (int)p.seed, prevTab, prevCh
    };
}

FxCameraRaw unpackCameraRaw(const FilterRecord& r) {
    FxCameraRaw p;
    if (r.extraF.size() < CR_PACK_SCALARS || r.extraI.size() < 6) return p;
    size_t idx = 0;
    auto pop = [&]() { return r.extraF[idx++]; };
    p.temperature = pop(); p.tint = pop(); p.exposure = pop(); p.contrast = pop();
    p.highlights = pop(); p.shadows = pop(); p.whites = pop(); p.blacks = pop();
    p.texture = pop(); p.clarity = pop(); p.dehaze = pop(); p.vibrance = pop(); p.saturation = pop();
    p.curveHighlights = pop(); p.curveLights = pop(); p.curveDarks = pop(); p.curveShadows = pop();
    p.curveSplits[0] = pop(); p.curveSplits[1] = pop(); p.curveSplits[2] = pop();
    for (int i = 0; i < 8; ++i) p.hslHue[i] = pop();
    for (int i = 0; i < 8; ++i) p.hslSat[i] = pop();
    for (int i = 0; i < 8; ++i) p.hslLum[i] = pop();
    p.gradeShadows.hue = pop(); p.gradeShadows.sat = pop(); p.gradeShadows.lum = pop();
    p.gradeMidtones.hue = pop(); p.gradeMidtones.sat = pop(); p.gradeMidtones.lum = pop();
    p.gradeHighlights.hue = pop(); p.gradeHighlights.sat = pop(); p.gradeHighlights.lum = pop();
    p.gradeGlobal.hue = pop(); p.gradeGlobal.sat = pop(); p.gradeGlobal.lum = pop();
    p.gradeBlending = pop(); p.gradeBalance = pop();
    p.sharpenAmount = pop(); p.sharpenRadius = pop(); p.sharpenDetail = pop(); p.sharpenMasking = pop();
    p.noiseLuminance = pop(); p.noiseLuminanceDetail = pop(); p.noiseColor = pop(); p.noiseColorDetail = pop();
    p.grainAmount = pop(); p.grainSize = pop(); p.grainRoughness = pop();
    p.vignetteAmount = pop(); p.vignetteMidpoint = pop(); p.vignetteRoundness = pop(); p.vignetteFeather = pop(); p.vignetteHighlights = pop();
    p.shadowTint = pop();
    for (int i = 0; i < 3; ++i) p.calibrationHue[i] = pop();
    for (int i = 0; i < 3; ++i) p.calibrationSat[i] = pop();
    p.encodingGamma = pop();

    auto popCurve = [&](int count) {
        std::vector<std::array<float, 2>> c;
        for (int i = 0; i < count && idx + 1 < r.extraF.size(); ++i) {
            const float x = r.extraF[idx++], y = r.extraF[idx++];
            c.push_back({x, y});
        }
        return c;
    };
    p.pointCurve = popCurve(r.extraI[0]);
    p.pointCurveRed = popCurve(r.extraI[1]);
    p.pointCurveGreen = popCurve(r.extraI[2]);
    p.pointCurveBlue = popCurve(r.extraI[3]);
    p.vignetteStyle = r.extraI[4];
    p.seed = (uint32_t)r.extraI[5];
    return p;
}

bool drawCameraRawUI(FilterRecord& r, const Doc& doc) {
    FxCameraRaw p = unpackCameraRaw(r);
    bool ch = false;
    auto sl = [&](const char* label, float* v, float mn, float mx, const char* fmt = "%.0f") {
        ImGui::SliderFloat(label, v, mn, mx, fmt);
        if (ImGui::IsItemDeactivatedAfterEdit()) ch = true;
    };

    if (ImGui::Button("Auto Tone")) {
        if (!doc.layers.empty() && doc.active >= 0 && doc.active < (int)doc.layers.size()) {
            const Image& img = doc.layers[doc.active].img;
            Work tmp;
            tmp.w = img.w; tmp.h = img.h;
            tmp.px.resize(img.px.size());
            for (size_t i = 0; i < img.px.size(); ++i) tmp.px[i] = img.px[i] / 255.0f;
            fxCameraRawAutoTone(tmp, p);
            ch = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset All")) { p = FxCameraRaw{}; ch = true; }

    if (ImGui::BeginTabBar("##crTabs")) {
        if (ImGui::BeginTabItem("Basic")) {
            ImGui::SeparatorText("White Balance & Light");
            sl("Temperature", &p.temperature, -100.0f, 100.0f);
            sl("Tint", &p.tint, -100.0f, 100.0f);
            sl("Exposure", &p.exposure, -5.0f, 5.0f, "%.2f");
            sl("Contrast", &p.contrast, -100.0f, 100.0f);
            sl("Highlights", &p.highlights, -100.0f, 100.0f);
            sl("Shadows", &p.shadows, -100.0f, 100.0f);
            sl("Whites", &p.whites, -100.0f, 100.0f);
            sl("Blacks", &p.blacks, -100.0f, 100.0f);
            ImGui::SeparatorText("Presence");
            sl("Texture", &p.texture, -100.0f, 100.0f);
            sl("Clarity", &p.clarity, -100.0f, 100.0f);
            sl("Dehaze", &p.dehaze, -100.0f, 100.0f);
            sl("Vibrance", &p.vibrance, -100.0f, 100.0f);
            sl("Saturation", &p.saturation, -100.0f, 100.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Curve")) {
            ImGui::SeparatorText("Parametric Curve");
            sl("Highlights", &p.curveHighlights, -100.0f, 100.0f);
            sl("Lights", &p.curveLights, -100.0f, 100.0f);
            sl("Darks", &p.curveDarks, -100.0f, 100.0f);
            sl("Shadows", &p.curveShadows, -100.0f, 100.0f);
            sl("Shadow Split", &p.curveSplits[0], 5.0f, 45.0f, "%.0f%%");
            sl("Mid Split", &p.curveSplits[1], 30.0f, 70.0f, "%.0f%%");
            sl("Highlight Split", &p.curveSplits[2], 55.0f, 95.0f, "%.0f%%");
            ImGui::SeparatorText("Point Curve");
            int chSel = r.extraI.size() > 7 ? std::clamp(r.extraI[7], 0, 3) : 0;
            const char* chNames[] = {"Master", "Red", "Green", "Blue"};
            if (ImGui::Combo("Channel", &chSel, chNames, 4)) {
                if (r.extraI.size() <= 7) r.extraI.resize(8, 0);
                r.extraI[7] = chSel;
            }
            auto* cur = chSel == 0 ? &p.pointCurve : (chSel == 1 ? &p.pointCurveRed : (chSel == 2 ? &p.pointCurveGreen : &p.pointCurveBlue));
            if (cur->size() < 2) *cur = {{0.0f, 0.0f}, {255.0f, 255.0f}};
            const auto lut = fxCameraRawCurveLut(*cur, 128);
            const ImVec2 cp0 = ImGui::GetCursorScreenPos();
            const float box = 160.0f;
            ImGui::InvisibleButton("##crCurveBox", ImVec2(box, box));
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(cp0, ImVec2(cp0.x + box, cp0.y + box), IM_COL32(28, 28, 32, 255));
            dl->AddRect(cp0, ImVec2(cp0.x + box, cp0.y + box), IM_COL32(90, 90, 100, 255));
            dl->AddLine(ImVec2(cp0.x, cp0.y + box), ImVec2(cp0.x + box, cp0.y), IM_COL32(70, 70, 75, 160));
            const ImU32 cCol = chSel == 1 ? IM_COL32(230, 80, 80, 255) : (chSel == 2 ? IM_COL32(80, 220, 90, 255) : (chSel == 3 ? IM_COL32(80, 150, 255, 255) : IM_COL32(235, 235, 240, 255)));
            for (size_t i = 0; i + 1 < lut.size(); ++i) {
                const float x0 = cp0.x + (float)i / 127.0f * box, y0 = cp0.y + (1.0f - lut[i]) * box;
                const float x1 = cp0.x + (float)(i + 1) / 127.0f * box, y1 = cp0.y + (1.0f - lut[i + 1]) * box;
                dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), cCol, 1.8f);
            }
            for (const auto& pt : *cur) {
                dl->AddCircleFilled(ImVec2(cp0.x + pt[0] / 255.0f * box, cp0.y + (1.0f - pt[1] / 255.0f) * box), 3.5f, cCol);
            }
            if (ImGui::IsItemActive()) {
                const ImVec2 m = ImGui::GetIO().MousePos;
                const float nx = std::clamp((m.x - cp0.x) / box * 255.0f, 0.0f, 255.0f);
                const float ny = std::clamp((1.0f - (m.y - cp0.y) / box) * 255.0f, 0.0f, 255.0f);
                int best = -1; float bd = 14.0f;
                for (size_t i = 0; i < cur->size(); ++i) {
                    const float d = std::hypot((*cur)[i][0] - nx, (*cur)[i][1] - ny);
                    if (d < bd) { bd = d; best = (int)i; }
                }
                if (best >= 0) {
                    if (best > 0 && best + 1 < (int)cur->size())
                        (*cur)[best][0] = std::clamp(nx, (*cur)[best - 1][0] + 2.0f, (*cur)[best + 1][0] - 2.0f);
                    (*cur)[best][1] = ny;
                } else if (ImGui::IsItemActivated() && cur->size() < 16) {
                    cur->push_back({nx, ny});
                    std::sort(cur->begin(), cur->end(), [](const auto& a, const auto& b) { return a[0] < b[0]; });
                }
            }
            if (ImGui::IsItemDeactivated()) ch = true;
            if (ImGui::Button("Reset Channel Curve")) { cur->clear(); ch = true; }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Color Mixer")) {
            static const char* BANDS[8] = {"Reds", "Oranges", "Yellows", "Greens", "Aquas", "Blues", "Purples", "Magentas"};
            static int hslMode = 0;
            ImGui::RadioButton("Hue", &hslMode, 0); ImGui::SameLine();
            ImGui::RadioButton("Saturation", &hslMode, 1); ImGui::SameLine();
            ImGui::RadioButton("Luminance", &hslMode, 2);
            float* arr = hslMode == 0 ? p.hslHue : (hslMode == 1 ? p.hslSat : p.hslLum);
            for (int i = 0; i < 8; ++i) sl(BANDS[i], &arr[i], -100.0f, 100.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Grading")) {
            auto drawWheel = [&](const char* title, FxCameraRawWheel& wh) {
                ImGui::PushID(title);
                ImGui::SeparatorText(title);
                sl("Hue", &wh.hue, 0.0f, 360.0f, "%.0f deg");
                sl("Saturation", &wh.sat, 0.0f, 100.0f);
                sl("Luminance", &wh.lum, -100.0f, 100.0f);
                ImGui::PopID();
            };
            drawWheel("Shadows", p.gradeShadows);
            drawWheel("Midtones", p.gradeMidtones);
            drawWheel("Highlights", p.gradeHighlights);
            drawWheel("Global", p.gradeGlobal);
            sl("Blending", &p.gradeBlending, 0.0f, 100.0f);
            sl("Balance", &p.gradeBalance, -100.0f, 100.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Detail")) {
            ImGui::SeparatorText("Sharpening");
            sl("Amount", &p.sharpenAmount, 0.0f, 150.0f);
            sl("Radius", &p.sharpenRadius, 0.5f, 3.0f, "%.1f");
            sl("Detail", &p.sharpenDetail, 0.0f, 100.0f);
            sl("Masking", &p.sharpenMasking, 0.0f, 100.0f);
            ImGui::SeparatorText("Noise Reduction");
            sl("Luminance", &p.noiseLuminance, 0.0f, 100.0f);
            sl("Luminance Detail", &p.noiseLuminanceDetail, 0.0f, 100.0f);
            sl("Color", &p.noiseColor, 0.0f, 100.0f);
            sl("Color Detail", &p.noiseColorDetail, 0.0f, 100.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Effects")) {
            ImGui::SeparatorText("Grain");
            sl("Amount##gr", &p.grainAmount, 0.0f, 100.0f);
            sl("Size", &p.grainSize, 0.0f, 100.0f);
            sl("Roughness", &p.grainRoughness, 0.0f, 100.0f);
            if (p.grainAmount > 0.0f && ImGui::Button("Randomize Grain")) {
                p.seed = (uint32_t)(SDL_GetTicks() * 2654435761u >> 8);
                ch = true;
            }
            ImGui::SeparatorText("Post-Crop Vignette");
            const char* vStyles[] = {"Highlight Priority", "Color Priority", "Paint Overlay"};
            ch |= ImGui::Combo("Style", &p.vignetteStyle, vStyles, 3);
            sl("Amount##vg", &p.vignetteAmount, -100.0f, 100.0f);
            sl("Midpoint", &p.vignetteMidpoint, 0.0f, 100.0f);
            sl("Roundness", &p.vignetteRoundness, -100.0f, 100.0f);
            sl("Feather", &p.vignetteFeather, 0.0f, 100.0f);
            sl("Highlights##vg", &p.vignetteHighlights, 0.0f, 100.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Calibration")) {
            sl("Shadows Tint", &p.shadowTint, -100.0f, 100.0f);
            ImGui::SeparatorText("Red Primary");
            sl("Hue##r", &p.calibrationHue[0], -100.0f, 100.0f);
            sl("Saturation##r", &p.calibrationSat[0], -100.0f, 100.0f);
            ImGui::SeparatorText("Green Primary");
            sl("Hue##g", &p.calibrationHue[1], -100.0f, 100.0f);
            sl("Saturation##g", &p.calibrationSat[1], -100.0f, 100.0f);
            ImGui::SeparatorText("Blue Primary");
            sl("Hue##b", &p.calibrationHue[2], -100.0f, 100.0f);
            sl("Saturation##b", &p.calibrationSat[2], -100.0f, 100.0f);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    packCameraRaw(r, p);
    return ch;
}
