// Chimera - Photoshop-grade brush engine ported from PhotoCraft:
//   - crates/paint/src/brush.rs (BrushSettings, ShapeDynamics, Scattering, Texture, DualBrush,
//     ColorDynamics, Transfer, Pose, Smoothing, SectionLocks, PresetCaptures, BrushPreset)
//   - crates/paint/src/curve.rs (ResponseCurve monotone Fritsch-Carlson cubic)
//   - crates/paint/src/rng.rs (SplitMix64 counter-based deterministic RNG)
//   - crates/paint/src/tile.rs (GrayTile, Mips, PatternImage)
//   - crates/paint/src/procedural.rs (4 seamless textures + 9 procedural sampled tips)
//   - crates/paint/src/dynamics.rs (Smoother, PathWalker, DabBuilder, DualBuilder, DabGenerator)
//   - crates/paint/src/render.rs (TipProfile, BrushContext, CoverageMap, StrokeRenderer, Wet Edges, Noise, Masks)
//   - crates/paint/src/presets.rs (36 built-in presets across 4 groups)
//   - crates/paint/src/symmetry.rs (PresetSymmetry reflection passes)
//   - crates/ui-egui/src/panels/brush_preview.rs (S-curve stroke preview & tip thumbnails)
//   - crates/psd/src/abr.rs (Photoshop .abr v1/v2 & v6+ brush importer)
#pragma once

#include "blend.h"
#include "doc.h"
#include "ops.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace BrushEngine {

static constexpr float MAX_BRUSH_SIZE = 5000.0f;
static constexpr float MAX_SCATTER = 10.0f;
static constexpr double MAX_STRING_PX = 100.0;
static constexpr double SMOOTHING_STEP_MS = 16.0;
static constexpr double SPEED_SPACING_MS = 8.0;
static constexpr int COV_TILE = 64;

// ---- Deterministic counter-based RNG (after PhotoCraft crates/paint/src/rng.rs) ----
uint64_t mix64(uint64_t z);
float rand01(uint64_t seed, uint64_t index, uint64_t stream);
float randSigned(uint64_t seed, uint64_t index, uint64_t stream);
float hash2(int32_t x, int32_t y, uint64_t salt);
uint64_t seedFromBytes(const uint8_t* data, size_t len);

namespace Stream {
static constexpr uint64_t SIZE = 1;
static constexpr uint64_t ANGLE = 2;
static constexpr uint64_t ROUNDNESS = 3;
static constexpr uint64_t FLIP_X = 4;
static constexpr uint64_t FLIP_Y = 5;
static constexpr uint64_t SCATTER_X = 6;
static constexpr uint64_t SCATTER_Y = 7;
static constexpr uint64_t COUNT = 8;
static constexpr uint64_t OPACITY = 9;
static constexpr uint64_t FLOW = 10;
static constexpr uint64_t FG_BG = 11;
static constexpr uint64_t HUE = 12;
static constexpr uint64_t SAT = 13;
static constexpr uint64_t BRIGHT = 14;
static constexpr uint64_t DEPTH = 15;
static constexpr uint64_t DUAL_X = 16;
static constexpr uint64_t DUAL_Y = 17;
static constexpr uint64_t DUAL_FLIP = 18;
static constexpr uint64_t WET = 19;
static constexpr uint64_t MIX = 20;
} // namespace Stream

// ---- ResponseCurve (after PhotoCraft crates/paint/src/curve.rs) ----
struct ResponseCurve {
    static constexpr size_t MAX_POINTS = 16;
    uint8_t n = 2;
    std::array<float, MAX_POINTS> xs = {};
    std::array<float, MAX_POINTS> ys = {};
    std::array<float, MAX_POINTS> ms = {};

    ResponseCurve();
    static ResponseCurve linear();
    static ResponseCurve fromPoints(const std::vector<std::array<float, 2>>& pts);
    std::vector<std::array<float, 2>> points() const;
    float eval(float x) const;
    bool isLinear() const;
    bool operator==(const ResponseCurve& o) const;
    bool operator!=(const ResponseCurve& o) const { return !(*this == o); }
};

// ---- GrayTile, Mips & PatternImage (after PhotoCraft crates/paint/src/tile.rs) ----
struct GrayTile {
    uint32_t width = 0;
    uint32_t height = 0;
    std::shared_ptr<std::vector<uint16_t>> data;

    bool isValid() const {
        return width > 0 && height > 0 && data && (uint64_t)width * (uint64_t)height == data->size();
    }
    float get(uint32_t x, uint32_t y) const;
    std::vector<float> toF32() const;
    GrayTile preview(uint32_t maxSide) const;
    static GrayTile fromF32(uint32_t w, uint32_t h, const std::vector<float>& vals);
    template <typename Fn>
    static GrayTile fromFn(uint32_t w, uint32_t h, Fn&& fn) {
        auto v = std::make_shared<std::vector<uint16_t>>();
        v->reserve((size_t)w * (size_t)h);
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                float f = fn(x, y);
                if (f < 0.0f) f = 0.0f;
                if (f > 1.0f) f = 1.0f;
                v->push_back((uint16_t)(f * 65535.0f + 0.5f));
            }
        }
        return GrayTile{w, h, std::move(v)};
    }
    bool operator==(const GrayTile& o) const;
};

struct Mips {
    struct Level {
        size_t w = 1, h = 1;
        std::vector<float> data;
    };
    std::vector<Level> levels;
    static Mips build(const GrayTile& t);
    size_t levelFor(float px) const;
    float sampleClamped(size_t level, float u, float v) const;
};

struct PatternImage {
    size_t width = 0;
    size_t height = 0;
    std::vector<float> data;

    float sampleWrap(float x, float y) const;
    float sampleBilinearWrap(float x0, float y0, float tx, float ty) const;
};

// ---- Brush Settings Model (after PhotoCraft crates/paint/src/brush.rs) ----
enum class Control : int {
    Off = 0,
    Fade,
    PenPressure,
    PenTilt,
    StylusWheel,
    Rotation,
    InitialDirection,
    Direction,
    Count
};
const char* controlLabel(Control c);

struct Dynamic {
    float jitter = 0.0f;
    Control control = Control::Off;
    uint32_t fadeSteps = 25;
    float minimum = 0.0f;
    ResponseCurve curve = ResponseCurve::linear();

    static Dynamic controlled(Control c) {
        Dynamic d;
        d.control = c;
        return d;
    }
    static Dynamic withJitter(float j) {
        Dynamic d;
        d.jitter = j;
        return d;
    }
    bool isActive() const { return jitter > 0.0f || control != Control::Off; }
};

enum class TipKind : int { Round = 0, Sampled = 1 };

struct TipShape {
    TipKind kind = TipKind::Round;
    GrayTile sampled;

    bool isSampled() const { return kind == TipKind::Sampled && sampled.isValid(); }
    static TipShape round() { return TipShape{}; }
    static TipShape fromTile(GrayTile t) {
        TipShape s;
        s.kind = TipKind::Sampled;
        s.sampled = std::move(t);
        return s;
    }
};

struct ShapeDynamics {
    bool enabled = false;
    Dynamic size;
    float tiltScale = 0.0f;
    Dynamic angle;
    Dynamic roundness;
    bool flipXJitter = false;
    bool flipYJitter = false;
    bool brushProjection = false;
};

struct Scattering {
    bool enabled = false;
    Dynamic scatter;
    bool bothAxes = false;
    uint32_t count = 1;
    Dynamic countJitter;
};

enum class MaskMode : int {
    Multiply = 0,
    Subtract,
    Darken,
    Overlay,
    ColorDodge,
    ColorBurn,
    LinearBurn,
    HardMix,
    LinearHeight,
    Height,
    Count
};
const char* maskModeLabel(MaskMode m);

enum class PatternStyle : int {
    Noise = 0,
    Canvas,
    Paper,
    Dots,
    Count
};
const char* patternStyleLabel(PatternStyle s);

struct BrushPattern {
    bool isTile = false;
    PatternStyle style = PatternStyle::Paper;
    uint32_t size = 128;
    uint32_t seed = 1;
    GrayTile tile;

    static BrushPattern procedural(PatternStyle st, uint32_t sz = 128, uint32_t sd = 1) {
        BrushPattern p;
        p.isTile = false;
        p.style = st;
        p.size = sz;
        p.seed = sd;
        return p;
    }
    static BrushPattern fromTile(GrayTile t) {
        BrushPattern p;
        p.isTile = true;
        p.tile = std::move(t);
        return p;
    }
};

struct Texture {
    bool enabled = false;
    BrushPattern pattern;
    bool invert = false;
    float scale = 1.0f;
    float brightness = 0.0f; // -1..1
    float contrast = 0.0f;   // -1..1
    bool eachTip = false;
    MaskMode mode = MaskMode::Multiply;
    float depth = 1.0f;
    Dynamic depthJitter;

    float level(float v) const;
};

struct DualBrush {
    bool enabled = false;
    MaskMode mode = MaskMode::Multiply;
    TipShape tip;
    float size = 20.0f;
    float hardness = 1.0f;
    float roundness = 1.0f;
    float angle = 0.0f;
    float spacing = 0.25f;
    float scatter = 0.0f;
    bool bothAxes = false;
    uint32_t count = 1;
    bool flip = false;
};

struct ColorDynamics {
    bool enabled = false;
    bool perTip = true;
    Dynamic fgBg;
    float hueJitter = 0.0f;
    float saturationJitter = 0.0f;
    float brightnessJitter = 0.0f;
    float purity = 0.0f;
};

struct Transfer {
    bool enabled = false;
    Dynamic opacity;
    Dynamic flow;
    Dynamic wetness;
    Dynamic mix;
};

struct SectionLocks {
    bool shapeDynamics = false;
    bool scattering = false;
    bool texture = false;
    bool dualBrush = false;
    bool colorDynamics = false;
    bool transfer = false;
    bool pose = false;
    bool noise = false;
    bool wetEdges = false;
    bool buildUp = false;
    bool smoothing = false;
    bool protectTexture = false;
};

struct Pose {
    bool enabled = false;
    float tiltX = 0.0f;
    float tiltY = 0.0f;
    float rotation = 0.0f;
    float pressure = 1.0f;
    bool overrideTiltX = false;
    bool overrideTiltY = false;
    bool overrideRotation = false;
    bool overridePressure = false;
};

struct Smoothing {
    bool enabled = true;
    float amount = 0.0f;
    bool pulledString = false;
    bool catchUp = true;
    bool catchUpOnEnd = false;
    bool adjustForZoom = true;
};

struct BrushSettings {
    float size = 20.0f;
    float hardness = 1.0f;
    float spacing = 0.1f;
    bool spacingEnabled = true;
    float opacity = 1.0f;
    float flow = 1.0f;
    bool pressureSize = false;
    bool pressureOpacity = false;
    std::array<float, 4> color = {0.0f, 0.0f, 0.0f, 1.0f};
    std::array<float, 4> background = {1.0f, 1.0f, 1.0f, 1.0f};
    bool erase = false;
    bool behind = false;
    int blendMode = BM_Normal;

    // Brush Tip Shape
    TipShape tip;
    float angle = 0.0f;
    float roundness = 1.0f;
    bool flipX = false;
    bool flipY = false;
    bool aliased = false;
    bool square = false;

    // Dynamics & modifiers
    ShapeDynamics shapeDynamics;
    Scattering scattering;
    Texture texture;
    DualBrush dualBrush;
    ColorDynamics colorDynamics;
    Transfer transfer;
    Pose pose;
    bool noise = false;
    bool wetEdges = false;
    bool buildUp = false;
    float buildUpRate = 10.0f;
    Smoothing smoothing;
    bool protectTexture = false;
    SectionLocks locks;
    uint64_t seed = 0;

    void resizeWithDualBrush(float newSize);
    BrushSettings boundedForRender() const;
    BrushSettings withProtectedTexture(const BrushSettings& current) const;
    BrushSettings pickedOver(const BrushSettings& current) const;
};

struct PresetCaptures {
    bool size = true;
    bool toolSettings = true;
    bool color = false;
};

struct BrushPreset {
    std::string name;
    BrushSettings brush;
    bool builtin = false;
    std::string group = "Custom";
    std::vector<std::string> folder;
    PresetCaptures captures;

    BrushSettings pickedOver(const BrushSettings& current) const;
};

// ---- Procedural Textures & Tips (after PhotoCraft crates/paint/src/procedural.rs) ----
PatternImage proceduralPattern(PatternStyle style, uint32_t size, uint32_t seed);
GrayTile chalkTip(uint32_t n, uint32_t seed);
GrayTile spatterTip(uint32_t n, uint32_t seed, uint32_t drops);
GrayTile bristleTip(uint32_t n, uint32_t seed);
GrayTile charcoalTip(uint32_t n, uint32_t seed);
GrayTile leafTip(uint32_t n);
GrayTile grassTip(uint32_t n, uint32_t seed, uint32_t blades);
GrayTile spongeTip(uint32_t n, uint32_t seed);
GrayTile starTip(uint32_t n);
GrayTile rakeTip(uint32_t n, uint32_t seed, uint32_t bristles);

// ---- Built-in Presets (after PhotoCraft crates/paint/src/presets.rs) ----
extern const char* const BUILTIN_GROUPS[4];
std::vector<BrushPreset> builtinPresets();
const BrushPreset* findPreset(const std::vector<BrushPreset>& presets, const std::string& name);

// ---- Photoshop Round Tip Profile (after PhotoCraft crates/paint/src/lib.rs) ----
struct TipProfile {
    float core = 0.0f;
    float shoulder = 1.0f;
    float reach = 1.0f;

    static TipProfile make(float radius, float hardness);
    float falloff(float d) const;
    float coverage(float d) const;
};
std::pair<float, float> tipShape(float radius, float hardness);
float tipFalloff(float d, float radius, float hardness);
float tipReach(float radius, float hardness);
float halfCoverageRadius(float radius, float hardness);
std::pair<float, float> gridCenter(double x, double y, float diameter);
std::array<double, 4> gridSquare(double x, double y, float diameter);

// ---- Input Points, Dabs & Dynamics (after PhotoCraft crates/paint/src/dynamics.rs) ----
struct StrokePoint {
    double x = 0.0;
    double y = 0.0;
    float pressure = 1.0f;
    float tiltX = 0.0f;
    float tiltY = 0.0f;
    float rotation = 0.0f;
    float wheel = 1.0f;
    double time = 0.0; // ms

    static StrokePoint make(double x_, double y_, float p_ = 1.0f, double t_ = 0.0) {
        StrokePoint s;
        s.x = x_; s.y = y_; s.pressure = p_; s.time = t_;
        return s;
    }
};

struct StepInput {
    StrokePoint point;
    float direction = 0.0f;
    float initialDirection = 0.0f;
    uint64_t step = 0;
};

struct Dab {
    double cx = 0.0, cy = 0.0;
    float radius = 10.0f;
    float alpha = 1.0f; // flow
    float angle = 0.0f; // radians CCW
    float roundness = 1.0f;
    bool flipX = false;
    bool flipY = false;
    float opacity = 1.0f;
    std::array<float, 4> color = {0.0f, 0.0f, 0.0f, 1.0f};
    float depth = 1.0f;
    uint64_t index = 0;
    float projAngle = 0.0f;
    float projScale = 1.0f;
    float wet = 1.0f;
    float mix = 1.0f;

    static Dab round(double x, double y, float radius, float alpha = 1.0f);
};

class Smoother {
public:
    Smoother() = default;
    Smoother(const Smoothing& cfg, float zoom);
    void push(const StrokePoint& p, std::vector<StrokePoint>& out);
    bool lagging() const;
    bool stringPos(std::array<double, 2>& brushPos, std::array<double, 2>& pointerPos) const;
    void finish(std::vector<StrokePoint>& out);
private:
    Smoothing cfg_;
    double zoom_ = 1.0;
    bool hasPos_ = false, hasLast_ = false;
    StrokePoint pos_{}, lastInput_{};
    bool active() const { return cfg_.enabled && cfg_.amount > 0.0f; }
};
std::vector<StrokePoint> smoothPoints(const Smoothing& cfg, float zoom, const std::vector<StrokePoint>& pts);

float controlValue(Control c, uint32_t fadeSteps, const StepInput& s);
float dynamicValue(const Dynamic& d, const StepInput& s);
float controlAngle(Control c, uint32_t fadeSteps, const StepInput& s);
std::array<float, 4> dynamicColor(const BrushSettings& b, const StepInput& s, uint64_t seed, uint64_t index);
float baseDiameter(const BrushSettings& b, const StepInput& s);
StrokePoint applyPose(const BrushSettings& b, StrokePoint p);

class PathWalker {
public:
    explicit PathWalker(double buildUpIntervalMs = 0.0);
    void setPixelGrid(double offset) { hasGrid_ = true; gridOffset_ = offset; }
    void setSpeedSpacing(double intervalMs) { hasSpeed_ = true; speedInterval_ = intervalMs < 0.1 ? 0.1 : intervalMs; }
    bool hasAirbrush() const { return hasInterval_; }

    void push(const StrokePoint& p, const std::function<double(const StrokePoint&)>& stepLen,
              const std::function<void(const StepInput&)>& emitFn);
    void finish(const std::function<void(const StepInput&)>& emitFn);

private:
    bool hasLast_ = false;
    StrokePoint last_{};
    double nextAt_ = 0.0;
    bool hasPendingFirst_ = false;
    StrokePoint pendingFirst_{};
    bool hasInitialDir_ = false;
    float initialDir_ = 0.0f;
    float dir_ = 0.0f;
    uint64_t step_ = 0;
    bool hasInterval_ = false;
    double intervalMs_ = 0.0;
    double timeAcc_ = 0.0;
    bool hasSpeed_ = false;
    double speedInterval_ = 0.0;
    double speedAcc_ = 0.0;
    bool hasGrid_ = false;
    double gridOffset_ = 0.5;
    bool hasCell_ = false;
    double cellX_ = 0.0, cellY_ = 0.0;

    void emit(const StrokePoint& pt, const std::function<void(const StepInput&)>& emitFn);
    void emitFirst(const StrokePoint& pt, const std::function<void(const StepInput&)>& emitFn);
    void bridge(const StrokePoint& q, const std::function<void(const StepInput&)>& emitFn);
    bool gridSteps(const StrokePoint& a, const StrokePoint& p, double offset,
                   const std::function<void(const StepInput&)>& emitFn);
};

class DabGenerator {
public:
    DabGenerator() = default;
    DabGenerator(const BrushSettings& brush, float zoom);
    void push(const std::vector<StrokePoint>& pts, std::vector<Dab>& dabs, std::vector<Dab>& dualDabs);
    void finish(std::vector<Dab>& dabs, std::vector<Dab>& dualDabs);
    bool wantsTime() const;
    bool smoothingString(std::array<double, 2>& brushPos, std::array<double, 2>& pointerPos) const;
private:
    BrushSettings brush_;
    Smoother smoother_;
    PathWalker walker_;
    bool hasDual_ = false;
    PathWalker dualWalker_;
    bool hasStrokeColor_ = false;
    std::array<float, 4> strokeColor_ = {0, 0, 0, 1};
    uint64_t nextIndex_ = 0;
    uint64_t nextDualIndex_ = 0;
    std::vector<StrokePoint> scratch_;

    void buildPrimary(const StepInput& s, std::vector<Dab>& out);
    void buildDual(const StepInput& s, std::vector<Dab>& out);
    void walk(const std::vector<StrokePoint>& pts, std::vector<Dab>& dabs, std::vector<Dab>& dualDabs);
};

std::vector<Dab> generateDabs(const BrushSettings& brush, const std::vector<StrokePoint>& pts, float zoom = 1.0f);

// ---- Mask Combination, Rasterization & Stroke Compositing (after PhotoCraft crates/paint/src/render.rs) ----
float maskCombine(MaskMode mode, float v, float t, float depth);
float textureCombine(MaskMode mode, float v, float t, float depth);

class BrushContext {
public:
    BrushSettings brush;
    std::shared_ptr<Mips> tip;
    std::shared_ptr<Mips> dualTip;
    std::shared_ptr<PatternImage> texture;

    BrushContext() = default;
    explicit BrushContext(const BrushSettings& b);
    float textureAt(int32_t x, int32_t y) const;
    Rect dabRect(const Dab& d, bool dual) const;
    void rasterize(const Dab& d, bool dual, Rect rect, std::vector<float>& out, std::vector<float>* depthOut = nullptr) const;
    float strokeMaskWet(float c, bool hasDepth, float depth, bool hasDual, float dualVal, int32_t x, int32_t y) const;
};

struct CovTile {
    std::vector<float> cov;   // 64*64
    std::vector<float> depth; // empty or 64*64
    std::vector<float> col;   // empty or 64*64*3 (premultiplied RGB)
    CovTile() : cov((size_t)(COV_TILE * COV_TILE), 0.0f) {}
};

class CoverageMap {
public:
    std::unordered_map<uint64_t, CovTile> tiles;
    std::unordered_set<uint64_t> dirty;
    Rect bounds;

    float get(int32_t x, int32_t y) const;
    bool getDepth(int32_t x, int32_t y, float& out) const;
    void accumulate(Rect rect, const std::vector<float>& vals, float ceilOp, const float* colorRgb, const std::vector<float>* depthVals);
    void unionMax(const CoverageMap& other);
};

class StrokeRenderer {
public:
    BrushContext ctx;
    DabGenerator gen;
    CoverageMap cov;
    bool hasDual = false;
    CoverageMap dual;
    bool perDabColor = false;
    size_t dabsDone = 0;

    StrokeRenderer() = default;
    StrokeRenderer(const BrushSettings& brush, float zoom = 1.0f);
    void push(const std::vector<StrokePoint>& pts);
    void pushPoint(const StrokePoint& pt);
    void finish();
    bool wantsTime() const { return gen.wantsTime(); }
    bool smoothingString(std::array<double, 2>& bPos, std::array<double, 2>& pPos) const { return gen.smoothingString(bPos, pPos); }
    Rect bounds() const { return cov.bounds; }
    float coverageAt(int32_t x, int32_t y) const;

    // Composite this renderer (plus optional symmetry sibling renderers unioned via unionMax) onto Work.
    Rect compositeToWork(const Work& orig, Work& target, const Doc& doc, bool lockAlpha,
                         const std::vector<StrokeRenderer>* symSiblings = nullptr, bool allTiles = false);
private:
    std::vector<float> scratch_;
    std::vector<float> depthScratch_;
    std::vector<Dab> dabBuf_;
    std::vector<Dab> dualBuf_;
    void rasterPending();
};

// High-level interactive stroke session for Chimera's canvas (handles symmetry, Work snapshot, selection & mask targets).
struct StrokeSession {
    bool active = false;
    Work orig;
    Work live;
    std::vector<StrokeRenderer> passes; // 1 for normal, N for symmetry
    int symMode = 0;
    int symRadialCount = 6;
    float symCX = 0.0f, symCY = 0.0f;
    bool lockAlpha = false;
    BrushSettings activeBrush;

    void begin(Doc& doc, const BrushSettings& brush, float zoom, int symModeVal, int symRadial, bool lockTransparency);
    Rect push(Doc& doc, const StrokePoint& docPt);
    Rect finish(Doc& doc);
    void cancel();
    bool wantsTime() const;
    bool smoothingString(std::array<double, 2>& bPos, std::array<double, 2>& pPos) const;
};

// One-shot stroke helper onto a plain RGBA Image (used by previews, scripts, and tests).
Rect renderStrokeToImage(Image& img, const BrushSettings& brush, const std::vector<StrokePoint>& pts,
                         const std::vector<uint8_t>* sel = nullptr, bool lockTransparency = false, float zoom = 1.0f);

// ---- Preview Rendering (after PhotoCraft crates/ui-egui/src/panels/brush_preview.rs) ----
uint64_t previewSignature(const BrushSettings& b);
Image renderPreviewStrip(const BrushSettings& b, int w, int h, const float color[4]);
Image renderTipThumbnail(const BrushSettings& b, int n);

// ---- Symmetry Helper (after PhotoCraft crates/paint/src/symmetry.rs) ----
enum class PresetSymMode : int { Vertical = 0, Horizontal, Dual, Diagonal };
struct PresetSymmetry {
    PresetSymMode mode = PresetSymMode::Vertical;
    std::array<double, 2> center = {0.0, 0.0};
    double rotation = 0.0;

    static bool make(PresetSymMode m, std::array<double, 2> c, double rot, PresetSymmetry& out);
    std::vector<std::array<double, 2>> directions() const;
    size_t mirrorCount() const;
    std::vector<std::vector<StrokePoint>> reflectedPasses(const std::vector<StrokePoint>& pts) const;
    std::vector<std::array<std::array<double, 2>, 2>> segments(std::array<double, 2> size) const;
};

// ---- Photoshop .abr Brush Importer (after PhotoCraft crates/psd/src/abr.rs) ----
bool loadAbrBytes(const uint8_t* data, size_t len, const std::string& groupName,
                  std::vector<BrushPreset>& outPresets, std::vector<std::string>& warnings, std::string& err);
bool loadAbrFile(const std::string& path, std::vector<BrushPreset>& outPresets,
                 std::vector<std::string>& warnings, std::string& err);

// Capture a sampled grayscale GrayTile tip from the current document / selection (Edit > Define Brush Preset).
bool captureSampledTipFromDoc(const Doc& doc, GrayTile& outTip, float& outSize);

} // namespace BrushEngine
