// Chimera - Filter extras (Relight, Color to Alpha) & View menu algorithms,
// after PhotoCraft (crates/algo/src/relight.rs, color_to_alpha.rs,
// crates/engine/src/proof_sim.rs, crates/engine/src/cmd/file_cmds.rs).
#include "menu_view.h"
#include "menu_layer.h"
#include <algorithm>
#include <cmath>

namespace MenuView {

static constexpr float kPi = 3.14159265358979323846f;

static inline float srgbToLin(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

static inline float linToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

// ---------- Filter > Render > Relight (after PhotoCraft crates/algo/src/relight.rs) ----------

static void boxBlur1D(const float* src, float* dst, int len, int stride, int r) {
    if (r <= 0 || len <= 1) {
        for (int i = 0; i < len; ++i) dst[i * stride] = src[i * stride];
        return;
    }
    double sum = 0.0;
    for (int i = -r; i <= r; ++i) sum += src[std::clamp(i, 0, len - 1) * stride];
    double inv = 1.0 / (double)(2 * r + 1);
    for (int i = 0; i < len; ++i) {
        dst[i * stride] = (float)(sum * inv);
        int outIdx = std::clamp(i - r, 0, len - 1);
        int inIdx = std::clamp(i + r + 1, 0, len - 1);
        sum += src[inIdx * stride] - src[outIdx * stride];
    }
}

static void gaussBlurSingle(std::vector<float>& buf, int w, int h, float sigma) {
    if (sigma <= 0.25f || w <= 0 || h <= 0) return;
    int r = std::max(1, (int)std::round(std::sqrt((12.0 * sigma * sigma / 3.0) + 1.0) * 0.5 - 0.5));
    std::vector<float> tmp(buf.size());
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y)
            boxBlur1D(&buf[(size_t)y * w], &tmp[(size_t)y * w], w, 1, r);
        for (int x = 0; x < w; ++x)
            boxBlur1D(&tmp[x], &buf[x], h, w, r);
    }
}

// after PhotoCraft (crates/algo/src/relight.rs relight_rect)
void applyRelight(Image& img, const RelightOpts& opts) {
    int w = img.w, h = img.h;
    if (w <= 0 || h <= 0 || !std::isfinite(opts.intensity) || opts.intensity <= 0.0f) return;

    float side = (float)std::max(1, std::min(w, h));
    float sig = std::clamp((std::clamp(opts.softness, 1.0f, 100.0f) / 100.0f) * 0.08f * side, 2.0f, 96.0f);
    int step = std::clamp((int)std::round(sig), 1, 32);

    size_t n = (size_t)w * h;
    std::vector<float> sbuf(n, 0.5f);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* p = &img.px[i * 4];
        if (p[3] > 0)
            sbuf[i] = (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / 255.0f;
    }
    gaussBlurSingle(sbuf, w, h, sig);

    float angRad = opts.angle * kPi / 180.0f;
    float elRad = std::clamp(opts.elevation, 0.0f, 90.0f) * kPi / 180.0f;
    float lx = std::cos(angRad) * std::cos(elRad);
    float ly = -std::sin(angRad) * std::cos(elRad);
    float lz = std::sin(elRad);
    float lm = std::sqrt(lx * lx + ly * ly + lz * lz);
    if (lm > 1e-9f) { lx /= lm; ly /= lm; lz /= lm; } else { lx = 0; ly = 0; lz = 1; }

    float ww = std::clamp(opts.warmth, -100.0f, 100.0f) / 100.0f;
    float lcol[3];
    if (ww >= 0.0f) {
        lcol[0] = 1.0f + 0.15f * ww;
        lcol[1] = 1.0f - 0.05f * ww;
        lcol[2] = 1.0f - 0.25f * ww;
    } else {
        float t = -ww;
        lcol[0] = 1.0f - 0.20f * t;
        lcol[1] = 1.0f - 0.10f * t;
        lcol[2] = 1.0f + 0.15f * t;
    }

    float amb = std::clamp(opts.ambient, 0.0f, 100.0f) / 100.0f;
    float inten = std::clamp(opts.intensity, 0.0f, 100.0f) / 100.0f;
    const float SCALE = 2.0f;

    auto sAt = [&](int x, int y) {
        return sbuf[(size_t)std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)];
    };

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t* p = img.at(x, y);
            if (p[3] == 0) continue;
            float s0 = std::max(0.04f, sAt(x, y));
            float nx = (sAt(x - step, y) - sAt(x + step, y)) * SCALE;
            float ny = (sAt(x, y - step) - sAt(x, y + step)) * SCALE;
            float nm = std::sqrt(nx * nx + ny * ny + 1.0f);
            float ndl = std::max(0.0f, (nx * lx + ny * ly + lz) / nm);
            float shade = amb + inten * ndl;
            for (int c = 0; c < 3; ++c) {
                float v = (p[c] / 255.0f) / s0 * shade * lcol[c];
                p[c] = to8(v);
            }
        }
    }
}

// ---------- Filter > Other > Color to Alpha (after PhotoCraft crates/algo/src/color_to_alpha.rs) ----------

float c2aUnmixPixel(float rgb[3], const float key[3], float transThresh, float opacThresh) {
    float a = 0.0f;
    for (int c = 0; c < 3; ++c) {
        float p = rgb[c], k = key[c];
        float ai = 0.0f;
        if (p > k) ai = (k < 1.0f) ? ((p - k) / (1.0f - k)) : 1.0f;
        else if (p < k) ai = (k > 0.0f) ? ((k - p) / k) : 1.0f;
        if (std::isfinite(ai)) a = std::max(a, ai);
    }
    a = std::clamp(a, 0.0f, 1.0f);
    if (a <= transThresh) a = 0.0f;
    else if (a >= opacThresh) a = 1.0f;
    else a = std::clamp((a - transThresh) / std::max(1e-6f, opacThresh - transThresh), 0.0f, 1.0f);

    if (a >= 1.0f) return 1.0f;
    for (int c = 0; c < 3; ++c) {
        rgb[c] = (a <= 0.0f) ? key[c] : std::clamp(key[c] + (rgb[c] - key[c]) / a, 0.0f, 1.0f);
    }
    return std::max(0.0f, a);
}

void applyColorToAlpha(Image& img, const ColorToAlphaOpts& opts) {
    float tt = std::clamp(opts.transparencyThreshold, 0.0f, 1.0f);
    float ot = std::clamp(opts.opacityThreshold, 0.0f, 1.0f);
    size_t n = (size_t)img.w * img.h;
    for (size_t i = 0; i < n; ++i) {
        uint8_t* p = &img.px[i * 4];
        if (p[3] == 0) continue;
        float rgb[3] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f};
        float af = c2aUnmixPixel(rgb, opts.color, tt, ot);
        p[0] = to8(rgb[0]);
        p[1] = to8(rgb[1]);
        p[2] = to8(rgb[2]);
        p[3] = to8((p[3] / 255.0f) * af);
    }
}

// ---------- View > Proof Setup / Gamut Warning / 32-bit Preview (after PhotoCraft proof_sim.rs) ----------

const char* proofKindName(int kind) {
    static const char* kNames[] = {
        "Working CMYK",
        "Working Cyan Plate",
        "Working Magenta Plate",
        "Working Yellow Plate",
        "Working Black Plate",
        "Working CMY Plates",
        "Legacy Macintosh RGB (1.8)",
        "Internet Standard RGB (sRGB)",
        "Monitor RGB",
        "Color Blindness - Protanopia-type",
        "Color Blindness - Deuteranopia-type"
    };
    return (kind >= 0 && kind < PROOF_COUNT) ? kNames[kind] : "Working CMYK";
}

// after PhotoCraft (crates/engine/src/proof_sim.rs dichromat, Viénot et al. 1999)
void simulateDichromatLinear(const float rgbLin[3], bool protan, float outLin[3]) {
    static const float RGB_LMS[3][3] = {
        {17.8824f, 43.5161f, 4.11935f},
        {3.45565f, 27.1554f, 3.86714f},
        {0.0299566f, 0.184309f, 1.46709f}
    };
    static const float LMS_RGB[3][3] = {
        {0.08094445f, -0.13050441f, 0.11672107f},
        {-0.010248533f, 0.054019327f, -0.11361471f},
        {-0.000365297f, -0.0041216147f, 0.6935114f}
    };
    float v[3] = {
        0.992052f * rgbLin[0] + 0.003974f,
        0.992052f * rgbLin[1] + 0.003974f,
        0.992052f * rgbLin[2] + 0.003974f
    };
    float l = RGB_LMS[0][0] * v[0] + RGB_LMS[0][1] * v[1] + RGB_LMS[0][2] * v[2];
    float m = RGB_LMS[1][0] * v[0] + RGB_LMS[1][1] * v[1] + RGB_LMS[1][2] * v[2];
    float s = RGB_LMS[2][0] * v[0] + RGB_LMS[2][1] * v[1] + RGB_LMS[2][2] * v[2];
    float lms[3];
    if (protan) { lms[0] = 2.02344f * m - 2.52581f * s; lms[1] = m; lms[2] = s; }
    else { lms[0] = l; lms[1] = 0.494207f * l + 1.24827f * s; lms[2] = s; }
    for (int i = 0; i < 3; ++i) {
        outLin[i] = std::clamp(LMS_RGB[i][0] * lms[0] + LMS_RGB[i][1] * lms[1] + LMS_RGB[i][2] * lms[2], 0.0f, 1.0f);
    }
}

static void rgbToCmyk(float r, float g, float b, float& c, float& m, float& y, float& k) {
    k = 1.0f - std::max({r, g, b});
    if (k >= 0.9999f) { c = m = y = 0.0f; k = 1.0f; return; }
    float inv = 1.0f / (1.0f - k);
    c = (1.0f - r - k) * inv;
    m = (1.0f - g - k) * inv;
    y = (1.0f - b - k) * inv;
}

bool isOutOfCmykGamut(float r, float g, float b) {
    float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    float d = mx - mn;
    if (mx < 0.05f || d < 0.25f) return false;
    float sat = d / mx;
    float h = 0.0f;
    if (mx == r) h = 60.0f * std::fmod(((g - b) / d + 6.0f), 6.0f);
    else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
    else h = 60.0f * ((r - g) / d + 4.0f);
    float limit = (h > 80.0f && h < 260.0f) ? 0.62f : 0.78f;
    return (sat * mx) > limit;
}

void applyProofPixel(float rgb[3], int proofKind) {
    switch (proofKind) {
    case PROOF_WORKING_CMYK: {
        // Soft-proof CMYK ink gamut compression + slight paper black lift
        float c, m, y, k;
        rgbToCmyk(rgb[0], rgb[1], rgb[2], c, m, y, k);
        // Simulate SWOP dot gain and ink absorption
        float r = (1.0f - c * 0.90f) * (1.0f - k * 0.92f) * 0.96f + 0.03f;
        float g = (1.0f - m * 0.88f) * (1.0f - k * 0.92f) * 0.95f + 0.03f;
        float b = (1.0f - y * 0.86f) * (1.0f - k * 0.92f) * 0.92f + 0.03f;
        rgb[0] = std::clamp(r, 0.0f, 1.0f);
        rgb[1] = std::clamp(g, 0.0f, 1.0f);
        rgb[2] = std::clamp(b, 0.0f, 1.0f);
        break;
    }
    case PROOF_CYAN_PLATE:
    case PROOF_MAGENTA_PLATE:
    case PROOF_YELLOW_PLATE:
    case PROOF_BLACK_PLATE: {
        float c, m, y, k;
        rgbToCmyk(rgb[0], rgb[1], rgb[2], c, m, y, k);
        float plate = (proofKind == PROOF_CYAN_PLATE) ? c :
                      (proofKind == PROOF_MAGENTA_PLATE) ? m :
                      (proofKind == PROOF_YELLOW_PLATE) ? y : k;
        float gray = 1.0f - plate;
        rgb[0] = rgb[1] = rgb[2] = gray;
        break;
    }
    case PROOF_CMY_PLATE: {
        float c, m, y, k;
        rgbToCmyk(rgb[0], rgb[1], rgb[2], c, m, y, k);
        rgb[0] = 1.0f - c;
        rgb[1] = 1.0f - m;
        rgb[2] = 1.0f - y;
        break;
    }
    case PROOF_LEGACY_MAC_18: {
        for (int i = 0; i < 3; ++i) rgb[i] = linToSrgb(std::pow(std::max(0.0f, rgb[i]), 1.8f));
        break;
    }
    case PROOF_PROTANOPIA:
    case PROOF_DEUTERANOPIA: {
        float lin[3] = {srgbToLin(rgb[0]), srgbToLin(rgb[1]), srgbToLin(rgb[2])};
        float sim[3];
        simulateDichromatLinear(lin, proofKind == PROOF_PROTANOPIA, sim);
        for (int i = 0; i < 3; ++i) rgb[i] = linToSrgb(sim[i]);
        break;
    }
    default: break;
    }
}

void applyViewDisplayTransform(Image& view, Rect dirty, const ViewDisplayOpts& opts) {
    bool doHdr = opts.hdrPreview && (std::abs(opts.hdrExposure) > 1e-4f || std::abs(opts.hdrGamma - 1.0f) > 1e-4f);
    if (!opts.proofColors && !opts.gamutWarning && !doHdr) return;
    float expScale = doHdr ? std::pow(2.0f, std::clamp(opts.hdrExposure, -20.0f, 20.0f)) : 1.0f;
    float invGamma = doHdr ? (1.0f / std::clamp(opts.hdrGamma, 0.1f, 9.99f)) : 1.0f;

    int x0 = std::max(0, dirty.x0), y0 = std::max(0, dirty.y0);
    int x1 = std::min(view.w, dirty.x1), y1 = std::min(view.h, dirty.y1);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            uint8_t* p = view.at(x, y);
            float rgb[3] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f};
            if (doHdr) {
                for (int c = 0; c < 3; ++c)
                    rgb[c] = linToSrgb(std::pow(std::max(0.0f, srgbToLin(rgb[c]) * expScale), invGamma));
            }
            if (opts.gamutWarning && isOutOfCmykGamut(rgb[0], rgb[1], rgb[2])) {
                p[0] = 128; p[1] = 128; p[2] = 128;
                continue;
            }
            if (opts.proofColors) applyProofPixel(rgb, opts.proofKind);
            p[0] = to8(rgb[0]); p[1] = to8(rgb[1]); p[2] = to8(rgb[2]);
        }
    }
}

// ---------- View > Guides ----------

int addGuideUnique(Doc& d, bool vertical, float pos) {
    for (const auto& g : d.guides) {
        if (g.vertical == vertical && std::abs(g.pos - pos) < 0.5f) return 0;
    }
    d.guides.push_back({vertical, pos});
    return 1;
}

// after PhotoCraft (crates/engine/src/guide_layout.rs)
int applyGuideLayout(Doc& d, const GuideLayoutOpts& opts) {
    if (opts.clearExisting) d.guides.clear();
    int added = 0;
    float x0 = opts.marginLeft, x1 = (float)d.w - opts.marginRight;
    float y0 = opts.marginTop, y1 = (float)d.h - opts.marginBottom;
    if (opts.marginLeft > 0.0f) added += addGuideUnique(d, true, x0);
    if (opts.marginRight > 0.0f) added += addGuideUnique(d, true, x1);
    if (opts.marginTop > 0.0f) added += addGuideUnique(d, false, y0);
    if (opts.marginBottom > 0.0f) added += addGuideUnique(d, false, y1);

    if (opts.columns > 0 && x1 > x0) {
        float colW = ((x1 - x0) - opts.colGutter * std::max(0, opts.columns - 1)) / (float)opts.columns;
        if (colW > 0.0f) {
            for (int c = 0; c < opts.columns; ++c) {
                float cx0 = x0 + c * (colW + opts.colGutter);
                float cx1 = cx0 + colW;
                added += addGuideUnique(d, true, cx0);
                added += addGuideUnique(d, true, cx1);
            }
        }
    }
    if (opts.rows > 0 && y1 > y0) {
        float rowH = ((y1 - y0) - opts.rowGutter * std::max(0, opts.rows - 1)) / (float)opts.rows;
        if (rowH > 0.0f) {
            for (int r = 0; r < opts.rows; ++r) {
                float ry0 = y0 + r * (rowH + opts.rowGutter);
                float ry1 = ry0 + rowH;
                added += addGuideUnique(d, false, ry0);
                added += addGuideUnique(d, false, ry1);
            }
        }
    }
    return added;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds.rs guides_from_shape)
int addGuidesFromShape(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return 0;
    Rect b = MenuLayer::layerContentBounds(d, d.layers[layerIdx]);
    if (b.empty()) return 0;
    int added = 0;
    added += addGuideUnique(d, true, (float)b.x0);
    added += addGuideUnique(d, true, 0.5f * (float)(b.x0 + b.x1));
    added += addGuideUnique(d, true, (float)b.x1);
    added += addGuideUnique(d, false, (float)b.y0);
    added += addGuideUnique(d, false, 0.5f * (float)(b.y0 + b.y1));
    added += addGuideUnique(d, false, (float)b.y1);
    return added;
}

int clearCanvasGuides(Doc& d) {
    if (d.artboards.empty()) {
        int n = (int)d.guides.size();
        d.guides.clear();
        return n;
    }
    int before = (int)d.guides.size();
    d.guides.erase(std::remove_if(d.guides.begin(), d.guides.end(), [&](const DocGuide& g) {
        for (const auto& ab : d.artboards) {
            if (g.vertical && g.pos >= ab.rect.x0 && g.pos <= ab.rect.x1) return false;
            if (!g.vertical && g.pos >= ab.rect.y0 && g.pos <= ab.rect.y1) return false;
        }
        return true;
    }), d.guides.end());
    return before - (int)d.guides.size();
}

} // namespace MenuView
