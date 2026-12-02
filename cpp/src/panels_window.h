// Chimera - Window menu & Panels (History, Actions, Channels, Color, Swatches,
// Gradients, Patterns, Brushes, Brush Settings, Glyphs, Styles, Info, Histogram,
// Navigator, Properties, Adjustments, Shapes, Clone Source, Measurement Log, Notes,
// Tool Presets, Timeline, Modifier Keys, Workspaces & Themes),
// after PhotoCraft (crates/ui-egui/src/panels/*, crates/engine/src/actions_cmds.rs).
#pragma once
#include "doc.h"
#include <array>
#include <string>
#include <vector>

namespace Panels {

// ---- Histogram (after PhotoCraft panels/histogram_panel.rs) ----
struct HistChannelStats {
    uint32_t bins[256] = {};
    uint32_t maxBin = 1;
    double mean = 0.0;
    double stdDev = 0.0;
    int median = 0;
    uint64_t pixels = 0;
};
struct HistogramData {
    HistChannelStats r, g, b, lum;
};
HistogramData computeHistogram(const Image& img, const std::vector<uint8_t>* sel = nullptr);

// ---- Color conversions (Color & Info panels) ----
void rgbToHsb(float r, float g, float b, float& h, float& s, float& v);
void hsbToRgb(float h, float s, float v, float& r, float& g, float& b);
void rgbToCmyk(float r, float g, float b, float& c, float& m, float& y, float& k);
void cmykToRgb(float c, float m, float y, float k, float& r, float& g, float& b);
void rgbToLab(float r, float g, float b, float& L, float& a, float& bb);
std::string rgbToHex(uint8_t r, uint8_t g, uint8_t b);
bool hexToRgb(const std::string& hex, uint8_t& r, uint8_t& g, uint8_t& b);

// ---- Swatches & Gradients (after PhotoCraft panels/swatches_ui.rs) ----
struct Swatch { std::string name; uint8_t r, g, b; };
struct SwatchGroup { std::string name; std::vector<Swatch> items; };
std::vector<SwatchGroup> defaultSwatchGroups();

struct GradientPreset {
    std::string name;
    float c1[3];
    float c2[3];
    int style = GRAD_LINEAR;
};
std::vector<GradientPreset> defaultGradients();

// ---- Actions Engine (after PhotoCraft crates/engine/src/actions_cmds.rs & panels/actions.rs) ----
struct ActionStep {
    std::string cmdId;
    std::string label;
    bool enabled = true;
};
struct ActionItem {
    std::string set = "Default Actions";
    std::string name;
    std::vector<ActionStep> steps;
};
std::vector<ActionItem> defaultActions();
bool executeActionStep(Doc& d, const std::string& cmdId);
int playAction(Doc& d, const ActionItem& act);
bool saveActionsFile(const std::vector<ActionItem>& list, const std::string& path);
bool loadActionsFile(std::vector<ActionItem>& list, const std::string& path);

// ---- Brush Settings & Presets (after PhotoCraft panels/brush_panel.rs) ----
struct BrushPreset {
    std::string name;
    float size = 40.0f;
    float hardness = 0.8f;
    float opacity = 1.0f;
    float spacing = 0.15f;
    float angle = 0.0f;
    float roundness = 1.0f;
    float scatter = 0.0f;
    float sizeJitter = 0.0f;
    float opacityJitter = 0.0f;
    float smoothing = 0.1f;
};
std::vector<BrushPreset> defaultBrushPresets();

// ---- Timeline Frame Animation (after PhotoCraft panels/timeline_ui.rs) ----
struct TimelineFrame {
    std::string name;
    float delaySec = 0.25f;
    std::vector<bool> layerVisible;
};
void captureTimelineFrame(const Doc& d, TimelineFrame& f, const std::string& name);
void applyTimelineFrame(Doc& d, const TimelineFrame& f);

// ---- Clone Source (5 slots) ----
struct CloneSlot {
    float offX = 0.0f, offY = 0.0f;
    float scale = 100.0f;
    float rotation = 0.0f;
    bool set = false;
};

// ---- Tool Presets ----
struct ToolPreset {
    std::string name;
    int toolId = 0;
    float size = 40.0f, hardness = 0.8f, opacity = 1.0f;
};

// ---- Panel Visibility & Workspaces ----
struct PanelState {
    bool history = false;
    bool actions = false;
    bool channels = false;
    bool color = false;
    bool swatches = false;
    bool gradients = false;
    bool patterns = false;
    bool brushes = false;
    bool brushSettings = false;
    bool glyphs = false;
    bool charStyles = false;
    bool paraStyles = false;
    bool info = false;
    bool histogram = false;
    bool navigator = false;
    bool propertiesExtra = false;
    bool adjustments = false;
    bool shapes = false;
    bool cloneSource = false;
    bool measurementLog = false;
    bool notes = false;
    bool toolPresets = false;
    bool timeline = false;
    bool modifierKeys = false;
    bool artboards = false;
    bool showOptionsBar = true;
    bool showToolsStrip = true;
    int workspace = 0; // 0 Essentials, 1 Photography, 2 Painting, 3 Pixel Art, 4 Graphic & Web, 5 Motion
    bool workspaceLocked = false;
    int theme = 0;     // 0 Atelier Dark, 1 Medium Gray, 2 Deep Obsidian, 3 Studio Light
};

void applyWorkspacePreset(PanelState& ps, int wsIndex);

// ---- Help Menu: Live Search (after PhotoCraft crates/ui-egui/src/menus/search.rs) ----
struct HelpMenuEntry {
    std::string id;
    std::string path;      // e.g. "Image > Adjustments"
    std::string label;
    std::string shortcut;
};
constexpr int HELP_SEARCH_MAX = 15;
// 0 prefix of label, 1 prefix of word in label, 2 substring in label, 3 substring in path, -1 no match
int helpSearchRank(const std::string& query, const std::string& label, const std::string& path);
std::vector<int> helpSearchEntries(const std::vector<HelpMenuEntry>& items, const std::string& query);
std::string buildSystemInfoText(const std::string& appVersion, const std::string& glVendor,
                                const std::string& glRenderer, const std::string& glVersion,
                                const std::string& sdlVersion, const std::string& imguiVersion,
                                int cpuCores, const Doc* activeDoc);

} // namespace Panels
