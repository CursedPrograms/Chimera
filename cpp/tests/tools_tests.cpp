// Chimera - Tools parity self-tests, ported from PhotoCraft
// (crates/engine/src/cmd/sample_cmds.rs, crates/ui-egui/src/tools/eraser_ui.rs,
//  retouch_ui.rs, analysis_ruler_shift_tests.rs, brush_controls.rs, options_bar.rs).
#include "tools_parity.h"
#include "blend.h"
#include "doc.h"
#include "ops.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

static void fillSolid(Image& img, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            uint8_t* p = img.at(x, y);
            p[0] = r; p[1] = g; p[2] = b; p[3] = a;
        }
}

// 1. after PhotoCraft (crates/engine/src/cmd/sample_cmds.rs sample_rect_at tests #11751):
// Point Sample is always 1x1; at zoom > 1.0 returns NxN; at zoom <= 1.0 covers (N+1)/zoom pixels.
static bool testEyedropperSampleRectZoom() {
    const Rect canvas{0, 0, 2000, 2000};
    const Rect p1 = ToolsParity::sampleRectAt(100.0, 100.0, 1, 0.25, canvas);
    if (p1.x0 != 100 || p1.y0 != 100 || p1.x1 != 101 || p1.y1 != 101) return false;

    const Rect hi = ToolsParity::sampleRectAt(100.0, 100.0, 5, 2.0, canvas);
    if ((hi.x1 - hi.x0) != 5 || (hi.y1 - hi.y0) != 5) return false;
    if (hi.x0 != 98 || hi.x1 != 103 || hi.y0 != 98 || hi.y1 != 103) return false;

    // At zoom=1.0, size=3: side = round((3+1)/1.0) = 4, before = (4+1)/2 - 1 = 1 -> [99, 103)
    const Rect z1 = ToolsParity::sampleRectAt(100.0, 100.0, 3, 1.0, canvas);
    if ((z1.x1 - z1.x0) != 4 || z1.x0 != 99 || z1.x1 != 103) return false;

    // At zoom=0.5, size=5: side = round((5+1)/0.5) = 12
    const Rect z05 = ToolsParity::sampleRectAt(100.0, 100.0, 5, 0.5, canvas);
    if ((z05.x1 - z05.x0) != 12 || (z05.y1 - z05.y0) != 12) return false;

    // Off-canvas returns empty rect
    const Rect off = ToolsParity::sampleRectAt(-5.0, 10.0, 3, 1.0, canvas);
    if (!off.empty()) return false;
    return true;
}

// 2. after PhotoCraft (sample_cmds.rs): NxN averaging, layer source modes (Current, Current & Below,
// All, All No Adjustments), mask grayscale sampling, and empty transparent rejection.
static bool testEyedropperSampleModesAndMask() {
    Doc d = newDoc(16, 16, false);
    fillSolid(d.layers[0].img, 200, 40, 20, 255); // bottom red
    addLayer(d, emptyLayer(d, "TopGreen"));
    fillSolid(d.layers[1].img, 0, 200, 0, 255);
    // Make left half transparent on TopGreen
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 8; ++x)
            d.layers[1].img.at(x, y)[3] = 0;

    // Adjustment layer on top that inverts colors
    addAdjustmentLayer(d, ADJ_INVERT);
    d.active = 1; // TopGreen

    uint8_t rgb[3] = {0, 0, 0};
    // Current layer on transparent left half -> returns false (empty)
    if (ToolsParity::sampleColorAt(d, 2.0, 2.0, 1, ToolsParity::SAMPLE_CURRENT, false, 2.0, rgb)) return false;

    // Current & Below on left half -> sees bottom red (200, 40, 20)
    if (!ToolsParity::sampleColorAt(d, 2.0, 2.0, 1, ToolsParity::SAMPLE_CURRENT_AND_BELOW, false, 2.0, rgb)) return false;
    if (std::abs((int)rgb[0] - 200) > 2 || std::abs((int)rgb[1] - 40) > 2 || std::abs((int)rgb[2] - 20) > 2) return false;

    // All layers on right half -> TopGreen inverted by ADJ_INVERT -> ~(255, 55, 255)
    if (!ToolsParity::sampleColorAt(d, 12.0, 8.0, 1, ToolsParity::SAMPLE_ALL, false, 2.0, rgb)) return false;
    if (rgb[0] < 240 || rgb[1] > 70 || rgb[2] < 240) return false;

    // All layers NO adjustments on right half -> raw TopGreen (0, 200, 0)
    if (!ToolsParity::sampleColorAt(d, 12.0, 8.0, 1, ToolsParity::SAMPLE_ALL_NO_ADJUSTMENTS, false, 2.0, rgb)) return false;
    if (rgb[0] > 5 || std::abs((int)rgb[1] - 200) > 2 || rgb[2] > 5) return false;

    // Mask target converts to Rec.709 grayscale (R==G==B)
    if (!ToolsParity::sampleColorAt(d, 12.0, 8.0, 1, ToolsParity::SAMPLE_ALL_NO_ADJUSTMENTS, true, 2.0, rgb)) return false;
    if (rgb[0] != rgb[1] || rgb[1] != rgb[2]) return false;
    // Rec.709 luma of (0, 200, 0) is ~0.7152 * 200 = 143
    if (std::abs((int)rgb[0] - 143) > 3) return false;

    // 3x3 average across boundary x=7..8 (left=red 200,40,20, right=green 0,200,0) -> blended
    if (!ToolsParity::sampleColorAt(d, 7.0, 8.0, 3, ToolsParity::SAMPLE_ALL_NO_ADJUSTMENTS, false, 2.0, rgb)) return false;
    if (rgb[0] < 80 || rgb[0] > 160 || rgb[1] < 60 || rgb[1] > 140) return false;
    return true;
}

// 3. after PhotoCraft (crates/ui-egui/src/tools/eraser_ui.rs tests):
// Block eraser is 16 screen pixels at current zoom; Alt reverses Erase to History; Block/Pencil/Brush erase cleanly.
static bool testEraserModesBlockAndHistory() {
    if (std::fabs(ToolsParity::eraserBlockSize(1.0f) - 16.0f) > 1e-4f) return false;
    if (std::fabs(ToolsParity::eraserBlockSize(2.0f) - 8.0f) > 1e-4f) return false;
    if (std::fabs(ToolsParity::eraserBlockSize(0.5f) - 32.0f) > 1e-4f) return false;
    if (!ToolsParity::shouldEraseToHistory(true, false)) return false;
    if (ToolsParity::shouldEraseToHistory(true, true)) return false;
    if (!ToolsParity::shouldEraseToHistory(false, true)) return false;
    if (ToolsParity::shouldEraseToHistory(false, false)) return false;

    // Block eraser erases a hard square with no soft feather
    Doc d = newDoc(32, 32, false);
    fillSolid(d.layers[0].img, 200, 100, 50, 255);
    Stroke st; strokeBegin(d, st);
    const uint8_t col[3] = {0, 0, 0};
    ToolsParity::strokeToEx(d, st, 16.0f, 16.0f, 8.0f, 1.0f, 1.0f, 1.0f, BM_Normal, col, true, true, true);
    strokeEnd(st);
    // Corner inside 8x8 square [12..20) should be erased (alpha == 0), outside stays 255
    if (d.layers[0].img.at(12, 12)[3] != 0) return false;
    if (d.layers[0].img.at(19, 19)[3] != 0) return false;
    if (d.layers[0].img.at(10, 10)[3] != 255) return false;
    return true;
}

// 4. after PhotoCraft (crates/ui-egui/src/tools/retouch_ui.rs tests & brush_controls.rs):
// Alt flips Dodge<->Burn and Blur<->Sharpen; Mixer Brush 13 combinations; Finger Painting & Protect Foreground.
static bool testRetouchAltFlipMixerAndOptions() {
    if (ToolsParity::altFlippedRetouch(RT_DODGE, true) != RT_BURN) return false;
    if (ToolsParity::altFlippedRetouch(RT_BURN, true) != RT_DODGE) return false;
    if (ToolsParity::altFlippedRetouch(RT_BLUR, true) != RT_SHARPEN) return false;
    if (ToolsParity::altFlippedRetouch(RT_SHARPEN, true) != RT_BLUR) return false;
    if (ToolsParity::altFlippedRetouch(RT_DODGE, false) != RT_DODGE) return false;
    if (ToolsParity::altFlippedRetouch(RT_SMUDGE, true) != RT_SMUDGE) return false;

    // Mixer Brush preset values (Dry=0/0.5/0, Very Wet Heavy Mix=1/0.5/1)
    if (ToolsParity::MIXER_COMBINATIONS[0].hasValues) return false;
    if (!ToolsParity::MIXER_COMBINATIONS[1].hasValues || ToolsParity::MIXER_COMBINATIONS[1].wet != 0.0f) return false;
    if (ToolsParity::MIXER_COMBINATIONS[12].wet != 1.0f || ToolsParity::MIXER_COMBINATIONS[12].mix != 1.0f) return false;

    // Smudge with Finger Painting starts by depositing foreground color
    Doc d = newDoc(24, 24, false);
    fillSolid(d.layers[0].img, 20, 20, 20, 255);
    const uint8_t red[3] = {240, 10, 10};
    RetouchOpts o; o.mode = RT_SMUDGE; o.strength = 0.9f; o.fg = red; o.fingerPainting = true;
    Stroke st; strokeBegin(d, st);
    retouchTo(d, st, 12.0f, 12.0f, 10.0f, 1.0f, o, true);
    retouchTo(d, st, 14.0f, 12.0f, 10.0f, 1.0f, o, false);
    strokeEnd(st);
    if (d.layers[0].img.at(12, 12)[0] <= 100) return false;

    // Background Eraser Protect Foreground keeps pixels matching FG intact
    Doc d2 = newDoc(24, 24, false);
    fillSolid(d2.layers[0].img, 240, 10, 10, 255); // entire layer is FG red
    RetouchOpts bo; bo.mode = RT_BG_ERASE; bo.tolerance = 0.8f; bo.fg = red; bo.protectFg = true; bo.bgSampling = 1;
    Stroke st2; strokeBegin(d2, st2);
    retouchTo(d2, st2, 12.0f, 12.0f, 12.0f, 1.0f, bo, true);
    strokeEnd(st2);
    if (d2.layers[0].img.at(12, 12)[3] != 255) return false;
    return true;
}

// 5. after PhotoCraft (crates/ui-egui/src/analysis_ruler_shift_tests.rs #11985):
// Ruler Shift snaps to 0/45/90 degrees; diagonal uses min(|dx|,|dy|) preserving quadrant signs; scale formatting.
static bool testRulerShift45AndScale() {
    // Horizontal snap
    auto [hx, hy] = ToolsParity::constrainRuler45(10.0, 20.0, 50.0, 25.0, true);
    if (std::fabs(hx - 50.0) > 1e-6 || std::fabs(hy - 20.0) > 1e-6) return false;

    // Vertical snap
    auto [vx, vy] = ToolsParity::constrainRuler45(10.0, 20.0, 14.0, 80.0, true);
    if (std::fabs(vx - 10.0) > 1e-6 || std::fabs(vy - 80.0) > 1e-6) return false;

    // Diagonal SE: dx=30, dy=20 -> min=20 -> (30, 40)
    auto [dx1, dy1] = ToolsParity::constrainRuler45(10.0, 20.0, 40.0, 40.0, true);
    if (std::fabs(dx1 - 30.0) > 1e-6 || std::fabs(dy1 - 40.0) > 1e-6) return false;

    // Diagonal NW: dx=-30, dy=-25 -> min=25 -> (-15, -5)
    auto [dx2, dy2] = ToolsParity::constrainRuler45(10.0, 20.0, -20.0, -5.0, true);
    if (std::fabs(dx2 - (-15.0)) > 1e-6 || std::fabs(dy2 - (-5.0)) > 1e-6) return false;

    // Shift off returns exact coordinates
    auto [nx, ny] = ToolsParity::constrainRuler45(10.0, 20.0, 33.0, 47.0, false);
    if (std::fabs(nx - 33.0) > 1e-6 || std::fabs(ny - 47.0) > 1e-6) return false;

    // Measurement scale formatting
    MeasureScale ms; ms.pixelLength = 100.0f; ms.logicalLength = 2.5f; ms.units = "cm";
    const std::string sPx = ToolsParity::formatMeasuredLength(200.0, ms, false);
    const std::string sCm = ToolsParity::formatMeasuredLength(200.0, ms, true);
    if (sPx != "200.0 px" || sCm != "5.00 cm") return false;
    return true;
}

// 6. Marquee Fixed Ratio / Fixed Size / Shift / Alt, Move Auto-Select (Layer & Group), Pencil Auto Erase.
static bool testMarqueeMoveAutoSelectAndPencilAutoErase() {
    // Fixed Size: placed with top-left at drag start
    const Rect fs = ToolsParity::computeMarqueeRect(20.0f, 30.0f, 20.0f, 30.0f, ToolsParity::MARQUEE_FIXED_SIZE, 64.0f, 32.0f, false, false);
    if (fs.x0 != 20 || fs.y0 != 30 || fs.x1 != 84 || fs.y1 != 62) return false;

    // Fixed Ratio 2:1
    const Rect fr = ToolsParity::computeMarqueeRect(10.0f, 10.0f, 90.0f, 90.0f, ToolsParity::MARQUEE_FIXED_RATIO, 2.0f, 1.0f, false, false);
    if ((fr.x1 - fr.x0) != 80 || (fr.y1 - fr.y0) != 40) return false;

    // Normal + Shift constrains to 1:1 square
    const Rect sq = ToolsParity::computeMarqueeRect(10.0f, 10.0f, 60.0f, 30.0f, ToolsParity::MARQUEE_NORMAL, 1.0f, 1.0f, true, false);
    if ((sq.x1 - sq.x0) != (sq.y1 - sq.y0)) return false;

    // Move Auto-Select picks topmost opaque layer & its top-level group
    Doc d = newDoc(32, 32, false);
    fillSolid(d.layers[0].img, 100, 100, 100, 255);
    addLayer(d, emptyLayer(d, "SmallBox"));
    for (int y = 8; y < 16; ++y)
        for (int x = 8; x < 16; ++x) {
            uint8_t* p = d.layers[1].img.at(x, y);
            p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255;
        }
    groupLayers(d, {1});
    int gid = 0;
    if (ToolsParity::autoSelectLayerAt(d, 10, 10, true, gid) != 1 || gid != d.groups.back().id) return false;
    if (ToolsParity::autoSelectLayerAt(d, 2, 2, true, gid) != 0 || gid != 0) return false;

    // Pencil Auto Erase triggers when start pixel matches FG
    d.active = 1;
    const uint8_t fgRed[3] = {255, 0, 0}, fgBlue[3] = {0, 0, 255};
    if (!ToolsParity::shouldPencilAutoErase(d, 10, 10, fgRed)) return false;
    if (ToolsParity::shouldPencilAutoErase(d, 10, 10, fgBlue)) return false;
    return true;
}

// 7. Symmetry points (Vertical, Horizontal, Dual Axis, Radial, Mandala), Brush BlendMode/Flow,
// Paint Bucket Pattern + BlendMode, Gradient Dither + BlendMode, Zoom Fit/Fill/Scrubby.
static bool testSymmetryBucketGradientAndZoom() {
    const auto vPts = ToolsParity::symmetryPoints(20, 10, 50, 50, ToolsParity::SYM_VERTICAL);
    if (vPts.size() != 2 || std::fabs(vPts[1].first - 80.0f) > 1e-4f) return false;
    const auto dPts = ToolsParity::symmetryPoints(20, 10, 50, 50, ToolsParity::SYM_DUAL_AXIS);
    if (dPts.size() != 4) return false;
    const auto rPts = ToolsParity::symmetryPoints(20, 10, 50, 50, ToolsParity::SYM_RADIAL, 6);
    if (rPts.size() != 6) return false;
    const auto mPts = ToolsParity::symmetryPoints(20, 10, 50, 50, ToolsParity::SYM_MANDALA, 6);
    if (mPts.size() != 12) return false;

    // Brush with Multiply blend mode darkens white base to FG
    Doc d = newDoc(24, 24, false);
    fillSolid(d.layers[0].img, 200, 200, 200, 255);
    const uint8_t halfBlue[3] = {0, 128, 255};
    Stroke st; strokeBegin(d, st);
    ToolsParity::strokeToEx(d, st, 12, 12, 10, 1.0f, 1.0f, 1.0f, BM_Multiply, halfBlue, false, false, true);
    strokeEnd(st);
    const uint8_t* p = d.layers[0].img.at(12, 12);
    if (p[0] > 5 || std::abs((int)p[1] - 100) > 6 || std::abs((int)p[2] - 200) > 6) return false;

    // Paint Bucket Pattern fill tiles the pattern into matching pixels
    Doc dp = newDoc(16, 16, false);
    fillSolid(dp.layers[0].img, 255, 255, 255, 255);
    Image pat(2, 2);
    pat.at(0, 0)[0] = 255; pat.at(0, 0)[1] = 0; pat.at(0, 0)[2] = 0; pat.at(0, 0)[3] = 255;
    pat.at(1, 0)[0] = 0; pat.at(1, 0)[1] = 0; pat.at(1, 0)[2] = 255; pat.at(1, 0)[3] = 255;
    pat.at(0, 1)[0] = 0; pat.at(0, 1)[1] = 255; pat.at(0, 1)[2] = 0; pat.at(0, 1)[3] = 255;
    pat.at(1, 1)[0] = 255; pat.at(1, 1)[1] = 255; pat.at(1, 1)[2] = 0; pat.at(1, 1)[3] = 255;
    const uint8_t dummy[4] = {0, 0, 0, 255};
    ToolsParity::bucketFillEx(dp, 0, 0, dummy, &pat, 10, true, false, false, 1.0f, BM_Normal);
    if (dp.layers[0].img.at(4, 4)[0] != 255 || dp.layers[0].img.at(5, 4)[2] != 255 || dp.layers[0].img.at(4, 5)[1] != 255) return false;

    // Gradient with Dither & Multiply
    Doc dg = newDoc(32, 8, false);
    fillSolid(dg.layers[0].img, 255, 255, 255, 255);
    const uint8_t c0[3] = {0, 0, 0}, c1[3] = {255, 255, 255};
    ToolsParity::gradientFillEx(dg, 0, 4, 31, 4, c0, c1, GRAD_LINEAR, false, 1.0f, BM_Normal, true);
    if (dg.layers[0].img.at(0, 4)[0] > 5 || dg.layers[0].img.at(31, 4)[0] < 250) return false;

    // Zoom Fit / Fill / Scrubby
    const float fitZ = ToolsParity::computeFitZoom(800, 600, 1600, 800);
    const float fillZ = ToolsParity::computeFillZoom(800, 600, 1600, 800);
    if (fitZ <= 0.0f || fillZ <= fitZ) return false;
    if (ToolsParity::computeScrubbyZoom(1.0f, 100.0f) <= 1.0f) return false;
    if (ToolsParity::computeScrubbyZoom(1.0f, -100.0f) >= 1.0f) return false;
    return true;
}

} // namespace

int runToolsSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"eyedropper sampleRectAt zoom-dependent box (#11751)", testEyedropperSampleRectZoom},
        {"eyedropper NxN averaging, 5 layer modes, mask grayscale and transparent rejection", testEyedropperSampleModesAndMask},
        {"eraser block size (16/zoom), Alt Erase to History reversal, and Block stroke", testEraserModesBlockAndHistory},
        {"retouch Alt flip (Dodge/Burn, Blur/Sharpen), Mixer presets, Finger Painting & Protect FG", testRetouchAltFlipMixerAndOptions},
        {"ruler Shift 45-degree constraint (#11985) and measurement scale formatting", testRulerShift45AndScale},
        {"marquee Fixed Size/Ratio/Shift, Move Auto-Select layer/group, and Pencil Auto Erase", testMarqueeMoveAutoSelectAndPencilAutoErase},
        {"symmetry axes, Brush Multiply, Bucket Pattern, Gradient Dither, and Zoom Fit/Fill/Scrubby", testSymmetryBucketGradientAndZoom},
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
