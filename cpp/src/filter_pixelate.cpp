// Chimera - Pixelate filters ported from PhotoCraft (crates/algo/src/pixelate.rs):
//   - Color Halftone (rotated halftone dot screens per channel)
//   - Facet (Kuwahara radius-2 minimum-variance quadrant filter)
//   - Fragment (4-way +/-4px premultiplied echo average)
//   - Mezzotint (all 10 dot/line/stroke threshold patterns)
#include "filters.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

static const float PX_PI = 3.14159265358979323846f;
static const float PX_SQRT2 = 1.41421356237309504880f;
static const float PX_FRAC_PI_4 = 0.78539816339744830962f;
static const float PX_FRAC_1_SQRT2 = 0.70710678118654752440f;

template <class F> static void pxParallelRows(int h, const F& fn) {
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

static inline int divEuclid(int a, int b) {
    int q = a / b;
    int r = a % b;
    if (r < 0) q -= (b > 0 ? 1 : -1);
    return q;
}

// after PhotoCraft (crates/algo/src/pixelate.rs color_halftone)
void fxColorHalftone(Work& w, FxBox b, float maxRadius, const float angles[4]) {
    if (w.w <= 0 || w.h <= 0) return;
    const float rmax = std::max(1.0f, std::clamp(maxRadius, 1.0f, 127.0f));
    const float cell = rmax * PX_SQRT2;
    const FxBox clip{std::max(0, b.x0), std::max(0, b.y0), std::min(w.w, b.x1), std::min(w.h, b.y1)};
    if (clip.x1 <= clip.x0 || clip.y1 <= clip.y0) return;

    const float ox = (float)b.x0, oy = (float)b.y0;
    float sn[3], cs[3];
    for (int c = 0; c < 3; ++c) {
        const float rad = angles[c] * PX_PI / 180.0f;
        sn[c] = std::sin(rad);
        cs[c] = std::cos(rad);
    }

    const Work src = w;
    const int W = w.w, H = w.h;
    auto value5 = [&](float x, float y, int c) -> float {
        const float d = cell * 0.25f;
        static const float oxs[5] = {0.0f, -1.0f, 1.0f, -1.0f, 1.0f};
        static const float oys[5] = {0.0f, -1.0f, -1.0f, 1.0f, 1.0f};
        float acc = 0.0f;
        for (int k = 0; k < 5; ++k) {
            const int ix = std::clamp((int)std::floor(x + oxs[k] * d), clip.x0, clip.x1 - 1);
            const int iy = std::clamp((int)std::floor(y + oys[k] * d), clip.y0, clip.y1 - 1);
            acc += src.px[((size_t)iy * W + ix) * 4 + c];
        }
        return acc * 0.2f;
    };

    pxParallelRows(H, [&](int y) {
        const float fy = (float)y + 0.5f - oy;
        for (int x = 0; x < W; ++x) {
            const float fx = (float)x + 0.5f - ox;
            float* out = w.at(x, y);
            for (int c = 0; c < 3; ++c) {
                const float s = sn[c], co = cs[c];
                const float u = fx * co + fy * s;
                const float v = -fx * s + fy * co;
                const float cu = std::floor(u / cell);
                const float cv = std::floor(v / cell);
                float cov = 0.0f;
                for (int dj = -1; dj <= 1; ++dj) {
                    for (int di = -1; di <= 1; ++di) {
                        const float mu = (cu + (float)di + 0.5f) * cell;
                        const float mv = (cv + (float)dj + 0.5f) * cell;
                        const float du = u - mu, dv = v - mv;
                        const float dist = std::sqrt(du * du + dv * dv);
                        if (dist >= rmax + 0.5f) continue;
                        const float dx = mu * co - mv * s + ox;
                        const float dy = mu * s + mv * co + oy;
                        const float raw = std::clamp(value5(dx, dy, c), 0.0f, 1.0f);
                        const float ink = 1.0f - raw;
                        float rad;
                        if (ink <= PX_FRAC_PI_4) {
                            rad = cell * std::sqrt(ink / PX_PI);
                        } else {
                            rad = cell * (0.5f + (ink - PX_FRAC_PI_4) / (1.0f - PX_FRAC_PI_4) * (PX_FRAC_1_SQRT2 - 0.5f));
                        }
                        const float dotCov = std::min(std::clamp(rad - dist + 0.5f, 0.0f, 1.0f), PX_PI * rad * rad);
                        cov = std::max(cov, dotCov);
                    }
                }
                out[c] = std::clamp(1.0f - cov, 0.0f, 1.0f);
            }
        }
    });
}

// after PhotoCraft (crates/algo/src/pixelate.rs facet_direct)
void fxFacet(Work& w) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    const int r = 2;
    const float cnt = (float)((r + 1) * (r + 1)); // 9
    static const int qxs[4] = {-2, 0, -2, 0};
    static const int qys[4] = {-2, -2, 0, 0};

    pxParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float bestVar = 1e30f;
            float bestPx[4] = {0, 0, 0, 1};
            for (int q = 0; q < 4; ++q) {
                float sum[4] = {0, 0, 0, 0};
                float s = 0.0f, s2 = 0.0f;
                for (int yy = y + qys[q]; yy <= y + qys[q] + r; ++yy) {
                    const int sy = std::clamp(yy, 0, H - 1);
                    for (int xx = x + qxs[q]; xx <= x + qxs[q] + r; ++xx) {
                        const int sx = std::clamp(xx, 0, W - 1);
                        const float* p = &src.px[((size_t)sy * W + sx) * 4];
                        sum[0] += p[0]; sum[1] += p[1]; sum[2] += p[2]; sum[3] += p[3];
                        const float l = fxLuma(p);
                        s += l;
                        s2 += l * l;
                    }
                }
                const float mean = s / cnt;
                const float var = s2 / cnt - mean * mean;
                if (var < bestVar) {
                    bestVar = var;
                    for (int c = 0; c < 4; ++c) bestPx[c] = sum[c] / cnt;
                }
            }
            std::memcpy(w.at(x, y), bestPx, sizeof(bestPx));
        }
    });
}

// after PhotoCraft (crates/algo/src/pixelate.rs fragment)
void fxFragment(Work& w) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    static const int ox[4] = {-4, 4, 0, 0};
    static const int oy[4] = {0, 0, -4, 4};

    pxParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float acc[4] = {0, 0, 0, 0};
            for (int k = 0; k < 4; ++k) {
                const int sx = std::clamp(x + ox[k], 0, W - 1);
                const int sy = std::clamp(y + oy[k], 0, H - 1);
                const float* p = &src.px[((size_t)sy * W + sx) * 4];
                const float a = p[3];
                acc[0] += p[0] * a * 0.25f;
                acc[1] += p[1] * a * 0.25f;
                acc[2] += p[2] * a * 0.25f;
                acc[3] += a * 0.25f;
            }
            float* out = w.at(x, y);
            if (acc[3] > 1e-7f) {
                out[0] = std::clamp(acc[0] / acc[3], 0.0f, 1.0f);
                out[1] = std::clamp(acc[1] / acc[3], 0.0f, 1.0f);
                out[2] = std::clamp(acc[2] / acc[3], 0.0f, 1.0f);
            } else {
                out[0] = out[1] = out[2] = 0.0f;
            }
            out[3] = std::clamp(acc[3], 0.0f, 1.0f);
        }
    });
}

// after PhotoCraft (crates/algo/src/pixelate.rs mezzo_threshold)
static float mezzoThreshold(int kind, int x, int y, uint32_t c, uint32_t seed) {
    auto lines = [&](int len) {
        const int phase = (int)(fxHash01(0, y, c + 40u, seed) * (float)len);
        return fxHash01(divEuclid(x + phase, len), y, c, seed);
    };
    auto strokes = [&](int len) {
        const int d = x - y;
        const int phase = (int)(fxHash01(d, 0, c + 50u, seed) * (float)len);
        return fxHash01(divEuclid(x + y + phase, len), d, c + 60u, seed);
    };
    switch (kind) {
    case FX_MEZZO_MEDIUM_DOTS: return fxHash01(divEuclid(x, 2), divEuclid(y, 2), c, seed);
    case FX_MEZZO_GRAINY_DOTS: return 0.5f * fxHash01(x, y, c, seed) + 0.5f * fxHash01(divEuclid(x, 3), divEuclid(y, 3), c + 7u, seed);
    case FX_MEZZO_COARSE_DOTS: return fxHash01(divEuclid(x, 3), divEuclid(y, 3), c, seed);
    case FX_MEZZO_SHORT_LINES: return lines(6);
    case FX_MEZZO_MEDIUM_LINES: return lines(14);
    case FX_MEZZO_LONG_LINES: return lines(32);
    case FX_MEZZO_SHORT_STROKES: return strokes(5);
    case FX_MEZZO_MEDIUM_STROKES: return strokes(10);
    case FX_MEZZO_LONG_STROKES: return strokes(20);
    case FX_MEZZO_FINE_DOTS:
    default: return fxHash01(x, y, c, seed);
    }
}

// after PhotoCraft (crates/algo/src/pixelate.rs mezzotint)
void fxMezzotint(Work& w, int type, uint32_t seed) {
    if (w.w <= 0 || w.h <= 0) return;
    const int W = w.w, H = w.h;
    pxParallelRows(H, [&](int y) {
        const int gy = y + w.oy;
        for (int x = 0; x < W; ++x) {
            const int gx = x + w.ox;
            float* out = w.at(x, y);
            for (int c = 0; c < 3; ++c) {
                out[c] = (out[c] > mezzoThreshold(type, gx, gy, (uint32_t)c, seed)) ? 1.0f : 0.0f;
            }
        }
    });
}
