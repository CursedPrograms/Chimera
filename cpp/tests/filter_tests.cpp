// Chimera - Filter menu self-tests ported from PhotoCraft (crates/algo/src/* tests).
#include "filters.h"
#include "blend.h"
#include "doc.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace {

static Work makeWork(int w, int h, float r = 0, float g = 0, float b = 0, float a = 1) {
    Work wk;
    wk.w = w; wk.h = h; wk.ox = 0; wk.oy = 0;
    wk.px.resize((size_t)w * h * 4);
    for (int i = 0; i < w * h; ++i) {
        wk.px[i * 4 + 0] = r;
        wk.px[i * 4 + 1] = g;
        wk.px[i * 4 + 2] = b;
        wk.px[i * 4 + 3] = a;
    }
    return wk;
}

static Work makeNoisyWork(int w, int h, uint32_t seed, bool withTransparent, bool quant8bit = true) {
    Work wk = makeWork(w, h);
    uint32_t s = seed;
    auto next = [&]() -> uint32_t {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    };
    for (int i = 0; i < w * h; ++i) {
        for (int c = 0; c < 4; ++c) {
            const uint32_t v = next();
            wk.px[i * 4 + c] = quant8bit ? ((v % 256) / 255.0f) : ((v % 10000) / 10000.0f);
        }
        if (withTransparent && (s % 7 == 0)) wk.px[i * 4 + 3] = 0.0f;
    }
    return wk;
}

// after PhotoCraft (crates/algo/src/blur/tests.rs small_gaussian_radii_blur_smoothly & small_gaussian_radii_soften_a_rendered_edge)
static bool testSmallGaussianRadiiBlurSmoothly() {
    auto spread = [](const std::vector<float>& k) {
        const float r = (float)(k.size() / 2);
        float acc = 0.0f;
        for (size_t i = 0; i < k.size(); ++i) {
            const float d = (float)i - r;
            acc += k[i] * d * d;
        }
        return acc;
    };
    auto tail = [](const std::vector<float>& k) {
        float acc = 0.0f;
        for (size_t i = k.size() / 2 + 1; i < k.size(); ++i) acc += k[i];
        return acc;
    };
    float last = 0.0f;
    for (int step = 1; step <= 20; ++step) {
        const float radius = step * 0.05f;
        const std::vector<float> k = fxGaussianBlurKernel(radius);
        float sum = 0.0f;
        for (float v : k) sum += v;
        if (std::fabs(sum - 1.0f) > 1e-5f) return false;
        if (radius < 1.0f && std::fabs(spread(k) - radius * radius) > 1e-4f) return false;
        const float edge = tail(k);
        if (!(edge > last)) return false;
        if (radius > 0.1f && edge - last >= 0.05f) return false;
        last = edge;
    }
    if (fxGaussianBlurKernel(0.1f).size() < 3) return false;
    if (std::fabs(tail(fxGaussianBlurKernel(0.999f)) - tail(fxGaussianBlurKernel(1.0f))) >= 0.005f) return false;
    if (!(tail(fxGaussianBlurKernel(0.34f)) > tail(fxGaussianBlurKernel(0.33f)))) return false;
    if (!(tail(fxGaussianBlurKernel(0.67f)) > tail(fxGaussianBlurKernel(0.66f)))) return false;
    if (fxGaussianBlurKernel(0.0f).size() != 1) return false;

    // Rendered hard edge softening at 0.1, 0.2, 0.3 px
    float lastEdge = 0.0f;
    for (float radius : {0.1f, 0.2f, 0.3f}) {
        Work w = makeWork(20, 4, 0, 0, 0, 1);
        for (int y = 0; y < 4; ++y)
            for (int x = 10; x < 20; ++x)
                w.at(x, y)[0] = w.at(x, y)[1] = w.at(x, y)[2] = 1.0f;
        fxGaussianBlurExact(w, radius);
        const float got = w.at(9, 1)[0];
        const float want = tail(fxGaussianBlurKernel(radius));
        if (std::fabs(got - want) > 1.0f / 255.0f) return false;
        if (!(got >= 1.0f / 255.0f && got > lastEdge)) return false;
        lastEdge = got;
    }
    return true;
}

// after PhotoCraft (crates/engine/src/filters.rs preset "filter.blur.blur" & "filter.blur.blurMore")
static bool testBlurAndBlurMoreImpulse() {
    // Blur More impulse response: single white pixel at (4,4) -> [1 2 1; 2 2 2; 1 2 1] / 14
    Work w = makeWork(9, 9, 0, 0, 0, 1);
    w.at(4, 4)[0] = w.at(4, 4)[1] = w.at(4, 4)[2] = 1.0f;
    fxBlurMore(w);
    const float expected[3][3] = {
        {1.0f / 14.0f, 2.0f / 14.0f, 1.0f / 14.0f},
        {2.0f / 14.0f, 2.0f / 14.0f, 2.0f / 14.0f},
        {1.0f / 14.0f, 2.0f / 14.0f, 1.0f / 14.0f}
    };
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (std::fabs(w.at(4 + dx, 4 + dy)[0] - expected[dy + 1][dx + 1]) > 1e-5f) return false;
        }
    }
    if (std::fabs(w.at(0, 0)[0]) > 1e-6f) return false;

    // Blur (Gaussian radius 0.6) softens an edge less than Blur More on an impulse centre
    Work b = makeWork(9, 9, 0, 0, 0, 1);
    b.at(4, 4)[0] = b.at(4, 4)[1] = b.at(4, 4)[2] = 1.0f;
    fxBlur(b);
    const float c = b.at(4, 4)[0];
    const float n = b.at(5, 4)[0];
    if (!(c > 0.3f && c < 0.8f && n > 0.05f && n < c)) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/blur/tests.rs surface_blur_8bit_histogram_matches_the_direct_sum
// & surface_blur_ranked_sums_match_the_weighted_window_at_any_depth)
static bool testSurfaceBlurFastPathsMatchDirect() {
    // 1. 8-bit noisy RGBA with transparent pixels: surface (histogram fast path) vs direct sum
    const Work base8 = makeNoisyWork(28, 22, 0x6c078965u, true, true);
    const float radii[4] = {1.0f, 4.0f, 12.0f, 12.0f};
    const float thresh[4] = {2.0f, 15.0f, 60.0f, 255.0f};
    for (int k = 0; k < 4; ++k) {
        Work a = base8, b = base8;
        fxSurfaceBlur(a, radii[k], thresh[k]);
        fxSurfaceBlurDirect(b, radii[k], thresh[k]);
        float maxErr = 0.0f;
        for (size_t i = 0; i < a.px.size(); ++i) maxErr = std::max(maxErr, std::fabs(a.px[i] - b.px[i]));
        if (maxErr > 1e-4f) return false;
    }

    // 2. Non-8-bit float levels: Fenwick-tree ranked sums vs direct sum
    const Work baseF = makeNoisyWork(28, 22, 0x1b873593u, true, false);
    for (int k = 0; k < 4; ++k) {
        Work a = baseF, b = baseF;
        fxSurfaceBlurRanked(a, radii[k], thresh[k]);
        fxSurfaceBlurDirect(b, radii[k], thresh[k]);
        float maxErr = 0.0f;
        for (size_t i = 0; i < a.px.size(); ++i) maxErr = std::max(maxErr, std::fabs(a.px[i] - b.px[i]));
        if (maxErr > 1e-4f) return false;
    }

    // 3. Edge preservation: a sharp black/white edge stays crisp while small noise on each side smooths
    Work step = makeWork(20, 10, 0.1f, 0.1f, 0.1f, 1.0f);
    for (int y = 0; y < 10; ++y) {
        for (int x = 0; x < 20; ++x) {
            const float base = x < 10 ? 0.1f : 0.9f;
            const float ripple = ((x + y) % 2 == 0) ? -0.02f : 0.02f;
            step.at(x, y)[0] = step.at(x, y)[1] = step.at(x, y)[2] = base + ripple;
        }
    }
    fxSurfaceBlur(step, 4.0f, 15.0f);
    // Left side stays near 0.1 and right side stays near 0.9 (edge preserved), while ripple is smoothed out
    if (std::fabs(step.at(9, 5)[0] - 0.1f) > 0.015f) return false;
    if (std::fabs(step.at(10, 5)[0] - 0.9f) > 0.015f) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/blur2/shape_tests.rs binary_kernel_sampling_including_fractional_square_is_preserved
// & point_convolution_independent_of_prefix_and_span_accumulation)
static bool testShapeBlurSpanCountsAndOracle() {
    struct Case { int shape; float r; double count; };
    const Case cases[] = {
        {FX_SHAPE_CIRCLE, 3.0f, 29.0},
        {FX_SHAPE_RING, 3.0f, 20.0},
        {FX_SHAPE_SQUARE, 3.0f, 49.0},
        {FX_SHAPE_SQUARE, 2.5f, 49.0},
        {FX_SHAPE_DIAMOND, 3.0f, 25.0},
        {FX_SHAPE_TRIANGLE, 3.0f, 18.0},
        {FX_SHAPE_CROSS, 3.0f, 13.0},
    };
    for (const auto& c : cases) {
        if (fxShapeBlurSpanCount(c.r, c.shape) != c.count) return false;
    }

    // All 9 shapes on an impulse pixel produce normalized, non-negative, shape-specific responses
    for (int sh = 0; sh <= FX_SHAPE_CROSS; ++sh) {
        Work w = makeWork(15, 15, 0, 0, 0, 1);
        w.at(7, 7)[0] = w.at(7, 7)[1] = w.at(7, 7)[2] = 1.0f;
        fxShapeBlur(w, 3.0f, sh);
        double sum = 0.0;
        for (int y = 0; y < 15; ++y)
            for (int x = 0; x < 15; ++x)
                sum += w.at(x, y)[0];
        if (std::fabs(sum - 1.0) > 1e-4) return false;
        // Ring has a hole at the centre (7,7) whereas Circle does not
        if (sh == FX_SHAPE_RING && w.at(7, 7)[0] > 1e-5f) return false;
        if (sh == FX_SHAPE_CIRCLE && w.at(7, 7)[0] <= 0.0f) return false;
    }

    // Premultiplied alpha preservation on noisy image
    Work alphaTest = makeNoisyWork(16, 12, 0x12345678u, true, true);
    fxShapeBlur(alphaTest, 2.5f, FX_SHAPE_HEXAGON);
    for (float v : alphaTest.px) {
        if (!std::isfinite(v) || v < -1e-4f || v > 1.0001f) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/blur2/smart_tests.rs)
static bool testSmartBlurModesAndEdgePreservation() {
    // Two regions (0.15 +/- 0.02 and 0.85 +/- 0.02) separated at x = 10
    Work base = makeWork(20, 16, 0, 0, 0, 1);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 20; ++x) {
            const float b = x < 10 ? 0.15f : 0.85f;
            const float d = ((x * 3 + y * 5) % 2 == 0) ? -0.02f : 0.02f;
            base.at(x, y)[0] = base.at(x, y)[1] = base.at(x, y)[2] = b + d;
        }
    }

    // Normal mode across all 3 qualities smooths interior noise while preserving the sharp edge
    for (int q = FX_BLUR_LOW; q <= FX_BLUR_HIGH; ++q) {
        Work w = base;
        fxSmartBlur(w, 4.0f, 25.0f, q, FX_SMART_NORMAL);
        if (std::fabs(w.at(9, 8)[0] - 0.15f) > 0.015f) return false;
        if (std::fabs(w.at(10, 8)[0] - 0.85f) > 0.015f) return false;
    }

    // Edge Only draws white along the x=9 / x=10 seam and black in flat interiors
    Work edgeOnly = base;
    fxSmartBlur(edgeOnly, 3.0f, 25.0f, FX_BLUR_HIGH, FX_SMART_EDGE_ONLY);
    if (edgeOnly.at(9, 8)[0] < 0.99f || edgeOnly.at(10, 8)[0] < 0.99f) return false;
    if (edgeOnly.at(2, 8)[0] > 0.01f || edgeOnly.at(17, 8)[0] > 0.01f) return false;

    // Overlay Edge draws white on edges and keeps original pixels in flat interiors
    Work overlay = base;
    fxSmartBlur(overlay, 3.0f, 25.0f, FX_BLUR_HIGH, FX_SMART_OVERLAY_EDGE);
    if (overlay.at(9, 8)[0] < 0.99f) return false;
    if (std::fabs(overlay.at(2, 8)[0] - base.at(2, 8)[0]) > 1e-5f) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/blur2.rs lens_blur)
static bool testLensBlurBokehHighlightsDepthAndNoise() {
    // 1. Specular highlight boost blooms bright pixel brighter than unboosted
    Work dotA = makeWork(25, 25, 0.05f, 0.05f, 0.05f, 1.0f);
    dotA.at(12, 12)[0] = dotA.at(12, 12)[1] = dotA.at(12, 12)[2] = 0.98f;
    Work dotB = dotA;

    FxLensBlurSpec sp;
    sp.radius = 5.0f;
    sp.blades = 6;
    sp.curvature = 0.0f;
    sp.brightness = 0.0f;
    sp.threshold = 220.0f;
    fxLensBlur(dotA, sp);

    sp.brightness = 100.0f;
    fxLensBlur(dotB, sp);
    if (!(dotB.at(12, 12)[0] > dotA.at(12, 12)[0] + 0.01f)) return false;

    // 2. Depth map from layer mask: pixels at focal distance stay sharp while far-from-focal blur
    Work dimg = makeWork(24, 12, 0, 0, 0, 1);
    std::vector<uint8_t> mask(24 * 12, 0);
    for (int y = 0; y < 12; ++y) {
        for (int x = 0; x < 24; ++x) {
            const float stripe = (x % 2 == 0) ? 0.0f : 1.0f;
            dimg.at(x, y)[0] = dimg.at(x, y)[1] = dimg.at(x, y)[2] = stripe;
            mask[(size_t)y * 24 + x] = x < 12 ? 0 : 255; // left = depth 0 (in focus), right = depth 255 (out of focus)
        }
    }
    FxLensBlurSpec dsp;
    dsp.radius = 6.0f;
    dsp.depth = FX_DEPTH_LAYER_MASK;
    dsp.focal = 0.0f;
    dsp.invert = false;
    dsp.maskData = &mask;
    dsp.maskW = 24;
    dsp.maskH = 12;
    Work dOut = dimg;
    fxLensBlur(dOut, dsp);
    // Left contrast remains high (in focus), right contrast is strongly blurred
    const float leftContrast = std::fabs(dOut.at(4, 6)[0] - dOut.at(5, 6)[0]);
    const float rightContrast = std::fabs(dOut.at(18, 6)[0] - dOut.at(19, 6)[0]);
    if (!(leftContrast > 0.8f && rightContrast < 0.25f)) return false;

    // Invert depth swaps which side is in focus
    dsp.invert = true;
    Work dInv = dimg;
    fxLensBlur(dInv, dsp);
    const float leftContrastInv = std::fabs(dInv.at(4, 6)[0] - dInv.at(5, 6)[0]);
    const float rightContrastInv = std::fabs(dInv.at(18, 6)[0] - dInv.at(19, 6)[0]);
    if (!(rightContrastInv > 0.8f && leftContrastInv < 0.25f)) return false;

    // 3. Noise injection (uniform & gaussian) modifies flat image
    Work flat = makeWork(16, 16, 0.5f, 0.5f, 0.5f, 1.0f);
    FxLensBlurSpec nsp;
    nsp.radius = 2.0f;
    nsp.noise = 50.0f;
    nsp.gaussianNoise = true;
    nsp.mono = true;
    nsp.seed = 42;
    fxLensBlur(flat, nsp);
    float diff = 0.0f;
    for (int i = 0; i < 16 * 16; ++i) {
        if (std::fabs(flat.px[i * 4 + 0] - flat.px[i * 4 + 1]) > 1e-5f) return false; // mono noise equal across RGB
        diff += std::fabs(flat.px[i * 4 + 0] - 0.5f);
    }
    if (diff < 1.0f) return false;
    return true;
}

static bool testFilterRecordDispatchAndLastFilter() {
    Doc doc = newDoc(20, 20, true);
    const uint8_t fg[3] = {10, 20, 30}, bg[3] = {240, 230, 220};

    if (filterHasDialog("filter.blur.blur") || filterHasDialog("filter.blur.blurMore")) return false;
    if (!filterHasDialog("filter.blur.surfaceBlur") || !filterHasDialog("filter.blur.lensBlur") ||
        !filterHasDialog("filter.blur.shapeBlur") || !filterHasDialog("filter.blur.smartBlur")) return false;

    const char* blurIds[] = {
        "filter.blur.blur",
        "filter.blur.blurMore",
        "filter.blur.surfaceBlur",
        "filter.blur.smartBlur",
        "filter.blur.shapeBlur",
        "filter.blur.lensBlur",
    };
    for (const char* id : blurIds) {
        FilterRecord rec = filterDefaultRecord(id, fg, bg);
        if (!rec.valid() || rec.label.empty()) return false;
        Work w = makeWork(20, 20, 0.1f, 0.2f, 0.3f, 1.0f);
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 20; ++x)
                w.at(x, y)[0] = (x < 10 ? 0.1f : 0.85f) + (((x + y) % 2) ? 0.03f : 0.0f);
        const Work before = w;
        if (!applyFilterRecord(w, doc, {0, 0, 20, 20}, rec)) return false;
        float delta = 0.0f;
        for (size_t i = 0; i < w.px.size(); ++i) delta += std::fabs(w.px[i] - before.px[i]);
        if (delta < 1e-3f) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/gallery.rs, gallery/tests.rs, gallery/tilt_shift_tests.rs)
static bool testBlurGalleryFieldIrisTiltShift() {
    auto makeStripes = [](int w, int h) {
        Work wk = makeWork(w, h, 0, 0, 0, 1);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float v = ((x + y) % 2 == 0) ? 0.0f : 1.0f;
                wk.at(x, y)[0] = wk.at(x, y)[1] = wk.at(x, y)[2] = v;
            }
        return wk;
    };

    // 1. Field Blur: pin at left (blur=0) stays sharp, pin at right (blur=25) blurs strongly
    Work fb = makeStripes(48, 24);
    fxFieldBlur(fb, {0, 0, 48, 24}, {{0.1f, 0.5f, 0.0f}, {0.9f, 0.5f, 25.0f}});
    const float fbLeft = std::fabs(fb.at(4, 12)[0] - fb.at(5, 12)[0]);
    const float fbRight = std::fabs(fb.at(42, 12)[0] - fb.at(43, 12)[0]);
    if (!(fbLeft > 0.7f && fbRight < 0.25f)) return false;

    // 2. Iris Blur: centre inside ellipse stays sharp, corners outside blur strongly
    Work ib = makeStripes(48, 48);
    FxIrisPin ip;
    ip.x = 0.5f; ip.y = 0.5f; ip.radiusX = 0.25f; ip.radiusY = 0.25f; ip.feather = 0.4f; ip.blur = 25.0f;
    fxIrisBlur(ib, {0, 0, 48, 48}, {ip});
    const float ibCentre = std::fabs(ib.at(24, 24)[0] - ib.at(25, 24)[0]);
    const float ibCorner = std::fabs(ib.at(2, 2)[0] - ib.at(3, 2)[0]);
    if (!(ibCentre > 0.9f && ibCorner < 0.25f)) return false;

    // Multi-pin Iris Blur: sharpness from second pin at top-left wins there too
    Work ib2 = makeStripes(48, 48);
    FxIrisPin ip2 = ip;
    ip2.x = 0.1f; ip2.y = 0.1f;
    fxIrisBlur(ib2, {0, 0, 48, 48}, {ip, ip2});
    const float ib2Corner = std::fabs(ib2.at(4, 4)[0] - ib2.at(5, 4)[0]);
    if (!(ib2Corner > 0.9f)) return false;

    // 3. Tilt-Shift: horizontal focus band at centre stays sharp, top & bottom blur; NaN blur is identity
    Work ts = makeStripes(48, 48);
    fxTiltShift(ts, {0, 0, 48, 48}, 25.0f, 0.5f, 0.5f, 0.0f, 0.12f, 0.12f);
    const float tsMid = std::fabs(ts.at(24, 24)[0] - ts.at(25, 24)[0]);
    const float tsTop = std::fabs(ts.at(24, 2)[0] - ts.at(25, 2)[0]);
    if (!(tsMid > 0.9f && tsTop < 0.25f)) return false;

    Work tsNan = makeStripes(16, 16);
    const Work tsNanOrig = tsNan;
    fxTiltShift(tsNan, {0, 0, 16, 16}, std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.5f, 0.0f, 0.1f, 0.15f);
    if (tsNan.px != tsNanOrig.px) return false;
    return true;
}

static bool testBlurGallerySpinAndPath() {
    // 1. Spin Blur: vertical stripe blurs inside the ellipse, stays untouched outside
    Work sp = makeWork(48, 48, 0, 0, 0, 1);
    for (int y = 0; y < 48; ++y)
        for (int x = 23; x <= 25; ++x)
            sp.at(x, y)[0] = sp.at(x, y)[1] = sp.at(x, y)[2] = 1.0f;
    Work spBefore = sp;
    FxSpinPin pin;
    pin.x = 0.5f; pin.y = 0.5f; pin.radiusX = 0.3f; pin.radiusY = 0.3f; pin.angle = 0.0f; pin.blurAngle = 45.0f;
    fxSpinBlur(sp, {0, 0, 48, 48}, {pin});
    // Pixel outside ellipse (24, 2) untouched
    if (std::fabs(sp.at(24, 2)[0] - spBefore.at(24, 2)[0]) > 1e-5f) return false;
    // Pixel inside ellipse near stripe (20, 15) picks up smeared white from rotation
    if (!(sp.at(20, 15)[0] > 0.05f)) return false;

    // 2. Path Blur: horizontal path blurs vertical line horizontally; taper reduces blur near end
    Work pb = makeWork(48, 24, 0, 0, 0, 1);
    for (int y = 0; y < 24; ++y) {
        pb.at(12, y)[0] = pb.at(12, y)[1] = pb.at(12, y)[2] = 1.0f; // near start
        pb.at(38, y)[0] = pb.at(38, y)[1] = pb.at(38, y)[2] = 1.0f; // near end
    }
    FxBlurPath path;
    path.points = {{0.1f, 0.5f}, {0.9f, 0.5f}};
    path.speed = 20.0f;
    path.taper = 95.0f;
    fxPathBlur(pb, {0, 0, 48, 24}, {path});
    // Start line smeared wider -> peak lower than tapered end line
    if (!(pb.at(12, 12)[0] < pb.at(38, 12)[0] - 0.1f)) return false;
    if (!(pb.at(16, 12)[0] > 0.01f)) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/distort2.rs tests & tests/ext.rs displace_shifts_by_map_and_shear_by_curve)
static bool testDistortDisplaceShearZigZag() {
    // 1. Shear Catmull-Rom curve interpolation & clamping
    const std::vector<std::pair<float, float>> cpts = {{0.0f, 0.0f}, {0.5f, 0.4f}, {1.0f, -0.2f}};
    if (std::fabs(fxShearCurveAt(cpts, 0.5f) - 0.4f) > 1e-6f) return false;
    if (std::fabs(fxShearCurveAt(cpts, 1.0f) + 0.2f) > 1e-6f) return false;
    if (fxShearCurveAt(cpts, -1.0f) != 0.0f) return false;
    if (std::fabs(fxShearCurveAt({{0.0f, 0.3f}, {1.0f, 0.3f}}, 0.42f) - 0.3f) > 1e-6f) return false;

    // 2. Displace: constant map R=0.75 (shift = +0.5 * 25/100 * 128 = +16 px) wraps cleanly
    Work disp = makeWork(40, 20, 0, 0, 0, 1);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 40; ++x)
            disp.at(x, y)[0] = (float)x / 39.0f;
    std::vector<float> mapPx(4 * 4 * 4, 0.5f);
    for (int i = 0; i < 16; ++i) { mapPx[i * 4 + 0] = 0.75f; mapPx[i * 4 + 3] = 1.0f; }
    Work dispOut = disp;
    fxDisplace(dispOut, {0, 0, 40, 20}, 25.0f, 0.0f, false, FX_UNDEF_WRAP, mapPx.data(), 4, 4, 4);
    // Pixel at x=4 samples x = 4 + 16 = 20 -> 20/39
    if (std::fabs(dispOut.at(4, 10)[0] - 20.0f / 39.0f) > 1e-3f) return false;
    // Neutral map (0.5) is identity
    std::vector<float> neutral(4 * 4 * 4, 0.5f);
    Work dispId = disp;
    fxDisplace(dispId, {0, 0, 40, 20}, 50.0f, 50.0f, true, FX_UNDEF_REPEAT, neutral.data(), 4, 4, 4);
    for (size_t i = 0; i < disp.px.size(); ++i)
        if (std::fabs(dispId.px[i] - disp.px[i]) > 1e-4f) return false;

    // 3. Shear: constant +0.2 offset shifts every row right by 0.2 * 40 / 2 = 4 px (Transparent leaves left edge transparent)
    Work sh = disp;
    fxShear(sh, {0, 0, 40, 20}, {{0.0f, 0.2f}, {1.0f, 0.2f}}, FX_UNDEF_TRANSPARENT);
    if (sh.at(1, 10)[3] > 1e-4f) return false; // shifted in from outside -> transparent
    if (std::fabs(sh.at(10, 10)[0] - 6.0f / 39.0f) > 1e-3f) return false;

    // 4. ZigZag: all 3 styles modify pixels inside inscribed circle, leave corners outside untouched, amount=0 is identity
    Work zzBase = makeWork(40, 40, 0, 0, 0, 1);
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 40; ++x)
            zzBase.at(x, y)[0] = (float)x / 39.0f, zzBase.at(x, y)[1] = (float)y / 39.0f;
    for (int st = 0; st <= FX_ZIGZAG_AROUND_CENTER; ++st) {
        Work zz = zzBase;
        fxZigZag(zz, {0, 0, 40, 40}, 60.0f, 4.0f, st);
        // Corner (1,1) is outside inscribed circle (r > 20) -> untouched
        if (std::fabs(zz.at(1, 1)[0] - zzBase.at(1, 1)[0]) > 1e-5f) return false;
        // Interior pixels changed
        float delta = 0.0f;
        for (int y = 10; y < 30; ++y)
            for (int x = 10; x < 30; ++x)
                delta += std::fabs(zz.at(x, y)[0] - zzBase.at(x, y)[0]) + std::fabs(zz.at(x, y)[1] - zzBase.at(x, y)[1]);
        if (delta < 1.0f) return false;
    }
    Work zzZero = zzBase;
    fxZigZag(zzZero, {0, 0, 40, 40}, 0.0f, 5.0f, FX_ZIGZAG_POND_RIPPLES);
    if (zzZero.px != zzBase.px) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/noise.rs, denoise.rs, crates/engine/src/filters.rs)
static bool testNoiseDespeckleDustReduceNoise() {
    // 1. Dust & Scratches: removes isolated bright speck while threshold protects subtle texture
    Work dust = makeWork(20, 20, 0.2f, 0.2f, 0.2f, 1.0f);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            dust.at(x, y)[0] = dust.at(x, y)[1] = dust.at(x, y)[2] = 0.2f + (((x + y) % 2) ? 0.02f : 0.0f);
    // Isolated bright white speck at (10,10)
    dust.at(10, 10)[0] = dust.at(10, 10)[1] = dust.at(10, 10)[2] = 1.0f;
    const Work dustBefore = dust;
    fxDustAndScratches(dust, 2.0f, 30.0f);
    // Speck removed (near 0.2)
    if (dust.at(10, 10)[0] > 0.3f) return false;
    // Subtle 0.02 (~5 levels < 30 threshold) texture pixel untouched
    if (std::fabs(dust.at(3, 4)[0] - dustBefore.px[(4 * 20 + 3) * 4]) > 1e-5f) return false;

    // 2. Despeckle matches Surface Blur (radius=2, threshold=12)
    Work dsA = makeNoisyWork(20, 20, 0xabcdef01u, false, true);
    Work dsB = dsA;
    fxDespeckle(dsA);
    fxSurfaceBlur(dsB, 2.0f, 12.0f);
    for (size_t i = 0; i < dsA.px.size(); ++i)
        if (std::fabs(dsA.px[i] - dsB.px[i]) > 1e-5f) return false;

    // 3. Reduce Noise: reduces both luminance and colour noise while preserving a sharp step edge
    Work rn = makeWork(32, 32, 0, 0, 0, 1);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const float base = x < 16 ? 0.2f : 0.8f;
            const float n0 = (fxHash01(x, y, 0, 7) - 0.5f) * 0.12f;
            const float n1 = (fxHash01(x, y, 1, 7) - 0.5f) * 0.12f;
            const float n2 = (fxHash01(x, y, 2, 7) - 0.5f) * 0.12f;
            rn.at(x, y)[0] = std::clamp(base + n0, 0.0f, 1.0f);
            rn.at(x, y)[1] = std::clamp(base + n1, 0.0f, 1.0f);
            rn.at(x, y)[2] = std::clamp(base + n2, 0.0f, 1.0f);
        }
    }
    auto chromaVar = [](const Work& wk) {
        double acc = 0.0;
        for (int y = 4; y < 28; ++y)
            for (int x = 4; x < 12; ++x) {
                const float* p = &wk.px[(y * wk.w + x) * 4];
                acc += std::fabs(p[0] - p[1]) + std::fabs(p[2] - p[1]);
            }
        return acc;
    };
    const double beforeChroma = chromaVar(rn);
    fxReduceNoise(rn, 8.0f, 40.0f, 80.0f, 10.0f, true);
    const double afterChroma = chromaVar(rn);
    if (!(afterChroma < beforeChroma * 0.5)) return false;
    // Step edge at x=15 vs x=16 preserved
    if (!(rn.at(16, 16)[0] - rn.at(15, 16)[0] > 0.35f)) return false;

    // Zero params is identity
    Work rnZero = makeNoisyWork(16, 16, 99u, false, true);
    const Work rnZeroOrig = rnZero;
    fxReduceNoise(rnZero, 0.0f, 60.0f, 0.0f, 0.0f, false);
    if (rnZero.px != rnZeroOrig.px) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/pixelate.rs & pixelate/tests.rs)
static bool testPixelateHalftoneFacetFragmentMezzotint() {
    // 1. Color Halftone: mid-grey creates a dot pattern whose average matches ~0.5; pure white stays white, pure black stays black
    const float angles[4] = {108.0f, 162.0f, 90.0f, 45.0f};
    Work htMid = makeWork(32, 32, 0.5f, 0.5f, 0.5f, 1.0f);
    fxColorHalftone(htMid, {0, 0, 32, 32}, 6.0f, angles);
    double sumR = 0.0;
    float minR = 1.0f, maxR = 0.0f;
    for (int i = 0; i < 32 * 32; ++i) {
        sumR += htMid.px[i * 4];
        minR = std::min(minR, htMid.px[i * 4]);
        maxR = std::max(maxR, htMid.px[i * 4]);
    }
    const double avgR = sumR / (32.0 * 32.0);
    if (!(minR < 0.05f && maxR > 0.95f && avgR > 0.35 && avgR < 0.65)) return false;

    Work htWhite = makeWork(16, 16, 1.0f, 1.0f, 1.0f, 1.0f);
    fxColorHalftone(htWhite, {0, 0, 16, 16}, 6.0f, angles);
    for (int i = 0; i < 16 * 16; ++i) if (htWhite.px[i * 4] < 0.99f) return false;

    // 2. Facet: Kuwahara preserves sharp step edge while smoothing small noise within each side
    Work fc = makeWork(20, 16, 0, 0, 0, 1);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 20; ++x) {
            const float b = x < 10 ? 0.1f : 0.9f;
            const float j = ((x + y) % 2) ? 0.02f : -0.02f;
            fc.at(x, y)[0] = fc.at(x, y)[1] = fc.at(x, y)[2] = b + j;
        }
    fxFacet(fc);
    if (std::fabs(fc.at(9, 8)[0] - 0.1f) > 0.02f) return false;
    if (std::fabs(fc.at(10, 8)[0] - 0.9f) > 0.02f) return false;

    // 3. Fragment: single white pixel at (10,10) echoes to (6,10), (14,10), (10,6), (10,14) at 0.25 each
    Work fr = makeWork(21, 21, 0, 0, 0, 1);
    fr.at(10, 10)[0] = fr.at(10, 10)[1] = fr.at(10, 10)[2] = 1.0f;
    fxFragment(fr);
    if (std::fabs(fr.at(6, 10)[0] - 0.25f) > 1e-5f || std::fabs(fr.at(14, 10)[0] - 0.25f) > 1e-5f ||
        std::fabs(fr.at(10, 6)[0] - 0.25f) > 1e-5f || std::fabs(fr.at(10, 14)[0] - 0.25f) > 1e-5f ||
        std::fabs(fr.at(10, 10)[0]) > 1e-5f) return false;

    // 4. Mezzotint: all 10 types produce pure 0/1 channel outputs with mean near input 0.5
    for (int kind = 0; kind <= FX_MEZZO_LONG_STROKES; ++kind) {
        Work mz = makeWork(32, 32, 0.5f, 0.5f, 0.5f, 1.0f);
        fxMezzotint(mz, kind, 42u);
        double ones = 0.0;
        for (int i = 0; i < 32 * 32; ++i) {
            for (int c = 0; c < 3; ++c) {
                const float v = mz.px[i * 4 + c];
                if (v != 0.0f && v != 1.0f) return false;
                ones += v;
            }
        }
        const double frac = ones / (32.0 * 32.0 * 3.0);
        if (!(frac > 0.2 && frac < 0.8)) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/render.rs, lens_flare.rs, render2.rs tests)
static bool testRenderFibersLensFlareLighting() {
    const uint8_t fg[3] = {20, 40, 200}, bg[3] = {230, 210, 50};
    // 1. Fibers: vertical streaks vary more horizontally than vertically, stay between fg and bg, seeded
    Work fibA = makeWork(48, 48, 0, 0, 0, 1);
    fxFibers(fibA, {0, 0, 48, 48}, 24.0f, 16.0f, 7u, fg, bg);
    Work fibB = makeWork(48, 48, 0, 0, 0, 1);
    fxFibers(fibB, {0, 0, 48, 48}, 24.0f, 16.0f, 7u, fg, bg);
    if (fibA.px != fibB.px) return false;
    Work fibC = makeWork(48, 48, 0, 0, 0, 1);
    fxFibers(fibC, {0, 0, 48, 48}, 24.0f, 16.0f, 99u, fg, bg);
    if (fibA.px == fibC.px) return false;
    double dxSum = 0.0, dySum = 0.0;
    for (int y = 0; y < 47; ++y) {
        for (int x = 0; x < 47; ++x) {
            const float* p = fibA.at(x, y);
            if (p[0] < fg[0] / 255.0f - 1e-4f || p[0] > bg[0] / 255.0f + 1e-4f) return false;
            dxSum += std::fabs(fibA.at(x + 1, y)[0] - p[0]);
            dySum += std::fabs(fibA.at(x, y + 1)[0] - p[0]);
        }
    }
    if (!(dxSum > dySum * 2.0)) return false;

    // 2. Lens Flare: all 4 lens types add light over black, brightness scales intensity, extreme coords stay finite
    for (int lt = 0; lt <= FX_LENS_MOVIE_PRIME; ++lt) {
        Work lfLo = makeWork(64, 64, 0, 0, 0, 1);
        Work lfHi = makeWork(64, 64, 0, 0, 0, 1);
        fxLensFlare(lfLo, {0, 0, 64, 64}, 50.0f, 0.35f, 0.35f, lt);
        fxLensFlare(lfHi, {0, 0, 64, 64}, 200.0f, 0.35f, 0.35f, lt);
        double sumLo = 0.0, sumHi = 0.0;
        for (int i = 0; i < 64 * 64; ++i) {
            sumLo += lfLo.px[i * 4] + lfLo.px[i * 4 + 1] + lfLo.px[i * 4 + 2];
            sumHi += lfHi.px[i * 4] + lfHi.px[i * 4 + 1] + lfHi.px[i * 4 + 2];
        }
        if (!(sumLo > 1.0 && sumHi > sumLo)) return false;
    }
    Work lfExtreme = makeWork(16, 16, 0.2f, 0.3f, 0.4f, 1.0f);
    const Work lfExtOrig = lfExtreme;
    fxLensFlare(lfExtreme, {0, 0, 16, 16}, 100.0f, 1e38f, 1e38f, FX_LENS_ZOOM);
    for (float v : lfExtreme.px) if (!std::isfinite(v)) return false;
    (void)lfExtOrig;

    // 3. Lighting Effects: Spot illuminates target more than corner; bump texture alters normals
    Work litBase = makeWork(48, 48, 0.6f, 0.6f, 0.6f, 1.0f);
    FxLightingSpec lsp;
    FxLight spot;
    spot.kind = FX_LIGHT_SPOT;
    spot.x = 0.5f; spot.y = 0.5f; spot.z = 0.4f;
    spot.targetX = 0.5f; spot.targetY = 0.5f;
    spot.intensity = 80.0f; spot.cone = 25.0f; spot.hotspot = 40.0f;
    lsp.lights.push_back(spot);
    lsp.ambience = 0.0f;
    Work litSpot = litBase;
    fxLightingEffects(litSpot, {0, 0, 48, 48}, lsp);
    if (!(litSpot.at(24, 24)[0] > litSpot.at(2, 2)[0] + 0.3f)) return false;

    // Point and Infinite light kinds also produce valid lit output with luminance bump map
    Work bump = makeWork(32, 32, 0.5f, 0.5f, 0.5f, 1.0f);
    for (int y = 0; y < 32; ++y)
        for (int x = 16; x < 32; ++x)
            bump.at(x, y)[0] = bump.at(x, y)[1] = bump.at(x, y)[2] = 0.8f;
    FxLightingSpec ilsp;
    FxLight inf;
    inf.kind = FX_LIGHT_INFINITE; inf.angle = 0.0f; inf.elevation = 35.0f; inf.intensity = 60.0f;
    ilsp.lights.push_back(inf);
    ilsp.texture = FX_TEX_LUMINANCE; ilsp.height = 80.0f; ilsp.whiteIsHigh = true;
    Work bumpOut = bump;
    fxLightingEffects(bumpOut, {0, 0, 32, 32}, ilsp);
    // Seam pixel x=15 has positive hx -> normal tilts left -> faces opposite angle=0 light -> darker than flat x=8
    if (!(bumpOut.at(15, 16)[0] < bumpOut.at(8, 16)[0] - 0.05f)) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/render2.rs tests: renderers_are_deterministic_and_seeded & composite_draws_a_disc_and_respects_the_clip)
static bool testRenderFlameTreePictureFrame() {
    auto countAlpha = [](const Work& wk) {
        int n = 0;
        for (int i = 0; i < wk.w * wk.h; ++i) if (wk.px[i * 4 + 3] > 0.01f) ++n;
        return n;
    };

    // 1. Flame: all 6 types draw non-empty pixels and are deterministic + seed-sensitive
    FxFlameSpec fs;
    fs.length = 45.0f; fs.width = 16.0f; fs.interval = 25.0f; fs.quality = 1;
    Work flA = makeWork(80, 60, 0, 0, 0, 0);
    Work flB = makeWork(80, 60, 0, 0, 0, 0);
    fxFlame(flA, {0, 0, 80, 60}, fs);
    fxFlame(flB, {0, 0, 80, 60}, fs);
    if (flA.px != flB.px || countAlpha(flA) < 50) return false;
    for (int ft = 0; ft <= 5; ++ft) {
        FxFlameSpec f2 = fs; f2.flameType = ft;
        Work fw = makeWork(80, 60, 0, 0, 0, 0);
        fxFlame(fw, {0, 0, 80, 60}, f2);
        if (countAlpha(fw) < 10) return false;
    }

    // 2. Tree: all 34 species produce pixels, deterministic, seed changes output, clip respected
    int treeCount = 0;
    const char* const* treeNames = fxTreeTypeNames(treeCount);
    if (treeCount != 34 || !treeNames[0] || !treeNames[33]) return false;
    FxTreeSpec ts;
    ts.seed = 0;
    Work trA = makeWork(80, 80, 0, 0, 0, 0);
    Work trB = makeWork(80, 80, 0, 0, 0, 0);
    Work trC = makeWork(80, 80, 0, 0, 0, 0);
    fxTree(trA, {0, 0, 80, 80}, ts);
    fxTree(trB, {0, 0, 80, 80}, ts);
    ts.seed = 7;
    fxTree(trC, {0, 0, 80, 80}, ts);
    if (trA.px != trB.px || trA.px == trC.px) return false;
    // Clip check: only left half [0..40) allowed
    Work trClip = makeWork(80, 80, 0, 0, 0, 0);
    fxTree(trClip, {0, 0, 40, 80}, ts);
    for (int y = 0; y < 80; ++y)
        for (int x = 40; x < 80; ++x)
            if (trClip.at(x, y)[3] > 0.0f) return false;
    for (int k = 1; k <= 34; ++k) {
        FxTreeSpec sk; sk.baseTreeType = k;
        Work tw = makeWork(64, 64, 0, 0, 0, 0);
        fxTree(tw, {0, 0, 64, 64}, sk);
        if (countAlpha(tw) < 20) return false;
    }

    // 3. Picture Frame: all 16 styles produce border pixels while centre stays clear
    int frameCount = 0;
    const char* const* frameNames = fxFrameStyleNames(frameCount);
    if (frameCount != 16 || !frameNames[0] || !frameNames[15]) return false;
    for (int k = 1; k <= 16; ++k) {
        FxFrameSpec pf; pf.frame = k; pf.margin = 4.0f; pf.size = 45.0f;
        Work pw = makeWork(80, 80, 0, 0, 0, 0);
        fxPictureFrame(pw, {0, 0, 80, 80}, pf);
        if (countAlpha(pw) < 30) return false;
        if (pw.at(40, 40)[3] > 0.01f) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/sharpen.rs, sharpen/exact.rs, sharpen/tests.rs)
static bool testSharpenPresetsExactAndSmart() {
    // 1. Flat field stays unchanged at every radius; transparent pixels untouched
    Work flat = makeWork(17, 9, 0.25f, 0.5f, 0.75f, 0.7f);
    flat.at(3, 3)[3] = 0.0f; flat.at(3, 3)[0] = 0.9f;
    const Work flatOrig = flat;
    fxUnsharpMaskExact(flat, 300.0f, 3.25f, 0.0f);
    for (size_t i = 0; i < flat.px.size(); ++i)
        if (std::fabs(flat.px[i] - flatOrig.px[i]) > 1e-5f) return false;

    // 2. Sharp step edge: Sharpen More boosts edge halo stronger than Sharpen; Sharpen Edges protects small ripples
    Work step = makeWork(20, 8, 0, 0, 0, 1);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 20; ++x)
            step.at(x, y)[0] = step.at(x, y)[1] = step.at(x, y)[2] = (x < 10 ? 0.25f : 0.75f);
    Work s1 = step, s2 = step;
    fxSharpen(s1);
    fxSharpenMore(s2);
    if (!(s1.at(10, 4)[0] > 0.75f && s2.at(10, 4)[0] > s1.at(10, 4)[0] && s2.at(9, 4)[0] < s1.at(9, 4)[0])) return false;

    // Small ripple (~0.008 < 6/255 threshold) ignored by Sharpen Edges
    Work ripple = makeWork(16, 8, 0.5f, 0.5f, 0.5f, 1.0f);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x)
            ripple.at(x, y)[0] = 0.5f + ((x % 2) ? 0.004f : -0.004f);
    const Work rippleOrig = ripple;
    fxSharpenEdges(ripple);
    if (std::fabs(ripple.at(8, 4)[0] - rippleOrig.px[(4 * 16 + 8) * 4]) > 1e-5f) return false;

    // 3. Smart Sharpen: reduceNoise suppresses small noise amplification while sharpening strong edges
    Work sm = makeWork(24, 12, 0, 0, 0, 1);
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 24; ++x) {
            const float b = x < 12 ? 0.2f : 0.8f;
            const float n = ((x + y) % 2) ? 0.005f : -0.005f;
            sm.at(x, y)[0] = sm.at(x, y)[1] = sm.at(x, y)[2] = b + n;
        }
    Work smNoNR = sm, smNR = sm;
    fxSmartSharpen(smNoNR, 200.0f, 1.5f, 0.0f);
    fxSmartSharpen(smNR, 200.0f, 1.5f, 100.0f);
    // In flat noisy region x=4, reduceNoise=100 keeps deviation much smaller than reduceNoise=0
    const float devNoNR = std::fabs(smNoNR.at(4, 6)[0] - 0.2f);
    const float devNR = std::fabs(smNR.at(4, 6)[0] - 0.2f);
    if (!(devNR < devNoNR * 0.6f)) return false;
    // Strong edge at x=12 still gets sharpened noticeably even with reduceNoise=100
    if (!(smNR.at(12, 6)[0] > 0.85f)) return false;

    // 4. Malformed / NaN / negative-radius inputs stop gracefully without altering pixels
    Work bad = step;
    fxUnsharpMaskExact(bad, std::numeric_limits<float>::quiet_NaN(), 1.0f, 0.0f);
    fxUnsharpMaskExact(bad, 100.0f, -1.0f, 0.0f);
    fxUnsharpMaskExact(bad, 100.0f, std::numeric_limits<float>::infinity(), 0.0f);
    fxSmartSharpen(bad, 100.0f, std::numeric_limits<float>::quiet_NaN(), 10.0f);
    if (bad.px != step.px) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/stylize2.rs, stylize2/tests.rs, oil.rs tests)
static bool testStylizeDiffuseExtrudeTilesTraceWindOil() {
    // 1. Diffuse: Darken Only never brightens, Lighten Only never darkens, Anisotropic reduces noise
    Work base = makeNoisyWork(24, 20, 0x13579bdfu, false, true);
    Work dDark = base, dLight = base, dAniso = base;
    fxDiffuse(dDark, FX_DIFFUSE_DARKEN, 11u);
    fxDiffuse(dLight, FX_DIFFUSE_LIGHTEN, 11u);
    fxDiffuse(dAniso, FX_DIFFUSE_ANISOTROPIC, 11u);
    for (int i = 0; i < 24 * 20; ++i) {
        const float l0 = fxLuma(&base.px[i * 4]);
        if (fxLuma(&dDark.px[i * 4]) > l0 + 1e-5f) return false;
        if (fxLuma(&dLight.px[i * 4]) < l0 - 1e-5f) return false;
    }
    if (dAniso.px == base.px) return false;

    // 2. Extrude: swept blocks match direct reference bit-for-bit across flags; Pyramids shade faces
    Work exBase = makeNoisyWork(32, 24, 0x2545f491u, false, true);
    for (int flags = 0; flags < 8; ++flags) {
        FxExtrudeSpec sp;
        sp.kind = FX_EXTRUDE_BLOCKS;
        sp.size = 7.0f; sp.depth = 120.0f; sp.seed = 17u;
        sp.levelBased = (flags & 1) != 0;
        sp.solidFront = (flags & 2) != 0;
        sp.maskIncomplete = (flags & 4) != 0;
        Work fast = exBase, ref = exBase;
        fxExtrude(fast, {0, 0, 32, 24}, sp);
        fxExtrudeDirect(ref, {0, 0, 32, 24}, sp);
        for (size_t i = 0; i < fast.px.size(); ++i)
            if (std::fabs(fast.px[i] - ref.px[i]) > 1e-5f) return false;
    }
    FxExtrudeSpec pyr; pyr.kind = FX_EXTRUDE_PYRAMIDS; pyr.size = 8.0f; pyr.depth = 100.0f;
    Work exPyr = exBase;
    fxExtrude(exPyr, {0, 0, 32, 24}, pyr);
    if (exPyr.px == exBase.px) return false;

    // 3. Wind: scatter streaks match wind_direct bit-for-bit for Wind & Blast in both directions; Stagger shifts rows
    for (int method : {FX_WIND_WIND, FX_WIND_BLAST}) {
        for (bool right : {false, true}) {
            Work fast = exBase, ref = exBase;
            fxWind(fast, method, right, 777u);
            fxWindDirect(ref, method, right, 777u);
            for (size_t i = 0; i < fast.px.size(); ++i)
                if (std::fabs(fast.px[i] - ref.px[i]) > 1e-5f) return false;
        }
    }
    Work stag = exBase;
    fxWind(stag, FX_WIND_STAGGER, true, 777u);
    if (stag.px == exBase.px) return false;

    // 4. Tiles: zero offset is identity; nonzero offset creates shifted tiles and gap fills
    const uint8_t fg[3] = {255, 0, 0}, bg[3] = {0, 0, 255};
    Work tZero = exBase;
    fxTiles(tZero, {0, 0, 32, 24}, 4, 0.0f, FX_TILE_BG, 5u, fg, bg);
    if (tZero.px != exBase.px) return false;
    Work tShift = exBase;
    fxTiles(tShift, {0, 0, 32, 24}, 4, 40.0f, FX_TILE_FG, 5u, fg, bg);
    if (tShift.px == exBase.px) return false;

    // 5. Trace Contour: draws 1-px black line on lower vs upper side of step edge, white elsewhere
    Work tc = makeWork(20, 10, 0, 0, 0, 1);
    for (int y = 0; y < 10; ++y)
        for (int x = 0; x < 20; ++x)
            tc.at(x, y)[0] = tc.at(x, y)[1] = tc.at(x, y)[2] = (x < 10 ? 0.2f : 0.8f);
    Work tcLo = tc, tcHi = tc;
    fxTraceContour(tcLo, 128.0f, false);
    fxTraceContour(tcHi, 128.0f, true);
    if (tcLo.at(9, 5)[0] != 0.0f || tcLo.at(10, 5)[0] != 1.0f || tcLo.at(2, 5)[0] != 1.0f) return false;
    if (tcHi.at(10, 5)[0] != 0.0f || tcHi.at(9, 5)[0] != 1.0f || tcHi.at(17, 5)[0] != 1.0f) return false;

    // 6. Oil Paint: round_i32 binade test (oil.rs) and flow smoothing + relief lighting
    const float belowHalf = 0.49999997f;
    if (fxOilRoundI32(belowHalf) != 0 || fxOilRoundI32(-belowHalf) != 0) return false;
    if (fxOilRoundI32(0.5f) != 1 || fxOilRoundI32(-0.5f) != -1 || fxOilRoundI32(std::numeric_limits<float>::quiet_NaN()) != 0) return false;
    Work oil = makeWork(32, 32, 0, 0, 0, 1);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            oil.at(x, y)[0] = (float)x / 31.0f, oil.at(x, y)[1] = (x < 16 ? 0.2f : 0.8f), oil.at(x, y)[2] = (float)y / 31.0f;
    FxOilPaintSpec osp;
    Work oilLit = oil, oilFlat = oil;
    osp.lighting = true; fxOilPaint(oilLit, osp);
    osp.lighting = false; fxOilPaint(oilFlat, osp);
    if (oilLit.px == oil.px || oilLit.px == oilFlat.px) return false;
    for (float v : oilLit.px) if (!std::isfinite(v) || v < -1e-4f || v > 1.0001f) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/video.rs tests)
static bool testVideoDeInterlaceAndNtscColors() {
    // 1. De-Interlace: all 4 (eliminateEven, interpolate) combos with bounds-relative parity
    Work src = makeWork(2, 5, 0, 0, 0, 1);
    const float vals[5] = {0.0f, 0.2f, 0.6f, 0.8f, 1.0f};
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 2; ++x) {
            float* p = src.at(x, y);
            p[0] = vals[y]; p[1] = 1.0f - vals[y]; p[2] = vals[y] * 0.5f; p[3] = 1.0f;
        }
    struct Case { bool even; bool interp; int nb[5][2]; };
    const Case cases[4] = {
        {false, false, {{1,1},{1,1},{1,1},{3,3},{3,3}}},
        {false, true,  {{1,1},{1,1},{1,3},{3,3},{3,3}}},
        {true,  false, {{0,0},{0,0},{2,2},{2,2},{4,4}}},
        {true,  true,  {{0,0},{0,2},{2,2},{2,4},{4,4}}},
    };
    for (const auto& cs : cases) {
        Work out = src;
        fxDeInterlace(out, {0, 0, 2, 5}, cs.even, cs.interp);
        for (int y = 0; y < 5; ++y) {
            const float* pa = src.at(0, cs.nb[y][0]);
            const float* pc = src.at(0, cs.nb[y][1]);
            const float* got = out.at(0, y);
            for (int c = 0; c < 4; ++c) {
                if (std::fabs(got[c] - 0.5f * (pa[c] + pc[c])) > 1e-5f) return false;
            }
        }
    }
    // Alpha-weighted interpolation & outside-bounds preservation
    Work aw = makeWork(1, 3, 0, 0, 0, 1);
    aw.at(0, 0)[0] = 1.0f; aw.at(0, 0)[3] = 0.25f;
    aw.at(0, 1)[1] = 1.0f; aw.at(0, 1)[3] = 1.0f;
    aw.at(0, 2)[2] = 1.0f; aw.at(0, 2)[3] = 0.75f;
    fxDeInterlace(aw, {0, 0, 1, 3}, true, true);
    if (std::fabs(aw.at(0, 1)[0] - 0.25f) > 1e-5f || std::fabs(aw.at(0, 1)[2] - 0.75f) > 1e-5f ||
        std::fabs(aw.at(0, 1)[3] - 0.5f) > 1e-5f) return false;

    Work sub = src;
    fxDeInterlace(sub, {0, 1, 2, 4}, false, true);
    for (int c = 0; c < 4; ++c) {
        if (sub.at(0, 0)[c] != src.at(0, 0)[c] || sub.at(0, 4)[c] != src.at(0, 4)[c]) return false;
    }

    // 2. NTSC Colors: safe colours untouched; saturated colours keep luma & alpha and meet -20..120 IRE
    Work safe = makeWork(1, 5, 0, 0, 0, 1);
    const float safeCols[5][4] = {{0,0,0,0}, {0.5f,0.5f,0.5f,0.25f}, {1,1,1,0.75f}, {0.2f,0.3f,0.4f,1}, {1,0,1,1}};
    for (int y = 0; y < 5; ++y) std::memcpy(safe.at(0, y), safeCols[y], 16);
    const Work safeBefore = safe;
    fxNtscColors(safe);
    if (safe.px != safeBefore.px) return false;

    const float lo = (-20.0f - 7.5f) / 92.5f, hi = (120.0f - 7.5f) / 92.5f;
    const float satCols[4][4] = {{1,0,0,0}, {0,0,1,0.25f}, {1,1,0,0.5f}, {0,1,1,0.75f}};
    Work sat = makeWork(1, 4, 0, 0, 0, 1);
    for (int y = 0; y < 4; ++y) std::memcpy(sat.at(0, y), satCols[y], 16);
    const Work satBefore = sat;
    fxNtscColors(sat);
    auto yiqC = [](const float* p, float& yOut, float& cOut) {
        yOut = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
        const float ii = 0.595716f * p[0] - 0.274453f * p[1] - 0.321263f * p[2];
        const float qq = 0.211456f * p[0] - 0.522591f * p[1] + 0.311135f * p[2];
        cOut = std::hypot(ii, qq);
    };
    for (int y = 0; y < 4; ++y) {
        float y0, c0, y1, c1;
        yiqC(&satBefore.px[y * 4], y0, c0);
        yiqC(sat.at(0, y), y1, c1);
        if (!(c1 < c0 && std::fabs(y1 - y0) < 5e-4f && y1 - c1 >= lo - 5e-4f && y1 + c1 <= hi + 5e-4f)) return false;
        if (sat.at(0, y)[3] != satBefore.px[y * 4 + 3]) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/other.rs & other2.rs tests)
static bool testOtherCustomHsbMinMaxOffset() {
    // 1. Custom 5x5: all 25 taps match shifted clamped sample and preserve alpha; scale=0 acts as 1
    Work base = makeWork(5, 5, 0, 0, 0, 1);
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 5; ++x)
            for (int c = 0; c < 4; ++c)
                base.at(x, y)[c] = (float)(x + 5 * y + 3 * c) / 40.0f;
    for (int tap = 0; tap < 25; ++tap) {
        float k[25] = {};
        k[tap] = 1.0f;
        Work out = base;
        fxCustom(out, k, 25, 1.0f, 0.0f);
        const int dx = (tap % 5) - 2, dy = (tap / 5) - 2;
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 5; ++x) {
                const float* exp = base.at(std::clamp(x + dx, 0, 4), std::clamp(y + dy, 0, 4));
                const float* got = out.at(x, y);
                for (int c = 0; c < 3; ++c) if (std::fabs(got[c] - exp[c]) > 1e-5f) return false;
                if (got[3] != base.at(x, y)[3]) return false;
            }
    }
    float k2[25] = {}; k2[12] = 2.0f;
    Work sc0 = base, sc1 = base;
    fxCustom(sc0, k2, 25, 0.0f, -51.0f);
    fxCustom(sc1, k2, 25, 1.0f, -51.0f);
    if (sc0.px != sc1.px) return false;
    if (std::fabs(sc0.at(2, 2)[0] - (2.0f * base.at(2, 2)[0] - 0.2f)) > 1e-5f) return false;

    // 2. HSB/HSL round trips (other2.rs hsb_hsl_round_trip)
    const float cols[5][3] = {{0.2f,0.7f,0.4f}, {1,0,0}, {0.5f,0.5f,0.5f}, {0.1f,0.2f,0.9f}, {0.9f,0.8f,0.05f}};
    for (const auto& c : cols) {
        float hsb[3], back1[3], hsl[3], back2[3];
        fxRgbToHsb(c, hsb); fxHsbToRgb(hsb, back1);
        fxRgbToHsl(c, hsl); fxHslToRgb(hsl, back2);
        for (int k = 0; k < 3; ++k)
            if (std::fabs(back1[k] - c[k]) > 1e-5f || std::fabs(back2[k] - c[k]) > 1e-5f) return false;
    }
    Work hsbW = makeWork(4, 1, 0.2f, 0.7f, 0.4f, 0.8f);
    const Work hsbOrig = hsbW;
    fxHsbHsl(hsbW, FX_HSB_RGB, FX_HSB_HSB);
    fxHsbHsl(hsbW, FX_HSB_HSB, FX_HSB_HSL);
    fxHsbHsl(hsbW, FX_HSB_HSL, FX_HSB_RGB);
    for (size_t i = 0; i < hsbW.px.size(); ++i)
        if (std::fabs(hsbW.px[i] - hsbOrig.px[i]) > 1e-4f) return false;

    // 3. Minimum/Maximum: van Herk square matches direct O(r^2) scan; Roundness disc differs at corners
    Work mmBase = makeNoisyWork(25, 21, 0x2545f491u, false, false);
    for (int r : {1, 3, 7}) {
        for (bool isMax : {false, true}) {
            Work fast = mmBase;
            fxMinMax(fast, (float)r, isMax, false);
            for (int y = 0; y < 21; ++y) {
                for (int x = 0; x < 25; ++x) {
                    for (int c = 0; c < 4; ++c) {
                        float m = isMax ? -1e9f : 1e9f;
                        for (int yy = y - r; yy <= y + r; ++yy)
                            for (int xx = x - r; xx <= x + r; ++xx) {
                                const float v = mmBase.at(std::clamp(xx, 0, 24), std::clamp(yy, 0, 20))[c];
                                m = isMax ? std::max(m, v) : std::min(m, v);
                            }
                        if (std::fabs(fast.at(x, y)[c] - m) > 1e-6f) return false;
                    }
                }
            }
        }
    }
    // Single white dot at (10,10): Squareness r=4 reaches (14,14), Roundness r=4 does not (4^2+4^2=32 > 16)
    Work dot = makeWork(21, 21, 0, 0, 0, 1);
    dot.at(10, 10)[0] = 1.0f;
    Work dotSq = dot, dotRd = dot;
    fxMinMax(dotSq, 4.0f, true, false);
    fxMinMax(dotRd, 4.0f, true, true);
    if (dotSq.at(14, 14)[0] < 0.99f || dotRd.at(14, 14)[0] > 0.01f || dotRd.at(14, 10)[0] < 0.99f) return false;

    // 4. Offset: wrap with INT_MIN/INT_MAX matches modular small offset; repeat & transparent policies
    Work off = makeWork(3, 1, 0, 0, 0, 1);
    off.at(0, 0)[0] = 0.1f; off.at(1, 0)[0] = 0.5f; off.at(2, 0)[0] = 0.9f;
    Work offMin = off;
    fxOffset(offMin, {0, 0, 3, 1}, std::numeric_limits<int>::min(), 0, FX_UNDEF_WRAP);
    // -2147483648 mod 3 = 1 -> x=0 samples (0 - (-2147483648)) mod 3 = 2147483648 mod 3 = 2 -> 0.9
    if (std::fabs(offMin.at(0, 0)[0] - 0.9f) > 1e-5f || std::fabs(offMin.at(1, 0)[0] - 0.1f) > 1e-5f ||
        std::fabs(offMin.at(2, 0)[0] - 0.5f) > 1e-5f) return false;
    Work offTrans = off;
    fxOffset(offTrans, {0, 0, 3, 1}, 1, 0, FX_UNDEF_TRANSPARENT);
    if (offTrans.at(0, 0)[3] != 0.0f || std::fabs(offTrans.at(1, 0)[0] - 0.1f) > 1e-5f) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/artistic_fx.rs & cutout/mod.rs tests)
static bool testFilterGalleryAll47CutoutAndHalftone() {
    if (fxGalleryFilterCount() != 47) return false;
    const uint8_t fg[3] = {0, 0, 0}, bg[3] = {255, 255, 255};

    // 1. Every one of the 47 filters changes pixels and produces finite [0,1] output
    Work pat = makeWork(56, 40, 0, 0, 0, 1);
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 56; ++x) {
            const float v = (float)((x * 7 + y * 3) % 23) / 22.0f;
            float* p = pat.at(x, y);
            if (((x / 9) + (y / 7)) % 2 == 0) { p[0] = v; p[1] = 0.3f; p[2] = 1.0f - v; p[3] = 1.0f; }
            else { p[0] = 0.9f; p[1] = v * 0.5f; p[2] = 0.2f; p[3] = 1.0f; }
        }
    }
    for (int idx = 0; idx < 47; ++idx) {
        const auto& meta = fxGalleryFilterMeta(idx);
        if (meta.nParams <= 0 || !meta.key || !meta.name) return false;
        Work out = pat;
        fxFilterGallery(out, {0, 0, 56, 40}, {fxGalleryDefaultEffect(idx, fg, bg)});
        if (out.px == pat.px) return false;
        for (float v : out.px) if (!std::isfinite(v) || v < -1e-4f || v > 1.0001f) return false;
    }

    // 2. Cutout: flat shapes on noisy split image and grey ramp bands (artistic_fx.rs cutout_makes_flat_shapes_with_clean_edges)
    Work noisy = makeWork(64, 32, 0, 0, 0, 1);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            const float v = (x < 32 ? 0.2f : 0.8f) + (fxHash01(x, y, 0u, 7u) - 0.5f) * 0.16f;
            noisy.at(x, y)[0] = noisy.at(x, y)[1] = noisy.at(x, y)[2] = v;
        }
    fxFilterGallery(noisy, {0, 0, 64, 32}, {fxGalleryDefaultEffect(1, fg, bg)});
    float minL = 1.0f, maxL = 0.0f;
    for (int y = 2; y < 30; ++y)
        for (int x = 2; x < 28; ++x) {
            minL = std::min(minL, noisy.at(x, y)[0]);
            maxL = std::max(maxL, noisy.at(x, y)[0]);
        }
    if (maxL - minL > 1e-3f) return false;

    // 3. Halftone Pattern: keeps flat tones across dot/circle/line and contrast makes screen crisper
    for (int ptype = 0; ptype < 3; ++ptype) {
        Work grey50 = makeWork(60, 60, 0.5f, 0.5f, 0.5f, 1.0f);
        FxGalleryEffect e = fxGalleryDefaultEffect(32, fg, bg); // Halftone Pattern
        e.v[0] = 4.0f; e.v[1] = 50.0f; e.v[2] = (float)ptype;
        fxFilterGallery(grey50, {0, 0, 60, 60}, {e});
        double inkSum = 0.0;
        int n = 0;
        for (int y = 6; y < 54; ++y)
            for (int x = 6; x < 54; ++x) { inkSum += 1.0 - grey50.at(x, y)[0]; ++n; }
        const double meanInk = inkSum / (double)n;
        if (std::fabs(meanInk - 0.5) > 0.06) return false;
    }

    // 4. Multi-effect stack via FilterRecord pack/unpack
    FilterRecord rec = filterDefaultRecord("filter.filterGallery", fg, bg);
    packGalleryStack(rec, {fxGalleryDefaultEffect(20, fg, bg), fxGalleryDefaultEffect(1, fg, bg), fxGalleryDefaultEffect(40, fg, bg)});
    auto unpacked = unpackGalleryStack(rec);
    if (unpacked.size() != 3 || unpacked[0].filter != 20 || unpacked[1].filter != 1 || unpacked[2].filter != 40) return false;
    Work stacked = pat;
    fxFilterGallery(stacked, {0, 0, 56, 40}, unpacked);
    if (stacked.px == pat.px) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/liquify.rs tests)
static bool testLiquifyFieldToolsFreezeAndBicubic() {
    // 1. Falloff properties: 1 at centre, 0 at rim, dense > feathered at t^2=0.25
    if (std::fabs(fxLiquifyFalloff(0.0, 0.0) - 1.0) > 1e-9 || std::fabs(fxLiquifyFalloff(1.0, 1.0)) > 1e-9) return false;
    if (!(fxLiquifyFalloff(0.25, 1.0) > fxLiquifyFalloff(0.25, 0.0))) return false;

    // 2. Forward Warp shifts stripe right; Bloat expands, Pucker contracts, Twirl rotates, Reconstruct restores
    Work img = makeWork(64, 64, 0, 0, 0, 1);
    for (int y = 0; y < 64; ++y)
        for (int x = 28; x <= 36; ++x)
            img.at(x, y)[0] = img.at(x, y)[1] = img.at(x, y)[2] = 1.0f;

    FxLiquifyField f({0, 0, 64, 64}, 2.0);
    if (!f.isIdentity()) return false;
    FxLiquifyStroke fw;
    fw.tool = FX_LIQ_FORWARD_WARP; fw.size = 36.0; fw.density = 50.0; fw.pressure = 100.0;
    fw.points = {{32.0, 32.0, 1.0}, {46.0, 32.0, 1.0}};
    f.applyStroke(fw);
    if (f.isIdentity() || f.maxDisplacement() < 4.0f) return false;

    Work warped = img;
    fxLiquifyApply(warped, f);
    // White stripe dragged right into previously black pixel x=42, y=32
    if (!(warped.at(42, 32)[0] > 0.3f)) return false;

    // 3. Freeze mask (brush + lasso) blocks warp completely
    FxLiquifyField frozen({0, 0, 64, 64}, 2.0);
    FxLiquifyStroke lasso;
    lasso.tool = FX_LIQ_LASSO_MASK; lasso.amount = 1.0;
    lasso.points = {{0,0,1},{64,0,1},{64,64,1},{0,64,1}};
    frozen.applyStroke(lasso);
    frozen.applyStroke(fw);
    if (!frozen.isIdentity()) return false;

    // 4. Reconstruct All restores displacement to zero; Twirl/Bloat/Pucker/PushLeft/Smooth all finite
    FxLiquifyStroke recAll; recAll.tool = FX_LIQ_RECONSTRUCT_ALL; recAll.amount = 100.0;
    f.applyStroke(recAll);
    if (f.maxDisplacement() > 1e-5f) return false;

    FxLiquifyField f2({0, 0, 64, 64}, 2.0);
    for (int tool : {FX_LIQ_TWIRL_CW, FX_LIQ_BLOAT, FX_LIQ_PUCKER, FX_LIQ_PUSH_LEFT, FX_LIQ_SMOOTH}) {
        FxLiquifyStroke st; st.tool = tool; st.size = 24.0;
        st.points = {{32.0, 32.0, 1.0}, {38.0, 34.0, 1.0}};
        f2.applyStroke(st);
    }
    Work w2 = img;
    fxLiquifyApply(w2, f2);
    for (float v : w2.px) if (!std::isfinite(v) || v < -1e-4f || v > 1.0001f) return false;

    // 5. Pack/unpack strokes in FilterRecord round-trip
    const uint8_t fg[3] = {0, 0, 0}, bg[3] = {255, 255, 255};
    FilterRecord rec = filterDefaultRecord("filter.liquify", fg, bg);
    packLiquifyStrokes(rec, {fw, recAll});
    auto un = unpackLiquifyStrokes(rec);
    if (un.size() != 2 || un[0].points.size() != 2 || un[1].tool != FX_LIQ_RECONSTRUCT_ALL) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/lens.rs, wideangle.rs, vanishing.rs tests)
static bool testLensCorrectionWideAngleAndVanishingPoint() {
    auto fail = [](const char* msg) -> bool { fprintf(stderr, "  Lens/Geo fail: %s\n", msg); return false; };
    // ---- 1. Lens Correction (lens.rs) ----
    // Generic profile: 18mm has stronger barrel distortion than 85mm; straighten angle exact
    const FxLensProfile p18 = fxLensGenericProfile(18.0);
    const FxLensProfile p85 = fxLensGenericProfile(85.0);
    if (!(p18.k1 < p85.k1) || !(p18.vignette[0] < 0.0)) return fail("profile");
    if (std::fabs(fxLensStraightenAngle(0, 0, 100, 10) - (-std::atan2(10.0, 100.0) * 180.0 / 3.14159265358979323846)) > 1e-4)
        return fail("straighten");

    // Neutral Lens Correction is an exact identity on opaque pixels
    Work img = makeNoisyWork(64, 48, 7001, false);
    for (int i = 0; i < 64 * 48; ++i) img.px[i * 4 + 3] = 1.0f;
    Work id = img;
    FxLensCorrection lc;
    fxLensCorrection(id, {0, 0, 64, 48}, lc);
    for (size_t i = 0; i < img.px.size(); ++i)
        if (std::fabs(id.px[i] - img.px[i]) > 1e-4f) return fail("lens identity");

    // Auto scale enlarges when rotating or correcting distortion, edge modes fill corners properly
    lc.distortion = 40.0;
    lc.angle = 12.0;
    const double autoSc = fxLensAutoScale(lc, {0, 0, 64, 48});
    if (!(autoSc > 105.0 && autoSc <= 150.0)) return fail("autoScale");

    // Chromatic aberration & vignette & solid edge color
    Work ca = img;
    lc.redCyan = 50.0; lc.blueYellow = -50.0; lc.vignetteAmount = -40.0;
    lc.edgeMode = FX_LENS_EDGE_COLOR; lc.edgeColor[0] = 0.2f; lc.edgeColor[1] = 0.6f; lc.edgeColor[2] = 0.9f; lc.edgeColor[3] = 1.0f;
    fxLensCorrection(ca, {0, 0, 64, 48}, lc);
    if (ca.px == img.px) return fail("lens ca unchanged");
    for (float v : ca.px) if (!std::isfinite(v)) return fail("lens ca nan");

    // ---- 2. Adaptive Wide Angle (wideangle.rs) ----
    FxWideAngle wa;
    wa.model = FX_WIDE_FISHEYE;
    wa.focalLength = 12.0;
    wa.cropFactor = 1.0;
    wa.scale = 100.0;
    const FxBox frame{0, 0, 200, 150};
    // Camera ray <-> pixel round-trip across frame
    FxWideCamera cam(wa, frame);
    for (int py : {20, 75, 130}) {
        for (int px : {30, 100, 170}) {
            const auto r = cam.ray((double)px, (double)py);
            double rx = 0, ry = 0;
            if (!cam.pixel(r, rx, ry)) return fail("cam pixel");
            if (std::hypot(rx - px, ry - py) > 1e-4) return fail("cam roundtrip");
        }
    }
    // Fisheye arc across top bows upward relative to straight chord (n=8 -> 9 points)
    const auto arc = cam.arc(20, 20, 180, 20, 8);
    if (arc.size() != 9 || !(arc[4][1] < 20.0)) return fail("arc bow");

    // PhotoCraft exact test: constraints_become_straight_and_level on 480x320 fisheye 8mm
    FxWideAngle waPc;
    waPc.model = FX_WIDE_FISHEYE; waPc.focalLength = 8.0;
    waPc.constraints.push_back({60.0, 70.0, 420.0, 70.0, FX_WIDE_HORIZ});
    waPc.constraints.push_back({80.0, 60.0, 80.0, 260.0, FX_WIDE_FREE});
    const FxBox pcFrame{0, 0, 480, 320};
    const FxWideMesh mesh = fxWideAngleSolve(waPc, pcFrame);
    if (!std::isfinite(mesh.residual) || !(mesh.residual < 2.0)) {
        fprintf(stderr, "  Lens/Geo fail: wideangle residual=%g\n", mesh.residual);
        return false;
    }
    const auto farPt = mesh.map(pcFrame, 300.0, 250.0);
    if (std::fabs(farPt[0] - 300.0) >= 80.0 || std::fabs(farPt[1] - 250.0) >= 40.0) {
        fprintf(stderr, "  Lens/Geo fail: wideangle farPt=(%.1f,%.1f)\n", farPt[0], farPt[1]);
        return false;
    }

    // Hostile NaN inputs do not crash or produce NaN
    FxWideAngle bad = wa;
    bad.focalLength = std::numeric_limits<double>::quiet_NaN();
    bad.constraints.push_back({std::numeric_limits<double>::quiet_NaN(), 10.0, 50.0, 10.0, FX_WIDE_FREE});
    const FxWideMesh badMesh = fxWideAngleSolve(bad, frame);
    if (!std::isfinite(badMesh.residual)) return fail("wideangle nan");

    // Apply warp to raster Work
    Work waImg = makeNoisyWork(80, 60, 7002, false);
    FxWideAngle waSmall;
    waSmall.model = FX_WIDE_FISHEYE; waSmall.focalLength = 12.0;
    waSmall.constraints.push_back({10.0, 12.0, 70.0, 12.0, FX_WIDE_HORIZ});
    fxWideAngleApply(waImg, {0, 0, 80, 60}, waSmall);
    for (float v : waImg.px) if (!std::isfinite(v)) return fail("wideangle apply nan");

    // ---- 3. Vanishing Point (vanishing.rs) ----
    // Valid 1-point perspective trapezoid passes check, and normalized() is CW with top-left first
    FxVpPlane pl{{{ {30.0, 25.0}, {98.0, 25.0}, {115.0, 105.0}, {13.0, 105.0} }}};
    if (pl.check(64.0, 64.0) != FX_VP_VALID) return fail("vp pl1");
    // Valid 2-point perspective quad (opposite vanishing points) recovers positive focal length
    FxVpPlane pl2{{{ {20.0, 45.0}, {95.0, 25.0}, {110.0, 95.0}, {35.0, 108.0} }}};
    double fEst = 0.0;
    if (pl2.check(64.0, 64.0) != FX_VP_VALID || !pl2.focal(64.0, 64.0, fEst) || !(fEst > 10.0)) return fail("vp pl2");
    const FxVpPlane norm = pl.normalized();
    if (norm.corners[0][0] + norm.corners[0][1] > norm.corners[2][0] + norm.corners[2][1]) return fail("vp norm");

    // Degenerate / self-intersecting quad is Invalid
    FxVpPlane bowtie{{{ {10.0, 10.0}, {100.0, 100.0}, {100.0, 10.0}, {10.0, 100.0} }}};
    if (bowtie.check(64.0, 64.0) != FX_VP_INVALID) return fail("vp bowtie");

    // Tear off perpendicular wall from plane 0
    FxVpScene sc = FxVpScene::create(norm, 64.0, 64.0, 120.0);
    const int p1 = sc.tearOff(0, 1, 90.0, 0.8);
    if (p1 != 1 || sc.planes.size() != 2) return fail("vp tearOff");

    // Perspective clone copies distinct bright patch across the plane
    Work vpImg = makeWork(128, 128, 0.1f, 0.1f, 0.1f, 1.0f);
    for (int y = 40; y < 60; ++y)
        for (int x = 30; x < 50; ++x)
            vpImg.at(x, y)[0] = 0.95f;
    const int dabs = fxVpCloneStroke(sc, vpImg, 40.0, 50.0, {{75.0, 65.0}}, 22.0, 0.8, 1.0f);
    if (dabs < 1 || !(vpImg.at(75, 65)[0] > 0.7f)) return fail("vp clone");
    return true;
}

// after PhotoCraft (crates/algo/src/camera_raw.rs & local_tone.rs tests)
static bool testCameraRawPipelineLocalToneDehazeAndCalibration() {
    auto fail = [](const char* msg) -> bool { fprintf(stderr, "  CameraRaw fail: %s\n", msg); return false; };
    auto makeGrad = [](int w, int h) {
        Work wk = makeWork(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float fx = (float)x / (float)w, fy = (float)y / (float)h;
                float* q = wk.at(x, y);
                q[0] = 0.2f + 0.6f * fx; q[1] = 0.3f + 0.4f * fy; q[2] = 0.5f - 0.3f * fx * fy; q[3] = 1.0f;
            }
        return wk;
    };
    auto meanCh = [](const Work& w, int c) {
        double s = 0.0;
        const size_t n = (size_t)w.w * w.h;
        for (size_t i = 0; i < n; ++i) s += w.px[i * 4 + c];
        return (float)(s / (double)n);
    };

    // 1. Default settings are an exact identity
    Work base = makeGrad(48, 36);
    Work id = base;
    fxCameraRawDevelop(id, FxCameraRaw{}, false);
    if (id.px != base.px) return fail("default identity");

    // 2. Basic panel moves in the right direction
    auto run = [&](FxCameraRaw p) { Work a = base; fxCameraRawDevelop(a, p, false); return a; };
    {
        FxCameraRaw p; p.temperature = 50.0f;
        Work w = run(p);
        if (!(meanCh(w, 0) > meanCh(base, 0) && meanCh(w, 2) < meanCh(base, 2))) return fail("temperature");
    }
    {
        FxCameraRaw p; p.exposure = 1.0f;
        Work w = run(p);
        if (!(meanCh(w, 1) > meanCh(base, 1) + 0.1f)) return fail("exposure");
    }
    {
        FxCameraRaw p; p.shadows = 100.0f;
        Work w = run(p);
        if (!(w.px[1] > base.px[1])) return fail("shadows");
    }
    {
        FxCameraRaw p; p.highlights = -100.0f;
        Work w = run(p);
        if (!(w.px[(48 * 36 - 1) * 4 + 0] < base.px[(48 * 36 - 1) * 4 + 0])) return fail("highlights");
    }
    {
        FxCameraRaw p; p.contrast = 100.0f;
        Work w = run(p);
        if (!(w.px[1] < base.px[1] && w.px[(48 * 36 - 1) * 4 + 0] > base.px[(48 * 36 - 1) * 4 + 0])) return fail("contrast");
    }
    {
        FxCameraRaw p; p.saturation = -100.0f;
        Work w = run(p);
        for (int i = 0; i < 48 * 36; ++i)
            if (std::fabs(w.px[i * 4] - w.px[i * 4 + 1]) > 1e-4f || std::fabs(w.px[i * 4 + 1] - w.px[i * 4 + 2]) > 1e-4f)
                return fail("desaturate");
    }
    {
        FxCameraRaw p; p.vibrance = 100.0f;
        Work w = run(p);
        auto spread = [](const float* q) { return std::max({q[0], q[1], q[2]}) - std::min({q[0], q[1], q[2]}); };
        const size_t mid = (size_t)(48 * 36 / 2) * 4;
        if (!(spread(&w.px[mid]) > spread(&base.px[mid]))) return fail("vibrance");
    }
    for (int k = 0; k < 5; ++k) {
        FxCameraRaw p;
        if (k == 0) p.clarity = 80.0f;
        else if (k == 1) p.texture = 80.0f;
        else if (k == 2) p.dehaze = 60.0f;
        else if (k == 3) p.dehaze = -60.0f;
        else { p.whites = 50.0f; p.blacks = -50.0f; }
        Work w = run(p);
        if (w.px == base.px) return fail("spatial unchanged");
        for (float v : w.px) if (!std::isfinite(v) || v < -1e-5f || v > 1.0001f) return fail("spatial bounds");
    }

    // 3. Local Laplacian Shadows/Highlights: flat unchanged + matches Photoshop 25.4 target on mid-grey
    {
        Work flat = makeWork(64, 48, 0.4f, 0.4f, 0.4f, 1.0f);
        FxCameraRaw p; p.shadows = 100.0f; p.highlights = -100.0f;
        fxCameraRawDevelop(flat, p, false);
        for (int i = 0; i < 64 * 48; ++i) if (std::fabs(flat.px[i * 4] - 0.4f) > 1e-4f) return fail("llf flat");
    }
    {
        const int n = 128;
        auto makeRef = [&](float c) {
            Work wk = makeWork(n, n, c, c, c, 1.0f);
            for (int y = 0; y < n; ++y)
                for (int x = n - 13; x < n; ++x) {
                    const float v = (y >= n - 13) ? 0.97f : (y < 13 ? 0.015f : c);
                    wk.at(x, y)[0] = wk.at(x, y)[1] = wk.at(x, y)[2] = v;
                }
            return wk;
        };
        Work ws = makeRef(0.5f), wh = makeRef(0.5f);
        FxCameraRaw ps, ph; ps.shadows = 100.0f; ph.highlights = -100.0f;
        fxCameraRawDevelop(ws, ps, false);
        fxCameraRawDevelop(wh, ph, false);
        const float gotS = ws.at(50, 88)[0] * 255.0f, gotH = wh.at(50, 88)[0] * 255.0f;
        if (std::fabs(gotS - 165.3f) > 6.0f || std::fabs(gotH - 89.6f) > 6.0f) return fail("llf target");
    }

    // 4. Dehaze #9273: no bright halo beside dark tower in hazy sky
    {
        const int W = 300, H = 200;
        Work haze = makeWork(W, H);
        const float t = 0.55f;
        const float air[3] = {0.9f, 0.9f, 0.9f};
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const bool tower = (x >= 125 && x < 175 && y >= 60);
                const float j[3] = {tower ? 0.06f : (0.35f + 0.1f * (float)y / (float)H), tower ? 0.06f : 0.5f, tower ? 0.07f : 0.8f};
                float* q = haze.at(x, y);
                for (int c = 0; c < 3; ++c) q[c] = j[c] * t + air[c] * (1.0f - t);
                q[3] = 1.0f;
            }
        FxCameraRaw p; p.dehaze = 100.0f;
        fxCameraRawDevelop(haze, p, false);
        auto skyLuma = [&](int x0, int x1) {
            double s = 0.0; int cnt = 0;
            for (int y = 75; y < 195; ++y)
                for (int x = x0; x < x1; ++x) {
                    const float* q = haze.at(x, y);
                    s += 0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2]; ++cnt;
                }
            return (float)(s / (double)cnt);
        };
        const float halo = (skyLuma(120, 125) - skyLuma(10, 40)) * 255.0f;
        if (!(halo < 3.5f)) return fail("dehaze halo");
    }

    // 5. Tone curve validation & monotone cubic LUT
    if (fxCameraRawValidateCurve({{128.0f, 128.0f}})) return fail("curve 1pt");
    if (fxCameraRawValidateCurve({{255.0f, 255.0f}, {0.0f, 0.0f}})) return fail("curve reverse");
    if (!fxCameraRawValidateCurve({{0.0f, 0.0f}, {255.0f, 255.0f}})) return fail("curve valid");
    const auto lut = fxCameraRawCurveLut({{0.0f, 0.0f}, {64.0f, 40.0f}, {192.0f, 220.0f}, {255.0f, 255.0f}}, 256);
    if (std::fabs(lut[64] - 40.0f / 255.0f) > 0.01f || std::fabs(lut[192] - 220.0f / 255.0f) > 0.01f) return fail("curve interp");
    for (size_t i = 1; i < lut.size(); ++i) if (lut[i] < lut[i - 1] - 1e-6f) return fail("curve monotone");

    // 6. HSL band weights sum to 1; Red sat -100 desaturates red, leaves blue untouched
    for (int hh = 0; hh < 360; hh += 7) {
        const auto bw = fxCameraRawBandWeights((float)hh);
        float s = 0.0f; for (float v : bw) s += v;
        if (std::fabs(s - 1.0f) > 1e-4f) return fail("hsl sum");
    }
    {
        Work red = makeWork(8, 8, 0.8f, 0.2f, 0.2f, 1.0f), blue = makeWork(8, 8, 0.2f, 0.2f, 0.8f, 1.0f);
        FxCameraRaw p; p.hslSat[0] = -100.0f;
        fxCameraRawDevelop(red, p, false); fxCameraRawDevelop(blue, p, false);
        if (!(red.px[0] - red.px[1] < 0.1f) || std::fabs(blue.px[2] - 0.8f) > 1e-4f) return fail("hsl red/blue");
    }

    // 7. Grading, Detail (NR/Sharpen/Hostile), Grain determinism, Vignette
    {
        Work g = makeWork(2, 1);
        g.at(0, 0)[0] = g.at(0, 0)[1] = g.at(0, 0)[2] = 0.1f; g.at(0, 0)[3] = 1.0f;
        g.at(1, 0)[0] = g.at(1, 0)[1] = g.at(1, 0)[2] = 0.95f; g.at(1, 0)[3] = 1.0f;
        FxCameraRaw p; p.gradeShadows = {220.0f, 80.0f, 0.0f};
        fxCameraRawDevelop(g, p, false);
        if (!(g.at(0, 0)[2] > g.at(0, 0)[0] + 0.05f && std::fabs(g.at(1, 0)[2] - g.at(1, 0)[0]) < 0.02f)) return fail("grading");
    }
    {
        Work noisy = makeNoisyWork(40, 32, 8811, false);
        for (int i = 0; i < 40 * 32; ++i) {
            const float v = 0.4f + noisy.px[i * 4] * 0.2f;
            noisy.px[i * 4 + 0] = noisy.px[i * 4 + 1] = noisy.px[i * 4 + 2] = v; noisy.px[i * 4 + 3] = 1.0f;
        }
        auto var = [&](const Work& wk) {
            const float m = meanCh(wk, 1); double s = 0.0;
            for (int i = 0; i < wk.w * wk.h; ++i) { const float d = wk.px[i * 4 + 1] - m; s += d * d; }
            return (float)(s / (double)(wk.w * wk.h));
        };
        Work nr = noisy, sh = noisy, wild = noisy;
        FxCameraRaw pNr, pSh, pWild;
        pNr.noiseLuminance = 80.0f; pSh.sharpenAmount = 100.0f;
        pWild.noiseLuminance = 1e30f; pWild.noiseColor = 1e30f;
        fxCameraRawDevelop(nr, pNr, false);
        fxCameraRawDevelop(sh, pSh, false);
        fxCameraRawDevelop(wild, pWild, false);
        if (!(var(nr) < var(noisy) * 0.5f) || !(var(sh) > var(noisy))) return fail("detail nr/sharpen");
        for (float v : wild.px) if (!std::isfinite(v)) return fail("detail hostile");
    }
    {
        Work g1 = base, g2 = base;
        FxCameraRaw gp; gp.grainAmount = 50.0f; gp.seed = 4;
        fxCameraRawDevelop(g1, gp, false); fxCameraRawDevelop(g2, gp, false);
        if (g1.px != g2.px || g1.px == base.px) return fail("grain");

        Work vf = makeWork(48, 32, 0.5f, 0.5f, 0.5f, 1.0f);
        FxCameraRaw vp; vp.vignetteAmount = -80.0f;
        fxCameraRawDevelop(vf, vp, false);
        if (!(vf.at(0, 0)[0] < 0.35f && std::fabs(vf.at(24, 16)[0] - 0.5f) < 0.01f)) return fail("vignette");
    }

    // 8. Calibration, Auto Tone, Float overrange, FilterRecord pack/unpack
    {
        const auto w0 = fxCameraRawCalibrationWeights(0.0f);
        const auto w60 = fxCameraRawCalibrationWeights(60.0f);
        if (std::fabs(w0[0] - 1.0f) > 1e-5f || std::fabs(w60[0] - 0.5f) > 1e-5f || std::fabs(w60[1] - 0.5f) > 1e-5f)
            return fail("cal weights");
        Work px = makeWork(2, 1);
        px.at(0, 0)[0] = px.at(0, 0)[1] = px.at(0, 0)[2] = 0.1f; px.at(0, 0)[3] = 1.0f;
        px.at(1, 0)[0] = px.at(1, 0)[1] = px.at(1, 0)[2] = 0.95f; px.at(1, 0)[3] = 1.0f;
        FxCameraRaw cp; cp.shadowTint = 100.0f;
        fxCameraRawDevelop(px, cp, false);
        if (!(px.at(0, 0)[0] > px.at(0, 0)[1] && std::fabs(px.at(1, 0)[0] - px.at(1, 0)[1]) < 0.01f)) return fail("shadow tint");

        Work dark = makeWork(64, 64, 0.1f, 0.1f, 0.1f, 1.0f);
        Work bright = makeWork(64, 64, 0.9f, 0.9f, 0.9f, 1.0f);
        FxCameraRaw pd, pb;
        fxCameraRawAutoTone(dark, pd); fxCameraRawAutoTone(bright, pb);
        if (!(pd.exposure > 0.5f && pd.shadows > 0.0f && pb.exposure < -0.5f && pb.highlights < 0.0f)) return fail("auto tone");

        Work hdr = makeWork(4, 4, 2.0f, 1.5f, 0.5f, 1.0f);
        FxCameraRaw hp; hp.exposure = 0.5f;
        fxCameraRawDevelop(hdr, hp, true);
        if (!(hdr.px[0] > 2.0f)) return fail("float overrange");

        const uint8_t fg[3] = {0,0,0}, bg[3] = {255,255,255};
        FilterRecord rec = filterDefaultRecord("filter.cameraRaw", fg, bg);
        FxCameraRaw full;
        full.exposure = 0.75f; full.dehaze = 30.0f; full.hslHue[3] = -40.0f;
        full.gradeShadows = {210.0f, 45.0f, -10.0f}; full.calibrationHue[0] = 25.0f;
        full.pointCurve = {{0.0f, 10.0f}, {128.0f, 150.0f}, {255.0f, 250.0f}};
        packCameraRaw(rec, full);
        const FxCameraRaw back = unpackCameraRaw(rec);
        if (std::fabs(back.exposure - 0.75f) > 1e-5f || std::fabs(back.hslHue[3] + 40.0f) > 1e-5f ||
            back.pointCurve.size() != 3 || std::fabs(back.calibrationHue[0] - 25.0f) > 1e-5f)
            return fail("pack/unpack");
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/smart_cmds/tests.rs)
static bool testSmartFiltersStackMaskBlendAndChimeraRoundTrip() {
    auto fail = [](const char* msg) -> bool { fprintf(stderr, "  SmartFilters fail: %s\n", msg); return false; };
    Doc d = newDoc(48, 32, false);
    Layer& l = d.layers[0];
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 48; ++x) {
            uint8_t* p = l.img.at(x, y);
            p[0] = (uint8_t)(40 + x * 4);
            p[1] = (uint8_t)(60 + y * 5);
            p[2] = (uint8_t)(x < 24 ? 180 : 60);
            p[3] = 255;
        }
    const std::vector<uint8_t> origPx = l.img.px;

    // 1. Convert for Smart Filters preserves source pixels
    if (!convertLayerForSmartFilters(d, 0) || !l.isSmart || l.smartSrc.px != origPx) return fail("convert");
    if (convertLayerForSmartFilters(d, 0)) return fail("double convert should refuse");

    // 2. Stack Gaussian Blur + RAW Develop (Camera Raw) non-destructively
    const uint8_t fg[3] = {0, 0, 0}, bg[3] = {255, 255, 255};
    FilterRecord blurRec = filterDefaultRecord("filter.blur.gaussianBlur", fg, bg);
    blurRec.pf[0] = 3.0f;
    addSmartFilter(d, 0, blurRec);
    if (l.smartFilters.size() != 1 || l.img.px == origPx || l.smartSrc.px != origPx) return fail("add blur");
    const std::vector<uint8_t> afterBlur = l.img.px;

    FilterRecord crRec = filterDefaultRecord("filter.cameraRaw", fg, bg);
    FxCameraRaw cr; cr.exposure = 0.8f; cr.temperature = 40.0f; cr.pointCurve = {{0.0f, 10.0f}, {255.0f, 250.0f}};
    packCameraRaw(crRec, cr);
    addSmartFilter(d, 0, crRec, BM_Normal, 0.75f);
    if (l.smartFilters.size() != 2 || l.img.px == afterBlur || l.smartSrc.px != origPx) return fail("add cr");
    const std::vector<uint8_t> fullStack = l.img.px;

    // 3. Master disable restores exact original source pixels; re-enable restores stack
    l.smartFiltersEnabled = false;
    rebuildSmartLayer(d, l);
    if (l.img.px != origPx) return fail("disable master");
    l.smartFiltersEnabled = true;
    rebuildSmartLayer(d, l);
    if (l.img.px != fullStack) return fail("reenable master");

    // 4. Individual filter visibility toggle
    l.smartFilters[1].visible = false;
    rebuildSmartLayer(d, l);
    if (l.img.px != afterBlur) return fail("toggle individual");
    l.smartFilters[1].visible = true;

    // 5. Filter blending options (Multiply @ 50%)
    l.smartFilters[1].blend = BM_Multiply;
    l.smartFilters[1].opacity = 0.5f;
    rebuildSmartLayer(d, l);
    if (l.img.px == fullStack || l.img.px == afterBlur) return fail("blend options");

    // 6. Smart Filter Mask: left half filtered (255), right half unfiltered (0)
    addSmartFilterMask(d, 0, false);
    for (int y = 0; y < 32; ++y)
        for (int x = 24; x < 48; ++x)
            l.filterMask[(size_t)y * 48 + x] = 0;
    rebuildSmartLayer(d, l);
    // Right side pixel (40, 16) matches original source bit-for-bit; left side (8, 16) is filtered
    for (int c = 0; c < 4; ++c)
        if (l.img.at(40, 16)[c] != origPx[((size_t)16 * 48 + 40) * 4 + c]) return fail("filter mask right");
    if (l.img.at(8, 16)[0] == origPx[((size_t)16 * 48 + 8) * 4 + 0]) return fail("filter mask left");

    // 7. .chimera project save & reload round-trip (SMF1 chunk after VMS1)
    const std::string tmpPath = (std::filesystem::temp_directory_path() / "chimera_smartfilter_selftest.chimera").string();
    std::string err;
    if (!saveProject(d, tmpPath, err)) return fail("saveProject");
    Doc loaded;
    const bool okLoad = openDoc(tmpPath, loaded, err);
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);
    if (!okLoad || loaded.layers.size() != 1) return fail("openDoc");
    const Layer& ll = loaded.layers[0];
    if (!ll.isSmart || ll.smartSrc.px != origPx || ll.smartFilters.size() != 2 || !ll.hasFilterMask) return fail("loaded meta");
    if (ll.smartFilters[1].blend != BM_Multiply || std::fabs(ll.smartFilters[1].opacity - 0.5f) > 1e-4f) return fail("loaded blend");
    const FxCameraRaw loadedCr = unpackCameraRaw(ll.smartFilters[1].rec);
    if (std::fabs(loadedCr.exposure - 0.8f) > 1e-4f || loadedCr.pointCurve.size() != 2) return fail("loaded cr extra");
    Layer rebuilt = ll;
    rebuildSmartLayer(loaded, rebuilt);
    if (rebuilt.img.px != l.img.px) return fail("rebuilt mismatch");

    // 8. Rasterize keeps rendered appearance and drops smart stack
    const std::vector<uint8_t> beforeRast = l.img.px;
    if (!rasterizeSmartLayer(l) || l.isSmart || !l.smartFilters.empty() || l.img.px != beforeRast) return fail("rasterize");
    return true;
}

} // namespace

int runFilterSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"Blur: small Gaussian radii blur smoothly and match variance (blur/tests.rs)", testSmallGaussianRadiiBlurSmoothly},
        {"Blur: Blur (0.6px) and Blur More ([1,2,1;2,2,2;1,2,1]/14) impulse response", testBlurAndBlurMoreImpulse},
        {"Blur: Surface Blur 8-bit histogram & Fenwick ranked sums match direct oracle", testSurfaceBlurFastPathsMatchDirect},
        {"Blur: Shape Blur span counts and 9-shape prefix convolution oracle", testShapeBlurSpanCountsAndOracle},
        {"Blur: Smart Blur Normal/EdgeOnly/OverlayEdge modes and edge preservation", testSmartBlurModesAndEdgePreservation},
        {"Blur: Lens Blur iris bokeh, specular boost, depth map/invert and noise", testLensBlurBokehHighlightsDepthAndNoise},
        {"Filters: FilterRecord defaults, dialog metadata and Last Filter dispatch", testFilterRecordDispatchAndLastFilter},
        {"Blur Gallery: Field Blur, Iris Blur (multi-pin) and Tilt-Shift (NaN-safe)", testBlurGalleryFieldIrisTiltShift},
        {"Blur Gallery: Spin Blur feathered ellipse and Path Blur tangent + taper", testBlurGallerySpinAndPath},
        {"Distort: Displace map shift/neutral, Shear Catmull-Rom curve and ZigZag styles", testDistortDisplaceShearZigZag},
        {"Noise: Despeckle, Dust & Scratches thresholded median and Reduce Noise guided filter", testNoiseDespeckleDustReduceNoise},
        {"Pixelate: Color Halftone, Facet (Kuwahara), Fragment (+/-4px) and Mezzotint (10 types)", testPixelateHalftoneFacetFragmentMezzotint},
        {"Render: Fibers streaks, Lens Flare (4 lenses + finite guard) and Lighting Effects bump", testRenderFibersLensFlareLighting},
        {"Render: Flame (6 types), Tree (34 species + clip) and Picture Frame (16 styles)", testRenderFlameTreePictureFrame},
        {"Sharpen: Sharpen/More/Edges, exact Unsharp Mask threshold & Smart Sharpen NR", testSharpenPresetsExactAndSmart},
        {"Stylize: Diffuse, Extrude (swept==direct), Wind (scatter==direct), Tiles, Trace, Oil Paint", testStylizeDiffuseExtrudeTilesTraceWindOil},
        {"Video: De-Interlace (bounds-relative parity, alpha weight) and NTSC Colors (-20..120 IRE)", testVideoDeInterlaceAndNtscColors},
        {"Other: Custom 5x5 (25 taps), HSB/HSL round-trip, Min/Max van Herk & disc, Offset INT_MIN", testOtherCustomHsbMinMaxOffset},
        {"Filter Gallery: all 47 effects, Cutout polygon tracing, Halftone & multi-effect stack", testFilterGalleryAll47CutoutAndHalftone},
        {"Liquify: falloff, ForwardWarp/Twirl/Bloat/Pucker/PushLeft, Freeze Lasso & bicubic", testLiquifyFieldToolsFreezeAndBicubic},
        {"Lens/Geo: Lens Correction (auto-scale/CA/vignette), Wide Angle (Cholesky/Woodbury), Vanishing Point", testLensCorrectionWideAngleAndVanishingPoint},
        {"RAW Develop: Camera Raw 9-stage pipeline, Local Laplacian, Whites/Blacks, Dehaze #9273 & Calibration", testCameraRawPipelineLocalToneDehazeAndCalibration},
        {"Smart Filters: Convert, stack, blend/opacity, filter mask, .chimera SMF1 round-trip & Rasterize", testSmartFiltersStackMaskBlendAndChimeraRoundTrip},
    };
    int failed = 0;
    for (const Test& t : tests) {
        ++totalOut;
        const bool ok = t.run();
        fprintf(stderr, "selftest: %s: %s\n", ok ? "PASS" : "FAIL", t.name);
        if (!ok) ++failed;
    }
    return failed;
}
