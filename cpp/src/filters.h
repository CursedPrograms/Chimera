// Chimera - PhotoCraft Filter menu algorithms, dialogs and Last Filter dispatch.
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/algo/src/*, crates/engine/src/filters*.rs,
// MIT OR Apache-2.0).
#pragma once
#include "fx.h"
#include <cstdint>
#include <array>
#include <string>
#include <vector>

// ---------- shared filter record (used by dialogs, Last Filter, and Smart Filters) ----------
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

// Shared deterministic hash in [0, 1) after PhotoCraft (crates/algo/src/noise.rs hash01)
float fxHash01(int x, int y, uint32_t c, uint32_t seed);
// Rec. 601 luma after PhotoCraft (crates/algo/src/fxutil.rs luma)
inline float fxLuma(const float* px) { return 0.299f * px[0] + 0.587f * px[1] + 0.114f * px[2]; }
// Smoothstep after PhotoCraft (crates/algo/src/fxutil.rs smoothstep)
float fxSmoothstep(float edge0, float edge1, float x);

// ---------- Group 1: Blur (filter_blur.cpp) ----------
// after PhotoCraft (crates/algo/src/blur.rs, blur2.rs, shape_blur.rs)

enum FxBlurQuality { FX_BLUR_LOW = 0, FX_BLUR_MEDIUM = 1, FX_BLUR_HIGH = 2 };
enum FxSmartBlurMode { FX_SMART_NORMAL = 0, FX_SMART_EDGE_ONLY = 1, FX_SMART_OVERLAY_EDGE = 2 };
enum FxBlurShape {
    FX_SHAPE_CIRCLE = 0,
    FX_SHAPE_RING = 1,
    FX_SHAPE_SQUARE = 2,
    FX_SHAPE_DIAMOND = 3,
    FX_SHAPE_TRIANGLE = 4,
    FX_SHAPE_HEXAGON = 5,
    FX_SHAPE_STAR = 6,
    FX_SHAPE_HEART = 7,
    FX_SHAPE_CROSS = 8
};
enum FxDepthSource { FX_DEPTH_NONE = 0, FX_DEPTH_TRANSPARENCY = 1, FX_DEPTH_LAYER_MASK = 2 };

struct FxLensBlurSpec {
    float radius = 15.0f;
    int blades = 6;             // 3..8 (triangle..octagon)
    float curvature = 0.0f;     // 0..100
    float rotation = 0.0f;      // degrees
    int depth = FX_DEPTH_NONE;  // FxDepthSource
    float focal = 0.0f;         // 0..255
    bool invert = false;
    float brightness = 0.0f;    // 0..100 specular boost
    float threshold = 255.0f;   // 0..255 specular threshold
    float noise = 0.0f;         // 0..100
    bool gaussianNoise = false; // false = uniform, true = gaussian
    bool mono = false;
    uint32_t seed = 0;
    const std::vector<uint8_t>* maskData = nullptr;
    int maskW = 0;
    int maskH = 0;
};

std::vector<float> fxGaussianKernel(float sigma);
std::vector<float> fxGaussianBlurKernel(float radius);
void fxGaussianBlurExact(Work& w, float radius);
void fxBlur(Work& w);
void fxBlurMore(Work& w);
void fxSurfaceBlur(Work& w, float radius, float threshold);
void fxSurfaceBlurDirect(Work& w, float radius, float threshold);
void fxSurfaceBlurRanked(Work& w, float radius, float threshold);
void fxSmartBlur(Work& w, float radius, float threshold, int quality, int mode);
void fxShapeBlur(Work& w, float radius, int shape);
double fxShapeBlurSpanCount(float radius, int shape);
void fxLensBlur(Work& w, const FxLensBlurSpec& spec);

// ---------- Group 2: Blur Gallery (filter_blur_gallery.cpp) ----------
// after PhotoCraft (crates/algo/src/gallery.rs)

struct FxFieldPin {
    float x = 0.5f;
    float y = 0.5f;
    float blur = 15.0f;
};

struct FxIrisPin {
    float x = 0.5f;
    float y = 0.5f;
    float radiusX = 0.35f;
    float radiusY = 0.25f;
    float angle = 0.0f;
    float roundness = 0.0f;  // 0..100
    float feather = 0.5f;    // 0..0.999
    float blur = 15.0f;      // 0..500
};

struct FxSpinPin {
    float x = 0.5f;
    float y = 0.5f;
    float radiusX = 0.3f;
    float radiusY = 0.3f;
    float angle = 0.0f;      // -360..360
    float blurAngle = 15.0f; // 0..360
};

struct FxBlurPath {
    std::vector<std::pair<float, float>> points;
    float speed = 50.0f;     // 0..500
    float taper = 0.0f;      // 0..100
};

void fxFieldBlur(Work& w, FxBox b, const std::vector<FxFieldPin>& pins);
void fxIrisBlur(Work& w, FxBox b, const std::vector<FxIrisPin>& pins);
void fxTiltShift(Work& w, FxBox b, float blur, float cx, float cy, float angle, float focus, float transition);
void fxSpinBlur(Work& w, FxBox b, const std::vector<FxSpinPin>& pins);
void fxPathBlur(Work& w, FxBox b, const std::vector<FxBlurPath>& paths);

// ---------- Group 3: Distort (filter_distort.cpp) ----------
// after PhotoCraft (crates/algo/src/distort2.rs)

enum FxUndefinedAreas { FX_UNDEF_WRAP = 0, FX_UNDEF_REPEAT = 1, FX_UNDEF_TRANSPARENT = 2 };
enum FxZigZagStyle { FX_ZIGZAG_POND_RIPPLES = 0, FX_ZIGZAG_OUT_FROM_CENTER = 1, FX_ZIGZAG_AROUND_CENTER = 2 };

float fxShearCurveAt(const std::vector<std::pair<float, float>>& pts, float t);
void fxDisplace(Work& w, FxBox b, float scaleH, float scaleV, bool stretch, int undefined,
                const float* mapRgba, int mapW, int mapH, int mapCh = 4);
void fxShear(Work& w, FxBox b, const std::vector<std::pair<float, float>>& pts, int undefined);
void fxZigZag(Work& w, FxBox b, float amount, float ridges, int style);

// ---------- Group 4: Noise (filter_noise.cpp) ----------
// after PhotoCraft (crates/algo/src/noise.rs, denoise.rs, crates/engine/src/filters.rs)

void fxDespeckle(Work& w);
void fxDustAndScratches(Work& w, float radius, float threshold);
void fxReduceNoise(Work& w, float strength, float preserveDetails, float reduceColorNoise, float sharpenDetails, bool removeJpegArtifact);

// ---------- Group 5: Pixelate (filter_pixelate.cpp) ----------
// after PhotoCraft (crates/algo/src/pixelate.rs)

enum FxMezzotintType {
    FX_MEZZO_FINE_DOTS = 0,
    FX_MEZZO_MEDIUM_DOTS = 1,
    FX_MEZZO_GRAINY_DOTS = 2,
    FX_MEZZO_COARSE_DOTS = 3,
    FX_MEZZO_SHORT_LINES = 4,
    FX_MEZZO_MEDIUM_LINES = 5,
    FX_MEZZO_LONG_LINES = 6,
    FX_MEZZO_SHORT_STROKES = 7,
    FX_MEZZO_MEDIUM_STROKES = 8,
    FX_MEZZO_LONG_STROKES = 9
};

void fxColorHalftone(Work& w, FxBox b, float maxRadius, const float angles[4]);
void fxFacet(Work& w);
void fxFragment(Work& w);
void fxMezzotint(Work& w, int type, uint32_t seed);

// ---------- Group 6: Render (filter_render.cpp) ----------
// after PhotoCraft (crates/algo/src/render.rs, lens_flare.rs, lens_flare_data.rs, render2.rs)

enum FxLensType { FX_LENS_ZOOM = 0, FX_LENS_PRIME35 = 1, FX_LENS_PRIME105 = 2, FX_LENS_MOVIE_PRIME = 3 };
enum FxLightKind { FX_LIGHT_SPOT = 0, FX_LIGHT_POINT = 1, FX_LIGHT_INFINITE = 2 };
enum FxTextureChannel { FX_TEX_NONE = 0, FX_TEX_RED = 1, FX_TEX_GREEN = 2, FX_TEX_BLUE = 3, FX_TEX_ALPHA = 4, FX_TEX_LUMINANCE = 5 };

struct FxLight {
    int kind = FX_LIGHT_SPOT;
    float x = 0.25f, y = 0.2f, z = 0.6f;
    float targetX = 0.5f, targetY = 0.55f;
    float angle = 135.0f, elevation = 45.0f;
    float color[3] = {1.0f, 1.0f, 1.0f};
    float intensity = 75.0f;   // -100..100
    float cone = 45.0f;        // 1..89
    float hotspot = 50.0f;     // 0..100
    float radius = 0.8f;       // 0.01..10
};

struct FxLightingSpec {
    std::vector<FxLight> lights;
    float gloss = 0.0f;        // -100..100
    float metallic = 0.0f;     // -100..100
    float exposure = 0.0f;     // -100..100
    float ambience = 8.0f;     // -100..100
    int texture = FX_TEX_NONE;
    float height = 50.0f;      // 0..100
    bool whiteIsHigh = true;
};

struct FxFlameSpec {
    int flameType = 0;         // 0..5 (OneAlong, MultiAlong, MultiPathDir, MultiVarious, Candle, MultiOneDir)
    float length = 150.0f;     // 1..1000
    bool randomizeLength = false;
    float width = 40.0f;       // 1..1000
    float angle = 0.0f;        // degrees
    float interval = 60.0f;    // 1..1000
    bool adjustIntervalForLoops = true;
    bool useCustomColor = false;
    float customColor[4] = {1.0f, 0.5f, 0.1f, 1.0f};
    float turbulent = 25.0f;   // 0..100
    float jag = 25.0f;         // 0..100
    float opacity = 75.0f;     // 0..100
    float flameLines = 20.0f;  // 1..100
    float bottomAlignment = 20.0f; // 0..100
    int flameStyle = 0;        // 0=Normal, 1=Violent, 2=Flat
    int flameShape = 0;        // 0=Parallel, 1=ToCenter, 2=Spread, 3=Oval, 4=Pointed
    bool randomizeShapes = false;
    uint32_t seed = 0;
    int quality = 2;           // 0..4
};

struct FxTreeSpec {
    int baseTreeType = 1;      // 1..34
    int lightDirection = 3;    // 1..5
    float leavesAmount = 50.0f;// 0..100
    float leavesSize = 100.0f; // 0..200
    float branchesHeight = 100.0f;    // 50..300
    float branchesThickness = 100.0f; // 50..200
    bool defaultLeaves = true;
    float leavesColor[4] = {0.24f, 0.52f, 0.16f, 1.0f};
    bool customBranchColor = false;
    float branchesColor[4] = {0.36f, 0.25f, 0.16f, 1.0f};
    bool flatShading = false;
    uint32_t seed = 0;
    float x = 0.5f, y = 0.95f;
    float size = 0.8f;         // 0.05..2.0
};

struct FxFrameSpec {
    int frame = 1;             // 1..16
    float margin = 4.0f;       // 0..30
    float size = 50.0f;        // 1..100
    float arrangement = 50.0f; // 1..100
    int lines = 1;             // 1..5
    float thickness = 30.0f;   // 1..100
    float fade = 0.0f;         // 0..100
    float vineColor[4] = {0.25f, 0.4f, 0.15f, 1.0f};
    float flowerColor[4] = {0.9f, 0.3f, 0.45f, 1.0f};
    float leafColor[4] = {0.3f, 0.6f, 0.2f, 1.0f};
    uint32_t seed = 0;
};

void fxFibers(Work& w, FxBox b, float variance, float strength, uint32_t seed, const uint8_t fg[3], const uint8_t bg[3]);
void fxLensFlare(Work& w, FxBox b, float brightness, float cxNorm, float cyNorm, int lensType);
void fxLightingEffects(Work& w, FxBox b, const FxLightingSpec& spec);
void fxFlame(Work& w, FxBox b, const FxFlameSpec& spec, const std::vector<std::vector<std::pair<float, float>>>* paths = nullptr);
void fxTree(Work& w, FxBox b, const FxTreeSpec& spec);
void fxPictureFrame(Work& w, FxBox b, const FxFrameSpec& spec);
const char* const* fxTreeTypeNames(int& countOut);
const char* const* fxFrameStyleNames(int& countOut);

// ---------- Group 7: Sharpen (filter_sharpen.cpp) ----------
// after PhotoCraft (crates/algo/src/sharpen.rs, sharpen/exact.rs, engine/src/filters.rs)
void fxUnsharpMaskExact(Work& w, float amount, float radius, float threshold);
void fxSharpen(Work& w);
void fxSharpenMore(Work& w);
void fxSharpenEdges(Work& w);
void fxSmartSharpen(Work& w, float amount, float radius, float reduceNoise);

// ---------- Group 8: Stylize (filter_stylize.cpp) ----------
// after PhotoCraft (crates/algo/src/stylize2.rs, stylize2/extrude.rs, stylize2/wind.rs, oil.rs)
enum FxDiffuseMode { FX_DIFFUSE_NORMAL = 0, FX_DIFFUSE_DARKEN = 1, FX_DIFFUSE_LIGHTEN = 2, FX_DIFFUSE_ANISOTROPIC = 3 };
enum FxExtrudeType { FX_EXTRUDE_BLOCKS = 0, FX_EXTRUDE_PYRAMIDS = 1 };
enum FxTileFill { FX_TILE_BG = 0, FX_TILE_FG = 1, FX_TILE_INVERSE = 2, FX_TILE_UNALTERED = 3 };
enum FxWindMethod { FX_WIND_WIND = 0, FX_WIND_BLAST = 1, FX_WIND_STAGGER = 2 };

struct FxExtrudeSpec {
    int kind = FX_EXTRUDE_BLOCKS;
    float size = 30.0f;       // 2..255
    float depth = 30.0f;      // 1..255
    bool levelBased = false;
    bool solidFront = false;
    bool maskIncomplete = false;
    uint32_t seed = 0;
};

struct FxOilPaintSpec {
    float stylization = 4.0f;   // 0.1..10
    float cleanliness = 5.0f;   // 0..10
    float scale = 1.0f;         // 0.1..10
    float bristleDetail = 5.0f; // 0..10
    bool lighting = true;
    float angle = -60.0f;       // -180..180
    float shine = 1.0f;         // 0..10
};

void fxDiffuse(Work& w, int mode, uint32_t seed);
void fxExtrude(Work& w, FxBox b, const FxExtrudeSpec& spec);
void fxExtrudeDirect(Work& w, FxBox b, const FxExtrudeSpec& spec);
int fxOilRoundI32(float v);
void fxOilPaint(Work& w, const FxOilPaintSpec& spec);
void fxTiles(Work& w, FxBox b, int count, float maxOffset, int fillMode, uint32_t seed, const uint8_t fg[3], const uint8_t bg[3]);
void fxTraceContour(Work& w, float level, bool upper);
void fxWind(Work& w, int method, bool fromRight, uint32_t seed);
void fxWindDirect(Work& w, int method, bool fromRight, uint32_t seed);

// ---------- Group 9: Video (filter_video.cpp) ----------
// after PhotoCraft (crates/algo/src/video.rs)
void fxDeInterlace(Work& w, FxBox b, bool eliminateEven, bool interpolate);
void fxNtscColors(Work& w);

// ---------- Group 10: Other (filter_other.cpp) ----------
// after PhotoCraft (crates/algo/src/other.rs, other2.rs)
enum FxHsbModel { FX_HSB_RGB = 0, FX_HSB_HSB = 1, FX_HSB_HSL = 2 };

void fxCustom(Work& w, const float* kernel, int kernelLen, float scale, float offset);
void fxRgbToHsb(const float c[3], float out[3]);
void fxRgbToHsl(const float c[3], float out[3]);
void fxHsbToRgb(const float c[3], float out[3]);
void fxHslToRgb(const float c[3], float out[3]);
void fxHsbHsl(Work& w, int inputModel, int outputModel);
void fxMinMax(Work& w, float radius, bool isMax, bool preserveRoundness);
void fxOffset(Work& w, FxBox b, int dx, int dy, int undefinedMode);

// ---------- Group 11a: Filter Gallery (filter_gallery.cpp & filter_cutout.cpp) ----------
// after PhotoCraft (crates/algo/src/artistic.rs, artistic_fx.rs, cutout/*)
enum FxGalleryParamKind { FX_GP_RANGE = 0, FX_GP_CHOICE = 1, FX_GP_BOOL = 2 };

struct FxGalleryParamDef {
    const char* key;
    const char* label;
    FxGalleryParamKind kind;
    float minV, maxV, def;
    const char* const* choices;
    int nChoices;
};

struct FxGalleryFilterMeta {
    const char* key;
    const char* name;
    int category; // 0=Artistic, 1=Brush Strokes, 2=Distort, 3=Sketch, 4=Stylize, 5=Texture
    int nParams;
    bool hasGlowColor;
    FxGalleryParamDef params[8];
};

struct FxGalleryEffect {
    int filter = 0; // 0..46
    float v[8] = {};
    float fg[3] = {0, 0, 0};
    float bg[3] = {1, 1, 1};
    float color[4] = {0.0f, 0.62f, 1.0f, 1.0f};
};

void fxCutoutRGB(std::vector<std::array<float, 3>>& rgb, int w, int h, int levels, float simplicity, float fidelity);
int fxGalleryFilterCount();
const FxGalleryFilterMeta& fxGalleryFilterMeta(int idx);
FxGalleryEffect fxGalleryDefaultEffect(int idx, const uint8_t fg[3], const uint8_t bg[3]);
void fxFilterGallery(Work& w, FxBox b, const std::vector<FxGalleryEffect>& stack);
void packGalleryStack(FilterRecord& r, const std::vector<FxGalleryEffect>& stack);
std::vector<FxGalleryEffect> unpackGalleryStack(const FilterRecord& r);
bool drawFilterGalleryUI(FilterRecord& r);

// ---------- Group 11b: Liquify (filter_liquify.cpp) ----------
// after PhotoCraft (crates/algo/src/liquify.rs)
enum FxLiquifyTool {
    FX_LIQ_FORWARD_WARP = 0,
    FX_LIQ_RECONSTRUCT = 1,
    FX_LIQ_SMOOTH = 2,
    FX_LIQ_TWIRL_CW = 3,
    FX_LIQ_TWIRL_CCW = 4,
    FX_LIQ_PUCKER = 5,
    FX_LIQ_BLOAT = 6,
    FX_LIQ_PUSH_LEFT = 7,
    FX_LIQ_FREEZE = 8,
    FX_LIQ_THAW = 9,
    FX_LIQ_LASSO_MASK = 10,
    FX_LIQ_RECONSTRUCT_ALL = 11,
    FX_LIQ_FREEZE_ALL = 12,
    FX_LIQ_THAW_ALL = 13,
    FX_LIQ_INVERT_FREEZE = 14
};

struct FxLiquifyStroke {
    int tool = FX_LIQ_FORWARD_WARP;
    double size = 100.0;
    double density = 50.0;
    double pressure = 100.0;
    double rate = 80.0;
    double amount = 100.0;
    std::vector<std::array<double, 3>> points; // [x, y, pressure]
};

struct FxLiquifyField {
    FxBox bounds = {0, 0, 0, 0};
    double cell = 2.0;
    int w = 0, h = 0;
    std::vector<std::array<float, 2>> d;
    std::vector<float> freeze;

    static double autoCell(FxBox b);
    FxLiquifyField(FxBox b, double cellSize);
    bool isIdentity() const;
    float maxDisplacement() const;
    std::array<double, 2> sample(double x, double y) const;
    float freezeAt(double x, double y) const;
    void applyLasso(const FxLiquifyStroke& s);
    void dab(const FxLiquifyStroke& s, double cx, double cy, double ddx, double ddy, double pointPressure, double weight);
    void applyStroke(const FxLiquifyStroke& s);
};

double fxLiquifyFalloff(double t2, double density);
void fxLiquifyApply(Work& w, const FxLiquifyField& field);
void packLiquifyStrokes(FilterRecord& r, const std::vector<FxLiquifyStroke>& strokes);
std::vector<FxLiquifyStroke> unpackLiquifyStrokes(const FilterRecord& r);
bool drawLiquifyDialogUI(FilterRecord& r, const Doc& doc);

// ---------- Group 11c: Lens Correction, Adaptive Wide Angle, Vanishing Point (filter_lens_geo.cpp) ----------
// after PhotoCraft (crates/algo/src/lens.rs, wideangle.rs, vanishing.rs)
enum FxLensEdgeMode { FX_LENS_EDGE_TRANSPARENT = 0, FX_LENS_EDGE_EXTENSION = 1, FX_LENS_EDGE_COLOR = 2 };

struct FxLensProfile {
    double k1 = 0, k2 = 0, p1 = 0, p2 = 0;
    double vignette[3] = {0, 0, 0};
    double caRed = 0, caBlue = 0;
};

struct FxLensCorrection {
    bool useProfile = false;
    double profileFocal35mm = 35.0;
    bool correctDistortion = true;
    bool correctVignette = true;
    bool correctCa = true;
    double distortion = 0.0;      // -100..100
    double redCyan = 0.0;         // -100..100
    double blueYellow = 0.0;      // -100..100
    double vignetteAmount = 0.0;  // -100..100
    double vignetteMidpoint = 50.0;
    double vertical = 0.0;        // -100..100
    double horizontal = 0.0;      // -100..100
    double angle = 0.0;           // degrees
    double scale = 100.0;         // 50..150
    int edgeMode = FX_LENS_EDGE_TRANSPARENT;
    float edgeColor[4] = {0, 0, 0, 1};
};

FxLensProfile fxLensGenericProfile(double focal35mm);
double fxLensStraightenAngle(double ax, double ay, double bx, double by);
double fxLensAutoScale(const FxLensCorrection& lc, FxBox frame);
void fxLensCorrection(Work& w, FxBox frame, const FxLensCorrection& lc);
bool drawLensCorrectionUI(FilterRecord& r, const Doc& doc);

enum FxWideModel { FX_WIDE_AUTO = 0, FX_WIDE_FISHEYE = 1, FX_WIDE_PERSPECTIVE = 2, FX_WIDE_FULL_SPHERICAL = 3 };
enum FxWideOrientation { FX_WIDE_FREE = 0, FX_WIDE_HORIZ = 1, FX_WIDE_VERT = 2 };

struct FxWideConstraint { double ax = 0, ay = 0, bx = 0, by = 0; int orientation = FX_WIDE_FREE; };
struct FxWideAngle {
    int model = FX_WIDE_AUTO;
    double focalLength = 0.0;
    double cropFactor = 1.0;
    double scale = 100.0;
    std::vector<FxWideConstraint> constraints;
};
struct FxWideCamera {
    int model = FX_WIDE_PERSPECTIVE;
    double f = 500.0, cx = 0, cy = 0, w = 1, h = 1;
    FxWideCamera(const FxWideAngle& p, FxBox frame);
    std::array<double, 3> ray(double x, double y) const;
    bool pixel(const std::array<double, 3>& d, double& px, double& py) const;
    std::vector<std::array<double, 2>> arc(double ax, double ay, double bx, double by, int n) const;
};
struct FxWideMesh {
    int nx = 0, ny = 0;
    std::vector<std::pair<std::array<double, 2>, std::array<double, 2>>> verts;
    std::vector<std::vector<std::array<double, 2>>> curves;
    double residual = 0.0;
    std::array<double, 2> map(FxBox frame, double x, double y) const;
};
FxWideMesh fxWideAngleSolve(const FxWideAngle& p, FxBox frame);
void fxWideAngleApply(Work& w, FxBox frame, const FxWideAngle& p);
bool drawWideAngleUI(FilterRecord& r, const Doc& doc);

enum FxVpCheck { FX_VP_VALID = 0, FX_VP_QUESTIONABLE = 1, FX_VP_INVALID = 2 };
struct FxVpPlane {
    std::array<std::array<double, 2>, 4> corners{};
    bool focal(double cx, double cy, double& fOut) const;
    int check(double cx, double cy) const;
    FxVpPlane normalized() const;
};
struct FxVpScene {
    std::vector<FxVpPlane> planes;
    double focal = 500.0, cx = 0, cy = 0;
    static FxVpScene create(const FxVpPlane& first, double cx, double cy, double fallbackFocal);
    int tearOff(int from, int edge, double angleDeg, double depth);
    int planeAt(double x, double y) const;
};
int fxVpCloneStroke(const FxVpScene& sc, Work& w, double srcX, double srcY,
                    const std::vector<std::array<double, 2>>& points, double size, double hardness, float opacity);
bool drawVanishingPointUI(FilterRecord& r, const Doc& doc);

// ---------- Group 11d: RAW Develop / Camera Raw Filter (filter_camera_raw.cpp) ----------
// after PhotoCraft (crates/algo/src/camera_raw.rs & camera_raw/*)
enum FxVignetteStyle { FX_VIG_HIGHLIGHT_PRIORITY = 0, FX_VIG_COLOR_PRIORITY = 1, FX_VIG_PAINT_OVERLAY = 2 };

struct FxCameraRawWheel {
    float hue = 0.0f; // 0..360
    float sat = 0.0f; // 0..100
    float lum = 0.0f; // -100..100
    bool neutral() const { return sat == 0.0f && lum == 0.0f; }
};

struct FxCameraRaw {
    // Basic
    float temperature = 0.0f, tint = 0.0f, exposure = 0.0f, contrast = 0.0f;
    float highlights = 0.0f, shadows = 0.0f, whites = 0.0f, blacks = 0.0f;
    float texture = 0.0f, clarity = 0.0f, dehaze = 0.0f, vibrance = 0.0f, saturation = 0.0f;
    // Tone Curve
    float curveHighlights = 0.0f, curveLights = 0.0f, curveDarks = 0.0f, curveShadows = 0.0f;
    float curveSplits[3] = {25.0f, 50.0f, 75.0f};
    std::vector<std::array<float, 2>> pointCurve;
    std::vector<std::array<float, 2>> pointCurveRed;
    std::vector<std::array<float, 2>> pointCurveGreen;
    std::vector<std::array<float, 2>> pointCurveBlue;
    // Color Mixer (HSL): Red, Orange, Yellow, Green, Aqua, Blue, Purple, Magenta
    float hslHue[8] = {};
    float hslSat[8] = {};
    float hslLum[8] = {};
    // Color Grading
    FxCameraRawWheel gradeShadows, gradeMidtones, gradeHighlights, gradeGlobal;
    float gradeBlending = 50.0f, gradeBalance = 0.0f;
    // Detail
    float sharpenAmount = 0.0f, sharpenRadius = 1.0f, sharpenDetail = 25.0f, sharpenMasking = 0.0f;
    float noiseLuminance = 0.0f, noiseLuminanceDetail = 50.0f, noiseColor = 0.0f, noiseColorDetail = 50.0f;
    // Effects
    float grainAmount = 0.0f, grainSize = 25.0f, grainRoughness = 50.0f;
    float vignetteAmount = 0.0f, vignetteMidpoint = 50.0f, vignetteRoundness = 0.0f;
    float vignetteFeather = 50.0f, vignetteHighlights = 0.0f;
    int vignetteStyle = FX_VIG_HIGHLIGHT_PRIORITY;
    uint32_t seed = 0;
    // Calibration
    float shadowTint = 0.0f;
    float calibrationHue[3] = {};
    float calibrationSat[3] = {};
    // Meta
    float pixelScale = 1.0f;
    float encodingGamma = 0.0f;

    bool isIdentity() const;
};

bool fxCameraRawValidateCurve(const std::vector<std::array<float, 2>>& pts);
std::vector<float> fxCameraRawCurveLut(const std::vector<std::array<float, 2>>& pts, size_t n);
std::array<float, 8> fxCameraRawBandWeights(float h);
std::array<float, 3> fxCameraRawCalibrationWeights(float hue);
void fxCameraRawAutoTone(const Work& w, FxCameraRaw& p);
void fxCameraRawDevelop(Work& w, const FxCameraRaw& p, bool keepFloat = false);
void packCameraRaw(FilterRecord& r, const FxCameraRaw& p);
FxCameraRaw unpackCameraRaw(const FilterRecord& r);
bool drawCameraRawUI(FilterRecord& r, const Doc& doc);

// ---------- Dispatcher & Dialog UI (filters.cpp) ----------
FilterRecord filterDefaultRecord(const std::string& id, const uint8_t fg[3], const uint8_t bg[3]);
bool filterHasDialog(const std::string& id);
bool applyFilterRecord(Work& w, const Doc& doc, FxBox b, const FilterRecord& rec);
bool drawFilterDialogUI(FilterRecord& rec, const Doc& doc);
