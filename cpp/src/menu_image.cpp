// Chimera - Image menu commands and algorithms ported from PhotoCraft.
// after PhotoCraft (crates/algo/src/tone.rs, trap.rs, crates/engine/src/cmd/image_cmds.rs,
//                   adjust_cmds.rs, channel_cmds.rs, variables_cmds.rs, analysis_cmds.rs, extra_cmds.rs)
#include "menu_image.h"
#include "blend.h"
#include "adjust.h"
#include "menu_file.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sstream>

namespace MenuImage {

static constexpr double PI = 3.14159265358979323846;

const char* colorModeName(int mode) {
    switch (mode) {
        case MODE_RGB: return "RGB Color";
        case MODE_GRAYSCALE: return "Grayscale";
        case MODE_CMYK: return "CMYK Color";
        case MODE_LAB: return "Lab Color";
        case MODE_INDEXED: return "Indexed Color";
        case MODE_BITMAP: return "Bitmap";
        case MODE_DUOTONE: return "Duotone";
        case MODE_MULTICHANNEL: return "Multichannel";
        default: return "RGB Color";
    }
}

// =================================================================================================
// 1. Mode Conversions
// =================================================================================================

bool convertDocMode(Doc& d, int newMode, bool ditherBitmap) {
    d.colorMode = std::clamp(newMode, (int)MODE_RGB, (int)MODE_MULTICHANNEL);
    if (newMode == MODE_RGB || newMode == MODE_LAB || newMode == MODE_MULTICHANNEL) return true;
    for (Layer& l : d.layers) {
        if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) continue;
        if (newMode == MODE_GRAYSCALE) {
            for (size_t i = 0; i < l.img.px.size(); i += 4) {
                const uint8_t g = (uint8_t)std::clamp((int)std::lround(0.299f * l.img.px[i] + 0.587f * l.img.px[i + 1] + 0.114f * l.img.px[i + 2]), 0, 255);
                l.img.px[i] = l.img.px[i + 1] = l.img.px[i + 2] = g;
            }
        } else if (newMode == MODE_DUOTONE) {
            // Classic warm sepia duotone ramp
            for (size_t i = 0; i < l.img.px.size(); i += 4) {
                const float g = (0.299f * l.img.px[i] + 0.587f * l.img.px[i + 1] + 0.114f * l.img.px[i + 2]) / 255.0f;
                l.img.px[i + 0] = to8(std::pow(g, 0.85f));
                l.img.px[i + 1] = to8(std::pow(g, 1.00f));
                l.img.px[i + 2] = to8(std::pow(g, 1.25f) * 0.92f);
            }
        } else if (newMode == MODE_BITMAP) {
            std::vector<float> lum((size_t)l.img.w * l.img.h);
            for (size_t i = 0; i < lum.size(); ++i)
                lum[i] = (0.299f * l.img.px[i * 4] + 0.587f * l.img.px[i * 4 + 1] + 0.114f * l.img.px[i * 4 + 2]) / 255.0f;
            for (int y = 0; y < l.img.h; ++y) {
                for (int x = 0; x < l.img.w; ++x) {
                    const size_t idx = (size_t)y * l.img.w + x;
                    const float old = lum[idx];
                    const float nv = old >= 0.5f ? 1.0f : 0.0f;
                    const uint8_t b = nv > 0.5f ? 255 : 0;
                    uint8_t* p = l.img.at(x, y);
                    p[0] = p[1] = p[2] = b;
                    if (ditherBitmap) {
                        const float err = old - nv;
                        auto addE = [&](int nx, int ny, float w) {
                            if (nx >= 0 && ny >= 0 && nx < l.img.w && ny < l.img.h) lum[(size_t)ny * l.img.w + nx] += err * w;
                        };
                        addE(x + 1, y, 7.0f / 16.0f);
                        addE(x - 1, y + 1, 3.0f / 16.0f);
                        addE(x, y + 1, 5.0f / 16.0f);
                        addE(x + 1, y + 1, 1.0f / 16.0f);
                    }
                }
            }
        } else if (newMode == MODE_INDEXED) {
            l.img = MenuFile::quantizeMedianCut(l.img, 256, true);
        } else if (newMode == MODE_CMYK) {
            // Soft CMYK ink-gamut clamp (realistic print gamut reduction)
            for (size_t i = 0; i < l.img.px.size(); i += 4) {
                const float r = l.img.px[i] / 255.0f, g = l.img.px[i + 1] / 255.0f, b = l.img.px[i + 2] / 255.0f;
                const float k = 1.0f - std::max({r, g, b});
                const float denom = std::max(1e-5f, 1.0f - k);
                float c = (1.0f - r - k) / denom, m = (1.0f - g - k) / denom, y = (1.0f - b - k) / denom;
                // Total ink limit 300%
                const float sum = c + m + y + k;
                if (sum > 3.0f) { const float s = 3.0f / sum; c *= s; m *= s; y *= s; }
                const float cr = (1.0f - c) * (1.0f - k), cg = (1.0f - m) * (1.0f - k), cb = (1.0f - y) * (1.0f - k);
                l.img.px[i + 0] = to8(cr); l.img.px[i + 1] = to8(cg); l.img.px[i + 2] = to8(cb);
            }
        }
    }
    return true;
}

// =================================================================================================
// 2. Direct Adjustments (all 21), after PhotoCraft (crates/algo/src/tone.rs, extra_cmds.rs)
// =================================================================================================

void applyAdjustmentToWork(Work& w, const Adjustment& a) {
    AdjPrepared* p = adjPrepare(a);
    for (int y = 0; y < w.h; ++y) {
        for (int x = 0; x < w.w; ++x) {
            float* px = w.at(x, y);
            float rgb[3] = {px[0], px[1], px[2]};
            adjApply(a, p, rgb, x + w.ox, y + w.oy);
            px[0] = rgb[0]; px[1] = rgb[1]; px[2] = rgb[2];
        }
    }
    adjFree(p);
}

static void gaussBlur1Ch(std::vector<float>& buf, int w, int h, float sigma) {
    if (sigma <= 0.1f || w <= 0 || h <= 0) return;
    const int rad = std::clamp((int)std::ceil(sigma * 2.5f), 1, 96);
    std::vector<float> ker(rad * 2 + 1);
    float sum = 0.0f;
    for (int i = -rad; i <= rad; ++i) {
        ker[i + rad] = std::exp(-0.5f * (i * i) / (sigma * sigma));
        sum += ker[i + rad];
    }
    for (float& k : ker) k /= sum;
    std::vector<float> tmp((size_t)w * h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc = 0.0f;
            for (int k = -rad; k <= rad; ++k) acc += buf[(size_t)y * w + std::clamp(x + k, 0, w - 1)] * ker[k + rad];
            tmp[(size_t)y * w + x] = acc;
        }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc = 0.0f;
            for (int k = -rad; k <= rad; ++k) acc += tmp[(size_t)std::clamp(y + k, 0, h - 1) * w + x] * ker[k + rad];
            buf[(size_t)y * w + x] = acc;
        }
    }
}

static float luma3(float r, float g, float b) { return 0.299f * r + 0.587f * g + 0.114f * b; }

// after PhotoCraft (crates/algo/src/tone/shadows_highlights.rs)
void adjShadowsHighlights(Work& w, const ShadowsHighlightsOpts& opts) {
    if (w.w <= 0 || w.h <= 0) return;
    const size_t n = (size_t)w.w * w.h;
    std::vector<float> lum(n);
    for (size_t i = 0; i < n; ++i) lum[i] = luma3(w.px[i * 4], w.px[i * 4 + 1], w.px[i * 4 + 2]);
    std::vector<float> shBlur = lum, hiBlur = lum;
    if (opts.shadowAmount > 0.0f) gaussBlur1Ch(shBlur, w.w, w.h, std::max(1.0f, opts.shadowRadius * 0.5f));
    if (opts.highlightAmount > 0.0f) gaussBlur1Ch(hiBlur, w.w, w.h, std::max(1.0f, opts.highlightRadius * 0.5f));

    const float shAmt = std::clamp(opts.shadowAmount, 0.0f, 100.0f) * 0.01f;
    const float shTone = std::clamp(opts.shadowTone, 1.0f, 100.0f) * 0.01f;
    const float hiAmt = std::clamp(opts.highlightAmount, 0.0f, 100.0f) * 0.01f;
    const float hiTone = std::clamp(opts.highlightTone, 1.0f, 100.0f) * 0.01f;
    const float colAdj = std::clamp(opts.color, -100.0f, 100.0f) * 0.01f;
    const float midAdj = std::clamp(opts.midtone, -100.0f, 100.0f) * 0.01f;

    for (size_t i = 0; i < n; ++i) {
        float* px = &w.px[i * 4];
        if (px[3] <= 0.0f) continue;
        const float L = lum[i];
        const float shW = std::clamp(1.0f - shBlur[i] / std::max(0.05f, shTone), 0.0f, 1.0f);
        const float hiW = std::clamp(1.0f - (1.0f - hiBlur[i]) / std::max(0.05f, hiTone), 0.0f, 1.0f);
        float delta = shAmt * shW * shW * (1.0f - L) * 0.65f - hiAmt * hiW * hiW * L * 0.65f;
        float L2 = std::clamp(L + delta, 0.0f, 1.0f);
        // Midtone contrast
        if (std::fabs(midAdj) > 1e-4f) {
            const float m = L2 - 0.5f;
            L2 = std::clamp(0.5f + m * (1.0f + midAdj * 0.5f), 0.0f, 1.0f);
        }
        const float ratio = L > 1e-4f ? (L2 / L) : 1.0f;
        float r = L > 1e-4f ? px[0] * ratio : L2;
        float g = L > 1e-4f ? px[1] * ratio : L2;
        float b = L > 1e-4f ? px[2] * ratio : L2;
        // Color correction where tones moved
        const float moveW = std::clamp(shAmt * shW + hiAmt * hiW, 0.0f, 1.0f);
        const float satScale = std::max(0.0f, 1.0f + colAdj * moveW);
        const float nl = luma3(r, g, b);
        px[0] = std::clamp(nl + (r - nl) * satScale, 0.0f, 1.0f);
        px[1] = std::clamp(nl + (g - nl) * satScale, 0.0f, 1.0f);
        px[2] = std::clamp(nl + (b - nl) * satScale, 0.0f, 1.0f);
    }
}

// after PhotoCraft (crates/algo/src/tone.rs hdr_toning)
void adjHdrToning(Work& w, const HdrToningOpts& p) {
    if (w.w <= 0 || w.h <= 0) return;
    constexpr float EPS = 1e-4f;
    const size_t n = (size_t)w.w * w.h;
    std::vector<float> logl(n);
    for (size_t i = 0; i < n; ++i) logl[i] = std::log(std::max(0.0f, luma3(w.px[i * 4], w.px[i * 4 + 1], w.px[i * 4 + 2])) + EPS);
    std::vector<float> base = logl;
    gaussBlur1Ch(base, w.w, w.h, std::max(1.0f, p.radius) * 0.5f);
    double sum = 0.0;
    size_t cnt = 0;
    for (size_t i = 0; i < n; ++i) if (w.px[i * 4 + 3] > 0.0f) { sum += base[i]; ++cnt; }
    const float mean = (float)(sum / (double)std::max<size_t>(1, cnt));
    const float compress = 1.0f / (1.0f + std::max(0.0f, p.strength));
    const float detail = 1.0f + p.detail * 0.01f;
    const float exposure = std::pow(2.0f, p.exposure);
    const float gamma = std::clamp(p.gamma, 0.1f, 4.0f);
    for (size_t i = 0; i < n; ++i) {
        float* q = &w.px[i * 4];
        if (q[3] <= 0.0f) continue;
        const float l0 = std::max(0.0f, luma3(q[0], q[1], q[2])) + EPS;
        const float newLog = mean + (base[i] - mean) * compress + (logl[i] - base[i]) * detail;
        float l1 = std::pow(std::max(0.0f, std::exp(newLog) * exposure), 1.0f / gamma);
        const float oneMinus = 1.0f - l1;
        l1 += (p.shadow * 0.01f) * oneMinus * oneMinus * oneMinus * 0.5f
            - (p.highlight * 0.01f) * l1 * l1 * l1 * 0.5f;
        l1 = std::clamp(l1, 0.0f, 1.0f);
        const float ratio = l1 / l0;
        float out[3] = {q[0] * ratio, q[1] * ratio, q[2] * ratio};
        const float ll = luma3(out[0], out[1], out[2]);
        const float mx = std::max({out[0], out[1], out[2]}), mn = std::min({out[0], out[1], out[2]});
        const float satNow = mx > 0.0f ? (mx - mn) / mx : 0.0f;
        const float s = std::max(0.0f, 1.0f + p.saturation * 0.01f + (p.vibrance * 0.01f) * (1.0f - satNow));
        for (int c = 0; c < 3; ++c) q[c] = std::clamp(ll + (out[c] - ll) * s, 0.0f, 1.0f);
    }
}

// sRGB <-> CIE Lab (D65) for Match Color
static float srgbToLin(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
static float linToSrgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(std::max(0.0f, c), 1.0f / 2.4f) - 0.055f; }
static float labF(float t) { return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.0f / 116.0f; }
static float labFInv(float t) { return t > 0.206893f ? t * t * t : (t - 16.0f / 116.0f) / 7.787f; }

static void srgbToLab(const float rgb[3], float lab[3]) {
    const float r = srgbToLin(std::clamp(rgb[0], 0.0f, 1.0f));
    const float g = srgbToLin(std::clamp(rgb[1], 0.0f, 1.0f));
    const float b = srgbToLin(std::clamp(rgb[2], 0.0f, 1.0f));
    const float X = (0.4124564f * r + 0.3575761f * g + 0.1804375f * b) / 0.95047f;
    const float Y = (0.2126729f * r + 0.7151522f * g + 0.0721750f * b) / 1.00000f;
    const float Z = (0.0193339f * r + 0.1191920f * g + 0.9503041f * b) / 1.08883f;
    const float fx = labF(X), fy = labF(Y), fz = labF(Z);
    lab[0] = 116.0f * fy - 16.0f;
    lab[1] = 500.0f * (fx - fy);
    lab[2] = 200.0f * (fy - fz);
}

static void labToSrgb(const float lab[3], float rgb[3]) {
    const float fy = (lab[0] + 16.0f) / 116.0f;
    const float fx = fy + lab[1] / 500.0f;
    const float fz = fy - lab[2] / 200.0f;
    const float X = 0.95047f * labFInv(fx);
    const float Y = 1.00000f * labFInv(fy);
    const float Z = 1.08883f * labFInv(fz);
    const float r =  3.2404542f * X - 1.5371385f * Y - 0.4985314f * Z;
    const float g = -0.9692660f * X + 1.8760108f * Y + 0.0415560f * Z;
    const float b =  0.0556434f * X - 0.2040259f * Y + 1.0572252f * Z;
    rgb[0] = std::clamp(linToSrgb(r), 0.0f, 1.0f);
    rgb[1] = std::clamp(linToSrgb(g), 0.0f, 1.0f);
    rgb[2] = std::clamp(linToSrgb(b), 0.0f, 1.0f);
}

// after PhotoCraft (crates/algo/src/tone.rs lab_stats & match_color)
LabStats computeLabStats(const Work& w) {
    LabStats st;
    double sum[3] = {}, sq[3] = {}, wsum = 0.0;
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        const float a = w.px[i * 4 + 3];
        if (a <= 0.0f) continue;
        float lab[3];
        srgbToLab(&w.px[i * 4], lab);
        for (int k = 0; k < 3; ++k) { sum[k] += a * lab[k]; sq[k] += a * lab[k] * lab[k]; }
        wsum += a;
    }
    if (wsum <= 0.0) return st;
    st.valid = true;
    for (int k = 0; k < 3; ++k) {
        const double m = sum[k] / wsum;
        st.mean[k] = (float)m;
        st.stdDev[k] = (float)std::sqrt(std::max(0.0, sq[k] / wsum - m * m));
    }
    return st;
}

void adjMatchColor(Work& w, const LabStats* sourceStats, const MatchColorOpts& o) {
    const LabStats target = computeLabStats(w);
    if (!target.valid) return;
    const LabStats src = (sourceStats && sourceStats->valid) ? *sourceStats : target;
    const float lum = o.luminance * 0.01f;
    const float inten = o.intensity * 0.01f;
    const float fade = std::clamp(o.fade * 0.01f, 0.0f, 1.0f);
    float sc[3];
    for (int k = 0; k < 3; ++k) sc[k] = target.stdDev[k] > 1e-4f ? (src.stdDev[k] / target.stdDev[k]) : 1.0f;
    float dstMean[3] = {src.mean[0], o.neutralize ? 0.0f : src.mean[1], o.neutralize ? 0.0f : src.mean[2]};
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        float* q = &w.px[i * 4];
        if (q[3] <= 0.0f) continue;
        float lab[3]; srgbToLab(q, lab);
        float outLab[3] = {
            std::clamp(((lab[0] - target.mean[0]) * sc[0] + dstMean[0]) * lum, 0.0f, 100.0f),
            ((lab[1] - target.mean[1]) * sc[1] + dstMean[1]) * inten,
            ((lab[2] - target.mean[2]) * sc[2] + dstMean[2]) * inten
        };
        float outRgb[3]; labToSrgb(outLab, outRgb);
        for (int c = 0; c < 3; ++c) q[c] = std::clamp(outRgb[c] + (q[c] - outRgb[c]) * fade, 0.0f, 1.0f);
    }
}

static void rgbToHsl(const float c[3], float hsl[3]) {
    const float mx = std::max({c[0], c[1], c[2]}), mn = std::min({c[0], c[1], c[2]});
    const float l = 0.5f * (mx + mn), d = mx - mn;
    float h = 0.0f, s = 0.0f;
    if (d > 1e-6f) {
        s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
        if (mx == c[0]) h = (c[1] - c[2]) / d + (c[1] < c[2] ? 6.0f : 0.0f);
        else if (mx == c[1]) h = (c[2] - c[0]) / d + 2.0f;
        else h = (c[0] - c[1]) / d + 4.0f;
        h /= 6.0f;
    }
    hsl[0] = h; hsl[1] = s; hsl[2] = l;
}

static void hslToRgb(const float hsl[3], float out[3]) {
    const float h = hsl[0] - std::floor(hsl[0]), s = std::clamp(hsl[1], 0.0f, 1.0f), l = std::clamp(hsl[2], 0.0f, 1.0f);
    if (s <= 1e-6f) { out[0] = out[1] = out[2] = l; return; }
    const float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
    const float p = 2.0f * l - q;
    auto hue2 = [&](float t) {
        if (t < 0.0f) t += 1.0f;
        if (t > 1.0f) t -= 1.0f;
        if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
        if (t < 0.5f) return q;
        if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
        return p;
    };
    out[0] = hue2(h + 1.0f / 3.0f);
    out[1] = hue2(h);
    out[2] = hue2(h - 1.0f / 3.0f);
}

// after PhotoCraft (crates/algo/src/tone.rs replace_color & replace_color_masked)
void adjReplaceColor(Work& w, const ReplaceColorOpts& opts) {
    const float fuzz = std::max(1.0f, opts.fuzziness) / 255.0f;
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        float* q = &w.px[i * 4];
        if (q[3] <= 0.0f) continue;
        const float dr = q[0] - opts.targetRgb[0], dg = q[1] - opts.targetRgb[1], db = q[2] - opts.targetRgb[2];
        const float dist = std::sqrt(dr * dr + dg * dg + db * db);
        const float k = std::clamp(1.0f - dist / (fuzz * 1.732f), 0.0f, 1.0f);
        if (k <= 0.0f) continue;
        float hsl[3]; rgbToHsl(q, hsl);
        hsl[0] += opts.hue / 360.0f;
        hsl[1] = opts.saturation >= 0.0f ? (hsl[1] + (1.0f - hsl[1]) * opts.saturation * 0.01f)
                                         : (hsl[1] * (1.0f + opts.saturation * 0.01f));
        hsl[2] = opts.lightness >= 0.0f ? (hsl[2] + (1.0f - hsl[2]) * opts.lightness * 0.01f)
                                        : (hsl[2] * (1.0f + opts.lightness * 0.01f));
        float out[3]; hslToRgb(hsl, out);
        for (int c = 0; c < 3; ++c) q[c] = std::clamp(q[c] + (out[c] - q[c]) * k, 0.0f, 1.0f);
    }
}

// after PhotoCraft (crates/engine/src/cmd/extra_cmds.rs equalize)
void adjEqualize(Work& w) {
    double hist[256] = {};
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        if (w.px[i * 4 + 3] <= 0.0f) continue;
        for (int c = 0; c < 3; ++c) hist[(int)std::lround(std::clamp(w.px[i * 4 + c], 0.0f, 1.0f) * 255.0f)] += 1.0;
    }
    double total = 0.0;
    for (double h : hist) total += h;
    if (total <= 0.0) return;
    double first = 0.0;
    for (double h : hist) if (h > 0.0) { first = h; break; }
    float lut[256];
    double acc = 0.0;
    for (int i = 0; i < 256; ++i) {
        acc += hist[i];
        lut[i] = total > first ? (float)std::clamp((acc - first) / (total - first), 0.0, 1.0) : (i / 255.0f);
    }
    for (size_t i = 0; i < n; ++i) {
        for (int c = 0; c < 3; ++c) {
            const int bin = (int)std::lround(std::clamp(w.px[i * 4 + c], 0.0f, 1.0f) * 255.0f);
            w.px[i * 4 + c] = lut[bin];
        }
    }
}

// =================================================================================================
// 3. Auto Tone / Auto Contrast / Auto Color, after PhotoCraft (crates/algo/src/tone/auto_levels.rs)
// =================================================================================================

static void clipPercentiles(const double hist[256], double total, double clipFrac, float& lo, float& hi) {
    const double cut = total * clipFrac;
    double acc = 0.0; int b0 = 0, b1 = 255;
    for (int i = 0; i < 256; ++i) { acc += hist[i]; if (acc >= cut) { b0 = i; break; } }
    acc = 0.0;
    for (int i = 255; i >= 0; --i) { acc += hist[i]; if (acc >= cut) { b1 = i; break; } }
    if (b1 <= b0) { lo = 0.0f; hi = 1.0f; }
    else { lo = b0 / 255.0f; hi = b1 / 255.0f; }
}

void autoToneWork(Work& w) {
    double hist[3][256] = {};
    double total = 0.0;
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        if (w.px[i * 4 + 3] <= 0.0f) continue;
        for (int c = 0; c < 3; ++c) hist[c][(int)std::lround(std::clamp(w.px[i * 4 + c], 0.0f, 1.0f) * 255.0f)] += 1.0;
        total += 1.0;
    }
    if (total <= 0.0) return;
    float lo[3], hi[3];
    for (int c = 0; c < 3; ++c) clipPercentiles(hist[c], total, 0.001, lo[c], hi[c]);
    for (size_t i = 0; i < n; ++i) {
        for (int c = 0; c < 3; ++c) {
            const float span = std::max(1e-4f, hi[c] - lo[c]);
            w.px[i * 4 + c] = std::clamp((w.px[i * 4 + c] - lo[c]) / span, 0.0f, 1.0f);
        }
    }
}

void autoContrastWork(Work& w) {
    double hist[256] = {};
    double total = 0.0;
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        if (w.px[i * 4 + 3] <= 0.0f) continue;
        const float L = luma3(w.px[i * 4], w.px[i * 4 + 1], w.px[i * 4 + 2]);
        hist[(int)std::lround(std::clamp(L, 0.0f, 1.0f) * 255.0f)] += 1.0;
        total += 1.0;
    }
    if (total <= 0.0) return;
    float lo = 0.0f, hi = 1.0f;
    clipPercentiles(hist, total, 0.001, lo, hi);
    const float span = std::max(1e-4f, hi - lo);
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) w.px[i * 4 + c] = std::clamp((w.px[i * 4 + c] - lo) / span, 0.0f, 1.0f);
}

void autoColorWork(Work& w) {
    autoToneWork(w);
    // Neutralize average midtones toward gray (Snap Neutral Midtones)
    double sum[3] = {};
    double cnt = 0.0;
    const size_t n = (size_t)w.w * w.h;
    for (size_t i = 0; i < n; ++i) {
        if (w.px[i * 4 + 3] <= 0.0f) continue;
        for (int c = 0; c < 3; ++c) sum[c] += w.px[i * 4 + c];
        cnt += 1.0;
    }
    if (cnt <= 0.0) return;
    const float m[3] = {(float)(sum[0] / cnt), (float)(sum[1] / cnt), (float)(sum[2] / cnt)};
    const float avg = (m[0] + m[1] + m[2]) / 3.0f;
    if (avg <= 0.02f || avg >= 0.98f) return;
    float gamma[3];
    for (int c = 0; c < 3; ++c) {
        const float mc = std::clamp(m[c], 0.02f, 0.98f);
        gamma[c] = std::clamp(std::log(avg) / std::log(mc), 0.5f, 2.0f);
    }
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) w.px[i * 4 + c] = std::clamp(std::pow(std::clamp(w.px[i * 4 + c], 0.0f, 1.0f), gamma[c]), 0.0f, 1.0f);
}

// =================================================================================================
// 4. Image Rotation & Canvas Ops, after PhotoCraft (crates/engine/src/cmd/image_cmds.rs, extra_cmds.rs)
// =================================================================================================

static Image rot180Img(const Image& src) {
    Image dst(src.w, src.h);
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x)
            memcpy(dst.at(src.w - 1 - x, src.h - 1 - y), src.at(x, y), 4);
    return dst;
}

static Image rot90Img(const Image& src, bool cw) {
    Image dst(src.h, src.w);
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x)
            memcpy(dst.at(cw ? (src.h - 1 - y) : y, cw ? x : (src.w - 1 - x)), src.at(x, y), 4);
    return dst;
}

static std::vector<uint8_t> rot180Mask(const std::vector<uint8_t>& m, int w, int h) {
    std::vector<uint8_t> out(m.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) out[(size_t)(h - 1 - y) * w + (w - 1 - x)] = m[(size_t)y * w + x];
    return out;
}

static std::vector<uint8_t> rot90Mask(const std::vector<uint8_t>& m, int w, int h, bool cw) {
    std::vector<uint8_t> out(m.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int nx = cw ? (h - 1 - y) : y;
            const int ny = cw ? x : (w - 1 - x);
            out[(size_t)ny * h + nx] = m[(size_t)y * w + x];
        }
    return out;
}

void rotateDoc180(Doc& d) {
    for (Layer& l : d.layers) {
        if (!l.img.px.empty()) {
            l.img = rot180Img(l.img);
            if (l.hasMask && l.mask.size() == (size_t)l.img.w * l.img.h) l.mask = rot180Mask(l.mask, l.img.w, l.img.h);
            l.x = d.w - (l.x + l.img.w);
            l.y = d.h - (l.y + l.img.h);
        }
    }
    if (d.hasSel()) d.sel = rot180Mask(d.sel, d.w, d.h);
    for (auto& ch : d.channels) if (ch.w == d.w && ch.h == d.h) ch.px = rot180Mask(ch.px, ch.w, ch.h);
    for (auto& g : d.guides) g.pos = (g.vertical ? d.w : d.h) - g.pos;
}

void rotateDoc90(Doc& d, bool cw) {
    const int ow = d.w, oh = d.h;
    for (Layer& l : d.layers) {
        if (!l.img.px.empty()) {
            const int lw = l.img.w, lh = l.img.h;
            const int ox = l.x, oy = l.y;
            l.img = rot90Img(l.img, cw);
            if (l.hasMask && l.mask.size() == (size_t)lw * lh) l.mask = rot90Mask(l.mask, lw, lh, cw);
            l.x = cw ? (oh - (oy + lh)) : oy;
            l.y = cw ? ox : (ow - (ox + lw));
        }
    }
    if (d.hasSel()) d.sel = rot90Mask(d.sel, ow, oh, cw);
    for (auto& ch : d.channels) {
        if (ch.w == ow && ch.h == oh) { ch.px = rot90Mask(ch.px, ow, oh, cw); std::swap(ch.w, ch.h); }
    }
    for (auto& g : d.guides) {
        if (cw) {
            if (g.vertical) { g.vertical = false; }
            else { g.vertical = true; g.pos = oh - g.pos; }
        } else {
            if (g.vertical) { g.vertical = false; g.pos = ow - g.pos; }
            else { g.vertical = true; }
        }
    }
    std::swap(d.w, d.h);
}

void rotateDocArbitrary(Doc& d, float degrees, const uint8_t bg[4]) {
    const double rad = degrees * PI / 180.0;
    const double co = std::cos(rad), sn = std::sin(rad);
    const int nw = std::max(1, (int)std::ceil(std::abs(d.w * co) + std::abs(d.h * sn)));
    const int nh = std::max(1, (int)std::ceil(std::abs(d.w * sn) + std::abs(d.h * co)));
    const double ocx = d.w * 0.5, ocy = d.h * 0.5;
    const double ncx = nw * 0.5, ncy = nh * 0.5;
    for (size_t li = 0; li < d.layers.size(); ++li) {
        Layer& l = d.layers[li];
        if (l.isAdjust()) continue;
        expandToCanvas(d, l);
        Image out(nw, nh);
        const bool isBg = (li == 0 && l.name == "Background");
        for (int y = 0; y < nh; ++y) {
            const double dy = (y + 0.5) - ncy;
            for (int x = 0; x < nw; ++x) {
                const double dx = (x + 0.5) - ncx;
                const double sx = ocx + co * dx + sn * dy - 0.5;
                const double sy = ocy - sn * dx + co * dy - 0.5;
                uint8_t* dp = out.at(x, y);
                if (sx < 0 || sy < 0 || sx > d.w - 1 || sy > d.h - 1) {
                    if (isBg) memcpy(dp, bg, 4);
                    else dp[0] = dp[1] = dp[2] = dp[3] = 0;
                    continue;
                }
                const int x0 = (int)std::floor(sx), y0 = (int)std::floor(sy);
                const int x1 = std::min(x0 + 1, d.w - 1), y1 = std::min(y0 + 1, d.h - 1);
                const float fx = (float)(sx - x0), fy = (float)(sy - y0);
                const uint8_t* p00 = l.img.at(x0, y0), *p10 = l.img.at(x1, y0);
                const uint8_t* p01 = l.img.at(x0, y1), *p11 = l.img.at(x1, y1);
                for (int c = 0; c < 4; ++c) {
                    const float top = p00[c] * (1 - fx) + p10[c] * fx;
                    const float bot = p01[c] * (1 - fx) + p11[c] * fx;
                    dp[c] = (uint8_t)std::clamp((int)std::lround(top * (1 - fy) + bot * fy), 0, 255);
                }
            }
        }
        l.img = std::move(out);
        l.x = 0; l.y = 0;
        if (l.hasMask) { l.mask.assign((size_t)nw * nh, 255); }
    }
    d.w = nw; d.h = nh;
    d.sel.clear();
}

void flipDocCanvas(Doc& d, bool horiz) {
    for (Layer& l : d.layers) {
        if (l.img.px.empty()) continue;
        const int w = l.img.w, h = l.img.h;
        Image out(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                memcpy(out.at(horiz ? (w - 1 - x) : x, horiz ? y : (h - 1 - y)), l.img.at(x, y), 4);
        l.img = std::move(out);
        if (l.hasMask && l.mask.size() == (size_t)w * h) {
            std::vector<uint8_t> m(l.mask.size());
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    m[(size_t)(horiz ? y : (h - 1 - y)) * w + (horiz ? (w - 1 - x) : x)] = l.mask[(size_t)y * w + x];
            l.mask = std::move(m);
        }
        if (horiz) l.x = d.w - (l.x + w);
        else l.y = d.h - (l.y + h);
    }
    if (d.hasSel()) {
        std::vector<uint8_t> ns(d.sel.size());
        for (int y = 0; y < d.h; ++y)
            for (int x = 0; x < d.w; ++x)
                ns[(size_t)(horiz ? y : (d.h - 1 - y)) * d.w + (horiz ? (d.w - 1 - x) : x)] = d.sel[(size_t)y * d.w + x];
        d.sel = std::move(ns);
    }
    for (auto& g : d.guides) {
        if (horiz && g.vertical) g.pos = d.w - g.pos;
        if (!horiz && !g.vertical) g.pos = d.h - g.pos;
    }
}

static bool cropDocRect(Doc& d, Rect r) {
    r = r.clip(d.w, d.h);
    if (r.empty()) return false;
    const int nw = r.x1 - r.x0, nh = r.y1 - r.y0;
    for (Layer& l : d.layers) {
        l.x -= r.x0;
        l.y -= r.y0;
        if (l.isFill() || l.isShape() || l.isText()) {
            // Re-render canvas-sized fills
            if (l.isText()) { l.text.x -= (float)r.x0; l.text.y -= (float)r.y0; }
        }
    }
    for (auto& g : d.guides) g.pos -= (float)(g.vertical ? r.x0 : r.y0);
    for (auto& s : d.slices) { s.rect.x0 -= r.x0; s.rect.y0 -= r.y0; s.rect.x1 -= r.x0; s.rect.y1 -= r.y0; }
    for (auto& ch : d.channels) {
        if (ch.w == d.w && ch.h == d.h) {
            std::vector<uint8_t> nch((size_t)nw * nh, 0);
            for (int y = 0; y < nh; ++y) memcpy(&nch[(size_t)y * nw], &ch.px[(size_t)(r.y0 + y) * d.w + r.x0], nw);
            ch.px = std::move(nch); ch.w = nw; ch.h = nh;
        }
    }
    d.w = nw; d.h = nh;
    d.sel.clear();
    for (Layer& l : d.layers) if (l.isFill() || l.isShape() || l.isText()) renderFill(d, l);
    return true;
}

bool cropDocToSelection(Doc& d) {
    if (!d.hasSel()) return false;
    return cropDocRect(d, d.selBounds());
}

// after PhotoCraft (crates/engine/src/cmd/image_cmds.rs trim)
bool trimDoc(Doc& d, int basis, bool top, bool bottom, bool left, bool right, Rect& outBounds) {
    Image flat(d.w, d.h);
    composite(d, flat, {0, 0, d.w, d.h}, false);
    uint8_t ref[4] = {0, 0, 0, 0};
    if (basis == TRIM_TOP_LEFT) memcpy(ref, flat.at(0, 0), 4);
    else if (basis == TRIM_BOTTOM_RIGHT) memcpy(ref, flat.at(d.w - 1, d.h - 1), 4);
    auto matches = [&](int x, int y) {
        const uint8_t* p = flat.at(x, y);
        if (basis == TRIM_TRANSPARENT) return p[3] == 0;
        return std::abs((int)p[0] - (int)ref[0]) <= 1 && std::abs((int)p[1] - (int)ref[1]) <= 1 &&
               std::abs((int)p[2] - (int)ref[2]) <= 1 && std::abs((int)p[3] - (int)ref[3]) <= 1;
    };
    int x0 = 0, y0 = 0, x1 = d.w, y1 = d.h;
    if (top) {
        while (y0 < y1) {
            bool all = true;
            for (int x = x0; x < x1; ++x) if (!matches(x, y0)) { all = false; break; }
            if (!all) break;
            ++y0;
        }
    }
    if (bottom) {
        while (y1 > y0) {
            bool all = true;
            for (int x = x0; x < x1; ++x) if (!matches(x, y1 - 1)) { all = false; break; }
            if (!all) break;
            --y1;
        }
    }
    if (left) {
        while (x0 < x1) {
            bool all = true;
            for (int y = y0; y < y1; ++y) if (!matches(x0, y)) { all = false; break; }
            if (!all) break;
            ++x0;
        }
    }
    if (right) {
        while (x1 > x0) {
            bool all = true;
            for (int y = y0; y < y1; ++y) if (!matches(x1 - 1, y)) { all = false; break; }
            if (!all) break;
            --x1;
        }
    }
    outBounds = {x0, y0, x1, y1};
    if (outBounds.empty() || (x0 == 0 && y0 == 0 && x1 == d.w && y1 == d.h)) return false;
    return cropDocRect(d, outBounds);
}

// after PhotoCraft (crates/engine/src/cmd/extra_cmds.rs reveal_all_bounds)
bool revealAllDoc(Doc& d) {
    Rect u{0, 0, d.w, d.h};
    for (const Layer& l : d.layers) {
        if (l.isAdjust() || l.isFill() || l.img.px.empty()) continue;
        // Find actual opaque pixels in l
        int lx0 = l.img.w, ly0 = l.img.h, lx1 = 0, ly1 = 0;
        for (int y = 0; y < l.img.h; ++y)
            for (int x = 0; x < l.img.w; ++x)
                if (l.img.at(x, y)[3] > 0) {
                    lx0 = std::min(lx0, x); ly0 = std::min(ly0, y);
                    lx1 = std::max(lx1, x + 1); ly1 = std::max(ly1, y + 1);
                }
        if (lx1 > lx0 && ly1 > ly0) {
            u = u.unite({l.x + lx0, l.y + ly0, l.x + lx1, l.y + ly1});
        }
    }
    if (u.x0 == 0 && u.y0 == 0 && u.x1 == d.w && u.y1 == d.h) return false;
    return growCanvas(d, u.x1 - u.x0, u.y1 - u.y0, -u.x0, -u.y0);
}

Doc duplicateDoc(const Doc& src, bool mergedOnly) {
    if (!mergedOnly) {
        Doc copy = src;
        copy.path.clear();
        copy.dirty = true;
        return copy;
    }
    Doc flat = newDoc(src.w, src.h, false);
    flat.dpi = src.dpi;
    flat.colorMode = src.colorMode;
    flat.bitDepth = src.bitDepth;
    flat.fileInfo = src.fileInfo;
    flat.layers[0].name = "Background";
    composite(src, flat.layers[0].img, {0, 0, src.w, src.h}, false);
    flat.dirty = true;
    return flat;
}

// =================================================================================================
// 5. Apply Image & Calculations, after PhotoCraft (crates/engine/src/cmd/channel_cmds.rs)
// =================================================================================================

static void readDocChannelRGB(const Doc& src, int layerIdx, int chPick, bool invert, int w, int h,
                              std::vector<std::array<float, 4>>& out) {
    out.assign((size_t)w * h, {0, 0, 0, 1});
    Image img(src.w, src.h);
    if (layerIdx < 0 || layerIdx >= (int)src.layers.size()) {
        composite(src, img, {0, 0, src.w, src.h}, false);
    } else {
        const Layer& l = src.layers[layerIdx];
        for (int y = 0; y < src.h; ++y)
            for (int x = 0; x < src.w; ++x) {
                const int lx = x - l.x, ly = y - l.y;
                if (lx >= 0 && ly >= 0 && lx < l.img.w && ly < l.img.h) memcpy(img.at(x, y), l.img.at(lx, ly), 4);
            }
    }
    const int alphaIdx = chPick - CH_ALPHA_BASE;
    const AlphaChannel* ac = (alphaIdx >= 0 && alphaIdx < (int)src.channels.size()) ? &src.channels[alphaIdx] : nullptr;
    const int mw = std::min(w, src.w), mh = std::min(h, src.h);
    for (int y = 0; y < mh; ++y) {
        for (int x = 0; x < mw; ++x) {
            const uint8_t* p = img.at(x, y);
            float r = p[0] / 255.0f, g = p[1] / 255.0f, b = p[2] / 255.0f, a = p[3] / 255.0f;
            if (ac && x < ac->w && y < ac->h) { r = g = b = ac->px[(size_t)y * ac->w + x] / 255.0f; a = 1.0f; }
            else if (chPick == CH_RED) { g = b = r; }
            else if (chPick == CH_GREEN) { r = b = g; }
            else if (chPick == CH_BLUE) { r = g = b; }
            else if (chPick == CH_TRANSPARENCY) { r = g = b = a; a = 1.0f; }
            else if (chPick == CH_GRAY) { r = g = b = luma3(r, g, b); }
            if (invert) { r = 1.0f - r; g = 1.0f - g; b = 1.0f - b; }
            out[(size_t)y * w + x] = {r, g, b, a};
        }
    }
}

static void blendWithAddSub(int blendMode, const float d[3], const float s[3], float scale, float offset, float out[3]) {
    const float sc = std::max(0.001f, scale);
    const float off = offset / 255.0f;
    if (blendMode == -1) { // Add
        for (int c = 0; c < 3; ++c) out[c] = std::clamp((d[c] + s[c]) / sc + off, 0.0f, 1.0f);
    } else if (blendMode == -2) { // Subtract
        for (int c = 0; c < 3; ++c) out[c] = std::clamp((d[c] - s[c]) / sc + off, 0.0f, 1.0f);
    } else {
        blendRGB(std::clamp(blendMode, 0, BM_Count - 1), d, s, out);
    }
}

bool applyImageOp(Doc& dst, const Doc& src, const ApplyImageOpts& opts) {
    Layer& l = dst.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return false;
    expandToCanvas(dst, l);
    std::vector<std::array<float, 4>> sBuf;
    readDocChannelRGB(src, opts.srcLayerIdx, opts.srcChannel, opts.invert, dst.w, dst.h, sBuf);
    const float op = std::clamp(opts.opacity, 0.0f, 1.0f);
    for (int y = 0; y < dst.h; ++y) {
        for (int x = 0; x < dst.w; ++x) {
            const float selK = dst.selAt(x, y) / 255.0f;
            if (selK <= 0.0f) continue;
            uint8_t* dp = l.img.at(x, y);
            const float dRGB[3] = {dp[0] / 255.0f, dp[1] / 255.0f, dp[2] / 255.0f};
            const auto& sp = sBuf[(size_t)y * dst.w + x];
            const float sRGB[3] = {sp[0], sp[1], sp[2]};
            float bRGB[3];
            blendWithAddSub(opts.blend, dRGB, sRGB, opts.scale, opts.offset, bRGB);
            const float k = op * selK * sp[3];
            for (int c = 0; c < 3; ++c) dp[c] = to8(dRGB[c] + (bRGB[c] - dRGB[c]) * k);
            if (!opts.preserveTransparency) dp[3] = to8(std::max(dp[3] / 255.0f, k));
        }
    }
    return true;
}

bool runCalculations(Doc& d, const CalculationsOpts& opts, Doc* outNewDoc) {
    std::vector<std::array<float, 4>> s1, s2;
    readDocChannelRGB(d, opts.src1Layer, opts.src1Channel, opts.src1Invert, d.w, d.h, s1);
    readDocChannelRGB(d, opts.src2Layer, opts.src2Channel, opts.src2Invert, d.w, d.h, s2);
    const float op = std::clamp(opts.opacity, 0.0f, 1.0f);
    std::vector<uint8_t> res((size_t)d.w * d.h);
    for (size_t i = 0; i < res.size(); ++i) {
        const float d3[3] = {s2[i][0], s2[i][1], s2[i][2]};
        const float s3[3] = {s1[i][0], s1[i][1], s1[i][2]};
        float b3[3];
        blendWithAddSub(opts.blend, d3, s3, opts.scale, opts.offset, b3);
        const float v = luma3(d3[0] + (b3[0] - d3[0]) * op, d3[1] + (b3[1] - d3[1]) * op, d3[2] + (b3[2] - d3[2]) * op);
        res[i] = to8(v);
    }
    if (opts.resultKind == 1) {
        d.sel = std::move(res);
        return true;
    }
    if (opts.resultKind == 2 && outNewDoc) {
        *outNewDoc = newDoc(d.w, d.h, false);
        outNewDoc->colorMode = MODE_GRAYSCALE;
        for (size_t i = 0; i < res.size(); ++i) {
            outNewDoc->layers[0].img.px[i * 4 + 0] = res[i];
            outNewDoc->layers[0].img.px[i * 4 + 1] = res[i];
            outNewDoc->layers[0].img.px[i * 4 + 2] = res[i];
            outNewDoc->layers[0].img.px[i * 4 + 3] = 255;
        }
        return true;
    }
    AlphaChannel ch;
    ch.name = opts.channelName.empty() ? ("Alpha " + std::to_string(d.channels.size() + 1)) : opts.channelName;
    ch.w = d.w; ch.h = d.h; ch.px = std::move(res);
    d.channels.push_back(std::move(ch));
    return true;
}

// =================================================================================================
// 6. Variables & Data Sets, after PhotoCraft (crates/engine/src/cmd/variables_cmds.rs)
// =================================================================================================

bool applyDataSet(Doc& d, int dataSetIndex, std::string& err) {
    if (dataSetIndex < 0 || dataSetIndex >= (int)d.dataSets.size()) { err = "Invalid data set index"; return false; }
    const DataSet& ds = d.dataSets[dataSetIndex];
    for (const auto& kv : ds.values) {
        for (const VarDef& vd : d.varDefs) {
            if (vd.name != kv.first) continue;
            if (vd.layerIndex < 0 || vd.layerIndex >= (int)d.layers.size()) continue;
            Layer& l = d.layers[vd.layerIndex];
            if (vd.kind == 0) {
                const std::string& v = kv.second;
                l.visible = (v == "true" || v == "1" || v == "TRUE" || v == "yes");
            } else if (vd.kind == 1 && l.isText()) {
                l.text.replaceText(0, l.text.str.size(), kv.second);
                renderFill(d, l);
            } else if (vd.kind == 2 && !l.isAdjust()) {
                Image img; std::string lerr;
                if (loadImage(kv.second, img, lerr)) {
                    l.img = std::move(img);
                }
            }
        }
    }
    d.activeDataSet = dataSetIndex;
    return true;
}

int importDataSetsCsv(Doc& d, const std::string& csvText, std::string& err) {
    std::istringstream iss(csvText);
    std::string line;
    auto splitRow = [](const std::string& row) {
        std::vector<std::string> cols;
        std::string cur;
        bool inQ = false;
        for (size_t i = 0; i < row.size(); ++i) {
            char c = row[i];
            if (c == '"') { inQ = !inQ; continue; }
            if (c == ',' && !inQ) { cols.push_back(cur); cur.clear(); continue; }
            if (c != '\r') cur.push_back(c);
        }
        cols.push_back(cur);
        return cols;
    };
    if (!std::getline(iss, line)) { err = "CSV is empty"; return 0; }
    const auto headers = splitRow(line);
    if (headers.empty()) { err = "CSV has no columns"; return 0; }
    const bool hasNameCol = headers[0].empty() || headers[0] == "DataSet";
    int added = 0;
    while (std::getline(iss, line)) {
        if (line.empty()) continue;
        const auto cols = splitRow(line);
        DataSet ds;
        ds.name = (hasNameCol && !cols.empty() && !cols[0].empty()) ? cols[0] : ("Data Set " + std::to_string(d.dataSets.size() + 1));
        for (size_t i = hasNameCol ? 1 : 0; i < headers.size() && i < cols.size(); ++i) {
            if (!headers[i].empty()) ds.values.push_back({headers[i], cols[i]});
        }
        d.dataSets.push_back(std::move(ds));
        ++added;
    }
    return added;
}

// =================================================================================================
// 7. CMYK Trap, after PhotoCraft (crates/algo/src/trap.rs)
// =================================================================================================

void trapCmykBuffer(std::vector<float>& px, int w, int h, int ch, int widthPx) {
    if (w <= 0 || h <= 0 || ch < 4 || widthPx <= 0) return;
    const int r = widthPx;
    std::vector<float> orig = px;
    const int inks = std::min(4, ch);
    for (int c = 0; c < inks; ++c) {
        std::vector<float> tmp((size_t)w * h, 0.0f);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float m = 0.0f;
                for (int xx = std::max(0, x - r); xx <= std::min(w - 1, x + r); ++xx)
                    m = std::max(m, orig[((size_t)y * w + xx) * ch + c]);
                tmp[(size_t)y * w + x] = m;
            }
        }
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t idx = ((size_t)y * w + x) * ch;
                // Only trap under already-inked pixels (never spread onto blank paper)
                float totalInk = 0.0f;
                for (int k = 0; k < inks; ++k) totalInk += orig[idx + k];
                if (totalInk <= 1e-4f) continue;
                float m = 0.0f;
                for (int yy = std::max(0, y - r); yy <= std::min(h - 1, y + r); ++yy)
                    m = std::max(m, tmp[(size_t)yy * w + x]);
                px[idx + c] = std::max(px[idx + c], m);
            }
        }
    }
}

bool trapDocLayer(Doc& d, int widthPx) {
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return false;
    const int w = l.img.w, h = l.img.h;
    std::vector<float> cmyk((size_t)w * h * 4);
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        const float r = l.img.px[i * 4 + 0] / 255.0f;
        const float g = l.img.px[i * 4 + 1] / 255.0f;
        const float b = l.img.px[i * 4 + 2] / 255.0f;
        const float k = 1.0f - std::max({r, g, b});
        const float inv = k < 0.9999f ? 1.0f / (1.0f - k) : 0.0f;
        cmyk[i * 4 + 0] = (1.0f - r - k) * inv;
        cmyk[i * 4 + 1] = (1.0f - g - k) * inv;
        cmyk[i * 4 + 2] = (1.0f - b - k) * inv;
        cmyk[i * 4 + 3] = k;
    }
    trapCmykBuffer(cmyk, w, h, 4, std::clamp(widthPx, 1, 32));
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        const float k = cmyk[i * 4 + 3];
        l.img.px[i * 4 + 0] = to8((1.0f - cmyk[i * 4 + 0]) * (1.0f - k));
        l.img.px[i * 4 + 1] = to8((1.0f - cmyk[i * 4 + 1]) * (1.0f - k));
        l.img.px[i * 4 + 2] = to8((1.0f - cmyk[i * 4 + 2]) * (1.0f - k));
    }
    return true;
}

// =================================================================================================
// 8. Analysis, after PhotoCraft (crates/engine/src/cmd/analysis_cmds.rs)
// =================================================================================================

MeasurementRow recordMeasurement(const Doc& d, const std::string& label) {
    MeasurementRow row;
    row.label = label;
    row.units = d.measureScale.units.empty() ? "px" : d.measureScale.units;
    const double scale = (double)d.measureScale.logicalLength / std::max(1e-6, (double)d.measureScale.pixelLength);
    if (d.hasSel()) {
        row.source = "Selection";
        Image flat(d.w, d.h);
        composite(d, flat, {0, 0, d.w, d.h}, false);
        int x0 = d.w, y0 = d.h, x1 = 0, y1 = 0;
        long long areaPx = 0;
        double perimPx = 0.0;
        std::vector<double> grays;
        for (int y = 0; y < d.h; ++y) {
            for (int x = 0; x < d.w; ++x) {
                if (d.selAt(x, y) < 128) continue;
                ++areaPx;
                x0 = std::min(x0, x); y0 = std::min(y0, y);
                x1 = std::max(x1, x + 1); y1 = std::max(y1, y + 1);
                const uint8_t* p = flat.at(x, y);
                grays.push_back(0.30 * p[0] + 0.59 * p[1] + 0.11 * p[2]);
                // Count exposed 4-connected edges for perimeter
                if (x == 0 || d.selAt(x - 1, y) < 128) perimPx += 1.0;
                if (x + 1 == d.w || d.selAt(x + 1, y) < 128) perimPx += 1.0;
                if (y == 0 || d.selAt(x, y - 1) < 128) perimPx += 1.0;
                if (y + 1 == d.h || d.selAt(x, y + 1) < 128) perimPx += 1.0;
            }
        }
        row.count = areaPx > 0 ? 1 : 0;
        row.area = areaPx * scale * scale;
        row.perimeter = perimPx * scale;
        row.circularity = perimPx > 0.0 ? std::min(1.0, (4.0 * PI * (double)areaPx) / (perimPx * perimPx)) : 0.0;
        row.width = x1 > x0 ? (x1 - x0) * scale : 0.0;
        row.height = y1 > y0 ? (y1 - y0) * scale : 0.0;
        if (!grays.empty()) {
            std::sort(grays.begin(), grays.end());
            row.grayMin = grays.front();
            row.grayMax = grays.back();
            row.grayMedian = grays[grays.size() / 2];
            double s = 0.0; for (double g : grays) s += g;
            row.grayMean = s / (double)grays.size();
            row.integratedDensity = row.area * row.grayMean;
        }
        return row;
    }
    if (d.hasRuler) {
        row.source = "Ruler";
        const double dx = d.ruler[2] - d.ruler[0], dy = d.ruler[3] - d.ruler[1];
        row.length = std::hypot(dx, dy) * scale;
        row.angleDeg = std::atan2(-dy, dx) * 180.0 / PI;
        row.width = std::abs(dx) * scale;
        row.height = std::abs(dy) * scale;
        return row;
    }
    row.source = "Count";
    row.count = (int)d.counts.size();
    return row;
}

void placeScaleMarkerLayer(Doc& d, float logicalLength, bool topCaption, bool whiteOnDark) {
    const double scale = (double)d.measureScale.pixelLength / std::max(1e-6, (double)d.measureScale.logicalLength);
    const int barW = std::clamp((int)std::lround(logicalLength * scale), 16, std::max(16, d.w - 32));
    const int barH = 8;
    const int margin = 20;
    const int bx0 = margin, by0 = d.h - margin - barH;
    Layer l = emptyLayer(d, "Scale Marker");
    const uint8_t col = whiteOnDark ? 255 : 0;
    for (int y = std::max(0, by0); y < std::min(d.h, by0 + barH); ++y) {
        for (int x = std::max(0, bx0); x < std::min(d.w, bx0 + barW); ++x) {
            uint8_t* p = l.img.at(x, y);
            p[0] = p[1] = p[2] = col; p[3] = 255;
        }
    }
    addLayer(d, std::move(l));
    char cap[64];
    snprintf(cap, sizeof cap, "%.1f %s", logicalLength, d.measureScale.units.c_str());
    Text tx;
    tx.str = cap;
    tx.size = 16.0f;
    tx.x = (float)(bx0 + barW * 0.5);
    tx.y = (float)(topCaption ? (by0 - 20) : (by0 + barH + 4));
    tx.align = 1;
    Fill f; f.kind = FILL_SOLID;
    f.colour[0] = f.colour[1] = f.colour[2] = whiteOnDark ? 1.0f : 0.0f;
    addTextLayer(d, tx, f);
}

} // namespace MenuImage
