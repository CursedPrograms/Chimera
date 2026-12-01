// Chimera - Crop tool logic, state machine, geometry and UI helpers.
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs)
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

struct ImDrawList;
struct ImVec2;

namespace Crop {

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs HANDLE_PX, MIN_FRAME, CLICK_PX)
constexpr double HANDLE_PX = 8.0;
constexpr double MIN_FRAME = 1.0;
constexpr double CLICK_PX = 3.0;

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs Modifiers)
struct Modifiers {
    bool shift = false;
    bool alt = false;
    bool command = false; // Ctrl on Windows/Linux, Cmd on macOS
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs Hit)
enum class HitKind { Handle, Inside, Outside };
struct Hit {
    HitKind kind = HitKind::Outside;
    int hx = 0; // -1 left, 0 middle, +1 right
    int hy = 0; // -1 top,  0 middle, +1 bottom
    bool operator==(const Hit& o) const { return kind == o.kind && hx == o.hx && hy == o.hy; }
    bool operator!=(const Hit& o) const { return !(*this == o); }
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs cursor)
enum class CursorKind {
    None,
    Crosshair,
    Move,
    ResizeHorizontal,
    ResizeVertical,
    ResizeNwSe,
    ResizeNeSw,
    Turn, // custom drawn curved two-headed arrow
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode.rs PressView)
struct PressView {
    double zoom = 1.0;
    std::array<double, 2> center = {0.0, 0.0};
    double rotation = 0.0; // degrees
    bool flip = false;
    double aspect = 1.0;
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs CropDrag)
enum class DragKind { None, Draw, Move, Resize, Rotate, MoveImage, TurnImage };
struct Drag {
    DragKind kind = DragKind::None;
    std::array<double, 2> anchor = {0.0, 0.0};
    std::array<double, 2> cur = {0.0, 0.0};
    std::array<double, 2> last = {0.0, 0.0};
    bool hasPrev = false;
    std::array<double, 4> prev = {0.0, 0.0, 0.0, 0.0};

    std::array<double, 2> start = {0.0, 0.0};
    std::array<double, 4> rect = {0.0, 0.0, 0.0, 0.0};
    int hx = 0;
    int hy = 0;

    std::array<double, 2> center = {0.0, 0.0};
    double grab = 0.0; // radians
    double from = 0.0; // degrees

    bool hasView = false;
    PressView view{};
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs CropStep)
struct Step {
    bool hasRect = false;
    std::array<double, 4> rect = {0.0, 0.0, 0.0, 0.0};
    double angle = 0.0; // degrees
    bool defaultFrame = false;
    bool frameFromSelection = false;
    bool editing = false;
    bool operator==(const Step& o) const {
        return hasRect == o.hasRect && (!hasRect || rect == o.rect) && angle == o.angle &&
               defaultFrame == o.defaultFrame && frameFromSelection == o.frameFromSelection &&
               editing == o.editing;
    }
    bool operator!=(const Step& o) const { return !(*this == o); }
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs Kept)
struct Kept {
    Step step;
    std::vector<Step> undo;
    std::vector<Step> redo;
    bool hasView = false;
    double viewRotation = 0.0;
    std::array<double, 2> viewCenter = {0.0, 0.0};
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs CropState + UiState crop fields)
struct State {
    bool hasRect = false;
    std::array<double, 4> rect = {0.0, 0.0, 0.0, 0.0};
    double angle = 0.0; // degrees clockwise on screen

    Drag drag;
    bool space = false;
    bool defaultFrame = false;
    bool frameFromSelection = false;

    bool hasFrameFor = false;
    int frameForTab = -1;
    int frameForW = 0;
    int frameForH = 0;

    bool hasDismissed = false;
    int dismissedDocId = -1;
    int dismissedW = 0;
    int dismissedH = 0;

    bool hasResetTo = false;
    std::array<double, 4> resetTo = {0.0, 0.0, 0.0, 0.0};

    bool editing = false;
    bool dragMoved = false;

    bool hasDoc = false;
    int docId = -1;

    std::vector<Step> undo;
    std::vector<Step> redo;
    bool hasPressStep = false;
    Step pressStep;
};

// Pure geometry & formatting helpers (after PhotoCraft crop_ui.rs & chrome_ui.rs)
Hit hit(const std::array<double, 4>& r, const std::array<double, 2>& p, double tol);
std::array<double, 2> center(const std::array<double, 4>& r);
std::array<double, 2> turn(const std::array<double, 2>& p, const std::array<double, 2>& c, double deg);
std::array<std::array<double, 2>, 4> corners(const std::array<double, 4>& r, double deg);
std::array<double, 4> turnedBounds(const std::array<double, 4>& r, double deg);
Hit hitTurned(const std::array<double, 4>& r, double deg, const std::array<double, 2>& p, double tol);
double normalizedAngle(double deg);
double turnedAngle(const std::array<double, 2>& c, double grab, double from, const std::array<double, 2>& p, bool snap);
std::array<double, 4> normalizedRect(const std::array<double, 2>& a, const std::array<double, 2>& b);
bool sizeOk(const std::array<double, 4>& r);
bool rectFinite(const std::array<double, 4>& r);
std::array<double, 4> resized(const std::array<double, 4>& r, int hx, int hy, const std::array<double, 2>& d,
                              std::optional<double> ratio, bool alt);
std::array<double, 4> resizedTurned(const std::array<double, 4>& r, double deg, int hx, int hy,
                                    const std::array<double, 2>& d, std::optional<double> ratio, bool alt);
std::array<double, 2> alongDiagonal(const std::array<double, 4>& r, double deg, int hx, int hy,
                                    const std::array<double, 2>& d);
std::array<double, 2> resizePoint(const std::array<double, 4>& rect, double deg, int hx, int hy,
                                  const std::array<double, 2>& start, const std::array<double, 2>& q,
                                  Modifiers mods, bool hasPresetRatio);
std::optional<std::array<double, 4>> fittedRatio(const std::array<double, 4>& r, double ratio);
std::array<double, 2> marqueeEnd(const std::string& style, double w, double h, bool shift,
                                 const std::array<double, 2>& start, const std::array<double, 2>& end);
std::array<double, 4> drawn(const std::array<double, 2>& anchor, const std::array<double, 2>& cur,
                            std::optional<double> ratio, Modifiers mods);
std::optional<std::pair<double, double>> cropRatioParse(const std::string& key, double docW, double docH);
std::string fmtRatio(double v);
std::optional<std::string> swappedRatio(const std::string& key, double docW, double docH);
std::array<double, 4> swapped(const std::array<double, 4>& r);
std::optional<std::array<double, 2>> frameSize(const std::array<double, 4>& r);
std::optional<std::array<double, 2>> sizing(const State& st);
std::optional<std::array<double, 2>> infoSize(const State& st, bool isCropTool);
std::optional<double> turning(const State& st);
double angleOf(const State& st);
double tolerance(double zoom);
bool isClick(const std::array<double, 2>& a, const std::array<double, 2>& b, double zoom);
bool showsBeyondCanvas(const State& st, bool isCropTool);
bool press(State& st, bool isCropTool);
bool active(const State& st, bool isCropTool);
bool autoscrolls(const State& st, bool isCropTool, double zoom);
bool turnsAt(const State& st, bool isCropTool, const std::array<double, 2>& p, double zoom);
bool commitsAt(const State& st, bool isCropTool, const std::array<double, 2>& p, double zoom);
bool takesKeys(const State& st, bool isCropTool, bool transformActive = false);
bool modified(const State& st, bool isCropTool);
bool pending(const State& st, bool isCropTool, std::optional<int> activeDocId = std::nullopt);
bool availableWhilePending(const std::string& cmdId);
bool blocks(const State& st, bool isCropTool, std::optional<int> activeDocId, const std::string& cmdId);
bool holdsHistory(const State& st, bool isCropTool, std::optional<int> activeDocId, const std::string& cmdId);
const char* fillLabel(bool deleteCroppedPixels);

// Cursor & turn-cursor helpers (after PhotoCraft crop_ui.rs cursor, resize_icon, turn_cursor_dir, draw_turn_cursor)
CursorKind resizeIcon(int hx, int hy, double deg, bool flipHorizontal = false);
CursorKind cursorAt(const State& st, bool isCropTool, bool straightenMode, const std::array<double, 2>& p,
                    double zoom, double viewRotationDeg, bool flipHorizontal = false);
std::optional<std::array<double, 2>> turnCursorDir(const State& st, bool isCropTool, bool straightenMode,
                                                   const std::array<double, 2>& p, double zoom);
void drawTurnCursor(ImDrawList* dl, const ImVec2& pos, const ImVec2& toward);
void drawReadout(ImDrawList* dl, const ImVec2& pos, const char* line1, const char* line2 = nullptr);

// Frame lifecycle, history & drag state machine helpers (after PhotoCraft crop_ui.rs)
Step stepOf(const State& st);
void applyStep(State& st, const Step& s);
void clearHistory(State& st);
bool pushPressStep(State& st);
std::optional<bool> historyEnabled(const State& st, bool isCropTool, const std::string& cmdId);
bool stepHistory(State& st, bool redo, std::array<double, 2>* outCenterDelta = nullptr);
void cancel(State& st);
void hideFrame(State& st, bool isCropTool, int docId, int docW, int docH);
void dismiss(State& st, bool isCropTool, int docId, int docW, int docH);
bool defaultRect(int docW, int docH, bool hasSelection, const std::array<int, 4>& selBounds,
                 std::array<double, 4>& outRect, bool& outFromSelection);
void setKeyed(State& st, const std::array<double, 4>& r);
void fitFrame(State& st, std::optional<double> ratio, bool sized);
bool resetFrame(State& st, bool isCropTool, int tabIdx, int docId, int docW, int docH,
                bool hasSelection, const std::array<int, 4>& selBounds,
                std::optional<double> ratio, bool sized);
bool ensureDefaultFrame(State& st, bool isCropTool, int tabIdx, int docId, int docW, int docH,
                        bool hasSelection, const std::array<int, 4>& selBounds,
                        std::optional<double> ratio, bool sized);
bool showFrame(State& st, bool isCropTool, int tabIdx, int docId, int docW, int docH,
               bool hasSelection, const std::array<int, 4>& selBounds,
               std::optional<double> ratio, bool sized);
bool cancelStale(State& st, std::optional<int> activeDocId);
bool nudgeClassic(State& st, bool isCropTool, double dx, double dy);
bool swapOrientationState(State& st, bool isCropTool, std::string& ratioKey, double docW, double docH,
                          std::optional<double> activeRatio, bool sized);
bool turnFrame(State& st, bool isCropTool, std::optional<double> activeRatio);

// Classic-mode pointer gesture state machine (down/move/up); default-mode hooks plug in cleanly in part (b).
std::optional<double> resizeRatio(const std::array<double, 4>& rect, std::optional<double> presetRatio, Modifiers mods);
bool dragChanged(const State& st);
void beginDragClassic(State& st, int docId, const std::array<double, 2>& p, double zoom);
void updateDragClassic(State& st, const std::array<double, 2>& p, Modifiers mods, std::optional<double> presetRatio);
void releaseDragClassic(State& st);
void endDragClassic(State& st);

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode.rs FIT_TOLERANCE)
constexpr double FIT_TOLERANCE = 1e-6;

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode.rs PressView / ViewXform)
struct ViewState {
    double zoom = 1.0;
    std::array<double, 2> center = {0.0, 0.0}; // document px at viewport centre
    double rotation = 0.0;                     // camera rotation in degrees clockwise
    bool flip = false;                         // View > Flip Horizontal
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_shield.rs classic_mode / auto_center_preview)
struct ModeOptions {
    bool classicMode = false;
    bool autoCenterPreview = true;
    bool contentAware = false;
};

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode.rs LiveResize)
struct LiveResize {
    std::array<double, 4> rect = {0.0, 0.0, 0.0, 0.0};
    double deg = 0.0;
    int hx = 0;
    int hy = 0;
    std::array<double, 2> start = {0.0, 0.0};
    std::array<double, 2> q = {0.0, 0.0};
    std::optional<double> ratio;
    bool alt = false;
};

// View transform helpers (after PhotoCraft canvas::ViewXform)
std::array<double, 2> viewToScreen(const ViewState& v, const std::array<double, 2>& viewportCenter, const std::array<double, 2>& docPt);
std::array<double, 2> viewToDoc(const ViewState& v, const std::array<double, 2>& viewportCenter, const std::array<double, 2>& screenPt);
std::array<double, 2> viewUnmapVec(const ViewState& v, const std::array<double, 2>& screenVec);

// Crop mode helpers (after PhotoCraft crates/ui-egui/src/tools/crop_mode.rs)
bool turnsView(const State& st, bool isCropTool, bool hasDoc);
bool movesImage(bool isCropTool, bool classicMode);
bool liveCenter(bool isCropTool, const ModeOptions& opt);
std::array<double, 2> pivotCenter(const std::array<double, 2>& center, const std::array<double, 2>& c,
                                  double fromDeg, double toDeg, bool flip);
void syncView(State& st, ViewState& view, bool isCropTool, bool hasDoc, bool classicMode,
              std::optional<std::array<double, 2>> pivot = std::nullopt);
void syncFrameView(State& st, ViewState& view, bool isCropTool, bool hasDoc, bool classicMode);
void uprightView(ViewState& view, bool isCropTool);
double imageTurn(double frameAngle);
std::optional<std::array<double, 4>> keptInside(const std::array<double, 4>& rect, double deg, double cw, double ch);
void keepInside(State& st, ViewState& view, const std::array<double, 4>& pressRect, double fromDeg,
                double cw, double ch, bool ctrlHeld, bool contentAware);
std::optional<std::pair<std::array<double, 4>, std::array<double, 2>>> resizedFrame(const LiveResize& g);
void liveResize(State& st, ViewState& view, const LiveResize& g, const PressView& press);
void shiftImage(State& st, ViewState& view, const std::array<double, 2>& d);
PressView pressViewOf(const ViewState& view);
std::array<double, 2> remapPoint(const std::array<double, 2>& p, const PressView& from, const PressView& to, bool flip);
std::array<double, 2> toPress(const ViewState& now, std::optional<PressView> press, const std::array<double, 2>& p);
std::array<double, 2> fromPress(const ViewState& now, const PressView& press, const std::array<double, 2>& p);
void offsetImage(State& st, ViewState& view, const std::array<double, 4>& rect, std::optional<PressView> press,
                 const std::array<double, 2>& d);
std::array<double, 2> screenToDocVec(const std::array<double, 2>& s, double viewRotationDeg, bool flip);
void autoCenter(State& st, ViewState& view, bool isCropTool, bool hasDoc, const ModeOptions& opt);

// Unified mode-aware gesture & keyboard handlers (both Default Mode and Classic Mode)
void beginDrag(State& st, ViewState& view, bool isCropTool, int docId, const std::array<double, 2>& p, const ModeOptions& opt);
void updateDrag(State& st, ViewState& view, bool isCropTool, const std::array<double, 2>& p, Modifiers mods,
                std::optional<double> presetRatio, double docW, double docH, const ModeOptions& opt);
void releaseDrag(State& st, ViewState& view, bool isCropTool, const ModeOptions& opt);
bool nudge(State& st, ViewState& view, bool isCropTool, double dx, double dy, const ModeOptions& opt);
bool swapOrientation(State& st, ViewState& view, bool isCropTool, std::string& ratioKey, double docW, double docH,
                     std::optional<double> activeRatio, bool sized, const ModeOptions& opt);
bool stepHistoryWithView(State& st, ViewState& view, bool isCropTool, bool redo, const ModeOptions& opt);

// ---------- Crop overlays (after PhotoCraft crates/ui-egui/src/tools/crop_overlay.rs) ----------

constexpr float INV_PHI = 0.618034f;
constexpr float GRID_PX = 32.0f;
constexpr size_t GRID_MAX = 96;

enum class OverlayKind { Thirds = 0, Grid = 1, Diagonal = 2, Triangle = 3, GoldenRatio = 4, GoldenSpiral = 5 };
enum class OverlayShow { Auto = 0, Always = 1, Never = 2 };
enum class FrameLook { Untouched, Started, Classic };
using Polyline = std::vector<std::array<float, 2>>;

const char* overlayLabel(OverlayKind k);
const char* overlayId(OverlayKind k);
std::optional<OverlayKind> overlayFromId(const std::string& id);
uint8_t overlayOrientations(OverlayKind k);
OverlayKind overlayNext(OverlayKind k);

const char* overlayShowLabel(OverlayShow s);
const char* overlayShowId(OverlayShow s);
std::optional<OverlayShow> overlayShowFromId(const std::string& id);
bool overlayShows(OverlayShow s, bool gesture);

std::vector<Polyline> guides(OverlayKind kind, uint8_t orient, float w, float h);
std::vector<Polyline> turnGrid(float w, float h, std::array<float, 2> visMin, std::array<float, 2> visMax);
bool visibleFrame(const std::array<std::array<float, 2>, 4>& q, std::array<float, 2> clipMin, std::array<float, 2> clipMax,
                  float w, float h, std::array<float, 2>& outMin, std::array<float, 2>& outMax);
bool cropStarted(const State& st, bool classicMode);
FrameLook frameLook(const State& st, bool classicMode);
std::vector<Polyline> currentGuidesForFrame(const State& st, bool isCropTool, bool classicMode,
                                            OverlayKind kind, uint8_t orient, OverlayShow show, bool straightening,
                                            const std::array<std::array<float, 2>, 4>& q,
                                            std::array<float, 2> clipMin, std::array<float, 2> clipMax);
void cycleOverlay(OverlayKind& kind, uint8_t& orient);
void setOverlay(OverlayKind& kind, uint8_t& orient, OverlayKind next);
void cycleOverlayOrientation(OverlayKind kind, uint8_t& orient);

// ---------- Crop shield (after PhotoCraft crates/ui-egui/src/tools/crop_shield.rs) ----------

constexpr float DEFAULT_SHIELD_OPACITY = 75.0f;
constexpr float SHIELD_EDITING_FACTOR = 0.5f;

enum class ShieldColorKind { MatchCanvas, Custom };

struct Rgba8 {
    uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator==(const Rgba8& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
    bool operator!=(const Rgba8& o) const { return !(*this == o); }
};

struct ShieldOptions {
    bool classicMode = false;
    bool autoCenterPreview = true;
    bool showCroppedArea = true;
    bool enabled = true;
    ShieldColorKind color = ShieldColorKind::MatchCanvas;
    std::array<uint8_t, 3> customColor = {0, 0, 0};
    float opacity = DEFAULT_SHIELD_OPACITY;
    bool autoAdjust = true;

    bool showsCroppedArea() const { return classicMode || showCroppedArea; }
    float opacityFraction() const;
};

std::optional<Rgba8> shieldFill(const ShieldOptions& s, std::array<uint8_t, 3> canvasRgb, bool editing);
std::optional<Rgba8> currentShield(const State& st, const ShieldOptions& s, bool isCropTool, std::array<uint8_t, 3> canvasRgb);
bool hidesOutside(const State& st, const ShieldOptions& s, bool isCropTool);
bool setShieldCustomColorHex(ShieldOptions& s, const std::string& hex);

// ---------- Crop size, units & presets (after PhotoCraft crop_size.rs & crop_presets.rs) ----------

constexpr double MAX_FIELD = 1e9;
constexpr double PCROP_MAX_PX = 300000.0;
constexpr double PCROP_MAX_PPI = 29999.999;
constexpr int RATIO_DECIMALS = 3;
constexpr size_t MAX_PRESET_NAME = 255;

enum class LengthUnit { Pixels, Inches, Centimeters, Millimeters, Points, Picas };

struct BuiltinSizePreset {
    const char* key;
    const char* label;
    const char* width;
    const char* height;
    const char* resolution;
};

struct SizeOptions {
    std::string ratio;                   // "", "whr", "original", "1:1", "16:9", ...
    std::string width;                   // e.g. "4 in", "1024 px"
    std::string height;                  // e.g. "5 in", "768 px"
    std::string resolution;              // e.g. "300"
    std::string resolutionUnit = "px/in"; // "px/in" or "px/cm"
    float customRatioW = 0.0f;
    float customRatioH = 0.0f;
};

struct SizeTarget {
    double widthPx = 0.0;
    double heightPx = 0.0;
    std::optional<double> resolutionPpi;
};

struct SavedPreset {
    std::string name;
    std::string ratio;
    std::string width;
    std::string height;
    std::string resolution;
    std::string resolutionUnit = "px/in";
    bool isWhr() const { return ratio == "whr"; }
};

std::optional<LengthUnit> unitFromSuffix(const std::string& suffix);
const char* unitSuffix(LengthUnit u);
const char* unitName(LengthUnit u);
double unitToPx(double v, LengthUnit u, double dpi, double ptPerIn = 72.0);
double unitFromPx(double px, LengthUnit u, double dpi, double ptPerIn = 72.0);
std::optional<std::pair<double, LengthUnit>> parseLength(const std::string& text, LengthUnit fallback = LengthUnit::Pixels);
std::string formatLength(double v, LengthUnit u);
std::string fmtNum2(double v);
std::string fmtNumPrec(double v, int prec);
std::string normalizeLength(const std::string& typed, const std::string& previous);
std::string normalizeResolution(const std::string& typed, const std::string& previous);
std::string fitResolution(double v, bool perCm);
std::pair<std::string, std::optional<std::string>> clampLength(const std::string& typed, const std::string& previous,
                                                               double dpi, double ptPerIn = 72.0);
std::pair<std::string, std::optional<std::string>> clampResolution(const std::string& typed, const std::string& previous, bool perCm);
std::optional<double> resolutionPpi(const SizeOptions& o);
std::optional<SizeTarget> sizeTarget(const SizeOptions& o, double docDpi, double ptPerIn = 72.0);
std::optional<double> sizeRatio(const SizeOptions& o, double docDpi, double ptPerIn = 72.0);
std::pair<float, float> customRatioFields(const SizeOptions& o, double docW, double docH);
void selectCustomRatio(SizeOptions& o);
void setCustomRatioFields(SizeOptions& o, float width, float height);
void frontImageSize(SizeOptions& o, int docW, int docH, double docDpi);
void clearSize(SizeOptions& o);
void clearRatio(SizeOptions& o);
bool swapSize(SizeOptions& o);
void convertResolutionUnit(SizeOptions& o, const std::string& newUnit);
const std::vector<BuiltinSizePreset>& builtinSizePresets();

bool showsSelectionEntry(const State& st);
std::optional<std::pair<SavedPreset, std::string>> savablePreset(const SizeOptions& o);
bool presetMatches(const SizeOptions& o, const SavedPreset& p);
std::string presetButtonLabel(const SizeOptions& o, const std::vector<SavedPreset>& users, bool showSelection);
std::optional<std::string> validatePresetName(const std::string& raw);

// ---------- Crop straighten (after PhotoCraft crates/ui-egui/src/tools/crop_straighten.rs) ----------

constexpr double STRAIGHTEN_MIN_LINE_PX = 3.0;

struct StraightenState {
    bool armed = false;
    bool held = false;
    bool hasLine = false;
    std::array<double, 2> start = {0.0, 0.0};
    std::array<double, 2> end = {0.0, 0.0};
    void toggle() { armed = !armed; hasLine = false; }
    void reset() { armed = false; hasLine = false; }
};

bool straightenMode(bool isCropTool, const State& st, const StraightenState& s);
std::optional<double> straightenFrameAngle(const std::array<double, 2>& a, const std::array<double, 2>& b, double minLen);
std::optional<std::array<double, 4>> straightenFitted(double w, double h, double cw, double ch, double deg);
std::string angleReadout(double deg);
bool straightenApply(State& st, ViewState& view, bool isCropTool, double docW, double docH,
                     const std::array<double, 2>& a, const std::array<double, 2>& b,
                     double zoom, bool fit, bool classicMode);

// ---------- Crop task bar (after PhotoCraft crates/ui-egui/src/tools/crop_task_bar.rs) ----------

bool taskBarEligible(bool isCropTool, bool taskBarEnabled, bool dialogOpen, bool hasDoc, const State& st);

} // namespace Crop

// ---------- Perspective Crop (after PhotoCraft crates/ui-egui/src/tools/perspective_crop_ui.rs & algo/transform.rs) ----------

namespace PCrop {

using Quad = std::array<std::array<double, 2>, 4>;
using Homography = std::array<double, 9>; // row-major 3x3 with h[8] = 1

constexpr double CLICK_PX = 3.0;
constexpr double MIN_FORESHORTENING = 0.005;
constexpr double MAX_ESTIMATE_RATIO = 4.0;
constexpr double MAX_ASPECT_SWING = 0.1;
constexpr uint32_t MAX_SIDE = 300000;
constexpr double MAX_RESOLUTION = 29999.999;

// Premultiplied (16, 16, 16, 46) == straight grey 89 at 18% opacity (alpha 46/255).
constexpr Crop::Rgba8 SHIELD_RGBA{89, 89, 89, 46};

enum class DragKind { None, New, Corner, Move };

struct Drag {
    DragKind kind = DragKind::None;
    std::array<double, 2> start = {0.0, 0.0};
    std::array<double, 2> cur = {0.0, 0.0};
    bool square = false;
    bool centred = false;
    size_t index = 0;
    std::array<double, 2> offset = {0.0, 0.0};
    std::array<double, 2> press = {0.0, 0.0};
    Quad quad{};
};

struct State {
    bool hasQuad = false;
    Quad quad{};
    Drag drag{};
    std::vector<std::array<double, 2>> clicks;
    bool hasHover = false;
    std::array<double, 2> hover = {0.0, 0.0};
    bool hasDoc = false;
    int docId = -1;
    bool showGrid = true;
};

struct PointerResult {
    bool consumed = false;
    bool needDeselect = false;
};

struct OutSizeParams {
    std::optional<double> widthPx;
    std::optional<double> heightPx;
    std::optional<double> resolutionPpi;
};

// Geometry & homography (after PhotoCraft crates/algo/src/transform.rs)
bool convexQuad(const Quad& q);
std::optional<Homography> rectToQuad(const std::array<double, 4>& r, const Quad& q);
std::array<double, 2> applyHomography(const Homography& h, double u, double v);
std::pair<double, double> quadSize(const Quad& q);
std::pair<double, double> quadFreeSize(const Quad& q, const std::array<double, 2>& center);
std::optional<std::pair<uint32_t, uint32_t>> outSize(const Quad& q, const std::array<double, 2>& center,
                                                     std::optional<double> widthPx, std::optional<double> heightPx);
OutSizeParams sizeParams(const Crop::SizeOptions& o, double docDpi, double ptPerIn = 72.0);

// Perspective Crop UI state & interaction (after PhotoCraft perspective_crop_ui.rs)
bool pending(const State& st);
bool isClick(double zoom, const std::array<double, 2>& start, const std::array<double, 2>& cur);
bool dragging(const State& st, bool isPCropTool, double zoom);
void cancel(State& st);
bool cancelStale(State& st, std::optional<int> activeDocId);
Quad ordered(const Quad& points);
bool inside(const Quad& q, const std::array<double, 2>& p);
std::optional<Quad> newBox(const std::array<double, 2>& start, const std::array<double, 2>& cur, bool square, bool centred);
bool axisRect(const Quad& q);
std::optional<Quad> activeQuad(const State& st);
std::optional<Quad> clickPreview(const State& st);
size_t gridSteps(float sideScreenPx);
std::vector<std::array<std::array<double, 2>, 2>> gridLines(const Quad& q, size_t n);
std::vector<std::vector<std::array<double, 2>>> shieldPieces(const Quad& canvas, const Quad& q);

// Pointer state machine (returns needDeselect on first press when hasSelection is true; caller deselects
// and skips starting the quad if deselect is refused).
PointerResult pointerDown(State& st, bool isPCropTool, std::optional<int> activeDocId, double zoom,
                          const std::array<double, 2>& p, Crop::Modifiers mods,
                          bool hasSelection, bool allowDeselect = true);
bool pointerMove(State& st, bool isPCropTool, std::optional<int> activeDocId,
                 const std::array<double, 2>& p, Crop::Modifiers mods);
bool pointerUp(State& st, bool isPCropTool, std::optional<int> activeDocId, double zoom,
               const std::array<double, 2>& p, Crop::Modifiers mods);

// Front Image & Clear for Perspective Crop options bar
void frontImage(Crop::SizeOptions& o, int docW, int docH, double docDpi);
void clearFields(Crop::SizeOptions& o);
bool swapFields(Crop::SizeOptions& o);

} // namespace PCrop
