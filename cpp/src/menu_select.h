// Chimera - Select menu algorithms and helpers, after PhotoCraft
// (crates/algo/src/selection.rs, segment/focus.rs, segment/sky.rs,
// crates/engine/src/cmd/selection_cmds.rs, smartselect_cmds.rs, select_extra_cmds.rs).
#pragma once
#include "doc.h"
#include <string>
#include <vector>

namespace MenuSelect {

enum ColorRangePreset {
    CR_SAMPLED = 0,
    CR_REDS, CR_YELLOWS, CR_GREENS, CR_CYANS, CR_BLUES, CR_MAGENTAS,
    CR_HIGHLIGHTS, CR_MIDTONES, CR_SHADOWS,
    CR_SKIN_TONES, CR_OUT_OF_GAMUT,
    CR_COUNT
};
const char* colorRangePresetName(int preset);

struct ColorRangeOpts {
    int preset = CR_SAMPLED;
    float sampleRgb[3] = {0.0f, 0.482f, 0.718f};
    float fuzziness = 40.0f;         // 0..200 (0..100 for tonal presets)
    bool localized = false;
    float rangePct = 50.0f;          // 0..100 (% of longer canvas side)
    float sampleX = 0.0f, sampleY = 0.0f;
    float tonalLo = 190.0f, tonalHi = 255.0f; // 0..255
    bool invert = false;
};
std::vector<uint8_t> computeColorRange(const Image& img, const ColorRangeOpts& opts);

// Focus Area (after PhotoCraft crates/algo/src/segment/focus.rs)
std::vector<uint8_t> computeFocusArea(const Image& img, float inFocusRange, float noiseLevel);

// Select > Sky (after PhotoCraft crates/algo/src/segment/sky.rs)
std::vector<uint8_t> computeSelectSky(const Image& img, float threshold = 50.0f, float softness = 50.0f);

// Select > Grow (contiguous=true) / Similar (contiguous=false) (selection_cmds.rs grow_similar)
bool growOrSimilarSelection(const Image& img, std::vector<uint8_t>& sel, int tolerance, bool contiguous);

// Select > Transform Selection
bool transformSelectionMask(std::vector<uint8_t>& sel, int w, int h,
                            float scaleX, float scaleY, float angleDeg,
                            float tx, float ty, bool flipH, bool flipV);

// Select > Convert to Shape (vector_cmds.rs selection_to_shape)
bool convertSelectionToShape(Doc& d, const float color[3], double tolerance = 2.0);

// Select > Save Selection / Load Selection
enum SelectionOp { SEL_NEW = 0, SEL_ADD, SEL_SUBTRACT, SEL_INTERSECT };
void applySelectionOp(std::vector<uint8_t>& dst, const std::vector<uint8_t>& src, SelectionOp op, bool invertSrc);
bool saveSelectionToChannel(Doc& d, const std::string& name, int channelIdx, SelectionOp op);
bool loadSelectionFromSource(Doc& d, int sourceKind, int channelIdx, SelectionOp op, bool invert);

// Select > Find Layers
std::vector<int> findMatchingLayers(const Doc& d, const std::string& query, int kindFilter);

} // namespace MenuSelect
