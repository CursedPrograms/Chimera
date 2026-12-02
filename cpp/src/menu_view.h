// Chimera - Filter extras (Relight, Color to Alpha) & View menu algorithms
// (Proof Setup / Viénot 1999 Dichromat, Gamut Warning, 32-bit Preview, Guide Layout),
// after PhotoCraft (crates/algo/src/relight.rs, color_to_alpha.rs,
// crates/engine/src/proof_sim.rs, crates/engine/src/cmd/file_cmds.rs).
#pragma once
#include "doc.h"
#include <string>
#include <vector>

namespace MenuView {

// ---- Filter > Render > Relight... (after PhotoCraft crates/algo/src/relight.rs) ----
struct RelightOpts {
    float angle = 45.0f;       // degrees (-180..180)
    float elevation = 45.0f;   // degrees (0..90)
    float intensity = 60.0f;   // 0..100
    float ambient = 35.0f;     // 0..100
    float warmth = 15.0f;      // -100..100
    float softness = 35.0f;    // 1..100
};
void applyRelight(Image& img, const RelightOpts& opts);

// ---- Filter > Other > Color to Alpha... (after PhotoCraft crates/algo/src/color_to_alpha.rs) ----
struct ColorToAlphaOpts {
    float color[3] = {1.0f, 1.0f, 1.0f};
    float transparencyThreshold = 0.0f; // 0..1
    float opacityThreshold = 1.0f;      // 0..1
};
float c2aUnmixPixel(float rgb[3], const float key[3], float transThresh, float opacThresh);
void applyColorToAlpha(Image& img, const ColorToAlphaOpts& opts);

// ---- View > Proof Setup / Proof Colors / Gamut Warning / 32-bit Preview ----
enum ProofKind {
    PROOF_WORKING_CMYK = 0,
    PROOF_CYAN_PLATE,
    PROOF_MAGENTA_PLATE,
    PROOF_YELLOW_PLATE,
    PROOF_BLACK_PLATE,
    PROOF_CMY_PLATE,
    PROOF_LEGACY_MAC_18,
    PROOF_SRGB,
    PROOF_MONITOR_RGB,
    PROOF_PROTANOPIA,
    PROOF_DEUTERANOPIA,
    PROOF_COUNT
};
const char* proofKindName(int kind);

struct ViewDisplayOpts {
    bool proofColors = false;
    int proofKind = PROOF_WORKING_CMYK;
    bool gamutWarning = false;
    bool hdrPreview = false;
    float hdrExposure = 0.0f;   // -20..20 stops
    float hdrGamma = 1.0f;      // 0.1..9.99
};

// Viénot, Brettel & Mollon (1999) dichromat simulation on linear RGB 0..1
void simulateDichromatLinear(const float rgbLin[3], bool protan, float outLin[3]);
bool isOutOfCmykGamut(float r, float g, float b);
void applyProofPixel(float rgb[3], int proofKind);
void applyViewDisplayTransform(Image& view, Rect dirty, const ViewDisplayOpts& opts);

// ---- View > Guides ----
struct GuideLayoutOpts {
    int columns = 3;
    float colGutter = 20.0f;
    int rows = 2;
    float rowGutter = 20.0f;
    float marginTop = 20.0f, marginLeft = 20.0f, marginBottom = 20.0f, marginRight = 20.0f;
    bool clearExisting = false;
};
int addGuideUnique(Doc& d, bool vertical, float pos);
int applyGuideLayout(Doc& d, const GuideLayoutOpts& opts);
int addGuidesFromShape(Doc& d, int layerIdx);
int clearCanvasGuides(Doc& d);

} // namespace MenuView
