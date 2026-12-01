#include "vector_trace.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>

namespace VectorTrace {
namespace {
using P = Point;
constexpr size_t MaxTracePoints = 4096;

// after PhotoCraft (crates/vector/src/trace.rs sub, add, mul, dot, len, norm)
P sub(P a, P b) { return {a[0] - b[0], a[1] - b[1]}; }
P add(P a, P b) { return {a[0] + b[0], a[1] + b[1]}; }
P mul(P a, double k) { return {a[0] * k, a[1] * k}; }
double dot(P a, P b) { return a[0] * b[0] + a[1] * b[1]; }
double len(P a) { return std::hypot(a[0], a[1]); }
P norm(P a) { const double l = len(a); return l > 1e-12 ? P{a[0] / l, a[1] / l} : P{0, 0}; }
bool finite(P p) { return std::isfinite(p[0]) && std::isfinite(p[1]); }

struct Edge {
    int64_t x = 0, y = 0;
    uint8_t axis = 0;
    bool operator==(const Edge& other) const { return x == other.x && y == other.y && axis == other.axis; }
};
struct EdgeHash {
    size_t operator()(const Edge& e) const {
        size_t h = std::hash<int64_t>{}(e.x);
        h ^= std::hash<int64_t>{}(e.y) + 0x9e3779b9u + (h << 6) + (h >> 2);
        return h ^ (static_cast<size_t>(e.axis) + 0x9e3779b9u + (h << 6) + (h >> 2));
    }
};
using Segments = std::vector<std::array<P, 4>>;

P walk(const std::vector<P>& lp, size_t i, double window, bool forward, bool closed) {
    const size_t n = lp.size();
    const size_t maxSteps = std::min(n, size_t(256));
    double accumulated = 0;
    size_t current = i;
    for (size_t step = 0; step < maxSteps; ++step) {
        if (!closed && (forward ? current + 1 >= n : current == 0)) break;
        const size_t next = forward ? (current + 1) % n : (current + n - 1) % n;
        const double distance = len(sub(lp[next], lp[current]));
        if (!std::isfinite(distance) || !std::isfinite(window)) break;
        if (accumulated + distance >= window) {
            const double t = (window - accumulated) / std::max(distance, 1e-12);
            return add(lp[current], mul(sub(lp[next], lp[current]), t));
        }
        accumulated += distance;
        current = next;
    }
    return lp[current];
}

// after PhotoCraft (crates/vector/src/trace.rs walk, corners)
std::vector<size_t> findCorners(const std::vector<P>& lp, double window, bool closed) {
    const size_t n = lp.size();
    if (n < 3 || !std::isfinite(window) || std::any_of(lp.begin(), lp.end(), [](P p) { return !finite(p); })) return {};
    const double cosThreshold = std::cos(60.0 * 3.14159265358979323846 / 180.0);
    std::vector<double> turn(n);
    for (size_t i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i + 1 == n)) { turn[i] = 1.0; continue; }
        const P a = norm(sub(lp[i], walk(lp, i, window, false, closed)));
        const P b = norm(sub(walk(lp, i, window, true, closed), lp[i]));
        turn[i] = dot(a, b);
    }
    std::vector<size_t> out;
    const size_t maxNeighborSteps = std::min(n, size_t(256));
    size_t budget = std::max(n * size_t(64), size_t(1024));
    for (size_t i = 0; i < n; ++i) {
        if (turn[i] >= cosThreshold || budget == 0) continue;
        bool isMin = true;
        double accumulated = 0;
        size_t j = i, steps = 0;
        while (accumulated < window && steps < maxNeighborSteps && budget > 0) {
            if (!closed && j + 1 >= n) break;
            const size_t next = (j + 1) % n;
            const double distance = len(sub(lp[next], lp[j]));
            if (!std::isfinite(distance)) break;
            accumulated += distance;
            j = next; ++steps; --budget;
            if (j == i) break;
            if (turn[j] < turn[i]) { isMin = false; break; }
        }
        accumulated = 0; j = i; steps = 0;
        while (isMin && accumulated < window && steps < maxNeighborSteps && budget > 0) {
            if (!closed && j == 0) break;
            const size_t previous = (j + n - 1) % n;
            const double distance = len(sub(lp[j], lp[previous]));
            if (!std::isfinite(distance)) break;
            accumulated += distance;
            j = previous; ++steps; --budget;
            if (j == i) break;
            if (turn[j] <= turn[i]) isMin = false;
        }
        if (isMin) out.push_back(i);
    }
    return out;
}

// after PhotoCraft (crates/vector/src/trace.rs bezier, derivatives, chord_params, generate, fit_cubic)
P bezier(const std::array<P, 4>& b, double t) {
    const double mt = 1 - t, a = mt * mt * mt, bb = 3 * mt * mt * t, c = 3 * mt * t * t, d = t * t * t;
    return {a * b[0][0] + bb * b[1][0] + c * b[2][0] + d * b[3][0],
            a * b[0][1] + bb * b[1][1] + c * b[2][1] + d * b[3][1]};
}
P bezierD1(const std::array<P, 4>& b, double t) {
    const double mt = 1 - t;
    const P q0 = mul(sub(b[1], b[0]), 3), q1 = mul(sub(b[2], b[1]), 3), q2 = mul(sub(b[3], b[2]), 3);
    return add(add(mul(q0, mt * mt), mul(q1, 2 * mt * t)), mul(q2, t * t));
}
P bezierD2(const std::array<P, 4>& b, double t) {
    const P r0 = mul(add(sub(b[2], mul(b[1], 2)), b[0]), 6);
    const P r1 = mul(add(sub(b[3], mul(b[2], 2)), b[1]), 6);
    return add(mul(r0, 1 - t), mul(r1, t));
}
std::vector<double> chordParams(const std::vector<P>& points) {
    std::vector<double> u(points.size(), 0);
    for (size_t i = 1; i < points.size(); ++i) u[i] = u[i - 1] + len(sub(points[i], points[i - 1]));
    const double total = u.back();
    if (total > 0) for (double& value : u) value /= total;
    return u;
}
std::array<P, 4> generate(const std::vector<P>& points, const std::vector<double>& u, P t1, P t2) {
    const P p0 = points.front(), p3 = points.back();
    double c[2][2] = {{0, 0}, {0, 0}}, x[2] = {0, 0};
    for (size_t i = 0; i < u.size(); ++i) {
        const double t = u[i], mt = 1 - t, b1 = 3 * mt * mt * t, b2 = 3 * mt * t * t;
        const P a1 = mul(t1, b1), a2 = mul(t2, b2);
        c[0][0] += dot(a1, a1); c[0][1] += dot(a1, a2); c[1][1] += dot(a2, a2);
        const double b0 = mt * mt * mt, b3 = t * t * t;
        const P tmp = sub(points[i], add(mul(p0, b0 + b1), mul(p3, b2 + b3)));
        x[0] += dot(a1, tmp); x[1] += dot(a2, tmp);
    }
    c[1][0] = c[0][1];
    const double det = c[0][0] * c[1][1] - c[1][0] * c[0][1];
    const double det0 = c[0][0] * x[1] - c[1][0] * x[0], det1 = x[0] * c[1][1] - x[1] * c[0][1];
    double al = std::abs(det) > 1e-12 ? det1 / det : 0;
    double ar = std::abs(det) > 1e-12 ? det0 / det : 0;
    const double segment = len(sub(p3, p0)), epsilon = 1e-6 * segment;
    if (al < epsilon || ar < epsilon) al = ar = segment / 3;
    return {p0, add(p0, mul(t1, al)), add(p3, mul(t2, ar)), p3};
}
std::pair<double, size_t> maxError(const std::vector<P>& points, const std::array<P, 4>& curve, const std::vector<double>& u) {
    std::pair<double, size_t> best{0, points.size() / 2};
    for (size_t i = 1; i + 1 < points.size(); ++i) {
        const P delta = sub(bezier(curve, u[i]), points[i]);
        const double error = dot(delta, delta);
        if (error >= best.first) best = {error, i};
    }
    return best;
}
std::vector<double> reparam(const std::vector<P>& points, const std::vector<double>& u, const std::array<P, 4>& curve) {
    std::vector<double> result; result.reserve(points.size());
    for (size_t i = 0; i < points.size(); ++i) {
        const P q = bezier(curve, u[i]), d1 = bezierD1(curve, u[i]), d2 = bezierD2(curve, u[i]);
        const double numerator = dot(sub(q, points[i]), d1);
        const double denominator = dot(d1, d1) + dot(sub(q, points[i]), d2);
        result.push_back(std::abs(denominator) < 1e-12 ? u[i] : std::clamp(u[i] - numerator / denominator, 0.0, 1.0));
    }
    return result;
}
void fitCubic(const std::vector<P>& points, P t1, P t2, double error2, Segments& out, uint32_t depth) {
    const size_t n = points.size();
    if (n == 2 || depth > 40) {
        const double d = len(sub(points.back(), points.front())) / 3;
        out.push_back({points.front(), add(points.front(), mul(t1, d)), add(points.back(), mul(t2, d)), points.back()});
        return;
    }
    std::vector<double> u = chordParams(points);
    std::array<P, 4> curve = generate(points, u, t1, t2);
    auto [error, split] = maxError(points, curve, u);
    if (error < error2) { out.push_back(curve); return; }
    if (error < error2 * 16) {
        for (int i = 0; i < 6; ++i) {
            auto u2 = reparam(points, u, curve);
            auto curve2 = generate(points, u2, t1, t2);
            auto [error2Try, split2] = maxError(points, curve2, u2);
            u = std::move(u2); curve = curve2; error = error2Try; split = split2;
            if (error < error2) { out.push_back(curve); return; }
        }
    }
    split = std::clamp(split, size_t(1), n - 2);
    P tangent = norm(sub(points[split - 1], points[split + 1]));
    if (len(tangent) < 0.5) tangent = norm(sub(points[split - 1], points[split]));
    fitCubic(std::vector<P>(points.begin(), points.begin() + split + 1), t1, tangent, error2, out, depth + 1);
    fitCubic(std::vector<P>(points.begin() + split, points.end()), mul(tangent, -1), t2, error2, out, depth + 1);
}
double segmentDistance(P q, P a, P b) {
    const P ab = sub(b, a); const double l2 = dot(ab, ab);
    const double t = l2 > 1e-18 ? std::clamp(dot(sub(q, a), ab) / l2, 0.0, 1.0) : 0;
    return len(sub(q, add(a, mul(ab, t))));
}

// after PhotoCraft (crates/vector/src/trace.rs fit_closed)
Subpath fitClosed(const std::vector<P>& lp, double tolerance, double window) {
    const size_t n = lp.size();
    Subpath result; result.closed = true;
    if (n < 3 || std::any_of(lp.begin(), lp.end(), [](P p) { return !finite(p); })) return result;
    const auto cs = findCorners(lp, window, true);
    Segments segments; std::vector<bool> cornerAtStart;
    if (cs.empty()) {
        auto points = lp; points.push_back(lp.front());
        const P tangent = norm(sub(lp[1 % n], lp[n - 1]));
        const size_t before = segments.size();
        fitCubic(points, tangent, mul(tangent, -1), tolerance * tolerance, segments, 0);
        for (size_t i = before; i < segments.size(); ++i) cornerAtStart.push_back(false);
    } else {
        for (size_t k = 0; k < cs.size(); ++k) {
            const size_t start = cs[k], end = cs[(k + 1) % cs.size()];
            std::vector<P> points{lp[start]};
            size_t j = start;
            do { j = (j + 1) % n; points.push_back(lp[j]); } while (j != end);
            const size_t before = segments.size();
            fitCubic(points, norm(sub(points[1], points[0])),
                     norm(sub(points[points.size() - 2], points.back())), tolerance * tolerance, segments, 0);
            for (size_t i = before; i < segments.size(); ++i) cornerAtStart.push_back(i == before);
        }
    }
    result.knots.resize(segments.size());
    for (size_t i = 0; i < segments.size(); ++i) {
        Knot& knot = result.knots[i];
        knot.ax = (float)segments[i][0][0]; knot.ay = (float)segments[i][0][1];
        knot.ix = knot.ax; knot.iy = knot.ay;
        knot.ox = (float)segments[i][1][0]; knot.oy = (float)segments[i][1][1];
        knot.smooth = !cornerAtStart[i];
    }
    for (size_t i = 0; i < segments.size(); ++i) {
        Knot& next = result.knots[(i + 1) % segments.size()];
        next.ix = (float)segments[i][2][0]; next.iy = (float)segments[i][2][1];
    }
    return result;
}

// after PhotoCraft (crates/vector/src/trace.rs fit_open)
Subpath fitOpen(const std::vector<P>& lp, double tolerance, double window) {
    const size_t n = lp.size();
    std::vector<size_t> cuts{0}; auto cs = findCorners(lp, window, false);
    cuts.insert(cuts.end(), cs.begin(), cs.end()); cuts.push_back(n - 1);
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    Segments segments; std::vector<bool> cornerAtStart;
    for (size_t wi = 0; wi + 1 < cuts.size(); ++wi) {
        const size_t start = cuts[wi], end = cuts[wi + 1];
        std::vector<P> points(lp.begin() + start, lp.begin() + end + 1);
        if (points.size() < 2) continue;
        const P a = points.front(), b = points.back();
        const size_t before = segments.size();
        if (std::all_of(points.begin(), points.end(), [&](P q) { return segmentDistance(q, a, b) <= tolerance; })) {
            const P third = mul(sub(b, a), 1.0 / 3);
            segments.push_back({a, add(a, third), sub(b, third), b});
        } else {
            const double reach = std::max(std::min(2 * window, len(sub(b, a)) / 3), window);
            const P t1 = norm(sub(walk(points, 0, reach, true, false), a));
            const P t2 = norm(sub(walk(points, points.size() - 1, reach, false, false), b));
            fitCubic(points, t1, t2, tolerance * tolerance, segments, 0);
        }
        for (size_t i = before; i < segments.size(); ++i) cornerAtStart.push_back(i == before);
    }
    Subpath result;
    for (size_t i = 0; i < segments.size(); ++i) {
        const auto& s = segments[i];
        Knot knot; knot.ax = (float)s[0][0]; knot.ay = (float)s[0][1];
        knot.ix = (float)(i == 0 ? s[0][0] : segments[i - 1][2][0]);
        knot.iy = (float)(i == 0 ? s[0][1] : segments[i - 1][2][1]);
        knot.ox = (float)s[1][0]; knot.oy = (float)s[1][1];
        knot.smooth = i > 0 && !cornerAtStart[i];
        result.knots.push_back(knot);
    }
    if (!segments.empty()) {
        Knot knot; knot.ax = (float)segments.back()[3][0]; knot.ay = (float)segments.back()[3][1];
        knot.ix = (float)segments.back()[2][0]; knot.iy = (float)segments.back()[2][1];
        knot.ox = knot.ax; knot.oy = knot.ay;
        result.knots.push_back(knot);
    }
    return result;
}
}

// after PhotoCraft (crates/vector/src/trace.rs contours)
std::vector<std::vector<Point>> contours(const std::vector<float>& values, int width, int height, float outsideValue) {
    if (width <= 0 || height <= 0 || (size_t)width > std::numeric_limits<size_t>::max() / (size_t)height ||
        values.size() < (size_t)width * height) return {};
    const auto clean = [](float v) { return std::isfinite(v) ? v : 0.0f; };
    const float outside = clean(outsideValue);
    const auto get = [&](int64_t x, int64_t y) -> float {
        if (x < 0 || y < 0 || x >= width || y >= height) return outside;
        return clean(values[(size_t)y * width + (size_t)x]);
    };
    constexpr float level = 0.5f;
    const auto point = [&](std::pair<int64_t,int64_t> a, std::pair<int64_t,int64_t> b) -> P {
        const float va = get(a.first, a.second), vb = get(b.first, b.second);
        const double raw = std::fabs(vb - va) > 1e-9f ? (level - va) / (vb - va) : 0.5;
        const double t = std::isfinite(raw) ? std::clamp(raw, 0.0, 1.0) : 0.5;
        const double ax = a.first + 0.5, ay = a.second + 0.5;
        const double bx = b.first + 0.5, by = b.second + 0.5;
        return {ax + (bx - ax) * t, ay + (by - ay) * t};
    };
    std::unordered_map<Edge, Edge, EdgeHash> next;
    const auto segment = [&](Edge a, Edge b) { next.insert_or_assign(a, b); };
    for (int64_t cy = -1; cy < height; ++cy) for (int64_t cx = -1; cx < width; ++cx) {
        const bool tl = get(cx, cy) >= level, tr = get(cx + 1, cy) >= level;
        const bool br = get(cx + 1, cy + 1) >= level, bl = get(cx, cy + 1) >= level;
        const int index = int(tl) | (int(tr) << 1) | (int(br) << 2) | (int(bl) << 3);
        if (index == 0 || index == 15) continue;
        const Edge top{cx, cy, 0}, bottom{cx, cy + 1, 0}, left{cx, cy, 1}, right{cx + 1, cy, 1};
        switch (index) {
        case 1: segment(left, top); break;
        case 2: segment(top, right); break;
        case 3: segment(left, right); break;
        case 4: segment(right, bottom); break;
        case 5: {
            const float centre = (get(cx, cy) + get(cx + 1, cy) + get(cx + 1, cy + 1) + get(cx, cy + 1)) / 4.0f;
            if (centre >= level) { segment(left, bottom); segment(right, top); }
            else { segment(left, top); segment(right, bottom); }
            break;
        }
        case 6: segment(top, bottom); break;
        case 7: segment(left, bottom); break;
        case 8: segment(bottom, left); break;
        case 9: segment(bottom, top); break;
        case 10: {
            const float centre = (get(cx, cy) + get(cx + 1, cy) + get(cx + 1, cy + 1) + get(cx, cy + 1)) / 4.0f;
            if (centre >= level) { segment(top, left); segment(bottom, right); }
            else { segment(top, right); segment(bottom, left); }
            break;
        }
        case 11: segment(bottom, right); break;
        case 12: segment(right, left); break;
        case 13: segment(right, top); break;
        case 14: segment(top, left); break;
        }
    }
    const auto edgePoint = [&](Edge e) {
        return e.axis == 0 ? point({e.x, e.y}, {e.x + 1, e.y}) : point({e.x, e.y}, {e.x, e.y + 1});
    };
    std::vector<Edge> keys; keys.reserve(next.size());
    for (const auto& pair : next) keys.push_back(pair.first);
    std::sort(keys.begin(), keys.end(), [](Edge a, Edge b) {
        if (a.y != b.y) return a.y < b.y;
        if (a.x != b.x) return a.x < b.x;
        return a.axis < b.axis;
    });
    std::vector<std::vector<P>> output;
    for (Edge start : keys) {
        if (next.find(start) == next.end()) continue;
        std::vector<P> loop;
        Edge current = start;
        const size_t maxSteps = next.size();
        for (size_t step = 0; step < maxSteps; ++step) {
            auto it = next.find(current);
            if (it == next.end()) break;
            const Edge after = it->second;
            next.erase(it);
            loop.push_back(edgePoint(current));
            current = after;
            if (current == start) break;
        }
        loop.erase(std::unique(loop.begin(), loop.end(), [](P a, P b) {
            return std::fabs(a[0] - b[0]) < 1e-9 && std::fabs(a[1] - b[1]) < 1e-9;
        }), loop.end());
        if (loop.size() >= 3) output.push_back(std::move(loop));
    }
    return output;
}

// after PhotoCraft (crates/vector/src/trace.rs trace_mask, contours, fit_closed)
BezierPath traceMask(const std::vector<float>& values, int width, int height, float outside, double tolerance) {
    auto loops = contours(values, width, height, outside);
    BezierPath path; path.reserve(loops.size());
    for (size_t i = 0; i < loops.size(); ++i) {
        Subpath subpath = fitClosed(loops[i], std::max(tolerance * 0.5, 0.05), 1.5);
        subpath.op = i == 0 ? PATH_COMBINE : PATH_EXCLUDE;
        path.push_back(std::move(subpath));
    }
    return path;
}

// after PhotoCraft (crates/vector/src/trace.rs fit_trace, fit_open)
bool fitTrace(const std::vector<Point>& points, double tolerance, bool closed, Subpath& result) {
    const double tol = std::isfinite(tolerance) ? std::clamp(tolerance, 0.1, 100.0) : 2.0;
    const double window = std::max(2 * tol, 1.5), minStep = std::min(tol * 0.25, 0.5);
    const size_t stride = std::max<size_t>((points.size() + MaxTracePoints - 1) / MaxTracePoints, 1);
    const size_t last = points.empty() ? 0 : points.size() - 1;
    std::vector<P> lp; lp.reserve(std::min(points.size(), MaxTracePoints + 1));
    for (size_t i = 0; i < points.size(); ++i) {
        const P p = points[i];
        if ((i % stride != 0 && i != last) || !finite(p) || std::fabs(p[0]) >= 1e9 || std::fabs(p[1]) >= 1e9) continue;
        if (!lp.empty() && len(sub(p, lp.back())) < minStep) {
            if (i == last && lp.size() > 1) lp.back() = p;
        } else lp.push_back(p);
    }
    if (closed) {
        while (lp.size() > 3 && len(sub(lp.back(), lp.front())) < minStep) lp.pop_back();
        if (lp.size() < 3) return false;
        result = fitClosed(lp, tol, window);
        return true;
    }
    if (lp.size() < 2) return false;
    result = fitOpen(lp, tol, window);
    return true;
}

std::vector<size_t> cornerIndices(const std::vector<Point>& points, double window, bool closed) {
    return findCorners(points, window, closed);
}
}
