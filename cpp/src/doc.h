// Chimera - the document: layers (each with its own size, position and an optional mask), a selection and
// undo. Pixels are 8-bit RGBA, straight alpha; masks and the selection are 8-bit (255 = shown / selected).
#pragma once
#include "shape.h"
#include "text.h"
#include "adjust.h"
#include "layerfx.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// fast float -> byte (std::lround is slow with MSVC, and every pixel goes through this)
inline float fround(float v) { return (float)(int)(v + (v >= 0 ? 0.5f : -0.5f)); }
inline uint8_t to8(float v) { v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); return (uint8_t)(int)(v * 255.0f + 0.5f); }

struct Rect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;           // x1, y1 exclusive
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    Rect clip(int w, int h) const;
    Rect unite(const Rect& o) const;
};

// A user-created web slice in document pixel coordinates.
struct Slice {
    int id = 0;
    Rect rect;
    std::string name;
};

struct NamedPath {
    std::string name;
    BezierPath path;
};
struct ClippingPath {
    std::string name;
    float flatness = 0;
};

// An artboard is a named region owned by a layer group.
// after PhotoCraft (crates/doc/src/lib.rs Artboard / ArtboardBackground)
struct Artboard {
    Rect rect;
    std::string name;
    int background = 0;                          // ARTBOARD_WHITE..ARTBOARD_CUSTOM
    int groupId = 0;
    std::string preset;                          // preset name, "" = Custom
    float customColor[3] = {1.0f, 1.0f, 1.0f};   // RGB for ARTBOARD_CUSTOM
};
struct LayerGroup {
    int id = 0, parentId = 0, stackIndex = 0;
    std::string name = "Group";
    float opacity = 1.0f;
    int blend = 0;
    bool visible = true, expanded = false, hasMask = false, maskOn = true, passThrough = true, locked = false;
    bool preventAutoNest = false;                // Lock > Prevent Auto-Nesting (after PhotoCraft locks.artboard)
    int knockout = 0;
    std::vector<uint8_t> mask;
    // a group's layer style and Blending Options, as a layer's (Photoshop styles groups too): the group renders
    // isolated, then its effects and Blend If apply to the merged result
    std::vector<LayerEffect> effects;
    bool effectsOn = true;
    float fillOpacity = 1.0f;
    bool blendInterior = false, transparencyShapes = true;
    uint8_t blendIf[4][2][4] = {{{0, 0, 255, 255}, {0, 0, 255, 255}}, {{0, 0, 255, 255}, {0, 0, 255, 255}},
                                {{0, 0, 255, 255}, {0, 0, 255, 255}}, {{0, 0, 255, 255}, {0, 0, 255, 255}}};
};

struct LayerTreeEntry { bool group = false; int id = 0, layerIndex = -1, depth = 0; std::vector<int> path; };

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> px;                     // RGBA
    Image() = default;
    Image(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_ * 4, 0) {}
    uint8_t* at(int x, int y) { return &px[((size_t)y * w + x) * 4]; }
    const uint8_t* at(int x, int y) const { return &px[((size_t)y * w + x) * 4]; }
};

// a fill layer: Solid Colour, Gradient or Pattern (PhotoCraft's fill layers, crates/doc/src/effects.rs).
// It has no pixels of its own to paint: they're drawn from these settings (renderFill) over the whole canvas, and its
// mask says where it shows
enum FillKind { FILL_NONE, FILL_SOLID, FILL_GRADIENT, FILL_PATTERN };
enum KnockoutKind { KNOCKOUT_NONE, KNOCKOUT_SHALLOW, KNOCKOUT_DEEP };
enum GradStyle { GRAD_LINEAR, GRAD_RADIAL, GRAD_ANGLE, GRAD_REFLECTED, GRAD_DIAMOND, GRAD_COUNT };
struct Fill {
    int kind = FILL_NONE;
    float colour[3] = {0.0f, 0.482f, 0.718f};    // solid; the gradient's start
    float colour2[3] = {1, 1, 1};                // the gradient's end
    int style = GRAD_LINEAR;
    float angle = 90;                            // degrees, counter-clockwise from 3 o'clock
    float scale = 1;                             // 0.1..10 (1: the canvas / 100%)
    bool reverse = false;
    std::string pattern;                         // pattern name for FILL_PATTERN
    float phase[2] = {0, 0};                     // pattern offset in pixels
    bool link = true;                            // Link with Layer
    std::string save() const;
    bool load(const std::string& blob);
};
const char* gradStyleName(int s);
const Image* findFxPattern(const std::string& name);

// Unified filter record used by Filter dialogs, Last Filter (Ctrl+F), and non-destructive Smart Filters.
// after PhotoCraft (crates/doc/src/lib.rs SmartFilter)
struct FilterRecord {
    std::string id;         // PhotoCraft command id, e.g. "filter.blur.surfaceBlur"
    std::string label;      // Display / history name, e.g. "Surface Blur"
    float pf[16] = {};      // Float parameters
    int pi[16] = {};        // Int / enum parameters
    bool pb[8] = {};        // Bool parameters
    uint8_t fg[3] = {0, 0, 0};
    uint8_t bg[3] = {255, 255, 255};
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<float> extraF;
    std::vector<int> extraI;
    std::string extraStr;

    bool valid() const { return !id.empty(); }
};

struct SmartFilter {
    FilterRecord rec;
    int blend = 0;          // BlendMode (BM_Normal = 0)
    float opacity = 1.0f;   // 0..1
    bool visible = true;
};

struct Layer {
    std::string name = "Layer";
    Image img;
    int x = 0, y = 0;                            // where its top-left sits on the canvas
    std::vector<uint8_t> mask;                   // same size as img when hasMask; 255 reveals, 0 hides
    bool hasMask = false, maskOn = true;
    BezierPath vectorMaskPath;
    std::vector<uint8_t> vectorMaskRaster;        // canvas-sized coverage derived from vectorMaskPath
    int vectorMaskWidth = 0, vectorMaskHeight = 0;
    bool hasVectorMask = false, vectorMaskOn = true, vectorMaskLinked = true, vectorMaskInverted = false;
    float vectorMaskDensity = 1.0f, vectorMaskFeather = 0.0f;
    bool visible = true;
    bool locked = false;                         // Layer > Lock Layers
    bool preventAutoNest = false;                // Lock > Prevent Auto-Nesting (after PhotoCraft locks.artboard)
    int linkGroup = 0;                           // Layer > Link Layers (0 = unlinked)
    float opacity = 1.0f;
    int blend = 0;                               // a BlendMode
    int knockout = KNOCKOUT_NONE;                // Photoshop Advanced Blending knockout depth
    int label = 0;                               // its colour tag, PhotoCraft's set (0 = none; see labelName)
    Adjustment adj;                              // an adjustment layer: no pixels of its own, it changes what's below
    bool isAdjust() const { return adj.kind != ADJ_NONE; }
    bool clip = false;                           // a clipping mask: it only shows where the layer below it (its base) does
    bool frame = false;                           // a shape layer used as an image placeholder and clip base
    int groupId = 0;                              // direct parent group; zero means a root layer
    Fill fill;                                   // a fill layer (Solid Colour, Gradient): its pixels come from these
    bool isFill() const { return fill.kind != FILL_NONE; }
    Shape shape;                                 // a shape layer (a fill layer only inside its shape, and its stroke)
    bool isShape() const { return shape.kind != SHAPE_NONE; }
    Text text; bool hasText = false;             // a text layer (a fill layer only where its letters are)
    bool isText() const { return hasText; }
    uint8_t maskAt(int lx, int ly) const { return hasMask && maskOn ? mask[(size_t)ly * img.w + lx] : 255; }
    uint32_t uid = 0;                            // a stable id (layer comps find layers by it); 0 = not given yet
    // its layer style (Photoshop's layer effects, layerfx.h) and the Blending Options that go with it
    std::vector<LayerEffect> effects;
    bool effectsOn = true;                       // the Layers panel's eye on "Effects"
    float fillOpacity = 1.0f;                    // Fill: the layer's own pixels only, not its effects
    bool blendInterior = false;                  // Blend Interior Effects as Group
    bool transparencyShapes = true;              // Transparency Shapes Layer
    // Blending Options > Blend If, after PhotoCraft (crates/doc/src/blend_if.rs): per channel (0 Gray, 1 R, 2 G, 3 B),
    // This Layer and Underlying Layer ranges as Photoshop stores them: black low, black high, white low, white high
    // (0..255). Below the black point or above the white point is hidden; across a split point it fades.
    uint8_t blendIf[4][2][4] = {{{0, 0, 255, 255}, {0, 0, 255, 255}}, {{0, 0, 255, 255}, {0, 0, 255, 255}},
                                {{0, 0, 255, 255}, {0, 0, 255, 255}}, {{0, 0, 255, 255}, {0, 0, 255, 255}}};
    bool blendIfDefault() const {
        for (const auto& ch : blendIf) for (const auto& r : ch) if (r[0] || r[1] || r[2] != 255 || r[3] != 255) return false;
        return true;
    }
    uint8_t vectorMaskAt(int x, int y) const {
        if (!hasVectorMask || !vectorMaskOn) return 255;
        if (x < 0 || y < 0 || x >= vectorMaskWidth || y >= vectorMaskHeight ||
            vectorMaskRaster.size() != (size_t)vectorMaskWidth * vectorMaskHeight) return 0;
        return vectorMaskRaster[(size_t)y * vectorMaskWidth + x];
    }
    // Non-destructive Smart Object / Smart Filters, after PhotoCraft (crates/doc/src/lib.rs SmartObject/SmartFilter)
    bool isSmart = false;
    std::string smartLinkedPath;                 // non-empty when placed via File > Place Linked
    Image smartSrc;                              // original unfiltered pixels (same size as img)
    std::vector<SmartFilter> smartFilters;       // bottom-to-top non-destructive filter stack
    bool smartFiltersEnabled = true;             // master toggle for the whole smart filter stack
    bool hasFilterMask = false, filterMaskOn = true;
    std::vector<uint8_t> filterMask;             // same size as smartSrc when hasFilterMask; 255 = filtered, 0 = unfiltered
    uint8_t combinedMaskAt(int lx, int ly, int x, int y) const {
        const uint8_t pixel = hasMask && maskOn ? mask[(size_t)ly * img.w + lx] : 255;
        return (uint8_t)((pixel * vectorMaskAt(x, y) + 127) / 255);
    }
};

// ---- layer comps (Window > Layer Comps), after PhotoCraft (crates/doc/src/comps.rs, engine/src/cmd/comps_cmds.rs):
// per layer (and group) its visibility, position and appearance; three flags choose what applying a comp restores
struct CompAppearance { int blend = 0; float opacity = 1, fillOpacity = 1; bool effectsOn = true; std::vector<LayerEffect> effects; };
struct CompLayerState {
    uint32_t key = 0;                            // a layer's uid, or a group's id when group is set
    bool group = false;
    int visible = -1;                            // -1 not recorded, 0 hidden, 1 shown
    bool hasPosition = false; int x = 0, y = 0;  // the top-left of its content (an artboard: its board)
    bool hasAppearance = false; CompAppearance appearance;
};
struct LayerComp {
    uint32_t id = 0;                             // never 0 (Photoshop's Last Document State)
    std::string name, comment;
    bool applyVisibility = true, applyPosition = true, applyAppearance = true;
    std::vector<CompLayerState> states;
};

// File > File Info metadata, after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs)
struct FileInfo {
    std::string title, author, authorTitle, description, copyright, copyrightUrl;
    std::vector<std::string> keywords;
    int copyrightStatus = 0;                     // 0 unknown, 1 copyrighted, 2 publicDomain
    bool hasAny() const {
        return !title.empty() || !author.empty() || !authorTitle.empty() || !description.empty() ||
               !copyright.empty() || !copyrightUrl.empty() || !keywords.empty() || copyrightStatus != 0;
    }
};

// Saved alpha / spot channel (Channels panel, Select > Save/Load Selection, Image > Calculations)
struct AlphaChannel {
    std::string name = "Alpha 1";
    int w = 0, h = 0;
    std::vector<uint8_t> px;                     // w * h, 255 = selected/white
    bool visible = false;
    bool isSpot = false;
    float opacity = 0.5f;
    float color[3] = {1.0f, 0.0f, 0.0f};         // rubylith overlay colour
};

// Document guide line (View > Guides)
struct DocGuide {
    bool vertical = false;
    float pos = 0.0f;                            // canvas pixels
};

// Image > Variables & Data Sets, after PhotoCraft (crates/doc/src/variables.rs)
struct VarDef {
    std::string name;
    int layerIndex = 0;
    int kind = 0;                                // 0 Visibility, 1 TextReplacement, 2 PixelReplacement
};
struct DataSet {
    std::string name;
    std::vector<std::pair<std::string, std::string>> values; // (variableName, valueStr)
};

// Image > Analysis > Measurement Scale
struct MeasureScale {
    float pixelLength = 1.0f;
    float logicalLength = 1.0f;
    std::string units = "px";
};

enum DocColorMode {
    MODE_RGB = 0, MODE_GRAYSCALE, MODE_CMYK, MODE_LAB, MODE_INDEXED, MODE_BITMAP, MODE_DUOTONE, MODE_MULTICHANNEL
};

struct Doc {
    int w = 0, h = 0;
    float dpi = 72.0f;                           // physical resolution for print-sized crop output
    int colorMode = MODE_RGB;                    // Image > Mode
    int bitDepth = 8;                            // 8, 16, or 32 bits/channel
    // Document ICC colour profile (after PhotoCraft crates/doc/src/lib.rs icc_profile, persisted in ICC1)
    std::string iccProfileId = "srgb";           // "srgb", "display-p3", "adobe-rgb-compat", ..., "none", or "custom"
    std::string iccProfileName = "sRGB IEC61966-2.1";
    std::vector<uint8_t> iccProfileBytes;        // raw ICC profile bytes when external .icc/.icm is assigned
    FileInfo fileInfo;                           // File > File Info metadata (persisted in FIN1)
    std::vector<AlphaChannel> channels;          // saved alpha & spot channels
    std::vector<DocGuide> guides;                // View > Guides
    bool guidesLocked = false;
    std::vector<VarDef> varDefs;                 // Image > Variables > Define
    std::vector<DataSet> dataSets;               // Image > Variables > Data Sets
    int activeDataSet = -1;
    MeasureScale measureScale;                   // Image > Analysis > Set Measurement Scale
    std::vector<Layer> layers;                   // bottom first
    int active = 0;
    bool editMask = false;                       // painting / filters go to the active layer's mask
    std::vector<uint8_t> sel;                    // canvas-sized; empty() = nothing selected (everything is fair game)
    std::vector<Slice> slices;                   // user slices used by the Slice tools and image export
    std::vector<Artboard> artboards;             // named regions attached to layer groups
    std::vector<LayerGroup> groups;               // group nodes; parentId and stackIndex place them in the layer tree
    std::string path;                            // where it was opened from / saved to
    // the marks on it (PhotoCraft's Color Sampler, Count, Note and Ruler tools): not part of the picture
    struct Mark { float x = 0, y = 0; std::string text; };
    std::vector<Mark> samplers, counts, notes;
    float ruler[4] = {0, 0, 0, 0}; bool hasRuler = false;
    BezierPath workPath;                         // the Pen tools' path (Photoshop's Work Path)
    std::vector<NamedPath> paths;                // saved paths shown in the Paths panel
    ClippingPath clippingPath;                   // an empty name means no clipping path is set
    // the History Brush's source: the layers as they were when it opened (or Set Source); shared, so undo's copies
    // of the document don't copy it
    std::shared_ptr<const std::vector<Layer>> historyState;
    GlobalLight light;                           // Layer Style's Use Global Light
    std::vector<LayerComp> comps;                // Window > Layer Comps
    uint32_t lastAppliedComp = 0;                // 0 none
    bool hasLastDocumentState = false; LayerComp lastDocumentState;   // the layout before the first comp was applied
    bool dirty = false;

    Layer& cur() { return layers[active]; }
    bool hasSel() const { return !sel.empty(); }
    uint8_t selAt(int x, int y) const { return sel.empty() ? 255 : sel[(size_t)y * w + x]; }
    Rect selBounds() const;
};

// ---- building and changing documents
Doc newDoc(int w, int h, bool white);
Layer emptyLayer(const Doc& d, const std::string& name);
void addLayer(Doc& d, Layer l);                  // above the active one, and makes it active
void addFillLayer(Doc& d, const Fill& f);        // above the active one, masked to the selection when there is one
void renderFill(const Doc& d, Layer& l);         // a fill layer's pixels from its settings (canvas-sized); shapes too
bool rebuildVectorMask(Layer& layer, int canvasWidth, int canvasHeight);
bool addVectorMaskFromPath(Doc& d, const BezierPath& path, std::string& error);
bool rasterizeVectorMask(Layer& layer);
void addShapeLayer(Doc& d, const Shape& s, const Fill& f);   // above the active one, named "Rectangle 1"...
void addTextLayer(Doc& d, const Text& t, const Fill& f);     // above the active one, named by its words
std::string textLayerName(const std::string& text);
int clipBase(const Doc& d, int i);               // the layer a clipped layer i is clipped to (i itself when it isn't)
void deleteLayer(Doc& d);
void duplicateLayer(Doc& d);
void moveLayer(Doc& d, int dir);                 // +1 up, -1 down
bool groupLayers(Doc& d, const std::vector<int>& layers);
bool ungroupActiveLayer(Doc& d);
std::vector<LayerTreeEntry> layerTreeWalk(const Doc& d);
std::vector<int> layerPath(const Doc& d, int layerIndex);
std::vector<int> groupPath(const Doc& d, int groupId);
bool layerShown(const Doc& d, int layerIndex); // the layer and each containing group are visible
int maxGroupDepth(const Doc& d);
bool groupLocked(const Doc& d, int groupId);
void moveGroupContents(Doc& d, int groupId, int dx, int dy);
bool moveLayerContents(Doc& d, Layer& layer, int dx, int dy);

// ---- document paths, after PhotoCraft (crates/engine/src/cmd/vector_cmds/paths.rs)
bool saveWorkPath(Doc& d, const std::string& name, std::string& err);
bool duplicateSavedPath(Doc& d, const std::string& source, const std::string& name, std::string& err);
bool renameSavedPath(Doc& d, const std::string& source, const std::string& name, std::string& err);
bool deletePath(Doc& d, const std::string& name, std::string& err);
bool setClippingPath(Doc& d, const std::string& name, float flatness, std::string& err);
void clearClippingPath(Doc& d);

// ---- layer styles (layerfx.cpp)
struct FxPatternRef { std::string name; Image img; };   // a copy: the app's list may move
void setEffectPatterns(const std::vector<FxPatternRef>& patterns);   // the patterns Pattern Overlay & co. can use
// a group's style: effects, Fill below 100 % or Blend If (any of them makes the group render isolated)
bool groupHasStyle(const LayerGroup& g);
void groupStyleToLayer(const LayerGroup& g, Layer& l);     // its blend, opacity, Fill, effects and Blend If onto a layer
void layerStyleToGroup(const Layer& l, LayerGroup& g);     // and back (the Layer Style dialog edits a group this way)
bool layerHasEffects(const Layer& l);            // an enabled effect, and the layer's effects switched on
int effectsMargin(const Layer& l);               // how far its effects reach past its pixels
// the layer and its effects composited onto buf (float RGBA, straight alpha, over r); cov: a clipped layer's base
void drawLayerWithEffects(const Layer& l, std::vector<float>& buf, Rect r, const GlobalLight& light, const float* cov);
void rasterizeLayerStyle(const Doc& d, Layer& l);
// Blend If (PhotoCraft blend_if.rs / compose composite.rs): how much of a pixel at level v (0..255) a range lets show,
// a channel value on Blend If's scale, Photoshop's Gray, and how much of a layer's pixel shows over the one beneath
// (this / under: straight RGBA 0..1, or null where there's nothing)
float blendIfRangeWeight(const uint8_t r[4], float v);
float blendIfLevel(float x);
float blendIfGray(float r, float g, float b);
float blendIfWeight(const Layer& l, const float* thisPx, const float* underPx);   // bake its effects (and Fill) into canvas-sized pixels; merges do this too

// ---- artboards, after PhotoCraft (crates/engine/src/cmd/artboard_cmds.rs and ui-egui/src/tools/artboard_tool.rs).
// A board is a group (Doc::artboards[i].groupId) masked to its rect, with a "Background" rectangle at its base.
// The canvas only ever grows to hold every board; a board past the origin shifts the whole document instead.
struct ArtboardPreset { const char* name; int w, h; };
extern const ArtboardPreset ARTBOARD_PRESETS[];
extern const int ARTBOARD_PRESET_COUNT;
constexpr int ARTBOARD_GAP = 100;          // between a board and the one a "+" button adds beside it
constexpr int ARTBOARD_MAX_SIDE = 16384;   // the canvas never grows past this
enum { ARTBOARD_WHITE, ARTBOARD_BLACK, ARTBOARD_BLUE, ARTBOARD_TRANSPARENT, ARTBOARD_CUSTOM, ARTBOARD_BACKGROUND_COUNT };
enum { ARTBOARD_TOP, ARTBOARD_RIGHT, ARTBOARD_BOTTOM, ARTBOARD_LEFT };
enum ArtboardRearrangeLayout { AB_LAYOUT_GRID_ROW, AB_LAYOUT_GRID_COL, AB_LAYOUT_ROW, AB_LAYOUT_COL };
// r with handle (hx, hy) dragged by (dx, dy): -1 the left/top edge, 1 the right/bottom, 0 neither. An edge dragged
// past the opposite one flips the board, which never gets narrower than a pixel. Keep: a corner keeps proportions.
Rect artboardResized(Rect r, int hx, int hy, int dx, int dy);
Rect artboardResizedKeep(Rect r, int hx, int hy, int dx, int dy);
int findArtboardPreset(const std::string& name);            // preset index or -1
std::string nextArtboardName(const Doc& d);                 // the first free "Artboard n"
int artboardAt(const Doc& d, float x, float y);             // the topmost board under a point, -1 none
int artboardByGroupId(const Doc& d, int groupId);           // board index owning groupId, -1 none
int artboardOfLayer(const Doc& d, int layerIndex);          // the board a layer sits in (any depth), -1 none
int artboardBackgroundLayer(const Doc& d, int board);       // its "Background" rectangle layer, -1 none
// a bigger canvas (w x h) with everything (layers, masks, boards, slices, marks, the selection) moved by (dx, dy)
bool growCanvas(Doc& d, int w, int h, int dx, int dy);
// grow the canvas to hold every board (and extra, when given); sx, sy: how far everything moved right/down
bool fitCanvasToArtboards(Doc& d, const Rect* extra, int& sx, int& sy);
void setArtboardMask(Doc& d, int board);                    // the group's mask from the board's rect
int newArtboard(Doc& d, Rect r, int background);            // its index (the canvas grows to hold it), -1 refused
int newArtboardEx(Doc& d, Rect r, int background, const std::string& name = "", const std::string& preset = "",
                  const float customRgb[3] = nullptr, bool takeBackground = false);
void setArtboardBackground(Doc& d, int board, int background, const float customRgb[3] = nullptr);
bool setArtboardBackgrounds(Doc& d, const std::vector<int>& boards, int background, const float customRgb[3] = nullptr);
bool setArtboardPreset(Doc& d, int board, const std::string& presetName);
bool setArtboardRect(Doc& d, int board, Rect r, bool moveContents);
Rect artboardBesideRect(const Doc& d, int board, int side); // same size, a gap away, past any board in the way
int addArtboardBeside(Doc& d, int board, int side, bool duplicate);   // the new board's index, -1 refused
int duplicateArtboard(Doc& d, int board, bool inPlace = false);       // after artboard_cmds.rs place_copy
bool deleteArtboard(Doc& d, int board, bool keepLayers = false);
bool moveArtboardOrder(Doc& d, int fromIndex, int toIndex);
int artboardFromGroup(Doc& d, int groupId, int background = ARTBOARD_WHITE, const float customRgb[3] = nullptr, const std::string& preset = "");
void artboardFromLayersDefaults(const Doc& d, const std::vector<int>& layerIndices, std::string& outName, int& outW, int& outH);
int artboardFromLayers(Doc& d, const std::vector<int>& layerIndices, const std::string& name = "", int width = 0, int height = 0,
                       int background = ARTBOARD_WHITE, const float customRgb[3] = nullptr);
// Align/Distribute artboards (edge: 0=Top, 1=VCenter, 2=Bottom, 3=Left, 4=HCenter, 5=Right)
int alignArtboards(Doc& d, const std::vector<int>& boards, int edge);
int distributeArtboards(Doc& d, const std::vector<int>& boards, bool vertical);
bool rearrangeArtboards(Doc& d, int layout, int columns, int spacing);
// Move-tool auto-nesting & Layers-panel relative position preservation
std::vector<int> autoNestLayersToArtboards(Doc& d, const std::vector<int>& layerIndices);
bool reparentLayerKeepRelative(Doc& d, int layerIndex, int targetGroupId, bool keepRelativePosition);
int clearSelectedArtboardGuides(Doc& d, int board);
bool shrinkwrapCanvasToArtboards(Doc& d);
bool makeArtboardDocument(const Doc& d, int board, Doc& out);
int duplicateGroupTree(Doc& d, int groupId);                // a copy of the group and everything in it, on top
// layer comps (after PhotoCraft comps.rs / comps_cmds.rs)
void ensureLayerUids(Doc& d);                    // every layer a uid, copies (duplicates) a new one
std::vector<CompLayerState> captureCompStates(const Doc& d);   // layers and groups, in tree order
void applyLayerComp(Doc& d, const LayerComp& c, bool all);    // what its flags choose (all: everything)
uint32_t nextCompId(const Doc& d);
std::string nextCompName(const Doc& d);
int newLayerComp(Doc& d, const std::string& name, bool vis, bool pos, bool app);   // its index
bool applyCompById(Doc& d, uint32_t id);         // keeps the Last Document State, as Photoshop does
bool stepLayerComp(Doc& d, int delta);           // the next (1) or previous (-1) comp
bool restoreLastDocumentState(Doc& d);
void updateLayerComp(Doc& d, int index, int what);   // what: 0 all, 1 visibility, 2 position, 3 appearance
int compMissingLayers(const Doc& d, const LayerComp& c);   // recorded layers since deleted (the warning)
void clearCompWarnings(Doc& d, int index);       // -1: every comp
bool renderArtboard(const Doc& d, int groupId, Image& out);
void mergeDown(Doc& d);
void mergeVisible(Doc& d);
void flatten(Doc& d);
void expandToCanvas(Doc& d, Layer& l);           // grow a layer to cover the whole canvas (keeps its pixels)
void addAdjustmentLayer(Doc& d, int kind);       // above the active one: canvas-sized, a white mask (from the selection if any)

// ---- masks: the heart of it
void addMask(Doc& d, int how);                   // 0 reveal all, 1 hide all, 2 from the selection
void deleteMask(Doc& d);
void applyMask(Doc& d);                          // bake it into the pixels' alpha
void invertMask(Doc& d);
void selectionFromMask(Doc& d);

// ---- compositing
// Everything visible, blended bottom to top, into out (canvas-sized), only inside r. showMask: the active
// layer's mask shown in grey instead.
void composite(const Doc& d, Image& out, Rect r, bool showMask);

// ---- files
bool loadImage(const std::string& path, Image& out, std::string& err);
bool openDoc(const std::string& path, Doc& d, std::string& err);       // a picture or a .chimera project
bool saveImage(const Doc& d, const std::string& path, std::string& err); // .png or .jpg: the flattened picture
bool saveProject(const Doc& d, const std::string& path, std::string& err);
int runSelfTests();

// ---- undo: whole-document snapshots
struct History {
    std::vector<Doc> undo, redo;
    std::vector<std::string> undoNames, redoNames;
    void push(const Doc& d, const std::string& what);
    bool canUndo() const { return !undo.empty(); }
    bool canRedo() const { return !redo.empty(); }
    void doUndo(Doc& d);
    void doRedo(Doc& d);
};
