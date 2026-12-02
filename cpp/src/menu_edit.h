// Chimera - Edit menu commands and algorithms ported from PhotoCraft:
// Content-Aware Scale (seam carving), Puppet Warp (ARAP mesh deformation),
// Perspective Warp (multi-plane continuous homography), Mesh Warp & Transform presets,
// Stroke, Fill, Fade, Clipboard (Cut/Copy/Copy Merged/Paste/Paste in Place/Into/Outside),
// Find & Replace Text, Define Brush Preset, Purge, Color Settings.
// after PhotoCraft (crates/algo/src/seam.rs, puppet.rs, perspective.rs, warp.rs,
//                   crates/engine/src/cmd/edit_cmds.rs, edit_menu_cmds.rs, extra_cmds.rs)
#pragma once
#include "doc.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace MenuEdit {

// ---------- Clipboard, after PhotoCraft (crates/engine/src/cmd/edit_cmds.rs, extra_cmds.rs) ----------
struct ClipboardData {
    Image img;
    int x = 0, y = 0;           // source top-left in canvas coords (for Paste in Place)
    bool valid() const { return img.w > 0 && img.h > 0 && !img.px.empty(); }
};

bool copySelection(const Doc& d, bool merged, ClipboardData& out);
bool cutSelection(Doc& d, ClipboardData& out);
bool pasteClipboard(Doc& d, const ClipboardData& clip, int mode); // 0=center, 1=inPlace, 2=into, 3=outside

// ---------- Fade..., after PhotoCraft (crates/engine/src/cmd/edit_menu_cmds.rs fade) ----------
bool fadeLastEdit(Doc& cur, const Doc& prev, float opacity, int blendMode);

// ---------- Fill... & Stroke..., after PhotoCraft (crates/engine/src/cmd/fill_cmds.rs, extra_cmds.rs stroke) ----------
enum FillContent {
    FC_FOREGROUND = 0, FC_BACKGROUND, FC_COLOR, FC_CONTENT_AWARE, FC_PATTERN, FC_HISTORY, FC_BLACK, FC_GRAY50, FC_WHITE
};
struct FillOpts {
    int content = FC_FOREGROUND;
    uint8_t color[4] = {0, 0, 0, 255};
    uint8_t fg[4] = {0, 0, 0, 255};
    uint8_t bg[4] = {255, 255, 255, 255};
    const Image* pattern = nullptr;
    float opacity = 1.0f;
    int blend = 0;
    bool preserveTransparency = false;
};
bool applyFillDialog(Doc& d, const FillOpts& opts, std::string& err);

struct StrokeOpts {
    int width = 3;              // 1..250 px
    uint8_t color[4] = {0, 0, 0, 255};
    int location = 1;           // 0 inside, 1 center, 2 outside
    int blend = 0;
    float opacity = 1.0f;
    bool preserveTransparency = false;
};
bool applyStrokeDialog(Doc& d, const StrokeOpts& opts);

// ---------- Content-Aware Scale, after PhotoCraft (crates/algo/src/seam.rs) ----------
std::vector<float> seamEnergy(int w, int h, int ch, const std::vector<float>& img);
std::vector<int> findVerticalSeam(int w, int h, const std::vector<float>& energy);
std::vector<float> skinToneMask(int w, int h, int ch, const std::vector<float>& img);
std::vector<float> resizeBilinearF(int w, int h, int ch, const std::vector<float>& img, int nw, int nh);
std::vector<float> seamCarve(int w, int h, int ch, const std::vector<float>& img,
                             const std::vector<float>* protect, int newW, int newH);
bool contentAwareScaleLayer(Doc& d, int newW, int newH, float amountPct, bool protectSkin, bool protectMask);

// ---------- Puppet Warp (ARAP), after PhotoCraft (crates/algo/src/puppet.rs) ----------
enum PuppetMode { PUPPET_RIGID = 0, PUPPET_NORMAL = 1, PUPPET_DISTORT = 2 };
enum PuppetDensity { PUPPET_FEWER = 0, PUPPET_DENSITY_NORMAL = 1, PUPPET_MORE = 2 };
struct PuppetPin {
    double src[2] = {0.0, 0.0};
    double dst[2] = {0.0, 0.0};
    bool hasRotate = false;
    double rotateDeg = 0.0;
    int depth = 0;
};
struct PuppetMesh {
    std::vector<std::array<double, 2>> verts;
    std::vector<std::array<int, 3>> tris;
    double spacing = 10.0;
};
struct PuppetWarpOpts {
    std::vector<PuppetPin> pins;
    int mode = PUPPET_NORMAL;
    int density = PUPPET_DENSITY_NORMAL;
    double expansion = 2.0;
    int iterations = 32;
};
PuppetMesh buildPuppetMesh(const Image& img, int density, double expansion);
bool solvePuppetMesh(const PuppetMesh& mesh, const PuppetWarpOpts& opts,
                     std::vector<std::array<double, 2>>& outDeformed, std::vector<double>* outEnergies = nullptr);
Image renderPuppetWarp(const Image& src, const PuppetMesh& mesh,
                       const std::vector<std::array<double, 2>>& deformed, const std::vector<PuppetPin>& pins);
bool applyPuppetWarpLayer(Doc& d, const PuppetWarpOpts& opts);

// ---------- Perspective Warp, after PhotoCraft (crates/algo/src/perspective.rs) ----------
struct PerspPlane {
    std::array<std::array<double, 2>, 4> src{};
    std::array<std::array<double, 2>, 4> dst{};
};
enum PerspStraighten { STRAIGHT_HORIZ = 0, STRAIGHT_VERT = 1, STRAIGHT_AUTO = 2 };
struct PerspHomography {
    double m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    std::pair<double, double> apply(double x, double y) const;
    bool invert(PerspHomography& out) const;
    static bool rectToQuad(double x0, double y0, double x1, double y1,
                           const std::array<std::array<double, 2>, 4>& q, PerspHomography& out);
};
std::vector<std::vector<std::pair<int, int>>> linkedPerspCorners(const std::vector<PerspPlane>& planes);
void unifyPerspPlanes(std::vector<PerspPlane>& planes);
void straightenPerspPlanes(std::vector<PerspPlane>& planes, int mode);
struct PerspMap {
    struct Entry {
        PerspHomography src, srcInv, dst;
        std::array<std::array<double, 2>, 4> quad{};
        int shared[4] = {-1, -1, -1, -1};
    };
    std::vector<Entry> planes;
    bool build(const std::vector<PerspPlane>& in);
    std::pair<double, double> map(double x, double y) const;
};
bool applyPerspectiveWarpLayer(Doc& d, const std::vector<PerspPlane>& planes);

// ---------- Transform presets & Warp, after PhotoCraft (crates/engine/src/cmd/extra_cmds.rs, crates/algo/src/warp.rs) ----------
enum TransformKind {
    XF_ROTATE_180 = 0, XF_ROTATE_90_CW, XF_ROTATE_90_CCW, XF_FLIP_H, XF_FLIP_V,
    XF_AFFINE, XF_QUAD, XF_WARP_PRESET
};
struct TransformRecord {
    int kind = XF_AFFINE;
    float scaleX = 1.0f, scaleY = 1.0f, rotateDeg = 0.0f, skewX = 0.0f, skewY = 0.0f;
    float quad[8] = {0, 0, 1, 0, 1, 1, 0, 1}; // normalized 0..1 destination corners
    int warpPreset = 0;                       // 0 None, 1 Arc, 2 Arch, 3 Bulge, 4 Flag, 5 Wave, 6 Fish, 7 Inflate, 8 Twist
    float warpBend = 0.35f;                   // -1..1
    bool valid = false;
};
bool applyTransformRecord(Doc& d, const TransformRecord& rec);

// ---------- Find and Replace Text, after PhotoCraft (crates/engine/src/cmd/edit_menu_cmds.rs) ----------
int findAndReplaceText(Doc& d, const std::string& findStr, const std::string& replaceStr,
                       bool caseSensitive, bool wholeWord, int& layersTouched);

// ---------- Define Brush Preset, after PhotoCraft (crates/engine/src/cmd/edit_menu_cmds.rs) ----------
struct CustomBrushTip {
    std::string name;
    int w = 0, h = 0;
    std::vector<uint8_t> alpha; // 0..255 tip density
};
bool defineBrushPresetFromDoc(const Doc& d, const std::string& name, CustomBrushTip& out);

// ---------- Color Profile Assignment & Conversion (after PhotoCraft crates/engine/src/cmd/color_cmds.rs) ----------
bool assignDocProfile(Doc& d, const std::string& profileId, const std::vector<uint8_t>& iccBytes, std::string& err);
bool convertDocProfile(Doc& d, const std::string& dstProfileId, const std::vector<uint8_t>& dstIccBytes,
                       int intent, bool bpc, bool flattenFirst, bool dither, std::string& err);

} // namespace MenuEdit
