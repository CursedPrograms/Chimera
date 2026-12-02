// Chimera - layer styles (Photoshop's layer effects): the data. Ported from PhotoCraft (github.com/storytold/photocraft,
// crates/doc/src/effects.rs and crates/engine/src/layer_style.rs, MIT OR Apache-2.0). Rendering is in layerfx.cpp.
//
// Angles are in degrees, counter-clockwise from 3 o'clock, and give the direction the light comes from. Sizes and
// distances are in pixels, opacities and percentages 0..1. Colours are RGB 0..1.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

enum { FX_DROP_SHADOW, FX_INNER_SHADOW, FX_OUTER_GLOW, FX_INNER_GLOW, FX_BEVEL, FX_SATIN, FX_COLOR_OVERLAY, FX_GRADIENT_OVERLAY,
       FX_PATTERN_OVERLAY, FX_STROKE, FX_KIND_COUNT };
enum { FXP_COLOR, FXP_GRADIENT, FXP_PATTERN };                 // what a stroke or glow paints with
enum { GLOW_SOFTER, GLOW_PRECISE };                            // glow technique
enum { GLOW_CENTER, GLOW_EDGE };                               // inner glow source
enum { STROKE_OUTSIDE, STROKE_INSIDE, STROKE_CENTER };         // stroke position
enum { BEVEL_OUTER, BEVEL_INNER, BEVEL_EMBOSS, BEVEL_PILLOW, BEVEL_STROKE_EMBOSS };
enum { BEVEL_SMOOTH, BEVEL_CHISEL_HARD, BEVEL_CHISEL_SOFT };

// An effect contour: a transfer curve over the effect's coverage. Empty xy = Linear. xy: input, output pairs in 0..1;
// corners (parallel to the points) bend the curve sharply there instead of passing smoothly through.
struct FxContour {
    std::string name = "Linear";
    std::vector<float> xy;
    std::vector<uint8_t> corners;
    bool linear() const { return xy.size() < 4; }
};
// The contour presets of Photoshop's Contour Picker (PhotoCraft's set)
int fxContourPresetCount();
FxContour fxContourPreset(int i);
std::vector<float> fxContourTable(const FxContour& c);   // the curve as a table (empty: Linear)
float fxTableAt(const std::vector<float>& l, float v);
// the gradient editor's stops (after PhotoCraft's gradient editor): the colour at t (0..1) as rendered, and adding /
// removing stops. A new stop takes the colour (or opacity) the gradient has there, so adding one changes nothing.
struct FxGradient;
std::array<float, 4> fxGradientSample(const FxGradient& g, float t);
int fxGradientAddColourStop(FxGradient& g, float t);     // its index (in stops, 4 floats each)
int fxGradientAddOpacityStop(FxGradient& g, float t);    // its index (in opacity, 2 floats each); empty = opaque first
bool fxGradientRemoveStop(FxGradient& g, bool opacity, int i);   // never below two stops; the last opacity stop pair clears

// A gradient: colour stops (position, r, g, b) and opacity stops (position, alpha; empty = opaque)
enum { FXG_LINEAR, FXG_RADIAL, FXG_ANGLE, FXG_REFLECTED, FXG_DIAMOND };
struct FxGradient {
    std::vector<float> stops = {0, 0, 0, 0, 1, 1, 1, 1};
    std::vector<float> opacity;
    int style = FXG_LINEAR;
    float angle = 90, scale = 1;
    bool reverse = false, align = true;
    float offset[2] = {0, 0};                    // the centre's offset, a fraction of the bounds
};

struct LayerEffect {
    int kind = FX_DROP_SHADOW;
    bool enabled = true;
    int blend = 0;                               // a BlendMode
    float opacity = 1;
    float color[3] = {0, 0, 0};
    // shadows, glows, satin
    float angle = 120, distance = 5, spread = 0, size = 5, noise = 0;
    bool globalLight = true, antiAlias = false;
    bool knocksOut = true;                       // Drop Shadow: the layer knocks out the shadow beneath it
    FxContour contour;
    // glows (and strokes' paint)
    int paint = FXP_COLOR;
    int technique = GLOW_SOFTER, source = GLOW_EDGE;
    float range = 0.5f, jitter = 0;
    FxGradient gradient;                         // gradient glows, strokes and Gradient Overlay
    bool dither = false;
    // patterns: Pattern Overlay, a pattern stroke or glow, and the bevel's Texture
    std::string pattern;
    float patternScale = 1, patternAngle = 0, phase[2] = {0, 0};
    bool link = true;                            // Link with Layer: tile from the layer, else the canvas
    // stroke
    int position = STROKE_OUTSIDE;
    bool overprint = false;
    // satin
    bool invert = true;
    // bevel & emboss
    int bevelStyle = BEVEL_INNER, bevelTechnique = BEVEL_SMOOTH;
    float depth = 1, soften = 0, altitude = 30;
    bool up = true;
    FxContour gloss; bool glossAntiAlias = false;
    int hiBlend = 0; float hiOpacity = 0.75f, hiColor[3] = {1, 1, 1};
    int shBlend = 0; float shOpacity = 0.75f, shColor[3] = {0, 0, 0};
    bool hasBevelContour = false; FxContour bevelContour; float bevelContourRange = 0.5f; bool bevelContourAntiAlias = false;
    bool hasTexture = false; float textureDepth = 1; bool textureInvert = false;

    std::string save() const;
    bool load(const std::string& blob);
};

const char* effectName(int kind);
LayerEffect defaultEffect(int kind);             // Photoshop's factory settings

// The document's light, for effects that use the global light
struct GlobalLight { float angle = 120, altitude = 30; };
