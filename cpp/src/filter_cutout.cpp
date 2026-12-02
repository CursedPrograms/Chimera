// Chimera - Cutout (Filter Gallery > Artistic) ported from PhotoCraft:
//   crates/algo/src/cutout/{mod.rs, regions.rs, edges.rs, curves.rs, fill.rs}
#include "filters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <unordered_map>
#include <vector>

namespace {

using Px3 = std::array<float, 3>;
using Pt2 = std::array<float, 2>;
static const uint32_t CO_OUT = 0xFFFFFFFFu;
static const float CO_PI = 3.14159265358979323846f;

struct CutoutSettings {
    int levels = 4;       // 2..8
    float simplicity = 4; // 0..10
    float fidelity = 2;   // 1..3

    static float bySimplicity(const float table[11], float s) {
        const float cs = std::isfinite(s) ? std::clamp(s, 0.0f, 10.0f) : 0.0f;
        const int i = std::min(9, (int)std::floor(cs));
        const float t = cs - (float)i;
        return table[i] + (table[i + 1] - table[i]) * t;
    }
    uint32_t minArea() const {
        static const float AREA[11] = {25, 25, 25, 50, 100, 400, 1500, 5000, 10000, 16000, 30000};
        return (uint32_t)std::lround(bySimplicity(AREA, simplicity));
    }
    float tolerance() const {
        static const float TOL[11] = {0.5f, 0.5f, 0.6f, 0.8f, 1.0f, 1.5f, 2.5f, 4.0f, 7.0f, 12.0f, 20.0f};
        return bySimplicity(TOL, simplicity) * std::pow(2.0f, 2.0f - std::clamp(fidelity, 1.0f, 3.0f));
    }
    int rounding() const {
        return std::max(0, (int)std::lround((2.0f - std::clamp(fidelity, 1.0f, 3.0f)) * 3.0f));
    }
    float cornerTurn() const {
        return (100.0f - 22.5f * std::clamp(fidelity, 1.0f, 3.0f)) * CO_PI / 180.0f;
    }
};

static inline uint32_t ufFind(std::vector<uint32_t>& parent, uint32_t x) {
    while (parent[x] != x) {
        parent[x] = parent[parent[x]];
        x = parent[x];
    }
    return x;
}

static inline uint8_t toneBand(const Px3& p, int levels) {
    float v = (p[0] + p[1] + p[2]) / 3.0f;
    v = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
    return (uint8_t)std::min(levels - 1, (int)(v * (float)levels));
}

// after PhotoCraft (crates/algo/src/cutout/regions.rs components)
static int findComponents(const std::vector<uint8_t>& labels, int w, int h, std::vector<uint32_t>& comp) {
    comp.assign((size_t)w * h, 0u);
    std::vector<uint32_t> parent;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = (size_t)y * w + x;
            const bool hasUp = y > 0 && labels[i - w] == labels[i];
            const bool hasLeft = x > 0 && labels[i - 1] == labels[i];
            if (hasUp && hasLeft) {
                const uint32_t ra = ufFind(parent, comp[i - w]);
                const uint32_t rb = ufFind(parent, comp[i - 1]);
                const uint32_t lo = std::min(ra, rb), hi = std::max(ra, rb);
                parent[hi] = lo;
                comp[i] = lo;
            } else if (hasUp) {
                comp[i] = comp[i - w];
            } else if (hasLeft) {
                comp[i] = comp[i - 1];
            } else {
                const uint32_t id = (uint32_t)parent.size();
                parent.push_back(id);
                comp[i] = id;
            }
        }
    }
    std::vector<uint32_t> idx(parent.size(), CO_OUT);
    uint32_t n = 0;
    for (uint32_t& c : comp) {
        const uint32_t root = ufFind(parent, c);
        if (idx[root] == CO_OUT) idx[root] = n++;
        c = idx[root];
    }
    return (int)n;
}

// after PhotoCraft (crates/algo/src/cutout/regions.rs merge_regions)
static void mergeRegions(const std::vector<uint32_t>& comp, int n, const std::vector<Px3>& c, int w, int h,
                         const CutoutSettings& s, std::vector<uint32_t>& reg, std::vector<Px3>& colours) {
    std::vector<uint32_t> area((size_t)n, 0u);
    std::vector<std::array<double, 3>> sum((size_t)n, {0.0, 0.0, 0.0});
    for (size_t i = 0; i < comp.size(); ++i) {
        const uint32_t k = comp[i];
        area[k] += 1u;
        sum[k][0] += (double)c[i][0];
        sum[k][1] += (double)c[i][1];
        sum[k][2] += (double)c[i][2];
    }
    std::unordered_map<uint64_t, uint32_t> shared;
    shared.reserve((size_t)n * 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint32_t a = comp[(size_t)y * w + x];
            if (x + 1 < w) {
                const uint32_t b = comp[(size_t)y * w + x + 1];
                if (a != b) shared[((uint64_t)std::min(a, b) << 32) | std::max(a, b)] += 1u;
            }
            if (y + 1 < h) {
                const uint32_t b = comp[(size_t)(y + 1) * w + x];
                if (a != b) shared[((uint64_t)std::min(a, b) << 32) | std::max(a, b)] += 1u;
            }
        }
    }
    std::vector<std::pair<uint64_t, uint32_t>> pairs(shared.begin(), shared.end());
    std::sort(pairs.begin(), pairs.end());
    std::vector<std::vector<std::pair<uint32_t, uint32_t>>> adj((size_t)n);
    for (const auto& kv : pairs) {
        const uint32_t a = (uint32_t)(kv.first >> 32), b = (uint32_t)kv.first;
        adj[a].push_back({b, kv.second});
        adj[b].push_back({a, kv.second});
    }

    const uint32_t minArea = s.minArea();
    std::vector<uint32_t> parent((size_t)n);
    for (int i = 0; i < n; ++i) parent[i] = (uint32_t)i;

    using HeapEntry = std::pair<uint32_t, uint32_t>;
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> heap;
    for (int i = 0; i < n; ++i) {
        if (area[i] < minArea) heap.push({area[i], (uint32_t)i});
    }

    while (!heap.empty()) {
        const auto [a, id] = heap.top();
        heap.pop();
        if (ufFind(parent, id) != id || area[id] != a || a >= minArea) continue;
        std::vector<std::pair<uint32_t, uint32_t>> raw;
        raw.swap(adj[id]);
        std::vector<std::pair<uint32_t, uint32_t>> nb;
        nb.reserve(raw.size());
        for (const auto& kv : raw) {
            const uint32_t r = ufFind(parent, kv.first);
            if (r != id) nb.push_back({r, kv.second});
        }
        std::sort(nb.begin(), nb.end());
        std::vector<std::pair<uint32_t, uint32_t>> mergedNb;
        for (const auto& kv : nb) {
            if (!mergedNb.empty() && mergedNb.back().first == kv.first) mergedNb.back().second += kv.second;
            else mergedNb.push_back(kv);
        }
        if (mergedNb.empty()) { adj[id] = std::move(mergedNb); continue; }
        auto best = mergedNb[0];
        for (size_t k = 1; k < mergedNb.size(); ++k) {
            if (mergedNb[k].second > best.second || (mergedNb[k].second == best.second && mergedNb[k].first < best.first)) {
                best = mergedNb[k];
            }
        }
        const uint32_t t = best.first;
        parent[id] = t;
        area[t] += area[id];
        sum[t][0] += sum[id][0]; sum[t][1] += sum[id][1]; sum[t][2] += sum[id][2];
        for (const auto& kv : mergedNb) {
            if (kv.first != t) adj[t].push_back(kv);
        }
        if (area[t] < minArea) heap.push({area[t], t});
    }

    std::vector<uint32_t> idx((size_t)n, CO_OUT);
    colours.clear();
    reg.resize(comp.size());
    for (size_t i = 0; i < comp.size(); ++i) {
        const uint32_t root = ufFind(parent, comp[i]);
        if (idx[root] == CO_OUT) {
            idx[root] = (uint32_t)colours.size();
            const double a = (double)std::max(1u, area[root]);
            colours.push_back({(float)(sum[root][0] / a), (float)(sum[root][1] / a), (float)(sum[root][2] / a)});
        }
        reg[i] = idx[root];
    }
}

struct Chain { std::vector<Pt2> pts; bool closed = false; };

// after PhotoCraft (crates/algo/src/cutout/edges.rs follow_edges)
static void followEdges(const std::vector<uint32_t>& reg, const std::vector<Px3>& colours, const std::vector<Px3>& c,
                        int w, int h, std::vector<Chain>& chains, std::vector<std::pair<uint32_t, uint32_t>>& sides) {
    auto at = [&](int x, int y) -> uint32_t {
        if (x < 0 || y < 0 || x >= w || y >= h) return CO_OUT;
        return reg[(size_t)y * w + x];
    };
    const size_t hcount = (size_t)w * (h + 1);
    const size_t totalCracks = hcount + (size_t)(w + 1) * h;
    std::vector<uint8_t> isEdge(totalCracks, 0);
    std::vector<uint8_t> visited(totalCracks, 0);

    for (int y = 0; y <= h; ++y)
        for (int x = 0; x < w; ++x)
            isEdge[(size_t)y * w + x] = (at(x, y - 1) != at(x, y)) ? 1 : 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x <= w; ++x)
            isEdge[hcount + (size_t)y * (w + 1) + x] = (at(x - 1, y) != at(x, y)) ? 1 : 0;

    // Dir: 0=E, 1=S, 2=W, 3=N
    struct StepOut { size_t id; int lx, ly, rx, ry, tx, ty; };
    auto boundary = [&](int x, int y, int d, StepOut& out) -> bool {
        if (d == 0) { if (x >= w) return false; out = {(size_t)y * w + x, x, y - 1, x, y, x + 1, y}; }
        else if (d == 2) { if (x <= 0) return false; out = {(size_t)y * w + (x - 1), x - 1, y, x - 1, y - 1, x - 1, y}; }
        else if (d == 1) { if (y >= h) return false; out = {hcount + (size_t)y * (w + 1) + x, x, y, x - 1, y, x, y + 1}; }
        else { if (y <= 0) return false; out = {hcount + (size_t)(y - 1) * (w + 1) + x, x - 1, y - 1, x, y - 1, x, y - 1}; }
        return isEdge[out.id] != 0;
    };

    std::vector<uint8_t> isJunc((size_t)(w + 1) * (h + 1), 0);
    for (int y = 0; y <= h; ++y) {
        for (int x = 0; x <= w; ++x) {
            int deg = 0;
            StepOut tmp;
            for (int d = 0; d < 4; ++d) if (boundary(x, y, d, tmp)) ++deg;
            if (deg >= 3 || (deg > 0 && (x == 0 || x == w) && (y == 0 || y == h))) {
                isJunc[(size_t)y * (w + 1) + x] = 1;
            }
        }
    }
    auto junc = [&](int x, int y) { return isJunc[(size_t)y * (w + 1) + x] != 0; };

    auto crackPoint = [&](int lx, int ly, int rx, int ry) -> Pt2 {
        Pt2 mid = {(float)(lx + rx + 1) * 0.5f, (float)(ly + ry + 1) * 0.5f};
        const uint32_t ra = at(lx, ly), rb = at(rx, ry);
        if (ra >= colours.size() || rb >= colours.size()) return mid;
        const Px3& ca = colours[ra];
        const Px3& cb = colours[rb];
        const float d0 = cb[0] - ca[0], d1 = cb[1] - ca[1], d2 = cb[2] - ca[2];
        const float dd = d0 * d0 + d1 * d1 + d2 * d2;
        if (dd < 1e-4f) return mid;
        auto frac = [&](int px, int py) {
            const Px3& q = c[(size_t)py * w + px];
            return std::clamp(((q[0] - ca[0]) * d0 + (q[1] - ca[1]) * d1 + (q[2] - ca[2]) * d2) / dd, 0.0f, 1.0f);
        };
        const float fl = frac(lx, ly), fr = frac(rx, ry);
        const float off = std::clamp((1.0f - fr) - fl, -0.5f, 0.5f);
        return {mid[0] + (float)(rx - lx) * off, mid[1] + (float)(ry - ly) * off};
    };

    static const int BACK[4] = {2, 3, 0, 1};
    auto walk = [&](int sx, int sy, int firstDir) {
        const bool open = junc(sx, sy);
        std::vector<Pt2> pts;
        if (open) pts.push_back({(float)sx, (float)sy});
        int cx = sx, cy = sy, d = firstDir;
        std::pair<uint32_t, uint32_t> side = {CO_OUT, CO_OUT};
        bool closed = !open;
        StepOut st;
        while (boundary(cx, cy, d, st)) {
            if (visited[st.id]) break;
            visited[st.id] = 1;
            if (pts.size() <= (size_t)(open ? 1 : 0)) side = {at(st.lx, st.ly), at(st.rx, st.ry)};
            pts.push_back(crackPoint(st.lx, st.ly, st.rx, st.ry));
            cx = st.tx; cy = st.ty;
            if (junc(cx, cy)) {
                pts.push_back({(float)cx, (float)cy});
                closed = false;
                break;
            }
            const int bk = BACK[d];
            int nextD = -1;
            for (int nd = 0; nd < 4; ++nd) {
                StepOut nxt;
                if (nd != bk && boundary(cx, cy, nd, nxt) && !visited[nxt.id]) { nextD = nd; break; }
            }
            if (nextD < 0) break;
            d = nextD;
        }
        if (pts.size() >= 2) {
            chains.push_back({std::move(pts), closed});
            sides.push_back(side);
        }
    };

    for (int y = 0; y <= h; ++y)
        for (int x = 0; x <= w; ++x)
            if (junc(x, y))
                for (int d = 0; d < 4; ++d) {
                    StepOut st;
                    if (boundary(x, y, d, st) && !visited[st.id]) walk(x, y, d);
                }
    for (int y = 0; y <= h; ++y)
        for (int x = 0; x <= w; ++x)
            for (int d : {0, 1}) {
                StepOut st;
                if (boundary(x, y, d, st) && !visited[st.id]) walk(x, y, d);
            }
}

static inline Pt2 ptSub(Pt2 a, Pt2 b) { return {a[0] - b[0], a[1] - b[1]}; }
static inline float ptLen(Pt2 a) { return std::sqrt(a[0] * a[0] + a[1] * a[1]); }
static inline int remMod(int a, int n) { int r = a % n; return r < 0 ? r + n : r; }

static double signedLoopArea(const std::vector<Pt2>& pts) {
    if (pts.empty()) return 0.0;
    const Pt2 o = pts[0];
    double s = 0.0;
    const size_t n = pts.size();
    for (size_t i = 0; i < n; ++i) {
        const Pt2& a = pts[i];
        const Pt2& b = pts[(i + 1) % n];
        const double ax = (double)a[0] - o[0], ay = (double)a[1] - o[1];
        const double bx = (double)b[0] - o[0], by = (double)b[1] - o[1];
        s += ax * by - bx * ay;
    }
    return s * 0.5;
}

static bool lineIntersect(Pt2 a0, Pt2 a1, Pt2 b0, Pt2 b1, Pt2& out) {
    const Pt2 da = ptSub(a1, a0), db = ptSub(b1, b0);
    const float den = da[0] * db[1] - da[1] * db[0];
    if (std::fabs(den) < 1e-6f) return false;
    const float t = ((b0[0] - a0[0]) * db[1] - (b0[1] - a0[1]) * db[0]) / den;
    out = {a0[0] + da[0] * t, a0[1] + da[1] * t};
    return true;
}

static void dpSimplify(const std::vector<Pt2>& p, size_t a0, size_t b0, float tol, std::vector<uint8_t>& marks) {
    std::vector<std::pair<size_t, size_t>> st;
    st.push_back({a0, b0});
    while (!st.empty()) {
        const auto [a, b] = st.back(); st.pop_back();
        if (b <= a + 1) continue;
        const Pt2 pa = p[a], d = ptSub(p[b], p[a]);
        const float l = ptLen(d);
        size_t bestI = a; float bestD = 0.0f;
        for (size_t i = a + 1; i < b; ++i) {
            const Pt2 e = ptSub(p[i], pa);
            const float dist = l < 1e-6f ? ptLen(e) : std::fabs(e[0] * d[1] - e[1] * d[0]) / l;
            if (dist > bestD) { bestD = dist; bestI = i; }
        }
        if (bestD > tol) {
            marks[bestI] = 1;
            st.push_back({a, bestI});
            st.push_back({bestI, b});
        }
    }
}

// after PhotoCraft (crates/algo/src/cutout/curves.rs fit)
static std::vector<Pt2> fitChain(const std::vector<Pt2>& original, bool closed, const CutoutSettings& s) {
    const int n = (int)original.size();
    if (n < 3) return original;

    // Round off
    std::vector<Pt2> pts = original;
    const int rr0 = s.rounding();
    if (rr0 > 0) {
        for (int pass = 0; pass < 2; ++pass) {
            const std::vector<Pt2> src = pts;
            for (int i = 0; i < n; ++i) {
                const int rr = closed ? std::min(rr0, (n - 1) / 2) : std::min({rr0, i, n - 1 - i});
                if (rr <= 0) continue;
                float sx = 0.0f, sy = 0.0f;
                for (int o = -rr; o <= rr; ++o) {
                    const Pt2& q = src[(size_t)remMod(i + o, n)];
                    sx += q[0]; sy += q[1];
                }
                const float k = (float)(2 * rr + 1);
                pts[(size_t)i] = {sx / k, sy / k};
            }
        }
    }

    auto at = [&](int i) { return pts[(size_t)remMod(i, n)]; };
    static const int K = 3;
    auto turn = [&](int i) {
        const Pt2 a = ptSub(at(i), at(i - K));
        const Pt2 b = ptSub(at(i + K), at(i));
        const float la = ptLen(a), lb = ptLen(b);
        if (la < 1e-6f || lb < 1e-6f) return 0.0f;
        return std::acos(std::clamp((a[0] * b[0] + a[1] * b[1]) / (la * lb), -1.0f, 1.0f));
    };

    const int sLo = closed ? 0 : K;
    const int sHi = closed ? n : (n - K);
    const float limit = s.cornerTurn();
    std::vector<int> corners;
    for (int i = sLo; i < sHi; ++i) {
        const float t = turn(i);
        if (t <= limit) continue;
        bool sharpest = true;
        for (int o = -K; o <= K; ++o) {
            if (o == 0) continue;
            const int j = i + o;
            if (!closed && (j < sLo || j >= sHi)) continue;
            const float tj = turn(j);
            if (!(tj < t || (tj == t && o > 0))) { sharpest = false; break; }
        }
        if (sharpest) corners.push_back(remMod(i, n));
    }

    std::vector<Pt2> p = pts;
    for (int i : corners) {
        Pt2 q;
        if (lineIntersect(at(i - K), at(i - 1), at(i + 1), at(i + K), q) && ptLen(ptSub(q, at(i))) <= 1.0f) {
            p[(size_t)i] = q;
        }
    }

    std::vector<int> keep = corners;
    if (!closed) { keep.push_back(0); keep.push_back(n - 1); }
    std::sort(keep.begin(), keep.end());
    keep.erase(std::unique(keep.begin(), keep.end()), keep.end());

    if (closed && keep.size() < 2) {
        const int a = keep.empty() ? 0 : keep[0];
        int far = n / 2; float bestD = -1.0f;
        for (int i = 0; i < n; ++i) {
            const float d = ptLen(ptSub(p[(size_t)i], p[(size_t)a]));
            if (d > bestD) { bestD = d; far = i; }
        }
        if (a == far) keep = {a, (a + n / 2) % n};
        else keep = {std::min(a, far), std::max(a, far)};
    }

    const float tol = s.tolerance();
    std::vector<int> verts;
    const size_t pieces = closed ? keep.size() : (keep.size() - 1);
    for (size_t k = 0; k < pieces; ++k) {
        const int a = keep[k];
        const int b = (k + 1 < keep.size()) ? keep[k + 1] : (keep[0] + n);
        verts.push_back(a);
        const int m = b - a + 1;
        std::vector<Pt2> seg((size_t)m);
        for (int i = 0; i < m; ++i) seg[(size_t)i] = p[(size_t)((a + i) % n)];
        std::vector<uint8_t> marks((size_t)m, 0);
        dpSimplify(seg, 0, (size_t)(m - 1), tol, marks);
        for (int i = 1; i + 1 < m; ++i) if (marks[(size_t)i]) verts.push_back((a + i) % n);
    }
    if (!closed) verts.push_back(n - 1);

    std::vector<Pt2> out;
    out.reserve(verts.size() + (closed ? 1 : 0));
    for (int i : verts) out.push_back(p[(size_t)i]);
    if (closed && !out.empty()) out.push_back(out[0]);
    if (closed) {
        const double before = signedLoopArea(original);
        const double after = signedLoopArea(out);
        if (before * after <= 0.0 || std::fabs(after) < std::fabs(before) * 0.5) {
            out = original;
            out.push_back(original[0]);
        }
    }
    return out;
}

// after PhotoCraft (crates/algo/src/cutout/fill.rs line & line_clipped)
static void fillLine(std::vector<float>& acc, int stride, int h, Pt2 p0, Pt2 p1) {
    if (p0[1] == p1[1]) return;
    float dir = 1.0f;
    if (p0[1] > p1[1]) { dir = -1.0f; std::swap(p0, p1); }
    const float dxdy = (p1[0] - p0[0]) / (p1[1] - p0[1]);
    float x = p0[0];
    const float ystart = std::max(0.0f, p0[1]);
    if (p0[1] < 0.0f) x -= p0[1] * dxdy;
    const float yend = std::min((float)h, p1[1]);
    if (ystart >= yend) return;
    const float maxX = (float)(stride - 1);
    const int y0i = (int)ystart;
    const int y1i = std::min(h, (int)std::ceil(yend));
    for (int y = y0i; y < y1i; ++y) {
        const size_t ls = (size_t)y * stride;
        const float dy = std::min((float)(y + 1), p1[1]) - std::max((float)y, p0[1]);
        const float xnext = x + dxdy * dy;
        const float d = dy * dir;
        float x0 = std::min(x, xnext), x1 = std::max(x, xnext);
        x0 = std::clamp(x0, 0.0f, maxX - 1.0f);
        x1 = std::clamp(x1, 0.0f, maxX - 1.0f);
        const float x0f = std::floor(x0);
        const int x0i = (int)x0f;
        const float x1c = std::ceil(x1);
        const int x1i = (int)x1c;
        if (x1i <= x0i + 1) {
            const float xmf = 0.5f * (x0 + x1) - x0f;
            acc[ls + x0i] += d - d * xmf;
            acc[ls + x0i + 1] += d * xmf;
        } else {
            const float sx = 1.0f / (x1 - x0);
            const float x0r = x0 - x0f;
            const float a0 = 0.5f * sx * (1.0f - x0r) * (1.0f - x0r);
            const float x1r = x1 - x1c + 1.0f;
            const float am = 0.5f * sx * x1r * x1r;
            acc[ls + x0i] += d * a0;
            if (x1i == x0i + 2) {
                acc[ls + x0i + 1] += d * (1.0f - a0 - am);
            } else {
                const float a1 = sx * (1.5f - x0r);
                acc[ls + x0i + 1] += d * (a1 - a0);
                for (int xi = x0i + 2; xi < x1i - 1; ++xi) acc[ls + xi] += d * sx;
                const float a2 = a1 + (float)(x1i - x0i - 3) * sx;
                acc[ls + x1i - 1] += d * (1.0f - a2 - am);
            }
            acc[ls + x1i] += d * am;
        }
        x = xnext;
    }
}

static void fillLineClipped(std::vector<float>& acc, int stride, int h, Pt2 a, Pt2 b) {
    if (!(std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(b[0]) && std::isfinite(b[1])) || a[1] == b[1]) return;
    const float wf = (float)(stride - 2);
    float buf[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    int n = 2;
    if (b[0] != a[0]) {
        for (float x : {0.0f, wf}) {
            const float t = (x - a[0]) / (b[0] - a[0]);
            if (t > 0.0f && t < 1.0f) buf[n++] = t;
        }
    }
    std::sort(buf, buf + n);
    for (int i = 0; i + 1 < n; ++i) {
        const Pt2 p = {a[0] + (b[0] - a[0]) * buf[i], a[1] + (b[1] - a[1]) * buf[i]};
        const Pt2 q = {a[0] + (b[0] - a[0]) * buf[i + 1], a[1] + (b[1] - a[1]) * buf[i + 1]};
        const float mx = 0.5f * (p[0] + q[0]);
        if (mx >= wf) continue;
        if (mx < 0.0f) fillLine(acc, stride, h, {0.0f, p[1]}, {0.0f, q[1]});
        else fillLine(acc, stride, h, {std::clamp(p[0], 0.0f, wf), p[1]}, {std::clamp(q[0], 0.0f, wf), q[1]});
    }
}

} // namespace

// after PhotoCraft (crates/algo/src/cutout/mod.rs trace & render)
void fxCutoutRGB(std::vector<std::array<float, 3>>& rgb, int w, int h, int levels, float simplicity, float fidelity) {
    if (w <= 0 || h <= 0 || (int)rgb.size() != w * h) return;
    CutoutSettings s{std::clamp(levels, 2, 8), simplicity, fidelity};
    for (auto& p : rgb) for (int k = 0; k < 3; ++k) if (!std::isfinite(p[k])) p[k] = 0.0f;

    std::vector<uint8_t> labels((size_t)w * h);
    for (size_t i = 0; i < rgb.size(); ++i) labels[i] = toneBand(rgb[i], s.levels);

    std::vector<uint32_t> comp;
    const int nComp = findComponents(labels, w, h, comp);
    std::vector<uint32_t> reg;
    std::vector<Px3> colours;
    mergeRegions(comp, nComp, rgb, w, h, s, reg, colours);

    std::vector<Chain> rawChains;
    std::vector<std::pair<uint32_t, uint32_t>> sides;
    followEdges(reg, colours, rgb, w, h, rawChains, sides);

    std::vector<std::vector<Pt2>> chains(rawChains.size());
    std::vector<std::array<float, 4>> cbox(rawChains.size());
    for (size_t i = 0; i < rawChains.size(); ++i) {
        chains[i] = fitChain(rawChains[i].pts, rawChains[i].closed, s);
        std::array<float, 4> b = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                                  -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
        for (const Pt2& pt : chains[i]) {
            b[0] = std::min(b[0], pt[0]); b[1] = std::min(b[1], pt[1]);
            b[2] = std::max(b[2], pt[0]); b[3] = std::max(b[3], pt[1]);
        }
        cbox[i] = b;
    }

    struct Region {
        Px3 colour;
        std::array<float, 4> bbox;
        std::vector<std::pair<uint32_t, bool>> edges;
    };
    std::vector<Region> regions(colours.size());
    for (size_t i = 0; i < colours.size(); ++i) {
        regions[i].colour = colours[i];
        regions[i].bbox = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                           -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    }
    for (size_t k = 0; k < sides.size(); ++k) {
        const uint32_t L = sides[k].first, R = sides[k].second;
        if (L < regions.size()) {
            regions[L].edges.push_back({(uint32_t)k, false});
            for (int m = 0; m < 2; ++m) regions[L].bbox[m] = std::min(regions[L].bbox[m], cbox[k][m]);
            for (int m = 2; m < 4; ++m) regions[L].bbox[m] = std::max(regions[L].bbox[m], cbox[k][m]);
        }
        if (R < regions.size()) {
            regions[R].edges.push_back({(uint32_t)k, true});
            for (int m = 0; m < 2; ++m) regions[R].bbox[m] = std::min(regions[R].bbox[m], cbox[k][m]);
            for (int m = 2; m < 4; ++m) regions[R].bbox[m] = std::max(regions[R].bbox[m], cbox[k][m]);
        }
    }

    std::vector<Px3> col((size_t)w * h, {0.0f, 0.0f, 0.0f});
    std::vector<float> weight((size_t)w * h, 0.0f);
    const int stride = w + 2;
    std::vector<float> acc((size_t)stride * h, 0.0f);
    for (const Region& g : regions) {
        if (g.bbox[2] <= 0.0f || g.bbox[0] >= (float)w || g.bbox[3] <= 0.0f || g.bbox[1] >= (float)h) continue;
        for (const auto& [k, rev] : g.edges) {
            const auto& pts = chains[k];
            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                const Pt2 a = rev ? pts[i + 1] : pts[i];
                const Pt2 z = rev ? pts[i] : pts[i + 1];
                fillLineClipped(acc, stride, h, a, z);
            }
        }
        const int y0 = std::max(0, (int)std::floor(g.bbox[1]));
        const int y1 = std::min(h, (int)std::ceil(g.bbox[3]));
        const int xe = std::min(w, (int)std::ceil(g.bbox[2]) + 1);
        for (int y = y0; y < y1; ++y) {
            float* row = &acc[(size_t)y * stride];
            float sum = 0.0f;
            for (int x = 0; x < xe; ++x) {
                sum += row[x];
                const float cov = std::min(1.0f, std::fabs(sum));
                if (cov > 0.0f) {
                    const size_t i = (size_t)y * w + x;
                    col[i][0] += g.colour[0] * cov;
                    col[i][1] += g.colour[1] * cov;
                    col[i][2] += g.colour[2] * cov;
                    weight[i] += cov;
                }
            }
            std::fill(row, row + stride, 0.0f);
        }
    }
    for (size_t i = 0; i < col.size(); ++i) {
        if (weight[i] > 1e-6f) {
            rgb[i] = {col[i][0] / weight[i], col[i][1] / weight[i], col[i][2] / weight[i]};
        }
    }
}
