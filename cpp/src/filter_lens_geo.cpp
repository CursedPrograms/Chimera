// Chimera - Geometric Studio Filters ported from PhotoCraft:
//   - Lens Correction (crates/algo/src/lens.rs)
//   - Adaptive Wide Angle (crates/algo/src/wideangle.rs & photo_util.rs)
//   - Vanishing Point (crates/algo/src/vanishing.rs)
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

static const double LG_PI = 3.14159265358979323846;
static const double LG_TAU = 6.28318530717958647692;

template <class F> static void lgParallelRows(int h, const F& fn) {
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

static inline std::array<float, 4> lgCatmullRomF(float t) {
    const float t2 = t * t, t3 = t2 * t;
    return {
        -0.5f * t3 + t2 - 0.5f * t,
        1.5f * t3 - 2.5f * t2 + 1.0f,
        -1.5f * t3 + 2.0f * t2 + 0.5f * t,
        0.5f * t3 - 0.5f * t2
    };
}

// ===========================================================================
// 1. Lens Correction (crates/algo/src/lens.rs)
// ===========================================================================

// after PhotoCraft (crates/algo/src/lens.rs generic_profile)
FxLensProfile fxLensGenericProfile(double focal35mm) {
    static const double TABLE[7][5] = {
        {12.0, -0.16,  0.04,  -0.60, 0.15},
        {16.0, -0.11,  0.025, -0.50, 0.12},
        {24.0, -0.06,  0.012, -0.38, 0.08},
        {35.0, -0.025, 0.004, -0.28, 0.05},
        {50.0,  0.0,   0.0,   -0.22, 0.04},
        {85.0,  0.012, 0.0,   -0.16, 0.02},
        {200.0, 0.02,  0.0,   -0.10, 0.01},
    };
    const double f = std::clamp(std::isfinite(focal35mm) ? focal35mm : 35.0, TABLE[0][0], TABLE[6][0]);
    int k = 5;
    for (int i = 0; i < 6; ++i) {
        if (f <= TABLE[i + 1][0]) { k = i; break; }
    }
    const double t = (std::log(f) - std::log(TABLE[k][0])) / (std::log(TABLE[k + 1][0]) - std::log(TABLE[k][0]));
    auto lerp = [&](double a, double b) { return a + (b - a) * t; };
    FxLensProfile prof;
    prof.k1 = lerp(TABLE[k][1], TABLE[k + 1][1]);
    prof.k2 = lerp(TABLE[k][2], TABLE[k + 1][2]);
    prof.vignette[0] = lerp(TABLE[k][3], TABLE[k + 1][3]);
    prof.vignette[1] = lerp(TABLE[k][4], TABLE[k + 1][4]);
    prof.vignette[2] = 0.0;
    return prof;
}

// after PhotoCraft (crates/algo/src/lens.rs straighten_angle)
double fxLensStraightenAngle(double ax, double ay, double bx, double by) {
    const double deg = std::atan2(by - ay, bx - ax) * 180.0 / LG_PI;
    const double target = std::round(deg / 90.0) * 90.0;
    return -(deg - target);
}

namespace {

struct LensSample {
    double px, py, prx, pry, pbx, pby;
    float gain;
};

struct LensMap {
    double cx, cy, r;
    double k1, k2, p1, p2, caR, caB;
    double vigP[3], vigAmt, vigMid;
    double hinv[9];
    double rotS, rotC, scale;

    LensMap(const FxLensCorrection& lc, FxBox frame) {
        cx = (double)(frame.x0 + frame.x1) * 0.5;
        cy = (double)(frame.y0 + frame.y1) * 0.5;
        r = std::max(2.0, std::hypot((double)(frame.x1 - frame.x0), (double)(frame.y1 - frame.y0))) * 0.5;
        const FxLensProfile prof = lc.useProfile ? fxLensGenericProfile(lc.profileFocal35mm) : FxLensProfile{};
        k1 = (lc.correctDistortion ? prof.k1 : 0.0) - lc.distortion / 100.0 * 0.25;
        k2 = lc.correctDistortion ? prof.k2 : 0.0;
        p1 = lc.correctDistortion ? prof.p1 : 0.0;
        p2 = lc.correctDistortion ? prof.p2 : 0.0;
        caR = (lc.correctCa ? prof.caRed : 0.0) - lc.redCyan * 4e-5;
        caB = (lc.correctCa ? prof.caBlue : 0.0) - lc.blueYellow * 4e-5;
        for (int i = 0; i < 3; ++i) vigP[i] = lc.correctVignette ? prof.vignette[i] : 0.0;
        vigAmt = lc.vignetteAmount / 100.0;
        vigMid = std::clamp(lc.vignetteMidpoint, 0.0, 100.0) / 100.0;
        const double g = -lc.vertical / 100.0 * 0.5;
        const double h = -lc.horizontal / 100.0 * 0.5;
        hinv[0] = 1; hinv[1] = 0; hinv[2] = 0;
        hinv[3] = 0; hinv[4] = 1; hinv[5] = 0;
        hinv[6] = -h; hinv[7] = -g; hinv[8] = 1;
        const double a = lc.angle * LG_PI / 180.0;
        rotS = std::sin(a); rotC = std::cos(a);
        scale = std::clamp(lc.scale / 100.0, 0.05, 20.0);
    }

    bool sample(double x, double y, LensSample& out) const {
        const double dx = (x - cx) / scale, dy = (y - cy) / scale;
        const double rx = rotC * dx + rotS * dy;
        const double ry = -rotS * dx + rotC * dy;
        const double nx = rx / r, ny = ry / r;
        const double w = hinv[6] * nx + hinv[7] * ny + hinv[8];
        if (w <= 0.05) return false;
        const double ux = nx / w, uy = ny / w;
        const double r2 = ux * ux + uy * uy;
        const double radial = 1.0 + k1 * r2 + k2 * r2 * r2;
        const double sx = ux * radial + 2.0 * p1 * ux * uy + p2 * (r2 + 2.0 * ux * ux);
        const double sy = uy * radial + p1 * (r2 + 2.0 * uy * uy) + 2.0 * p2 * ux * uy;
        out.px = cx + sx * r; out.py = cy + sy * r;
        out.prx = cx + sx * (1.0 + caR) * r; out.pry = cy + sy * (1.0 + caR) * r;
        out.pbx = cx + sx * (1.0 + caB) * r; out.pby = cy + sy * (1.0 + caB) * r;
        const double rs2 = sx * sx + sy * sy;
        const double falloff = std::max(0.05, 1.0 + vigP[0] * rs2 + vigP[1] * rs2 * rs2 + vigP[2] * rs2 * rs2 * rs2);
        const double start = (1.0 - vigMid) * 0.9;
        const double t = std::clamp((std::sqrt(rs2) - start) / (1.0 - start + 1e-9), 0.0, 1.0);
        const double ramp = t * t * (3.0 - 2.0 * t);
        out.gain = (float)(std::pow(2.0, vigAmt * 1.5 * ramp) / falloff);
        return std::isfinite(out.px) && std::isfinite(out.py);
    }
};

} // namespace

// after PhotoCraft (crates/algo/src/lens.rs auto_scale)
double fxLensAutoScale(const FxLensCorrection& lc, FxBox frame) {
    auto covers = [&](double sc) {
        FxLensCorrection tmp = lc;
        tmp.scale = sc;
        LensMap m(tmp, frame);
        const double x0 = frame.x0, y0 = frame.y0, x1 = frame.x1, y1 = frame.y1;
        for (int i = 0; i <= 40; ++i) {
            const double t = (double)i / 40.0;
            const double pts[4][2] = {
                {x0 + t * (x1 - x0), y0}, {x0 + t * (x1 - x0), y1},
                {x0, y0 + t * (y1 - y0)}, {x1, y0 + t * (y1 - y0)}
            };
            for (int k = 0; k < 4; ++k) {
                LensSample s;
                if (!m.sample(pts[k][0], pts[k][1], s)) return false;
                if (s.px < x0 - 0.5 || s.px > x1 + 0.5 || s.py < y0 - 0.5 || s.py > y1 + 0.5) return false;
            }
        }
        return true;
    };
    if (covers(lc.scale)) return lc.scale;
    double lo = lc.scale, hi = lc.scale;
    while (!covers(hi) && hi < 400.0) hi *= 1.25;
    for (int it = 0; it < 30; ++it) {
        const double mid = (lo + hi) * 0.5;
        if (covers(mid)) hi = mid; else lo = mid;
    }
    return hi;
}

// after PhotoCraft (crates/algo/src/lens.rs remap)
void fxLensCorrection(Work& w, FxBox frame, const FxLensCorrection& lc) {
    if (w.w <= 0 || w.h <= 0) return;
    const int W = w.w, H = w.h;
    const LensMap lm(lc, frame);

    std::vector<float> src((size_t)W * H * 4);
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        const float a = w.px[i * 4 + 3];
        src[i * 4 + 0] = w.px[i * 4 + 0] * a;
        src[i * 4 + 1] = w.px[i * 4 + 1] * a;
        src[i * 4 + 2] = w.px[i * 4 + 2] * a;
        src[i * 4 + 3] = a;
    }

    auto bicubic = [&](int c, double px, double py) -> float {
        const double x = std::clamp(px - 0.5, (double)frame.x0, (double)(frame.x1 - 1));
        const double y = std::clamp(py - 0.5, (double)frame.y0, (double)(frame.y1 - 1));
        const int xi = (int)std::floor(x), yi = (int)std::floor(y);
        const auto wx = lgCatmullRomF((float)(x - (double)xi));
        const auto wy = lgCatmullRomF((float)(y - (double)yi));
        float acc = 0.0f;
        for (int j = 0; j < 4; ++j) {
            const int yy = std::clamp(yi + j - 1, 0, H - 1);
            for (int i = 0; i < 4; ++i) {
                const int xx = std::clamp(xi + i - 1, 0, W - 1);
                acc += wx[i] * wy[j] * src[((size_t)yy * W + xx) * 4 + c];
            }
        }
        return acc;
    };

    const double fx0 = frame.x0, fy0 = frame.y0, fx1 = frame.x1, fy1 = frame.y1;
    lgParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            float* out = w.at(x, y);
            LensSample s;
            if (!lm.sample((double)x + 0.5, (double)y + 0.5, s)) {
                if (lc.edgeMode == FX_LENS_EDGE_COLOR) {
                    std::memcpy(out, lc.edgeColor, 16);
                } else {
                    out[0] = out[1] = out[2] = out[3] = 0.0f;
                }
                continue;
            }
            float inside = 1.0f;
            if (lc.edgeMode != FX_LENS_EDGE_EXTENSION) {
                const double fx = std::clamp(std::min(s.px - fx0, fx1 - s.px) + 0.5, 0.0, 1.0);
                const double fy = std::clamp(std::min(s.py - fy0, fy1 - s.py) + 0.5, 0.0, 1.0);
                inside = (float)(fx * fy);
            }
            const float alpha = std::clamp(bicubic(3, s.px, s.py), 0.0f, 1.0f);
            float col[3];
            const double pts[3][2] = {{s.prx, s.pry}, {s.px, s.py}, {s.pbx, s.pby}};
            for (int c = 0; c < 3; ++c) {
                const float pm = bicubic(c, pts[c][0], pts[c][1]);
                const float straight = alpha > 1e-6f ? (pm / alpha) : 0.0f;
                col[c] = std::clamp(straight * s.gain, 0.0f, 1.0f);
            }
            if (lc.edgeMode == FX_LENS_EDGE_COLOR && inside < 1.0f) {
                const float ea = lc.edgeColor[3];
                const float oa = alpha * inside + ea * (1.0f - inside);
                for (int c = 0; c < 3; ++c) {
                    const float mixed = col[c] * alpha * inside + lc.edgeColor[c] * ea * (1.0f - inside);
                    out[c] = oa > 1e-6f ? std::clamp(mixed / oa, 0.0f, 1.0f) : 0.0f;
                }
                out[3] = std::clamp(oa, 0.0f, 1.0f);
            } else {
                out[0] = col[0]; out[1] = col[1]; out[2] = col[2];
                out[3] = std::clamp(alpha * inside, 0.0f, 1.0f);
            }
        }
    });
}

// ===========================================================================
// 2. Adaptive Wide Angle (crates/algo/src/wideangle.rs & photo_util.rs)
// ===========================================================================

namespace {

static bool solveDense(int n, std::vector<double> a, std::vector<double> b, std::vector<double>& x) {
    for (int col = 0; col < n; ++col) {
        int piv = col;
        double best = std::fabs(a[(size_t)col * n + col]);
        for (int i = col + 1; i < n; ++i) {
            const double v = std::fabs(a[(size_t)i * n + col]);
            if (v > best) { best = v; piv = i; }
        }
        if (best < 1e-14) return false;
        if (piv != col) {
            for (int k = 0; k < n; ++k) std::swap(a[(size_t)col * n + k], a[(size_t)piv * n + k]);
            std::swap(b[(size_t)col], b[(size_t)piv]);
        }
        const double d = a[(size_t)col * n + col];
        for (int r = col + 1; r < n; ++r) {
            const double f = a[(size_t)r * n + col] / d;
            if (f == 0.0) continue;
            for (int k = col; k < n; ++k) a[(size_t)r * n + k] -= f * a[(size_t)col * n + k];
            b[(size_t)r] -= f * b[(size_t)col];
        }
    }
    x.assign((size_t)n, 0.0);
    for (int r = n - 1; r >= 0; --r) {
        double s = 0.0;
        for (int k = r + 1; k < n; ++k) s += a[(size_t)r * n + k] * x[(size_t)k];
        x[(size_t)r] = (b[(size_t)r] - s) / a[(size_t)r * n + r];
        if (!std::isfinite(x[(size_t)r])) return false;
    }
    return true;
}

struct CsrMat {
    int n = 0;
    std::vector<int> rows, cols;
    std::vector<double> vals, diag;

    static CsrMat fromTriplets(int dim, std::vector<std::tuple<int, int, double>>& t) {
        std::sort(t.begin(), t.end(), [](const auto& a, const auto& b) {
            return std::get<0>(a) != std::get<0>(b) ? std::get<0>(a) < std::get<0>(b) : std::get<1>(a) < std::get<1>(b);
        });
        CsrMat m; m.n = dim;
        m.rows.assign((size_t)(dim + 1), 0);
        int lastI = -1, lastJ = -1;
        for (const auto& [i, j, v] : t) {
            if (i == lastI && j == lastJ) { m.vals.back() += v; continue; }
            lastI = i; lastJ = j;
            m.cols.push_back(j);
            m.vals.push_back(v);
            m.rows[(size_t)(i + 1)] = (int)m.cols.size();
        }
        for (int i = 0; i < dim; ++i) m.rows[(size_t)(i + 1)] = std::max(m.rows[(size_t)(i + 1)], m.rows[(size_t)i]);
        m.diag.assign((size_t)dim, 1.0);
        for (int i = 0; i < dim; ++i)
            for (int k = m.rows[i]; k < m.rows[i + 1]; ++k)
                if (m.cols[k] == i && m.vals[k] > 0.0) m.diag[i] = m.vals[k];
        return m;
    }

    void mul(const std::vector<double>& x, std::vector<double>& out) const {
        out.assign((size_t)n, 0.0);
        for (int i = 0; i < n; ++i) {
            double s = 0.0;
            for (int k = rows[i]; k < rows[i + 1]; ++k) s += vals[k] * x[(size_t)cols[k]];
            out[i] = s;
        }
    }
};

struct BandChol {
    int n = 0, p = 0;
    std::vector<double> l;

    bool factor(const CsrMat& a) {
        n = a.n; p = 0;
        for (int i = 0; i < n; ++i)
            for (int k = a.rows[i]; k < a.rows[i + 1]; ++k)
                p = std::max(p, std::abs(i - a.cols[k]));
        if ((int64_t)n * (p + 1) > 40000000ll) return false;
        const int w = p + 1;
        l.assign((size_t)n * w, 0.0);
        for (int i = 0; i < n; ++i)
            for (int k = a.rows[i]; k < a.rows[i + 1]; ++k) {
                const int j = a.cols[k];
                if (j <= i) l[(size_t)i * w + (j + p - i)] = a.vals[k];
            }
        for (int i = 0; i < n; ++i) {
            const int lo = std::max(0, i - p);
            for (int j = lo; j <= i; ++j) {
                const int jlo = std::max(lo, j - p);
                double s = l[(size_t)i * w + (j + p - i)];
                for (int k = jlo; k < j; ++k) s -= l[(size_t)i * w + (k + p - i)] * l[(size_t)j * w + (k + p - j)];
                if (i == j) {
                    if (!(s > 0.0) || !std::isfinite(s)) return false;
                    l[(size_t)i * w + p] = std::sqrt(s);
                } else {
                    l[(size_t)i * w + (j + p - i)] = s / l[(size_t)j * w + p];
                }
            }
        }
        return true;
    }

    void solve(const std::vector<double>& b, std::vector<double>& x) const {
        const int w = p + 1;
        std::vector<double> y = b;
        for (int i = 0; i < n; ++i) {
            double s = y[i];
            for (int k = std::max(0, i - p); k < i; ++k) s -= l[(size_t)i * w + (k + p - i)] * y[k];
            y[i] = s / l[(size_t)i * w + p];
        }
        x.resize((size_t)n);
        for (int i = n - 1; i >= 0; --i) {
            double s = y[i];
            for (int k = i + 1; k < std::min(n, i + p + 1); ++k) s -= l[(size_t)k * w + (i + p - k)] * x[k];
            x[i] = s / l[(size_t)i * w + p];
        }
    }
};

static inline std::array<double, 3> v3Norm(double x, double y, double z) {
    const double l = std::max(1e-300, std::sqrt(x * x + y * y + z * z));
    return {x / l, y / l, z / l};
}

} // namespace

// after PhotoCraft (crates/algo/src/wideangle.rs Camera)
FxWideCamera::FxWideCamera(const FxWideAngle& p, FxBox frame) {
    w = std::max(1.0, (double)(frame.x1 - frame.x0));
    h = std::max(1.0, (double)(frame.y1 - frame.y0));
    const double fl = std::isfinite(p.focalLength) ? p.focalLength : 0.0;
    const double cf = std::isfinite(p.cropFactor) ? std::max(0.1, p.cropFactor) : 1.0;
    double f35 = fl * cf;
    model = p.model;
    if (model == FX_WIDE_AUTO) {
        if (std::fabs(w / h - 2.0) < 0.01) model = FX_WIDE_FULL_SPHERICAL;
        else if (f35 > 0.0 && f35 < 17.0) model = FX_WIDE_FISHEYE;
        else model = FX_WIDE_PERSPECTIVE;
    }
    if (!(f35 > 0.0)) f35 = (model == FX_WIDE_FISHEYE) ? 12.0 : 24.0;
    f = f35 / 36.0 * std::max(w, h);
    cx = (double)(frame.x0 + frame.x1) * 0.5;
    cy = (double)(frame.y0 + frame.y1) * 0.5;
}

std::array<double, 3> FxWideCamera::ray(double x, double y) const {
    const double dx = x - cx, dy = y - cy;
    if (model == FX_WIDE_FULL_SPHERICAL) {
        const double lon = dx / w * LG_TAU;
        const double lat = dy / h * LG_PI;
        return v3Norm(std::sin(lon) * std::cos(lat), std::sin(lat), std::cos(lon) * std::cos(lat));
    }
    if (model == FX_WIDE_FISHEYE) {
        const double r = std::hypot(dx, dy);
        if (r < 1e-12) return {0.0, 0.0, 1.0};
        const double th = r / f;
        return v3Norm(std::sin(th) * dx / r, std::sin(th) * dy / r, std::cos(th));
    }
    return v3Norm(dx, dy, f);
}

bool FxWideCamera::pixel(const std::array<double, 3>& d, double& px, double& py) const {
    if (model == FX_WIDE_FULL_SPHERICAL) {
        const double lon = std::atan2(d[0], d[2]);
        const double lat = std::asin(std::clamp(d[1], -1.0, 1.0));
        px = cx + lon / LG_TAU * w;
        py = cy + lat / LG_PI * h;
        return true;
    }
    if (model == FX_WIDE_FISHEYE) {
        const double th = std::acos(std::clamp(d[2], -1.0, 1.0));
        const double s = std::hypot(d[0], d[1]);
        if (s < 1e-12) { px = cx; py = cy; return true; }
        px = cx + f * th * d[0] / s;
        py = cy + f * th * d[1] / s;
        return true;
    }
    if (d[2] <= 1e-6) return false;
    px = cx + f * d[0] / d[2];
    py = cy + f * d[1] / d[2];
    return true;
}

std::vector<std::array<double, 2>> FxWideCamera::arc(double ax, double ay, double bx, double by, int n) const {
    std::vector<std::array<double, 2>> out;
    if (!(std::isfinite(ax) && std::isfinite(ay) && std::isfinite(bx) && std::isfinite(by))) return out;
    const auto da = ray(ax, ay), db = ray(bx, by);
    const double omega = std::acos(std::clamp(da[0] * db[0] + da[1] * db[1] + da[2] * db[2], -1.0, 1.0));
    const double sinO = std::sin(omega);
    for (int k = 0; k <= n; ++k) {
        const double t = (double)k / (double)n;
        std::array<double, 3> d = da;
        if (omega >= 1e-9 && std::fabs(sinO) > 1e-12) {
            const double sa = std::sin((1.0 - t) * omega) / sinO;
            const double sb = std::sin(t * omega) / sinO;
            d = v3Norm(sa * da[0] + sb * db[0], sa * da[1] + sb * db[1], sa * da[2] + sb * db[2]);
        }
        double px, py;
        if (pixel(d, px, py) && std::isfinite(px) && std::isfinite(py)) out.push_back({px, py});
    }
    return out;
}

std::array<double, 2> FxWideMesh::map(FxBox frame, double x, double y) const {
    const double cw = (double)std::max(1, frame.x1 - frame.x0) / (double)nx;
    const double ch = (double)std::max(1, frame.y1 - frame.y0) / (double)ny;
    const double gx = std::clamp((x - frame.x0) / cw, 0.0, (double)nx - 1e-9);
    const double gy = std::clamp((y - frame.y0) / ch, 0.0, (double)ny - 1e-9);
    const int i = (int)std::floor(gx), j = (int)std::floor(gy);
    const double tx = gx - i, ty = gy - j;
    const int w1 = nx + 1;
    auto v = [&](int ii, int jj) { return verts[(size_t)jj * w1 + ii].first; };
    const auto a = v(i, j), b = v(i + 1, j), c = v(i, j + 1), d = v(i + 1, j + 1);
    return {
        (a[0] * (1.0 - tx) + b[0] * tx) * (1.0 - ty) + (c[0] * (1.0 - tx) + d[0] * tx) * ty,
        (a[1] * (1.0 - tx) + b[1] * tx) * (1.0 - ty) + (c[1] * (1.0 - tx) + d[1] * tx) * ty
    };
}

// after PhotoCraft (crates/algo/src/wideangle.rs solve)
FxWideMesh fxWideAngleSolve(const FxWideAngle& p, FxBox frame) {
    static const double LINE_WEIGHT = 10.0;
    static const double ANCHOR_WEIGHT = 0.02;
    static const double GRID_CELLS = 32.0;

    const FxWideCamera cam(p, frame);
    const double fw = std::max(1.0, (double)(frame.x1 - frame.x0));
    const double fh = std::max(1.0, (double)(frame.y1 - frame.y0));
    const double cell = std::max(fw, fh) / GRID_CELLS;
    const int nx = std::clamp((int)std::lround(fw / cell), 2, 64);
    const int ny = std::clamp((int)std::lround(fh / cell), 2, 64);
    const double cw = fw / nx, ch = fh / ny;
    const int w1 = nx + 1, nv = w1 * (ny + 1);

    std::vector<std::array<double, 2>> src((size_t)nv);
    for (int k = 0; k < nv; ++k) src[k] = {frame.x0 + (k % w1) * cw, frame.y0 + (k / w1) * ch};

    auto weights = [&](std::array<double, 2> q) {
        const double gx = std::clamp((q[0] - frame.x0) / cw, 0.0, (double)nx - 1e-9);
        const double gy = std::clamp((q[1] - frame.y0) / ch, 0.0, (double)ny - 1e-9);
        const int i = (int)std::floor(gx), j = (int)std::floor(gy);
        const double tx = gx - i, ty = gy - j;
        const int a = j * w1 + i;
        return std::array<std::pair<int, double>, 4>{{
            {a, (1.0 - tx) * (1.0 - ty)}, {a + 1, tx * (1.0 - ty)},
            {a + w1, (1.0 - tx) * ty}, {a + w1 + 1, tx * ty}
        }};
    };

    std::vector<std::vector<std::array<double, 2>>> curves;
    for (const auto& c : p.constraints) curves.push_back(cam.arc(c.ax, c.ay, c.bx, c.by, 24));
    std::vector<double> x((size_t)(2 * nv));
    for (int k = 0; k < nv; ++k) { x[2 * k] = src[k][0]; x[2 * k + 1] = src[k][1]; }

    std::vector<int> active;
    for (int k = 0; k < (int)curves.size(); ++k) if (curves[k].size() >= 3) active.push_back(k);

    if (!active.empty()) {
        // Assemble static shape + anchor normal matrix K
        const int n = 2 * nv;
        std::vector<std::tuple<int, int, double>> trip;
        trip.reserve((size_t)nx * ny * 64 + n);
        static const int CELL_TRIS[4][3] = {{0, 1, 3}, {0, 3, 2}, {0, 1, 2}, {1, 3, 2}};
        for (int j = 0; j < ny; ++j) {
            for (int i = 0; i < nx; ++i) {
                const int a = j * w1 + i;
                const int corner[4] = {a, a + 1, a + w1, a + w1 + 1};
                double m[8][8] = {};
                for (int ti = 0; ti < 4; ++ti) {
                    for (int rot = 0; rot < 3; ++rot) {
                        const int i0 = CELL_TRIS[ti][rot], i1 = CELL_TRIS[ti][(rot + 1) % 3], i2 = CELL_TRIS[ti][(rot + 2) % 3];
                        const auto p0 = src[corner[i0]], p1 = src[corner[i1]], p2 = src[corner[i2]];
                        const double ex = p2[0] - p1[0], ey = p2[1] - p1[1];
                        const double dx = p0[0] - p1[0], dy = p0[1] - p1[1];
                        const double l2 = ex * ex + ey * ey;
                        const double u = (dx * ex + dy * ey) / l2;
                        const double v = (dx * -ey + dy * ex) / l2;
                        const std::pair<int, double> rows2[2][5] = {
                            {{2 * i0, 1.0}, {2 * i1, -1.0 + u}, {2 * i2, -u}, {2 * i2 + 1, v}, {2 * i1 + 1, -v}},
                            {{2 * i0 + 1, 1.0}, {2 * i1 + 1, -1.0 + u}, {2 * i2 + 1, -u}, {2 * i2, -v}, {2 * i1, v}}
                        };
                        for (int r = 0; r < 2; ++r)
                            for (int a1 = 0; a1 < 5; ++a1)
                                for (int b1 = 0; b1 < 5; ++b1)
                                    m[rows2[r][a1].first][rows2[r][b1].first] += rows2[r][a1].second * rows2[r][b1].second;
                    }
                }
                for (int si = 0; si < 8; ++si)
                    for (int sj = 0; sj < 8; ++sj)
                        if (m[si][sj] != 0.0)
                            trip.emplace_back(2 * corner[si / 2] + si % 2, 2 * corner[sj / 2] + sj % 2, m[si][sj]);
            }
        }
        for (int d = 0; d < n; ++d) trip.emplace_back(d, d, ANCHOR_WEIGHT * ANCHOR_WEIGHT);
        const CsrMat K = CsrMat::fromTriplets(n, trip);
        BandChol chol;
        const bool hasChol = chol.factor(K);
        std::vector<double> rhs((size_t)n);
        for (int k = 0; k < nv; ++k) {
            rhs[2 * k] = ANCHOR_WEIGHT * ANCHOR_WEIGHT * src[k][0];
            rhs[2 * k + 1] = ANCHOR_WEIGHT * ANCHOR_WEIGHT * src[k][1];
        }
        std::vector<double> base;
        if (hasChol) chol.solve(rhs, base);

        std::vector<std::array<double, 2>> normals(active.size(), {0.0, 1.0});
        for (int round = 0; round < 4; ++round) {
            using SparseRow = std::vector<std::pair<int, double>>;
            std::vector<SparseRow> lines;
            for (size_t ci = 0; ci < active.size(); ++ci) {
                const int k = active[ci];
                const auto& cv = curves[(size_t)k];
                std::array<double, 2> nn = normals[ci];
                if (p.constraints[(size_t)k].orientation == FX_WIDE_HORIZ) nn = {0.0, 1.0};
                else if (p.constraints[(size_t)k].orientation == FX_WIDE_VERT) nn = {1.0, 0.0};
                const auto w0 = weights(cv[0]);
                for (size_t qi = 1; qi < cv.size(); ++qi) {
                    SparseRow row;
                    row.reserve(16);
                    for (const auto& [idx, wt] : weights(cv[qi])) {
                        row.push_back({2 * idx, LINE_WEIGHT * nn[0] * wt});
                        row.push_back({2 * idx + 1, LINE_WEIGHT * nn[1] * wt});
                    }
                    for (const auto& [idx, wt] : w0) {
                        row.push_back({2 * idx, -LINE_WEIGHT * nn[0] * wt});
                        row.push_back({2 * idx + 1, -LINE_WEIGHT * nn[1] * wt});
                    }
                    lines.push_back(std::move(row));
                }
            }

            const int m = (int)lines.size();
            bool solvedOk = false;
            std::vector<double> nextX;
            if (hasChol && m > 0 && m <= 256) {
                std::vector<std::vector<double>> cols((size_t)m);
                lgParallelRows(m, [&](int j) {
                    std::vector<double> dense((size_t)n, 0.0);
                    for (const auto& [idx, c] : lines[j]) dense[idx] += c;
                    chol.solve(dense, cols[j]);
                });
                auto dotRow = [](const SparseRow& row, const std::vector<double>& v) {
                    double s = 0.0;
                    for (const auto& [idx, c] : row) s += c * v[idx];
                    return s;
                };
                std::vector<double> S((size_t)m * m, 0.0), tVec((size_t)m, 0.0);
                for (int a = 0; a < m; ++a) {
                    tVec[a] = dotRow(lines[a], base);
                    for (int b = 0; b < m; ++b) S[(size_t)a * m + b] = dotRow(lines[a], cols[b]) + (a == b ? 1.0 : 0.0);
                }
                std::vector<double> z;
                if (solveDense(m, S, tVec, z)) {
                    nextX = base;
                    for (int j = 0; j < m; ++j)
                        for (int i = 0; i < n; ++i) nextX[i] -= z[j] * cols[j][i];
                    solvedOk = true;
                }
            }
            if (!solvedOk) {
                // Preconditioned CG fallback
                nextX = x;
                auto applyA = [&](const std::vector<double>& v, std::vector<double>& out) {
                    K.mul(v, out);
                    for (const auto& row : lines) {
                        double t = 0.0;
                        for (const auto& [idx, c] : row) t += c * v[idx];
                        for (const auto& [idx, c] : row) out[idx] += c * t;
                    }
                };
                std::vector<double> r, z, pv, ap;
                applyA(nextX, r);
                double bnorm = 0.0;
                for (int i = 0; i < n; ++i) { r[i] = rhs[i] - r[i]; bnorm += rhs[i] * rhs[i]; }
                const double stop = 1e-8 * std::max(1e-30, std::sqrt(bnorm));
                auto precond = [&](const std::vector<double>& rr, std::vector<double>& zz) {
                    if (hasChol) chol.solve(rr, zz);
                    else { zz.resize((size_t)n); for (int i = 0; i < n; ++i) zz[i] = rr[i] / K.diag[i]; }
                };
                precond(r, z); pv = z;
                double rz = 0.0; for (int i = 0; i < n; ++i) rz += r[i] * z[i];
                for (int it = 0; it < (hasChol ? 400 : 2000); ++it) {
                    double rn = 0.0; for (int i = 0; i < n; ++i) rn += r[i] * r[i];
                    if (std::sqrt(rn) <= stop || rz <= 1e-300 || !std::isfinite(rz)) break;
                    applyA(pv, ap);
                    double pap = 0.0; for (int i = 0; i < n; ++i) pap += pv[i] * ap[i];
                    if (pap <= 1e-300 || !std::isfinite(pap)) break;
                    const double alpha = rz / pap;
                    for (int i = 0; i < n; ++i) { nextX[i] += alpha * pv[i]; r[i] -= alpha * ap[i]; }
                    precond(r, z);
                    double rz2 = 0.0; for (int i = 0; i < n; ++i) rz2 += r[i] * z[i];
                    const double beta = rz2 / rz; rz = rz2;
                    for (int i = 0; i < n; ++i) pv[i] = z[i] + beta * pv[i];
                }
                solvedOk = true;
            }
            if (solvedOk) {
                bool allFin = true;
                for (double v : nextX) if (!std::isfinite(v)) { allFin = false; break; }
                if (allFin) x = std::move(nextX);
            }

            auto evalPos = [&](std::array<double, 2> q) -> std::array<double, 2> {
                std::array<double, 2> acc = {0.0, 0.0};
                for (const auto& [idx, wt] : weights(q)) { acc[0] += wt * x[2 * idx]; acc[1] += wt * x[2 * idx + 1]; }
                return acc;
            };
            bool changed = false;
            bool allFixed = true;
            for (size_t ci = 0; ci < active.size(); ++ci) {
                const int k = active[ci];
                if (p.constraints[k].orientation == FX_WIDE_FREE) allFixed = false;
                const auto a = evalPos(curves[k].front()), b = evalPos(curves[k].back());
                const double dx = b[0] - a[0], dy = b[1] - a[1];
                const double l = std::max(1e-9, std::hypot(dx, dy));
                const std::array<double, 2> nn = {-dy / l, dx / l};
                if (std::fabs(nn[0] - normals[ci][0]) + std::fabs(nn[1] - normals[ci][1]) > 1e-3) changed = true;
                normals[ci] = nn;
            }
            if ((round == 0 && allFixed) || (round > 0 && !changed)) break;
        }
    }

    const double sc = std::isfinite(p.scale) ? std::clamp(p.scale / 100.0, 0.1, 10.0) : 1.0;
    FxWideMesh mesh;
    mesh.nx = nx; mesh.ny = ny;
    mesh.verts.resize((size_t)nv);
    for (int k = 0; k < nv; ++k) {
        mesh.verts[k] = {{cam.cx + (x[2 * k] - cam.cx) * sc, cam.cy + (x[2 * k + 1] - cam.cy) * sc}, src[k]};
    }
    mesh.curves = std::move(curves);
    double worst = 0.0;
    for (const auto& cv : mesh.curves) {
        if (cv.size() < 3) continue;
        std::vector<std::array<double, 2>> pts;
        for (const auto& q : cv) pts.push_back(mesh.map(frame, q[0], q[1]));
        const auto a = pts.front(), b = pts.back();
        const double dx = b[0] - a[0], dy = b[1] - a[1];
        const double l = std::max(1e-9, std::hypot(dx, dy));
        for (const auto& q : pts) worst = std::max(worst, std::fabs((q[0] - a[0]) * dy - (q[1] - a[1]) * dx) / l);
    }
    mesh.residual = worst;
    return mesh;
}

// Textured triangle rasterizer for Adaptive Wide Angle (after PhotoCraft warp_triangles)
void fxWideAngleApply(Work& w, FxBox frame, const FxWideAngle& p) {
    if (w.w <= 0 || w.h <= 0) return;
    const FxWideMesh mesh = fxWideAngleSolve(p, frame);
    const int W = w.w, H = w.h;
    const Work src = w;
    std::fill(w.px.begin(), w.px.end(), 0.0f);

    auto sampleBilin = [&](double sx, double sy, float out[4]) {
        const double fx = std::clamp(sx - 0.5, 0.0, (double)(W - 1));
        const double fy = std::clamp(sy - 0.5, 0.0, (double)(H - 1));
        const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
        const int x1 = std::min(W - 1, x0 + 1), y1 = std::min(H - 1, y0 + 1);
        const float ax = (float)(fx - x0), ay = (float)(fy - y0);
        const float* p00 = &src.px[((size_t)y0 * W + x0) * 4];
        const float* p10 = &src.px[((size_t)y0 * W + x1) * 4];
        const float* p01 = &src.px[((size_t)y1 * W + x0) * 4];
        const float* p11 = &src.px[((size_t)y1 * W + x1) * 4];
        const float w00 = (1.0f - ax) * (1.0f - ay), w10 = ax * (1.0f - ay);
        const float w01 = (1.0f - ax) * ay, w11 = ax * ay;
        const float a = p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11;
        out[3] = std::clamp(a, 0.0f, 1.0f);
        if (a > 1e-6f) {
            for (int c = 0; c < 3; ++c) {
                const float pm = p00[c] * p00[3] * w00 + p10[c] * p10[3] * w10 + p01[c] * p01[3] * w01 + p11[c] * p11[3] * w11;
                out[c] = std::clamp(pm / a, 0.0f, 1.0f);
            }
        } else {
            out[0] = out[1] = out[2] = 0.0f;
        }
    };

    const int w1 = mesh.nx + 1;
    for (int j = 0; j < mesh.ny; ++j) {
        for (int i = 0; i < mesh.nx; ++i) {
            const int a = j * w1 + i;
            const int tris[2][3] = {{a, a + 1, a + w1 + 1}, {a, a + w1 + 1, a + w1}};
            for (int t = 0; t < 2; ++t) {
                const auto& v0 = mesh.verts[tris[t][0]];
                const auto& v1 = mesh.verts[tris[t][1]];
                const auto& v2 = mesh.verts[tris[t][2]];
                const double x0 = v0.first[0], y0 = v0.first[1];
                const double x1 = v1.first[0], y1 = v1.first[1];
                const double x2 = v2.first[0], y2 = v2.first[1];
                const double area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
                if (std::fabs(area) < 1e-9) continue;
                const int bx0 = std::max(0, (int)std::floor(std::min({x0, x1, x2})));
                const int by0 = std::max(0, (int)std::floor(std::min({y0, y1, y2})));
                const int bx1 = std::min(W - 1, (int)std::ceil(std::max({x0, x1, x2})));
                const int by1 = std::min(H - 1, (int)std::ceil(std::max({y0, y1, y2})));
                const double invA = 1.0 / area;
                for (int py = by0; py <= by1; ++py) {
                    const double cy = (double)py + 0.5;
                    for (int px = bx0; px <= bx1; ++px) {
                        const double cx = (double)px + 0.5;
                        const double l0 = ((x1 - cx) * (y2 - cy) - (y1 - cy) * (x2 - cx)) * invA;
                        const double l1 = ((x2 - cx) * (y0 - cy) - (y2 - cy) * (x0 - cx)) * invA;
                        const double l2 = 1.0 - l0 - l1;
                        if (l0 < -1e-6 || l1 < -1e-6 || l2 < -1e-6) continue;
                        const double sx = l0 * v0.second[0] + l1 * v1.second[0] + l2 * v2.second[0];
                        const double sy = l0 * v0.second[1] + l1 * v1.second[1] + l2 * v2.second[1];
                        sampleBilin(sx, sy, w.at(px, py));
                    }
                }
            }
        }
    }
}

// ===========================================================================
// 3. Vanishing Point (crates/algo/src/vanishing.rs)
// ===========================================================================

namespace {

using V3 = std::array<double, 3>;
static inline V3 vpSub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
static inline V3 vpAdd(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
static inline V3 vpMul(V3 a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
static inline double vpDot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline V3 vpCross(V3 a, V3 b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
static inline V3 vpNorm(V3 a) { return vpMul(a, 1.0 / std::max(1e-300, std::sqrt(vpDot(a, a)))); }
static inline V3 vpMeet(std::array<double, 2> a, std::array<double, 2> b, std::array<double, 2> c, std::array<double, 2> d) {
    return vpCross(vpCross({a[0], a[1], 1.0}, {b[0], b[1], 1.0}), vpCross({c[0], c[1], 1.0}, {d[0], d[1], 1.0}));
}

struct Homog {
    double m[9] = {1,0,0, 0,1,0, 0,0,1};

    void apply(double x, double y, double& ox, double& oy) const {
        const double w = m[6] * x + m[7] * y + m[8];
        ox = (m[0] * x + m[1] * y + m[2]) / w;
        oy = (m[3] * x + m[4] * y + m[5]) / w;
    }
    bool inverse(Homog& out) const {
        const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], i = m[8];
        const double A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
        const double D = -(b * i - c * h), E = a * i - c * g, F = -(a * h - b * g);
        const double G = b * f - c * e, H = -(a * f - c * d), I = a * e - b * d;
        const double det = a * A + b * B + c * C;
        if (std::fabs(det) < 1e-12) return false;
        const double inv = 1.0 / det;
        out.m[0] = A * inv; out.m[1] = D * inv; out.m[2] = G * inv;
        out.m[3] = B * inv; out.m[4] = E * inv; out.m[5] = H * inv;
        out.m[6] = C * inv; out.m[7] = F * inv; out.m[8] = I * inv;
        return true;
    }
    static bool unitSquareToQuad(const std::array<std::array<double, 2>, 4>& q, Homog& out) {
        // Maps (0,0)->q0, (1,0)->q1, (1,1)->q2, (0,1)->q3
        const double src[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        std::vector<double> A(64, 0.0), B(8, 0.0);
        for (int k = 0; k < 4; ++k) {
            const double x = src[k][0], y = src[k][1], u = q[k][0], v = q[k][1];
            const int r0 = 2 * k, r1 = 2 * k + 1;
            A[r0 * 8 + 0] = x; A[r0 * 8 + 1] = y; A[r0 * 8 + 2] = 1; A[r0 * 8 + 6] = -u * x; A[r0 * 8 + 7] = -u * y; B[r0] = u;
            A[r1 * 8 + 3] = x; A[r1 * 8 + 4] = y; A[r1 * 8 + 5] = 1; A[r1 * 8 + 6] = -v * x; A[r1 * 8 + 7] = -v * y; B[r1] = v;
        }
        std::vector<double> h;
        if (!solveDense(8, A, B, h)) return false;
        for (int i = 0; i < 8; ++i) out.m[i] = h[i];
        out.m[8] = 1.0;
        Homog inv;
        return out.inverse(inv);
    }
};

} // namespace

// after PhotoCraft (crates/algo/src/vanishing.rs VpPlane)
bool FxVpPlane::focal(double cx, double cy, double& fOut) const {
    const V3 v1 = vpMeet(corners[0], corners[1], corners[3], corners[2]);
    const V3 v2 = vpMeet(corners[0], corners[3], corners[1], corners[2]);
    if (std::fabs(v1[2]) < 1e-9 || std::fabs(v2[2]) < 1e-9) return false;
    const double ax = v1[0] / v1[2] - cx, ay = v1[1] / v1[2] - cy;
    const double bx = v2[0] / v2[2] - cx, by = v2[1] / v2[2] - cy;
    const double f2 = -(ax * bx + ay * by);
    if (f2 <= 1.0 || !std::isfinite(f2)) return false;
    fOut = std::sqrt(f2);
    return true;
}

int FxVpPlane::check(double cx, double cy) const {
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(corners[i][0]) || !std::isfinite(corners[i][1]) || std::fabs(corners[i][0]) > 1e9 || std::fabs(corners[i][1]) > 1e9)
            return FX_VP_INVALID;
    double t[4];
    for (int i = 0; i < 4; ++i) {
        const auto a = std::array<double, 2>{corners[(i + 1) % 4][0] - corners[i][0], corners[(i + 1) % 4][1] - corners[i][1]};
        const auto b = std::array<double, 2>{corners[(i + 2) % 4][0] - corners[(i + 1) % 4][0], corners[(i + 2) % 4][1] - corners[(i + 1) % 4][1]};
        const double la = std::hypot(a[0], a[1]), lb = std::hypot(b[0], b[1]);
        if (la < 1.0 || lb < 1.0) return FX_VP_INVALID;
        t[i] = (a[0] * b[1] - a[1] * b[0]) / (la * lb);
    }
    const bool allPos = t[0] > 0 && t[1] > 0 && t[2] > 0 && t[3] > 0;
    const bool allNeg = t[0] < 0 && t[1] < 0 && t[2] < 0 && t[3] < 0;
    double mn = std::min({std::fabs(t[0]), std::fabs(t[1]), std::fabs(t[2]), std::fabs(t[3])});
    Homog h;
    if ((!allPos && !allNeg) || mn < std::sin(1.0 * LG_PI / 180.0) || !Homog::unitSquareToQuad(corners, h)) return FX_VP_INVALID;
    if (mn < std::sin(10.0 * LG_PI / 180.0)) return FX_VP_QUESTIONABLE;
    const V3 v1 = vpMeet(corners[0], corners[1], corners[3], corners[2]);
    const V3 v2 = vpMeet(corners[0], corners[3], corners[1], corners[2]);
    auto isFin = [](V3 v) { return std::fabs(v[2]) > 1e-9 * std::max(1.0, std::fabs(v[0]) + std::fabs(v[1])); };
    double dummy;
    if (isFin(v1) && isFin(v2) && !focal(cx, cy, dummy)) return FX_VP_QUESTIONABLE;
    return FX_VP_VALID;
}

FxVpPlane FxVpPlane::normalized() const {
    auto q = corners;
    double sum = 0.0;
    for (int i = 0; i < 4; ++i) {
        const double ax = q[(i + 1) % 4][0] - q[i][0], ay = q[(i + 1) % 4][1] - q[i][1];
        const double bx = q[(i + 2) % 4][0] - q[(i + 1) % 4][0], by = q[(i + 2) % 4][1] - q[(i + 1) % 4][1];
        const double la = std::hypot(ax, ay), lb = std::hypot(bx, by);
        if (la >= 1.0 && lb >= 1.0) sum += (ax * by - ay * bx) / (la * lb);
    }
    if (sum < 0.0) q = {q[0], q[3], q[2], q[1]};
    int first = 0;
    for (int i = 1; i < 4; ++i)
        if (q[i][0] + q[i][1] < q[first][0] + q[first][1]) first = i;
    return FxVpPlane{{{q[first], q[(first + 1) % 4], q[(first + 2) % 4], q[(first + 3) % 4]}}};
}

static void vpLift(const FxVpPlane& pl, double f, double cx, double cy, std::array<V3, 4>& ptsOut) {
    auto ray = [&](std::array<double, 2> p) -> V3 { return {(p[0] - cx) / f, (p[1] - cy) / f, 1.0}; };
    auto dir = [&](int i0, int i1, int i2, int i3) -> V3 {
        const V3 v = vpMeet(pl.corners[i0], pl.corners[i1], pl.corners[i2], pl.corners[i3]);
        if (std::fabs(v[2]) < 1e-9 * std::max(1.0, std::fabs(v[0]) + std::fabs(v[1]))) return vpNorm({v[0], v[1], 0.0});
        return vpNorm(ray({v[0] / v[2], v[1] / v[2]}));
    };
    const V3 d1 = dir(0, 1, 3, 2), d2 = dir(0, 3, 1, 2);
    V3 n = vpNorm(vpCross(d1, d2));
    if (n[2] < 0.0) n = vpMul(n, -1.0);
    for (int i = 0; i < 4; ++i) {
        const V3 r = ray(pl.corners[i]);
        const double lam = 1.0 / std::max(1e-9, std::fabs(vpDot(n, r)));
        ptsOut[i] = vpMul(r, lam);
    }
}

static void vpMetricLengths(const std::array<V3, 4>& pts, double& lu, double& lv) {
    auto len = [](V3 a, V3 b) { V3 d = vpSub(a, b); return std::sqrt(vpDot(d, d)); };
    lu = 0.5 * (len(pts[0], pts[1]) + len(pts[3], pts[2]));
    lv = 0.5 * (len(pts[0], pts[3]) + len(pts[1], pts[2]));
}

FxVpScene FxVpScene::create(const FxVpPlane& first, double cx, double cy, double fallbackFocal) {
    FxVpScene sc;
    sc.cx = cx; sc.cy = cy;
    double f = fallbackFocal;
    first.focal(cx, cy, f);
    sc.focal = f > 1.0 ? f : fallbackFocal;
    sc.planes.push_back(first);
    return sc;
}

int FxVpScene::tearOff(int from, int edge, double angleDeg, double depth) {
    if (from < 0 || from >= (int)planes.size()) return -1;
    std::array<V3, 4> p;
    vpLift(planes[from], focal, cx, cy, p);
    static const int ED[4][3] = {{0, 1, 3}, {1, 2, 0}, {2, 3, 1}, {3, 0, 2}};
    const int e = std::clamp(edge, 0, 3);
    const V3 a = p[ED[e][0]], b = p[ED[e][1]], c = p[ED[e][2]];
    const V3 axis = vpNorm(vpSub(b, a));
    const V3 inward = vpSub(c, a);
    const double len = std::sqrt(vpDot(inward, inward)) * std::max(0.05, depth);
    const V3 out = vpMul(vpNorm(inward), -1.0);
    const double th = (180.0 - angleDeg) * LG_PI / 180.0;

    auto project = [&](V3 x, std::array<double, 2>& o) -> bool {
        if (x[2] <= 1e-9) return false;
        o = {cx + focal * x[0] / x[2], cy + focal * x[1] / x[2]};
        return true;
    };

    bool hasBest = false;
    double bestScore = -1e300;
    std::array<std::array<double, 2>, 4> bestQ{};
    for (double sgn : {1.0, -1.0}) {
        const double sn = std::sin(sgn * th), cs = std::cos(sgn * th);
        const V3 rot = vpAdd(vpAdd(vpMul(out, cs), vpMul(vpCross(axis, out), sn)), vpMul(axis, vpDot(axis, out) * (1.0 - cs)));
        const V3 a2 = vpAdd(a, vpMul(rot, len)), b2 = vpAdd(b, vpMul(rot, len));
        std::array<double, 2> pa, pb, pa2, pb2;
        if (!(project(a, pa) && project(b, pb) && project(a2, pa2) && project(b2, pb2))) continue;
        V3 n2 = vpNorm(vpCross(vpSub(b, a), vpSub(a2, a)));
        if (vpDot(n2, a) > 0.0) n2 = vpMul(n2, -1.0);
        const double score = vpDot(n2, inward);
        if (!hasBest || score > bestScore) { hasBest = true; bestScore = score; bestQ = {pa, pb, pa2, pb2}; }
    }
    if (!hasBest) return -1;
    FxVpPlane np;
    if (e == 0) np.corners = {bestQ[2], bestQ[3], bestQ[1], bestQ[0]};
    else if (e == 1) np.corners = {bestQ[0], bestQ[2], bestQ[3], bestQ[1]};
    else if (e == 2) np.corners = {bestQ[1], bestQ[0], bestQ[2], bestQ[3]};
    else np.corners = {bestQ[3], bestQ[1], bestQ[0], bestQ[2]};
    planes.push_back(np);
    return (int)planes.size() - 1;
}

int FxVpScene::planeAt(double x, double y) const {
    for (int i = (int)planes.size() - 1; i >= 0; --i) {
        Homog h, inv;
        if (Homog::unitSquareToQuad(planes[i].corners, h) && h.inverse(inv)) {
            double u, v; inv.apply(x, y, u, v);
            if (u >= 0.0 && u <= 1.0 && v >= 0.0 && v <= 1.0) return i;
        }
    }
    return -1;
}

// after PhotoCraft (crates/algo/src/vanishing.rs clone_stroke)
int fxVpCloneStroke(const FxVpScene& sc, Work& w, double srcX, double srcY,
                    const std::vector<std::array<double, 2>>& points, double size, double hardness, float opacity) {
    if (points.empty() || w.w <= 0 || w.h <= 0) return 0;
    const int ps = sc.planeAt(srcX, srcY);
    const int pd = sc.planeAt(points[0][0], points[0][1]);
    if (ps < 0 || pd < 0) return 0;

    Homog hs, hsInv, hd, hdInv;
    if (!Homog::unitSquareToQuad(sc.planes[ps].corners, hs) || !hs.inverse(hsInv)) return 0;
    if (!Homog::unitSquareToQuad(sc.planes[pd].corners, hd) || !hd.inverse(hdInv)) return 0;

    std::array<V3, 4> ptsS, ptsD;
    vpLift(sc.planes[ps], sc.focal, sc.cx, sc.cy, ptsS);
    vpLift(sc.planes[pd], sc.focal, sc.cx, sc.cy, ptsD);
    double lus, lvs, lud, lvd;
    vpMetricLengths(ptsS, lus, lvs);
    vpMetricLengths(ptsD, lud, lvd);

    auto metric = [](const Homog& inv, double lu, double lv, double x, double y) -> std::array<double, 2> {
        double u, v; inv.apply(x, y, u, v);
        return {u * lu, v * lv};
    };
    const auto ms = metric(hsInv, lus, lvs, srcX, srcY);
    const auto md0 = metric(hdInv, lud, lvd, points[0][0], points[0][1]);
    const auto probe = metric(hdInv, lud, lvd, points[0][0] + size * 0.5, points[0][1]);
    const double rm = std::max(1e-9, std::hypot(probe[0] - md0[0], probe[1] - md0[1]));
    const double offX = ms[0] - md0[0], offY = ms[1] - md0[1];
    if (!std::isfinite(offX) || !std::isfinite(offY) || !std::isfinite(rm)) return 0;

    const Work srcCopy = w;
    const int W = w.w, H = w.h;
    int dabs = 0;
    const double hard = std::clamp(hardness, 0.0, 0.99);

    for (const auto& pt : points) {
        const auto mc = metric(hdInv, lud, lvd, pt[0], pt[1]);
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
        for (int k = 0; k < 16; ++k) {
            const double a = (double)k / 16.0 * LG_TAU;
            double ix, iy;
            hd.apply((mc[0] + rm * std::cos(a)) / lud, (mc[1] + rm * std::sin(a)) / lvd, ix, iy);
            x0 = std::min(x0, ix); y0 = std::min(y0, iy);
            x1 = std::max(x1, ix); y1 = std::max(y1, iy);
        }
        const int bx0 = std::max(0, (int)std::floor(x0)), by0 = std::max(0, (int)std::floor(y0));
        const int bx1 = std::min(W - 1, (int)std::ceil(x1)), by1 = std::min(H - 1, (int)std::ceil(y1));
        if (bx0 > bx1 || by0 > by1) continue;
        bool touched = false;
        for (int y = by0; y <= by1; ++y) {
            for (int x = bx0; x <= bx1; ++x) {
                const auto m = metric(hdInv, lud, lvd, (double)x + 0.5, (double)y + 0.5);
                const double d = std::hypot(m[0] - mc[0], m[1] - mc[1]) / rm;
                if (!(d < 1.0)) continue;
                const double fall = d <= hard ? 1.0 : (1.0 - (d - hard) / (1.0 - hard));
                const float k = (float)(fall * fall * (3.0 - 2.0 * fall)) * opacity;
                double sx, sy;
                hs.apply((m[0] + offX) / lus, (m[1] + offY) / lvs, sx, sy);
                if (!std::isfinite(sx) || !std::isfinite(sy)) continue;
                const double fx = sx - 0.5, fy = sy - 0.5;
                const int ix0 = (int)std::floor(fx), iy0 = (int)std::floor(fy);
                const float tx = (float)(fx - ix0), ty = (float)(fy - iy0);
                auto rd = [&](int qx, int qy, int c) {
                    if (qx < 0 || qy < 0 || qx >= W || qy >= H) return 0.0f;
                    return srcCopy.px[((size_t)qy * W + qx) * 4 + c];
                };
                float* dst = w.at(x, y);
                for (int c = 0; c < 4; ++c) {
                    const float sv = (rd(ix0, iy0, c) * (1.0f - tx) + rd(ix0 + 1, iy0, c) * tx) * (1.0f - ty) +
                                     (rd(ix0, iy0 + 1, c) * (1.0f - tx) + rd(ix0 + 1, iy0 + 1, c) * tx) * ty;
                    dst[c] += (sv - dst[c]) * k;
                }
                touched = true;
            }
        }
        if (touched) ++dabs;
    }
    return dabs;
}

// ===========================================================================
// Interactive Dialog UIs for Lens Correction, Adaptive Wide Angle, Vanishing Point
// ===========================================================================

bool drawLensCorrectionUI(FilterRecord& r, const Doc& doc) {
    bool ch = false;
    ImGui::SeparatorText("Auto Correction");
    ch |= ImGui::Checkbox("Use Generic Lens Profile", &r.pb[0]);
    if (r.pb[0]) {
        ImGui::SliderFloat("Focal Length (35mm eq.)", &r.pf[9], 12.0f, 200.0f, "%.0f mm"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::Checkbox("Geometric Distortion", &r.pb[1]);
        ch |= ImGui::Checkbox("Chromatic Aberration", &r.pb[2]);
        ch |= ImGui::Checkbox("Vignette", &r.pb[3]);
    }
    ImGui::SeparatorText("Custom");
    ImGui::SliderFloat("Remove Distortion", &r.pf[0], -100.0f, 100.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Fix Red/Cyan Fringe", &r.pf[1], -100.0f, 100.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Fix Blue/Yellow Fringe", &r.pf[2], -100.0f, 100.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Vignette Amount", &r.pf[3], -100.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Vignette Midpoint", &r.pf[4], 0.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SeparatorText("Transform");
    ImGui::SliderFloat("Vertical Perspective", &r.pf[5], -100.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Horizontal Perspective", &r.pf[6], -100.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Angle", &r.pf[7], -180.0f, 180.0f, "%.1f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Scale", &r.pf[8], 50.0f, 150.0f, "%.1f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::Button("Auto Scale")) {
        FxLensCorrection lc;
        lc.useProfile = r.pb[0]; lc.profileFocal35mm = r.pf[9];
        lc.correctDistortion = r.pb[1]; lc.correctCa = r.pb[2]; lc.correctVignette = r.pb[3];
        lc.distortion = r.pf[0]; lc.redCyan = r.pf[1]; lc.blueYellow = r.pf[2];
        lc.vignetteAmount = r.pf[3]; lc.vignetteMidpoint = r.pf[4];
        lc.vertical = r.pf[5]; lc.horizontal = r.pf[6]; lc.angle = r.pf[7]; lc.scale = 100.0;
        r.pf[8] = (float)std::clamp(fxLensAutoScale(lc, {0, 0, doc.w, doc.h}), 50.0, 150.0);
        ch = true;
    }
    const char* edges[] = {"Transparency", "Edge Extension", "Solid Color"};
    ch |= ImGui::Combo("Edge", &r.pi[0], edges, 3);
    if (r.pi[0] == FX_LENS_EDGE_COLOR) ch |= ImGui::ColorEdit3("Edge Color", r.color, ImGuiColorEditFlags_NoInputs);
    return ch;
}

bool drawWideAngleUI(FilterRecord& r, const Doc& doc) {
    bool ch = false;
    const char* models[] = {"Auto", "Fisheye", "Perspective", "Full Spherical"};
    ch |= ImGui::Combo("Correction", &r.pi[0], models, 4);
    ImGui::SliderFloat("Focal Length (mm)", &r.pf[0], 0.0f, 100.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Crop Factor", &r.pf[1], 0.5f, 4.0f, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Scale", &r.pf[2], 50.0f, 200.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    const char* orients[] = {"Free", "Horizontal", "Vertical"};
    ImGui::Combo("New Line Orientation", &r.pi[1], orients, 3);

    // Constraints stored as groups of 5 floats in extraF: [ax, ay, bx, by, orient]
    const int nCons = (int)(r.extraF.size() / 5);
    ImGui::SeparatorText("Constraints (drag lines to straighten)");
    const float aspect = doc.h > 0 ? (float)doc.w / (float)doc.h : 1.0f;
    const float padW = 260.0f, padH = std::clamp(padW / std::max(0.25f, aspect), 100.0f, 200.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##widePad", ImVec2(padW, padH));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + padW, p0.y + padH), IM_COL32(34, 34, 38, 255));
    dl->AddRect(p0, ImVec2(p0.x + padW, p0.y + padH), IM_COL32(100, 100, 110, 255));
    for (int i = 0; i < nCons; ++i) {
        const float x1 = p0.x + r.extraF[i * 5 + 0] * padW, y1 = p0.y + r.extraF[i * 5 + 1] * padH;
        const float x2 = p0.x + r.extraF[i * 5 + 2] * padW, y2 = p0.y + r.extraF[i * 5 + 3] * padH;
        const int ori = (int)r.extraF[i * 5 + 4];
        const ImU32 col = ori == 1 ? IM_COL32(255, 220, 60, 240) : (ori == 2 ? IM_COL32(240, 100, 240, 240) : IM_COL32(80, 210, 255, 240));
        dl->AddLine(ImVec2(x1, y1), ImVec2(x2, y2), col, 2.0f);
        dl->AddCircleFilled(ImVec2(x1, y1), 3.0f, col);
        dl->AddCircleFilled(ImVec2(x2, y2), 3.0f, col);
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        const float nx = std::clamp((mouse.x - p0.x) / padW, 0.0f, 1.0f);
        const float ny = std::clamp((mouse.y - p0.y) / padH, 0.0f, 1.0f);
        r.extraF.push_back(nx); r.extraF.push_back(ny);
        r.extraF.push_back(nx); r.extraF.push_back(ny);
        r.extraF.push_back((float)r.pi[1]);
    } else if (ImGui::IsItemActive() && r.extraF.size() >= 5) {
        const size_t base = r.extraF.size() - 5;
        r.extraF[base + 2] = std::clamp((mouse.x - p0.x) / padW, 0.0f, 1.0f);
        r.extraF[base + 3] = std::clamp((mouse.y - p0.y) / padH, 0.0f, 1.0f);
    } else if (ImGui::IsItemDeactivated()) {
        ch = true;
    }
    if (ImGui::Button("Undo Line") && r.extraF.size() >= 5) { r.extraF.resize(r.extraF.size() - 5); ch = true; }
    ImGui::SameLine();
    if (ImGui::Button("Clear All") && !r.extraF.empty()) { r.extraF.clear(); ch = true; }
    ImGui::TextDisabled("Constraints: %d", (int)(r.extraF.size() / 5));
    return ch;
}

bool drawVanishingPointUI(FilterRecord& r, const Doc& doc) {
    bool ch = false;
    // Plane corners normalized in extraF[0..7]; clone src in pf[0..1], dest in pf[2..3], size pf[4], hardness pf[5], opacity pf[6]
    if (r.extraF.size() < 8) r.extraF = {0.15f, 0.25f, 0.85f, 0.25f, 0.9f, 0.85f, 0.1f, 0.85f};
    ImGui::SeparatorText("Perspective Plane & Clone");
    ImGui::SliderFloat("Brush Size (px)", &r.pf[4], 4.0f, 200.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Hardness", &r.pf[5], 0.0f, 100.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat("Opacity", &r.pf[6], 1.0f, 100.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    const char* vpModes[] = {"Edit Plane Corners", "Set Clone Source", "Paint Perspective Clone"};
    ImGui::Combo("Mode", &r.pi[0], vpModes, 3);

    const float aspect = doc.h > 0 ? (float)doc.w / (float)doc.h : 1.0f;
    const float padW = 260.0f, padH = std::clamp(padW / std::max(0.25f, aspect), 100.0f, 200.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##vpPad", ImVec2(padW, padH));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + padW, p0.y + padH), IM_COL32(34, 34, 38, 255));
    dl->AddRect(p0, ImVec2(p0.x + padW, p0.y + padH), IM_COL32(100, 100, 110, 255));

    FxVpPlane pl;
    for (int i = 0; i < 4; ++i) pl.corners[i] = {r.extraF[i * 2] * doc.w, r.extraF[i * 2 + 1] * doc.h};
    const int chk = pl.check(doc.w * 0.5, doc.h * 0.5);
    const ImU32 gridCol = chk == FX_VP_VALID ? IM_COL32(70, 160, 255, 230) :
                          (chk == FX_VP_QUESTIONABLE ? IM_COL32(240, 200, 50, 230) : IM_COL32(240, 60, 60, 230));
    ImVec2 pts[4];
    for (int i = 0; i < 4; ++i) pts[i] = ImVec2(p0.x + r.extraF[i * 2] * padW, p0.y + r.extraF[i * 2 + 1] * padH);
    for (int i = 0; i < 4; ++i) {
        dl->AddLine(pts[i], pts[(i + 1) % 4], gridCol, 2.0f);
        dl->AddCircleFilled(pts[i], 4.0f, gridCol);
    }
    // Clone source crosshair
    const ImVec2 srcPt(p0.x + r.pf[0] * padW, p0.y + r.pf[1] * padH);
    dl->AddCircle(srcPt, 5.0f, IM_COL32(100, 255, 130, 230));

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActive()) {
        const float nx = std::clamp((mouse.x - p0.x) / padW, 0.0f, 1.0f);
        const float ny = std::clamp((mouse.y - p0.y) / padH, 0.0f, 1.0f);
        if (r.pi[0] == 0) {
            // Move nearest corner
            int best = 0; float bd = 1e9f;
            for (int i = 0; i < 4; ++i) {
                const float d = std::hypot(r.extraF[i * 2] - nx, r.extraF[i * 2 + 1] - ny);
                if (d < bd) { bd = d; best = i; }
            }
            r.extraF[best * 2] = nx; r.extraF[best * 2 + 1] = ny;
        } else if (r.pi[0] == 1) {
            r.pf[0] = nx; r.pf[1] = ny;
        } else {
            // Append clone dab (stored starting at extraF[8..])
            if (r.extraF.size() < 8 + 2000) {
                r.extraF.push_back(nx); r.extraF.push_back(ny);
                ch = true;
            }
        }
    }
    if (ImGui::Button("Clear Clone Strokes") && r.extraF.size() > 8) { r.extraF.resize(8); ch = true; }
    ImGui::TextDisabled("Plane: %s | Dabs: %d", chk == FX_VP_VALID ? "Valid" : (chk == FX_VP_QUESTIONABLE ? "Questionable" : "Invalid"),
                        std::max(0, (int)(r.extraF.size() - 8) / 2));
    return ch;
}
