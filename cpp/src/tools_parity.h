// Chimera - Tools parity algorithms & option helpers ported from PhotoCraft:
// Eyedropper N×N averaging + layer-source sampling (crates/engine/src/cmd/sample_cmds.rs, eyedropper_ui.rs),
// Marquee Fixed Ratio / Fixed Size geometry (options_bar.rs),
// Move tool Auto-Select (canvas/move_ui.rs),
// Brush/Pencil/Eraser modes, Flow, Blend Mode, Auto Erase, Block Eraser & Symmetry (eraser_ui.rs, symmetry_ui.rs),
// Paint Bucket pattern/blend mode & Gradient blend mode/dither (options_bar.rs),
// Retouch options & Mixer Brush combinations (retouch_ui.rs, brush_controls.rs),
// Zoom/Hand/Rotate View helpers (options_bar.rs, zoom_tool.rs),
// Ruler 45-degree Shift constraint & scale readout (analysis_ui.rs).
#pragma once
#include "doc.h"
#include "ops.h"
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ToolsParity {

// ---- Eyedropper sampling (after PhotoCraft crates/engine/src/cmd/sample_cmds.rs) ----
static constexpr int SAMPLE_SIZES[7] = {1, 3, 5, 11, 31, 51, 101};
static constexpr int SAMPLE_MAX_ZOOM_BOX = 4096;

enum SampleLayers {
    SAMPLE_CURRENT = 0,
    SAMPLE_CURRENT_AND_BELOW,
    SAMPLE_ALL,
    SAMPLE_ALL_NO_ADJUSTMENTS,
    SAMPLE_CURRENT_AND_BELOW_NO_ADJUSTMENTS,
    SAMPLE_LAYERS_COUNT
};

// Centred size×size square at (x, y) clipped to canvas; empty if off-canvas or invalid size.
Rect sampleRect(double x, double y, int size, Rect canvas);
// At zoom > 1.0 returns sampleRect; at zoom <= 1.0 and size > 1 covers (size+1)/zoom screen pixels (#11751).
Rect sampleRectAt(double x, double y, int size, double zoom, Rect canvas);
// Samples alpha-weighted average colour from the specified layer set; converts to Rec.709 gray when maskTarget is true.
// Returns false if off-canvas or sampled region is completely transparent (leaving FG/BG unchanged).
bool sampleColorAt(const Doc& d, double x, double y, int sampleSize, int sampleLayers, bool maskTarget, double zoom, uint8_t outRgb[3]);

// ---- Marquee Fixed Ratio / Fixed Size (after PhotoCraft panels/options_bar.rs) ----
enum MarqueeStyle { MARQUEE_NORMAL = 0, MARQUEE_FIXED_RATIO, MARQUEE_FIXED_SIZE };
Rect computeMarqueeRect(float sx, float sy, float cx, float cy, int style, float fixedW, float fixedH, bool shift, bool alt);

// ---- Move tool Auto-Select (after PhotoCraft canvas/move_ui.rs) ----
// Finds topmost visible layer with alpha > 0 at (x, y). If selectGroup is true, sets outGroupId to its top-level group.
int autoSelectLayerAt(const Doc& d, int x, int y, bool selectGroup, int& outGroupId);

// ---- Brush / Pencil / Eraser parity (after PhotoCraft eraser_ui.rs, symmetry_ui.rs) ----
enum EraserMode { ERASER_BRUSH = 0, ERASER_PENCIL, ERASER_BLOCK };
enum SymmetryMode { SYM_OFF = 0, SYM_VERTICAL, SYM_HORIZONTAL, SYM_DUAL_AXIS, SYM_DIAGONAL, SYM_RADIAL, SYM_MANDALA, SYM_COUNT };

// Eraser Block edge in document pixels: 16 screen pixels at current zoom (#2770).
float eraserBlockSize(float zoom);
// Alt reverses Erase to History for a single stroke (after eraser_ui.rs drag_tool).
bool shouldEraseToHistory(bool eraseToHistoryOpt, bool altHeld);
// Pencil Auto Erase: true when pixel under start point matches fg color (draws bg instead).
bool shouldPencilAutoErase(const Doc& d, int x, int y, const uint8_t fg[3]);
// Symmetry transforms a document point around (cx, cy) into 1..N mirrored/rotated points.
std::vector<std::pair<float, float>> symmetryPoints(float x, float y, float cx, float cy, int mode, int radialCount = 6);

// Extended brush/eraser stroke supporting BlendMode, Flow (per-dab build-up), and hard Block mode.
Rect strokeToEx(Doc& d, Stroke& s, float x, float y, float size, float hardness, float opacity, float flow,
                int blendMode, const uint8_t rgb[3], bool erase, bool blockMode, bool first);

// ---- Paint Bucket & Gradient extended (after PhotoCraft options_bar.rs) ----
void bucketFillEx(Doc& d, int x, int y, const uint8_t rgba[4], const Image* pattern,
                  int tolerance, bool contiguous, bool sampleAll, bool antiAlias, float opacity, int blendMode);
void gradientFillEx(Doc& d, float x0, float y0, float x1, float y1, const uint8_t from[3], const uint8_t to[3],
                    int style, bool reverse, float opacity, int blendMode, bool dither);

// ---- Retouching & Mixer Brush parity (after PhotoCraft retouch_ui.rs, brush_controls.rs) ----
struct MixerCombination {
    const char* name;
    bool hasValues;
    float wet, load, mix;
};
extern const MixerCombination MIXER_COMBINATIONS[13];

// Alt flips Dodge<->Burn and Blur<->Sharpen (after retouch_ui.rs alt_flipped).
int altFlippedRetouch(int rtMode, bool altHeld);

// ---- Zoom / Hand helpers (after PhotoCraft options_bar.rs) ----
float computeFitZoom(float canvasW, float canvasH, int docW, int docH);
float computeFillZoom(float canvasW, float canvasH, int docW, int docH);
float computeScrubbyZoom(float startZoom, float dragDxScreen);

// ---- Ruler 45-degree Shift constraint & scale formatting (after PhotoCraft analysis_ui.rs #11985) ----
std::pair<double, double> constrainRuler45(double x0, double y0, double x1, double y1, bool shift);
std::string formatMeasuredLength(double pxLen, const MeasureScale& scale, bool useScale);

} // namespace ToolsParity
