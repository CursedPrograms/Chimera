// Chimera - Filter Gallery (all 47 filters across 6 categories + effect stack)
// Ported from PhotoCraft (crates/algo/src/artistic.rs & artistic_fx.rs, MIT OR Apache-2.0).
#include "filters.h"
#include "imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

static const float FG_PI = 3.14159265358979323846f;
static const float FG_FRAC_1_SQRT_2 = 0.70710678118654752440f;

template <class F> static void fgParallelRows(int h, const F& fn) {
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
// Metadata for all 47 Filter Gallery filters (crates/algo/src/artistic.rs)
// ===========================================================================

static const char* const FG_CATS[6] = {"Artistic", "Brush Strokes", "Distort", "Sketch", "Stylize", "Texture"};
static const char* const FG_TEX_4[] = {"Canvas", "Brick", "Burlap", "Sandstone"};
static const char* const FG_TEX_GLASS[] = {"Frosted", "Blocks", "Canvas", "Tiny Lens"};
static const char* const FG_LIGHT_BOT[] = {"Bottom", "Bottom Left", "Left", "Top Left", "Top", "Top Right", "Right", "Bottom Right"};
static const char* const FG_LIGHT_TOP[] = {"Top", "Top Right", "Right", "Bottom Right", "Bottom", "Bottom Left", "Left", "Top Left"};
static const char* const FG_BRUSH_TYPES[] = {"Simple", "Light Rough", "Dark Rough", "Wide Sharp", "Wide Blurry", "Sparkle"};
static const char* const FG_DIRS[] = {"Right Diagonal", "Horizontal", "Left Diagonal", "Vertical"};
static const char* const FG_HALFTONE[] = {"Dot", "Circle", "Line"};
static const char* const FG_GRAIN[] = {"Regular", "Soft", "Sprinkles", "Clumped", "Contrasty", "Enlarged", "Stippled", "Horizontal", "Vertical", "Speckle"};

// Helper constructors for compact static metadata table
static constexpr FxGalleryParamDef gpR(const char* key, const char* label, float mn, float mx, float def) {
    return {key, label, FX_GP_RANGE, mn, mx, def, nullptr, 0};
}
static constexpr FxGalleryParamDef gpC(const char* key, const char* label, const char* const* ch, int n) {
    return {key, label, FX_GP_CHOICE, 0.0f, (float)(n - 1), 0.0f, ch, n};
}
static constexpr FxGalleryParamDef gpB(const char* key, const char* label, bool def = false) {
    return {key, label, FX_GP_BOOL, 0.0f, 1.0f, def ? 1.0f : 0.0f, nullptr, 0};
}

// after PhotoCraft (crates/algo/src/artistic.rs gallery! macro)
static const FxGalleryFilterMeta FG_META[47] = {
    // ---- Artistic (0..14) ----
    {"coloredPencil", "Colored Pencil", 0, 3, false, {
        gpR("pencilWidth", "Pencil Width", 1, 24, 4),
        gpR("strokePressure", "Stroke Pressure", 0, 15, 8),
        gpR("paperBrightness", "Paper Brightness", 0, 50, 25)}},
    {"cutout", "Cutout", 0, 3, false, {
        gpR("numberOfLevels", "Number of Levels", 2, 8, 4),
        gpR("edgeSimplicity", "Edge Simplicity", 0, 10, 4),
        gpR("edgeFidelity", "Edge Fidelity", 1, 3, 2)}},
    {"dryBrush", "Dry Brush", 0, 3, false, {
        gpR("brushSize", "Brush Size", 0, 10, 2),
        gpR("brushDetail", "Brush Detail", 0, 10, 8),
        gpR("texture", "Texture", 1, 3, 1)}},
    {"filmGrain", "Film Grain", 0, 3, false, {
        gpR("grain", "Grain", 0, 20, 4),
        gpR("highlightArea", "Highlight Area", 0, 20, 0),
        gpR("intensity", "Intensity", 0, 10, 10)}},
    {"fresco", "Fresco", 0, 3, false, {
        gpR("brushSize", "Brush Size", 0, 10, 2),
        gpR("brushDetail", "Brush Detail", 0, 10, 8),
        gpR("texture", "Texture", 1, 3, 1)}},
    {"neonGlow", "Neon Glow", 0, 2, true, {
        gpR("glowSize", "Glow Size", -24, 24, 5),
        gpR("glowBrightness", "Glow Brightness", 0, 50, 15)}},
    {"paintDaubs", "Paint Daubs", 0, 3, false, {
        gpR("brushSize", "Brush Size", 1, 50, 8),
        gpR("sharpness", "Sharpness", 0, 40, 7),
        gpC("brushType", "Brush Type", FG_BRUSH_TYPES, 6)}},
    {"paletteKnife", "Palette Knife", 0, 3, false, {
        gpR("strokeSize", "Stroke Size", 1, 50, 25),
        gpR("strokeDetail", "Stroke Detail", 1, 3, 3),
        gpR("softness", "Softness", 0, 10, 0)}},
    {"plasticWrap", "Plastic Wrap", 0, 3, false, {
        gpR("highlightStrength", "Highlight Strength", 0, 20, 15),
        gpR("detail", "Detail", 1, 15, 9),
        gpR("smoothness", "Smoothness", 1, 15, 7)}},
    {"posterEdges", "Poster Edges", 0, 3, false, {
        gpR("edgeThickness", "Edge Thickness", 0, 10, 2),
        gpR("edgeIntensity", "Edge Intensity", 0, 10, 1),
        gpR("posterization", "Posterization", 0, 6, 2)}},
    {"roughPastels", "Rough Pastels", 0, 7, false, {
        gpR("strokeLength", "Stroke Length", 0, 40, 6),
        gpR("strokeDetail", "Stroke Detail", 1, 20, 4),
        gpC("texture", "Texture", FG_TEX_4, 4),
        gpR("scaling", "Scaling", 50, 200, 100),
        gpR("relief", "Relief", 0, 50, 20),
        gpC("light", "Light", FG_LIGHT_BOT, 8),
        gpB("invert", "Invert", false)}},
    {"smudgeStick", "Smudge Stick", 0, 3, false, {
        gpR("strokeLength", "Stroke Length", 0, 10, 2),
        gpR("highlightArea", "Highlight Area", 0, 20, 0),
        gpR("intensity", "Intensity", 0, 10, 10)}},
    {"sponge", "Sponge", 0, 3, false, {
        gpR("brushSize", "Brush Size", 0, 10, 2),
        gpR("definition", "Definition", 0, 25, 12),
        gpR("smoothness", "Smoothness", 1, 15, 5)}},
    {"underpainting", "Underpainting", 0, 7, false, {
        gpR("brushSize", "Brush Size", 0, 40, 6),
        gpR("textureCoverage", "Texture Coverage", 0, 40, 16),
        gpC("texture", "Texture", FG_TEX_4, 4),
        gpR("scaling", "Scaling", 50, 200, 100),
        gpR("relief", "Relief", 0, 50, 4),
        gpC("light", "Light", FG_LIGHT_TOP, 8),
        gpB("invert", "Invert", false)}},
    {"watercolor", "Watercolor", 0, 3, false, {
        gpR("brushDetail", "Brush Detail", 1, 14, 9),
        gpR("shadowIntensity", "Shadow Intensity", 0, 10, 1),
        gpR("texture", "Texture", 1, 3, 1)}},
    // ---- Brush Strokes (15..22) ----
    {"accentedEdges", "Accented Edges", 1, 3, false, {
        gpR("edgeWidth", "Edge Width", 1, 14, 2),
        gpR("edgeBrightness", "Edge Brightness", 0, 50, 38),
        gpR("smoothness", "Smoothness", 1, 15, 5)}},
    {"angledStrokes", "Angled Strokes", 1, 3, false, {
        gpR("directionBalance", "Direction Balance", 0, 100, 50),
        gpR("strokeLength", "Stroke Length", 3, 50, 15),
        gpR("sharpness", "Sharpness", 0, 10, 3)}},
    {"crosshatch", "Crosshatch", 1, 3, false, {
        gpR("strokeLength", "Stroke Length", 3, 50, 9),
        gpR("sharpness", "Sharpness", 0, 20, 6),
        gpR("strength", "Strength", 1, 3, 1)}},
    {"darkStrokes", "Dark Strokes", 1, 3, false, {
        gpR("balance", "Balance", 0, 10, 5),
        gpR("blackIntensity", "Black Intensity", 0, 10, 6),
        gpR("whiteIntensity", "White Intensity", 0, 10, 2)}},
    {"inkOutlines", "Ink Outlines", 1, 3, false, {
        gpR("strokeLength", "Stroke Length", 1, 50, 4),
        gpR("darkIntensity", "Dark Intensity", 0, 50, 20),
        gpR("lightIntensity", "Light Intensity", 0, 50, 10)}},
    {"spatter", "Spatter", 1, 2, false, {
        gpR("sprayRadius", "Spray Radius", 0, 25, 10),
        gpR("smoothness", "Smoothness", 1, 15, 5)}},
    {"sprayedStrokes", "Sprayed Strokes", 1, 3, false, {
        gpR("strokeLength", "Stroke Length", 0, 20, 12),
        gpR("sprayRadius", "Spray Radius", 0, 25, 7),
        gpC("strokeDirection", "Stroke Direction", FG_DIRS, 4)}},
    {"sumiE", "Sumi-e", 1, 3, false, {
        gpR("strokeWidth", "Stroke Width", 3, 15, 10),
        gpR("strokePressure", "Stroke Pressure", 0, 15, 2),
        gpR("contrast", "Contrast", 0, 40, 16)}},
    // ---- Distort (23..25) ----
    {"diffuseGlow", "Diffuse Glow", 2, 3, false, {
        gpR("graininess", "Graininess", 0, 10, 6),
        gpR("glowAmount", "Glow Amount", 0, 20, 10),
        gpR("clearAmount", "Clear Amount", 0, 20, 15)}},
    {"glass", "Glass", 2, 5, false, {
        gpR("distortion", "Distortion", 0, 20, 5),
        gpR("smoothness", "Smoothness", 1, 15, 3),
        gpC("texture", "Texture", FG_TEX_GLASS, 4),
        gpR("scaling", "Scaling", 50, 200, 100),
        gpB("invert", "Invert", false)}},
    {"oceanRipple", "Ocean Ripple", 2, 2, false, {
        gpR("rippleSize", "Ripple Size", 1, 15, 9),
        gpR("rippleMagnitude", "Ripple Magnitude", 0, 20, 9)}},
    // ---- Sketch (26..39) ----
    {"basRelief", "Bas Relief", 3, 3, false, {
        gpR("detail", "Detail", 1, 15, 13),
        gpR("smoothness", "Smoothness", 1, 15, 3),
        gpC("light", "Light", FG_LIGHT_BOT, 8)}},
    {"chalkCharcoal", "Chalk & Charcoal", 3, 3, false, {
        gpR("charcoalArea", "Charcoal Area", 0, 20, 6),
        gpR("chalkArea", "Chalk Area", 0, 20, 6),
        gpR("strokePressure", "Stroke Pressure", 0, 5, 1)}},
    {"charcoal", "Charcoal", 3, 3, false, {
        gpR("charcoalThickness", "Charcoal Thickness", 1, 7, 1),
        gpR("detail", "Detail", 0, 5, 5),
        gpR("lightDarkBalance", "Light/Dark Balance", 0, 100, 50)}},
    {"chrome", "Chrome", 3, 2, false, {
        gpR("detail", "Detail", 0, 10, 4),
        gpR("smoothness", "Smoothness", 0, 10, 7)}},
    {"conteCrayon", "Conte Crayon", 3, 7, false, {
        gpR("foregroundLevel", "Foreground Level", 1, 15, 11),
        gpR("backgroundLevel", "Background Level", 1, 15, 7),
        gpC("texture", "Texture", FG_TEX_4, 4),
        gpR("scaling", "Scaling", 50, 200, 100),
        gpR("relief", "Relief", 0, 50, 4),
        gpC("light", "Light", FG_LIGHT_TOP, 8),
        gpB("invert", "Invert", false)}},
    {"graphicPen", "Graphic Pen", 3, 3, false, {
        gpR("strokeLength", "Stroke Length", 1, 15, 15),
        gpR("lightDarkBalance", "Light/Dark Balance", 0, 100, 50),
        gpC("strokeDirection", "Stroke Direction", FG_DIRS, 4)}},
    {"halftonePattern", "Halftone Pattern", 3, 3, false, {
        gpR("size", "Size", 1, 12, 1),
        gpR("contrast", "Contrast", 0, 50, 5),
        gpC("patternType", "Pattern Type", FG_HALFTONE, 3)}},
    {"notePaper", "Note Paper", 3, 3, false, {
        gpR("imageBalance", "Image Balance", 0, 50, 25),
        gpR("graininess", "Graininess", 0, 20, 10),
        gpR("relief", "Relief", 0, 25, 11)}},
    {"photocopy", "Photocopy", 3, 2, false, {
        gpR("detail", "Detail", 1, 24, 7),
        gpR("darkness", "Darkness", 1, 50, 8)}},
    {"plaster", "Plaster", 3, 3, false, {
        gpR("imageBalance", "Image Balance", 0, 50, 20),
        gpR("smoothness", "Smoothness", 1, 15, 2),
        gpC("light", "Light", FG_LIGHT_TOP, 8)}},
    {"reticulation", "Reticulation", 3, 3, false, {
        gpR("density", "Density", 0, 50, 12),
        gpR("foregroundLevel", "Foreground Level", 0, 50, 40),
        gpR("backgroundLevel", "Background Level", 0, 50, 5)}},
    {"stamp", "Stamp", 3, 2, false, {
        gpR("lightDarkBalance", "Light/Dark Balance", 0, 50, 25),
        gpR("smoothness", "Smoothness", 1, 50, 5)}},
    {"tornEdges", "Torn Edges", 3, 3, false, {
        gpR("imageBalance", "Image Balance", 0, 50, 25),
        gpR("smoothness", "Smoothness", 1, 15, 11),
        gpR("contrast", "Contrast", 1, 25, 17)}},
    {"waterPaper", "Water Paper", 3, 3, false, {
        gpR("fiberLength", "Fiber Length", 3, 50, 15),
        gpR("brightness", "Brightness", 0, 100, 60),
        gpR("contrast", "Contrast", 0, 100, 80)}},
    // ---- Stylize (40) ----
    {"glowingEdges", "Glowing Edges", 4, 3, false, {
        gpR("edgeWidth", "Edge Width", 1, 14, 2),
        gpR("edgeBrightness", "Edge Brightness", 0, 20, 6),
        gpR("smoothness", "Smoothness", 1, 15, 5)}},
    // ---- Texture (41..46) ----
    {"craquelure", "Craquelure", 5, 3, false, {
        gpR("crackSpacing", "Crack Spacing", 2, 100, 15),
        gpR("crackDepth", "Crack Depth", 0, 10, 6),
        gpR("crackBrightness", "Crack Brightness", 0, 10, 9)}},
    {"grain", "Grain", 5, 3, false, {
        gpR("intensity", "Intensity", 0, 100, 40),
        gpR("contrast", "Contrast", 0, 100, 50),
        gpC("grainType", "Grain Type", FG_GRAIN, 10)}},
    {"mosaicTiles", "Mosaic Tiles", 5, 3, false, {
        gpR("tileSize", "Tile Size", 2, 100, 12),
        gpR("groutWidth", "Grout Width", 1, 15, 3),
        gpR("lightenGrout", "Lighten Grout", 0, 10, 9)}},
    {"patchwork", "Patchwork", 5, 2, false, {
        gpR("squareSize", "Square Size", 0, 10, 4),
        gpR("relief", "Relief", 0, 25, 8)}},
    {"stainedGlass", "Stained Glass", 5, 3, false, {
        gpR("cellSize", "Cell Size", 2, 50, 10),
        gpR("borderThickness", "Border Thickness", 1, 20, 4),
        gpR("lightIntensity", "Light Intensity", 0, 10, 3)}},
    {"texturizer", "Texturizer", 5, 5, false, {
        gpC("texture", "Texture", FG_TEX_4, 4),
        gpR("scaling", "Scaling", 50, 200, 100),
        gpR("relief", "Relief", 0, 50, 4),
        gpC("light", "Light", FG_LIGHT_TOP, 8),
        gpB("invert", "Invert", false)}},
};

int fxGalleryFilterCount() { return 47; }
const FxGalleryFilterMeta& fxGalleryFilterMeta(int idx) { return FG_META[std::clamp(idx, 0, 46)]; }

FxGalleryEffect fxGalleryDefaultEffect(int idx, const uint8_t fg[3], const uint8_t bg[3]) {
    idx = std::clamp(idx, 0, 46);
    FxGalleryEffect e;
    e.filter = idx;
    const FxGalleryFilterMeta& m = FG_META[idx];
    for (int i = 0; i < m.nParams; ++i) e.v[i] = m.params[i].def;
    for (int c = 0; c < 3; ++c) {
        e.fg[c] = fg ? fg[c] / 255.0f : 0.0f;
        e.bg[c] = bg ? bg[c] / 255.0f : 1.0f;
    }
    e.color[0] = 0.0f; e.color[1] = 0.62f; e.color[2] = 1.0f; e.color[3] = 1.0f; // NEON_DEFAULT
    return e;
}

// ===========================================================================
// Pixel helpers (crates/algo/src/artistic_fx.rs & fxutil.rs)
// ===========================================================================

namespace {

using Px = std::array<float, 3>;

static inline float fgLum(const Px& p) { return 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]; }
static inline Px fgMix(const Px& a, const Px& b, float t) {
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}
static inline float fgClamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
static inline float fgRem(float a, float b) { float r = std::fmod(a, b); return r < 0.0f ? r + std::fabs(b) : r; }
static inline int fgRemI(int a, int b) { int r = a % b; return r < 0 ? r + std::abs(b) : r; }
static inline float fgSmooth(float e0, float e1, float x) {
    if (std::fabs(e1 - e0) < 1e-9f) return x >= e1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
static inline float fgPosterize(float v, float levels) {
    const float l = std::max(1.0f, levels - 1.0f);
    return std::round(fgClamp01(v) * l) / l;
}
static inline Px fgSaturate(const Px& p, float k) {
    const float l = fgLum(p);
    return {l + (p[0] - l) * k, l + (p[1] - l) * k, l + (p[2] - l) * k};
}
static inline Px fgNorm3(float x, float y, float z) {
    const float l = std::max(1e-9f, std::sqrt(x * x + y * y + z * z));
    return {x / l, y / l, z / l};
}

struct FgWin {
    int w = 0, h = 0;
    std::vector<Px> c;

    Px at(int x, int y) const {
        const int xx = std::clamp(x, 0, w - 1);
        const int yy = std::clamp(y, 0, h - 1);
        return c[(size_t)yy * w + xx];
    }
    Px sample(float x, float y) const {
        const float fx = std::clamp(x - 0.5f, 0.0f, (float)(w - 1));
        const float fy = std::clamp(y - 0.5f, 0.0f, (float)(h - 1));
        const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
        const int x1 = std::min(w - 1, x0 + 1), y1 = std::min(h - 1, y0 + 1);
        const float ax = fx - (float)x0, ay = fy - (float)y0;
        const Px top = fgMix(c[(size_t)y0 * w + x0], c[(size_t)y0 * w + x1], ax);
        const Px bot = fgMix(c[(size_t)y1 * w + x0], c[(size_t)y1 * w + x1], ax);
        return fgMix(top, bot, ay);
    }
    std::vector<float> lumVec() const {
        std::vector<float> out(c.size());
        for (size_t i = 0; i < c.size(); ++i) out[i] = fgLum(c[i]);
        return out;
    }
};

// Box blur N-channel in-place (Kovesi 3-box Gaussian from fxutil.rs)
static void fgBoxRows(float* buf, int w, int h, int n, int r) {
    if (r <= 0 || w <= 0 || h <= 0) return;
    const double norm = 1.0 / (double)(2 * r + 1);
    fgParallelRows(h, [&](int y) {
        float* row = buf + (size_t)y * w * n;
        std::vector<float> src(row, row + (size_t)w * n);
        double acc[8] = {};
        for (int c = 0; c < n; ++c) {
            double s = 0.0;
            for (int x = -r; x <= r; ++x) s += (double)src[(size_t)std::clamp(x, 0, w - 1) * n + c];
            acc[c] = s;
        }
        for (int x = 0; x < w; ++x) {
            for (int c = 0; c < n; ++c) row[(size_t)x * n + c] = (float)(acc[c] * norm);
            const int hi = std::min(w - 1, x + r + 1);
            const int lo = std::max(0, x - r);
            for (int c = 0; c < n; ++c) acc[c] += (double)src[(size_t)hi * n + c] - (double)src[(size_t)lo * n + c];
        }
    });
}

static void fgBoxCols(float* buf, int w, int h, int n, int r) {
    if (r <= 0 || w <= 0 || h <= 0) return;
    const double norm = 1.0 / (double)(2 * r + 1);
    fgParallelRows(w, [&](int x) {
        std::vector<float> src((size_t)h * n);
        for (int y = 0; y < h; ++y)
            for (int c = 0; c < n; ++c) src[(size_t)y * n + c] = buf[((size_t)y * w + x) * n + c];
        double acc[8] = {};
        for (int c = 0; c < n; ++c) {
            double s = 0.0;
            for (int y = -r; y <= r; ++y) s += (double)src[(size_t)std::clamp(y, 0, h - 1) * n + c];
            acc[c] = s;
        }
        for (int y = 0; y < h; ++y) {
            for (int c = 0; c < n; ++c) buf[((size_t)y * w + x) * n + c] = (float)(acc[c] * norm);
            const int hi = std::min(h - 1, y + r + 1);
            const int lo = std::max(0, y - r);
            for (int c = 0; c < n; ++c) acc[c] += (double)src[(size_t)hi * n + c] - (double)src[(size_t)lo * n + c];
        }
    });
}

static void fgBoxBlurN(float* buf, int w, int h, int n, int r) {
    fgBoxRows(buf, w, h, n, r);
    fgBoxCols(buf, w, h, n, r);
}

static void fgGaussBlurN(float* buf, int w, int h, int n, float sigma) {
    if (sigma < 0.3f) return;
    const float wIdeal = std::sqrt(4.0f * sigma * sigma + 1.0f);
    int wl = (int)std::floor(wIdeal);
    if (wl % 2 == 0) --wl;
    wl = std::max(1, wl);
    const int wu = wl + 2;
    const int m = (int)std::clamp(std::lround((12.0f * sigma * sigma - 3.0f * (float)(wl * wl) - 12.0f * (float)wl - 9.0f) / (-4.0f * (float)wl - 4.0f)), 0l, 3l);
    int radii[3];
    for (int i = 0; i < 3; ++i) radii[i] = (i < m ? (wl - 1) / 2 : (wu - 1) / 2);
    if (radii[0] == 0 && radii[1] == 0 && radii[2] == 0) radii[0] = 1;
    for (int r : radii) fgBoxRows(buf, w, h, n, r);
    for (int r : radii) fgBoxCols(buf, w, h, n, r);
}

static void fgBlur1(std::vector<float>& p, int w, int h, float sigma) { fgGaussBlurN(p.data(), w, h, 1, sigma); }
static void fgBlur3(std::vector<Px>& c, int w, int h, float sigma) { fgGaussBlurN(&c[0][0], w, h, 3, sigma); }

static void fgSobel(const std::vector<float>& p, int w, int h, std::vector<float>& gx, std::vector<float>& gy) {
    gx.assign((size_t)w * h, 0.0f);
    gy.assign((size_t)w * h, 0.0f);
    auto at = [&](int x, int y) { return p[(size_t)std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)]; };
    fgParallelRows(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = (size_t)y * w + x;
            gx[i] = ((at(x + 1, y - 1) + 2.0f * at(x + 1, y) + at(x + 1, y + 1)) -
                     (at(x - 1, y - 1) + 2.0f * at(x - 1, y) + at(x - 1, y + 1))) / 8.0f;
            gy[i] = ((at(x - 1, y + 1) + 2.0f * at(x, y + 1) + at(x + 1, y + 1)) -
                     (at(x - 1, y - 1) + 2.0f * at(x, y - 1) + at(x + 1, y - 1))) / 8.0f;
        }
    });
}

static std::vector<float> fgGradMag(const std::vector<float>& p, int w, int h) {
    std::vector<float> gx, gy;
    fgSobel(p, w, h, gx, gy);
    std::vector<float> out(gx.size());
    for (size_t i = 0; i < gx.size(); ++i) out[i] = std::sqrt(gx[i] * gx[i] + gy[i] * gy[i]);
    return out;
}

static void fgLineBlur(float* buf, int n, int w, int h, int dx, int dy, int r) {
    if (r <= 0 || w <= 0 || h <= 0) return;
    auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h; };
    const double norm = 1.0 / (double)(2 * r + 1);
    std::vector<size_t> idx;
    std::vector<double> vals;
    for (int sy = 0; sy < h; ++sy) {
        for (int sx = 0; sx < w; ++sx) {
            if (inside(sx - dx, sy - dy)) continue;
            idx.clear();
            int x = sx, y = sy;
            while (inside(x, y)) { idx.push_back(((size_t)y * w + x) * n); x += dx; y += dy; }
            const int m = (int)idx.size();
            for (int c = 0; c < n; ++c) {
                vals.resize((size_t)m);
                for (int k = 0; k < m; ++k) vals[(size_t)k] = (double)buf[idx[(size_t)k] + c];
                auto at = [&](int k) { return vals[(size_t)std::clamp(k, 0, m - 1)]; };
                double acc = 0.0;
                for (int k = -r; k <= r; ++k) acc += at(k);
                for (int k = 0; k < m; ++k) {
                    buf[idx[(size_t)k] + c] = (float)(acc * norm);
                    acc += at(k + r + 1) - at(k - r);
                }
            }
        }
    }
}

static void fgKuwahara(FgWin& win, int r) {
    const int h2 = std::max(1, (r + 1) / 2);
    const int w = win.w, h = win.h;
    std::vector<float> m((size_t)w * h * 5);
    for (size_t i = 0; i < win.c.size(); ++i) {
        const float l = fgLum(win.c[i]);
        m[i * 5 + 0] = win.c[i][0]; m[i * 5 + 1] = win.c[i][1]; m[i * 5 + 2] = win.c[i][2];
        m[i * 5 + 3] = l; m[i * 5 + 4] = l * l;
    }
    fgBoxBlurN(m.data(), w, h, 5, h2);
    static const int OFF[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    fgParallelRows(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            float best = std::numeric_limits<float>::max();
            Px col = {0, 0, 0};
            for (int k = 0; k < 4; ++k) {
                const int qx = std::clamp(x + OFF[k][0] * h2, 0, w - 1);
                const int qy = std::clamp(y + OFF[k][1] * h2, 0, h - 1);
                const float* q = &m[((size_t)qy * w + qx) * 5];
                const float var = q[4] - q[3] * q[3];
                if (var < best) { best = var; col = {q[0], q[1], q[2]}; }
            }
            win.c[(size_t)y * w + x] = col;
        }
    });
}

static void fgUnsharp(FgWin& win, float sigma, float amount) {
    if (amount <= 0.0f) return;
    std::vector<Px> b = win.c;
    fgBlur3(b, win.w, win.h, sigma);
    for (size_t i = 0; i < win.c.size(); ++i)
        for (int c = 0; c < 3; ++c) win.c[i][c] += (win.c[i][c] - b[i][c]) * amount;
}

static float fgVnoise(float x, float y, uint32_t seed) {
    const int ix = (int)std::floor(x), iy = (int)std::floor(y);
    const float tx = x - (float)ix, ty = y - (float)iy;
    const float sx = tx * tx * (3.0f - 2.0f * tx), sy = ty * ty * (3.0f - 2.0f * ty);
    auto h = [&](int a, int b) { return fxHash01(a, b, 0u, seed); };
    const float top = h(ix, iy) + (h(ix + 1, iy) - h(ix, iy)) * sx;
    const float bot = h(ix, iy + 1) + (h(ix + 1, iy + 1) - h(ix, iy + 1)) * sx;
    return top + (bot - top) * sy;
}

static float fgFbm(float x, float y, uint32_t seed) {
    return fgVnoise(x, y, seed) * 0.57f + fgVnoise(x * 2.03f, y * 2.03f, seed ^ 0x51u) * 0.29f + fgVnoise(x * 4.1f, y * 4.1f, seed ^ 0xa3u) * 0.14f;
}

static float fgStrokes(int x, int y, int dx, int dy, float len, float wid, uint32_t seed) {
    const float l = std::max(1e-6f, std::hypot((float)dx, (float)dy));
    const float ux = (float)dx / l, uy = (float)dy / l;
    const float u = (float)x * ux + (float)y * uy;
    const float v = -(float)x * uy + (float)y * ux;
    return fgVnoise(u / std::max(0.5f, len), v / std::max(0.3f, wid), seed);
}

static void fgPaintStroke(const FgWin& src, int x, int y, int dx, int dy, float len, float wid, uint32_t seed, Px& colOut, float& tOut) {
    const float l = std::max(1e-6f, std::hypot((float)dx, (float)dy));
    const float ux = (float)dx / l, uy = (float)dy / l;
    len = std::max(1.0f, len); wid = std::max(0.5f, wid);
    const float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
    const float u = fx * ux + fy * uy, v = -fx * uy + fy * ux;
    const int lane = (int)std::floor(v / wid);
    const float off = fxHash01(lane, 0, 0u, seed) * len;
    tOut = fgRem((u + off) / len, 1.0f);
    const float du = (0.5f - tOut) * len;
    colOut = src.sample(fx + du * ux, fy + du * uy);
}

static void fgDirFromIdx(int idx, int& dx, int& dy) {
    switch (idx) {
    case 1: dx = 1; dy = 0; break;  // horizontal
    case 2: dx = 1; dy = 1; break;  // leftDiagonal
    case 3: dx = 0; dy = 1; break;  // vertical
    default: dx = 1; dy = -1; break; // rightDiagonal
    }
}

static std::pair<float, float> fgLightDir(const char* name) {
    const float s = FG_FRAC_1_SQRT_2;
    if (!name) return {0.0f, -1.0f};
    if (std::strcmp(name, "Bottom") == 0) return {0.0f, 1.0f};
    if (std::strcmp(name, "Bottom Left") == 0) return {-s, s};
    if (std::strcmp(name, "Left") == 0) return {-1.0f, 0.0f};
    if (std::strcmp(name, "Top Left") == 0) return {-s, -s};
    if (std::strcmp(name, "Top Right") == 0) return {s, -s};
    if (std::strcmp(name, "Right") == 0) return {1.0f, 0.0f};
    if (std::strcmp(name, "Bottom Right") == 0) return {s, s};
    return {0.0f, -1.0f};
}

static inline float fgShade(float gx, float gy, std::pair<float, float> lt, float k) {
    const float nx = -k * gx, ny = -k * gy, nz = 1.0f;
    const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
    const float ll = std::sqrt(lt.first * lt.first + lt.second * lt.second + 1.0f);
    const float d = (nx * lt.first + ny * lt.second + nz) / (nl * ll);
    return d / (1.0f / ll);
}

static float fgWeave(float x, float y, float p, float noise) {
    const int cx = (int)std::floor(x / p), cy = (int)std::floor(y / p);
    const bool overH = fgRemI(cx + cy, 2) == 0;
    const float u = fgRem(x, p) / p, v = fgRem(y, p) / p;
    const float ridge = overH ? std::sin(v * FG_PI) : std::sin(u * FG_PI);
    const float n = fgVnoise(x / (p * 0.7f), y / (p * 2.0f), 97u);
    return ridge * (1.0f - noise) + n * noise;
}

static float fgTexture(const char* kind, float x, float y, float s) {
    x /= s; y /= s;
    if (!kind) return 0.5f;
    if (std::strcmp(kind, "Brick") == 0) {
        const float bw = 24.0f, bh = 12.0f;
        const int row = (int)std::floor(y / bh);
        const float xo = x + (fgRemI(row, 2) == 0 ? 0.0f : bw * 0.5f);
        const float u = fgRem(xo, bw), v = fgRem(y, bh);
        const float d = std::min(std::min(u, bw - u), std::min(v, bh - v));
        return fgSmooth(0.6f, 2.2f, d) * (0.85f + 0.15f * fgVnoise(x / 3.0f, y / 3.0f, 91u));
    }
    if (std::strcmp(kind, "Burlap") == 0) return fgWeave(x, y, 7.0f, 0.35f);
    if (std::strcmp(kind, "Canvas") == 0) return fgWeave(x, y, 3.5f, 0.18f);
    if (std::strcmp(kind, "Sandstone") == 0) return fgFbm(x / 7.0f, y / 7.0f, 93u) * 0.7f + fxHash01((int)x, (int)y, 0u, 94u) * 0.3f;
    if (std::strcmp(kind, "Blocks") == 0) {
        const float b = 18.0f;
        const float u = fgRem(x, b) / b, v = fgRem(y, b) / b;
        return std::min(1.0f, std::min(std::min(u, 1.0f - u), std::min(v, 1.0f - v)) * 4.0f);
    }
    if (std::strcmp(kind, "Frosted") == 0) return fgFbm(x / 2.5f, y / 2.5f, 95u);
    if (std::strcmp(kind, "Tiny Lens") == 0) {
        const float p = 12.0f;
        const float u = (fgRem(x, p) / p - 0.5f) * 2.0f, v = (fgRem(y, p) / p - 0.5f) * 2.0f;
        return std::sqrt(std::max(0.0f, 1.0f - (u * u + v * v)));
    }
    return 0.5f;
}

template <class WFn>
static void fgTexturizeBy(FgWin& win, const char* kind, float scaling, float relief, const char* light, bool invert, const WFn& wt) {
    if (relief <= 0.0f) return;
    const float s = std::clamp(scaling / 100.0f, 0.5f, 2.0f);
    const auto l = fgLightDir(light);
    const float k = relief / 50.0f * 3.0f;
    const float sign = invert ? -1.0f : 1.0f;
    const int W = win.w, H = win.h;
    fgParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const size_t i = (size_t)y * W + x;
            const float gx = (fgTexture(kind, (float)x + 1.0f, (float)y, s) - fgTexture(kind, (float)x - 1.0f, (float)y, s)) * 0.5f * sign;
            const float gy = (fgTexture(kind, (float)x, (float)y + 1.0f, s) - fgTexture(kind, (float)x, (float)y - 1.0f, s)) * 0.5f * sign;
            const float f = 1.0f + (std::clamp(fgShade(gx, gy, l, k), 0.0f, 2.0f) - 1.0f) * wt(win.c[i]);
            for (int c = 0; c < 3; ++c) win.c[i][c] *= f;
        }
    });
}

static void fgVoronoi(float x, float y, float cell, uint32_t seed, float& d1, float& d2, float& px1, float& py1) {
    const int cx = (int)std::floor(x / cell), cy = (int)std::floor(y / cell);
    d1 = d2 = std::numeric_limits<float>::max();
    px1 = x; py1 = y;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            const float px = ((float)(cx + i) + 0.1f + 0.8f * fxHash01(cx + i, cy + j, 11u, seed)) * cell;
            const float py = ((float)(cy + j) + 0.1f + 0.8f * fxHash01(cx + i, cy + j, 12u, seed)) * cell;
            const float d = std::hypot(px - x, py - y);
            if (d < d1) { d2 = d1; d1 = d; px1 = px; py1 = py; }
            else if (d < d2) { d2 = d; }
        }
    }
}

static inline Px fgHighlights(const Px& p, float l, float area, float intensity) {
    if (area <= 0.0f) return p;
    const float m = fgSmooth(1.0f - area / 20.0f * 0.75f, 1.02f, l) * (1.0f - intensity / 10.0f * 0.6f);
    return {p[0] + (1.0f - p[0]) * m, p[1] + (1.0f - p[1]) * m, p[2] + (1.0f - p[2]) * m};
}

static const std::vector<float>& halftoneDotRanks() {
    static const std::vector<float> ranks = [] {
        static const int N = 128;
        std::vector<float> v((size_t)N * N);
        for (int i = 0; i < N * N; ++i) {
            const float u = ((float)(i % N) + 0.5f) / (float)N;
            const float w = ((float)(i / N) + 0.5f) / (float)N;
            v[(size_t)i] = (std::cos(2.0f * FG_PI * u) + std::cos(2.0f * FG_PI * w)) * 0.5f;
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    return ranks;
}

static std::vector<float> halftoneOffsets(float gain) {
    const float half = 0.5f / std::max(1e-3f, gain);
    auto cover = [&](float tau) {
        const float a = tau - half, z = tau + half;
        const float solid = std::clamp(a, 0.0f, 1.0f);
        const float r0 = std::clamp(a, 0.0f, 1.0f), r1 = std::clamp(z, 0.0f, 1.0f);
        const float ramp = r1 > r0 ? ((0.5f + tau * gain) * (r1 - r0) - 0.5f * gain * (r1 * r1 - r0 * r0)) : 0.0f;
        return solid + ramp;
    };
    std::vector<float> out(256);
    for (int i = 0; i < 256; ++i) {
        if (i == 0) { out[i] = -half - 1.0f; continue; }
        if (i == 255) { out[i] = 1.0f + half + 1.0f; continue; }
        const float target = (float)i / 255.0f;
        float lo = -half - 1.0f, hi = 1.0f + half + 1.0f;
        for (int it = 0; it < 40; ++it) {
            const float mid = (lo + hi) * 0.5f;
            if (cover(mid) < target) lo = mid; else hi = mid;
        }
        out[i] = (lo + hi) * 0.5f;
    }
    return out;
}

// Apply a single Filter Gallery effect (all 47 cases, after PhotoCraft artistic_fx.rs)
static void applyGalleryEffect(const FxGalleryEffect& rawE, FgWin& win, FxBox b) {
    const int idx = std::clamp(rawE.filter, 0, 46);
    const FxGalleryFilterMeta& meta = FG_META[idx];
    float pv[8] = {};
    for (int i = 0; i < meta.nParams; ++i) {
        const auto& pd = meta.params[i];
        float val = std::isfinite(rawE.v[i]) ? rawE.v[i] : pd.def;
        pv[i] = std::clamp(val, pd.minV, pd.maxV);
    }
    auto chName = [&](int pi) -> const char* {
        const auto& pd = meta.params[pi];
        const int ci = std::clamp((int)std::lround(pv[pi]), 0, pd.nChoices - 1);
        return pd.choices[ci];
    };
    const int w = win.w, h = win.h;
    const Px fg = {rawE.fg[0], rawE.fg[1], rawE.fg[2]};
    const Px bg = {rawE.bg[0], rawE.bg[1], rawE.bg[2]};
    const Px glowCol = {rawE.color[0], rawE.color[1], rawE.color[2]};

    switch (idx) {
    case 0: { // Colored Pencil
        const float pw = pv[0], pressure = pv[1] / 15.0f;
        const float pf = 0.7f + 0.3f * pv[2] / 50.0f;
        const Px paper = {bg[0] * pf, bg[1] * pf, bg[2] * pf};
        const auto l = win.lumVec();
        const auto e2 = fgGradMag(l, w, h);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float d = 1.0f - l[i];
            const float h1 = fgStrokes(x, y, 1, 1, 5.0f + pw * 3.0f, 0.5f + pw * 0.45f, 11u);
            const float h2 = fgStrokes(x, y, 1, -1, 5.0f + pw * 3.0f, 0.5f + pw * 0.45f, 12u);
            const float hatch = std::max(h1, h2 * fgSmooth(0.3f, 0.8f, d));
            const float cov = fgClamp01(d * (0.55f + pressure) + e2[i] * 3.0f - (1.0f - hatch) * 0.8f + 0.25f);
            const Px dark = {win.c[i][0] * 0.88f, win.c[i][1] * 0.88f, win.c[i][2] * 0.88f};
            win.c[i] = fgMix(paper, dark, cov);
        }
        break;
    }
    case 1: { // Cutout
        fxCutoutRGB(win.c, w, h, (int)std::lround(pv[0]), pv[1], pv[2]);
        break;
    }
    case 2: // Dry Brush
    case 4: { // Fresco
        const bool fresco = (idx == 4);
        fgKuwahara(win, 1 + (int)pv[0]);
        fgUnsharp(win, 1.0f, fresco ? 0.9f : 0.5f);
        const float levels = 3.0f + pv[1];
        const float amp = 0.02f + (pv[2] - 1.0f) * 0.05f;
        std::vector<float> l;
        if (fresco) l = fgGradMag(win.lumVec(), w, h);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float n = (fxHash01(x, y, 0u, 21u) - 0.5f) * amp;
            Px p;
            for (int c = 0; c < 3; ++c) p[c] = fgPosterize(win.c[i][c], levels) * 0.6f + win.c[i][c] * 0.4f + n;
            if (fresco) {
                const float ek = 1.0f - fgClamp01(l[i] * 2.5f) * 0.6f;
                for (int c = 0; c < 3; ++c) p[c] = std::pow(fgClamp01((p[c] - 0.5f) * 1.3f + 0.45f), 1.15f) * ek;
            }
            win.c[i] = p;
        }
        break;
    }
    case 3: { // Film Grain
        const float grain = pv[0] / 20.0f, area = pv[1], inten = pv[2];
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float l = fgLum(win.c[i]);
            const float n = (fxHash01(x, y, 0u, 31u) - 0.5f) * grain * 0.5f * (0.3f + 2.8f * l * (1.0f - l));
            const Px q = {win.c[i][0] + n, win.c[i][1] + n, win.c[i][2] + n};
            win.c[i] = fgHighlights(q, l, area, inten);
        }
        break;
    }
    case 5: { // Neon Glow
        const float sz = pv[0], br = pv[1] / 50.0f;
        const auto l = win.lumVec();
        std::vector<float> m(l.size());
        for (size_t i = 0; i < l.size(); ++i) m[i] = sz >= 0.0f ? l[i] : (1.0f - l[i]);
        fgBlur1(m, w, h, std::fabs(sz) * 0.6f + 0.5f);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const Px base = fgMix(fg, bg, l[i]);
            const float k = fgClamp01(m[i] * 1.2f) * br * 2.0f;
            for (int c = 0; c < 3; ++c) win.c[i][c] = 1.0f - (1.0f - base[c]) * (1.0f - fgClamp01(glowCol[c] * k));
        }
        break;
    }
    case 6: { // Paint Daubs
        const int ty = (int)std::lround(pv[2]);
        const bool wide = (ty == 3 || ty == 4);
        fgKuwahara(win, std::max(1, (int)(pv[0] * 0.5f * (wide ? 1.5f : 1.0f))));
        const float sharp = pv[1] / 40.0f;
        if (ty == 4) fgBlur3(win.c, w, h, 1.5f);
        else if (ty == 3) fgUnsharp(win, 1.5f, sharp * 4.0f);
        else fgUnsharp(win, 1.2f, sharp * 2.5f);
        if (ty == 1 || ty == 2 || ty == 5) {
            std::vector<float> edges;
            if (ty == 5) edges = fgGradMag(win.lumVec(), w, h);
            for (size_t i = 0; i < win.c.size(); ++i) {
                const int x = (int)(i % w), y = (int)(i / w);
                const float n = fgFbm((float)x / 2.0f, (float)y / 2.0f, 41u) - 0.5f;
                if (ty == 1) for (int c = 0; c < 3; ++c) win.c[i][c] += std::max(0.0f, n) * 0.35f;
                else if (ty == 2) for (int c = 0; c < 3; ++c) win.c[i][c] *= (1.0f - std::max(0.0f, n) * 0.7f);
                else {
                    const float sp = fgClamp01(edges[i] * 4.0f) * fgSmooth(0.75f, 0.95f, fxHash01(x, y, 0u, 42u)) * 0.8f;
                    for (int c = 0; c < 3; ++c) win.c[i][c] += sp;
                }
            }
        }
        break;
    }
    case 7: { // Palette Knife
        fgKuwahara(win, std::max(1, (int)(pv[0] / 3.0f)));
        const float levels = 2.0f + pv[1] * 3.0f;
        for (Px& p : win.c) for (int c = 0; c < 3; ++c) p[c] = fgPosterize(p[c], levels) * 0.5f + p[c] * 0.5f;
        fgBlur3(win.c, w, h, pv[2] * 0.5f);
        break;
    }
    case 8: { // Plastic Wrap
        const float hs = pv[0] / 20.0f;
        auto l = win.lumVec();
        fgBlur1(l, w, h, 0.5f + pv[2] * 0.5f + (15.0f - pv[1]) * 0.2f);
        std::vector<float> gx, gy;
        fgSobel(l, w, h, gx, gy);
        const Px lv = fgNorm3(-0.45f, -0.65f, 1.0f);
        const Px hv = fgNorm3(lv[0], lv[1], lv[2] + 1.0f);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const Px n = fgNorm3(-14.0f * gx[i], -14.0f * gy[i], 1.0f);
            const float ndh = std::max(0.0f, n[0] * hv[0] + n[1] * hv[1] + n[2] * hv[2]);
            const float tilt = 1.0f - n[2];
            const float spec = std::pow(ndh, 30.0f) * fgSmooth(0.01f, 0.12f, tilt) + fgSmooth(0.25f, 0.6f, tilt) * 0.25f;
            for (int c = 0; c < 3; ++c) win.c[i][c] = win.c[i][c] * 0.88f + spec * hs * 1.3f;
        }
        break;
    }
    case 9: { // Poster Edges
        auto l = win.lumVec();
        fgBlur1(l, w, h, 0.6f + pv[0] * 0.6f);
        const auto edge = fgGradMag(l, w, h);
        const float inten = pv[1] / 10.0f, levels = pv[2] + 2.0f;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float ink = fgSmooth(0.015f, 0.06f, edge[i] * (1.0f + inten * 3.0f)) * (0.55f + inten * 0.45f);
            for (int c = 0; c < 3; ++c) win.c[i][c] = fgPosterize(win.c[i][c], levels) * (1.0f - ink);
        }
        break;
    }
    case 10: { // Rough Pastels
        const float len = pv[0], det = (pv[1] - 1.0f) / 19.0f;
        if (len >= 1.0f) {
            FgWin src = win;
            fgBlur3(src.c, w, h, 0.6f + (1.0f - det) * 1.2f);
            for (size_t i = 0; i < win.c.size(); ++i) {
                const int x = (int)(i % w), y = (int)(i / w);
                Px c; float t;
                fgPaintStroke(src, x, y, 1, -1, 2.0f + len, 1.5f, 51u, c, t);
                const float n = (fgStrokes(x, y, 1, -1, 2.0f + len * 0.5f, 0.8f, 52u) - 0.5f) * 0.12f + (0.5f - std::fabs(t - 0.5f)) * 0.06f;
                const Px m = fgMix(c, win.c[i], det * 0.6f);
                win.c[i] = {m[0] + n, m[1] + n, m[2] + n};
            }
        }
        fgTexturizeBy(win, chName(2), pv[3], pv[4], chName(5), pv[6] != 0.0f, [](const Px& p) { return 0.15f + 0.85f * (1.0f - fgClamp01(fgLum(p))); });
        break;
    }
    case 11: { // Smudge Stick
        fgLineBlur(&win.c[0][0], 3, w, h, 1, 1, (int)(pv[0] * 1.5f));
        const float area = pv[1], inten = pv[2];
        for (Px& p : win.c) {
            const float l = fgLum(p);
            const float k = 0.7f + 0.3f * l;
            p = fgHighlights({p[0] * k, p[1] * k, p[2] * k}, l, area, inten);
        }
        break;
    }
    case 12: { // Sponge
        fgKuwahara(win, 1 + (int)pv[0]);
        const float def = pv[1] / 25.0f, sc = 1.5f + pv[2] * 0.5f;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float hole = fgSmooth(0.58f, 0.75f, fgFbm((float)x / sc, (float)y / sc, 61u));
            const float fk = 1.0f - hole * def * 0.4f;
            for (int c = 0; c < 3; ++c) win.c[i][c] = fgClamp01((win.c[i][c] - 0.5f) * (1.0f + def * 0.6f) + 0.5f) * fk;
        }
        break;
    }
    case 13: { // Underpainting
        const std::vector<Px> orig = win.c;
        fgBlur3(win.c, w, h, 0.5f + pv[0] * 0.4f);
        for (size_t i = 0; i < win.c.size(); ++i) win.c[i] = fgSaturate(fgMix(orig[i], win.c[i], 0.8f), 1.15f);
        const float cov = pv[1] / 40.0f;
        fgTexturizeBy(win, chName(2), pv[3], pv[4] * (0.5f + cov * 1.5f), chName(5), pv[6] != 0.0f, [](const Px&) { return 1.0f; });
        break;
    }
    case 14: { // Watercolor
        fgKuwahara(win, 1 + (int)((15.0f - pv[0]) / 2.5f));
        const float sh = pv[1] / 10.0f, amp = (pv[2] - 1.0f) * 0.04f;
        const auto edge = fgGradMag(win.lumVec(), w, h);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float n = (fgFbm((float)x / 3.0f, (float)y / 3.0f, 71u) - 0.5f) * amp;
            const float k = 1.0f - fgClamp01(edge[i] * (3.0f + sh * 8.0f)) * 0.6f;
            const Px sat = fgSaturate(win.c[i], 1.2f);
            for (int c = 0; c < 3; ++c) win.c[i][c] = std::pow(fgClamp01(sat[c] * k + n), 1.1f + sh * 0.6f);
        }
        break;
    }
    case 15: { // Accented Edges
        auto l = win.lumVec();
        fgBlur1(l, w, h, 0.4f + pv[2] * 0.3f);
        auto edge = fgGradMag(l, w, h);
        fgBlur1(edge, w, h, pv[0] * 0.5f);
        const float eb = pv[1] / 50.0f;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float k = fgClamp01(edge[i] * 6.0f);
            if (eb >= 0.5f) for (int c = 0; c < 3; ++c) win.c[i][c] += (1.0f - win.c[i][c]) * k * (eb - 0.5f) * 2.0f;
            else for (int c = 0; c < 3; ++c) win.c[i][c] *= (1.0f - k * (0.5f - eb) * 2.0f);
        }
        break;
    }
    case 16: { // Angled Strokes
        const float bal = pv[0] / 100.0f, len = std::max(3.0f, pv[1]);
        FgWin src = win;
        fgBlur3(src.c, w, h, 0.8f);
        const auto l = src.lumVec();
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float k = fgSmooth(1.0f - bal - 0.05f, 1.0f - bal + 0.05f, l[i]);
            Px down, up; float t1, t2;
            fgPaintStroke(src, x, y, 1, 1, len, 2.0f, 83u, down, t1);
            fgPaintStroke(src, x, y, 1, -1, len, 2.0f, 84u, up, t2);
            const float n = (fgStrokes(x, y, 1, 1, len * 0.5f, 0.7f, 85u) - 0.5f) * (1.0f - k) +
                            (fgStrokes(x, y, 1, -1, len * 0.5f, 0.7f, 86u) - 0.5f) * k;
            const Px m = fgMix(down, up, k);
            win.c[i] = {m[0] + n * 0.1f, m[1] + n * 0.1f, m[2] + n * 0.1f};
        }
        fgUnsharp(win, 1.0f, 0.2f + pv[2] / 10.0f * 2.3f);
        break;
    }
    case 17: { // Crosshatch
        const int r = (int)(pv[0] / 3.0f);
        const float st = pv[2];
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float n = (fxHash01((int)(i % w), (int)(i / w), 0u, 81u) - 0.5f) * 0.12f * st;
            for (int c = 0; c < 3; ++c) win.c[i][c] += n;
        }
        std::vector<Px> a = win.c;
        fgLineBlur(&a[0][0], 3, w, h, 1, 1, r);
        fgLineBlur(&win.c[0][0], 3, w, h, 1, -1, r);
        for (size_t i = 0; i < win.c.size(); ++i) win.c[i] = fgMix(a[i], win.c[i], 0.5f);
        fgUnsharp(win, 1.0f, pv[1] / 20.0f * 3.0f);
        break;
    }
    case 18: { // Dark Strokes
        const float bal = pv[0] / 10.0f, bi = pv[1] / 10.0f, wi = pv[2] / 10.0f;
        const auto l = win.lumVec();
        std::vector<Px> a = win.c;
        fgLineBlur(&a[0][0], 3, w, h, 1, 1, 3);
        fgLineBlur(&win.c[0][0], 3, w, h, 1, -1, 8);
        const float t = 0.25f + bal * 0.5f;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const Px d = {a[i][0] * (1.0f - bi * 0.85f), a[i][1] * (1.0f - bi * 0.85f), a[i][2] * (1.0f - bi * 0.85f)};
            const Px li = {win.c[i][0] + (1.0f - win.c[i][0]) * wi * 0.5f,
                           win.c[i][1] + (1.0f - win.c[i][1]) * wi * 0.5f,
                           win.c[i][2] + (1.0f - win.c[i][2]) * wi * 0.5f};
            win.c[i] = fgMix(d, li, fgSmooth(t - 0.1f, t + 0.1f, l[i]));
        }
        break;
    }
    case 19: { // Ink Outlines
        const float di = pv[1] / 50.0f, li = pv[2] / 50.0f;
        const auto l = win.lumVec();
        const auto edge = fgGradMag(l, w, h);
        fgLineBlur(&win.c[0][0], 3, w, h, 1, 1, (int)(pv[0] * 0.5f));
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float ink = fgClamp01(fgClamp01(edge[i] * 5.0f) * di * 1.5f);
            const float lt = fgSmooth(0.5f, 1.0f, l[i]) * li;
            const float dk = fgSmooth(0.5f, 0.0f, l[i]) * di * 0.8f;
            for (int c = 0; c < 3; ++c) win.c[i][c] = (win.c[i][c] + (1.0f - win.c[i][c]) * lt) * (1.0f - dk) * (1.0f - ink);
        }
        break;
    }
    case 20: { // Spatter
        const float rad = pv[0], feat = 1.0f + pv[1] * 0.35f;
        const float reach = std::min(rad, rad * 1.2f / feat);
        const FgWin src = win;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float dx = (fgFbm((float)x / feat, (float)y / feat, 91u) - 0.5f) * 3.0f * reach;
            const float dy = (fgFbm((float)x / feat, (float)y / feat, 92u) - 0.5f) * 3.0f * reach;
            win.c[i] = src.sample((float)x + 0.5f + dx, (float)y + 0.5f + dy);
        }
        break;
    }
    case 21: { // Sprayed Strokes
        const float rad = pv[1];
        const FgWin src = win;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float dx = (fgVnoise((float)x / 1.2f, (float)y / 1.2f, 91u) - 0.5f) * 2.0f * rad;
            const float dy = (fgVnoise((float)x / 1.2f, (float)y / 1.2f, 92u) - 0.5f) * 2.0f * rad;
            win.c[i] = src.sample((float)x + 0.5f + dx, (float)y + 0.5f + dy);
        }
        int dx, dy; fgDirFromIdx((int)std::lround(pv[2]), dx, dy);
        fgLineBlur(&win.c[0][0], 3, w, h, dx, dy, (int)(pv[0] * 0.5f));
        break;
    }
    case 22: { // Sumi-e
        const float sw = pv[0], pr = pv[1] / 15.0f, con = pv[2] / 40.0f;
        fgBlur3(win.c, w, h, sw * 0.2f);
        fgLineBlur(&win.c[0][0], 3, w, h, 1, 1, (int)(sw * 0.5f));
        for (Px& p : win.c) {
            const float l = fgLum(p);
            const float ink = std::pow(fgSmooth(0.65f, 0.15f, l), 1.0f - pr * 0.5f);
            const float fk = 1.0f - ink * 0.9f * (0.5f + con);
            for (int c = 0; c < 3; ++c) p[c] = fgClamp01((p[c] - 0.5f) * (1.0f + con) + 0.5f) * fk;
        }
        break;
    }
    case 23: { // Diffuse Glow
        const float gr = pv[0] / 10.0f, ga = pv[1] / 20.0f, ca = pv[2] / 20.0f;
        const float thr = 0.2f + ca * 0.7f;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float l = fgLum(win.c[i]);
            float m = fgSmooth(thr - 0.3f, thr + 0.1f, l) * ga * 1.4f;
            if (fxHash01(x, y, 0u, 101u) < gr * 0.3f * (m + 0.15f)) m += 0.5f;
            win.c[i] = fgMix(win.c[i], bg, fgClamp01(m));
        }
        break;
    }
    case 24: { // Glass
        const float dist = pv[0], step = 0.5f + pv[1] * 0.5f;
        const char* kind = chName(2);
        const float s = std::clamp(pv[3] / 100.0f, 0.5f, 2.0f);
        const float sign = pv[4] != 0.0f ? -1.0f : 1.0f;
        const float mx = dist * 2.0f;
        const FgWin src = win;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float fx = (float)(i % w), fy = (float)(i / w);
            const float gx = fgTexture(kind, fx + step, fy, s) - fgTexture(kind, fx - step, fy, s);
            const float gy = fgTexture(kind, fx, fy + step, s) - fgTexture(kind, fx, fy - step, s);
            const float dx = std::clamp(gx * sign * dist * 3.0f, -mx, mx);
            const float dy = std::clamp(gy * sign * dist * 3.0f, -mx, mx);
            win.c[i] = src.sample(fx + 0.5f + dx, fy + 0.5f + dy);
        }
        break;
    }
    case 25: { // Ocean Ripple
        const float s = 2.0f + pv[0] * 1.2f, mag = pv[1] * 0.9f;
        const FgWin src = win;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float dx = (fgVnoise((float)x / s, (float)y / s, 111u) - 0.5f) * 2.0f * mag;
            const float dy = (fgVnoise((float)x / s, (float)y / s, 112u) - 0.5f) * 2.0f * mag;
            win.c[i] = src.sample((float)x + 0.5f + dx, (float)y + 0.5f + dy);
        }
        break;
    }
    case 26: { // Bas Relief
        auto l = win.lumVec();
        const auto orig = l;
        fgBlur1(l, w, h, 0.3f + pv[1] * 0.5f + (15.0f - pv[0]) * 0.12f);
        std::vector<float> gx, gy; fgSobel(l, w, h, gx, gy);
        const auto lt = fgLightDir(chName(2));
        const float k = 3.0f + pv[0] * 0.4f;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float t = fgClamp01(orig[i] * 0.5f + 0.25f + k * -(gx[i] * lt.first + gy[i] * lt.second));
            win.c[i] = fgMix(fg, bg, t);
        }
        break;
    }
    case 27: { // Chalk & Charcoal
        const float ca = pv[0] / 20.0f, ch = pv[1] / 20.0f, pr = pv[2] / 5.0f;
        const Px mid = fgMix(fg, bg, 0.5f);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float l = fgLum(win.c[i]);
            const float cn = fgStrokes(x, y, 1, 1, 9.0f, 0.9f, 121u) - 0.5f;
            const float kn = fgStrokes(x, y, 1, -1, 9.0f, 0.9f, 122u) - 0.5f;
            const float cc = fgSmooth(0.25f, 0.6f, (1.0f - l) * (0.4f + ca * 1.2f) + cn * (0.6f + pr * 0.4f) - 0.15f);
            const float kc = fgSmooth(0.25f, 0.6f, l * (0.4f + ch * 1.2f) + kn * (0.6f + pr * 0.4f) - 0.15f);
            win.c[i] = fgMix(fgMix(mid, fg, cc), bg, kc * (1.0f - cc));
        }
        break;
    }
    case 28: { // Charcoal
        const float th = pv[0], det = pv[1] / 5.0f, bal = pv[2] / 100.0f;
        auto l = win.lumVec(); fgBlur1(l, w, h, 1.0f);
        const auto edge = fgGradMag(l, w, h);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float sn = fgStrokes(x, y, 1, 1, 8.0f + th * 3.0f, 0.6f + th * 0.5f, 131u) - 0.5f;
            const float cov = fgSmooth(1.0f - bal - 0.2f, 1.0f - bal + 0.2f, 1.0f - l[i] + sn * 0.6f) + fgClamp01(edge[i] * det * 6.0f);
            win.c[i] = fgMix(bg, fg, fgClamp01(cov));
        }
        break;
    }
    case 29: { // Chrome
        const float det = pv[0] / 10.0f, sm = pv[1] / 10.0f;
        auto l = win.lumVec(); fgBlur1(l, w, h, 1.0f + sm * 4.0f);
        const auto edge = fgGradMag(l, w, h);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float v = 0.5f + 0.5f * std::sin((l[i] * (2.5f + det * 3.0f) + edge[i] * 6.0f) * 2.0f * FG_PI);
            const float g = fgSmooth(0.05f, 0.95f, v);
            win.c[i] = {g, g, g};
        }
        break;
    }
    case 30: { // Conte Crayon
        const float fl = pv[0] / 15.0f, bl = pv[1] / 15.0f;
        const Px mid = fgMix(fg, bg, 0.5f);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float l = fgLum(win.c[i]);
            const float sn = fgStrokes(x, y, 1, -1, 7.0f, 1.0f, 141u) - 0.5f;
            const float cf = fgClamp01((0.6f - l) * 2.0f * fl * 1.4f + sn * 0.5f);
            const float cb = fgClamp01((l - 0.4f) * 2.0f * bl * 1.4f - sn * 0.5f);
            win.c[i] = fgMix(fgMix(mid, fg, cf), bg, cb * (1.0f - cf));
        }
        fgTexturizeBy(win, chName(2), pv[3], pv[4], chName(5), pv[6] != 0.0f, [](const Px&) { return 1.0f; });
        break;
    }
    case 31: { // Graphic Pen
        const int r = (int)(pv[0] * 0.5f);
        const float bal = pv[1] / 100.0f;
        const auto l = win.lumVec();
        std::vector<float> n(win.c.size());
        for (size_t i = 0; i < win.c.size(); ++i) n[i] = fxHash01((int)(i % w), (int)(i / w), 0u, 151u);
        int dx, dy; fgDirFromIdx((int)std::lround(pv[2]), dx, dy);
        fgLineBlur(n.data(), 1, w, h, dx, dy, r);
        const float sd = 0.2887f / std::sqrt((float)(2 * r + 1));
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float t = l[i] + ((n[i] - 0.5f) / sd) * 0.16f;
            win.c[i] = fgMix(bg, fg, fgSmooth(bal + 0.04f, bal - 0.04f, t));
        }
        break;
    }
    case 32: { // Halftone Pattern
        const float cell = 1.5f + 2.0f * std::clamp(pv[0], 1.0f, 12.0f);
        const float gain = 0.5f + pv[1] * 0.6f;
        const auto offsets = halftoneOffsets(gain);
        auto l = win.lumVec();
        fgBlur1(l, w, h, cell * 0.15f);
        const float cx = (float)(b.x0 + b.x1) * 0.5f, cy = (float)(b.y0 + b.y1) * 0.5f;
        const int ty = (int)std::lround(pv[2]);
        const auto& dots = halftoneDotRanks();
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float fx = (float)(i % w) + 0.5f, fy = (float)(i / w) + 0.5f;
            auto band = [&](float t) { return std::fabs(fgRem(t / cell, 1.0f) - 0.5f) * 2.0f; };
            float spot = 0.0f;
            if (ty == 1) spot = band(std::hypot(fx - cx, fy - cy));
            else if (ty == 2) spot = band(fy);
            else {
                const float rx = (fx + fy) * FG_FRAC_1_SQRT_2, ry = (fy - fx) * FG_FRAC_1_SQRT_2;
                const float u = fgRem(rx / cell, 1.0f), v = fgRem(ry / cell, 1.0f);
                const float f = (std::cos(2.0f * FG_PI * u) + std::cos(2.0f * FG_PI * v)) * 0.5f;
                const size_t k = (size_t)(std::lower_bound(dots.begin(), dots.end(), f) - dots.begin());
                spot = (float)k / (float)std::max<size_t>(1, dots.size());
            }
            const float tone = fgClamp01(1.0f - l[i]) * (float)(offsets.size() - 1);
            const size_t k = std::min(offsets.size() - 1, (size_t)std::floor(tone));
            const size_t k1 = std::min(offsets.size() - 1, k + 1);
            const float level = offsets[k] + (offsets[k1] - offsets[k]) * (tone - std::floor(tone));
            const float ink = fgClamp01(0.5f + (level - spot) * gain);
            win.c[i] = fgMix(bg, fg, ink);
        }
        break;
    }
    case 33: { // Note Paper
        const float bal = pv[0] / 50.0f, gr = pv[1] / 20.0f, rel = pv[2] / 25.0f;
        auto l = win.lumVec(); fgBlur1(l, w, h, 1.0f);
        std::vector<float> m(l.size());
        for (size_t i = 0; i < l.size(); ++i) m[i] = fgSmooth(bal - 0.05f, bal + 0.05f, l[i]);
        fgBlur1(m, w, h, 1.2f);
        std::vector<float> gx, gy; fgSobel(m, w, h, gx, gy);
        const auto lt = fgLightDir("Top Left");
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float n = (fxHash01((int)(i % w), (int)(i / w), 0u, 161u) - 0.5f) * gr * 0.3f;
            const float f = std::clamp(fgShade(gx[i], gy[i], lt, rel * 6.0f), 0.0f, 2.0f);
            const Px col = fgMix(fg, bg, m[i]);
            win.c[i] = {(col[0] + n) * f, (col[1] + n) * f, (col[2] + n) * f};
        }
        break;
    }
    case 34: { // Photocopy
        const float det = pv[0], dk = pv[1] / 50.0f;
        const auto l = win.lumVec();
        auto bl = l; fgBlur1(bl, w, h, 1.0f + det * 0.5f);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float hp = l[i] - bl[i];
            const float ink = fgSmooth(0.0f, 0.06f, -hp * (1.0f + dk * 8.0f)) + fgSmooth(0.35f, 0.05f, l[i]) * dk * 1.5f;
            win.c[i] = fgMix(bg, fg, fgClamp01(ink));
        }
        break;
    }
    case 35: { // Plaster
        const float bal = pv[0] / 50.0f;
        auto l = win.lumVec(); fgBlur1(l, w, h, 0.5f + pv[1] * 0.8f);
        std::vector<float> m(l.size());
        for (size_t i = 0; i < l.size(); ++i) m[i] = fgSmooth(bal + 0.1f, bal - 0.1f, l[i]);
        fgBlur1(m, w, h, 1.5f);
        std::vector<float> gx, gy; fgSobel(m, w, h, gx, gy);
        const auto lt = fgLightDir(chName(2));
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float f = std::clamp(fgShade(gx[i], gy[i], lt, 6.0f), 0.0f, 2.0f);
            const Px col = fgMix(bg, fg, m[i] * 0.6f);
            win.c[i] = {col[0] * f, col[1] * f, col[2] * f};
        }
        break;
    }
    case 36: { // Reticulation
        const float den = pv[0] / 50.0f, fl = pv[1] / 50.0f, bl = pv[2] / 50.0f;
        const Px inkC = fgMix(bg, fg, 0.3f + fl * 0.7f);
        const Px paper = fgMix(bg, fg, bl * 0.6f);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float n = 0.5f * fxHash01(x, y, 0u, 171u) + 0.5f * fgVnoise((float)x / 1.8f, (float)y / 1.8f, 172u);
            const float t = (1.0f - fgLum(win.c[i])) + (n - 0.5f) * (0.4f + den * 1.2f);
            win.c[i] = fgMix(paper, inkC, fgSmooth(0.45f, 0.55f, t));
        }
        break;
    }
    case 37: { // Stamp
        const float bal = pv[0] / 50.0f;
        auto l = win.lumVec(); fgBlur1(l, w, h, 0.3f + pv[1] * 0.3f);
        for (size_t i = 0; i < win.c.size(); ++i) win.c[i] = fgMix(bg, fg, fgSmooth(bal + 0.02f, bal - 0.02f, l[i]));
        break;
    }
    case 38: { // Torn Edges
        const float bal = pv[0] / 50.0f, sm = pv[1], con = pv[2];
        auto l = win.lumVec(); fgBlur1(l, w, h, 1.0f);
        const float rough = (16.0f - sm) / 15.0f * 0.35f, aa = 0.25f / con;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float t = l[i] + (fgFbm((float)x / 2.0f, (float)y / 2.0f, 181u) - 0.5f) * rough;
            win.c[i] = fgMix(bg, fg, fgSmooth(bal + aa, bal - aa, t));
        }
        break;
    }
    case 39: { // Water Paper
        const float fl = std::clamp(pv[0], 3.0f, 50.0f), br = pv[1] / 100.0f, co = pv[2] / 100.0f;
        const int r = (int)(fl / 6.0f);
        fgLineBlur(&win.c[0][0], 3, w, h, 1, 0, r);
        fgLineBlur(&win.c[0][0], 3, w, h, 0, 1, r);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            const float fib = std::max(fgStrokes(x, y, 1, 0, fl, 1.0f, 191u), fgStrokes(x, y, 0, 1, fl, 1.0f, 192u));
            for (int c = 0; c < 3; ++c) win.c[i][c] = (win.c[i][c] * (0.85f + 0.25f * fib) - 0.5f) * (co * 1.6f + 0.2f) + 0.5f + (br - 0.5f) * 0.8f;
        }
        break;
    }
    case 40: { // Glowing Edges
        fgBlur3(win.c, w, h, 0.3f + pv[2] * 0.25f);
        std::vector<Px> e3(win.c.size(), {0, 0, 0});
        for (int c = 0; c < 3; ++c) {
            std::vector<float> pl(win.c.size());
            for (size_t i = 0; i < win.c.size(); ++i) pl[i] = win.c[i][c];
            const auto gm = fgGradMag(pl, w, h);
            for (size_t i = 0; i < win.c.size(); ++i) e3[i][c] = gm[i];
        }
        fgBlur3(e3, w, h, pv[0] * 0.4f);
        const float k = 2.0f + pv[1] * 1.2f;
        for (size_t i = 0; i < win.c.size(); ++i)
            for (int c = 0; c < 3; ++c) win.c[i][c] = fgClamp01(e3[i][c] * k);
        break;
    }
    case 41: { // Craquelure
        const float cell = pv[0] * 1.3f + 1.0f, dep = pv[1] / 10.0f, bri = pv[2] / 10.0f;
        const float width = 0.8f + dep * 0.8f;
        const auto lt = fgLightDir("Top Left");
        auto crack = [&](float x, float y) {
            float d1, d2, px1, py1;
            fgVoronoi(x, y, cell, 201u, d1, d2, px1, py1);
            return 1.0f - fgSmooth(0.0f, width, d2 - d1);
        };
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float fx = (float)(i % w) + 0.5f, fy = (float)(i / w) + 0.5f;
            const float c0 = crack(fx, fy);
            const float gx = crack(fx + 1.0f, fy) - c0, gy = crack(fx, fy + 1.0f) - c0;
            const float f = std::clamp(fgShade(-gx, -gy, lt, dep * 2.0f), 0.0f, 2.0f);
            const float k = (0.55f + bri * 0.5f) * (1.0f - c0 * dep * 0.6f) * f;
            for (int c = 0; c < 3; ++c) win.c[i][c] *= k;
        }
        break;
    }
    case 42: { // Grain
        const float it = pv[0] / 100.0f, co = pv[1] / 100.0f;
        const int ty = (int)std::lround(pv[2]);
        for (size_t i = 0; i < win.c.size(); ++i) {
            const int x = (int)(i % w), y = (int)(i / w);
            auto hc = [&](uint32_t c) { return fxHash01(x, y, c, 211u) - 0.5f; };
            const Px p = win.c[i];
            Px q = p;
            if (ty == 1) q = {p[0] + hc(0) * it * 0.4f, p[1] + hc(1) * it * 0.4f, p[2] + hc(2) * it * 0.4f};
            else if (ty == 2) q = fxHash01(x, y, 3u, 211u) < it * 0.15f ? bg : p;
            else if (ty == 3) { const float n = (fgVnoise((float)x / 2.0f, (float)y / 2.0f, 212u) - 0.5f) * it * 1.2f; q = {p[0] + n, p[1] + n, p[2] + n}; }
            else if (ty == 4) { const float n = hc(4) * it * 0.5f; for (int c = 0; c < 3; ++c) q[c] = (p[c] - 0.5f) * (1.0f + it * 2.0f) + 0.5f + n; }
            else if (ty == 5) q = {p[0] + (fgVnoise((float)x / 3.0f, (float)y / 3.0f, 213u) - 0.5f) * it,
                                   p[1] + (fgVnoise((float)x / 3.0f, (float)y / 3.0f, 214u) - 0.5f) * it,
                                   p[2] + (fgVnoise((float)x / 3.0f, (float)y / 3.0f, 215u) - 0.5f) * it};
            else if (ty == 6) q = fgMix(p, fgLum(p) > fxHash01(x, y, 5u, 211u) ? bg : fg, 0.3f + it * 0.7f);
            else if (ty == 7) { const float n = (fgVnoise((float)x / 25.0f, (float)y, 216u) - 0.5f) * it; q = {p[0] + n, p[1] + n, p[2] + n}; }
            else if (ty == 8) { const float n = (fgVnoise((float)x, (float)y / 25.0f, 217u) - 0.5f) * it; q = {p[0] + n, p[1] + n, p[2] + n}; }
            else if (ty == 9) q = fxHash01(x, y, 6u, 211u) < it * 0.1f ? fgMix(p, fg, 0.85f) : p;
            else q = {p[0] + hc(0) * it * 0.8f, p[1] + hc(1) * it * 0.8f, p[2] + hc(2) * it * 0.8f};
            for (int c = 0; c < 3; ++c) win.c[i][c] = (q[c] - 0.5f) * (0.5f + co) + 0.5f;
        }
        break;
    }
    case 43: { // Mosaic Tiles
        const float ts = pv[0], gw = pv[1], lg = pv[2] / 10.0f;
        auto edge = [&](float x, float y) {
            const float jx = x + (fgVnoise(x / ts * 0.7f, y / ts * 0.7f, 221u) - 0.5f) * ts * 0.3f;
            const float jy = y + (fgVnoise(x / ts * 0.7f, y / ts * 0.7f, 222u) - 0.5f) * ts * 0.3f;
            const float u = fgRem(jx, ts), v = fgRem(jy, ts);
            return std::min(std::min(u, ts - u), std::min(v, ts - v));
        };
        auto hgt = [&](float x, float y) { return fgSmooth(gw * 0.5f, gw * 0.5f + 2.5f, edge(x, y)); };
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float fx = (float)(i % w) + 0.5f, fy = (float)(i / w) + 0.5f;
            const float grout = fgSmooth(gw * 0.5f + 0.7f, gw * 0.5f - 0.3f, edge(fx, fy));
            const float s = (hgt(fx - 1.0f, fy - 1.0f) - hgt(fx + 1.0f, fy + 1.0f)) * 0.35f;
            const float gv = fgClamp01(fgLum(win.c[i]) * 0.5f + lg * 0.45f);
            const Px lit = {win.c[i][0] * (1.0f + s), win.c[i][1] * (1.0f + s), win.c[i][2] * (1.0f + s)};
            win.c[i] = fgMix(lit, {gv, gv, gv}, grout);
        }
        break;
    }
    case 44: { // Patchwork
        const float size = 3.0f + pv[0] * 1.5f, rel = pv[1] / 25.0f;
        const FgWin src = win;
        auto hv = [&](float x, float y) {
            const int bx = (int)std::floor(x / size), by = (int)std::floor(y / size);
            const float u = fgRem(x, size), v = fgRem(y, size);
            const float bevel = fgSmooth(0.0f, 1.5f, std::min(std::min(u, size - u), std::min(v, size - v)));
            return fxHash01(bx, by, 0u, 231u) * bevel;
        };
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float fx = (float)(i % w) + 0.5f, fy = (float)(i / w) + 0.5f;
            const float bx = std::floor(fx / size), by = std::floor(fy / size);
            const Px c = src.at((int)((bx + 0.5f) * size), (int)((by + 0.5f) * size));
            const float s = (hv(fx - 1.0f, fy - 1.0f) - hv(fx + 1.0f, fy + 1.0f)) * rel * 1.5f;
            win.c[i] = {c[0] * (1.0f + s), c[1] * (1.0f + s), c[2] * (1.0f + s)};
        }
        break;
    }
    case 45: { // Stained Glass
        const float cell = pv[0] * 1.6f + 1.0f, bt = pv[1], li = pv[2] / 10.0f;
        const float cx = (float)(b.x0 + b.x1) * 0.5f, cy = (float)(b.y0 + b.y1) * 0.5f;
        const float half = std::max(1.0f, (float)std::max(b.x1 - b.x0, b.y1 - b.y0) * 0.5f);
        const FgWin src = win;
        for (size_t i = 0; i < win.c.size(); ++i) {
            const float fx = (float)(i % w) + 0.5f, fy = (float)(i / w) + 0.5f;
            float d1, d2, px1, py1;
            fgVoronoi(fx, fy, cell, 241u, d1, d2, px1, py1);
            const float border = fgSmooth(bt * 0.5f + 0.6f, bt * 0.5f - 0.4f, (d2 - d1) * 0.5f);
            const float dn = std::min(1.0f, std::hypot(fx - cx, fy - cy) / half);
            const Px col = src.at((int)px1, (int)py1);
            const float k = 1.0f + li * 0.6f * (1.0f - dn);
            win.c[i] = fgMix({col[0] * k, col[1] * k, col[2] * k}, fg, border);
        }
        break;
    }
    case 46: { // Texturizer
        fgTexturizeBy(win, chName(0), pv[1], pv[2], chName(3), pv[4] != 0.0f, [](const Px&) { return 1.0f; });
        break;
    }
    default: break;
    }
}

} // namespace

// after PhotoCraft (crates/algo/src/artistic_fx.rs run)
void fxFilterGallery(Work& w, FxBox b, const std::vector<FxGalleryEffect>& stack) {
    if (w.w <= 0 || w.h <= 0 || stack.empty()) return;
    FgWin win;
    win.w = w.w; win.h = w.h;
    win.c.resize((size_t)w.w * w.h);
    for (size_t i = 0; i < win.c.size(); ++i) {
        win.c[i] = {w.px[i * 4 + 0], w.px[i * 4 + 1], w.px[i * 4 + 2]};
    }
    for (const FxGalleryEffect& e : stack) applyGalleryEffect(e, win, b);
    for (size_t i = 0; i < win.c.size(); ++i) {
        w.px[i * 4 + 0] = fgClamp01(win.c[i][0]);
        w.px[i * 4 + 1] = fgClamp01(win.c[i][1]);
        w.px[i * 4 + 2] = fgClamp01(win.c[i][2]);
    }
}

// Pack/unpack gallery stack in FilterRecord (extraI = filter indices, extraF = 12 floats per effect: 8 params + 4 color)
void packGalleryStack(FilterRecord& r, const std::vector<FxGalleryEffect>& stack) {
    r.extraI.clear();
    r.extraF.clear();
    r.extraI.reserve(stack.size());
    r.extraF.reserve(stack.size() * 12);
    for (const FxGalleryEffect& e : stack) {
        r.extraI.push_back(e.filter);
        for (int i = 0; i < 8; ++i) r.extraF.push_back(e.v[i]);
        for (int c = 0; c < 4; ++c) r.extraF.push_back(e.color[c]);
    }
}

std::vector<FxGalleryEffect> unpackGalleryStack(const FilterRecord& r) {
    std::vector<FxGalleryEffect> stack;
    const size_t n = r.extraI.size();
    for (size_t k = 0; k < n; ++k) {
        FxGalleryEffect e = fxGalleryDefaultEffect(r.extraI[k], r.fg, r.bg);
        if (r.extraF.size() >= (k + 1) * 12) {
            for (int i = 0; i < 8; ++i) e.v[i] = r.extraF[k * 12 + i];
            for (int c = 0; c < 4; ++c) e.color[c] = r.extraF[k * 12 + 8 + c];
        }
        stack.push_back(e);
    }
    if (stack.empty()) stack.push_back(fxGalleryDefaultEffect(0, r.fg, r.bg));
    return stack;
}

bool drawFilterGalleryUI(FilterRecord& r) {
    bool ch = false;
    auto stack = unpackGalleryStack(r);
    int sel = std::clamp(r.pi[0], 0, (int)stack.size() - 1);
    FxGalleryEffect& cur = stack[(size_t)sel];
    const FxGalleryFilterMeta& curMeta = FG_META[std::clamp(cur.filter, 0, 46)];
    int cat = curMeta.category;

    // Category tabs + filter picker
    if (ImGui::Combo("Category", &cat, FG_CATS, 6)) {
        for (int i = 0; i < 47; ++i) {
            if (FG_META[i].category == cat) {
                cur = fxGalleryDefaultEffect(i, r.fg, r.bg);
                ch = true;
                break;
            }
        }
    }
    const FxGalleryFilterMeta& activeMeta = FG_META[std::clamp(cur.filter, 0, 46)];
    if (ImGui::BeginCombo("Filter", activeMeta.name)) {
        for (int i = 0; i < 47; ++i) {
            if (FG_META[i].category != activeMeta.category) continue;
            const bool isSel = (cur.filter == i);
            if (ImGui::Selectable(FG_META[i].name, isSel)) {
                cur = fxGalleryDefaultEffect(i, r.fg, r.bg);
                ch = true;
            }
            if (isSel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    ImGui::Separator();
    const FxGalleryFilterMeta& m = FG_META[std::clamp(cur.filter, 0, 46)];
    for (int i = 0; i < m.nParams; ++i) {
        const auto& pd = m.params[i];
        ImGui::PushID(i);
        if (pd.kind == FX_GP_RANGE) {
            ImGui::SliderFloat(pd.label, &cur.v[i], pd.minV, pd.maxV, "%.0f");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (pd.kind == FX_GP_CHOICE) {
            int ci = std::clamp((int)std::lround(cur.v[i]), 0, pd.nChoices - 1);
            if (ImGui::Combo(pd.label, &ci, pd.choices, pd.nChoices)) { cur.v[i] = (float)ci; ch = true; }
        } else {
            bool bv = cur.v[i] != 0.0f;
            if (ImGui::Checkbox(pd.label, &bv)) { cur.v[i] = bv ? 1.0f : 0.0f; ch = true; }
        }
        ImGui::PopID();
    }
    if (m.hasGlowColor) {
        ch |= ImGui::ColorEdit3("Glow Color", cur.color, ImGuiColorEditFlags_NoInputs);
    }

    // Effect Layers Stack
    ImGui::SeparatorText("Effect Layers");
    for (int i = 0; i < (int)stack.size(); ++i) {
        ImGui::PushID(1000 + i);
        const char* nm = FG_META[std::clamp(stack[(size_t)i].filter, 0, 46)].name;
        char lbl[96];
        std::snprintf(lbl, sizeof(lbl), "%d. %s", i + 1, nm);
        if (ImGui::Selectable(lbl, i == sel)) sel = i;
        ImGui::PopID();
    }
    if (ImGui::Button("+ Add Layer") && stack.size() < 8) {
        stack.push_back(fxGalleryDefaultEffect(cur.filter, r.fg, r.bg));
        sel = (int)stack.size() - 1;
        ch = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("- Remove") && stack.size() > 1) {
        stack.erase(stack.begin() + sel);
        sel = std::clamp(sel, 0, (int)stack.size() - 1);
        ch = true;
    }
    if (sel > 0) {
        ImGui::SameLine();
        if (ImGui::Button("Up")) { std::swap(stack[(size_t)sel], stack[(size_t)(sel - 1)]); --sel; ch = true; }
    }
    if (sel + 1 < (int)stack.size()) {
        ImGui::SameLine();
        if (ImGui::Button("Down")) { std::swap(stack[(size_t)sel], stack[(size_t)(sel + 1)]); ++sel; ch = true; }
    }

    r.pi[0] = sel;
    packGalleryStack(r, stack);
    return ch;
}
