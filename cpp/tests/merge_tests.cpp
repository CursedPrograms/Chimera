// Merge-family self-tests ported from PhotoCraft (crates/algo/src/photo_util.rs, features.rs,
// direct.rs, panorama.rs, ...; crates/engine/src/cmd/align_cmds/tests.rs, ...).
#include "merge.h"
#include "doc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace Merge;

namespace {

constexpr double kPi = 3.14159265358979323846;

// Deterministic textured test image: blobs of varying brightness.
// after PhotoCraft (crates/algo/src/features.rs tests::texture)
std::vector<float> featureTexture(size_t w, size_t h) {
    Rng rng(42);
    std::vector<float> img(w * h, 0.3f);
    for (int i = 0; i < 140; ++i) {
        const double cx = rng.unit() * double(w);
        const double cy = rng.unit() * double(h);
        const double r = 3.0 + rng.unit() * 9.0;
        const float v = float(rng.unit());
        const bool sq = rng.unit() > 0.5;
        for (size_t y = 0; y < h; ++y) {
            for (size_t x = 0; x < w; ++x) {
                const double dx = double(x) - cx, dy = double(y) - cy;
                const bool inside = sq ? (std::fabs(dx) < r && std::fabs(dy) < r * 0.6) : (std::hypot(dx, dy) < r);
                if (inside) img[y * w + x] = v;
            }
        }
    }
    return img;
}

// Bilinear warp for feature tests (after PhotoCraft features.rs tests::warp).
std::vector<float> warpLuma(size_t w, size_t h, const std::vector<float>& img, const Homography& inv) {
    std::vector<float> out(w * h, 0.3f);
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const auto [sx, sy] = inv.apply(double(x), double(y));
            if (sx < 0.0 || sy < 0.0 || sx >= double(w - 1) || sy >= double(h - 1)) continue;
            const size_t x0 = size_t(std::floor(sx)), y0 = size_t(std::floor(sy));
            const float tx = float(sx - double(x0)), ty = float(sy - double(y0));
            auto p = [&](size_t xx, size_t yy) { return img[yy * w + xx]; };
            const float top = p(x0, y0) + (p(x0 + 1, y0) - p(x0, y0)) * tx;
            const float bot = p(x0, y0 + 1) + (p(x0 + 1, y0 + 1) - p(x0, y0 + 1)) * tx;
            out[y * w + x] = top + (bot - top) * ty;
        }
    }
    return out;
}

// Smooth sinusoidal texture for direct tests (after PhotoCraft direct.rs tests::texture).
std::vector<float> smoothSinTexture(size_t w, size_t h, uint32_t seed) {
    const float s = float(seed);
    std::vector<float> out(w * h);
    for (size_t i = 0; i < w * h; ++i) {
        const float x = float(i % w), y = float(i / w);
        const float v = std::sin(x * 0.21f + s) * std::cos(y * 0.17f - s) +
                        std::sin(x * 0.071f + y * 0.093f + s * 0.5f) * 0.7f +
                        std::cos((x * 0.33f - y * 0.29f) * 1.3f + s) * 0.4f;
        out[i] = 0.5f + 0.2f * v;
    }
    return out;
}

// Smooth scene with blobs over a gradient (after PhotoCraft panorama.rs tests::scene).
std::vector<float> panoScene(size_t w, size_t h, uint64_t seed) {
    Rng rng(seed);
    std::vector<float> img(w * h);
    for (size_t i = 0; i < w * h; ++i) img[i] = 0.25f + 0.2f * (float(i % w) / float(w));
    const size_t nBlobs = (std::max)(w * h / 900, size_t(40));
    for (size_t k = 0; k < nBlobs; ++k) {
        const double cx = double(rng.next() % uint64_t(w));
        const double cy = double(rng.next() % uint64_t(h));
        const double r = 3.0 + double(rng.next() % 9);
        const float v = float(rng.next() % 1000) / 1000.0f;
        const bool sq = (rng.next() % 2) == 0;
        const size_t x0 = size_t((std::max)(cx - r, 0.0));
        const size_t x1 = (std::min)(size_t(cx + r) + 1, w);
        const size_t y0 = size_t((std::max)(cy - r, 0.0));
        const size_t y1 = (std::min)(size_t(cy + r) + 1, h);
        for (size_t y = y0; y < y1; ++y) {
            for (size_t x = x0; x < x1; ++x) {
                const double dx = double(x) - cx, dy = double(y) - cy;
                const bool inside = sq ? (std::fabs(dx) < r && std::fabs(dy) < r * 0.6) : (std::hypot(dx, dy) < r);
                if (inside) img[y * w + x] = v;
            }
        }
    }
    return img;
}

template <class Fn>
std::vector<float> panoView(const std::vector<float>& sc, size_t sw, size_t sh, size_t tw, size_t th, Fn map) {
    std::vector<float> out(tw * th, 0.0f);
    for (size_t y = 0; y < th; ++y) {
        for (size_t x = 0; x < tw; ++x) {
            const auto [sx, sy] = map(double(x), double(y));
            if (sx >= 0.0 && sy >= 0.0 && sx <= double(sw - 1) && sy <= double(sh - 1)) {
                out[y * tw + x] = bilinear(sc.data(), sw, sh, 1, 0, float(sx), float(sy));
            }
        }
    }
    return out;
}

void fillLayerRect(Layer& l, int rx0, int ry0, int rx1, int ry1, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const int x0 = (std::max)(rx0 - l.x, 0);
    const int y0 = (std::max)(ry0 - l.y, 0);
    const int x1 = (std::min)(rx1 - l.x, l.img.w);
    const int y1 = (std::min)(ry1 - l.y, l.img.h);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            uint8_t* p = l.img.at(x, y);
            p[0] = r; p[1] = g; p[2] = b; p[3] = a;
        }
    }
}

// Deterministic textured layer painted at offset (dx, dy).
// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs paint_texture)
void paintTextureLayer(Layer& l, int dx, int dy) {
    uint64_t seed = 99;
    auto rnd = [&]() -> double {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        return double(seed >> 33) / double(1ULL << 31);
    };
    fillLayerRect(l, dx, dy, dx + 240, dy + 180, to8(0.4f), to8(0.4f), to8(0.4f), 255);
    for (int i = 0; i < 120; ++i) {
        const int x = int(rnd() * 220.0);
        const int y = int(rnd() * 160.0);
        const int sw = 4 + int(rnd() * 14.0);
        const int sh = 4 + int(rnd() * 10.0);
        const float v = float(rnd());
        fillLayerRect(l, dx + x, dy + y, dx + x + sw, dy + y + sh, to8(v), to8(1.0f - v), to8(v * 0.5f), 255);
    }
}

int addTextureLayer(Doc& d, const char* name, int dx, int dy) {
    Layer l = emptyLayer(d, name);
    paintTextureLayer(l, dx, dy);
    d.layers.push_back(std::move(l));
    return int(d.layers.size()) - 1;
}

// Smooth blobs on a gradient (after PhotoCraft align_cmds/tests.rs smooth_layer).
int addSmoothLayer(Doc& d, const char* name, int dx, int dy) {
    Layer l = emptyLayer(d, name);
    for (int y = 0; y < 150 && y < d.h; ++y) {
        for (int x = 0; x < 200 && x < d.w; ++x) {
            const float u = float(x - dx), v = float(y - dy);
            const float b1 = std::exp(-((u - 90.0f) * (u - 90.0f) + (v - 70.0f) * (v - 70.0f)) / (2.0f * 25.0f * 25.0f));
            const float b2 = std::exp(-((u - 150.0f) * (u - 150.0f) + (v - 40.0f) * (v - 40.0f)) / (2.0f * 15.0f * 15.0f));
            const float g = 0.2f + 0.5f * b1 + 0.25f * b2 + 0.001f * u;
            uint8_t* p = l.img.at(x, y);
            p[0] = to8(g); p[1] = to8(g * 0.8f); p[2] = to8(g * 0.6f); p[3] = 255;
        }
    }
    d.layers.push_back(std::move(l));
    return int(d.layers.size()) - 1;
}

uint8_t maskValueAtDoc(const Layer& l, int dx, int dy) {
    if (!l.hasMask) return 255;
    const int lx = dx - l.x, ly = dy - l.y;
    if (lx < 0 || ly < 0 || lx >= l.img.w || ly >= l.img.h) return 0;
    return l.mask[size_t(ly) * size_t(l.img.w) + size_t(lx)];
}

float redAtDoc(const Layer& l, int dx, int dy) {
    const int lx = dx - l.x, ly = dy - l.y;
    if (lx < 0 || ly < 0 || lx >= l.img.w || ly >= l.img.h) return 0.0f;
    return l.img.at(lx, ly)[0] / 255.0f;
}

// ---------- Tests ----------

// after PhotoCraft (crates/algo/src/photo_util.rs splitmix64_output_is_unchanged & dense_solver)
bool testPhotoUtilSplitmixAndSolver() {
    uint64_t zero = 0;
    if (splitmix64(zero) != 0xE220A8397B1DCDAFULL) return false;
    if (splitmix64(zero) != 0x6E789E6AA1B965F4ULL) return false;
    if (splitmix64(zero) != 0x06C45D188009454FULL) return false;

    Normal ne(2);
    for (int x = 0; x < 10; ++x) {
        ne.add({{0, double(x)}, {1, 1.0}}, 2.0 * double(x) + 1.0, 1.0);
    }
    auto a = ne.solve();
    if (!a || std::fabs((*a)[0] - 2.0) >= 1e-9 || std::fabs((*a)[1] - 1.0) >= 1e-9) return false;
    if (solveDense(2, {1.0, 2.0, 2.0, 4.0}, {1.0, 2.0}).has_value()) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/features.rs harris_finds_square_corners)
bool testHarrisFindsSquareCorners() {
    const size_t w = 80, h = 80;
    std::vector<float> img(w * h, 0.0f);
    for (size_t y = 30; y < 50; ++y) {
        for (size_t x = 30; x < 50; ++x) img[y * w + x] = 1.0f;
    }
    const auto c = harris(w, h, img.data(), 10, 5.0f, nullptr);
    if (c.size() < 4) return false;
    const std::pair<float, float> want[2] = {{30.0f, 30.0f}, {49.0f, 49.0f}};
    for (const auto& [wx, wy] : want) {
        bool hit = false;
        for (const auto& k : c) {
            if (std::fabs(k.x - wx) <= 2.0f && std::fabs(k.y - wy) <= 2.0f) { hit = true; break; }
        }
        if (!hit) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/features.rs fits_are_exact_on_clean_data)
bool testFeatureFitsExact() {
    const std::vector<std::array<double, 2>> src = {{0, 0}, {10, 0}, {10, 10}, {0, 10}, {5, 3}};
    const Homography truth{{1.1, 0.05, 3.0, -0.02, 0.95, -2.0, 0.001, 0.0005, 1.0}};
    std::vector<std::array<double, 2>> dst;
    for (const auto& p : src) {
        const auto [x, y] = truth.apply(p[0], p[1]);
        dst.push_back({x, y});
    }
    auto h = fitModel(FeatureModel::Homography, src, dst);
    if (!h) return false;
    for (const auto& p : src) {
        const auto a = h->apply(p[0], p[1]);
        const auto b = truth.apply(p[0], p[1]);
        if (std::fabs(a.first - b.first) >= 1e-6 || std::fabs(a.second - b.second) >= 1e-6) return false;
    }
    const Homography sim{{0.9, -0.2, 4.0, 0.2, 0.9, 1.0, 0.0, 0.0, 1.0}};
    dst.clear();
    for (const auto& p : src) {
        const auto [x, y] = sim.apply(p[0], p[1]);
        dst.push_back({x, y});
    }
    auto hs = fitModel(FeatureModel::Similarity, src, dst);
    if (!hs) return false;
    for (int i = 0; i < 9; ++i) {
        if (std::fabs(hs->m[i] - sim.m[i]) >= 1e-9) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/features.rs ransac_rejects_outliers)
bool testRansacRejectsOutliers() {
    std::vector<std::array<double, 2>> src, dst;
    for (int i = 0; i < 40; ++i) {
        const std::array<double, 2> p = {double((i * 7) % 50), double((i * 13) % 50)};
        src.push_back(p);
        if (i % 4 == 0) dst.push_back({p[0] * 3.0 + 40.0, -p[1]});
        else            dst.push_back({p[0] + 12.0, p[1] - 5.0});
    }
    auto res = ransac(FeatureModel::Translation, src, dst, 100, 1.0, 1);
    if (!res || res->second.size() != 30) return false;
    return std::fabs(res->first.m[2] - 12.0) < 1e-9 && std::fabs(res->first.m[5] + 5.0) < 1e-9;
}

// after PhotoCraft (crates/algo/src/features.rs registers_translation_and_similarity)
bool testFeaturesRegistersTranslationAndSimilarity() {
    const size_t w = 192, h = 160;
    const auto ref = featureTexture(w, h);
    const Homography shift{{1.0, 0.0, 9.0, 0.0, 1.0, -6.0, 0.0, 0.0, 1.0}};
    const auto mov = warpLuma(w, h, ref, *shift.inverse());
    auto res = registerPair(w, h, ref.data(), mov.data(), nullptr, nullptr, FeatureModel::Translation);
    if (!res || res->second < 6) return false;
    if (std::fabs(res->first.m[2] + 9.0) >= 1.0 || std::fabs(res->first.m[5] - 6.0) >= 1.0) return false;

    const double rad = 4.0 * kPi / 180.0;
    const double c = std::cos(rad) * 1.03, s = std::sin(rad) * 1.03;
    const double cx = double(w) * 0.5, cy = double(h) * 0.5;
    const Homography sim{{c, -s, cx - c * cx + s * cy, s, c, cy - s * cx - c * cy, 0.0, 0.0, 1.0}};
    const auto movSim = warpLuma(w, h, ref, *sim.inverse());
    auto resSim = registerPair(w, h, ref.data(), movSim.data(), nullptr, nullptr, FeatureModel::Similarity);
    if (!resSim) return false;
    const std::array<double, 2> pts[3] = {{40.0, 40.0}, {150.0, 120.0}, {96.0, 80.0}};
    for (const auto& p : pts) {
        const auto [x, y] = sim.apply(p[0], p[1]);
        const auto [bx, by] = resSim->first.apply(x, y);
        if (std::fabs(bx - p[0]) >= 1.5 || std::fabs(by - p[1]) >= 1.5) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/features.rs descriptors_are_deterministic)
bool testDescriptorsDeterministicAndHamming() {
    const size_t w = 96, h = 96;
    const auto img = featureTexture(w, h);
    const auto c = harris(w, h, img.data(), 50, 6.0f, nullptr);
    const auto d1 = describe(w, h, img.data(), c, false);
    const auto d2 = describe(w, h, img.data(), c, false);
    if (d1 != d2) return false;
    const Descriptor a = {0, 0, 0, 0};
    const Descriptor b = {1, 3, 0, (std::numeric_limits<uint64_t>::max)()};
    return hamming(a, b) == 67;
}

// after PhotoCraft (crates/algo/src/direct.rs pose_matrix_is_the_identity_at_the_identity_and_shifts_in_pixels)
bool testDirectPoseMatrix() {
    if (!(Pose::identity().matrix(640, 480) == Homography::identity())) return false;
    Pose p = Pose::identity();
    p.dx = 0.1; p.dy = -0.05;
    auto [x, y] = p.matrix(200, 100).apply(50.0, 20.0);
    if (std::fabs(x - 70.0) >= 1e-9 || std::fabs(y - 15.0) >= 1e-9) return false;

    p = Pose::identity();
    p.scale = 1.5; p.rot = 0.3;
    auto [cx, cy] = p.matrix(200, 100).apply(100.0, 50.0);
    if (std::fabs(cx - 100.0) >= 1e-9 || std::fabs(cy - 50.0) >= 1e-9) return false;
    if (!(Pose::fromVec(p.toVec()) == p)) return false;

    const auto ft = Pose::freeParams(Motion::Translation);
    int cnt = 0;
    for (bool b : ft) if (b) ++cnt;
    if (cnt != 2) return false;
    const auto fh = Pose::freeParams(Motion::Homography);
    for (bool b : fh) if (!b) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/direct.rs warp_by_the_identity_is_exact_and_marks_coverage)
bool testDirectWarpIdentityAndCoverage() {
    const size_t w = 40, h = 30;
    const auto src = smoothSinTexture(w, h, 1);
    const Plane pl{w, h, src.data(), nullptr};
    const auto [o, v] = directWarp(pl, Pose::identity());
    for (size_t i = 0; i < w * h; ++i) {
        if (std::fabs(o[i] - src[i]) >= 1e-6f || !v[i]) return false;
    }
    Pose shift = Pose::identity();
    shift.dx = 10.0 / double(w);
    const auto [o2, v2] = directWarp(pl, shift);
    (void)o2;
    for (size_t y = 0; y < h; ++y) {
        if (v2[y * w] || v2[y * w + 9] || !v2[y * w + 10]) return false;
    }
    std::vector<uint8_t> mask(w * h);
    for (size_t i = 0; i < w * h; ++i) mask[i] = (i % w < 20) ? 1 : 0;
    const auto [o3, v3] = directWarp(Plane{w, h, src.data(), mask.data()}, Pose::identity());
    (void)o3;
    return v3[5 * w + 10] != 0 && v3[5 * w + 30] == 0;
}

// after PhotoCraft (crates/algo/src/direct.rs cost_is_zero_at_the_truth_and_the_sentinel_without_overlap &
// correlation_is_exposure_independent_and_low_for_unrelated_pictures)
bool testDirectCostAndCorrelation() {
    const size_t w = 96, h = 72;
    const auto src = smoothSinTexture(w, h, 2);
    const Plane p{w, h, src.data(), nullptr};
    if (directCost(p, p, Pose::identity()).rms >= 1e-9) return false;
    Pose farShift = Pose::identity();
    farShift.dx = 2.0;
    if (directCost(p, p, farShift).rms != 1e9) return false;

    std::vector<float> bright(w * h), doubled(w * h);
    for (size_t i = 0; i < w * h; ++i) {
        bright[i] = src[i] + 0.2f;
        doubled[i] = src[i] * 2.0f;
    }
    const Plane pb{w, h, bright.data(), nullptr};
    if (directCost(p, pb, Pose::identity()).rms >= 1e-6) return false;
    Pose smallShift = Pose::identity();
    smallShift.dx = 0.02;
    if (directCost(p, pb, smallShift).rms <= 1e-3) return false;

    const Plane pd{w, h, doubled.data(), nullptr};
    const auto dc = directCost(p, pd, Pose::identity());
    if (!(dc.rms > 0.05 && dc.correlation > 0.9999)) return false;

    const auto other = smoothSinTexture(w, h, 7);
    const auto oc = directCost(p, Plane{w, h, other.data(), nullptr}, Pose::identity());
    if (std::fabs(oc.correlation) >= 0.3) return false;

    const std::vector<float> flat(w * h, 0.5f);
    if (directCost(p, Plane{w, h, flat.data(), nullptr}, Pose::identity()).correlation != 0.0) return false;

    const auto reg = directRegister(p, pd, Motion::Similarity, Pose::identity(), 0);
    return reg.correlation > 0.999;
}

// after PhotoCraft (crates/algo/src/direct.rs pyramid_stops_above_64_rows & nelder_mead_finds_the_minimum_of_a_bowl)
bool testDirectPyramidAndNelderMead() {
    const auto sz = directPyramidSizes(40, 300);
    const std::vector<std::pair<size_t, size_t>> expect = {{40, 300}, {20, 150}, {10, 75}, {5, 38}};
    if (sz != expect) return false;

    auto f = [](const std::vector<double>& x) {
        return (x[0] - 0.3) * (x[0] - 0.3) + 2.0 * (x[1] + 0.2) * (x[1] + 0.2);
    };
    const auto r = nelderMead(f, {0.0, 0.0}, {-1.0, -1.0}, {1.0, 1.0}, {0.1, 0.1}, {1e-6, 1e-6});
    if (std::fabs(r[0] - 0.3) >= 1e-4 || std::fabs(r[1] + 0.2) >= 1e-4) return false;
    const auto rb = nelderMead(f, {0.0, 0.0}, {-1.0, -1.0}, {0.1, 1.0}, {0.1, 0.1}, {1e-6, 1e-6});
    if (std::fabs(rb[0] - 0.1) >= 1e-6) return false;
    if (!nelderMead(f, {}, {}, {}, {}, {}).empty()) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/direct.rs registers_a_similarity_to_a_tenth_of_a_pixel &
// coverage_keeps_uncovered_pixels_out_of_the_fit)
bool testDirectRegistersSimilarityAndCoverage() {
    const size_t w = 320, h = 240;
    const auto ref = smoothSinTexture(w, h, 3);
    Pose truth = Pose::identity();
    truth.dx = 3.3 / double(w);
    truth.dy = -2.1 / double(h);
    truth.scale = 1.012;
    truth.rot = 0.6 * kPi / 180.0;
    // Build target(u) = reference(M * u) using directWarp with inverse pose? Even simpler: sample via directWarp
    // of reference under truth.inverse! Actually directWarp computes out(u) = src(inv(u)), so if we pass a matrix
    // or sample directly, wait: let's sample with directWarp's exact cubic spline via Pose inverted or bilinear/cubic.
    // Using Pose::matrix(w, h): let's build target with directWarp using inverse of truth? No, truth maps target -> ref,
    // so target(u) = ref(truth(u)). Let's sample using bilinear/directWarp by passing inverted Pose for exact check:
    const Homography m = truth.matrix(w, h);
    auto sampleRef = [&](double sx, double sy) -> float {
        // Exact cubic B-spline as in direct.rs
        sx = std::clamp(sx, 0.0, double(w - 1));
        sy = std::clamp(sy, 0.0, double(h - 1));
        const double fx0 = std::floor(sx), fy0 = std::floor(sy);
        auto sp = [](double t) -> std::array<double, 4> {
            return {((-1.0 / 3.0 * t + 0.8) * t - 0.46666667) * t,
                    ((t - 1.8) * t - 0.2) * t + 1.0,
                    ((1.2 - t) * t + 0.8) * t,
                    ((1.0 / 3.0 * t - 0.2) * t - 0.13333334) * t};
        };
        const auto wx = sp(sx - fx0), wy = sp(sy - fy0);
        const int64_t x0 = int64_t(fx0), y0 = int64_t(fy0);
        double acc = 0.0;
        for (int j = 0; j < 4; ++j) {
            const size_t yy = size_t(std::clamp<int64_t>(y0 + j - 1, 0, int64_t(h) - 1));
            double row = 0.0;
            for (int i = 0; i < 4; ++i) {
                const size_t xx = size_t(std::clamp<int64_t>(x0 + i - 1, 0, int64_t(w) - 1));
                row += wx[i] * double(ref[yy * w + xx]);
            }
            acc += wy[j] * row;
        }
        return float(acc);
    };

    std::vector<float> target(w * h);
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const auto [sx, sy] = m.apply(double(x), double(y));
            target[y * w + x] = sampleRef(sx, sy);
        }
    }
    const Plane refP{w, h, ref.data(), nullptr};
    const Plane tgtP{w, h, target.data(), nullptr};
    const std::pair<Motion, size_t> cases[3] = {
        {Motion::Similarity, 0}, {Motion::Similarity, 1}, {Motion::Homography, 0}
    };
    for (const auto& [motion, coarsen] : cases) {
        const auto r = directRegister(refP, tgtP, motion, Pose::identity(), coarsen);
        const auto [tx0, ty0] = m.apply(0.0, 0.0);
        const auto [rx0, ry0] = r.h.apply(0.0, 0.0);
        const auto [tx1, ty1] = m.apply(double(w), double(h));
        const auto [rx1, ry1] = r.h.apply(double(w), double(h));
        const double corner = (std::max)(std::hypot(tx0 - rx0, ty0 - ry0), std::hypot(tx1 - rx1, ty1 - ry1));
        if (corner >= 0.1 * double(1ULL << coarsen) + 0.05) return false;
        const size_t searched = (w >> coarsen) * (h >> coarsen);
        if (!(r.rms < 0.01 && r.overlap > searched / 2)) return false;
    }

    // Translation only + coverage test.
    const auto ref4 = smoothSinTexture(w, h, 4);
    std::vector<float> covTgt(w * h);
    std::vector<uint8_t> valid(w * h);
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const size_t i = y * w + x;
            valid[i] = (x < w / 2) ? 1 : 0;
            if (valid[i]) {
                covTgt[i] = bilinear(ref4.data(), w, h, 1, 0, float(x) + 2.5f, float(y));
            } else {
                covTgt[i] = float((i * 7919) % 1000) / 1000.0f;
            }
        }
    }
    const auto rc = directRegister(Plane{w, h, ref4.data(), nullptr}, Plane{w, h, covTgt.data(), valid.data()}, Motion::Translation, Pose::identity(), 0);
    if (std::fabs(rc.pose.dx * double(w) - 2.5) >= 0.15) return false;
    return rc.overlap < w * h / 2 + w && rc.overlap > w * h / 3;
}

// after PhotoCraft (crates/algo/src/panorama.rs recovers_translations_and_homographies)
bool testPanoramaRecoversTranslationsAndHomographies() {
    const size_t sw = 640, sh = 300;
    const auto sc = panoScene(sw, sh, 3);
    const size_t tw = 260, th = 220;
    const std::pair<double, double> offs[3] = {{20.0, 30.0}, {190.0, 40.0}, {360.0, 25.0}};
    std::vector<ImageFeatures> feats;
    for (const auto& [ox, oy] : offs) {
        const auto im = panoView(sc, sw, sh, tw, th, [&](double x, double y) { return std::make_pair(x + ox, y + oy); });
        feats.push_back(detectFeatures(tw, th, im.data(), nullptr, 700));
    }
    const auto matches = matchPairs(feats);
    if (matches.size() < 2) return false;
    for (Layout layout : {Layout::Reposition, Layout::Collage, Layout::Perspective}) {
        auto a = alignFeatures(feats, matches, AlignOptions{layout, std::nullopt, size_t(1), false});
        if (!a || a->reference != 1) return false;
        for (size_t i = 0; i < 3; ++i) {
            if (!a->placements[i]) return false;
            const auto [u, v] = a->placements[i]->forward(50.0, 60.0);
            const double eu = 50.0 + offs[i].first - offs[1].first;
            const double ev = 60.0 + offs[i].second - offs[1].second;
            if (std::fabs(u - eu) >= 1.0 || std::fabs(v - ev) >= 1.0) return false;
        }
        if (a->rms >= 1.0) return false;
    }

    // Projective view recovered by perspective layout.
    const Homography hq{{1.05, 0.03, 180.0, -0.02, 1.0, 35.0, 0.0001, -0.00005, 1.0}};
    const auto im2 = panoView(sc, sw, sh, tw, th, [&](double x, double y) { return hq.apply(x, y); });
    const std::vector<ImageFeatures> feats2 = {feats[0], detectFeatures(tw, th, im2.data(), nullptr, 700)};
    const auto m2 = matchPairs(feats2);
    auto a2 = alignFeatures(feats2, m2, AlignOptions{Layout::Perspective, std::nullopt, size_t(0), false});
    if (!a2 || !a2->placements[1]) return false;
    const std::pair<double, double> testPts[3] = {{20.0, 30.0}, {70.0, 180.0}, {40.0, 100.0}};
    for (const auto& [x, y] : testPts) {
        const auto [sx, sy] = hq.apply(x, y);
        const auto [u, v] = a2->placements[1]->forward(x, y);
        if (std::fabs(u - (sx - 20.0)) >= 1.5 || std::fabs(v - (sy - 30.0)) >= 1.5) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/panorama.rs rotating_camera_focal_and_cylindrical_layout &
// placement_round_trips_all_projections)
bool testPanoramaCylindricalFocalAndRoundTrip() {
    const double f = 300.0;
    const size_t sw = 1400, sh = 500;
    const auto sc = panoScene(sw, sh, 9);
    const size_t tw = 320, th = 240;
    const double pans[3] = {-25.0, 0.0, 25.0};
    std::vector<ImageFeatures> feats;
    for (double deg : pans) {
        const double rad = deg * kPi / 180.0;
        const auto im = panoView(sc, sw, sh, tw, th, [&](double x, double y) {
            const double dx = x - double(tw) * 0.5, dy = y - double(th) * 0.5;
            const double thA = std::atan2(dx, f) + rad;
            const double hh = dy / std::hypot(dx, f);
            return std::make_pair(double(sw) * 0.5 + f * thA, double(sh) * 0.5 + f * hh);
        });
        feats.push_back(detectFeatures(tw, th, im.data(), nullptr, 700));
    }
    const auto matches = matchPairs(feats);
    int adjCount = 0;
    bool goodFocal = false;
    for (const auto& m : matches) {
        if (m.b == m.a + 1) ++adjCount;
        if (auto est = focalFromHomography(m.homography, {160.0, 120.0}, {160.0, 120.0})) {
            if (std::fabs(*est - f) / f < 0.15) goodFocal = true;
        }
    }
    if (adjCount != 2 || !goodFocal) return false;

    auto a = alignFeatures(feats, matches, AlignOptions{Layout::Cylindrical, std::nullopt, size_t(1), false});
    if (!a || std::fabs(a->focal - f) / f >= 0.1 || !a->placements[2]) return false;
    const auto& p = *a->placements[2];
    const auto [u, v] = p.forward(160.0, 120.0);
    const double expect = 160.0 + a->focal * (25.0 * kPi / 180.0);
    if (std::fabs(u - expect) >= 4.0 || a->rms >= 1.5) return false;
    const auto [u2, v2] = p.forward(40.0, 200.0);
    auto inv = p.inverse(u2, v2);
    if (!inv || std::fabs(inv->first - 40.0) >= 1e-6 || std::fabs(inv->second - 200.0) >= 1e-6) return false;

    // All three projections round-trip with k1 distortion + scaling.
    for (Projection proj : {Projection::Plane, Projection::Cylinder, Projection::Sphere}) {
        Placement pl;
        pl.projection = proj;
        pl.focal = 400.0;
        pl.center = {200.0, 150.0};
        pl.k1 = 0.05;
        pl.h = Homography{{0.98, -0.1, 30.0, 0.1, 0.98, -12.0, 0.0, 0.0, 1.0}};
        const std::pair<double, double> pts[3] = {{0.0, 0.0}, {390.0, 20.0}, {123.0, 280.0}};
        for (const auto& [px, py] : pts) {
            const auto [fu, fv] = pl.forward(px, py);
            auto b = pl.inverse(fu, fv);
            if (!b || std::fabs(b->first - px) >= 1e-6 || std::fabs(b->second - py) >= 1e-6) return false;
        }
        const Placement s = pl.scaled(2.0);
        const auto [fu, fv] = pl.forward(100.0, 50.0);
        const auto [su, sv] = s.forward(200.0, 100.0);
        if (std::fabs(su - 2.0 * fu) >= 1e-6 || std::fabs(sv - 2.0 * fv) >= 1e-6) return false;
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs auto_align_repositions_at_all_depths &
// auto_align_auto_projection_and_errors)
bool testAutoAlignRepositionAutoAndErrors() {
    Doc d = newDoc(300, 240, false);
    const int a = addTextureLayer(d, "A", 20, 20);
    const int b = addTextureLayer(d, "B", 31, 13);
    if (selectedPixelLayers(d, {a}).size() >= 2) return false;

    AutoAlignOpts opts;
    opts.projection = Layout::Reposition;
    AutoAlignResult res;
    std::string err;
    if (!autoAlignLayers(d, {a, b}, opts, res, err)) return false;
    if (res.referenceLayer != a) return false;
    const Rect bb = layerContentBounds(d.layers[b]);
    if (std::abs(bb.x0 - 20) > 1 || std::abs(bb.y0 - 20) > 1) return false;

    // Auto projection + matrix check + error cases.
    Doc d2 = newDoc(300, 240, false);
    const int a2 = addTextureLayer(d2, "A", 20, 20);
    const int b2 = addTextureLayer(d2, "B", 26, 25);
    AutoAlignOpts autoOpts;
    autoOpts.projection = Layout::Auto;
    if (!autoAlignLayers(d2, {a2, b2}, autoOpts, res, err)) return false;
    if (res.aligned.empty() || !res.aligned[0].matrix) return false;
    const auto& hm = res.aligned[0].matrix->m;
    if (std::fabs(hm[2] + 6.0) >= 1.0 || std::fabs(hm[5] + 5.0) >= 1.0) return false;

    // Unknown layout parse & invalid reference refused.
    if (parseLayout("sideways").has_value()) return false;
    autoOpts.referenceLayer = 9999;
    if (autoAlignLayers(d2, {a2, b2}, autoOpts, res, err)) return false;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs auto_align_keeps_a_locked_layer_as_the_reference)
bool testAutoAlignLockedLayerBecomesReference() {
    Doc d = newDoc(300, 240, false);
    const int a = addTextureLayer(d, "A", 20, 20);
    const int b = addTextureLayer(d, "B", 31, 13);
    if (!groupLayers(d, {b})) return false;
    d.groups.back().locked = true;

    AutoAlignOpts opts;
    opts.projection = Layout::Reposition;
    AutoAlignResult res;
    std::string err;
    Doc saved = d;
    if (!autoAlignLayers(d, {a, b}, opts, res, err)) return false;
    if (res.referenceLayer != b) return false;
    const Rect bb = layerContentBounds(d.layers[b]);
    if (bb.x0 != 31 || bb.y0 != 13) return false;
    const Rect ab = layerContentBounds(d.layers[a]);
    if (std::abs(ab.x0 - 31) > 1 || std::abs(ab.y0 - 13) > 1) return false;

    // Explicit reference that would move the locked layer is refused.
    d = saved;
    opts.referenceLayer = a;
    if (autoAlignLayers(d, {a, b}, opts, res, err)) return false;

    // Both layers locked: nothing may move.
    if (!groupLayers(d, {a})) return false;
    d.groups.back().locked = true;
    opts.referenceLayer = -1;
    if (autoAlignLayers(d, {a, b}, opts, res, err)) return false;
    const Rect ab2 = layerContentBounds(d.layers[a]);
    return ab2.x0 == 20 && ab2.y0 == 20;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs auto_align_moves_the_background_as_a_normal_layer)
bool testAutoAlignMovesBackgroundAsNormalLayer() {
    auto setup = []() {
        Doc d = newDoc(300, 240, true); // layer 0 is "Background"
        paintTextureLayer(d.layers[0], 20, 20);
        const int b = addTextureLayer(d, "B", 31, 13);
        return std::make_pair(std::move(d), b);
    };
    for (Layout proj : {Layout::Cylindrical, Layout::Spherical, Layout::Auto}) {
        auto [d, b] = setup();
        AutoAlignOpts opts;
        opts.projection = proj;
        AutoAlignResult res;
        std::string err;
        if (!autoAlignLayers(d, {0, b}, opts, res, err)) return false;
        bool movedBg = false;
        for (const auto& a : res.aligned) { if (a.layerIndex == 0) movedBg = true; }
        const bool expectMoved = (proj != Layout::Auto || res.layout != Layout::Perspective);
        if (movedBg != expectMoved) return false;
        if (movedBg && d.layers[0].name != "Layer 0") return false;
        if (!movedBg && d.layers[0].name != "Background") return false;
    }
    // Planar with non-default reference moves Background -> "Layer 0".
    {
        auto [d, b] = setup();
        AutoAlignOpts opts;
        opts.projection = Layout::Reposition;
        opts.referenceLayer = b;
        AutoAlignResult res;
        std::string err;
        if (!autoAlignLayers(d, {0, b}, opts, res, err)) return false;
        if (d.layers[0].name != "Layer 0") return false;
    }
    // Default planar reference keeps Background intact.
    {
        auto [d, b] = setup();
        AutoAlignOpts opts;
        opts.projection = Layout::Reposition;
        AutoAlignResult res;
        std::string err;
        if (!autoAlignLayers(d, {0, b}, opts, res, err)) return false;
        if (res.referenceLayer != 0 || d.layers[0].name != "Background") return false;
        const Rect bb = layerContentBounds(d.layers[b]);
        if (std::abs(bb.x0 - 20) > 1 || std::abs(bb.y0 - 20) > 1) return false;
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs auto_align_warps_layer_masks_keeping_their_default)
bool testAutoAlignWarpsLayerMasksKeepingDefault() {
    const std::pair<Layout, bool> cases[3] = {
        {Layout::Reposition, true},
        {Layout::Reposition, false},
        {Layout::Cylindrical, true},
    };
    for (const auto& [proj, reveal] : cases) {
        Doc d = newDoc(300, 240, false);
        const int a = addTextureLayer(d, "A", 20, 20);
        const int b = addTextureLayer(d, "B", 31, 13);
        const uint8_t inside = reveal ? 0 : 255;
        const uint8_t outside = reveal ? 255 : 0;
        Layer& lb = d.layers[b];
        lb.hasMask = true;
        lb.maskOn = true;
        lb.mask.assign(size_t(lb.img.w) * size_t(lb.img.h), outside);
        for (int y = 100; y < 110; ++y) {
            for (int x = 100; x < 110; ++x) lb.mask[size_t(y) * size_t(lb.img.w) + size_t(x)] = inside;
        }
        AutoAlignOpts opts;
        opts.projection = proj;
        AutoAlignResult res;
        std::string err;
        if (!autoAlignLayers(d, {a, b}, opts, res, err)) return false;
        if (!d.layers[b].hasMask) return false;
        if (maskValueAtDoc(d.layers[b], 250, 200) != outside) return false;
        if (maskValueAtDoc(d.layers[b], 5, 5) != outside) return false;
        if (proj == Layout::Reposition) {
            // The square moved by about (-11, +7): (105, 105) -> (94, 112).
            if (std::abs(int(maskValueAtDoc(d.layers[b], 94, 112)) - int(inside)) > 3) return false;
        }
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs auto_align_registers_a_smooth_bracket_by_intensity &
// auto_align_rejects_unrelated_layers_instead_of_guessing_a_pose)
bool testAutoAlignDirectIntensityAndRejection() {
    Doc base = newDoc(200, 150, false);
    const int a = addSmoothLayer(base, "A", 0, 0);
    const int b = addSmoothLayer(base, "B", 4, 3);

    // Cylindrical with intensity must fail.
    {
        Doc d = base;
        AutoAlignOpts opts;
        opts.projection = Layout::Cylindrical;
        opts.registration = RegistrationMode::Intensity;
        AutoAlignResult res;
        std::string err;
        if (autoAlignLayers(d, {a, b}, opts, res, err)) return false;
    }

    const std::pair<Layout, const char*> cases[3] = {
        {Layout::Reposition, "reposition"},
        {Layout::Auto, "collage"},
        {Layout::Perspective, "perspective"},
    };
    for (const auto& [proj, model] : cases) {
        Doc d = base;
        AutoAlignOpts opts;
        opts.projection = proj;
        opts.registration = RegistrationMode::Intensity;
        AutoAlignResult res;
        std::string err;
        if (!autoAlignLayers(d, {a, b}, opts, res, err)) return false;
        if (res.registrationUsed != "intensity") return false;
        if (res.aligned.empty() || res.aligned[0].model != model || !res.aligned[0].matrix) return false;
        const auto& hm = res.aligned[0].matrix->m;
        if (std::fabs(hm[2] + 4.0) >= 0.25 || std::fabs(hm[5] + 3.0) >= 0.25) return false;
        if (std::fabs(redAtDoc(d.layers[a], 90, 70) - redAtDoc(d.layers[b], 90, 70)) >= 0.025f) return false;
    }

    // Unrelated layers must be rejected with NO_DETAIL_ERR.
    Doc u = newDoc(200, 150, false);
    const int ua = addSmoothLayer(u, "A", 0, 0);
    Layer stripes = emptyLayer(u, "stripes");
    for (int y = 0; y < 150; ++y) {
        for (int x = 0; x < 200; ++x) {
            const uint8_t g = ((x / 7 + y / 11) % 2 == 0) ? to8(0.9f) : to8(0.1f);
            uint8_t* p = stripes.img.at(x, y);
            p[0] = g; p[1] = g; p[2] = g; p[3] = 255;
        }
    }
    u.layers.push_back(std::move(stripes));
    const int ub = int(u.layers.size()) - 1;
    for (RegistrationMode mode : {RegistrationMode::Intensity, RegistrationMode::Auto}) {
        Doc d = u;
        AutoAlignOpts opts;
        opts.registration = mode;
        AutoAlignResult res;
        std::string err;
        if (autoAlignLayers(d, {ua, ub}, opts, res, err)) return false;
        if (err != NO_DETAIL_ERR) return false;
    }

    // Mostly empty layer overlaps too little to be placed.
    Doc h = newDoc(200, 150, false);
    const int ha = addSmoothLayer(h, "A", 0, 0);
    const int hc = addSmoothLayer(h, "C", 2, 1);
    fillLayerRect(h.layers[hc], 0, 0, 200, 120, 0, 0, 0, 0);
    AutoAlignOpts opts;
    opts.registration = RegistrationMode::Intensity;
    AutoAlignResult res;
    std::string err;
    if (autoAlignLayers(h, {ha, hc}, opts, res, err)) return false;
    return err == NO_DETAIL_ERR;
}

} // namespace

int runMergeSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"Merge photo_util SplitMix64 and dense least-squares solver", testPhotoUtilSplitmixAndSolver},
        {"Merge features Harris corner detector finds square corners", testHarrisFindsSquareCorners},
        {"Merge features homography and similarity fits are exact", testFeatureFitsExact},
        {"Merge features RANSAC rejects outliers", testRansacRejectsOutliers},
        {"Merge features registers translation and similarity pairs", testFeaturesRegistersTranslationAndSimilarity},
        {"Merge features steered-BRIEF descriptors are deterministic and Hamming matches", testDescriptorsDeterministicAndHamming},
        {"Merge direct Pose matrix, identity, centre scale/rot and free params", testDirectPoseMatrix},
        {"Merge direct warp identity and coverage propagation", testDirectWarpIdentityAndCoverage},
        {"Merge direct cost, exposure-independent correlation and unrelated rejection", testDirectCostAndCorrelation},
        {"Merge direct pyramid stopping rule and bounded Nelder-Mead", testDirectPyramidAndNelderMead},
        {"Merge direct registers similarity/homography to 0.1px and respects coverage", testDirectRegistersSimilarityAndCoverage},
        {"Merge panorama recovers translations, similarity and homographies", testPanoramaRecoversTranslationsAndHomographies},
        {"Merge panorama rotating camera focal estimation, cylindrical layout and round-trip", testPanoramaCylindricalFocalAndRoundTrip},
        {"Merge Auto-Align Reposition, Auto projection and error handling", testAutoAlignRepositionAutoAndErrors},
        {"Merge Auto-Align keeps locked layer as reference and refuses moving locked layers", testAutoAlignLockedLayerBecomesReference},
        {"Merge Auto-Align moves Background as normal Layer 0 when needed", testAutoAlignMovesBackgroundAsNormalLayer},
        {"Merge Auto-Align warps layer masks preserving reveal/hide outside default", testAutoAlignWarpsLayerMasksKeepingDefault},
        {"Merge Auto-Align smooth bracket intensity registration and unrelated rejection", testAutoAlignDirectIntensityAndRejection},
    };
    int failed = 0;
    for (const auto& t : tests) {
        const bool ok = t.run();
        fprintf(stderr, "selftest: %s: %s\n", ok ? "PASS" : "FAIL", t.name);
        if (!ok) ++failed;
        ++totalOut;
    }
    return failed;
}
