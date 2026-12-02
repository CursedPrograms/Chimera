// Chimera - layer styles: rendering, settings and their text form. Ported function by function from PhotoCraft
// (github.com/storytold/photocraft, crates/compose/src/effects*.rs, crates/doc/src/effects.rs and
// crates/engine/src/layer_style.rs, MIT OR Apache-2.0).
//
// Render order, bottom to top (Photoshop's layer-style stack read upwards): drop shadows, outer glows, outer bevel,
// then the layer itself (content at fill opacity) with pattern / gradient / colour overlays, satin, inner glows, inner
// shadows, strokes and the inner bevel on top. Exterior effects blend straight into the backdrop with their own modes;
// the layer blends with its mode and the interior effects paint over the result (or with it, Blend Interior Effects
// as Group). Emboss and pillow emboss then shade the composited result. Layer opacity applies to the whole stack,
// fill opacity only to the layer's own pixels.
//
// Not ported yet: vector shape outlines (shape layers stroke their pixels' alpha), text gamma.
#include "doc.h"
#include "blend.h"
#include "adjust.h"
#include <algorithm>
#include <functional>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <sstream>

// ===================================================================== settings
const char* effectName(int kind) {
    static const char* N[FX_KIND_COUNT] = {"Drop Shadow", "Inner Shadow", "Outer Glow", "Inner Glow", "Bevel & Emboss", "Satin",
                                           "Color Overlay", "Gradient Overlay", "Pattern Overlay", "Stroke"};
    return kind >= 0 && kind < FX_KIND_COUNT ? N[kind] : "?";
}

// after PhotoCraft layer_style.rs CONTOURS: Photoshop's default contour picker, measured in Photoshop 27.11
struct ContourPreset { const char* name; std::vector<float> xy; std::vector<uint8_t> corners; };
static const std::vector<ContourPreset>& contourPresets() {
    static const std::vector<ContourPreset> P = {
#include "layerfx_contours.inc"
    };
    return P;
}
int fxContourPresetCount() { return (int)contourPresets().size(); }
FxContour fxContourPreset(int i) {
    FxContour c;
    if (i <= 0 || i >= fxContourPresetCount()) return c;   // 0: Linear
    const ContourPreset& p = contourPresets()[i];
    c.name = p.name; c.xy = p.xy; c.corners = p.corners;
    return c;
}

// after PhotoCraft layer_style.rs fresh_effect: Photoshop's factory settings
LayerEffect defaultEffect(int kind) {
    LayerEffect e;
    e.kind = kind;
    switch (kind) {
    case FX_DROP_SHADOW: case FX_INNER_SHADOW:
        e.blend = BM_Multiply; e.opacity = 0.75f; e.angle = 120; e.distance = 5; e.size = 5; e.knocksOut = kind == FX_DROP_SHADOW;
        break;
    case FX_OUTER_GLOW: case FX_INNER_GLOW:
        e.blend = BM_Screen; e.opacity = 0.75f; e.color[0] = 1; e.color[1] = 1; e.color[2] = 190.0f / 255.0f; e.size = 5; e.range = 0.5f;
        break;
    case FX_STROKE:
        e.blend = BM_Normal; e.opacity = 1; e.size = 1; e.position = STROKE_INSIDE;
        break;
    case FX_COLOR_OVERLAY:
        e.blend = BM_Normal; e.opacity = 1; e.color[0] = 1;
        break;
    case FX_GRADIENT_OVERLAY: case FX_PATTERN_OVERLAY:
        e.blend = BM_Normal; e.opacity = 1;
        break;
    case FX_SATIN:
        e.blend = BM_Multiply; e.opacity = 0.5f; e.angle = 19; e.distance = 11; e.size = 14; e.antiAlias = true; e.invert = true;
        break;
    case FX_BEVEL:
        e.bevelStyle = BEVEL_INNER; e.bevelTechnique = BEVEL_SMOOTH; e.depth = 1; e.up = true; e.size = 5; e.soften = 0;
        e.angle = 120; e.altitude = 30; e.hiBlend = BM_Screen; e.hiOpacity = 0.75f; e.shBlend = BM_Multiply; e.shOpacity = 0.75f;
        break;
    }
    return e;
}

// the text form: "fx1 key=value ..." (strings percent-encoded, lists comma-separated)
static std::string enc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c <= ' ' || c == '%' || c == '=' || c == ',') { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
        else o += (char)c;
    }
    return o.empty() ? "%00" : o;
}
static std::string dec(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() + 0 && i + 2 <= s.size() - 1) {
            const int v = (int)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            if (v) o += (char)v;
            i += 2;
        } else o += s[i];
    }
    return o;
}
static std::string list(const float* v, size_t n) {
    std::string o;
    char b[32];
    for (size_t i = 0; i < n; ++i) { snprintf(b, sizeof b, "%s%g", i ? "," : "", v[i]); o += b; }
    return o.empty() ? "-" : o;
}
static std::vector<float> floats(const std::string& s) {
    std::vector<float> v;
    if (s == "-") return v;
    std::stringstream ss(s);
    std::string t;
    while (std::getline(ss, t, ',')) v.push_back(std::strtof(t.c_str(), nullptr));
    return v;
}
static std::string contourText(const FxContour& c) {
    std::vector<float> cc(c.corners.begin(), c.corners.end());
    return enc(c.name) + ";" + list(c.xy.data(), c.xy.size()) + ";" + list(cc.data(), cc.size());
}
static FxContour contourFrom(const std::string& s) {
    FxContour c;
    const size_t a = s.find(';'), b = a == std::string::npos ? a : s.find(';', a + 1);
    if (b == std::string::npos) return c;
    c.name = dec(s.substr(0, a));
    c.xy = floats(s.substr(a + 1, b - a - 1));
    if (c.xy.size() % 2) c.xy.pop_back();
    for (float f : floats(s.substr(b + 1))) c.corners.push_back(f != 0);
    return c;
}

std::string LayerEffect::save() const {
    std::string o = "fx1";
    char b[96];
    auto kv = [&](const char* k, const std::string& v) { o += " "; o += k; o += "="; o += v; };
    auto num = [&](const char* k, double v) { snprintf(b, sizeof b, "%g", v); kv(k, b); };
    num("kind", kind); num("on", enabled); num("blend", blend); num("opacity", opacity); kv("color", list(color, 3));
    num("angle", angle); num("distance", distance); num("spread", spread); num("size", size); num("noise", noise);
    num("global", globalLight); num("aa", antiAlias); num("knock", knocksOut); kv("contour", contourText(contour));
    num("paint", paint); num("technique", technique); num("source", source); num("range", range); num("jitter", jitter);
    kv("stops", list(gradient.stops.data(), gradient.stops.size())); kv("ostops", list(gradient.opacity.data(), gradient.opacity.size()));
    num("gstyle", gradient.style); num("gangle", gradient.angle); num("gscale", gradient.scale); num("greverse", gradient.reverse);
    num("galign", gradient.align); kv("goffset", list(gradient.offset, 2)); num("dither", dither);
    kv("pattern", enc(pattern)); num("pscale", patternScale); num("pangle", patternAngle); kv("phase", list(phase, 2)); num("link", link);
    num("position", position); num("overprint", overprint); num("invert", invert);
    num("bstyle", bevelStyle); num("btech", bevelTechnique); num("depth", depth); num("soften", soften); num("altitude", altitude); num("up", up);
    kv("gloss", contourText(gloss)); num("glossaa", glossAntiAlias);
    num("hiblend", hiBlend); num("hiopacity", hiOpacity); kv("hicolor", list(hiColor, 3));
    num("shblend", shBlend); num("shopacity", shOpacity); kv("shcolor", list(shColor, 3));
    num("bcontouron", hasBevelContour); kv("bcontour", contourText(bevelContour)); num("bcrange", bevelContourRange); num("bcaa", bevelContourAntiAlias);
    num("texture", hasTexture); num("tdepth", textureDepth); num("tinvert", textureInvert);
    return o;
}

bool LayerEffect::load(const std::string& blob) {
    std::stringstream ss(blob);
    std::string word;
    if (!(ss >> word) || word != "fx1") return false;
    LayerEffect e;
    while (ss >> word) {
        const size_t eq = word.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = word.substr(0, eq), v = word.substr(eq + 1);
        const float f = std::strtof(v.c_str(), nullptr);
        const bool on = f != 0;
        auto three = [&](float* dst) { const std::vector<float> l = floats(v); for (size_t i = 0; i < 3 && i < l.size(); ++i) dst[i] = l[i]; };
        auto two = [&](float* dst) { const std::vector<float> l = floats(v); for (size_t i = 0; i < 2 && i < l.size(); ++i) dst[i] = l[i]; };
        if (k == "kind") e.kind = (int)f; else if (k == "on") e.enabled = on; else if (k == "blend") e.blend = (int)f;
        else if (k == "opacity") e.opacity = f; else if (k == "color") three(e.color);
        else if (k == "angle") e.angle = f; else if (k == "distance") e.distance = f; else if (k == "spread") e.spread = f;
        else if (k == "size") e.size = f; else if (k == "noise") e.noise = f; else if (k == "global") e.globalLight = on;
        else if (k == "aa") e.antiAlias = on; else if (k == "knock") e.knocksOut = on; else if (k == "contour") e.contour = contourFrom(v);
        else if (k == "paint") e.paint = (int)f; else if (k == "technique") e.technique = (int)f; else if (k == "source") e.source = (int)f;
        else if (k == "range") e.range = f; else if (k == "jitter") e.jitter = f;
        else if (k == "stops") { e.gradient.stops = floats(v); e.gradient.stops.resize(e.gradient.stops.size() / 4 * 4); }
        else if (k == "ostops") { e.gradient.opacity = floats(v); e.gradient.opacity.resize(e.gradient.opacity.size() / 2 * 2); }
        else if (k == "gstyle") e.gradient.style = (int)f; else if (k == "gangle") e.gradient.angle = f; else if (k == "gscale") e.gradient.scale = f;
        else if (k == "greverse") e.gradient.reverse = on; else if (k == "galign") e.gradient.align = on; else if (k == "goffset") two(e.gradient.offset);
        else if (k == "dither") e.dither = on; else if (k == "pattern") e.pattern = dec(v); else if (k == "pscale") e.patternScale = f;
        else if (k == "pangle") e.patternAngle = f; else if (k == "phase") two(e.phase); else if (k == "link") e.link = on;
        else if (k == "position") e.position = (int)f; else if (k == "overprint") e.overprint = on; else if (k == "invert") e.invert = on;
        else if (k == "bstyle") e.bevelStyle = (int)f; else if (k == "btech") e.bevelTechnique = (int)f; else if (k == "depth") e.depth = f;
        else if (k == "soften") e.soften = f; else if (k == "altitude") e.altitude = f; else if (k == "up") e.up = on;
        else if (k == "gloss") e.gloss = contourFrom(v); else if (k == "glossaa") e.glossAntiAlias = on;
        else if (k == "hiblend") e.hiBlend = (int)f; else if (k == "hiopacity") e.hiOpacity = f; else if (k == "hicolor") three(e.hiColor);
        else if (k == "shblend") e.shBlend = (int)f; else if (k == "shopacity") e.shOpacity = f; else if (k == "shcolor") three(e.shColor);
        else if (k == "bcontouron") e.hasBevelContour = on; else if (k == "bcontour") e.bevelContour = contourFrom(v);
        else if (k == "bcrange") e.bevelContourRange = f; else if (k == "bcaa") e.bevelContourAntiAlias = on;
        else if (k == "texture") e.hasTexture = on; else if (k == "tdepth") e.textureDepth = f; else if (k == "tinvert") e.textureInvert = on;
    }
    if (e.kind < 0 || e.kind >= FX_KIND_COUNT || e.blend < 0 || e.blend >= BM_Count || e.hiBlend < 0 || e.hiBlend >= BM_Count ||
        e.shBlend < 0 || e.shBlend >= BM_Count) return false;
    e.paint = std::clamp(e.paint, 0, 2); e.technique = std::clamp(e.technique, 0, 1); e.source = std::clamp(e.source, 0, 1);
    e.position = std::clamp(e.position, 0, 2); e.bevelStyle = std::clamp(e.bevelStyle, 0, 4); e.bevelTechnique = std::clamp(e.bevelTechnique, 0, 2);
    e.gradient.style = std::clamp(e.gradient.style, 0, 4);
    *this = e;
    return true;
}

// ===================================================================== maps
namespace {

// Effects never reach further than this from the layer's shape (bounded so malformed values can't request huge buffers)
constexpr float MAX_REACH = 512.0f;
// Alpha above which a pixel belongs to the layer's shape (half an 8-bit step)
constexpr float INSIDE_EPS = 0.5f / 255.0f;
constexpr float CHAMFER_INF = 1e20f;
constexpr float FAR = 1.0e9f;
// Outside width from which a stroke's outer edge uses the exact Euclidean transform instead of the 5 x 5 chamfer
constexpr float STROKE_CHAMFER_MAX = 20.0f;
constexpr float BEVEL_H_EPS = 1e-5f;

struct Map {
    int w = 0, h = 0;
    std::vector<float> v;
    Map() = default;
    Map(int w_, int h_, float fill) : w(w_), h(h_), v((size_t)w_ * h_, fill) {}
    float get(long x, long y) const { return x < 0 || y < 0 || x >= w || y >= h ? 0.0f : v[(size_t)y * w + x]; }
    template <class F> Map mapped(F f) const { Map o = *this; for (float& x : o.v) x = f(x); return o; }
    // a shifted copy (bilinear); outside reads `outside`
    Map shifted(float dx, float dy, float outside) const {
        Map out(w, h, 0.0f);
        auto reach = [](float d) { return std::isfinite(d) ? std::clamp(d, -1.0e9f, 1.0e9f) : 0.0f; };
        dx = reach(dx); dy = reach(dy);
        const float fx = std::floor(dx), fy = std::floor(dy), ax = dx - fx, ay = dy - fy;
        auto s = [&](long x, long y) { return x < 0 || y < 0 || x >= w || y >= h ? outside : v[(size_t)y * w + x]; };
        for (long y = 0; y < h; ++y)
            for (long x = 0; x < w; ++x) {
                const long sx = x - (long)fx, sy = y - (long)fy;
                const float top = s(sx, sy) * (1 - ax) + s(sx - 1, sy) * ax;
                const float bot = s(sx, sy - 1) * (1 - ax) + s(sx - 1, sy - 1) * ax;
                out.v[(size_t)y * w + x] = top * (1 - ay) + bot * ay;
            }
        return out;
    }
};

// ---- distance.rs
// 1D squared distance transform (Felzenszwalb & Huttenlocher)
void dt1(const float* f, int n, float* out, int* v, float* z, int* near) {
    int k = 0;
    v[0] = 0; z[0] = -std::numeric_limits<float>::infinity(); z[1] = std::numeric_limits<float>::infinity();
    for (int q = 1; q < n; ++q) {
        for (;;) {
            const int p = v[k];
            const float s = ((f[q] + (float)q * q) - (f[p] + (float)p * p)) / (2.0f * q - 2.0f * p);
            if (s <= z[k] && k > 0) { --k; continue; }
            if (s <= z[k]) { v[0] = q; z[0] = -std::numeric_limits<float>::infinity(); z[1] = std::numeric_limits<float>::infinity(); break; }
            ++k; v[k] = q; z[k] = s; z[k + 1] = std::numeric_limits<float>::infinity();
            break;
        }
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < (float)q) ++k;
        const int p = v[k];
        const float d = (float)(q - p);
        out[q] = d * d + f[p];
        near[q] = p;
    }
}

// exact Euclidean distance to the nearest `inside` pixel, and that pixel's index
void edtNearest(const std::vector<uint8_t>& inside, int w, int h, std::vector<float>& dist, std::vector<int>& nearest) {
    const size_t total = (size_t)w * h;
    dist.assign(total, 1e20f); nearest.assign(total, 0);
    if (!total) return;
    const int n = std::max(w, h);
    std::vector<float> f(n), o(n), z(n + 1); std::vector<int> v(n), nr(n);
    std::vector<float> gc(total); std::vector<int> nc(total);
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) f[y] = inside[(size_t)y * w + x] ? 0.0f : 1e20f;
        dt1(f.data(), h, o.data(), v.data(), z.data(), nr.data());
        for (int y = 0; y < h; ++y) { gc[(size_t)x * h + y] = o[y]; nc[(size_t)x * h + y] = nr[y]; }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) f[x] = gc[(size_t)x * h + y];
        dt1(f.data(), w, o.data(), v.data(), z.data(), nr.data());
        for (int x = 0; x < w; ++x) {
            dist[(size_t)y * w + x] = std::sqrt(o[x]);
            const int px = nr[x];
            nearest[(size_t)y * w + x] = nc[(size_t)px * h + y] * w + px;
        }
    }
}

// chamfer distance with a 5 x 5 mask of exact step lengths (1, sqrt 2, sqrt 5) from per-pixel start values
// (CHAMFER_INF = not a seed). Photoshop's effect distances follow this metric.
std::vector<float> chamferFrom(std::vector<float> d, int w, int h) {
    const float S2 = 1.41421356f, S5 = 2.236068f;
    static const int FX[8] = {-1, -1, 0, 1, -1, 1, -2, 2}, FY[8] = {0, -1, -1, -1, -2, -2, -1, -1};
    const float WT[8] = {1, S2, 1, S2, S5, S5, S5, S5};
    auto relax = [&](int x, int y, int sign) {
        const size_t i = (size_t)y * w + x;
        float best = d[i];
        for (int k = 0; k < 8; ++k) {
            const int nx = x + FX[k] * sign, ny = y + FY[k] * sign;
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
            best = std::min(best, d[(size_t)ny * w + nx] + WT[k]);
        }
        d[i] = best;
    };
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) relax(x, y, 1);
    for (int y = h - 1; y >= 0; --y) for (int x = w - 1; x >= 0; --x) relax(x, y, -1);
    return d;
}

enum Metric { EUCLIDEAN, CHAMFER };

// alpha relative to the 3 x 3 neighbourhood maximum
Map localCoverage(const Map& s) {
    Map out = s;
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x) {
            const float a = s.get(x, y);
            if (a <= INSIDE_EPS) continue;
            float mx = a;
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) mx = std::max(mx, s.get(x + dx, y + dy));
            out.v[(size_t)y * s.w + x] = std::min(a / mx, 1.0f);
        }
    return out;
}

// distance from each pixel centre outside the shape to its edge (placed by the nearest covered pixel's coverage);
// inside pixels get -0.5
std::vector<float> distOutside(const Map& s, Metric m = EUCLIDEAN) {
    const size_t n = s.v.size();
    if (m == CHAMFER) {
        std::vector<float> start(n);
        for (size_t i = 0; i < n; ++i) start[i] = s.v[i] > INSIDE_EPS ? 1.0f - std::min(s.v[i], 1.0f) : CHAMFER_INF;
        std::vector<float> d = chamferFrom(std::move(start), s.w, s.h);
        for (size_t i = 0; i < n; ++i) d[i] = s.v[i] > INSIDE_EPS ? -0.5f : d[i] - 0.5f;
        return d;
    }
    std::vector<uint8_t> inside(n);
    for (size_t i = 0; i < n; ++i) inside[i] = s.v[i] > INSIDE_EPS;
    std::vector<float> d; std::vector<int> near;
    edtNearest(inside, s.w, s.h, d, near);
    for (size_t i = 0; i < n; ++i) d[i] = inside[i] ? -0.5f : d[i] - 0.5f + (1.0f - std::min(s.v[near[i]], 1.0f));
    return d;
}

// distance from each pixel centre inside the shape to its edge (-0.5 outside)
std::vector<float> distInside(const Map& s, Metric m = EUCLIDEAN) {
    const size_t n = s.v.size();
    if (m == CHAMFER) {
        const Map cov = localCoverage(s);
        std::vector<float> start(n);
        for (size_t i = 0; i < n; ++i) start[i] = s.v[i] <= INSIDE_EPS ? 0.0f : cov.v[i] < 1.0f - INSIDE_EPS ? cov.v[i] : CHAMFER_INF;
        std::vector<float> d = chamferFrom(std::move(start), s.w, s.h);
        for (size_t i = 0; i < n; ++i) d[i] = s.v[i] <= INSIDE_EPS ? -0.5f : d[i] - 0.5f;
        return d;
    }
    std::vector<uint8_t> outside(n);
    for (size_t i = 0; i < n; ++i) outside[i] = s.v[i] <= INSIDE_EPS;
    std::vector<float> d; std::vector<int> near;
    edtNearest(outside, s.w, s.h, d, near);
    for (size_t i = 0; i < n; ++i) d[i] = outside[i] ? -0.5f : d[i] - 0.5f;
    return d;
}

// ---- chiselled bevel distances, after PhotoCraft (crates/compose/src/effects/distance.rs sharp_edges, bevel_dist_inside,
// bevel_dist_outside). A sharp anti-aliased edge pixel puts the edge where its coverage says, at any angle, and the
// pixels near it measure to that edge, so the chisel's facets stay flat along an oblique edge instead of following the
// pixel staircase (PhotoCraft issue #1926). Hard edges and soft ramps have no sharp pixels and keep the plain distances.

// signed distance from the centre of a pixel of coverage a to the straight edge crossing it, positive inside; n is
// the edge's unit normal (its signs don't matter)
float edgeOffset(float nx, float ny, float a) {
    if (!std::isfinite(a)) return 0.0f;
    const float u = std::max(std::fabs(nx), std::fabs(ny)), v = std::min(std::fabs(nx), std::fabs(ny));
    const bool inside = a > 0.5f;
    const float c = std::clamp(inside ? 1.0f - a : a, 0.0f, 0.5f);
    const float corner = u > 0.0f ? v / (2.0f * u) : 0.0f;   // below it the edge only cuts off a corner
    const float r = c >= corner ? (0.5f - c) * u : 0.5f * (u + v) - std::sqrt(2.0f * u * v * c);
    return inside ? r : -r;
}
constexpr float EDGE_REACH = 0.75f;          // half the spacing of edge pixels along an edge
constexpr long NORMAL_RADIUS = 3;
constexpr float EDGE_LINE_MIN_SPREAD = 0.7f, EDGE_LINE_MAX_OFF = 0.1f;
constexpr long FOOT_RADIUS = 2;
constexpr float EDGE_MARGIN = 2.0f;
struct SharpEdge {
    float offset = 0, nx = 0, ny = 0;        // the normal points into the shape; (0, 0): no direction
    // distance to the edge from the pixel (dx, dy) away, on the shape's side (inside) or the empty side: to the
    // edge's line where the perpendicular lands within EDGE_REACH of this pixel, to the end of that stretch beyond
    bool distance(float dx, float dy, bool inside, float& out) const {
        if (nx == 0.0f && ny == 0.0f) return false;
        const float s = offset + dx * nx + dy * ny;
        const float across = inside ? s : -s;
        const float along = std::fabs(dx * -ny + dy * nx);
        if (!(across > 0.0f)) return false;
        out = std::hypot(across, std::max(along - EDGE_REACH, 0.0f));
        return true;
    }
};
struct EdgePixel { uint32_t at; float cov; SharpEdge edge; };
struct SharpEdges {
    long w = 0, h = 0;
    std::vector<uint32_t> slot;              // per pixel: 0 = none, k = pixels[k - 1]
    std::vector<EdgePixel> pixels;
    const SharpEdge* get(size_t i) const { return i < slot.size() && slot[i] ? &pixels[slot[i] - 1].edge : nullptr; }
    const SharpEdge* at(long x, long y) const { return x < 0 || y < 0 || x >= w || y >= h ? nullptr : get((size_t)y * w + x); }
    bool empty() const { return pixels.empty(); }
};
// the line through the edge points of the pixels around one gives an edge's direction to a fraction of a degree (the
// 3x3 gradient is 1-2 degrees off, systematically); where they are not on a line the gradient's normal stays
void refineEdgeNormals(std::vector<EdgePixel>& pixels, const std::vector<uint32_t>& slot, long w, long h) {
    std::vector<std::array<float, 2>> points(pixels.size());
    for (size_t k = 0; k < pixels.size(); ++k) {
        const EdgePixel& p = pixels[k];
        points[k] = {(float)(p.at % w) - p.edge.offset * p.edge.nx, (float)(p.at / w) - p.edge.offset * p.edge.ny};
    }
    std::vector<SharpEdge> before(pixels.size());
    for (size_t k = 0; k < pixels.size(); ++k) before[k] = pixels[k].edge;
    std::vector<std::array<float, 2>> near;
    for (size_t k = 0; k < pixels.size(); ++k) {
        EdgePixel& pixel = pixels[k];
        const SharpEdge& e = before[k];
        const long x = pixel.at % w, y = pixel.at / w;
        float n = 0, sum[2] = {0, 0};
        near.clear();
        for (long dy = -NORMAL_RADIUS; dy <= NORMAL_RADIUS; ++dy)
            for (long dx = -NORMAL_RADIUS; dx <= NORMAL_RADIUS; ++dx) {
                const long nx = x + dx, ny = y + dy;
                if (dx * dx + dy * dy > NORMAL_RADIUS * NORMAL_RADIUS || nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                const uint32_t s = slot[(size_t)ny * w + nx];
                if (!s) continue;
                const SharpEdge& o = before[s - 1];
                if (o.nx * e.nx + o.ny * e.ny > 0.9f) { near.push_back(points[s - 1]); sum[0] += points[s - 1][0]; sum[1] += points[s - 1][1]; n += 1; }
            }
        if (near.size() < 3) continue;
        const float mean[2] = {sum[0] / n, sum[1] / n};
        float sxx = 0, sxy = 0, syy = 0;
        for (const auto& p : near) { const float dx = p[0] - mean[0], dy = p[1] - mean[1]; sxx += dx * dx; sxy += dx * dy; syy += dy * dy; }
        const float half = 0.5f * (sxx + syy), root = std::sqrt(0.25f * (sxx - syy) * (sxx - syy) + sxy * sxy);
        const float along = std::sqrt(std::max((half + root) / n, 0.0f)), across = std::sqrt(std::max((half - root) / n, 0.0f));
        if (!(along > EDGE_LINE_MIN_SPREAD && across < EDGE_LINE_MAX_OFF)) continue;
        const float angle = 0.5f * std::atan2(2.0f * sxy, sxx - syy);
        float nnx = -std::sin(angle), nny = std::cos(angle);
        if (nnx * e.nx + nny * e.ny < 0.0f) { nnx = -nnx; nny = -nny; }
        pixel.edge.nx = nnx; pixel.edge.ny = nny;
        pixel.edge.offset = edgeOffset(nnx, nny, pixel.cov);
    }
}
// the sharp, anti-aliased edge pixels of s (partly covered, touching both an empty and a full pixel) and where they
// put the edge, along the normal the coverage gradient gives
SharpEdges sharpEdges(const Map& s) {
    SharpEdges out; out.w = s.w; out.h = s.h;
    const long w = s.w, h = s.h;
    if (w <= 0 || h <= 0 || s.v.size() != (size_t)w * h || s.v.size() >= 0xFFFFFFFFu) return out;
    auto covAt = [&](long x, long y) -> float {   // localCoverage of one pixel (NaN-ignoring max / min as in Rust)
        const float a = s.v[(size_t)y * w + x];
        if (a <= INSIDE_EPS) return a;
        float mx = a;
        for (long dy = -1; dy <= 1; ++dy) for (long dx = -1; dx <= 1; ++dx) mx = std::fmax(mx, s.get(x + dx, y + dy));
        return std::fmin(a / mx, 1.0f);
    };
    auto covClamped = [&](long x, long y) { return covAt(std::clamp(x, 0L, w - 1), std::clamp(y, 0L, h - 1)); };
    auto solid = [&](long x, long y) {   // off the map counts as covered
        if (x < 0 || y < 0 || x >= w || y >= h) return true;
        const float a = s.v[(size_t)y * w + x];
        return std::isnan(a) || a > INSIDE_EPS;
    };
    for (long y = 0; y < h; ++y)
        for (long x = 0; x < w; ++x) {
            if (!solid(x, y)) continue;
            bool allSolid = true;
            for (long dy = -1; dy <= 1 && allSolid; ++dy) for (long dx = -1; dx <= 1; ++dx) if (!solid(x + dx, y + dy)) { allSolid = false; break; }
            if (allSolid) continue;
            const size_t i = (size_t)y * w + x;
            const float c = covAt(x, y);
            if (s.v[i] <= INSIDE_EPS || c >= 1.0f - INSIDE_EPS) continue;
            bool empty = false, full = false;
            for (long dy = -1; dy <= 1; ++dy)
                for (long dx = -1; dx <= 1; ++dx) {
                    const long nx = x + dx, ny = y + dy;
                    if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    empty |= s.get(nx, ny) <= INSIDE_EPS;
                    full |= covAt(nx, ny) >= 1.0f - INSIDE_EPS;
                }
            if (!(empty && full)) continue;
            const auto& at = covClamped;
            const float gx = (at(x + 1, y - 1) + 2 * at(x + 1, y) + at(x + 1, y + 1)) - (at(x - 1, y - 1) + 2 * at(x - 1, y) + at(x - 1, y + 1));
            const float gy = (at(x - 1, y + 1) + 2 * at(x, y + 1) + at(x + 1, y + 1)) - (at(x - 1, y - 1) + 2 * at(x, y - 1) + at(x + 1, y - 1));
            const float len = std::hypot(gx, gy);
            SharpEdge e;
            float ux = 1, uy = 0;
            if (std::isfinite(len) && len > 1e-6f) { e.nx = ux = gx / len; e.ny = uy = gy / len; }
            e.offset = edgeOffset(ux, uy, c);
            out.pixels.push_back({(uint32_t)i, c, e});
        }
    out.slot.assign((size_t)w * h, 0);
    for (size_t k = 0; k < out.pixels.size(); ++k) out.slot[out.pixels[k].at] = (uint32_t)k + 1;
    refineEdgeNormals(out.pixels, out.slot, w, h);
    return out;
}
// the distance from (px, py) to the sharp edge whose pixel q is nearest to it: the smallest distance of the edge
// pixels around the foot of the perpendicular (exact for a straight edge, no ripple along it)
bool edgeDistance(const SharpEdges& sharp, long px, long py, long qx, long qy, bool inside, float& out) {
    const SharpEdge* e = sharp.at(qx, qy);
    if (!e) return false;
    float best;
    if (!e->distance((float)(px - qx), (float)(py - qy), inside, best)) return false;
    const float signedD = e->offset + (px - qx) * e->nx + (py - qy) * e->ny;
    const long fx = (long)std::round(px - signedD * e->nx), fy = (long)std::round(py - signedD * e->ny);
    for (long sy = std::max(fy - FOOT_RADIUS, 0L); sy <= std::min(fy + FOOT_RADIUS, sharp.h - 1); ++sy)
        for (long sx = std::max(fx - FOOT_RADIUS, 0L); sx <= std::min(fx + FOOT_RADIUS, sharp.w - 1); ++sx)
            if (const SharpEdge* n = sharp.at(sx, sy)) { float d; if (n->distance((float)(px - sx), (float)(py - sy), inside, d)) best = std::min(best, d); }
    out = best;
    return true;
}
// distInside for chiselled bevels; the plain distance caps it (an edge exactly on a pixel boundary has no sharp pixel);
// values past reach are not refined
std::vector<float> bevelDistInside(const Map& s, const SharpEdges& sharp, float reach) {
    const size_t n = s.v.size();
    std::vector<uint8_t> empty(n);
    for (size_t i = 0; i < n; ++i) empty[i] = s.v[i] <= INSIDE_EPS;
    std::vector<float> d; std::vector<int> near;
    edtNearest(empty, s.w, s.h, d, near);
    std::vector<float> out(n);
    for (long y = 0; y < s.h; ++y)
        for (long x = 0; x < s.w; ++x) {
            const size_t i = (size_t)y * s.w + x;
            if (empty[i]) { out[i] = -0.5f; continue; }
            if (const SharpEdge* e = sharp.get(i)) { out[i] = e->offset; continue; }
            const float plain = d[i] - 0.5f;
            if (d[i] > reach + EDGE_MARGIN || sharp.empty()) { out[i] = plain; continue; }
            // the sharp pixel next to the nearest empty one that is nearest to this pixel
            const long ox = near[i] % s.w, oy = near[i] / s.w;
            long bx = -1, by = -1, bd = 0;
            for (long dy = -1; dy <= 1; ++dy)
                for (long dx = -1; dx <= 1; ++dx) {
                    const long qx = ox + dx, qy = oy + dy;
                    if (qx < 0 || qy < 0 || !sharp.at(qx, qy)) continue;
                    const long dd = (qx - x) * (qx - x) + (qy - y) * (qy - y);
                    if (bx < 0 || dd < bd) { bx = qx; by = qy; bd = dd; }
                }
            float refined;
            out[i] = bx >= 0 && edgeDistance(sharp, x, y, bx, by, true, refined) ? std::min(refined, plain) : plain;
        }
    return out;
}
// distOutside for chiselled bevels, with sharp edge pixels placed as in bevelDistInside
std::vector<float> bevelDistOutside(const Map& s, const SharpEdges& sharp, float reach) {
    const size_t n = s.v.size();
    std::vector<uint8_t> inside(n);
    for (size_t i = 0; i < n; ++i) inside[i] = s.v[i] > INSIDE_EPS;
    std::vector<float> d; std::vector<int> near;
    edtNearest(inside, s.w, s.h, d, near);
    std::vector<float> out(n);
    for (long y = 0; y < s.h; ++y)
        for (long x = 0; x < s.w; ++x) {
            const size_t i = (size_t)y * s.w + x;
            if (const SharpEdge* e = sharp.get(i)) { out[i] = -e->offset; continue; }
            if (inside[i]) { out[i] = -0.5f; continue; }
            const size_t q = (size_t)near[i];
            const SharpEdge* e = sharp.get(q);
            if (!e) { out[i] = d[i] - 0.5f + (1.0f - std::min(s.v[q], 1.0f)); continue; }   // exactly distOutside
            const long qx = (long)(q % s.w), qy = (long)(q / s.w);
            float measured;
            const bool ok = d[i] <= reach + EDGE_MARGIN ? edgeDistance(sharp, x, y, qx, qy, false, measured)
                                                         : e->distance((float)(x - qx), (float)(y - qy), false, measured);
            out[i] = ok ? measured : d[i] - e->offset;
        }
    return out;
}
// both chiselled bevel fields of a shape, from one set of sharp edges
void bevelDists(const Map& s, float reach, std::vector<float>& din, std::vector<float>& dout) {
    const SharpEdges sharp = sharpEdges(s);
    din = bevelDistInside(s, sharp, reach);
    dout = bevelDistOutside(s, sharp, reach);
}

// ---- blur.rs: the soft falloff of an effect of `size` pixels, two box passes of width `size` (a tent)
float boxWidth(float w) { return std::isnan(w) ? 1.0f : std::clamp(w, 1.0f, MAX_REACH); }
void boxGeom(float bw, long& r, double& f, double& norm) {
    bw = boxWidth(bw);
    const float half = bw / 2;
    r = (long)std::max(0.0f, std::ceil(half - 0.5f));
    f = std::clamp((double)(half - ((float)r - 0.5f)), 0.0, 1.0);
    norm = 1.0 / bw;
}
// one box pass over src (zero outside it) evaluated at x0 .. x0 + n, as a running sum
void boxLine(const double* src, long n, long x0, double* dst, long count, float bw) {
    long r; double f, norm;
    boxGeom(bw, r, f, norm);
    auto at = [&](long i) { return i >= 0 && i < n ? src[i] : 0.0; };
    if (r == 0) { for (long k = 0; k < count; ++k) dst[k] = at(x0 + k); return; }
    double inner = 0;
    long lastCovered = std::numeric_limits<long>::min();
    for (long x = x0 - (r - 1); x <= x0 + (r - 1); ++x) { inner += at(x); if (at(x) != 0.0) lastCovered = x; }
    for (long k = 0; k < count; ++k) {
        const long x = x0 + k;
        dst[k] = (inner + f * (at(x - r) + at(x + r))) * norm;
        const double entering = at(x + r);
        inner += entering - at(x - r + 1);
        if (entering != 0.0) lastCovered = x + r;
        if (lastCovered < x - r + 2) inner = 0.0;   // cancellation residue after the last covered pixel left
    }
}
void tentLine(const float* src, long n, float* dst, float bw) {
    long r; double f, norm;
    boxGeom(bw, r, f, norm);
    std::vector<double> s(src, src + n), mid((size_t)(n + 2 * r)), out((size_t)n);
    boxLine(s.data(), n, -r, mid.data(), (long)mid.size(), bw);
    boxLine(mid.data(), (long)mid.size(), r, out.data(), n, bw);
    for (long i = 0; i < n; ++i) dst[i] = (float)out[i];
}
void tent(Map& m, float w) {
    long r; double f, norm;
    boxGeom(w, r, f, norm);
    if (m.v.empty() || r == 0) return;   // a kernel of radius 0: nothing to blur
    std::vector<float> row(std::max(m.w, m.h)), out(std::max(m.w, m.h));
    for (int y = 0; y < m.h; ++y) { tentLine(&m.v[(size_t)y * m.w], m.w, out.data(), w); std::copy(out.begin(), out.begin() + m.w, m.v.begin() + (size_t)y * m.w); }
    for (int x = 0; x < m.w; ++x) {
        for (int y = 0; y < m.h; ++y) row[y] = m.v[(size_t)y * m.w + x];
        tentLine(row.data(), m.h, out.data(), w);
        for (int y = 0; y < m.h; ++y) m.v[(size_t)y * m.w + x] = out[y];
    }
}
void blur(Map& m, float size) { if (std::isfinite(size)) tent(m, size); }
// grows the shape by r pixels (anti-aliased), keeping the original soft edge (chamfer distances, as Photoshop's spread)
Map dilate(const Map& s, float r) {
    if (r <= 0) return s;
    const std::vector<float> d = distOutside(s, CHAMFER);
    Map out = s;
    for (size_t i = 0; i < out.v.size(); ++i)
        out.v[i] = d[i] < 0 ? std::min(out.v[i] + r, 1.0f) : std::max(out.v[i], std::clamp(r + 0.5f - d[i], 0.0f, 1.0f));
    return out;
}

// ---- paint.rs
float lutAt(const std::vector<float>& l, float v) {
    const float x = std::clamp(v, 0.0f, 1.0f) * (float)(l.size() - 1);
    const size_t i = (size_t)std::floor(x), j = std::min(i + 1, l.size() - 1);
    return l[i] + (l[j] - l[i]) * (x - (float)i);
}
// after PhotoCraft adjust/tone.rs contour_curve_lut: each run between corners is its own natural spline
std::vector<float> contourLut(const FxContour& c) {
    if (c.linear()) return {};
    std::vector<std::pair<std::pair<float, float>, bool>> pts;
    for (size_t i = 0; i + 1 < c.xy.size(); i += 2) pts.push_back({{c.xy[i], c.xy[i + 1]}, i / 2 < c.corners.size() && c.corners[i / 2]});
    const bool anyCorner = std::any_of(pts.begin(), pts.end(), [](auto& p) { return p.second; });
    if (!anyCorner) return curveSplineLut(c.xy);
    std::stable_sort(pts.begin(), pts.end(), [](auto& a, auto& b) { return a.first.first < b.first.first; });
    pts.erase(std::unique(pts.begin(), pts.end(), [](auto& a, auto& b) { return std::fabs(a.first.first - b.first.first) < 1e-6f; }), pts.end());
    std::vector<float> out;
    size_t start = 0;
    const size_t last = pts.empty() ? 0 : pts.size() - 1;
    for (size_t i = 1; i <= last; ++i) {
        if (!(pts[i].second || i == last)) continue;
        std::vector<float> seg;
        for (size_t k = start; k <= i; ++k) { seg.push_back(pts[k].first.first); seg.push_back(pts[k].first.second); }
        const float from = pts[start].first.first;
        const std::vector<float> lut = curveSplineLut(seg);
        if (out.empty()) out = lut;
        else for (size_t k = 0; k < out.size() && k < lut.size(); ++k) if ((float)k / (float)(lut.size() - 1) >= from) out[k] = lut[k];
        start = i;
    }
    return out.empty() ? curveSplineLut(c.xy) : out;
}
// Satin's coverage transfer: the contour read from its far end, |c(1 - v) - c(1)|
std::vector<float> satinLut(const FxContour& c) {
    std::vector<float> l = contourLut(c);
    if (l.empty()) return l;
    const float end = l.back();
    std::vector<float> o(l.rbegin(), l.rend());
    for (float& v : o) v = std::fabs(v - end);
    return o;
}
// a contour over a Range: contour(min(v / range, 1))
std::vector<float> rangedLut(const FxContour& c, float range) {
    std::vector<float> base = contourLut(c);
    range = std::isfinite(range) ? std::clamp(range, 0.01f, 1.0f) : 1.0f;
    if (range >= 0.999f) return base;
    const int n = 4096;
    std::vector<float> o(n);
    for (int k = 0; k < n; ++k) {
        const float v = std::min((float)k / (n - 1) / range, 1.0f);
        o[k] = base.empty() ? v : lutAt(base, v);
    }
    return o;
}
Map applyLut(Map m, const std::vector<float>& l) {
    if (l.empty()) return m;
    for (float& v : m.v) v = lutAt(l, v);
    return m;
}
// deterministic per-pixel value 0..1 hashed from document coordinates
float hashNoise(long x, long y) {
    uint32_t h = (uint32_t)(int32_t)x * 0x8da6b343u ^ (uint32_t)(int32_t)y * 0xd8163841u ^ 0x9e3779b9u;
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
    return (float)(h & 0xffff) / 65536.0f;
}
void noise(Map& m, float amount, int x0, int y0) {
    if (!std::isfinite(amount) || amount <= 0) return;
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x) {
            float& v = m.v[(size_t)y * m.w + x];
            if (v <= 0) continue;
            const float n = hashNoise(x0 + x, y0 + y);
            v = std::clamp(v * (1 + (n - 0.5f) * 2 * amount), 0.0f, 1.0f);
        }
}
// offset of an effect lit from `angle` at `distance` (the shadow falls away from the light), whole pixels
void lightOffset(float angle, float distance, float& dx, float& dy) {
    const float a = angle * 3.14159265358979f / 180.0f;
    dx = std::round(-std::cos(a) * distance); dy = std::round(std::sin(a) * distance);
}
// spread / choke of a soft effect: (dilation radius, blur width)
void spreadSplit(float size, float spread, float& r, float& bw) { r = std::round(size * spread); bw = size * (1 - spread); }

// gradients
void gradientUnits(float angle, float w, float h, float& chord, float& len) {
    const float a = angle * 3.14159265358979f / 180.0f, s = std::sin(a), c = std::cos(a);
    len = std::max(1.0f, std::sqrt((c * w) * (c * w) + (s * h) * (s * h)));
    chord = std::max(1.0f, std::min(w / std::max(std::fabs(c), 1e-6f), h / std::max(std::fabs(s), 1e-6f)));
}
float gradientT(int style, float angle, float scale, bool reverse, const float offset[2], Rect b, float x, float y) {
    const float w = (float)std::max(1, b.x1 - b.x0), h = (float)std::max(1, b.y1 - b.y0);
    const float cx = b.x0 + w / 2 + offset[0] * w, cy = b.y0 + h / 2 + offset[1] * h;
    const float a = angle * 3.14159265358979f / 180.0f, s = std::sin(a), c = std::cos(a);
    const float dx = x - cx, dy = y - cy, along = dx * c - dy * s, across = dx * s + dy * c;
    float chord, len;
    gradientUnits(angle, w, h, chord, len);
    chord *= std::max(scale, 1e-3f); len *= std::max(scale, 1e-3f);
    const float corner = 0.5f * (c - s);
    float t = 0;
    switch (style) {
    case FXG_LINEAR: t = (along - corner) / chord + 0.5f; break;
    case FXG_REFLECTED: t = std::fabs((along - corner) / (chord / 2)); break;
    case FXG_RADIAL: t = std::sqrt(dx * dx + dy * dy) / (len / 2); break;
    case FXG_DIAMOND: t = (std::fabs(along) + std::fabs(across)) / (len / 2); break;
    default: { const float u = (a - std::atan2(-dy, dx)) / 6.28318530718f; t = u - std::floor(u); break; }
    }
    t = std::clamp(t, 0.0f, 1.0f);
    return reverse ? 1 - t : t;
}
// after PhotoCraft fill_layout.rs gradient_layout: linear and reflected gradients snap their ends to the pixel grid
void gradientLayout(int style, float angle, float scale, const float offset[2], Rect frame, float& outAngle, float& outScale, float outOffset[2]) {
    outAngle = angle; outScale = scale; outOffset[0] = offset[0]; outOffset[1] = offset[1];
    if ((style != FXG_LINEAR && style != FXG_REFLECTED) || !std::isfinite(angle) || !std::isfinite(scale) || !std::isfinite(offset[0]) || !std::isfinite(offset[1])) return;
    const double w = std::max(1, frame.x1 - frame.x0), h = std::max(1, frame.y1 - frame.y0);
    const double cx = frame.x0 + w / 2 + offset[0] * w, cy = frame.y0 + h / 2 + offset[1] * h;
    auto chordOf = [&](double a) { return std::max(1.0, std::min(w / std::max(std::fabs(std::cos(a)), 1e-6), h / std::max(std::fabs(std::sin(a)), 1e-6))); };
    const double a = angle * 3.14159265358979 / 180.0;
    const double half = chordOf(a) * std::max((double)scale, 1e-3) / 2;
    const double dx = std::cos(a) * half, dy = -std::sin(a) * half;
    auto snap = [](double v) { return std::floor(v + 1e-4); };
    const double ex = snap(cx + dx), ey = snap(cy + dy);
    double sx = cx, sy = cy, mx = cx, my = cy;
    if (style != FXG_REFLECTED) { sx = snap(cx - dx); sy = snap(cy - dy); mx = (sx + ex) / 2; my = (sy + ey) / 2; }
    const double vx = ex - sx, vy = ey - sy, len = std::hypot(vx, vy);
    if (len < 0.5) return;
    const double a2 = std::atan2(-vy, vx);
    const double span = style == FXG_REFLECTED ? 2 * len : len;
    outAngle = (float)(a2 * 180.0 / 3.14159265358979);
    outScale = (float)(span / chordOf(a2));
    outOffset[0] = offset[0] + (float)((mx - cx) / w); outOffset[1] = offset[1] + (float)((my - cy) / h);
}
struct PreparedGradient {
    std::vector<std::array<float, 4>> color;   // position, r, g, b
    std::vector<std::array<float, 2>> opacity;
    explicit PreparedGradient(const FxGradient& g) {
        for (size_t i = 0; i + 3 < g.stops.size(); i += 4) color.push_back({g.stops[i], g.stops[i + 1], g.stops[i + 2], g.stops[i + 3]});
        for (size_t i = 0; i + 1 < g.opacity.size(); i += 2) opacity.push_back({g.opacity[i], g.opacity[i + 1]});
        std::stable_sort(color.begin(), color.end(), [](auto& a, auto& b) { return a[0] < b[0]; });
        std::stable_sort(opacity.begin(), opacity.end(), [](auto& a, auto& b) { return a[0] < b[0]; });
    }
    template <size_t N> static std::array<float, N - 1> at(const std::vector<std::array<float, N>>& stops, float t) {
        std::array<float, N - 1> o{};
        if (stops.empty()) { o.fill(t); return o; }
        auto val = [](const std::array<float, N>& s) { std::array<float, N - 1> r; for (size_t k = 1; k < N; ++k) r[k - 1] = s[k]; return r; };
        if (stops.size() == 1 || t <= stops[0][0]) return val(stops[0]);
        size_t j = 0;
        while (j < stops.size() && stops[j][0] < t) ++j;
        if (j >= stops.size() || j == 0) return val(stops.back());
        const auto& a = stops[j - 1]; const auto& b = stops[j];
        const float k = b[0] > a[0] ? (t - a[0]) / (b[0] - a[0]) : 0;
        for (size_t c = 1; c < N; ++c) o[c - 1] = a[c] + (b[c] - a[c]) * k;
        return o;
    }
    std::array<float, 4> sample(float t) const {
        const auto c = at(color, t);
        const float a = opacity.empty() ? 1.0f : at(opacity, t)[0];
        return {c[0], c[1], c[2], a};
    }
};

// patterns (Pattern Overlay, pattern strokes and glows, the bevel's texture), from the app's list
std::mutex patternLock;
std::vector<FxPatternRef> fxPatterns;
const Image* findPattern(const std::string& name) {
    std::lock_guard<std::mutex> g(patternLock);
    for (const FxPatternRef& p : fxPatterns) if (p.name == name && p.img.w > 0 && p.img.h > 0) return &p.img;
    return nullptr;
}
// after PhotoCraft pattern.rs Placement: where a document point lands on the tile
struct Placement {
    double ox = 0, oy = 0, c = 1, s = 0, inv = 1;
    Placement(double ax, double ay, bool link, const float phase[2], float scale, float angle) {
        ox = (link ? ax : 0.0) + phase[0]; oy = (link ? ay : 0.0) + phase[1];
        inv = std::isfinite(scale) && scale > 0 ? 1.0 / std::max((double)scale, 1e-4) : 1.0;
        const double a = angle * 3.14159265358979 / 180.0; c = std::cos(a); s = std::sin(a);
    }
    void map(double x, double y, double& u, double& v) const {
        const double dx = x - ox, dy = y - oy;
        u = (dx * c - dy * s) * inv; v = (dx * s + dy * c) * inv;
    }
};
std::array<float, 4> samplePattern(const Image& t, const Placement& p, double x, double y) {
    // bilinear and wrapping, premultiplied; a few taps per pixel when the pattern is scaled down
    const int n = std::clamp((int)std::ceil(p.inv - 1e-6), 1, 4);
    float acc[4] = {0, 0, 0, 0};
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            double u, v;
            p.map(x + ((i + 0.5) / n - 0.5), y + ((j + 0.5) / n - 0.5), u, v);
            u -= 0.5; v -= 0.5;
            const double x0 = std::floor(u), y0 = std::floor(v);
            const float fx = (float)(u - x0), fy = (float)(v - y0);
            for (int k = 0; k < 4; ++k) {
                const long px = (long)x0 + (k & 1), py = (long)y0 + (k >> 1);
                const long wx = ((px % t.w) + t.w) % t.w, wy = ((py % t.h) + t.h) % t.h;
                const uint8_t* q = t.at((int)wx, (int)wy);
                const float wgt = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy), a = q[3] / 255.0f;
                for (int c = 0; c < 3; ++c) acc[c] += q[c] / 255.0f * a * wgt;
                acc[3] += a * wgt;
            }
        }
    const float k = 1.0f / (n * n);
    for (float& v : acc) v *= k;
    if (acc[3] <= 0) return {0, 0, 0, 0};
    return {acc[0] / acc[3], acc[1] / acc[3], acc[2] / acc[3], acc[3]};
}

// a float RGBA (straight alpha) buffer over a rect
struct Buffer {
    Rect rect;
    std::vector<float> px;
    Buffer(Rect r = {}) : rect(r), px((size_t)std::max(0, r.x1 - r.x0) * std::max(0, r.y1 - r.y0) * 4, 0.0f) {}
    int w() const { return rect.x1 - rect.x0; }
    float* at(size_t i) { return &px[i * 4]; }
    const float* at(size_t i) const { return &px[i * 4]; }
    size_t count() const { return px.size() / 4; }
};

// colour x coverage composited into dst (both over the same rect)
template <class F> void paint(Buffer& dst, const Map& m, F color, int blend, float opacity) {
    const int w = std::max(1, dst.w());
    for (size_t i = 0; i < dst.count(); ++i) {
        const float a = m.v[i] * opacity;
        if (a <= 0) continue;
        const std::array<float, 4> c = color(i);
        const float s[4] = {c[0], c[1], c[2], c[3] * a};
        compositePixel(blend, dst.at(i), s, dst.rect.x0 + (int)(i % w), dst.rect.y0 + (int)(i / w));
    }
}
void paintColor(Buffer& dst, const Map& m, const float c[3], int blend, float opacity) {
    paint(dst, m, [&](size_t) { return std::array<float, 4>{c[0], c[1], c[2], 1.0f}; }, blend, opacity);
}
void paintPattern(Buffer& dst, const Map& m, const std::string& name, const Placement& place, int blend, float opacity) {
    const Image* tile = findPattern(name);
    if (!tile) return;
    const int w = std::max(1, dst.w());
    paint(dst, m, [&](size_t i) { return samplePattern(*tile, place, dst.rect.x0 + (int)(i % w) + 0.5, dst.rect.y0 + (int)(i / w) + 0.5); }, blend, opacity);
}
void paintGradient(Buffer& dst, const Map& m, const FxGradient& g, Rect bounds, int blend, float opacity) {
    const PreparedGradient pg(g);
    float angle, scale, off[2];
    gradientLayout(g.style, g.angle, g.scale, g.offset, bounds, angle, scale, off);
    const int w = std::max(1, dst.w());
    paint(dst, m, [&](size_t i) {
        return pg.sample(gradientT(g.style, angle, scale, g.reverse, off, bounds, dst.rect.x0 + (int)(i % w) + 0.5f, dst.rect.y0 + (int)(i / w) + 0.5f));
    }, blend, opacity);
}
void paintFx(Buffer& dst, const Map& m, const LayerEffect& e, Rect bounds, double ax, double ay, int blend, float opacity) {
    if (e.paint == FXP_GRADIENT) paintGradient(dst, m, e.gradient, bounds, blend, opacity);
    else if (e.paint == FXP_PATTERN) { const float none[2] = {0, 0}; paintPattern(dst, m, e.pattern, Placement(ax, ay, true, none, e.patternScale, 0), blend, opacity); }
    else paintColor(dst, m, e.color, blend, opacity);
}
// the opacity gain of a gradient glow: opaque from strength range^2 on
float glowGradientGain(float range) { const float r = std::isfinite(range) ? std::clamp(range, 0.01f, 1.0f) : 1.0f; return 1 / (r * r); }
// a glow's paint: a gradient runs along the glow (strength v takes the gradient at 1 - v)
void paintGlow(Buffer& dst, const Map& m, const LayerEffect& g, Rect bounds, double ax, double ay) {
    if (g.paint != FXP_GRADIENT) { paintFx(dst, m, g, bounds, ax, ay, g.blend, g.opacity); return; }
    const PreparedGradient pg(g.gradient);
    const float gain = glowGradientGain(g.range);
    Map strength = m.mapped([&](float v) { return std::min(v * gain, 1.0f); });
    paint(dst, strength, [&](size_t i) { return pg.sample(1 - std::clamp(m.v[i], 0.0f, 1.0f)); }, g.blend, g.opacity);
}

Map shadowMap(const Map& shape, const LayerEffect& s, const GlobalLight& light, bool inner, int ox, int oy) {
    float dx, dy;
    lightOffset(s.globalLight ? light.angle : s.angle, s.distance, dx, dy);
    const Map src = inner ? shape.mapped([](float a) { return 1 - a; }) : shape;
    Map m = src.shifted(dx, dy, inner ? 1.0f : 0.0f);
    float r, bw;
    spreadSplit(s.size, s.spread, r, bw);
    m = dilate(m, r);
    blur(m, bw);
    m = applyLut(std::move(m), contourLut(s.contour));
    noise(m, s.noise, ox, oy);
    if (inner) for (size_t i = 0; i < m.v.size(); ++i) m.v[i] *= shape.v[i];
    return m;
}

Map glowMap(const Map& shape, const LayerEffect& g, bool inner, int ox, int oy) {
    const Map src = inner ? shape.mapped([](float a) { return 1 - a; }) : shape;
    Map m;
    if (g.technique == GLOW_PRECISE) {
        const std::vector<float> d = inner ? distInside(shape) : distOutside(src);
        const float solid = g.size * g.spread, soft = std::max(g.size + 1 - solid, 1e-3f);
        m = Map(shape.w, shape.h, 0.0f);
        for (size_t i = 0; i < m.v.size(); ++i) {
            const float dd = d[i] + 0.5f;
            m.v[i] = dd <= solid ? 1.0f : 0.5f * std::clamp(1 - (dd - solid) / soft, 0.0f, 1.0f);
        }
    } else {
        float r, bw;
        spreadSplit(g.size, g.spread, r, bw);
        m = dilate(src, r);
        blur(m, bw);
    }
    m = applyLut(std::move(m), rangedLut(g.contour, g.range));
    if (inner && g.source == GLOW_CENTER) m = m.mapped([](float v) { return 1 - v; });
    noise(m, g.noise, ox, oy);
    if (inner) for (size_t i = 0; i < m.v.size(); ++i) m.v[i] *= shape.v[i];
    return m;
}

// ---- bevel.rs
enum BevelPaint { PAINT_INNER, PAINT_OUTER, PAINT_BOTH };
struct BevelGeom { BevelPaint paint; float width, depth; bool pillow; float chiselSoft; };
BevelGeom bevelGeom(const LayerEffect& b) {
    const float size = std::max(b.size, 1.0f);
    const bool emboss = b.bevelStyle == BEVEL_EMBOSS || b.bevelStyle == BEVEL_PILLOW;
    BevelGeom g;
    g.paint = b.bevelStyle == BEVEL_OUTER ? PAINT_OUTER : emboss ? PAINT_BOTH : PAINT_INNER;
    g.width = emboss ? std::ceil(size / 2) : size;
    const bool smooth = b.bevelTechnique == BEVEL_SMOOTH;
    g.depth = b.depth * (smooth ? g.width : size / 2) * (b.up ? 1.0f : -1.0f);
    g.pillow = b.bevelStyle == BEVEL_PILLOW;
    g.chiselSoft = b.bevelTechnique == BEVEL_CHISEL_SOFT ? std::max(size / 4, 1.0f) : 0.0f;
    return g;
}
// chiselled height from the inside / outside distances (Photoshop 27.11's measured ramps)
float bevelChiselH(BevelPaint paint, float size, float din, float dout, bool soft) {
    const float ramp = size + 1;
    switch (paint) {
    case PAINT_OUTER:
        if (!soft) { const float top = (size + 2) / ramp; return dout > 0 ? std::clamp((size + 1.5f - dout) / ramp, 0.0f, top) : top; }
        return dout > 0 ? 1 - std::clamp((dout + 0.5f) / ramp, 0.0f, 1.0f) : (size + 2) / ramp;
    case PAINT_BOTH: {
        const float half = size / 2 + 0.5f;
        return din > 0 ? 0.5f + 0.5f * std::clamp(din / half, 0.0f, 1.0f) : 0.5f - 0.5f * std::clamp(dout / half, 0.0f, 1.0f);
    }
    default:
        if (soft) return din > 0 ? std::clamp((din + 1.5f) / ramp, 0.0f, (size + 2) / ramp) : 0.0f;
        return din > 0 ? std::clamp((din + 0.5f) / ramp, 0.0f, 1.0f) : 0.0f;
    }
}
Map bevelHeight(const Map& shape, const LayerEffect& b, const BevelGeom& g, Rect rect, double ax, double ay) {
    const float size = std::max(b.size, 1.0f);
    Map h;
    if (b.bevelTechnique == BEVEL_SMOOTH) { h = shape; tent(h, g.width); }
    else {
        std::vector<float> din, dout;
        bevelDists(shape, size, din, dout);   // sub-pixel sharp edges: flat facets on oblique edges
        const bool soft = g.chiselSoft > 0;
        h = Map(shape.w, shape.h, 0.0f);
        for (size_t i = 0; i < h.v.size(); ++i) h.v[i] = bevelChiselH(g.paint, size, din[i], dout[i], soft);
        if (soft && g.paint == PAINT_BOTH) tent(h, g.chiselSoft);
    }
    if (b.hasBevelContour) {
        std::vector<float> l = contourLut(b.bevelContour);
        if (l.empty()) { l.resize(4096); for (int k = 0; k < 4096; ++k) l[k] = k / 4095.0f; }
        h = applyLut(std::move(h), l);
    }
    if (b.hasTexture) {
        if (const Image* tile = findPattern(b.pattern)) {
            const float unit = std::fabs(b.depth) > 1e-6f ? std::max(std::fabs(g.depth / b.depth), 1e-3f) : std::max(g.width, 1.0f);
            const Placement place(ax, ay, b.link, b.phase, b.patternScale, 0);
            const float k = b.textureDepth / unit;
            for (int y = 0; y < h.h; ++y)
                for (int x = 0; x < h.w; ++x) {
                    const std::array<float, 4> p = samplePattern(*tile, place, rect.x0 + x + 0.5, rect.y0 + y + 0.5);
                    const float l = (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) * p[3];
                    h.v[(size_t)y * h.w + x] += k * (b.textureInvert ? 1 - l : l);
                }
        }
    }
    if (b.soften >= 1) tent(h, b.soften);
    return h;
}
// bevel highlight and shadow maps: [hi, sh]; emboss styles mix their inside and outside halves into the same two
std::vector<Map> bevelMaps(const Map& shape, const LayerEffect& b, const GlobalLight& light, Rect rect, double ax, double ay, BevelPaint& paintOut) {
    const BevelGeom g = bevelGeom(b);
    const Map hmap = bevelHeight(shape, b, g, rect, ax, ay);
    const float angle = b.globalLight ? light.angle : b.angle, altitude = b.globalLight ? light.altitude : b.altitude;
    const float ar = angle * 3.14159265358979f / 180.0f, er = altitude * 3.14159265358979f / 180.0f;
    const float sa = std::sin(ar), ca = std::cos(ar), se = std::sin(er), ce = std::cos(er);
    const float lv[3] = {ca * ce, -sa * ce, se};
    const bool reachPast = g.paint == PAINT_BOTH || (g.paint == PAINT_OUTER && b.bevelTechnique != BEVEL_SMOOTH);
    auto onBevel = [&](long x, long y) {
        if (hmap.get(x, y) > BEVEL_H_EPS) return true;
        return reachPast && (hmap.get(x + 1, y) > BEVEL_H_EPS || hmap.get(x - 1, y) > BEVEL_H_EPS || hmap.get(x, y + 1) > BEVEL_H_EPS || hmap.get(x, y - 1) > BEVEL_H_EPS);
    };
    const std::vector<float> gloss = contourLut(b.gloss);
    auto shadeInto = [&](float depth, int regionKind, Map& hi, Map& sh) {
        hi = Map(shape.w, shape.h, 0.0f); sh = Map(shape.w, shape.h, 0.0f);
        for (long y = 0; y < shape.h; ++y)
            for (long x = 0; x < shape.w; ++x) {
                const size_t i = (size_t)y * shape.w + x;
                const float gx = (hmap.get(x + 1, y) - hmap.get(x - 1, y)) * 0.5f * depth;
                const float gy = (hmap.get(x, y + 1) - hmap.get(x, y - 1)) * 0.5f * depth;
                const float n[3] = {-gx, -gy, 1};
                const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + 1);
                const float shade = (n[0] * lv[0] + n[1] * lv[1] + n[2] * lv[2]) / len;
                const float region = regionKind == 0 ? shape.v[i] : (shape.v[i] < 1 - INSIDE_EPS && onBevel(x, y) ? 1.0f : 0.0f);
                const float k = gloss.empty() ? shade - se : lutAt(gloss, shade) - lutAt(gloss, se);
                if (k > 0) hi.v[i] = std::clamp(k / std::max(1 - se, 1e-3f), 0.0f, 1.0f) * region;
                else sh.v[i] = std::clamp(-k / std::max(se, 1e-3f), 0.0f, 1.0f) * region;
            }
    };
    paintOut = g.paint;
    Map hi, sh;
    if (g.paint != PAINT_BOTH) { shadeInto(g.depth, g.paint == PAINT_OUTER ? 1 : 0, hi, sh); return {hi, sh}; }
    Map ho, so;
    shadeInto(g.depth, 0, hi, sh);
    shadeInto(g.pillow ? -g.depth : g.depth, 1, ho, so);
    auto mix = [&](const Map& a, const Map& bb) {
        Map o(a.w, a.h, 0.0f);
        for (size_t i = 0; i < o.v.size(); ++i) { const float s = shape.v[i]; o.v[i] = (s > INSIDE_EPS ? a.v[i] : 0.0f) + bb.v[i] * (1 - std::min(s, 1.0f)); }
        return o;
    };
    return {mix(hi, ho), mix(sh, so)};
}
// Photoshop draws Satin's Distance 0 as 1 px
float satinDistance(const LayerEffect& s) { return std::max(s.distance, 1.0f); }
Map satinMap(const Map& shape, const LayerEffect& s) {
    float dx, dy;
    lightOffset(s.angle, satinDistance(s), dx, dy);
    Map a = shape.shifted(dx, dy, 0), b = shape.shifted(-dx, -dy, 0);
    tent(a, s.size); tent(b, s.size);
    Map m(shape.w, shape.h, 0.0f);
    for (size_t i = 0; i < m.v.size(); ++i) m.v[i] = std::fabs(a.v[i] - b.v[i]);
    if (s.invert) m = m.mapped([](float v) { return 1 - v; });
    m = applyLut(std::move(m), satinLut(s.contour));
    for (size_t i = 0; i < m.v.size(); ++i) m.v[i] *= shape.v[i];
    return m;
}

// ---- composite.rs
void strokeWidths(const LayerEffect& st, float& in, float& out) {
    in = st.position == STROKE_INSIDE ? st.size : st.position == STROKE_CENTER ? st.size / 2 : 0;
    out = st.position == STROKE_OUTSIDE ? st.size : st.position == STROKE_CENTER ? st.size / 2 : 0;
}
bool strokeOutsideExact(float outW) { return outW >= STROKE_CHAMFER_MAX; }

// coverage of a stroke's band around the shape (what Stroke Emboss bevels)
Map strokeBand(const Map& shape, const LayerEffect& st) {
    float inW, outW;
    strokeWidths(st, inW, outW);
    std::vector<float> din, dout;
    if (inW > 0) din = distInside(shape, CHAMFER);
    if (outW > 0) dout = distOutside(shape, strokeOutsideExact(outW) ? EUCLIDEAN : CHAMFER);
    Map band(shape.w, shape.h, 0.0f);
    for (size_t i = 0; i < band.v.size(); ++i)
        band.v[i] = shape.v[i] > INSIDE_EPS ? (din.empty() ? 0.0f : std::clamp(inW + 0.5f - din[i], 0.0f, 1.0f))
                                            : (dout.empty() ? 0.0f : std::clamp(outW + 0.5f - dout[i], 0.0f, 1.0f));
    return band;
}
bool strokesInside(const std::vector<const LayerEffect*>& strokes) {
    if (strokes.empty()) return false;
    for (const LayerEffect* st : strokes) { float in, out; strokeWidths(*st, in, out); if (out > 0) return false; }
    return true;
}
std::vector<const LayerEffect*> enabledItems(const Layer& l) {
    std::vector<const LayerEffect*> items;
    if (!l.effectsOn) return items;
    for (const LayerEffect& e : l.effects) if (e.enabled && e.kind >= 0 && e.kind < FX_KIND_COUNT) items.push_back(&e);
    return items;
}
// an enabled effect painted inside the layer blends in a mode other than Normal
bool blendsInside(const Layer& l) {
    const std::vector<const LayerEffect*> items = enabledItems(l);
    std::vector<const LayerEffect*> strokes;
    for (const LayerEffect* e : items) if (e->kind == FX_STROKE) strokes.push_back(e);
    const bool strokeInside = strokesInside(strokes);
    for (const LayerEffect* e : items) {
        const bool blends = e->blend != BM_Normal;
        switch (e->kind) {
        case FX_COLOR_OVERLAY: case FX_GRADIENT_OVERLAY: case FX_PATTERN_OVERLAY: case FX_SATIN: case FX_INNER_GLOW: case FX_INNER_SHADOW:
            if (blends) return true; break;
        case FX_STROKE: { float in, out; strokeWidths(*e, in, out); if (in > 0 && blends) return true; break; }
        case FX_BEVEL: {
            const bool bb = e->hiBlend != BM_Normal || e->shBlend != BM_Normal;
            if (e->bevelStyle == BEVEL_STROKE_EMBOSS) { if (strokeInside && bb) return true; }
            else if (bevelGeom(*e).paint == PAINT_INNER && bb) return true;
            break;
        }
        default: break;
        }
    }
    return false;
}
// Blend Interior Effects as Group off: the layer's mode applies to its own pixels only, the interior effects paint
// over the blended result
bool premergesLayer(const Layer& l) {
    if (l.blendInterior) return false;
    if (l.blend == BM_Dissolve) return false;
    if (l.blend == BM_Normal) return blendsInside(l);
    return true;
}
// how far the layer lets a knocked-out drop shadow show beneath its own shape
float shadowSeeThrough(const Layer& l) {
    return l.blend == BM_Normal || l.blend == BM_Dissolve ? 1 - std::clamp(l.fillOpacity, 0.0f, 1.0f) : 1.0f;
}
void knockOutExterior(Map& m, const Map& shape, float fillOpacity) {
    const float seeThrough = 1 - std::clamp(fillOpacity, 0.0f, 1.0f);
    for (size_t i = 0; i < m.v.size(); ++i) m.v[i] *= 1 - shape.v[i] * seeThrough;
}
bool inside(float a) { return a > INSIDE_EPS; }
Map relativeToShape(const Map& m, const Map& shape) {
    Map o(m.w, m.h, 0.0f);
    for (size_t i = 0; i < o.v.size(); ++i) o.v[i] = inside(shape.v[i]) ? std::min(m.v[i] / shape.v[i], 1.0f) : 0.0f;
    return o;
}
float outlineShare(float cov, float l) {
    const float outside = std::max(1 - std::clamp(cov, 0.0f, 1.0f), 0.0f);
    if (outside <= 1e-6f) return 0;
    const float rest = 1 - std::clamp(l, 0.0f, 1.0f);
    return rest <= 1e-6f ? 1.0f : std::min(outside / rest, 1.0f);
}
// the frame a gradient stroke aligned with the layer spans: the shape's pixel bounds grown by the outside width - 1
Rect strokeFrame(const Map& shape, float outW, Rect rect) {
    int x0 = INT32_MAX, y0 = INT32_MAX, x1 = 0, y1 = 0;
    for (int y = 0; y < shape.h; ++y) for (int x = 0; x < shape.w; ++x)
        if (shape.v[(size_t)y * shape.w + x] > INSIDE_EPS) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x + 1); y1 = std::max(y1, y + 1); }
    if (x0 == INT32_MAX) return rect;
    const int grow = std::isfinite(outW) ? std::max((int)std::ceil(std::min(outW, MAX_REACH)) - 1, 0) : 0;
    return {rect.x0 + x0 - grow, rect.y0 + y0 - grow, rect.x0 + x1 + grow, rect.y0 + y1 + grow};
}
void mixPremul(const float* a, const float* b, float k, float* out) {
    const float alpha = a[3] + (b[3] - a[3]) * k;
    if (alpha <= 0) { out[0] = out[1] = out[2] = out[3] = 0; return; }
    for (int c = 0; c < 3; ++c) out[c] = (a[c] * a[3] + (b[c] * b[3] - a[c] * a[3]) * k) / alpha;
    out[3] = alpha;
}

// every effect map of a layer over its region, built from its shape; they depend only on the shape, the settings and
// the light, so they're cached across renders
struct FxMaps {
    Rect rect;
    Map shape;
    std::vector<std::vector<Map>> per;    // per enabled effect
    std::vector<BevelPaint> bevelPaint;
    std::vector<float> din, dout, doutExact;
    std::vector<std::pair<float, Rect>> frames;   // gradient strokes' frames by outside width
};

std::shared_ptr<FxMaps> buildMaps(const Layer& l, Map shape, Rect rect, const GlobalLight& light, double ax, double ay) {
    auto maps = std::make_shared<FxMaps>();
    maps->rect = rect;
    const std::vector<const LayerEffect*> items = enabledItems(l);
    maps->bevelPaint.assign(items.size(), PAINT_INNER);
    std::vector<const LayerEffect*> strokes;
    for (const LayerEffect* e : items) if (e->kind == FX_STROKE) strokes.push_back(e);
    for (size_t i = 0; i < items.size(); ++i) {
        const LayerEffect& e = *items[i];
        std::vector<Map> m;
        switch (e.kind) {
        case FX_DROP_SHADOW: m.push_back(shadowMap(shape, e, light, false, rect.x0, rect.y0)); break;
        case FX_INNER_SHADOW: m.push_back(shadowMap(shape, e, light, true, rect.x0, rect.y0)); break;
        case FX_OUTER_GLOW: m.push_back(glowMap(shape, e, false, rect.x0, rect.y0)); break;
        case FX_INNER_GLOW: m.push_back(glowMap(shape, e, true, rect.x0, rect.y0)); break;
        case FX_SATIN: m.push_back(satinMap(shape, e)); break;
        case FX_BEVEL:
            if (e.bevelStyle == BEVEL_STROKE_EMBOSS) {
                // an Inner Bevel of the outline with its strokes, shading only the strokes
                maps->bevelPaint[i] = strokesInside(strokes) ? PAINT_INNER : PAINT_BOTH;
                if (strokes.empty()) { m = {Map(shape.w, shape.h, 0), Map(shape.w, shape.h, 0)}; break; }
                Map band = strokeBand(shape, *strokes[0]);
                for (size_t k = 1; k < strokes.size(); ++k) { const Map b = strokeBand(shape, *strokes[k]); for (size_t j = 0; j < band.v.size(); ++j) band.v[j] = std::max(band.v[j], b.v[j]); }
                Map outline(shape.w, shape.h, 0);
                for (size_t j = 0; j < outline.v.size(); ++j) outline.v[j] = shape.v[j] > INSIDE_EPS ? shape.v[j] : std::max(shape.v[j], band.v[j]);
                LayerEffect inner = e; inner.bevelStyle = BEVEL_INNER;
                BevelPaint ignored;
                m = bevelMaps(outline, inner, light, rect, ax, ay, ignored);
                for (Map& mm : m) for (size_t j = 0; j < mm.v.size(); ++j) mm.v[j] *= band.v[j];
            } else {
                BevelPaint p;
                m = bevelMaps(shape, e, light, rect, ax, ay, p);
                maps->bevelPaint[i] = p;
            }
            break;
        default: break;
        }
        maps->per.push_back(std::move(m));
    }
    if (!strokes.empty()) {
        bool chamferOut = false, exactOut = false;
        for (const LayerEffect* st : strokes) { float in, out; strokeWidths(*st, in, out); if (out > 0) (strokeOutsideExact(out) ? exactOut : chamferOut) = true; }
        maps->din = distInside(shape, CHAMFER);
        if (chamferOut) maps->dout = distOutside(shape, CHAMFER);
        if (exactOut) maps->doutExact = distOutside(shape, EUCLIDEAN);
        for (const LayerEffect* st : strokes) {
            if (st->paint != FXP_GRADIENT) continue;
            float in, out; strokeWidths(*st, in, out);
            if (std::none_of(maps->frames.begin(), maps->frames.end(), [&](auto& f) { return f.first == out; })) maps->frames.push_back({out, strokeFrame(shape, out, rect)});
        }
    }
    maps->shape = std::move(shape);
    return maps;
}

// a map cropped to `to` (outside the maps' rect: fill)
std::vector<float> cropVec(const FxMaps& maps, const std::vector<float>& v, Rect to, float fill) {
    const int w = to.x1 - to.x0, h = to.y1 - to.y0;
    std::vector<float> out((size_t)std::max(0, w) * std::max(0, h), fill);
    const Rect r = maps.rect;
    const int ix0 = std::max(r.x0, to.x0), iy0 = std::max(r.y0, to.y0), ix1 = std::min(r.x1, to.x1), iy1 = std::min(r.y1, to.y1);
    if (ix1 <= ix0 || iy1 <= iy0 || v.empty()) return out;
    const int sw = r.x1 - r.x0;
    for (int y = iy0; y < iy1; ++y)
        memcpy(&out[(size_t)(y - to.y0) * w + (ix0 - to.x0)], &v[(size_t)(y - r.y0) * sw + (ix0 - r.x0)], sizeof(float) * (ix1 - ix0));
    return out;
}
Map crop(const FxMaps& maps, const Map& m, Rect to, float fill) { Map o; o.w = to.x1 - to.x0; o.h = to.y1 - to.y0; o.v = cropVec(maps, m.v, to, fill); return o; }

// the cache of built maps, keyed by a hash of everything they depend on
uint64_t fnv(uint64_t h, const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}
std::mutex cacheLock;
std::list<std::pair<uint64_t, std::shared_ptr<FxMaps>>> cache;
constexpr size_t CACHE_ENTRIES = 12;

}  // namespace

// ===================================================================== the public part
void setEffectPatterns(const std::vector<FxPatternRef>& patterns) {
    std::lock_guard<std::mutex> g(patternLock);
    fxPatterns = patterns;
    std::lock_guard<std::mutex> c(cacheLock);
    cache.clear();
}

bool layerHasEffects(const Layer& l) {
    if (!l.effectsOn || l.isAdjust()) return false;
    for (const LayerEffect& e : l.effects) if (e.enabled) return true;
    return false;
}

// after PhotoCraft effects.rs margin: pixels an effect stack can reach beyond the layer's shape
int effectsMargin(const Layer& l) {
    float m = 0;
    for (const LayerEffect* e : enabledItems(l)) {
        float r = 0;
        switch (e->kind) {
        case FX_DROP_SHADOW: case FX_INNER_SHADOW: r = e->distance + e->size; break;
        case FX_OUTER_GLOW: case FX_INNER_GLOW: case FX_STROKE: r = e->size; break;
        case FX_SATIN: r = satinDistance(*e) + e->size; break;
        case FX_BEVEL: r = e->size + e->soften; break;
        default: break;
        }
        if (std::isfinite(r)) m = std::max(m, r);
    }
    return (int)std::ceil(std::clamp(m, 0.0f, MAX_REACH)) + 2;
}

// after PhotoCraft composite.rs composite_with_effects: the layer and its effects onto buf (float RGBA over r)
void drawLayerWithEffects(const Layer& l, std::vector<float>& buf, Rect r, const GlobalLight& light, const float* cov) {
    const int margin = effectsMargin(l);
    const Rect lb{l.x, l.y, l.x + l.img.w, l.y + l.img.h};
    if (lb.empty()) return;
    const Rect region{lb.x0 - margin, lb.y0 - margin, lb.x1 + margin, lb.y1 + margin};
    const Rect big{std::max(r.x0, region.x0), std::max(r.y0, region.y0), std::min(r.x1, region.x1), std::min(r.y1, region.y1)};
    if (big.empty()) return;
    // the shape: the layer's alpha after its mask, over the whole region (maps reach across render tiles)
    const int RW = region.x1 - region.x0, RH = region.y1 - region.y0;
    if ((int64_t)RW * RH > 120'000'000) return;
    const double ax = lb.x0, ay = lb.y0;   // linked patterns tile from the layer's top-left
    uint64_t key = 1469598103934665603ull;
    key = fnv(key, &region, sizeof region);
    key = fnv(key, &light, sizeof light);
    const uint32_t maskFlags = (l.hasMask ? 1u : 0u) | (l.maskOn ? 2u : 0u) |
                               (l.hasVectorMask ? 4u : 0u) | (l.vectorMaskOn ? 8u : 0u);
    key = fnv(key, &maskFlags, sizeof maskFlags);
    for (const LayerEffect* e : enabledItems(l)) { const std::string s = e->save(); key = fnv(key, s.data(), s.size()); }
    for (int y = 0; y < l.img.h; ++y) {
        const uint8_t* p = l.img.at(0, y);
        for (int x = 0; x < l.img.w; ++x) key = (key ^ p[x * 4 + 3]) * 1099511628211ull;
        if (l.hasMask && l.maskOn) key = fnv(key, &l.mask[(size_t)y * l.img.w], l.img.w);
    }
    if (l.hasVectorMask && l.vectorMaskOn) {
        key = fnv(key, &l.vectorMaskDensity, sizeof l.vectorMaskDensity);
        key = fnv(key, &l.vectorMaskFeather, sizeof l.vectorMaskFeather);
        key = fnv(key, l.vectorMaskRaster.data(), l.vectorMaskRaster.size());
    }
    std::shared_ptr<FxMaps> maps;
    {
        std::lock_guard<std::mutex> g(cacheLock);
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if (it->first == key) { maps = it->second; cache.splice(cache.begin(), cache, it); break; }
    }
    if (!maps) {
        Map shape(RW, RH, 0.0f);
        for (int y = 0; y < l.img.h; ++y)
            for (int x = 0; x < l.img.w; ++x)
                shape.v[(size_t)(y + lb.y0 - region.y0) * RW + (x + lb.x0 - region.x0)] =
                    l.img.at(x, y)[3] / 255.0f * l.combinedMaskAt(x, y, x + l.x, y + l.y) / 255.0f;
        maps = buildMaps(l, std::move(shape), region, light, ax, ay);
        std::lock_guard<std::mutex> g(cacheLock);
        cache.push_front({key, maps});
        while (cache.size() > CACHE_ENTRIES) cache.pop_back();
    }
    const int w = big.x1 - big.x0, h = big.y1 - big.y0, rw = r.x1 - r.x0;
    const size_t n = (size_t)w * h;
    const std::vector<const LayerEffect*> items = enabledItems(l);
    auto fx = [&](size_t i, size_t k) { return crop(*maps, maps->per[i][k], big, 0.0f); };

    // the content: the layer's own pixels over big, alpha masked; the effect shape is its alpha
    Buffer content(big);
    Map shape(w, h, 0.0f);
    for (int y = big.y0; y < big.y1; ++y)
        for (int x = big.x0; x < big.x1; ++x) {
            const int lx = x - l.x, ly = y - l.y;
            if (lx < 0 || ly < 0 || lx >= l.img.w || ly >= l.img.h) continue;
            const uint8_t* p = l.img.at(lx, ly);
            const size_t i = (size_t)(y - big.y0) * w + (x - big.x0);
            float* c = content.at(i);
            c[0] = p[0] / 255.0f; c[1] = p[1] / 255.0f; c[2] = p[2] / 255.0f;
            c[3] = p[3] / 255.0f * l.combinedMaskAt(lx, ly, x, y) / 255.0f;
            shape.v[i] = c[3];
        }
    // the backdrop under big, which the exterior effects paint on
    Buffer before(big);
    for (int y = big.y0; y < big.y1; ++y) memcpy(&before.px[(size_t)(y - big.y0) * w * 4], &buf[((size_t)(y - r.y0) * rw + (big.x0 - r.x0)) * 4], sizeof(float) * 4 * w);
    Buffer work = before;
    const Rect sb = lb;

    // exterior: drop shadows, then outer glows (the first listed is on top, so paint in reverse)
    for (size_t i = items.size(); i-- > 0;) {
        if (items[i]->kind != FX_DROP_SHADOW) continue;
        Map m = fx(i, 0);
        if (items[i]->knocksOut) knockOutExterior(m, shape, 1 - shadowSeeThrough(l));
        paintColor(work, m, items[i]->color, items[i]->blend, items[i]->opacity);
    }
    for (size_t i = items.size(); i-- > 0;) {
        if (items[i]->kind != FX_OUTER_GLOW) continue;
        Map m = fx(i, 0);
        knockOutExterior(m, shape, l.fillOpacity);
        paintGlow(work, m, *items[i], sb, ax, ay);
    }

    // the layer at fill opacity, its alpha relative to the shape
    const bool interiorGroup = l.blendInterior && l.fillOpacity < 1;
    const float contentFill = interiorGroup ? 1.0f : l.fillOpacity;
    const bool relative = !l.transparencyShapes;
    Buffer lay(big);
    for (size_t i = 0; i < n; ++i) {
        const float* p = content.at(i);
        float* q = lay.at(i);
        q[0] = p[0]; q[1] = p[1]; q[2] = p[2];
        q[3] = !inside(shape.v[i]) ? 0.0f : relative ? contentFill * std::min(p[3] / shape.v[i], 1.0f) : contentFill;
    }
    const bool premerge = premergesLayer(l);
    if (premerge)
        for (size_t i = 0; i < n; ++i) {
            float b[4] = {work.at(i)[0], work.at(i)[1], work.at(i)[2], work.at(i)[3]};
            compositePixel(l.blend, b, lay.at(i), big.x0 + (int)(i % w), big.y0 + (int)(i / w));
            memcpy(lay.at(i), b, sizeof b);
        }
    std::vector<const LayerEffect*> strokes;
    for (const LayerEffect* e : items) if (e->kind == FX_STROKE) strokes.push_back(e);

    // interior: pattern, gradient and colour overlays, satin, inner glows, inner shadows
    Map full(w, h, 0.0f);
    for (size_t i = 0; i < n; ++i) full.v[i] = inside(shape.v[i]) ? 1.0f : 0.0f;
    for (size_t i = items.size(); i-- > 0;)
        if (items[i]->kind == FX_PATTERN_OVERLAY) paintPattern(lay, full, items[i]->pattern, Placement(ax, ay, items[i]->link, items[i]->phase, items[i]->patternScale, items[i]->patternAngle), items[i]->blend, items[i]->opacity);
    for (size_t i = items.size(); i-- > 0;)
        if (items[i]->kind == FX_GRADIENT_OVERLAY) paintGradient(lay, full, items[i]->gradient, sb, items[i]->blend, items[i]->opacity);
    for (size_t i = items.size(); i-- > 0;)
        if (items[i]->kind == FX_COLOR_OVERLAY) paintColor(lay, full, items[i]->color, items[i]->blend, items[i]->opacity);
    for (size_t i = items.size(); i-- > 0;)
        if (items[i]->kind == FX_SATIN) paintColor(lay, relativeToShape(fx(i, 0), shape), items[i]->color, items[i]->blend, items[i]->opacity);
    for (size_t i = items.size(); i-- > 0;)
        if (items[i]->kind == FX_INNER_GLOW) paintGlow(lay, relativeToShape(fx(i, 0), shape), *items[i], sb, ax, ay);
    if (interiorGroup) for (size_t i = 0; i < n; ++i) lay.at(i)[3] *= std::max(l.fillOpacity, 0.0f);
    for (size_t i = items.size(); i-- > 0;)
        if (items[i]->kind == FX_INNER_SHADOW) paintColor(lay, relativeToShape(fx(i, 0), shape), items[i]->color, items[i]->blend, items[i]->opacity);

    // strokes' distance fields over big
    std::vector<float> din, dout, doutExact;
    if (!strokes.empty()) {
        din = cropVec(*maps, maps->din, big, 0.0f);
        if (!maps->dout.empty()) dout = cropVec(*maps, maps->dout, big, FAR);
        if (!maps->doutExact.empty()) doutExact = cropVec(*maps, maps->doutExact, big, FAR);
    }
    auto frameOf = [&](const LayerEffect& st) {
        float in, out; strokeWidths(st, in, out);
        for (auto& f : maps->frames) if (f.first == out) return f.second;
        return sb;
    };
    // inside parts of the strokes over the layer (bottom instance first)
    for (size_t s = strokes.size(); s-- > 0;) {
        const LayerEffect& st = *strokes[s];
        float inW, outW; strokeWidths(st, inW, outW);
        if (inW <= 0) continue;
        Map m(w, h, 0.0f);
        for (size_t i = 0; i < n; ++i) m.v[i] = inside(shape.v[i]) ? std::clamp(inW + 0.5f - din[i], 0.0f, 1.0f) : 0.0f;
        if (st.blend == BM_Normal) {
            // a Normal stroke replaces the layer under it instead of blending with it
            Buffer strokePx(big);
            paintFx(strokePx, m, st, frameOf(st), ax, ay, BM_Normal, st.opacity);
            for (size_t i = 0; i < n; ++i) {
                const float* sp = strokePx.at(i);
                if (sp[3] <= 0) continue;
                float* p = lay.at(i);
                const float kept = p[3] * (1 - std::clamp(m.v[i], 0.0f, 1.0f)), alpha = kept + sp[3];
                if (alpha > 0) { for (int c = 0; c < 3; ++c) p[c] = (p[c] * kept + sp[c] * sp[3]) / alpha; p[3] = std::min(alpha, 1.0f); }
            }
        } else paintFx(lay, m, st, frameOf(st), ax, ay, st.blend, st.opacity);
    }
    // bevels painted with the layer (inner), relative to its shape
    auto paintBevel = [&](Buffer& target, BevelPaint kind, const Map* rel) {
        for (size_t i = items.size(); i-- > 0;) {
            if (items[i]->kind != FX_BEVEL || maps->bevelPaint[i] != kind) continue;
            const Map hi = rel ? relativeToShape(fx(i, 0), *rel) : fx(i, 0), sh = rel ? relativeToShape(fx(i, 1), *rel) : fx(i, 1);
            paintColor(target, hi, items[i]->hiColor, items[i]->hiBlend, items[i]->hiOpacity);
            paintColor(target, sh, items[i]->shColor, items[i]->shBlend, items[i]->shOpacity);
        }
    };
    paintBevel(lay, PAINT_INNER, &shape);
    for (size_t i = 0; i < n; ++i) lay.at(i)[3] *= std::min(shape.v[i], 1.0f);

    // outside parts of the strokes, beneath the layer; a higher stroke covers the ones below it
    bool anyOutside = false;
    for (const LayerEffect* st : strokes) { float in, out; strokeWidths(*st, in, out); anyOutside |= out > 0; }
    if (anyOutside) {
        const Buffer base = work;
        std::vector<float> acc(n * 4, 0.0f), cover(n, 0.0f);
        for (const LayerEffect* stp : strokes) {
            const LayerEffect& st = *stp;
            float inW, outW; strokeWidths(st, inW, outW);
            if (outW <= 0) continue;
            const std::vector<float>& d = strokeOutsideExact(outW) ? doutExact : dout;
            std::vector<float> share(n, 0.0f);
            for (size_t i = 0; i < n; ++i) {
                const float band = std::clamp(outW + 0.5f - d[i], 0.0f, 1.0f);
                float k = inside(shape.v[i]) ? band * outlineShare(shape.v[i], lay.at(i)[3]) : band;
                k *= st.opacity;
                if (st.blend == BM_Dissolve) k = k > 0 && hashNoise(big.x0 + (long)(i % w), big.y0 + (long)(i / w)) < k ? 1.0f : 0.0f;
                share[i] = k * (1 - cover[i]);
                cover[i] += share[i];
            }
            Buffer blended = base;
            Map ones(w, h, 0.0f);
            for (size_t i = 0; i < n; ++i) ones.v[i] = share[i] > 0 ? 1.0f : 0.0f;
            paintFx(blended, ones, st, frameOf(st), ax, ay, st.blend == BM_Dissolve ? BM_Normal : st.blend, 1.0f);
            for (size_t i = 0; i < n; ++i) {
                if (share[i] <= 0) continue;
                const float* b = blended.at(i);
                for (int c = 0; c < 3; ++c) acc[i * 4 + c] += share[i] * b[c] * b[3];
                acc[i * 4 + 3] += share[i] * b[3];
            }
        }
        for (size_t i = 0; i < n; ++i) {
            if (cover[i] <= 0) continue;
            float* p = work.at(i);
            const float k = 1 - std::min(cover[i], 1.0f), alpha = p[3] * k + acc[i * 4 + 3];
            if (alpha > 0) { for (int c = 0; c < 3; ++c) p[c] = (p[c] * p[3] * k + acc[i * 4 + c]) / alpha; p[3] = std::min(alpha, 1.0f); }
        }
    }
    paintBevel(work, PAINT_OUTER, nullptr);

    // the layer (with its interior effects) onto the exterior result, in its mode
    const int mode = premerge ? (int)BM_Normal : l.blend;
    for (size_t i = 0; i < n; ++i)
        if (lay.at(i)[3] > 0) compositePixel(mode, work.at(i), lay.at(i), big.x0 + (int)(i % w), big.y0 + (int)(i / w));
    // emboss styles shade the composited layer
    paintBevel(work, PAINT_BOTH, nullptr);

    // back into the buffer at layer opacity (a clipped layer only where its base shows)
    for (int y = big.y0; y < big.y1; ++y)
        for (int x = big.x0; x < big.x1; ++x) {
            const size_t i = (size_t)(y - big.y0) * w + (x - big.x0);
            float* dst = &buf[((size_t)(y - r.y0) * rw + (x - r.x0)) * 4];
            const float k = l.opacity * (cov ? cov[(size_t)(y - r.y0) * rw + (x - r.x0)] : 1.0f);
            if (l.blend == BM_Dissolve) { if (hashNoise(x, y) < k) memcpy(dst, work.at(i), sizeof(float) * 4); continue; }
            float out[4];
            mixPremul(before.at(i), work.at(i), k, out);
            memcpy(dst, out, sizeof out);
        }
}

// ===================================================================== self-tests (after PhotoCraft compose/src/effects/tests.rs)
namespace LayerFxTests {
namespace {
Map square(int n, int a, int b) { Map m(n, n, 0.0f); for (int y = a; y < b; ++y) for (int x = a; x < b; ++x) m.v[(size_t)y * n + x] = 1; return m; }
bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }
// the tent as a direct convolution (two box kernels of width w), the oracle for the running sums
void tentDirect(Map& m, float w) {
    w = boxWidth(w);
    const float half = w / 2;
    const int r = (int)std::max(0.0f, std::ceil(half - 0.5f));
    std::vector<float> box;
    float sum = 0;
    for (int i = -r; i <= r; ++i) { const float v = std::max(0.0f, std::min(i + 0.5f, half) - std::max(i - 0.5f, -half)); box.push_back(v); sum += v; }
    for (float& v : box) v /= sum;
    std::vector<float> k(box.size() * 2 - 1, 0.0f);
    for (size_t i = 0; i < box.size(); ++i) for (size_t j = 0; j < box.size(); ++j) k[i + j] += box[i] * box[j];
    const int kr = (int)(k.size() - 1) / 2;
    std::vector<float> tmp(m.v.size(), 0.0f);
    for (int y = 0; y < m.h; ++y) for (int x = 0; x < m.w; ++x) { float a = 0; for (size_t i = 0; i < k.size(); ++i) { const int xx = x + (int)i - kr; if (xx >= 0 && xx < m.w) a += m.v[(size_t)y * m.w + xx] * k[i]; } tmp[(size_t)y * m.w + x] = a; }
    for (int y = 0; y < m.h; ++y) for (int x = 0; x < m.w; ++x) { float a = 0; for (size_t i = 0; i < k.size(); ++i) { const int yy = y + (int)i - kr; if (yy >= 0 && yy < m.h) a += tmp[(size_t)yy * m.w + x] * k[i]; } m.v[(size_t)y * m.w + x] = a; }
}
LayerEffect bevelOf(int style, int technique) {
    LayerEffect b = defaultEffect(FX_BEVEL);
    b.bevelStyle = style; b.bevelTechnique = technique; b.size = 5; b.angle = 90; b.globalLight = false;
    return b;
}
std::vector<Map> bevel(const Map& shape, const LayerEffect& b, BevelPaint& p) { return bevelMaps(shape, b, GlobalLight{}, {0, 0, shape.w, shape.h}, 0, 0, p); }
}  // namespace

bool distancesAndBlurs() {
    // edt_is_exact, edt_two_seeds, an_empty_distance_transform_allocates_nothing
    {
        const int w = 7, h = 5;
        std::vector<uint8_t> in(w * h, 0); in[2 * w + 3] = 1;
        std::vector<float> d; std::vector<int> nr;
        edtNearest(in, w, h, d, nr);
        if (d[2 * w + 3] != 0 || !near(d[2 * w + 6], 3, 1e-6f) || !near(d[0], std::sqrt(13.0f), 1e-5f) || !near(d[4 * w + 5], std::sqrt(8.0f), 1e-5f)) return false;
        std::vector<uint8_t> two(10, 0); two[0] = two[9] = 1;
        edtNearest(two, 10, 1, d, nr);
        const float want[10] = {0, 1, 2, 3, 4, 4, 3, 2, 1, 0};
        for (int i = 0; i < 10; ++i) if (d[i] != want[i]) return false;
        edtNearest({}, 0, 1 << 30, d, nr);
        if (!d.empty()) return false;
    }
    // chamfer_uses_euclidean_step_lengths: knight + straight, not sqrt 10
    {
        std::vector<float> start(81, CHAMFER_INF); start[0] = 0;
        const std::vector<float> d = chamferFrom(start, 9, 9);
        auto at = [&](int x, int y) { return d[(size_t)y * 9 + x]; };
        if (!near(at(3, 0), 3, 1e-5f) || !near(at(2, 2), 2 * 1.41421356f, 1e-5f) || !near(at(1, 2), std::sqrt(5.0f), 1e-5f) ||
            !near(at(1, 3), std::sqrt(5.0f) + 1, 1e-5f) || !near(at(2, 3), std::sqrt(5.0f) + 1.41421356f, 1e-5f)) return false;
    }
    // spread_dilates_with_the_chamfer_metric
    {
        Map m(9, 9, 0.0f); m.v[4 * 9 + 4] = 1;
        const Map d = dilate(m, 3);
        if (!near(d.v[7 * 9 + 5], 0.764f, 1e-3f) || !near(d.v[7 * 9 + 6], 4 - std::sqrt(5.0f) - 1.41421356f, 1e-4f) || d.v[4 * 9 + 7] != 1) return false;
    }
    // blur_preserves_mass
    {
        Map m(21, 21, 0.0f); m.v[10 * 21 + 10] = 1;
        blur(m, 6);
        float sum = 0; for (float v : m.v) sum += v;
        if (!near(sum, 1, 1e-4f) || m.v[10 * 21 + 10] >= 1) return false;
    }
    // running_sum_tent_matches_the_kernel
    for (float width : {1.0f, 2.0f, 3.5f, 5.0f, 8.25f, 41.0f}) {
        Map m(37, 23, 0.0f);
        for (size_t i = 0; i < m.v.size(); ++i) m.v[i] = (float)((i * 7919) % 101) / 100.0f;
        Map want = m;
        tent(m, width); tentDirect(want, width);
        for (size_t i = 0; i < m.v.size(); ++i) if (!near(m.v[i], want.v[i], 1e-4f)) return false;
    }
    // box_blur_preserves_faint_coverage_and_empty_gaps
    {
        const double src[11] = {0, 0.3, 0.7, 0, 0, 0, 0, 1e-20, 0, 0, 0};
        double out[11];
        boxLine(src, 11, 0, out, 11, 3);
        if (out[5] != 0 || out[10] != 0 || std::fabs(out[7] - 1e-20 / 3) > 1e-30) return false;
    }
    // shifting_by_hostile_distances_does_not_overflow
    for (float d : {1.0e30f, -1.0e30f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
        if (square(12, 5, 7).shifted(d, d, 0).v.size() != 144) return false;
    return true;
}

bool gradientsAndLight() {
    // gradient_geometry
    const Rect b{0, 0, 100, 100};
    const float o[2] = {0, 0};
    auto t = [&](int s, float x, float y) { return gradientT(s, 0, 1, false, o, b, x, y); };
    if (!(t(FXG_LINEAR, 0, 50) < 0.01f) || !near(t(FXG_LINEAR, 50.5f, 50), 0.5f, 1e-6f) || !(t(FXG_LINEAR, 100, 50) > 0.99f)) return false;
    if (!(t(FXG_REFLECTED, 50.5f, 50) < 1e-6f) || !near(t(FXG_REFLECTED, 0, 50), 1, 1e-6f)) return false;
    if (!(t(FXG_RADIAL, 50, 50) < 1e-6f) || !near(t(FXG_RADIAL, 50, 0), 1, 1e-6f) || !near(t(FXG_DIAMOND, 75, 75), 1, 1e-6f)) return false;
    if (!near(t(FXG_ANGLE, 50, 0), 0.75f, 1e-3f) || !(gradientT(FXG_LINEAR, 0, 1, true, o, b, 0, 50) > 0.99f)) return false;
    // effect_gradients_snap_end_points_and_sample_corners: 87 degrees over 600 x 60 at (99, 422)
    const Rect frame{99, 422, 699, 482};
    float a, sc, off[2];
    gradientLayout(FXG_LINEAR, 87, 1, o, frame, a, sc, off);
    if (!near(a, std::atan2(60.0f, 3.0f) * 180.0f / 3.14159265f, 1e-3f)) return false;
    auto tt = [&](float x, float y) { return gradientT(FXG_LINEAR, a, sc, false, off, frame, x, y); };
    if (!near(tt(399, 452.5f), 0.5f, 1e-4f) || !(tt(400.5f, 422.5f) > 0.99f) || !(tt(397.5f, 482.5f) < 0.01f)) return false;
    // offsets_follow_light
    float dx, dy;
    lightOffset(120, 10, dx, dy);
    return dx == 5 && dy == 9;
}

bool bevelsMatchPhotoCraft() {
    BevelPaint p;
    // smooth_inner_bevel_lights_the_top_edge_inside_only
    const Map sq = square(40, 10, 30);
    std::vector<Map> m = bevel(sq, bevelOf(BEVEL_INNER, BEVEL_SMOOTH), p);
    auto at = [](const Map& mm, int x, int y) { return mm.v[(size_t)y * mm.w + x]; };
    if (p != PAINT_INNER || !(at(m[0], 20, 10) > 0.5f) || at(m[1], 20, 10) != 0 || !(at(m[1], 20, 29) > 0.5f)) return false;
    if (!(at(m[0], 20, 20) < 1e-3f) || !(at(m[1], 20, 20) < 1e-3f) || at(m[0], 20, 8) != 0 || !(at(m[0], 20, 15) < 0.05f)) return false;
    // chisel_facets_match_photoshop (size 10, light from the top at 30 degrees)
    auto amount = [](float g) { const float se = std::sin(30 * 3.14159265f / 180), ce = std::cos(30 * 3.14159265f / 180); return ((g * ce + se) / std::sqrt(1 + g * g) - se) / (1 - se); };
    const Map big = square(80, 20, 60);
    auto maps = [&](int style, int tech) { LayerEffect b = bevelOf(style, tech); b.size = 10; BevelPaint q; return bevel(big, b, q); };
    auto col = [](const Map& mm, int y) { return mm.v[(size_t)y * 80 + 40]; };
    const float facet = amount(10.0f / 22.0f);
    const std::vector<Map> hard = maps(BEVEL_INNER, BEVEL_CHISEL_HARD);
    for (int y = 20; y < 30; ++y) if (!near(col(hard[0], y), facet, 0.01f)) return false;
    if (!(col(hard[0], 30) > 0.05f && col(hard[0], 30) < facet)) return false;
    const std::vector<Map> soft = maps(BEVEL_INNER, BEVEL_CHISEL_SOFT);
    if (!near(col(soft[0], 20), amount(1.5f * 10.0f / 22.0f), 0.01f) || !near(col(soft[0], 24), facet, 0.01f)) return false;
    const std::vector<Map> outer = maps(BEVEL_OUTER, BEVEL_CHISEL_HARD);
    if (!near(col(outer[1], 70), col(outer[1], 61), 1e-4f) || !(col(outer[1], 71) > 0.05f && col(outer[1], 71) < col(outer[1], 70)) || col(outer[1], 72) != 0) return false;
    // emboss_paints_both_sides_and_pillow_flips_the_outside
    m = bevel(sq, bevelOf(BEVEL_EMBOSS, BEVEL_SMOOTH), p);
    if (p != PAINT_BOTH || m.size() != 2 || !(at(m[0], 20, 10) > 0.3f && at(m[0], 20, 9) > 0.3f)) return false;
    m = bevel(sq, bevelOf(BEVEL_PILLOW, BEVEL_SMOOTH), p);
    if (!(at(m[0], 20, 10) > 0.3f && at(m[1], 20, 9) > 0.3f)) return false;
    // emboss_width_rounds_up_and_shades_past_the_blur
    LayerEffect e = bevelOf(BEVEL_EMBOSS, BEVEL_SMOOTH);
    e.size = 41;
    if (bevelGeom(e).width != 21 || bevelGeom(e).depth != 21) return false;
    e.size = 5;
    if (bevelGeom(e).width != 3) return false;
    e.size = 9;
    m = bevel(square(60, 20, 40), e, p);
    long r; double f, norm;
    boxGeom(bevelGeom(e).width, r, f, norm);
    const int row = 39 + (int)(2 * r) + 1;   // the last shape row + the tent's reach + 1
    return m[1].v[(size_t)row * 60 + 30] > 0 && m[1].v[(size_t)(row + 1) * 60 + 30] == 0;
}

bool glowsShadowsAndSatin() {
    // glow_range_stretches_the_contour
    LayerEffect g = defaultEffect(FX_OUTER_GLOW);
    const std::vector<float> l = rangedLut(g.contour, 0.5f);
    if (l.empty() || !near(lutAt(l, 0.25f), 0.5f, 1e-3f) || !near(lutAt(l, 0.75f), 1, 1e-6f) || !rangedLut(g.contour, 1).empty()) return false;
    // glows_match_photoshop: an outer precise glow of 10 px reads 47, 93, 140, 186, 232 at 2..10 px out
    const Map sq = square(60, 20, 40);
    auto glow = [](int tech, float size, float spread, int source) { LayerEffect e = defaultEffect(FX_OUTER_GLOW); e.blend = BM_Normal; e.opacity = 1; e.technique = tech; e.size = size; e.spread = spread; e.source = source; return e; };
    auto at = [](const Map& m, int x) { return m.v[(size_t)30 * 60 + x]; };
    Map m = glowMap(sq, glow(GLOW_PRECISE, 10, 0, GLOW_EDGE), false, 0, 0);
    const int ds[5] = {2, 4, 6, 8, 10}; const float ps[5] = {47, 93, 140, 186, 232};
    for (int k = 0; k < 5; ++k) if (!near(255 * (1 - at(m, 20 - ds[k])), ps[k], 1.5f)) return false;
    m = glowMap(sq, glow(GLOW_PRECISE, 10, 0.4f, GLOW_EDGE), false, 0, 0);
    if (!near(at(m, 16), 1, 1e-6f) || !(at(m, 14) < 1)) return false;
    for (int t : {GLOW_PRECISE, GLOW_SOFTER}) {
        const Map e = glowMap(sq, glow(t, 6, 0, GLOW_EDGE), true, 0, 0), c = glowMap(sq, glow(t, 6, 0, GLOW_CENTER), true, 0, 0);
        for (int x = 20; x < 40; ++x) if (!near(at(c, x), 1 - at(e, x), 1e-5f)) return false;
    }
    // satin_at_distance_zero_matches_photoshop: rows from the top edge read 82, 102, 123, 128 over #808080
    LayerEffect s = defaultEffect(FX_SATIN);
    s.blend = BM_Normal; s.opacity = 1; s.angle = 90; s.distance = 0; s.size = 5; s.invert = false;
    const Map sat = satinMap(square(60, 5, 55), s);
    const int rows[5] = {5, 7, 9, 11, 30}; const float grays[5] = {82, 102, 123, 128, 128};
    for (int k = 0; k < 5; ++k) if (!near(sat.v[(size_t)rows[k] * 60 + 30], 1 - grays[k] / 128, 0.02f)) return false;
    // shadow_noise_speckles_soft_coverage_deterministically
    auto shadow = [](float n, int ox, int oy) { LayerEffect e = defaultEffect(FX_DROP_SHADOW); e.angle = 0; e.globalLight = false; e.distance = 0; e.size = 6; e.noise = n; return shadowMap(square(40, 5, 35), e, GlobalLight{}, false, ox, oy); };
    const Map plain = shadow(0, 0, 0), noisy = shadow(0.5f, 0, 0), again = shadow(0.5f, 0, 0), moved = shadow(0.5f, 100, 100), heavy = shadow(1, 0, 0);
    float diff = 0;
    for (size_t i = 0; i < plain.v.size(); ++i) { diff += std::fabs(plain.v[i] - noisy.v[i]); if (noisy.v[i] != again.v[i] || noisy.v[i] < 0 || noisy.v[i] > 1) return false; }
    if (!(diff > 5) || noisy.v == moved.v) return false;
    if (!std::any_of(heavy.v.begin(), heavy.v.end(), [](float v) { return v < 0.5f; }) || !std::any_of(heavy.v.begin(), heavy.v.end(), [](float v) { return v > 0.5f; })) return false;
    // effect_noise_stays_inside_the_visible_falloff (#7833)
    const Map small = square(80, 35, 45);
    LayerEffect gl = glow(GLOW_SOFTER, 10, 0, GLOW_EDGE), sh = defaultEffect(FX_DROP_SHADOW);
    sh.angle = 0; sh.globalLight = false; sh.distance = 0; sh.size = 10;
    const Map gp = glowMap(small, gl, false, 0, 0); gl.noise = 0.5f; const Map gn = glowMap(small, gl, false, 0, 0);
    const Map sp = shadowMap(small, sh, GlobalLight{}, false, 0, 0); sh.noise = 0.5f; const Map sn = shadowMap(small, sh, GlobalLight{}, false, 0, 0);
    for (size_t i = 0; i < gp.v.size(); ++i) {
        if (gp.v[i] < 1.0f / 255 && gn.v[i] > 2.0f / 255) return false;
        if (sp.v[i] < 1.0f / 255 && sn.v[i] > 2.0f / 255) return false;
    }
    return true;
}

bool strokeEmbossCountsInside() {
    // an_inside_stroke_emboss_counts_as_an_interior_blend
    Layer l;
    l.effects.push_back(defaultEffect(FX_STROKE));       // inside, 1 px
    LayerEffect b = defaultEffect(FX_BEVEL); b.bevelStyle = BEVEL_STROKE_EMBOSS;
    l.effects.push_back(b);
    if (!blendsInside(l)) return false;
    l.effects[0].position = STROKE_OUTSIDE;
    return !blendsInside(l);
}

// the whole stack on a real layer: a red square with a drop shadow over white, then Fill 0 % with an outside stroke,
// a colour overlay, the effects' switch, and the settings' text round trip
bool compositesOverBackdrop() {
    Doc d = newDoc(60, 60, true);
    Layer sq = emptyLayer(d, "Square");
    for (int y = 20; y < 40; ++y) for (int x = 20; x < 40; ++x) { uint8_t* p = sq.img.at(x, y); p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255; }
    LayerEffect shadow = defaultEffect(FX_DROP_SHADOW);
    shadow.opacity = 1; shadow.globalLight = false; shadow.angle = 90; shadow.distance = 6; shadow.size = 0;   // straight down, hard
    sq.effects.push_back(shadow);
    d.layers.push_back(sq);
    Image out;
    composite(d, out, {0, 0, 60, 60}, false);
    auto px = [&](int x, int y) { return out.at(x, y); };
    if (!(px(30, 30)[0] > 250 && px(30, 30)[1] < 5)) return false;                 // the layer on top of its shadow
    if (!(px(30, 43)[0] < 10 && px(30, 43)[1] < 10)) return false;                 // a black shadow below it
    if (!(px(30, 50)[0] > 250 && px(30, 50)[1] > 250)) return false;               // white beyond the shadow
    if (!(px(30, 16)[0] > 250 && px(30, 16)[1] > 250)) return false;               // nothing above (the light is above)
    // Fill 0 %: the red goes, the stroke around it stays
    Layer& l = d.layers.back();
    l.effects.clear();
    LayerEffect stroke = defaultEffect(FX_STROKE);
    stroke.position = STROKE_OUTSIDE; stroke.size = 3; stroke.color[0] = 0; stroke.color[1] = 0; stroke.color[2] = 1;
    l.effects.push_back(stroke);
    l.fillOpacity = 0;
    composite(d, out, {0, 0, 60, 60}, false);
    if (!(px(30, 30)[0] > 250 && px(30, 30)[1] > 250 && px(30, 30)[2] > 250)) return false;   // see-through middle
    if (!(px(30, 18)[2] > 250 && px(30, 18)[0] < 5)) return false;                             // blue stroke outside
    if (!(px(30, 15)[1] > 250)) return false;                                                   // nothing past 3 px
    // a colour overlay recolours the layer; the effects' switch hides them all
    l.fillOpacity = 1;
    LayerEffect overlay = defaultEffect(FX_COLOR_OVERLAY);
    overlay.color[0] = 0; overlay.color[1] = 1; overlay.color[2] = 0;
    l.effects.push_back(overlay);
    composite(d, out, {0, 0, 60, 60}, false);
    if (!(px(30, 30)[1] > 250 && px(30, 30)[0] < 5)) return false;
    l.effectsOn = false;
    composite(d, out, {0, 0, 60, 60}, false);
    if (!(px(30, 30)[0] > 250 && px(30, 30)[1] < 5) || !(px(30, 18)[2] > 250 && px(30, 18)[0] > 250)) return false;
    // the text form keeps every setting
    LayerEffect e = defaultEffect(FX_BEVEL);
    e.bevelStyle = BEVEL_PILLOW; e.bevelTechnique = BEVEL_CHISEL_SOFT; e.depth = 2.5f; e.up = false; e.gloss = fxContourPreset(5);
    e.hasTexture = true; e.pattern = "Gray Granite, 50%"; e.phase[0] = 3; e.hiColor[1] = 0.25f; e.gradient.stops = {0, 1, 0, 0, 0.5f, 0, 1, 0, 1, 0, 0, 1};
    LayerEffect back;
    return back.load(e.save()) && back.save() == e.save() && back.pattern == e.pattern && back.gloss.name == "Gaussian" &&
           back.gloss.corners == e.gloss.corners && back.gradient.stops.size() == 12 && !back.load("fx1 kind=99");
}

// chiselled bevel distances (after PhotoCraft effects/tests.rs edge_offset_places_a_straight_edge_by_its_coverage,
// bevel_distances_equal_the_plain_ones_without_anti_aliasing, chisel_distance_has_no_ripple_along_oblique_edges,
// chisel_distance_is_close_on_round_shapes, chisel_facets_are_flat_along_oblique_edges,
// bevel_distances_survive_degenerate_maps)
namespace {
const float PI_F = 3.14159265358979f;
template <class F> Map supersampled(int w, int h, F inside) {
    Map m(w, h, 0.0f);
    const int N = 16;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int hit = 0;
            for (int sy = 0; sy < N; ++sy) for (int sx = 0; sx < N; ++sx) hit += inside(x + (sx + 0.5f) / N, y + (sy + 0.5f) / N) ? 1 : 0;
            m.v[(size_t)y * w + x] = hit / (float)(N * N);
        }
    return m;
}
Map aaBar(int w, int h, float deg, float len, float wid) {
    const float sn = std::sin(deg * PI_F / 180), cs = std::cos(deg * PI_F / 180), cx = w / 2.0f, cy = h / 2.0f;
    return supersampled(w, h, [&](float px, float py) {
        px -= cx; py -= cy;
        const float u = px * cs + py * sn, v = -px * sn + py * cs;
        return std::fabs(u) <= len / 2 && std::fabs(v) <= wid / 2;
    });
}
// ripple and bias of a distance field on an aaBar: the worst standard deviation of the error among pixels at the same
// true distance from a long edge (0.5 px bins, 0.6..8 px, away from the ends), and the worst mean error of a bin
void barRipple(const std::vector<float>& f, int w, int h, float deg, float wid, bool inside, float& ripple, float& bias) {
    const float sn = std::sin(deg * PI_F / 180), cs = std::cos(deg * PI_F / 180);
    std::vector<std::vector<float>> bins(16);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float px = x + 0.5f - w / 2.0f, py = y + 0.5f - h / 2.0f;
            const float u = px * cs + py * sn, v = -px * sn + py * cs;
            const float truth = inside ? wid / 2 - std::fabs(v) : std::fabs(v) - wid / 2;
            if (std::fabs(u) < 40 && truth >= 0.6f && truth < 8.0f) bins[(size_t)(truth * 2)].push_back(f[(size_t)y * w + x] - truth);
        }
    ripple = bias = 0;
    for (const auto& b : bins) {
        if (b.size() <= 8) continue;
        float mean = 0; for (float e : b) mean += e; mean /= b.size();
        float var = 0; for (float e : b) var += (e - mean) * (e - mean);
        ripple = std::max(ripple, std::sqrt(var / b.size())); bias = std::max(bias, std::fabs(mean));
    }
}
float halfPlaneCoverage(float nx, float ny, float s) {
    const int N = 64; int hit = 0;
    for (int y = 0; y < N; ++y) for (int x = 0; x < N; ++x) { const float px = (x + 0.5f) / N - 0.5f, py = (y + 0.5f) / N - 0.5f; hit += nx * px + ny * py + s >= 0 ? 1 : 0; }
    return hit / (float)(N * N);
}
}  // namespace

bool chiselDistancesMatchPhotoCraft() {
    // edge_offset_places_a_straight_edge_by_its_coverage
    for (int step = 0; step <= 12; ++step) {
        const float a = step * 7.5f * PI_F / 180, sn = std::sin(a), cs = std::cos(a);
        for (int k = -12; k <= 12; ++k) {
            const float s = k * 0.05f, c = halfPlaneCoverage(cs, sn, s);
            if (c < 0.03f || c > 0.97f) continue;
            if (std::fabs(edgeOffset(cs, sn, c) - s) >= 0.03f) return false;
        }
    }
    if (std::fabs(edgeOffset(1, 0, 0.25f) + 0.25f) > 1e-6f || std::fabs(edgeOffset(0, 1, 0.9f) - 0.4f) > 1e-6f || edgeOffset(0.6f, 0.8f, NAN) != 0) return false;
    // bevel_distances_equal_the_plain_ones_without_anti_aliasing: hard edges and soft ramps keep the plain fields
    for (int kind = 0; kind < 4; ++kind) {
        const int w = 96, h = 80;
        Map m(w, h, 0.0f);
        uint32_t seed = 12345u;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float dx = x - 48.0f, dy = y - 40.0f;
                float v;
                if (kind == 0) { const float t = x * 0.6f + y; v = t >= 50 && t < 90 ? 1.0f : 0.0f; }
                else if (kind == 1) v = dx * dx + dy * dy < 900 ? 1.0f : 0.0f;
                else if (kind == 2) { seed = seed * 1664525u + 1013904223u; v = (seed >> 28) < 5 && x > 10 && x < 80 ? 1.0f : 0.0f; }
                else v = std::clamp((20 - std::sqrt(dx * dx + dy * dy)) / 8, 0.0f, 1.0f);
                m.v[(size_t)y * w + x] = v;
            }
        const SharpEdges sharp = sharpEdges(m);
        if (!sharp.empty() || bevelDistInside(m, sharp, 1e9f) != distInside(m) || bevelDistOutside(m, sharp, 1e9f) != distOutside(m)) return false;
    }
    // chisel_distance_has_no_ripple_along_oblique_edges
    for (float deg : {0.0f, 30.0f, 45.0f, 60.0f, 75.0f, 120.0f, 150.0f}) {
        const Map bar = aaBar(160, 160, deg, 120, 40);
        const SharpEdges sharp = sharpEdges(bar);
        float r, b;
        barRipple(bevelDistInside(bar, sharp, 40), 160, 160, deg, 40, true, r, b);
        if (!(r < 0.008f && b < 0.01f)) return false;
        barRipple(bevelDistOutside(bar, sharp, 40), 160, 160, deg, 40, false, r, b);
        if (!(r < 0.008f && b < 0.01f)) return false;
    }
    {
        float r, b;
        barRipple(distInside(aaBar(160, 160, 60, 120, 40)), 160, 160, 60, 40, true, r, b);
        if (!(r > 0.1f)) return false;   // the plain field still ripples, so the check above means something
    }
    // chisel_distance_is_close_on_round_shapes
    auto worst = [](const std::vector<float>& f, int w, int h, const std::function<float(float, float)>& sdf, bool inside) {
        float mx = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float t = sdf(x + 0.5f, y + 0.5f), truth = inside ? -t : t;
                if (truth >= 0.6f && truth < 8.0f) mx = std::max(mx, std::fabs(f[(size_t)y * w + x] - truth));
            }
        return mx;
    };
    for (float r : {20.0f, 40.0f, 70.0f}) {
        const Map m = supersampled(200, 200, [&](float px, float py) { px -= 100; py -= 100; return px * px + py * py <= r * r; });
        const SharpEdges sharp = sharpEdges(m);
        const auto sdf = [&](float x, float y) { return std::hypot(x - 100, y - 100) - r; };
        if (!(worst(bevelDistInside(m, sharp, 12), 200, 200, sdf, true) < 0.05f && worst(bevelDistOutside(m, sharp, 12), 200, 200, sdf, false) < 0.07f)) return false;
    }
    for (float rad : {6.0f, 12.0f, 24.0f}) {
        const auto sdf = [&](float x, float y) {
            const float qx = std::fabs(x - 100) - (80 - rad), qy = std::fabs(y - 80) - (60 - rad);
            return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - rad;
        };
        const Map m = supersampled(200, 160, [&](float px, float py) { return sdf(px, py) <= 0; });
        const SharpEdges sharp = sharpEdges(m);
        if (!(worst(bevelDistInside(m, sharp, 12), 200, 160, sdf, true) < 0.08f && worst(bevelDistOutside(m, sharp, 12), 200, 160, sdf, false) < 0.2f)) return false;
    }
    // chisel_facets_are_flat_along_oblique_edges (issue #1926: striped facets at 30, 60, 120, 150 degrees)
    for (float deg : {0.0f, 30.0f, 45.0f, 60.0f, 75.0f, 120.0f, 150.0f}) {
        const int w = 220, h = 220;
        const Map bar = aaBar(w, h, deg, 150, 16);
        const float sn = std::sin(deg * PI_F / 180), cs = std::cos(deg * PI_F / 180);
        for (float light : {-90.0f, 0.0f, 45.0f, 120.0f}) {
            LayerEffect b = bevelOf(BEVEL_INNER, BEVEL_CHISEL_HARD);
            b.size = 8; b.depth = 2.2f; b.angle = light; b.altitude = 32;
            BevelPaint p;
            const std::vector<Map> m = bevel(bar, b, p);
            for (float o : {-6.0f, -5.0f, -4.0f, -3.0f, -2.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f}) {
                std::vector<float> line;
                for (int k = -60; k <= 60; ++k) {
                    const float t = k * 0.5f, x = w / 2.0f + t * cs - o * sn, y = h / 2.0f + t * sn + o * cs;
                    const size_t i = (size_t)std::floor(y) * w + (size_t)std::floor(x);
                    line.push_back(m[0].v[i] - m[1].v[i]);
                }
                float mean = 0; for (float v : line) mean += v; mean /= line.size();
                float var = 0; for (float v : line) var += (v - mean) * (v - mean);
                if (!(std::sqrt(var / line.size()) < 0.03f)) return false;
            }
        }
    }
    // bevel_distances_survive_degenerate_maps
    const int cases[7][2] = {{0, 0}, {1, 1}, {1, 1}, {2, 2}, {3, 1}, {5, 5}, {4, 4}};
    const float vals[7] = {0, 0.5f, 1, 0.5f, 0.3f, NAN, 1};
    for (int c = 0; c < 7; ++c) {
        const Map m(cases[c][0], cases[c][1], vals[c]);
        const SharpEdges sharp = sharpEdges(m);
        for (float reach : {0.0f, 8.0f, NAN, INFINITY, -3.0f})
            if (bevelDistInside(m, sharp, reach).size() != m.v.size() || bevelDistOutside(m, sharp, reach).size() != m.v.size()) return false;
    }
    Map one(5, 5, 0.0f); one.v[12] = 0.4f;
    (void)bevelDistInside(one, sharpEdges(one), 4); (void)bevelDistOutside(one, sharpEdges(one), 4);
    Map border(8, 8, 0.0f);
    for (int y = 0; y < 8; ++y) { border.v[(size_t)y * 8 + 7] = 1; border.v[(size_t)y * 8 + 6] = 0.5f; }
    (void)bevelDistInside(border, sharpEdges(border), 4); (void)bevelDistOutside(border, sharpEdges(border), 4);
    return true;
}
}  // namespace LayerFxTests

// for the Contour Editor: the curve table and its lookup, outside the renderer
std::vector<float> fxContourTable(const FxContour& c) { return contourLut(c); }
float fxTableAt(const std::vector<float>& l, float v) { return lutAt(l, v); }

// ---- the gradient editor's stops
std::array<float, 4> fxGradientSample(const FxGradient& g, float t) { return PreparedGradient(g).sample(std::clamp(t, 0.0f, 1.0f)); }
int fxGradientAddColourStop(FxGradient& g, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const std::array<float, 4> c = fxGradientSample(g, t);
    g.stops.insert(g.stops.end(), {t, c[0], c[1], c[2]});
    return (int)g.stops.size() / 4 - 1;
}
int fxGradientAddOpacityStop(FxGradient& g, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float a = fxGradientSample(g, t)[3];
    if (g.opacity.size() < 2) g.opacity = {0, 1, 1, 1};
    g.opacity.insert(g.opacity.end(), {t, a});
    return (int)g.opacity.size() / 2 - 1;
}
bool fxGradientRemoveStop(FxGradient& g, bool opacity, int i) {
    std::vector<float>& v = opacity ? g.opacity : g.stops;
    const int n = opacity ? 2 : 4;
    if (i < 0 || (size_t)(i + 1) * n > v.size() || v.size() / n <= 2) return false;
    v.erase(v.begin() + (size_t)i * n, v.begin() + (size_t)(i + 1) * n);
    return true;
}
// Expose registered pattern lookup for Pattern Fill layers (doc.cpp renderFill).
const Image* findFxPattern(const std::string& name) { return findPattern(name); }
