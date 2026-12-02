// Chimera - layer style presets, after PhotoCraft (crates/engine/src/presets/styles.rs, presets.rs edit_groups and
// layer_style.rs fresh_effect / overlay_effect). See stylepresets.h.
#include "stylepresets.h"
#include "blend.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace Styles {

// ---------- the built-in groups, in PhotoCraft's `layer.layerStyle.<kind>` units (opacity %, depth %, sizes px)
static void hex(const char* h, float c[3]) {
    const unsigned v = (unsigned)strtoul(h + 1, nullptr, 16);
    c[0] = ((v >> 16) & 255) / 255.0f; c[1] = ((v >> 8) & 255) / 255.0f; c[2] = (v & 255) / 255.0f;
}
static LayerEffect dropShadow(float distance, float size, float opacity, const char* color = nullptr, int blend = -1, float angle = -1) {
    LayerEffect e = defaultEffect(FX_DROP_SHADOW);
    e.distance = distance; e.size = size; e.opacity = opacity / 100;
    if (color) hex(color, e.color);
    if (blend >= 0) e.blend = blend;
    if (angle >= 0) e.angle = angle;
    return e;
}
static LayerEffect innerShadow(float distance, float size, float opacity) {
    LayerEffect e = defaultEffect(FX_INNER_SHADOW);
    e.distance = distance; e.size = size; e.opacity = opacity / 100;
    return e;
}
static LayerEffect stroke(float size, const char* color, int position) {
    LayerEffect e = defaultEffect(FX_STROKE);
    e.size = size; hex(color, e.color); e.position = position;
    return e;
}
static LayerEffect glow(int kind, float size, const char* color, float opacity, int blend = -1) {
    LayerEffect e = defaultEffect(kind);
    e.size = size; hex(color, e.color); e.opacity = opacity / 100;
    if (blend >= 0) e.blend = blend;
    return e;
}
static LayerEffect bevel(int style, float size, float depth, float soften = 0) {
    LayerEffect e = defaultEffect(FX_BEVEL);
    e.bevelStyle = style; e.size = size; e.depth = depth / 100; e.soften = soften;
    return e;
}
static LayerEffect colorOverlay(const char* color) {
    LayerEffect e = defaultEffect(FX_COLOR_OVERLAY);
    hex(color, e.color);
    return e;
}
static LayerEffect gradientOverlay(const char* from, const char* to, float angle) {
    LayerEffect e = defaultEffect(FX_GRADIENT_OVERLAY);
    float a[3], b[3]; hex(from, a); hex(to, b);
    e.gradient.stops = {0, a[0], a[1], a[2], 1, b[0], b[1], b[2]};
    e.gradient.angle = angle;
    return e;
}
static LayerEffect satin(const char* color, float opacity, float size, float distance) {
    LayerEffect e = defaultEffect(FX_SATIN);
    hex(color, e.color); e.opacity = opacity / 100; e.size = size; e.distance = distance;
    return e;
}
static StylePreset S(const char* name, std::vector<LayerEffect> fx, float fill = -1) {
    StylePreset s; s.name = name; s.effects = std::move(fx);
    if (fill >= 0) { s.hasFill = true; s.fillOpacity = fill; }
    return s;
}

std::vector<StyleGroup> builtin() {
    std::vector<StyleGroup> g;
    g.push_back({"Basics", {
        S("Default Style (None)", {}),
        S("Drop Shadow", {dropShadow(6, 8, 60)}),
        S("Soft Shadow", {dropShadow(2, 16, 45)}),
        S("Black Stroke", {stroke(3, "#000000", STROKE_OUTSIDE)}),
        S("White Stroke", {stroke(3, "#ffffff", STROKE_OUTSIDE)}),
        S("Inner Shadow", {innerShadow(4, 6, 55)}),
        S("Outer Glow", {glow(FX_OUTER_GLOW, 14, "#ffe9a8", 80)}),
        S("Emboss", {bevel(BEVEL_EMBOSS, 4, 120)}),
    }});
    g.push_back({"Text Effects", {
        S("Neon Blue", {colorOverlay("#d8f4ff"), glow(FX_INNER_GLOW, 6, "#3fb6ff", 90, BM_Normal), glow(FX_OUTER_GLOW, 22, "#1e90ff", 90)}),
        S("Neon Pink", {colorOverlay("#ffe1f3"), glow(FX_INNER_GLOW, 6, "#ff4fb4", 90, BM_Normal), glow(FX_OUTER_GLOW, 22, "#ff2d95", 90)}),
        S("Chrome", {gradientOverlay("#3a3f47", "#f4f6f8", 90), bevel(BEVEL_INNER, 6, 250, 1), stroke(1, "#2a2d33", STROKE_OUTSIDE)}),
        S("Gold", {gradientOverlay("#8a5a12", "#ffe08a", 90), bevel(BEVEL_INNER, 5, 180), dropShadow(3, 5, 50)}),
        S("Comic Outline", {colorOverlay("#ffd23f"), stroke(4, "#111111", STROKE_OUTSIDE), dropShadow(6, 0, 100, nullptr, -1, 135)}),
        S("Letterpress", {colorOverlay("#5b6168"), innerShadow(2, 2, 70), dropShadow(1, 0, 60, "#ffffff", BM_Screen, 90)}),
        S("Hollow", {stroke(2, "#222222", STROKE_INSIDE)}, 0),
    }});
    g.push_back({"Buttons", {
        S("Glass", {gradientOverlay("#2b6cb0", "#90cdf4", 90), glow(FX_INNER_GLOW, 6, "#ffffff", 45, BM_Screen), bevel(BEVEL_INNER, 8, 100, 4), dropShadow(3, 8, 40)}),
        S("Gel Green", {gradientOverlay("#1f7a3a", "#7be495", 90), innerShadow(2, 5, 35), bevel(BEVEL_INNER, 10, 150, 6)}),
        S("Pressed", {colorOverlay("#d7dbe0"), innerShadow(3, 6, 60), stroke(1, "#9aa1a9", STROKE_INSIDE)}),
        S("Pill Red", {gradientOverlay("#9b1c1c", "#f87171", 90), bevel(BEVEL_PILLOW, 6, 120), dropShadow(2, 4, 45)}),
        S("Flat Shadow", {colorOverlay("#3b82f6"), dropShadow(5, 0, 35, nullptr, -1, 90)}),
        S("Satin Plum", {colorOverlay("#7e3a8c"), satin("#1b0420", 55, 18, 14), bevel(BEVEL_INNER, 4, 80)}),
    }});
    return g;
}

// ---------- lookups and group edits (presets.rs)
bool find(const std::vector<StyleGroup>& g, const std::string& name, int& gi, int& ii, const std::string& group) {
    for (int a = 0; a < (int)g.size(); ++a) {
        if (!group.empty() && g[a].name != group) continue;
        for (int b = 0; b < (int)g[a].items.size(); ++b)
            if (g[a].items[b].name == name) { gi = a; ii = b; return true; }
    }
    return false;
}
std::string uniqueName(const std::vector<StyleGroup>& g, const std::string& base) {
    int gi, ii;
    if (!find(g, base, gi, ii)) return base;
    for (int i = 2;; ++i) {
        const std::string n = base + " " + std::to_string(i);
        if (!find(g, n, gi, ii)) return n;
    }
}
std::string uniqueGroupName(const std::vector<StyleGroup>& g, const std::string& base) {
    auto taken = [&](const std::string& n) { return std::any_of(g.begin(), g.end(), [&](const StyleGroup& x) { return x.name == n; }); };
    if (!taken(base)) return base;
    for (int i = 1;; ++i) {
        const std::string n = base + " " + std::to_string(i);
        if (!taken(n)) return n;
    }
}
int groupIndex(std::vector<StyleGroup>& g, const std::string& group) {
    if (group.empty()) {
        if (g.empty()) g.push_back({"Presets", {}});
        return 0;
    }
    for (int i = 0; i < (int)g.size(); ++i) if (g[i].name == group) return i;
    g.push_back({group, {}});
    return (int)g.size() - 1;
}
bool rename(std::vector<StyleGroup>& g, int gi, int ii, const std::string& to) {
    if (gi < 0 || gi >= (int)g.size() || ii < 0 || ii >= (int)g[gi].items.size() || to.empty()) return false;
    int a, b;
    if (g[gi].items[ii].name != to && find(g, to, a, b)) return false;
    g[gi].items[ii].name = to;
    return true;
}
bool move(std::vector<StyleGroup>& g, int gi, int ii, const std::string& toGroup, int index) {
    if (gi < 0 || gi >= (int)g.size() || ii < 0 || ii >= (int)g[gi].items.size() || toGroup.empty()) return false;
    StylePreset item = std::move(g[gi].items[ii]);
    g[gi].items.erase(g[gi].items.begin() + ii);
    const int ti = groupIndex(g, toGroup);
    const int n = (int)g[ti].items.size();
    const int at = index < 0 ? n : std::min(index, n);
    g[ti].items.insert(g[ti].items.begin() + at, std::move(item));
    return true;
}
bool renameGroup(std::vector<StyleGroup>& g, int gi, const std::string& to) {
    if (gi < 0 || gi >= (int)g.size() || to.empty()) return false;
    for (int i = 0; i < (int)g.size(); ++i) if (i != gi && g[i].name == to) return false;
    g[gi].name = to;
    return true;
}

// ---------- applying and saving a style (styles.rs apply_to_layer, new_preset)
void applyToLayer(Layer& l, const StylePreset& s, bool add) {
    if (add) l.effects.insert(l.effects.end(), s.effects.begin(), s.effects.end());
    else l.effects = s.effects;
    l.effectsOn = true;
    // Adding keeps the layer's blending unless the preset carries some: a blend mode, or an Opacity saved on its own
    if (!add || s.hasBlend || s.hasOpacity) {
        if (s.hasBlend) l.blend = s.blend;
        if (s.hasFill) l.fillOpacity = s.fillOpacity;
        else if (!add) l.fillOpacity = 1;
        if (s.hasOpacity) l.opacity = s.opacity;
    }
}
StylePreset fromLayer(const Layer& l, const std::string& name, bool includeEffects, bool includeBlending) {
    StylePreset s;
    s.name = name;
    if (includeEffects) s.effects = l.effects;
    if (includeBlending) {
        s.hasBlend = s.hasFill = s.hasOpacity = true;
        s.blend = l.blend; s.fillOpacity = l.fillOpacity; s.opacity = l.opacity;
    }
    return s;
}

// ---------- the presets file
static std::string enc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c <= ' ' || c == '%' || c == '=') { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
        else o += (char)c;
    }
    return o;
}
static std::string dec(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += s[i];
    }
    return o;
}
std::string save(const std::vector<StyleGroup>& g) {
    std::string o = "chimera-styles 1\n";
    char b[64];
    for (const StyleGroup& gr : g) {
        o += "group " + enc(gr.name) + "\n";
        for (const StylePreset& s : gr.items) {
            o += "style " + enc(s.name);
            if (s.hasBlend) { snprintf(b, sizeof b, " blend=%d", s.blend); o += b; }
            if (s.hasFill) { snprintf(b, sizeof b, " fill=%g", s.fillOpacity); o += b; }
            if (s.hasOpacity) { snprintf(b, sizeof b, " opacity=%g", s.opacity); o += b; }
            o += "\n";
            for (const LayerEffect& e : s.effects) o += e.save() + "\n";
        }
    }
    return o;
}
bool load(const std::string& text, std::vector<StyleGroup>& out) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind("chimera-styles ", 0) != 0) return false;
    std::vector<StyleGroup> g;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::istringstream ls(line);
        std::string tag; ls >> tag;
        if (tag == "group") {
            std::string n; ls >> n;
            g.push_back({dec(n), {}});
        } else if (tag == "style") {
            if (g.empty()) return false;
            StylePreset s;
            std::string n; ls >> n; s.name = dec(n);
            std::string kv;
            while (ls >> kv) {
                const size_t eq = kv.find('=');
                if (eq == std::string::npos) continue;
                const std::string k = kv.substr(0, eq); const double v = atof(kv.c_str() + eq + 1);
                if (k == "blend") { s.hasBlend = true; s.blend = (int)v; }
                else if (k == "fill") { s.hasFill = true; s.fillOpacity = (float)std::clamp(v, 0.0, 1.0); }
                else if (k == "opacity") { s.hasOpacity = true; s.opacity = (float)std::clamp(v, 0.0, 1.0); }
            }
            g.back().items.push_back(std::move(s));
        } else if (tag == "fx1") {
            if (g.empty() || g.back().items.empty()) return false;
            LayerEffect e;
            if (!e.load(line)) return false;
            g.back().items.back().effects.push_back(e);
        } else return false;
    }
    out = std::move(g);
    return true;
}

// ---------- the swatch (styles.rs thumbnail)
std::vector<uint8_t> thumbnail(const StylePreset& s, int size, const GlobalLight& light) {
    size = std::clamp(size, 8, 256);
    Doc d = newDoc(size, size, false);
    d.light = light;
    Layer& l = d.layers[0];
    const float m = std::round(size * 0.2f), x0 = m, x1 = size - m, r = size * 0.12f;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            // coverage of a rounded square (1 px anti-aliasing)
            const float cx = x + 0.5f, cy = y + 0.5f;
            const float qx = std::fabs(cx - (x0 + x1) / 2) - ((x1 - x0) / 2 - r);
            const float qy = std::fabs(cy - (x0 + x1) / 2) - ((x1 - x0) / 2 - r);
            const float dist = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
            const float a = std::clamp(0.5f - dist, 0.0f, 1.0f);
            uint8_t* p = l.img.at(x, y);
            p[0] = p[1] = p[2] = (uint8_t)std::lround(0.86f * 255); p[3] = (uint8_t)std::lround(a * 255);
        }
    l.effects = s.effects;
    l.effectsOn = true;
    if (s.hasBlend) l.blend = s.blend;
    if (s.hasFill) l.fillOpacity = s.fillOpacity;
    Image out(size, size);
    composite(d, out, {0, 0, size, size}, false);
    return out.px;
}

}  // namespace Styles
