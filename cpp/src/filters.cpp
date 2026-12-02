// Chimera - Unified FilterRecord defaults, dispatcher, and ImGui dialog controls.
// Keeps every PhotoCraft filter's parameters, live preview, Last Filter (Ctrl+F),
// and Smart Filters driven from one table.
#include "filters.h"
#include "blend.h"
#include "doc.h"
#include <SDL.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstring>

FilterRecord filterDefaultRecord(const std::string& id, const uint8_t fg[3], const uint8_t bg[3]) {
    FilterRecord r;
    r.id = id;
    if (fg) std::memcpy(r.fg, fg, 3);
    if (bg) std::memcpy(r.bg, bg, 3);

    // ---- Blur ----
    if (id == "filter.blur.average") { r.label = "Average"; }
    else if (id == "filter.blur.blur") { r.label = "Blur"; }
    else if (id == "filter.blur.blurMore") { r.label = "Blur More"; }
    else if (id == "filter.blur.boxBlur") { r.label = "Box Blur"; r.pf[0] = 6.0f; }
    else if (id == "filter.blur.gaussianBlur") { r.label = "Gaussian Blur"; r.pf[0] = 4.0f; }
    else if (id == "filter.blur.motionBlur") { r.label = "Motion Blur"; r.pf[0] = 0.0f; r.pf[1] = 10.0f; }
    else if (id == "filter.blur.radialBlur") {
        r.label = "Radial Blur";
        r.pf[0] = 10.0f; r.pi[0] = 0; r.pi[1] = 1; r.pf[1] = 0.5f; r.pf[2] = 0.5f;
    }
    else if (id == "filter.blur.surfaceBlur") {
        // PhotoCraft defaults: radius=5 (1..100), threshold=15 (2..255)
        r.label = "Surface Blur";
        r.pf[0] = 5.0f;
        r.pf[1] = 15.0f;
    }
    else if (id == "filter.blur.smartBlur") {
        // PhotoCraft defaults: radius=3 (0.1..100), threshold=25 (0.1..100), quality=high(2), mode=normal(0)
        r.label = "Smart Blur";
        r.pf[0] = 3.0f;
        r.pf[1] = 25.0f;
        r.pi[0] = FX_BLUR_HIGH;
        r.pi[1] = FX_SMART_NORMAL;
    }
    else if (id == "filter.blur.shapeBlur") {
        // PhotoCraft defaults: radius=10 (5..1000), shape=circle(0)
        r.label = "Shape Blur";
        r.pf[0] = 10.0f;
        r.pi[0] = FX_SHAPE_CIRCLE;
    }
    else if (id == "filter.blur.lensBlur") {
        // PhotoCraft defaults: radius=15, blades=6 (index 3), curvature=0, rotation=0,
        // depth=none(0), focal=0, invert=false, brightness=0, threshold=255, noise=0, uniform(0), mono=false
        r.label = "Lens Blur";
        r.pf[0] = 15.0f;   // radius
        r.pf[1] = 0.0f;    // curvature
        r.pf[2] = 0.0f;    // rotation
        r.pf[3] = 0.0f;    // focal distance
        r.pf[4] = 0.0f;    // specular brightness
        r.pf[5] = 255.0f;  // specular threshold
        r.pf[6] = 0.0f;    // noise amount
        r.pi[0] = 3;       // iris blades index: 0=3..5=8 (3 -> hexagon=6)
        r.pi[1] = FX_DEPTH_NONE;
        r.pi[2] = 0;       // distribution: 0=uniform, 1=gaussian
        r.pi[3] = 1;       // seed
        r.pb[0] = false;   // invert depth
        r.pb[1] = false;   // monochromatic noise
    }
    // ---- Blur Gallery ----
    else if (id == "filter.blurGallery.fieldBlur") {
        // extraF stores [x, y, blur] triplets per pin
        r.label = "Field Blur";
        r.extraF = {0.5f, 0.5f, 15.0f};
        r.pi[0] = 0; // selected pin index
    }
    else if (id == "filter.blurGallery.irisBlur") {
        r.label = "Iris Blur";
        r.pf[0] = 15.0f;  // blur (0..500)
        r.pf[1] = 0.5f;   // centerX
        r.pf[2] = 0.5f;   // centerY
        r.pf[3] = 0.35f;  // radiusX
        r.pf[4] = 0.25f;  // radiusY
        r.pf[5] = 0.0f;   // angle (-180..180)
        r.pf[6] = 0.0f;   // roundness (0..100)
        r.pf[7] = 0.5f;   // feather (0..0.99)
    }
    else if (id == "filter.blurGallery.tiltShift") {
        r.label = "Tilt-Shift";
        r.pf[0] = 15.0f;  // blur (0..500)
        r.pf[1] = 0.5f;   // centerX
        r.pf[2] = 0.5f;   // centerY
        r.pf[3] = 0.0f;   // angle (-180..180)
        r.pf[4] = 0.1f;   // focus (0..2)
        r.pf[5] = 0.15f;  // transition (0.001..2)
    }
    else if (id == "filter.blurGallery.pathBlur") {
        r.label = "Path Blur";
        r.pf[0] = 50.0f;  // speed (0..500)
        r.pf[1] = 0.0f;   // taper (0..100)
        r.pf[2] = 0.2f;   // startX
        r.pf[3] = 0.5f;   // startY
        r.pf[4] = 0.5f;   // midX
        r.pf[5] = 0.5f;   // midY
        r.pf[6] = 0.8f;   // endX
        r.pf[7] = 0.5f;   // endY
    }
    else if (id == "filter.blurGallery.spinBlur") {
        r.label = "Spin Blur";
        r.pf[0] = 15.0f;  // blurAngle (0..360)
        r.pf[1] = 0.5f;   // centerX
        r.pf[2] = 0.5f;   // centerY
        r.pf[3] = 0.3f;   // radiusX
        r.pf[4] = 0.3f;   // radiusY
        r.pf[5] = 0.0f;   // angle (-360..360)
    }
    // ---- Distort ----
    else if (id == "filter.distort.displace") {
        r.label = "Displace";
        r.pf[0] = 10.0f;  // horizontal scale (-999..999)
        r.pf[1] = 10.0f;  // vertical scale (-999..999)
        r.pi[0] = 0;      // 0 = stretch to fit, 1 = tile
        r.pi[1] = FX_UNDEF_REPEAT;
        r.pi[2] = -1;     // -1 = current layer, >=0 = doc layer index, -2 = file
    }
    else if (id == "filter.distort.shear") {
        r.label = "Shear";
        r.extraF = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}; // 5 curve points at t = 0, 0.25, 0.5, 0.75, 1
        r.pi[0] = FX_UNDEF_WRAP;
    }
    else if (id == "filter.distort.zigZag") {
        r.label = "ZigZag";
        r.pf[0] = 10.0f;  // amount (-100..100)
        r.pf[1] = 5.0f;   // ridges (0..20)
        r.pi[0] = FX_ZIGZAG_POND_RIPPLES;
    }
    // ---- Noise ----
    else if (id == "filter.noise.despeckle") {
        r.label = "Despeckle";
    }
    else if (id == "filter.noise.dustAndScratches") {
        r.label = "Dust & Scratches";
        r.pf[0] = 1.0f;   // radius (1..500)
        r.pf[1] = 0.0f;   // threshold (0..255)
    }
    else if (id == "filter.noise.reduceNoise") {
        r.label = "Reduce Noise";
        r.pf[0] = 6.0f;   // strength (0..10)
        r.pf[1] = 60.0f;  // preserveDetails (0..100)
        r.pf[2] = 45.0f;  // reduceColorNoise (0..100)
        r.pf[3] = 25.0f;  // sharpenDetails (0..100)
        r.pb[0] = false;  // removeJpegArtifact
    }
    // ---- Pixelate ----
    else if (id == "filter.pixelate.colorHalftone") {
        r.label = "Color Halftone";
        r.pf[0] = 8.0f;    // maxRadius (4..127)
        r.pf[1] = 108.0f;  // channel 1 angle
        r.pf[2] = 162.0f;  // channel 2 angle
        r.pf[3] = 90.0f;   // channel 3 angle
        r.pf[4] = 45.0f;   // channel 4 angle
    }
    else if (id == "filter.pixelate.facet") { r.label = "Facet"; }
    else if (id == "filter.pixelate.fragment") { r.label = "Fragment"; }
    else if (id == "filter.pixelate.mezzotint") {
        r.label = "Mezzotint";
        r.pi[0] = FX_MEZZO_FINE_DOTS;
        r.pi[1] = 1; // seed
    }
    // ---- Render ----
    else if (id == "filter.render.fibers") {
        r.label = "Fibers";
        r.pf[0] = 16.0f; // variance (1..64)
        r.pf[1] = 4.0f;  // strength (1..64)
        r.pi[0] = 1;     // seed
    }
    else if (id == "filter.render.lensFlare") {
        r.label = "Lens Flare";
        r.pf[0] = 100.0f; // brightness (10..300)
        r.pf[1] = 0.5f;   // centerX
        r.pf[2] = 0.5f;   // centerY
        r.pi[0] = FX_LENS_ZOOM;
    }
    else if (id == "filter.render.lightingEffects") {
        r.label = "Lighting Effects";
        r.pi[0] = FX_LIGHT_SPOT;
        r.pi[1] = FX_TEX_NONE;
        r.pf[0] = 0.25f; r.pf[1] = 0.2f; r.pf[2] = 0.6f; // light x, y, z
        r.pf[3] = 0.5f;  r.pf[4] = 0.55f;                // target x, y
        r.pf[5] = 135.0f; r.pf[6] = 45.0f;               // angle, elevation
        r.pf[7] = 75.0f;  r.pf[8] = 45.0f; r.pf[9] = 50.0f; r.pf[10] = 0.8f; // intensity, cone, hotspot, radius
        r.pf[11] = 0.0f;  r.pf[12] = 0.0f; r.pf[13] = 0.0f; r.pf[14] = 8.0f; r.pf[15] = 50.0f; // gloss, metallic, exposure, ambience, height
        r.pb[0] = true; // whiteIsHigh
        r.color[0] = 1.0f; r.color[1] = 1.0f; r.color[2] = 1.0f; r.color[3] = 1.0f;
    }
    else if (id == "filter.render.flame") {
        r.label = "Flame";
        r.pi[0] = 0; // flameType (0..5)
        r.pi[1] = 0; // flameStyle (0..2)
        r.pi[2] = 0; // flameShape (0..4)
        r.pi[3] = 2; // quality (0..4)
        r.pi[4] = 0; // seed
        r.pf[0] = 150.0f; // length
        r.pf[1] = 40.0f;  // width
        r.pf[2] = 0.0f;   // angle
        r.pf[3] = 60.0f;  // interval
        r.pf[4] = 25.0f;  // turbulent
        r.pf[5] = 25.0f;  // jag
        r.pf[6] = 75.0f;  // opacity
        r.pf[7] = 20.0f;  // flameLines
        r.pf[8] = 20.0f;  // bottomAlignment
        r.pb[0] = false;  // randomizeLength
        r.pb[1] = true;   // adjustIntervalForLoops
        r.pb[2] = false;  // useCustomColor
        r.pb[3] = false;  // randomizeShapes
        r.color[0] = 1.0f; r.color[1] = 0.5f; r.color[2] = 0.1f; r.color[3] = 1.0f;
    }
    else if (id == "filter.render.tree") {
        r.label = "Tree";
        r.pi[0] = 0; // treeType index (0..33 -> 1..34)
        r.pi[1] = 3; // lightDirection (1..5)
        r.pi[2] = 0; // seed
        r.pf[0] = 50.0f;  // leavesAmount
        r.pf[1] = 100.0f; // leavesSize
        r.pf[2] = 100.0f; // branchesHeight
        r.pf[3] = 100.0f; // branchesThickness
        r.pf[4] = 0.5f;   // x
        r.pf[5] = 0.95f;  // y
        r.pf[6] = 0.8f;   // size
        r.pb[0] = true;   // defaultLeaves
        r.pb[1] = false;  // customBranchColor
        r.pb[2] = false;  // flatShading
        r.extraF = {0.24f, 0.52f, 0.16f, 0.36f, 0.25f, 0.16f}; // leavesColor RGB, branchesColor RGB
    }
    else if (id == "filter.render.pictureFrame") {
        r.label = "Picture Frame";
        r.pi[0] = 0; // frame style index (0..15 -> 1..16)
        r.pi[1] = 1; // lines (1..5)
        r.pi[2] = 0; // seed
        r.pf[0] = 4.0f;  // margin (0..30)
        r.pf[1] = 50.0f; // size (1..100)
        r.pf[2] = 50.0f; // arrangement (1..100)
        r.pf[3] = 30.0f; // thickness (1..100)
        r.pf[4] = 0.0f;  // fade (0..100)
        r.extraF = {0.25f, 0.4f, 0.15f, 0.9f, 0.3f, 0.45f, 0.3f, 0.6f, 0.2f}; // vine, flower, leaf RGB
    }
    // ---- Sharpen ----
    else if (id == "filter.sharpen.sharpen") { r.label = "Sharpen"; }
    else if (id == "filter.sharpen.sharpenEdges") { r.label = "Sharpen Edges"; }
    else if (id == "filter.sharpen.sharpenMore") { r.label = "Sharpen More"; }
    else if (id == "filter.sharpen.smartSharpen") {
        r.label = "Smart Sharpen";
        r.pf[0] = 100.0f; // amount (1..500%)
        r.pf[1] = 1.0f;   // radius (0.1..64 px)
        r.pf[2] = 10.0f;  // reduceNoise (0..100%)
    }
    // ---- Stylize ----
    else if (id == "filter.stylize.diffuse") {
        r.label = "Diffuse";
        r.pi[0] = FX_DIFFUSE_NORMAL;
        r.pi[1] = 0; // seed
    }
    else if (id == "filter.stylize.extrude") {
        r.label = "Extrude";
        r.pi[0] = FX_EXTRUDE_BLOCKS;
        r.pi[1] = 0; // depthMode: 0=Random, 1=Level-based
        r.pi[2] = 0; // seed
        r.pf[0] = 30.0f; // size (2..255)
        r.pf[1] = 30.0f; // depth (1..255)
        r.pb[0] = false; // solidFrontFaces
        r.pb[1] = false; // maskIncompleteBlocks
    }
    else if (id == "filter.stylize.oilPaint") {
        r.label = "Oil Paint";
        r.pf[0] = 4.0f;   // stylization (0.1..10)
        r.pf[1] = 5.0f;   // cleanliness (0..10)
        r.pf[2] = 1.0f;   // scale (0.1..10)
        r.pf[3] = 5.0f;   // bristleDetail (0..10)
        r.pf[4] = -60.0f; // angle (-180..180)
        r.pf[5] = 1.0f;   // shine (0..10)
        r.pb[0] = true;   // lighting
    }
    else if (id == "filter.stylize.tiles") {
        r.label = "Tiles";
        r.pi[0] = 10;          // count (1..99)
        r.pi[1] = FX_TILE_BG;  // fill
        r.pi[2] = 0;           // seed
        r.pf[0] = 10.0f;       // maxOffset (1..99%)
    }
    else if (id == "filter.stylize.traceContour") {
        r.label = "Trace Contour";
        r.pf[0] = 128.0f; // level (0..255)
        r.pi[0] = 0;      // 0=Lower, 1=Upper
    }
    else if (id == "filter.stylize.wind") {
        r.label = "Wind";
        r.pi[0] = FX_WIND_WIND;
        r.pi[1] = 0; // 0=From the Right, 1=From the Left
        r.pi[2] = 0; // seed
    }
    // ---- Video ----
    else if (id == "filter.video.deInterlace") {
        r.label = "De-Interlace";
        r.pi[0] = 0; // 0=Odd Fields, 1=Even Fields
        r.pi[1] = 0; // 0=Interpolation, 1=Duplication
    }
    else if (id == "filter.video.ntscColors") { r.label = "NTSC Colors"; }
    // ---- Other ----
    else if (id == "filter.other.custom") {
        r.label = "Custom";
        r.extraF.assign(25, 0.0f);
        r.extraF[12] = 1.0f; // identity 5x5
        r.pf[0] = 1.0f;      // scale (1..9999)
        r.pf[1] = 0.0f;      // offset (-9999..9999)
    }
    else if (id == "filter.other.hsbHsl") {
        r.label = "HSB/HSL";
        r.pi[0] = FX_HSB_RGB; // inputMode
        r.pi[1] = FX_HSB_HSB; // outputMode (rowOrder)
    }
    else if (id == "filter.other.maximum") {
        r.label = "Maximum";
        r.pf[0] = 1.0f; // radius (0.2..500)
        r.pi[0] = 0;    // 0=Roundness, 1=Squareness
    }
    else if (id == "filter.other.minimum") {
        r.label = "Minimum";
        r.pf[0] = 1.0f; // radius (0.2..500)
        r.pi[0] = 0;    // 0=Roundness, 1=Squareness
    }
    else if (id == "filter.other.offset") {
        r.label = "Offset";
        r.pi[0] = 0;               // horizontal
        r.pi[1] = 0;               // vertical
        r.pi[2] = FX_UNDEF_WRAP;   // undefinedAreas: 0=Wrap, 1=Repeat, 2=Transparent
    }
    // ---- Filter Gallery ----
    else if (id == "filter.filterGallery") {
        r.label = "Filter Gallery";
        r.pi[0] = 0; // active layer in effect stack
        packGalleryStack(r, {fxGalleryDefaultEffect(0, r.fg, r.bg)});
    }
    // ---- Liquify ----
    else if (id == "filter.liquify") {
        r.label = "Liquify";
        r.pi[0] = FX_LIQ_FORWARD_WARP;
        r.pf[0] = 100.0f; // size
        r.pf[1] = 50.0f;  // density
        r.pf[2] = 100.0f; // pressure
        r.pf[3] = 80.0f;  // rate
        r.pf[4] = 100.0f; // reconstruct amount
    }
    // ---- Lens Correction, Adaptive Wide Angle, Vanishing Point ----
    else if (id == "filter.lensCorrection") {
        r.label = "Lens Correction";
        r.pb[0] = false;  // useProfile
        r.pb[1] = true;   // correctDistortion
        r.pb[2] = true;   // correctCa
        r.pb[3] = true;   // correctVignette
        r.pf[0] = 0.0f;   // distortion
        r.pf[1] = 0.0f;   // redCyan
        r.pf[2] = 0.0f;   // blueYellow
        r.pf[3] = 0.0f;   // vignetteAmount
        r.pf[4] = 50.0f;  // vignetteMidpoint
        r.pf[5] = 0.0f;   // vertical
        r.pf[6] = 0.0f;   // horizontal
        r.pf[7] = 0.0f;   // angle
        r.pf[8] = 100.0f; // scale
        r.pf[9] = 35.0f;  // profileFocal35mm
        r.pi[0] = FX_LENS_EDGE_TRANSPARENT;
        r.color[0] = 0.0f; r.color[1] = 0.0f; r.color[2] = 0.0f; r.color[3] = 1.0f;
    }
    else if (id == "filter.adaptiveWideAngle") {
        r.label = "Adaptive Wide Angle";
        r.pi[0] = FX_WIDE_AUTO;
        r.pi[1] = FX_WIDE_FREE;
        r.pf[0] = 0.0f;   // focalLength (0 = auto)
        r.pf[1] = 1.0f;   // cropFactor
        r.pf[2] = 100.0f; // scale
    }
    else if (id == "filter.vanishingPoint") {
        r.label = "Vanishing Point";
        r.pi[0] = 0;      // mode: 0=Edit Plane, 1=Set Source, 2=Paint Clone
        r.pf[0] = 0.35f;  // clone source X (normalized)
        r.pf[1] = 0.50f;  // clone source Y (normalized)
        r.pf[4] = 36.0f;  // brush size
        r.pf[5] = 50.0f;  // hardness %
        r.pf[6] = 100.0f; // opacity %
        r.extraF = {0.15f, 0.25f, 0.85f, 0.25f, 0.90f, 0.85f, 0.10f, 0.85f};
    }
    // ---- RAW Develop / Camera Raw Filter ----
    else if (id == "filter.cameraRaw") {
        r.label = "RAW Develop Filter";
        packCameraRaw(r, FxCameraRaw{});
    }
    // ---- Existing Chimera filters (for Last Filter & Smart Filters) ----
    else if (id == "filter.distort.twirl") { r.label = "Twirl"; r.pf[0] = 50.0f; }
    else if (id == "filter.distort.pinch") { r.label = "Pinch"; r.pf[0] = 50.0f; }
    else if (id == "filter.distort.spherize") { r.label = "Spherize"; r.pf[0] = 100.0f; r.pi[0] = 0; }
    else if (id == "filter.distort.wave") {
        r.label = "Wave";
        r.pi[0] = 5; r.pf[0] = 10.0f; r.pf[1] = 120.0f; r.pf[2] = 5.0f; r.pf[3] = 35.0f; r.pi[1] = 0; r.pi[2] = 1;
    }
    else if (id == "filter.distort.ripple") { r.label = "Ripple"; r.pf[0] = 100.0f; r.pi[0] = 1; }
    else if (id == "filter.distort.polarCoordinates") { r.label = "Polar Coordinates"; r.pi[0] = 0; }
    else if (id == "filter.noise.addNoise") { r.label = "Add Noise"; r.pf[0] = 12.5f; r.pb[0] = false; r.pb[1] = false; r.pi[0] = 1234; }
    else if (id == "filter.noise.median") { r.label = "Median"; r.pi[0] = 2; }
    else if (id == "filter.pixelate.crystallize") { r.label = "Crystallize"; r.pf[0] = 10.0f; r.pi[0] = 1; }
    else if (id == "filter.pixelate.mosaic") { r.label = "Mosaic"; r.pf[0] = 10.0f; }
    else if (id == "filter.pixelate.pointillize") { r.label = "Pointillize"; r.pf[0] = 6.0f; r.pi[0] = 1; }
    else if (id == "filter.render.clouds") { r.label = "Clouds"; r.pi[0] = 1; }
    else if (id == "filter.render.differenceClouds") { r.label = "Difference Clouds"; r.pi[0] = 1; }
    else if (id == "filter.sharpen.unsharpMask") { r.label = "Unsharp Mask"; r.pf[0] = 100.0f; r.pf[1] = 2.0f; r.pf[2] = 0.0f; }
    else if (id == "filter.stylize.emboss") { r.label = "Emboss"; r.pf[0] = 135.0f; r.pf[1] = 3.0f; r.pf[2] = 100.0f; }
    else if (id == "filter.stylize.findEdges") { r.label = "Find Edges"; }
    else if (id == "filter.stylize.solarize") { r.label = "Solarize"; }
    else if (id == "filter.other.highPass") { r.label = "High Pass"; r.pf[0] = 10.0f; }

    return r;
}

bool filterHasDialog(const std::string& id) {
    if (id == "filter.blur.average" || id == "filter.blur.blur" || id == "filter.blur.blurMore" ||
        id == "filter.render.clouds" || id == "filter.render.differenceClouds" ||
        id == "filter.stylize.findEdges" || id == "filter.stylize.solarize" ||
        id == "filter.noise.despeckle" || id == "filter.pixelate.facet" || id == "filter.pixelate.fragment" ||
        id == "filter.sharpen.sharpen" || id == "filter.sharpen.sharpenEdges" || id == "filter.sharpen.sharpenMore" ||
        id == "filter.video.ntscColors") {
        return false;
    }
    return !id.empty();
}

bool applyFilterRecord(Work& w, const Doc& doc, FxBox b, const FilterRecord& r) {
    const std::string& id = r.id;
    // ---- Blur ----
    if (id == "filter.blur.average") {
        Doc tmp = doc;
        filterAverage(tmp, w);
        return true;
    }
    if (id == "filter.blur.blur") { fxBlur(w); return true; }
    if (id == "filter.blur.blurMore") { fxBlurMore(w); return true; }
    if (id == "filter.blur.boxBlur") { filterBoxBlur(w, std::max(1, (int)std::lround(r.pf[0]))); return true; }
    if (id == "filter.blur.gaussianBlur") { fxGaussianBlurExact(w, r.pf[0]); return true; }
    if (id == "filter.blur.motionBlur") { fxMotionBlur(w, r.pf[0], r.pf[1]); return true; }
    if (id == "filter.blur.radialBlur") { fxRadialBlur(w, b, r.pf[0], r.pi[0] == 1, r.pi[1], r.pf[1], r.pf[2]); return true; }
    if (id == "filter.blur.surfaceBlur") { fxSurfaceBlur(w, r.pf[0], r.pf[1]); return true; }
    if (id == "filter.blur.smartBlur") { fxSmartBlur(w, r.pf[0], r.pf[1], r.pi[0], r.pi[1]); return true; }
    if (id == "filter.blur.shapeBlur") { fxShapeBlur(w, r.pf[0], r.pi[0]); return true; }
    if (id == "filter.blur.lensBlur") {
        FxLensBlurSpec sp;
        sp.radius = r.pf[0];
        sp.curvature = r.pf[1];
        sp.rotation = r.pf[2];
        sp.focal = r.pf[3];
        sp.brightness = r.pf[4];
        sp.threshold = r.pf[5];
        sp.noise = r.pf[6];
        sp.blades = 3 + std::clamp(r.pi[0], 0, 5);
        sp.depth = r.pi[1];
        sp.gaussianNoise = r.pi[2] == 1;
        sp.seed = (uint32_t)r.pi[3];
        sp.invert = r.pb[0];
        sp.mono = r.pb[1];
        if (sp.depth == FX_DEPTH_LAYER_MASK && !doc.layers.empty() && doc.active >= 0 && doc.active < (int)doc.layers.size()) {
            const Layer& lay = doc.layers[doc.active];
            if (lay.hasMask && !lay.mask.empty()) {
                sp.maskData = &lay.mask;
                sp.maskW = lay.img.w;
                sp.maskH = lay.img.h;
            }
        }
        fxLensBlur(w, sp);
        return true;
    }

    // ---- Blur Gallery ----
    if (id == "filter.blurGallery.fieldBlur") {
        std::vector<FxFieldPin> pins;
        for (size_t i = 0; i + 2 < r.extraF.size(); i += 3) {
            pins.push_back({r.extraF[i], r.extraF[i + 1], r.extraF[i + 2]});
        }
        if (pins.empty()) pins.push_back({0.5f, 0.5f, 15.0f});
        fxFieldBlur(w, b, pins);
        return true;
    }
    if (id == "filter.blurGallery.irisBlur") {
        FxIrisPin pin{r.pf[1], r.pf[2], r.pf[3], r.pf[4], r.pf[5], r.pf[6], r.pf[7], r.pf[0]};
        fxIrisBlur(w, b, {pin});
        return true;
    }
    if (id == "filter.blurGallery.tiltShift") {
        fxTiltShift(w, b, r.pf[0], r.pf[1], r.pf[2], r.pf[3], r.pf[4], r.pf[5]);
        return true;
    }
    if (id == "filter.blurGallery.pathBlur") {
        FxBlurPath bp;
        bp.points = {{r.pf[2], r.pf[3]}, {r.pf[4], r.pf[5]}, {r.pf[6], r.pf[7]}};
        bp.speed = r.pf[0];
        bp.taper = r.pf[1];
        fxPathBlur(w, b, {bp});
        return true;
    }
    if (id == "filter.blurGallery.spinBlur") {
        FxSpinPin pin{r.pf[1], r.pf[2], r.pf[3], r.pf[4], r.pf[5], r.pf[0]};
        fxSpinBlur(w, b, {pin});
        return true;
    }

    // ---- Distort ----
    if (id == "filter.distort.displace") {
        std::vector<float> mapBuf;
        int mw = 0, mh = 0;
        if (r.pi[2] == -2 && !r.extraStr.empty()) {
            Doc mdoc;
            std::string err;
            if (openDoc(r.extraStr, mdoc, err)) {
                Image comp;
                composite(mdoc, comp, {0, 0, mdoc.w, mdoc.h}, false);
                mw = comp.w; mh = comp.h;
                mapBuf.resize((size_t)mw * mh * 4);
                for (size_t i = 0; i < comp.px.size(); ++i) mapBuf[i] = comp.px[i] / 255.0f;
            }
        } else if (r.pi[2] >= 0 && r.pi[2] < (int)doc.layers.size()) {
            const Image& img = doc.layers[r.pi[2]].img;
            mw = img.w; mh = img.h;
            mapBuf.resize((size_t)mw * mh * 4);
            for (size_t i = 0; i < img.px.size(); ++i) mapBuf[i] = img.px[i] / 255.0f;
        } else {
            // Default: displace using the layer's own pixels as the map
            mw = w.w; mh = w.h;
            mapBuf = w.px;
        }
        if (mw > 0 && mh > 0) {
            fxDisplace(w, b, r.pf[0], r.pf[1], r.pi[0] == 0, r.pi[1], mapBuf.data(), mw, mh, 4);
        }
        return true;
    }
    if (id == "filter.distort.shear") {
        std::vector<std::pair<float, float>> pts;
        const size_t cnt = r.extraF.size();
        if (cnt >= 2) {
            for (size_t i = 0; i < cnt; ++i) {
                pts.push_back({(float)i / (float)(cnt - 1), r.extraF[i]});
            }
        } else {
            pts = {{0.0f, 0.0f}, {0.5f, r.pf[0] / 100.0f}, {1.0f, 0.0f}};
        }
        fxShear(w, b, pts, r.pi[0]);
        return true;
    }
    if (id == "filter.distort.zigZag") {
        fxZigZag(w, b, r.pf[0], r.pf[1], r.pi[0]);
        return true;
    }

    // ---- Noise ----
    if (id == "filter.noise.despeckle") { fxDespeckle(w); return true; }
    if (id == "filter.noise.dustAndScratches") { fxDustAndScratches(w, r.pf[0], r.pf[1]); return true; }
    if (id == "filter.noise.reduceNoise") {
        fxReduceNoise(w, r.pf[0], r.pf[1], r.pf[2], r.pf[3], r.pb[0]);
        return true;
    }

    // ---- Pixelate ----
    if (id == "filter.pixelate.colorHalftone") {
        const float angles[4] = {r.pf[1], r.pf[2], r.pf[3], r.pf[4]};
        fxColorHalftone(w, b, r.pf[0], angles);
        return true;
    }
    if (id == "filter.pixelate.facet") { fxFacet(w); return true; }
    if (id == "filter.pixelate.fragment") { fxFragment(w); return true; }
    if (id == "filter.pixelate.mezzotint") { fxMezzotint(w, r.pi[0], (uint32_t)r.pi[1]); return true; }

    // ---- Render ----
    if (id == "filter.render.fibers") {
        fxFibers(w, b, r.pf[0], r.pf[1], (uint32_t)r.pi[0], r.fg, r.bg);
        return true;
    }
    if (id == "filter.render.lensFlare") {
        fxLensFlare(w, b, r.pf[0], r.pf[1], r.pf[2], r.pi[0]);
        return true;
    }
    if (id == "filter.render.lightingEffects") {
        FxLightingSpec sp;
        FxLight l;
        l.kind = r.pi[0];
        l.x = r.pf[0]; l.y = r.pf[1]; l.z = r.pf[2];
        l.targetX = r.pf[3]; l.targetY = r.pf[4];
        l.angle = r.pf[5]; l.elevation = r.pf[6];
        l.intensity = r.pf[7]; l.cone = r.pf[8]; l.hotspot = r.pf[9]; l.radius = r.pf[10];
        l.color[0] = r.color[0]; l.color[1] = r.color[1]; l.color[2] = r.color[2];
        sp.lights.push_back(l);
        sp.gloss = r.pf[11]; sp.metallic = r.pf[12]; sp.exposure = r.pf[13];
        sp.ambience = r.pf[14]; sp.height = r.pf[15];
        sp.texture = r.pi[1]; sp.whiteIsHigh = r.pb[0];
        fxLightingEffects(w, b, sp);
        return true;
    }
    if (id == "filter.render.flame") {
        FxFlameSpec sp;
        sp.flameType = r.pi[0]; sp.flameStyle = r.pi[1]; sp.flameShape = r.pi[2];
        sp.quality = r.pi[3]; sp.seed = (uint32_t)r.pi[4];
        sp.length = r.pf[0]; sp.width = r.pf[1]; sp.angle = r.pf[2]; sp.interval = r.pf[3];
        sp.turbulent = r.pf[4]; sp.jag = r.pf[5]; sp.opacity = r.pf[6];
        sp.flameLines = r.pf[7]; sp.bottomAlignment = r.pf[8];
        sp.randomizeLength = r.pb[0]; sp.adjustIntervalForLoops = r.pb[1];
        sp.useCustomColor = r.pb[2]; sp.randomizeShapes = r.pb[3];
        std::memcpy(sp.customColor, r.color, 16);
        std::vector<std::vector<std::pair<float, float>>> userPaths;
        if (!doc.workPath.empty()) {
            const auto polys = flattenPath(doc.workPath);
            for (const auto& poly : polys) {
                if (poly.size() >= 4) {
                    std::vector<std::pair<float, float>> pts;
                    pts.reserve(poly.size() / 2);
                    for (size_t i = 0; i + 1 < poly.size(); i += 2) {
                        pts.push_back({poly[i] - (float)w.ox, poly[i + 1] - (float)w.oy});
                    }
                    userPaths.push_back(std::move(pts));
                }
            }
        }
        fxFlame(w, b, sp, userPaths.empty() ? nullptr : &userPaths);
        return true;
    }
    if (id == "filter.render.tree") {
        FxTreeSpec sp;
        sp.baseTreeType = r.pi[0] + 1; sp.lightDirection = r.pi[1]; sp.seed = (uint32_t)r.pi[2];
        sp.leavesAmount = r.pf[0]; sp.leavesSize = r.pf[1]; sp.branchesHeight = r.pf[2];
        sp.branchesThickness = r.pf[3]; sp.x = r.pf[4]; sp.y = r.pf[5]; sp.size = r.pf[6];
        sp.defaultLeaves = r.pb[0]; sp.customBranchColor = r.pb[1]; sp.flatShading = r.pb[2];
        if (r.extraF.size() >= 6) {
            sp.leavesColor[0] = r.extraF[0]; sp.leavesColor[1] = r.extraF[1]; sp.leavesColor[2] = r.extraF[2];
            sp.branchesColor[0] = r.extraF[3]; sp.branchesColor[1] = r.extraF[4]; sp.branchesColor[2] = r.extraF[5];
        }
        fxTree(w, b, sp);
        return true;
    }
    if (id == "filter.render.pictureFrame") {
        FxFrameSpec sp;
        sp.frame = r.pi[0] + 1; sp.lines = r.pi[1]; sp.seed = (uint32_t)r.pi[2];
        sp.margin = r.pf[0]; sp.size = r.pf[1]; sp.arrangement = r.pf[2];
        sp.thickness = r.pf[3]; sp.fade = r.pf[4];
        if (r.extraF.size() >= 9) {
            for (int c = 0; c < 3; ++c) {
                sp.vineColor[c] = r.extraF[c];
                sp.flowerColor[c] = r.extraF[3 + c];
                sp.leafColor[c] = r.extraF[6 + c];
            }
        }
        fxPictureFrame(w, b, sp);
        return true;
    }

    // ---- Sharpen ----
    if (id == "filter.sharpen.sharpen") { fxSharpen(w); return true; }
    if (id == "filter.sharpen.sharpenEdges") { fxSharpenEdges(w); return true; }
    if (id == "filter.sharpen.sharpenMore") { fxSharpenMore(w); return true; }
    if (id == "filter.sharpen.smartSharpen") { fxSmartSharpen(w, r.pf[0], r.pf[1], r.pf[2]); return true; }

    // ---- Stylize ----
    if (id == "filter.stylize.diffuse") { fxDiffuse(w, r.pi[0], (uint32_t)r.pi[1]); return true; }
    if (id == "filter.stylize.extrude") {
        FxExtrudeSpec sp;
        sp.kind = r.pi[0]; sp.levelBased = (r.pi[1] == 1); sp.seed = (uint32_t)r.pi[2];
        sp.size = r.pf[0]; sp.depth = r.pf[1];
        sp.solidFront = r.pb[0]; sp.maskIncomplete = r.pb[1];
        fxExtrude(w, b, sp);
        return true;
    }
    if (id == "filter.stylize.oilPaint") {
        FxOilPaintSpec sp;
        sp.stylization = r.pf[0]; sp.cleanliness = r.pf[1]; sp.scale = r.pf[2];
        sp.bristleDetail = r.pf[3]; sp.angle = r.pf[4]; sp.shine = r.pf[5];
        sp.lighting = r.pb[0];
        fxOilPaint(w, sp);
        return true;
    }
    if (id == "filter.stylize.tiles") {
        fxTiles(w, b, r.pi[0], r.pf[0], r.pi[1], (uint32_t)r.pi[2], r.fg, r.bg);
        return true;
    }
    if (id == "filter.stylize.traceContour") { fxTraceContour(w, r.pf[0], r.pi[0] == 1); return true; }
    if (id == "filter.stylize.wind") { fxWind(w, r.pi[0], r.pi[1] == 0, (uint32_t)r.pi[2]); return true; }

    // ---- Video ----
    if (id == "filter.video.deInterlace") { fxDeInterlace(w, b, r.pi[0] == 1, r.pi[1] == 0); return true; }
    if (id == "filter.video.ntscColors") { fxNtscColors(w); return true; }

    // ---- Other ----
    if (id == "filter.other.custom") {
        if (r.extraF.size() >= 25) fxCustom(w, r.extraF.data(), (int)r.extraF.size(), r.pf[0], r.pf[1]);
        return true;
    }
    if (id == "filter.other.hsbHsl") { fxHsbHsl(w, r.pi[0], r.pi[1]); return true; }
    if (id == "filter.other.maximum") { fxMinMax(w, r.pf[0], true, r.pi[0] == 0); return true; }
    if (id == "filter.other.minimum") { fxMinMax(w, r.pf[0], false, r.pi[0] == 0); return true; }
    if (id == "filter.other.offset") { fxOffset(w, b, r.pi[0], r.pi[1], r.pi[2]); return true; }

    // ---- Filter Gallery ----
    if (id == "filter.filterGallery") {
        fxFilterGallery(w, b, unpackGalleryStack(r));
        return true;
    }

    // ---- Liquify ----
    if (id == "filter.liquify") {
        const auto strokes = unpackLiquifyStrokes(r);
        if (!strokes.empty()) {
            FxLiquifyField field(b, FxLiquifyField::autoCell(b));
            for (const auto& s : strokes) field.applyStroke(s);
            fxLiquifyApply(w, field);
        }
        return true;
    }

    // ---- Lens Correction, Adaptive Wide Angle, Vanishing Point ----
    if (id == "filter.lensCorrection") {
        FxLensCorrection lc;
        lc.useProfile = r.pb[0];
        lc.correctDistortion = r.pb[1];
        lc.correctCa = r.pb[2];
        lc.correctVignette = r.pb[3];
        lc.distortion = r.pf[0];
        lc.redCyan = r.pf[1];
        lc.blueYellow = r.pf[2];
        lc.vignetteAmount = r.pf[3];
        lc.vignetteMidpoint = r.pf[4];
        lc.vertical = r.pf[5];
        lc.horizontal = r.pf[6];
        lc.angle = r.pf[7];
        lc.scale = r.pf[8];
        lc.profileFocal35mm = r.pf[9];
        lc.edgeMode = r.pi[0];
        std::memcpy(lc.edgeColor, r.color, 16);
        fxLensCorrection(w, b, lc);
        return true;
    }
    if (id == "filter.adaptiveWideAngle") {
        FxWideAngle wa;
        wa.model = r.pi[0];
        wa.focalLength = r.pf[0];
        wa.cropFactor = r.pf[1];
        wa.scale = r.pf[2];
        const double bw = (double)std::max(1, b.x1 - b.x0);
        const double bh = (double)std::max(1, b.y1 - b.y0);
        for (size_t i = 0; i + 4 < r.extraF.size(); i += 5) {
            FxWideConstraint c;
            c.ax = (double)b.x0 + r.extraF[i + 0] * bw;
            c.ay = (double)b.y0 + r.extraF[i + 1] * bh;
            c.bx = (double)b.x0 + r.extraF[i + 2] * bw;
            c.by = (double)b.y0 + r.extraF[i + 3] * bh;
            c.orientation = (int)std::lround(r.extraF[i + 4]);
            wa.constraints.push_back(c);
        }
        fxWideAngleApply(w, b, wa);
        return true;
    }
    if (id == "filter.vanishingPoint") {
        if (r.extraF.size() >= 10) {
            const double bw = (double)std::max(1, b.x1 - b.x0);
            const double bh = (double)std::max(1, b.y1 - b.y0);
            FxVpPlane pl;
            for (int i = 0; i < 4; ++i)
                pl.corners[i] = {(double)b.x0 + r.extraF[i * 2] * bw, (double)b.y0 + r.extraF[i * 2 + 1] * bh};
            if (pl.check(b.x0 + bw * 0.5, b.y0 + bh * 0.5) != FX_VP_INVALID) {
                const FxVpScene sc = FxVpScene::create(pl.normalized(), b.x0 + bw * 0.5, b.y0 + bh * 0.5, std::max(bw, bh));
                std::vector<std::array<double, 2>> pts;
                for (size_t i = 8; i + 1 < r.extraF.size(); i += 2)
                    pts.push_back({(double)b.x0 + r.extraF[i] * bw, (double)b.y0 + r.extraF[i + 1] * bh});
                fxVpCloneStroke(sc, w, b.x0 + r.pf[0] * bw, b.y0 + r.pf[1] * bh, pts,
                                std::max(1.0, (double)r.pf[4]),
                                std::clamp((double)r.pf[5] / 100.0, 0.0, 0.99),
                                std::clamp(r.pf[6] / 100.0f, 0.0f, 1.0f));
            }
        }
        return true;
    }

    // ---- RAW Develop / Camera Raw Filter ----
    if (id == "filter.cameraRaw") {
        fxCameraRawDevelop(w, unpackCameraRaw(r), false);
        return true;
    }

    // ---- Existing filters ----
    if (id == "filter.distort.twirl") { fxTwirl(w, b, r.pf[0]); return true; }
    if (id == "filter.distort.pinch") { fxPinch(w, b, r.pf[0]); return true; }
    if (id == "filter.distort.spherize") { fxSpherize(w, b, r.pf[0], r.pi[0]); return true; }
    if (id == "filter.distort.wave") { fxWave(w, b, r.pi[0], r.pf[0], r.pf[1], r.pf[2], r.pf[3], r.pi[1], (unsigned)r.pi[2]); return true; }
    if (id == "filter.distort.ripple") { fxRipple(w, b, r.pf[0], r.pi[0]); return true; }
    if (id == "filter.distort.polarCoordinates") { fxPolar(w, b, r.pi[0] == 0); return true; }
    if (id == "filter.noise.addNoise") { filterAddNoise(w, r.pf[0], r.pb[0], r.pb[1], (unsigned)r.pi[0]); return true; }
    if (id == "filter.noise.median") { fxMedian(w, r.pi[0]); return true; }
    if (id == "filter.pixelate.crystallize") { fxCrystallize(w, b, r.pf[0], (unsigned)r.pi[0]); return true; }
    if (id == "filter.pixelate.mosaic") { fxMosaic(w, b, r.pf[0]); return true; }
    if (id == "filter.pixelate.pointillize") { fxPointillize(w, b, r.pf[0], (unsigned)r.pi[0], r.bg); return true; }
    if (id == "filter.render.clouds") { fxClouds(w, b, r.fg, r.bg, (unsigned)r.pi[0], false); return true; }
    if (id == "filter.render.differenceClouds") { fxClouds(w, b, r.fg, r.bg, (unsigned)r.pi[0], true); return true; }
    if (id == "filter.sharpen.unsharpMask") { fxUnsharpMaskExact(w, r.pf[0], r.pf[1], r.pf[2]); return true; }
    if (id == "filter.stylize.emboss") { fxEmboss(w, r.pf[0], r.pf[1], r.pf[2]); return true; }
    if (id == "filter.stylize.findEdges") { fxFindEdges(w); return true; }
    if (id == "filter.stylize.solarize") { fxSolarize(w); return true; }
    if (id == "filter.other.highPass") { fxHighPass(w, r.pf[0]); return true; }

    return false;
}

bool drawFilterDialogUI(FilterRecord& r, const Doc& doc) {
    bool ch = false;
    const std::string& id = r.id;

    if (id == "filter.blur.surfaceBlur") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 1.0f, 100.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Threshold (levels)", &r.pf[1], 2.0f, 255.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blur.smartBlur") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 0.1f, 100.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Threshold", &r.pf[1], 0.1f, 100.0f, "%.1f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* quals[] = {"Low", "Medium", "High"};
        ch |= ImGui::Combo("Quality", &r.pi[0], quals, 3);
        const char* modes[] = {"Normal", "Edge Only", "Overlay Edge"};
        ch |= ImGui::Combo("Mode", &r.pi[1], modes, 3);
    }
    else if (id == "filter.blur.shapeBlur") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 5.0f, 1000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* shapes[] = {"Circle", "Ring", "Square", "Diamond", "Triangle", "Hexagon", "Star", "Heart", "Cross"};
        ch |= ImGui::Combo("Shape", &r.pi[0], shapes, 9);
    }
    else if (id == "filter.blur.lensBlur") {
        ImGui::SeparatorText("Depth Map");
        const bool hasMask = !doc.layers.empty() && doc.active >= 0 && doc.active < (int)doc.layers.size() && doc.layers[doc.active].hasMask;
        const char* depths[] = {"None", "Transparency", "Layer Mask"};
        ch |= ImGui::Combo("Source", &r.pi[1], depths, hasMask ? 3 : 2);
        if (r.pi[1] != FX_DEPTH_NONE) {
            ImGui::SliderFloat("Blur Focal Distance", &r.pf[3], 0.0f, 255.0f, "%.0f");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
            ch |= ImGui::Checkbox("Invert Depth", &r.pb[0]);
        }
        ImGui::SeparatorText("Iris");
        const char* shapes[] = {"Triangle (3)", "Square (4)", "Pentagon (5)", "Hexagon (6)", "Heptagon (7)", "Octagon (8)"};
        ch |= ImGui::Combo("Shape", &r.pi[0], shapes, 6);
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 0.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Blade Curvature", &r.pf[1], 0.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Rotation", &r.pf[2], 0.0f, 360.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SeparatorText("Specular Highlights");
        ImGui::SliderFloat("Brightness", &r.pf[4], 0.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Threshold", &r.pf[5], 0.0f, 255.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SeparatorText("Noise");
        ImGui::SliderFloat("Amount", &r.pf[6], 0.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::RadioButton("Uniform", &r.pi[2], 0);
        ImGui::SameLine();
        ch |= ImGui::RadioButton("Gaussian", &r.pi[2], 1);
        ch |= ImGui::Checkbox("Monochromatic", &r.pb[1]);
        if (r.pf[6] > 0.0f && ImGui::Button("Randomize")) {
            r.pi[3] = (int)(SDL_GetTicks() * 2654435761u >> 8);
            ch = true;
        }
    }
    // ---- Blur Gallery ----
    else if (id == "filter.blurGallery.fieldBlur") {
        if (r.extraF.size() < 3) r.extraF = {0.5f, 0.5f, 15.0f};
        const int nPins = (int)(r.extraF.size() / 3);
        r.pi[0] = std::clamp(r.pi[0], 0, nPins - 1);
        if (ImGui::Button("Add Pin") && nPins < 16) {
            r.extraF.push_back(std::clamp(0.2f + 0.15f * nPins, 0.1f, 0.9f));
            r.extraF.push_back(0.5f);
            r.extraF.push_back(0.0f);
            r.pi[0] = nPins;
            ch = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Remove Pin") && nPins > 1) {
            r.extraF.erase(r.extraF.begin() + r.pi[0] * 3, r.extraF.begin() + r.pi[0] * 3 + 3);
            r.pi[0] = std::clamp(r.pi[0], 0, (int)(r.extraF.size() / 3) - 1);
            ch = true;
        }
        const int curPins = (int)(r.extraF.size() / 3);
        if (curPins > 1) {
            ImGui::SliderInt("Active Pin", &r.pi[0], 0, curPins - 1);
        }
        const size_t base = (size_t)std::clamp(r.pi[0], 0, curPins - 1) * 3;
        ImGui::SliderFloat("Blur (px)", &r.extraF[base + 2], 0.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Pin X", &r.extraF[base + 0], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Pin Y", &r.extraF[base + 1], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blurGallery.irisBlur") {
        ImGui::SliderFloat("Blur (px)", &r.pf[0], 0.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center X", &r.pf[1], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center Y", &r.pf[2], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Radius X", &r.pf[3], 0.01f, 1.5f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Radius Y", &r.pf[4], 0.01f, 1.5f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Angle", &r.pf[5], -180.0f, 180.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Roundness", &r.pf[6], 0.0f, 100.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Feather", &r.pf[7], 0.0f, 0.99f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blurGallery.tiltShift") {
        ImGui::SliderFloat("Blur (px)", &r.pf[0], 0.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center X", &r.pf[1], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center Y", &r.pf[2], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Angle", &r.pf[3], -180.0f, 180.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Focus Band", &r.pf[4], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Transition", &r.pf[5], 0.01f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blurGallery.pathBlur") {
        ImGui::SliderFloat("Speed (px)", &r.pf[0], 0.0f, 500.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Taper (%)", &r.pf[1], 0.0f, 100.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Start X", &r.pf[2], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Start Y", &r.pf[3], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Mid X", &r.pf[4], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Mid Y", &r.pf[5], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("End X", &r.pf[6], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("End Y", &r.pf[7], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blurGallery.spinBlur") {
        ImGui::SliderFloat("Blur Angle", &r.pf[0], 0.0f, 360.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center X", &r.pf[1], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center Y", &r.pf[2], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Radius X", &r.pf[3], 0.01f, 1.5f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Radius Y", &r.pf[4], 0.01f, 1.5f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Ellipse Angle", &r.pf[5], -180.0f, 180.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    // ---- Distort ----
    else if (id == "filter.distort.displace") {
        ImGui::SliderFloat("Horizontal Scale", &r.pf[0], -999.0f, 999.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Vertical Scale", &r.pf[1], -999.0f, 999.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* fits[] = {"Stretch to Fit", "Tile"};
        ch |= ImGui::Combo("Displacement Map", &r.pi[0], fits, 2);
        const char* undefs[] = {"Wrap Around", "Repeat Edge Pixels", "Transparent"};
        ch |= ImGui::Combo("Undefined Areas", &r.pi[1], undefs, 3);
        const char* srcLabel = r.pi[2] == -1 ? "Current Layer"
                             : (r.pi[2] == -2 ? "External File"
                             : (r.pi[2] >= 0 && r.pi[2] < (int)doc.layers.size() ? doc.layers[r.pi[2]].name.c_str() : "Current Layer"));
        if (ImGui::BeginCombo("Map Source", srcLabel)) {
            if (ImGui::Selectable("Current Layer", r.pi[2] == -1)) { r.pi[2] = -1; ch = true; }
            for (int i = 0; i < (int)doc.layers.size(); ++i) {
                ImGui::PushID(i);
                if (ImGui::Selectable(doc.layers[i].name.c_str(), r.pi[2] == i)) { r.pi[2] = i; ch = true; }
                ImGui::PopID();
            }
            if (ImGui::Selectable("External File", r.pi[2] == -2)) { r.pi[2] = -2; ch = true; }
            ImGui::EndCombo();
        }
        if (r.pi[2] == -2) {
            char buf[512];
            snprintf(buf, sizeof(buf), "%s", r.extraStr.c_str());
            if (ImGui::InputText("Map Path", buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue)) {
                r.extraStr = buf;
                ch = true;
            }
        }
    }
    else if (id == "filter.distort.shear") {
        if (r.extraF.size() < 5) r.extraF.assign(5, 0.0f);
        static const char* labels[5] = {"Top (0%)", "Upper (25%)", "Middle (50%)", "Lower (75%)", "Bottom (100%)"};
        for (int i = 0; i < 5; ++i) {
            float pct = r.extraF[i] * 100.0f;
            if (ImGui::SliderFloat(labels[i], &pct, -100.0f, 100.0f, "%.0f%%")) r.extraF[i] = pct / 100.0f;
            ch |= ImGui::IsItemDeactivatedAfterEdit();
        }
        if (ImGui::Button("Reset Curve")) {
            std::fill(r.extraF.begin(), r.extraF.end(), 0.0f);
            ch = true;
        }
        const char* undefs[] = {"Wrap Around", "Repeat Edge Pixels", "Transparent"};
        ch |= ImGui::Combo("Undefined Areas", &r.pi[0], undefs, 3);
    }
    else if (id == "filter.distort.zigZag") {
        ImGui::SliderFloat("Amount", &r.pf[0], -100.0f, 100.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Ridges", &r.pf[1], 0.0f, 20.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* styles[] = {"Pond Ripples", "Out from Center", "Around Center"};
        ch |= ImGui::Combo("Style", &r.pi[0], styles, 3);
    }
    // ---- Noise ----
    else if (id == "filter.noise.dustAndScratches") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 1.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Threshold (levels)", &r.pf[1], 0.0f, 255.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.noise.reduceNoise") {
        ImGui::SliderFloat("Strength", &r.pf[0], 0.0f, 10.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Preserve Details", &r.pf[1], 0.0f, 100.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Reduce Color Noise", &r.pf[2], 0.0f, 100.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Sharpen Details", &r.pf[3], 0.0f, 100.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::Checkbox("Remove JPEG Artifact", &r.pb[0]);
    }
    // ---- Pixelate ----
    else if (id == "filter.pixelate.colorHalftone") {
        ImGui::SliderFloat("Max Radius (px)", &r.pf[0], 4.0f, 127.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Channel 1 (Red)", &r.pf[1], -360.0f, 360.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Channel 2 (Green)", &r.pf[2], -360.0f, 360.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Channel 3 (Blue)", &r.pf[3], -360.0f, 360.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Channel 4", &r.pf[4], -360.0f, 360.0f, "%.0f deg");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.pixelate.mezzotint") {
        const char* types[] = {
            "Fine Dots", "Medium Dots", "Grainy Dots", "Coarse Dots",
            "Short Lines", "Medium Lines", "Long Lines",
            "Short Strokes", "Medium Strokes", "Long Strokes"
        };
        ch |= ImGui::Combo("Type", &r.pi[0], types, 10);
        if (ImGui::Button("Randomize")) {
            r.pi[1] = (int)(SDL_GetTicks() * 2654435761u >> 8);
            ch = true;
        }
    }
    // ---- Render ----
    else if (id == "filter.render.fibers") {
        ImGui::SliderFloat("Variance", &r.pf[0], 1.0f, 64.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Strength", &r.pf[1], 1.0f, 64.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::Button("Randomize")) {
            r.pi[0] = (int)(SDL_GetTicks() * 2654435761u >> 8);
            ch = true;
        }
    }
    else if (id == "filter.render.lensFlare") {
        ImGui::SliderFloat("Brightness", &r.pf[0], 10.0f, 300.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center X", &r.pf[1], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center Y", &r.pf[2], 0.0f, 1.0f, "%.2f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* lenses[] = {"50-300mm Zoom", "35mm Prime", "105mm Prime", "Movie Prime"};
        ch |= ImGui::Combo("Lens Type", &r.pi[0], lenses, 4);
    }
    else if (id == "filter.render.lightingEffects") {
        const char* kinds[] = {"Spot", "Point", "Infinite"};
        ch |= ImGui::Combo("Light Type", &r.pi[0], kinds, 3);
        ch |= ImGui::ColorEdit3("Color", r.color, ImGuiColorEditFlags_NoInputs);
        ImGui::SliderFloat("Intensity", &r.pf[7], -100.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (r.pi[0] == FX_LIGHT_INFINITE) {
            ImGui::SliderFloat("Angle", &r.pf[5], -180.0f, 180.0f, "%.0f deg");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::SliderFloat("Elevation", &r.pf[6], 0.0f, 90.0f, "%.0f deg");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
        } else {
            ImGui::SliderFloat("Light X", &r.pf[0], 0.0f, 1.0f, "%.2f");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::SliderFloat("Light Y", &r.pf[1], 0.0f, 1.0f, "%.2f");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::SliderFloat("Height (Z)", &r.pf[2], 0.05f, 3.0f, "%.2f");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
            if (r.pi[0] == FX_LIGHT_SPOT) {
                ImGui::SliderFloat("Target X", &r.pf[3], 0.0f, 1.0f, "%.2f");
                ch |= ImGui::IsItemDeactivatedAfterEdit();
                ImGui::SliderFloat("Target Y", &r.pf[4], 0.0f, 1.0f, "%.2f");
                ch |= ImGui::IsItemDeactivatedAfterEdit();
                ImGui::SliderFloat("Cone", &r.pf[8], 1.0f, 89.0f, "%.0f deg");
                ch |= ImGui::IsItemDeactivatedAfterEdit();
                ImGui::SliderFloat("Hotspot", &r.pf[9], 0.0f, 100.0f, "%.0f%%");
                ch |= ImGui::IsItemDeactivatedAfterEdit();
            } else {
                ImGui::SliderFloat("Radius", &r.pf[10], 0.05f, 3.0f, "%.2f");
                ch |= ImGui::IsItemDeactivatedAfterEdit();
            }
        }
        ImGui::SeparatorText("Properties");
        ImGui::SliderFloat("Gloss", &r.pf[11], -100.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Metallic", &r.pf[12], -100.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Exposure", &r.pf[13], -100.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Ambience", &r.pf[14], -100.0f, 100.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* texs[] = {"None", "Red", "Green", "Blue", "Alpha", "Luminance"};
        ch |= ImGui::Combo("Texture", &r.pi[1], texs, 6);
        if (r.pi[1] != FX_TEX_NONE) {
            ImGui::SliderFloat("Relief Height", &r.pf[15], 0.0f, 100.0f, "%.0f");
            ch |= ImGui::IsItemDeactivatedAfterEdit();
            ch |= ImGui::Checkbox("White is High", &r.pb[0]);
        }
    }
    else if (id == "filter.render.flame") {
        const char* types[] = {"One Flame Along Path", "Multiple Flames Along Path", "Multiple Flames Path Directions",
                               "Multiple Flames Various Length", "Candle Light", "Multiple Flames One Direction"};
        ch |= ImGui::Combo("Flame Type", &r.pi[0], types, 6);
        ImGui::SliderFloat("Length", &r.pf[0], 1.0f, 1000.0f, "%.0f px"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Width", &r.pf[1], 1.0f, 500.0f, "%.0f px"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (r.pi[0] == 5) { ImGui::SliderFloat("Angle", &r.pf[2], -180.0f, 180.0f, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit(); }
        if (r.pi[0] != 0 && r.pi[0] != 4) { ImGui::SliderFloat("Interval", &r.pf[3], 5.0f, 500.0f, "%.0f px"); ch |= ImGui::IsItemDeactivatedAfterEdit(); }
        ImGui::SliderFloat("Turbulent", &r.pf[4], 0.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Jag", &r.pf[5], 0.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Opacity", &r.pf[6], 0.0f, 100.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Flame Lines", &r.pf[7], 1.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Bottom Alignment", &r.pf[8], 0.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* styles[] = {"Normal", "Violent", "Flat"};
        ch |= ImGui::Combo("Style", &r.pi[1], styles, 3);
        const char* shapes[] = {"Parallel", "To Center", "Spread", "Oval", "Pointed"};
        ch |= ImGui::Combo("Shape", &r.pi[2], shapes, 5);
        ImGui::SliderInt("Quality", &r.pi[3], 0, 4); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::Checkbox("Custom Color", &r.pb[2]);
        if (r.pb[2]) { ImGui::SameLine(); ch |= ImGui::ColorEdit3("##flameCol", r.color, ImGuiColorEditFlags_NoInputs); }
        if (ImGui::Button("Randomize")) { r.pi[4] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
    }
    else if (id == "filter.render.tree") {
        int nTrees = 0;
        const char* const* names = fxTreeTypeNames(nTrees);
        ch |= ImGui::Combo("Base Tree Type", &r.pi[0], names, nTrees);
        ImGui::SliderInt("Light Direction", &r.pi[1], 1, 5); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Leaves Amount", &r.pf[0], 0.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Leaves Size", &r.pf[1], 0.0f, 200.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Branches Height", &r.pf[2], 50.0f, 300.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Branches Thickness", &r.pf[3], 50.0f, 200.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Position X", &r.pf[4], 0.0f, 1.0f, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Position Y", &r.pf[5], 0.0f, 1.0f, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Size", &r.pf[6], 0.1f, 2.0f, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (r.extraF.size() < 6) r.extraF = {0.24f, 0.52f, 0.16f, 0.36f, 0.25f, 0.16f};
        ch |= ImGui::Checkbox("Default Leaves", &r.pb[0]);
        if (!r.pb[0]) { ImGui::SameLine(); ch |= ImGui::ColorEdit3("##leafCol", &r.extraF[0], ImGuiColorEditFlags_NoInputs); }
        ch |= ImGui::Checkbox("Custom Branch Color", &r.pb[1]);
        if (r.pb[1]) { ImGui::SameLine(); ch |= ImGui::ColorEdit3("##barkCol", &r.extraF[3], ImGuiColorEditFlags_NoInputs); }
        ch |= ImGui::Checkbox("Flat Shading", &r.pb[2]);
        if (ImGui::Button("Randomize")) { r.pi[2] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
    }
    else if (id == "filter.render.pictureFrame") {
        int nFrames = 0;
        const char* const* names = fxFrameStyleNames(nFrames);
        ch |= ImGui::Combo("Frame", &r.pi[0], names, nFrames);
        ImGui::SliderFloat("Margin", &r.pf[0], 0.0f, 30.0f, "%.1f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Size", &r.pf[1], 1.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Arrangement", &r.pf[2], 1.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderInt("Lines", &r.pi[1], 1, 5); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Thickness", &r.pf[3], 1.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Fade", &r.pf[4], 0.0f, 100.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (r.extraF.size() < 9) r.extraF = {0.25f, 0.4f, 0.15f, 0.9f, 0.3f, 0.45f, 0.3f, 0.6f, 0.2f};
        ch |= ImGui::ColorEdit3("Vine / Line", &r.extraF[0], ImGuiColorEditFlags_NoInputs);
        ch |= ImGui::ColorEdit3("Flower / Motif", &r.extraF[3], ImGuiColorEditFlags_NoInputs);
        ch |= ImGui::ColorEdit3("Leaf", &r.extraF[6], ImGuiColorEditFlags_NoInputs);
        if (ImGui::Button("Randomize")) { r.pi[2] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
    }
    else if (id == "filter.sharpen.smartSharpen") {
        ImGui::SliderFloat("Amount", &r.pf[0], 1.0f, 500.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Radius (px)", &r.pf[1], 0.1f, 64.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Reduce Noise", &r.pf[2], 0.0f, 100.0f, "%.0f%%");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.stylize.diffuse") {
        const char* modes[] = {"Normal", "Darken Only", "Lighten Only", "Anisotropic"};
        ch |= ImGui::Combo("Mode", &r.pi[0], modes, 4);
        if (ImGui::Button("Randomize")) { r.pi[1] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
    }
    else if (id == "filter.stylize.extrude") {
        const char* types[] = {"Blocks", "Pyramids"};
        ch |= ImGui::Combo("Type", &r.pi[0], types, 2);
        ImGui::SliderFloat("Size (px)", &r.pf[0], 2.0f, 255.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Depth", &r.pf[1], 1.0f, 255.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* dmodes[] = {"Random", "Level-based"};
        ch |= ImGui::Combo("Depth Mode", &r.pi[1], dmodes, 2);
        ch |= ImGui::Checkbox("Solid Front Faces", &r.pb[0]);
        ch |= ImGui::Checkbox("Mask Incomplete Blocks", &r.pb[1]);
        if (r.pi[1] == 0 && ImGui::Button("Randomize")) { r.pi[2] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
    }
    else if (id == "filter.stylize.oilPaint") {
        ImGui::SliderFloat("Stylization", &r.pf[0], 0.1f, 10.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Cleanliness", &r.pf[1], 0.0f, 10.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Scale", &r.pf[2], 0.1f, 10.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Bristle Detail", &r.pf[3], 0.0f, 10.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::Checkbox("Lighting", &r.pb[0]);
        if (r.pb[0]) {
            ImGui::SliderFloat("Angle", &r.pf[4], -180.0f, 180.0f, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::SliderFloat("Shine", &r.pf[5], 0.0f, 10.0f, "%.1f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        }
    }
    else if (id == "filter.stylize.tiles") {
        ImGui::SliderInt("Number of Tiles", &r.pi[0], 1, 99); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Maximum Offset", &r.pf[0], 1.0f, 99.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* fills[] = {"Background Color", "Foreground Color", "Inverse Image", "Unaltered Image"};
        ch |= ImGui::Combo("Fill Empty Area With", &r.pi[1], fills, 4);
        if (ImGui::Button("Randomize")) { r.pi[2] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
    }
    else if (id == "filter.stylize.traceContour") {
        ImGui::SliderFloat("Level", &r.pf[0], 0.0f, 255.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* edges[] = {"Lower", "Upper"};
        ch |= ImGui::Combo("Edge", &r.pi[0], edges, 2);
    }
    else if (id == "filter.stylize.wind") {
        const char* methods[] = {"Wind", "Blast", "Stagger"};
        ch |= ImGui::Combo("Method", &r.pi[0], methods, 3);
        const char* dirs[] = {"From the Right", "From the Left"};
        ch |= ImGui::Combo("Direction", &r.pi[1], dirs, 2);
        if (ImGui::Button("Randomize")) { r.pi[2] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
    }
    else if (id == "filter.video.deInterlace") {
        const char* elim[] = {"Odd Fields", "Even Fields"};
        ch |= ImGui::Combo("Eliminate", &r.pi[0], elim, 2);
        const char* create[] = {"Interpolation", "Duplication"};
        ch |= ImGui::Combo("Create New Fields by", &r.pi[1], create, 2);
    }
    else if (id == "filter.other.custom") {
        if (r.extraF.size() < 25) { r.extraF.assign(25, 0.0f); r.extraF[12] = 1.0f; }
        ImGui::TextUnformatted("5x5 Kernel:");
        for (int row = 0; row < 5; ++row) {
            for (int col = 0; col < 5; ++col) {
                if (col > 0) ImGui::SameLine();
                ImGui::PushID(row * 5 + col);
                ImGui::SetNextItemWidth(48.0f);
                ImGui::DragFloat("##k", &r.extraF[(size_t)(row * 5 + col)], 0.2f, -999.0f, 999.0f, "%.0f");
                ch |= ImGui::IsItemDeactivatedAfterEdit();
                ImGui::PopID();
            }
        }
        ImGui::SliderFloat("Scale", &r.pf[0], 1.0f, 999.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Offset", &r.pf[1], -255.0f, 255.0f, "%.0f");
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::Button("Reset Identity")) {
            r.extraF.assign(25, 0.0f); r.extraF[12] = 1.0f; r.pf[0] = 1.0f; r.pf[1] = 0.0f; ch = true;
        }
    }
    else if (id == "filter.other.hsbHsl") {
        const char* models[] = {"RGB", "HSB", "HSL"};
        ch |= ImGui::Combo("Input Mode", &r.pi[0], models, 3);
        ch |= ImGui::Combo("Row Order (Output)", &r.pi[1], models, 3);
    }
    else if (id == "filter.other.maximum" || id == "filter.other.minimum") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 0.2f, 100.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* pres[] = {"Roundness", "Squareness"};
        ch |= ImGui::Combo("Preserve", &r.pi[0], pres, 2);
    }
    else if (id == "filter.other.offset") {
        const int maxX = std::max(100, doc.w);
        const int maxY = std::max(100, doc.h);
        ImGui::SliderInt("Horizontal (px)", &r.pi[0], -maxX, maxX);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderInt("Vertical (px)", &r.pi[1], -maxY, maxY);
        ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* undefs[] = {"Wrap Around", "Repeat Edge Pixels", "Set to Transparent"};
        ch |= ImGui::Combo("Undefined Areas", &r.pi[2], undefs, 3);
    }
    else if (id == "filter.filterGallery") {
        ch |= drawFilterGalleryUI(r);
    }
    else if (id == "filter.liquify") {
        ch |= drawLiquifyDialogUI(r, doc);
    }
    else if (id == "filter.lensCorrection") {
        ch |= drawLensCorrectionUI(r, doc);
    }
    else if (id == "filter.adaptiveWideAngle") {
        ch |= drawWideAngleUI(r, doc);
    }
    else if (id == "filter.vanishingPoint") {
        ch |= drawVanishingPointUI(r, doc);
    }
    else if (id == "filter.cameraRaw") {
        ch |= drawCameraRawUI(r, doc);
    }
    // ---- Legacy filter dialogs (so Last Filter Ctrl+Alt+F & Smart Filters edit them live) ----
    else if (id == "filter.blur.boxBlur") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 1.0f, 100.0f, "%.0f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blur.gaussianBlur") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 0.1f, 250.0f, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blur.motionBlur") {
        ImGui::SliderFloat("Angle", &r.pf[0], -180.0f, 180.0f, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Distance (px)", &r.pf[1], 1.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.blur.radialBlur") {
        ImGui::SliderFloat("Amount", &r.pf[0], 1.0f, 100.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* methods[] = {"Spin", "Zoom"}; ch |= ImGui::Combo("Blur Method", &r.pi[0], methods, 2);
        const char* quals[] = {"Draft", "Good", "Best"}; ch |= ImGui::Combo("Quality", &r.pi[1], quals, 3);
        ImGui::SliderFloat("Center X", &r.pf[1], 0.0f, 1.0f, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Center Y", &r.pf[2], 0.0f, 1.0f, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.sharpen.unsharpMask") {
        ImGui::SliderFloat("Amount", &r.pf[0], 1.0f, 500.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Radius (px)", &r.pf[1], 0.1f, 100.0f, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Threshold", &r.pf[2], 0.0f, 255.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.other.highPass") {
        ImGui::SliderFloat("Radius (px)", &r.pf[0], 0.1f, 250.0f, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.distort.twirl") {
        ImGui::SliderFloat("Angle", &r.pf[0], -999.0f, 999.0f, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.distort.pinch") {
        ImGui::SliderFloat("Amount", &r.pf[0], -100.0f, 100.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.distort.spherize") {
        ImGui::SliderFloat("Amount", &r.pf[0], -100.0f, 100.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* modes[] = {"Normal", "Horizontal Only", "Vertical Only"}; ch |= ImGui::Combo("Mode", &r.pi[0], modes, 3);
    }
    else if (id == "filter.distort.wave") {
        ImGui::SliderInt("Generators", &r.pi[0], 1, 50); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Wavelength Min", &r.pf[0], 1.0f, 500.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Wavelength Max", &r.pf[1], 1.0f, 500.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Amplitude Min", &r.pf[2], 1.0f, 200.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Amplitude Max", &r.pf[3], 1.0f, 200.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* types[] = {"Sine", "Triangle", "Square"}; ch |= ImGui::Combo("Type", &r.pi[1], types, 3);
    }
    else if (id == "filter.distort.ripple") {
        ImGui::SliderFloat("Amount", &r.pf[0], -999.0f, 999.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* sz[] = {"Small", "Medium", "Large"}; ch |= ImGui::Combo("Size", &r.pi[0], sz, 3);
    }
    else if (id == "filter.distort.polarCoordinates") {
        const char* modes[] = {"Rectangular to Polar", "Polar to Rectangular"}; ch |= ImGui::Combo("Mode", &r.pi[0], modes, 2);
    }
    else if (id == "filter.noise.addNoise") {
        ImGui::SliderFloat("Amount", &r.pf[0], 0.1f, 400.0f, "%.1f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::Checkbox("Gaussian", &r.pb[0]);
        ch |= ImGui::Checkbox("Monochromatic", &r.pb[1]);
    }
    else if (id == "filter.noise.median") {
        ImGui::SliderInt("Radius (px)", &r.pi[0], 1, 50); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.pixelate.crystallize" || id == "filter.pixelate.mosaic" || id == "filter.pixelate.pointillize") {
        ImGui::SliderFloat("Cell Size (px)", &r.pf[0], 2.0f, 300.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }
    else if (id == "filter.stylize.emboss") {
        ImGui::SliderFloat("Angle", &r.pf[0], -180.0f, 180.0f, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Height (px)", &r.pf[1], 1.0f, 10.0f, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Amount", &r.pf[2], 1.0f, 500.0f, "%.0f%%"); ch |= ImGui::IsItemDeactivatedAfterEdit();
    }

    return ch;
}

// ===========================================================================
// Group 12: Smart Filters (after PhotoCraft crates/engine/src/cmd/smart_cmds/)
// ===========================================================================

// after PhotoCraft (crates/engine/src/cmd/smart_cmds/rendering.rs blend_surfaces)
static void blendSmartWork(const Work& base, const Work& top, Work& out, int mode, float opacity) {
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    if (opacity <= 0.0f) { out = base; return; }
    if (mode == BM_Normal && opacity >= 0.9999f) { out = top; return; }
    const int W = base.w, H = base.h;
    const size_t N = (size_t)W * H;
    out = base;
    bool compositeCoverage = false;
    if (mode != BM_Normal) {
        for (size_t i = 0; i < N; ++i) {
            if (base.px[i * 4 + 3] != top.px[i * 4 + 3]) { compositeCoverage = true; break; }
        }
    }
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const size_t i = (size_t)y * W + x;
            const float* b = &base.px[i * 4];
            const float* t = &top.px[i * 4];
            float* o = &out.px[i * 4];
            if (compositeCoverage) {
                float dst[4] = {b[0], b[1], b[2], b[3]};
                float src[4] = {t[0], t[1], t[2], t[3] * opacity};
                compositePixel(mode, dst, src, x, y);
                for (int c = 0; c < 4; ++c) o[c] = dst[c];
                continue;
            }
            float blended[3];
            blendRGB(mode, b, t, blended);
            const float a = b[3] + (t[3] - b[3]) * opacity;
            o[3] = std::clamp(a, 0.0f, 1.0f);
            if (a > 1e-6f) {
                for (int c = 0; c < 3; ++c) {
                    o[c] = std::clamp((b[c] * b[3] * (1.0f - opacity) + blended[c] * t[3] * opacity) / a, 0.0f, 1.0f);
                }
            } else {
                o[0] = o[1] = o[2] = 0.0f;
            }
        }
    }
}

bool convertLayerForSmartFilters(Doc& d, int layerIndex) {
    if (layerIndex < 0 || layerIndex >= (int)d.layers.size()) return false;
    Layer& l = d.layers[layerIndex];
    if (l.isAdjust() || l.isSmart) return false;
    if (l.isFill() || l.isShape() || l.isText()) {
        renderFill(d, l);
        l.fill = Fill{};
        l.shape = Shape{};
        l.hasText = false;
        l.frame = false;
    }
    l.smartSrc = l.img;
    l.isSmart = true;
    l.smartFiltersEnabled = true;
    l.smartFilters.clear();
    l.hasFilterMask = false;
    l.filterMaskOn = true;
    l.filterMask.clear();
    return true;
}

bool rasterizeSmartLayer(Layer& l) {
    if (!l.isSmart) return false;
    l.isSmart = false;
    l.smartSrc = Image();
    l.smartFilters.clear();
    l.smartFiltersEnabled = true;
    l.hasFilterMask = false;
    l.filterMaskOn = true;
    l.filterMask.clear();
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/smart_cmds/rendering.rs apply_smart_filters)
void rebuildSmartLayer(const Doc& d, Layer& l) {
    if (!l.isSmart || l.smartSrc.w <= 0 || l.smartSrc.h <= 0) return;
    const int W = l.smartSrc.w, H = l.smartSrc.h;
    const size_t N = (size_t)W * H;
    Work placed;
    placed.w = W; placed.h = H; placed.ox = l.x; placed.oy = l.y;
    placed.px.resize(N * 4);
    for (size_t i = 0; i < N * 4; ++i) placed.px[i] = l.smartSrc.px[i] / 255.0f;

    Work cur = placed;
    const FxBox b{0, 0, W, H};
    if (l.smartFiltersEnabled) {
        for (const SmartFilter& sf : l.smartFilters) {
            if (!sf.visible || !sf.rec.valid()) continue;
            Work filtered = cur;
            applyFilterRecord(filtered, d, b, sf.rec);
            if (sf.blend == BM_Normal && sf.opacity >= 0.9999f) {
                cur = std::move(filtered);
            } else {
                Work mixed;
                blendSmartWork(cur, filtered, mixed, sf.blend, sf.opacity);
                cur = std::move(mixed);
            }
        }
    }

    if (l.hasFilterMask && l.filterMaskOn && l.filterMask.size() == N) {
        for (size_t i = 0; i < N; ++i) {
            const float m = l.filterMask[i] / 255.0f;
            if (m >= 0.999f) continue;
            const float* u = &placed.px[i * 4];
            float* f = &cur.px[i * 4];
            if (m <= 0.001f) { for (int c = 0; c < 4; ++c) f[c] = u[c]; continue; }
            const float a = u[3] * (1.0f - m) + f[3] * m;
            if (a > 1e-6f) {
                for (int c = 0; c < 3; ++c) f[c] = (u[c] * u[3] * (1.0f - m) + f[c] * f[3] * m) / a;
            } else {
                f[0] = f[1] = f[2] = 0.0f;
            }
            f[3] = a;
        }
    }

    if (l.img.w != W || l.img.h != H) l.img = Image(W, H);
    for (size_t i = 0; i < N * 4; ++i) l.img.px[i] = to8(cur.px[i]);
}

void addSmartFilterMask(Doc& d, int layerIndex, bool fromSelection) {
    if (layerIndex < 0 || layerIndex >= (int)d.layers.size()) return;
    Layer& l = d.layers[layerIndex];
    if (!l.isSmart || l.smartSrc.w <= 0 || l.smartSrc.h <= 0) return;
    const int W = l.smartSrc.w, H = l.smartSrc.h;
    l.hasFilterMask = true;
    l.filterMaskOn = true;
    l.filterMask.assign((size_t)W * H, 255);
    if (fromSelection && d.hasSel()) {
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const int cx = l.x + x, cy = l.y + y;
                l.filterMask[(size_t)y * W + x] = (cx >= 0 && cy >= 0 && cx < d.w && cy < d.h) ? d.selAt(cx, cy) : 0;
            }
        }
    }
    rebuildSmartLayer(d, l);
}

void addSmartFilter(Doc& d, int layerIndex, const FilterRecord& rec, int blend, float opacity) {
    if (layerIndex < 0 || layerIndex >= (int)d.layers.size() || !rec.valid()) return;
    Layer& l = d.layers[layerIndex];
    if (!l.isSmart) return;
    if (d.hasSel() && !l.hasFilterMask) addSmartFilterMask(d, layerIndex, true);
    SmartFilter sf;
    sf.rec = rec;
    sf.blend = std::clamp(blend, 0, BM_Count - 1);
    sf.opacity = std::clamp(opacity, 0.0f, 1.0f);
    sf.visible = true;
    l.smartFilters.push_back(std::move(sf));
    rebuildSmartLayer(d, l);
}
