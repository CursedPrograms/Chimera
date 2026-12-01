#pragma once
#include "shape.h"
#include <array>

namespace VectorTrace {
using Point = std::array<double, 2>;

std::vector<std::vector<Point>> contours(const std::vector<float>& values, int width, int height, float outside);
BezierPath traceMask(const std::vector<float>& values, int width, int height, float outside, double tolerance);
bool fitTrace(const std::vector<Point>& points, double tolerance, bool closed, Subpath& result);
std::vector<size_t> cornerIndices(const std::vector<Point>& points, double window, bool closed);
}
