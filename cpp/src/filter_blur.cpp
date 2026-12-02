// Chimera - Blur filters ported from PhotoCraft:
//   - Gaussian exact / small-radius kernel, Blur, Blur More (crates/algo/src/blur.rs, crates/engine/src/filters.rs)
//   - Surface Blur with 8-bit sliding histogram + Fenwick-tree ranked sums (crates/algo/src/blur.rs)
//   - Shape Blur with span prefix sums for all 9 built-in shapes (crates/algo/src/blur2.rs, shape_blur.rs)
//   - Smart Blur with Normal / Edge Only / Overlay Edge & Low / Medium / High quality (crates/algo/src/blur2.rs)
//   - Lens Blur with polygon/curved iris bokeh, depth map, specular highlights & noise (crates/algo/src/blur2.rs)
#include "filters.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

static const float FX_PI = 3.14159265358979323846f;
static const float FX_TAU = 6.28318530717958647692f;

// Parallel row helper sharing rows across CPU cores.
template <class F> static void fxParallelRows(int h, const F& fn) {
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

// after PhotoCraft (crates/algo/src/noise.rs hash01)
float fxHash01(int x, int y, uint32_t c, uint32_t seed) {
    uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ c * 0xcb1ab31fu ^ seed * 0x9e3779b9u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return (float)(h >> 8) / (float)(1u << 24);
}

// after PhotoCraft (crates/algo/src/fxutil.rs smoothstep)
float fxSmoothstep(float edge0, float edge1, float x) {
    if (edge1 <= edge0) return x >= edge1 ? 1.0f : 0.0f;
    float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline void unpremulPx(float px[4]) {
    const float a = px[3];
    if (a > 1e-7f) {
        px[0] /= a;
        px[1] /= a;
        px[2] /= a;
    } else {
        px[0] = px[1] = px[2] = 0.0f;
    }
}

// ---------- Gaussian kernel & separable convolution ----------

// after PhotoCraft (crates/algo/src/blur.rs gaussian_kernel)
std::vector<float> fxGaussianKernel(float sigma) {
    if (sigma < 0.05f) return {1.0f};
    const int r = (int)std::ceil(sigma * 3.0f);
    std::vector<float> k((size_t)(2 * r + 1));
    float s = 0.0f;
    for (int i = -r; i <= r; ++i) {
        const float v = std::exp(-(float)(i * i) / (2.0f * sigma * sigma));
        k[(size_t)(i + r)] = v;
        s += v;
    }
    for (float& v : k) v /= s;
    return k;
}

// after PhotoCraft (crates/algo/src/blur.rs gaussian_blur_kernel)
std::vector<float> fxGaussianBlurKernel(float radius) {
    if (!(radius >= 0.05f && radius < 1.0f)) {
        return fxGaussianKernel(radius);
    }
    const int half = 3;
    auto sampled = [&](float width) {
        std::vector<float> k((size_t)(2 * half + 1));
        float s = 0.0f;
        for (int i = -half; i <= half; ++i) {
            const float v = std::exp(-(float)(i * i) / (2.0f * width * width));
            k[(size_t)(i + half)] = v;
            s += v;
        }
        for (float& v : k) v /= s;
        return k;
    };
    auto variance = [&](const std::vector<float>& k) {
        const float r = (float)(k.size() / 2);
        float acc = 0.0f;
        for (size_t i = 0; i < k.size(); ++i) {
            const float d = (float)i - r;
            acc += k[i] * d * d;
        }
        return acc;
    };
    const float target = radius * radius;
    float lo = radius, hi = radius + 1.0f;
    for (int iter = 0; iter < 40; ++iter) {
        const float mid = 0.5f * (lo + hi);
        if (variance(sampled(mid)) < target) lo = mid;
        else hi = mid;
    }
    return sampled(0.5f * (lo + hi));
}

// Separable convolution (premultiplied, edge-clamped) after PhotoCraft (crates/algo/src/blur.rs conv_sep)
static void convSepWork(Work& w, const std::vector<float>& kx, const std::vector<float>& ky) {
    if (w.w <= 0 || w.h <= 0 || kx.empty() || ky.empty()) return;
    const int W = w.w, H = w.h;
    const int rx = (int)(kx.size() / 2), ry = (int)(ky.size() / 2);

    std::vector<float> prem((size_t)W * H * 4);
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        const float a = w.px[i * 4 + 3];
        prem[i * 4 + 0] = w.px[i * 4 + 0] * a;
        prem[i * 4 + 1] = w.px[i * 4 + 1] * a;
        prem[i * 4 + 2] = w.px[i * 4 + 2] * a;
        prem[i * 4 + 3] = a;
    }

    std::vector<float> tmp((size_t)W * H * 4, 0.0f);
    fxParallelRows(H, [&](int y) {
        const float* row = &prem[(size_t)y * W * 4];
        float* dst = &tmp[(size_t)y * W * 4];
        for (int x = 0; x < W; ++x) {
            float acc[4] = {0, 0, 0, 0};
            for (size_t i = 0; i < kx.size(); ++i) {
                const int sx = std::clamp(x + (int)i - rx, 0, W - 1);
                const float kv = kx[i];
                const float* s = &row[(size_t)sx * 4];
                acc[0] += s[0] * kv;
                acc[1] += s[1] * kv;
                acc[2] += s[2] * kv;
                acc[3] += s[3] * kv;
            }
            std::memcpy(&dst[(size_t)x * 4], acc, sizeof(acc));
        }
    });

    fxParallelRows(H, [&](int y) {
        float* dst = &w.px[(size_t)y * W * 4];
        for (int x = 0; x < W; ++x) {
            float acc[4] = {0, 0, 0, 0};
            for (size_t i = 0; i < ky.size(); ++i) {
                const int sy = std::clamp(y + (int)i - ry, 0, H - 1);
                const float kv = ky[i];
                const float* s = &tmp[((size_t)sy * W + x) * 4];
                acc[0] += s[0] * kv;
                acc[1] += s[1] * kv;
                acc[2] += s[2] * kv;
                acc[3] += s[3] * kv;
            }
            unpremulPx(acc);
            std::memcpy(&dst[(size_t)x * 4], acc, sizeof(acc));
        }
    });
}

// after PhotoCraft (crates/algo/src/blur.rs gaussian)
void fxGaussianBlurExact(Work& w, float radius) {
    if (radius < 0.05f || w.w <= 0 || w.h <= 0) return;
    if (radius <= 4.0f) {
        const std::vector<float> k = fxGaussianBlurKernel(radius);
        convSepWork(w, k, k);
    } else {
        filterGaussianBlur(w, radius);
    }
}

// after PhotoCraft (crates/engine/src/filters.rs preset "filter.blur.blur")
void fxBlur(Work& w) {
    fxGaussianBlurExact(w, 0.6f);
}

// after PhotoCraft (crates/engine/src/filters.rs preset "filter.blur.blurMore" + other2.rs custom)
// 3x3 kernel [1 2 1; 2 2 2; 1 2 1] / 14 per colour channel (alpha preserved, edges clamped).
void fxBlurMore(Work& w) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    static const int dx[9] = {-1, 0, 1, -1, 0, 1, -1, 0, 1};
    static const int dy[9] = {-1, -1, -1, 0, 0, 0, 1, 1, 1};
    static const float wt[9] = {1.0f, 2.0f, 1.0f, 2.0f, 2.0f, 2.0f, 1.0f, 2.0f, 1.0f};
    const int W = w.w, H = w.h;
    fxParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float acc[3] = {0.0f, 0.0f, 0.0f};
            for (int k = 0; k < 9; ++k) {
                const int sx = std::clamp(x + dx[k], 0, W - 1);
                const int sy = std::clamp(y + dy[k], 0, H - 1);
                const float* p = &src.px[((size_t)sy * W + sx) * 4];
                acc[0] += p[0] * wt[k];
                acc[1] += p[1] * wt[k];
                acc[2] += p[2] * wt[k];
            }
            float* o = w.at(x, y);
            o[0] = acc[0] / 14.0f;
            o[1] = acc[1] / 14.0f;
            o[2] = acc[2] / 14.0f;
        }
    });
}

// ---------- Surface Blur (crates/algo/src/blur.rs surface, surface_8bit, surface_ranked, surface_direct) ----------

// after PhotoCraft (crates/algo/src/blur.rs surface_direct)
static void surfaceDirectImpl(Work& w, int r, float t) {
    const Work src = w;
    const int W = w.w, H = w.h;
    fxParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float* p = &src.px[((size_t)y * W + x) * 4];
            float* out = w.at(x, y);
            for (int c = 0; c < 3; ++c) {
                const float v0 = p[c];
                float acc = 0.0f, wsum = 0.0f;
                for (int yy = y - r; yy <= y + r; ++yy) {
                    const int sy = std::clamp(yy, 0, H - 1);
                    for (int xx = x - r; xx <= x + r; ++xx) {
                        const int sx = std::clamp(xx, 0, W - 1);
                        const float* q = &src.px[((size_t)sy * W + sx) * 4];
                        if (q[3] <= 0.0f) continue;
                        const float v = q[c];
                        const float wt = std::max(0.0f, 1.0f - std::fabs(v - v0) / t);
                        acc += v * wt;
                        wsum += wt;
                    }
                }
                out[c] = wsum > 0.0f ? acc / wsum : v0;
            }
            out[3] = p[3];
        }
    });
}

// after PhotoCraft (crates/algo/src/blur.rs surface_8bit)
static bool surface8BitImpl(Work& w, int r, float t, int reach) {
    const int W = w.w, H = w.h;
    const int ww = W + 2 * r, wh = H + 2 * r;
    const uint16_t SKIP = 256;
    std::vector<uint16_t> lv((size_t)ww * wh * 3);
    for (int wy = 0; wy < wh; ++wy) {
        const int sy = std::clamp(wy - r, 0, H - 1);
        for (int wx = 0; wx < ww; ++wx) {
            const int sx = std::clamp(wx - r, 0, W - 1);
            const float* p = &w.px[((size_t)sy * W + sx) * 4];
            const bool skip = p[3] <= 0.0f;
            const size_t idx = ((size_t)wy * ww + wx) * 3;
            for (int c = 0; c < 3; ++c) {
                const float v = p[c];
                const float kf = std::round(v * 255.0f);
                if (!(kf >= 0.0f && kf <= 255.0f)) return false;
                const float recon = kf / 255.0f;
                if (std::fabs(recon - v) > 1e-6f) return false;
                lv[idx + c] = skip ? SKIP : (uint16_t)kf;
            }
        }
    }
    const Work src = w;
    const int side = 2 * r + 1;
    fxParallelRows(H, [&](int oy) {
        uint32_t hist[257];
        for (int c = 0; c < 3; ++c) {
            std::memset(hist, 0, sizeof(hist));
            auto col = [&](int wx, bool add) {
                for (int wy = oy; wy < oy + side; ++wy) {
                    const uint16_t k = lv[((size_t)wy * ww + wx) * 3 + c];
                    if (add) hist[k] += 1;
                    else hist[k] -= 1;
                }
            };
            for (int wx = 0; wx < side; ++wx) col(wx, true);
            for (int ox = 0; ox < W; ++ox) {
                const float v0 = src.px[((size_t)oy * W + ox) * 4 + c];
                const int k0 = std::clamp((int)std::lround(v0 * 255.0f), 0, 255);
                const int kLo = std::max(0, k0 - reach);
                const int kHi = std::min(255, k0 + reach);
                double acc = 0.0, wsum = 0.0;
                for (int k = kLo; k <= kHi; ++k) {
                    const uint32_t cnt = hist[k];
                    if (cnt == 0) continue;
                    const float v = k / 255.0f;
                    const float wt = std::max(0.0f, 1.0f - std::fabs(v - v0) / t);
                    acc += (double)(v * wt) * (double)cnt;
                    wsum += (double)wt * (double)cnt;
                }
                w.at(ox, oy)[c] = wsum > 0.0 ? (float)(acc / wsum) : v0;
                if (ox + 1 < W) {
                    col(ox, false);
                    col(ox + side, true);
                }
            }
        }
    });
    return true;
}

// Fenwick tree over value ranks after PhotoCraft (crates/algo/src/blur.rs RankSums)
struct FxRankSums {
    std::vector<double> data; // 3 doubles per node: (count, sum v, sum v^2)
    size_t cap = 0;
    explicit FxRankSums(size_t n) : data((n + 1) * 3, 0.0), cap(n + 1) {}
    void add(size_t rank, double sign, double v) {
        size_t i = rank + 1;
        while (i < cap) {
            data[i * 3 + 0] += sign;
            data[i * 3 + 1] += sign * v;
            data[i * 3 + 2] += sign * v * v;
            i += i & (~i + 1);
        }
    }
    void prefix(size_t end, double out[3]) const {
        out[0] = out[1] = out[2] = 0.0;
        size_t i = std::min(end, cap - 1);
        while (i > 0) {
            out[0] += data[i * 3 + 0];
            out[1] += data[i * 3 + 1];
            out[2] += data[i * 3 + 2];
            i -= i & (~i + 1);
        }
    }
    void range(size_t start, size_t end, double out[3]) const {
        double a[3], b[3];
        prefix(start, a);
        prefix(end, b);
        out[0] = b[0] - a[0];
        out[1] = b[1] - a[1];
        out[2] = b[2] - a[2];
    }
};

// after PhotoCraft (crates/algo/src/blur.rs surface_ranked)
static bool surfaceRankedImpl(Work& w, int r, float t) {
    const int W = w.w, H = w.h;
    const int ww = W + 2 * r, wh = H + 2 * r;
    std::vector<float> vals((size_t)ww * wh * 3);
    std::vector<uint8_t> opaque((size_t)ww * wh);
    for (int wy = 0; wy < wh; ++wy) {
        const int sy = std::clamp(wy - r, 0, H - 1);
        for (int wx = 0; wx < ww; ++wx) {
            const int sx = std::clamp(wx - r, 0, W - 1);
            const float* p = &w.px[((size_t)sy * W + sx) * 4];
            const size_t pidx = (size_t)wy * ww + wx;
            opaque[pidx] = p[3] > 0.0f ? 1 : 0;
            for (int c = 0; c < 3; ++c) {
                const float v = p[c];
                if (!std::isfinite(v)) return false;
                vals[pidx * 3 + c] = v + 0.0f;
            }
        }
    }
    std::vector<float> levels = vals;
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    std::vector<size_t> rank(vals.size());
    for (size_t i = 0; i < vals.size(); ++i) {
        rank[i] = (size_t)(std::lower_bound(levels.begin(), levels.end(), vals[i]) - levels.begin());
    }
    const Work src = w;
    const int side = 2 * r + 1;
    const double t64 = (double)t;

    fxParallelRows(H, [&](int oy) {
        FxRankSums tree(levels.size());
        for (int c = 0; c < 3; ++c) {
            auto column = [&](int wx, double sign) {
                for (int wy = oy; wy < oy + side; ++wy) {
                    const size_t p = (size_t)wy * ww + wx;
                    if (opaque[p]) tree.add(rank[p * 3 + c], sign, (double)vals[p * 3 + c]);
                }
            };
            for (int wx = 0; wx < side; ++wx) column(wx, 1.0);
            for (int ox = 0; ox < W; ++ox) {
                const float v0 = src.px[((size_t)oy * W + ox) * 4 + c];
                const size_t lo = (size_t)(std::partition_point(levels.begin(), levels.end(), [&](float l) {
                    return 1.0f - std::fabs(l - v0) / t <= 0.0f && l < v0;
                }) - levels.begin());
                const size_t mid = (size_t)(std::partition_point(levels.begin(), levels.end(), [&](float l) {
                    return l <= v0;
                }) - levels.begin());
                const size_t hi = (size_t)(std::partition_point(levels.begin(), levels.end(), [&](float l) {
                    return l <= v0 || 1.0f - std::fabs(l - v0) / t > 0.0f;
                }) - levels.begin());
                double below[3], above[3];
                tree.range(lo, mid, below);
                tree.range(mid, hi, above);
                const double v0d = (double)v0;
                const double wsum = ((t64 - v0d) * below[0] + below[1] + (t64 + v0d) * above[0] - above[1]) / t64;
                const double acc = ((t64 - v0d) * below[1] + below[2] + (t64 + v0d) * above[1] - above[2]) / t64;
                w.at(ox, oy)[c] = (below[0] + above[0] > 0.0 && wsum > 0.0) ? (float)(acc / wsum) : v0;
                if (ox + 1 < W) {
                    column(ox, -1.0);
                    column(ox + side, 1.0);
                }
            }
            for (int wx = W - 1; wx < W - 1 + side; ++wx) column(wx, -1.0);
        }
    });
    return true;
}

void fxSurfaceBlurDirect(Work& w, float radius, float threshold) {
    if (w.w <= 0 || w.h <= 0) return;
    const int r = (int)std::lround(std::max(0.0f, radius));
    const float t = (std::max(1.0f, threshold) / 255.0f) * 2.5f;
    surfaceDirectImpl(w, r, t);
}

void fxSurfaceBlurRanked(Work& w, float radius, float threshold) {
    if (w.w <= 0 || w.h <= 0) return;
    const int r = (int)std::lround(std::max(0.0f, radius));
    const float t = (std::max(1.0f, threshold) / 255.0f) * 2.5f;
    if (!surfaceRankedImpl(w, r, t)) surfaceDirectImpl(w, r, t);
}

// after PhotoCraft (crates/algo/src/blur.rs surface)
void fxSurfaceBlur(Work& w, float radius, float threshold) {
    if (w.w <= 0 || w.h <= 0) return;
    const int r = (int)std::lround(std::clamp(radius, 0.0f, 100.0f));
    const float t = (std::clamp(threshold, 1.0f, 255.0f) / 255.0f) * 2.5f;
    const int reach = std::min(255, (int)std::ceil(t * 255.0f));
    const int side = 2 * r + 1;
    if (side * side > 2 * reach + 1 + 4 * side && surface8BitImpl(w, r, t, reach)) return;
    if (r >= 10 && surfaceRankedImpl(w, r, t)) return;
    surfaceDirectImpl(w, r, t);
}

// ---------- Span kernels & prefix sums (crates/algo/src/blur2.rs & shape_blur.rs) ----------

struct FxSpanRow { int dy, dx0, dx1; };

struct FxSpans {
    std::vector<FxSpanRow> rows;
    double count = 1.0;

    // after PhotoCraft (crates/algo/src/blur2.rs Spans::new)
    template <class Fn> static FxSpans build(float r, const Fn& inside) {
        FxSpans sp;
        if (r < 0.5f) {
            sp.rows.push_back({0, 0, 0});
            sp.count = 1.0;
            return sp;
        }
        const int ri = (int)std::ceil(std::max(0.0f, r));
        sp.count = 0.0;
        for (int dy = -ri; dy <= ri; ++dy) {
            bool inRun = false;
            int start = 0;
            for (int dx = -ri; dx <= ri + 1; ++dx) {
                const bool hit = dx <= ri && inside((float)dx / r, (float)dy / r);
                if (hit && !inRun) {
                    start = dx;
                    inRun = true;
                } else if (!hit && inRun) {
                    sp.rows.push_back({dy, start, dx - 1});
                    sp.count += (double)(dx - start);
                    inRun = false;
                }
            }
        }
        if (sp.rows.empty()) {
            sp.rows.push_back({0, 0, 0});
            sp.count = 1.0;
        }
        return sp;
    }
};

// Per-row prefix sums of premultiplied RGBA image (clamped border padding of `pad` pixels).
// after PhotoCraft (crates/algo/src/blur2.rs Prefix)
struct FxPrefix {
    int w = 0, h = 0, pad = 0;
    std::vector<double> data; // (w + 1) * h * 4

    void build(const Work& src, int padPx, const float* premOverride = nullptr) {
        pad = std::max(0, padPx);
        w = src.w + 2 * pad;
        h = src.h + 2 * pad;
        data.assign((size_t)(w + 1) * h * 4, 0.0);
        for (int y = 0; y < h; ++y) {
            const int sy = std::clamp(y - pad, 0, src.h - 1);
            double* dst = &data[(size_t)y * (w + 1) * 4];
            double acc[4] = {0, 0, 0, 0};
            for (int x = 0; x < w; ++x) {
                const int sx = std::clamp(x - pad, 0, src.w - 1);
                const size_t si = ((size_t)sy * src.w + sx) * 4;
                if (premOverride) {
                    acc[0] += (double)premOverride[si + 0];
                    acc[1] += (double)premOverride[si + 1];
                    acc[2] += (double)premOverride[si + 2];
                    acc[3] += (double)premOverride[si + 3];
                } else {
                    const float a = src.px[si + 3];
                    acc[0] += (double)(src.px[si + 0] * a);
                    acc[1] += (double)(src.px[si + 1] * a);
                    acc[2] += (double)(src.px[si + 2] * a);
                    acc[3] += (double)a;
                }
                dst[(size_t)(x + 1) * 4 + 0] = acc[0];
                dst[(size_t)(x + 1) * 4 + 1] = acc[1];
                dst[(size_t)(x + 1) * 4 + 2] = acc[2];
                dst[(size_t)(x + 1) * 4 + 3] = acc[3];
            }
        }
    }

    inline void mean(const FxSpans& spans, int imgX, int imgY, double acc[4]) const {
        acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
        const int cx = imgX + pad;
        const int cy = imgY + pad;
        for (const auto& sp : spans.rows) {
            const int yy = cy + sp.dy;
            if (yy < 0 || yy >= h) continue;
            const int x0 = std::clamp(cx + sp.dx0, 0, w);
            const int x1 = std::clamp(cx + sp.dx1 + 1, 0, w);
            const double* row = &data[(size_t)yy * (w + 1) * 4];
            const double* hi = &row[(size_t)x1 * 4];
            const double* lo = &row[(size_t)x0 * 4];
            acc[0] += hi[0] - lo[0];
            acc[1] += hi[1] - lo[1];
            acc[2] += hi[2] - lo[2];
            acc[3] += hi[3] - lo[3];
        }
        const double inv = 1.0 / spans.count;
        acc[0] *= inv;
        acc[1] *= inv;
        acc[2] *= inv;
        acc[3] *= inv;
    }
};

// after PhotoCraft (crates/algo/src/blur2.rs in_poly)
static bool inPoly(float u, float v, const float (*pts)[2], int n) {
    bool inside = false;
    int j = n - 1;
    for (int i = 0; i < n; ++i) {
        const float xi = pts[i][0], yi = pts[i][1];
        const float xj = pts[j][0], yj = pts[j][1];
        if ((yi > v) != (yj > v) && u < (xj - xi) * (v - yi) / (yj - yi) + xi) {
            inside = !inside;
        }
        j = i;
    }
    return inside;
}

// after PhotoCraft (crates/algo/src/blur2.rs polygon_radius)
static float polygonRadius(float theta, int n, float rot) {
    const float seg = FX_TAU / (float)n;
    float a = std::fmod(theta - rot, seg);
    if (a < 0.0f) a += seg;
    a -= seg * 0.5f;
    return std::cos(FX_PI / (float)n) / std::cos(a);
}

// after PhotoCraft (crates/algo/src/blur2.rs shape_inside)
static FxSpans buildShapeSpans(float radius, int shape) {
    float r = std::isfinite(radius) ? std::clamp(radius, 0.0f, 1000.0f) : 0.0f;
    switch (shape) {
    case FX_SHAPE_RING:
        return FxSpans::build(r, [](float u, float v) {
            const float d = u * u + v * v;
            return d >= 0.36f && d <= 1.0f;
        });
    case FX_SHAPE_SQUARE:
        return FxSpans::build(r, [](float, float) { return true; });
    case FX_SHAPE_DIAMOND:
        return FxSpans::build(r, [](float u, float v) { return std::fabs(u) + std::fabs(v) <= 1.0f; });
    case FX_SHAPE_TRIANGLE:
        return FxSpans::build(r, [](float u, float v) { return v <= 0.75f && std::fabs(u) <= (v + 1.0f) / 1.75f; });
    case FX_SHAPE_HEXAGON:
        return FxSpans::build(r, [](float u, float v) {
            return std::sqrt(u * u + v * v) <= polygonRadius(std::atan2(v, u), 6, 0.0f);
        });
    case FX_SHAPE_STAR: {
        float pts[10][2];
        for (int i = 0; i < 10; ++i) {
            const float rad = (i % 2 == 0) ? 1.0f : 0.42f;
            const float a = -FX_PI * 0.5f + (float)i * FX_PI / 5.0f;
            pts[i][0] = rad * std::cos(a);
            pts[i][1] = rad * std::sin(a);
        }
        return FxSpans::build(r, [&](float u, float v) { return inPoly(u, v, pts, 10); });
    }
    case FX_SHAPE_HEART:
        return FxSpans::build(r, [](float u, float v) {
            const float x = u * 1.2f, y = -v * 1.2f + 0.15f;
            const float t = x * x + y * y - 1.0f;
            return t * t * t - x * x * y * y * y <= 0.0f;
        });
    case FX_SHAPE_CROSS:
        return FxSpans::build(r, [](float u, float v) { return std::fabs(u) <= 0.3f || std::fabs(v) <= 0.3f; });
    case FX_SHAPE_CIRCLE:
    default:
        return FxSpans::build(r, [](float u, float v) { return u * u + v * v <= 1.0f; });
    }
}

double fxShapeBlurSpanCount(float radius, int shape) {
    return buildShapeSpans(radius, shape).count;
}

// after PhotoCraft (crates/algo/src/blur2.rs shape_blur & shape_blur.rs Prepared::checked_run)
void fxShapeBlur(Work& w, float radius, int shape) {
    if (w.w <= 0 || w.h <= 0) return;
    const float r = std::isfinite(radius) ? std::clamp(radius, 0.0f, 1000.0f) : 0.0f;
    if (r < 0.5f) return;
    const FxSpans spans = buildShapeSpans(r, shape);
    const int pad = (int)std::ceil(r);
    FxPrefix pre;
    pre.build(w, pad);
    const int W = w.w, H = w.h;
    fxParallelRows(H, [&](int y) {
        double acc[4];
        float px[4];
        for (int x = 0; x < W; ++x) {
            pre.mean(spans, x, y, acc);
            px[0] = (float)acc[0];
            px[1] = (float)acc[1];
            px[2] = (float)acc[2];
            px[3] = (float)acc[3];
            unpremulPx(px);
            std::memcpy(w.at(x, y), px, sizeof(px));
        }
    });
}

// ---------- Smart Blur (crates/algo/src/blur2.rs smart_blur & smart_rows) ----------

void fxSmartBlur(Work& w, float radius, float threshold, int quality, int mode) {
    if (w.w <= 0 || w.h <= 0) return;
    const float r = std::clamp(radius, 0.1f, 100.0f);
    const float t = std::clamp(threshold, 0.1f, 100.0f) / 255.0f;
    const int ri = (int)std::ceil(r);
    const int target = quality == FX_BLUR_LOW ? 4 : (quality == FX_BLUR_MEDIUM ? 7 : 12);
    const int stride = std::max(1, (ri + target - 1) / target);

    struct Off { int dx, dy; };
    std::vector<Off> offs;
    for (int dy = -ri; dy <= ri; dy += stride) {
        for (int dx = -ri; dx <= ri; dx += stride) {
            if ((float)(dx * dx + dy * dy) <= r * r + 0.5f) {
                offs.push_back({dx, dy});
            }
        }
    }

    const Work src = w;
    const int W = w.w, H = w.h;
    auto atClamped = [&](int x, int y) -> const float* {
        return &src.px[((size_t)std::clamp(y, 0, H - 1) * W + std::clamp(x, 0, W - 1)) * 4];
    };

    fxParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float* me = &src.px[((size_t)y * W + x) * 4];
            auto differs = [&](const float* q) {
                return std::fabs(q[0] - me[0]) > t ||
                       std::fabs(q[1] - me[1]) > t ||
                       std::fabs(q[2] - me[2]) > t;
            };
            float* out = w.at(x, y);
            if (mode != FX_SMART_NORMAL) {
                static const int ndx[4] = {1, 0, -1, 0};
                static const int ndy[4] = {0, 1, 0, -1};
                bool edge = false;
                for (int k = 0; k < 4; ++k) {
                    if (differs(atClamped(x + ndx[k], y + ndy[k]))) {
                        edge = true;
                        break;
                    }
                }
                if (edge) {
                    out[0] = out[1] = out[2] = 1.0f;
                } else if (mode == FX_SMART_EDGE_ONLY) {
                    out[0] = out[1] = out[2] = 0.0f;
                } else {
                    out[0] = me[0];
                    out[1] = me[1];
                    out[2] = me[2];
                }
                out[3] = me[3];
                continue;
            }

            float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            float wsum = 0.0f;
            const bool interior = (x - ri >= 0 && x + ri < W && y - ri >= 0 && y + ri < H);
            for (const Off& o : offs) {
                const float* q = interior ? &src.px[((size_t)(y + o.dy) * W + (x + o.dx)) * 4]
                                          : atClamped(x + o.dx, y + o.dy);
                if (differs(q)) continue;
                const float a = q[3];
                acc[0] += q[0] * a;
                acc[1] += q[1] * a;
                acc[2] += q[2] * a;
                acc[3] += a;
                wsum += 1.0f;
            }
            if (wsum > 0.0f) {
                acc[0] /= wsum;
                acc[1] /= wsum;
                acc[2] /= wsum;
                acc[3] /= wsum;
                unpremulPx(acc);
                std::memcpy(out, acc, sizeof(acc));
            }
        }
    });
}

// ---------- Lens Blur (crates/algo/src/blur2.rs lens_blur) ----------

void fxLensBlur(Work& w, const FxLensBlurSpec& spec) {
    if (w.w <= 0 || w.h <= 0) return;
    static const int LENS_LEVELS = 8;
    const float rmax = std::clamp(spec.radius, 0.0f, 100.0f);
    const int blades = std::clamp(spec.blades, 3, 8);
    const float curv = std::clamp(spec.curvature, 0.0f, 100.0f) / 100.0f;
    const float rot = spec.rotation * FX_PI / 180.0f;

    auto iris = [&](float u, float v) {
        const float rho = std::sqrt(u * u + v * v);
        const float pr = polygonRadius(std::atan2(v, u), blades, rot - FX_PI * 0.5f);
        return rho <= pr + (1.0f - pr) * curv;
    };

    std::vector<FxSpans> levels;
    levels.reserve(LENS_LEVELS + 1);
    for (int k = 0; k <= LENS_LEVELS; ++k) {
        levels.push_back(FxSpans::build(rmax * (float)k / (float)LENS_LEVELS, iris));
    }

    const int W = w.w, H = w.h;
    // Specular highlight boost before blurring (premultiplied).
    std::vector<float> prem((size_t)W * H * 4);
    const float boost = std::clamp(spec.brightness, 0.0f, 100.0f) / 100.0f * 4.0f;
    const float th = std::clamp(spec.threshold, 0.0f, 255.0f) / 255.0f;
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        const float* s = &w.px[i * 4];
        const float a = s[3];
        float k = 1.0f;
        if (boost > 0.0f && a > 0.0f) {
            const float l = fxLuma(s);
            k = 1.0f + boost * fxSmoothstep(th, th + 0.02f, l);
        }
        prem[i * 4 + 0] = s[0] * a * k;
        prem[i * 4 + 1] = s[1] * a * k;
        prem[i * 4 + 2] = s[2] * a * k;
        prem[i * 4 + 3] = a;
    }

    const int pad = (int)std::ceil(rmax);
    FxPrefix pre;
    pre.build(w, pad, prem.data());

    const Work src = w;
    const float focal = std::clamp(spec.focal, 0.0f, 255.0f) / 255.0f;
    const float amount = std::clamp(spec.noise, 0.0f, 100.0f) / 100.0f * 0.25f;

    auto depthAt = [&](int x, int y, bool& hasDepth) -> float {
        hasDepth = false;
        float d = 0.0f;
        if (spec.depth == FX_DEPTH_TRANSPARENCY) {
            d = src.px[((size_t)y * W + x) * 4 + 3];
            hasDepth = true;
        } else if (spec.depth == FX_DEPTH_LAYER_MASK && spec.maskData && !spec.maskData->empty() &&
                   spec.maskW == W && spec.maskH == H) {
            d = (*spec.maskData)[(size_t)y * W + x] / 255.0f;
            hasDepth = true;
        }
        if (!hasDepth) return 0.0f;
        return spec.invert ? (1.0f - d) : d;
    };

    fxParallelRows(H, [&](int y) {
        double acc[4], acc2[4];
        float px[4];
        for (int x = 0; x < W; ++x) {
            bool hasDepth = false;
            const float d = depthAt(x, y, hasDepth);
            const float level = hasDepth ? std::min((float)LENS_LEVELS, std::fabs(d - focal) * (float)LENS_LEVELS)
                                         : (float)LENS_LEVELS;
            const int lo = std::clamp((int)std::floor(level), 0, LENS_LEVELS);
            const float f = level - (float)lo;
            pre.mean(levels[(size_t)lo], x, y, acc);
            if (f > 1e-4f && lo < LENS_LEVELS) {
                pre.mean(levels[(size_t)(lo + 1)], x, y, acc2);
                for (int c = 0; c < 4; ++c) acc[c] += (acc2[c] - acc[c]) * (double)f;
            }
            for (int c = 0; c < 4; ++c) px[c] = (float)acc[c];
            unpremulPx(px);
            if (amount > 0.0f && px[3] > 0.0f) {
                const int gx = x + w.ox, gy = y + w.oy;
                for (int c = 0; c < 3; ++c) {
                    const uint32_t ch = spec.mono ? 0u : (uint32_t)c;
                    if (!spec.gaussianNoise) {
                        px[c] += (fxHash01(gx, gy, ch + 200u, spec.seed) - 0.5f) * 2.0f * amount;
                    } else {
                        const float u1 = std::max(1e-7f, fxHash01(gx, gy, ch * 2u + 301u, spec.seed));
                        const float u2 = fxHash01(gx, gy, ch * 2u + 302u, spec.seed);
                        px[c] += std::sqrt(-2.0f * std::log(u1)) * std::cos(FX_TAU * u2) * amount * 0.5f;
                    }
                }
            }
            for (int c = 0; c < 4; ++c) px[c] = std::clamp(px[c], 0.0f, 1.0f);
            std::memcpy(w.at(x, y), px, sizeof(px));
        }
    });
}
