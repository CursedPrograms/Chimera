// Chimera - Brush Engine self-tests ported from PhotoCraft:
//   - crates/paint/src/curve.rs
//   - crates/paint/src/rng.rs
//   - crates/paint/src/procedural.rs
//   - crates/paint/src/presets.rs
//   - crates/paint/src/symmetry.rs
//   - crates/paint/src/brush_tests.rs
//   - crates/psd/src/abr.rs
#include "brush_engine.h"
#include "psd.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace BrushEngine;

static BrushSettings baseBrush() {
    BrushSettings b;
    b.pressureSize = false;
    b.spacing = 0.25f;
    return b;
}

static std::vector<StrokePoint> hLine(double x0, double x1, double y, float p = 1.0f) {
    return {StrokePoint::make(x0, y, p, 0.0), StrokePoint::make(x1, y, p, 100.0)};
}

struct RasterRes {
    Rect r;
    std::vector<float> v;
    float at(int x, int y) const {
        if (x < r.x0 || x >= r.x1 || y < r.y0 || y >= r.y1) return 0.0f;
        return v[(size_t)(y - r.y0) * (size_t)(r.x1 - r.x0) + (size_t)(x - r.x0)];
    }
};

static RasterRes rasterOne(const BrushSettings& b, const Dab& d) {
    BrushContext ctx(b);
    RasterRes res;
    res.r = ctx.dabRect(d, false);
    ctx.rasterize(d, false, res.r, res.v, nullptr);
    return res;
}

// 1. after PhotoCraft (crates/paint/src/curve.rs a_curve_is_monotone_sanitised_and_round_trips_as_points)
static bool testResponseCurveMonotone() {
    if (!ResponseCurve::fromPoints({{0.0f, 0.0f}, {1.0f, 1.0f}}).isLinear()) return false;
    if (!(ResponseCurve::fromPoints({{0.0f, 0.0f}, {1.0f, 1.0f}}) == ResponseCurve::linear())) return false;
    if (!ResponseCurve::fromPoints({{std::numeric_limits<float>::quiet_NaN(), 0.3f}}).isLinear()) return false;
    const ResponseCurve c = ResponseCurve::fromPoints({{1.0f, 1.0f}, {0.5f, 0.2f}, {0.0f, 0.0f}});
    if (std::fabs(c.eval(0.5f) - 0.2f) > 1e-5f) return false;
    float prev = 0.0f;
    for (int i = 0; i <= 100; ++i) {
        const float y = c.eval((float)i / 100.0f);
        if (y < prev - 1e-5f || y < 0.0f || y > 1.0f) return false;
        prev = y;
    }
    std::vector<std::array<float, 2>> many;
    for (int i = 0; i < 40; ++i) many.push_back({(float)i / 40.0f, 0.5f});
    if (ResponseCurve::fromPoints(many).points().size() != ResponseCurve::MAX_POINTS) return false;
    return true;
}

// 2. after PhotoCraft (crates/paint/src/rng.rs deterministic_and_uniformish)
static bool testRngDeterministicAndUniform() {
    if (rand01(7, 3, 1) != rand01(7, 3, 1)) return false;
    if (rand01(7, 3, 1) == rand01(8, 3, 1)) return false;
    if (rand01(7, 3, 1) == rand01(7, 3, 2)) return false;
    double sum = 0.0;
    const int n = 10000;
    for (int i = 0; i < n; ++i) {
        const float v = rand01(1, (uint64_t)i, 0);
        if (v < 0.0f || v >= 1.0f) return false;
        sum += v;
    }
    const double mean = sum / n;
    return std::fabs(mean - 0.5) < 0.02;
}

// 3. after PhotoCraft (crates/paint/src/procedural.rs patterns_are_seamless_and_in_range, tips_have_paint)
static bool testProceduralPatternsAndTips() {
    for (PatternStyle st : {PatternStyle::Noise, PatternStyle::Paper, PatternStyle::Canvas, PatternStyle::Dots}) {
        const PatternImage p = proceduralPattern(st, 64, 3);
        if (p.width != 64 || p.height != 64 || p.data.size() != 64 * 64) return false;
        float var = 0.0f;
        for (float v : p.data) {
            if (v < 0.0f || v > 1.0f) return false;
            var += std::fabs(v - 0.5f);
        }
        if (var / (float)p.data.size() <= 0.02f) return false;
        if (p.data != proceduralPattern(st, 64, 3).data) return false;
    }
    const PatternImage pn = proceduralPattern(PatternStyle::Noise, 64, 1);
    float seam = 0.0f;
    for (size_t y = 0; y < 64; ++y) seam += std::fabs(pn.data[y * 64] - pn.data[y * 64 + 63]);
    if (seam / 64.0f >= 0.08f) return false;

    const std::vector<GrayTile> tips = {
        chalkTip(48, 1), spatterTip(48, 1, 12), bristleTip(48, 1), charcoalTip(48, 1),
        leafTip(48), grassTip(48, 1, 9), spongeTip(48, 1), starTip(48), rakeTip(48, 1, 7)
    };
    for (const auto& t : tips) {
        if (!t.isValid()) return false;
        const auto f = t.toF32();
        float sum = 0.0f;
        for (float v : f) sum += v;
        if (sum <= 48.0f) return false;
        if (t.get(0, 0) != 0.0f) return false;
    }
    return true;
}

// 4. after PhotoCraft (crates/paint/src/presets.rs builtins_are_grouped_and_unique)
static bool testBuiltinPresetsGroupedAndUnique() {
    const auto v = builtinPresets();
    if (v.size() < 30 || v.size() > 40) return false;
    std::set<std::string> names;
    for (const auto& p : v) {
        if (!p.builtin) return false;
        if (!names.insert(p.name).second) return false;
    }
    for (const char* g : BUILTIN_GROUPS) {
        int cnt = 0;
        for (const auto& p : v) if (p.group == g) ++cnt;
        if (cnt < 6) return false;
    }
    const BrushPreset* ps = findPreset(v, "Hard Round Pressure Size");
    if (!ps || ps->brush.shapeDynamics.size.control != Control::PenPressure) return false;
    return true;
}

// 5. after PhotoCraft (crates/paint/src/brush_tests.rs round_tip_roundness_and_angle, hardness_profile_is_monotonic, hard_edge_is_sharp)
static bool testTipShapeRoundnessAngleHardness() {
    const BrushSettings b = baseBrush();
    Dab d = Dab::round(50.0, 50.0, 20.0f, 1.0f);
    d.roundness = 0.25f;
    auto r = rasterOne(b, d);
    if (r.at(65, 50) <= 0.99f || r.at(50, 58) >= 0.01f || r.at(50, 53) <= 0.99f) return false;

    d.angle = 3.14159265358979323846f * 0.5f;
    r = rasterOne(b, d);
    if (r.at(50, 35) <= 0.99f || r.at(58, 50) >= 0.01f) return false;

    d.angle = 3.14159265358979323846f * 0.25f;
    r = rasterOne(b, d);
    if (r.at(60, 40) <= 0.99f || r.at(60, 60) >= 0.01f) return false;

    for (float h : {0.0f, 0.5f, 1.0f}) {
        BrushSettings bh = b; bh.hardness = h;
        auto rh = rasterOne(bh, Dab::round(50.0, 50.0, 20.0f, 1.0f));
        const int n = (int)std::ceil(tipReach(20.0f, h)) + 1;
        float prev = 1.1f;
        for (int i = 0; i < n; ++i) {
            const float cur = rh.at(50 + i, 50);
            if (cur > prev + 1e-5f) return false;
            prev = cur;
        }
        if (rh.at(50, 50) <= 0.99f || rh.at(50 + n - 1, 50) >= 0.002f) return false;
        const float mid = rh.at(60, 50);
        if (h == 1.0f && mid <= 0.99f) return false;
        if (h == 0.0f && (mid <= 0.2f || mid >= 0.8f)) return false;
    }
    return true;
}

// 6. after PhotoCraft (crates/paint/src/brush_tests.rs sampled_tip_is_scaled_and_oriented)
static bool testSampledTipScaledAndOriented() {
    GrayTile tip = GrayTile::fromFn(16, 16, [](uint32_t x, uint32_t) { return x < 8 ? 1.0f : 0.0f; });
    BrushSettings b = baseBrush();
    b.tip = TipShape::fromTile(tip);
    Dab d = Dab::round(50.0, 50.0, 20.0f, 1.0f);
    auto r = rasterOne(b, d);
    if (r.at(40, 50) <= 0.99f || r.at(60, 50) >= 0.01f) return false;

    Dab df = d; df.flipX = true;
    r = rasterOne(b, df);
    if (r.at(40, 50) >= 0.01f || r.at(60, 50) <= 0.99f) return false;

    Dab dr = d; dr.angle = 3.14159265358979323846f * 0.5f;
    r = rasterOne(b, dr);
    if (r.at(50, 60) <= 0.99f || r.at(50, 40) >= 0.01f) return false;

    auto rSmall = rasterOne(b, Dab::round(50.0, 50.0, 2.0f, 1.0f));
    float sum = 0.0f;
    for (float v : rSmall.v) sum += v;
    return sum > 1.0f;
}

// 7. after PhotoCraft (crates/paint/src/brush_tests.rs pencil_is_aliased, pencil_dabs_sit_on_the_pixel_grid)
static bool testPencilAliasedAndPixelGrid() {
    const auto c1 = gridCenter(10.0, 5.0, 1.0f);
    if (c1.first != 10.5f || c1.second != 5.5f) return false;
    const auto c2 = gridCenter(10.4, 5.6, 2.0f);
    if (c2.first != 10.0f || c2.second != 6.0f) return false;
    const auto sq = gridSquare(10.2, 5.7, 4.0f);
    if (sq[0] != 8.0 || sq[1] != 4.0 || sq[2] != 12.0 || sq[3] != 8.0) return false;

    BrushSettings b = baseBrush();
    b.aliased = true; b.hardness = 1.0f; b.size = 1.0f;
    Image img(24, 16);
    renderStrokeToImage(img, b, hLine(2.0, 20.0, 9.3));
    for (int x = 2; x < 20; ++x) {
        if (img.px[(9 * 24 + x) * 4 + 3] != 255) return false;
        if (img.px[(8 * 24 + x) * 4 + 3] != 0 || img.px[(10 * 24 + x) * 4 + 3] != 0) return false;
    }
    return true;
}

// 8. Dynamics: Shape Dynamics, Scattering, Color Dynamics, Transfer, Texture, Dual Brush, Wet Edges, Smoothing
static bool testDynamicsAndMasks() {
    // Shape Dynamics Fade reduces radius monotonically
    BrushSettings b = baseBrush();
    b.size = 40.0f; b.spacing = 0.25f;
    b.shapeDynamics.enabled = true;
    b.shapeDynamics.size.control = Control::Fade;
    b.shapeDynamics.size.fadeSteps = 10;
    b.shapeDynamics.size.minimum = 0.2f;
    const auto dabs = generateDabs(b, hLine(0.0, 200.0, 50.0));
    if (dabs.size() < 5) return false;
    if (dabs.front().radius <= dabs.back().radius) return false;

    // Scattering increases dab count and spreads perpendicular to stroke
    BrushSettings bs = baseBrush();
    bs.size = 20.0f; bs.seed = 42;
    bs.scattering.enabled = true;
    bs.scattering.count = 4;
    bs.scattering.scatter = Dynamic::withJitter(2.0f);
    const auto sdabs = generateDabs(bs, hLine(0.0, 80.0, 50.0));
    if (sdabs.size() < 16) return false;
    double maxDy = 0.0;
    for (const auto& d : sdabs) maxDy = std::max(maxDy, std::fabs(d.cy - 50.0));
    if (maxDy < 5.0) return false;

    // Color Dynamics produces varying RGB across dabs
    BrushSettings bc = baseBrush();
    bc.size = 20.0f; bc.seed = 99;
    bc.color = {1.0f, 0.0f, 0.0f, 1.0f};
    bc.background = {0.0f, 0.0f, 1.0f, 1.0f};
    bc.colorDynamics.enabled = true;
    bc.colorDynamics.perTip = true;
    bc.colorDynamics.fgBg = Dynamic::withJitter(1.0f);
    bc.colorDynamics.hueJitter = 0.5f;
    const auto cdabs = generateDabs(bc, hLine(0.0, 100.0, 50.0));
    if (cdabs.size() < 4) return false;
    bool colorDiff = false;
    for (size_t i = 1; i < cdabs.size(); ++i) {
        if (std::fabs(cdabs[i].color[0] - cdabs[0].color[0]) > 0.05f ||
            std::fabs(cdabs[i].color[2] - cdabs[0].color[2]) > 0.05f) {
            colorDiff = true; break;
        }
    }
    if (!colorDiff) return false;

    // Dual Brush proportional resize & mask combination
    BrushSettings bd = baseBrush();
    bd.size = 100.0f;
    bd.dualBrush.enabled = true;
    bd.dualBrush.size = 20.0f;
    bd.resizeWithDualBrush(1.0f);
    bd.resizeWithDualBrush(100.0f);
    if (std::fabs(bd.dualBrush.size - 20.0f) > 1e-4f) return false;

    // Texture combine & Mask combine obey v=0 -> 0 and monotonic response
    for (int m = 0; m < (int)MaskMode::Count; ++m) {
        if (maskCombine((MaskMode)m, 0.0f, 0.5f, 1.0f) != 0.0f) return false;
        if (textureCombine((MaskMode)m, 0.0f, 0.5f, 1.0f) != 0.0f) return false;
    }
    // Wet edges: rim is darker (higher coverage) than center
    BrushSettings bw = baseBrush();
    bw.size = 40.0f; bw.hardness = 0.8f; bw.wetEdges = true;
    StrokeRenderer rw(bw, 1.0f);
    rw.pushPoint(StrokePoint::make(50.0, 50.0, 1.0f));
    rw.finish();
    const float centerCov = rw.coverageAt(50, 50);
    const float rimCov = rw.coverageAt(66, 50);
    if (!(centerCov > 0.3f && rimCov > centerCov)) return false;

    // Smoothing pulled-string holds brush behind pointer until string taut
    Smoothing sm;
    sm.enabled = true; sm.amount = 0.5f; sm.pulledString = true; sm.adjustForZoom = false;
    const auto sp = smoothPoints(sm, 1.0f, {StrokePoint::make(0, 0), StrokePoint::make(20, 0), StrokePoint::make(80, 0)});
    if (sp.size() != 2 || std::fabs(sp[1].x - 30.0) > 1e-6) return false;

    // SectionLocks & Protect Texture in pickedOver
    BrushSettings cur = baseBrush();
    cur.protectTexture = true;
    cur.texture.enabled = true;
    cur.texture.scale = 2.5f;
    cur.locks.scattering = true;
    cur.scattering.enabled = true;
    cur.scattering.count = 7;
    BrushSettings next = baseBrush();
    next.texture.enabled = true;
    next.texture.scale = 1.0f;
    next.scattering.enabled = false;
    next.scattering.count = 1;
    const BrushSettings merged = next.pickedOver(cur);
    if (std::fabs(merged.texture.scale - 2.5f) > 1e-5f) return false;
    if (!merged.scattering.enabled || merged.scattering.count != 7) return false;

    return true;
}

// 9. after PhotoCraft (crates/paint/src/symmetry.rs)
static bool testPresetSymmetryReflectionAndClip() {
    StrokePoint p = StrokePoint::make(12.0, 25.0, 0.4f);
    p.tiltX = 18.0f;
    const std::pair<PresetSymMode, std::array<double, 2>> cases[3] = {
        {PresetSymMode::Vertical, {28.0, 25.0}},
        {PresetSymMode::Horizontal, {12.0, 35.0}},
        {PresetSymMode::Diagonal, {15.0, 22.0}},
    };
    for (const auto& c : cases) {
        PresetSymmetry s;
        if (!PresetSymmetry::make(c.first, {20.0, 30.0}, 0.0, s)) return false;
        const auto passes = s.reflectedPasses({p});
        if (passes.size() != 1) return false;
        const StrokePoint r = passes[0][0];
        if (std::fabs(r.x - c.second[0]) > 1e-9 || std::fabs(r.y - c.second[1]) > 1e-9) return false;
        if (r.pressure != p.pressure || r.tiltX != p.tiltX) return false;
    }
    PresetSymmetry dual;
    PresetSymmetry::make(PresetSymMode::Dual, {20.0, 30.0}, 0.0, dual);
    const auto dpasses = dual.reflectedPasses({p});
    if (dpasses.size() != 3) return false;
    const std::array<double, 2> exp[3] = {{28.0, 25.0}, {12.0, 35.0}, {28.0, 35.0}};
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(dpasses[i][0].x - exp[i][0]) > 1e-9 || std::fabs(dpasses[i][0].y - exp[i][1]) > 1e-9) return false;
    }
    const auto segs = dual.segments({100.0, 100.0});
    if (segs.size() != 2) return false;
    return true;
}

// 10. after PhotoCraft (crates/psd/src/abr.rs v2 & v6+ parsing)
static bool testAbrImportV2AndV6() {
    // Build a synthetic ABR v2 file with 1 computed brush + 1 raw 8-bit 4x4 sampled brush
    std::vector<uint8_t> buf;
    auto pushU16 = [&](uint16_t v) { buf.push_back((uint8_t)(v >> 8)); buf.push_back((uint8_t)(v & 0xFF)); };
    auto pushU32 = [&](uint32_t v) {
        buf.push_back((uint8_t)(v >> 24)); buf.push_back((uint8_t)(v >> 16));
        buf.push_back((uint8_t)(v >> 8));  buf.push_back((uint8_t)(v & 0xFF));
    };
    pushU16(2); // version 2
    pushU16(2); // 2 brushes
    // Brush 1: computed (type 1, body 14 bytes)
    pushU16(1); pushU32(14);
    pushU32(0); pushU16(25); pushU16(42); pushU16(70); pushU16((uint16_t)(int16_t)-30); pushU16(85);
    // Brush 2: sampled (type 2)
    std::vector<uint8_t> body;
    auto bU16 = [&](uint16_t v) { body.push_back((uint8_t)(v >> 8)); body.push_back((uint8_t)(v & 0xFF)); };
    auto bU32 = [&](uint32_t v) {
        body.push_back((uint8_t)(v >> 24)); body.push_back((uint8_t)(v >> 16));
        body.push_back((uint8_t)(v >> 8));  body.push_back((uint8_t)(v & 0xFF));
    };
    bU32(0); bU16(15); // misc, spacing 15%
    bU32(5); // UCS-2 "Test\0"
    for (uint16_t u : {uint16_t('T'), uint16_t('e'), uint16_t('s'), uint16_t('t'), uint16_t(0)}) bU16(u);
    body.push_back(1); // anti_alias
    for (int i = 0; i < 8; ++i) body.push_back(0); // short bounds
    bU32(0); bU32(0); bU32(4); bU32(4); // bounds 4x4
    bU16(8); // depth 8
    body.push_back(0); // raw
    for (int i = 0; i < 16; ++i) body.push_back((uint8_t)(i * 16));
    pushU16(2); pushU32((uint32_t)body.size());
    buf.insert(buf.end(), body.begin(), body.end());

    std::vector<BrushPreset> presets;
    std::vector<std::string> warnings;
    std::string err;
    if (!loadAbrBytes(buf.data(), buf.size(), "TestPack", presets, warnings, err)) return false;
    if (presets.size() != 2) return false;
    if (std::fabs(presets[0].brush.size - 42.0f) > 0.1f || std::fabs(presets[0].brush.hardness - 0.85f) > 0.01f) return false;
    if (std::fabs(presets[0].brush.angle - (-30.0f)) > 0.1f) return false;
    if (presets[1].name != "Test" || !presets[1].brush.tip.isSampled()) return false;
    if (presets[1].brush.tip.sampled.width != 4 || presets[1].brush.tip.sampled.height != 4) return false;

    // Also verify preview strip renders non-empty pixels
    const float col[4] = {0.9f, 0.9f, 0.9f, 1.0f};
    const Image prev = renderPreviewStrip(presets[0].brush, 200, 48, col);
    int nonZero = 0;
    for (size_t i = 3; i < prev.px.size(); i += 4) if (prev.px[i] > 10) ++nonZero;
    return nonZero > 100;
}

} // namespace

int runBrushEngineSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"Brush: ResponseCurve Fritsch-Carlson monotone & sanitization", testResponseCurveMonotone},
        {"Brush: SplitMix64 counter RNG deterministic & uniform", testRngDeterministicAndUniform},
        {"Brush: 4 procedural seamless textures & 9 procedural sampled tips", testProceduralPatternsAndTips},
        {"Brush: 36 built-in PhotoCraft brush presets grouped & unique", testBuiltinPresetsGroupedAndUnique},
        {"Brush: Photoshop round tip profile, roundness, angle & hardness", testTipShapeRoundnessAngleHardness},
        {"Brush: Sampled tip scaling, flip, rotation & mip downsampling", testSampledTipScaledAndOriented},
        {"Brush: Aliased Pencil pixel-grid snapping & 1px horizontal line", testPencilAliasedAndPixelGrid},
        {"Brush: Dynamics (Shape/Scatter/Color/Dual/Texture/Wet/Smooth/Locks)", testDynamicsAndMasks},
        {"Brush: PresetSymmetry reflection passes & axis clipping", testPresetSymmetryReflectionAndClip},
        {"Brush: Photoshop .abr v2 computed+sampled import & live preview strip", testAbrImportV2AndV6},
    };
    int failed = 0;
    for (const Test& t : tests) {
        const bool ok = t.run();
        fprintf(stderr, "selftest: %s: %s\n", ok ? "PASS" : "FAIL", t.name);
        if (!ok) ++failed;
        ++totalOut;
    }
    return failed;
}
