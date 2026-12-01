// Chimera - Auto-Blend Layers, panorama photometric/seam/multi-band blending, Laplacian focus
// stack fusion and Depth from Focus.
// Ported from PhotoCraft (crates/algo/src/panorama/blend.rs, pyramid.rs, dff.rs;
// crates/engine/src/cmd/photo_cmds.rs, align_cmds.rs).
#include "merge.h"
#include "inpaint.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace Merge {

namespace {

inline size_t divCeil(size_t a, size_t b) { return b == 0 ? 0 : (a + b - 1) / b; }

inline int64_t clampI64(int64_t v, int64_t lo, int64_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline double clampD(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float clampF(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline bool totalLessF(float a, float b) {
    if (std::isnan(a)) return false;
    if (std::isnan(b)) return true;
    return a < b;
}

inline uint64_t satMul(uint64_t a, uint64_t b) {
    if (a == 0 || b == 0) return 0;
    if (a > (std::numeric_limits<uint64_t>::max)() / b) return (std::numeric_limits<uint64_t>::max)();
    return a * b;
}

inline uint64_t satAdd(uint64_t a, uint64_t b) {
    if (a > (std::numeric_limits<uint64_t>::max)() - b) return (std::numeric_limits<uint64_t>::max)();
    return a + b;
}

std::string nextDocLayerName(const Doc& d, const std::string& base) {
    auto exists = [&](const std::string& name) {
        for (const auto& l : d.layers) if (l.name == name) return true;
        return false;
    };
    if (!exists(base)) return base;
    for (int k = 2;; ++k) {
        std::string cand = base + " " + std::to_string(k);
        if (!exists(cand)) return cand;
    }
}

// Euclidean remainder for signed integers (matches Rust i64::rem_euclid(2)).
inline int64_t remEuclid2(int64_t t) { return t & 1; }

} // namespace

// ---------- panorama photometric, seams and multi-band blend (after PhotoCraft panorama/blend.rs) ----------

// after PhotoCraft (crates/algo/src/panorama/blend.rs Photometric::factor)
float Photometric::factor(size_t i, size_t c, double r2) const {
    const double v = std::exp(vignette[0] * r2 + vignette[1] * r2 * r2);
    return float(1.0 / (double(gains[i][c]) * v));
}

// after PhotoCraft (crates/algo/src/panorama/blend.rs photometric)
Photometric photometric(
    const std::vector<RoiImage>& imgs,
    const std::vector<Placement>* placements,
    const std::vector<std::pair<size_t, size_t>>* sizes,
    bool gain, bool vignette) {
    const bool hasGeo = (placements != nullptr && sizes != nullptr && placements->size() == imgs.size() && sizes->size() == imgs.size());
    vignette = vignette && hasGeo;
    const size_t n = imgs.size();
    const size_t ch = imgs.empty() ? 1 : imgs[0].ch;
    Photometric identity;
    identity.gains.assign(n, std::vector<float>(ch, 1.0f));
    identity.vignette = {0.0, 0.0};
    if (n == 0 || (!gain && !vignette)) return identity;

    int x0 = (std::numeric_limits<int>::max)(), y0 = (std::numeric_limits<int>::max)();
    int x1 = (std::numeric_limits<int>::min)(), y1 = (std::numeric_limits<int>::min)();
    for (const auto& im : imgs) {
        x0 = (std::min)(x0, im.x0);
        y0 = (std::min)(y0, im.y0);
        x1 = (std::max)(x1, im.x0 + int(im.w));
        y1 = (std::max)(y1, im.y0 + int(im.h));
    }
    if (x0 >= x1 || y0 >= y1) return identity;
    const int64_t span = (std::max)(int64_t(x1 - x0) * int64_t(y1 - y0) / 40000, int64_t(1));
    const int step = (std::max)(int(std::ceil(std::sqrt(double(span)))), 1);

    auto roiAt = [](const RoiImage& im, int x, int y) -> std::optional<size_t> {
        const int lx = x - im.x0, ly = y - im.y0;
        if (lx < 0 || ly < 0 || size_t(lx) >= im.w || size_t(ly) >= im.h) return std::nullopt;
        return size_t(ly) * im.w + size_t(lx);
    };
    auto r2Of = [&](size_t i, int u, int v) -> std::optional<double> {
        if (!hasGeo) return 0.0;
        auto s = (*placements)[i].inverse(double(u) + 0.5, double(v) + 0.5);
        if (!s) return std::nullopt;
        const double w = double((*sizes)[i].first), h = double((*sizes)[i].second);
        const double dx = s->first - w * 0.5, dy = s->second - h * 0.5;
        return (dx * dx + dy * dy) / (w * w * 0.25 + h * h * 0.25);
    };

    struct Sample {
        size_t a, b;
        std::vector<float> ca, cb;
        double ra, rb;
    };
    std::vector<Sample> samples;
    std::vector<std::pair<size_t, size_t>> cover;
    for (int y = y0; y < y1; y += step) {
        for (int x = x0; x < x1; x += step) {
            cover.clear();
            for (size_t i = 0; i < n; ++i) {
                if (auto k = roiAt(imgs[i], x, y)) {
                    if (imgs[i].alpha[*k] > 0.999f) cover.push_back({i, *k});
                }
            }
            for (size_t p = 0; p < cover.size(); ++p) {
                for (size_t q = p + 1; q < cover.size(); ++q) {
                    const size_t a = cover[p].first, ka = cover[p].second;
                    const size_t b = cover[q].first, kb = cover[q].second;
                    bool inRange = true;
                    for (size_t c = 0; c < ch; ++c) {
                        const float va = imgs[a].px[ka * ch + c];
                        const float vb = imgs[b].px[kb * ch + c];
                        if (va < 0.02f || va > 0.98f || vb < 0.02f || vb > 0.98f || std::fabs(std::log(va / vb)) > 1.0f) {
                            inRange = false;
                            break;
                        }
                    }
                    if (!inRange) continue;
                    const auto ra = r2Of(a, x, y);
                    const auto rb = r2Of(b, x, y);
                    if (!ra || !rb) continue;
                    Sample s;
                    s.a = a; s.b = b; s.ra = *ra; s.rb = *rb;
                    s.ca.assign(imgs[a].px.begin() + ka * ch, imgs[a].px.begin() + (ka + 1) * ch);
                    s.cb.assign(imgs[b].px.begin() + kb * ch, imgs[b].px.begin() + (kb + 1) * ch);
                    samples.push_back(std::move(s));
                }
            }
        }
    }
    if (samples.size() < 20) return identity;

    const double sigmaN = 0.05;
    const double sigmaG = gain ? 0.15 : 1e-4;
    Photometric out = identity;
    const size_t nv = vignette ? 2 : 0;
    Normal ne(n + nv);
    for (const auto& s : samples) {
        double la = 0.0, lb = 0.0;
        for (size_t c = 0; c < ch; ++c) {
            la += std::log(double(s.ca[c]));
            lb += std::log(double(s.cb[c]));
        }
        la /= double(ch);
        lb /= double(ch);
        std::vector<std::pair<size_t, double>> row = {{s.a, 1.0}, {s.b, -1.0}};
        if (vignette) {
            row.push_back({n, s.ra - s.rb});
            row.push_back({n + 1, s.ra * s.ra - s.rb * s.rb});
        }
        ne.add(row, la - lb, 1.0 / sigmaN);
    }
    for (size_t i = 0; i < n; ++i) ne.add({{i, 1.0}}, 0.0, 1.0 / sigmaG);
    if (vignette) {
        ne.add({{n, 1.0}}, 0.0, 0.5);
        ne.add({{n + 1, 1.0}}, 0.0, 0.5);
    }
    auto sol = ne.solve();
    if (!sol) return out;
    if (vignette) {
        out.vignette = {clampD((*sol)[n], -2.0, 0.5), clampD((*sol)[n + 1], -2.0, 2.0)};
    }
    if (gain) {
        for (size_t c = 0; c < ch; ++c) {
            Normal nec(n);
            for (const auto& s : samples) {
                const double va = out.vignette[0] * s.ra + out.vignette[1] * s.ra * s.ra;
                const double vb = out.vignette[0] * s.rb + out.vignette[1] * s.rb * s.rb;
                nec.add({{s.a, 1.0}, {s.b, -1.0}}, (std::log(double(s.ca[c])) - va) - (std::log(double(s.cb[c])) - vb), 1.0 / sigmaN);
            }
            for (size_t i = 0; i < n; ++i) nec.add({{i, 1.0}}, 0.0, 1.0 / sigmaG);
            if (auto g = nec.solve()) {
                for (size_t i = 0; i < n; ++i) out.gains[i][c] = float(clampD(std::exp((*g)[i]), 0.2, 5.0));
            }
        }
    }
    return out;
}

// after PhotoCraft (crates/algo/src/panorama/blend.rs seam_labels)
std::vector<int32_t> seamLabels(
    size_t w, size_t h,
    const std::vector<std::vector<float>>& luma,
    const std::vector<std::vector<uint8_t>>& cover,
    const std::vector<size_t>& order) {
    constexpr size_t kNone = (std::numeric_limits<size_t>::max)();
    std::vector<int32_t> label(w * h, -1);
    for (size_t img : order) {
        const auto& cov = cover[img];
        std::vector<uint8_t> overlap(w * h, 0);
        double sx = 0.0, sy = 0.0, nx = 0.0, ny = 0.0;
        size_t no = 0, nn = 0;
        for (size_t i = 0; i < w * h; ++i) {
            if (!cov[i]) continue;
            nx += double(i % w);
            ny += double(i / w);
            ++nn;
            if (label[i] >= 0) {
                overlap[i] = 1;
                sx += double(i % w);
                sy += double(i / w);
                ++no;
            } else {
                label[i] = int32_t(img);
            }
        }
        if (no == 0) continue;
        const double cx = nx / double(nn), cy = ny / double(nn);
        const bool contained = (nn == no);
        double ox = 0.0, oy = 0.0;
        if (contained) {
            double px = 0.0, py = 0.0;
            size_t pn = 0;
            for (size_t i = 0; i < w * h; ++i) {
                if (label[i] >= 0) {
                    px += double(i % w);
                    py += double(i / w);
                    ++pn;
                }
            }
            px /= double((std::max)(pn, size_t(1)));
            py /= double((std::max)(pn, size_t(1)));
            if (std::fabs(cx - px) < 0.5 && std::fabs(cy - py) < 0.5) continue;
            ox = px; oy = py;
        } else {
            ox = sx / double(no);
            oy = sy / double(no);
        }
        const bool vertical = std::fabs(cx - ox) >= std::fabs(cy - oy);
        const bool positive = vertical ? (cx > ox) : (cy > oy);
        const bool preferHigh = contained && !positive;
        auto costOf = [&](size_t i) -> float {
            return 0.002f + std::fabs(luma[img][i] - luma[size_t(label[i])][i]);
        };
        const size_t lines = vertical ? h : w;
        const size_t len = vertical ? w : h;
        auto idx = [&](size_t line, size_t k) -> size_t {
            return vertical ? (line * w + k) : (k * w + line);
        };
        std::vector<float> acc(w * h, std::numeric_limits<float>::infinity());
        std::vector<size_t> from(w * h, kNone);
        std::optional<size_t> prevLine;
        const int dksHigh[3] = {1, 0, -1};
        const int dksLow[3] = {-1, 0, 1};
        const int* dks = preferHigh ? dksHigh : dksLow;
        for (size_t line = 0; line < lines; ++line) {
            bool any = false;
            for (size_t k = 0; k < len; ++k) { if (overlap[idx(line, k)]) { any = true; break; } }
            if (!any) continue;
            for (size_t k = 0; k < len; ++k) {
                const size_t i = idx(line, k);
                if (!overlap[i]) continue;
                float bestCost = 0.0f;
                size_t bestFrom = kNone;
                if (prevLine && *prevLine + 1 == line) {
                    bestCost = std::numeric_limits<float>::infinity();
                    for (int di = 0; di < 3; ++di) {
                        const int64_t kk = int64_t(k) + dks[di];
                        if (kk < 0 || kk >= int64_t(len)) continue;
                        const size_t j = idx(*prevLine, size_t(kk));
                        if (acc[j] < bestCost) {
                            bestCost = acc[j];
                            bestFrom = size_t(kk);
                        }
                    }
                    if (bestFrom == kNone) bestCost = 0.0f;
                }
                acc[i] = bestCost + costOf(i);
                from[i] = bestFrom;
            }
            prevLine = line;
        }
        std::vector<size_t> seam(lines, kNone);
        for (size_t line = lines; line-- > 0;) {
            if (seam[line] != kNone) continue;
            size_t bestK = kNone;
            float bestVal = std::numeric_limits<float>::infinity();
            for (size_t k = 0; k < len; ++k) {
                const size_t i = idx(line, k);
                if (!overlap[i]) continue;
                const float v = acc[i];
                const bool better = (bestK == kNone) ||
                                    (v < bestVal) ||
                                    (v == bestVal && (preferHigh ? (k > bestK) : (k < bestK)));
                if (better) {
                    bestVal = v;
                    bestK = k;
                }
            }
            if (bestK == kNone) continue;
            size_t l = line, k = bestK;
            for (;;) {
                seam[l] = k;
                const size_t f = from[idx(l, k)];
                if (f == kNone || l == 0) break;
                --l;
                if (seam[l] != kNone) break;
                k = f;
            }
        }
        for (size_t line = 0; line < lines; ++line) {
            const size_t s = seam[line];
            if (s == kNone) continue;
            auto onSide = [&](size_t k) { return positive ? (k > s) : (k < s); };
            bool hasOnSide = false;
            if (contained) {
                for (size_t k = 0; k < len; ++k) {
                    if (overlap[idx(line, k)] && onSide(k)) { hasOnSide = true; break; }
                }
            }
            const bool takeSeam = contained && !hasOnSide;
            for (size_t k = 0; k < len; ++k) {
                const size_t i = idx(line, k);
                if (overlap[i] && (onSide(k) || (takeSeam && k == s))) {
                    label[i] = int32_t(img);
                }
            }
        }
    }
    return label;
}

// after PhotoCraft (crates/algo/src/panorama/blend.rs blend_levels)
size_t blendLevels(size_t w, size_t h) {
    size_t s = (std::min)(w, h);
    size_t n = 1;
    while (s > 16 && n < 7) {
        s /= 2;
        ++n;
    }
    return n;
}

namespace {

// after PhotoCraft (crates/algo/src/panorama/blend.rs reduce)
std::tuple<size_t, size_t, std::vector<float>> panoReduce(size_t w, size_t h, size_t ch, const std::vector<float>& src) {
    const size_t nw = divCeil(w, 2), nh = divCeil(h, 2);
    static constexpr float k[5] = {1.0f, 4.0f, 6.0f, 4.0f, 1.0f};
    std::vector<float> tmp(nw * h * ch, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        const float* line = src.data() + y * w * ch;
        float* row = tmp.data() + y * nw * ch;
        for (size_t x = 0; x < nw; ++x) {
            size_t xs[5];
            for (int t = 0; t < 5; ++t) xs[t] = size_t(clampI64(2 * int64_t(x) + t - 2, 0, int64_t(w) - 1)) * ch;
            for (size_t c = 0; c < ch; ++c) {
                float s = 0.0f;
                for (int t = 0; t < 5; ++t) s += k[t] * line[xs[t] + c];
                row[x * ch + c] = s / 16.0f;
            }
        }
    }
    std::vector<float> out(nw * nh * ch, 0.0f);
    for (size_t y = 0; y < nh; ++y) {
        float* row = out.data() + y * nw * ch;
        for (int t = 0; t < 5; ++t) {
            const size_t yy = size_t(clampI64(2 * int64_t(y) + t - 2, 0, int64_t(h) - 1));
            const float* sr = tmp.data() + yy * nw * ch;
            const float kv = k[t];
            for (size_t i = 0; i < nw * ch; ++i) row[i] += kv * sr[i];
        }
        for (size_t i = 0; i < nw * ch; ++i) row[i] /= 16.0f;
    }
    return {nw, nh, std::move(out)};
}

// after PhotoCraft (crates/algo/src/panorama/blend.rs expand)
std::vector<float> panoExpand(size_t sw, size_t sh, size_t ch, const std::vector<float>& src, size_t w, size_t h) {
    std::vector<float> out(w * h * ch, 0.0f);
    struct Col { size_t x0, x1; float tx; };
    std::vector<Col> cols(w);
    for (size_t x = 0; x < w; ++x) {
        const float fx = clampF((float(x) + 0.5f) * 0.5f - 0.5f, 0.0f, float(sw - 1));
        const size_t x0 = size_t(fx);
        cols[x] = Col{x0 * ch, (std::min)(x0 + 1, sw - 1) * ch, fx - float(x0)};
    }
    for (size_t y = 0; y < h; ++y) {
        const float fy = clampF((float(y) + 0.5f) * 0.5f - 0.5f, 0.0f, float(sh - 1));
        const size_t y0 = size_t(fy);
        const size_t y1 = (std::min)(y0 + 1, sh - 1);
        const float ty = fy - float(y0);
        const float* r0 = src.data() + y0 * sw * ch;
        const float* r1 = src.data() + y1 * sw * ch;
        float* row = out.data() + y * w * ch;
        for (size_t x = 0; x < w; ++x) {
            const auto& col = cols[x];
            for (size_t c = 0; c < ch; ++c) {
                const float top = r0[col.x0 + c] + (r0[col.x1 + c] - r0[col.x0 + c]) * col.tx;
                const float bot = r1[col.x0 + c] + (r1[col.x1 + c] - r1[col.x0 + c]) * col.tx;
                row[x * ch + c] = top + (bot - top) * ty;
            }
        }
    }
    return out;
}

// after PhotoCraft (crates/algo/src/panorama/blend.rs push_pull)
void pushPull(size_t w, size_t h, size_t ch, std::vector<float>& px, const std::vector<float>& wt) {
    if (w <= 1 && h <= 1) return;
    const size_t nw = divCeil(w, 2), nh = divCeil(h, 2);
    std::vector<float> cpx(nw * nh * ch, 0.0f);
    std::vector<float> cw(nw * nh, 0.0f);
    for (size_t cy = 0; cy < nh; ++cy) {
        const size_t y1 = (std::min)(2 * cy + 2, h);
        for (size_t y = 2 * cy; y < y1; ++y) {
            for (size_t x = 0; x < w; ++x) {
                const size_t i = y * w + x;
                const size_t j = cy * nw + x / 2;
                const float a = wt[i];
                cw[j] += a;
                for (size_t c = 0; c < ch; ++c) cpx[j * ch + c] += a * px[i * ch + c];
            }
        }
    }
    bool anyZero = false, anyPos = false;
    for (size_t j = 0; j < nw * nh; ++j) {
        if (cw[j] > 0.0f) {
            for (size_t c = 0; c < ch; ++c) cpx[j * ch + c] /= cw[j];
            cw[j] = 1.0f;
            anyPos = true;
        } else {
            anyZero = true;
        }
    }
    if (anyZero && anyPos) pushPull(nw, nh, ch, cpx, cw);
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const size_t i = y * w + x;
            const float a = wt[i];
            if (a < 1.0f) {
                const size_t j = (y / 2) * nw + (x / 2);
                for (size_t c = 0; c < ch; ++c) {
                    px[i * ch + c] = a * px[i * ch + c] + (1.0f - a) * cpx[j * ch + c];
                }
            }
        }
    }
}

} // namespace

// after PhotoCraft (crates/algo/src/panorama/blend.rs multiband / try_multiband_batched)
bool multiband(
    size_t w, size_t h,
    const std::vector<RoiImage>& imgs,
    const std::vector<std::vector<float>>& weights,
    size_t levelsIn,
    std::vector<float>& outPx,
    std::vector<float>& outCov) {
    const size_t ch = imgs.empty() ? 1 : imgs[0].ch;
    const size_t levels = (std::max)(size_t(1), (std::min)(levelsIn, size_t(16)));
    std::vector<std::pair<size_t, size_t>> sizes;
    sizes.push_back({w, h});
    for (size_t l = 1; l < levels; ++l) {
        const auto [pw, ph] = sizes.back();
        sizes.push_back({divCeil(pw, 2), divCeil(ph, 2)});
    }
    std::vector<std::vector<float>> acc(levels), wsum(levels);
    for (size_t l = 0; l < levels; ++l) {
        acc[l].assign(sizes[l].first * sizes[l].second * ch, 0.0f);
        wsum[l].assign(sizes[l].first * sizes[l].second, 0.0f);
    }

    const int align = 1 << int(levels - 1);
    const int margin = align * 4;
    for (size_t k = 0; k < imgs.size(); ++k) {
        const auto& im = imgs[k];
        if (im.w == 0 || im.h == 0) continue;
        const int gx0 = ((std::max)(im.x0 - margin, 0) / align) * align;
        const int gy0 = ((std::max)(im.y0 - margin, 0) / align) * align;
        const int gx1 = (std::min)(im.x0 + int(im.w) + margin, int(w));
        const int gy1 = (std::min)(im.y0 + int(im.h) + margin, int(h));
        const size_t gw = size_t((std::max)(gx1 - gx0, 1));
        const size_t gh = size_t((std::max)(gy1 - gy0, 1));

        std::vector<float> px(gw * gh * ch, 0.0f);
        std::vector<float> wt(gw * gh, 0.0f);
        std::vector<float> bin(gw * gh, 0.0f);
        for (size_t gy = 0; gy < gh; ++gy) {
            const int64_t y = int64_t(gy) + int64_t(gy0) - int64_t(im.y0);
            if (y < 0 || size_t(y) >= im.h) continue;
            for (size_t gx = 0; gx < gw; ++gx) {
                const int64_t x = int64_t(gx) + int64_t(gx0) - int64_t(im.x0);
                if (x < 0 || size_t(x) >= im.w) continue;
                const size_t si = size_t(y) * im.w + size_t(x);
                const size_t gi = gy * gw + gx;
                for (size_t c = 0; c < ch; ++c) px[gi * ch + c] = im.px[si * ch + c];
                wt[gi] = weights[k][si] * (std::min)(im.alpha[si], 1.0f);
                bin[gi] = im.alpha[si] > 0.5f ? 1.0f : 0.0f;
            }
        }
        pushPull(gw, gh, ch, px, bin);
        bin.clear();

        size_t cw = gw, chh = gh;
        std::vector<float> cur = std::move(px);
        std::vector<float> cwt = std::move(wt);
        for (size_t l = 0; l < levels; ++l) {
            std::vector<float> lapLvl;
            std::vector<float> gauLvl = cwt;
            size_t nw = cw, nh = chh;
            std::vector<float> down, wdown;
            if (l + 1 == levels) {
                lapLvl = std::move(cur);
            } else {
                std::tie(nw, nh, down) = panoReduce(cw, chh, ch, cur);
                const auto up = panoExpand(nw, nh, ch, down, cw, chh);
                lapLvl.resize(cur.size());
                for (size_t i = 0; i < cur.size(); ++i) lapLvl[i] = cur[i] - up[i];
                std::tie(std::ignore, std::ignore, wdown) = panoReduce(cw, chh, 1, cwt);
            }
            const size_t ox = size_t(gx0 >> l), oy = size_t(gy0 >> l);
            const size_t pw = sizes[l].first, ph = sizes[l].second;
            for (size_t ly = 0; ly < chh && oy + ly < ph; ++ly) {
                const size_t py = oy + ly;
                for (size_t lx = 0; lx < cw && ox + lx < pw; ++lx) {
                    const float g = gauLvl[ly * cw + lx];
                    if (g <= 0.0f) continue;
                    const size_t pi = py * pw + (ox + lx);
                    const size_t li = ly * cw + lx;
                    wsum[l][pi] += g;
                    for (size_t c = 0; c < ch; ++c) acc[l][pi * ch + c] += g * lapLvl[li * ch + c];
                }
            }
            if (l + 1 < levels) {
                cw = nw; chh = nh;
                cur = std::move(down);
                cwt = std::move(wdown);
            }
        }
    }

    for (size_t l = 0; l < levels; ++l) {
        const size_t pw = sizes[l].first, ph = sizes[l].second;
        for (size_t i = 0; i < pw * ph; ++i) {
            const float k = wsum[l][i];
            for (size_t c = 0; c < ch; ++c) acc[l][i * ch + c] = k > 1e-8f ? (acc[l][i * ch + c] / k) : 0.0f;
        }
    }
    wsum.clear();

    std::vector<float> cur = std::move(acc.back());
    for (size_t l = levels - 1; l-- > 0;) {
        const auto [pw, ph] = sizes[l];
        const auto [sw, sh] = sizes[l + 1];
        const auto up = panoExpand(sw, sh, ch, cur, pw, ph);
        std::vector<float> next = std::move(acc[l]);
        for (size_t i = 0; i < next.size(); ++i) next[i] += up[i];
        cur = std::move(next);
    }

    outPx = std::move(cur);
    outCov.assign(w * h, 0.0f);
    for (const auto& im : imgs) {
        for (size_t y = 0; y < im.h; ++y) {
            const int py = im.y0 + int(y);
            if (py < 0 || size_t(py) >= h) continue;
            for (size_t x = 0; x < im.w; ++x) {
                const int px = im.x0 + int(x);
                if (px < 0 || size_t(px) >= w) continue;
                const size_t pi = size_t(py) * w + size_t(px);
                outCov[pi] = (std::max)(outCov[pi], im.alpha[y * im.w + x]);
            }
        }
    }
    return true;
}

// ---------- Laplacian pyramid & focus stack fusion (after PhotoCraft crates/algo/src/pyramid.rs) ----------

static constexpr float kPyrK[5] = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f, 4.0f / 16.0f, 1.0f / 16.0f};
static constexpr float kHaloRef = 1e-4f;
static constexpr float kHaloFloor = 1e-8f;
static constexpr float kCovered = 0.5f;
static constexpr float kNoEnergy = -1.0f;

// after PhotoCraft (crates/algo/src/pyramid.rs reduce)
PyrLevel pyrReduce(const PyrLevel& l, size_t ch) {
    const size_t w = divCeil(l.w, 2), h = divCeil(l.h, 2);
    std::vector<float> tmp(w * l.h * ch, 0.0f);
    for (size_t y = 0; y < l.h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            for (int k = 0; k < 5; ++k) {
                const size_t sx = size_t(clampI64(2 * int64_t(x) + k - 2, 0, int64_t(l.w) - 1));
                const float wt = kPyrK[k];
                for (size_t c = 0; c < ch; ++c) tmp[(y * w + x) * ch + c] += wt * l.px[(y * l.w + sx) * ch + c];
            }
        }
    }
    std::vector<float> px(w * h * ch, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        for (int k = 0; k < 5; ++k) {
            const size_t sy = size_t(clampI64(2 * int64_t(y) + k - 2, 0, int64_t(l.h) - 1));
            const float wt = kPyrK[k];
            for (size_t x = 0; x < w; ++x) {
                for (size_t c = 0; c < ch; ++c) px[(y * w + x) * ch + c] += wt * tmp[(sy * w + x) * ch + c];
            }
        }
    }
    return PyrLevel{w, h, std::move(px)};
}

// after PhotoCraft (crates/algo/src/pyramid.rs expand)
std::vector<float> pyrExpand(const PyrLevel& l, size_t ch, size_t w, size_t h) {
    std::vector<float> tmp(w * l.h * ch, 0.0f);
    for (size_t y = 0; y < l.h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            for (int k = 0; k < 5; ++k) {
                const int64_t t = int64_t(x) + k - 2;
                if (remEuclid2(t) != 0) continue;
                const size_t sx = size_t(clampI64(t / 2, 0, int64_t(l.w) - 1));
                const float wt = 2.0f * kPyrK[k];
                for (size_t c = 0; c < ch; ++c) tmp[(y * w + x) * ch + c] += wt * l.px[(y * l.w + sx) * ch + c];
            }
        }
    }
    std::vector<float> out(w * h * ch, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        for (int k = 0; k < 5; ++k) {
            const int64_t t = int64_t(y) + k - 2;
            if (remEuclid2(t) != 0) continue;
            const size_t sy = size_t(clampI64(t / 2, 0, int64_t(l.h) - 1));
            const float wt = 2.0f * kPyrK[k];
            for (size_t x = 0; x < w; ++x) {
                for (size_t c = 0; c < ch; ++c) out[(y * w + x) * ch + c] += wt * tmp[(sy * w + x) * ch + c];
            }
        }
    }
    return out;
}

// after PhotoCraft (crates/algo/src/pyramid.rs gaussian)
std::vector<PyrLevel> gaussianPyramid(size_t w, size_t h, size_t ch, const float* px, size_t levels) {
    std::vector<PyrLevel> out;
    out.push_back(PyrLevel{w, h, std::vector<float>(px, px + w * h * ch)});
    const size_t cap = (std::max)(levels, size_t(1));
    while (out.size() < cap) {
        const auto& last = out.back();
        if (last.w <= 1 && last.h <= 1) break;
        out.push_back(pyrReduce(last, ch));
    }
    return out;
}

// after PhotoCraft (crates/algo/src/pyramid.rs laplacian)
std::vector<PyrLevel> laplacianPyramid(size_t w, size_t h, size_t ch, const float* px, size_t levels) {
    const auto g = gaussianPyramid(w, h, ch, px, levels);
    std::vector<PyrLevel> out;
    out.reserve(g.size());
    for (size_t i = 0; i < g.size(); ++i) {
        if (i + 1 == g.size()) {
            out.push_back(g[i]);
        } else {
            const auto up = pyrExpand(g[i + 1], ch, g[i].w, g[i].h);
            std::vector<float> diff(g[i].px.size());
            for (size_t k = 0; k < diff.size(); ++k) diff[k] = g[i].px[k] - up[k];
            out.push_back(PyrLevel{g[i].w, g[i].h, std::move(diff)});
        }
    }
    return out;
}

// after PhotoCraft (crates/algo/src/pyramid.rs collapse)
std::vector<float> collapsePyramid(const std::vector<PyrLevel>& pyr, size_t ch) {
    if (pyr.empty()) return {};
    PyrLevel cur = pyr.back();
    for (size_t i = pyr.size() - 1; i-- > 0;) {
        const auto up = pyrExpand(cur, ch, pyr[i].w, pyr[i].h);
        std::vector<float> next(pyr[i].px.size());
        for (size_t k = 0; k < next.size(); ++k) next[k] = pyr[i].px[k] + up[k];
        cur = PyrLevel{pyr[i].w, pyr[i].h, std::move(next)};
    }
    return cur.px;
}

// after PhotoCraft (crates/algo/src/pyramid.rs auto_levels)
size_t autoLevels(size_t w, size_t h) {
    size_t n = 1, s = (std::min)(w, h);
    while (s > 8 && n < 10) { s /= 2; ++n; }
    return n;
}

// after PhotoCraft (crates/algo/src/pyramid.rs stack_levels)
size_t stackLevels(size_t w, size_t h) {
    size_t n = 1, s = (std::min)(w, h);
    while (divCeil(s, 2) >= 32 && n < 10) { s = divCeil(s, 2); ++n; }
    return n;
}

// after PhotoCraft (crates/algo/src/pyramid.rs blend)
std::vector<float> pyramidBlend(
    size_t w, size_t h, size_t ch,
    const std::vector<const float*>& images,
    const std::vector<std::vector<float>>& weights,
    size_t levelsIn) {
    if (images.empty() || images.size() != weights.size()) return std::vector<float>(w * h * ch, 0.0f);
    const size_t levels = (std::max)(levelsIn, size_t(1));
    std::vector<PyrLevel> acc, wsum;
    for (size_t k = 0; k < images.size(); ++k) {
        const auto lp = laplacianPyramid(w, h, ch, images[k], levels);
        const auto gp = gaussianPyramid(w, h, 1, weights[k].data(), levels);
        if (acc.empty()) {
            for (const auto& l : lp) acc.push_back(PyrLevel{l.w, l.h, std::vector<float>(l.px.size(), 0.0f)});
            for (const auto& g : gp) wsum.push_back(PyrLevel{g.w, g.h, std::vector<float>(g.px.size(), 0.0f)});
        }
        for (size_t li = 0; li < lp.size(); ++li) {
            for (size_t i = 0; i < lp[li].w * lp[li].h; ++i) {
                const float g = gp[li].px[i];
                wsum[li].px[i] += g;
                for (size_t c = 0; c < ch; ++c) acc[li].px[i * ch + c] += g * lp[li].px[i * ch + c];
            }
        }
    }
    for (size_t li = 0; li < acc.size(); ++li) {
        for (size_t i = 0; i < acc[li].w * acc[li].h; ++i) {
            const float s = wsum[li].px[i];
            for (size_t c = 0; c < ch; ++c) acc[li].px[i * ch + c] = s > 1e-6f ? (acc[li].px[i * ch + c] / s) : 0.0f;
        }
    }
    auto out = collapsePyramid(acc, ch);
    for (float& v : out) v = clampF(v, 0.0f, 1.0f);
    return out;
}

namespace {

inline float haloWeight(float re, float p) {
    return std::exp(clampF(p * std::log(((std::max)(re, 0.0f) + kHaloFloor) / kHaloRef), -60.0f, 60.0f));
}

std::vector<float> binomialWindow(size_t r) {
    const size_t n = 2 * r + 1;
    std::vector<uint64_t> row(n, 1);
    for (size_t i = 1; i < n; ++i) {
        for (size_t j = i - 1; j >= 1; --j) row[j] += row[j - 1];
    }
    double s = 0.0;
    for (uint64_t v : row) s += double(v);
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) out[i] = float(double(row[i]) / s);
    return out;
}

std::vector<float> windowSum(size_t w, size_t h, const std::vector<float>& src, const std::vector<float>& wt) {
    const size_t r = wt.size() / 2;
    if (r == 0 || w == 0 || h == 0) return src;
    std::vector<float> tmp(w * h, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        const float* s = src.data() + y * w;
        float* row = tmp.data() + y * w;
        for (size_t x = 0; x < w; ++x) {
            float acc = 0.0f;
            for (size_t t = 0; t < wt.size(); ++t) {
                const size_t sx = (std::min)(x + t >= r ? x + t - r : size_t(0), w - 1);
                acc += wt[t] * s[sx];
            }
            row[x] = acc;
        }
    }
    std::vector<float> out(w * h, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        float* row = out.data() + y * w;
        for (size_t t = 0; t < wt.size(); ++t) {
            const size_t sy = (std::min)(y + t >= r ? y + t - r : size_t(0), h - 1);
            const float* sr = tmp.data() + sy * w;
            const float k = wt[t];
            for (size_t x = 0; x < w; ++x) row[x] += k * sr[x];
        }
    }
    return out;
}

std::vector<float> regionEnergy(const PyrLevel& l, const PyrLevel& cover, const std::vector<float>& win) {
    std::vector<float> e(l.px.size());
    for (size_t i = 0; i < l.px.size(); ++i) e[i] = l.px[i] * l.px[i];
    auto re = windowSum(l.w, l.h, e, win);
    for (size_t i = 0; i < re.size(); ++i) {
        if (cover.px[i] < kCovered) re[i] = kNoEnergy;
    }
    return re;
}

std::pair<std::vector<float>, std::vector<float>> deviationEntropy(size_t w, size_t h, const std::vector<float>& y) {
    constexpr size_t R = 2;
    constexpr size_t BINS = 256;
    const size_t n = (2 * R + 1) * (2 * R + 1);
    const float invN = 1.0f / float(n);
    std::vector<float> dev(w * h, 0.0f), ent(w * h, 0.0f);
    if (w == 0 || h == 0) return {std::move(dev), std::move(ent)};
    uint32_t hist[BINS] = {};
    std::vector<size_t> touched;
    touched.reserve(n);
    for (size_t i = 0; i < h; ++i) {
        for (size_t j = 0; j < w; ++j) {
            float s = 0.0f, s2 = 0.0f;
            touched.clear();
            for (size_t dy = 0; dy <= 2 * R; ++dy) {
                const size_t yy = (std::min)(i + dy >= R ? i + dy - R : size_t(0), h - 1);
                for (size_t dx = 0; dx <= 2 * R; ++dx) {
                    const size_t xx = (std::min)(j + dx >= R ? j + dx - R : size_t(0), w - 1);
                    const float v = y[yy * w + xx];
                    s += v;
                    s2 += v * v;
                    const size_t q = (std::min)(size_t(clampF(v, 0.0f, 1.0f) * float(BINS - 1) + 0.5f), BINS - 1);
                    if (hist[q] == 0) touched.push_back(q);
                    ++hist[q];
                }
            }
            const float mean = s * invN;
            dev[i * w + j] = (std::max)(s2 * invN - mean * mean, 0.0f);
            float e = 0.0f;
            for (size_t q : touched) {
                const float p = float(hist[q]) * invN;
                e -= p * std::log(p);
                hist[q] = 0;
            }
            ent[i * w + j] = e;
        }
    }
    return {std::move(dev), std::move(ent)};
}

struct ResidualLvl {
    PyrLevel px;
    std::vector<float> luma;
    std::vector<float> cover;
};

PyrLevel fuseResiduals(const std::vector<ResidualLvl>& tops, size_t ch) {
    if (tops.empty()) return PyrLevel{0, 0, {}};
    const size_t w = tops[0].px.w, h = tops[0].px.h, n = tops.size();
    std::vector<std::pair<std::vector<float>, std::vector<float>>> measures;
    measures.reserve(n);
    for (size_t k = 0; k < n; ++k) measures.push_back(deviationEntropy(w, h, tops[k].luma));
    std::vector<float> out(w * h * ch, 0.0f);
    std::vector<uint8_t> keep(n, 0);
    for (size_t i = 0; i < w * h; ++i) {
        bool anyCover = false;
        for (const auto& t : tops) if (t.cover[i] >= kCovered) { anyCover = true; break; }
        auto eligible = [&](size_t a) { return !anyCover || tops[a].cover[i] >= kCovered; };
        size_t kept = 0;
        for (size_t a = 0; a < n; ++a) {
            if (!eligible(a)) { keep[a] = 0; continue; }
            const float da = measures[a].first[i], ea = measures[a].second[i];
            bool dominated = false;
            for (size_t b = 0; b < n; ++b) {
                if (b == a || !eligible(b)) continue;
                const float db = measures[b].first[i], eb = measures[b].second[i];
                if (db >= da && eb >= ea && (db > da || eb > ea)) { dominated = true; break; }
            }
            keep[a] = dominated ? 0 : 1;
            kept += keep[a];
        }
        const float inv = 1.0f / float((std::max)(kept, size_t(1)));
        for (size_t a = 0; a < n; ++a) {
            if (!keep[a]) continue;
            for (size_t c = 0; c < ch; ++c) out[i * ch + c] += tops[a].px.px[i * ch + c] * inv;
        }
    }
    return PyrLevel{w, h, std::move(out)};
}

void foldHalo(std::vector<PyrLevel>& acc, std::vector<std::vector<float>>& wsum, const std::vector<PyrLevel>* src, size_t g, PyrLevel wgt, size_t ch) {
    for (size_t li = g + 1; li < acc.size(); ++li) {
        wgt = pyrReduce(wgt, 1);
        auto& a = acc[li];
        if (src) {
            auto& s = wsum[li - g - 1];
            for (size_t i = 0; i < s.size(); ++i) s[i] += wgt.px[i];
            const auto& sp = (*src)[li].px;
            for (size_t i = 0; i < a.w * a.h; ++i) {
                const float k = wgt.px[i];
                for (size_t c = 0; c < ch; ++c) a.px[i * ch + c] += k * sp[i * ch + c];
            }
        } else {
            for (size_t i = 0; i < a.w * a.h; ++i) {
                const float k = wgt.px[i];
                for (size_t c = 0; c < ch; ++c) a.px[i * ch + c] *= k;
            }
            wsum.push_back(wgt.px);
        }
    }
}

std::vector<std::vector<float>> winnerTakeAll(const std::vector<std::vector<float>>& scores, size_t n) {
    std::vector<std::vector<float>> out(scores.size(), std::vector<float>(n, 0.0f));
    for (size_t i = 0; i < n; ++i) {
        size_t bestIdx = 0;
        float bestVal = (std::numeric_limits<float>::lowest)();
        for (size_t k = 0; k < scores.size(); ++k) {
            if (scores[k][i] > bestVal) {
                bestVal = scores[k][i];
                bestIdx = k;
            }
        }
        if (bestVal > (std::numeric_limits<float>::lowest)()) out[bestIdx][i] = 1.0f;
    }
    return out;
}

} // namespace

// after PhotoCraft (crates/algo/src/pyramid.rs fuse_stack)
std::vector<float> fuseStack(
    size_t w, size_t h, size_t ch,
    const std::vector<const float*>& images,
    const std::vector<std::vector<float>>& luma,
    const std::vector<std::vector<float>>& alpha,
    const StackFusion& p) {
    if (images.empty() || w == 0 || h == 0) return std::vector<float>(w * h * ch, 0.0f);
    const size_t want = (std::max)(p.levels.value_or(stackLevels(w, h)), size_t(1));
    size_t levels = 1, a = w, b = h;
    while ((a > 1 || b > 1) && levels < want) {
        a = divCeil(a, 2);
        b = divCeil(b, 2);
        ++levels;
    }
    const size_t bands = levels - 1;
    const bool useHalo = (bands > 0 && p.halo > 0.0f);
    const size_t guideLvl = useHalo ? (std::min)(p.guide, bands - 1) : 0;
    const float haloHard = useHalo ? (std::min)(p.halo, HALO_MAX) : 0.0f;
    const size_t nsel = useHalo ? (guideLvl + 1) : bands;
    const auto win = binomialWindow(p.energyRadius);

    std::vector<PyrLevel> acc;
    std::vector<std::vector<float>> best;
    std::vector<std::vector<float>> wsum;
    std::vector<ResidualLvl> tops;

    for (size_t idx = 0; idx < images.size(); ++idx) {
        auto lp = laplacianPyramid(w, h, ch, images[idx], levels);
        auto ll = laplacianPyramid(w, h, 1, luma[idx].data(), levels);
        auto ga = gaussianPyramid(w, h, 1, alpha[idx].data(), levels);
        if (lp.size() != levels || ll.size() != levels || ga.size() != levels) continue;
        if (!useHalo) {
            tops.push_back(ResidualLvl{lp.back(), ll.back().px, ga.back().px});
        }
        std::vector<std::vector<float>> energies(nsel);
        for (size_t li = 0; li < nsel; ++li) energies[li] = regionEnergy(ll[li], ga[li], win);
        PyrLevel wgt;
        if (useHalo) {
            wgt.w = ll[guideLvl].w;
            wgt.h = ll[guideLvl].h;
            wgt.px.resize(energies[guideLvl].size());
            for (size_t i = 0; i < wgt.px.size(); ++i) {
                const float e = energies[guideLvl][i];
                wgt.px[i] = e < 0.0f ? 0.0f : haloWeight(e, haloHard);
            }
        }
        if (acc.empty()) {
            acc = std::move(lp);
            best = std::move(energies);
            if (useHalo) foldHalo(acc, wsum, nullptr, guideLvl, std::move(wgt), ch);
            continue;
        }
        for (size_t li = 0; li < nsel; ++li) {
            const auto& lvl = lp[li];
            for (size_t i = 0; i < lvl.w * lvl.h; ++i) {
                if (energies[li][i] > best[li][i]) {
                    best[li][i] = energies[li][i];
                    for (size_t c = 0; c < ch; ++c) acc[li].px[i * ch + c] = lvl.px[i * ch + c];
                }
            }
        }
        if (useHalo) foldHalo(acc, wsum, &lp, guideLvl, std::move(wgt), ch);
    }

    if (acc.empty()) return std::vector<float>(w * h * ch, 0.0f);
    if (useHalo) {
        for (size_t li = guideLvl + 1; li < levels; ++li) {
            auto& lvl = acc[li];
            const auto& s = wsum[li - guideLvl - 1];
            for (size_t i = 0; i < lvl.w * lvl.h; ++i) {
                const float k = s[i];
                for (size_t c = 0; c < ch; ++c) lvl.px[i * ch + c] = k > 0.0f ? (lvl.px[i * ch + c] / k) : 0.0f;
            }
        }
    } else {
        acc.back() = fuseResiduals(tops, ch);
    }
    auto out = collapsePyramid(acc, ch);
    for (float& v : out) v = clampF(v, 0.0f, 1.0f);
    return out;
}

// after PhotoCraft (crates/algo/src/pyramid.rs stack_weights)
std::vector<std::vector<float>> stackWeights(
    size_t w, size_t h,
    const std::vector<std::vector<float>>& luma,
    const std::vector<std::vector<float>>& alpha) {
    const size_t radius = (std::max)(size_t(2), (std::min)((std::min)(w, h) / 64, size_t(12)));
    std::vector<std::vector<float>> scores(luma.size());
    for (size_t k = 0; k < luma.size(); ++k) {
        const auto& l = luma[k];
        std::vector<float> lap(w * h, 0.0f);
        for (size_t y = 0; y < h; ++y) {
            const size_t yu = y > 0 ? y - 1 : 0;
            const size_t yd = (std::min)(y + 1, h - 1);
            for (size_t x = 0; x < w; ++x) {
                const size_t xl = x > 0 ? x - 1 : 0;
                const size_t xr = (std::min)(x + 1, w - 1);
                lap[y * w + x] = std::fabs(l[y * w + xl] + l[y * w + xr] + l[yu * w + x] + l[yd * w + x] - 4.0f * l[y * w + x]);
            }
        }
        auto sm = boxBlur(w, h, lap.data(), radius);
        for (size_t i = 0; i < w * h; ++i) sm[i] = alpha[k][i] > 0.5f ? sm[i] : -1.0f;
        scores[k] = std::move(sm);
    }
    return winnerTakeAll(scores, w * h);
}

// after PhotoCraft (crates/algo/src/pyramid.rs panorama_weights)
std::vector<std::vector<float>> panoramaWeights(
    size_t w, size_t h,
    const std::vector<std::vector<float>>& alpha) {
    std::vector<std::vector<float>> scores(alpha.size());
    const float inf = 1.0e9f;
    for (size_t k = 0; k < alpha.size(); ++k) {
        std::vector<float> d(w * h);
        for (size_t i = 0; i < w * h; ++i) d[i] = alpha[k][i] > 0.5f ? inf : 0.0f;
        auto at = [&](int64_t x, int64_t y) -> float {
            if (x < 0 || y < 0 || x >= int64_t(w) || y >= int64_t(h)) return 0.0f;
            return d[size_t(y) * w + size_t(x)];
        };
        for (int64_t y = 0; y < int64_t(h); ++y) {
            for (int64_t x = 0; x < int64_t(w); ++x) {
                const size_t i = size_t(y) * w + size_t(x);
                d[i] = (std::min)({d[i], at(x - 1, y) + 3.0f, at(x, y - 1) + 3.0f, at(x - 1, y - 1) + 4.0f, at(x + 1, y - 1) + 4.0f});
            }
        }
        for (int64_t y = int64_t(h) - 1; y >= 0; --y) {
            for (int64_t x = int64_t(w) - 1; x >= 0; --x) {
                const size_t i = size_t(y) * w + size_t(x);
                d[i] = (std::min)({d[i], at(x + 1, y) + 3.0f, at(x, y + 1) + 3.0f, at(x + 1, y + 1) + 4.0f, at(x - 1, y + 1) + 4.0f});
            }
        }
        for (float& v : d) if (v <= 0.0f) v = -1.0f;
        scores[k] = std::move(d);
    }
    return winnerTakeAll(scores, w * h);
}

// ---------- Depth from Focus (after PhotoCraft crates/algo/src/dff.rs) ----------

namespace {

std::tuple<std::vector<float>, size_t, size_t> blockMean(const float* src, size_t w, size_t h, size_t kIn) {
    const size_t k = (std::max)(kIn, size_t(1));
    const size_t dw = divCeil(w, k), dh = divCeil(h, k);
    if (k == 1) return {std::vector<float>(src, src + w * h), dw, dh};
    std::vector<float> out(dw * dh, 0.0f);
    for (size_t oy = 0; oy < dh; ++oy) {
        const size_t y0 = oy * k, y1 = (std::min)(y0 + k, h);
        for (size_t y = y0; y < y1; ++y) {
            const float* s = src + y * w;
            for (size_t ox = 0; ox < dw; ++ox) {
                const size_t x0 = ox * k, x1 = (std::min)(x0 + k, w);
                float sum = 0.0f;
                for (size_t x = x0; x < x1; ++x) sum += s[x];
                out[oy * dw + ox] += sum;
            }
        }
        for (size_t ox = 0; ox < dw; ++ox) {
            const size_t cnt = (y1 - y0) * ((std::min)(ox * k + k, w) - ox * k);
            out[oy * dw + ox] /= float(cnt);
        }
    }
    return {std::move(out), dw, dh};
}

std::vector<float> upsampleBilinear(const std::vector<float>& g, size_t dw, size_t dh, size_t w, size_t h, size_t k) {
    std::vector<float> out(w * h, 0.0f);
    if (dw == 0 || dh == 0) return out;
    const float inv = 1.0f / float((std::max)(k, size_t(1)));
    for (size_t y = 0; y < h; ++y) {
        const float fy = clampF((float(y) + 0.5f) * inv - 0.5f, 0.0f, float(dh - 1));
        const size_t y0 = size_t(fy), y1 = (std::min)(y0 + 1, dh - 1);
        const float ty = fy - float(y0);
        const float* r0 = g.data() + y0 * dw;
        const float* r1 = g.data() + y1 * dw;
        for (size_t x = 0; x < w; ++x) {
            const float fx = clampF((float(x) + 0.5f) * inv - 0.5f, 0.0f, float(dw - 1));
            const size_t x0 = size_t(fx), x1 = (std::min)(x0 + 1, dw - 1);
            const float tx = fx - float(x0);
            const float top = r0[x0] + (r0[x1] - r0[x0]) * tx;
            const float bot = r1[x0] + (r1[x1] - r1[x0]) * tx;
            out[y * w + x] = top + (bot - top) * ty;
        }
    }
    return out;
}

struct DffBoxFilter {
    size_t w = 0, h = 0, r = 0;
    std::vector<float> invCount;

    DffBoxFilter(size_t w_, size_t h_, size_t r_) : w(w_), h(h_), r(r_), invCount(w_ * h_, 1.0f) {
        auto cnt = [&](size_t n, size_t i) -> float {
            const size_t lo = i > r ? i - r : 0;
            const size_t hi = (std::min)(i + r + 1, n);
            return float(hi - lo);
        };
        for (size_t y = 0; y < h; ++y) {
            const float cy = cnt(h, y);
            for (size_t x = 0; x < w; ++x) invCount[y * w + x] = 1.0f / (cy * cnt(w, x));
        }
    }

    std::vector<float> mean(const std::vector<float>& src) const {
        std::vector<float> tmp(w * h, 0.0f);
        for (size_t y = 0; y < h; ++y) {
            const float* s = src.data() + y * w;
            float* row = tmp.data() + y * w;
            double acc = 0.0;
            for (size_t x = 0; x < (std::min)(r + 1, w); ++x) acc += double(s[x]);
            for (size_t x = 0; x < w; ++x) {
                row[x] = float(acc);
                if (x + r + 1 < w) acc += double(s[x + r + 1]);
                if (x >= r) acc -= double(s[x - r]);
            }
        }
        std::vector<float> out(w * h, 0.0f);
        std::vector<double> acc(w, 0.0);
        for (size_t y = 0; y < (std::min)(r + 1, h); ++y) {
            for (size_t x = 0; x < w; ++x) acc[x] += double(tmp[y * w + x]);
        }
        for (size_t y = 0; y < h; ++y) {
            for (size_t x = 0; x < w; ++x) out[y * w + x] = float(acc[x]) * invCount[y * w + x];
            if (y + r + 1 < h) {
                for (size_t x = 0; x < w; ++x) acc[x] += double(tmp[(y + r + 1) * w + x]);
            }
            if (y >= r) {
                for (size_t x = 0; x < w; ++x) acc[x] -= double(tmp[(y - r) * w + x]);
            }
        }
        return out;
    }
};

struct GuidedFilter {
    std::vector<float> guide, meanI, varI;
    DffBoxFilter bf;
    float eps = 1e-4f;

    GuidedFilter(std::vector<float> g, size_t w, size_t h, size_t r, float e)
        : guide(std::move(g)), bf(w, h, r), eps(e) {
        meanI = bf.mean(guide);
        std::vector<float> ii(guide.size());
        for (size_t i = 0; i < guide.size(); ++i) ii[i] = guide[i] * guide[i];
        auto m2 = bf.mean(ii);
        varI.resize(guide.size());
        for (size_t i = 0; i < guide.size(); ++i) varI[i] = (std::max)(m2[i] - meanI[i] * meanI[i], 0.0f);
    }

    std::pair<std::vector<float>, std::vector<float>> coeffs(const std::vector<float>& p) const {
        const auto meanP = bf.mean(p);
        std::vector<float> ip(p.size());
        for (size_t k = 0; k < p.size(); ++k) ip[k] = guide[k] * p[k];
        const auto corrIp = bf.mean(ip);
        std::vector<float> a(p.size()), b(p.size());
        for (size_t k = 0; k < p.size(); ++k) {
            const float cov = corrIp[k] - meanI[k] * meanP[k];
            a[k] = cov / (varI[k] + eps);
            b[k] = meanP[k] - a[k] * meanI[k];
        }
        return {bf.mean(a), bf.mean(b)};
    }

    std::vector<float> filter(const std::vector<float>& p) const {
        const auto [a, b] = coeffs(p);
        std::vector<float> q(p.size());
        for (size_t k = 0; k < p.size(); ++k) q[k] = a[k] * guide[k] + b[k];
        return q;
    }
};

struct PeakPx {
    float c1 = -1.0f, l1 = -1.0f, r1 = -1.0f;
    uint32_t i1 = 0;
    float c2 = -1.0f;
    float prev = 0.0f, prev2 = 0.0f;
    float sum = 0.0f;
    float cmin = std::numeric_limits<float>::infinity();

    void reg(float val, uint32_t idx, float l, float r) {
        if (val > c1) {
            if (c1 >= 0.0f) c2 = c1;
            c1 = val; i1 = idx; l1 = l; r1 = r;
        } else if (val > c2) {
            c2 = val;
        }
    }
};

struct PeakTracker {
    std::vector<PeakPx> px;
    size_t m = 0;

    explicit PeakTracker(size_t n) : px(n) {}

    void push(const std::vector<float>& c) {
        for (size_t i = 0; i < px.size(); ++i) {
            PeakPx& p = px[i];
            const float v = c[i];
            if (m >= 1 && (m == 1 || p.prev >= p.prev2) && p.prev > v) {
                const float l = m >= 2 ? p.prev2 : -1.0f;
                p.reg(p.prev, uint32_t(m - 1), l, v);
            }
            p.sum += v;
            if (v < p.cmin) p.cmin = v;
            p.prev2 = p.prev;
            p.prev = v;
        }
        ++m;
    }

    std::pair<std::vector<float>, std::vector<float>> finish(float gate) {
        const size_t n = m;
        if (n == 0) return {std::vector<float>(px.size(), 0.0f), std::vector<float>(px.size(), 0.0f)};
        for (PeakPx& p : px) {
            if (n == 1 || p.prev >= p.prev2) {
                const float l = n >= 2 ? p.prev2 : -1.0f;
                p.reg(p.prev, uint32_t(n - 1), l, -1.0f);
            }
        }
        std::vector<float> mins;
        for (size_t i = 0; i < px.size(); i += 7) mins.push_back(std::isfinite(px[i].cmin) ? px[i].cmin : 0.0f);
        float floorVal = 0.0f;
        if (!mins.empty()) {
            const size_t mid = mins.size() / 2;
            std::nth_element(mins.begin(), mins.begin() + mid, mins.end(), totalLessF);
            floorVal = mins[mid];
        }
        const float invN = 1.0f / float(n);
        std::vector<float> depth(px.size()), conf(px.size());
        for (size_t i = 0; i < px.size(); ++i) {
            const PeakPx& p = px[i];
            float delta = 0.0f;
            if (p.l1 >= 0.0f && p.r1 >= 0.0f && p.c1 > 0.0f) {
                const float ll = std::log((std::max)(p.l1, 1e-12f));
                const float lc = std::log(p.c1);
                const float lr = std::log((std::max)(p.r1, 1e-12f));
                const float den = ll - 2.0f * lc + lr;
                if (den < 0.0f) delta = clampF(0.5f * (ll - lr) / den, -0.5f, 0.5f);
            }
            float cf = 0.0f;
            if (p.c1 > 0.0f) {
                const float prom = clampF(1.0f - p.sum * invN / p.c1, 0.0f, 1.0f);
                const float pkr = p.c2 >= 0.0f ? clampF(1.0f - p.c2 / p.c1, 0.0f, 1.0f) : 1.0f;
                const float g = (gate > 0.0f && floorVal > 0.0f) ? clampF((p.c1 - floorVal) / (gate * floorVal), 0.0f, 1.0f) : 1.0f;
                cf = prom * pkr * g;
            }
            depth[i] = float(p.i1) + delta;
            conf[i] = cf;
        }
        return {std::move(depth), std::move(conf)};
    }
};

void normalizeConf(std::vector<float>& conf) {
    std::vector<float> sample;
    for (size_t i = 0; i < conf.size(); i += 7) sample.push_back(conf[i]);
    if (sample.empty()) return;
    const size_t k = (std::min)(sample.size() * 9 / 10, sample.size() - 1);
    std::nth_element(sample.begin(), sample.begin() + k, sample.end(), totalLessF);
    const float p90 = sample[k];
    if (p90 > 1e-6f) {
        for (float& c : conf) c = (std::min)(c / p90, 1.0f);
    }
}

std::vector<float> median3(const std::vector<float>& src, size_t w, size_t h) {
    std::vector<float> out(w * h, 0.0f);
    float v[9];
    for (size_t y = 0; y < h; ++y) {
        const size_t ys[3] = {y > 0 ? y - 1 : 0, y, (std::min)(y + 1, h - 1)};
        for (size_t x = 0; x < w; ++x) {
            const size_t xs[3] = {x > 0 ? x - 1 : 0, x, (std::min)(x + 1, w - 1)};
            int k = 0;
            for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) v[k++] = src[ys[j] * w + xs[i]];
            std::sort(v, v + 9, totalLessF);
            out[y * w + x] = v[4];
        }
    }
    return out;
}

void solveLine(float* u, const float* f, const float* wd, const float* a, size_t n, float lam, float* cp, float* dp) {
    if (n == 0) return;
    float prevA = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float ai = (i + 1 < n) ? a[i] : 0.0f;
        const float diag = wd[i] + lam * (prevA + ai);
        const float lower = -lam * prevA;
        const float upper = -lam * ai;
        const float c0 = i > 0 ? cp[i - 1] : 0.0f;
        const float d0 = i > 0 ? dp[i - 1] : 0.0f;
        float m = diag - lower * c0;
        if (std::fabs(m) < 1e-12f) m = 1e-12f;
        cp[i] = upper / m;
        dp[i] = (wd[i] * f[i] - lower * d0) / m;
        prevA = ai;
    }
    u[n - 1] = dp[n - 1];
    for (size_t i = n - 1; i-- > 0;) u[i] = dp[i] - cp[i] * u[i + 1];
}

void solveRows(std::vector<float>& u, const std::vector<float>& f, const std::vector<float>& wd, const std::vector<float>& ax, size_t w, size_t h, float lam) {
    std::vector<float> cp(w), dp(w);
    for (size_t y = 0; y < h; ++y) {
        const size_t o = y * w;
        solveLine(u.data() + o, f.data() + o, wd.data() + o, ax.data() + o, w, lam, cp.data(), dp.data());
    }
}

void solveCols(std::vector<float>& u, const std::vector<float>& f, const std::vector<float>& wd, const std::vector<float>& ay, size_t w, size_t h, float lam) {
    auto transpose = [&](const std::vector<float>& p) {
        std::vector<float> o(w * h);
        for (size_t x = 0; x < w; ++x) for (size_t y = 0; y < h; ++y) o[x * h + y] = p[y * w + x];
        return o;
    };
    const auto ft = transpose(f), wdt = transpose(wd), ayt = transpose(ay);
    std::vector<float> ut(w * h, 0.0f);
    solveRows(ut, ft, wdt, ayt, h, w, lam);
    for (size_t y = 0; y < h; ++y) for (size_t x = 0; x < w; ++x) u[y * w + x] = ut[x * h + y];
}

std::vector<float> fgsSweeps(const std::vector<float>& d, const std::vector<float>& wd, const std::vector<float>& ex, const std::vector<float>& ey, size_t w, size_t h, float lambda) {
    constexpr int T = 3;
    std::vector<float> ones(w * h, 1.0f);
    std::vector<float> u(w * h, 0.0f);
    std::vector<float> f = d;
    for (int t = 1; t <= T; ++t) {
        const float lamT = 1.5f * lambda * std::pow(4.0f, float(T - t)) / (std::pow(4.0f, float(T)) - 1.0f);
        solveRows(u, f, t == 1 ? wd : ones, ex, w, h, lamT);
        f = u;
        solveCols(u, f, ones, ey, w, h, lamT);
        f = u;
    }
    return u;
}

struct MgLevel {
    size_t w = 0, h = 0;
    std::vector<float> wd, ax, ay, dinv, x, b, r;

    MgLevel(size_t w_, size_t h_) : w(w_), h(h_), wd(w_ * h_, 0.0f), ax(w_ * h_, 0.0f), ay(w_ * h_, 0.0f),
        dinv(w_ * h_, 0.0f), x(w_ * h_, 0.0f), b(w_ * h_, 0.0f), r(w_ * h_, 0.0f) {}

    template <class Fn>
    void apply(const std::vector<float>& in, std::vector<float>& out, Fn fn) const {
        for (size_t y = 0; y < h; ++y) {
            const size_t o = y * w;
            for (size_t i = 0; i < w; ++i) {
                const size_t k = o + i;
                const float xk = in[k];
                float v = wd[k] * xk;
                if (i > 0) v += ax[k - 1] * (xk - in[k - 1]);
                if (i + 1 < w) v += ax[k] * (xk - in[k + 1]);
                if (y > 0) v += ay[k - w] * (xk - in[k - w]);
                if (y + 1 < h) v += ay[k] * (xk - in[k + w]);
                out[k] = fn(k, v);
            }
        }
    }

    void setDinv() {
        for (size_t y = 0; y < h; ++y) {
            for (size_t i = 0; i < w; ++i) {
                const size_t k = y * w + i;
                float v = wd[k];
                if (i > 0) v += ax[k - 1];
                if (i + 1 < w) v += ax[k];
                if (y > 0) v += ay[k - w];
                if (y + 1 < h) v += ay[k];
                dinv[k] = 1.0f / (std::max)(v, 1e-12f);
            }
        }
    }

    void jacobi(bool zeroStart) {
        constexpr float kOmega = 0.8f;
        if (zeroStart) {
            for (size_t i = 0; i < x.size(); ++i) x[i] = kOmega * dinv[i] * b[i];
            return;
        }
        apply(x, r, [&](size_t k, float axv) { return x[k] + kOmega * dinv[k] * (b[k] - axv); });
        x.swap(r);
    }

    void coarsenWdInto(MgLevel& c) const {
        c.wd.assign(c.w * c.h, 0.0f);
        for (size_t yy = 0; yy < c.h; ++yy) {
            for (size_t y = 2 * yy; y < (std::min)(2 * yy + 2, h); ++y) {
                for (size_t xx = 0; xx < c.w; ++xx) {
                    float s = 0.0f;
                    for (size_t ix = 2 * xx; ix < (std::min)(2 * xx + 2, w); ++ix) s += wd[y * w + ix];
                    c.wd[yy * c.w + xx] += s;
                }
            }
        }
    }

    MgLevel coarsen() const {
        const size_t cw = divCeil(w, 2), ch = divCeil(h, 2);
        MgLevel c(cw, ch);
        coarsenWdInto(c);
        for (size_t yy = 0; yy < ch; ++yy) {
            for (size_t y = 2 * yy; y < (std::min)(2 * yy + 2, h); ++y) {
                for (size_t xx = 0; xx + 1 < cw; ++xx) c.ax[yy * cw + xx] += ax[y * w + 2 * xx + 1];
            }
            if (yy + 1 < ch) {
                const size_t y = 2 * yy + 1;
                for (size_t xx = 0; xx < cw; ++xx) {
                    float s = 0.0f;
                    for (size_t ix = 2 * xx; ix < (std::min)(2 * xx + 2, w); ++ix) s += ay[y * w + ix];
                    c.ay[yy * cw + xx] = s;
                }
            }
        }
        return c;
    }
};

void vcycle(std::vector<MgLevel>& levels, size_t idx) {
    MgLevel& top = levels[idx];
    if (idx + 1 >= levels.size()) {
        for (int k = 0; k < 32; ++k) top.jacobi(k == 0);
        return;
    }
    top.jacobi(true);
    top.apply(top.x, top.r, [&](size_t k, float axv) { return top.b[k] - axv; });
    MgLevel& next = levels[idx + 1];
    next.b.assign(next.w * next.h, 0.0f);
    for (size_t yy = 0; yy < next.h; ++yy) {
        for (size_t y = 2 * yy; y < (std::min)(2 * yy + 2, top.h); ++y) {
            for (size_t xx = 0; xx < next.w; ++xx) {
                float s = 0.0f;
                for (size_t ix = 2 * xx; ix < (std::min)(2 * xx + 2, top.w); ++ix) s += top.r[y * top.w + ix];
                next.b[yy * next.w + xx] += s;
            }
        }
    }
    vcycle(levels, idx + 1);
    for (size_t y = 0; y < top.h; ++y) {
        for (size_t x = 0; x < top.w; ++x) top.x[y * top.w + x] += levels[idx + 1].x[(y / 2) * next.w + (x / 2)];
    }
    top.jacobi(false);
}

struct WlsSolver {
    size_t w = 0, h = 0;
    float lambda = 3.0f;
    std::vector<float> ex, ey;
    std::vector<MgLevel> levels;

    WlsSolver(const std::vector<float>& guide, size_t w_, size_t h_, float lam, float sigmaC)
        : w(w_), h(h_), lambda(lam), ex(w_ * h_, 0.0f), ey(w_ * h_, 0.0f) {
        const float inv = -1.0f / (std::max)(sigmaC, 1e-6f);
        for (size_t y = 0; y < h; ++y) {
            for (size_t x = 0; x + 1 < w; ++x) ex[y * w + x] = std::exp(std::fabs(guide[y * w + x] - guide[y * w + x + 1]) * inv);
            if (y + 1 < h) {
                for (size_t x = 0; x < w; ++x) ey[y * w + x] = std::exp(std::fabs(guide[y * w + x] - guide[(y + 1) * w + x]) * inv);
            }
        }
        MgLevel top(w, h);
        for (size_t i = 0; i < w * h; ++i) {
            top.ax[i] = lambda * ex[i];
            top.ay[i] = lambda * ey[i];
        }
        levels.push_back(std::move(top));
        while ((std::max)(levels.back().w, levels.back().h) > 16) {
            levels.push_back(levels.back().coarsen());
        }
    }

    void setWeights(const std::vector<float>& conf) {
        for (size_t i = 0; i < levels[0].wd.size(); ++i) levels[0].wd[i] = (std::max)(conf[i], 0.0f) + 1e-4f;
        for (size_t l = 0; l < levels.size(); ++l) {
            if (l > 0) levels[l - 1].coarsenWdInto(levels[l]);
            levels[l].setDinv();
        }
    }

    std::pair<std::vector<float>, float> solve(const std::vector<float>& d, size_t maxIters) {
        const size_t n = w * h;
        auto u = fgsSweeps(d, levels[0].wd, ex, ey, w, h, lambda);
        if (w <= 1 || h <= 1 || n == 0) return {std::move(u), 0.0f};
        auto dot = [](const std::vector<float>& a, const std::vector<float>& b) {
            double s = 0.0;
            for (size_t i = 0; i < a.size(); ++i) s += double(a[i]) * double(b[i]);
            return s;
        };
        std::vector<float> b(n);
        for (size_t i = 0; i < n; ++i) b[i] = levels[0].wd[i] * d[i];
        const double bnorm = (std::max)(std::sqrt(dot(b, b)), 1e-30);
        std::vector<float> r(n, 0.0f);
        levels[0].apply(u, r, [&](size_t k, float au) { return b[k] - au; });
        auto precond = [&](const std::vector<float>& rv, std::vector<float>& zv) {
            levels[0].b = rv;
            vcycle(levels, 0);
            zv = levels[0].x;
        };
        std::vector<float> z(n, 0.0f);
        precond(r, z);
        std::vector<float> p = z;
        std::vector<float> ap(n, 0.0f);
        double rz = dot(r, z);
        float rel = float(std::sqrt(dot(r, r)) / bnorm);
        for (size_t it = 0; it < maxIters; ++it) {
            if (rel < 1e-5f) break;
            levels[0].apply(p, ap, [](size_t, float v) { return v; });
            const double pap = dot(p, ap);
            if (pap <= 0.0) break;
            const float alpha = float(rz / pap);
            for (size_t i = 0; i < n; ++i) {
                u[i] += alpha * p[i];
                r[i] -= alpha * ap[i];
            }
            rel = float(std::sqrt(dot(r, r)) / bnorm);
            if (rel < 1e-5f) break;
            precond(r, z);
            const double rzNew = dot(r, z);
            const float beta = float(rzNew / rz);
            rz = rzNew;
            for (size_t i = 0; i < n; ++i) p[i] = z[i] + beta * p[i];
        }
        return {std::move(u), rel};
    }
};

} // namespace

// after PhotoCraft (crates/algo/src/dff.rs focus_measure)
std::vector<float> focusMeasure(const float* y, size_t w, size_t h, size_t rIn, size_t rOutIn) {
    const size_t rOut = (std::max)(rOutIn, rIn + 1);
    const int64_t ri2 = int64_t(rIn * rIn), ro2 = int64_t(rOut * rOut);
    std::vector<std::pair<int64_t, int64_t>> disk, ring;
    for (int64_t dy = -int64_t(rOut); dy <= int64_t(rOut); ++dy) {
        for (int64_t dx = -int64_t(rOut); dx <= int64_t(rOut); ++dx) {
            const int64_t d2 = dx * dx + dy * dy;
            if (d2 <= ri2) disk.push_back({dy, dx});
            else if (d2 <= ro2) ring.push_back({dy, dx});
        }
    }
    const float wd = 1.0f / float((std::max)(disk.size(), size_t(1)));
    const float wr = -1.0f / float((std::max)(ring.size(), size_t(1)));
    struct Tap { int64_t dy, dx; float wt; };
    std::vector<Tap> taps;
    taps.reserve(disk.size() + ring.size());
    for (const auto& [dy, dx] : disk) taps.push_back({dy, dx, wd});
    for (const auto& [dy, dx] : ring) taps.push_back({dy, dx, wr});

    std::vector<float> out(w * h, 0.0f);
    if (w == 0 || h == 0) return out;
    for (size_t yy = 0; yy < h; ++yy) {
        float* row = out.data() + yy * w;
        for (const auto& tap : taps) {
            const size_t sy = size_t(clampI64(int64_t(yy) + tap.dy, 0, int64_t(h) - 1));
            const float* s = y + sy * w;
            for (size_t x = 0; x < w; ++x) {
                const size_t sx = size_t(clampI64(int64_t(x) + tap.dx, 0, int64_t(w) - 1));
                row[x] += tap.wt * s[sx];
            }
        }
        for (size_t x = 0; x < w; ++x) row[x] = std::fabs(row[x]);
    }
    return out;
}

// after PhotoCraft (crates/algo/src/dff.rs depth_from_focus)
DepthMap depthFromFocus(const std::vector<const float*>& luma, const float* guide, size_t w, size_t h, const DepthParams& p) {
    const size_t n = luma.size();
    if (n == 0 || w == 0 || h == 0 || guide == nullptr) {
        return DepthMap{std::vector<float>(w * h, 0.0f), std::vector<float>(w * h, 0.0f), w, h};
    }
    for (const float* l : luma) {
        if (l == nullptr) return DepthMap{std::vector<float>(w * h, 0.0f), std::vector<float>(w * h, 0.0f), w, h};
    }
    const size_t k = size_t(1) << (std::min)(p.scale, size_t(8));
    auto [g, dw, dh] = blockMean(guide, w, h, k);
    GuidedFilter gf(g, dw, dh, p.aggRadius, p.aggEps);
    PeakTracker tracker(dw * dh);
    for (const float* l : luma) {
        const auto fm = focusMeasure(l, w, h, p.rIn, p.rOut);
        auto [slice, sw, sh] = blockMean(fm.data(), w, h, k);
        (void)sw; (void)sh;
        if (p.aggRadius > 0) {
            auto agg = gf.filter(slice);
            for (float& v : agg) v = (std::max)(v, 0.0f);
            tracker.push(agg);
        } else {
            tracker.push(slice);
        }
    }
    auto [depthRaw, conf] = tracker.finish(p.gate);
    auto depthW = median3(depthRaw, dw, dh);
    normalizeConf(conf);
    if (p.lambda > 0.0f) {
        WlsSolver solver(g, dw, dh, p.lambda, p.sigmaC);
        solver.setWeights(conf);
        auto [u, rel] = solver.solve(depthW, 200);
        (void)rel;
        if (p.robust > 0.0f) {
            std::vector<float> wd2(conf.size());
            for (size_t i = 0; i < conf.size(); ++i) {
                wd2[i] = conf[i] * (std::min)(p.robust / (std::max)(std::fabs(depthW[i] - u[i]), 1e-6f), 1.0f);
            }
            solver.setWeights(wd2);
            depthW = solver.solve(depthW, 200).first;
        } else {
            depthW = std::move(u);
        }
    }
    const float maxD = float(n - 1);
    GuidedFilter up(g, dw, dh, 2, 1e-2f);
    std::vector<float> depth;
    if (k == 1) {
        depth = up.filter(depthW);
    } else {
        const auto [a, b] = up.coeffs(depthW);
        const auto au = upsampleBilinear(a, dw, dh, w, h, k);
        const auto bu = upsampleBilinear(b, dw, dh, w, h, k);
        depth.resize(w * h);
        for (size_t i = 0; i < w * h; ++i) depth[i] = au[i] * guide[i] + bu[i];
    }
    for (float& v : depth) v = clampF(v, 0.0f, maxD);
    std::vector<float> confOut = (k == 1) ? std::move(conf) : upsampleBilinear(conf, dw, dh, w, h, k);
    return DepthMap{std::move(depth), std::move(confOut), w, h};
}

// ---------- seam_blend, content_aware_fill & Auto-Blend Layers (after PhotoCraft photo_cmds.rs & align_cmds.rs) ----------

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs seam_order)
std::vector<size_t> seamOrder(const std::vector<Layer>& warped, size_t reference) {
    if (warped.empty()) return {};
    auto centre = [](const Layer& l) -> std::pair<double, double> {
        const Rect b = layerContentBounds(l);
        if (b.empty()) return {double(l.x) + double(l.img.w) * 0.5, double(l.y) + double(l.img.h) * 0.5};
        return {0.5 * double(b.x0 + b.x1), 0.5 * double(b.y0 + b.y1)};
    };
    const size_t refIdx = (std::min)(reference, warped.size() - 1);
    const auto rc = centre(warped[refIdx]);
    std::vector<size_t> order(warped.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const bool aNotRef = (a != refIdx);
        const bool bNotRef = (b != refIdx);
        if (aNotRef != bNotRef) return aNotRef < bNotRef;
        const auto ca = centre(warped[a]), cb = centre(warped[b]);
        return std::hypot(ca.first - rc.first, ca.second - rc.second) < std::hypot(cb.first - rc.first, cb.second - rc.second);
    });
    return order;
}

namespace {

RoiImage roiFromLayer(const Layer& l, Rect area) {
    RoiImage r;
    r.x0 = area.x0;
    r.y0 = area.y0;
    r.w = area.empty() ? 0 : size_t(area.x1 - area.x0);
    r.h = area.empty() ? 0 : size_t(area.y1 - area.y0);
    r.ch = 3;
    r.px.assign(r.w * r.h * 3, 0.0f);
    r.alpha.assign(r.w * r.h, 0.0f);
    for (size_t y = 0; y < r.h; ++y) {
        const int ly = area.y0 + int(y) - l.y;
        if (ly < 0 || ly >= l.img.h) continue;
        for (size_t x = 0; x < r.w; ++x) {
            const int lx = area.x0 + int(x) - l.x;
            if (lx < 0 || lx >= l.img.w) continue;
            const uint8_t* p = l.img.at(lx, ly);
            const size_t k = y * r.w + x;
            r.px[k * 3 + 0] = p[0] / 255.0f;
            r.px[k * 3 + 1] = p[1] / 255.0f;
            r.px[k * 3 + 2] = p[2] / 255.0f;
            r.alpha[k] = p[3] / 255.0f;
        }
    }
    return r;
}

std::vector<std::vector<float>> computeSeamWeights(const std::vector<RoiImage>& rois, Rect canvas, const std::vector<size_t>& order) {
    const size_t n = rois.size();
    const size_t cw = size_t((std::max)(canvas.x1 - canvas.x0, 1));
    const size_t chh = size_t((std::max)(canvas.y1 - canvas.y0, 1));
    const size_t s = (std::max)(divCeil((std::max)(cw, chh), 1000), size_t(1));
    const size_t gw = divCeil(cw, s), gh = divCeil(chh, s);
    std::vector<std::vector<float>> luma(n, std::vector<float>(gw * gh, 0.0f));
    std::vector<std::vector<uint8_t>> cover(n, std::vector<uint8_t>(gw * gh, 0));
    for (size_t i = 0; i < n; ++i) {
        const auto& roi = rois[i];
        std::vector<float> accL(gw * gh, 0.0f), accA(gw * gh, 0.0f);
        std::vector<uint32_t> accC(gw * gh, 0);
        for (size_t y = 0; y < roi.h; ++y) {
            for (size_t x = 0; x < roi.w; ++x) {
                const size_t u = size_t(roi.x0 - canvas.x0) + x;
                const size_t v = size_t(roi.y0 - canvas.y0) + y;
                const size_t g = (std::min)(v / s, gh - 1) * gw + (std::min)(u / s, gw - 1);
                const size_t k = y * roi.w + x;
                float l = 0.0f;
                for (size_t c = 0; c < roi.ch; ++c) l += roi.px[k * roi.ch + c];
                l /= float(roi.ch);
                accL[g] += l;
                accA[g] += roi.alpha[k];
                ++accC[g];
            }
        }
        const float cellPx = float(s * s);
        for (size_t g = 0; g < gw * gh; ++g) {
            if (accC[g] > 0) {
                luma[i][g] = accL[g] / float(accC[g]);
                cover[i][g] = (accA[g] / cellPx > 0.98f) ? 1 : 0;
            }
        }
    }
    const auto labels = seamLabels(gw, gh, luma, cover, order);
    std::vector<size_t> rank(n, (std::numeric_limits<size_t>::max)());
    for (size_t k = 0; k < order.size(); ++k) rank[order[k]] = k;
    auto alphaAt = [&](size_t j, int x, int y) -> float {
        const auto& r = rois[j];
        const int lx = x - r.x0, ly = y - r.y0;
        if (lx < 0 || ly < 0 || size_t(lx) >= r.w || size_t(ly) >= r.h) return 0.0f;
        return r.alpha[size_t(ly) * r.w + size_t(lx)];
    };
    std::vector<std::vector<float>> weights(n);
    for (size_t i = 0; i < n; ++i) {
        const auto& roi = rois[i];
        weights[i].resize(roi.w * roi.h, 0.0f);
        for (size_t k = 0; k < roi.w * roi.h; ++k) {
            if (roi.alpha[k] < 0.5f) { weights[i][k] = 0.0f; continue; }
            const int x = roi.x0 + int(k % roi.w);
            const int y = roi.y0 + int(k / roi.w);
            const size_t u = size_t(x - canvas.x0);
            const size_t v = size_t(y - canvas.y0);
            const int32_t lab = labels[(std::min)(v / s, gh - 1) * gw + (std::min)(u / s, gw - 1)];
            if (lab == int32_t(i)) { weights[i][k] = 1.0f; continue; }
            if (lab >= 0 && alphaAt(size_t(lab), x, y) >= 0.5f) { weights[i][k] = 0.0f; continue; }
            size_t first = n, bestRank = (std::numeric_limits<size_t>::max)();
            for (size_t j = 0; j < n; ++j) {
                if (alphaAt(j, x, y) >= 0.5f && rank[j] < bestRank) {
                    bestRank = rank[j];
                    first = j;
                }
            }
            weights[i][k] = (first == i) ? 1.0f : 0.0f;
        }
    }
    return weights;
}

} // namespace

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs seam_blend)
bool seamBlend(
    const std::vector<Layer>& warped, Rect canvas, const std::vector<size_t>& order,
    const SeamBlendOpts& opts, SeamBlendResult& out, std::string& err) {
    const size_t n = warped.size();
    if (n == 0 || canvas.empty()) { err = "nothing to blend"; return false; }
    std::vector<RoiImage> rois;
    rois.reserve(n);
    for (const auto& l : warped) {
        const Rect cb = layerContentBounds(l);
        const Rect b{
            (std::max)(cb.x0, canvas.x0), (std::max)(cb.y0, canvas.y0),
            (std::min)(cb.x1, canvas.x1), (std::min)(cb.y1, canvas.y1)
        };
        if (cb.empty() || b.empty()) {
            rois.push_back(RoiImage{0, 0, 0, 0, 3, {}, {}});
        } else {
            rois.push_back(roiFromLayer(l, b));
        }
    }

    // Photometric correction (gains + optional vignette removal).
    std::vector<Placement> shifted;
    const std::vector<Placement>* geoPls = nullptr;
    const std::vector<std::pair<size_t, size_t>>* geoSizes = nullptr;
    if (opts.geometry && opts.geometry->placements && opts.geometry->sizes) {
        shifted.reserve(opts.geometry->placements->size());
        for (const auto& pl : *opts.geometry->placements) {
            shifted.push_back(pl.translated(opts.geometry->offset.first, opts.geometry->offset.second));
        }
        geoPls = &shifted;
        geoSizes = opts.geometry->sizes;
    }
    const Photometric photo = photometric(rois, geoPls, geoSizes, opts.seamless && opts.gains, geoPls != nullptr);
    const bool vig = (photo.vignette[0] != 0.0 || photo.vignette[1] != 0.0);
    for (size_t i = 0; i < n; ++i) {
        auto& roi = rois[i];
        bool unitGain = true;
        for (float g : photo.gains[i]) if (std::fabs(g - 1.0f) >= 1e-6f) { unitGain = false; break; }
        if (unitGain && !vig) continue;
        for (size_t y = 0; y < roi.h; ++y) {
            for (size_t x = 0; x < roi.w; ++x) {
                double r2 = 0.0;
                if (vig && geoPls && geoSizes) {
                    if (auto s = (*geoPls)[i].inverse(double(roi.x0 + int(x)) + 0.5, double(roi.y0 + int(y)) + 0.5)) {
                        const double sw = double((*geoSizes)[i].first), sh = double((*geoSizes)[i].second);
                        const double dx = s->first - sw * 0.5, dy = s->second - sh * 0.5;
                        r2 = (dx * dx + dy * dy) / (sw * sw * 0.25 + sh * sh * 0.25);
                    }
                }
                const size_t k = y * roi.w + x;
                for (size_t c = 0; c < roi.ch; ++c) {
                    const float f = photo.factor(i, c, r2);
                    roi.px[k * roi.ch + c] = clampF(roi.px[k * roi.ch + c] * f, 0.0f, 1.0f);
                }
            }
        }
    }

    const auto weights = computeSeamWeights(rois, canvas, order);
    for (auto& r : rois) { r.x0 -= canvas.x0; r.y0 -= canvas.y0; }
    const size_t cw = size_t((std::max)(canvas.x1 - canvas.x0, 1));
    const size_t chh = size_t((std::max)(canvas.y1 - canvas.y0, 1));
    const size_t levels = opts.seamless ? (std::min)(blendLevels(cw, chh), size_t(7)) : 1;
    std::vector<float> blendPx, cov;
    multiband(cw, chh, rois, weights, levels, blendPx, cov);
    for (auto& r : rois) { r.x0 += canvas.x0; r.y0 += canvas.y0; }

    // Build blended composite layer.
    Layer comp;
    comp.name = "Blended";
    comp.x = canvas.x0;
    comp.y = canvas.y0;
    comp.img = Image(int(cw), int(chh));
    for (size_t y = 0; y < chh; ++y) {
        for (size_t x = 0; x < cw; ++x) {
            const size_t i = y * cw + x;
            uint8_t* p = comp.img.at(int(x), int(y));
            p[0] = to8(blendPx[i * 3 + 0]);
            p[1] = to8(blendPx[i * 3 + 1]);
            p[2] = to8(blendPx[i * 3 + 2]);
            p[3] = to8(cov[i]);
        }
    }

    // Build per-input layers with seam masks.
    out.layers.clear();
    out.layers.reserve(n);
    for (size_t idx = 0; idx < n; ++idx) {
        const auto& roi = rois[idx];
        const auto& wt = weights[idx];
        Layer l;
        l.name = warped[idx].name;
        l.x = roi.x0;
        l.y = roi.y0;
        l.hasMask = true;
        l.maskOn = true;
        if (roi.w > 0 && roi.h > 0) {
            l.img = Image(int(roi.w), int(roi.h));
            l.mask.assign(roi.w * roi.h, 0);
            for (size_t y = 0; y < roi.h; ++y) {
                const size_t v = size_t(roi.y0 - canvas.y0) + y;
                for (size_t x = 0; x < roi.w; ++x) {
                    const size_t u = size_t(roi.x0 - canvas.x0) + x;
                    const size_t k = y * roi.w + x;
                    const size_t g = v * cw + u;
                    const bool inside = wt[k] > 0.5f;
                    uint8_t* p = l.img.at(int(x), int(y));
                    for (size_t c = 0; c < 3; ++c) {
                        const float val = (inside && opts.seamless) ? blendPx[g * 3 + c] : roi.px[k * 3 + c];
                        p[c] = to8(val);
                    }
                    p[3] = to8(roi.alpha[k]);
                    l.mask[k] = to8(wt[k]);
                }
            }
        }
        out.layers.push_back(std::move(l));
    }
    out.composite = std::move(comp);
    out.gains = photo.gains;
    out.vignette = photo.vignette;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs content_aware_fill)
Layer contentAwareFillComposite(const Layer& comp, Rect canvas) {
    Layer out;
    out.name = "Content-Aware Fill";
    out.x = canvas.x0;
    out.y = canvas.y0;
    if (canvas.empty()) return out;
    const size_t w = size_t(canvas.x1 - canvas.x0);
    const size_t h = size_t(canvas.y1 - canvas.y0);
    const size_t k = (std::max)(size_t(std::ceil(std::sqrt(double(w * h) / 1.5e6))), size_t(1));
    const size_t sw = divCeil(w, k), sh = divCeil(h, k);

    std::vector<float> smallImg(sw * sh * 3, 0.0f);
    std::vector<float> accA(sw * sh, 0.0f), cnt(sw * sh, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        const int ly = canvas.y0 + int(y) - comp.y;
        const bool rowIn = (ly >= 0 && ly < comp.img.h);
        for (size_t x = 0; x < w; ++x) {
            const int lx = canvas.x0 + int(x) - comp.x;
            float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
            if (rowIn && lx >= 0 && lx < comp.img.w) {
                const uint8_t* p = comp.img.at(lx, ly);
                r = p[0] / 255.0f; g = p[1] / 255.0f; b = p[2] / 255.0f; a = p[3] / 255.0f;
            }
            const size_t i = (y / k) * sw + (x / k);
            smallImg[i * 3 + 0] += r * a;
            smallImg[i * 3 + 1] += g * a;
            smallImg[i * 3 + 2] += b * a;
            accA[i] += a;
            cnt[i] += 1.0f;
        }
    }
    std::vector<uint8_t> hole(sw * sh, 0), source(sw * sh, 0);
    for (size_t i = 0; i < sw * sh; ++i) {
        const float a = accA[i];
        for (size_t c = 0; c < 3; ++c) smallImg[i * 3 + c] = a > 0.0f ? (smallImg[i * 3 + c] / a) : 0.0f;
        const bool isHole = (a / (std::max)(cnt[i], 1.0f)) < 0.99f;
        hole[i] = isHole ? 1 : 0;
        source[i] = isHole ? 0 : 1;
    }
    Inpaint::complete(int(sw), int(sh), smallImg, hole, &source);

    out.img = Image(int(w), int(h));
    for (size_t y = 0; y < h; ++y) {
        const int ly = canvas.y0 + int(y) - comp.y;
        const bool rowIn = (ly >= 0 && ly < comp.img.h);
        const float fy = clampF((float(y) + 0.5f) / float(k) - 0.5f, 0.0f, float(sh - 1));
        const size_t yi = size_t(fy), y2 = (std::min)(yi + 1, sh - 1);
        const float ty = fy - float(yi);
        for (size_t x = 0; x < w; ++x) {
            const int lx = canvas.x0 + int(x) - comp.x;
            float cr = 0.0f, cg = 0.0f, cb = 0.0f, a = 0.0f;
            if (rowIn && lx >= 0 && lx < comp.img.w) {
                const uint8_t* p = comp.img.at(lx, ly);
                cr = p[0] / 255.0f; cg = p[1] / 255.0f; cb = p[2] / 255.0f; a = p[3] / 255.0f;
            }
            const float fx = clampF((float(x) + 0.5f) / float(k) - 0.5f, 0.0f, float(sw - 1));
            const size_t xi = size_t(fx), x2 = (std::min)(xi + 1, sw - 1);
            const float tx = fx - float(xi);
            float col[3] = {cr, cg, cb};
            uint8_t* dst = out.img.at(int(x), int(y));
            for (size_t c = 0; c < 3; ++c) {
                auto at = [&](size_t xx, size_t yy) { return smallImg[(yy * sw + xx) * 3 + c]; };
                const float fv = (at(xi, yi) * (1.0f - tx) + at(x2, yi) * tx) * (1.0f - ty) +
                                 (at(xi, y2) * (1.0f - tx) + at(x2, y2) * tx) * ty;
                dst[c] = to8(col[c] * a + fv * (1.0f - a));
            }
            dst[3] = 255;
        }
    }
    return out;
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds.rs blend_bytes_per_pixel)
uint64_t blendBytesPerPixel(uint64_t layers, uint64_t channels, bool fuse) {
    const uint64_t pyramids = fuse ? divCeil(satMul(satAdd(satMul(channels, 2), 7), 4), 3) : 0;
    return satMul(satAdd(satAdd(satMul(layers, satAdd(channels, 3)), satMul(channels, 2)), pyramids), 4);
}

// after PhotoCraft (crates/engine/src/cmd/align_cmds.rs auto_blend)
bool autoBlendLayers(Doc& d, const std::vector<int>& selected, const AutoBlendOpts& opts, AutoBlendResult& out, std::string& err) {
    const std::vector<int> ids = selectedPixelLayers(d, selected);
    if (ids.size() < 2) {
        err = "select two or more pixel layers";
        return false;
    }
    if (!std::isfinite(opts.haloControl) || opts.haloControl < 0.0f || opts.haloControl > HALO_MAX) {
        err = "haloControl must be between 0 and 8";
        return false;
    }
    if (opts.depthMap && opts.method != AutoBlendMethod::Stack) {
        err = "depthMap needs Stack Images method";
        return false;
    }

    auto pxOf = [](Rect r) -> uint64_t {
        if (r.empty()) return 0;
        return uint64_t(r.x1 - r.x0) * uint64_t(r.y1 - r.y0);
    };
    Rect uni{0, 0, 0, 0};
    uint64_t contentPx = 0;
    for (int id : ids) {
        const Rect b = layerContentBounds(d.layers[id]);
        if (!b.empty()) {
            uni = uni.unite(b);
            contentPx = satAdd(contentPx, pxOf(b));
        }
    }
    const Rect canvas{0, 0, d.w, d.h};
    const uint64_t perPx = blendBytesPerPixel(uint64_t(ids.size()), 4, opts.method == AutoBlendMethod::Stack && opts.seamlessTones);
    const bool fits = satMul(pxOf(uni), perPx) <= MAX_BLEND_BYTES &&
                      pxOf(uni) <= satMul((std::max)(contentPx, pxOf(canvas)), 2);
    Rect area = fits ? uni : Rect{
        (std::max)(uni.x0, canvas.x0), (std::max)(uni.y0, canvas.y0),
        (std::min)(uni.x1, canvas.x1), (std::min)(uni.y1, canvas.y1)
    };
    if (area.empty()) {
        err = "the selected layers are empty";
        return false;
    }
    if (satMul(pxOf(area), perPx) > MAX_BLEND_BYTES) {
        err = "Auto-Blend would exceed memory budget; blend fewer or smaller layers";
        return false;
    }

    const size_t w = size_t(area.x1 - area.x0), h = size_t(area.y1 - area.y0);
    std::vector<std::vector<float>> imgs, luma, alpha;
    imgs.reserve(ids.size());
    luma.reserve(ids.size());
    alpha.reserve(ids.size());
    for (int id : ids) {
        const Layer& l = d.layers[id];
        std::vector<float> px(w * h * 4, 0.0f);
        std::vector<float> lv(w * h, 0.0f);
        std::vector<float> av(w * h, 0.0f);
        for (size_t y = 0; y < h; ++y) {
            const int ly = area.y0 + int(y) - l.y;
            if (ly < 0 || ly >= l.img.h) continue;
            for (size_t x = 0; x < w; ++x) {
                const int lx = area.x0 + int(x) - l.x;
                if (lx < 0 || lx >= l.img.w) continue;
                const uint8_t* p = l.img.at(lx, ly);
                const float r = p[0] / 255.0f, g = p[1] / 255.0f, b = p[2] / 255.0f, a = p[3] / 255.0f;
                const size_t i = y * w + x;
                px[i * 4 + 0] = r; px[i * 4 + 1] = g; px[i * 4 + 2] = b; px[i * 4 + 3] = a;
                lv[i] = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                av[i] = a;
            }
        }
        imgs.push_back(std::move(px));
        luma.push_back(std::move(lv));
        alpha.push_back(std::move(av));
    }

    std::vector<std::vector<float>> weights;
    std::optional<std::vector<float>> blendedPx;
    if (opts.method == AutoBlendMethod::Stack) {
        weights = stackWeights(w, h, luma, alpha);
        if (opts.seamlessTones) {
            std::vector<const float*> refs;
            refs.reserve(imgs.size());
            for (const auto& im : imgs) refs.push_back(im.data());
            StackFusion sf;
            sf.halo = opts.haloControl;
            blendedPx = fuseStack(w, h, 4, refs, luma, alpha, sf);
        }
    } else {
        std::vector<Layer> surfs;
        surfs.reserve(ids.size());
        for (int id : ids) surfs.push_back(d.layers[id]);
        const auto order = seamOrder(surfs, 0);
        SeamBlendOpts sopt;
        sopt.seamless = opts.seamlessTones;
        sopt.gains = opts.seamlessTones;
        sopt.geometry = nullptr;
        SeamBlendResult sres;
        if (!seamBlend(surfs, area, order, sopt, sres, err)) return false;
        weights.assign(ids.size(), std::vector<float>(w * h, 0.0f));
        for (size_t idx = 0; idx < ids.size(); ++idx) {
            const Layer& sl = sres.layers[idx];
            if (!sl.hasMask || sl.mask.empty()) continue;
            for (int my = 0; my < sl.img.h; ++my) {
                const int ay = sl.y + my - area.y0;
                if (ay < 0 || size_t(ay) >= h) continue;
                for (int mx = 0; mx < sl.img.w; ++mx) {
                    const int ax = sl.x + mx - area.x0;
                    if (ax < 0 || size_t(ax) >= w) continue;
                    weights[idx][size_t(ay) * w + size_t(ax)] = sl.mask[size_t(my) * size_t(sl.img.w) + size_t(mx)] / 255.0f;
                }
            }
        }
        if (opts.seamlessTones) {
            std::vector<float> compPx(w * h * 4, 0.0f);
            for (size_t y = 0; y < h; ++y) {
                for (size_t x = 0; x < w; ++x) {
                    const uint8_t* p = sres.composite.img.at(int(x), int(y));
                    const size_t i = y * w + x;
                    compPx[i * 4 + 0] = p[0] / 255.0f;
                    compPx[i * 4 + 1] = p[1] / 255.0f;
                    compPx[i * 4 + 2] = p[2] / 255.0f;
                    compPx[i * 4 + 3] = p[3] / 255.0f;
                }
            }
            blendedPx = std::move(compPx);
        }
    }

    // Optional Depth Map (Stack Images).
    std::optional<std::vector<float>> depthPx;
    if (opts.depthMap) {
        std::vector<float> guide(w * h, 0.0f);
        if (blendedPx) {
            for (size_t i = 0; i < w * h; ++i) {
                guide[i] = 0.2126f * (*blendedPx)[i * 4 + 0] + 0.7152f * (*blendedPx)[i * 4 + 1] + 0.0722f * (*blendedPx)[i * 4 + 2];
            }
        } else {
            for (size_t i = 0; i < w * h; ++i) {
                float s = 0.0f;
                for (size_t k = 0; k < luma.size(); ++k) s += luma[k][i] * weights[k][i];
                guide[i] = s;
            }
        }
        std::vector<const float*> lRefs;
        for (const auto& lv : luma) lRefs.push_back(lv.data());
        const DepthMap dm = depthFromFocus(lRefs, guide.data(), w, h, DepthParams{});
        const float scale = 1.0f / float((std::max)(ids.size() - 1, size_t(1)));
        std::vector<float> dOut(w * h * 4, 0.0f);
        for (size_t i = 0; i < w * h; ++i) {
            const float g = clampF(dm.depth[i] * scale, 0.0f, 1.0f);
            dOut[i * 4 + 0] = g; dOut[i * 4 + 1] = g; dOut[i * 4 + 2] = g; dOut[i * 4 + 3] = 1.0f;
        }
        depthPx = std::move(dOut);
    }

    // Apply masks to each selected layer (Background turns into normal Layer 0 first, #5745).
    for (size_t k = 0; k < ids.size(); ++k) {
        const int id = ids[k];
        Layer& l = d.layers[id];
        if (id == 0 && l.name == "Background") l.name = "Layer 0";
        l.hasMask = true;
        l.maskOn = true;
        l.mask.assign(size_t(l.img.w) * size_t(l.img.h), 0);
        for (int ly = 0; ly < l.img.h; ++ly) {
            const int ay = l.y + ly - area.y0;
            if (ay < 0 || size_t(ay) >= h) continue;
            for (int lx = 0; lx < l.img.w; ++lx) {
                const int ax = l.x + lx - area.x0;
                if (ax < 0 || size_t(ax) >= w) continue;
                l.mask[size_t(ly) * size_t(l.img.w) + size_t(lx)] = to8(weights[k][size_t(ay) * w + size_t(ax)]);
            }
        }
    }

    auto buildFloatLayer = [&](const std::string& baseName, const std::vector<float>& px, bool visible) -> Layer {
        Layer l;
        l.name = nextDocLayerName(d, baseName);
        l.visible = visible;
        l.x = area.x0;
        l.y = area.y0;
        l.img = Image(int(w), int(h));
        for (size_t y = 0; y < h; ++y) {
            for (size_t x = 0; x < w; ++x) {
                const size_t i = y * w + x;
                uint8_t* p = l.img.at(int(x), int(y));
                p[0] = to8(px[i * 4 + 0]);
                p[1] = to8(px[i * 4 + 1]);
                p[2] = to8(px[i * 4 + 2]);
                p[3] = to8(px[i * 4 + 3]);
            }
        }
        return l;
    };

    int insertPos = ids.back() + 1;
    out = AutoBlendResult{};
    out.method = opts.method;
    out.layerIndices = ids;
    if (depthPx) {
        Layer dl = buildFloatLayer("Depth", *depthPx, false);
        d.layers.insert(d.layers.begin() + insertPos, std::move(dl));
        out.depthLayer = insertPos;
        d.active = insertPos;
        ++insertPos;
    }
    if (blendedPx) {
        Layer bl = buildFloatLayer("Blended", *blendedPx, true);
        d.layers.insert(d.layers.begin() + insertPos, std::move(bl));
        out.blendedLayer = insertPos;
        d.active = insertPos;
        ++insertPos;
    }
    if (opts.contentAwareFill) {
        // Build composite over `area` to find and fill transparent regions.
        Layer comp;
        if (out.blendedLayer >= 0) {
            comp = d.layers[out.blendedLayer];
        } else {
            comp.x = area.x0;
            comp.y = area.y0;
            comp.img = Image(int(w), int(h));
            for (size_t y = 0; y < h; ++y) {
                for (size_t x = 0; x < w; ++x) {
                    const size_t i = y * w + x;
                    float cr = 0.0f, cg = 0.0f, cb = 0.0f, ca = 0.0f;
                    for (size_t k = 0; k < ids.size(); ++k) {
                        const float a = alpha[k][i] * weights[k][i];
                        if (a <= 0.0f) continue;
                        const float invA = 1.0f - a;
                        cr = imgs[k][i * 4 + 0] * a + cr * invA;
                        cg = imgs[k][i * 4 + 1] * a + cg * invA;
                        cb = imgs[k][i * 4 + 2] * a + cb * invA;
                        ca = a + ca * invA;
                    }
                    uint8_t* p = comp.img.at(int(x), int(y));
                    if (ca > 1e-6f) {
                        p[0] = to8(cr / ca); p[1] = to8(cg / ca); p[2] = to8(cb / ca); p[3] = to8(ca);
                    }
                }
            }
        }
        bool anyHole = false;
        for (size_t i = 0; i < size_t(comp.img.w) * size_t(comp.img.h); ++i) {
            if (comp.img.px[i * 4 + 3] < 254) { anyHole = true; break; }
        }
        if (anyHole) {
            Layer fl = contentAwareFillComposite(comp, area);
            fl.name = nextDocLayerName(d, "Content-Aware Fill");
            d.layers.insert(d.layers.begin() + insertPos, std::move(fl));
            out.fillLayer = insertPos;
            d.active = insertPos;
        }
    }
    d.dirty = true;
    return true;
}

// ---------- File > Automate > Photomerge (after PhotoCraft crates/engine/src/cmd/photo_cmds.rs) ----------

PhotoSource photoSourceFromDoc(const Doc& d, const std::string& name) {
    PhotoSource s;
    s.name = name;
    s.img = Image(d.w, d.h);
    composite(d, s.img, Rect{0, 0, d.w, d.h}, false);
    return s;
}

bool photoSourceFromFile(const std::string& path, PhotoSource& out, std::string& err) {
    Doc d;
    if (!openDoc(path, d, err)) return false;
    size_t slash = path.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    out = photoSourceFromDoc(d, name);
    return true;
}

// after PhotoCraft (crates/algo/src/panorama/blend.rs band_bytes_bound)
size_t bandBytesBound(size_t w, size_t h, size_t ch, size_t levels, size_t canvasW, size_t canvasH) {
    const size_t shift = (std::min)((levels > 0 ? levels - 1 : size_t(0)), size_t(30));
    const size_t align = size_t(1) << shift;
    const size_t margin = satMul(align, 4);
    auto extent = [&](size_t n, size_t canvas) -> size_t {
        const uint64_t v = satAdd(satAdd(uint64_t(n), satMul(uint64_t(margin), 2)), uint64_t(align));
        return size_t((std::max)(uint64_t(1), (std::min)(v, uint64_t(canvas))));
    };
    const uint64_t bytes = satMul(satMul(satMul(uint64_t(extent(w, canvasW)), uint64_t(extent(h, canvasH))), satAdd(uint64_t(ch), 1)), 12);
    return size_t((std::min)(bytes, uint64_t((std::numeric_limits<size_t>::max)())));
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs estimate_photomerge_memory)
std::pair<size_t, size_t> estimatePhotomergeMemory(
    const std::vector<std::pair<size_t, size_t>>& sourceSizes,
    const std::vector<std::pair<size_t, size_t>>& placedSizes,
    size_t cw, size_t ch, size_t cc, size_t bpp, bool blend, bool fill) {
    auto pxSum = [](const std::vector<std::pair<size_t, size_t>>& sz) -> uint64_t {
        uint64_t acc = 0;
        for (const auto& [w, h] : sz) acc = satAdd(acc, satMul(uint64_t(w), uint64_t(h)));
        return acc;
    };
    const uint64_t sources = satMul(pxSum(sourceSizes), uint64_t(bpp));
    const uint64_t roiPx = pxSum(placedSizes);
    const uint64_t warped = satMul(roiPx, uint64_t(bpp));
    if (!blend) {
        return {size_t((std::max)(satAdd(sources, warped), warped)), 0};
    }
    const uint64_t roisWeights = satMul(roiPx, uint64_t((cc + 2) * 4));
    const uint64_t canvasPx = satMul(uint64_t(cw), uint64_t(ch));
    const uint64_t accumulators = satMul(canvasPx, uint64_t((cc + 1) * 4 * 4 / 3));
    const uint64_t blendOut = satMul(canvasPx, uint64_t((cc + 1) * 4));
    const uint64_t outputLayers = satMul(roiPx, uint64_t(bpp + 1));
    const uint64_t compositeBytes = satMul(canvasPx, uint64_t(bpp));
    const uint64_t fillBytes = fill ? satAdd(compositeBytes, 24ULL << 20) : 0;

    const size_t levels = (std::min)(blendLevels(cw, ch), size_t(7));
    uint64_t maxBandCost = 0;
    for (const auto& [pw, ph] : placedSizes) {
        maxBandCost = (std::max)(maxBandCost, uint64_t(bandBytesBound(pw, ph, cc, levels, cw, ch)));
    }
    const uint64_t fixedDuringBands = satAdd(roisWeights, accumulators);
    const uint64_t phases[6] = {
        satAdd(sources, warped),
        satAdd(roisWeights, warped),
        satAdd(fixedDuringBands, maxBandCost),
        satAdd(fixedDuringBands, satMul(canvasPx, uint64_t(cc * 4))),
        satAdd(satAdd(satAdd(roisWeights, blendOut), compositeBytes), outputLayers),
        satAdd(satAdd(outputLayers, compositeBytes), fillBytes),
    };
    uint64_t peak = 0;
    for (uint64_t ph : phases) peak = (std::max)(peak, ph);
    return {size_t(peak), size_t(fixedDuringBands)};
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs photomerge)
bool photomerge(
    const std::vector<PhotoSource>& sources,
    const PhotomergeOpts& opts,
    Doc& outDoc,
    PhotomergeResult& outRes,
    std::string& err) {
    if (sources.size() < 2) {
        err = "Photomerge needs two or more images";
        return false;
    }
    std::vector<Layer> srcLayers;
    srcLayers.reserve(sources.size());
    std::vector<LayerSlice> slices;
    slices.reserve(sources.size());
    std::vector<double> exifFocals;
    for (const auto& s : sources) {
        if (s.img.w <= 0 || s.img.h <= 0) {
            err = "source image \"" + s.name + "\" is empty";
            return false;
        }
        Layer l;
        l.name = s.name;
        l.x = 0; l.y = 0;
        l.img = s.img;
        srcLayers.push_back(std::move(l));
        if (s.focalLength35mm && *s.focalLength35mm > 0.0) exifFocals.push_back(*s.focalLength35mm);
    }
    for (size_t i = 0; i < srcLayers.size(); ++i) {
        slices.push_back(LayerSlice{&srcLayers[i], Rect{0, 0, srcLayers[i].img.w, srcLayers[i].img.h}});
    }

    std::optional<double> focal35;
    if (opts.focalLength35 > 0.0) {
        focal35 = opts.focalLength35;
    } else if (!exifFocals.empty()) {
        std::sort(exifFocals.begin(), exifFocals.end());
        focal35 = exifFocals[exifFocals.size() / 2];
    }

    auto alOpt = registerLayers(slices, opts.layout, std::nullopt, opts.geometricCorrection, focal35);
    if (!alOpt) {
        err = "Photomerge couldn't find enough matching detail between the images";
        return false;
    }
    const Alignment& al = *alOpt;

    std::vector<size_t> placed;
    std::vector<Placement> placements;
    std::vector<std::string> failed;
    for (size_t i = 0; i < sources.size(); ++i) {
        if (i < al.placements.size() && al.placements[i]) {
            placed.push_back(i);
            placements.push_back(*al.placements[i]);
        } else {
            failed.push_back(sources[i].name);
        }
    }
    if (placed.size() < 2) {
        err = "Photomerge couldn't find enough matching detail between the images";
        return false;
    }

    double x0 = (std::numeric_limits<double>::max)();
    double y0 = (std::numeric_limits<double>::max)();
    double x1 = (std::numeric_limits<double>::lowest)();
    double y1 = (std::numeric_limits<double>::lowest)();
    std::vector<std::pair<double, double>> extents;
    extents.reserve(placed.size());
    for (size_t k = 0; k < placed.size(); ++k) {
        const size_t i = placed[k];
        const auto b = placements[k].bounds(double(sources[i].img.w), double(sources[i].img.h));
        extents.push_back({b[2] - b[0], b[3] - b[1]});
        x0 = (std::min)(x0, b[0]);
        y0 = (std::min)(y0, b[1]);
        x1 = (std::max)(x1, b[2]);
        y1 = (std::max)(y1, b[3]);
    }
    const double cwF = std::ceil(x1 - x0);
    const double chF = std::ceil(y1 - y0);
    if (!std::isfinite(cwF) || !std::isfinite(chF) || cwF <= 0.0 || chF <= 0.0 || cwF > 30000.0 || chF > 30000.0 || cwF * chF > 6.0e8) {
        err = "the panorama would be too large; try another layout";
        return false;
    }
    const int cw = int(cwF), ch = int(chF);
    const Rect canvas{0, 0, cw, ch};
    const std::pair<double, double> offset{-std::floor(x0), -std::floor(y0)};

    std::vector<std::pair<size_t, size_t>> sizes, warpedSizes;
    sizes.reserve(placed.size());
    warpedSizes.reserve(placed.size());
    for (size_t k = 0; k < placed.size(); ++k) {
        const size_t i = placed[k];
        sizes.push_back({size_t(sources[i].img.w), size_t(sources[i].img.h)});
        const size_t ww = size_t((std::min)((std::max)(std::ceil(extents[k].first) + 1.0, 0.0), cwF));
        const size_t wh = size_t((std::min)((std::max)(std::ceil(extents[k].second) + 1.0, 0.0), chF));
        warpedSizes.push_back({ww, wh});
    }
    const size_t budget = opts.memoryBudget > 0 ? opts.memoryBudget : (size_t(2) << 30);
    const auto [estNeeded, fixedDuringBands] = estimatePhotomergeMemory(sizes, warpedSizes, size_t(cw), size_t(ch), 3, 4, opts.blend, opts.contentAwareFill);
    (void)fixedDuringBands;
    if (estNeeded > budget) {
        err = "not enough memory for Photomerge: estimated memory exceeds the budget";
        return false;
    }

    std::vector<Layer> warped;
    warped.reserve(placed.size());
    for (size_t k = 0; k < placed.size(); ++k) {
        const size_t i = placed[k];
        const Rect srcRect{0, 0, srcLayers[i].img.w, srcLayers[i].img.h};
        Layer wLayer;
        if (!warpPlacedLayer(srcLayers[i], srcRect, {0.0, 0.0}, placements[k], offset, Interp::Bicubic, nullptr, wLayer, err)) {
            return false;
        }
        warped.push_back(std::move(wLayer));
    }

    Doc doc;
    doc.w = cw;
    doc.h = ch;
    doc.active = 0;

    size_t refPos = 0;
    for (size_t k = 0; k < placed.size(); ++k) {
        if (placed[k] == al.reference) { refPos = k; break; }
    }

    outRes = PhotomergeResult{};
    if (opts.blend) {
        const auto order = seamOrder(warped, refPos);
        BlendGeometry geo;
        geo.placements = &placements;
        geo.sizes = &sizes;
        geo.offset = offset;
        SeamBlendOpts sopt;
        sopt.seamless = true;
        sopt.gains = true;
        sopt.geometry = opts.vignetteRemoval ? &geo : nullptr;
        SeamBlendResult sres;
        if (!seamBlend(warped, canvas, order, sopt, sres, err)) return false;
        for (size_t k = 0; k < sres.layers.size(); ++k) {
            sres.layers[k].name = sources[placed[k]].name;
            doc.layers.push_back(std::move(sres.layers[k]));
        }
        outRes.gains = std::move(sres.gains);
        outRes.vignette = sres.vignette;
        if (opts.contentAwareFill) {
            doc.layers.push_back(contentAwareFillComposite(sres.composite, canvas));
        }
    } else {
        for (size_t k = 0; k < warped.size(); ++k) {
            warped[k].name = sources[placed[k]].name;
            doc.layers.push_back(std::move(warped[k]));
        }
    }
    doc.active = int(doc.layers.size()) - 1;

    size_t maxSide = 1;
    for (const auto& s : sources) maxSide = (std::max)(maxSide, size_t((std::max)(s.img.w, s.img.h)));
    outRes.layout = al.layout;
    outRes.referenceName = sources[al.reference].name;
    outRes.focalLength35 = al.focal / double(maxSide) * 36.0;
    outRes.geometricK1 = al.k1;
    outRes.rms = al.rms;
    outRes.pairs = al.pairs;
    for (size_t i : placed) outRes.placed.push_back(sources[i].name);
    outRes.failed = std::move(failed);
    outRes.width = cw;
    outRes.height = ch;
    outDoc = std::move(doc);
    return true;
}

} // namespace Merge
