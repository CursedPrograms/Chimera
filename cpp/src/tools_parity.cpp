// Chimera - Tools parity algorithms & option helpers ported from PhotoCraft.
#include "tools_parity.h"
#include "blend.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ToolsParity {

static constexpr double kPi = 3.14159265358979323846;

// ---- Eyedropper sampling (after PhotoCraft crates/engine/src/cmd/sample_cmds.rs) ----

static bool validSampleSize(int sz) {
    for (int v : SAMPLE_SIZES) if (v == sz) return true;
    return false;
}

// after sample_cmds.rs sample_rect
Rect sampleRect(double x, double y, int size, Rect canvas) {
    if (!std::isfinite(x) || !std::isfinite(y) || !validSampleSize(size) || canvas.empty()) return {0, 0, 0, 0};
    const int px = (int)std::floor(x), py = (int)std::floor(y);
    if (px < canvas.x0 || px >= canvas.x1 || py < canvas.y0 || py >= canvas.y1) return {0, 0, 0, 0};
    const int r = size / 2;
    const Rect sq{px - r, py - r, px + r + 1, py + r + 1};
    return sq.clip(canvas.x1, canvas.y1);
}

// after sample_cmds.rs sample_rect_at (#11751)
Rect sampleRectAt(double x, double y, int size, double zoom, Rect canvas) {
    const Rect centred = sampleRect(x, y, size, canvas);
    if (centred.empty()) return centred;
    if (!std::isfinite(zoom) || zoom <= 0.0 || zoom > 1.0 || size == 1) return centred;
    const int px = (int)std::floor(x), py = (int)std::floor(y);
    const int side = (int)std::clamp(std::round((double)(size + 1) / zoom), (double)(size + 1), (double)SAMPLE_MAX_ZOOM_BOX);
    const int before = (side + 1) / 2 - 1;
    const int x0 = px - before, y0 = py - before;
    const Rect sq{std::max(canvas.x0, x0), std::max(canvas.y0, y0), std::min(canvas.x1, x0 + side), std::min(canvas.y1, y0 + side)};
    return sq;
}

// after sample_cmds.rs sampled_document + average
bool sampleColorAt(const Doc& d, double x, double y, int sampleSize, int sampleLayers, bool maskTarget, double zoom, uint8_t outRgb[3]) {
    if (d.w <= 0 || d.h <= 0 || d.layers.empty()) return false;
    const Rect box = sampleRectAt(x, y, sampleSize, zoom, {0, 0, d.w, d.h});
    if (box.empty()) return false;
    const int bw = box.x1 - box.x0, bh = box.y1 - box.y0;
    Image patch;
    int offX = 0, offY = 0;

    if (sampleLayers == SAMPLE_CURRENT) {
        patch = Image(bw, bh);
        const int ai = std::clamp(d.active, 0, (int)d.layers.size() - 1);
        const Layer& L = d.layers[ai];
        for (int py = 0; py < bh; ++py) {
            const int cy = box.y0 + py;
            const int ly = cy - L.y;
            if (ly < 0 || ly >= L.img.h) continue;
            for (int px = 0; px < bw; ++px) {
                const int cx = box.x0 + px;
                const int lx = cx - L.x;
                if (lx < 0 || lx >= L.img.w) continue;
                const uint8_t* src = L.img.at(lx, ly);
                uint8_t a = src[3];
                if (L.hasMask && L.maskOn && L.mask.size() == (size_t)L.img.w * L.img.h)
                    a = (uint8_t)((a * L.mask[(size_t)ly * L.img.w + lx] + 127) / 255);
                if (L.hasVectorMask && L.vectorMaskOn)
                    a = (uint8_t)((a * L.vectorMaskAt(cx, cy) + 127) / 255);
                uint8_t* dst = patch.at(px, py);
                dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = a;
            }
        }
    } else if (sampleLayers == SAMPLE_ALL) {
        composite(d, patch, box, false);
        offX = box.x0; offY = box.y0;
    } else {
        // Filtered composite: Current & Below, and/or No Adjustments
        Doc tmp = d;
        const bool cutAbove = (sampleLayers == SAMPLE_CURRENT_AND_BELOW || sampleLayers == SAMPLE_CURRENT_AND_BELOW_NO_ADJUSTMENTS);
        const bool noAdj = (sampleLayers == SAMPLE_ALL_NO_ADJUSTMENTS || sampleLayers == SAMPLE_CURRENT_AND_BELOW_NO_ADJUSTMENTS);
        for (int i = 0; i < (int)tmp.layers.size(); ++i) {
            if (cutAbove && i > d.active) tmp.layers[i].visible = false;
            if (noAdj && tmp.layers[i].isAdjust()) tmp.layers[i].visible = false;
        }
        composite(tmp, patch, box, false);
        offX = box.x0; offY = box.y0;
    }

    // Alpha-weighted average (after sample_cmds.rs average)
    double sr = 0.0, sg = 0.0, sb = 0.0, sa = 0.0;
    for (int py = 0; py < bh; ++py) {
        for (int px = 0; px < bw; ++px) {
            const uint8_t* p = patch.at(offX + px, offY + py);
            const double a = p[3] / 255.0;
            if (a <= 0.0) continue;
            sr += (p[0] / 255.0) * a;
            sg += (p[1] / 255.0) * a;
            sb += (p[2] / 255.0) * a;
            sa += a;
        }
    }
    if (sa <= 0.0) return false;
    double r = sr / sa, g = sg / sa, b = sb / sa;
    if (maskTarget) {
        // Rec.709 gray conversion (after eyedropper_ui.rs mask_sampling_sets_gray_swatches)
        const double gray = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        r = g = b = gray;
    }
    outRgb[0] = (uint8_t)std::clamp((int)std::lround(r * 255.0), 0, 255);
    outRgb[1] = (uint8_t)std::clamp((int)std::lround(g * 255.0), 0, 255);
    outRgb[2] = (uint8_t)std::clamp((int)std::lround(b * 255.0), 0, 255);
    return true;
}

// ---- Marquee Fixed Ratio / Fixed Size (after PhotoCraft panels/options_bar.rs) ----

Rect computeMarqueeRect(float sx, float sy, float cx, float cy, int style, float fixedW, float fixedH, bool shift, bool alt) {
    if (style == MARQUEE_FIXED_SIZE) {
        const int w = std::max(1, (int)std::lround(fixedW));
        const int h = std::max(1, (int)std::lround(fixedH));
        const int x0 = (int)std::lround(alt ? cx - w * 0.5f : cx);
        const int y0 = (int)std::lround(alt ? cy - h * 0.5f : cy);
        return {x0, y0, x0 + w, y0 + h};
    }
    float dx = cx - sx, dy = cy - sy;
    if (style == MARQUEE_FIXED_RATIO && fixedW > 0.0f && fixedH > 0.0f) {
        const float ratio = fixedW / fixedH;
        const float adx = std::fabs(dx), ady = std::fabs(dy);
        if (adx / std::max(1e-5f, ratio) <= ady) dy = std::copysign(adx / ratio, dy >= 0 ? 1.0f : -1.0f);
        else dx = std::copysign(ady * ratio, dx >= 0 ? 1.0f : -1.0f);
    } else if (shift) {
        const float side = std::max(std::fabs(dx), std::fabs(dy));
        dx = std::copysign(side, dx >= 0 ? 1.0f : -1.0f);
        dy = std::copysign(side, dy >= 0 ? 1.0f : -1.0f);
    }
    float x0, y0, x1, y1;
    if (alt) {
        x0 = sx - std::fabs(dx); x1 = sx + std::fabs(dx);
        y0 = sy - std::fabs(dy); y1 = sy + std::fabs(dy);
    } else {
        x0 = std::min(sx, sx + dx); x1 = std::max(sx, sx + dx);
        y0 = std::min(sy, sy + dy); y1 = std::max(sy, sy + dy);
    }
    return {(int)std::lround(x0), (int)std::lround(y0), (int)std::lround(x1), (int)std::lround(y1)};
}

// ---- Move tool Auto-Select (after PhotoCraft canvas/move_ui.rs) ----

int autoSelectLayerAt(const Doc& d, int x, int y, bool selectGroup, int& outGroupId) {
    outGroupId = 0;
    if (x < 0 || y < 0 || x >= d.w || y >= d.h) return -1;
    for (int i = (int)d.layers.size() - 1; i >= 0; --i) {
        const Layer& L = d.layers[i];
        if (!layerShown(d, i) || L.isAdjust()) continue;
        // Skip synthetic artboard Background shape if another layer isn't hit? Keep it selectable only if nothing above it hits.
        const int lx = x - L.x, ly = y - L.y;
        if (lx < 0 || ly < 0 || lx >= L.img.w || ly >= L.img.h) continue;
        uint8_t a = L.img.at(lx, ly)[3];
        if (L.hasMask && L.maskOn && L.mask.size() == (size_t)L.img.w * L.img.h)
            a = (uint8_t)((a * L.mask[(size_t)ly * L.img.w + lx] + 127) / 255);
        if (L.hasVectorMask && L.vectorMaskOn)
            a = (uint8_t)((a * L.vectorMaskAt(x, y) + 127) / 255);
        if (a > 0) {
            if (selectGroup && L.groupId != 0) {
                // Walk up to top-level non-artboard group (or direct group)
                int gid = L.groupId;
                for (int guard = 0; guard < 1000; ++guard) {
                    auto it = std::find_if(d.groups.begin(), d.groups.end(), [gid](const LayerGroup& g) { return g.id == gid; });
                    if (it == d.groups.end() || it->parentId == 0) break;
                    if (artboardByGroupId(d, it->parentId) >= 0) break;
                    gid = it->parentId;
                }
                outGroupId = gid;
            }
            return i;
        }
    }
    return -1;
}

// ---- Brush / Pencil / Eraser parity ----

float eraserBlockSize(float zoom) {
    return std::max(1.0f, 16.0f / std::max(0.01f, zoom));
}

bool shouldEraseToHistory(bool eraseToHistoryOpt, bool altHeld) {
    return eraseToHistoryOpt != altHeld;
}

bool shouldPencilAutoErase(const Doc& d, int x, int y, const uint8_t fg[3]) {
    if (d.layers.empty() || d.editMask) return false;
    const int ai = std::clamp(d.active, 0, (int)d.layers.size() - 1);
    const Layer& L = d.layers[ai];
    const int lx = x - L.x, ly = y - L.y;
    if (lx < 0 || ly < 0 || lx >= L.img.w || ly >= L.img.h) return false;
    const uint8_t* p = L.img.at(lx, ly);
    return p[3] >= 250 && std::abs((int)p[0] - fg[0]) <= 1 && std::abs((int)p[1] - fg[1]) <= 1 && std::abs((int)p[2] - fg[2]) <= 1;
}

// after PhotoCraft (crates/ui-egui/src/tools/symmetry_ui.rs)
std::vector<std::pair<float, float>> symmetryPoints(float x, float y, float cx, float cy, int mode, int radialCount) {
    std::vector<std::pair<float, float>> pts;
    pts.push_back({x, y});
    const float dx = x - cx, dy = y - cy;
    switch (mode) {
    case SYM_VERTICAL:
        pts.push_back({cx - dx, y});
        break;
    case SYM_HORIZONTAL:
        pts.push_back({x, cy - dy});
        break;
    case SYM_DUAL_AXIS:
        pts.push_back({cx - dx, y});
        pts.push_back({x, cy - dy});
        pts.push_back({cx - dx, cy - dy});
        break;
    case SYM_DIAGONAL:
        pts.push_back({cx + dy, cy + dx});
        break;
    case SYM_RADIAL: {
        const int n = std::clamp(radialCount, 2, 12);
        for (int k = 1; k < n; ++k) {
            const double ang = (2.0 * kPi * k) / n;
            const double c = std::cos(ang), s = std::sin(ang);
            pts.push_back({(float)(cx + dx * c - dy * s), (float)(cy + dx * s + dy * c)});
        }
        break;
    }
    case SYM_MANDALA: {
        const int n = std::clamp(radialCount, 2, 12);
        for (int k = 0; k < n; ++k) {
            const double ang = (2.0 * kPi * k) / n;
            const double c = std::cos(ang), s = std::sin(ang);
            if (k > 0) pts.push_back({(float)(cx + dx * c - dy * s), (float)(cy + dx * s + dy * c)});
            // Mirror across axis then rotate
            const float mx = -dx, my = dy;
            pts.push_back({(float)(cx + mx * c - my * s), (float)(cy + mx * s + my * c)});
        }
        break;
    }
    default: break;
    }
    return pts;
}

// Extended stroke supporting Flow, BlendMode, and Block Eraser
Rect strokeToEx(Doc& d, Stroke& s, float x, float y, float size, float hardness, float opacity, float flow,
                int blendMode, const uint8_t rgb[3], bool erase, bool blockMode, bool first) {
    if (!erase && blendMode == BM_Normal && flow >= 0.999f && !blockMode) {
        return strokeTo(d, s, x, y, size, hardness, opacity, rgb, false, first);
    }
    if (erase && flow >= 0.999f && !blockMode) {
        return strokeTo(d, s, x, y, size, hardness, opacity, rgb, true, first);
    }
    Layer& l = d.cur();
    Work& o = s.orig;
    const float r = std::max(0.5f, size * 0.5f);
    const float step = std::max(1.0f, blockMode ? r * 0.5f : r * 0.25f);
    const float fl = std::clamp(flow, 0.01f, 1.0f);
    const float op = std::clamp(opacity, 0.01f, 1.0f);
    const float cr = rgb[0] / 255.0f, cg = rgb[1] / 255.0f, cb = rgb[2] / 255.0f;
    Rect dirty{d.w, d.h, 0, 0};

    auto dab = [&](float px, float py) {
        const int x0 = std::max(0, (int)std::floor(px - r) - o.ox);
        const int y0 = std::max(0, (int)std::floor(py - r) - o.oy);
        const int x1 = std::min(o.w, (int)std::ceil(px + r) - o.ox);
        const int y1 = std::min(o.h, (int)std::ceil(py + r) - o.oy);
        if (x0 >= x1 || y0 >= y1) return;
        dirty = dirty.unite({x0 + o.ox, y0 + o.oy, x1 + o.ox, y1 + o.oy});
        for (int ty = y0; ty < y1; ++ty) {
            for (int tx = x0; tx < x1; ++tx) {
                float a = 0.0f;
                if (blockMode) {
                    const float dx = std::fabs((tx + o.ox + 0.5f) - px);
                    const float dy = std::fabs((ty + o.oy + 0.5f) - py);
                    a = (dx <= r && dy <= r) ? 1.0f : 0.0f;
                } else {
                    const float dist = std::hypot((tx + o.ox + 0.5f) - px, (ty + o.oy + 0.5f) - py) / r;
                    if (dist >= 1.0f) continue;
                    const float t = hardness >= 0.999f ? 1.0f : std::clamp((1.0f - dist) / std::max(0.001f, 1.0f - hardness), 0.0f, 1.0f);
                    a = t * t * (3.0f - 2.0f * t);
                }
                if (a <= 0.0f) continue;
                const int cx = tx + o.ox, cy = ty + o.oy;
                const float sel = d.hasSel() ? d.sel[(size_t)cy * d.w + cx] / 255.0f : 1.0f;
                if (sel <= 0.0f) continue;
                float& cov = s.cover[(size_t)ty * o.w + tx];
                const float dabAlpha = a * (blockMode ? 1.0f : fl) * sel;
                cov = cov + (1.0f - cov) * dabAlpha;
                const float k = std::clamp(cov * (blockMode ? 1.0f : op), 0.0f, 1.0f);
                const float* bp = o.at(tx, ty);
                if (o.mask) {
                    const float v = bp[0] + ((erase ? 0.0f : cr) - bp[0]) * k;
                    l.mask[(size_t)ty * o.w + tx] = to8(v);
                } else if (erase) {
                    uint8_t* dst = l.img.at(tx, ty);
                    dst[0] = to8(bp[0]); dst[1] = to8(bp[1]); dst[2] = to8(bp[2]);
                    dst[3] = to8(bp[3] * (1.0f - k));
                } else {
                    float out[4] = {bp[0], bp[1], bp[2], bp[3]};
                    const float src[4] = {cr, cg, cb, k};
                    compositePixel(blendMode, out, src, cx, cy);
                    uint8_t* dst = l.img.at(tx, ty);
                    for (int c = 0; c < 4; ++c) dst[c] = to8(out[c]);
                }
            }
        }
    };

    if (first) {
        s.lastX = x; s.lastY = y; s.rest = 0.0f;
        dab(x, y);
    } else {
        const float dx = x - s.lastX, dy = y - s.lastY, len = std::hypot(dx, dy);
        if (len > 0.0f) {
            float pos = step - s.rest;
            while (pos <= len) {
                dab(s.lastX + dx * (pos / len), s.lastY + dy * (pos / len));
                pos += step;
            }
            s.rest = len - (pos - step);
            s.lastX = x; s.lastY = y;
        }
    }
    if (!dirty.empty()) d.dirty = true;
    return dirty;
}

// ---- Paint Bucket extended (Pattern + Blend Mode + Anti-alias) ----

void bucketFillEx(Doc& d, int x, int y, const uint8_t rgba[4], const Image* pattern,
                  int tolerance, bool contiguous, bool sampleAll, bool antiAlias, float opacity, int blendMode) {
    if (!pattern && blendMode == BM_Normal && !antiAlias) {
        bucketFill(d, x, y, rgba, tolerance, contiguous, sampleAll, opacity);
        return;
    }
    std::vector<uint8_t> region = shapeWand(d, x, y, tolerance, contiguous, sampleAll);
    if (antiAlias && region.size() == (size_t)d.w * d.h) {
        // 3×3 soft edge anti-aliasing on boundary pixels
        std::vector<uint8_t> aa = region;
        for (int py = 1; py < d.h - 1; ++py) {
            for (int px = 1; px < d.w - 1; ++px) {
                const size_t i = (size_t)py * d.w + px;
                const int sum = region[i - d.w - 1] + region[i - d.w] + region[i - d.w + 1] +
                                region[i - 1] + region[i] * 2 + region[i + 1] +
                                region[i + d.w - 1] + region[i + d.w] + region[i + d.w + 1];
                if (region[i] == 255 && sum < 255 * 10) aa[i] = (uint8_t)(sum / 10);
            }
        }
        region.swap(aa);
    }
    const bool hasSel = d.hasSel();
    Work orig = getWork(d), res = orig;
    const float op = std::clamp(opacity, 0.0f, 1.0f);
    for (int ly = 0; ly < res.h; ++ly) {
        const int cy = ly + res.oy;
        if (cy < 0 || cy >= d.h) continue;
        for (int lx = 0; lx < res.w; ++lx) {
            const int cx = lx + res.ox;
            if (cx < 0 || cx >= d.w) continue;
            const size_t ci = (size_t)cy * d.w + cx;
            float m = region[ci] / 255.0f;
            if (hasSel) m *= d.sel[ci] / 255.0f;
            if (m <= 0.0f) continue;
            float src[4];
            if (pattern && pattern->w > 0 && pattern->h > 0) {
                const uint8_t* p = pattern->at(((cx % pattern->w) + pattern->w) % pattern->w,
                                               ((cy % pattern->h) + pattern->h) % pattern->h);
                src[0] = p[0] / 255.0f; src[1] = p[1] / 255.0f; src[2] = p[2] / 255.0f;
                src[3] = (p[3] / 255.0f) * op * m;
            } else {
                src[0] = rgba[0] / 255.0f; src[1] = rgba[1] / 255.0f; src[2] = rgba[2] / 255.0f;
                src[3] = (rgba[3] / 255.0f) * op * m;
            }
            float out[4];
            memcpy(out, orig.at(lx, ly), sizeof out);
            compositePixel(blendMode, out, src, cx, cy);
            memcpy(res.at(lx, ly), out, sizeof out);
        }
    }
    putWork(d, orig, res);
}

// ---- Gradient extended (Blend Mode + Triangular Dither) ----

void gradientFillEx(Doc& d, float x0, float y0, float x1, float y1, const uint8_t from[3], const uint8_t to[3],
                    int style, bool reverse, float opacity, int blendMode, bool dither) {
    if (blendMode == BM_Normal && !dither) {
        gradientFill(d, x0, y0, x1, y1, from, to, style, reverse, opacity);
        return;
    }
    Work orig = getWork(d), res = orig;
    const float dx = x1 - x0, dy = y1 - y0, len2 = std::max(1e-6f, dx * dx + dy * dy), len = std::sqrt(len2);
    const float ang = std::atan2(dy, dx);
    const float op = std::clamp(opacity, 0.0f, 1.0f);
    auto hashF = [](uint32_t h) -> float {
        h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
        return (h & 0xFFFFFFu) / 16777216.0f;
    };
    for (int ly = 0; ly < res.h; ++ly) {
        const float py = ly + res.oy + 0.5f;
        for (int lx = 0; lx < res.w; ++lx) {
            const float px = lx + res.ox + 0.5f;
            const float rx = px - x0, ry = py - y0;
            float t = 0.0f;
            switch (style) {
            case GRAD_LINEAR:    t = (rx * dx + ry * dy) / len2; break;
            case GRAD_RADIAL:    t = std::hypot(rx, ry) / len; break;
            case GRAD_ANGLE: {
                float a = std::atan2(ry, rx) - ang;
                while (a < 0.0f) a += (float)(2.0 * kPi);
                while (a >= (float)(2.0 * kPi)) a -= (float)(2.0 * kPi);
                t = a / (float)(2.0 * kPi);
                break;
            }
            case GRAD_REFLECTED: t = std::fabs((rx * dx + ry * dy) / len2); break;
            case GRAD_DIAMOND: {
                const float u = (rx * dx + ry * dy) / len2;
                const float v = (-rx * dy + ry * dx) / len2;
                t = std::fabs(u) + std::fabs(v);
                break;
            }
            }
            t = std::clamp(t, 0.0f, 1.0f);
            if (reverse) t = 1.0f - t;
            float noise = 0.0f;
            if (dither) {
                const uint32_t seed = (uint32_t)((lx + res.ox) * 374761393u + (ly + res.oy) * 668265263u);
                // Triangular PDF dither in [-1/255, +1/255]
                noise = (hashF(seed) + hashF(seed ^ 0x9e3779b9u) - 1.0f) / 255.0f;
            }
            float src[4];
            for (int c = 0; c < 3; ++c) {
                const float f0 = from[c] / 255.0f, f1 = to[c] / 255.0f;
                src[c] = std::clamp(f0 + (f1 - f0) * t + noise, 0.0f, 1.0f);
            }
            src[3] = op;
            float out[4];
            memcpy(out, orig.at(lx, ly), sizeof out);
            compositePixel(blendMode, out, src, lx + res.ox, ly + res.oy);
            memcpy(res.at(lx, ly), out, sizeof out);
        }
    }
    putWork(d, orig, res);
}

// ---- Mixer Brush Combinations (after PhotoCraft panels/brush_controls.rs MIXER_COMBINATIONS) ----

const MixerCombination MIXER_COMBINATIONS[13] = {
    {"Custom", false, 0.5f, 0.5f, 0.5f},
    {"Dry", true, 0.0f, 0.5f, 0.0f},
    {"Dry, Light Load", true, 0.0f, 0.05f, 0.0f},
    {"Dry, Heavy Load", true, 0.0f, 1.0f, 0.0f},
    {"Moist", true, 0.1f, 0.05f, 0.5f},
    {"Moist, Light Mix", true, 0.1f, 0.05f, 0.0f},
    {"Moist, Heavy Mix", true, 0.1f, 0.05f, 1.0f},
    {"Wet", true, 0.5f, 0.5f, 0.5f},
    {"Wet, Light Mix", true, 0.5f, 0.5f, 0.0f},
    {"Wet, Heavy Mix", true, 0.5f, 0.5f, 1.0f},
    {"Very Wet", true, 1.0f, 0.5f, 0.5f},
    {"Very Wet, Light Mix", true, 1.0f, 0.5f, 0.0f},
    {"Very Wet, Heavy Mix", true, 1.0f, 0.5f, 1.0f},
};

// after retouch_ui.rs alt_flipped
int altFlippedRetouch(int rtMode, bool altHeld) {
    if (!altHeld) return rtMode;
    if (rtMode == RT_DODGE) return RT_BURN;
    if (rtMode == RT_BURN) return RT_DODGE;
    if (rtMode == RT_BLUR) return RT_SHARPEN;
    if (rtMode == RT_SHARPEN) return RT_BLUR;
    return rtMode;
}

// ---- Zoom / Hand helpers ----

float computeFitZoom(float canvasW, float canvasH, int docW, int docH) {
    const float zw = std::max(1.0f, canvasW - 40.0f) / std::max(1, docW);
    const float zh = std::max(1.0f, canvasH - 40.0f) / std::max(1, docH);
    return std::clamp(std::min(zw, zh), 0.05f, 32.0f);
}

float computeFillZoom(float canvasW, float canvasH, int docW, int docH) {
    const float zw = std::max(1.0f, canvasW) / std::max(1, docW);
    const float zh = std::max(1.0f, canvasH) / std::max(1, docH);
    return std::clamp(std::max(zw, zh), 0.05f, 32.0f);
}

float computeScrubbyZoom(float startZoom, float dragDxScreen) {
    return std::clamp(startZoom * std::pow(2.0f, dragDxScreen / 160.0f), 0.05f, 32.0f);
}

// ---- Ruler 45-degree Shift constraint & scale readout (after analysis_ui.rs constrain #11985) ----

std::pair<double, double> constrainRuler45(double x0, double y0, double x1, double y1, bool shift) {
    if (!shift) return {x1, y1};
    const double dx = x1 - x0, dy = y1 - y0;
    const long long step = (long long)std::llround(std::atan2(dy, dx) / (kPi * 0.25));
    const long long rem = ((step % 4) + 4) % 4;
    if (rem == 0) return {x0 + dx, y0};
    if (rem == 2) return {x0, y0 + dy};
    const double leg = std::min(std::fabs(dx), std::fabs(dy));
    return {x0 + std::copysign(leg, dx), y0 + std::copysign(leg, dy)};
}

std::string formatMeasuredLength(double pxLen, const MeasureScale& scale, bool useScale) {
    char buf[64];
    if (useScale && scale.pixelLength > 1e-6f && scale.logicalLength > 0.0f && !scale.units.empty()) {
        const double val = pxLen * (double)scale.logicalLength / (double)scale.pixelLength;
        snprintf(buf, sizeof buf, "%.2f %s", val, scale.units.c_str());
    } else {
        snprintf(buf, sizeof buf, "%.1f px", pxLen);
    }
    return buf;
}

} // namespace ToolsParity
