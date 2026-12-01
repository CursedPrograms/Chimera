// Chimera - Merge to HDR Pro: Ward MTB alignment, Debevec-Malik response recovery, radiance merge,
// ghost removal and all four tone mapping methods (including checked Local Adaptation).
// Ported from PhotoCraft (crates/algo/src/hdr.rs, tone.rs, tone/checked_hdr.rs, fxutil.rs;
// crates/engine/src/cmd/photo_cmds.rs).
#include "merge.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace Merge {

namespace {

constexpr double kLn2 = 0.69314718055994530942;

inline float clampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double clampD(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int64_t clampI64(int64_t v, int64_t lo, int64_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline bool totalLessF(float a, float b) {
    if (std::isnan(a)) return false;
    if (std::isnan(b)) return true;
    return a < b;
}

inline bool totalLessD(double a, double b) {
    if (std::isnan(a)) return false;
    if (std::isnan(b)) return true;
    return a < b;
}

inline float luma709(const std::array<float, 4>& c) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

inline float luma601(const std::array<float, 3>& c) {
    return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

inline double wideLuma601(const std::array<double, 3>& c) {
    return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2];
}

// after PhotoCraft (crates/algo/src/hdr.rs hat)
inline double hat(double z) {
    return (std::max)(z <= 127.5 ? z : (255.0 - z), 0.0);
}

// after PhotoCraft (crates/algo/src/fxutil.rs gauss_box_radii)
std::array<size_t, 3> gaussBoxRadii(float sigma) {
    const float n = 3.0f;
    const float wIdeal = std::sqrt(12.0f * sigma * sigma / n + 1.0f);
    int wl = int(std::floor(wIdeal));
    if (wl % 2 == 0) --wl;
    wl = (std::max)(wl, 1);
    const int wu = wl + 2;
    const float mF = (12.0f * sigma * sigma - n * float(wl * wl) - 4.0f * n * float(wl) - 3.0f * n) / (-4.0f * float(wl) - 4.0f);
    const size_t m = size_t(clampF(std::round(mF), 0.0f, n));
    std::array<size_t, 3> radii{};
    for (size_t i = 0; i < 3; ++i) radii[i] = i < m ? size_t((wl - 1) / 2) : size_t((wu - 1) / 2);
    // Prevent degeneration for small sigmas (#706).
    if (radii[0] == 0 && radii[1] == 0 && radii[2] == 0) radii[0] = 1;
    return radii;
}

// after PhotoCraft (crates/algo/src/tone/checked_hdr.rs blur & fxutil.rs gauss_blur_n)
void gaussBlur1(std::vector<float>& buf, size_t w, size_t h, float sigma) {
    if (w == 0 || h == 0) return;
    const auto radii = gaussBoxRadii(sigma);
    std::vector<float> scratch((std::max)(w, h), 0.0f);
    for (size_t radius : radii) {
        if (radius == 0) continue;
        const int64_t r = int64_t(radius);
        const double norm = 1.0 / double(2 * radius + 1);
        for (size_t y = 0; y < h; ++y) {
            float* row = buf.data() + y * w;
            std::copy(row, row + w, scratch.begin());
            auto at = [&](int64_t x) { return double(scratch[size_t(clampI64(x, 0, int64_t(w) - 1))]); };
            double sum = 0.0;
            for (int64_t k = -r; k <= r; ++k) sum += at(k);
            for (size_t x = 0; x < w; ++x) {
                row[x] = float(sum * norm);
                sum += at(int64_t(x) + r + 1) - at(int64_t(x) - r);
            }
        }
    }
    for (size_t radius : radii) {
        if (radius == 0) continue;
        const int64_t r = int64_t(radius);
        const double norm = 1.0 / double(2 * radius + 1);
        for (size_t x = 0; x < w; ++x) {
            for (size_t y = 0; y < h; ++y) scratch[y] = buf[y * w + x];
            auto at = [&](int64_t y) { return double(scratch[size_t(clampI64(y, 0, int64_t(h) - 1))]); };
            double sum = 0.0;
            for (int64_t k = -r; k <= r; ++k) sum += at(k);
            for (size_t y = 0; y < h; ++y) {
                buf[y * w + x] = float(sum * norm);
                sum += at(int64_t(y) + r + 1) - at(int64_t(y) - r);
            }
        }
    }
}

// after PhotoCraft (crates/algo/src/tone.rs curve_eval)
float curveEval(const std::vector<std::pair<float, float>>& pts, float x) {
    if (pts.size() < 2) return x;
    if (x <= pts.front().first) return pts.front().second;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        if (x <= pts[i + 1].first) {
            const float span = (std::max)(pts[i + 1].first - pts[i].first, 1e-6f);
            return pts[i].second + (pts[i + 1].second - pts[i].second) * (x - pts[i].first) / span;
        }
    }
    return pts.back().second;
}

std::tuple<size_t, size_t, std::vector<float>> shrinkHalf(size_t w, size_t h, const float* g) {
    const size_t nw = (std::max)(w / 2, size_t(1));
    const size_t nh = (std::max)(h / 2, size_t(1));
    std::vector<float> out(nw * nh, 0.0f);
    auto p = [&](size_t xx, size_t yy) { return g[(std::min)(yy, h - 1) * w + (std::min)(xx, w - 1)]; };
    for (size_t y = 0; y < nh; ++y) {
        for (size_t x = 0; x < nw; ++x) {
            out[y * nw + x] = 0.25f * (p(2 * x, 2 * y) + p(2 * x + 1, 2 * y) + p(2 * x, 2 * y + 1) + p(2 * x + 1, 2 * y + 1));
        }
    }
    return {nw, nh, std::move(out)};
}

std::pair<std::vector<uint8_t>, std::vector<uint8_t>> mtbBitmaps(const float* g, size_t n) {
    std::vector<float> s(g, g + n);
    std::sort(s.begin(), s.end(), totalLessF);
    const float med = s[n / 2];
    std::vector<uint8_t> thr(n), excl(n);
    for (size_t i = 0; i < n; ++i) {
        thr[i] = (g[i] > med) ? 1 : 0;
        excl[i] = (std::fabs(g[i] - med) > 4.0f / 255.0f) ? 1 : 0;
    }
    return {std::move(thr), std::move(excl)};
}

double gAt(const std::vector<double>& g, float v) {
    const double x = double(clampF(v, 0.0f, 1.0f)) * 255.0;
    const size_t i = (std::min)(size_t(std::floor(x)), size_t(254));
    const double t = x - double(i);
    return g[i] * (1.0 - t) + g[i + 1] * t;
}

std::vector<std::array<float, 4>> shiftRgba(const std::vector<std::array<float, 4>>& px, size_t w, size_t h, int dx, int dy) {
    std::vector<std::array<float, 4>> out(w * h);
    for (size_t y = 0; y < h; ++y) {
        const size_t sy = size_t(clampI64(int64_t(y) - dy, 0, int64_t(h) - 1));
        for (size_t x = 0; x < w; ++x) {
            const size_t sx = size_t(clampI64(int64_t(x) - dx, 0, int64_t(w) - 1));
            out[y * w + x] = px[sy * w + sx];
        }
    }
    return out;
}

} // namespace

// after PhotoCraft (crates/color/src/convert.rs srgb_to_linear & linear_to_srgb)
float srgbToLinear(float v) {
    if (v <= 0.04045f) return v / 12.92f;
    return std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float linearToSrgb(float v) {
    if (v <= 0.0031308f) return v * 12.92f;
    return 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

// ---------- checked HDR Toning (after PhotoCraft crates/algo/src/tone/checked_hdr.rs & tone.rs) ----------

// after PhotoCraft (crates/algo/src/tone/checked_hdr.rs validate)
HdrError validateHdrToning(const HdrToning& p) {
    const std::tuple<float, float, float> checks[9] = {
        {p.radius, 1.0f, 500.0f},
        {p.strength, 0.1f, 4.0f},
        {p.gamma, 0.1f, 2.0f},
        {p.exposure, -5.0f, 5.0f},
        {p.detail, -100.0f, 300.0f},
        {p.shadow, -100.0f, 100.0f},
        {p.highlight, -100.0f, 100.0f},
        {p.vibrance, -100.0f, 100.0f},
        {p.saturation, -100.0f, 100.0f},
    };
    for (const auto& [v, lo, hi] : checks) {
        if (!std::isfinite(v) || v < lo || v > hi) return HdrError::InvalidParameter;
    }
    if (p.curve.size() > 4096) return HdrError::InvalidParameter;
    for (const auto& [x, y] : p.curve) {
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f) {
            return HdrError::InvalidParameter;
        }
    }
    return HdrError::Ok;
}

// after PhotoCraft (crates/algo/src/tone/checked_hdr.rs process_with)
HdrError hdrToningChecked(std::vector<std::array<float, 4>>& px, size_t w, size_t h, const HdrToning& p) {
    const HdrError verr = validateHdrToning(p);
    if (verr != HdrError::Ok) return verr;
    constexpr size_t kMaxEdge = 65536;
    constexpr size_t kMaxPixels = 64ULL * 1024ULL * 1024ULL;
    if (w == 0 || h == 0 || w > kMaxEdge || h > kMaxEdge) return HdrError::InvalidGeometry;
    if (w > kMaxPixels / h) return HdrError::WorkspaceLimit;
    const size_t count = w * h;
    if (count != px.size()) return HdrError::InvalidGeometry;

    std::vector<float> logl(count, 0.0f);
    for (size_t i = 0; i < count; ++i) {
        const auto& q = px[i];
        if (!std::isfinite(q[0]) || !std::isfinite(q[1]) || !std::isfinite(q[2]) || !std::isfinite(q[3])) {
            return HdrError::NonFiniteSample;
        }
        const float lum = luma601({q[0], q[1], q[2]});
        if (std::isfinite(lum)) {
            logl[i] = std::log((std::max)(lum, 0.0f) + 1e-4f);
        } else {
            logl[i] = float(std::log((std::max)(wideLuma601({double(q[0]), double(q[1]), double(q[2])}), 0.0) + 1e-4));
        }
    }

    std::vector<float> base = logl;
    gaussBlur1(base, w, h, p.radius * 0.5f);

    double total = 0.0;
    size_t visible = 0;
    for (size_t i = 0; i < count; ++i) {
        if (px[i][3] > 0.0f) {
            total += double(base[i]);
            ++visible;
        }
    }
    const float mean = float(total / double((std::max)(visible, size_t(1))));

    auto curve = p.curve;
    std::stable_sort(curve.begin(), curve.end(), [](const auto& a, const auto& b) { return totalLessF(a.first, b.first); });

    const float compress = 1.0f / (1.0f + p.strength);
    const float detail = 1.0f + p.detail / 100.0f;
    const float exposure = std::pow(2.0f, p.exposure);

    for (size_t i = 0; i < count; ++i) {
        auto& q = px[i];
        if (q[3] <= 0.0f) continue;
        const std::array<float, 3> c = {q[0], q[1], q[2]};
        const float l0 = (std::max)(luma601(c), 0.0f) + 1e-4f;
        const float newLog = mean + (base[i] - mean) * compress + (logl[i] - base[i]) * detail;
        // Gamma contract (#710): lower = more contrast (divisor of the exponent).
        float l1 = std::pow((std::max)(std::exp(newLog) * exposure, 0.0f), 1.0f / p.gamma);
        const float oneMinus = 1.0f - l1;
        l1 += (p.shadow / 100.0f) * oneMinus * oneMinus * oneMinus * 0.5f - (p.highlight / 100.0f) * l1 * l1 * l1 * 0.5f;
        if (!std::isfinite(l1)) {
            const double logVal = (double(newLog) + double(p.exposure) * kLn2) / double(p.gamma);
            const double value = (std::min)(std::exp(logVal), 1e100);
            const double sh = double(p.shadow) / 200.0;
            const double hi = double(p.highlight) / 200.0;
            const double mapped = ((-(sh + hi) * value + 3.0 * sh) * value + (1.0 - 3.0 * sh)) * value + sh;
            l1 = float(clampD(mapped, 0.0, 1.0));
            if (!std::isfinite(l1)) return HdrError::NonFiniteSample;
        }
        l1 = curveEval(curve, clampF(l1, 0.0f, 1.0f));
        std::array<float, 3> out = {c[0] * (l1 / l0), c[1] * (l1 / l0), c[2] * (l1 / l0)};
        const float ll = luma601(out);
        const float mx = (std::max)({out[0], out[1], out[2]});
        const float mn = (std::min)({out[0], out[1], out[2]});
        const float sat = mx > 0.0f ? (mx - mn) / mx : 0.0f;
        const float s = (std::max)(1.0f + p.saturation / 100.0f + (p.vibrance / 100.0f) * (1.0f - sat), 0.0f);
        for (int ch = 0; ch < 3; ++ch) out[ch] = clampF(ll + (out[ch] - ll) * s, 0.0f, 1.0f);
        if (!std::isfinite(out[0]) || !std::isfinite(out[1]) || !std::isfinite(out[2])) {
            const std::array<double, 3> src = {double(c[0]), double(c[1]), double(c[2])};
            const double scale = double(l1) / ((std::max)(wideLuma601(src), 0.0) + 1e-4);
            const std::array<double, 3> wide = {src[0] * scale, src[1] * scale, src[2] * scale};
            const double lum = wideLuma601(wide);
            const double wmx = (std::max)({wide[0], wide[1], wide[2]});
            const double wmn = (std::min)({wide[0], wide[1], wide[2]});
            const double wsat = wmx > 0.0 ? (wmx - wmn) / wmx : 0.0;
            const double ws = (std::max)(1.0 + double(p.saturation) / 100.0 + (double(p.vibrance) / 100.0) * (1.0 - wsat), 0.0);
            for (int ch = 0; ch < 3; ++ch) {
                out[ch] = float(clampD(lum + (wide[ch] - lum) * ws, 0.0, 1.0));
                if (!std::isfinite(out[ch])) return HdrError::NonFiniteSample;
            }
        }
        q[0] = out[0]; q[1] = out[1]; q[2] = out[2];
    }
    return HdrError::Ok;
}

// ---------- HDR merge pipeline (after PhotoCraft crates/algo/src/hdr.rs) ----------

// after PhotoCraft (crates/algo/src/hdr.rs estimate_exposures)
std::vector<double> estimateExposures(const std::vector<const std::array<float, 4>*>& imgs, size_t count) {
    const size_t n = imgs.size();
    std::vector<double> mean(n, 0.0);
    for (size_t i = 0; i < n; ++i) {
        double s = 0.0;
        for (size_t k = 0; k < count; ++k) s += double(luma709(imgs[i][k]));
        mean[i] = s / double((std::max)(count, size_t(1)));
    }
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), size_t(0));
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return totalLessD(mean[a], mean[b]); });
    std::vector<double> ex(n, 1.0);
    for (size_t k = 1; k < n; ++k) {
        const size_t a = order[k - 1], b = order[k];
        std::vector<double> ratios;
        for (size_t i = 0; i < count; i += 7) {
            const float la = luma709(imgs[a][i]);
            const float lb = luma709(imgs[b][i]);
            if (la >= 0.08f && la < 0.92f && lb >= 0.08f && lb < 0.92f) {
                ratios.push_back(double(srgbToLinear(lb)) / double((std::max)(srgbToLinear(la), 1e-6f)));
            }
        }
        std::sort(ratios.begin(), ratios.end(), totalLessD);
        const double r = ratios.empty() ? 2.0 : (std::max)(ratios[ratios.size() / 2], 1.0);
        ex[b] = ex[a] * r;
    }
    return ex;
}

// after PhotoCraft (crates/algo/src/hdr.rs mtb_offset)
std::pair<int, int> mtbOffset(size_t w, size_t h, const float* reference, const float* img, size_t levels) {
    if (levels == 0 || w < 16 || h < 16) return {0, 0};
    const auto [sw, sh, sr] = shrinkHalf(w, h, reference);
    const auto [sw2, sh2, si] = shrinkHalf(w, h, img);
    (void)sw2; (void)sh2;
    const auto [px, py] = mtbOffset(sw, sh, sr.data(), si.data(), levels - 1);
    const int curX = px * 2, curY = py * 2;
    const auto [tr, er] = mtbBitmaps(reference, w * h);
    const auto [ti, ei] = mtbBitmaps(img, w * h);
    uint64_t bestErr = (std::numeric_limits<uint64_t>::max)();
    int bestX = 0, bestY = 0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ox = curX + dx, oy = curY + dy;
            uint64_t err = 0;
            for (int y = 0; y < int(h); ++y) {
                const int sy = y - oy;
                if (sy < 0 || sy >= int(h)) continue;
                for (int x = 0; x < int(w); ++x) {
                    const int sx = x - ox;
                    if (sx < 0 || sx >= int(w)) continue;
                    const size_t a = size_t(y) * w + size_t(x);
                    const size_t b = size_t(sy) * w + size_t(sx);
                    if ((tr[a] != ti[b]) && er[a] && ei[b]) ++err;
                }
            }
            if (err < bestErr) {
                bestErr = err;
                bestX = ox;
                bestY = oy;
            }
        }
    }
    return {bestX, bestY};
}

// after PhotoCraft (crates/algo/src/hdr.rs sample_pixels)
std::vector<size_t> sampleHdrPixels(size_t w, size_t h, const std::array<float, 4>* middle, size_t count) {
    std::vector<std::vector<size_t>> byBin(32);
    const size_t denom = (std::max)(count * 40, size_t(1));
    const size_t step = (std::max)(size_t(std::sqrt(double(w * h / denom))), size_t(1));
    if (w > 4 && h > 4) {
        for (size_t y = 2; y + 2 < h; y += step) {
            for (size_t x = 2; x + 2 < w; x += step) {
                const size_t i = y * w + x;
                const float l = luma709(middle[i]);
                const bool flat = std::fabs(luma709(middle[i - 2]) - l) < 0.04f &&
                                  std::fabs(luma709(middle[i + 2]) - l) < 0.04f &&
                                  std::fabs(luma709(middle[i - 2 * w]) - l) < 0.04f &&
                                  std::fabs(luma709(middle[i + 2 * w]) - l) < 0.04f;
                if (flat) {
                    const size_t bin = (std::min)(size_t(clampF(l, 0.0f, 1.0f) * 31.99f), size_t(31));
                    byBin[bin].push_back(i);
                }
            }
        }
    }
    std::vector<size_t> out;
    size_t k = 0;
    while (out.size() < count) {
        bool any = false;
        for (const auto& b : byBin) {
            if (k < b.size()) {
                any = true;
                out.push_back(b[(k * 7) % b.size()]);
                if (out.size() >= count) break;
            }
        }
        if (!any) break;
        ++k;
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// after PhotoCraft (crates/algo/src/hdr.rs response_curve)
std::vector<double> responseCurve(const std::vector<std::vector<uint8_t>>& z, const std::vector<double>& logDt, double lambda) {
    const size_t p = z.size();
    const size_t n = z.empty() ? 0 : z[0].size();
    Normal ne(256 + n);
    for (size_t j = 0; j < p; ++j) {
        for (size_t i = 0; i < n; ++i) {
            const size_t zz = size_t(z[j][i]);
            const double w = hat(double(zz)) + 1.0;
            ne.add({{zz, 1.0}, {256 + i, -1.0}}, logDt[j], w);
        }
    }
    ne.add({{128, 1.0}}, 0.0, 100.0);
    const double sqLam = std::sqrt(lambda);
    for (size_t k = 1; k < 255; ++k) {
        const double w = sqLam * (hat(double(k)) + 1.0);
        ne.add({{k - 1, 1.0}, {k, -2.0}, {k + 1, 1.0}}, 0.0, w);
    }
    auto sol = ne.solve();
    if (!sol) {
        std::vector<double> fallback(256);
        const double ref = std::log(double(srgbToLinear(128.0f / 255.0f)));
        for (size_t k = 0; k < 256; ++k) {
            fallback[k] = std::log(double((std::max)(srgbToLinear(float(k) / 255.0f), 1e-5f))) - ref;
        }
        return fallback;
    }
    std::vector<double> g(sol->begin(), sol->begin() + 256);
    for (size_t k = 128; k-- > 0;) g[k] = (std::min)(g[k], g[k + 1] - 1e-4);
    for (size_t k = 129; k < 256; ++k) g[k] = (std::max)(g[k], g[k - 1] + 1e-4);
    return g;
}

// after PhotoCraft (crates/algo/src/hdr.rs merge)
HdrMerged hdrMerge(size_t w, size_t h, const std::vector<const std::array<float, 4>*>& imgs, const HdrMergeOpts& opts) {
    const size_t p = imgs.size();
    const size_t n = w * h;
    std::vector<double> logDt(p);
    for (size_t j = 0; j < p; ++j) logDt[j] = std::log((std::max)(opts.exposures[j], 1e-12));

    size_t base = 0;
    if (opts.ghostBase && *opts.ghostBase < p) {
        base = *opts.ghostBase;
    } else {
        size_t bestWell = 0;
        for (size_t j = 0; j < p; ++j) {
            size_t cnt = 0;
            for (size_t i = 0; i < n; i += 3) {
                const float l = luma709(imgs[j][i]);
                if (l >= 0.1f && l < 0.9f) ++cnt;
            }
            if (j == 0 || cnt > bestWell) { bestWell = cnt; base = j; }
        }
    }

    std::array<std::vector<double>, 3> response;
    if (opts.response) {
        response = *opts.response;
    } else {
        std::vector<size_t> order(p);
        std::iota(order.begin(), order.end(), size_t(0));
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return totalLessD(opts.exposures[a], opts.exposures[b]); });
        const size_t mid = order[p / 2];
        const auto samples = sampleHdrPixels(w, h, imgs[mid], 160);
        for (size_t c = 0; c < 3; ++c) {
            std::vector<std::vector<uint8_t>> z(p, std::vector<uint8_t>(samples.size()));
            for (size_t j = 0; j < p; ++j) {
                for (size_t si = 0; si < samples.size(); ++si) {
                    z[j][si] = uint8_t(std::lround(clampF(imgs[j][samples[si]][c], 0.0f, 1.0f) * 255.0f));
                }
            }
            response[c] = responseCurve(z, logDt, 40.0);
        }
    }

    std::vector<std::array<float, 4>> px(n, {0.0f, 0.0f, 0.0f, 0.0f});
    for (size_t i = 0; i < n; ++i) {
        float alpha = 0.0f;
        for (size_t c = 0; c < 3; ++c) {
            double num = 0.0, den = 0.0;
            for (size_t j = 0; j < p; ++j) {
                const float v = imgs[j][i][c];
                const double wt = hat(double(clampF(v, 0.0f, 1.0f)) * 255.0);
                num += wt * (gAt(response[c], v) - logDt[j]);
                den += wt;
            }
            double le = 0.0;
            if (den > 1e-6) {
                le = num / den;
            } else {
                float meanC = 0.0f;
                for (size_t j = 0; j < p; ++j) meanC += imgs[j][i][c];
                const bool bright = (meanC / float(p)) > 0.5f;
                size_t pick = 0;
                for (size_t j = 1; j < p; ++j) {
                    if (bright ? (logDt[j] < logDt[pick]) : (logDt[j] > logDt[pick])) pick = j;
                }
                le = gAt(response[c], imgs[pick][i][c]) - logDt[pick];
            }
            px[i][c] = float(std::exp(le));
        }
        for (size_t j = 0; j < p; ++j) alpha = (std::max)(alpha, imgs[j][i][3]);
        px[i][3] = alpha;
    }

    double ghostFraction = 0.0;
    if (opts.removeGhosts && p > 1) {
        std::vector<float> ghost(n, 0.0f);
        for (size_t i = 0; i < n; ++i) {
            double s = 0.0, s2 = 0.0, sw = 0.0;
            for (size_t j = 0; j < p; ++j) {
                const auto& q = imgs[j][i];
                const double wt = hat(double(luma709(q)) * 255.0);
                if (wt < 20.0) continue;
                const double lr = 0.33 * (gAt(response[0], q[0]) - logDt[j]) +
                                  0.33 * (gAt(response[1], q[1]) - logDt[j]) +
                                  0.33 * (gAt(response[2], q[2]) - logDt[j]);
                s += wt * lr;
                s2 += wt * lr * lr;
                sw += wt;
            }
            if (sw > 0.0) {
                const double m = s / sw;
                const float sd = float(std::sqrt((std::max)(s2 / sw - m * m, 0.0)));
                ghost[i] = sd > 0.35f ? 1.0f : 0.0f;
            }
        }
        const float r = (std::max)(float((std::max)(w, h)) / 200.0f, 2.0f);
        gaussBlur1(ghost, w, h, r);
        size_t ghostCnt = 0;
        for (float& g : ghost) {
            g = (std::min)(g * 3.0f, 1.0f);
            if (g > 0.5f) ++ghostCnt;
        }
        ghostFraction = double(ghostCnt) / double((std::max)(n, size_t(1)));
        const double ld = logDt[base];
        for (size_t i = 0; i < n; ++i) {
            if (ghost[i] <= 0.0f) continue;
            const auto& q = imgs[base][i];
            for (size_t c = 0; c < 3; ++c) {
                const float e = float(std::exp(gAt(response[c], q[c]) - ld));
                px[i][c] = px[i][c] * (1.0f - ghost[i]) + e * ghost[i];
            }
        }
    }

    // Scale per channel so the base exposure's well-exposed pixels keep their linear values.
    for (size_t c = 0; c < 3; ++c) {
        std::vector<double> r;
        for (size_t i = 0; i < n; i += 37) {
            const float v = imgs[base][i][c];
            if (v >= 0.15f && v < 0.85f && px[i][c] > 0.0f) {
                r.push_back(double(srgbToLinear(v)) / (double(px[i][c]) * opts.exposures[base]));
            }
        }
        std::sort(r.begin(), r.end(), totalLessD);
        const double k = (r.empty() ? 1.0 : r[r.size() / 2]) * opts.exposures[base];
        for (auto& q : px) q[c] = float(double(q[c]) * k);
    }

    std::vector<float> l;
    for (size_t i = 0; i < n; i += 13) {
        if (px[i][3] > 0.0f) l.push_back((std::max)(luma709(px[i]), 1e-9f));
    }
    std::sort(l.begin(), l.end(), totalLessF);
    double stops = 0.0;
    if (!l.empty()) {
        const size_t hiIdx = size_t(double(l.size()) * 0.999) % l.size();
        const size_t loIdx = l.size() / 100;
        stops = std::log2(double(l[hiIdx]) / double(l[loIdx]));
    }
    return HdrMerged{std::move(px), std::move(response), base, ghostFraction, stops};
}

// after PhotoCraft (crates/algo/src/hdr.rs tone_map)
void hdrToneMap(std::vector<std::array<float, 4>>& px, size_t w, size_t h, const ToneMethod& method) {
    size_t vis = 0;
    double logSum = 0.0;
    for (const auto& q : px) {
        if (q[3] > 0.0f) {
            logSum += std::log(double((std::max)(luma709(q), 1e-6f)));
            ++vis;
        }
    }
    const float logMean = float(std::exp(logSum / double((std::max)(vis, size_t(1)))));

    if (method.kind == ToneMethodKind::LocalAdaptation) {
        const float k = 0.18f / (std::max)(logMean, 1e-6f);
        for (auto& q : px) { q[0] *= k; q[1] *= k; q[2] *= k; }
        hdrToningChecked(px, w, h, method.local);
        for (auto& q : px) {
            for (int c = 0; c < 3; ++c) q[c] = linearToSrgb(clampF(q[c], 0.0f, 1.0f));
        }
    } else if (method.kind == ToneMethodKind::ExposureGamma) {
        const float k = std::pow(2.0f, method.exposure);
        const float g = clampF(method.gamma, 0.1f, 10.0f);
        for (auto& q : px) {
            for (int c = 0; c < 3; ++c) q[c] = std::pow(linearToSrgb(clampF(q[c] * k, 0.0f, 1.0f)), 1.0f / g);
        }
    } else if (method.kind == ToneMethodKind::HighlightCompression) {
        const float k = 0.18f / (std::max)(logMean, 1e-6f);
        for (auto& q : px) {
            const float l = luma709(q) * k;
            const float ld = l / (1.0f + l);
            const float r = l > 1e-9f ? (ld / l * k) : 0.0f;
            for (int c = 0; c < 3; ++c) q[c] = linearToSrgb(clampF(q[c] * r, 0.0f, 1.0f));
        }
    } else {
        constexpr size_t BINS = 1024;
        std::vector<float> lv(px.size());
        float lo = (std::numeric_limits<float>::max)(), hi = (std::numeric_limits<float>::lowest)();
        for (size_t i = 0; i < px.size(); ++i) {
            lv[i] = std::log((std::max)(luma709(px[i]), 1e-7f));
            if (px[i][3] > 0.0f) {
                lo = (std::min)(lo, lv[i]);
                hi = (std::max)(hi, lv[i]);
            }
        }
        const float span = (std::max)(hi - lo, 1e-6f);
        std::vector<double> hist(BINS, 0.0);
        double total = 0.0;
        for (size_t i = 0; i < px.size(); ++i) {
            if (px[i][3] > 0.0f) {
                const size_t bin = (std::min)(size_t(((lv[i] - lo) / span) * float(BINS - 1)), BINS - 1);
                hist[bin] += 1.0;
                total += 1.0;
            }
        }
        total = (std::max)(total, 1.0);
        std::vector<float> cdf(BINS, 0.0f);
        double acc = 0.0;
        for (size_t b = 0; b < BINS; ++b) {
            acc += hist[b];
            cdf[b] = float(acc / total);
        }
        for (size_t i = 0; i < px.size(); ++i) {
            const size_t bin = (std::min)(size_t(clampF((lv[i] - lo) / span, 0.0f, 1.0f) * float(BINS - 1)), BINS - 1);
            const float tl = srgbToLinear(cdf[bin]);
            const float l = (std::max)(luma709(px[i]), 1e-7f);
            for (int c = 0; c < 3; ++c) px[i][c] = linearToSrgb(clampF(px[i][c] / l * tl, 0.0f, 1.0f));
        }
    }
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs merge_to_hdr)
bool mergeToHdrPro(
    const std::vector<PhotoSource>& sources,
    const MergeToHdrOpts& opts,
    Doc& outDoc,
    MergeToHdrResult& outRes,
    std::string& err) {
    if (sources.size() < 2) {
        err = "Merge to HDR Pro needs two or more exposures";
        return false;
    }
    const int w = sources[0].img.w, h = sources[0].img.h;
    if (w <= 0 || h <= 0) { err = "source images are empty"; return false; }
    for (const auto& s : sources) {
        if (s.img.w != w || s.img.h != h) {
            err = "the exposures must have the same pixel dimensions";
            return false;
        }
    }
    const size_t count = size_t(w) * size_t(h);
    std::vector<std::vector<std::array<float, 4>>> imgs(sources.size(), std::vector<std::array<float, 4>>(count));
    for (size_t k = 0; k < sources.size(); ++k) {
        for (size_t i = 0; i < count; ++i) {
            imgs[k][i] = {
                sources[k].img.px[i * 4 + 0] / 255.0f,
                sources[k].img.px[i * 4 + 1] / 255.0f,
                sources[k].img.px[i * 4 + 2] / 255.0f,
                sources[k].img.px[i * 4 + 3] / 255.0f,
            };
        }
    }

    std::vector<double> exposures;
    std::string sourceTag;
    if (!opts.exposuresEv.empty()) {
        if (opts.exposuresEv.size() != sources.size()) {
            err = "`exposures` needs one EV value per image";
            return false;
        }
        exposures.resize(sources.size());
        for (size_t k = 0; k < sources.size(); ++k) exposures[k] = std::pow(2.0, opts.exposuresEv[k]);
        sourceTag = "params";
    } else {
        bool allExif = true;
        for (const auto& s : sources) if (!s.exposureFactor) { allExif = false; break; }
        if (allExif) {
            exposures.resize(sources.size());
            for (size_t k = 0; k < sources.size(); ++k) exposures[k] = *sources[k].exposureFactor;
            sourceTag = "exif";
        } else {
            std::vector<const std::array<float, 4>*> refs;
            for (const auto& im : imgs) refs.push_back(im.data());
            exposures = estimateExposures(refs, count);
            sourceTag = "estimated";
        }
    }
    for (double e : exposures) {
        if (!std::isfinite(e) || e <= 0.0) { err = "exposures must be positive"; return false; }
    }

    std::vector<size_t> order(sources.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return totalLessD(exposures[a], exposures[b]); });
    const size_t mid = order[order.size() / 2];

    std::vector<std::pair<int, int>> offsets(sources.size(), {0, 0});
    if (opts.align) {
        const size_t k = (std::max)((size_t((std::max)(w, h)) + 1535) / 1536, size_t(1));
        const size_t sw = (size_t(w) + k - 1) / k;
        const size_t sh = (size_t(h) + k - 1) / k;
        auto grey = [&](const std::vector<std::array<float, 4>>& im) {
            std::vector<float> g(sw * sh, 0.0f), c(sw * sh, 0.0f);
            for (size_t i = 0; i < count; ++i) {
                const size_t j = ((i / size_t(w)) / k) * sw + ((i % size_t(w)) / k);
                g[j] += (54.0f * im[i][0] + 183.0f * im[i][1] + 19.0f * im[i][2]) / 256.0f;
                c[j] += 1.0f;
            }
            for (size_t j = 0; j < sw * sh; ++j) g[j] /= (std::max)(c[j], 1.0f);
            return g;
        };
        const auto gref = grey(imgs[mid]);
        for (size_t i = 0; i < sources.size(); ++i) {
            if (i == mid) continue;
            const auto gi = grey(imgs[i]);
            const auto [dx, dy] = mtbOffset(sw, sh, gref.data(), gi.data(), 5);
            offsets[i] = {dx * int(k), dy * int(k)};
            if (offsets[i].first != 0 || offsets[i].second != 0) {
                imgs[i] = shiftRgba(imgs[i], size_t(w), size_t(h), offsets[i].first, offsets[i].second);
            }
        }
    }

    if (opts.ghostBase >= 0 && size_t(opts.ghostBase) >= sources.size()) {
        err = "`ghostBase` is out of range";
        return false;
    }
    std::vector<const std::array<float, 4>*> refs;
    for (const auto& im : imgs) refs.push_back(im.data());
    HdrMergeOpts mopts;
    mopts.exposures = exposures;
    mopts.removeGhosts = opts.removeGhosts;
    if (opts.ghostBase >= 0) mopts.ghostBase = size_t(opts.ghostBase);
    auto merged = hdrMerge(size_t(w), size_t(h), refs, mopts);

    std::vector<std::array<float, 4>> display = merged.px;
    if (!opts.outputLinear32) {
        ToneMethod tm = opts.tone;
        if (tm.kind == ToneMethodKind::LocalAdaptation) {
            tm.local.radius = clampF(tm.local.radius, 1.0f, 500.0f);
            tm.local.strength = clampF(tm.local.strength, 0.1f, 4.0f);
            tm.local.gamma = clampF(tm.local.gamma, 0.1f, 2.0f);
            tm.local.exposure = clampF(tm.local.exposure, -5.0f, 5.0f);
            tm.local.detail = clampF(tm.local.detail, -100.0f, 300.0f);
            tm.local.shadow = clampF(tm.local.shadow, -100.0f, 100.0f);
            tm.local.highlight = clampF(tm.local.highlight, -100.0f, 100.0f);
            tm.local.vibrance = clampF(tm.local.vibrance, -100.0f, 100.0f);
            tm.local.saturation = clampF(tm.local.saturation, -100.0f, 100.0f);
        }
        hdrToneMap(display, size_t(w), size_t(h), tm);
    } else {
        for (auto& q : display) {
            for (int c = 0; c < 3; ++c) q[c] = linearToSrgb(clampF(q[c], 0.0f, 1.0f));
        }
    }

    Doc doc = newDoc(w, h, false);
    doc.layers[0].name = "Background";
    for (size_t i = 0; i < count; ++i) {
        doc.layers[0].img.px[i * 4 + 0] = to8(display[i][0]);
        doc.layers[0].img.px[i * 4 + 1] = to8(display[i][1]);
        doc.layers[0].img.px[i * 4 + 2] = to8(display[i][2]);
        doc.layers[0].img.px[i * 4 + 3] = 255;
    }

    const double ev0 = exposures[order[0]];
    outRes = MergeToHdrResult{};
    outRes.exposureSource = sourceTag;
    outRes.ev.resize(exposures.size());
    for (size_t i = 0; i < exposures.size(); ++i) outRes.ev[i] = std::log2(exposures[i] / ev0);
    outRes.offsets = std::move(offsets);
    outRes.ghostBase = merged.ghostBase;
    outRes.ghostFraction = merged.ghostFraction;
    outRes.stops = merged.stops;
    outRes.linearRadiance = std::move(merged.px);
    outDoc = std::move(doc);
    return true;
}

} // namespace Merge
