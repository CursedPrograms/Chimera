// Chimera - Crop tool logic, state machine, geometry and UI helpers.
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs)
#include "crop.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace Crop {

static constexpr double PI = 3.14159265358979323846;
static constexpr double DEG2RAD = PI / 180.0;
static constexpr double RAD2DEG = 180.0 / PI;
static constexpr double FRAC_1_SQRT_2 = 0.70710678118654752440;

static double remEuclid(double a, double b) {
    double r = std::fmod(a, b);
    if (r < 0.0) r += b;
    return r;
}

static long long remEuclidInt(long long a, long long b) {
    long long r = a % b;
    if (r < 0) r += b;
    return r;
}

bool rectFinite(const std::array<double, 4>& r) {
    return std::isfinite(r[0]) && std::isfinite(r[1]) && std::isfinite(r[2]) && std::isfinite(r[3]);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs hit)
Hit hit(const std::array<double, 4>& r, const std::array<double, 2>& p, double tol) {
    auto axis = [&](double lo, double hi, double v, bool otherIn) -> int {
        const double t = (std::max)(0.0, (std::min)(tol, (hi - lo) / 4.0));
        // Outside the frame the full reach applies; inside it, the shrunk one.
        auto nearEdge = [&](double e, double outward) {
            return (v - e) * outward <= tol && (e - v) * outward <= t;
        };
        if (!otherIn) return 0;
        const bool nLo = nearEdge(lo, -1.0);
        const bool nHi = nearEdge(hi, 1.0);
        if (nLo && nHi) return std::fabs(v - lo) <= std::fabs(v - hi) ? -1 : 1;
        if (nLo) return -1;
        if (nHi) return 1;
        return 0;
    };
    const bool inX = p[0] >= r[0] - tol && p[0] <= r[2] + tol;
    const bool inY = p[1] >= r[1] - tol && p[1] <= r[3] + tol;
    const int hx = axis(r[0], r[2], p[0], inY);
    const int hy = axis(r[1], r[3], p[1], inX);
    if (hx != 0 || hy != 0) return {HitKind::Handle, hx, hy};
    if (p[0] > r[0] && p[0] < r[2] && p[1] > r[1] && p[1] < r[3]) return {HitKind::Inside, 0, 0};
    return {HitKind::Outside, 0, 0};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs center)
std::array<double, 2> center(const std::array<double, 4>& r) {
    return {(r[0] + r[2]) / 2.0, (r[1] + r[3]) / 2.0};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs turn)
std::array<double, 2> turn(const std::array<double, 2>& p, const std::array<double, 2>& c, double deg) {
    const double rad = deg * DEG2RAD;
    const double s = std::sin(rad), k = std::cos(rad);
    const double dx = p[0] - c[0], dy = p[1] - c[1];
    return {c[0] + k * dx - s * dy, c[1] + s * dx + k * dy};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs corners)
std::array<std::array<double, 2>, 4> corners(const std::array<double, 4>& r, double deg) {
    const auto c = center(r);
    return {
        turn({r[0], r[1]}, c, deg),
        turn({r[2], r[1]}, c, deg),
        turn({r[2], r[3]}, c, deg),
        turn({r[0], r[3]}, c, deg),
    };
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs turned_bounds)
std::array<double, 4> turnedBounds(const std::array<double, 4>& r, double deg) {
    if (deg == 0.0) return r;
    const auto pts = corners(r, deg);
    std::array<double, 4> b = {
        std::numeric_limits<double>::infinity(),
        std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(),
    };
    for (const auto& p : pts) {
        b[0] = (std::min)(b[0], p[0]);
        b[1] = (std::min)(b[1], p[1]);
        b[2] = (std::max)(b[2], p[0]);
        b[3] = (std::max)(b[3], p[1]);
    }
    return b;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs hit_turned)
Hit hitTurned(const std::array<double, 4>& r, double deg, const std::array<double, 2>& p, double tol) {
    return deg == 0.0 ? hit(r, p, tol) : hit(r, turn(p, center(r), -deg), tol);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs normalized_angle)
double normalizedAngle(double deg) {
    if (!std::isfinite(deg)) return 0.0;
    const double a = remEuclid(deg, 360.0);
    return a > 180.0 ? a - 360.0 : a;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs turned_angle)
double turnedAngle(const std::array<double, 2>& c, double grab, double from, const std::array<double, 2>& p, bool snap) {
    const double now = std::atan2(p[1] - c[1], p[0] - c[0]);
    const double a = from + (now - grab) * RAD2DEG;
    return normalizedAngle(snap ? std::round(a / 15.0) * 15.0 : a);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs normalized)
std::array<double, 4> normalizedRect(const std::array<double, 2>& a, const std::array<double, 2>& b) {
    return {(std::min)(a[0], b[0]), (std::min)(a[1], b[1]), (std::max)(a[0], b[0]), (std::max)(a[1], b[1])};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs size_ok)
bool sizeOk(const std::array<double, 4>& r) {
    return rectFinite(r) && (r[2] - r[0]) >= MIN_FRAME && (r[3] - r[1]) >= MIN_FRAME;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs resized)
std::array<double, 4> resized(const std::array<double, 4>& r, int hx, int hy, const std::array<double, 2>& d,
                              std::optional<double> ratio, bool alt) {
    struct Axis { double f; double e; bool c; };
    auto makeAxis = [&](double lo, double hi, int h, double delta) -> Axis {
        const double mid = (lo + hi) / 2.0;
        if (h == 1) return alt ? Axis{mid, hi + delta - mid, true} : Axis{lo, hi + delta - lo, false};
        if (h == -1) return alt ? Axis{mid, lo + delta - mid, true} : Axis{hi, lo + delta - hi, false};
        return {mid, (hi - lo) / 2.0, true};
    };
    Axis ax = makeAxis(r[0], r[2], hx, d[0]);
    Axis ay = makeAxis(r[1], r[3], hy, d[1]);
    if (ratio && std::isfinite(*ratio) && *ratio > 0.0) {
        const double k = *ratio;
        auto full = [](double e, bool c) { return std::fabs(e) * (c ? 2.0 : 1.0); };
        double w = full(ax.e, ax.c), h = full(ay.e, ay.c);
        if (hx != 0 && hy != 0) {
            const double s = (std::max)(w / k, h);
            w = s * k;
            h = s;
        } else if (hx != 0) {
            h = w / k;
        } else if (hy != 0) {
            w = h * k;
        }
        auto back = [](double e, double len, bool c) {
            return (e < 0.0 ? -1.0 : 1.0) * (c ? len / 2.0 : len);
        };
        ax.e = back(ax.e, w, ax.c);
        ay.e = back(ay.e, h, ay.c);
    }
    auto span = [](const Axis& a) -> std::pair<double, double> {
        return a.c ? std::pair<double, double>{a.f - a.e, a.f + a.e} : std::pair<double, double>{a.f, a.f + a.e};
    };
    const auto sx = span(ax);
    const auto sy = span(ay);
    return normalizedRect({sx.first, sy.first}, {sx.second, sy.second});
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs resized_turned)
std::array<double, 4> resizedTurned(const std::array<double, 4>& r, double deg, int hx, int hy,
                                    const std::array<double, 2>& d, std::optional<double> ratio, bool alt) {
    if (deg == 0.0) return resized(r, hx, hy, d, ratio, alt);
    const auto c = center(r);
    const auto n = resized(r, hx, hy, turn(d, {0.0, 0.0}, -deg), ratio, alt);
    const auto nc = turn(center(n), c, deg);
    const double hw = (n[2] - n[0]) / 2.0;
    const double hh = (n[3] - n[1]) / 2.0;
    return {nc[0] - hw, nc[1] - hh, nc[0] + hw, nc[1] + hh};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs along_diagonal)
std::array<double, 2> alongDiagonal(const std::array<double, 4>& r, double deg, int hx, int hy,
                                    const std::array<double, 2>& d) {
    const auto v = turn({static_cast<double>(hx) * (r[2] - r[0]), static_cast<double>(hy) * (r[3] - r[1])}, {0.0, 0.0}, deg);
    const double vv = v[0] * v[0] + v[1] * v[1];
    const double t = vv > 0.0 ? (d[0] * v[0] + d[1] * v[1]) / vv : 0.0;
    if (vv > 0.0 && std::isfinite(t)) return {t * v[0], t * v[1]};
    return d;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs resize_point)
std::array<double, 2> resizePoint(const std::array<double, 4>& rect, double deg, int hx, int hy,
                                  const std::array<double, 2>& start, const std::array<double, 2>& q,
                                  Modifiers mods, bool hasPresetRatio) {
    if (!(mods.shift && !mods.alt && hx != 0 && hy != 0 && !hasPresetRatio)) return q;
    const auto d = alongDiagonal(rect, deg, hx, hy, {q[0] - start[0], q[1] - start[1]});
    return {start[0] + d[0], start[1] + d[1]};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs fitted_ratio)
std::optional<std::array<double, 4>> fittedRatio(const std::array<double, 4>& r, double ratio) {
    const double w = r[2] - r[0], h = r[3] - r[1];
    if (!rectFinite(r) || !std::isfinite(w) || !std::isfinite(h) || w <= 0.0 || h <= 0.0 ||
        !std::isfinite(ratio) || ratio <= 0.0) {
        return std::nullopt;
    }
    if (std::fabs((w / h) / ratio - 1.0) < 1e-12) return r;
    const std::array<double, 2> c = {r[0] + w / 2.0, r[1] + h / 2.0};
    double nw = w, nh = h;
    if (w / h > ratio) { nw = h * ratio; nh = h; }
    else { nw = w; nh = w / ratio; }
    const std::array<double, 4> fitted = {c[0] - nw / 2.0, c[1] - nh / 2.0, c[0] + nw / 2.0, c[1] + nh / 2.0};
    if (rectFinite(fitted) && fitted[2] > fitted[0] && fitted[3] > fitted[1]) return fitted;
    return std::nullopt;
}

// after PhotoCraft (crates/ui-egui/src/panels/chrome_ui.rs marquee_end)
std::array<double, 2> marqueeEnd(const std::string& style, double w, double h, bool shift,
                                 const std::array<double, 2>& start, const std::array<double, 2>& end) {
    const double dx = end[0] - start[0], dy = end[1] - start[1];
    const double sx = dx < 0.0 ? -1.0 : 1.0, sy = dy < 0.0 ? -1.0 : 1.0;
    if (style == "fixedSize") {
        return {start[0] + sx * (std::max)(w, 1.0), start[1] + sy * (std::max)(h, 1.0)};
    }
    if (style == "fixedRatio" && w > 0.0 && h > 0.0) {
        const double k = (std::max)(std::fabs(dx) / w, std::fabs(dy) / h);
        return {start[0] + sx * k * w, start[1] + sy * k * h};
    }
    if (shift) {
        const double m = (std::max)(std::fabs(dx), std::fabs(dy));
        return {start[0] + sx * m, start[1] + sy * m};
    }
    return end;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs drawn)
std::array<double, 4> drawn(const std::array<double, 2>& anchor, const std::array<double, 2>& cur,
                            std::optional<double> ratio, Modifiers mods) {
    const auto e = (ratio && std::isfinite(*ratio) && *ratio > 0.0)
        ? marqueeEnd("fixedRatio", *ratio, 1.0, false, anchor, cur)
        : marqueeEnd("", 0.0, 0.0, mods.shift, anchor, cur);
    if (mods.alt) {
        return normalizedRect({2.0 * anchor[0] - e[0], 2.0 * anchor[1] - e[1]}, e);
    }
    return normalizedRect(anchor, e);
}

// after PhotoCraft (crates/ui-egui/src/panels/chrome_ui.rs crop_ratio)
std::optional<std::pair<double, double>> cropRatioParse(const std::string& key, double docW, double docH) {
    if (key == "original") {
        if (std::isfinite(docW) && std::isfinite(docH) && docW > 0.0 && docH > 0.0) return std::make_pair(docW, docH);
        return std::nullopt;
    }
    const size_t colon = key.find(':');
    if (colon == std::string::npos) return std::nullopt;
    auto parseNum = [](const std::string& s) -> std::optional<double> {
        const char* start = s.c_str();
        while (*start == ' ' || *start == '\t') ++start;
        if (!*start) return std::nullopt;
        char* end = nullptr;
        const double v = std::strtod(start, &end);
        if (end == start || !std::isfinite(v)) return std::nullopt;
        while (*end == ' ' || *end == '\t') ++end;
        if (*end != '\0') return std::nullopt;
        return v;
    };
    const auto a = parseNum(key.substr(0, colon));
    const auto b = parseNum(key.substr(colon + 1));
    if (!a || !b) return std::nullopt;
    return std::make_pair(*a, *b);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_size.rs fmt_ratio)
std::string fmtRatio(double v) {
    if (!std::isfinite(v)) return "0";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.4f", v);
    std::string out(buf);
    if (out.find('.') != std::string::npos) {
        while (!out.empty() && out.back() == '0') out.pop_back();
        if (!out.empty() && out.back() == '.') out.pop_back();
    }
    if (out == "-0") out = "0";
    return out;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs swapped_ratio)
std::optional<std::string> swappedRatio(const std::string& key, double docW, double docH) {
    const auto parsed = cropRatioParse(key, docW, docH);
    if (!parsed) return std::nullopt;
    const double w = parsed->first, h = parsed->second;
    if (!std::isfinite(w) || !std::isfinite(h) || w <= 0.0 || h <= 0.0) return std::nullopt;
    return fmtRatio(h) + ":" + fmtRatio(w);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs swapped)
std::array<double, 4> swapped(const std::array<double, 4>& r) {
    const auto c = center(r);
    const double hw = (r[2] - r[0]) / 2.0;
    const double hh = (r[3] - r[1]) / 2.0;
    return {c[0] - hh, c[1] - hw, c[0] + hh, c[1] + hw};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs frame_size)
std::optional<std::array<double, 2>> frameSize(const std::array<double, 4>& r) {
    const double w = r[2] - r[0], h = r[3] - r[1];
    if (!std::isfinite(w) || !std::isfinite(h)) return std::nullopt;
    return std::array<double, 2>{(std::max)(1.0, std::round(w)), (std::max)(1.0, std::round(h))};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs sizing)
std::optional<std::array<double, 2>> sizing(const State& st) {
    if (!st.hasRect) return std::nullopt;
    if (st.drag.kind == DragKind::Draw) {
        if (st.drag.anchor == st.drag.cur) return std::nullopt;
        return frameSize(st.rect);
    }
    if (st.drag.kind == DragKind::Resize) {
        return frameSize(st.rect);
    }
    return std::nullopt;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs info_size)
std::optional<std::array<double, 2>> infoSize(const State& st, bool isCropTool) {
    if (!isCropTool || !st.hasRect) return std::nullopt;
    return frameSize(st.rect);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs angle)
double angleOf(const State& st) {
    return normalizedAngle(st.angle);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs turning)
std::optional<double> turning(const State& st) {
    if (st.drag.kind == DragKind::Rotate) return angleOf(st);
    if (st.drag.kind == DragKind::TurnImage) {
        // Default mode shows the image's turn (opposite sign, clockwise positive)
        const double a = -angleOf(st);
        return a == 0.0 ? 0.0 : normalizedAngle(a);
    }
    return std::nullopt;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs tolerance)
double tolerance(double zoom) {
    return HANDLE_PX / (std::max)(zoom, 0.01);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs is_click)
bool isClick(const std::array<double, 2>& a, const std::array<double, 2>& b, double zoom) {
    const double click = CLICK_PX / (std::max)(zoom, 0.01);
    return std::fabs(b[0] - a[0]) <= click && std::fabs(b[1] - a[1]) <= click;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs shows_beyond_canvas)
bool showsBeyondCanvas(const State& st, bool isCropTool) {
    return isCropTool && st.hasRect && (st.editing || st.drag.kind != DragKind::None);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs press)
bool press(State& st, bool isCropTool) {
    const bool isNew = isCropTool && st.hasRect && !st.editing;
    if (isNew) st.editing = true;
    return isNew;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs active)
bool active(const State& st, bool isCropTool) {
    return isCropTool && st.drag.kind != DragKind::None;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs autoscrolls)
bool autoscrolls(const State& st, bool isCropTool, double zoom) {
    if (!isCropTool) return false;
    if (st.drag.kind == DragKind::Draw) return !isClick(st.drag.anchor, st.drag.cur, zoom);
    if (st.drag.kind == DragKind::Move) return true;
    if (st.drag.kind == DragKind::Resize && !st.drag.hasView) return true;
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs turns_at)
bool turnsAt(const State& st, bool isCropTool, const std::array<double, 2>& p, double zoom) {
    if (!isCropTool || !st.hasRect || !rectFinite(st.rect)) return false;
    return hitTurned(st.rect, angleOf(st), p, tolerance(zoom)).kind == HitKind::Outside;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs commits_at)
bool commitsAt(const State& st, bool isCropTool, const std::array<double, 2>& p, double zoom) {
    if (!isCropTool || st.drag.kind != DragKind::None || !st.hasRect || !rectFinite(st.rect)) return false;
    return hitTurned(st.rect, angleOf(st), p, tolerance(zoom)).kind == HitKind::Inside;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs takes_keys)
bool takesKeys(const State& st, bool isCropTool, bool transformActive) {
    return isCropTool && st.drag.kind == DragKind::None && !transformActive && st.hasRect && rectFinite(st.rect);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs modified)
bool modified(const State& st, bool isCropTool) {
    if (!isCropTool || !st.hasRect || st.drag.kind != DragKind::None) return false;
    if (st.angle != 0.0) return true;
    return !st.defaultFrame && (!st.hasResetTo || st.rect != st.resetTo);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs pending)
bool pending(const State& st, bool isCropTool, std::optional<int> activeDocId) {
    return isCropTool && st.hasRect && !st.defaultFrame &&
           (!st.hasDoc || !activeDocId || st.docId == *activeDocId);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs available_while_pending)
bool availableWhilePending(const std::string& id) {
    auto startsWith = [](const std::string& s, const char* prefix) {
        return s.rfind(prefix, 0) == 0;
    };
    if (startsWith(id, "view.")) {
        const std::string v = id.substr(5);
        static const char* const greyed[] = {
            "proofSetup.", "pixelAspectRatio", "thirtyTwoBitPreviewOptions", "flipHorizontal", "screenMode."
        };
        for (const char* g : greyed) {
            if (startsWith(v, g)) return false;
        }
        return true;
    }
    if (startsWith(id, "window.")) {
        const std::string w = id.substr(7);
        return !(startsWith(w, "workspace.") || w == "panel.adjustments");
    }
    if (startsWith(id, "help.")) {
        return id != "help.systemInfo";
    }
    static const char* const kept[] = {
        "file.close", "file.save", "file.saveAs", "file.saveACopy", "file.exit",
        "edit.undo", "edit.redo", "edit.toggleLastState", "edit.search", "image.crop"
    };
    for (const char* k : kept) {
        if (id == k) return true;
    }
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs blocks)
bool blocks(const State& st, bool isCropTool, std::optional<int> activeDocId, const std::string& cmdId) {
    return pending(st, isCropTool, activeDocId) && !availableWhilePending(cmdId);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs holds_history)
bool holdsHistory(const State& st, bool isCropTool, std::optional<int> activeDocId, const std::string& cmdId) {
    if (!pending(st, isCropTool, activeDocId)) return false;
    return cmdId == "history.selectState" || cmdId == "history.selectSnapshot" ||
           cmdId == "history.stepBackward" || cmdId == "history.stepForward" ||
           cmdId == "history.deleteState";
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs fill_label)
const char* fillLabel(bool deleteCroppedPixels) {
    return deleteCroppedPixels ? "Background (default)" : "Transparent (default)";
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs resize_icon)
CursorKind resizeIcon(int hx, int hy, double deg, bool flipHorizontal) {
    auto d = turn({static_cast<double>(hx), static_cast<double>(hy)}, {0.0, 0.0}, deg);
    if (flipHorizontal) d[0] = -d[0];
    const double a = remEuclid(std::atan2(d[1], d[0]), PI);
    const long long sector = remEuclidInt(static_cast<long long>(std::llround(a / (PI / 4.0))), 4);
    switch (sector) {
    case 0: return CursorKind::ResizeHorizontal;
    case 1: return CursorKind::ResizeNwSe;
    case 2: return CursorKind::ResizeVertical;
    default: return CursorKind::ResizeNeSw;
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs cursor)
CursorKind cursorAt(const State& st, bool isCropTool, bool straightenMode, const std::array<double, 2>& p,
                    double zoom, double viewRotationDeg, bool flipHorizontal) {
    if (!isCropTool) return CursorKind::None;
    if (straightenMode) return CursorKind::Crosshair;
    const double deg = angleOf(st);
    Hit h{};
    switch (st.drag.kind) {
    case DragKind::Move:
    case DragKind::MoveImage:
        h = {HitKind::Inside, 0, 0};
        break;
    case DragKind::Resize:
        h = {HitKind::Handle, st.drag.hx, st.drag.hy};
        break;
    case DragKind::Draw:
        return CursorKind::Crosshair;
    case DragKind::Rotate:
    case DragKind::TurnImage:
        h = {HitKind::Outside, 0, 0};
        break;
    case DragKind::None:
        if (!st.hasRect || !rectFinite(st.rect)) return CursorKind::None;
        h = hitTurned(st.rect, deg, p, tolerance(zoom));
        break;
    }
    if (h.kind == HitKind::Handle) {
        return resizeIcon(h.hx, h.hy, deg + viewRotationDeg, flipHorizontal);
    }
    if (h.kind == HitKind::Inside) {
        return st.defaultFrame ? CursorKind::Crosshair : CursorKind::Move;
    }
    return CursorKind::Turn;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs turn_cursor_dir)
std::optional<std::array<double, 2>> turnCursorDir(const State& st, bool isCropTool, bool straightenMode,
                                                   const std::array<double, 2>& p, double zoom) {
    if (!isCropTool || straightenMode) return std::nullopt;
    if (!st.hasRect || !rectFinite(st.rect)) return std::nullopt;
    const double deg = angleOf(st);
    bool isTurning = false;
    if (st.drag.kind == DragKind::Rotate || st.drag.kind == DragKind::TurnImage) {
        isTurning = true;
    } else if (st.drag.kind == DragKind::None) {
        isTurning = hitTurned(st.rect, deg, p, tolerance(zoom)).kind == HitKind::Outside;
    }
    if (!isTurning || !std::isfinite(p[0]) || !std::isfinite(p[1])) return std::nullopt;
    const auto c = center(st.rect);
    const auto local = turn(p, c, -deg);
    const double sx = local[0] < c[0] ? 1.0 : -1.0;
    const double sy = local[1] < c[1] ? 1.0 : -1.0;
    return turn({sx * FRAC_1_SQRT_2, sy * FRAC_1_SQRT_2}, {0.0, 0.0}, deg);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs draw_turn_cursor)
void drawTurnCursor(ImDrawList* dl, const ImVec2& p, const ImVec2& toward) {
    if (!dl) return;
    const float len = std::hypot(toward.x, toward.y);
    if (!std::isfinite(len) || len < 1e-6f) return;
    const ImVec2 u(toward.x / len, toward.y / len);
    constexpr float R = 12.0f;
    constexpr float HALF = 0.75f;
    const ImVec2 c(p.x + u.x * R, p.y + u.y * R);
    const float mid = std::atan2(-u.y, -u.x);
    auto at = [&](float a) { return ImVec2(c.x + std::cos(a) * R, c.y + std::sin(a) * R); };
    ImVec2 pts[17];
    for (int i = 0; i <= 16; ++i) {
        pts[i] = at(mid - HALF + 2.0f * HALF * static_cast<float>(i) / 16.0f);
    }
    const ImU32 shadow = IM_COL32(0, 0, 0, 220);
    const ImU32 light = IM_COL32(255, 255, 255, 245);
    dl->AddPolyline(pts, 17, shadow, 0, 3.5f);
    dl->AddPolyline(pts, 17, light, 0, 1.5f);
    const float ends[2] = {mid - HALF, mid + HALF};
    const float signs[2] = {-1.0f, 1.0f};
    for (int k = 0; k < 2; ++k) {
        const float a = ends[k], sign = signs[k];
        const ImVec2 base = at(a);
        const ImVec2 tangent(-std::sin(a) * sign, std::cos(a) * sign);
        const ImVec2 normal(std::cos(a), std::sin(a));
        const ImVec2 tip(base.x + tangent.x * 2.0f, base.y + tangent.y * 2.0f);
        const ImVec2 tri[3] = {
            ImVec2(tip.x + tangent.x * 3.5f, tip.y + tangent.y * 3.5f),
            ImVec2(tip.x - tangent.x * 3.0f + normal.x * 3.5f, tip.y - tangent.y * 3.0f + normal.y * 3.5f),
            ImVec2(tip.x - tangent.x * 3.0f - normal.x * 3.5f, tip.y - tangent.y * 3.0f - normal.y * 3.5f),
        };
        dl->AddTriangleFilled(tri[0], tri[1], tri[2], light);
        dl->AddTriangle(tri[0], tri[1], tri[2], shadow, 1.0f);
    }
}

// after PhotoCraft (crates/ui-egui/src/canvas/paint.rs draw_value_readout / draw_marquee_readout)
void drawReadout(ImDrawList* dl, const ImVec2& pos, const char* line1, const char* line2) {
    if (!dl || !line1 || !line1[0]) return;
    const ImVec2 s1 = ImGui::CalcTextSize(line1);
    const ImVec2 s2 = (line2 && line2[0]) ? ImGui::CalcTextSize(line2) : ImVec2(0, 0);
    const float padX = 7.0f, padY = 4.0f, gap = (line2 && line2[0]) ? 2.0f : 0.0f;
    const float w = (std::max)(s1.x, s2.x) + padX * 2.0f;
    const float h = s1.y + s2.y + gap + padY * 2.0f;
    const ImVec2 boxMin(pos.x + 16.0f, pos.y + 16.0f);
    const ImVec2 boxMax(boxMin.x + w, boxMin.y + h);
    dl->AddRectFilled(boxMin, boxMax, IM_COL32(30, 30, 30, 225), 3.0f);
    dl->AddRect(boxMin, boxMax, IM_COL32(82, 82, 82, 235), 3.0f);
    dl->AddText(ImVec2(boxMin.x + padX, boxMin.y + padY), IM_COL32(240, 240, 240, 255), line1);
    if (line2 && line2[0]) {
        dl->AddText(ImVec2(boxMin.x + padX, boxMin.y + padY + s1.y + gap), IM_COL32(240, 240, 240, 255), line2);
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs step_of)
Step stepOf(const State& st) {
    return {st.hasRect, st.rect, st.angle, st.defaultFrame, st.frameFromSelection, st.editing};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs apply_step)
void applyStep(State& st, const Step& s) {
    st.hasRect = s.hasRect;
    st.rect = s.rect;
    st.angle = s.angle;
    st.defaultFrame = s.defaultFrame;
    st.frameFromSelection = s.frameFromSelection;
    st.editing = s.editing;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs clear_history)
void clearHistory(State& st) {
    st.undo.clear();
    st.redo.clear();
    st.hasPressStep = false;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs push_press_step)
bool pushPressStep(State& st) {
    if (!st.hasPressStep) return false;
    const Step before = st.pressStep;
    st.hasPressStep = false;
    if (stepOf(st) != before) {
        st.undo.push_back(before);
        st.redo.clear();
        return true;
    }
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs is_enabled)
std::optional<bool> historyEnabled(const State& st, bool isCropTool, const std::string& cmdId) {
    if (!isCropTool || (st.undo.empty() && st.redo.empty())) return std::nullopt;
    if (cmdId == "edit.undo") return !st.undo.empty();
    if (cmdId == "edit.redo") return !st.redo.empty();
    if (cmdId == "edit.toggleLastState") return false;
    return std::nullopt;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs step)
bool stepHistory(State& st, bool redo, std::array<double, 2>* outCenterDelta) {
    auto& from = redo ? st.redo : st.undo;
    auto& to = redo ? st.undo : st.redo;
    if (from.empty()) return false;
    const Step s = from.back();
    from.pop_back();
    const Step now = stepOf(st);
    applyStep(st, s);
    to.push_back(now);
    if (outCenterDelta) {
        if (now.hasRect && s.hasRect) {
            const auto a = center(now.rect), b = center(s.rect);
            *outCenterDelta = {b[0] - a[0], b[1] - a[1]};
        } else {
            *outCenterDelta = {0.0, 0.0};
        }
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs cancel)
void cancel(State& st) {
    st.hasRect = false;
    st.angle = 0.0;
    st.drag = Drag{};
    st.defaultFrame = false;
    st.frameFromSelection = false;
    st.hasFrameFor = false;
    st.editing = false;
    st.dragMoved = false;
    st.hasResetTo = false;
    clearHistory(st);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs hide_frame)
void hideFrame(State& st, bool isCropTool, int docId, int docW, int docH) {
    if (isCropTool && docW > 0 && docH > 0) {
        st.hasDismissed = true;
        st.dismissedDocId = docId;
        st.dismissedW = docW;
        st.dismissedH = docH;
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs dismiss)
void dismiss(State& st, bool isCropTool, int docId, int docW, int docH) {
    cancel(st);
    hideFrame(st, isCropTool, docId, docW, docH);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs default_rect)
bool defaultRect(int docW, int docH, bool hasSelection, const std::array<int, 4>& selBounds,
                 std::array<double, 4>& outRect, bool& outFromSelection) {
    if (docW <= 0 || docH <= 0) return false;
    if (hasSelection) {
        const int x0 = (std::max)(0, selBounds[0]);
        const int y0 = (std::max)(0, selBounds[1]);
        const int x1 = (std::min)(docW, selBounds[2]);
        const int y1 = (std::min)(docH, selBounds[3]);
        if (x1 > x0 && y1 > y0) {
            outRect = {static_cast<double>(x0), static_cast<double>(y0), static_cast<double>(x1), static_cast<double>(y1)};
            outFromSelection = true;
            return true;
        }
    }
    outRect = {0.0, 0.0, static_cast<double>(docW), static_cast<double>(docH)};
    outFromSelection = false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs keyed)
void setKeyed(State& st, const std::array<double, 4>& r) {
    if (rectFinite(r)) {
        st.hasRect = true;
        st.rect = r;
        st.defaultFrame = false;
        st.editing = true;
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs fit_frame)
void fitFrame(State& st, std::optional<double> ratio, bool sized) {
    if (!st.hasRect || !ratio) return;
    const auto fitted = fittedRatio(st.rect, *ratio);
    if (!fitted) return;
    if (*fitted == st.rect && !sized) return;
    if (*fitted != st.rect && !sized && st.defaultFrame) {
        st.rect = *fitted;
        st.frameFromSelection = false;
    } else {
        setKeyed(st, *fitted);
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs reset)
bool resetFrame(State& st, bool isCropTool, int tabIdx, int docId, int docW, int docH,
                bool hasSelection, const std::array<int, 4>& selBounds,
                std::optional<double> ratio, bool sized) {
    if (!modified(st, isCropTool)) return false;
    std::array<double, 4> rect{};
    bool fromSel = false;
    if (!defaultRect(docW, docH, hasSelection, selBounds, rect, fromSel)) return false;
    const Step before = stepOf(st);
    st.hasRect = true;
    st.rect = rect;
    st.angle = 0.0;
    st.defaultFrame = true;
    st.frameFromSelection = fromSel;
    st.hasFrameFor = true;
    st.frameForTab = tabIdx;
    st.frameForW = docW;
    st.frameForH = docH;
    st.editing = false;
    st.hasPressStep = false;
    st.hasDoc = true;
    st.docId = docId;
    fitFrame(st, ratio, sized);
    st.hasResetTo = st.hasRect && !st.defaultFrame;
    if (st.hasResetTo) st.resetTo = st.rect;
    if (stepOf(st) != before) {
        st.undo.push_back(before);
        st.redo.clear();
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs frame)
bool ensureDefaultFrame(State& st, bool isCropTool, int tabIdx, int docId, int docW, int docH,
                        bool hasSelection, const std::array<int, 4>& selBounds,
                        std::optional<double> ratio, bool sized) {
    if (!isCropTool) {
        st.editing = false;
        if (st.defaultFrame) {
            st.hasRect = false;
            st.defaultFrame = false;
            st.frameFromSelection = false;
        }
        if (!st.hasRect) st.angle = 0.0;
        return false;
    }
    if (!st.hasRect && st.drag.kind == DragKind::None) {
        st.angle = 0.0;
    }
    const bool keyMatches = st.hasFrameFor && st.frameForTab == tabIdx && st.frameForW == docW && st.frameForH == docH;
    if (st.defaultFrame && !keyMatches && st.drag.kind == DragKind::None) {
        st.hasRect = false;
    }
    if (st.hasRect || st.drag.kind != DragKind::None) return false;
    if (st.hasDismissed && st.dismissedDocId == docId && st.dismissedW == docW && st.dismissedH == docH) {
        return false;
    }
    st.hasDismissed = false;
    std::array<double, 4> rect{};
    bool fromSel = false;
    if (!defaultRect(docW, docH, hasSelection, selBounds, rect, fromSel)) return false;
    st.hasRect = true;
    st.rect = rect;
    st.defaultFrame = true;
    st.frameFromSelection = fromSel;
    st.hasFrameFor = true;
    st.frameForTab = tabIdx;
    st.frameForW = docW;
    st.frameForH = docH;
    st.editing = false;
    st.hasResetTo = false;
    clearHistory(st);
    st.hasDoc = true;
    st.docId = docId;
    fitFrame(st, ratio, sized);
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs show_frame)
bool showFrame(State& st, bool isCropTool, int tabIdx, int docId, int docW, int docH,
               bool hasSelection, const std::array<int, 4>& selBounds,
               std::optional<double> ratio, bool sized) {
    if (!st.hasDismissed) return false;
    st.hasDismissed = false;
    return ensureDefaultFrame(st, isCropTool, tabIdx, docId, docW, docH, hasSelection, selBounds, ratio, sized);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs cancel_stale)
bool cancelStale(State& st, std::optional<int> activeDocId) {
    const bool hasPending = st.hasRect || st.drag.kind != DragKind::None;
    bool cancelled = false;
    if (hasPending && st.hasDoc && (!activeDocId || st.docId != *activeDocId)) {
        cancel(st);
        cancelled = true;
    }
    st.hasDoc = activeDocId.has_value();
    st.docId = activeDocId.value_or(-1);
    return cancelled;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs nudge)
bool nudgeClassic(State& st, bool isCropTool, double dx, double dy) {
    if (!takesKeys(st, isCropTool)) return false;
    if (std::isfinite(dx) && std::isfinite(dy)) {
        const std::array<double, 4> moved = {st.rect[0] + dx, st.rect[1] + dy, st.rect[2] + dx, st.rect[3] + dy};
        setKeyed(st, moved);
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs turn_frame)
bool turnFrame(State& st, bool isCropTool, std::optional<double> activeRatio) {
    if (!takesKeys(st, isCropTool) || !activeRatio) return false;
    const auto s = swapped(st.rect);
    if (s != st.rect && rectFinite(s)) {
        setKeyed(st, s);
        return true;
    }
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs swap_orientation)
bool swapOrientationState(State& st, bool isCropTool, std::string& ratioKey, double docW, double docH,
                          std::optional<double> activeRatio, bool sized) {
    if (!takesKeys(st, isCropTool)) return false;
    if (const auto sr = swappedRatio(ratioKey, docW, docH)) {
        ratioKey = *sr;
    }
    const auto s = swapped(st.rect);
    if (s != st.rect && rectFinite(s)) {
        setKeyed(st, s);
    }
    if (activeRatio) {
        const double newRatio = 1.0 / *activeRatio;
        fitFrame(st, newRatio, sized);
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs resize_ratio)
std::optional<double> resizeRatio(const std::array<double, 4>& rect, std::optional<double> presetRatio, Modifiers mods) {
    if (presetRatio && std::isfinite(*presetRatio) && *presetRatio > 0.0) return presetRatio;
    if (mods.shift) {
        const double w = rect[2] - rect[0], h = rect[3] - rect[1];
        if (std::isfinite(w) && std::isfinite(h) && w > 0.0 && h > 0.0) return w / h;
    }
    return std::nullopt;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_overlay.rs drag_changed)
bool dragChanged(const State& st) {
    switch (st.drag.kind) {
    case DragKind::Draw:
        return st.drag.anchor != st.drag.cur;
    case DragKind::Move:
    case DragKind::MoveImage:
    case DragKind::Resize:
        return !st.hasRect || st.rect != st.drag.rect;
    case DragKind::Rotate:
    case DragKind::TurnImage:
        return st.drag.from != angleOf(st);
    case DragKind::None:
        return false;
    }
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs begin_drag — Classic Mode)
void beginDragClassic(State& st, int docId, const std::array<double, 2>& p, double zoom) {
    st.hasDoc = true;
    st.docId = docId;
    st.editing = true;
    st.dragMoved = false;
    st.hasPressStep = true;
    st.pressStep = stepOf(st);
    const double deg = angleOf(st);
    Drag d{};
    if (st.hasRect && rectFinite(st.rect)) {
        const Hit h = hitTurned(st.rect, deg, p, tolerance(zoom));
        if (h.kind == HitKind::Handle) {
            d.kind = DragKind::Resize;
            d.hx = h.hx;
            d.hy = h.hy;
            d.start = p;
            d.rect = st.rect;
        } else if (h.kind == HitKind::Inside && !st.defaultFrame) {
            d.kind = DragKind::Move;
            d.start = p;
            d.rect = st.rect;
        } else if (h.kind == HitKind::Outside) {
            const auto c = center(st.rect);
            d.kind = DragKind::Rotate;
            d.center = c;
            d.grab = std::atan2(p[1] - c[1], p[0] - c[0]);
            d.from = deg;
        } else {
            st.angle = 0.0;
            d.kind = DragKind::Draw;
            d.anchor = p;
            d.cur = p;
            d.last = p;
            d.hasPrev = st.hasRect;
            d.prev = st.rect;
        }
    } else {
        st.angle = 0.0;
        d.kind = DragKind::Draw;
        d.anchor = p;
        d.cur = p;
        d.last = p;
        d.hasPrev = false;
    }
    st.drag = d;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs update / dragged_frame — Classic Mode)
void updateDragClassic(State& st, const std::array<double, 2>& p, Modifiers mods, std::optional<double> presetRatio) {
    if (!std::isfinite(p[0]) || !std::isfinite(p[1])) return;
    const double deg = angleOf(st);
    switch (st.drag.kind) {
    case DragKind::Rotate:
        st.angle = turnedAngle(st.drag.center, st.drag.grab, st.drag.from, p, mods.shift);
        break;
    case DragKind::Draw:
        if (st.space) {
            const double dx = p[0] - st.drag.last[0], dy = p[1] - st.drag.last[1];
            st.drag.anchor[0] += dx;
            st.drag.anchor[1] += dy;
            st.drag.cur[0] += dx;
            st.drag.cur[1] += dy;
        } else {
            st.drag.cur = p;
        }
        st.drag.last = p;
        if (st.drag.anchor != st.drag.cur) {
            const auto r = drawn(st.drag.anchor, st.drag.cur, presetRatio, mods);
            if (rectFinite(r)) {
                st.hasRect = true;
                st.rect = r;
            }
        }
        break;
    case DragKind::Move: {
        const double dx = p[0] - st.drag.start[0], dy = p[1] - st.drag.start[1];
        const std::array<double, 4> moved = {
            st.drag.rect[0] + dx, st.drag.rect[1] + dy,
            st.drag.rect[2] + dx, st.drag.rect[3] + dy
        };
        if (rectFinite(moved)) {
            st.hasRect = true;
            st.rect = moved;
        }
        break;
    }
    case DragKind::Resize: {
        const auto at = resizePoint(st.drag.rect, deg, st.drag.hx, st.drag.hy, st.drag.start, p, mods, presetRatio.has_value());
        const auto ratio = resizeRatio(st.drag.rect, presetRatio, mods);
        const auto r = resizedTurned(st.drag.rect, deg, st.drag.hx, st.drag.hy,
                                     {at[0] - st.drag.start[0], at[1] - st.drag.start[1]}, ratio, mods.alt);
        if (rectFinite(r)) {
            st.hasRect = true;
            st.rect = r;
        }
        break;
    }
    default:
        break;
    }
    st.dragMoved = st.dragMoved || dragChanged(st);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs release / restore_frame)
void releaseDragClassic(State& st) {
    if (st.drag.kind == DragKind::None) return;
    const Drag d = st.drag;
    st.drag = Drag{};
    const bool ok = st.hasRect && sizeOk(st.rect);
    bool changed = false;
    if (d.kind == DragKind::Rotate || d.kind == DragKind::TurnImage) {
        changed = d.from != angleOf(st);
    } else if (d.kind == DragKind::MoveImage) {
        changed = !st.hasRect || st.rect != d.rect;
    } else {
        changed = st.dragMoved;
    }
    if (ok && changed) {
        st.defaultFrame = false;
    }
    if (!ok) {
        if (d.kind == DragKind::Draw) {
            st.hasRect = d.hasPrev;
            st.rect = d.prev;
        } else if (d.kind == DragKind::Move || d.kind == DragKind::Resize) {
            st.hasRect = true;
            st.rect = d.rect;
        }
    }
    pushPressStep(st);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs end_drag)
void endDragClassic(State& st) {
    if (st.drag.kind == DragKind::None) return;
    releaseDragClassic(st);
}

} // namespace Crop
