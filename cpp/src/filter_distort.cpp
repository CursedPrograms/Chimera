// Chimera - Distort filters ported from PhotoCraft (crates/algo/src/distort2.rs):
//   - Displace (horizontal/vertical displacement map, stretch/tile, wrap/repeat/transparent)
//   - Shear (non-uniform Catmull-Rom curve row shift, wrap/repeat/transparent)
//   - ZigZag (Pond Ripples, Out from Center, Around Center radial/angular ripples)
#include "filters.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

static const float DS_PI = 3.14159265358979323846f;
static const float DS_TAU = 6.28318530717958647692f;
static const float DISPLACE_PX = 128.0f;

template <class F> static void dsParallelRows(int h, const F& fn) {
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

static inline int wrapCoord(int x, int lo, int hi) {
    const int span = std::max(1, hi - lo);
    int r = (x - lo) % span;
    if (r < 0) r += span;
    return lo + r;
}

// Premultiplied bilinear sample with Edge::Wrap / Edge::Repeat / Edge::Transparent over box `b`.
static void sampleEdge(const Work& src, FxBox b, float sx, float sy, int undef, float out[4]) {
    const float fx = sx - 0.5f;
    const float fy = sy - 0.5f;
    const int x0 = (int)std::floor(fx);
    const int y0 = (int)std::floor(fy);
    const float ax = fx - (float)x0;
    const float ay = fy - (float)y0;
    const float wx[2] = {1.0f - ax, ax};
    const float wy[2] = {1.0f - ay, ay};
    const int bx0 = std::clamp(b.x0, 0, src.w - 1);
    const int by0 = std::clamp(b.y0, 0, src.h - 1);
    const int bx1 = std::clamp(b.x1, bx0 + 1, src.w);
    const int by1 = std::clamp(b.y1, by0 + 1, src.h);

    float acc[4] = {0, 0, 0, 0};
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            int px = x0 + i, py = y0 + j;
            const float wt = wx[i] * wy[j];
            if (undef == FX_UNDEF_WRAP) {
                px = wrapCoord(px, bx0, bx1);
                py = wrapCoord(py, by0, by1);
            } else if (undef == FX_UNDEF_REPEAT) {
                px = std::clamp(px, bx0, bx1 - 1);
                py = std::clamp(py, by0, by1 - 1);
            } else { // FX_UNDEF_TRANSPARENT
                if (px < bx0 || px >= bx1 || py < by0 || py >= by1) continue;
            }
            const float* q = &src.px[((size_t)py * src.w + px) * 4];
            const float a = q[3] * wt;
            acc[0] += q[0] * a;
            acc[1] += q[1] * a;
            acc[2] += q[2] * a;
            acc[3] += a;
        }
    }
    if (acc[3] > 1e-7f) {
        out[0] = std::clamp(acc[0] / acc[3], 0.0f, 1.0f);
        out[1] = std::clamp(acc[1] / acc[3], 0.0f, 1.0f);
        out[2] = std::clamp(acc[2] / acc[3], 0.0f, 1.0f);
    } else {
        out[0] = out[1] = out[2] = 0.0f;
    }
    out[3] = std::clamp(acc[3], 0.0f, 1.0f);
}

// Bilinear read of channel `c` of a displacement map (clamped).
// after PhotoCraft (crates/algo/src/distort2.rs map_sample)
static float mapSample(const float* map, int mw, int mh, int ch, float u, float v, int c) {
    const float fx = u - 0.5f;
    const float fy = v - 0.5f;
    const int x0 = (int)std::floor(fx);
    const int y0 = (int)std::floor(fy);
    const float ax = fx - (float)x0;
    const float ay = fy - (float)y0;
    auto g = [&](int x, int y) -> float {
        const int cx = std::clamp(x, 0, mw - 1);
        const int cy = std::clamp(y, 0, mh - 1);
        return map[((size_t)cy * mw + cx) * ch + c];
    };
    const float top = g(x0, y0) + (g(x0 + 1, y0) - g(x0, y0)) * ax;
    const float bot = g(x0, y0 + 1) + (g(x0 + 1, y0 + 1) - g(x0, y0 + 1)) * ax;
    return top + (bot - top) * ay;
}

static inline float remEuclidF(float a, float b) {
    float r = std::fmod(a, b);
    if (r < 0.0f) r += b;
    return r;
}

// after PhotoCraft (crates/algo/src/distort2.rs displace)
void fxDisplace(Work& w, FxBox b, float scaleH, float scaleV, bool stretch, int undefined,
                const float* mapRgba, int mapW, int mapH, int mapCh) {
    if (w.w <= 0 || w.h <= 0 || !mapRgba || mapW <= 0 || mapH <= 0 || mapCh <= 0) return;
    const float bw = (float)std::max(1, b.x1 - b.x0);
    const float bh = (float)std::max(1, b.y1 - b.y0);
    const float mw = (float)mapW, mh = (float)mapH;
    const int vc = mapCh >= 3 ? 1 : 0;
    const float sx = std::clamp(scaleH, -999.0f, 999.0f) / 100.0f * DISPLACE_PX;
    const float sy = std::clamp(scaleV, -999.0f, 999.0f) / 100.0f * DISPLACE_PX;

    const Work src = w;
    const int W = w.w, H = w.h;
    dsParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float fx = (float)x + 0.5f;
            const float fy = (float)y + 0.5f;
            const float lx = fx - (float)b.x0;
            const float ly = fy - (float)b.y0;
            const float u = stretch ? (lx / bw * mw) : remEuclidF(lx, mw);
            const float v = stretch ? (ly / bh * mh) : remEuclidF(ly, mh);
            const float dx = (mapSample(mapRgba, mapW, mapH, mapCh, u, v, 0) - 0.5f) * 2.0f * sx;
            const float dy = (mapSample(mapRgba, mapW, mapH, mapCh, u, v, vc) - 0.5f) * 2.0f * sy;
            sampleEdge(src, b, fx + dx, fy + dy, undefined, w.at(x, y));
        }
    });
}

// Non-uniform Catmull-Rom interpolation through sorted (t, value) points (clamped ends).
// after PhotoCraft (crates/algo/src/distort2.rs curve_at)
float fxShearCurveAt(const std::vector<std::pair<float, float>>& pts, float t) {
    if (pts.empty()) return 0.0f;
    if (pts.size() == 1) return pts[0].second;
    if (t <= pts.front().first) return pts.front().second;
    const size_t last = pts.size() - 1;
    if (t >= pts[last].first) return pts[last].second;
    size_t i = 0;
    for (size_t k = 0; k < last; ++k) {
        if (t >= pts[k].first && t <= pts[k + 1].first) { i = k; break; }
    }
    const auto p1 = pts[i];
    const auto p2 = pts[i + 1];
    const auto p0 = i > 0 ? pts[i - 1] : p1;
    const auto p3 = i + 2 <= last ? pts[i + 2] : p2;
    const float span = std::max(1e-6f, p2.first - p1.first);
    const float s = (t - p1.first) / span;
    const float m1 = i > 0 ? (p2.second - p0.second) / std::max(1e-6f, p2.first - p0.first) * span
                           : (p2.second - p1.second);
    const float m2 = i + 2 <= last ? (p3.second - p1.second) / std::max(1e-6f, p3.first - p1.first) * span
                                   : (p2.second - p1.second);
    const float s2 = s * s, s3 = s2 * s;
    return (2.0f * s3 - 3.0f * s2 + 1.0f) * p1.second +
           (s3 - 2.0f * s2 + s) * m1 +
           (-2.0f * s3 + 3.0f * s2) * p2.second +
           (s3 - s2) * m2;
}

// after PhotoCraft (crates/algo/src/distort2.rs shear)
void fxShear(Work& w, FxBox b, const std::vector<std::pair<float, float>>& points, int undefined) {
    if (w.w <= 0 || w.h <= 0) return;
    std::vector<std::pair<float, float>> pts;
    pts.reserve(points.size());
    for (const auto& p : points) {
        pts.push_back({std::clamp(p.first, 0.0f, 1.0f), std::clamp(p.second, -1.0f, 1.0f)});
    }
    std::sort(pts.begin(), pts.end(), [](const auto& a, const auto& c) { return a.first < c.first; });
    std::vector<std::pair<float, float>> dedup;
    for (const auto& p : pts) {
        if (dedup.empty() || std::fabs(p.first - dedup.back().first) >= 1e-6f) dedup.push_back(p);
    }

    const float bw = (float)std::max(1, b.x1 - b.x0);
    const float bh = (float)std::max(1, b.y1 - b.y0);
    const int W = w.w, H = w.h;
    std::vector<float> rows((size_t)H);
    for (int y = 0; y < H; ++y) {
        rows[(size_t)y] = fxShearCurveAt(dedup, ((float)y + 0.5f - (float)b.y0) / bh) * bw * 0.5f;
    }

    const Work src = w;
    dsParallelRows(H, [&](int y) {
        const float shift = rows[(size_t)y];
        const float fy = (float)y + 0.5f;
        for (int x = 0; x < W; ++x) {
            sampleEdge(src, b, (float)x + 0.5f - shift, fy, undefined, w.at(x, y));
        }
    });
}

// after PhotoCraft (crates/algo/src/distort2.rs zigzag)
void fxZigZag(Work& w, FxBox b, float amount, float ridges, int style) {
    if (w.w <= 0 || w.h <= 0) return;
    const float bw = (float)std::max(1, b.x1 - b.x0);
    const float bh = (float)std::max(1, b.y1 - b.y0);
    const float cx = (float)b.x0 + bw * 0.5f;
    const float cy = (float)b.y0 + bh * 0.5f;
    const float rr = std::min(bw, bh) * 0.5f;
    const float a = std::clamp(amount / 100.0f, -1.0f, 1.0f);
    const float k = std::max(0.5f, std::clamp(ridges, 0.0f, 20.0f));
    if (a == 0.0f || rr <= 0.0f) return;

    const Work src = w;
    const int W = w.w, H = w.h;
    dsParallelRows(H, [&](int y) {
        const float fy = (float)y + 0.5f;
        for (int x = 0; x < W; ++x) {
            const float fx = (float)x + 0.5f;
            const float dx = fx - cx, dy = fy - cy;
            const float r = std::sqrt(dx * dx + dy * dy);
            if (r >= rr || r <= 0.0f) continue;
            const float rn = r / rr;
            const float wave = std::sin(DS_TAU * k * rn) * (1.0f - rn);
            float radial = 0.0f, angular = 0.0f;
            if (style == FX_ZIGZAG_OUT_FROM_CENTER) {
                radial = a * wave * rr / (4.0f * k);
            } else if (style == FX_ZIGZAG_AROUND_CENTER) {
                angular = a * wave * DS_PI / (2.0f * k);
            } else { // FX_ZIGZAG_POND_RIPPLES
                radial = a * wave * rr / (8.0f * k);
                angular = a * wave * DS_PI / (4.0f * k);
            }
            const float th = std::atan2(dy, dx) + angular;
            const float rs = std::max(0.0f, r + radial);
            sampleEdge(src, b, cx + rs * std::cos(th), cy + rs * std::sin(th), FX_UNDEF_REPEAT, w.at(x, y));
        }
    });
}
