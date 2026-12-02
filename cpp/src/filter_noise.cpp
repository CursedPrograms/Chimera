// Chimera - Noise filters ported from PhotoCraft:
//   - Despeckle (crates/engine/src/filters.rs preset: Surface Blur radius=2, threshold=12)
//   - Dust & Scratches (crates/algo/src/noise.rs median with threshold)
//   - Reduce Noise (crates/algo/src/denoise.rs guided_luma, guided_chroma, JPEG deblocking, luma sharpening)
#include "filters.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

template <class F> static void nsParallelRows(int h, const F& fn) {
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

// after PhotoCraft (crates/engine/src/filters.rs preset "filter.noise.despeckle")
void fxDespeckle(Work& w) {
    fxSurfaceBlur(w, 2.0f, 12.0f);
}

// after PhotoCraft (crates/algo/src/noise.rs median, disc_rows, median_ranked / median_direct)
void fxDustAndScratches(Work& w, float radius, float threshold) {
    if (w.w <= 0 || w.h <= 0) return;
    const int r = (int)std::lround(std::clamp(radius, 0.0f, 500.0f));
    if (r <= 0) return;
    const float t = std::clamp(threshold, 0.0f, 255.0f) / 255.0f;
    const int W = w.w, H = w.h;

    // Disc half-widths: dx^2 + dy^2 <= r^2 + r
    std::vector<int> hw((size_t)(2 * r + 1));
    int count = 0;
    for (int dy = -r; dy <= r; ++dy) {
        const int lim = r * r + r - dy * dy;
        int v = (int)std::sqrt((double)lim);
        while (v * v > lim) --v;
        while ((v + 1) * (v + 1) <= lim) ++v;
        hw[(size_t)(dy + r)] = v;
        count += 2 * v + 1;
    }
    const int mid = count / 2;

    if (r < 2) {
        // Direct selection for r == 1 (exact float precision)
        const Work src = w;
        std::vector<std::pair<int, int>> offs;
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -hw[(size_t)(dy + r)]; dx <= hw[(size_t)(dy + r)]; ++dx) {
                offs.push_back({dx, dy});
            }
        }
        nsParallelRows(H, [&](int y) {
            std::vector<float> vals(offs.size());
            for (int x = 0; x < W; ++x) {
                const float* orig = &src.px[((size_t)y * W + x) * 4];
                float* out = w.at(x, y);
                for (int c = 0; c < 4; ++c) {
                    for (size_t k = 0; k < offs.size(); ++k) {
                        const int sx = std::clamp(x + offs[k].first, 0, W - 1);
                        const int sy = std::clamp(y + offs[k].second, 0, H - 1);
                        vals[k] = src.px[((size_t)sy * W + sx) * 4 + c];
                    }
                    std::nth_element(vals.begin(), vals.begin() + mid, vals.end());
                    const float mv = vals[(size_t)mid];
                    out[c] = (std::fabs(orig[c] - mv) <= t) ? orig[c] : mv;
                }
            }
        });
        return;
    }

    // Sliding 8-bit histogram per row (for radius >= 2)
    std::vector<uint8_t> lv((size_t)W * H * 4);
    for (size_t i = 0; i < (size_t)W * H * 4; ++i) lv[i] = to8(w.px[i]);
    const Work src = w;
    auto at = [&](int x, int y, int c) -> uint8_t {
        return lv[((size_t)std::clamp(y, 0, H - 1) * W + std::clamp(x, 0, W - 1)) * 4 + c];
    };
    nsParallelRows(H, [&](int y) {
        for (int c = 0; c < 4; ++c) {
            int hist[256] = {};
            for (int dy = -r; dy <= r; ++dy) {
                const int h = hw[(size_t)(dy + r)];
                for (int dx = -h; dx <= h; ++dx) ++hist[at(dx, y + dy, c)];
            }
            for (int x = 0; x < W; ++x) {
                int k = 0, sum = hist[0];
                while (sum <= mid && k < 255) sum += hist[++k];
                const float mv = k / 255.0f;
                const float o = src.px[((size_t)y * W + x) * 4 + c];
                w.at(x, y)[c] = (std::fabs(o - mv) <= t) ? o : mv;
                if (x + 1 < W) {
                    for (int dy = -r; dy <= r; ++dy) {
                        const int h = hw[(size_t)(dy + r)];
                        --hist[at(x - h, y + dy, c)];
                        ++hist[at(x + 1 + h, y + dy, c)];
                    }
                }
            }
        }
    });
}

// ---------- Reduce Noise (crates/algo/src/denoise.rs) ----------

// Box blur of N-channel interleaved float plane with f64 running sums (edges clamped).
// after PhotoCraft (crates/algo/src/fxutil.rs box_blur_n)
static void boxBlurN(std::vector<float>& buf, int W, int H, int N, int r) {
    if (r <= 0 || W <= 0 || H <= 0 || N <= 0) return;
    const double norm = 1.0 / (double)(2 * r + 1);
    std::vector<float> tmp(buf.size());

    // Horizontal
    nsParallelRows(H, [&](int y) {
        const float* src = &buf[(size_t)y * W * N];
        float* dst = &tmp[(size_t)y * W * N];
        double acc[4] = {0, 0, 0, 0};
        for (int dx = -r; dx <= r; ++dx) {
            const int sx = std::clamp(dx, 0, W - 1);
            for (int c = 0; c < N; ++c) acc[c] += (double)src[(size_t)sx * N + c];
        }
        for (int x = 0; x < W; ++x) {
            for (int c = 0; c < N; ++c) dst[(size_t)x * N + c] = (float)(acc[c] * norm);
            const int addX = std::clamp(x + r + 1, 0, W - 1);
            const int subX = std::clamp(x - r, 0, W - 1);
            for (int c = 0; c < N; ++c) acc[c] += (double)src[(size_t)addX * N + c] - (double)src[(size_t)subX * N + c];
        }
    });

    // Vertical
    nsParallelRows(W, [&](int x) {
        double acc[4] = {0, 0, 0, 0};
        for (int dy = -r; dy <= r; ++dy) {
            const int sy = std::clamp(dy, 0, H - 1);
            for (int c = 0; c < N; ++c) acc[c] += (double)tmp[((size_t)sy * W + x) * N + c];
        }
        for (int y = 0; y < H; ++y) {
            float* dst = &buf[((size_t)y * W + x) * N];
            for (int c = 0; c < N; ++c) dst[c] = (float)(acc[c] * norm);
            const int addY = std::clamp(y + r + 1, 0, H - 1);
            const int subY = std::clamp(y - r, 0, H - 1);
            for (int c = 0; c < N; ++c) acc[c] += (double)tmp[((size_t)addY * W + x) * N + c] - (double)tmp[((size_t)subY * W + x) * N + c];
        }
    });
}

// after PhotoCraft (crates/algo/src/denoise.rs guide_moments)
static std::vector<float> guideMoments(const std::vector<float>& g, int W, int H, int r) {
    std::vector<float> m(g.size() * 2);
    for (size_t i = 0; i < g.size(); ++i) {
        m[i * 2 + 0] = g[i];
        m[i * 2 + 1] = g[i] * g[i];
    }
    boxBlurN(m, W, H, 2, r);
    return m;
}

// after PhotoCraft (crates/algo/src/denoise.rs guided_luma)
static std::vector<float> guidedLuma(const std::vector<float>& g, int W, int H, int r, float eps) {
    std::vector<float> ab = guideMoments(g, W, H, r);
    for (size_t i = 0; i < g.size(); ++i) {
        const float mean = ab[i * 2 + 0];
        const float cov = ab[i * 2 + 1] - mean * mean;
        const float a = cov / (std::max(0.0f, cov) + eps);
        ab[i * 2 + 0] = a;
        ab[i * 2 + 1] = mean - a * mean;
    }
    boxBlurN(ab, W, H, 2, r);
    std::vector<float> out(g.size());
    for (size_t i = 0; i < g.size(); ++i) {
        out[i] = ab[i * 2 + 0] * g[i] + ab[i * 2 + 1];
    }
    return out;
}

// after PhotoCraft (crates/algo/src/denoise.rs guided_chroma)
static void guidedChroma(const std::vector<float>& g, std::vector<float>& c1, std::vector<float>& c2,
                         int W, int H, int r, float eps, float amount) {
    std::vector<float> stats = guideMoments(g, W, H, r);
    for (size_t i = 0; i < g.size(); ++i) {
        stats[i * 2 + 1] = std::max(0.0f, stats[i * 2 + 1] - stats[i * 2 + 0] * stats[i * 2 + 0]) + eps;
    }
    std::vector<float>* planes[2] = {&c1, &c2};
    std::vector<float> ab(g.size() * 2);
    for (std::vector<float>* plane : planes) {
        for (size_t i = 0; i < g.size(); ++i) {
            ab[i * 2 + 0] = (*plane)[i];
            ab[i * 2 + 1] = g[i] * (*plane)[i];
        }
        boxBlurN(ab, W, H, 2, r);
        for (size_t i = 0; i < g.size(); ++i) {
            const float mean = ab[i * 2 + 0];
            const float a = (ab[i * 2 + 1] - stats[i * 2 + 0] * mean) / stats[i * 2 + 1];
            ab[i * 2 + 0] = a;
            ab[i * 2 + 1] = mean - a * stats[i * 2 + 0];
        }
        boxBlurN(ab, W, H, 2, r);
        for (size_t i = 0; i < g.size(); ++i) {
            const float filtered = ab[i * 2 + 0] * g[i] + ab[i * 2 + 1];
            (*plane)[i] += (filtered - (*plane)[i]) * amount;
        }
    }
}

// after PhotoCraft (crates/algo/src/denoise.rs reduce_noise)
void fxReduceNoise(Work& w, float strength, float preserveDetails, float reduceColorNoise,
                   float sharpenDetails, bool removeJpegArtifact) {
    if (w.w <= 0 || w.h <= 0) return;
    static const int MAX_LUMA_R = 5;
    static const int MAX_CHROMA_R = 9;
    const float s = std::clamp(strength, 0.0f, 10.0f) / 10.0f;
    const float col = std::clamp(reduceColorNoise, 0.0f, 100.0f) / 100.0f;
    const float sh = std::clamp(sharpenDetails, 0.0f, 100.0f) / 100.0f;
    if (s <= 0.0f && col <= 0.0f && sh <= 0.0f && !removeJpegArtifact) return;

    const int W = w.w, H = w.h;
    const size_t len = (size_t)W * H;
    std::vector<float> yv(len), c1(len), c2(len);
    for (size_t i = 0; i < len; ++i) {
        const float* p = &w.px[i * 4];
        const float l = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
        yv[i] = l;
        c1[i] = p[2] - l;
        c2[i] = p[0] - l;
    }

    // JPEG deblocking: soften luma across 8x8 grid lines (document-anchored).
    if (removeJpegArtifact && W >= 3 && H >= 3) {
        const std::vector<float> orig = yv;
        for (int y = 1; y < H - 1; ++y) {
            const int dy = ((y + w.oy) % 8 + 8) % 8;
            for (int x = 1; x < W - 1; ++x) {
                const int dx = ((x + w.ox) % 8 + 8) % 8;
                if (dx == 0 || dx == 7 || dy == 0 || dy == 7) {
                    float a = 0.0f;
                    for (int j = -1; j <= 1; ++j)
                        for (int k = -1; k <= 1; ++k)
                            a += orig[(size_t)(y + j) * W + (x + k)];
                    yv[(size_t)y * W + x] = 0.5f * orig[(size_t)y * W + x] + 0.5f * a / 9.0f;
                }
            }
        }
    }

    // Luminance guided filter
    if (s > 0.0f) {
        const int r = std::min(MAX_LUMA_R, (int)std::lround(1.0f + std::clamp(strength, 0.0f, 10.0f) * 0.4f));
        const float keep = std::clamp(preserveDetails, 0.0f, 100.0f) / 100.0f;
        const float base = 0.004f + 0.05f * s;
        const float eps = base * base * (1.05f - keep);
        const std::vector<float> d = guidedLuma(yv, W, H, r, eps);
        const float k = std::sqrt(s);
        for (size_t i = 0; i < len; ++i) yv[i] += (d[i] - yv[i]) * k;
    }

    // Chroma guided by cleaned luma
    if (col > 0.0f) {
        const int r = std::min(MAX_CHROMA_R, (int)std::lround(1.0f + col * 8.0f));
        const float base = 0.01f + 0.05f * col;
        const float eps = base * base;
        guidedChroma(yv, c1, c2, W, H, r, eps, col);
    }

    // Sharpen Details: unsharp mask on luma (sigma = 1.0 -> 3 box passes of radius 1)
    if (sh > 0.0f) {
        std::vector<float> bl = yv;
        boxBlurN(bl, W, H, 1, 1);
        boxBlurN(bl, W, H, 1, 1);
        boxBlurN(bl, W, H, 1, 1);
        for (size_t i = 0; i < len; ++i) yv[i] += (yv[i] - bl[i]) * sh * 1.2f;
    }

    for (size_t i = 0; i < len; ++i) {
        const float l = yv[i];
        const float b = c1[i] + l;
        const float r = c2[i] + l;
        const float g = (l - 0.299f * r - 0.114f * b) / 0.587f;
        w.px[i * 4 + 0] = std::clamp(r, 0.0f, 1.0f);
        w.px[i * 4 + 1] = std::clamp(g, 0.0f, 1.0f);
        w.px[i * 4 + 2] = std::clamp(b, 0.0f, 1.0f);
    }
}
