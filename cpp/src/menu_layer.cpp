// Chimera - Layer menu algorithms and helpers, after PhotoCraft
// (crates/engine/src/cmd/layer_css_cmds.rs, layer_menu_cmds.rs, layer_multi_cmds/align.rs,
// vector_cmds.rs, crates/algo/src/matting.rs).
#include "menu_layer.h"
#include "blend.h"
#include "filters.h"
#include "vector_trace.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <sstream>

namespace MenuLayer {

// ---------- helpers ----------

static std::string trimDecimals(double v) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.3f", v);
    std::string s(buf);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0" || s.empty()) return "0";
    return s;
}

// after PhotoCraft (crates/engine/src/cmd/layer_css_cmds.rs number)
std::string cssNumber(double v) {
    if (!std::isfinite(v)) v = 0.0;
    v = std::round(v * 1000.0) / 1000.0;
    return trimDecimals(v);
}

// after PhotoCraft (crates/engine/src/cmd/layer_css_cmds.rs position)
std::string cssPosition(double v) {
    if (!std::isfinite(v)) v = 0.0;
    v = std::floor(v * 1000.0 + 1e-6) / 1000.0;
    return trimDecimals(v);
}

// after PhotoCraft (crates/engine/src/cmd/layer_css_cmds.rs class_name)
std::string cssClassName(const std::string& name) {
    std::string s;
    s.reserve(name.size());
    for (unsigned char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
            s.push_back((char)c);
        else
            s.push_back('_');
    }
    if (s.empty()) return "layer";
    if (s[0] >= '0' && s[0] <= '9') return "_" + s;
    return s;
}

// after PhotoCraft (crates/engine/src/cmd/layer_css_cmds.rs quoted)
std::string cssQuoted(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        if (c == 0) {
            out += "\xEF\xBF\xBD";
        } else if (c <= 0x1F || c == 0x7F) {
            char hex[16];
            std::snprintf(hex, sizeof hex, "\\%x ", (unsigned)c);
            out += hex;
        } else if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back((char)c);
        } else {
            out.push_back((char)c);
        }
    }
    out.push_back('"');
    return out;
}

static std::string cssRgb(const float c[3]) {
    int r = std::clamp((int)std::lround(c[0] * 255.0f), 0, 255);
    int g = std::clamp((int)std::lround(c[1] * 255.0f), 0, 255);
    int b = std::clamp((int)std::lround(c[2] * 255.0f), 0, 255);
    char buf[48];
    std::snprintf(buf, sizeof buf, "rgb(%d, %d, %d)", r, g, b);
    return buf;
}

Rect layerContentBounds(const Doc& d, const Layer& l) {
    if (l.isShape() && l.shape.kind != SHAPE_PATH) {
        int x0 = (int)std::floor(std::min(l.shape.x0, l.shape.x1));
        int y0 = (int)std::floor(std::min(l.shape.y0, l.shape.y1));
        int x1 = (int)std::ceil(std::max(l.shape.x0, l.shape.x1));
        int y1 = (int)std::ceil(std::max(l.shape.y0, l.shape.y1));
        if (x1 > x0 && y1 > y0) return Rect{x0, y0, x1, y1};
    }
    int x0 = l.img.w, y0 = l.img.h, x1 = -1, y1 = -1;
    for (int y = 0; y < l.img.h; ++y) {
        for (int x = 0; x < l.img.w; ++x) {
            uint8_t a = l.img.at(x, y)[3];
            if (l.hasMask && l.maskOn && l.mask.size() == (size_t)l.img.w * l.img.h)
                a = (uint8_t)((a * l.mask[(size_t)y * l.img.w + x] + 127) / 255);
            if (a > 0) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
        }
    }
    if (x1 < x0 || y1 < y0) {
        if (l.isFill() && l.hasVectorMask) return Rect{0, 0, d.w, d.h};
        return Rect{0, 0, 0, 0};
    }
    return Rect{l.x + x0, l.y + y0, l.x + x1 + 1, l.y + y1 + 1};
}

// after PhotoCraft (crates/engine/src/cmd/layer_css_cmds.rs rule)
std::string layerCssRule(const Doc& d, int zIndex, const Layer& l) {
    if (l.isAdjust()) return {};
    if (l.isFill() && !l.isShape() && !l.isText() && !l.hasVectorMask) return {};

    Rect bounds = layerContentBounds(d, l);
    if (bounds.empty()) return {};

    std::vector<std::pair<std::string, std::string>> props;
    bool sized = true;
    double left = bounds.x0;
    double top = bounds.y0;

    if (l.isText()) {
        double sizePx = std::max(1.0, (double)l.text.size);
        std::string family = l.text.font.empty() ? "sans-serif" : l.text.font;
        double lh = l.text.leading > 0.0f ? (double)l.text.leading : 1.2;
        const char* align = "left";
        if (l.text.align == 1) align = "center";
        else if (l.text.align == 2) align = "right";
        else if (l.text.align >= 3) align = "justify";
        props.push_back({"font-size", cssNumber(sizePx) + "px"});
        props.push_back({"font-family", cssQuoted(family)});
        props.push_back({"color", cssRgb(l.fill.colour)});
        props.push_back({"line-height", cssNumber(lh)});
        props.push_back({"text-align", align});
        left = l.text.x;
        top = l.text.y;
        sized = (l.text.areaText || l.text.boxWidth > 0.0f);
    } else if (l.isShape()) {
        if (l.shape.kind == SHAPE_RECT && l.shape.radius > 0.0f) {
            props.push_back({"border-radius", cssNumber(l.shape.radius) + "px"});
        } else if (l.shape.kind == SHAPE_ELLIPSE) {
            props.push_back({"border-radius", "50%"});
        }
        if (l.shape.fillOn && l.fill.kind == FILL_SOLID)
            props.push_back({"background-color", cssRgb(l.fill.colour)});
        else
            props.push_back({"background-image", "url(" + cssQuoted(l.name + ".png") + ")"});
    } else if (l.isFill()) {
        if (l.fill.kind == FILL_SOLID)
            props.push_back({"background-color", cssRgb(l.fill.colour)});
        else
            props.push_back({"background-image", "url(" + cssQuoted(l.name + ".png") + ")"});
    } else {
        props.push_back({"background-image", "url(" + cssQuoted(l.name + ".png") + ")"});
    }

    if (l.opacity < 0.9999f) {
        props.push_back({"opacity", cssNumber(std::max(0.0f, l.opacity))});
    }
    props.push_back({"position", "absolute"});
    props.push_back({"left", cssPosition(left) + "px"});
    props.push_back({"top", cssPosition(top) + "px"});
    if (sized) {
        props.push_back({"width", cssNumber(bounds.x1 - bounds.x0) + "px"});
        props.push_back({"height", cssNumber(bounds.y1 - bounds.y0) + "px"});
    }
    props.push_back({"z-index", std::to_string(zIndex)});

    std::string out = "." + cssClassName(l.name) + " {\n";
    for (const auto& kv : props) {
        out += "  " + kv.first + ": " + kv.second + ";\n";
    }
    out += "}\n";
    return out;
}

std::string copyCssForLayers(const Doc& d, const std::vector<int>& layerIndices) {
    std::vector<int> idx = layerIndices;
    if (idx.empty() && d.active >= 0 && d.active < (int)d.layers.size()) idx.push_back(d.active);
    std::sort(idx.begin(), idx.end(), std::greater<int>());
    idx.erase(std::unique(idx.begin(), idx.end()), idx.end());

    std::string all;
    for (int i : idx) {
        if (i < 0 || i >= (int)d.layers.size()) continue;
        std::string r = layerCssRule(d, i + 1, d.layers[i]);
        if (!r.empty()) {
            if (!all.empty()) all += "\n";
            all += r;
        }
    }
    return all;
}

// ---------- Layer > New / Delete / Slice / Rasterize ----------

bool layerViaCopyOrCut(Doc& d, bool cut) {
    if (d.active < 0 || d.active >= (int)d.layers.size()) return false;
    if (!d.hasSel()) {
        if (cut) return false;
        duplicateLayer(d);
        return true;
    }
    Layer& src = d.layers[d.active];
    if (src.isAdjust()) return false;

    Rect sb = d.selBounds();
    if (sb.empty()) return false;

    Layer copy = emptyLayer(d, src.name + (cut ? " (Cut)" : " (Copy)"));
    copy.img = Image(sb.x1 - sb.x0, sb.y1 - sb.y0);
    copy.x = sb.x0;
    copy.y = sb.y0;
    copy.groupId = src.groupId;

    bool anyCopied = false;
    for (int y = sb.y0; y < sb.y1; ++y) {
        for (int x = sb.x0; x < sb.x1; ++x) {
            uint8_t s = d.selAt(x, y);
            if (!s) continue;
            int lx = x - src.x, ly = y - src.y;
            if (lx < 0 || ly < 0 || lx >= src.img.w || ly >= src.img.h) continue;
            uint8_t* sp = src.img.at(lx, ly);
            uint8_t* dp = copy.img.at(x - sb.x0, y - sb.y0);
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
            dp[3] = (uint8_t)((sp[3] * s + 127) / 255);
            if (dp[3] > 0) anyCopied = true;
            if (cut && !src.isFill() && !src.isShape() && !src.isText() && !src.isSmart && !src.locked) {
                sp[3] = (uint8_t)((sp[3] * (255 - s) + 127) / 255);
            }
        }
    }
    if (!anyCopied) return false;
    addLayer(d, std::move(copy));
    return true;
}

bool layerFromBackground(Doc& d, const std::string& newName) {
    if (d.layers.empty()) return false;
    Layer& bg = d.layers[0];
    bg.name = newName.empty() ? "Layer 0" : newName;
    bg.locked = false;
    return true;
}

bool backgroundFromLayer(Doc& d) {
    if (d.layers.empty()) return false;
    Layer& l = d.layers[0];
    expandToCanvas(d, l);
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            uint8_t* p = l.img.at(x, y);
            float a = p[3] / 255.0f;
            p[0] = to8((p[0] / 255.0f) * a + (1.0f - a));
            p[1] = to8((p[1] / 255.0f) * a + (1.0f - a));
            p[2] = to8((p[2] / 255.0f) * a + (1.0f - a));
            p[3] = 255;
        }
    }
    l.name = "Background";
    l.opacity = 1.0f;
    l.blend = 0;
    l.hasMask = false;
    l.mask.clear();
    l.hasVectorMask = false;
    l.vectorMaskRaster.clear();
    l.clip = false;
    l.groupId = 0;
    l.locked = true;
    return true;
}

int deleteHiddenLayers(Doc& d) {
    int removed = 0;
    for (int i = (int)d.layers.size() - 1; i >= 0; --i) {
        if ((int)d.layers.size() <= 1) break;
        if (!d.layers[i].visible) {
            d.layers.erase(d.layers.begin() + i);
            ++removed;
        }
    }
    if (d.active >= (int)d.layers.size()) d.active = std::max(0, (int)d.layers.size() - 1);
    return removed;
}

bool frameFromLayer(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Rect b = layerContentBounds(d, d.layers[layerIdx]);
    if (b.empty()) b = Rect{0, 0, d.w, d.h};
    Shape sh;
    sh.kind = SHAPE_RECT;
    sh.x0 = (float)b.x0; sh.y0 = (float)b.y0;
    sh.x1 = (float)b.x1; sh.y1 = (float)b.y1;
    sh.fillOn = true;
    Fill fl;
    fl.kind = FILL_SOLID;
    fl.colour[0] = fl.colour[1] = fl.colour[2] = 0.8f;

    Layer frame = emptyLayer(d, d.layers[layerIdx].name + " Frame");
    frame.shape = sh;
    frame.fill = fl;
    frame.frame = true;
    frame.groupId = d.layers[layerIdx].groupId;
    renderFill(d, frame);

    d.layers.insert(d.layers.begin() + layerIdx, std::move(frame));
    d.layers[layerIdx + 1].clip = true;
    d.active = layerIdx;
    ensureLayerUids(d);
    return true;
}

bool newLayerBasedSlice(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Rect b = layerContentBounds(d, d.layers[layerIdx]).clip(d.w, d.h);
    if (b.empty()) return false;
    int maxId = 0;
    for (const auto& s : d.slices) maxId = std::max(maxId, s.id);
    Slice sl;
    sl.id = maxId + 1;
    sl.rect = b;
    sl.name = d.layers[layerIdx].name;
    d.slices.push_back(std::move(sl));
    return true;
}

bool exportSingleLayer(const Doc& d, int layerIdx, const std::string& path, std::string& err) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) { err = "Invalid layer"; return false; }
    Doc single = d;
    for (int i = 0; i < (int)single.layers.size(); ++i)
        single.layers[i].visible = (i == layerIdx);
    single.active = layerIdx;
    return saveImage(single, path, err);
}

static bool rasterizeOne(Doc& d, Layer& l, RasterizeTarget target) {
    switch (target) {
    case RAST_TYPE:
        if (!l.isText()) return false;
        renderFill(d, l);
        l.hasText = false;
        l.text = Text{};
        l.fill.kind = FILL_NONE;
        return true;
    case RAST_SHAPE:
        if (!l.isShape()) return false;
        renderFill(d, l);
        l.shape = Shape{};
        l.fill.kind = FILL_NONE;
        return true;
    case RAST_FILL:
        if (!l.isFill() || l.isShape() || l.isText()) return false;
        renderFill(d, l);
        l.fill.kind = FILL_NONE;
        return true;
    case RAST_VECTOR_MASK:
        if (!l.hasVectorMask) return false;
        return rasterizeVectorMask(l);
    case RAST_SMART_OBJECT:
        if (!l.isSmart) return false;
        l.isSmart = false;
        l.smartLinkedPath.clear();
        l.smartSrc = Image{};
        l.smartFilters.clear();
        l.hasFilterMask = false;
        l.filterMask.clear();
        return true;
    case RAST_LAYER_STYLE:
        if (!layerHasEffects(l)) return false;
        rasterizeLayerStyle(d, l);
        return true;
    case RAST_LAYER:
    case RAST_ALL_LAYERS: {
        bool did = false;
        if (l.isText()) { renderFill(d, l); l.hasText = false; l.text = Text{}; l.fill.kind = FILL_NONE; did = true; }
        else if (l.isShape()) { renderFill(d, l); l.shape = Shape{}; l.fill.kind = FILL_NONE; did = true; }
        else if (l.isFill()) { renderFill(d, l); l.fill.kind = FILL_NONE; did = true; }
        if (l.isSmart) {
            l.isSmart = false; l.smartLinkedPath.clear(); l.smartSrc = Image{};
            l.smartFilters.clear(); l.hasFilterMask = false; l.filterMask.clear();
            did = true;
        }
        if (l.hasVectorMask) { rasterizeVectorMask(l); did = true; }
        if (layerHasEffects(l)) { rasterizeLayerStyle(d, l); did = true; }
        return did;
    }
    }
    return false;
}

int rasterizeLayers(Doc& d, const std::vector<int>& indices, RasterizeTarget target) {
    int count = 0;
    if (target == RAST_ALL_LAYERS) {
        for (auto& l : d.layers) if (rasterizeOne(d, l, target)) ++count;
        return count;
    }
    std::vector<int> list = indices;
    if (list.empty() && d.active >= 0 && d.active < (int)d.layers.size()) list.push_back(d.active);
    for (int i : list) {
        if (i >= 0 && i < (int)d.layers.size()) {
            if (rasterizeOne(d, d.layers[i], target)) ++count;
        }
    }
    return count;
}

// ---------- Layer Style > Create Layer ----------

// after PhotoCraft (crates/engine/src/cmd/layer_menu_cmds.rs is_below)
static bool isEffectBelow(const LayerEffect& e) {
    if (e.kind == FX_DROP_SHADOW || e.kind == FX_OUTER_GLOW) return true;
    if (e.kind == FX_STROKE && e.position == STROKE_OUTSIDE) return true;
    if (e.kind == FX_BEVEL && (e.bevelStyle == BEVEL_OUTER || e.bevelStyle == BEVEL_EMBOSS || e.bevelStyle == BEVEL_PILLOW)) return true;
    return false;
}

// after PhotoCraft (crates/engine/src/cmd/layer_menu_cmds.rs create_layer)
int createLayersFromStyle(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return 0;
    Layer src = d.layers[layerIdx];
    if (!src.effectsOn || src.effects.empty()) return 0;

    std::vector<Layer> below, above;
    Rect canvas{0, 0, d.w, d.h};

    for (const auto& e : src.effects) {
        if (!e.enabled) continue;
        Layer alone = src;
        alone.visible = true;
        alone.opacity = 1.0f;
        alone.blend = 0;
        alone.clip = false;
        alone.hasMask = false;
        alone.fillOpacity = 0.0f; // hide source pixels, keep only effect

        LayerEffect e1 = e;
        int origBlend = e1.blend;
        float origOpacity = e1.opacity;
        if (e1.kind != FX_BEVEL) {
            e1.blend = 0;
            e1.opacity = 1.0f;
        } else {
            origBlend = 0;
            origOpacity = 1.0f;
        }
        alone.effects = {e1};
        alone.effectsOn = true;

        std::vector<float> buf((size_t)d.w * d.h * 4, 0.0f);
        drawLayerWithEffects(alone, buf, canvas, d.light, nullptr);

        Layer nl = emptyLayer(d, src.name + "'s " + effectName(e.kind));
        nl.img = Image(d.w, d.h);
        for (int i = 0; i < d.w * d.h * 4; ++i) nl.img.px[i] = to8(buf[i]);
        nl.blend = origBlend;
        nl.opacity = origOpacity;
        nl.groupId = src.groupId;

        if (isEffectBelow(e)) {
            below.push_back(std::move(nl));
        } else {
            nl.clip = true;
            above.push_back(std::move(nl));
        }
    }

    int made = (int)(below.size() + above.size());
    if (made == 0) return 0;

    d.layers[layerIdx].effects.clear();
    d.layers[layerIdx].effectsOn = true;

    // Insert above layers right above layerIdx
    d.layers.insert(d.layers.begin() + layerIdx + 1,
                    std::make_move_iterator(above.begin()), std::make_move_iterator(above.end()));
    // Insert below layers right below layerIdx
    d.layers.insert(d.layers.begin() + layerIdx,
                    std::make_move_iterator(below.begin()), std::make_move_iterator(below.end()));
    d.active = layerIdx + (int)below.size();
    ensureLayerUids(d);
    return made;
}

// ---------- Layer Mask / Vector Mask ----------

// after PhotoCraft (crates/engine/src/cmd/layer_menu_cmds.rs mask_from_transparency)
bool maskFromTransparency(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIdx];
    if (l.isAdjust()) return false;
    if (l.isFill() || l.isShape() || l.isText()) renderFill(d, l);
    size_t n = (size_t)l.img.w * l.img.h;
    l.mask.assign(n, 0);
    for (size_t i = 0; i < n; ++i) {
        l.mask[i] = l.img.px[i * 4 + 3];
        l.img.px[i * 4 + 3] = 255;
    }
    l.hasMask = true;
    l.maskOn = true;
    return true;
}

bool vectorMaskRevealAll(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Shape r;
    r.kind = SHAPE_RECT;
    r.x0 = 0; r.y0 = 0; r.x1 = (float)d.w; r.y1 = (float)d.h;
    Layer& l = d.layers[layerIdx];
    l.vectorMaskPath = shapeToBezierPath(r);
    l.hasVectorMask = true;
    l.vectorMaskOn = true;
    l.vectorMaskInverted = false;
    return rebuildVectorMask(l, d.w, d.h);
}

bool vectorMaskHideAll(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIdx];
    l.vectorMaskPath.clear();
    l.hasVectorMask = true;
    l.vectorMaskOn = true;
    l.vectorMaskInverted = false;
    l.vectorMaskWidth = d.w;
    l.vectorMaskHeight = d.h;
    l.vectorMaskRaster.assign((size_t)d.w * d.h, 0);
    return true;
}

bool deleteVectorMask(Layer& l) {
    if (!l.hasVectorMask) return false;
    l.hasVectorMask = false;
    l.vectorMaskPath.clear();
    l.vectorMaskRaster.clear();
    l.vectorMaskWidth = l.vectorMaskHeight = 0;
    return true;
}

// ---------- Smart Objects ----------

bool newSmartObjectViaCopy(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    if (!d.layers[layerIdx].isSmart) return false;
    Layer cp = d.layers[layerIdx];
    cp.name += " copy";
    cp.uid = 0;
    d.layers.insert(d.layers.begin() + layerIdx + 1, std::move(cp));
    d.active = layerIdx + 1;
    ensureLayerUids(d);
    return true;
}

bool resetSmartTransform(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIdx];
    if (!l.isSmart || l.smartSrc.w <= 0 || l.smartSrc.h <= 0) return false;
    l.img = l.smartSrc;
    l.x = (d.w - l.img.w) / 2;
    l.y = (d.h - l.img.h) / 2;
    return true;
}

bool replaceSmartContents(Doc& d, int layerIdx, const std::string& filePath, std::string& err) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) { err = "Invalid layer"; return false; }
    Layer& l = d.layers[layerIdx];
    if (!l.isSmart) { err = "Not a smart object"; return false; }
    Image loaded;
    if (!loadImage(filePath, loaded, err)) return false;
    l.smartSrc = loaded;
    l.img = loaded;
    if (!l.smartLinkedPath.empty()) l.smartLinkedPath = filePath;
    return true;
}

bool exportSmartContents(const Layer& l, const std::string& filePath, std::string& err) {
    if (!l.isSmart || l.smartSrc.w <= 0 || l.smartSrc.h <= 0) {
        err = "Active layer is not a smart object";
        return false;
    }
    Doc tmp = newDoc(l.smartSrc.w, l.smartSrc.h, false);
    tmp.layers[0].img = l.smartSrc;
    tmp.layers[0].name = l.name;
    return saveImage(tmp, filePath, err);
}

bool updateModifiedSmartContent(Doc& d, int layerIdx, std::string& err) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) { err = "Invalid layer"; return false; }
    Layer& l = d.layers[layerIdx];
    if (!l.isSmart || l.smartLinkedPath.empty()) { err = "Not a linked smart object"; return false; }
    return replaceSmartContents(d, layerIdx, l.smartLinkedPath, err);
}

bool embedLinkedSmartObject(Layer& l) {
    if (!l.isSmart || l.smartLinkedPath.empty()) return false;
    l.smartLinkedPath.clear();
    return true;
}

bool convertSmartToLinked(Layer& l, const std::string& filePath, std::string& err) {
    if (!exportSmartContents(l, filePath, err)) return false;
    l.smartLinkedPath = filePath;
    return true;
}

bool convertSmartToLayers(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIdx];
    if (!l.isSmart) return false;
    std::string nm = l.name;
    l.isSmart = false;
    l.smartLinkedPath.clear();
    l.smartSrc = Image{};
    l.smartFilters.clear();
    l.hasFilterMask = false;
    l.filterMask.clear();
    groupLayers(d, {layerIdx});
    if (d.layers[layerIdx].groupId != 0) {
        for (auto& g : d.groups) {
            if (g.id == d.layers[layerIdx].groupId) { g.name = nm; g.expanded = true; break; }
        }
    }
    return true;
}

// ---------- Arrange / Combine Shapes ----------

bool arrangeBringToFront(Doc& d, int idx) {
    if (idx < 0 || idx >= (int)d.layers.size() - 1) return false;
    Layer l = std::move(d.layers[idx]);
    d.layers.erase(d.layers.begin() + idx);
    d.layers.push_back(std::move(l));
    d.active = (int)d.layers.size() - 1;
    return true;
}

bool arrangeSendToBack(Doc& d, int idx) {
    if (idx <= 0 || idx >= (int)d.layers.size()) return false;
    Layer l = std::move(d.layers[idx]);
    d.layers.erase(d.layers.begin() + idx);
    d.layers.insert(d.layers.begin(), std::move(l));
    d.active = 0;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/layer_multi_cmds/structure.rs reverse)
bool arrangeReverse(Doc& d, const std::vector<int>& indices) {
    std::vector<int> idx;
    for (int i : indices) if (i >= 0 && i < (int)d.layers.size()) idx.push_back(i);
    std::sort(idx.begin(), idx.end());
    idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
    if (idx.size() < 2) return false;
    for (size_t a = 0, b = idx.size() - 1; a < b; ++a, --b) {
        std::swap(d.layers[idx[a]], d.layers[idx[b]]);
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds.rs combine_shapes)
bool combineShapeLayers(Doc& d, const std::vector<int>& indices, PathOp op) {
    std::vector<int> shapes;
    for (int i : indices) {
        if (i >= 0 && i < (int)d.layers.size() && d.layers[i].isShape()) shapes.push_back(i);
    }
    std::sort(shapes.begin(), shapes.end());
    shapes.erase(std::unique(shapes.begin(), shapes.end()), shapes.end());
    if (shapes.empty()) return false;

    if (shapes.size() == 1) {
        Layer& l = d.layers[shapes[0]];
        BezierPath bp = shapeToBezierPath(l.shape);
        if (bp.empty()) return false;
        for (size_t i = 0; i < bp.size(); ++i) bp[i].op = (i == 0 && op == PATH_SUBTRACT) ? PATH_COMBINE : (int)op;
        l.shape.kind = SHAPE_PATH;
        l.shape.path = std::move(bp);
        renderFill(d, l);
        return true;
    }

    int top = shapes.back();
    BezierPath merged;
    // Bottom-to-top: first shape establishes base, subsequent shapes apply `op`
    for (size_t si = 0; si < shapes.size(); ++si) {
        BezierPath bp = shapeToBezierPath(d.layers[shapes[si]].shape);
        for (auto& sp : bp) {
            sp.op = (si == 0) ? (int)PATH_COMBINE : (int)op;
            merged.push_back(std::move(sp));
        }
    }
    d.layers[top].shape.kind = SHAPE_PATH;
    d.layers[top].shape.path = std::move(merged);
    renderFill(d, d.layers[top]);

    // Erase lower merged shape layers
    for (int si = (int)shapes.size() - 2; si >= 0; --si) {
        d.layers.erase(d.layers.begin() + shapes[si]);
        if (top > shapes[si]) --top;
    }
    d.active = top;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds.rs merge_components)
bool mergeShapeComponents(Doc& d, const std::vector<int>& indices, double tolerance) {
    std::vector<int> shapes;
    for (int i : indices) {
        if (i >= 0 && i < (int)d.layers.size() && d.layers[i].isShape()) shapes.push_back(i);
    }
    std::sort(shapes.begin(), shapes.end());
    shapes.erase(std::unique(shapes.begin(), shapes.end()), shapes.end());
    if (shapes.empty()) return false;

    if (shapes.size() > 1) {
        combineShapeLayers(d, shapes, PATH_COMBINE);
        shapes = {d.active};
    }

    Layer& l = d.layers[shapes[0]];
    BezierPath bp = shapeToBezierPath(l.shape);
    if (bp.empty()) return false;
    std::vector<float> cov;
    pathCoverage(bp, d.w, d.h, cov);
    BezierPath traced = VectorTrace::traceMask(cov, d.w, d.h, 0.0f, std::clamp(tolerance, 0.1, 10.0));
    if (traced.empty()) return false;
    for (size_t i = 0; i < traced.size(); ++i) traced[i].op = (i == 0) ? PATH_COMBINE : PATH_JOIN;
    l.shape.kind = SHAPE_PATH;
    l.shape.path = std::move(traced);
    renderFill(d, l);
    return true;
}

// ---------- Align & Distribute (after PhotoCraft layer_multi_cmds/align.rs) ----------

static bool edgeVertical(AlignEdge e) {
    return e == ALIGN_TOP || e == ALIGN_VCENTER || e == ALIGN_BOTTOM;
}

static int64_t edgeValue2(AlignEdge e, const Rect& r) {
    int64_t a = edgeVertical(e) ? r.y0 : r.x0;
    int64_t b = edgeVertical(e) ? r.y1 : r.x1;
    switch (e) {
    case ALIGN_TOP: case ALIGN_LEFT: return 2 * a;
    case ALIGN_BOTTOM: case ALIGN_RIGHT: return 2 * b;
    case ALIGN_VCENTER: case ALIGN_HCENTER: return a + b;
    }
    return 0;
}

static int64_t floorDiv2(int64_t v) {
    return (v >= 0) ? (v / 2) : ((v - 1) / 2);
}

static void collectWithLinks(const Doc& d, int idx, std::vector<int>& out) {
    out.push_back(idx);
    int lg = d.layers[idx].linkGroup;
    if (lg != 0) {
        for (int i = 0; i < (int)d.layers.size(); ++i) {
            if (i != idx && d.layers[i].linkGroup == lg) out.push_back(i);
        }
    }
}

int alignLayers(Doc& d, const std::vector<int>& indices, AlignEdge edge, AlignTarget to) {
    std::vector<std::pair<int, Rect>> items;
    std::vector<int> sel = indices;
    if (sel.empty() && d.active >= 0 && d.active < (int)d.layers.size()) sel.push_back(d.active);
    std::sort(sel.begin(), sel.end());
    sel.erase(std::unique(sel.begin(), sel.end()), sel.end());

    for (int i : sel) {
        if (i < 0 || i >= (int)d.layers.size()) continue;
        Rect r = layerContentBounds(d, d.layers[i]);
        if (!r.empty()) items.push_back({i, r});
    }
    if (items.empty()) return 0;

    Rect target{0, 0, 0, 0};
    if (to == ALIGN_CANVAS) {
        target = Rect{0, 0, d.w, d.h};
    } else if (to == ALIGN_SELECTION) {
        target = d.selBounds();
    } else if (to == ALIGN_AUTO) {
        if (d.hasSel() && !d.selBounds().empty()) {
            target = d.selBounds();
        } else if (items.size() == 1) {
            int board = artboardOfLayer(d, items[0].first);
            target = (board >= 0 && board < (int)d.artboards.size()) ? d.artboards[board].rect : Rect{0, 0, d.w, d.h};
        } else {
            for (const auto& it : items) target = target.empty() ? it.second : target.unite(it.second);
        }
    } else {
        for (const auto& it : items) target = target.empty() ? it.second : target.unite(it.second);
    }
    if (target.empty()) return 0;

    int64_t t2 = edgeValue2(edge, target);
    std::set<int> movedSet;
    int movedCount = 0;
    for (const auto& it : items) {
        int delta = (int)floorDiv2(t2 - edgeValue2(edge, it.second));
        int dx = edgeVertical(edge) ? 0 : delta;
        int dy = edgeVertical(edge) ? delta : 0;
        std::vector<int> targets;
        collectWithLinks(d, it.first, targets);
        for (int li : targets) {
            if (!movedSet.insert(li).second) continue;
            if ((dx != 0 || dy != 0) && !d.layers[li].locked) {
                moveLayerContents(d, d.layers[li], dx, dy);
                if (d.layers[li].isShape() || d.layers[li].isText()) renderFill(d, d.layers[li]);
                ++movedCount;
            }
        }
    }
    return movedCount;
}

int distributeLayers(Doc& d, const std::vector<int>& indices, DistributeKind kind) {
    std::vector<std::pair<int, Rect>> items;
    std::vector<int> sel = indices;
    std::sort(sel.begin(), sel.end());
    sel.erase(std::unique(sel.begin(), sel.end()), sel.end());

    for (int i : sel) {
        if (i < 0 || i >= (int)d.layers.size()) continue;
        Rect r = layerContentBounds(d, d.layers[i]);
        if (!r.empty()) items.push_back({i, r});
    }
    if (items.size() < 3) return 0;

    struct Move { int idx; int dx; int dy; };
    std::vector<Move> moves;
    size_t n = items.size();

    if (kind == DIST_HORIZONTALLY || kind == DIST_VERTICALLY) {
        bool v = (kind == DIST_VERTICALLY);
        auto lo = [v](const Rect& r) -> int64_t { return v ? r.y0 : r.x0; };
        auto hi = [v](const Rect& r) -> int64_t { return v ? r.y1 : r.x1; };
        std::sort(items.begin(), items.end(), [&](const auto& a, const auto& b) {
            int64_t ca = lo(a.second) + hi(a.second), cb = lo(b.second) + hi(b.second);
            return ca != cb ? ca < cb : lo(a.second) < lo(b.second);
        });
        int64_t span = hi(items[n - 1].second) - lo(items[0].second);
        int64_t total = 0;
        for (const auto& it : items) total += hi(it.second) - lo(it.second);
        double gap = (double)(span - total) / (double)(n - 1);
        double cursor = (double)lo(items[0].second);
        for (const auto& it : items) {
            int64_t want = (int64_t)std::llround(cursor);
            int delta = (int)(want - lo(it.second));
            moves.push_back({it.first, v ? 0 : delta, v ? delta : 0});
            cursor += (double)(hi(it.second) - lo(it.second)) + gap;
        }
    } else {
        AlignEdge edge = (AlignEdge)kind;
        std::sort(items.begin(), items.end(), [&](const auto& a, const auto& b) {
            return edgeValue2(edge, a.second) < edgeValue2(edge, b.second);
        });
        double first = (double)edgeValue2(edge, items[0].second);
        double last = (double)edgeValue2(edge, items[n - 1].second);
        for (size_t i = 0; i < n; ++i) {
            double want2 = first + (last - first) * (double)i / (double)(n - 1);
            int delta = (int)std::llround((want2 - (double)edgeValue2(edge, items[i].second)) * 0.5);
            moves.push_back({items[i].first, edgeVertical(edge) ? 0 : delta, edgeVertical(edge) ? delta : 0});
        }
    }

    std::set<int> movedSet;
    int movedCount = 0;
    for (const auto& m : moves) {
        std::vector<int> targets;
        collectWithLinks(d, m.idx, targets);
        for (int li : targets) {
            if (!movedSet.insert(li).second) continue;
            if ((m.dx != 0 || m.dy != 0) && !d.layers[li].locked) {
                moveLayerContents(d, d.layers[li], m.dx, m.dy);
                if (d.layers[li].isShape() || d.layers[li].isText()) renderFill(d, d.layers[li]);
                ++movedCount;
            }
        }
    }
    return movedCount;
}

// ---------- Link Layers ----------

bool toggleLinkLayers(Doc& d, const std::vector<int>& indices) {
    std::vector<int> sel;
    for (int i : indices) if (i >= 0 && i < (int)d.layers.size()) sel.push_back(i);
    std::sort(sel.begin(), sel.end());
    sel.erase(std::unique(sel.begin(), sel.end()), sel.end());
    if (sel.empty()) return false;

    if (sel.size() == 1) {
        if (d.layers[sel[0]].linkGroup == 0) return false;
        d.layers[sel[0]].linkGroup = 0;
        return true;
    }

    int firstGrp = d.layers[sel[0]].linkGroup;
    bool allLinkedSame = (firstGrp != 0);
    for (int i : sel) if (d.layers[i].linkGroup != firstGrp) allLinkedSame = false;

    if (allLinkedSame) {
        for (int i : sel) d.layers[i].linkGroup = 0;
    } else {
        int nextGrp = 1;
        for (const auto& l : d.layers) nextGrp = std::max(nextGrp, l.linkGroup + 1);
        for (int i : sel) d.layers[i].linkGroup = nextGrp;
    }
    return true;
}

std::vector<int> selectLinkedLayers(const Doc& d, const std::vector<int>& indices) {
    std::set<int> groups;
    for (int i : indices) {
        if (i >= 0 && i < (int)d.layers.size() && d.layers[i].linkGroup != 0)
            groups.insert(d.layers[i].linkGroup);
    }
    std::vector<int> out;
    if (groups.empty()) return out;
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        if (groups.count(d.layers[i].linkGroup)) out.push_back(i);
    }
    return out;
}

// ---------- Matting ----------

// 1D squared Euclidean distance transform (Felzenszwalb & Huttenlocher)
static void edt1d(const float* f, int n, float* d, int* v, float* z) {
    int k = 0;
    v[0] = 0;
    z[0] = -1e30f;
    z[1] = 1e30f;
    for (int q = 1; q < n; ++q) {
        float s = ((f[q] + (float)(q * q)) - (f[v[k]] + (float)(v[k] * v[k]))) / (float)(2 * q - 2 * v[k]);
        while (s <= z[k]) {
            --k;
            s = ((f[q] + (float)(q * q)) - (f[v[k]] + (float)(v[k] * v[k]))) / (float)(2 * q - 2 * v[k]);
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e30f;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < (float)q) ++k;
        float diff = (float)(q - v[k]);
        d[q] = diff * diff + f[v[k]];
    }
}

static std::vector<float> computeEdt(const std::vector<uint8_t>& outside, int w, int h) {
    const float INF = 1e12f;
    std::vector<float> grid((size_t)w * h, INF);
    for (size_t i = 0; i < grid.size(); ++i) if (outside[i]) grid[i] = 0.0f;

    int m = std::max(w, h);
    std::vector<float> f(m), d(m), z(m + 1);
    std::vector<int> v(m);

    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) f[y] = grid[(size_t)y * w + x];
        edt1d(f.data(), h, d.data(), v.data(), z.data());
        for (int y = 0; y < h; ++y) grid[(size_t)y * w + x] = d[y];
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) f[x] = grid[(size_t)y * w + x];
        edt1d(f.data(), w, d.data(), v.data(), z.data());
        for (int x = 0; x < w; ++x) grid[(size_t)y * w + x] = std::sqrt(std::max(0.0f, d[x]));
    }
    return grid;
}

// after PhotoCraft (crates/engine/src/cmd/layer_menu_cmds.rs defringe)
void defringeImage(Image& img, int width) {
    int w = img.w, h = img.h;
    if (w <= 0 || h <= 0 || width <= 0) return;
    size_t n = (size_t)w * h;
    std::vector<uint8_t> outside(n, 0);
    bool anyOut = false;
    for (size_t i = 0; i < n; ++i) {
        if (img.px[i * 4 + 3] <= 2) { outside[i] = 1; anyOut = true; }
    }
    if (!anyOut) return;

    std::vector<float> dist = computeEdt(outside, w, h);
    std::vector<uint8_t> known(n, 0);
    std::vector<size_t> todo;
    for (size_t i = 0; i < n; ++i) {
        if (!outside[i] && dist[i] > (float)width) known[i] = 1;
        else if (!outside[i]) todo.push_back(i);
    }

    static const int dx8[8] = {-1, 1, 0, 0, -1, 1, -1, 1};
    static const int dy8[8] = {0, 0, -1, 1, -1, -1, 1, 1};

    while (!todo.empty()) {
        std::vector<size_t> next;
        struct Upd { size_t idx; uint8_t r, g, b; };
        std::vector<Upd> updates;
        for (size_t i : todo) {
            int x = (int)(i % w), y = (int)(i / w);
            float ar = 0, ag = 0, ab = 0, cnt = 0;
            for (int k = 0; k < 8; ++k) {
                int nx = x + dx8[k], ny = y + dy8[k];
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                size_t j = (size_t)ny * w + nx;
                if (known[j]) {
                    ar += img.px[j * 4 + 0];
                    ag += img.px[j * 4 + 1];
                    ab += img.px[j * 4 + 2];
                    cnt += 1.0f;
                }
            }
            if (cnt > 0.0f) {
                updates.push_back({i, (uint8_t)std::clamp((int)std::lround(ar / cnt), 0, 255),
                                   (uint8_t)std::clamp((int)std::lround(ag / cnt), 0, 255),
                                   (uint8_t)std::clamp((int)std::lround(ab / cnt), 0, 255)});
            } else {
                next.push_back(i);
            }
        }
        if (updates.empty()) break;
        for (const auto& u : updates) {
            img.px[u.idx * 4 + 0] = u.r;
            img.px[u.idx * 4 + 1] = u.g;
            img.px[u.idx * 4 + 2] = u.b;
            known[u.idx] = 1;
        }
        todo = std::move(next);
    }
}

// after PhotoCraft (crates/engine/src/cmd/layer_menu_cmds.rs remove_matte)
void removeMatte(Image& img, bool white) {
    size_t n = (size_t)img.w * img.h;
    for (size_t i = 0; i < n; ++i) {
        uint8_t* p = &img.px[i * 4];
        if (p[3] == 0 || p[3] == 255) continue;
        float a = p[3] / 255.0f;
        for (int c = 0; c < 3; ++c) {
            float v = p[c] / 255.0f;
            float u = white ? (v - (1.0f - a)) / a : v / a;
            p[c] = to8(u);
        }
    }
}

// after PhotoCraft (crates/algo/src/matting.rs box_mean)
static std::vector<float> boxMean(const std::vector<float>& src, int w, int h, int r) {
    std::vector<float> tmp((size_t)w * h, 0.0f);
    std::vector<double> pre((size_t)std::max(w, h) + 1, 0.0);
    for (int y = 0; y < h; ++y) {
        pre[0] = 0.0;
        for (int x = 0; x < w; ++x) pre[x + 1] = pre[x] + src[(size_t)y * w + x];
        for (int x = 0; x < w; ++x) {
            int lo = std::max(0, x - r), hi = std::min(w, x + r + 1);
            tmp[(size_t)y * w + x] = (float)((pre[hi] - pre[lo]) / (double)(hi - lo));
        }
    }
    std::vector<float> out((size_t)w * h, 0.0f);
    std::vector<double> col((size_t)(h + 1) * w, 0.0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x)
            col[(size_t)(y + 1) * w + x] = col[(size_t)y * w + x] + tmp[(size_t)y * w + x];
    }
    for (int y = 0; y < h; ++y) {
        int lo = std::max(0, y - r), hi = std::min(h, y + r + 1);
        double inv = 1.0 / (double)(hi - lo);
        for (int x = 0; x < w; ++x)
            out[(size_t)y * w + x] = (float)((col[(size_t)hi * w + x] - col[(size_t)lo * w + x]) * inv);
    }
    return out;
}

// after PhotoCraft (crates/algo/src/matting.rs decontaminate)
void colorDecontaminate(Image& img, float radius, float amountPct) {
    int w = img.w, h = img.h;
    if (w <= 0 || h <= 0) return;
    int rad = (int)std::ceil(std::max(3.0f, radius));
    float amount = std::clamp(amountPct, 0.0f, 100.0f) / 100.0f;
    if (amount <= 0.0f) return;

    size_t n = (size_t)w * h;
    std::vector<float> wts(n, 0.0f);
    bool anySoft = false;
    for (size_t i = 0; i < n; ++i) {
        float a = img.px[i * 4 + 3] / 255.0f;
        if (a >= 0.98f) wts[i] = a;
        if (a > 0.02f && a < 0.98f) anySoft = true;
    }
    if (!anySoft) return;

    std::vector<float> den = boxMean(wts, w, h, rad);
    std::vector<float> den2 = boxMean(wts, w, h, rad * 4);
    std::vector<float> num1[3], num2[3];
    for (int c = 0; c < 3; ++c) {
        std::vector<float> v(n, 0.0f);
        for (size_t i = 0; i < n; ++i) v[i] = wts[i] * (img.px[i * 4 + c] / 255.0f);
        num1[c] = boxMean(v, w, h, rad);
        num2[c] = boxMean(v, w, h, rad * 4);
    }

    for (size_t i = 0; i < n; ++i) {
        float a = img.px[i * 4 + 3] / 255.0f;
        if (a <= 0.02f || a >= 0.98f) continue;
        float k = amount * std::clamp((1.0f - a) * 4.0f, 0.0f, 1.0f);
        if (k <= 0.0f) continue;
        for (int c = 0; c < 3; ++c) {
            float v = img.px[i * 4 + c] / 255.0f;
            float f = v;
            if (den[i] > 1e-4f) f = num1[c][i] / den[i];
            else if (den2[i] > 1e-4f) f = num2[c][i] / den2[i];
            img.px[i * 4 + c] = to8(v + (f - v) * k);
        }
    }
}

} // namespace MenuLayer
