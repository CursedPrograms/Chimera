// Chimera - Image menu commands and algorithms ported from PhotoCraft:
// Mode conversions, Direct Adjustments (all 21 incl. Shadows/Highlights, HDR Toning, Match Color,
// Replace Color, Equalize), Auto Tone/Contrast/Color, Image Rotation (180/90CW/90CCW/Arbitrary/Flip),
// Crop to selection, Trim, Reveal All, Duplicate, Apply Image, Calculations, Variables & Data Sets,
// CMYK Trap, and Analysis (Measurement Scale, Record Measurements, Scale Marker).
// after PhotoCraft (crates/algo/src/tone.rs, trap.rs, crates/engine/src/cmd/image_cmds.rs,
//                   adjust_cmds.rs, channel_cmds.rs, variables_cmds.rs, analysis_cmds.rs, extra_cmds.rs)
#pragma once
#include "doc.h"
#include "ops.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace MenuImage {

// ---------- Mode conversions ----------
bool convertDocMode(Doc& d, int newMode, bool ditherBitmap = true);
const char* colorModeName(int mode);

// ---------- Destructive Adjustments, after PhotoCraft (crates/algo/src/tone.rs, extra_cmds.rs) ----------
void applyAdjustmentToWork(Work& w, const Adjustment& a);

struct ShadowsHighlightsOpts {
    float shadowAmount = 35.0f;      // 0..100
    float shadowTone = 50.0f;        // 0..100
    float shadowRadius = 30.0f;      // 1..200
    float highlightAmount = 0.0f;    // 0..100
    float highlightTone = 50.0f;     // 0..100
    float highlightRadius = 30.0f;   // 1..200
    float color = 20.0f;             // -100..100
    float midtone = 0.0f;            // -100..100
};
void adjShadowsHighlights(Work& w, const ShadowsHighlightsOpts& opts);

struct HdrToningOpts {
    float radius = 30.0f;            // 1..200
    float strength = 0.5f;           // 0.1..4.0
    float gamma = 1.0f;              // 0.1..2.0
    float exposure = 0.0f;           // -5..5
    float detail = 30.0f;            // -100..300
    float shadow = 0.0f;             // -100..100
    float highlight = 0.0f;          // -100..100
    float vibrance = 0.0f;           // -100..100
    float saturation = 20.0f;        // -100..100
};
void adjHdrToning(Work& w, const HdrToningOpts& opts);

struct LabStats {
    float mean[3] = {};
    float stdDev[3] = {};
    bool valid = false;
};
LabStats computeLabStats(const Work& w);

struct MatchColorOpts {
    float luminance = 100.0f;        // 1..200
    float intensity = 100.0f;        // 1..200
    float fade = 0.0f;               // 0..100
    bool neutralize = false;
};
void adjMatchColor(Work& w, const LabStats* sourceStats, const MatchColorOpts& opts);

struct ReplaceColorOpts {
    float targetRgb[3] = {0.8f, 0.2f, 0.2f};
    float fuzziness = 40.0f;         // 0..200
    float hue = 0.0f;                // -180..180
    float saturation = 0.0f;         // -100..100
    float lightness = 0.0f;          // -100..100
};
void adjReplaceColor(Work& w, const ReplaceColorOpts& opts);

void adjEqualize(Work& w);

// ---------- Auto Tone / Auto Contrast / Auto Color, after PhotoCraft (crates/algo/src/tone/auto_levels.rs) ----------
void autoToneWork(Work& w);
void autoContrastWork(Work& w);
void autoColorWork(Work& w);

// ---------- Image Rotation & Canvas ops, after PhotoCraft (crates/engine/src/cmd/image_cmds.rs, extra_cmds.rs) ----------
void rotateDoc180(Doc& d);
void rotateDoc90(Doc& d, bool cw);
void rotateDocArbitrary(Doc& d, float degrees, const uint8_t bg[4]);
void flipDocCanvas(Doc& d, bool horiz);
bool cropDocToSelection(Doc& d);

enum TrimBasis { TRIM_TRANSPARENT = 0, TRIM_TOP_LEFT = 1, TRIM_BOTTOM_RIGHT = 2 };
bool trimDoc(Doc& d, int basis, bool top, bool bottom, bool left, bool right, Rect& outBounds);
bool revealAllDoc(Doc& d);
Doc duplicateDoc(const Doc& src, bool mergedOnly);

// ---------- Apply Image & Calculations, after PhotoCraft (crates/engine/src/cmd/channel_cmds.rs) ----------
enum ChannelPick {
    CH_RGB = 0, CH_RED = 1, CH_GREEN = 2, CH_BLUE = 3, CH_TRANSPARENCY = 4, CH_GRAY = 5, CH_ALPHA_BASE = 6
};
struct ApplyImageOpts {
    int srcLayerIdx = -1;            // -1 = Merged
    int srcChannel = CH_RGB;
    bool invert = false;
    int blend = 0;                   // BlendMode, or -1 = Add, -2 = Subtract
    float opacity = 1.0f;
    float scale = 1.0f;              // for Add / Subtract
    float offset = 0.0f;             // -255..255 for Add / Subtract
    bool preserveTransparency = false;
};
bool applyImageOp(Doc& dst, const Doc& src, const ApplyImageOpts& opts);

struct CalculationsOpts {
    int src1Layer = -1, src1Channel = CH_GRAY;
    bool src1Invert = false;
    int src2Layer = -1, src2Channel = CH_GRAY;
    bool src2Invert = false;
    int blend = 0;                   // BlendMode, or -1 = Add, -2 = Subtract
    float opacity = 1.0f;
    float scale = 1.0f, offset = 0.0f;
    int resultKind = 0;              // 0 = New Channel, 1 = Selection, 2 = New Document
    std::string channelName = "Alpha 1";
};
bool runCalculations(Doc& d, const CalculationsOpts& opts, Doc* outNewDoc = nullptr);

// ---------- Variables & Data Sets, after PhotoCraft (crates/engine/src/cmd/variables_cmds.rs) ----------
bool applyDataSet(Doc& d, int dataSetIndex, std::string& err);
int importDataSetsCsv(Doc& d, const std::string& csvText, std::string& err);

// ---------- CMYK Trap, after PhotoCraft (crates/algo/src/trap.rs) ----------
void trapCmykBuffer(std::vector<float>& px, int w, int h, int ch, int widthPx);
bool trapDocLayer(Doc& d, int widthPx);

// ---------- Analysis, after PhotoCraft (crates/engine/src/cmd/analysis_cmds.rs) ----------
struct MeasurementRow {
    std::string label;
    std::string source;              // "Selection", "Ruler", "Count"
    int count = 0;
    double area = 0.0;
    double perimeter = 0.0;
    double circularity = 0.0;
    double width = 0.0;
    double height = 0.0;
    double length = 0.0;
    double angleDeg = 0.0;
    double grayMin = 0.0, grayMax = 0.0, grayMean = 0.0, grayMedian = 0.0;
    double integratedDensity = 0.0;
    std::string units = "px";
};
MeasurementRow recordMeasurement(const Doc& d, const std::string& label);
void placeScaleMarkerLayer(Doc& d, float logicalLength, bool topCaption, bool whiteOnDark);

} // namespace MenuImage
