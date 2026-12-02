// Chimera - Filter > Liquify ported from PhotoCraft (crates/algo/src/liquify.rs, MIT OR Apache-2.0):
//   - Dense inverse displacement grid (auto_cell 2px/4px) + freeze mask
//   - All 15 Liquify tools (Forward Warp, Reconstruct, Smooth, Twirl CW/CCW, Pucker, Bloat,
//     Push Left, Freeze, Thaw, Lasso Mask, Reconstruct All, Mask All, Mask None, Invert Mask)
//   - Smooth density falloff (1-t^2)^3 .. (1-t^4)^2, constant dab spacing along strokes
//   - Catmull-Rom bicubic field upsampling + premultiplied bicubic source resampling
#include "filters.h"
#include "doc.h"
#include "imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

template <class F> static void lqParallelRows(int h, const F& fn) {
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

static inline bool lqIsGlobal(int tool) {
    return tool == FX_LIQ_RECONSTRUCT_ALL || tool == FX_LIQ_FREEZE_ALL || tool == FX_LIQ_THAW_ALL || tool == FX_LIQ_INVERT_FREEZE;
}
static inline bool lqIsStationary(int tool) {
    return tool != FX_LIQ_FORWARD_WARP && tool != FX_LIQ_PUSH_LEFT && tool != FX_LIQ_LASSO_MASK;
}
static inline double lqDabSpacing(double r) { return std::max(0.5, r * 0.05); }
static inline double lqMovingWeight(double r) { return lqDabSpacing(r) / std::max(0.5, r * 0.2); }

// after PhotoCraft (crates/algo/src/liquify.rs falloff)
double fxLiquifyFalloff(double t2, double density) {
    t2 = std::clamp(t2, 0.0, 1.0);
    density = std::isnan(density) ? 0.5 : std::clamp(density, 0.0, 1.0);
    const double om = 1.0 - t2;
    const double feathered = om * om * om;
    const double om4 = 1.0 - t2 * t2;
    const double dense = om4 * om4;
    return feathered + (dense - feathered) * density;
}

static std::array<double, 2> lqBilinear(const std::vector<std::array<float, 2>>& d, int w, int h, double gx, double gy) {
    if (!(gx > -1.0 && gy > -1.0 && gx < (double)w && gy < (double)h)) return {0.0, 0.0};
    gx = std::clamp(gx, 0.0, (double)(w - 1));
    gy = std::clamp(gy, 0.0, (double)(h - 1));
    const int i = std::min((int)gx, std::max(0, w - 2));
    const int j = std::min((int)gy, std::max(0, h - 2));
    const double fx = gx - (double)i, fy = gy - (double)j;
    const int i1 = std::min(i + 1, w - 1), j1 = std::min(j + 1, h - 1);
    const auto a = d[(size_t)j * w + i], b = d[(size_t)j * w + i1];
    const auto c = d[(size_t)j1 * w + i], e = d[(size_t)j1 * w + i1];
    auto lerp2 = [&](int k) {
        return ((double)a[k] * (1.0 - fx) + (double)b[k] * fx) * (1.0 - fy) +
               ((double)c[k] * (1.0 - fx) + (double)e[k] * fx) * fy;
    };
    return {lerp2(0), lerp2(1)};
}

static inline std::array<double, 4> lqCatmullRom(double t) {
    const double t2 = t * t, t3 = t2 * t;
    return {
        -0.5 * t3 + t2 - 0.5 * t,
        1.5 * t3 - 2.5 * t2 + 1.0,
        -1.5 * t3 + 2.0 * t2 + 0.5 * t,
        0.5 * t3 - 0.5 * t2
    };
}

// after PhotoCraft (crates/algo/src/liquify.rs auto_cell)
double FxLiquifyField::autoCell(FxBox b) {
    const int64_t area = (int64_t)std::max(0, b.x1 - b.x0) * std::max(0, b.y1 - b.y0);
    return area <= 4200000 ? 2.0 : 4.0;
}

// after PhotoCraft (crates/algo/src/liquify.rs LiquifyField::new)
FxLiquifyField::FxLiquifyField(FxBox b, double cellSize) : bounds(b) {
    cell = std::clamp(std::isfinite(cellSize) ? cellSize : 2.0, 1.0, 64.0);
    const double bw = (double)std::max(0, b.x1 - b.x0);
    const double bh = (double)std::max(0, b.y1 - b.y0);
    auto calc = [&](double c) {
        w = (int)std::ceil(bw / c) + 2;
        h = (int)std::ceil(bh / c) + 2;
    };
    calc(cell);
    while ((int64_t)w * h > (1ll << 24)) {
        cell *= 2.0;
        calc(cell);
    }
    d.assign((size_t)w * h, {0.0f, 0.0f});
    freeze.assign((size_t)w * h, 0.0f);
}

bool FxLiquifyField::isIdentity() const {
    for (const auto& v : d) if (v[0] != 0.0f || v[1] != 0.0f) return false;
    return true;
}

float FxLiquifyField::maxDisplacement() const {
    float mx = 0.0f;
    for (const auto& v : d) mx = std::max(mx, std::hypot(v[0], v[1]));
    return mx;
}

std::array<double, 2> FxLiquifyField::sample(double x, double y) const {
    const double gx = (x - (double)bounds.x0 - 0.5) / cell;
    const double gy = (y - (double)bounds.y0 - 0.5) / cell;
    return lqBilinear(d, w, h, gx, gy);
}

float FxLiquifyField::freezeAt(double x, double y) const {
    const double gx = std::clamp((x - (double)bounds.x0 - 0.5) / cell, 0.0, (double)(w - 1));
    const double gy = std::clamp((y - (double)bounds.y0 - 0.5) / cell, 0.0, (double)(h - 1));
    const int i = std::min((int)gx, std::max(0, w - 2));
    const int j = std::min((int)gy, std::max(0, h - 2));
    const float fx = (float)(gx - (double)i), fy = (float)(gy - (double)j);
    const int i1 = std::min(i + 1, w - 1), j1 = std::min(j + 1, h - 1);
    return (freeze[(size_t)j * w + i] * (1.0f - fx) + freeze[(size_t)j * w + i1] * fx) * (1.0f - fy) +
           (freeze[(size_t)j1 * w + i] * (1.0f - fx) + freeze[(size_t)j1 * w + i1] * fx) * fy;
}

void FxLiquifyField::applyLasso(const FxLiquifyStroke& s) {
    std::vector<std::array<double, 2>> poly;
    for (const auto& pt : s.points) {
        if (std::isfinite(pt[0]) && std::isfinite(pt[1])) poly.push_back({pt[0], pt[1]});
    }
    if (poly.size() < 3 || w <= 0 || h <= 0) return;
    double py0 = std::numeric_limits<double>::infinity(), py1 = -std::numeric_limits<double>::infinity();
    for (const auto& p : poly) { py0 = std::min(py0, p[1]); py1 = std::max(py1, p[1]); }
    const int j0 = std::max(0, (int)std::ceil((py0 - (double)bounds.y0 - 0.5) / cell));
    const int j1 = std::min(h - 1, (int)std::floor((py1 - (double)bounds.y0 - 0.5) / cell));
    if (j1 < j0) return;
    const float val = s.amount > 0.5 ? 1.0f : 0.0f;
    std::vector<double> xs;
    for (int j = j0; j <= j1; ++j) {
        const double y = (double)bounds.y0 + 0.5 + (double)j * cell;
        xs.clear();
        auto prev = poly.back();
        for (const auto& a : poly) {
            if ((a[1] > y) != (prev[1] > y)) {
                xs.push_back(a[0] + (y - a[1]) * (prev[0] - a[0]) / (prev[1] - a[1]));
            }
            prev = a;
        }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int i0 = std::max(0, (int)std::ceil((xs[k] - (double)bounds.x0 - 0.5) / cell));
            const int i1 = std::min(w - 1, (int)std::ceil((xs[k + 1] - (double)bounds.x0 - 0.5) / cell) - 1);
            for (int i = i0; i <= i1; ++i) freeze[(size_t)j * w + i] = val;
        }
    }
}

void FxLiquifyField::dab(const FxLiquifyStroke& s, double cx, double cy, double ddx, double ddy, double pointPressure, double weight) {
    if (s.tool == FX_LIQ_LASSO_MASK) return;
    const double r = std::max(0.5, s.size * 0.5);
    const double strength = std::clamp(s.pressure / 100.0, 0.0, 1.0) * std::clamp(pointPressure, 0.0, 1.0) * weight;
    const double rate = std::clamp(s.rate / 100.0, 0.0, 1.0);
    const double density = std::clamp(s.density / 100.0, 0.0, 1.0);
    if (strength <= 0.0 || !std::isfinite(cx) || !std::isfinite(cy)) return;

    const double gx0 = (cx - r - (double)bounds.x0 - 0.5) / cell;
    const double gy0 = (cy - r - (double)bounds.y0 - 0.5) / cell;
    const double gx1 = (cx + r - (double)bounds.x0 - 0.5) / cell;
    const double gy1 = (cy + r - (double)bounds.y0 - 0.5) / cell;
    if (!(std::ceil(gx1) >= 0.0 && std::ceil(gy1) >= 0.0 && std::floor(gx0) <= (double)(w - 1) && std::floor(gy0) <= (double)(h - 1))) return;
    const int i0 = (int)std::max(0.0, std::floor(gx0));
    const int j0 = (int)std::max(0.0, std::floor(gy0));
    const int i1 = (int)std::min((double)(w - 1), std::ceil(gx1));
    const int j1 = (int)std::min((double)(h - 1), std::ceil(gy1));
    if (i0 > i1 || j0 > j1) return;

    const int m = (int)std::ceil((std::max(std::fabs(ddx), std::fabs(ddy)) + r * 0.2) / cell) + 2;
    const int si0 = std::max(0, i0 - m), sj0 = std::max(0, j0 - m);
    const int si1 = std::min(w - 1, i1 + m), sj1 = std::min(h - 1, j1 + m);
    const int sw = si1 - si0 + 1, sh = sj1 - sj0 + 1;
    std::vector<std::array<float, 2>> snap((size_t)sw * sh);
    for (int j = sj0; j <= sj1; ++j) {
        std::memcpy(&snap[(size_t)(j - sj0) * sw], &d[(size_t)j * w + si0], (size_t)sw * sizeof(std::array<float, 2>));
    }

    auto readOld = [&](double gx, double gy) -> std::array<double, 2> {
        const double lx = gx - (double)si0, ly = gy - (double)sj0;
        if (lx >= 0.0 && ly >= 0.0 && lx <= (double)(sw - 1) && ly <= (double)(sh - 1)) return lqBilinear(snap, sw, sh, lx, ly);
        return lqBilinear(d, w, h, gx, gy);
    };

    const double invCell = 1.0 / cell;
    std::vector<std::array<float, 2>> nextD = d;
    std::vector<float> nextF = freeze;
    const int nRows = j1 - j0 + 1;

    lqParallelRows(nRows, [&](int rj) {
        const int j = j0 + rj;
        const double py = (double)bounds.y0 + 0.5 + (double)j * cell;
        for (int i = i0; i <= i1; ++i) {
            const double px = (double)bounds.x0 + 0.5 + (double)i * cell;
            const double dx = px - cx, dy = py - cy;
            const double t2 = (dx * dx + dy * dy) / (r * r);
            if (!std::isfinite(t2) || t2 >= 1.0) continue;
            const double fall = fxLiquifyFalloff(t2, density);
            const size_t idx = (size_t)j * w + i;
            const double kRaw = strength * fall;

            if (s.tool == FX_LIQ_FREEZE || s.tool == FX_LIQ_THAW) {
                const double fv = freeze[idx];
                nextF[idx] = (float)(s.tool == FX_LIQ_FREEZE ? std::min(1.0, fv + kRaw) : std::max(0.0, fv - kRaw));
                continue;
            }
            const double k = kRaw * (1.0 - (double)freeze[idx]);
            if (k <= 0.0) continue;

            const auto cur = d[idx];
            if (s.tool == FX_LIQ_RECONSTRUCT) {
                const float a = (float)(1.0 - k * (0.1 + 0.4 * rate));
                nextD[idx] = {cur[0] * a, cur[1] * a};
            } else if (s.tool == FX_LIQ_SMOOTH) {
                static const int NB[8][2] = {{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1}};
                float mx = 0.0f, my = 0.0f;
                for (int u = 0; u < 8; ++u) {
                    const int sx = std::clamp(i - si0 + NB[u][0], 0, sw - 1);
                    const int sy = std::clamp(j - sj0 + NB[u][1], 0, sh - 1);
                    const auto v = snap[(size_t)sy * sw + sx];
                    mx += v[0] * 0.125f; my += v[1] * 0.125f;
                }
                const float a = (float)(k * (0.1 + 0.4 * rate));
                nextD[idx] = {cur[0] + (mx - cur[0]) * a, cur[1] + (my - cur[1]) * a};
            } else {
                double qx = px, qy = py;
                if (s.tool == FX_LIQ_FORWARD_WARP) {
                    qx = px - k * ddx; qy = py - k * ddy;
                } else if (s.tool == FX_LIQ_PUSH_LEFT) {
                    qx = px - k * ddy; qy = py + k * ddx;
                } else if (s.tool == FX_LIQ_TWIRL_CW || s.tool == FX_LIQ_TWIRL_CCW) {
                    const double th = k * rate * 0.12 * (s.tool == FX_LIQ_TWIRL_CW ? 1.0 : -1.0);
                    const double sn = std::sin(-th), cs = std::cos(-th);
                    qx = cx + dx * cs - dy * sn;
                    qy = cy + dx * sn + dy * cs;
                } else if (s.tool == FX_LIQ_PUCKER) {
                    const double a = 1.0 + k * rate * 0.06;
                    qx = cx + dx * a; qy = cy + dy * a;
                } else { // FX_LIQ_BLOAT
                    const double a = 1.0 - k * rate * 0.06;
                    qx = cx + dx * a; qy = cy + dy * a;
                }
                const auto dq = readOld((qx - px) * invCell + (double)i, (qy - py) * invCell + (double)j);
                nextD[idx] = {(float)(qx + dq[0] - px), (float)(qy + dq[1] - py)};
            }
        }
    });
    d.swap(nextD);
    freeze.swap(nextF);
}

// after PhotoCraft (crates/algo/src/liquify.rs LiquifyField::apply_stroke)
void FxLiquifyField::applyStroke(const FxLiquifyStroke& s) {
    if (s.tool == FX_LIQ_LASSO_MASK) { applyLasso(s); return; }
    if (s.tool == FX_LIQ_RECONSTRUCT_ALL) {
        const float k = (float)std::clamp(s.amount / 100.0, 0.0, 1.0);
        for (size_t i = 0; i < d.size(); ++i) {
            const float m = 1.0f - k * (1.0f - freeze[i]);
            d[i][0] *= m; d[i][1] *= m;
        }
        return;
    }
    if (s.tool == FX_LIQ_FREEZE_ALL) { std::fill(freeze.begin(), freeze.end(), 1.0f); return; }
    if (s.tool == FX_LIQ_THAW_ALL) { std::fill(freeze.begin(), freeze.end(), 0.0f); return; }
    if (s.tool == FX_LIQ_INVERT_FREEZE) { for (float& f : freeze) f = 1.0f - f; return; }
    if (s.points.empty()) return;

    const bool stat = lqIsStationary(s.tool);
    const double r = std::max(0.5, s.size * 0.5);
    const double spacing = lqDabSpacing(r);
    const double wt = stat ? lqMovingWeight(r) : 1.0;

    auto p0 = s.points[0];
    double lastDabX = p0[0], lastDabY = p0[1], carry = 0.0;
    if (stat) dab(s, p0[0], p0[1], 0.0, 0.0, p0[2], 1.0);

    for (size_t pi = 0; pi + 1 < s.points.size(); ++pi) {
        const auto a = s.points[pi], b = s.points[pi + 1];
        const double dx = b[0] - a[0], dy = b[1] - a[1];
        const double len = std::hypot(dx, dy);
        if (len == 0.0) {
            if (stat) dab(s, b[0], b[1], 0.0, 0.0, b[2], 1.0);
            continue;
        }
        if (!std::isfinite(len)) continue;
        const double first = std::clamp(spacing - carry, 0.0, spacing);
        const double slack = spacing * 1e-6;
        if (first > len + slack) { carry += len; continue; }
        const int lastK = std::max(0, (int)std::floor((len - first + slack) / spacing));
        double prevX = lastDabX, prevY = lastDabY;
        for (int k = 0; k <= lastK; ++k) {
            const double dist = std::min(len, first + (double)k * spacing);
            const double cx = a[0] + dx * dist / len;
            const double cy = a[1] + dy * dist / len;
            const double ddx = cx - prevX, ddy = cy - prevY;
            const double pr = a[2] + (b[2] - a[2]) * dist / len;
            dab(s, stat ? cx : prevX, stat ? cy : prevY, ddx, ddy, pr, wt);
            prevX = cx; prevY = cy;
        }
        const double last = std::min(len, first + (double)lastK * spacing);
        lastDabX = a[0] + dx * last / len;
        lastDabY = a[1] + dy * last / len;
        carry = std::clamp(len - last, 0.0, spacing);
    }
}

// after PhotoCraft (crates/algo/src/liquify.rs apply_liquify)
void fxLiquifyApply(Work& w, const FxLiquifyField& field) {
    if (w.w <= 0 || w.h <= 0 || field.isIdentity()) return;
    const int W = w.w, H = w.h;
    const FxBox b = field.bounds;

    // Premultiplied source copy
    std::vector<float> src((size_t)W * H * 4);
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        const float a = w.px[i * 4 + 3];
        src[i * 4 + 0] = w.px[i * 4 + 0] * a;
        src[i * 4 + 1] = w.px[i * 4 + 1] * a;
        src[i * 4 + 2] = w.px[i * 4 + 2] * a;
        src[i * 4 + 3] = a;
    }

    bool hasFreeze = false;
    for (float f : field.freeze) if (f > 0.0f) { hasFreeze = true; break; }

    struct Tap { int idx; double w; };
    auto cubicTaps = [](double g, int len) -> std::array<Tap, 4> {
        const double fl = std::floor(g);
        const int i = (int)fl;
        const auto wt = lqCatmullRom(g - fl);
        return {{
            {std::clamp(i - 1, 0, len - 1), wt[0]},
            {std::clamp(i,     0, len - 1), wt[1]},
            {std::clamp(i + 1, 0, len - 1), wt[2]},
            {std::clamp(i + 2, 0, len - 1), wt[3]},
        }};
    };

    std::vector<std::array<Tap, 4>> colTaps((size_t)W);
    for (int x = 0; x < W; ++x) {
        const double px = (double)x + 0.5;
        colTaps[(size_t)x] = cubicTaps((px - (double)b.x0 - 0.5) / field.cell, field.w);
    }

    auto snap = [](double t) { return std::fabs(t - std::round(t)) < 1e-7 ? std::round(t) : t; };

    lqParallelRows(H, [&](int y) {
        const double py = (double)y + 0.5;
        const auto ys = cubicTaps((py - (double)b.y0 - 0.5) / field.cell, field.h);
        for (int x = 0; x < W; ++x) {
            const double px = (double)x + 0.5;
            const auto& xs = colTaps[(size_t)x];
            double dx = 0.0, dy = 0.0;
            for (const auto& ty : ys) {
                const size_t row = (size_t)ty.idx * field.w;
                for (const auto& tx : xs) {
                    const double k = tx.w * ty.w;
                    dx += (double)field.d[row + tx.idx][0] * k;
                    dy += (double)field.d[row + tx.idx][1] * k;
                }
            }
            if (hasFreeze) {
                const double mask = std::clamp((double)field.freezeAt(px, py), 0.0, 1.0);
                if (mask > 0.0) {
                    const auto lin = field.sample(px, py);
                    dx = dx * (1.0 - mask) + lin[0] * mask;
                    dy = dy * (1.0 - mask) + lin[1] * mask;
                }
            }
            if (dx == 0.0 && dy == 0.0) continue;
            const double u = snap((double)x + dx);
            const double v = snap((double)y + dy);
            const int ix = (int)std::floor(u), iy = (int)std::floor(v);
            const auto wx = lqCatmullRom(u - (double)ix);
            const auto wy = lqCatmullRom(v - (double)iy);
            double acc[4] = {0, 0, 0, 0};
            for (int j = 0; j < 4; ++j) {
                const int sy = std::clamp(iy - 1 + j, 0, H - 1);
                for (int i = 0; i < 4; ++i) {
                    const double k = wx[i] * wy[j];
                    if (k == 0.0) continue;
                    const int sx = std::clamp(ix - 1 + i, 0, W - 1);
                    const float* sp = &src[((size_t)sy * W + sx) * 4];
                    for (int c = 0; c < 4; ++c) acc[c] += (double)sp[c] * k;
                }
            }
            float* dst = w.at(x, y);
            const double al = std::clamp(acc[3], 0.0, 1.0);
            dst[3] = (float)al;
            if (al > 0.0) {
                for (int c = 0; c < 3; ++c) dst[c] = (float)std::clamp(acc[c] / al, 0.0, 1.0);
            } else {
                dst[0] = dst[1] = dst[2] = 0.0f;
            }
        }
    });
}

// Pack/unpack Liquify strokes in FilterRecord (extraI = [tool, nPts, ...], extraF = [size, density, pressure, rate, amount, x0, y0, p0, ...])
void packLiquifyStrokes(FilterRecord& r, const std::vector<FxLiquifyStroke>& strokes) {
    r.extraI.clear();
    r.extraF.clear();
    for (const auto& s : strokes) {
        r.extraI.push_back(s.tool);
        r.extraI.push_back((int)s.points.size());
        r.extraF.push_back((float)s.size);
        r.extraF.push_back((float)s.density);
        r.extraF.push_back((float)s.pressure);
        r.extraF.push_back((float)s.rate);
        r.extraF.push_back((float)s.amount);
        for (const auto& pt : s.points) {
            r.extraF.push_back((float)pt[0]);
            r.extraF.push_back((float)pt[1]);
            r.extraF.push_back((float)pt[2]);
        }
    }
}

std::vector<FxLiquifyStroke> unpackLiquifyStrokes(const FilterRecord& r) {
    std::vector<FxLiquifyStroke> out;
    size_t fi = 0;
    for (size_t ii = 0; ii + 1 < r.extraI.size(); ii += 2) {
        if (fi + 5 > r.extraF.size()) break;
        FxLiquifyStroke s;
        s.tool = r.extraI[ii];
        const int nPts = std::max(0, r.extraI[ii + 1]);
        s.size = r.extraF[fi++];
        s.density = r.extraF[fi++];
        s.pressure = r.extraF[fi++];
        s.rate = r.extraF[fi++];
        s.amount = r.extraF[fi++];
        for (int k = 0; k < nPts && fi + 3 <= r.extraF.size(); ++k) {
            const double x = r.extraF[fi++], y = r.extraF[fi++], p = r.extraF[fi++];
            s.points.push_back({x, y, p});
        }
        out.push_back(std::move(s));
    }
    return out;
}

bool drawLiquifyDialogUI(FilterRecord& r, const Doc& doc) {
    bool ch = false;
    static const char* TOOLS[10] = {
        "Forward Warp", "Reconstruct", "Smooth", "Twirl Clockwise", "Twirl Counterclockwise",
        "Pucker", "Bloat", "Push Left", "Freeze Mask", "Thaw Mask"
    };
    ch |= ImGui::Combo("Tool", &r.pi[0], TOOLS, 10);
    ImGui::SliderFloat("Brush Size (px)", &r.pf[0], 5.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Brush Density", &r.pf[1], 0.0f, 100.0f, "%.0f");
    ImGui::SliderFloat("Brush Pressure", &r.pf[2], 1.0f, 100.0f, "%.0f");
    ImGui::SliderFloat("Brush Rate", &r.pf[3], 1.0f, 100.0f, "%.0f");

    auto strokes = unpackLiquifyStrokes(r);

    // Interactive stroke pad (maps directly onto document coordinates with live canvas preview)
    ImGui::SeparatorText("Paint Liquify Strokes (drag below)");
    const float aspect = doc.h > 0 ? (float)doc.w / (float)doc.h : 1.0f;
    const float padW = 260.0f;
    const float padH = std::clamp(padW / std::max(0.25f, aspect), 100.0f, 220.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##liqPad", ImVec2(padW, padH));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + padW, p0.y + padH), IM_COL32(34, 34, 38, 255));
    dl->AddRect(p0, ImVec2(p0.x + padW, p0.y + padH), IM_COL32(100, 100, 110, 255));
    // Reference grid
    for (int i = 1; i < 4; ++i) {
        dl->AddLine(ImVec2(p0.x + padW * i / 4.0f, p0.y), ImVec2(p0.x + padW * i / 4.0f, p0.y + padH), IM_COL32(55, 55, 62, 255));
        dl->AddLine(ImVec2(p0.x, p0.y + padH * i / 4.0f), ImVec2(p0.x + padW, p0.y + padH * i / 4.0f), IM_COL32(55, 55, 62, 255));
    }
    // Draw existing stroke paths
    for (const auto& s : strokes) {
        const ImU32 col = (s.tool == FX_LIQ_FREEZE) ? IM_COL32(220, 70, 70, 200) :
                          (s.tool == FX_LIQ_THAW) ? IM_COL32(90, 210, 120, 200) : IM_COL32(100, 180, 255, 220);
        for (size_t k = 0; k + 1 < s.points.size(); ++k) {
            const float x1 = p0.x + (float)(s.points[k][0] / std::max(1, doc.w)) * padW;
            const float y1 = p0.y + (float)(s.points[k][1] / std::max(1, doc.h)) * padH;
            const float x2 = p0.x + (float)(s.points[k + 1][0] / std::max(1, doc.w)) * padW;
            const float y2 = p0.y + (float)(s.points[k + 1][1] / std::max(1, doc.h)) * padH;
            dl->AddLine(ImVec2(x1, y1), ImVec2(x2, y2), col, 2.0f);
        }
    }
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (hovered || active) {
        const float rPx = (r.pf[0] * 0.5f) / (float)std::max(1, doc.w) * padW;
        dl->AddCircle(mouse, std::max(3.0f, rPx), IM_COL32(255, 255, 255, 180));
    }
    if (ImGui::IsItemActivated()) {
        FxLiquifyStroke st;
        st.tool = r.pi[0];
        st.size = r.pf[0]; st.density = r.pf[1]; st.pressure = r.pf[2]; st.rate = r.pf[3];
        const double dx = std::clamp((double)(mouse.x - p0.x) / padW, 0.0, 1.0) * doc.w;
        const double dy = std::clamp((double)(mouse.y - p0.y) / padH, 0.0, 1.0) * doc.h;
        st.points.push_back({dx, dy, 1.0});
        strokes.push_back(std::move(st));
        ch = true;
    } else if (active && !strokes.empty()) {
        const double dx = std::clamp((double)(mouse.x - p0.x) / padW, 0.0, 1.0) * doc.w;
        const double dy = std::clamp((double)(mouse.y - p0.y) / padH, 0.0, 1.0) * doc.h;
        auto& pts = strokes.back().points;
        if (pts.empty() || std::hypot(dx - pts.back()[0], dy - pts.back()[1]) >= 2.0) {
            pts.push_back({dx, dy, 1.0});
            ch = true;
        }
    }

    ImGui::SliderFloat("Reconstruct Amount", &r.pf[4], 0.0f, 100.0f, "%.0f%%");
    if (ImGui::Button("Reconstruct")) {
        FxLiquifyStroke st; st.tool = FX_LIQ_RECONSTRUCT_ALL; st.amount = r.pf[4];
        strokes.push_back(std::move(st)); ch = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Mask All")) {
        FxLiquifyStroke st; st.tool = FX_LIQ_FREEZE_ALL; strokes.push_back(std::move(st)); ch = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Mask None")) {
        FxLiquifyStroke st; st.tool = FX_LIQ_THAW_ALL; strokes.push_back(std::move(st)); ch = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Invert")) {
        FxLiquifyStroke st; st.tool = FX_LIQ_INVERT_FREEZE; strokes.push_back(std::move(st)); ch = true;
    }
    if (ImGui::Button("Undo Stroke") && !strokes.empty()) { strokes.pop_back(); ch = true; }
    ImGui::SameLine();
    if (ImGui::Button("Reset All") && !strokes.empty()) { strokes.clear(); ch = true; }
    ImGui::TextDisabled("Strokes recorded: %d", (int)strokes.size());

    packLiquifyStrokes(r, strokes);
    return ch;
}
