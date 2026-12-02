// Chimera - the document: layers, masks, compositing, files and undo.
#include "doc.h"
#include "blend.h"
#include "refine.h"
#include "psd.h"
#include "codecs_ext.h"
#include "util.h"
#include <cstring>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <climits>
#include <memory>
#include <cstring>
#include <fstream>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

Rect Rect::clip(int w, int h) const { return {std::max(0, x0), std::max(0, y0), std::min(w, x1), std::min(h, y1)}; }
Rect Rect::unite(const Rect& o) const {
    if (empty()) return o;
    if (o.empty()) return *this;
    return {std::min(x0, o.x0), std::min(y0, o.y0), std::max(x1, o.x1), std::max(y1, o.y1)};
}

Rect Doc::selBounds() const {
    if (sel.empty()) return {0, 0, w, h};
    Rect r{w, h, 0, 0};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (sel[(size_t)y * w + x]) { r.x0 = std::min(r.x0, x); r.y0 = std::min(r.y0, y); r.x1 = std::max(r.x1, x + 1); r.y1 = std::max(r.y1, y + 1); }
    return r;
}

Doc newDoc(int w, int h, bool white) {
    Doc d;
    d.w = w; d.h = h;
    Layer l;
    l.name = "Background";
    l.img = Image(w, h);
    if (white) std::fill(l.img.px.begin(), l.img.px.end(), (uint8_t)255);
    d.layers.push_back(std::move(l));
    return d;
}

// after PhotoCraft (crates/compose/src/masks.rs build_mask)
bool rebuildVectorMask(Layer& layer, int canvasWidth, int canvasHeight) {
    if (!layer.hasVectorMask || canvasWidth <= 0 || canvasHeight <= 0 ||
        !std::isfinite(layer.vectorMaskDensity) || layer.vectorMaskDensity < 0 || layer.vectorMaskDensity > 1 ||
        !std::isfinite(layer.vectorMaskFeather) || layer.vectorMaskFeather < 0 || layer.vectorMaskFeather > 1000)
        return false;
    const uint64_t count = (uint64_t)canvasWidth * canvasHeight;
    if (count > std::vector<float>().max_size() || count > std::vector<uint8_t>().max_size()) return false;
    std::vector<float> coverage;
    if (layer.vectorMaskPath.empty()) coverage.assign((size_t)count, 1.0f);
    else pathCoverage(layer.vectorMaskPath, canvasWidth, canvasHeight, coverage);
    if (coverage.size() != count) return false;
    gaussianCoverage(coverage, canvasWidth, canvasHeight, layer.vectorMaskFeather);
    layer.vectorMaskRaster.resize((size_t)count);
    for (size_t i = 0; i < coverage.size(); ++i) {
        const float path = layer.vectorMaskInverted ? 1.0f - coverage[i] : coverage[i];
        layer.vectorMaskRaster[i] = to8(1.0f - layer.vectorMaskDensity * (1.0f - std::clamp(path, 0.0f, 1.0f)));
    }
    layer.vectorMaskWidth = canvasWidth;
    layer.vectorMaskHeight = canvasHeight;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/vector_mask.rs vector_mask_add)
bool addVectorMaskFromPath(Doc& d, const BezierPath& path, std::string& error) {
    if (d.active < 0 || d.active >= (int)d.layers.size()) {
        error = "There is no active layer";
        return false;
    }
    if (path.empty()) {
        error = "The path has no vector mask area";
        return false;
    }
    Layer& layer = d.cur();
    if (layer.isShape()) {
        error = "A shape layer's path is already its vector mask";
        return false;
    }
    if (layer.hasVectorMask) {
        error = "The layer already has a vector mask";
        return false;
    }
    Layer mask;
    mask.hasVectorMask = true;
    mask.vectorMaskPath = path;
    if (!rebuildVectorMask(mask, d.w, d.h)) {
        error = "The vector mask could not be rasterized";
        return false;
    }
    if (layer.name == "Background") layer.name = "Layer 0";
    layer.hasVectorMask = true;
    layer.vectorMaskOn = true;
    layer.vectorMaskLinked = true;
    layer.vectorMaskInverted = false;
    layer.vectorMaskDensity = 1.0f;
    layer.vectorMaskFeather = 0.0f;
    layer.vectorMaskPath = std::move(mask.vectorMaskPath);
    layer.vectorMaskRaster = std::move(mask.vectorMaskRaster);
    layer.vectorMaskWidth = mask.vectorMaskWidth;
    layer.vectorMaskHeight = mask.vectorMaskHeight;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/vector_mask.rs vector_mask_rasterize)
bool rasterizeVectorMask(Layer& layer) {
    if (!layer.hasVectorMask || layer.img.w <= 0 || layer.img.h <= 0 ||
        layer.img.px.size() != (size_t)layer.img.w * layer.img.h * 4) return false;
    const size_t count = (size_t)layer.img.w * layer.img.h;
    if (layer.hasMask && layer.mask.size() != count) return false;
    if (!layer.hasMask) {
        layer.mask.assign(count, 255);
        layer.hasMask = true;
        layer.maskOn = true;
    }
    for (int y = 0; y < layer.img.h; ++y)
        for (int x = 0; x < layer.img.w; ++x) {
            const size_t i = (size_t)y * layer.img.w + x;
            layer.mask[i] = (uint8_t)((layer.mask[i] * layer.vectorMaskAt(x + layer.x, y + layer.y) + 127) / 255);
        }
    layer.hasVectorMask = false;
    layer.vectorMaskPath.clear();
    layer.vectorMaskRaster.clear();
    layer.vectorMaskWidth = layer.vectorMaskHeight = 0;
    layer.vectorMaskOn = true;
    layer.vectorMaskLinked = true;
    layer.vectorMaskInverted = false;
    layer.vectorMaskDensity = 1.0f;
    layer.vectorMaskFeather = 0.0f;
    return true;
}

Layer emptyLayer(const Doc& d, const std::string& name) {
    Layer l;
    l.name = name;
    l.img = Image(d.w, d.h);
    return l;
}

void addLayer(Doc& d, Layer l) {
    int at = d.layers.empty() ? 0 : d.active + 1;
    if (!d.layers.empty() && d.layers[d.active].groupId) {
        const int id = d.layers[d.active].groupId;
        for (int i = 0; i < (int)d.layers.size(); ++i) if (d.layers[i].groupId == id) at = std::max(at, i + 1);
        for (const LayerGroup& g : d.groups) if (g.parentId == id) at = std::max(at, g.stackIndex + 1);
        l.groupId = id;
    }
    for (LayerGroup& g : d.groups) if (g.stackIndex >= at) ++g.stackIndex;
    d.layers.insert(d.layers.begin() + at, std::move(l));
    d.active = at;
    d.editMask = false;
    d.dirty = true;
}

void deleteLayer(Doc& d) {
    if (d.layers.size() <= 1) return;
    const int removed = d.active;
    d.layers.erase(d.layers.begin() + removed);
    for (LayerGroup& g : d.groups) if (g.stackIndex > removed) --g.stackIndex;
    for (;;) {
        std::vector<int> empty;
        for (const LayerGroup& g : d.groups) {
            const bool hasLayers = std::any_of(d.layers.begin(), d.layers.end(), [&](const Layer& l) { return l.groupId == g.id; });
            const bool hasGroups = std::any_of(d.groups.begin(), d.groups.end(), [&](const LayerGroup& child) { return child.parentId == g.id; });
            if (!hasLayers && !hasGroups) empty.push_back(g.id);
        }
        if (empty.empty()) break;
        d.groups.erase(std::remove_if(d.groups.begin(), d.groups.end(), [&](const LayerGroup& g) {
            return std::find(empty.begin(), empty.end(), g.id) != empty.end();
        }), d.groups.end());
    }
    d.active = std::max(0, d.active - 1);
    d.editMask = false;
    d.dirty = true;
}

void duplicateLayer(Doc& d) {
    Layer c = d.cur();
    c.name += " copy";
    addLayer(d, std::move(c));
}

void moveLayer(Doc& d, int dir) {
    const int to = d.active + dir;
    if (to < 0 || to >= (int)d.layers.size()) return;
    if (d.layers[d.active].groupId != d.layers[to].groupId) return;
    std::swap(d.layers[d.active], d.layers[to]);
    d.active = to;
    d.dirty = true;
}

// after PhotoCraft (crates/doc/src/lib.rs Layer::group): wrap direct sibling layers at the same tree level.
bool groupLayers(Doc& d, const std::vector<int>& selected) {
    if (selected.empty()) return false;
    std::vector<int> ids = selected;
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    if (ids.back() >= (int)d.layers.size() || ids.front() < 0 || ids.back() - ids.front() + 1 != (int)ids.size()) return false;
    const int parent = d.layers[ids.front()].groupId;
    for (int i : ids) if (d.layers[i].groupId != parent) return false;
    for (int i = ids.front(); i <= ids.back(); ++i) if (d.layers[i].groupId != parent) return false;
    int64_t nextId = 1;
    for (const LayerGroup& g : d.groups) nextId = std::max(nextId, (int64_t)g.id + 1);
    if (nextId > INT32_MAX) return false;
    const int id = (int)nextId;
    LayerGroup group; group.id = id; group.parentId = parent; group.stackIndex = ids.front(); group.name = "Group " + std::to_string(id);
    for (int i : ids) d.layers[i].groupId = id;
    d.groups.push_back(std::move(group));
    d.active = ids.back();
    d.dirty = true;
    return true;
}

bool ungroupActiveLayer(Doc& d) {
    if (d.active < 0 || d.active >= (int)d.layers.size() || !d.layers[d.active].groupId) return false;
    const int id = d.layers[d.active].groupId;
    auto group = std::find_if(d.groups.begin(), d.groups.end(), [id](const LayerGroup& g) { return g.id == id; });
    if (group == d.groups.end()) return false;
    const int parent = group->parentId;
    for (Layer& l : d.layers) if (l.groupId == id) l.groupId = parent;
    for (LayerGroup& g : d.groups) if (g.parentId == id) g.parentId = parent;
    d.groups.erase(std::remove_if(d.groups.begin(), d.groups.end(), [id](const LayerGroup& g) { return g.id == id; }), d.groups.end());
    d.dirty = true;
    return true;
}

// after PhotoCraft (crates/doc/src/lib.rs Document::walk): list the tree bottom-to-top in depth-first order.
std::vector<LayerTreeEntry> layerTreeWalk(const Doc& d) {
    struct Node { bool group; int id, order; };
    std::vector<LayerTreeEntry> out;
    std::vector<int> prefix;
    auto visit = [&](auto&& self, int parent, int depth) -> void {
        std::vector<Node> nodes;
        for (int i = 0; i < (int)d.layers.size(); ++i) if (d.layers[i].groupId == parent) nodes.push_back({false, i, i});
        for (const LayerGroup& g : d.groups) if (g.parentId == parent) nodes.push_back({true, g.id, g.stackIndex});
        std::stable_sort(nodes.begin(), nodes.end(), [](const Node& a, const Node& b) { return a.order < b.order; });
        for (int i = 0; i < (int)nodes.size(); ++i) {
            const Node& n = nodes[i];
            prefix.push_back(i);
            out.push_back({n.group, n.id, n.group ? -1 : n.id, depth, prefix});
            if (n.group) self(self, n.id, depth + 1);
            prefix.pop_back();
        }
    };
    visit(visit, 0, 0);
    return out;
}

std::vector<int> layerPath(const Doc& d, int index) {
    for (const LayerTreeEntry& entry : layerTreeWalk(d)) if (!entry.group && entry.layerIndex == index) return entry.path;
    return {};
}

std::vector<int> groupPath(const Doc& d, int id) {
    for (const LayerTreeEntry& entry : layerTreeWalk(d)) if (entry.group && entry.id == id) return entry.path;
    return {};
}

// after PhotoCraft (crates/doc/src/lib.rs Document::shown_at): hidden ancestors hide their layers.
bool layerShown(const Doc& d, int index) {
    if(index<0||index>=(int)d.layers.size())return false;
    const Layer& layer=d.layers[index];if(!layer.visible)return false;
    std::vector<int> seen;
    for(int id=layer.groupId;id;){
        if(std::find(seen.begin(),seen.end(),id)!=seen.end())return false;
        seen.push_back(id);
        const auto group=std::find_if(d.groups.begin(),d.groups.end(),[id](const LayerGroup& g){return g.id==id;});
        if(group==d.groups.end()||!group->visible)return false;
        id=group->parentId;
    }
    return true;
}

// after PhotoCraft (crates/doc/src/lib.rs Document::max_group_depth): count nonempty nesting without recursion.
int maxGroupDepth(const Doc& d) {
    int maximum = 0;
    std::vector<std::pair<int, int>> pending{{0, 0}};
    while (!pending.empty()) {
        const auto [parent, depth] = pending.back(); pending.pop_back();
        for (const LayerGroup& group : d.groups) if (group.parentId == parent) {
            const bool hasLayers = std::any_of(d.layers.begin(), d.layers.end(), [&](const Layer& l) { return l.groupId == group.id; });
            const bool hasGroups = std::any_of(d.groups.begin(), d.groups.end(), [&](const LayerGroup& g) { return g.parentId == group.id; });
            if (!hasLayers && !hasGroups) continue;
            maximum = std::max(maximum, depth + 1);
            pending.push_back({group.id, depth + 1});
        }
    }
    return maximum;
}

// after PhotoCraft (crates/doc/src/lib.rs Document::effective_locks): apply each ancestor group's lock.
bool groupLocked(const Doc& d, int id) {
    while (id) {
        auto it = std::find_if(d.groups.begin(), d.groups.end(), [id](const LayerGroup& g) { return g.id == id; });
        if (it == d.groups.end()) return false;
        if (it->locked) return true;
        id = it->parentId;
    }
    return false;
}

// after PhotoCraft (crates/doc/src/vector.rs VectorMask::linked): a linked path moves with its layer.
bool moveLayerContents(Doc& d, Layer& layer, int dx, int dy) {
    if (!dx && !dy) return true;
    BezierPath before;
    if (layer.hasVectorMask && layer.vectorMaskLinked) {
        before = layer.vectorMaskPath;
        for (Subpath& subpath : layer.vectorMaskPath)
            for (Knot& knot : subpath.knots) {
                knot.ax += dx; knot.ix += dx; knot.ox += dx;
                knot.ay += dy; knot.iy += dy; knot.oy += dy;
            }
        if (!rebuildVectorMask(layer, d.w, d.h)) {
            layer.vectorMaskPath = std::move(before);
            rebuildVectorMask(layer, d.w, d.h);
            return false;
        }
    }
    layer.x += dx;
    layer.y += dy;
    d.dirty = true;
    return true;
}

    // after PhotoCraft (crates/doc/src/comps.rs artboard movement): translate each descendant through its layer offset.
void moveGroupContents(Doc& d, int groupId, int dx, int dy) {
    auto descendsFrom = [&](int parent) {
        while (parent) {
            if (parent == groupId) return true;
            auto it = std::find_if(d.groups.begin(), d.groups.end(), [parent](const LayerGroup& g) { return g.id == parent; });
            if (it == d.groups.end()) break;
            parent = it->parentId;
        }
        return false;
    };
    for (Layer& layer : d.layers) if (descendsFrom(layer.groupId)) moveLayerContents(d, layer, dx, dy);
    for (LayerGroup& group : d.groups) if (group.id == groupId && group.hasMask && group.mask.size() == (size_t)d.w * d.h) {
        std::vector<uint8_t> moved(group.mask.size(), 0);
        for (int y = 0; y < d.h; ++y) for (int x = 0; x < d.w; ++x) {
            const int sx = x - dx, sy = y - dy;
            if (sx >= 0 && sy >= 0 && sx < d.w && sy < d.h) moved[(size_t)y * d.w + x] = group.mask[(size_t)sy * d.w + sx];
        }
        group.mask.swap(moved);
    }
    for (Artboard& board : d.artboards) if (board.groupId == groupId) {
        board.rect.x0 += dx; board.rect.x1 += dx; board.rect.y0 += dy; board.rect.y1 += dy;
    }
    d.dirty = true;
}

static bool validNamedPathName(const std::string& name, std::string& err) {
    if (name.empty() || name.size() > 4096 ||
        std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isspace(c); })) {
        err = "A path name must contain 1 to 4096 non-space bytes";
        return false;
    }
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (lower == "work" || lower == "work path") {
        err = "That name is reserved for the Work Path";
        return false;
    }
    return true;
}

static bool validBezierPath(const BezierPath& path) {
    if (path.size() > 100000) return false;
    size_t knots = 0;
    for (const Subpath& subpath : path) {
        if (subpath.op < PATH_COMBINE || subpath.op > PATH_JOIN || subpath.knots.size() > 1000000 ||
            knots > 1000000 - subpath.knots.size()) return false;
        knots += subpath.knots.size();
        for (const Knot& knot : subpath.knots) {
            if (!std::isfinite(knot.ax) || !std::isfinite(knot.ay) ||
                !std::isfinite(knot.ix) || !std::isfinite(knot.iy) ||
                !std::isfinite(knot.ox) || !std::isfinite(knot.oy)) return false;
        }
    }
    return true;
}

bool saveWorkPath(Doc& d, const std::string& name, std::string& err) {
    if (!validNamedPathName(name, err)) return false;
    if (d.workPath.empty()) { err = "There is no Work Path to save"; return false; }
    if (std::any_of(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == name; })) {
        err = "A path with that name already exists";
        return false;
    }
    d.paths.push_back({name, std::move(d.workPath)});
    d.workPath.clear();
    d.dirty = true;
    return true;
}

bool duplicateSavedPath(Doc& d, const std::string& source, const std::string& name, std::string& err) {
    if (!validNamedPathName(name, err)) return false;
    const auto found = std::find_if(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == source; });
    if (found == d.paths.end()) { err = "No saved path named \"" + source + "\""; return false; }
    if (std::any_of(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == name; })) {
        err = "A path with that name already exists";
        return false;
    }
    d.paths.push_back({name, found->path});
    d.dirty = true;
    return true;
}

bool renameSavedPath(Doc& d, const std::string& source, const std::string& name, std::string& err) {
    if (!validNamedPathName(name, err)) return false;
    const auto found = std::find_if(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == source; });
    if (found == d.paths.end()) { err = "No saved path named \"" + source + "\""; return false; }
    if (source == name) return true;
    if (std::any_of(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == name; })) {
        err = "A path with that name already exists";
        return false;
    }
    found->name = name;
    if (d.clippingPath.name == source) d.clippingPath.name = name;
    d.dirty = true;
    return true;
}

bool deletePath(Doc& d, const std::string& name, std::string& err) {
    if (name == "work" || name == "Work Path") {
        if (d.workPath.empty()) { err = "There is no Work Path to delete"; return false; }
        d.workPath.clear();
    } else {
        const size_t before = d.paths.size();
        d.paths.erase(std::remove_if(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == name; }), d.paths.end());
        if (d.paths.size() == before) { err = "No saved path named \"" + name + "\""; return false; }
        if (d.clippingPath.name == name) d.clippingPath = {};
    }
    d.dirty = true;
    return true;
}

bool setClippingPath(Doc& d, const std::string& name, float flatness, std::string& err) {
    if (!std::isfinite(flatness) || flatness < 0 || flatness > 100) {
        err = "Clipping path flatness must be between 0 and 100";
        return false;
    }
    if (std::none_of(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == name; })) {
        err = "No saved path named \"" + name + "\"";
        return false;
    }
    d.clippingPath = {name, flatness};
    d.dirty = true;
    return true;
}

void clearClippingPath(Doc& d) {
    d.clippingPath = {};
    d.dirty = true;
}

// ---- artboards (after PhotoCraft crates/engine/src/cmd/artboard_cmds.rs, ui-egui/src/tools/artboard_tool.rs)
const ArtboardPreset ARTBOARD_PRESETS[] = {
    {"iPhone 8/7/6", 750, 1334}, {"iPhone 14", 390, 844}, {"iPhone 14 Pro Max", 430, 932}, {"Android 1080p", 360, 640},
    {"iPad Pro 12.9", 1024, 1366}, {"Web 1280", 1280, 800}, {"Web 1366", 1366, 768}, {"Web 1920", 1920, 1080},
    {"Instagram Post", 1080, 1080}, {"Letter", 612, 792}, {"A4", 595, 842},
};
const int ARTBOARD_PRESET_COUNT = (int)(sizeof(ARTBOARD_PRESETS) / sizeof(ARTBOARD_PRESETS[0]));

// after artboard_tool.rs resized
Rect artboardResized(Rect r, int hx, int hy, int dx, int dy) {
    int e[4] = {r.x0, r.y0, r.x1, r.y1};
    const int h[2] = {hx, hy}, dv[2] = {dx, dy};
    for (int axis = 0; axis < 2; ++axis) {
        const int lo = axis, hi = axis + 2;
        if (h[axis] == -1) e[lo] += dv[axis];
        else if (h[axis] == 1) e[hi] += dv[axis];
        const int a = std::min(e[lo], e[hi]), b = std::max(e[lo], e[hi]);
        e[lo] = a; e[hi] = std::max(b, a + 1);
    }
    return {e[0], e[1], e[2], e[3]};
}

// after artboard_tool.rs resized_keep: the opposite corner stays; the board scales by the larger axis factor
Rect artboardResizedKeep(Rect r, int hx, int hy, int dx, int dy) {
    const double w = std::max(1, r.x1 - r.x0), h = std::max(1, r.y1 - r.y0);
    const int ax = hx > 0 ? r.x0 : r.x1, ay = hy > 0 ? r.y0 : r.y1;
    const int cx = (hx > 0 ? r.x1 : r.x0) + dx, cy = (hy > 0 ? r.y1 : r.y0) + dy;
    const double dw = (double)cx - ax, dh = (double)cy - ay;
    const double k = std::max(std::fabs(dw) / w, std::fabs(dh) / h);
    const int nw = (int)std::max(1.0, std::round(w * k)), nh = (int)std::max(1.0, std::round(h * k));
    Rect o;
    if (dw < 0) { o.x0 = ax - nw; o.x1 = ax; } else { o.x0 = ax; o.x1 = ax + nw; }
    if (dh < 0) { o.y0 = ay - nh; o.y1 = ay; } else { o.y0 = ay; o.y1 = ay + nh; }
    return o;
}

// after artboard_cmds.rs preset_size
int findArtboardPreset(const std::string& name) {
    if (name.empty()) return -1;
    auto eqNoCase = [](const char* a, const std::string& b) {
        if (strlen(a) != b.size()) return false;
        for (size_t i = 0; i < b.size(); ++i)
            if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
        return true;
    };
    for (int i = 0; i < ARTBOARD_PRESET_COUNT; ++i)
        if (eqNoCase(ARTBOARD_PRESETS[i].name, name)) return i;
    return -1;
}

// after artboard_cmds.rs next_artboard_name
std::string nextArtboardName(const Doc& d) {
    for (size_t n = 1;; ++n) {
        const std::string name = "Artboard " + std::to_string(n);
        if (std::none_of(d.artboards.begin(), d.artboards.end(), [&](const Artboard& a) { return a.name == name; })) return name;
    }
}

int artboardAt(const Doc& d, float x, float y) {
    for (int i = (int)d.artboards.size() - 1; i >= 0; --i) {
        const Rect& r = d.artboards[i].rect;
        if (x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1) return i;
    }
    return -1;
}

int artboardByGroupId(const Doc& d, int groupId) {
    if (!groupId) return -1;
    for (int i = 0; i < (int)d.artboards.size(); ++i)
        if (d.artboards[i].groupId == groupId) return i;
    return -1;
}

// whether group id sits inside ancestor (or is it)
static bool groupWithin(const Doc& d, int id, int ancestor) {
    for (int guard = 0; id && guard < 10000; ++guard) {
        if (id == ancestor) return true;
        auto g = std::find_if(d.groups.begin(), d.groups.end(), [id](const LayerGroup& x) { return x.id == id; });
        if (g == d.groups.end()) return false;
        id = g->parentId;
    }
    return false;
}

int artboardOfLayer(const Doc& d, int layerIndex) {
    if (layerIndex < 0 || layerIndex >= (int)d.layers.size()) return -1;
    for (int i = 0; i < (int)d.artboards.size(); ++i)
        if (groupWithin(d, d.layers[layerIndex].groupId, d.artboards[i].groupId)) return i;
    return -1;
}

int artboardBackgroundLayer(const Doc& d, int board) {
    if (board < 0 || board >= (int)d.artboards.size()) return -1;
    const int gid = d.artboards[board].groupId;
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        const Layer& l = d.layers[i];
        if (l.groupId == gid && l.isShape() && l.shape.kind == SHAPE_RECT && l.name == "Background") return i;
    }
    return -1;
}

// one layer moved by (dx, dy) on a canvas that grew from ow x oh: fills and shapes re-render on the new canvas
static void growLayer(const Doc& d, Layer& l, int ow, int oh, int dx, int dy) {
    l.x += dx; l.y += dy;
    if (!l.isFill()) return;
    if (l.hasMask && l.mask.size() == (size_t)ow * oh) {
        std::vector<uint8_t> m((size_t)d.w * d.h, 255);
        for (int y = 0; y < oh; ++y) memcpy(&m[(size_t)(y + dy) * d.w + dx], &l.mask[(size_t)y * ow], (size_t)ow);
        l.mask.swap(m);
    }
    renderFill(d, l);
}

bool growCanvas(Doc& d, int w, int h, int dx, int dy) {
    if (w < d.w || h < d.h || w > ARTBOARD_MAX_SIDE || h > ARTBOARD_MAX_SIDE || dx < 0 || dy < 0 || dx + d.w > w || dy + d.h > h) return false;
    if (w == d.w && h == d.h) return true;
    const int ow = d.w, oh = d.h;
    auto shifted = [&](const std::vector<uint8_t>& m, uint8_t outside) {
        std::vector<uint8_t> out((size_t)w * h, outside);
        for (int y = 0; y < oh; ++y) memcpy(&out[(size_t)(y + dy) * w + dx], &m[(size_t)y * ow], (size_t)ow);
        return out;
    };
    d.w = w; d.h = h;
    for (Layer& l : d.layers) growLayer(d, l, ow, oh, dx, dy);
    if (d.historyState) {
        std::vector<Layer> source = *d.historyState;
        for (Layer& l : source) growLayer(d, l, ow, oh, dx, dy);
        d.historyState = std::make_shared<const std::vector<Layer>>(std::move(source));
    }
    for (LayerGroup& g : d.groups) if (g.hasMask && g.mask.size() == (size_t)ow * oh) {
        const bool board = std::any_of(d.artboards.begin(), d.artboards.end(), [&](const Artboard& a) { return a.groupId == g.id; });
        g.mask = shifted(g.mask, board ? 0 : 255);
    }
    if (d.sel.size() == (size_t)ow * oh) d.sel = shifted(d.sel, 0);
    auto move = [&](Rect& r) { r.x0 += dx; r.x1 += dx; r.y0 += dy; r.y1 += dy; };
    for (Slice& s : d.slices) move(s.rect);
    for (Artboard& a : d.artboards) move(a.rect);
    for (auto* marks : {&d.samplers, &d.counts, &d.notes}) for (Doc::Mark& m : *marks) { m.x += dx; m.y += dy; }
    for (DocGuide& g : d.guides) g.pos += (float)(g.vertical ? dx : dy);
    if (d.hasRuler) { d.ruler[0] += dx; d.ruler[1] += dy; d.ruler[2] += dx; d.ruler[3] += dy; }
    for (auto& sp : d.workPath) for (auto& k : sp.knots) { k.ax += dx; k.ix += dx; k.ox += dx; k.ay += dy; k.iy += dy; k.oy += dy; }
    for (auto& np : d.paths) for (auto& sp : np.path) for (auto& k : sp.knots) { k.ax += dx; k.ix += dx; k.ox += dx; k.ay += dy; k.iy += dy; k.oy += dy; }
    for (int i = 0; i < (int)d.artboards.size(); ++i) setArtboardMask(d, i);
    d.dirty = true;
    return true;
}

// after artboard_cmds.rs fit_canvas: the canvas and every board per axis; only ever grows
static bool artboardSpan(const Doc& d, const Rect* extra, int& sx, int& sy, int& w, int& h) {
    long long x0 = 0, y0 = 0, x1 = d.w, y1 = d.h;
    auto add = [&](const Rect& r) { x0 = std::min<long long>(x0, r.x0); y0 = std::min<long long>(y0, r.y0); x1 = std::max<long long>(x1, r.x1); y1 = std::max<long long>(y1, r.y1); };
    for (const Artboard& a : d.artboards) add(a.rect);
    if (extra) add(*extra);
    sx = sy = 0;
    if (x1 - x0 > ARTBOARD_MAX_SIDE || y1 - y0 > ARTBOARD_MAX_SIDE) return false;
    sx = (int)-x0; sy = (int)-y0; w = (int)(x1 - x0); h = (int)(y1 - y0);
    return true;
}

bool fitCanvasToArtboards(Doc& d, const Rect* extra, int& sx, int& sy) {
    int w = 0, h = 0;
    if (!artboardSpan(d, extra, sx, sy, w, h)) return false;
    return (w == d.w && h == d.h) || growCanvas(d, w, h, sx, sy);
}

void setArtboardMask(Doc& d, int board) {
    if (board < 0 || board >= (int)d.artboards.size()) return;
    const int gid = d.artboards[board].groupId;
    auto g = std::find_if(d.groups.begin(), d.groups.end(), [gid](const LayerGroup& x) { return x.id == gid; });
    if (g == d.groups.end()) return;
    g->hasMask = true;
    g->mask.assign((size_t)d.w * d.h, 0);
    const Rect r = d.artboards[board].rect.clip(d.w, d.h);
    for (int y = r.y0; y < r.y1; ++y) std::fill(g->mask.begin() + (size_t)y * d.w + r.x0, g->mask.begin() + (size_t)y * d.w + r.x1, (uint8_t)255);
}

// every fill, shape and text layer inside a group drawn again (after its layers moved)
static void renderGroupFills(Doc& d, int gid) {
    for (Layer& l : d.layers) if (l.isFill() && groupWithin(d, l.groupId, gid)) renderFill(d, l);
}

static void placeArtboardBackground(Doc& d, int board) {
    const int i = artboardBackgroundLayer(d, board);
    if (i < 0) return;
    Layer& l = d.layers[i];
    const Rect& r = d.artboards[board].rect;
    l.x = l.y = 0;
    l.shape.x0 = (float)r.x0; l.shape.y0 = (float)r.y0; l.shape.x1 = (float)r.x1; l.shape.y1 = (float)r.y1;
    renderFill(d, l);
}

void setArtboardBackground(Doc& d, int board, int background, const float customRgb[3]) {
    if (board < 0 || board >= (int)d.artboards.size() || background < 0 || background >= ARTBOARD_BACKGROUND_COUNT) return;
    d.artboards[board].background = background;
    if (background == ARTBOARD_CUSTOM && customRgb) {
        for (int k = 0; k < 3; ++k) d.artboards[board].customColor[k] = std::clamp(customRgb[k], 0.0f, 1.0f);
    }
    const int i = artboardBackgroundLayer(d, board);
    if (i < 0) return;
    Layer& l = d.layers[i];
    float c[3] = {1, 1, 1};
    if (background == ARTBOARD_BLACK) c[0] = c[1] = c[2] = 0;
    else if (background == ARTBOARD_BLUE) { c[0] = 0; c[1] = 123.0f / 255.0f; c[2] = 183.0f / 255.0f; }
    else if (background == ARTBOARD_CUSTOM) { for (int k = 0; k < 3; ++k) c[k] = d.artboards[board].customColor[k]; }
    for (int k = 0; k < 3; ++k) l.fill.colour[k] = c[k];
    l.visible = background != ARTBOARD_TRANSPARENT;
    renderFill(d, l);
    d.dirty = true;
}

// after artboard_cmds.rs set_backgrounds
bool setArtboardBackgrounds(Doc& d, const std::vector<int>& boards, int background, const float customRgb[3]) {
    if (boards.empty() || background < 0 || background >= ARTBOARD_BACKGROUND_COUNT) return false;
    bool any = false;
    for (int b : boards) {
        if (b < 0 || b >= (int)d.artboards.size()) continue;
        setArtboardBackground(d, b, background, customRgb);
        any = true;
    }
    return any;
}

// after artboard_cmds.rs set_props preset
bool setArtboardPreset(Doc& d, int board, const std::string& presetName) {
    if (board < 0 || board >= (int)d.artboards.size()) return false;
    const int pi = findArtboardPreset(presetName);
    if (pi < 0) return false;
    const Rect old = d.artboards[board].rect;
    const Rect next{old.x0, old.y0, old.x0 + ARTBOARD_PRESETS[pi].w, old.y0 + ARTBOARD_PRESETS[pi].h};
    if (!setArtboardRect(d, board, next, false)) return false;
    d.artboards[board].preset = ARTBOARD_PRESETS[pi].name;
    return true;
}

// after artboard_cmds.rs new_artboard + move_background_into
int newArtboardEx(Doc& d, Rect r, int background, const std::string& name, const std::string& preset,
                  const float customRgb[3], bool takeBackground) {
    if (r.empty()) {
        // Default placement: right of rightmost artboard + ARTBOARD_GAP, else canvas origin
        int pw = d.w, ph = d.h;
        if (!preset.empty()) {
            const int pi = findArtboardPreset(preset);
            if (pi < 0) return -1;
            pw = ARTBOARD_PRESETS[pi].w; ph = ARTBOARD_PRESETS[pi].h;
        }
        if (d.artboards.empty()) {
            r = {0, 0, pw, ph};
        } else {
            int maxR = INT32_MIN, minT = INT32_MAX;
            for (const Artboard& a : d.artboards) {
                maxR = std::max(maxR, a.rect.x1);
                minT = std::min(minT, a.rect.y0);
            }
            if ((long long)maxR + ARTBOARD_GAP + pw > ARTBOARD_MAX_SIDE) return -1;
            r = {maxR + ARTBOARD_GAP, minT, maxR + ARTBOARD_GAP + pw, minT + ph};
        }
    }
    if (r.empty() || r.x1 - r.x0 > ARTBOARD_MAX_SIDE || r.y1 - r.y0 > ARTBOARD_MAX_SIDE) return -1;
    if (background < 0 || background >= ARTBOARD_BACKGROUND_COUNT) return -1;
    const bool firstBoard = d.artboards.empty();
    int sx = 0, sy = 0;
    if (!fitCanvasToArtboards(d, &r, sx, sy)) return -1;
    r.x0 += sx; r.x1 += sx; r.y0 += sy; r.y1 += sy;
    int64_t next = 1;
    for (const LayerGroup& g : d.groups) next = std::max<int64_t>(next, (int64_t)g.id + 1);
    if (next > INT32_MAX) return -1;
    const std::string boardName = name.empty() ? nextArtboardName(d) : name;
    LayerGroup group;
    group.id = (int)next; group.name = boardName; group.expanded = true;
    group.stackIndex = (int)d.layers.size();   // on top of everything at the top level
    d.groups.push_back(group);
    Artboard a; a.rect = r; a.name = boardName; a.background = background; a.groupId = group.id; a.preset = preset;
    if (background == ARTBOARD_CUSTOM && customRgb) {
        for (int k = 0; k < 3; ++k) a.customColor[k] = std::clamp(customRgb[k], 0.0f, 1.0f);
    }
    d.artboards.push_back(a);
    const int board = (int)d.artboards.size() - 1;
    Layer bg = emptyLayer(d, "Background");
    bg.groupId = group.id;
    bg.fill.kind = FILL_SOLID;
    bg.shape.kind = SHAPE_RECT;
    d.layers.push_back(std::move(bg));
    d.active = (int)d.layers.size() - 1;
    placeArtboardBackground(d, board);
    setArtboardBackground(d, board, background, customRgb);
    setArtboardMask(d, board);
    // after artboard_cmds.rs move_background_into (#11387): first drag takes Background into board as "Layer 0"
    if (takeBackground && firstBoard && d.layers.size() >= 2 &&
        d.layers[0].groupId == 0 && d.layers[0].name == "Background" && !d.layers[0].isFill() && !d.layers[0].isAdjust()) {
        Layer moved = std::move(d.layers[0]);
        d.layers.erase(d.layers.begin());
        moved.name = "Layer 0";
        moved.locked = false;
        moved.groupId = group.id;
        for (LayerGroup& g : d.groups) if (g.stackIndex > 0) --g.stackIndex;
        d.layers.push_back(std::move(moved));
        d.active = (int)d.layers.size() - 1;
    }
    d.dirty = true;
    return board;
}

int newArtboard(Doc& d, Rect r, int background) {
    return newArtboardEx(d, r, background);
}

// after artboard_cmds.rs set_props: a new rect, with (moveContents) or without the layers on it
bool setArtboardRect(Doc& d, int board, Rect r, bool moveContents) {
    if (board < 0 || board >= (int)d.artboards.size() || r.empty() || r.x1 - r.x0 > ARTBOARD_MAX_SIDE || r.y1 - r.y0 > ARTBOARD_MAX_SIDE) return false;
    int sx = 0, sy = 0, w = 0, h = 0;
    if (!artboardSpan(d, &r, sx, sy, w, h)) return false;   // checked before anything changes
    const Rect old = d.artboards[board].rect;
    const int gid = d.artboards[board].groupId;
    if (moveContents && (r.x0 != old.x0 || r.y0 != old.y0)) moveGroupContents(d, gid, r.x0 - old.x0, r.y0 - old.y0);
    d.artboards[board].rect = r;
    if ((r.x1 - r.x0) != (old.x1 - old.x0) || (r.y1 - r.y0) != (old.y1 - old.y0)) {
        d.artboards[board].preset.clear();   // a hand-edited size no longer matches the preset
    }
    if (!fitCanvasToArtboards(d, nullptr, sx, sy)) return false;
    if (moveContents) renderGroupFills(d, gid);
    placeArtboardBackground(d, board);
    setArtboardMask(d, board);
    d.dirty = true;
    return true;
}

// after artboard_cmds.rs add_beside: each round clears every board in the way, so one round per board settles it
Rect artboardBesideRect(const Doc& d, int board, int side) {
    if (board < 0 || board >= (int)d.artboards.size()) return {};
    const Rect src = d.artboards[board].rect;
    const long long w = src.x1 - src.x0, h = src.y1 - src.y0, gap = ARTBOARD_GAP;
    long long x = src.x0, y = src.y0;
    switch (side) {
    case ARTBOARD_RIGHT: x = src.x0 + w + gap; break;
    case ARTBOARD_LEFT: x = src.x0 - gap - w; break;
    case ARTBOARD_BOTTOM: y = src.y0 + h + gap; break;
    case ARTBOARD_TOP: y = src.y0 - gap - h; break;
    default: return {};
    }
    for (size_t round = 0; round <= d.artboards.size(); ++round) {
        long long lo = LLONG_MAX, hi = LLONG_MIN;
        bool blocked = false;
        for (const Artboard& a : d.artboards) {
            const Rect& b = a.rect;
            if (b.x0 < x + w && b.x1 > x && b.y0 < y + h && b.y1 > y) {
                blocked = true;
                lo = std::min<long long>(lo, side == ARTBOARD_LEFT ? b.x0 : b.y0);
                hi = std::max<long long>(hi, side == ARTBOARD_RIGHT ? b.x1 : b.y1);
            }
        }
        if (!blocked) break;
        if (side == ARTBOARD_RIGHT) x = hi + gap;
        else if (side == ARTBOARD_LEFT) x = lo - gap - w;
        else if (side == ARTBOARD_BOTTOM) y = hi + gap;
        else y = lo - gap - h;
    }
    if (x < INT32_MIN / 2 || y < INT32_MIN / 2 || x + w > INT32_MAX / 2 || y + h > INT32_MAX / 2) return {};
    return {(int)x, (int)y, (int)(x + w), (int)(y + h)};
}

int duplicateGroupTree(Doc& d, int gid) {
    if (std::none_of(d.groups.begin(), d.groups.end(), [gid](const LayerGroup& g) { return g.id == gid; })) return -1;
    std::vector<int> inside;   // the group and every group within it
    for (const LayerGroup& g : d.groups) if (groupWithin(d, g.id, gid)) inside.push_back(g.id);
    int64_t next = 1;
    for (const LayerGroup& g : d.groups) next = std::max<int64_t>(next, (int64_t)g.id + 1);
    if (next + (int64_t)inside.size() > INT32_MAX) return -1;
    std::vector<std::pair<int, int>> ids;   // old id, new id
    for (int id : inside) ids.push_back({id, (int)next++});
    auto mapped = [&](int id) { for (auto& p : ids) if (p.first == id) return p.second; return id; };
    const int n = (int)d.layers.size();
    std::vector<int> copied;   // layer indices, ascending
    for (int i = 0; i < n; ++i) if (std::find(inside.begin(), inside.end(), d.layers[i].groupId) != inside.end()) copied.push_back(i);
    // a stack position inside the copy: the same order among its siblings, above every existing layer
    auto order = [&](int s) { return n + (int)(std::lower_bound(copied.begin(), copied.end(), s) - copied.begin()); };
    std::vector<LayerGroup> groups;
    for (const LayerGroup& g : d.groups) if (std::find(inside.begin(), inside.end(), g.id) != inside.end()) {
        LayerGroup c = g;
        c.id = mapped(g.id);
        c.parentId = g.id == gid ? g.parentId : mapped(g.parentId);
        c.stackIndex = g.id == gid ? n : order(g.stackIndex);
        groups.push_back(std::move(c));
    }
    std::vector<Layer> layers;
    for (int i : copied) { layers.push_back(d.layers[i]); layers.back().groupId = mapped(layers.back().groupId); }
    for (LayerGroup& g : groups) d.groups.push_back(std::move(g));
    for (Layer& l : layers) d.layers.push_back(std::move(l));
    if (!copied.empty()) d.active = (int)d.layers.size() - 1;
    d.dirty = true;
    return mapped(gid);
}

int addArtboardBeside(Doc& d, int board, int side, bool duplicate) {
    if (board < 0 || board >= (int)d.artboards.size() || side < ARTBOARD_TOP || side > ARTBOARD_LEFT) return -1;
    Rect r = artboardBesideRect(d, board, side);
    if (r.empty()) return -1;
    int sx = 0, sy = 0;
    if (!fitCanvasToArtboards(d, &r, sx, sy)) return -1;
    r.x0 += sx; r.x1 += sx; r.y0 += sy; r.y1 += sy;
    const Artboard src = d.artboards[board];
    if (!duplicate) return newArtboardEx(d, r, src.background, "", src.preset, src.customColor, false);
    const int gid = duplicateGroupTree(d, src.groupId);
    if (gid < 0) return -1;
    Artboard copy = src;
    copy.groupId = gid;
    copy.name = src.name + " copy";
    for (LayerGroup& g : d.groups) if (g.id == gid) g.name = copy.name;
    d.artboards.push_back(copy);
    const int index = (int)d.artboards.size() - 1;
    moveGroupContents(d, gid, r.x0 - src.rect.x0, r.y0 - src.rect.y0);
    renderGroupFills(d, gid);
    setArtboardMask(d, index);
    d.dirty = true;
    return index;
}

// after artboard_cmds.rs place_copy: duplicate a board right of original (past any board in the way), or inPlace
int duplicateArtboard(Doc& d, int board, bool inPlace) {
    if (board < 0 || board >= (int)d.artboards.size()) return -1;
    if (!inPlace) return addArtboardBeside(d, board, ARTBOARD_RIGHT, true);
    const Artboard src = d.artboards[board];
    const int gid = duplicateGroupTree(d, src.groupId);
    if (gid < 0) return -1;
    Artboard copy = src;
    copy.groupId = gid;
    copy.name = src.name + " copy";
    for (LayerGroup& g : d.groups) if (g.id == gid) g.name = copy.name;
    d.artboards.push_back(copy);
    const int index = (int)d.artboards.size() - 1;
    setArtboardMask(d, index);
    d.dirty = true;
    return index;
}

bool deleteArtboard(Doc& d, int board, bool keepLayers) {
    if (board < 0 || board >= (int)d.artboards.size()) return false;
    const int gid = d.artboards[board].groupId;
    const int bgIdx = artboardBackgroundLayer(d, board);
    if (keepLayers) {
        // Release direct children to root (removing the synthetic Background shape layer if other layers remain)
        for (Layer& l : d.layers) if (l.groupId == gid) l.groupId = 0;
        for (LayerGroup& g : d.groups) if (g.parentId == gid) g.parentId = 0;
        if (bgIdx >= 0 && d.layers.size() > 1) d.layers.erase(d.layers.begin() + bgIdx);
    } else {
        std::vector<Layer> kept;
        kept.reserve(d.layers.size());
        for (const Layer& l : d.layers) if (!groupWithin(d, l.groupId, gid)) kept.push_back(l);
        if (kept.empty()) kept.push_back(emptyLayer(d, "Layer 1"));
        d.layers = std::move(kept);
        d.groups.erase(std::remove_if(d.groups.begin(), d.groups.end(),
            [&](const LayerGroup& g) { return groupWithin(d, g.id, gid); }), d.groups.end());
    }
    d.groups.erase(std::remove_if(d.groups.begin(), d.groups.end(),
        [gid](const LayerGroup& g) { return g.id == gid; }), d.groups.end());
    d.artboards.erase(d.artboards.begin() + board);
    d.active = std::clamp(d.active, 0, (int)d.layers.size() - 1);
    d.dirty = true;
    return true;
}

bool moveArtboardOrder(Doc& d, int fromIndex, int toIndex) {
    const int n = (int)d.artboards.size();
    if (fromIndex < 0 || fromIndex >= n || toIndex < 0 || toIndex >= n || fromIndex == toIndex) return false;
    Artboard moved = std::move(d.artboards[fromIndex]);
    d.artboards.erase(d.artboards.begin() + fromIndex);
    d.artboards.insert(d.artboards.begin() + toIndex, std::move(moved));
    // Re-sync group stackIndex ordering so artboard order matches Layers panel order
    for (int i = 0; i < n; ++i) {
        const int gid = d.artboards[i].groupId;
        for (LayerGroup& g : d.groups) if (g.id == gid) g.stackIndex = std::min((int)d.layers.size(), i);
    }
    d.dirty = true;
    return true;
}

// Compute tight content bounds of one layer in document coordinates (matches MenuLayer::layerContentBounds)
static Rect docLayerBounds(const Doc& d, const Layer& l) {
    if (l.isShape() && l.shape.kind != SHAPE_PATH) {
        const int x0 = (int)std::floor(std::min(l.shape.x0, l.shape.x1));
        const int y0 = (int)std::floor(std::min(l.shape.y0, l.shape.y1));
        const int x1 = (int)std::ceil(std::max(l.shape.x0, l.shape.x1));
        const int y1 = (int)std::ceil(std::max(l.shape.y0, l.shape.y1));
        if (x1 > x0 && y1 > y0) return {x0, y0, x1, y1};
    }
    int x0 = l.img.w, y0 = l.img.h, x1 = -1, y1 = -1;
    for (int y = 0; y < l.img.h; ++y) {
        for (int x = 0; x < l.img.w; ++x) {
            uint8_t a = l.img.at(x, y)[3];
            if (l.hasMask && l.maskOn && l.mask.size() == (size_t)l.img.w * l.img.h)
                a = (uint8_t)((a * l.mask[(size_t)y * l.img.w + x] + 127) / 255);
            if (a > 0) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
        }
    }
    if (x1 < x0 || y1 < y0) {
        if (l.isFill() && l.hasVectorMask) return {0, 0, d.w, d.h};
        return {0, 0, 0, 0};
    }
    return {l.x + x0, l.y + y0, l.x + x1 + 1, l.y + y1 + 1};
}

// after artboard_cmds.rs artboard_from_group
int artboardFromGroup(Doc& d, int groupId, int background, const float customRgb[3], const std::string& preset) {
    if (!groupId || background < 0 || background >= ARTBOARD_BACKGROUND_COUNT) return -1;
    auto git = std::find_if(d.groups.begin(), d.groups.end(), [groupId](const LayerGroup& g) { return g.id == groupId; });
    if (git == d.groups.end() || git->parentId != 0) return -1;   // must be top-level group
    if (artboardByGroupId(d, groupId) >= 0) return -1;            // already an artboard
    Rect u{0, 0, 0, 0};
    int firstIdx = (int)d.layers.size();
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        if (groupWithin(d, d.layers[i].groupId, groupId)) {
            firstIdx = std::min(firstIdx, i);
            const Rect b = docLayerBounds(d, d.layers[i]);
            if (!b.empty()) u = u.empty() ? b : u.unite(b);
        }
    }
    if (u.empty()) u = {0, 0, d.w, d.h};
    int sx = 0, sy = 0;
    if (!fitCanvasToArtboards(d, &u, sx, sy)) return -1;
    u.x0 += sx; u.x1 += sx; u.y0 += sy; u.y1 += sy;
    Artboard a;
    a.rect = u;
    a.name = git->name.empty() ? nextArtboardName(d) : git->name;
    a.background = background;
    a.groupId = groupId;
    a.preset = preset;
    if (background == ARTBOARD_CUSTOM && customRgb) {
        for (int k = 0; k < 3; ++k) a.customColor[k] = std::clamp(customRgb[k], 0.0f, 1.0f);
    }
    git->expanded = true;
    d.artboards.push_back(a);
    const int board = (int)d.artboards.size() - 1;
    // Insert Background shape at the base of the group's layers
    Layer bg = emptyLayer(d, "Background");
    bg.groupId = groupId;
    bg.fill.kind = FILL_SOLID;
    bg.shape.kind = SHAPE_RECT;
    const int insertAt = std::clamp(firstIdx, 0, (int)d.layers.size());
    d.layers.insert(d.layers.begin() + insertAt, std::move(bg));
    for (LayerGroup& g : d.groups) if (g.stackIndex >= insertAt && g.id != groupId) ++g.stackIndex;
    placeArtboardBackground(d, board);
    setArtboardBackground(d, board, background, customRgb);
    setArtboardMask(d, board);
    d.dirty = true;
    return board;
}

// after artboard_cmds.rs from_layers_defaults
void artboardFromLayersDefaults(const Doc& d, const std::vector<int>& layerIndices, std::string& outName, int& outW, int& outH) {
    outName = nextArtboardName(d);
    Rect u{0, 0, 0, 0};
    for (int idx : layerIndices) {
        if (idx < 0 || idx >= (int)d.layers.size()) continue;
        const Rect b = docLayerBounds(d, d.layers[idx]);
        if (!b.empty()) u = u.empty() ? b : u.unite(b);
    }
    if (u.empty()) { outW = d.w; outH = d.h; }
    else { outW = u.x1 - u.x0; outH = u.y1 - u.y0; }
}

// after artboard_cmds.rs artboard_from_layers
int artboardFromLayers(Doc& d, const std::vector<int>& layerIndices, const std::string& name, int width, int height,
                       int background, const float customRgb[3]) {
    if (width < 0 || height < 0 || background < 0 || background >= ARTBOARD_BACKGROUND_COUNT) return -1;
    std::vector<int> sel;
    for (int idx : layerIndices) {
        if (idx < 0 || idx >= (int)d.layers.size()) continue;
        if (artboardOfLayer(d, idx) >= 0) return -1;   // already in an artboard
        if (std::find(sel.begin(), sel.end(), idx) == sel.end()) sel.push_back(idx);
    }
    if (sel.empty()) return -1;
    std::sort(sel.begin(), sel.end());
    Rect u{0, 0, 0, 0};
    for (int idx : sel) {
        const Rect b = docLayerBounds(d, d.layers[idx]);
        if (!b.empty()) u = u.empty() ? b : u.unite(b);
    }
    if (u.empty()) u = {0, 0, d.w, d.h};
    const int bw = width > 0 ? width : (u.x1 - u.x0);
    const int bh = height > 0 ? height : (u.y1 - u.y0);
    const Rect rect{u.x0, u.y0, u.x0 + bw, u.y0 + bh};
    // Collect the layers (keeping their relative order) and remove them before creating the board
    std::vector<Layer> moved;
    moved.reserve(sel.size());
    for (int idx : sel) moved.push_back(d.layers[idx]);
    // Erase from back to front
    for (auto it = sel.rbegin(); it != sel.rend(); ++it) {
        d.layers.erase(d.layers.begin() + *it);
        for (LayerGroup& g : d.groups) if (g.stackIndex > *it) --g.stackIndex;
    }
    const int board = newArtboardEx(d, rect, background, name, "", customRgb, false);
    if (board < 0) return -1;
    const int gid = d.artboards[board].groupId;
    const int shiftX = d.artboards[board].rect.x0 - rect.x0;
    const int shiftY = d.artboards[board].rect.y0 - rect.y0;
    for (Layer& l : moved) {
        l.groupId = gid;
        if (shiftX || shiftY) {
            moveLayerContents(d, l, shiftX, shiftY);
            if (l.isFill()) renderFill(d, l);
        }
        d.layers.push_back(std::move(l));
    }
    d.active = (int)d.layers.size() - 1;
    setArtboardMask(d, board);
    d.dirty = true;
    return board;
}

// after layer_multi_cmds/align.rs Edge::value2 + floor division
static int64_t abEdgeVal2(int edge, const Rect& r) {
    const bool vert = (edge == 0 || edge == 1 || edge == 2);
    const int64_t a = vert ? r.y0 : r.x0, b = vert ? r.y1 : r.x1;
    if (edge == 0 || edge == 3) return 2 * a;
    if (edge == 2 || edge == 5) return 2 * b;
    return a + b;
}
static int64_t abFloorDiv2(int64_t v) { return v >= 0 ? (v / 2) : ((v - 1) / 2); }

// after artboard_tool/bar.rs ALIGN_PANEL + layer_multi_cmds/align.rs align
// edge: 0=Top, 1=VCenter, 2=Bottom, 3=Left, 4=HCenter, 5=Right
int alignArtboards(Doc& d, const std::vector<int>& boards, int edge) {
    if (edge < 0 || edge > 5) return 0;
    std::vector<int> sel;
    for (int b : boards)
        if (b >= 0 && b < (int)d.artboards.size() && std::find(sel.begin(), sel.end(), b) == sel.end()) sel.push_back(b);
    if (sel.empty()) return 0;
    Rect target{0, 0, 0, 0};
    if (sel.size() == 1) {
        // Lone artboard aligns to the canvas (after a_lone_layer_in_an_artboard_aligns_to_the_artboard)
        target = {0, 0, d.w, d.h};
    } else {
        for (int b : sel) target = target.empty() ? d.artboards[b].rect : target.unite(d.artboards[b].rect);
    }
    if (target.empty()) return 0;
    const bool vert = (edge == 0 || edge == 1 || edge == 2);
    const int64_t t2 = abEdgeVal2(edge, target);
    int moved = 0;
    for (int b : sel) {
        const Rect cur = d.artboards[b].rect;
        const int delta = (int)abFloorDiv2(t2 - abEdgeVal2(edge, cur));
        if (delta == 0) continue;
        const int dx = vert ? 0 : delta, dy = vert ? delta : 0;
        const Rect next{cur.x0 + dx, cur.y0 + dy, cur.x1 + dx, cur.y1 + dy};
        if (setArtboardRect(d, b, next, true)) ++moved;
    }
    return moved;
}

// Distribute artboards with equal gaps between them (3+ boards)
int distributeArtboards(Doc& d, const std::vector<int>& boards, bool vertical) {
    std::vector<int> sel;
    for (int b : boards)
        if (b >= 0 && b < (int)d.artboards.size() && std::find(sel.begin(), sel.end(), b) == sel.end()) sel.push_back(b);
    if (sel.size() < 3) return 0;
    auto lo = [&](const Rect& r) -> int64_t { return vertical ? r.y0 : r.x0; };
    auto hi = [&](const Rect& r) -> int64_t { return vertical ? r.y1 : r.x1; };
    std::sort(sel.begin(), sel.end(), [&](int a, int b) {
        const Rect& ra = d.artboards[a].rect, &rb = d.artboards[b].rect;
        const int64_t ca = lo(ra) + hi(ra), cb = lo(rb) + hi(rb);
        return ca != cb ? ca < cb : lo(ra) < lo(rb);
    });
    const int64_t span = hi(d.artboards[sel.back()].rect) - lo(d.artboards[sel.front()].rect);
    int64_t total = 0;
    for (int b : sel) total += hi(d.artboards[b].rect) - lo(d.artboards[b].rect);
    const double gap = (double)(span - total) / (double)(sel.size() - 1);
    double cursor = (double)lo(d.artboards[sel.front()].rect);
    int moved = 0;
    for (int b : sel) {
        const Rect cur = d.artboards[b].rect;
        const int64_t want = (int64_t)std::llround(cursor);
        const int delta = (int)(want - lo(cur));
        cursor += (double)(hi(cur) - lo(cur)) + gap;
        if (delta == 0) continue;
        const int dx = vertical ? 0 : delta, dy = vertical ? delta : 0;
        if (setArtboardRect(d, b, {cur.x0 + dx, cur.y0 + dy, cur.x1 + dx, cur.y1 + dy}, true)) ++moved;
    }
    return moved;
}

// Rearrange all artboards into a neat grid/row/column layout with spacing, moving contents with each board
bool rearrangeArtboards(Doc& d, int layout, int columns, int spacing) {
    const int n = (int)d.artboards.size();
    if (n == 0) return false;
    const int gap = std::max(0, spacing);
    int cols = std::max(1, columns);
    if (layout == AB_LAYOUT_ROW) cols = n;
    else if (layout == AB_LAYOUT_COL) cols = 1;
    std::vector<Rect> targets(n);
    if (layout == AB_LAYOUT_GRID_COL) {
        const int rows = std::max(1, (n + cols - 1) / cols);
        std::vector<int> colW(cols, 0), rowH(rows, 0);
        for (int i = 0; i < n; ++i) {
            const int c = i / rows, r = i % rows;
            const Rect& b = d.artboards[i].rect;
            colW[c] = std::max(colW[c], b.x1 - b.x0);
            rowH[r] = std::max(rowH[r], b.y1 - b.y0);
        }
        std::vector<int> colX(cols, 0), rowY(rows, 0);
        for (int c = 1; c < cols; ++c) colX[c] = colX[c - 1] + colW[c - 1] + gap;
        for (int r = 1; r < rows; ++r) rowY[r] = rowY[r - 1] + rowH[r - 1] + gap;
        for (int i = 0; i < n; ++i) {
            const int c = i / rows, r = i % rows;
            const Rect& b = d.artboards[i].rect;
            targets[i] = {colX[c], rowY[r], colX[c] + (b.x1 - b.x0), rowY[r] + (b.y1 - b.y0)};
        }
    } else {
        const int rows = (n + cols - 1) / cols;
        std::vector<int> colW(cols, 0), rowH(rows, 0);
        for (int i = 0; i < n; ++i) {
            const int r = i / cols, c = i % cols;
            const Rect& b = d.artboards[i].rect;
            colW[c] = std::max(colW[c], b.x1 - b.x0);
            rowH[r] = std::max(rowH[r], b.y1 - b.y0);
        }
        std::vector<int> colX(cols, 0), rowY(rows, 0);
        for (int c = 1; c < cols; ++c) colX[c] = colX[c - 1] + colW[c - 1] + gap;
        for (int r = 1; r < rows; ++r) rowY[r] = rowY[r - 1] + rowH[r - 1] + gap;
        for (int i = 0; i < n; ++i) {
            const int r = i / cols, c = i % cols;
            const Rect& b = d.artboards[i].rect;
            targets[i] = {colX[c], rowY[r], colX[c] + (b.x1 - b.x0), rowY[r] + (b.y1 - b.y0)};
        }
    }
    int maxX = 1, maxY = 1;
    for (const Rect& r : targets) { maxX = std::max(maxX, r.x1); maxY = std::max(maxY, r.y1); }
    if (maxX > ARTBOARD_MAX_SIDE || maxY > ARTBOARD_MAX_SIDE) return false;
    for (int i = 0; i < n; ++i) {
        if (!setArtboardRect(d, i, targets[i], true)) return false;
    }
    return true;
}

// Effective preventAutoNest lock (on layer or any ancestor group)
static bool effectivePreventAutoNest(const Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    if (d.layers[layerIdx].preventAutoNest || d.layers[layerIdx].locked) return true;
    int gid = d.layers[layerIdx].groupId;
    for (int guard = 0; gid && guard < 10000; ++guard) {
        auto g = std::find_if(d.groups.begin(), d.groups.end(), [gid](const LayerGroup& x) { return x.id == gid; });
        if (g == d.groups.end()) break;
        if (g->preventAutoNest || g->locked) return true;
        gid = g->parentId;
    }
    return false;
}

// after PhotoCraft (crates/engine/src/layer_place.rs centre): Euclidean floor division of (a + b) / 2
static std::pair<int, int> artboardCentre(const Rect& r) {
    return {(int)abFloorDiv2((int64_t)r.x0 + r.x1), (int)abFloorDiv2((int64_t)r.y0 + r.y1)};
}

// after PhotoCraft (crates/engine/src/cmd/layer_multi_cmds/moves.rs auto_nest)
std::vector<int> autoNestLayersToArtboards(Doc& d, const std::vector<int>& layerIndices) {
    std::vector<int> nested;
    if (d.artboards.empty() || layerIndices.empty()) return nested;
    auto boardUnder = [&](const Rect& bounds) -> int {
        const auto [cx, cy] = artboardCentre(bounds);
        for (int i = (int)d.artboards.size() - 1; i >= 0; --i) {
            const Rect& r = d.artboards[i].rect;
            if (cx >= r.x0 && cx < r.x1 && cy >= r.y0 && cy < r.y1) return i;
        }
        return -1;
    };
    auto boardLocked = [&](int board) -> bool {
        if (board < 0 || board >= (int)d.artboards.size()) return false;
        const int gid = d.artboards[board].groupId;
        auto g = std::find_if(d.groups.begin(), d.groups.end(), [gid](const LayerGroup& x) { return x.id == gid; });
        return g != d.groups.end() && (g->preventAutoNest || g->locked);
    };
    // Collect clipping group members directly above a base layer inside the same parent group
    auto clippedAbove = [&](int baseIdx) -> std::vector<int> {
        std::vector<int> out;
        const int gid = d.layers[baseIdx].groupId;
        for (int j = baseIdx + 1; j < (int)d.layers.size(); ++j) {
            if (d.layers[j].groupId != gid || !d.layers[j].clip) break;
            out.push_back(j);
        }
        return out;
    };
    std::vector<int> processed;
    for (int idx : layerIndices) {
        if (idx < 0 || idx >= (int)d.layers.size()) continue;
        if (std::find(processed.begin(), processed.end(), idx) != processed.end()) continue;
        const Layer& l = d.layers[idx];
        // Skip synthetic artboard Background layers
        const int curBoard = artboardOfLayer(d, idx);
        if (curBoard >= 0 && artboardBackgroundLayer(d, curBoard) == idx) continue;
        // Clipped layer never detaches from its base on its own
        if (l.clip && idx > 0 && d.layers[idx - 1].groupId == l.groupId) continue;
        const Rect b = docLayerBounds(d, l);
        if (b.empty()) continue;
        const int targetBoard = boardUnder(b);
        if (curBoard == targetBoard) continue;
        if (targetBoard >= 0 && boardLocked(targetBoard)) continue;
        std::vector<int> members = {idx};
        if (!l.clip) {
            auto above = clippedAbove(idx);
            members.insert(members.end(), above.begin(), above.end());
        }
        bool anyLocked = false;
        for (int m : members) if (effectivePreventAutoNest(d, m)) { anyLocked = true; break; }
        if (anyLocked) continue;
        const int targetGid = targetBoard >= 0 ? d.artboards[targetBoard].groupId : 0;
        for (int m : members) {
            d.layers[m].groupId = targetGid;
            processed.push_back(m);
            nested.push_back(m);
        }
    }
    if (!nested.empty()) d.dirty = true;
    return nested;
}

// after PhotoCraft (crates/engine/src/cmd/layer_multi_cmds/moves.rs board_offsets)
bool reparentLayerKeepRelative(Doc& d, int layerIndex, int targetGroupId, bool keepRelativePosition) {
    if (layerIndex < 0 || layerIndex >= (int)d.layers.size()) return false;
    const int srcBoard = artboardOfLayer(d, layerIndex);
    int dstBoard = -1;
    if (targetGroupId != 0) {
        for (int i = 0; i < (int)d.artboards.size(); ++i)
            if (groupWithin(d, targetGroupId, d.artboards[i].groupId)) { dstBoard = i; break; }
    }
    const bool lockedBefore = d.layers[layerIndex].locked || groupLocked(d, d.layers[layerIndex].groupId);
    d.layers[layerIndex].groupId = targetGroupId;
    if (keepRelativePosition && !lockedBefore && srcBoard >= 0 && dstBoard >= 0 && srcBoard != dstBoard) {
        const bool lockedAfter = groupLocked(d, targetGroupId);
        if (!lockedAfter) {
            const int dx = d.artboards[dstBoard].rect.x0 - d.artboards[srcBoard].rect.x0;
            const int dy = d.artboards[dstBoard].rect.y0 - d.artboards[srcBoard].rect.y0;
            if (dx || dy) {
                moveLayerContents(d, d.layers[layerIndex], dx, dy);
                if (d.layers[layerIndex].isFill()) renderFill(d, d.layers[layerIndex]);
            }
        }
    }
    d.dirty = true;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/artboard_cmds.rs clear_artboard_guides)
int clearSelectedArtboardGuides(Doc& d, int board) {
    if (board < 0 || board >= (int)d.artboards.size()) return 0;
    const Rect r = d.artboards[board].rect;
    const int before = (int)d.guides.size();
    d.guides.erase(std::remove_if(d.guides.begin(), d.guides.end(), [&](const DocGuide& g) {
        if (g.vertical) return g.pos > (float)r.x0 && g.pos < (float)r.x1;
        return g.pos > (float)r.y0 && g.pos < (float)r.y1;
    }), d.guides.end());
    const int cleared = before - (int)d.guides.size();
    if (cleared > 0) d.dirty = true;
    return cleared;
}

// Shrinkwrap canvas tightly to the union of all artboards (shifting origin to 0,0)
bool shrinkwrapCanvasToArtboards(Doc& d) {
    if (d.artboards.empty()) return false;
    Rect u = d.artboards[0].rect;
    for (size_t i = 1; i < d.artboards.size(); ++i) u = u.unite(d.artboards[i].rect);
    if (u.empty()) return false;
    const int nw = u.x1 - u.x0, nh = u.y1 - u.y0;
    if (nw <= 0 || nh <= 0 || nw > ARTBOARD_MAX_SIDE || nh > ARTBOARD_MAX_SIDE) return false;
    const int dx = -u.x0, dy = -u.y0;
    const int ow = d.w, oh = d.h;
    auto cropMask = [&](const std::vector<uint8_t>& m, uint8_t fill) {
        std::vector<uint8_t> out((size_t)nw * nh, fill);
        for (int y = 0; y < nh; ++y) {
            const int sy = y - dy;
            if (sy < 0 || sy >= oh) continue;
            for (int x = 0; x < nw; ++x) {
                const int sx = x - dx;
                if (sx >= 0 && sx < ow) out[(size_t)y * nw + x] = m[(size_t)sy * ow + sx];
            }
        }
        return out;
    };
    d.w = nw; d.h = nh;
    for (Layer& l : d.layers) {
        moveLayerContents(d, l, dx, dy);
        if (l.isFill()) {
            if (l.hasMask && l.mask.size() == (size_t)ow * oh) l.mask = cropMask(l.mask, 255);
            renderFill(d, l);
        }
    }
    if (d.sel.size() == (size_t)ow * oh) d.sel = cropMask(d.sel, 0);
    auto shiftR = [&](Rect& r) { r.x0 += dx; r.x1 += dx; r.y0 += dy; r.y1 += dy; };
    for (Artboard& a : d.artboards) shiftR(a.rect);
    for (Slice& s : d.slices) shiftR(s.rect);
    for (auto* marks : {&d.samplers, &d.counts, &d.notes}) for (Doc::Mark& m : *marks) { m.x += dx; m.y += dy; }
    for (DocGuide& g : d.guides) g.pos += (float)(g.vertical ? dx : dy);
    if (d.hasRuler) { d.ruler[0] += dx; d.ruler[1] += dy; d.ruler[2] += dx; d.ruler[3] += dy; }
    for (auto& sp : d.workPath) for (auto& k : sp.knots) { k.ax += dx; k.ix += dx; k.ox += dx; k.ay += dy; k.iy += dy; k.oy += dy; }
    for (auto& np : d.paths) for (auto& sp : np.path) for (auto& k : sp.knots) { k.ax += dx; k.ix += dx; k.ox += dx; k.ay += dy; k.iy += dy; k.oy += dy; }
    for (int i = 0; i < (int)d.artboards.size(); ++i) {
        placeArtboardBackground(d, i);
        setArtboardMask(d, i);
    }
    d.dirty = true;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/artboard_cmds.rs artboard_document):
// one artboard as its own document, shifted to the origin with its layers, guides, paths, notes, slices, counts
bool makeArtboardDocument(const Doc& d, int board, Doc& out) {
    if (board < 0 || board >= (int)d.artboards.size()) return false;
    const Artboard& ab = d.artboards[board];
    if (ab.rect.empty()) return false;
    const int bw = ab.rect.x1 - ab.rect.x0, bh = ab.rect.y1 - ab.rect.y0;
    const int dx = -ab.rect.x0, dy = -ab.rect.y0;
    out = Doc{};
    out.w = bw; out.h = bh;
    out.dpi = d.dpi;
    out.colorMode = d.colorMode;
    out.bitDepth = d.bitDepth;
    out.fileInfo = d.fileInfo;
    out.light = d.light;
    out.path = ab.name;
    // Copy groups inside this artboard
    for (const LayerGroup& g : d.groups) {
        if (groupWithin(d, g.id, ab.groupId)) {
            LayerGroup cg = g;
            if (cg.id == ab.groupId) { cg.visible = true; cg.parentId = 0; }
            cg.mask.clear(); cg.hasMask = false;
            out.groups.push_back(std::move(cg));
        }
    }
    Artboard cab = ab;
    cab.rect = {0, 0, bw, bh};
    out.artboards.push_back(cab);
    // Copy layers inside this artboard, shifted to (0, 0)
    for (const Layer& l : d.layers) {
        if (!groupWithin(d, l.groupId, ab.groupId)) continue;
        Layer cl = l;
        if (cl.isFill()) {
            // Re-render fill/shape/text at shifted coordinates on the new canvas size
            if (cl.isShape()) cl.shape.move((float)(dx + cl.x), (float)(dy + cl.y));
            if (cl.isText()) { cl.text.x += (float)(dx + cl.x); cl.text.y += (float)(dy + cl.y); }
            cl.x = 0; cl.y = 0;
            if (cl.hasMask && cl.mask.size() == (size_t)d.w * d.h) {
                std::vector<uint8_t> m((size_t)bw * bh, 0);
                for (int y = 0; y < bh; ++y) {
                    const int sy = y - dy;
                    if (sy < 0 || sy >= d.h) continue;
                    for (int x = 0; x < bw; ++x) {
                        const int sx = x - dx;
                        if (sx >= 0 && sx < d.w) m[(size_t)y * bw + x] = cl.mask[(size_t)sy * d.w + sx];
                    }
                }
                cl.mask = std::move(m);
            }
            cl.img = Image(bw, bh);
            renderFill(out, cl);
        } else {
            moveLayerContents(out, cl, dx, dy);
        }
        out.layers.push_back(std::move(cl));
    }
    if (out.layers.empty()) out.layers.push_back(emptyLayer(out, "Layer 1"));
    out.active = (int)out.layers.size() - 1;
    setArtboardMask(out, 0);
    // Shift paths, notes, slices, counts, guides (only guides strictly inside board)
    out.workPath = d.workPath;
    for (auto& sp : out.workPath) for (auto& k : sp.knots) { k.ax += dx; k.ix += dx; k.ox += dx; k.ay += dy; k.iy += dy; k.oy += dy; }
    out.paths = d.paths;
    for (auto& np : out.paths) for (auto& sp : np.path) for (auto& k : sp.knots) { k.ax += dx; k.ix += dx; k.ox += dx; k.ay += dy; k.iy += dy; k.oy += dy; }
    out.notes = d.notes;
    for (auto& m : out.notes) { m.x += dx; m.y += dy; }
    out.counts = d.counts;
    for (auto& m : out.counts) { m.x += dx; m.y += dy; }
    out.slices = d.slices;
    for (auto& s : out.slices) { s.rect.x0 += dx; s.rect.x1 += dx; s.rect.y0 += dy; s.rect.y1 += dy; }
    for (const DocGuide& g : d.guides) {
        const float pos = g.pos + (float)(g.vertical ? dx : dy);
        const float lim = (float)(g.vertical ? bw : bh);
        if (pos > 0.0f && pos < lim) out.guides.push_back({g.vertical, pos});
    }
    out.dirty = true;
    return true;
}

// ---- fill layers
const char* gradStyleName(int s) {
    static const char* N[GRAD_COUNT] = {"Linear", "Radial", "Angle", "Reflected", "Diamond"};
    return s >= 0 && s < GRAD_COUNT ? N[s] : "?";
}
std::string Fill::save() const {
    char b[256];
    snprintf(b, sizeof b, "fill1 %d %g %g %g %g %g %g %d %g %g %d", kind, colour[0], colour[1], colour[2], colour2[0], colour2[1], colour2[2],
             style, angle, scale, reverse ? 1 : 0);
    std::string out(b);
    if (kind == FILL_PATTERN) {
        char pbuf[128];
        snprintf(pbuf, sizeof pbuf, " |pat| %g %g %d ", phase[0], phase[1], link ? 1 : 0);
        out += pbuf;
        out += pattern;
    }
    return out;
}
bool Fill::load(const std::string& blob) {
    int k = 0, st = 0, rv = 0;
    if (sscanf(blob.c_str(), "fill1 %d %f %f %f %f %f %f %d %f %f %d", &k, &colour[0], &colour[1], &colour[2], &colour2[0], &colour2[1], &colour2[2],
               &st, &angle, &scale, &rv) != 11) return false;
    kind = k; style = std::clamp(st, 0, GRAD_COUNT - 1); reverse = rv != 0;
    pattern.clear(); phase[0] = phase[1] = 0; link = true;
    const size_t ppos = blob.find(" |pat| ");
    if (ppos != std::string::npos) {
        const char* p = blob.c_str() + ppos + 7;
        float ph0 = 0, ph1 = 0; int lnk = 1; int consumed = 0;
        if (sscanf(p, "%f %f %d %n", &ph0, &ph1, &lnk, &consumed) >= 3) {
            phase[0] = ph0; phase[1] = ph1; link = lnk != 0;
            if (consumed > 0) pattern = p + consumed;
        }
    }
    return true;
}
// where along the gradient a canvas point is (0..1), PhotoCraft's gradient geometry: linear along the angle, radial
// from the centre, angle round it, reflected (linear mirrored about the centre), diamond (the L1 distance)
static float gradT(const Fill& f, float x, float y, float w, float h) {
    const float cx = w / 2, cy = h / 2, a = f.angle * 3.14159265f / 180;
    const float dx = std::cos(a), dy = -std::sin(a);                       // y down on the canvas
    const float half = 0.5f * (std::fabs(dx) * w + std::fabs(dy) * h) * std::max(0.1f, f.scale);   // the canvas's extent along the angle
    const float px = x - cx, py = y - cy;
    float t = 0;
    switch (f.style) {
    case GRAD_RADIAL: t = std::sqrt(px * px + py * py) / half; break;
    case GRAD_ANGLE: { float ang = std::atan2(-py, px) - a; while (ang < 0) ang += 6.2831853f; while (ang >= 6.2831853f) ang -= 6.2831853f; t = ang / 6.2831853f; break; }
    case GRAD_REFLECTED: t = std::fabs(px * dx + py * dy) / half; break;
    case GRAD_DIAMOND: { const float u = px * dx + py * dy, v = -px * dy + py * dx; t = (std::fabs(u) + std::fabs(v)) / half; break; }
    default: t = ((px * dx + py * dy) / half + 1) / 2; break;
    }
    t = std::clamp(t, 0.0f, 1.0f);
    return f.reverse ? 1 - t : t;
}
void renderFill(const Doc& d, Layer& l) {
    if (!l.isFill()) return;
    if (l.isShape() && (l.x || l.y)) l.shape.move((float)l.x, (float)l.y);   // a moved shape: its place is in its settings
    if (l.isText() && (l.x || l.y)) { l.text.x += l.x; l.text.y += l.y; }    // and a moved text
    if (l.img.w != d.w || l.img.h != d.h || l.x || l.y) {   // a fill covers the canvas (its mask moves with it)
        l.img = Image(d.w, d.h);
        if (l.hasMask && l.mask.size() != (size_t)d.w * d.h) l.mask.assign((size_t)d.w * d.h, 255);
        l.x = l.y = 0;
    }
    const Fill& f = l.fill;
    if (f.kind == FILL_PATTERN) {
        // after PhotoCraft (crates/compose/src/pattern.rs): bilinear wrapping tile with scale, angle, phase
        const Image* tile = findFxPattern(f.pattern);
        Image fallback;
        if (!tile) {
            fallback = Image(16, 16);
            for (int ty = 0; ty < 16; ++ty)
                for (int tx = 0; tx < 16; ++tx) {
                    const uint8_t v = ((tx / 8 + ty / 8) & 1) ? 210 : 120;
                    uint8_t* q = fallback.at(tx, ty); q[0] = q[1] = q[2] = v; q[3] = 255;
                }
            tile = &fallback;
        }
        const double inv = (std::isfinite(f.scale) && f.scale > 1e-4f) ? 1.0 / double(f.scale) : 1.0;
        const double rad = double(f.angle) * 3.14159265358979323846 / 180.0;
        const double cs = std::cos(rad), sn = std::sin(rad);
        const int tw = tile->w, th = tile->h;
        for (int y = 0; y < d.h; ++y) {
            uint8_t* p = l.img.at(0, y);
            for (int x = 0; x < d.w; ++x, p += 4) {
                const double dx = (x + 0.5) - double(f.phase[0]);
                const double dy = (y + 0.5) - double(f.phase[1]);
                double u = (dx * cs - dy * sn) * inv;
                double v = (dx * sn + dy * cs) * inv;
                u = u - std::floor(u / tw) * tw;
                v = v - std::floor(v / th) * th;
                const int x0 = ((int)std::floor(u) % tw + tw) % tw;
                const int y0 = ((int)std::floor(v) % th + th) % th;
                const int x1 = (x0 + 1) % tw, y1 = (y0 + 1) % th;
                const double fx = u - std::floor(u), fy = v - std::floor(v);
                const uint8_t* p00 = tile->at(x0, y0);
                const uint8_t* p10 = tile->at(x1, y0);
                const uint8_t* p01 = tile->at(x0, y1);
                const uint8_t* p11 = tile->at(x1, y1);
                for (int k = 0; k < 4; ++k) {
                    const double top = p00[k] + (p10[k] - p00[k]) * fx;
                    const double bot = p01[k] + (p11[k] - p01[k]) * fx;
                    p[k] = (uint8_t)std::clamp((int)std::lround(top + (bot - top) * fy), 0, 255);
                }
            }
        }
    } else {
        for (int y = 0; y < d.h; ++y) {
            uint8_t* p = l.img.at(0, y);
            for (int x = 0; x < d.w; ++x, p += 4) {
                float c[3];
                if (f.kind == FILL_SOLID) for (int k = 0; k < 3; ++k) c[k] = f.colour[k];
                else { const float t = gradT(f, x + 0.5f, y + 0.5f, (float)d.w, (float)d.h); for (int k = 0; k < 3; ++k) c[k] = f.colour[k] + (f.colour2[k] - f.colour[k]) * t; }
                p[0] = to8(c[0]); p[1] = to8(c[1]); p[2] = to8(c[2]); p[3] = 255;
            }
        }
    }
    if (l.isText()) {   // text: the fill only where its letters are
        std::vector<float> tc;
        textCoverage(l.text, d.w, d.h, tc, l.text.box, d.dpi);
        for (size_t i = 0; i < tc.size(); ++i) l.img.px[i * 4 + 3] = to8(tc[i]);
        return;
    }
    if (!l.isShape()) return;
    // a shape: the fill only inside it, the stroke over its outline
    std::vector<float> fc, sc;
    shapeCoverage(l.shape, d.w, d.h, fc, sc);
    const float* st = l.shape.stroke;
    for (int y = 0; y < d.h; ++y) {
        uint8_t* p = l.img.at(0, y);
        for (int x = 0; x < d.w; ++x, p += 4) {
            const size_t i = (size_t)y * d.w + x;
            const float a = fc[i], b = sc.empty() ? 0.0f : sc[i];
            const float out = b + a * (1 - b);   // the stroke over the fill
            if (out <= 0) { p[0] = p[1] = p[2] = p[3] = 0; continue; }
            for (int k = 0; k < 3; ++k) p[k] = to8((st[k] * b + p[k] / 255.0f * a * (1 - b)) / out);
            p[3] = to8(out);
        }
    }
}
std::string textLayerName(const std::string& text) {
    size_t first = text.find_first_not_of(" \t\r\n");
    std::string name;
    if (first != std::string::npos) {
        const size_t end = text.find_first_of("\r\n", first);
        name = text.substr(first, end == std::string::npos ? std::string::npos : end - first);
    }
    if (name.size() > 30) name = name.substr(0, 30);
    return name.empty() ? "Text" : name;
}
void addTextLayer(Doc& d, const Text& t, const Fill& f) {
    const std::string name=textLayerName(t.str);
    Layer l = emptyLayer(d, name.empty() ? "Text" : name);
    l.fill = f; l.text = t; l.hasText = true;
    renderFill(d, l);
    addLayer(d, std::move(l));
    d.editMask = false;
}
void addShapeLayer(Doc& d, const Shape& s, const Fill& f) {
    int n = 1;   // "Rectangle 3": one more than the shapes of its kind already there
    for (const Layer& l : d.layers) if (l.isShape() && l.shape.kind == s.kind) ++n;
    Layer l = emptyLayer(d, std::string(shapeName(s.kind)) + " " + std::to_string(n));
    l.fill = f; l.shape = s;
    renderFill(d, l);
    addLayer(d, std::move(l));
    d.editMask = false;
}
void addFillLayer(Doc& d, const Fill& f) {
    const char* nm = f.kind == FILL_SOLID ? "Color Fill" : (f.kind == FILL_PATTERN ? "Pattern Fill" : "Gradient Fill");
    Layer l = emptyLayer(d, nm);
    l.fill = f;
    renderFill(d, l);
    addLayer(d, std::move(l));
    addMask(d, d.hasSel() ? 2 : 0);
    d.editMask = false;
}
int clipBase(const Doc& d, int i) {
    while (i > 0 && d.layers[i].clip) --i;
    return i;
}

void addAdjustmentLayer(Doc& d, int kind) {
    Layer l = emptyLayer(d, adjName(kind));
    l.adj = Adjustment::make(kind);
    addLayer(d, std::move(l));
    addMask(d, d.hasSel() ? 2 : 0);
    d.editMask = false;
}

void expandToCanvas(Doc& d, Layer& l) {
    const int x0 = std::min(0, l.x), y0 = std::min(0, l.y);
    const int x1 = std::max(d.w, l.x + l.img.w), y1 = std::max(d.h, l.y + l.img.h);
    if (x0 == l.x && y0 == l.y && x1 - x0 == l.img.w && y1 - y0 == l.img.h) return;
    Image n(x1 - x0, y1 - y0);
    std::vector<uint8_t> m;
    if (l.hasMask) m.assign((size_t)n.w * n.h, 255);
    for (int y = 0; y < l.img.h; ++y) {
        memcpy(n.at(l.x - x0, y + l.y - y0), l.img.at(0, y), (size_t)l.img.w * 4);
        if (l.hasMask) memcpy(&m[(size_t)(y + l.y - y0) * n.w + (l.x - x0)], &l.mask[(size_t)y * l.img.w], l.img.w);
    }
    l.img = std::move(n);
    l.mask = std::move(m);
    l.x = x0; l.y = y0;
}

// ---- Blend If, after PhotoCraft (crates/doc/src/blend_if.rs BlendRange::weight, crates/compose/src/composite.rs)
float blendIfRangeWeight(const uint8_t r[4], float v) {
    auto ramp = [](float lo, float hi, float x) { return hi <= lo ? (x >= lo ? 1.0f : 0.0f) : std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f); };
    const float lo = ramp(r[0], r[1], v);
    // mirrored for the white point: 1 at or below its low half, 0 above its high half
    const float hi = ramp(255.0f - r[3], 255.0f - r[2], 255.0f - v);
    return lo * hi;
}
// a channel value on Blend If's 0..255 scale: Photoshop compares at 16-bit precision, so a value on a whole level's
// step is exactly that level (which also absorbs compositing's few millionths of drift)
float blendIfLevel(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    const float v = x * 255.0f, level = std::round(v);
    return std::round(x * 32768.0f) == std::round(level * 32768.0f / 255.0f) ? level : v;
}
// Photoshop's Gray: (30 R + 59 G + 11 B) / 100, rounded half down on whole levels
float blendIfGray(float r, float g, float b) {
    const float sum = 30 * r + 59 * g + 11 * b;
    if (r == std::floor(r) && g == std::floor(g) && b == std::floor(b)) return std::floor((sum + 49) / 100);
    return sum / 100;
}
float blendIfWeight(const Layer& l, const float* thisPx, const float* underPx) {
    float k = 1;
    const float* sides[2] = {thisPx, underPx};
    for (int side = 0; side < 2; ++side) {
        const float* p = sides[side];
        if (!p) continue;
        const float v[3] = {blendIfLevel(p[0]), blendIfLevel(p[1]), blendIfLevel(p[2])};
        k *= blendIfRangeWeight(l.blendIf[0][side], blendIfGray(v[0], v[1], v[2]));
        for (int c = 0; c < 3; ++c) k *= blendIfRangeWeight(l.blendIf[c + 1][side], v[c]);
        if (k <= 0) return 0;
    }
    return k;
}
// the layer's Blend If on a finished composite: buf (the backdrop with the layer drawn) mixed back towards before
// (without it) where the ranges hide the layer. "This Layer" is the layer's own colour; an adjustment layer is
// judged by its result at full strength
static void applyBlendIf(const Layer& l, const std::vector<float>& before, std::vector<float>& buf, Rect r) {
    const int rw = r.x1 - r.x0;
    AdjPrepared* prep = l.isAdjust() ? adjPrepare(l.adj) : nullptr;
    for (int y = r.y0; y < r.y1; ++y)
        for (int x = r.x0; x < r.x1; ++x) {
            const size_t i = ((size_t)(y - r.y0) * rw + (x - r.x0)) * 4;
            const float* b = &before[i];
            float* p = &buf[i];
            float own[4];
            const float* thisPx = nullptr;
            if (l.isAdjust()) {
                if (b[3] > 0) { own[0] = b[0]; own[1] = b[1]; own[2] = b[2]; own[3] = 1; adjApply(l.adj, prep, own, x, y); thisPx = own; }
            } else {
                const int lx = x - l.x, ly = y - l.y;
                if (lx >= 0 && ly >= 0 && lx < l.img.w && ly < l.img.h) {
                    const uint8_t* q = l.img.at(lx, ly);
                    if (q[3]) { own[0] = q[0] / 255.0f; own[1] = q[1] / 255.0f; own[2] = q[2] / 255.0f; own[3] = q[3] / 255.0f; thisPx = own; }
                }
            }
            const float k = blendIfWeight(l, thisPx, b[3] > 0 ? b : nullptr);
            if (k >= 1) continue;
            const float a = b[3] + (p[3] - b[3]) * k;
            if (a <= 0) { p[0] = p[1] = p[2] = p[3] = 0; continue; }
            for (int c = 0; c < 3; ++c) p[c] = std::clamp((b[c] * b[3] + (p[c] * p[3] - b[c] * b[3]) * k) / a, 0.0f, 1.0f);
            p[3] = a;
        }
    if (prep) adjFree(prep);
}

// one layer onto a float RGBA buffer covering the rect r (row length r.x1 - r.x0)
static void drawLayer(const Layer& l, std::vector<float>& buf, Rect r, int mode, float opacity, const float* cov = nullptr) {
    const int lx0 = std::max(r.x0, l.x), ly0 = std::max(r.y0, l.y);
    const int lx1 = std::min(r.x1, l.x + l.img.w), ly1 = std::min(r.y1, l.y + l.img.h);
    const int rw = r.x1 - r.x0;
    for (int y = ly0; y < ly1; ++y) {
        float* b = &buf[((size_t)(y - r.y0) * rw + (lx0 - r.x0)) * 4];
        const uint8_t* p = l.img.at(lx0 - l.x, y - l.y);
        for (int x = lx0; x < lx1; ++x, b += 4, p += 4) {
            float mk = l.combinedMaskAt(x - l.x, y - l.y, x, y) / 255.0f;
            if (cov) mk *= cov[(size_t)(y - r.y0) * rw + (x - r.x0)];   // clipped: only where its base shows
            if (!p[3] || mk <= 0.0f) continue;
            const float s[4] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f * mk * opacity};
            compositePixel(mode, b, s, x, y);
        }
    }
}

// an adjustment layer over the float buffer: what's below, adjusted, then blended back through the layer's mask and
// opacity with its blend mode; transparency is left as it was
static void drawAdjust(const Layer& l, std::vector<float>& buf, Rect r, int mode, float opacity, const float* cov = nullptr) {
    const int lx0 = std::max(r.x0, l.x), ly0 = std::max(r.y0, l.y);
    const int lx1 = std::min(r.x1, l.x + l.img.w), ly1 = std::min(r.y1, l.y + l.img.h);
    if (lx1 <= lx0 || ly1 <= ly0) return;
    AdjPrepared* prep = adjPrepare(l.adj);
    const int rw = r.x1 - r.x0;
    for (int y = ly0; y < ly1; ++y) {
        float* b = &buf[((size_t)(y - r.y0) * rw + (lx0 - r.x0)) * 4];
        for (int x = lx0; x < lx1; ++x, b += 4) {
            float mk = l.combinedMaskAt(x - l.x, y - l.y, x, y) / 255.0f * opacity;
            if (cov) mk *= cov[(size_t)(y - r.y0) * rw + (x - r.x0)];
            if (b[3] <= 0.0f || mk <= 0.0f) continue;
            float c[3] = {b[0], b[1], b[2]};
            adjApply(l.adj, prep, c, x, y);
            const float s[4] = {c[0], c[1], c[2], mk};
            const float a = b[3];
            compositePixel(mode, b, s, x, y);
            b[3] = a;
        }
    }
    adjFree(prep);
}

static void compositeFlat(const Doc& d, Image& out, Rect r, bool showMask, bool isolated = false) {
    if (out.w != d.w || out.h != d.h) out = Image(d.w, d.h);
    r = r.clip(d.w, d.h);
    if (r.empty()) return;
    if (showMask && (d.layers[d.active].hasMask || d.layers[d.active].hasVectorMask)) {
        const Layer& l = d.layers[d.active];
        for (int y = r.y0; y < r.y1; ++y)
            for (int x = r.x0; x < r.x1; ++x) {
                const int lx = x - l.x, ly = y - l.y;
                const uint8_t pixel = l.hasMask ? ((lx >= 0 && ly >= 0 && lx < l.img.w && ly < l.img.h) ? l.mask[(size_t)ly * l.img.w + lx] : 0) : 255;
                const uint8_t v = (uint8_t)((pixel * l.vectorMaskAt(x, y) + 127) / 255);
                uint8_t* o = out.at(x, y);
                o[0] = o[1] = o[2] = v; o[3] = 255;
            }
        return;
    }
    const int rw = r.x1 - r.x0;
    std::vector<float> buf((size_t)rw * (r.y1 - r.y0) * 4, 0.0f);
    std::vector<float> cov;   // the current base's coverage (alpha x mask), for the layers clipped to it
    std::vector<float> floor(buf.size(), 0.0f), clipFloor;
    bool baseShown = true;
    for (size_t i = 0; i < d.layers.size(); ++i) {
        const Layer& l = d.layers[i];
        bool startsClipBase = false;
        if (!l.clip) {
            baseShown = l.visible && l.opacity > 0.0f;
            const bool clippedAbove = i + 1 < d.layers.size() && d.layers[i + 1].clip;
            if (clippedAbove && baseShown) {   // where the base shows: its pixels' alpha (an adjustment's: its mask)
                startsClipBase = true;
                cov.assign((size_t)rw * (r.y1 - r.y0), 0.0f);
                const int lx0 = std::max(r.x0, l.x), ly0 = std::max(r.y0, l.y), lx1 = std::min(r.x1, l.x + l.img.w), ly1 = std::min(r.y1, l.y + l.img.h);
                for (int y = ly0; y < ly1; ++y)
                    for (int x = lx0; x < lx1; ++x)
                        cov[(size_t)(y - r.y0) * rw + (x - r.x0)] =
                            (l.isAdjust() ? 1.0f : l.img.at(x - l.x, y - l.y)[3] / 255.0f) * l.combinedMaskAt(x - l.x, y - l.y, x, y) / 255.0f;
            }
        }
        if (!l.visible || l.opacity <= 0.0f) continue;
        if (l.clip && (!baseShown || i == 0)) continue;   // a hidden base hides what's clipped to it
        const float* c = l.clip && i > 0 ? cov.data() : nullptr;
        if (l.knockout != KNOCKOUT_NONE && !l.isAdjust()) {
            const int lx0 = std::max(r.x0, l.x), ly0 = std::max(r.y0, l.y), lx1 = std::min(r.x1, l.x + l.img.w), ly1 = std::min(r.y1, l.y + l.img.h);
            const std::vector<float>& target = l.clip && !clipFloor.empty() ? clipFloor : floor;
            for (int y = ly0; y < ly1; ++y) for (int x = lx0; x < lx1; ++x) {
                const int lx = x - l.x, ly = y - l.y;
                float coverage = l.img.at(lx, ly)[3] / 255.0f * l.combinedMaskAt(lx, ly, x, y) / 255.0f;
                if (c) coverage *= c[(size_t)(y - r.y0) * rw + x - r.x0];
                if (coverage <= 0) continue;
                float* p = &buf[((size_t)(y - r.y0) * rw + x - r.x0) * 4];
                const float* q = &target[((size_t)(y - r.y0) * rw + x - r.x0) * 4];
                const float alpha = p[3] + (q[3] - p[3]) * coverage;
                if (alpha <= 0) { p[0] = p[1] = p[2] = p[3] = 0; continue; }
                for (int k = 0; k < 3; ++k) p[k] = (p[k] * p[3] + (q[k] * q[3] - p[k] * p[3]) * coverage) / alpha;
                p[3] = alpha;
            }
        }
        std::vector<float> beforeBlendIf;
        if (!l.blendIfDefault()) beforeBlendIf = buf;
        if (l.isAdjust()) drawAdjust(l, buf, r, l.blend, l.opacity, c);
        else if (layerHasEffects(l)) drawLayerWithEffects(l, buf, r, d.light, c);   // its layer style (layerfx.cpp)
        else drawLayer(l, buf, r, l.blend, l.opacity * std::clamp(l.fillOpacity, 0.0f, 1.0f), c);
        if (!beforeBlendIf.empty()) applyBlendIf(l, beforeBlendIf, buf, r);
        if (startsClipBase) clipFloor = buf;
        if (i == 0 && !isolated) floor = buf;
    }
    for (int y = r.y0; y < r.y1; ++y) {
        const float* b = &buf[(size_t)(y - r.y0) * rw * 4];
        uint8_t* o = out.at(r.x0, y);
        for (int i = 0; i < rw * 4; ++i) o[i] = to8(b[i]);
    }
}

// after PhotoCraft (crates/compose/src/tests.rs isolated_group_differs_from_pass_through): flatten pass-through stacks and isolate groups with group-level settings.
static void appendTreeLayers(const Doc& source, int parent, std::vector<Layer>& output, Rect r);

bool groupHasStyle(const LayerGroup& g) {
    if (g.fillOpacity < 1.0f) return true;
    for (const auto& ch : g.blendIf) for (const auto& r : ch) if (r[0] || r[1] || r[2] != 255 || r[3] != 255) return true;
    if (!g.effectsOn) return false;
    for (const LayerEffect& e : g.effects) if (e.enabled) return true;
    return false;
}
void groupStyleToLayer(const LayerGroup& g, Layer& l) {
    l.blend = g.blend; l.opacity = g.opacity;
    l.effects = g.effects; l.effectsOn = g.effectsOn; l.fillOpacity = g.fillOpacity;
    l.blendInterior = g.blendInterior; l.transparencyShapes = g.transparencyShapes;
    memcpy(&l.blendIf[0][0][0], &g.blendIf[0][0][0], 32);
}
void layerStyleToGroup(const Layer& l, LayerGroup& g) {
    if (l.blend != g.blend) g.passThrough = false;   // a blend mode picked for it isolates it
    g.blend = l.blend; g.opacity = l.opacity;
    g.effects = l.effects; g.effectsOn = l.effectsOn; g.fillOpacity = std::clamp(l.fillOpacity, 0.0f, 1.0f);
    g.blendInterior = l.blendInterior; g.transparencyShapes = l.transparencyShapes;
    memcpy(&g.blendIf[0][0][0], &l.blendIf[0][0][0], 32);
}

static Layer renderGroupLayer(const Doc& source, const LayerGroup& group, Rect r) {
    Doc children; children.w = source.w; children.h = source.h; children.active = 0; children.light = source.light;
    // a styled group's effects reach past the region drawn (a shadow, a glow): render all of its contents
    const bool styled = groupHasStyle(group);
    const Rect area = styled ? Rect{0, 0, source.w, source.h} : r;
    appendTreeLayers(source, group.id, children.layers, area);
    if (children.layers.empty()) children.layers.push_back(emptyLayer(source, group.name));
    children.layers.front().clip = false;
    Image pixels(source.w, source.h);
    compositeFlat(children, pixels, area, false, true);
    Layer merged; merged.name = group.name; merged.img = std::move(pixels); merged.visible = group.visible;
    groupStyleToLayer(group, merged);
    merged.knockout = group.knockout;
    merged.hasMask = group.hasMask; merged.maskOn = group.maskOn; merged.mask = group.mask;
    return merged;
}

static void appendTreeLayers(const Doc& source, int parent, std::vector<Layer>& output, Rect r) {
    // The tree walk paths make each direct child's sibling index explicit; gather those nodes in order.
    std::vector<LayerTreeEntry> all = layerTreeWalk(source);
    int parentDepth = -1;
    std::vector<int> parentPath;
    if (parent) for (const LayerTreeEntry& e : all) if (e.group && e.id == parent) { parentDepth = e.depth; parentPath = e.path; break; }
    std::vector<const LayerTreeEntry*> direct;
    for (const LayerTreeEntry& entry : all) {
        if (entry.depth != parentDepth + 1 || entry.path.size() != parentPath.size() + 1) continue;
        if (parent && !std::equal(parentPath.begin(), parentPath.end(), entry.path.begin())) continue;
        if (!parent && entry.depth != 0) continue;
        direct.push_back(&entry);
    }
    for (size_t i = 0; i < direct.size(); ++i) {
        const LayerTreeEntry& entry = *direct[i];
        if (!entry.group) { output.push_back(source.layers[entry.layerIndex]); output.back().groupId = 0; continue; }
        auto it = std::find_if(source.groups.begin(), source.groups.end(), [&](const LayerGroup& g) { return g.id == entry.id; });
        if (it == source.groups.end() || !it->visible) continue;
        const bool clipBase = i + 1 < direct.size() && !direct[i + 1]->group && source.layers[direct[i + 1]->layerIndex].clip;
        if (it->passThrough && !clipBase && it->opacity >= 1.0f && !it->hasMask && it->blend == BM_Normal && it->knockout == 0 && !groupHasStyle(*it)) {
            appendTreeLayers(source, it->id, output, r);
        } else {
            output.push_back(renderGroupLayer(source, *it, r));
        }
    }
}

void composite(const Doc& d, Image& out, Rect r, bool showMask) {
    if (out.w != d.w || out.h != d.h) out = Image(d.w, d.h);
    r = r.clip(d.w, d.h);
    if (r.empty()) return;
    if (showMask && d.active >= 0 && d.active < (int)d.layers.size() &&
        (d.layers[d.active].hasMask || d.layers[d.active].hasVectorMask)) {
        const Layer& l = d.layers[d.active];
        for (int y = r.y0; y < r.y1; ++y) for (int x = r.x0; x < r.x1; ++x) {
            const int lx = x - l.x, ly = y - l.y;
            const uint8_t pixel = l.hasMask ? ((lx >= 0 && ly >= 0 && lx < l.img.w && ly < l.img.h) ? l.mask[(size_t)ly * l.img.w + lx] : 0) : 255;
            const uint8_t v = (uint8_t)((pixel * l.vectorMaskAt(x, y) + 127) / 255);
            uint8_t* p = out.at(x, y); p[0] = p[1] = p[2] = v; p[3] = 255;
        }
        return;
    }
    Doc flat; flat.w = d.w; flat.h = d.h; flat.active = 0; flat.light = d.light;
    appendTreeLayers(d, 0, flat.layers, r);
    if (flat.layers.empty()) flat.layers.push_back(emptyLayer(d, "Empty"));
    flat.layers.front().clip = false;
    compositeFlat(flat, out, r, false);
}

// ---- layer comps, after PhotoCraft (crates/doc/src/comps.rs and crates/engine/src/cmd/comps_cmds.rs)
void ensureLayerUids(Doc& d) {
    uint32_t next = 1;
    for (const Layer& l : d.layers) next = std::max(next, l.uid + 1);
    std::vector<uint32_t> seen;
    for (Layer& l : d.layers) {
        if (!l.uid || std::find(seen.begin(), seen.end(), l.uid) != seen.end()) l.uid = next++;   // new, or a copy
        seen.push_back(l.uid);
    }
}
// the top-left of a layer's content (comps.rs position_bounds): its pixels' bounds; none for adjustments and plain fills
static bool compPosition(const Layer& l, int& x, int& y) {
    if (l.isAdjust() || (l.isFill() && !l.isShape() && !l.isText())) return false;
    int x0 = INT32_MAX, y0 = INT32_MAX;
    for (int py = 0; py < l.img.h; ++py)
        for (int px = 0; px < l.img.w; ++px)
            if (l.img.at(px, py)[3]) { x0 = std::min(x0, px); y0 = std::min(y0, py); break; }
    if (x0 == INT32_MAX) return false;
    x = l.x + x0; y = l.y + y0;
    return true;
}
static CompAppearance compAppearanceOf(const Layer& l) { return {l.blend, l.opacity, l.fillOpacity, l.effectsOn, l.effects}; }
static bool sameAppearance(const CompAppearance& a, const CompAppearance& b) {
    if (a.blend != b.blend || a.opacity != b.opacity || a.fillOpacity != b.fillOpacity || a.effectsOn != b.effectsOn || a.effects.size() != b.effects.size()) return false;
    for (size_t i = 0; i < a.effects.size(); ++i) if (a.effects[i].save() != b.effects[i].save()) return false;
    return true;
}
std::vector<CompLayerState> captureCompStates(const Doc& d) {
    std::vector<CompLayerState> out;
    for (const LayerTreeEntry& e : layerTreeWalk(d)) {
        CompLayerState s;
        if (e.group) {
            auto g = std::find_if(d.groups.begin(), d.groups.end(), [&](const LayerGroup& q) { return q.id == e.id; });
            if (g == d.groups.end()) continue;
            s.key = (uint32_t)g->id; s.group = true; s.visible = g->visible;
            for (const Artboard& a : d.artboards) if (a.groupId == g->id) { s.hasPosition = true; s.x = a.rect.x0; s.y = a.rect.y0; }
            s.hasAppearance = true; s.appearance.blend = g->blend; s.appearance.opacity = g->opacity;
        } else {
            const Layer& l = d.layers[e.layerIndex];
            s.key = l.uid; s.visible = l.visible;
            s.hasPosition = compPosition(l, s.x, s.y);
            s.hasAppearance = true; s.appearance = compAppearanceOf(l);
        }
        out.push_back(std::move(s));
    }
    return out;
}
static const CompLayerState* compState(const LayerComp& c, uint32_t key, bool group) {
    for (const CompLayerState& s : c.states) if (s.key == key && s.group == group) return &s;
    return nullptr;
}
// apply_comp: walk order, parents first (a moved artboard carries its children, which are then placed absolutely)
void applyLayerComp(Doc& d, const LayerComp& c, bool all) {
    const bool vis = all || c.applyVisibility, pos = all || c.applyPosition, app = all || c.applyAppearance;
    for (const LayerTreeEntry& e : layerTreeWalk(d)) {
        if (e.group) {
            const CompLayerState* s = compState(c, (uint32_t)e.id, true);
            auto g = std::find_if(d.groups.begin(), d.groups.end(), [&](const LayerGroup& q) { return q.id == e.id; });
            if (!s || g == d.groups.end()) continue;
            if (pos && s->hasPosition)
                for (int b = 0; b < (int)d.artboards.size(); ++b)
                    if (d.artboards[b].groupId == e.id && (d.artboards[b].rect.x0 != s->x || d.artboards[b].rect.y0 != s->y)) {
                        const Rect r = d.artboards[b].rect;
                        setArtboardRect(d, b, {s->x, s->y, s->x + r.x1 - r.x0, s->y + r.y1 - r.y0}, true);
                    }
            g = std::find_if(d.groups.begin(), d.groups.end(), [&](const LayerGroup& q) { return q.id == e.id; });
            if (vis && s->visible >= 0) g->visible = s->visible != 0;
            if (app && s->hasAppearance) { g->blend = s->appearance.blend; g->opacity = s->appearance.opacity; }
            continue;
        }
        Layer& l = d.layers[e.layerIndex];
        const CompLayerState* s = compState(c, l.uid, false);
        if (!s) continue;
        int cx, cy;
        if (pos && s->hasPosition && compPosition(l, cx, cy) && (cx != s->x || cy != s->y)) {
            const int64_t dx = (int64_t)s->x - cx, dy = (int64_t)s->y - cy;
            if (dx >= INT32_MIN && dx <= INT32_MAX && dy >= INT32_MIN && dy <= INT32_MAX) {   // a move that doesn't fit is skipped
                l.x += (int)dx; l.y += (int)dy;
                if (l.isFill()) renderFill(d, l);
            }
        }
        if (vis && s->visible >= 0) l.visible = s->visible != 0;
        if (app && s->hasAppearance) {
            l.blend = s->appearance.blend; l.opacity = s->appearance.opacity; l.fillOpacity = s->appearance.fillOpacity;
            l.effectsOn = s->appearance.effectsOn; l.effects = s->appearance.effects;
        }
    }
    d.dirty = true;
}
uint32_t nextCompId(const Doc& d) {
    uint32_t id = 1;
    for (const LayerComp& c : d.comps) id = std::max(id, c.id + 1);
    while (!id || std::any_of(d.comps.begin(), d.comps.end(), [&](const LayerComp& c) { return c.id == id; })) ++id;
    return id;
}
std::string nextCompName(const Doc& d) {
    for (size_t n = 1;; ++n) {
        const std::string name = "Layer Comp " + std::to_string(n);
        if (std::none_of(d.comps.begin(), d.comps.end(), [&](const LayerComp& c) { return c.name == name; })) return name;
    }
}
int newLayerComp(Doc& d, const std::string& name, bool vis, bool pos, bool app) {
    ensureLayerUids(d);
    LayerComp c;
    c.id = nextCompId(d); c.name = name.empty() ? nextCompName(d) : name;
    c.applyVisibility = vis; c.applyPosition = pos; c.applyAppearance = app;
    c.states = captureCompStates(d);
    d.comps.push_back(std::move(c));
    d.lastAppliedComp = d.comps.back().id;
    d.dirty = true;
    return (int)d.comps.size() - 1;
}
// whether the layout still matches what the last applied comp restores (so cycling comps keeps the first backup)
static bool matchesLastComp(const Doc& d, const std::vector<CompLayerState>& now) {
    auto c = std::find_if(d.comps.begin(), d.comps.end(), [&](const LayerComp& q) { return q.id == d.lastAppliedComp; });
    if (!d.lastAppliedComp || c == d.comps.end() || now.size() != c->states.size()) return false;
    for (const CompLayerState& live : now) {
        const CompLayerState* saved = compState(*c, live.key, live.group);
        if (!saved) return false;
        if (c->applyVisibility && saved->visible >= 0 && saved->visible != live.visible) return false;
        if (c->applyPosition && saved->hasPosition && (!live.hasPosition || saved->x != live.x || saved->y != live.y)) return false;
        if (c->applyAppearance && saved->hasAppearance && !sameAppearance(saved->appearance, live.appearance)) return false;
    }
    return true;
}
bool applyCompById(Doc& d, uint32_t id) {
    auto it = std::find_if(d.comps.begin(), d.comps.end(), [&](const LayerComp& q) { return q.id == id; });
    if (it == d.comps.end()) return false;
    ensureLayerUids(d);
    const LayerComp comp = *it;
    std::vector<CompLayerState> now = captureCompStates(d);
    if (!matchesLastComp(d, now)) {   // an edited layout since: it becomes the Last Document State
        d.lastDocumentState = LayerComp{};
        d.lastDocumentState.name = "Last Document State";
        d.lastDocumentState.states = std::move(now);
        d.hasLastDocumentState = true;
    }
    applyLayerComp(d, comp, false);
    d.lastAppliedComp = id;
    return true;
}
bool stepLayerComp(Doc& d, int delta) {
    if (d.comps.empty()) return false;
    const int n = (int)d.comps.size();
    int cur = -1;
    for (int i = 0; i < n; ++i) if (d.comps[i].id == d.lastAppliedComp) cur = i;
    const int next = cur >= 0 ? ((cur + delta) % n + n) % n : (delta > 0 ? 0 : n - 1);
    return applyCompById(d, d.comps[next].id);
}
bool restoreLastDocumentState(Doc& d) {
    if (!d.hasLastDocumentState) return false;
    applyLayerComp(d, d.lastDocumentState, true);
    d.lastAppliedComp = 0;
    return true;
}
void updateLayerComp(Doc& d, int index, int what) {
    if (index < 0 || index >= (int)d.comps.size()) return;
    ensureLayerUids(d);
    const std::vector<CompLayerState> now = captureCompStates(d);
    LayerComp& c = d.comps[index];
    if (what == 0) { c.states = now; d.dirty = true; return; }
    // one property: refreshed on every live layer, the others kept as recorded
    std::vector<CompLayerState> states;
    for (const CompLayerState& live : now) {
        const CompLayerState* old = compState(c, live.key, live.group);
        CompLayerState s = old ? *old : CompLayerState{};
        s.key = live.key; s.group = live.group;
        if (!old) { s.visible = -1; s.hasPosition = false; s.hasAppearance = false; }
        if (what == 1) s.visible = live.visible;
        else if (what == 2) { s.hasPosition = live.hasPosition; s.x = live.x; s.y = live.y; }
        else { s.hasAppearance = live.hasAppearance; s.appearance = live.appearance; }
        states.push_back(std::move(s));
    }
    c.states = std::move(states);
    d.dirty = true;
}
static bool compKeyLive(const Doc& d, const CompLayerState& s) {
    if (s.group) return std::any_of(d.groups.begin(), d.groups.end(), [&](const LayerGroup& g) { return (uint32_t)g.id == s.key; });
    return std::any_of(d.layers.begin(), d.layers.end(), [&](const Layer& l) { return l.uid == s.key; });
}
int compMissingLayers(const Doc& d, const LayerComp& c) {
    int n = 0;
    for (const CompLayerState& s : c.states) if (!compKeyLive(d, s)) ++n;
    return n;
}
void clearCompWarnings(Doc& d, int index) {
    for (int i = 0; i < (int)d.comps.size(); ++i) {
        if (index >= 0 && i != index) continue;
        auto& st = d.comps[i].states;
        st.erase(std::remove_if(st.begin(), st.end(), [&](const CompLayerState& s) { return !compKeyLive(d, s); }), st.end());
    }
    d.dirty = true;
}

// Render one artboard group and crop its transparent canvas to the board bounds.
bool renderArtboard(const Doc& d, int groupId, Image& out) {
    auto board = std::find_if(d.artboards.begin(), d.artboards.end(), [groupId](const Artboard& a) { return a.groupId == groupId; });
    if (board == d.artboards.end() || board->rect.empty()) return false;
    // after PhotoCraft (crates/doc/src/comps.rs artboard rendering): flatten the board subtree in stack order;
    // nested groups and their own blend/mask settings stay inside the board composite.
    Doc content; content.w = d.w; content.h = d.h; content.active = 0; content.light = d.light;
    appendTreeLayers(d, groupId, content.layers, board->rect);
    if (content.layers.empty()) return false;
    content.layers.front().clip = false;
    Image canvas;
    compositeFlat(content, canvas, board->rect.clip(d.w, d.h), false);
    const Rect rect = board->rect;
    out = Image(rect.x1 - rect.x0, rect.y1 - rect.y0);
    for (int y = 0; y < out.h; ++y) for (int x = 0; x < out.w; ++x) {
        const int cx = rect.x0 + x, cy = rect.y0 + y;
        if (cx >= 0 && cy >= 0 && cx < d.w && cy < d.h) memcpy(out.at(x, y), canvas.at(cx, cy), 4);
    }
    return true;
}

// after PhotoCraft (Layer > Rasterize > Layer Style): the layer with its effects and Fill rendered over nothing, as its
// pixels; its opacity and blend mode stay as they were
void rasterizeLayerStyle(const Doc& d, Layer& l) {
    if (!layerHasEffects(l) && l.fillOpacity >= 1) return;
    const Rect r{0, 0, d.w, d.h};
    std::vector<float> buf((size_t)d.w * d.h * 4, 0.0f);
    Layer src = l;
    src.opacity = 1; src.blend = BM_Normal;
    if (layerHasEffects(src)) drawLayerWithEffects(src, buf, r, d.light, nullptr);
    else {   // only Fill below 100 %
        for (int y = 0; y < l.img.h; ++y) for (int x = 0; x < l.img.w; ++x) {
            const int cx = x + l.x, cy = y + l.y;
            if (cx < 0 || cy < 0 || cx >= d.w || cy >= d.h) continue;
            const uint8_t* p = l.img.at(x, y);
            float* b = &buf[((size_t)cy * d.w + cx) * 4];
            b[0] = p[0] / 255.0f; b[1] = p[1] / 255.0f; b[2] = p[2] / 255.0f;
            b[3] = p[3] / 255.0f * l.combinedMaskAt(x, y, x + l.x, y + l.y) / 255.0f *
                   std::clamp(l.fillOpacity, 0.0f, 1.0f);
        }
    }
    Image out(d.w, d.h);
    for (size_t i = 0; i < buf.size(); ++i) out.px[i] = to8(buf[i]);
    l.img = std::move(out); l.x = l.y = 0;
    l.hasMask = false; l.mask.clear();
    l.hasVectorMask = false; l.vectorMaskPath.clear(); l.vectorMaskRaster.clear();
    l.vectorMaskWidth = l.vectorMaskHeight = 0;
    l.effects.clear(); l.effectsOn = true; l.fillOpacity = 1; l.blendInterior = false;
    l.fill = Fill(); l.shape = Shape(); l.hasText = false;
}

// merge layer `top` into `bottom` (both canvas-covering), keeping bottom's blend; a layer style is baked in first
static void mergeInto(Doc& d, Layer& bottom, const Layer& topIn) {
    Layer baked;
    const bool bake = layerHasEffects(topIn) || topIn.fillOpacity < 1;
    if (bake) { baked = topIn; rasterizeLayerStyle(d, baked); }
    const Layer& top = bake ? baked : topIn;
    expandToCanvas(d, bottom);
    if (top.isAdjust()) {
        AdjPrepared* prep = adjPrepare(top.adj);
        for (int y = 0; y < bottom.img.h; ++y)
            for (int x = 0; x < bottom.img.w; ++x) {
                const int cx = x + bottom.x, cy = y + bottom.y, tx = cx - top.x, ty = cy - top.y;
                if (tx < 0 || ty < 0 || tx >= top.img.w || ty >= top.img.h) continue;
                uint8_t* q = bottom.img.at(x, y);
                if (!q[3]) continue;
                const float mk = top.combinedMaskAt(tx, ty, cx, cy) / 255.0f * top.opacity *
                                 (bottom.hasMask && bottom.maskOn ? bottom.mask[(size_t)y * bottom.img.w + x] / 255.0f : 1.0f) *
                                 bottom.vectorMaskAt(cx, cy) / 255.0f;
                if (mk <= 0) continue;
                float b[4] = {q[0] / 255.0f, q[1] / 255.0f, q[2] / 255.0f, 1.0f};
                float c[3] = {b[0], b[1], b[2]};
                adjApply(top.adj, prep, c, cx, cy);
                const float s[4] = {c[0], c[1], c[2], mk};
                compositePixel(top.blend, b, s, cx, cy);
                for (int i = 0; i < 3; ++i) q[i] = to8(b[i]);
            }
        adjFree(prep);
        return;
    }
    if (bottom.hasVectorMask) rasterizeVectorMask(bottom);
    if (bottom.hasMask) { // bake the bottom's mask first, so what you see is what you get
        for (size_t i = 0; i < bottom.mask.size(); ++i) bottom.img.px[i * 4 + 3] = (uint8_t)(bottom.img.px[i * 4 + 3] * bottom.mask[i] / 255);
        bottom.hasMask = false; bottom.mask.clear();
    }
    const int W = bottom.img.w, H = bottom.img.h;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int cx = x + bottom.x, cy = y + bottom.y;
            const int tx = cx - top.x, ty = cy - top.y;
            if (tx < 0 || ty < 0 || tx >= top.img.w || ty >= top.img.h) continue;
            const uint8_t* p = top.img.at(tx, ty);
            if (!p[3]) continue;
            uint8_t* q = bottom.img.at(x, y);
            float b[4] = {q[0] / 255.0f, q[1] / 255.0f, q[2] / 255.0f, q[3] / 255.0f * bottom.opacity};
            const float s[4] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f,
                                p[3] / 255.0f * top.combinedMaskAt(tx, ty, cx, cy) / 255.0f * top.opacity};
            compositePixel(top.blend, b, s, cx, cy);
            float a = bottom.opacity > 0 ? std::min(1.0f, b[3] / bottom.opacity) : b[3];
            if (top.clip) a = q[3] / 255.0f;   // clipped: it only ever showed where the base did
            for (int i = 0; i < 3; ++i) q[i] = to8(b[i]);
            q[3] = to8(a);
        }
}

void mergeDown(Doc& d) {
    if (d.active == 0 || d.layers[d.active - 1].isAdjust()) return;   // (Photoshop won't merge onto an adjustment layer either)
    if (d.layers[d.active].groupId != d.layers[d.active - 1].groupId) return;
    Layer top = d.layers[d.active];
    mergeInto(d, d.layers[d.active - 1], top);
    d.layers.erase(d.layers.begin() + d.active);
    d.active--;
    d.editMask = false;
    d.dirty = true;
}

void mergeVisible(Doc& d) {
    Layer m = emptyLayer(d, "Merged");
    {   // what you see, composited (clipping masks, adjustments and all)
        Doc vis = d;
        vis.layers.clear();
        for (const Layer& l : d.layers) if (l.visible) vis.layers.push_back(l);
        if (!vis.layers.empty()) { vis.layers[0].clip = false; composite(vis, m.img, {0, 0, d.w, d.h}, false); }
    }
    std::vector<Layer> keep;
    for (Layer& l : d.layers) if (!l.visible) { l.groupId = 0; keep.push_back(std::move(l)); }
    keep.push_back(std::move(m));
    d.layers = std::move(keep);
    d.groups.clear();
    d.active = (int)d.layers.size() - 1;
    d.editMask = false;
    d.dirty = true;
}

void flatten(Doc& d) {
    Image out;
    composite(d, out, {0, 0, d.w, d.h}, false);
    Layer l;
    l.name = "Background";
    l.img = std::move(out);
    d.layers.clear();
    d.layers.push_back(std::move(l));
    d.groups.clear();
    d.active = 0;
    d.editMask = false;
    d.dirty = true;
}

// ---- masks
void addMask(Doc& d, int how) {
    Layer& l = d.cur();
    l.hasMask = true; l.maskOn = true;
    l.mask.assign((size_t)l.img.w * l.img.h, how == 1 ? 0 : 255);
    if (how == 2 && d.hasSel())
        for (int y = 0; y < l.img.h; ++y)
            for (int x = 0; x < l.img.w; ++x) {
                const int cx = x + l.x, cy = y + l.y;
                l.mask[(size_t)y * l.img.w + x] = (cx >= 0 && cy >= 0 && cx < d.w && cy < d.h) ? d.sel[(size_t)cy * d.w + cx] : 0;
            }
    d.editMask = true;
    d.dirty = true;
}
void deleteMask(Doc& d) { Layer& l = d.cur(); l.hasMask = false; l.mask.clear(); d.editMask = false; d.dirty = true; }
void applyMask(Doc& d) {
    Layer& l = d.cur();
    if (!l.hasMask) return;
    for (size_t i = 0; i < l.mask.size(); ++i) l.img.px[i * 4 + 3] = (uint8_t)(l.img.px[i * 4 + 3] * l.mask[i] / 255);
    deleteMask(d);
}
void invertMask(Doc& d) { Layer& l = d.cur(); if (!l.hasMask) return; for (auto& v : l.mask) v = 255 - v; d.dirty = true; }
void selectionFromMask(Doc& d) {
    const Layer& l = d.cur();
    d.sel.assign((size_t)d.w * d.h, 0);
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x) {
            const int lx = x - l.x, ly = y - l.y;
            if (lx < 0 || ly < 0 || lx >= l.img.w || ly >= l.img.h) continue;
            d.sel[(size_t)y * d.w + x] = l.hasMask ? l.mask[(size_t)ly * l.img.w + lx] : l.img.at(lx, ly)[3];
        }
}

// ---- files
static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static bool endsWith(const std::string& s, const std::string& e) { return s.size() >= e.size() && lower(s.substr(s.size() - e.size())) == e; }

bool loadImage(const std::string& path, Image& out, std::string& err) {
    if (endsWith(path, ".psd") || endsWith(path, ".psb")) {
        return Psd::loadPsdFlatImage(path, out, err);
    }
    if (Codecs::isTiffPath(path)) {
        return Codecs::loadTiffFlatImage(path, out, err);
    }
    if (Codecs::isExrPath(path)) {
        return Codecs::loadExrFlatImage(path, out, err);
    }
    if (Codecs::isHdrPath(path)) {
        return Codecs::loadHdrFlatImage(path, out, err);
    }
    if (Codecs::isPnmPath(path)) {
        return Codecs::loadPnmFlatImage(path, out, err);
    }
    if (Codecs::isPcxPath(path)) {
        return Codecs::loadPcxFlatImage(path, out, err);
    }
    if (Codecs::isDdsPath(path)) {
        return Codecs::loadDdsFlatImage(path, out, err);
    }
    if (Codecs::isQoiPath(path)) {
        return Codecs::loadQoiFlatImage(path, out, err);
    }
    int w, h, n;
    FILE* f = openFile(path, "rb");
    if (!f) { err = "Can't open " + path; return false; }
    uint8_t* data = stbi_load_from_file(f, &w, &h, &n, 4);
    fclose(f);
    if (!data) { err = std::string("Can't read the picture: ") + stbi_failure_reason(); return false; }
    out = Image(w, h);
    memcpy(out.px.data(), data, out.px.size());
    stbi_image_free(data);
    return true;
}

static void putU32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((uint8_t)(v >> (8 * i))); }
static void putF(std::vector<uint8_t>& o, float v) { uint32_t u; memcpy(&u, &v, 4); putU32(o, u); }
static void putBytes(std::vector<uint8_t>& o, const uint8_t* p, size_t n) { putU32(o, (uint32_t)n); o.insert(o.end(), p, p + n); }
struct Reader {
    const std::vector<uint8_t>& b; size_t i = 0; bool ok = true;
    uint32_t u32() { if (i + 4 > b.size()) { ok = false; return 0; } uint32_t v = 0; for (int k = 0; k < 4; ++k) v |= (uint32_t)b[i++] << (8 * k); return v; }
    int32_t i32() { return (int32_t)u32(); }
    float f() { uint32_t u = u32(); float v; memcpy(&v, &u, 4); return v; }
    std::vector<uint8_t> bytes() { uint32_t n = u32(); if (!ok || i + n > b.size()) { ok = false; return {}; } std::vector<uint8_t> v(b.begin() + i, b.begin() + i + n); i += n; return v; }
};

// after PhotoCraft (crates/doc/src/vector.rs NamedPath): retain editable anchors and handles.
static void putPath(std::vector<uint8_t>& out, const BezierPath& path) {
    putU32(out, (uint32_t)path.size());
    for (const Subpath& subpath : path) {
        putU32(out, subpath.closed ? 1u : 0u);
        putU32(out, (uint32_t)subpath.op);
        putU32(out, (uint32_t)subpath.knots.size());
        for (const Knot& knot : subpath.knots) {
            putF(out, knot.ax); putF(out, knot.ay);
            putF(out, knot.ix); putF(out, knot.iy);
            putF(out, knot.ox); putF(out, knot.oy);
            putU32(out, knot.smooth ? 1u : 0u);
        }
    }
}

static bool readPath(Reader& r, BezierPath& path) {
    const uint32_t subpaths = r.u32();
    if (!r.ok || subpaths > 100000) { r.ok = false; return false; }
    size_t totalKnots = 0;
    path.clear();
    path.reserve(subpaths);
    for (uint32_t i = 0; i < subpaths && r.ok; ++i) {
        const uint32_t closed = r.u32(), op = r.u32(), knots = r.u32();
        if (closed > 1 || op > PATH_JOIN || knots > 1000000 || totalKnots > 1000000 - knots) { r.ok = false; break; }
        if (!r.ok || knots > (r.b.size() - std::min(r.i, r.b.size())) / 28) { r.ok = false; break; }
        totalKnots += knots;
        Subpath subpath; subpath.closed = closed != 0; subpath.op = (int)op;
        subpath.knots.reserve(knots);
        for (uint32_t j = 0; j < knots && r.ok; ++j) {
            Knot knot;
            knot.ax = r.f(); knot.ay = r.f();
            knot.ix = r.f(); knot.iy = r.f();
            knot.ox = r.f(); knot.oy = r.f();
            const uint32_t smooth = r.u32();
            if (smooth > 1 || !std::isfinite(knot.ax) || !std::isfinite(knot.ay) ||
                !std::isfinite(knot.ix) || !std::isfinite(knot.iy) ||
                !std::isfinite(knot.ox) || !std::isfinite(knot.oy)) { r.ok = false; break; }
            knot.smooth = smooth != 0;
            subpath.knots.push_back(knot);
        }
        if (r.ok) path.push_back(std::move(subpath));
    }
    return r.ok;
}

static bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
static bool writeFile(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) return false;
    f.write((const char*)data.data(), (std::streamsize)data.size());
    return (bool)f;
}

bool openDoc(const std::string& path, Doc& d, std::string& err) {
    if (endsWith(path, ".psd") || endsWith(path, ".psb")) {
        return Psd::loadPsdDoc(path, d, err);
    }
    if (Codecs::isTiffPath(path)) {
        return Codecs::loadTiffDoc(path, d, err);
    }
    if (Codecs::isExrPath(path)) {
        return Codecs::loadExrDoc(path, d, err);
    }
    if (Codecs::isHdrPath(path)) {
        return Codecs::loadHdrDoc(path, d, err);
    }
    if (Codecs::isPnmPath(path)) {
        return Codecs::loadPnmDoc(path, d, err);
    }
    if (Codecs::isPcxPath(path)) {
        return Codecs::loadPcxDoc(path, d, err);
    }
    if (Codecs::isDdsPath(path)) {
        return Codecs::loadDdsDoc(path, d, err);
    }
    if (Codecs::isQoiPath(path)) {
        return Codecs::loadQoiDoc(path, d, err);
    }
    if (endsWith(path, ".chimera") || endsWith(path, ".ltk")) {
        std::vector<uint8_t> b;
        if (!readFile(path, b)) { err = "Can't open " + path; return false; }
        Reader r{b};
        if (b.size() < 4 || memcmp(b.data(), "LTK1", 4)) { err = "Not a Chimera project"; return false; }
        r.i = 4;
        Doc n;
        n.w = r.i32(); n.h = r.i32();
        const int count = r.i32();
        n.active = r.i32();
        for (int k = 0; k < count && r.ok; ++k) {
            Layer l;
            auto name = r.bytes(); l.name.assign(name.begin(), name.end());
            l.x = r.i32(); l.y = r.i32();
            l.opacity = r.f(); l.blend = r.i32();
            const uint32_t flags = r.u32();
            l.visible = flags & 1; l.hasMask = flags & 2; l.maskOn = flags & 4;
            l.label = (flags >> 8) & 15;                 // the colour tag (projects from before it: 0, none)
            auto png = r.bytes();
            int w, h, c;
            uint8_t* px = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &c, 4);
            if (!px) { err = "A layer in the project is damaged"; return false; }
            l.img = Image(w, h); memcpy(l.img.px.data(), px, l.img.px.size()); stbi_image_free(px);
            if (l.hasMask) {
                auto mp = r.bytes();
                uint8_t* m = stbi_load_from_memory(mp.data(), (int)mp.size(), &w, &h, &c, 1);
                if (!m || w != l.img.w || h != l.img.h) { err = "A mask in the project is damaged"; return false; }
                l.mask.assign(m, m + (size_t)w * h); stbi_image_free(m);
            }
            if (flags & (1u << 12)) {   // an adjustment layer's settings
                auto ab = r.bytes();
                if (!l.adj.load(std::string(ab.begin(), ab.end()))) { err = "An adjustment layer in the project is damaged"; return false; }
            }
            l.clip = (flags & (1u << 13)) != 0;
            l.frame = (flags & (1u << 17)) != 0;
            l.knockout = (flags >> 18) & 3;
            if (flags & (1u << 14)) {   // a fill layer's settings
                auto fb = r.bytes();
                if (!l.fill.load(std::string(fb.begin(), fb.end()))) { err = "A fill layer in the project is damaged"; return false; }
            }
            if (flags & (1u << 15)) {   // a shape layer's shape
                auto sb = r.bytes();
                if (!l.shape.load(std::string(sb.begin(), sb.end()))) { err = "A shape layer in the project is damaged"; return false; }
            }
            if (flags & (1u << 16)) {   // a text layer's words and type
                auto tb = r.bytes();
                if (!l.text.load(std::string(tb.begin(), tb.end()))) { err = "A text layer in the project is damaged"; return false; }
                l.hasText = true;
            }
            n.layers.push_back(std::move(l));
        }
        // Newer projects append their user slices after the layer data; older files end here.
        if (r.ok && r.i < b.size()) {
            if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "SLI1", 4)) {
                err = "The project has an unknown extension";
                return false;
            }
            r.i += 4;
            const uint32_t slices = r.u32();
            if (slices > 100000) { err = "The project has too many slices"; return false; }
            for (uint32_t i = 0; i < slices && r.ok; ++i) {
                Slice s;
                s.id = r.i32(); s.rect.x0 = r.i32(); s.rect.y0 = r.i32(); s.rect.x1 = r.i32(); s.rect.y1 = r.i32();
                auto name = r.bytes(); s.name.assign(name.begin(), name.end());
                if (s.rect.empty()) { r.ok = false; break; }
                n.slices.push_back(std::move(s));
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "ART1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                const uint32_t boards = r.u32();
                if (boards > 100000) { err = "The project has too many artboards"; return false; }
                for (uint32_t i = 0; i < boards && r.ok; ++i) {
                    Artboard a;
                    a.rect.x0 = r.i32(); a.rect.y0 = r.i32(); a.rect.x1 = r.i32(); a.rect.y1 = r.i32();
                    a.background = r.i32();
                    auto name = r.bytes(); a.name.assign(name.begin(), name.end());
                    if (a.rect.empty()) { r.ok = false; break; }
                    n.artboards.push_back(std::move(a));
                }
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "GRP1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                const uint32_t groups = r.u32();
                if (groups > 100000) { err = "The project has too many layer groups"; return false; }
                for (uint32_t i = 0; i < groups && r.ok; ++i) {
                    LayerGroup g; g.id = r.i32(); g.opacity = r.f(); g.blend = r.i32();
                    if (g.id <= 0 || std::any_of(n.groups.begin(), n.groups.end(), [&](const LayerGroup& q) { return q.id == g.id; })) { r.ok = false; break; }
                    g.passThrough = false;   // GRP1 groups were always isolated.
                    const uint32_t flags = r.u32(); g.visible = flags & 1; g.expanded = flags & 2; g.hasMask = flags & 4; g.maskOn = flags & 8;
                    auto name = r.bytes(); g.name.assign(name.begin(), name.end());
                    if (g.hasMask) { g.mask = r.bytes(); if (g.mask.size() != (size_t)n.w * n.h) r.ok = false; }
                    const uint32_t children = r.u32();
                    if (children > n.layers.size()) { r.ok = false; break; }
                    for (uint32_t j = 0; j < children && r.ok; ++j) {
                        const uint32_t index = r.u32();
                        if (index >= n.layers.size() || n.layers[index].groupId) { r.ok = false; break; }
                        n.layers[index].groupId = g.id;
                        if (j == 0) g.stackIndex = (int)index;
                        else g.stackIndex = std::min(g.stackIndex, (int)index);
                    }
                    n.groups.push_back(std::move(g));
                }
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 <= b.size() && !memcmp(b.data() + r.i, "GTR1", 4)) {
                    r.i += 4;
                    const uint32_t count = r.u32();
                    if (count != n.groups.size()) r.ok = false;
                    for (uint32_t i = 0; i < count && r.ok; ++i) {
                        const int id = r.i32();
                        auto g = std::find_if(n.groups.begin(), n.groups.end(), [id](const LayerGroup& q) { return q.id == id; });
                        if (g == n.groups.end()) { r.ok = false; break; }
                        g->parentId = r.i32(); g->stackIndex = r.i32();
                        const uint32_t flags = r.u32(); g->passThrough = flags & 1; g->locked = flags & 2; g->knockout = (int)(flags >> 2);
                    }
                }
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "ABG1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                const uint32_t boards = r.u32();
                if (boards != n.artboards.size()) { r.ok = false; }
                for (uint32_t i = 0; i < boards && r.ok; ++i) n.artboards[i].groupId = r.i32();
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "DPI1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4; n.dpi = r.f();
                if (!std::isfinite(n.dpi) || n.dpi < 1.0f || n.dpi > 30000.0f) r.ok = false;
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "LFX1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                n.light.angle = r.f(); n.light.altitude = r.f();
                if (!std::isfinite(n.light.angle) || !std::isfinite(n.light.altitude)) r.ok = false;
                const uint32_t count = r.u32();
                if (count != n.layers.size()) r.ok = false;
                for (uint32_t i = 0; i < count && r.ok; ++i) {
                    Layer& l = n.layers[i];
                    l.fillOpacity = r.f();
                    if (!std::isfinite(l.fillOpacity)) r.ok = false;
                    l.fillOpacity = std::clamp(l.fillOpacity, 0.0f, 1.0f);
                    const uint32_t flags = r.u32();
                    l.effectsOn = flags & 1; l.blendInterior = flags & 2; l.transparencyShapes = flags & 4;
                    const uint32_t effects = r.u32();
                    if (effects > 1000) { r.ok = false; break; }
                    for (uint32_t k = 0; k < effects && r.ok; ++k) {
                        const std::vector<uint8_t> t = r.bytes();
                        LayerEffect e;
                        if (!e.load(std::string(t.begin(), t.end()))) r.ok = false;
                        else l.effects.push_back(e);
                    }
                }
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "BIF1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                const uint32_t count = r.u32();
                if (count != n.layers.size() || r.i + (size_t)count * 32 > b.size()) r.ok = false;
                for (uint32_t i = 0; i < count && r.ok; ++i) { memcpy(&n.layers[i].blendIf[0][0][0], b.data() + r.i, 32); r.i += 32; }
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "CMP1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                const uint32_t count = r.u32();
                if (count != n.layers.size()) r.ok = false;
                for (uint32_t i = 0; i < count && r.ok; ++i) n.layers[i].uid = r.u32();
                n.lastAppliedComp = r.u32();
                const uint32_t comps = r.u32();
                if (comps > 10000) r.ok = false;
                for (uint32_t k = 0; k < comps && r.ok; ++k) {
                    LayerComp c;
                    c.id = r.u32();
                    auto name = r.bytes(); c.name.assign(name.begin(), name.end());
                    auto comment = r.bytes(); c.comment.assign(comment.begin(), comment.end());
                    const uint32_t f = r.u32();
                    c.applyVisibility = f & 1; c.applyPosition = f & 2; c.applyAppearance = f & 4;
                    const uint32_t states = r.u32();
                    if (states > 100000) { r.ok = false; break; }
                    for (uint32_t s = 0; s < states && r.ok; ++s) {
                        CompLayerState st;
                        st.key = r.u32();
                        const uint32_t sf = r.u32();
                        st.group = sf & 1; st.visible = (int)((sf >> 1) & 3) - 1; st.hasPosition = sf & 8; st.hasAppearance = sf & 16; st.appearance.effectsOn = sf & 32;
                        st.x = r.i32(); st.y = r.i32();
                        st.appearance.blend = (int)r.u32(); st.appearance.opacity = r.f(); st.appearance.fillOpacity = r.f();
                        if (st.appearance.blend < 0 || st.appearance.blend >= BM_Count || st.visible > 1) r.ok = false;
                        const uint32_t fx = r.u32();
                        if (fx > 1000) { r.ok = false; break; }
                        for (uint32_t e = 0; e < fx && r.ok; ++e) {
                            const std::vector<uint8_t> t = r.bytes();
                            LayerEffect le;
                            if (!le.load(std::string(t.begin(), t.end()))) r.ok = false; else st.appearance.effects.push_back(le);
                        }
                        c.states.push_back(std::move(st));
                    }
                    n.comps.push_back(std::move(c));
                }
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "PTH1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                const uint32_t savedPaths = r.u32();
                if (savedPaths > 100000) { err = "The project has too many paths"; return false; }
                for (uint32_t i = 0; i < savedPaths && r.ok; ++i) {
                    NamedPath named;
                    const auto name = r.bytes();
                    if (name.empty() || name.size() > 4096) { r.ok = false; break; }
                    named.name.assign(name.begin(), name.end());
                    if (!readPath(r, named.path)) break;
                    n.paths.push_back(std::move(named));
                }
                if (r.ok) readPath(r, n.workPath);
                if (r.ok) {
                    const auto name = r.bytes();
                    if (name.size() > 4096) r.ok = false;
                    else n.clippingPath.name.assign(name.begin(), name.end());
                    n.clippingPath.flatness = r.f();
                    if (!std::isfinite(n.clippingPath.flatness) || n.clippingPath.flatness < 0 || n.clippingPath.flatness > 100) r.ok = false;
                    if (!n.clippingPath.name.empty() &&
                        std::none_of(n.paths.begin(), n.paths.end(), [&](const NamedPath& p) { return p.name == n.clippingPath.name; })) r.ok = false;
                }
            }
            if (r.ok && r.i < b.size()) {
                if (r.i + 8 > b.size() || memcmp(b.data() + r.i, "VMS1", 4)) { err = "The project has an unknown extension"; return false; }
                r.i += 4;
                const uint32_t masks = r.u32();
                if (masks != n.layers.size()) { r.ok = false; }
                for (uint32_t i = 0; i < masks && r.ok; ++i) {
                    Layer& layer = n.layers[i];
                    const uint32_t flags = r.u32();
                    if (flags & ~15u) { r.ok = false; break; }
                    layer.hasVectorMask = (flags & 1u) != 0;
                    layer.vectorMaskOn = (flags & 2u) != 0;
                    layer.vectorMaskLinked = (flags & 4u) != 0;
                    layer.vectorMaskInverted = (flags & 8u) != 0;
                    layer.vectorMaskDensity = r.f();
                    layer.vectorMaskFeather = r.f();
                    if (!std::isfinite(layer.vectorMaskDensity) || layer.vectorMaskDensity < 0 || layer.vectorMaskDensity > 1 ||
                        !std::isfinite(layer.vectorMaskFeather) || layer.vectorMaskFeather < 0 || layer.vectorMaskFeather > 1000) {
                        r.ok = false; break;
                    }
                    if (layer.hasVectorMask &&
                        (!readPath(r, layer.vectorMaskPath) || !rebuildVectorMask(layer, n.w, n.h))) { r.ok = false; break; }
                }
            }
            // after PhotoCraft (crates/doc/src/lib.rs SmartObject/SmartFilter): non-destructive Smart Filters follow VMS1.
            if (r.ok && r.i + 4 <= b.size() && memcmp(b.data() + r.i, "SMF1", 4) == 0) {
                r.i += 4;
                const uint32_t layerCount = r.u32();
                if (layerCount != n.layers.size()) { r.ok = false; }
                for (uint32_t i = 0; i < layerCount && r.ok; ++i) {
                    Layer& layer = n.layers[i];
                    const uint32_t flags = r.u32();
                    if (flags & ~15u) { r.ok = false; break; }
                    layer.isSmart = (flags & 1u) != 0;
                    layer.smartFiltersEnabled = (flags & 2u) != 0;
                    layer.hasFilterMask = (flags & 4u) != 0;
                    layer.filterMaskOn = (flags & 8u) != 0;
                    if (!layer.isSmart) continue;
                    const auto png = r.bytes();
                    int sw = 0, sh = 0, sc = 0;
                    uint8_t* px = png.empty() ? nullptr : stbi_load_from_memory(png.data(), (int)png.size(), &sw, &sh, &sc, 4);
                    if (!px) { r.ok = false; break; }
                    layer.smartSrc = Image(sw, sh);
                    memcpy(layer.smartSrc.px.data(), px, layer.smartSrc.px.size());
                    stbi_image_free(px);
                    if (layer.hasFilterMask) {
                        const auto mp = r.bytes();
                        int mw = 0, mh = 0, mc = 0;
                        uint8_t* m = mp.empty() ? nullptr : stbi_load_from_memory(mp.data(), (int)mp.size(), &mw, &mh, &mc, 1);
                        if (!m || mw != sw || mh != sh) { if (m) stbi_image_free(m); r.ok = false; break; }
                        layer.filterMask.assign(m, m + (size_t)mw * mh);
                        stbi_image_free(m);
                    }
                    const uint32_t fCount = r.u32();
                    if (fCount > 256) { r.ok = false; break; }
                    layer.smartFilters.clear();
                    layer.smartFilters.reserve(fCount);
                    for (uint32_t fi = 0; fi < fCount && r.ok; ++fi) {
                        SmartFilter sf;
                        const auto idB = r.bytes(), lblB = r.bytes();
                        if (idB.size() > 256 || lblB.size() > 256) { r.ok = false; break; }
                        sf.rec.id.assign(idB.begin(), idB.end());
                        sf.rec.label.assign(lblB.begin(), lblB.end());
                        sf.blend = std::clamp(r.i32(), 0, BM_Count - 1);
                        sf.opacity = std::clamp(r.f(), 0.0f, 1.0f);
                        sf.visible = r.u32() != 0;
                        const uint32_t fgbg = r.u32();
                        sf.rec.fg[0] = (uint8_t)(fgbg & 255); sf.rec.fg[1] = (uint8_t)((fgbg >> 8) & 255); sf.rec.fg[2] = (uint8_t)((fgbg >> 16) & 255);
                        const uint32_t bgp = r.u32();
                        sf.rec.bg[0] = (uint8_t)(bgp & 255); sf.rec.bg[1] = (uint8_t)((bgp >> 8) & 255); sf.rec.bg[2] = (uint8_t)((bgp >> 16) & 255);
                        for (int c = 0; c < 4; ++c) sf.rec.color[c] = r.f();
                        for (int k = 0; k < 16; ++k) sf.rec.pf[k] = r.f();
                        for (int k = 0; k < 16; ++k) sf.rec.pi[k] = r.i32();
                        const uint32_t pbm = r.u32();
                        for (int k = 0; k < 8; ++k) sf.rec.pb[k] = ((pbm >> k) & 1u) != 0;
                        const uint32_t nEF = r.u32();
                        if (nEF > 100000) { r.ok = false; break; }
                        sf.rec.extraF.resize(nEF);
                        for (uint32_t k = 0; k < nEF; ++k) sf.rec.extraF[k] = r.f();
                        const uint32_t nEI = r.u32();
                        if (nEI > 100000) { r.ok = false; break; }
                        sf.rec.extraI.resize(nEI);
                        for (uint32_t k = 0; k < nEI; ++k) sf.rec.extraI[k] = r.i32();
                        const auto es = r.bytes();
                        if (es.size() > 65536) { r.ok = false; break; }
                        sf.rec.extraStr.assign(es.begin(), es.end());
                        layer.smartFilters.push_back(std::move(sf));
                    }
                }
            }
            // File > File Info metadata + linked smart object paths follow SMF1.
            if (r.ok && r.i + 4 <= b.size() && memcmp(b.data() + r.i, "FIN1", 4) == 0) {
                r.i += 4;
                auto rdStr = [&](std::string& dst, size_t maxLen) {
                    const auto v = r.bytes();
                    if (v.size() > maxLen) { r.ok = false; return; }
                    dst.assign(v.begin(), v.end());
                };
                rdStr(n.fileInfo.title, 4096);
                rdStr(n.fileInfo.author, 4096);
                rdStr(n.fileInfo.authorTitle, 4096);
                rdStr(n.fileInfo.description, 32768);
                rdStr(n.fileInfo.copyright, 4096);
                rdStr(n.fileInfo.copyrightUrl, 4096);
                n.fileInfo.copyrightStatus = std::clamp(r.i32(), 0, 2);
                const uint32_t kwCount = r.u32();
                if (kwCount > 1024) r.ok = false;
                n.fileInfo.keywords.clear();
                for (uint32_t k = 0; k < kwCount && r.ok; ++k) {
                    std::string kw; rdStr(kw, 1024);
                    n.fileInfo.keywords.push_back(std::move(kw));
                }
                const uint32_t lnkCount = r.u32();
                if (lnkCount != n.layers.size()) r.ok = false;
                for (uint32_t i = 0; i < lnkCount && r.ok; ++i) rdStr(n.layers[i].smartLinkedPath, 8192);
            }
            // group layer styles follow FIN1: per group its Fill, flags, effects and Blend If
            if (r.ok && r.i + 4 <= b.size() && memcmp(b.data() + r.i, "GFX1", 4) == 0) {
                r.i += 4;
                const uint32_t count = r.u32();
                if (count != n.groups.size()) r.ok = false;
                for (uint32_t i = 0; i < count && r.ok; ++i) {
                    LayerGroup& g = n.groups[i];
                    g.fillOpacity = r.f();
                    if (!std::isfinite(g.fillOpacity)) r.ok = false;
                    g.fillOpacity = std::clamp(g.fillOpacity, 0.0f, 1.0f);
                    const uint32_t flags = r.u32();
                    g.effectsOn = flags & 1; g.blendInterior = flags & 2; g.transparencyShapes = flags & 4;
                    const uint32_t effects = r.u32();
                    if (effects > 1000) { r.ok = false; break; }
                    for (uint32_t k = 0; k < effects && r.ok; ++k) {
                        const std::vector<uint8_t> t = r.bytes();
                        LayerEffect e;
                        if (!e.load(std::string(t.begin(), t.end()))) r.ok = false;
                        else g.effects.push_back(e);
                    }
                    if (!r.ok || r.i + 32 > b.size()) { r.ok = false; break; }
                    memcpy(&g.blendIf[0][0][0], b.data() + r.i, 32); r.i += 32;
                }
            }
            // Extended artboard metadata (preset name, custom RGB, preventAutoNest flags) follows FIN1.
            if (r.ok && r.i + 4 <= b.size() && memcmp(b.data() + r.i, "ABX1", 4) == 0) {
                r.i += 4;
                const uint32_t abCount = r.u32();
                if (abCount != n.artboards.size()) r.ok = false;
                for (uint32_t i = 0; i < abCount && r.ok; ++i) {
                    const auto pr = r.bytes();
                    if (pr.size() > 256) { r.ok = false; break; }
                    n.artboards[i].preset.assign(pr.begin(), pr.end());
                    for (int k = 0; k < 3; ++k) n.artboards[i].customColor[k] = std::clamp(r.f(), 0.0f, 1.0f);
                }
                const uint32_t lCount = r.u32();
                if (lCount != n.layers.size()) r.ok = false;
                for (uint32_t i = 0; i < lCount && r.ok; ++i) n.layers[i].preventAutoNest = r.u32() != 0;
                const uint32_t gCount = r.u32();
                if (gCount != n.groups.size()) r.ok = false;
                for (uint32_t i = 0; i < gCount && r.ok; ++i) n.groups[i].preventAutoNest = r.u32() != 0;
            }
            // Document ICC profile metadata & optional embedded bytes follow ABX1.
            if (r.ok && r.i + 4 <= b.size() && memcmp(b.data() + r.i, "ICC1", 4) == 0) {
                r.i += 4;
                const auto pid = r.bytes();
                const auto pnm = r.bytes();
                const auto pby = r.bytes();
                if (pid.size() > 256 || pnm.size() > 512 || pby.size() > 16u * 1024u * 1024u) {
                    r.ok = false;
                } else if (r.ok) {
                    n.iccProfileId.assign(pid.begin(), pid.end());
                    n.iccProfileName.assign(pnm.begin(), pnm.end());
                    n.iccProfileBytes = std::move(pby);
                }
            }
            if (r.ok && r.i < b.size()) { err = "The project has an unknown extension"; return false; }
            for (const LayerGroup& g : n.groups) {
                if (g.stackIndex < 0 || g.stackIndex > (int)n.layers.size()) { r.ok = false; break; }
                int parent = g.parentId;
                for (size_t depth = 0; parent && depth <= n.groups.size(); ++depth) {
                    if (parent == g.id) { r.ok = false; break; }
                    auto ancestor = std::find_if(n.groups.begin(), n.groups.end(), [parent](const LayerGroup& q) { return q.id == parent; });
                    if (ancestor == n.groups.end()) { r.ok = false; break; }
                    parent = ancestor->parentId;
                }
                if (parent) { r.ok = false; break; }
            }
            for (const Layer& l : n.layers) if (l.groupId && std::none_of(n.groups.begin(), n.groups.end(), [&](const LayerGroup& g) { return g.id == l.groupId; })) r.ok = false;
        }
        if (!r.ok || n.layers.empty()) { err = "The project is damaged"; return false; }
        n.active = std::clamp(n.active, 0, (int)n.layers.size() - 1);
        n.path = path;
        d = std::move(n);
        return true;
    }
    Image img;
    if (!loadImage(path, img, err)) return false;
    d = newDoc(img.w, img.h, false);
    d.layers[0].img = std::move(img);
    d.path = path;
    return true;
}

static void toVec(void* ctx, void* data, int size) { auto* v = (std::vector<uint8_t>*)ctx; v->insert(v->end(), (uint8_t*)data, (uint8_t*)data + size); }

// a square of side n with the picture fitted in its middle (transparent round it), averaged down (or bilinear up)
static std::vector<uint8_t> iconSquare(const Image& src, int n) {
    std::vector<uint8_t> o((size_t)n * n * 4, 0);
    const float k = (float)n / std::max(src.w, src.h);
    const float dw = src.w * k, dh = src.h * k, ox = (n - dw) / 2, oy = (n - dh) / 2;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            // the source area under this pixel (at least one source pixel: bilinear-ish when enlarging)
            const float sx0 = (x - ox) / k, sx1 = (x + 1 - ox) / k, sy0 = (y - oy) / k, sy1 = (y + 1 - oy) / k;
            if (sx1 <= 0 || sy1 <= 0 || sx0 >= src.w || sy0 >= src.h) continue;
            const int x0 = std::max(0, (int)std::floor(sx0)), x1 = std::min(src.w, std::max(x0 + 1, (int)std::ceil(sx1)));
            const int y0 = std::max(0, (int)std::floor(sy0)), y1 = std::min(src.h, std::max(y0 + 1, (int)std::ceil(sy1)));
            double acc[4] = {0, 0, 0, 0}; double cnt = 0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx) {
                    const uint8_t* q = &src.px[((size_t)yy * src.w + xx) * 4];
                    const double a = q[3] / 255.0;
                    for (int c = 0; c < 3; ++c) acc[c] += q[c] * a;   // (colours weighted by alpha: no dark fringes)
                    acc[3] += q[3]; cnt += 1;
                }
            uint8_t* t = &o[((size_t)y * n + x) * 4];
            const double alpha = acc[3] / cnt;
            for (int c = 0; c < 3; ++c) t[c] = alpha > 0 ? (uint8_t)std::min(255.0, acc[c] / cnt / (alpha / 255.0) + 0.5) : 0;
            t[3] = (uint8_t)(alpha + 0.5);
        }
    return o;
}
// Windows' .ico: 16 to 256 px, each a PNG inside (as icons have been since Vista)
static bool iconData(const Image& img, std::vector<uint8_t>& out) {
    static const int SIZES[] = {16, 24, 32, 48, 64, 128, 256};
    const int n = (int)(sizeof SIZES / sizeof SIZES[0]);
    std::vector<std::vector<uint8_t>> pngs(n);
    for (int i = 0; i < n; ++i) {
        const std::vector<uint8_t> sq = iconSquare(img, SIZES[i]);
        if (!stbi_write_png_to_func(toVec, &pngs[i], SIZES[i], SIZES[i], 4, sq.data(), SIZES[i] * 4)) return false;
    }
    auto u16 = [&](uint32_t v) { out.push_back((uint8_t)v); out.push_back((uint8_t)(v >> 8)); };
    auto u32 = [&](uint32_t v) { u16(v & 0xffff); u16(v >> 16); };
    out.clear(); u16(0); u16(1); u16((uint32_t)n);
    uint32_t offset = 6 + 16 * n;
    for (int i = 0; i < n; ++i) {
        out.push_back((uint8_t)(SIZES[i] >= 256 ? 0 : SIZES[i])); out.push_back((uint8_t)(SIZES[i] >= 256 ? 0 : SIZES[i]));
        out.push_back(0); out.push_back(0); u16(1); u16(32); u32((uint32_t)pngs[i].size()); u32(offset);
        offset += (uint32_t)pngs[i].size();
    }
    for (const auto& p : pngs) out.insert(out.end(), p.begin(), p.end());
    return true;
}

bool saveImage(const Doc& d, const std::string& path, std::string& err) {
    if (endsWith(path, ".psd") || endsWith(path, ".psb")) {
        return Psd::savePsdDoc(d, path, err);
    }
    if (Codecs::isTiffPath(path)) {
        return Codecs::saveTiffDoc(d, path, err);
    }
    if (Codecs::isExrPath(path)) {
        return Codecs::saveExrDoc(d, path, err);
    }
    if (Codecs::isHdrPath(path)) {
        return Codecs::saveHdrDoc(d, path, err);
    }
    if (Codecs::isPnmPath(path)) {
        return Codecs::savePnmDoc(d, path, err);
    }
    if (Codecs::isTgaPath(path)) {
        return Codecs::saveTgaDoc(d, path, err);
    }
    if (Codecs::isDdsPath(path)) {
        return Codecs::saveDdsDoc(d, path, err);
    }
    if (Codecs::isQoiPath(path)) {
        return Codecs::saveQoiDoc(d, path, err);
    }
    Image out;
    composite(d, out, {0, 0, d.w, d.h}, false);
    std::vector<uint8_t> data;
    int ok;
    if (endsWith(path, ".ico")) {
        ok = iconData(out, data);
    } else if (endsWith(path, ".bmp")) {
        ok = stbi_write_bmp_to_func(toVec, &data, d.w, d.h, 4, out.px.data());
    } else if (endsWith(path, ".jpg") || endsWith(path, ".jpeg")) {
        // JPG has no transparency: onto white
        Image rgb(d.w, d.h);
        std::vector<uint8_t> px((size_t)d.w * d.h * 3);
        for (size_t i = 0; i < (size_t)d.w * d.h; ++i) {
            const float a = out.px[i * 4 + 3] / 255.0f;
            for (int c = 0; c < 3; ++c) px[i * 3 + c] = (uint8_t)fround(out.px[i * 4 + c] * a + 255.0f * (1.0f - a));
        }
        ok = stbi_write_jpg_to_func(toVec, &data, d.w, d.h, 3, px.data(), 95);
    } else {
        ok = stbi_write_png_to_func(toVec, &data, d.w, d.h, 4, out.px.data(), d.w * 4);
    }
    if (!ok || !writeFile(path, data)) { err = "Can't write " + path; return false; }
    return true;
}

bool saveProject(const Doc& d, const std::string& path, std::string& err) {
    if (!std::isfinite(d.clippingPath.flatness) || d.clippingPath.flatness < 0 || d.clippingPath.flatness > 100 ||
        (!d.clippingPath.name.empty() && std::none_of(d.paths.begin(), d.paths.end(), [&](const NamedPath& p) { return p.name == d.clippingPath.name; }))) {
        err = "The clipping path settings are invalid";
        return false;
    }
    if (d.paths.size() > 100000 || !validBezierPath(d.workPath)) { err = "The document paths are invalid"; return false; }
    for (const NamedPath& named : d.paths) {
        std::string nameError;
        if (!validNamedPathName(named.name, nameError) || !validBezierPath(named.path)) {
            err = "The document paths are invalid";
            return false;
        }
    }
    std::vector<uint8_t> o = {'L', 'T', 'K', '1'};
    putU32(o, d.w); putU32(o, d.h); putU32(o, (uint32_t)d.layers.size()); putU32(o, d.active);
    for (const Layer& l : d.layers) {
        putBytes(o, (const uint8_t*)l.name.data(), l.name.size());
        putU32(o, (uint32_t)l.x); putU32(o, (uint32_t)l.y);
        putF(o, l.opacity); putU32(o, l.blend);
        putU32(o, (l.visible ? 1 : 0) | (l.hasMask ? 2 : 0) | (l.maskOn ? 4 : 0) | ((uint32_t)(l.label & 15) << 8) | (l.isAdjust() ? 1u << 12 : 0) | (l.clip ? 1u << 13 : 0) | (l.isFill() ? 1u << 14 : 0) | (l.isShape() ? 1u << 15 : 0) | (l.isText() ? 1u << 16 : 0) | (l.frame ? 1u << 17 : 0) | ((uint32_t)(l.knockout & 3) << 18));
        std::vector<uint8_t> png;
        stbi_write_png_to_func(toVec, &png, l.img.w, l.img.h, 4, l.img.px.data(), l.img.w * 4);
        putBytes(o, png.data(), png.size());
        if (l.hasMask) {
            std::vector<uint8_t> mp;
            stbi_write_png_to_func(toVec, &mp, l.img.w, l.img.h, 1, l.mask.data(), l.img.w);
            putBytes(o, mp.data(), mp.size());
        }
        if (l.isAdjust()) { const std::string a = l.adj.save(); putBytes(o, (const uint8_t*)a.data(), a.size()); }
        if (l.isFill()) { const std::string f = l.fill.save(); putBytes(o, (const uint8_t*)f.data(), f.size()); }
        if (l.isShape()) { const std::string sh = l.shape.save(); putBytes(o, (const uint8_t*)sh.data(), sh.size()); }
        if (l.isText()) { const std::string tx = l.text.save(); putBytes(o, (const uint8_t*)tx.data(), tx.size()); }
    }
    o.insert(o.end(), {'S', 'L', 'I', '1'});
    putU32(o, (uint32_t)d.slices.size());
    for (const Slice& s : d.slices) {
        putU32(o, (uint32_t)s.id); putU32(o, (uint32_t)s.rect.x0); putU32(o, (uint32_t)s.rect.y0);
        putU32(o, (uint32_t)s.rect.x1); putU32(o, (uint32_t)s.rect.y1);
        putBytes(o, (const uint8_t*)s.name.data(), s.name.size());
    }
    o.insert(o.end(), {'A', 'R', 'T', '1'});
    putU32(o, (uint32_t)d.artboards.size());
    for (const Artboard& a : d.artboards) {
        putU32(o, (uint32_t)a.rect.x0); putU32(o, (uint32_t)a.rect.y0);
        putU32(o, (uint32_t)a.rect.x1); putU32(o, (uint32_t)a.rect.y1);
        putU32(o, (uint32_t)a.background);
        putBytes(o, (const uint8_t*)a.name.data(), a.name.size());
    }
    o.insert(o.end(), {'G', 'R', 'P', '1'});
    putU32(o, (uint32_t)d.groups.size());
    for (const LayerGroup& g : d.groups) {
        putU32(o, (uint32_t)g.id); putF(o, g.opacity); putU32(o, (uint32_t)g.blend);
        putU32(o, (g.visible ? 1 : 0) | (g.expanded ? 2 : 0) | (g.hasMask ? 4 : 0) | (g.maskOn ? 8 : 0));
        putBytes(o, (const uint8_t*)g.name.data(), g.name.size());
        if (g.hasMask) putBytes(o, g.mask.data(), g.mask.size());
        uint32_t count = 0; for (const Layer& l : d.layers) if (l.groupId == g.id) ++count;
        putU32(o, count);
        for (uint32_t i = 0; i < d.layers.size(); ++i) if (d.layers[i].groupId == g.id) putU32(o, i);
    }
    o.insert(o.end(), {'G', 'T', 'R', '1'});
    putU32(o, (uint32_t)d.groups.size());
    for (const LayerGroup& g : d.groups) {
        putU32(o, (uint32_t)g.id); putU32(o, (uint32_t)g.parentId); putU32(o, (uint32_t)g.stackIndex);
        putU32(o, (g.passThrough ? 1u : 0u) | (g.locked ? 2u : 0u) | ((uint32_t)g.knockout << 2));
    }
    o.insert(o.end(), {'A', 'B', 'G', '1'});
    putU32(o, (uint32_t)d.artboards.size());
    for (const Artboard& a : d.artboards) putU32(o, (uint32_t)a.groupId);
    o.insert(o.end(), {'D', 'P', 'I', '1'}); putF(o, std::clamp(d.dpi, 1.0f, 30000.0f));
    // layer styles: the global light, then per layer its Blending Options and effects (layerfx.cpp's text form)
    o.insert(o.end(), {'L', 'F', 'X', '1'});
    putF(o, d.light.angle); putF(o, d.light.altitude);
    putU32(o, (uint32_t)d.layers.size());
    for (const Layer& l : d.layers) {
        putF(o, l.fillOpacity);
        putU32(o, (l.effectsOn ? 1u : 0u) | (l.blendInterior ? 2u : 0u) | (l.transparencyShapes ? 4u : 0u));
        putU32(o, (uint32_t)l.effects.size());
        for (const LayerEffect& e : l.effects) { const std::string t = e.save(); putBytes(o, (const uint8_t*)t.data(), t.size()); }
    }
    // Blend If: 32 bytes per layer (Gray, R, G, B x This / Underlying x black low, black high, white low, white high)
    o.insert(o.end(), {'B', 'I', 'F', '1'});
    putU32(o, (uint32_t)d.layers.size());
    for (const Layer& l : d.layers) o.insert(o.end(), &l.blendIf[0][0][0], &l.blendIf[0][0][0] + 32);
    // layer comps: the layers' uids, then each comp (layerfx.cpp's text form for the effects)
    o.insert(o.end(), {'C', 'M', 'P', '1'});
    putU32(o, (uint32_t)d.layers.size());
    for (const Layer& l : d.layers) putU32(o, l.uid);
    putU32(o, d.lastAppliedComp);
    putU32(o, (uint32_t)d.comps.size());
    for (const LayerComp& c : d.comps) {
        putU32(o, c.id);
        putBytes(o, (const uint8_t*)c.name.data(), c.name.size());
        putBytes(o, (const uint8_t*)c.comment.data(), c.comment.size());
        putU32(o, (c.applyVisibility ? 1u : 0u) | (c.applyPosition ? 2u : 0u) | (c.applyAppearance ? 4u : 0u));
        putU32(o, (uint32_t)c.states.size());
        for (const CompLayerState& s : c.states) {
            putU32(o, s.key);
            putU32(o, (s.group ? 1u : 0u) | (uint32_t)(s.visible + 1) << 1 | (s.hasPosition ? 8u : 0u) | (s.hasAppearance ? 16u : 0u) | (s.appearance.effectsOn ? 32u : 0u));
            putU32(o, (uint32_t)s.x); putU32(o, (uint32_t)s.y);
            putU32(o, (uint32_t)s.appearance.blend); putF(o, s.appearance.opacity); putF(o, s.appearance.fillOpacity);
            putU32(o, (uint32_t)s.appearance.effects.size());
            for (const LayerEffect& e : s.appearance.effects) { const std::string t = e.save(); putBytes(o, (const uint8_t*)t.data(), t.size()); }
        }
    }
    // after PhotoCraft (crates/doc/src/vector.rs NamedPath): keep saved and work paths in projects.
    o.insert(o.end(), {'P', 'T', 'H', '1'});
    putU32(o, (uint32_t)d.paths.size());
    for (const NamedPath& named : d.paths) {
        putBytes(o, (const uint8_t*)named.name.data(), named.name.size());
        putPath(o, named.path);
    }
    putPath(o, d.workPath);
    putBytes(o, (const uint8_t*)d.clippingPath.name.data(), d.clippingPath.name.size());
    putF(o, d.clippingPath.flatness);
    // after PhotoCraft (crates/doc/src/vector.rs VectorMask): editable mask paths and settings follow PTH1.
    o.insert(o.end(), {'V', 'M', 'S', '1'});
    putU32(o, (uint32_t)d.layers.size());
    for (const Layer& layer : d.layers) {
        putU32(o, (layer.hasVectorMask ? 1u : 0u) | (layer.vectorMaskOn ? 2u : 0u) |
                  (layer.vectorMaskLinked ? 4u : 0u) | (layer.vectorMaskInverted ? 8u : 0u));
        putF(o, layer.vectorMaskDensity);
        putF(o, layer.vectorMaskFeather);
        if (layer.hasVectorMask) putPath(o, layer.vectorMaskPath);
    }
    // after PhotoCraft (crates/doc/src/lib.rs SmartObject/SmartFilter): non-destructive Smart Filters follow VMS1.
    const bool anySmart = std::any_of(d.layers.begin(), d.layers.end(), [](const Layer& l) { return l.isSmart; });
    if (anySmart) {
        o.insert(o.end(), {'S', 'M', 'F', '1'});
        putU32(o, (uint32_t)d.layers.size());
        for (const Layer& layer : d.layers) {
            const uint32_t flags = (layer.isSmart ? 1u : 0u) | (layer.smartFiltersEnabled ? 2u : 0u) |
                                   (layer.hasFilterMask ? 4u : 0u) | (layer.filterMaskOn ? 8u : 0u);
            putU32(o, flags);
            if (!layer.isSmart) continue;
            std::vector<uint8_t> png;
            stbi_write_png_to_func(toVec, &png, layer.smartSrc.w, layer.smartSrc.h, 4, layer.smartSrc.px.data(), layer.smartSrc.w * 4);
            putBytes(o, png.data(), png.size());
            if (layer.hasFilterMask) {
                std::vector<uint8_t> mp;
                stbi_write_png_to_func(toVec, &mp, layer.smartSrc.w, layer.smartSrc.h, 1, layer.filterMask.data(), layer.smartSrc.w);
                putBytes(o, mp.data(), mp.size());
            }
            putU32(o, (uint32_t)layer.smartFilters.size());
            for (const SmartFilter& sf : layer.smartFilters) {
                putBytes(o, (const uint8_t*)sf.rec.id.data(), sf.rec.id.size());
                putBytes(o, (const uint8_t*)sf.rec.label.data(), sf.rec.label.size());
                putU32(o, (uint32_t)sf.blend);
                putF(o, sf.opacity);
                putU32(o, sf.visible ? 1u : 0u);
                putU32(o, (uint32_t)sf.rec.fg[0] | ((uint32_t)sf.rec.fg[1] << 8) | ((uint32_t)sf.rec.fg[2] << 16));
                putU32(o, (uint32_t)sf.rec.bg[0] | ((uint32_t)sf.rec.bg[1] << 8) | ((uint32_t)sf.rec.bg[2] << 16));
                for (int c = 0; c < 4; ++c) putF(o, sf.rec.color[c]);
                for (int k = 0; k < 16; ++k) putF(o, sf.rec.pf[k]);
                for (int k = 0; k < 16; ++k) putU32(o, (uint32_t)sf.rec.pi[k]);
                uint32_t pbm = 0;
                for (int k = 0; k < 8; ++k) if (sf.rec.pb[k]) pbm |= (1u << k);
                putU32(o, pbm);
                putU32(o, (uint32_t)sf.rec.extraF.size());
                for (float v : sf.rec.extraF) putF(o, v);
                putU32(o, (uint32_t)sf.rec.extraI.size());
                for (int v : sf.rec.extraI) putU32(o, (uint32_t)v);
                putBytes(o, (const uint8_t*)sf.rec.extraStr.data(), sf.rec.extraStr.size());
            }
        }
    }
    const bool anyLinked = std::any_of(d.layers.begin(), d.layers.end(), [](const Layer& l) { return !l.smartLinkedPath.empty(); });
    if (d.fileInfo.hasAny() || anyLinked) {
        o.insert(o.end(), {'F', 'I', 'N', '1'});
        auto wrStr = [&](const std::string& s) { putBytes(o, (const uint8_t*)s.data(), s.size()); };
        wrStr(d.fileInfo.title);
        wrStr(d.fileInfo.author);
        wrStr(d.fileInfo.authorTitle);
        wrStr(d.fileInfo.description);
        wrStr(d.fileInfo.copyright);
        wrStr(d.fileInfo.copyrightUrl);
        putU32(o, (uint32_t)d.fileInfo.copyrightStatus);
        putU32(o, (uint32_t)d.fileInfo.keywords.size());
        for (const auto& kw : d.fileInfo.keywords) wrStr(kw);
        putU32(o, (uint32_t)d.layers.size());
        for (const Layer& layer : d.layers) wrStr(layer.smartLinkedPath);
    }
    if (std::any_of(d.groups.begin(), d.groups.end(), [](const LayerGroup& g) { return groupHasStyle(g) || !g.effects.empty(); })) {
        if (!d.fileInfo.hasAny() && !anyLinked) {   // GFX1 follows FIN1: an empty one keeps the order
            o.insert(o.end(), {'F', 'I', 'N', '1'});
            for (int k = 0; k < 6; ++k) putU32(o, 0);
            putU32(o, 0); putU32(o, 0);
            putU32(o, (uint32_t)d.layers.size());
            for (size_t k = 0; k < d.layers.size(); ++k) putU32(o, 0);
        }
        o.insert(o.end(), {'G', 'F', 'X', '1'});
        putU32(o, (uint32_t)d.groups.size());
        for (const LayerGroup& g : d.groups) {
            putF(o, g.fillOpacity);
            putU32(o, (g.effectsOn ? 1u : 0u) | (g.blendInterior ? 2u : 0u) | (g.transparencyShapes ? 4u : 0u));
            putU32(o, (uint32_t)g.effects.size());
            for (const LayerEffect& e : g.effects) { const std::string t = e.save(); putBytes(o, (const uint8_t*)t.data(), t.size()); }
            o.insert(o.end(), &g.blendIf[0][0][0], &g.blendIf[0][0][0] + 32);
        }
    }
    const bool needAbx = std::any_of(d.artboards.begin(), d.artboards.end(), [](const Artboard& a) {
            return !a.preset.empty() || a.background == ARTBOARD_CUSTOM;
        }) || std::any_of(d.layers.begin(), d.layers.end(), [](const Layer& l) { return l.preventAutoNest; })
           || std::any_of(d.groups.begin(), d.groups.end(), [](const LayerGroup& g) { return g.preventAutoNest; });
    if (needAbx) {
        o.insert(o.end(), {'A', 'B', 'X', '1'});
        putU32(o, (uint32_t)d.artboards.size());
        for (const Artboard& a : d.artboards) {
            putBytes(o, (const uint8_t*)a.preset.data(), a.preset.size());
            for (int k = 0; k < 3; ++k) putF(o, a.customColor[k]);
        }
        putU32(o, (uint32_t)d.layers.size());
        for (const Layer& l : d.layers) putU32(o, l.preventAutoNest ? 1u : 0u);
        putU32(o, (uint32_t)d.groups.size());
        for (const LayerGroup& g : d.groups) putU32(o, g.preventAutoNest ? 1u : 0u);
    }
    if (d.iccProfileId != "srgb" || !d.iccProfileBytes.empty()) {
        o.insert(o.end(), {'I', 'C', 'C', '1'});
        putBytes(o, (const uint8_t*)d.iccProfileId.data(), d.iccProfileId.size());
        putBytes(o, (const uint8_t*)d.iccProfileName.data(), d.iccProfileName.size());
        putBytes(o, d.iccProfileBytes.data(), d.iccProfileBytes.size());
    }
    if (!writeFile(path, o)) { err = "Can't write " + path; return false; }
    return true;
}

// ---- undo
static const size_t UNDO_STEPS = 20;
void History::push(const Doc& d, const std::string& what) {
    undo.push_back(d); undoNames.push_back(what);
    if (undo.size() > UNDO_STEPS) { undo.erase(undo.begin()); undoNames.erase(undoNames.begin()); }
    redo.clear(); redoNames.clear();
}
void History::doUndo(Doc& d) {
    if (undo.empty()) return;
    redo.push_back(std::move(d)); redoNames.push_back(undoNames.back());
    d = std::move(undo.back()); undo.pop_back(); undoNames.pop_back();
    d.dirty = true;
}
void History::doRedo(Doc& d) {
    if (redo.empty()) return;
    undo.push_back(std::move(d)); undoNames.push_back(redoNames.back());
    d = std::move(redo.back()); redo.pop_back(); redoNames.pop_back();
    d.dirty = true;
}
