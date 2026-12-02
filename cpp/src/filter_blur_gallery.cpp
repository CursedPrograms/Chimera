// Chimera - Blur Gallery filters ported from PhotoCraft (crates/algo/src/gallery.rs, spin_plan.rs):
//   - Field Blur (multi-pin inverse-distance weighted Gaussian stack)
//   - Iris Blur (multi-pin superelliptical sharp core + feathered blur)
//   - Tilt-Shift (rotated sharp band + smooth transition)
//   - Path Blur (tangent motion blur along polylines with taper)
//   - Spin Blur (rotational arc blur inside feathered ellipses)
#include "filters.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

static const float BG_PI = 3.14159265358979323846f;

template <class F> static void bgParallelRows(int h, const F& fn) {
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

static inline float finiteOr(float v, float fallback) { return std::isfinite(v) ? v : fallback; }

// after PhotoCraft (crates/algo/src/gallery.rs sigma_of)
static inline float sigmaOf(float blur) {
    if (!std::isfinite(blur)) return 0.0f;
    return std::clamp(blur, 0.0f, 500.0f) * 0.6f;
}

static inline float shortSide(FxBox b) {
    return (float)std::max(1, std::min(b.x1 - b.x0, b.y1 - b.y0));
}

// Premultiplied bilinear sample clamped to clip box (after PhotoCraft fxutil.rs add_sample_premul)
static inline void addSamplePremul(const Work& src, float sx, float sy, FxBox clip, float acc[4]) {
    const float fx = sx - 0.5f;
    const float fy = sy - 0.5f;
    const int x0 = (int)std::floor(fx);
    const int y0 = (int)std::floor(fy);
    const float tx = fx - (float)x0;
    const float ty = fy - (float)y0;
    const int xs[2] = {std::clamp(x0, clip.x0, clip.x1 - 1), std::clamp(x0 + 1, clip.x0, clip.x1 - 1)};
    const int ys[2] = {std::clamp(y0, clip.y0, clip.y1 - 1), std::clamp(y0 + 1, clip.y0, clip.y1 - 1)};
    const float wx[2] = {1.0f - tx, tx};
    const float wy[2] = {1.0f - ty, ty};
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            const float* p = &src.px[((size_t)ys[j] * src.w + xs[i]) * 4];
            const float wt = wx[i] * wy[j];
            const float a = p[3] * wt;
            acc[0] += p[0] * a;
            acc[1] += p[1] * a;
            acc[2] += p[2] * a;
            acc[3] += a;
        }
    }
}

static inline void bgUnpremul(float px[4]) {
    const float a = px[3];
    if (a > 1e-7f) {
        px[0] /= a;
        px[1] /= a;
        px[2] /= a;
    } else {
        px[0] = px[1] = px[2] = 0.0f;
    }
}

// Fast premultiplied box-cascade Gaussian blur of a raw premultiplied RGBA float buffer.
// after PhotoCraft (crates/algo/src/fxutil.rs gauss_blur_n / gauss_box_radii)
static void boxPassLinePremul(std::vector<float>& buf, std::vector<float>& tmp, int W, int H, int r) {
    if (r <= 0 || W <= 0 || H <= 0) return;
    const double inv = 1.0 / (double)(2 * r + 1);
    // Horizontal
    bgParallelRows(H, [&](int y) {
        const float* src = &buf[(size_t)y * W * 4];
        float* dst = &tmp[(size_t)y * W * 4];
        double acc[4] = {0, 0, 0, 0};
        for (int dx = -r; dx <= r; ++dx) {
            const int sx = std::clamp(dx, 0, W - 1);
            for (int c = 0; c < 4; ++c) acc[c] += (double)src[(size_t)sx * 4 + c];
        }
        for (int x = 0; x < W; ++x) {
            for (int c = 0; c < 4; ++c) dst[(size_t)x * 4 + c] = (float)(acc[c] * inv);
            const int addX = std::clamp(x + r + 1, 0, W - 1);
            const int subX = std::clamp(x - r, 0, W - 1);
            for (int c = 0; c < 4; ++c) acc[c] += (double)src[(size_t)addX * 4 + c] - (double)src[(size_t)subX * 4 + c];
        }
    });
    // Vertical
    bgParallelRows(W, [&](int x) {
        double acc[4] = {0, 0, 0, 0};
        for (int dy = -r; dy <= r; ++dy) {
            const int sy = std::clamp(dy, 0, H - 1);
            for (int c = 0; c < 4; ++c) acc[c] += (double)tmp[((size_t)sy * W + x) * 4 + c];
        }
        for (int y = 0; y < H; ++y) {
            float* dst = &buf[((size_t)y * W + x) * 4];
            for (int c = 0; c < 4; ++c) dst[c] = (float)(acc[c] * inv);
            const int addY = std::clamp(y + r + 1, 0, H - 1);
            const int subY = std::clamp(y - r, 0, H - 1);
            for (int c = 0; c < 4; ++c) acc[c] += (double)tmp[((size_t)addY * W + x) * 4 + c] - (double)tmp[((size_t)subY * W + x) * 4 + c];
        }
    });
}

static void gaussBlurPremul(std::vector<float>& buf, int W, int H, float sigma) {
    if (sigma < 0.3f || W <= 0 || H <= 0) return;
    const float wIdeal = std::sqrt(12.0f * sigma * sigma / 3.0f + 1.0f);
    int wl = (int)std::floor(wIdeal);
    if (wl % 2 == 0) wl -= 1;
    wl = std::max(1, wl);
    const int wu = wl + 2;
    const float mIdeal = (12.0f * sigma * sigma - 3.0f * (float)(wl * wl) - 12.0f * (float)wl - 9.0f) / (-4.0f * (float)wl - 4.0f);
    const int m = std::clamp((int)std::lround(mIdeal), 0, 3);
    std::vector<float> tmp(buf.size());
    for (int i = 0; i < 3; ++i) {
        const int r = ((i < m ? wl : wu) - 1) / 2;
        boxPassLinePremul(buf, tmp, W, H, r);
    }
}

// after PhotoCraft (crates/algo/src/gallery.rs variable_blur)
static void variableBlur(Work& w, float smax, const std::function<float(float, float)>& sigmaFn) {
    if (w.w <= 0 || w.h <= 0 || !std::isfinite(smax) || smax < 0.3f) return;
    static const int LEVELS = 6;
    const int W = w.w, H = w.h;
    const size_t pixels = (size_t)W * H;

    float lv[LEVELS + 1];
    lv[0] = 0.0f;
    for (int k = 0; k < LEVELS; ++k) {
        lv[k + 1] = smax / std::pow(2.0f, (float)(LEVELS - 1 - k));
    }

    std::vector<float> sig(pixels);
    bgParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float s = sigmaFn((float)x + 0.5f, (float)y + 0.5f);
            sig[(size_t)y * W + x] = std::isfinite(s) ? std::clamp(s, 0.0f, smax) : 0.0f;
        }
    });

    auto weight = [&](int k, float s) -> float {
        const float c = lv[k];
        if (k > 0 && s >= lv[k - 1] && s <= c) {
            return (s - lv[k - 1]) / std::max(1e-6f, c - lv[k - 1]);
        }
        if (k < LEVELS && s >= c && s <= lv[k + 1]) {
            return (lv[k + 1] - s) / std::max(1e-6f, lv[k + 1] - c);
        }
        if (k == LEVELS && s >= c) return 1.0f;
        return 0.0f;
    };

    std::vector<float> prem(pixels * 4);
    for (size_t i = 0; i < pixels; ++i) {
        const float a = w.px[i * 4 + 3];
        prem[i * 4 + 0] = w.px[i * 4 + 0] * a;
        prem[i * 4 + 1] = w.px[i * 4 + 1] * a;
        prem[i * 4 + 2] = w.px[i * 4 + 2] * a;
        prem[i * 4 + 3] = a;
    }

    std::vector<float> acc(pixels * 4, 0.0f);
    std::vector<float> buf;

    for (int k = 0; k <= LEVELS; ++k) {
        bool needed = false;
        for (size_t i = 0; i < pixels; ++i) {
            if (weight(k, sig[i]) > 0.0f) { needed = true; break; }
        }
        if (!needed) continue;
        const float* levelData = nullptr;
        if (k == 0) {
            levelData = prem.data();
        } else {
            buf = prem;
            gaussBlurPremul(buf, W, H, lv[k]);
            levelData = buf.data();
        }
        bgParallelRows(H, [&](int y) {
            for (int x = 0; x < W; ++x) {
                const size_t i = (size_t)y * W + x;
                const float wk = weight(k, sig[i]);
                if (wk <= 0.0f) continue;
                acc[i * 4 + 0] += levelData[i * 4 + 0] * wk;
                acc[i * 4 + 1] += levelData[i * 4 + 1] * wk;
                acc[i * 4 + 2] += levelData[i * 4 + 2] * wk;
                acc[i * 4 + 3] += levelData[i * 4 + 3] * wk;
            }
        });
    }

    for (size_t i = 0; i < pixels; ++i) {
        float px[4] = {acc[i * 4 + 0], acc[i * 4 + 1], acc[i * 4 + 2], acc[i * 4 + 3]};
        bgUnpremul(px);
        w.px[i * 4 + 0] = std::clamp(px[0], 0.0f, 1.0f);
        w.px[i * 4 + 1] = std::clamp(px[1], 0.0f, 1.0f);
        w.px[i * 4 + 2] = std::clamp(px[2], 0.0f, 1.0f);
        w.px[i * 4 + 3] = std::clamp(px[3], 0.0f, 1.0f);
    }
}

// after PhotoCraft (crates/algo/src/gallery.rs tilt_shift)
void fxTiltShift(Work& w, FxBox b, float blur, float cxNorm, float cyNorm, float angle, float focus, float transition) {
    if (w.w <= 0 || w.h <= 0 || !std::isfinite(blur)) return;
    const float smax = sigmaOf(blur);
    if (smax < 0.3f) return;
    const float ss = shortSide(b);
    const float cx = (float)b.x0 + finiteOr(cxNorm, 0.5f) * (float)(b.x1 - b.x0);
    const float cy = (float)b.y0 + finiteOr(cyNorm, 0.5f) * (float)(b.y1 - b.y0);
    const float rad = finiteOr(angle, 0.0f) * BG_PI / 180.0f;
    const float nx = std::sin(rad), ny = std::cos(rad);
    const float f0 = std::max(0.0f, finiteOr(focus, 0.1f));
    const float f1 = f0 + std::max(1e-3f, finiteOr(transition, 0.15f));
    variableBlur(w, smax, [&](float x, float y) {
        const float d = std::fabs((x - cx) * nx + (y - cy) * ny) / ss;
        return smax * fxSmoothstep(f0, f1, d);
    });
}

// after PhotoCraft (crates/algo/src/gallery.rs iris & PreparedIris)
void fxIrisBlur(Work& w, FxBox b, const std::vector<FxIrisPin>& pins) {
    if (w.w <= 0 || w.h <= 0 || pins.empty()) return;
    float smax = 0.0f;
    for (const auto& p : pins) smax = std::max(smax, sigmaOf(p.blur));
    if (smax < 0.3f) return;

    const float ss = shortSide(b);
    struct Prep {
        float cx, cy, rx, ry, sn, cs, exp, feather, blur;
        float sigma(float x, float y) const {
            const float dx = x - cx, dy = y - cy;
            const float u = (dx * cs + dy * sn) / rx;
            const float v = (-dx * sn + dy * cs) / ry;
            float e;
            if (std::fabs(u) >= 1.0f || std::fabs(v) >= 1.0f) {
                e = 1e30f;
            } else if (std::fabs(exp - 2.0f) < 1e-3f) {
                e = std::sqrt(u * u + v * v);
            } else {
                e = std::pow(std::pow(std::fabs(u), exp) + std::pow(std::fabs(v), exp), 1.0f / exp);
            }
            if (!std::isfinite(e)) e = 1e30f;
            return blur * fxSmoothstep(feather, 1.0f, e);
        }
    };
    std::vector<Prep> prep;
    prep.reserve(pins.size());
    for (const auto& p : pins) {
        const float ang = finiteOr(p.angle, 0.0f) * BG_PI / 180.0f;
        prep.push_back({
            (float)b.x0 + finiteOr(p.x, 0.5f) * (float)(b.x1 - b.x0),
            (float)b.y0 + finiteOr(p.y, 0.5f) * (float)(b.y1 - b.y0),
            std::max(1e-3f, finiteOr(p.radiusX, 0.35f)) * ss,
            std::max(1e-3f, finiteOr(p.radiusY, 0.25f)) * ss,
            std::sin(ang),
            std::cos(ang),
            2.0f + std::clamp(finiteOr(p.roundness, 0.0f), 0.0f, 100.0f) / 100.0f * 6.0f,
            std::clamp(finiteOr(p.feather, 0.5f), 0.0f, 0.999f),
            sigmaOf(p.blur)
        });
    }
    variableBlur(w, smax, [&](float x, float y) {
        float best = 1e30f;
        for (const auto& pr : prep) best = std::min(best, pr.sigma(x, y));
        return best;
    });
}

// after PhotoCraft (crates/algo/src/gallery.rs field)
void fxFieldBlur(Work& w, FxBox b, const std::vector<FxFieldPin>& pins) {
    if (w.w <= 0 || w.h <= 0 || pins.empty()) return;
    float smax = 0.0f;
    struct Pt { float x, y, sg; };
    std::vector<Pt> pts;
    pts.reserve(pins.size());
    for (const auto& p : pins) {
        const float sg = sigmaOf(p.blur);
        smax = std::max(smax, sg);
        pts.push_back({
            (float)b.x0 + finiteOr(p.x, 0.5f) * (float)(b.x1 - b.x0),
            (float)b.y0 + finiteOr(p.y, 0.5f) * (float)(b.y1 - b.y0),
            sg
        });
    }
    if (smax < 0.3f) return;
    variableBlur(w, smax, [&](float x, float y) {
        float ws = 0.0f, s = 0.0f;
        for (const auto& pt : pts) {
            const float dx = x - pt.x, dy = y - pt.y;
            const float wt = 1.0f / (dx * dx + dy * dy + 1.0f);
            ws += wt;
            s += wt * pt.sg;
        }
        return ws > 0.0f ? s / ws : 0.0f;
    });
}

// after PhotoCraft (crates/algo/src/gallery.rs spin & pin_distance)
void fxSpinBlur(Work& w, FxBox b, const std::vector<FxSpinPin>& pins) {
    if (w.w <= 0 || w.h <= 0 || pins.empty()) return;
    const FxBox clip{std::max(0, b.x0), std::max(0, b.y0), std::min(w.w, b.x1), std::min(w.h, b.y1)};
    if (clip.x1 <= clip.x0 || clip.y1 <= clip.y0) return;
    const float ss = shortSide(b);
    const Work src = w;
    const int W = w.w, H = w.h;

    bgParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float fx = (float)x + 0.5f;
            const float fy = (float)y + 0.5f;
            float* out = w.at(x, y);
            for (const auto& p : pins) {
                const float cx = (float)b.x0 + finiteOr(p.x, 0.5f) * (float)(b.x1 - b.x0);
                const float cy = (float)b.y0 + finiteOr(p.y, 0.5f) * (float)(b.y1 - b.y0);
                const float rx = std::max(1e-3f, finiteOr(p.radiusX, 0.3f)) * ss;
                const float ry = std::max(1e-3f, finiteOr(p.radiusY, 0.3f)) * ss;
                const float ang = finiteOr(p.angle, 0.0f) * BG_PI / 180.0f;
                const float sa = std::sin(ang), ca = std::cos(ang);
                const float dx = fx - cx, dy = fy - cy;
                const float u = (dx * ca + dy * sa) / rx;
                const float v = (-dx * sa + dy * ca) / ry;
                const float e = std::sqrt(u * u + v * v);
                if (!std::isfinite(e) || e >= 1.0f) continue;

                const float theta = std::clamp(finiteOr(p.blurAngle, 15.0f), 0.0f, 360.0f) * BG_PI / 180.0f;
                const float rpx = std::max(0.0f, e * std::max(rx, ry));
                const int m = (std::isfinite(rpx) && std::isfinite(theta))
                    ? std::clamp((int)std::ceil(theta * rpx * 0.5f), 2, 64)
                    : 2;
                float acc[4] = {0, 0, 0, 0};
                for (int j = 0; j < m; ++j) {
                    const float phi = theta * ((float)j / (float)(m - 1) - 0.5f);
                    const float sp = std::sin(phi), cp = std::cos(phi);
                    const float ru = u * cp - v * sp;
                    const float rv = u * sp + v * cp;
                    const float lu = ru * rx, lv = rv * ry;
                    const float sx = cx + lu * ca - lv * sa;
                    const float sy = cy + lu * sa + lv * ca;
                    addSamplePremul(src, sx, sy, clip, acc);
                }
                for (int c = 0; c < 4; ++c) acc[c] /= (float)m;
                bgUnpremul(acc);
                const float k = 1.0f - fxSmoothstep(0.85f, 1.0f, e);
                for (int c = 0; c < 4; ++c) out[c] = std::clamp(out[c] + (acc[c] - out[c]) * k, 0.0f, 1.0f);
                break;
            }
        }
    });
}

// after PhotoCraft (crates/algo/src/gallery.rs path)
void fxPathBlur(Work& w, FxBox b, const std::vector<FxBlurPath>& paths) {
    if (w.w <= 0 || w.h <= 0 || paths.empty()) return;
    const FxBox clip{std::max(0, b.x0), std::max(0, b.y0), std::min(w.w, b.x1), std::min(w.h, b.y1)};
    if (clip.x1 <= clip.x0 || clip.y1 <= clip.y0) return;
    const float bw = (float)(b.x1 - b.x0), bh = (float)(b.y1 - b.y0);

    struct Seg { float ax, ay, bx, by, speed, taper, t0, t1; };
    std::vector<Seg> segs;
    for (const auto& p : paths) {
        if (p.points.size() < 2) continue;
        std::vector<std::pair<float, float>> pts;
        pts.reserve(p.points.size());
        for (const auto& q : p.points) {
            pts.push_back({(float)b.x0 + finiteOr(q.first, 0.5f) * bw, (float)b.y0 + finiteOr(q.second, 0.5f) * bh});
        }
        float total = 0.0f;
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            total += std::hypot(pts[i + 1].first - pts[i].first, pts[i + 1].second - pts[i].second);
        }
        total = std::max(1e-3f, total);
        float run = 0.0f;
        const float speed = std::clamp(finiteOr(p.speed, 50.0f), 0.0f, 500.0f);
        const float taper = std::clamp(finiteOr(p.taper, 0.0f), 0.0f, 100.0f) / 100.0f;
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const float l = std::hypot(pts[i + 1].first - pts[i].first, pts[i + 1].second - pts[i].second);
            segs.push_back({pts[i].first, pts[i].second, pts[i + 1].first, pts[i + 1].second, speed, taper, run / total, (run + l) / total});
            run += l;
        }
    }
    if (segs.empty()) return;

    const Work src = w;
    const int W = w.w, H = w.h;
    bgParallelRows(H, [&](int y) {
        for (int x = 0; x < W; ++x) {
            const float fx = (float)x + 0.5f;
            const float fy = (float)y + 0.5f;
            float dx = 0.0f, dy = 0.0f, lenAcc = 0.0f, ws = 0.0f;
            for (const auto& sg : segs) {
                const float sx = sg.bx - sg.ax, sy = sg.by - sg.ay;
                const float l2 = std::max(1e-6f, sx * sx + sy * sy);
                const float t = std::clamp(((fx - sg.ax) * sx + (fy - sg.ay) * sy) / l2, 0.0f, 1.0f);
                const float rx = fx - sg.ax - sx * t;
                const float ry = fy - sg.ay - sy * t;
                const float wt = 1.0f / (rx * rx + ry * ry + 1.0f);
                const float l = std::sqrt(l2);
                const float along = sg.t0 + (sg.t1 - sg.t0) * t;
                dx += wt * sx / l;
                dy += wt * sy / l;
                lenAcc += wt * std::fabs(sg.speed) * (1.0f - sg.taper * along);
                ws += wt;
            }
            const float m = std::sqrt(dx * dx + dy * dy);
            const float len = ws > 0.0f ? lenAcc / ws : 0.0f;
            if (m < 1e-6f || len < 0.5f) continue;
            const float ux = dx / m, uy = dy / m;
            const int steps = std::clamp((int)std::ceil(len / 1.5f) + 1, 2, 64);
            float acc[4] = {0, 0, 0, 0};
            for (int j = 0; j < steps; ++j) {
                const float o = len * ((float)j / (float)(steps - 1) - 0.5f);
                addSamplePremul(src, fx + ux * o, fy + uy * o, clip, acc);
            }
            for (int c = 0; c < 4; ++c) acc[c] /= (float)steps;
            bgUnpremul(acc);
            float* out = w.at(x, y);
            for (int c = 0; c < 4; ++c) out[c] = std::clamp(acc[c], 0.0f, 1.0f);
        }
    });
}
