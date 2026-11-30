// Chimera - the warp styles, after PhotoCraft (crates/geom/src/warp.rs): preset_grid, arc_grid, edge_arc,
// blend_rows and StyleWarp, ported function by function.
#include "stylewarp.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace StyleWarp {

static const double PI = 3.14159265358979323846;

static const char* PSD[COUNT] = {"warpNone", "warpArc", "warpArcLower", "warpArcUpper", "warpArch", "warpBulge",
                                 "warpShellLower", "warpShellUpper", "warpFlag", "warpWave", "warpFish", "warpRise",
                                 "warpFisheye", "warpInflate", "warpSqueeze", "warpTwist"};
static const char* IDS[COUNT] = {"none", "arc", "arcLower", "arcUpper", "arch", "bulge", "shellLower", "shellUpper",
                                 "flag", "wave", "fish", "rise", "fisheye", "inflate", "squeeze", "twist"};
static const char* LABELS[COUNT] = {"None", "Arc", "Arc Lower", "Arc Upper", "Arch", "Bulge", "Shell Lower", "Shell Upper",
                                    "Flag", "Wave", "Fish", "Rise", "Fisheye", "Inflate", "Squeeze", "Twist"};

const char* psdName(int s) { return s >= 0 && s < COUNT ? PSD[s] : "warpNone"; }
const char* id(int s) { return s >= 0 && s < COUNT ? IDS[s] : "none"; }
const char* label(int s) { return s >= 0 && s < COUNT ? LABELS[s] : "None"; }

static std::string key(const std::string& s) {
    std::string k;
    for (unsigned char c : s) if (!std::isspace(c)) k += (char)std::tolower(c);
    return k;
}
int parse(const std::string& s) {
    const std::string k = key(s);
    for (int i = 0; i < COUNT; ++i)
        if (key(IDS[i]) == k || key(PSD[i]) == k || key(LABELS[i]) == k) return i;
    return -1;
}

typedef double Row[4][2];
typedef double Grid[4][4][2];

static void restGrid(Grid g) {
    for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) { g[j][i][0] = i / 3.0; g[j][i][1] = j / 3.0; }
}

// A horizontal edge at height y (box units, 0..1 across) bent into a circular arc of |b|*pi that keeps its chord,
// bowing up when up == (b > 0). h is the box's height over its width: the arc is circular in pixels.
static void edgeArc(double y, double b, bool up, double h, Row out) {
    if (std::fabs(b) < 1e-9) { for (int i = 0; i < 4; ++i) { out[i][0] = i / 3.0; out[i][1] = y; } return; }
    const double th = std::fabs(b) * PI;
    const double k = 4.0 / 3.0 * std::tan(th / 4.0) * 0.5 / std::sin(th / 2.0);
    const double s = ((b > 0.0) == up) ? -1.0 : 1.0;
    const double c = std::cos(th / 2.0), n = std::sin(th / 2.0);
    const double dy = s * k * n / h;
    const double pts[4][2] = {{0.0, y}, {k * c, y + dy}, {1.0 - k * c, y + dy}, {1.0, y}};
    std::memcpy(out, pts, sizeof pts);
}

// Arc: every row a circular arc of |b|*pi round one centre; the edge inside the bend keeps its chord and the rows'
// radii grow by the box height towards the other edge. In units of the box width (h = height / width).
static void arcGrid(double b, double h, Grid g) {
    if (std::fabs(b) < 1e-9) { restGrid(g); return; }
    const bool up = b > 0.0;
    const double th = std::fabs(b) * PI;
    const double r = 0.5 / std::sin(th / 2.0);
    const double k = 4.0 / 3.0 * std::tan(th / 4.0);
    const double s = up ? -1.0 : 1.0;
    const double cy = up ? h + r * std::cos(th / 2.0) : -r * std::cos(th / 2.0);
    for (int j = 0; j < 4; ++j) {
        const double v = j / 3.0;
        const double big = r + h * (up ? 1.0 - v : v);
        auto at = [&](double a, double* p) { p[0] = 0.5 + big * std::sin(a); p[1] = cy + s * big * std::cos(a); };
        auto tangent = [&](double a, double* t) { t[0] = std::cos(a); t[1] = -s * std::sin(a); };
        double p0[2], p3[2], t0[2], t1[2];
        at(-th / 2.0, p0); at(th / 2.0, p3); tangent(-th / 2.0, t0); tangent(th / 2.0, t1);
        const double l = k * big;
        const double pts[4][2] = {{p0[0], p0[1]}, {p0[0] + l * t0[0], p0[1] + l * t0[1]}, {p3[0] - l * t1[0], p3[1] - l * t1[1]}, {p3[0], p3[1]}};
        for (int i = 0; i < 4; ++i) { g[j][i][0] = pts[i][0]; g[j][i][1] = pts[i][1] / h; }
    }
}

// rows blended from top to bottom
static void blendRows(const Row top, const Row bottom, Grid g) {
    for (int j = 0; j < 4; ++j) {
        const double t = j / 3.0;
        for (int i = 0; i < 4; ++i)
            for (int c = 0; c < 2; ++c) g[j][i][c] = top[i][c] + (bottom[i][c] - top[i][c]) * t;
    }
}

// Photoshop's presets as Bezier control grids (PhotoCraft's preset_grid, measured on Photoshop 27.11).
// b, hd, vd are -1..1; aspect is the box's height over its width.
static void presetGrid(int style, double b, double hd, double vd, bool vertical, double aspect, Grid g) {
    const double h = vertical ? 1.0 / aspect : aspect;
    if (vertical) std::swap(hd, vd);
    restGrid(g);
    Row top, bottom;
    Grid a;
    switch (style) {
        case ARC: arcGrid(b, h, g); break;
        case ARCH: for (int j = 0; j < 4; ++j) edgeArc(j / 3.0, b, true, h, g[j]); break;
        case BULGE: edgeArc(0.0, b, true, h, top); edgeArc(1.0, b, false, h, bottom); blendRows(top, bottom, g); break;
        case ARC_LOWER: { Row first; std::memcpy(first, g[0], sizeof first); edgeArc(1.0, b, false, h, bottom); blendRows(first, bottom, g); break; }
        case ARC_UPPER: { Row last; std::memcpy(last, g[3], sizeof last); edgeArc(0.0, b, true, h, top); blendRows(top, last, g); break; }
        // the bulging edge and the outer points of the row next to it come from Arc (bent the other way for Shell
        // Lower); the rest stays put
        case SHELL_LOWER:
            arcGrid(-b, h, a);
            std::memcpy(g[3], a[3], sizeof g[3]);
            std::memcpy(g[2][0], a[2][0], sizeof g[2][0]); std::memcpy(g[2][3], a[2][3], sizeof g[2][3]);
            break;
        case SHELL_UPPER:
            arcGrid(b, h, a);
            std::memcpy(g[0], a[0], sizeof g[0]);
            std::memcpy(g[1][0], a[1][0], sizeof g[1][0]); std::memcpy(g[1][3], a[1][3], sizeof g[1][3]);
            break;
        case FLAG: for (int j = 0; j < 4; ++j) { g[j][1][1] -= 2.0 * b; g[j][2][1] += 2.0 * b; } break;
        case WAVE: for (int j = 1; j < 3; ++j) { g[j][1][1] += 4.0 / 3.0 * b; g[j][2][1] -= 4.0 / 3.0 * b; } break;
        case FISH: {
            const double f[4] = {-2.0, -2.0 / 3.0, 2.0 / 3.0, 2.0};
            for (int j = 0; j < 4; ++j) { g[j][1][1] += f[j] * b; g[j][2][1] -= f[j] * b; }
            break;
        }
        case RISE: for (int j = 0; j < 4; ++j) { g[j][0][1] += 2.0 * b; g[j][1][1] += 2.0 * b; } break;
        case FISHEYE: {
            const int jj[4] = {1, 1, 2, 2}, ii[4] = {1, 2, 1, 2};
            const double dx[4] = {-1, 1, -1, 1}, dy[4] = {-1, -1, 1, 1};
            for (int k = 0; k < 4; ++k) { g[jj[k]][ii[k]][0] += dx[k] * 2.0 / 3.0 * b; g[jj[k]][ii[k]][1] += dy[k] * 2.0 / 3.0 * b; }
            break;
        }
        // edge midpoints move out (Inflate) or the sides in (Squeeze) by b/3, the inner points by b/9
        case INFLATE: case SQUEEZE: {
            const double s = style == INFLATE ? 1.0 : -1.0;
            for (int i = 1; i < 3; ++i) { g[0][i][1] -= b / 3.0; g[3][i][1] += b / 3.0; }
            for (int j = 1; j < 3; ++j) { g[j][0][0] -= s * b / 3.0; g[j][3][0] += s * b / 3.0; }
            const int jj[4] = {1, 1, 2, 2}, ii[4] = {1, 2, 1, 2};
            const double dx[4] = {-1, 1, -1, 1}, dy[4] = {-1, -1, 1, 1};
            for (int k = 0; k < 4; ++k) { g[jj[k]][ii[k]][0] += s * dx[k] * b / 9.0; g[jj[k]][ii[k]][1] += dy[k] * b / 9.0; }
            break;
        }
        // the inner points turn round the centre (the other way for a negative bend)
        case TWIST: {
            const double m = std::fabs(b);
            if (b >= 0.0) { g[1][1][0] += m; g[1][2][1] += m; g[2][1][1] -= m; g[2][2][0] -= m; }
            else { g[1][1][1] += m; g[1][2][0] -= m; g[2][1][0] += m; g[2][2][1] -= m; }
            break;
        }
        default: break;
    }
    // vertical distortion: the top and bottom rows scale about their end points' midpoint (by 1 -/+ vd) and the
    // middle rows follow by the blend of those two moves
    if (vd != 0.0) {
        auto moved = [](const Row row, double s, Row d) {
            const double m[2] = {(row[0][0] + row[3][0]) / 2.0, (row[0][1] + row[3][1]) / 2.0};
            for (int i = 0; i < 4; ++i) for (int c = 0; c < 2; ++c) d[i][c] = m[c] + (row[i][c] - m[c]) * s - row[i][c];
        };
        Row d0, d3;
        moved(g[0], 1.0 - vd, d0); moved(g[3], 1.0 + vd, d3);
        for (int j = 0; j < 4; ++j) {
            const double t = j / 3.0;
            for (int i = 0; i < 4; ++i) for (int c = 0; c < 2; ++c) g[j][i][c] += d0[i][c] + (d3[i][c] - d0[i][c]) * t;
        }
    }
    // horizontal distortion: each column scales about its end points' midpoint by 1 + hd * (2i/3 - 1)
    if (hd != 0.0) {
        for (int i = 0; i < 4; ++i) {
            const double s = 1.0 + hd * (2.0 * i / 3.0 - 1.0);
            const double m[2] = {(g[0][i][0] + g[3][i][0]) / 2.0, (g[0][i][1] + g[3][i][1]) / 2.0};
            for (int j = 0; j < 4; ++j) for (int c = 0; c < 2; ++c) g[j][i][c] = m[c] + (g[j][i][c] - m[c]) * s;
        }
    }
    // vertical orientation: the same grid with the axes swapped
    if (vertical) {
        Grid t;
        for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) { t[j][i][0] = g[i][j][1]; t[j][i][1] = g[i][j][0]; }
        std::memcpy(g, t, sizeof t);
    }
}

static void bernstein(double t, double out[4]) {
    const double s = 1.0 - t;
    out[0] = s * s * s; out[1] = 3.0 * s * s * t; out[2] = 3.0 * s * t * t; out[3] = t * t * t;
}

Warp Warp::make(int style, double bend, double hDistort, double vDistort, bool vertical, const double bounds[4]) {
    Warp w;
    if (style <= NONE || style >= COUNT) return w;
    const double hw = (bounds[2] - bounds[0]) / 2.0, hh = (bounds[3] - bounds[1]) / 2.0;
    if (!(hw > 0.0 && hh > 0.0)) return w;
    auto pct = [](double v) { return std::isfinite(v) ? std::clamp(v / 100.0, -1.0, 1.0) : 0.0; };
    const double b = pct(bend), hd = pct(hDistort), vd = pct(vDistort);
    if (b == 0.0 && hd == 0.0 && vd == 0.0) return w;
    presetGrid(style, b, hd, vd, vertical, hh / hw, w.grid);
    w.ox = bounds[0]; w.oy = bounds[1]; w.w = 2.0 * hw; w.h = 2.0 * hh;
    w.active = true;
    return w;
}

void Warp::apply(double x, double y, double& rx, double& ry) const {
    if (!active) { rx = x; ry = y; return; }
    double bu[4], bv[4];
    bernstein((x - ox) / w, bu);
    bernstein((y - oy) / h, bv);
    double px = 0, py = 0;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) { px += bu[i] * bv[j] * grid[j][i][0]; py += bu[i] * bv[j] * grid[j][i][1]; }
    rx = ox + px * w; ry = oy + py * h;
}

double Warp::maxSegment() const { return std::max(std::min(w, h) / 32.0, 0.5); }

}  // namespace StyleWarp
