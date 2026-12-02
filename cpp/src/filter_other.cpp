// Chimera - Other filters ported from PhotoCraft:
//   - Custom 5x5 convolution (crates/algo/src/other2.rs custom)
//   - HSB/HSL channel reinterpretation (crates/algo/src/other2.rs hsb_hsl)
//   - Maximum & Minimum with van Herk / Gil-Werman O(1) running extreme + disc roundness (crates/algo/src/other.rs)
//   - Offset with 64-bit wrap/repeat/transparent edge policies (crates/algo/src/other.rs offset)
#include "filters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

template <class F> static void otParallelRows(int h, const F& fn) {
    if (h <= 0) return;
    const int n = h < 16 ? 1 : (int)std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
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

// ===========================================================================
// Custom 5x5 Convolution (crates/algo/src/other2.rs custom)
// ===========================================================================

// after PhotoCraft (crates/algo/src/other2.rs custom)
void fxCustom(Work& w, const float* kernel, int kernelLen, float scale, float offset) {
    if (w.w <= 0 || w.h <= 0 || !kernel || kernelLen <= 0) return;
    struct Tap { int dx, dy; float wt; };
    std::vector<Tap> taps;
    const int limit = std::min(25, kernelLen);
    for (int i = 0; i < limit; ++i) {
        if (kernel[i] != 0.0f && std::isfinite(kernel[i])) {
            taps.push_back({(i % 5) - 2, (i / 5) - 2, kernel[i]});
        }
    }
    if (taps.empty()) return;
    const float s = (scale == 0.0f || !std::isfinite(scale)) ? 1.0f : scale;
    const float off = (std::isfinite(offset) ? offset : 0.0f) / 255.0f;

    const Work src = w;
    const int W = w.w, H = w.h;
    otParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float* dst = w.at(x, y);
            for (int c = 0; c < 3; ++c) {
                float sum = 0.0f;
                for (const Tap& t : taps) {
                    const int sx = std::clamp(x + t.dx, 0, W - 1);
                    const int sy = std::clamp(y + t.dy, 0, H - 1);
                    sum += src.px[((size_t)sy * W + sx) * 4 + c] * t.wt;
                }
                dst[c] = sum / s + off;
            }
        }
    });
}

// ===========================================================================
// HSB/HSL (crates/algo/src/other2.rs rgb_to_hsb, rgb_to_hsl, hsb_to_rgb, hsl_to_rgb, hsb_hsl)
// ===========================================================================

static inline float remEuclidF(float a, float b) {
    float r = std::fmod(a, b);
    if (r < 0.0f) r += std::fabs(b);
    return r;
}

static inline float otHue(const float c[3], float mx, float d) {
    if (d <= 0.0f) return 0.0f;
    float h = 0.0f;
    if (mx == c[0]) h = remEuclidF((c[1] - c[2]) / d, 6.0f);
    else if (mx == c[1]) h = (c[2] - c[0]) / d + 2.0f;
    else h = (c[0] - c[1]) / d + 4.0f;
    return h / 6.0f;
}

static inline void otFromHcm(float h, float chroma, float m, float out[3]) {
    const float hp = remEuclidF(h, 1.0f) * 6.0f;
    const float x = chroma * (1.0f - std::fabs(remEuclidF(hp, 2.0f) - 1.0f));
    float r = 0, g = 0, b = 0;
    switch ((int)hp) {
    case 0: r = chroma; g = x; break;
    case 1: r = x; g = chroma; break;
    case 2: g = chroma; b = x; break;
    case 3: g = x; b = chroma; break;
    case 4: r = x; b = chroma; break;
    default: r = chroma; b = x; break;
    }
    out[0] = r + m; out[1] = g + m; out[2] = b + m;
}

// after PhotoCraft (crates/algo/src/other2.rs rgb_to_hsb / rgb_to_hsl / hsb_to_rgb / hsl_to_rgb)
void fxRgbToHsb(const float c[3], float out[3]) {
    const float mx = std::max({c[0], c[1], c[2]});
    const float mn = std::min({c[0], c[1], c[2]});
    const float d = mx - mn;
    out[0] = otHue(c, mx, d);
    out[1] = mx > 0.0f ? d / mx : 0.0f;
    out[2] = mx;
}

void fxRgbToHsl(const float c[3], float out[3]) {
    const float mx = std::max({c[0], c[1], c[2]});
    const float mn = std::min({c[0], c[1], c[2]});
    const float d = mx - mn;
    const float l = (mx + mn) * 0.5f;
    const float s = d <= 0.0f ? 0.0f : d / std::max(1e-7f, 1.0f - std::fabs(2.0f * l - 1.0f));
    out[0] = otHue(c, mx, d);
    out[1] = std::clamp(s, 0.0f, 1.0f);
    out[2] = l;
}

void fxHsbToRgb(const float c[3], float out[3]) {
    const float chroma = c[2] * c[1];
    otFromHcm(c[0], chroma, c[2] - chroma, out);
}

void fxHslToRgb(const float c[3], float out[3]) {
    const float chroma = (1.0f - std::fabs(2.0f * c[2] - 1.0f)) * c[1];
    otFromHcm(c[0], chroma, c[2] - chroma * 0.5f, out);
}

// after PhotoCraft (crates/algo/src/other2.rs hsb_hsl)
void fxHsbHsl(Work& w, int inputModel, int outputModel) {
    if (w.w <= 0 || w.h <= 0 || inputModel == outputModel) return;
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        float* px = &w.px[i * 4];
        const float c[3] = {std::clamp(px[0], 0.0f, 1.0f), std::clamp(px[1], 0.0f, 1.0f), std::clamp(px[2], 0.0f, 1.0f)};
        float rgb[3];
        if (inputModel == FX_HSB_HSB) fxHsbToRgb(c, rgb);
        else if (inputModel == FX_HSB_HSL) fxHslToRgb(c, rgb);
        else { rgb[0] = c[0]; rgb[1] = c[1]; rgb[2] = c[2]; }

        float o[3];
        if (outputModel == FX_HSB_HSB) fxRgbToHsb(rgb, o);
        else if (outputModel == FX_HSB_HSL) fxRgbToHsl(rgb, o);
        else { o[0] = rgb[0]; o[1] = rgb[1]; o[2] = rgb[2]; }
        px[0] = o[0]; px[1] = o[1]; px[2] = o[2];
    }
}

// ===========================================================================
// Maximum & Minimum (crates/algo/src/other.rs running_extreme, min_max, min_max_round)
// ===========================================================================

// van Herk / Gil-Werman O(1) per-pixel sliding window extreme.
// after PhotoCraft (crates/algo/src/other.rs running_extreme)
static void runningExtreme(const std::vector<float>& v, size_t k, bool isMax, std::vector<float>& out) {
    out.clear();
    const size_t n = v.size();
    if (k <= 1) { out = v; return; }
    if (n < k) return;
    std::vector<float> pre = v;
    std::vector<float> suf = v;
    for (size_t i = 1; i < n; ++i) {
        if (i % k != 0) pre[i] = isMax ? std::max(pre[i - 1], v[i]) : std::min(pre[i - 1], v[i]);
    }
    for (size_t i = n - 1; i-- > 0;) {
        if ((i + 1) % k != 0) suf[i] = isMax ? std::max(suf[i + 1], v[i]) : std::min(suf[i + 1], v[i]);
    }
    out.resize(n - k + 1);
    for (size_t i = 0; i <= n - k; ++i) {
        out[i] = isMax ? std::max(suf[i], pre[i + k - 1]) : std::min(suf[i], pre[i + k - 1]);
    }
}

// after PhotoCraft (crates/algo/src/other.rs min_max & min_max_round)
void fxMinMax(Work& w, float radius, bool isMax, bool preserveRoundness) {
    if (w.w <= 0 || w.h <= 0 || !std::isfinite(radius)) return;
    const float rClamped = std::clamp(radius, 0.0f, 500.0f);
    const int W = w.w, H = w.h;
    const Work src = w;

    if (!preserveRoundness) {
        const int r = (int)std::lround(rClamped);
        if (r <= 0) return;
        const size_t k = (size_t)(2 * r + 1);
        std::vector<float> tmp((size_t)W * H * 4, 0.0f);
        // Horizontal pass
        otParallelRows(H, [&](int y) {
            std::vector<float> line((size_t)(W + 2 * r));
            std::vector<float> ext;
            for (int c = 0; c < 4; ++c) {
                for (int x = -r; x < W + r; ++x) {
                    const int sx = std::clamp(x, 0, W - 1);
                    line[(size_t)(x + r)] = src.px[((size_t)y * W + sx) * 4 + c];
                }
                runningExtreme(line, k, isMax, ext);
                for (int x = 0; x < W; ++x) tmp[((size_t)y * W + x) * 4 + c] = ext[(size_t)x];
            }
        });
        // Vertical pass
        otParallelRows(W, [&](int x) {
            std::vector<float> line((size_t)(H + 2 * r));
            std::vector<float> ext;
            for (int c = 0; c < 4; ++c) {
                for (int y = -r; y < H + r; ++y) {
                    const int sy = std::clamp(y, 0, H - 1);
                    line[(size_t)(y + r)] = tmp[((size_t)sy * W + x) * 4 + c];
                }
                runningExtreme(line, k, isMax, ext);
                for (int y = 0; y < H; ++y) w.px[((size_t)y * W + x) * 4 + c] = ext[(size_t)y];
            }
        });
    } else {
        const int ri = (int)std::floor(rClamped);
        if (ri <= 0) return;
        const float initVal = isMax ? -std::numeric_limits<float>::max() : std::numeric_limits<float>::max();
        std::fill(w.px.begin(), w.px.end(), initVal);
        for (int dy = -ri; dy <= ri; ++dy) {
            const int hw = (int)std::floor(std::sqrt(std::max(0.0f, rClamped * rClamped - (float)(dy * dy))) + 1e-4f);
            const size_t k = (size_t)(2 * hw + 1);
            otParallelRows(H, [&](int y) {
                const int sy = std::clamp(y + dy, 0, H - 1);
                std::vector<float> line((size_t)(W + 2 * hw));
                std::vector<float> ext;
                for (int c = 0; c < 4; ++c) {
                    for (int x = -hw; x < W + hw; ++x) {
                        const int sx = std::clamp(x, 0, W - 1);
                        line[(size_t)(x + hw)] = src.px[((size_t)sy * W + sx) * 4 + c];
                    }
                    runningExtreme(line, k, isMax, ext);
                    for (int x = 0; x < W; ++x) {
                        float& dst = w.px[((size_t)y * W + x) * 4 + c];
                        dst = isMax ? std::max(dst, ext[(size_t)x]) : std::min(dst, ext[(size_t)x]);
                    }
                }
            });
        }
    }
}

// ===========================================================================
// Offset (crates/algo/src/other.rs offset)
// ===========================================================================

static inline bool offsetCoord(int pos, int dist, int start, int end, int undef, int& out) {
    if (start >= end) return false;
    const int64_t p = (int64_t)pos - (int64_t)dist;
    const int64_t s = (int64_t)start, e = (int64_t)end;
    if (undef == FX_UNDEF_WRAP) {
        const int64_t span = e - s;
        int64_t r = (p - s) % span;
        if (r < 0) r += span;
        out = (int)(s + r);
        return true;
    }
    if (undef == FX_UNDEF_REPEAT) {
        out = (int)std::clamp(p, s, e - 1);
        return true;
    }
    // FX_UNDEF_TRANSPARENT
    if (p >= s && p < e) {
        out = (int)p;
        return true;
    }
    return false;
}

// after PhotoCraft (crates/algo/src/other.rs offset)
void fxOffset(Work& w, FxBox b, int dx, int dy, int undefinedMode) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    const int bx0 = std::max(0, b.x0), by0 = std::max(0, b.y0);
    const int bx1 = std::min(W, b.x1), by1 = std::min(H, b.y1);
    if (bx1 <= bx0 || by1 <= by0) return;

    otParallelRows(by1 - by0, [&](int ry) {
        const int y = by0 + ry;
        int sy = 0;
        const bool okY = offsetCoord(y, dy, bx0 < bx1 ? by0 : b.y0, by1, undefinedMode, sy);
        for (int x = bx0; x < bx1; ++x) {
            int sx = 0;
            const bool okX = offsetCoord(x, dx, bx0, bx1, undefinedMode, sx);
            float* dst = w.at(x, y);
            if (okX && okY) {
                std::memcpy(dst, &src.px[((size_t)sy * W + sx) * 4], 16);
            } else {
                dst[0] = dst[1] = dst[2] = dst[3] = 0.0f;
            }
        }
    });
}
