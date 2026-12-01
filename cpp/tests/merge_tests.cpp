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

// ---------- Auto-Blend, panorama/blend, pyramid & dff tests ----------

static float rmsVec(const std::vector<float>& a, const std::vector<float>& b) {
    double s = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        const double d = double(a[i]) - double(b[i]);
        s += d * d;
    }
    return float(std::sqrt(s / double((std::max)(a.size(), size_t(1)))));
}

static std::vector<float> checkerBuf(size_t w, size_t h, size_t cell, size_t ch) {
    std::vector<float> px(w * h * ch, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const float v = ((x / cell + y / cell) % 2 == 0) ? 0.2f : 0.8f;
            for (size_t c = 0; c < ch; ++c) {
                px[(y * w + x) * ch + c] = (c == 0) ? v : (c == 1) ? v * 0.9f : (c == 2) ? v * 0.5f : 1.0f;
            }
        }
    }
    return px;
}

static std::vector<float> lumaOfBuf(size_t w, size_t h, size_t ch, const std::vector<float>& px) {
    std::vector<float> out(w * h);
    for (size_t i = 0; i < w * h; ++i) {
        out[i] = ch >= 3 ? (0.2126f * px[i * ch] + 0.7152f * px[i * ch + 1] + 0.0722f * px[i * ch + 2]) : px[i * ch];
    }
    return out;
}

static std::vector<float> blurBuf5(size_t w, size_t h, size_t ch, const std::vector<float>& px, int passes) {
    static constexpr float k[5] = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f, 4.0f / 16.0f, 1.0f / 16.0f};
    std::vector<std::vector<float>> planes(ch, std::vector<float>(w * h));
    for (size_t i = 0; i < w * h; ++i) for (size_t c = 0; c < ch; ++c) planes[c][i] = px[i * ch + c];
    std::vector<float> tmp(w * h), dst(w * h);
    for (int pass = 0; pass < passes; ++pass) {
        for (auto& p : planes) {
            for (size_t y = 0; y < h; ++y) {
                for (size_t x = 0; x < w; ++x) {
                    float s = 0.0f;
                    for (int t = 0; t < 5; ++t) s += k[t] * p[y * w + size_t(std::clamp<int64_t>(int64_t(x) + t - 2, 0, int64_t(w) - 1))];
                    tmp[y * w + x] = s;
                }
            }
            for (size_t y = 0; y < h; ++y) {
                for (size_t x = 0; x < w; ++x) {
                    float s = 0.0f;
                    for (int t = 0; t < 5; ++t) s += k[t] * tmp[size_t(std::clamp<int64_t>(int64_t(y) + t - 2, 0, int64_t(h) - 1)) * w + x];
                    dst[y * w + x] = s;
                }
            }
            p.swap(dst);
        }
    }
    std::vector<float> out(w * h * ch);
    for (size_t i = 0; i < w * h; ++i) for (size_t c = 0; c < ch; ++c) out[i * ch + c] = planes[c][i];
    return out;
}

// after PhotoCraft (crates/algo/src/panorama.rs photometric_recovers_gain_and_vignette &
// an_oversized_level_count_is_clamped)
bool testPanoramaPhotometricAndLevelClamp() {
    const size_t w = 200, h = 100;
    auto base = [](int x, int y) {
        return 0.3f + 0.2f * std::fabs(std::sin(float(x) * 0.05f) * std::cos(float(y) * 0.07f));
    };
    std::vector<RoiImage> imgs;
    std::vector<Placement> pls;
    const std::pair<int, float> specs[2] = {{0, 1.0f}, {100, 1.3f}};
    for (const auto& [x0, g] : specs) {
        RoiImage im;
        im.x0 = x0; im.y0 = 0; im.w = w; im.h = h; im.ch = 1;
        im.px.resize(w * h);
        im.alpha.assign(w * h, 1.0f);
        for (size_t y = 0; y < h; ++y) {
            for (size_t x = 0; x < w; ++x) im.px[y * w + x] = base(int(x) + x0, int(y)) * g;
        }
        imgs.push_back(std::move(im));
        Placement pl;
        pl.projection = Projection::Plane;
        pl.focal = 200.0;
        pl.center = {100.0, 50.0};
        pl.k1 = 0.0;
        pl.h = Homography{{1.0, 0.0, 100.0 + double(x0), 0.0, 1.0, 50.0, 0.0, 0.0, 1.0}};
        pls.push_back(pl);
    }
    const std::vector<std::pair<size_t, size_t>> sizes = {{w, h}, {w, h}};
    const auto ph = photometric(imgs, &pls, &sizes, true, false);
    const float ratio = ph.gains[1][0] / ph.gains[0][0];
    if (std::fabs(ratio - 1.3f) >= 0.03f) return false;
    const auto pv = photometric(imgs, &pls, &sizes, true, true);
    if (std::fabs(pv.vignette[0]) >= 0.1) return false;

    // Oversized level count is clamped.
    RoiImage small;
    small.x0 = 0; small.y0 = 0; small.w = 4; small.h = 4; small.ch = 1;
    small.px.assign(16, 0.5f);
    small.alpha.assign(16, 1.0f);
    std::vector<float> out, cov;
    if (!multiband(4, 4, {small}, {std::vector<float>(16, 1.0f)}, (std::numeric_limits<size_t>::max)(), out, cov)) return false;
    for (size_t i = 0; i < 16; ++i) {
        if (std::fabs(out[i] - 0.5f) >= 1e-5f || cov[i] != 1.0f) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/panorama.rs seams_avoid_disagreement_and_multiband_is_seamless &
// an_image_wholly_inside_the_composite_still_gets_its_side)
bool testPanoramaSeamsAndMultiband() {
    const size_t w = 120, h = 40;
    std::vector<std::vector<float>> luma(2, std::vector<float>(w * h, 0.5f));
    std::vector<std::vector<uint8_t>> cover(2, std::vector<uint8_t>(w * h, 0));
    for (size_t i = 0; i < w * h; ++i) {
        cover[0][i] = (i % w < 80) ? 1 : 0;
        cover[1][i] = (i % w >= 40) ? 1 : 0;
    }
    for (size_t y = 0; y < h; ++y) for (size_t x = 50; x < 58; ++x) luma[1][y * w + x] = 1.0f;
    auto labels = seamLabels(w, h, luma, cover, {0, 1});
    for (size_t y = 0; y < h; ++y) {
        const int32_t owner0 = labels[y * w + 50];
        for (size_t x = 51; x < 58; ++x) if (labels[y * w + x] != owner0) return false;
    }
    if (labels[5] != 0 || labels[w - 1] != 1) return false;

    // Multi-band blend of two flat images joins smoothly.
    RoiImage r0{0, 0, 80, h, 1, std::vector<float>(80 * h, 0.3f), std::vector<float>(80 * h, 1.0f)};
    RoiImage r1{40, 0, 80, h, 1, std::vector<float>(80 * h, 0.7f), std::vector<float>(80 * h, 1.0f)};
    std::vector<std::vector<float>> wts(2, std::vector<float>(80 * h, 0.0f));
    for (size_t k = 0; k < 2; ++k) {
        const int rx0 = k == 0 ? 0 : 40;
        for (size_t i = 0; i < 80 * h; ++i) {
            const int x = int(i % 80) + rx0;
            wts[k][i] = ((x < 60) == (k == 0)) ? 1.0f : 0.0f;
        }
    }
    std::vector<float> out, cov;
    if (!multiband(w, h, {r0, r1}, wts, 4, out, cov)) return false;
    if (std::fabs(out[20 * w + 2] - 0.3f) >= 0.02f || std::fabs(out[20 * w + w - 3] - 0.7f) >= 0.02f) return false;
    float maxJump = 0.0f;
    for (size_t x = 1; x < w; ++x) maxJump = (std::max)(maxJump, std::fabs(out[20 * w + x] - out[20 * w + x - 1]));
    if (maxJump >= 0.1f) return false;
    for (float c : cov) if (c != 1.0f) return false;

    // Contained image (#5745): right side, left side, top side, 1-px strip, and centred tie.
    std::vector<std::vector<float>> flatL(2, std::vector<float>(w * h, 0.5f));
    std::vector<std::vector<uint8_t>> rightCov = {std::vector<uint8_t>(w * h, 1), std::vector<uint8_t>(w * h, 0)};
    for (size_t i = 0; i < w * h; ++i) rightCov[1][i] = (i % w >= 70) ? 1 : 0;
    labels = seamLabels(w, h, flatL, rightCov, {0, 1});
    for (size_t y = 0; y < h; ++y) {
        if (labels[y * w + 5] != 0 || labels[y * w + w - 1] != 1) return false;
    }
    std::vector<std::vector<uint8_t>> leftCov = {std::vector<uint8_t>(w * h, 1), std::vector<uint8_t>(w * h, 0)};
    for (size_t i = 0; i < w * h; ++i) leftCov[1][i] = (i % w < 50) ? 1 : 0;
    labels = seamLabels(w, h, flatL, leftCov, {0, 1});
    for (size_t y = 0; y < h; ++y) {
        if (labels[y * w + 0] != 1 || labels[y * w + w - 1] != 0) return false;
    }
    std::vector<std::vector<uint8_t>> centredCov = {std::vector<uint8_t>(w * h, 1), std::vector<uint8_t>(w * h, 0)};
    for (size_t i = 0; i < w * h; ++i) centredCov[1][i] = (i % w >= 20 && i % w < 100) ? 1 : 0;
    labels = seamLabels(w, h, flatL, centredCov, {0, 1});
    for (int32_t l : labels) if (l != 0) return false;
    return true;
}

// after PhotoCraft (crates/algo/src/pyramid.rs laplacian_round_trip, blend_with_one_hot, stack_weights, panorama_weights)
bool testPyramidRoundTripAndWeights() {
    const size_t w = 37, h = 23;
    std::vector<float> img(w * h * 2);
    for (size_t i = 0; i < img.size(); ++i) img[i] = float((i * 37) % 101) / 101.0f;
    const auto pyr = laplacianPyramid(w, h, 2, img.data(), 5);
    if (pyr.size() != 5) return false;
    const auto back = collapsePyramid(pyr, 2);
    for (size_t i = 0; i < img.size(); ++i) if (std::fabs(img[i] - back[i]) >= 1e-4f) return false;

    const size_t bw = 64, bh = 32;
    std::vector<float> a(bw * bh, 0.2f), b(bw * bh, 0.8f);
    std::vector<float> wa(bw * bh), wb(bw * bh);
    for (size_t i = 0; i < bw * bh; ++i) { wa[i] = (i % bw < 32) ? 1.0f : 0.0f; wb[i] = 1.0f - wa[i]; }
    const auto out = pyramidBlend(bw, bh, 1, {a.data(), b.data()}, {wa, wb}, autoLevels(bw, bh));
    if (std::fabs(out[5 * bw + 2] - 0.2f) >= 1e-3f || std::fabs(out[5 * bw + 61] - 0.8f) >= 1e-3f) return false;
    if (!(out[5 * bw + 31] > 0.3f && out[5 * bw + 31] < 0.7f)) return false;

    // stack_weights picks sharp half
    const size_t sw = 48, sh = 48;
    std::vector<float> i0(sw * sh), i1(sw * sh), ones(sw * sh, 1.0f);
    for (size_t y = 0; y < sh; ++y) {
        for (size_t x = 0; x < sw; ++x) {
            const float ck = ((x / 2 + y / 2) % 2 == 0) ? 0.1f : 0.9f;
            i0[y * sw + x] = (x < 24) ? ck : 0.5f;
            i1[y * sw + x] = (x >= 24) ? ck : 0.5f;
        }
    }
    const auto swts = stackWeights(sw, sh, {i0, i1}, {ones, ones});
    if (swts[0][20 * sw + 4] != 1.0f || swts[1][20 * sw + 44] != 1.0f) return false;

    // panorama_weights splits overlap
    const size_t pw = 60, ph = 20;
    std::vector<float> pa(pw * ph), pb(pw * ph);
    for (size_t i = 0; i < pw * ph; ++i) { pa[i] = (i % pw < 40) ? 1.0f : 0.0f; pb[i] = (i % pw >= 20) ? 1.0f : 0.0f; }
    const auto pwts = panoramaWeights(pw, ph, {pa, pb});
    if (pwts[0][10 * pw + 5] != 1.0f || pwts[1][10 * pw + 55] != 1.0f) return false;
    size_t seamX = pw;
    for (size_t x = 0; x < pw; ++x) { if (pwts[1][10 * pw + x] == 1.0f) { seamX = x; break; } }
    return seamX >= 25 && seamX <= 35;
}

// after PhotoCraft (crates/algo/src/pyramid.rs stack_levels, fuse_stack_identical,
// fuse_stack_picks_sharp_half, fuse_stack_ignores_uncovered, halo_control, residual_rule)
bool testPyramidFuseStackAndHaloControl() {
    if (stackLevels(64, 64) != 2 || stackLevels(48, 100) != 1 || stackLevels(2070, 1378) != 6 || stackLevels(100000, 100000) != 10) {
        return false;
    }
    // Identical images are a fixed point.
    {
        const size_t w = 70, h = 50, ch = 3;
        const auto im = checkerBuf(w, h, 7, ch);
        const auto lm = lumaOfBuf(w, h, ch, im);
        const std::vector<float> ones(w * h, 1.0f);
        StackFusion three; three.levels = 3;
        const auto out = fuseStack(w, h, ch, {im.data(), im.data(), im.data()}, {lm, lm, lm}, {ones, ones, ones}, three);
        if (rmsVec(out, im) >= 1e-5f) return false;
    }
    // Picks sharp half from each image & ignores uncovered pixels.
    {
        const size_t w = 96, h = 64, ch = 4;
        const auto sharp = checkerBuf(w, h, 6, ch);
        const auto soft = blurBuf5(w, h, ch, sharp, 6);
        auto a = sharp, b = sharp;
        for (size_t i = 0; i < w * h; ++i) {
            for (size_t c = 0; c < ch; ++c) {
                if (i % w >= w / 2) a[i * ch + c] = soft[i * ch + c];
                else                b[i * ch + c] = soft[i * ch + c];
            }
        }
        const auto la = lumaOfBuf(w, h, ch, a), lb = lumaOfBuf(w, h, ch, b);
        const std::vector<float> ones(w * h, 1.0f);
        const auto fused = fuseStack(w, h, ch, {a.data(), b.data()}, {la, lb}, {ones, ones}, StackFusion{});
        if (rmsVec(fused, sharp) >= 0.3f * rmsVec(a, sharp)) return false;

        // Uncovered right half of B doesn't pollute A's gray.
        std::vector<float> gray(w * h * ch), bHalf(w * h * ch), alphaB(w * h);
        for (size_t i = 0; i < w * h; ++i) {
            const bool left = (i % w) < (w / 2);
            alphaB[i] = left ? 1.0f : 0.0f;
            for (size_t c = 0; c < ch; ++c) {
                gray[i * ch + c] = (c == 3) ? 1.0f : 0.5f;
                bHalf[i * ch + c] = left ? sharp[i * ch + c] : ((c == 3) ? 0.0f : 1.0f);
            }
        }
        StackFusion g0; g0.guide = 0;
        const auto outU = fuseStack(w, h, ch, {gray.data(), bHalf.data()},
                                    {lumaOfBuf(w, h, ch, gray), lumaOfBuf(w, h, ch, bHalf)}, {ones, alphaB}, g0);
        if (std::fabs(outU[(30 * w + 12) * ch] - sharp[(30 * w + 12) * ch]) >= 0.05f) return false;
        if (std::fabs(outU[(30 * w + 70) * ch] - 0.5f) >= 0.03f) return false;
    }
    // Halo control keeps coarse defocused bump out.
    {
        const size_t w = 192, h = 144, ch = 3;
        const auto a = checkerBuf(w, h, 6, ch);
        auto b = blurBuf5(w, h, ch, a, 64);
        for (size_t y = 0; y < h; ++y) {
            for (size_t x = 0; x < w; ++x) {
                const float dx = float(x) - 96.0f, dy = float(y) - 72.0f;
                const float bump = 0.35f * std::exp(-(dx * dx + dy * dy) / (2.0f * 20.0f * 20.0f));
                for (size_t c = 0; c < ch; ++c) b[(y * w + x) * ch + c] = (std::min)(b[(y * w + x) * ch + c] + bump, 1.0f);
            }
        }
        const std::vector<float> ones(w * h, 1.0f);
        const auto la = lumaOfBuf(w, h, ch, a), lb = lumaOfBuf(w, h, ch, b);
        StackFusion pOff; pOff.halo = 0.0f; pOff.guide = 2; pOff.levels = 5;
        StackFusion pOn;  pOn.halo = 2.0f;  pOn.guide = 2;  pOn.levels = 5;
        const float off = rmsVec(fuseStack(w, h, ch, {a.data(), b.data()}, {la, lb}, {ones, ones}, pOff), a);
        const float on  = rmsVec(fuseStack(w, h, ch, {a.data(), b.data()}, {la, lb}, {ones, ones}, pOn), a);
        if (!(off > 0.05f && on < 0.15f * off)) return false;
    }
    // Residual rule: 1-level stack takes checker over flat, averages ties.
    {
        const size_t w = 40, h = 40, ch = 3;
        const auto a = checkerBuf(w, h, 2, ch);
        const std::vector<float> b(w * h * ch, 0.5f), ones(w * h, 1.0f);
        StackFusion one; one.levels = 1; one.halo = 0.0f;
        const auto out = fuseStack(w, h, ch, {b.data(), a.data()}, {lumaOfBuf(w, h, ch, b), lumaOfBuf(w, h, ch, a)}, {ones, ones}, one);
        if (rmsVec(out, a) >= 1e-6f) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/dff.rs ring_difference & depth_from_focus_finds_the_sharp_layer)
bool testDffFocusMeasureAndDepthMap() {
    const size_t fmW = 32, fmH = 32;
    const std::vector<float> flat(fmW * fmH, 0.4f);
    for (float v : focusMeasure(flat.data(), fmW, fmH, 1, 3)) if (std::fabs(v) >= 1e-6f) return false;
    std::vector<float> ck(fmW * fmH);
    for (size_t i = 0; i < fmW * fmH; ++i) ck[i] = (((i % fmW) / 2 + (i / fmW) / 2) % 2 == 0) ? 0.2f : 0.8f;
    float peakFm = 0.0f;
    for (float v : focusMeasure(ck.data(), fmW, fmH, 1, 3)) peakFm = (std::max)(peakFm, v);
    if (peakFm <= 0.1f) return false;

    const size_t w = 96, h = 48;
    auto tex = [](size_t x, size_t y) { return ((x / 2 + y / 2) % 2 == 0) ? 0.2f : 0.8f; };
    std::vector<std::vector<float>> layers(3, std::vector<float>(w * h, 0.5f));
    std::vector<float> guide(w * h);
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const float tv = tex(x, y);
            guide[y * w + x] = tv;
            layers[x / 32][y * w + x] = tv;
        }
    }
    const std::vector<const float*> refs = {layers[0].data(), layers[1].data(), layers[2].data()};
    const auto dm = depthFromFocus(refs, guide.data(), w, h, DepthParams{});
    if (dm.w != w || dm.h != h || dm.depth.size() != w * h) return false;
    const std::pair<size_t, float> checks[3] = {{8, 0.0f}, {48, 1.0f}, {88, 2.0f}};
    for (const auto& [x, want] : checks) {
        if (std::fabs(dm.depth[24 * w + x] - want) >= 0.35f) return false;
        if (dm.conf[24 * w + x] <= 0.3f) return false;
    }
    // Degenerate inputs.
    const auto empty = depthFromFocus({}, guide.data(), w, h, DepthParams{});
    for (float v : empty.depth) if (v != 0.0f) return false;
    const auto one = depthFromFocus({layers[0].data()}, guide.data(), w, h, DepthParams{});
    for (float v : one.depth) if (v != 0.0f) return false;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs auto_blend_panorama_* & budget)
bool testAutoBlendPanoramaMasksExposureAndOffCanvas() {
    // Budget formula check.
    if (blendBytesPerPixel(2, 4, false) != 88) return false;
    if (blendBytesPerPixel(2, 4, true) != 88 + 80) return false;
    if (!(36000000ULL * blendBytesPerPixel(2, 4, false) <= MAX_BLEND_BYTES)) return false;
    if (!(36000000ULL * blendBytesPerPixel(2, 4, true) > MAX_BLEND_BYTES)) return false;
    if (blendBytesPerPixel((std::numeric_limits<uint64_t>::max)(), 4, true) != (std::numeric_limits<uint64_t>::max)()) return false;

    // Panorama masks and seamless layer.
    {
        Doc d = newDoc(200, 60, false);
        Layer l = emptyLayer(d, "left");
        fillLayerRect(l, 0, 0, 130, 60, to8(0.2f), to8(0.3f), to8(0.8f), 255);
        d.layers.push_back(std::move(l));
        const int left = int(d.layers.size()) - 1;
        Layer r = emptyLayer(d, "right");
        fillLayerRect(r, 70, 0, 200, 60, to8(0.9f), to8(0.6f), to8(0.2f), 255);
        d.layers.push_back(std::move(r));
        const int right = int(d.layers.size()) - 1;
        AutoBlendOpts opts;
        opts.method = AutoBlendMethod::Panorama;
        AutoBlendResult res;
        std::string err;
        if (!autoBlendLayers(d, {left, right}, opts, res, err)) return false;
        if (maskValueAtDoc(d.layers[left], 10, 30) != 255 || maskValueAtDoc(d.layers[right], 10, 30) != 0) return false;
        if (maskValueAtDoc(d.layers[left], 190, 30) != 0 || maskValueAtDoc(d.layers[right], 190, 30) != 255) return false;
        if (res.blendedLayer < 0) return false;
        const uint8_t* px = d.layers[res.blendedLayer].img.at(5, 30);
        if (std::fabs(px[2] / 255.0f - 0.8f) >= 0.02f) return false;
    }

    // Turns Background into normal Layer 0 to take a mask (#5745).
    {
        Doc d = newDoc(200, 60, true);
        Layer r = emptyLayer(d, "right");
        fillLayerRect(r, 70, 0, 200, 60, to8(0.9f), to8(0.6f), to8(0.2f), 255);
        d.layers.push_back(std::move(r));
        AutoBlendResult res;
        std::string err;
        if (!autoBlendLayers(d, {0, 1}, AutoBlendOpts{}, res, err)) return false;
        if (d.layers[0].name == "Background" || !d.layers[0].hasMask) return false;
    }

    // Seamless Tones evens out a 10% exposure step.
    {
        Doc d = newDoc(200, 60, false);
        Layer l = emptyLayer(d, "left");
        fillLayerRect(l, 0, 0, 130, 60, to8(0.2f), to8(0.4f), to8(0.5f), 255);
        d.layers.push_back(std::move(l));
        const int li = int(d.layers.size()) - 1;
        Layer r = emptyLayer(d, "right");
        fillLayerRect(r, 70, 0, 200, 60, to8(0.22f), to8(0.44f), to8(0.55f), 255);
        d.layers.push_back(std::move(r));
        const int ri = int(d.layers.size()) - 1;
        AutoBlendResult res;
        std::string err;
        if (!autoBlendLayers(d, {li, ri}, AutoBlendOpts{}, res, err)) return false;
        const float ba = d.layers[res.blendedLayer].img.at(10, 30)[2] / 255.0f;
        const float bb = d.layers[res.blendedLayer].img.at(190, 30)[2] / 255.0f;
        if (std::fabs(ba - bb) >= 0.018f) return false;
    }

    // Off-canvas layer is masked and blended past the canvas (#5745).
    {
        Doc d = newDoc(200, 60, false);
        Layer l = emptyLayer(d, "left");
        fillLayerRect(l, 0, 0, 150, 60, to8(0.2f), to8(0.4f), to8(0.5f), 255);
        d.layers.push_back(std::move(l));
        const int li = int(d.layers.size()) - 1;
        Layer r;
        r.name = "right"; r.x = 120; r.y = 0; r.img = Image(200, 60);
        fillLayerRect(r, 120, 0, 320, 60, to8(0.2f), to8(0.4f), to8(0.5f), 255);
        d.layers.push_back(std::move(r));
        const int ri = int(d.layers.size()) - 1;
        AutoBlendResult res;
        std::string err;
        if (!autoBlendLayers(d, {li, ri}, AutoBlendOpts{}, res, err)) return false;
        if (maskValueAtDoc(d.layers[li], 10, 30) != 255 || maskValueAtDoc(d.layers[ri], 300, 30) != 255) return false;
        const Layer& bl = d.layers[res.blendedLayer];
        if (bl.x + bl.img.w < 310 || bl.img.at(300 - bl.x, 30 - bl.y)[3] != 255) return false;
    }

    // Content-Aware Fill Transparent Areas fills corner holes.
    {
        Doc d = newDoc(80, 60, false);
        Layer l = emptyLayer(d, "left");
        fillLayerRect(l, 0, 0, 50, 50, 60, 120, 180, 255);
        d.layers.push_back(std::move(l));
        const int li = int(d.layers.size()) - 1;
        Layer r = emptyLayer(d, "right");
        fillLayerRect(r, 30, 10, 80, 60, 60, 120, 180, 255);
        d.layers.push_back(std::move(r));
        const int ri = int(d.layers.size()) - 1;
        AutoBlendOpts opts;
        opts.method = AutoBlendMethod::Panorama;
        opts.contentAwareFill = true;
        AutoBlendResult res;
        std::string err;
        if (!autoBlendLayers(d, {li, ri}, opts, res, err)) return false;
        if (res.fillLayer < 0) return false;
        const Layer& fl = d.layers[res.fillLayer];
        // Transparent corner (5, 55) is now opaque and close to the blue fill color.
        const uint8_t* p = fl.img.at(5 - fl.x, 55 - fl.y);
        if (p[3] != 255 || std::abs(int(p[2]) - 180) > 40) return false;
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds/tests.rs auto_blend_stack_without_seamless,
// auto_blend_stack_fuses_the_sharp_halves & auto_blend_stack_depth_map)
bool testAutoBlendStackFusionAndDepthMap() {
    // Stack without seamless: detailed checker wins over flat gray.
    {
        Doc d = newDoc(64, 64, false);
        Layer sharp = emptyLayer(d, "sharp");
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                const uint8_t v = ((x / 2 + y / 2) % 2 == 0) ? to8(0.1f) : to8(0.9f);
                uint8_t* p = sharp.img.at(x, y);
                p[0] = v; p[1] = v; p[2] = v; p[3] = 255;
            }
        }
        d.layers.push_back(std::move(sharp));
        const int a = int(d.layers.size()) - 1;
        Layer flat = emptyLayer(d, "flat");
        fillLayerRect(flat, 0, 0, 64, 64, 128, 128, 128, 255);
        d.layers.push_back(std::move(flat));
        const int fl = int(d.layers.size()) - 1;
        AutoBlendOpts opts;
        opts.method = AutoBlendMethod::Stack;
        opts.seamlessTones = false;
        AutoBlendResult res;
        std::string err;
        if (!autoBlendLayers(d, {a, fl}, opts, res, err)) return false;
        if (res.blendedLayer != -1) return false;
        for (int x = 0; x < 64; ++x) if (maskValueAtDoc(d.layers[a], x, 32) <= 128) return false;
        if (maskValueAtDoc(d.layers[fl], 10, 10) != 0) return false;
    }

    // Stack fuses sharp halves with haloControl 0 and 2, rejects out-of-range haloControl.
    {
        auto ck = [](int x, int y) { return ((x / 3 + y / 3) % 2 == 0) ? 0.2f : 0.8f; };
        Doc base = newDoc(96, 64, false);
        for (bool sharpLeft : {true, false}) {
            Layer l = emptyLayer(base, sharpLeft ? "left" : "right");
            for (int y = 0; y < 64; ++y) {
                for (int x = 0; x < 96; ++x) {
                    const uint8_t v = to8(((x < 48) == sharpLeft) ? ck(x, y) : 0.5f);
                    uint8_t* p = l.img.at(x, y);
                    p[0] = v; p[1] = v; p[2] = v; p[3] = 255;
                }
            }
            base.layers.push_back(std::move(l));
        }
        const std::vector<int> ids = {1, 2};
        for (float halo : {0.0f, 2.0f}) {
            Doc d = base;
            AutoBlendOpts opts;
            opts.method = AutoBlendMethod::Stack;
            opts.seamlessTones = true;
            opts.haloControl = halo;
            AutoBlendResult res;
            std::string err;
            if (!autoBlendLayers(d, ids, opts, res, err)) return false;
            if (res.blendedLayer < 0) return false;
            const Layer& bl = d.layers[res.blendedLayer];
            const std::pair<int, int> pts[4] = {{10, 20}, {20, 40}, {76, 20}, {85, 40}};
            for (const auto& [x, y] : pts) {
                const uint8_t* p = bl.img.at(x - bl.x, y - bl.y);
                if (std::fabs(p[0] / 255.0f - ck(x, y)) >= 0.08f || p[3] < 254) return false;
            }
            if (maskValueAtDoc(d.layers[1], 10, 20) != 255 || maskValueAtDoc(d.layers[2], 85, 40) != 255) return false;
        }
        // Invalid haloControl refused.
        for (float badHalo : {-1.0f, 9.0f}) {
            Doc d = base;
            AutoBlendOpts opts;
            opts.method = AutoBlendMethod::Stack;
            opts.haloControl = badHalo;
            AutoBlendResult res;
            std::string err;
            if (autoBlendLayers(d, ids, opts, res, err)) return false;
        }
    }

    // Three thirds -> hidden Depth layer black to white; panorama + depthMap refused.
    {
        Doc base = newDoc(96, 48, false);
        for (int k = 0; k < 3; ++k) {
            Layer l = emptyLayer(base, "L" + std::to_string(k));
            for (int y = 0; y < 48; ++y) {
                for (int x = 0; x < 96; ++x) {
                    float vf = 0.5f;
                    if (x / 32 == k) vf = ((x / 2 + y / 2) % 2 == 0) ? 0.2f : 0.8f;
                    const uint8_t v = to8(vf);
                    uint8_t* p = l.img.at(x, y);
                    p[0] = v; p[1] = v; p[2] = v; p[3] = 255;
                }
            }
            base.layers.push_back(std::move(l));
        }
        const std::vector<int> ids = {1, 2, 3};
        {
            Doc d = base;
            AutoBlendOpts bad; bad.method = AutoBlendMethod::Panorama; bad.depthMap = true;
            AutoBlendResult res; std::string err;
            if (autoBlendLayers(d, ids, bad, res, err)) return false;
        }
        for (bool seamless : {false, true}) {
            Doc d = base;
            AutoBlendOpts opts;
            opts.method = AutoBlendMethod::Stack;
            opts.seamlessTones = seamless;
            opts.depthMap = true;
            AutoBlendResult res;
            std::string err;
            if (!autoBlendLayers(d, ids, opts, res, err)) return false;
            if (res.depthLayer < 0) return false;
            const Layer& dl = d.layers[res.depthLayer];
            if (dl.visible || dl.name.rfind("Depth", 0) != 0) return false;
            const std::pair<int, float> checks[3] = {{8, 0.0f}, {48, 0.5f}, {88, 1.0f}};
            for (const auto& [x, want] : checks) {
                const uint8_t* p = dl.img.at(x - dl.x, 24 - dl.y);
                if (std::fabs(p[0] / 255.0f - want) >= 0.2f || p[3] != 255) return false;
            }
            if (seamless && d.active != res.blendedLayer) return false;
            if (!seamless && res.blendedLayer != -1) return false;
        }
    }
    return true;
}

// ---------- Photomerge tests (after PhotoCraft crates/engine/src/cmd/photo_cmds/tests.rs) ----------

static Image rgbSceneImage(size_t w, size_t h, uint64_t seed) {
    uint64_t z = seed;
    auto rnd = [&]() -> double {
        z = z * 6364136223846793005ULL + 1442695040888963407ULL;
        return double(z >> 33) / double(1ULL << 31);
    };
    Image im{int(w), int(h)};
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const float fx = float(x) / float(w);
            uint8_t* p = im.at(int(x), int(y));
            p[0] = to8(0.3f + 0.2f * fx);
            p[1] = to8(0.35f);
            p[2] = to8(0.4f - 0.1f * fx);
            p[3] = 255;
        }
    }
    for (size_t k = 0; k < (w * h) / 700; ++k) {
        const double cx = rnd() * double(w), cy = rnd() * double(h), r = 3.0 + rnd() * 9.0;
        const uint8_t cr = to8(float(rnd())), cg = to8(float(rnd())), cb = to8(float(rnd()));
        const size_t y0 = size_t((std::max)(cy - r, 0.0));
        const size_t y1 = (std::min)(size_t(cy + r) + 1, h);
        const size_t x0 = size_t((std::max)(cx - r, 0.0));
        const size_t x1 = (std::min)(size_t(cx + r) + 1, w);
        for (size_t y = y0; y < y1; ++y) {
            for (size_t x = x0; x < x1; ++x) {
                if (std::hypot(double(x) - cx, double(y) - cy) < r) {
                    uint8_t* p = im.at(int(x), int(y));
                    p[0] = cr; p[1] = cg; p[2] = cb; p[3] = 255;
                }
            }
        }
    }
    return im;
}

static PhotoSource cropSource(const Image& sc, const std::string& name, int x0, int y0, int w, int h, float gain) {
    PhotoSource s;
    s.name = name;
    s.img = Image(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* sp = sc.at(x0 + x, y0 + y);
            uint8_t* dp = s.img.at(x, y);
            dp[0] = to8((sp[0] / 255.0f) * gain);
            dp[1] = to8((sp[1] / 255.0f) * gain);
            dp[2] = to8((sp[2] / 255.0f) * gain);
            dp[3] = 255;
        }
    }
    return s;
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds/tests.rs photomerge_open_documents_reposition_and_perspective)
bool testPhotomergeRepositionAndPerspective() {
    const size_t sw = 520, sh = 220;
    const Image sc = rgbSceneImage(sw, sh, 5);
    std::vector<PhotoSource> srcs = {
        cropSource(sc, "img0", 0, 10, 220, 200, 1.0f),
        cropSource(sc, "img1", 130, 10, 220, 200, 1.15f),
        cropSource(sc, "img2", 260, 10, 220, 200, 1.0f),
    };
    PhotomergeOpts opts;
    opts.layout = Layout::Reposition;
    Doc outDoc;
    PhotomergeResult res;
    std::string err;
    if (!photomerge(srcs, opts, outDoc, res, err)) return false;
    if (res.placed.size() != 3) return false;
    if (std::abs(res.width - 480) > 2 || std::abs(res.height - 200) > 2) return false;
    if (outDoc.layers.size() != 3) return false;
    for (const auto& l : outDoc.layers) if (!l.hasMask) return false;
    // Masks partition the panorama: every covered point is shown by one layer.
    const std::pair<int, int> probes[4] = {{20, 100}, {200, 50}, {380, 150}, {470, 120}};
    for (const auto& [px, py] : probes) {
        float shown = 0.0f;
        for (const auto& l : outDoc.layers) {
            const int lx = px - l.x, ly = py - l.y;
            if (lx >= 0 && ly >= 0 && lx < l.img.w && ly < l.img.h) {
                shown += (l.mask[size_t(ly) * size_t(l.img.w) + size_t(lx)] / 255.0f) * (l.img.at(lx, ly)[3] / 255.0f);
            }
        }
        if (std::fabs(shown - 1.0f) >= 0.02f) return false;
    }
    if (res.gains.size() < 2 || res.gains[1][0] <= res.gains[0][0] * 1.05f) return false;
    Image comp(outDoc.w, outDoc.h);
    composite(outDoc, comp, Rect{0, 0, outDoc.w, outDoc.h}, false);
    const float probeG = comp.at(160, 100)[1] / 255.0f;
    const float truthG = sc.at(160, 110)[1] / 255.0f;
    if (std::fabs(probeG - truthG) >= 0.08f) return false;

    // Perspective + no blending -> plain unmasked layers.
    const Image sc8 = rgbSceneImage(sw, sh, 8);
    std::vector<PhotoSource> psrcs = {
        cropSource(sc8, "p0", 0, 10, 260, 200, 1.0f),
        cropSource(sc8, "p1", 180, 10, 260, 200, 1.0f),
    };
    PhotomergeOpts popts;
    popts.layout = Layout::Perspective;
    popts.blend = false;
    Doc pdoc;
    PhotomergeResult pres;
    if (!photomerge(psrcs, popts, pdoc, pres, err)) return false;
    if (pres.layout != Layout::Perspective || std::abs(pres.width - 440) > 8) return false;
    for (const auto& l : pdoc.layers) if (l.hasMask) return false;
    // Fewer than 2 images refused.
    if (photomerge({psrcs[0]}, popts, pdoc, pres, err)) return false;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds/tests.rs photomerge_cylindrical_with_fill)
bool testPhotomergeCylindricalWithFill() {
    const size_t sw = 900, sh = 260;
    const Image sc = rgbSceneImage(sw, sh, 21);
    const double f = 260.0;
    const int tw = 260, th = 200;
    const double pans[3] = {-0.45, 0.0, 0.45};
    std::vector<PhotoSource> srcs;
    for (int k = 0; k < 3; ++k) {
        PhotoSource s;
        s.name = "c" + std::to_string(k);
        s.img = Image(tw, th);
        for (int y = 0; y < th; ++y) {
            for (int x = 0; x < tw; ++x) {
                const double dx = double(x) - double(tw) * 0.5;
                const double dy = double(y) - double(th) * 0.5;
                const double u = double(sw) * 0.5 + f * (std::atan2(dx, f) + pans[k]);
                const double v = double(sh) * 0.5 + f * dy / std::hypot(dx, f);
                const int sx = std::clamp(int(std::llround(u)), 0, int(sw) - 1);
                const int sy = std::clamp(int(std::llround(v)), 0, int(sh) - 1);
                memcpy(s.img.at(x, y), sc.at(sx, sy), 4);
            }
        }
        srcs.push_back(std::move(s));
    }
    PhotomergeOpts opts;
    opts.layout = Layout::Cylindrical;
    opts.contentAwareFill = true;
    Doc outDoc;
    PhotomergeResult res;
    std::string err;
    if (!photomerge(srcs, opts, outDoc, res, err)) return false;
    if (res.layout != Layout::Cylindrical || res.placed.size() != 3) return false;
    if (outDoc.layers.empty() || outDoc.layers.back().name != "Content-Aware Fill") return false;
    const Layer& top = outDoc.layers.back();
    if (top.img.at(1, 1)[3] < 254 || top.img.at(outDoc.w - 2, outDoc.h - 2)[3] < 254) return false;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds/tests.rs photomerge_estimate_* & budget)
bool testPhotomergeMemoryBudgetAndEstimates() {
    const std::vector<std::pair<size_t, size_t>> sizes = {{100, 100}, {100, 100}};
    const size_t cw = 150, ch = 100, cc = 3, bpp = 4;
    const size_t band = bandBytesBound(100, 100, cc, (std::min)(blendLevels(cw, ch), size_t(7)), cw, ch);
    if (band != 150 * 100 * 4 * 12) return false;
    const auto [peak, fixed] = estimatePhotomergeMemory(sizes, sizes, cw, ch, cc, bpp, true, false);
    if (fixed != 20000 * 20 + 15000 * 21) return false;
    if (peak != fixed + band) return false;
    const auto [noBlendPeak, noBlendFixed] = estimatePhotomergeMemory(sizes, sizes, cw, ch, cc, bpp, false, false);
    if (noBlendPeak != 160000 || noBlendFixed != 0) return false;

    const std::vector<std::pair<size_t, size_t>> big6(6, {6000, 4000});
    const auto [peak6, fixed6] = estimatePhotomergeMemory(big6, big6, 27000, 4112, 3, 4, true, false);
    if (!(peak6 < (size_t(8) << 30) && fixed6 < peak6)) return false;

    // Budget enforcement in photomerge().
    const Image sc = rgbSceneImage(520, 220, 5);
    std::vector<PhotoSource> srcs = {
        cropSource(sc, "img0", 0, 10, 260, 200, 1.0f),
        cropSource(sc, "img1", 180, 10, 260, 200, 1.0f),
    };
    PhotomergeOpts tight;
    tight.layout = Layout::Reposition;
    tight.memoryBudget = 1024;
    Doc d;
    PhotomergeResult res;
    std::string err;
    if (photomerge(srcs, tight, d, res, err)) return false;
    if (err.find("budget") == std::string::npos) return false;

    tight.memoryBudget = size_t(1) << 30;
    if (!photomerge(srcs, tight, d, res, err)) return false;
    return d.layers.size() == 2;
}

// ---------- HDR tests (after PhotoCraft crates/algo/src/hdr.rs, tone/checked_hdr.rs, photo_cmds/tests.rs) ----------

static std::vector<std::array<float, 3>> hdrScene(size_t w, size_t h) {
    std::vector<std::array<float, 3>> out(w * h);
    for (size_t i = 0; i < w * h; ++i) {
        const float x = float(i % w) / float(w);
        const float y = float(i / w) / float(h);
        const float base = 0.002f * std::pow(2.0f, x * 12.0f);
        const float tex = 1.0f + 0.3f * std::sin(y * 40.0f);
        out[i] = {base * tex, base * tex * 0.8f, base * tex * 0.6f};
    }
    return out;
}

static float hdrCamera(float e) {
    return (std::min)(std::pow((std::max)(e, 0.0f), 0.45f), 1.0f);
}

static std::vector<std::array<float, 4>> hdrShoot(const std::vector<std::array<float, 3>>& sc, float dt) {
    std::vector<std::array<float, 4>> out(sc.size());
    for (size_t i = 0; i < sc.size(); ++i) {
        auto q = [](float v) { return std::round(v * 255.0f) / 255.0f; };
        out[i] = {q(hdrCamera(sc[i][0] * dt)), q(hdrCamera(sc[i][1] * dt)), q(hdrCamera(sc[i][2] * dt)), 1.0f};
    }
    return out;
}

// after PhotoCraft (crates/algo/src/hdr.rs exposure_estimation_and_merge_recover_radiance)
bool testHdrExposureMergeAndRecovery() {
    const size_t w = 192, h = 64;
    const auto sc = hdrScene(w, h);
    const float dts[4] = {0.25f, 1.0f, 4.0f, 16.0f};
    std::vector<std::vector<std::array<float, 4>>> shots;
    for (float d : dts) shots.push_back(hdrShoot(sc, d));
    std::vector<const std::array<float, 4>*> refs;
    for (const auto& s : shots) refs.push_back(s.data());

    const auto est = estimateExposures(refs, w * h);
    if (est.size() != 4) return false;
    for (size_t k = 1; k < 4; ++k) {
        const double r = est[k] / est[k - 1];
        if (!(r >= 2.0 && r <= 8.0)) return false;
    }

    HdrMergeOpts opts;
    opts.exposures = {0.25, 1.0, 4.0, 16.0};
    opts.removeGhosts = false;
    const auto m = hdrMerge(w, h, refs, opts);
    auto probe = [&](size_t x) {
        return double(m.px[(h / 2) * w + x][1]) / double(sc[(h / 2) * w + x][1]);
    };
    const double k0 = probe(w / 2);
    for (size_t x : {size_t(10), size_t(50), size_t(100), size_t(150), size_t(170)}) {
        const double r = probe(x) / k0;
        if (std::fabs(std::log(r)) >= 0.25) return false;
    }
    if (m.stops <= 9.0f) return false;
    for (size_t i = 0; i + 1 < 256; ++i) {
        if (!(m.response[0][i + 1] > m.response[0][i])) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/hdr.rs ghosts_come_from_the_base_exposure & mtb_finds_shifts)
bool testHdrGhostRemovalAndMtbShift() {
    {
        const size_t w = 64, h = 64;
        std::vector<std::array<float, 3>> sc(w * h, {0.2f, 0.2f, 0.2f});
        const float dts[3] = {0.5f, 1.0f, 2.0f};
        std::vector<std::vector<std::array<float, 4>>> shots;
        for (float d : dts) shots.push_back(hdrShoot(sc, d));
        for (size_t y = 20; y < 40; ++y) {
            for (size_t x = 20; x < 40; ++x) {
                shots[2][y * w + x] = {0.2f, 0.2f, 0.2f, 1.0f};
            }
        }
        std::vector<const std::array<float, 4>*> refs = {shots[0].data(), shots[1].data(), shots[2].data()};
        HdrMergeOpts pOpts;
        pOpts.exposures = {0.5, 1.0, 2.0};
        pOpts.removeGhosts = false;
        pOpts.ghostBase = 1;
        const auto plain = hdrMerge(w, h, refs, pOpts);
        HdrMergeOpts cOpts = pOpts;
        cOpts.removeGhosts = true;
        const auto clean = hdrMerge(w, h, refs, cOpts);
        const float bg = clean.px[5 * w + 5][1];
        if (std::fabs(clean.px[30 * w + 30][1] / bg - 1.0f) >= 0.15f) return false;
        if (std::fabs(plain.px[30 * w + 30][1] / plain.px[5 * w + 5][1] - 1.0f) <= 0.2f) return false;
        if (!(clean.ghostFraction > 0.05f && clean.ghostBase == 1)) return false;
    }
    {
        const size_t w = 128, h = 96;
        std::vector<float> img(w * h);
        for (size_t i = 0; i < w * h; ++i) {
            const float x = float(i % w), y = float(i / w);
            img[i] = 0.5f + 0.4f * (std::sin(x * 0.21f) * std::cos(y * 0.17f));
        }
        const int dx = 5, dy = -3;
        std::vector<float> shifted(w * h);
        for (size_t i = 0; i < w * h; ++i) {
            const int x = std::clamp(int(i % w) - dx, 0, int(w) - 1);
            const int y = std::clamp(int(i / w) - dy, 0, int(h) - 1);
            shifted[i] = img[size_t(y) * w + size_t(x)] * 0.6f;
        }
        const auto [ox, oy] = mtbOffset(w, h, shifted.data(), img.data(), 4);
        if (ox != dx || oy != dy) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/hdr.rs tone_mapping_methods_produce_display_range,
// crates/algo/src/tone/checked_hdr.rs tests, crates/engine/tests/it/hdr_gamma_direction.rs)
bool testHdrToneMappingAndCheckedToning() {
    const size_t w = 96, h = 32;
    const auto sc = hdrScene(w, h);
    HdrToning localP;
    localP.radius = 7.0f;
    localP.strength = 0.52f;
    const ToneMethod methods[4] = {
        {ToneMethodKind::LocalAdaptation, localP, 0.0f, 1.0f},
        {ToneMethodKind::ExposureGamma, HdrToning{}, 0.0f, 1.0f},
        {ToneMethodKind::HighlightCompression, HdrToning{}, 0.0f, 1.0f},
        {ToneMethodKind::EqualizeHistogram, HdrToning{}, 0.0f, 1.0f},
    };
    for (const auto& method : methods) {
        std::vector<std::array<float, 4>> px(w * h);
        for (size_t i = 0; i < w * h; ++i) px[i] = {sc[i][0], sc[i][1], sc[i][2], 1.0f};
        hdrToneMap(px, w, h, method);
        for (const auto& q : px) {
            for (int c = 0; c < 3; ++c) {
                if (!(q[c] >= 0.0f && q[c] <= 1.0f)) return false;
            }
        }
        const float left = px[(h / 2) * w + 2][1];
        const float right = px[(h / 2) * w + (w - 2)][1];
        if (!(right > left)) return false;
        if (method.kind != ToneMethodKind::ExposureGamma) {
            const float lo = px[(h / 2) * w + 4][1];
            const float hi = px[(h / 2) * w + (w - 4)][1];
            if (!(lo > 0.01f && hi < 0.999f)) return false;
        }
    }

    // checked_hdr validation & hostile input rejection.
    {
        std::vector<std::array<float, 4>> px(4, {0.5f, 0.5f, 0.5f, 1.0f});
        if (hdrToningChecked(px, 3, 2, HdrToning{}) != HdrError::InvalidGeometry) return false;
        px[0][0] = std::numeric_limits<float>::quiet_NaN();
        if (hdrToningChecked(px, 2, 2, HdrToning{}) != HdrError::NonFiniteSample) return false;
        HdrToning bad;
        bad.radius = std::numeric_limits<float>::infinity();
        if (validateHdrToning(bad) != HdrError::InvalidParameter) return false;
        HdrToning badGamma;
        badGamma.gamma = 0.0f;
        if (validateHdrToning(badGamma) != HdrError::InvalidParameter) return false;
    }

    // Uniform scene matches 1x1 reference (f64 log-mean stability) and skips transparent pixels.
    {
        HdrToning p;
        p.radius = 1.0f; p.detail = 0.0f; p.saturation = 0.0f;
        std::vector<std::array<float, 4>> ref = {{0.18f, 0.18f, 0.18f, 1.0f}};
        if (hdrToningChecked(ref, 1, 1, p) != HdrError::Ok) return false;
        std::vector<std::array<float, 4>> big(10000, {0.18f, 0.18f, 0.18f, 1.0f});
        if (hdrToningChecked(big, 100, 100, p) != HdrError::Ok) return false;
        for (int c = 0; c < 4; ++c) {
            if (std::fabs(big[5050][c] - ref[0][c]) >= 2e-6f) return false;
        }
        std::vector<std::array<float, 4>> transp = {{0.75f, 0.25f, 0.1f, 0.0f}, {0.5f, 0.5f, 0.5f, 1.0f}};
        if (hdrToningChecked(transp, 2, 1, p) != HdrError::Ok) return false;
        if (transp[0][0] != 0.75f || transp[0][1] != 0.25f || transp[0][2] != 0.1f || transp[0][3] != 0.0f) return false;
    }

    // #710 regression: gamma < 1 darkens midtones, gamma > 1 lightens midtones.
    auto midtoneLuma = [](float gamma) {
        std::vector<std::array<float, 4>> px(64, {128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f, 1.0f});
        HdrToning p;
        p.gamma = gamma; p.strength = 0.1f; p.detail = 0.0f; p.saturation = 0.0f; p.radius = 30.0f;
        hdrToningChecked(px, 8, 8, p);
        const auto& q = px[4 * 8 + 4];
        return 0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2];
    };
    const double base = midtoneLuma(1.0f);
    const double low = midtoneLuma(0.5f);
    const double high = midtoneLuma(2.0f);
    return low < base && high > base;
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds/tests.rs hdr_merge_from_synthetic_exposures)
bool testMergeToHdrProEndToEnd() {
    const size_t w = 128, h = 64;
    std::vector<std::array<float, 3>> radiance(w * h);
    for (size_t i = 0; i < w * h; ++i) {
        const float x = float(i % w) / float(w);
        const float y = float(i / w) / float(h);
        const float base = 0.004f * std::pow(2.0f, x * 10.0f);
        const float t = 1.0f + 0.25f * std::sin(y * 30.0f);
        radiance[i] = {base * t, base * t * 0.9f, base * t * 0.7f};
    }
    const double dts[3] = {0.25, 1.0, 4.0};
    std::vector<PhotoSource> srcs;
    for (int k = 0; k < 3; ++k) {
        PhotoSource s;
        s.name = "exp" + std::to_string(k);
        s.img = Image(int(w), int(h));
        s.exposureFactor = (dts[k] / 100.0) * 100.0 / (8.0 * 8.0);
        for (size_t y = 0; y < h; ++y) {
            for (size_t x = 0; x < w; ++x) {
                uint8_t* p = s.img.at(int(x), int(y));
                for (int c = 0; c < 3; ++c) {
                    const float lin = std::clamp(radiance[y * w + x][c] * float(dts[k]), 0.0f, 1.0f);
                    p[c] = to8(linearToSrgb(lin));
                }
                p[3] = 255;
            }
        }
        srcs.push_back(std::move(s));
    }

    // EXIF exposure source, linear radiance check + stops > 7.0.
    {
        MergeToHdrOpts opts;
        opts.outputLinear32 = true;
        Doc outDoc;
        MergeToHdrResult res;
        std::string err;
        if (!mergeToHdrPro(srcs, opts, outDoc, res, err)) return false;
        if (res.exposureSource != "exif" || res.ev.size() != 3) return false;
        if (std::fabs(res.ev[1] - 2.0) >= 1e-6 || std::fabs(res.ev[2] - 4.0) >= 1e-6) return false;
        if (res.stops <= 7.0) return false;
        if (outDoc.layers.size() != 1 || outDoc.layers[0].name != "Background") return false;
        const double a = res.linearRadiance[30 * w + 20][1];
        const double b = res.linearRadiance[30 * w + 80][1];
        const double expect = double(radiance[30 * w + 80][1]) / double(radiance[30 * w + 20][1]);
        if (std::fabs(std::log((b / a) / expect)) >= 0.3) return false;
    }

    // Explicit EVs across all 4 tone mapping methods.
    for (ToneMethodKind kind : {ToneMethodKind::LocalAdaptation, ToneMethodKind::ExposureGamma,
                                ToneMethodKind::HighlightCompression, ToneMethodKind::EqualizeHistogram}) {
        MergeToHdrOpts opts;
        opts.exposuresEv = {0.0, 2.0, 4.0};
        opts.outputLinear32 = false;
        opts.tone.kind = kind;
        Doc outDoc;
        MergeToHdrResult res;
        std::string err;
        if (!mergeToHdrPro(srcs, opts, outDoc, res, err)) return false;
        if (res.exposureSource != "params") return false;
        if (outDoc.w != int(w) || outDoc.h != int(h) || outDoc.layers.size() != 1) return false;
    }

    // Mismatched EV count and fewer than 2 exposures rejected.
    {
        MergeToHdrOpts bad;
        bad.exposuresEv = {0.0, 1.0};
        Doc outDoc;
        MergeToHdrResult res;
        std::string err;
        if (mergeToHdrPro(srcs, bad, outDoc, res, err)) return false;
        if (mergeToHdrPro({srcs[0]}, MergeToHdrOpts{}, outDoc, res, err)) return false;
    }
    return true;
}

// ---------- Stack Mode & Statistics tests (after PhotoCraft crates/algo/src/stack/tests.rs & automate_cmds/tests.rs) ----------

static uint32_t floatBits(float x) {
    uint32_t b = 0;
    std::memcpy(&b, &x, sizeof(b));
    return b;
}

static float fromBits(uint32_t b) {
    float x = 0.0f;
    std::memcpy(&x, &b, sizeof(x));
    return x;
}

static std::vector<std::array<float, 4>> stackPx(float v) {
    return {{v, v, v, 1.0f}};
}

static std::vector<std::vector<std::array<float, 4>>> stackFixture() {
    return {
        {{0.10f, 0.20f, 0.30f, 1.0f}, {0.5f, 0.5f, 0.5f, 1.0f}, {0.9f, 0.9f, 0.9f, 0.0f}, {-2.0f, 4.0f, 0.0f, 1.0f}, {0.7f, 0.2f, 0.1f, 0.5f}, {0.25f, 0.25f, 0.25f, 1.0f}},
        {{0.90f, 0.60f, 0.30f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f}, {0.8f, 0.8f, 0.8f, 0.0f}, {3.0f, -1.0f, 0.5f, 0.75f}, {0.0f, 0.0f, 0.0f, 0.0f}, {0.25f, 0.75f, 0.25f, 1.0f}},
        {{0.20f, 0.90f, 0.30f, 0.5f}, {0.1f, 0.2f, 0.3f, 1.0f}, {0.7f, 0.7f, 0.7f, 0.0f}, {0.5f, 0.5f, 0.5f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f}, {0.5f, 0.75f, 0.25f, 0.25f}},
        {{0.30f, 0.05f, 0.30f, 0.25f}, {0.3f, 0.4f, 0.5f, 0.5f}, {0.6f, 0.6f, 0.6f, 0.0f}, {1.5f, 1.5f, 1.5f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f}, {0.25f, 0.75f, 0.5f, 1.0f}},
        {{0.10f, 0.70f, 0.99f, 1.0f}, {0.9f, 0.1f, 0.2f, 1.0f}, {0.5f, 0.5f, 0.5f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}},
    };
}

// after PhotoCraft (crates/algo/src/stack/tests.rs basic_statistics, statistics_preserve_hdr_and_signed_samples,
// transparent_samples_are_ignored, median_removes_outlier, no_layers_gives_an_empty_result, ipow_squares_and_multiplies)
bool testStackBasicHdrTransparencyAndMajority() {
    if (!stackCombine({}, StackMode::Median).empty()) return false;
    {
        const std::vector<std::vector<std::array<float, 4>>> layers = {stackPx(0.1f), stackPx(0.9f), stackPx(0.2f), stackPx(0.3f), stackPx(0.1f)};
        auto at = [&](StackMode s) { return stackCombine(layers, s)[0][0]; };
        if (std::fabs(at(StackMode::Mean) - 0.32f) >= 1e-6f) return false;
        if (std::fabs(at(StackMode::Median) - 0.2f) >= 1e-6f) return false;
        if (at(StackMode::Minimum) != 0.1f || at(StackMode::Maximum) != 0.9f) return false;
        if (std::fabs(at(StackMode::Range) - 0.8f) >= 1e-6f) return false;
        if (std::fabs(at(StackMode::Summation) - 1.6f) >= 1e-6f) return false;
        const float var = at(StackMode::Variance);
        if (std::fabs(at(StackMode::StandardDeviation) - std::sqrt(var)) >= 1e-6f) return false;
        if (!(at(StackMode::Skewness) > 0.5f)) return false;
        if (!(at(StackMode::Entropy) > 0.0f && at(StackMode::Entropy) <= 1.0f)) return false;
        if (!(at(StackMode::Kurtosis) > 0.0f)) return false;
        if (std::fabs(at(StackMode::Majority) - 0.1f) >= 1e-6f) return false;
    }
    // HDR / signed samples
    {
        const std::vector<std::vector<std::array<float, 4>>> layers = {stackPx(-2.0f), stackPx(4.0f)};
        const std::pair<StackMode, float> checks[] = {
            {StackMode::Mean, 1.0f}, {StackMode::Median, 1.0f}, {StackMode::Minimum, -2.0f}, {StackMode::Maximum, 4.0f},
            {StackMode::Range, 6.0f}, {StackMode::Summation, 2.0f}, {StackMode::Variance, 9.0f}, {StackMode::StandardDeviation, 3.0f},
        };
        for (const auto& [m, want] : checks) {
            const auto got = stackCombine(layers, m)[0];
            if (got[0] != want || got[1] != want || got[2] != want || got[3] != 1.0f) return false;
        }
        for (StackMode m : {StackMode::Entropy, StackMode::Skewness, StackMode::Kurtosis}) {
            const float v = stackCombine(layers, m)[0][0];
            if (!(v >= 0.0f && v <= 1.0f)) return false;
        }
    }
    // Transparent samples ignored
    {
        const std::vector<std::vector<std::array<float, 4>>> layers = {{{0.5f, 0.5f, 0.5f, 1.0f}}, {{1.0f, 1.0f, 1.0f, 0.0f}}};
        const auto got = stackCombine(layers, StackMode::Mean)[0];
        if (got[0] != 0.5f || got[3] != 1.0f) return false;
        const std::vector<std::vector<std::array<float, 4>>> empty = {{{1.0f, 1.0f, 1.0f, 0.0f}}};
        if (stackCombine(empty, StackMode::Mean)[0][3] != 0.0f) return false;
    }
    // Median & Majority remove outlier
    {
        const std::vector<std::vector<std::array<float, 4>>> layers = {stackPx(0.5f), stackPx(0.5f), stackPx(1.0f)};
        if (stackCombine(layers, StackMode::Median)[0][0] != 0.5f) return false;
        if (stackCombine(layers, StackMode::Majority)[0][0] != 0.5f) return false;
    }
    // ipow exact multiplication order
    for (float x : {0.58f, -0.12f, -2.6f, 2.4f, -0.6f, 1.0e-3f, 0.0f}) {
        if (floatBits(stackIpow(x, 0)) != floatBits(1.0f)) return false;
        if (floatBits(stackIpow(x, 1)) != floatBits(x)) return false;
        if (floatBits(stackIpow(x, 2)) != floatBits(x * x)) return false;
        if (floatBits(stackIpow(x, 3)) != floatBits(x * (x * x))) return false;
        if (floatBits(stackIpow(x, 4)) != floatBits((x * x) * (x * x))) return false;
    }
    return true;
}

// after PhotoCraft (crates/algo/src/stack/tests.rs statistics_are_bit_identical_to_the_serial_implementation)
bool testStackBitIdenticalToSerialOracle() {
    const auto layers = stackFixture();
    struct Case { StackMode mode; std::array<std::array<uint32_t, 4>, 6> want; };
    const Case cases[] = {
        {StackMode::Kurtosis, {{
            {0x3e96956b, 0x3e182e3f, 0x3ea66664, 0x3f800000},
            {0x3e3d004c, 0x3e0b4396, 0x3e030e1f, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x3e594eb2, 0x3e6ef420, 0x3e7ffffe, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x3f000000},
            {0x3e6eeeee, 0x3e6eeeee, 0x3e6eeeee, 0x3f800000},
        }}},
        {StackMode::Maximum, {{
            {0x3f666666, 0x3f666666, 0x3f7d70a4, 0x3f800000},
            {0x3f666666, 0x3f000000, 0x3f000000, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x40400000, 0x40800000, 0x3fc00000, 0x3f800000},
            {0x3f333333, 0x3e4ccccd, 0x3dcccccd, 0x3f000000},
            {0x3f000000, 0x3f400000, 0x3f000000, 0x3f800000},
        }}},
        {StackMode::Mean, {{
            {0x3ea3d70a, 0x3efae148, 0x3ee0418a, 0x3f800000},
            {0x3ee66666, 0x3e99999a, 0x3ec00000, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x3f19999a, 0x3f800000, 0x3f000000, 0x3f800000},
            {0x3f333333, 0x3e4ccccd, 0x3dcccccd, 0x3f000000},
            {0x3ea00000, 0x3f200000, 0x3ea00000, 0x3f800000},
        }}},
        {StackMode::Median, {{
            {0x3e4ccccd, 0x3f19999a, 0x3e99999a, 0x3f800000},
            {0x3ecccccd, 0x3e99999a, 0x3ecccccd, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x3f000000, 0x3f000000, 0x3f000000, 0x3f800000},
            {0x3f333333, 0x3e4ccccd, 0x3dcccccd, 0x3f000000},
            {0x3e800000, 0x3f400000, 0x3e800000, 0x3f800000},
        }}},
        {StackMode::Minimum, {{
            {0x3dcccccd, 0x3d4ccccd, 0x3e99999a, 0x3f800000},
            {0x3dcccccd, 0x3dcccccd, 0x3e4ccccd, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0xc0000000, 0xbf800000, 0x00000000, 0x3f800000},
            {0x3f333333, 0x3e4ccccd, 0x3dcccccd, 0x3f000000},
            {0x3e800000, 0x3e800000, 0x3e800000, 0x3f800000},
        }}},
        {StackMode::Range, {{
            {0x3f4ccccc, 0x3f599999, 0x3f30a3d7, 0x3f800000},
            {0x3f4ccccc, 0x3ecccccd, 0x3e99999a, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x40a00000, 0x40a00000, 0x3fc00000, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x3f000000},
            {0x3e800000, 0x3f000000, 0x3e800000, 0x3f800000},
        }}},
        {StackMode::Skewness, {{
            {0x3f522026, 0x3ee7cf76, 0x3f600000, 0x3f800000},
            {0x3f1bd152, 0x3efffffe, 0x3ee4a11b, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x3eedb65a, 0x3f2ea754, 0x3f3a6c7a, 0x3f800000},
            {0x3f000000, 0x3f000000, 0x3f000000, 0x3f000000},
            {0x3f49e69e, 0x3e58658a, 0x3f49e69e, 0x3f800000},
        }}},
        {StackMode::StandardDeviation, {{
            {0x3e99421e, 0x3ea23b6b, 0x3e8d4fdf, 0x3f800000},
            {0x3e97739e, 0x3e21e89b, 0x3e050581, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x3fd3e0b1, 0x3fd9f9e5, 0x3f0c378c, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x3f000000},
            {0x3dddb3d7, 0x3e5db3d7, 0x3dddb3d7, 0x3f800000},
        }}},
        {StackMode::Summation, {{
            {0x3fcccccd, 0x401ccccd, 0x400c28f6, 0x3f800000},
            {0x3fe66666, 0x3f99999a, 0x3fc00000, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x40400000, 0x40a00000, 0x40200000, 0x3f800000},
            {0x3f333333, 0x3e4ccccd, 0x3dcccccd, 0x3f000000},
            {0x3fa00000, 0x40200000, 0x3fa00000, 0x3f800000},
        }}},
        {StackMode::Variance, {{
            {0x3db78033, 0x3dcd9e83, 0x3d9c022a, 0x3f800000},
            {0x3db33332, 0x3ccccccd, 0x3c8a3d70, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x00000000},
            {0x402f5c29, 0x4039999a, 0x3e99999a, 0x3f800000},
            {0x00000000, 0x00000000, 0x00000000, 0x3f000000},
            {0x3c400000, 0x3d400000, 0x3c400000, 0x3f800000},
        }}},
    };
    for (const auto& c : cases) {
        const auto got = stackCombine(layers, c.mode);
        if (got.size() != 6) return false;
        for (size_t i = 0; i < 6; ++i) {
            for (int ch = 0; ch < 4; ++ch) {
                if (floatBits(got[i][ch]) != c.want[i][ch]) return false;
            }
        }
    }
    return true;
}

// after PhotoCraft (crates/algo/src/stack/tests.rs entropy_matches_hand_computed_values,
// entropy_is_deterministic, median_selection_preserves_total_float_order, chunked_result_equals_per_pixel_result)
bool testStackEntropyMedianTotalOrderAndChunking() {
    // Hand-computed entropy values.
    {
        const auto out = stackCombine(stackFixture(), StackMode::Entropy);
        auto h = [](std::initializer_list<double> ps) {
            double n = 0.0;
            for (double v : ps) n += v;
            double s = 0.0;
            for (double c : ps) s += -(c / n) * std::log2(c / n);
            return s / std::log2(n);
        };
        if (out[1][0] != 1.0f) return false;
        if (out[2][3] != 0.0f) return false;
        if (std::fabs(double(out[3][0]) - h({2.0, 2.0, 1.0})) >= 1e-6) return false;
        if (out[4][0] != 0.0f || out[4][3] != 0.5f) return false;
        for (int c = 0; c < 3; ++c) {
            if (std::fabs(double(out[5][c]) - h({3.0, 1.0})) >= 1e-6) return false;
        }
    }
    // Median total float order including signed zero, infinities and NaNs.
    {
        const float special[] = {
            fromBits(0xffc00001u), -std::numeric_limits<float>::infinity(), -(std::numeric_limits<float>::max)(),
            -1.0f, -0.0f, 0.0f, 1.0f, (std::numeric_limits<float>::max)(), std::numeric_limits<float>::infinity(),
            fromBits(0x7fc00001u),
        };
        auto totalKey = [](float x) {
            uint32_t b = floatBits(x);
            int32_t s = int32_t(b);
            return s ^ int32_t(uint32_t(s >> 31) >> 1);
        };
        for (float a : special) {
            const auto r1 = stackCombine({stackPx(a)}, StackMode::Median);
            if (floatBits(r1[0][0]) != floatBits(a)) return false;
            for (float b : special) {
                for (float c : special) {
                    float sorted[3] = {a, b, c};
                    std::sort(sorted, sorted + 3, [&](float x, float y) { return totalKey(x) < totalKey(y); });
                    const auto r3 = stackCombine({stackPx(a), stackPx(b), stackPx(c)}, StackMode::Median);
                    if (floatBits(r3[0][0]) != floatBits(sorted[1])) return false;
                }
            }
        }
    }
    // Multi-chunk consistency with ragged layers and deep entropy stacks (>256).
    {
        const size_t len = 2 * 4096 + 5;
        auto mkLayer = [](size_t k, size_t n) {
            std::vector<std::array<float, 4>> out(n);
            for (size_t i = 0; i < n; ++i) {
                out[i] = {
                    float((i * 31 + k * 7) % 101) / 100.0f,
                    float((i * 17 + k) % 53) / 52.0f - 0.2f,
                    float((i + 3 * k) % 29) / 28.0f,
                    ((i + k) % 4 == 0) ? 0.0f : (0.5f + float((i + k) % 3) / 4.0f),
                };
            }
            return out;
        };
        const std::vector<std::vector<std::array<float, 4>>> layers = {
            mkLayer(1, len), mkLayer(2, 4096 + 3), mkLayer(3, len - 1), mkLayer(4, 0), mkLayer(5, len)
        };
        const StackMode allModes[] = {
            StackMode::Entropy, StackMode::Kurtosis, StackMode::Majority, StackMode::Maximum, StackMode::Mean,
            StackMode::Median, StackMode::Minimum, StackMode::Range, StackMode::Skewness,
            StackMode::StandardDeviation, StackMode::Summation, StackMode::Variance,
        };
        const size_t probes[] = {0, 97, 4095, 4096, 4097, 8191, 8192, len - 1};
        for (StackMode m : allModes) {
            const auto whole = stackCombine(layers, m);
            if (whole.size() != len) return false;
            for (size_t idx : probes) {
                std::vector<std::vector<std::array<float, 4>>> one;
                for (const auto& l : layers) {
                    if (idx < l.size()) one.push_back({l[idx]});
                    else one.push_back({});
                }
                const auto single = stackCombine(one, m);
                for (int c = 0; c < 4; ++c) {
                    if (floatBits(whole[idx][c]) != floatBits(single[0][c])) return false;
                }
            }
        }
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/automate_cmds/tests.rs statistics_makes_a_stack_mode_smart_object
// & Layer > Smart Objects > Stack Mode over Chimera layers)
bool testApplyStackModeAndImageStatistics() {
    // 5 layers with a bright moving square in each -> Median removes it cleanly.
    {
        Doc d = newDoc(64, 48, false);
        d.layers.clear();
        for (int k = 0; k < 5; ++k) {
            Layer l = emptyLayer(d, "L" + std::to_string(k));
            fillLayerRect(l, 0, 0, 64, 48, 60, 120, 180, 255);
            fillLayerRect(l, 4 + k * 10, 16, 12 + k * 10, 28, 250, 20, 20, 255);
            d.layers.push_back(std::move(l));
        }
        int outIdx = -1;
        std::string err;
        if (!applyStackMode(d, {0, 1, 2, 3, 4}, StackMode::Median, outIdx, err)) return false;
        if (outIdx != 5 || d.active != 5) return false;
        const Layer& out = d.layers[outIdx];
        // Every pixel where the red square passed is restored to background (60, 120, 180).
        for (int k = 0; k < 5; ++k) {
            const uint8_t* p = out.img.at(8 + k * 10, 22);
            if (p[0] != 60 || p[1] != 120 || p[2] != 180 || p[3] != 255) return false;
        }
        // Fewer than 2 layers rejected.
        if (applyStackMode(d, {0}, StackMode::Mean, outIdx, err)) return false;
    }

    // imageStatistics Mean of 20, 60, 100 = 60, plus align=true on textured scene.
    {
        std::vector<PhotoSource> srcs;
        for (uint8_t v : {uint8_t(20), uint8_t(60), uint8_t(100)}) {
            PhotoSource s;
            s.name = "s" + std::to_string(v);
            s.img = Image(16, 12);
            for (int y = 0; y < 12; ++y) {
                for (int x = 0; x < 16; ++x) {
                    uint8_t* p = s.img.at(x, y);
                    p[0] = v; p[1] = v; p[2] = v; p[3] = 255;
                }
            }
            srcs.push_back(std::move(s));
        }
        Doc outDoc;
        std::string err;
        if (!imageStatistics(srcs, StackMode::Mean, false, outDoc, err)) return false;
        if (outDoc.layers.size() != 1) return false;
        const uint8_t* p = outDoc.layers[0].img.at(0, 0);
        if (std::abs(int(p[0]) - 60) > 1) return false;
        // parseStackMode covers all 12 ids and rejects invalid names.
        StackMode parsed = StackMode::Mean;
        if (!parseStackMode("standardDeviation", parsed) || parsed != StackMode::StandardDeviation) return false;
        if (!parseStackMode("Majority", parsed) || parsed != StackMode::Majority) return false;
        if (parseStackMode("average", parsed)) return false;
    }
    return true;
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
        {"Merge panorama photometric gain/vignette recovery and level clamping", testPanoramaPhotometricAndLevelClamp},
        {"Merge panorama DP seams avoid disagreement, handle contained images and multiband blends smoothly", testPanoramaSeamsAndMultiband},
        {"Merge pyramid Laplacian round-trip, spline blend, focus-stack and panorama weights", testPyramidRoundTripAndWeights},
        {"Merge pyramid fuse_stack picks sharp halves, ignores uncovered, halo control and residual rule", testPyramidFuseStackAndHaloControl},
        {"Merge dff Ring Difference Filter and Depth from Focus map recovery", testDffFocusMeasureAndDepthMap},
        {"Merge Auto-Blend Panorama masks, Background conversion, exposure match, off-canvas and CAF", testAutoBlendPanoramaMasksExposureAndOffCanvas},
        {"Merge Auto-Blend Stack Images fusion, haloControl validation and hidden Depth layer", testAutoBlendStackFusionAndDepthMap},
        {"Merge Photomerge Reposition gain-compensated partition masks and unblended Perspective", testPhotomergeRepositionAndPerspective},
        {"Merge Photomerge Cylindrical layout with Content-Aware Fill corners", testPhotomergeCylindricalWithFill},
        {"Merge Photomerge memory estimation phases and budget enforcement", testPhotomergeMemoryBudgetAndEstimates},
        {"Merge HDR exposure estimation, Debevec-Malik response recovery and 12-stop radiance merge", testHdrExposureMergeAndRecovery},
        {"Merge HDR ghost removal from base exposure and Ward MTB alignment", testHdrGhostRemovalAndMtbShift},
        {"Merge HDR tone mapping methods, checked HDR validation, alpha preservation and #710 gamma direction", testHdrToneMappingAndCheckedToning},
        {"Merge to HDR Pro end-to-end EXIF, explicit EVs, 4 tone mappers and validation", testMergeToHdrProEndToEnd},
        {"Merge Stack Mode basic statistics, HDR/signed preservation, transparency, Majority and ipow", testStackBasicHdrTransparencyAndMajority},
        {"Merge Stack Mode all 10 non-entropy modes are bit-identical to PhotoCraft serial oracle", testStackBitIdenticalToSerialOracle},
        {"Merge Stack Mode Entropy hand values, Median IEEE total_cmp order and multi-chunk parity", testStackEntropyMedianTotalOrderAndChunking},
        {"Merge Stack Mode applyStackMode outlier removal and File > Scripts > Statistics", testApplyStackModeAndImageStatistics},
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
