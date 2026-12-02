// Chimera - Unified FilterRecord defaults, dispatcher, and ImGui dialog controls.
// Keeps every PhotoCraft filter's parameters, live preview, Last Filter (Ctrl+F),
// and Smart Filters driven from one table.
#include "filters.h"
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
    if (id == "filter.sharpen.unsharpMask") { fxUnsharp(w, r.pf[0], r.pf[1], r.pf[2]); return true; }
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

    return ch;
}
