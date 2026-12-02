// Chimera - Type menu commands and algorithms, after PhotoCraft
// (crates/engine/src/cmd/type_extra_cmds.rs, type_cmds.rs).
#include "menu_type.h"
#include "vector_trace.h"
#include "util.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace MenuType {

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs LOREM_IPSUM)
const char* const LOREM_IPSUM =
    "Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt "
    "ut labore et dolore magna aliqua. Ut enim ad minim veniam, quis nostrud exercitation ullamco "
    "laboris nisi ut aliquip ex ea commodo consequat. Duis aute irure dolor in reprehenderit in "
    "voluptate velit esse cillum dolore eu fugiat nulla pariatur. Excepteur sint occaecat cupidatat "
    "non proident, sunt in culpa qui officia deserunt mollit anim id est laborum.";

static BezierPath traceTextLayer(const Doc& d, const Layer& l, double tolerance) {
    if (!l.isText() || d.w <= 0 || d.h <= 0) return {};
    Layer tmp = l;
    renderFill(d, tmp);
    std::vector<float> cov((size_t)d.w * d.h, 0.0f);
    for (int y = 0; y < tmp.img.h; ++y) {
        int cy = tmp.y + y;
        if (cy < 0 || cy >= d.h) continue;
        for (int x = 0; x < tmp.img.w; ++x) {
            int cx = tmp.x + x;
            if (cx < 0 || cx >= d.w) continue;
            cov[(size_t)cy * d.w + cx] = tmp.img.at(x, y)[3] / 255.0f;
        }
    }
    BezierPath bp = VectorTrace::traceMask(cov, d.w, d.h, 0.0f, std::clamp(tolerance, 0.1, 10.0));
    for (size_t i = 0; i < bp.size(); ++i) {
        bp[i].op = (i == 0) ? PATH_COMBINE : PATH_JOIN;
    }
    return bp;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs create_work_path)
int createWorkPathFromText(Doc& d, int layerIdx, double tolerance) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return 0;
    if (!d.layers[layerIdx].isText()) return 0;
    BezierPath bp = traceTextLayer(d, d.layers[layerIdx], tolerance);
    if (bp.empty()) return 0;
    int n = (int)bp.size();
    d.workPath = std::move(bp);
    return n;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs convert_to_shape)
bool convertTextToShape(Doc& d, int layerIdx, double tolerance) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIdx];
    if (!l.isText()) return false;
    BezierPath bp = traceTextLayer(d, l, tolerance);
    if (bp.empty()) return false;
    l.shape = Shape{};
    l.shape.kind = SHAPE_PATH;
    l.shape.path = std::move(bp);
    l.shape.fillOn = true;
    l.shape.strokeOn = false;
    if (l.fill.kind == FILL_NONE) {
        l.fill.kind = FILL_SOLID;
        l.fill.colour[0] = l.fill.colour[1] = l.fill.colour[2] = 0.0f;
    }
    l.hasText = false;
    l.text = Text{};
    renderFill(d, l);
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs to_paragraph)
bool convertToParagraphText(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIdx];
    if (!l.isText() || l.text.boxWidth > 0.0f || l.text.pathText || l.text.areaText) return false;
    renderFill(d, l);
    float bx0 = l.text.box[0], by0 = l.text.box[1], bx1 = l.text.box[2], by1 = l.text.box[3];
    float bw = (bx1 > bx0) ? (bx1 - bx0) : std::max(l.text.size * 4.0f, 120.0f);
    float bh = (by1 > by0) ? (by1 - by0) : std::max(l.text.size * 1.5f, 40.0f);
    float slack = std::max(4.0f, l.text.size * 0.5f);
    l.text.boxWidth = bw + slack;
    l.text.boxHeight = bh + slack;
    if (l.text.align == 1) l.text.x -= l.text.boxWidth * 0.5f;
    else if (l.text.align == 2) l.text.x -= l.text.boxWidth;
    renderFill(d, l);
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs to_point)
bool convertToPointText(Doc& d, int layerIdx) {
    if (layerIdx < 0 || layerIdx >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIdx];
    if (!l.isText() || l.text.boxWidth <= 0.0f || l.text.pathText || l.text.areaText) return false;
    if (l.text.align == 1) l.text.x += l.text.boxWidth * 0.5f;
    else if (l.text.align == 2) l.text.x += l.text.boxWidth;
    l.text.boxWidth = 0.0f;
    l.text.boxHeight = 0.0f;
    renderFill(d, l);
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs paste_lorem)
bool pasteLoremIpsum(Doc& d, const float color[3], bool forceNew) {
    if (!forceNew && d.active >= 0 && d.active < (int)d.layers.size() && d.layers[d.active].isText()) {
        Layer& l = d.layers[d.active];
        if (!l.text.str.empty() && l.text.str.back() != ' ' && l.text.str.back() != '\n')
            l.text.replaceText(l.text.str.size(), l.text.str.size(), " ");
        l.text.replaceText(l.text.str.size(), l.text.str.size(), LOREM_IPSUM);
        renderFill(d, l);
        return true;
    }
    Text tx;
    tx.str = LOREM_IPSUM;
    tx.font = defaultFont();
    tx.size = std::clamp((float)d.h / 20.0f, 12.0f, 72.0f);
    tx.x = (float)d.w * 0.1f;
    tx.y = (float)d.h * 0.1f;
    tx.boxWidth = std::max(40.0f, (float)d.w * 0.8f);
    tx.boxHeight = std::max(40.0f, (float)d.h * 0.8f);
    Fill fl;
    fl.kind = FILL_SOLID;
    fl.colour[0] = color[0]; fl.colour[1] = color[1]; fl.colour[2] = color[2];
    addTextLayer(d, tx, fl);
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs update_all)
int updateAllTextLayers(Doc& d) {
    int count = 0;
    for (auto& l : d.layers) {
        if (l.isText()) {
            renderFill(d, l);
            ++count;
        }
    }
    return count;
}

static bool fontExists(const std::string& fontSpec) {
    if (fontSpec.empty()) return true;
    std::error_code ec;
    if (std::filesystem::exists(u8path(fontSpec), ec)) return true;
    for (const auto& f : systemFonts()) {
        if (f.path == fontSpec || f.name == fontSpec) return true;
    }
    return false;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs missing_fonts)
std::vector<std::string> findMissingFonts(const Doc& d) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    auto check = [&](const std::string& f) {
        if (!f.empty() && !fontExists(f) && seen.insert(f).second) out.push_back(f);
    };
    for (const auto& l : d.layers) {
        if (!l.isText()) continue;
        check(l.text.font);
        for (const auto& r : l.text.runs) check(r.style.font);
    }
    return out;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs replace_fonts)
int replaceMissingFonts(Doc& d, const std::string& replacementFont) {
    std::string rep = replacementFont.empty() ? defaultFont() : replacementFont;
    int replacedLayers = 0;
    for (auto& l : d.layers) {
        if (!l.isText()) continue;
        bool touched = false;
        if (!l.text.font.empty() && !fontExists(l.text.font)) {
            l.text.font = rep;
            touched = true;
        }
        for (auto& r : l.text.runs) {
            if (!r.style.font.empty() && !fontExists(r.style.font)) {
                r.style.font = rep;
                touched = true;
            }
        }
        if (touched) {
            renderFill(d, l);
            ++replacedLayers;
        }
    }
    return replacedLayers;
}

DefaultTypeStyle captureTypeStyle(const Text& tx) {
    DefaultTypeStyle s;
    s.font = tx.font;
    s.size = tx.size;
    s.leading = tx.leading;
    s.tracking = tx.tracking;
    s.align = tx.align;
    s.vertical = tx.vertical;
    s.antiAlias = (int)tx.antiAlias;
    return s;
}

void applyTypeStyle(Text& tx, const DefaultTypeStyle& s) {
    if (!s.font.empty()) tx.font = s.font;
    tx.size = std::clamp(s.size, 1.0f, 1296.0f);
    tx.leading = std::clamp(s.leading, 0.2f, 10.0f);
    tx.tracking = std::clamp(s.tracking, -1000.0f, 10000.0f);
    tx.align = std::clamp(s.align, 0, 2);
    tx.vertical = s.vertical;
    tx.antiAlias = (TextAntiAlias)std::clamp(s.antiAlias, 0, 4);
}

bool saveDefaultTypeStyle(const DefaultTypeStyle& s, const std::string& path) {
    std::error_code ec;
    auto parent = u8path(path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream f(u8path(path), std::ios::trunc);
    if (!f) return false;
    f << "font=" << s.font << "\n"
      << "size=" << s.size << "\n"
      << "leading=" << s.leading << "\n"
      << "tracking=" << s.tracking << "\n"
      << "align=" << s.align << "\n"
      << "vertical=" << (s.vertical ? 1 : 0) << "\n"
      << "antiAlias=" << s.antiAlias << "\n";
    return (bool)f;
}

bool loadDefaultTypeStyle(DefaultTypeStyle& s, const std::string& path) {
    std::ifstream f(u8path(path));
    if (!f) return false;
    std::string line;
    bool any = false;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "font") { s.font = v; any = true; }
        else if (k == "size") { s.size = std::stof(v); any = true; }
        else if (k == "leading") { s.leading = std::stof(v); any = true; }
        else if (k == "tracking") { s.tracking = std::stof(v); any = true; }
        else if (k == "align") { s.align = std::stoi(v); any = true; }
        else if (k == "vertical") { s.vertical = (std::stoi(v) != 0); any = true; }
        else if (k == "antiAlias") { s.antiAlias = std::stoi(v); any = true; }
    }
    return any;
}

} // namespace MenuType
