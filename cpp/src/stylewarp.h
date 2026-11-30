// Chimera - Photoshop's fifteen warp styles (Arc, Arc Lower ... Twist) with bend and horizontal / vertical distortion,
// after PhotoCraft (crates/geom/src/warp.rs WarpStyle, StyleWarp, preset_grid): each style is one bicubic Bezier
// patch whose control grid follows the bend, measured from Photoshop's renders (not Adobe's code). Every style is
// the identity at bend 0 and continuous in the bend. Used by Warp Text.
#pragma once
#include <string>

namespace StyleWarp {

// Photoshop's menu order; NONE is no warp
enum Style { NONE = 0, ARC, ARC_LOWER, ARC_UPPER, ARCH, BULGE, SHELL_LOWER, SHELL_UPPER, FLAG, WAVE, FISH, RISE, FISHEYE,
             INFLATE, SQUEEZE, TWIST, COUNT };

const char* psdName(int style);   // "warpArc" (PSD warpStyle); NONE: "warpNone"
const char* id(int style);        // "arc", "arcLower"; NONE: "none"
const char* label(int style);     // "Arc Lower"
// a short id, PSD name or label (case and spaces ignored); -1 when unknown
int parse(const std::string& s);

// a style prepared for one box
struct Warp {
    double grid[4][4][2] = {};    // the 4 x 4 Bezier control grid in box units (0..1, y down), [row][column]
    double ox = 0, oy = 0, w = 0, h = 0;
    bool active = false;          // false: no warp (NONE, unknown, all zero, empty box)
    // bend and distortions in percent (-100..100); vertical: the bend runs down instead of across
    static Warp make(int style, double bend, double hDistort, double vDistort, bool vertical, const double bounds[4]);
    void apply(double x, double y, double& ox_, double& oy_) const;   // a point through the warp (the identity when inactive)
    double maxSegment() const;    // the longest segment worth mapping unsplit, in pixels
};

}  // namespace StyleWarp
