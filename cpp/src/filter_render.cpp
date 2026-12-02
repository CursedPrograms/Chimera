// Chimera - Render filters ported from PhotoCraft:
//   - Fibers (crates/algo/src/render.rs fibers)
//   - Lens Flare (crates/algo/src/lens_flare.rs + lens_flare_data.rs)
//   - Lighting Effects (crates/algo/src/render.rs lighting)
//   - Flame, Tree (34 species), Picture Frame (16 styles) (crates/algo/src/render2.rs)
#include "filters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

static const float RN_PI = 3.14159265358979323846f;
static const float RN_TAU = 6.28318530717958647692f;
static const float RN_HALF_PI = 1.57079632679489661923f;
static const float RN_THIRD_PI = 1.04719755119659774615f;
static const float RN_QUARTER_PI = 0.78539816339744830962f;

template <class F> static void rnParallelRows(int h, const F& fn) {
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

// ===========================================================================
// Fibers (crates/algo/src/render.rs value_noise & fibers)
// ===========================================================================

static float rnValueNoise(float x, float y, uint32_t seed) {
    const int ix = (int)std::floor(x), iy = (int)std::floor(y);
    const float tx = x - (float)ix, ty = y - (float)iy;
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sy = ty * ty * (3.0f - 2.0f * ty);
    auto h = [&](int a, int b) { return fxHash01(a, b, 0u, seed); };
    const float top = h(ix, iy) + (h(ix + 1, iy) - h(ix, iy)) * sx;
    const float bot = h(ix, iy + 1) + (h(ix + 1, iy + 1) - h(ix, iy + 1)) * sx;
    return top + (bot - top) * sy;
}

// after PhotoCraft (crates/algo/src/render.rs fibers)
void fxFibers(Work& w, FxBox b, float variance, float strength, uint32_t seed, const uint8_t fg[3], const uint8_t bg[3]) {
    if (w.w <= 0 || w.h <= 0) return;
    const float var = std::clamp(variance, 1.0f, 64.0f);
    const float st = std::clamp(strength, 1.0f, 64.0f);
    const float fx = 0.08f + var / 64.0f * 0.6f;
    const float fy = fx / (2.0f + st * 1.5f) * (0.5f + var / 32.0f);
    const float fgc[3] = {fg[0] / 255.0f, fg[1] / 255.0f, fg[2] / 255.0f};
    const float bgc[3] = {bg[0] / 255.0f, bg[1] / 255.0f, bg[2] / 255.0f};
    const int W = w.w, H = w.h;

    rnParallelRows(H, [&](int y) {
        const float yf = (float)(y - b.y0);
        for (int x = 0; x < W; ++x) {
            const float xf = (float)(x - b.x0);
            float sum = 0.0f, amp = 1.0f, norm = 0.0f;
            float ax = fx, ay = fy;
            for (uint32_t o = 0; o < 4u; ++o) {
                sum += rnValueNoise(xf * ax, yf * ay, seed + o * 977u) * amp;
                norm += amp;
                amp *= 0.55f;
                ax *= 2.0f;
                ay *= 2.0f;
            }
            const float grain = rnValueNoise(xf * 0.9f, yf * fy * 0.25f, seed ^ 0x5bd1u) - 0.5f;
            const float t = std::clamp((sum / norm - 0.5f) * (1.6f + var / 40.0f) + 0.5f + grain * 0.25f, 0.0f, 1.0f);
            float* out = w.at(x, y);
            for (int c = 0; c < 3; ++c) out[c] = fgc[c] + (bgc[c] - fgc[c]) * t;
            out[3] = 1.0f;
        }
    });
}

// ===========================================================================
// Lens Flare (crates/algo/src/lens_flare.rs + lens_flare_data.rs)
// ===========================================================================

#include "lens_flare_data.inc"

static void lfLevels(int lensType, const LfLevel*& ptr, int& count) {
    switch (lensType) {
    case FX_LENS_PRIME35: ptr = LF_PRIME35; count = LF_PRIME35_N; break;
    case FX_LENS_PRIME105: ptr = LF_PRIME105; count = LF_PRIME105_N; break;
    case FX_LENS_MOVIE_PRIME: ptr = LF_MOVIE_PRIME; count = LF_MOVIE_PRIME_N; break;
    case FX_LENS_ZOOM:
    default: ptr = LF_ZOOM; count = LF_ZOOM_N; break;
    }
}

// after PhotoCraft (crates/algo/src/lens_flare.rs profile)
static bool lfProfile(const LfKnot* knots, int n, float d, float out[3]) {
    if (!knots || n <= 0) return false;
    if (d < knots[0].d || d > knots[n - 1].d) return false;
    int lo = 0, hi = n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (knots[mid].d < d) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= n) {
        std::memcpy(out, knots[n - 1].rgb, 12);
        return true;
    }
    if (lo == 0) {
        std::memcpy(out, knots[0].rgb, 12);
        return true;
    }
    const LfKnot& a = knots[lo - 1];
    const LfKnot& b = knots[lo];
    const float span = b.d - a.d;
    const float f = span > 0.0f ? (d - a.d) / span : 0.0f;
    for (int k = 0; k < 3; ++k) out[k] = a.rgb[k] + (b.rgb[k] - a.rgb[k]) * f;
    return true;
}

// after PhotoCraft (crates/algo/src/lens_flare.rs add_level)
static void lfAddLevel(const LfLevel& lv, float weight,
                       float cx, float cy, float ax, float ay, float nx, float ny, float unit,
                       int W, int H, std::vector<float>& light) {
    if (weight <= 0.0f) return;
    auto pt = [&](float t, float perp, float& px, float& py) {
        px = cx + t * ax + perp * unit * nx;
        py = cy + t * ay + perp * unit * ny;
    };
    for (int ri = 0; ri < lv.nRadial; ++ri) {
        const LfRadial& e = lv.radial[ri];
        if (!e.knots || e.nKnots <= 0) continue;
        const float reach = e.knots[e.nKnots - 1].d * unit;
        float px, py;
        pt(e.t, e.perp, px, py);
        const int x0 = std::clamp((int)std::floor(px - reach), 0, W);
        const int x1 = std::clamp((int)std::ceil(px + reach), 0, W);
        const int y0 = std::clamp((int)std::floor(py - reach), 0, H);
        const int y1 = std::clamp((int)std::ceil(py + reach), 0, H);
        float rgb[3];
        for (int y = y0; y < y1; ++y) {
            const float fy = (float)y + 0.5f - py;
            for (int x = x0; x < x1; ++x) {
                const float fx = (float)x + 0.5f - px;
                if (lfProfile(e.knots, e.nKnots, std::hypot(fx, fy) / unit, rgb)) {
                    float* dst = &light[((size_t)y * W + x) * 3];
                    dst[0] += weight * rgb[0];
                    dst[1] += weight * rgb[1];
                    dst[2] += weight * rgb[2];
                }
            }
        }
    }
    for (int si = 0; si < lv.nStreaks; ++si) {
        const LfStreak& s = lv.streaks[si];
        float px, py;
        pt(s.t, s.perp, px, py);
        const float rad = s.angle * RN_PI / 180.0f;
        const float sn = std::sin(rad), cs = std::cos(rad);
        const float half = std::max(1e-3f, s.half);
        const float taper = std::clamp(s.taper, 0.01f, 1.0f);
        const float width = std::max(1e-3f, s.width);
        rnParallelRows(H, [&](int y) {
            const float fy = (float)y + 0.5f - py;
            for (int x = 0; x < W; ++x) {
                const float fx = (float)x + 0.5f - px;
                const float across = (-fx * sn + fy * cs) / unit / width;
                if (!std::isfinite(across) || std::fabs(across) > 4.0f) continue;
                const float along = std::fabs((fx * cs + fy * sn) / unit);
                const float k = weight * (1.0f - fxSmoothstep(half * (1.0f - taper), half, along)) * std::exp(-across * across);
                float* dst = &light[((size_t)y * W + x) * 3];
                dst[0] += k * s.rgb[0];
                dst[1] += k * s.rgb[1];
                dst[2] += k * s.rgb[2];
            }
        });
    }
    for (int ri = 0; ri < lv.nRays; ++ri) {
        const LfRay& r = lv.rays[ri];
        const float rad = r.angle * RN_PI / 180.0f;
        const float sn = std::sin(rad), cs = std::cos(rad);
        const float r0 = r.r0 * unit, r1 = r.r1 * unit;
        const float length = std::max(1e-6f, r1 - r0);
        const float fade = std::max(1e-3f, r.fade);
        const float sx = cx + r0 * cs, sy = cy + r0 * sn;
        const float ex = cx + r1 * cs, ey = cy + r1 * sn;
        if (std::max(sx, ex) < -1.0f || std::min(sx, ex) > (float)W + 1.0f ||
            std::max(sy, ey) < -1.0f || std::min(sy, ey) > (float)H + 1.0f) continue;
        const int steps = std::clamp((int)std::ceil((r1 - r0) / 0.35f), 0, 1000000);
        int lastX = -999999, lastY = -999999;
        for (int i = 0; i < steps; ++i) {
            const float rr = r0 + (float)i * 0.35f;
            const int px = (int)std::floor(cx + rr * cs);
            const int py = (int)std::floor(cy + rr * sn);
            if (px == lastX && py == lastY) continue;
            lastX = px; lastY = py;
            if (px < 0 || py < 0 || px >= W || py >= H) continue;
            const float pos = (rr - r0) / length;
            const float env = weight * std::clamp(std::min(pos, 1.0f - pos) / fade, 0.0f, 1.0f);
            float* dst = &light[((size_t)py * W + px) * 3];
            dst[0] += env * r.rgb[0];
            dst[1] += env * r.rgb[1];
            dst[2] += env * r.rgb[2];
        }
    }
}

// after PhotoCraft (crates/algo/src/lens_flare.rs lens_flare)
void fxLensFlare(Work& w, FxBox b, float brightness, float cxNorm, float cyNorm, int lensType) {
    if (w.w <= 0 || w.h <= 0) return;
    const float bw = (float)std::max(1, b.x1 - b.x0);
    const float bh = (float)std::max(1, b.y1 - b.y0);
    const float cx = (float)b.x0 + cxNorm * bw;
    const float cy = (float)b.y0 + cyNorm * bh;
    const float mx = (float)b.x0 + bw * 0.5f;
    const float my = (float)b.y0 + bh * 0.5f;
    const float ax = mx - cx, ay = my - cy;
    const float len = std::hypot(ax, ay);
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(len)) return;
    const float nx = len > 1e-6f ? (-ay / len) : 0.0f;
    const float ny = len > 1e-6f ? (ax / len) : 1.0f;
    const float unit = std::max(1e-6f, bw / 800.0f);

    const LfLevel* lvs = nullptr;
    int nLvs = 0;
    lfLevels(lensType, lvs, nLvs);
    if (!lvs || nLvs <= 0) return;

    const float br = std::clamp(brightness, 10.0f, 300.0f);
    int idxLo = 0, idxHi = 0;
    float frac = 0.0f;
    if (br <= lvs[0].brightness) {
        idxLo = idxHi = 0; frac = 0.0f;
    } else if (br >= lvs[nLvs - 1].brightness) {
        idxLo = idxHi = nLvs - 1; frac = 0.0f;
    } else {
        int hi = 0;
        while (hi < nLvs && lvs[hi].brightness < br) ++hi;
        idxHi = std::min(hi, nLvs - 1);
        idxLo = std::max(0, idxHi - 1);
        const float span = lvs[idxHi].brightness - lvs[idxLo].brightness;
        frac = span > 0.0f ? (br - lvs[idxLo].brightness) / span : 0.0f;
    }

    const int W = w.w, H = w.h;
    std::vector<float> light((size_t)W * H * 3, 0.0f);
    lfAddLevel(lvs[idxLo], 1.0f - frac, cx, cy, ax, ay, nx, ny, unit, W, H, light);
    if (idxLo != idxHi) {
        lfAddLevel(lvs[idxHi], frac, cx, cy, ax, ay, nx, ny, unit, W, H, light);
    }

    for (size_t i = 0; i < (size_t)W * H; ++i) {
        float* dst = &w.px[i * 4];
        const float* l = &light[i * 3];
        for (int k = 0; k < 3; ++k) {
            const float a = std::isfinite(l[k]) ? std::clamp(l[k], 0.0f, 1.0f) : 0.0f;
            dst[k] = std::clamp(dst[k] + a * std::max(0.0f, 1.0f - dst[k]), 0.0f, 1.0f);
        }
    }
}

// ===========================================================================
// Lighting Effects (crates/algo/src/render.rs lighting)
// ===========================================================================

static inline std::array<float, 3> rnNorm3(float x, float y, float z) {
    const float m = std::max(1e-9f, std::sqrt(x * x + y * y + z * z));
    return {x / m, y / m, z / m};
}
static inline float rnDot3(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// after PhotoCraft (crates/algo/src/render.rs lighting)
void fxLightingEffects(Work& w, FxBox b, const FxLightingSpec& spec) {
    if (w.w <= 0 || w.h <= 0) return;
    const float bw = (float)std::max(1, b.x1 - b.x0);
    const float bh = (float)std::max(1, b.y1 - b.y0);
    const float shortS = std::max(1.0f, std::min(bw, bh));
    const float hscale = std::clamp(spec.height, 0.0f, 100.0f) / 100.0f * 0.06f * shortS;
    const float glossNorm = (std::clamp(spec.gloss, -100.0f, 100.0f) + 100.0f) / 200.0f;
    const float shininess = std::pow(2.0f, 1.0f + glossNorm * 7.0f);
    const float specK = glossNorm * 0.7f;
    const float metal = (std::clamp(spec.metallic, -100.0f, 100.0f) + 100.0f) / 200.0f;
    const float expo = std::pow(2.0f, std::clamp(spec.exposure, -100.0f, 100.0f) / 50.0f);
    const float ambient = std::clamp(spec.ambience, -100.0f, 100.0f) / 100.0f * 0.5f;

    const Work src = w;
    const int W = w.w, H = w.h;
    auto texAt = [&](int x, int y) -> float {
        const int xx = std::clamp(x, std::max(0, b.x0), std::min(W - 1, b.x1 - 1));
        const int yy = std::clamp(y, std::max(0, b.y0), std::min(H - 1, b.y1 - 1));
        const float* p = &src.px[((size_t)yy * W + xx) * 4];
        float v = 0.0f;
        switch (spec.texture) {
        case FX_TEX_RED: v = p[0]; break;
        case FX_TEX_GREEN: v = p[1]; break;
        case FX_TEX_BLUE: v = p[2]; break;
        case FX_TEX_ALPHA: v = p[3]; break;
        case FX_TEX_LUMINANCE: v = fxLuma(p); break;
        default: v = 0.0f; break;
        }
        return spec.whiteIsHigh ? v : (1.0f - v);
    };

    rnParallelRows(H, [&](int y) {
        const float fy = (float)y + 0.5f;
        for (int x = 0; x < W; ++x) {
            const float fx = (float)x + 0.5f;
            std::array<float, 3> nrm = {0.0f, 0.0f, 1.0f};
            if (spec.texture != FX_TEX_NONE && hscale > 0.0f) {
                const float hx = (texAt(x + 1, y) - texAt(x - 1, y)) * 0.5f * hscale;
                const float hy = (texAt(x, y + 1) - texAt(x, y - 1)) * 0.5f * hscale;
                nrm = rnNorm3(-hx, -hy, 1.0f);
            }
            const float* base = &src.px[((size_t)y * W + x) * 4];
            float lit[3] = {ambient, ambient, ambient};
            float spc[3] = {0.0f, 0.0f, 0.0f};
            for (const FxLight& l : spec.lights) {
                const float lx = (float)b.x0 + l.x * bw;
                const float ly = (float)b.y0 + l.y * bh;
                const float lz = std::clamp(l.z, 0.0f, 10.0f) * shortS;
                std::array<float, 3> ldir = {0.0f, 0.0f, 1.0f};
                float atten = 0.0f;
                if (l.kind == FX_LIGHT_INFINITE) {
                    const float ar = l.angle * RN_PI / 180.0f;
                    const float er = std::clamp(l.elevation, 0.0f, 90.0f) * RN_PI / 180.0f;
                    ldir = rnNorm3(std::cos(ar) * std::cos(er), -std::sin(ar) * std::cos(er), std::sin(er));
                    atten = 1.0f;
                } else if (l.kind == FX_LIGHT_POINT) {
                    const float vx = lx - fx, vy = ly - fy, vz = lz;
                    const float dist = std::sqrt(vx * vx + vy * vy);
                    const float reach = std::max(1.0f, std::clamp(l.radius, 0.01f, 10.0f) * shortS);
                    ldir = rnNorm3(vx, vy, vz);
                    const float f = std::clamp(1.0f - dist / reach, 0.0f, 1.0f);
                    atten = f * f;
                } else { // FX_LIGHT_SPOT
                    const float vx = lx - fx, vy = ly - fy, vz = lz;
                    ldir = rnNorm3(vx, vy, vz);
                    const float tx = (float)b.x0 + l.targetX * bw;
                    const float ty = (float)b.y0 + l.targetY * bh;
                    const auto axis = rnNorm3(tx - lx, ty - ly, -lz);
                    const float cosang = -rnDot3(ldir, axis);
                    const float cone = std::clamp(l.cone, 1.0f, 89.0f);
                    const float outer = std::cos(cone * RN_PI / 180.0f);
                    const float inner = std::cos(cone * (std::clamp(l.hotspot, 0.0f, 100.0f) / 100.0f) * RN_PI / 180.0f);
                    atten = fxSmoothstep(outer, std::max(inner, outer + 1e-4f), cosang);
                }
                if (atten <= 0.0f) continue;
                const float inten = std::clamp(l.intensity, -100.0f, 100.0f) / 50.0f * atten;
                const float ndl = std::max(0.0f, rnDot3(nrm, ldir));
                const auto hv = rnNorm3(ldir[0], ldir[1], ldir[2] + 1.0f);
                const float s = std::pow(std::max(0.0f, rnDot3(nrm, hv)), shininess) * specK;
                for (int k = 0; k < 3; ++k) {
                    lit[k] += ndl * inten * l.color[k];
                    const float sc = l.color[k] * (1.0f - metal) + base[k] * metal;
                    spc[k] += s * std::max(0.0f, inten) * sc;
                }
            }
            float* out = w.at(x, y);
            for (int k = 0; k < 3; ++k) {
                out[k] = std::clamp((base[k] * lit[k] + spc[k]) * expo, 0.0f, 1.0f);
            }
            out[3] = base[3];
        }
    });
}

// ===========================================================================
// Primitives & Compositor (crates/algo/src/render2.rs)
// ===========================================================================

namespace {

enum PrimBlend { PB_NORMAL = 0, PB_ADD = 1, PB_LIGHTEN = 2 };

struct Prim {
    bool isCapsule = true;
    float ax = 0, ay = 0, bx = 0, by = 0, ra = 1, rb = 1; // capsule: (ax,ay)->(bx,by), ra..rb; ellipse: c=(ax,ay), rx=bx, ry=by, angle=ra
    float c0[4] = {1, 1, 1, 1};
    float c1[4] = {1, 1, 1, 1};
    float soft = 1.0f;
    int blend = PB_NORMAL;

    static Prim capsule(float ax, float ay, float bx, float by, float ra, float rb, const float c0[4], const float c1[4]) {
        Prim p;
        p.isCapsule = true; p.ax = ax; p.ay = ay; p.bx = bx; p.by = by; p.ra = ra; p.rb = rb;
        std::memcpy(p.c0, c0, 16); std::memcpy(p.c1, c1, 16);
        return p;
    }
    static Prim ellipse(float cx, float cy, float rx, float ry, float ang, const float c0[4], const float c1[4]) {
        Prim p;
        p.isCapsule = false; p.ax = cx; p.ay = cy; p.bx = rx; p.by = ry; p.ra = ang;
        std::memcpy(p.c0, c0, 16); std::memcpy(p.c1, c1, 16);
        return p;
    }
    static Prim disc(float cx, float cy, float r, const float col[4]) {
        return ellipse(cx, cy, r, r, 0.0f, col, col);
    }

    FxBox bounds() const {
        const float s = std::max(1.0f, soft) + 1.0f;
        float x0, y0, x1, y1;
        if (isCapsule) {
            const float r = std::max(ra, rb) + s;
            x0 = std::min(ax, bx) - r; y0 = std::min(ay, by) - r;
            x1 = std::max(ax, bx) + r; y1 = std::max(ay, by) + r;
        } else {
            const float sn = std::sin(ra), cs = std::cos(ra);
            const float ex = std::sqrt((bx * cs) * (bx * cs) + (by * sn) * (by * sn)) + s;
            const float ey = std::sqrt((bx * sn) * (bx * sn) + (by * cs) * (by * cs)) + s;
            x0 = ax - ex; y0 = ay - ey; x1 = ax + ex; y1 = ay + ey;
        }
        if (!(std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) && std::isfinite(y1))) return {0, 0, 0, 0};
        auto cl = [](float v) { return (int)std::clamp(v, -1e8f, 1e8f); };
        return {cl(std::floor(x0)), cl(std::floor(y0)), cl(std::ceil(x1)), cl(std::ceil(y1))};
    }

    inline void eval(float x, float y, float& cov, float& ct) const {
        const float sf = std::max(1.0f, soft);
        if (isCapsule) {
            const float dx = bx - ax, dy = by - ay;
            const float l2 = dx * dx + dy * dy;
            const float t = l2 > 1e-9f ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l2, 0.0f, 1.0f) : 0.0f;
            const float px = ax + dx * t - x, py = ay + dy * t - y;
            const float d = std::sqrt(px * px + py * py);
            const float r = ra + (rb - ra) * t;
            const float thin = std::clamp(2.0f * r, 0.0f, 1.0f);
            cov = std::clamp((std::max(0.5f, r) - d) / sf + 0.5f, 0.0f, 1.0f) * thin;
            ct = t;
        } else {
            const float sn = std::sin(ra), cs = std::cos(ra);
            const float dx = x - ax, dy = y - ay;
            const float u = dx * cs + dy * sn, v = -dx * sn + dy * cs;
            const float rx = std::max(0.05f, bx), ry = std::max(0.05f, by);
            const float e = std::sqrt((u / rx) * (u / rx) + (v / ry) * (v / ry));
            const float edge = (1.0f - e) * std::min(rx, ry);
            const float thin = std::clamp(2.0f * std::min(rx, ry), 0.0f, 1.0f);
            cov = std::clamp(edge / sf + 0.5f, 0.0f, 1.0f) * thin;
            ct = std::min(1.0f, e);
        }
    }
};

// Composite primitives over `w` inside `clip` (tiled in 128px bins).
// after PhotoCraft (crates/algo/src/render2.rs composite & raster_tile)
static void compositePrims(Work& w, const std::vector<Prim>& prims, FxBox clip) {
    if (prims.empty() || w.w <= 0 || w.h <= 0) return;
    clip.x0 = std::max(0, clip.x0); clip.y0 = std::max(0, clip.y0);
    clip.x1 = std::min(w.w, clip.x1); clip.y1 = std::min(w.h, clip.y1);
    if (clip.x1 <= clip.x0 || clip.y1 <= clip.y0) return;

    static const int CTILE = 128;
    const int tx0 = clip.x0 / CTILE, ty0 = clip.y0 / CTILE;
    const int tx1 = (clip.x1 - 1) / CTILE, ty1 = (clip.y1 - 1) / CTILE;
    const int nx = tx1 - tx0 + 1, ny = ty1 - ty0 + 1;
    std::vector<std::vector<uint32_t>> bins((size_t)nx * ny);
    for (size_t k = 0; k < prims.size(); ++k) {
        FxBox pb = prims[k].bounds();
        pb.x0 = std::max(pb.x0, clip.x0); pb.y0 = std::max(pb.y0, clip.y0);
        pb.x1 = std::min(pb.x1, clip.x1); pb.y1 = std::min(pb.y1, clip.y1);
        if (pb.x1 <= pb.x0 || pb.y1 <= pb.y0) continue;
        const int bx0 = pb.x0 / CTILE, by0 = pb.y0 / CTILE;
        const int bx1 = (pb.x1 - 1) / CTILE, by1 = (pb.y1 - 1) / CTILE;
        for (int ty = by0; ty <= by1; ++ty)
            for (int tx = bx0; tx <= bx1; ++tx)
                bins[(size_t)(ty - ty0) * nx + (tx - tx0)].push_back((uint32_t)k);
    }

    rnParallelRows(ny, [&](int rty) {
        const int ty = ty0 + rty;
        for (int rtx = 0; rtx < nx; ++rtx) {
            const auto& bin = bins[(size_t)rty * nx + rtx];
            if (bin.empty()) continue;
            const int tx = tx0 + rtx;
            const FxBox t{std::max(clip.x0, tx * CTILE), std::max(clip.y0, ty * CTILE),
                          std::min(clip.x1, (tx + 1) * CTILE), std::min(clip.y1, (ty + 1) * CTILE)};
            const int tw = t.x1 - t.x0, th = t.y1 - t.y0;
            std::vector<float> buf((size_t)tw * th * 4, 0.0f);
            for (uint32_t idx : bin) {
                const Prim& p = prims[idx];
                FxBox r = p.bounds();
                r.x0 = std::max(r.x0, t.x0); r.y0 = std::max(r.y0, t.y0);
                r.x1 = std::min(r.x1, t.x1); r.y1 = std::min(r.y1, t.y1);
                if (r.x1 <= r.x0 || r.y1 <= r.y0) continue;
                for (int y = r.y0; y < r.y1; ++y) {
                    const size_t row = (size_t)(y - t.y0) * tw;
                    for (int x = r.x0; x < r.x1; ++x) {
                        float cov, ct;
                        p.eval((float)x + 0.5f, (float)y + 0.5f, cov, ct);
                        if (cov <= 0.0f) continue;
                        float c[4];
                        for (int k = 0; k < 4; ++k) c[k] = p.c0[k] + (p.c1[k] - p.c0[k]) * ct;
                        const float a = std::clamp(c[3] * cov, 0.0f, 1.0f);
                        if (a <= 0.0f) continue;
                        float* d = &buf[(row + (size_t)(x - t.x0)) * 4];
                        if (p.blend == PB_ADD) {
                            d[0] += c[0] * a; d[1] += c[1] * a; d[2] += c[2] * a;
                            d[3] += a * (1.0f - d[3]);
                        } else if (p.blend == PB_LIGHTEN) {
                            d[0] = std::max(d[0], c[0] * a);
                            d[1] = std::max(d[1], c[1] * a);
                            d[2] = std::max(d[2], c[2] * a);
                            d[3] = std::max(d[3], a);
                        } else {
                            const float k = 1.0f - a;
                            d[0] = c[0] * a + d[0] * k;
                            d[1] = c[1] * a + d[1] * k;
                            d[2] = c[2] * a + d[2] * k;
                            d[3] = a + d[3] * k;
                        }
                    }
                }
            }
            for (int y = t.y0; y < t.y1; ++y) {
                for (int x = t.x0; x < t.x1; ++x) {
                    const float* s = &buf[((size_t)(y - t.y0) * tw + (x - t.x0)) * 4];
                    const float sa = std::clamp(s[3], 0.0f, 1.0f);
                    if (sa <= 0.0f) continue;
                    const float inv = 1.0f / std::max(1e-6f, s[3]);
                    const float sc[3] = {std::clamp(s[0] * inv, 0.0f, 1.0f),
                                         std::clamp(s[1] * inv, 0.0f, 1.0f),
                                         std::clamp(s[2] * inv, 0.0f, 1.0f)};
                    float* d = w.at(x, y);
                    const float da = d[3];
                    const float oa = sa + da * (1.0f - sa);
                    if (oa > 1e-7f) {
                        for (int k = 0; k < 3; ++k) d[k] = (sc[k] * sa + d[k] * da * (1.0f - sa)) / oa;
                    }
                    d[3] = std::clamp(oa, 0.0f, 1.0f);
                }
            }
        }
    });
}

// SplitMix64 PRNG after PhotoCraft (crates/algo/src/render2.rs Rng)
struct RnRng {
    uint64_t state;
    RnRng(uint32_t seed, uint64_t salt) {
        state = ((uint64_t)seed << 32) ^ (salt * 0x9E3779B97F4A7C15ull) ^ 0x2545F4914F6CDD1Dull;
    }
    explicit RnRng(uint64_t raw) : state(raw) {}
    uint64_t nextU64() {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float f() { return (float)(nextU64() >> 40) / (float)(1ull << 24); }
    float range(float a, float b) { return a + (b - a) * f(); }
    float sym() { return f() * 2.0f - 1.0f; }
};

static float rnNoise1(float x, uint64_t seed) {
    auto h = [&](int64_t i) {
        RnRng r((uint64_t)i * 0xD6E8FEB86659FD93ull ^ seed);
        return r.sym();
    };
    const float fl = std::floor(x);
    const float f = x - fl;
    const int64_t i = (int64_t)fl;
    const float t = f * f * (3.0f - 2.0f * f);
    return h(i) + (h(i + 1) - h(i)) * t;
}

static float rnFbm1(float x, uint64_t seed) {
    return (rnNoise1(x, seed) + 0.5f * rnNoise1(x * 2.13f + 7.1f, seed ^ 0xA5A5ull)) / 1.5f;
}

struct Spine {
    std::vector<std::pair<float, float>> pts;
    std::vector<float> cum;
    explicit Spine(std::vector<std::pair<float, float>> p) : pts(std::move(p)) {
        cum.push_back(0.0f);
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            cum.push_back(cum.back() + std::hypot(pts[i + 1].first - pts[i].first, pts[i + 1].second - pts[i].second));
        }
    }
    float len() const { return cum.empty() ? 0.0f : cum.back(); }
    void at(float s, float& px, float& py, float& dx, float& dy) const {
        const size_t n = pts.size();
        if (n == 0) { px = py = 0; dx = 1; dy = 0; return; }
        if (n == 1) { px = pts[0].first; py = pts[0].second; dx = 0; dy = -1; return; }
        s = std::clamp(s, 0.0f, len());
        size_t k = (size_t)(std::upper_bound(cum.begin(), cum.end(), s) - cum.begin());
        if (k > 0) --k;
        k = std::min(k, n - 2);
        const float seg = std::max(1e-6f, cum[k + 1] - cum[k]);
        const float t = std::clamp((s - cum[k]) / seg, 0.0f, 1.0f);
        const float vx = pts[k + 1].first - pts[k].first;
        const float vy = pts[k + 1].second - pts[k].second;
        const float l = std::max(1e-6f, std::hypot(vx, vy));
        px = pts[k].first + vx * t;
        py = pts[k].second + vy * t;
        dx = vx / l;
        dy = vy / l;
    }
};

// ===========================================================================
// Flame (crates/algo/src/render2.rs flame, draw_flame, flame_colour)
// ===========================================================================

static void flameColour(float t, bool useCustom, const float custom[4], float out[4]) {
    const float a = std::pow(std::max(0.0f, 1.0f - t), 0.7f) * 0.9f + 0.1f * (1.0f - t);
    const float k = std::clamp(t, 0.0f, 1.0f);
    if (useCustom) {
        const float core[3] = {custom[0] * 0.4f + 0.6f, custom[1] * 0.4f + 0.6f, custom[2] * 0.4f + 0.6f};
        const float rim[3] = {custom[0] * 0.6f, custom[1] * 0.6f, custom[2] * 0.6f};
        if (k < 0.35f) {
            const float u = k / 0.35f;
            for (int c = 0; c < 3; ++c) out[c] = core[c] + (custom[c] - core[c]) * u;
        } else {
            const float u = (k - 0.35f) / 0.65f;
            for (int c = 0; c < 3; ++c) out[c] = custom[c] + (rim[c] - custom[c]) * u;
        }
        out[3] = a * custom[3];
    } else {
        static const float pos[5] = {0.0f, 0.2f, 0.45f, 0.75f, 1.0f};
        static const float col[5][3] = {
            {1.0f, 0.98f, 0.85f}, {1.0f, 0.86f, 0.35f}, {1.0f, 0.55f, 0.08f},
            {0.9f, 0.25f, 0.02f}, {0.6f, 0.08f, 0.0f}
        };
        std::memcpy(out, col[4], 12);
        for (int i = 0; i < 4; ++i) {
            if (k <= pos[i + 1]) {
                const float u = (k - pos[i]) / (pos[i + 1] - pos[i]);
                for (int c = 0; c < 3; ++c) out[c] = col[i][c] + (col[i + 1][c] - col[i][c]) * u;
                break;
            }
        }
        out[3] = a;
    }
}

static void drawFlame(std::vector<Prim>& out, const Spine& spine, float width, const FxFlameSpec& spec, RnRng& rng) {
    const float len = spine.len();
    if (len < 1.0f) return;
    const int lines = (int)std::lround(std::clamp(spec.flameLines, 1.0f, 100.0f) * 0.6f + 3.0f);
    static const int qSegs[5] = {6, 10, 16, 24, 36};
    const int segs = std::min(160, std::max(qSegs[std::clamp(spec.quality, 0, 4)], (int)(len / 12.0f)));
    float turb = std::clamp(spec.turbulent, 0.0f, 100.0f) / 100.0f;
    float jag = std::clamp(spec.jag, 0.0f, 100.0f) / 100.0f;
    if (spec.flameStyle == 1) { turb = std::min(2.0f, turb * 1.8f + 0.2f); jag = std::min(2.0f, jag * 1.8f + 0.15f); }
    else if (spec.flameStyle == 2) { turb *= 0.35f; jag *= 0.35f; }
    const int shape = spec.randomizeShapes ? (int)(rng.nextU64() % 5) : spec.flameShape;
    const float opacity = std::clamp(spec.opacity, 0.0f, 100.0f) / 100.0f;
    const float half = std::max(1.0f, width) * 0.5f;
    const uint64_t seed = rng.nextU64();
    auto sway = [&](float u) { return turb * half * 1.6f * rnFbm1(u * 1.7f, seed ^ 0x5A5Aull) * std::pow(u, 1.4f); };

    for (int k = 0; k < 6; ++k) {
        const float u = (float)k / 6.0f * 0.75f + 0.05f;
        float px, py, dx, dy;
        spine.at(u * len, px, py, dx, dy);
        const float o = sway(u);
        float c[4]; flameColour(u, spec.useCustomColor, spec.customColor, c);
        const float r = half * (1.25f - u) + 2.0f;
        const float c0[4] = {c[0], c[1], c[2], 0.16f * opacity};
        const float c1[4] = {c[0], c[1] * 0.6f, c[2] * 0.3f, 0.0f};
        Prim pr = Prim::ellipse(px - dy * o, py + dx * o, r, r * 1.2f, std::atan2(dy, dx), c0, c1);
        pr.soft = std::max(2.0f, r);
        pr.blend = PB_ADD;
        out.push_back(pr);
    }

    const float lineR = std::clamp(half / (float)lines * 2.2f, 0.8f, 10.0f);
    for (int li = 0; li < lines; ++li) {
        const float lane = lines == 1 ? 0.0f : ((float)li / (float)(lines - 1) * 2.0f - 1.0f);
        const uint64_t lseed = seed ^ ((uint64_t)li * 0x517CC1B727220Aull);
        const float start = (std::clamp(spec.bottomAlignment, 0.0f, 100.0f) / 100.0f) * rng.f() * 0.4f;
        const float reach = (1.0f - 0.55f * std::pow(std::fabs(lane), 1.5f)) * rng.range(0.7f, 1.0f);
        const float end = std::clamp(start + reach * (1.0f - start), start + 0.05f, 1.0f);
        const float lr = lineR * rng.range(0.6f, 1.3f);
        bool hasPrev = false;
        float qx = 0, qy = 0, rq = 0, uq = 0;
        for (int k = 0; k <= segs; ++k) {
            const float u = start + (end - start) * (float)k / (float)segs;
            const float s = u * len;
            float px, py, dx, dy;
            spine.at(s, px, py, dx, dy);
            const float nx = -dy, ny = dx;
            float spread = 1.0f - 0.6f * u;
            if (shape == 1) spread = 1.0f - u;
            else if (shape == 2) spread = 1.0f + u;
            else if (shape == 3) spread = std::sin(RN_PI * (0.15f + 0.85f * u)) * 1.3f;
            else if (shape == 4) spread = (1.0f - u) * (1.0f - u);
            const float flick = turb * half * 0.5f * rnFbm1(s / (len * 0.2f + 6.0f) + (float)li * 0.37f, lseed) * u
                              + jag * half * 0.25f * rnNoise1(s / 5.0f, lseed ^ 0x77ull) * u;
            const float off = lane * half * spread + sway(u) + flick;
            const float x = px + nx * off, y = py + ny * off;
            const float r = lr * (1.0f - u * 0.75f);
            const float fadeT = std::clamp((u - start) / std::max(1e-3f, end - start), 0.0f, 1.0f);
            if (hasPrev) {
                float c0[4], c1[4];
                flameColour(uq, spec.useCustomColor, spec.customColor, c0);
                flameColour(u, spec.useCustomColor, spec.customColor, c1);
                const float f0 = opacity * (1.0f - fadeT * fadeT * fadeT) * std::sqrt(std::clamp((uq - start) / 0.08f, 0.0f, 1.0f));
                const float f1 = opacity * (1.0f - fadeT * fadeT * fadeT) * std::sqrt(std::clamp((u - start) / 0.08f, 0.0f, 1.0f));
                c0[3] *= f0; c1[3] *= f1;
                Prim pr = Prim::capsule(qx, qy, x, y, rq, r, c0, c1);
                pr.soft = 1.0f + lr * 0.6f;
                pr.blend = PB_LIGHTEN;
                out.push_back(pr);
            }
            qx = x; qy = y; rq = r; uq = u; hasPrev = true;
        }
    }
}

// ===========================================================================
// Tree (34 species, crates/algo/src/render2.rs tree)
// ===========================================================================

enum LeafKind { LF_NONE, LF_ROUND, LF_OVAL, LF_NEEDLE, LF_HEART, LF_BLOSSOM, LF_LONG, LF_FROND };
enum HabitKind { HB_BRANCHING, HB_CONIFER, HB_PALM, HB_BAMBOO };

struct TreeKind {
    const char* name;
    HabitKind habit;
    int levels, children;
    float spread, ratio, trunk, droop, wiggle, thick;
    LeafKind leaf;
    float leafCol[3];
    float bark[3];
    bool hasAccent;
    float accent[3];
};

static const TreeKind TREE_KINDS[34] = {
    {"Oak", HB_BRANCHING, 5, 3, 38, 0.72f, 0.35f, 0.05f, 0.35f, 0.035f, LF_ROUND, {0.24f,0.52f,0.16f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Maple", HB_BRANCHING, 5, 3, 34, 0.74f, 0.32f, 0.0f, 0.25f, 0.03f, LF_HEART, {0.3f,0.55f,0.15f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Pine", HB_CONIFER, 3, 2, 70, 0.5f, 0.15f, 0.25f, 0.1f, 0.025f, LF_NEEDLE, {0.12f,0.36f,0.14f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Palm", HB_PALM, 1, 9, 0, 0, 0.85f, 0.0f, 0.15f, 0.022f, LF_FROND, {0.25f,0.5f,0.18f}, {0.55f,0.45f,0.32f}, false, {}},
    {"Birch", HB_BRANCHING, 5, 2, 28, 0.75f, 0.4f, 0.1f, 0.3f, 0.02f, LF_OVAL, {0.45f,0.65f,0.2f}, {0.88f,0.86f,0.82f}, false, {}},
    {"Weeping Willow", HB_BRANCHING, 5, 3, 40, 0.78f, 0.3f, 0.9f, 0.2f, 0.035f, LF_LONG, {0.45f,0.62f,0.22f}, {0.45f,0.42f,0.38f}, false, {}},
    {"Cherry Blossom", HB_BRANCHING, 5, 3, 42, 0.7f, 0.3f, 0.0f, 0.45f, 0.03f, LF_BLOSSOM, {0.98f,0.75f,0.82f}, {0.3f,0.2f,0.17f}, false, {}},
    {"Bamboo", HB_BAMBOO, 1, 5, 6, 0, 1.0f, 0.0f, 0.05f, 0.012f, LF_LONG, {0.35f,0.6f,0.2f}, {0.55f,0.65f,0.3f}, false, {}},
    {"Cypress", HB_BRANCHING, 5, 3, 10, 0.8f, 0.1f, -0.1f, 0.1f, 0.02f, LF_NEEDLE, {0.12f,0.36f,0.14f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Baobab", HB_BRANCHING, 3, 4, 50, 0.55f, 0.65f, 0.0f, 0.3f, 0.09f, LF_ROUND, {0.35f,0.55f,0.2f}, {0.55f,0.47f,0.4f}, false, {}},
    {"Ginkgo", HB_BRANCHING, 4, 3, 30, 0.72f, 0.35f, 0.0f, 0.2f, 0.025f, LF_HEART, {0.75f,0.75f,0.2f}, {0.45f,0.42f,0.38f}, false, {}},
    {"Spruce", HB_CONIFER, 3, 2, 80, 0.45f, 0.1f, 0.45f, 0.08f, 0.025f, LF_NEEDLE, {0.1f,0.3f,0.2f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Bare Winter Tree", HB_BRANCHING, 6, 2, 34, 0.74f, 0.3f, 0.05f, 0.35f, 0.03f, LF_NONE, {0.24f,0.52f,0.16f}, {0.3f,0.25f,0.22f}, false, {}},
    {"Apple", HB_BRANCHING, 5, 3, 46, 0.68f, 0.3f, 0.1f, 0.4f, 0.03f, LF_ROUND, {0.24f,0.52f,0.16f}, {0.36f,0.25f,0.16f}, true, {0.85f,0.1f,0.1f}},
    {"Acacia", HB_BRANCHING, 4, 3, 55, 0.75f, 0.45f, -0.25f, 0.25f, 0.03f, LF_ROUND, {0.35f,0.5f,0.18f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Poplar", HB_BRANCHING, 5, 3, 12, 0.8f, 0.15f, -0.15f, 0.1f, 0.025f, LF_OVAL, {0.3f,0.55f,0.15f}, {0.45f,0.42f,0.38f}, false, {}},
    {"Elm", HB_BRANCHING, 5, 2, 24, 0.8f, 0.3f, 0.15f, 0.25f, 0.032f, LF_OVAL, {0.24f,0.52f,0.16f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Magnolia", HB_BRANCHING, 4, 3, 40, 0.7f, 0.3f, 0.0f, 0.3f, 0.03f, LF_BLOSSOM, {0.98f,0.9f,0.92f}, {0.35f,0.28f,0.25f}, true, {0.85f,0.5f,0.65f}},
    {"Banana", HB_PALM, 1, 7, 0, 0, 0.6f, 0.0f, 0.05f, 0.04f, LF_FROND, {0.45f,0.7f,0.2f}, {0.5f,0.6f,0.3f}, false, {}},
    {"Bonsai", HB_BRANCHING, 4, 3, 60, 0.6f, 0.45f, 0.2f, 0.7f, 0.05f, LF_ROUND, {0.12f,0.36f,0.14f}, {0.4f,0.3f,0.22f}, false, {}},
    {"Jacaranda", HB_BRANCHING, 5, 3, 44, 0.72f, 0.3f, 0.0f, 0.35f, 0.03f, LF_BLOSSOM, {0.6f,0.45f,0.85f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Autumn Maple", HB_BRANCHING, 5, 3, 34, 0.74f, 0.32f, 0.0f, 0.25f, 0.03f, LF_HEART, {0.85f,0.3f,0.1f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Golden Autumn", HB_BRANCHING, 5, 3, 36, 0.72f, 0.33f, 0.05f, 0.3f, 0.03f, LF_ROUND, {0.9f,0.7f,0.15f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Olive", HB_BRANCHING, 4, 3, 48, 0.68f, 0.35f, 0.1f, 0.6f, 0.04f, LF_LONG, {0.5f,0.58f,0.42f}, {0.45f,0.42f,0.38f}, true, {0.25f,0.28f,0.12f}},
    {"Fir", HB_CONIFER, 3, 2, 75, 0.5f, 0.12f, 0.15f, 0.05f, 0.025f, LF_NEEDLE, {0.12f,0.38f,0.22f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Cedar", HB_CONIFER, 3, 3, 88, 0.6f, 0.2f, 0.0f, 0.15f, 0.03f, LF_NEEDLE, {0.2f,0.4f,0.25f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Lemon", HB_BRANCHING, 4, 3, 45, 0.68f, 0.3f, 0.05f, 0.35f, 0.03f, LF_OVAL, {0.12f,0.36f,0.14f}, {0.36f,0.25f,0.16f}, true, {0.98f,0.88f,0.15f}},
    {"Wisteria", HB_BRANCHING, 5, 3, 45, 0.72f, 0.3f, 0.7f, 0.3f, 0.03f, LF_BLOSSOM, {0.7f,0.55f,0.9f}, {0.35f,0.3f,0.27f}, false, {}},
    {"Young Sapling", HB_BRANCHING, 3, 2, 30, 0.7f, 0.45f, 0.0f, 0.2f, 0.015f, LF_OVAL, {0.4f,0.7f,0.2f}, {0.45f,0.35f,0.22f}, false, {}},
    {"Dead Tree", HB_BRANCHING, 5, 2, 45, 0.68f, 0.4f, 0.1f, 0.8f, 0.035f, LF_NONE, {0.24f,0.52f,0.16f}, {0.32f,0.29f,0.26f}, false, {}},
    {"Coconut Palm", HB_PALM, 1, 11, 0, 0, 0.88f, 0.0f, 0.35f, 0.018f, LF_FROND, {0.3f,0.55f,0.15f}, {0.6f,0.5f,0.36f}, true, {0.4f,0.3f,0.15f}},
    {"Shrub", HB_BRANCHING, 4, 4, 55, 0.7f, 0.05f, 0.0f, 0.35f, 0.02f, LF_ROUND, {0.24f,0.52f,0.16f}, {0.36f,0.25f,0.16f}, false, {}},
    {"Plum Blossom", HB_BRANCHING, 5, 2, 48, 0.7f, 0.3f, 0.1f, 0.6f, 0.03f, LF_BLOSSOM, {0.95f,0.6f,0.7f}, {0.25f,0.18f,0.15f}, false, {}},
    {"Cloud Pine", HB_BRANCHING, 4, 3, 70, 0.65f, 0.35f, 0.2f, 0.5f, 0.035f, LF_NEEDLE, {0.15f,0.4f,0.2f}, {0.35f,0.27f,0.2f}, false, {}},
};

static inline void rnShade(const float c[3], float k, float out[4]) {
    out[0] = std::clamp(c[0] * k, 0.0f, 1.0f);
    out[1] = std::clamp(c[1] * k, 0.0f, 1.0f);
    out[2] = std::clamp(c[2] * k, 0.0f, 1.0f);
    out[3] = 1.0f;
}

struct TreeBuilder {
    const TreeKind* kind;
    const FxTreeSpec* spec;
    RnRng rng;
    std::vector<Prim> branches;
    std::vector<std::pair<float, Prim>> leaves;
    float bark[3], leaf[3];
    float lightX, lightY, centreX, centreY, leafPx;

    float lightAt(float px, float py) {
        if (spec->flatShading) return 1.0f;
        const float dx = px - centreX, dy = py - centreY;
        const float l = std::max(1.0f, std::hypot(dx, dy));
        return 0.78f + 0.32f * ((dx * lightX + dy * lightY) / l) + 0.12f * rng.sym();
    }

    void addLeaf(float px, float py, float dir) {
        if (kind->leaf == LF_NONE) return;
        const float s = leafPx * rng.range(0.7f, 1.2f);
        const float ang = dir + rng.sym() * 1.2f;
        const float k = lightAt(px, py);
        float c0[4], c1[4];
        if (kind->leaf == LF_NEEDLE) {
            for (int j = 0; j < 7; ++j) {
                const float a = ang + ((float)j / 6.0f - 0.5f) * 2.4f + rng.sym() * 0.15f;
                const float l = s * rng.range(1.1f, 1.7f);
                const float kk = k + 0.1f * rng.sym();
                rnShade(leaf, kk * 0.85f, c0); rnShade(leaf, kk * 1.1f, c1);
                leaves.push_back({kk, Prim::capsule(px, py, px + std::cos(a) * l, py + std::sin(a) * l,
                                                    std::max(0.45f, s * 0.1f), std::max(0.3f, s * 0.05f), c0, c1)});
            }
            return;
        }
        Prim pr;
        if (kind->leaf == LF_ROUND) { rnShade(leaf, k * 1.1f, c0); rnShade(leaf, k * 0.8f, c1); pr = Prim::ellipse(px, py, s, s * 0.85f, ang, c0, c1); }
        else if (kind->leaf == LF_OVAL) { rnShade(leaf, k * 1.1f, c0); rnShade(leaf, k * 0.8f, c1); pr = Prim::ellipse(px, py, s * 1.2f, s * 0.55f, ang, c0, c1); }
        else if (kind->leaf == LF_LONG) { rnShade(leaf, k * 1.1f, c0); rnShade(leaf, k * 0.8f, c1); pr = Prim::ellipse(px, py, s * 1.6f, s * 0.28f, ang, c0, c1); }
        else if (kind->leaf == LF_HEART) { rnShade(leaf, k * 1.1f, c0); rnShade(leaf, k * 0.75f, c1); pr = Prim::ellipse(px, py, s * 0.9f, s * 1.1f, ang, c0, c1); }
        else if (kind->leaf == LF_BLOSSOM) { rnShade(leaf, k * 1.08f, c0); rnShade(leaf, k * 0.85f, c1); pr = Prim::ellipse(px, py, s * 0.75f, s * 0.75f, 0.0f, c0, c1); }
        else { rnShade(leaf, k, c0); rnShade(leaf, k * 0.8f, c1); pr = Prim::ellipse(px, py, s * 1.6f, s * 0.3f, ang, c0, c1); }
        leaves.push_back({k + rng.f() * 0.05f, pr});
        if (kind->hasAccent && rng.f() < 0.12f) {
            const float qx = px + rng.sym() * s, qy = py + rng.sym() * s;
            const float r = std::max(1.0f, s * 0.45f);
            rnShade(kind->accent, k * 1.15f, c0); rnShade(kind->accent, k * 0.75f, c1);
            leaves.push_back({k + 1.0f, Prim::ellipse(qx, qy, r, r, 0.0f, c0, c1)});
        }
    }

    void limb(float px, float py, float ang, float len, float r0, float r1, float depth01, float& ex, float& ey, float& ea) {
        const int segs = std::clamp((int)(len / 6.0f), 2, 10);
        float qx = px, qy = py, a = ang;
        const float droop = kind->droop * depth01;
        float col0[4]; rnShade(bark, 0.9f + 0.2f * depth01, col0);
        for (int k = 0; k < segs; ++k) {
            const float t0 = (float)k / (float)segs, t1 = (float)(k + 1) / (float)segs;
            a += kind->wiggle * rng.sym() * 0.25f;
            const float diff = std::atan2(std::sin(RN_HALF_PI - a), std::cos(RN_HALF_PI - a));
            a += diff * droop * 0.12f;
            const float step = len / (float)segs;
            const float nqx = qx + std::cos(a) * step, nqy = qy + std::sin(a) * step;
            branches.push_back(Prim::capsule(qx, qy, nqx, nqy, r0 + (r1 - r0) * t0, r0 + (r1 - r0) * t1, col0, col0));
            if (depth01 > 0.99f && kind->leaf != LF_NONE && k > 0 && rng.f() < std::clamp(spec->leavesAmount, 0.0f, 100.0f) / 100.0f * 0.9f) {
                addLeaf(nqx, nqy, a);
            }
            qx = nqx; qy = nqy;
        }
        ex = qx; ey = qy; ea = a;
    }

    void branch(float px, float py, float ang, float len, float r, int level) {
        const int levels = kind->levels;
        const float depth01 = (float)level / (float)std::max(1, levels);
        const float rEnd = r * 0.62f;
        float ex, ey, ea;
        limb(px, py, ang, len, r, rEnd, depth01, ex, ey, ea);
        if (level >= levels) {
            if (kind->leaf != LF_NONE) {
                const int n = (int)std::lround(std::clamp(spec->leavesAmount, 0.0f, 100.0f) / 100.0f * 9.0f);
                for (int i = 0; i < n; ++i) {
                    const float d = len * 0.5f * rng.f();
                    const float th = rng.f() * RN_TAU;
                    addLeaf(ex + std::cos(th) * d, ey + std::sin(th) * d, ea);
                }
            }
            return;
        }
        const float spread = kind->spread * RN_PI / 180.0f;
        const int n = kind->children;
        for (int c = 0; c < n; ++c) {
            const float side = n == 1 ? 0.0f : ((float)c / (float)(n - 1) * 2.0f - 1.0f);
            const float ca = ea + side * spread + rng.sym() * spread * 0.35f;
            const float cl = len * kind->ratio * rng.range(0.8f, 1.1f);
            const float cr = rEnd * rng.range(0.75f, 0.95f);
            branch(ex, ey, ca, cl, cr, level + 1);
        }
    }
};

// ===========================================================================
// Picture Frame (16 styles, crates/algo/src/render2.rs picture_frame)
// ===========================================================================

static const char* const FRAME_NAMES[16] = {
    "Vine with Flowers", "Vine with Leaves", "Ivy", "Roses",
    "Daisies", "Berries", "Bamboo", "Waves",
    "Zigzag", "Dots", "Rope", "Scallops",
    "Double Line", "Snowflakes", "Stars", "Hearts"
};

struct FrameBorder {
    float x0, y0, w, h;
    float len() const { return 2.0f * (w + h); }
    void at(float s, float& px, float& py, float& tx, float& ty, float& nx, float& ny) const {
        const float L = len();
        s = std::fmod(s, L); if (s < 0.0f) s += L;
        if (s < w) { px = x0 + s; py = y0; tx = 1; ty = 0; nx = 0; ny = 1; }
        else if (s < w + h) { px = x0 + w; py = y0 + (s - w); tx = 0; ty = 1; nx = -1; ny = 0; }
        else if (s < 2.0f * w + h) { px = x0 + w - (s - w - h); py = y0 + h; tx = -1; ty = 0; nx = 0; ny = -1; }
        else { px = x0; py = y0 + h - (s - 2.0f * w - h); tx = 0; ty = -1; nx = 1; ny = 0; }
    }
};

static void pfFlower(std::vector<Prim>& out, float cx, float cy, float r, int petals, const float petal[4], const float centre[4], float rot) {
    float darkP[4], darkC[4];
    rnShade(petal, 0.8f, darkP); rnShade(centre, 0.75f, darkC);
    for (int k = 0; k < petals; ++k) {
        const float a = rot + (float)k / (float)petals * RN_TAU;
        out.push_back(Prim::ellipse(cx + std::cos(a) * r * 0.55f, cy + std::sin(a) * r * 0.55f, r * 0.5f, r * 0.26f, a, petal, darkP));
    }
    out.push_back(Prim::ellipse(cx, cy, r * 0.28f, r * 0.28f, 0.0f, centre, darkC));
}

static void pfLeaf(std::vector<Prim>& out, float px, float py, float ang, float len, const float col[4]) {
    float c0[4], c1[4];
    rnShade(col, 1.12f, c0); rnShade(col, 0.8f, c1);
    out.push_back(Prim::ellipse(px + std::cos(ang) * len * 0.5f, py + std::sin(ang) * len * 0.5f, len * 0.5f, len * 0.22f, ang, c0, c1));
}

static void pfStar(std::vector<Prim>& out, float cx, float cy, float r, int points, const float col[4], float rot) {
    for (int k = 0; k < points; ++k) {
        const float a = rot + (float)k / (float)points * RN_TAU;
        out.push_back(Prim::capsule(cx, cy, cx + std::cos(a) * r, cy + std::sin(a) * r, r * 0.28f, 0.4f, col, col));
    }
}

} // namespace

// after PhotoCraft (crates/algo/src/render2.rs flame & default_flame_path)
void fxFlame(Work& w, FxBox b, const FxFlameSpec& spec, const std::vector<std::vector<std::pair<float, float>>>* paths) {
    if (w.w <= 0 || w.h <= 0) return;
    std::vector<std::vector<std::pair<float, float>>> defaultPaths;
    if (!paths || paths->empty()) {
        std::vector<std::pair<float, float>> arc;
        const float bw = (float)(b.x1 - b.x0), bh = (float)(b.y1 - b.y0);
        for (int k = 0; k <= 32; ++k) {
            const float t = (float)k / 32.0f;
            arc.push_back({(float)b.x0 + bw * (0.15f + 0.7f * t), (float)b.y0 + bh * (0.8f - 0.08f * std::sin(RN_PI * t))});
        }
        defaultPaths.push_back(std::move(arc));
        paths = &defaultPaths;
    }

    std::vector<Prim> out;
    RnRng rng(spec.seed, 0xF1A3ull);
    const float length = std::clamp(spec.length, 1.0f, 1000.0f);
    const float width = std::clamp(spec.width, 1.0f, 1000.0f);
    const float interval = std::clamp(spec.interval, 1.0f, 1000.0f);
    auto pickLen = [&](float var) {
        if (spec.randomizeLength || var > 0.0f) {
            const float v = std::max(0.4f, var);
            return length * rng.range(1.0f - v, 1.0f + v * 0.5f);
        }
        return length;
    };

    for (const auto& path : *paths) {
        if (path.empty()) continue;
        Spine spine(path);
        const float total = spine.len();
        if (spec.flameType == 0 && path.size() >= 2 && total >= 1.0f) {
            drawFlame(out, spine, width, spec, rng);
        } else if (spec.flameType == 4 || spec.flameType == 0) {
            const auto base = path[0];
            const float h = std::min(400.0f, length);
            Spine candle({base, {base.first, base.second - h}});
            FxFlameSpec cs = spec;
            cs.flameShape = 3; cs.turbulent *= 0.3f; cs.jag *= 0.2f;
            drawFlame(out, candle, std::max(4.0f, width * 0.6f), cs, rng);
            float core[4]; flameColour(0.05f, spec.useCustomColor, spec.customColor, core);
            const float c0[4] = {core[0], core[1], core[2], 0.9f * std::clamp(spec.opacity, 0.0f, 100.0f) / 100.0f};
            const float c1[4] = {core[0], core[1], core[2], 0.0f};
            Prim pr = Prim::ellipse(base.first, base.second - h * 0.28f, std::max(1.5f, width * 0.12f), h * 0.22f, 0.0f, c0, c1);
            pr.soft = 2.0f; pr.blend = PB_ADD;
            out.push_back(pr);
        } else {
            const bool closed = path.size() > 2 &&
                std::fabs(path.front().first - path.back().first) < 1.0f &&
                std::fabs(path.front().second - path.back().second) < 1.0f;
            int count = (spec.adjustIntervalForLoops && closed)
                ? std::clamp((int)std::lround(total / interval), 1, 2048)
                : std::clamp((int)std::floor(total / interval) + 1, 1, 2048);
            const float step = (spec.adjustIntervalForLoops && closed) ? total / (float)count : interval;
            for (int k = 0; k < count && out.size() < 65536; ++k) {
                float x, y, dx, dy;
                spine.at((float)k * step, x, y, dx, dy);
                float dirX = dy, dirY = -dx;
                if (spec.flameType == 2) { dirX = dx; dirY = dy; }
                else if (spec.flameType == 5) {
                    const float ar = spec.angle * RN_PI / 180.0f;
                    dirX = std::sin(ar); dirY = -std::cos(ar);
                }
                const float l = pickLen(spec.flameType == 3 ? 0.7f : 0.0f);
                Spine fl({{x, y}, {x + dirX * l, y + dirY * l}});
                drawFlame(out, fl, width, spec, rng);
            }
        }
    }
    compositePrims(w, out, b);
}

// after PhotoCraft (crates/algo/src/render2.rs tree)
void fxTree(Work& w, FxBox b, const FxTreeSpec& spec) {
    if (w.w <= 0 || w.h <= 0) return;
    const int idx = std::clamp(spec.baseTreeType, 1, 34) - 1;
    const TreeKind& kind = TREE_KINDS[idx];
    const float bw = (float)(b.x1 - b.x0), bh = (float)(b.y1 - b.y0);
    const float h = bh * std::clamp(spec.size, 0.05f, 2.0f);
    const float baseX = (float)b.x0 + bw * spec.x;
    const float baseY = (float)b.y0 + bh * spec.y;
    static const float lightDegs[5] = {180.0f, 225.0f, 270.0f, 315.0f, 0.0f};
    const float la = lightDegs[std::clamp(spec.lightDirection, 1, 5) - 1] * RN_PI / 180.0f;
    const float thick = std::clamp(spec.branchesThickness, 50.0f, 200.0f) / 100.0f;
    const float bht = std::clamp(spec.branchesHeight, 50.0f, 300.0f) / 100.0f;

    TreeBuilder tb{&kind, &spec, RnRng(spec.seed, 0x7EEull + (uint64_t)(idx + 1)), {}, {}, {}, {},
                   std::cos(la), std::sin(la), baseX, baseY - h * 0.65f,
                   std::max(0.6f, h * 0.012f * std::clamp(spec.leavesSize, 0.0f, 200.0f) / 100.0f)};
    for (int c = 0; c < 3; ++c) {
        tb.leaf[c] = spec.defaultLeaves ? kind.leafCol[c] : spec.leavesColor[c];
        tb.bark[c] = spec.customBranchColor ? spec.branchesColor[c] : kind.bark[c];
    }

    const float up = -RN_HALF_PI;
    const float r0 = std::max(0.8f, h * kind.thick * thick);

    if (kind.habit == HB_BRANCHING) {
        const float trunk = std::min(h * 0.92f, h * kind.trunk * bht);
        float topX, topY, a;
        tb.limb(baseX, baseY, up, std::max(1.0f, trunk), r0, r0 * 0.75f, 0.0f, topX, topY, a);
        float geo = 0.0f;
        for (int k = 0; k < kind.levels; ++k) geo += std::pow(kind.ratio, (float)k);
        const float first = (std::max(h * 0.08f, h - trunk) / std::max(0.5f, geo)) * 1.05f;
        const int n = std::max(2, kind.children);
        for (int c = 0; c < n; ++c) {
            const float side = (float)c / (float)(n - 1) * 2.0f - 1.0f;
            const float sp = kind.spread * RN_PI / 180.0f * 0.8f;
            tb.branch(topX, topY, a + side * sp + tb.rng.sym() * 0.15f, first * tb.rng.range(0.85f, 1.05f), r0 * 0.7f, 1);
        }
    } else if (kind.habit == HB_CONIFER) {
        float topX, topY, dummyA;
        tb.limb(baseX, baseY, up, h, r0, r0 * 0.1f, 0.0f, topX, topY, dummyA);
        const float start = std::min(h * 0.8f, h * kind.trunk * bht);
        const int whorls = std::max(1, (int)(14.0f * std::clamp(std::sqrt(h / 300.0f), 0.6f, 2.5f)));
        const float spread = kind.spread * RN_PI / 180.0f;
        for (int k = 0; k < whorls; ++k) {
            const float f = (float)k / (float)whorls;
            const float y = baseY - start - (h - start) * f;
            const float x = baseX + (topX - baseX) * ((baseY - y) / std::max(1.0f, h));
            const float span = (h - start) * 0.42f * std::pow(1.0f - f, 0.9f) + h * 0.03f;
            for (float side : {-1.0f, 1.0f}) {
                const float ang = up + side * spread + tb.rng.sym() * 0.1f;
                tb.branch(x, y, ang, span, std::max(0.6f, r0 * 0.35f * (1.0f - f)), kind.levels);
                if (kind.levels >= 2) {
                    const float mx = x + std::cos(ang + side * 0.5f) * span * 0.5f;
                    const float my = y + std::sin(ang + side * 0.5f) * span * 0.5f;
                    tb.branch(mx, my, ang + side * 0.6f, span * 0.4f, std::max(0.5f, r0 * 0.15f), kind.levels);
                }
            }
        }
    } else if (kind.habit == HB_PALM) {
        const float trunk = std::max(1.0f, h * kind.trunk * std::min(1.15f, bht));
        const float lean = tb.rng.sym() * kind.wiggle;
        float px = baseX, py = baseY;
        for (int k = 0; k < 12; ++k) {
            const float f = (float)k / 12.0f;
            const float a = up + lean * f;
            const float qx = px + std::cos(a) * trunk / 12.0f, qy = py + std::sin(a) * trunk / 12.0f;
            const float r = r0 * (1.0f - 0.35f * f);
            float ring[4]; rnShade(tb.bark, (k % 2 == 0) ? 1.0f : 0.85f, ring);
            tb.branches.push_back(Prim::capsule(px, py, qx, qy, r, r * 0.97f, ring, ring));
            px = qx; py = qy;
        }
        const int fronds = kind.children;
        const float flen = h * 0.38f * std::sqrt(std::clamp(spec.leavesSize, 10.0f, 200.0f) / 100.0f);
        const int leaflets = (int)std::lround(std::clamp(spec.leavesAmount, 0.0f, 100.0f) / 100.0f * 3.0f);
        for (int k = 0; k < fronds; ++k) {
            float ang = up + ((float)k / (float)fronds - 0.5f) * RN_PI * 1.7f + tb.rng.sym() * 0.2f;
            float qx = px, qy = py;
            for (int s = 0; s < 10; ++s) {
                const float d = RN_HALF_PI - ang;
                ang += 0.06f * std::atan2(std::sin(d), std::cos(d));
                const float nqx = qx + std::cos(ang) * flen / 10.0f, nqy = qy + std::sin(ang) * flen / 10.0f;
                const float k2 = tb.lightAt(nqx, nqy);
                float cStem[4]; rnShade(tb.leaf, k2 * 0.8f, cStem);
                tb.leaves.push_back({k2 - 0.1f, Prim::capsule(qx, qy, nqx, nqy, std::max(0.6f, r0 * 0.15f), std::max(0.4f, r0 * 0.1f), cStem, cStem)});
                for (int j = 0; j < leaflets; ++j) {
                    const float along = (float)j / (float)std::max(1, leaflets);
                    const float atX = qx + (nqx - qx) * along, atY = qy + (nqy - qy) * along;
                    for (float side : {-1.0f, 1.0f}) {
                        const float la2 = ang + side * 1.1f;
                        const float ll = flen * 0.22f * (1.0f - (float)s / 10.0f * 0.7f);
                        float c0[4], c1[4]; rnShade(tb.leaf, k2, c0); rnShade(tb.leaf, k2 * 0.9f, c1);
                        tb.leaves.push_back({k2, Prim::capsule(atX, atY, atX + std::cos(la2) * ll, atY + std::sin(la2) * ll + ll * 0.25f,
                                                               std::max(0.5f, ll * 0.08f), 0.3f, c0, c1)});
                    }
                }
                qx = nqx; qy = nqy;
            }
        }
        if (kind.hasAccent) {
            float cAcc[4]; rnShade(kind.accent, 1.0f, cAcc);
            for (int i = 0; i < 4; ++i) {
                tb.leaves.push_back({2.0f, Prim::disc(px + tb.rng.sym() * r0 * 2.0f, py + tb.rng.f() * r0 * 2.0f, r0 * 1.1f, cAcc)});
            }
        }
    } else { // HB_BAMBOO
        const int stalks = kind.children;
        for (int k = 0; k < stalks; ++k) {
            const float x = baseX + ((float)k - (float)(stalks - 1) * 0.5f) * r0 * 5.0f + tb.rng.sym() * r0;
            const float hh = h * tb.rng.range(0.7f, 1.0f);
            const float a = up + tb.rng.sym() * (kind.spread * RN_PI / 180.0f) * 0.5f;
            float px = x, py = baseY;
            float c0[4], c1[4], cJoint[4];
            rnShade(tb.bark, 1.0f, c0); rnShade(tb.bark, 0.85f, c1); rnShade(tb.bark, 0.7f, cJoint);
            for (int j = 0; j < 8; ++j) {
                const float qx = px + std::cos(a) * hh / 8.0f, qy = py + std::sin(a) * hh / 8.0f;
                tb.branches.push_back(Prim::capsule(px, py, qx, qy, r0, r0, c0, c1));
                tb.branches.push_back(Prim::capsule(qx - r0 * 1.1f, qy, qx + r0 * 1.1f, qy, r0 * 0.25f, r0 * 0.25f, cJoint, cJoint));
                if (j >= 2) {
                    const int lc = (int)std::lround(std::clamp(spec.leavesAmount, 0.0f, 100.0f) / 100.0f * 4.0f);
                    for (int i = 0; i < lc; ++i) {
                        const float side = tb.rng.f() < 0.5f ? -1.0f : 1.0f;
                        const float la2 = a + side * tb.rng.range(0.6f, 1.4f);
                        const float ll = tb.leafPx * 2.2f;
                        tb.addLeaf(qx + std::cos(la2) * ll, qy + std::sin(la2) * ll, la2);
                    }
                }
                px = qx; py = qy;
            }
        }
    }

    std::stable_sort(tb.leaves.begin(), tb.leaves.end(), [](const auto& a, const auto& c) { return a.first < c.first; });
    std::vector<Prim> all = std::move(tb.branches);
    all.reserve(all.size() + tb.leaves.size());
    for (const auto& lv : tb.leaves) all.push_back(lv.second);
    compositePrims(w, all, b);
}

// after PhotoCraft (crates/algo/src/render2.rs picture_frame)
void fxPictureFrame(Work& w, FxBox b, const FxFrameSpec& spec) {
    if (w.w <= 0 || w.h <= 0) return;
    const float bw = (float)(b.x1 - b.x0), bh = (float)(b.y1 - b.y0);
    const float shortS = std::max(8.0f, std::min(bw, bh));
    const float margin = shortS * std::clamp(spec.margin, 0.0f, 30.0f) / 100.0f;
    const float unit = shortS * (0.008f + std::clamp(spec.size, 1.0f, 100.0f) / 100.0f * 0.05f);
    const float thick = std::max(0.6f, unit * 0.04f + shortS * 0.00012f * std::clamp(spec.thickness, 1.0f, 100.0f));
    const float spacing = unit * (4.0f - 3.2f * std::clamp(spec.arrangement, 1.0f, 100.0f) / 100.0f);
    const float inset = margin + unit;
    const FrameBorder fb{(float)b.x0 + inset, (float)b.y0 + inset, std::max(1.0f, bw - 2.0f * inset), std::max(1.0f, bh - 2.0f * inset)};
    const float total = fb.len();
    const int count = std::max(4, (int)std::lround(total / std::max(1.0f, spacing)));
    const float step = total / (float)count;
    const int lines = std::clamp(spec.lines, 1, 5);
    const int style = std::clamp(spec.frame, 1, 16) - 1;
    static const float WHITE[4] = {1, 1, 1, 1};
    static const float YELLOW[4] = {0.98f, 0.82f, 0.2f, 1.0f};

    std::vector<Prim> out;
    RnRng rng(spec.seed, 0xF8A3Eull + (uint64_t)(style + 1));
    auto waveOff = [](float s, float amp, float wl) { return amp * std::sin(s / wl * RN_TAU); };

    if (style <= 5) { // Vine styles
        const float amp = unit * 0.5f, wl = step * 2.0f;
        const int n = std::max(8, (int)std::ceil(total / 3.0f));
        float prevX = 0, prevY = 0;
        for (int k = 0; k <= n; ++k) {
            const float s = (float)k / (float)n * total;
            float px, py, tx, ty, nx, ny; fb.at(s, px, py, tx, ty, nx, ny);
            const float o = waveOff(s, amp, wl);
            const float qx = px + nx * o, qy = py + ny * o;
            if (k > 0) out.push_back(Prim::capsule(prevX, prevY, qx, qy, thick, thick, spec.vineColor, spec.vineColor));
            prevX = qx; prevY = qy;
        }
        for (int k = 0; k < count; ++k) {
            const float s = (float)k * step + step * 0.5f;
            float px, py, tx, ty, nx, ny; fb.at(s, px, py, tx, ty, nx, ny);
            const float o = waveOff(s, amp, wl);
            const float qx = px + nx * o, qy = py + ny * o;
            const float side = (k % 2 == 0) ? 1.0f : -1.0f;
            const float ta = std::atan2(ty, tx);
            const float la = ta + side * 0.9f + rng.sym() * 0.3f;
            const float ll = unit * rng.range(0.9f, 1.2f);
            if (style == 0) { // vineWithFlowers
                pfLeaf(out, qx, qy, la, ll, spec.leafColor);
                if (k % 2 == 0) pfFlower(out, qx + nx * unit * 0.7f * side, qy + ny * unit * 0.7f * side, unit * 0.65f, 5, spec.flowerColor, YELLOW, rng.f() * 6.3f);
            } else if (style == 1) { // vineWithLeaves
                pfLeaf(out, qx, qy, la, ll, spec.leafColor);
                pfLeaf(out, qx, qy, ta - side * 0.9f, ll * 0.8f, spec.leafColor);
            } else if (style == 2) { // ivy
                for (int j = 0; j < 3; ++j) {
                    float lc[4]; rnShade(spec.leafColor, 0.75f + 0.15f * (float)j, lc);
                    pfLeaf(out, qx, qy, la + (float)(j - 1) * 0.7f, ll * 0.75f, lc);
                }
            } else if (style == 3) { // roses
                pfLeaf(out, qx, qy, la, ll, spec.leafColor);
                if (k % 3 == 0) {
                    static const float fs[4] = {1.0f, 0.75f, 0.5f, 0.28f};
                    const float r = unit * 0.7f;
                    for (int j = 0; j < 4; ++j) {
                        float c0[4], c1[4]; rnShade(spec.flowerColor, 0.75f + 0.1f * (float)j, c0); rnShade(spec.flowerColor, 0.55f, c1);
                        out.push_back(Prim::ellipse(qx, qy, r * fs[j], r * fs[j] * 0.9f, rng.f() * 3.0f, c0, c1));
                    }
                }
            } else if (style == 4) { // daisies
                pfLeaf(out, qx, qy, la, ll * 0.8f, spec.leafColor);
                if (k % 2 == 1) pfFlower(out, qx, qy, unit * 0.6f, 12, WHITE, YELLOW, rng.f());
            } else { // berries
                pfLeaf(out, qx, qy, la, ll, spec.leafColor);
                float c0[4], c1[4]; rnShade(spec.flowerColor, 1.2f, c0); rnShade(spec.flowerColor, 0.6f, c1);
                for (int i = 0; i < 3; ++i) {
                    out.push_back(Prim::ellipse(qx + rng.sym() * unit * 0.4f, qy + rng.sym() * unit * 0.4f, unit * 0.2f, unit * 0.2f, 0.0f, c0, c1));
                }
            }
        }
    } else if (style == 6) { // bamboo
        const float starts[4] = {0.0f, fb.w, fb.w + fb.h, 2.0f * fb.w + fb.h};
        const float lens[4] = {fb.w, fb.h, fb.w, fb.h};
        float darkV[4], jointV[4]; rnShade(spec.vineColor, 0.8f, darkV); rnShade(spec.vineColor, 0.7f, jointV);
        for (int e = 0; e < 4; ++e) {
            float ax, ay, zx, zy, d1, d2, d3, d4;
            fb.at(starts[e] + 0.01f, ax, ay, d1, d2, d3, d4);
            fb.at(starts[e] + lens[e] - 0.01f, zx, zy, d1, d2, d3, d4);
            const int joints = std::max(1, (int)std::lround(lens[e] / std::max(1.0f, spacing * 2.0f)));
            for (int j = 0; j < joints; ++j) {
                const float f0 = (float)j / (float)joints, f1 = (float)(j + 1) / (float)joints;
                const float p0x = ax + (zx - ax) * f0, p0y = ay + (zy - ay) * f0;
                const float p1x = ax + (zx - ax) * f1, p1y = ay + (zy - ay) * f1;
                out.push_back(Prim::capsule(p0x, p0y, p1x, p1y, unit * 0.35f, unit * 0.35f, spec.vineColor, darkV));
                out.push_back(Prim::disc(p1x, p1y, unit * 0.4f, jointV));
            }
            for (int i = 0; i < std::max(1, joints / 2); ++i) {
                const float f = rng.f();
                pfLeaf(out, ax + (zx - ax) * f, ay + (zy - ay) * f, rng.f() * 6.3f, unit * 1.4f, spec.leafColor);
            }
        }
    } else if (style == 7 || style == 8 || style == 10 || style == 12) { // waves, zigzag, rope, doubleLine
        for (int li = 0; li < lines; ++li) {
            const float off = ((float)li - (float)(lines - 1) * 0.5f) * thick * 4.0f;
            const int n = std::max(8, (int)std::ceil(total / 2.0f));
            float prevX = 0, prevY = 0;
            for (int k = 0; k <= n; ++k) {
                const float s = (float)k / (float)n * total;
                float px, py, tx, ty, nx, ny; fb.at(s, px, py, tx, ty, nx, ny);
                float o = off;
                if (style == 7) o += waveOff(s + (float)li * step * 0.25f, unit * 0.4f, step);
                else if (style == 8) {
                    const float ph = (s / step) - std::floor(s / step);
                    o += unit * 0.4f * (4.0f * std::fabs(ph - 0.5f) - 1.0f);
                }
                const float qx = px + nx * o, qy = py + ny * o;
                if (style == 10) { // rope
                    if (k % 2 == 0) {
                        float c0[4], c1[4]; rnShade(spec.vineColor, 1.1f, c0); rnShade(spec.vineColor, 0.65f, c1);
                        out.push_back(Prim::ellipse(qx, qy, unit * 0.45f, unit * 0.2f, std::atan2(ty, tx) + 0.7f, c0, c1));
                    }
                } else if (k > 0) {
                    out.push_back(Prim::capsule(prevX, prevY, qx, qy, thick, thick, spec.vineColor, spec.vineColor));
                }
                prevX = qx; prevY = qy;
            }
            if (style == 12) { // doubleLine inner rule
                const float d = unit * 0.6f + off;
                const FrameBorder inner{fb.x0 + d, fb.y0 + d, std::max(1.0f, fb.w - 2.0f * d), std::max(1.0f, fb.h - 2.0f * d)};
                const float s0[4] = {0.0f, inner.w, inner.w + inner.h, 2.0f * inner.w + inner.h};
                const float s1[4] = {inner.w, inner.w + inner.h, 2.0f * inner.w + inner.h, inner.len() - 0.001f};
                for (int e = 0; e < 4; ++e) {
                    float px, py, qx, qy, d1, d2, d3, d4;
                    inner.at(s0[e], px, py, d1, d2, d3, d4);
                    inner.at(s1[e], qx, qy, d1, d2, d3, d4);
                    out.push_back(Prim::capsule(px, py, qx, qy, thick * 0.6f, thick * 0.6f, spec.vineColor, spec.vineColor));
                }
            }
        }
        if (style == 12) {
            const float cs[4] = {0.0f, fb.w, fb.w + fb.h, 2.0f * fb.w + fb.h};
            for (int e = 0; e < 4; ++e) {
                float px, py, d1, d2, d3, d4; fb.at(cs[e], px, py, d1, d2, d3, d4);
                out.push_back(Prim::ellipse(px, py, unit * 0.45f, unit * 0.45f, RN_QUARTER_PI, spec.flowerColor, spec.flowerColor));
            }
        }
    } else { // motif styles: dots(9), scallops(11), snowflakes(13), stars(14), hearts(15)
        for (int k = 0; k < count; ++k) {
            const float s = (float)k * step;
            float px, py, tx, ty, nx, ny; fb.at(s, px, py, tx, ty, nx, ny);
            const float ta = std::atan2(ty, tx);
            if (style == 9) { // dots
                const float r = unit * ((k % 2 == 0) ? 0.4f : 0.22f);
                float c0[4], c1[4]; rnShade(spec.flowerColor, 1.15f, c0); rnShade(spec.flowerColor, 0.75f, c1);
                out.push_back(Prim::ellipse(px, py, r, r, 0.0f, c0, c1));
            } else if (style == 11) { // scallops
                float c0x, c0y, d1, d2, d3, d4; fb.at(s - step * 0.5f, c0x, c0y, d1, d2, d3, d4);
                const float mx = (c0x + px) * 0.5f, my = (c0y + py) * 0.5f;
                const float r = step * 0.5f;
                for (int j = 0; j < 8; ++j) {
                    const float a0 = RN_PI * (float)j / 8.0f, a1 = RN_PI * (float)(j + 1) / 8.0f;
                    out.push_back(Prim::capsule(mx - tx * r * std::cos(a0) - nx * r * std::sin(a0),
                                                my - ty * r * std::cos(a0) - ny * r * std::sin(a0),
                                                mx - tx * r * std::cos(a1) - nx * r * std::sin(a1),
                                                my - ty * r * std::cos(a1) - ny * r * std::sin(a1),
                                                thick, thick, spec.vineColor, spec.vineColor));
                }
            } else if (style == 13) { // snowflakes
                const float r = unit * 0.6f;
                static const float ice[4] = {0.85f, 0.92f, 1.0f, 1.0f};
                for (int j = 0; j < 6; ++j) {
                    const float a = ta + (float)j * RN_THIRD_PI;
                    const float ex = px + std::cos(a) * r, ey = py + std::sin(a) * r;
                    out.push_back(Prim::capsule(px, py, ex, ey, std::max(0.6f, thick * 0.6f), std::max(0.5f, thick * 0.4f), ice, ice));
                    const float mx = px + std::cos(a) * r * 0.6f, my = py + std::sin(a) * r * 0.6f;
                    for (float sd : {-0.7f, 0.7f}) {
                        out.push_back(Prim::capsule(mx, my, mx + std::cos(a + sd) * r * 0.3f, my + std::sin(a + sd) * r * 0.3f,
                                                    std::max(0.5f, thick * 0.4f), 0.4f, ice, ice));
                    }
                }
            } else if (style == 14) { // stars
                pfStar(out, px, py, unit * 0.55f, 5, (k % 2 == 0) ? YELLOW : spec.flowerColor, ta - RN_HALF_PI);
            } else { // hearts
                const float r = unit * 0.3f;
                const float lx = px - tx * r * 0.8f - nx * r * 0.3f, ly = py - ty * r * 0.8f - ny * r * 0.3f;
                const float rx = px + tx * r * 0.8f - nx * r * 0.3f, ry = py + ty * r * 0.8f - ny * r * 0.3f;
                const float tipX = px + nx * r * 1.6f, tipY = py + ny * r * 1.6f;
                out.push_back(Prim::capsule(lx, ly, tipX, tipY, r, 0.6f, spec.flowerColor, spec.flowerColor));
                out.push_back(Prim::capsule(rx, ry, tipX, tipY, r, 0.6f, spec.flowerColor, spec.flowerColor));
            }
        }
    }

    const float fade = std::clamp(spec.fade, 0.0f, 100.0f) / 100.0f;
    if (fade > 0.0f) {
        const float cx = (float)b.x0 + bw * 0.5f, cy = (float)b.y0 + bh * 0.5f;
        for (Prim& p : out) {
            const float edge = std::clamp(std::max(std::fabs(p.ax - cx) / (fb.w * 0.5f), std::fabs(p.ay - cy) / (fb.h * 0.5f)), 0.0f, 1.0f);
            const float k = std::clamp(1.0f - fade * (1.0f - edge) * 8.0f, 0.0f, 1.0f);
            p.c0[3] *= k; p.c1[3] *= k;
        }
    }
    compositePrims(w, out, b);
}

const char* const* fxTreeTypeNames(int& countOut) {
    static const char* names[34];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < 34; ++i) names[i] = TREE_KINDS[i].name;
        init = true;
    }
    countOut = 34;
    return names;
}

const char* const* fxFrameStyleNames(int& countOut) {
    countOut = 16;
    return FRAME_NAMES;
}
