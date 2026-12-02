// Chimera - Window menu & Panels engine helpers, after PhotoCraft
// (crates/ui-egui/src/panels/*, crates/engine/src/actions_cmds.rs).
#include "panels_window.h"
#include "menu_image.h"
#include "menu_view.h"
#include "util.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Panels {

static void finalizeChannelStats(HistChannelStats& st) {
    st.maxBin = 1;
    double sum = 0.0;
    for (int i = 0; i < 256; ++i) {
        st.maxBin = std::max(st.maxBin, st.bins[i]);
        sum += (double)i * (double)st.bins[i];
    }
    if (st.pixels == 0) return;
    st.mean = sum / (double)st.pixels;
    double var = 0.0;
    uint64_t half = st.pixels / 2;
    uint64_t acc = 0;
    bool medSet = false;
    for (int i = 0; i < 256; ++i) {
        double d = (double)i - st.mean;
        var += d * d * (double)st.bins[i];
        acc += st.bins[i];
        if (!medSet && acc >= half) { st.median = i; medSet = true; }
    }
    st.stdDev = std::sqrt(var / (double)st.pixels);
}

// after PhotoCraft (crates/ui-egui/src/panels/histogram_panel.rs)
HistogramData computeHistogram(const Image& img, const std::vector<uint8_t>* sel) {
    HistogramData hd;
    int w = img.w, h = img.h;
    if (w <= 0 || h <= 0) return hd;
    bool hasSel = (sel && sel->size() == (size_t)w * h);
    size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; ++i) {
        if (hasSel && (*sel)[i] == 0) continue;
        const uint8_t* p = &img.px[i * 4];
        if (p[3] == 0) continue;
        uint8_t lum = (uint8_t)std::clamp((int)std::lround(0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]), 0, 255);
        hd.r.bins[p[0]]++; hd.r.pixels++;
        hd.g.bins[p[1]]++; hd.g.pixels++;
        hd.b.bins[p[2]]++; hd.b.pixels++;
        hd.lum.bins[lum]++; hd.lum.pixels++;
    }
    finalizeChannelStats(hd.r);
    finalizeChannelStats(hd.g);
    finalizeChannelStats(hd.b);
    finalizeChannelStats(hd.lum);
    return hd;
}

// ---------- Color Conversions ----------

void rgbToHsb(float r, float g, float b, float& h, float& s, float& v) {
    float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    v = mx;
    s = (mx > 1e-6f) ? (d / mx) : 0.0f;
    if (d < 1e-6f) { h = 0.0f; return; }
    if (mx == r) h = 60.0f * std::fmod(((g - b) / d + 6.0f), 6.0f);
    else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
    else h = 60.0f * ((r - g) / d + 4.0f);
}

void hsbToRgb(float h, float s, float v, float& r, float& g, float& b) {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float rp = 0, gp = 0, bp = 0;
    if (h < 60) { rp = c; gp = x; }
    else if (h < 120) { rp = x; gp = c; }
    else if (h < 180) { gp = c; bp = x; }
    else if (h < 240) { gp = x; bp = c; }
    else if (h < 300) { rp = x; bp = c; }
    else { rp = c; bp = x; }
    r = rp + m; g = gp + m; b = bp + m;
}

void rgbToCmyk(float r, float g, float b, float& c, float& m, float& y, float& k) {
    k = 1.0f - std::max({r, g, b});
    if (k >= 0.9999f) { c = m = y = 0.0f; k = 1.0f; return; }
    float inv = 1.0f / (1.0f - k);
    c = (1.0f - r - k) * inv;
    m = (1.0f - g - k) * inv;
    y = (1.0f - b - k) * inv;
}

void cmykToRgb(float c, float m, float y, float k, float& r, float& g, float& b) {
    r = (1.0f - c) * (1.0f - k);
    g = (1.0f - m) * (1.0f - k);
    b = (1.0f - y) * (1.0f - k);
}

void rgbToLab(float r, float g, float b, float& L, float& a, float& bb) {
    auto lin = [](float c) { return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f); };
    float lr = lin(std::clamp(r, 0.0f, 1.0f));
    float lg = lin(std::clamp(g, 0.0f, 1.0f));
    float lb = lin(std::clamp(b, 0.0f, 1.0f));
    float X = (0.4124564f * lr + 0.3575761f * lg + 0.1804375f * lb) / 0.95047f;
    float Y = (0.2126729f * lr + 0.7151522f * lg + 0.0721750f * lb);
    float Z = (0.0193339f * lr + 0.1191920f * lg + 0.9503041f * lb) / 1.08883f;
    auto f = [](float t) { return (t > 0.008856f) ? std::cbrt(t) : (7.787f * t + 16.0f / 116.0f); };
    float fx = f(X), fy = f(Y), fz = f(Z);
    L = 116.0f * fy - 16.0f;
    a = 500.0f * (fx - fy);
    bb = 200.0f * (fy - fz);
}

std::string rgbToHex(uint8_t r, uint8_t g, uint8_t b) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", (unsigned)r, (unsigned)g, (unsigned)b);
    return buf;
}

bool hexToRgb(const std::string& hex, uint8_t& r, uint8_t& g, uint8_t& b) {
    std::string s = hex;
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 6) return false;
    unsigned rv = 0, gv = 0, bv = 0;
    if (std::sscanf(s.c_str(), "%02x%02x%02x", &rv, &gv, &bv) != 3) return false;
    r = (uint8_t)rv; g = (uint8_t)gv; b = (uint8_t)bv;
    return true;
}

// ---------- Swatches & Gradients ----------

std::vector<SwatchGroup> defaultSwatchGroups() {
    return {
        {"RGB & Atelier", {
            {"Atelier Blue", 0, 123, 183}, {"Pure Red", 255, 0, 0}, {"Pure Yellow", 255, 255, 0},
            {"Pure Green", 0, 255, 0}, {"Pure Cyan", 0, 255, 255}, {"Pure Blue", 0, 0, 255},
            {"Pure Magenta", 255, 0, 255}, {"White", 255, 255, 255}, {"Black", 0, 0, 0}
        }},
        {"CMYK", {
            {"CMYK Cyan", 0, 174, 239}, {"CMYK Magenta", 236, 0, 140}, {"CMYK Yellow", 255, 242, 0},
            {"CMYK Red", 237, 28, 36}, {"CMYK Green", 0, 166, 81}, {"CMYK Blue", 46, 49, 146}
        }},
        {"Grayscale", {
            {"White", 255, 255, 255}, {"Gray 10%", 230, 230, 230}, {"Gray 25%", 191, 191, 191},
            {"Gray 50%", 128, 128, 128}, {"Gray 75%", 64, 64, 64}, {"Gray 90%", 26, 26, 26}, {"Black", 0, 0, 0}
        }},
        {"Pastel", {
            {"Pastel Rose", 244, 154, 193}, {"Pastel Peach", 253, 198, 137}, {"Pastel Butter", 255, 247, 153},
            {"Pastel Mint", 163, 211, 156}, {"Pastel Sky", 125, 167, 217}, {"Pastel Lavender", 189, 140, 191}
        }},
        {"Dark", {
            {"Deep Crimson", 121, 0, 0}, {"Deep Forest", 0, 88, 38}, {"Deep Navy", 0, 33, 87},
            {"Deep Plum", 75, 0, 73}, {"Deep Teal", 0, 89, 82}, {"Espresso", 54, 47, 45}
        }},
    };
}

std::vector<GradientPreset> defaultGradients() {
    return {
        {"Black to White", {0, 0, 0}, {1, 1, 1}, GRAD_LINEAR},
        {"Atelier Blue", {0.0f, 0.482f, 0.718f}, {0.04f, 0.16f, 0.28f}, GRAD_LINEAR},
        {"Sunset Glow", {0.96f, 0.36f, 0.22f}, {0.98f, 0.80f, 0.30f}, GRAD_LINEAR},
        {"Ocean Depth", {0.06f, 0.68f, 0.76f}, {0.04f, 0.18f, 0.42f}, GRAD_RADIAL},
        {"Forest Canopy", {0.12f, 0.56f, 0.28f}, {0.68f, 0.86f, 0.38f}, GRAD_LINEAR},
        {"Warm Sepia", {0.22f, 0.14f, 0.08f}, {0.92f, 0.84f, 0.70f}, GRAD_LINEAR},
        {"Chrome Steel", {0.18f, 0.20f, 0.24f}, {0.86f, 0.90f, 0.94f}, GRAD_REFLECTED},
        {"Violet Mist", {0.36f, 0.16f, 0.64f}, {0.92f, 0.46f, 0.72f}, GRAD_ANGLE},
    };
}

// ---------- Actions Engine ----------

std::vector<ActionItem> defaultActions() {
    return {
        {"Default Actions", "Auto Enhance", {
            {"image.autoContrast", "Auto Contrast", true},
            {"image.autoColor", "Auto Color", true},
        }},
        {"Default Actions", "Vignette", {
            {"action.vignette", "Apply Radial Vignette", true},
        }},
        {"Default Actions", "Sepia Toning", {
            {"action.sepia", "Sepia Tone (Desaturate + Warm Tint)", true},
        }},
        {"Default Actions", "High-Contrast B&W", {
            {"action.bwContrast", "Black & White + Contrast Boost", true},
        }},
        {"Default Actions", "Atelier Frame", {
            {"action.frame", "Add Atelier Blue Border Frame", true},
        }},
        {"Default Actions", "Studio Relight", {
            {"filter.render.relight", "Relight (Warm Key Lamp)", true},
        }},
    };
}

bool executeActionStep(Doc& d, const std::string& cmdId) {
    if (d.layers.empty()) return false;
    Layer& l = d.cur();
    if (cmdId == "image.autoTone" || cmdId == "image.autoContrast" || cmdId == "image.autoColor") {
        if (l.isAdjust() || l.isFill() || l.isShape() || l.isText()) return false;
        Work w; w.w = l.img.w; w.h = l.img.h; w.px.resize((size_t)w.w * w.h * 4);
        for (size_t i = 0; i < w.px.size(); ++i) w.px[i] = l.img.px[i] / 255.0f;
        if (cmdId == "image.autoTone") MenuImage::autoToneWork(w);
        else if (cmdId == "image.autoContrast") MenuImage::autoContrastWork(w);
        else MenuImage::autoColorWork(w);
        for (size_t i = 0; i < w.px.size(); ++i) l.img.px[i] = to8(w.px[i]);
        return true;
    }
    if (cmdId == "action.vignette") {
        int w = l.img.w, h = l.img.h;
        float cx = w * 0.5f, cy = h * 0.5f, maxR = std::hypot(cx, cy);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float r = std::hypot(x - cx, y - cy) / std::max(1.0f, maxR);
                float v = std::clamp(1.0f - 0.55f * r * r, 0.25f, 1.0f);
                uint8_t* p = l.img.at(x, y);
                p[0] = to8((p[0] / 255.0f) * v);
                p[1] = to8((p[1] / 255.0f) * v);
                p[2] = to8((p[2] / 255.0f) * v);
            }
        return true;
    }
    if (cmdId == "action.sepia") {
        size_t n = (size_t)l.img.w * l.img.h;
        for (size_t i = 0; i < n; ++i) {
            uint8_t* p = &l.img.px[i * 4];
            float y = (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.0f;
            p[0] = to8(y * 1.12f + 0.04f);
            p[1] = to8(y * 0.95f + 0.02f);
            p[2] = to8(y * 0.72f);
        }
        return true;
    }
    if (cmdId == "action.bwContrast") {
        size_t n = (size_t)l.img.w * l.img.h;
        for (size_t i = 0; i < n; ++i) {
            uint8_t* p = &l.img.px[i * 4];
            float y = (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.0f;
            float c = std::clamp((y - 0.5f) * 1.35f + 0.5f, 0.0f, 1.0f);
            p[0] = p[1] = p[2] = to8(c);
        }
        return true;
    }
    if (cmdId == "action.frame") {
        int bw = std::max(4, std::min(d.w, d.h) / 28);
        Layer fl = emptyLayer(d, "Atelier Frame");
        fl.img = Image(d.w, d.h);
        for (int y = 0; y < d.h; ++y)
            for (int x = 0; x < d.w; ++x)
                if (x < bw || x >= d.w - bw || y < bw || y >= d.h - bw) {
                    uint8_t* p = fl.img.at(x, y);
                    p[0] = 0; p[1] = 123; p[2] = 183; p[3] = 255;
                }
        addLayer(d, std::move(fl));
        return true;
    }
    if (cmdId == "filter.render.relight") {
        MenuView::RelightOpts ro; ro.angle = 35; ro.elevation = 40; ro.intensity = 65; ro.ambient = 40; ro.warmth = 25;
        MenuView::applyRelight(l.img, ro);
        return true;
    }
    if (cmdId == "layer.duplicate") { duplicateLayer(d); return true; }
    if (cmdId == "layer.flatten") { flatten(d); return true; }
    if (cmdId == "image.flipH") { MenuImage::flipDocCanvas(d, true); return true; }
    if (cmdId == "image.flipV") { MenuImage::flipDocCanvas(d, false); return true; }
    return false;
}

int playAction(Doc& d, const ActionItem& act) {
    int ran = 0;
    for (const auto& st : act.steps) {
        if (!st.enabled) continue;
        if (executeActionStep(d, st.cmdId)) ++ran;
    }
    return ran;
}

bool saveActionsFile(const std::vector<ActionItem>& list, const std::string& path) {
    std::error_code ec;
    auto parent = u8path(path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream f(u8path(path), std::ios::trunc);
    if (!f) return false;
    for (const auto& a : list) {
        f << "ACTION\t" << a.set << "\t" << a.name << "\n";
        for (const auto& st : a.steps)
            f << "STEP\t" << (st.enabled ? 1 : 0) << "\t" << st.cmdId << "\t" << st.label << "\n";
    }
    return (bool)f;
}

bool loadActionsFile(std::vector<ActionItem>& list, const std::string& path) {
    std::ifstream f(u8path(path));
    if (!f) return false;
    std::vector<ActionItem> loaded;
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string kind;
        if (!std::getline(ss, kind, '\t')) continue;
        if (kind == "ACTION") {
            ActionItem a;
            std::getline(ss, a.set, '\t');
            std::getline(ss, a.name, '\t');
            if (!a.name.empty()) loaded.push_back(std::move(a));
        } else if (kind == "STEP" && !loaded.empty()) {
            ActionStep st;
            std::string en;
            std::getline(ss, en, '\t');
            std::getline(ss, st.cmdId, '\t');
            std::getline(ss, st.label, '\t');
            st.enabled = (en != "0");
            if (!st.cmdId.empty()) loaded.back().steps.push_back(std::move(st));
        }
    }
    if (loaded.empty()) return false;
    list = std::move(loaded);
    return true;
}

// ---------- Brush Presets ----------

std::vector<BrushPreset> defaultBrushPresets() {
    return {
        {"Soft Round", 48.0f, 0.0f, 1.0f, 0.12f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.15f},
        {"Hard Round", 24.0f, 1.0f, 1.0f, 0.10f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.10f},
        {"Airbrush Soft", 90.0f, 0.0f, 0.35f, 0.08f, 0.0f, 1.0f, 0.0f, 0.0f, 0.15f, 0.25f},
        {"Ink Pen", 8.0f, 0.95f, 1.0f, 0.06f, 0.0f, 1.0f, 0.0f, 0.1f, 0.0f, 0.45f},
        {"Flat Chisel", 40.0f, 0.90f, 1.0f, 0.08f, 35.0f, 0.32f, 0.0f, 0.0f, 0.0f, 0.15f},
        {"Charcoal Grain", 36.0f, 0.45f, 0.85f, 0.22f, 15.0f, 0.65f, 0.18f, 0.25f, 0.20f, 0.05f},
        {"Spatter Spray", 18.0f, 0.75f, 0.90f, 0.45f, 0.0f, 0.90f, 0.85f, 0.45f, 0.30f, 0.0f},
        {"Detail Pencil", 3.0f, 1.0f, 1.0f, 0.05f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    };
}

// ---------- Timeline Frame Animation ----------

void captureTimelineFrame(const Doc& d, TimelineFrame& f, const std::string& name) {
    f.name = name;
    f.layerVisible.resize(d.layers.size());
    for (size_t i = 0; i < d.layers.size(); ++i) f.layerVisible[i] = d.layers[i].visible;
}

void applyTimelineFrame(Doc& d, const TimelineFrame& f) {
    for (size_t i = 0; i < d.layers.size() && i < f.layerVisible.size(); ++i)
        d.layers[i].visible = f.layerVisible[i];
}

// ---------- Workspace Presets ----------

void applyWorkspacePreset(PanelState& ps, int wsIndex) {
    ps.workspace = std::clamp(wsIndex, 0, 5);
    ps.history = ps.actions = ps.channels = ps.color = ps.swatches = ps.gradients = ps.patterns = false;
    ps.brushes = ps.brushSettings = ps.glyphs = ps.charStyles = ps.paraStyles = false;
    ps.info = ps.histogram = ps.navigator = ps.propertiesExtra = ps.adjustments = false;
    ps.shapes = ps.cloneSource = ps.measurementLog = ps.notes = ps.toolPresets = ps.timeline = ps.modifierKeys = false;
    ps.showOptionsBar = true;
    ps.showToolsStrip = true;
    switch (ps.workspace) {
    case 0: // Essentials
        ps.color = true; ps.swatches = true; ps.adjustments = true; break;
    case 1: // Photography
        ps.histogram = true; ps.navigator = true; ps.info = true; ps.adjustments = true; ps.history = true; break;
    case 2: // Painting
        ps.swatches = true; ps.brushes = true; ps.brushSettings = true; ps.navigator = true; break;
    case 3: // Pixel Art
        ps.swatches = true; ps.navigator = true; ps.info = true; break;
    case 4: // Graphic and Web
        ps.swatches = true; ps.gradients = true; ps.glyphs = true; ps.shapes = true; break;
    case 5: // Motion
        ps.timeline = true; ps.history = true; break;
    }
}

// ---------- Help Menu Search (after PhotoCraft crates/ui-egui/src/menus/search.rs) ----------

static std::string toLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return out;
}

static std::string trimStr(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

// after PhotoCraft (crates/ui-egui/src/menus/search.rs search_rank_in)
int helpSearchRank(const std::string& query, const std::string& label, const std::string& path) {
    std::string q = toLowerAscii(trimStr(query));
    if (q.empty()) return -1;
    std::string l = toLowerAscii(label);
    if (l.rfind(q, 0) == 0) return 0;
    // Any word in label starts with q
    bool wordStart = true;
    for (size_t i = 0; i < l.size(); ++i) {
        unsigned char c = (unsigned char)l[i];
        bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (alnum) {
            if (wordStart && l.compare(i, q.size(), q) == 0) return 1;
            wordStart = false;
        } else {
            wordStart = true;
        }
    }
    if (l.find(q) != std::string::npos) return 2;
    std::string p = toLowerAscii(path);
    if (p.find(q) != std::string::npos) return 3;
    return -1;
}

std::vector<int> helpSearchEntries(const std::vector<HelpMenuEntry>& items, const std::string& query) {
    std::string q = trimStr(query);
    if (q.empty()) return {};
    struct Hit { int rank; int idx; };
    std::vector<Hit> hits;
    for (int i = 0; i < (int)items.size(); ++i) {
        int r = helpSearchRank(q, items[i].label, items[i].path);
        if (r >= 0) hits.push_back({r, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        return a.rank != b.rank ? a.rank < b.rank : a.idx < b.idx;
    });
    std::vector<int> out;
    for (const auto& h : hits) {
        if ((int)out.size() >= HELP_SEARCH_MAX) break;
        out.push_back(h.idx);
    }
    return out;
}

std::string buildSystemInfoText(const std::string& appVersion, const std::string& glVendor,
                                const std::string& glRenderer, const std::string& glVersion,
                                const std::string& sdlVersion, const std::string& imguiVersion,
                                int cpuCores, const Doc* activeDoc) {
    std::ostringstream ss;
    ss << "Atelier Chimera " << appVersion << "\n"
       << "Platform: Windows x64 (C++17 / SDL2 / OpenGL 3 / Dear ImGui)\n"
       << "CPU Logical Cores: " << std::max(1, cpuCores) << "\n"
       << "OpenGL Vendor:   " << (glVendor.empty() ? "Unknown" : glVendor) << "\n"
       << "OpenGL Renderer: " << (glRenderer.empty() ? "Unknown" : glRenderer) << "\n"
       << "OpenGL Version:  " << (glVersion.empty() ? "Unknown" : glVersion) << "\n"
       << "SDL2 Version:    " << sdlVersion << "\n"
       << "Dear ImGui:      " << imguiVersion << "\n";
    if (activeDoc && activeDoc->w > 0 && activeDoc->h > 0) {
        ss << "\nActive Document:\n"
           << "  Canvas: " << activeDoc->w << " x " << activeDoc->h << " px @ " << (int)std::lround(activeDoc->dpi) << " PPI\n"
           << "  Bit Depth: " << activeDoc->bitDepth << "-bit/channel\n"
           << "  Layers: " << activeDoc->layers.size()
           << "  Groups: " << activeDoc->groups.size()
           << "  Channels: " << activeDoc->channels.size()
           << "  Guides: " << activeDoc->guides.size() << "\n";
    }
    return ss.str();
}

} // namespace Panels
