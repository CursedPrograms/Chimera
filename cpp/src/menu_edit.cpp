// Chimera - Edit menu commands and algorithms ported from PhotoCraft.
// after PhotoCraft (crates/algo/src/seam.rs, puppet.rs, perspective.rs, warp.rs,
//                   crates/engine/src/cmd/edit_cmds.rs, edit_menu_cmds.rs, extra_cmds.rs)
#include "menu_edit.h"
#include "icc_lut.h"
#include "ops.h"
#include "blend.h"
#include "inpaint.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace MenuEdit {

static constexpr double PI = 3.14159265358979323846;

static float catmullRomW(float t) {
    t = std::abs(t);
    if (t < 1.0f) return 1.5f * t * t * t - 2.5f * t * t + 1.0f;
    if (t < 2.0f) return -0.5f * t * t * t + 2.5f * t * t - 4.0f * t + 2.0f;
    return 0.0f;
}

static void sampleBicubicPremul(const Image& img, double sx, double sy, uint8_t out[4]) {
    if (sx < -0.5 || sy < -0.5 || sx > img.w + 0.5 || sy > img.h + 0.5) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    const int ix = (int)std::floor(sx - 0.5), iy = (int)std::floor(sy - 0.5);
    const float fx = (float)(sx - 0.5 - ix), fy = (float)(sy - 0.5 - iy);
    float acc[4] = {};
    for (int dy = -1; dy <= 2; ++dy) {
        const float wy = catmullRomW(dy - fy);
        const int yy = std::clamp(iy + dy, 0, img.h - 1);
        for (int dx = -1; dx <= 2; ++dx) {
            const float w = wy * catmullRomW(dx - fx);
            const int xx = std::clamp(ix + dx, 0, img.w - 1);
            const uint8_t* p = img.at(xx, yy);
            const float a = p[3] / 255.0f;
            acc[0] += (p[0] / 255.0f) * a * w;
            acc[1] += (p[1] / 255.0f) * a * w;
            acc[2] += (p[2] / 255.0f) * a * w;
            acc[3] += a * w;
        }
    }
    const float a = std::clamp(acc[3], 0.0f, 1.0f);
    if (a <= 1e-5f) { out[0] = out[1] = out[2] = out[3] = 0; return; }
    out[0] = to8(acc[0] / a);
    out[1] = to8(acc[1] / a);
    out[2] = to8(acc[2] / a);
    out[3] = to8(a);
}

// =================================================================================================
// 1. Clipboard: Cut / Copy / Copy Merged / Paste / Paste in Place / Paste Into / Paste Outside
// after PhotoCraft (crates/engine/src/cmd/edit_cmds.rs, extra_cmds.rs paste_into)
// =================================================================================================

bool copySelection(const Doc& d, bool merged, ClipboardData& out) {
    out = {};
    const Rect r = d.hasSel() ? d.selBounds().clip(d.w, d.h) : Rect{0, 0, d.w, d.h};
    if (r.empty()) return false;
    Image src(d.w, d.h);
    if (merged) {
        composite(d, src, {0, 0, d.w, d.h}, false);
    } else {
        const Layer& l = d.layers[d.active];
        if (l.isAdjust()) { composite(d, src, {0, 0, d.w, d.h}, false); }
        else {
            for (int y = r.y0; y < r.y1; ++y) {
                for (int x = r.x0; x < r.x1; ++x) {
                    const int lx = x - l.x, ly = y - l.y;
                    if (lx < 0 || ly < 0 || lx >= l.img.w || ly >= l.img.h) continue;
                    const uint8_t* sp = l.img.at(lx, ly);
                    uint8_t* dp = src.at(x, y);
                    const uint8_t m = l.combinedMaskAt(lx, ly, x, y);
                    dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
                    dp[3] = (uint8_t)((sp[3] * m + 127) / 255);
                }
            }
        }
    }
    const int cw = r.x1 - r.x0, ch = r.y1 - r.y0;
    out.img = Image(cw, ch);
    out.x = r.x0; out.y = r.y0;
    bool anyOpaque = false;
    for (int y = 0; y < ch; ++y) {
        for (int x = 0; x < cw; ++x) {
            const uint8_t* sp = src.at(r.x0 + x, r.y0 + y);
            uint8_t* dp = out.img.at(x, y);
            const uint8_t s = d.selAt(r.x0 + x, r.y0 + y);
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
            dp[3] = (uint8_t)((sp[3] * s + 127) / 255);
            if (dp[3] > 0) anyOpaque = true;
        }
    }
    if (!anyOpaque) { out = {}; return false; }
    return true;
}

bool cutSelection(Doc& d, ClipboardData& out) {
    if (!copySelection(d, false, out)) return false;
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return true;
    const Rect r = d.hasSel() ? d.selBounds().clip(d.w, d.h) : Rect{0, 0, d.w, d.h};
    for (int y = r.y0; y < r.y1; ++y) {
        for (int x = r.x0; x < r.x1; ++x) {
            const int lx = x - l.x, ly = y - l.y;
            if (lx < 0 || ly < 0 || lx >= l.img.w || ly >= l.img.h) continue;
            const uint8_t s = d.selAt(x, y);
            if (s == 0) continue;
            uint8_t* p = l.img.at(lx, ly);
            p[3] = (uint8_t)((p[3] * (255 - s) + 127) / 255);
        }
    }
    return true;
}

bool pasteClipboard(Doc& d, const ClipboardData& clip, int mode) {
    if (!clip.valid()) return false;
    if ((mode == 2 || mode == 3) && !d.hasSel()) return false;
    Layer l;
    l.name = "Layer " + std::to_string(d.layers.size() + 1);
    l.img = clip.img;
    if (mode == 1) {
        l.x = clip.x;
        l.y = clip.y;
    } else if (mode == 2 || mode == 3) {
        const Rect sb = d.selBounds();
        l.x = (sb.x0 + sb.x1 - clip.img.w) / 2;
        l.y = (sb.y0 + sb.y1 - clip.img.h) / 2;
        l.hasMask = true;
        l.maskOn = true;
        l.mask.assign((size_t)l.img.w * l.img.h, 0);
        for (int y = 0; y < l.img.h; ++y) {
            for (int x = 0; x < l.img.w; ++x) {
                const int cx = l.x + x, cy = l.y + y;
                const uint8_t sv = (cx >= 0 && cy >= 0 && cx < d.w && cy < d.h) ? d.selAt(cx, cy) : 0;
                l.mask[(size_t)y * l.img.w + x] = (mode == 3) ? (uint8_t)(255 - sv) : sv;
            }
        }
        d.sel.clear();
    } else {
        l.x = (d.w - clip.img.w) / 2;
        l.y = (d.h - clip.img.h) / 2;
    }
    addLayer(d, std::move(l));
    return true;
}

// =================================================================================================
// 2. Fade..., after PhotoCraft (crates/engine/src/cmd/edit_menu_cmds.rs fade)
// =================================================================================================

bool fadeLastEdit(Doc& cur, const Doc& prev, float opacity, int blendMode) {
    if (cur.active < 0 || cur.active >= (int)cur.layers.size()) return false;
    if (prev.active < 0 || prev.active >= (int)prev.layers.size()) return false;
    Layer& nowL = cur.layers[cur.active];
    const Layer& oldL = prev.layers[std::min(cur.active, (int)prev.layers.size() - 1)];
    if (nowL.img.w != oldL.img.w || nowL.img.h != oldL.img.h) return false;
    const float op = std::clamp(opacity, 0.0f, 1.0f);
    for (int y = 0; y < nowL.img.h; ++y) {
        for (int x = 0; x < nowL.img.w; ++x) {
            uint8_t* np = nowL.img.at(x, y);
            const uint8_t* qp = oldL.img.at(x, y);
            const float sr = np[0] / 255.0f, sg = np[1] / 255.0f, sb = np[2] / 255.0f, sa = np[3] / 255.0f;
            const float dr = qp[0] / 255.0f, dg = qp[1] / 255.0f, db = qp[2] / 255.0f, da = qp[3] / 255.0f;
            float br = sr, bg = sg, bb = sb;
            if (blendMode != BM_Normal) {
                float dRGB[3] = {dr, dg, db}, sRGB[3] = {sr, sg, sb}, oRGB[3] = {};
                blendRGB(blendMode, dRGB, sRGB, oRGB);
                br = oRGB[0]; bg = oRGB[1]; bb = oRGB[2];
            }
            const float r = dr + (br - dr) * op;
            const float g = dg + (bg - dg) * op;
            const float b = db + (bb - db) * op;
            const float a = da + (sa - da) * op;
            np[0] = to8(r); np[1] = to8(g); np[2] = to8(b); np[3] = to8(a);
        }
    }
    return true;
}

// =================================================================================================
// 3. Fill... & Stroke..., after PhotoCraft (crates/engine/src/cmd/fill_cmds.rs, extra_cmds.rs stroke)
// =================================================================================================

bool applyFillDialog(Doc& d, const FillOpts& opts, std::string& err) {
    if (opts.content == FC_CONTENT_AWARE) {
        if (!d.hasSel()) { err = "Content-Aware Fill requires a selection"; return false; }
        Layer& l = d.cur();
        if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) { err = "Not a pixel layer"; return false; }
        expandToCanvas(d, l);
        std::vector<float> rgb((size_t)d.w * d.h * 3);
        std::vector<uint8_t> hole((size_t)d.w * d.h, 0);
        for (size_t i = 0; i < (size_t)d.w * d.h; ++i) {
            rgb[i * 3 + 0] = l.img.px[i * 4 + 0] / 255.0f;
            rgb[i * 3 + 1] = l.img.px[i * 4 + 1] / 255.0f;
            rgb[i * 3 + 2] = l.img.px[i * 4 + 2] / 255.0f;
            hole[i] = d.sel[i] >= 128 ? 1 : 0;
        }
        Inpaint::complete(d.w, d.h, rgb, hole, nullptr);
        const float op = std::clamp(opts.opacity, 0.0f, 1.0f);
        for (int y = 0; y < d.h; ++y) {
            for (int x = 0; x < d.w; ++x) {
                const uint8_t sv = d.selAt(x, y);
                if (!sv) continue;
                uint8_t* dp = l.img.at(x, y);
                const size_t idx = (size_t)y * d.w + x;
                const float k = (sv / 255.0f) * op;
                for (int c = 0; c < 3; ++c) {
                    const float sp = rgb[idx * 3 + c] * 255.0f;
                    dp[c] = (uint8_t)std::clamp((int)std::lround(dp[c] + (sp - dp[c]) * k), 0, 255);
                }
                if (!opts.preserveTransparency) dp[3] = (uint8_t)std::clamp((int)std::lround(dp[3] + (255.0f - dp[3]) * k), 0, 255);
            }
        }
        return true;
    }
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) { err = "Active layer is not a pixel layer"; return false; }
    expandToCanvas(d, l);
    const float op = std::clamp(opts.opacity, 0.0f, 1.0f);
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            const uint8_t sv = d.selAt(x, y);
            if (!sv) continue;
            uint8_t* dp = l.img.at(x, y);
            uint8_t sc[4] = {0, 0, 0, 255};
            switch (opts.content) {
                case FC_FOREGROUND: memcpy(sc, opts.fg, 4); break;
                case FC_BACKGROUND: memcpy(sc, opts.bg, 4); break;
                case FC_COLOR: memcpy(sc, opts.color, 4); break;
                case FC_BLACK: sc[0] = sc[1] = sc[2] = 0; sc[3] = 255; break;
                case FC_GRAY50: sc[0] = sc[1] = sc[2] = 128; sc[3] = 255; break;
                case FC_WHITE: sc[0] = sc[1] = sc[2] = 255; sc[3] = 255; break;
                case FC_PATTERN:
                    if (opts.pattern && opts.pattern->w > 0 && opts.pattern->h > 0) {
                        const uint8_t* pp = opts.pattern->at(x % opts.pattern->w, y % opts.pattern->h);
                        memcpy(sc, pp, 4);
                    }
                    break;
                case FC_HISTORY:
                    if (d.historyState && d.active < (int)d.historyState->size()) {
                        const Layer& hl = (*d.historyState)[d.active];
                        const int hx = x - hl.x, hy = y - hl.y;
                        if (hx >= 0 && hy >= 0 && hx < hl.img.w && hy < hl.img.h) memcpy(sc, hl.img.at(hx, hy), 4);
                        else sc[3] = 0;
                    }
                    break;
            }
            const float sa = (sc[3] / 255.0f) * (sv / 255.0f) * op;
            if (sa <= 0.0f) continue;
            const float da = dp[3] / 255.0f;
            float dRGB[3] = {dp[0] / 255.0f, dp[1] / 255.0f, dp[2] / 255.0f};
            float sRGB[3] = {sc[0] / 255.0f, sc[1] / 255.0f, sc[2] / 255.0f};
            float bRGB[3] = {sRGB[0], sRGB[1], sRGB[2]};
            if (opts.blend != BM_Normal && da > 0.0f) blendRGB(opts.blend, dRGB, sRGB, bRGB);
            const float outA = opts.preserveTransparency ? da : (sa + da * (1.0f - sa));
            if (outA <= 1e-6f) continue;
            for (int c = 0; c < 3; ++c) {
                const float num = opts.preserveTransparency
                    ? (dRGB[c] * (1.0f - sa) + bRGB[c] * sa)
                    : ((sa * (1.0f - da) * sRGB[c] + sa * da * bRGB[c] + (1.0f - sa) * da * dRGB[c]) / outA);
                dp[c] = to8(num);
            }
            dp[3] = to8(outA);
        }
    }
    return true;
}

// 1D Euclidean distance transform helper (Felzenszwalb & Huttenlocher)
static void edt1d(const std::vector<float>& f, std::vector<float>& out, std::vector<int>& v, std::vector<float>& z) {
    const int n = (int)f.size();
    if (n == 0) return;
    int k = 0;
    v[0] = 0;
    z[0] = -1e30f;
    z[1] = 1e30f;
    for (int q = 1; q < n; ++q) {
        float s = ((f[q] + (float)q * q) - (f[v[k]] + (float)v[k] * v[k])) / (2.0f * (q - v[k]));
        while (k > 0 && s <= z[k]) {
            --k;
            s = ((f[q] + (float)q * q) - (f[v[k]] + (float)v[k] * v[k])) / (2.0f * (q - v[k]));
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e30f;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < (float)q) ++k;
        const float d = (float)(q - v[k]);
        out[q] = d * d + f[v[k]];
    }
}

static std::vector<float> edt2d(const std::vector<uint8_t>& mask, uint8_t targetVal, int w, int h) {
    constexpr float FARV = 1e18f;
    std::vector<float> d((size_t)w * h);
    for (size_t i = 0; i < d.size(); ++i) d[i] = (mask[i] == targetVal) ? 0.0f : FARV;
    const int m = std::max(w, h);
    std::vector<float> f(m), out(m), z(m + 1);
    std::vector<int> v(m);
    for (int x = 0; x < w; ++x) {
        f.resize(h); out.resize(h);
        for (int y = 0; y < h; ++y) f[y] = d[(size_t)y * w + x];
        edt1d(f, out, v, z);
        for (int y = 0; y < h; ++y) d[(size_t)y * w + x] = out[y];
    }
    for (int y = 0; y < h; ++y) {
        f.resize(w); out.resize(w);
        memcpy(f.data(), &d[(size_t)y * w], (size_t)w * sizeof(float));
        edt1d(f, out, v, z);
        memcpy(&d[(size_t)y * w], out.data(), (size_t)w * sizeof(float));
    }
    return d;
}

// after PhotoCraft (crates/engine/src/cmd/extra_cmds.rs stroke)
bool applyStrokeDialog(Doc& d, const StrokeOpts& opts) {
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return false;
    expandToCanvas(d, l);
    const int width = std::clamp(opts.width, 1, 250);
    const int pad = width + 1;
    const int pw = d.w + 2 * pad, ph = d.h + 2 * pad;
    std::vector<uint8_t> inside((size_t)pw * ph, 0);
    if (d.hasSel()) {
        for (int y = 0; y < d.h; ++y)
            for (int x = 0; x < d.w; ++x)
                inside[(size_t)(y + pad) * pw + (x + pad)] = d.selAt(x, y) >= 128 ? 1 : 0;
    } else {
        for (int y = 0; y < d.h; ++y)
            for (int x = 0; x < d.w; ++x)
                inside[(size_t)(y + pad) * pw + (x + pad)] = l.img.at(x, y)[3] >= 128 ? 1 : 0;
    }
    const int outPx = opts.location == 0 ? 0 : (opts.location == 2 ? width : width / 2);
    const int inPx = opts.location == 0 ? width : (opts.location == 2 ? 0 : (width + 1) / 2);
    const auto distToIn = edt2d(inside, 1, pw, ph);
    const auto distToOut = edt2d(inside, 0, pw, ph);
    const float outThr2 = outPx > 0 ? (float)(outPx + 0.5f) * (outPx + 0.5f) : -1.0f;
    const float inThr2 = inPx > 0 ? (float)(inPx - 0.5f + 1.0f) * (inPx - 0.5f + 1.0f) : -1.0f;

    const float op = std::clamp(opts.opacity, 0.0f, 1.0f);
    float sRGB[3] = {opts.color[0] / 255.0f, opts.color[1] / 255.0f, opts.color[2] / 255.0f};
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            const size_t pi = (size_t)(y + pad) * pw + (x + pad);
            const bool isIn = inside[pi] != 0;
            bool hit = false;
            if (!isIn && outPx > 0 && distToIn[pi] <= outThr2) hit = true;
            if (isIn && inPx > 0 && distToOut[pi] <= inThr2) hit = true;
            if (!hit) continue;
            uint8_t* dp = l.img.at(x, y);
            const float sa = (opts.color[3] / 255.0f) * op;
            const float da = dp[3] / 255.0f;
            float dRGB[3] = {dp[0] / 255.0f, dp[1] / 255.0f, dp[2] / 255.0f};
            float bRGB[3] = {sRGB[0], sRGB[1], sRGB[2]};
            if (opts.blend != BM_Normal && da > 0.0f) blendRGB(opts.blend, dRGB, sRGB, bRGB);
            const float outA = opts.preserveTransparency ? da : (sa + da * (1.0f - sa));
            if (outA <= 1e-6f) continue;
            for (int c = 0; c < 3; ++c) {
                const float num = opts.preserveTransparency
                    ? (dRGB[c] * (1.0f - sa) + bRGB[c] * sa)
                    : ((sa * (1.0f - da) * sRGB[c] + sa * da * bRGB[c] + (1.0f - sa) * da * dRGB[c]) / outA);
                dp[c] = to8(num);
            }
            dp[3] = to8(outA);
        }
    }
    return true;
}

// =================================================================================================
// 4. Content-Aware Scale (Seam Carving), after PhotoCraft (crates/algo/src/seam.rs)
// =================================================================================================

static constexpr float PROTECT_ENERGY = 1.0e4f;

static inline float protectEnergy(float p) {
    return std::isnan(p) ? 0.0f : std::clamp(p, 0.0f, 1.0f) * PROTECT_ENERGY;
}

// after PhotoCraft (crates/algo/src/seam.rs energy)
std::vector<float> seamEnergy(int w, int h, int ch, const std::vector<float>& img) {
    std::vector<float> e((size_t)w * h, 0.0f);
    if (w <= 0 || h <= 0 || ch <= 0) return e;
    for (int y = 0; y < h; ++y) {
        const int yu = std::max(0, y - 1), yd = std::min(h - 1, y + 1);
        for (int x = 0; x < w; ++x) {
            const int xl = std::max(0, x - 1), xr = std::min(w - 1, x + 1);
            const size_t c0 = ((size_t)y * w + x) * ch;
            const size_t cL = ((size_t)y * w + xl) * ch, cR = ((size_t)y * w + xr) * ch;
            const size_t cU = ((size_t)yu * w + x) * ch, cD = ((size_t)yd * w + x) * ch;
            float s = 0.0f;
            for (int c = 0; c < ch; ++c) {
                const float v = img[c0 + c];
                s += std::fabs(img[cR + c] - v) + std::fabs(v - img[cL + c]);
                s += std::fabs(img[cD + c] - v) + std::fabs(v - img[cU + c]);
            }
            const float val = s * 0.5f;
            e[(size_t)y * w + x] = std::isnan(val) ? std::numeric_limits<float>::infinity() : val;
        }
    }
    return e;
}

// after PhotoCraft (crates/algo/src/seam.rs find_seam)
std::vector<int> findVerticalSeam(int w, int h, const std::vector<float>& energy) {
    std::vector<int> seam(std::max(0, h), 0);
    if (w <= 0 || h <= 0 || (int)energy.size() < w * h) return seam;
    std::vector<float> cost((size_t)w * h, 0.0f);
    memcpy(cost.data(), energy.data(), (size_t)w * sizeof(float));
    for (int y = 1; y < h; ++y) {
        const float* up = &cost[(size_t)(y - 1) * w];
        const float* er = &energy[(size_t)y * w];
        float* cur = &cost[(size_t)y * w];
        for (int x = 0; x < w; ++x) {
            float best = up[x];
            if (x > 0 && up[x - 1] < best) best = up[x - 1];
            if (x + 1 < w && up[x + 1] < best) best = up[x + 1];
            cur[x] = best + er[x];
        }
    }
    const float* last = &cost[(size_t)(h - 1) * w];
    int bestX = 0;
    for (int x = 1; x < w; ++x) if (last[x] < last[bestX]) bestX = x;
    for (int y = h - 1; y >= 0; --y) {
        seam[y] = bestX;
        if (y > 0) {
            const float* up = &cost[(size_t)(y - 1) * w];
            int nx = bestX;
            float bv = up[bestX];
            if (bestX > 0 && up[bestX - 1] < bv) { bv = up[bestX - 1]; nx = bestX - 1; }
            if (bestX + 1 < w && up[bestX + 1] < bv) { nx = bestX + 1; }
            bestX = nx;
        }
    }
    return seam;
}

// after PhotoCraft (crates/algo/src/seam.rs skin_mask) — Kovač, Peer, Solina EUROCON 2003
std::vector<float> skinToneMask(int w, int h, int ch, const std::vector<float>& img) {
    std::vector<float> m((size_t)w * h, 0.0f);
    if (ch < 3) return m;
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        const float r = img[i * ch + 0] * 255.0f;
        const float g = img[i * ch + 1] * 255.0f;
        const float b = img[i * ch + 2] * 255.0f;
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
        if (r > 95.0f && g > 40.0f && b > 20.0f && mx - mn > 15.0f && std::fabs(r - g) > 15.0f && r > g && r > b) {
            m[i] = 1.0f;
        }
    }
    return m;
}

// after PhotoCraft (crates/algo/src/seam.rs resize_bilinear)
std::vector<float> resizeBilinearF(int w, int h, int ch, const std::vector<float>& img, int nw, int nh) {
    std::vector<float> out((size_t)nw * nh * ch, 0.0f);
    if (w <= 0 || h <= 0 || nw <= 0 || nh <= 0 || ch <= 0) return out;
    for (int y = 0; y < nh; ++y) {
        const float fy = std::clamp(((y + 0.5f) * (float)h / (float)nh) - 0.5f, 0.0f, (float)(h - 1));
        const int y0 = (int)std::floor(fy), y1 = std::min(y0 + 1, h - 1);
        const float ty = fy - y0;
        for (int x = 0; x < nw; ++x) {
            const float fx = std::clamp(((x + 0.5f) * (float)w / (float)nw) - 0.5f, 0.0f, (float)(w - 1));
            const int x0 = (int)std::floor(fx), x1 = std::min(x0 + 1, w - 1);
            const float tx = fx - x0;
            for (int c = 0; c < ch; ++c) {
                const float p00 = img[((size_t)y0 * w + x0) * ch + c];
                const float p10 = img[((size_t)y0 * w + x1) * ch + c];
                const float p01 = img[((size_t)y1 * w + x0) * ch + c];
                const float p11 = img[((size_t)y1 * w + x1) * ch + c];
                const float top = p00 + (p10 - p00) * tx;
                const float bot = p01 + (p11 - p01) * tx;
                out[((size_t)y * nw + x) * ch + c] = top + (bot - top) * ty;
            }
        }
    }
    return out;
}

static std::vector<float> transposeF(int w, int h, int ch, const std::vector<float>& img) {
    std::vector<float> out((size_t)w * h * ch);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            memcpy(&out[((size_t)x * h + y) * ch], &img[((size_t)y * w + x) * ch], (size_t)ch * sizeof(float));
    return out;
}

// after PhotoCraft (crates/algo/src/seam.rs carve_width_with)
static std::vector<float> carveWidthF(int w, int h, int ch, const std::vector<float>& img,
                                      const std::vector<float>* protect, int newW) {
    newW = std::max(1, newW);
    if (w <= 0 || h <= 0 || ch <= 0 || newW == w) return img;
    if (newW < w) {
        std::vector<float> cur = img;
        std::vector<float> curP;
        if (protect && (int)protect->size() >= w * h) curP.assign(protect->begin(), protect->begin() + (size_t)w * h);
        int cw = w;
        while (cw > newW) {
            auto e = seamEnergy(cw, h, ch, cur);
            if (!curP.empty()) for (size_t i = 0; i < e.size(); ++i) e[i] += protectEnergy(curP[i]);
            const auto seam = findVerticalSeam(cw, h, e);
            const int nw = cw - 1;
            std::vector<float> next((size_t)nw * h * ch);
            std::vector<float> nextP;
            if (!curP.empty()) nextP.resize((size_t)nw * h);
            for (int y = 0; y < h; ++y) {
                const int sx = seam[y];
                const float* sr = &cur[(size_t)y * cw * ch];
                float* dr = &next[(size_t)y * nw * ch];
                if (sx > 0) memcpy(dr, sr, (size_t)sx * ch * sizeof(float));
                if (sx < nw) memcpy(dr + (size_t)sx * ch, sr + (size_t)(sx + 1) * ch, (size_t)(nw - sx) * ch * sizeof(float));
                if (!curP.empty()) {
                    const float* sp = &curP[(size_t)y * cw];
                    float* dp = &nextP[(size_t)y * nw];
                    if (sx > 0) memcpy(dp, sp, (size_t)sx * sizeof(float));
                    if (sx < nw) memcpy(dp + sx, sp + sx + 1, (size_t)(nw - sx) * sizeof(float));
                }
            }
            cur = std::move(next);
            curP = std::move(nextP);
            cw = nw;
        }
        return cur;
    }
    // Enlarge in rounds of at most cw/2 seams (PhotoCraft seam.rs)
    std::vector<float> cur = img;
    std::vector<float> curP;
    if (protect && (int)protect->size() >= w * h) curP.assign(protect->begin(), protect->begin() + (size_t)w * h);
    int cw = w;
    while (cw < newW) {
        const int k = std::min(newW - cw, std::max(1, cw / 2));
        // Track original column index on shrinking copy
        std::vector<float> tmp = cur, tmpP = curP;
        std::vector<int> origCol((size_t)cw * h);
        for (int y = 0; y < h; ++y) for (int x = 0; x < cw; ++x) origCol[(size_t)y * cw + x] = x;
        int tw = cw;
        std::vector<std::vector<int>> dup(h);
        for (int step = 0; step < k && tw > 0; ++step) {
            auto e = seamEnergy(tw, h, ch, tmp);
            if (!tmpP.empty()) for (size_t i = 0; i < e.size(); ++i) e[i] += protectEnergy(tmpP[i]);
            const auto seam = findVerticalSeam(tw, h, e);
            for (int y = 0; y < h; ++y) dup[y].push_back(origCol[(size_t)y * tw + seam[y]]);
            if (tw == 1) break;
            const int ntw = tw - 1;
            std::vector<float> ntmp((size_t)ntw * h * ch), ntmpP;
            std::vector<int> ncol((size_t)ntw * h);
            if (!tmpP.empty()) ntmpP.resize((size_t)ntw * h);
            for (int y = 0; y < h; ++y) {
                const int sx = seam[y];
                for (int x = 0, dx = 0; x < tw; ++x) {
                    if (x == sx) continue;
                    memcpy(&ntmp[((size_t)y * ntw + dx) * ch], &tmp[((size_t)y * tw + x) * ch], (size_t)ch * sizeof(float));
                    ncol[(size_t)y * ntw + dx] = origCol[(size_t)y * tw + x];
                    if (!tmpP.empty()) ntmpP[(size_t)y * ntw + dx] = tmpP[(size_t)y * tw + x];
                    ++dx;
                }
            }
            tmp = std::move(ntmp); tmpP = std::move(ntmpP); origCol = std::move(ncol); tw = ntw;
        }
        const int added = dup.empty() ? 0 : (int)dup[0].size();
        if (added == 0) break;
        const int nw = cw + added;
        std::vector<float> out((size_t)nw * h * ch);
        std::vector<float> outP;
        if (!curP.empty()) outP.resize((size_t)nw * h);
        for (int y = 0; y < h; ++y) {
            auto& drow = dup[y];
            std::sort(drow.begin(), drow.end());
            int dx = 0;
            size_t di = 0;
            for (int x = 0; x < cw; ++x) {
                memcpy(&out[((size_t)y * nw + dx) * ch], &cur[((size_t)y * cw + x) * ch], (size_t)ch * sizeof(float));
                if (!curP.empty()) outP[(size_t)y * nw + dx] = curP[(size_t)y * cw + x];
                ++dx;
                while (di < drow.size() && drow[di] == x) {
                    const int xr = std::min(x + 1, cw - 1);
                    for (int c = 0; c < ch; ++c) {
                        out[((size_t)y * nw + dx) * ch + c] =
                            0.5f * (cur[((size_t)y * cw + x) * ch + c] + cur[((size_t)y * cw + xr) * ch + c]);
                    }
                    if (!curP.empty()) outP[(size_t)y * nw + dx] = curP[(size_t)y * cw + x];
                    ++dx; ++di;
                }
            }
        }
        cur = std::move(out); curP = std::move(outP); cw = nw;
    }
    return cur;
}

// after PhotoCraft (crates/algo/src/seam.rs carve)
std::vector<float> seamCarve(int w, int h, int ch, const std::vector<float>& img,
                             const std::vector<float>* protect, int newW, int newH) {
    newW = std::max(1, newW);
    newH = std::max(1, newH);
    auto wide = carveWidthF(w, h, ch, img, protect, newW);
    if (newH == h) return wide;
    std::vector<float> protT;
    const std::vector<float>* protTPtr = nullptr;
    if (protect && (int)protect->size() >= w * h) {
        auto resampled = resizeBilinearF(w, h, 1, *protect, newW, h);
        protT = transposeF(newW, h, 1, resampled);
        protTPtr = &protT;
    }
    auto t = transposeF(newW, h, ch, wide);
    auto tall = carveWidthF(h, newW, ch, t, protTPtr, newH);
    return transposeF(newH, newW, ch, tall);
}

bool contentAwareScaleLayer(Doc& d, int newW, int newH, float amountPct, bool protectSkin, bool protectMask) {
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText() || l.img.w <= 0 || l.img.h <= 0) return false;
    newW = std::clamp(newW, 1, 8192);
    newH = std::clamp(newH, 1, 8192);
    const int w = l.img.w, h = l.img.h;
    std::vector<float> buf((size_t)w * h * 4);
    for (size_t i = 0; i < (size_t)w * h * 4; ++i) buf[i] = l.img.px[i] / 255.0f;
    std::vector<float> prot((size_t)w * h, 0.0f);
    bool hasProt = false;
    if (protectSkin) {
        auto sm = skinToneMask(w, h, 4, buf);
        for (size_t i = 0; i < prot.size(); ++i) prot[i] = std::max(prot[i], sm[i]);
        hasProt = true;
    }
    if (protectMask && l.hasMask && l.mask.size() == (size_t)w * h) {
        for (size_t i = 0; i < prot.size(); ++i) prot[i] = std::max(prot[i], l.mask[i] / 255.0f);
        hasProt = true;
    }
    const float amt = std::clamp(amountPct, 0.0f, 100.0f) * 0.01f;
    std::vector<float> out;
    if (amt <= 0.0f) {
        out = resizeBilinearF(w, h, 4, buf, newW, newH);
    } else if (amt >= 1.0f) {
        out = seamCarve(w, h, 4, buf, hasProt ? &prot : nullptr, newW, newH);
    } else {
        auto carved = seamCarve(w, h, 4, buf, hasProt ? &prot : nullptr, newW, newH);
        auto plain = resizeBilinearF(w, h, 4, buf, newW, newH);
        out.resize(carved.size());
        for (size_t i = 0; i < out.size(); ++i) out[i] = plain[i] + (carved[i] - plain[i]) * amt;
    }
    l.img = Image(newW, newH);
    for (size_t i = 0; i < (size_t)newW * newH * 4; ++i) l.img.px[i] = to8(out[i]);
    if (l.hasMask) {
        std::vector<float> mf((size_t)w * h);
        for (size_t i = 0; i < mf.size(); ++i) mf[i] = l.mask[i] / 255.0f;
        auto rm = resizeBilinearF(w, h, 1, mf, newW, newH);
        l.mask.resize((size_t)newW * newH);
        for (size_t i = 0; i < l.mask.size(); ++i) l.mask[i] = to8(rm[i]);
    }
    return true;
}

// =================================================================================================
// 5. Puppet Warp (ARAP Mesh Deformation), after PhotoCraft (crates/algo/src/puppet.rs)
// =================================================================================================

static inline double dist2D(const std::array<double, 2>& a, const std::array<double, 2>& b) {
    const double dx = a[0] - b[0], dy = a[1] - b[1];
    return dx * dx + dy * dy;
}

// after PhotoCraft (crates/algo/src/puppet.rs build_mesh)
PuppetMesh buildPuppetMesh(const Image& img, int density, double expansion) {
    PuppetMesh mesh;
    if (img.w <= 0 || img.h <= 0) return mesh;
    int x0 = img.w, y0 = img.h, x1 = 0, y1 = 0;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x)
            if (img.at(x, y)[3] > 12) {
                x0 = std::min(x0, x); y0 = std::min(y0, y);
                x1 = std::max(x1, x + 1); y1 = std::max(y1, y + 1);
            }
    if (x1 <= x0 || y1 <= y0) return mesh;
    const double cells = density == PUPPET_FEWER ? 12.0 : (density == PUPPET_MORE ? 32.0 : 20.0);
    const double longSide = (double)std::max(x1 - x0, y1 - y0);
    const double step = std::max(1.5, longSide / cells);
    mesh.spacing = step;

    const int pad = (int)std::ceil(std::max(0.0, expansion)) + 2;
    const int bx0 = x0 - pad, by0 = y0 - pad;
    const int bw = (x1 - x0) + 2 * pad, bh = (y1 - y0) + 2 * pad;
    std::vector<uint8_t> cov((size_t)bw * bh, 0);
    for (int y = 0; y < bh; ++y) {
        const int sy = by0 + y;
        if (sy < 0 || sy >= img.h) continue;
        for (int x = 0; x < bw; ++x) {
            const int sx = bx0 + x;
            if (sx >= 0 && sx < img.w && img.at(sx, sy)[3] > 12) cov[(size_t)y * bw + x] = 1;
        }
    }
    const auto dOut = edt2d(cov, 1, bw, bh);
    const auto dIn = edt2d(cov, 0, bw, bh);
    auto fieldAt = [&](double px, double py) -> double {
        const int ix = std::clamp((int)std::floor(px) - bx0, 0, bw - 1);
        const int iy = std::clamp((int)std::floor(py) - by0, 0, bh - 1);
        const size_t idx = (size_t)iy * bw + ix;
        const double sd = cov[idx] ? -(std::sqrt(dIn[idx]) - 0.5) : (std::sqrt(dOut[idx]) - 0.5);
        return sd - expansion;
    };

    const double gx0 = x0 - std::max(0.0, expansion) - step * 0.5;
    const double gy0 = y0 - std::max(0.0, expansion) - step * 0.5;
    const int nx = std::max(1, (int)std::ceil((x1 - x0 + 2.0 * std::max(0.0, expansion) + step) / step));
    const int ny = std::max(1, (int)std::ceil((y1 - y0 + 2.0 * std::max(0.0, expansion) + step) / step));
    std::vector<int> vid((size_t)(nx + 1) * (ny + 1), -1);
    auto getOrAdd = [&](int ix, int iy) {
        int& id = vid[(size_t)iy * (nx + 1) + ix];
        if (id < 0) {
            id = (int)mesh.verts.size();
            mesh.verts.push_back({gx0 + ix * step, gy0 + iy * step});
        }
        return id;
    };
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const std::array<double, 2> c00 = {gx0 + i * step, gy0 + j * step};
            const std::array<double, 2> c10 = {gx0 + (i + 1) * step, gy0 + j * step};
            const std::array<double, 2> c11 = {gx0 + (i + 1) * step, gy0 + (j + 1) * step};
            const std::array<double, 2> c01 = {gx0 + i * step, gy0 + (j + 1) * step};
            auto addTri = [&](int ax, int ay, int bx, int by, int cx, int cy,
                              const std::array<double, 2>& pa, const std::array<double, 2>& pb, const std::array<double, 2>& pc) {
                const double cxp = (pa[0] + pb[0] + pc[0]) / 3.0;
                const double cyp = (pa[1] + pb[1] + pc[1]) / 3.0;
                if (fieldAt(cxp, cyp) <= 0.0 || fieldAt(pa[0], pa[1]) <= 0.0 ||
                    fieldAt(pb[0], pb[1]) <= 0.0 || fieldAt(pc[0], pc[1]) <= 0.0) {
                    const int va = getOrAdd(ax, ay), vb = getOrAdd(bx, by), vc = getOrAdd(cx, cy);
                    mesh.tris.push_back({va, vb, vc});
                }
            };
            addTri(i, j, i + 1, j, i + 1, j + 1, c00, c10, c11);
            addTri(i, j, i + 1, j + 1, i, j + 1, c00, c11, c01);
        }
    }
    return mesh;
}

static void barycentric(const std::array<double, 2>& p,
                        const std::array<double, 2>& a, const std::array<double, 2>& b, const std::array<double, 2>& c,
                        double w[3]) {
    const double det = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    if (std::abs(det) < 1e-12) { w[0] = w[1] = w[2] = 1.0 / 3.0; return; }
    w[1] = ((p[0] - a[0]) * (c[1] - a[1]) - (p[1] - a[1]) * (c[0] - a[0])) / det;
    w[2] = ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])) / det;
    w[0] = 1.0 - w[1] - w[2];
}

// Sparse SPD solver using Jacobi-preconditioned Conjugate Gradient (exact for ARAP global step)
struct SparseRow {
    std::vector<std::pair<int, double>> cols;
    void add(int j, double v) {
        for (auto& kv : cols) if (kv.first == j) { kv.second += v; return; }
        cols.push_back({j, v});
    }
};

static void solveSpdPcg(const std::vector<SparseRow>& A, const std::vector<double>& b, std::vector<double>& x) {
    const int n = (int)A.size();
    std::vector<double> r(n), z(n), p(n), Ap(n), invDiag(n, 1.0);
    for (int i = 0; i < n; ++i) {
        double diag = 0.0;
        for (const auto& kv : A[i].cols) if (kv.first == i) { diag = kv.second; break; }
        invDiag[i] = std::abs(diag) > 1e-12 ? (1.0 / diag) : 1.0;
    }
    auto matVec = [&](const std::vector<double>& v, std::vector<double>& out) {
        for (int i = 0; i < n; ++i) {
            double s = 0.0;
            for (const auto& kv : A[i].cols) s += kv.second * v[kv.first];
            out[i] = s;
        }
    };
    matVec(x, Ap);
    double rz = 0.0;
    for (int i = 0; i < n; ++i) {
        r[i] = b[i] - Ap[i];
        z[i] = invDiag[i] * r[i];
        p[i] = z[i];
        rz += r[i] * z[i];
    }
    const int maxIt = std::min(600, std::max(60, n * 2));
    for (int it = 0; it < maxIt && rz > 1e-14; ++it) {
        matVec(p, Ap);
        double pAp = 0.0;
        for (int i = 0; i < n; ++i) pAp += p[i] * Ap[i];
        if (pAp <= 1e-18) break;
        const double alpha = rz / pAp;
        double rzNew = 0.0;
        for (int i = 0; i < n; ++i) {
            x[i] += alpha * p[i];
            r[i] -= alpha * Ap[i];
            z[i] = invDiag[i] * r[i];
            rzNew += r[i] * z[i];
        }
        const double beta = rzNew / rz;
        for (int i = 0; i < n; ++i) p[i] = z[i] + beta * p[i];
        rz = rzNew;
    }
}

// after PhotoCraft (crates/algo/src/puppet.rs PuppetSolver::new / local / global / solve)
bool solvePuppetMesh(const PuppetMesh& mesh, const PuppetWarpOpts& opts,
                     std::vector<std::array<double, 2>>& outDeformed, std::vector<double>* outEnergies) {
    const int nv = (int)mesh.verts.size();
    const int nt = (int)mesh.tris.size();
    outDeformed = mesh.verts;
    if (outEnergies) outEnergies->clear();
    if (nv == 0 || nt == 0 || opts.pins.empty()) return true;

    // Cotangent weights per triangle (clamped >= 0.01)
    std::vector<std::array<double, 3>> w(nt);
    for (int t = 0; t < nt; ++t) {
        const auto& tr = mesh.tris[t];
        for (int k = 0; k < 3; ++k) {
            const auto& o = mesh.verts[tr[k]];
            const auto& a = mesh.verts[tr[(k + 1) % 3]];
            const auto& b = mesh.verts[tr[(k + 2) % 3]];
            const double ux = a[0] - o[0], uy = a[1] - o[1];
            const double vx = b[0] - o[0], vy = b[1] - o[1];
            const double cross = std::abs(ux * vy - uy * vx);
            const double dot = ux * vx + uy * vy;
            w[t][k] = cross > 1e-12 ? std::max(0.01, 0.5 * dot / cross) : 0.01;
        }
    }

    // Bind each pin to its containing or nearest triangle
    struct BoundPin { int verts[3]; double bary[3]; int tri; };
    std::vector<BoundPin> bound;
    std::vector<std::vector<int>> pinTris(opts.pins.size());
    for (size_t pi = 0; pi < opts.pins.size(); ++pi) {
        const std::array<double, 2> ps = {opts.pins[pi].src[0], opts.pins[pi].src[1]};
        int bestT = 0; double bestD = std::numeric_limits<double>::max();
        double bestB[3] = {1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0};
        for (int t = 0; t < nt; ++t) {
            const auto& tr = mesh.tris[t];
            double bw[3];
            barycentric(ps, mesh.verts[tr[0]], mesh.verts[tr[1]], mesh.verts[tr[2]], bw);
            if (bw[0] >= -1e-6 && bw[1] >= -1e-6 && bw[2] >= -1e-6) {
                bestT = t; memcpy(bestB, bw, sizeof bestB); bestD = 0.0; break;
            }
            const std::array<double, 2> ctr = {
                (mesh.verts[tr[0]][0] + mesh.verts[tr[1]][0] + mesh.verts[tr[2]][0]) / 3.0,
                (mesh.verts[tr[0]][1] + mesh.verts[tr[1]][1] + mesh.verts[tr[2]][1]) / 3.0
            };
            const double d2 = dist2D(ps, ctr);
            if (d2 < bestD) { bestD = d2; bestT = t; bestB[0] = bestB[1] = bestB[2] = 1.0 / 3.0; }
        }
        BoundPin bp;
        bp.tri = bestT;
        for (int k = 0; k < 3; ++k) { bp.verts[k] = mesh.tris[bestT][k]; bp.bary[k] = bestB[k]; }
        bound.push_back(bp);
        pinTris[pi].push_back(bestT);
    }

    // Connected components: anchor components without a pin
    std::vector<std::vector<int>> adj(nv);
    for (const auto& tr : mesh.tris) {
        for (int k = 0; k < 3; ++k) {
            adj[tr[k]].push_back(tr[(k + 1) % 3]);
            adj[tr[k]].push_back(tr[(k + 2) % 3]);
        }
    }
    std::vector<int> comp(nv, -1);
    int nComps = 0;
    for (int i = 0; i < nv; ++i) {
        if (comp[i] >= 0) continue;
        std::vector<int> stk = {i};
        comp[i] = nComps;
        while (!stk.empty()) {
            int u = stk.back(); stk.pop_back();
            for (int v : adj[u]) if (comp[v] < 0) { comp[v] = nComps; stk.push_back(v); }
        }
        ++nComps;
    }
    std::vector<bool> compHasPin(nComps, false);
    for (const auto& bp : bound) compHasPin[comp[bp.verts[0]]] = true;

    constexpr double PIN_WEIGHT = 1e4;
    std::vector<SparseRow> A(nv);
    for (int t = 0; t < nt; ++t) {
        const auto& tr = mesh.tris[t];
        for (int k = 0; k < 3; ++k) {
            const int i = tr[(k + 1) % 3], j = tr[(k + 2) % 3];
            const double wt = w[t][k];
            A[i].add(i, wt); A[j].add(j, wt);
            A[i].add(j, -wt); A[j].add(i, -wt);
        }
    }
    for (const auto& bp : bound) {
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                A[bp.verts[a]].add(bp.verts[b], PIN_WEIGHT * bp.bary[a] * bp.bary[b]);
    }
    for (int i = 0; i < nv; ++i) {
        if (!compHasPin[comp[i]]) A[i].add(i, PIN_WEIGHT);
    }

    auto localStep = [&](const std::vector<std::array<double, 2>>& v, int mode) {
        std::vector<std::array<double, 4>> rots(nt);
        for (int t = 0; t < nt; ++t) {
            const auto& tr = mesh.tris[t];
            double s0 = 0, s1 = 0, s2 = 0, s3 = 0, norm = 0;
            for (int k = 0; k < 3; ++k) {
                const int i = tr[(k + 1) % 3], j = tr[(k + 2) % 3];
                const double dx = v[i][0] - v[j][0], dy = v[i][1] - v[j][1];
                const double ex = mesh.verts[i][0] - mesh.verts[j][0], ey = mesh.verts[i][1] - mesh.verts[j][1];
                const double wt = w[t][k];
                s0 += wt * dx * ex; s1 += wt * dx * ey; s2 += wt * dy * ex; s3 += wt * dy * ey;
                norm += wt * (ex * ex + ey * ey);
            }
            const double c = s0 + s3, sn = s2 - s1;
            const double th = std::atan2(sn, c);
            double sc = 1.0;
            if (mode == PUPPET_NORMAL) sc = std::sqrt(std::hypot(c, sn) / std::max(1e-12, norm));
            else if (mode == PUPPET_DISTORT) sc = std::hypot(c, sn) / std::max(1e-12, norm);
            if (!std::isfinite(sc) || sc <= 0.0) sc = 1.0;
            const double sth = std::sin(th), cth = std::cos(th);
            rots[t] = {sc * cth, -sc * sth, sc * sth, sc * cth};
        }
        for (size_t pi = 0; pi < opts.pins.size(); ++pi) {
            if (!opts.pins[pi].hasRotate) continue;
            const double rad = opts.pins[pi].rotateDeg * PI / 180.0;
            const double s = std::sin(rad), c = std::cos(rad);
            for (int t : pinTris[pi]) rots[t] = {c, -s, s, c};
        }
        return rots;
    };

    auto globalStep = [&](const std::vector<std::array<double, 4>>& rots, std::vector<std::array<double, 2>>& v) {
        std::vector<double> bx(nv, 0.0), by(nv, 0.0);
        for (int t = 0; t < nt; ++t) {
            const auto& tr = mesh.tris[t];
            const auto& r = rots[t];
            for (int k = 0; k < 3; ++k) {
                const int i = tr[(k + 1) % 3], j = tr[(k + 2) % 3];
                const double ex = mesh.verts[i][0] - mesh.verts[j][0], ey = mesh.verts[i][1] - mesh.verts[j][1];
                const double rx = r[0] * ex + r[1] * ey, ry = r[2] * ex + r[3] * ey;
                const double wt = w[t][k];
                bx[i] += wt * rx; by[i] += wt * ry;
                bx[j] -= wt * rx; by[j] -= wt * ry;
            }
        }
        for (size_t pi = 0; pi < bound.size(); ++pi) {
            const auto& bp = bound[pi];
            for (int k = 0; k < 3; ++k) {
                bx[bp.verts[k]] += PIN_WEIGHT * bp.bary[k] * opts.pins[pi].dst[0];
                by[bp.verts[k]] += PIN_WEIGHT * bp.bary[k] * opts.pins[pi].dst[1];
            }
        }
        for (int i = 0; i < nv; ++i) {
            if (!compHasPin[comp[i]]) {
                bx[i] += PIN_WEIGHT * mesh.verts[i][0];
                by[i] += PIN_WEIGHT * mesh.verts[i][1];
            }
        }
        std::vector<double> sx(nv), sy(nv);
        for (int i = 0; i < nv; ++i) { sx[i] = v[i][0]; sy[i] = v[i][1]; }
        solveSpdPcg(A, bx, sx);
        solveSpdPcg(A, by, sy);
        for (int i = 0; i < nv; ++i) { v[i][0] = sx[i]; v[i][1] = sy[i]; }
    };

    // Initial harmonic solve with R = I
    std::vector<std::array<double, 4>> rInit(nt, {1.0, 0.0, 0.0, 1.0});
    globalStep(rInit, outDeformed);
    const int iters = std::clamp(opts.iterations, 1, 80);
    for (int it = 0; it < iters; ++it) {
        auto rots = localStep(outDeformed, opts.mode);
        globalStep(rots, outDeformed);
        if (outEnergies) {
            auto rigid = localStep(outDeformed, PUPPET_RIGID);
            double e = 0.0;
            for (int t = 0; t < nt; ++t) {
                const auto& tr = mesh.tris[t];
                const auto& r = rigid[t];
                for (int k = 0; k < 3; ++k) {
                    const int i = tr[(k + 1) % 3], j = tr[(k + 2) % 3];
                    const double dx = outDeformed[i][0] - outDeformed[j][0], dy = outDeformed[i][1] - outDeformed[j][1];
                    const double ex = mesh.verts[i][0] - mesh.verts[j][0], ey = mesh.verts[i][1] - mesh.verts[j][1];
                    const double rx = r[0] * ex + r[1] * ey, ry = r[2] * ex + r[3] * ey;
                    e += w[t][k] * ((dx - rx) * (dx - rx) + (dy - ry) * (dy - ry));
                }
            }
            outEnergies->push_back(e);
        }
    }
    return true;
}

static void rasterizeTexturedTriangles(const Image& src, Image& dst, int ox, int oy,
                                       const std::vector<std::array<double, 2>>& dstVerts,
                                       const std::vector<std::array<double, 2>>& srcVerts,
                                       const std::vector<std::array<int, 3>>& tris,
                                       const std::vector<int>& order) {
    for (int tIdx : order) {
        const auto& tr = tris[tIdx];
        const auto& d0 = dstVerts[tr[0]], &d1 = dstVerts[tr[1]], &d2 = dstVerts[tr[2]];
        const auto& s0 = srcVerts[tr[0]], &s1 = srcVerts[tr[1]], &s2 = srcVerts[tr[2]];
        const double det = (d1[0] - d0[0]) * (d2[1] - d0[1]) - (d1[1] - d0[1]) * (d2[0] - d0[0]);
        if (std::abs(det) < 1e-9) continue;
        const int minX = std::max(0, (int)std::floor(std::min({d0[0], d1[0], d2[0]})) - ox);
        const int maxX = std::min(dst.w - 1, (int)std::ceil(std::max({d0[0], d1[0], d2[0]})) - ox);
        const int minY = std::max(0, (int)std::floor(std::min({d0[1], d1[1], d2[1]})) - oy);
        const int maxY = std::min(dst.h - 1, (int)std::ceil(std::max({d0[1], d1[1], d2[1]})) - oy);
        for (int y = minY; y <= maxY; ++y) {
            const double py = (double)(y + oy) + 0.5;
            for (int x = minX; x <= maxX; ++x) {
                const double px = (double)(x + ox) + 0.5;
                const double w1 = ((px - d0[0]) * (d2[1] - d0[1]) - (py - d0[1]) * (d2[0] - d0[0])) / det;
                const double w2 = ((d1[0] - d0[0]) * (py - d0[1]) - (d1[1] - d0[1]) * (px - d0[0])) / det;
                const double w0 = 1.0 - w1 - w2;
                if (w0 < -1e-4 || w1 < -1e-4 || w2 < -1e-4) continue;
                const double sx = w0 * s0[0] + w1 * s1[0] + w2 * s2[0];
                const double sy = w0 * s0[1] + w1 * s1[1] + w2 * s2[1];
                uint8_t pxCol[4];
                sampleBicubicPremul(src, sx, sy, pxCol);
                if (pxCol[3] > 0) memcpy(dst.at(x, y), pxCol, 4);
            }
        }
    }
}

Image renderPuppetWarp(const Image& src, const PuppetMesh& mesh,
                       const std::vector<std::array<double, 2>>& deformed, const std::vector<PuppetPin>& pins) {
    Image dst(src.w, src.h);
    if (mesh.tris.empty() || deformed.size() != mesh.verts.size()) return src;
    std::vector<int> order(mesh.tris.size());
    std::iota(order.begin(), order.end(), 0);
    if (!pins.empty()) {
        std::vector<int> tDepth(mesh.tris.size(), 0);
        for (size_t t = 0; t < mesh.tris.size(); ++t) {
            const auto& tr = mesh.tris[t];
            const std::array<double, 2> ctr = {
                (mesh.verts[tr[0]][0] + mesh.verts[tr[1]][0] + mesh.verts[tr[2]][0]) / 3.0,
                (mesh.verts[tr[0]][1] + mesh.verts[tr[1]][1] + mesh.verts[tr[2]][1]) / 3.0
            };
            int bestP = 0; double bestD = std::numeric_limits<double>::max();
            for (size_t pi = 0; pi < pins.size(); ++pi) {
                const double d2 = dist2D({pins[pi].src[0], pins[pi].src[1]}, ctr);
                if (d2 < bestD) { bestD = d2; bestP = (int)pi; }
            }
            tDepth[t] = pins[bestP].depth;
        }
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return tDepth[a] < tDepth[b]; });
    }
    rasterizeTexturedTriangles(src, dst, 0, 0, deformed, mesh.verts, mesh.tris, order);
    return dst;
}

bool applyPuppetWarpLayer(Doc& d, const PuppetWarpOpts& opts) {
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return false;
    expandToCanvas(d, l);
    const auto mesh = buildPuppetMesh(l.img, opts.density, opts.expansion);
    if (mesh.tris.empty()) return false;
    std::vector<std::array<double, 2>> deformed;
    if (!solvePuppetMesh(mesh, opts, deformed)) return false;
    l.img = renderPuppetWarp(l.img, mesh, deformed, opts.pins);
    return true;
}

// =================================================================================================
// 6. Perspective Warp, after PhotoCraft (crates/algo/src/perspective.rs)
// =================================================================================================

std::pair<double, double> PerspHomography::apply(double x, double y) const {
    const double w = m[6] * x + m[7] * y + m[8];
    if (std::abs(w) < 1e-12) return {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()};
    return {(m[0] * x + m[1] * y + m[2]) / w, (m[3] * x + m[4] * y + m[5]) / w};
}

bool PerspHomography::invert(PerspHomography& out) const {
    const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], i = m[8];
    const double A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    const double D = -(b * i - c * h), E = a * i - c * g, F = -(a * h - b * g);
    const double G = b * f - c * e, H = -(a * f - c * d), I = a * e - b * d;
    const double det = a * A + b * B + c * C;
    if (std::abs(det) < 1e-14) return false;
    const double inv = 1.0 / det;
    out.m[0] = A * inv; out.m[1] = D * inv; out.m[2] = G * inv;
    out.m[3] = B * inv; out.m[4] = E * inv; out.m[5] = H * inv;
    out.m[6] = C * inv; out.m[7] = F * inv; out.m[8] = I * inv;
    return true;
}

bool PerspHomography::rectToQuad(double x0, double y0, double x1, double y1,
                                 const std::array<std::array<double, 2>, 4>& q, PerspHomography& out) {
    const double sx[4] = {x0, x1, x1, x0};
    const double sy[4] = {y0, y0, y1, y1};
    double A[8][9] = {};
    for (int i = 0; i < 4; ++i) {
        const double x = sx[i], y = sy[i], u = q[i][0], v = q[i][1];
        A[2 * i][0] = x; A[2 * i][1] = y; A[2 * i][2] = 1;
        A[2 * i][6] = -u * x; A[2 * i][7] = -u * y; A[2 * i][8] = u;
        A[2 * i + 1][3] = x; A[2 * i + 1][4] = y; A[2 * i + 1][5] = 1;
        A[2 * i + 1][6] = -v * x; A[2 * i + 1][7] = -v * y; A[2 * i + 1][8] = v;
    }
    for (int col = 0; col < 8; ++col) {
        int piv = col;
        for (int r = col + 1; r < 8; ++r) if (std::abs(A[r][col]) > std::abs(A[piv][col])) piv = r;
        if (std::abs(A[piv][col]) < 1e-12) return false;
        if (piv != col) for (int k = col; k < 9; ++k) std::swap(A[col][k], A[piv][k]);
        const double d = A[col][col];
        for (int k = col; k < 9; ++k) A[col][k] /= d;
        for (int r = 0; r < 8; ++r) {
            if (r == col) continue;
            const double f = A[r][col];
            for (int k = col; k < 9; ++k) A[r][k] -= f * A[col][k];
        }
    }
    for (int k = 0; k < 8; ++k) out.m[k] = A[k][8];
    out.m[8] = 1.0;
    return true;
}

static constexpr double LINK_EPS = 0.5;

std::vector<std::vector<std::pair<int, int>>> linkedPerspCorners(const std::vector<PerspPlane>& planes) {
    std::vector<std::vector<std::pair<int, int>>> groups;
    for (int pi = 0; pi < (int)planes.size(); ++pi) {
        for (int ci = 0; ci < 4; ++ci) {
            const auto& c = planes[pi].src[ci];
            int found = -1;
            for (int gi = 0; gi < (int)groups.size(); ++gi) {
                const auto& o = planes[groups[gi][0].first].src[groups[gi][0].second];
                if (std::abs(o[0] - c[0]) <= LINK_EPS && std::abs(o[1] - c[1]) <= LINK_EPS) { found = gi; break; }
            }
            if (found >= 0) groups[found].push_back({pi, ci});
            else groups.push_back({{pi, ci}});
        }
    }
    return groups;
}

void unifyPerspPlanes(std::vector<PerspPlane>& planes) {
    for (const auto& g : linkedPerspCorners(planes)) {
        if (g.size() < 2) continue;
        double sx = 0, sy = 0, dx = 0, dy = 0;
        const double inv = 1.0 / (double)g.size();
        for (const auto& pc : g) {
            sx += planes[pc.first].src[pc.second][0] * inv;
            sy += planes[pc.first].src[pc.second][1] * inv;
            dx += planes[pc.first].dst[pc.second][0] * inv;
            dy += planes[pc.first].dst[pc.second][1] * inv;
        }
        for (const auto& pc : g) {
            planes[pc.first].src[pc.second] = {sx, sy};
            planes[pc.first].dst[pc.second] = {dx, dy};
        }
    }
}

void straightenPerspPlanes(std::vector<PerspPlane>& planes, int mode) {
    unifyPerspPlanes(planes);
    const auto groups = linkedPerspCorners(planes);
    auto groupOf = [&](int p, int c) {
        for (int gi = 0; gi < (int)groups.size(); ++gi)
            for (const auto& pc : groups[gi]) if (pc.first == p && pc.second == c) return gi;
        return 0;
    };
    std::vector<std::array<double, 2>> pos(groups.size());
    for (size_t gi = 0; gi < groups.size(); ++gi) pos[gi] = planes[groups[gi][0].first].dst[groups[gi][0].second];
    for (int p = 0; p < (int)planes.size(); ++p) {
        for (int k = 0; k < 4; ++k) {
            const int a = groupOf(p, k), b = groupOf(p, (k + 1) % 4);
            const double dx = std::abs(pos[b][0] - pos[a][0]);
            const double dy = std::abs(pos[b][1] - pos[a][1]);
            if (dy <= dx && (mode == STRAIGHT_HORIZ || mode == STRAIGHT_AUTO)) {
                const double y = 0.5 * (pos[a][1] + pos[b][1]);
                pos[a][1] = pos[b][1] = y;
            } else if (dx < dy && (mode == STRAIGHT_VERT || mode == STRAIGHT_AUTO)) {
                const double x = 0.5 * (pos[a][0] + pos[b][0]);
                pos[a][0] = pos[b][0] = x;
            }
        }
    }
    for (size_t gi = 0; gi < groups.size(); ++gi)
        for (const auto& pc : groups[gi]) planes[pc.first].dst[pc.second] = pos[gi];
}

static double distToQuad(const std::array<std::array<double, 2>, 4>& q, double px, double py) {
    double best = std::numeric_limits<double>::max();
    for (int k = 0; k < 4; ++k) {
        const auto& a = q[k], &b = q[(k + 1) % 4];
        const double dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
        const double t = l2 > 0.0 ? std::clamp(((px - a[0]) * dx + (py - a[1]) * dy) / l2, 0.0, 1.0) : 0.0;
        best = std::min(best, std::hypot(a[0] + t * dx - px, a[1] + t * dy - py));
    }
    return best;
}

bool PerspMap::build(const std::vector<PerspPlane>& in) {
    planes.clear();
    if (in.empty()) return false;
    auto ps = in;
    unifyPerspPlanes(ps);
    auto nearPt = [](const std::array<double, 2>& a, const std::array<double, 2>& b) {
        return std::abs(a[0] - b[0]) <= LINK_EPS && std::abs(a[1] - b[1]) <= LINK_EPS;
    };
    planes.resize(ps.size());
    for (size_t i = 0; i < ps.size(); ++i) {
        Entry& e = planes[i];
        if (!PerspHomography::rectToQuad(0, 0, 1, 1, ps[i].src, e.src)) return false;
        if (!e.src.invert(e.srcInv)) return false;
        if (!PerspHomography::rectToQuad(0, 0, 1, 1, ps[i].dst, e.dst)) return false;
        e.quad = ps[i].src;
        for (int k = 0; k < 4; ++k) {
            e.shared[k] = -1;
            const auto& a = ps[i].src[k], &b = ps[i].src[(k + 1) % 4];
            for (size_t j = 0; j < ps.size(); ++j) {
                if (j == i) continue;
                for (int m = 0; m < 4; ++m) {
                    const auto& c = ps[j].src[m], &d = ps[j].src[(m + 1) % 4];
                    if ((nearPt(a, c) && nearPt(b, d)) || (nearPt(a, d) && nearPt(b, c))) {
                        e.shared[k] = (int)j;
                        break;
                    }
                }
                if (e.shared[k] >= 0) break;
            }
        }
    }
    return true;
}

std::pair<double, double> PerspMap::map(double x, double y) const {
    int bestI = 0; double bestD = std::numeric_limits<double>::max(), bestU = 0, bestV = 0;
    for (int i = 0; i < (int)planes.size(); ++i) {
        const auto uv = planes[i].srcInv.apply(x, y);
        if (uv.first >= -1e-9 && uv.first <= 1.0 + 1e-9 && uv.second >= -1e-9 && uv.second <= 1.0 + 1e-9) {
            bestI = i; bestU = uv.first; bestV = uv.second; bestD = 0.0; break;
        }
        const double d = distToQuad(planes[i].quad, x, y);
        if (d < bestD) { bestD = d; bestI = i; bestU = uv.first; bestV = uv.second; }
    }
    const Entry& pm = planes[bestI];
    auto out = pm.dst.apply(bestU, bestV);
    if (!std::isfinite(out.first) || !std::isfinite(out.second)) return {x, y};
    const double cu = std::clamp(bestU, 0.0, 1.0), cv = std::clamp(bestV, 0.0, 1.0);
    for (int k = 0; k < 4; ++k) {
        const int j = pm.shared[k];
        if (j < 0) continue;
        double eu = 0, ev = 0, wt = 0;
        if (k == 0) { eu = cu; ev = 0.0; wt = 1.0 - cv; }
        else if (k == 1) { eu = 1.0; ev = cv; wt = cu; }
        else if (k == 2) { eu = cu; ev = 1.0; wt = cv; }
        else { eu = 0.0; ev = cv; wt = 1.0 - cu; }
        if (wt <= 0.0) continue;
        const auto mine = pm.dst.apply(eu, ev);
        const auto q = pm.src.apply(eu, ev);
        const auto ouv = planes[j].srcInv.apply(q.first, q.second);
        const auto theirs = planes[j].dst.apply(ouv.first, ouv.second);
        out.first += wt * (0.5 * (mine.first + theirs.first) - mine.first);
        out.second += wt * (0.5 * (mine.second + theirs.second) - mine.second);
    }
    return out;
}

template <typename Fn>
static Image warpForwardMesh(const Image& src, Fn&& mapFn) {
    const int nx = std::clamp(src.w / 6, 8, 96);
    const int ny = std::clamp(src.h / 6, 8, 96);
    const int w1 = nx + 1;
    std::vector<std::array<double, 2>> dstV((size_t)w1 * (ny + 1));
    std::vector<std::array<double, 2>> srcV((size_t)w1 * (ny + 1));
    for (int j = 0; j <= ny; ++j) {
        const double sy = (double)src.h * j / ny;
        for (int i = 0; i <= nx; ++i) {
            const double sx = (double)src.w * i / nx;
            const auto dxy = mapFn(sx, sy);
            srcV[(size_t)j * w1 + i] = {sx, sy};
            dstV[(size_t)j * w1 + i] = {dxy.first, dxy.second};
        }
    }
    std::vector<std::array<int, 3>> tris;
    tris.reserve((size_t)nx * ny * 2);
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const int a = j * w1 + i;
            tris.push_back({a, a + 1, a + w1 + 1});
            tris.push_back({a, a + w1 + 1, a + w1});
        }
    }
    std::vector<int> order(tris.size());
    std::iota(order.begin(), order.end(), 0);
    Image dst(src.w, src.h);
    rasterizeTexturedTriangles(src, dst, 0, 0, dstV, srcV, tris, order);
    return dst;
}

bool applyPerspectiveWarpLayer(Doc& d, const std::vector<PerspPlane>& planes) {
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return false;
    PerspMap pmap;
    if (!pmap.build(planes)) return false;
    expandToCanvas(d, l);
    l.img = warpForwardMesh(l.img, [&](double x, double y) { return pmap.map(x, y); });
    return true;
}

// =================================================================================================
// 7. Transform presets & Warp, after PhotoCraft (crates/engine/src/cmd/extra_cmds.rs, warp.rs)
// =================================================================================================

bool applyTransformRecord(Doc& d, const TransformRecord& rec) {
    Layer& l = d.cur();
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return false;
    if (rec.kind == XF_FLIP_H) { flipLayer(d, true); return true; }
    if (rec.kind == XF_FLIP_V) { flipLayer(d, false); return true; }
    if (rec.kind == XF_ROTATE_180) {
        const int w = l.img.w, h = l.img.h;
        Image out(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                memcpy(out.at(w - 1 - x, h - 1 - y), l.img.at(x, y), 4);
        l.img = std::move(out);
        if (l.hasMask) {
            std::vector<uint8_t> m(l.mask.size());
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) m[(size_t)(h - 1 - y) * w + (w - 1 - x)] = l.mask[(size_t)y * w + x];
            l.mask = std::move(m);
        }
        return true;
    }
    if (rec.kind == XF_ROTATE_90_CW || rec.kind == XF_ROTATE_90_CCW) {
        const bool cw = (rec.kind == XF_ROTATE_90_CW);
        const int w = l.img.w, h = l.img.h;
        const int cx = l.x + w / 2, cy = l.y + h / 2;
        Image out(h, w);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int nx = cw ? (h - 1 - y) : y;
                const int ny = cw ? x : (w - 1 - x);
                memcpy(out.at(nx, ny), l.img.at(x, y), 4);
            }
        l.img = std::move(out);
        if (l.hasMask) {
            std::vector<uint8_t> m((size_t)w * h);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const int nx = cw ? (h - 1 - y) : y;
                    const int ny = cw ? x : (w - 1 - x);
                    m[(size_t)ny * h + nx] = l.mask[(size_t)y * w + x];
                }
            l.mask = std::move(m);
        }
        l.x = cx - l.img.w / 2;
        l.y = cy - l.img.h / 2;
        return true;
    }
    if (rec.kind == XF_AFFINE) {
        expandToCanvas(d, l);
        const double cx = d.w * 0.5, cy = d.h * 0.5;
        const double rad = rec.rotateDeg * PI / 180.0;
        const double co = std::cos(rad), sn = std::sin(rad);
        const double kx = std::tan(std::clamp(rec.skewX, -75.0f, 75.0f) * PI / 180.0);
        const double ky = std::tan(std::clamp(rec.skewY, -75.0f, 75.0f) * PI / 180.0);
        const double sx = std::max(0.05, (double)rec.scaleX);
        const double sy = std::max(0.05, (double)rec.scaleY);
        l.img = warpForwardMesh(l.img, [&](double x, double y) -> std::pair<double, double> {
            double ux = (x - cx) * sx, uy = (y - cy) * sy;
            double sx2 = ux + kx * uy, sy2 = ky * ux + uy;
            return {cx + co * sx2 - sn * sy2, cy + sn * sx2 + co * sy2};
        });
        return true;
    }
    if (rec.kind == XF_QUAD) {
        expandToCanvas(d, l);
        std::array<std::array<double, 2>, 4> dstQ = {{
            {rec.quad[0] * d.w, rec.quad[1] * d.h},
            {rec.quad[2] * d.w, rec.quad[3] * d.h},
            {rec.quad[4] * d.w, rec.quad[5] * d.h},
            {rec.quad[6] * d.w, rec.quad[7] * d.h},
        }};
        PerspHomography H;
        if (!PerspHomography::rectToQuad(0, 0, d.w, d.h, dstQ, H)) return false;
        l.img = warpForwardMesh(l.img, [&](double x, double y) { return H.apply(x, y); });
        return true;
    }
    if (rec.kind == XF_WARP_PRESET) {
        expandToCanvas(d, l);
        const double b = std::clamp((double)rec.warpBend, -1.0, 1.0);
        const int preset = rec.warpPreset;
        l.img = warpForwardMesh(l.img, [&](double x, double y) -> std::pair<double, double> {
            const double u = (x / std::max(1, d.w)) * 2.0 - 1.0; // -1..1
            const double v = (y / std::max(1, d.h)) * 2.0 - 1.0;
            double du = 0.0, dv = 0.0;
            switch (preset) {
                case 1: // Arc
                    dv = -b * 0.45 * (1.0 - u * u);
                    du = b * 0.15 * u * v;
                    break;
                case 2: // Arch
                    dv = -b * 0.45 * (1.0 - u * u);
                    break;
                case 3: // Bulge
                    dv = b * 0.35 * v * (1.0 - u * u);
                    du = b * 0.12 * u * (1.0 - v * v);
                    break;
                case 4: // Flag
                    dv = b * 0.30 * std::sin(u * PI);
                    break;
                case 5: // Wave
                    dv = b * 0.25 * std::sin(u * 2.0 * PI);
                    break;
                case 6: // Fish
                    dv = b * 0.30 * v * std::cos(u * PI * 0.5) + b * 0.15 * std::sin(u * PI);
                    break;
                case 7: // Inflate
                {
                    const double r2 = std::min(1.0, u * u + v * v);
                    const double f = b * 0.35 * (1.0 - r2);
                    du = u * f; dv = v * f;
                    break;
                }
                case 8: // Twist
                {
                    const double r = std::hypot(u, v);
                    const double ang = b * 1.4 * std::max(0.0, 1.0 - r);
                    const double co = std::cos(ang), sn = std::sin(ang);
                    return {(co * u - sn * v + 1.0) * 0.5 * d.w, (sn * u + co * v + 1.0) * 0.5 * d.h};
                }
                default: break;
            }
            return {((u + du) + 1.0) * 0.5 * d.w, ((v + dv) + 1.0) * 0.5 * d.h};
        });
        return true;
    }
    return false;
}

// =================================================================================================
// 8. Find and Replace Text, after PhotoCraft (crates/engine/src/cmd/edit_menu_cmds.rs)
// =================================================================================================

static bool isWordChar(unsigned char c) { return std::isalnum(c) || c == '_'; }

int findAndReplaceText(Doc& d, const std::string& findStr, const std::string& replaceStr,
                       bool caseSensitive, bool wholeWord, int& layersTouched) {
    layersTouched = 0;
    if (findStr.empty()) return 0;
    std::string needle = findStr;
    if (!caseSensitive) for (char& c : needle) c = (char)std::tolower((unsigned char)c);
    int total = 0;
    for (Layer& l : d.layers) {
        if (!l.isText()) continue;
        std::string hay = l.text.str;
        std::string cmp = hay;
        if (!caseSensitive) for (char& c : cmp) c = (char)std::tolower((unsigned char)c);
        std::vector<size_t> hits;
        size_t pos = 0;
        while ((pos = cmp.find(needle, pos)) != std::string::npos) {
            bool ok = true;
            if (wholeWord) {
                if (pos > 0 && isWordChar((unsigned char)hay[pos - 1])) ok = false;
                if (pos + needle.size() < hay.size() && isWordChar((unsigned char)hay[pos + needle.size()])) ok = false;
            }
            if (ok) { hits.push_back(pos); pos += needle.size(); }
            else ++pos;
        }
        if (hits.empty()) continue;
        // Replace right-to-left so run byte offsets stay consistent via replaceText
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
            l.text.replaceText(*it, *it + findStr.size(), replaceStr);
            ++total;
        }
        renderFill(d, l);
        ++layersTouched;
    }
    return total;
}

// =================================================================================================
// 9. Define Brush Preset, after PhotoCraft (crates/engine/src/cmd/edit_menu_cmds.rs)
// =================================================================================================

bool defineBrushPresetFromDoc(const Doc& d, const std::string& name, CustomBrushTip& out) {
    out = {};
    const Rect r = d.hasSel() ? d.selBounds().clip(d.w, d.h) : Rect{0, 0, d.w, d.h};
    if (r.empty()) return false;
    Image flat(d.w, d.h);
    composite(d, flat, {0, 0, d.w, d.h}, false);
    const int rw = std::min(r.x1 - r.x0, 512), rh = std::min(r.y1 - r.y0, 512);
    out.name = name.empty() ? "Custom Brush" : name;
    out.w = rw; out.h = rh;
    out.alpha.resize((size_t)rw * rh, 0);
    bool any = false;
    for (int y = 0; y < rh; ++y) {
        for (int x = 0; x < rw; ++x) {
            const int sx = r.x0 + (x * (r.x1 - r.x0)) / rw;
            const int sy = r.y0 + (y * (r.y1 - r.y0)) / rh;
            const uint8_t* p = flat.at(sx, sy);
            const float a = (p[3] / 255.0f) * (d.selAt(sx, sy) / 255.0f);
            const float luma = (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.0f;
            // Photoshop rule: darker pixels = higher brush opacity, modulated by alpha
            const uint8_t density = to8((1.0f - luma) * a);
            out.alpha[(size_t)y * rw + x] = density;
            if (density > 0) any = true;
        }
    }
    return any;
}

// =================================================================================================
// 10. Assign Profile & Convert to Profile (after PhotoCraft crates/engine/src/cmd/color_cmds.rs)
// =================================================================================================

bool assignDocProfile(Doc& d, const std::string& profileId, const std::vector<uint8_t>& iccBytes, std::string& err) {
    if (profileId == "none") {
        d.iccProfileId = "none";
        d.iccProfileName = "Untagged RGB";
        d.iccProfileBytes.clear();
        d.dirty = true;
        return true;
    }
    if (!iccBytes.empty()) {
        IccLut::Profile prof;
        if (!IccLut::parseProfile(iccBytes.data(), iccBytes.size(), prof, err)) return false;
        if (prof.colorSpace != IccLut::CS_RGB) {
            err = "profile '" + prof.description + "' is not an RGB profile";
            return false;
        }
        d.iccProfileId = "custom";
        d.iccProfileName = prof.description.empty() ? "Custom ICC Profile" : prof.description;
        d.iccProfileBytes = iccBytes;
        d.dirty = true;
        return true;
    }
    const int bi = IccLut::builtinProfileFromId(profileId);
    if (bi < 0) {
        err = "unknown built-in profile: " + profileId;
        return false;
    }
    d.iccProfileId = IccLut::builtinProfileId(bi);
    d.iccProfileName = IccLut::builtinProfileName(bi);
    d.iccProfileBytes.clear();
    d.dirty = true;
    return true;
}

bool convertDocProfile(Doc& d, const std::string& dstProfileId, const std::vector<uint8_t>& dstIccBytes,
                       int intent, bool bpc, bool flattenFirst, bool dither, std::string& err) {
    IccLut::Profile srcProf, dstProf;
    if (!IccLut::resolveProfile(d.iccProfileId, d.iccProfileBytes, srcProf, err)) return false;
    std::string finalId = dstProfileId;
    std::string finalName;
    if (!dstIccBytes.empty()) {
        if (!IccLut::parseProfile(dstIccBytes.data(), dstIccBytes.size(), dstProf, err)) return false;
        if (dstProf.colorSpace != IccLut::CS_RGB) {
            err = "destination profile '" + dstProf.description + "' is not an RGB profile";
            return false;
        }
        finalId = "custom";
        finalName = dstProf.description.empty() ? "Custom ICC Profile" : dstProf.description;
    } else {
        const int bi = IccLut::builtinProfileFromId(dstProfileId);
        if (bi < 0) {
            err = "unknown destination profile: " + dstProfileId;
            return false;
        }
        dstProf = IccLut::makeBuiltinProfile(bi);
        finalId = IccLut::builtinProfileId(bi);
        finalName = IccLut::builtinProfileName(bi);
    }

    IccLut::ColorTransform xf;
    if (!IccLut::buildTransform(srcProf, dstProf, intent, bpc, xf, err)) return false;

    if (flattenFirst && d.layers.size() > 1) {
        flatten(d);
    }

    auto convertColor3 = [&](float c[3]) {
        float out[3];
        xf.evalRgb(c, out);
        c[0] = out[0]; c[1] = out[1]; c[2] = out[2];
    };

    for (Layer& l : d.layers) {
        if (l.isAdjust()) continue;
        if (l.isFill()) {
            if (l.fill.kind == FILL_SOLID) {
                convertColor3(l.fill.colour);
            } else if (l.fill.kind == FILL_GRADIENT) {
                convertColor3(l.fill.colour);
                convertColor3(l.fill.colour2);
            }
            if (l.isShape() && l.shape.strokeOn) convertColor3(l.shape.stroke);
            renderFill(d, l);
        } else {
            if (l.img.w > 0 && l.img.h > 0 && !l.img.px.empty()) {
                IccLut::convertRgba8(xf, l.img.px.data(), l.img.w, l.img.h, dither);
            }
            if (l.isSmart && l.smartSrc.w > 0 && l.smartSrc.h > 0 && !l.smartSrc.px.empty()) {
                IccLut::convertRgba8(xf, l.smartSrc.px.data(), l.smartSrc.w, l.smartSrc.h, dither);
            }
        }
    }

    d.iccProfileId = finalId;
    d.iccProfileName = finalName;
    d.iccProfileBytes = dstIccBytes;
    d.dirty = true;
    return true;
}

} // namespace MenuEdit
