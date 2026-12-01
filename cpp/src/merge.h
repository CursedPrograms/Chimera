// Chimera - computational-photography merge family: Auto-Align Layers, Auto-Blend Layers,
// Photomerge, Merge to HDR Pro and Smart Object Stack Modes.
// Ported from PhotoCraft (crates/algo/src/features.rs, direct.rs, panorama.rs, panorama/blend.rs,
// pyramid.rs, dff.rs, hdr.rs, tone/checked_hdr.rs, stack.rs; crates/engine/src/cmd/align_cmds.rs,
// photo_cmds.rs, smart_cmds/stack_cache.rs).
#pragma once
#include "doc.h"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace Merge {

// ---------- numeric helpers (after PhotoCraft crates/algo/src/photo_util.rs) ----------

// Advance SplitMix64 state one step.
uint64_t splitmix64(uint64_t& state);

struct Rng {
    uint64_t state = 0;
    explicit Rng(uint64_t s = 0) : state(s) {}
    uint64_t next() { return splitmix64(state); }
    double unit() { return double(next() >> 11) / double(1ULL << 53); }
    size_t below(size_t n) { return size_t(next() % (n > 0 ? uint64_t(n) : 1ULL)); }
};

// Solve dense n x n linear system A x = b (row-major) by Gaussian elimination with partial pivoting.
std::optional<std::vector<double>> solveDense(size_t n, std::vector<double> a, std::vector<double> b);

// Weighted normal equations A^T A x = A^T b.
struct Normal {
    size_t n = 0;
    std::vector<double> ata;
    std::vector<double> atb;
    explicit Normal(size_t n_);
    void add(const std::vector<std::pair<size_t, double>>& row, double rhs, double w);
    std::optional<std::vector<double>> solve() const;
};

float bilinear(const float* buf, size_t w, size_t h, size_t ch, size_t c, float x, float y);
std::array<float, 4> catmullRom(float t);

// ---------- projective transforms and resampling (after PhotoCraft crates/algo/src/transform.rs) ----------

struct Homography {
    std::array<double, 9> m = {1, 0, 0, 0, 1, 0, 0, 0, 1};

    static Homography identity() { return Homography{}; }
    bool isIdentity() const;
    std::pair<double, double> apply(double x, double y) const;
    double w(double x, double y) const { return m[6] * x + m[7] * y + m[8]; }
    double frontSide(const std::array<double, 4>& r) const;
    Homography mul(const Homography& o) const;
    std::optional<Homography> inverse() const;
    static std::optional<Homography> rectToQuad(const std::array<double, 4>& r, const std::array<std::array<double, 2>, 4>& quad);
    double localScale(double x, double y) const;
    bool operator==(const Homography& o) const { return m == o.m; }
};

enum class Interp { Nearest, Bilinear, Bicubic };
Interp parseInterp(const std::string& s);
std::array<double, 4> bicubicWeights(double t);

// ---------- feature detection, descriptors and RANSAC (after PhotoCraft crates/algo/src/features.rs) ----------

constexpr size_t PATCH_RADIUS = 15;

struct Corner {
    float x = 0.0f;
    float y = 0.0f;
    float score = 0.0f;
};

using Descriptor = std::array<uint64_t, 4>;

enum class FeatureModel { Translation, Similarity, Homography };

std::vector<float> boxBlur(size_t w, size_t h, const float* v, size_t r);
std::vector<Corner> harris(size_t w, size_t h, const float* img, size_t maxCorners, float minDist, const uint8_t* valid = nullptr);
std::vector<Descriptor> describe(size_t w, size_t h, const float* img, const std::vector<Corner>& corners, bool upright);
uint32_t hamming(const Descriptor& a, const Descriptor& b);
std::vector<std::pair<size_t, size_t>> matchDescriptors(const std::vector<Descriptor>& a, const std::vector<Descriptor>& b, float ratio);
std::optional<Homography> fitModel(FeatureModel model, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst);
std::optional<std::pair<Homography, std::vector<size_t>>> ransac(
    FeatureModel model, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst,
    size_t iters, double threshold, uint64_t seed);
std::optional<std::pair<Homography, size_t>> registerPair(
    size_t w, size_t h, const float* reference, const float* moving,
    const uint8_t* validRef, const uint8_t* validMov, FeatureModel model);

// ---------- panorama alignment (after PhotoCraft crates/algo/src/panorama.rs) ----------

enum class Layout { Auto, Perspective, Cylindrical, Spherical, Collage, Reposition };
std::optional<Layout> parseLayout(const std::string& s);
const char* layoutName(Layout l);
const char* layoutLabel(Layout l);

enum class Projection { Plane, Cylinder, Sphere };
enum class Motion { Translation, Euclidean, Similarity, Homography };

std::optional<Homography> fitMotion(Motion motion, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst);
std::optional<std::pair<Homography, std::vector<size_t>>> ransacMotion(
    Motion motion, const std::vector<std::array<double, 2>>& src, const std::vector<std::array<double, 2>>& dst,
    size_t iters, double threshold, uint64_t seed);

struct Placement {
    Projection projection = Projection::Plane;
    double focal = 1.0;
    std::array<double, 2> center = {0.0, 0.0};
    double k1 = 0.0;
    Homography h = Homography::identity();

    std::array<double, 2> project(double x, double y) const;
    std::optional<std::pair<double, double>> unproject(double a, double b) const;
    std::pair<double, double> forward(double x, double y) const;
    std::optional<std::pair<double, double>> inverse(double u, double v) const;
    Placement scaled(double k) const;
    Placement translated(double dx, double dy) const;
    std::array<double, 4> bounds(double w, double h) const;
};

struct ImageFeatures {
    size_t w = 0, h = 0;
    std::vector<std::array<double, 2>> points;
    std::vector<Descriptor> desc;
};

struct PairMatch {
    size_t a = 0, b = 0;
    std::vector<std::array<double, 2>> ptsA;
    std::vector<std::array<double, 2>> ptsB;
    Homography homography = Homography::identity();
};

struct AlignOptions {
    Layout layout = Layout::Auto;
    std::optional<double> focal;
    std::optional<size_t> reference;
    bool geometric = false;
};

struct Alignment {
    Layout layout = Layout::Perspective;
    size_t reference = 0;
    std::vector<std::optional<Placement>> placements;
    double focal = 0.0;
    double k1 = 0.0;
    std::vector<std::tuple<size_t, size_t, size_t>> pairs;
    double rms = 0.0;
};

ImageFeatures detectFeatures(size_t w, size_t h, const float* luma, const uint8_t* valid, size_t maxCorners);
std::vector<PairMatch> matchPairs(const std::vector<ImageFeatures>& feats);
std::optional<double> focalFromHomography(const Homography& h, std::array<double, 2> ca, std::array<double, 2> cb);
std::optional<Alignment> alignFeatures(const std::vector<ImageFeatures>& feats, const std::vector<PairMatch>& matches, const AlignOptions& opts);

// ---------- direct (intensity-based) registration (after PhotoCraft crates/algo/src/direct.rs) ----------

struct Pose {
    static constexpr size_t N = 8;
    double dx = 0.0, dy = 0.0;
    double scale = 1.0, rot = 0.0;
    double aspect = 1.0, shear = 0.0;
    double px = 0.0, py = 0.0;

    static Pose identity() { return Pose{}; }
    std::array<double, N> toVec() const { return {dx, dy, scale, rot, aspect, shear, px, py}; }
    static Pose fromVec(const std::array<double, N>& v) { return Pose{v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]}; }
    static std::array<bool, N> freeParams(Motion motion);
    Homography matrix(size_t w, size_t h) const;
    bool operator==(const Pose& o) const { return toVec() == o.toVec(); }
};

struct Plane {
    size_t w = 0, h = 0;
    const float* luma = nullptr;
    const uint8_t* valid = nullptr; // optional: 0 = uncovered, non-zero = covered
};

struct Registration {
    Pose pose;
    Homography h = Homography::identity();
    double rms = 1e9;
    size_t overlap = 0;
    double correlation = 0.0;
};

struct DirectCost {
    double rms = 1e9;
    size_t overlap = 0;
    double correlation = 0.0;
};

Registration directRegister(const Plane& reference, const Plane& target, Motion motion, Pose init, size_t coarsen = 0);
std::pair<std::vector<float>, std::vector<uint8_t>> directWarp(const Plane& src, const Pose& pose);
// Exposed for direct unit tests (after PhotoCraft crates/algo/src/direct.rs tests)
DirectCost directCost(const Plane& reference, const Plane& target, const Pose& pose);
std::vector<std::pair<size_t, size_t>> directPyramidSizes(size_t w, size_t h);
std::vector<double> nelderMead(
    const std::function<double(const std::vector<double>&)>& f,
    const std::vector<double>& x0, const std::vector<double>& lo, const std::vector<double>& hi,
    const std::vector<double>& step, const std::vector<double>& tol);

// ---------- layer warping & Edit > Auto-Align Layers (after PhotoCraft photo_cmds.rs & align_cmds.rs) ----------

enum class RegistrationMode { Auto, Features, Intensity };

struct LayerSlice {
    const Layer* layer = nullptr;
    Rect area;
};

constexpr const char* NO_DETAIL_ERR = "Auto-Align couldn't find enough matching detail between the layers";

// Content bounds of a layer in document coordinates (tightest rect of alpha > 0).
Rect layerContentBounds(const Layer& l);

// Downsampled luminance and coverage of a layer over `area` by factor `k`.
void lumaAlpha(const Layer& l, Rect area, size_t k, size_t& sw, size_t& sh, std::vector<float>& luma, std::vector<float>& alpha);

std::optional<Homography> planeMatrix(const Placement& pl, std::pair<double, double> origin);

// Register images by features or intensity (shared by Auto-Align and Photomerge).
std::optional<Alignment> registerLayers(
    const std::vector<LayerSlice>& images, Layout layout, std::optional<size_t> reference,
    bool geometric, std::optional<double> focal35 = std::nullopt);

bool registerLayersDirect(
    const std::vector<LayerSlice>& images, Layout layout, size_t reference,
    Alignment& out, std::string& err);

// Warp a layer's pixels (and optional mask, preserving its border default) through a Placement.
bool warpPlacedLayer(
    const Layer& src, Rect srcRect, std::pair<double, double> origin,
    const Placement& pl, std::pair<double, double> offset, Interp interp,
    const Rect* keepMaskBounds, Layer& dst, std::string& err);

struct AutoAlignOpts {
    Layout projection = Layout::Auto;
    int referenceLayer = -1; // index into doc.layers, or -1 for auto (pinned / bottom selected)
    bool geometricCorrection = false;
    Interp interpolation = Interp::Bicubic;
    RegistrationMode registration = RegistrationMode::Auto;
};

struct AlignedLayerInfo {
    int layerIndex = -1;
    std::string model;
    size_t matches = 0;
    std::optional<Homography> matrix;
};

struct AutoAlignResult {
    int referenceLayer = -1;
    Layout layout = Layout::Perspective;
    std::string registrationUsed; // "features" or "intensity"
    double focal = 0.0;
    double k1 = 0.0;
    double rms = 0.0;
    std::vector<AlignedLayerInfo> aligned;
    std::vector<int> failed;
};

// Pixel layers among `selected` (sorted bottom to top, de-duplicated).
std::vector<int> selectedPixelLayers(const Doc& d, const std::vector<int>& selected);

// Whether a layer is pinned against moving (locked group). Background (layer 0 named "Background") is not pinned.
bool isLayerPinned(const Doc& d, int layerIndex);

// Edit > Auto-Align Layers (after PhotoCraft crates/engine/src/cmd/align_cmds.rs auto_align).
bool autoAlignLayers(Doc& d, const std::vector<int>& selected, const AutoAlignOpts& opts, AutoAlignResult& out, std::string& err);

// ---------- panorama photometric, seams and multi-band blend (after PhotoCraft crates/algo/src/panorama/blend.rs) ----------

struct RoiImage {
    int x0 = 0, y0 = 0;
    size_t w = 0, h = 0, ch = 3;
    std::vector<float> px;    // w * h * ch (colour channels, no alpha)
    std::vector<float> alpha; // w * h coverage 0..1
};

struct Photometric {
    std::vector<std::vector<float>> gains;
    std::array<double, 2> vignette = {0.0, 0.0};
    float factor(size_t i, size_t c, double r2) const;
};

struct BlendGeometry {
    const std::vector<Placement>* placements = nullptr;
    const std::vector<std::pair<size_t, size_t>>* sizes = nullptr;
    std::pair<double, double> offset = {0.0, 0.0};
};

Photometric photometric(
    const std::vector<RoiImage>& imgs,
    const std::vector<Placement>* placements,
    const std::vector<std::pair<size_t, size_t>>* sizes,
    bool gain, bool vignette);

std::vector<int32_t> seamLabels(
    size_t w, size_t h,
    const std::vector<std::vector<float>>& luma,
    const std::vector<std::vector<uint8_t>>& cover,
    const std::vector<size_t>& order);

size_t blendLevels(size_t w, size_t h);
bool multiband(
    size_t w, size_t h,
    const std::vector<RoiImage>& imgs,
    const std::vector<std::vector<float>>& weights,
    size_t levels,
    std::vector<float>& outPx,
    std::vector<float>& outCov);

// ---------- Laplacian pyramid & focus stack fusion (after PhotoCraft crates/algo/src/pyramid.rs) ----------

struct PyrLevel {
    size_t w = 0, h = 0;
    std::vector<float> px;
};

constexpr float HALO_MAX = 8.0f;

struct StackFusion {
    size_t energyRadius = 1;
    float halo = 2.0f;
    size_t guide = 2;
    std::optional<size_t> levels;
};

PyrLevel pyrReduce(const PyrLevel& l, size_t ch);
std::vector<float> pyrExpand(const PyrLevel& l, size_t ch, size_t w, size_t h);
std::vector<PyrLevel> gaussianPyramid(size_t w, size_t h, size_t ch, const float* px, size_t levels);
std::vector<PyrLevel> laplacianPyramid(size_t w, size_t h, size_t ch, const float* px, size_t levels);
std::vector<float> collapsePyramid(const std::vector<PyrLevel>& pyr, size_t ch);
size_t autoLevels(size_t w, size_t h);
size_t stackLevels(size_t w, size_t h);
std::vector<float> pyramidBlend(
    size_t w, size_t h, size_t ch,
    const std::vector<const float*>& images,
    const std::vector<std::vector<float>>& weights,
    size_t levels);
std::vector<float> fuseStack(
    size_t w, size_t h, size_t ch,
    const std::vector<const float*>& images,
    const std::vector<std::vector<float>>& luma,
    const std::vector<std::vector<float>>& alpha,
    const StackFusion& params);
std::vector<std::vector<float>> stackWeights(
    size_t w, size_t h,
    const std::vector<std::vector<float>>& luma,
    const std::vector<std::vector<float>>& alpha);
std::vector<std::vector<float>> panoramaWeights(
    size_t w, size_t h,
    const std::vector<std::vector<float>>& alpha);

// ---------- Depth from Focus (after PhotoCraft crates/algo/src/dff.rs) ----------

struct DepthParams {
    size_t scale = 1;
    size_t rIn = 1;
    size_t rOut = 3;
    size_t aggRadius = 3;
    float aggEps = 1e-4f;
    float lambda = 3.0f;
    float sigmaC = 0.04f;
    float gate = 1.0f;
    float robust = 1.0f;
};

struct DepthMap {
    std::vector<float> depth;
    std::vector<float> conf;
    size_t w = 0, h = 0;
};

std::vector<float> focusMeasure(const float* y, size_t w, size_t h, size_t rIn, size_t rOut);
DepthMap depthFromFocus(const std::vector<const float*>& luma, const float* guide, size_t w, size_t h, const DepthParams& params);

// ---------- seam_blend, content-aware edge fill & Edit > Auto-Blend Layers ----------

struct SeamBlendOpts {
    bool seamless = true;
    bool gains = true;
    const BlendGeometry* geometry = nullptr;
};

struct SeamBlendResult {
    std::vector<Layer> layers; // each has warped/blended pixels and seam mask over its ROI
    Layer composite;           // blended composite over `canvas`
    std::vector<std::vector<float>> gains;
    std::array<double, 2> vignette = {0.0, 0.0};
};

std::vector<size_t> seamOrder(const std::vector<Layer>& warped, size_t reference);
bool seamBlend(
    const std::vector<Layer>& warped, Rect canvas, const std::vector<size_t>& order,
    const SeamBlendOpts& opts, SeamBlendResult& out, std::string& err);

// Content-aware fill of transparent areas of `comp` over `canvas` (after PhotoCraft photo_cmds.rs content_aware_fill).
Layer contentAwareFillComposite(const Layer& comp, Rect canvas);

enum class AutoBlendMethod { Panorama, Stack };

struct AutoBlendOpts {
    AutoBlendMethod method = AutoBlendMethod::Panorama;
    bool seamlessTones = true;
    float haloControl = 2.0f; // 0..HALO_MAX (Stack Images)
    bool depthMap = false;    // Stack Images only: create hidden Depth layer
    bool contentAwareFill = false;
};

struct AutoBlendResult {
    AutoBlendMethod method = AutoBlendMethod::Panorama;
    std::vector<int> layerIndices;
    int blendedLayer = -1;
    int depthLayer = -1;
    int fillLayer = -1;
};

constexpr uint64_t MAX_BLEND_BYTES = 4ULL << 30;
uint64_t blendBytesPerPixel(uint64_t layers, uint64_t channels, bool fuse);

// Edit > Auto-Blend Layers (after PhotoCraft crates/engine/src/cmd/align_cmds.rs auto_blend).
bool autoBlendLayers(Doc& d, const std::vector<int>& selected, const AutoBlendOpts& opts, AutoBlendResult& out, std::string& err);

// ---------- File > Automate > Photomerge (after PhotoCraft crates/engine/src/cmd/photo_cmds.rs) ----------

struct PhotoSource {
    std::string name;
    Image img;
    std::optional<double> focalLength35mm;
    std::optional<double> exposureFactor; // shutter * iso / f_number^2 (used by Merge to HDR Pro)
};

PhotoSource photoSourceFromDoc(const Doc& d, const std::string& name);
bool photoSourceFromFile(const std::string& path, PhotoSource& out, std::string& err);

size_t bandBytesBound(size_t w, size_t h, size_t ch, size_t levels, size_t canvasW, size_t canvasH);
std::pair<size_t, size_t> estimatePhotomergeMemory(
    const std::vector<std::pair<size_t, size_t>>& sourceSizes,
    const std::vector<std::pair<size_t, size_t>>& placedSizes,
    size_t cw, size_t ch, size_t cc, size_t bpp, bool blend, bool fill);

struct PhotomergeOpts {
    Layout layout = Layout::Auto;
    bool blend = true;
    bool vignetteRemoval = false;
    bool geometricCorrection = false;
    bool contentAwareFill = false;
    double focalLength35 = 0.0; // 0 = auto / EXIF / estimated
    size_t memoryBudget = 0;    // 0 = default (2 GiB)
};

struct PhotomergeResult {
    Layout layout = Layout::Perspective;
    std::string referenceName;
    double focalLength35 = 0.0;
    double geometricK1 = 0.0;
    double rms = 0.0;
    std::vector<std::tuple<size_t, size_t, size_t>> pairs;
    std::vector<std::string> placed;
    std::vector<std::string> failed;
    std::vector<std::vector<float>> gains;
    std::array<double, 2> vignette = {0.0, 0.0};
    int width = 0, height = 0;
};

// File > Automate > Photomerge (after PhotoCraft crates/engine/src/cmd/photo_cmds.rs photomerge).
bool photomerge(
    const std::vector<PhotoSource>& sources,
    const PhotomergeOpts& opts,
    Doc& outDoc,
    PhotomergeResult& outRes,
    std::string& err);

// ---------- File > Automate > Merge to HDR Pro (after PhotoCraft crates/algo/src/hdr.rs & tone/checked_hdr.rs) ----------

float srgbToLinear(float v);
float linearToSrgb(float v);

struct HdrToning {
    float radius = 30.0f;     // 1..500 px (Merge to HDR Pro default: 7)
    float strength = 0.5f;    // 0.1..4 (Merge to HDR Pro default: 0.52)
    float gamma = 1.0f;       // 0.1..2 (1 = neutral; lower = more contrast)
    float exposure = 0.0f;    // -5..5 stops
    float detail = 30.0f;     // -100..300 %
    float shadow = 0.0f;      // -100..100
    float highlight = 0.0f;   // -100..100
    float vibrance = 0.0f;    // -100..100
    float saturation = 20.0f; // -100..100
    std::vector<std::pair<float, float>> curve;
};

enum class HdrError {
    Ok,
    InvalidGeometry,
    InvalidParameter,
    NonFiniteSample,
    WorkspaceLimit,
};

HdrError validateHdrToning(const HdrToning& p);
HdrError hdrToningChecked(std::vector<std::array<float, 4>>& px, size_t w, size_t h, const HdrToning& p);

enum class ToneMethodKind { LocalAdaptation, ExposureGamma, HighlightCompression, EqualizeHistogram };

struct ToneMethod {
    ToneMethodKind kind = ToneMethodKind::LocalAdaptation;
    HdrToning local;
    float exposure = 0.0f;
    float gamma = 1.0f;
};

std::vector<double> estimateExposures(const std::vector<const std::array<float, 4>*>& imgs, size_t count);
std::pair<int, int> mtbOffset(size_t w, size_t h, const float* reference, const float* img, size_t levels);
std::vector<size_t> sampleHdrPixels(size_t w, size_t h, const std::array<float, 4>* middle, size_t count);
std::vector<double> responseCurve(const std::vector<std::vector<uint8_t>>& z, const std::vector<double>& logDt, double lambda);

struct HdrMergeOpts {
    std::vector<double> exposures;
    bool removeGhosts = false;
    std::optional<size_t> ghostBase;
    std::optional<std::array<std::vector<double>, 3>> response;
};

struct HdrMerged {
    std::vector<std::array<float, 4>> px; // linear radiance RGBA
    std::array<std::vector<double>, 3> response;
    size_t ghostBase = 0;
    double ghostFraction = 0.0;
    double stops = 0.0;
};

HdrMerged hdrMerge(size_t w, size_t h, const std::vector<const std::array<float, 4>*>& imgs, const HdrMergeOpts& opts);
void hdrToneMap(std::vector<std::array<float, 4>>& px, size_t w, size_t h, const ToneMethod& method);

struct MergeToHdrOpts {
    std::vector<double> exposuresEv; // empty = EXIF or estimated; otherwise 1 EV per source
    bool align = true;
    bool removeGhosts = false;
    int ghostBase = -1; // -1 = auto
    bool outputLinear32 = false;
    ToneMethod tone;
    MergeToHdrOpts() {
        tone.kind = ToneMethodKind::LocalAdaptation;
        tone.local.radius = 7.0f;
        tone.local.strength = 0.52f;
    }
};

struct MergeToHdrResult {
    std::string exposureSource; // "params", "exif", or "estimated"
    std::vector<double> ev;
    std::vector<std::pair<int, int>> offsets;
    size_t ghostBase = 0;
    double ghostFraction = 0.0;
    double stops = 0.0;
    std::vector<std::array<float, 4>> linearRadiance; // full 32-bit float radiance
};

// File > Automate > Merge to HDR Pro (after PhotoCraft crates/engine/src/cmd/photo_cmds.rs merge_to_hdr).
bool mergeToHdrPro(
    const std::vector<PhotoSource>& sources,
    const MergeToHdrOpts& opts,
    Doc& outDoc,
    MergeToHdrResult& outRes,
    std::string& err);

// ---------- Layer > Smart Objects > Stack Mode & File > Scripts > Statistics ----------
// (after PhotoCraft crates/algo/src/stack.rs, crates/doc/src/mode.rs, crates/engine/src/cmd/automate_cmds.rs)

enum class StackMode {
    Entropy,
    Kurtosis,
    Majority,
    Maximum,
    Mean,
    Median,
    Minimum,
    Range,
    Skewness,
    StandardDeviation,
    Summation,
    Variance,
};

const char* stackModeId(StackMode m);
const char* stackModeLabel(StackMode m);
bool parseStackMode(const std::string& s, StackMode& out);

// Per-pixel, per-channel stack statistic over N straight RGBA float buffers (alpha > 0 contributes,
// output alpha is max input alpha). Matches PhotoCraft crates/algo/src/stack.rs bit-for-bit.
float stackIpow(float x, uint32_t k);
std::vector<std::array<float, 4>> stackCombine(const std::vector<std::vector<std::array<float, 4>>>& layers, StackMode mode);

// Apply Stack Mode over selected layers in `d`, inserting the combined result layer above them.
bool applyStackMode(Doc& d, const std::vector<int>& selected, StackMode mode, int& outLayerIdx, std::string& err);

// File > Scripts > Statistics: combine source images (optionally auto-aligned) into a new document.
bool imageStatistics(const std::vector<PhotoSource>& sources, StackMode mode, bool align, Doc& outDoc, std::string& err);

} // namespace Merge
