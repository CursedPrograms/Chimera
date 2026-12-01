// Chimera - shape layers, after PhotoCraft (crates/vector/src/shapes.rs and doc/src/vector.rs, MIT OR Apache-2.0):
// Rectangle (with rounded corners), Ellipse, Triangle, Polygon, Star and Line, each a live shape kept as its
// settings (so it can be changed after) and drawn anti-aliased: its fill (the layer's Fill: a colour or a gradient)
// inside, and a stroke on its outline.
#pragma once
#include <string>
#include <vector>

enum ShapeKind { SHAPE_NONE, SHAPE_RECT, SHAPE_ELLIPSE, SHAPE_TRIANGLE, SHAPE_POLYGON, SHAPE_STAR, SHAPE_LINE, SHAPE_PATH, SHAPE_COUNT };

enum PathOp { PATH_COMBINE = 0, PATH_SUBTRACT = 1, PATH_INTERSECT = 2, PATH_EXCLUDE = 3, PATH_JOIN = 4 };

// a Bezier path (the Pen tools'): subpaths of knots, each an anchor and its two handles
struct Knot { float ax = 0, ay = 0, ix = 0, iy = 0, ox = 0, oy = 0; bool smooth = false; };
struct Subpath { std::vector<Knot> knots; bool closed = false; int op = PATH_COMBINE; };
using BezierPath = std::vector<Subpath>;
// each subpath flattened to a polygon (x, y pairs); open ones too (filled as if closed)
std::vector<std::vector<float>> flattenPath(const BezierPath& p);
// coverage of polygons, even-odd (holes), anti-aliased, over a w x h canvas
void polygonsCoverage(const std::vector<std::vector<float>>& polys, int w, int h, std::vector<float>& cov);
// coverage of path components combined by each component's PathOp
void pathCoverage(const BezierPath& path, int w, int h, std::vector<float>& cov);
// a stroke along polylines (closed ones round), width centred, over a w x h canvas
void polylinesStroke(const std::vector<std::vector<float>>& lines, const std::vector<bool>& closed, float width, int w, int h, std::vector<float>& cov);
const char* shapeName(int k);   // "Rectangle"...

struct Shape {
    int kind = SHAPE_NONE;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // its box on the canvas (a line: from (x0, y0) to (x1, y1))
    float radius = 0;                       // rounded corners (rectangle, triangle, polygon, star), pixels
    int sides = 5;                          // polygon and star
    float inner = 0.5f;                     // star: the inner points' distance, 0.05..0.95 of the outer
    float weight = 4;                       // line: its thickness, pixels
    bool fillOn = true;
    bool strokeOn = false;
    float stroke[3] = {0, 0, 0};
    float strokeWidth = 3;                  // pixels, centred on the outline
    BezierPath path;                        // SHAPE_PATH: its own path (made with the Pen tools)
    std::string save() const;
    bool load(const std::string& blob);
    void move(float dx, float dy) {
        x0 += dx; x1 += dx; y0 += dy; y1 += dy;
        for (auto& sp : path) for (auto& k : sp.knots) { k.ax += dx; k.ix += dx; k.ox += dx; k.ay += dy; k.iy += dy; k.oy += dy; }
    }
};

// convert any live Shape (rectangle, ellipse, polygon, path, etc.) to a BezierPath in canvas coordinates
BezierPath shapeToBezierPath(const Shape& s);

// its outline as a closed polygon (x, y pairs), curves and rounded corners flattened
std::vector<float> shapeOutline(const Shape& s);
// coverage (0..1) over a w x h canvas: the fill's and the stroke's
void shapeCoverage(const Shape& s, int w, int h, std::vector<float>& fill, std::vector<float>& stroke);
