// Chimera - Select menu algorithms and helpers, after PhotoCraft
// (crates/algo/src/selection.rs, segment/focus.rs, segment/sky.rs,
// crates/engine/src/cmd/selection_cmds.rs, smartselect_cmds.rs, select_extra_cmds.rs).
#include "menu_select.h"
#include "vector_trace.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>
#include <queue>
#include <unordered_set>

namespace MenuSelect {

static constexpr float kPi = 3.14159265358979323846f;

const char* colorRangePresetName(int preset) {
    static const char* kNames[] = {
        "Sampled Colors", "Reds", "Yellows", "Greens", "Cyans", "Blues", "Magentas",
        "Highlights", "Midtones", "Shadows", "Skin Tones", "Out of Gamut"
    };
    return (preset >= 0 && preset < CR_COUNT) ? kNames[preset] : "Sampled Colors";
}

static inline float smoothstep(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline float luma601(float r, float g, float b) {
    return 0.299f * r + 0.587f * g + 0.114f * b;
}

static void rgbToHsv(float r, float g, float b, float& h, float& s, float& v) {
    float mx = std::max({r, g, b});
    float mn = std::min({r, g, b});
    float d = mx - mn;
    v = mx;
    s = (mx > 1e-6f) ? (d / mx) : 0.0f;
    if (d < 1e-6f) { h = 0.0f; return; }
    if (mx == r) h = 60.0f * std::fmod(((g - b) / d + 6.0f), 6.0f);
    else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
    else h = 60.0f * ((r - g) / d + 4.0f);
}

// after PhotoCraft (crates/algo/src/matting.rs box_mean)
static std::vector<float> boxMean(const std::vector<float>& src, int w, int h, int r) {
    std::vector<float> tmp((size_t)w * h, 0.0f);
    std::vector<double> pre((size_t)std::max(w, h) + 1, 0.0);
    for (int y = 0; y < h; ++y) {
        pre[0] = 0.0;
        for (int x = 0; x < w; ++x) pre[x + 1] = pre[x] + src[(size_t)y * w + x];
        for (int x = 0; x < w; ++x) {
            int lo = std::max(0, x - r), hi = std::min(w, x + r + 1);
            tmp[(size_t)y * w + x] = (float)((pre[hi] - pre[lo]) / (double)(hi - lo));
        }
    }
    std::vector<float> out((size_t)w * h, 0.0f);
    std::vector<double> col((size_t)(h + 1) * w, 0.0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) col[(size_t)(y + 1) * w + x] = col[(size_t)y * w + x] + tmp[(size_t)y * w + x];
    }
    for (int y = 0; y < h; ++y) {
        int lo = std::max(0, y - r), hi = std::min(h, y + r + 1);
        double inv = 1.0 / (double)(hi - lo);
        for (int x = 0; x < w; ++x)
            out[(size_t)y * w + x] = (float)((col[(size_t)hi * w + x] - col[(size_t)lo * w + x]) * inv);
    }
    return out;
}

// after PhotoCraft (crates/algo/src/matting.rs guided_filter_gray)
static std::vector<float> guidedFilterGray(const std::vector<float>& guide, const std::vector<float>& p,
                                           int w, int h, int r, float eps) {
    size_t n = (size_t)w * h;
    auto mi = boxMean(guide, w, h, r);
    auto mp = boxMean(p, w, h, r);
    std::vector<float> ip(n), ii(n);
    for (size_t i = 0; i < n; ++i) { ip[i] = guide[i] * p[i]; ii[i] = guide[i] * guide[i]; }
    auto mip = boxMean(ip, w, h, r);
    auto mii = boxMean(ii, w, h, r);
    std::vector<float> a(n), b(n);
    for (size_t i = 0; i < n; ++i) {
        float var = mii[i] - mi[i] * mi[i];
        float cov = mip[i] - mi[i] * mp[i];
        a[i] = cov / (var + eps);
        b[i] = mp[i] - a[i] * mi[i];
    }
    auto ma = boxMean(a, w, h, r);
    auto mb = boxMean(b, w, h, r);
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) out[i] = ma[i] * guide[i] + mb[i];
    return out;
}

// after PhotoCraft (crates/algo/src/matting.rs guided_filter_color)
static std::vector<float> guidedFilterColor(const std::vector<float>& rCh, const std::vector<float>& gCh,
                                            const std::vector<float>& bCh, const std::vector<float>& p,
                                            int w, int h, int r, float eps) {
    size_t n = (size_t)w * h;
    const std::vector<float>* ch[3] = {&rCh, &gCh, &bCh};
    std::vector<float> m[3], mip[3];
    for (int c = 0; c < 3; ++c) {
        m[c] = boxMean(*ch[c], w, h, r);
        std::vector<float> prod(n);
        for (size_t i = 0; i < n; ++i) prod[i] = (*ch[c])[i] * p[i];
        mip[c] = boxMean(prod, w, h, r);
    }
    auto mp = boxMean(p, w, h, r);
    static const int pairs[6][2] = {{0, 0}, {0, 1}, {0, 2}, {1, 1}, {1, 2}, {2, 2}};
    std::vector<float> mii[6];
    for (int k = 0; k < 6; ++k) {
        std::vector<float> prod(n);
        const auto& ca = *ch[pairs[k][0]];
        const auto& cb = *ch[pairs[k][1]];
        for (size_t i = 0; i < n; ++i) prod[i] = ca[i] * cb[i];
        mii[k] = boxMean(prod, w, h, r);
    }
    std::vector<float> av[3] = {std::vector<float>(n), std::vector<float>(n), std::vector<float>(n)};
    std::vector<float> bv(n);
    double e = eps;
    for (size_t i = 0; i < n; ++i) {
        double mu0 = m[0][i], mu1 = m[1][i], mu2 = m[2][i];
        double rr = mii[0][i] - mu0 * mu0 + e;
        double rg = mii[1][i] - mu0 * mu1;
        double rb = mii[2][i] - mu0 * mu2;
        double gg = mii[3][i] - mu1 * mu1 + e;
        double gb = mii[4][i] - mu1 * mu2;
        double bb = mii[5][i] - mu2 * mu2 + e;
        double c0 = mip[0][i] - mu0 * mp[i];
        double c1 = mip[1][i] - mu1 * mp[i];
        double c2 = mip[2][i] - mu2 * mp[i];
        double i00 = gg * bb - gb * gb;
        double i01 = gb * rb - rg * bb;
        double i02 = rg * gb - gg * rb;
        double i11 = rr * bb - rb * rb;
        double i12 = rb * rg - rr * gb;
        double i22 = rr * gg - rg * rg;
        double det = rr * i00 + rg * i01 + rb * i02;
        double a0 = 0, a1 = 0, a2 = 0;
        if (std::abs(det) > 1e-30) {
            a0 = (i00 * c0 + i01 * c1 + i02 * c2) / det;
            a1 = (i01 * c0 + i11 * c1 + i12 * c2) / det;
            a2 = (i02 * c0 + i12 * c1 + i22 * c2) / det;
        }
        av[0][i] = (float)a0; av[1][i] = (float)a1; av[2][i] = (float)a2;
        bv[i] = (float)(mp[i] - a0 * mu0 - a1 * mu1 - a2 * mu2);
    }
    auto ma0 = boxMean(av[0], w, h, r);
    auto ma1 = boxMean(av[1], w, h, r);
    auto ma2 = boxMean(av[2], w, h, r);
    auto mb = boxMean(bv, w, h, r);
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i)
        out[i] = ma0[i] * rCh[i] + ma1[i] * gCh[i] + ma2[i] * bCh[i] + mb[i];
    return out;
}

// ---------- Color Range (after PhotoCraft crates/algo/src/selection.rs) ----------

std::vector<uint8_t> computeColorRange(const Image& img, const ColorRangeOpts& opts) {
    int w = img.w, h = img.h;
    std::vector<uint8_t> mask((size_t)w * h, 0);
    if (w <= 0 || h <= 0) return mask;

    float fuzz = std::max(0.0f, opts.fuzziness) + 1.0f;
    float locRad = opts.localized ? std::max(1.0f, (std::clamp(opts.rangePct, 0.0f, 100.0f) / 100.0f) * (float)std::max(w, h)) : 0.0f;

    float tonalLo = opts.tonalLo, tonalHi = opts.tonalHi;
    if (opts.preset == CR_SHADOWS) { tonalLo = 0.0f; tonalHi = std::clamp(opts.tonalHi, 0.0f, 255.0f); }
    else if (opts.preset == CR_HIGHLIGHTS) { tonalLo = std::clamp(opts.tonalLo, 0.0f, 255.0f); tonalHi = 255.0f; }
    float tonalFuzz = std::clamp(opts.fuzziness, 0.0f, 100.0f) / 100.0f * 255.0f;

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = img.at(x, y);
            float k = 0.0f;
            if (p[3] > 0) {
                float r = p[0] / 255.0f, g = p[1] / 255.0f, b = p[2] / 255.0f;
                switch (opts.preset) {
                case CR_SAMPLED: {
                    float d = std::max({std::abs(r - opts.sampleRgb[0]),
                                        std::abs(g - opts.sampleRgb[1]),
                                        std::abs(b - opts.sampleRgb[2])}) * 255.0f;
                    k = std::clamp(1.0f - d / fuzz, 0.0f, 1.0f);
                    if (opts.localized) {
                        float dist = std::hypot((float)x - opts.sampleX, (float)y - opts.sampleY);
                        k *= std::clamp(1.0f - dist / locRad, 0.0f, 1.0f);
                    }
                    break;
                }
                case CR_REDS: case CR_YELLOWS: case CR_GREENS:
                case CR_CYANS: case CR_BLUES: case CR_MAGENTAS: {
                    static const float centers[6] = {0.0f, 60.0f, 120.0f, 180.0f, 240.0f, 300.0f};
                    float center = centers[opts.preset - CR_REDS];
                    float hh, ss, vv;
                    rgbToHsv(r, g, b, hh, ss, vv);
                    float dh = std::abs(hh - center);
                    if (dh > 180.0f) dh = 360.0f - dh;
                    // Pure sector width 30 deg full, tapering to 60 deg
                    float hw = std::clamp(1.0f - std::max(0.0f, dh - 30.0f) / 30.0f, 0.0f, 1.0f);
                    k = hw * ss;
                    break;
                }
                case CR_HIGHLIGHTS: case CR_MIDTONES: case CR_SHADOWS: {
                    float lum = luma601(r, g, b) * 255.0f;
                    if (lum >= tonalLo && lum <= tonalHi) k = 1.0f;
                    else if (tonalFuzz > 0.0f) {
                        float d = (lum < tonalLo) ? (tonalLo - lum) : (lum - tonalHi);
                        k = std::clamp(1.0f - d / tonalFuzz, 0.0f, 1.0f);
                    }
                    break;
                }
                case CR_SKIN_TONES: {
                    // Skin chroma cluster in YCbCr (Cb ~ 77..127, Cr ~ 133..173)
                    float cb = 128.0f - 0.168736f * p[0] - 0.331264f * p[1] + 0.5f * p[2];
                    float cr = 128.0f + 0.5f * p[0] - 0.418688f * p[1] - 0.081312f * p[2];
                    float dcb = std::max(0.0f, std::max(85.0f - cb, cb - 125.0f));
                    float dcr = std::max(0.0f, std::max(135.0f - cr, cr - 172.0f));
                    float dist = std::hypot(dcb, dcr);
                    float scale = std::max(4.0f, opts.fuzziness * 0.45f);
                    k = std::clamp(1.0f - dist / scale, 0.0f, 1.0f) * smoothstep(0.10f, 0.22f, luma601(r, g, b));
                    break;
                }
                case CR_OUT_OF_GAMUT: {
                    // Approximate SWOP CMYK gamut boundary: highly saturated blues, greens, cyans, bright oranges
                    float hh, ss, vv;
                    rgbToHsv(r, g, b, hh, ss, vv);
                    float limit = 0.72f;
                    if (hh > 80.0f && hh < 260.0f) limit = 0.58f; // greens/cyans/blues compress most in CMYK
                    float excess = ss * vv - limit;
                    k = std::clamp(excess * 5.0f, 0.0f, 1.0f);
                    break;
                }
                default: break;
                }
            }
            if (opts.invert) k = 1.0f - k;
            mask[(size_t)y * w + x] = to8(k);
        }
    }
    return mask;
}

// ---------- Focus Area (after PhotoCraft crates/algo/src/segment/focus.rs) ----------

std::vector<uint8_t> computeFocusArea(const Image& img, float inFocusRange, float noiseLevel) {
    int fw = img.w, fh = img.h;
    std::vector<uint8_t> out((size_t)fw * fh, 0);
    if (fw < 4 || fh < 4) return out;

    // Work at capped resolution (~250k px for fast interactive slider preview)
    int step = 1;
    while ((size_t)(fw / step) * (fh / step) > 250000) ++step;
    int w = std::max(4, fw / step), h = std::max(4, fh / step);
    size_t n = (size_t)w * h;

    std::vector<float> rCh(n), gCh(n), bCh(n), yCh(n);
    for (int y = 0; y < h; ++y) {
        int sy = std::min(fh - 1, y * step + step / 2);
        for (int x = 0; x < w; ++x) {
            int sx = std::min(fw - 1, x * step + step / 2);
            const uint8_t* p = img.at(sx, sy);
            size_t i = (size_t)y * w + x;
            rCh[i] = p[0] / 255.0f;
            gCh[i] = p[1] / 255.0f;
            bCh[i] = p[2] / 255.0f;
            yCh[i] = luma601(rCh[i], gCh[i], bCh[i]);
        }
    }

    // Modified Laplacian (Nayar & Nakagawa, PAMI 1994)
    std::vector<float> lap(n, 0.0f);
    for (int y = 0; y < h; ++y) {
        int ym = std::max(0, y - 1), yp = std::min(h - 1, y + 1);
        for (int x = 0; x < w; ++x) {
            int xm = std::max(0, x - 1), xp = std::min(w - 1, x + 1);
            float c = yCh[(size_t)y * w + x];
            lap[(size_t)y * w + x] =
                std::abs(2.0f * c - yCh[(size_t)y * w + xm] - yCh[(size_t)y * w + xp]) +
                std::abs(2.0f * c - yCh[(size_t)ym * w + x] - yCh[(size_t)yp * w + x]);
        }
    }

    int rad = std::max(3, std::min(w, h) / 60);
    std::vector<float> e = boxMean(lap, w, h, rad);
    std::vector<float> sorted = e;
    size_t k99 = std::min(sorted.size() - 1, (size_t)((float)sorted.size() * 0.99f));
    std::nth_element(sorted.begin(), sorted.begin() + k99, sorted.end());
    float p99 = std::max(1e-6f, sorted[k99]);
    float floorVal = std::clamp(noiseLevel, 0.0f, 1.0f) * 0.5f;
    float denom = std::max(1e-3f, 1.0f - floorVal);

    float rangeClamped = std::clamp(inFocusRange, 0.0f, 1.0f);
    float thresh = 0.05f + 0.9f * (1.0f - rangeClamped) * (1.0f - rangeClamped);
    std::vector<float> bin(n);
    for (size_t i = 0; i < n; ++i) {
        float sharp = std::max(0.0f, std::min(1.0f, e[i] / p99) - floorVal) / denom;
        bin[i] = (sharp >= thresh) ? 1.0f : 0.0f;
    }

    int gfRad = std::max(2, std::min(w, h) / 50);
    std::vector<float> smooth = guidedFilterColor(rCh, gCh, bCh, bin, w, h, gfRad, 1e-2f);

    // Bilinear upsample + steepen transition
    float st = (float)step;
    for (int y = 0; y < fh; ++y) {
        float fy = std::clamp(((float)y + 0.5f) / st - 0.5f, 0.0f, (float)(h - 1));
        int y0 = (int)std::floor(fy), y1 = std::min(h - 1, y0 + 1);
        float ty = fy - y0;
        for (int x = 0; x < fw; ++x) {
            float fx = std::clamp(((float)x + 0.5f) / st - 0.5f, 0.0f, (float)(w - 1));
            int x0 = (int)std::floor(fx), x1 = std::min(w - 1, x0 + 1);
            float tx = fx - x0;
            float top = smooth[(size_t)y0 * w + x0] * (1.0f - tx) + smooth[(size_t)y0 * w + x1] * tx;
            float bot = smooth[(size_t)y1 * w + x0] * (1.0f - tx) + smooth[(size_t)y1 * w + x1] * tx;
            float v = top * (1.0f - ty) + bot * ty;
            out[(size_t)y * fw + x] = to8((v - 0.5f) * 3.0f + 0.5f);
        }
    }
    return out;
}

// ---------- Select > Sky (after PhotoCraft crates/algo/src/segment/sky.rs) ----------

static float skyColorPrior(float r, float g, float b) {
    float y = luma601(r, g, b);
    float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    float sat = (mx > 1e-4f) ? (mx - mn) / mx : 0.0f;
    float blue = smoothstep(0.02f, 0.12f, b - r) * smoothstep(-0.12f, 0.0f, b - g) * smoothstep(0.18f, 0.4f, y);
    float white = smoothstep(0.5f, 0.75f, y) * (1.0f - smoothstep(0.12f, 0.3f, sat));
    float warm = 0.6f * smoothstep(0.55f, 0.8f, y) * smoothstep(0.0f, 0.1f, r - b) * (1.0f - smoothstep(0.05f, 0.25f, g - b - 0.2f));
    return std::max({blue, white, warm});
}

std::vector<uint8_t> computeSelectSky(const Image& img, float threshold, float softness) {
    int fw = img.w, fh = img.h;
    std::vector<uint8_t> out((size_t)fw * fh, 0);
    if (fw < 4 || fh < 4) return out;

    int step = 1;
    while ((size_t)(fw / step) * (fh / step) > 160000) ++step;
    int w = std::max(4, fw / step), h = std::max(4, fh / step);
    size_t n = (size_t)w * h;

    std::vector<float> rCh(n), gCh(n), bCh(n), yCh(n);
    for (int y = 0; y < h; ++y) {
        int sy = std::min(fh - 1, y * step + step / 2);
        for (int x = 0; x < w; ++x) {
            int sx = std::min(fw - 1, x * step + step / 2);
            const uint8_t* p = img.at(sx, sy);
            size_t i = (size_t)y * w + x;
            rCh[i] = p[0] / 255.0f; gCh[i] = p[1] / 255.0f; bCh[i] = p[2] / 255.0f;
            yCh[i] = luma601(rCh[i], gCh[i], bCh[i]);
        }
    }

    auto yAt = [&](int x, int y) {
        x = std::clamp(x, 0, w - 1); y = std::clamp(y, 0, h - 1);
        return yCh[(size_t)y * w + x];
    };
    std::vector<float> grad(n);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float gx = (yAt(x + 1, y - 1) + 2 * yAt(x + 1, y) + yAt(x + 1, y + 1)) -
                       (yAt(x - 1, y - 1) + 2 * yAt(x - 1, y) + yAt(x - 1, y + 1));
            float gy = (yAt(x - 1, y + 1) + 2 * yAt(x, y + 1) + yAt(x + 1, y + 1)) -
                       (yAt(x - 1, y - 1) + 2 * yAt(x, y - 1) + yAt(x + 1, y - 1));
            grad[(size_t)y * w + x] = std::hypot(gx, gy) / 8.0f;
        }
    }
    std::vector<float> tex = boxMean(grad, w, h, 2);
    std::vector<float> like(n);
    for (size_t i = 0; i < n; ++i)
        like[i] = skyColorPrior(rCh[i], gCh[i], bCh[i]) * (1.0f - smoothstep(0.015f, 0.07f, tex[i]));

    float t = 0.12f + 0.6f * (std::clamp(threshold, 0.0f, 100.0f) / 100.0f);
    int top = std::max(1, h / 40);
    std::vector<uint8_t> mask(n, 0);
    std::vector<size_t> stack;
    for (int y = 0; y < top; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t i = (size_t)y * w + x;
            if (like[i] > t) { mask[i] = 1; stack.push_back(i); }
        }
    }
    if (stack.empty()) return out;

    const float maxStep = 0.12f;
    while (!stack.empty()) {
        size_t i = stack.back(); stack.pop_back();
        int x = (int)(i % w), y = (int)(i / w);
        const int nx[4] = {x - 1, x + 1, x, x};
        const int ny[4] = {y, y, y - 1, y + 1};
        for (int k = 0; k < 4; ++k) {
            if (nx[k] < 0 || nx[k] >= w || ny[k] < 0 || ny[k] >= h) continue;
            size_t j = (size_t)ny[k] * w + nx[k];
            if (mask[j] || like[j] <= t) continue;
            float dr = rCh[i] - rCh[j], dg = gCh[i] - gCh[j], db = bCh[i] - bCh[j];
            if (std::sqrt(dr * dr + dg * dg + db * db) < maxStep) {
                mask[j] = 1;
                stack.push_back(j);
            }
        }
    }

    // Refine with luminance guided filter
    std::vector<float> mf(n);
    for (size_t i = 0; i < n; ++i) mf[i] = mask[i] ? 1.0f : 0.0f;
    int gfRad = std::max(2, (int)std::round(2.0f + std::clamp(softness, 0.0f, 100.0f) * 0.06f));
    std::vector<float> refined = guidedFilterGray(yCh, mf, w, h, gfRad, 1e-3f);

    float st = (float)step;
    for (int y = 0; y < fh; ++y) {
        float fy = std::clamp(((float)y + 0.5f) / st - 0.5f, 0.0f, (float)(h - 1));
        int y0 = (int)std::floor(fy), y1 = std::min(h - 1, y0 + 1);
        float ty = fy - y0;
        for (int x = 0; x < fw; ++x) {
            float fx = std::clamp(((float)x + 0.5f) / st - 0.5f, 0.0f, (float)(w - 1));
            int x0 = (int)std::floor(fx), x1 = std::min(w - 1, x0 + 1);
            float tx = fx - x0;
            float topV = refined[(size_t)y0 * w + x0] * (1.0f - tx) + refined[(size_t)y0 * w + x1] * tx;
            float botV = refined[(size_t)y1 * w + x0] * (1.0f - tx) + refined[(size_t)y1 * w + x1] * tx;
            out[(size_t)y * fw + x] = to8(topV * (1.0f - ty) + botV * ty);
        }
    }
    return out;
}

// ---------- Grow / Similar (after PhotoCraft selection_cmds.rs grow_similar) ----------

bool growOrSimilarSelection(const Image& img, std::vector<uint8_t>& sel, int tolerance, bool contiguous) {
    int w = img.w, h = img.h;
    if (w <= 0 || h <= 0 || sel.size() != (size_t)w * h) return false;
    int tol = std::clamp(tolerance, 0, 255);

    // Build deduplicated 5-bit quantized color lookup of selected pixels
    // (fast O(1) color neighborhood check in 32x32x32 RGB cube + exact palette check)
    struct Rgb { uint8_t r, g, b; };
    std::vector<Rgb> palette;
    std::unordered_set<uint32_t> seen;
    for (size_t i = 0; i < sel.size(); ++i) {
        if (sel[i] < 128) continue;
        const uint8_t* p = &img.px[i * 4];
        uint32_t key = ((uint32_t)(p[0] >> 2) << 12) | ((uint32_t)(p[1] >> 2) << 6) | (uint32_t)(p[2] >> 2);
        if (seen.insert(key).second) palette.push_back({p[0], p[1], p[2]});
    }
    if (palette.empty()) return false;

    auto matches = [&](const uint8_t* p) {
        for (const auto& c : palette) {
            if (std::abs((int)p[0] - (int)c.r) <= tol &&
                std::abs((int)p[1] - (int)c.g) <= tol &&
                std::abs((int)p[2] - (int)c.b) <= tol)
                return true;
        }
        return false;
    };

    std::vector<uint8_t> out(sel.size(), 0);
    for (size_t i = 0; i < sel.size(); ++i) out[i] = (sel[i] >= 128) ? 255 : 0;

    if (contiguous) {
        std::vector<size_t> stack;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                size_t i = (size_t)y * w + x;
                if (!out[i]) continue;
                if ((x > 0 && !out[i - 1]) || (x + 1 < w && !out[i + 1]) ||
                    (y > 0 && !out[i - w]) || (y + 1 < h && !out[i + w]))
                    stack.push_back(i);
            }
        }
        while (!stack.empty()) {
            size_t i = stack.back(); stack.pop_back();
            int x = (int)(i % w), y = (int)(i / w);
            const int nx[4] = {x - 1, x + 1, x, x};
            const int ny[4] = {y, y, y - 1, y + 1};
            for (int k = 0; k < 4; ++k) {
                if (nx[k] < 0 || nx[k] >= w || ny[k] < 0 || ny[k] >= h) continue;
                size_t j = (size_t)ny[k] * w + nx[k];
                if (!out[j] && matches(&img.px[j * 4])) {
                    out[j] = 255;
                    stack.push_back(j);
                }
            }
        }
    } else {
        for (size_t i = 0; i < sel.size(); ++i) {
            if (!out[i] && matches(&img.px[i * 4])) out[i] = 255;
        }
    }
    sel = std::move(out);
    return true;
}

// ---------- Transform Selection ----------

bool transformSelectionMask(std::vector<uint8_t>& sel, int w, int h,
                            float scaleX, float scaleY, float angleDeg,
                            float tx, float ty, bool flipH, bool flipV) {
    if (w <= 0 || h <= 0 || sel.size() != (size_t)w * h) return false;
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (sel[(size_t)y * w + x] > 0) {
                x0 = std::min(x0, x); y0 = std::min(y0, y);
                x1 = std::max(x1, x); y1 = std::max(y1, y);
            }
    if (x1 < x0) return false;

    float cx = 0.5f * (float)(x0 + x1 + 1);
    float cy = 0.5f * (float)(y0 + y1 + 1);
    float sx = std::max(0.01f, std::abs(scaleX)) * (flipH ? -1.0f : 1.0f);
    float sy = std::max(0.01f, std::abs(scaleY)) * (flipV ? -1.0f : 1.0f);
    float rad = -angleDeg * kPi / 180.0f;
    float cs = std::cos(rad), sn = std::sin(rad);

    std::vector<uint8_t> out((size_t)w * h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float dx = ((float)x + 0.5f) - (cx + tx);
            float dy = ((float)y + 0.5f) - (cy + ty);
            float rx = (cs * dx - sn * dy) / sx + cx - 0.5f;
            float ry = (sn * dx + cs * dy) / sy + cy - 0.5f;
            int ix = (int)std::floor(rx), iy = (int)std::floor(ry);
            float fx = rx - ix, fy = ry - iy;
            auto sample = [&](int px, int py) -> float {
                if (px < 0 || py < 0 || px >= w || py >= h) return 0.0f;
                return sel[(size_t)py * w + px] / 255.0f;
            };
            float v = (sample(ix, iy) * (1 - fx) + sample(ix + 1, iy) * fx) * (1 - fy) +
                      (sample(ix, iy + 1) * (1 - fx) + sample(ix + 1, iy + 1) * fx) * fy;
            out[(size_t)y * w + x] = to8(v);
        }
    }
    sel = std::move(out);
    return true;
}

// ---------- Convert Selection to Shape (after PhotoCraft vector_cmds.rs selection_to_shape) ----------

bool convertSelectionToShape(Doc& d, const float color[3], double tolerance) {
    if (!d.hasSel() || d.w <= 0 || d.h <= 0 || d.sel.size() != (size_t)d.w * d.h) return false;
    std::vector<float> cov(d.sel.size());
    for (size_t i = 0; i < d.sel.size(); ++i) cov[i] = d.sel[i] / 255.0f;
    BezierPath bp = VectorTrace::traceMask(cov, d.w, d.h, 0.0f, std::clamp(tolerance, 0.5, 10.0));
    if (bp.empty()) return false;
    for (size_t i = 0; i < bp.size(); ++i) bp[i].op = (i == 0) ? PATH_COMBINE : PATH_JOIN;
    Shape sh;
    sh.kind = SHAPE_PATH;
    sh.path = std::move(bp);
    sh.fillOn = true;
    Fill fl;
    fl.kind = FILL_SOLID;
    fl.colour[0] = color[0]; fl.colour[1] = color[1]; fl.colour[2] = color[2];
    addShapeLayer(d, sh, fl);
    d.cur().name = "Selection Shape";
    return true;
}

// ---------- Save / Load Selection ----------

void applySelectionOp(std::vector<uint8_t>& dst, const std::vector<uint8_t>& src, SelectionOp op, bool invertSrc) {
    size_t n = src.size();
    if (dst.size() != n) dst.assign(n, 0);
    for (size_t i = 0; i < n; ++i) {
        uint8_t s = invertSrc ? (uint8_t)(255 - src[i]) : src[i];
        switch (op) {
        case SEL_NEW: dst[i] = s; break;
        case SEL_ADD: dst[i] = std::max(dst[i], s); break;
        case SEL_SUBTRACT: dst[i] = (dst[i] > s) ? (uint8_t)(dst[i] - s) : 0; break;
        case SEL_INTERSECT: dst[i] = std::min(dst[i], s); break;
        }
    }
    bool any = false;
    for (uint8_t v : dst) if (v > 0) { any = true; break; }
    if (!any) dst.clear();
}

bool saveSelectionToChannel(Doc& d, const std::string& name, int channelIdx, SelectionOp op) {
    if (!d.hasSel() || d.w <= 0 || d.h <= 0) return false;
    if (channelIdx >= 0 && channelIdx < (int)d.channels.size()) {
        AlphaChannel& ch = d.channels[channelIdx];
        if (ch.w != d.w || ch.h != d.h) { ch.w = d.w; ch.h = d.h; ch.px.assign((size_t)d.w * d.h, 0); }
        applySelectionOp(ch.px, d.sel, op, false);
        if (ch.px.empty()) ch.px.assign((size_t)d.w * d.h, 0);
        return true;
    }
    AlphaChannel ch;
    ch.name = name.empty() ? ("Alpha " + std::to_string(d.channels.size() + 1)) : name;
    ch.w = d.w; ch.h = d.h;
    ch.px = d.sel;
    d.channels.push_back(std::move(ch));
    return true;
}

bool loadSelectionFromSource(Doc& d, int sourceKind, int channelIdx, SelectionOp op, bool invert) {
    if (d.w <= 0 || d.h <= 0) return false;
    std::vector<uint8_t> src((size_t)d.w * d.h, 0);
    if (sourceKind == 0) {
        // Active layer transparency
        const Layer& l = d.cur();
        for (int y = 0; y < l.img.h; ++y) {
            int cy = l.y + y;
            if (cy < 0 || cy >= d.h) continue;
            for (int x = 0; x < l.img.w; ++x) {
                int cx = l.x + x;
                if (cx < 0 || cx >= d.w) continue;
                src[(size_t)cy * d.w + cx] = l.img.at(x, y)[3];
            }
        }
    } else if (sourceKind == 1) {
        // Active layer mask
        const Layer& l = d.cur();
        if (!l.hasMask) return false;
        for (int y = 0; y < l.img.h; ++y) {
            int cy = l.y + y;
            if (cy < 0 || cy >= d.h) continue;
            for (int x = 0; x < l.img.w; ++x) {
                int cx = l.x + x;
                if (cx < 0 || cx >= d.w) continue;
                src[(size_t)cy * d.w + cx] = l.mask[(size_t)y * l.img.w + x];
            }
        }
    } else if (sourceKind == 2) {
        if (channelIdx < 0 || channelIdx >= (int)d.channels.size()) return false;
        const auto& ch = d.channels[channelIdx];
        if (ch.w == d.w && ch.h == d.h && ch.px.size() == src.size()) src = ch.px;
        else {
            for (int y = 0; y < std::min(d.h, ch.h); ++y)
                for (int x = 0; x < std::min(d.w, ch.w); ++x)
                    src[(size_t)y * d.w + x] = ch.px[(size_t)y * ch.w + x];
        }
    } else return false;

    applySelectionOp(d.sel, src, op, invert);
    return true;
}

// ---------- Find Layers ----------

std::vector<int> findMatchingLayers(const Doc& d, const std::string& query, int kindFilter) {
    std::string qlow = query;
    for (char& c : qlow) c = (char)std::tolower((unsigned char)c);
    std::vector<int> out;
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        const Layer& l = d.layers[i];
        bool kindOk = true;
        if (kindFilter == 1) kindOk = !l.isAdjust() && !l.isFill() && !l.isShape() && !l.isText() && !l.isSmart;
        else if (kindFilter == 2) kindOk = l.isAdjust();
        else if (kindFilter == 3) kindOk = l.isText();
        else if (kindFilter == 4) kindOk = l.isShape();
        else if (kindFilter == 5) kindOk = l.isSmart;
        if (!kindOk) continue;
        if (!qlow.empty()) {
            std::string nlow = l.name;
            for (char& c : nlow) c = (char)std::tolower((unsigned char)c);
            if (nlow.find(qlow) == std::string::npos) continue;
        }
        out.push_back(i);
    }
    return out;
}

} // namespace MenuSelect
