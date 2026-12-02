// Chimera - Sharpen filters ported from PhotoCraft:
//   - Unsharp Mask exact separable convolution (crates/algo/src/sharpen/exact.rs)
//   - Sharpen, Sharpen More, Sharpen Edges presets (crates/engine/src/filters.rs)
//   - Smart Sharpen with exponential noise suppression (crates/algo/src/sharpen.rs)
#include "filters.h"
#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>

template <class F> static void shParallelRows(int h, const F& fn) {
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

// Separable Gaussian blur using PhotoCraft's gaussian_kernel with premultiplied alpha
// and clamped edges (after crates/algo/src/sharpen/exact.rs).
static bool shBlurSeparable(const Work& src, float radius, std::vector<float>& blurred) {
    if (src.w <= 0 || src.h <= 0) return false;
    if (!std::isfinite(radius) || radius < 0.0f || radius > 15446.0f) return false;
    const std::vector<float> kernel = fxGaussianKernel(radius);
    const int r = (int)(kernel.size() / 2);
    const int W = src.w, H = src.h;
    const size_t rowLen = (size_t)W * 4;

    std::vector<float> tmp((size_t)H * rowLen, 0.0f);
    // Horizontal pass on premultiplied pixels
    shParallelRows(H, [&](int y) {
        std::vector<float> row((size_t)(W + 2 * r) * 4, 0.0f);
        for (int x = -r; x < W + r; ++x) {
            const int cx = std::clamp(x, 0, W - 1);
            const float* sp = &src.px[((size_t)y * W + cx) * 4];
            const float a = sp[3];
            float* dp = &row[(size_t)(x + r) * 4];
            dp[0] = sp[0] * a;
            dp[1] = sp[1] * a;
            dp[2] = sp[2] * a;
            dp[3] = a;
        }
        float* dst = &tmp[(size_t)y * rowLen];
        for (int i = 0; i < (int)kernel.size(); ++i) {
            const float wt = kernel[(size_t)i];
            const float* samp = &row[(size_t)i * 4];
            for (size_t k = 0; k < rowLen; ++k) dst[k] += samp[k] * wt;
        }
    });

    // Vertical pass
    blurred.assign((size_t)H * rowLen, 0.0f);
    shParallelRows(H, [&](int y) {
        float* dst = &blurred[(size_t)y * rowLen];
        for (int i = 0; i < (int)kernel.size(); ++i) {
            const int sy = std::clamp(y + i - r, 0, H - 1);
            const float wt = kernel[(size_t)i];
            const float* samp = &tmp[(size_t)sy * rowLen];
            for (size_t k = 0; k < rowLen; ++k) dst[k] += samp[k] * wt;
        }
    });
    return true;
}

// after PhotoCraft (crates/algo/src/sharpen/exact.rs run & sharpen_row)
void fxUnsharpMaskExact(Work& w, float amount, float radius, float threshold) {
    if (w.w <= 0 || w.h <= 0) return;
    if (!std::isfinite(amount) || !std::isfinite(radius) || !std::isfinite(threshold)) return;
    if (radius < 0.0f || radius > 15446.0f) return;

    std::vector<float> blurred;
    if (!shBlurSeparable(w, radius, blurred)) return;

    const float amt = amount / 100.0f;
    const float thr = threshold / 255.0f;
    const int W = w.w, H = w.h;

    shParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const size_t idx = ((size_t)y * W + x) * 4;
            float* orig = &w.px[idx];
            if (orig[3] <= 0.0f) continue;
            const float* bl = &blurred[idx];
            const float a = bl[3];
            for (int c = 0; c < 3; ++c) {
                const float bv = a > 1e-7f ? (bl[c] / a) : 0.0f;
                const float d = orig[c] - bv;
                if (std::fabs(d) + 1e-6f >= thr) {
                    orig[c] = orig[c] + amt * d;
                }
            }
        }
    });
}

// after PhotoCraft (crates/engine/src/filters.rs preset "filter.sharpen.sharpen")
void fxSharpen(Work& w) {
    fxUnsharpMaskExact(w, 60.0f, 0.5f, 0.0f);
}

// after PhotoCraft (crates/engine/src/filters.rs preset "filter.sharpen.sharpenMore")
void fxSharpenMore(Work& w) {
    fxUnsharpMaskExact(w, 150.0f, 0.6f, 0.0f);
}

// after PhotoCraft (crates/engine/src/filters.rs preset "filter.sharpen.sharpenEdges")
void fxSharpenEdges(Work& w) {
    fxUnsharpMaskExact(w, 100.0f, 0.8f, 6.0f);
}

// after PhotoCraft (crates/algo/src/sharpen.rs smart)
void fxSmartSharpen(Work& w, float amount, float radius, float reduceNoise) {
    if (w.w <= 0 || w.h <= 0) return;
    if (!std::isfinite(amount) || !std::isfinite(radius) || !std::isfinite(reduceNoise)) return;
    radius = std::clamp(radius, 0.0f, 1000.0f);

    std::vector<float> blurred;
    if (!shBlurSeparable(w, radius, blurred)) return;

    const float k = amount / 100.0f;
    const float nr = std::clamp(reduceNoise / 100.0f, 0.0f, 1.0f);
    const int W = w.w, H = w.h;

    shParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const size_t idx = ((size_t)y * W + x) * 4;
            float* orig = &w.px[idx];
            if (orig[3] <= 0.0f) continue;
            const float* bl = &blurred[idx];
            const float a = bl[3];
            for (int c = 0; c < 3; ++c) {
                const float bv = a > 1e-7f ? (bl[c] / a) : 0.0f;
                const float d = orig[c] - bv;
                const float keep = 1.0f - nr * std::exp(-(std::fabs(d) * 40.0f));
                orig[c] = orig[c] + k * d * keep;
            }
        }
    });
}
