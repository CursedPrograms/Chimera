// Chimera - Stylize filters ported from PhotoCraft:
//   - Diffuse (crates/algo/src/stylize2.rs diffuse)
//   - Extrude Blocks & Pyramids (crates/algo/src/stylize2.rs & stylize2/extrude.rs)
//   - Oil Paint structure tensor + LIC + relief lighting (crates/algo/src/oil.rs)
//   - Tiles (crates/algo/src/stylize2.rs tiles)
//   - Trace Contour (crates/algo/src/stylize2.rs trace_contour)
//   - Wind / Blast / Stagger (crates/algo/src/stylize2.rs & stylize2/wind.rs)
#include "filters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

static const float ST_PI = 3.14159265358979323846f;
static const float ST_FRAC_1_SQRT_2 = 0.70710678118654752440f;

template <class F> static void stParallelRows(int h, const F& fn) {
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
    if (r < 0) {
        r += (b > 0 ? b : -b);
        q += (b > 0 ? -1 : 1);
    }
    return q;
}

static inline void readPxClamped(const Work& src, int x, int y, float out[4]) {
    const int cx = std::clamp(x, 0, src.w - 1);
    const int cy = std::clamp(y, 0, src.h - 1);
    const float* p = &src.px[((size_t)cy * src.w + cx) * 4];
    std::memcpy(out, p, 16);
}

// ===========================================================================
// Diffuse (crates/algo/src/stylize2.rs diffuse)
// ===========================================================================

// after PhotoCraft (crates/algo/src/stylize2.rs diffuse)
void fxDiffuse(Work& w, int mode, uint32_t seed) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    static const int RING[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};

    stParallelRows(H, [&](int y) {
        float nb[4];
        for (int x = 0; x < W; ++x) {
            float* px = w.at(x, y);
            const float* sp = &src.px[((size_t)y * W + x) * 4];
            if (mode == FX_DIFFUSE_ANISOTROPIC) {
                const float me = fxLuma(sp);
                float bestD = std::numeric_limits<float>::max();
                int bestDx = 0, bestDy = 0;
                const int start = (int)(fxHash01(x, y, 3u, seed) * 8.0f) & 7;
                for (int k = 0; k < 8; ++k) {
                    const int dx = RING[(start + k) & 7][0];
                    const int dy = RING[(start + k) & 7][1];
                    readPxClamped(src, x + dx, y + dy, nb);
                    const float d = std::fabs(fxLuma(nb) - me);
                    if (d < bestD) { bestD = d; bestDx = dx; bestDy = dy; }
                }
                readPxClamped(src, x + bestDx, y + bestDy, nb);
                for (int c = 0; c < 4; ++c) px[c] = 0.5f * (sp[c] + nb[c]);
            } else {
                const int dx = (int)(fxHash01(x, y, 1u, seed) * 3.0f) - 1;
                const int dy = (int)(fxHash01(x, y, 2u, seed) * 3.0f) - 1;
                readPxClamped(src, x + dx, y + dy, nb);
                if (nb[3] <= 0.0f && sp[3] > 0.0f && mode != FX_DIFFUSE_NORMAL) continue;
                bool take = true;
                if (mode == FX_DIFFUSE_DARKEN) take = fxLuma(nb) < fxLuma(sp);
                else if (mode == FX_DIFFUSE_LIGHTEN) take = fxLuma(nb) > fxLuma(sp);
                if (take) std::memcpy(px, nb, 16);
            }
        }
    });
}

// ===========================================================================
// Extrude (crates/algo/src/stylize2.rs & stylize2/extrude.rs)
// ===========================================================================

static inline float extrudeReach(float depth) {
    return std::clamp(depth, 0.0f, 255.0f) * 0.25f;
}

static inline bool extrudeInterval(float p, float m, float o, float half, float& lo, float& hi) {
    if (std::fabs(o) < 1e-6f) {
        if (std::fabs(p - m) <= half) { lo = 0.0f; hi = 1.0f; return true; }
        return false;
    }
    const float a = (p - m - half) / o;
    const float b = (p - m + half) / o;
    lo = std::max(0.0f, std::min(a, b));
    hi = std::min(1.0f, std::max(a, b));
    return lo <= hi;
}

static inline uint8_t extrudeFace(float hi, bool xExitsFirst, float ox, float oy) {
    if (hi >= 1.0f) return 0;
    if (xExitsFirst) return ox > 0.0f ? 1 : 2;
    return oy > 0.0f ? 3 : 4;
}

static inline float extrudeFaceShade(uint8_t face) {
    switch (face) {
    case 0: return 1.0f;
    case 1: return 0.85f;
    case 2: return 0.55f;
    case 3: return 0.95f;
    default: return 0.45f;
    }
}

static void extrudeCellInfo(const Work& src, FxBox b, int gx, int gy, int cs, const FxExtrudeSpec& spec, float col[4], float& hOut) {
    const int rx0 = std::max(b.x0, b.x0 + gx * cs);
    const int ry0 = std::max(b.y0, b.y0 + gy * cs);
    const int rx1 = std::min(b.x1, b.x0 + (gx + 1) * cs);
    const int ry1 = std::min(b.y1, b.y0 + (gy + 1) * cs);
    float acc[4] = {0, 0, 0, 0};
    float cnt = 0.0f;
    const int step = std::max(1, cs / 8);
    for (int yy = ry0; yy < ry1; yy += step) {
        for (int xx = rx0; xx < rx1; xx += step) {
            float p[4]; readPxClamped(src, xx, yy, p);
            acc[0] += p[0] * p[3];
            acc[1] += p[1] * p[3];
            acc[2] += p[2] * p[3];
            acc[3] += p[3];
            cnt += 1.0f;
        }
    }
    if (cnt > 0.0f) {
        for (int c = 0; c < 4; ++c) acc[c] /= cnt;
    }
    if (acc[3] > 1e-7f) {
        acc[0] /= acc[3]; acc[1] /= acc[3]; acc[2] /= acc[3];
    } else {
        acc[0] = acc[1] = acc[2] = 0.0f;
    }
    std::memcpy(col, acc, 16);
    hOut = spec.levelBased ? std::clamp(fxLuma(col), 0.0f, 1.0f) : fxHash01(gx, gy, 21u, spec.seed);
}

// after PhotoCraft (crates/algo/src/stylize2.rs extrude_direct)
void fxExtrudeDirect(Work& w, FxBox b, const FxExtrudeSpec& spec) {
    if (w.w <= 0 || w.h <= 0) return;
    if (!std::isfinite(spec.size) || !std::isfinite(spec.depth)) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    const int cs = (int)std::lround(std::clamp(spec.size, 2.0f, 255.0f));
    const float bcx = (float)(b.x0 + b.x1) * 0.5f;
    const float bcy = (float)(b.y0 + b.y1) * 0.5f;
    const float halfDiag = std::max(1.0f, std::hypot((float)(b.x1 - b.x0), (float)(b.y1 - b.y0)) * 0.5f);
    const float reach = extrudeReach(spec.depth);
    const float half = (float)cs * 0.5f;

    auto incomplete = [&](int gx, int gy) {
        const int x0 = b.x0 + gx * cs, y0 = b.y0 + gy * cs;
        return x0 < b.x0 || y0 < b.y0 || x0 + cs > b.x1 || y0 + cs > b.y1;
    };

    stParallelRows(H, [&](int y) {
        if (y < b.y0 || y >= b.y1) return;
        const float fy = (float)y + 0.5f;
        const int gy = divEuclid(y - b.y0, cs);
        for (int x = 0; x < W; ++x) {
            if (x < b.x0 || x >= b.x1) continue;
            const float fx = (float)x + 0.5f;
            const int gx = divEuclid(x - b.x0, cs);
            float* px = w.at(x, y);

            if (spec.kind == FX_EXTRUDE_PYRAMIDS) {
                if (spec.maskIncomplete && incomplete(gx, gy)) continue;
                float col[4], h;
                extrudeCellInfo(src, b, gx, gy, cs, spec, col, h);
                const float u = fx - ((float)(b.x0 + gx * cs) + half);
                const float v = fy - ((float)(b.y0 + gy * cs) + half);
                const float hgt = h * std::clamp(spec.depth, 1.0f, 255.0f) / 255.0f * (float)cs;
                float nx = 0.0f, ny = 0.0f;
                if (std::fabs(u) >= std::fabs(v)) nx = (u >= 0.0f ? 1.0f : -1.0f) * hgt;
                else ny = (v >= 0.0f ? 1.0f : -1.0f) * hgt;
                const float norm = std::sqrt(nx * nx + ny * ny + half * half);
                const float lambert = std::max(0.0f, (nx * -0.5f + ny * -0.5f + half * ST_FRAC_1_SQRT_2) / norm);
                const float k = 0.35f + 0.9f * lambert;
                for (int c = 0; c < 3; ++c) px[c] = std::clamp(col[c] * k, 0.0f, 1.0f);
                px[3] = col[3];
            } else {
                const int kRad = (int)std::ceil(reach / (float)cs) + 1;
                bool hasBest = false;
                float bestH = -std::numeric_limits<float>::infinity();
                int bestCx = 0, bestCy = 0;
                uint8_t bestFace = 0;
                float bestCol[4] = {0, 0, 0, 0};

                for (int dy = -kRad; dy <= kRad; ++dy) {
                    for (int dx = -kRad; dx <= kRad; ++dx) {
                        const int cx = gx + dx, cy = gy + dy;
                        const int rx0 = b.x0 + cx * cs, ry0 = b.y0 + cy * cs;
                        const int rx1 = rx0 + cs, ry1 = ry0 + cs;
                        if (rx1 <= b.x0 || ry1 <= b.y0 || rx0 >= b.x1 || ry0 >= b.y1) continue;
                        if (spec.maskIncomplete && incomplete(cx, cy)) continue;
                        float col[4], h;
                        extrudeCellInfo(src, b, cx, cy, cs, spec, col, h);
                        if (hasBest && bestH >= h) continue;
                        const float mx = (float)rx0 + half, my = (float)ry0 + half;
                        const float off = reach * h / halfDiag;
                        const float ox = (mx - bcx) * off, oy = (my - bcy) * off;
                        float ix0, ix1, iy0, iy1;
                        if (!extrudeInterval(fx, mx, ox, half, ix0, ix1)) continue;
                        if (!extrudeInterval(fy, my, oy, half, iy0, iy1)) continue;
                        const float lo = std::max(ix0, iy0), hi = std::min(ix1, iy1);
                        if (lo > hi) continue;
                        hasBest = true;
                        bestH = h; bestCx = cx; bestCy = cy;
                        bestFace = extrudeFace(hi, ix1 < iy1, ox, oy);
                        std::memcpy(bestCol, col, 16);
                    }
                }
                if (!hasBest) continue;
                if (bestFace == 0 && !spec.solidFront) {
                    const int rx0 = b.x0 + bestCx * cs, ry0 = b.y0 + bestCy * cs;
                    const float mx = (float)rx0 + half, my = (float)ry0 + half;
                    const float off = reach * bestH / halfDiag;
                    const int sx = std::clamp((int)std::floor(fx - (mx - bcx) * off), rx0, rx0 + cs - 1);
                    const int sy = std::clamp((int)std::floor(fy - (my - bcy) * off), ry0, ry0 + cs - 1);
                    readPxClamped(src, sx, sy, px);
                } else {
                    const float sh = extrudeFaceShade(bestFace);
                    for (int c = 0; c < 3; ++c) px[c] = std::clamp(bestCol[c] * sh, 0.0f, 1.0f);
                    px[3] = bestCol[3];
                }
            }
        }
    });
}

// Fast swept block rasterizer matching extrude_direct bit-for-bit in ascending (cy, cx) tie order.
// after PhotoCraft (crates/algo/src/stylize2/extrude.rs blocks)
void fxExtrude(Work& w, FxBox b, const FxExtrudeSpec& spec) {
    if (w.w <= 0 || w.h <= 0) return;
    if (!std::isfinite(spec.size) || !std::isfinite(spec.depth)) return;
    if (spec.kind != FX_EXTRUDE_BLOCKS) {
        fxExtrudeDirect(w, b, spec);
        return;
    }
    const int W = w.w, H = w.h;
    const size_t count = (size_t)W * H;
    const int cs = (int)std::lround(std::clamp(spec.size, 2.0f, 255.0f));
    const int ax0 = std::max(0, b.x0), ay0 = std::max(0, b.y0);
    const int ax1 = std::min(W, b.x1), ay1 = std::min(H, b.y1);
    if (ax1 <= ax0 || ay1 <= ay0) return;

    const float reach = extrudeReach(spec.depth);
    const int kRad = (int)std::ceil(reach / (float)cs) + 1;
    const int gx0 = divEuclid(ax0 - b.x0, cs), gy0 = divEuclid(ay0 - b.y0, cs);
    const int gx1 = divEuclid(ax1 - 1 - b.x0, cs), gy1 = divEuclid(ay1 - 1 - b.y0, cs);
    const int maxCx = (b.x1 - b.x0 - 1) / cs;
    const int maxCy = (b.y1 - b.y0 - 1) / cs;
    const int cx0 = std::max(0, gx0 - kRad), cy0 = std::max(0, gy0 - kRad);
    const int cx1 = std::min(maxCx, gx1 + kRad), cy1 = std::min(maxCy, gy1 + kRad);
    if (count > 4194304u || (int64_t)(cx1 - cx0 + 1) * (cy1 - cy0 + 1) > 262144) {
        fxExtrudeDirect(w, b, spec);
        return;
    }

    const Work src = w;
    std::vector<float> heights(count, -std::numeric_limits<float>::infinity());
    const float bcx = (float)(b.x0 + b.x1) * 0.5f;
    const float bcy = (float)(b.y0 + b.y1) * 0.5f;
    const float halfDiag = std::max(1.0f, std::hypot((float)(b.x1 - b.x0), (float)(b.y1 - b.y0)) * 0.5f);
    const float half = (float)cs * 0.5f;

    for (int cy = cy0; cy <= cy1; ++cy) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            const int rx0 = b.x0 + cx * cs, ry0 = b.y0 + cy * cs;
            const int rx1 = rx0 + cs, ry1 = ry0 + cs;
            if (spec.maskIncomplete && (rx0 < b.x0 || ry0 < b.y0 || rx1 > b.x1 || ry1 > b.y1)) continue;
            float col[4], h;
            extrudeCellInfo(src, b, cx, cy, cs, spec, col, h);
            if (!std::isfinite(h)) continue;
            const float mx = (float)rx0 + half, my = (float)ry0 + half;
            const float off = reach * h / halfDiag;
            const float ox = (mx - bcx) * off, oy = (my - bcy) * off;
            const int sx0 = std::max(ax0, (int)std::floor(std::min(mx, mx + ox) - half) - 2);
            const int sy0 = std::max(ay0, (int)std::floor(std::min(my, my + oy) - half) - 2);
            const int sx1 = std::min(ax1, (int)std::ceil(std::max(mx, mx + ox) + half) + 2);
            const int sy1 = std::min(ay1, (int)std::ceil(std::max(my, my + oy) + half) + 2);
            for (int y = sy0; y < sy1; ++y) {
                if (std::abs(cy - divEuclid(y - b.y0, cs)) > kRad) continue;
                const float fy = (float)y + 0.5f;
                float iy0, iy1;
                if (!extrudeInterval(fy, my, oy, half, iy0, iy1)) continue;
                for (int x = sx0; x < sx1; ++x) {
                    if (std::abs(cx - divEuclid(x - b.x0, cs)) > kRad) continue;
                    const size_t idx = (size_t)y * W + x;
                    if (heights[idx] >= h) continue;
                    const float fx = (float)x + 0.5f;
                    float ix0, ix1;
                    if (!extrudeInterval(fx, mx, ox, half, ix0, ix1)) continue;
                    const float lo = std::max(ix0, iy0), hi = std::min(ix1, iy1);
                    if (lo > hi) continue;
                    heights[idx] = h;
                    const uint8_t face = extrudeFace(hi, ix1 < iy1, ox, oy);
                    float* px = &w.px[idx * 4];
                    if (face == 0 && !spec.solidFront) {
                        const int pxS = std::clamp((int)std::floor(fx - ox), rx0, rx1 - 1);
                        const int pyS = std::clamp((int)std::floor(fy - oy), ry0, ry1 - 1);
                        readPxClamped(src, pxS, pyS, px);
                    } else {
                        const float sh = extrudeFaceShade(face);
                        for (int c = 0; c < 3; ++c) px[c] = std::clamp(col[c] * sh, 0.0f, 1.0f);
                        px[3] = col[3];
                    }
                }
            }
        }
    }
}

// ===========================================================================
// Oil Paint (crates/algo/src/oil.rs)
// ===========================================================================

static void stGaussBlurN(std::vector<float>& buf, int W, int H, int ch, float sigma) {
    if (sigma < 0.05f || W <= 0 || H <= 0) return;
    const std::vector<float> k = fxGaussianKernel(sigma);
    const int r = (int)(k.size() / 2);
    std::vector<float> tmp(buf.size(), 0.0f);
    stParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float* dst = &tmp[((size_t)y * W + x) * ch];
            for (int i = -r; i <= r; ++i) {
                const int sx = std::clamp(x + i, 0, W - 1);
                const float wt = k[(size_t)(i + r)];
                const float* src = &buf[((size_t)y * W + sx) * ch];
                for (int c = 0; c < ch; ++c) dst[c] += src[c] * wt;
            }
        }
    });
    std::fill(buf.begin(), buf.end(), 0.0f);
    stParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float* dst = &buf[((size_t)y * W + x) * ch];
            for (int i = -r; i <= r; ++i) {
                const int sy = std::clamp(y + i, 0, H - 1);
                const float wt = k[(size_t)(i + r)];
                const float* src = &tmp[((size_t)sy * W + x) * ch];
                for (int c = 0; c < ch; ++c) dst[c] += src[c] * wt;
            }
        }
    });
}

// after PhotoCraft (crates/algo/src/oil.rs round_i32 & round_index)
int fxOilRoundI32(float v) {
    if (!std::isfinite(v)) {
        if (std::isnan(v)) return 0;
        return v > 0.0f ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
    }
    const double d = (double)v;
    const double r = d + std::copysign(0.5, d);
    if (r >= (double)std::numeric_limits<int>::max()) return std::numeric_limits<int>::max();
    if (r <= (double)std::numeric_limits<int>::min()) return std::numeric_limits<int>::min();
    return (int)r;
}

static inline int oilRoundIndex(float v, int n) {
    return std::clamp(fxOilRoundI32(v), 0, n - 1);
}

// after PhotoCraft (crates/algo/src/oil.rs oil_paint)
void fxOilPaint(Work& w, const FxOilPaintSpec& spec) {
    if (w.w <= 0 || w.h <= 0) return;
    const int W = w.w, H = w.h;
    const Work orig = w;

    // 1. Premultiplied colour cleaned by cleanliness
    std::vector<float> p((size_t)W * H * 4);
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        const float a = orig.px[i * 4 + 3];
        p[i * 4 + 0] = orig.px[i * 4 + 0] * a;
        p[i * 4 + 1] = orig.px[i * 4 + 1] * a;
        p[i * 4 + 2] = orig.px[i * 4 + 2] * a;
        p[i * 4 + 3] = a;
    }
    stGaussBlurN(p, W, H, 4, std::clamp(spec.cleanliness, 0.0f, 10.0f) * 0.25f);

    // 2. Mean intensity for structure tensor
    std::vector<float> lum((size_t)W * H);
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        lum[i] = (p[i * 4 + 0] + p[i * 4 + 1] + p[i * 4 + 2]) / 3.0f;
    }

    // 3. Smoothed structure tensor (E, F, G)
    std::vector<float> efg((size_t)W * H * 3, 0.0f);
    for (int y = 1; y + 1 < H; ++y) {
        for (int x = 1; x + 1 < W; ++x) {
            auto l = [&](int dx, int dy) { return lum[(size_t)(y + dy) * W + (x + dx)]; };
            const float gx = (l(1, -1) + 2.0f * l(1, 0) + l(1, 1)) - (l(-1, -1) + 2.0f * l(-1, 0) + l(-1, 1));
            const float gy = (l(-1, 1) + 2.0f * l(0, 1) + l(1, 1)) - (l(-1, -1) + 2.0f * l(0, -1) + l(1, -1));
            const size_t o = ((size_t)y * W + x) * 3;
            efg[o] = gx * gx; efg[o + 1] = gx * gy; efg[o + 2] = gy * gy;
        }
    }
    const float tSigma = 0.8f + std::clamp(spec.scale, 0.1f, 10.0f) * 0.6f;
    stGaussBlurN(efg, W, H, 3, tSigma);

    // 4. Stroke tangent = minor eigenvector
    std::vector<std::pair<float, float>> tangent((size_t)W * H);
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        const float e = efg[i * 3], f = efg[i * 3 + 1], g = efg[i * 3 + 2];
        const float l1 = 0.5f * (e + g + std::sqrt((e - g) * (e - g) + 4.0f * f * f));
        const float tx = l1 - e, ty = -f;
        const float m = std::sqrt(tx * tx + ty * ty);
        if (m < 1e-6f || (l1 - (e + g - l1)) < 1e-6f) {
            tangent[i] = {ST_FRAC_1_SQRT_2, ST_FRAC_1_SQRT_2};
        } else {
            tangent[i] = {tx / m, ty / m};
        }
    }

    // 5. Line integral convolution
    const float len = 1.5f + std::clamp(spec.stylization, 0.1f, 10.0f) * 2.0f;
    const float h = std::max(1.0f, len / 10.0f);
    const int steps = (int)std::ceil(len / h);
    std::vector<float> col((size_t)W * H * 4, 0.0f);
    std::vector<float> bristle((size_t)W * H, 0.0f);

    auto sampleBilin = [&](float x, float y, float acc[4], float k) {
        x = std::clamp(x, 0.0f, (float)(W - 1));
        y = std::clamp(y, 0.0f, (float)(H - 1));
        const int x0 = (int)x, y0 = (int)y;
        const int x1 = std::min(W - 1, x0 + 1), y1 = std::min(H - 1, y0 + 1);
        const float ax = x - (float)x0, ay = y - (float)y0;
        const float w00 = (1.0f - ax) * (1.0f - ay) * k;
        const float w10 = ax * (1.0f - ay) * k;
        const float w01 = (1.0f - ax) * ay * k;
        const float w11 = ax * ay * k;
        const float* p00 = &p[((size_t)y0 * W + x0) * 4];
        const float* p10 = &p[((size_t)y0 * W + x1) * 4];
        const float* p01 = &p[((size_t)y1 * W + x0) * 4];
        const float* p11 = &p[((size_t)y1 * W + x1) * 4];
        for (int c = 0; c < 4; ++c) acc[c] += p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11;
    };

    stParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float acc[4] = {0, 0, 0, 0};
            float wsum = 1.0f;
            float nsum = fxHash01(x, y, 71u, 0u);
            sampleBilin((float)x, (float)y, acc, 1.0f);
            for (float dir : {1.0f, -1.0f}) {
                float qx = (float)x, qy = (float)y;
                float pxDir = 0.0f, pyDir = 0.0f;
                for (int k = 1; k <= steps; ++k) {
                    const size_t ti = (size_t)oilRoundIndex(qy, H) * W + oilRoundIndex(qx, W);
                    float tx = tangent[ti].first, ty = tangent[ti].second;
                    if (k == 1) { tx *= dir; ty *= dir; }
                    else if (tx * pxDir + ty * pyDir < 0.0f) { tx = -tx; ty = -ty; }
                    pxDir = tx; pyDir = ty;
                    qx += tx * h; qy += ty * h;
                    const float wk = 1.0f - (float)k / (float)(steps + 1);
                    sampleBilin(qx, qy, acc, wk);
                    wsum += wk;
                    nsum += wk * fxHash01(fxOilRoundI32(qx), fxOilRoundI32(qy), 71u, 0u);
                }
            }
            const size_t o = ((size_t)y * W + x) * 4;
            for (int c = 0; c < 4; ++c) col[o + c] = acc[c] / wsum;
            bristle[(size_t)y * W + x] = nsum / wsum - 0.5f;
        }
    });

    // 6. Relief lighting
    const float ar = spec.angle * ST_PI / 180.0f;
    const float elev = 45.0f * ST_PI / 180.0f;
    const float light[3] = {std::cos(ar) * std::cos(elev), -std::sin(ar) * std::cos(elev), std::sin(elev)};
    const float hm = std::sqrt(light[0] * light[0] + light[1] * light[1] + (light[2] + 1.0f) * (light[2] + 1.0f));
    const float halfV[3] = {light[0] / hm, light[1] / hm, (light[2] + 1.0f) / hm};
    const float amp = std::clamp(spec.bristleDetail, 0.0f, 10.0f) / 10.0f;
    const float shine = std::clamp(spec.shine, 0.0f, 10.0f) / 10.0f;
    const float flatSpec = std::pow(halfV[2], 40.0f);

    auto heightAt = [&](int rx, int ry) {
        const size_t o = ((size_t)ry * W + rx) * 4;
        const float l = (col[o] + col[o + 1] + col[o + 2]) / 3.0f;
        return l * 2.0f + bristle[(size_t)ry * W + rx] * amp * 6.0f;
    };

    stParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const size_t o = ((size_t)y * W + x) * 4;
            float px[4]; std::memcpy(px, &col[o], 16);
            if (px[3] > 1e-7f) { px[0] /= px[3]; px[1] /= px[3]; px[2] /= px[3]; }
            else { px[0] = px[1] = px[2] = 0.0f; }
            px[3] = orig.px[o + 3];
            if (spec.lighting) {
                const float hx = heightAt(std::min(W - 1, x + 1), y) - heightAt(std::max(0, x - 1), y);
                const float hy = heightAt(x, std::min(H - 1, y + 1)) - heightAt(x, std::max(0, y - 1));
                const float nv[3] = {-hx * 0.5f, -hy * 0.5f, 1.0f};
                const float m = std::sqrt(nv[0] * nv[0] + nv[1] * nv[1] + 1.0f);
                const float ndl = (nv[0] * light[0] + nv[1] * light[1] + nv[2] * light[2]) / m;
                const float ndh = std::max(0.0f, (nv[0] * halfV[0] + nv[1] * halfV[1] + nv[2] * halfV[2]) / m);
                const float shade = 1.0f + (ndl - light[2]) * 1.2f;
                const float specV = shine * std::max(0.0f, std::pow(ndh, 40.0f) - flatSpec) * 0.8f;
                for (int c = 0; c < 3; ++c) px[c] = std::clamp(px[c] * shade + specV, 0.0f, 1.0f);
            }
            std::memcpy(w.at(x, y), px, 16);
        }
    });
}

// ===========================================================================
// Tiles (crates/algo/src/stylize2.rs tiles)
// ===========================================================================

// after PhotoCraft (crates/algo/src/stylize2.rs tiles)
void fxTiles(Work& w, FxBox b, int count, float maxOffset, int fillMode, uint32_t seed, const uint8_t fg[3], const uint8_t bg[3]) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    const int bw = std::max(1, b.x1 - b.x0), bh = std::max(1, b.y1 - b.y0);
    const float ts = std::max(1.0f, (float)std::min(bw, bh) / (float)std::clamp(count, 1, 99));
    const float m = std::clamp(maxOffset, 0.0f, 99.0f) / 100.0f * ts;
    const float fgc[4] = {fg[0] / 255.0f, fg[1] / 255.0f, fg[2] / 255.0f, 1.0f};
    const float bgc[4] = {bg[0] / 255.0f, bg[1] / 255.0f, bg[2] / 255.0f, 1.0f};

    auto tileOff = [&](int gx, int gy, float& ox, float& oy) {
        ox = (fxHash01(gx, gy, 31u, seed) * 2.0f - 1.0f) * m;
        oy = (fxHash01(gx, gy, 32u, seed) * 2.0f - 1.0f) * m;
    };

    stParallelRows(H, [&](int y) {
        if (y < b.y0 || y >= b.y1) return;
        const float fy = (float)y + 0.5f - (float)b.y0;
        const int gy = (int)std::floor(fy / ts);
        for (int x = 0; x < W; ++x) {
            if (x < b.x0 || x >= b.x1) continue;
            const float fx = (float)x + 0.5f - (float)b.x0;
            const int gx = (int)std::floor(fx / ts);
            bool hit = false;
            int bestCy = -999999, bestCx = -999999;
            float hitOx = 0.0f, hitOy = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int cx = gx + dx, cy = gy + dy;
                    if (cx < 0 || cy < 0 || (float)cx * ts >= (float)bw || (float)cy * ts >= (float)bh) continue;
                    float ox, oy; tileOff(cx, cy, ox, oy);
                    const float u = fx - ox - (float)cx * ts;
                    const float v = fy - oy - (float)cy * ts;
                    if (u >= 0.0f && v >= 0.0f && u < ts && v < ts) {
                        if (!hit || cy > bestCy || (cy == bestCy && cx > bestCx)) {
                            hit = true; bestCy = cy; bestCx = cx; hitOx = ox; hitOy = oy;
                        }
                    }
                }
            }
            float* px = w.at(x, y);
            if (hit) {
                const int sx = std::clamp((int)std::floor((float)x + 0.5f - hitOx), b.x0, b.x1 - 1);
                const int sy = std::clamp((int)std::floor((float)y + 0.5f - hitOy), b.y0, b.y1 - 1);
                readPxClamped(src, sx, sy, px);
            } else {
                if (fillMode == FX_TILE_BG) std::memcpy(px, bgc, 16);
                else if (fillMode == FX_TILE_FG) std::memcpy(px, fgc, 16);
                else if (fillMode == FX_TILE_INVERSE) {
                    for (int c = 0; c < 3; ++c) px[c] = 1.0f - px[c];
                }
            }
        }
    });
}

// ===========================================================================
// Trace Contour (crates/algo/src/stylize2.rs trace_contour)
// ===========================================================================

// after PhotoCraft (crates/algo/src/stylize2.rs trace_contour)
void fxTraceContour(Work& w, float level, bool upper) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    const float t = std::clamp(level, 0.0f, 255.0f) / 255.0f;

    auto atC = [&](int x, int y, int c) {
        const int cx = std::clamp(x, 0, W - 1);
        const int cy = std::clamp(y, 0, H - 1);
        return src.px[((size_t)cy * W + cx) * 4 + c];
    };

    stParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float* px = w.at(x, y);
            for (int c = 0; c < 3; ++c) {
                const bool me = atC(x, y, c) > t;
                const bool cross =
                    ((atC(x + 1, y, c) > t) != me) ||
                    ((atC(x - 1, y, c) > t) != me) ||
                    ((atC(x, y + 1, c) > t) != me) ||
                    ((atC(x, y - 1, c) > t) != me);
                px[c] = (me == upper && cross) ? 0.0f : 1.0f;
            }
        }
    });
}

// ===========================================================================
// Wind (crates/algo/src/stylize2.rs & stylize2/wind.rs)
// ===========================================================================

static inline int windReach(int method) {
    if (method == FX_WIND_BLAST) return 40;
    if (method == FX_WIND_STAGGER) return 12;
    return 16;
}

// after PhotoCraft (crates/algo/src/stylize2.rs wind_direct)
void fxWindDirect(Work& w, int method, bool fromRight, uint32_t seed) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    const int lmax = windReach(method);
    const int d = fromRight ? -1 : 1;
    const float strength = method == FX_WIND_BLAST ? 8.0f : 4.0f;

    stParallelRows(H, [&](int y) {
        float tmp[4], tmp2[4];
        for (int x = 0; x < W; ++x) {
            float* px = w.at(x, y);
            if (method == FX_WIND_STAGGER) {
                const int segLen = 8 + (int)(fxHash01(0, y, 41u, seed) * 32.0f);
                const int phase = (int)(fxHash01(1, y, 42u, seed) * (float)segLen);
                const int seg = divEuclid(x * d + phase, segLen);
                const float h = fxHash01(seg, y, 43u, seed);
                const int shift = (int)(h * h * (float)lmax);
                readPxClamped(src, x - d * shift, y, px);
                continue;
            }
            float bestW = 0.0f;
            int bestS = x;
            for (int k = 1; k <= lmax; ++k) {
                const int s = x - d * k;
                const float hv = fxHash01(s, y, 44u, seed);
                const float len = std::max(1.0f, hv * hv * (float)lmax);
                if ((float)k > len) continue;
                readPxClamped(src, s, y, tmp);
                readPxClamped(src, s - d, y, tmp2);
                const float edge = std::min(1.0f, std::fabs(fxLuma(tmp) - fxLuma(tmp2)) * strength);
                const float wgt = edge * (1.0f - (float)k / (len + 1.0f));
                if (wgt > bestW) { bestW = wgt; bestS = s; }
            }
            if (bestW > 0.0f) {
                readPxClamped(src, bestS, y, tmp);
                for (int c = 0; c < 4; ++c) px[c] += (tmp[c] - px[c]) * bestW;
            }
        }
    });
}

// Fast scatter streaks matching wind_direct bit-for-bit.
// after PhotoCraft (crates/algo/src/stylize2/wind.rs streaks)
void fxWind(Work& w, int method, bool fromRight, uint32_t seed) {
    if (w.w <= 0 || w.h <= 0) return;
    if (method == FX_WIND_STAGGER || w.w > 1048576) {
        fxWindDirect(w, method, fromRight, seed);
        return;
    }
    const Work src = w;
    const int W = w.w, H = w.h;
    const int lmax = windReach(method);
    const int d = fromRight ? -1 : 1;
    const int start = fromRight ? (W + lmax - 1) : -lmax;
    const int sources = W + lmax;
    const float strength = method == FX_WIND_BLAST ? 8.0f : 4.0f;

    stParallelRows(H, [&](int y) {
        std::vector<std::pair<float, int>> best((size_t)W, {0.0f, lmax + 1});
        float tmp[4];
        readPxClamped(src, start - d, y, tmp);
        float prev = fxLuma(tmp);
        for (int step = 0; step < sources; ++step) {
            const int s = start + d * step;
            readPxClamped(src, s, y, tmp);
            const float lum = fxLuma(tmp);
            const float edge = std::min(1.0f, std::fabs(lum - prev) * strength);
            prev = lum;
            if (edge <= 0.0f) continue;
            const float hv = fxHash01(s, y, 44u, seed);
            const float len = std::max(1.0f, hv * hv * (float)lmax);
            const int kMax = std::min(lmax, (int)std::floor(len));
            for (int k = 1; k <= kMax; ++k) {
                const int x = s + d * k;
                if (x < 0 || x >= W) continue;
                const float weight = edge * (1.0f - (float)k / (len + 1.0f));
                auto& hit = best[(size_t)x];
                if (weight > hit.first || (weight == hit.first && k < hit.second)) {
                    hit = {weight, k};
                }
            }
        }
        for (int x = 0; x < W; ++x) {
            const float weight = best[(size_t)x].first;
            if (weight > 0.0f) {
                const int sx = x - d * best[(size_t)x].second;
                readPxClamped(src, sx, y, tmp);
                float* px = w.at(x, y);
                for (int c = 0; c < 4; ++c) px[c] += (tmp[c] - px[c]) * weight;
            }
        }
    });
}
